/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#include "crystal_admin.hpp"
#include "sodium.h"
#include <string.h>

namespace crystal_admin {
namespace {
bool valid_pin(const char *pin)
{
    if (pin == nullptr || strnlen(pin, kPinLength + 1) != kPinLength) return false;
    for (unsigned i = 0; i < kPinLength; ++i) if (pin[i] < '0' || pin[i] > '9') return false;
    return true;
}
}

void derive(const char *pin, const uint8_t salt[16], uint8_t hash[32])
{
    if (!valid_pin(pin)) { sodium_memzero(hash, 32); return; }
    // PBKDF2-HMAC-SHA256, one 32-byte block (RFC 8018, section 5.2).
    const uint8_t block[] = {0, 0, 0, 1};
    uint8_t u[32], key[64] = {}, inner_pad[64], outer_pad[64], inner[32];
    memcpy(key, pin, strlen(pin));
    for (size_t i = 0; i < sizeof(key); ++i) {
        inner_pad[i] = key[i] ^ 0x36;
        outer_pad[i] = key[i] ^ 0x5c;
    }
    crypto_hash_sha256_state round;
    crypto_hash_sha256_init(&round);
    crypto_hash_sha256_update(&round, inner_pad, sizeof(inner_pad));
    crypto_hash_sha256_update(&round, salt, 16);
    crypto_hash_sha256_update(&round, block, sizeof(block));
    crypto_hash_sha256_final(&round, inner);
    crypto_hash_sha256_init(&round);
    crypto_hash_sha256_update(&round, outer_pad, sizeof(outer_pad));
    crypto_hash_sha256_update(&round, inner, sizeof(inner));
    crypto_hash_sha256_final(&round, u);
    memcpy(hash, u, sizeof(u));
    for (unsigned i = 1; i < kIterations; ++i) {
        crypto_hash_sha256_init(&round);
        crypto_hash_sha256_update(&round, inner_pad, sizeof(inner_pad));
        crypto_hash_sha256_update(&round, u, sizeof(u));
        crypto_hash_sha256_final(&round, inner);
        crypto_hash_sha256_init(&round);
        crypto_hash_sha256_update(&round, outer_pad, sizeof(outer_pad));
        crypto_hash_sha256_update(&round, inner, sizeof(inner));
        crypto_hash_sha256_final(&round, u);
        for (unsigned j = 0; j < sizeof(u); ++j) hash[j] ^= u[j];
    }
    sodium_memzero(u, sizeof(u));
    sodium_memzero(key, sizeof(key));
    sodium_memzero(inner_pad, sizeof(inner_pad));
    sodium_memzero(outer_pad, sizeof(outer_pad));
    sodium_memzero(inner, sizeof(inner));
    sodium_memzero(&round, sizeof(round));
}

Auth::~Auth()
{
    sodium_memzero(&credential_, sizeof(credential_));
    sodium_memzero(token_, sizeof(token_));
}

bool Auth::initialize(char setup_token[kTokenSize])
{
    setup_token[0] = '\0';
    if (ready_) return true; // Do not re-emit an existing token.
    const auto loaded = backend_.load(credential_);
    if (loaded == Load::Error || (loaded == Load::Found && credential_.version != 1)) return false;
    provisioned_ = loaded == Load::Found;
    ready_ = true;
    if (!provisioned_) issue_token(setup_token);
    return true;
}

void Auth::issue_token(char out[kTokenSize])
{
    uint8_t bytes[16];
    backend_.random(bytes, sizeof(bytes));
    sodium_bin2hex(token_, sizeof(token_), bytes, sizeof(bytes));
    memcpy(out, token_, sizeof(token_));
    sodium_memzero(bytes, sizeof(bytes));
}

Result Auth::issue_reset_token(char token[kTokenSize])
{
    token[0] = '\0';
    if (!ready_) return Result::NotReady;
    sign_out();
    issue_token(token); // Replaces any earlier setup/reset token.
    return Result::Ok;
}

Result Auth::store(const char *pin)
{
    Credential next;
    backend_.random(next.salt, sizeof(next.salt));
    derive(pin, next.salt, next.hash);
    if (!backend_.save(next)) {
        sodium_memzero(&next, sizeof(next));
        return Result::StorageError;
    }
    credential_ = next;
    sodium_memzero(&next, sizeof(next));
    provisioned_ = true;
    failures_ = 0;
    locked_until_ = 0;
    sodium_memzero(token_, sizeof(token_));
    sign_out();
    return Result::Ok;
}

Result Auth::provision(const char *token, const char *pin, const char *confirmation)
{
    if (!ready_) return Result::NotReady;
    if (token == nullptr || token_[0] == '\0' || strnlen(token, kTokenSize) != kTokenSize - 1 ||
            sodium_memcmp(token_, token, kTokenSize - 1) != 0) return Result::InvalidToken;
    if (!valid_pin(pin) || !valid_pin(confirmation) || strcmp(pin, confirmation)) return Result::InvalidPin;
    return store(pin);
}

void Auth::expire_lockout()
{
    if (locked_until_ != 0 && backend_.now_ms() >= locked_until_) {
        locked_until_ = 0;
        failures_ = 0;
    }
}

unsigned Auth::lockout_seconds()
{
    expire_lockout();
    return locked_until_ == 0 ? 0 : static_cast<unsigned>((locked_until_ - backend_.now_ms() + 999) / 1000);
}

unsigned Auth::failures() { expire_lockout(); return failures_; }

Result Auth::verify(const char *pin)
{
    if (!ready_) return Result::NotReady;
    if (!provisioned_) return Result::NotProvisioned;
    expire_lockout();
    if (locked_until_) return Result::Locked;
    uint8_t computed[32] = {};
    const bool valid = valid_pin(pin);
    if (valid) derive(pin, credential_.salt, computed);
    const bool matches = valid && sodium_memcmp(computed, credential_.hash, sizeof(computed)) == 0;
    sodium_memzero(computed, sizeof(computed));
    if (!matches) {
        if (++failures_ >= kFailureLimit) {
            locked_until_ = backend_.now_ms() + kLockoutMs;
            return Result::Locked;
        }
        return Result::WrongPin;
    }
    failures_ = 0;
    return Result::Ok;
}

Result Auth::authenticate(const char *pin)
{
    const auto result = verify(pin);
    if (result == Result::Ok) { session_ = true; started_at_ = touched_at_ = backend_.now_ms(); }
    return result;
}

Result Auth::change_pin(const char *current, const char *pin, const char *confirmation)
{
    const auto result = verify(current);
    if (result != Result::Ok) return result;
    if (!valid_pin(pin) || !valid_pin(confirmation) || strcmp(pin, confirmation)) return Result::InvalidPin;
    return store(pin);
}

bool Auth::session_expired() const
{
    if (!session_) return false;
    const uint64_t now = backend_.now_ms();
    return now - touched_at_ >= kIdleTimeoutMs || now - started_at_ >= kSessionMs;
}
void Auth::touch() { if (session_ && !session_expired()) touched_at_ = backend_.now_ms(); }
void Auth::sign_out() { session_ = false; started_at_ = touched_at_ = 0; }
}
