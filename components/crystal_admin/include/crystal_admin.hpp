/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace crystal_admin {
constexpr unsigned kPinLength = 6;
constexpr unsigned kIterations = 10000;
constexpr unsigned kFailureLimit = 5;
constexpr uint64_t kLockoutMs = 60000;
constexpr uint64_t kIdleTimeoutMs = 180000;
constexpr uint64_t kSessionMs = 1800000;
constexpr size_t kTokenSize = 33; // 128 random bits, hex encoded, including NUL.

struct Credential {
    uint32_t version = 1;
    uint8_t salt[16] = {};
    uint8_t hash[32] = {};
};
enum class Load { Missing, Found, Error };
enum class Result { Ok, InvalidPin, WrongPin, Locked, NotProvisioned, InvalidToken, StorageError, NotReady };

// The portable policy and actual PBKDF2 implementation have no ESP-IDF or UI dependency.
struct Backend {
    virtual ~Backend() = default;
    virtual Load load(Credential &credential) = 0;
    virtual bool save(const Credential &credential) = 0;
    virtual void random(uint8_t *out, size_t size) = 0;
    virtual uint64_t now_ms() const = 0;
};

void derive(const char *pin, const uint8_t salt[16], uint8_t hash[32]);

class Auth {
public:
    explicit Auth(Backend &backend) : backend_(backend) {}
    ~Auth();
    Auth(const Auth &) = delete;
    Auth &operator=(const Auth &) = delete;
    bool initialize(char setup_token[kTokenSize]);
    bool provisioned() const { return ready_ && provisioned_; }
    Result issue_reset_token(char token[kTokenSize]);
    Result provision(const char *token, const char *pin, const char *confirmation);
    Result change_pin(const char *current, const char *pin, const char *confirmation);
    Result authenticate(const char *pin);
    unsigned failures();
    unsigned lockout_seconds();
    bool session_active() const { return session_; }
    bool session_expired() const;
    void touch();
    void sign_out();
private:
    void issue_token(char out[kTokenSize]);
    Result verify(const char *pin);
    Result store(const char *pin);
    void expire_lockout();
    Backend &backend_;
    Credential credential_{};
    char token_[kTokenSize] = {};
    bool ready_ = false, provisioned_ = false, session_ = false;
    unsigned failures_ = 0;
    uint64_t locked_until_ = 0, started_at_ = 0, touched_at_ = 0;
};
}

// Firmware facade serializes console and UI calls. Timers only read cached RAM.
bool crystal_admin_init();
bool crystal_admin_console_start();
bool crystal_admin_provisioned();
crystal_admin::Result crystal_admin_authenticate(const char *pin);
unsigned crystal_admin_failures();
unsigned crystal_admin_lockout_seconds();
bool crystal_admin_session_active();
bool crystal_admin_session_expired();
void crystal_admin_touch();
void crystal_admin_sign_out();
