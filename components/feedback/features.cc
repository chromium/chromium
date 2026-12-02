// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/feedback/features.h"

namespace feedback::features {

// Alphabetical:

// Kill switch. When enabled, feedback reports identify open tabs by domain
// (e.g. "google.com") instead of page title. chrome://system and the Support
// Tool are not affected.
// TODO(b/577286674): Remove once the change has been on Stable for a while.
BASE_FEATURE(kFeedbackTabDomainsOnly, base::FEATURE_ENABLED_BY_DEFAULT);

bool IsFeedbackTabDomainsOnlyEnabled() {
  return base::FeatureList::IsEnabled(kFeedbackTabDomainsOnly);
}

// Enables feedback tool to save feedback report to local disk.
// This flag is only for e2e tast test purpose.
BASE_FEATURE(kOsFeedbackSaveReportToLocalForE2ETesting,
             base::FEATURE_DISABLED_BY_DEFAULT);

bool IsOsFeedbackSaveReportToLocalForE2ETestingEnabled() {
  return base::FeatureList::IsEnabled(
      kOsFeedbackSaveReportToLocalForE2ETesting);
}

// Disables dispatching reports in Tast tests.
BASE_FEATURE(kSkipSendingFeedbackReportInTastTests,
             base::FEATURE_DISABLED_BY_DEFAULT);

bool IsSkipSendingFeedbackReportInTastTestsEnabled() {
  return base::FeatureList::IsEnabled(kSkipSendingFeedbackReportInTastTests);
}

}  // namespace feedback::features
