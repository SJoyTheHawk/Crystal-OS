#!/usr/bin/env python3
"""Local Milestone 2/3 mock server for ESP32-P4 hardware streaming tests (no Chromium required)."""

from __future__ import annotations

import argparse
import asyncio
from pathlib import Path
import socket
import sys
import time

SERVER_ROOT = Path(__file__).resolve().parents[1] / "server" / "bubstal_ops_server"
if str(SERVER_ROOT) not in sys.path:
    sys.path.insert(0, str(SERVER_ROOT))

import uvicorn  # noqa: E402
from app.auth import create_dev_jwt  # noqa: E402
from app.config import Settings  # noqa: E402
from app.main import create_app  # noqa: E402


def _detect_lan_ip() -> str:
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        sock.connect(("192.0.2.1", 80))
        ip = sock.getsockname()[0]
        if ip and not ip.startswith("127."):
            return ip
    except OSError:
        pass
    finally:
        sock.close()
    return "<YOUR-MACBOOK-LAN-IP>"


async def _cursor_demo_loop(app, interval_sec: float = 1.5) -> None:
    points = [
        (320, 240, "move", "Scanning orders"),
        (610, 410, "click", "Select ORD-2026-1043"),
        (980, 240, "type", "Await 2FA OTP"),
        (1020, 340, "click", "Verify & Continue"),
    ]
    idx = 0
    while True:
        await asyncio.sleep(interval_sec)
        srv = app.state.bubstal
        if srv.input_router.take_over_active:
            continue
        x, y, action, label = points[idx % len(points)]
        idx += 1
        await srv.cursor_bus.publish(x=x, y=y, action=action, label=label, ts=int(time.time() * 1000))


def main() -> None:
    parser = argparse.ArgumentParser(description="Bubstal Ops local mock streaming server for ESP32-P4 bring-up")
    parser.add_argument("--host", default="0.0.0.0")
    parser.add_argument("--port", type=int, default=8787)
    parser.add_argument("--fps", type=float, default=15.0)
    parser.add_argument("--jwt-secret", default="bubstal-dev-secret-change-me-32bytes")
    args = parser.parse_args()

    cfg = Settings(
        host=args.host,
        port=args.port,
        jwt_secret=args.jwt_secret,
        browser_backend="synthetic",
        max_fps=args.fps,
    )
    app = create_app(cfg)
    srv = app.state.bubstal
    freeze_state = {"frozen": False, "last_img": None}
    orig_render = srv.browser.render_frame

    def maybe_frozen_render():
        if freeze_state["frozen"] and freeze_state["last_img"] is not None:
            return freeze_state["last_img"]
        img = orig_render()
        freeze_state["last_img"] = img
        return img

    srv.browser.render_frame = maybe_frozen_render

    from starlette.responses import JSONResponse
    from starlette.routing import Route

    async def debug_freeze(request):
        q = request.query_params.get("active")
        if q is not None:
            freeze_state["frozen"] = q.lower() in ("1", "true", "yes", "on")
        return JSONResponse({"frozen": freeze_state["frozen"]})

    async def debug_stats(_):
        viewers = [
            {
                "id": v.viewer_id[:8],
                "proto": v.config.proto,
                "seq": v.seq,
                "last_sent_seq": v.last_sent_seq,
                "last_acked_seq": v.last_acked_seq,
                "in_flight": v.in_flight,
            }
            for v in srv.hub._viewers.values()
        ]
        return JSONResponse({"frozen": freeze_state["frozen"], "viewers": viewers})

    app.router.routes.extend([
        Route("/debug/freeze", debug_freeze, methods=["POST", "GET"]),
        Route("/debug/stats", debug_stats, methods=["GET"]),
    ])

    dev_jwt = create_dev_jwt(cfg.jwt_secret, subject="esp32-p4-mock", ttl_sec=86400)
    lan_ip = _detect_lan_ip()

    print("Bubstal Ops Mock Server starting:")
    print(f"  Viewer URL (Mac) : http://127.0.0.1:{args.port}/viewer")
    print(f"  ESP32-P4 BaseURL : http://{lan_ip}:{args.port}")
    print(f"  Ticket API       : POST http://{lan_ip}:{args.port}/api/v1/agent/browser/stream-ticket")
    print(f"  Dev JWT          : {dev_jwt}")

    config = uvicorn.Config(
        app,
        host=args.host,
        port=args.port,
        log_level="info",
        ws_ping_interval=15.0,
        ws_ping_timeout=15.0,
        proxy_headers=True,
    )
    server = uvicorn.Server(config)

    async def runner() -> None:
        cursor_task = asyncio.create_task(_cursor_demo_loop(app))
        try:
            await server.serve()
        finally:
            cursor_task.cancel()

    asyncio.run(runner())


if __name__ == "__main__":
    main()
