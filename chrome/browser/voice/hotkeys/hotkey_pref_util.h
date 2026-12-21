// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_VOICE_HOTKEYS_HOTKEY_PREF_UTIL_H_
#define CHROME_BROWSER_VOICE_HOTKEYS_HOTKEY_PREF_UTIL_H_

#include <string>
#include <string_view>

#include "ui/base/accelerators/accelerator.h"
#include "ui/events/keycodes/dom/dom_code.h"

namespace voice {

// Stateless utilities for parsing and serializing voice hotkey pref strings
// and validating single-key eligibility (not registration or event handling).
class Hotkey;

// Parses a chord-only hotkey pref string, i.e. an accelerator string accepted
// by ui::Command::StringToAccelerator() (e.g. "Ctrl+Shift+D"). Returns an empty
// accelerator if `pref_value` is empty, can't be parsed, or has no modifier.
ui::Accelerator ParseAcceleratorHotkey(std::string_view pref_value);

// Parses a hotkey pref string into a Hotkey. Single-key hotkeys are saved in
// the same string pref as their KeyboardEvent.code (e.g. "ControlRight"), so
// `pref_value` may be either that or an accelerator string accepted by
// ui::Command::StringToAccelerator(). A single key is only returned if
// kVoiceSingleKeyHotkeys is enabled and IsAllowedSingleKey() is true.
Hotkey ParseHotkey(std::string_view pref_value);

// Returns the pref value for `hotkey`, the inverse of ParseHotkey().
std::string HotkeyToPrefString(const Hotkey& hotkey);

// Returns whether `code` may be a hotkey by itself on this platform, i.e. it
// isn't needed for typing, reserved by the OS, or used by Chrome on its own.
bool IsAllowedSingleKey(ui::DomCode code);

}  // namespace voice

#endif  // CHROME_BROWSER_VOICE_HOTKEYS_HOTKEY_PREF_UTIL_H_
