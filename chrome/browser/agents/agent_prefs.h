// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AGENTS_AGENT_PREFS_H_
#define CHROME_BROWSER_AGENTS_AGENT_PREFS_H_

#include "base/time/time.h"

class PrefService;

namespace user_prefs {
class PrefRegistrySyncable;
}  // namespace user_prefs

namespace agents::prefs {

// Persisted as an integer in `kAgentsEntryPointPosition`. Do not renumber.
enum class EntryPointPosition {
  kLeftOfOmnibox = 0,
  kRightOfOmnibox = 1,
  kTabStrip = 2,
  kMaxValue = kTabStrip,
};

// Persisted as an integer in `kAgentsLeftClickAction`. Do not renumber.
enum class LeftClickAction {
  kOpenFlyout = 0,
  kNewFullScreenChat = 1,
  kChatAboutCurrentTab = 2,
  kMaxValue = kChatAboutCurrentTab,
};

// Persisted as an integer in `kAgentsHoverBehavior`. Do not renumber.
enum class HoverBehavior {
  kOff = 0,
  kOpenFlyoutNotPersistent = 1,
  kOpenFlyoutPermanent = 2,
  kMaxValue = kOpenFlyoutPermanent,
};

// Persisted as an integer in `kAgentsTabIndicatorStyle`. Do not renumber.
enum class TabIndicatorStyle {
  kRightOfTab = 0,
  kLeftOfFavicon = 1,
  kAroundFavicon = 2,
  kAroundTab = 3,
  kMaxValue = kAroundTab,
};

// Persisted as an integer in `kAgentsFlyoutContent`. Do not renumber.
enum class FlyoutContent {
  // The Chrome-provided agents flyout.
  kChrome = 0,
  // The agent extension's action popup.
  kAgent = 1,
  kMaxValue = kAgent,
};

// Boolean preference controlling whether agent permission requests are
// auto-approved without prompting the user.
inline constexpr char kAgentsAutoApprovePermissions[] =
    "agents.auto_approve_permissions";

// Integer preference storing `EntryPointPosition`.
inline constexpr char kAgentsEntryPointPosition[] =
    "agents.entry_point_position";

// Integer preference storing `LeftClickAction`.
inline constexpr char kAgentsLeftClickAction[] = "agents.left_click_action";

// Integer preference storing `HoverBehavior`.
inline constexpr char kAgentsHoverBehavior[] = "agents.hover_behavior";

// Integer preference storing hover delay in milliseconds, in
// [0, kMaxHoverDelayMs].
inline constexpr char kAgentsHoverDelayMs[] = "agents.hover_delay_ms";

// Integer preference storing `FlyoutContent`.
inline constexpr char kAgentsFlyoutContent[] = "agents.flyout_content";

// Boolean preference controlling whether agent extension side panels align to
// the physical right edge (true) or physical left edge (false). When unset,
// defaults to the leading edge (left in LTR, right in RTL).
inline constexpr char kAgentsSidePanelRightAligned[] =
    "agents.side_panel_right_aligned";

// Integer preference storing `TabIndicatorStyle`.
inline constexpr char kAgentsTabIndicatorStyle[] = "agents.tab_indicator_style";

inline constexpr EntryPointPosition kDefaultEntryPointPosition =
    EntryPointPosition::kRightOfOmnibox;
inline constexpr LeftClickAction kDefaultLeftClickAction =
    LeftClickAction::kOpenFlyout;
inline constexpr HoverBehavior kDefaultHoverBehavior = HoverBehavior::kOff;
inline constexpr int kDefaultHoverDelayMs = 300;
inline constexpr int kMaxHoverDelayMs = 1000;
inline constexpr TabIndicatorStyle kDefaultTabIndicatorStyle =
    TabIndicatorStyle::kRightOfTab;
inline constexpr FlyoutContent kDefaultFlyoutContent = FlyoutContent::kChrome;

// Registers profile preferences for agents.
void RegisterProfilePrefs(user_prefs::PrefRegistrySyncable* registry);

// Validating enum getters that fall back to defaults when `prefs` is null or
// holds an out-of-range persisted value.
EntryPointPosition GetEntryPointPosition(const PrefService* prefs);
LeftClickAction GetLeftClickAction(const PrefService* prefs);
HoverBehavior GetHoverBehavior(const PrefService* prefs);
TabIndicatorStyle GetTabIndicatorStyle(const PrefService* prefs);
FlyoutContent GetFlyoutContent(const PrefService* prefs);

// Returns the default right-alignment for agent extension side panels (leading
// edge: false in LTR, true in RTL).
bool GetDefaultSidePanelRightAligned();

// Returns whether agent extension side panels should align to the physical
// right edge, falling back to `GetDefaultSidePanelRightAligned()` when `prefs`
// is null or the preference is unset.
bool IsSidePanelRightAligned(const PrefService* prefs);

// Returns the configured hover delay clamped to [0, kMaxHoverDelayMs], or
// `kDefaultHoverDelayMs` when `prefs` is null.
base::TimeDelta GetHoverDelay(const PrefService* prefs);

}  // namespace agents::prefs

#endif  // CHROME_BROWSER_AGENTS_AGENT_PREFS_H_
