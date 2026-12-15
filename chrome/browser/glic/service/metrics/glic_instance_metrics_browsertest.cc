// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/service/metrics/glic_instance_metrics.h"

#include "base/command_line.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/host/glic.mojom-shared.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/glic_side_panel_coordinator.h"
#include "chrome/browser/glic/public/service/glic_instance_coordinator.h"
#include "chrome/browser/glic/service/glic_instance_impl.h"
#include "chrome/browser/glic/service/glic_ui_types.h"
#include "chrome/browser/glic/service/metrics/glic_metrics_session_manager.h"
#include "chrome/browser/glic/service/metrics/metrics_types.h"
#include "chrome/browser/glic/test_support/glic_api_test_passkeys.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/glic/test_support/glic_test_environment.h"
#include "chrome/browser/glic/test_support/glic_test_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/tab_list/tab_list_interface_observer.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/prefs/pref_service.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(IS_LINUX)
#include "ui/ozone/public/ozone_platform.h"
#endif

namespace glic {
namespace {

class GlicInstanceMetricsBrowserTest : public GlicBrowserTest {
 public:
  GlicInstanceMetricsBrowserTest() : GlicInstanceMetricsBrowserTest({}, {}) {}

 protected:
  explicit GlicInstanceMetricsBrowserTest(
      const std::vector<base::test::FeatureRef>& extra_enabled_features,
      const std::vector<base::test::FeatureRef>& extra_disabled_features = {}) {
    std::vector<base::test::FeatureRef> enabled_features =
        GetDefaultEnabledGlicTestFeatures();

    enabled_features.insert(enabled_features.end(),
                            extra_enabled_features.begin(),
                            extra_enabled_features.end());

    scoped_feature_list_.InitWithFeatures(enabled_features,
                                          extra_disabled_features);
  }

  void SetUpOnMainThread() override {
    GlicBrowserTest::SetUpOnMainThread();
    SetFRECompletion(PlatformBrowserTest::browser()->GetProfile(),
                     prefs::FreStatus::kNotStarted);
  }

  base::test::ScopedFeatureList scoped_feature_list_;
};

class GlicInstanceMetricsBrowserTestWithMessageFirstFre
    : public GlicInstanceMetricsBrowserTest {
 public:
  GlicInstanceMetricsBrowserTestWithMessageFirstFre()
      : GlicInstanceMetricsBrowserTest({features::kGlicMessageFirstFre}, {}) {}
};

// Also disables kGlicActionFirstFRE, which, like kGlicMessageFirstFre, opens
// the panel in the pre-consent zero state instead of the normal toggle flow.
class GlicInstanceMetricsBrowserTestWithMessageFirstFreDisabled
    : public GlicInstanceMetricsBrowserTest {
 public:
  GlicInstanceMetricsBrowserTestWithMessageFirstFreDisabled()
      : GlicInstanceMetricsBrowserTest(
            {},
            {features::kGlicMessageFirstFre, features::kGlicActionFirstFRE}) {}
};

IN_PROC_BROWSER_TEST_F(GlicInstanceMetricsBrowserTestWithMessageFirstFre,
                       GlicFreShown_MessageFirstFreEnabled) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;

  SetFRECompletion(PlatformBrowserTest::browser()->GetProfile(),
                   prefs::FreStatus::kNotStarted);

  GlicKeyedServiceFactory::GetGlicKeyedService(
      PlatformBrowserTest::browser()->GetProfile())
      ->ToggleUI(PlatformBrowserTest::browser(), /*prevent_close=*/false,
                 mojom::InvocationSource::kOsButton);

  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Fre.Shown"), 1);

  histogram_tester.ExpectUniqueSample("Glic.Fre.Shown.InvocationSource",
                                      mojom::InvocationSource::kOsButton, 1);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceMetricsBrowserTestWithMessageFirstFre,
                       BackgroundCreation_FreShown_MessageFirstFreEnabled) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;
  auto* glic_service = GlicKeyedServiceFactory::GetGlicKeyedService(
      PlatformBrowserTest::browser()->GetProfile());

  // 1. Create a background tab.
  int initial_tab_count =
      PlatformBrowserTest::browser()->tab_strip_model()->count();
  chrome::AddTabAt(PlatformBrowserTest::browser(), GURL("about:blank"), -1,
                   /*foreground=*/false);
  ASSERT_EQ(PlatformBrowserTest::browser()->tab_strip_model()->count(),
            initial_tab_count + 1);

  tabs::TabInterface* background_tab =
      PlatformBrowserTest::browser()->tab_strip_model()->GetTabAtIndex(
          initial_tab_count);
  ASSERT_TRUE(background_tab);
  ASSERT_FALSE(background_tab->IsActivated());

  // 2. Invoke for the background tab.
  GlicInvokeOptions options(Target(*background_tab, NewConversation{}),
                            mojom::InvocationSource::kNavigationCapture);

  glic_service->Invoke(std::move(options));

  // 3. Verify no Glic.Fre.Shown logged yet.
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Fre.Shown"), 0);

  // 4. Activate the tab to reveal the side panel (and trigger FRE).
  PlatformBrowserTest::browser()->tab_strip_model()->ActivateTabAt(
      initial_tab_count);
  ASSERT_TRUE(background_tab->IsActivated());

  // 5. Verify Glic.Fre.Shown IS logged then.
  auto* coordinator = GlicSidePanelCoordinator::GetForTab(background_tab);
  ASSERT_TRUE(coordinator);
  ASSERT_TRUE(base::test::RunUntil([&]() { return coordinator->IsShowing(); }));

  // V1 metrics ARE logged on reveal for background creation due to unified
  // condition.
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Fre.Shown"), 1);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceMetricsBrowserTest,
                       GlicFreShown_MultiInstance) {
  base::UserActionTester user_action_tester;

  GlicKeyedServiceFactory::GetGlicKeyedService(
      PlatformBrowserTest::browser()->GetProfile())
      ->ToggleUI(PlatformBrowserTest::browser(), /*prevent_close=*/false,
                 mojom::InvocationSource::kOsButton);

  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Fre.Shown"), 1);

  GlicKeyedServiceFactory::GetGlicKeyedService(
      PlatformBrowserTest::browser()->GetProfile())
      ->ToggleUI(PlatformBrowserTest::browser(), /*prevent_close=*/false,
                 mojom::InvocationSource::kOsButton);

  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Fre.Dismissed"), 1);
}

// Test with message first FRE disabled.
// Expected behavior: Normal toggle flow. Logs ToggleSource on both open and
// close.
IN_PROC_BROWSER_TEST_F(
    GlicInstanceMetricsBrowserTestWithMessageFirstFreDisabled,
    ToggleAndOpenSourceMetrics_SidePanel_MessageFirstFreDisabled) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  // Open the side panel
  GlicKeyedServiceFactory::GetGlicKeyedService(
      PlatformBrowserTest::browser()->GetProfile())
      ->ToggleUI(PlatformBrowserTest::browser(), /*prevent_close=*/false,
                 mojom::InvocationSource::kOsButton);

  histogram_tester.ExpectUniqueSample("Glic.Instance.SidePanel.ToggleSource",
                                      mojom::InvocationSource::kOsButton, 1);
  histogram_tester.ExpectUniqueSample("Glic.Instance.SidePanel.OpenSource",
                                      mojom::InvocationSource::kOsButton, 1);
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Instance.Open"), 1);
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Instance.Toggle"), 1);

  ASSERT_OK(WaitForGlicClient());

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return histogram_tester.GetBucketCount(
               "Glic.CUI.WindowEntryPointInvocation.Outcome",
               GlicCuiOutcome::kSuccess) == 1;
  }));

  histogram_tester.ExpectUniqueSample(
      "Glic.CUI.WindowEntryPointInvocation.Outcome", GlicCuiOutcome::kSuccess,
      1);

  // Close the side panel
  GlicKeyedServiceFactory::GetGlicKeyedService(
      PlatformBrowserTest::browser()->GetProfile())
      ->ToggleUI(PlatformBrowserTest::browser(), /*prevent_close=*/false,
                 mojom::InvocationSource::kOsButton);

  histogram_tester.ExpectUniqueSample("Glic.Instance.SidePanel.ToggleSource",
                                      mojom::InvocationSource::kOsButton, 2);
  histogram_tester.ExpectUniqueSample("Glic.Instance.SidePanel.OpenSource",
                                      mojom::InvocationSource::kOsButton, 1);
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Instance.Close"), 1);
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Instance.Toggle"), 2);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceMetricsBrowserTest,
                       SubmitQueryCuiOutcome_Failure) {
  base::HistogramTester histogram_tester;

  auto* glic_service = GlicKeyedServiceFactory::GetGlicKeyedService(
      PlatformBrowserTest::browser()->GetProfile());
  glic_service->ToggleUI(PlatformBrowserTest::browser(),
                         /*prevent_close=*/false,
                         mojom::InvocationSource::kOsButton);
  ASSERT_OK(WaitForGlicClient());

  tabs::TabInterface* tab =
      PlatformBrowserTest::browser()->GetActiveTabInterface();
  auto* instance =
      static_cast<GlicInstanceImpl*>(glic_service->GetInstanceForTab(tab));
  ASSERT_TRUE(instance);

  instance->instance_metrics().OnUserInputSubmitted(
      mojom::WebClientMode::kText, mojom::PromptType::kUnspecified);
  instance->WebUiStateChanged(mojom::WebUiState::kError);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return histogram_tester.GetBucketCount("Glic.CUI.SubmitQuery.Outcome",
                                           GlicCuiOutcome::kFailed) == 1;
  }));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return histogram_tester.GetBucketCount(
               "Glic.CUI.ResponseCompletion.Outcome",
               GlicCuiOutcome::kFailed) == 1;
  }));
}

IN_PROC_BROWSER_TEST_F(GlicInstanceMetricsBrowserTest,
                       SubmitQueryCuiOutcome_Abandoned) {
  base::HistogramTester histogram_tester;

  auto* glic_service = GlicKeyedServiceFactory::GetGlicKeyedService(
      PlatformBrowserTest::browser()->GetProfile());
  glic_service->ToggleUI(PlatformBrowserTest::browser(),
                         /*prevent_close=*/false,
                         mojom::InvocationSource::kOsButton);
  ASSERT_OK(WaitForGlicClient());

  tabs::TabInterface* tab =
      PlatformBrowserTest::browser()->GetActiveTabInterface();
  auto* instance =
      static_cast<GlicInstanceImpl*>(glic_service->GetInstanceForTab(tab));
  ASSERT_TRUE(instance);

  instance->instance_metrics().OnUserInputSubmitted(
      mojom::WebClientMode::kText, mojom::PromptType::kUnspecified);
  glic_service->ToggleUI(PlatformBrowserTest::browser(),
                         /*prevent_close=*/false,
                         mojom::InvocationSource::kOsButton);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return histogram_tester.GetBucketCount("Glic.CUI.SubmitQuery.Outcome",
                                           GlicCuiOutcome::kAbandoned) == 1;
  }));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return histogram_tester.GetBucketCount(
               "Glic.CUI.ResponseCompletion.Outcome",
               GlicCuiOutcome::kAbandoned) == 1;
  }));
}

// Test with message first FRE enabled.
// Expected behavior:
// 1. The first call to ToggleUI() (to open the panel) is intercepted because
//    the user hasn't completed FRE. It redirects to the Invoke flow, which
//    logs OpenSource but NOT ToggleSource.
// 2. The second call to ToggleUI() (to close the panel) proceeds normally
//    because the panel is already open. This logs ToggleSource as expected.
IN_PROC_BROWSER_TEST_F(
    GlicInstanceMetricsBrowserTestWithMessageFirstFre,
    ToggleAndOpenSourceMetrics_SidePanel_MessageFirstFreEnabled) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  // Open the side panel. Since FRE is not completed and GlicMessageFirstFre is
  // enabled, this calls Invoke instead of normal Toggle.
  GlicKeyedServiceFactory::GetGlicKeyedService(
      PlatformBrowserTest::browser()->GetProfile())
      ->ToggleUI(PlatformBrowserTest::browser(), /*prevent_close=*/false,
                 mojom::InvocationSource::kOsButton);

  // ToggleSource is NOT logged for the first call because it went through
  // Invoke.
  histogram_tester.ExpectTotalCount("Glic.Instance.SidePanel.ToggleSource", 0);
  // Toggle action is also not logged.
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Instance.Toggle"), 0);

  // OpenSource and Open action ARE logged by Invoke.
  histogram_tester.ExpectUniqueSample("Glic.Instance.SidePanel.OpenSource",
                                      mojom::InvocationSource::kOsButton, 1);
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Instance.Open"), 1);

  // Close the side panel. Now that the panel is open, MaybeInvoke returns
  // false, and it proceeds to normal Toggle flow to close it.
  GlicKeyedServiceFactory::GetGlicKeyedService(
      PlatformBrowserTest::browser()->GetProfile())
      ->ToggleUI(PlatformBrowserTest::browser(), /*prevent_close=*/false,
                 mojom::InvocationSource::kOsButton);

  // Now ToggleSource SHOULD be logged (1 sample).
  histogram_tester.ExpectUniqueSample("Glic.Instance.SidePanel.ToggleSource",
                                      mojom::InvocationSource::kOsButton, 1);
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Instance.Toggle"), 1);

  histogram_tester.ExpectUniqueSample("Glic.Instance.SidePanel.OpenSource",
                                      mojom::InvocationSource::kOsButton, 1);
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Instance.Close"), 1);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceMetricsBrowserTest,
                       InvokeAndOpenSourceMetrics) {
  auto* glic_service = GlicKeyedServiceFactory::GetGlicKeyedService(
      PlatformBrowserTest::browser()->GetProfile());

  const mojom::InvocationSource kSources[] = {
      mojom::InvocationSource::kTopChromeButton,
      mojom::InvocationSource::kWebContentsContextMenuPage,
      mojom::InvocationSource::kWebContentsContextMenuLink,
      mojom::InvocationSource::kWebContentsContextMenuTextSelection,
      mojom::InvocationSource::kOsHotkey,
      mojom::InvocationSource::kThreeDotsMenu,
      mojom::InvocationSource::kDaisyChainOnNewTab,
      mojom::InvocationSource::kDaisyChainOnFollowLink,
      mojom::InvocationSource::kConversationSwitch,
      mojom::InvocationSource::kDetachAttachButton,
      mojom::InvocationSource::kTabRestore,
      mojom::InvocationSource::kNavigationCapture,
      mojom::InvocationSource::kPdfSummarizeButton,
  };

  for (mojom::InvocationSource source : kSources) {
    base::UserActionTester user_action_tester;
    base::HistogramTester histogram_tester;
    GlicInvokeOptions options(
        Target(*TabListInterface::From(PlatformBrowserTest::browser())
                    ->GetActiveTab(),
               NewConversation{}),
        source);

    glic_service->Invoke(std::move(options));

    histogram_tester.ExpectUniqueSample("Glic.Instance.SidePanel.OpenSource",
                                        source, 1);
    histogram_tester.ExpectUniqueSample("Glic.Instance.InitialInvocationSource",
                                        source, 1);
    const std::string source_str = GetInvocationSourceString(source);
    const std::string event_counts_histogram =
        base::StrCat({"Glic.InvocationSource.", source_str, ".EventCounts"});
    const std::string had_event_histogram =
        base::StrCat({"Glic.InvocationSource.", source_str, ".HadEvent"});
    for (GlicInstanceEvent event :
         {GlicInstanceEvent::kInstanceCreated,
          GlicInstanceEvent::kInstanceCreatedWithoutWarming,
          GlicInstanceEvent::kTabBound, GlicInstanceEvent::kOpen}) {
      histogram_tester.ExpectBucketCount(event_counts_histogram, event, 1);
      histogram_tester.ExpectBucketCount(had_event_histogram, event, 1);
    }
  }
}

IN_PROC_BROWSER_TEST_F(GlicInstanceMetricsBrowserTest,
                       Invoke_NewConversationMetrics_SidePanel) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;

  auto* glic_service = GlicKeyedServiceFactory::GetGlicKeyedService(
      PlatformBrowserTest::browser()->GetProfile());

  // 1. Open the side panel first via ToggleUI.
  glic_service->ToggleUI(PlatformBrowserTest::browser(),
                         /*prevent_close=*/false,
                         mojom::InvocationSource::kOsButton);

  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Instance.Open"), 1);
  histogram_tester.ExpectUniqueSample("Glic.Instance.SidePanel.OpenSource",
                                      mojom::InvocationSource::kOsButton, 1);

  // 2. Call Invoke with a NEW conversation.
  GlicInvokeOptions options(
      Target(*TabListInterface::From(PlatformBrowserTest::browser())
                  ->GetActiveTab(),
             NewConversation{}),
      mojom::InvocationSource::kNavigationCapture);

  base::HistogramTester histogram_tester_invoke;
  glic_service->Invoke(std::move(options));

  // 3. Verify that Glic.Instance.Open IS incremented because a new instance is
  // created.
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Instance.Open"), 2);

  // 4. Verify that OpenSource metric was logged for kNavigationCapture.
  histogram_tester_invoke.ExpectUniqueSample(
      "Glic.Instance.SidePanel.OpenSource",
      mojom::InvocationSource::kNavigationCapture, 1);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceMetricsBrowserTest,
                       Invoke_CurrentConversation_SidePanel) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;

  auto* glic_service = GlicKeyedServiceFactory::GetGlicKeyedService(
      PlatformBrowserTest::browser()->GetProfile());

  // 1. Open the side panel first via ToggleUI.
  glic_service->ToggleUI(PlatformBrowserTest::browser(),
                         /*prevent_close=*/false,
                         mojom::InvocationSource::kOsButton);

  auto* tab =
      TabListInterface::From(PlatformBrowserTest::browser())->GetActiveTab();
  auto* coordinator = GlicSidePanelCoordinator::GetForTab(tab);
  ASSERT_TRUE(coordinator);
  ASSERT_TRUE(base::test::RunUntil([&]() { return coordinator->IsShowing(); }));

  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Instance.Open"), 1);
  histogram_tester.ExpectUniqueSample("Glic.Instance.SidePanel.OpenSource",
                                      mojom::InvocationSource::kOsButton, 1);

  // 2. Call Invoke with DefaultConversation (representing current
  // conversation).
  GlicInvokeOptions options(
      Target(*TabListInterface::From(PlatformBrowserTest::browser())
                  ->GetActiveTab(),
             DefaultConversation{}),
      mojom::InvocationSource::kNavigationCapture);

  glic_service->Invoke(std::move(options));

  // 3. Verify that Glic.Instance.Open is NOT incremented.
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Instance.Open"), 1);

  // 4. Verify CUI tracking. We simulate a query submission from the active
  // instance.
  auto* instance =
      static_cast<GlicInstanceImpl*>(glic_service->GetInstanceForTab(tab));
  ASSERT_TRUE(instance);
  instance->instance_metrics().OnUserInputSubmitted(
      mojom::WebClientMode::kText, mojom::PromptType::kUnspecified);
  instance->instance_metrics().OnResponseStarted();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return histogram_tester.GetBucketCount("Glic.CUI.SubmitQuery.Outcome",
                                           GlicCuiOutcome::kSuccess) == 1;
  }));

  // Log response stopped to verify ResponseCompletion CUI tracking.
  instance->instance_metrics().OnResponseStopped(
      mojom::ResponseStopCause::kUnknown);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return histogram_tester.GetBucketCount(
               "Glic.CUI.ResponseCompletion.Outcome",
               GlicCuiOutcome::kSuccess) == 1;
  }));
}

IN_PROC_BROWSER_TEST_F(GlicInstanceMetricsBrowserTest,
                       ToggleAndOpenSourceMetrics_Floaty) {
  base::HistogramTester histogram_tester;

  auto* glic_service = GlicKeyedServiceFactory::GetGlicKeyedService(
      PlatformBrowserTest::browser()->GetProfile());

  // First toggle the UI to create the floaty instance.
  glic_service->instance_coordinator().Toggle(
      /*browser=*/nullptr, /*prevent_close=*/false,
      mojom::InvocationSource::kOsHotkey);

  histogram_tester.ExpectUniqueSample("Glic.Instance.Floaty.ToggleSource",
                                      mojom::InvocationSource::kOsHotkey, 1);
  histogram_tester.ExpectUniqueSample("Glic.Instance.Floaty.OpenSource",
                                      mojom::InvocationSource::kOsHotkey, 1);

  // Close the floaty panel.
  glic_service->instance_coordinator().Toggle(
      /*browser=*/nullptr, /*prevent_close=*/false,
      mojom::InvocationSource::kOsHotkey);

  histogram_tester.ExpectUniqueSample("Glic.Instance.Floaty.ToggleSource",
                                      mojom::InvocationSource::kOsHotkey, 2);
  histogram_tester.ExpectUniqueSample("Glic.Instance.Floaty.OpenSource",
                                      mojom::InvocationSource::kOsHotkey, 1);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceMetricsBrowserTest, ZoomLevel_OnOpen) {
  base::HistogramTester histogram_tester;

  // Set zoom level for profile.
  PlatformBrowserTest::browser()->GetProfile()->GetPrefs()->SetInteger(
      prefs::kGlicZoomLevel, 150);

  // Open the side panel.
  GlicKeyedServiceFactory::GetGlicKeyedService(
      PlatformBrowserTest::browser()->GetProfile())
      ->ToggleUI(PlatformBrowserTest::browser(), /*prevent_close=*/false,
                 mojom::InvocationSource::kOsButton);

  // Verify that Glic.ZoomLevel.OnOpen was logged with the correct value.
  histogram_tester.ExpectUniqueSample("Glic.ZoomLevel.OnOpen", 150, 1);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceMetricsBrowserTest,
                       BackgroundCreationThenReveal) {
  base::HistogramTester histogram_tester;
  auto* glic_service = GlicKeyedServiceFactory::GetGlicKeyedService(
      PlatformBrowserTest::browser()->GetProfile());

  // 1. Open Glic in active tab (Tab 1) to create an instance.
  glic_service->ToggleUI(PlatformBrowserTest::browser(),
                         /*prevent_close=*/false,
                         mojom::InvocationSource::kOsButton);

  tabs::TabInterface* tab1 =
      PlatformBrowserTest::browser()->GetActiveTabInterface();
  ASSERT_TRUE(tab1);

  // 2. Create a background tab (Tab 2).
  int initial_tab_count =
      PlatformBrowserTest::browser()->tab_strip_model()->count();
  chrome::AddTabAt(PlatformBrowserTest::browser(), GURL("about:blank"), -1,
                   /*foreground=*/false);
  ASSERT_EQ(PlatformBrowserTest::browser()->tab_strip_model()->count(),
            initial_tab_count + 1);

  tabs::TabInterface* background_tab =
      PlatformBrowserTest::browser()->tab_strip_model()->GetTabAtIndex(
          initial_tab_count);
  ASSERT_TRUE(background_tab);
  ASSERT_FALSE(background_tab->IsActivated());

  // 3. Get instance for Tab 1 and call Show for Tab 2 in background.
  auto* instance =
      static_cast<GlicInstanceImpl*>(glic_service->GetInstanceForTab(tab1));
  ASSERT_TRUE(instance);

  SidePanelShowOptions side_panel_options{*background_tab};
  auto show_options = ShowOptions{side_panel_options};
  instance->Show(show_options);

  // 4. Verify no OnOpen sample is added yet for Tab 2.
  histogram_tester.ExpectTotalCount("Glic.Instance.SidePanel.OpenSource", 1);
  histogram_tester.ExpectBucketCount("Glic.Instance.SidePanel.OpenSource",
                                     mojom::InvocationSource::kOsButton, 1);

  // 5. Activate the tab to reveal the side panel.
  PlatformBrowserTest::browser()->tab_strip_model()->ActivateTabAt(
      initial_tab_count);
  ASSERT_TRUE(background_tab->IsActivated());

  // 6. Verify OnOpen sample is recorded for Tab 2.
  auto* coordinator = GlicSidePanelCoordinator::GetForTab(background_tab);
  ASSERT_TRUE(coordinator);
  ASSERT_TRUE(base::test::RunUntil([&]() { return coordinator->IsShowing(); }));

  histogram_tester.ExpectTotalCount("Glic.Instance.SidePanel.OpenSource", 2);
  histogram_tester.ExpectBucketCount("Glic.Instance.SidePanel.OpenSource",
                                     mojom::InvocationSource::kReshowInactive,
                                     1);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceMetricsBrowserTest,
                       TabSwitchingSuppressesOnOpen) {
  base::HistogramTester histogram_tester;
  auto* glic_service = GlicKeyedServiceFactory::GetGlicKeyedService(
      PlatformBrowserTest::browser()->GetProfile());

  // 1. Open Glic in active tab (Tab 1).
  glic_service->ToggleUI(PlatformBrowserTest::browser(),
                         /*prevent_close=*/false,
                         mojom::InvocationSource::kOsButton);

  tabs::TabInterface* tab1 =
      PlatformBrowserTest::browser()->GetActiveTabInterface();
  ASSERT_TRUE(tab1);

  auto* coordinator1 = GlicSidePanelCoordinator::GetForTab(tab1);
  ASSERT_TRUE(coordinator1);

  // Simulate user input to prevent unbinding on tab switch.
  auto* instance =
      static_cast<GlicInstanceImpl*>(glic_service->GetInstanceForTab(tab1));
  ASSERT_TRUE(instance);
  instance->OnUserInputSubmitted(mojom::WebClientMode::kText,
                                 mojom::PromptType::kUnspecified);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return coordinator1->IsShowing(); }));

  histogram_tester.ExpectUniqueSample("Glic.Instance.SidePanel.OpenSource",
                                      mojom::InvocationSource::kOsButton, 1);

  // 2. Create a background tab (Tab 2).
  int initial_tab_count =
      PlatformBrowserTest::browser()->tab_strip_model()->count();
  chrome::AddTabAt(PlatformBrowserTest::browser(), GURL("about:blank"), -1,
                   /*foreground=*/false);
  ASSERT_EQ(PlatformBrowserTest::browser()->tab_strip_model()->count(),
            initial_tab_count + 1);

  // 3. Switch to Tab 2. Tab 1's Glic should become inactive/hidden.
  PlatformBrowserTest::browser()->tab_strip_model()->ActivateTabAt(
      initial_tab_count);

  // 4. Switch back to Tab 1.
  PlatformBrowserTest::browser()->tab_strip_model()->ActivateTabAt(
      initial_tab_count - 1);

  // Wait for it to become visible again.
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return coordinator1->IsShowing(); }));

  // 5. Verify that NO duplicate OnOpen sample is recorded for Tab 1.
  // We check the bucket count for kOsButton because Tab 2 might have logged
  // a sample with the default kUnsupported when it was activated.
  histogram_tester.ExpectBucketCount("Glic.Instance.SidePanel.OpenSource",
                                     mojom::InvocationSource::kOsButton, 1);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceMetricsBrowserTest,
                       BackgroundCreationThenReveal_InvokeVariant) {
  base::HistogramTester histogram_tester;
  auto* glic_service = GlicKeyedServiceFactory::GetGlicKeyedService(
      PlatformBrowserTest::browser()->GetProfile());

  // 1. Open Glic in active tab (Tab 1) via Invoke.
  tabs::TabInterface* tab1 =
      PlatformBrowserTest::browser()->GetActiveTabInterface();
  ASSERT_TRUE(tab1);
  GlicInvokeOptions options1(Target(*tab1, NewConversation{}),
                             mojom::InvocationSource::kNavigationCapture);
  glic_service->Invoke(std::move(options1));

  auto* coordinator = GlicSidePanelCoordinator::GetForTab(tab1);
  ASSERT_TRUE(coordinator);
  ASSERT_TRUE(base::test::RunUntil([&]() { return coordinator->IsShowing(); }));

  histogram_tester.ExpectUniqueSample(
      "Glic.Instance.SidePanel.OpenSource",
      mojom::InvocationSource::kNavigationCapture, 1);

  // 2. Create a background tab (Tab 2).
  int initial_tab_count =
      PlatformBrowserTest::browser()->tab_strip_model()->count();
  chrome::AddTabAt(PlatformBrowserTest::browser(), GURL("about:blank"), -1,
                   /*foreground=*/false);
  ASSERT_EQ(PlatformBrowserTest::browser()->tab_strip_model()->count(),
            initial_tab_count + 1);

  tabs::TabInterface* background_tab =
      PlatformBrowserTest::browser()->tab_strip_model()->GetTabAtIndex(
          initial_tab_count);
  ASSERT_TRUE(background_tab);
  ASSERT_FALSE(background_tab->IsActivated());

  // 3. Get instance for Tab 1 and call Show for Tab 2 in background.
  auto* instance =
      static_cast<GlicInstanceImpl*>(glic_service->GetInstanceForTab(tab1));
  ASSERT_TRUE(instance);

  SidePanelShowOptions side_panel_options{*background_tab};
  auto show_options = ShowOptions{side_panel_options};
  instance->Show(show_options);

  // 4. Verify no OnOpen sample is added yet for Tab 2.
  histogram_tester.ExpectTotalCount("Glic.Instance.SidePanel.OpenSource", 1);

  // 5. Activate the tab to reveal the side panel.
  PlatformBrowserTest::browser()->tab_strip_model()->ActivateTabAt(
      initial_tab_count);
  ASSERT_TRUE(background_tab->IsActivated());

  // 6. Verify OnOpen sample is recorded for Tab 2.
  auto* coordinator2 = GlicSidePanelCoordinator::GetForTab(background_tab);
  ASSERT_TRUE(coordinator2);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return coordinator2->IsShowing(); }));

  histogram_tester.ExpectTotalCount("Glic.Instance.SidePanel.OpenSource", 2);
  histogram_tester.ExpectBucketCount("Glic.Instance.SidePanel.OpenSource",
                                     mojom::InvocationSource::kReshowInactive,
                                     1);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceMetricsBrowserTest,
                       TabSwitchingSuppressesOnOpen_InvokeVariant) {
  base::HistogramTester histogram_tester;
  auto* glic_service = GlicKeyedServiceFactory::GetGlicKeyedService(
      PlatformBrowserTest::browser()->GetProfile());

  // 1. Open Glic in active tab (Tab 1) via Invoke.
  tabs::TabInterface* tab1 =
      PlatformBrowserTest::browser()->GetActiveTabInterface();
  ASSERT_TRUE(tab1);
  GlicInvokeOptions options1(Target(*tab1, NewConversation{}),
                             mojom::InvocationSource::kNavigationCapture);
  glic_service->Invoke(std::move(options1));

  auto* coordinator1 = GlicSidePanelCoordinator::GetForTab(tab1);
  ASSERT_TRUE(coordinator1);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return coordinator1->IsShowing(); }));

  histogram_tester.ExpectUniqueSample(
      "Glic.Instance.SidePanel.OpenSource",
      mojom::InvocationSource::kNavigationCapture, 1);

  // Simulate user input to prevent unbinding on tab switch.
  auto* instance =
      static_cast<GlicInstanceImpl*>(glic_service->GetInstanceForTab(tab1));
  ASSERT_TRUE(instance);
  instance->OnUserInputSubmitted(mojom::WebClientMode::kText,
                                 mojom::PromptType::kUnspecified);

  // 2. Create a background tab (Tab 2).
  int initial_tab_count =
      PlatformBrowserTest::browser()->tab_strip_model()->count();
  chrome::AddTabAt(PlatformBrowserTest::browser(), GURL("about:blank"), -1,
                   /*foreground=*/false);
  ASSERT_EQ(PlatformBrowserTest::browser()->tab_strip_model()->count(),
            initial_tab_count + 1);

  // 3. Switch to Tab 2. Tab 1's Glic should become inactive/hidden.
  PlatformBrowserTest::browser()->tab_strip_model()->ActivateTabAt(
      initial_tab_count);

  // 4. Switch back to Tab 1.
  PlatformBrowserTest::browser()->tab_strip_model()->ActivateTabAt(
      initial_tab_count - 1);

  // Wait for it to become visible again.
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return coordinator1->IsShowing(); }));

  // 5. Verify that NO duplicate OnOpen sample is recorded for Tab 1.
  histogram_tester.ExpectBucketCount(
      "Glic.Instance.SidePanel.OpenSource",
      mojom::InvocationSource::kNavigationCapture, 1);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceMetricsBrowserTest,
                       FloatyDetachAttachDetach) {
  base::HistogramTester histogram_tester;
  auto* glic_service = GlicKeyedServiceFactory::GetGlicKeyedService(
      PlatformBrowserTest::browser()->GetProfile());

  // 1. Open side panel in active tab (Tab 1).
  glic_service->ToggleUI(PlatformBrowserTest::browser(),
                         /*prevent_close=*/false,
                         mojom::InvocationSource::kOsButton);

  tabs::TabInterface* tab1 =
      PlatformBrowserTest::browser()->GetActiveTabInterface();
  ASSERT_TRUE(tab1);

  auto* instance =
      static_cast<GlicInstanceImpl*>(glic_service->GetInstanceForTab(tab1));
  ASSERT_TRUE(instance);

  // 2. Detach to Floaty.
  instance->Detach(*tab1);

  // Floaty logs OnOpen using kDetachAttachButton.
  histogram_tester.ExpectBucketCount(
      "Glic.Instance.Floaty.OpenSource",
      mojom::InvocationSource::kDetachAttachButton, 1);

  // 3. Attach floaty back to side panel. This deactivates Floaty and should
  // reset its flag.
  instance->Attach(tab1->GetHandle());

  // 4. Detach to Floaty AGAIN.
  instance->Detach(*tab1);

  // 5. Verify Floaty logged OnOpen again.
  histogram_tester.ExpectBucketCount(
      "Glic.Instance.Floaty.OpenSource",
      mojom::InvocationSource::kDetachAttachButton, 2);

  // 6. A turn submitted in the re-detached floaty is attributed to the floaty.
  instance->instance_metrics().OnUserInputSubmitted(
      mojom::WebClientMode::kAudio, mojom::PromptType::kAudio);
  instance->instance_metrics().OnResponseStarted();
  instance->instance_metrics().OnResponseStopped(
      mojom::ResponseStopCause::kUnknown);
  histogram_tester.ExpectUniqueSample("Glic.Turn.Source2",
                                      GlicTurnSource::kFloatyAudio, 1);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceMetricsBrowserTest,
                       FloatySwitchConversationLogsOnOpen) {
  base::HistogramTester histogram_tester;
  auto* glic_service = GlicKeyedServiceFactory::GetGlicKeyedService(
      PlatformBrowserTest::browser()->GetProfile());

  // 1. Open side panel.
  glic_service->ToggleUI(PlatformBrowserTest::browser(),
                         /*prevent_close=*/false,
                         mojom::InvocationSource::kOsButton);

  tabs::TabInterface* tab1 =
      PlatformBrowserTest::browser()->GetActiveTabInterface();
  ASSERT_TRUE(tab1);

  auto* instance =
      static_cast<GlicInstanceImpl*>(glic_service->GetInstanceForTab(tab1));
  ASSERT_TRUE(instance);

  // 2. Detach to Floaty.
  instance->Detach(*tab1);
  histogram_tester.ExpectBucketCount(
      "Glic.Instance.Floaty.OpenSource",
      mojom::InvocationSource::kDetachAttachButton, 1);

  // 3. Switch conversation on the instance.
  FloatingShowOptions floating_options{gfx::Rect(), tab1->GetHandle()};
  ShowOptions switch_options(floating_options);
  switch_options.invocation_source = mojom::InvocationSource::kOsHotkey;

  // Call SwitchConversation to test the specific fix.
  instance->SwitchConversation(switch_options, mojom::ConversationInfo::New(),
                               base::DoNothing());

  // 4. Verify Floaty logged OnOpen again for the new conversation.
  histogram_tester.ExpectTotalCount("Glic.Instance.Floaty.OpenSource", 2);
  histogram_tester.ExpectBucketCount(
      "Glic.Instance.Floaty.OpenSource",
      mojom::InvocationSource::kConversationSwitch, 1);
  histogram_tester.ExpectTotalCount("Glic.Instance.ReturnSource", 0);
}

class GlicInstanceMetricsBrowserTestWithTabGroups
    : public GlicInstanceMetricsBrowserTest {
 public:
  GlicInstanceMetricsBrowserTestWithTabGroups()
      : GlicInstanceMetricsBrowserTest({features::kGlicTabGroups}, {}) {}
};

// Verifies that when switching conversations in a tab group, the invocation
// source is set early on the group's shared instance and pre-open events are
// backfilled.
IN_PROC_BROWSER_TEST_F(GlicInstanceMetricsBrowserTestWithTabGroups,
                       SwitchConversationInTabGroup_InvocationSourceMetrics) {
  // Set up the tab group:
  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_TRUE(tab_list);

  tabs::TabInterface* tab1 = tab_list->GetActiveTab();
  ASSERT_TRUE(tab1);
  tabs::TabInterface* tab2 = CreateAndActivateTab(GURL("about:blank"));
  ASSERT_TRUE(tab2);
  ASSERT_NE(tab1, tab2);

  std::optional<tab_groups::TabGroupId> group_id =
      tab_list->CreateTabGroup({tab1->GetHandle(), tab2->GetHandle()});
  ASSERT_TRUE(group_id.has_value());

  // Register a conversation on the instance so that SwitchConversation()
  // creates a new target instance.
  ASSERT_TRUE(coordinator().ShowInstanceForTabGroup(group_id.value()));

  GlicInstanceImpl* first_instance = GetInstanceForTab(tab2);
  ASSERT_TRUE(first_instance);
  auto info1 = mojom::ConversationInfo::New();
  info1->conversation_id = "conv_1";
  first_instance->RegisterConversation(std::move(info1), base::DoNothing());

  // Keep tab2 active so tab1 (visited first by ShowForTabGroup) is inactive.
  // This serves as an extra check that the invocation source is properly set
  // regardless of the position of the tab in the group.
  ActivateTab(tab2);
  ASSERT_FALSE(tab1->IsActivated());
  ASSERT_TRUE(tab2->IsActivated());

  base::HistogramTester histogram_tester;
  auto info2 = mojom::ConversationInfo::New();
  info2->conversation_id = "conv_2";
  first_instance->SwitchConversation(ShowOptions::ForSidePanel(*tab2),
                                     std::move(info2), base::DoNothing());

  GlicInstanceImpl* second_instance = GetInstanceForTab(tab2);
  ASSERT_TRUE(second_instance);
  ASSERT_NE(first_instance, second_instance);
  EXPECT_EQ(GetInstanceForTab(tab1), second_instance);

  // Check that all expected metrics tied to the initial invocation source are
  // logged.
  histogram_tester.ExpectUniqueSample(
      "Glic.Instance.InitialInvocationSource",
      mojom::InvocationSource::kConversationSwitch, 1);
  for (GlicInstanceEvent event :
       {GlicInstanceEvent::kInstanceCreated,
        GlicInstanceEvent::kInstanceCreatedWithoutWarming,
        GlicInstanceEvent::kRegisterConversation, GlicInstanceEvent::kTabBound,
        GlicInstanceEvent::kOpen}) {
    histogram_tester.ExpectBucketCount(
        "Glic.InvocationSource.ConversationSwitch.HadEvent", event, 1);
    // ShowForTabGroup setting `Unsupported` for inactive tabs should not affect
    // the initial invocation source.
    histogram_tester.ExpectBucketCount(
        "Glic.InvocationSource.Unsupported.EventCounts", event, 0);
    histogram_tester.ExpectBucketCount(
        "Glic.InvocationSource.Unsupported.HadEvent", event, 0);
  }
  histogram_tester.ExpectBucketCount(
      "Glic.InvocationSource.ConversationSwitch.EventCounts",
      GlicInstanceEvent::kTabBound, 2);
  histogram_tester.ExpectUniqueSample(
      "Glic.Instance.ReturnSource",
      mojom::InvocationSource::kConversationSwitch, 1);
}

// Verifies that switching to an existing conversation in-place on an already
// visible blank instance (where
// `GlicInstanceCoordinatorImpl::SwitchConversation()` calls
// `RegisterConversation()` before `Show()`) records
// `Glic.Instance.ReturnSource` with
// `mojom::InvocationSource::kConversationSwitch`.
IN_PROC_BROWSER_TEST_F(GlicInstanceMetricsBrowserTest,
                       SwitchConversationInPlace_ReturnSource) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab);

  service()->ToggleUI(GetBrowser(),
                      /*prevent_close=*/false,
                      mojom::InvocationSource::kOsButton);

  GlicInstanceImpl* instance = GetInstanceForTab(tab);
  ASSERT_TRUE(instance);
  ASSERT_FALSE(instance->conversation_id().has_value());
  ASSERT_TRUE(base::test::RunUntil([&]() { return instance->IsShowing(); }));

  base::HistogramTester histogram_tester;
  auto info = mojom::ConversationInfo::New();
  info->conversation_id = "existing_conv";
  instance->SwitchConversation(ShowOptions::ForSidePanel(*tab), std::move(info),
                               base::DoNothing());

  EXPECT_EQ(GetInstanceForTab(tab), instance);
  EXPECT_EQ(instance->conversation_id(), "existing_conv");
  histogram_tester.ExpectUniqueSample(
      "Glic.Instance.ReturnSource",
      mojom::InvocationSource::kConversationSwitch, 1);
}

// Verifies that invoking a new instance on a background tab (e.g. via the tab
// context menu) sets the initial invocation source and backfills pre-open
// events before the tab is revealed.
IN_PROC_BROWSER_TEST_F(GlicInstanceMetricsBrowserTest,
                       InvokeOnBackgroundTab_InvocationSourceMetrics) {
  // Create an inactive background tab.
  tabs::TabInterface* background_tab = CreateBackgroundTab(GURL("about:blank"));
  ASSERT_TRUE(background_tab);
  ASSERT_FALSE(background_tab->IsActivated());

  // Simulate tab strip context menu's "Start new chat" action by invoking a new
  // conversation targeting the background tab.
  base::HistogramTester histogram_tester;
  GlicInvokeOptions options(Target(*background_tab, NewConversation{}),
                            mojom::InvocationSource::kTabContextMenu);
  service()->Invoke(std::move(options));

  GlicInstanceImpl* instance = GetInstanceForTab(background_tab);
  ASSERT_TRUE(instance);
  EXPECT_FALSE(instance->HasActiveEmbedder());

  histogram_tester.ExpectTotalCount("Glic.Instance.InitialInvocationSource", 0);
  for (GlicInstanceEvent event :
       {GlicInstanceEvent::kInstanceCreated,
        GlicInstanceEvent::kInstanceCreatedWithoutWarming,
        GlicInstanceEvent::kTabBound}) {
    histogram_tester.ExpectBucketCount(
        "Glic.InvocationSource.TabContextMenu.EventCounts", event, 1);
    histogram_tester.ExpectBucketCount(
        "Glic.InvocationSource.TabContextMenu.HadEvent", event, 1);
  }
  histogram_tester.ExpectBucketCount(
      "Glic.InvocationSource.TabContextMenu.EventCounts",
      GlicInstanceEvent::kOpen, 0);

  // Activate the background tab to reveal the panel - metrics should still be
  // attributed to TabContextMenu rather than ReshowInactive.
  ActivateTab(background_tab);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return instance->HasActiveEmbedder(); }));

  histogram_tester.ExpectUniqueSample("Glic.Instance.InitialInvocationSource",
                                      mojom::InvocationSource::kTabContextMenu,
                                      1);
  histogram_tester.ExpectBucketCount(
      "Glic.InvocationSource.TabContextMenu.EventCounts",
      GlicInstanceEvent::kOpen, 1);
  histogram_tester.ExpectBucketCount(
      "Glic.InvocationSource.TabContextMenu.HadEvent", GlicInstanceEvent::kOpen,
      1);
  histogram_tester.ExpectTotalCount(
      "Glic.InvocationSource.ReshowInactive.EventCounts", 0);
}

// Verifies that a hidden InvokeWithAutoSubmit (e.g. GlicPasswordChangeActuator
// with show_panel = false) sets the initial invocation source and backfills
// pre-open events before the panel is actually shown.
IN_PROC_BROWSER_TEST_F(GlicInstanceMetricsBrowserTest,
                       InvokeWithAutoSubmitHidden_InvocationSourceMetrics) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab);

  base::HistogramTester histogram_tester;
  GlicInvokeOptions options(Target(*tab, NewConversation{}),
                            mojom::InvocationSource::kPasswordChange);
  GlicInvokeWithAutoSubmitOptions auto_submit_options;
  auto_submit_options.show_panel = false;

  service()->InvokeWithAutoSubmit(GlicApiTestPasskeys::GetPassKey(),
                                  std::move(options),
                                  std::move(auto_submit_options));

  GlicInstanceImpl* instance = GetInstanceForTab(tab);
  ASSERT_TRUE(instance);
  EXPECT_FALSE(instance->IsShowing());

  histogram_tester.ExpectTotalCount("Glic.Instance.InitialInvocationSource", 0);
  for (GlicInstanceEvent event :
       {GlicInstanceEvent::kInstanceCreated,
        GlicInstanceEvent::kInstanceCreatedWithoutWarming,
        GlicInstanceEvent::kTabBound}) {
    histogram_tester.ExpectBucketCount(
        "Glic.InvocationSource.PasswordChange.EventCounts", event, 1);
    histogram_tester.ExpectBucketCount(
        "Glic.InvocationSource.PasswordChange.HadEvent", event, 1);
  }
  histogram_tester.ExpectBucketCount(
      "Glic.InvocationSource.PasswordChange.EventCounts",
      GlicInstanceEvent::kOpen, 0);

  // Opening the panel later via another source should preserve PasswordChange
  // as the initial invocation source.
  service()->ToggleUI(GetBrowser(),
                      /*prevent_close=*/false,
                      mojom::InvocationSource::kTopChromeButton);
  histogram_tester.ExpectUniqueSample("Glic.Instance.InitialInvocationSource",
                                      mojom::InvocationSource::kPasswordChange,
                                      1);
  histogram_tester.ExpectBucketCount(
      "Glic.InvocationSource.PasswordChange.EventCounts",
      GlicInstanceEvent::kOpen, 1);
  histogram_tester.ExpectBucketCount(
      "Glic.InvocationSource.PasswordChange.HadEvent", GlicInstanceEvent::kOpen,
      1);
  histogram_tester.ExpectTotalCount(
      "Glic.InvocationSource.TopChromeButton.EventCounts", 0);
}

constexpr base::TimeDelta kInactivityTimeoutMs = base::Milliseconds(45);
constexpr base::TimeDelta kHiddenTimeoutMs = base::Milliseconds(30);
constexpr base::TimeDelta kStartTimerMs = base::Milliseconds(5);
constexpr base::TimeDelta kDebounceTimeoutMs = base::Milliseconds(1);

class GlicInstanceMetricsSessionBrowserTest : public GlicBrowserTest {
 public:
  GlicInstanceMetricsSessionBrowserTest() {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {
            {features::kGlicMetricsSession,
             {{features::kGlicMetricsSessionInactivityTimeout.name,
               base::NumberToString(kInactivityTimeoutMs.InMilliseconds()) +
                   "ms"},
              {features::kGlicMetricsSessionHiddenTimeout.name,
               base::NumberToString(kHiddenTimeoutMs.InMilliseconds()) + "ms"},
              {features::kGlicMetricsSessionStartTimeout.name,
               base::NumberToString(kStartTimerMs.InMilliseconds()) + "ms"},
              {features::kGlicMetricsSessionRestartDebounceTimer.name,
               base::NumberToString(kDebounceTimeoutMs.InMilliseconds()) +
                   "ms"}}},
        },
        {});
  }
  ~GlicInstanceMetricsSessionBrowserTest() override = default;

 protected:
  base::HistogramTester histogram_tester_;
  base::UserActionTester user_action_tester_;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicInstanceMetricsSessionBrowserTest,
                       InstanceCreatedRecordsUserAction) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));
  EXPECT_EQ(user_action_tester_.GetActionCount("Glic.Instance.Created"), 1);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceMetricsSessionBrowserTest,
                       InstanceCreatedAndHiddenRecordsOpenDuration) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));
  instance->CloseAllEmbedders({});
  ASSERT_OK(RunUntilEqual<size_t>(
      [this]() {
        return histogram_tester_
            .GetAllSamples("Glic.Instance.SidePanel.OpenDuration")
            .size();
      },
      1u, "Timeout waiting for OpenDuration sample"));
}

IN_PROC_BROWSER_TEST_F(GlicInstanceMetricsSessionBrowserTest,
                       SessionEndsWhenHidden) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));
  ASSERT_OK(WaitForUserActionCount(user_action_tester_,
                                   "Glic.Instance.Session.Start", 1));
  instance->CloseAllEmbedders({});
  ASSERT_OK(WaitForGlicClose(instance));
  // Session should end after hidden timeout.
  ASSERT_OK(WaitForUserActionCount(user_action_tester_,
                                   "Glic.Instance.Session.End", 1));
  EXPECT_EQ(
      histogram_tester_.GetAllSamples("Glic.Instance.SidePanel.OpenDuration")
          .size(),
      1u);
  EXPECT_EQ(histogram_tester_.GetBucketCount(
                "Glic.Instance.Session.EndReason",
                GlicMultiInstanceSessionEndReason::kHidden),
            1);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceMetricsBrowserTest, FreShownAndDismissed) {
  base::UserActionTester user_action_tester;

  ToggleGlicForActiveTab();
  ASSERT_OK_AND_ASSIGN(auto* instance, WaitForGlicOpen());
  ASSERT_OK(WaitForGlicClient(instance));
  ToggleGlicForActiveTab();
  ASSERT_OK(WaitForGlicClose(instance));

  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Fre.Shown"), 1);
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Onboarding.OptInAccept"),
            0);
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Fre.Dismissed"), 1);
}

}  // namespace
}  // namespace glic
