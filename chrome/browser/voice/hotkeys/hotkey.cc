// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/voice/hotkeys/hotkey.h"

#include "base/check.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/keyboard_code_conversion.h"
#include "ui/events/keycodes/keyboard_codes.h"

namespace voice {

namespace {

bool IsModifierCode(ui::DomCode code) {
  switch (code) {
    case ui::DomCode::CONTROL_LEFT:
    case ui::DomCode::CONTROL_RIGHT:
    case ui::DomCode::SHIFT_LEFT:
    case ui::DomCode::SHIFT_RIGHT:
    case ui::DomCode::ALT_LEFT:
    case ui::DomCode::ALT_RIGHT:
    case ui::DomCode::META_LEFT:
    case ui::DomCode::META_RIGHT:
      return true;
    default:
      return false;
  }
}

// Returns whether `key_code` is the main key or one of the modifier keys of
// the chord `accelerator`.
bool IsChordKey(const ui::Accelerator& accelerator, ui::KeyboardCode key_code) {
  if (key_code == accelerator.key_code()) {
    return true;
  }
  const int modifiers = accelerator.modifiers();
  if ((modifiers & ui::EF_SHIFT_DOWN) &&
      (key_code == ui::VKEY_SHIFT || key_code == ui::VKEY_LSHIFT ||
       key_code == ui::VKEY_RSHIFT)) {
    return true;
  }
  if ((modifiers & ui::EF_CONTROL_DOWN) &&
      (key_code == ui::VKEY_CONTROL || key_code == ui::VKEY_LCONTROL ||
       key_code == ui::VKEY_RCONTROL)) {
    return true;
  }
  if ((modifiers & ui::EF_ALT_DOWN) &&
      (key_code == ui::VKEY_MENU || key_code == ui::VKEY_LMENU ||
       key_code == ui::VKEY_RMENU)) {
    return true;
  }
  if ((modifiers & ui::EF_COMMAND_DOWN) &&
      (key_code == ui::VKEY_COMMAND || key_code == ui::VKEY_LWIN ||
       key_code == ui::VKEY_RWIN || key_code == ui::VKEY_APPS)) {
    return true;
  }
  return false;
}

}  // namespace

Hotkey::Hotkey() = default;

Hotkey::Hotkey(const ui::Accelerator& accelerator, ui::DomCode code)
    : accelerator_(accelerator), code_(code) {}

Hotkey::Hotkey(const Hotkey&) = default;

Hotkey& Hotkey::operator=(const Hotkey&) = default;

Hotkey::~Hotkey() = default;

// static
Hotkey Hotkey::FromAccelerator(const ui::Accelerator& accelerator) {
  if (accelerator.IsEmpty()) {
    return Hotkey();
  }
  return Hotkey(accelerator, ui::DomCode::NONE);
}

// static
Hotkey Hotkey::FromSingleKey(ui::DomCode code) {
  CHECK(code != ui::DomCode::NONE);
  if (IsModifierCode(code)) {
    return Hotkey(ui::Accelerator(), code);
  }
  return Hotkey(
      ui::Accelerator(ui::DomCodeToUsLayoutKeyboardCode(code), ui::EF_NONE),
      code);
}

bool Hotkey::IsEmpty() const {
  return accelerator_.IsEmpty() && code_ == ui::DomCode::NONE;
}

bool Hotkey::IsModifierOnly() const {
  return IsModifierCode(code_);
}

bool Hotkey::IsHotkeyKey(const ui::KeyEvent& event) const {
  if (IsEmpty()) {
    return false;
  }
  if (IsModifierOnly()) {
    // The generic key code (e.g. VKEY_CONTROL) doesn't tell left from right.
    return event.code() == code_;
  }
  if (is_single_key()) {
    // Some key events have no physical key, e.g. ones synthesized by
    // accessibility tools or from IME, so a non-modifier key, which has no
    // left/right variant, also matches on its key code, if it has one.
    return event.code() == code_ ||
           (accelerator_.key_code() != ui::VKEY_UNKNOWN &&
            event.key_code() == accelerator_.key_code());
  }
  return IsChordKey(accelerator_, event.key_code());
}

}  // namespace voice
