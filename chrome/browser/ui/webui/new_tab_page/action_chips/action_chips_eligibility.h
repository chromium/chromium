// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Helpers for New Tab Page action chips eligibility, NTP zero-prefix suggest
// prefetch opt-in checks, and shared request-parameter / recent-tab lookup used
// by both the direct action chips request and the combined ZPS prefetch.

#ifndef CHROME_BROWSER_UI_WEBUI_NEW_TAB_PAGE_ACTION_CHIPS_ACTION_CHIPS_ELIGIBILITY_H_
#define CHROME_BROWSER_UI_WEBUI_NEW_TAB_PAGE_ACTION_CHIPS_ACTION_CHIPS_ELIGIBILITY_H_

#include <optional>
#include <vector>

#include "components/omnibox/browser/autocomplete_provider_client.h"
#include "third_party/omnibox_proto/input_type.pb.h"
#include "third_party/omnibox_proto/tool_mode.pb.h"

class AimEligibilityService;
class Profile;

namespace content {
class WebContents;
}

namespace tabs {
class TabInterface;
}

namespace action_chips {

// Returns whether `ntp_features::kNtpScaledActionChips` is enabled. Explicit
// overrides (e.g., Finch, command-line, chrome://flags) take precedence;
// otherwise, the default state is gated to `en-US` and `en-GB` locales.
bool IsScaledActionChipsEnabled();

// Returns whether `ntp_features::kNtpScaledActionChipsSmall` is enabled.
// Explicit overrides (e.g., Finch, command-line, chrome://flags) take
// precedence; otherwise, the default state is gated to `en-US` and `en-GB`
// locales.
bool IsScaledActionChipsSmallEnabled();

// Returns whether `profile` and active feature flags are eligible to show
// action chips on the New Tab Page.
bool AreActionChipsEligible(Profile* profile);

// Returns whether the NTP zero-prefix suggest prefetch can carry action chips
// for `profile` and `client`. Both the prefetch trigger and the action chips
// handler use this to determine whether chips will arrive via the combined
// prefetch or must fall back to the direct chips request.
bool CanZeroSuggestPrefetchCarryActionChips(
    Profile* profile,
    const AutocompleteProviderClient* client);

// Returns the allowed AI Mode tools and input types from
// `aim_eligibility_service` for action chips requests. Returns an empty vector
// if `aim_eligibility_service` is nullptr.
std::vector<omnibox::ToolMode> GetAllowedTools(
    const AimEligibilityService* aim_eligibility_service);
std::vector<omnibox::InputType> GetAllowedInputs(
    const AimEligibilityService* aim_eligibility_service);

// Returns the most recently active valid tab in the browser window hosting
// `web_contents`, or nullptr if `web_contents` is nullptr, on Android, or if no
// tab is eligible for the recent-tab chip.
tabs::TabInterface* FindMostRecentTab(content::WebContents* web_contents);

// Returns the most recently active valid tab in the browser window hosting
// `web_contents` when both context sharing and personalized URL data collection
// are enabled for `profile` and `client`. Returns nullptr if any argument is
// nullptr, either consent gate is disabled, on Android, or no tab is eligible.
tabs::TabInterface* GetConsentedRecentTab(
    Profile* profile,
    const AutocompleteProviderClient* client,
    content::WebContents* web_contents);

// Returns the action chips query parameters (`ats`, `aits`, and consent-gated
// recent-tab `pageTitle` and URL) to attach to an NTP zero-prefix suggest
// prefetch, or std::nullopt if the prefetch cannot carry action chips (or if
// `profile` or `client` is nullptr). `web_contents` may be nullptr, in which
// case recent-tab parameters are omitted.
std::optional<AutocompleteProviderClient::ActionChipsPrefetchParams>
GetActionChipsPrefetchParams(Profile* profile,
                             const AutocompleteProviderClient* client,
                             content::WebContents* web_contents);

}  // namespace action_chips

#endif  // CHROME_BROWSER_UI_WEBUI_NEW_TAB_PAGE_ACTION_CHIPS_ACTION_CHIPS_ELIGIBILITY_H_
