from __future__ import annotations

from dataclasses import dataclass
from typing import Any, Protocol

VALID_MOUSE_EVENTS = frozenset({"mousePressed", "mouseMoved", "mouseReleased", "mouseWheel"})
VALID_MOUSE_BUTTONS = frozenset({"left", "right", "middle", "none"})
VALID_KEY_EVENTS = frozenset({"keyDown", "keyUp", "char"})


class BrowserInputSink(Protocol):
    async def dispatch_mouse(self, event: dict[str, Any]) -> None: ...
    async def dispatch_key(self, event: dict[str, Any]) -> None: ...


@dataclass
class InputValidationError(ValueError):
    reason: str


class InputRouter:
    """Validates remote input coordinates/events and arbitrates Take-Over ownership."""

    def __init__(self, width: int = 1280, height: int = 800) -> None:
        self._width = width
        self._height = height
        self._take_over_viewer_id: str | None = None

    @property
    def take_over_active(self) -> bool:
        return self._take_over_viewer_id is not None

    @property
    def take_over_viewer_id(self) -> str | None:
        return self._take_over_viewer_id

    def set_take_over(self, viewer_id: str, active: bool) -> bool:
        if active:
            self._take_over_viewer_id = viewer_id
            return True
        if self._take_over_viewer_id == viewer_id:
            self._take_over_viewer_id = None
        return False

    def release_viewer(self, viewer_id: str) -> None:
        if self._take_over_viewer_id == viewer_id:
            self._take_over_viewer_id = None

    def normalize_mouse_event(self, raw: dict[str, Any]) -> dict[str, Any]:
        event_type = raw.get("eventType")
        if event_type not in VALID_MOUSE_EVENTS:
            raise InputValidationError(f"Unsupported mouse eventType: {event_type!r}")

        try:
            x = int(raw["x"])
            y = int(raw["y"])
        except (KeyError, TypeError, ValueError) as exc:
            raise InputValidationError("Invalid mouse coordinates") from exc

        cx = max(0, min(self._width - 1, x))
        cy = max(0, min(self._height - 1, y))

        if event_type == "mouseWheel":
            delta_x = max(-2400, min(2400, int(raw.get("deltaX", 0))))
            delta_y = max(-2400, min(2400, int(raw.get("deltaY", 0))))
            return {
                "type": "mouseWheel",
                "x": cx,
                "y": cy,
                "deltaX": delta_x,
                "deltaY": delta_y,
            }

        button = str(raw.get("button", "left"))
        if button not in VALID_MOUSE_BUTTONS:
            raise InputValidationError(f"Unsupported mouse button: {button!r}")

        normalized: dict[str, Any] = {
            "type": event_type,
            "x": cx,
            "y": cy,
            "button": button,
        }
        if event_type in ("mousePressed", "mouseReleased"):
            normalized["clickCount"] = max(1, min(3, int(raw.get("clickCount", 1))))
        return normalized

    def normalize_key_event(self, raw: dict[str, Any]) -> dict[str, Any]:
        event_type = raw.get("eventType")
        if event_type not in VALID_KEY_EVENTS:
            raise InputValidationError(f"Unsupported key eventType: {event_type!r}")
        key = str(raw.get("key") or "")
        code = str(raw.get("code") or "")
        if not key or not code:
            raise InputValidationError("Missing key or code")

        normalized: dict[str, Any] = {
            "type": event_type,
            "key": key[:32],
            "code": code[:32],
        }
        text = raw.get("text")
        if text is not None and str(text) != "":
            normalized["text"] = str(text)[:16]
        return normalized

    async def handle_viewer_input(
        self,
        viewer_id: str,
        msg: dict[str, Any],
        sink: BrowserInputSink,
    ) -> bool:
        msg_type = msg.get("type")
        if msg_type == "take_over":
            self.set_take_over(viewer_id, bool(msg.get("active", False)))
            return True

        if self._take_over_viewer_id != viewer_id:
            return False

        if msg_type == "mouse":
            ev = self.normalize_mouse_event(msg)
            await sink.dispatch_mouse(ev)
            return True
        if msg_type == "key":
            ev = self.normalize_key_event(msg)
            await sink.dispatch_key(ev)
            return True
        return False
