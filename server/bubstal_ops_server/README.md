# Bubstal Ops Server Backend

Remote Chromium (`1280×800`) streaming, authentication, AI cursor bus, human Take-Over input router, and `16×16` macroblock `delta_v1` changed-pixel encoder for ESP32-P4 Crystal OS thin clients and desktop viewers.

## Quick Start (Local Synthetic Mode — Zero Chromium Required)

Using the ESP-IDF Python environment (which already provides Starlette, Uvicorn, WebSockets, Pillow, PyJWT, Pydantic, and Pytest):

```bash
cd server/bubstal_ops_server
PYTHONPATH=. /Users/szemy/.espressif/tools/python/v6.1/venv/bin/python -m uvicorn app.main:app \
  --host 0.0.0.0 --port 8787 --ws-ping-interval 15 --ws-ping-timeout 15 --proxy-headers
```

## Connecting ESP32-P4 via LAN Proxy to Tailscale EC2 (`100.64.0.19:8787`)

Because the ESP32-P4 does not run a Tailscale daemon, run a LAN-to-Tailscale proxy on your MacBook (e.g., `socat` or `caddy`) and configure the ESP32-P4 with `http://<MACBOOK_LAN_IP>:8787` (never `127.0.0.1`):

```bash
socat TCP-LISTEN:8787,bind=0.0.0.0,fork,reuseaddr TCP:100.64.0.19:8787
# or
caddy reverse-proxy --from :8787 --to http://100.64.0.19:8787
```

Open the built-in debug console in a browser:
`http://localhost:8787/viewer`

Or run the Milestone 2/3 hardware mock server from the repo root:

```bash
/Users/szemy/.espressif/tools/python/v6.1/venv/bin/python tools/bubstal_mock_server.py --port 8787
```

## Live Chromium CDP Mode (EC2 / Host Browser)

```bash
pip install -e ".[cdp,fast]"
playwright install chromium
BUBSTAL_BROWSER_BACKEND=cdp \
BUBSTAL_JWT_SECRET="replace-with-32-byte-secret" \
uvicorn app.main:app --host 0.0.0.0 --port 8787
```

## Environment Variables

| Variable | Default | Description |
|---|---|---|
| `BUBSTAL_HOST` | `0.0.0.0` | Bind address |
| `BUBSTAL_PORT` | `8787` | HTTP / WebSocket listen port |
| `BUBSTAL_JWT_SECRET` | `bubstal-dev-secret-change-me` | HMAC-SHA256 secret for `Authorization: Bearer <JWT>` |
| `BUBSTAL_ALLOW_DEV_TOKEN` | `true` | Allow dev helper token minting on `/viewer` in local dev |
| `BUBSTAL_TICKET_TTL_SEC` | `30` | Single-use WebSocket ticket lifetime (seconds) |
| `BUBSTAL_BROWSER_BACKEND` | `synthetic` | `synthetic` (built-in test browser) or `cdp` (Playwright Chromium) |
| `BUBSTAL_INITIAL_URL` | `https://example.com` | Initial Chromium URL when `cdp` backend starts |
| `BUBSTAL_CDP_HEADLESS` | `true` | Run Chromium headless |
| `BUBSTAL_DELTA_FULL_FALLBACK_RATIO` | `0.55` | Emit `FULL` keyframe if changed macroblocks exceed ratio |
| `BUBSTAL_DELTA_MAX_RECTS` | `8` | Maximum dirty rectangles per `DELTA_RECTS` packet |

## Running Tests

```bash
cd server/bubstal_ops_server
PYTHONPATH=. /Users/szemy/.espressif/tools/python/v6.1/venv/bin/pytest -v tests
```
