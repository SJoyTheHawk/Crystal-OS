# ESP32-P4 ↔ Tailscale EC2 Networking & Proxy Guide

> **Audience**: Hardware & Firmware Engineers bringing up the ESP32-P4 Browser Streaming Thin Client  
> **Related Spec**: [`docs/ESP32_P4_STREAMING_SPEC.md`](./ESP32_P4_STREAMING_SPEC.md)  
> **Target Backend**: Bubstal Ops FastAPI Server (`http://100.64.0.19:8787`, inside private Tailscale CGNAT)

---

## 1. Why a Proxy or Gateway Is Required

The Bubstal Ops Central Server runs on EC2 and binds to a private **Tailscale** network (`100.64.0.19:8787`) rather than the public internet.

- **Electron Desktop Clients** run on macOS/Windows machines that have the official Tailscale client installed, so they can dial `100.64.0.19:8787` directly.
- **ESP32-P4** runs **ESP-IDF (FreeRTOS + lwIP)** and **does not** have an official Tailscale daemon. From a standard office/home Wi-Fi or Ethernet LAN (`192.168.x.x` / `10.0.x.x`), packets destined for `100.64.0.19` have no route to the Tailscale overlay network.

```text
[ESP32-P4 on LAN]                  [MacBook / Gateway]                [EC2 Server]
  192.168.1.88   ──(LAN HTTP/WS)──▶ 192.168.1.50:8787  ──(Tailscale)──▶ 100.64.0.19:8787
```

> **Critical Rule**: On the ESP32-P4 firmware, **never** configure `localhost` or `127.0.0.1` as the server host—on the microcontroller, `127.0.0.1` refers to the ESP32-P4 itself. Always use your **MacBook's LAN IP** (e.g., `192.168.1.50`) during development, or the **LAN Gateway IP** in production.

---

## 2. Development Setup: MacBook as a LAN-to-Tailscale Proxy

Your development MacBook is connected to **both** your local Wi-Fi/Ethernet LAN and Tailscale (`100.64.0.x`), making it an ideal zero-config bridge for both:
- `POST /api/v1/agent/browser/stream-ticket` (HTTP/1.1)
- `WS /api/v1/agent/browser/stream?ticket=...&w=800&h=480&q=45&fps=15` (WebSocket upgrade)

### 2.1 Find Your MacBook's LAN IP
Run on your MacBook:
```bash
ipconfig getifaddr en0   # Wi-Fi interface (or en1 / en5 for USB-C Ethernet)
```
Verify Tailscale connectivity from the MacBook first:
```bash
curl -i http://100.64.0.19:8787/health
```

### 2.2 Proxy Options (Pick One)

#### Option A — `socat` (Simplest TCP Tunnel, Zero Config)
`socat` forwards raw TCP bytes transparently, so HTTP `POST` and WebSocket `Upgrade: websocket` work without buffering or header rewriting.
```bash
brew install socat
socat TCP-LISTEN:8787,bind=0.0.0.0,fork,reuseaddr TCP:100.64.0.19:8787
```
- **Pros**: Zero HTTP/WS buffering, minimal latency (`< 1 ms` overhead), easy to stop with `Ctrl+C`.
- **Cons**: No TLS termination (uses plain `http://` + `ws://` on the local LAN hop).

#### Option B — `caddy` (Clean HTTP + WebSocket Reverse Proxy)
`caddy` handles WebSocket upgrades natively and can optionally serve local `wss://` with an internal cert.
```bash
brew install caddy
caddy reverse-proxy --from :8787 --to http://100.64.0.19:8787
```

#### Option C — `nginx` (Production-Like Buffering Control)
If testing with `nginx`, **disable proxy buffering** and set long WebSocket read timeouts so JPEG frames are not delayed or dropped after 60s of idle:
```nginx
server {
    listen 8787;
    location / {
        proxy_pass http://100.64.0.19:8787;
        proxy_http_version 1.1;
        proxy_set_header Upgrade $http_upgrade;
        proxy_set_header Connection "upgrade";
        proxy_set_header Host $host;
        proxy_buffering off;
        proxy_read_timeout 3600s;
        proxy_send_timeout 3600s;
    }
}
```

### 2.3 Verify the Proxy Before Flashing ESP32-P4
Test from another device (or using your MacBook's LAN IP `192.168.1.50`):
```bash
# 1. Verify HTTP ticket endpoint is reachable via LAN IP
curl -s -X POST http://192.168.1.50:8787/api/v1/agent/browser/stream-ticket \
  -H "Authorization: Bearer <YOUR_JWT>" \
  -H "Content-Type: application/json" -d '{}'
```

### 2.4 ESP32-P4 Firmware Dev Configuration (`menuconfig` / `sdkconfig`)
Point the ESP32-P4 firmware at the MacBook's LAN IP:
```c
#define BUBSTAL_SERVER_HTTP_BASE "http://192.168.1.50:8787"
#define BUBSTAL_SERVER_WS_BASE   "ws://192.168.1.50:8787"
```

---

## 3. Common Development Pitfalls & Troubleshooting

| Symptom on ESP32-P4 | Likely Cause | Fix |
|---|---|---|
| `ECONNREFUSED` or TCP timeout to `192.168.1.50:8787` | macOS Firewall blocking incoming connections, or proxy bound to `127.0.0.1` | Bind proxy to `0.0.0.0:8787`; allow `socat`/`caddy` in **System Settings → Network → Firewall** |
| MacBook and ESP32-P4 cannot ping each other | Router **AP Client Isolation** enabled, or ESP32-P4 is on a Guest SSID / 2.4GHz vs different VLAN | Put both on the same non-guest LAN/VLAN with client isolation disabled |
| `403` / WS close `4401` on `/browser/stream` | `stream-ticket` expired (`> 30s`) or reused after a dropped connection | Always call `POST /stream-ticket` fresh right before every `esp_websocket_client_start()` |
| Stream freezes after ~60s of no browser activity | Proxy idle timeout or NAT table expiry | Enable `esp_websocket_client` ping (`ping_interval_sec = 15`) and set `proxy_read_timeout 3600s` |
| MacBook IP changes after reboot | DHCP lease rotated | Reserve a static DHCP lease for the dev MacBook, or use mDNS (`<macbook-name>.local`) if `CONFIG_LWIP_DNS_SUPPORT_MDNS_QUERIES` is enabled |

---

## 4. Production / Office Deployment Architectures

In production, ESP32-P4 devices must **not** depend on a developer's MacBook. Choose one of the following three patterns:

### Pattern 1 — LAN Tailscale Subnet Router (Recommended for Office / Warehouse)
Deploy a dedicated always-on gateway on the same LAN as the ESP32-P4 displays (e.g., **GL.iNet Flint/Beryl router**, **Raspberry Pi**, or a **mini Linux box**):
1. Install Tailscale on the gateway and advertise the local LAN or route to EC2 (`tailscale up --advertise-routes=192.168.10.0/24` or run `caddy`/`nginx` on the gateway forwarding `:8787` → `100.64.0.19:8787`).
2. **Advantage**: ESP32-P4 stays ultra-simple (zero VPN overhead on MCU), works with standard Ethernet/Wi-Fi, and multiple ESP32-P4 units share one gateway.

### Pattern 2 — On-Device WireGuard Tunnel (`esp_wireguard`)
Run WireGuard directly on the ESP32-P4 using ESP-IDF's `esp_wireguard` component, peering with a WireGuard endpoint on EC2:
- **Advantage**: Works on any remote Wi-Fi network without a local gateway.
- **Trade-off**: Consumes ~15–20 KB extra SRAM + CPU cycles for ChaCha20-Poly1305 encryption (minimal impact on dual-core 400 MHz ESP32-P4, but requires per-device key provisioning).

### Pattern 3 — Dedicated Reverse Proxy with mTLS (`wss://`)
Expose an `nginx`/`Caddy` reverse proxy on EC2 with **Mutual TLS (mTLS)** client certificates burned into each ESP32-P4's NVS/flash partition, restricting access exclusively to `/api/v1/agent/browser/stream-ticket` and `/api/v1/agent/browser/stream`.

---

## 5. Firmware Reconnect & Network Watchdog Flow

Because Wi-Fi/Tailscale links can blip, the ESP32-P4 `net_watchdog` task should implement this deterministic state machine:

```text
[NET_DOWN] ──(IP_EVENT_GOT_IP)──▶ [FETCH_TICKET]
                                      │
                     ┌──(HTTP 200)────┴────(HTTP err / timeout)──┐
                     ▼                                           ▼
             [WS_CONNECTING]                            [BACKOFF_WAIT]
                     │                                  (1s→2s→4s→15s)
         ┌──(WS_CONNECTED)──┐                                    ▲
         ▼                  ▼ (WS_DISCONNECTED / error)──────────┘
    [STREAMING] ────────────┘
```

- **Keep-Alive**: Configure `esp_websocket_client_config_t.ping_interval_sec = 15` and `network_timeout_ms = 5000`.
- **Ticket Refresh**: Never cache `ticket` across reconnects—always request a fresh one in `[FETCH_TICKET]`.
