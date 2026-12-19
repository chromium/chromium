// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/metrics/critical_user_journeys/critical_user_journey_registry.h"

#include "build/build_config.h"
#include "chrome/browser/metrics/critical_user_journeys/critical_user_journey.h"
#include "testing/gtest/include/gtest/gtest.h"

#if !BUILDFLAG(IS_ANDROID)
#include <string_view>

#include "base/time/time.h"
#include "chrome/browser/metrics/critical_user_journeys/critical_user_journey_step.h"
#include "chrome/browser/metrics/critical_user_journeys/features.h"
#endif  // !BUILDFLAG(IS_ANDROID)

namespace metrics {

#if !BUILDFLAG(IS_ANDROID)
namespace {

const CriticalUserJourney* FindJourneyByName(
    const CriticalUserJourneyRegistry& registry,
    std::string_view name) {
  for (const auto& journey : registry.journeys()) {
    if (std::string_view(journey->name()) == name) {
      return journey.get();
    }
  }
  return nullptr;
}

const CriticalUserJourneyStep* FindBranchByMetricId(
    const CriticalUserJourneyStep& step,
    int metric_id) {
  for (const auto& branch : step.branches) {
    if (!branch->steps().empty() &&
        branch->steps()[0]->metric_id == metric_id) {
      return branch->steps()[0].get();
    }
  }
  return nullptr;
}

void ExpectExitBranch(const CriticalUserJourneyStep& step,
                      int metric_id,
                      base::TimeDelta expected_min_dwell) {
  const CriticalUserJourneyStep* branch = FindBranchByMetricId(step, metric_id);
  ASSERT_NE(branch, nullptr);
  EXPECT_TRUE(branch->is_exit_branch);
  EXPECT_EQ(branch->min_dwell_duration, expected_min_dwell);
  EXPECT_TRUE(branch->max_dwell_duration.is_zero());
}

}  // namespace
#endif  // !BUILDFLAG(IS_ANDROID)

TEST(CriticalUserJourneyRegistryTest,
     MaxJourneyLengthDoesNotExceedHistogramMax) {
  // The maximum step duration histogram is defined up to step 5 in
  // tools/metrics/histograms/metadata/critical_user_journeys/histograms.xml
  // under the token "ToStep".
  constexpr size_t kMaxHistogramStep = 5;

  CriticalUserJourneyRegistry registry;
  RegisterPlatformCriticalUserJourneys(registry);

  for (const auto& journey : registry.journeys()) {
    EXPECT_LE(journey->steps().size(), kMaxHistogramStep)
        << "Journey " << journey->name()
        << " exceeds the maximum allowed length of " << kMaxHistogramStep;
  }
}

TEST(CriticalUserJourneyRegistryTest, RegisterPlatformJourneys) {
  CriticalUserJourneyRegistry registry;
  RegisterPlatformCriticalUserJourneys(registry);
  EXPECT_EQ(registry.journeys().empty(),
            static_cast<bool>(BUILDFLAG(IS_ANDROID)));
}

#if !BUILDFLAG(IS_ANDROID)
TEST(CriticalUserJourneyRegistryTest, TopChromeExitBranchesUseExpectedDwell) {
  CriticalUserJourneyRegistry registry;
  RegisterPlatformCriticalUserJourneys(registry);

  struct ExitBranchSpec {
    std::string_view journey_name;
    size_t expected_branch_count;
    int exit_metric_id;
    base::TimeDelta expected_min_dwell;
  };
  const ExitBranchSpec kSpecs[] = {
      {kViewDownloadedFileFromAppMenuJourney.name, 2u,
       static_cast<int>(ViewDownloadedFileFromAppMenuJourneySteps::
                            kCloseDownloadsPageWithoutOpen),
       base::Seconds(2)},
      {kPinExtensionJourney.name, 3u,
       static_cast<int>(PinExtensionJourneySteps::kDismissExtensionsMenu),
       base::Seconds(2)},
      {kTabSearchJourney.name, 2u,
       static_cast<int>(TabSearchJourneySteps::kDismissTabSearchNoAction),
       base::Seconds(2)},
  };
  for (const auto& spec : kSpecs) {
    SCOPED_TRACE(spec.journey_name);
    const CriticalUserJourney* journey =
        FindJourneyByName(registry, spec.journey_name);
    ASSERT_NE(journey, nullptr);
    ASSERT_EQ(journey->steps().size(), 2u);
    EXPECT_EQ(journey->steps()[1]->branches.size(), spec.expected_branch_count);
    ExpectExitBranch(*journey->steps()[1], spec.exit_metric_id,
                     spec.expected_min_dwell);
  }
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace metrics
