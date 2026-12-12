from __future__ import annotations

from dataclasses import asdict, dataclass
import time
from typing import Any, Awaitable, Callable

VALID_CURSOR_ACTIONS = frozenset({"move", "click", "type", "scroll", "idle"})


@dataclass(frozen=True)
class CursorEvent:
    x: int
    y: int
    action: str
    label: str
    ts: int

    def to_payload(self) -> dict[str, Any]:
        d = asdict(self)
        d["type"] = "cursor"
        return d


class CursorBus:
    """Validates and fans out AI agent cursor events to active viewers."""

    def __init__(self, width: int = 1280, height: int = 800) -> None:
        self._width = width
        self._height = height
        self._listeners: set[Callable[[dict[str, Any]], Awaitable[None]]] = set()
        self.last_event: CursorEvent | None = None

    def subscribe(self, cb: Callable[[dict[str, Any]], Awaitable[None]]) -> None:
        self._listeners.add(cb)

    def unsubscribe(self, cb: Callable[[dict[str, Any]], Awaitable[None]]) -> None:
        self._listeners.discard(cb)

    def normalize(
        self,
        x: int,
        y: int,
        action: str = "move",
        label: str = "",
        ts: int | None = None,
    ) -> CursorEvent:
        cx = max(0, min(self._width - 1, int(x)))
        cy = max(0, min(self._height - 1, int(y)))
        act = action if action in VALID_CURSOR_ACTIONS else "move"
        stamp = int(time.time() * 1000) if ts is None else int(ts)
        return CursorEvent(x=cx, y=cy, action=act, label=str(label)[:80], ts=stamp)

    async def publish(
        self,
        x: int,
        y: int,
        action: str = "move",
        label: str = "",
        ts: int | None = None,
    ) -> CursorEvent:
        ev = self.normalize(x=x, y=y, action=action, label=label, ts=ts)
        self.last_event = ev
        payload = ev.to_payload()
        for listener in list(self._listeners):
            await listener(payload)
        return ev
