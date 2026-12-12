# Bubstal Ops — Server Backend & ESP32-P4 Streaming Implementation Plan

> **Branch:** `BubstalOps`  
> **Reference Specs:** [`ESP32_P4_STREAMING_SPEC.md`](ESP32_P4_STREAMING_SPEC.md) · [`ESP32_P4_NETWORKING_GUIDE.md`](ESP32_P4_NETWORKING_GUIDE.md)  
> **Target Device:** Waveshare **ESP32-P4-WIFI6-Touch-LCD-4B** (`720 × 720` MIPI-DSI JD9365DA, GT911 touch, IP101 Ethernet + ESP32-C6 Wi-Fi 6, 32 MB PSRAM)  
> **Crystal OS Stack:** **ESP-IDF 6.1.1** · **LVGL 8.4.0** · **esp-brookesia 0.4.2** · **Personal & Kiosk dual-mode**

---

## 1. Purpose & Scope

This document defines the engineering plan to build:
1. **The Bubstal Ops Server Backend Software Suite** — headless Chromium (`1280×800`) CDP capture, ticket authentication, WebSocket fan-out, AI cursor/DevTools relay, human Take-Over input injection, and a **changed-pixel (dirty-rect) delta video pipeline** inspired by inter-frame video compression (like MP4 P-frames conceptually, without literal H.264/MP4).
2. **The ESP32-P4 Crystal OS Client App** (implemented on branch `BubstalOps`) — a **native C++ `CrystalApp` component** (not a Lua app) using the P4 hardware JPEG decoder, L2 cache sync, WebSocket client, and an LVGL 8.4 streaming interface tailored to the `720 × 720` Crystal OS display.
3. **Local Mock & Test Tooling** — a host-side mock server and protocol test suite so firmware and backend delta compression can be verified before EC2 deployment.

---

## 2. Spec Reconciliation with Crystal OS Reality

`ESP32_P4_STREAMING_SPEC.md` was written for a generic `800×480` / LVGL v9 / ESP-IDF v5.4 target. Before writing code on `BubstalOps`, the following hardware and software differences in Crystal OS must be reconciled:

| Area | Generic Spec (`ESP32_P4_STREAMING_SPEC.md`) | Actual Crystal OS Baseline (`BubstalOps`) | Planned Adaptation |
|---|---|---|---|
| **Display Panel** | `800×480` (5:3) or `1024×600` | **`720×720` (1:1)** MIPI-DSI (`JD9365DA`) via `crystal_board_p4` | Stream **`720×448`** (`45 × 28` 16-px MCUs; aspect `1.607` vs `1280×800` `1.600`, `<0.5%` error) into a dedicated viewport; use remaining `272 px` vertical space for non-occluding Top HUD + Bottom Control/OTP Dock |
| **LVGL Version** | LVGL v9.x | **LVGL 8.4.0** (`esp-brookesia 0.4.2` + `esp_lv_adapter`) | Use LVGL 8.4 APIs (`lv_img_t`, `lv_img_dsc_t`, `lv_img_cache_invalidate_src`, `lv_obj_invalidate_area`, `lv_anim_t`) and `bsp_display_lock()` / `lv_timer_t` synchronization |
| **ESP-IDF** | v5.4+ | **ESP-IDF 6.1.1** (`esp_driver_jpeg`, `esp_driver_ppa`, `esp_http_client`, `cjson`) | Add `espressif/esp_websocket_client` for `esp32p4` in `main/idf_component.yml` (or component `idf_component.yml`) |
| **JPEG Decoding** | `driver/jpeg_decode.h` (HW) | `video_app` currently uses `esp_new_jpeg` (SW) | Use **`driver/jpeg_decode.h` (HW JPEG Decoder)** + `esp_cache_msync()` in the streaming app for `< 5 ms` decode latency; verify `RGB565` byte order (`LV_COLOR_16_SWAP`) on JD9365DA |
| **Networking** | Raw Ethernet / `esp_hosted` + direct Tailscale or `wss://` | `crystal_hal` (`crystal_network_policy.hpp`) prefers IP101 Ethernet over C6 Wi-Fi; **no Tailscale daemon on ESP32-P4** | Connect ESP32-P4 over LAN (`http://`+`ws://` or `https://`+`wss://`) to a **LAN Proxy Server** (`socat`/`caddy`/`nginx` on dev MacBook or LAN gateway) bridging to the backend (`100.64.0.19:8787`); runtime-configurable base URL in `CrystalState` NVS; `ping_interval_sec = 15` + `NOOP_SYNC` keep-alive |
| **App Lifecycle** | Standalone `app_main()` | `CrystalApp` + `crystal_registry` (Personal & optional Kiosk mode) | Implement as P4-only `components/bubstal_ops_app/`, registered in `main/main.cpp` and selectable as a Personal app card or `--mode kiosk --app bubstal_ops` |

---

## 3. Changed-Pixel ("MP4-Like") Delta Frame Architecture

### 3.1 Why Dirty-Tile JPEG Instead of Literal MP4 / H.264

Using MP4/H.264 as a *reference* for sending **only changed pixels** is the right bandwidth intuition, but literal H.264/MP4 is a poor fit for ESP32-P4 remote browser control:
1. **No HW H.264 Decoder on ESP32-P4:** ESP32-P4 integrates a hardware H.264 *encoder*, not a hardware H.264 *decoder*. Software H.264 decoding (`esp_h264`) consumes heavy CPU, introduces multi-frame buffering latency, and degrades crisp 1-px browser text / CAPTCHAs.
2. **Dependency Chains Break Frame Dropping:** H.264 P/B-frames require strict sequential decoding of every frame since the last IDR keyframe; dropping a frame during Wi-Fi jitter corrupts the stream until the next GOP.
3. **16×16 HW JPEG Sub-Rects Fit P4 Silicon Naturally:** ESP32-P4's HW JPEG decoder natively decodes **any** 16-pixel-aligned Baseline SOF0 (`4:2:0`) JPEG rectangle in sub-millisecond time, and `esp_driver_ppa` / 2D-DMA / PSRAM stride copy composites it straight into a persistent framebuffer.

### 3.2 Dual-Mode Wire Protocol (`proto=raw_jpeg` and `proto=delta_v1`)

To verify the real server's output early while still supporting changed-pixel efficiency in production, the WebSocket endpoint supports `proto`:

- `proto=raw_jpeg` (**Phase 3 bring-up baseline**): Server sends raw `0xFF 0xD8 ... 0xFF 0xD9` full frames matching `ESP32_P4_STREAMING_SPEC.md` §4.3. Used first in Phase 3 to bring up the LAN proxy → real server path and observe the server's actual wire output before enabling delta framing.
- `proto=delta_v1` (**Phase 3C / production target**): Server sends framed binary packets containing either a `FULL` keyframe or `DELTA_RECTS` (changed 16×16-aligned regions only), enabled once the real server's `delta_v1` output and baseline streaming stability are verified.

#### Binary Packet Layout (`proto=delta_v1`)

```text
Offset  Size  Field         Description
------  ----  ------------  ----------------------------------------------------
0x00    2     magic         0x42 0x53 ("BS")
0x02    1     version       0x01
0x03    1     frame_type    0x01 = FULL, 0x02 = DELTA_RECTS, 0x03 = NOOP_SYNC
0x04    4     seq           uint32_t LE — monotonic server frame sequence (>= 1)
0x08    4     base_seq      uint32_t LE — 0 for FULL; required client seq for DELTA
0x0C    2     rect_count    uint16_t LE — 1 for FULL, 1..N for DELTA_RECTS
0x0E    2     flags         uint16_t LE — reserved (bit 0: keyframe_ack_req)
```

Followed by `rect_count` consecutive rectangle records:

```text
Offset  Size  Field         Description
------  ----  ------------  ----------------------------------------------------
0x00    2     x             uint16_t LE — pixel X (multiple of 16)
0x02    2     y             uint16_t LE — pixel Y (multiple of 16)
0x04    2     w             uint16_t LE — rect width (multiple of 16, > 0)
0x06    2     h             uint16_t LE — rect height (multiple of 16, > 0)
0x08    4     jpeg_len      uint32_t LE — byte length of Baseline SOF0 JPEG payload
0x0C    N     jpeg_bytes    Complete SOF0 4:2:0 JPEG (0xFF 0xD8 ... 0xFF 0xD9)
```

### 3.3 Server-Side Changed-Pixel Algorithm

For a `720×448` target stream, the frame is partitioned into a **`45 × 28` grid of `16×16` macroblocks** (`1,260` tiles):

1. **Block Diffing (Fast Vectorized Comparison):**
   - Decode incoming CDP screencast JPEG once using `pyturbojpeg`, downscale to target `(w, h)` (`720×448` for P4), and keep `curr_rgb` alongside `prev_rgb`.
   - Reshape `(H, W, 3)` into `(H//16, 16, W//16, 16, 3)` and compute per-block max absolute difference or mean-abs-diff against `prev_rgb`.
   - Apply a noise deadband (e.g., `MAD <= 2` or `< 4` pixels exceeding `diff > 8`) so sub-pixel anti-aliasing or JPEG recompression noise on static pages produces **0 dirty blocks**.
2. **Idle Suppression:**
   - If `0` blocks are dirty, emit **no binary frame** (`0 KB/s` video bandwidth while idle; AI cursor and status JSON continue independently).
3. **Per-Viewer Dirty-Mask Accumulation (Zero Desync Under Slow Networks):**
   - Instead of sending blind deltas that break if a client skips a frame, the server maintains a `pending_dirty_mask[45][28]` and `last_acked_seq` **per connected viewer**.
   - On every server frame tick, the global dirty mask is OR-ed (`viewer.dirty_mask |= frame_dirty_mask`) for every viewer.
   - A viewer is only pushed a new packet when its previous packet was ACKed (`{"type":"ack","seq":N}`) or within a bounded in-flight window (`in_flight == 0`, with a `500 ms` safety timeout).
   - **Result:** If a P4 over Wi-Fi/Tailscale skips 2 server ticks, the server automatically merges all pixels that changed across those 2 ticks into one clean delta against the client's exact framebuffer state!
4. **Rectangle Clustering & Full-Frame Fallback:**
   - Merge adjacent dirty `16×16` blocks into up to **`K = 8` axis-aligned bounding rectangles** (using greedy row-run / connected-component merging with small-gap coalescing when merging saves header/encode overhead).
   - If `dirty_area_ratio > 0.55` (e.g., page navigation or full-screen scroll) or `client.needs_keyframe` is set, emit a single **`FULL`** frame `(0, 0, 720, 448)`.
5. **Desync Recovery:**
   - If the P4 client ever receives a `DELTA_RECTS` where `packet.base_seq != client.last_applied_seq`, it discards the packet and sends `{"type":"keyframe_req","last_seq": client.last_applied_seq}`. Server clears `pending_dirty_mask` and sends a `FULL` keyframe immediately.
6. **Optional Phase 2+ Scroll Optimization (`COPY_RECT`):**
   - When scrolling a page, a `0x04 COPY_RECT` record `(src_x, src_y, dst_x, dst_y, w, h)` can shift existing framebuffer rows on the P4 via PPA/DMA and only JPEG-encode the newly revealed strip (~64 px tall). Planned as an additive v1.1 enhancement after `DELTA_RECTS` stabilizes.

### 3.4 Expected Bandwidth & Decode Savings (`720×448`)

| Page Activity | `raw_jpeg` @ 15 FPS | `delta_v1` @ 15 FPS | P4 HW JPEG Decode Time |
|---|---|---|---|
| **Static / Reading** | `~350 KB/s` | **`0 KB/s`** (no frame sent) | `0 ms` |
| **Blinking caret / OTP typing** | `~350 KB/s` | **`~4–12 KB/s`** (`32×32`–`128×64` rect) | `< 0.5 ms` |
| **AI cursor hover / button click** | `~350 KB/s` | **`~15–40 KB/s`** | `0.5–1.5 ms` |
| **Full page load / scroll** | `~450 KB/s` | `~30–45 KB` single `FULL` keyframe | `4–7 ms` |

---

## 4. Server Backend Software Suite Architecture

### 4.1 Proposed Repository Layout

To keep the Crystal OS firmware repo clean while developing both sides under `BubstalOps`, place the backend suite and host test tools in dedicated directories:

```text
server/bubstal_ops_server/
├── pyproject.toml                 # FastAPI, uvicorn, websockets, playwright, turbojpeg, numpy, pyjwt
├── README.md                      # Setup, EC2/local launch, env vars, Tailscale TLS notes
├── app/
│   ├── main.py                    # FastAPI app (:8787), lifespan startup/shutdown
│   ├── config.py                  # Settings (viewport 1280x800, JWT secret, ticket TTL, CORS)
│   ├── auth.py                    # JWT verification + 30s single-use ticket store (POST /stream-ticket)
│   ├── browser_manager.py         # Chromium CDP lifecycle, Page.startScreencast, URL/title, DevTools events
│   ├── frame_pipeline.py          # TurboJPEG decode, resize cache, 16x16 dirty-block diff & rect clustering
│   ├── input_router.py            # Take-Over arbiter + CDP Input.dispatchMouseEvent / dispatchKeyEvent
│   ├── cursor_bus.py              # Agent AI cursor webhook/IPC -> broadcast {type:"cursor"}
│   ├── ws_hub.py                  # Per-viewer WS loops, ticket consumption, dirty_mask accumulation, ACKs
│   └── web_console/               # Lightweight browser viewer & dirty-rect debug overlay (/viewer)
└── tests/
    ├── test_auth_tickets.py       # Single-use, expiry, 401/403/4401 checks
    ├── test_delta_encoder.py      # 16px alignment, idle suppression, rect merge, >55% FULL fallback
    └── test_input_mapping.py      # Coordinate clamping, key mapping, Take-Over gating

tools/
└── bubstal_mock_server.py         # Zero-Chromium local mock WS/ticket server for P4 Milestone 2 bring-up
```

### 4.2 Backend Components & Responsibilities

1. **Auth & Stream Ticket Service (`auth.py`)**:
   - `POST /api/v1/agent/browser/stream-ticket` validates `Authorization: Bearer <JWT>` (returning `401` on invalid/expired JWT, `503` if Chromium is down).
   - Generates a 32-byte URL-safe CSPRNG `ticket` stored in an in-memory TTL map (`expires_in = 30`).
   - WebSocket handshake atomically pops and validates `ticket`; invalid/expired/reused tickets close with HTTP `403` or WS close `4401`.
2. **Chromium CDP Browser Manager (`browser_manager.py`)**:
   - Launches/attaches to headless Chromium (`1280×800`) via Playwright / raw CDP.
   - Enables `Page.startScreencast(format="jpeg", quality=85, everyNthFrame=1)` and `Runtime.enable` / `Log.enable`.
   - Emits `{ "type": "status", "connected": true, "url": ..., "title": ... }` on navigation and `{ "type": "devtools", "source": ..., "level": "error", "text": ... }` on uncaught exceptions.
3. **Frame Transcoder & Delta Pipeline (`frame_pipeline.py`)**:
   - Decodes CDP frame once to RGB (`1280×800`).
   - Groups viewers by `(w, h)` (e.g., `720×448` for Crystal P4, `800×480` for generic P4, `1280×800` for Electron) so downscaling runs at most once per active resolution.
   - Runs 16×16 macroblock diffing against the resolution's `prev_rgb` and pushes dirty block bitmasks to each viewer's `ViewerSession`.
   - Encodes each viewer's accumulated dirty rects (or `FULL` frame) at that viewer's requested `q` (default `45`) with `TJFLAG_FASTUPSAMPLE` / `TJSAMP_420` (guaranteed Baseline SOF0 `4:2:0`, non-progressive, 16-px aligned).
4. **WebSocket Fan-Out Hub (`ws_hub.py`)**:
   - Endpoint: `ws(s)://<host>:8787/api/v1/agent/browser/stream?ticket=...&w=720&h=448&q=45&fps=15&proto=delta_v1`
   - Enforces per-viewer `fps` cap, per-viewer send queue (never blocking Chromium or Electron if P4 stalls), `ping`/`pong` heartbeat, and `ack` / `keyframe_req` handling.
5. **AI Cursor & Take-Over Input Router (`cursor_bus.py`, `input_router.py`)**:
   - Exposes internal HTTP/WS/Redis hook for `Hermes` / `@playwright/mcp` to publish `{ "type": "cursor", "x": ..., "y": ..., "action": ..., "label": ..., "ts": ... }`.
   - Accepts outbound `{ "type": "mouse", ... }` and `{ "type": "key", ... }` from authenticated viewers; clamps coordinates to `[0..1279, 0..799]` and forwards to CDP `Input.dispatchMouseEvent` / `Input.dispatchKeyEvent`.
   - Tracks `take_over` state (`{"type":"take_over","active":true|false}`) so the backend can pause automated agent clicks while the human operator solves a CAPTCHA/OTP.
6. **Web Viewer & Debug Overlay (`web_console/`)**:
   - Served on `/viewer` (using the same ticket/WS protocol) with an optional "Show Dirty Rects" toggle to visually verify changed-pixel encoding and measure bandwidth savings in real time.

---

## 5. ESP32-P4 Firmware Plan (`BubstalOps` Branch)

### 5.1 Component & Crystal OS Integration

Create a P4-only component `components/bubstal_ops_app/`:

```text
components/bubstal_ops_app/
├── CMakeLists.txt                 # Gated on IDF_TARGET == esp32p4; REQUIRES crystal_app crystal_http crystal_hal crystal_core esp_driver_jpeg esp_driver_ppa espressif__cjson espressif__esp_websocket_client
├── include/
│   ├── bubstal_ops_app.hpp        # CrystalApp subclass
│   ├── bubstal_proto.hpp          # delta_v1 binary parser + JSON message builders/parsers (host-testable!)
│   └── bubstal_decoder.hpp        # HW JPEG decode + PSRAM canvas compositor
└── src/
    ├── bubstal_ops_app.cpp        # LVGL 8.4 UI, HUD, AI cursor, OTP numpad, touch -> WS JSON
    ├── bubstal_proto.cpp          # Pure C++ protocol parser (unit-testable on host)
    ├── bubstal_decoder.cpp        # driver/jpeg_decode.h + esp_cache_msync + dirty-rect blit
    ├── bubstal_net.cpp            # crystal_http ticket fetch + esp_websocket_client + reconnect watchdog
    └── bubstal_icon.c             # Launcher icon (72x72 / 96x96 RGB565 matching Crystal OS style)
```

Wire into Crystal OS:
- **`main/idf_component.yml`**: Add `espressif/esp_websocket_client` gated on `if: "target == esp32p4"`.
- **`main/CMakeLists.txt`**:
  - Personal mode (`esp32p4`): append `bubstal_ops_app` to `CRYSTAL_APP_COMPONENTS`.
  - Kiosk mode (`esp32p4`): allow `CONFIG_CRYSTAL_KIOSK_APP == "bubstal_ops"` (`CRYSTAL_KIOSK_APP_BUBSTAL_OPS=1`).
- **`main/main.cpp`**: Add `make_bubstal_ops_app()` entry to `kApps[]` for `esp32p4`.

### 5.2 ESP32-P4 Hardware Decode & Framebuffer Compositor (`bubstal_decoder.cpp`)

1. **Buffer Allocation (in PSRAM, DMA-aligned)**:
   - `jpeg_rx_slot[2]` (`2 × 96 KB` via `jpeg_alloc_decoder_mem(..., JPEG_DEC_ALLOC_INPUT_BUFFER)`): Staging buffers for incoming WS binary packets (`raw_jpeg` or `delta_v1` payload).
   - `scratch_rgb565` (`720 × 448 × 2 = 645 KB` via `jpeg_alloc_decoder_mem(..., JPEG_DEC_ALLOC_OUTPUT_BUFFER)`): Target buffer for `jpeg_decoder_process()`.
   - `canvas_fb` (`720 × 448 × 2 = 645 KB` 16-byte aligned in PSRAM): Persistent LVGL `lv_img_dsc_t` backing buffer (`LV_IMG_CF_TRUE_COLOR`).
2. **Decode & Composite Flow (`decode_task`, Core 1, Priority 6)**:
   - On `ws_rx_task` completion of a WS binary frame:
     - If `raw_jpeg`: push to latest-frame-wins slot (drop older undecoded raw frame) and notify `decode_task`.
     - If `delta_v1`: validate `magic`, `version`, and `base_seq == expected_seq` (for `DELTA_RECTS`). If out-of-sync, discard and trigger `keyframe_req`; otherwise process sequentially.
   - Inside `decode_task`:
     - For each rect `(x, y, w, h, jpeg_ptr, jpeg_len)`:
       1. Copy/align JPEG slice into aligned input buffer if not already aligned, then call `esp_cache_msync(in_buf, aligned_len, ESP_CACHE_MSYNC_FLAG_DIR_C2M)`.
       2. Call `jpeg_decoder_process(jpgd_handle, &dec_cfg, in_buf, jpeg_len, scratch_rgb565, scratch_size, &out_size)`.
       3. Invalidate D-cache on `scratch_rgb565` (`ESP_CACHE_MSYNC_FLAG_DIR_M2C`) if CPU copies, OR use **PPA `SRM` / 2D-DMA** to blit `(w × h)` from `scratch_rgb565` to `canvas_fb + (y * 720 + x) * 2` (using `canvas_fb` stride `720`).
       4. Accumulate dirty `lv_area_t` bounds.
     - Under a lightweight mutex (or `bsp_display_lock`), swap/signal dirty `lv_area_t` list to the LVGL `lv_timer_t` (`15–30 ms` or signaled via `lv_async_call` / timer), which calls `lv_img_cache_invalidate_src(&frame_dsc)` + `lv_obj_invalidate_area(viewport_img_, &dirty_area)`.
     - Send `{"type":"ack","seq": pkt.seq}` back over WebSocket so the server advances the viewer's dirty mask.
3. **Byte Order Verification**:
   - Check `LV_COLOR_16_SWAP` in `sdkconfig`: test `JPEG_DEC_RGB_ELEMENT_ORDER_BGR` vs `RGB` in Phase 2 against a known color-bar JPEG on the JD9365DA panel so red/blue channels match Crystal OS UI colors.

### 5.3 FreeRTOS Tasks & Memory Budget (`720×448` on P4)

| Subsystem / Buffer | Placement | Size | Notes |
|---|---|---|---|
| `jpeg_rx_slot[2]` | PSRAM (DMA-aligned) | `192 KB` | `2 × 96 KB` |
| `scratch_rgb565` + `canvas_fb` | PSRAM (DMA-aligned) | `1,290 KB` | `2 × (720 × 448 × 2 B)` |
| `esp_websocket_client` + mbedTLS | HP SRAM / PSRAM | `~72 KB` | `buffer_size = 16384` (PSRAM TLS policy per Crystal OS) |
| `decode_task` + `net_task` stacks | PSRAM/SRAM (`xTaskCreateWithCaps` where safe) | `24 KB` | Core 0: WS + watchdog; Core 1: HW JPEG decode |
| **Total Additional Footprint** | | **~1.58 MB** | Leaves `> 28 MB` PSRAM free; safely destroyed in `onDestroy()` |

*Note:* All buffers and tasks created in `onCreate()` / worker start **must** be cleanly stopped, joined, and freed in `onDestroy()` so `CrystalApp` / `crystal_registry` cleanup audits pass with zero leaks when switching apps in Personal mode.

### 5.4 `720×720` LVGL 8.4 UI Layout & Interaction

Instead of overlaying a floating bar over a full-screen image (which would leave `720×448` letterboxed anyway on a square panel), design the `720×720` screen into three clean, non-overlapping zones:

```text
+----------------------------------------------------------------------+  y = 0
| [●] seller.rakuten.co.jp...            [!] [Settings] [Reconnect]    |  48 px Top HUD
+----------------------------------------------------------------------+  y = 48
|                                                                      |
|           <lv_img: 720×448 Remote Chromium Viewport>                 |  448 px Viewport
|                     ▲ [AI Cursor + Label Pill]                       |  (1280×800 scaled)
|                                                                      |
+----------------------------------------------------------------------+  y = 496
| [Take Over (接管)]   [↑ Scroll] [↓ Scroll]   [1][2][3][4][5] [⌫]     |  224 px Control &
|  Status: 15 FPS · 18 KB/s · LAN              [6][7][8][9][0] [⏎]     |  OTP Numpad Dock
+----------------------------------------------------------------------+  y = 720
```

- **Top HUD (`48 px`)**: Connection dot (green/amber/red), page title/URL, DevTools error badge (`[!]`), Server Settings modal (`⚙` — URL, Bearer token / pairing, `raw_jpeg` vs `delta_v1` toggle, persisted in `CrystalState` NVS).
- **Browser Viewport (`720 × 448` at `y = 48..495`)**:
  - `lv_img` backed by `canvas_fb`.
  - **AI Cursor Sprite** (`lv_obj` child of viewport with `LV_OBJ_FLAG_CLICKABLE` cleared): `lv_anim_t` `200 ms` ease-out glide, label pill, auto-hide after `4000 ms` idle or when `take_over == true`.
  - **Touch Mapping** (active only when `take_over == true` and touch is inside viewport `[0..719, 48..495]`):
    - `vp_x = touch_x`, `vp_y = touch_y - 48`
    - `remote_x = clamp((vp_x * 1280 + 360) / 720, 0, 1279)`
    - `remote_y = clamp((vp_y * 800 + 224) / 448, 0, 799)`
    - Emit `mousePressed`, throttled (`30 ms`) `mouseMoved`, `mouseReleased`.
- **Bottom Control & OTP Dock (`224 px` at `y = 496..719`)**:
  - Always-accessible **Take Over (`接管`)** toggle (sends `{"type":"take_over","active":...}` and switches highlight `#007AFF`).
  - Quick **Page Up / Page Down** scroll buttons (`mouseWheel` `deltaY = ±360`).
  - Built-in **OTP Numpad** (`0–9`, `⌫ Backspace`, `⏎ Enter`, plus `Tab`/`Esc`) always visible or toggled in the dock — **no floating keyboard covering the CAPTCHA/OTP input box!**
  - Live telemetry footer: FPS, KB/s (demonstrating delta bandwidth savings), RTT/route (`ETH` / `Wi-Fi`), and `FULL`/`DELTA` counter.

### 5.5 Networking, Proxy Topology & Recovery (`ESP32_P4_NETWORKING_GUIDE.md`)

Because the ESP32-P4 runs FreeRTOS + lwIP without a Tailscale daemon, it **cannot** route directly to private Tailscale CGNAT addresses (`100.64.0.19:8787`) from a standard LAN.

#### Development & LAN Proxy Topology
```text
[ESP32-P4 on LAN]                  [Proxy Server (Dev Host / Gateway)]      [Backend Server]
  192.168.1.x   ──(LAN HTTP/WS)──▶   <LAN-IP>:8787 (socat/caddy/nginx) ──▶  100.64.0.19:8787 (or local)
```

1. **Single Proxy Base URL in NVS + Optional Build Seed**:
   - Store a single `server_url` (e.g., `http://192.168.1.50:8787`, `http://macbook.local:8787`, or `https://proxy.lan:8787`) and `jwt_token` in `CrystalState` NVS (editable from Top HUD `⚙` Settings without reflashing, with an optional `CONFIG_BUBSTAL_DEFAULT_SERVER_URL` Kconfig seed for dev convenience).
   - Derive both endpoints deterministically via `bubstal::build_endpoints_from_base_url()`:
     - `http://host:port` → `POST http://host:port/api/v1/agent/browser/stream-ticket` and `ws://host:port/api/v1/agent/browser/stream?...`
     - `https://host:port` → `POST https://host:port/api/v1/agent/browser/stream-ticket` and `wss://host:port/api/v1/agent/browser/stream?...`
   - **Guardrail:** Reject `127.0.0.1` and `localhost` with an explicit HUD validation error (on the ESP32-P4, loopback resolves to the MCU itself, never the proxy/host).
   - Enable `CONFIG_LWIP_DNS_SUPPORT_MDNS_QUERIES=y` on P4 builds if `.local` proxy hostnames are used across DHCP IP changes.

2. **Proxy-Safe Keep-Alive with `delta_v1` Idle Suppression**:
   - Because `delta_v1` sends **0 binary video frames** while a page is static, proxies (`nginx` default 60 s `proxy_read_timeout`, `socat`, NAT routers) will drop apparently idle connections unless active heartbeats run:
     - **Client (`esp_websocket_client`)**: Set `ping_interval_sec = 15`, `network_timeout_ms = 5000`, `reconnect_timeout_ms = 5000`, `disable_auto_reconnect = false` (or explicit reconnect via `net_watchdog` so a **fresh single-use ticket** is always fetched first!).
     - **Note on Auto-Reconnect:** `esp_websocket_client` built-in auto-reconnect reuses the old URI (with the consumed/expired `ticket` -> `403`/`4401`). Therefore set `disable_auto_reconnect = true` and drive reconnects through our `net_watchdog` state machine (`[NET_DOWN/DISCONNECTED] -> [FETCH_TICKET] -> [WS_CONNECTING] -> [STREAMING]`) with backoff `1s → 2s → 4s → 15s`.
     - **Server (`ws_hub.py` + `uvicorn`)**: Configure `ws_ping_interval=15`, `ws_ping_timeout=15`, `--proxy-headers`, and emit a 16-byte `NOOP_SYNC` frame every `20s` during complete idle so even raw TCP tunnels (`socat`) see regular bidirectional traffic.

3. **Ticket Acquisition & Route Switchover**:
   - Use `crystal_http_get()` (`method = "POST"`, `Authorization: Bearer ...`, `Content-Type: application/json`, body `{}`) to `POST /api/v1/agent/browser/stream-ticket`. Never embed JWTs in WS URLs.
   - Register `crystal_network_set_callback()` (checking `crystal_network_revision()`); if the board switches between IP101 Ethernet and ESP32-C6 Wi-Fi 6 or obtains a new IP lease, immediately tear down the stale WS socket, fetch a fresh ticket from the proxy, and reconnect.
   - In `onPause()`, close the WS stream cleanly; reconnect with a fresh ticket in `onResume()`.

4. **Production / Office Deployment Paths (Post-Dev)**:
   - **Pattern 1 (Recommended):** Dedicated LAN Tailscale Subnet Router / Reverse Proxy Gateway (`GL.iNet` / `Raspberry Pi` / Linux gateway running `tailscale` + `caddy`/`nginx` forwarding `:8787` → `100.64.0.19:8787`). Zero MCU VPN overhead.
   - **Pattern 2:** On-device WireGuard (`esp_wireguard`) peering directly with EC2 for standalone remote Wi-Fi deployments.
   - **Pattern 3:** Public/DMZ `nginx`/`Caddy` reverse proxy on EC2 with **Mutual TLS (`wss://` mTLS)** client certs stored in NVS/flash.

---

## 6. Phased Implementation Plan (6 Phases: Phase 0 – Phase 5 on Branch `BubstalOps`)

### Phase 0 — Branch, Dependencies & Host Protocol Tests
- [x] Create `BubstalOps` branch (`git checkout -b BubstalOps`).
- [x] Add `espressif/esp_websocket_client` (`^1.8.0`, gated `target == esp32p4`) to `main/idf_component.yml` and verify `idf.py reconfigure` on `esp32p4`.
- [x] Finalize `delta_v1` header constants and write `components/bubstal_ops_app/include/bubstal_proto.hpp`, `components/bubstal_ops_app/src/bubstal_proto.cpp`, and host unit tests (`tools/test_bubstal_proto.py`) covering packet parsing, 16-px alignment validation, `base_seq` mismatch detection, JSON formatting/escaping, coordinate mapping `(720×448 ↔ 1280×800)`, and proxy/server base URL → ticket/WS URL derivation (rejecting `127.0.0.1`/`localhost`).

### Phase 1 — Server Backend Suite & Local Mock Server
- [x] Build `server/bubstal_ops_server/` (`auth.py`, `browser_manager.py`, `frame_pipeline.py`, `ws_hub.py`, `input_router.py`, `cursor_bus.py`, `web_console/index.html`, `main.py`).
- [x] Implement the 16×16 macroblock diffing engine, rect clustering (`<= 8` rects), `>55%` `FULL` fallback, per-viewer `dirty_mask` + `ack`/`keyframe_req` state machine, and `NOOP_SYNC` + WS ping keep-alive for proxies/NAT.
- [x] Run pytest suite (`test_auth_tickets.py`, `test_delta_encoder.py`, `test_input_mapping.py`, `test_ws_end_to_end.py`).
- [x] Implement `tools/bubstal_mock_server.py` (printing the host LAN IP for ESP32-P4 proxy/direct connection and generating synthetic moving browser UI + blinking caret + AI cursor events in both `raw_jpeg` and `delta_v1` modes) for Milestone 2/3 hardware testing without Chromium/EC2.

### Phase 2 — ESP32-P4 HW JPEG & LVGL 8.4 Canvas Bring-Up
- [x] Scaffold `components/bubstal_ops_app/` and register in `main/CMakeLists.txt` + `main/main.cpp` (Personal mode first, then Kiosk `bubstal_ops` option).
- [x] Decode an embedded `720×448` Baseline SOF0 (`4:2:0`) JPEG using `driver/jpeg_decode.h` + `esp_cache_msync()`, composite onto `canvas_fb`, and display in `lv_img` on the JD9365DA panel.
- [x] Verify RGB565 channel order (zero red/blue swap), `128×128` delta blit (`1.28 ms` on P4 HW), and clean `onDestroy()` memory cleanup (verified via 5× host LVGL teardown test and on-device P4 execution).

### Phase 3 — Real-Server Bring-Up, Proxy Recovery & `delta_v1` Compositor
> **Execution Order Rule:** Connect to the **real server via the LAN proxy first** using `proto=raw_jpeg` (and wire logging) to establish the real server's output as the ground-truth protocol standard. Do **not** develop or tune `delta_v1` changed-pixel behavior solely against local mocks before verifying the real server stream.

- **Stage 3A — Proxy & Real-Server Connection First (`raw_jpeg` + Protocol Verification):**
  - [x] Integrate `crystal_http` (`POST /stream-ticket`) + `esp_websocket_client` (`ws://` and `wss://`, `disable_auto_reconnect = true`, `ping_interval_sec = 15`, `network_timeout_ms = 5000`) + `cJSON`.
  - [x] Implement `net_watchdog` state machine (`[NET_DOWN] → [FETCH_TICKET] → [WS_CONNECTING] → [STREAMING] → [BACKOFF_WAIT 1s..15s]`) so every reconnect fetches a fresh single-use ticket (preventing `403`/`4401` proxy errors).
  - [x] Implement binary fragment reassembly (`payload_offset + data_len == payload_len`) into `jpeg_rx_slot[2]`.
  - [x] Wire `decode_task` for `proto=raw_jpeg` first and connect physical ESP32-P4 hardware through the MacBook/LAN proxy (`socat`/`caddy`/`nginx` → `100.64.0.19:8787`) to the **real server**.
  - [x] Observe and verify the real server's actual wire output (ticket JSON, WS text JSON messages, binary JPEG format/SOF0 `4:2:0`/resolution, keep-alive behavior) and reconcile discrepancies (`100.64.0.19:8787` emits unscaled `1280×657` raw JPEGs and ignores `w`/`h`/`proto=delta_v1`, bridged cleanly via `tools/bubstal_lan_proxy.py` until backend `frame_pipeline`/`ws_hub` is deployed to EC2).
- **Stage 3B — Proxy Stability & Network Switchover (Real Server):**
  - [x] Connect `crystal_network_revision()` callback for automatic Ethernet/Wi-Fi switchover recovery (`<= 5s`).
  - [x] Verify sustained live rendering and `>60s` idle connection survival through the LAN proxy against the real server on physical ESP32-P4 hardware.
- **Stage 3C — `delta_v1` Changed-Pixel Compositor (After Real-Server Baseline Passes):**
  - [x] Wire `decode_task` for `delta_v1` (`FULL` + `DELTA_RECTS` + `NOOP_SYNC` + partial LVGL invalidation + `ack` + `keyframe_req` on desync) matching the verified real-server protocol.
  - [x] Validate `delta_v1` changed-pixel updates and idle suppression against the real server via `tools/bubstal_lan_proxy.py` (using `tools/bubstal_mock_server.py` strictly as an offline fallback if the real server is temporarily unavailable).

### Phase 4 — Full `720×720` Streaming UI, AI Cursor & Take-Over Controls
- [ ] Build Top HUD (connection dot, title/URL, DevTools error badge, Server/Proxy Settings modal persisted in `CrystalState` NVS with `127.0.0.1`/`localhost` rejection warning).
- [ ] Build AI Cursor overlay (`200 ms` ease-out `lv_anim_t`, label pill, `4s` idle auto-hide, hidden during Take-Over).
- [ ] Build Bottom Control & OTP Dock (`Take Over` toggle, `Scroll Up/Down`, `0–9`/`⌫`/`⏎` numpad, FPS & bandwidth telemetry).
- [ ] Verify touch coordinate mapping accuracy (`720×448` → `1280×800`) and `30 ms` drag throttling.

### Phase 5 — End-to-End Integration & Soak Qualification
- [ ] Point ESP32-P4 via the **LAN Proxy Server (`socat` / `caddy` / `nginx` on dev MacBook or LAN gateway)** at live `server/bubstal_ops_server` / EC2 Tailscale (`100.64.0.19:8787`) running Chromium (`1280×800`) + Hermes cursor events.
- [ ] Measure & record evidence in `docs/BubstalOps/`:
  - Sustained frame rate `>= 15 FPS` during active scrolling/typing (`720×448`, `q=45`).
  - Glass-to-glass latency `< 120 ms` on Ethernet LAN / `< 180 ms` via LAN proxy → Tailscale EC2.
  - Idle static page video bandwidth `< 5 KB/s` (`0 KB/s` video + periodic `16 B` `NOOP_SYNC`/WS ping keep-alive surviving `> 5 min` idle across proxy).
  - 30-minute continuous stream soak with `0` net internal SRAM / PSRAM leak across repeated `onCreate` / `onDestroy` cycles.
  - Fault recovery (unplug Ethernet, restart proxy/server, switch to Wi-Fi) recovering automatically within `<= 5s` via fresh ticket fetch.
