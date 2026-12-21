// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_HOLD_TO_SPEAK_CONTROLLER_H_
#define CHROME_BROWSER_TTC_CORE_HOLD_TO_SPEAK_CONTROLLER_H_

#include <memory>
#include <variant>

#include "base/memory/raw_ref.h"
#include "chrome/browser/voice/hotkeys/hotkey.h"
#include "chrome/browser/voice/hotkeys/hotkey_hold_watcher.h"
#include "chrome/browser/voice/hotkeys/hotkey_registration_delegate.h"
#include "components/prefs/pref_change_registrar.h"
#include "ui/base/accelerators/accelerator.h"

namespace voice {
class ModifierKeyPressObserver;
}  // namespace voice

namespace ttc {

class SessionViewDelegate;

// Hold-to-speak for a TTC session. While the session is live, holding the
// hold-to-speak shortcut (prefs::kTtcHoldToSpeakShortcut) for
// kTtcHoldToSpeakThreshold turns the microphone on, and releasing it turns
// the microphone off. Shorter presses do nothing. The hotkey works while any of
// the profile's browser windows, or the session's voice plate, has focus.
//
// The shortcut may also be a single key (see voice::kVoiceSingleKeyHotkeys).
// A modifier by itself, such as Right Ctrl, is observed rather than registered
// as an accelerator, uses voice::kModifierKeyHoldThreshold, and a press of
// another key (e.g. Ctrl+C) before the threshold cancels the hold.
//
// Owned by SessionViewImpl, so the hotkey is only registered during a session.
class HoldToSpeakController : public ui::AcceleratorTarget {
 public:
  // The hotkey is registered with the profile's browser windows through
  // `browser_registration_delegate`, and with the session's voice plate, which
  // has its own FocusManager, through `overlay_registration_delegate`.
  // `delegate` and `overlay_registration_delegate` must outlive `this`. The
  // constructor only calls `delegate.GetProfile()`, since the delegate may
  // still be being constructed.
  HoldToSpeakController(
      SessionViewDelegate& delegate,
      std::unique_ptr<voice::HotkeyRegistrationDelegate>
          browser_registration_delegate,
      voice::HotkeyRegistrationDelegate& overlay_registration_delegate);
  HoldToSpeakController(const HoldToSpeakController&) = delete;
  HoldToSpeakController& operator=(const HoldToSpeakController&) = delete;
  ~HoldToSpeakController() override;

  voice::HotkeyHoldWatcher* hold_watcher_for_testing() {
    return hold_watcher_.get();
  }
  // Non-null while the hotkey is a modifier by itself.
  voice::ModifierKeyPressObserver* modifier_key_observer_for_testing() {
    return modifier_key_observer();
  }

  // ui::AcceleratorTarget:
  bool AcceleratorPressed(const ui::Accelerator& accelerator) override;
  bool CanHandleAccelerators() const override;

 private:
  using ScopedRegistrationPtr =
      std::unique_ptr<voice::HotkeyRegistrationDelegate::ScopedRegistration>;
  struct AcceleratorWatchState {
    ScopedRegistrationPtr browser;
    ScopedRegistrationPtr overlay;
  };
  // Used only for modifier-only single keys; non-modifier single keys (e.g.
  // F13) register as accelerators and use AcceleratorWatchState.
  using ModifierKeyWatchState =
      std::unique_ptr<voice::ModifierKeyPressObserver>;
  using WatchState = std::variant<std::monostate,
                                  AcceleratorWatchState,
                                  ModifierKeyWatchState>;

  // Returns the hotkey from prefs, or an empty hotkey if there is none.
  voice::Hotkey GetHotkey() const;
  void UpdateRegistration();
  voice::ModifierKeyPressObserver* modifier_key_observer() const {
    auto* observer = std::get_if<ModifierKeyWatchState>(&watch_state_);
    return observer ? observer->get() : nullptr;
  }
  // Handles a press of a modifier-only hotkey, observed by
  // ModifierKeyWatchState.
  void OnModifierOnlyHotkeyPressed();
  // Starts watching a press of `hotkey` if the session is live.
  void StartHoldWatcher(const voice::Hotkey& hotkey);

  void OnHoldThresholdReached();
  void OnHoldEnded(voice::HotkeyHoldWatcher::Result result);

  const raw_ref<SessionViewDelegate> delegate_;
  // Used only while `watch_state_` holds AcceleratorWatchState, kept for the
  // controller's lifetime so the shortcut pref can switch back to an
  // accelerator at runtime. Declared before `watch_state_` so registrations are
  // destroyed before the delegates.
  const std::unique_ptr<voice::HotkeyRegistrationDelegate>
      browser_registration_delegate_;
  const raw_ref<voice::HotkeyRegistrationDelegate>
      overlay_registration_delegate_;
  PrefChangeRegistrar pref_registrar_;
  // Mutually exclusive watch state: unset (monostate), accelerator
  // registrations, or an observer for a modifier-only hotkey.
  WatchState watch_state_;
  // Watches the hotkey from its press until its release.
  std::unique_ptr<voice::HotkeyHoldWatcher> hold_watcher_;
};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_HOLD_TO_SPEAK_CONTROLLER_H_
