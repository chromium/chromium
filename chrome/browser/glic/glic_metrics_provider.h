// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_GLIC_METRICS_PROVIDER_H_
#define CHROME_BROWSER_GLIC_GLIC_METRICS_PROVIDER_H_

#include "components/metrics/metrics_provider.h"

namespace glic {

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(GlicProfilesAllSomeNone)
enum class GlicProfilesAllSomeNone {
  kAll = 0,
  kSome = 1,
  kNone = 2,

  kMaxValue = kNone,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/glic/enums.xml:GlicProfilesAllSomeNone)

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(EntryPointStatus2)
enum class EntryPointStatus2 {
  kBeforeFreNotEligible = 0,
  kIncompleteFreNotEligible = 1,
  kAfterFreNotEligible = 2,
  kAfterFreAnchoredButIneligible = 3,
  kBeforeFreAndEligible = 4,
  kIncompleteFreAndEligible = 5,
  // Desktop post-FRE states.
  kAfterFreBrowserOnly = 6,
  kAfterFreOsOnly = 7,
  kAfterFreBrowserAndOs = 8,
  // Android post-FRE states.
  kAfterFreAndroidBottomBar = 9,
  kAfterFreAndroidAdaptiveToolbar = 10,
  kAfterFreAndroidTabstrip = 11,
  // Shared post-FRE fallback.
  kAfterFreThreeDotOnly = 12,
  kMaxValue = kAfterFreThreeDotOnly,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/glic/enums.xml:GlicEntryPointStatus2)

class GlicMetricsProvider : public metrics::MetricsProvider {
 public:
  GlicMetricsProvider();
  ~GlicMetricsProvider() override;

  // metrics::MetricsProvider:
  void ProvideCurrentSessionData(
      metrics::ChromeUserMetricsExtension* uma_proto) override;
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_GLIC_METRICS_PROVIDER_H_
