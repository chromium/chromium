// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PROFILE_METRICS_COUNTS_H_
#define COMPONENTS_PROFILE_METRICS_COUNTS_H_

#include <string_view>

#include "base/metrics/histogram_base.h"

namespace base {
class TimeDelta;
}  // namespace base

namespace profile_metrics {

struct Counts {
  base::HistogramBase::Sample32 total = 0;
  base::HistogramBase::Sample32 signedin = 0;
  base::HistogramBase::Sample32 supervised = 0;
  base::HistogramBase::Sample32 active = 0;
  base::HistogramBase::Sample32 unused = 0;
};

enum class ProfileActivityThreshold {
  kDuration1Day,
  kDuration7Days,
  kDuration28Days,  // Used as the default threshold check.
};

// Returns the histogram name suffix corresponding to `activity_threshold`
// (`".1Day"`, `".7Days"`, or `""` for 28 days).
std::string_view GetProfileActivityThresholdSuffix(
    ProfileActivityThreshold activity_threshold);

// Returns the duration of `activity_threshold`. A profile is counted as active
// if it was last active less than this duration ago.
base::TimeDelta GetProfileActivityThresholdDuration(
    ProfileActivityThreshold activity_threshold);

void LogTotalNumberOfProfiles(base::HistogramBase::Sample32 number_of_profiles);
// Logs metrics related to `counts`. If `counts.total` is 0, nothing is
// recorded.
void LogProfileMetricsCounts(const Counts& counts,
                             ProfileActivityThreshold activity_threshold);

}  // namespace profile_metrics

#endif  // COMPONENTS_PROFILE_METRICS_COUNTS_H_
