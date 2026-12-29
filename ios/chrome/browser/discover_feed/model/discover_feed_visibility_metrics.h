// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_DISCOVER_FEED_MODEL_DISCOVER_FEED_VISIBILITY_METRICS_H_
#define IOS_CHROME_BROWSER_DISCOVER_FEED_MODEL_DISCOVER_FEED_VISIBILITY_METRICS_H_

enum class DiscoverFeedEligibility;

// Histogram name for the Discover feed visibility state when a non-incognito
// New Tab Page or Start surface is opened.
inline constexpr char kDiscoverVisibilityOnNTPOpenHistogram[] =
    "IOS.Discover.VisibilityOnNTPOpen";

// Histogram name for the Discover feed toggle action across user-facing entry
// points.
inline constexpr char kDiscoverToggleActionHistogram[] =
    "IOS.Discover.ToggleAction";

// Values for the UMA `IOS.Discover.VisibilityOnNTPOpen` histogram, representing
// the Discover feed visibility state when a non-incognito New Tab Page or Start
// surface is opened.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(IOSDiscoverVisibilityOnNTPOpen)
enum class IOSDiscoverVisibilityOnNTPOpen {
  kOtherIneligible = 0,
  kEligibleAndEnabled = 1,
  kEligibleAndDisabledByUser = 2,
  kDisabledByEnterprisePolicy = 3,
  kMaxValue = kDisabledByEnterprisePolicy,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/ios/enums.xml:IOSDiscoverVisibilityOnNTPOpen)

// Values for the UMA `IOS.Discover.ToggleAction` histogram, representing the
// entry point and resulting state when the user toggles the Discover feed on or
// off.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(IOSDiscoverToggleAction)
enum class IOSDiscoverToggleAction {
  kSettingsEnabled = 0,
  kSettingsDisabled = 1,
  kHomeCustomizationEnabled = 2,
  kHomeCustomizationDisabled = 3,
  kMaxValue = kHomeCustomizationDisabled,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/ios/enums.xml:IOSDiscoverToggleAction)

// Records the Discover feed visibility state on New Tab Page open. Checks
// `eligibility` before `is_enabled` so ineligible states are not classified as
// user opt-outs.
void RecordDiscoverVisibilityOnNTPOpen(DiscoverFeedEligibility eligibility,
                                       bool is_enabled);

// Records a user toggling the Discover feed on or off from `action`.
void RecordDiscoverToggleAction(IOSDiscoverToggleAction action);

#endif  // IOS_CHROME_BROWSER_DISCOVER_FEED_MODEL_DISCOVER_FEED_VISIBILITY_METRICS_H_
