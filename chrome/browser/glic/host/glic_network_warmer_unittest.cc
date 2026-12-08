// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/glic_network_warmer.h"

#include <memory>
#include <vector>

#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/glic_warming_checks.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/preloading/preloading_prefs.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/prefs/pref_service.h"
#include "content/public/test/browser_task_environment.h"
#include "net/base/mock_network_change_notifier.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace glic {
namespace {

class GlicNetworkWarmerTest : public testing::Test {
 protected:
  // Ensures ScopedFeatureList is initialized before BrowserTaskEnvironment
  // spawns thread pool workers and destroyed after they stop.
  struct ScopedFeatureInitializer {
    ScopedFeatureInitializer(
        const std::vector<base::test::FeatureRefAndParams>& enabled_features,
        const std::vector<base::test::FeatureRef>& disabled_features) {
      list.InitWithFeaturesAndParameters(enabled_features, disabled_features);
    }
    base::test::ScopedFeatureList list;
  };

  GlicNetworkWarmerTest()
      : GlicNetworkWarmerTest({{features::kGlic, {}},
                               {features::kGlicRollout, {}},
                               {features::kGlicNoWebview, {}},
                               {features::kGlicNetworkWarmup, {}}},
                              {}) {}

  GlicNetworkWarmerTest(
      const std::vector<base::test::FeatureRefAndParams>& enabled_features,
      const std::vector<base::test::FeatureRef>& disabled_features)
      : feature_list_(enabled_features, disabled_features),
        task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME),
        profile_manager_(TestingBrowserProcess::GetGlobal()) {}

  void SetUp() override {
    ASSERT_TRUE(profile_manager_.SetUp());
    profile_ = profile_manager_.CreateTestingProfile("test_profile");
    bypass_enablement_ = std::make_unique<
        GlicEnabling::ScopedBypassEnablementChecksForTesting>();
    mock_notifier_ = net::test::MockNetworkChangeNotifier::Create();
    mock_notifier_->SetConnectionType(
        net::NetworkChangeNotifier::CONNECTION_WIFI);
    mock_notifier_->SetConnectionCost(
        net::NetworkChangeNotifier::CONNECTION_COST_UNMETERED);
  }

  ScopedFeatureInitializer feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  TestingProfileManager profile_manager_;
  raw_ptr<TestingProfile> profile_ = nullptr;
  std::unique_ptr<GlicEnabling::ScopedBypassEnablementChecksForTesting>
      bypass_enablement_;
  std::unique_ptr<net::test::MockNetworkChangeNotifier> mock_notifier_;
};

class GlicNetworkWarmerFeatureDisabledTest : public GlicNetworkWarmerTest {
 protected:
  GlicNetworkWarmerFeatureDisabledTest()
      : GlicNetworkWarmerTest({{features::kGlic, {}},
                               {features::kGlicRollout, {}},
                               {features::kGlicNoWebview, {}}},
                              {features::kGlicNetworkWarmup}) {}
};

class GlicNetworkWarmerAllowCellularTest : public GlicNetworkWarmerTest {
 protected:
  GlicNetworkWarmerAllowCellularTest()
      : GlicNetworkWarmerTest(
            {{features::kGlic, {}},
             {features::kGlicRollout, {}},
             {features::kGlicNoWebview, {}},
             {features::kGlicNetworkWarmup,
              {{features::kGlicNetworkWarmupAllowCellularParam, "true"}}}},
            {}) {}
};

class GlicNetworkWarmerNonPositiveIntervalTest : public GlicNetworkWarmerTest {
 protected:
  GlicNetworkWarmerNonPositiveIntervalTest()
      : GlicNetworkWarmerTest(
            {{features::kGlic, {}},
             {features::kGlicRollout, {}},
             {features::kGlicNoWebview, {}},
             {features::kGlicNetworkWarmup,
              {{features::kGlicNetworkWarmupIntervalParam, "0s"}}}},
            {}) {}
};

TEST_F(GlicNetworkWarmerFeatureDisabledTest,
       ShouldWarmForProfile_FeatureDisabled) {
  EXPECT_FALSE(GlicNetworkWarmupController(profile_).ShouldWarm());
}

TEST_F(GlicNetworkWarmerTest, ShouldWarmForProfile_RequiresReadyAndConsented) {
  // Without ScopedBypassEnablementChecksForTesting, a default TestingProfile
  // is signed out and unconsented, so warmup must be skipped.
  bypass_enablement_.reset();
  EXPECT_FALSE(GlicNetworkWarmupController(profile_).ShouldWarm());
}

TEST_F(GlicNetworkWarmerTest,
       ShouldWarmForProfile_RespectsPreloadPagesSetting) {
  GlicNetworkWarmupController controller(profile_);
  EXPECT_TRUE(controller.ShouldWarm());

  prefetch::SetPreloadPagesState(profile_->GetPrefs(),
                                 prefetch::PreloadPagesState::kNoPreloading);
  EXPECT_FALSE(controller.ShouldWarm());

  prefetch::SetPreloadPagesState(
      profile_->GetPrefs(), prefetch::PreloadPagesState::kStandardPreloading);
  EXPECT_TRUE(controller.ShouldWarm());
}

TEST_F(GlicNetworkWarmerTest, ShouldWarmForProfile_RespectsDailyInterval) {
  GlicNetworkWarmupController controller(profile_);

  // Initially never warmed: should warm immediately.
  EXPECT_TRUE(controller.ShouldWarm());
  EXPECT_EQ(controller.GetDelayUntilNextWarmup(), base::TimeDelta());

  // Record a warmup now.
  profile_->GetPrefs()->SetTime(prefs::kGlicLastNetworkWarmupTime,
                                base::Time::Now());
  EXPECT_FALSE(controller.ShouldWarm());
  EXPECT_EQ(controller.GetDelayUntilNextWarmup(), base::Days(1));

  // Advance 12 hours: still within the 24-hour interval.
  task_environment_.FastForwardBy(base::Hours(12));
  EXPECT_FALSE(controller.ShouldWarm());
  EXPECT_EQ(controller.GetDelayUntilNextWarmup(), base::Hours(12));

  // Advance another 12 hours (total 24h): now due for warmup again.
  task_environment_.FastForwardBy(base::Hours(12));
  EXPECT_TRUE(controller.ShouldWarm());
  EXPECT_EQ(controller.GetDelayUntilNextWarmup(), base::TimeDelta());
}

TEST_F(GlicNetworkWarmerNonPositiveIntervalTest, ClampsIntervalToMinimum) {
  GlicNetworkWarmupController controller(profile_);
  profile_->GetPrefs()->SetTime(prefs::kGlicLastNetworkWarmupTime,
                                base::Time::Now());

  EXPECT_FALSE(controller.ShouldWarm());
  EXPECT_EQ(controller.GetDelayUntilNextWarmup(),
            GlicNetworkWarmupController::kMinWarmupInterval);
}

TEST_F(GlicNetworkWarmerTest,
       ShouldWarmForProfile_SkipsCellularAndMeteredByDefault) {
  GlicNetworkWarmupController controller(profile_);

  // NetworkChangeNotifier::IsOffline() is not reliable across platforms, so
  // CONNECTION_NONE does not block warmup; the fetch itself fails fast if
  // truly offline.
  mock_notifier_->SetConnectionType(
      net::NetworkChangeNotifier::CONNECTION_NONE);
  EXPECT_TRUE(controller.IsNetworkSuitableForWarming());
  EXPECT_TRUE(controller.ShouldWarm());

  mock_notifier_->SetConnectionType(net::NetworkChangeNotifier::CONNECTION_4G);
  EXPECT_FALSE(controller.IsNetworkSuitableForWarming());
  EXPECT_FALSE(controller.ShouldWarm());

  mock_notifier_->SetConnectionType(
      net::NetworkChangeNotifier::CONNECTION_WIFI);
  mock_notifier_->SetConnectionCost(
      net::NetworkChangeNotifier::CONNECTION_COST_METERED);
  EXPECT_FALSE(controller.IsNetworkSuitableForWarming());
  EXPECT_FALSE(controller.ShouldWarm());

  mock_notifier_->SetConnectionCost(
      net::NetworkChangeNotifier::CONNECTION_COST_UNMETERED);
  EXPECT_TRUE(controller.IsNetworkSuitableForWarming());
  EXPECT_TRUE(controller.ShouldWarm());
}

TEST_F(GlicNetworkWarmerAllowCellularTest,
       ShouldWarmForProfile_AllowsCellularWhenConfigured) {
  mock_notifier_->SetConnectionType(net::NetworkChangeNotifier::CONNECTION_4G);
  GlicNetworkWarmupController controller(profile_);
  EXPECT_TRUE(controller.IsNetworkSuitableForWarming());
  EXPECT_TRUE(controller.ShouldWarm());
}

TEST_F(GlicNetworkWarmerTest,
       ScheduleStartupWarmup_DoesNotEmitWarmingSchedulerHistograms) {
  base::HistogramTester histograms;
  GlicNetworkWarmupController controller(profile_);
  controller.ScheduleStartupWarmup();
  histograms.ExpectTotalCount("Glic.WarmingScheduler.SchedulingMethod", 0);
  histograms.ExpectTotalCount("Glic.WarmingScheduler.TimeToIdle", 0);
}

TEST_F(GlicNetworkWarmerTest, FutureLastWarmupTimestampIsDueImmediately) {
  GlicNetworkWarmupController controller(profile_);
  profile_->GetPrefs()->SetTime(prefs::kGlicLastNetworkWarmupTime,
                                base::Time::Now() + base::Days(365));

  EXPECT_EQ(controller.GetDelayUntilNextWarmup(), base::TimeDelta());
  EXPECT_TRUE(controller.ShouldWarm());
}

TEST_F(GlicNetworkWarmerTest,
       IneligibleProfileDoesNotAttachConnectionObserverOnCellular) {
  bypass_enablement_.reset();
  mock_notifier_->SetConnectionType(net::NetworkChangeNotifier::CONNECTION_4G);

  GlicNetworkWarmupController controller(profile_);
  controller.MaybeStartWarmup();
  EXPECT_FALSE(controller.HasConnectionObserverForTesting());
}

TEST_F(GlicNetworkWarmerTest, ShouldWarmForProfile_RequiresPinnedToTabstrip) {
  GlicNetworkWarmupController controller(profile_);
  EXPECT_TRUE(controller.ShouldWarm());

  profile_->GetPrefs()->SetBoolean(prefs::kGlicPinnedToTabstrip, false);
  EXPECT_FALSE(controller.ShouldWarm());

  profile_->GetPrefs()->SetBoolean(prefs::kGlicPinnedToTabstrip, true);
  EXPECT_TRUE(controller.ShouldWarm());
}

TEST_F(GlicNetworkWarmerTest,
       ShouldWarmForProfile_RespectsPrewarmingEnabledForTesting) {
  GlicNetworkWarmupController controller(profile_);
  EXPECT_TRUE(controller.ShouldWarm());

  SetPrewarmingEnabledForTesting(false);
  EXPECT_FALSE(controller.ShouldWarm());

  SetPrewarmingEnabledForTesting(true);
  EXPECT_TRUE(controller.ShouldWarm());
}

TEST_F(GlicNetworkWarmerTest, ConsumerProviderSpecSupportsNetworkWarmup) {
  EXPECT_TRUE(
      GetGlicProviderSpec(profile_).GetNetworkWarmupFeatureParams().enabled);
}

}  // namespace
}  // namespace glic
