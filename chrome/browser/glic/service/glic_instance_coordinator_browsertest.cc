// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Note: Avoid using RunTestSequence unless absolutely necessary. Simple
// synchronous operations should be called directly to keep tests easy to read
// and debug. When waiting is required, `base::test::RunUntil` is usually
// sufficient and simpler than a full `RunTestSequence`.

#include <memory>
#include <string_view>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/memory_coordinator/memory_coordinator_features.h"
#include "base/memory_coordinator/utils.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/glic/common/instance_independent_hotkey_manager.h"
#include "chrome/browser/glic/experimental_triggering/glic_experimental_triggering_manager.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/glic_pref_names_internal.h"
#include "chrome/browser/glic/glic_tab_restore_data.h"
#include "chrome/browser/glic/host/glic.mojom-shared.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/host/glic_web_client_access.h"
#include "chrome/browser/glic/host/glic_web_contents_manager.h"
#include "chrome/browser/glic/host/glic_web_contents_warming_pool.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/glic_side_panel_coordinator.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/glic/service/glic_instance_coordinator_impl.h"
#include "chrome/browser/glic/service/glic_instance_helper.h"
#include "chrome/browser/glic/service/glic_instance_impl.h"
#include "chrome/browser/glic/service/glic_invoke_handler.h"
#include "chrome/browser/glic/service/glic_invoke_task.h"
#include "chrome/browser/glic/service/glic_ui_types.h"
#include "chrome/browser/glic/service/glic_wayfinding_controller.h"
#include "chrome/browser/glic/service/metrics/glic_instance_helper_metrics.h"
#include "chrome/browser/glic/service/metrics/glic_invoke_metrics.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/glic/test_support/glic_histogram_tester.h"
#include "chrome/browser/glic/widget/glic_floating_ui.h"
#include "chrome/browser/profiles/keep_alive/profile_keep_alive_types.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/common/chrome_features.h"
#include "components/critical_actions/core/browser/features.h"
#include "components/enterprise/browser/reporting/common_pref_names.h"
#include "components/enterprise/browser/reporting/reporting_features.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/keep_alive_registry/keep_alive_registry.h"
#include "components/keep_alive_registry/keep_alive_types.h"
#include "components/keep_alive_registry/scoped_keep_alive.h"
#include "components/optimization_guide/core/feature_registry/feature_registration.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "components/user_education/common/feature_promo/feature_promo_controller.h"
#include "components/user_education/common/feature_promo/feature_promo_result.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/memory_coordinator_browsertest_util.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "printing/buildflags/buildflags.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "ui/base/base_window.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/point_conversions.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "components/sessions/core/tab_restore_service.h"
#else
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/side_panel/side_panel.h"
#include "chrome/common/pref_names.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/user_education/mock_browser_user_education_interface.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/unowned_user_data/user_data_factory.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/test/widget_activation_waiter.h"
#include "ui/views/view_guard.h"
#include "ui/views/view_tracker.h"
#endif

#if BUILDFLAG(ENABLE_PRINT_PREVIEW)
#include "chrome/browser/printing/browser_printing_context_factory_for_test.h"
#include "chrome/browser/printing/print_view_manager.h"
#include "printing/backend/test_print_backend.h"  // nogncheck
#include "printing/printing_context.h"
#endif

namespace glic {

namespace {

[[nodiscard]] TestResult<> WaitForWebContentsSizeToMatchPanel(
    GlicInstanceImpl* instance) {
  if (!instance) {
    return base::unexpected("GlicInstance is null");
  }
  bool success = base::test::RunUntil([&]() {
    auto* wc = instance->host().active_web_contents();
    return wc && wc->GetRenderWidgetHostView() &&
           !instance->GetPanelSize().IsEmpty() &&
           wc->GetRenderWidgetHostView()->GetVisibleViewportSize() ==
               instance->GetPanelSize();
  });
  if (!success) {
    std::stringstream ss;
    auto* wc = instance->host().active_web_contents();
    auto* rwhv = wc ? wc->GetRenderWidgetHostView() : nullptr;
    ss << "Timed out waiting for WebContents size to match panel size. "
       << "Panel size: " << instance->GetPanelSize().ToString()
       << ", Viewport size: "
       << (rwhv ? rwhv->GetVisibleViewportSize().ToString() : "null RWHV");
    return base::unexpected(ss.str());
  }
  return base::ok();
}

}  // namespace

class GlicInstanceCoordinatorBrowserTest
    : public GlicBrowserTestMixin<PlatformBrowserTest> {
 public:
  GlicInstanceCoordinatorBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {
            {features::kGlicDaisyChainNewTabs, {}},
            {features::kGlicWebContentsWarming,
             {
                 // Speeds up tests to have quicker warming.
                 {features::kGlicWebContentsWarmingDelay.name, "2s"},
             }},
            {enterprise_reporting::kGeminiInChromeUsageReporting, {}},
        },
        /*disabled_features=*/{});
  }
  ~GlicInstanceCoordinatorBrowserTest() override = default;

  void SetUpOnMainThread() override {
    GlicBrowserTestMixin::SetUpOnMainThread();
  }

  void RestoreMostRecentTab() {
#if BUILDFLAG(IS_ANDROID)
    TabModel* tab_model = static_cast<TabModel*>(GetTabListInterface());
    sessions::LiveTabContext* live_tab_context = tab_model->GetLiveTabContext();
    sessions::TabRestoreService* service =
        TabRestoreServiceFactory::GetForProfile(GetProfile());
    service->RestoreMostRecentEntry(live_tab_context);
#else
    chrome::RestoreTab(PlatformBrowserTest::browser());
#endif
  }

 protected:
  static InvokeWithAutoSubmitPasskey GetPassKey() {
    return InvokeWithAutoSubmitPasskeyProvider::GetPassKey();
  }

  tabs::TabInterface* OpenBookmarkTab() {
    GlicTestTabAddedWaiter waiter(GetProfile());
#if BUILDFLAG(IS_ANDROID)
    TabListInterface* tab_list = GetTabListInterface();
    TabModel* tab_model = static_cast<TabModel*>(tab_list);
    std::unique_ptr<content::WebContents> web_contents =
        content::WebContents::Create(
            content::WebContents::CreateParams(GetProfile()));
    web_contents->GetController().LoadURL(
        GURL("about:blank"), content::Referrer(),
        ui::PAGE_TRANSITION_AUTO_BOOKMARK, std::string());
    tabs::TabInterface* tab = tab_model->CreateTab(
        nullptr, std::move(web_contents), -1,
        TabModel::TabLaunchType::FROM_BOOKMARK_BAR_BACKGROUND, false);
    tab_model->ActivateTab(tab->GetHandle());
#else
    NavigateParams params(PlatformBrowserTest::browser(), GURL("about:blank"),
                          ui::PAGE_TRANSITION_AUTO_BOOKMARK);
    params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
    Navigate(&params);
#endif
    return waiter.Wait();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest, InitialState) {
  EXPECT_EQ(coordinator().GetInstances().size(), 0u);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       ToggleCreatesInstance) {
  ToggleGlicForActiveTab();
  auto result = WaitForGlicOpen();
  EXPECT_OK(result);
  auto* instance = result.value();
  EXPECT_OK(
      WaitForActiveContentsVisibility(instance, content::Visibility::VISIBLE));
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       ToggleAndShowNoOpWhenButtonDisallowed) {
  GetProfile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));
  ASSERT_FALSE(GlicEnabling::ShouldShowGlicButton(GetProfile()));

  BrowserWindowInterface* browser =
      GetTabListInterface()->GetActiveTab()->GetBrowserWindowInterface();
  coordinator().Toggle(browser, /*prevent_close=*/false,
                       mojom::InvocationSource::kTopChromeButton);
  coordinator().Show(browser, mojom::InvocationSource::kTopChromeButton);

  EXPECT_FALSE(coordinator().IsAnyPanelShowing());
  EXPECT_TRUE(coordinator().GetInstances().empty());
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       InvokeFinishedCallbackRunsAfterInvoke) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  base::RunLoop run_loop;
  bool invoking_when_finished = true;
  base::CallbackListSubscription subscription =
      coordinator().AddInvokeFinishedCallback(base::BindLambdaForTesting([&]() {
        GlicInstance* instance = coordinator().GetInstanceImplForTab(tab);
        invoking_when_finished = instance && instance->IsInvoking();
        run_loop.Quit();
      }));

  GlicInvokeOptions options(Target(*tab),
                            mojom::InvocationSource::kTopChromeButton);
  coordinator().Invoke(std::move(options));
  run_loop.Run();

  EXPECT_FALSE(invoking_when_finished);
}

// ClearPrimaryAccount is not supported on ChromeOS.
#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_SignOutClosesAllInstances DISABLED_SignOutClosesAllInstances
#else
#define MAYBE_SignOutClosesAllInstances SignOutClosesAllInstances
#endif
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       MAYBE_SignOutClosesAllInstances) {
  ASSERT_OK(OpenGlicForActiveTab());
  EXPECT_EQ(coordinator().GetInstances().size(), 1u);

  auto* identity_manager = IdentityManagerFactory::GetForProfile(GetProfile());
  ASSERT_TRUE(identity_manager);

  if (!identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin)) {
    signin::MakePrimaryAccountAvailable(identity_manager, "test@gmail.com",
                                        signin::ConsentLevel::kSignin);
  }

  signin::ClearPrimaryAccount(identity_manager);

  EXPECT_EQ(coordinator().GetInstances().size(), 0u);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest, CloseHidesInstance) {
  ToggleGlicForActiveTab();
  ASSERT_OK_AND_ASSIGN(auto* instance, WaitForGlicOpen());

  PreventDeletionOnClose(instance, "test_conversation");
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK(CloseGlicForTabAndWait(tab));
  EXPECT_FALSE(instance->IsShowing());
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       KeptBoundWhenClosed) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK(OpenGlicForActiveTab());

  // Do not submit any input.

  // Close Glic for the tab.
  ASSERT_OK(CloseGlicForTabAndWait(tab));

  // It should NOT unbind from the tab.
  auto* instance = GetInstanceForTab(tab);
  ASSERT_TRUE(instance);
  EXPECT_EQ(GetContentsVisibility(instance), content::Visibility::HIDDEN);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       NewTabDaisyChaining) {
  GetProfile()->GetPrefs()->SetBoolean(
      glic::prefs::kGlicKeepSidepanelOpenOnNewTabsEnabled, true);

  ASSERT_OK(OpenGlicForActiveTab());

  tabs::TabInterface* tab1 = GetTabListInterface()->GetActiveTab();
  tabs::TabInterface* tab2 = CreateUserInitiatedTab(GURL("about:blank"));

  EXPECT_TRUE(GetInstanceForTab(tab1));
  auto* tab2_instance = coordinator().GetInstanceImplForTab(tab2);
  EXPECT_TRUE(tab2_instance);
  EXPECT_NE(GetInstanceForTab(tab1), tab2_instance);
  EXPECT_OK(WaitForEmbedderActivationOrPeek(tab2_instance, tab2));

  GetProfile()->GetPrefs()->SetBoolean(
      glic::prefs::kGlicKeepSidepanelOpenOnNewTabsEnabled, false);
  tabs::TabInterface* tab3 = CreateUserInitiatedTab(GURL("about:blank"));
  EXPECT_FALSE(GetInstanceForTab(tab3));
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       CreateTabWithoutShowingSidePanel) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  tabs::TabInterface* original_tab = GetTabListInterface()->GetActiveTab();
  EXPECT_TRUE(GetInstanceForTab(original_tab));

  GlicTestTabAddedWaiter waiter(GetProfile());
  instance->CreateTab(GetSimpleTestUrl(),
                      /*open_in_background=*/false, std::nullopt,
                      base::DoNothing(), /*show_side_panel=*/false);
  tabs::TabInterface* new_tab = waiter.Wait();
  ASSERT_TRUE(new_tab);

  EXPECT_NE(original_tab, new_tab);
  // With show_side_panel = false, the new tab is bound to the instance,
  // but the side panel is not shown on the newly created tab.
  EXPECT_EQ(GetInstanceForTab(new_tab), instance);
  EXPECT_NE(instance->GetActiveEmbedderTabForTesting(), new_tab);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       TabContentsDaisyChaining) {
  // TODO(crbug.com/498990943): Failing on builder "android-11-x86-rel"
  SKIP_TEST_FOR_NON_DESKTOP_ANDROID();
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  tabs::TabInterface* tab1 = GetTabListInterface()->GetActiveTab();

  // Case 1: Ctrl+Click (New Tab)
  {
    GlicTestTabAddedWaiter waiter(GetProfile());
    SimulateLinkClick(tab1, /*ctrl_key=*/true, /*shift_key=*/false);
    tabs::TabInterface* tab2 = waiter.Wait();

    EXPECT_EQ(instance, coordinator().GetInstanceImplForTab(tab2));
    EXPECT_TRUE(tab1->IsActivated());

    // Verify side panel state for the background tab.
    EXPECT_OK(WaitForSidePanelState(
        tab2, GlicSidePanelCoordinator::State::kBackgrounded));

    // Activate the background tab and verify it is shown.
    tab2->GetContents()->GetDelegate()->ActivateContents(tab2->GetContents());
    ASSERT_OK(WaitForEmbedderActivationOrPeek(instance, tab2));
    // Verify focus stays on the page contents, not the side panel.
    EXPECT_FALSE(instance->HasFocus());
  }

  // Case 2: Shift+Click (New Window)
  {
    GlicTestTabAddedWaiter waiter(GetProfile());
    GetTabListInterface()->ActivateTab(tab1->GetHandle());
    SimulateLinkClick(tab1, /*ctrl_key=*/false, /*shift_key=*/true);

    tabs::TabInterface* tab3 = waiter.Wait();
    auto* new_window = tab3->GetBrowserWindowInterface();
    new_window->GetWindow()->Activate();

    EXPECT_EQ(instance, GetInstanceForTab(tab3));
    EXPECT_EQ(TabListInterface::From(new_window)->GetActiveTab(), tab3);
    ASSERT_OK(WaitForEmbedderActivationOrPeek(instance, tab3));
    // Focus should be on the new window's page contents.
    EXPECT_FALSE(instance->HasFocus());
  }

  // Case 3: Ctrl+Shift+Click (Foreground Tab)
  {
    GlicTestTabAddedWaiter waiter(GetProfile());
    tab1->GetBrowserWindowInterface()->GetWindow()->Activate();
    GetTabListInterface()->ActivateTab(tab1->GetHandle());
    SimulateLinkClick(tab1, /*ctrl_key=*/true, /*shift_key=*/true);
    tabs::TabInterface* tab4 = waiter.Wait();

    EXPECT_EQ(instance, GetInstanceForTab(tab4));
    EXPECT_EQ(GetTabListInterface()->GetActiveTab(), tab4);
    ASSERT_OK(WaitForEmbedderActivationOrPeek(instance, tab4));
    // Focus should be on the new foreground tab's page contents.
    EXPECT_FALSE(instance->HasFocus());
  }
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       BookmarkDaisyChaining) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());

  // Simulate opening a bookmark in a new foreground tab.
  tabs::TabInterface* tab2_result = OpenBookmarkTab();
  ASSERT_TRUE(tab2_result);

  EXPECT_EQ(instance, coordinator().GetInstanceImplForTab(tab2_result));
  EXPECT_OK(WaitForEmbedderActivationOrPeek(instance, tab2_result));
}

// Glic floaty and live modes are not supported on Android.
#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       SidePanelActivationStopsFloatyListening) {
  // Open floaty and start listening
  coordinator().Toggle(/*browser=*/nullptr, /*prevent_close=*/true,
                       mojom::InvocationSource::kTopChromeButton);
  GlicInstanceImpl* floaty_instance =
      static_cast<GlicInstanceImpl*>(coordinator().GetActiveInstance());
  ASSERT_TRUE(floaty_instance);
  ASSERT_TRUE(floaty_instance->IsDetached());

  floaty_instance->host().OnMicrophoneStatusChanged(
      mojom::MicrophoneStatus::kListening);
  EXPECT_EQ(floaty_instance->host().microphone_status(),
            mojom::MicrophoneStatus::kListening);

  // Now open a new side panel
  tabs::TabInterface* tab2 =
      GetTabListInterface()->OpenTab(GURL("about:blank"), -1);
  GetTabListInterface()->ActivateTab(tab2->GetHandle());

  coordinator().Toggle(tab2->GetBrowserWindowInterface(),
                       /*prevent_close=*/true,
                       mojom::InvocationSource::kTopChromeButton);
  ASSERT_OK_AND_ASSIGN(auto side_panel_instance, WaitForGlicOpen(tab2));
  ASSERT_EQ(side_panel_instance->GetPanelState()->kind,
            mojom::PanelStateKind::kAttached);

  // Manually activate the side panel
  side_panel_instance->OnEmbedderWindowActivationChanged(true);
  EXPECT_EQ(coordinator().GetActiveInstance(), side_panel_instance);

  // Verify that Floaty has stopped listening
  floaty_instance->host().OnMicrophoneStatusChanged(
      mojom::MicrophoneStatus::kNotListening);
  EXPECT_EQ(floaty_instance->host().microphone_status(),
            mojom::MicrophoneStatus::kNotListening);
}
#endif

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       ShowOpensPanelAndDoesNotClose) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  coordinator().Show(tab->GetBrowserWindowInterface(),
                     mojom::InvocationSource::kTopChromeButton);
  ASSERT_OK_AND_ASSIGN(auto instance, WaitForGlicOpen(tab));
  EXPECT_TRUE(instance->IsShowing());

  // Calling Show again when already showing should leave the panel open.
  coordinator().Show(tab->GetBrowserWindowInterface(),
                     mojom::InvocationSource::kTopChromeButton);
  EXPECT_TRUE(instance->IsShowing());

  // Calling ShowUI on GlicKeyedService should also leave the panel open.
  GlicKeyedService::Get(GetProfile())
      ->ShowUI(tab->GetBrowserWindowInterface(),
               mojom::InvocationSource::kTopChromeButton);
  EXPECT_TRUE(instance->IsShowing());
}

// Flaky test. crbug.com/498990943
IN_PROC_BROWSER_TEST_F(
    GlicInstanceCoordinatorBrowserTest,
    DISABLED_TabContentsDaisyChainingSuppressedWhenUnifiedFreInProgress) {
  SetFRECompletion(GetProfile(), prefs::FreStatus::kIncomplete);
  ASSERT_OK(OpenGlicForActiveTab());
  tabs::TabInterface* tab1 = GetTabListInterface()->GetActiveTab();

  // Try to daisy chain via Page Contents
  {
    GlicTestTabAddedWaiter waiter(GetProfile());
    SimulateLinkClick(tab1, /*ctrl_key=*/true, /*shift_key=*/false);
    tabs::TabInterface* tab2 = waiter.Wait();

    GlicInstance* tab2_instance = GetInstanceForTab(tab2);

    // Verify daisy chaining did not occur
    EXPECT_EQ(nullptr, tab2_instance);
  }
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       WebClientLinkClickDaisyChaining) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());

  // Case 1: Create Foreground Tab
  {
    GlicTestTabAddedWaiter waiter(GetProfile());
    instance->CreateTab(GetSimpleTestUrl(),
                        /*open_in_background=*/false,
                        /*window_id=*/std::nullopt, base::DoNothing());
    tabs::TabInterface* tab2 = waiter.Wait();

    EXPECT_EQ(instance, GetInstanceForTab(tab2));
    EXPECT_OK(WaitForEmbedderActivationOrPeek(instance, tab2));
    EXPECT_EQ(GetTabListInterface()->GetActiveTab(), tab2);
    // The glic embedder should not have focus when daisy chaining
    EXPECT_FALSE(instance->HasFocus());
  }

  // Case 2: Create Background Tab
  {
    GlicTestTabAddedWaiter waiter(GetProfile());
    instance->CreateTab(GetSimpleTestUrl(),
                        /*open_in_background=*/true,
                        /*window_id=*/std::nullopt, base::DoNothing());
    tabs::TabInterface* tab3 = waiter.Wait();

    EXPECT_EQ(instance, GetInstanceForTab(tab3));
    // Active tab should still be previously active tab (tab2)
    EXPECT_NE(GetTabListInterface()->GetActiveTab(), tab3);

    EXPECT_OK(WaitForSidePanelState(
        tab3, GlicSidePanelCoordinator::State::kBackgrounded));

    ActivateTab(tab3);
    EXPECT_OK(WaitForEmbedderActivationOrPeek(instance, tab3));
  }
}

class GlicInstanceCoordinatorTutorialMarketingBrowserTest
    : public GlicInstanceCoordinatorBrowserTest {
 public:
  GlicInstanceCoordinatorTutorialMarketingBrowserTest() {
    marketing_server_.ServeFilesFromSourceDirectory("chrome/test/data");
  }

  void SetUp() override {
    ASSERT_TRUE(marketing_server_.InitializeAndListen());
    marketing_feature_list_.InitAndEnableFeatureWithParameters(
        features::kGlicMarketingAutoOpen,
        {{features::kGlicMarketingAutoOpenAllowlistedUrlsParam,
          marketing_server_.GetURL("/title1.html").spec()}});
    GlicInstanceCoordinatorBrowserTest::SetUp();
  }

  void SetUpOnMainThread() override {
    marketing_server_.StartAcceptingConnections();
    GlicInstanceCoordinatorBrowserTest::SetUpOnMainThread();
  }

 protected:
  net::test_server::EmbeddedTestServer marketing_server_;

 private:
  base::test::ScopedFeatureList marketing_feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    GlicInstanceCoordinatorTutorialMarketingBrowserTest,
    WebClientLinkClickDaisyChainingDuringOnboardingForTutorialUrl) {
  SetFRECompletion(GetProfile(), prefs::FreStatus::kIncomplete);
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());

  // Case 1: Non-tutorial URL during onboarding is suppressed from daisy
  // chaining and opened in the background.
  {
    GlicTestTabAddedWaiter waiter(GetProfile());
    instance->CreateTab(GetSimpleTestUrl(),
                        /*open_in_background=*/false,
                        /*window_id=*/std::nullopt, base::DoNothing());
    tabs::TabInterface* tab = waiter.Wait();
    EXPECT_EQ(nullptr, GetInstanceForTab(tab));
    EXPECT_NE(GetTabListInterface()->GetActiveTab(), tab);
    ASSERT_TRUE(content::WaitForLoadStop(tab->GetContents()));
  }

  // Case 2: Marketing URL without ?source=zss during onboarding is
  // suppressed from daisy chaining and opened in the background.
  {
    GURL marketing_url_without_zss = marketing_server_.GetURL("/title1.html");
    GlicTestTabAddedWaiter waiter(GetProfile());
    instance->CreateTab(marketing_url_without_zss,
                        /*open_in_background=*/false,
                        /*window_id=*/std::nullopt, base::DoNothing());
    tabs::TabInterface* tab = waiter.Wait();
    EXPECT_EQ(nullptr, GetInstanceForTab(tab));
    EXPECT_NE(GetTabListInterface()->GetActiveTab(), tab);
    ASSERT_TRUE(content::WaitForLoadStop(tab->GetContents()));
  }

  // Case 3: Allowlisted marketing URL with ?source=zss bypasses onboarding
  // suppression and remains bound to the daisy-chained instance after commit.
  {
    GetProfile()->GetPrefs()->SetInteger(prefs::kGlicMarketingAutoOpenCount, 0);
    GURL allowlisted_url = marketing_server_.GetURL("/title1.html?source=zss");
    GlicTestTabAddedWaiter waiter(GetProfile());
    instance->CreateTab(allowlisted_url,
                        /*open_in_background=*/false,
                        /*window_id=*/std::nullopt, base::DoNothing());
    tabs::TabInterface* tab = waiter.Wait();

    ASSERT_TRUE(content::WaitForLoadStop(tab->GetContents()));
    EXPECT_EQ(instance, GetInstanceForTab(tab));
    EXPECT_EQ(0, GetProfile()->GetPrefs()->GetInteger(
                     prefs::kGlicMarketingAutoOpenCount));
    EXPECT_OK(
        WaitForSidePanelState(tab, GlicSidePanelCoordinator::State::kShown));
    EXPECT_OK(WaitForActiveEmbedderToMatchTab(instance, tab));
    EXPECT_EQ(GetTabListInterface()->GetActiveTab(), tab);
  }
}

class GlicInstanceCoordinatorDaisyChainingSuppressionBaseBrowserTest
    : public GlicInstanceCoordinatorBrowserTest {
 public:
  void SetUpOnMainThread() override {
    // TODO(crbug.com/498990943): Failing/flaky on non-desktop Android
    // (SimulateLinkClick and tab-switching/bottom-sheet dismissal).
    SKIP_TEST_FOR_NON_DESKTOP_ANDROID();
    GlicInstanceCoordinatorBrowserTest::SetUpOnMainThread();
  }

 protected:
  [[nodiscard]] TestResult<GlicInstanceImpl*> InvokePromotionPageForTab(
      tabs::TabInterface* tab) {
    GlicInvokeOptions options(mojom::InvocationSource::kPromotionPage);
    options.target = Target(*tab, NewConversation());
    options.fre_override = mojom::FreOverride::kTrustFirstInline;
    options.feature_mode = mojom::FeatureMode::kPromotionPage;
    GlicKeyedService::Get(GetProfile())->Invoke(std::move(options));
    ASSIGN_OR_RETURN(GlicInstanceImpl * instance, WaitForGlicOpen(tab));
    RETURN_IF_ERROR(WaitForGlicClient(instance));
    return instance;
  }

  tabs::TabInterface* OpenLinkTabFrom(tabs::TabInterface* tab) {
    GetTabListInterface()->ActivateTab(tab->GetHandle());
    GlicTestTabAddedWaiter waiter(GetProfile());
    SimulateLinkClick(tab, /*ctrl_key=*/true, /*shift_key=*/false);
    return waiter.Wait();
  }
};

class GlicInstanceCoordinatorDaisyChainingSuppressionBrowserTest
    : public GlicInstanceCoordinatorDaisyChainingSuppressionBaseBrowserTest {
 public:
  GlicInstanceCoordinatorDaisyChainingSuppressionBrowserTest() {
    promo_feature_list_.InitAndEnableFeature(
        features::kGlicDisableDaisyChainingFromPromotionPage);
  }

 private:
  base::test::ScopedFeatureList promo_feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    GlicInstanceCoordinatorDaisyChainingSuppressionBrowserTest,
    SuppressedUntilPromptSubmitted) {
  tabs::TabInterface* tab1 = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance,
                       InvokePromotionPageForTab(tab1));

  // New-tab, link-click, and bookmark daisy chaining are suppressed while
  // unprompted.
  tabs::TabInterface* unprompted_new_tab =
      CreateUserInitiatedTab(GURL("about:blank"));
  EXPECT_EQ(nullptr, GetInstanceForTab(unprompted_new_tab));

  EXPECT_EQ(nullptr, GetInstanceForTab(OpenLinkTabFrom(tab1)));

  GetTabListInterface()->ActivateTab(tab1->GetHandle());
  EXPECT_EQ(nullptr, GetInstanceForTab(OpenBookmarkTab()));

  // Submitting a prompt re-enables all carry-over daisy chaining paths.
  GetTabListInterface()->ActivateTab(tab1->GetHandle());
  SimulateUserInputSubmitted(instance);

  tabs::TabInterface* prompted_new_tab =
      CreateUserInitiatedTab(GURL("about:blank"));
  EXPECT_NE(nullptr, GetInstanceForTab(prompted_new_tab));
  EXPECT_OK(WaitForSidePanelState(prompted_new_tab,
                                  GlicSidePanelCoordinator::State::kShown));

  EXPECT_EQ(instance, GetInstanceForTab(OpenLinkTabFrom(tab1)));

  GetTabListInterface()->ActivateTab(tab1->GetHandle());
  EXPECT_EQ(instance, GetInstanceForTab(OpenBookmarkTab()));
}

IN_PROC_BROWSER_TEST_F(
    GlicInstanceCoordinatorDaisyChainingSuppressionBrowserTest,
    SuppressedUntilGuestUserInteraction) {
  tabs::TabInterface* tab1 = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance,
                       InvokePromotionPageForTab(tab1));

  // Programmatic focus does not count as direct user interaction.
  content::WebContents* guest = instance->host().web_client_contents();
  ASSERT_NE(nullptr, guest);
  guest->Focus();
  EXPECT_TRUE(instance->ShouldSuppressDaisyChaining());

  tabs::TabInterface* unprompted_new_tab =
      CreateUserInitiatedTab(GURL("about:blank"));
  EXPECT_EQ(nullptr, GetInstanceForTab(unprompted_new_tab));

  EXPECT_EQ(nullptr, GetInstanceForTab(OpenLinkTabFrom(tab1)));

  // Direct user interaction inside the guest panel clears suppression without
  // submitting a prompt.
  GetTabListInterface()->ActivateTab(tab1->GetHandle());
  SimulateGuestUserInteraction(instance);
  EXPECT_FALSE(instance->ShouldSuppressDaisyChaining());

  // Re-showing with kPromotionPage after direct panel interaction must not
  // re-enable suppression even when no prompt has been submitted.
  coordinator().Toggle(tab1->GetBrowserWindowInterface(),
                       /*prevent_close=*/true,
                       mojom::InvocationSource::kPromotionPage);
  EXPECT_FALSE(instance->ShouldSuppressDaisyChaining());

  tabs::TabInterface* interacted_new_tab =
      CreateUserInitiatedTab(GURL("about:blank"));
  EXPECT_NE(nullptr, GetInstanceForTab(interacted_new_tab));
  EXPECT_OK(WaitForSidePanelState(interacted_new_tab,
                                  GlicSidePanelCoordinator::State::kShown));

  EXPECT_EQ(instance, GetInstanceForTab(OpenLinkTabFrom(tab1)));

  GetTabListInterface()->ActivateTab(tab1->GetHandle());
  EXPECT_EQ(instance, GetInstanceForTab(OpenBookmarkTab()));
}

IN_PROC_BROWSER_TEST_F(
    GlicInstanceCoordinatorDaisyChainingSuppressionBrowserTest,
    ImplicitReshowPreservesSuppressionAndExplicitInvocationClearsIt) {
  tabs::TabInterface* tab1 = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance,
                       InvokePromotionPageForTab(tab1));

  // Register a conversation without submitting user input so closing the panel
  // does not delete the instance, while keeping suppression intact.
  RegisterConversation(instance, "promo_conversation");
  EXPECT_TRUE(instance->ShouldSuppressDaisyChaining());

  // Closing and reshowing via an implicit source preserves suppression.
  instance->CloseAllEmbedders({});
  ASSERT_OK(WaitForGlicClose(instance));
  coordinator().Toggle(tab1->GetBrowserWindowInterface(),
                       /*prevent_close=*/true,
                       mojom::InvocationSource::kTabRestore);
  ASSERT_OK(WaitForGlicOpen(tab1));
  EXPECT_TRUE(instance->ShouldSuppressDaisyChaining());

  tabs::TabInterface* implicit_new_tab =
      CreateUserInitiatedTab(GURL("about:blank"));
  EXPECT_EQ(nullptr, GetInstanceForTab(implicit_new_tab));

  // Returning to `tab1` triggers an implicit `kReshowInactive` Show(), which
  // also preserves suppression.
  GetTabListInterface()->ActivateTab(tab1->GetHandle());
  ASSERT_OK(WaitForActiveEmbedderToMatchTab(instance, tab1));
  EXPECT_TRUE(instance->ShouldSuppressDaisyChaining());
  EXPECT_EQ(nullptr, GetInstanceForTab(OpenLinkTabFrom(tab1)));

  // Closing and explicitly reopening via toolbar button clears suppression.
  GetTabListInterface()->ActivateTab(tab1->GetHandle());
  instance->CloseAllEmbedders({});
  ASSERT_OK(WaitForGlicClose(instance));
  coordinator().Toggle(tab1->GetBrowserWindowInterface(),
                       /*prevent_close=*/true,
                       mojom::InvocationSource::kTopChromeButton);
  ASSERT_OK(WaitForGlicOpen(tab1));
  EXPECT_FALSE(instance->ShouldSuppressDaisyChaining());

  // A subsequent `kPromotionPage` show must not re-enable suppression once
  // unlocked by an explicit invocation.
  coordinator().Toggle(tab1->GetBrowserWindowInterface(),
                       /*prevent_close=*/true,
                       mojom::InvocationSource::kPromotionPage);
  EXPECT_FALSE(instance->ShouldSuppressDaisyChaining());

  tabs::TabInterface* explicit_new_tab =
      CreateUserInitiatedTab(GURL("about:blank"));
  EXPECT_NE(nullptr, GetInstanceForTab(explicit_new_tab));
  EXPECT_OK(WaitForSidePanelState(explicit_new_tab,
                                  GlicSidePanelCoordinator::State::kShown));

  EXPECT_EQ(instance, GetInstanceForTab(OpenLinkTabFrom(tab1)));
}

IN_PROC_BROWSER_TEST_F(
    GlicInstanceCoordinatorDaisyChainingSuppressionBrowserTest,
    NonSuppressedSourceWithoutPromptStillDaisyChains) {
  tabs::TabInterface* tab1 = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());

  tabs::TabInterface* new_tab = CreateUserInitiatedTab(GURL("about:blank"));
  EXPECT_NE(nullptr, GetInstanceForTab(new_tab));
  EXPECT_OK(
      WaitForSidePanelState(new_tab, GlicSidePanelCoordinator::State::kShown));

  EXPECT_EQ(instance, GetInstanceForTab(OpenLinkTabFrom(tab1)));
}

IN_PROC_BROWSER_TEST_F(
    GlicInstanceCoordinatorDaisyChainingSuppressionBrowserTest,
    ExplicitShowWhileAlreadyOpenClearsSuppression) {
  tabs::TabInterface* tab1 = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance,
                       InvokePromotionPageForTab(tab1));
  EXPECT_TRUE(instance->ShouldSuppressDaisyChaining());

  // Explicitly invoking Glic while the promotion-page panel is already active
  // hits the early-return path in Coordinator::Show() and clears suppression.
  coordinator().Toggle(tab1->GetBrowserWindowInterface(),
                       /*prevent_close=*/true,
                       mojom::InvocationSource::kThreeDotsMenu);
  EXPECT_FALSE(instance->ShouldSuppressDaisyChaining());

  tabs::TabInterface* new_tab = CreateUserInitiatedTab(GURL("about:blank"));
  EXPECT_NE(nullptr, GetInstanceForTab(new_tab));
  EXPECT_OK(
      WaitForSidePanelState(new_tab, GlicSidePanelCoordinator::State::kShown));
}

IN_PROC_BROWSER_TEST_F(
    GlicInstanceCoordinatorDaisyChainingSuppressionBrowserTest,
    AcceptNativeFreClearsSuppression) {
  tabs::TabInterface* tab1 = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance,
                       InvokePromotionPageForTab(tab1));
  EXPECT_TRUE(instance->ShouldSuppressDaisyChaining());

  // Accepting the native FRE counts as direct panel interaction and unlocks
  // daisy chaining permanently for this instance.
  instance->AcceptNativeFre();
  EXPECT_FALSE(instance->ShouldSuppressDaisyChaining());

  // Subsequent kPromotionPage shows must not re-enable suppression.
  coordinator().Toggle(tab1->GetBrowserWindowInterface(),
                       /*prevent_close=*/true,
                       mojom::InvocationSource::kPromotionPage);
  EXPECT_FALSE(instance->ShouldSuppressDaisyChaining());

  tabs::TabInterface* new_tab = CreateUserInitiatedTab(GURL("about:blank"));
  EXPECT_NE(nullptr, GetInstanceForTab(new_tab));
  EXPECT_OK(
      WaitForSidePanelState(new_tab, GlicSidePanelCoordinator::State::kShown));
}

class GlicInstanceCoordinatorDaisyChainingSuppressionDisabledBrowserTest
    : public GlicInstanceCoordinatorDaisyChainingSuppressionBaseBrowserTest {
 public:
  GlicInstanceCoordinatorDaisyChainingSuppressionDisabledBrowserTest() {
    promo_feature_list_.InitAndDisableFeature(
        features::kGlicDisableDaisyChainingFromPromotionPage);
  }

 private:
  base::test::ScopedFeatureList promo_feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    GlicInstanceCoordinatorDaisyChainingSuppressionDisabledBrowserTest,
    FlagDisabledAllowsUnpromptedDaisyChaining) {
  tabs::TabInterface* tab1 = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance,
                       InvokePromotionPageForTab(tab1));

  tabs::TabInterface* new_tab = CreateUserInitiatedTab(GURL("about:blank"));
  EXPECT_NE(nullptr, GetInstanceForTab(new_tab));
  EXPECT_OK(
      WaitForSidePanelState(new_tab, GlicSidePanelCoordinator::State::kShown));

  EXPECT_EQ(instance, GetInstanceForTab(OpenLinkTabFrom(tab1)));
}

// Glic floaty is not supported on Android.
#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       WebClientLinkClickDaisyChainingFromFloaty) {
  // Open floaty
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance,
                       OpenGlicForActiveTabAndDetach());
  ASSERT_TRUE(instance->IsDetached());

  // In order to really test this, the active tab needs to be one that's not
  // bound to the floaty instance. We can just create a new tab.
  tabs::TabInterface* unbound_tab = CreateAndActivateTab(GURL("about:blank"));
  ASSERT_FALSE(GetInstanceForTab(unbound_tab));

  // Case 1: Create Foreground Tab
  {
    GlicTestTabAddedWaiter waiter(GetProfile());
    instance->CreateTab(GetSimpleTestUrl(),
                        /*open_in_background=*/false,
                        /*window_id=*/std::nullopt, base::DoNothing());
    tabs::TabInterface* tab2 = waiter.Wait();

    // The newly created tab should be bound to the floaty instance.
    EXPECT_EQ(instance, GetInstanceForTab(tab2));
    EXPECT_TRUE(instance->IsDetached());
    EXPECT_EQ(GetTabListInterface()->GetActiveTab(), tab2);
  }

  // Case 2: Create Background Tab
  {
    GetTabListInterface()->ActivateTab(unbound_tab->GetHandle());
    GlicTestTabAddedWaiter waiter(GetProfile());
    instance->CreateTab(GetSimpleTestUrl(),
                        /*open_in_background=*/true,
                        /*window_id=*/std::nullopt, base::DoNothing());
    tabs::TabInterface* tab3 = waiter.Wait();

    // It should be bound to the new tab, but the side panel shouldn't open.
    // Instead the floating UI remains detached.
    EXPECT_EQ(instance, GetInstanceForTab(tab3));
    EXPECT_TRUE(instance->IsDetached());
    // Active tab should still be previously active tab
    EXPECT_NE(GetTabListInterface()->GetActiveTab(), tab3);
  }
}
#endif

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       ActiveEmbedderFollowsActiveTab) {
  // TODO: Tweak this to support peek. The assertions will need to be different,
  // and it's not worth trying to fix the flakes before then.
  SKIP_TEST_FOR_NON_DESKTOP_ANDROID();
  tabs::TabInterface* tab1 = GetTabListInterface()->GetActiveTab();
  tabs::TabInterface* tab2 = CreateAndActivateTab(GURL("about:blank"));

  GlicInvokeOptions options(mojom::InvocationSource::kTopChromeButton);
  options.target = Target(*tab2, NewConversation());
  options.tab_sharing =
      TabSharingOptions({tab1->GetHandle(), tab2->GetHandle()},
                        GlicPinTrigger::kInstanceCreation);
  coordinator().Invoke(std::move(options));

  auto* instance = coordinator().GetInstanceImplForTab(tab1);

  EXPECT_OK(
      WaitForSidePanelState(tab2, GlicSidePanelCoordinator::State::kShown));
  EXPECT_OK(WaitForEmbedderActivationOrPeek(instance, tab2));
  EXPECT_OK(WaitForWebContentsSizeToMatchPanel(instance));

  // Switch back to tab 1.
  ActivateTab(tab1);
  EXPECT_OK(
      WaitForSidePanelState(tab1, GlicSidePanelCoordinator::State::kShown));
  EXPECT_OK(WaitForEmbedderActivationOrPeek(instance, tab1));
  EXPECT_OK(WaitForWebContentsSizeToMatchPanel(instance));

  // Switch to tab 2.
  ActivateTab(tab2);
  EXPECT_OK(
      WaitForSidePanelState(tab2, GlicSidePanelCoordinator::State::kShown));
  EXPECT_OK(WaitForEmbedderActivationOrPeek(instance, tab2));
  EXPECT_OK(WaitForWebContentsSizeToMatchPanel(instance));

  // Tab 1 shows peek or becomes active if tab2 is closed
  tab2->Close();
  EXPECT_OK(
      WaitForSidePanelState(tab1, GlicSidePanelCoordinator::State::kShown));
  EXPECT_OK(WaitForEmbedderActivationOrPeek(instance, tab1));
  EXPECT_OK(WaitForWebContentsSizeToMatchPanel(instance));
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       DeactivationWhenSwitchingToUnboundTab) {
  tabs::TabInterface* tab1 = GetTabListInterface()->GetActiveTab();
  tabs::TabInterface* tab2 = CreateAndActivateTab(GURL("about:blank"));
  tabs::TabInterface* tab3 = CreateAndActivateTab(GURL("about:blank"));

  // Bind tab1 and tab3 to the same instance.
  GlicInvokeOptions options(mojom::InvocationSource::kTabContextMenu);
  options.target = Target(*tab3, NewConversation());
  options.tab_sharing = TabSharingOptions(
      {tab1->GetHandle(), tab3->GetHandle()}, GlicPinTrigger::kContextMenu);
  coordinator().Invoke(std::move(options));

  GlicInstanceImpl* instance = coordinator().GetInstanceImplForTab(tab1);
  ASSERT_TRUE(instance);
  EXPECT_EQ(instance, coordinator().GetInstanceImplForTab(tab3));
  EXPECT_FALSE(coordinator().GetInstanceImplForTab(tab2));

  EXPECT_OK(
      WaitForSidePanelState(tab3, GlicSidePanelCoordinator::State::kShown));

  base::test::TestFuture<GlicInstance*> future;
  auto subscription =
      coordinator().AddActiveInstanceChangedCallbackAndNotifyImmediately(
          future.GetRepeatingCallback());

  // Verify initial state notification.
  ASSERT_EQ(future.Take(), instance);

  // Close Tab 3. Chrome should switch to Tab 2 (MRU).
  tab3->Close();

  // Verify Tab 2 is active.
  ASSERT_TRUE(tab2->IsActivated());

  // Verify deactivation event was received.
  EXPECT_EQ(future.Take(), nullptr);
  EXPECT_EQ(coordinator().GetActiveInstance(), nullptr);
  EXPECT_FALSE(instance->GetActiveEmbedderTabForTesting());
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest, TabRestoration) {
  // Add a new tab so we don't close the browser when we close the tab.
  auto* tab = CreateAndActivateTab(GURL("about:blank"));
  // Wait for contents to load to ensure that the tab will be eligible for
  // restoration.
  EXPECT_TRUE(content::WaitForLoadStop(tab->GetContents()));

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto instance_id = instance->id();
  base::WeakPtr<GlicInstanceImpl> weak_instance = instance->GetWeakPtr();

  GetTabListInterface()->CloseTab(tab->GetHandle());
  // Wait for the asynchronous deletion to complete so that tab restoration
  // tests the actual restoration path (instead of reusing a still-living
  // instance).
  ASSERT_OK(WaitForInstanceDeletion(weak_instance));

  // Restore the tab.
  GlicTestTabAddedWaiter waiter(GetProfile());
  RestoreMostRecentTab();
  // Verify the restored tab is bound to the instance and the side panel is
  // open.
  tabs::TabInterface* restored_tab = waiter.Wait();
  ASSERT_TRUE(restored_tab);

  GlicInstance* restored_instance = nullptr;
  EXPECT_TRUE(base::test::RunUntil([&]() {
    restored_instance = GetInstanceForTab(restored_tab);
    return restored_instance != nullptr;
  }));

  EXPECT_EQ(restored_instance->id(), instance_id);
  EXPECT_TRUE(restored_instance->IsShowing());
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       TabRestoration_PinnedButNotBound) {
  // Tab 1: Keep Instance 1 alive.
  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance1, OpenGlicForActiveTab());
  auto instance1_id = instance1->id();

  // Tab 2: The test tab.
  auto* tab2 = CreateAndActivateTab(GURL("about:blank"));
  // Wait for contents to load to ensure that the tab will be eligible for
  // restoration.
  EXPECT_TRUE(content::WaitForLoadStop(tab2->GetContents()));

  // Bind Tab 2 to Instance 1.
  GlicInvokeOptions options(mojom::InvocationSource::kTabContextMenu);
  options.target = Target(*tab2, instance1_id);
  options.tab_sharing =
      TabSharingOptions({tab2->GetHandle()}, GlicPinTrigger::kContextMenu);
  coordinator().Invoke(std::move(options));

  // Create Instance 2 and bind Tab 2 to it.
  // This should unbind Tab 2 from Instance 1, but keep it pinned to Instance 1.
  ASSERT_TRUE(
      instance1->GetSharingManagerInternal().IsTabPinned(tab2->GetHandle()));

  GlicInvokeOptions options2(mojom::InvocationSource::kTabContextMenu);
  options2.target = Target(*tab2, NewConversation());
  options2.tab_sharing =
      TabSharingOptions({tab2->GetHandle()}, GlicPinTrigger::kContextMenu);
  coordinator().Invoke(std::move(options2));

  GlicInstanceImpl* instance2 = GetInstanceForTab(tab2);
  ASSERT_TRUE(instance2);
  ASSERT_NE(instance2, instance1);
  // Set a conversation ID so we can verify restoration of conversation id.
  const std::string kConvId = "test_conversation_id";
  auto info = mojom::ConversationInfo::New();
  info->conversation_id = kConvId;
  instance2->RegisterConversation(std::move(info), base::DoNothing());
  auto instance2_id = instance2->id();

  // Verify Tab 2 state before close.
  // Bound to Instance 2.
  ASSERT_EQ(GetInstanceForTab(tab2), instance2);
  // Pinned to Instance 2 (auto-pinned).
  ASSERT_TRUE(
      instance2->GetSharingManagerInternal().IsTabPinned(tab2->GetHandle()));
  // Pinned to Instance 1.
  ASSERT_TRUE(
      instance1->GetSharingManagerInternal().IsTabPinned(tab2->GetHandle()));
  GetTabListInterface()->ActivateTab(tab2->GetHandle());

  base::WeakPtr<GlicInstanceImpl> weak_instance2 = instance2->GetWeakPtr();

  // Close Tab 2.
  GetTabListInterface()->CloseTab(tab2->GetHandle());
  // Wait for the asynchronous deletion to complete so that tab restoration
  // tests the actual restoration path (instead of reusing a still-living
  // instance).
  ASSERT_OK(WaitForInstanceDeletion(weak_instance2));

  // Restore Tab 2.
  GlicTestTabAddedWaiter waiter(GetProfile());
  RestoreMostRecentTab();
  tabs::TabInterface* restored_tab = waiter.Wait();
  ASSERT_TRUE(restored_tab);

  ASSERT_OK_AND_ASSIGN(auto* restored_instance2,
                       WaitForGlicInstanceBoundToTab(restored_tab));
  // The newly created instance should have the same instance id and
  // conversation id as the original instance.
  ASSERT_EQ(instance2_id, restored_instance2->id());
  ASSERT_EQ(restored_instance2->conversation_id(), kConvId);
  // Should be pinned to Instance 2.
  ASSERT_TRUE(restored_instance2->GetSharingManagerInternal().IsTabPinned(
      restored_tab->GetHandle()));
  // Should be pinned to Instance 1.
  ASSERT_TRUE(instance1->GetSharingManagerInternal().IsTabPinned(
      restored_tab->GetHandle()));
  EXPECT_OK(WaitForEmbedderActivationOrPeek(restored_instance2, restored_tab));
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       TabRestoration_RestoreToExistingInstance) {
  // Tab 1: Keep the instance alive.
  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto instance_id = instance->id();

  // Tab 2: The one we will close and restore.
  tabs::TabInterface* tab2 = CreateAndActivateTab(GURL("about:blank"));
  // Wait for contents to load to ensure that the tab will be eligible for
  // restoration.
  EXPECT_TRUE(content::WaitForLoadStop(tab2->GetContents()));

  GlicInvokeOptions options(mojom::InvocationSource::kTopChromeButton);
  options.target = Target(*tab2, instance_id);
  options.tab_sharing =
      TabSharingOptions({tab2->GetHandle()}, GlicPinTrigger::kInstanceCreation);
  coordinator().Invoke(std::move(options));

  ASSERT_EQ(GetInstanceForTab(tab2), instance);

  // Close Tab 2.
  GetTabListInterface()->CloseTab(tab2->GetHandle());

  // The instance should still exist because Tab 1 keeps it alive.
  ASSERT_EQ(coordinator().GetInstanceImplFor(instance_id), instance);

  // Restore Tab 2.
  GlicTestTabAddedWaiter waiter(GetProfile());
  RestoreMostRecentTab();
  tabs::TabInterface* restored_tab = waiter.Wait();
  ASSERT_TRUE(restored_tab);

  ASSERT_OK_AND_ASSIGN(auto* bound_instance,
                       WaitForGlicInstanceBoundToTab(restored_tab));

  // Should have reused the existing instance.
  EXPECT_EQ(bound_instance, instance);
  EXPECT_OK(WaitForEmbedderActivationOrPeek(instance, restored_tab));
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       TabRestoration_ConversationIdMismatchReturnsNull) {
  // Tab 1: Keep the instance alive.
  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto instance_id = instance->id();

  // Set a conversation ID on the instance.
  const std::string kConvId = "test_conversation_id";
  auto info = mojom::ConversationInfo::New();
  info->conversation_id = kConvId;
  instance->RegisterConversation(std::move(info), base::DoNothing());

  // Create a fake restore state for a new tab.
  // It will have the SAME instance ID but a DIFFERENT conversation ID.
  GlicRestoredState state;
  state.bound_instance.instance_id = instance_id.value();
  state.bound_instance.conversation_id = "different_conversation_id";
  state.side_panel_open = true;  // Try to open side panel, should be skipped.

  // Create a WebContents manually.
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(GetProfile()));

  // Attach the restore data.
  GlicTabRestoreData::CreateForWebContents(web_contents.get(),
                                           std::move(state));

  // Now add it to the tab strip.
  auto* tab_list = GetTabListInterface();
  tabs::TabInterface* restored_tab = nullptr;
  {
    GlicTestTabAddedWaiter waiter(GetProfile());
    tab_list->InsertWebContentsAt(-1, std::move(web_contents),
                                  /*should_pin=*/false, std::nullopt);
    restored_tab = waiter.Wait();
  }
  ASSERT_TRUE(restored_tab);

  // Verify that the restored tab is NOT bound to the instance.
  EXPECT_EQ(GetInstanceForTab(restored_tab), nullptr);

  // Verify that the side panel is NOT open for the new tab.
  EXPECT_OK(WaitForSidePanelState(restored_tab,
                                  GlicSidePanelCoordinator::State::kClosed));

  // Clean up the tab we created and wait for it to be destroyed to avoid
  // race conditions during test teardown.
  content::WebContentsDestroyedWatcher destroyer(restored_tab->GetContents());
  tab_list->CloseTab(restored_tab->GetHandle());
  destroyer.Wait();
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       TabRestoration_SidePanelClosed) {
  // Add a new tab so we don't close the browser when we close the tab.
  auto* tab = CreateAndActivateTab(GURL("about:blank"));
  // Wait for contents to load to ensure that the tab will be eligible for
  // restoration.
  EXPECT_TRUE(content::WaitForLoadStop(tab->GetContents()));

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());

  PreventDeletionOnClose(instance);

  // Close the side panel for this tab.
  auto original_instance_id = instance->id();
  instance->Close(SidePanelEmbedderKey(tab), CloseOptions());
  ASSERT_OK(
      WaitForSidePanelState(tab, GlicSidePanelCoordinator::State::kClosed));

  base::WeakPtr<GlicInstanceImpl> weak_instance = instance->GetWeakPtr();

  // Close the tab.
  GetTabListInterface()->CloseTab(tab->GetHandle());
  // Wait for the asynchronous deletion to complete so that tab restoration
  // tests the actual restoration path (instead of reusing a still-living
  // instance).
  ASSERT_OK(WaitForInstanceDeletion(weak_instance));

  // Restore the tab.
  GlicTestTabAddedWaiter waiter(GetProfile());
  RestoreMostRecentTab();
  tabs::TabInterface* restored_tab = waiter.Wait();
  ASSERT_TRUE(restored_tab);

  ASSERT_OK_AND_ASSIGN(auto* bound_instance,
                       WaitForGlicInstanceBoundToTab(restored_tab));

  // Since it was closed (unbound) when we closed the tab, it should be restored
  // as unbound.
  EXPECT_EQ(original_instance_id, bound_instance->id());
  EXPECT_OK(WaitForSidePanelState(restored_tab,
                                  GlicSidePanelCoordinator::State::kClosed));
}

#if BUILDFLAG(ENABLE_PRINT_PREVIEW)
class GlicInstanceCoordinatorPrintingTest
    : public GlicInstanceCoordinatorBrowserTest {
 public:
  void SetUp() override {
    printing::PrintBackend::SetPrintBackendForTesting(
        test_print_backend_.get());
    printing::PrintingContext::SetPrintingContextFactoryForTest(
        &test_printing_context_factory_);
    test_printing_context_factory_.SetCancelErrorOnNewDocument(true);
    GlicInstanceCoordinatorBrowserTest::SetUp();
  }

  void TearDown() override {
    GlicInstanceCoordinatorBrowserTest::TearDown();
    // Reset after TearDown(), since InProcessBrowserTest::TearDown() drains the
    // message loop where in-flight PrintNow() IPC replies invoke
    // PrintingContext.
    printing::PrintingContext::SetPrintingContextFactoryForTest(nullptr);
    printing::PrintBackend::SetPrintBackendForTesting(nullptr);
  }

 private:
  scoped_refptr<printing::TestPrintBackend> test_print_backend_ =
      base::MakeRefCounted<printing::TestPrintBackend>();
  printing::BrowserPrintingContextFactoryForTest test_printing_context_factory_;
};

// TODO(crbug.com/577322236): Flaky crash in PrintBackendServiceManager.
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorPrintingTest,
                       DISABLED_PrintAfterReloadDoesNotCrash) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));

  // Trigger a reload.
  auto* glic_service = GlicKeyedService::Get(GetProfile());
  glic_service->Reload(
      instance->host().active_web_contents()->GetPrimaryMainFrame());

  // Wait for the reload to complete.
  ASSERT_OK(WaitForGlicClient(instance));
  ASSERT_TRUE(content::WaitForLoadStop(instance->host().active_web_contents()));

  content::WebContents* glic_contents = instance->host().active_web_contents();
  ASSERT_TRUE(glic_contents);
  auto* print_view_manager =
      printing::PrintViewManager::FromWebContents(glic_contents);
  ASSERT_TRUE(print_view_manager);
  print_view_manager->PrintNow(glic_contents->GetPrimaryMainFrame());

  // If we reached here without crashing, the test passes.
}
#endif

class GlicInstanceCoordinatorActorTaskTest
    : public GlicInstanceCoordinatorBrowserTest {
 public:
  GlicInstanceCoordinatorActorTaskTest() {
    feature_list_.InitWithFeatures(
        {features::kGlicActor, features::kGlicActorPolicyControlExemption}, {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorActorTaskTest,
                       ReloadCancelsActorTask) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());

  {
    auto info = glic::mojom::ConversationInfo::New();
    info->conversation_id = "conversation_id";
    instance->RegisterConversation(std::move(info), base::DoNothing());
  }

  // Wait for WebUI/client to be ready to ensure handler_info_ is set.
  ASSERT_OK(WaitForGlicClient(instance));

  // Create a task to make it "actuating".
  ASSERT_OK(CreateActorTask(instance));
  EXPECT_TRUE(instance->IsActuating());

  // Reload the instance.
  instance->host().Reload();

  // Wait for StopTask to complete and verify that it is no longer actuating.
  EXPECT_TRUE(base::test::RunUntil([&]() { return !instance->IsActuating(); }));

  // verify that task can be created again.
  ASSERT_OK(CreateActorTask(instance));
  EXPECT_TRUE(instance->IsActuating());
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorActorTaskTest,
                       OnTabAddedToTaskDoesNotShowPanelIfSuppressed) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());

  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();

  PreventDeletionOnClose(instance);
  instance->Close(SidePanelEmbedderKey(tab), CloseOptions());
  ASSERT_OK(
      WaitForSidePanelState(tab, GlicSidePanelCoordinator::State::kClosed));

  EXPECT_FALSE(instance->IsShowing());

  instance->SuppressShowOnNextTabAddedToTask(true);

  actor::TaskId task_id(123);
  instance->OnTabAddedToTask(task_id, tab->GetHandle());

  EXPECT_FALSE(instance->IsShowing());
  EXPECT_OK(
      WaitForSidePanelState(tab, GlicSidePanelCoordinator::State::kClosed));

  tabs::TabInterface* tab2 = CreateAndActivateTab(GURL("about:blank"));

  instance->OnTabAddedToTask(task_id, tab2->GetHandle());

  EXPECT_OK(WaitForEmbedderActivationOrPeek(instance, tab2));
}

// TODO(crbug.com/533364604): Fix flakiness.
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorActorTaskTest,
                       DISABLED_OnTabAddedToTaskShortcutsIfAlreadyBound) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();

  EXPECT_TRUE(instance->IsShowing());
  auto* embedder_before = instance->GetEmbedderForTab(tab);
  ASSERT_TRUE(embedder_before);

  actor::TaskId task_id(123);

  // Call OnTabAddedToTask for the already bound tab.
  instance->OnTabAddedToTask(task_id, tab->GetHandle());

  // It should still be showing and the embedder should not have changed.
  EXPECT_TRUE(instance->IsShowing());
  EXPECT_EQ(embedder_before, instance->GetEmbedderForTab(tab));
}

class GlicInstanceCoordinatorHibernationTest
    : public GlicInstanceCoordinatorBrowserTest {
 public:
  GlicInstanceCoordinatorHibernationTest() {
    feature_list_.InitAndEnableFeatureWithParameters(kGlicMaxAwakeInstances,
                                                     {{"limit", "2"}});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorHibernationTest,
                       InstanceAwakeLimit) {
  // Create 4 instances when limit is 2.
  ASSERT_OK_AND_ASSIGN(auto* instance1, OpenGlicForActiveTab());
  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK_AND_ASSIGN(auto* instance2, OpenGlicForActiveTab());
  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK_AND_ASSIGN(auto* instance3, OpenGlicForActiveTab());
  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK_AND_ASSIGN(auto* instance4, OpenGlicForActiveTab());

  // We should have 4 instances, only the most recent 2 should be unhibernated.
  EXPECT_TRUE(instance1->IsHibernated());
  EXPECT_TRUE(instance2->IsHibernated());
  EXPECT_FALSE(instance3->IsHibernated());
  EXPECT_FALSE(instance4->IsHibernated());

  // Create a 5th instance. This should hibernate instance 3.
  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK_AND_ASSIGN(auto* instance5, OpenGlicForActiveTab());

  EXPECT_TRUE(instance1->IsHibernated());
  EXPECT_TRUE(instance2->IsHibernated());
  EXPECT_TRUE(instance3->IsHibernated());
  EXPECT_FALSE(instance4->IsHibernated());
  EXPECT_FALSE(instance5->IsHibernated());
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorHibernationTest,
                       AwakeningEnforcesAwakeLimit) {
  // TODO(crbug.com/498990943): Flaky on Android x64 emulator due to a race
  // condition between switching tabs and Android's asynchronous bottom sheet
  // dismissal animation.
  SKIP_TEST_FOR_NON_DESKTOP_ANDROID();
  // Create 3 instances when limit is 2.
  tabs::TabInterface* tab1 = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(auto* instance1, OpenGlicForActiveTab());
  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK_AND_ASSIGN(auto* instance2, OpenGlicForActiveTab());
  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK_AND_ASSIGN(auto* instance3, OpenGlicForActiveTab());

  EXPECT_TRUE(instance1->IsHibernated());
  EXPECT_FALSE(instance2->IsHibernated());
  EXPECT_FALSE(instance3->IsHibernated());

  // Switch back to tab 1 and re-open Glic.
  GetTabListInterface()->ActivateTab(tab1->GetHandle());
  ASSERT_OK(OpenGlicForActiveTab());

  // instance1 should awaken, and instance2 (the oldest awake candidate)
  // must be hibernated to keep the total awake count at 2!
  EXPECT_FALSE(instance1->IsHibernated());
  EXPECT_TRUE(instance2->IsHibernated());
  EXPECT_FALSE(instance3->IsHibernated());
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       ShowingInstancesAreNotHibernatedOnMemoryPressure) {
  ASSERT_OK_AND_ASSIGN(auto* instance1, OpenGlicForActiveTab());

  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK_AND_ASSIGN(auto* instance2, OpenGlicForActiveTab());
  EXPECT_TRUE(instance2->IsShowing());

  content::test::ScopedMemoryLimitOverride scoped_memory_limit_override(
      GlicInstanceCoordinatorImpl::kMemoryConsumerName);
  scoped_memory_limit_override.SetLimit(base::kCriticalMemoryPressureThreshold);
  scoped_memory_limit_override.NotifyReleaseMemory();

  EXPECT_TRUE(instance1->IsHibernated());
  EXPECT_FALSE(instance2->IsHibernated());

  // Fire memory pressure again to verify instance2 is not hibernated.
  scoped_memory_limit_override.NotifyReleaseMemory();
  EXPECT_FALSE(instance2->IsHibernated());
}

IN_PROC_BROWSER_TEST_F(
    GlicInstanceCoordinatorBrowserTest,
    InputSubmittedWithoutConversationIdIsNotHibernatedOnMemoryPressure) {
  GetProfile()->GetPrefs()->SetBoolean(
      glic::prefs::kGlicKeepSidepanelOpenOnNewTabsEnabled, false);

  ASSERT_OK_AND_ASSIGN(auto* instance1, OpenGlicForActiveTab());
  instance1->OnUserInputSubmitted(mojom::WebClientMode::kText,
                                  mojom::PromptType::kUnspecified);

  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK(WaitForGlicClose(instance1));
  ASSERT_OK_AND_ASSIGN(auto* instance2, OpenGlicForActiveTab());

  content::test::ScopedMemoryLimitOverride scoped_memory_limit_override(
      GlicInstanceCoordinatorImpl::kMemoryConsumerName);
  scoped_memory_limit_override.SetLimit(base::kCriticalMemoryPressureThreshold);
  scoped_memory_limit_override.NotifyReleaseMemory();

  // `instance1` has submitted input without a registered conversation ID yet,
  // so it must not be hibernated under memory pressure.
  EXPECT_FALSE(instance1->IsHibernated());
  EXPECT_FALSE(instance2->IsHibernated());

  // Once a conversation ID is registered, `instance1` becomes eligible for
  // hibernation on subsequent memory pressure.
  RegisterConversation(instance1, "conv-1");

  scoped_memory_limit_override.NotifyReleaseMemory();
  EXPECT_TRUE(instance1->IsHibernated());
  EXPECT_FALSE(instance2->IsHibernated());
}

IN_PROC_BROWSER_TEST_F(
    GlicInstanceCoordinatorHibernationTest,
    InputSubmittedWithoutConversationIdSkippedForAwakeLimit) {
  GetProfile()->GetPrefs()->SetBoolean(
      glic::prefs::kGlicKeepSidepanelOpenOnNewTabsEnabled, false);

  ASSERT_OK_AND_ASSIGN(auto* instance1, OpenGlicForActiveTab());
  instance1->OnUserInputSubmitted(mojom::WebClientMode::kText,
                                  mojom::PromptType::kUnspecified);

  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK(WaitForGlicClose(instance1));
  // Wait for `instance1` to finish deactivating so its `GetTimeSinceLastActive`
  // is strictly older than `instance3`'s once `instance1` becomes eligible.
  ASSERT_OK(
      RunUntilEqual<bool>([&]() { return instance1->IsActive(); }, false));
  ASSERT_OK_AND_ASSIGN(auto* instance2, OpenGlicForActiveTab());

  // Opening a 3rd instance exceeds the awake limit of 2. `instance1` is oldest
  // but ineligible until it gets a conversation ID, so `instance2` is
  // hibernated instead.
  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK(WaitForGlicClose(instance2));
  ASSERT_OK_AND_ASSIGN(auto* instance3, OpenGlicForActiveTab());

  EXPECT_FALSE(instance1->IsHibernated());
  EXPECT_TRUE(instance2->IsHibernated());
  EXPECT_FALSE(instance3->IsHibernated());

  // Once `instance1` registers a conversation ID, opening a 4th instance
  // hibernates `instance1` as the oldest eligible awake instance.
  RegisterConversation(instance1, "conv-1");

  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK(WaitForGlicClose(instance3));
  ASSERT_OK_AND_ASSIGN(auto* instance4, OpenGlicForActiveTab());

  EXPECT_TRUE(instance1->IsHibernated());
  EXPECT_TRUE(instance2->IsHibernated());
  EXPECT_FALSE(instance3->IsHibernated());
  EXPECT_FALSE(instance4->IsHibernated());
}

class GlicInstanceStatefulMemoryPressureTest
    : public GlicInstanceCoordinatorBrowserTest {
 public:
  GlicInstanceStatefulMemoryPressureTest() {
    feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {{base::kStatefulMemoryPressure, {}},
         {kGlicMaxAwakeInstances,
          {{"limit", "4"}, {"moderate_pressure_limit", "2"}}}},
        /*disabled_features=*/{});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicInstanceStatefulMemoryPressureTest,
                       UnhibernateEnforcesScaledLimitDuringModeratePressure) {
  // With limit = 4, moderate pressure scales the limit down to 2.
  content::test::ScopedMemoryLimitOverride scoped_memory_limit_override(
      GlicInstanceCoordinatorImpl::kMemoryConsumerName);
  scoped_memory_limit_override.SetLimit(base::kModerateMemoryPressureThreshold);
  scoped_memory_limit_override.NotifyReleaseMemory();

  ASSERT_OK_AND_ASSIGN(auto* instance1, OpenGlicForActiveTab());
  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK_AND_ASSIGN(auto* instance2, OpenGlicForActiveTab());
  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK_AND_ASSIGN(auto* instance3, OpenGlicForActiveTab());

  // Opening the 3rd instance under moderate pressure (limit 2) should cause the
  // oldest background instance (instance1) to be hibernated.
  EXPECT_TRUE(instance1->IsHibernated());
  EXPECT_FALSE(instance2->IsHibernated());
  EXPECT_FALSE(instance3->IsHibernated());
}

IN_PROC_BROWSER_TEST_F(GlicInstanceStatefulMemoryPressureTest,
                       ModeratePressureRecoveryWhenPressureRelieved) {
  // With limit = 4, moderate pressure scales the limit down to 2.
  content::test::ScopedMemoryLimitOverride scoped_memory_limit_override(
      GlicInstanceCoordinatorImpl::kMemoryConsumerName);
  scoped_memory_limit_override.SetLimit(base::kModerateMemoryPressureThreshold);
  scoped_memory_limit_override.NotifyReleaseMemory();

  ASSERT_OK_AND_ASSIGN(auto* instance1, OpenGlicForActiveTab());
  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK_AND_ASSIGN(auto* instance2, OpenGlicForActiveTab());

  EXPECT_FALSE(instance1->IsHibernated());
  EXPECT_FALSE(instance2->IsHibernated());

  // Relieve memory pressure back to NONE. The limit should recover to 4.
  scoped_memory_limit_override.SetLimit(base::kNoMemoryPressureThreshold);
  scoped_memory_limit_override.NotifyReleaseMemory();

  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK_AND_ASSIGN(auto* instance3, OpenGlicForActiveTab());
  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK_AND_ASSIGN(auto* instance4, OpenGlicForActiveTab());

  // All 4 instances should remain awake without trimming.
  EXPECT_FALSE(instance1->IsHibernated());
  EXPECT_FALSE(instance2->IsHibernated());
  EXPECT_FALSE(instance3->IsHibernated());
  EXPECT_FALSE(instance4->IsHibernated());
}

class GlicInstanceStatefulMemoryPressureDisabledTest
    : public GlicInstanceCoordinatorBrowserTest {
 public:
  GlicInstanceStatefulMemoryPressureDisabledTest() {
    feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {{kGlicMaxAwakeInstances,
          {{"limit", "4"}, {"moderate_pressure_limit", "2"}}}},
        /*disabled_features=*/
        {base::kStatefulMemoryPressure});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicInstanceStatefulMemoryPressureDisabledTest,
                       ModeratePressureDoesNotScaleAwakeLimit) {
  ASSERT_OK_AND_ASSIGN(auto* instance1, OpenGlicForActiveTab());
  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK_AND_ASSIGN(auto* instance2, OpenGlicForActiveTab());
  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK_AND_ASSIGN(auto* instance3, OpenGlicForActiveTab());
  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK_AND_ASSIGN(auto* instance4, OpenGlicForActiveTab());

  // Under normal pressure (limit 4), all 4 instances are awake.
  EXPECT_FALSE(instance1->IsHibernated());
  EXPECT_FALSE(instance2->IsHibernated());
  EXPECT_FALSE(instance3->IsHibernated());
  EXPECT_FALSE(instance4->IsHibernated());

  // Simulate moderate memory pressure when the feature is disabled.
  // The limit should remain 4, so no instances are hibernated.
  content::test::ScopedMemoryLimitOverride scoped_memory_limit_override(
      GlicInstanceCoordinatorImpl::kMemoryConsumerName);
  scoped_memory_limit_override.SetLimit(base::kModerateMemoryPressureThreshold);
  scoped_memory_limit_override.NotifyReleaseMemory();

  EXPECT_FALSE(instance1->IsHibernated());
  EXPECT_FALSE(instance2->IsHibernated());
  EXPECT_FALSE(instance3->IsHibernated());
  EXPECT_FALSE(instance4->IsHibernated());

  // Opening a 5th instance should enforce the unscaled limit of 4,
  // hibernating only the oldest instance (instance1).
  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK_AND_ASSIGN(auto* instance5, OpenGlicForActiveTab());

  EXPECT_TRUE(instance1->IsHibernated());
  EXPECT_FALSE(instance2->IsHibernated());
  EXPECT_FALSE(instance3->IsHibernated());
  EXPECT_FALSE(instance4->IsHibernated());
  EXPECT_FALSE(instance5->IsHibernated());
}

struct PressureLimitTestCase {
  std::string test_name;
  std::string moderate_limit_param;
  std::string critical_limit_param;
  base::MemoryLimit simulated_memory_limit;
  size_t expected_awake_count;
};

class GlicInstanceStatefulMemoryPressureParamTest
    : public GlicInstanceCoordinatorBrowserTest,
      public testing::WithParamInterface<PressureLimitTestCase> {
 public:
  GlicInstanceStatefulMemoryPressureParamTest() {
    feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {{base::kStatefulMemoryPressure, {}},
         {kGlicMaxAwakeInstances,
          {{"limit", "4"},
           {"moderate_pressure_limit", GetParam().moderate_limit_param},
           {"critical_pressure_limit", GetParam().critical_limit_param}}}},
        /*disabled_features=*/{});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_P(GlicInstanceStatefulMemoryPressureParamTest,
                       TrimsToExpectedLimit) {
  // Create 4 awake background instances (baseline limit = 4).
  ASSERT_OK_AND_ASSIGN(auto* instance1, OpenGlicForActiveTab());
  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK_AND_ASSIGN(auto* instance2, OpenGlicForActiveTab());
  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK_AND_ASSIGN(auto* instance3, OpenGlicForActiveTab());
  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK_AND_ASSIGN(auto* instance4, OpenGlicForActiveTab());

  content::test::ScopedMemoryLimitOverride scoped_memory_limit_override(
      GlicInstanceCoordinatorImpl::kMemoryConsumerName);
  scoped_memory_limit_override.SetLimit(GetParam().simulated_memory_limit);
  scoped_memory_limit_override.NotifyReleaseMemory();

  size_t awake_count = 0;
  for (GlicInstanceImpl* instance :
       {instance1, instance2, instance3, instance4}) {
    if (!instance->IsHibernated()) {
      awake_count++;
    }
  }
  EXPECT_EQ(awake_count, GetParam().expected_awake_count);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    GlicInstanceStatefulMemoryPressureParamTest,
    testing::Values(
        PressureLimitTestCase{"ModerateDefaultLimit", "2", "0",
                              base::kModerateMemoryPressureThreshold, 2},
        PressureLimitTestCase{"CriticalDefaultLimit", "2", "0",
                              base::kCriticalMemoryPressureThreshold, 1},
        PressureLimitTestCase{"ModerateCustomLimit", "3", "0",
                              base::kModerateMemoryPressureThreshold, 3},
        PressureLimitTestCase{"CriticalCustomLimit", "2", "1",
                              base::kCriticalMemoryPressureThreshold, 1},
        PressureLimitTestCase{"MonotonicClamping", "2", "5",
                              base::kCriticalMemoryPressureThreshold, 2}),
    [](const testing::TestParamInfo<PressureLimitTestCase>& info) {
      return info.param.test_name;
    });

class GlicInstanceCoordinatorNoWarmingTest
    : public GlicInstanceCoordinatorBrowserTest {
 public:
  GlicInstanceCoordinatorNoWarmingTest() {
    feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/{{features::kGlicWebContentsWarming,
                               {{"glic-web-contents-warming-delay", "60d"}}}},
        /*disabled_features=*/{});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorNoWarmingTest,
                       NoWarmingWhenDelayed) {
  GlicWebContentsWarmingPool& warming_pool =
      coordinator().GetWebContentsWarmingPoolForTesting();

  // Initially, there shouldn't be a warmed container.
  ASSERT_FALSE(warming_pool.HasWarmedContainerForTesting());

  // Activate an instance.
  ASSERT_OK(OpenGlicForActiveTab());

  // Give it a little time just in case of unexpected delayed tasks.
  base::RunLoop run_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, run_loop.QuitClosure(), base::Milliseconds(50));
  run_loop.Run();

  EXPECT_FALSE(warming_pool.HasWarmedContainerForTesting());
  EXPECT_FALSE(warming_pool.GetDelayTimerForTesting().IsRunning());
}

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       StabilizationTaskSafeWithDestroyedWebContents) {
  // Create a tab.
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();

  // Create the task.
  auto task = std::make_unique<StabilizationTask>(web_contents);

  base::test::TestFuture<void> done_future;
  task->Start(done_future.GetCallback());

  // Destroy the tab.
  GetTabListInterface()->CloseTab(tab->GetHandle());

  // Wait for the task to complete. It should complete when the timer fires,
  // and it should not crash.
  EXPECT_TRUE(done_future.Wait());
}

class GlicInstanceCoordinatorActuationBrowserTest
    : public GlicInstanceCoordinatorBrowserTest {
 public:
  GlicInstanceCoordinatorActuationBrowserTest() {
    feature_list_.InitWithFeatures(
        {features::kGlicActor, features::kGlicActorPolicyControlExemption}, {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorActuationBrowserTest,
                       InvokeDelayedSuccessOnActuation) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_TRUE(instance);

  tabs::TabInterface* active_tab = GetTabListInterface()->GetActiveTab();

  GlicInvokeOptions options(Target(*active_tab),
                            glic::mojom::InvocationSource::kOsButton);
  options.feature_mode = mojom::FeatureMode::kActuation;

  base::test::TestFuture<void> success_future;
  options.on_success = success_future.GetCallback();

  // Create a completion callback for the handler itself.
  base::test::TestFuture<void> handler_completion_future;
  auto handler = std::make_unique<GlicInvokeHandler>(
      *instance,
      GlicInvokeHandler::ResolvedTarget{
          GlicInvokeHandler::TabSurface{active_tab, false}},
      std::move(options), GlicInvokeWithAutoSubmitOptions(), std::nullopt,
      std::make_unique<GlicInvokeMetrics>(mojom::InvocationSource::kOsButton),
      base::BindLambdaForTesting([&](GlicInstance*, GlicInvokeHandler*) {
        handler_completion_future.SetValue();
      }));

  // Subscribe to actuating changes.
  base::test::TestFuture<void> actuating_true_future;
  base::CallbackListSubscription subscription =
      instance->GetActorTaskManager()->AddActuatingChangedCallback(
          base::BindLambdaForTesting([&](bool actuating) {
            if (actuating) {
              actuating_true_future.SetValue();
            }
          }));

  handler->Invoke();

  // Create a task AFTER Invoke.
  ASSERT_OK_AND_ASSIGN(actor::TaskId task_id, CreateActorTask(instance));

  // Wait for IsActuating to be true.
  EXPECT_TRUE(actuating_true_future.Wait());

  // Verify that on_success is NOT called yet.
  EXPECT_FALSE(success_future.IsReady());

  // Stop the task and verify callback IS called.
  instance->GetActorTaskManager()->GetClientSessionForTesting()->StopActorTask(
      task_id.GetUnsafeValue(),
      glic::mojom::ActorTaskStopReason::kTaskComplete);

  EXPECT_TRUE(success_future.Wait());

  // Wait for the handler to complete.
  EXPECT_TRUE(handler_completion_future.Wait());
}
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       SaasUsageReportingOnOpen) {
  // Set the policy to include the GiC virtual domain.
  base::ListValue urls_list;
  urls_list.Append("gemini-in-chrome");
  GetProfile()->GetPrefs()->SetList(
      enterprise_reporting::kSaasUsageDomainUrlsForProfile,
      std::move(urls_list));

  // Opening Glic should trigger the reporting.
  ASSERT_OK(OpenGlicForActiveTab());

  const base::DictValue& report =
      GetProfile()->GetPrefs()->GetDict(enterprise_reporting::kSaasUsageReport);
  EXPECT_TRUE(report.contains("gemini-in-chrome"));
  EXPECT_EQ(report.FindDict("gemini-in-chrome")->FindInt("navigation_count"),
            1);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       SaasUsageReportingOnOpenAndDetach) {
  // Set the policy to include the GiC virtual domain.
  base::ListValue urls_list;
  urls_list.Append("gemini-in-chrome");
  GetProfile()->GetPrefs()->SetList(
      enterprise_reporting::kSaasUsageDomainUrlsForProfile,
      std::move(urls_list));

  // Opening Glic and detaching should trigger the reporting once.
  ASSERT_OK(OpenGlicForActiveTabAndDetach());

  const base::DictValue& report =
      GetProfile()->GetPrefs()->GetDict(enterprise_reporting::kSaasUsageReport);
  EXPECT_TRUE(report.contains("gemini-in-chrome"));
  EXPECT_EQ(report.FindDict("gemini-in-chrome")->FindInt("navigation_count"),
            1);
}
#endif

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       IsPanelShowingForBrowserSafeWithoutTabList) {
  testing::NiceMock<MockBrowserWindowInterface> mock_bwi;
  ui::UnownedUserDataHost user_data_host;
  ON_CALL(mock_bwi, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(user_data_host));

  // Since user_data_host has no TabListInterface registered,
  // TabListInterface::From(&mock_bwi) will return nullptr.
  // IsPanelShowingForBrowser should return false and NOT crash.
  EXPECT_FALSE(coordinator().IsPanelShowingForBrowser(mock_bwi));
}

class GlicInstanceCoordinatorLocalHotkeyScopeTest
    : public GlicInstanceCoordinatorBrowserTest {
 public:
  GlicInstanceCoordinatorLocalHotkeyScopeTest() {
    scoped_feature_list_.InitAndEnableFeature(features::kGlicHotkeyLocalScope);
  }

  void SetUpOnMainThread() override {
    GlicInstanceCoordinatorBrowserTest::SetUpOnMainThread();
    g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                                 true);
    g_browser_process->local_state()->SetBoolean(
        prefs::kGlicHotkeyGlobalScopeEnabled, false);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorLocalHotkeyScopeTest,
                       HotkeyTriggersToggle) {
  EXPECT_EQ(coordinator().GetInstances().size(), 0u);

  // Simulate receiving the hotkey command.
  bool handled = coordinator().GetHotkeyManagerForTesting()->AcceleratorPressed(
      LocalHotkeyManager::Command::kPanelToggle);
  EXPECT_TRUE(handled);

  ASSERT_OK(WaitForGlicOpen());

  // Simulate receiving the hotkey command. Closing this time since glic is
  // open.
  handled = coordinator().GetHotkeyManagerForTesting()->AcceleratorPressed(
      LocalHotkeyManager::Command::kPanelToggle);
  EXPECT_TRUE(handled);

  ASSERT_OK(WaitForGlicClose());
}

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorLocalHotkeyScopeTest,
                       HotkeyWhenDetachedActiveCloses) {
  // Open Glic and detach it into a floating window.
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance,
                       OpenGlicForActiveTabAndDetach());

  // Focus the floating Glic instance.
  ASSERT_OK(FocusGlic(instance));

  // Simulate receiving the hotkey command via the accelerator subsystem.
  TriggerHotkey(LocalHotkeyManager::Command::kPanelToggle);

  // Verify Glic is closed and no floating instance remains.
  ASSERT_OK(WaitForGlicClose(instance));
  EXPECT_EQ(coordinator().GetInstanceWithFloaty(), nullptr);
}
#endif

class GlicInstanceCoordinatorLocalHotkeyScopeDisabledTest
    : public GlicInstanceCoordinatorBrowserTest {
 public:
  GlicInstanceCoordinatorLocalHotkeyScopeDisabledTest() {
    scoped_feature_list_.InitAndDisableFeature(features::kGlicHotkeyLocalScope);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorLocalHotkeyScopeDisabledTest,
                       HotkeyIsSkipped) {
  if (!InstanceIndependentHotkeyManager::IsGlobalHotkeySupported()) {
    GTEST_SKIP() << "OS-global hotkeys aren't supported";
  }
  EXPECT_EQ(coordinator().GetInstances().size(), 0u);

  // Simulate receiving the hotkey command.
  bool handled = coordinator().GetHotkeyManagerForTesting()->AcceleratorPressed(
      LocalHotkeyManager::Command::kPanelToggle);
  EXPECT_FALSE(handled);

  // Expect 0 instances to be created.
  EXPECT_EQ(coordinator().GetInstances().size(), 0u);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       GetInvokeTargetCases) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());

  // 1. Verify case when there is an active embedder.
  Target target = instance->GetInvokeTarget(Target::Surface());
  ASSERT_TRUE(std::holds_alternative<ExistingTab>(target.surface));
  EXPECT_EQ(std::get<ExistingTab>(target.surface).tab, tab->GetHandle());
  // No conversation ID is registered yet, so it should fall back to the
  // instance ID.
  EXPECT_TRUE(std::holds_alternative<InstanceId>(target.conversation));
  EXPECT_EQ(std::get<InstanceId>(target.conversation), instance->id());

  // Register a conversation ID.
  auto info = mojom::ConversationInfo::New();
  info->conversation_id = "test-conv-id";
  instance->RegisterConversation(std::move(info), base::DoNothing());

  // Get invoke target again and verify it now has the conversation ID.
  target = instance->GetInvokeTarget(Target::Surface());
  EXPECT_TRUE(std::holds_alternative<ConversationId>(target.conversation));
  EXPECT_EQ(std::get<ConversationId>(target.conversation).conversation_id,
            "test-conv-id");

  // Prevent deletion on close so the instance stays alive when closed.
  PreventDeletionOnClose(instance);

  // Close the embedder.
  instance->Close(SidePanelEmbedderKey(tab), CloseOptions());
  ASSERT_OK(WaitForGlicClose(instance));

  // 2. Verify fallback case (no active embedder).
  EXPECT_FALSE(instance->HasActiveEmbedder());
  Target target_fallback =
      instance->GetInvokeTarget(Target::Surface(ExistingTab{tab->GetHandle()}));
  ASSERT_TRUE(std::holds_alternative<ExistingTab>(target_fallback.surface));
  EXPECT_EQ(std::get<ExistingTab>(target_fallback.surface).tab,
            tab->GetHandle());
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       InstanceKeptAliveByPinnedTabs) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());

  // Pin the tab explicitly to keep the instance alive even if closed.
  instance->GetSharingManagerInternal().PinTabs({tab->GetHandle()},
                                                GlicPinTrigger::kContextMenu);

  base::WeakPtr<GlicInstanceImpl> weak_instance = instance->GetWeakPtr();
  // Close the side panel (unbind the embedder).
  instance->UnbindEmbedder(SidePanelEmbedderKey(tab));

  ASSERT_OK(
      WaitForSidePanelState(tab, GlicSidePanelCoordinator::State::kClosed));
  EXPECT_TRUE(weak_instance);
  EXPECT_EQ(coordinator().GetInstances().size(), 1u);

  // Now unpin the tab.
  instance->GetSharingManagerInternal().UnpinTabs({tab->GetHandle()});

  // Run until the instance is deleted asynchronously.
  ASSERT_OK(WaitForInstanceDeletion(weak_instance));
  EXPECT_EQ(coordinator().GetInstances().size(), 0u);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       LastActiveOrNewSurface_ResolvesToBoundTab) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  auto instance_id = instance->id();

  PreventDeletionOnClose(instance);

  // Close the embedder.
  ASSERT_OK(CloseGlicForTabAndWait(tab));

  EXPECT_FALSE(instance->HasActiveEmbedder());
  EXPECT_TRUE(std::find(instance->GetBoundTabs().begin(),
                        instance->GetBoundTabs().end(),
                        tab) != instance->GetBoundTabs().end());

  // Add and activate a new tab so that the original tab is no longer active.
  tabs::TabInterface* new_tab = CreateAndActivateTab(GURL("about:blank"));
  EXPECT_NE(tab, new_tab);
  EXPECT_EQ(GetTabListInterface()->GetActiveTab(), new_tab);

  GlicInvokeOptions options(Target(LastActiveOrNew{}),
                            glic::mojom::InvocationSource::kOsButton);
  options.target.conversation = instance_id;

  coordinator().Invoke(std::move(options));

  ASSERT_OK(WaitForSidePanelState(
      tab, GlicSidePanelCoordinator::State::kBackgrounded));
  EXPECT_EQ(GetTabListInterface()->GetActiveTab(), new_tab);
  EXPECT_FALSE(instance->HasActiveEmbedder());
}

IN_PROC_BROWSER_TEST_F(
    GlicInstanceCoordinatorBrowserTest,
    LastActiveOrNewSurface_ActivateSurfaceActivatesBackgroundTab) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  auto instance_id = instance->id();

  PreventDeletionOnClose(instance);
  ASSERT_OK(CloseGlicForTabAndWait(tab));

  tabs::TabInterface* other_tab = CreateAndActivateTab(GURL("about:blank"));
  ASSERT_NE(tab, other_tab);

  GlicInvokeOptions options(Target(LastActiveOrNew{.activate_surface = true}),
                            glic::mojom::InvocationSource::kOsButton);
  options.target.conversation = instance_id;

  coordinator().Invoke(std::move(options));

  ASSERT_OK(WaitForGlicOpen(instance));
  EXPECT_EQ(GetTabListInterface()->GetActiveTab(), tab);
  EXPECT_TRUE(tab->IsActivated());
  ASSERT_OK(
      WaitForSidePanelState(tab, GlicSidePanelCoordinator::State::kShown));
}

IN_PROC_BROWSER_TEST_F(
    GlicInstanceCoordinatorBrowserTest,
    LastActiveOrNewSurface_ActivateSurfaceActivatesOtherBrowserWindow) {
  SKIP_TEST_FOR_NON_DESKTOP_ANDROID();
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  auto instance_id = instance->id();

  PreventDeletionOnClose(instance);
  ASSERT_OK(CloseGlicForTabAndWait(tab));

  // Background `tab` inside its own window as well so both tab activation and
  // cross-window activation are exercised together.
  tabs::TabInterface* other_tab = CreateAndActivateTab(GURL("about:blank"));
  ASSERT_NE(tab, other_tab);

  BrowserWindowInterface* other_browser = CreateAdditionalBrowserWindow();

  GlicInvokeOptions options(Target(LastActiveOrNew{.window = other_browser,
                                                   .activate_surface = true}),
                            glic::mojom::InvocationSource::kOsButton);
  options.target.conversation = instance_id;

  coordinator().Invoke(std::move(options));

  ASSERT_OK(WaitForWindowActive(GetBrowser()));
  ASSERT_OK(WaitForGlicOpen(instance));
  EXPECT_EQ(TabListInterface::From(GetBrowser())->GetActiveTab(), tab);
  EXPECT_TRUE(tab->IsActivated());
  other_browser->GetWindow()->Close();
}

IN_PROC_BROWSER_TEST_F(
    GlicInstanceCoordinatorBrowserTest,
    LastActiveOrNewSurface_ActivateSurfacePreservesOptionsOnBackgroundedSidePanel) {
  SKIP_TEST_FOR_NON_DESKTOP_ANDROID();
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  auto instance_id = instance->id();

  auto info = mojom::ConversationInfo::New();
  info->conversation_id = "conv_backgrounded_panel";
  instance->RegisterConversation(std::move(info), base::DoNothing());
  PreventDeletionOnClose(instance);

  // Leave the side panel open on `tab` and switch away so it becomes
  // backgrounded in an inactive window.
  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK(WaitForSidePanelState(
      tab, GlicSidePanelCoordinator::State::kBackgrounded));

  BrowserWindowInterface* other_browser = CreateAdditionalBrowserWindow();
  base::HistogramTester histograms;

  GlicInvokeOptions options(Target(LastActiveOrNew{.window = other_browser,
                                                   .activate_surface = true}),
                            glic::mojom::InvocationSource::kActivityListBubble);
  options.target.conversation = instance_id;

  coordinator().Invoke(std::move(options));

  ASSERT_OK(WaitForWindowActive(GetBrowser()));
  ASSERT_OK(WaitForGlicOpen(instance));
  EXPECT_TRUE(tab->IsActivated());
  // Automatic activation on tab/window switch must be suppressed so the
  // caller's Show() runs with its own InvocationSource instead of being
  // hijacked by kReshowInactive.
  histograms.ExpectUniqueSample("Glic.Instance.ReturnSource",
                                mojom::InvocationSource::kActivityListBubble,
                                1);
  other_browser->GetWindow()->Close();
}

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       LastActiveOrNewSurface_ResolvesToFloating) {
  // Use Toggle without a browser to create a new Glic instance as a floating
  // panel.
  coordinator().Toggle(/*browser=*/nullptr, /*prevent_close=*/true,
                       glic::mojom::InvocationSource::kOsButton);
  ASSERT_OK_AND_ASSIGN(auto* instance, WaitForGlicOpen());
  auto instance_id = instance->id();

  PreventDeletionOnClose(instance);

  EXPECT_TRUE(instance->HasActiveEmbedder());
  EXPECT_TRUE(instance->GetBoundTabs().empty());

  // Close the floating window.
  coordinator().CloseFloatingPanel();
  ASSERT_OK(WaitForGlicClose(instance));
  EXPECT_FALSE(instance->HasActiveEmbedder());

  // Now invoke with LastActiveOrNew, and it should resurrect as floating.
  GlicInvokeOptions options(Target(LastActiveOrNew{}),
                            glic::mojom::InvocationSource::kOsButton);
  options.target.conversation = instance_id;

  coordinator().Invoke(std::move(options));

  ASSERT_OK(WaitForGlicOpen(instance));
  EXPECT_TRUE(instance->HasActiveEmbedder());
  EXPECT_TRUE(instance->GetBoundTabs().empty());
}

IN_PROC_BROWSER_TEST_F(
    GlicInstanceCoordinatorBrowserTest,
    LastActiveOrNewSurface_ActivateSurfaceOnFloatingDoesNotSwitchTabs) {
  tabs::TabInterface* source_tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance,
                       OpenGlicForActiveTabAndDetach());
  auto instance_id = instance->id();

  PreventDeletionOnClose(instance);

  tabs::TabInterface* other_tab = CreateAndActivateTab(GURL("about:blank"));
  ASSERT_NE(source_tab, other_tab);

  // Binding another tab while floaty is active (e.g., via link-click or
  // pinning) must not cause `LastActiveOrNew` to steal tab focus from floaty.
  tabs::TabInterface* background_bound_tab =
      CreateBackgroundTab(GURL("about:blank"));
  instance->BindTabWithoutShowing(background_bound_tab,
                                  GlicPinTrigger::kInstanceCreation,
                                  /*pin_on_bind=*/false);

  // Invoking while floaty is already open must keep `other_tab` active.
  {
    base::test::TestFuture<void> success_future;
    GlicInvokeOptions options(Target(LastActiveOrNew{.window = GetBrowser(),
                                                     .activate_surface = true}),
                              glic::mojom::InvocationSource::kOsButton);
    options.target.conversation = instance_id;
    options.on_success = success_future.GetCallback();
    coordinator().Invoke(std::move(options));
    ASSERT_TRUE(success_future.Wait());
  }
  EXPECT_EQ(GetTabListInterface()->GetActiveTab(), other_tab);
  EXPECT_TRUE(instance->IsDetached());

  // Closing the floaty and invoking again should resurrect floaty without
  // switching back to `source_tab` or `background_bound_tab`.
  coordinator().CloseFloatingPanel();
  ASSERT_OK(WaitForGlicClose(instance));

  {
    base::test::TestFuture<void> success_future;
    GlicInvokeOptions options(Target(LastActiveOrNew{.window = GetBrowser(),
                                                     .activate_surface = true}),
                              glic::mojom::InvocationSource::kOsButton);
    options.target.conversation = instance_id;
    options.on_success = success_future.GetCallback();
    coordinator().Invoke(std::move(options));
    ASSERT_TRUE(success_future.Wait());
  }
  ASSERT_OK(WaitForGlicOpen(instance));
  EXPECT_TRUE(instance->IsDetached());
  EXPECT_EQ(GetTabListInterface()->GetActiveTab(), other_tab);
}

// TODO(b/565538504): Run on Android once NewTab fallback works on Android.
IN_PROC_BROWSER_TEST_F(
    GlicInstanceCoordinatorBrowserTest,
    LastActiveOrNewSurface_ActivateSurfaceRespectsBackgroundNewTabFallback) {
  tabs::TabInterface* initial_tab = GetTabListInterface()->GetActiveTab();
  const int initial_tab_count = GetTabListInterface()->GetTabCount();

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(Target(LastActiveOrNew{.window = GetBrowser(),
                                                   .open_in_foreground = false,
                                                   .activate_surface = true}),
                            glic::mojom::InvocationSource::kOsButton);
  options.target.conversation = NewConversation{};
  options.on_success = success_future.GetCallback();

  coordinator().Invoke(std::move(options));

  ASSERT_TRUE(success_future.Wait());
  ASSERT_EQ(GetTabListInterface()->GetTabCount(), initial_tab_count + 1);
  EXPECT_EQ(GetTabListInterface()->GetActiveTab(), initial_tab);
  tabs::TabInterface* new_tab =
      GetTabListInterface()->GetTab(initial_tab_count);
  ASSERT_NE(new_tab, nullptr);
  EXPECT_NE(GetInstanceForTab(new_tab), nullptr);
  ASSERT_OK(WaitForSidePanelState(
      new_tab, GlicSidePanelCoordinator::State::kBackgrounded));
}

// TODO(b/565538504): Run on Android once NewTab fallback works on Android.
IN_PROC_BROWSER_TEST_F(
    GlicInstanceCoordinatorBrowserTest,
    LastActiveOrNewSurface_ActivateSurfaceActivatesFallbackWindowOnForegroundNewTab) {
  const int initial_tab_count = GetTabListInterface()->GetTabCount();
  BrowserWindowInterface* other_browser = CreateAdditionalBrowserWindow();

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(Target(LastActiveOrNew{.window = GetBrowser(),
                                                   .open_in_foreground = true,
                                                   .activate_surface = true}),
                            glic::mojom::InvocationSource::kOsButton);
  options.target.conversation = NewConversation{};
  options.on_success = success_future.GetCallback();

  coordinator().Invoke(std::move(options));

  ASSERT_TRUE(success_future.Wait());
  ASSERT_OK(WaitForWindowActive(GetBrowser()));
  auto* tab_list = TabListInterface::From(GetBrowser());
  EXPECT_EQ(tab_list->GetTabCount(), initial_tab_count + 1);
  tabs::TabInterface* new_tab = tab_list->GetActiveTab();
  ASSERT_OK(WaitForGlicOpen(new_tab));
  other_browser->GetWindow()->Close();
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       DetachedPanelAcquiresAndReleasesProfileKeepAlive) {
  auto* profile_manager = g_browser_process->profile_manager();
  EXPECT_FALSE(profile_manager->HasKeepAliveForTesting(
      GetProfile(), ProfileKeepAliveOrigin::kGlicView));

  // Open Glic and detach it into a floating window.
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance,
                       OpenGlicForActiveTabAndDetach());
  ASSERT_TRUE(instance->IsDetached());

  EXPECT_TRUE(profile_manager->HasKeepAliveForTesting(
      GetProfile(), ProfileKeepAliveOrigin::kGlicView));

  // Close the detached window.
  instance->CloseAllEmbedders({});
  ASSERT_OK(WaitForGlicClose(instance));

  EXPECT_FALSE(profile_manager->HasKeepAliveForTesting(
      GetProfile(), ProfileKeepAliveOrigin::kGlicView));
}

class GlicInstanceCoordinatorCriticalActionHistoryTest
    : public GlicInstanceCoordinatorBrowserTest {
 public:
  GlicInstanceCoordinatorCriticalActionHistoryTest() {
    feature_list_.InitAndEnableFeature(
        critical_actions::features::kCriticalActionHistory);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Regression test for b/572693755: destroying a GlicInstanceImpl with an open
// detached panel during profile teardown must not attempt IPH promos, which
// look up KeyedServices on a destroyed profile context.
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorCriticalActionHistoryTest,
                       DetachedPanelOpenAtProfileTeardown) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance,
                       OpenGlicForActiveTabAndDetach());
  ASSERT_TRUE(instance->IsDetached());
  ASSERT_TRUE(instance->IsShowing());
  // Leave the detached panel open so that it is closed by GlicInstanceImpl's
  // destructor during profile teardown.
}
#endif

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       TabRestoration_ReusesDyingInstanceBeforeDeletion) {
  // Add a new tab so we don't close the browser when we close the tab.
  auto* tab = CreateAndActivateTab(GURL("about:blank"));
  // Wait for contents to load to ensure that the tab will be eligible for
  // restoration.
  EXPECT_TRUE(content::WaitForLoadStop(tab->GetContents()));

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto instance_id = instance->id();

  // Close the tab. This unbinds the tab and schedules the instance for deletion
  // asynchronously.
  GetTabListInterface()->CloseTab(tab->GetHandle());

  // Do NOT wait for instance deletion. The deletion task is now queued in the
  // message loop. Restore the tab immediately.
  GlicTestTabAddedWaiter waiter(GetProfile());
  RestoreMostRecentTab();
  tabs::TabInterface* restored_tab = waiter.Wait();
  ASSERT_TRUE(restored_tab);

  // Verify that the tab restoration finds and reuses the dying instance
  // (because it hasn't been deleted yet).
  ASSERT_OK_AND_ASSIGN(auto* restored_instance,
                       WaitForGlicInstanceBoundToTab(restored_tab));
  EXPECT_EQ(restored_instance, instance);

  // Now run the message loop. The queued deletion task will run.
  // Since the instance was reused (it now has the restored tab bound to it),
  // the double check in GlicInstanceImpl should prevent deletion!
  base::RunLoop().RunUntilIdle();

  // Verify the instance is STILL ALIVE and tracked by the coordinator!
  EXPECT_EQ(coordinator().GetInstanceImplFor(instance_id), instance);
}

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       GetRecentlyActiveInstances) {
  tabs::TabInterface* tab1 = GetTabListInterface()->GetActiveTab();
  tabs::TabInterface* tab2 = CreateAndActivateTab(GURL("about:blank"));
  tabs::TabInterface* tab3 = CreateAndActivateTab(GURL("about:blank"));

  // Open Glic on tab1, register conversation, and close.
  GetTabListInterface()->ActivateTab(tab1->GetHandle());
  ASSERT_OK_AND_ASSIGN(auto* instance1, OpenGlicForActiveTab());
  PreventDeletionOnClose(instance1, "conv1");
  ASSERT_OK(CloseGlicForTabAndWait(tab1));

  // Open Glic on tab2, register conversation, and close.
  GetTabListInterface()->ActivateTab(tab2->GetHandle());
  ASSERT_OK_AND_ASSIGN(auto* instance2, OpenGlicForActiveTab());
  PreventDeletionOnClose(instance2, "conv2");
  ASSERT_OK(CloseGlicForTabAndWait(tab2));

  // Open Glic on tab3, register conversation, keep open.
  GetTabListInterface()->ActivateTab(tab3->GetHandle());
  ASSERT_OK_AND_ASSIGN(auto* instance3, OpenGlicForActiveTab());
  PreventDeletionOnClose(instance3, "conv3");

  // Query with limit 5, no age limit. Should return all 3, newest first.
  {
    std::vector<ConversationInfo> result =
        coordinator().GetRecentlyActiveInstances(5, base::TimeDelta::Max());
    ASSERT_EQ(result.size(), 3u);
    EXPECT_EQ(result[0].instance_id, instance3->id());
    EXPECT_EQ(result[1].instance_id, instance2->id());
    EXPECT_EQ(result[2].instance_id, instance1->id());
  }

  // Query with limit 2, no age limit. Should return 2 newest.
  {
    std::vector<ConversationInfo> result =
        coordinator().GetRecentlyActiveInstances(2, base::TimeDelta::Max());
    ASSERT_EQ(result.size(), 2u);
    EXPECT_EQ(result[0].instance_id, instance3->id());
    EXPECT_EQ(result[1].instance_id, instance2->id());
  }

  // Wait 200ms to ensure closed instances are older than 100ms.
  {
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, run_loop.QuitClosure(), base::Milliseconds(200));
    run_loop.Run();
  }

  // Query with limit 5, max_age = 100ms.
  // instance3 is open (age = 0) -> INCLUDED.
  // instance2 is closed (age > 200ms) -> EXCLUDED.
  // instance1 is closed (age > 200ms) -> EXCLUDED.
  {
    std::vector<ConversationInfo> result =
        coordinator().GetRecentlyActiveInstances(5, base::Milliseconds(100));
    ASSERT_EQ(result.size(), 1u);
    EXPECT_EQ(result[0].instance_id, instance3->id());
  }
}
#endif  // !BUILDFLAG(IS_ANDROID)

class GlicInstanceCoordinatorRemoveBlankInstancesTest
    : public GlicInstanceCoordinatorBrowserTest {
 public:
  GlicInstanceCoordinatorRemoveBlankInstancesTest() {
    feature_list_.InitAndEnableFeatureWithParameters(
        kGlicRemoveBlankInstancesOnClose, {{"delay", "100ms"}});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorRemoveBlankInstancesTest,
                       RemoveBlankInstanceOnClose) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  base::WeakPtr<GlicInstanceImpl> weak_instance = instance->GetWeakPtr();

  // Close the panel.
  instance->CloseAllEmbedders({});
  ASSERT_OK(WaitForGlicClose());

  // Wait for the blank instance to be deleted asynchronously.
  ASSERT_OK(WaitForInstanceDeletion(weak_instance));
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorRemoveBlankInstancesTest,
                       KeepInstanceWithClientDataAliveOnCloseAndReopen) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab);
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  base::WeakPtr<GlicInstanceImpl> weak_instance = instance->GetWeakPtr();

  auto conversation_info = mojom::ConversationInfo::New();
  conversation_info->client_data = "canned_turn_1";
  instance->RegisterConversation(std::move(conversation_info),
                                 base::DoNothing());
  ASSERT_FALSE(instance->IsBlankAndUncommitted());

  // Close the single-tab side panel and wait past the 100ms blank-instance
  // removal delay.
  instance->CloseAllEmbedders({});
  ASSERT_OK(WaitForGlicClose());

  base::RunLoop wait_past_blank_timer;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, wait_past_blank_timer.QuitClosure(), base::Milliseconds(250));
  wait_past_blank_timer.Run();

  // The instance and its client_data must remain alive and bound on reopen.
  ASSERT_TRUE(weak_instance);
  EXPECT_NE(instance->GetEmbedderForTab(tab), nullptr);
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * reopened_instance,
                       OpenGlicForActiveTab());
  EXPECT_EQ(reopened_instance, instance);
  EXPECT_EQ(reopened_instance->GetConversationInfo()->client_data,
            "canned_turn_1");
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorRemoveBlankInstancesTest,
                       RemoveInstanceWithEmptyClientDataOnClose) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  base::WeakPtr<GlicInstanceImpl> weak_instance = instance->GetWeakPtr();

  auto conversation_info = mojom::ConversationInfo::New();
  conversation_info->client_data = "";
  instance->RegisterConversation(std::move(conversation_info),
                                 base::DoNothing());
  ASSERT_TRUE(instance->IsBlankAndUncommitted());

  instance->CloseAllEmbedders({});
  ASSERT_OK(WaitForGlicClose());

  ASSERT_OK(WaitForInstanceDeletion(weak_instance));
}

IN_PROC_BROWSER_TEST_F(
    GlicInstanceCoordinatorRemoveBlankInstancesTest,
    KeepBlankInstanceAliveDuringActiveExperimentalTriggeringSession) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab);
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  base::WeakPtr<GlicInstanceImpl> weak_instance = instance->GetWeakPtr();

  base::ScopedClosureRunner active_session =
      instance->GetExperimentalTriggeringManager()
          ->RegisterActiveActuationSession();

  // Closing the side panel while an experimental triggering actuation session
  // is active must keep the blank instance alive across the 100ms
  // blank-instance timer (while the closed side-panel embedder is still bound),
  // and unbinding that embedder afterward must also keep both the pinned tab
  // and the instance alive.
  instance->CloseAllEmbedders({});
  ASSERT_OK(WaitForGlicClose());

  base::RunLoop wait_past_blank_timer;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, wait_past_blank_timer.QuitClosure(), base::Milliseconds(250));
  wait_past_blank_timer.Run();

  ASSERT_TRUE(weak_instance);
  EXPECT_NE(instance->GetEmbedderForTab(tab), nullptr);
  EXPECT_TRUE(
      instance->GetSharingManagerInternal().IsTabPinned(tab->GetHandle()));

  instance->UnbindEmbedder(SidePanelEmbedderKey(tab));
  base::RunLoop flush_posted_tasks;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, flush_posted_tasks.QuitClosure());
  flush_posted_tasks.Run();

  ASSERT_TRUE(weak_instance);
  EXPECT_EQ(instance->GetEmbedderForTab(tab), nullptr);
  EXPECT_TRUE(
      instance->GetSharingManagerInternal().IsTabPinned(tab->GetHandle()));
  EXPECT_EQ(coordinator().GetInstances().size(), 1u);

  // Once the session ends, the deferred unpin of the still-unused tab runs and
  // the unbound instance is removed asynchronously.
  active_session.RunAndReset();
  ASSERT_OK(WaitForInstanceDeletion(weak_instance));
  EXPECT_EQ(coordinator().GetInstances().size(), 0u);
  EXPECT_FALSE(GlicInstanceHelper::From(tab)->GetInstanceId().has_value());
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorRemoveBlankInstancesTest,
                       DeferredUnpinTabRemainsLastActiveSurfaceDuringSession) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab);
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  base::WeakPtr<GlicInstanceImpl> weak_instance = instance->GetWeakPtr();

  base::ScopedClosureRunner active_session =
      instance->GetExperimentalTriggeringManager()
          ->RegisterActiveActuationSession();
  auto conversation_info = mojom::ConversationInfo::New();
  conversation_info->conversation_id = "conv_surface";
  instance->RegisterConversation(std::move(conversation_info),
                                 base::DoNothing());

  // Closing and unbinding the panel mid-session keeps the tab pinned and
  // keeps it as the conversation's surface, so a LastActiveOrNew invocation
  // (a continuation) resolves to it instead of opening a new tab.
  instance->CloseAllEmbedders({});
  ASSERT_OK(WaitForGlicClose());
  instance->UnbindEmbedder(SidePanelEmbedderKey(tab));
  ASSERT_TRUE(weak_instance);
  ASSERT_EQ(instance->GetEmbedderForTab(tab), nullptr);
  std::optional<Target::Surface> surface = instance->GetLastActiveSurface();
  ASSERT_TRUE(surface.has_value());
  ASSERT_TRUE(std::holds_alternative<ExistingTab>(*surface));
  EXPECT_EQ(std::get<ExistingTab>(*surface).tab, tab->GetHandle());
  EXPECT_TRUE(instance->HasLiveSurface());

  // Once another conversation adopts the tab, it is no longer this
  // conversation's surface.
  GlicInvokeOptions options(mojom::InvocationSource::kTopChromeButton);
  options.target = Target(*tab, NewConversation());
  coordinator().Invoke(std::move(options));
  GlicInstanceImpl* other = coordinator().GetInstanceImplForTab(tab);
  ASSERT_TRUE(other);
  ASSERT_NE(other, instance);
  ASSERT_EQ(GlicInstanceHelper::From(tab)->GetInstanceId(), other->id());
  EXPECT_FALSE(instance->GetLastActiveSurface().has_value());
  EXPECT_FALSE(instance->HasLiveSurface());
}

IN_PROC_BROWSER_TEST_F(
    GlicInstanceCoordinatorRemoveBlankInstancesTest,
    DeferredUnpinSkipsTabReboundDuringExperimentalTriggeringSession) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab);
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  base::WeakPtr<GlicInstanceImpl> weak_instance = instance->GetWeakPtr();

  base::ScopedClosureRunner active_session =
      instance->GetExperimentalTriggeringManager()
          ->RegisterActiveActuationSession();

  // Give the instance a conversation so it is not subject to blank-instance
  // removal; this test is about the deferred unpin only.
  auto conversation_info = mojom::ConversationInfo::New();
  conversation_info->conversation_id = "conv_rebound";
  instance->RegisterConversation(std::move(conversation_info),
                                 base::DoNothing());

  // Unbind while the session is active (the unpin is deferred), then bind the
  // tab again before the session ends.
  instance->CloseAllEmbedders({});
  ASSERT_OK(WaitForGlicClose());
  instance->UnbindEmbedder(SidePanelEmbedderKey(tab));
  ASSERT_TRUE(weak_instance);
  EXPECT_TRUE(
      instance->GetSharingManagerInternal().IsTabPinned(tab->GetHandle()));
  instance->BindTabWithoutShowing(tab, GlicPinTrigger::kActuation,
                                  /*pin_on_bind=*/true);
  ASSERT_EQ(GlicInstanceHelper::From(tab)->GetInstanceId(), instance->id());

  // Ending the session must leave the re-bound tab pinned and the instance
  // alive.
  active_session.RunAndReset();
  base::RunLoop flush_posted_tasks;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, flush_posted_tasks.QuitClosure());
  flush_posted_tasks.Run();
  ASSERT_TRUE(weak_instance);
  EXPECT_TRUE(
      instance->GetSharingManagerInternal().IsTabPinned(tab->GetHandle()));
  EXPECT_EQ(coordinator().GetInstances().size(), 1u);
}

class GlicInstanceCoordinatorEmbedderlessHibernationTest
    : public GlicInstanceCoordinatorBrowserTest {
 public:
  GlicInstanceCoordinatorEmbedderlessHibernationTest() {
    feature_list_.InitAndEnableFeatureWithParameters(
        kGlicHibernateEmbedderlessInstances,
        {{kGlicHibernateEmbedderlessGracePeriod.name, "100ms"}});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    GlicInstanceCoordinatorEmbedderlessHibernationTest,
    SwitchConversationHibernatesDetachedUsedInstanceAndPreservesResume) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * first_instance,
                       OpenGlicForActiveTab());
  base::WeakPtr<GlicInstanceImpl> weak_first = first_instance->GetWeakPtr();

  // Simulate a committed conversation turn so `UnbindEmbedder()` keeps the tab
  // pinned and `CanBeRemoved()` stays false after switching conversations.
  auto conv_info = mojom::ConversationInfo::New();
  conv_info->conversation_id = "conv-1";
  conv_info->conversation_title = "First chat";
  first_instance->RegisterConversation(std::move(conv_info), base::DoNothing());
  first_instance->GetSharingManagerInternal().OnConversationTurnSubmitted();

  // Clicking "Start new chat" switches to a new instance and unbinds `tab` from
  // `first_instance`.
  base::test::TestFuture<std::optional<mojom::SwitchConversationErrorReason>>
      new_chat_future;
  coordinator().SwitchConversation(
      *first_instance, ShowOptions::ForSidePanel(*tab),
      mojom::ConversationInfo::New(), new_chat_future.GetCallback());
  ASSERT_FALSE(new_chat_future.Get().has_value());
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * second_instance,
                       WaitForGlicOpen(tab));
  EXPECT_NE(second_instance, first_instance);

  // `first_instance` stays alive (pinned tab + recent-conversation metadata),
  // but hibernates its `WebContents` after the grace delay.
  ASSERT_TRUE(weak_first);
  ASSERT_OK(WaitForGlicHibernated(first_instance));
  EXPECT_FALSE(first_instance->HasEmbedders());
  EXPECT_EQ(first_instance->GetSharingManagerInternal().GetNumPinnedTabs(), 1);
  EXPECT_FALSE(second_instance->IsHibernated());

  // Switching back to the prior conversation re-awakens and re-binds it.
  auto resume_info = mojom::ConversationInfo::New();
  resume_info->conversation_id = "conv-1";
  resume_info->conversation_title = "First chat";
  base::test::TestFuture<std::optional<mojom::SwitchConversationErrorReason>>
      resume_future;
  coordinator().SwitchConversation(
      *second_instance, ShowOptions::ForSidePanel(*tab), std::move(resume_info),
      resume_future.GetCallback());
  ASSERT_FALSE(resume_future.Get().has_value());
  ASSERT_OK(WaitForGlicOpen(first_instance));
  EXPECT_FALSE(first_instance->IsHibernated());
  EXPECT_EQ(GetInstanceForTab(tab), first_instance);
}

IN_PROC_BROWSER_TEST_F(
    GlicInstanceCoordinatorBrowserTest,
    ClosingLastTabDestroysActiveExperimentalTriggeringInstanceWithTabClosedReason) {
  tabs::TabInterface* tab2 =
      GetTabListInterface()->OpenTab(GURL("about:blank"), -1);
  ASSERT_TRUE(tab2);
  GetTabListInterface()->ActivateTab(tab2->GetHandle());

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  base::WeakPtr<GlicInstanceImpl> weak_instance = instance->GetWeakPtr();

  base::ScopedClosureRunner active_session =
      instance->GetExperimentalTriggeringManager()
          ->RegisterActiveActuationSession();
  std::optional<GlicExperimentalTriggeringManager::InstanceTeardownReason>
      teardown_reason;
  auto sub =
      instance->GetExperimentalTriggeringManager()
          ->AddInstanceWillBeDestroyedCallback(base::BindLambdaForTesting(
              [&](GlicExperimentalTriggeringManager::InstanceTeardownReason
                      reason) { teardown_reason = reason; }));

  GetTabListInterface()->CloseTab(tab2->GetHandle());
  ASSERT_OK(WaitForInstanceDeletion(weak_instance));
  EXPECT_EQ(
      teardown_reason,
      GlicExperimentalTriggeringManager::InstanceTeardownReason::kTabClosed);
}

IN_PROC_BROWSER_TEST_F(
    GlicInstanceCoordinatorBrowserTest,
    ShutdownNotifiesExperimentalTriggeringInstanceDestroyedBeforeHibernate) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_FALSE(instance->IsHibernated());

  base::ScopedClosureRunner active_session =
      instance->GetExperimentalTriggeringManager()
          ->RegisterActiveActuationSession();
  std::vector<GlicExperimentalTriggeringManager::InstanceTeardownReason>
      teardown_reasons;
  bool was_hibernated_during_notification = true;
  auto sub =
      instance->GetExperimentalTriggeringManager()
          ->AddInstanceWillBeDestroyedCallback(base::BindLambdaForTesting(
              [&](GlicExperimentalTriggeringManager::InstanceTeardownReason
                      reason) {
                teardown_reasons.push_back(reason);
                was_hibernated_during_notification = instance->IsHibernated();
              }));

  instance->Shutdown();
  EXPECT_TRUE(instance->IsHibernated());
  EXPECT_FALSE(was_hibernated_during_notification);
  EXPECT_THAT(
      teardown_reasons,
      testing::ElementsAre(GlicExperimentalTriggeringManager::
                               InstanceTeardownReason::kInstanceDestroyed));

  // Subsequent CloseInstanceAndShutdown during coordinator teardown must not
  // emit a duplicate notification.
  instance->CloseInstanceAndShutdown();
  EXPECT_EQ(teardown_reasons.size(), 1u);
}

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       DetachedPanelActivationWithMultipleInstances) {
  // 1. Open glic detached and activate live mode
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * floaty_instance,
                       OpenGlicForActiveTabAndDetach());
  ASSERT_TRUE(floaty_instance->IsDetached());
  ASSERT_OK(WaitForGlicClient(floaty_instance));

  floaty_instance->OnInteractionModeChange(mojom::WebClientMode::kAudio);
  floaty_instance->host().SetContextAccessIndicator(true);
  ASSERT_TRUE(floaty_instance->IsLiveMode());

  views::View* floaty_view =
      floaty_instance->GetActiveEmbedderGlicViewForTesting();
  ASSERT_TRUE(floaty_view);
  views::Widget* floaty_widget = floaty_view->GetWidget();
  ASSERT_TRUE(floaty_widget);

  // 2. Open glic in side panel in a different tab
  tabs::TabInterface* tab2 =
      GetTabListInterface()->OpenTab(GURL("about:blank"), -1);
  GetTabListInterface()->ActivateTab(tab2->GetHandle());

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * side_panel_instance,
                       OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(side_panel_instance));

  // 3. Move focus back to the floating instance
  floaty_widget->Activate();
  views::test::WaitForWidgetActive(floaty_widget, true);

  // Verify that the floaty widget remains open, visible, and registered in the
  // coordinator.
  EXPECT_FALSE(floaty_widget->IsClosed());
  EXPECT_TRUE(floaty_widget->IsVisible());
  EXPECT_EQ(coordinator().GetInstanceWithFloaty(), floaty_instance);
  EXPECT_EQ(coordinator().GetActiveInstance(), floaty_instance);
}

class GlicInactiveSidePanelBrowserTest
    : public GlicInstanceCoordinatorBrowserTest {
 protected:
  struct InactiveSidePanelSetup {
    InactiveSidePanelSetup() = default;
    InactiveSidePanelSetup(InactiveSidePanelSetup&&) = default;
    InactiveSidePanelSetup& operator=(InactiveSidePanelSetup&&) = default;
    ~InactiveSidePanelSetup() = default;

    raw_ptr<tabs::TabInterface> inactive_tab = nullptr;
    raw_ptr<tabs::TabInterface> other_tab = nullptr;
    raw_ptr<GlicInstanceImpl> instance = nullptr;
    std::unique_ptr<views::ViewTracker> inactive_view_tracker;
  };

  views::View* FindViewByClassName(views::View* root,
                                   std::string_view class_name) {
    if (!root) {
      return nullptr;
    }
    if (root->GetClassName() == class_name) {
      return root;
    }
    for (views::View* child : root->children()) {
      if (views::View* match = FindViewByClassName(child, class_name)) {
        return match;
      }
    }
    return nullptr;
  }

  [[nodiscard]] TestResult<InactiveSidePanelSetup>
  SetupDetachedInstanceWithInactiveSidePanelTab() {
    InactiveSidePanelSetup setup;
    setup.inactive_tab = GetTabListInterface()->GetActiveTab();
    ASSIGN_OR_RETURN(setup.instance, OpenGlicForActiveTab());
    PreventBlankDeletionOnClose(setup.instance);

    setup.other_tab = CreateAndActivateTab(GURL("about:blank"));
    setup.instance->Show(ShowOptions::ForSidePanel(*setup.other_tab));
    RETURN_IF_ERROR(
        WaitForEmbedderActivationOrPeek(setup.instance, setup.other_tab));

    setup.instance->Detach(*setup.other_tab);
    RETURN_IF_ERROR(
        RunUntilEqual([&]() { return setup.instance->IsDetached(); }, true,
                      "Failed to wait for Glic to detach"));

    ActivateTab(setup.inactive_tab);
    RETURN_IF_ERROR(WaitForSidePanelState(
        setup.inactive_tab, GlicSidePanelCoordinator::State::kShown));
    RETURN_IF_ERROR(ActivateWindow(GetBrowser()));

    if (!setup.instance->IsDetached()) {
      return base::unexpected("Expected instance to remain detached");
    }

    views::View* content_parent =
        BrowserView::GetBrowserViewForBrowser(GetBrowser())
            ->side_panel()
            ->GetContentParentView();
    views::View* inactive_view =
        FindViewByClassName(content_parent, "InactiveGlicViewContainer");
    if (!inactive_view) {
      return base::unexpected("InactiveGlicViewContainer not found");
    }
    if (!inactive_view->GetWidget()->IsActive()) {
      return base::unexpected("Inactive view widget is not active");
    }
    if (inactive_view->HasFocus()) {
      return base::unexpected("Inactive view unexpectedly already has focus");
    }
    setup.inactive_view_tracker =
        std::make_unique<views::ViewTracker>(inactive_view);
    return setup;
  }
};

// Regression test for crbug.com/579573882.
// Verifies that focusing the inactive side panel view defers reactivation
// asynchronously so the view is not synchronously destroyed inside
// RequestFocus() / OnViewFocused().
IN_PROC_BROWSER_TEST_F(GlicInactiveSidePanelBrowserTest,
                       ActivationDeferredFromOnViewFocused) {
  ASSERT_OK_AND_ASSIGN(InactiveSidePanelSetup setup,
                       SetupDetachedInstanceWithInactiveSidePanelTab());

  {
    views::View* inactive_view = setup.inactive_view_tracker->view();
    views::ViewGuard guard(*inactive_view);
    inactive_view->RequestFocus();
  }

  ASSERT_OK(
      WaitForActiveEmbedderToMatchTab(setup.instance, setup.inactive_tab));
  EXPECT_FALSE(setup.instance->IsDetached());
  EXPECT_EQ(setup.inactive_view_tracker->view(), nullptr);
}

// Regression test for crbug.com/579573882.
// Verifies that if Tab 1 is deactivated synchronously after
// InactiveGlicViewContainer::RequestFocus(), the deferred activation task does
// not steal the active embedder onto backgrounded Tab 1.
IN_PROC_BROWSER_TEST_F(GlicInactiveSidePanelBrowserTest,
                       DoesNotActivateIfTabDeactivatedBeforeTaskRuns) {
  ASSERT_OK_AND_ASSIGN(InactiveSidePanelSetup setup,
                       SetupDetachedInstanceWithInactiveSidePanelTab());

  {
    views::View* inactive_view = setup.inactive_view_tracker->view();
    views::ViewGuard guard(*inactive_view);
    inactive_view->RequestFocus();
  }

  // Deactivate `inactive_tab` synchronously before the posted task runs, then
  // complete an async navigation on `other_tab` so the posted task has run on
  // the UI thread.
  ActivateTab(setup.other_tab);
  NavigateTab(*setup.other_tab, GetSimpleTestUrl());

  EXPECT_TRUE(setup.instance->IsDetached());
  EXPECT_EQ(setup.instance->GetActiveEmbedderTabForTesting(), nullptr);
  EXPECT_EQ(GetTabListInterface()->GetActiveTab(), setup.other_tab);
  EXPECT_NE(setup.instance->GetEmbedderForTab(setup.inactive_tab), nullptr);
  ASSERT_OK(WaitForSidePanelState(
      setup.inactive_tab, GlicSidePanelCoordinator::State::kBackgrounded));
}
#endif

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       ShowDoesNotCrashIfEmbedderDeactivatedDuringShow) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab);

  bool callback_ran = false;
  base::CallbackListSubscription subscription =
      coordinator().AddGlobalShowHideCallback(base::BindLambdaForTesting([&]() {
        if (!callback_ran) {
          callback_ran = true;
          if (auto* instance = static_cast<GlicInstanceImpl*>(
                  coordinator().GetActiveInstance())) {
            instance->Close(SidePanelEmbedderKey(tab), CloseOptions());
          }
        }
      }));

  auto* service = GlicKeyedService::Get(GetProfile());
  service->ShowUI(tab->GetBrowserWindowInterface(),
                  mojom::InvocationSource::kTopChromeButton);

  EXPECT_TRUE(callback_ran);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       ShowDoesNotCrashIfEmbedderUnboundDuringShow) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab);

  bool callback_ran = false;
  base::CallbackListSubscription subscription =
      coordinator().AddGlobalShowHideCallback(base::BindLambdaForTesting([&]() {
        if (!callback_ran) {
          callback_ran = true;
          if (auto* instance = static_cast<GlicInstanceImpl*>(
                  coordinator().GetActiveInstance())) {
            instance->UnbindEmbedder(SidePanelEmbedderKey(tab));
          }
        }
      }));

  auto* service = GlicKeyedService::Get(GetProfile());
  service->ShowUI(tab->GetBrowserWindowInterface(),
                  mojom::InvocationSource::kTopChromeButton);

  EXPECT_TRUE(callback_ran);
}

// Regression test for crbug.com/575606987.
// Verifies that calling Show() with kReshowInactive when a tab is already the
// active embedder, but its IsActivated() returns false, cleanly no-ops instead
// of attempting to show an inactive side panel embedder and crashing.
IN_PROC_BROWSER_TEST_F(
    GlicInstanceCoordinatorBrowserTest,
    ReshowInactiveWhenActiveEmbedderNotActivatedDoesNotCrash) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());

  // Set up a mock tab that starts activated. Provide a real WebContents that
  // outlives `instance_helper` so desktop `CreateTabData()` does not return
  // nullptr into `NotifyPinnedTabsChanged()` if the WebClient finishes binding
  // before `Show()` auto-pins `mock_tab`.
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(GetProfile()));
  tabs::MockTabInterface mock_tab;
  ui::UnownedUserDataHost user_data_host;
  ON_CALL(mock_tab, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(user_data_host));
  ON_CALL(mock_tab, GetProfile()).WillByDefault(testing::Return(GetProfile()));
  ON_CALL(mock_tab, GetContents())
      .WillByDefault(testing::Return(web_contents.get()));
  base::WeakPtrFactory<tabs::TabInterface> weak_factory(&mock_tab);
  ON_CALL(mock_tab, GetWeakPtr())
      .WillByDefault(testing::Return(weak_factory.GetWeakPtr()));
  ON_CALL(mock_tab, IsActivated()).WillByDefault(testing::Return(true));

  GlicInstanceHelper instance_helper(&mock_tab);

  // Make mock_tab the active embedder for the instance.
  SidePanelShowOptions side_panel_options{mock_tab};
  ShowOptions show_options{side_panel_options};
  instance->Show(show_options);
  ASSERT_TRUE(instance->IsActiveEmbedder(SidePanelEmbedderKey(mock_tab)));

  // Simulate the condition in crbug.com/575606987: the tab is the active
  // embedder, but its IsActivated() returns false (e.g. during Android Activity
  // recreation/reparenting where mCurrentTabSupplier was cleared).
  ON_CALL(mock_tab, IsActivated()).WillByDefault(testing::Return(false));
  ASSERT_TRUE(instance->IsActiveEmbedder(SidePanelEmbedderKey(mock_tab)));

  // Showing with kReshowInactive should safely no-op instead of attempting
  // to create an inactive side panel embedder and tripping
  // CHECK(!IsActiveEmbedder).
  ShowOptions reshow_options{side_panel_options};
  reshow_options.invocation_source = mojom::InvocationSource::kReshowInactive;
  instance->Show(reshow_options);

  EXPECT_TRUE(instance->IsActiveEmbedder(SidePanelEmbedderKey(mock_tab)));
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       CreateTabPinsNewTabDefault) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  tabs::TabInterface* original_tab = GetTabListInterface()->GetActiveTab();
  EXPECT_TRUE(GetInstanceForTab(original_tab));

  GlicTestTabAddedWaiter waiter(GetProfile());
  instance->CreateTab(GetSimpleTestUrl(),
                      /*open_in_background=*/false, std::nullopt,
                      base::DoNothing(), /*show_side_panel=*/true);
  tabs::TabInterface* new_tab = waiter.Wait();
  ASSERT_TRUE(new_tab);

  EXPECT_TRUE(
      instance->GetSharingManagerInternal().IsTabPinned(new_tab->GetHandle()));
}

class GlicInstanceCoordinatorGeicBrowserTest
    : public GlicInstanceCoordinatorBrowserTest {
 public:
  GlicInstanceCoordinatorGeicBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {
            {features::kGeic, {}},
        },
        /*disabled_features=*/{features::kGeicPinOnBind});
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    GlicInstanceCoordinatorBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitchASCII(::switches::kGeicGuestURL,
                                    GetGuestURL().spec());
    command_line->AppendSwitch(::switches::kGeicAllowAnyGuestURL);
    command_line->AppendSwitch(::switches::kGlicDev);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorGeicBrowserTest,
                       CreateTabDoesNotPinNewTabInGeic) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  tabs::TabInterface* original_tab = GetTabListInterface()->GetActiveTab();
  EXPECT_TRUE(GetInstanceForTab(original_tab));

  EXPECT_TRUE(instance->GetSharingManagerInternal().IsTabPinned(
      original_tab->GetHandle()));

  GlicTestTabAddedWaiter waiter(GetProfile());
  instance->CreateTab(GetSimpleTestUrl(),
                      /*open_in_background=*/false, std::nullopt,
                      base::DoNothing(), /*show_side_panel=*/true);
  tabs::TabInterface* new_tab = waiter.Wait();
  ASSERT_TRUE(new_tab);

  EXPECT_EQ(GetInstanceForTab(new_tab), instance);
  EXPECT_OK(WaitForEmbedderActivationOrPeek(instance, new_tab));
  EXPECT_TRUE(instance->GetSharingManagerInternal().IsTabPinned(
      original_tab->GetHandle()));
  EXPECT_FALSE(
      instance->GetSharingManagerInternal().IsTabPinned(new_tab->GetHandle()));
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorGeicBrowserTest,
                       LinkClickDoesNotPinNewTabInGeic) {
  SKIP_TEST_FOR_NON_DESKTOP_ANDROID();
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  tabs::TabInterface* original_tab = GetTabListInterface()->GetActiveTab();
  EXPECT_TRUE(instance->GetSharingManagerInternal().IsTabPinned(
      original_tab->GetHandle()));

  GlicTestTabAddedWaiter waiter(GetProfile());
  SimulateLinkClick(original_tab, /*ctrl_key=*/true, /*shift_key=*/true);
  tabs::TabInterface* new_tab = waiter.Wait();
  ASSERT_TRUE(new_tab);

  EXPECT_EQ(GetInstanceForTab(new_tab), instance);
  EXPECT_OK(WaitForEmbedderActivationOrPeek(instance, new_tab));
  EXPECT_TRUE(instance->GetSharingManagerInternal().IsTabPinned(
      original_tab->GetHandle()));
  EXPECT_FALSE(
      instance->GetSharingManagerInternal().IsTabPinned(new_tab->GetHandle()));
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorGeicBrowserTest,
                       BookmarkDoesNotPinNewTabInGeic) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  tabs::TabInterface* original_tab = GetTabListInterface()->GetActiveTab();
  EXPECT_TRUE(instance->GetSharingManagerInternal().IsTabPinned(
      original_tab->GetHandle()));

  tabs::TabInterface* new_tab = OpenBookmarkTab();
  ASSERT_TRUE(new_tab);

  EXPECT_EQ(GetInstanceForTab(new_tab), instance);
  EXPECT_OK(WaitForEmbedderActivationOrPeek(instance, new_tab));
  EXPECT_TRUE(instance->GetSharingManagerInternal().IsTabPinned(
      original_tab->GetHandle()));
  EXPECT_FALSE(
      instance->GetSharingManagerInternal().IsTabPinned(new_tab->GetHandle()));
}

class GlicInstanceCoordinatorGeicPinOnBindBrowserTest
    : public GlicInstanceCoordinatorGeicBrowserTest {
 public:
  GlicInstanceCoordinatorGeicPinOnBindBrowserTest() {
    pin_on_bind_feature_list_.InitAndEnableFeature(features::kGeicPinOnBind);
  }

 private:
  base::test::ScopedFeatureList pin_on_bind_feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorGeicPinOnBindBrowserTest,
                       LinkClickPinsNewTabInGeic) {
  SKIP_TEST_FOR_NON_DESKTOP_ANDROID();
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  tabs::TabInterface* original_tab = GetTabListInterface()->GetActiveTab();
  EXPECT_TRUE(instance->GetSharingManagerInternal().IsTabPinned(
      original_tab->GetHandle()));

  GlicTestTabAddedWaiter waiter(GetProfile());
  SimulateLinkClick(original_tab, /*ctrl_key=*/true, /*shift_key=*/true);
  tabs::TabInterface* new_tab = waiter.Wait();
  ASSERT_TRUE(new_tab);

  EXPECT_EQ(GetInstanceForTab(new_tab), instance);
  EXPECT_OK(WaitForEmbedderActivationOrPeek(instance, new_tab));
  EXPECT_TRUE(instance->GetSharingManagerInternal().IsTabPinned(
      original_tab->GetHandle()));
  EXPECT_TRUE(
      instance->GetSharingManagerInternal().IsTabPinned(new_tab->GetHandle()));
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorGeicPinOnBindBrowserTest,
                       CreateTabPinsNewTabInGeic) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  tabs::TabInterface* original_tab = GetTabListInterface()->GetActiveTab();
  EXPECT_TRUE(instance->GetSharingManagerInternal().IsTabPinned(
      original_tab->GetHandle()));

  GlicTestTabAddedWaiter waiter(GetProfile());
  instance->CreateTab(GetSimpleTestUrl(),
                      /*open_in_background=*/false, std::nullopt,
                      base::DoNothing(), /*show_side_panel=*/true);
  tabs::TabInterface* new_tab = waiter.Wait();
  ASSERT_TRUE(new_tab);

  EXPECT_EQ(GetInstanceForTab(new_tab), instance);
  EXPECT_OK(WaitForEmbedderActivationOrPeek(instance, new_tab));
  EXPECT_TRUE(instance->GetSharingManagerInternal().IsTabPinned(
      original_tab->GetHandle()));
  EXPECT_TRUE(
      instance->GetSharingManagerInternal().IsTabPinned(new_tab->GetHandle()));
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorGeicPinOnBindBrowserTest,
                       BookmarkPinsNewTabInGeic) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  tabs::TabInterface* original_tab = GetTabListInterface()->GetActiveTab();
  EXPECT_TRUE(instance->GetSharingManagerInternal().IsTabPinned(
      original_tab->GetHandle()));

  tabs::TabInterface* new_tab = OpenBookmarkTab();
  ASSERT_TRUE(new_tab);

  EXPECT_EQ(GetInstanceForTab(new_tab), instance);
  EXPECT_OK(WaitForEmbedderActivationOrPeek(instance, new_tab));
  EXPECT_TRUE(instance->GetSharingManagerInternal().IsTabPinned(
      original_tab->GetHandle()));
  EXPECT_TRUE(
      instance->GetSharingManagerInternal().IsTabPinned(new_tab->GetHandle()));
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       TogglePinsAllSelectedTabs) {
  tabs::TabInterface* tab0 = GetTabListInterface()->GetActiveTab();
  tabs::TabInterface* tab1 = CreateAndActivateTab(GURL("about:blank"));
  tabs::TabInterface* tab2 = CreateAndActivateTab(GURL("about:blank"));
  tabs::TabInterface* tab3 = CreateAndActivateTab(GURL("about:blank"));

  GetTabListInterface()->HighlightTabs(
      tab3->GetHandle(),
      {tab0->GetHandle(), tab2->GetHandle(), tab3->GetHandle()});

  ToggleGlicForActiveTab();
  ASSERT_OK_AND_ASSIGN(auto* instance, WaitForGlicOpen(tab3));
  ASSERT_OK(WaitForGlicClient(instance));

  EXPECT_THAT(instance->GetSharingManagerInternal().GetPinnedTabs(),
              testing::ElementsAre(tab0, tab2, tab3));
  EXPECT_FALSE(
      instance->GetSharingManagerInternal().IsTabPinned(tab1->GetHandle()));
  EXPECT_EQ(GetInstanceForTab(tab0), instance);
  EXPECT_EQ(GetInstanceForTab(tab2), instance);
  EXPECT_EQ(GetInstanceForTab(tab3), instance);
  EXPECT_EQ(GetInstanceForTab(tab1), nullptr);

  // Close while keeping the instance alive, add `tab1` to the selection, and
  // verify re-opening pins the newly selected tab onto the same instance.
  PreventDeletionOnClose(instance);
  ASSERT_OK(CloseGlicForTabAndWait(tab3));

  GetTabListInterface()->HighlightTabs(tab3->GetHandle(),
                                       {tab0->GetHandle(), tab1->GetHandle(),
                                        tab2->GetHandle(), tab3->GetHandle()});

  ToggleGlicForActiveTab();
  ASSERT_OK_AND_ASSIGN(instance, WaitForGlicOpen(tab3));
  EXPECT_THAT(instance->GetSharingManagerInternal().GetPinnedTabs(),
              testing::ElementsAre(tab0, tab2, tab3, tab1));
  EXPECT_EQ(GetInstanceForTab(tab1), instance);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       DefaultInvokePinsAllSelectedTabs) {
  tabs::TabInterface* tab0 = GetTabListInterface()->GetActiveTab();
  tabs::TabInterface* tab1 = CreateAndActivateTab(GURL("about:blank"));
  tabs::TabInterface* tab2 = CreateAndActivateTab(GURL("about:blank"));

  GetTabListInterface()->HighlightTabs(tab2->GetHandle(),
                                       {tab0->GetHandle(), tab2->GetHandle()});

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(mojom::InvocationSource::kTopChromeButton);
  options.target.surface = DefaultSurface{GetBrowser()};
  options.on_success = success_future.GetCallback();
  coordinator().Invoke(std::move(options));

  EXPECT_TRUE(success_future.Wait());
  ASSERT_OK_AND_ASSIGN(auto* instance, WaitForGlicOpen(tab2));

  EXPECT_THAT(instance->GetSharingManagerInternal().GetPinnedTabs(),
              testing::ElementsAre(tab0, tab2));
  EXPECT_FALSE(
      instance->GetSharingManagerInternal().IsTabPinned(tab1->GetHandle()));
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorBrowserTest,
                       CloseAllForLockedFullscreenClosesAllEmbedders) {
#if !BUILDFLAG(IS_ANDROID)
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * detached_instance,
                       OpenGlicForActiveTabAndDetach());
  PreventBlankDeletionOnClose(detached_instance);
#endif

  tabs::TabInterface* tab1 =
      GetTabListInterface()->OpenTab(GURL("about:blank"), -1);
  GetTabListInterface()->ActivateTab(tab1->GetHandle());
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance1, OpenGlicForActiveTab());
  PreventBlankDeletionOnClose(instance1);

  // Open and activate a second tab and bind Glic to it so `tab1` holds a
  // backgrounded inactive side panel embedder while `tab2` is actively showing.
  tabs::TabInterface* tab2 =
      GetTabListInterface()->OpenTab(GURL("about:blank"), -1);
  GetTabListInterface()->ActivateTab(tab2->GetHandle());
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance2, OpenGlicForTab(tab2));
  PreventBlankDeletionOnClose(instance2);

  service()->CloseAllForLockedFullscreen();
  ASSERT_OK(
      WaitForSidePanelState(tab1, GlicSidePanelCoordinator::State::kClosed));

  EXPECT_FALSE(coordinator().IsAnyPanelShowing());
#if !BUILDFLAG(IS_ANDROID)
  EXPECT_FALSE(detached_instance->IsShowing());
  EXPECT_FALSE(detached_instance->IsDetached());
  EXPECT_TRUE(detached_instance->IsHibernated());
#endif
  EXPECT_FALSE(instance1->IsShowing());
  EXPECT_TRUE(instance1->IsHibernated());
  EXPECT_FALSE(instance2->IsShowing());
  EXPECT_TRUE(instance2->IsHibernated());

  // Activating `tab1` after closing all embedders must not re-show Glic.
  GetTabListInterface()->ActivateTab(tab1->GetHandle());
  EXPECT_FALSE(coordinator().IsAnyPanelShowing());
  EXPECT_FALSE(instance1->IsShowing());
}

// Wayfinding only tracks the desktop side panel.
#if !BUILDFLAG(IS_ANDROID)
class GlicInstanceCoordinatorWayfindingBrowserTest
    : public GlicInstanceCoordinatorBrowserTest {
 protected:
  // Sets `cued` when the Ask Gemini button in `window` plays the cue.
  base::CallbackListSubscription WatchForCue(BrowserWindowInterface* window,
                                             bool& cued) {
    return ui::ElementTracker::GetElementTracker()->AddCustomEventCallback(
        kGlicWayfindingCuePlayedEventId,
        BrowserElements::From(window)->GetContext(),
        base::BindLambdaForTesting(
            [&cued](ui::TrackedElement*) { cued = true; }));
  }

  // Opens Glic in `tab` from right-click and closes it, which cues the
  // profile. The instance is kept alive for later opens.
  [[nodiscard]] TestResult<> OpenAndCloseToCue(tabs::TabInterface* tab) {
    base::HistogramTester histograms;
    coordinator().Show(tab->GetBrowserWindowInterface(),
                       mojom::InvocationSource::kWebContentsContextMenuPage);
    ASSIGN_OR_RETURN(GlicInstanceImpl * instance, WaitForGlicOpen(tab));
    PreventDeletionOnClose(instance);
    instance->host().ClosePanel();
    RETURN_IF_ERROR(WaitForGlicClose(instance));
    base::RunLoop().RunUntilIdle();
    if (histograms.GetBucketCount("Glic.Wayfinding.CueResult",
                                  WayfindingCueResult::kWouldCue) != 1) {
      return base::unexpected("Closing Glic didn't cue");
    }
    return base::ok();
  }

 private:
  base::test::ScopedFeatureList feature_list_{
      features::kGlicAskGeminiWayfinding};
};

namespace {

constexpr char kWayfindingButtonOpen[] =
    "Glic.Wayfinding.FirstSelfStartedOpen.TimeSinceCue.Button";

}  // namespace

// Only closes the user caused reach the Wayfinding controller.
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorWayfindingBrowserTest,
                       UserCloseIsReported) {
  base::HistogramTester histograms;
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  bool cued = false;
  base::CallbackListSubscription subscription =
      WatchForCue(tab->GetBrowserWindowInterface(), cued);
  coordinator().Show(tab->GetBrowserWindowInterface(),
                     mojom::InvocationSource::kWebContentsContextMenuPage);
  ASSERT_OK_AND_ASSIGN(auto* instance, WaitForGlicOpen(tab));
  PreventDeletionOnClose(instance);

  instance->host().ClosePanel();
  ASSERT_OK(WaitForGlicClose(instance));
  base::RunLoop().RunUntilIdle();

  histograms.ExpectUniqueSample("Glic.Wayfinding.CueResult",
                                WayfindingCueResult::kWouldCue, 1);
  EXPECT_TRUE(cued);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorWayfindingBrowserTest,
                       ButtonToggleCloseEndsEligibility) {
  base::HistogramTester histograms;
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  coordinator().Show(tab->GetBrowserWindowInterface(),
                     mojom::InvocationSource::kWebContentsContextMenuPage);
  ASSERT_OK_AND_ASSIGN(auto* instance, WaitForGlicOpen(tab));
  PreventDeletionOnClose(instance);

  // Closing via the Ask Gemini button isn't tagged as a user close.
  ToggleGlicForActiveTab();
  ASSERT_OK(WaitForGlicClose(instance));
  base::RunLoop().RunUntilIdle();

  histograms.ExpectTotalCount("Glic.Wayfinding.CueResult", 0);

  // Having used the button to toggle Glic off ends eligibility for later
  // closes.
  coordinator().Show(tab->GetBrowserWindowInterface(),
                     mojom::InvocationSource::kWebContentsContextMenuPage);
  ASSERT_OK_AND_ASSIGN(instance, WaitForGlicOpen(tab));
  PreventDeletionOnClose(instance);
  instance->host().ClosePanel();
  ASSERT_OK(WaitForGlicClose(instance));
  base::RunLoop().RunUntilIdle();

  histograms.ExpectUniqueSample("Glic.Wayfinding.CueResult",
                                WayfindingCueResult::kNotEligible, 1);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorWayfindingBrowserTest,
                       HotkeyToggleCloseEndsEligibility) {
  base::HistogramTester histograms;
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  BrowserWindowInterface* window = tab->GetBrowserWindowInterface();
  coordinator().Show(window,
                     mojom::InvocationSource::kWebContentsContextMenuPage);
  ASSERT_OK_AND_ASSIGN(auto* instance, WaitForGlicOpen(tab));
  PreventDeletionOnClose(instance);

  coordinator().Toggle(window, /*prevent_close=*/false,
                       mojom::InvocationSource::kOsHotkey);
  ASSERT_OK(WaitForGlicClose(instance));
  base::RunLoop().RunUntilIdle();

  histograms.ExpectTotalCount("Glic.Wayfinding.CueResult", 0);

  coordinator().Show(window,
                     mojom::InvocationSource::kWebContentsContextMenuPage);
  ASSERT_OK_AND_ASSIGN(instance, WaitForGlicOpen(tab));
  PreventDeletionOnClose(instance);
  instance->host().ClosePanel();
  ASSERT_OK(WaitForGlicClose(instance));
  base::RunLoop().RunUntilIdle();

  histograms.ExpectUniqueSample("Glic.Wayfinding.CueResult",
                                WayfindingCueResult::kNotEligible, 1);
}

// Opening Glic from the button after a cue is recorded.
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorWayfindingBrowserTest,
                       ButtonOpenAfterCueIsRecorded) {
  base::HistogramTester histograms;
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK(OpenAndCloseToCue(tab));

  ToggleGlicForActiveTab();
  ASSERT_OK(WaitForGlicOpen(tab));

  histograms.ExpectTotalCount(kWayfindingButtonOpen, 1);
}

// Closing Glic with the button after a cue isn't recorded as an open, and
// stops a later button open from being recorded.
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorWayfindingBrowserTest,
                       ButtonToggleCloseAfterCueIsNotRecorded) {
  base::HistogramTester histograms;
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK(OpenAndCloseToCue(tab));

  coordinator().Show(tab->GetBrowserWindowInterface(),
                     mojom::InvocationSource::kWebContentsContextMenuPage);
  ASSERT_OK_AND_ASSIGN(auto* instance, WaitForGlicOpen(tab));
  PreventDeletionOnClose(instance);
  ToggleGlicForActiveTab();
  ASSERT_OK(WaitForGlicClose(instance));
  histograms.ExpectTotalCount(kWayfindingButtonOpen, 0);

  ToggleGlicForActiveTab();
  ASSERT_OK(WaitForGlicOpen(tab));
  histograms.ExpectTotalCount(kWayfindingButtonOpen, 0);
}

// Opening Glic from the hotkey after a cue is recorded.
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorWayfindingBrowserTest,
                       HotkeyOpenAfterCueIsRecorded) {
  base::HistogramTester histograms;
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK(OpenAndCloseToCue(tab));

  coordinator().Toggle(tab->GetBrowserWindowInterface(),
                       /*prevent_close=*/false,
                       mojom::InvocationSource::kOsHotkey);
  ASSERT_OK(WaitForGlicOpen(tab));

  static constexpr char kWayfindingHotkeyOpen[] =
      "Glic.Wayfinding.FirstSelfStartedOpen.TimeSinceCue.Hotkey";
  histograms.ExpectTotalCount(kWayfindingHotkeyOpen, 1);
  histograms.ExpectTotalCount(kWayfindingButtonOpen, 0);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorWayfindingBrowserTest,
                       ConversationSwitchIsNotReported) {
  base::HistogramTester histograms;
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  coordinator().Show(tab->GetBrowserWindowInterface(),
                     mojom::InvocationSource::kWebContentsContextMenuPage);
  ASSERT_OK_AND_ASSIGN(auto* instance, WaitForGlicOpen(tab));
  auto info_a = mojom::ConversationInfo::New();
  info_a->conversation_id = "conv-a";
  instance->RegisterConversation(std::move(info_a), base::DoNothing());

  auto info_b = mojom::ConversationInfo::New();
  info_b->conversation_id = "conv-b";
  coordinator().SwitchConversation(*instance, ShowOptions::ForSidePanel(*tab),
                                   std::move(info_b), base::DoNothing());
  ASSERT_OK(WaitForGlicOpen(tab));
  base::RunLoop().RunUntilIdle();

  histograms.ExpectTotalCount("Glic.Wayfinding.CueResult", 0);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorWayfindingBrowserTest,
                       TabSwitchIsReported) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  tabs::TabInterface* other_tab = CreateAndActivateTab(GURL("about:blank"));
  GetTabListInterface()->ActivateTab(tab->GetHandle());
  coordinator().Show(tab->GetBrowserWindowInterface(),
                     mojom::InvocationSource::kWebContentsContextMenuPage);
  ASSERT_OK(WaitForGlicOpen(tab));
  base::HistogramTester histograms;

  GetTabListInterface()->ActivateTab(other_tab->GetHandle());
  ASSERT_OK(WaitForSidePanelState(
      tab, GlicSidePanelCoordinator::State::kBackgrounded));
  base::RunLoop().RunUntilIdle();

  histograms.ExpectUniqueSample("Glic.Wayfinding.CueResult",
                                WayfindingCueResult::kWouldCue, 1);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorWayfindingBrowserTest,
                       TabSwitchToTabShowingGlicIsNotReported) {
  tabs::TabInterface* tab0 = GetTabListInterface()->GetActiveTab();
  coordinator().Show(tab0->GetBrowserWindowInterface(),
                     mojom::InvocationSource::kWebContentsContextMenuPage);
  ASSERT_OK(WaitForGlicOpen(tab0));
  tabs::TabInterface* tab1 = CreateAndActivateTab(GURL("about:blank"));
  coordinator().Show(tab1->GetBrowserWindowInterface(),
                     mojom::InvocationSource::kWebContentsContextMenuPage);
  ASSERT_OK(WaitForGlicOpen(tab1));
  base::RunLoop().RunUntilIdle();
  base::HistogramTester histograms;

  GetTabListInterface()->ActivateTab(tab0->GetHandle());
  ASSERT_OK(WaitForGlicOpen(tab0));
  base::RunLoop().RunUntilIdle();

  histograms.ExpectTotalCount("Glic.Wayfinding.CueResult", 0);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorWayfindingBrowserTest,
                       LinkOpenedFromPanelIsNotReported) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  coordinator().Show(tab->GetBrowserWindowInterface(),
                     mojom::InvocationSource::kWebContentsContextMenuPage);
  ASSERT_OK_AND_ASSIGN(auto* instance, WaitForGlicOpen(tab));
  base::HistogramTester histograms;

  // Glic follows the link to the new foreground tab.
  GlicTestTabAddedWaiter waiter(GetProfile());
  instance->CreateTab(GetSimpleTestUrl(), /*open_in_background=*/false,
                      std::nullopt, base::DoNothing(),
                      /*show_side_panel=*/true);
  tabs::TabInterface* new_tab = waiter.Wait();
  ASSERT_TRUE(new_tab);
  ASSERT_OK(WaitForGlicOpen(new_tab));
  base::RunLoop().RunUntilIdle();

  histograms.ExpectTotalCount("Glic.Wayfinding.CueResult", 0);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorWayfindingBrowserTest,
                       WindowCloseIsNotReported) {
  BrowserWindowInterface* window = CreateAdditionalBrowserWindow();
  tabs::TabInterface* tab = TabListInterface::From(window)->GetActiveTab();
  coordinator().Show(window,
                     mojom::InvocationSource::kWebContentsContextMenuPage);
  ASSERT_OK(WaitForGlicOpen(tab));
  base::HistogramTester histograms;

  window->GetTabStripModel()->CloseAllTabs();
  base::RunLoop().RunUntilIdle();

  histograms.ExpectTotalCount("Glic.Wayfinding.CueResult", 0);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorWayfindingBrowserTest,
                       TabCloseIsReported) {
  base::HistogramTester histograms;
  tabs::TabInterface* tab = CreateAndActivateTab(GURL("about:blank"));
  coordinator().Show(tab->GetBrowserWindowInterface(),
                     mojom::InvocationSource::kWebContentsContextMenuPage);
  ASSERT_OK(WaitForGlicOpen(tab));

  GetTabListInterface()->CloseTab(tab->GetHandle());
  base::RunLoop().RunUntilIdle();

  histograms.ExpectUniqueSample("Glic.Wayfinding.CueResult",
                                WayfindingCueResult::kWouldCue, 1);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorWayfindingBrowserTest,
                       TabCloseWithGlicStillShowingIsNotReported) {
  tabs::TabInterface* tab0 = GetTabListInterface()->GetActiveTab();
  tabs::TabInterface* tab1 = CreateAndActivateTab(GURL("about:blank"));
  GetTabListInterface()->HighlightTabs(tab1->GetHandle(),
                                       {tab0->GetHandle(), tab1->GetHandle()});
  coordinator().Show(tab1->GetBrowserWindowInterface(),
                     mojom::InvocationSource::kWebContentsContextMenuPage);
  ASSERT_OK(WaitForGlicOpen(tab1));
  base::HistogramTester histograms;

  // Glic is shared with `tab0`, so it reshows there.
  GetTabListInterface()->CloseTab(tab1->GetHandle());
  ASSERT_OK(WaitForGlicOpen(tab0));
  base::RunLoop().RunUntilIdle();

  histograms.ExpectTotalCount("Glic.Wayfinding.CueResult", 0);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorWayfindingBrowserTest,
                       BackgroundTabCloseIsNotReported) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  tabs::TabInterface* other_tab = CreateAndActivateTab(GURL("about:blank"));
  GetTabListInterface()->ActivateTab(tab->GetHandle());
  coordinator().Show(tab->GetBrowserWindowInterface(),
                     mojom::InvocationSource::kWebContentsContextMenuPage);
  ASSERT_OK(WaitForGlicOpen(tab));
  GetTabListInterface()->ActivateTab(other_tab->GetHandle());
  ASSERT_OK(WaitForSidePanelState(
      tab, GlicSidePanelCoordinator::State::kBackgrounded));
  base::RunLoop().RunUntilIdle();
  base::HistogramTester histograms;

  // Leaving was already counted at the tab switch.
  GetTabListInterface()->CloseTab(tab->GetHandle());
  base::RunLoop().RunUntilIdle();

  histograms.ExpectTotalCount("Glic.Wayfinding.CueResult", 0);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorWayfindingBrowserTest,
                       PromotionsDisabledByPolicyIsSkipped) {
  base::HistogramTester histograms;
  g_browser_process->local_state()->SetBoolean(::prefs::kPromotionsEnabled,
                                               false);
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  coordinator().Show(tab->GetBrowserWindowInterface(),
                     mojom::InvocationSource::kWebContentsContextMenuPage);
  ASSERT_OK_AND_ASSIGN(auto* instance, WaitForGlicOpen(tab));
  PreventDeletionOnClose(instance);

  instance->host().ClosePanel();
  ASSERT_OK(WaitForGlicClose(instance));
  base::RunLoop().RunUntilIdle();

  histograms.ExpectUniqueSample("Glic.Wayfinding.CueResult",
                                WayfindingCueResult::kPromotionsDisabled, 1);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorWayfindingBrowserTest,
                       UnpinnedButtonIsSkipped) {
  base::HistogramTester histograms;
  GetProfile()->GetPrefs()->SetBoolean(prefs::kGlicPinnedToTabstrip, false);
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  coordinator().Show(tab->GetBrowserWindowInterface(),
                     mojom::InvocationSource::kWebContentsContextMenuPage);
  ASSERT_OK_AND_ASSIGN(auto* instance, WaitForGlicOpen(tab));
  PreventDeletionOnClose(instance);

  instance->host().ClosePanel();
  ASSERT_OK(WaitForGlicClose(instance));
  base::RunLoop().RunUntilIdle();

  histograms.ExpectUniqueSample("Glic.Wayfinding.CueResult",
                                WayfindingCueResult::kButtonHidden, 1);
}

class GlicInstanceCoordinatorWayfindingPromoBrowserTest
    : public GlicInstanceCoordinatorWayfindingBrowserTest {
 public:
  void SetUpInProcessBrowserTestFixture() override {
    GlicInstanceCoordinatorWayfindingBrowserTest::
        SetUpInProcessBrowserTestFixture();
    user_education_override_ =
        BrowserWindowFeatures::GetUserDataFactoryForTesting()
            .AddOverrideForTesting(base::BindRepeating(
                [](std::vector<base::WeakPtr<BrowserWindowInterface>>* windows,
                   BrowserWindowInterface& window) {
                  windows->push_back(window.GetWeakPtr());
                  return std::make_unique<
                      testing::NiceMock<MockBrowserUserEducationInterface>>(
                      &window);
                },
                base::Unretained(&windows_)));
  }

  void TearDownOnMainThread() override {
    // Mocks are owned by their browser windows and outlive the test body; clear
    // expectations and default actions before teardown drains tasks or closes
    // windows so callbacks cannot touch destroyed test-body locals.
    for (const base::WeakPtr<BrowserWindowInterface>& window : windows_) {
      if (window) {
        if (MockBrowserUserEducationInterface* mock =
                user_education(window.get())) {
          testing::Mock::VerifyAndClear(mock);
        }
      }
    }
    GlicInstanceCoordinatorWayfindingBrowserTest::TearDownOnMainThread();
  }

 protected:
  MockBrowserUserEducationInterface* user_education(
      BrowserWindowInterface* window) {
    return static_cast<MockBrowserUserEducationInterface*>(
        BrowserUserEducationInterface::From(window));
  }

 private:
  // Declared before `user_education_override_` so the override unregisters
  // before this vector is destroyed.
  std::vector<base::WeakPtr<BrowserWindowInterface>> windows_;
  ui::UserDataFactory::ScopedOverride user_education_override_;
};

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorWayfindingPromoBrowserTest,
                       PromoShowingIsSkipped) {
  base::HistogramTester histograms;
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  BrowserWindowInterface* window = tab->GetBrowserWindowInterface();
  coordinator().Show(window,
                     mojom::InvocationSource::kWebContentsContextMenuPage);
  ASSERT_OK_AND_ASSIGN(auto* instance, WaitForGlicOpen(tab));
  PreventDeletionOnClose(instance);
  EXPECT_CALL(*user_education(window), IsAnyFeaturePromoActive())
      .WillRepeatedly(testing::Return(true));

  instance->host().ClosePanel();
  ASSERT_OK(WaitForGlicClose(instance));
  base::RunLoop().RunUntilIdle();

  histograms.ExpectUniqueSample("Glic.Wayfinding.CueResult",
                                WayfindingCueResult::kPromoShowing, 1);
}

namespace {

struct TipResultCase {
  user_education::FeaturePromoResult result;
  bool cues;
};

}  // namespace

// The cue plays with the tip, or without it if the tip won't show for this
// user. Something that only holds the tip back for now holds back the cue too,
// without counting it.
class GlicInstanceCoordinatorWayfindingTipResultBrowserTest
    : public GlicInstanceCoordinatorWayfindingPromoBrowserTest,
      public testing::WithParamInterface<TipResultCase> {};

IN_PROC_BROWSER_TEST_P(GlicInstanceCoordinatorWayfindingTipResultBrowserTest,
                       CuesOnlyIfTipResolves) {
  base::HistogramTester histograms;
  GetProfile()->GetPrefs()->SetTime(prefs::kGlicLastPromptTime,
                                    base::Time::Now());
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  BrowserWindowInterface* window = tab->GetBrowserWindowInterface();
  user_education::FeaturePromoController::ShowPromoResultCallback tip_callback;
  ON_CALL(*user_education(window), MaybeShowFeaturePromo)
      .WillByDefault([&](user_education::FeaturePromoParams params) {
        if (&*params.feature ==
            &feature_engagement::kIPHGlicAskGeminiWayfindingFeature) {
          tip_callback = std::move(params.show_promo_result_callback);
        }
        return true;
      });
  bool cued = false;
  base::CallbackListSubscription cue_subscription = WatchForCue(window, cued);

  coordinator().Show(window,
                     mojom::InvocationSource::kWebContentsContextMenuPage);
  ASSERT_OK_AND_ASSIGN(auto* instance, WaitForGlicOpen(tab));
  PreventDeletionOnClose(instance);
  instance->host().ClosePanel();
  ASSERT_OK(WaitForGlicClose(instance));
  ASSERT_TRUE(base::test::RunUntil([&]() { return !tip_callback.is_null(); }));

  std::move(tip_callback).Run(GetParam().result);
  histograms.ExpectUniqueSample("Glic.Wayfinding.CueResult",
                                GetParam().cues
                                    ? WayfindingCueResult::kWouldCue
                                    : WayfindingCueResult::kTipNotShown,
                                1);
  EXPECT_EQ(cued, GetParam().cues);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    GlicInstanceCoordinatorWayfindingTipResultBrowserTest,
    testing::Values(
        TipResultCase{user_education::FeaturePromoResult::Success(), true},
        TipResultCase{user_education::FeaturePromoResult::kFeatureDisabled,
                      true},
        TipResultCase{user_education::FeaturePromoResult::kBlockedByConfig,
                      true},
        TipResultCase{user_education::FeaturePromoResult::kBlockedByNewProfile,
                      true},
        TipResultCase{user_education::FeaturePromoResult::kPermanentlyDismissed,
                      true},
        TipResultCase{user_education::FeaturePromoResult::kBlockedByPromo,
                      false}));

// Closing Glic in a second window while a tip is still pending for the first
// aborts the first window's tip before requesting the second, so the
// per-profile promo queue doesn't reject the second request or leave the first
// tip up without a cue.
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorWayfindingPromoBrowserTest,
                       SecondWindowCloseCancelsPendingTipFromFirstWindow) {
  base::HistogramTester histograms;
  GetProfile()->GetPrefs()->SetTime(prefs::kGlicLastPromptTime,
                                    base::Time::Now());
  tabs::TabInterface* tab1 = GetTabListInterface()->GetActiveTab();
  BrowserWindowInterface* window1 = tab1->GetBrowserWindowInterface();
  BrowserWindowInterface* window2 =
      PlatformBrowserTest::CreateBrowser(GetProfile());
  tabs::TabInterface* tab2 = TabListInterface::From(window2)->GetActiveTab();

  const base::Feature& tip =
      feature_engagement::kIPHGlicAskGeminiWayfindingFeature;
  user_education::FeaturePromoController::ShowPromoResultCallback tip_cb1;
  user_education::FeaturePromoController::ShowPromoResultCallback tip_cb2;
  bool window1_tip_aborted = false;
  bool window1_aborted_before_window2_requested = false;

  ON_CALL(*user_education(window1), MaybeShowFeaturePromo)
      .WillByDefault([&](user_education::FeaturePromoParams params) {
        if (&*params.feature == &tip) {
          tip_cb1 = std::move(params.show_promo_result_callback);
        }
        return true;
      });
  ON_CALL(*user_education(window1), AbortFeaturePromo(testing::Ref(tip)))
      .WillByDefault([&](const base::Feature&) {
        window1_tip_aborted = true;
        return true;
      });
  ON_CALL(*user_education(window2), MaybeShowFeaturePromo)
      .WillByDefault([&](user_education::FeaturePromoParams params) {
        if (&*params.feature == &tip) {
          window1_aborted_before_window2_requested = window1_tip_aborted;
          tip_cb2 = std::move(params.show_promo_result_callback);
        }
        return true;
      });

  bool cued1 = false;
  bool cued2 = false;
  base::CallbackListSubscription sub1 = WatchForCue(window1, cued1);
  base::CallbackListSubscription sub2 = WatchForCue(window2, cued2);

  // Open Glic in both windows first so opening in window2 doesn't cancel
  // window1's pending tip via OnInvoke()/OnPanelShown().
  coordinator().Show(window1,
                     mojom::InvocationSource::kWebContentsContextMenuPage);
  ASSERT_OK_AND_ASSIGN(auto* instance1, WaitForGlicOpen(tab1));
  PreventDeletionOnClose(instance1);

  coordinator().Show(window2,
                     mojom::InvocationSource::kWebContentsContextMenuPage);
  ASSERT_OK_AND_ASSIGN(auto* instance2, WaitForGlicOpen(tab2));
  PreventDeletionOnClose(instance2);

  instance1->host().ClosePanel();
  ASSERT_OK(WaitForGlicClose(instance1));
  ASSERT_TRUE(base::test::RunUntil([&]() { return !tip_cb1.is_null(); }));

  instance2->host().ClosePanel();
  ASSERT_OK(WaitForGlicClose(instance2));
  ASSERT_TRUE(base::test::RunUntil([&]() { return !tip_cb2.is_null(); }));

  EXPECT_TRUE(window1_tip_aborted);
  EXPECT_TRUE(window1_aborted_before_window2_requested);

  std::move(tip_cb1).Run(user_education::FeaturePromoResult::kCanceled);
  histograms.ExpectTotalCount("Glic.Wayfinding.CueResult", 0);
  EXPECT_FALSE(cued1);

  std::move(tip_cb2).Run(user_education::FeaturePromoResult::Success());
  histograms.ExpectUniqueSample("Glic.Wayfinding.CueResult",
                                WayfindingCueResult::kWouldCue, 1);
  EXPECT_FALSE(cued1);
  EXPECT_TRUE(cued2);
}

// User Education posts the result of a tip dropped by reopening Glic. It must
// not resolve the tip for the next close.
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorWayfindingPromoBrowserTest,
                       DroppedTipResultDoesNotResolveNextTip) {
  base::HistogramTester histograms;
  GetProfile()->GetPrefs()->SetTime(prefs::kGlicLastPromptTime,
                                    base::Time::Now());
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  BrowserWindowInterface* window = tab->GetBrowserWindowInterface();
  std::vector<user_education::FeaturePromoController::ShowPromoResultCallback>
      tip_callbacks;
  ON_CALL(*user_education(window), MaybeShowFeaturePromo)
      .WillByDefault([&](user_education::FeaturePromoParams params) {
        if (&*params.feature ==
            &feature_engagement::kIPHGlicAskGeminiWayfindingFeature) {
          tip_callbacks.push_back(std::move(params.show_promo_result_callback));
        }
        return true;
      });
  bool cued = false;
  base::CallbackListSubscription cue_subscription = WatchForCue(window, cued);

  for (size_t i = 0; i < 2; ++i) {
    coordinator().Show(window,
                       mojom::InvocationSource::kWebContentsContextMenuPage);
    ASSERT_OK_AND_ASSIGN(auto* instance, WaitForGlicOpen(tab));
    PreventDeletionOnClose(instance);
    instance->host().ClosePanel();
    ASSERT_OK(WaitForGlicClose(instance));
    ASSERT_TRUE(
        base::test::RunUntil([&]() { return tip_callbacks.size() == i + 1; }));
  }

  std::move(tip_callbacks[0])
      .Run(user_education::FeaturePromoResult::kCanceled);
  histograms.ExpectTotalCount("Glic.Wayfinding.CueResult", 0);
  std::move(tip_callbacks[1])
      .Run(user_education::FeaturePromoResult::Success());
  histograms.ExpectUniqueSample("Glic.Wayfinding.CueResult",
                                WayfindingCueResult::kWouldCue, 1);
  EXPECT_TRUE(cued);
}

// A tip whose window closes while it's pending is dropped without a sample,
// even though User Education later reports it as not shown.
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorWayfindingPromoBrowserTest,
                       WindowCloseDropsPendingTipWithoutRecording) {
  base::HistogramTester histograms;
  GetProfile()->GetPrefs()->SetTime(prefs::kGlicLastPromptTime,
                                    base::Time::Now());
  BrowserWindowInterface* window =
      PlatformBrowserTest::CreateBrowser(GetProfile());
  tabs::TabInterface* tab = TabListInterface::From(window)->GetActiveTab();
  user_education::FeaturePromoController::ShowPromoResultCallback tip_callback;
  ON_CALL(*user_education(window), MaybeShowFeaturePromo)
      .WillByDefault([&](user_education::FeaturePromoParams params) {
        if (&*params.feature ==
            &feature_engagement::kIPHGlicAskGeminiWayfindingFeature) {
          tip_callback = std::move(params.show_promo_result_callback);
        }
        return true;
      });

  coordinator().Show(window,
                     mojom::InvocationSource::kWebContentsContextMenuPage);
  ASSERT_OK_AND_ASSIGN(auto* instance, WaitForGlicOpen(tab));
  PreventDeletionOnClose(instance);
  instance->host().ClosePanel();
  ASSERT_OK(WaitForGlicClose(instance));
  ASSERT_TRUE(base::test::RunUntil([&]() { return !tip_callback.is_null(); }));

  CloseBrowserSynchronously(window);
  std::move(tip_callback)
      .Run(user_education::FeaturePromoResult::kAnchorNotVisible);
  histograms.ExpectTotalCount("Glic.Wayfinding.CueResult", 0);
}

// Toggling Glic closed via the Ask Gemini button in another window ends
// eligibility and aborts an already-showing tip in the first window.
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorWayfindingPromoBrowserTest,
                       ToggleCloseInSecondWindowAbortsShowingTip) {
  GetProfile()->GetPrefs()->SetTime(prefs::kGlicLastPromptTime,
                                    base::Time::Now());
  tabs::TabInterface* tab1 = GetTabListInterface()->GetActiveTab();
  BrowserWindowInterface* window1 = tab1->GetBrowserWindowInterface();
  BrowserWindowInterface* window2 =
      PlatformBrowserTest::CreateBrowser(GetProfile());
  tabs::TabInterface* tab2 = TabListInterface::From(window2)->GetActiveTab();

  const base::Feature& tip =
      feature_engagement::kIPHGlicAskGeminiWayfindingFeature;
  user_education::FeaturePromoController::ShowPromoResultCallback tip_cb;
  bool tip_aborted = false;
  ON_CALL(*user_education(window1), MaybeShowFeaturePromo)
      .WillByDefault([&](user_education::FeaturePromoParams params) {
        if (&*params.feature == &tip) {
          tip_cb = std::move(params.show_promo_result_callback);
        }
        return true;
      });
  ON_CALL(*user_education(window1), AbortFeaturePromo(testing::Ref(tip)))
      .WillByDefault([&](const base::Feature&) {
        tip_aborted = true;
        return true;
      });

  coordinator().Show(window1,
                     mojom::InvocationSource::kWebContentsContextMenuPage);
  ASSERT_OK_AND_ASSIGN(auto* instance1, WaitForGlicOpen(tab1));
  PreventDeletionOnClose(instance1);

  coordinator().Show(window2,
                     mojom::InvocationSource::kWebContentsContextMenuPage);
  ASSERT_OK_AND_ASSIGN(auto* instance2, WaitForGlicOpen(tab2));
  PreventDeletionOnClose(instance2);

  instance1->host().ClosePanel();
  ASSERT_OK(WaitForGlicClose(instance1));
  ASSERT_TRUE(base::test::RunUntil([&]() { return !tip_cb.is_null(); }));
  std::move(tip_cb).Run(user_education::FeaturePromoResult::Success());
  EXPECT_FALSE(tip_aborted);

  coordinator().Toggle(window2, /*prevent_close=*/false,
                       mojom::InvocationSource::kTopChromeButton);
  ASSERT_OK(WaitForGlicClose(instance2));
  EXPECT_TRUE(tip_aborted);
}

namespace {

// Whether the Ask Gemini button in `window` has its Gemini-open look, whose
// tooltip offers to close Glic.
bool HasGeminiOpenLook(BrowserWindowInterface* window) {
  views::View* button =
      views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
          kGlicButtonElementId, BrowserElements::From(window)->GetContext());
  return button &&
         button->GetTooltipText() ==
             l10n_util::GetStringUTF16(IDS_GLIC_TAB_STRIP_BUTTON_TOOLTIP_CLOSE);
}

}  // namespace

// The button keeps its Gemini-open look while the tip is pending, and drops it
// once User Education holds the tip back.
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorWayfindingPromoBrowserTest,
                       HeldBackTipReleasesOpenLook) {
  GetProfile()->GetPrefs()->SetTime(prefs::kGlicLastPromptTime,
                                    base::Time::Now());
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  BrowserWindowInterface* window = tab->GetBrowserWindowInterface();
  const base::Feature& tip =
      feature_engagement::kIPHGlicAskGeminiWayfindingFeature;
  user_education::FeaturePromoController::ShowPromoResultCallback tip_cb;
  ON_CALL(*user_education(window), MaybeShowFeaturePromo)
      .WillByDefault([&](user_education::FeaturePromoParams params) {
        if (&*params.feature == &tip) {
          tip_cb = std::move(params.show_promo_result_callback);
        }
        return true;
      });

  coordinator().Show(window,
                     mojom::InvocationSource::kWebContentsContextMenuPage);
  ASSERT_OK_AND_ASSIGN(auto* instance, WaitForGlicOpen(tab));
  PreventDeletionOnClose(instance);
  instance->host().ClosePanel();
  ASSERT_OK(WaitForGlicClose(instance));
  ASSERT_TRUE(base::test::RunUntil([&]() { return !tip_cb.is_null(); }));
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(HasGeminiOpenLook(window));

  std::move(tip_cb).Run(user_education::FeaturePromoResult::kBlockedByPromo);
  ASSERT_TRUE(base::test::RunUntil([&] { return !HasGeminiOpenLook(window); }));
}

// Opening Glic in another window drops the pending tip and the first window's
// held Gemini-open look.
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorWayfindingPromoBrowserTest,
                       OpeningGlicInSecondWindowReleasesOpenLook) {
  GetProfile()->GetPrefs()->SetTime(prefs::kGlicLastPromptTime,
                                    base::Time::Now());
  tabs::TabInterface* tab1 = GetTabListInterface()->GetActiveTab();
  BrowserWindowInterface* window1 = tab1->GetBrowserWindowInterface();
  BrowserWindowInterface* window2 =
      PlatformBrowserTest::CreateBrowser(GetProfile());
  tabs::TabInterface* tab2 = TabListInterface::From(window2)->GetActiveTab();
  const base::Feature& tip =
      feature_engagement::kIPHGlicAskGeminiWayfindingFeature;
  bool tip_requested = false;
  ON_CALL(*user_education(window1), MaybeShowFeaturePromo)
      .WillByDefault([&](user_education::FeaturePromoParams params) {
        tip_requested |= &*params.feature == &tip;
        return true;
      });

  coordinator().Show(window1,
                     mojom::InvocationSource::kWebContentsContextMenuPage);
  ASSERT_OK_AND_ASSIGN(auto* instance1, WaitForGlicOpen(tab1));
  PreventDeletionOnClose(instance1);
  instance1->host().ClosePanel();
  ASSERT_OK(WaitForGlicClose(instance1));
  ASSERT_TRUE(base::test::RunUntil([&]() { return tip_requested; }));
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(HasGeminiOpenLook(window1));

  coordinator().Show(window2,
                     mojom::InvocationSource::kWebContentsContextMenuPage);
  ASSERT_OK(WaitForGlicOpen(tab2));
  ASSERT_TRUE(
      base::test::RunUntil([&] { return !HasGeminiOpenLook(window1); }));
}

// Closing Glic in a second window when that window won't cue (e.g., promotions
// disabled or another promo active) does not drop a queued tip in the first.
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorWayfindingPromoBrowserTest,
                       SkippedCloseInSecondWindowKeepsPendingTipInFirstWindow) {
  base::HistogramTester histograms;
  GetProfile()->GetPrefs()->SetTime(prefs::kGlicLastPromptTime,
                                    base::Time::Now());
  tabs::TabInterface* tab1 = GetTabListInterface()->GetActiveTab();
  BrowserWindowInterface* window1 = tab1->GetBrowserWindowInterface();
  BrowserWindowInterface* window2 =
      PlatformBrowserTest::CreateBrowser(GetProfile());
  tabs::TabInterface* tab2 = TabListInterface::From(window2)->GetActiveTab();

  const base::Feature& tip =
      feature_engagement::kIPHGlicAskGeminiWayfindingFeature;
  user_education::FeaturePromoController::ShowPromoResultCallback tip_cb1;
  bool window1_tip_aborted = false;
  ON_CALL(*user_education(window1), MaybeShowFeaturePromo)
      .WillByDefault([&](user_education::FeaturePromoParams params) {
        if (&*params.feature == &tip) {
          tip_cb1 = std::move(params.show_promo_result_callback);
        }
        return true;
      });
  ON_CALL(*user_education(window1), AbortFeaturePromo(testing::Ref(tip)))
      .WillByDefault([&](const base::Feature&) {
        window1_tip_aborted = true;
        return true;
      });
  // Make window2 skip with kPromoShowing.
  ON_CALL(*user_education(window2), IsAnyFeaturePromoActive())
      .WillByDefault(testing::Return(true));

  bool cued1 = false;
  base::CallbackListSubscription sub1 = WatchForCue(window1, cued1);

  coordinator().Show(window1,
                     mojom::InvocationSource::kWebContentsContextMenuPage);
  ASSERT_OK_AND_ASSIGN(auto* instance1, WaitForGlicOpen(tab1));
  PreventDeletionOnClose(instance1);

  coordinator().Show(window2,
                     mojom::InvocationSource::kWebContentsContextMenuPage);
  ASSERT_OK_AND_ASSIGN(auto* instance2, WaitForGlicOpen(tab2));
  PreventDeletionOnClose(instance2);

  instance1->host().ClosePanel();
  ASSERT_OK(WaitForGlicClose(instance1));
  ASSERT_TRUE(base::test::RunUntil([&]() { return !tip_cb1.is_null(); }));

  instance2->host().ClosePanel();
  ASSERT_OK(WaitForGlicClose(instance2));
  base::RunLoop().RunUntilIdle();

  EXPECT_FALSE(window1_tip_aborted);
  histograms.ExpectBucketCount("Glic.Wayfinding.CueResult",
                               WayfindingCueResult::kPromoShowing, 1);

  std::move(tip_cb1).Run(user_education::FeaturePromoResult::Success());
  histograms.ExpectBucketCount("Glic.Wayfinding.CueResult",
                               WayfindingCueResult::kWouldCue, 1);
  EXPECT_TRUE(cued1);
}

// If another promo preempts the Wayfinding tip before OnTipResult(Success)
// runs, the cue does not play over the other promo.
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorWayfindingPromoBrowserTest,
                       PreemptedTipDoesNotPlayCueOverOtherPromo) {
  base::HistogramTester histograms;
  GetProfile()->GetPrefs()->SetTime(prefs::kGlicLastPromptTime,
                                    base::Time::Now());
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  BrowserWindowInterface* window = tab->GetBrowserWindowInterface();
  const base::Feature& tip =
      feature_engagement::kIPHGlicAskGeminiWayfindingFeature;
  user_education::FeaturePromoController::ShowPromoResultCallback tip_cb;
  bool other_promo_active = false;
  ON_CALL(*user_education(window), MaybeShowFeaturePromo)
      .WillByDefault([&](user_education::FeaturePromoParams params) {
        if (&*params.feature == &tip) {
          tip_cb = std::move(params.show_promo_result_callback);
        }
        return true;
      });
  ON_CALL(*user_education(window), IsAnyFeaturePromoActive())
      .WillByDefault([&]() { return other_promo_active; });
  ON_CALL(*user_education(window), IsFeaturePromoActive(testing::Ref(tip)))
      .WillByDefault(testing::Return(false));

  bool cued = false;
  base::CallbackListSubscription sub = WatchForCue(window, cued);

  coordinator().Show(window,
                     mojom::InvocationSource::kWebContentsContextMenuPage);
  ASSERT_OK_AND_ASSIGN(auto* instance, WaitForGlicOpen(tab));
  PreventDeletionOnClose(instance);
  instance->host().ClosePanel();
  ASSERT_OK(WaitForGlicClose(instance));
  ASSERT_TRUE(base::test::RunUntil([&]() { return !tip_cb.is_null(); }));

  other_promo_active = true;
  std::move(tip_cb).Run(user_education::FeaturePromoResult::Success());
  histograms.ExpectUniqueSample("Glic.Wayfinding.CueResult",
                                WayfindingCueResult::kPromoShowing, 1);
  EXPECT_FALSE(cued);
}

// If a skip condition (such as kPromotionsEnabled) turns off while the tip is
// pending and User Education already showed the tip, OnTipResult aborts it.
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorWayfindingPromoBrowserTest,
                       PostSuccessSkipAbortsTip) {
  base::HistogramTester histograms;
  GetProfile()->GetPrefs()->SetTime(prefs::kGlicLastPromptTime,
                                    base::Time::Now());
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  BrowserWindowInterface* window = tab->GetBrowserWindowInterface();
  const base::Feature& tip =
      feature_engagement::kIPHGlicAskGeminiWayfindingFeature;
  user_education::FeaturePromoController::ShowPromoResultCallback tip_cb;
  bool tip_aborted = false;
  ON_CALL(*user_education(window), MaybeShowFeaturePromo)
      .WillByDefault([&](user_education::FeaturePromoParams params) {
        if (&*params.feature == &tip) {
          tip_cb = std::move(params.show_promo_result_callback);
        }
        return true;
      });
  ON_CALL(*user_education(window), AbortFeaturePromo(testing::Ref(tip)))
      .WillByDefault([&](const base::Feature&) {
        tip_aborted = true;
        return true;
      });

  bool cued = false;
  base::CallbackListSubscription sub = WatchForCue(window, cued);

  coordinator().Show(window,
                     mojom::InvocationSource::kWebContentsContextMenuPage);
  ASSERT_OK_AND_ASSIGN(auto* instance, WaitForGlicOpen(tab));
  PreventDeletionOnClose(instance);
  instance->host().ClosePanel();
  ASSERT_OK(WaitForGlicClose(instance));
  ASSERT_TRUE(base::test::RunUntil([&]() { return !tip_cb.is_null(); }));

  g_browser_process->local_state()->SetBoolean(::prefs::kPromotionsEnabled,
                                               false);
  std::move(tip_cb).Run(user_education::FeaturePromoResult::Success());
  EXPECT_TRUE(tip_aborted);
  histograms.ExpectUniqueSample("Glic.Wayfinding.CueResult",
                                WayfindingCueResult::kPromotionsDisabled, 1);
  EXPECT_FALSE(cued);
}

// Drops a queued tip once another promo shows, or once it has waited too long,
// so the tip never appears after a different promo or long after the close.
class GlicInstanceCoordinatorWayfindingQueuedTipBrowserTest
    : public GlicInstanceCoordinatorWayfindingPromoBrowserTest,
      public testing::WithParamInterface<bool> {};

IN_PROC_BROWSER_TEST_P(GlicInstanceCoordinatorWayfindingQueuedTipBrowserTest,
                       DropsQueuedTip) {
  const bool another_promo_shows = GetParam();
  GetProfile()->GetPrefs()->SetTime(prefs::kGlicLastPromptTime,
                                    base::Time::Now());
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  BrowserWindowInterface* window = tab->GetBrowserWindowInterface();
  MockBrowserUserEducationInterface* mock = user_education(window);
  const base::Feature& tip =
      feature_engagement::kIPHGlicAskGeminiWayfindingFeature;
  bool tip_requested = false;
  int polls = 0;
  int polls_when_dropped = 0;
  // `mock` is owned by `window` and outlives this test body; clear its default
  // actions before the captured locals above are destroyed.
  base::ScopedClosureRunner clear_mock(base::BindOnce(
      [](MockBrowserUserEducationInterface* user_education) {
        testing::Mock::VerifyAndClear(user_education);
      },
      base::Unretained(mock)));
  ON_CALL(*mock, MaybeShowFeaturePromo)
      .WillByDefault(
          [&tip_requested](user_education::FeaturePromoParams params) {
            tip_requested |=
                &*params.feature ==
                &feature_engagement::kIPHGlicAskGeminiWayfindingFeature;
            return true;
          });
  ON_CALL(*mock, IsFeaturePromoQueued(testing::Ref(tip)))
      .WillByDefault([&polls](const base::Feature&) {
        ++polls;
        return true;
      });
  ON_CALL(*mock, AbortFeaturePromo(testing::Ref(tip)))
      .WillByDefault([&polls_when_dropped, &polls](const base::Feature&) {
        polls_when_dropped = polls;
        return true;
      });
  ON_CALL(*mock, IsAnyFeaturePromoActive())
      .WillByDefault([&tip_requested, another_promo_shows]() {
        return tip_requested && another_promo_shows;
      });

  coordinator().Show(window,
                     mojom::InvocationSource::kWebContentsContextMenuPage);
  ASSERT_OK_AND_ASSIGN(auto* instance, WaitForGlicOpen(tab));
  PreventDeletionOnClose(instance);
  instance->host().ClosePanel();
  ASSERT_OK(WaitForGlicClose(instance));
  ASSERT_TRUE(base::test::RunUntil([&]() { return tip_requested; }));

  ASSERT_TRUE(base::test::RunUntil([&]() { return polls_when_dropped > 0; }));
  // Another promo drops the tip on the first poll; otherwise it waits all four.
  EXPECT_EQ(polls_when_dropped, another_promo_shows ? 1 : 4);
}

INSTANTIATE_TEST_SUITE_P(All,
                         GlicInstanceCoordinatorWayfindingQueuedTipBrowserTest,
                         testing::Bool());

class GlicInstanceCoordinatorWayfindingNoUiBrowserTest
    : public GlicInstanceCoordinatorWayfindingBrowserTest {
 public:
  GlicInstanceCoordinatorWayfindingNoUiBrowserTest() {
    feature_list_.InitAndEnableFeatureWithParameters(
        features::kGlicAskGeminiWayfinding, {{"show_ui", "false"}});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// The cue is still decided and counted, but not shown.
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorWayfindingNoUiBrowserTest,
                       ShowUiOffDoesNotCueButton) {
  base::HistogramTester histograms;
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  bool cued = false;
  base::CallbackListSubscription subscription =
      WatchForCue(tab->GetBrowserWindowInterface(), cued);
  coordinator().Show(tab->GetBrowserWindowInterface(),
                     mojom::InvocationSource::kWebContentsContextMenuPage);
  ASSERT_OK_AND_ASSIGN(auto* instance, WaitForGlicOpen(tab));
  PreventDeletionOnClose(instance);

  instance->host().ClosePanel();
  ASSERT_OK(WaitForGlicClose(instance));
  base::RunLoop().RunUntilIdle();

  histograms.ExpectUniqueSample("Glic.Wayfinding.CueResult",
                                WayfindingCueResult::kWouldCue, 1);
  EXPECT_FALSE(cued);
  EXPECT_TRUE(GetProfile()->GetPrefs()->GetBoolean(
      prefs::kGlicWayfindingCuesCountedWithoutUi));
}

class GlicInstanceCoordinatorWayfindingDisabledBrowserTest
    : public GlicInstanceCoordinatorBrowserTest {
 public:
  GlicInstanceCoordinatorWayfindingDisabledBrowserTest() {
    feature_list_.InitAndDisableFeature(features::kGlicAskGeminiWayfinding);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorWayfindingDisabledBrowserTest,
                       NothingIsRecorded) {
  base::HistogramTester histograms;
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  coordinator().Show(tab->GetBrowserWindowInterface(),
                     mojom::InvocationSource::kWebContentsContextMenuPage);
  ASSERT_OK_AND_ASSIGN(auto* instance, WaitForGlicOpen(tab));
  PreventDeletionOnClose(instance);

  instance->host().ClosePanel();
  ASSERT_OK(WaitForGlicClose(instance));
  base::RunLoop().RunUntilIdle();

  EXPECT_EQ(
      static_cast<mojom::InvocationSource>(GetProfile()->GetPrefs()->GetInteger(
          prefs::kGlicWayfindingFirstInvocationSource)),
      mojom::InvocationSource::kUnsupported);
  histograms.ExpectTotalCount("Glic.Wayfinding.CueResult", 0);
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace glic
