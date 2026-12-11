// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_WEBUI_UI_BUNDLED_METRICS_INTERNALS_METRICS_INTERNALS_ACCESS_H_
#define IOS_CHROME_BROWSER_WEBUI_UI_BUNDLED_METRICS_INTERNALS_METRICS_INTERNALS_ACCESS_H_

class ProfileIOS;

// LINT.IfChange(metrics_internals_access)

// Returns whether `profile` is allowed to modify app-wide state from
// chrome://metrics-internals (e.g. persisting field trial overrides to Local
// State, pausing seed fetches, or uploading a variations seed).
bool CanModifyMetricsInternals(const ProfileIOS& profile);

// Returns whether `profile` is allowed to view unhashed study and group names
// in chrome://metrics-internals.
bool ShouldShowMetricsInternalsTrialNames(ProfileIOS& profile);

// LINT.ThenChange(//chrome/browser/ui/webui/metrics_internals/metrics_internals_access.h)

#endif  // IOS_CHROME_BROWSER_WEBUI_UI_BUNDLED_METRICS_INTERNALS_METRICS_INTERNALS_ACCESS_H_
