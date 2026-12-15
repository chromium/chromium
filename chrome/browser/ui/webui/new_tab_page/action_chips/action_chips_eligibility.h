// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_NEW_TAB_PAGE_ACTION_CHIPS_ACTION_CHIPS_ELIGIBILITY_H_
#define CHROME_BROWSER_UI_WEBUI_NEW_TAB_PAGE_ACTION_CHIPS_ACTION_CHIPS_ELIGIBILITY_H_

class Profile;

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

}  // namespace action_chips

#endif  // CHROME_BROWSER_UI_WEBUI_NEW_TAB_PAGE_ACTION_CHIPS_ACTION_CHIPS_ELIGIBILITY_H_
