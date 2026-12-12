from __future__ import annotations

import asyncio
from dataclasses import dataclass, field
import json
import time
from typing import Any
import uuid

from PIL import Image
from starlette.websockets import WebSocket, WebSocketDisconnect

from .config import Settings
from .frame_pipeline import (
    FRAME_NOOP_SYNC,
    ResolutionFrameCache,
    clamp_quality,
    clamp_stream_dimensions,
    encode_delta_packet,
    or_masks,
)
from .input_router import BrowserInputSink, InputRouter, InputValidationError


@dataclass
class ViewerConfig:
    width: int
    height: int
    quality: int
    fps: int
    proto: str  # "delta_v1" | "raw_jpeg"


@dataclass
class ViewerSession:
    viewer_id: str
    websocket: WebSocket
    config: ViewerConfig
    subject: str
    pending_dirty_mask: bytearray
    seq: int = 0
    last_sent_seq: int = 0
    last_acked_seq: int = 0
    in_flight: bool = False
    in_flight_since: float = 0.0
    needs_keyframe: bool = True
    last_send_ts: float = 0.0
    outbox: asyncio.Queue[tuple[str, bytes | str]] = field(default_factory=lambda: asyncio.Queue(maxsize=8))
    closed: bool = False


class StreamHub:
    """Manages connected WebSocket viewers, resolution caches, and delta_v1 state."""

    def __init__(self, settings: Settings, input_router: InputRouter) -> None:
        self._settings = settings
        self._input_router = input_router
        self._viewers: dict[str, ViewerSession] = {}
        self._caches: dict[tuple[int, int], ResolutionFrameCache] = {}
        self._lock = asyncio.Lock()
        self._latest_source_img: Image.Image | None = None

    @property
    def viewer_count(self) -> int:
        return len(self._viewers)

    def parse_viewer_config(self, query_params: Any) -> ViewerConfig:
        raw_w = int(query_params.get("w", self._settings.viewport_width))
        raw_h = int(query_params.get("h", self._settings.viewport_height))
        w, h = clamp_stream_dimensions(raw_w, raw_h)
        q = clamp_quality(int(query_params.get("q", 65)))
        fps = max(0, min(60, int(query_params.get("fps", 0))))
        proto = str(query_params.get("proto", "delta_v1"))
        if proto not in ("delta_v1", "raw_jpeg"):
            proto = "delta_v1"
        return ViewerConfig(width=w, height=h, quality=q, fps=fps, proto=proto)

    def _get_or_create_cache(self, w: int, h: int) -> ResolutionFrameCache:
        key = (w, h)
        cache = self._caches.get(key)
        if cache is None:
            cache = ResolutionFrameCache(
                width=w,
                height=h,
                pixel_diff_threshold=self._settings.delta_pixel_diff_threshold,
                min_changed_pixels=self._settings.delta_min_changed_pixels,
            )
            if self._latest_source_img is not None:
                cache.update(self._latest_source_img)
            self._caches[key] = cache
        return cache

    def _enqueue_viewer(self, viewer: ViewerSession, kind: str, payload: bytes | str) -> None:
        if viewer.closed:
            return
        if kind == "bytes" and viewer.outbox.full():
            # Never stall; drop oldest queued binary frame if queue is full.
            try:
                old_kind, old_payload = viewer.outbox.get_nowait()
                if old_kind != "bytes":
                    # Preserve control text message if accidentally popped.
                    viewer.outbox.put_nowait((old_kind, old_payload))
            except asyncio.QueueEmpty:
                pass
        try:
            viewer.outbox.put_nowait((kind, payload))
        except asyncio.QueueFull:
            pass

    async def broadcast_json(self, payload: dict[str, Any]) -> None:
        text = json.dumps(payload, separators=(",", ":"), ensure_ascii=False)
        async with self._lock:
            viewers = list(self._viewers.values())
        for v in viewers:
            self._enqueue_viewer(v, "text", text)

    async def on_source_frame(self, source_img: Image.Image) -> None:
        now = time.monotonic()
        async with self._lock:
            self._latest_source_img = source_img
            if not self._viewers:
                return

            active_resolutions = {(v.config.width, v.config.height) for v in self._viewers.values()}
            dirty_by_res: dict[tuple[int, int], bytearray] = {}
            for w, h in active_resolutions:
                cache = self._get_or_create_cache(w, h)
                dirty_by_res[(w, h)] = cache.update(source_img)

            # Prune unused resolution caches
            stale = [k for k in self._caches if k not in active_resolutions]
            for k in stale:
                del self._caches[k]

            for v in self._viewers.values():
                res = (v.config.width, v.config.height)
                cache = self._caches[res]
                if v.config.proto == "delta_v1":
                    or_masks(v.pending_dirty_mask, dirty_by_res[res])
                self._maybe_push_frame_to_viewer(v, cache, now)

    def _maybe_push_frame_to_viewer(
        self,
        viewer: ViewerSession,
        cache: ResolutionFrameCache,
        now: float,
    ) -> None:
        if cache.curr_img is None or viewer.closed:
            return
        if viewer.config.fps > 0:
            min_interval = 1.0 / viewer.config.fps
            if viewer.last_send_ts > 0.0 and (now - viewer.last_send_ts) < min_interval:
                return

        if viewer.config.proto == "raw_jpeg":
            payload = cache.encode_raw_full(viewer.config.quality)
            viewer.last_send_ts = now
            self._enqueue_viewer(viewer, "bytes", payload)
            return

        # delta_v1 flow control
        if viewer.in_flight:
            if (now - viewer.in_flight_since) < self._settings.in_flight_ack_timeout_sec:
                return
            # Previous packet timed out without ACK: require FULL resync if unacked.
            if viewer.last_acked_seq != viewer.last_sent_seq:
                viewer.needs_keyframe = True
            viewer.in_flight = False

        force_full = viewer.needs_keyframe or viewer.last_sent_seq == 0
        next_seq = viewer.seq + 1
        base_seq = 0 if force_full else viewer.last_acked_seq

        pkt = cache.encode_for_mask(
            dirty_mask=viewer.pending_dirty_mask,
            seq=next_seq,
            base_seq=base_seq,
            quality=viewer.config.quality,
            force_full=force_full,
            max_rects=self._settings.delta_max_rects,
            full_fallback_ratio=self._settings.delta_full_fallback_ratio,
        )
        if pkt is None:
            # Emit a 16-byte NOOP_SYNC keep-alive during extended static screens so
            # LAN proxies (socat/nginx) and NAT tables never close idle streams.
            if (
                self._settings.idle_noop_interval_sec > 0.0
                and viewer.last_sent_seq > 0
                and (now - viewer.last_send_ts) >= self._settings.idle_noop_interval_sec
            ):
                noop = encode_delta_packet(
                    frame_type=FRAME_NOOP_SYNC,
                    seq=viewer.last_sent_seq,
                    base_seq=viewer.last_sent_seq,
                    rects=(),
                    flags=0,
                )
                viewer.last_send_ts = now
                self._enqueue_viewer(viewer, "bytes", noop)
            return

        viewer.seq = next_seq
        viewer.last_sent_seq = next_seq
        viewer.needs_keyframe = False
        viewer.in_flight = True
        viewer.in_flight_since = now
        viewer.last_send_ts = now
        viewer.pending_dirty_mask[:] = bytes(len(viewer.pending_dirty_mask))
        self._enqueue_viewer(viewer, "bytes", pkt)

    async def serve_viewer(
        self,
        websocket: WebSocket,
        subject: str,
        initial_events: list[dict[str, Any]],
        input_sink: BrowserInputSink,
    ) -> None:
        cfg = self.parse_viewer_config(websocket.query_params)
        cols = cfg.width // 16
        rows = cfg.height // 16
        viewer = ViewerSession(
            viewer_id=uuid.uuid4().hex,
            websocket=websocket,
            config=cfg,
            subject=subject,
            pending_dirty_mask=bytearray([1] * (cols * rows)),
        )

        async with self._lock:
            self._viewers[viewer.viewer_id] = viewer
            cache = self._get_or_create_cache(cfg.width, cfg.height)
            for ev in initial_events:
                self._enqueue_viewer(viewer, "text", json.dumps(ev, separators=(",", ":"), ensure_ascii=False))
            if cache.curr_img is not None:
                self._maybe_push_frame_to_viewer(viewer, cache, time.monotonic())

        sender_task = asyncio.create_task(self._sender_loop(viewer), name=f"ws-send-{viewer.viewer_id[:8]}")
        try:
            while True:
                raw_text = await websocket.receive_text()
                try:
                    msg = json.loads(raw_text)
                except json.JSONDecodeError:
                    continue
                if not isinstance(msg, dict):
                    continue
                await self._handle_viewer_message(viewer, msg, input_sink)
        except WebSocketDisconnect:
            pass
        finally:
            viewer.closed = True
            sender_task.cancel()
            try:
                await sender_task
            except asyncio.CancelledError:
                pass
            async with self._lock:
                self._viewers.pop(viewer.viewer_id, None)
            self._input_router.release_viewer(viewer.viewer_id)

    async def _sender_loop(self, viewer: ViewerSession) -> None:
        while not viewer.closed:
            kind, payload = await viewer.outbox.get()
            if kind == "bytes":
                await viewer.websocket.send_bytes(payload)  # type: ignore[arg-type]
            else:
                await viewer.websocket.send_text(payload)  # type: ignore[arg-type]

    async def _handle_viewer_message(
        self,
        viewer: ViewerSession,
        msg: dict[str, Any],
        input_sink: BrowserInputSink,
    ) -> None:
        mtype = msg.get("type")
        if mtype == "ack":
            try:
                seq = int(msg.get("seq", 0))
            except (TypeError, ValueError):
                return
            if seq >= viewer.last_acked_seq and seq <= viewer.last_sent_seq:
                viewer.last_acked_seq = seq
                if seq == viewer.last_sent_seq:
                    viewer.in_flight = False
                # If pending changes accumulated while waiting for ACK, push immediately.
                if any(viewer.pending_dirty_mask):
                    async with self._lock:
                        cache = self._caches.get((viewer.config.width, viewer.config.height))
                        if cache is not None:
                            self._maybe_push_frame_to_viewer(viewer, cache, time.monotonic())
            return

        if mtype == "keyframe_req":
            viewer.needs_keyframe = True
            viewer.in_flight = False
            async with self._lock:
                cache = self._caches.get((viewer.config.width, viewer.config.height))
                if cache is not None and cache.curr_img is not None:
                    self._maybe_push_frame_to_viewer(viewer, cache, time.monotonic())
            return

        if mtype == "ping":
            self._enqueue_viewer(
                viewer,
                "text",
                json.dumps({"type": "pong", "ts": msg.get("ts", int(time.time() * 1000))}),
            )
            return

        try:
            await self._input_router.handle_viewer_input(viewer.viewer_id, msg, input_sink)
        except InputValidationError as exc:
            self._enqueue_viewer(
                viewer,
                "text",
                json.dumps({"type": "error", "message": exc.reason}),
            )
