// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_METRICS_INTERNALS_METRICS_INTERNALS_ACCESS_H_
#define CHROME_BROWSER_UI_WEBUI_METRICS_INTERNALS_METRICS_INTERNALS_ACCESS_H_

class Profile;

// LINT.IfChange(metrics_internals_access)

// Returns whether `profile` is allowed to modify browser- or device-wide state
// from chrome://metrics-internals (e.g. persisting field trial overrides to
// Local State, restarting the browser, pausing seed fetches, or uploading a
// variations seed).
bool CanModifyMetricsInternals(Profile& profile);

// Returns whether `profile` is allowed to view unhashed study and group names
// in chrome://metrics-internals.
bool ShouldShowMetricsInternalsTrialNames(Profile& profile);

// LINT.ThenChange(//ios/chrome/browser/webui/ui_bundled/metrics_internals/metrics_internals_access.h)

#endif  // CHROME_BROWSER_UI_WEBUI_METRICS_INTERNALS_METRICS_INTERNALS_ACCESS_H_
