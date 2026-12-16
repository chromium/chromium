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
  kChatAboutCurrentTabLeft = 2,
  kChatAboutCurrentTabRight = 3,
  kMaxValue = kChatAboutCurrentTabRight,
};

// Persisted as an integer in `kAgentsHoverBehavior`. Do not renumber.
enum class HoverBehavior {
  kOff = 0,
  kOpenFlyoutNotPersistent = 1,
  kOpenFlyoutPermanent = 2,
  kMaxValue = kOpenFlyoutPermanent,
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

inline constexpr EntryPointPosition kDefaultEntryPointPosition =
    EntryPointPosition::kRightOfOmnibox;
inline constexpr LeftClickAction kDefaultLeftClickAction =
    LeftClickAction::kOpenFlyout;
inline constexpr HoverBehavior kDefaultHoverBehavior = HoverBehavior::kOff;
inline constexpr int kDefaultHoverDelayMs = 300;
inline constexpr int kMaxHoverDelayMs = 1000;

// Registers profile preferences for agents.
void RegisterProfilePrefs(user_prefs::PrefRegistrySyncable* registry);

// Validating enum getters that fall back to defaults when `prefs` is null or
// holds an out-of-range persisted value.
EntryPointPosition GetEntryPointPosition(const PrefService* prefs);
LeftClickAction GetLeftClickAction(const PrefService* prefs);
HoverBehavior GetHoverBehavior(const PrefService* prefs);

// Returns the configured hover delay clamped to [0, kMaxHoverDelayMs], or
// `kDefaultHoverDelayMs` when `prefs` is null.
base::TimeDelta GetHoverDelay(const PrefService* prefs);

}  // namespace agents::prefs

#endif  // CHROME_BROWSER_AGENTS_AGENT_PREFS_H_
