// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_TABS_TAB_UTILS_H_
#define CHROME_BROWSER_UI_TABS_TAB_UTILS_H_

#include <vector>

#include "components/tabs/public/tab_interface.h"

// Returns true if the site for `tab` is muted at the site level (via the sound
// content setting, or `TabMutedReason::kContentSettingChrome` for chrome://
// URLs). Does not consider per-tab mute overrides.
bool IsSiteMuted(tabs::TabHandle tab);

// Returns true if `tab` has an explicit per-tab mute state set (for example,
// via an extension's `chrome.tabs` API, AppleScript, or the tab-strip audio
// indicator) rather than following site-level rules.
bool HasTabMuteOverride(tabs::TabHandle tab);

// Returns the effective mute state of `tab` for tab-strip UI controls such as
// the tab context menu and split-tab mute submenu. If `tab` has a per-tab mute
// override (see `HasTabMuteOverride`), returns the tab's own audio mute state;
// otherwise falls back to `IsSiteMuted(tab)`.
bool IsTabEffectivelyMuted(tabs::TabHandle tab);

// Returns true if every tab in `tabs` is effectively muted (see
// `IsTabEffectivelyMuted`).
bool AreAllTabsEffectivelyMuted(const std::vector<tabs::TabHandle>& tabs);

#endif  // CHROME_BROWSER_UI_TABS_TAB_UTILS_H_
