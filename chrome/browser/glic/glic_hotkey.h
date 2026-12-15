// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_GLIC_HOTKEY_H_
#define CHROME_BROWSER_GLIC_GLIC_HOTKEY_H_

#include <string>

#include "build/build_config.h"

namespace ui {
class Accelerator;
}  // namespace ui

namespace glic {

// Util function shared by both the FRE and the Host for communicating the OS
// Hotkey to the web implementations.
std::string GetHotkeyString();

#if BUILDFLAG(IS_MAC)
// Used for the glic FRE on Mac, where the long form spelling of modifiers is
// used instead of the Mac-localized symbols.
std::string GetLongFormMacHotkeyString();
#endif

// Returns `accelerator` as user-visible text with localized modifier names
// joined by '+' (e.g. "Ctrl+G"). Unlike `ui::Accelerator::GetShortcutText()`,
// this spells out modifiers on Mac instead of using symbols (e.g. "⌃G").
std::u16string GetLongFormShortcutText(const ui::Accelerator& accelerator);

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_GLIC_HOTKEY_H_
