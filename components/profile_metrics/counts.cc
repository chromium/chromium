// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/profile_metrics/counts.h"

#include <string_view>

#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/time/time.h"

namespace profile_metrics {

std::string_view GetProfileActivityThresholdSuffix(
    ProfileActivityThreshold activity_threshold) {
  switch (activity_threshold) {
      // LINT.IfChange(ProfileActivityThreshold)
    case ProfileActivityThreshold::kDuration1Day:
      return ".1Day";
    case ProfileActivityThreshold::kDuration7Days:
      return ".7Days";
    case ProfileActivityThreshold::kDuration28Days:
      return "";
      // LINT.ThenChange(//tools/metrics/histograms/metadata/profile/histograms.xml:ProfileActivityThreshold)
  }
}

base::TimeDelta GetProfileActivityThresholdDuration(
    ProfileActivityThreshold activity_threshold) {
  switch (activity_threshold) {
    case ProfileActivityThreshold::kDuration1Day:
      return base::Days(1);
    case ProfileActivityThreshold::kDuration7Days:
      return base::Days(7);
    case ProfileActivityThreshold::kDuration28Days:
      return base::Days(28);
  }
  NOTREACHED();
}

void LogTotalNumberOfProfiles(
    base::HistogramBase::Sample32 number_of_profiles) {
  base::UmaHistogramCounts100("Profile.NumberOfProfiles", number_of_profiles);
}

void LogProfileMetricsCounts(const Counts& counts,
                             ProfileActivityThreshold activity_threshold) {
  // Do not record specific metrics if we have no profiles.
  if (counts.total <= 0) {
    return;
  }

  std::string_view histogram_suffix =
      GetProfileActivityThresholdSuffix(activity_threshold);
  base::UmaHistogramCounts100(
      base::StrCat({"Profile.NumberOfManagedProfiles", histogram_suffix}),
      counts.supervised);
  base::UmaHistogramCounts100(
      base::StrCat({"Profile.PercentageOfManagedProfiles", histogram_suffix}),
      100 * counts.supervised / counts.total);
  base::UmaHistogramCounts100(
      base::StrCat({"Profile.NumberOfSignedInProfiles2", histogram_suffix}),
      counts.signedin);
  base::UmaHistogramCounts100(
      base::StrCat({"Profile.NumberOfActiveProfiles", histogram_suffix}),
      counts.active);
  base::UmaHistogramCounts100(
      base::StrCat({"Profile.NumberOfUnusedProfiles", histogram_suffix}),
      counts.unused);
}

}  // namespace profile_metrics
