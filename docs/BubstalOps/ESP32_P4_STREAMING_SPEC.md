# ESP32-P4 Hardware Thin-Client Specification — Bubstal Browser Streaming

> **Document Type**: Standalone Hardware & Firmware Engineering Specification (Handoff to Hardware Team)  
> **System**: Bubstal Ops — Remote Chromium Browser Streaming & Human Take-Over Console  
> **Target Hardware**: Espressif **ESP32-P4** (Dual-Core 400 MHz RISC-V, HW JPEG Codec, 2D-DMA + PPA, MIPI-DSI / RGB, 32 MB PSRAM)  
> **Firmware Stack**: **ESP-IDF v5.4+** · **LVGL v9.x** · `esp_websocket_client` · `esp_http_client` · `cJSON`  
> **Companion Backend Doc**: `docs/SERVER_BROWSER_STREAMING_PLAN.md` (Phase D)

---

## 1. Executive Summary & Collaboration Scope

Bubstal Ops runs a persistent headless Chromium instance (`1280×800`) on an EC2 server driven by an AI agent (`Hermes` + `@playwright/mcp`). Operators need a dedicated, desk-side **ESP32-P4 touchscreen monitor** to:
1. Watch the remote browser stream in real time (`12–20 FPS`) with an overlaid **AI Cursor** showing what the agent is clicking or typing.
2. Tap **Take Over (接管)** directly on the ESP32-P4 touchscreen to solve CAPTCHAs, SMS/OTP prompts, or 2FA challenges without touching their main workstation.

### Team Responsibility Split

| Area | Software / Backend Team (Bubstal) | Hardware / Firmware Team (ESP32-P4) |
|---|---|---|
| **Browser & Auth** | Runs Chromium CDP (`1280×800`), issues 30s single-use WS tickets (`POST /stream-ticket`), manages egress proxies | Calls `/stream-ticket` over HTTP/HTTPS, opens WSS/WS connection, handles reconnects |
| **Video Stream** | Transcodes CDP JPEG frames to `?w=800&h=480&q=45&fps=15` **Baseline SOF0** JPEG (`4:2:0`, 16px-aligned) | Receives binary JPEG frames into PSRAM ring buffer, decodes via **HW JPEG Decoder** + **PPA** |
| **Display & UI** | Broadcasts `{ type: "status" }`, `{ type: "cursor" }`, `{ type: "devtools" }` JSON events | Renders LVGL v9 viewport, top status HUD, animated AI cursor sprite, and OTP numpad |
| **Input / Take-Over** | Relays `{ type: "mouse" }` and `{ type: "key" }` JSON events to Chromium CDP | Captures GT911/FT5x06 touch + optional rotary encoder, maps coordinates to `1280×800`, sends JSON |

---

## 2. Target Hardware Specification & BOM Guidance

### 2.1 Core Compute & Memory
- **SoC**: **ESP32-P4NRW32** (Dual-core High-Performance RISC-V @ 400 MHz + LP core, **32 MB integrated Hex/Octal PSRAM** @ 200 MHz, **768 KB HP SRAM**).
- **Flash**: **16 MB QSPI Flash** (minimum 8 MB for ESP-IDF + LVGL fonts + TLS cert bundle + OTA dual-partition).
- **Hardware Accelerators Used**:
  - **HW JPEG Decoder** (`driver/jpeg_decode.h`): Offloads baseline JPEG decompression to dedicated silicon.
  - **PPA — Pixel-Processing Accelerator** (`driver/ppa.h`): Hardware-accelerated scaling, rotation, and color-space conversion (`SRM` / `Blend`).
  - **2D-DMA**: Zero-CPU memory transfers between PSRAM framebuffers and display controller.

### 2.2 Display Panel Options
| Parameter | Option A: **800×480 (Recommended)** | Option B: **1024×600** |
|---|---|---|
| **Aspect Ratio** | 5:3 (`1.667`) — close to `1280×800` (`1.600`) | 16:9.375 (`1.707`) |
| **Interface** | **MIPI-DSI (2-lane)** (preferred, fewer pins/EMI) or 16-bit RGB565 DPI | **MIPI-DSI (2-lane)** or 16-bit RGB565 DPI |
| **16-px MCU Alignment** | `800 / 16 = 50`, `480 / 16 = 30` (**Exact match**) | `1024 / 16 = 64`, `600 / 16 = 37.5` (**Requires `1024×608` decode buffer + PPA crop**) |
| **RGB565 Framebuffer** | `750 KB` per buffer (`1.5 MB` double-buffered) | `1,200 KB` per buffer (`2.4 MB` double-buffered) |
| **Bandwidth @ 15 FPS** | ~270–525 KB/s (JPEG q=45) | ~420–750 KB/s (JPEG q=45) |

### 2.3 Touch, Networking & Peripherals
- **Touch Controller**: **GT911** or **FT5x06** over I²C (`400 kHz`), interrupt-driven (`INT` + `RST` GPIOs).
- **Network Interface**:
  - **Option A — 100 Mbps Ethernet RMII PHY** (e.g., `IP101GRI` or `LAN8720A`): **Strongly recommended** for fixed desk stations; provides `< 10 ms` LAN jitter and zero Wi-Fi packet loss.
  - **Option B — Wi-Fi 6 via ESP32-C6 (SDIO / `esp_hosted`)**: Recommended if wireless placement is required; 5 GHz band preferred to avoid 2.4 GHz congestion during continuous JPEG streaming.
- **Optional Physical Controls**:
  - **EC11 Rotary Encoder** (A/B + Push): Maps rotation to `mouseWheel` vertical scrolling and push-click to Take-Over toggle.
  - **Physical Reset / Boot / Backlight PWM**: GPIO PWM (`LEDC`) for smooth screen dimming on idle.
- **Power Supply**: USB-C `5V / 2A` (`10 W` headroom for LCD backlight + ESP32-P4 + Ethernet PHY / ESP32-C6).

---

## 3. End-to-End Architecture & Latency Budget

```text
+----------------------------------------------------------------------------------+
| EC2 SERVER (ARM64)                                                               |
|  Chromium 145 (1280×800) ──CDP──▶ ServerBrowserManager (FastAPI :8787)           |
|                                     ├── Electron Viewer: 1280×800 raw JPEG       |
|                                     └── ESP32-P4 Viewer: 800×480 Baseline JPEG   |
+----------------------------------------------------------------------------------+
                                            │
                     WSS / WS (Binary JPEG + JSON Control, port 8787)
                     via Tailscale / WireGuard / Local LAN
                                            ▼
+----------------------------------------------------------------------------------+
| ESP32-P4 FIRMWARE (ESP-IDF v5.4+ / FreeRTOS)                                     |
|                                                                                  |
|  [Core 0: Network & Control]                 [Core 1: Media & Display]           |
|   ├── Ethernet RMII / ESP-Hosted Wi-Fi        ├── decode_task                    |
|   ├── ws_rx_task (esp_websocket_client)       │     ├── HW JPEG Decode (SOF0)    |
|   │     ├── Binary ──▶ PSRAM Ring (2×96KB)    │     ├── Cache Sync (L2)          |
|   │     └── Text   ──▶ JSON Queue (cJSON)     │     └── PPA Scale/Crop (if any)  |
|   └── net_watchdog (Ticket + Keep-Alive)      └── lvgl_task (lv_timer_handler)   |
|                                                     ├── lv_image (Viewport)      |
|                                                     ├── lv_obj (AI Cursor)       |
|                                                     ├── Top HUD + OTP Numpad     |
|                                                     └── Touch ──▶ WS JSON Out    |
+----------------------------------------------------------------------------------+
```

### Target Glass-to-Glass Latency Budget (`< 120 ms`)

| Stage | Target Time | Notes |
|---|---|---|
| Chromium CDP Screencast Capture | `15–25 ms` | Server-side `Page.startScreencast` |
| Server Downscale (`1280×800 → 800×480`) | `5–10 ms` | `pyturbojpeg` / `Pillow` baseline `4:2:0` |
| Network Transit (LAN / Tailscale) | `5–35 ms` | Ethernet LAN ~5 ms; Tailscale relay/direct ~25 ms |
| `ws_rx_task` + PSRAM Copy | `2–4 ms` | Frame size ~20–35 KB |
| ESP32-P4 HW JPEG Decode (+ PPA) | `4–8 ms` | Hardware silicon at 400 MHz |
| LVGL Invalidate + MIPI-DSI Flush | `8–16 ms` | Synced to 60 Hz panel refresh |
| **Total Glass-to-Glass** | **~40–98 ms** | Well within `120 ms` interactive threshold |

---

## 4. Network & Wire Protocol Specification

### 4.1 Step 1 — Acquire Single-Use Stream Ticket (HTTP/HTTPS)
ESP32-P4 **must not** put long-lived Bearer tokens in WebSocket URLs. Before every WebSocket connection (including reconnects), fetch a **30-second single-use ticket**:

- **Endpoint**: `POST /api/v1/agent/browser/stream-ticket`
- **Headers**:
  ```http
  POST /api/v1/agent/browser/stream-ticket HTTP/1.1
  Host: <server-ip>:8787
  Authorization: Bearer <DEVICE_OR_USER_JWT>
  Content-Type: application/json
  Content-Length: 2

  {}
  ```
- **Success Response (`200 OK`)**:
  ```json
  {
    "ticket": "mK8xP2vQ9nL4rT7wZ1cB5yF0jH3sD6aE9gU2iO4pA",
    "expires_in": 30
  }
  ```
- **Error Responses**:
  - `401 Unauthorized`: Invalid/expired JWT (device must re-authenticate or show auth error on HUD).
  - `503 Service Unavailable`: Server browser container not running.

### 4.2 Step 2 — Connect WebSocket Stream
Open a persistent WebSocket connection immediately after receiving `ticket`:

```text
ws://<server-ip>:8787/api/v1/agent/browser/stream?ticket=<ticket>&w=800&h=480&q=45&fps=15
```
*(Use `wss://` when TLS is enabled on the central server.)*

#### Viewer Query Parameters
| Param | Type | Default | ESP32-P4 Value | Server Behavior |
|---|---|---|---|---|
| `ticket` | string | *(required)* | `<ticket>` | Consumed once on handshake; invalid/expired returns HTTP `403` / WS close `4401` |
| `w` | int | `1280` | `800` (or `1024`) | Clamped `[320, 1280]`, rounded down to multiple of `16` |
| `h` | int | `800` | `480` (or `608`) | Clamped `[240, 800]`, rounded down to multiple of `16` |
| `q` | int | `65` | `45` | JPEG quality `[20, 85]`; `45` balances text legibility vs ~25 KB frame size |
| `fps` | int | `0` | `15` | Max frames/sec pushed to this viewer (`0` = uncapped; `15` prevents Wi-Fi/SPI saturation) |

> **Critical Server Contract**: Whenever `w != 1280` or `h != 800`, the server guarantees **Baseline Sequential DCT JPEG (`SOF0`, `0xFF 0xC0`)**, `4:2:0` chroma subsampling, **non-progressive**, with width and height divisible by `16`.

---

### 4.3 Inbound Messages (Server → ESP32-P4)

#### A. Binary Frames (`opcode = WS_TRANSPORT_OPCODES_BINARY`)
- Payload: Complete raw JPEG image (`0xFF 0xD8 ... 0xFF 0xD9`).
- Note on fragmentation: `esp_websocket_client` may deliver large frames across multiple `WEBSOCKET_EVENT_DATA` callbacks (`data_len < payload_len`). Firmware **must** accumulate fragments using `data->payload_offset` and `data->payload_len` and only trigger `decode_task` when `payload_offset + data_len == payload_len`.

#### B. Text Frames (`opcode = WS_TRANSPORT_OPCODES_TEXT`, UTF-8 JSON)

1. **Connection & Page Metadata (`status`)**:
   ```json
   {
     "type": "status",
     "connected": true,
     "url": "https://seller.rakuten.co.jp/orders",
     "title": "店舗管理画面 - 楽天"
   }
   ```
   *Firmware action*: Update top HUD connection dot (green/red) and title/URL label.

2. **AI Cursor Overlay (`cursor`)**:
   ```json
   {
     "type": "cursor",
     "x": 642,
     "y": 318,
     "action": "click",
     "label": "点击「検索」",
     "ts": 1765412345678
   }
   ```
   - `x`, `y`: Always in **remote `1280×800`** coordinate space.
   - `action`: `"move" | "click" | "type" | "scroll" | "idle"`.
   - *Firmware action*: Scale `(x, y)` to panel space, animate LVGL cursor sprite (`200 ms` ease-out), update pill `label`, and auto-hide after `4000 ms` of idle or whenever `take_over == true`.

3. **DevTools Alert (`devtools`)**:
   ```json
   {
     "type": "devtools",
     "source": "exception",
     "level": "error",
     "text": "Uncaught TypeError: ...",
     "ts": 1765412345900
   }
   ```
   *Firmware action*: Optionally flash a small warning indicator on the top HUD when `level == "error"`; discard `level == "log"` to avoid UI overhead.

---

### 4.4 Outbound Messages (ESP32-P4 → Server)

#### Coordinate Mapping (Panel → Remote `1280×800`)
All `(x, y)` coordinates sent to the server **must** be mapped back to `1280×800` Chromium viewport space:

```c
// Example for 800x480 viewport area (after subtracting 36px top HUD if viewport is 800x444,
// OR full 800x480 if HUD overlays transparently on top)
int remote_x = (touch_x * 1280 + (VIEWPORT_W / 2)) / VIEWPORT_W;
int remote_y = (touch_y * 800  + (VIEWPORT_H / 2)) / VIEWPORT_H;
```
*(Clamp `remote_x` to `[0, 1279]` and `remote_y` to `[0, 799]`.)*

#### Outbound JSON Schemas (only send when `take_over == true`)

1. **Touch Down (`mousePressed`)**:
   ```json
   {"type":"mouse","eventType":"mousePressed","x":640,"y":400,"button":"left","clickCount":1}
   ```
2. **Touch Drag (`mouseMoved`)** — **Throttle to max 1 message per `30 ms` (33 Hz)**:
   ```json
   {"type":"mouse","eventType":"mouseMoved","x":645,"y":402,"button":"left"}
   ```
3. **Touch Release (`mouseReleased`)**:
   ```json
   {"type":"mouse","eventType":"mouseReleased","x":645,"y":402,"button":"left","clickCount":1}
   ```
4. **Scroll / Rotary Encoder (`mouseWheel`)**:
   ```json
   {"type":"mouse","eventType":"mouseWheel","x":640,"y":400,"deltaX":0,"deltaY":120}
   ```
   *(Positive `deltaY` scrolls down; negative `deltaY` scrolls up.)*
5. **Keyboard / OTP Numpad (`key`)**:
   ```json
   {"type":"key","eventType":"keyDown","key":"5","code":"Digit5","text":"5"}
   {"type":"key","eventType":"keyUp","key":"5","code":"Digit5"}
   ```
   Supported special keys: `"Enter"`, `"Backspace"`, `"Tab"`, `"Escape"`.

---

## 5. ESP32-P4 Hardware Media Pipeline Details

### 5.1 HW JPEG Decoder (`driver/jpeg_decode.h`)
1. **Engine Initialization (once at boot)**:
   ```c
   jpeg_decoder_handle_t jpgd_handle;
   jpeg_decode_engine_cfg_t eng_cfg = {
       .intr_priority = 0,
       .timeout_ms = 40,
   };
   ESP_ERROR_CHECK(jpeg_new_decoder_engine(&eng_cfg, &jpgd_handle));
   ```
2. **DMA-Aligned Buffer Allocation**:
   Use `jpeg_alloc_decoder_mem()` (ensures 16-byte / cache-line alignment in PSRAM required by the DMA engine):
   ```c
   jpeg_decode_memory_alloc_cfg_t rx_mem_cfg = { .buffer_direction = JPEG_DEC_ALLOC_INPUT_BUFFER };
   jpeg_decode_memory_alloc_cfg_t tx_mem_cfg = { .buffer_direction = JPEG_DEC_ALLOC_OUTPUT_BUFFER };
   ```
3. **Decode Configuration**:
   ```c
   jpeg_decode_cfg_t dec_cfg = {
       .output_format = JPEG_DECODE_OUT_FORMAT_RGB565,
       .rgb_order = JPEG_DEC_RGB_ELEMENT_ORDER_BGR, // Match LVGL RGB565 endianness (verify on panel!)
   };
   ```
4. **Cache Coherency (CRITICAL on ESP32-P4)**:
   ESP32-P4 has an L2 cache between the RISC-V CPU and PSRAM.
   - Before HW JPEG decode: if `ws_rx_task` wrote JPEG bytes via CPU into PSRAM, call `esp_cache_msync(jpeg_in_buf, jpeg_in_aligned_size, ESP_CACHE_MSYNC_FLAG_DIR_C2M)` so the JPEG DMA engine sees the latest bytes.
   - After HW JPEG decode: the HW decoder writes directly to PSRAM; if CPU/LVGL reads it, invalidate cache or let MIPI-DSI DMA read it directly.

### 5.2 PPA Scaling / Cropping (`driver/ppa.h`)
- **If panel is `800×480`** and stream is `?w=800&h=480`: **PPA is not required** (0 ms overhead). If the 36px top HUD is non-overlay (`800×444` viewport), either use PPA `SRM` (`scale_y = 444.0 / 480.0`) or render the 36px HUD as a translucent floating bar over the top of the `800×480` image (recommended — avoids PPA step!).
- **If panel is `1024×600`**: Stream `?w=1024&h=608` (16-px aligned), decode into `1024×608` PSRAM buffer, and use PPA `SRM` (or LVGL stride/crop) to display the top `1024×600` region.

---

## 6. FreeRTOS Firmware Architecture & Memory Budget

### 6.1 Task Topology & Core Pinning

| Task | Core | Priority | Stack | Responsibility |
|---|---|---|---|---|
| `ws_rx_task` | Core 0 | 5 | 8 KB | `esp_websocket_client` event loop; writes binary JPEG fragments to inactive PSRAM slot; pushes JSON text to `cJSON` queue |
| `net_watchdog` | Core 0 | 2 | 4 KB | Monitors `15s` WS heartbeat; fetches fresh `/stream-ticket` on disconnect; exponential backoff (`1s → 2s → 4s → max 15s`) |
| `decode_task` | Core 1 | 6 | 8 KB | Waits on `xTaskNotify`; runs `jpeg_decoder_process()`; swaps active `lv_image` buffer pointer; triggers `lv_obj_invalidate()` |
| `lvgl_task` | Core 1 | 4 | 12 KB | Calls `lv_timer_handler()` every `10 ms`; animates cursor sprite; reads touch & sends throttled WS JSON |

### 6.2 Latest-Frame-Wins PSRAM Ring Buffer
Never queue multiple decoded or undecoded frames—if network bursts occur, always drop older frames and decode only the **newest** complete JPEG:

```c
#define JPEG_SLOT_MAX_BYTES (96 * 1024)

typedef struct {
    uint8_t *slot[2];         // Allocated via jpeg_alloc_decoder_mem() in PSRAM
    volatile size_t len[2];   // Valid byte count of completed JPEG
    volatile int write_idx;   // Owned by ws_rx_task (0 or 1)
    volatile int ready_idx;   // Latest completed slot (-1 if none)
    portMUX_TYPE lock;
} jpeg_ring_t;

// Called by ws_rx_task when (payload_offset + data_len == payload_len):
static inline void ring_commit_frame(jpeg_ring_t *r, size_t total_len, TaskHandle_t decode_task) {
    portENTER_CRITICAL(&r->lock);
    r->len[r->write_idx] = total_len;
    r->ready_idx = r->write_idx;
    r->write_idx ^= 1;
    portEXIT_CRITICAL(&r->lock);
    xTaskNotifyGive(decode_task);
}

// Called by decode_task:
static inline int ring_acquire_latest(jpeg_ring_t *r, size_t *out_len) {
    int idx;
    portENTER_CRITICAL(&r->lock);
    idx = r->ready_idx;
    if (idx >= 0) {
        *out_len = r->len[idx];
        r->ready_idx = -1;
    }
    portEXIT_CRITICAL(&r->lock);
    return idx;
}
```

### 6.3 Memory Budget (`800×480` RGB565)

| Buffer / Subsystem | Memory Type | Size | Notes |
|---|---|---|---|
| JPEG Staging Slots (×2) | PSRAM (DMA-aligned) | `192 KB` | `2 × 96 KB` |
| Decoded Browser Framebuffers (×2) | PSRAM (DMA-aligned) | `1,500 KB` | `2 × (800 × 480 × 2 B)` |
| LVGL Draw Buffers (×2, 1/10 screen) | HP SRAM (Internal DMA) | `150 KB` | `2 × (800 × 48 × 2 B)` |
| `esp_websocket_client` + mbedTLS | HP SRAM / PSRAM | `~72 KB` | `buffer_size = 16384` |
| FreeRTOS Task Stacks (4 tasks) | HP SRAM | `32 KB` | `8 + 4 + 8 + 12 KB` |
| **Total Allocated** | | **~1.95 MB** | Leaves > 30 MB PSRAM & > 500 KB SRAM free |

---

## 7. LVGL v9 UI & Interaction Specification

```text
+----------------------------------------------------------------------+
| [●] seller.rakuten.co.jp...            [接管 Take Over] [123] [⚙]    | ◀ Floating/Top HUD (36px)
+----------------------------------------------------------------------+
|                                                                      |
|                   <lv_image: Decoded Browser Frame>                  |
|                                                                      |
|                          ▲  [点击「検索」]                            | ◀ AI Cursor Sprite
|                                                                      |
+----------------------------------------------------------------------+
```

1. **Viewport (`lv_image`)**: Full-screen `800×480` (with `36px` translucent top HUD overlaid, `bg_opa = LV_OPA_80`, so the `1280×800` → `800×480` aspect ratio stays clean).
2. **AI Cursor Sprite (`lv_obj`)**:
   - `LV_OBJ_FLAG_IGNORE_LAYOUT` + `LV_OBJ_FLAG_CLICKABLE` disabled (never intercepts touch).
   - Smoothly glides to scaled `(x, y)` using `lv_anim_t` (`200 ms`, `lv_anim_path_ease_out`).
   - Auto-hides when `take_over == true` or after `4000 ms` of no `cursor` events.
3. **Take-Over Toggle (`[接管]`)**:
   - Tapping switches `take_over` state: button highlights in `#007AFF`, AI cursor hides, and touchscreen coordinates forward as `mousePressed` / `mouseMoved` / `mouseReleased`.
4. **Floating OTP Numpad (`[123]`)**:
   - Compact `3×4` numeric keypad (`0–9`, `⌫`, `⏎`) in the bottom-right corner for entering 2FA/SMS verification codes without needing a full QWERTY keyboard.

---

## 8. Hardware Team Bring-Up & Acceptance Milestones

### Milestone 1 — Display, Touch & Local HW JPEG Smoke Test
- Bring up MIPI-DSI / RGB565 panel and GT911/FT5x06 touch in ESP-IDF v5.4+.
- Decode a static `800×480` baseline JPEG (`4:2:0`) embedded in flash via `jpeg_decoder_process()` and display it in LVGL `lv_image` with zero color-swap or L2 cache artifacts.

### Milestone 2 — Local Mock WebSocket Stream Test (No EC2 Required)
Before connecting to EC2/Tailscale, verify the network + ring buffer + decode pipeline against a local Python mock WebSocket server on the same LAN:
- Push `800×480` baseline JPEG frames (`q=45`) at `15 FPS` + mock `{ "type": "cursor", ... }` JSON every `1s`.
- Verify `decode_task` sustains `15 FPS` without dropping frames or starving `lvgl_task`.

### Milestone 3 — End-to-End Integration with Bubstal Ops Server
- Connect to `POST /api/v1/agent/browser/stream-ticket` and `ws(s)://<server>:8787/api/v1/agent/browser/stream?ticket=...&w=800&h=480&q=45&fps=15`.
- Verify live Chromium stream, AI cursor overlay, Take-Over tap/drag accuracy, and OTP numpad `Enter` submission.

### Milestone 4 — Acceptance Criteria
- **Sustained Frame Rate**: `>= 12 FPS` at `800×480` (`q=45`) on Ethernet/Wi-Fi 6.
- **Glass-to-Glass Latency**: `< 120 ms` on LAN / `< 180 ms` over Tailscale.
- **Memory Stability**: `0` bytes net heap/PSRAM leak over a `30-minute` continuous stream (`esp_get_free_heap_size()` & `heap_caps_get_free_size(MALLOC_CAP_SPIRAM)`).
- **Fault Recovery**: Disconnecting Ethernet/Wi-Fi or restarting the server recovers automatically within `<= 5s` via fresh `stream-ticket` fetch.
