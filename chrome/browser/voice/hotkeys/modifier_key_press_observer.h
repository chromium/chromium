// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_VOICE_HOTKEYS_MODIFIER_KEY_PRESS_OBSERVER_H_
#define CHROME_BROWSER_VOICE_HOTKEYS_MODIFIER_KEY_PRESS_OBSERVER_H_

#include <memory>

#include "base/functional/callback.h"
#include "chrome/browser/voice/hotkeys/hotkey.h"
#include "ui/events/event_observer.h"

namespace views {
class EventMonitor;
}  // namespace views

namespace voice {

// Observes presses of a modifier-only hotkey, such as Right Ctrl, in all of
// the browser process's windows, and runs `on_pressed` when the key is pressed
// by itself, i.e. while no other modifier is held.
//
// Unlike accelerators, the key events are never consumed: pressing a modifier
// may be the start of another shortcut, such as Ctrl+C, which must keep
// working. For the same reason, `on_pressed` should not act on the press
// itself, but start a HotkeyHoldWatcher to tell taps, holds and other
// shortcuts apart.
//
// Events are only received while one of the browser process's windows is
// active. Callers must check that the press is for their profile.
class ModifierKeyPressObserver : public ui::EventObserver {
 public:
  // `hotkey` must be modifier-only (see Hotkey::IsModifierOnly()).
  ModifierKeyPressObserver(const Hotkey& hotkey,
                           base::RepeatingClosure on_pressed);
  ModifierKeyPressObserver(const ModifierKeyPressObserver&) = delete;
  ModifierKeyPressObserver& operator=(const ModifierKeyPressObserver&) = delete;
  ~ModifierKeyPressObserver() override;

  const Hotkey& hotkey() const { return hotkey_; }

  // ui::EventObserver:
  void OnEvent(const ui::Event& event) override;

 private:
  const Hotkey hotkey_;
  const base::RepeatingClosure on_pressed_;
  std::unique_ptr<views::EventMonitor> event_monitor_;
};

}  // namespace voice

#endif  // CHROME_BROWSER_VOICE_HOTKEYS_MODIFIER_KEY_PRESS_OBSERVER_H_
