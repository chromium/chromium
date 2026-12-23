// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_side_panel_coordinator.h"

#include <memory>
#include <optional>
#include <string>

#include "base/check_deref.h"
#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/contextual_tasks/active_task_context_provider.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_composebox_handler_interface.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_eligibility_manager.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_interactive_test_base.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_location_bar.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_onboarding_tooltip_controller.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_controller.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_permission_controller.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_test_user_variation.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_web_contents_user_data.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_web_view.h"
#include "chrome/browser/contextual_tasks/entry_point_eligibility_manager.h"
#include "chrome/browser/glic/browser_ui/glic_nudge_controller.h"
#include "chrome/browser/glic/browser_ui/tab_underline_view.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/media/webrtc/media_stream_capture_indicator.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/lens/lens_overlay_controller.h"
#include "chrome/browser/ui/lens/lens_search_controller.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere_service.h"
#include "chrome/browser/ui/side_panel/side_panel_action_callback.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/tabs/alert/tab_alert_controller.h"
#include "chrome/browser/ui/tabs/contextual_tasks_tab_sub_menu_model.h"
#include "chrome/browser/ui/tabs/tab_menu_model.h"
#include "chrome/browser/ui/tabs/tab_menu_model_delegate.h"
#include "chrome/browser/ui/tabs/tab_strip_model_delegate.h"
#include "chrome/browser/ui/toolbar/app_menu_model.h"
#include "chrome/browser/ui/views/contextual_tasks/contextual_tasks_onboarding_bubble_view.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/tab_strip_region_view.h"
#include "chrome/browser/ui/views/page_info/page_info_main_view.h"
#include "chrome/browser/ui/views/page_info/page_info_view_factory.h"
#include "chrome/browser/ui/views/permissions/chip/chip_controller.h"
#include "chrome/browser/ui/views/permissions/chip/permission_dashboard_controller.h"
#include "chrome/browser/ui/views/permissions/chip/webui_permission_chip.h"
#include "chrome/browser/ui/views/permissions/chip/webui_permission_dashboard.h"
#include "chrome/browser/ui/views/side_panel/side_panel.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "components/constrained_window/constrained_window_views.h"
#include "components/content_settings/browser/page_specific_content_settings.h"
#include "components/contextual_search/contextual_search_session_handle.h"
#include "components/contextual_search/mock_contextual_search_session_handle.h"
#include "components/contextual_tasks/public/contextual_tasks_service.h"
#include "components/contextual_tasks/public/features.h"
#include "components/contextual_tasks/public/prefs.h"
#include "components/omnibox/browser/mock_aim_eligibility_service.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/page_info/core/page_info_action.h"
#include "components/prefs/pref_service.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_alert.h"
#include "components/tabs/public/tab_interface.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "components/zoom/zoom_controller.h"
#include "content/public/browser/media_stream_request.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/visibility.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/url_loader_interceptor.h"
#include "content/public/test/web_contents_tester.h"
#include "extensions/buildflags/buildflags.h"
#include "net/dns/mock_host_resolver.h"
#include "third_party/blink/public/common/mediastream/media_stream_request.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "ui/actions/actions.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/interaction/element_test_util.h"
#include "ui/base/interaction/polling_state_observer.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/dialog_model.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/views/controls/styled_label.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/view_utils.h"
#include "ui/views/views_switches.h"
#include "ui/views/widget/widget_deletion_observer.h"
#include "url/gurl.h"
#include "url/url_constants.h"

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "chrome/browser/extensions/chrome_test_extension_loader.h"
#include "chrome/browser/extensions/tab_helper.h"
#include "chrome/browser/ui/extensions/reload_page_dialog_controller.h"
#include "chrome/browser/ui/views/extensions/extensions_menu_entry_view.h"
#include "chrome/browser/ui/views/extensions/extensions_menu_main_page_view.h"
#include "chrome/browser/ui/views/extensions/extensions_menu_view.h"
#include "extensions/common/extension_features.h"
#include "extensions/test/test_extension_dir.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/controls/button/toggle_button.h"
#endif

using testing::AtLeast;
using testing::Field;
using testing::IsEmpty;
using testing::Mock;
using testing::Not;
using testing::Pointee;

namespace contextual_tasks {

class MockContextualTasksComposeboxHandler
    : public ContextualTasksComposeboxHandlerInterface {
 public:
  MockContextualTasksComposeboxHandler() = default;
  ~MockContextualTasksComposeboxHandler() override = default;

  MOCK_METHOD(void, ResetInputStateModel, (), (override));
  MOCK_METHOD(void,
              UpdateSuggestedTabContext,
              (const contextual_tasks::SuggestedTabInfo* suggested_tab),
              (override));
  MOCK_METHOD(void, OnTaskChanged, (), (override));
  MOCK_METHOD(void, InitializeInputStateModel, (), (override));
  MOCK_METHOD(void, UpdateStateFromUrl, (const GURL&), (override));
  MOCK_METHOD(void,
              SetAimThreadRestoredTabs,
              (std::vector<searchbox::mojom::TabInfoPtr>),
              (override));
  MOCK_METHOD(std::vector<int32_t>, GetSelectedTabIds, (), (const, override));
};

class MockActiveTaskContextProviderObserver
    : public ActiveTaskContextProvider::Observer {
 public:
  MockActiveTaskContextProviderObserver() = default;
  ~MockActiveTaskContextProviderObserver() override = default;

  MOCK_METHOD(void, OnContextTabsChanged, (const std::set<tabs::TabHandle>&));
};

namespace {

// A stand-in for the Glic nudge controller that counts `UpdateNudgeLabel()`
// calls, so tests can run the nudge-hiding path in
// `ContextualTasksSidePanelCoordinator::Show()` without the real Glic setup.
class StubGlicNudgeController : public glic::GlicNudgeController {
 public:
  explicit StubGlicNudgeController(BrowserWindowInterface* browser)
      : scoped_data_(browser->GetUnownedUserDataHost(), *this) {}
  ~StubGlicNudgeController() override = default;

  void SetHorizontalTabsDelegate(glic::GlicSplitButtonDelegate*) override {}
  void SetVerticalTabsDelegate(glic::GlicSplitButtonDelegate*) override {}
  void UpdateNudgeLabel(content::WebContents* /*web_contents*/,
                        const std::string& /*nudge_label*/,
                        std::optional<std::string> /*prompt_suggestion*/,
                        std::optional<glic::GlicNudgeActivity> /*activity*/,
                        GlicNudgeActivityCallback /*callback*/) override {
    ++update_count_;
  }
  void OnNudgeActivity(glic::GlicNudgeActivity) override {}
  std::optional<std::string> GetPromptSuggestion() override {
    return std::nullopt;
  }
  void ClearPromptSuggestion() override {}
  base::WeakPtr<glic::GlicNudgeController> GetWeakPtr() override {
    return weak_factory_.GetWeakPtr();
  }

  int update_count() const { return update_count_; }

 private:
  int update_count_ = 0;
  ui::ScopedUnownedUserData<glic::GlicNudgeController> scoped_data_;
  base::WeakPtrFactory<StubGlicNudgeController> weak_factory_{this};
};

// Closes `tab` the first time focus moves inside `focus_manager`. Showing the
// Contextual Tasks side panel synchronously focuses its web view, so this
// simulates a focus/activation callback (e.g. a bubble dismissed on
// deactivation) tearing down the active tab in the middle of `Show()`.
// `focus_manager` and `tab_list` must be non-null and outlive this object.
class CloseTabOnFocusChange : public views::FocusChangeListener {
 public:
  CloseTabOnFocusChange(views::FocusManager* focus_manager,
                        TabListInterface* tab_list,
                        tabs::TabHandle tab)
      : focus_manager_(CHECK_DEREF(focus_manager)),
        tab_list_(CHECK_DEREF(tab_list)),
        tab_(tab) {
    focus_manager_->AddFocusChangeListener(this);
  }
  ~CloseTabOnFocusChange() override {
    focus_manager_->RemoveFocusChangeListener(this);
  }

  bool closed_tab() const { return closed_tab_; }

  // views::FocusChangeListener:
  void OnDidChangeFocus(views::View* focused_before,
                        views::View* focused_now) override {
    if (closed_tab_ || !focused_now) {
      return;
    }
    closed_tab_ = true;
    tab_list_->CloseTab(tab_);
  }

 private:
  const raw_ref<views::FocusManager> focus_manager_;
  const raw_ref<TabListInterface> tab_list_;
  const tabs::TabHandle tab_;
  bool closed_tab_ = false;
};

}  // namespace

class ContextualTasksSidePanelCoordinatorInteractiveUiTest
    : public InteractiveBrowserTest {
 public:
  ContextualTasksSidePanelCoordinatorInteractiveUiTest() {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{kContextualTasks, {}},
         {kContextualTasksForceEntryPointEligibility, {}},
         {kContextualTasksEphemeralBrandedEntryPoint,
          {{"ContextualTasksEntryPoint", "toolbar-ephemeral-branded"}}}},
        // These tests expect the side panel state to be shared by the tabs in a
        // task.
        {kContextualTasksRearchitecture,
         kContextualTasksSidePanelRearchitecture,
         kContextualTasksSidePanelTabState});
  }
  ~ContextualTasksSidePanelCoordinatorInteractiveUiTest() override = default;

  void SetPanelSuppressed(bool suppressed) {
    GetCoordinator()->SetPanelSuppressedForTesting(suppressed);
  }

  void HidePanel() { GetCoordinator()->Hide(); }

  void CreateCachedWebContentsForTesting(base::Uuid task_id, bool is_open) {
    GetCoordinator()->CreateCachedWebContentsForTesting(task_id, is_open);
  }

  content::WebContents* GetCachedWebContentsForTask(const base::Uuid& task_id) {
    auto it = GetCoordinator()->task_id_to_web_contents_cache_.find(task_id);
    return it != GetCoordinator()->task_id_to_web_contents_cache_.end()
               ? it->second->web_contents.get()
               : nullptr;
  }

  void SetUpTasks() {
    ActiveTaskContextProvider::From(browser())->AddObserver(
        &mock_active_task_context_provider_observer_);

    // Add tab1.
    chrome::AddTabAt(browser(), GURL(chrome::kChromeUISettingsURL), -1, false);
    // Add tab2.
    chrome::AddTabAt(browser(), GURL(chrome::kChromeUISettingsURL), -1, false);
    // Add tab3.
    chrome::AddTabAt(browser(), GURL(chrome::kChromeUISettingsURL), -1, false);

    ContextualTasksService* contextual_tasks_service =
        ContextualTasksServiceFactory::GetForProfile(browser()->GetProfile());

    // Create task1 and associate with tab0 and tab2, create task2 and associate
    // with tab1. Left tab3 with no task associated with.
    ContextualTask task1 = contextual_tasks_service->CreateTask();
    task_id1_ = task1.GetTaskId();
    contextual_tasks_service->AssociateTabWithTask(
        task1.GetTaskId(),
        sessions::SessionTabHelper::IdForTab(
            TabListInterface::From(browser())->GetTab(0)->GetContents()));
    contextual_tasks_service->UpdateThreadForTask(
        task1.GetTaskId(), ThreadType::kAiMode, "thread1", std::nullopt,
        "Title 1");

    ContextualTask task2 = contextual_tasks_service->CreateTask();
    task_id2_ = task2.GetTaskId();
    contextual_tasks_service->AssociateTabWithTask(
        task2.GetTaskId(),
        sessions::SessionTabHelper::IdForTab(
            TabListInterface::From(browser())->GetTab(1)->GetContents()));
    contextual_tasks_service->UpdateThreadForTask(
        task2.GetTaskId(), ThreadType::kAiMode, "thread2", std::nullopt,
        "Title 2");

    contextual_tasks_service->AssociateTabWithTask(
        task1.GetTaskId(),
        sessions::SessionTabHelper::IdForTab(
            TabListInterface::From(browser())->GetTab(2)->GetContents()));

    // CachedWebContents are only created when transferring a tab to the side
    // panel or when calling Show(). Use the test-only method to imitate a
    // session where the side panel has been created for each of these tasks.
    ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();
    coordinator->CreateCachedWebContentsForTesting(task_id1_, /*is_open=*/true);
    coordinator->CreateCachedWebContentsForTesting(task_id2_, /*is_open=*/true);

    SidePanelUI::From(browser())->DisableAnimationsForTesting();
  }

  void SetUpOnMainThread() override {
    InteractiveBrowserTest::SetUpOnMainThread();
    SidePanelUI::From(browser())->DisableAnimationsForTesting();
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_test_server()->Start());
    url_loader_interceptor_ = std::make_unique<content::URLLoaderInterceptor>(
        base::BindLambdaForTesting(
            [&](content::URLLoaderInterceptor::RequestParams* params) {
              const GURL& url = params->url_request.url;
              LOG(INFO) << "URLLoaderInterceptor intercepted URL: "
                        << url.spec();
              if (url.host() == "www.google.com" ||
                  url.host() == "support.google.com" ||
                  url.host() == "www.g.ai" || url.host() == "g.ai") {
                content::URLLoaderInterceptor::WriteResponse(
                    "chrome/test/data/mock_aim_page.html",
                    params->client.get());
                return true;
              }
              return false;
            }));
  }

  void TearDownOnMainThread() override {
    url_loader_interceptor_.reset();
    InteractiveBrowserTest::TearDownOnMainThread();
  }

  ContextualTasksUI* GetContextualTasksUI() {
    ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();
    content::WebContents* web_contents = coordinator->GetActiveWebContents();
    if (!web_contents) {
      return nullptr;
    }
    ContextualTasksUI* ui = static_cast<ContextualTasksUI*>(
        web_contents->GetWebUI()->GetController());
    return ui;
  }

  ContextualTasksSidePanelCoordinator* GetCoordinator() {
    ContextualTasksPanelController* controller =
        ContextualTasksPanelController::From(browser());
    return static_cast<ContextualTasksSidePanelCoordinator*>(controller);
  }

 protected:
  base::Uuid task_id1_;
  base::Uuid task_id2_;
  MockActiveTaskContextProviderObserver
      mock_active_task_context_provider_observer_;
  base::test::ScopedFeatureList scoped_feature_list_;

 private:
  std::unique_ptr<content::URLLoaderInterceptor> url_loader_interceptor_;
};

MATCHER(IsNullSuggestedTabContext, "is a null TabContextPtr") {
  return arg.is_null();
}

IN_PROC_BROWSER_TEST_F(ContextualTasksSidePanelCoordinatorInteractiveUiTest,
                       SwitchTabChangeSidePanelWebContents) {
  SetUpTasks();
  EXPECT_CALL(mock_active_task_context_provider_observer_,
              OnContextTabsChanged(testing::_))
      .Times(AtLeast(1));
  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();
  RunTestSequence(
      Do([&]() {
        // Open side panel.
        coordinator->Show(
            false, omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
      }),
      WaitForShow(kContextualTasksSidePanelWebViewElementId), Do([&]() {
        // Verify the first side panel WebContents is created for the first tab.
        content::WebContents* side_panel_web_contents1 =
            coordinator->GetActiveWebContents();
        ASSERT_NE(nullptr, side_panel_web_contents1);

        // Activate the second tab, verify the second side panel WebContents is
        // created for the second tab.
        TabListInterface* tab_list = TabListInterface::From(browser());
        tab_list->ActivateTab(tab_list->GetTab(1)->GetHandle());
        content::WebContents* side_panel_web_contents2 =
            coordinator->GetActiveWebContents();
        ASSERT_NE(nullptr, side_panel_web_contents2);
        ASSERT_NE(side_panel_web_contents1, side_panel_web_contents2);

        // Activate the first tab, verify the active side panel WebContents is
        // swapped back.
        tab_list->ActivateTab(tab_list->GetTab(0)->GetHandle());
        ASSERT_EQ(side_panel_web_contents1,
                  coordinator->GetActiveWebContents());
      }));
}

// Regression test for crbug.com/598943890: showing the panel focuses it, which
// can run focus/activation callbacks that close the active tab before `Show()`
// finishes. `Show()` must not touch the tab it looked up before showing, and
// must bail out instead of applying its state to the surviving tab.
IN_PROC_BROWSER_TEST_F(ContextualTasksSidePanelCoordinatorInteractiveUiTest,
                       ShowSurvivesActiveTabClosingDuringShow) {
  // `Show()` only reaches the stale tab through the Glic nudge controller.
  // Depending on the build and profile a real one may already be registered;
  // install the recording stub only when it is not, so the path always runs.
  std::optional<StubGlicNudgeController> stub_nudge_controller;
  if (!glic::GlicNudgeController::From(browser())) {
    stub_nudge_controller.emplace(browser());
  }
  ASSERT_TRUE(glic::GlicNudgeController::From(browser()));

  // Open a second tab so closing the active one does not close the window.
  TabListInterface* tab_list = TabListInterface::From(browser());
  chrome::AddTabAt(browser(), GURL(url::kAboutBlankURL), -1,
                   /*foreground=*/true);
  ASSERT_EQ(2, tab_list->GetTabCount());
  tabs::TabInterface* const surviving_tab = tab_list->GetTab(0);
  tabs::TabInterface* const doomed_tab = tab_list->GetTab(1);
  ASSERT_EQ(doomed_tab, tab_list->GetActiveTab());

  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();
  views::FocusManager* const focus_manager =
      BrowserView::GetBrowserViewForBrowser(browser())->GetFocusManager();
  ASSERT_TRUE(focus_manager);
  CloseTabOnFocusChange tab_closer(focus_manager, tab_list,
                                   doomed_tab->GetHandle());
  coordinator->Show(false,
                    omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);

  // The tab closed while the panel was being shown, and `Show()` bailed out
  // instead of carrying on against the surviving tab: `OnActiveTabChanged()`
  // already reconciled the panel for it, so the nudge is left untouched.
  EXPECT_TRUE(tab_closer.closed_tab());
  EXPECT_EQ(1, tab_list->GetTabCount());
  EXPECT_EQ(surviving_tab, tab_list->GetActiveTab());
  if (stub_nudge_controller) {
    EXPECT_EQ(0, stub_nudge_controller->update_count());
  }
}

// Same as above, but the tab closed mid-`Show()` is the window's only tab.
// `GetActiveTab()` is then null as well, so `Show()` must detect the destroyed
// tab via its handle rather than by comparing it against the active tab.
IN_PROC_BROWSER_TEST_F(ContextualTasksSidePanelCoordinatorInteractiveUiTest,
                       ShowSurvivesLastTabClosingDuringShow) {
  std::optional<StubGlicNudgeController> stub_nudge_controller;
  if (!glic::GlicNudgeController::From(browser())) {
    stub_nudge_controller.emplace(browser());
  }
  ASSERT_TRUE(glic::GlicNudgeController::From(browser()));

  TabListInterface* tab_list = TabListInterface::From(browser());
  ASSERT_EQ(1, tab_list->GetTabCount());
  tabs::TabInterface* const doomed_tab = tab_list->GetActiveTab();
  ASSERT_TRUE(doomed_tab);

  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();
  views::FocusManager* const focus_manager =
      BrowserView::GetBrowserViewForBrowser(browser())->GetFocusManager();
  ASSERT_TRUE(focus_manager);
  CloseTabOnFocusChange tab_closer(focus_manager, tab_list,
                                   doomed_tab->GetHandle());
  coordinator->Show(false,
                    omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);

  // The only tab closed while the panel was being shown; the window is now
  // empty and closing. `Show()` must have bailed out without touching the
  // freed tab or the nudge.
  EXPECT_TRUE(tab_closer.closed_tab());
  EXPECT_EQ(0, tab_list->GetTabCount());
  EXPECT_EQ(nullptr, tab_list->GetActiveTab());
  if (stub_nudge_controller) {
    EXPECT_EQ(0, stub_nudge_controller->update_count());
  }
}

class ContextualTasksSidePanelPermissionDashboardInteractiveUiTest
    : public ContextualTasksSidePanelCoordinatorInteractiveUiTest {
 public:
  ContextualTasksSidePanelPermissionDashboardInteractiveUiTest() {
    scoped_feature_list_.Reset();
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{kContextualTasks,
                              kContextualTasksForceEntryPointEligibility,
                              kContextualTasksEphemeralBrandedEntryPoint,
                              kContextualTasksSidePanelRearchitecture},
        /*disabled_features=*/{kContextualTasksRearchitecture,
                               kContextualTasksSidePanelTabState});
  }
};

IN_PROC_BROWSER_TEST_F(
    ContextualTasksSidePanelPermissionDashboardInteractiveUiTest,
    SwitchTabUpdatesPermissionDashboard) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kToolbarWebContentsId);
  DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kPermissionDashboardHiddenEvent);
  DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kCameraIndicatorShownEvent);
  DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kMicrophoneIndicatorShownEvent);

  SetUpTasks();
  EXPECT_CALL(mock_active_task_context_provider_observer_,
              OnContextTabsChanged(testing::_))
      .Times(AtLeast(1));

  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();
  ContextualTasksLocationBar* location_bar =
      coordinator->permission_controller()->GetLocationBarForTesting();
  ASSERT_NE(nullptr, location_bar);

  PermissionDashboardController* dashboard_controller =
      location_bar->GetPermissionDashboardController();
  ASSERT_NE(nullptr, dashboard_controller);
  dashboard_controller->DoNotCollapseForTesting();

  WebUIPermissionChip* indicator_chip =
      location_bar->permission_dashboard()->indicator_chip();
  ASSERT_NE(nullptr, indicator_chip);

  const DeepQuery kPathToPermissionDashboard = {
      "contextual-tasks-toolbar-app",
      "#toolbar",
      "permission-dashboard",
  };
  const DeepQuery kPathToIndicatorChip = {
      "contextual-tasks-toolbar-app",
      "#toolbar",
      "permission-dashboard",
      "#indicator-chip",
  };

  StateChange permission_dashboard_hidden;
  permission_dashboard_hidden.type = StateChange::Type::kExistsAndConditionTrue;
  permission_dashboard_hidden.event = kPermissionDashboardHiddenEvent;
  permission_dashboard_hidden.where = kPathToPermissionDashboard;
  permission_dashboard_hidden.test_function = "el => el.hidden";

  StateChange camera_indicator_shown;
  camera_indicator_shown.type = StateChange::Type::kExistsAndConditionTrue;
  camera_indicator_shown.event = kCameraIndicatorShownEvent;
  camera_indicator_shown.where = kPathToIndicatorChip;
  camera_indicator_shown.test_function = content::JsReplace(
      "el => el.hasAttribute('visible') && "
      "el.shadowRoot.querySelector('#chip').title === $1",
      l10n_util::GetStringUTF8(IDS_CAMERA_ACCESSED));

  StateChange microphone_indicator_shown;
  microphone_indicator_shown.type = StateChange::Type::kExistsAndConditionTrue;
  microphone_indicator_shown.event = kMicrophoneIndicatorShownEvent;
  microphone_indicator_shown.where = kPathToIndicatorChip;
  microphone_indicator_shown.test_function = content::JsReplace(
      "el => el.hasAttribute('visible') && "
      "el.shadowRoot.querySelector('#chip').title === $1",
      l10n_util::GetStringUTF8(IDS_MICROPHONE_ACCESSED));

  content::WebContents* side_panel_web_contents1 = nullptr;
  content::WebContents* side_panel_web_contents2 = nullptr;

  RunTestSequence(
      // Open side panel on Tab 0 (associated with Task 1).
      Do([&]() {
        coordinator->Show(
            false, omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
      }),
      WaitForShow(kContextualTasksSidePanelWebViewElementId),
      NameViewRelative(kContextualTasksSidePanelWebViewElementId,
                       "SidePanelToolbarWebView",
                       [](ContextualTasksWebView* web_view) -> views::View* {
                         return web_view->toolbar_web_view();
                       }),
      InstrumentNonTabWebView(kToolbarWebContentsId, "SidePanelToolbarWebView"),
      WaitForStateChange(kToolbarWebContentsId, permission_dashboard_hidden),
      Check([&]() {
        side_panel_web_contents1 = coordinator->GetActiveWebContents();
        return side_panel_web_contents1 != nullptr &&
               content_settings::PageSpecificContentSettings::GetForFrame(
                   side_panel_web_contents1->GetPrimaryMainFrame()) != nullptr;
      }),
      CheckResult(
          [&]() {
            return location_bar->GetWebContents() == side_panel_web_contents1;
          },
          true),
      CheckResult([&]() { return indicator_chip->GetVisible(); }, false),

      // Trigger camera access on Task 1's side panel `WebContents`.
      Do([&]() {
        content_settings::PageSpecificContentSettings::GetForFrame(
            side_panel_web_contents1->GetPrimaryMainFrame())
            ->OnMediaStreamPermissionSet(
                GURL("https://www.google.com"),
                {content_settings::PageSpecificContentSettings::
                     kCameraAccessed});
      }),
      WaitForStateChange(kToolbarWebContentsId, camera_indicator_shown),
      CheckResult([&]() { return indicator_chip->GetVisible(); }, true),
      CheckResult([&]() { return indicator_chip->GetTextForTesting(); },
                  l10n_util::GetStringUTF16(IDS_CAMERA_IN_USE)),

      // Switch to Tab 1 (associated with Task 2, which has no active media
      // permissions). Verify the permission dashboard updates to reflect
      // Tab 1's contextual task `WebContents` and hides the indicator chip.
      SelectTab(kTabStripElementId, 1),
      WaitForStateChange(kToolbarWebContentsId, permission_dashboard_hidden),
      Check([&]() {
        side_panel_web_contents2 = coordinator->GetActiveWebContents();
        return side_panel_web_contents2 != nullptr &&
               side_panel_web_contents2 != side_panel_web_contents1 &&
               content_settings::PageSpecificContentSettings::GetForFrame(
                   side_panel_web_contents2->GetPrimaryMainFrame()) != nullptr;
      }),
      CheckResult(
          [&]() {
            return location_bar->GetWebContents() == side_panel_web_contents2;
          },
          true),
      CheckResult([&]() { return indicator_chip->GetVisible(); }, false),

      // Trigger microphone access on Task 2's side panel `WebContents`. Verify
      // the permission dashboard displays the microphone indicator for Tab 1.
      Do([&]() {
        content_settings::PageSpecificContentSettings::GetForFrame(
            side_panel_web_contents2->GetPrimaryMainFrame())
            ->OnMediaStreamPermissionSet(
                GURL("https://www.google.com"),
                {content_settings::PageSpecificContentSettings::
                     kMicrophoneAccessed});
      }),
      WaitForStateChange(kToolbarWebContentsId, microphone_indicator_shown),
      CheckResult([&]() { return indicator_chip->GetVisible(); }, true),
      CheckResult([&]() { return indicator_chip->GetTextForTesting(); },
                  l10n_util::GetStringUTF16(IDS_MICROPHONE_IN_USE)),

      // Switch back to Tab 0 (Task 1). Verify the permission dashboard
      // switches back to showing Task 1's camera indicator.
      SelectTab(kTabStripElementId, 0),
      WaitForStateChange(kToolbarWebContentsId, camera_indicator_shown),
      CheckResult(
          [&]() {
            return coordinator->GetActiveWebContents() ==
                   side_panel_web_contents1;
          },
          true),
      CheckResult(
          [&]() {
            return location_bar->GetWebContents() == side_panel_web_contents1;
          },
          true),
      CheckResult([&]() { return indicator_chip->GetVisible(); }, true),
      CheckResult([&]() { return indicator_chip->GetTextForTesting(); },
                  l10n_util::GetStringUTF16(IDS_CAMERA_IN_USE)));
}

class ContextualTasksSidePanelPermissionDashboardPreservedCloseInteractiveUiTest
    : public ContextualTasksSidePanelPermissionDashboardInteractiveUiTest {
 public:
  ContextualTasksSidePanelPermissionDashboardPreservedCloseInteractiveUiTest() {
    scoped_feature_list_.Reset();
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{kContextualTasks,
                              kContextualTasksForceEntryPointEligibility,
                              kContextualTasksEphemeralBrandedEntryPoint,
                              kContextualTasksPinningV2,
                              kContextualTasksEphemeralPinButtonRefactor,
                              kContextualTasksSidePanelRearchitecture},
        /*disabled_features=*/{kContextualTasksRearchitecture,
                               kContextualTasksSidePanelTabState});
  }
};

// This tests the following CUJ:
// 1. User opens the Contextual Tasks side panel and starts microphone capture.
// 2. User closes the side panel while unsubmitted input preserves the cached
//    WebContents; active capture stops immediately with no false blocked-mic
//    state.
// 3. User reopens the side panel; capture remains stopped and no blocked
//    indicator chip is shown.
// 4. User starts microphone capture again and switches to another side panel
//    entry (Bookmarks); active capture stops immediately and the hosted
//    `WebContents` becomes hidden until switching back to Contextual Tasks.
IN_PROC_BROWSER_TEST_F(
    ContextualTasksSidePanelPermissionDashboardPreservedCloseInteractiveUiTest,
    CloseAndReplaceStopActiveCaptureAndHideWebContents) {
  SetUpTasks();
  EXPECT_CALL(mock_active_task_context_provider_observer_,
              OnContextTabsChanged(testing::_))
      .Times(AtLeast(1));

  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();
  ContextualTasksLocationBar* location_bar =
      coordinator->permission_controller()->GetLocationBarForTesting();
  ASSERT_NE(location_bar, nullptr);
  WebUIPermissionChip* indicator_chip =
      location_bar->permission_dashboard()->indicator_chip();
  ASSERT_NE(indicator_chip, nullptr);

  base::WeakPtr<content::WebContents> panel_wc;
  bool audio_stopped = false;
  std::unique_ptr<content::MediaStreamUI> audio_ui;
  scoped_refptr<MediaStreamCaptureIndicator> indicator =
      MediaCaptureDevicesDispatcher::GetInstance()
          ->GetMediaStreamCaptureIndicator();

  auto start_audio_capture = [&]() {
    ASSERT_TRUE(panel_wc);
    audio_stopped = false;
    blink::mojom::StreamDevices devices;
    devices.audio_device = blink::MediaStreamDevice(
        blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE, "mic", "Mic");
    audio_ui = indicator->RegisterMediaStream(panel_wc.get(), devices);
    audio_ui->OnStarted(
        base::BindRepeating(
            [](bool* flag, std::unique_ptr<content::MediaStreamUI>* ui) {
              *flag = true;
              ui->reset();
            },
            &audio_stopped, &audio_ui),
        content::MediaStreamUI::SourceCallback(), /*label=*/std::string(),
        /*screen_capture_ids=*/{},
        content::MediaStreamUI::StateChangeCallback());
  };

  RunTestSequence(
      // Open side panel on Tab 0. Mark unsubmitted query input so closing the
      // panel preserves the cached WebContents in the background.
      Do([&]() {
        coordinator->Show(
            false, omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
      }),
      WaitForShow(kContextualTasksSidePanelWebViewElementId), Check([&]() {
        content::WebContents* active_wc = coordinator->GetActiveWebContents();
        if (!active_wc) {
          return false;
        }
        panel_wc = active_wc->GetWeakPtr();
        ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
            panel_wc.get())
            ->set_has_unsubmitted_query(true);
        return true;
      }),

      // Start microphone capture, then close the side panel.
      Do(start_audio_capture),
      CheckResult([&]() { return indicator->IsCapturingAudio(panel_wc.get()); },
                  true),
      Do([&]() { coordinator->Close(); }),
      WaitForHide(kContextualTasksSidePanelWebViewElementId),
      CheckResult([&]() { return static_cast<bool>(panel_wc); }, true),
      CheckResult(
          [&]() {
            return coordinator->permission_controller()->IsActiveWebContents(
                panel_wc.get());
          },
          false),
      CheckResult([&]() { return audio_stopped; }, true),
      CheckResult([&]() { return indicator->IsCapturingAudio(panel_wc.get()); },
                  false),
      CheckResult(
          [&]() {
            auto* pscs =
                content_settings::PageSpecificContentSettings::GetForFrame(
                    panel_wc->GetPrimaryMainFrame());
            return pscs &&
                   pscs->IsContentBlocked(ContentSettingsType::MEDIASTREAM_MIC);
          },
          false),

      // Reopen the side panel and verify capture remains stopped with no
      // blocked mic indicator.
      Do([&]() {
        coordinator->Show(
            false, omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
      }),
      WaitForShow(kContextualTasksSidePanelWebViewElementId),
      CheckResult(
          [&]() {
            return coordinator->GetActiveWebContents() == panel_wc.get();
          },
          true),
      CheckResult(
          [&]() {
            return coordinator->permission_controller()->IsActiveWebContents(
                panel_wc.get());
          },
          true),
      CheckResult([&]() { return indicator->IsCapturingAudio(panel_wc.get()); },
                  false),
      CheckResult(
          [&]() {
            return indicator_chip->GetVisible() &&
                   indicator_chip->GetThemeForTesting() ==
                       PermissionChipTheme::kBlockedActivityIndicator;
          },
          false),

      // Start microphone capture again, then replace the Contextual Tasks side
      // panel with Bookmarks. Active capture stops immediately and the hosted
      // `WebContents` becomes hidden.
      Do(start_audio_capture),
      CheckResult([&]() { return indicator->IsCapturingAudio(panel_wc.get()); },
                  true),
      Do([&]() {
        SidePanelUI::From(browser())->Show(SidePanelEntryId::kBookmarks);
      }),
      WaitForHide(kContextualTasksSidePanelWebViewElementId),
      CheckResult([&]() { return static_cast<bool>(panel_wc); }, true),
      CheckResult(
          [&]() {
            return coordinator->permission_controller()->IsActiveWebContents(
                panel_wc.get());
          },
          false),
      CheckResult([&]() { return audio_stopped; }, true),
      CheckResult([&]() { return indicator->IsCapturingAudio(panel_wc.get()); },
                  false),
      CheckResult([&]() { return panel_wc->GetVisibility(); },
                  content::Visibility::HIDDEN),

      // Switching back to Contextual Tasks restores visibility.
      Do([&]() {
        SidePanelUI::From(browser())->Show(SidePanelEntryId::kContextualTasks);
      }),
      WaitForShow(kContextualTasksSidePanelWebViewElementId),
      CheckResult([&]() { return panel_wc->GetVisibility(); },
                  content::Visibility::VISIBLE),
      CheckResult(
          [&]() {
            return coordinator->permission_controller()->IsActiveWebContents(
                panel_wc.get());
          },
          true),
      CheckResult([&]() { return indicator->IsCapturingAudio(panel_wc.get()); },
                  false));
}

// Enables `kContextualTasksRearchitecture` so the side panel `WebContents` can
// navigate directly to an AIM URL (`udm=50`) as the top-level document when
// testing permission chips and Page Info Site Settings navigation.
class ContextualTasksSidePanelPermissionDashboardRearchitectureInteractiveUiTest
    : public ContextualTasksSidePanelPermissionDashboardInteractiveUiTest {
 public:
  ContextualTasksSidePanelPermissionDashboardRearchitectureInteractiveUiTest() {
    scoped_feature_list_.Reset();
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{kContextualTasks,
                              kContextualTasksForceEntryPointEligibility,
                              kContextualTasksEphemeralBrandedEntryPoint,
                              kContextualTasksRearchitecture,
                              kContextualTasksSidePanelRearchitecture},
        /*disabled_features=*/{kContextualTasksSidePanelTabState});
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    ContextualTasksSidePanelPermissionDashboardInteractiveUiTest::
        SetUpCommandLine(command_line);
    command_line->AppendSwitch(
        views::switches::kDisableInputEventActivationProtectionForTesting);
  }

  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override {
    ContextualTasksSidePanelPermissionDashboardInteractiveUiTest::
        SetUpBrowserContextKeyedServices(context);
    AimEligibilityServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
          Profile* profile = Profile::FromBrowserContext(context);
          return std::make_unique<testing::NiceMock<MockAimEligibilityService>>(
              CHECK_DEREF(profile->GetPrefs()),
              /*template_url_service=*/nullptr,
              /*url_loader_factory=*/nullptr,
              IdentityManagerFactory::GetForProfile(profile));
        }));
  }
};

IN_PROC_BROWSER_TEST_F(
    ContextualTasksSidePanelPermissionDashboardRearchitectureInteractiveUiTest,
    IndicatorChipOpensSiteSettingsInNewTab) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kToolbarWebContentsId);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kSidePanelContentWebContentsId);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kSiteSettingsTabId);
  DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kMicrophoneIndicatorShownEvent);
  constexpr char kSiteSettingsButtonName[] = "SiteSettingsButton";

  SetUpTasks();
  EXPECT_CALL(mock_active_task_context_provider_observer_,
              OnContextTabsChanged(testing::_))
      .Times(AtLeast(1));

  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();
  ContextualTasksLocationBar* location_bar =
      coordinator->permission_controller()->GetLocationBarForTesting();
  ASSERT_NE(nullptr, location_bar);
  location_bar->GetPermissionDashboardController()->DoNotCollapseForTesting();

  const DeepQuery kPathToIndicatorChip = {
      "contextual-tasks-toolbar-app",
      "#toolbar",
      "permission-dashboard",
      "#indicator-chip",
  };
  const DeepQuery kPathToIndicatorChipButton = {
      "contextual-tasks-toolbar-app",
      "#toolbar",
      "permission-dashboard",
      "#indicator-chip",
      "#chip",
  };

  StateChange microphone_indicator_shown;
  microphone_indicator_shown.type = StateChange::Type::kExistsAndConditionTrue;
  microphone_indicator_shown.event = kMicrophoneIndicatorShownEvent;
  microphone_indicator_shown.where = kPathToIndicatorChip;
  microphone_indicator_shown.test_function =
      "el => el.hasAttribute('visible') && "
      "el.getBoundingClientRect().width > 0";

  base::HistogramTester histogram_tester;
  RunTestSequence(
      Do([&]() {
        coordinator->Show(
            false, omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
      }),
      WaitForShow(kContextualTasksSidePanelWebViewElementId),
      NameViewRelative(kContextualTasksSidePanelWebViewElementId,
                       "SidePanelToolbarWebView",
                       [](ContextualTasksWebView* web_view) -> views::View* {
                         return web_view->toolbar_web_view();
                       }),
      InstrumentNonTabWebView(kToolbarWebContentsId, "SidePanelToolbarWebView"),
      NameViewRelative(kContextualTasksSidePanelWebViewElementId,
                       "SidePanelContentWebView",
                       [](ContextualTasksWebView* web_view) -> views::View* {
                         return web_view->content_web_view();
                       }),
      InstrumentNonTabWebView(kSidePanelContentWebContentsId,
                              "SidePanelContentWebView"),
      Do([&]() {
        coordinator->GetActiveWebContents()->GetController().LoadURL(
            GURL("https://www.google.com/search?q=test&udm=50"),
            content::Referrer(), ui::PAGE_TRANSITION_TYPED, std::string());
      }),
      WaitForWebContentsNavigation(kSidePanelContentWebContentsId), Do([&]() {
        content::WebContents* contents = coordinator->GetActiveWebContents();
        content_settings::PageSpecificContentSettings::GetForFrame(
            contents->GetPrimaryMainFrame())
            ->OnMediaStreamPermissionSet(
                contents->GetLastCommittedURL(),
                {content_settings::PageSpecificContentSettings::
                     kMicrophoneAccessed});
      }),
      WaitForStateChange(kToolbarWebContentsId, microphone_indicator_shown),
      ClickElement(kToolbarWebContentsId, kPathToIndicatorChipButton),
      WaitForShow(PageInfoMainView::kMainLayoutElementId),
      InstrumentNextTab(kSiteSettingsTabId),
      NameDescendantView(
          PageInfoMainView::kMainLayoutElementId, kSiteSettingsButtonName,
          base::BindRepeating([](const views::View* view) {
            return view->GetID() ==
                   PageInfoViewFactory::
                       VIEW_ID_PAGE_INFO_LINK_OR_BUTTON_SITE_SETTINGS;
          })),
      PressButton(kSiteSettingsButtonName),
      WaitForWebContentsReady(kSiteSettingsTabId),
      CheckResult(
          [this]() {
            return browser()
                ->tab_strip_model()
                ->GetActiveWebContents()
                ->GetVisibleURL();
          },
          GURL("chrome://settings/content/"
               "siteDetails?site=https%3A%2F%2Fwww.google.com")));
  histogram_tester.ExpectBucketCount("WebsiteSettings.Action.ContextualTasks",
                                     page_info::PAGE_INFO_OPENED, 1);
  histogram_tester.ExpectTotalCount("WebsiteSettings.Action.Default", 0);
}

// Regression test for b/547282732: when the side panel contents have focus,
// the zoom accelerators zoom the side panel contents and not the active tab.
IN_PROC_BROWSER_TEST_F(
    ContextualTasksSidePanelPermissionDashboardRearchitectureInteractiveUiTest,
    ZoomAcceleratorsZoomFocusedSidePanelContents) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kSidePanelContentWebContentsId);

  SetUpTasks();
  EXPECT_CALL(mock_active_task_context_provider_observer_,
              OnContextTabsChanged(testing::_))
      .Times(AtLeast(1));

  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();
  RunTestSequence(
      Do([&]() {
        coordinator->Show(
            false, omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
      }),
      WaitForShow(kContextualTasksSidePanelWebViewElementId),
      NameViewRelative(kContextualTasksSidePanelWebViewElementId,
                       "SidePanelContentWebView",
                       [](ContextualTasksWebView* web_view) -> views::View* {
                         return web_view->content_web_view();
                       }),
      InstrumentNonTabWebView(kSidePanelContentWebContentsId,
                              "SidePanelContentWebView"),
      Do([&]() {
        coordinator->GetActiveWebContents()->GetController().LoadURL(
            GURL("https://www.google.com/search?q=test&udm=50"),
            content::Referrer(), ui::PAGE_TRANSITION_TYPED, std::string());
      }),
      WaitForWebContentsNavigation(kSidePanelContentWebContentsId),
      WithView(kContextualTasksSidePanelWebViewElementId,
               [](ContextualTasksWebView* web_view) {
                 web_view->RequestContentViewFocus();
               }));

  content::WebContents* panel_contents = coordinator->GetActiveWebContents();
  ASSERT_TRUE(panel_contents);
  auto* panel_zoom = zoom::ZoomController::FromWebContents(panel_contents);
  ASSERT_TRUE(panel_zoom);
  auto* tab_zoom = zoom::ZoomController::FromWebContents(
      browser()->tab_strip_model()->GetActiveWebContents());
  ASSERT_TRUE(tab_zoom);
  ASSERT_TRUE(panel_zoom->IsAtDefaultZoom());
  ASSERT_TRUE(tab_zoom->IsAtDefaultZoom());
  const double default_zoom_level = panel_zoom->GetZoomLevel();

  // The zoom accelerators use Cmd on macOS and Ctrl elsewhere.
  constexpr bool is_mac = BUILDFLAG(IS_MAC);
  ASSERT_TRUE(ui_test_utils::SendKeyPressSync(
      browser(), ui::VKEY_OEM_PLUS, /*control=*/!is_mac, /*shift=*/false,
      /*alt=*/false, /*command=*/is_mac));
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return panel_zoom->GetZoomLevel() > default_zoom_level; }));
  EXPECT_TRUE(tab_zoom->IsAtDefaultZoom());

  ASSERT_TRUE(ui_test_utils::SendKeyPressSync(
      browser(), ui::VKEY_0, /*control=*/!is_mac, /*shift=*/false,
      /*alt=*/false, /*command=*/is_mac));
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return panel_zoom->IsAtDefaultZoom(); }));
  EXPECT_TRUE(tab_zoom->IsAtDefaultZoom());

  // Once the active tab has focus again, the zoom accelerators zoom the tab
  // and not the side panel contents.
  browser()->tab_strip_model()->GetActiveWebContents()->Focus();
  ASSERT_TRUE(ui_test_utils::SendKeyPressSync(
      browser(), ui::VKEY_OEM_PLUS, /*control=*/!is_mac, /*shift=*/false,
      /*alt=*/false, /*command=*/is_mac));
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return !tab_zoom->IsAtDefaultZoom(); }));
  EXPECT_TRUE(panel_zoom->IsAtDefaultZoom());
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksSidePanelPermissionDashboardRearchitectureInteractiveUiTest,
    ConfirmationChipOpensSiteSettingsInNewTab) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kToolbarWebContentsId);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kSidePanelContentWebContentsId);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kSiteSettingsTabId);
  DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kRequestChipShownEvent);
  DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kConfirmationChipShownEvent);
  constexpr char kSiteSettingsButtonName[] = "SiteSettingsButton";

  SetUpTasks();
  EXPECT_CALL(mock_active_task_context_provider_observer_,
              OnContextTabsChanged(testing::_))
      .Times(AtLeast(1));

  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();
  ContextualTasksLocationBar* location_bar =
      coordinator->permission_controller()->GetLocationBarForTesting();
  ASSERT_NE(nullptr, location_bar);
  location_bar->GetChipController()->DoNotCollapseForTesting();

  const DeepQuery kPathToRequestChip = {
      "contextual-tasks-toolbar-app",
      "#toolbar",
      "permission-dashboard",
      "#request-chip",
  };
  const DeepQuery kPathToRequestChipButton = {
      "contextual-tasks-toolbar-app",
      "#toolbar",
      "permission-dashboard",
      "#request-chip",
      "#chip",
  };

  StateChange request_chip_shown;
  request_chip_shown.type = StateChange::Type::kExistsAndConditionTrue;
  request_chip_shown.event = kRequestChipShownEvent;
  request_chip_shown.where = kPathToRequestChip;
  request_chip_shown.test_function =
      "el => el.hasAttribute('visible') && "
      "el.getBoundingClientRect().width > 0";

  StateChange confirmation_chip_shown;
  confirmation_chip_shown.type = StateChange::Type::kExistsAndConditionTrue;
  confirmation_chip_shown.event = kConfirmationChipShownEvent;
  confirmation_chip_shown.where = kPathToRequestChip;
  confirmation_chip_shown.test_function =
      "el => el.hasAttribute('visible') && "
      "el.chipState?.userDecision !== null && "
      "el.getBoundingClientRect().width > 0";

  base::HistogramTester histogram_tester;
  RunTestSequence(
      Do([&]() {
        coordinator->Show(
            false, omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
      }),
      WaitForShow(kContextualTasksSidePanelWebViewElementId),
      NameViewRelative(kContextualTasksSidePanelWebViewElementId,
                       "SidePanelToolbarWebView",
                       [](ContextualTasksWebView* web_view) -> views::View* {
                         return web_view->toolbar_web_view();
                       }),
      InstrumentNonTabWebView(kToolbarWebContentsId, "SidePanelToolbarWebView"),
      NameViewRelative(kContextualTasksSidePanelWebViewElementId,
                       "SidePanelContentWebView",
                       [](ContextualTasksWebView* web_view) -> views::View* {
                         return web_view->content_web_view();
                       }),
      InstrumentNonTabWebView(kSidePanelContentWebContentsId,
                              "SidePanelContentWebView"),
      Do([&]() {
        coordinator->GetActiveWebContents()->GetController().LoadURL(
            GURL("https://www.google.com/search?q=test&udm=50"),
            content::Referrer(), ui::PAGE_TRANSITION_TYPED, std::string());
      }),
      WaitForWebContentsNavigation(kSidePanelContentWebContentsId),
      ExecuteJs(kSidePanelContentWebContentsId,
                "() => { Notification.requestPermission(); }",
                ExecuteJsMode::kFireAndForget),
      WaitForStateChange(kToolbarWebContentsId, request_chip_shown), Do([&]() {
        auto* prm = permissions::PermissionRequestManager::FromWebContents(
            coordinator->GetActiveWebContents());
        ASSERT_NE(nullptr, prm);
        prm->Accept(/*prompt_options=*/std::monostate());
      }),
      WaitForStateChange(kToolbarWebContentsId, confirmation_chip_shown),
      ClickElement(kToolbarWebContentsId, kPathToRequestChipButton),
      WaitForShow(PageInfoMainView::kMainLayoutElementId),
      InstrumentNextTab(kSiteSettingsTabId),
      NameDescendantView(
          PageInfoMainView::kMainLayoutElementId, kSiteSettingsButtonName,
          base::BindRepeating([](const views::View* view) {
            return view->GetID() ==
                   PageInfoViewFactory::
                       VIEW_ID_PAGE_INFO_LINK_OR_BUTTON_SITE_SETTINGS;
          })),
      PressButton(kSiteSettingsButtonName),
      WaitForWebContentsReady(kSiteSettingsTabId),
      CheckResult(
          [this]() {
            return browser()
                ->tab_strip_model()
                ->GetActiveWebContents()
                ->GetVisibleURL();
          },
          GURL("chrome://settings/content/"
               "siteDetails?site=https%3A%2F%2Fwww.google.com")));
  histogram_tester.ExpectBucketCount("WebsiteSettings.Action.ContextualTasks",
                                     page_info::PAGE_INFO_OPENED, 1);
  histogram_tester.ExpectTotalCount("WebsiteSettings.Action.Default", 0);
}

IN_PROC_BROWSER_TEST_F(ContextualTasksSidePanelCoordinatorInteractiveUiTest,
                       SidePanelPreserveOpenState) {
  SetUpTasks();
  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();
  RunTestSequence(
      Do([&]() {
        // Open side panel.
        coordinator->Show(
            false, omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
      }),
      WaitForShow(kContextualTasksSidePanelWebViewElementId), Do([&]() {
        // Verify the side panel is open for thread1.
        EXPECT_EQ(0, TabListInterface::From(browser())->GetActiveIndex());
        EXPECT_EQ(true, coordinator->IsPanelOpenForContextualTask());

        // Activate tab1, verify the side panel is open for thread2.
        {
          base::HistogramTester histogram_tester;
          base::UserActionTester user_action_tester;

          TabListInterface* tab_list = TabListInterface::From(browser());
          tab_list->ActivateTab(tab_list->GetTab(1)->GetHandle());
          EXPECT_EQ(true, coordinator->IsPanelOpenForContextualTask());

          histogram_tester.ExpectUniqueSample(
              "ContextualTasks.TabChange.UserAction.ChangedThreads", true, 1);
          EXPECT_EQ(user_action_tester.GetActionCount(
                        "ContextualTasks.TabChange.UserAction.ChangedThreads"),
                    1);
        }

        // Activate tab0. Verify the side panel is open for thread1.
        {
          base::HistogramTester histogram_tester;
          base::UserActionTester user_action_tester;

          TabListInterface* tab_list = TabListInterface::From(browser());
          tab_list->ActivateTab(tab_list->GetTab(0)->GetHandle());
          EXPECT_EQ(true, coordinator->IsPanelOpenForContextualTask());

          histogram_tester.ExpectUniqueSample(
              "ContextualTasks.TabChange.UserAction.ChangedThreads", true, 1);
          EXPECT_EQ(user_action_tester.GetActionCount(
                        "ContextualTasks.TabChange.UserAction.ChangedThreads"),
                    1);
        }

        // Close side panel for tab0, verify the side panel is closed for
        // thread1.
        coordinator->Close();
        EXPECT_EQ(false, coordinator->IsPanelOpenForContextualTask());

        // Activate tab1, verify the side panel is open for thread2.
        {
          base::HistogramTester histogram_tester;
          base::UserActionTester user_action_tester;

          TabListInterface* tab_list = TabListInterface::From(browser());
          tab_list->ActivateTab(tab_list->GetTab(1)->GetHandle());
          EXPECT_EQ(true, coordinator->IsPanelOpenForContextualTask());

          histogram_tester.ExpectUniqueSample(
              "ContextualTasks.TabChange.UserAction.OpenSidePanel", true, 1);
          EXPECT_EQ(user_action_tester.GetActionCount(
                        "ContextualTasks.TabChange.UserAction.OpenSidePanel"),
                    1);
        }

        // Activate tab2, verify the active side panel is closed for thread1.
        {
          base::HistogramTester histogram_tester;
          base::UserActionTester user_action_tester;

          TabListInterface* tab_list = TabListInterface::From(browser());
          tab_list->ActivateTab(tab_list->GetTab(2)->GetHandle());
          EXPECT_EQ(false, coordinator->IsPanelOpenForContextualTask());

          histogram_tester.ExpectUniqueSample(
              "ContextualTasks.TabChange.UserAction.CloseSidePanel", true, 1);
          EXPECT_EQ(user_action_tester.GetActionCount(
                        "ContextualTasks.TabChange.UserAction.CloseSidePanel"),
                    1);
        }

        // Activate tab0, verify the active side panel is closed for thread1.
        {
          base::HistogramTester histogram_tester;
          base::UserActionTester user_action_tester;

          TabListInterface* tab_list = TabListInterface::From(browser());
          tab_list->ActivateTab(tab_list->GetTab(0)->GetHandle());
          EXPECT_EQ(false, coordinator->IsPanelOpenForContextualTask());

          // No tab change histograms should be recorded as this is the status
          // quo.
          histogram_tester.ExpectTotalCount(
              "ContextualTasks.TabChange.UserAction.CloseSidePanel", 0);
          EXPECT_EQ(user_action_tester.GetActionCount(
                        "ContextualTasks.TabChange.UserAction.CloseSidePanel"),
                    0);
          histogram_tester.ExpectTotalCount(
              "ContextualTasks.TabChange.UserAction.OpenSidePanel", 0);
          EXPECT_EQ(user_action_tester.GetActionCount(
                        "ContextualTasks.TabChange.UserAction.CloseSidePanel"),
                    0);
          histogram_tester.ExpectTotalCount(
              "ContextualTasks.TabChange.UserAction.StayedOnThread", 0);
          EXPECT_EQ(user_action_tester.GetActionCount(
                        "ContextualTasks.TabChange.UserAction.StayedOnThread"),
                    0);
          histogram_tester.ExpectTotalCount(
              "ContextualTasks.TabChange.UserAction.ChangedThreads", 0);
          EXPECT_EQ(user_action_tester.GetActionCount(
                        "ContextualTasks.TabChange.UserAction.ChangedThreads"),
                    0);
        }

        // Show side panel for tab0, verify the side panel is open for thread1.
        coordinator->Show(
            false, omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
        EXPECT_EQ(true, coordinator->IsPanelOpenForContextualTask());

        // Show side panel for tab2, verify the side panel is open for thread1.
        {
          base::HistogramTester histogram_tester;
          base::UserActionTester user_action_tester;

          TabListInterface* tab_list = TabListInterface::From(browser());
          tab_list->ActivateTab(tab_list->GetTab(2)->GetHandle());
          EXPECT_EQ(true, coordinator->IsPanelOpenForContextualTask());

          histogram_tester.ExpectUniqueSample(
              "ContextualTasks.TabChange.UserAction.StayedOnThread", true, 1);
          EXPECT_EQ(user_action_tester.GetActionCount(
                        "ContextualTasks.TabChange.UserAction.StayedOnThread"),
                    1);
        }

        // Activate tab3, verify the side panel is closed with no associated
        // thread.
        {
          base::HistogramTester histogram_tester;
          base::UserActionTester user_action_tester;

          TabListInterface* tab_list = TabListInterface::From(browser());
          tab_list->ActivateTab(tab_list->GetTab(3)->GetHandle());
          EXPECT_EQ(false, coordinator->IsPanelOpenForContextualTask());

          histogram_tester.ExpectUniqueSample(
              "ContextualTasks.TabChange.UserAction.CloseSidePanel", true, 1);
          EXPECT_EQ(user_action_tester.GetActionCount(
                        "ContextualTasks.TabChange.UserAction.CloseSidePanel"),
                    1);
        }
      }));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksSidePanelCoordinatorInteractiveUiTest,
                       SidePanelOpenWithTabWithoutTask) {
  SetUpTasks();
  // Add a new foreground tab not associated with a task.
  chrome::AddTabAt(browser(), GURL(chrome::kChromeUISettingsURL), -1, true);
  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();
  RunTestSequence(
      Do([&]() {
        // Open side panel.
        coordinator->Show(
            false, omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
      }),
      WaitForShow(kContextualTasksSidePanelWebViewElementId), Do([&]() {
        // Verify the side panel can still open.
        ASSERT_NE(nullptr, coordinator->GetActiveWebContents());
      }));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksSidePanelCoordinatorInteractiveUiTest,
                       SidePanelOpenByTransferWebContentsFromTab) {
  SetUpTasks();
  // Add tab4 with contextual task side panel tab.
  TabStripModel* tab_strip_model = browser()->tab_strip_model();
  chrome::AddTabAt(browser(), GURL(chrome::kChromeUIContextualTasksURL), -1,
                   true);
  ASSERT_TRUE(
      content::WaitForLoadStop(tab_strip_model->GetActiveWebContents()));
  int detach_index = tab_strip_model->GetIndexOfWebContents(
      tab_strip_model->GetActiveWebContents());
  EXPECT_EQ(4, detach_index);
  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();
  ContextualTasksService* contextual_tasks_service =
      ContextualTasksServiceFactory::GetForProfile(browser()->GetProfile());

  content::WebContents* tab_web_contents;
  ContextualTask task3 = contextual_tasks_service->CreateTask();

  // Associate tab_web_contents to task3.
  contextual_tasks_service->AssociateTabWithTask(
      task3.GetTaskId(), sessions::SessionTabHelper::IdForTab(
                             tab_strip_model->GetActiveWebContents()));

  RunTestSequence(
      Do([&]() {
        // Add tab5. Create a new task and associate with it.
        chrome::AddTabAt(browser(), GURL(chrome::kChromeUISettingsURL), -1,
                         true);
        int current_index = tab_strip_model->GetIndexOfWebContents(
            tab_strip_model->GetActiveWebContents());
        EXPECT_EQ(5, current_index);
        contextual_tasks_service->AssociateTabWithTask(
            task3.GetTaskId(),
            sessions::SessionTabHelper::IdForTab(
                tab_strip_model->GetWebContentsAt(current_index)));

        // Transfer the WebContents from tab 4 to the side panel.
        std::unique_ptr<content::WebContents> contextual_task_contents =
            tab_strip_model->DetachWebContentsAtForInsertion(
                detach_index, TabRemovedReason::kInsertedIntoSidePanel);
        tab_web_contents = contextual_task_contents.get();

        coordinator->TransferWebContentsFromTab(
            task3.GetTaskId(), std::move(contextual_task_contents));
        coordinator->Show(
            false, omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
      }),
      WaitForShow(kContextualTasksSidePanelWebViewElementId), Do([&]() {
        // Verify there are 5 tabs in the tab strip.
        EXPECT_EQ(5, tab_strip_model->count());

        // Verify the tab web contents is transferred into the side panel.
        EXPECT_EQ(tab_web_contents, coordinator->GetActiveWebContents());

        // Verify the tab web contents is still associated with task3.
        EXPECT_TRUE(contextual_tasks_service->GetContextualTaskForTab(
            sessions::SessionTabHelper::IdForTab(tab_web_contents)));
      }));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksSidePanelCoordinatorInteractiveUiTest,
                       DialogDelegateAddedOnTransferToSidePanel) {
  SetUpTasks();

  TabStripModel* tab_strip_model = browser()->tab_strip_model();

  // The test should be set up with 4 tabs.
  EXPECT_EQ(4, tab_strip_model->count());

  // Tab 0 with task 1 should be focused.
  int detach_index = tab_strip_model->GetIndexOfWebContents(
      tab_strip_model->GetActiveWebContents());
  EXPECT_EQ(0, detach_index);

  // Navigate to contextual tasks.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL(chrome::kChromeUIContextualTasksURL)));

  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();

  content::WebContents* tab_web_contents;

  RunTestSequence(
      Do([&]() {
        // Select tab2 (also associated with task 1 in setup).
        tab_strip_model->ActivateTabAt(2);

        // Transfer the WebContents from tab 0 to the side panel.
        std::unique_ptr<content::WebContents> contextual_task_contents =
            tab_strip_model->DetachWebContentsAtForInsertion(
                detach_index, TabRemovedReason::kInsertedIntoSidePanel);
        tab_web_contents = contextual_task_contents.get();

        EXPECT_EQ(nullptr,
                  web_modal::WebContentsModalDialogManager::FromWebContents(
                      tab_web_contents)
                      ->delegate());

        coordinator->TransferWebContentsFromTab(
            task_id1_, std::move(contextual_task_contents));
        coordinator->Show(
            false, omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
      }),
      WaitForShow(kContextualTasksSidePanelWebViewElementId), Do([&]() {
        // Verify there are now 3 tabs in the tab strip.
        EXPECT_EQ(3, tab_strip_model->count());

        // Verify the tab web contents is transferred into the side panel.
        EXPECT_EQ(tab_web_contents, coordinator->GetActiveWebContents());

        EXPECT_NE(nullptr,
                  web_modal::WebContentsModalDialogManager::FromWebContents(
                      tab_web_contents)
                      ->delegate());
      }));
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksSidePanelCoordinatorInteractiveUiTest,
    SidePanelOpenByTranferWebContentsFromTab_HistoryCleared) {
  SetUpTasks();
  // Add tab4 that will eventually move to the side panel.
  TabStripModel* tab_strip_model = browser()->tab_strip_model();
  chrome::AddTabAt(browser(), GURL(chrome::kChromeUIVersionURL), -1, true);
  int detach_index = tab_strip_model->GetIndexOfWebContents(
      tab_strip_model->GetActiveWebContents());
  EXPECT_EQ(4, detach_index);

  // Navigate the tab a few times to create a back stack. Make sure to end on
  // the contextual tasks URL.
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL(chrome::kChromeUIAboutURL)));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL(chrome::kChromeUIContextualTasksURL)));
  EXPECT_EQ(
      3,
      tab_strip_model->GetActiveWebContents()->GetController().GetEntryCount());

  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();
  ContextualTasksService* contextual_tasks_service =
      ContextualTasksServiceFactory::GetForProfile(browser()->GetProfile());

  content::WebContents* tab_web_contents;
  ContextualTask task3 = contextual_tasks_service->CreateTask();

  // Associate tab_web_contents to task3.
  contextual_tasks_service->AssociateTabWithTask(
      task3.GetTaskId(), sessions::SessionTabHelper::IdForTab(
                             tab_strip_model->GetActiveWebContents()));

  RunTestSequence(
      Do([&]() {
        // Add tab5. Create a new task and associate with it.
        chrome::AddTabAt(browser(), GURL(chrome::kChromeUISettingsURL), -1,
                         true);
        int current_index = tab_strip_model->GetIndexOfWebContents(
            tab_strip_model->GetActiveWebContents());
        EXPECT_EQ(5, current_index);
        contextual_tasks_service->AssociateTabWithTask(
            task3.GetTaskId(),
            sessions::SessionTabHelper::IdForTab(
                tab_strip_model->GetWebContentsAt(current_index)));

        // Transfer the WebContents from tab 4 to the side panel.
        std::unique_ptr<content::WebContents> contextual_task_contents =
            tab_strip_model->DetachWebContentsAtForInsertion(
                detach_index, TabRemovedReason::kInsertedIntoSidePanel);
        tab_web_contents = contextual_task_contents.get();

        coordinator->TransferWebContentsFromTab(
            task3.GetTaskId(), std::move(contextual_task_contents));
        coordinator->Show(
            false, omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
      }),
      WaitForShow(kContextualTasksSidePanelWebViewElementId), Do([&]() {
        // Verify there are 5 tabs in the tab strip.
        EXPECT_EQ(5, tab_strip_model->count());

        // Verify the tab web contents is transferred into the side panel.
        EXPECT_EQ(tab_web_contents, coordinator->GetActiveWebContents());

        // Moving the WebContents to the side panel should also clear the back
        // stack.
        EXPECT_EQ(1, tab_web_contents->GetController().GetEntryCount());
      }));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksSidePanelCoordinatorInteractiveUiTest,
                       SidePanelCreateNewTask) {
  SetUpTasks();
  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();
  RunTestSequence(
      Do([&]() {
        // Open side panel.
        coordinator->Show(
            false, omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
      }),
      WaitForShow(kContextualTasksSidePanelWebViewElementId), Do([&]() {
        content::WebContents* web_contents1 =
            coordinator->GetActiveWebContents();
        TabListInterface* tab_list = TabListInterface::From(browser());
        // Change current task from task1 to a new task.
        ContextualTasksService* contextual_tasks_service =
            ContextualTasksServiceFactory::GetForProfile(
                browser()->GetProfile());
        ContextualTask new_task = contextual_tasks_service->CreateTask();
        contextual_tasks_service->AssociateTabWithTask(
            new_task.GetTaskId(), sessions::SessionTabHelper::IdForTab(
                                      tab_list->GetActiveTab()->GetContents()));
        coordinator->OnTaskChanged(web_contents1, new_task.GetTaskId());
        EXPECT_TRUE(coordinator->IsPanelOpenForContextualTask());

        // Activate tab1, it associates with the task2 WebContents.
        tab_list->ActivateTab(tab_list->GetTab(1)->GetHandle());
        EXPECT_NE(web_contents1, coordinator->GetActiveWebContents());
        EXPECT_TRUE(coordinator->IsPanelOpenForContextualTask());

        // Activate tab0, it associates with the new WebContents.
        tab_list->ActivateTab(tab_list->GetTab(0)->GetHandle());
        EXPECT_EQ(web_contents1, coordinator->GetActiveWebContents());
        EXPECT_TRUE(coordinator->IsPanelOpenForContextualTask());
      }));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksSidePanelCoordinatorInteractiveUiTest,
                       SidePanelSelectExistingTask) {
  SetUpTasks();
  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();
  RunTestSequence(
      Do([&]() {
        // Open side panel.
        coordinator->Show(
            false, omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
      }),
      WaitForShow(kContextualTasksSidePanelWebViewElementId), Do([&]() {
        content::WebContents* web_contents1 =
            coordinator->GetActiveWebContents();
        TabListInterface* tab_list = TabListInterface::From(browser());
        // Change current task from task1 to task2.
        ContextualTasksService* contextual_tasks_service =
            ContextualTasksServiceFactory::GetForProfile(
                browser()->GetProfile());
        contextual_tasks_service->AssociateTabWithTask(
            task_id2_, sessions::SessionTabHelper::IdForTab(
                           tab_list->GetActiveTab()->GetContents()));
        coordinator->OnTaskChanged(web_contents1, task_id2_);
        EXPECT_TRUE(coordinator->IsPanelOpenForContextualTask());

        // Activate tab1, now it associates with the current WebContents.
        tab_list->ActivateTab(tab_list->GetTab(1)->GetHandle());
        EXPECT_EQ(web_contents1, coordinator->GetActiveWebContents());
        EXPECT_TRUE(coordinator->IsPanelOpenForContextualTask());

        // Activate tab0, it still associates with the current WebContents.
        tab_list->ActivateTab(tab_list->GetTab(0)->GetHandle());
        EXPECT_EQ(web_contents1, coordinator->GetActiveWebContents());
        EXPECT_TRUE(coordinator->IsPanelOpenForContextualTask());
      }));
}

// This tests the following CUJ:
//  (1) User navigates the active tab (associated with Task 1) to a valid web
//      URL and opens the Contextual Tasks side panel.
//  (2) The active tab context suggestion is populated in the side panel
//      composebox for the active tab's URL.
//  (3) User switches to another tab associated with Task 1 that is on an
//      ineligible URL (chrome://settings), clearing the active tab context
//      suggestion.
IN_PROC_BROWSER_TEST_F(ContextualTasksSidePanelCoordinatorInteractiveUiTest,
                       UpdateActiveTabContextStatusOnTabSwitch) {
  SetUpTasks();
  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();
  GURL foo("https://foo.com");

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), foo));

  testing::NiceMock<MockContextualTasksComposeboxHandler>
      mock_composebox_handler;
  ContextualTasksUI* ui = nullptr;

  // Define expectations on the mock handler.
  using SuggestedTabInfo = contextual_tasks::SuggestedTabInfo;

  base::RunLoop initial_run_loop(base::RunLoop::Type::kNestableTasksAllowed);
  EXPECT_CALL(
      mock_composebox_handler,
      UpdateSuggestedTabContext(Pointee(Field(&SuggestedTabInfo::url, foo))))
      .WillRepeatedly([&initial_run_loop](const SuggestedTabInfo* tab_info) {
        initial_run_loop.Quit();
      });

  bool switched_tabs = false;
  base::RunLoop tab_switch_run_loop(base::RunLoop::Type::kNestableTasksAllowed);
  EXPECT_CALL(mock_composebox_handler,
              UpdateSuggestedTabContext(testing::IsNull()))
      .WillRepeatedly([&switched_tabs,
                       &tab_switch_run_loop](const SuggestedTabInfo* tab_info) {
        if (switched_tabs) {
          tab_switch_run_loop.Quit();
        }
      });

  RunTestSequence(
      // 1. Open side panel.
      Do([&]() {
        coordinator->Show(
            false, omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
      }),
      WaitForShow(kContextualTasksSidePanelWebViewElementId),
      // Wait for the WebUI composebox handler to initialize before overriding
      // it so the async Mojo `CreatePageHandler()` call neither overwrites the
      // mock handler nor disconnects an in-flight WebUI Mojo call.
      Do([&]() {
        content::WebContents* side_panel_contents =
            coordinator->GetActiveWebContents();
        ASSERT_NE(side_panel_contents, nullptr);
        ASSERT_TRUE(content::WaitForLoadStop(side_panel_contents));
        ASSERT_TRUE(content::ExecJs(
            side_panel_contents,
            "customElements.whenDefined('contextual-tasks-app')"
            ".then(async () => {"
            "  const app = document.querySelector('contextual-tasks-app');"
            "  await app.updateComplete;"
            "  const composebox = app.shadowRoot.querySelector('#composebox');"
            "  await composebox.updateComplete;"
            "  await composebox.searchboxHandler_.getInputState();"
            "})"));
        ui = GetContextualTasksUI();
        ASSERT_NE(ui, nullptr);
        ui->SetComposeboxHandler(&mock_composebox_handler);
        ui->OnActiveTabContextStatusChanged();
      }),
      // Wait for UpdateSuggestedTabContext to be called with foo.
      Do([&]() { initial_run_loop.Run(); }),
      // Verify that active tab context suggestion is showing.
      Check([&]() { return ui->IsActiveTabContextSuggestionShowing(); }),
      // 2. Switch tabs to another tab.
      Do([&]() {
        switched_tabs = true;
        TabListInterface* tab_list = TabListInterface::From(browser());
        tab_list->ActivateTab(tab_list->GetTab(2)->GetHandle());
      }),
      // 3. Wait for UpdateSuggestedTabContext(nullptr) before resetting
      // handler.
      Do([&]() {
        tab_switch_run_loop.Run();
        EXPECT_FALSE(ui->IsActiveTabContextSuggestionShowing());
        ui->SetComposeboxHandler(nullptr);
      }));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksSidePanelCoordinatorInteractiveUiTest,
                       CloseTabsCleanUpSidePanel) {
  SetUpTasks();
  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();
  RunTestSequence(
      Do([&]() {
        // Open side panel.
        coordinator->Show(
            false, omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
      }),
      WaitForShow(kContextualTasksSidePanelWebViewElementId), Do([&]() {
        content::WebContents* web_contents1 =
            coordinator->GetActiveWebContents();
        ContextualTasksService* contextual_tasks_service =
            ContextualTasksServiceFactory::GetForProfile(
                browser()->GetProfile());

        TabListInterface* tab_list = TabListInterface::From(browser());
        SessionID tab_id0 = sessions::SessionTabHelper::IdForTab(
            tab_list->GetTab(0)->GetContents());

        // Close tab0, verify tab0 is removed from task1.
        EXPECT_EQ(task_id1_,
                  contextual_tasks_service->GetContextualTaskForTab(tab_id0)
                      ->GetTaskId());
        tab_list->CloseTab(tab_list->GetTab(0)->GetHandle());
        EXPECT_EQ(std::nullopt,
                  contextual_tasks_service->GetContextualTaskForTab(tab_id0));

        // Activate tab1, verify the side panel cache is still present.
        tab_list->ActivateTab(tab_list->GetTab(1)->GetHandle());
        EXPECT_EQ(web_contents1, coordinator->GetActiveWebContents());

        SessionID tab_id1 = sessions::SessionTabHelper::IdForTab(
            tab_list->GetTab(1)->GetContents());

        // Close tab1, verify tab1 is removed from task1 and side panel
        // WebContents is removed.
        EXPECT_EQ(task_id1_,
                  contextual_tasks_service->GetContextualTaskForTab(tab_id1)
                      ->GetTaskId());
        tab_list->CloseTab(tab_list->GetTab(1)->GetHandle());
        EXPECT_EQ(std::nullopt,
                  contextual_tasks_service->GetContextualTaskForTab(tab_id1));

        EXPECT_EQ(nullptr, coordinator->GetActiveWebContents());
      }));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksSidePanelCoordinatorInteractiveUiTest,
                       CleanUpExpiredSidePanelCache) {
  SetUpTasks();
  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();
  RunTestSequence(
      Do([&]() {
        // Open side panel.
        coordinator->Show(
            false, omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
      }),
      WaitForShow(kContextualTasksSidePanelWebViewElementId), Do([&]() {
        // Switch to tab 1 ->task 2.
        TabListInterface* tab_list = TabListInterface::From(browser());
        tab_list->ActivateTab(tab_list->GetTab(1)->GetHandle());
        content::WebContents* web_contents =
            coordinator->GetActiveWebContents();
        EXPECT_NE(nullptr, coordinator->GetActiveWebContents());
        // Switch to tab 0 -> task 1.
        tab_list->ActivateTab(tab_list->GetTab(0)->GetHandle());
        EXPECT_NE(nullptr, coordinator->GetActiveWebContents());
        // Update timestamp of task 2 side panel WebContents to simulate
        // expiration.
        coordinator->GetWebContentsCacheItemForWebContents(web_contents)
            ->last_active_time_ticks =
            base::TimeTicks::Now() -
            base::Minutes(ContextualTasksInactiveSidePanelKeepInCacheMinutes() +
                          100);
        // Switch to tab 2 -> task 1. This should trigger logic to clean up the
        // side panel WebContents of task 2.
        tab_list->ActivateTab(tab_list->GetTab(2)->GetHandle());
        EXPECT_NE(nullptr, coordinator->GetActiveWebContents());
        // Switch to tab 1, verify the side panel WebContents is no longer
        // there.
        tab_list->ActivateTab(tab_list->GetTab(1)->GetHandle());
        EXPECT_EQ(nullptr, coordinator->GetActiveWebContents());
      }));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksSidePanelCoordinatorInteractiveUiTest,
                       OpenNewTabWithoutLinkClick_DoesNotInheritsOpenerTask) {
  SetUpTasks();
  // Set tab1 as active tab and create a new tab. The opener of tab4 is set to
  // tab1.
  TabListInterface* tab_list = TabListInterface::From(browser());
  tab_list->ActivateTab(tab_list->GetTab(1)->GetHandle());
  chrome::AddTabAt(browser(), GURL(chrome::kChromeUISettingsURL), -1, false);
  EXPECT_EQ(5, tab_list->GetTabCount());

  // Tab4 will not inherit the task from tab1 as it is not created through link
  // click.
  ContextualTasksService* contextual_tasks_service =
      ContextualTasksServiceFactory::GetForProfile(browser()->GetProfile());
  std::optional<ContextualTask> task1 =
      contextual_tasks_service->GetContextualTaskForTab(
          sessions::SessionTabHelper::IdForTab(
              tab_list->GetTab(1)->GetContents()));
  std::optional<ContextualTask> task1_2 =
      contextual_tasks_service->GetContextualTaskForTab(
          sessions::SessionTabHelper::IdForTab(
              tab_list->GetTab(4)->GetContents()));
  ASSERT_TRUE(task1);
  ASSERT_FALSE(task1_2);
}

IN_PROC_BROWSER_TEST_F(ContextualTasksSidePanelCoordinatorInteractiveUiTest,
                       OpenNewBackgroundTabWithLinkClick_InheritsOpenerTask) {
  SetUpTasks();
  // Set tab1 as active tab and create a new background tab through link click.
  TabListInterface* tab_list = TabListInterface::From(browser());
  tab_list->ActivateTab(tab_list->GetTab(1)->GetHandle());
  NavigateParams params(browser(), GURL(chrome::kChromeUISettingsURL),
                        ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewBackgroundTab;
  Navigate(&params);
  EXPECT_EQ(5, tab_list->GetTabCount());

  // Verify tab 2 (background tab) inherits the task from tab 1.
  ContextualTasksService* contextual_tasks_service =
      ContextualTasksServiceFactory::GetForProfile(browser()->GetProfile());
  std::optional<ContextualTask> task1 =
      contextual_tasks_service->GetContextualTaskForTab(
          sessions::SessionTabHelper::IdForTab(
              tab_list->GetTab(1)->GetContents()));
  std::optional<ContextualTask> task1_2 =
      contextual_tasks_service->GetContextualTaskForTab(
          sessions::SessionTabHelper::IdForTab(
              tab_list->GetTab(2)->GetContents()));
  ASSERT_TRUE(task1);
  ASSERT_TRUE(task1_2);
  ASSERT_EQ(task1->GetTaskId(), task1_2->GetTaskId());

  // Switch to the newly opened tab and verify the side panel remains open.
  tab_list->ActivateTab(tab_list->GetTab(2)->GetHandle());
  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();
  EXPECT_TRUE(coordinator->IsPanelOpenForContextualTask());
}

IN_PROC_BROWSER_TEST_F(ContextualTasksSidePanelCoordinatorInteractiveUiTest,
                       OpenUrlInNewTab_DoesNotInheritOpenerTask) {
  SetUpTasks();
  // Set tab1 as active tab and open a new tab from the panel's own UI.
  TabListInterface* tab_list = TabListInterface::From(browser());
  tab_list->ActivateTab(tab_list->GetTab(1)->GetHandle());
  GetCoordinator()->OpenUrlInNewTab(GURL(chrome::kChromeUISettingsURL));
  EXPECT_EQ(5, tab_list->GetTabCount());

  // The new tab is a link from the tab strip's perspective, but it was not
  // opened from tab1's page, so it does not inherit task1.
  content::WebContents* new_contents = tab_list->GetActiveTab()->GetContents();
  ASSERT_NE(new_contents, tab_list->GetTab(1)->GetContents());
  ContextualTasksService* contextual_tasks_service =
      ContextualTasksServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_TRUE(contextual_tasks_service->GetContextualTaskForTab(
      sessions::SessionTabHelper::IdForTab(
          tab_list->GetTab(1)->GetContents())));
  EXPECT_FALSE(contextual_tasks_service->GetContextualTaskForTab(
      sessions::SessionTabHelper::IdForTab(new_contents)));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksSidePanelCoordinatorInteractiveUiTest,
                       OpenNewTabWithLinkClick_InheritsOpenerTask) {
  SetUpTasks();
  // Set tab1 as active tab and create a new tab through link click.
  TabListInterface* tab_list = TabListInterface::From(browser());
  tab_list->ActivateTab(tab_list->GetTab(1)->GetHandle());
  chrome::AddSelectedTabWithURL(browser(), GURL(chrome::kChromeUISettingsURL),
                                ui::PAGE_TRANSITION_LINK);
  EXPECT_EQ(5, tab_list->GetTabCount());

  // Since tab1 is associated with task1, verify tab 2 is associated with the
  // same task.
  ContextualTasksService* contextual_tasks_service =
      ContextualTasksServiceFactory::GetForProfile(browser()->GetProfile());
  std::optional<ContextualTask> task1 =
      contextual_tasks_service->GetContextualTaskForTab(
          sessions::SessionTabHelper::IdForTab(
              tab_list->GetTab(1)->GetContents()));
  std::optional<ContextualTask> task1_2 =
      contextual_tasks_service->GetContextualTaskForTab(
          sessions::SessionTabHelper::IdForTab(
              tab_list->GetTab(2)->GetContents()));
  ASSERT_TRUE(task1);
  ASSERT_TRUE(task1_2);
  ASSERT_EQ(task1->GetTaskId(), task1_2->GetTaskId());
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksSidePanelCoordinatorInteractiveUiTest,
    OpenNewTabWithLinkClick_WhenPanelClosed_DoesNotInheritOpenerTask) {
  SetUpTasks();
  TabListInterface* tab_list = TabListInterface::From(browser());
  tab_list->ActivateTab(tab_list->GetTab(1)->GetHandle());
  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();
  ASSERT_TRUE(coordinator->IsPanelOpenForContextualTask());

  // Close the side panel on tab1 (under ephemeral button mode, tab1 remains
  // associated with task1).
  coordinator->Close();
  ASSERT_FALSE(coordinator->IsPanelOpenForContextualTask());

  chrome::AddSelectedTabWithURL(browser(), GURL(chrome::kChromeUISettingsURL),
                                ui::PAGE_TRANSITION_LINK);
  EXPECT_EQ(5, tab_list->GetTabCount());

  // Because the side panel was closed on tab1, tab2 must NOT inherit task1.
  ContextualTasksService* contextual_tasks_service =
      ContextualTasksServiceFactory::GetForProfile(browser()->GetProfile());
  std::optional<ContextualTask> task1 =
      contextual_tasks_service->GetContextualTaskForTab(
          sessions::SessionTabHelper::IdForTab(
              tab_list->GetTab(1)->GetContents()));
  std::optional<ContextualTask> task1_2 =
      contextual_tasks_service->GetContextualTaskForTab(
          sessions::SessionTabHelper::IdForTab(
              tab_list->GetTab(2)->GetContents()));
  ASSERT_TRUE(task1);
  ASSERT_FALSE(task1_2);
  EXPECT_FALSE(coordinator->IsPanelOpenForContextualTask());
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksSidePanelCoordinatorInteractiveUiTest,
    OpenNewTabWithLinkClick_WhenPanelHidden_DoesNotInheritOpenerTask) {
  SetUpTasks();
  TabListInterface* tab_list = TabListInterface::From(browser());
  tab_list->ActivateTab(tab_list->GetTab(1)->GetHandle());
  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();
  ASSERT_TRUE(coordinator->IsPanelOpenForContextualTask());

  // Hide the side panel without closing the task (e.g. as happens when viewing
  // a full-tab Contextual Tasks page, where cache_item->is_open remains true).
  HidePanel();
  ASSERT_FALSE(coordinator->IsPanelOpenForContextualTask());

  chrome::AddSelectedTabWithURL(browser(), GURL(chrome::kChromeUISettingsURL),
                                ui::PAGE_TRANSITION_LINK);
  EXPECT_EQ(5, tab_list->GetTabCount());

  // Because the side panel was hidden on tab1, tab2 must NOT inherit task1 and
  // must NOT automatically open the side panel.
  ContextualTasksService* contextual_tasks_service =
      ContextualTasksServiceFactory::GetForProfile(browser()->GetProfile());
  std::optional<ContextualTask> task1 =
      contextual_tasks_service->GetContextualTaskForTab(
          sessions::SessionTabHelper::IdForTab(
              tab_list->GetTab(1)->GetContents()));
  std::optional<ContextualTask> task1_2 =
      contextual_tasks_service->GetContextualTaskForTab(
          sessions::SessionTabHelper::IdForTab(
              tab_list->GetTab(2)->GetContents()));
  ASSERT_TRUE(task1);
  ASSERT_FALSE(task1_2);
  EXPECT_FALSE(coordinator->IsPanelOpenForContextualTask());
}

IN_PROC_BROWSER_TEST_F(ContextualTasksSidePanelCoordinatorInteractiveUiTest,
                       OpenUrlFromOmniboxEverywhere_DoesNotInheritOpenerTask) {
  SetUpTasks();
  // Set tab1 (which is associated with a contextual task and open side panel)
  // as the active tab.
  TabListInterface* tab_list = TabListInterface::From(browser());
  tab_list->ActivateTab(tab_list->GetTab(1)->GetHandle());
  ASSERT_EQ(4, tab_list->GetTabCount());

  OmniboxEverywhereService omnibox_everywhere_service(browser()->GetProfile());
  omnibox_everywhere_service.OpenUrl(
      GURL(chrome::kChromeUISettingsURL),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui::PAGE_TRANSITION_GENERATED);
  EXPECT_EQ(5, tab_list->GetTabCount());

  tabs::TabInterface* new_tab = tab_list->GetActiveTab();
  ASSERT_TRUE(new_tab);
  EXPECT_NE(tab_list->GetTab(1), new_tab);

  // Because the navigation uses PAGE_TRANSITION_GENERATED rather than
  // PAGE_TRANSITION_LINK, the newly opened tab must not inherit the previous
  // tab's contextual task or side panel.
  ContextualTasksService* contextual_tasks_service =
      ContextualTasksServiceFactory::GetForProfile(browser()->GetProfile());
  std::optional<ContextualTask> opener_task =
      contextual_tasks_service->GetContextualTaskForTab(
          sessions::SessionTabHelper::IdForTab(
              tab_list->GetTab(1)->GetContents()));
  std::optional<ContextualTask> new_tab_task =
      contextual_tasks_service->GetContextualTaskForTab(
          sessions::SessionTabHelper::IdForTab(new_tab->GetContents()));
  EXPECT_TRUE(opener_task.has_value());
  EXPECT_FALSE(new_tab_task.has_value());
  EXPECT_FALSE(GetCoordinator()->IsPanelOpenForContextualTask());
}

class ContextualTasksSidePanelCoordinatorFeatureDisabledInteractiveUiTest
    : public ContextualTasksSidePanelCoordinatorInteractiveUiTest {
 public:
  ContextualTasksSidePanelCoordinatorFeatureDisabledInteractiveUiTest() {
    scoped_feature_list_.Reset();
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{},
        /*disabled_features=*/{kContextualTasks, kContextualTasksRearchitecture,
                               kContextualTasksSidePanelRearchitecture,
                               kContextualTasksClobberActiveTab});
  }
};

class ContextualTasksSidePanelCoordinatorFeatureDisabledClobberInteractiveUiTest
    : public ContextualTasksSidePanelCoordinatorInteractiveUiTest {
 public:
  ContextualTasksSidePanelCoordinatorFeatureDisabledClobberInteractiveUiTest() {
    scoped_feature_list_.Reset();
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{kContextualTasksClobberActiveTab},
        /*disabled_features=*/{kContextualTasks, kContextualTasksRearchitecture,
                               kContextualTasksSidePanelRearchitecture});
  }
};

IN_PROC_BROWSER_TEST_F(
    ContextualTasksSidePanelCoordinatorFeatureDisabledInteractiveUiTest,
    OpenNewBackgroundTabWithLinkClick_ContextualTasksDisabled_InheritsOpenerTask) {
  SetUpTasks();
  // Set tab1 as active tab and create a new background tab through link click.
  TabListInterface* tab_list = TabListInterface::From(browser());
  tab_list->ActivateTab(tab_list->GetTab(1)->GetHandle());
  NavigateParams params(browser(), GURL(chrome::kChromeUISettingsURL),
                        ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewBackgroundTab;
  Navigate(&params);
  EXPECT_EQ(5, tab_list->GetTabCount());

  // Verify tab 2 (background tab) inherits the task from tab 1.
  ContextualTasksService* contextual_tasks_service =
      ContextualTasksServiceFactory::GetForProfile(browser()->GetProfile());
  std::optional<ContextualTask> task1 =
      contextual_tasks_service->GetContextualTaskForTab(
          sessions::SessionTabHelper::IdForTab(
              tab_list->GetTab(1)->GetContents()));
  std::optional<ContextualTask> task1_2 =
      contextual_tasks_service->GetContextualTaskForTab(
          sessions::SessionTabHelper::IdForTab(
              tab_list->GetTab(2)->GetContents()));
  ASSERT_TRUE(task1);
  ASSERT_TRUE(task1_2);
  ASSERT_EQ(task1->GetTaskId(), task1_2->GetTaskId());

  // Switch to the newly opened tab and verify the side panel remains open.
  tab_list->ActivateTab(tab_list->GetTab(2)->GetHandle());
  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();
  EXPECT_TRUE(coordinator->IsPanelOpenForContextualTask());
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksSidePanelCoordinatorFeatureDisabledInteractiveUiTest,
    OpenNewForegroundTabWithLinkClick_ContextualTasksDisabled_InheritsOpenerTask) {
  SetUpTasks();
  // Set tab1 as active tab and create a new foreground tab through link click
  // (e.g. target="_blank").
  TabListInterface* tab_list = TabListInterface::From(browser());
  tab_list->ActivateTab(tab_list->GetTab(1)->GetHandle());
  chrome::AddSelectedTabWithURL(browser(), GURL(chrome::kChromeUISettingsURL),
                                ui::PAGE_TRANSITION_LINK);
  EXPECT_EQ(5, tab_list->GetTabCount());

  // Verify tab 2 (foreground tab) inherits the task from tab 1.
  ContextualTasksService* contextual_tasks_service =
      ContextualTasksServiceFactory::GetForProfile(browser()->GetProfile());
  std::optional<ContextualTask> task1 =
      contextual_tasks_service->GetContextualTaskForTab(
          sessions::SessionTabHelper::IdForTab(
              tab_list->GetTab(1)->GetContents()));
  std::optional<ContextualTask> task1_2 =
      contextual_tasks_service->GetContextualTaskForTab(
          sessions::SessionTabHelper::IdForTab(
              tab_list->GetTab(2)->GetContents()));
  ASSERT_TRUE(task1);
  ASSERT_TRUE(task1_2);
  ASSERT_EQ(task1->GetTaskId(), task1_2->GetTaskId());

  // Verify the side panel is open for the new foreground tab.
  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();
  EXPECT_TRUE(coordinator->IsPanelOpenForContextualTask());
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksSidePanelCoordinatorFeatureDisabledInteractiveUiTest,
    OnThreadLinkClicked_ContextualTasksDisabled_AssociatesNewTab) {
  SetUpTasks();
  TabListInterface* tab_list = TabListInterface::From(browser());
  tab_list->ActivateTab(tab_list->GetTab(1)->GetHandle());

  ContextualTasksUiService* ui_service =
      ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  ASSERT_TRUE(ui_service);

  ui_service->OnThreadLinkClicked(GURL(chrome::kChromeUISettingsURL), task_id2_,
                                  /*tab=*/nullptr, browser()->GetWeakPtr(),
                                  url::Origin());
  EXPECT_EQ(5, tab_list->GetTabCount());

  // Verify the newly active tab opened from the panel is associated with
  // the task.
  ContextualTasksService* contextual_tasks_service =
      ContextualTasksServiceFactory::GetForProfile(browser()->GetProfile());
  content::WebContents* active_contents =
      tab_list->GetActiveTab()->GetContents();
  std::optional<ContextualTask> active_task =
      contextual_tasks_service->GetContextualTaskForTab(
          sessions::SessionTabHelper::IdForTab(active_contents));
  ASSERT_TRUE(active_task.has_value());
  EXPECT_EQ(task_id2_, active_task->GetTaskId());

  // Verify the side panel is open for the new tab.
  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();
  EXPECT_TRUE(coordinator->IsPanelOpenForContextualTask());
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksSidePanelCoordinatorFeatureDisabledClobberInteractiveUiTest,
    OnThreadLinkClicked_ContextualTasksDisabled_ClobbersActiveTabAndAssociatesTask) {
  SetUpTasks();
  TabListInterface* tab_list = TabListInterface::From(browser());
  tab_list->ActivateTab(tab_list->GetTab(1)->GetHandle());

  ContextualTasksUiService* ui_service =
      ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  ASSERT_TRUE(ui_service);

  ui_service->OnThreadLinkClicked(GURL(chrome::kChromeUISettingsURL), task_id2_,
                                  /*tab=*/nullptr, browser()->GetWeakPtr(),
                                  url::Origin());
  EXPECT_EQ(4, tab_list->GetTabCount());

  // Verify the clobbered active tab is associated with the task.
  ContextualTasksService* contextual_tasks_service =
      ContextualTasksServiceFactory::GetForProfile(browser()->GetProfile());
  content::WebContents* active_contents =
      tab_list->GetActiveTab()->GetContents();
  std::optional<ContextualTask> active_task =
      contextual_tasks_service->GetContextualTaskForTab(
          sessions::SessionTabHelper::IdForTab(active_contents));
  ASSERT_TRUE(active_task.has_value());
  EXPECT_EQ(task_id2_, active_task->GetTaskId());

  // Verify the side panel is open for the active tab.
  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();
  EXPECT_TRUE(coordinator->IsPanelOpenForContextualTask());
}

IN_PROC_BROWSER_TEST_F(ContextualTasksSidePanelCoordinatorInteractiveUiTest,
                       MoveTabToNewWindowKeepTaskAssociation) {
  SetUpTasks();
  ContextualTasksService* contextual_tasks_service =
      ContextualTasksServiceFactory::GetForProfile(browser()->GetProfile());

  // Verify tab0 is associated to a task.
  content::WebContents* web_contents =
      TabListInterface::From(browser())->GetTab(0)->GetContents();
  std::optional<ContextualTask> task1 =
      contextual_tasks_service->GetContextualTaskForTab(
          sessions::SessionTabHelper::IdForTab(web_contents));
  ASSERT_TRUE(task1.has_value());

  // Move tab 0 to a new window.
  chrome::MoveTabsToNewWindow(browser(), {0});

  // Verify tab0 is still associated to the same task.
  std::optional<ContextualTask> task2 =
      contextual_tasks_service->GetContextualTaskForTab(
          sessions::SessionTabHelper::IdForTab(web_contents));
  ASSERT_TRUE(task2.has_value());
  ASSERT_EQ(task1->GetTaskId(), task2->GetTaskId());
}

IN_PROC_BROWSER_TEST_F(ContextualTasksSidePanelCoordinatorInteractiveUiTest,
                       DoNotOpenPanelWhenSuppressed) {
  SetUpTasks();

  TabListInterface* tab_list = TabListInterface::From(browser());
  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();

  // Show panel.
  coordinator->Show(false,
                    omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
  EXPECT_TRUE(coordinator->IsPanelOpenForContextualTask());

  // Show Customize Chrome side panel.
  chrome::ExecuteCommandWithContext(
      browser(), IDC_SHOW_CUSTOMIZE_CHROME_SIDE_PANEL,
      actions::ActionInvocationContext::Builder()
          .SetProperty(
              kSidePanelOpenTriggerKey,
              static_cast<std::underlying_type_t<SidePanelOpenTrigger>>(
                  SidePanelOpenTrigger::kToolbarButton))
          .Build());

  // Verify the panel is closed.
  EXPECT_FALSE(coordinator->IsPanelOpenForContextualTask());

  // Set the panel to be suppressed. This mimics the behavior where the glic
  // panel is open and suppresses the Contextual Tasks panel.
  SetPanelSuppressed(true);

  // Add a new foreground tab not associated with a task.
  chrome::AddTabAt(browser(), GURL(chrome::kChromeUISettingsURL), -1, true);

  // Verify the panel is closed.
  EXPECT_FALSE(coordinator->IsPanelOpenForContextualTask());

  // Activate the previous tab.
  // Verify the panel is still closed because it is suppressed.
  tab_list->ActivateTab(tab_list->GetTab(0)->GetHandle());
  EXPECT_FALSE(coordinator->IsPanelOpenForContextualTask());
}

IN_PROC_BROWSER_TEST_F(ContextualTasksSidePanelCoordinatorInteractiveUiTest,
                       NavigateToContextualTasksPageHidesSidePanel) {
  SetUpTasks();

  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();

  // Show side panel.
  coordinator->Show(false,
                    omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
  EXPECT_TRUE(coordinator->IsPanelOpenForContextualTask());

  // Navigate to a contextual tasks URL closes the side panel.
  EXPECT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL(chrome::kChromeUIContextualTasksURL)));
  EXPECT_FALSE(coordinator->IsPanelOpenForContextualTask());
}

IN_PROC_BROWSER_TEST_F(ContextualTasksSidePanelCoordinatorInteractiveUiTest,
                       WebContentsVisibilityChanged) {
  SetUpTasks();

  TabListInterface* tab_list = TabListInterface::From(browser());
  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();

  // Show side panel. Current WebContents is visible.
  coordinator->Show(false,
                    omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
  EXPECT_TRUE(coordinator->IsPanelOpenForContextualTask());
  content::WebContents* web_contents1 = coordinator->GetActiveWebContents();
  web_contents1->WasShown();
  EXPECT_EQ(content::Visibility::VISIBLE, web_contents1->GetVisibility());

  // Switch to tab1. Previous WebContents is hidden. Current WebContents is
  // visible.
  tab_list->ActivateTab(tab_list->GetTab(1)->GetHandle());
  content::WebContents* web_contents2 = coordinator->GetActiveWebContents();
  EXPECT_EQ(content::Visibility::HIDDEN, web_contents1->GetVisibility());
  EXPECT_EQ(content::Visibility::VISIBLE, web_contents2->GetVisibility());

  // Close the side panel. Both WebContents are hidden.
  coordinator->Close();
  EXPECT_EQ(content::Visibility::HIDDEN, web_contents1->GetVisibility());
  EXPECT_EQ(content::Visibility::HIDDEN, web_contents2->GetVisibility());
}

// This tests the following CUJ:
//  (1) Open a tab and open the Contextual Tasks side panel with an ongoing
//      thread.
//  (2) Share another tab into the side panel using
//      `ShareTabsWithNewThread()`.
//  (3) Because the panel is showing results, a fresh zero-state thread is
//      started instead of attaching the shared tab to the existing thread.
//  (4) With the panel in zero state, sharing an additional tab stages it
//      directly into the existing zero-state task.
IN_PROC_BROWSER_TEST_F(
    ContextualTasksSidePanelCoordinatorInteractiveUiTest,
    ShareTabsWithNewThreadStartsNewThreadWhenShowingResults) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), embedded_test_server()->GetURL("/title2.html"),
      ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), embedded_test_server()->GetURL("/title3.html"),
      ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));

  ContextualTasksService* contextual_tasks_service =
      ContextualTasksServiceFactory::GetForProfile(browser()->GetProfile());
  ContextualTask task1 = contextual_tasks_service->CreateTask();
  contextual_tasks_service->AssociateTabWithTask(
      task1.GetTaskId(),
      sessions::SessionTabHelper::IdForTab(
          TabListInterface::From(browser())->GetTab(0)->GetContents()));
  contextual_tasks_service->UpdateThreadForTask(task1.GetTaskId(),
                                                ThreadType::kAiMode, "thread1",
                                                std::nullopt, "Title 1");

  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();
  CreateCachedWebContentsForTesting(task1.GetTaskId(),
                                    /*is_open=*/true);

  TabListInterface* tab_list = TabListInterface::From(browser());
  tabs::TabHandle tab1_handle = tab_list->GetTab(1)->GetHandle();
  tabs::TabHandle tab2_handle = tab_list->GetTab(2)->GetHandle();

  RunTestSequence(
      Do([&]() {
        coordinator->Show(
            false, omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
      }),
      WaitForShow(kContextualTasksSidePanelWebViewElementId), Do([&]() {
        EXPECT_TRUE(coordinator->IsPanelOpenForContextualTask());
        EXPECT_TRUE(coordinator->IsShowingResults());
        const base::Uuid initial_task_id =
            coordinator->GetCurrentTask()->GetTaskId();
        EXPECT_EQ(initial_task_id, task1.GetTaskId());

        // Sharing Tab 1 when showing results opens a fresh zero-state thread.
        coordinator->ShareTabsWithNewThread({tab1_handle});

        std::optional<ContextualTask> current_task =
            coordinator->GetCurrentTask();
        ASSERT_TRUE(current_task.has_value());
        const base::Uuid new_task_id = current_task->GetTaskId();
        EXPECT_NE(new_task_id, initial_task_id);
        EXPECT_FALSE(coordinator->IsShowingResults());

        // Sharing Tab 2 when already in zero state attaches directly to the
        // current zero-state task rather than starting another new thread.
        coordinator->ShareTabsWithNewThread({tab2_handle});
        EXPECT_EQ(coordinator->GetCurrentTask()->GetTaskId(), new_task_id);
      }));
}

// This tests the following CUJ:
//  (1) Browser has multiple tabs with cached side panel tasks.
//  (2) One cached task has a valid non-empty thread title, while another cached
//      task has a whitespace query and whitespace fallback title.
//  (3) User opens the tab context submenu (`ContextualTasksTabSubMenuModel`) on
//      an eligible tab.
//  (4) Verify only the valid titled thread is listed in the submenu, and the
//      blank/whitespace thread is omitted.
IN_PROC_BROWSER_TEST_F(ContextualTasksSidePanelCoordinatorInteractiveUiTest,
                       TabSubMenuSkipsBlankTitleThreads) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), embedded_test_server()->GetURL("/title2.html"),
      ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));

  ContextualTasksService* contextual_tasks_service =
      ContextualTasksServiceFactory::GetForProfile(browser()->GetProfile());

  // Task 1: Valid thread title.
  ContextualTask task1 = contextual_tasks_service->CreateTask();
  contextual_tasks_service->AssociateTabWithTask(
      task1.GetTaskId(),
      sessions::SessionTabHelper::IdForTab(
          TabListInterface::From(browser())->GetTab(0)->GetContents()));
  contextual_tasks_service->UpdateThreadForTask(task1.GetTaskId(),
                                                ThreadType::kAiMode, "thread1",
                                                std::nullopt, "Valid Thread");
  CreateCachedWebContentsForTesting(task1.GetTaskId(), /*is_open=*/true);

  // Navigate cached `WebContents` for `task1` to an AI Mode URL.
  content::WebContents* task1_wc =
      GetCachedWebContentsForTask(task1.GetTaskId());
  ASSERT_NE(task1_wc, nullptr);
  task1_wc->GetController().LoadURL(
      GURL("https://www.g.ai/search?udm=50&mtid=1"), content::Referrer(),
      ui::PAGE_TRANSITION_AUTO_TOPLEVEL, std::string());
  ASSERT_TRUE(content::WaitForLoadStop(task1_wc));

  // Task 2: Whitespace-only thread query and fallback title.
  ContextualTask task2 = contextual_tasks_service->CreateTask();
  contextual_tasks_service->AssociateTabWithTask(
      task2.GetTaskId(),
      sessions::SessionTabHelper::IdForTab(
          TabListInterface::From(browser())->GetTab(1)->GetContents()));
  contextual_tasks_service->UpdateThreadForTask(
      task2.GetTaskId(), ThreadType::kAiMode, "thread2", std::nullopt, "   ");
  CreateCachedWebContentsForTesting(task2.GetTaskId(), /*is_open=*/false);

  // Navigate cached `WebContents` for `task2` to a URL with whitespace query
  // param `q=+`.
  content::WebContents* task2_wc =
      GetCachedWebContentsForTask(task2.GetTaskId());
  ASSERT_NE(task2_wc, nullptr);
  task2_wc->GetController().LoadURL(
      GURL("https://www.g.ai/search?udm=50&mtid=5&q=+"), content::Referrer(),
      ui::PAGE_TRANSITION_AUTO_TOPLEVEL, std::string());
  ASSERT_TRUE(content::WaitForLoadStop(task2_wc));

  RunTestSequence(Do([&]() {
    // Open the tab context submenu model for Tab 0.
    ContextualTasksTabSubMenuModel submenu(
        browser()->tab_strip_model(),
        browser()->tab_strip_model()->GetTabAtIndex(0)->GetHandle());

    // Submenu must contain:
    //  - Index 0: `CommandAiModeCreateNewThread` ("Start new thread")
    //  - Index 1: Separator
    //  - Index 2: `kMinRecentThreadCommandId` with label "Valid Thread"
    // Total items must be exactly 3. The whitespace thread must be omitted.
    ASSERT_EQ(submenu.GetItemCount(), 3u);
    EXPECT_EQ(submenu.GetCommandIdAt(0),
              TabStripModel::CommandAiModeCreateNewThread);
    EXPECT_EQ(submenu.GetTypeAt(1), ui::MenuModel::TYPE_SEPARATOR);
    EXPECT_EQ(submenu.GetCommandIdAt(2),
              ContextualTasksTabSubMenuModel::kMinRecentThreadCommandId);
    EXPECT_EQ(submenu.GetLabelAt(2), u"Valid Thread");
  }));
}

// Runs `ContextualTasksSidePanelCoordinatorInteractiveUiTest` across all
// `UserVariation`s with the side panel rearchitecture enabled, which gates the
// AI Mode share submenu in the tab context menu.
class ContextualTasksTabSubMenuInteractiveUiTest
    : public ContextualTasksSidePanelCoordinatorInteractiveUiTest,
      public testing::WithParamInterface<UserVariation> {
 public:
  ContextualTasksTabSubMenuInteractiveUiTest() {
    rearchitecture_feature_list_.InitWithFeatures(
        {kContextualTasksRearchitecture,
         kContextualTasksSidePanelRearchitecture},
        {});
  }
  ~ContextualTasksTabSubMenuInteractiveUiTest() override = default;

  UserVariation GetUserVariation() const { return GetParam(); }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    ContextualTasksSidePanelCoordinatorInteractiveUiTest::SetUpCommandLine(
        command_line);
    if (GetUserVariation() == UserVariation::kIncognito) {
      command_line->AppendSwitch(::switches::kIncognito);
    }
  }

  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override {
    ContextualTasksSidePanelCoordinatorInteractiveUiTest::
        SetUpBrowserContextKeyedServices(context);
    IdentityTestEnvironmentProfileAdaptor::
        SetIdentityTestEnvironmentFactoriesOnBrowserContext(context);
  }

  void SetUpOnMainThread() override {
    ContextualTasksSidePanelCoordinatorInteractiveUiTest::SetUpOnMainThread();
    if (GetUserVariation() == UserVariation::kSignedIn) {
      identity_test_env_adaptor_ =
          std::make_unique<IdentityTestEnvironmentProfileAdaptor>(
              browser()->GetProfile());
      identity_test_env_adaptor_->identity_test_env()
          ->MakePrimaryAccountAvailable("user@example.com",
                                        signin::ConsentLevel::kSignin);
    }
  }

  void TearDownOnMainThread() override {
    identity_test_env_adaptor_.reset();
    ContextualTasksSidePanelCoordinatorInteractiveUiTest::
        TearDownOnMainThread();
  }

 private:
  base::test::ScopedFeatureList rearchitecture_feature_list_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_adaptor_;
};

// This tests the following CUJ:
//  (1) User has an AI Mode thread titled "Valid Thread" that was started from
//      Tab 0.
//  (2) User switches to Tab 1, which has no AI Mode thread.
//  (3) User opens the tab context menu on Tab 1 and opens the AI Mode share
//      submenu (`ContextualTasksTabSubMenuModel`).
//  (4) User selects the "Valid Thread" recent thread item.
//  (5) The Contextual Tasks side panel opens showing the existing thread, and
//      Tab 1 is associated with that thread.
//  (6) Tab 1 shows the AI Mode sharing tab alert.
IN_PROC_BROWSER_TEST_P(ContextualTasksTabSubMenuInteractiveUiTest,
                       TabSubMenuShareTabWithExistingThread) {
  SkipIfIncognito("Sharing tabs with AI Mode is disabled in Incognito");

  DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<bool>,
                                      kSharedTabAiModeSharingAlertState);

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), embedded_test_server()->GetURL("/title2.html"),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));

  TabListInterface* tab_list = TabListInterface::From(browser());
  ASSERT_EQ(tab_list->GetActiveIndex(), 1);
  tabs::TabInterface* shared_tab = tab_list->GetTab(1);
  const SessionID shared_tab_id =
      sessions::SessionTabHelper::IdForTab(shared_tab->GetContents());

  // Start an AI Mode thread titled "Valid Thread" from Tab 0.
  ContextualTasksService* contextual_tasks_service =
      ContextualTasksServiceFactory::GetForProfile(browser()->GetProfile());
  ContextualTask existing_task = contextual_tasks_service->CreateTask();
  const base::Uuid existing_task_id = existing_task.GetTaskId();
  contextual_tasks_service->AssociateTabWithTask(
      existing_task_id,
      sessions::SessionTabHelper::IdForTab(tab_list->GetTab(0)->GetContents()));
  contextual_tasks_service->UpdateThreadForTask(existing_task_id,
                                                ThreadType::kAiMode, "thread1",
                                                std::nullopt, "Valid Thread");
  CreateCachedWebContentsForTesting(existing_task_id, /*is_open=*/true);
  content::WebContents* existing_thread_contents =
      GetCachedWebContentsForTask(existing_task_id);
  ASSERT_NE(existing_thread_contents, nullptr);
  existing_thread_contents->GetController().LoadURL(
      GURL("https://www.g.ai/search?udm=50&mtid=1"), content::Referrer(),
      ui::PAGE_TRANSITION_AUTO_TOPLEVEL, std::string());
  ASSERT_TRUE(content::WaitForLoadStop(existing_thread_contents));

  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();
  ASSERT_FALSE(coordinator->IsPanelOpenForContextualTask());
  ASSERT_FALSE(
      contextual_tasks_service->GetContextualTaskForTab(shared_tab_id));

  RunTestSequence(
      Do([&]() {
        // Open the AI Mode share submenu for Tab 1 and select the recent
        // thread.
        ContextualTasksTabSubMenuModel submenu(browser()->tab_strip_model(),
                                               shared_tab->GetHandle());
        ASSERT_EQ(submenu.GetItemCount(), 3u);
        ASSERT_EQ(submenu.GetCommandIdAt(2),
                  ContextualTasksTabSubMenuModel::kMinRecentThreadCommandId);
        EXPECT_EQ(submenu.GetLabelAt(2), u"Valid Thread");
        ASSERT_TRUE(submenu.IsCommandIdEnabled(
            ContextualTasksTabSubMenuModel::kMinRecentThreadCommandId));
        submenu.ExecuteCommand(
            ContextualTasksTabSubMenuModel::kMinRecentThreadCommandId,
            /*event_flags=*/0);
      }),
      WaitForShow(kContextualTasksSidePanelWebViewElementId),
      CheckResult([&]() { return coordinator->GetActiveWebContents(); },
                  existing_thread_contents,
                  "Side panel shows the existing thread's WebContents"),
      Check(
          [&]() {
            std::optional<ContextualTask> task =
                contextual_tasks_service->GetContextualTaskForTab(
                    shared_tab_id);
            return task && task->GetTaskId() == existing_task_id;
          },
          "Tab 1 is associated with the existing thread"),
      PollState(kSharedTabAiModeSharingAlertState,
                [shared_tab]() {
                  return tabs::TabAlertController::From(shared_tab)
                      ->IsAlertActive(tabs::TabAlert::kAiModeSharing);
                }),
      WaitForState(kSharedTabAiModeSharingAlertState, true));
}

INSTANTIATE_TEST_SUITE_P(All,
                         ContextualTasksTabSubMenuInteractiveUiTest,
                         testing::Values(UserVariation::kSignedIn,
                                         UserVariation::kSignedOut,
                                         UserVariation::kIncognito),
                         UserVariationToString);

namespace {

// Forwards tab context menu commands to `TabStripModel`, the same way the tab
// strip's `TabContextMenuController` dispatches a clicked menu item.
class TabContextMenuCommandForwarder : public ui::SimpleMenuModel::Delegate {
 public:
  TabContextMenuCommandForwarder(TabStripModel* tab_strip_model,
                                 tabs::TabHandle context_tab)
      : tab_strip_model_(CHECK_DEREF(tab_strip_model)),
        context_tab_(context_tab) {}
  TabContextMenuCommandForwarder(const TabContextMenuCommandForwarder&) =
      delete;
  TabContextMenuCommandForwarder& operator=(
      const TabContextMenuCommandForwarder&) = delete;
  ~TabContextMenuCommandForwarder() override = default;

  // ui::SimpleMenuModel::Delegate:
  void ExecuteCommand(int command_id, int event_flags) override {
    tab_strip_model_->ExecuteContextMenuCommand(
        context_tab_,
        static_cast<TabStripModel::ContextMenuCommand>(command_id));
  }

 private:
  const raw_ref<TabStripModel> tab_strip_model_;
  const tabs::TabHandle context_tab_;
};

}  // namespace

// This tests the following CUJ:
//  (1) User has an AI Mode thread that was started from Tab 0.
//  (2) User shares Tab 1 with that thread from the tab context menu's AI Mode
//      share submenu.
//  (3) The Contextual Tasks side panel opens with Tab 1 selected, and Tab 1
//      shows the AI Mode sharing tab alert and tab underline.
//  (4) User opens the tab context menu on Tab 1 and clicks the AI Mode
//      unshare item.
//  (5) Tab 1 is no longer selected in the side panel, and no longer shows the
//      AI Mode sharing tab alert or tab underline.
//  (6) The unshare item is no longer offered in Tab 1's tab context menu.
IN_PROC_BROWSER_TEST_P(ContextualTasksTabSubMenuInteractiveUiTest,
                       TabContextMenuUnshareActiveTab) {
  SkipIfIncognito("Sharing tabs with AI Mode is disabled in Incognito");

  DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<bool>,
                                      kSharedTabAiModeSharingAlertState);
  DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<bool>,
                                      kSharedTabSelectedInSidePanelState);
  DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<bool>,
                                      kSharedTabUnderlineState);

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), embedded_test_server()->GetURL("/title2.html"),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));

  TabListInterface* tab_list = TabListInterface::From(browser());
  ASSERT_EQ(tab_list->GetActiveIndex(), 1);
  tabs::TabInterface* shared_tab = tab_list->GetTab(1);
  const tabs::TabHandle shared_tab_handle = shared_tab->GetHandle();
  const SessionID shared_tab_id =
      sessions::SessionTabHelper::IdForTab(shared_tab->GetContents());

  // Start an AI Mode thread from Tab 0.
  ContextualTasksService* contextual_tasks_service =
      ContextualTasksServiceFactory::GetForProfile(browser()->GetProfile());
  ContextualTask existing_task = contextual_tasks_service->CreateTask();
  const base::Uuid existing_task_id = existing_task.GetTaskId();
  contextual_tasks_service->AssociateTabWithTask(
      existing_task_id,
      sessions::SessionTabHelper::IdForTab(tab_list->GetTab(0)->GetContents()));
  contextual_tasks_service->UpdateThreadForTask(existing_task_id,
                                                ThreadType::kAiMode, "thread1",
                                                std::nullopt, "Valid Thread");
  CreateCachedWebContentsForTesting(existing_task_id, /*is_open=*/true);
  content::WebContents* existing_thread_contents =
      GetCachedWebContentsForTask(existing_task_id);
  ASSERT_NE(existing_thread_contents, nullptr);
  existing_thread_contents->GetController().LoadURL(
      GURL("https://www.g.ai/search?udm=50&mtid=1"), content::Referrer(),
      ui::PAGE_TRANSITION_AUTO_TOPLEVEL, std::string());
  ASSERT_TRUE(content::WaitForLoadStop(existing_thread_contents));

  TabStripModel* tab_strip_model = browser()->tab_strip_model();
  ASSERT_FALSE(tab_strip_model->IsContextMenuCommandEnabled(
      shared_tab_handle, TabStripModel::CommandAiModeUnshare));

  TabContextMenuCommandForwarder menu_delegate(tab_strip_model,
                                               shared_tab_handle);

  // Returns whether the side panel thread lists Tab 1 among the selected tabs
  // that its composebox shows.
  auto is_selected_in_side_panel = [existing_thread_contents, shared_tab_id]() {
    auto* user_data = ContextualTasksWebContentsUserData::FromWebContents(
        existing_thread_contents);
    return user_data &&
           std::ranges::any_of(
               user_data->GetSelectedTabs(),
               [shared_tab_id](const contextual_search::TabInfo& tab) {
                 return tab.tab_id == shared_tab_id;
               });
  };

  // Returns whether Tab 1 shows its tab strip underline.
  auto is_tab_underlined = [this, shared_tab_handle]() {
    auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
    views::View* tab_anchor =
        browser_view && browser_view->tab_strip_view()
            ? browser_view->tab_strip_view()->GetTabAnchorView(
                  shared_tab_handle)
            : nullptr;
    auto* underline =
        tab_anchor
            ? views::AsViewClass<glic::TabUnderlineView>(
                  tab_anchor->GetViewByElementId(
                      glic::TabUnderlineView::kGlicTabUnderlineElementId))
            : nullptr;
    return underline && underline->IsShowing();
  };

  RunTestSequence(
      Do([&]() {
        // Share Tab 1 with the existing thread from the AI Mode share submenu.
        ContextualTasksTabSubMenuModel submenu(tab_strip_model,
                                               shared_tab_handle);
        ASSERT_EQ(submenu.GetItemCount(), 3u);
        ASSERT_EQ(submenu.GetCommandIdAt(2),
                  ContextualTasksTabSubMenuModel::kMinRecentThreadCommandId);
        submenu.ExecuteCommand(
            ContextualTasksTabSubMenuModel::kMinRecentThreadCommandId,
            /*event_flags=*/0);
      }),
      WaitForShow(kContextualTasksSidePanelWebViewElementId),
      PollState(kSharedTabAiModeSharingAlertState,
                [shared_tab]() {
                  return tabs::TabAlertController::From(shared_tab)
                      ->IsAlertActive(tabs::TabAlert::kAiModeSharing);
                }),
      PollState(kSharedTabSelectedInSidePanelState, is_selected_in_side_panel),
      PollState(kSharedTabUnderlineState, is_tab_underlined),
      WaitForState(kSharedTabAiModeSharingAlertState, true),
      WaitForState(kSharedTabSelectedInSidePanelState, true),
      WaitForState(kSharedTabUnderlineState, true), Do([&]() {
        // Open the tab context menu on Tab 1 and click the unshare item.
        TabMenuModel menu(&menu_delegate, TabMenuModelDelegate::From(browser()),
                          tab_strip_model, shared_tab_handle);
        std::optional<size_t> unshare_index =
            menu.GetIndexOfCommandId(TabStripModel::CommandAiModeUnshare);
        ASSERT_TRUE(unshare_index.has_value());
        EXPECT_EQ(menu.GetLabelAt(*unshare_index),
                  l10n_util::GetStringUTF16(IDS_TAB_CXMENU_AI_MODE_UNSHARE));
        menu.ActivatedAt(*unshare_index);
      }),
      WaitForState(kSharedTabSelectedInSidePanelState, false),
      WaitForState(kSharedTabAiModeSharingAlertState, false),
      WaitForState(kSharedTabUnderlineState, false),
      CheckResult(
          [&]() {
            TabMenuModel menu(&menu_delegate,
                              TabMenuModelDelegate::From(browser()),
                              tab_strip_model, shared_tab_handle);
            return menu.GetIndexOfCommandId(TabStripModel::CommandAiModeUnshare)
                .has_value();
          },
          false, "Unshare item is no longer offered for Tab 1"));
}

// Regression test for crbug.com/517906613: On a buggy build, trying to show the
// pending dialog during SetWebContents when the view's web_contents() is stale
// would result in a null host crash in the dialog manager.
IN_PROC_BROWSER_TEST_F(ContextualTasksSidePanelCoordinatorInteractiveUiTest,
                       ModalDialogSwitchTabsDoesNotCrash) {
  SetUpTasks();
  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();

  views::Widget* dialog_widget = nullptr;
  std::unique_ptr<views::WidgetDeletionObserver> deletion_observer;

  RunTestSequence(
      Do([&]() {
        // Open the side panel for the active tab (Tab 0).
        coordinator->Show(
            false, omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
      }),
      WaitForShow(kContextualTasksSidePanelWebViewElementId), Do([&]() {
        // Show a modal dialog on the active side panel's WebContents.
        content::WebContents* side_panel_contents =
            coordinator->GetActiveWebContents();
        ASSERT_NE(side_panel_contents, nullptr);

        auto dialog_model = ui::DialogModel::Builder()
                                .SetTitle(u"Test Modal Dialog")
                                .AddOkButton(base::DoNothing())
                                .Build();
        dialog_widget = constrained_window::ShowWebModal(
            std::move(dialog_model), side_panel_contents);
        ASSERT_NE(dialog_widget, nullptr);
        deletion_observer =
            std::make_unique<views::WidgetDeletionObserver>(dialog_widget);

        // Switch to a tab with no associated task to close the side panel.
        // This destroys the side panel view, leaving the WebContents with the
        // pending dialog cached in the coordinator.
        TabListInterface* tab_list = TabListInterface::From(browser());
        tab_list->ActivateTab(tab_list->GetTab(3)->GetHandle());
      }),
      WaitForHide(kContextualTasksSidePanelWebViewElementId), Do([&]() {
        // Switch back to Tab 0. This recreates the side panel view and triggers
        // SetWebContents with the cached WebContents.
        TabListInterface* tab_list = TabListInterface::From(browser());
        tab_list->ActivateTab(tab_list->GetTab(0)->GetHandle());
      }),
      Do([&]() {
        // If we didn't crash, verify the side panel is open again.
        EXPECT_TRUE(coordinator->IsPanelOpenForContextualTask());

        // Cleanup the dialog widget if it's still alive.
        if (deletion_observer && deletion_observer->IsWidgetAlive()) {
          dialog_widget->CloseNow();
        }
      }));
}

DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kElementExistsEvent);
DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kFrameLoadedEvent);
DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kComposeboxFocusedEvent);
DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kHasFinishedTopLevelNavigationEvent);

IN_PROC_BROWSER_TEST_F(ContextualTasksSidePanelCoordinatorInteractiveUiTest,
                       ComposeboxFocusOnBoundsUpdateWhenComposeboxHidden) {
  SetUpTasks();
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();

  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kSidePanelWebContentsId);

  StateChange contextual_tasks_app_exists;
  contextual_tasks_app_exists.type = StateChange::Type::kExists;
  contextual_tasks_app_exists.where = {"contextual-tasks-app"};
  contextual_tasks_app_exists.event = kElementExistsEvent;

  StateChange frame_loaded;
  frame_loaded.type = StateChange::Type::kExistsAndConditionTrue;
  frame_loaded.where = {"contextual-tasks-app"};
  frame_loaded.test_function = "(app) => !app.isFrameLoading";
  frame_loaded.event = kFrameLoadedEvent;

  StateChange composebox_focused;
  composebox_focused.type = StateChange::Type::kExistsAndConditionTrue;
  composebox_focused.where = {"contextual-tasks-app"};
  composebox_focused.test_function =
      "(app) => app.shadowRoot.activeElement && "
      "app.shadowRoot.activeElement.id === 'composebox'";
  composebox_focused.event = kComposeboxFocusedEvent;

  StateChange has_finished_top_level_navigation;
  has_finished_top_level_navigation.type =
      StateChange::Type::kExistsAndConditionTrue;
  has_finished_top_level_navigation.where = {"contextual-tasks-app"};
  has_finished_top_level_navigation.test_function =
      "(app) => app.getHasFinishedTopLevelNavigationForTesting()";
  has_finished_top_level_navigation.event = kHasFinishedTopLevelNavigationEvent;

  RunTestSequence(
      Do([&]() {
        coordinator->Show(
            false, omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
      }),
      WaitForShow(kContextualTasksSidePanelWebViewElementId),
      NameViewRelative(kContextualTasksSidePanelWebViewElementId,
                       "SidePanelContentWebViewName",
                       [](ContextualTasksWebView* web_view) -> views::View* {
                         return web_view->content_web_view();
                       }),
      InstrumentNonTabWebView(kSidePanelWebContentsId,
                              "SidePanelContentWebViewName"),
      FocusWebContents(kSidePanelWebContentsId),
      WaitForStateChange(kSidePanelWebContentsId, contextual_tasks_app_exists),
      Do([&]() {
        content::WebContents* side_panel_contents =
            coordinator->GetActiveWebContents();
        ASSERT_NE(side_panel_contents, nullptr);
        // Use Object.defineProperty to mock the app's state properties. This
        // freezes the values for the duration of the test and prevents
        // asynchronous Mojo callbacks or page-load event handlers from
        // overwriting them in the background, which would cause flakiness.
        EXPECT_TRUE(content::ExecJs(
            side_panel_contents,
            "(() => {"
            "  const app = document.querySelector('contextual-tasks-app');"
            "  Object.defineProperty(app, 'isErrorDialogVisible_', {"
            "    get() { return false; },"
            "    set() {}"
            "  });"
            "  Object.defineProperty(app, 'isAimEligible_', {"
            "    get() { return true; },"
            "    set() {}"
            "  });"
            "  Object.defineProperty(app, 'isZeroState_', {"
            "    get() { return false; },"
            "    set() {}"
            "  });"
            "  Object.defineProperty(app, 'isAiPage_', {"
            "    get() { return true; },"
            "    set() {}"
            "  });"
            "  Object.defineProperty(app, 'enableComposeboxJumpFix_', {"
            "    get() { return true; },"
            "    set() {}"
            "  });"
            "  Object.defineProperty(app, 'isInputHidden_', {"
            "    get() { return false; },"
            "    set() {}"
            "  });"
            "  Object.defineProperty(app, 'enableBasicMode_', {"
            "    get() { return false; },"
            "    set() {}"
            "  });"
            "  Object.defineProperty(app, 'inNlm_', {"
            "    get() { return false; },"
            "    set() {}"
            "  });"
            "  app.forcedComposeboxBounds_ = null;"
            "})()"));
      }),
      WaitForStateChange(kSidePanelWebContentsId,
                         has_finished_top_level_navigation),
      WaitForStateChange(kSidePanelWebContentsId, frame_loaded), Do([&]() {
        content::WebContents* side_panel_contents =
            coordinator->GetActiveWebContents();
        ASSERT_NE(side_panel_contents, nullptr);
        // Isolate jump fix visibility from unrelated initial load CSS gating.
        EXPECT_TRUE(content::ExecJs(
            side_panel_contents,
            "(async () => {"
            "  const app = document.querySelector('contextual-tasks-app');"
            "  app.setIsInitialFrameLoadForTesting(false);"
            "  await app.updateComplete;"
            "})()"));
        EXPECT_EQ(
            true,
            content::EvalJs(
                side_panel_contents,
                "(() => {"
                "  const app = document.querySelector('contextual-tasks-app');"
                "  return app.isComposeboxHidden_();"
                "})()"));
      }),
      FocusWebContents(kSidePanelWebContentsId), Do([&]() {
        content::WebContents* side_panel_contents =
            coordinator->GetActiveWebContents();
        ASSERT_NE(side_panel_contents, nullptr);
        EXPECT_TRUE(content::ExecJs(
            side_panel_contents,
            "(() => {"
            "  const app = document.querySelector('contextual-tasks-app');"
            "  const mockRect = {top: 10, left: 10, width: 200, height: "
            "50, right: 210, bottom: 60};"
            "  app.onInputPlateBoundsUpdateForTesting(mockRect, []);"
            "})()"));
      }),
      WaitForStateChange(kSidePanelWebContentsId, composebox_focused),
      Do([&]() {
        content::WebContents* side_panel_contents =
            coordinator->GetActiveWebContents();
        ASSERT_NE(side_panel_contents, nullptr);
        EXPECT_EQ(
            false,
            content::EvalJs(
                side_panel_contents,
                "(() => {"
                "  const app = document.querySelector('contextual-tasks-app');"
                "  return app.isComposeboxHidden_();"
                "})()"));
      }));
}

class ContextualTasksSignedOutAlignmentInteractiveUiTest
    : public ContextualTasksInteractiveTestBase {
 public:
  ContextualTasksSignedOutAlignmentInteractiveUiTest() = default;
  ~ContextualTasksSignedOutAlignmentInteractiveUiTest() override = default;

  void SetUpFeatureList() override {
    std::vector<base::test::FeatureRefAndParams> enabled_features =
        GetDefaultEnabledFeatures();
    std::vector<base::test::FeatureRef> disabled_features =
        GetDefaultDisabledFeatures();
    disabled_features.push_back(kContextualTasksForceEntryPointEligibility);
    disabled_features.push_back(kEnableContextualTasksPinButtonInToolbar);
    // Pinning V2 depends on the pin button, and the test starts from a
    // left-aligned side panel.
    disabled_features.push_back(kContextualTasksPinningV2);
    disabled_features.push_back(kContextualTasksSidePanelDefaultRight);
    feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                disabled_features);
  }

  std::unique_ptr<KeyedService> BuildMockContextualTasksUiServiceInstance(
      content::BrowserContext* context) override {
    Profile* profile = Profile::FromBrowserContext(context);
    return std::make_unique<TestContextualTasksUiService>(
        profile, ContextualTasksServiceFactory::GetForProfile(profile),
        AimEligibilityServiceFactory::GetForProfile(profile),
        IdentityManagerFactory::GetForProfile(profile),
        /*is_signed_in=*/false);
  }
};

IN_PROC_BROWSER_TEST_F(ContextualTasksSignedOutAlignmentInteractiveUiTest,
                       SignedOutUserCanChangeSidePanelAlignmentInSettings) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kSettingsTabId);
  const WebContentsInteractionTestUtil::DeepQuery
      kContextualTasksAlignmentSelect = {
          "settings-ui",
          "settings-main",
          "settings-appearance-page-index",
          "settings-appearance-page",
          "settings-dropdown-menu[data-entry-id=\"kContextualTasks\"]",
          "select#dropdownMenu"};

  Profile* profile = browser()->GetProfile();
  ASSERT_FALSE(EntryPointEligibilityManager::IsPinningEligible(profile));
  auto* eligibility_manager =
      ContextualTasksEligibilityManager::GetForProfile(profile);
  ASSERT_TRUE(eligibility_manager &&
              eligibility_manager->IsSidePanelAvailable());

  actions::ActionItem* root_action_item =
      BrowserActions::From(browser())->root_action_item();
  actions::ActionItem* contextual_tasks_action =
      actions::ActionManager::Get().FindAction(
          kActionSidePanelShowContextualTasks, root_action_item);
  ASSERT_NE(contextual_tasks_action, nullptr);
  EXPECT_FALSE(contextual_tasks_action->GetVisible());

  SidePanel* side_panel =
      BrowserView::GetBrowserViewForBrowser(browser())->side_panel();
  side_panel->UpdateHorizontalAlignment(
      SidePanelEntryKey(SidePanelEntryId::kContextualTasks));
  EXPECT_EQ(side_panel->horizontal_alignment(),
            SidePanel::HorizontalAlignment::kLeft);

  RunTestSequence(
      InstrumentTab(kSettingsTabId),
      NavigateWebContents(kSettingsTabId, GURL("chrome://settings/appearance")),
      WaitForJsResultAt(kSettingsTabId, kContextualTasksAlignmentSelect,
                        "el => !!el"),
      ScrollIntoView(kSettingsTabId, kContextualTasksAlignmentSelect),
      WaitForElementVisible(kSettingsTabId, kContextualTasksAlignmentSelect),
      CheckJsResultAt(kSettingsTabId, kContextualTasksAlignmentSelect,
                      "el => el.value", "false"),
      ExecuteJsAt(kSettingsTabId, kContextualTasksAlignmentSelect,
                  "el => { el.value = 'true'; el.dispatchEvent(new "
                  "Event('change')); }"),
      CheckResult(
          [&]() {
            const base::DictValue& overrides = profile->GetPrefs()->GetDict(
                prefs::kSidePanelAlignmentOverrides);
            return overrides
                .FindBool(SidePanelEntryIdToString(
                    SidePanelEntryId::kContextualTasks))
                .value_or(false);
          },
          true),
      Do([&]() {
        side_panel->UpdateHorizontalAlignment(
            SidePanelEntryKey(SidePanelEntryId::kContextualTasks));
        EXPECT_EQ(side_panel->horizontal_alignment(),
                  SidePanel::HorizontalAlignment::kRight);
      }));
}

class ContextualTasksSignedOutPinnedButtonInteractiveUiTest
    : public ContextualTasksSignedOutAlignmentInteractiveUiTest {
 public:
  void SetUpFeatureList() override {
    std::vector<base::test::FeatureRefAndParams> enabled_features =
        GetDefaultEnabledFeatures();
    enabled_features.push_back({kEnableContextualTasksPinButtonInToolbar, {}});
    std::vector<base::test::FeatureRef> disabled_features =
        GetDefaultDisabledFeatures();
    disabled_features.push_back(kContextualTasksForceEntryPointEligibility);
    feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                disabled_features);
  }
};

IN_PROC_BROWSER_TEST_F(
    ContextualTasksSignedOutPinnedButtonInteractiveUiTest,
    SignedOutOpenInZeroState_DoesNotRedirectAndShowsToolbar) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kSidePanelWebContentsId);
  const WebContentsInteractionTestUtil::DeepQuery kTopToolbarQuery = {
      "contextual-tasks-app", "top-toolbar#toolbar"};

  Profile* profile = browser()->GetProfile();
  EXPECT_TRUE(EntryPointEligibilityManager::IsPinningEligible(profile));

  auto* coordinator = ContextualTasksPanelController::From(browser());
  ASSERT_NE(coordinator, nullptr);
  RunTestSequence(
      Do([&]() { coordinator->OpenInZeroState(); }),
      WaitForShow(kContextualTasksSidePanelWebViewElementId),
      NameViewRelative(kContextualTasksSidePanelWebViewElementId,
                       "SidePanelContentWebViewName",
                       [](ContextualTasksWebView* web_view) -> views::View* {
                         return web_view->content_web_view();
                       }),
      InstrumentNonTabWebView(kSidePanelWebContentsId,
                              "SidePanelContentWebViewName"),
      WaitForJsResultAt(kSidePanelWebContentsId, kTopToolbarQuery,
                        "el => !!el"),
      Do([&]() {
        content::WebContents* side_panel_contents =
            coordinator->GetActiveWebContents();
        ASSERT_NE(side_panel_contents, nullptr);
        EXPECT_TRUE(ContextualTasksUiService::IsContextualTasksUrl(
            side_panel_contents->GetLastCommittedURL()));
      }));
}

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
template <typename ParamType>
class ContextualTasksExtensionsInteractiveUiTestBase
    : public ContextualTasksInteractiveTestBaseT<ParamType> {
 public:
  ContextualTasksExtensionsInteractiveUiTestBase() = default;
  ~ContextualTasksExtensionsInteractiveUiTestBase() override = default;

  virtual bool IsAccessControlMenuEnabled() const { return true; }

  void SetUpFeatureList() override {
    auto enabled = this->GetDefaultEnabledFeatures();
    enabled.push_back({kContextualTasksRearchitecture, {}});
    enabled.push_back({kContextualTasksSidePanelRearchitecture, {}});
    std::vector<base::test::FeatureRef> disabled =
        this->GetDefaultDisabledFeatures();
    std::erase(disabled, kContextualTasksRearchitecture);
    std::erase(disabled, kContextualTasksSidePanelRearchitecture);
    if (IsAccessControlMenuEnabled()) {
      enabled.push_back(
          {extensions_features::kExtensionsMenuAccessControl, {}});
      std::erase(disabled, extensions_features::kExtensionsMenuAccessControl);
    } else {
      disabled.push_back(extensions_features::kExtensionsMenuAccessControl);
    }
    this->feature_list_.InitWithFeaturesAndParameters(enabled, disabled);
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    ContextualTasksInteractiveTestBaseT<ParamType>::SetUpCommandLine(
        command_line);
    command_line->AppendSwitch(
        views::switches::kDisableInputEventActivationProtectionForTesting);
  }

  void SetUpOnMainThread() override {
    ContextualTasksInteractiveTestBaseT<ParamType>::SetUpOnMainThread();
    SidePanelUI::From(this->browser())->DisableAnimationsForTesting();
  }

  const extensions::Extension* LoadExtensionWithContentScript() {
    auto dir = std::make_unique<extensions::TestExtensionDir>();
    constexpr char kManifest[] = R"({
      "name": "Side Panel Reload Test Extension",
      "version": "1.0",
      "manifest_version": 3,
      "host_permissions": ["<all_urls>"],
      "content_scripts": [{
        "matches": ["<all_urls>"],
        "js": ["script.js"],
        "run_at": "document_end"
      }]
    })";
    dir->WriteManifest(kManifest);
    dir->WriteFile(FILE_PATH_LITERAL("script.js"), "console.log('injected');");
    extensions::ChromeTestExtensionLoader loader(this->browser()->GetProfile());
    loader.set_allow_incognito_access(true);
    loader.set_grant_permissions(true);
    scoped_refptr<const extensions::Extension> extension =
        loader.LoadExtension(dir->UnpackedPath());
    test_extension_dirs_.push_back(std::move(dir));
    return extension.get();
  }

 private:
  std::vector<std::unique_ptr<extensions::TestExtensionDir>>
      test_extension_dirs_;
};

class ContextualTasksExtensionsInteractiveUiTest
    : public ContextualTasksExtensionsInteractiveUiTestBase<UserVariation> {};

// This tests the following CUJ:
//  (1) User installs an extension with content scripts and opens a Google
//      Search tab.
//  (2) User opens the Lens Overlay from the app menu and submits a query in
//      the overlay searchbox to open the Contextual Tasks side panel.
//  (3) User clicks the Super G button in the Contextual Tasks side panel
//      toolbar to open the Page Info bubble, then clicks the "Extensions"
//      button to open the side panel extensions menu.
//  (4) User toggles off the extension's site access in the side panel
//      extensions menu.
//  (5) The reload page dialog bubble pops up anchored in the Contextual Tasks
//      side panel (with TOP_LEFT arrow alignment), rather than on the main
//      browser toolbar.
//  (6) User clicks the Reload button in the dialog, reloading the Contextual
//      Tasks side panel WebContents without reloading the active browser tab.
IN_PROC_BROWSER_TEST_P(ContextualTasksExtensionsInteractiveUiTest,
                       ReloadPageDialogAnchoredToSidePanelAndReloadsPanel) {
  ASSERT_TRUE(LoadExtensionWithContentScript());

  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kPrimaryTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOverlayId);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kSidePanelToolbarWebContentsId);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kSidePanelContentWebContentsId);
  DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kSidePanelContentLoadedEvent);

  constexpr char kExtensionSiteAccessToggle[] = "extension_site_access_toggle";
  const GURL kMainTabUrl("https://www.google.com/search?q=main_tab");
  const GURL kSidePanelQueryUrl(
      "https://www.google.com/search?q=first+query&udm=50");

  const DeepQuery kPathToOverlaySearchboxInput{
      "lens-overlay-app",
      "cr-lens-searchbox",
      "cr-searchbox-input",
      "input",
  };
  const DeepQuery kPathToSuperGButton{
      "contextual-tasks-toolbar-app",
      "#toolbar",
      ".top-toolbar-logo-button",
  };

  StateChange side_panel_content_loaded;
  side_panel_content_loaded.type = StateChange::Type::kExistsAndConditionTrue;
  side_panel_content_loaded.where = {"body"};
  side_panel_content_loaded.test_function =
      "() => window.location.href.includes('udm=50') && "
      "document.readyState === 'complete'";
  side_panel_content_loaded.event = kSidePanelContentLoadedEvent;

  RunTestSequence(
      InstrumentTab(kPrimaryTab), NavigateWebContents(kPrimaryTab, kMainTabUrl),
      WaitForWebContentsPainted(kPrimaryTab),

      // Open the 3-dot App Menu and select the Lens Overlay option.
      PressButton(kToolbarAppMenuButtonElementId),
      WaitForShow(AppMenuModel::kShowLensOverlay),
      ScrollIntoView(AppMenuModel::kShowLensOverlay),
      SelectMenuItem(AppMenuModel::kShowLensOverlay),

      // Wait for the Lens Overlay to load and submit a query to open the
      // Contextual Tasks side panel.
      InAnyContext(
          InstrumentNonTabWebView(kOverlayId,
                                  LensOverlayController::kOverlayId),
          WaitForWebContentsReady(
              kOverlayId, GURL(chrome::kChromeUILensOverlayUntrustedURL))),
      InSameContext(
          WaitForShow(LensOverlayController::kOverlayId), Do([&]() {
            content::WebContents* web_contents =
                browser()->tab_strip_model()->GetActiveWebContents();
            auto* lens_controller =
                LensSearchController::FromTabWebContents(web_contents);
            auto* query_router = static_cast<lens::FakeLensQueryFlowRouter*>(
                lens_controller->query_router());
            CHECK(query_router);
            auto* session_handle = static_cast<
                contextual_search::MockContextualSearchSessionHandle*>(
                query_router->GetContextualSearchSessionHandle());
            CHECK(session_handle);
            ON_CALL(*session_handle,
                    CreateSearchUrl(::testing::_, ::testing::_))
                .WillByDefault(::testing::WithArg<1>(
                    [kSidePanelQueryUrl](
                        base::OnceCallback<void(GURL)> callback) {
                      std::move(callback).Run(kSidePanelQueryUrl);
                    }));
          }),
          EnsurePresent(kOverlayId, kPathToOverlaySearchboxInput),
          FocusWebContents(kOverlayId),
          ExecuteJsAt(kOverlayId, kPathToOverlaySearchboxInput,
                      "(el) => { el.focus(); }",
                      ExecuteJsMode::kWaitForCompletion),
          ExecuteJsAt(
              kOverlayId, kPathToOverlaySearchboxInput,
              "(el) => { el.value = 'first query'; el.dispatchEvent(new "
              "Event('input', { bubbles: true })); el.dispatchEvent(new "
              "Event('change', { bubbles: true })); }",
              ExecuteJsMode::kWaitForCompletion),
          ExecuteJsAt(kOverlayId, kPathToOverlaySearchboxInput,
                      "(el) => { el.dispatchEvent(new KeyboardEvent('keydown', "
                      "{ key: 'Enter', bubbles: true, cancelable: true, "
                      "composed: true })); }",
                      ExecuteJsMode::kFireAndForget)),

      // Wait for the Contextual Tasks side panel to show and instrument both
      // its toolbar and content WebViews.
      WaitForShow(kContextualTasksSidePanelWebViewElementId),
      WithView(kContextualTasksSidePanelWebViewElementId,
               [](views::View* view) {
                 view->GetWidget()->LayoutRootViewIfNecessary();
               }),
      NameViewRelative(kContextualTasksSidePanelWebViewElementId,
                       "SidePanelToolbarWebViewName",
                       [](ContextualTasksWebView* web_view) -> views::View* {
                         return web_view->toolbar_web_view();
                       }),
      InstrumentNonTabWebView(kSidePanelToolbarWebContentsId,
                              "SidePanelToolbarWebViewName"),
      NameViewRelative(kContextualTasksSidePanelWebViewElementId,
                       "SidePanelContentWebViewName",
                       [](ContextualTasksWebView* web_view) -> views::View* {
                         return web_view->content_web_view();
                       }),
      InstrumentNonTabWebView(kSidePanelContentWebContentsId,
                              "SidePanelContentWebViewName"),

      // Wait for the side panel content WebContents to finish loading and set
      // markers on both the main tab and the side panel content.
      WaitForStateChange(kSidePanelContentWebContentsId,
                         side_panel_content_loaded),
      ExecuteJs(kPrimaryTab, "() => { window.mainTabMarker = 'alive'; }"),
      ExecuteJs(kSidePanelContentWebContentsId,
                "() => { window.sidePanelMarker = 'before_reload'; }"),

      // Click the Super G button in the side panel toolbar to open Page Info,
      // then click "Extensions" to open the side panel extensions menu.
      InAnyContext(WaitForShow(kContextualTasksSuperGButtonElementId)),
      WaitForElementVisible(kSidePanelToolbarWebContentsId,
                            kPathToSuperGButton),
      ClickElement(kSidePanelToolbarWebContentsId, kPathToSuperGButton),
      WaitForShow(PageInfoMainView::kSeeExtensionsButtonElementId),
      PressButton(PageInfoMainView::kSeeExtensionsButtonElementId),

      // Toggle off the extension's site access in the side panel extensions
      // menu.
      WaitForShow(kExtensionsMenuMainPageElementId),
      WaitForShow(kExtensionsMenuEntryViewElementId),
      NameDescendantViewByType<views::ToggleButton>(
          kExtensionsMenuEntryViewElementId, kExtensionSiteAccessToggle),
      PressButton(kExtensionSiteAccessToggle),

      // The extensions menu closes and the reload page dialog pops up anchored
      // in the side panel (TOP_LEFT arrow alignment), rather than on the main
      // browser toolbar.
      WaitForHide(kExtensionsMenuMainPageElementId),
      WaitForShow(extensions::kReloadPageDialogOkButtonElementId),
      CheckView(extensions::kReloadPageDialogOkButtonElementId,
                [](views::View* view) {
                  return view->GetWidget()
                             ->widget_delegate()
                             ->AsBubbleDialogDelegate()
                             ->arrow() == views::BubbleBorder::TOP_LEFT;
                }),
      Check([&]() {
        content::WebContents* side_panel_contents =
            ContextualTasksPanelController::From(browser())
                ->GetActiveWebContents();
        return side_panel_contents &&
               extensions::TabHelper::FromWebContents(side_panel_contents)
                   ->IsReloadRequired();
      }),

      // Click the Reload button in the dialog and verify that the side panel
      // WebContents reloads while the active tab does not.
      PressButton(extensions::kReloadPageDialogOkButtonElementId),
      WaitForHide(extensions::kReloadPageDialogOkButtonElementId),
      WaitForWebContentsNavigation(kSidePanelContentWebContentsId),
      WaitForStateChange(kSidePanelContentWebContentsId,
                         side_panel_content_loaded),
      CheckJsResult(kSidePanelContentWebContentsId,
                    "() => window.sidePanelMarker === undefined"),
      CheckJsResult(kPrimaryTab, "() => window.mainTabMarker === 'alive'"),
      Check([&]() {
        content::WebContents* side_panel_contents =
            ContextualTasksPanelController::From(browser())
                ->GetActiveWebContents();
        return side_panel_contents &&
               !extensions::TabHelper::FromWebContents(side_panel_contents)
                    ->IsReloadRequired();
      }));
}

INSTANTIATE_TEST_SUITE_P(All,
                         ContextualTasksExtensionsInteractiveUiTest,
                         testing::Values(UserVariation::kSignedIn,
                                         UserVariation::kSignedOut,
                                         UserVariation::kIncognito),
                         UserVariationToString);

class ContextualTasksExtensionsBackButtonInteractiveUiTest
    : public ContextualTasksExtensionsInteractiveUiTestBase<bool> {
 public:
  bool IsAccessControlMenuEnabled() const override { return GetParam(); }
};

IN_PROC_BROWSER_TEST_P(ContextualTasksExtensionsBackButtonInteractiveUiTest,
                       ExtensionsMenuBackButtonReopensPageInfo) {
  ASSERT_TRUE(LoadExtensionWithContentScript());
  ContextualTasksPanelController* controller =
      ContextualTasksPanelController::From(browser());
  const ui::ElementIdentifier back_button_id =
      IsAccessControlMenuEnabled()
          ? ExtensionsMenuMainPageView::kBackButtonElementId
          : ExtensionsMenuView::kBackButtonElementId;

  RunTestSequence(
      Do([controller]() {
        controller->Show(
            /*transition_from_tab=*/false,
            omnibox::ChromeAimEntryPoint::
                DESKTOP_CHROME_COBROWSE_TOOLBAR_BUTTON);
      }),
      WaitForShow(kContextualTasksSidePanelWebViewElementId),
      InAnyContext(WaitForShow(kContextualTasksSuperGButtonElementId)),
      Do([controller]() {
        controller->ShowPageInfoBubble(/*is_pointer_interaction=*/false);
      }),
      WaitForShow(PageInfoMainView::kSeeExtensionsButtonElementId),
      PressButton(PageInfoMainView::kSeeExtensionsButtonElementId),
      WaitForShow(back_button_id), PressButton(back_button_id),
      WaitForHide(back_button_id),
      WaitForShow(PageInfoMainView::kSeeExtensionsButtonElementId),
      PressButton(PageInfoMainView::kSeeExtensionsButtonElementId),
      WaitForShow(back_button_id));
}

INSTANTIATE_TEST_SUITE_P(All,
                         ContextualTasksExtensionsBackButtonInteractiveUiTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "AccessControlMenu"
                                             : "LegacyMenu";
                         });
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

class ContextualTasksOnboardingBubbleInteractiveUiTest
    : public ContextualTasksSidePanelCoordinatorInteractiveUiTest {
 public:
  ContextualTasksOnboardingBubbleInteractiveUiTest() {
    onboarding_feature_list_.InitWithFeatures(
        /*enabled_features=*/{kContextualTasks, kContextualTasksContext,
                              kContextualTasksRearchitecture,
                              kContextualTasksSidePanelRearchitecture,
                              kContextualTasksShowOnboardingTooltip,
                              omnibox::kWebUIOmniboxAskGAboutThisPage},
        /*disabled_features=*/{});
  }

  ~ContextualTasksOnboardingBubbleInteractiveUiTest() override = default;

  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override {
    ContextualTasksSidePanelCoordinatorInteractiveUiTest::
        SetUpBrowserContextKeyedServices(context);
    AimEligibilityServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
          Profile* profile = Profile::FromBrowserContext(context);
          return std::make_unique<testing::NiceMock<MockAimEligibilityService>>(
              CHECK_DEREF(profile->GetPrefs()),
              /*template_url_service=*/nullptr,
              /*url_loader_factory=*/nullptr,
              IdentityManagerFactory::GetForProfile(profile));
        }));
  }

  void ShowFaviconsElement() {
    ui::ElementContext context = BrowserElements::From(browser())->GetContext();
    views::Widget* browser_widget =
        BrowserView::GetBrowserViewForBrowser(browser())->GetWidget();
    test_element_ = std::make_unique<ui::test::TestElement>(
        kContextualTasksFaviconsElementId, context);
    test_element_->SetNativeView(browser_widget->GetNativeView());
    test_element_->SetScreenBounds(gfx::Rect(100, 100, 50, 50));
    test_element_->Show();
  }

  // Moves the favicons element on screen without notifying that its bounds
  // changed, as happens when the side panel hosting it moves.
  void MoveFaviconsElementWithoutNotifying(const gfx::Rect& screen_bounds) {
    test_element_->SetScreenBounds(screen_bounds);
  }

  void AddAutomaticActiveTabToPanelSession() {
    auto* session_handle =
        GetCoordinator()->GetContextualSearchSessionHandleForPanel();
    ASSERT_NE(session_handle, nullptr);
    session_handle->AddPendingDelayedTab(SessionID::FromSerializedValue(1),
                                         GURL("https://example.com"),
                                         "Example");
  }

  void TearDownOnMainThread() override {
    test_element_.reset();
    ContextualTasksSidePanelCoordinatorInteractiveUiTest::
        TearDownOnMainThread();
  }

 private:
  base::test::ScopedFeatureList onboarding_feature_list_;
  std::unique_ptr<ui::test::TestElement> test_element_;
};

// This tests the following CUJ:
//  (1) User opens the Contextual Tasks side panel from the toolbar button.
//  (2) Tab favicons appear without an auto-suggested active tab, and the
//      onboarding bubble remains hidden until an auto-suggested active tab is
//      added.
//  (3) User clicks Got it, dismissing the bubble and incrementing the pref.
IN_PROC_BROWSER_TEST_F(
    ContextualTasksOnboardingBubbleInteractiveUiTest,
    ShowsOnboardingBubbleAnchoredToFaviconsAndDismissesOnGotIt) {
  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();

  RunTestSequence(
      Do([coordinator]() {
        coordinator->Show(
            /*transition_from_tab=*/false,
            omnibox::ChromeAimEntryPoint::
                DESKTOP_CHROME_COBROWSE_TOOLBAR_BUTTON);
      }),
      WaitForShow(kContextualTasksSidePanelWebViewElementId),
      Do([this]() { ShowFaviconsElement(); }),
      CheckResult(
          [coordinator]() {
            return coordinator->onboarding_controller_for_testing()
                ->IsBubbleShowing();
          },
          false),
      Do([this]() { AddAutomaticActiveTabToPanelSession(); }),
      WaitForShow(ContextualTasksOnboardingBubbleView::kBubbleElementId),
      CheckResult(
          [coordinator]() {
            return coordinator->onboarding_controller_for_testing()
                ->IsBubbleShowing();
          },
          true),
      CheckResult(
          [coordinator]() {
            return coordinator->onboarding_controller_for_testing()
                ->active_variant_for_testing();
          },
          ContextualTasksOnboardingBubbleView::Variant::kOnboarding),
      PressButton(ContextualTasksOnboardingBubbleView::kAcceptButtonElementId),
      WaitForHide(ContextualTasksOnboardingBubbleView::kBubbleElementId),
      CheckResult(
          [this]() {
            return browser()->GetProfile()->GetPrefs()->GetInteger(
                kContextualTasksOnboardingTooltipDismissedCount);
          },
          1));
}

// This tests the following CUJ:
//  (1) User opens the Contextual Tasks side panel via the omnibox Ask Google
//      action and tab favicons appear, showing the Ask Google privacy notice.
//  (2) User clicks the Learn more link in the bubble, opening the help tab in
//      a detached foreground tab (hiding the side panel and bubble) without
//      incrementing the dismissed count pref.
//  (3) User switches back to the original tab, restoring the panel and bubble,
//      and clicks Got it, dismissing the bubble and incrementing the Ask
//      Google pref.
IN_PROC_BROWSER_TEST_F(
    ContextualTasksOnboardingBubbleInteractiveUiTest,
    ShowsAskGoogleBubbleForOmniboxActionAndLearnMoreOpensHelpTab) {
  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();

  RunTestSequence(
      Do([coordinator]() {
        coordinator->Show(
            /*transition_from_tab=*/false,
            omnibox::ChromeAimEntryPoint::
                DESKTOP_CHROME_COBROWSE_OMNIBOX_ACTION);
      }),
      WaitForShow(kContextualTasksSidePanelWebViewElementId),
      Do([this]() { ShowFaviconsElement(); }),
      WaitForShow(ContextualTasksOnboardingBubbleView::kBubbleElementId),
      CheckResult(
          [coordinator]() {
            return coordinator->onboarding_controller_for_testing()
                ->IsBubbleShowing();
          },
          true),
      CheckResult(
          [coordinator]() {
            return coordinator->onboarding_controller_for_testing()
                ->active_variant_for_testing();
          },
          ContextualTasksOnboardingBubbleView::Variant::kAskGoogle),
      WithElement(ContextualTasksOnboardingBubbleView::kBodyElementId,
                  [](ui::TrackedElement* el) {
                    auto* tracked_views = el->AsA<views::TrackedElementViews>();
                    ASSERT_NE(tracked_views, nullptr);
                    auto* label = views::AsViewClass<views::StyledLabel>(
                        tracked_views->view());
                    ASSERT_NE(label, nullptr);
                    label->ClickFirstLinkForTesting();
                  })
          .SetMustRemainVisible(false),
      WaitForHide(ContextualTasksOnboardingBubbleView::kBubbleElementId),
      CheckResult(
          [this]() {
            return browser()
                ->tab_strip_model()
                ->GetActiveWebContents()
                ->GetVisibleURL();
          },
          GURL(GetContextualTasksTabHelpUrl())),
      CheckResult(
          [coordinator]() {
            return coordinator->IsPanelOpenForContextualTask();
          },
          false),
      CheckResult(
          [this]() {
            return browser()->GetProfile()->GetPrefs()->GetInteger(
                kContextualTasksAskGTooltipDismissedCount);
          },
          0),
      Do([this]() { browser()->tab_strip_model()->ActivateTabAt(0); }),
      WaitForShow(kContextualTasksSidePanelWebViewElementId),
      WaitForShow(ContextualTasksOnboardingBubbleView::kBubbleElementId),
      PressButton(ContextualTasksOnboardingBubbleView::kAcceptButtonElementId),
      WaitForHide(ContextualTasksOnboardingBubbleView::kBubbleElementId),
      CheckResult(
          [this]() {
            return browser()->GetProfile()->GetPrefs()->GetInteger(
                kContextualTasksAskGTooltipDismissedCount);
          },
          1));
}

// This tests the following CUJ:
//  (1) User opens the Contextual Tasks side panel and the onboarding bubble
//      appears anchored to the tab favicons element.
//  (2) User closes the Contextual Tasks side panel, automatically closing the
//      onboarding bubble.
IN_PROC_BROWSER_TEST_F(ContextualTasksOnboardingBubbleInteractiveUiTest,
                       ClosesOnboardingBubbleWhenSidePanelCloses) {
  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();

  RunTestSequence(
      Do([coordinator]() {
        coordinator->Show(
            /*transition_from_tab=*/false,
            omnibox::ChromeAimEntryPoint::
                DESKTOP_CHROME_COBROWSE_TOOLBAR_BUTTON);
      }),
      WaitForShow(kContextualTasksSidePanelWebViewElementId), Do([this]() {
        AddAutomaticActiveTabToPanelSession();
        ShowFaviconsElement();
      }),
      WaitForShow(ContextualTasksOnboardingBubbleView::kBubbleElementId),
      CheckResult(
          [coordinator]() {
            return coordinator->onboarding_controller_for_testing()
                ->IsBubbleShowing();
          },
          true),
      Do([coordinator]() { coordinator->Close(); }),
      WaitForHide(ContextualTasksOnboardingBubbleView::kBubbleElementId),
      CheckResult(
          [coordinator]() {
            return coordinator->onboarding_controller_for_testing()
                ->IsBubbleShowing();
          },
          false));
}

// This tests the following CUJ:
//  (1) User opens the Contextual Tasks side panel and the onboarding bubble
//      appears anchored to the tab favicons element.
//  (2) The side panel changes bounds without an animation, moving the tab
//      favicons element on screen.
//  (3) The onboarding bubble follows the tab favicons element.
IN_PROC_BROWSER_TEST_F(
    ContextualTasksOnboardingBubbleInteractiveUiTest,
    RepositionsOnboardingBubbleWhenSidePanelBoundsChangeWithoutAnimation) {
  DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<bool>,
                                      kBubbleRepositionedState);

  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();
  gfx::Rect initial_bubble_bounds;

  RunTestSequence(
      Do([coordinator]() {
        coordinator->Show(
            /*transition_from_tab=*/false,
            omnibox::ChromeAimEntryPoint::
                DESKTOP_CHROME_COBROWSE_TOOLBAR_BUTTON);
      }),
      WaitForShow(kContextualTasksSidePanelWebViewElementId), Do([this]() {
        AddAutomaticActiveTabToPanelSession();
        ShowFaviconsElement();
      }),
      WaitForShow(ContextualTasksOnboardingBubbleView::kBubbleElementId),
      Do([this, coordinator, &initial_bubble_bounds]() {
        initial_bubble_bounds = coordinator->onboarding_controller_for_testing()
                                    ->bubble_widget_for_testing()
                                    ->GetWindowBoundsInScreen();
        MoveFaviconsElementWithoutNotifying(gfx::Rect(220, 180, 50, 50));
        SidePanel* side_panel =
            BrowserView::GetBrowserViewForBrowser(browser())->side_panel();
        side_panel->SetPanelWidth(side_panel->width() + 50);
      }),
      PollState(kBubbleRepositionedState,
                [coordinator, &initial_bubble_bounds]() {
                  views::Widget* bubble_widget =
                      coordinator->onboarding_controller_for_testing()
                          ->bubble_widget_for_testing();
                  return bubble_widget &&
                         bubble_widget->GetWindowBoundsInScreen() !=
                             initial_bubble_bounds;
                }),
      WaitForState(kBubbleRepositionedState, true));
}

// Runs `ContextualTasksOnboardingBubbleInteractiveUiTest` across all
// `UserVariation`s.
class ContextualTasksOnboardingBubbleUserVariationInteractiveUiTest
    : public ContextualTasksOnboardingBubbleInteractiveUiTest,
      public testing::WithParamInterface<UserVariation> {
 public:
  ContextualTasksOnboardingBubbleUserVariationInteractiveUiTest() {
    // Allow two session impressions so the test cannot flake on slow bots if
    // the 3s impression timer fires before clicking Learn more and the bubble
    // is re-shown upon returning to the original tab.
    impression_cap_feature_list_.InitAndEnableFeatureWithParameters(
        kContextualTasksShowOnboardingTooltip,
        {{"ContextualTasksShowOnboardingTooltipSessionImpressionCap", "2"}});
  }
  ~ContextualTasksOnboardingBubbleUserVariationInteractiveUiTest() override =
      default;

  UserVariation GetUserVariation() const { return GetParam(); }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    ContextualTasksOnboardingBubbleInteractiveUiTest::SetUpCommandLine(
        command_line);
    if (GetUserVariation() == UserVariation::kIncognito) {
      command_line->AppendSwitch(::switches::kIncognito);
    }
  }

  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override {
    ContextualTasksOnboardingBubbleInteractiveUiTest::
        SetUpBrowserContextKeyedServices(context);
    IdentityTestEnvironmentProfileAdaptor::
        SetIdentityTestEnvironmentFactoriesOnBrowserContext(context);
  }

  void SetUpOnMainThread() override {
    ContextualTasksOnboardingBubbleInteractiveUiTest::SetUpOnMainThread();
    if (GetUserVariation() == UserVariation::kSignedIn) {
      identity_test_env_adaptor_ =
          std::make_unique<IdentityTestEnvironmentProfileAdaptor>(
              browser()->GetProfile());
      identity_test_env_adaptor_->identity_test_env()
          ->MakePrimaryAccountAvailable("user@example.com",
                                        signin::ConsentLevel::kSignin);
    }
  }

  void TearDownOnMainThread() override {
    identity_test_env_adaptor_.reset();
    ContextualTasksOnboardingBubbleInteractiveUiTest::TearDownOnMainThread();
  }

 private:
  base::test::ScopedFeatureList impression_cap_feature_list_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_adaptor_;
};

// This tests the following CUJ:
//  (1) User opens the Contextual Tasks side panel from the toolbar button.
//  (2) Tab favicons appear with an auto-suggested active tab, showing the
//      onboarding privacy notice bubble.
//  (3) User clicks the Learn more link in the bubble.
//  (4) The onboarding help article opens in a detached new foreground tab,
//      hiding the side panel and bubble without counting as a dismissal.
//  (5) User switches back to the original tab, restoring the panel and bubble,
//      and clicks Got it, dismissing the bubble and incrementing the pref.
IN_PROC_BROWSER_TEST_P(
    ContextualTasksOnboardingBubbleUserVariationInteractiveUiTest,
    OnboardingTooltipLearnMoreOpensHelpTab) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kHelpTabId);

  ContextualTasksSidePanelCoordinator* coordinator = GetCoordinator();
  const GURL help_url(GetContextualTasksOnboardingTooltipHelpUrl());

  RunTestSequence(
      Do([coordinator]() {
        coordinator->Show(
            /*transition_from_tab=*/false,
            omnibox::ChromeAimEntryPoint::
                DESKTOP_CHROME_COBROWSE_TOOLBAR_BUTTON);
      }),
      WaitForShow(kContextualTasksSidePanelWebViewElementId), Do([this]() {
        AddAutomaticActiveTabToPanelSession();
        ShowFaviconsElement();
      }),
      WaitForShow(ContextualTasksOnboardingBubbleView::kBubbleElementId),
      CheckResult(
          [coordinator]() {
            return coordinator->onboarding_controller_for_testing()
                ->active_variant_for_testing();
          },
          ContextualTasksOnboardingBubbleView::Variant::kOnboarding),
      InstrumentNextTab(kHelpTabId),
      WithElement(ContextualTasksOnboardingBubbleView::kBodyElementId,
                  [](ui::TrackedElement* el) {
                    auto* label = views::AsViewClass<views::StyledLabel>(
                        el->AsA<views::TrackedElementViews>()->view());
                    ASSERT_NE(label, nullptr);
                    label->ClickFirstLinkForTesting();
                  })
          .SetMustRemainVisible(false),
      WaitForHide(ContextualTasksOnboardingBubbleView::kBubbleElementId),
      WaitForWebContentsReady(kHelpTabId, help_url),
      CheckResult([this]() { return browser()->tab_strip_model()->count(); },
                  2),
      CheckResult(
          [this]() { return browser()->tab_strip_model()->active_index(); }, 1),
      CheckResult(
          [coordinator]() {
            return coordinator->IsPanelOpenForContextualTask();
          },
          false),
      CheckResult(
          [this]() {
            return browser()->GetProfile()->GetPrefs()->GetInteger(
                kContextualTasksOnboardingTooltipDismissedCount);
          },
          0),
      Do([this]() { browser()->tab_strip_model()->ActivateTabAt(0); }),
      WaitForShow(kContextualTasksSidePanelWebViewElementId),
      WaitForShow(ContextualTasksOnboardingBubbleView::kBubbleElementId),
      CheckResult(
          [coordinator]() {
            return coordinator->onboarding_controller_for_testing()
                ->IsBubbleShowing();
          },
          true),
      PressButton(ContextualTasksOnboardingBubbleView::kAcceptButtonElementId),
      WaitForHide(ContextualTasksOnboardingBubbleView::kBubbleElementId),
      CheckResult(
          [this]() {
            return browser()->GetProfile()->GetPrefs()->GetInteger(
                kContextualTasksOnboardingTooltipDismissedCount);
          },
          1));
}

INSTANTIATE_TEST_SUITE_P(
    All,
    ContextualTasksOnboardingBubbleUserVariationInteractiveUiTest,
    testing::Values(UserVariation::kSignedIn,
                    UserVariation::kSignedOut,
                    UserVariation::kIncognito),
    UserVariationToString);

class ContextualTasksRearchitectureFocusInteractiveUiTest
    : public ContextualTasksInteractiveTestBase {
 public:
  UserVariation GetUserVariation() const override {
    return UserVariation::kSignedIn;
  }

  void SetUpFeatureList() override {
    std::vector<base::test::FeatureRefAndParams> enabled =
        GetDefaultEnabledFeatures();
    enabled.push_back({kContextualTasksRearchitecture, {}});
    enabled.push_back({kContextualTasksSidePanelRearchitecture, {}});
    std::vector<base::test::FeatureRef> disabled = GetDefaultDisabledFeatures();
    std::erase(disabled, kContextualTasksRearchitecture);
    std::erase(disabled, kContextualTasksSidePanelRearchitecture);
    feature_list_.InitWithFeaturesAndParameters(enabled, disabled);
  }

  void SetUpOnMainThread() override {
    ContextualTasksInteractiveTestBase::SetUpOnMainThread();
    SidePanelUI::From(browser())->DisableAnimationsForTesting();
  }
};

IN_PROC_BROWSER_TEST_F(ContextualTasksRearchitectureFocusInteractiveUiTest,
                       RotatePaneFocusReachesPermissionChipAndExitsSidePanel) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kSidePanelToolbarWebContentsId);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kSidePanelContentWebContentsId);
  DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kSidePanelContentLoadedEvent);
  DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<bool>,
                                      kActiveContentsFocusedState);
  const DeepQuery kIndicatorChipButtonQuery = {
      "contextual-tasks-toolbar-app",
      "top-toolbar#toolbar",
      "permission-dashboard",
      "permission-chip#indicator-chip",
      "button#chip",
  };

  StateChange side_panel_content_loaded;
  side_panel_content_loaded.type = StateChange::Type::kExistsAndConditionTrue;
  side_panel_content_loaded.where = {"body"};
  side_panel_content_loaded.test_function =
      "() => window.location.href.includes('udm=50') && "
      "document.readyState === 'complete'";
  side_panel_content_loaded.event = kSidePanelContentLoadedEvent;

  auto* coordinator = ContextualTasksPanelController::From(browser());
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  ContextualTasksWebView* panel_web_view = nullptr;
  ui::Accelerator next_pane_accelerator;
  ASSERT_TRUE(browser_view->GetAccelerator(IDC_FOCUS_NEXT_PANE,
                                           &next_pane_accelerator));

  RunTestSequence(
      ActivateSurface(kBrowserViewElementId),
      Do([&]() { coordinator->OpenInZeroState(); }),
      WaitForShow(kContextualTasksSidePanelWebViewElementId),
      WithView(
          kContextualTasksSidePanelWebViewElementId,
          [&](ContextualTasksWebView* web_view) { panel_web_view = web_view; }),
      NameViewRelative(kContextualTasksSidePanelWebViewElementId,
                       "SidePanelToolbarWebView",
                       [](ContextualTasksWebView* web_view) -> views::View* {
                         return web_view->toolbar_web_view();
                       }),
      InstrumentNonTabWebView(kSidePanelToolbarWebContentsId,
                              "SidePanelToolbarWebView"),
      WaitForWebContentsReady(kSidePanelToolbarWebContentsId,
                              GURL(chrome::kChromeUIContextualTasksToolbarURL)),
      NameViewRelative(kContextualTasksSidePanelWebViewElementId,
                       "SidePanelContentWebView",
                       [](ContextualTasksWebView* web_view) -> views::View* {
                         return web_view->content_web_view();
                       }),
      InstrumentNonTabWebView(kSidePanelContentWebContentsId,
                              "SidePanelContentWebView"),
      WaitForStateChange(kSidePanelContentWebContentsId,
                         side_panel_content_loaded),
      // Verify `resize_area_` remains reachable in pane rotation ahead of the
      // side panel's content panes.
      Do([&]() {
        browser_view->side_panel()->resize_area_for_testing()->RequestFocus();
        ASSERT_TRUE(chrome::ExecuteCommand(browser(), IDC_FOCUS_NEXT_PANE));
      }),
      CheckResult(
          [&]() {
            return browser_view->GetFocusManager()->GetFocusedView() ==
                   panel_web_view->toolbar_web_view();
          },
          true),
      // Without a visible chip, rotating pane focus forward from side panel
      // content exits to the main browser contents pane.
      Do([&]() {
        panel_web_view->RequestContentViewFocus();
        ASSERT_TRUE(chrome::ExecuteCommand(browser(), IDC_FOCUS_NEXT_PANE));
      }),
      CheckResult(
          [&]() { return browser_view->GetFocusManager()->GetFocusedView(); },
          browser_view->GetActiveContentsWebView()),
      Do([&]() {
        coordinator->permission_controller()
            ->GetLocationBarForTesting()
            ->GetPermissionDashboardController()
            ->DoNotCollapseForTesting();
        content_settings::PageSpecificContentSettings::GetForFrame(
            coordinator->GetActiveWebContents()->GetPrimaryMainFrame())
            ->OnCapturingStateChanged(ContentSettingsType::MEDIASTREAM_CAMERA,
                                      /*is_capturing=*/true);
        coordinator->permission_controller()->RefreshContentSettingsIcons();
        panel_web_view->RequestContentViewFocus();
      }),
      WaitForJsResultAt(
          kSidePanelToolbarWebContentsId, kIndicatorChipButtonQuery,
          "btn => getComputedStyle(btn).visibility === 'visible'"),
      // Rotating backward from side panel content reaches `resize_area_` when
      // the toolbar pane is ordered after content.
      Do([&]() {
        ASSERT_TRUE(chrome::ExecuteCommand(browser(), IDC_FOCUS_PREVIOUS_PANE));
      }),
      CheckResult(
          [&]() { return browser_view->GetFocusManager()->GetFocusedView(); },
          browser_view->side_panel()->resize_area_for_testing()),
      Do([&]() { panel_web_view->RequestContentViewFocus(); }),
      // With a visible chip, the first pane rotation focuses
      // `<permission-chip>` in the side panel toolbar and the next key press
      // exits the side panel.
      Do([&]() {
        ASSERT_TRUE(chrome::ExecuteCommand(browser(), IDC_FOCUS_NEXT_PANE));
      }),
      CheckResult(
          [&]() {
            return browser_view->GetFocusManager()->GetFocusedView() ==
                   panel_web_view->toolbar_web_view();
          },
          true),
      WaitForJsResultAt(kSidePanelToolbarWebContentsId,
                        kIndicatorChipButtonQuery,
                        "btn => btn.getRootNode().activeElement === btn"),
      Do([&]() {
        ASSERT_TRUE(ui_test_utils::SendKeyPressSync(
            browser(), next_pane_accelerator.key_code(),
            next_pane_accelerator.IsCtrlDown(),
            next_pane_accelerator.IsShiftDown(),
            next_pane_accelerator.IsAltDown(),
            next_pane_accelerator.IsCmdDown()));
      }),
      PollState(kActiveContentsFocusedState,
                [&]() {
                  return browser_view->GetFocusManager()->GetFocusedView() ==
                         browser_view->GetActiveContentsWebView();
                }),
      WaitForState(kActiveContentsFocusedState, true));
}

}  // namespace contextual_tasks
