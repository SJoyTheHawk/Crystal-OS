from __future__ import annotations

import time

import jwt
import pytest

from app.auth import AuthError, TicketStore, create_dev_jwt, verify_bearer_jwt


def test_jwt_verification_valid_and_invalid() -> None:
    secret = "unit-test-secret-key-32-bytes-long"
    token = create_dev_jwt(secret, subject="p4-unit-01", role="operator", ttl_sec=60)
    claims = verify_bearer_jwt(f"Bearer {token}", secret)
    assert claims.subject == "p4-unit-01"
    assert claims.role == "operator"

    with pytest.raises(AuthError):
        verify_bearer_jwt(None, secret)

    with pytest.raises(AuthError):
        verify_bearer_jwt("Basic abc", secret)

    with pytest.raises(AuthError):
        verify_bearer_jwt(f"Bearer {token}", "wrong-secret")

    expired = jwt.encode({"sub": "x", "exp": int(time.time()) - 10}, secret, algorithm="HS256")
    with pytest.raises(AuthError):
        verify_bearer_jwt(f"Bearer {expired}", secret)


def test_ticket_store_single_use_and_expiry() -> None:
    store = TicketStore(ttl_sec=30)
    entry = store.issue("p4-unit-01", now=100.0)
    assert len(entry.ticket) >= 32

    # Consumed once succeeds; second attempt fails.
    consumed = store.consume(entry.ticket, now=110.0)
    assert consumed is not None
    assert consumed.subject == "p4-unit-01"
    assert store.consume(entry.ticket, now=110.5) is None

    # Expired ticket fails.
    entry2 = store.issue("p4-unit-02", now=200.0)
    assert store.consume(entry2.ticket, now=230.1) is None
    assert store.consume(None, now=205.0) is None
