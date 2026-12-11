// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_cueing/contextual_cueing_service.h"

#include <iterator>
#include <limits>
#include <memory>

#include "base/functional/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/contextual_cueing/cue_target.h"
#include "chrome/browser/contextual_cueing/features.h"
#include "chrome/browser/contextual_cueing/prefs.h"
#include "components/contextual_cueing/contextual_cueing_enums.h"
#include "components/contextual_cueing/ucb_scorer.h"
#include "components/prefs/testing_pref_service.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace contextual_cueing {
namespace {

class ContextualCueingServiceV2Test : public testing::Test {
 public:
  ContextualCueingServiceV2Test() {
    prefs::RegisterProfilePrefs(pref_service_.registry());
  }
  ~ContextualCueingServiceV2Test() override = default;

  void SetUp() override {
    service_ = std::make_unique<ContextualCueingService>(&pref_service_);
  }

  ContextualCueingService* service() { return service_.get(); }

  // Creates a fresh service backed by the same prefs, simulating a restart.
  std::unique_ptr<ContextualCueingService> CreateService() {
    return std::make_unique<ContextualCueingService>(&pref_service_);
  }

  void ExpectDismissBackoffDuration(ContextualCueingService* svc,
                                    const GURL& url,
                                    base::TimeDelta expected) {
    SCOPED_TRACE(expected);
    task_environment_.FastForwardBy(expected - base::Seconds(1));
    EXPECT_EQ(svc->CanShowCue(url),
              ContextualCueingDecision::kNotEnoughTimeSinceLastDismissal);
    task_environment_.FastForwardBy(base::Seconds(1));
    EXPECT_EQ(svc->CanShowCue(url), ContextualCueingDecision::kSuccess);
  }

  void SeedDismissals(UcbTargetKey key, int count) {
    const GURL url("https://example.com");
    for (int i = 0; i < count; ++i) {
      service_->OnCueShown(url, key, /*record_ucb_stats=*/true,
                           CueIntrusiveness::kQuiet);
      service_->OnCueDismissed(key, /*record_ucb_stats=*/true);
    }
  }

 protected:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  TestingPrefServiceSimple pref_service_;
  std::unique_ptr<ContextualCueingService> service_;
};

TEST_F(ContextualCueingServiceV2Test, CanShowCueSuccess) {
  GURL url("https://example.com");
  EXPECT_EQ(service()->CanShowCue(url), ContextualCueingDecision::kSuccess);
}

TEST_F(ContextualCueingServiceV2Test, NotEnoughTimeSinceLastCue) {
  GURL url("https://example.com");

  // Seeds state.
  service()->OnCueShown(url, UcbTargetKey::kGlicShopping,
                        /*record_ucb_stats=*/true);

  // Simulate enough page loads elapsing.
  for (int i = 0; i < kMinPageCountBetweenNudges.Get() + 1; ++i) {
    service()->ReportPageLoad();
  }

  // Enough page loads have been reported, but not enough time has passed since
  // the last cue on this specific origin.
  EXPECT_EQ(service()->CanShowCue(url),
            ContextualCueingDecision::kNotEnoughTimeSinceLastCue);
}

TEST_F(ContextualCueingServiceV2Test, TooManyCuesForOriginOverTime) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kContextualCueingV2, {{"ContextualCueingV2MinTimeBetweenNudges", "10m"}});

  GURL url("https://example.com");

  for (int i = 0; i < kCueCapCountPerOrigin.Get(); ++i) {
    EXPECT_EQ(service()->CanShowCue(url), ContextualCueingDecision::kSuccess);
    service()->OnCueShown(url, UcbTargetKey::kGlicShopping,
                          /*record_ucb_stats=*/true);
    for (int j = 0; j < kMinPageCountBetweenNudges.Get() + 1; ++j) {
      service()->ReportPageLoad();
    }
    task_environment_.FastForwardBy(kMinTimeBetweenNudges.Get() +
                                    base::Minutes(1));
  }

  // The last cue is blocked because of the per-origin cap.
  EXPECT_EQ(service()->CanShowCue(url),
            ContextualCueingDecision::kTooManyCuesShownToTheUserForOrigin);
}

TEST_F(ContextualCueingServiceV2Test, TooManyCuesForUserOverTime) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kContextualCueingV2, {{"ContextualCueingV2MinTimeBetweenNudges", "10m"}});

  std::vector<GURL> urls = {GURL("https://foo.com"), GURL("https://bar.com"),
                            GURL("https://baz.com"), GURL("https://qux.com")};

  // Show cues to the user until the per-user cap is reached.
  for (int i = 0; i < kCueCapCount.Get(); ++i) {
    GURL url = urls[i % urls.size()];
    EXPECT_EQ(service()->CanShowCue(url), ContextualCueingDecision::kSuccess);
    service()->OnCueShown(url, UcbTargetKey::kGlicShopping,
                          /*record_ucb_stats=*/true);
    for (int j = 0; j < kMinPageCountBetweenNudges.Get() + 1; ++j) {
      service()->ReportPageLoad();
    }
    task_environment_.FastForwardBy(kMinTimeBetweenNudges.Get() +
                                    base::Minutes(1));
  }

  // The last cue is blocked because of the per-user cap - origin does not
  // matter.
  EXPECT_EQ(service()->CanShowCue(GURL("https://example.com")),
            ContextualCueingDecision::kTooManyCuesShownToTheUser);
}

TEST_F(ContextualCueingServiceV2Test, NotEnoughTimeSinceLastDismissal) {
  GURL url("https://example.com");

  EXPECT_EQ(service()->CanShowCue(url), ContextualCueingDecision::kSuccess);
  service()->OnCueShown(url, UcbTargetKey::kGlicShopping,
                        /*record_ucb_stats=*/true);

  // Simulate a dismissal.
  service()->OnCueDismissed(UcbTargetKey::kGlicShopping,
                            /*record_ucb_stats=*/true);

  for (int j = 0; j < kMinPageCountBetweenNudges.Get() + 1; ++j) {
    service()->ReportPageLoad();
  }
  task_environment_.FastForwardBy(kMinTimeBetweenNudges.Get() +
                                  base::Minutes(1));

  EXPECT_EQ(service()->CanShowCue(url),
            ContextualCueingDecision::kNotEnoughTimeSinceLastDismissal);
}

TEST_F(ContextualCueingServiceV2Test, DismissBackoffExponentialAndCappedAtMax) {
  GURL url("https://example.com");

  // Default backoff doubles from 24h up to the 32-day cap, then stays capped.
  constexpr base::TimeDelta expected_backoffs[] = {
      base::Days(1),  base::Days(2),  base::Days(4),  base::Days(8),
      base::Days(16), base::Days(32), base::Days(32),
  };

  for (base::TimeDelta expected : expected_backoffs) {
    service()->OnCueDismissed(UcbTargetKey::kGlicShopping,
                              /*record_ucb_stats=*/false);
    ExpectDismissBackoffDuration(service(), url, expected);
  }

  // Clicking resets the dismissal count back to the initial backoff.
  service()->OnCueClicked(UcbTargetKey::kGlicShopping,
                          /*record_ucb_stats=*/false);
  task_environment_.FastForwardBy(kClickBackoffTime.Get());
  service()->OnCueDismissed(UcbTargetKey::kGlicShopping,
                            /*record_ucb_stats=*/false);
  ExpectDismissBackoffDuration(service(), url, base::Days(1));
}

TEST_F(ContextualCueingServiceV2Test, DismissBackoffRespectsCustomMaxParam) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kContextualCueingV2,
      {
          {"ContextualCueingV2DismissBackoffTime", "1h"},
          {"ContextualCueingV2DismissBackoffMultiplierBase", "2.0"},
          {"ContextualCueingV2MaxDismissBackoffTime", "3h"},
      });

  GURL url("https://example.com");
  constexpr base::TimeDelta expected_backoffs[] = {
      base::Hours(1),
      base::Hours(2),
      base::Hours(3),
      base::Hours(3),
  };

  for (base::TimeDelta expected : expected_backoffs) {
    service()->OnCueDismissed(UcbTargetKey::kGlicShopping,
                              /*record_ucb_stats=*/false);
    ExpectDismissBackoffDuration(service(), url, expected);
  }
}

TEST_F(ContextualCueingServiceV2Test,
       DismissBackoffCapsBaseTimeWhenExceedingMax) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kContextualCueingV2,
      {
          {"ContextualCueingV2DismissBackoffTime", "10h"},
          {"ContextualCueingV2MaxDismissBackoffTime", "3h"},
      });

  GURL url("https://example.com");
  service()->OnCueDismissed(UcbTargetKey::kGlicShopping,
                            /*record_ucb_stats=*/false);
  ExpectDismissBackoffDuration(service(), url, base::Hours(3));
}

TEST_F(ContextualCueingServiceV2Test,
       DismissBackoffHandlesManyDismissalsWithoutOverflow) {
  GURL url("https://example.com");

  // Exercise finite double multiplier whose `base::TimeDelta` product overflows
  // `int64_t` microseconds (24h * 2^50 > `INT64_MAX` us while 2^50 is finite).
  for (int i = 0; i < 51; ++i) {
    service()->OnCueDismissed(UcbTargetKey::kGlicShopping,
                              /*record_ucb_stats=*/false);
  }
  ExpectDismissBackoffDuration(service(), url, kMaxDismissBackoffTime.Get());

  // Exceed 2^1024 so `std::pow(2.0, dismiss_count_)` overflows double to +inf.
  for (int i = 51; i < 1100; ++i) {
    service()->OnCueDismissed(UcbTargetKey::kGlicShopping,
                              /*record_ucb_stats=*/false);
  }
  ExpectDismissBackoffDuration(service(), url, kMaxDismissBackoffTime.Get());
}

TEST_F(ContextualCueingServiceV2Test, DismissBackoffZeroCapDisablesBackoff) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kContextualCueingV2, {{"ContextualCueingV2MaxDismissBackoffTime", "0s"}});

  GURL url("https://example.com");
  service()->OnCueDismissed(UcbTargetKey::kGlicShopping,
                            /*record_ucb_stats=*/false);
  EXPECT_EQ(service()->CanShowCue(url), ContextualCueingDecision::kSuccess);
}

TEST_F(ContextualCueingServiceV2Test,
       DismissBackoffZeroBaseWithLargeCountDoesNotOverflow) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kContextualCueingV2, {{"ContextualCueingV2DismissBackoffTime", "0s"}});

  GURL url("https://example.com");
  for (int i = 0; i < 1100; ++i) {
    service()->OnCueDismissed(UcbTargetKey::kGlicShopping,
                              /*record_ucb_stats=*/false);
  }
  EXPECT_EQ(service()->CanShowCue(url), ContextualCueingDecision::kSuccess);
}

TEST_F(ContextualCueingServiceV2Test, DismissBackoffClampsNegativeParams) {
  GURL url("https://example.com");
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeatureWithParameters(
        kContextualCueingV2,
        {{"ContextualCueingV2MaxDismissBackoffTime", "-1h"}});
    std::unique_ptr<ContextualCueingService> svc = CreateService();
    svc->OnCueDismissed(UcbTargetKey::kGlicShopping,
                        /*record_ucb_stats=*/false);
    EXPECT_EQ(svc->CanShowCue(url), ContextualCueingDecision::kSuccess);
  }
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeatureWithParameters(
        kContextualCueingV2, {{"ContextualCueingV2DismissBackoffTime", "-1h"}});
    std::unique_ptr<ContextualCueingService> svc = CreateService();
    svc->OnCueDismissed(UcbTargetKey::kGlicShopping,
                        /*record_ucb_stats=*/false);
    EXPECT_EQ(svc->CanShowCue(url), ContextualCueingDecision::kSuccess);
    // Large dismissal count with negative base overflows to -inf and still
    // clamps to zero.
    for (int i = 1; i < 1100; ++i) {
      svc->OnCueDismissed(UcbTargetKey::kGlicShopping,
                          /*record_ucb_stats=*/false);
    }
    EXPECT_EQ(svc->CanShowCue(url), ContextualCueingDecision::kSuccess);
  }
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeatureWithParameters(
        kContextualCueingV2,
        {{"ContextualCueingV2DismissBackoffTime", "2h"},
         {"ContextualCueingV2DismissBackoffMultiplierBase", "-2.0"},
         {"ContextualCueingV2MaxDismissBackoffTime", "10h"}});
    std::unique_ptr<ContextualCueingService> svc = CreateService();
    // Negative base clamps to 0.0: pow(0, 0) == 1 -> 2h, pow(0, >=1) == 0.
    svc->OnCueDismissed(UcbTargetKey::kGlicShopping,
                        /*record_ucb_stats=*/false);
    ExpectDismissBackoffDuration(svc.get(), url, base::Hours(2));
    svc->OnCueDismissed(UcbTargetKey::kGlicShopping,
                        /*record_ucb_stats=*/false);
    EXPECT_EQ(svc->CanShowCue(url), ContextualCueingDecision::kSuccess);
    svc->OnCueDismissed(UcbTargetKey::kGlicShopping,
                        /*record_ucb_stats=*/false);
    EXPECT_EQ(svc->CanShowCue(url), ContextualCueingDecision::kSuccess);
  }
}

TEST_F(ContextualCueingServiceV2Test,
       DismissBackoffWithSubUnitMultiplierDecaysAndRespectsCap) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kContextualCueingV2,
      {{"ContextualCueingV2DismissBackoffTime", "4h"},
       {"ContextualCueingV2DismissBackoffMultiplierBase", "0.5"},
       {"ContextualCueingV2MaxDismissBackoffTime", "3h"}});

  GURL url("https://example.com");
  constexpr base::TimeDelta expected_backoffs[] = {
      base::Hours(3),  // 4h capped at 3h.
      base::Hours(2),  // 4h * 0.5 = 2h.
      base::Hours(1),  // 4h * 0.25 = 1h.
  };
  for (base::TimeDelta expected : expected_backoffs) {
    service()->OnCueDismissed(UcbTargetKey::kGlicShopping,
                              /*record_ucb_stats=*/false);
    ExpectDismissBackoffDuration(service(), url, expected);
  }
}

TEST_F(ContextualCueingServiceV2Test, NotEnoughTimeSinceLastClick) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kContextualCueingV2, {{"ContextualCueingV2MinTimeBetweenNudges", "10m"}});

  GURL url("https://example.com");

  EXPECT_EQ(service()->CanShowCue(url), ContextualCueingDecision::kSuccess);
  service()->OnCueShown(url, UcbTargetKey::kGlicShopping,
                        /*record_ucb_stats=*/true);

  // Simulate a click.
  service()->OnCueClicked(UcbTargetKey::kGlicShopping,
                          /*record_ucb_stats=*/true);

  for (int j = 0; j < kMinPageCountBetweenNudges.Get() + 1; ++j) {
    service()->ReportPageLoad();
  }
  task_environment_.FastForwardBy(kMinTimeBetweenNudges.Get() +
                                  base::Minutes(1));

  EXPECT_EQ(service()->CanShowCue(url),
            ContextualCueingDecision::kNotEnoughTimeSinceLastClick);

  // Fast forward past the click backoff time (default is 4 hours).
  task_environment_.FastForwardBy(kClickBackoffTime.Get() + base::Minutes(1));

  EXPECT_EQ(service()->CanShowCue(url), ContextualCueingDecision::kSuccess);
}

TEST_F(ContextualCueingServiceV2Test, GetAllowedIntrusiveness_LoudWhenNoCaps) {
  GURL url("https://example.com");
  auto [tier, decision] = service()->GetAllowedIntrusiveness(url);
  EXPECT_EQ(tier, ContextualCueingService::AllowedIntrusivenessResult::kLoud);
  EXPECT_EQ(decision, ContextualCueingDecision::kSuccess);
}

TEST_F(ContextualCueingServiceV2Test,
       GetAllowedIntrusiveness_QuietWhenLoudCapsExceeded) {
  GURL url("https://example.com");
  service()->OnCueShown(url, UcbTargetKey::kGlicShopping,
                        /*record_ucb_stats=*/true, CueIntrusiveness::kLoud);

  // Loud cue is blocked by quiet page loads requirement.
  EXPECT_EQ(service()->CanShowCue(url, CueIntrusiveness::kLoud),
            ContextualCueingDecision::kNotEnoughPageLoadsSinceLastCue);
  // Quiet cue is still allowed.
  EXPECT_EQ(service()->CanShowCue(url, CueIntrusiveness::kQuiet),
            ContextualCueingDecision::kSuccess);

  auto [tier, decision] = service()->GetAllowedIntrusiveness(url);
  EXPECT_EQ(tier, ContextualCueingService::AllowedIntrusivenessResult::kQuiet);
  EXPECT_EQ(decision,
            ContextualCueingDecision::kNotEnoughPageLoadsSinceLastCue);
}

TEST_F(ContextualCueingServiceV2Test,
       GetAllowedIntrusiveness_QuietOnDismissAndClick) {
  GURL url("https://example.com");

  // Dismissal blocks loud cue, but allows quiet cue.
  service()->OnCueDismissed(UcbTargetKey::kGlicShopping,
                            /*record_ucb_stats=*/true);
  EXPECT_EQ(service()->CanShowCue(url, CueIntrusiveness::kLoud),
            ContextualCueingDecision::kNotEnoughTimeSinceLastDismissal);
  EXPECT_EQ(service()->CanShowCue(url, CueIntrusiveness::kQuiet),
            ContextualCueingDecision::kSuccess);

  auto [tier_dismiss, decision_dismiss] =
      service()->GetAllowedIntrusiveness(url);
  EXPECT_EQ(tier_dismiss,
            ContextualCueingService::AllowedIntrusivenessResult::kQuiet);
  EXPECT_EQ(decision_dismiss,
            ContextualCueingDecision::kNotEnoughTimeSinceLastDismissal);

  // Fast forward past dismissal backoff and simulate a click.
  task_environment_.FastForwardBy(kDismissBackoffTime.Get() + base::Minutes(1));
  service()->OnCueClicked(UcbTargetKey::kGlicShopping,
                          /*record_ucb_stats=*/true);

  // Click blocks loud cue, but allows quiet cue.
  EXPECT_EQ(service()->CanShowCue(url, CueIntrusiveness::kLoud),
            ContextualCueingDecision::kNotEnoughTimeSinceLastClick);
  EXPECT_EQ(service()->CanShowCue(url, CueIntrusiveness::kQuiet),
            ContextualCueingDecision::kSuccess);

  auto [tier_click, decision_click] = service()->GetAllowedIntrusiveness(url);
  EXPECT_EQ(tier_click,
            ContextualCueingService::AllowedIntrusivenessResult::kQuiet);
  EXPECT_EQ(decision_click,
            ContextualCueingDecision::kNotEnoughTimeSinceLastClick);
}

TEST_F(ContextualCueingServiceV2Test, QuietCueDoesNotTriggerLoudBackoff) {
  GURL url("https://example.com");
  // Showing a quiet cue should not consume quiet page loads or loud frequency
  // caps.
  service()->OnCueShown(url, UcbTargetKey::kTestSource,
                        /*record_ucb_stats=*/true, CueIntrusiveness::kQuiet);

  auto [tier, decision] = service()->GetAllowedIntrusiveness(url);
  EXPECT_EQ(tier, ContextualCueingService::AllowedIntrusivenessResult::kLoud);
  EXPECT_EQ(decision, ContextualCueingDecision::kSuccess);
}

// ---------------------------------------------------------------------------
// Pref persistence round-trip tests
// ---------------------------------------------------------------------------

// Verifies that impressions, clicks, and dismissals written by the first
// service instance are correctly restored in a second instance (simulating
// a browser restart).
TEST_F(ContextualCueingServiceV2Test, StatsRoundTripAcrossRestart) {
  GURL url("https://example.com");
  {
    auto svc = CreateService();
    svc->OnCueShown(url, UcbTargetKey::kGlicShopping,
                    /*record_ucb_stats=*/true);
    svc->OnCueShown(url, UcbTargetKey::kGlicShopping,
                    /*record_ucb_stats=*/true);
    svc->OnCueClicked(UcbTargetKey::kGlicShopping, /*record_ucb_stats=*/true);
    svc->OnCueDismissed(UcbTargetKey::kGlicShopping, /*record_ucb_stats=*/true);
    // Service destroyed here; prefs should have been written.
  }

  // Simulate a restart: construct a new service from the same prefs.
  auto service2 = CreateService();
  const TargetStats& stats =
      service2->GetStatsForTarget(UcbTargetKey::kGlicShopping);
  EXPECT_EQ(stats.impressions, 2);
  EXPECT_EQ(stats.clicks, 1);
  EXPECT_EQ(stats.dismissals, 1);
}

// Verifies that all UcbTargetKeys persist and restore cleanly across restarts.
TEST_F(ContextualCueingServiceV2Test, StatsRoundTripAcrossRestart_AllTargets) {
  GURL url("https://example.com");
  constexpr UcbTargetKey kExpectedKeys[] = {
      UcbTargetKey::kTestSource,       UcbTargetKey::kIndigo,
      UcbTargetKey::kAbaSearchJourney, UcbTargetKey::kGlicEdu,
      UcbTargetKey::kGlicShopping,     UcbTargetKey::kGlicTravel,
  };
  static_assert(std::size(kExpectedKeys) ==
                static_cast<size_t>(UcbTargetKey::kMaxValue) + 1);
  {
    auto svc = CreateService();
    for (UcbTargetKey key : kExpectedKeys) {
      svc->OnCueShown(url, key, /*record_ucb_stats=*/true);
      svc->OnCueClicked(key, /*record_ucb_stats=*/true);
      svc->OnCueDismissed(key, /*record_ucb_stats=*/true);
    }
  }

  auto service2 = CreateService();
  for (UcbTargetKey key : kExpectedKeys) {
    const TargetStats& stats = service2->GetStatsForTarget(key);
    EXPECT_EQ(stats.impressions, 1) << GetName(key);
    EXPECT_EQ(stats.clicks, 1) << GetName(key);
    EXPECT_EQ(stats.dismissals, 1) << GetName(key);
  }
}

// Verifies that GetTotalImpressions sums across targets correctly after
// a round-trip.
TEST_F(ContextualCueingServiceV2Test, TotalImpressionsAfterRestart) {
  GURL url("https://example.com");
  {
    auto svc = CreateService();
    svc->OnCueShown(url, UcbTargetKey::kGlicShopping,
                    /*record_ucb_stats=*/true);
    svc->OnCueShown(url, UcbTargetKey::kGlicShopping,
                    /*record_ucb_stats=*/true);
    svc->OnCueShown(url, UcbTargetKey::kGlicEdu, /*record_ucb_stats=*/true);
  }

  auto service2 = CreateService();
  EXPECT_EQ(service2->GetTotalImpressions(), 3);
}

TEST_F(ContextualCueingServiceV2Test,
       GlicEduAndShoppingHaveIndependentUcbStatsAndScores) {
  GURL url("https://example.com");
  {
    auto svc = CreateService();
    for (int i = 0; i < 6; ++i) {
      svc->OnCueShown(url, UcbTargetKey::kGlicShopping,
                      /*record_ucb_stats=*/true);
      svc->OnCueDismissed(UcbTargetKey::kGlicShopping,
                          /*record_ucb_stats=*/true);
    }
    svc->OnCueShown(url, UcbTargetKey::kGlicEdu, /*record_ucb_stats=*/true);
    svc->OnCueClicked(UcbTargetKey::kGlicEdu, /*record_ucb_stats=*/true);
    svc->OnCueShown(url, UcbTargetKey::kGlicTravel, /*record_ucb_stats=*/true);
    svc->OnCueShown(url, UcbTargetKey::kGlicTravel, /*record_ucb_stats=*/true);
    svc->OnCueClicked(UcbTargetKey::kGlicTravel, /*record_ucb_stats=*/true);
  }

  auto service2 = CreateService();
  const TargetStats& shopping_stats =
      service2->GetStatsForTarget(UcbTargetKey::kGlicShopping);
  EXPECT_EQ(shopping_stats.impressions, 6);
  EXPECT_EQ(shopping_stats.clicks, 0);
  EXPECT_EQ(shopping_stats.dismissals, 6);

  const TargetStats& edu_stats =
      service2->GetStatsForTarget(UcbTargetKey::kGlicEdu);
  EXPECT_EQ(edu_stats.impressions, 1);
  EXPECT_EQ(edu_stats.clicks, 1);
  EXPECT_EQ(edu_stats.dismissals, 0);

  const TargetStats& travel_stats =
      service2->GetStatsForTarget(UcbTargetKey::kGlicTravel);
  EXPECT_EQ(travel_stats.impressions, 2);
  EXPECT_EQ(travel_stats.clicks, 1);
  EXPECT_EQ(travel_stats.dismissals, 0);

  EXPECT_GT(service2->GetUcbScore(UcbTargetKey::kGlicEdu),
            service2->GetUcbScore(UcbTargetKey::kGlicTravel));
  EXPECT_GT(service2->GetUcbScore(UcbTargetKey::kGlicTravel),
            service2->GetUcbScore(UcbTargetKey::kGlicShopping));

  const std::vector<UcbTargetKey> candidates = {UcbTargetKey::kGlicShopping,
                                                UcbTargetKey::kGlicTravel};
  auto winner = service2->SelectUcbWinner(candidates);
  ASSERT_TRUE(winner.has_value());
  EXPECT_EQ(winner->candidate_index, 1u);
}

TEST_F(ContextualCueingServiceV2Test, SelectUcbWinner_EmptyReturnsNullopt) {
  EXPECT_EQ(service()->SelectUcbWinner({}), std::nullopt);
}

TEST_F(ContextualCueingServiceV2Test,
       SelectUcbWinner_PicksHighestScoreAndPreservesOrderOnTie) {
  // Cold start: all candidates have equal UCB scores, so candidate order breaks
  // ties.
  const std::vector<UcbTargetKey> shopping_first = {UcbTargetKey::kGlicShopping,
                                                    UcbTargetKey::kGlicEdu};
  auto tie_shopping = service()->SelectUcbWinner(shopping_first);
  ASSERT_TRUE(tie_shopping.has_value());
  EXPECT_EQ(tie_shopping->candidate_index, 0u);
  EXPECT_DOUBLE_EQ(tie_shopping->score,
                   service()->GetUcbScore(UcbTargetKey::kGlicShopping));

  const std::vector<UcbTargetKey> edu_first = {UcbTargetKey::kGlicEdu,
                                               UcbTargetKey::kGlicShopping};
  auto tie_edu = service()->SelectUcbWinner(edu_first);
  ASSERT_TRUE(tie_edu.has_value());
  EXPECT_EQ(tie_edu->candidate_index, 0u);

  // Give kGlicShopping poor UCB history and kTestSource moderate history while
  // leaving kGlicEdu unexplored.
  SeedDismissals(UcbTargetKey::kGlicShopping, 6);
  GURL url("https://example.com");
  service()->OnCueShown(url, UcbTargetKey::kTestSource,
                        /*record_ucb_stats=*/true, CueIntrusiveness::kQuiet);
  service()->OnCueShown(url, UcbTargetKey::kTestSource,
                        /*record_ucb_stats=*/true, CueIntrusiveness::kQuiet);
  service()->OnCueClicked(UcbTargetKey::kTestSource, /*record_ucb_stats=*/true);

  // Even when kGlicShopping appears first, kGlicEdu wins with the highest UCB
  // score.
  const std::vector<UcbTargetKey> candidates = {UcbTargetKey::kGlicShopping,
                                                UcbTargetKey::kTestSource,
                                                UcbTargetKey::kGlicEdu};
  auto winner = service()->SelectUcbWinner(candidates);
  ASSERT_TRUE(winner.has_value());
  EXPECT_EQ(winner->candidate_index, 2u);
  EXPECT_DOUBLE_EQ(winner->score,
                   service()->GetUcbScore(UcbTargetKey::kGlicEdu));

  // Ties at non-zero winning indices (including duplicate keys) preserve the
  // earliest tied candidate index.
  const std::vector<UcbTargetKey> tied_later = {
      UcbTargetKey::kGlicShopping, UcbTargetKey::kGlicEdu,
      UcbTargetKey::kAbaSearchJourney};
  auto later_tie_winner = service()->SelectUcbWinner(tied_later);
  ASSERT_TRUE(later_tie_winner.has_value());
  EXPECT_EQ(later_tie_winner->candidate_index, 1u);

  const std::vector<UcbTargetKey> duplicate_keys = {UcbTargetKey::kGlicShopping,
                                                    UcbTargetKey::kGlicEdu,
                                                    UcbTargetKey::kGlicEdu};
  auto duplicate_winner = service()->SelectUcbWinner(duplicate_keys);
  ASSERT_TRUE(duplicate_winner.has_value());
  EXPECT_EQ(duplicate_winner->candidate_index, 1u);
  EXPECT_FALSE(duplicate_winner->is_reexploration);
}

TEST_F(ContextualCueingServiceV2Test,
       SelectUcbWinner_ControlArmDisabledAllowsNegativeScore) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kContextualCueingV2UcbControlArm);

  SeedDismissals(UcbTargetKey::kGlicShopping, 6);
  ASSERT_LT(service()->GetUcbScore(UcbTargetKey::kGlicShopping), 0.0);

  const std::vector<UcbTargetKey> candidates = {UcbTargetKey::kGlicShopping};
  auto winner = service()->SelectUcbWinner(candidates);
  ASSERT_TRUE(winner.has_value());
  EXPECT_EQ(winner->candidate_index, 0u);
  EXPECT_FALSE(winner->is_reexploration);
}

TEST_F(ContextualCueingServiceV2Test,
       SelectUcbWinner_ControlArmSuppressesBelowThresholdAndAllowsBoundary) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kContextualCueingV2UcbControlArm,
      {{"ContextualCueingV2UcbControlArmBaselineThreshold", "0.5"},
       {"ContextualCueingV2UcbControlArmReexploreProbability", "0.0"}});

  int rng_calls = 0;
  auto rng_reset =
      service()->SetRandDoubleGeneratorForTesting(base::BindRepeating(
          [](int* calls) {
            ++(*calls);
            return 0.0;
          },
          &rng_calls));

  // Cold-start score at 0 total impressions is beta / gamma = 0.5, which meets
  // the 0.5 threshold (>=) and wins without invoking the RNG.
  ASSERT_DOUBLE_EQ(service()->GetUcbScore(UcbTargetKey::kGlicShopping), 0.5);
  const std::vector<UcbTargetKey> candidates = {UcbTargetKey::kGlicShopping};
  auto boundary_winner = service()->SelectUcbWinner(candidates);
  ASSERT_TRUE(boundary_winner.has_value());
  EXPECT_EQ(boundary_winner->candidate_index, 0u);
  EXPECT_FALSE(boundary_winner->is_reexploration);
  EXPECT_EQ(rng_calls, 0);

  // After 2 dismissals, score drops below 0.5 (~0.3557), so the lone candidate
  // is suppressed when re-exploration probability is 0.0 (and RNG is skipped).
  SeedDismissals(UcbTargetKey::kGlicShopping, 2);
  ASSERT_LT(service()->GetUcbScore(UcbTargetKey::kGlicShopping), 0.5);
  EXPECT_EQ(service()->SelectUcbWinner(candidates), std::nullopt);
  EXPECT_EQ(rng_calls, 0);
}

TEST_F(ContextualCueingServiceV2Test,
       SelectUcbWinner_ControlArmMultiCandidateFallsBackToHealthyArm) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kContextualCueingV2UcbControlArm,
      {{"ContextualCueingV2UcbControlArmBaselineThreshold", "0.0"},
       {"ContextualCueingV2UcbControlArmReexploreProbability", "0.0"}});

  int rng_calls = 0;
  auto rng_reset =
      service()->SetRandDoubleGeneratorForTesting(base::BindRepeating(
          [](int* calls) {
            ++(*calls);
            return 0.0;
          },
          &rng_calls));

  // Push kGlicShopping below 0.0 while leaving kGlicEdu unexplored (> 0.0).
  SeedDismissals(UcbTargetKey::kGlicShopping, 6);
  ASSERT_LT(service()->GetUcbScore(UcbTargetKey::kGlicShopping), 0.0);
  ASSERT_GT(service()->GetUcbScore(UcbTargetKey::kGlicEdu), 0.0);

  const std::vector<UcbTargetKey> candidates = {UcbTargetKey::kGlicShopping,
                                                UcbTargetKey::kGlicEdu};
  auto winner = service()->SelectUcbWinner(candidates);
  ASSERT_TRUE(winner.has_value());
  EXPECT_EQ(winner->candidate_index, 1u);
  EXPECT_FALSE(winner->is_reexploration);
  EXPECT_EQ(rng_calls, 0);
}

TEST_F(ContextualCueingServiceV2Test,
       SelectUcbWinner_ControlArmProbabilisticReexploration) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kContextualCueingV2UcbControlArm,
      {{"ContextualCueingV2UcbControlArmBaselineThreshold", "0.0"},
       {"ContextualCueingV2UcbControlArmReexploreProbability", "0.25"}});

  // Give both kGlicShopping (15 dismissals) and kGlicEdu (10 dismissals) scores
  // below 0.0, with kGlicEdu higher than kGlicShopping.
  SeedDismissals(UcbTargetKey::kGlicShopping, 15);
  SeedDismissals(UcbTargetKey::kGlicEdu, 10);
  ASSERT_LT(service()->GetUcbScore(UcbTargetKey::kGlicShopping), 0.0);
  ASSERT_LT(service()->GetUcbScore(UcbTargetKey::kGlicEdu), 0.0);
  ASSERT_GT(service()->GetUcbScore(UcbTargetKey::kGlicEdu),
            service()->GetUcbScore(UcbTargetKey::kGlicShopping));

  double next_roll = 0.0;
  auto rng_reset =
      service()->SetRandDoubleGeneratorForTesting(base::BindRepeating(
          [](const double* roll) { return *roll; }, &next_roll));

  const std::vector<UcbTargetKey> candidates = {UcbTargetKey::kGlicShopping,
                                                UcbTargetKey::kGlicEdu};

  // Roll < 0.25 re-explores the highest-scoring suppressed candidate
  // (kGlicEdu).
  next_roll = 0.0;
  auto reexplored_zero = service()->SelectUcbWinner(candidates);
  ASSERT_TRUE(reexplored_zero.has_value());
  EXPECT_EQ(reexplored_zero->candidate_index, 1u);
  EXPECT_TRUE(reexplored_zero->is_reexploration);
  EXPECT_DOUBLE_EQ(reexplored_zero->score,
                   service()->GetUcbScore(UcbTargetKey::kGlicEdu));

  next_roll = 0.249;
  auto reexplored_near = service()->SelectUcbWinner(candidates);
  ASSERT_TRUE(reexplored_near.has_value());
  EXPECT_EQ(reexplored_near->candidate_index, 1u);
  EXPECT_TRUE(reexplored_near->is_reexploration);

  // Roll == 0.25 and > 0.25 suppress.
  next_roll = 0.25;
  EXPECT_EQ(service()->SelectUcbWinner(candidates), std::nullopt);
  next_roll = 0.99;
  EXPECT_EQ(service()->SelectUcbWinner(candidates), std::nullopt);

  // Ties among suppressed candidates preserve candidate order when
  // re-exploring.
  next_roll = 0.1;
  const std::vector<UcbTargetKey> tied_suppressed = {UcbTargetKey::kGlicEdu,
                                                     UcbTargetKey::kGlicEdu};
  auto tied_winner = service()->SelectUcbWinner(tied_suppressed);
  ASSERT_TRUE(tied_winner.has_value());
  EXPECT_EQ(tied_winner->candidate_index, 0u);
  EXPECT_TRUE(tied_winner->is_reexploration);
}

TEST_F(ContextualCueingServiceV2Test,
       SelectUcbWinner_ControlArmParamEdgeCases) {
  SeedDismissals(UcbTargetKey::kGlicShopping, 6);
  ASSERT_LT(service()->GetUcbScore(UcbTargetKey::kGlicShopping), 0.0);

  int rng_calls = 0;
  auto rng_reset =
      service()->SetRandDoubleGeneratorForTesting(base::BindRepeating(
          [](int* calls) {
            ++(*calls);
            return 0.5;
          },
          &rng_calls));
  const std::vector<UcbTargetKey> candidates = {UcbTargetKey::kGlicShopping};

  // Re-exploration probability >= 1.0 (including exact 1.0 boundary) always
  // re-explores without calling RNG, while empty candidates still return
  // std::nullopt.
  for (const char* probability : {"1.0", "1.5"}) {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeatureWithParameters(
        kContextualCueingV2UcbControlArm,
        {{"ContextualCueingV2UcbControlArmBaselineThreshold", "0.0"},
         {"ContextualCueingV2UcbControlArmReexploreProbability", probability}});
    EXPECT_EQ(service()->SelectUcbWinner({}), std::nullopt);
    auto winner = service()->SelectUcbWinner(candidates);
    ASSERT_TRUE(winner.has_value());
    EXPECT_TRUE(winner->is_reexploration);
    EXPECT_EQ(rng_calls, 0);
  }

  // Negative re-exploration probability suppresses without calling RNG.
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeatureWithParameters(
        kContextualCueingV2UcbControlArm,
        {{"ContextualCueingV2UcbControlArmBaselineThreshold", "0.0"},
         {"ContextualCueingV2UcbControlArmReexploreProbability", "-0.5"}});
    EXPECT_EQ(service()->SelectUcbWinner(candidates), std::nullopt);
    EXPECT_EQ(rng_calls, 0);
  }

  // Negative baseline threshold below the arm's score (~-0.04) allows it to
  // win normally without calling RNG.
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeatureWithParameters(
        kContextualCueingV2UcbControlArm,
        {{"ContextualCueingV2UcbControlArmBaselineThreshold", "-1.0"},
         {"ContextualCueingV2UcbControlArmReexploreProbability", "0.0"}});
    auto winner = service()->SelectUcbWinner(candidates);
    ASSERT_TRUE(winner.has_value());
    EXPECT_FALSE(winner->is_reexploration);
    EXPECT_EQ(rng_calls, 0);
  }

  // Negative baseline threshold still above the arm's score suppresses it.
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeatureWithParameters(
        kContextualCueingV2UcbControlArm,
        {{"ContextualCueingV2UcbControlArmBaselineThreshold", "-0.01"},
         {"ContextualCueingV2UcbControlArmReexploreProbability", "0.0"}});
    EXPECT_EQ(service()->SelectUcbWinner(candidates), std::nullopt);
    EXPECT_EQ(rng_calls, 0);
  }
}

TEST_F(ContextualCueingServiceV2Test, UcbPrefNamesAndDefaultKeysAreStable) {
  EXPECT_EQ(prefs::GetImpressionsPrefName(UcbTargetKey::kGlicShopping),
            "contextual_cueing.ucb.glicshopping.impressions");
  EXPECT_EQ(prefs::GetClicksPrefName(UcbTargetKey::kGlicShopping),
            "contextual_cueing.ucb.glicshopping.clicks");
  EXPECT_EQ(prefs::GetDismissalsPrefName(UcbTargetKey::kGlicShopping),
            "contextual_cueing.ucb.glicshopping.dismissals");
  EXPECT_EQ(prefs::GetImpressionsPrefName(UcbTargetKey::kGlicEdu),
            "contextual_cueing.ucb.glicedu.impressions");
  EXPECT_EQ(prefs::GetClicksPrefName(UcbTargetKey::kGlicEdu),
            "contextual_cueing.ucb.glicedu.clicks");
  EXPECT_EQ(prefs::GetDismissalsPrefName(UcbTargetKey::kGlicEdu),
            "contextual_cueing.ucb.glicedu.dismissals");
  EXPECT_EQ(prefs::GetImpressionsPrefName(UcbTargetKey::kGlicTravel),
            "contextual_cueing.ucb.glictravel.impressions");
  EXPECT_EQ(prefs::GetClicksPrefName(UcbTargetKey::kGlicTravel),
            "contextual_cueing.ucb.glictravel.clicks");
  EXPECT_EQ(prefs::GetDismissalsPrefName(UcbTargetKey::kGlicTravel),
            "contextual_cueing.ucb.glictravel.dismissals");

  EXPECT_EQ(GetDefaultUcbTargetKey(CueTargetType::kGlic),
            UcbTargetKey::kGlicShopping);
  EXPECT_EQ(GetDefaultUcbTargetKey(CueTargetType::kTestSource),
            UcbTargetKey::kTestSource);
  EXPECT_EQ(GetDefaultUcbTargetKey(CueTargetType::kIndigo),
            UcbTargetKey::kIndigo);
  EXPECT_EQ(GetDefaultUcbTargetKey(CueTargetType::kAbaSearchJourney),
            UcbTargetKey::kAbaSearchJourney);
}

TEST_F(ContextualCueingServiceV2Test,
       MigrateObsoleteProfilePrefs_MigratesMergesAndIsIdempotent) {
  TestingPrefServiceSimple migration_prefs;
  prefs::RegisterProfilePrefs(migration_prefs.registry());

  // Migrate legacy prefs into empty kGlicShopping prefs without touching Edu.
  migration_prefs.SetInteger("contextual_cueing.ucb.glic.impressions", 10);
  migration_prefs.SetInteger("contextual_cueing.ucb.glic.clicks", 3);
  migration_prefs.SetInteger("contextual_cueing.ucb.glic.dismissals", 2);
  prefs::MigrateObsoleteProfilePrefs(&migration_prefs);

  EXPECT_EQ(migration_prefs.GetUserPrefValue(
                "contextual_cueing.ucb.glic.impressions"),
            nullptr);
  EXPECT_EQ(
      migration_prefs.GetUserPrefValue("contextual_cueing.ucb.glic.clicks"),
      nullptr);
  EXPECT_EQ(
      migration_prefs.GetUserPrefValue("contextual_cueing.ucb.glic.dismissals"),
      nullptr);

  auto svc = std::make_unique<ContextualCueingService>(&migration_prefs);
  EXPECT_EQ(svc->GetStatsForTarget(UcbTargetKey::kGlicShopping).impressions,
            10);
  EXPECT_EQ(svc->GetStatsForTarget(UcbTargetKey::kGlicShopping).clicks, 3);
  EXPECT_EQ(svc->GetStatsForTarget(UcbTargetKey::kGlicShopping).dismissals, 2);
  EXPECT_EQ(svc->GetStatsForTarget(UcbTargetKey::kGlicEdu).impressions, 0);
  EXPECT_EQ(svc->GetStatsForTarget(UcbTargetKey::kGlicEdu).clicks, 0);
  EXPECT_EQ(svc->GetStatsForTarget(UcbTargetKey::kGlicEdu).dismissals, 0);
  EXPECT_EQ(svc->GetStatsForTarget(UcbTargetKey::kGlicTravel).impressions, 0);
  EXPECT_EQ(svc->GetStatsForTarget(UcbTargetKey::kGlicTravel).clicks, 0);
  EXPECT_EQ(svc->GetStatsForTarget(UcbTargetKey::kGlicTravel).dismissals, 0);
  EXPECT_EQ(migration_prefs.GetUserPrefValue(
                prefs::GetImpressionsPrefName(UcbTargetKey::kGlicTravel)),
            nullptr);
  EXPECT_EQ(migration_prefs.GetUserPrefValue(
                prefs::GetClicksPrefName(UcbTargetKey::kGlicTravel)),
            nullptr);
  EXPECT_EQ(migration_prefs.GetUserPrefValue(
                prefs::GetDismissalsPrefName(UcbTargetKey::kGlicTravel)),
            nullptr);
  EXPECT_EQ(migration_prefs.GetUserPrefValue(
                prefs::GetImpressionsPrefName(UcbTargetKey::kGlicEdu)),
            nullptr);
  EXPECT_EQ(migration_prefs.GetUserPrefValue(
                prefs::GetClicksPrefName(UcbTargetKey::kGlicEdu)),
            nullptr);
  EXPECT_EQ(migration_prefs.GetUserPrefValue(
                prefs::GetDismissalsPrefName(UcbTargetKey::kGlicEdu)),
            nullptr);

  // Merge additional legacy counters into existing kGlicShopping stats and
  // verify running migration again is a no-op.
  migration_prefs.SetInteger("contextual_cueing.ucb.glic.impressions", 5);
  migration_prefs.SetInteger("contextual_cueing.ucb.glic.clicks", 2);
  prefs::MigrateObsoleteProfilePrefs(&migration_prefs);
  prefs::MigrateObsoleteProfilePrefs(&migration_prefs);

  TargetStats merged = prefs::GetTargetStatsFromPrefs(
      &migration_prefs, UcbTargetKey::kGlicShopping);
  EXPECT_EQ(merged.impressions, 15);
  EXPECT_EQ(merged.clicks, 5);
  EXPECT_EQ(merged.dismissals, 2);
}

TEST_F(ContextualCueingServiceV2Test,
       MigrateObsoleteProfilePrefs_SanitizesAndSaturates) {
  prefs::MigrateObsoleteProfilePrefs(nullptr);

  TestingPrefServiceSimple migration_prefs;
  prefs::RegisterProfilePrefs(migration_prefs.registry());

  // Zero, negative, and wrong-type JSON values clear legacy keys without
  // writing kGlicShopping prefs.
  migration_prefs.SetInteger("contextual_cueing.ucb.glic.impressions", 0);
  migration_prefs.SetInteger("contextual_cueing.ucb.glic.clicks", -5);
  migration_prefs.SetUserPref("contextual_cueing.ucb.glic.dismissals",
                              base::Value("corrupted"));
  prefs::MigrateObsoleteProfilePrefs(&migration_prefs);
  EXPECT_FALSE(
      migration_prefs.HasPrefPath("contextual_cueing.ucb.glic.impressions"));
  EXPECT_FALSE(
      migration_prefs.HasPrefPath("contextual_cueing.ucb.glic.clicks"));
  EXPECT_FALSE(
      migration_prefs.HasPrefPath("contextual_cueing.ucb.glic.dismissals"));
  EXPECT_EQ(migration_prefs.GetUserPrefValue(
                prefs::GetImpressionsPrefName(UcbTargetKey::kGlicShopping)),
            nullptr);
  EXPECT_EQ(migration_prefs.GetUserPrefValue(
                prefs::GetClicksPrefName(UcbTargetKey::kGlicShopping)),
            nullptr);
  EXPECT_EQ(migration_prefs.GetUserPrefValue(
                prefs::GetDismissalsPrefName(UcbTargetKey::kGlicShopping)),
            nullptr);

  // Negative persisted counters are clamped to 0 on read so corrupted prefs do
  // not leak negative counts into ContextualCueingService.
  prefs::SetTargetStatsInPrefs(
      &migration_prefs, UcbTargetKey::kGlicEdu,
      {.impressions = -5, .clicks = 1, .dismissals = -2});
  auto negative_svc =
      std::make_unique<ContextualCueingService>(&migration_prefs);
  EXPECT_EQ(negative_svc->GetStatsForTarget(UcbTargetKey::kGlicEdu).impressions,
            0);
  EXPECT_EQ(negative_svc->GetStatsForTarget(UcbTargetKey::kGlicEdu).clicks, 1);
  EXPECT_EQ(negative_svc->GetStatsForTarget(UcbTargetKey::kGlicEdu).dismissals,
            0);
  EXPECT_EQ(negative_svc->GetTotalImpressions(), 0);
  prefs::SetTargetStatsInPrefs(&migration_prefs, UcbTargetKey::kGlicEdu, {});

  // Overflow saturates during migration (including dismissals-only) and on
  // subsequent service counter updates and GetTotalImpressions().
  constexpr int kMaxInt = std::numeric_limits<int>::max();
  prefs::SetTargetStatsInPrefs(
      &migration_prefs, UcbTargetKey::kGlicShopping,
      {.impressions = kMaxInt - 1, .clicks = -3, .dismissals = kMaxInt - 1});
  migration_prefs.SetInteger("contextual_cueing.ucb.glic.impressions", 10);
  migration_prefs.SetInteger("contextual_cueing.ucb.glic.clicks", 2);
  prefs::MigrateObsoleteProfilePrefs(&migration_prefs);

  migration_prefs.SetInteger("contextual_cueing.ucb.glic.dismissals", 5);
  prefs::MigrateObsoleteProfilePrefs(&migration_prefs);

  TargetStats stats = prefs::GetTargetStatsFromPrefs(
      &migration_prefs, UcbTargetKey::kGlicShopping);
  EXPECT_EQ(stats.impressions, kMaxInt);
  EXPECT_EQ(stats.clicks, 2);
  EXPECT_EQ(stats.dismissals, kMaxInt);

  stats.clicks = kMaxInt;
  prefs::SetTargetStatsInPrefs(&migration_prefs, UcbTargetKey::kGlicShopping,
                               stats);
  auto svc = std::make_unique<ContextualCueingService>(&migration_prefs);
  GURL url("https://example.com");
  svc->OnCueShown(url, UcbTargetKey::kGlicShopping, /*record_ucb_stats=*/true);
  svc->OnCueClicked(UcbTargetKey::kGlicShopping, /*record_ucb_stats=*/true);
  svc->OnCueDismissed(UcbTargetKey::kGlicShopping, /*record_ucb_stats=*/true);
  svc->OnCueShown(url, UcbTargetKey::kGlicEdu, /*record_ucb_stats=*/true);
  EXPECT_EQ(svc->GetStatsForTarget(UcbTargetKey::kGlicShopping).impressions,
            kMaxInt);
  EXPECT_EQ(svc->GetStatsForTarget(UcbTargetKey::kGlicShopping).clicks,
            kMaxInt);
  EXPECT_EQ(svc->GetStatsForTarget(UcbTargetKey::kGlicShopping).dismissals,
            kMaxInt);
  EXPECT_EQ(svc->GetTotalImpressions(), kMaxInt);
}

TEST_F(ContextualCueingServiceV2Test, RespectsRecordUcbStatsFlag) {
  GURL url("https://example.com");

  // Show, click, and dismiss, but pass record_ucb_stats=false.
  service()->OnCueShown(url, UcbTargetKey::kGlicShopping,
                        /*record_ucb_stats=*/false, CueIntrusiveness::kLoud);
  service()->OnCueClicked(UcbTargetKey::kGlicShopping,
                          /*record_ucb_stats=*/false);
  service()->OnCueDismissed(UcbTargetKey::kGlicShopping,
                            /*record_ucb_stats=*/false);

  // The UCB stats should remain 0.
  const TargetStats& stats =
      service()->GetStatsForTarget(UcbTargetKey::kGlicShopping);
  EXPECT_EQ(stats.impressions, 0);
  EXPECT_EQ(stats.clicks, 0);
  EXPECT_EQ(stats.dismissals, 0);

  // But the global quota should STILL be affected.
  EXPECT_EQ(service()->CanShowCue(url, CueIntrusiveness::kLoud),
            ContextualCueingDecision::kNotEnoughTimeSinceLastDismissal);
}

// Verifies that a service with zero interactions does not write or restore
// spurious stats entries (zero-activity path).
TEST_F(ContextualCueingServiceV2Test, NoActivityNoPrefsWritten) {
  {
    auto svc = CreateService();
    // No interactions; nothing should be written to prefs.
    const TargetStats& stats =
        svc->GetStatsForTarget(UcbTargetKey::kGlicShopping);
    EXPECT_EQ(stats.impressions, 0);
    EXPECT_EQ(stats.clicks, 0);
    EXPECT_EQ(stats.dismissals, 0);
  }

  // A second instance should also see all-zero stats.
  auto service2 = CreateService();
  const TargetStats& stats2 =
      service2->GetStatsForTarget(UcbTargetKey::kGlicShopping);
  EXPECT_EQ(stats2.impressions, 0);
  EXPECT_EQ(stats2.clicks, 0);
  EXPECT_EQ(stats2.dismissals, 0);
}

class ContextualCueingServiceDisableBackoffTest
    : public ContextualCueingServiceV2Test {
 public:
  ContextualCueingServiceDisableBackoffTest() {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {
            {kContextualCueingV2,
             {{"ContextualCueingV2DisableCueBackoff", "true"}}},
        },
        {});
  }
  ~ContextualCueingServiceDisableBackoffTest() override = default;

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_F(ContextualCueingServiceDisableBackoffTest, BackoffDisabled) {
  GURL url("https://example.com");

  // Simulate a cue being shown.
  service()->OnCueShown(url, UcbTargetKey::kGlicShopping,
                        /*record_ucb_stats=*/true);

  // Should not be blocked by backoff.
  EXPECT_EQ(service()->CanShowCue(url), ContextualCueingDecision::kSuccess);
}

TEST_F(ContextualCueingServiceV2Test, HatsSurveyCategoryResolution) {
  EXPECT_EQ(GetSurveyCategory(CueTargetType::kIndigo, "Indigo"),
            ContextualCueSurveyCategory::kIndigo);
  EXPECT_EQ(GetSurveyCategory(CueTargetType::kGlic, "SHOPPING"),
            ContextualCueSurveyCategory::kShopping);
  EXPECT_EQ(GetSurveyCategory(CueTargetType::kGlic, "MULTITAB_SHOPPING"),
            ContextualCueSurveyCategory::kShopping);
  EXPECT_EQ(GetSurveyCategory(CueTargetType::kGlic, "LEARNING"),
            ContextualCueSurveyCategory::kEducation);
  EXPECT_EQ(GetSurveyCategory(CueTargetType::kGlic, "QUIZ"),
            ContextualCueSurveyCategory::kEducation);
  EXPECT_EQ(GetSurveyCategory(CueTargetType::kGlic, "Glic"),
            ContextualCueSurveyCategory::kUnknown);
  EXPECT_EQ(GetSurveyCategory(CueTargetType::kGlic, "TRAVEL"),
            ContextualCueSurveyCategory::kTravel);
  EXPECT_EQ(GetSurveyCategory(CueTargetType::kGlic, "MULTITAB_TRAVEL"),
            ContextualCueSurveyCategory::kTravel);
  EXPECT_EQ(GetSurveyCategory(CueTargetType::kGlic, "travel"),
            ContextualCueSurveyCategory::kTravel);
  EXPECT_EQ(GetSurveyCategory(CueTargetType::kGlic, "COOKING"),
            ContextualCueSurveyCategory::kUnknown);
  EXPECT_EQ(
      GetSurveyCategory(CueTargetType::kAbaSearchJourney, "AbaSearchJourney"),
      ContextualCueSurveyCategory::kUnknown);
  EXPECT_EQ(GetSurveyCategory(CueTargetType::kTestSource, "Test"),
            ContextualCueSurveyCategory::kUnknown);

  EXPECT_EQ(GetSurveyCujName("Indigo"), "TRY_ON_YOU");
  EXPECT_EQ(GetSurveyCujName("LEARNING"), "LEARNING");
  EXPECT_EQ(GetSurveyCujName("SHOPPING"), "SHOPPING");
  EXPECT_EQ(GetSurveyCujName("TRAVEL"), "TRAVEL");
}

TEST_F(ContextualCueingServiceV2Test, HatsDismissSurveyShownPrefs) {
  EXPECT_FALSE(prefs::HasDismissSurveyBeenShown(
      &pref_service_, ContextualCueSurveyCategory::kEducation));
  EXPECT_FALSE(prefs::HasDismissSurveyBeenShown(
      &pref_service_, ContextualCueSurveyCategory::kShopping));
  EXPECT_FALSE(prefs::HasDismissSurveyBeenShown(
      &pref_service_, ContextualCueSurveyCategory::kIndigo));
  EXPECT_FALSE(prefs::HasDismissSurveyBeenShown(
      &pref_service_, ContextualCueSurveyCategory::kTravel));

  prefs::SetDismissSurveyShown(&pref_service_,
                               ContextualCueSurveyCategory::kEducation);
  EXPECT_TRUE(prefs::HasDismissSurveyBeenShown(
      &pref_service_, ContextualCueSurveyCategory::kEducation));
  EXPECT_FALSE(prefs::HasDismissSurveyBeenShown(
      &pref_service_, ContextualCueSurveyCategory::kShopping));
  EXPECT_FALSE(prefs::HasDismissSurveyBeenShown(
      &pref_service_, ContextualCueSurveyCategory::kIndigo));
  EXPECT_FALSE(prefs::HasDismissSurveyBeenShown(
      &pref_service_, ContextualCueSurveyCategory::kTravel));

  prefs::SetDismissSurveyShown(&pref_service_,
                               ContextualCueSurveyCategory::kShopping);
  EXPECT_TRUE(prefs::HasDismissSurveyBeenShown(
      &pref_service_, ContextualCueSurveyCategory::kEducation));
  EXPECT_TRUE(prefs::HasDismissSurveyBeenShown(
      &pref_service_, ContextualCueSurveyCategory::kShopping));
  EXPECT_FALSE(prefs::HasDismissSurveyBeenShown(
      &pref_service_, ContextualCueSurveyCategory::kIndigo));
  EXPECT_FALSE(prefs::HasDismissSurveyBeenShown(
      &pref_service_, ContextualCueSurveyCategory::kTravel));

  prefs::SetDismissSurveyShown(&pref_service_,
                               ContextualCueSurveyCategory::kIndigo);
  EXPECT_TRUE(prefs::HasDismissSurveyBeenShown(
      &pref_service_, ContextualCueSurveyCategory::kEducation));
  EXPECT_TRUE(prefs::HasDismissSurveyBeenShown(
      &pref_service_, ContextualCueSurveyCategory::kShopping));
  EXPECT_TRUE(prefs::HasDismissSurveyBeenShown(
      &pref_service_, ContextualCueSurveyCategory::kIndigo));
  EXPECT_FALSE(prefs::HasDismissSurveyBeenShown(
      &pref_service_, ContextualCueSurveyCategory::kTravel));

  prefs::SetDismissSurveyShown(&pref_service_,
                               ContextualCueSurveyCategory::kTravel);
  EXPECT_TRUE(prefs::HasDismissSurveyBeenShown(
      &pref_service_, ContextualCueSurveyCategory::kEducation));
  EXPECT_TRUE(prefs::HasDismissSurveyBeenShown(
      &pref_service_, ContextualCueSurveyCategory::kShopping));
  EXPECT_TRUE(prefs::HasDismissSurveyBeenShown(
      &pref_service_, ContextualCueSurveyCategory::kIndigo));
  EXPECT_TRUE(prefs::HasDismissSurveyBeenShown(
      &pref_service_, ContextualCueSurveyCategory::kTravel));
  EXPECT_TRUE(pref_service_.GetBoolean(
      "contextual_cueing.hats.travel.dismiss_survey_shown"));
}

TEST_F(ContextualCueingServiceV2Test,
       TravelClassifierThresholdDefaultAndOverride) {
  EXPECT_DOUBLE_EQ(kTravelClassifierThreshold.Get(), 0.9);

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kContextualCueingV2,
      {{"ContextualCueingV2TravelClassifierThreshold", "0.75"}});
  EXPECT_DOUBLE_EQ(kTravelClassifierThreshold.Get(), 0.75);
}

}  // namespace
}  // namespace contextual_cueing
