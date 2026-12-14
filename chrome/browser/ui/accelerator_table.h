// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_ACCELERATOR_TABLE_H_
#define CHROME_BROWSER_UI_ACCELERATOR_TABLE_H_

#include <optional>
#include <vector>

#include "ui/actions/action_id.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/events/keycodes/keyboard_codes.h"

// This contains the list of accelerators for the Aura implementation.
//
// For guidelines on proposing, adding, retiring, or swapping keyboard
// shortcuts in Chrome, please see //docs/ui/learn/keyboard_shortcuts.md.
struct AcceleratorMapping {
  ui::KeyboardCode keycode;
  int modifiers;
  int command_id;
  // The declarative Action (see chrome/browser/ui/actions/chrome_action_id.h)
  // that `command_id` triggers, if any. Populated by GetAcceleratorList()
  // using the same IDC_* -> Action ID mapping as BrowserCommandController (see
  // chrome/browser/ui/actions/command_id_to_action_id.h).
  std::optional<actions::ActionId> action_id;
};

// Returns a list of accelerator mapping information for accelerators
// handled by Chrome but excluding accelerators handled by Ash.
//
// On macOS, most accelerators are present in the main menu. The mapping from
// vkey -> command is modifiable by the user at any point in time. As such, it
// doesn't make sense to have a static mapping. Furthermore, on macOS, all
// accelerators that use a modifier key are handled much earlier during event
// processing.
//
// On macOS (only), the result will only contain accelerators that do not use a
// modifier key (e.g. escape).
std::vector<AcceleratorMapping> GetAcceleratorList();

// Returns the complete consolidated list of desktop accelerator mappings for
// the current platform (including standard editing accelerators like
// Cut/Copy/Paste on Aura, and MainMenu / hidden / delayed shortcuts on macOS).
// Each entry has `action_id` populated when the command maps to a declarative
// Action.
//
// Unlike GetAcceleratorList() — which returns only the subset registered on
// Views FocusManager (modifier-free accelerators on macOS) — this function is
// the single source of truth for inspecting all active platform accelerators
// (for example, to hydrate ActionItems in BrowserActions or display in
// chrome://shortcuts-internals).
std::vector<AcceleratorMapping> GetAllAcceleratorsForCurrentPlatform();

// Returns all accelerators associated with `action_id` on the current platform
// in priority order (the first entry is the primary accelerator displayed in
// menus).
std::vector<ui::Accelerator> GetAcceleratorsForActionId(
    actions::ActionId action_id);

// This function should be used only for testing. Clears the accelerator list.
void ClearAcceleratorListForTesting();

// Returns true if the command id has an associated standard
// accelerator like cut, copy and paste. If the return is true the
// accelerator is returned via the second argument.
bool GetStandardAcceleratorForCommandId(int command_id,
                                        ui::Accelerator* accelerator);

// Returns true if the command id has an associated accelerator. If the return
// is true the accelerator is returned via the second argument.
bool GetAcceleratorForCommandId(int command_id, ui::Accelerator* accelerator);

// Returns true if the command identified by |command_id| should be executed
// repeatedly while its accelerator keys are held down.
bool IsCommandRepeatable(int command_id);

// Returns true if the command identified by `command_id` is reserved by the
// browser and should be handled before web content gets a chance to intercept
// it (outside of app/custom-tab mode and fullscreen).
bool IsReservedCommand(int command_id);

#endif  // CHROME_BROWSER_UI_ACCELERATOR_TABLE_H_
