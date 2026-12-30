// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/values_test_util.h"
#include "base/uuid.h"
#include "build/build_config.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/companion/text_finder/text_highlighter_manager.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_cookie_synchronizer.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_eligibility_manager.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_controller.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_delegate.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_utils.h"
#include "chrome/browser/contextual_tasks/mock_contextual_tasks_ui_service_delegate.h"
#include "chrome/browser/feedback/public/feedback_source.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/lens/lens_media_link_handler.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/toasts/api/toast_id.h"
#include "chrome/browser/ui/toasts/toast_controller.h"
#include "chrome/browser/ui/toasts/toast_metrics.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/side_panel/side_panel.h"
#include "chrome/browser/ui/webui/feedback/feedback_dialog.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/contextual_tasks/public/contextual_tasks_service.h"
#include "components/contextual_tasks/public/features.h"
#include "components/contextual_tasks/public/host_override.h"
#include "components/google/core/common/google_util.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/omnibox/browser/mock_aim_eligibility_service.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_mock_cert_verifier.h"
#include "content/public/test/mock_media_session.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/base/net_errors.h"
#include "net/base/url_util.h"
#include "net/dns/mock_host_resolver.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "ui/base/base_window.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/events/base_event_utils.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/webui/os_feedback_ui/url_constants.h"
#include "ash/wm/window_pin_util.h"
#include "base/strings/escape.h"
#include "base/strings/strcat.h"
#include "chrome/browser/ash/system_web_apps/system_web_app_manager.h"
#include "chrome/browser/ui/browser_command_controller.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/chromeos/locked_state/locked_state_controller.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/branded_strings.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/gfx/native_ui_types.h"
#endif

namespace contextual_tasks {

class ContextualTasksUiServiceBrowserTest : public InProcessBrowserTest {
 public:
  ContextualTasksUiServiceBrowserTest() {
    feature_list_.InitAndEnableFeature(contextual_tasks::kContextualTasks);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Test that opening a citation for a URL that is already open highlights text
// on the page rather than opening a new tab.
IN_PROC_BROWSER_TEST_F(ContextualTasksUiServiceBrowserTest,
                       CitationTextHighlight_DoesNotOpenNewTab) {
  GURL url("data:text/html,<html><body>some text to highlight</body></html>");
  ASSERT_TRUE(AddTabAtIndex(0, url, ui::PAGE_TRANSITION_TYPED));

  // Ensure the tab is open and on the expected URL.
  EXPECT_EQ(browser()->GetTabStripModel()->count(), 2);
  tabs::TabInterface* active_tab =
      browser()->GetTabStripModel()->GetActiveTab();
  EXPECT_EQ(active_tab->GetContents()->GetVisibleURL(), url);

  // Create a task and associate the tab with the new task.
  ContextualTasksService* contextual_tasks_service =
      ContextualTasksServiceFactory::GetForProfile(browser()->GetProfile());
  ContextualTask task = contextual_tasks_service->CreateTask();
  contextual_tasks_service->AssociateTabWithTask(
      task.GetTaskId(),
      sessions::SessionTabHelper::IdForTab(active_tab->GetContents()));

  ContextualTasksUiService* ui_service =
      ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());

  // Add a text fragment to the URL to mimic citation behavior.
  GURL citation_url = GURL(url.spec() + "#:~:text=highlight");

  // The text on the existing page should have highlights.
  companion::TextHighlighterManager* text_highlighter_manager =
      companion::TextHighlighterManager::GetForPage(
          active_tab->GetContents()->GetPrimaryPage());
  EXPECT_EQ(nullptr, text_highlighter_manager);

  // Fake a thread link click without necessarily having to open the side panel
  // and negotiate all those moving pieces.
  ui_service->OnThreadLinkClicked(citation_url, task.GetTaskId(), nullptr,
                                  browser()->GetWeakPtr(), url::Origin());

  // Wait for the TextHighlighterManager to be created.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    text_highlighter_manager = companion::TextHighlighterManager::GetForPage(
        active_tab->GetContents()->GetPrimaryPage());
    return text_highlighter_manager;
  }));

  // Ensure the tab count hasn't changed.
  EXPECT_EQ(browser()->GetTabStripModel()->count(), 2);

  // There should now be a highlighter for the page.
  EXPECT_EQ(
      1u, text_highlighter_manager->get_text_highlighters_for_testing().size());
}

// Test that a citation for the page that is already open, whose text cannot be
// found on that page, shows a toast instead of opening a duplicate tab.
IN_PROC_BROWSER_TEST_F(ContextualTasksUiServiceBrowserTest,
                       CitationTextHighlight_TextNotFoundShowsToast) {
  GURL url("data:text/html,<html><body>some text to highlight</body></html>");
  ASSERT_TRUE(AddTabAtIndex(0, url, ui::PAGE_TRANSITION_TYPED));

  // Ensure the tab is open and on the expected URL.
  EXPECT_EQ(browser()->GetTabStripModel()->count(), 2);
  tabs::TabInterface* active_tab =
      browser()->GetTabStripModel()->GetActiveTab();
  EXPECT_EQ(active_tab->GetContents()->GetVisibleURL(), url);

  // Create a task and associate the tab with the new task.
  ContextualTasksService* contextual_tasks_service =
      ContextualTasksServiceFactory::GetForProfile(browser()->GetProfile());
  ContextualTask task = contextual_tasks_service->CreateTask();
  contextual_tasks_service->AssociateTabWithTask(
      task.GetTaskId(),
      sessions::SessionTabHelper::IdForTab(active_tab->GetContents()));

  ContextualTasksUiService* ui_service =
      ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());

  // Add a text fragment to the URL that does not contain text found in the
  // page.
  GURL citation_url = GURL(url.spec() + "#:~:text=google");

  // The text on the existing page should have highlights.
  companion::TextHighlighterManager* text_highlighter_manager =
      companion::TextHighlighterManager::GetForPage(
          active_tab->GetContents()->GetPrimaryPage());
  EXPECT_EQ(nullptr, text_highlighter_manager);

  // Fake a thread link click without necessarily having to open the side panel
  // and negotiate all those moving pieces.
  ui_service->OnThreadLinkClicked(citation_url, task.GetTaskId(), nullptr,
                                  browser()->GetWeakPtr(), url::Origin());

  // Wait for the toast telling the user the content wasn't found.
  ToastController* toast_controller = ToastController::From(browser());
  ASSERT_TRUE(toast_controller);
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return toast_controller->GetCurrentToastId() ==
           ToastId::kContextualTasksCitationNotFound;
  }));

  // A text highlighter should not have been created for the existing page.
  text_highlighter_manager = companion::TextHighlighterManager::GetForPage(
      active_tab->GetContents()->GetPrimaryPage());
  EXPECT_EQ(nullptr, text_highlighter_manager);

  // The citation points at the page that is already open, so no duplicate tab
  // should have been opened.
  EXPECT_EQ(browser()->GetTabStripModel()->count(), 2);
}

// Test that the "not found" toast, which is anchored to the active tab, is not
// shown if the user switched away from the cited tab while the text lookup was
// in flight. The citation should open in a new tab instead.
// TODO(crbug.com/601530584): Re-enable when fixed on Linux and ChromeOS.
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
#define MAYBE_CitationTextHighlight_TextNotFoundTabSwitchedNoToast \
  DISABLED_CitationTextHighlight_TextNotFoundTabSwitchedNoToast
#else
#define MAYBE_CitationTextHighlight_TextNotFoundTabSwitchedNoToast \
  CitationTextHighlight_TextNotFoundTabSwitchedNoToast
#endif
IN_PROC_BROWSER_TEST_F(
    ContextualTasksUiServiceBrowserTest,
    MAYBE_CitationTextHighlight_TextNotFoundTabSwitchedNoToast) {
  GURL url("data:text/html,<html><body>some text to highlight</body></html>");
  ASSERT_TRUE(AddTabAtIndex(0, url, ui::PAGE_TRANSITION_TYPED));

  // Ensure the tab is open and on the expected URL.
  EXPECT_EQ(browser()->GetTabStripModel()->count(), 2);
  tabs::TabInterface* cited_tab = browser()->GetTabStripModel()->GetActiveTab();
  EXPECT_EQ(cited_tab->GetContents()->GetVisibleURL(), url);

  // Create a task and associate the tab with the new task.
  ContextualTasksService* contextual_tasks_service =
      ContextualTasksServiceFactory::GetForProfile(browser()->GetProfile());
  ContextualTask task = contextual_tasks_service->CreateTask();
  contextual_tasks_service->AssociateTabWithTask(
      task.GetTaskId(),
      sessions::SessionTabHelper::IdForTab(cited_tab->GetContents()));

  ContextualTasksUiService* ui_service =
      ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());

  // Add a text fragment to the URL that does not contain text found in the
  // page.
  GURL citation_url = GURL(url.spec() + "#:~:text=google");

  ui_service->OnThreadLinkClicked(citation_url, task.GetTaskId(), nullptr,
                                  browser()->GetWeakPtr(), url::Origin());

  // Switch to the other tab before the asynchronous text lookup completes.
  browser()->GetTabStripModel()->ActivateTabAt(1);
  ASSERT_NE(browser()->GetTabStripModel()->GetActiveTab(), cited_tab);

  // Since the cited tab is no longer active, the citation should open in a new
  // tab rather than showing a toast over the wrong tab.
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return browser()->GetTabStripModel()->count() == 3; }));

  ToastController* toast_controller = ToastController::From(browser());
  ASSERT_TRUE(toast_controller);
  EXPECT_NE(toast_controller->GetCurrentToastId(),
            ToastId::kContextualTasksCitationNotFound);
}

// Test that if the "not found" toast can't be shown (e.g. the user has
// restricted toasts to actionable ones only), the citation falls back to
// opening in a new tab instead of silently doing nothing.
IN_PROC_BROWSER_TEST_F(ContextualTasksUiServiceBrowserTest,
                       CitationTextHighlight_TextNotFoundToastBlockedOpensTab) {
  // Only allow actionable toasts. The "not found" toast is not actionable.
  g_browser_process->local_state()->SetInteger(
      prefs::kToastAlertLevel,
      static_cast<int>(toasts::ToastAlertLevel::kActionable));

  GURL url("data:text/html,<html><body>some text to highlight</body></html>");
  ASSERT_TRUE(AddTabAtIndex(0, url, ui::PAGE_TRANSITION_TYPED));

  // Ensure the tab is open and on the expected URL.
  EXPECT_EQ(browser()->GetTabStripModel()->count(), 2);
  tabs::TabInterface* cited_tab = browser()->GetTabStripModel()->GetActiveTab();
  EXPECT_EQ(cited_tab->GetContents()->GetVisibleURL(), url);

  // Create a task and associate the tab with the new task.
  ContextualTasksService* contextual_tasks_service =
      ContextualTasksServiceFactory::GetForProfile(browser()->GetProfile());
  ContextualTask task = contextual_tasks_service->CreateTask();
  contextual_tasks_service->AssociateTabWithTask(
      task.GetTaskId(),
      sessions::SessionTabHelper::IdForTab(cited_tab->GetContents()));

  ContextualTasksUiService* ui_service =
      ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());

  // Add a text fragment to the URL that does not contain text found in the
  // page.
  GURL citation_url = GURL(url.spec() + "#:~:text=google");

  ui_service->OnThreadLinkClicked(citation_url, task.GetTaskId(), nullptr,
                                  browser()->GetWeakPtr(), url::Origin());

  // The toast can't be shown, so the citation should open in a new tab.
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return browser()->GetTabStripModel()->count() == 3; }));

  ToastController* toast_controller = ToastController::From(browser());
  ASSERT_TRUE(toast_controller);
  EXPECT_NE(toast_controller->GetCurrentToastId(),
            ToastId::kContextualTasksCitationNotFound);
}

class TestLensMediaLinkHandler : public lens::LensMediaLinkHandler {
 public:
  explicit TestLensMediaLinkHandler(content::WebContents* web_contents)
      : LensMediaLinkHandler(web_contents) {}

  bool MaybeReplaceNavigation(const GURL& target) override { return true; }
};

class TestContextualTasksUiService : public ContextualTasksUiService {
 public:
  TestContextualTasksUiService(
      Profile* profile,
      contextual_tasks::ContextualTasksService* contextual_tasks_service,
      AimEligibilityService* aim_eligibility_service)
      : ContextualTasksUiService(
            profile,
            std::make_unique<
                testing::NiceMock<MockContextualTasksUiServiceDelegate>>(),
            contextual_tasks_service,
            /*identity_manager=*/nullptr,
            aim_eligibility_service,
            /*eligibility_manager=*/nullptr,
            std::unique_ptr<ContextualTasksCookieSynchronizer>()) {}
  ~TestContextualTasksUiService() override = default;

  MOCK_METHOD(std::unique_ptr<lens::LensMediaLinkHandler>,
              CreateMediaLinkHandler,
              (content::WebContents * web_contents),
              (override));
};

class ContextualTasksVideoCitationsBrowserTest : public InProcessBrowserTest {
 public:
  ContextualTasksVideoCitationsBrowserTest() {
    feature_list_.InitWithFeatures(
        {contextual_tasks::kContextualTasks,
         contextual_tasks::kContextualTasksVideoCitations},
        {});
  }

  void SetUpInProcessBrowserTestFixture() override {
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(
                base::BindRepeating(&ContextualTasksVideoCitationsBrowserTest::
                                        OnWillCreateBrowserContextServices,
                                    base::Unretained(this)));
  }

  void OnWillCreateBrowserContextServices(content::BrowserContext* context) {
    ContextualTasksUiServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating(&ContextualTasksVideoCitationsBrowserTest::
                                         BuildTestContextualTasksUiService,
                                     base::Unretained(this)));
  }

  std::unique_ptr<KeyedService> BuildTestContextualTasksUiService(
      content::BrowserContext* context) {
    Profile* profile = Profile::FromBrowserContext(context);
    return std::make_unique<TestContextualTasksUiService>(
        profile, ContextualTasksServiceFactory::GetForProfile(profile),
        AimEligibilityServiceFactory::GetForProfile(profile));
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
  base::CallbackListSubscription create_services_subscription_;
};

IN_PROC_BROWSER_TEST_F(ContextualTasksVideoCitationsBrowserTest,
                       VideoCitation_SeeksInsteadOfNavigating) {
  using testing::_;

  GURL url("data:text/html,<html><body></body></html>");
  ASSERT_TRUE(AddTabAtIndex(0, url, ui::PAGE_TRANSITION_TYPED));

  EXPECT_EQ(browser()->GetTabStripModel()->count(), 2);
  tabs::TabInterface* active_tab =
      browser()->GetTabStripModel()->GetActiveTab();
  EXPECT_EQ(active_tab->GetContents()->GetVisibleURL(), url);

  ContextualTasksService* contextual_tasks_service =
      ContextualTasksServiceFactory::GetForProfile(browser()->GetProfile());
  ContextualTask task = contextual_tasks_service->CreateTask();
  contextual_tasks_service->AssociateTabWithTask(
      task.GetTaskId(),
      sessions::SessionTabHelper::IdForTab(active_tab->GetContents()));

  ContextualTasksUiService* ui_service =
      ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());

  TestContextualTasksUiService* test_ui_service =
      static_cast<TestContextualTasksUiService*>(ui_service);

  EXPECT_CALL(*test_ui_service,
              CreateMediaLinkHandler(active_tab->GetContents()))
      .WillOnce([&](content::WebContents* wc) {
        return std::make_unique<TestLensMediaLinkHandler>(wc);
      });

  GURL youtube_url("https://www.youtube.com/watch?v=123");
  // Fake a thread link click.
  test_ui_service->OnThreadLinkClicked(youtube_url, task.GetTaskId(), nullptr,
                                       browser()->GetWeakPtr(), url::Origin());

  // Ensure the tab count hasn't changed.
  EXPECT_EQ(browser()->GetTabStripModel()->count(), 2);
}

class ContextualTasksUiServiceZeroStateTestBase : public InProcessBrowserTest {
 public:
  ContextualTasksUiServiceZeroStateTestBase() = default;

  void SetUpInProcessBrowserTestFixture() override {
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(
                base::BindRepeating(&ContextualTasksUiServiceZeroStateTestBase::
                                        OnWillCreateBrowserContextServices,
                                    base::Unretained(this)));
  }

  void OnWillCreateBrowserContextServices(content::BrowserContext* context) {
    AimEligibilityServiceFactory::GetInstance()->SetTestingFactory(
        context,
        base::BindRepeating(&ContextualTasksUiServiceZeroStateTestBase::
                                BuildMockAimEligibilityService,
                            base::Unretained(this)));
  }

  std::unique_ptr<KeyedService> BuildMockAimEligibilityService(
      content::BrowserContext* context) {
    Profile* profile = Profile::FromBrowserContext(context);
    auto aim_eligibility_service = std::make_unique<MockAimEligibilityService>(
        *profile->GetPrefs(), /*template_url_service=*/nullptr,
        /*url_loader_factory=*/nullptr, /*identity_manager=*/nullptr);

    ON_CALL(*aim_eligibility_service, IsAimEligible())
        .WillByDefault(testing::Return(true));
    ON_CALL(*aim_eligibility_service, IsCobrowseEligible())
        .WillByDefault(testing::Return(true));
    ON_CALL(*aim_eligibility_service, HasAimUrlParams(testing::_))
        .WillByDefault(testing::Return(true));
    return aim_eligibility_service;
  }
  content::WebContents* OpenPanelAndGetContents(tabs::TabInterface* tab) {
    ContextualTasksUiService* ui_service =
        ContextualTasksUiServiceFactory::GetForBrowserContext(
            browser()->GetProfile());
    GURL initial_url("https://example.com");
    ui_service->StartTaskUiInSidePanel(browser(), tab, initial_url, nullptr);

    auto* controller = ContextualTasksPanelController::From(browser());
    if (!base::test::RunUntil([&]() {
          return controller && controller->IsPanelOpenForContextualTask();
        })) {
      return nullptr;
    }
    content::WebContents* panel_contents = controller->GetActiveWebContents();
    if (!panel_contents) {
      return nullptr;
    }
    content::WaitForLoadStop(panel_contents);
    if (!GetWebUiInterface(panel_contents)) {
      return nullptr;
    }
    return panel_contents;
  }

  std::string GetTaskIdFromPanel(content::WebContents* panel_contents) {
    GURL panel_url = panel_contents->GetVisibleURL();
    std::string task_id_str;
    net::GetValueForKeyInQuery(panel_url, kTaskQueryParam, &task_id_str);
    return task_id_str;
  }

 protected:
  base::CallbackListSubscription create_services_subscription_;
};

class ContextualTasksUiServiceZeroStateEnabledTest
    : public ContextualTasksUiServiceZeroStateTestBase {
 public:
  ContextualTasksUiServiceZeroStateEnabledTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{contextual_tasks::kContextualTasks, {}},
         {omnibox::kWebUIOmniboxAskGAboutThisPage,
          {{"Omnibox_AskGCoBrowse", "true"}}}},
        {contextual_tasks::kContextualTasksRearchitecture,
         contextual_tasks::kContextualTasksSidePanelRearchitecture});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(ContextualTasksUiServiceZeroStateEnabledTest,
                       ZeroStateNavigation_ReloadsPanel) {
  GURL url("data:text/html,<html><body></body></html>");
  ASSERT_TRUE(AddTabAtIndex(0, url, ui::PAGE_TRANSITION_TYPED));
  tabs::TabInterface* active_tab =
      browser()->GetTabStripModel()->GetActiveTab();

  content::WebContents* panel_contents = OpenPanelAndGetContents(active_tab);
  ASSERT_TRUE(panel_contents);

  std::string task_id_str = GetTaskIdFromPanel(panel_contents);
  ASSERT_FALSE(task_id_str.empty());

  ContextualTasksUiService* ui_service =
      ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  GURL zero_state_url = ui_service->GetDefaultAiPageUrl();

  content::TestNavigationObserver navigation_observer(panel_contents);
  ui_service->StartTaskUiInSidePanel(
      browser(), active_tab, zero_state_url, nullptr,
      StartTaskUiOptions{
          .entry_point = omnibox::ChromeAimEntryPoint::
              DESKTOP_CHROME_COBROWSE_OMNIBOX_ACTION,
      });
  navigation_observer.Wait();

  std::string new_task_id_str = GetTaskIdFromPanel(panel_contents);
  EXPECT_NE(task_id_str, new_task_id_str);
}

class ContextualTasksUiServiceZeroStateDisabledTest
    : public ContextualTasksUiServiceZeroStateTestBase {
 public:
  ContextualTasksUiServiceZeroStateDisabledTest() {
    feature_list_.InitWithFeatures(
        {contextual_tasks::kContextualTasks},
        {contextual_tasks::kContextualTasksRearchitecture,
         contextual_tasks::kContextualTasksSidePanelRearchitecture,
         omnibox::kWebUIOmniboxAskGAboutThisPage});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(ContextualTasksUiServiceZeroStateDisabledTest,
                       ZeroStateNavigation_DoesNotReloadPanel) {
  GURL url("data:text/html,<html><body></body></html>");
  ASSERT_TRUE(AddTabAtIndex(0, url, ui::PAGE_TRANSITION_TYPED));
  tabs::TabInterface* active_tab =
      browser()->GetTabStripModel()->GetActiveTab();

  content::WebContents* panel_contents = OpenPanelAndGetContents(active_tab);
  ASSERT_TRUE(panel_contents);

  std::string task_id_str = GetTaskIdFromPanel(panel_contents);
  ASSERT_FALSE(task_id_str.empty());

  ContextualTasksUiService* ui_service =
      ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  GURL zero_state_url = ui_service->GetDefaultAiPageUrl();

  content::TestNavigationObserver navigation_observer(panel_contents);
  ui_service->StartTaskUiInSidePanel(
      browser(), active_tab, zero_state_url, nullptr,
      StartTaskUiOptions{
          .entry_point = omnibox::ChromeAimEntryPoint::
              DESKTOP_CHROME_COBROWSE_OMNIBOX_ACTION,
      });

  // We expect it to NOT reload because feature is disabled.
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(navigation_observer.last_navigation_succeeded());

  std::string new_task_id_str = GetTaskIdFromPanel(panel_contents);
  EXPECT_EQ(task_id_str, new_task_id_str);
}

class ContextualTasksUiServiceTaskReuseTest
    : public ContextualTasksUiServiceZeroStateTestBase {
 public:
  ContextualTasksUiServiceTaskReuseTest() {
    feature_list_.InitWithFeatures(
        {contextual_tasks::kContextualTasks},
        {contextual_tasks::kContextualTasksRearchitecture,
         contextual_tasks::kContextualTasksSidePanelRearchitecture});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(ContextualTasksUiServiceTaskReuseTest,
                       TaskReuse_ByMstk) {
  // 1. Setup Tab 1
  GURL url1("data:text/html,<html><body>Tab 1</body></html>");
  ASSERT_TRUE(AddTabAtIndex(0, url1, ui::PAGE_TRANSITION_TYPED));
  tabs::TabInterface* tab1 = browser()->GetTabStripModel()->GetActiveTab();

  ContextualTasksUiService* ui_service =
      ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());

  // 2. Start task on Tab 1 with mstk
  GURL launch_url1("https://google.com/aim?mstk=abc");
  ui_service->StartTaskUiInSidePanel(browser(), tab1, launch_url1,
                                     /*session_handle=*/nullptr,
                                     StartTaskUiOptions{
                                         .associate_web_contents = false,
                                         .use_mstk_for_task_association = true,
                                     });

  auto* controller = ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return controller && controller->IsPanelOpenForContextualTask();
  }));
  content::WebContents* panel_contents1 = controller->GetActiveWebContents();
  ASSERT_TRUE(panel_contents1);
  content::WaitForLoadStop(panel_contents1);

  std::string task_id1 = GetTaskIdFromPanel(panel_contents1);
  ASSERT_FALSE(task_id1.empty());

  // 3. Setup Tab 2
  GURL url2("data:text/html,<html><body>Tab 2</body></html>");
  ASSERT_TRUE(AddTabAtIndex(1, url2, ui::PAGE_TRANSITION_TYPED));
  tabs::TabInterface* tab2 = browser()->GetTabStripModel()->GetActiveTab();
  EXPECT_NE(tab1, tab2);

  // 4. Start task on Tab 2 with same mstk
  GURL launch_url2("https://google.com/aim?mstk=abc");
  ui_service->StartTaskUiInSidePanel(browser(), tab2, launch_url2,
                                     /*session_handle=*/nullptr,
                                     StartTaskUiOptions{
                                         .associate_web_contents = false,
                                         .use_mstk_for_task_association = true,
                                     });

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return controller && controller->IsPanelOpenForContextualTask();
  }));
  content::WebContents* panel_contents2 = controller->GetActiveWebContents();
  ASSERT_TRUE(panel_contents2);
  content::WaitForLoadStop(panel_contents2);

  std::string task_id2 = GetTaskIdFromPanel(panel_contents2);
  EXPECT_EQ(task_id1, task_id2);
}

IN_PROC_BROWSER_TEST_F(ContextualTasksUiServiceTaskReuseTest,
                       NoTaskReuse_WithoutFlag) {
  // 1. Setup Tab 1
  GURL url1("data:text/html,<html><body>Tab 1</body></html>");
  ASSERT_TRUE(AddTabAtIndex(0, url1, ui::PAGE_TRANSITION_TYPED));
  tabs::TabInterface* tab1 = browser()->GetTabStripModel()->GetActiveTab();

  ContextualTasksUiService* ui_service =
      ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());

  // 2. Start task on Tab 1 with mstk, flag=true (so it registers in map)
  GURL launch_url1("https://google.com/aim?mstk=abc");
  ui_service->StartTaskUiInSidePanel(browser(), tab1, launch_url1,
                                     /*session_handle=*/nullptr,
                                     StartTaskUiOptions{
                                         .associate_web_contents = false,
                                         .use_mstk_for_task_association = true,
                                     });

  auto* controller = ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return controller && controller->IsPanelOpenForContextualTask();
  }));
  content::WebContents* panel_contents1 = controller->GetActiveWebContents();
  ASSERT_TRUE(panel_contents1);
  content::WaitForLoadStop(panel_contents1);

  std::string task_id1 = GetTaskIdFromPanel(panel_contents1);
  ASSERT_FALSE(task_id1.empty());

  // 3. Setup Tab 2
  GURL url2("data:text/html,<html><body>Tab 2</body></html>");
  ASSERT_TRUE(AddTabAtIndex(1, url2, ui::PAGE_TRANSITION_TYPED));
  tabs::TabInterface* tab2 = browser()->GetTabStripModel()->GetActiveTab();

  // 4. Start task on Tab 2 with same mstk, flag=false
  GURL launch_url2("https://google.com/aim?mstk=abc");
  ui_service->StartTaskUiInSidePanel(browser(), tab2, launch_url2,
                                     /*session_handle=*/nullptr,
                                     StartTaskUiOptions{
                                         .associate_web_contents = false,
                                         .use_mstk_for_task_association = false,
                                     });

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return controller && controller->IsPanelOpenForContextualTask();
  }));
  content::WebContents* panel_contents2 = controller->GetActiveWebContents();
  ASSERT_TRUE(panel_contents2);
  content::WaitForLoadStop(panel_contents2);

  std::string task_id2 = GetTaskIdFromPanel(panel_contents2);
  EXPECT_NE(task_id1, task_id2);
}

class ContextualTasksUiServiceRearchitectureEnabledTest
    : public ContextualTasksUiServiceZeroStateTestBase {
 public:
  ContextualTasksUiServiceRearchitectureEnabledTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{contextual_tasks::kContextualTasks, {}},
         {contextual_tasks::kContextualTasksRearchitecture, {}},
         {contextual_tasks::kContextualTasksSidePanelRearchitecture, {}},
         {omnibox::kWebUIOmniboxAskGAboutThisPage,
          {{"Omnibox_AskGCoBrowse", "true"}}}},
        {});
  }

  // InProcessBrowserTest:
  void SetUpOnMainThread() override {
    ContextualTasksUiServiceZeroStateTestBase::SetUpOnMainThread();
    EnsureMinimumBrowserBounds(browser());
    host_resolver()->AddRule("panel.test", "127.0.0.1");
    host_resolver()->AddRule("merchant.test", "127.0.0.1");
    host_resolver()->AddRule("attacker.test", "127.0.0.1");
    host_resolver()->AddRule("subframe.test", "127.0.0.1");
  }

  void EnsureMinimumBrowserBounds(BrowserWindowInterface* target_browser) {
    ui::BaseWindow* window = target_browser->GetWindow();
    ASSERT_TRUE(window);
    if (window->GetBounds().width() < 1000 ||
        window->GetBounds().height() < 700) {
      window->SetBounds(gfx::Rect(0, 0, 1000, 700));
    }
  }

  std::string GetExpectedCs(BrowserWindowInterface* browser = nullptr) {
    BrowserWindowInterface* target_browser =
        browser ? browser : this->browser();
    ThemeService* theme_service =
        ThemeServiceFactory::GetForProfile(target_browser->GetProfile());
    bool is_dark_mode =
        (theme_service && theme_service->BrowserUsesDarkColors()) ||
        target_browser->GetProfile()->IsOffTheRecord();
    return is_dark_mode ? "1" : "0";
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(ContextualTasksUiServiceRearchitectureEnabledTest,
                       StartTaskUiInSidePanel_LoadsUrlDirectly) {
  ContextualTasksUiService* ui_service =
      ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  GURL initial_url("https://example.com/ai-page");
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  auto* controller = ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(controller);
  const gfx::Size initial_viewport = controller->GetContentViewportSize();
  ASSERT_GT(initial_viewport.width(), 0);
  ASSERT_GT(initial_viewport.height(), 0);

  ui_service->StartTaskUiInSidePanel(browser(), tab, initial_url, nullptr);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return controller && controller->IsPanelOpenForContextualTask();
  }));

  content::WebContents* panel_contents = controller->GetActiveWebContents();
  ASSERT_TRUE(panel_contents);
  content::WaitForLoadStop(panel_contents);

  GURL expected_url =
      net::AppendOrReplaceQueryParameter(initial_url, "sourceid", "chrome");
  expected_url = net::AppendOrReplaceQueryParameter(expected_url, "ccb", "1");
  expected_url = net::AppendOrReplaceQueryParameter(
      expected_url, "bih", base::NumberToString(initial_viewport.height()));
  expected_url = net::AppendOrReplaceQueryParameter(
      expected_url, "biw", base::NumberToString(initial_viewport.width()));
  expected_url =
      net::AppendOrReplaceQueryParameter(expected_url, "cs", GetExpectedCs());
  expected_url = net::AppendOrReplaceQueryParameter(expected_url, "gsc", "2");
  expected_url =
      net::AppendOrReplaceQueryParameter(expected_url, "hl", "en-US");
  EXPECT_EQ(panel_contents->GetLastCommittedURL(), expected_url);
}

IN_PROC_BROWSER_TEST_F(ContextualTasksUiServiceRearchitectureEnabledTest,
                       StartTaskUiInSidePanel_IncognitoUsesDarkMode) {
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  EnsureMinimumBrowserBounds(incognito_browser);
  ContextualTasksUiService* ui_service =
      ContextualTasksUiServiceFactory::GetForBrowserContext(
          incognito_browser->GetProfile());
  GURL initial_url("https://example.com/ai-page");
  tabs::TabInterface* tab =
      incognito_browser->GetTabStripModel()->GetActiveTab();
  auto* controller = ContextualTasksPanelController::From(incognito_browser);
  ASSERT_TRUE(controller);
  const gfx::Size initial_viewport = controller->GetContentViewportSize();
  ASSERT_GT(initial_viewport.width(), 0);
  ASSERT_GT(initial_viewport.height(), 0);

  ui_service->StartTaskUiInSidePanel(incognito_browser, tab, initial_url,
                                     nullptr);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return controller && controller->IsPanelOpenForContextualTask();
  }));

  content::WebContents* panel_contents = controller->GetActiveWebContents();
  ASSERT_TRUE(panel_contents);
  content::WaitForLoadStop(panel_contents);

  GURL expected_url =
      net::AppendOrReplaceQueryParameter(initial_url, "sourceid", "chrome");
  expected_url = net::AppendOrReplaceQueryParameter(expected_url, "ccb", "1");
  expected_url = net::AppendOrReplaceQueryParameter(
      expected_url, "bih", base::NumberToString(initial_viewport.height()));
  expected_url = net::AppendOrReplaceQueryParameter(
      expected_url, "biw", base::NumberToString(initial_viewport.width()));
  expected_url = net::AppendOrReplaceQueryParameter(
      expected_url, "cs", GetExpectedCs(incognito_browser));
  expected_url = net::AppendOrReplaceQueryParameter(expected_url, "gsc", "2");
  expected_url =
      net::AppendOrReplaceQueryParameter(expected_url, "hl", "en-US");
  EXPECT_EQ(panel_contents->GetLastCommittedURL(), expected_url);
  EXPECT_EQ(GetExpectedCs(incognito_browser), "1");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksUiServiceRearchitectureEnabledTest,
                       StartTaskUiInSidePanel_LoadsUrlWhenPanelAlreadyOpen) {
  ContextualTasksUiService* ui_service =
      ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  GURL initial_url("https://example.com/ai-page-1");
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();

  ui_service->StartTaskUiInSidePanel(browser(), tab, initial_url, nullptr);

  auto* controller = ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return controller && controller->IsPanelOpenForContextualTask();
  }));

  content::WebContents* panel_contents = controller->GetActiveWebContents();
  ASSERT_TRUE(panel_contents);
  content::WaitForLoadStop(panel_contents);

  const gfx::Size open_viewport = controller->GetContentViewportSize();
  ASSERT_GT(open_viewport.width(), 0);
  ASSERT_GT(open_viewport.height(), 0);

  GURL second_url("https://example.com/ai-page-2");
  ui_service->StartTaskUiInSidePanel(browser(), tab, second_url, nullptr);
  content::WaitForLoadStop(panel_contents);

  GURL expected_second_url = net::AppendOrReplaceQueryParameter(
      second_url, "bih", base::NumberToString(open_viewport.height()));
  expected_second_url = net::AppendOrReplaceQueryParameter(
      expected_second_url, "biw", base::NumberToString(open_viewport.width()));
  expected_second_url = net::AppendOrReplaceQueryParameter(
      expected_second_url, "cs", GetExpectedCs());
  expected_second_url =
      net::AppendOrReplaceQueryParameter(expected_second_url, "gsc", "2");
  expected_second_url =
      net::AppendOrReplaceQueryParameter(expected_second_url, "hl", "en-US");
  EXPECT_EQ(panel_contents->GetLastCommittedURL(), expected_second_url);
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksUiServiceRearchitectureEnabledTest,
    SidePanelNavigation_PostRearchitecture_AIMUrl_AppendsGscParams) {
  ContextualTasksUiService* ui_service =
      ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  GURL initial_url("https://www.google.com/search?q=test");
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();

  ui_service->StartTaskUiInSidePanel(browser(), tab, initial_url, nullptr);

  auto* controller = ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return controller && controller->IsPanelOpenForContextualTask();
  }));

  content::WebContents* panel_contents = controller->GetActiveWebContents();
  ASSERT_TRUE(panel_contents);

  GURL aim_url("https://www.google.com/search?q=aim_test");
  content::OpenURLParams params =
      content::OpenURLParams::CreateBrowserInitiated(
          aim_url, ui::mojom::WindowOpenDisposition::kCurrentTab,
          ui::PAGE_TRANSITION_LINK);

  bool handled = ui_service->HandleNavigation(
      params, panel_contents, /*is_from_embedded_page=*/true,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/true,
      std::nullopt, std::nullopt, blink::mojom::WindowFeatures());
  EXPECT_TRUE(handled);

  std::string gsc_val;
  std::string biw_val;
  std::string bih_val;
  ASSERT_TRUE(base::test::RunUntil([&]() {
    content::NavigationEntry* entry =
        panel_contents->GetController().GetPendingEntry()
            ? panel_contents->GetController().GetPendingEntry()
            : panel_contents->GetController().GetVisibleEntry();
    return entry &&
           net::GetValueForKeyInQuery(entry->GetURL(), "gsc", &gsc_val) &&
           gsc_val == "2" &&
           net::GetValueForKeyInQuery(entry->GetURL(), "biw", &biw_val) &&
           net::GetValueForKeyInQuery(entry->GetURL(), "bih", &bih_val);
  }));
  int biw = 0;
  int bih = 0;
  ASSERT_TRUE(base::StringToInt(biw_val, &biw));
  ASSERT_TRUE(base::StringToInt(bih_val, &bih));
  EXPECT_GT(biw, 0);
  EXPECT_GT(bih, 0);
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksUiServiceRearchitectureEnabledTest,
    SidePanelNavigation_PostRearchitecture_LensUrl_AppendsGscParams) {
  ContextualTasksUiService* ui_service =
      ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  GURL initial_url("https://www.google.com/search?q=test");
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();

  ui_service->StartTaskUiInSidePanel(browser(), tab, initial_url, nullptr);

  auto* controller = ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return controller && controller->IsPanelOpenForContextualTask();
  }));

  content::WebContents* panel_contents = controller->GetActiveWebContents();
  ASSERT_TRUE(panel_contents);

  GURL lens_url("https://www.google.com/search?q=lens_test&lns_mode=un");
  content::OpenURLParams params =
      content::OpenURLParams::CreateBrowserInitiated(
          lens_url, ui::mojom::WindowOpenDisposition::kCurrentTab,
          ui::PAGE_TRANSITION_LINK);

  bool handled = ui_service->HandleNavigation(
      params, panel_contents, /*is_from_embedded_page=*/true,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/true,
      std::nullopt, std::nullopt, blink::mojom::WindowFeatures());
  EXPECT_TRUE(handled);

  std::string gsc_val;
  std::string biw_val;
  std::string bih_val;
  ASSERT_TRUE(base::test::RunUntil([&]() {
    content::NavigationEntry* entry =
        panel_contents->GetController().GetPendingEntry()
            ? panel_contents->GetController().GetPendingEntry()
            : panel_contents->GetController().GetVisibleEntry();
    return entry &&
           net::GetValueForKeyInQuery(entry->GetURL(), "gsc", &gsc_val) &&
           gsc_val == "2" &&
           net::GetValueForKeyInQuery(entry->GetURL(), "biw", &biw_val) &&
           net::GetValueForKeyInQuery(entry->GetURL(), "bih", &bih_val);
  }));
  int biw = 0;
  int bih = 0;
  ASSERT_TRUE(base::StringToInt(biw_val, &biw));
  ASSERT_TRUE(base::StringToInt(bih_val, &bih));
  EXPECT_GT(biw, 0);
  EXPECT_GT(bih, 0);
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksUiServiceRearchitectureEnabledTest,
    PrimaryTabNavigation_PostRearchitecture_DoesNotAddSidePanelParams) {
  ContextualTasksUiService* ui_service =
      ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  content::WebContents* tab_contents =
      browser()->GetTabStripModel()->GetActiveTab()->GetContents();

  GURL url("https://www.google.com/search?q=tab_test");
  content::OpenURLParams params =
      content::OpenURLParams::CreateBrowserInitiated(
          url, ui::mojom::WindowOpenDisposition::kCurrentTab,
          ui::PAGE_TRANSITION_LINK);

  bool handled = ui_service->HandleNavigation(
      params, tab_contents, /*is_from_embedded_page=*/false,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/true,
      std::nullopt, std::nullopt, blink::mojom::WindowFeatures());
  EXPECT_FALSE(handled);
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksUiServiceRearchitectureEnabledTest,
    SidePanelNavigation_WithGscParams_ProceedsWithoutInterception) {
  ContextualTasksUiService* ui_service =
      ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  GURL initial_url("https://www.google.com/search?q=test");
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();

  ui_service->StartTaskUiInSidePanel(browser(), tab, initial_url, nullptr);

  auto* controller = ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return controller && controller->IsPanelOpenForContextualTask();
  }));

  content::WebContents* panel_contents = controller->GetActiveWebContents();
  ASSERT_TRUE(panel_contents);

  // Use the host that the side panel loads Google search pages from, so the
  // URL needs no rewrite.
  GURL url = google_util::ApplyGoogleSearchHostOverride(
      GURL("https://www.google.com/search?q=aim_test&gsc=2&hl=en&biw=400"
           "&bih=600&cs=" +
           GetExpectedCs()));
  content::OpenURLParams params =
      content::OpenURLParams::CreateBrowserInitiated(
          url, ui::mojom::WindowOpenDisposition::kCurrentTab,
          ui::PAGE_TRANSITION_LINK);

  bool handled = ui_service->HandleNavigation(
      params, panel_contents, /*is_from_embedded_page=*/true,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/true,
      std::nullopt, std::nullopt, blink::mojom::WindowFeatures());
  EXPECT_FALSE(handled);
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksUiServiceRearchitectureEnabledTest,
    SidePanelNavigation_MissingViewportParams_AppendsBiwAndBih) {
  ContextualTasksUiService* ui_service =
      ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  GURL initial_url("https://www.google.com/search?q=test");
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();

  ui_service->StartTaskUiInSidePanel(browser(), tab, initial_url, nullptr);

  auto* controller = ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return controller && controller->IsPanelOpenForContextualTask();
  }));

  content::WebContents* panel_contents = controller->GetActiveWebContents();
  ASSERT_TRUE(panel_contents);

  GURL url("https://www.google.com/search?q=aim_test&gsc=2&hl=en&cs=" +
           GetExpectedCs());
  content::OpenURLParams params =
      content::OpenURLParams::CreateBrowserInitiated(
          url, ui::mojom::WindowOpenDisposition::kCurrentTab,
          ui::PAGE_TRANSITION_LINK);

  const gfx::Size expected_viewport = controller->GetContentViewportSize();
  ASSERT_GT(expected_viewport.width(), 0);
  ASSERT_GT(expected_viewport.height(), 0);

  bool handled = ui_service->HandleNavigation(
      params, panel_contents, /*is_from_embedded_page=*/true,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/true,
      std::nullopt, std::nullopt, blink::mojom::WindowFeatures());
  EXPECT_TRUE(handled);

  GURL navigated_url;
  std::string biw_val;
  std::string bih_val;
  ASSERT_TRUE(base::test::RunUntil([&]() {
    content::NavigationEntry* entry =
        panel_contents->GetController().GetPendingEntry()
            ? panel_contents->GetController().GetPendingEntry()
            : panel_contents->GetController().GetVisibleEntry();
    if (!entry) {
      return false;
    }
    navigated_url = entry->GetURL();
    std::string q_val;
    return net::GetValueForKeyInQuery(navigated_url, "q", &q_val) &&
           q_val == "aim_test" &&
           net::GetValueForKeyInQuery(navigated_url, "biw", &biw_val) &&
           net::GetValueForKeyInQuery(navigated_url, "bih", &bih_val);
  }));

  int biw = 0;
  int bih = 0;
  ASSERT_TRUE(base::StringToInt(biw_val, &biw));
  ASSERT_TRUE(base::StringToInt(bih_val, &bih));
  EXPECT_EQ(biw, expected_viewport.width());
  EXPECT_EQ(bih, expected_viewport.height());

  // Re-checking the rewritten URL does not trigger another interception.
  content::OpenURLParams rewritten_params =
      content::OpenURLParams::CreateBrowserInitiated(
          navigated_url, ui::mojom::WindowOpenDisposition::kCurrentTab,
          ui::PAGE_TRANSITION_LINK);
  EXPECT_FALSE(ui_service->HandleNavigation(
      rewritten_params, panel_contents, /*is_from_embedded_page=*/true,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/true,
      std::nullopt, std::nullopt, blink::mojom::WindowFeatures()));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksUiServiceRearchitectureEnabledTest,
                       StartTaskUiInSidePanel_UsesPersistedSidePanelWidthPref) {
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  ASSERT_TRUE(browser_view);
  ASSERT_TRUE(browser_view->side_panel());
  const int border_width =
      std::max(0, browser_view->side_panel()->GetMinimumSize().width() -
                      SidePanelEntry::kSidePanelDefaultContentWidth);
  constexpr int kCustomContentWidth = 520;
  {
    ScopedDictPrefUpdate update(browser()->GetProfile()->GetPrefs(),
                                prefs::kSidePanelIdToWidth);
    update->Set(SidePanelEntryIdToString(SidePanelEntry::Id::kContextualTasks),
                kCustomContentWidth + border_width);
  }

  ContextualTasksUiService* ui_service =
      ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  GURL initial_url("https://example.com/ai-page");
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();

  ui_service->StartTaskUiInSidePanel(browser(), tab, initial_url, nullptr);

  auto* controller = ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return controller && controller->IsPanelOpenForContextualTask();
  }));

  content::WebContents* panel_contents = controller->GetActiveWebContents();
  ASSERT_TRUE(panel_contents);
  content::WaitForLoadStop(panel_contents);

  std::string biw_val;
  std::string bih_val;
  ASSERT_TRUE(net::GetValueForKeyInQuery(panel_contents->GetLastCommittedURL(),
                                         "biw", &biw_val));
  ASSERT_TRUE(net::GetValueForKeyInQuery(panel_contents->GetLastCommittedURL(),
                                         "bih", &bih_val));
  int biw = 0;
  int bih = 0;
  ASSERT_TRUE(base::StringToInt(biw_val, &biw));
  ASSERT_TRUE(base::StringToInt(bih_val, &bih));
  EXPECT_EQ(biw, kCustomContentWidth);
  EXPECT_GT(bih, 0);
  EXPECT_LT(bih, browser_view->height());
}

IN_PROC_BROWSER_TEST_F(ContextualTasksUiServiceRearchitectureEnabledTest,
                       SidePanelNavigation_ThirdPartyUrl_RoutesToTabStrip) {
  ContextualTasksUiService* ui_service =
      ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  GURL initial_url("https://www.google.com/search?q=test");
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();

  ui_service->StartTaskUiInSidePanel(browser(), tab, initial_url, nullptr);

  auto* controller = ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return controller && controller->IsPanelOpenForContextualTask();
  }));

  content::WebContents* panel_contents = controller->GetActiveWebContents();
  ASSERT_TRUE(panel_contents);

  auto* aim_service = static_cast<MockAimEligibilityService*>(
      AimEligibilityServiceFactory::GetForProfile(browser()->GetProfile()));
  GURL third_party_url("https://example.com/article");
  ON_CALL(*aim_service, IsAimUrl(testing::_, testing::_))
      .WillByDefault(testing::Return(false));

  int initial_tab_count = browser()->GetTabStripModel()->count();

  content::OpenURLParams params =
      content::OpenURLParams::CreateBrowserInitiated(
          third_party_url, ui::mojom::WindowOpenDisposition::kCurrentTab,
          ui::PAGE_TRANSITION_LINK);

  bool handled = ui_service->HandleNavigation(
      params, panel_contents, /*is_from_embedded_page=*/true,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/true,
      std::nullopt, std::nullopt, blink::mojom::WindowFeatures());
  EXPECT_TRUE(handled);

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return browser()->GetTabStripModel()->count() == initial_tab_count + 1;
  }));
  EXPECT_EQ(browser()
                ->GetTabStripModel()
                ->GetActiveTab()
                ->GetContents()
                ->GetVisibleURL(),
            third_party_url);
  EXPECT_TRUE(controller->IsPanelOpenForContextualTask());
  EXPECT_TRUE(controller->GetCurrentTask().has_value());
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksUiServiceRearchitectureEnabledTest,
    SidePanelWebViewOpenURLFromTab_ActivatedLinkClick_KeepsSidePanelOpen) {
  ContextualTasksUiService* ui_service =
      ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  GURL initial_url("https://www.google.com/search?q=test");
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();

  ui_service->StartTaskUiInSidePanel(browser(), tab, initial_url, nullptr);

  auto* controller = ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return controller && controller->IsPanelOpenForContextualTask();
  }));

  content::WebContents* panel_contents = controller->GetActiveWebContents();
  ASSERT_TRUE(panel_contents);
  content::WaitForLoadStop(panel_contents);
  std::optional<ContextualTask> initial_task = controller->GetCurrentTask();
  ASSERT_TRUE(initial_task.has_value());

  auto* aim_service = static_cast<MockAimEligibilityService*>(
      AimEligibilityServiceFactory::GetForProfile(browser()->GetProfile()));
  GURL third_party_url("https://example.com/article");
  ON_CALL(*aim_service, IsAimUrl(testing::_, testing::_))
      .WillByDefault(testing::Return(false));

  content::RenderFrameHost* panel_rfh = panel_contents->GetPrimaryMainFrame();
  ASSERT_TRUE(panel_rfh);
  EXPECT_TRUE(content::ExecJs(panel_rfh, "true"));
  ASSERT_TRUE(panel_rfh->HasTransientUserActivation());

  int initial_tab_count = browser()->GetTabStripModel()->count();

  content::OpenURLParams params(
      third_party_url, content::Referrer(),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui::PAGE_TRANSITION_LINK, /*is_renderer_initiated=*/true);
  params.user_gesture = true;
  params.source_render_process_id = panel_rfh->GetProcess()->GetDeprecatedID();
  params.source_render_frame_id = panel_rfh->GetRoutingID();

  panel_contents->OpenURL(params, /*navigation_handle_callback=*/{});

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return browser()->GetTabStripModel()->count() == initial_tab_count + 1;
  }));
  EXPECT_EQ(browser()
                ->GetTabStripModel()
                ->GetActiveTab()
                ->GetContents()
                ->GetVisibleURL(),
            third_party_url);
  EXPECT_TRUE(controller->IsPanelOpenForContextualTask());
  ASSERT_TRUE(controller->GetCurrentTask().has_value());
  EXPECT_EQ(controller->GetCurrentTask()->GetTaskId(),
            initial_task->GetTaskId());
}

namespace {

std::unique_ptr<net::test_server::HttpResponse> HandleWindowOpenTestRequest(
    const net::test_server::HttpRequest& request) {
  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_code(net::HTTP_OK);
  response->set_content_type("text/html");
  if (request.GetURL().GetPath() == "/panel") {
    response->set_content(
        "<!doctype html><html><body>panel"
        "<a id=\"cite\" href=\"/article#:~:text=highlight\" "
        "target=\"_blank\">cite</a></body></html>");
    return response;
  }
  if (request.GetURL().GetPath() == "/article") {
    response->set_content(
        "<!doctype html><html><body>some text to highlight</body></html>");
    return response;
  }
  if (request.GetURL().GetPath() == "/child") {
    response->set_content(
        "<!doctype html><html><body>child<script>"
        "if (window.opener) { window.opener.postMessage('phoenix_ack', '*'); }"
        "</script></body></html>");
    return response;
  }
  if (request.GetURL().GetPath() == "/hijacked") {
    response->set_content("<!doctype html><html><body>hijacked</body></html>");
    return response;
  }
  return nullptr;
}

void FlushCurrentSequence() {
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

}  // namespace

// Verifies that a child tab opened from the side panel cannot navigate
// `window.opener` to `about:blank` to inject script and hijack the panel. The
// navigation is canceled before commit, leaving the side panel URL and tab
// count unchanged (https://crbug.com/595190491).
IN_PROC_BROWSER_TEST_F(
    ContextualTasksUiServiceRearchitectureEnabledTest,
    SidePanelWindowOpen_ChildOpenerAboutBlankPivot_IsBlocked) {
  embedded_test_server()->RegisterRequestHandler(
      base::BindRepeating(&HandleWindowOpenTestRequest));
  ASSERT_TRUE(embedded_test_server()->Start());

  const GURL panel_url = embedded_test_server()->GetURL("panel.test", "/panel");
  const GURL child_url =
      embedded_test_server()->GetURL("merchant.test", "/child");
  const GURL hijacked_url =
      embedded_test_server()->GetURL("attacker.test", "/hijacked");

  ContextualTasksUiService* ui_service =
      ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ui_service->StartTaskUiInSidePanel(browser(), tab, panel_url, nullptr);

  auto* controller = ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return controller && controller->IsPanelOpenForContextualTask();
  }));

  content::WebContents* panel_contents = controller->GetActiveWebContents();
  ASSERT_TRUE(panel_contents);
  content::WaitForLoadStop(panel_contents);
  const GURL committed_panel_url = panel_contents->GetLastCommittedURL();

  auto* aim_service = static_cast<MockAimEligibilityService*>(
      AimEligibilityServiceFactory::GetForProfile(browser()->GetProfile()));
  ON_CALL(*aim_service, IsAimUrl(testing::_, testing::_))
      .WillByDefault(testing::Return(false));

  static constexpr char kWindowOpenAndAwaitAckScript[] = R"(
    new Promise((resolve) => {
      window.addEventListener('message', (event) => {
        if (event.data === 'phoenix_ack') {
          resolve('ack');
        }
      });
      const child = window.open($1, '_blank', $2);
      if (!child) {
        resolve('null_window');
      }
    });
  )";
  const int initial_tab_count = browser()->GetTabStripModel()->count();
  ASSERT_EQ("ack",
            content::EvalJs(panel_contents,
                            content::JsReplace(kWindowOpenAndAwaitAckScript,
                                               child_url, "")));
  ASSERT_EQ(browser()->GetTabStripModel()->count(), initial_tab_count + 1);

  content::WebContents* child_contents =
      browser()->GetTabStripModel()->GetActiveTab()->GetContents();
  ASSERT_EQ(child_contents->GetLastCommittedURL(), child_url);

  // Attempting to navigate the side panel to `about:blank` via
  // `window.opener.location` must be canceled before commit. Without the
  // commit-without-URLLoader throttle, `about:blank` commits with the child
  // tab's origin, allowing the child tab to inject script into `window.opener`
  // and navigate from within `panel_contents` past the cross-WebContents check.
  const GURL about_blank_url(url::kAboutBlankURL);
  content::TestNavigationManager about_blank_nav_manager(panel_contents,
                                                         about_blank_url);
  ASSERT_TRUE(content::ExecJs(child_contents,
                              "window.opener.location = 'about:blank';",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  ASSERT_TRUE(about_blank_nav_manager.WaitForNavigationFinished());
  FlushCurrentSequence();

  const std::string pivot_result =
      content::EvalJs(child_contents,
                      content::JsReplace(
                          "(() => {"
                          "  try {"
                          "    const doc = window.opener.document;"
                          "    const script = doc.createElement('script');"
                          "    script.textContent = 'window.location.href = ' +"
                          "        JSON.stringify($1) + ';';"
                          "    doc.body.appendChild(script);"
                          "    return 'pivoted';"
                          "  } catch (e) {"
                          "    return 'blocked';"
                          "  }"
                          "})()",
                          hijacked_url),
                      content::EXECUTE_SCRIPT_NO_USER_GESTURE)
          .ExtractString();
  if (pivot_result == "pivoted") {
    EXPECT_TRUE(base::test::RunUntil([&]() {
      return browser()->GetTabStripModel()->count() > initial_tab_count + 1;
    }));
  }

  EXPECT_FALSE(about_blank_nav_manager.was_committed());
  EXPECT_EQ("blocked", pivot_result);
  EXPECT_EQ(panel_contents->GetLastCommittedURL(), committed_panel_url);
  EXPECT_EQ(browser()->GetTabStripModel()->count(), initial_tab_count + 1);
}

// Verifies that a cross-origin subframe inside the side panel cannot navigate
// the primary main frame to `about:blank` or a `blob:` URL. Both attempts are
// canceled before commit, keeping the side panel on its original URL
// (https://crbug.com/595190491).
IN_PROC_BROWSER_TEST_F(
    ContextualTasksUiServiceRearchitectureEnabledTest,
    SidePanelNavigation_SubframeAboutBlankAndBlobPivot_IsBlocked) {
  embedded_test_server()->RegisterRequestHandler(
      base::BindRepeating(&HandleWindowOpenTestRequest));
  ASSERT_TRUE(embedded_test_server()->Start());

  const GURL panel_url = embedded_test_server()->GetURL("panel.test", "/panel");
  const GURL subframe_url =
      embedded_test_server()->GetURL("subframe.test", "/article");

  ContextualTasksUiService* ui_service =
      ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ui_service->StartTaskUiInSidePanel(browser(), tab, panel_url, nullptr);

  auto* controller = ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return controller && controller->IsPanelOpenForContextualTask();
  }));

  content::WebContents* panel_contents = controller->GetActiveWebContents();
  ASSERT_TRUE(panel_contents);
  content::WaitForLoadStop(panel_contents);
  const GURL committed_panel_url = panel_contents->GetLastCommittedURL();

  auto* aim_service = static_cast<MockAimEligibilityService*>(
      AimEligibilityServiceFactory::GetForProfile(browser()->GetProfile()));
  ON_CALL(*aim_service, IsAimUrl(testing::_, testing::_))
      .WillByDefault(testing::Return(false));

  // Embed a cross-origin subframe inside the side panel.
  ASSERT_EQ(true,
            content::EvalJs(panel_contents,
                            content::JsReplace(
                                "new Promise((resolve) => {"
                                "  const f = document.createElement('iframe');"
                                "  f.onload = () => resolve(true);"
                                "  f.src = $1;"
                                "  document.body.appendChild(f);"
                                "});",
                                subframe_url)));

  content::RenderFrameHost* subframe_rfh =
      content::ChildFrameAt(panel_contents->GetPrimaryMainFrame(), 0);
  ASSERT_NE(subframe_rfh, nullptr);
  ASSERT_EQ(subframe_rfh->GetLastCommittedURL(), subframe_url);
  ASSERT_FALSE(subframe_rfh->IsErrorDocument());

  // Attempting to pivot the side panel's primary main frame from the subframe
  // to `about:blank` or a `blob:` URL must be canceled.
  {
    const GURL about_blank_url(url::kAboutBlankURL);
    content::TestNavigationManager nav_manager(panel_contents, about_blank_url);
    ASSERT_TRUE(
        content::ExecJs(subframe_rfh, "window.top.location = 'about:blank';"));
    ASSERT_TRUE(nav_manager.WaitForNavigationFinished());
    FlushCurrentSequence();
    EXPECT_FALSE(nav_manager.was_committed());
    EXPECT_EQ(panel_contents->GetLastCommittedURL(), committed_panel_url);
  }
  {
    const std::string blob_url_str =
        content::EvalJs(
            subframe_rfh,
            "URL.createObjectURL(new Blob(['<html><body>spoof</body></html>'],"
            "  {type: 'text/html'}))")
            .ExtractString();
    const GURL blob_url(blob_url_str);
    ASSERT_TRUE(blob_url.SchemeIsBlob());
    content::TestNavigationManager nav_manager(panel_contents, blob_url);
    ASSERT_TRUE(content::ExecJs(
        subframe_rfh,
        content::JsReplace("window.top.location = $1;", blob_url)));
    ASSERT_TRUE(nav_manager.WaitForNavigationFinished());
    FlushCurrentSequence();
    EXPECT_FALSE(nav_manager.was_committed());
    EXPECT_EQ(panel_contents->GetLastCommittedURL(), committed_panel_url);
  }
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksUiServiceRearchitectureEnabledTest,
    SidePanelNavigation_PostRearchitecture_WithHostOverride_RewritesHost) {
  ContextualTasksUiService* ui_service =
      ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  GURL initial_url("https://www.google.com/search?q=test");
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();

  ui_service->StartTaskUiInSidePanel(browser(), tab, initial_url, nullptr);

  auto* controller = ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return controller && controller->IsPanelOpenForContextualTask();
  }));

  content::WebContents* panel_contents = controller->GetActiveWebContents();
  ASSERT_TRUE(panel_contents);

  contextual_tasks::SetForcedEmbeddedPageHostOverride(
      contextual_tasks::HostOverride{"test.google.com"});

  GURL url("https://www.google.com/search?q=host_test&gsc=2&hl=en&cs=" +
           GetExpectedCs());
  content::OpenURLParams params =
      content::OpenURLParams::CreateBrowserInitiated(
          url, ui::mojom::WindowOpenDisposition::kCurrentTab,
          ui::PAGE_TRANSITION_LINK);

  bool handled = ui_service->HandleNavigation(
      params, panel_contents, /*is_from_embedded_page=*/true,
      /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/true,
      std::nullopt, std::nullopt, blink::mojom::WindowFeatures());
  EXPECT_TRUE(handled);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    content::NavigationEntry* entry =
        panel_contents->GetController().GetPendingEntry()
            ? panel_contents->GetController().GetPendingEntry()
            : panel_contents->GetController().GetVisibleEntry();
    return entry && entry->GetURL().host() == "test.google.com";
  }));

  contextual_tasks::SetForcedEmbeddedPageHostOverride(std::nullopt);
}

IN_PROC_BROWSER_TEST_F(ContextualTasksUiServiceBrowserTest, OpenFeedbackUi) {
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kUserFeedbackAllowed,
                                                  true);
  base::HistogramTester histogram_tester;
  ContextualTasksUiService* ui_service =
      ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  ASSERT_NE(ui_service, nullptr);
  const GURL page_url("https://example.com/page");

#if BUILDFLAG(IS_CHROMEOS)
  ash::SystemWebAppManager::GetForTest(browser()->GetProfile())
      ->InstallSystemAppsForTesting();
  const GURL expected_url(base::StrCat(
      {ash::kChromeUIOSFeedbackUrl, "/?description_placeholder_text=",
       base::EscapeQueryParamValue(
           l10n_util::GetStringUTF8(IDS_LENS_SEND_FEEDBACK),
           /*use_plus=*/false),
       "&category_tag=cobrowse&page_url=",
       base::EscapeQueryParamValue(page_url.spec(), /*use_plus=*/false)}));
  content::TestNavigationObserver navigation_observer(expected_url);
  navigation_observer.StartWatchingNewWebContents();

  ui_service->OpenFeedbackUi(browser(), page_url);
  navigation_observer.Wait();

  EXPECT_EQ(FeedbackDialog::GetInstanceForTest(), nullptr);
  EXPECT_EQ(expected_url, GlobalBrowserCollection::GetInstance()
                              ->GetLastActiveBrowser()
                              ->GetTabStripModel()
                              ->GetActiveWebContents()
                              ->GetVisibleURL());
#else
  ui_service->OpenFeedbackUi(browser(), page_url);

  ASSERT_NE(FeedbackDialog::GetInstanceForTest(), nullptr);
  base::DictValue dialog_args = base::test::ParseJsonDict(
      FeedbackDialog::GetInstanceForTest()->GetDialogArgs());
  EXPECT_EQ(dialog_args.FindStr("categoryTag"), "cobrowse");
  EXPECT_EQ(dialog_args.FindStr("pageUrl"), page_url.spec());
  EXPECT_EQ(dialog_args.FindStr("flow"), "regular");
  EXPECT_EQ(dialog_args.FindInt("productId"), std::nullopt);
#endif

  histogram_tester.ExpectUniqueSample(
      "Feedback.RequestSource", feedback::kFeedbackSourceContextualTasks, 1);
}

#if BUILDFLAG(IS_CHROMEOS)
class ContextualTasksLockedFullscreenBrowserTest
    : public ContextualTasksUiServiceZeroStateTestBase,
      public testing::WithParamInterface<bool> {
 public:
  ContextualTasksLockedFullscreenBrowserTest() {
    if (GetParam()) {
      feature_list_.InitWithFeatures(
          {contextual_tasks::kContextualTasks,
           contextual_tasks::kContextualTasksRearchitecture,
           contextual_tasks::kContextualTasksSidePanelRearchitecture},
          {});
    } else {
      feature_list_.InitWithFeatures(
          {contextual_tasks::kContextualTasks},
          {contextual_tasks::kContextualTasksRearchitecture,
           contextual_tasks::kContextualTasksSidePanelRearchitecture});
    }
  }

 protected:
  void SetLockedFullscreen(bool locked) {
    if (features::IsUseUnifiedLockedStateControllerEnabled()) {
      auto* controller = chromeos::LockedStateController::From(browser());
      ASSERT_TRUE(controller);
      if (locked) {
        controller->Lock(chromeos::LockedState::kExtensionLocked);
      } else {
        controller->Unlock(controller->GetState());
      }
      return;
    }
    gfx::NativeWindow window = browser()->GetWindow()->GetNativeWindow();
    if (locked) {
      ash::PinWindow(window, /*trusted=*/true);
    } else {
      ash::UnpinWindow(window);
    }
    chrome::BrowserCommandController::From(browser())
        ->LockedFullscreenStateChanged();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_P(ContextualTasksLockedFullscreenBrowserTest,
                       ClosesSidePanelOnLockAndBlocksReopen) {
  ContextualTasksUiService* ui_service =
      ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  auto* controller = ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(ui_service);
  ASSERT_TRUE(controller);

  // Open the Contextual Tasks side panel on Tab 0.
  GURL page_url("data:text/html,<html><body>exam</body></html>");
  ASSERT_TRUE(AddTabAtIndex(0, page_url, ui::PAGE_TRANSITION_TYPED));
  tabs::TabInterface* tab0 = browser()->GetTabStripModel()->GetActiveTab();
  GURL task_url("https://www.google.com/search?q=test1");
  ui_service->StartTaskUiInSidePanel(browser(), tab0, task_url, nullptr);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return controller->IsPanelOpenForContextualTask(); }));

  // Open a second tab and open a second Contextual Tasks panel so Tab 0's
  // task remains cached in the background.
  ASSERT_TRUE(AddTabAtIndex(1, page_url, ui::PAGE_TRANSITION_TYPED));
  tabs::TabInterface* tab1 = browser()->GetTabStripModel()->GetActiveTab();
  GURL task_url2("https://www.google.com/search?q=test2");
  ui_service->StartTaskUiInSidePanel(browser(), tab1, task_url2, nullptr);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return controller->IsPanelOpenForContextualTask(); }));
  EXPECT_GE(controller->GetNumberOfActiveTasks(), 1u);

  // Entering locked fullscreen closes the panel synchronously and clears
  // cached tasks across tabs.
  SetLockedFullscreen(true);
  EXPECT_FALSE(controller->IsPanelOpenForContextualTask());
  EXPECT_EQ(controller->GetNumberOfActiveTasks(), 0u);

  // Switching back to Tab 0 while locked does not resurrect its cached panel.
  browser()->GetTabStripModel()->ActivateTabAt(0);
  EXPECT_FALSE(controller->IsPanelOpenForContextualTask());

  // Reopen attempts via coordinator and UI service are blocked while locked.
  controller->Show();
  EXPECT_FALSE(controller->IsPanelOpenForContextualTask());

  ui_service->StartTaskUiInSidePanel(browser(), tab0, task_url, nullptr);
  EXPECT_FALSE(controller->IsPanelOpenForContextualTask());

  const int tab_count_before_link_click =
      browser()->GetTabStripModel()->count();
  ui_service->OnThreadLinkClicked(
      GURL("https://example.com/answer"), base::Uuid::GenerateRandomV4(),
      tab0->GetWeakPtr(), browser()->GetWeakPtr(), url::Origin());
  EXPECT_EQ(browser()->GetTabStripModel()->count(),
            tab_count_before_link_click);
  EXPECT_FALSE(controller->IsPanelOpenForContextualTask());

  // Exiting locked fullscreen allows opening the side panel again.
  SetLockedFullscreen(false);
  ui_service->StartTaskUiInSidePanel(browser(), tab0, task_url, nullptr);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return controller->IsPanelOpenForContextualTask(); }));
}

INSTANTIATE_TEST_SUITE_P(All,
                         ContextualTasksLockedFullscreenBrowserTest,
                         testing::Bool());
#endif  // BUILDFLAG(IS_CHROMEOS)

// Verifies server-redirect containment inside the Contextual Tasks side panel
// webview. Test bodies and lifecycle hooks run on the browser UI thread, while
// `HandleHttpsRequest` runs on `https_server_`'s IO thread and accesses only
// `https_server_` (read-only after startup). `TearDownOnMainThread()` calls
// `https_server_.ShutdownAndWaitUntilComplete()` and `https_server_` is
// declared last so its IO thread stops before any fixture member is destroyed.
class ContextualTasksSidePanelRedirectBrowserTest
    : public InProcessBrowserTest {
 public:
  static constexpr char kAllowedHost[] = "g.ai";
  static constexpr char kExternalHost[] = "external.test";
  static constexpr char kTestEmail[] = "user@example.com";

  ContextualTasksSidePanelRedirectBrowserTest()
      : https_server_(net::EmbeddedTestServer::TYPE_HTTPS) {
    feature_list_.InitWithFeatures({kContextualTasksSidePanel},
                                   {kContextualTasksRearchitecture,
                                    kContextualTasksSidePanelRearchitecture});
  }

  void SetUp() override {
    // Safe to use `base::Unretained(this)`: `https_server_` is shut down in
    // `TearDownOnMainThread()` and declared last so its IO thread stops before
    // any fixture member accessed by `HandleHttpsRequest` is destroyed.
    https_server_.RegisterRequestHandler(base::BindRepeating(
        &ContextualTasksSidePanelRedirectBrowserTest::HandleHttpsRequest,
        base::Unretained(this)));
    ASSERT_TRUE(https_server_.InitializeAndListen());
    InProcessBrowserTest::SetUp();
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    InProcessBrowserTest::SetUpCommandLine(command_line);
    mock_cert_verifier_.SetUpCommandLine(command_line);
  }

  void SetUpInProcessBrowserTestFixture() override {
    InProcessBrowserTest::SetUpInProcessBrowserTestFixture();
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(base::BindRepeating(
                &ContextualTasksSidePanelRedirectBrowserTest::
                    OnWillCreateBrowserContextServices,
                base::Unretained(this)));
    mock_cert_verifier_.SetUpInProcessBrowserTestFixture();
  }

  void TearDownInProcessBrowserTestFixture() override {
    mock_cert_verifier_.TearDownInProcessBrowserTestFixture();
    InProcessBrowserTest::TearDownInProcessBrowserTestFixture();
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    mock_cert_verifier_.mock_cert_verifier()->set_default_result(net::OK);
    host_resolver()->AddRule("*", "127.0.0.1");
    https_server_.StartAcceptingConnections();

    identity_test_env_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(
            browser()->GetProfile());
    signin::IdentityTestEnvironment* identity_env =
        identity_test_env_adaptor_->identity_test_env();
    identity_env->MakePrimaryAccountAvailable(kTestEmail,
                                              signin::ConsentLevel::kSignin);
    identity_env->SetAutomaticIssueOfAccessTokens(true);
  }

  void TearDownOnMainThread() override {
    EXPECT_TRUE(https_server_.ShutdownAndWaitUntilComplete());
    identity_test_env_adaptor_.reset();
    InProcessBrowserTest::TearDownOnMainThread();
  }

 protected:
  void OnWillCreateBrowserContextServices(content::BrowserContext* context) {
    IdentityTestEnvironmentProfileAdaptor::
        SetIdentityTestEnvironmentFactoriesOnBrowserContext(context);
    AimEligibilityServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating([](content::BrowserContext* ctx)
                                         -> std::unique_ptr<KeyedService> {
          Profile* profile = Profile::FromBrowserContext(ctx);
          auto service =
              std::make_unique<testing::NiceMock<MockAimEligibilityService>>(
                  *profile->GetPrefs(), /*template_url_service=*/nullptr,
                  /*url_loader_factory=*/nullptr,
                  /*identity_manager=*/nullptr);
          auto* raw = service.get();
          ON_CALL(*raw, IsAimEligible()).WillByDefault(testing::Return(true));
          ON_CALL(*raw, IsCobrowseEligible())
              .WillByDefault(testing::Return(true));
          ON_CALL(*raw, IsAimUrl(testing::_, testing::_))
              .WillByDefault([raw](const GURL& url,
                                   std::optional<HostOverride> host_override) {
                return raw->AimEligibilityService::IsAimUrl(url, host_override);
              });
          ON_CALL(*raw, IsAimHost(testing::_, testing::_))
              .WillByDefault([raw](const GURL& url,
                                   std::optional<HostOverride> host_override) {
                return raw->AimEligibilityService::IsAimHost(url,
                                                             host_override);
              });
          ON_CALL(*raw, HasAimUrlParams(testing::_))
              .WillByDefault([raw](const GURL& url) {
                return raw->AimEligibilityService::HasAimUrlParams(url);
              });
          return service;
        }));
  }

  std::unique_ptr<net::test_server::HttpResponse> HandleHttpsRequest(
      const net::test_server::HttpRequest& request) {
    const GURL request_url = request.GetURL();
    if (request_url.path() == "/start") {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html; charset=utf-8");
      response->set_content(
          "<!doctype html><html><body><a id='redirect-link' "
          "href='/redirect'>go</a></body></html>");
      return response;
    }
    if (request_url.path() == "/redirect") {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_FOUND);
      response->AddCustomHeader(
          "Location", https_server_.GetURL(kExternalHost, "/target").spec());
      return response;
    }
    if (request_url.path() == "/target") {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html; charset=utf-8");
      response->set_content(
          "<!doctype html><html><body>external-target</body></html>");
      return response;
    }
    return nullptr;
  }

  content::WebContents* OpenLegacySidePanelAndWaitForGuest(
      const GURL& start_url) {
    ContextualTasksUiService* ui_service =
        ContextualTasksUiServiceFactory::GetForBrowserContext(
            browser()->GetProfile());
    tabs::TabInterface* active_tab =
        browser()->GetTabStripModel()->GetActiveTab();
    ui_service->StartTaskUiInSidePanel(browser(), active_tab, start_url,
                                       /*session_handle=*/nullptr);
    auto* controller = ContextualTasksPanelController::From(browser());
    if (!base::test::RunUntil([&]() {
          return controller && controller->IsPanelOpenForContextualTask();
        })) {
      return nullptr;
    }

    content::WebContents* panel_contents = controller->GetActiveWebContents();
    if (!panel_contents) {
      return nullptr;
    }
    content::WebContents* guest_wc = nullptr;
    if (!base::test::RunUntil([&]() {
          std::vector<content::WebContents*> inner =
              panel_contents->GetInnerWebContents();
          if (inner.empty()) {
            return false;
          }
          guest_wc = inner[0];
          return guest_wc != nullptr;
        })) {
      return nullptr;
    }
    if (!base::test::RunUntil([&]() {
          const GURL& committed = guest_wc->GetLastCommittedURL();
          return committed.SchemeIs(url::kHttpsScheme) &&
                 committed.host() == kAllowedHost &&
                 committed.path() == "/start" && !guest_wc->IsLoading();
        })) {
      return nullptr;
    }
    return guest_wc;
  }

  base::test::ScopedFeatureList feature_list_;
  content::ContentMockCertVerifier mock_cert_verifier_;
  base::CallbackListSubscription create_services_subscription_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_adaptor_;
  // Declared last so `~EmbeddedTestServer()` stops its IO thread before any
  // state accessed by `HandleHttpsRequest` is destroyed.
  net::EmbeddedTestServer https_server_;
};

IN_PROC_BROWSER_TEST_F(ContextualTasksSidePanelRedirectBrowserTest,
                       ParamlessRedirectWithGestureRoutesToTabAndNotGuest) {
  const GURL start_url =
      https_server_.GetURL(kAllowedHost, "/start?gsc=2&hl=en&cs=0");
  const GURL external_url = https_server_.GetURL(kExternalHost, "/target");

  content::WebContents* guest_wc =
      OpenLegacySidePanelAndWaitForGuest(start_url);
  ASSERT_NE(guest_wc, nullptr);

  // Trigger a browser-verified user-gestured click on a param-less allowlisted
  // link that redirects to an external origin. The browser re-dispatch must
  // enforce containment across the redirect and route the external target to a
  // tab.
  blink::WebMouseEvent mouse_event(blink::WebInputEvent::Type::kMouseDown,
                                   blink::WebInputEvent::kNoModifiers,
                                   ui::EventTimeForNow());
  mouse_event.button = blink::WebMouseEvent::Button::kLeft;
  guest_wc->GetPrimaryMainFrame()
      ->GetRenderWidgetHost()
      ->SimulateUserInteraction(mouse_event);
  ASSERT_TRUE(guest_wc->HasRecentInteraction());
  ASSERT_TRUE(content::ExecJs(
      guest_wc, "document.getElementById('redirect-link').click();"));

  content::WebContents* routed_tab_wc = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&]() {
    TabStripModel* tabs = browser()->GetTabStripModel();
    for (int i = 0; i < tabs->count(); ++i) {
      content::WebContents* wc = tabs->GetWebContentsAt(i);
      if (wc && wc->GetLastCommittedURL() == external_url && !wc->IsLoading()) {
        routed_tab_wc = wc;
        return true;
      }
    }
    return false;
  })) << "guest_url="
      << guest_wc->GetLastCommittedURL().spec()
      << " tab_count=" << browser()->GetTabStripModel()->count();

  EXPECT_NE(routed_tab_wc, guest_wc);
  EXPECT_EQ(guest_wc->GetLastCommittedURL().host(), kAllowedHost);
  EXPECT_EQ("prompt",
            content::EvalJs(routed_tab_wc,
                            "(async () => (await navigator.permissions.query("
                            "{name: 'clipboard-read'})).state)()",
                            content::EXECUTE_SCRIPT_NO_USER_GESTURE)
                .ExtractString());
}

IN_PROC_BROWSER_TEST_F(ContextualTasksSidePanelRedirectBrowserTest,
                       ParamlessRedirectWithoutGestureRoutesToTabAndNotGuest) {
  const GURL start_url =
      https_server_.GetURL(kAllowedHost, "/start?gsc=2&hl=en&cs=0");
  const GURL redirect_without_params =
      https_server_.GetURL(kAllowedHost, "/redirect");
  const GURL external_url = https_server_.GetURL(kExternalHost, "/target");

  content::WebContents* guest_wc =
      OpenLegacySidePanelAndWaitForGuest(start_url);
  ASSERT_NE(guest_wc, nullptr);

  ASSERT_TRUE(content::ExecJs(
      guest_wc,
      content::JsReplace("window.location.href = $1;", redirect_without_params),
      content::EXECUTE_SCRIPT_NO_USER_GESTURE));

  content::WebContents* routed_tab_wc = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&]() {
    TabStripModel* tabs = browser()->GetTabStripModel();
    for (int i = 0; i < tabs->count(); ++i) {
      content::WebContents* wc = tabs->GetWebContentsAt(i);
      if (wc && wc->GetLastCommittedURL() == external_url && !wc->IsLoading()) {
        routed_tab_wc = wc;
        return true;
      }
    }
    return false;
  })) << "guest_url="
      << guest_wc->GetLastCommittedURL().spec()
      << " tab_count=" << browser()->GetTabStripModel()->count();

  EXPECT_NE(routed_tab_wc, guest_wc);
  EXPECT_EQ(guest_wc->GetLastCommittedURL().host(), kAllowedHost);
  EXPECT_EQ("prompt",
            content::EvalJs(routed_tab_wc,
                            "(async () => (await navigator.permissions.query("
                            "{name: 'clipboard-read'})).state)()",
                            content::EXECUTE_SCRIPT_NO_USER_GESTURE)
                .ExtractString());
}

}  // namespace contextual_tasks
