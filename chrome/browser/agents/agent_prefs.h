// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AGENTS_AGENT_PREFS_H_
#define CHROME_BROWSER_AGENTS_AGENT_PREFS_H_

#include <optional>
#include <string_view>
#include <vector>

#include "base/time/time.h"
#include "url/origin.h"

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
  kFollowGlic = 3,
  kMaxValue = kFollowGlic,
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

// Boolean preference controlling whether the agent notification center button
// is shown. When it is hidden, each agent button shows its own status
// indicator instead.
inline constexpr char kAgentsShowNotificationCenterButton[] =
    "agents.show_notification_center_button";

// Boolean preference controlling whether the content-area actuation overlay
// (scrim, pulsing border, input lock, and "Take over task" button) is shown on
// tabs an agent is actively working on.
inline constexpr char kAgentsShowActuationOverlay[] =
    "agents.show_actuation_overlay";

// List preference storing canonical serialized HTTP(S) origins configured by
// the user in chrome://settings/ai/agents that agents are always allowed to
// navigate to without prompting.
inline constexpr char kAgentsAlwaysAllowedOrigins[] =
    "agents.always_allowed_origins";

// List preference storing canonical serialized HTTP(S) origins configured by
// the user in chrome://settings/ai/agents that agents are disallowed from
// navigating to. Takes precedence over `kAgentsAlwaysAllowedOrigins`, though
// for now it is overridden by auto-approve (YOLO) mode
// (`kAgentsAutoApprovePermissions`).
inline constexpr char kAgentsAlwaysDisallowedOrigins[] =
    "agents.always_disallowed_origins";

// List preference storing extension IDs of 3P agents explicitly unpinned by the
// user. Agents not in this list are pinned by default.
inline constexpr char kAgentsUnpinnedExtensionIds[] =
    "agents.unpinned_extension_ids";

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
inline constexpr bool kDefaultShowNotificationCenterButton = false;
inline constexpr bool kDefaultShowActuationOverlay = true;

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

// Returns whether the agent notification center button is shown, or
// `kDefaultShowNotificationCenterButton` when `prefs` is null.
bool ShouldShowNotificationCenterButton(const PrefService* prefs);

// Returns whether the agent actuation overlay is shown on actively working
// tabs, or `kDefaultShowActuationOverlay` when `prefs` is null.
bool ShouldShowActuationOverlay(const PrefService* prefs);

// Returns the configured hover delay clamped to [0, kMaxHoverDelayMs], or
// `kDefaultHoverDelayMs` when `prefs` is null.
base::TimeDelta GetHoverDelay(const PrefService* prefs);

// Returns whether `origin` is a non-opaque HTTP(S) origin with a non-zero port.
bool IsValidHttpOrHttpsOrigin(const url::Origin& origin);

// Parses user-provided origin input (such as "https://example.com",
// "http://localhost:8080/path", or "example.com") into a canonical HTTP(S)
// `url::Origin`, intentionally stripping any path, query, or fragment so users
// can paste full URLs. Rejects non-HTTP(S) schemes, credentials, whitespace,
// port 0, non-DNS-compliant hostnames (such as wildcards like "*.example.com"),
// shorthand IPv4 literals (such as bare integers like "12345"), and opaque or
// malformed origins.
std::optional<url::Origin> ParseOriginSetting(std::string_view input);

// Returns the deduplicated list of always-allowed HTTP(S) origins from
// `prefs`, excluding any origin also present in
// `kAgentsAlwaysDisallowedOrigins` so disallow always wins. Returns empty when
// `prefs` is null.
std::vector<url::Origin> GetAlwaysAllowedOrigins(const PrefService* prefs);

// Returns the deduplicated list of always-disallowed HTTP(S) origins from
// `prefs`. Returns empty when `prefs` is null.
std::vector<url::Origin> GetAlwaysDisallowedOrigins(const PrefService* prefs);

// Returns whether `origin` is always allowed (and not always disallowed) in
// `prefs`.
bool IsOriginAlwaysAllowed(const PrefService* prefs, const url::Origin& origin);

// Returns whether `origin` is always disallowed in `prefs`.
bool IsOriginAlwaysDisallowed(const PrefService* prefs,
                              const url::Origin& origin);

// Adds `origin` to `kAgentsAlwaysAllowedOrigins` (removing it from
// `kAgentsAlwaysDisallowedOrigins` if present). Returns false without modifying
// prefs if `prefs` is null or `origin` is opaque or not HTTP(S).
bool AddAlwaysAllowedOrigin(PrefService* prefs, const url::Origin& origin);

// Removes `origin` from `kAgentsAlwaysAllowedOrigins` if present.
void RemoveAlwaysAllowedOrigin(PrefService* prefs, const url::Origin& origin);

// Adds `origin` to `kAgentsAlwaysDisallowedOrigins` (removing it from
// `kAgentsAlwaysAllowedOrigins` if present). Returns false without modifying
// prefs if `prefs` is null or `origin` is opaque or not HTTP(S).
bool AddAlwaysDisallowedOrigin(PrefService* prefs, const url::Origin& origin);

// Removes `origin` from `kAgentsAlwaysDisallowedOrigins` if present.
void RemoveAlwaysDisallowedOrigin(PrefService* prefs,
                                  const url::Origin& origin);

// Returns whether the agent identified by `extension_id` is pinned (true by
// default when `prefs` is null or `extension_id` is not unpinned).
bool IsAgentPinned(const PrefService* prefs, std::string_view extension_id);

// Updates the pinned state of `extension_id` in `kAgentsUnpinnedExtensionIds`.
// No-op when `prefs` is null or `extension_id` is empty.
void SetAgentPinned(PrefService* prefs,
                    std::string_view extension_id,
                    bool pinned);

// Toggles the pinned state of `extension_id`. No-op when `prefs` is null or
// `extension_id` is empty.
void ToggleAgentPinned(PrefService* prefs, std::string_view extension_id);

}  // namespace agents::prefs

#endif  // CHROME_BROWSER_AGENTS_AGENT_PREFS_H_
