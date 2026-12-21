// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/voice/hotkeys/modifier_key_press_observer.h"

#include <utility>

#include "base/check.h"
#include "base/notreached.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/event_monitor.h"

namespace voice {

namespace {

constexpr int kModifierFlags = ui::EF_SHIFT_DOWN | ui::EF_CONTROL_DOWN |
                               ui::EF_ALT_DOWN | ui::EF_ALTGR_DOWN |
                               ui::EF_COMMAND_DOWN;

// Returns the event flag that the key at `code` sets while it's down.
int GetModifierFlag(ui::DomCode code) {
  switch (code) {
    case ui::DomCode::SHIFT_LEFT:
    case ui::DomCode::SHIFT_RIGHT:
      return ui::EF_SHIFT_DOWN;
    case ui::DomCode::CONTROL_LEFT:
    case ui::DomCode::CONTROL_RIGHT:
      return ui::EF_CONTROL_DOWN;
    case ui::DomCode::ALT_LEFT:
    case ui::DomCode::ALT_RIGHT:
      return ui::EF_ALT_DOWN;
    case ui::DomCode::META_LEFT:
    case ui::DomCode::META_RIGHT:
      return ui::EF_COMMAND_DOWN;
    default:
      NOTREACHED();
  }
}

}  // namespace

ModifierKeyPressObserver::ModifierKeyPressObserver(
    const Hotkey& hotkey,
    base::RepeatingClosure on_pressed)
    : hotkey_(hotkey), on_pressed_(std::move(on_pressed)) {
  CHECK(hotkey_.IsModifierOnly());
  CHECK(on_pressed_);
  // The context window is unused by application monitors.
  event_monitor_ = views::EventMonitor::CreateApplicationMonitor(
      this, gfx::NativeWindow(), {ui::EventType::kKeyPressed});
}

ModifierKeyPressObserver::~ModifierKeyPressObserver() = default;

void ModifierKeyPressObserver::OnEvent(const ui::Event& event) {
  if (!event.IsKeyEvent()) {
    return;
  }
  const ui::KeyEvent& key_event = *event.AsKeyEvent();
  // Auto-repeats are ignored. No state is kept between events: the release
  // may never be seen, e.g. after switching to another app while holding the
  // key. Callers ignore presses while they're already watching a hold.
  if (key_event.type() != ui::EventType::kKeyPressed || key_event.is_repeat() ||
      !hotkey_.IsHotkeyKey(key_event)) {
    return;
  }

  // E.g. Right Ctrl pressed while Shift is held is the start of a chord, not
  // the hotkey. Whether the key's own flag is set on its press differs between
  // platforms, so it's ignored.
  const int other_modifiers =
      key_event.flags() & kModifierFlags & ~GetModifierFlag(hotkey_.code());
  if (other_modifiers) {
    return;
  }

  on_pressed_.Run();
  // WARNING: `this` may be deleted by `on_pressed_`, do not add code below
  // here.
}

}  // namespace voice
