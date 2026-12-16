// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/glic_warming_checks.h"

#include <string>
#include <string_view>

#include "base/byte_size.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_amount_of_physical_memory_override.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/browser/glic/host/glic_guest_observer.h"
#include "chrome/browser/glic/host/glic_web_contents_warming_pool.h"
#include "chrome/browser/glic/host/guest_util.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/service/glic_instance_coordinator_impl.h"
#include "chrome/browser/glic/test_support/fake_web_contents_manager.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/glic/test_support/glic_test_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_features.h"
#include "content/public/test/browser_test.h"
#include "net/base/network_change_notifier.h"
#include "services/network/public/cpp/network_switches.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace glic {
namespace {

// Base fixture providing common setup and helpers for warming checks tests.
class GlicWarmingChecksTestBase : public GlicBrowserTest {
 public:
  void SetUp() override {
    // Prevent premature preloading during startup.
    SetPrewarmingEnabledForTesting(false);
    ForceConnectionTypeForTesting(
        net::NetworkChangeNotifier::ConnectionType::CONNECTION_WIFI);
    GlicBrowserTest::SetUp();
  }

  void TearDown() override {
    GlicBrowserTest::TearDown();
    SetPrewarmingEnabledForTesting(true);
    ForceConnectionTypeForTesting(std::nullopt);
  }

  void ResetPrewarming() { SetPrewarmingEnabledForTesting(true); }

  GlicPrewarmingChecksResult RunShouldPreload(GlicWarmingTrigger trigger) {
    base::test::TestFuture<GlicPrewarmingChecksResult> future;
    ShouldPreloadForProfile(GetProfile(), trigger, future.GetCallback());
    return future.Get();
  }

  void SetConnectionType(
      net::NetworkChangeNotifier::ConnectionType connection_type) {
    ForceConnectionTypeForTesting(connection_type);
  }

  GlicKeyedService* service() { return GlicKeyedService::Get(GetProfile()); }

  bool IsWarmed() {
    return coordinator()
        .GetWebContentsWarmingPoolForTesting()
        .HasWarmedContainerForTesting();
  }
};

// Fixture for verifying behavior when prewarming is disabled.
class GlicWarmingChecksDisabledBrowserTest : public GlicWarmingChecksTestBase {
 public:
  GlicWarmingChecksDisabledBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{features::kGlicAnchorEntryPointForOnboardedUsers},
        /*disabled_features=*/{features::kGlicWarming});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Fixture for tests with prewarming enabled.
class GlicWarmingChecksBrowserTest : public GlicWarmingChecksTestBase {
 public:
  explicit GlicWarmingChecksBrowserTest(
      const std::string& delay_ms = "0",
      const std::string& min_required_ram_mb = "0") {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/{{features::kGlicWarming,
                               {{features::kGlicWarmingDelayMs.name, delay_ms},
                                {features::kGlicWarmingMinRequiredRamMb.name,
                                 min_required_ram_mb}}},
                              {features::kGlicAnchorEntryPointForOnboardedUsers,
                               {}}},
        /*disabled_features=*/{
            features::kGlicColdWarmingUsePerformanceManager});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicWarmingChecksDisabledBrowserTest,
                       ShouldPreloadForProfile_WarmingDisabled) {
  EXPECT_EQ(RunShouldPreload(GlicWarmingTrigger::kStartup),
            GlicPrewarmingChecksResult::kWarmingDisabled);
}

IN_PROC_BROWSER_TEST_F(GlicWarmingChecksDisabledBrowserTest,
                       ShouldPreloadForProfile_PrewarmingDisabledForTesting) {
  SetPrewarmingEnabledForTesting(false);
  EXPECT_EQ(RunShouldPreload(GlicWarmingTrigger::kNudge),
            GlicPrewarmingChecksResult::kPrewarmingDisabledForTesting);
}

IN_PROC_BROWSER_TEST_F(GlicWarmingChecksBrowserTest,
                       ShouldPreloadForProfile_Success) {
  ResetPrewarming();
  EXPECT_EQ(RunShouldPreload(GlicWarmingTrigger::kStartup),
            GlicPrewarmingChecksResult::kSuccess);
}

IN_PROC_BROWSER_TEST_F(GlicWarmingChecksBrowserTest,
                       ShouldPreloadForProfile_NotSupportedProfile) {
  ResetPrewarming();
  SetGlicCapability(GetProfile(), false);
  EXPECT_EQ(RunShouldPreload(GlicWarmingTrigger::kStartup),
            GlicPrewarmingChecksResult::kProfileNotEligibleAccountCapabilities);
}

IN_PROC_BROWSER_TEST_F(GlicWarmingChecksBrowserTest,
                       ShouldPreloadForProfile_WillBeDestroyed) {
  ResetPrewarming();
  GetProfile()->NotifyWillBeDestroyed();
  EXPECT_EQ(RunShouldPreload(GlicWarmingTrigger::kStartup),
            GlicPrewarmingChecksResult::kBrowserShuttingDown);
}

IN_PROC_BROWSER_TEST_F(GlicWarmingChecksBrowserTest,
                       ShouldPreloadForProfile_Cellular) {
  ResetPrewarming();
  SetConnectionType(net::NetworkChangeNotifier::ConnectionType::CONNECTION_2G);
  EXPECT_EQ(RunShouldPreload(GlicWarmingTrigger::kStartup),
            GlicPrewarmingChecksResult::kCellularConnection);
}

// Checks that we don't defer preloading when there's no delay.
IN_PROC_BROWSER_TEST_F(GlicWarmingChecksBrowserTest,
                       ShouldPreloadForProfile_DoNotDefer) {
  ResetPrewarming();
  service()->TryPreload(GlicWarmingTrigger::kStartup);
  EXPECT_TRUE(
      RunUntil([this]() { return IsWarmed(); }, "Wait for container to warm"));
}

class GlicWarmingChecksLowMemoryTest : public GlicWarmingChecksBrowserTest {
 public:
  GlicWarmingChecksLowMemoryTest()
      : GlicWarmingChecksBrowserTest(/*delay_ms=*/"0",
                                     /*min_required_ram_mb=*/"4096") {}
  ~GlicWarmingChecksLowMemoryTest() override = default;

 private:
  // Simulate a 2 GiB device (< 4096 MiB threshold). Installed in the
  // constructor before browser threads start for TSan safety.
  base::test::ScopedAmountOfPhysicalMemoryOverride memory_override_{
      base::GiB(2)};
};

IN_PROC_BROWSER_TEST_F(GlicWarmingChecksLowMemoryTest,
                       ShouldPreloadForProfile_LowMemoryDevice) {
  ResetPrewarming();
  EXPECT_EQ(RunShouldPreload(GlicWarmingTrigger::kStartup),
            GlicPrewarmingChecksResult::kDeviceLowMemory);
}

IN_PROC_BROWSER_TEST_F(
    GlicWarmingChecksLowMemoryTest,
    ShouldPreloadForProfile_PrewarmingDisabledForTestingOnLowMemoryDevice) {
  SetPrewarmingEnabledForTesting(false);
  EXPECT_EQ(RunShouldPreload(GlicWarmingTrigger::kStartup),
            GlicPrewarmingChecksResult::kPrewarmingDisabledForTesting);
}

class GlicWarmingChecksSufficientMemoryTest
    : public GlicWarmingChecksBrowserTest {
 public:
  GlicWarmingChecksSufficientMemoryTest()
      : GlicWarmingChecksBrowserTest(/*delay_ms=*/"0",
                                     /*min_required_ram_mb=*/"4096") {}
  ~GlicWarmingChecksSufficientMemoryTest() override = default;

 private:
  // Simulate an 8 GiB device (>= 4096 MiB threshold). Installed in the
  // constructor before browser threads start for TSan safety.
  base::test::ScopedAmountOfPhysicalMemoryOverride memory_override_{
      base::GiB(8)};
};

IN_PROC_BROWSER_TEST_F(GlicWarmingChecksSufficientMemoryTest,
                       ShouldPreloadForProfile_SufficientMemory) {
  ResetPrewarming();
  EXPECT_EQ(RunShouldPreload(GlicWarmingTrigger::kStartup),
            GlicPrewarmingChecksResult::kSuccess);
}

class GlicWarmingChecksDeferredTest : public GlicWarmingChecksBrowserTest {
 public:
  // Use a large default delay so the timer cannot fire prematurely during
  // startup or while waiting in ShouldPreloadForProfile_Defer on slow bots.
  explicit GlicWarmingChecksDeferredTest(const std::string& delay_ms = "60000")
      : GlicWarmingChecksBrowserTest(delay_ms) {}
  ~GlicWarmingChecksDeferredTest() override = default;
};

// Checks that if we have a preload delay, that we won't preload immediately.
IN_PROC_BROWSER_TEST_F(GlicWarmingChecksDeferredTest,
                       ShouldPreloadForProfile_Defer) {
  ResetPrewarming();
  service()->TryPreload(GlicWarmingTrigger::kStartup);
  // Wait for an interval shorter than the configured preload delay to
  // verify that warming has not triggered prematurely while deferred.
  WaitForDuration(base::Milliseconds(200));
  EXPECT_FALSE(IsWarmed());
}

class GlicWarmingChecksDeferredProfileDeletionTest
    : public GlicWarmingChecksDeferredTest {
 public:
  GlicWarmingChecksDeferredProfileDeletionTest()
      : GlicWarmingChecksDeferredTest(/*delay_ms=*/"100") {}
  ~GlicWarmingChecksDeferredProfileDeletionTest() override = default;
};

IN_PROC_BROWSER_TEST_F(GlicWarmingChecksDeferredProfileDeletionTest,
                       ShouldPreloadForProfile_DeferWithProfileDeletion) {
  ResetPrewarming();
  base::test::TestFuture<void> future;
  service()->AddPreloadCallback(future.GetCallback());
  service()->TryPreload(GlicWarmingTrigger::kStartup);
  service()->reset_profile_for_test();
  EXPECT_TRUE(future.Wait());
  EXPECT_FALSE(IsWarmed());
}

class GlicWarmingChecksPerformanceManagerBrowserTest
    : public GlicWarmingChecksTestBase {
 public:
  explicit GlicWarmingChecksPerformanceManagerBrowserTest(
      const std::string& delay_ms = "5000") {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/{{features::kGlicWarming,
                               {{features::kGlicWarmingDelayMs.name,
                                 delay_ms}}},
                              {features::kGlicColdWarmingUsePerformanceManager,
                               {}},
                              {features::kGlicAnchorEntryPointForOnboardedUsers,
                               {}}},
        /*disabled_features=*/{});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicWarmingChecksPerformanceManagerBrowserTest,
                       ShouldPreloadForProfile_TriggersWhenIdle) {
  ResetPrewarming();
  EXPECT_FALSE(IsWarmed());

  service()->TryPreload(GlicWarmingTrigger::kStartup);
  EXPECT_TRUE(
      RunUntil([this]() { return IsWarmed(); }, "Wait for container to warm"));
  EXPECT_FALSE(service()->GetColdWarmingSchedulerForTesting().IsScheduled());
}

struct WarmingTriggerParam {
  GlicWarmingTrigger trigger;
  std::string expected_histogram_suffix;
  GlicWebContentsWarmingPool::ContainerCreationReason expected_creation_reason;
};

class GlicWarmOnTriggerBrowserTest
    : public GlicWarmingChecksTestBase,
      public ::testing::WithParamInterface<WarmingTriggerParam> {
 public:
  GlicWarmOnTriggerBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{features::kGlicAnchorEntryPointForOnboardedUsers},
        /*disabled_features=*/{features::kGlicWarming});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_P(GlicWarmOnTriggerBrowserTest, WarmsOnTrigger) {
  const WarmingTriggerParam& param = GetParam();
  base::HistogramTester histogram_tester;
  ResetPrewarming();
  EXPECT_FALSE(IsWarmed());

  service()->TryPreload(param.trigger);
  EXPECT_TRUE(
      RunUntil([this]() { return IsWarmed(); }, "Wait for container to warm"));

  histogram_tester.ExpectBucketCount(
      base::StrCat(
          {"Glic.Prewarming.ChecksResult.", param.expected_histogram_suffix}),
      GlicPrewarmingChecksResult::kSuccess, 1);
  histogram_tester.ExpectBucketCount("Glic.WarmingPool.ContainerCreationReason",
                                     param.expected_creation_reason, 1);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    GlicWarmOnTriggerBrowserTest,
    ::testing::Values(
        WarmingTriggerParam{
            .trigger = GlicWarmingTrigger::kNudge,
            .expected_histogram_suffix = "Nudge",
            .expected_creation_reason =
                GlicWebContentsWarmingPool::ContainerCreationReason::kNudge},
        WarmingTriggerParam{
            .trigger = GlicWarmingTrigger::kIph,
            .expected_histogram_suffix = "Iph",
            .expected_creation_reason =
                GlicWebContentsWarmingPool::ContainerCreationReason::kIph},
        WarmingTriggerParam{
            .trigger = GlicWarmingTrigger::kSelectionOverlay,
            .expected_histogram_suffix = "SelectionOverlay",
            .expected_creation_reason = GlicWebContentsWarmingPool::
                ContainerCreationReason::kSelectionOverlay},
        WarmingTriggerParam{
            .trigger = GlicWarmingTrigger::kGeminiWeb,
            .expected_histogram_suffix = "GeminiWeb",
            .expected_creation_reason = GlicWebContentsWarmingPool::
                ContainerCreationReason::kGeminiWeb}));

class GlicWarmOnGeminiWebBrowserTest : public GlicWarmingChecksTestBase {
 public:
  explicit GlicWarmOnGeminiWebBrowserTest(
      bool enable_warm_on_gemini_web = true) {
    if (enable_warm_on_gemini_web) {
      scoped_feature_list_.InitWithFeatures(
          /*enabled_features=*/{features::kGlicWarmOnGeminiWeb,
                                features::
                                    kGlicAnchorEntryPointForOnboardedUsers},
          /*disabled_features=*/{features::kGlicWarming});
    } else {
      scoped_feature_list_.InitWithFeatures(
          /*enabled_features=*/{features::
                                    kGlicAnchorEntryPointForOnboardedUsers},
          /*disabled_features=*/{features::kGlicWarmOnGeminiWeb,
                                 features::kGlicWarming});
    }
    embedded_https_test_server().SetCertHostnames(
        {"gemini.google.com", "example.com", "127.0.0.1"});
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    GlicWarmingChecksTestBase::SetUpCommandLine(command_line);
    command_line->AppendSwitchASCII(
        network::switches::kHostResolverRules,
        base::StringPrintf("MAP * 127.0.0.1:%d",
                           embedded_https_test_server().port()));
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

class GlicWarmOnGeminiWebDisabledBrowserTest
    : public GlicWarmOnGeminiWebBrowserTest {
 public:
  GlicWarmOnGeminiWebDisabledBrowserTest()
      : GlicWarmOnGeminiWebBrowserTest(/*enable_warm_on_gemini_web=*/false) {}
};

IN_PROC_BROWSER_TEST_F(GlicWarmOnGeminiWebBrowserTest,
                       WarmsOnGeminiWebNavigation) {
  base::HistogramTester histogram_tester;
  ResetPrewarming();
  EXPECT_FALSE(IsWarmed());

  tabs::TabInterface* active_tab = GetTabListInterface()->GetActiveTab();
  NavigateTab(
      *active_tab,
      GURL("https://gemini.google.com/glic/browser_tests/minimal_client.html"));
  EXPECT_TRUE(
      RunUntil([this]() { return IsWarmed(); }, "Wait for container to warm"));

  histogram_tester.ExpectBucketCount("Glic.Prewarming.ChecksResult.GeminiWeb",
                                     GlicPrewarmingChecksResult::kSuccess, 1);
  histogram_tester.ExpectBucketCount(
      "Glic.WarmingPool.ContainerCreationReason",
      GlicWebContentsWarmingPool::ContainerCreationReason::kGeminiWeb, 1);

  // Subsequent navigations in the same tab should not trigger warming again
  // after a successful preload.
  NavigateTab(
      *active_tab,
      GURL("https://gemini.google.com/glic/browser_tests/minimal_client.html"));
  histogram_tester.ExpectTotalCount("Glic.Prewarming.ChecksResult.GeminiWeb",
                                    1);
}

IN_PROC_BROWSER_TEST_F(GlicWarmOnGeminiWebBrowserTest,
                       DoesNotWarmOnNonGeminiWebNavigation) {
  base::HistogramTester histogram_tester;
  ResetPrewarming();
  EXPECT_FALSE(IsWarmed());

  NavigateTab(
      *GetTabListInterface()->GetActiveTab(),
      GURL("https://example.com/glic/browser_tests/minimal_client.html"));

  EXPECT_FALSE(IsWarmed());
  histogram_tester.ExpectTotalCount("Glic.Prewarming.ChecksResult.GeminiWeb",
                                    0);
}

IN_PROC_BROWSER_TEST_F(GlicWarmOnGeminiWebBrowserTest,
                       DoesNotWarmForGlicGuestWebContents) {
  base::HistogramTester histogram_tester;
  ResetPrewarming();
  EXPECT_FALSE(IsWarmed());

  tabs::TabInterface* active_tab = GetTabListInterface()->GetActiveTab();
  FakeWebContentsManager contents_manager;
  GlicGuestObserver::CreateForWebContents(*active_tab->GetContents(),
                                          contents_manager);
  ASSERT_TRUE(IsGlicGuest(active_tab->GetContents()));

  NavigateTab(
      *active_tab,
      GURL("https://gemini.google.com/glic/browser_tests/minimal_client.html"));

  EXPECT_FALSE(IsWarmed());
  histogram_tester.ExpectTotalCount("Glic.Prewarming.ChecksResult.GeminiWeb",
                                    0);
}

IN_PROC_BROWSER_TEST_F(GlicWarmOnGeminiWebDisabledBrowserTest,
                       DoesNotWarmWhenFeatureDisabled) {
  base::HistogramTester histogram_tester;
  ResetPrewarming();
  EXPECT_FALSE(IsWarmed());

  NavigateTab(
      *GetTabListInterface()->GetActiveTab(),
      GURL("https://gemini.google.com/glic/browser_tests/minimal_client.html"));

  EXPECT_FALSE(IsWarmed());
  histogram_tester.ExpectTotalCount("Glic.Prewarming.ChecksResult.GeminiWeb",
                                    0);
}

}  // namespace
}  // namespace glic
