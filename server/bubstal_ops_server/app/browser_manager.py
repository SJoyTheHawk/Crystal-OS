from __future__ import annotations

import asyncio
from dataclasses import dataclass
import io
import time
from typing import Any, Awaitable, Callable

from PIL import Image, ImageDraw


@dataclass
class BrowserStatus:
    connected: bool
    url: str
    title: str

    def to_payload(self) -> dict[str, Any]:
        return {
            "type": "status",
            "connected": self.connected,
            "url": self.url,
            "title": self.title,
        }


FrameCallback = Callable[[Image.Image], Awaitable[None]]
JsonCallback = Callable[[dict[str, Any]], Awaitable[None]]


class BaseBrowserManager:
    async def start(self) -> None: ...
    async def stop(self) -> None: ...
    def is_running(self) -> bool: ...
    def current_status(self) -> BrowserStatus: ...
    async def dispatch_mouse(self, event: dict[str, Any]) -> None: ...
    async def dispatch_key(self, event: dict[str, Any]) -> None: ...


class SyntheticBrowserManager(BaseBrowserManager):
    """Built-in 1280x800 synthetic browser for local dev, tests, and hardware bring-up without Chromium."""

    def __init__(
        self,
        on_frame: FrameCallback,
        on_event: JsonCallback,
        width: int = 1280,
        height: int = 800,
        initial_url: str = "https://seller.rakuten.co.jp/orders",
        fps: float = 15.0,
    ) -> None:
        self._on_frame = on_frame
        self._on_event = on_event
        self._width = width
        self._height = height
        self._url = initial_url
        self._title = "Bubstal Ops Console (Synthetic Browser)"
        self._fps = max(1.0, fps)
        self._running = False
        self._task: asyncio.Task[None] | None = None
        self._otp_text = ""
        self._scroll_y = 0
        self._last_click: tuple[int, int] | None = None
        self._tick = 0
        self._dirty = True
        self._base_img = self._build_static_backdrop()

    def _build_static_backdrop(self) -> Image.Image:
        img = Image.new("RGB", (self._width, self._height), (242, 245, 250))
        d = ImageDraw.Draw(img)
        # Top browser chrome bar
        d.rectangle((0, 0, self._width, 64), fill=(27, 36, 54))
        d.rounded_rectangle((180, 14, 1080, 50), radius=8, fill=(44, 57, 82))
        d.text((28, 24), "BUBSTAL", fill=(96, 165, 250))
        d.text((200, 26), self._url, fill=(226, 232, 240))

        # Left order table card (static content)
        d.rounded_rectangle((36, 92, 760, 760), radius=14, fill=(255, 255, 255), outline=(214, 222, 235), width=2)
        d.text((64, 118), "Seller Order Queue — Live Session", fill=(15, 23, 42))
        for row in range(7):
            y0 = 170 + row * 78
            fill = (248, 250, 252) if row % 2 == 0 else (255, 255, 255)
            d.rounded_rectangle((60, y0, 736, y0 + 62), radius=8, fill=fill, outline=(226, 232, 240))
            d.text((80, y0 + 22), f"ORD-2026-{1041 + row}   SKU-JP-{88 + row}   Pending Dispatch", fill=(51, 65, 85))

        # Right 2FA / OTP verification card
        d.rounded_rectangle((796, 92, 1244, 520), radius=14, fill=(255, 255, 255), outline=(214, 222, 235), width=2)
        d.text((830, 124), "Two-Factor Verification", fill=(15, 23, 42))
        d.text((830, 160), "Enter 6-digit OTP code from operator console:", fill=(100, 116, 139))
        d.rounded_rectangle((830, 206, 1210, 274), radius=10, fill=(248, 250, 252), outline=(59, 130, 246), width=2)
        d.rounded_rectangle((830, 310, 1210, 372), radius=10, fill=(37, 99, 235))
        d.text((955, 333), "Verify & Continue", fill=(255, 255, 255))

        # Lower telemetry card
        d.rounded_rectangle((796, 548, 1244, 760), radius=14, fill=(24, 32, 48))
        d.text((826, 578), "Agent Telemetry", fill=(148, 163, 184))
        return img

    def render_frame(self) -> Image.Image:
        frame = self._base_img.copy()
        d = ImageDraw.Draw(frame)

        # OTP input box + blinking caret (only this small region changes while idle/typing)
        otp_display = self._otp_text if self._otp_text else ""
        d.text((852, 230), otp_display or "______", fill=(15, 23, 42) if otp_display else (148, 163, 184))
        if (self._tick // 7) % 2 == 0:
            caret_x = 852 + len(otp_display) * 14
            d.rectangle((caret_x, 222, caret_x + 3, 256), fill=(37, 99, 235))

        # Small animated heartbeat badge inside lower telemetry card
        pulse_color = (34, 197, 94) if (self._tick % 20) < 10 else (16, 185, 129)
        d.ellipse((826, 624, 844, 642), fill=pulse_color)
        d.text((858, 626), f"Scroll Y: {self._scroll_y} px", fill=(226, 232, 240))

        if self._last_click is not None:
            cx, cy = self._last_click
            d.ellipse((cx - 10, cy - 10, cx + 10, cy + 10), outline=(239, 68, 68), width=3)

        return frame

    async def start(self) -> None:
        if self._running:
            return
        self._running = True
        await self._on_event(self.current_status().to_payload())
        self._task = asyncio.create_task(self._loop(), name="synthetic-browser-loop")

    async def stop(self) -> None:
        self._running = False
        if self._task is not None:
            self._task.cancel()
            try:
                await self._task
            except asyncio.CancelledError:
                pass
            self._task = None

    def is_running(self) -> bool:
        return self._running

    def current_status(self) -> BrowserStatus:
        return BrowserStatus(connected=self._running, url=self._url, title=self._title)

    async def dispatch_mouse(self, event: dict[str, Any]) -> None:
        etype = event.get("type")
        if etype == "mouseWheel":
            self._scroll_y = max(0, min(2000, self._scroll_y + int(event.get("deltaY", 0))))
        elif etype in ("mousePressed", "mouseReleased"):
            self._last_click = (int(event["x"]), int(event["y"]))
            # Clicking the blue "Verify & Continue" button clears or submits OTP.
            if etype == "mousePressed" and 830 <= event["x"] <= 1210 and 310 <= event["y"] <= 372:
                self._otp_text = ""
        self._dirty = True

    async def dispatch_key(self, event: dict[str, Any]) -> None:
        if event.get("type") != "keyDown":
            return
        key = str(event.get("key", ""))
        if key == "Backspace":
            self._otp_text = self._otp_text[:-1]
        elif key == "Enter":
            self._otp_text = ""
        elif len(key) == 1 and key.isprintable() and len(self._otp_text) < 12:
            self._otp_text += key
        self._dirty = True

    async def _loop(self) -> None:
        interval = 1.0 / self._fps
        while self._running:
            t0 = time.monotonic()
            self._tick += 1
            # Emit frames continuously so caret blink / static periods naturally test delta idle suppression!
            img = self.render_frame()
            await self._on_frame(img)
            elapsed = time.monotonic() - t0
            await asyncio.sleep(max(0.005, interval - elapsed))


class PlaywrightCdpBrowserManager(BaseBrowserManager):
    """Live headless Chromium (1280x800) manager via Playwright + Chrome DevTools Protocol."""

    def __init__(
        self,
        on_frame: FrameCallback,
        on_event: JsonCallback,
        width: int = 1280,
        height: int = 800,
        initial_url: str = "https://example.com",
        headless: bool = True,
        screencast_quality: int = 85,
    ) -> None:
        self._on_frame = on_frame
        self._on_event = on_event
        self._width = width
        self._height = height
        self._url = initial_url
        self._title = "Chromium"
        self._headless = headless
        self._screencast_quality = screencast_quality
        self._running = False
        self._playwright = None
        self._browser = None
        self._page = None
        self._cdp = None

    async def start(self) -> None:
        if self._running:
            return
        from playwright.async_api import async_playwright
        import base64

        self._playwright = await async_playwright().start()
        self._browser = await self._playwright.chromium.launch(headless=self._headless)
        context = await self._browser.new_context(viewport={"width": self._width, "height": self._height})
        self._page = await context.new_page()
        self._cdp = await context.new_cdp_session(self._page)

        await self._cdp.send("Page.enable")
        await self._cdp.send("Runtime.enable")
        await self._cdp.send("Log.enable")

        async def _on_screencast_frame(params: dict[str, Any]) -> None:
            session_id = params.get("sessionId")
            if session_id is not None and self._cdp is not None:
                asyncio.create_task(self._cdp.send("Page.screencastFrameAck", {"sessionId": session_id}))
            data_b64 = params.get("data")
            if data_b64:
                raw = base64.b64decode(data_b64)
                with Image.open(io.BytesIO(raw)) as im:
                    await self._on_frame(im.convert("RGB"))

        async def _on_exception(params: dict[str, Any]) -> None:
            details = params.get("exceptionDetails", {})
            text = details.get("text") or "Uncaught exception"
            await self._on_event(
                {
                    "type": "devtools",
                    "source": "exception",
                    "level": "error",
                    "text": str(text)[:240],
                    "ts": int(time.time() * 1000),
                }
            )

        async def _on_navigated(_: Any) -> None:
            if self._page is not None:
                self._url = self._page.url
                self._title = await self._page.title()
                await self._on_event(self.current_status().to_payload())

        self._cdp.on("Page.screencastFrame", _on_screencast_frame)
        self._cdp.on("Runtime.exceptionThrown", _on_exception)
        self._page.on("framenavigated", _on_navigated)

        await self._page.goto(self._url, wait_until="domcontentloaded")
        self._url = self._page.url
        self._title = await self._page.title()
        self._running = True
        await self._on_event(self.current_status().to_payload())
        await self._cdp.send(
            "Page.startScreencast",
            {
                "format": "jpeg",
                "quality": self._screencast_quality,
                "maxWidth": self._width,
                "maxHeight": self._height,
                "everyNthFrame": 1,
            },
        )

    async def stop(self) -> None:
        self._running = False
        if self._cdp is not None:
            try:
                await self._cdp.send("Page.stopScreencast")
            except Exception:
                pass
        if self._browser is not None:
            await self._browser.close()
        if self._playwright is not None:
            await self._playwright.stop()
        self._cdp = None
        self._page = None
        self._browser = None
        self._playwright = None

    def is_running(self) -> bool:
        return self._running

    def current_status(self) -> BrowserStatus:
        return BrowserStatus(connected=self._running, url=self._url, title=self._title)

    async def dispatch_mouse(self, event: dict[str, Any]) -> None:
        if self._cdp is not None:
            await self._cdp.send("Input.dispatchMouseEvent", event)

    async def dispatch_key(self, event: dict[str, Any]) -> None:
        if self._cdp is not None:
            await self._cdp.send("Input.dispatchKeyEvent", event)
