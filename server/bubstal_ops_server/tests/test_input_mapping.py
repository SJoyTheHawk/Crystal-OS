from __future__ import annotations

import asyncio
from typing import Any

import pytest

from app.input_router import InputRouter, InputValidationError


class RecordingSink:
    def __init__(self) -> None:
        self.mouse_events: list[dict[str, Any]] = []
        self.key_events: list[dict[str, Any]] = []

    async def dispatch_mouse(self, event: dict[str, Any]) -> None:
        self.mouse_events.append(event)

    async def dispatch_key(self, event: dict[str, Any]) -> None:
        self.key_events.append(event)


def test_coordinate_clamping_and_validation() -> None:
    router = InputRouter(width=1280, height=800)

    m = router.normalize_mouse_event(
        {"type": "mouse", "eventType": "mousePressed", "x": 1500, "y": -20, "button": "left", "clickCount": 1}
    )
    assert m == {"type": "mousePressed", "x": 1279, "y": 0, "button": "left", "clickCount": 1}

    w = router.normalize_mouse_event(
        {"type": "mouse", "eventType": "mouseWheel", "x": 640, "y": 400, "deltaX": 0, "deltaY": 120}
    )
    assert w == {"type": "mouseWheel", "x": 640, "y": 400, "deltaX": 0, "deltaY": 120}

    k = router.normalize_key_event(
        {"type": "key", "eventType": "keyDown", "key": "5", "code": "Digit5", "text": "5"}
    )
    assert k == {"type": "keyDown", "key": "5", "code": "Digit5", "text": "5"}

    with pytest.raises(InputValidationError):
        router.normalize_mouse_event({"eventType": "bogus", "x": 0, "y": 0})

    with pytest.raises(InputValidationError):
        router.normalize_key_event({"eventType": "keyDown", "key": "", "code": ""})


def test_take_over_gating() -> None:
    router = InputRouter()
    sink = RecordingSink()

    async def run() -> None:
        # Ignored until take_over is active for this viewer.
        handled = await router.handle_viewer_input(
            "v1",
            {"type": "mouse", "eventType": "mousePressed", "x": 100, "y": 100},
            sink,
        )
        assert not handled
        assert len(sink.mouse_events) == 0

        await router.handle_viewer_input("v1", {"type": "take_over", "active": True}, sink)
        assert router.take_over_active
        assert router.take_over_viewer_id == "v1"

        # Another viewer cannot inject input while v1 holds Take-Over.
        assert not await router.handle_viewer_input(
            "v2",
            {"type": "key", "eventType": "keyDown", "key": "5", "code": "Digit5", "text": "5"},
            sink,
        )

        # v1 input succeeds.
        assert await router.handle_viewer_input(
            "v1",
            {"type": "key", "eventType": "keyDown", "key": "5", "code": "Digit5", "text": "5"},
            sink,
        )
        assert len(sink.key_events) == 1

        router.release_viewer("v1")
        assert not router.take_over_active

    asyncio.run(run())
