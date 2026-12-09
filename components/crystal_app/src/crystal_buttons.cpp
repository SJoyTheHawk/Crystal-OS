/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#include "crystal_app.hpp"

namespace {
CrystalButtonBackend s_backend;
CrystalButtons *s_focus = nullptr;
uint32_t s_epoch = 1, s_next_id = 1;
bool s_dispatching = false;
}

void crystal_app_set_button_backend(const CrystalButtonBackend &backend)
{
    s_backend = backend;
    if (s_backend.set_epoch) s_backend.set_epoch(s_epoch);
}
void crystal_app_cancel_button_focus() { CrystalButtons::focus(nullptr); }

CrystalButtons::~CrystalButtons()
{
    // A derived app may already be gone. Destruction must never call it back.
    open_ = enabled_ = interacting_ = false;
    end();
}
bool CrystalButtons::available(CrystalButtonId button)
{ return s_backend.available && s_backend.available(button); }
bool CrystalButtons::state(CrystalButtonId button, CrystalButtonState *out) const
{ return out && s_focus == this && enabled_ && s_backend.state && s_backend.state(button, out); }

CrystalButtons::Subscription CrystalButtons::on(CrystalButtonId button, CrystalButtonMask mask,
                                               Callback callback, void *context)
{
    if (!open_ || !callback || !mask || (mask & ~kCrystalButtonAllEvents) ||
        !available(button) || s_next_id > INT32_MAX) return 0;
    CrystalButtonState current;
    if (!s_backend.state || !s_backend.state(button, &current)) return 0;
    for (auto &listener : listeners_) if (!listener.id) {
        listener = {s_next_id++, mask, callback, context, current.gesture};
        return listener.id;
    }
    return 0;
}
bool CrystalButtons::off(Subscription id)
{
    for (auto &listener : listeners_) if (id && listener.id == id) { listener = {}; return true; }
    return false;
}
void CrystalButtons::clear() { for (auto &listener : listeners_) listener = {}; }
void CrystalButtons::begin() { end(); open_ = true; }
void CrystalButtons::resume() { enabled_ = open_; }
void CrystalButtons::pause()
{
    if (s_focus == this) focus(nullptr);
    enabled_ = false;
}
void CrystalButtons::end() { pause(); open_ = false; clear(); }

void CrystalButtons::focus(CrystalButtons *next)
{
    if (next == s_focus) return;
    auto *previous = s_focus;
    s_focus = nullptr;
    // Invalidate queued press/release groups before calling user code.
    if (++s_epoch == 0) ++s_epoch;
    if (s_backend.set_epoch) s_backend.set_epoch(s_epoch);
    if (previous) previous->cancel(CrystalButtonCancelReason::FocusLost);
    s_focus = next && next->enabled_ ? next : nullptr;
}
void CrystalButtons::cancel(CrystalButtonCancelReason reason)
{
    if (!interacting_) return;
    auto event = last_;
    event.type = CrystalButtonEventType::Cancel; event.reason = reason; event.pressed = false;
    if (s_backend.now_ms) event.timestamp_ms = s_backend.now_ms();
    event.held_ms += event.timestamp_ms - last_.timestamp_ms;
    dispatch(event);
}
void CrystalButtons::dispatch(const CrystalButtonEvent &event)
{
    if (!open_ || !enabled_) return;
    last_ = event;
    interacting_ = event.pressed && event.type != CrystalButtonEventType::Cancel;
    std::array<Subscription, kMaxListeners> ids{};
    for (size_t i = 0; i < listeners_.size(); ++i) ids[i] = listeners_[i].id;
    const uint32_t epoch = s_epoch;
    for (auto id : ids) {
        if (!open_ || !enabled_ || s_epoch != epoch) break;
        for (const auto &row : listeners_) if (id && row.id == id) {
            // Copy before calling: callbacks may unsubscribe themselves/others.
            const Listener listener = row;
            if (event.gesture > listener.after_gesture && (listener.mask & crystal_button_mask(event.type)))
                listener.callback(event, listener.context);
            break;
        }
    }
}

void crystal_app_dispatch_buttons(CrystalApp *foreground)
{
    if (s_dispatching) return;
    s_dispatching = true;
    struct Reset { ~Reset() { s_dispatching = false; } } reset;
    CrystalButtons *next = foreground ? &foreground->buttons() : nullptr;
    if (next && !next->enabled_) next = nullptr;
    CrystalButtons::focus(next);
    if (!s_backend.poll) return;
    CrystalButtonEvent event;
    // Bound the work per UI tick; HAL never waits on an app callback.
    for (unsigned i = 0; i < 32 && s_backend.poll(&event); ++i) {
        if (!s_focus) continue;
        if (event.reason == CrystalButtonCancelReason::Overflow) {
            s_focus->cancel(CrystalButtonCancelReason::Overflow);
        } else if (event.epoch == s_epoch) {
            s_focus->dispatch(event);
        }
    }
}
