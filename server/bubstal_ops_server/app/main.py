from __future__ import annotations

from contextlib import asynccontextmanager
from pathlib import Path
from typing import Any

from starlette.applications import Starlette
from starlette.requests import Request
from starlette.responses import HTMLResponse, JSONResponse
from starlette.routing import Route, WebSocketRoute
from starlette.websockets import WebSocket

from .auth import AuthError, TicketStore, create_dev_jwt, verify_bearer_jwt
from .browser_manager import (
    BaseBrowserManager,
    PlaywrightCdpBrowserManager,
    SyntheticBrowserManager,
)
from .config import Settings
from .cursor_bus import CursorBus
from .input_router import InputRouter
from .ws_hub import StreamHub

WEB_CONSOLE_PATH = Path(__file__).resolve().parent / "web_console" / "index.html"


class BubstalServerState:
    def __init__(self, settings: Settings) -> None:
        self.settings = settings
        self.tickets = TicketStore(ttl_sec=settings.ticket_ttl_sec)
        self.input_router = InputRouter(width=settings.viewport_width, height=settings.viewport_height)
        self.cursor_bus = CursorBus(width=settings.viewport_width, height=settings.viewport_height)
        self.hub = StreamHub(settings=settings, input_router=self.input_router)
        self.browser: BaseBrowserManager = self._build_browser_manager()
        self.cursor_bus.subscribe(self.hub.broadcast_json)

    def _build_browser_manager(self) -> BaseBrowserManager:
        if self.settings.browser_backend == "cdp":
            return PlaywrightCdpBrowserManager(
                on_frame=self.hub.on_source_frame,
                on_event=self.hub.broadcast_json,
                width=self.settings.viewport_width,
                height=self.settings.viewport_height,
                initial_url=self.settings.initial_url,
                headless=self.settings.cdp_headless,
                screencast_quality=self.settings.cdp_screencast_quality,
            )
        return SyntheticBrowserManager(
            on_frame=self.hub.on_source_frame,
            on_event=self.hub.broadcast_json,
            width=self.settings.viewport_width,
            height=self.settings.viewport_height,
            initial_url=self.settings.initial_url,
            fps=self.settings.max_fps,
        )


def create_app(settings: Settings | None = None) -> Starlette:
    cfg = settings or Settings()
    srv = BubstalServerState(cfg)

    @asynccontextmanager
    async def lifespan(_: Starlette):
        await srv.browser.start()
        try:
            yield
        finally:
            await srv.browser.stop()

    async def health(_: Request) -> JSONResponse:
        return JSONResponse(
            {
                "status": "ok",
                "backend": cfg.browser_backend,
                "browser_running": srv.browser.is_running(),
                "viewers": srv.hub.viewer_count,
                "take_over_active": srv.input_router.take_over_active,
            }
        )

    async def stream_ticket(request: Request) -> JSONResponse:
        try:
            claims = verify_bearer_jwt(
                request.headers.get("authorization"),
                secret=cfg.jwt_secret,
                algorithm=cfg.jwt_algorithm,
            )
        except AuthError as exc:
            return JSONResponse({"detail": str(exc)}, status_code=401)

        if not srv.browser.is_running():
            return JSONResponse({"detail": "Browser backend is not running"}, status_code=503)

        entry = srv.tickets.issue(subject=claims.subject, role=claims.role)
        return JSONResponse({"ticket": entry.ticket, "expires_in": srv.tickets.ttl_sec})

    async def dev_token(_: Request) -> JSONResponse:
        if not cfg.allow_dev_token:
            return JSONResponse({"detail": "Dev token endpoint disabled"}, status_code=403)
        token = create_dev_jwt(secret=cfg.jwt_secret, algorithm=cfg.jwt_algorithm)
        return JSONResponse({"token": token})

    async def post_cursor(request: Request) -> JSONResponse:
        try:
            body = await request.json()
        except Exception:
            return JSONResponse({"detail": "Invalid JSON"}, status_code=400)
        if not isinstance(body, dict):
            return JSONResponse({"detail": "JSON object required"}, status_code=400)
        ev = await srv.cursor_bus.publish(
            x=int(body.get("x", 0)),
            y=int(body.get("y", 0)),
            action=str(body.get("action", "move")),
            label=str(body.get("label", "")),
            ts=body.get("ts"),
        )
        return JSONResponse(ev.to_payload())

    async def get_take_over(_: Request) -> JSONResponse:
        return JSONResponse(
            {
                "active": srv.input_router.take_over_active,
                "viewer_id": srv.input_router.take_over_viewer_id,
            }
        )

    async def viewer_page(_: Request) -> HTMLResponse:
        return HTMLResponse(WEB_CONSOLE_PATH.read_text(encoding="utf-8"))

    async def stream_ws(websocket: WebSocket) -> None:
        ticket_str = websocket.query_params.get("ticket")
        entry = srv.tickets.consume(ticket_str)
        if entry is None:
            await websocket.close(code=4401, reason="Invalid or expired stream ticket")
            return
        await websocket.accept()
        initial_events: list[dict[str, Any]] = [srv.browser.current_status().to_payload()]
        if srv.cursor_bus.last_event is not None:
            initial_events.append(srv.cursor_bus.last_event.to_payload())
        await srv.hub.serve_viewer(
            websocket=websocket,
            subject=entry.subject,
            initial_events=initial_events,
            input_sink=srv.browser,
        )

    routes = [
        Route("/health", health, methods=["GET"]),
        Route("/viewer", viewer_page, methods=["GET"]),
        Route("/api/v1/agent/browser/stream-ticket", stream_ticket, methods=["POST"]),
        Route("/api/v1/agent/browser/dev-token", dev_token, methods=["POST"]),
        Route("/api/v1/agent/browser/cursor", post_cursor, methods=["POST"]),
        Route("/api/v1/agent/browser/take-over", get_take_over, methods=["GET"]),
        WebSocketRoute("/api/v1/agent/browser/stream", stream_ws),
    ]

    app = Starlette(routes=routes, lifespan=lifespan)
    app.state.bubstal = srv
    return app


app = create_app()
