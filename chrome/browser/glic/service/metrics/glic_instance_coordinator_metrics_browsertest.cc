// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/service/metrics/glic_instance_coordinator_metrics.h"

#include <cstdint>

#include "base/test/run_until.h"
#include "build/build_config.h"
#include "chrome/browser/glic/actor/glic_actor_task_manager.h"
#include "chrome/browser/glic/glic_warming_checks.h"
#include "chrome/browser/glic/host/glic_web_contents_manager.h"
#include "chrome/browser/glic/host/glic_web_contents_warming_pool.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/service/glic_instance_coordinator_impl.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/glic/test_support/glic_histogram_tester.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/memory_coordinator_browsertest_util.h"

namespace glic {
namespace {

class GlicInstanceCoordinatorMetricsBrowserTest : public GlicBrowserTest {
 public:
  GlicInstanceCoordinatorMetricsBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/{{features::kGlicActor, {}},
                              {features::kGlicActorPolicyControlExemption, {}}},
        /*disabled_features=*/{});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorMetricsBrowserTest,
                       InitialState) {
  EXPECT_EQ(coordinator().GetVisibleInstanceCount(), 0);
}

// Detach is not supported on Android.
#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorMetricsBrowserTest,
                       ConcurrentVisibility) {
  GlicHistogramTester histogram_tester;

  // 1. Open Glic for active tab and detach it (making it floating).
  ASSERT_OK(OpenGlicForActiveTabAndDetach());

  // 2. Create a new tab to allow opening another side panel instance.
  auto* new_tab = CreateAndActivateTab(GetSimpleTestUrl());

  // 3. Open Glic for the new active tab (side panel).
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance2, OpenGlicForActiveTab());

  // 4. Close one instance to end concurrent visibility.
  PreventDeletionOnClose(instance2);
  ASSERT_OK(CloseGlicForTabAndWait(new_tab));

  // Verify histograms.
  histogram_tester.ExpectUniqueSample("Glic.ConcurrentVisibility.PeakCount", 2,
                                      1);
  histogram_tester.ExpectTotalCount("Glic.ConcurrentVisibility.Duration", 1);
}
#endif  // !BUILDFLAG(IS_ANDROID)

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorMetricsBrowserTest,
                       ConcurrentVisibilityMultiWindow) {
  GlicHistogramTester histogram_tester;

  // 1. Open Glic side panel for the first window's active tab.
  ASSERT_OK(OpenGlicForActiveTab());

  // 2. Create a second window/browser.
  BrowserWindowInterface* browser2 = CreateAdditionalBrowserWindow();

  // 3. Get the active tab in the second window.
  tabs::TabInterface* tab2 = TabListInterface::From(browser2)->GetActiveTab();

  // 4. Open Glic side panel on the second window's active tab.
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance2, OpenGlicForTab(tab2));

  // 5. Close Glic for the second window to end concurrent visibility.
  PreventDeletionOnClose(instance2);
  ASSERT_OK(CloseGlicForTabAndWait(tab2));

  // Verify histograms.
  histogram_tester.ExpectUniqueSample("Glic.ConcurrentVisibility.PeakCount", 2,
                                      1);
  histogram_tester.ExpectTotalCount("Glic.ConcurrentVisibility.Duration", 1);

  // Clean up: close Glic for the first window's active tab.
  ASSERT_OK(CloseGlicForTabAndWait(GetTabListInterface()->GetActiveTab()));

  // Clean up: close the second window.
  browser2->GetWindow()->Close();
}

class GlicInstanceCoordinatorMetricsMemoryPressureBrowserTest
    : public GlicInstanceCoordinatorMetricsBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  GlicInstanceCoordinatorMetricsMemoryPressureBrowserTest() {
    if (IsNoWebview()) {
      no_webview_feature_list_.InitAndEnableFeature(features::kGlicNoWebview);
    } else {
      no_webview_feature_list_.InitAndDisableFeature(features::kGlicNoWebview);
    }
  }

  bool IsNoWebview() const { return GetParam(); }

 private:
  base::test::ScopedFeatureList no_webview_feature_list_;
};

IN_PROC_BROWSER_TEST_P(GlicInstanceCoordinatorMetricsMemoryPressureBrowserTest,
                       MemoryPressure) {
  GlicHistogramTester histogram_tester;
  ASSERT_EQ(IsNoWebviewEnabled(), IsNoWebview());

  // Open at least one instance and wait for the client to become ready so
  // renderer processes are launched (child process launch and
  // SetPrivateMemoryFootprint IPC updates are asynchronous on Android).
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));
  auto* manager = instance->host().contents_manager();
  ASSERT_TRUE(manager);
  constexpr uint64_t kOneMiB = 1024 * 1024;
  if (IsNoWebviewEnabled()) {
    // Wait for any transient loading overlay WebContents to finish its
    // 0ms scheduled deletion once the guest is showing.
    ASSERT_OK(RunUntilNull([&]() { return manager->webui_contents(); }));
    ASSERT_OK(RunUntilGreaterThan<uint64_t>(
        [&]() -> uint64_t {
          auto* wc = instance->host().web_client_contents();
          auto* process =
              wc ? wc->GetPrimaryMainFrame()->GetProcess() : nullptr;
          return process ? process->GetPrivateMemoryFootprint() : 0;
        },
        kOneMiB - 1, "Timeout waiting for client private memory footprint"));
  } else {
    ASSERT_OK(RunUntilGreaterThan<uint64_t>(
        [&]() -> uint64_t {
          auto* wc = manager->webui_contents();
          auto* process =
              wc ? wc->GetPrimaryMainFrame()->GetProcess() : nullptr;
          return process ? process->GetPrivateMemoryFootprint() : 0;
        },
        kOneMiB - 1, "Timeout waiting for WebUI private memory footprint"));
  }

  // Simulate memory pressure.
  content::test::ScopedMemoryLimitOverride scoped_memory_limit_override(
      GlicInstanceCoordinatorImpl::kMemoryConsumerName);
  scoped_memory_limit_override.SetLimit(base::kCriticalMemoryPressureThreshold);
  scoped_memory_limit_override.NotifyReleaseMemory();

  // Verify that memory histograms are recorded.
  if (IsNoWebviewEnabled()) {
    // In NoWebview mode, once the guest is showing and the overlay is gone,
    // WebUI footprint must be 0 and Total must equal Client (not 2x Client).
    histogram_tester.ExpectUniqueSample(
        "Glic.Instance.AvgWebUIPrivateMemoryFootprint.CriticalPressure", 0, 1);
    auto client_samples = histogram_tester.GetAllSamples(
        "Glic.Instance.AvgClientPrivateMemoryFootprint.CriticalPressure");
    auto total_samples = histogram_tester.GetAllSamples(
        "Glic.Instance.AvgTotalPrivateMemoryFootprint.CriticalPressure");
    ASSERT_EQ(client_samples.size(), 1u);
    ASSERT_EQ(total_samples.size(), 1u);
    EXPECT_GT(client_samples[0].min, 0);
    EXPECT_EQ(total_samples[0].min, client_samples[0].min);
  } else {
    histogram_tester.ExpectSampleValueGreaterThan(
        "Glic.Instance.AvgWebUIPrivateMemoryFootprint.CriticalPressure", 0);
    histogram_tester.ExpectTotalCount(
        "Glic.Instance.AvgClientPrivateMemoryFootprint.CriticalPressure", 1);
    histogram_tester.ExpectSampleValueGreaterThan(
        "Glic.Instance.AvgTotalPrivateMemoryFootprint.CriticalPressure", 0);
  }
  histogram_tester.ExpectSampleValueGreaterThan(
      "Glic.Instance.TotalPrivateMemoryFootprint.CriticalPressure", 0);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    GlicInstanceCoordinatorMetricsMemoryPressureBrowserTest,
#if BUILDFLAG(IS_ANDROID)
    testing::Values(true),
#else
    testing::Bool(),
#endif
    [](const testing::TestParamInfo<bool>& info) {
      return info.param ? "NoWebview" : "Webview";
    });

class GlicInstanceCoordinatorMetricsPeriodicTest : public GlicBrowserTest {
 public:
  GlicInstanceCoordinatorMetricsPeriodicTest() {
    feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/{{features::kGlicRecordMemoryFootprintMetrics,
                               {{"period", "1s"}}}},
        /*disabled_features=*/{});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorMetricsPeriodicTest,
                       PeriodicMemoryMetrics) {
  GlicHistogramTester histogram_tester;

  // Open at least one instance so we have processes to measure.
  ASSERT_OK(OpenGlicForActiveTab());

  // Wait for periodic recording to happen at least twice.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return histogram_tester.GetTotalCount(
               "Glic.Instance.AvgWebUIPrivateMemoryFootprint.Periodic") >= 2;
  }));

  // Verify that memory histograms are recorded.
  EXPECT_GE(histogram_tester.GetTotalCount(
                "Glic.Instance.AvgWebUIPrivateMemoryFootprint.Periodic"),
            2);
  EXPECT_GE(histogram_tester.GetTotalCount(
                "Glic.Instance.AvgClientPrivateMemoryFootprint.Periodic"),
            2);
  EXPECT_GE(histogram_tester.GetTotalCount(
                "Glic.Instance.AvgTotalPrivateMemoryFootprint.Periodic"),
            2);
  EXPECT_GE(histogram_tester.GetTotalCount(
                "Glic.Instance.TotalPrivateMemoryFootprint.Periodic"),
            2);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorMetricsBrowserTest,
                       SwitchConversation) {
  GlicHistogramTester histogram_tester;

  ASSERT_OK(OpenGlicForActiveTab());
  GlicInstanceImpl* instance = GetOnlyGlicInstance();

  auto info = mojom::ConversationInfo::New();
  info->conversation_id = "test_conversation";
  info->conversation_title = "Test Conversation";

  auto* tab = GetTabListInterface()->GetActiveTab();
  coordinator().SwitchConversation(*instance,
                                   ShowOptions{SidePanelShowOptions{*tab}},
                                   std::move(info), base::DoNothing());

  histogram_tester.ExpectUniqueSample(
      "Glic.Interaction.SwitchConversationTarget",
      GlicSwitchConversationTarget::kSwitchedToNewInstance, 1);
}

class GlicInstanceCoordinatorMetricsWarmingTest : public GlicBrowserTest {
 public:
  GlicInstanceCoordinatorMetricsWarmingTest() {
    feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/{{features::kGlicWebContentsWarming,
                               {{features::kGlicWebContentsWarmingDelay.name,
                                 "0ms"}}}},
        /*disabled_features=*/{});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorMetricsWarmingTest,
                       MemoryPressureWithOnlyWarmedInstance) {
  GlicHistogramTester histogram_tester;

  // 1. Start initial warming (warmed instance exists) and wait for it to load.
  ASSERT_TRUE(
      coordinator().GetWebContentsWarmingPoolForTesting().MaybeStartWarming(
          GlicWarmingTrigger::kStartup));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return coordinator()
               .GetWebContentsWarmingPoolForTesting()
               .GetWarmedContainerForTesting() != nullptr;
  }));

  {
    // Note: The container is in the warming pool (no active GlicInstance or
    // Host has been attached yet), so WebClient does not connect while warming.
    // Wait for the warmed WebContents to finish loading instead.
    auto warmed_contents = coordinator()
                               .GetWebContentsWarmingPoolForTesting()
                               .GetWarmedWebContents();
    ASSERT_TRUE(warmed_contents);
    content::WaitForLoadStop(warmed_contents->guest_contents
                                 ? warmed_contents->guest_contents.get()
                                 : warmed_contents->webui_contents.get());
  }

  // 2. Simulate memory pressure.
  content::test::ScopedMemoryLimitOverride scoped_memory_limit_override(
      GlicInstanceCoordinatorImpl::kMemoryConsumerName);
  scoped_memory_limit_override.SetLimit(base::kCriticalMemoryPressureThreshold);
  scoped_memory_limit_override.NotifyReleaseMemory();

  // 3. Verify that memory histograms are recorded and values are > 0 where
  // expected. Client memory might be 0 if the guest hasn't loaded yet for the
  // warmed instance.

  if (!GlicKeyedService::Get(GetProfile())->IsNoWebviewEnabled()) {
    histogram_tester.ExpectSampleValueGreaterThan(
        "Glic.Instance.AvgWebUIPrivateMemoryFootprint.CriticalPressure", 0);
  }

  histogram_tester.ExpectTotalCount(
      "Glic.Instance.AvgClientPrivateMemoryFootprint.CriticalPressure", 1);

  histogram_tester.ExpectSampleValueGreaterThan(
      "Glic.Instance.AvgTotalPrivateMemoryFootprint.CriticalPressure", 0);

  histogram_tester.ExpectSampleValueGreaterThan(
      "Glic.Instance.TotalPrivateMemoryFootprint.CriticalPressure", 0);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorMetricsBrowserTest,
                       CountsOnCreation) {
  GlicHistogramTester histogram_tester;

  histogram_tester.ExpectTotalCount("Glic.Instances.Count.OnCreation", 0);
  histogram_tester.ExpectTotalCount(
      "Glic.Instances.CountAwake.OnContentsCreated", 0);

  // Open the first instance.
  ASSERT_OK(OpenGlicForActiveTab());
  histogram_tester.ExpectBucketCount("Glic.Instances.Count.OnCreation", 1, 1);
  histogram_tester.ExpectBucketCount(
      "Glic.Instances.CountAwake.OnContentsCreated", 1, 1);

  // Open the second instance.
  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK(OpenGlicForActiveTab());

  // Count should be 2 for the second instance creation.
  histogram_tester.ExpectBucketCount("Glic.Instances.Count.OnCreation", 2, 1);
  histogram_tester.ExpectBucketCount(
      "Glic.Instances.CountAwake.OnContentsCreated", 2, 1);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorMetricsBrowserTest,
                       CountActuatingOnTaskCreation) {
  GlicHistogramTester histogram_tester;

  histogram_tester.ExpectTotalCount(
      "Glic.Instances.CountActuating.OnTaskCreation", 0);

  // Create two instances.
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * inst1, OpenGlicForActiveTab());

  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * inst2, OpenGlicForActiveTab());

  // Actuate on inst1. It should record that 1 out of 2 instances is actuating.
  ASSERT_OK(CreateActorTask(inst1));
  histogram_tester.ExpectUniqueSample(
      "Glic.Instances.CountActuating.OnTaskCreation", 1, 1);

  // Now actuate on inst2. It should record that 2 out of 2 instances are
  // actuating.
  ASSERT_OK(CreateActorTask(inst2));
  histogram_tester.ExpectBucketCount(
      "Glic.Instances.CountActuating.OnTaskCreation", 2, 1);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorMetricsBrowserTest,
                       PeakCountOnShutdown) {
  GlicHistogramTester histogram_tester;

  // 1. Open the first instance and prevent blank-instance auto-deletion on
  // tab switch.
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance1, OpenGlicForActiveTab());
  PreventBlankDeletionOnClose(instance1);

  // 2. Open the second instance.
  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance2, OpenGlicForActiveTab());

  // 3. Remove one instance so the total instance count drops back to 1.
  coordinator().RemoveInstance(instance2->id(),
                               InstanceRemovalReason::kArchived);

  // Peak count metric is not recorded until shutdown.
  histogram_tester.ExpectTotalCount("Glic.Instances.PeakCount.OnShutdown", 0);

  // 4. Shut down coordinator and verify peak of 2 was recorded.
  coordinator().Shutdown();
  histogram_tester.ExpectUniqueSample("Glic.Instances.PeakCount.OnShutdown", 2,
                                      1);
  histogram_tester.ExpectUniqueSample(
      "Glic.Consumer.Instances.PeakCount.OnShutdown", 2, 1);
  histogram_tester.ExpectTotalCount(
      "Glic.Enterprise.Instances.PeakCount.OnShutdown", 0);
}

class GlicInstanceCoordinatorMetricsHibernationTest
    : public GlicInstanceCoordinatorMetricsBrowserTest {
 public:
  GlicInstanceCoordinatorMetricsHibernationTest() {
    feature_list_.InitAndEnableFeatureWithParameters(kGlicMaxAwakeInstances,
                                                     {{"limit", "2"}});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorMetricsHibernationTest,
                       CountAwakeOnContentsCreatedWithHibernation) {
  GlicHistogramTester histogram_tester;

  tabs::TabInterface* tab1 = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab1);

  histogram_tester.ExpectTotalCount(
      "Glic.Instances.CountAwake.OnContentsCreated", 0);

  // 1. Create instance 1 (awake count = 1).
  ASSERT_OK(OpenGlicForActiveTab());
  GlicInstanceImpl* instance1 = GetOnlyGlicInstance();
  histogram_tester.ExpectBucketCount(
      "Glic.Instances.CountAwake.OnContentsCreated", 1, 1);

  // 2. Create instance 2 (awake count = 2).
  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK(OpenGlicForActiveTab());
  histogram_tester.ExpectBucketCount(
      "Glic.Instances.CountAwake.OnContentsCreated", 2, 1);

  // 3. Create instance 3 (awake count = 2, because instance 1 is hibernated to
  // enforce limit=2).
  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK(OpenGlicForActiveTab());
  // Awake count should still be 2 (instance 2 and 3 are awake, instance 1 is
  // hibernated).
  histogram_tester.ExpectBucketCount(
      "Glic.Instances.CountAwake.OnContentsCreated", 2, 2);

  // Verify instance 1 is hibernated.
  EXPECT_TRUE(instance1->IsHibernated());

  // Instance 1 was hibernated, so AwakeDuration should be recorded once.
  histogram_tester.ExpectTotalCount("Glic.Host.AwakeDuration", 1);

  // 4. Now, activate the tab of instance 1 and open Glic to awaken it.
  GetTabListInterface()->ActivateTab(tab1->GetHandle());
  ASSERT_OK(OpenGlicForActiveTab());

  // Wait for the instance to become awakened.
  ASSERT_OK(WaitForInstanceAwakened(instance1));

  // Upon wakeup, it records AwakeCount.OnContentsCreated again. Since limit=2,
  // instance 2 is hibernated before instance 1 awakens, keeping awake
  // count at 2.
  histogram_tester.ExpectBucketCount(
      "Glic.Instances.CountAwake.OnContentsCreated", 2, 3);

  // Instance 2 was hibernated, so AwakeDuration should be recorded twice in
  // total.
  histogram_tester.ExpectTotalCount("Glic.Host.AwakeDuration", 2);
}

}  // namespace
}  // namespace glic
