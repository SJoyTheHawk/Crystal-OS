from __future__ import annotations

import pytest
from starlette.testclient import TestClient
from starlette.websockets import WebSocketDisconnect

from app.auth import create_dev_jwt
from app.config import Settings
from app.frame_pipeline import FRAME_FULL, decode_delta_packet, is_baseline_sof0_420
from app.main import create_app


def _make_test_settings() -> Settings:
    return Settings(
        jwt_secret="e2e-test-secret-32-bytes-minimum!",
        browser_backend="synthetic",
        max_fps=10.0,
    )


def test_http_ticket_and_ws_delta_stream_e2e() -> None:
    cfg = _make_test_settings()
    app = create_app(cfg)
    token = create_dev_jwt(cfg.jwt_secret)

    with TestClient(app) as client:
        # 1. Unauthorized ticket request fails 401.
        r_unauth = client.post("/api/v1/agent/browser/stream-ticket", json={})
        assert r_unauth.status_code == 401

        # 2. Authorized ticket request succeeds 200.
        r_tick = client.post(
            "/api/v1/agent/browser/stream-ticket",
            headers={"Authorization": f"Bearer {token}"},
            json={},
        )
        assert r_tick.status_code == 200
        ticket = r_tick.json()["ticket"]

        # 3. Connect WS with ticket -> receive status + FULL binary packet, send ACK & Take-Over.
        with client.websocket_connect(
            f"/api/v1/agent/browser/stream?ticket={ticket}&w=720&h=448&q=45&fps=15&proto=delta_v1"
        ) as ws:
            got_status = False
            got_full = False
            for _ in range(10):
                msg = ws.receive()
                if "text" in msg and msg["text"] is not None:
                    import json
                    obj = json.loads(msg["text"])
                    if obj.get("type") == "status":
                        assert obj["connected"] is True
                        got_status = True
                elif "bytes" in msg and msg["bytes"] is not None:
                    pkt = decode_delta_packet(msg["bytes"])
                    assert pkt.frame_type == FRAME_FULL
                    assert pkt.seq == 1
                    assert is_baseline_sof0_420(pkt.rects[0].jpeg)
                    ws.send_json({"type": "ack", "seq": pkt.seq})
                    got_full = True
                if got_status and got_full:
                    break

            assert got_status and got_full

            # Test Take-Over and cursor bus.
            ws.send_json({"type": "take_over", "active": True})
            ws.send_json({"type": "mouse", "eventType": "mousePressed", "x": 640, "y": 400, "button": "left", "clickCount": 1})
            ws.send_json({"type": "key", "eventType": "keyDown", "key": "5", "code": "Digit5", "text": "5"})
            ws.send_json({"type": "ping", "ts": 12345})

            r_to = client.get("/api/v1/agent/browser/take-over")
            assert r_to.status_code == 200
            assert r_to.json()["active"] is True

            r_cur = client.post(
                "/api/v1/agent/browser/cursor",
                json={"x": 9999, "y": -5, "action": "click", "label": "Verify"},
            )
            assert r_cur.status_code == 200
            assert r_cur.json()["x"] == 1279 and r_cur.json()["y"] == 0

        # 4. Reusing the same single-use ticket fails.
        with pytest.raises((WebSocketDisconnect, Exception)):
            with client.websocket_connect(
                f"/api/v1/agent/browser/stream?ticket={ticket}&w=720&h=448&q=45&fps=15"
            ):
                pass
