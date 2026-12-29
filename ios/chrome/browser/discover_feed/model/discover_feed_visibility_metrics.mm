// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/discover_feed/model/discover_feed_visibility_metrics.h"

#import "base/metrics/histogram_functions.h"
#import "base/notreached.h"
#import "ios/chrome/browser/discover_feed/model/feed_constants.h"

namespace {

// Maps Discover feed `eligibility` and `is_enabled` to the corresponding NTP
// open visibility bucket. Eligibility is checked first so ineligible states
// (such as policy blocks or ablation) are never reported as user opt-outs.
IOSDiscoverVisibilityOnNTPOpen VisibilityStateForEligibility(
    DiscoverFeedEligibility eligibility,
    bool is_enabled) {
  switch (eligibility) {
    case DiscoverFeedEligibility::kEligible:
      return is_enabled
                 ? IOSDiscoverVisibilityOnNTPOpen::kEligibleAndEnabled
                 : IOSDiscoverVisibilityOnNTPOpen::kEligibleAndDisabledByUser;
    case DiscoverFeedEligibility::kDisabledByEnterprisePolicy:
      return IOSDiscoverVisibilityOnNTPOpen::kDisabledByEnterprisePolicy;
    case DiscoverFeedEligibility::kIneligibleReasonUnknown:
      return IOSDiscoverVisibilityOnNTPOpen::kOtherIneligible;
  }
  NOTREACHED();
}

}  // namespace

void RecordDiscoverVisibilityOnNTPOpen(DiscoverFeedEligibility eligibility,
                                       bool is_enabled) {
  base::UmaHistogramEnumeration(
      kDiscoverVisibilityOnNTPOpenHistogram,
      VisibilityStateForEligibility(eligibility, is_enabled));
}

void RecordDiscoverToggleAction(IOSDiscoverToggleAction action) {
  base::UmaHistogramEnumeration(kDiscoverToggleActionHistogram, action);
}
