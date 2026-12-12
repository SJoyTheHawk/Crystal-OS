from __future__ import annotations

from dataclasses import dataclass
import secrets
import threading
import time
from typing import Any

import jwt


class AuthError(Exception):
    """Raised when JWT authentication fails."""


@dataclass(frozen=True)
class AuthClaims:
    subject: str
    role: str
    raw: dict[str, Any]


def create_dev_jwt(
    secret: str,
    subject: str = "esp32-p4-console",
    role: str = "operator",
    ttl_sec: int = 3600,
    algorithm: str = "HS256",
) -> str:
    now = int(time.time())
    payload = {
        "sub": subject,
        "role": role,
        "iat": now,
        "exp": now + ttl_sec,
    }
    return jwt.encode(payload, secret, algorithm=algorithm)


def verify_bearer_jwt(authorization_header: str | None, secret: str, algorithm: str = "HS256") -> AuthClaims:
    if not authorization_header:
        raise AuthError("Missing Authorization header")
    parts = authorization_header.split(" ", 1)
    if len(parts) != 2 or parts[0].lower() != "bearer" or not parts[1].strip():
        raise AuthError("Invalid Authorization scheme")
    token = parts[1].strip()
    try:
        decoded = jwt.decode(token, secret, algorithms=[algorithm])
    except jwt.PyJWTError as exc:
        raise AuthError(f"Invalid JWT: {exc}") from exc

    subject = str(decoded.get("sub") or "anonymous")
    role = str(decoded.get("role") or "operator")
    return AuthClaims(subject=subject, role=role, raw=decoded)


@dataclass
class TicketEntry:
    ticket: str
    subject: str
    role: str
    expires_at: float


class TicketStore:
    """Thread-safe single-use WebSocket stream ticket store."""

    def __init__(self, ttl_sec: int = 30) -> None:
        self._ttl_sec = max(1, int(ttl_sec))
        self._lock = threading.Lock()
        self._tickets: dict[str, TicketEntry] = {}

    @property
    def ttl_sec(self) -> int:
        return self._ttl_sec

    def issue(self, subject: str, role: str = "operator", now: float | None = None) -> TicketEntry:
        ts = time.monotonic() if now is None else now
        token = secrets.token_urlsafe(32)
        entry = TicketEntry(
            ticket=token,
            subject=subject,
            role=role,
            expires_at=ts + self._ttl_sec,
        )
        with self._lock:
            self._prune_expired_locked(ts)
            self._tickets[token] = entry
        return entry

    def consume(self, ticket: str | None, now: float | None = None) -> TicketEntry | None:
        if not ticket:
            return None
        ts = time.monotonic() if now is None else now
        with self._lock:
            self._prune_expired_locked(ts)
            entry = self._tickets.pop(ticket, None)
            if entry is None:
                return None
            if entry.expires_at < ts:
                return None
            return entry

    def _prune_expired_locked(self, ts: float) -> None:
        expired = [k for k, v in self._tickets.items() if v.expires_at < ts]
        for k in expired:
            del self._tickets[k]
