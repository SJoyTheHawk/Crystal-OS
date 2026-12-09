/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#pragma once
#include <array>
#include "crystal_button.hpp"

class CrystalApp;
struct CrystalButtonBackend {
    bool (*available)(CrystalButtonId) = nullptr;
    bool (*state)(CrystalButtonId, CrystalButtonState *) = nullptr;
    bool (*poll)(CrystalButtonEvent *) = nullptr;
    void (*set_epoch)(uint32_t) = nullptr;
    uint32_t (*now_ms)() = nullptr;
};
// Installed by the shell once, before starting apps. No backend means unavailable.
void crystal_app_set_button_backend(const CrystalButtonBackend &backend);
// UI-task only. Shell passes the app that currently owns input, or nullptr.
void crystal_app_dispatch_buttons(CrystalApp *foreground);
void crystal_app_cancel_button_focus();

class CrystalButtons final {
public:
    using Subscription = uint32_t;
    using Callback = void (*)(const CrystalButtonEvent &, void *);
    static constexpr size_t kMaxListeners = 8;
    ~CrystalButtons();
    CrystalButtons() = default;
    CrystalButtons(const CrystalButtons &) = delete;
    CrystalButtons &operator=(const CrystalButtons &) = delete;
    // Register in onCreate. IDs remain valid across pause/resume. All methods
    // and callbacks run on the UI task; callback delivery is never synchronous
    // with registration. Zero means invalid/unavailable/full/closed.
    Subscription on(CrystalButtonId button, CrystalButtonMask events, Callback callback, void *context = nullptr);
    bool off(Subscription subscription);
    void clear();
    static bool available(CrystalButtonId button);
    // Current state is available only to the foreground app. No background polling.
    bool state(CrystalButtonId button, CrystalButtonState *out) const;

private:
    friend class CrystalApp;
    friend void crystal_app_dispatch_buttons(CrystalApp *);
    friend void crystal_app_cancel_button_focus();
    struct Listener {
        Subscription id = 0; CrystalButtonMask mask = 0; Callback callback = nullptr;
        void *context = nullptr; uint64_t after_gesture = 0;
    };
    void begin();
    void pause();
    void resume();
    void end();
    void dispatch(const CrystalButtonEvent &event);
    void cancel(CrystalButtonCancelReason reason);
    static void focus(CrystalButtons *next);
    std::array<Listener, kMaxListeners> listeners_{};
    bool open_ = false, enabled_ = false, interacting_ = false;
    CrystalButtonEvent last_{};
};
