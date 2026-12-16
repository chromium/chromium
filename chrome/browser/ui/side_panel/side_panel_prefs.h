// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_SIDE_PANEL_SIDE_PANEL_PREFS_H_
#define CHROME_BROWSER_UI_SIDE_PANEL_SIDE_PANEL_PREFS_H_

#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"

#if !BUILDFLAG(IS_ANDROID)
#include <optional>

#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#endif

class PrefService;
class Profile;

namespace user_prefs {
class PrefRegistrySyncable;
}

namespace side_panel_prefs {

void RegisterProfilePrefs(user_prefs::PrefRegistrySyncable* registry);

base::ListValue GetConfigurableSidePanelAlignments(Profile* profile);

#if !BUILDFLAG(IS_ANDROID)
// Returns whether the side panel for `entry_id` is aligned to the right edge of
// the browser window. This is the physical side in both LTR and RTL; RTL is
// already accounted for in the pref defaults. Uses the per-entry override in
// `prefs::kSidePanelAlignmentOverrides` if set, otherwise
// `prefs::kSidePanelHorizontalAlignment`.
bool IsSidePanelRightAligned(const PrefService& pref_service,
                             SidePanelEntryId entry_id);

// Returns whether the side panel for `entry_key` is aligned to the right edge
// of the browser window. This is the physical side in both LTR and RTL. For
// regular profiles when `features::kAgents` is enabled, extensions declaring
// the `"agent"` manifest key honor `agents::prefs::kAgentsLeftClickAction` when
// set to a side-panel option (`kChatAboutCurrentTabLeft` -> physical left,
// `kChatAboutCurrentTabRight` -> physical right), and otherwise default to the
// leading edge (left in LTR, right in RTL).
bool IsSidePanelRightAligned(Profile& profile,
                             const std::optional<SidePanelEntryKey>& entry_key);
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace side_panel_prefs

#endif  // CHROME_BROWSER_UI_SIDE_PANEL_SIDE_PANEL_PREFS_H_
