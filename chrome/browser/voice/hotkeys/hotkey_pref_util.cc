// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/voice/hotkeys/hotkey_pref_util.h"

#include <string>
#include <string_view>

#include "base/feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/ui/accelerator_utils.h"
#include "chrome/browser/voice/features.h"
#include "chrome/browser/voice/hotkeys/hotkey.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/accelerators/command.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/dom/keycode_converter.h"
#include "ui/events/keycodes/keyboard_code_conversion.h"

namespace voice {

ui::Accelerator ParseAcceleratorHotkey(std::string_view pref_value) {
  if (pref_value.empty()) {
    return ui::Accelerator();
  }

  const ui::Accelerator accelerator =
      ui::Command::StringToAccelerator(pref_value);

  // StringToAccelerator() returns an empty accelerator when the pref can't be
  // parsed, and it already requires parsed hotkeys to have a modifier. This is
  // defense in depth: never register a modifier-less hotkey, which would
  // swallow ordinary keystrokes.
  if (ui::Accelerator::MaskOutKeyEventFlags(accelerator.modifiers()) == 0) {
    return ui::Accelerator();
  }

  return accelerator;
}

Hotkey ParseHotkey(std::string_view pref_value) {
  if (pref_value.empty()) {
    return Hotkey();
  }

  // Chords always contain a '+'; KeyboardEvent.code values never do.
  if (pref_value.find('+') == std::string_view::npos) {
    const ui::DomCode code =
        ui::KeycodeConverter::CodeStringToDomCode(pref_value);
    if (code != ui::DomCode::NONE) {
      // If the feature is turned off later, the user gets no hotkey (not the
      // default), and the saved pref works again once it's turned back on.
      if (!base::FeatureList::IsEnabled(kVoiceSingleKeyHotkeys) ||
          !IsAllowedSingleKey(code)) {
        return Hotkey();
      }
      return Hotkey::FromSingleKey(code);
    }
  }

  return Hotkey::FromAccelerator(ParseAcceleratorHotkey(pref_value));
}

std::string HotkeyToPrefString(const Hotkey& hotkey) {
  if (hotkey.IsEmpty()) {
    return std::string();
  }
  if (hotkey.is_single_key()) {
    return ui::KeycodeConverter::DomCodeToCodeString(hotkey.code());
  }
  return ui::Command::AcceleratorToString(hotkey.accelerator());
}

bool IsAllowedSingleKey(ui::DomCode code) {
  switch (code) {
    // Ctrl does nothing on its own. Shortcuts like Ctrl+C cancel the hold.
    case ui::DomCode::CONTROL_LEFT:
    case ui::DomCode::CONTROL_RIGHT:
      return true;
#if BUILDFLAG(IS_MAC)
    // Command and Option do nothing on their own on Mac.
    case ui::DomCode::META_LEFT:
    case ui::DomCode::META_RIGHT:
    case ui::DomCode::ALT_LEFT:
    case ui::DomCode::ALT_RIGHT:
      return true;
#endif  // BUILDFLAG(IS_MAC)
    // Nothing uses F13-F24.
    case ui::DomCode::F13:
    case ui::DomCode::F14:
    case ui::DomCode::F15:
    case ui::DomCode::F16:
    case ui::DomCode::F17:
    case ui::DomCode::F18:
    case ui::DomCode::F19:
    case ui::DomCode::F20:
    case ui::DomCode::F21:
    case ui::DomCode::F22:
    case ui::DomCode::F23:
    case ui::DomCode::F24:
      return true;
    // Only if Chrome doesn't use the key on its own (e.g. F5 reloads). Checked
    // on every parse, so this follows the platform's accelerators.
    case ui::DomCode::F1:
    case ui::DomCode::F2:
    case ui::DomCode::F3:
    case ui::DomCode::F4:
    case ui::DomCode::F5:
    case ui::DomCode::F6:
    case ui::DomCode::F7:
    case ui::DomCode::F8:
    case ui::DomCode::F9:
    case ui::DomCode::F10:
    case ui::DomCode::F11:
    case ui::DomCode::F12:
      return !IsChromeAccelerator(ui::Accelerator(
          ui::DomCodeToUsLayoutKeyboardCode(code), ui::EF_NONE));
    // Typing and navigation keys, AltGr, the Windows key, and Alt (which
    // focuses the menu bar outside of Mac).
    default:
      return false;
  }
}

}  // namespace voice
