// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/glic_web_contents_warming_pool.h"

#include "base/memory_coordinator/utils.h"
#include "base/notreached.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/glic/glic_warming_checks.h"
#include "chrome/browser/glic/host/guest_util.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/test_support/fake_web_contents_manager.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/testing_profile.h"
#include "components/performance_manager/scenario_api/performance_scenario_test_support.h"
#include "components/performance_manager/scenario_api/performance_scenarios.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_web_contents_factory.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_MAC)
#include "base/mac/mac_util.h"
#endif

namespace glic {

class TestGlicWebContentsWarmingPool : public GlicWebContentsWarmingPool {
 public:
  TestGlicWebContentsWarmingPool(Profile* profile,
                                 GlicEnabling* enabling,
                                 content::TestWebContentsFactory* factory)
      : GlicWebContentsWarmingPool(profile, enabling), factory_(factory) {}

 private:
  std::unique_ptr<GlicWebContentsManager> CreateContainer() override {
    return std::make_unique<FakeWebContentsManager>(
        factory_->CreateWebContents(profile()));
  }

  raw_ptr<content::TestWebContentsFactory> factory_;
};

class GlicWebContentsWarmingPoolTest : public testing::Test {
 public:
  GlicWebContentsWarmingPoolTest()
      : task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

 protected:
  using WarmingPoolStatus = GlicWebContentsWarmingPool::WarmingPoolStatus;
  using ReloadAfterExpiryStatus =
      GlicWebContentsWarmingPool::ReloadAfterExpiryStatus;
  using MemoryPressureRecoveryStatus =
      GlicWebContentsWarmingPool::MemoryPressureRecoveryStatus;
  using WarmedContainerFate = GlicWebContentsWarmingPool::WarmedContainerFate;

  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
  std::unique_ptr<GlicEnabling> enabling_ =
      GlicEnabling::CreateForTesting(&profile_, nullptr);
  content::TestWebContentsFactory web_contents_factory_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_F(GlicWebContentsWarmingPoolTest, MaybeStartWarming) {
  base::HistogramTester histogram_tester;
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());

  ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());
  histogram_tester.ExpectUniqueSample(
      "Glic.WarmingPool.ContainerCreationReason",
      GlicWebContentsWarmingPool::ContainerCreationReason::kInitialColdWarming,
      1);
  histogram_tester.ExpectUniqueSample(
      "Glic.Consumer.WarmingPool.ContainerCreationReason",
      GlicWebContentsWarmingPool::ContainerCreationReason::kInitialColdWarming,
      1);
  histogram_tester.ExpectTotalCount(
      "Glic.Enterprise.WarmingPool.ContainerCreationReason", 0);
}

TEST_F(GlicWebContentsWarmingPoolTest, TakeContainerCreatesContainer) {
  base::HistogramTester histogram_tester;
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());

  std::unique_ptr<GlicWebContentsManager> container =
      warming_pool.TakeContainer();
  EXPECT_TRUE(container);
  histogram_tester.ExpectUniqueSample("Glic.WarmingPool.HitStatus",
                                      WarmingPoolStatus::kCold, 1);
  histogram_tester.ExpectUniqueSample("Glic.Consumer.WarmingPool.HitStatus",
                                      WarmingPoolStatus::kCold, 1);
  histogram_tester.ExpectTotalCount("Glic.Enterprise.WarmingPool.HitStatus", 0);
  histogram_tester.ExpectUniqueSample(
      "Glic.WarmingPool.ContainerCreationReason",
      GlicWebContentsWarmingPool::ContainerCreationReason::
          kUserTriggeredColdStart,
      1);
  histogram_tester.ExpectUniqueSample(
      "Glic.Consumer.WarmingPool.ContainerCreationReason",
      GlicWebContentsWarmingPool::ContainerCreationReason::
          kUserTriggeredColdStart,
      1);
  histogram_tester.ExpectTotalCount(
      "Glic.Enterprise.WarmingPool.ContainerCreationReason", 0);
}

TEST_F(GlicWebContentsWarmingPoolTest, TakeContainerUsesPreloadedContainer) {
  base::HistogramTester histogram_tester;
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());

  std::unique_ptr<GlicWebContentsManager> container =
      warming_pool.TakeContainer();
  EXPECT_TRUE(container);
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());
  histogram_tester.ExpectUniqueSample("Glic.WarmingPool.HitStatus",
                                      WarmingPoolStatus::kHit, 1);
  histogram_tester.ExpectUniqueSample("Glic.Consumer.WarmingPool.HitStatus",
                                      WarmingPoolStatus::kHit, 1);
  histogram_tester.ExpectTotalCount("Glic.Enterprise.WarmingPool.HitStatus", 0);
  histogram_tester.ExpectTotalCount("Glic.WarmingPool.TimeSinceCreatedAtHit",
                                    1);
  histogram_tester.ExpectTotalCount(
      "Glic.Consumer.WarmingPool.TimeSinceCreatedAtHit", 1);
  histogram_tester.ExpectTotalCount(
      "Glic.Enterprise.WarmingPool.TimeSinceCreatedAtHit", 0);
}

TEST_F(GlicWebContentsWarmingPoolTest, TakeContainerTriggersDelayedWarming) {
  base::HistogramTester histogram_tester;
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  EXPECT_TRUE(warming_pool.TakeContainer());

  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());
  task_environment_.FastForwardBy(features::kGlicWebContentsWarmingDelay.Get() -
                                  base::Seconds(1));
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());
  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());
  histogram_tester.ExpectBucketCount(
      "Glic.WarmingPool.ContainerCreationReason",
      GlicWebContentsWarmingPool::ContainerCreationReason::kRefill, 1);
  histogram_tester.ExpectBucketCount(
      "Glic.Consumer.WarmingPool.ContainerCreationReason",
      GlicWebContentsWarmingPool::ContainerCreationReason::kRefill, 1);
  histogram_tester.ExpectTotalCount(
      "Glic.Enterprise.WarmingPool.ContainerCreationReason", 0);
}

TEST_F(GlicWebContentsWarmingPoolTest, TakeContainerRecordsExpiredStatus) {
#if BUILDFLAG(IS_MAC)
  // TODO(crbug.com/434660312): Re-enable on macOS 26 once issues with
  // unexpected test timeout failures are resolved.
  if (base::mac::MacOSMajorVersion() == 26) {
    GTEST_SKIP() << "Disabled on macOS Tahoe.";
  }
#endif
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndDisableFeature(kGlicReloadWebContentsAfterExpiry);

  base::HistogramTester histogram_tester;
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());

  // Let the container expire.
  task_environment_.FastForwardBy(
      features::kGlicWebContentsWarmingPoolExpiryDelay.Get());
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());

  EXPECT_TRUE(warming_pool.TakeContainer());
  histogram_tester.ExpectUniqueSample("Glic.WarmingPool.HitStatus",
                                      WarmingPoolStatus::kExpired, 1);
  histogram_tester.ExpectUniqueSample("Glic.Consumer.WarmingPool.HitStatus",
                                      WarmingPoolStatus::kExpired, 1);
  histogram_tester.ExpectTotalCount("Glic.Enterprise.WarmingPool.HitStatus", 0);
  histogram_tester.ExpectUniqueSample(
      "Glic.WarmingPool.ReloadAfterExpiry",
      ReloadAfterExpiryStatus::kNotReloadedFeatureDisabled, 1);
  histogram_tester.ExpectUniqueSample(
      "Glic.Consumer.WarmingPool.ReloadAfterExpiry",
      ReloadAfterExpiryStatus::kNotReloadedFeatureDisabled, 1);
  histogram_tester.ExpectTotalCount(
      "Glic.Enterprise.WarmingPool.ReloadAfterExpiry", 0);
}

TEST_F(GlicWebContentsWarmingPoolTest, TakeContainerReloadsAfterExpiry) {
#if BUILDFLAG(IS_MAC)
  // TODO(crbug.com/434660312): Re-enable on macOS 26 once issues with
  // unexpected test timeout failures are resolved.
  if (base::mac::MacOSMajorVersion() == 26) {
    GTEST_SKIP() << "Disabled on macOS Tahoe.";
  }
#endif
  base::HistogramTester histogram_tester;
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());

  // Let the container expire.
  task_environment_.FastForwardBy(
      features::kGlicWebContentsWarmingPoolExpiryDelay.Get());

  // With the feature enabled (default), it should have reloaded.
  EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());

  std::unique_ptr<GlicWebContentsManager> container =
      warming_pool.TakeContainer();
  EXPECT_TRUE(container);

  // HitStatus should be kHit because it was reloaded, not Cold or Expired.
  histogram_tester.ExpectUniqueSample("Glic.WarmingPool.HitStatus",
                                      WarmingPoolStatus::kHit, 1);
  histogram_tester.ExpectUniqueSample("Glic.Consumer.WarmingPool.HitStatus",
                                      WarmingPoolStatus::kHit, 1);
  histogram_tester.ExpectTotalCount("Glic.Enterprise.WarmingPool.HitStatus", 0);
  histogram_tester.ExpectUniqueSample("Glic.WarmingPool.ReloadAfterExpiry",
                                      ReloadAfterExpiryStatus::kReloaded, 1);
  histogram_tester.ExpectUniqueSample(
      "Glic.Consumer.WarmingPool.ReloadAfterExpiry",
      ReloadAfterExpiryStatus::kReloaded, 1);
  histogram_tester.ExpectTotalCount(
      "Glic.Enterprise.WarmingPool.ReloadAfterExpiry", 0);
}

TEST_F(GlicWebContentsWarmingPoolTest, TakeContainerLimitsReloadCount) {
#if BUILDFLAG(IS_MAC)
  // TODO(crbug.com/434660312): Re-enable on macOS 26 once issues with
  // unexpected test timeout failures are resolved.
  if (base::mac::MacOSMajorVersion() == 26) {
    GTEST_SKIP() << "Disabled on macOS Tahoe.";
  }
#endif
  base::HistogramTester histogram_tester;
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());

  // Default limit is 4. Fast forward 4 times to use up all reloads.
  for (int i = 0; i < 4; ++i) {
    task_environment_.FastForwardBy(
        features::kGlicWebContentsWarmingPoolExpiryDelay.Get());
    EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());
  }

  // 5th expiry should exceed the limit.
  task_environment_.FastForwardBy(
      features::kGlicWebContentsWarmingPoolExpiryDelay.Get());
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());

  histogram_tester.ExpectBucketCount("Glic.WarmingPool.ReloadAfterExpiry",
                                     ReloadAfterExpiryStatus::kReloaded, 4);
  histogram_tester.ExpectBucketCount(
      "Glic.Consumer.WarmingPool.ReloadAfterExpiry",
      ReloadAfterExpiryStatus::kReloaded, 4);
  histogram_tester.ExpectTotalCount(
      "Glic.Enterprise.WarmingPool.ReloadAfterExpiry", 0);
  histogram_tester.ExpectBucketCount(
      "Glic.WarmingPool.ReloadAfterExpiry",
      ReloadAfterExpiryStatus::kNotReloadedLimitReached, 1);
  histogram_tester.ExpectBucketCount(
      "Glic.Consumer.WarmingPool.ReloadAfterExpiry",
      ReloadAfterExpiryStatus::kNotReloadedLimitReached, 1);
  histogram_tester.ExpectTotalCount(
      "Glic.Enterprise.WarmingPool.ReloadAfterExpiry", 0);
  histogram_tester.ExpectBucketCount(
      "Glic.WarmingPool.ContainerCreationReason",
      GlicWebContentsWarmingPool::ContainerCreationReason::kReloadAfterExpiry,
      4);
  histogram_tester.ExpectBucketCount(
      "Glic.Consumer.WarmingPool.ContainerCreationReason",
      GlicWebContentsWarmingPool::ContainerCreationReason::kReloadAfterExpiry,
      4);
  histogram_tester.ExpectTotalCount(
      "Glic.Enterprise.WarmingPool.ContainerCreationReason", 0);
}

TEST_F(GlicWebContentsWarmingPoolTest, TakeContainerReplacesCrashedContainer) {
  base::HistogramTester histogram_tester;
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  auto* container = warming_pool.GetWarmedContainerForTesting();
  ASSERT_TRUE(container);
  content::WebContents* contents = container->active_web_contents();
  ASSERT_TRUE(contents);

  // Crash the container.
  content::WebContentsTester::For(contents)->SetIsCrashed(
      base::TERMINATION_STATUS_PROCESS_CRASHED, 0);
  ASSERT_TRUE(contents->IsCrashed());

  std::unique_ptr<GlicWebContentsManager> taken = warming_pool.TakeContainer();
  EXPECT_TRUE(taken);
  EXPECT_NE(contents, taken->active_web_contents());
  EXPECT_FALSE(taken->active_web_contents()->IsCrashed());
  histogram_tester.ExpectUniqueSample("Glic.WarmingPool.HitStatus",
                                      WarmingPoolStatus::kCrashed, 1);
  histogram_tester.ExpectUniqueSample("Glic.Consumer.WarmingPool.HitStatus",
                                      WarmingPoolStatus::kCrashed, 1);
  histogram_tester.ExpectTotalCount("Glic.Enterprise.WarmingPool.HitStatus", 0);
  histogram_tester.ExpectUniqueSample("Glic.WarmingPool.WarmedContainerFate",
                                      WarmedContainerFate::kCrashed, 1);
  histogram_tester.ExpectUniqueSample(
      "Glic.Consumer.WarmingPool.WarmedContainerFate",
      WarmedContainerFate::kCrashed, 1);
  histogram_tester.ExpectTotalCount(
      "Glic.Enterprise.WarmingPool.WarmedContainerFate", 0);
}

TEST_F(GlicWebContentsWarmingPoolTest, TakeContainerReplacesErroredContainer) {
  base::HistogramTester histogram_tester;
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  auto* container = static_cast<FakeWebContentsManager*>(
      warming_pool.GetWarmedContainerForTesting());
  ASSERT_TRUE(container);
  content::WebContents* contents = container->active_web_contents();
  ASSERT_TRUE(contents);

  // Set the container to an error state.
  container->set_should_reload_on_show(true);
  ASSERT_TRUE(container->ShouldReloadOnShow());

  std::unique_ptr<GlicWebContentsManager> taken = warming_pool.TakeContainer();
  EXPECT_TRUE(taken);
  EXPECT_NE(contents, taken->active_web_contents());
  EXPECT_FALSE(taken->ShouldReloadOnShow());
  histogram_tester.ExpectUniqueSample("Glic.WarmingPool.HitStatus",
                                      WarmingPoolStatus::kLoadError, 1);
  histogram_tester.ExpectUniqueSample("Glic.Consumer.WarmingPool.HitStatus",
                                      WarmingPoolStatus::kLoadError, 1);
  histogram_tester.ExpectTotalCount("Glic.Enterprise.WarmingPool.HitStatus", 0);
  histogram_tester.ExpectUniqueSample("Glic.WarmingPool.WarmedContainerFate",
                                      WarmedContainerFate::kLoadError, 1);
  histogram_tester.ExpectUniqueSample(
      "Glic.Consumer.WarmingPool.WarmedContainerFate",
      WarmedContainerFate::kLoadError, 1);
  histogram_tester.ExpectTotalCount(
      "Glic.Enterprise.WarmingPool.WarmedContainerFate", 0);
}

TEST_F(GlicWebContentsWarmingPoolTest,
       DiscardFailedContainerImmediatelyOnCrash) {
  base::HistogramTester histogram_tester;
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  auto* container = static_cast<FakeWebContentsManager*>(
      warming_pool.GetWarmedContainerForTesting());

  // Crash the container and notify the warming pool.
  content::WebContentsTester::For(container->active_web_contents())
      ->SetIsCrashed(base::TERMINATION_STATUS_PROCESS_CRASHED, 0);
  container->TriggerErrorCallback();

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !warming_pool.HasWarmedContainerForTesting(); }));
  histogram_tester.ExpectUniqueSample("Glic.WarmingPool.WarmedContainerFate",
                                      WarmedContainerFate::kCrashed, 1);
  histogram_tester.ExpectUniqueSample(
      "Glic.Consumer.WarmingPool.WarmedContainerFate",
      WarmedContainerFate::kCrashed, 1);
  histogram_tester.ExpectTotalCount(
      "Glic.Enterprise.WarmingPool.WarmedContainerFate", 0);

  // A subsequent non-critical memory pressure update must not trigger backfill
  // because should_warm_when_memory_allows_ was cleared.
  warming_pool.OnUpdateMemoryLimit(base::kNoMemoryPressureThreshold);
  EXPECT_FALSE(warming_pool.GetDelayTimerForTesting().IsRunning());

  warming_pool.TakeContainer();
  histogram_tester.ExpectUniqueSample("Glic.WarmingPool.HitStatus",
                                      WarmingPoolStatus::kCrashed, 1);
  histogram_tester.ExpectUniqueSample("Glic.Consumer.WarmingPool.HitStatus",
                                      WarmingPoolStatus::kCrashed, 1);
  histogram_tester.ExpectTotalCount("Glic.Enterprise.WarmingPool.HitStatus", 0);
}

TEST_F(GlicWebContentsWarmingPoolTest,
       DiscardFailedContainerImmediatelyOnLoadError) {
  base::HistogramTester histogram_tester;
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  auto* container = static_cast<FakeWebContentsManager*>(
      warming_pool.GetWarmedContainerForTesting());

  // Set the container to a reloadable error state and notify the warming pool.
  container->set_should_reload_on_show(true);
  container->TriggerErrorCallback();

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !warming_pool.HasWarmedContainerForTesting(); }));
  histogram_tester.ExpectUniqueSample("Glic.WarmingPool.WarmedContainerFate",
                                      WarmedContainerFate::kLoadError, 1);
  histogram_tester.ExpectUniqueSample(
      "Glic.Consumer.WarmingPool.WarmedContainerFate",
      WarmedContainerFate::kLoadError, 1);
  histogram_tester.ExpectTotalCount(
      "Glic.Enterprise.WarmingPool.WarmedContainerFate", 0);

  // A subsequent non-critical memory pressure update must not trigger backfill.
  warming_pool.OnUpdateMemoryLimit(base::kNoMemoryPressureThreshold);
  EXPECT_FALSE(warming_pool.GetDelayTimerForTesting().IsRunning());

  warming_pool.TakeContainer();
  histogram_tester.ExpectUniqueSample("Glic.WarmingPool.HitStatus",
                                      WarmingPoolStatus::kLoadError, 1);
  histogram_tester.ExpectUniqueSample("Glic.Consumer.WarmingPool.HitStatus",
                                      WarmingPoolStatus::kLoadError, 1);
  histogram_tester.ExpectTotalCount("Glic.Enterprise.WarmingPool.HitStatus", 0);
}

TEST_F(GlicWebContentsWarmingPoolTest, WarmingDelayTooLongAndNotScheduled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kGlicWebContentsWarming,
      {{"glic-web-contents-warming-delay", "8d"}});

  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  EXPECT_TRUE(warming_pool.TakeContainer());
  EXPECT_FALSE(warming_pool.GetDelayTimerForTesting().IsRunning());
}

TEST_F(GlicWebContentsWarmingPoolTest, TakeContainerBeforeWarmingComplete) {
  base::HistogramTester histogram_tester;
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  EXPECT_TRUE(warming_pool.TakeContainer());
  histogram_tester.ExpectUniqueSample("Glic.WarmingPool.HitStatus",
                                      WarmingPoolStatus::kCold, 1);
  histogram_tester.ExpectUniqueSample("Glic.Consumer.WarmingPool.HitStatus",
                                      WarmingPoolStatus::kCold, 1);
  histogram_tester.ExpectTotalCount("Glic.Enterprise.WarmingPool.HitStatus", 0);

  // Call it again quickly while the backfill delay timer is running.
  EXPECT_TRUE(warming_pool.TakeContainer());
  histogram_tester.ExpectBucketCount("Glic.WarmingPool.HitStatus",
                                     WarmingPoolStatus::kCold, 1);
  histogram_tester.ExpectBucketCount("Glic.Consumer.WarmingPool.HitStatus",
                                     WarmingPoolStatus::kCold, 1);
  histogram_tester.ExpectTotalCount("Glic.Enterprise.WarmingPool.HitStatus", 0);
  histogram_tester.ExpectBucketCount("Glic.WarmingPool.HitStatus",
                                     WarmingPoolStatus::kPendingBackfill, 1);
  histogram_tester.ExpectBucketCount("Glic.Consumer.WarmingPool.HitStatus",
                                     WarmingPoolStatus::kPendingBackfill, 1);
  histogram_tester.ExpectTotalCount("Glic.Enterprise.WarmingPool.HitStatus", 0);
  histogram_tester.ExpectTotalCount("Glic.WarmingPool.TimeSinceCreatedAtMiss",
                                    0);
  histogram_tester.ExpectTotalCount(
      "Glic.Consumer.WarmingPool.TimeSinceCreatedAtMiss", 0);
  histogram_tester.ExpectTotalCount(
      "Glic.Enterprise.WarmingPool.TimeSinceCreatedAtMiss", 0);

  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());
  task_environment_.FastForwardBy(features::kGlicWebContentsWarmingDelay.Get() -
                                  base::Seconds(1));
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());
  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());
}

TEST_F(GlicWebContentsWarmingPoolTest,
       TakeContainerRecordsPendingBackfillAfterMemoryPressureRelieved) {
  base::HistogramTester histogram_tester;
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());

  // Trigger critical memory pressure to clear the container.
  warming_pool.OnUpdateMemoryLimit(base::kCriticalMemoryPressureThreshold);
  warming_pool.OnReleaseMemory();
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());

  // Relieve memory pressure. Since the pool was active, it schedules a delayed
  // backfill.
  warming_pool.OnUpdateMemoryLimit(base::kNoMemoryPressureThreshold);
  EXPECT_TRUE(warming_pool.GetDelayTimerForTesting().IsRunning());

  // Taking container while the backfill timer is running records
  // kPendingBackfill.
  EXPECT_TRUE(warming_pool.TakeContainer());
  histogram_tester.ExpectUniqueSample("Glic.WarmingPool.HitStatus",
                                      WarmingPoolStatus::kPendingBackfill, 1);
  histogram_tester.ExpectUniqueSample("Glic.Consumer.WarmingPool.HitStatus",
                                      WarmingPoolStatus::kPendingBackfill, 1);
  histogram_tester.ExpectTotalCount("Glic.Enterprise.WarmingPool.HitStatus", 0);
}

TEST_F(GlicWebContentsWarmingPoolTest, Shutdown) {
  base::HistogramTester histogram_tester;
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());

  warming_pool.Shutdown();
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());

  histogram_tester.ExpectUniqueSample(
      "Glic.WarmingPool.WarmedContainerFate",
      WarmedContainerFate::kDeletedOnChromeClosed, 1);
  histogram_tester.ExpectUniqueSample(
      "Glic.Consumer.WarmingPool.WarmedContainerFate",
      WarmedContainerFate::kDeletedOnChromeClosed, 1);
  histogram_tester.ExpectTotalCount(
      "Glic.Enterprise.WarmingPool.WarmedContainerFate", 0);
}

TEST_F(GlicWebContentsWarmingPoolTest, WarmedContainerFate_Used) {
  base::HistogramTester histogram_tester;
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));

  std::unique_ptr<GlicWebContentsManager> container =
      warming_pool.TakeContainer();

  histogram_tester.ExpectUniqueSample("Glic.WarmingPool.WarmedContainerFate",
                                      WarmedContainerFate::kUsed, 1);
  histogram_tester.ExpectUniqueSample(
      "Glic.Consumer.WarmingPool.WarmedContainerFate",
      WarmedContainerFate::kUsed, 1);
  histogram_tester.ExpectTotalCount(
      "Glic.Enterprise.WarmingPool.WarmedContainerFate", 0);
}

TEST_F(GlicWebContentsWarmingPoolTest, WarmedContainerFate_Expired) {
#if BUILDFLAG(IS_MAC)
  // TODO(crbug.com/434660312): Re-enable on macOS 26 once issues with
  // unexpected test timeout failures are resolved.
  if (base::mac::MacOSMajorVersion() == 26) {
    GTEST_SKIP() << "Disabled on macOS Tahoe.";
  }
#endif
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndDisableFeature(kGlicReloadWebContentsAfterExpiry);

  base::HistogramTester histogram_tester;
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));

  // Let it expire.
  task_environment_.FastForwardBy(
      features::kGlicWebContentsWarmingPoolExpiryDelay.Get());

  histogram_tester.ExpectUniqueSample("Glic.WarmingPool.WarmedContainerFate",
                                      WarmedContainerFate::kExpired, 1);
  histogram_tester.ExpectUniqueSample(
      "Glic.Consumer.WarmingPool.WarmedContainerFate",
      WarmedContainerFate::kExpired, 1);
  histogram_tester.ExpectTotalCount(
      "Glic.Enterprise.WarmingPool.WarmedContainerFate", 0);
}

TEST_F(GlicWebContentsWarmingPoolTest, WarmedContainerFate_Crashed) {
  base::HistogramTester histogram_tester;
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  auto* container = warming_pool.GetWarmedContainerForTesting();
  ASSERT_TRUE(container);
  content::WebContents* contents = container->active_web_contents();
  ASSERT_TRUE(contents);

  // Crash the container.
  content::WebContentsTester::For(contents)->SetIsCrashed(
      base::TERMINATION_STATUS_PROCESS_CRASHED, 0);
  ASSERT_TRUE(contents->IsCrashed());

  // Trigger a check that replaces it.
  warming_pool.TakeContainer();

  histogram_tester.ExpectUniqueSample("Glic.WarmingPool.WarmedContainerFate",
                                      WarmedContainerFate::kCrashed, 1);
  histogram_tester.ExpectUniqueSample(
      "Glic.Consumer.WarmingPool.WarmedContainerFate",
      WarmedContainerFate::kCrashed, 1);
  histogram_tester.ExpectTotalCount(
      "Glic.Enterprise.WarmingPool.WarmedContainerFate", 0);
}

TEST_F(GlicWebContentsWarmingPoolTest, ShutdownClearsContainer) {
  base::HistogramTester histogram_tester;
  {
    TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                                &web_contents_factory_);
    ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
    // warming_pool goes out of scope here and is destroyed.
  }

  histogram_tester.ExpectUniqueSample(
      "Glic.WarmingPool.WarmedContainerFate",
      WarmedContainerFate::kDeletedOnChromeClosed, 1);
  histogram_tester.ExpectUniqueSample(
      "Glic.Consumer.WarmingPool.WarmedContainerFate",
      WarmedContainerFate::kDeletedOnChromeClosed, 1);
  histogram_tester.ExpectTotalCount(
      "Glic.Enterprise.WarmingPool.WarmedContainerFate", 0);
}

TEST_F(GlicWebContentsWarmingPoolTest,
       OnMemoryPressureDoesNotRefillWithoutCritical) {
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());

  // Receiving non-critical memory pressure without previously being under
  // critical pressure should NOT trigger a delayed refill.
  warming_pool.OnUpdateMemoryLimit(base::kModerateMemoryPressureThreshold);
  EXPECT_FALSE(warming_pool.GetDelayTimerForTesting().IsRunning());

  warming_pool.OnUpdateMemoryLimit(base::kNoMemoryPressureThreshold);
  EXPECT_FALSE(warming_pool.GetDelayTimerForTesting().IsRunning());
}

TEST_F(GlicWebContentsWarmingPoolTest,
       OnMemoryPressureDoesNotRefillIfInitialWarmingNeverAttempted) {
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());

  // Receiving critical memory pressure at startup without ever having called
  // initial warming should not trigger a delayed refill when pressure subsides.
  warming_pool.OnUpdateMemoryLimit(base::kCriticalMemoryPressureThreshold);
  warming_pool.OnReleaseMemory();
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());

  warming_pool.OnUpdateMemoryLimit(base::kNoMemoryPressureThreshold);
  EXPECT_FALSE(warming_pool.GetDelayTimerForTesting().IsRunning());

  // Attempting initial warming while under critical pressure records the
  // attempt even though container creation is blocked.
  warming_pool.OnUpdateMemoryLimit(base::kCriticalMemoryPressureThreshold);
  warming_pool.OnReleaseMemory();
  EXPECT_FALSE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());

  // Now when memory pressure drops, the delayed refill timer should start.
  warming_pool.OnUpdateMemoryLimit(base::kNoMemoryPressureThreshold);
  EXPECT_TRUE(warming_pool.GetDelayTimerForTesting().IsRunning());
}

TEST_F(GlicWebContentsWarmingPoolTest,
       OnMemoryPressureDoesNotRefillIfShutDownPriorToMemoryPressure) {
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());

  // Explicitly shut down the container prior to any memory pressure.
  warming_pool.Shutdown();
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());

  // Receiving critical memory pressure when already shut down should not
  // schedule a refill when memory pressure subsides.
  warming_pool.OnUpdateMemoryLimit(base::kCriticalMemoryPressureThreshold);
  warming_pool.OnReleaseMemory();
  warming_pool.OnUpdateMemoryLimit(base::kNoMemoryPressureThreshold);
  EXPECT_FALSE(warming_pool.GetDelayTimerForTesting().IsRunning());
}

TEST_F(GlicWebContentsWarmingPoolTest,
       TakeContainerUnderCriticalMemoryPressure) {
  base::HistogramTester histogram_tester;
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());

  warming_pool.OnUpdateMemoryLimit(base::kCriticalMemoryPressureThreshold);
  warming_pool.OnReleaseMemory();
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());
  histogram_tester.ExpectUniqueSample(
      "Glic.WarmingPool.WarmedContainerFate",
      WarmedContainerFate::kDeletedOnMemoryPressure, 1);
  histogram_tester.ExpectUniqueSample(
      "Glic.Consumer.WarmingPool.WarmedContainerFate",
      WarmedContainerFate::kDeletedOnMemoryPressure, 1);
  histogram_tester.ExpectTotalCount(
      "Glic.Enterprise.WarmingPool.WarmedContainerFate", 0);

  // TakeContainer() should still create and return a container synchronously
  // so UI launch doesn't fail, but should NOT schedule a background refill.
  ASSERT_TRUE(warming_pool.TakeContainer());
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());
  EXPECT_FALSE(warming_pool.GetDelayTimerForTesting().IsRunning());
  histogram_tester.ExpectUniqueSample(
      "Glic.WarmingPool.HitStatus",
      GlicWebContentsWarmingPool::WarmingPoolStatus::kMemoryPressure, 1);
  histogram_tester.ExpectUniqueSample(
      "Glic.Consumer.WarmingPool.HitStatus",
      GlicWebContentsWarmingPool::WarmingPoolStatus::kMemoryPressure, 1);
  histogram_tester.ExpectTotalCount("Glic.Enterprise.WarmingPool.HitStatus", 0);

  // When memory pressure subsides, the delayed refill should start because the
  // pool became active.
  warming_pool.OnUpdateMemoryLimit(base::kNoMemoryPressureThreshold);
  EXPECT_TRUE(warming_pool.GetDelayTimerForTesting().IsRunning());
}

TEST_F(GlicWebContentsWarmingPoolTest,
       ExpiryTimerStoppedUnderCriticalMemoryPressure) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kGlicReloadWebContentsAfterExpiry);
  base::HistogramTester histogram_tester;
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);

  ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());
  EXPECT_TRUE(warming_pool.IsExpiryTimerRunningForTesting());

  // When critical memory pressure is applied, the container is destroyed and
  // the expiry timer should be stopped.
  warming_pool.OnUpdateMemoryLimit(base::kCriticalMemoryPressureThreshold);
  warming_pool.OnReleaseMemory();
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());
  EXPECT_FALSE(warming_pool.IsExpiryTimerRunningForTesting());

  // Once memory pressure is relieved, the delay timer will run, after which a
  // new container will be created and the expiry timer should be running again.
  warming_pool.OnUpdateMemoryLimit(base::kNoMemoryPressureThreshold);
  EXPECT_TRUE(warming_pool.GetDelayTimerForTesting().IsRunning());
  task_environment_.FastForwardBy(
      base::Milliseconds(features::kGlicWarmingDelayMs.Get()));
  EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());
  EXPECT_TRUE(warming_pool.IsExpiryTimerRunningForTesting());
  histogram_tester.ExpectBucketCount(
      "Glic.WarmingPool.ContainerCreationReason",
      GlicWebContentsWarmingPool::ContainerCreationReason::
          kMemoryPressureRecovery,
      1);
  histogram_tester.ExpectBucketCount(
      "Glic.Consumer.WarmingPool.ContainerCreationReason",
      GlicWebContentsWarmingPool::ContainerCreationReason::
          kMemoryPressureRecovery,
      1);
  histogram_tester.ExpectTotalCount(
      "Glic.Enterprise.WarmingPool.ContainerCreationReason", 0);
}

TEST_F(GlicWebContentsWarmingPoolTest,
       MemoryPressureRecoversAfterExpiryReload) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kGlicReloadWebContentsAfterExpiry);
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);

  ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());

  // Fast-forward to trigger OnContainerExpired() and reload once.
  task_environment_.FastForwardBy(
      features::kGlicWebContentsWarmingPoolExpiryDelay.Get());
  EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());
  EXPECT_TRUE(warming_pool.IsExpiryTimerRunningForTesting());

  // Under critical memory pressure, the reloaded container is cleared.
  warming_pool.OnUpdateMemoryLimit(base::kCriticalMemoryPressureThreshold);
  warming_pool.OnReleaseMemory();
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());
  EXPECT_FALSE(warming_pool.GetDelayTimerForTesting().IsRunning());

  // When memory pressure subsides, delayed refill must start because the pool
  // remained active through the reload.
  warming_pool.OnUpdateMemoryLimit(base::kNoMemoryPressureThreshold);
  EXPECT_TRUE(warming_pool.GetDelayTimerForTesting().IsRunning());
}

TEST_F(GlicWebContentsWarmingPoolTest,
       MaybeStartWarmingUnderCriticalMemoryPressure) {
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);

  warming_pool.OnUpdateMemoryLimit(base::kCriticalMemoryPressureThreshold);
  warming_pool.OnReleaseMemory();
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());

  EXPECT_FALSE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());

  warming_pool.OnUpdateMemoryLimit(base::kNoMemoryPressureThreshold);
  ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());
}

TEST_F(GlicWebContentsWarmingPoolTest,
       TakeContainerWhenInitialWarmingBlockedByMemoryPressure) {
  base::HistogramTester histogram_tester;
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  warming_pool.OnUpdateMemoryLimit(base::kCriticalMemoryPressureThreshold);
  warming_pool.OnReleaseMemory();
  EXPECT_FALSE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());

  ASSERT_TRUE(warming_pool.TakeContainer());
  histogram_tester.ExpectUniqueSample(
      "Glic.WarmingPool.HitStatus",
      GlicWebContentsWarmingPool::WarmingPoolStatus::kMemoryPressure, 1);
  histogram_tester.ExpectUniqueSample(
      "Glic.Consumer.WarmingPool.HitStatus",
      GlicWebContentsWarmingPool::WarmingPoolStatus::kMemoryPressure, 1);
  histogram_tester.ExpectTotalCount("Glic.Enterprise.WarmingPool.HitStatus", 0);
}

TEST_F(GlicWebContentsWarmingPoolTest,
       TakeContainerWhenRefillCancelledByMemoryPressure) {
  base::HistogramTester histogram_tester;
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  // First take creates a container and starts the delayed refill timer.
  ASSERT_TRUE(warming_pool.TakeContainer());
  EXPECT_TRUE(warming_pool.GetDelayTimerForTesting().IsRunning());
  histogram_tester.ExpectBucketCount(
      "Glic.WarmingPool.HitStatus",
      GlicWebContentsWarmingPool::WarmingPoolStatus::kCold, 1);
  histogram_tester.ExpectBucketCount(
      "Glic.Consumer.WarmingPool.HitStatus",
      GlicWebContentsWarmingPool::WarmingPoolStatus::kCold, 1);
  histogram_tester.ExpectTotalCount("Glic.Enterprise.WarmingPool.HitStatus", 0);

  // Critical memory pressure arrives, cancelling the refill timer.
  warming_pool.OnUpdateMemoryLimit(base::kCriticalMemoryPressureThreshold);
  EXPECT_FALSE(warming_pool.GetDelayTimerForTesting().IsRunning());

  // Second take occurs: the refill was cancelled by memory pressure,
  // so HitStatus should record kMemoryPressure.
  ASSERT_TRUE(warming_pool.TakeContainer());
  histogram_tester.ExpectBucketCount(
      "Glic.WarmingPool.HitStatus",
      GlicWebContentsWarmingPool::WarmingPoolStatus::kMemoryPressure, 1);
  histogram_tester.ExpectBucketCount(
      "Glic.Consumer.WarmingPool.HitStatus",
      GlicWebContentsWarmingPool::WarmingPoolStatus::kMemoryPressure, 1);
  histogram_tester.ExpectTotalCount("Glic.Enterprise.WarmingPool.HitStatus", 0);
}

TEST_F(GlicWebContentsWarmingPoolTest,
       ExpiryTimerRemainsStoppableAfterReloadAfterExpiry) {
#if BUILDFLAG(IS_MAC)
  // TODO(crbug.com/434660312): Re-enable on macOS 26 once issues with
  // unexpected test timeout failures are resolved.
  if (base::mac::MacOSMajorVersion() == 26) {
    GTEST_SKIP() << "Disabled on macOS Tahoe.";
  }
#endif
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());
  EXPECT_TRUE(warming_pool.IsExpiryTimerRunningForTesting());

  // Fast-forward to trigger OnContainerExpired().
  // OnContainerExpired() reloads the container and restarts expiry_timer_.
  task_environment_.FastForwardBy(
      features::kGlicWebContentsWarmingPoolExpiryDelay.Get());

  EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());
  EXPECT_TRUE(warming_pool.IsExpiryTimerRunningForTesting());

  // Taking the reloaded container must stop the expiry timer so it cannot fire
  // when warmed_container_ is null.
  warming_pool.TakeContainer();
  EXPECT_FALSE(warming_pool.IsExpiryTimerRunningForTesting());
}

TEST_F(GlicWebContentsWarmingPoolTest, ProfileDestructionClearsWarmingPool) {
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());
  EXPECT_TRUE(warming_pool.IsExpiryTimerRunningForTesting());

  // Simulate profile destruction.
  profile_.MaybeSendDestroyedNotification();

  // The warming pool must be cleared immediately upon profile destruction.
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());
  EXPECT_FALSE(warming_pool.IsExpiryTimerRunningForTesting());
  EXPECT_FALSE(warming_pool.GetDelayTimerForTesting().IsRunning());

  // Further attempts to warm after shutdown must be rejected.
  EXPECT_FALSE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());
}

TEST_F(GlicWebContentsWarmingPoolTest,
       BackfillWarmingWithPerformanceManagerTriggersWhenIdle) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kGlicWebContentsWarming,
                            features::
                                kGlicBackfillWarmingUsePerformanceManager},
      /*disabled_features=*/{});

  auto test_helper =
      performance_scenarios::PerformanceScenarioTestHelper::Create();
  ASSERT_TRUE(test_helper);
  test_helper->SetLoadingScenario(
      performance_scenarios::ScenarioScope::kGlobal,
      performance_scenarios::LoadingScenario::kFocusedPageLoading);
  test_helper->SetInputScenario(performance_scenarios::ScenarioScope::kGlobal,
                                performance_scenarios::InputScenario::kNoInput);

  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());

  // Taking the container drains the pool and schedules backfill via PM.
  auto taken = warming_pool.TakeContainer();
  EXPECT_TRUE(taken);
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());
  EXPECT_TRUE(warming_pool.GetBackfillSchedulerForTesting().IsScheduled());

  task_environment_.RunUntilIdle();
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());
  EXPECT_TRUE(warming_pool.GetBackfillSchedulerForTesting().IsScheduled());

  // Fast-forwarding time past the default warming delay does NOT trigger
  // backfill because Performance Manager observation is trusted without a
  // racing timer.
  task_environment_.FastForwardBy(features::kGlicWebContentsWarmingDelay.Get() +
                                  base::Seconds(30));
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());
  EXPECT_TRUE(warming_pool.GetBackfillSchedulerForTesting().IsScheduled());

  // Transition global loading scenario to idle (kNoPageLoading).
  test_helper->SetLoadingScenario(
      performance_scenarios::ScenarioScope::kGlobal,
      performance_scenarios::LoadingScenario::kNoPageLoading);
  task_environment_.RunUntilIdle();

  // Container is backfilled!
  EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());
  EXPECT_FALSE(warming_pool.GetBackfillSchedulerForTesting().IsScheduled());
}

TEST_F(
    GlicWebContentsWarmingPoolTest,
    BackfillWarmingWithPerformanceManagerFallbackWhenObserverListUnavailable) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kGlicWebContentsWarming,
                            features::
                                kGlicBackfillWarmingUsePerformanceManager},
      /*disabled_features=*/{});

  // Note: No PerformanceScenarioTestHelper is created, so observer list is
  // nullptr.
  ASSERT_EQ(performance_scenarios::PerformanceScenarioObserverList::GetForScope(
                performance_scenarios::ScenarioScope::kGlobal),
            nullptr);

  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());

  auto taken = warming_pool.TakeContainer();
  EXPECT_TRUE(taken);
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());
  EXPECT_TRUE(warming_pool.GetBackfillSchedulerForTesting().IsScheduled());

  // Advance time up to just before fallback timeout
  // (features::kGlicWebContentsWarmingDelay).
  task_environment_.FastForwardBy(features::kGlicWebContentsWarmingDelay.Get() -
                                  base::Seconds(1));
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());
  EXPECT_TRUE(warming_pool.GetBackfillSchedulerForTesting().IsScheduled());

  // Fallback timeout expires, forcing backfill.
  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());
  EXPECT_FALSE(warming_pool.GetBackfillSchedulerForTesting().IsScheduled());
}

TEST_F(GlicWebContentsWarmingPoolTest,
       ExpiryTimerFiresAfterOnUpdateMemoryLimitDoesNotReload) {
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());
  EXPECT_TRUE(warming_pool.IsExpiryTimerRunningForTesting());

  // Simulate a memory limit update where OnUpdateMemoryLimit is called
  // with critical pressure, but OnReleaseMemory has not been called yet.
  warming_pool.OnUpdateMemoryLimit(base::kCriticalMemoryPressureThreshold);

  // Fast-forward to trigger OnContainerExpired() while under critical pressure.
  // This must clear the expired container without CHECK-failing or attempting
  // to reload a new container while warming is disallowed.
  task_environment_.FastForwardBy(
      features::kGlicWebContentsWarmingPoolExpiryDelay.Get());

  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());
  EXPECT_FALSE(warming_pool.IsExpiryTimerRunningForTesting());
  EXPECT_FALSE(warming_pool.GetDelayTimerForTesting().IsRunning());
}

TEST_F(GlicWebContentsWarmingPoolTest, OnUpdateMemoryLimitStopsDelayTimer) {
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  // Take a container to trigger a delayed refill.
  ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  warming_pool.TakeContainer();
  EXPECT_TRUE(warming_pool.GetDelayTimerForTesting().IsRunning());

  // Simulate a memory limit update where OnUpdateMemoryLimit is called
  // with critical pressure, but OnReleaseMemory has not been called yet.
  // This should immediately stop the delay timer to prevent new allocations.
  warming_pool.OnUpdateMemoryLimit(base::kCriticalMemoryPressureThreshold);
  EXPECT_FALSE(warming_pool.GetDelayTimerForTesting().IsRunning());

  // Fast-forward to verify that no new container is created.
  task_environment_.FastForwardBy(
      base::Milliseconds(features::kGlicWarmingDelayMs.Get()));

  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());
  EXPECT_FALSE(warming_pool.GetDelayTimerForTesting().IsRunning());
}

TEST_F(GlicWebContentsWarmingPoolTest,
       MemoryPressureRecoveryDefaultLimitOfTwo) {
  base::HistogramTester histogram_tester;
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());

  // 1st critical memory pressure eviction.
  warming_pool.OnUpdateMemoryLimit(base::kCriticalMemoryPressureThreshold);
  warming_pool.OnReleaseMemory();
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());

  // Relieved: 1st recovery should succeed after delay.
  warming_pool.OnUpdateMemoryLimit(base::kNoMemoryPressureThreshold);
  EXPECT_TRUE(warming_pool.GetDelayTimerForTesting().IsRunning());
  task_environment_.FastForwardBy(
      base::Milliseconds(features::kGlicWarmingDelayMs.Get()));
  EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());
  histogram_tester.ExpectBucketCount("Glic.WarmingPool.MemoryPressureRecovery",
                                     MemoryPressureRecoveryStatus::kRecovered,
                                     1);
  histogram_tester.ExpectBucketCount(
      "Glic.Consumer.WarmingPool.MemoryPressureRecovery",
      MemoryPressureRecoveryStatus::kRecovered, 1);
  histogram_tester.ExpectTotalCount(
      "Glic.Enterprise.WarmingPool.MemoryPressureRecovery", 0);

  // 2nd critical memory pressure eviction.
  warming_pool.OnUpdateMemoryLimit(base::kCriticalMemoryPressureThreshold);
  warming_pool.OnReleaseMemory();
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());

  // Relieved: 2nd recovery should succeed after delay.
  warming_pool.OnUpdateMemoryLimit(base::kNoMemoryPressureThreshold);
  EXPECT_TRUE(warming_pool.GetDelayTimerForTesting().IsRunning());
  task_environment_.FastForwardBy(
      base::Milliseconds(features::kGlicWarmingDelayMs.Get()));
  EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());
  histogram_tester.ExpectBucketCount("Glic.WarmingPool.MemoryPressureRecovery",
                                     MemoryPressureRecoveryStatus::kRecovered,
                                     2);
  histogram_tester.ExpectBucketCount(
      "Glic.Consumer.WarmingPool.MemoryPressureRecovery",
      MemoryPressureRecoveryStatus::kRecovered, 2);

  // 3rd critical memory pressure eviction.
  warming_pool.OnUpdateMemoryLimit(base::kCriticalMemoryPressureThreshold);
  warming_pool.OnReleaseMemory();
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());

  // Relieved: 3rd recovery is blocked because max_recoveries (2) is reached.
  warming_pool.OnUpdateMemoryLimit(base::kNoMemoryPressureThreshold);
  EXPECT_FALSE(warming_pool.GetDelayTimerForTesting().IsRunning());
  task_environment_.FastForwardBy(
      base::Milliseconds(features::kGlicWarmingDelayMs.Get()));
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());
  histogram_tester.ExpectBucketCount(
      "Glic.WarmingPool.MemoryPressureRecovery",
      MemoryPressureRecoveryStatus::kNotRecoveredLimitReached, 1);
  histogram_tester.ExpectBucketCount(
      "Glic.Consumer.WarmingPool.MemoryPressureRecovery",
      MemoryPressureRecoveryStatus::kNotRecoveredLimitReached, 1);
  histogram_tester.ExpectTotalCount(
      "Glic.Enterprise.WarmingPool.MemoryPressureRecovery", 0);

  // User explicitly opens Glic. This records
  // kMemoryPressureRecoveryLimitReached in HitStatus, triggers on-demand
  // creation, and schedules a refill backfill.
  EXPECT_TRUE(warming_pool.TakeContainer());
  histogram_tester.ExpectUniqueSample(
      "Glic.WarmingPool.HitStatus",
      WarmingPoolStatus::kMemoryPressureRecoveryLimitReached, 1);
  histogram_tester.ExpectUniqueSample(
      "Glic.Consumer.WarmingPool.HitStatus",
      WarmingPoolStatus::kMemoryPressureRecoveryLimitReached, 1);
  histogram_tester.ExpectTotalCount("Glic.Enterprise.WarmingPool.HitStatus", 0);
  EXPECT_TRUE(warming_pool.GetDelayTimerForTesting().IsRunning());
  task_environment_.FastForwardBy(
      base::Milliseconds(features::kGlicWarmingDelayMs.Get()));
  EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());

  // A subsequent memory pressure eviction must still not recover because the
  // recovery count is bounded per pool lifetime and not reset by TakeContainer.
  warming_pool.OnUpdateMemoryLimit(base::kCriticalMemoryPressureThreshold);
  warming_pool.OnReleaseMemory();
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());

  warming_pool.OnUpdateMemoryLimit(base::kNoMemoryPressureThreshold);
  EXPECT_FALSE(warming_pool.GetDelayTimerForTesting().IsRunning());
  task_environment_.FastForwardBy(
      base::Milliseconds(features::kGlicWarmingDelayMs.Get()));
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());
  histogram_tester.ExpectBucketCount(
      "Glic.WarmingPool.MemoryPressureRecovery",
      MemoryPressureRecoveryStatus::kNotRecoveredLimitReached, 2);
  histogram_tester.ExpectBucketCount(
      "Glic.Consumer.WarmingPool.MemoryPressureRecovery",
      MemoryPressureRecoveryStatus::kNotRecoveredLimitReached, 2);
}

TEST_F(GlicWebContentsWarmingPoolTest,
       MemoryPressureRecoveryCancelledTimerDoesNotConsumeLimit) {
  base::HistogramTester histogram_tester;
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());

  // Critical memory pressure evicts the container.
  warming_pool.OnUpdateMemoryLimit(base::kCriticalMemoryPressureThreshold);
  warming_pool.OnReleaseMemory();
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());

  // Pressure relieved: recovery delay timer starts.
  warming_pool.OnUpdateMemoryLimit(base::kNoMemoryPressureThreshold);
  EXPECT_TRUE(warming_pool.GetDelayTimerForTesting().IsRunning());

  // Critical memory pressure returns before the delay timer expires,
  // cancelling the scheduled recovery before a container is created.
  warming_pool.OnUpdateMemoryLimit(base::kCriticalMemoryPressureThreshold);
  EXPECT_FALSE(warming_pool.GetDelayTimerForTesting().IsRunning());
  histogram_tester.ExpectTotalCount("Glic.WarmingPool.MemoryPressureRecovery",
                                    0);

  // Pressure relieved again: 1st actual recovery should still proceed.
  warming_pool.OnUpdateMemoryLimit(base::kNoMemoryPressureThreshold);
  EXPECT_TRUE(warming_pool.GetDelayTimerForTesting().IsRunning());
  task_environment_.FastForwardBy(
      base::Milliseconds(features::kGlicWarmingDelayMs.Get()));
  EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());
  histogram_tester.ExpectBucketCount("Glic.WarmingPool.MemoryPressureRecovery",
                                     MemoryPressureRecoveryStatus::kRecovered,
                                     1);

  // 2nd eviction and recovery.
  warming_pool.OnUpdateMemoryLimit(base::kCriticalMemoryPressureThreshold);
  warming_pool.OnReleaseMemory();
  warming_pool.OnUpdateMemoryLimit(base::kNoMemoryPressureThreshold);
  EXPECT_TRUE(warming_pool.GetDelayTimerForTesting().IsRunning());
  task_environment_.FastForwardBy(
      base::Milliseconds(features::kGlicWarmingDelayMs.Get()));
  EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());
  histogram_tester.ExpectBucketCount("Glic.WarmingPool.MemoryPressureRecovery",
                                     MemoryPressureRecoveryStatus::kRecovered,
                                     2);

  // 3rd eviction: limit (2) is reached, recovery must not be scheduled.
  warming_pool.OnUpdateMemoryLimit(base::kCriticalMemoryPressureThreshold);
  warming_pool.OnReleaseMemory();
  warming_pool.OnUpdateMemoryLimit(base::kNoMemoryPressureThreshold);
  EXPECT_FALSE(warming_pool.GetDelayTimerForTesting().IsRunning());
  histogram_tester.ExpectBucketCount(
      "Glic.WarmingPool.MemoryPressureRecovery",
      MemoryPressureRecoveryStatus::kNotRecoveredLimitReached, 1);
}

TEST_F(GlicWebContentsWarmingPoolTest, MemoryPressureRecoveryCustomParamLimit) {
  {
    // Test max_recoveries = 1.
    base::HistogramTester histogram_tester;
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeatureWithParameters(
        kGlicLimitMemoryPressureRecovery, {{"max_recoveries", "1"}});

    TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                                &web_contents_factory_);
    ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));

    // 1st eviction and recovery.
    warming_pool.OnUpdateMemoryLimit(base::kCriticalMemoryPressureThreshold);
    warming_pool.OnReleaseMemory();
    warming_pool.OnUpdateMemoryLimit(base::kNoMemoryPressureThreshold);
    EXPECT_TRUE(warming_pool.GetDelayTimerForTesting().IsRunning());
    task_environment_.FastForwardBy(
        base::Milliseconds(features::kGlicWarmingDelayMs.Get()));
    EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());
    histogram_tester.ExpectUniqueSample(
        "Glic.WarmingPool.MemoryPressureRecovery",
        MemoryPressureRecoveryStatus::kRecovered, 1);

    // 2nd eviction: limit of 1 is reached, so no refill is scheduled.
    warming_pool.OnUpdateMemoryLimit(base::kCriticalMemoryPressureThreshold);
    warming_pool.OnReleaseMemory();
    warming_pool.OnUpdateMemoryLimit(base::kNoMemoryPressureThreshold);
    EXPECT_FALSE(warming_pool.GetDelayTimerForTesting().IsRunning());
    histogram_tester.ExpectBucketCount(
        "Glic.WarmingPool.MemoryPressureRecovery",
        MemoryPressureRecoveryStatus::kNotRecoveredLimitReached, 1);
  }

  {
    // Test max_recoveries = 0.
    base::HistogramTester histogram_tester;
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeatureWithParameters(
        kGlicLimitMemoryPressureRecovery, {{"max_recoveries", "0"}});

    TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                                &web_contents_factory_);
    ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));

    // 1st eviction: limit is 0, so no refill is scheduled.
    warming_pool.OnUpdateMemoryLimit(base::kCriticalMemoryPressureThreshold);
    warming_pool.OnReleaseMemory();
    warming_pool.OnUpdateMemoryLimit(base::kNoMemoryPressureThreshold);
    EXPECT_FALSE(warming_pool.GetDelayTimerForTesting().IsRunning());
    histogram_tester.ExpectUniqueSample(
        "Glic.WarmingPool.MemoryPressureRecovery",
        MemoryPressureRecoveryStatus::kNotRecoveredLimitReached, 1);

    EXPECT_TRUE(warming_pool.TakeContainer());
    histogram_tester.ExpectUniqueSample(
        "Glic.WarmingPool.HitStatus",
        WarmingPoolStatus::kMemoryPressureRecoveryLimitReached, 1);
  }
}

TEST_F(GlicWebContentsWarmingPoolTest,
       MemoryPressureRecoveryDisabledKillswitchAllowsUnbounded) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kGlicLimitMemoryPressureRecovery);

  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));

  // Perform 3 consecutive memory pressure eviction and recovery cycles.
  for (int i = 0; i < 3; ++i) {
    warming_pool.OnUpdateMemoryLimit(base::kCriticalMemoryPressureThreshold);
    warming_pool.OnReleaseMemory();
    EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());

    warming_pool.OnUpdateMemoryLimit(base::kNoMemoryPressureThreshold);
    EXPECT_TRUE(warming_pool.GetDelayTimerForTesting().IsRunning());
    task_environment_.FastForwardBy(
        base::Milliseconds(features::kGlicWarmingDelayMs.Get()));
    EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());
  }
  histogram_tester.ExpectUniqueSample("Glic.WarmingPool.MemoryPressureRecovery",
                                      MemoryPressureRecoveryStatus::kRecovered,
                                      3);
}

TEST_F(GlicWebContentsWarmingPoolTest,
       TimeSinceCreatedAtMissNotRecordedAfterColdStartMisses) {
  base::HistogramTester histogram_tester;
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);

  // 1st TakeContainer() on an empty pool creates an on-demand container
  // (kUserTriggeredColdStart) and schedules delayed refill.
  ASSERT_TRUE(warming_pool.TakeContainer());
  histogram_tester.ExpectUniqueSample("Glic.WarmingPool.HitStatus",
                                      WarmingPoolStatus::kCold, 1);
  histogram_tester.ExpectTotalCount("Glic.WarmingPool.TimeSinceCreatedAtHit",
                                    0);
  histogram_tester.ExpectTotalCount("Glic.WarmingPool.TimeSinceCreatedAtMiss",
                                    0);
  histogram_tester.ExpectTotalCount(
      "Glic.Consumer.WarmingPool.TimeSinceCreatedAtMiss", 0);

  // 2nd TakeContainer() while backfill is still pending must NOT emit a
  // spurious TimeSinceCreatedAtMiss sample from the already-taken cold-start
  // container.
  task_environment_.FastForwardBy(base::Seconds(5));
  ASSERT_TRUE(warming_pool.GetDelayTimerForTesting().IsRunning());
  ASSERT_TRUE(warming_pool.TakeContainer());
  histogram_tester.ExpectBucketCount("Glic.WarmingPool.HitStatus",
                                     WarmingPoolStatus::kPendingBackfill, 1);
  histogram_tester.ExpectTotalCount("Glic.WarmingPool.TimeSinceCreatedAtHit",
                                    0);
  histogram_tester.ExpectTotalCount("Glic.WarmingPool.TimeSinceCreatedAtMiss",
                                    0);
  histogram_tester.ExpectTotalCount(
      "Glic.Consumer.WarmingPool.TimeSinceCreatedAtMiss", 0);
  histogram_tester.ExpectTotalCount(
      "Glic.Enterprise.WarmingPool.TimeSinceCreatedAtMiss", 0);

  // Cancel the pending refill under critical memory pressure and take again:
  // still no pre-warmed container ever existed in the pool, so
  // TimeSinceCreatedAtMiss must remain 0.
  warming_pool.OnUpdateMemoryLimit(base::kCriticalMemoryPressureThreshold);
  ASSERT_FALSE(warming_pool.GetDelayTimerForTesting().IsRunning());
  task_environment_.FastForwardBy(base::Seconds(3));
  ASSERT_TRUE(warming_pool.TakeContainer());
  histogram_tester.ExpectBucketCount("Glic.WarmingPool.HitStatus",
                                     WarmingPoolStatus::kMemoryPressure, 1);
  histogram_tester.ExpectTotalCount("Glic.WarmingPool.TimeSinceCreatedAtMiss",
                                    0);
  histogram_tester.ExpectTotalCount(
      "Glic.Consumer.WarmingPool.TimeSinceCreatedAtMiss", 0);
}

TEST_F(GlicWebContentsWarmingPoolTest,
       TimeSinceCreatedAtMissNotRecordedAfterHitFollowedByPendingBackfill) {
  base::HistogramTester histogram_tester;
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);

  ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  task_environment_.FastForwardBy(base::Seconds(3));

  // Consume the pre-warmed container (kHit).
  ASSERT_TRUE(warming_pool.TakeContainer());
  histogram_tester.ExpectUniqueSample("Glic.WarmingPool.HitStatus",
                                      WarmingPoolStatus::kHit, 1);
  histogram_tester.ExpectUniqueTimeSample(
      "Glic.WarmingPool.TimeSinceCreatedAtHit", base::Seconds(3), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "Glic.Consumer.WarmingPool.TimeSinceCreatedAtHit", base::Seconds(3), 1);
  histogram_tester.ExpectTotalCount("Glic.WarmingPool.TimeSinceCreatedAtMiss",
                                    0);

  // Take again before delayed refill completes (kPendingBackfill).
  task_environment_.FastForwardBy(base::Seconds(4));
  ASSERT_TRUE(warming_pool.GetDelayTimerForTesting().IsRunning());
  ASSERT_TRUE(warming_pool.TakeContainer());
  histogram_tester.ExpectBucketCount("Glic.WarmingPool.HitStatus",
                                     WarmingPoolStatus::kPendingBackfill, 1);
  histogram_tester.ExpectTotalCount("Glic.WarmingPool.TimeSinceCreatedAtHit",
                                    1);
  histogram_tester.ExpectTotalCount("Glic.WarmingPool.TimeSinceCreatedAtMiss",
                                    0);
  histogram_tester.ExpectTotalCount(
      "Glic.Consumer.WarmingPool.TimeSinceCreatedAtMiss", 0);
  histogram_tester.ExpectTotalCount(
      "Glic.Enterprise.WarmingPool.TimeSinceCreatedAtMiss", 0);
}

TEST_F(GlicWebContentsWarmingPoolTest,
       TimeSinceCreatedAtMissRecordedOnExpiryAndNotRepeatedOnBackfillMiss) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeaturesAndParameters(
      /*enabled_features=*/{{features::kGlicWebContentsWarming,
                             {{"glic-web-contents-warming-pool-expiry-delay",
                               "10m"}}}},
      /*disabled_features=*/{kGlicReloadWebContentsAfterExpiry});

  base::HistogramTester histogram_tester;
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());

  // Let the pre-warmed container expire after 10m, then wait 5s before taking.
  const base::TimeDelta expected_age = base::Minutes(10) + base::Seconds(5);
  task_environment_.FastForwardBy(expected_age);
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());

  ASSERT_TRUE(warming_pool.TakeContainer());
  histogram_tester.ExpectUniqueSample("Glic.WarmingPool.HitStatus",
                                      WarmingPoolStatus::kExpired, 1);
  histogram_tester.ExpectUniqueTimeSample(
      "Glic.WarmingPool.TimeSinceCreatedAtMiss", expected_age, 1);
  histogram_tester.ExpectUniqueTimeSample(
      "Glic.Consumer.WarmingPool.TimeSinceCreatedAtMiss", expected_age, 1);
  histogram_tester.ExpectTotalCount(
      "Glic.Enterprise.WarmingPool.TimeSinceCreatedAtMiss", 0);
  histogram_tester.ExpectTotalCount("Glic.WarmingPool.TimeSinceCreatedAtHit",
                                    0);

  // Taking again while refill is pending must not record a second sample.
  task_environment_.FastForwardBy(base::Seconds(2));
  ASSERT_TRUE(warming_pool.GetDelayTimerForTesting().IsRunning());
  ASSERT_TRUE(warming_pool.TakeContainer());
  histogram_tester.ExpectBucketCount("Glic.WarmingPool.HitStatus",
                                     WarmingPoolStatus::kPendingBackfill, 1);
  histogram_tester.ExpectTotalCount("Glic.WarmingPool.TimeSinceCreatedAtMiss",
                                    1);
  histogram_tester.ExpectTotalCount(
      "Glic.Consumer.WarmingPool.TimeSinceCreatedAtMiss", 1);
}

TEST_F(GlicWebContentsWarmingPoolTest,
       TimeSinceCreatedAtMissRecordedOnCrashedContainer) {
  base::HistogramTester histogram_tester;
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  auto* container = warming_pool.GetWarmedContainerForTesting();
  ASSERT_TRUE(container);
  content::WebContents* contents = container->active_web_contents();
  ASSERT_TRUE(contents);

  task_environment_.FastForwardBy(base::Seconds(7));
  content::WebContentsTester::For(contents)->SetIsCrashed(
      base::TERMINATION_STATUS_PROCESS_CRASHED, 0);
  task_environment_.FastForwardBy(base::Seconds(2));

  ASSERT_TRUE(warming_pool.TakeContainer());
  histogram_tester.ExpectUniqueSample("Glic.WarmingPool.HitStatus",
                                      WarmingPoolStatus::kCrashed, 1);
  histogram_tester.ExpectUniqueTimeSample(
      "Glic.WarmingPool.TimeSinceCreatedAtMiss", base::Seconds(9), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "Glic.Consumer.WarmingPool.TimeSinceCreatedAtMiss", base::Seconds(9), 1);
  histogram_tester.ExpectTotalCount(
      "Glic.Enterprise.WarmingPool.TimeSinceCreatedAtMiss", 0);

  // Subsequent pending-backfill miss must not emit a duplicate sample.
  task_environment_.FastForwardBy(base::Seconds(1));
  ASSERT_TRUE(warming_pool.TakeContainer());
  histogram_tester.ExpectTotalCount("Glic.WarmingPool.TimeSinceCreatedAtMiss",
                                    1);
}

TEST_F(GlicWebContentsWarmingPoolTest,
       TimeSinceCreatedAtMissRecordedOnLoadErrorDiscard) {
  base::HistogramTester histogram_tester;
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);
  ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  auto* container = static_cast<FakeWebContentsManager*>(
      warming_pool.GetWarmedContainerForTesting());
  ASSERT_TRUE(container);

  task_environment_.FastForwardBy(base::Seconds(4));
  container->set_should_reload_on_show(true);
  container->TriggerErrorCallback();
  task_environment_.FastForwardBy(base::Seconds(3));
  ASSERT_FALSE(warming_pool.HasWarmedContainerForTesting());

  ASSERT_TRUE(warming_pool.TakeContainer());
  histogram_tester.ExpectUniqueSample("Glic.WarmingPool.HitStatus",
                                      WarmingPoolStatus::kLoadError, 1);
  histogram_tester.ExpectUniqueTimeSample(
      "Glic.WarmingPool.TimeSinceCreatedAtMiss", base::Seconds(7), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "Glic.Consumer.WarmingPool.TimeSinceCreatedAtMiss", base::Seconds(7), 1);
  histogram_tester.ExpectTotalCount(
      "Glic.Enterprise.WarmingPool.TimeSinceCreatedAtMiss", 0);

  // Subsequent pending-backfill miss must not emit a duplicate sample.
  task_environment_.FastForwardBy(base::Seconds(1));
  ASSERT_TRUE(warming_pool.TakeContainer());
  histogram_tester.ExpectTotalCount("Glic.WarmingPool.TimeSinceCreatedAtMiss",
                                    1);
}

TEST_F(GlicWebContentsWarmingPoolTest,
       GuestUrlQueryParamsChangedInvalidatesWarmedContainer) {
  base::HistogramTester histogram_tester;
  TestGlicWebContentsWarmingPool warming_pool(&profile_, enabling_.get(),
                                              &web_contents_factory_);

  // No-op when no container is warmed yet.
  SetGuestUrlQueryParam(&profile_, "forced_rollout_stage", "prod");
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());
  EXPECT_FALSE(warming_pool.GetDelayTimerForTesting().IsRunning());

  ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());

  // Invalidates warmed container and schedules refill without logging expiry.
  SetGuestUrlQueryParam(&profile_, "forced_rollout_stage", "dogfood");
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());
  EXPECT_TRUE(warming_pool.GetDelayTimerForTesting().IsRunning());
  histogram_tester.ExpectTotalCount("Glic.WarmingPool.WarmedContainerFate", 0);

  // Under critical memory pressure, invalidates without scheduling a refill.
  task_environment_.FastForwardBy(base::Seconds(20));
  EXPECT_TRUE(warming_pool.HasWarmedContainerForTesting());
  warming_pool.OnUpdateMemoryLimit(base::kCriticalMemoryPressureThreshold);
  SetGuestUrlQueryParam(&profile_, "forced_rollout_stage", std::nullopt);
  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());
  EXPECT_FALSE(warming_pool.GetDelayTimerForTesting().IsRunning());
}

}  // namespace glic
