#!/usr/bin/env python3
"""LAN HTTP/WebSocket bridge proxy for Bubstal Ops real backend (100.64.0.19:8787).

Listens on 0.0.0.0:8787 on the dev host so the ESP32-P4 on the LAN can connect
to <LAN-IP>:8787 and reach the Tailscale backend while normalizing dimensions
(e.g. 1280x657 CDP frames -> 720x448 Baseline SOF0 4:2:0) and optionally
bridging raw_jpeg into delta_v1 (BS v1) for Stage 3A/3B/3C testing.
"""

from __future__ import annotations

import argparse
import asyncio
import contextlib
import json
import logging
from pathlib import Path
import sys
import time
from typing import Any
from urllib.parse import parse_qs

import httpx
import uvicorn
import websockets

ROOT = Path(__file__).resolve().parents[1]
SERVER_PKG_ROOT = ROOT / "server" / "bubstal_ops_server"
if str(SERVER_PKG_ROOT) not in sys.path:
    sys.path.insert(0, str(SERVER_PKG_ROOT))

from app.frame_pipeline import (  # noqa: E402
    FRAME_NOOP_SYNC,
    ResolutionFrameCache,
    clamp_quality,
    clamp_stream_dimensions,
    decode_jpeg_to_rgb,
    encode_baseline_jpeg,
    encode_delta_packet,
    or_masks,
)

logging.basicConfig(
    level=logging.INFO,
    format="%(asctime)s [%(levelname)s] %(name)s: %(message)s",
)
log = logging.getLogger("bubstal_lan_proxy")

HOP_BY_HOP_HEADERS = {
    "connection",
    "keep-alive",
    "proxy-authenticate",
    "proxy-authorization",
    "te",
    "trailers",
    "transfer-encoding",
    "upgrade",
    "host",
    "content-length",
}


class BridgeProxyApp:
    def __init__(self, upstream_http: str, upstream_ws: str) -> None:
        self.upstream_http = upstream_http.rstrip("/")
        self.upstream_ws = upstream_ws.rstrip("/")
        self.client: httpx.AsyncClient | None = None
        self._nudge_toggle = 0

    async def ensure_client(self) -> httpx.AsyncClient:
        if self.client is None or self.client.is_closed:
            self.client = httpx.AsyncClient(base_url=self.upstream_http, timeout=15.0)
        return self.client

    async def __call__(self, scope: dict[str, Any], receive: Any, send: Any) -> None:
        stype = scope["type"]
        if stype == "lifespan":
            while True:
                msg = await receive()
                if msg["type"] == "lifespan.startup":
                    await self.ensure_client()
                    await send({"type": "lifespan.startup.complete"})
                elif msg["type"] == "lifespan.shutdown":
                    if self.client is not None and not self.client.is_closed:
                        await self.client.aclose()
                    await send({"type": "lifespan.shutdown.complete"})
                    return
        elif stype == "http":
            await self._handle_http(scope, receive, send)
        elif stype == "websocket":
            await self._handle_ws(scope, receive, send)

    async def _handle_http(self, scope: dict[str, Any], receive: Any, send: Any) -> None:
        client = await self.ensure_client()
        method = scope["method"]
        path = scope["path"]
        qs = scope.get("query_string", b"").decode("latin-1")
        url_path = f"{path}?{qs}" if qs else path

        body_chunks: list[bytes] = []
        while True:
            msg = await receive()
            if msg["type"] == "http.request":
                chunk = msg.get("body", b"")
                if chunk:
                    body_chunks.append(chunk)
                if not msg.get("more_body", False):
                    break
            elif msg["type"] == "http.disconnect":
                return

        fwd_headers: list[tuple[str, str]] = []
        for k_b, v_b in scope.get("headers", []):
            k = k_b.decode("latin-1")
            if k.lower() in HOP_BY_HOP_HEADERS:
                continue
            fwd_headers.append((k, v_b.decode("latin-1")))

        try:
            resp = await client.request(
                method=method,
                url=url_path,
                headers=fwd_headers,
                content=b"".join(body_chunks),
            )
        except Exception as exc:
            err_body = json.dumps({"detail": f"Upstream proxy error: {exc}"}).encode()
            await send(
                {
                    "type": "http.response.start",
                    "status": 502,
                    "headers": [(b"content-type", b"application/json"), (b"content-length", str(len(err_body)).encode())],
                }
            )
            await send({"type": "http.response.body", "body": err_body})
            return

        resp_headers: list[tuple[bytes, bytes]] = []
        for k, v in resp.headers.multi_items():
            if k.lower() in HOP_BY_HOP_HEADERS:
                continue
            resp_headers.append((k.encode("latin-1"), v.encode("latin-1")))
        resp_headers.append((b"content-length", str(len(resp.content)).encode("latin-1")))

        await send({"type": "http.response.start", "status": resp.status_code, "headers": resp_headers})
        await send({"type": "http.response.body", "body": resp.content})

    async def _handle_ws(self, scope: dict[str, Any], receive: Any, send: Any) -> None:
        connect_msg = await receive()
        if connect_msg["type"] != "websocket.connect":
            return

        path = scope["path"]
        qs_bytes = scope.get("query_string", b"")
        qs_str = qs_bytes.decode("latin-1")
        params = parse_qs(qs_str)

        def get_int(name: str, default: int) -> int:
            try:
                return int(params.get(name, [str(default)])[0])
            except (ValueError, IndexError):
                return default

        target_w, target_h = clamp_stream_dimensions(get_int("w", 720), get_int("h", 448))
        quality = clamp_quality(get_int("q", 45))
        fps = max(1, min(30, get_int("fps", 15)))
        proto = params.get("proto", ["raw_jpeg"])[0]
        if proto not in ("raw_jpeg", "delta_v1"):
            proto = "raw_jpeg"

        upstream_url = f"{self.upstream_ws}{path}?{qs_str}" if qs_str else f"{self.upstream_ws}{path}"

        try:
            upstream_ws = await websockets.connect(
                upstream_url,
                max_size=4 * 1024 * 1024,
                ping_interval=15,
                ping_timeout=15,
            )
        except Exception as exc:
            log.warning("Upstream WS connect failed (%s): %s", path, exc)
            await send({"type": "websocket.close", "code": 1011, "reason": str(exc)[:120]})
            return

        await send({"type": "websocket.accept"})
        log.info(
            "WS bridged: target=%dx%d q=%d fps=%d proto=%s -> %s",
            target_w,
            target_h,
            quality,
            fps,
            proto,
            path,
        )

        frame_cache = ResolutionFrameCache(target_w, target_h)
        pending_dirty_mask = bytearray(frame_cache.cols * frame_cache.rows)
        seq = 0
        last_sent_seq = 0
        ack_seq = 0
        in_flight = False
        in_flight_since = 0.0
        needs_keyframe = True
        got_first_frame = asyncio.Event()
        client_take_over = False
        send_lock = asyncio.Lock()
        state_lock = asyncio.Lock()
        closed = False
        last_tx_at = time.monotonic()
        min_interval = 1.0 / float(fps)
        last_frame_sent_at = 0.0

        async def send_downstream_text(text: str) -> None:
            nonlocal last_tx_at
            async with send_lock:
                if closed:
                    return
                await send({"type": "websocket.send", "text": text})
                last_tx_at = time.monotonic()

        async def send_downstream_bytes(data: bytes) -> None:
            nonlocal last_tx_at
            async with send_lock:
                if closed:
                    return
                await send({"type": "websocket.send", "bytes": data})
                last_tx_at = time.monotonic()

        async def maybe_push_delta(now: float) -> None:
            nonlocal seq, last_sent_seq, in_flight, in_flight_since, needs_keyframe, last_frame_sent_at
            pkt: bytes | None = None
            async with state_lock:
                if frame_cache.curr_img is None:
                    return
                if last_frame_sent_at > 0.0 and (now - last_frame_sent_at) < min_interval and not needs_keyframe:
                    return
                if in_flight:
                    if (now - in_flight_since) < 1.5:
                        return
                    if ack_seq != last_sent_seq:
                        needs_keyframe = True
                    in_flight = False

                force_full = needs_keyframe or last_sent_seq == 0
                next_seq = seq + 1
                base_seq = 0 if force_full else ack_seq
                pkt = frame_cache.encode_for_mask(
                    dirty_mask=pending_dirty_mask,
                    seq=next_seq,
                    base_seq=base_seq,
                    quality=quality,
                    force_full=force_full,
                )
                if pkt is not None:
                    seq = next_seq
                    last_sent_seq = next_seq
                    needs_keyframe = False
                    in_flight = True
                    in_flight_since = now
                    last_frame_sent_at = now
                    pending_dirty_mask[:] = bytes(len(pending_dirty_mask))
            if pkt is not None:
                await send_downstream_bytes(pkt)

        async def upstream_to_downstream() -> None:
            nonlocal last_frame_sent_at
            async for msg in upstream_ws:
                if isinstance(msg, str):
                    await send_downstream_text(msg)
                    continue

                if msg.startswith(b"BS"):
                    got_first_frame.set()
                    await send_downstream_bytes(msg)
                    continue

                now = time.monotonic()
                try:
                    src_img = decode_jpeg_to_rgb(msg)
                except Exception as exc:
                    log.warning("Invalid upstream JPEG (%d B): %s", len(msg), exc)
                    continue

                got_first_frame.set()

                if proto == "raw_jpeg":
                    if last_frame_sent_at > 0.0 and (now - last_frame_sent_at) < min_interval:
                        continue
                    last_frame_sent_at = now
                    if src_img.size != (target_w, target_h):
                        from PIL import Image
                        out_img = src_img.resize((target_w, target_h), Image.Resampling.BILINEAR)
                    else:
                        out_img = src_img
                    out_jpeg = encode_baseline_jpeg(out_img, quality=quality)
                    await send_downstream_bytes(out_jpeg)
                else:
                    async with state_lock:
                        dirty_mask = frame_cache.update(src_img)
                        or_masks(pending_dirty_mask, dirty_mask)
                    await maybe_push_delta(now)

        async def downstream_to_upstream() -> None:
            nonlocal ack_seq, in_flight, needs_keyframe, client_take_over, closed
            while True:
                ev = await receive()
                etype = ev["type"]
                if etype == "websocket.disconnect":
                    closed = True
                    break
                if etype != "websocket.receive":
                    continue
                if ev.get("bytes") is not None:
                    await upstream_ws.send(ev["bytes"])
                    continue
                txt = ev.get("text")
                if not txt:
                    continue
                try:
                    parsed = json.loads(txt)
                except json.JSONDecodeError:
                    await upstream_ws.send(txt)
                    continue

                mtype = parsed.get("type")
                if mtype == "ack":
                    s = parsed.get("seq")
                    if isinstance(s, int) and s > ack_seq:
                        async with state_lock:
                            ack_seq = s
                            if ack_seq >= last_sent_seq:
                                in_flight = False
                        await maybe_push_delta(time.monotonic())
                    continue
                if mtype == "keyframe_req":
                    async with state_lock:
                        needs_keyframe = True
                        in_flight = False
                    await maybe_push_delta(time.monotonic())
                    await upstream_ws.send(txt)
                    continue
                if mtype == "take_over" and isinstance(parsed.get("active"), bool):
                    client_take_over = parsed["active"]

                await upstream_ws.send(txt)

        async def initial_nudge_and_noop() -> None:
            # If the real server is static on connect, nudge CDP once without scrolling
            # so the viewer receives initial status JSON + first frame promptly.
            with contextlib.suppress(asyncio.TimeoutError):
                await asyncio.wait_for(got_first_frame.wait(), timeout=0.5)
            if not got_first_frame.is_set() and not client_take_over:
                self._nudge_toggle = 1 - self._nudge_toggle
                nx = 360 if self._nudge_toggle == 0 else 420
                with contextlib.suppress(Exception):
                    await upstream_ws.send(json.dumps({"type": "take_over", "active": True}))
                    await upstream_ws.send(
                        json.dumps({"type": "mouse", "eventType": "mouseMoved", "x": nx, "y": 22})
                    )
                    await upstream_ws.send(json.dumps({"type": "take_over", "active": False}))

            while True:
                await asyncio.sleep(2.0)
                if proto == "delta_v1":
                    now = time.monotonic()
                    await maybe_push_delta(now)
                    if (now - last_tx_at) >= 20.0:
                        noop = encode_delta_packet(
                            FRAME_NOOP_SYNC, seq=last_sent_seq, base_seq=last_sent_seq, rects=()
                        )
                        await send_downstream_bytes(noop)

        tasks = [
            asyncio.create_task(upstream_to_downstream()),
            asyncio.create_task(downstream_to_upstream()),
            asyncio.create_task(initial_nudge_and_noop()),
        ]
        try:
            _, pending = await asyncio.wait(tasks, return_when=asyncio.FIRST_COMPLETED)
            for p in pending:
                p.cancel()
            await asyncio.gather(*pending, return_exceptions=True)
        finally:
            async with send_lock:
                closed = True
                with contextlib.suppress(Exception):
                    await send({"type": "websocket.close", "code": 1000})
            with contextlib.suppress(Exception):
                await upstream_ws.close()


def main() -> None:
    parser = argparse.ArgumentParser(description="LAN bridging proxy to real Bubstal Ops server")
    parser.add_argument("--bind", default="0.0.0.0")
    parser.add_argument("--port", type=int, default=8787)
    parser.add_argument("--upstream-http", default="http://100.64.0.19:8787")
    parser.add_argument("--upstream-ws", default="ws://100.64.0.19:8787")
    args = parser.parse_args()

    app = BridgeProxyApp(args.upstream_http, args.upstream_ws)
    uvicorn.run(
        app,
        host=args.bind,
        port=args.port,
        ws_ping_interval=15,
        ws_ping_timeout=15,
        log_level="info",
    )


if __name__ == "__main__":
    main()
