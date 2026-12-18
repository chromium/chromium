// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_ui.h"

#include "base/functional/bind.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/unguessable_token.h"
#include "base/uuid.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/contextual_search/contextual_search_service_factory.h"
#include "chrome/browser/contextual_search/contextual_search_web_contents_helper.h"
#include "chrome/browser/contextual_tasks/contextual_tasks.mojom.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_composebox_handler.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_cookie_synchronizer.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_eligibility_manager.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_controller.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_permission_controller.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_side_panel_coordinator.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_toolbar.mojom.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_types.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_base.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_delegate_desktop.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_utils.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/contextual_tasks/contextual_tasks_location_bar.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/location_bar/location_bar_override_data.h"
#include "chrome/browser/ui/views/bubble_anchor_util_views.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/permissions/chip/chip_controller.h"
#include "chrome/browser/ui/views/permissions/chip/permission_chip_view.h"
#include "chrome/browser/ui/views/permissions/chip/webui_permission_chip.h"
#include "chrome/browser/ui/views/permissions/chip/webui_permission_dashboard.h"
#include "chrome/browser/ui/views/permissions/embedded_permission_prompt_base_view.h"
#include "chrome/browser/ui/views/permissions/permission_prompt_bubble_base_view.h"
#include "chrome/test/permissions/permission_request_manager_test_api.h"
#include "components/content_settings/browser/page_specific_content_settings.h"
#include "components/permissions/permission_prompt_observer.h"
#include "components/permissions/permission_request_manager.h"
#include "components/permissions/permission_uma_constants.h"
#include "components/permissions/request_type.h"
#include "components/permissions/test/mock_permission_request.h"
#include "components/permissions/test/permission_request_observer.h"
#include "third_party/blink/public/common/features_generated.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_test_util.h"
#include "ui/views/widget/widget.h"
#include "ui/webui/tracked_element/tracked_element_handler.h"
#include "ui/webui/tracked_element/tracked_element_handler_document_singleton.h"
#endif
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/lens/lens_search_controller.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/contextual_search/contextual_search_service.h"
#include "components/contextual_search/input_state_model.h"
#include "components/contextual_tasks/public/contextual_task_context.h"
#include "components/contextual_tasks/public/contextual_tasks_service.h"
#include "components/contextual_tasks/public/features.h"
#include "components/contextual_tasks/public/mock_contextual_tasks_service.h"
#include "components/contextual_tasks/public/prefs.h"
#include "components/lens/lens_overlay_invocation_source.h"
#include "components/omnibox/browser/mock_aim_eligibility_service.h"
#include "components/omnibox/browser/searchbox.mojom.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/tabs/public/tab_interface.h"
#include "components/zoom/zoom_controller.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_web_ui.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "net/base/url_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/lens_server_proto/aim_communication.pb.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/ui_base_switches.h"
#include "ui/webui/resources/cr_components/composebox/composebox.mojom.h"

#if defined(USE_AURA)
#include <memory>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/command_line.h"
#include "build/build_config.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_scrim_view.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_web_view.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/views/interaction/browser_elements_views.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/keyed_service/core/keyed_service.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/visibility.h"
#include "content/public/common/referrer.h"
#include "net/dns/mock_host_resolver.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/controllable_http_response.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "third_party/omnibox_proto/chrome_aim_entry_point.pb.h"
#include "ui/aura/window.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"
#if BUILDFLAG(IS_WIN)
#include "ui/base/ui_base_features.h"
#endif
#endif

namespace {

const char kTestEmail[] = "test@example.com";

using testing::_;
using testing::Invoke;

// Mock the Page interface to verify calls from C++ to the Renderer (JS).
class MockContextualTasksPage : public contextual_tasks::mojom::Page {
 public:
  MockContextualTasksPage() = default;
  ~MockContextualTasksPage() override = default;

  MOCK_METHOD(void, SetOAuthToken, (const std::string& token), (override));
  MOCK_METHOD(void, OnCookieSyncCompleted, (), (override));
  MOCK_METHOD(void, SetThreadTitle, (const std::string& title), (override));
  MOCK_METHOD(void, OnSidePanelStateChanged, (), (override));
  MOCK_METHOD(void, FocusComposebox, (), (override));
  MOCK_METHOD(void,
              PostAimMessage,
              (const std::vector<uint8_t>& message),
              (override));
  MOCK_METHOD(void, OnHandshakeComplete, (), (override));
  MOCK_METHOD(void, HideInput, (), (override));
  MOCK_METHOD(void, RestoreInput, (), (override));
  MOCK_METHOD(void, EnterBasicMode, (), (override));
  MOCK_METHOD(void, ExitBasicMode, (), (override));
  MOCK_METHOD(void, OnZeroStateChange, (bool is_zero_state), (override));
  MOCK_METHOD(void, SetInNlm, (bool in_nlm), (override));
  MOCK_METHOD(void,
              OnWindowClosed,
              (const contextual_tasks::ContextualWindowId& window_id),
              (override));
  MOCK_METHOD(void,
              OnLensOverlayStateChanged,
              (bool is_showing, bool maybe_show_overlay_hint_text),
              (override));
  MOCK_METHOD(void,
              SetTaskDetails,
              (const base::Uuid&, const GURL&, bool),
              (override));
  MOCK_METHOD(void, ShowErrorPage, (), (override));
  MOCK_METHOD(void, HideErrorPage, (), (override));
  MOCK_METHOD(void, ShowOauthErrorDialog, (), (override));
  MOCK_METHOD(void,
              UpdateComposeboxPosition,
              (contextual_tasks::mojom::ComposeboxPositionPtr),
              (override));
  MOCK_METHOD(void, LockInput, (), (override));
  MOCK_METHOD(void, UnlockInput, (), (override));
  MOCK_METHOD(void, TurnOnSmartTabSharing, (), (override));
  MOCK_METHOD(void, ShowSmartTabSharingTryItIph, (), (override));
  MOCK_METHOD(void, ShowSmartTabSharingDefaultOnIph, (), (override));
  MOCK_METHOD(void,
              RemoveInjectedInput,
              (const base::UnguessableToken& file_token),
              (override));
  MOCK_METHOD(void,
              InjectInput,
              (contextual_tasks::mojom::InjectedInputPtr input),
              (override));
  MOCK_METHOD(void,
              ResetForNewThread,
              (const base::Uuid&, const GURL&),
              (override));

  mojo::PendingRemote<contextual_tasks::mojom::Page> BindAndGetRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

 private:
  mojo::Receiver<contextual_tasks::mojom::Page> receiver_{this};
};

class MockLensSearchController : public LensSearchController {
 public:
  explicit MockLensSearchController(tabs::TabInterface* tab)
      : LensSearchController(tab) {}
  ~MockLensSearchController() override = default;

  MOCK_METHOD(void,
              OpenLensOverlay,
              (lens::LensOverlayInvocationSource invocation_source,
               bool should_show_csb),
              (override));
};

class MockContextualTasksCookieSynchronizer
    : public contextual_tasks::ContextualTasksCookieSynchronizer {
 public:
  MockContextualTasksCookieSynchronizer(
      content::BrowserContext* context,
      signin::IdentityManager* identity_manager)
      : ContextualTasksCookieSynchronizer(context, identity_manager) {}
  ~MockContextualTasksCookieSynchronizer() override = default;

  MOCK_METHOD(void,
              CopyCookiesToWebviewStoragePartition,
              (base::OnceClosure callback),
              (override));
};

}  // namespace

class ContextualTasksUIBrowserTest : public InProcessBrowserTest {
 public:
  ContextualTasksUIBrowserTest() {
    feature_list_.InitWithFeatures(
        {contextual_tasks::kContextualTasks,
         contextual_tasks::kContextualTasksForceEntryPointEligibility},
        {});
  }
  ~ContextualTasksUIBrowserTest() override = default;

  // This override is required to inject the FakeProfileOAuth2TokenService
  // factory BEFORE the Browser (and its Profile) are created. This is a
  // requirement for IdentityTestEnvironment to work.
  void SetUpInProcessBrowserTestFixture() override {
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(
                base::BindRepeating(&ContextualTasksUIBrowserTest::
                                        OnWillCreateBrowserContextServices,
                                    base::Unretained(this)));
  }

  // This callback installs the fake factories for IdentityTestEnvironment.
  virtual void OnWillCreateBrowserContextServices(
      content::BrowserContext* context) {
    IdentityTestEnvironmentProfileAdaptor::
        SetIdentityTestEnvironmentFactoriesOnBrowserContext(context);
    contextual_tasks::ContextualTasksServiceFactory::GetInstance()
        ->SetTestingFactory(
            context,
            base::BindRepeating(
                [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
                  return std::make_unique<testing::NiceMock<
                      contextual_tasks::MockContextualTasksService>>();
                }));
    AimEligibilityServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
          Profile* profile = Profile::FromBrowserContext(context);
          return std::make_unique<testing::NiceMock<MockAimEligibilityService>>(
              *profile->GetPrefs(),
              TemplateURLServiceFactory::GetForProfile(profile),
              profile->GetDefaultStoragePartition()
                  ->GetURLLoaderFactoryForBrowserProcess(),
              IdentityManagerFactory::GetForProfile(profile));
        }));
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());

    // Sign in the user so IdentityManager is ready.
    identity_test_environment_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(
            browser()->GetProfile());
    identity_test_env_ =
        identity_test_environment_adaptor_->identity_test_env();
    identity_test_env_->MakePrimaryAccountAvailable(
        kTestEmail, signin::ConsentLevel::kSignin);

    // Setup TestWebUI.
    content::WebContents* web_contents =
        TabListInterface::From(browser())->GetActiveTab()->GetContents();
    test_web_ui_ = std::make_unique<content::TestWebUI>();
    test_web_ui_->set_web_contents(web_contents);

    // Create the ContextualTasksUI which will be used for testing.
    controller_ = std::make_unique<ContextualTasksUI>(test_web_ui_.get());
  }

  void TearDownOnMainThread() override {
    controller_.reset();
    test_web_ui_.reset();
    identity_test_env_ = nullptr;
    identity_test_environment_adaptor_.reset();
    InProcessBrowserTest::TearDownOnMainThread();
  }

  void TriggerOnInnerWebContentsCreated(ContextualTasksUI* controller,
                                        content::WebContents* inner) {
    controller->OnInnerWebContentsCreated(inner);
  }

  void TriggerOnInnerWebContentsCreated(content::WebContents* inner) {
    TriggerOnInnerWebContentsCreated(controller_.get(), inner);
  }

  void TriggerUpdateZoom(ContextualTasksUI* controller) {
    controller->UpdateZoom();
  }

  void TriggerUpdateZoom() { TriggerUpdateZoom(controller_.get()); }

  ContextualTasksComposeboxHandler* GetComposeboxHandler() {
    return static_cast<ContextualTasksComposeboxHandler*>(
        controller_->composebox_handler_.get());
  }

  void CallOnContextRetrievedForActiveTab(
      base::WeakPtr<BrowserWindowInterface> browser,
      int32_t tab_id,
      const GURL& last_committed_url,
      std::unique_ptr<contextual_tasks::ContextualTaskContext> context) {
    controller_->OnContextRetrievedForActiveTab(
        browser, tab_id, last_committed_url, std::move(context));
  }

  MockAimEligibilityService* GetMockAimEligibilityService() {
    return static_cast<MockAimEligibilityService*>(
        AimEligibilityServiceFactory::GetForProfile(browser()->GetProfile()));
  }

 protected:
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_environment_adaptor_;
  raw_ptr<signin::IdentityTestEnvironment> identity_test_env_;
  std::unique_ptr<content::TestWebUI> test_web_ui_;
  std::unique_ptr<ContextualTasksUI> controller_;
  base::CallbackListSubscription create_services_subscription_;
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(ContextualTasksUIBrowserTest,
                       OnSidePanelStateChanged_InTab) {
  testing::NiceMock<MockContextualTasksPage> mock_page;

  mojo::PendingReceiver<contextual_tasks::mojom::PageHandler> handler_receiver;
  controller_->CreatePageHandler(mock_page.BindAndGetRemote(),
                                 std::move(handler_receiver));

  base::RunLoop run_loop;
  // Expect OnSidePanelStateChanged to be called on the page.
  EXPECT_CALL(mock_page, OnSidePanelStateChanged()).Times(1);

  // Expect PostAimMessage to be called with the correct display mode.
  EXPECT_CALL(mock_page, PostAimMessage(_))
      .WillOnce([&run_loop](const std::vector<uint8_t>& message) {
        lens::ClientToAimMessage client_message;
        ASSERT_TRUE(
            client_message.ParseFromArray(message.data(), message.size()));
        ASSERT_TRUE(client_message.has_set_cobrowsing_display_mode());
        EXPECT_EQ(client_message.set_cobrowsing_display_mode()
                      .params()
                      .display_mode(),
                  lens::CobrowsingDisplayModeParams::COBROWSING_TAB);
        run_loop.Quit();
      });

  controller_->OnSidePanelStateChanged();
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_F(ContextualTasksUIBrowserTest,
                       OnSidePanelStateChanged_InSidePanel) {
  // Create a WebContents not associated with a tab.
  std::unique_ptr<content::WebContents> side_panel_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(browser()->GetProfile()));
  auto side_panel_web_ui = std::make_unique<content::TestWebUI>();
  side_panel_web_ui->set_web_contents(side_panel_contents.get());

  auto side_panel_controller =
      std::make_unique<ContextualTasksUI>(side_panel_web_ui.get());

  testing::NiceMock<MockContextualTasksPage> mock_page;
  mojo::PendingReceiver<contextual_tasks::mojom::PageHandler> handler_receiver;
  side_panel_controller->CreatePageHandler(mock_page.BindAndGetRemote(),
                                           std::move(handler_receiver));

  base::RunLoop run_loop;
  EXPECT_CALL(mock_page, OnSidePanelStateChanged()).Times(1);
  EXPECT_CALL(mock_page, PostAimMessage(_))
      .WillOnce([&run_loop](const std::vector<uint8_t>& message) {
        lens::ClientToAimMessage client_message;
        ASSERT_TRUE(
            client_message.ParseFromArray(message.data(), message.size()));
        ASSERT_TRUE(client_message.has_set_cobrowsing_display_mode());
        EXPECT_EQ(client_message.set_cobrowsing_display_mode()
                      .params()
                      .display_mode(),
                  lens::CobrowsingDisplayModeParams::COBROWSING_SIDEPANEL);
        run_loop.Quit();
      });

  side_panel_controller->OnSidePanelStateChanged();
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_F(ContextualTasksUIBrowserTest,
                       TransferNavigationToEmbeddedPage_ExitsBasicMode) {
  testing::NiceMock<MockContextualTasksPage> mock_page;

  mojo::PendingReceiver<contextual_tasks::mojom::PageHandler> handler_receiver;
  controller_->CreatePageHandler(mock_page.BindAndGetRemote(),
                                 std::move(handler_receiver));
  TriggerOnInnerWebContentsCreated(
      browser()->tab_strip_model()->GetActiveWebContents());

  base::RunLoop run_loop;
  EXPECT_CALL(mock_page, ExitBasicMode()).WillOnce([&run_loop]() {
    run_loop.Quit();
  });

  GURL url("https://www.google.com/search?q=test");
  content::OpenURLParams params =
      content::OpenURLParams::CreateBrowserInitiated(
          url, ui::mojom::WindowOpenDisposition::kCurrentTab,
          ui::PAGE_TRANSITION_LINK);
  controller_->TransferNavigationToEmbeddedPage(params);
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_F(ContextualTasksUIBrowserTest, HandleLensButtonClick) {
  // Setup LensController
  auto override =
      tabs::TabFeatures::GetUserDataFactoryForTesting().AddOverrideForTesting(
          base::BindLambdaForTesting([&](tabs::TabInterface& tab) {
            auto mock = std::make_unique<MockLensSearchController>(&tab);
            EXPECT_CALL(*mock,
                        OpenLensOverlay(lens::LensOverlayInvocationSource::
                                            kContextualTasksComposebox,
                                        true))
                .Times(1);
            return std::unique_ptr<LensSearchController>(std::move(mock));
          }));

  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);

  // Bind pipes
  mojo::PendingReceiver<composebox::mojom::PageHandler> handler_receiver;
  mojo::Remote<composebox::mojom::PageHandler> handler_remote(
      handler_receiver.InitWithNewPipeAndPassRemote());

  mojo::PendingReceiver<searchbox::mojom::PageHandler>
      searchbox_handler_receiver;
  mojo::PendingRemote<searchbox::mojom::Page> searchbox_page;
  std::ignore = searchbox_page.InitWithNewPipeAndPassReceiver();

  // Create PageHandler
  controller_->CreatePageHandler(std::move(handler_receiver),
                                 std::move(searchbox_page),
                                 std::move(searchbox_handler_receiver));

  // Invoke button click
  handler_remote->HandleLensButtonClick();

  // Flush to ensure message processing on UI thread
  handler_remote.FlushForTesting();
}

class ContextualTasksUICookieSyncBrowserTest
    : public ContextualTasksUIBrowserTest {
 public:
  void OnWillCreateBrowserContextServices(
      content::BrowserContext* context) override {
    ContextualTasksUIBrowserTest::OnWillCreateBrowserContextServices(context);
    contextual_tasks::ContextualTasksUiServiceFactory::GetInstance()
        ->SetTestingFactory(
            context,
            base::BindRepeating(
                &ContextualTasksUICookieSyncBrowserTest::CreateMockUiService,
                base::Unretained(this)));
  }

  void TearDownOnMainThread() override {
    ContextualTasksUIBrowserTest::TearDownOnMainThread();
    mock_synchronizer_ = nullptr;
  }

  std::unique_ptr<KeyedService> CreateMockUiService(
      content::BrowserContext* context) {
    Profile* profile = Profile::FromBrowserContext(context);
    auto delegate = std::make_unique<
        contextual_tasks::ContextualTasksUiServiceDelegateDesktop>(profile);
    auto mock = std::make_unique<
        testing::NiceMock<MockContextualTasksCookieSynchronizer>>(
        profile, IdentityManagerFactory::GetForProfile(profile));
    mock_synchronizer_ = mock.get();
    return std::make_unique<contextual_tasks::ContextualTasksUiService>(
        profile, std::move(delegate),
        contextual_tasks::ContextualTasksServiceFactory::GetForProfile(profile),
        IdentityManagerFactory::GetForProfile(profile),
        AimEligibilityServiceFactory::GetForProfile(profile),
        /*eligibility_manager=*/nullptr, std::move(mock));
  }

 protected:
  raw_ptr<MockContextualTasksCookieSynchronizer> mock_synchronizer_ = nullptr;
};

IN_PROC_BROWSER_TEST_F(ContextualTasksUICookieSyncBrowserTest,
                       OnInnerWebContentsCreated_TriggersCookieSync) {
  EXPECT_CALL(*mock_synchronizer_,
              CopyCookiesToWebviewStoragePartition(testing::_))
      .Times(1);

  // Create inner contents to trigger the observer.
  std::unique_ptr<content::WebContents> inner_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(browser()->GetProfile()));

  TriggerOnInnerWebContentsCreated(inner_contents.get());
}

IN_PROC_BROWSER_TEST_F(ContextualTasksUIBrowserTest,
                       OnLensOverlayStateChanged) {
  testing::NiceMock<MockContextualTasksPage> mock_page;

  mojo::PendingReceiver<contextual_tasks::mojom::PageHandler> handler_receiver;
  // The initial call to CreatePageHandler should call
  // OnLensOverlayStateChanged.
  EXPECT_CALL(mock_page, OnLensOverlayStateChanged(
                             /*is_showing=*/false,
                             /*maybe_show_overlay_hint_text=*/false));
  controller_->CreatePageHandler(mock_page.BindAndGetRemote(),
                                 std::move(handler_receiver));

  {
    base::RunLoop run_loop;
    EXPECT_CALL(mock_page,
                OnLensOverlayStateChanged(
                    /*is_showing=*/true, /*maybe_show_overlay_hint_text=*/true))
        .WillOnce(testing::InvokeWithoutArgs(&run_loop, &base::RunLoop::Quit));
    controller_->OnLensOverlayStateChanged(
        true, lens::LensOverlayInvocationSource::kContextualTasksComposebox);
    run_loop.Run();
  }

  {
    base::RunLoop run_loop;
    EXPECT_CALL(mock_page, OnLensOverlayStateChanged(
                               /*is_showing=*/false,
                               /*maybe_show_overlay_hint_text=*/false))
        .WillOnce(testing::InvokeWithoutArgs(&run_loop, &base::RunLoop::Quit));
    controller_->OnLensOverlayStateChanged(
        false, lens::LensOverlayInvocationSource::kAppMenu);
    run_loop.Run();
  }
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksUIBrowserTest,
    OnInnerWebContentsCreated_HandlesMultipleFramesAndReload) {
  // Create first inner contents.
  std::unique_ptr<content::WebContents> inner_contents1 =
      content::WebContents::Create(
          content::WebContents::CreateParams(browser()->GetProfile()));
  GURL url1 = embedded_test_server()->GetURL("/title1.html?1");
  inner_contents1->GetController().LoadURL(
      url1, content::Referrer(), ui::PAGE_TRANSITION_TYPED, std::string());
  EXPECT_TRUE(content::WaitForLoadStop(inner_contents1.get()));
  TriggerOnInnerWebContentsCreated(inner_contents1.get());

  // Verify first inner contents is observed.
  EXPECT_EQ(controller_->GetInnerFrameUrl(), url1);

  // Create second inner contents (should be ignored).
  std::unique_ptr<content::WebContents> inner_contents2 =
      content::WebContents::Create(
          content::WebContents::CreateParams(browser()->GetProfile()));
  GURL url2 = embedded_test_server()->GetURL("/title1.html?2");
  inner_contents2->GetController().LoadURL(
      url2, content::Referrer(), ui::PAGE_TRANSITION_TYPED, std::string());
  EXPECT_TRUE(content::WaitForLoadStop(inner_contents2.get()));
  TriggerOnInnerWebContentsCreated(inner_contents2.get());

  // Verify first inner contents is still observed.
  EXPECT_EQ(controller_->GetInnerFrameUrl(), url1);

  // Navigate the main frame (simulating reload).
  // We use the WebUI's WebContents which is the active tab's WebContents.
  GURL main_url = embedded_test_server()->GetURL("/title1.html?main");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_url));

  // The navigation observer should have reset the embedded page.
  // Verify embedded page is reset (GetInnerFrameUrl returns empty).
  EXPECT_EQ(controller_->GetInnerFrameUrl(), GURL::EmptyGURL());

  // Create a third inner contents (should be accepted now).
  std::unique_ptr<content::WebContents> inner_contents3 =
      content::WebContents::Create(
          content::WebContents::CreateParams(browser()->GetProfile()));
  GURL url3 = embedded_test_server()->GetURL("/title1.html?3");
  inner_contents3->GetController().LoadURL(
      url3, content::Referrer(), ui::PAGE_TRANSITION_TYPED, std::string());
  EXPECT_TRUE(content::WaitForLoadStop(inner_contents3.get()));
  TriggerOnInnerWebContentsCreated(inner_contents3.get());

  // Verify third inner contents is observed.
  EXPECT_EQ(controller_->GetInnerFrameUrl(), url3);
}

IN_PROC_BROWSER_TEST_F(ContextualTasksUIBrowserTest,
                       CanUpdateSuggestedTabContext_ValidSchemes) {
  tabs::TabInterface* tab = TabListInterface::From(browser())->GetActiveTab();
  ASSERT_TRUE(tab);

  // The mock treats every URL as an AI Mode URL by default, and AI Mode URLs
  // are never suggested.
  ON_CALL(*GetMockAimEligibilityService(), IsAimUrl(_, _))
      .WillByDefault(testing::Return(false));

  // No composebox_handler_ initialized yet.
  EXPECT_FALSE(controller_->CanUpdateSuggestedTabContext(
      tab, GURL("http://example.com")));

  mojo::PendingReceiver<composebox::mojom::PageHandler> handler_receiver;
  mojo::Remote<composebox::mojom::PageHandler> handler_remote(
      handler_receiver.InitWithNewPipeAndPassRemote());
  mojo::PendingReceiver<searchbox::mojom::PageHandler>
      searchbox_handler_receiver;
  mojo::PendingRemote<searchbox::mojom::Page> searchbox_page;
  std::ignore = searchbox_page.InitWithNewPipeAndPassReceiver();

  controller_->CreatePageHandler(std::move(handler_receiver),
                                 std::move(searchbox_page),
                                 std::move(searchbox_handler_receiver));

  // Should succeed for http/https/file URLs.
  EXPECT_TRUE(controller_->CanUpdateSuggestedTabContext(
      tab, GURL("http://example.com")));
  EXPECT_TRUE(controller_->CanUpdateSuggestedTabContext(
      tab, GURL("https://example.com")));
  EXPECT_TRUE(controller_->CanUpdateSuggestedTabContext(
      tab, GURL("file:///tmp/test.txt")));

  // Should fail for other schemes.
  EXPECT_FALSE(controller_->CanUpdateSuggestedTabContext(
      tab, GURL("chrome://settings")));
  EXPECT_FALSE(controller_->CanUpdateSuggestedTabContext(
      tab, GURL("data:text/html,test")));
  EXPECT_FALSE(
      controller_->CanUpdateSuggestedTabContext(tab, GURL("about:blank")));

  // Should fail if tab is null.
  EXPECT_FALSE(controller_->CanUpdateSuggestedTabContext(
      nullptr, GURL("http://example.com")));

  // Should fail for invalid URL.
  EXPECT_FALSE(controller_->CanUpdateSuggestedTabContext(tab, GURL()));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksUIBrowserTest,
                       CanUpdateSuggestedTabContext_SiteExclusion) {
  tabs::TabInterface* tab = TabListInterface::From(browser())->GetActiveTab();
  ASSERT_TRUE(tab);

  // The mock treats every URL as an AI Mode URL by default, and AI Mode URLs
  // are never suggested.
  ON_CALL(*GetMockAimEligibilityService(), IsAimUrl(_, _))
      .WillByDefault(testing::Return(false));

  // No composebox_handler_ initialized yet.
  EXPECT_FALSE(controller_->CanUpdateSuggestedTabContext(
      tab, GURL("http://example.com")));

  mojo::PendingReceiver<composebox::mojom::PageHandler> handler_receiver;
  mojo::Remote<composebox::mojom::PageHandler> handler_remote(
      handler_receiver.InitWithNewPipeAndPassRemote());
  mojo::PendingReceiver<searchbox::mojom::PageHandler>
      searchbox_handler_receiver;
  mojo::PendingRemote<searchbox::mojom::Page> searchbox_page;
  std::ignore = searchbox_page.InitWithNewPipeAndPassReceiver();

  controller_->CreatePageHandler(std::move(handler_receiver),
                                 std::move(searchbox_page),
                                 std::move(searchbox_handler_receiver));

  // Add a couple of exclusions and save to prefs.
  base::Time now = base::Time::Now();
  base::DictValue site_exclusions;
  site_exclusions.Set("excluded.com",
                      static_cast<double>(now.InMillisecondsSinceUnixEpoch()));
  contextual_tasks::SaveSiteExclusionsToPrefs(GetProfile()->GetPrefs(),
                                              site_exclusions);

  EXPECT_TRUE(controller_->CanUpdateSuggestedTabContext(
      tab, GURL("http://example.com")));
  EXPECT_FALSE(controller_->CanUpdateSuggestedTabContext(
      tab, GURL("http://excluded.com")));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksUIBrowserTest,
                       RecordsHttpResponseCodeHistograms) {
  base::HistogramTester histogram_tester;

  // Create inner contents to trigger the observer.
  std::unique_ptr<content::WebContents> inner_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(browser()->GetProfile()));
  TriggerOnInnerWebContentsCreated(inner_contents.get());

  GURL url = embedded_test_server()->GetURL("/title1.html");
  ON_CALL(*GetMockAimEligibilityService(), IsAimUrl(_, _))
      .WillByDefault(testing::Return(false));
  inner_contents->GetController().LoadURL(
      url, content::Referrer(), ui::PAGE_TRANSITION_TYPED, std::string());
  EXPECT_TRUE(content::WaitForLoadStop(inner_contents.get()));

  // Since the URL is not an AI URL, IsZeroState will return false.
  // Both histograms should be recorded.
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.InnerFrameContents.HttpResponseCode", 200, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.InnerFrameContents.HttpResponseCode."
      "ExcludeZeroStateLoads",
      200, 1);
}

class ContextualTasksNoMockBrowserTest : public InProcessBrowserTest {
 public:
  ContextualTasksNoMockBrowserTest() {
    feature_list_.InitWithFeatures(
        {contextual_tasks::kContextualTasks,
         contextual_tasks::kContextualTasksForceEntryPointEligibility},
        {contextual_tasks::kContextualTasksRearchitecture,
         contextual_tasks::kContextualTasksSidePanelRearchitecture});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(ContextualTasksNoMockBrowserTest, CanZoom) {
  EXPECT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL(chrome::kChromeUIContextualTasksURL)));
  content::WebContents* web_contents =
      TabListInterface::From(browser())->GetActiveTab()->GetContents();
  auto* zoom_controller = zoom::ZoomController::FromWebContents(web_contents);
  ASSERT_EQ(zoom::ZoomController::ZoomMode::ZOOM_MODE_DEFAULT,
            zoom_controller->zoom_mode());
}

IN_PROC_BROWSER_TEST_F(ContextualTasksNoMockBrowserTest,
                       IncognitoDoesNotCrash) {
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  EXPECT_TRUE(ui_test_utils::NavigateToURL(
      incognito_browser, GURL(chrome::kChromeUINewTabPageURL)));
  EXPECT_TRUE(ui_test_utils::NavigateToURL(
      incognito_browser, GURL(chrome::kChromeUIContextualTasksURL)));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksNoMockBrowserTest,
                       CannotZoomInSidePanel) {
  std::unique_ptr<content::WebContents> side_panel_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(browser()->GetProfile()));
  auto side_panel_web_ui = std::make_unique<content::TestWebUI>();
  side_panel_web_ui->set_web_contents(side_panel_contents.get());

  auto side_panel_controller =
      std::make_unique<ContextualTasksUI>(side_panel_web_ui.get());

  static_cast<content::WebUIController*>(side_panel_controller.get())
      ->WebUIPrimaryPageChanged(side_panel_contents->GetPrimaryPage());

  auto* zoom_controller =
      zoom::ZoomController::FromWebContents(side_panel_contents.get());
  ASSERT_EQ(zoom::ZoomController::ZoomMode::ZOOM_MODE_DISABLED,
            zoom_controller->zoom_mode());
}

IN_PROC_BROWSER_TEST_F(ContextualTasksNoMockBrowserTest,
                       BidirectionalZoomSync) {
  EXPECT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL(chrome::kChromeUIContextualTasksURL)));
  content::WebContents* web_contents =
      TabListInterface::From(browser())->GetActiveTab()->GetContents();

  auto* controller = static_cast<contextual_tasks::ContextualTasksUIInterface*>(
      static_cast<ContextualTasksUI*>(
          web_contents->GetWebUI()->GetController()));
  ASSERT_TRUE(controller);

  auto* zoom_controller = zoom::ZoomController::FromWebContents(web_contents);

  // Set tracked host.
  controller->PushTaskDetailsToPage(std::nullopt, GURL("https://google.com"),
                                    /*replace_navigation_entry=*/false);

  content::HostZoomMap* zoom_map =
      content::HostZoomMap::GetDefaultForBrowserContext(
          browser()->GetProfile());

  // 1. Test Host -> WebUI sync.
  double target_zoom = 2.0;
  zoom_map->SetZoomLevelForHost("google.com", target_zoom);

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return std::abs(zoom_controller->GetZoomLevel() - target_zoom) < 0.01;
  }));

  // 2. Test WebUI -> Host sync.
  double new_zoom = 3.0;
  zoom_controller->SetZoomLevel(new_zoom);

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return std::abs(
               zoom_map->GetZoomLevelForHostAndScheme("https", "google.com") -
               new_zoom) < 0.01;
  }));
}

namespace {

// Returns whether the page was told the zero state at load time.
bool IsZeroStateKnownOnLoad(content::WebContents* web_contents) {
  return content::EvalJs(
             web_contents,
             "import('chrome://resources/js/load_time_data.js').then("
             "    m => m.loadTimeData.getBoolean('isZeroStateKnownOnInit'))")
      .ExtractBool();
}

}  // namespace

// A task without a creation URL only resolves its URL after the page loads, so
// the page must be told that the zero state isn't known yet.
IN_PROC_BROWSER_TEST_F(ContextualTasksNoMockBrowserTest,
                       ZeroStateUnknownOnLoadWithoutCreationUrl) {
  auto* tasks_service =
      contextual_tasks::ContextualTasksServiceFactory::GetForProfile(
          browser()->GetProfile());
  auto* ui_service =
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  const base::Uuid task_id = tasks_service->CreateTask().GetTaskId();
  ASSERT_FALSE(ui_service->GetCreationUrlForTask(task_id));

  EXPECT_TRUE(ui_test_utils::NavigateToURL(
      browser(), ui_service->GetContextualTaskUrlForTask(task_id)));
  content::WebContents* web_contents =
      TabListInterface::From(browser())->GetActiveTab()->GetContents();

  EXPECT_FALSE(IsZeroStateKnownOnLoad(web_contents));
}

// A task with a creation URL has a known zero state when the page loads.
IN_PROC_BROWSER_TEST_F(ContextualTasksNoMockBrowserTest,
                       ZeroStateKnownOnLoadWithCreationUrl) {
  auto* tasks_service =
      contextual_tasks::ContextualTasksServiceFactory::GetForProfile(
          browser()->GetProfile());
  auto* ui_service =
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  const base::Uuid task_id = tasks_service->CreateTask().GetTaskId();
  ui_service->SetInitialUrlForTask(
      task_id, ui_service->GetDefaultAiPageUrlForTask(task_id));

  EXPECT_TRUE(ui_test_utils::NavigateToURL(
      browser(), ui_service->GetContextualTaskUrlForTask(task_id)));
  content::WebContents* web_contents =
      TabListInterface::From(browser())->GetActiveTab()->GetContents();

  EXPECT_TRUE(IsZeroStateKnownOnLoad(web_contents));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksNoMockBrowserTest,
                       InitSidePanelWithGhostLoader_WaitUntilPanelOpen) {
  auto* service =
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  auto* tab = TabListInterface::From(browser())->GetActiveTab();

  // Call InitSidePanelWithGhostLoader.
  service->InitSidePanelWithGhostLoader(browser(), tab, nullptr);

  // Wait for side panel to open and load WebUI.
  auto* controller =
      contextual_tasks::ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(controller);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return controller->IsPanelOpenForContextualTask(); }));

  content::WebContents* web_contents = controller->GetActiveWebContents();
  ASSERT_TRUE(web_contents);

  // Wait for load stop on that web_contents.
  EXPECT_TRUE(content::WaitForLoadStop(web_contents));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksNoMockBrowserTest,
                       CanUpdateSuggestedTabContext_SidePanelLifecycle) {
  auto* service =
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  auto* tab = TabListInterface::From(browser())->GetActiveTab();

  // 1. Open the side panel. This will load the ContextualTasksUI.
  service->InitSidePanelWithGhostLoader(browser(), tab, nullptr);

  auto* panel_controller =
      contextual_tasks::ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(panel_controller);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return panel_controller->IsPanelOpenForContextualTask(); }));

  content::WebContents* web_contents = panel_controller->GetActiveWebContents();
  ASSERT_TRUE(web_contents);
  EXPECT_TRUE(content::WaitForLoadStop(web_contents));

  ContextualTasksUI* side_panel_ui = static_cast<ContextualTasksUI*>(
      web_contents->GetWebUI()->GetController());
  ASSERT_TRUE(side_panel_ui);

  // Wait for the composebox handler to be initialized so
  // CanUpdateSuggestedTabContext can proceed.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->CanUpdateSuggestedTabContext(
        tab, GURL("https://example.com"));
  }));

  // 2. Verified that when panel is open and active for this task, it returns
  // true.
  EXPECT_TRUE(side_panel_ui->CanUpdateSuggestedTabContext(
      tab, GURL("https://example.com")));

  // 3. Set a different task ID on the WebUI. It should now return false because
  // the task ID doesn't match the panel's active task.
  side_panel_ui->SetTaskId(base::Uuid::GenerateRandomV4());
  EXPECT_FALSE(side_panel_ui->CanUpdateSuggestedTabContext(
      tab, GURL("https://example.com")));

  // Restore the correct task ID.
  std::optional<contextual_tasks::ContextualTask> current_task =
      panel_controller->GetCurrentTask();
  ASSERT_TRUE(current_task.has_value());
  side_panel_ui->SetTaskId(current_task->GetTaskId());

  // Should be true again.
  EXPECT_TRUE(side_panel_ui->CanUpdateSuggestedTabContext(
      tab, GURL("https://example.com")));
}

#if !BUILDFLAG(IS_ANDROID)
namespace {

DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTestChipElementId);

class TestContextualTasksToolbarUIObserver
    : public contextual_tasks_toolbar::mojom::ContextualTasksToolbarUIObserver {
 public:
  explicit TestContextualTasksToolbarUIObserver(
      mojo::PendingReceiver<
          contextual_tasks_toolbar::mojom::ContextualTasksToolbarUIObserver>
          receiver)
      : receiver_(this, std::move(receiver)) {}

  void OnPermissionDashboardStateChanged(
      toolbar_ui_api::mojom::PermissionDashboardStatePtr state) override {
    push_count_++;
    last_state_ = std::move(state);
    if (on_push_callback_) {
      on_push_callback_.Run();
    }
  }

  int push_count() const { return push_count_; }
  const toolbar_ui_api::mojom::PermissionDashboardStatePtr& last_state() const {
    return last_state_;
  }
  void set_on_push_callback(base::RepeatingClosure callback) {
    on_push_callback_ = std::move(callback);
  }

 private:
  int push_count_ = 0;
  toolbar_ui_api::mojom::PermissionDashboardStatePtr last_state_;
  base::RepeatingClosure on_push_callback_;
  mojo::Receiver<
      contextual_tasks_toolbar::mojom::ContextualTasksToolbarUIObserver>
      receiver_;
};

}  // namespace

class ContextualTasksPermissionChipBrowserTest : public InProcessBrowserTest {
 public:
  ContextualTasksPermissionChipBrowserTest() {
    feature_list_.InitWithFeatures(
        {contextual_tasks::kContextualTasks,
         contextual_tasks::kContextualTasksForceEntryPointEligibility,
         contextual_tasks::kContextualTasksSidePanelRearchitecture},
        {contextual_tasks::kContextualTasksRearchitecture});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(ContextualTasksPermissionChipBrowserTest,
                       PermissionDashboardStatePushEndToEnd) {
  auto* service =
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  auto* tab = TabListInterface::From(browser())->GetActiveTab();

  service->InitSidePanelWithGhostLoader(browser(), tab, nullptr);

  auto* panel_controller =
      contextual_tasks::ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(panel_controller);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return panel_controller->IsPanelOpenForContextualTask(); }));

  content::WebContents* web_contents = panel_controller->GetActiveWebContents();
  ASSERT_TRUE(web_contents);
  EXPECT_TRUE(content::WaitForLoadStop(web_contents));

  contextual_tasks::ContextualTasksPermissionController* permission_controller =
      panel_controller->permission_controller();
  ASSERT_TRUE(permission_controller);
  contextual_tasks::ContextualTasksLocationBar* location_bar =
      permission_controller->GetLocationBarForTesting();
  ASSERT_TRUE(location_bar);
  content::WebContents* toolbar_contents =
      location_bar->GetToolbarWebContents();
  ASSERT_TRUE(toolbar_contents);
  EXPECT_TRUE(content::WaitForLoadStop(toolbar_contents));

  contextual_tasks::ContextualTasksUIBase* toolbar_ui =
      contextual_tasks::ContextualTasksUIBase::FromWebContents(
          toolbar_contents);
  ASSERT_TRUE(toolbar_ui);

  mojo::Remote<contextual_tasks_toolbar::mojom::ContextualTasksToolbarUIService>
      toolbar_service;
  toolbar_ui->BindInterface(toolbar_service.BindNewPipeAndPassReceiver());

  base::test::TestFuture<
      base::expected<contextual_tasks_toolbar::mojom::InitialStatePtr,
                     mojo_base::mojom::ErrorPtr>>
      initial_state_future;
  toolbar_service->GetInitialState(initial_state_future.GetCallback());
  auto initial_result = initial_state_future.Take();
  ASSERT_TRUE(initial_result.has_value());
  ASSERT_TRUE(initial_result.value()->state);
  ASSERT_TRUE(initial_result.value()->state->request_chip);
  EXPECT_FALSE(initial_result.value()->state->request_chip->is_visible);

  TestContextualTasksToolbarUIObserver observer(
      std::move(initial_result.value()->update_stream));

  WebUIPermissionDashboard* dashboard = location_bar->permission_dashboard();
  ASSERT_TRUE(dashboard);
  WebUIPermissionChip* request_chip = dashboard->request_chip();
  ASSERT_TRUE(request_chip);

  // Mutate the dashboard and chip multiple times synchronously. All synchronous
  // mutations should coalesce into a single async push to the WebUI observer.
  base::RunLoop push_loop;
  observer.set_on_push_callback(push_loop.QuitClosure());

  dashboard->SetVisible(true);
  request_chip->SetVisible(true);
  request_chip->SetMessage(u"Use your microphone?");
  request_chip->AnimateExpand(base::Milliseconds(350));

  EXPECT_EQ(observer.push_count(), 0);
  push_loop.Run();

  EXPECT_EQ(observer.push_count(), 1);
  ASSERT_TRUE(observer.last_state());
  ASSERT_TRUE(observer.last_state()->request_chip);
  EXPECT_TRUE(observer.last_state()->request_chip->is_visible);
  EXPECT_EQ(observer.last_state()->request_chip->message,
            u"Use your microphone?");
  EXPECT_FALSE(observer.last_state()->request_chip->is_fully_collapsed);

  // Triggering `OnChanged()` again without changing state should be
  // deduplicated by `ContextualTasksUIBase` and not emit a Mojo update.
  // Queue a real state change after the unchanged `PushStateToWebUINow()`
  // task runs; only the real change should arrive at `observer`.
  location_bar->OnChanged();
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        request_chip->SetMessage(u"Updated microphone message");
      }));

  base::RunLoop second_push_loop;
  observer.set_on_push_callback(second_push_loop.QuitClosure());
  second_push_loop.Run();

  EXPECT_EQ(observer.push_count(), 2);
  EXPECT_EQ(observer.last_state()->request_chip->message,
            u"Updated microphone message");
}

// The permission chips live in the side panel's toolbar WebUI, not in the
// browser window's views hierarchy, so the location bar must report the
// toolbar document's element context for chip anchors to be found.
IN_PROC_BROWSER_TEST_F(ContextualTasksPermissionChipBrowserTest,
                       LocationBarElementContextIsToolbarDocumentContext) {
  auto* service =
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  auto* tab = TabListInterface::From(browser())->GetActiveTab();
  service->InitSidePanelWithGhostLoader(browser(), tab, nullptr);

  auto* panel_controller =
      contextual_tasks::ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(panel_controller);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return panel_controller->IsPanelOpenForContextualTask(); }));

  contextual_tasks::ContextualTasksPermissionController* permission_controller =
      panel_controller->permission_controller();
  ASSERT_TRUE(permission_controller);
  contextual_tasks::ContextualTasksLocationBar* location_bar =
      permission_controller->GetLocationBarForTesting();
  ASSERT_TRUE(location_bar);

  content::WebContents* toolbar_contents =
      location_bar->GetToolbarWebContents();
  ASSERT_TRUE(toolbar_contents);
  EXPECT_TRUE(content::WaitForLoadStop(toolbar_contents));

  base::WeakPtr<ui::TrackedElementHandler> handler =
      ui::TrackedElementHandlerDocumentSingleton::GetOrCreate(
          toolbar_contents->GetPrimaryMainFrame());
  ASSERT_TRUE(handler);

  const ui::ElementContext context = location_bar->GetElementContext();
  EXPECT_TRUE(context);
  EXPECT_EQ(context, handler->context());
  const ui::ElementContext browser_context =
      BrowserElements::From(browser())->GetContext();
  EXPECT_NE(context, browser_context);

  // Chips wait for their anchor in the toolbar document's context, not the
  // browser window's. A test-only element ID is used so the real toolbar
  // WebUI can't have registered it already.
  WebUIPermissionChip chip(location_bar, kTestChipElementId);
  base::test::TestFuture<void> anchor_future;
  chip.WaitForAnchor(anchor_future.GetCallback());
  EXPECT_FALSE(anchor_future.IsReady());

  ui::test::TestElement browser_context_element(kTestChipElementId,
                                                browser_context);
  browser_context_element.Show();
  EXPECT_FALSE(anchor_future.IsReady());

  ui::test::TestElement toolbar_element(kTestChipElementId, context);
  toolbar_element.Show();
  EXPECT_TRUE(anchor_future.IsReady());
  EXPECT_EQ(chip.GetAnchor().GetIfElement(), &toolbar_element);
}

IN_PROC_BROWSER_TEST_F(ContextualTasksPermissionChipBrowserTest,
                       PermissionPromptAnchorsAndRoutesToSidePanelLocationBar) {
  auto* service =
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  auto* tab = TabListInterface::From(browser())->GetActiveTab();
  service->InitSidePanelWithGhostLoader(browser(), tab, nullptr);

  auto* panel_controller =
      contextual_tasks::ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(panel_controller);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return panel_controller->IsPanelOpenForContextualTask(); }));

  content::WebContents* panel_contents =
      panel_controller->GetActiveWebContents();
  ASSERT_TRUE(panel_contents);
  EXPECT_TRUE(content::WaitForLoadStop(panel_contents));
  EXPECT_TRUE(content_settings::PageSpecificContentSettings::GetForFrame(
      panel_contents->GetPrimaryMainFrame()));

  contextual_tasks::ContextualTasksPermissionController* permission_controller =
      panel_controller->permission_controller();
  ASSERT_TRUE(permission_controller);
  contextual_tasks::ContextualTasksLocationBar* location_bar =
      permission_controller->GetLocationBarForTesting();
  ASSERT_TRUE(location_bar);

  content::WebContents* toolbar_contents =
      location_bar->GetToolbarWebContents();
  ASSERT_TRUE(toolbar_contents);
  EXPECT_TRUE(content::WaitForLoadStop(toolbar_contents));

  const ui::ElementContext context = location_bar->GetElementContext();
  ASSERT_TRUE(context);

  const gfx::NativeView browser_native_view =
      BrowserView::GetBrowserViewForBrowser(browser())
          ->GetWidget()
          ->GetNativeView();

  std::optional<ui::test::TestElement> fallback_toolbar_element;
  if (!location_bar->GetAnchorOrNull()) {
    fallback_toolbar_element.emplace(kContextualTasksWebUIToolbarElementId,
                                     context);
    fallback_toolbar_element->SetNativeView(browser_native_view);
    fallback_toolbar_element->Show();
  }
  ui::TrackedElement* expected_toolbar_anchor = location_bar->GetAnchorOrNull();
  ASSERT_TRUE(expected_toolbar_anchor);

  // When no request chip is visible, permission prompt bubbles for the side
  // panel WebContents anchor to the side panel toolbar element rather than the
  // main browser window's omnibox.
  bubble_anchor_util::AnchorConfiguration toolbar_anchor_config =
      bubble_anchor_util::GetPermissionPromptBubbleAnchorConfiguration(
          panel_contents);
  EXPECT_EQ(toolbar_anchor_config.anchor.GetIfElement(),
            expected_toolbar_anchor);
  EXPECT_EQ(toolbar_anchor_config.highlighted_element, std::nullopt);
  EXPECT_EQ(toolbar_anchor_config.bubble_arrow, views::BubbleBorder::TOP_LEFT);

  // Trigger a permission request on the side panel WebContents.
  std::optional<ui::test::TestElement> fallback_chip_element;
  if (!ui::ElementTracker::GetElementTracker()->GetFirstMatchingElement(
          PermissionChipView::kPermissionRequestChipElementId, context)) {
    fallback_chip_element.emplace(
        PermissionChipView::kPermissionRequestChipElementId, context);
    fallback_chip_element->SetNativeView(browser_native_view);
    fallback_chip_element->Show();
  }
  ui::TrackedElement* expected_chip_anchor =
      ui::ElementTracker::GetElementTracker()->GetFirstMatchingElement(
          PermissionChipView::kPermissionRequestChipElementId, context);
  ASSERT_TRUE(expected_chip_anchor);

  auto* prm =
      permissions::PermissionRequestManager::FromWebContents(panel_contents);
  ASSERT_TRUE(prm);
  test::PermissionRequestManagerTestApi test_api(prm);
  permissions::PermissionRequestObserver observer(panel_contents);
  test_api.AddSimpleRequest(panel_contents->GetPrimaryMainFrame(),
                            permissions::RequestType::kGeolocation);
  observer.Wait();

  ChipController* side_panel_chip_controller =
      location_bar->GetChipController();
  ASSERT_TRUE(side_panel_chip_controller);
  EXPECT_TRUE(side_panel_chip_controller->IsPermissionPromptChipVisible());

  ChipController* main_omnibox_chip_controller =
      BrowserView::GetBrowserViewForBrowser(browser())
          ->GetLocationBar()
          ->GetChipController();
  EXPECT_FALSE(main_omnibox_chip_controller->IsPermissionPromptChipVisible());

  // `GetChipAnchor()` and `GetPermissionPromptBubbleAnchorConfiguration()`
  // should return the side panel's request chip anchor, and highlight the
  // request chip in the toolbar document's context.
  std::optional<bubble_anchor_util::AnchorConfiguration> chip_anchor =
      location_bar->GetChipAnchor();
  ASSERT_TRUE(chip_anchor.has_value());
  EXPECT_EQ(chip_anchor->anchor.GetIfElement(), expected_chip_anchor);
  EXPECT_EQ(chip_anchor->highlighted_element,
            PermissionChipView::kPermissionRequestChipElementId);
  EXPECT_EQ(chip_anchor->highlighted_element_context, context);
  EXPECT_EQ(chip_anchor->bubble_arrow, views::BubbleBorder::TOP_LEFT);

  bubble_anchor_util::AnchorConfiguration prompt_anchor_config =
      bubble_anchor_util::GetPermissionPromptBubbleAnchorConfiguration(
          panel_contents);
  EXPECT_EQ(prompt_anchor_config.anchor.GetIfElement(), expected_chip_anchor);
  EXPECT_EQ(prompt_anchor_config.highlighted_element,
            PermissionChipView::kPermissionRequestChipElementId);
  EXPECT_EQ(prompt_anchor_config.highlighted_element_context, context);

  // The real request chip can register once the toolbar WebUI renders the
  // request. Remove the stand-in so the two never coexist when the prompt
  // bubble highlights the chip, which expects a single chip in `context`.
  fallback_chip_element.reset();

  // Finish the expand animation so the prompt bubble opens, then click Accept
  // and verify it routes through the side panel's ChipController.
  side_panel_chip_controller->chip()->EndAnimationForTesting();
  ASSERT_TRUE(base::test::RunUntil([side_panel_chip_controller] {
    return !side_panel_chip_controller->is_waiting_for_anchor_for_testing() &&
           side_panel_chip_controller->IsBubbleShowing();
  }));

  auto* bubble_view = static_cast<PermissionPromptBubbleBaseView*>(
      side_panel_chip_controller->get_prompt_bubble_view_for_testing());
  ASSERT_TRUE(bubble_view);
  bubble_view->RunButtonCallback(static_cast<int>(
      PermissionPromptBubbleBaseView::PermissionDialogButton::kAccept));

  EXPECT_TRUE(base::test::RunUntil([side_panel_chip_controller, prm] {
    return !side_panel_chip_controller->IsBubbleShowing() &&
           !prm->IsRequestInProgress();
  }));
}

// Requests made without a user gesture, such as voice search's microphone
// request via the Web Speech API, get a chip-less prompt bubble in the main
// omnibox. In the side panel, they still show the request chip, which the
// prompt bubble then opens from and notifies `PermissionPromptObserver` on
// show/hide (see `PermissionPromptAnchorsAndRoutesToSidePanelLocationBar`).
IN_PROC_BROWSER_TEST_F(ContextualTasksPermissionChipBrowserTest,
                       PermissionRequestWithoutUserGestureShowsRequestChip) {
  class TestPermissionPromptObserver
      : public permissions::PermissionPromptObserver::Observer {
   public:
    void OnPermissionPromptChanged(bool is_showing,
                                   const gfx::Size& prompt_size) override {
      is_showing_history.push_back(is_showing);
    }
    std::vector<bool> is_showing_history;
  };

  auto* service =
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  auto* tab = TabListInterface::From(browser())->GetActiveTab();
  service->InitSidePanelWithGhostLoader(browser(), tab, nullptr);

  auto* panel_controller =
      contextual_tasks::ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(panel_controller);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return panel_controller->IsPanelOpenForContextualTask(); }));

  auto* coordinator =
      contextual_tasks::ContextualTasksSidePanelCoordinator::Get(
          browser()->GetUnownedUserDataHost());
  ASSERT_TRUE(coordinator);
  content::WebContents* panel_contents = coordinator->GetActiveWebContents();
  ASSERT_TRUE(panel_contents);
  EXPECT_TRUE(content::WaitForLoadStop(panel_contents));

  auto* location_bar =
      coordinator->permission_controller()->GetLocationBarForTesting();
  ASSERT_TRUE(location_bar);
  content::WebContents* toolbar_contents =
      location_bar->GetToolbarWebContents();
  ASSERT_TRUE(toolbar_contents);
  EXPECT_TRUE(content::WaitForLoadStop(toolbar_contents));

  permissions::PermissionPromptObserver::CreateForWebContents(panel_contents);
  permissions::PermissionPromptObserver* prompt_observer =
      permissions::PermissionPromptObserver::FromWebContents(panel_contents);
  ASSERT_TRUE(prompt_observer);
  TestPermissionPromptObserver test_observer;
  prompt_observer->AddObserver(&test_observer);

  auto* prm =
      permissions::PermissionRequestManager::FromWebContents(panel_contents);
  ASSERT_TRUE(prm);
  test::PermissionRequestManagerTestApi test_api(prm);
  permissions::PermissionRequestObserver observer(panel_contents);
  test_api.AddSimpleRequest(panel_contents->GetPrimaryMainFrame(),
                            permissions::RequestType::kMicStream,
                            /*user_gesture=*/false);
  observer.Wait();
  ASSERT_TRUE(observer.request_shown());

  // The prompt is shown through the side panel's request chip rather than as a
  // chip-less bubble.
  EXPECT_EQ(prm->current_request_prompt_disposition_for_testing(),
            permissions::PermissionPromptDisposition::
                LOCATION_BAR_LEFT_CHIP_AUTO_BUBBLE);
  ChipController* side_panel_chip_controller =
      location_bar->GetChipController();
  ASSERT_TRUE(side_panel_chip_controller);
  EXPECT_TRUE(side_panel_chip_controller->IsPermissionPromptChipVisible());

  // Finishing the chip expand animation opens the prompt bubble and notifies
  // `PermissionPromptObserver` on the side panel `WebContents`.
  side_panel_chip_controller->chip()->EndAnimationForTesting();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !side_panel_chip_controller->is_waiting_for_anchor_for_testing() &&
           side_panel_chip_controller->IsBubbleShowing() &&
           test_observer.is_showing_history.size() >= 1u;
  }));
  ASSERT_EQ(1u, test_observer.is_showing_history.size());
  EXPECT_TRUE(test_observer.is_showing_history[0]);

  auto* bubble_view = static_cast<PermissionPromptBubbleBaseView*>(
      side_panel_chip_controller->get_prompt_bubble_view_for_testing());
  ASSERT_TRUE(bubble_view);
  bubble_view->RunButtonCallback(static_cast<int>(
      PermissionPromptBubbleBaseView::PermissionDialogButton::kAccept));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !side_panel_chip_controller->IsBubbleShowing() &&
           !prm->IsRequestInProgress() &&
           test_observer.is_showing_history.size() >= 2u;
  }));
  ASSERT_EQ(2u, test_observer.is_showing_history.size());
  EXPECT_FALSE(test_observer.is_showing_history[1]);

  prompt_observer->RemoveObserver(&test_observer);
}

class ContextualTasksEmbeddedPermissionPromptBrowserTest
    : public ContextualTasksPermissionChipBrowserTest {
 public:
  ContextualTasksEmbeddedPermissionPromptBrowserTest() {
    pepc_feature_list_.InitAndEnableFeature(
        blink::features::kGeolocationElement);
  }

 private:
  base::test::ScopedFeatureList pepc_feature_list_;
};

// Regression test for b/594600897: Verify that a `<geolocation>` embedded
// permission request in the Contextual Tasks side panel (which hosts web
// origins without a `TabInterface`, using `LocationBarOverrideData` and
// `BrowserWindowInterface`) displays the embedded permission prompt instead of
// silently dropping it.
IN_PROC_BROWSER_TEST_F(ContextualTasksEmbeddedPermissionPromptBrowserTest,
                       EmbeddedGeolocationElementShowsPromptInSidePanel) {
  auto* service =
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  auto* tab = TabListInterface::From(browser())->GetActiveTab();
  service->InitSidePanelWithGhostLoader(browser(), tab, nullptr);

  auto* panel_controller =
      contextual_tasks::ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(panel_controller);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return panel_controller->IsPanelOpenForContextualTask(); }));

  content::WebContents* panel_contents =
      panel_controller->GetActiveWebContents();
  ASSERT_TRUE(panel_contents);
  EXPECT_TRUE(content::WaitForLoadStop(panel_contents));
  // Commit a navigation so `panel_contents` has a `RenderWidgetHostView` and
  // `GetContentNativeView()` is attached to the browser window widget.
  ASSERT_TRUE(content::NavigateToURL(panel_contents, GURL("about:blank")));
  ASSERT_TRUE(panel_contents->GetContentNativeView());
  // Wait for the side panel layout/open animation to give `panel_contents`
  // non-empty container bounds before triggering the modal scrim (on macOS,
  // zero-sized widgets at a non-zero origin hit a CHECK in
  // `NativeWidgetMacNSWindowHost::InitWindow`).
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !panel_contents->GetContainerBounds().IsEmpty(); }));

  ASSERT_EQ(tabs::TabInterface::MaybeGetFromContents(panel_contents), nullptr);
  ASSERT_NE(
      location_bar::LocationBarOverrideData::FromWebContents(panel_contents),
      nullptr);

  auto* prm =
      permissions::PermissionRequestManager::FromWebContents(panel_contents);
  ASSERT_TRUE(prm);

  permissions::PermissionRequestObserver observer(panel_contents);
  auto request = std::make_unique<permissions::MockPermissionRequest>(
      GURL("https://www.google.com"), permissions::RequestType::kGeolocation,
      /*embedded_permission_element_initiated=*/true);
  prm->AddRequest(panel_contents->GetPrimaryMainFrame(), std::move(request));
  observer.Wait();

  EXPECT_TRUE(observer.request_shown());
  EXPECT_FALSE(observer.is_view_recreate_failed());
  EXPECT_EQ(prm->current_request_prompt_disposition_for_testing(),
            permissions::PermissionPromptDisposition::ELEMENT_ANCHORED_BUBBLE);
  ASSERT_NE(prm->GetEmbeddedPromptFlowModel(), nullptr);
  EXPECT_NE(prm->GetEmbeddedPromptFlowModel()->prompt_content_scrim(), nullptr);
  EXPECT_NE(ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
                EmbeddedPermissionPromptBaseView::kMainViewId),
            nullptr);

  // `Dismiss()` finishes the request synchronously, but the prompt widget
  // closes asynchronously, so wait for both.
  prm->Dismiss(/*prompt_options=*/std::monostate());
  EXPECT_TRUE(base::test::RunUntil([prm] {
    return !prm->IsRequestInProgress() &&
           ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
               EmbeddedPermissionPromptBaseView::kMainViewId) == nullptr;
  }));
}

// Verify that an embedded permission request on a side panel `WebContents`
// whose `GetContentNativeView()` has no top-level `views::Widget` (e.g. before
// a navigation commits) is cleanly ignored rather than creating a widget-less
// prompt that leaves the request stuck in progress.
IN_PROC_BROWSER_TEST_F(ContextualTasksEmbeddedPermissionPromptBrowserTest,
                       EmbeddedGeolocationElementIgnoredWhenNoTopLevelWidget) {
  auto* service =
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  auto* tab = TabListInterface::From(browser())->GetActiveTab();
  service->InitSidePanelWithGhostLoader(browser(), tab, nullptr);

  auto* panel_controller =
      contextual_tasks::ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(panel_controller);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return panel_controller->IsPanelOpenForContextualTask(); }));

  content::WebContents* panel_contents =
      panel_controller->GetActiveWebContents();
  ASSERT_TRUE(panel_contents);
  EXPECT_TRUE(content::WaitForLoadStop(panel_contents));

  ASSERT_EQ(tabs::TabInterface::MaybeGetFromContents(panel_contents), nullptr);
  ASSERT_NE(
      location_bar::LocationBarOverrideData::FromWebContents(panel_contents),
      nullptr);
  ASSERT_EQ(views::Widget::GetTopLevelWidgetForNativeView(
                panel_contents->GetContentNativeView()),
            nullptr);

  auto* prm =
      permissions::PermissionRequestManager::FromWebContents(panel_contents);
  ASSERT_TRUE(prm);

  permissions::PermissionRequestObserver observer(panel_contents);
  auto request = std::make_unique<permissions::MockPermissionRequest>(
      GURL("https://www.google.com"), permissions::RequestType::kGeolocation,
      /*embedded_permission_element_initiated=*/true);
  prm->AddRequest(panel_contents->GetPrimaryMainFrame(), std::move(request));
  observer.Wait();

  EXPECT_FALSE(observer.request_shown());
  EXPECT_TRUE(observer.is_view_recreate_failed());
  EXPECT_FALSE(prm->IsRequestInProgress());
  EXPECT_EQ(prm->GetEmbeddedPromptFlowModel(), nullptr);
  EXPECT_EQ(ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
                EmbeddedPermissionPromptBaseView::kMainViewId),
            nullptr);
}

// When `kContextualTasksSidePanelRearchitecture` is disabled,
// `ContextualTasksPermissionController` is a no-op: it does not create a
// `ContextualTasksLocationBar` or attach `LocationBarOverrideData`, so side
// panel permission prompts anchor to the main browser window's omnibox as
// before.
IN_PROC_BROWSER_TEST_F(
    ContextualTasksNoMockBrowserTest,
    PermissionPromptAnchorsToOmniboxWhenRearchitectureDisabled) {
  base::HistogramTester histogram_tester;

  contextual_tasks::ContextualTasksUiService* service =
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  tabs::TabInterface* tab = TabListInterface::From(browser())->GetActiveTab();
  service->InitSidePanelWithGhostLoader(browser(), tab, nullptr);

  contextual_tasks::ContextualTasksPanelController* panel_controller =
      contextual_tasks::ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(panel_controller);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return panel_controller->IsPanelOpenForContextualTask(); }));

  content::WebContents* panel_contents =
      panel_controller->GetActiveWebContents();
  ASSERT_TRUE(panel_contents);
  EXPECT_TRUE(content::WaitForLoadStop(panel_contents));

  EXPECT_EQ(
      panel_controller->permission_controller()->GetLocationBarForTesting(),
      nullptr);
  EXPECT_EQ(
      location_bar::LocationBarOverrideData::FromWebContents(panel_contents),
      nullptr);
  EXPECT_EQ(location_bar::GetLocationBarForWebContents(panel_contents),
            nullptr);
  EXPECT_FALSE(bubble_anchor_util::GetPermissionPromptBubbleAnchorConfiguration(
                   panel_contents)
                   .anchor.IsNull());

  permissions::PermissionRequestManager* prm =
      permissions::PermissionRequestManager::FromWebContents(panel_contents);
  ASSERT_TRUE(prm);
  test::PermissionRequestManagerTestApi test_api(prm);
  permissions::PermissionRequestObserver observer(panel_contents);
  test_api.AddSimpleRequest(panel_contents->GetPrimaryMainFrame(),
                            permissions::RequestType::kMicStream,
                            /*user_gesture=*/false);
  observer.Wait();
  ASSERT_TRUE(observer.request_shown());

  EXPECT_EQ(prm->current_request_prompt_disposition_for_testing(),
            permissions::PermissionPromptDisposition::ANCHORED_BUBBLE);
  ChipController* main_omnibox_chip_controller =
      BrowserView::GetBrowserViewForBrowser(browser())
          ->GetLocationBar()
          ->GetChipController();
  EXPECT_FALSE(main_omnibox_chip_controller->IsPermissionPromptChipVisible());
  EXPECT_NE(test_api.GetPromptWindow(), nullptr);
  histogram_tester.ExpectTotalCount("ContextualTasks.PermissionChip.Impression",
                                    0);

  prm->Accept(/*prompt_options=*/std::monostate());
  EXPECT_TRUE(
      base::test::RunUntil([prm] { return !prm->IsRequestInProgress(); }));
}
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
class ContextualTasksDarkModeBrowserTest
    : public ContextualTasksNoMockBrowserTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    ContextualTasksNoMockBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch(switches::kForceDarkMode);
  }
};

IN_PROC_BROWSER_TEST_F(ContextualTasksDarkModeBrowserTest,
                       DarkModeLoadTimeData) {
  EXPECT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL(chrome::kChromeUIContextualTasksURL)));
  content::WebContents* web_contents =
      TabListInterface::From(browser())->GetActiveTab()->GetContents();

  bool is_dark_mode =
      content::EvalJs(web_contents, "loadTimeData.getBoolean('darkMode')")
          .ExtractBool();
  EXPECT_TRUE(is_dark_mode);
}

IN_PROC_BROWSER_TEST_F(ContextualTasksNoMockBrowserTest,
                       LightModeLoadTimeData) {
  EXPECT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL(chrome::kChromeUIContextualTasksURL)));
  content::WebContents* web_contents =
      TabListInterface::From(browser())->GetActiveTab()->GetContents();

  bool is_dark_mode =
      content::EvalJs(web_contents, "loadTimeData.getBoolean('darkMode')")
          .ExtractBool();
  EXPECT_FALSE(is_dark_mode);
}
#endif  // BUILDFLAG(IS_ANDROID)

IN_PROC_BROWSER_TEST_F(ContextualTasksUIBrowserTest,
                       UpdateModelFromUrlOnNavigation) {
  omnibox::SearchboxConfig config;

  auto* fast_config = config.add_model_configs();
  fast_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  fast_config->mutable_rule()->set_model(
      omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  auto* fast_param = fast_config->add_aim_url_params();
  fast_param->set_param_key("udm");
  fast_param->set_param_value("50");

  auto* pro_config = config.add_model_configs();
  pro_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  pro_config->mutable_rule()->set_model(
      omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  auto* pro_param1 = pro_config->add_aim_url_params();
  pro_param1->set_param_key("udm");
  pro_param1->set_param_value("50");
  auto* pro_param2 = pro_config->add_aim_url_params();
  pro_param2->set_param_key("arv");
  pro_param2->set_param_value("1");

  auto* sibling_config = config.add_model_configs();
  sibling_config->set_model(
      omnibox::ModelMode::MODEL_MODE_GEMINI_PRO_AUTOROUTE);
  sibling_config->mutable_rule()->set_model(
      omnibox::ModelMode::MODEL_MODE_GEMINI_PRO_AUTOROUTE);
  auto* sib_param1 = sibling_config->add_aim_url_params();
  sib_param1->set_param_key("udm");
  sib_param1->set_param_value("50");
  auto* sib_param2 = sibling_config->add_aim_url_params();
  sib_param2->set_param_key("xyz");
  sib_param2->set_param_value("1");

  auto* contextual_search_service =
      ContextualSearchServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(contextual_search_service);

  ON_CALL(*GetMockAimEligibilityService(), IsAimUrl(_, _))
      .WillByDefault(testing::Return(false));

  auto session_handle = contextual_search_service->CreateSession(
      contextual_tasks::CreateQueryControllerConfigParams(),
      contextual_search::ContextualSearchSource::kContextualTasks,
      /*invocation_source=*/std::nullopt);
  ASSERT_TRUE(session_handle);

  GURL initial_url("https://example.com/");
  auto input_state_model = std::make_unique<contextual_search::InputStateModel>(
      *session_handle, config, initial_url, /*is_off_the_record=*/false,
      /*is_signed_in=*/true,
      /*browser_identity_matches_aim_identity=*/true);

  content::WebContents* web_contents =
      TabListInterface::From(browser())->GetActiveTab()->GetContents();
  auto* helper = ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
      web_contents);

  mojo::PendingRemote<contextual_tasks::mojom::Page> base_page;
  auto base_page_receiver = base_page.InitWithNewPipeAndPassReceiver();
  mojo::PendingReceiver<contextual_tasks::mojom::PageHandler>
      base_handler_receiver;
  controller_->CreatePageHandler(std::move(base_page),
                                 std::move(base_handler_receiver));

  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  controller_->SetTaskId(task_id);

  helper->SetTaskSession(task_id, std::move(session_handle),
                         std::move(input_state_model));

  mojo::PendingReceiver<composebox::mojom::PageHandler> handler_receiver;
  mojo::Remote<composebox::mojom::PageHandler> handler_remote(
      handler_receiver.InitWithNewPipeAndPassRemote());
  mojo::PendingReceiver<searchbox::mojom::PageHandler>
      searchbox_handler_receiver;
  mojo::PendingRemote<searchbox::mojom::Page> searchbox_page;
  std::ignore = searchbox_page.InitWithNewPipeAndPassReceiver();

  controller_->CreatePageHandler(std::move(handler_receiver),
                                 std::move(searchbox_page),
                                 std::move(searchbox_handler_receiver));

  controller_->OnInitComplete();

  std::unique_ptr<content::WebContents> inner_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(browser()->GetProfile()));

  TriggerOnInnerWebContentsCreated(inner_contents.get());

  auto* handler = GetComposeboxHandler();
  ASSERT_TRUE(handler);
  ASSERT_TRUE(handler->input_state_model());

  // Navigate with Fast model parameters.
  GURL fast_url = embedded_test_server()->GetURL("/title1.html?udm=50");
  inner_contents->GetController().LoadURL(
      fast_url, content::Referrer(), ui::PAGE_TRANSITION_TYPED, std::string());
  EXPECT_TRUE(content::WaitForLoadStop(inner_contents.get()));

  EXPECT_EQ(handler->input_state_model()->get_state_for_testing().active_model,
            omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);

  // Navigate with Pro model parameters.
  GURL pro_url = embedded_test_server()->GetURL("/title1.html?udm=50&arv=1");
  inner_contents->GetController().LoadURL(
      pro_url, content::Referrer(), ui::PAGE_TRANSITION_TYPED, std::string());
  EXPECT_TRUE(content::WaitForLoadStop(inner_contents.get()));

  EXPECT_EQ(handler->input_state_model()->get_state_for_testing().active_model,
            omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);

  // Permutation Reversal Navigations
  GURL reversed_pro_url =
      embedded_test_server()->GetURL("/title1.html?arv=1&udm=50");
  inner_contents->GetController().LoadURL(reversed_pro_url, content::Referrer(),
                                          ui::PAGE_TRANSITION_TYPED,
                                          std::string());
  EXPECT_TRUE(content::WaitForLoadStop(inner_contents.get()));
  EXPECT_EQ(handler->input_state_model()->get_state_for_testing().active_model,
            omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);

  // Sibling ambiguity rank Navigations
  GURL ambiguous_url =
      embedded_test_server()->GetURL("/title1.html?udm=50&arv=1&xyz=1");
  inner_contents->GetController().LoadURL(ambiguous_url, content::Referrer(),
                                          ui::PAGE_TRANSITION_TYPED,
                                          std::string());
  EXPECT_TRUE(content::WaitForLoadStop(inner_contents.get()));
  EXPECT_EQ(handler->input_state_model()->get_state_for_testing().active_model,
            omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);

  // Differentiating sibling specificity Navigations
  GURL sibling_url =
      embedded_test_server()->GetURL("/title1.html?udm=50&xyz=1");
  inner_contents->GetController().LoadURL(sibling_url, content::Referrer(),
                                          ui::PAGE_TRANSITION_TYPED,
                                          std::string());
  EXPECT_TRUE(content::WaitForLoadStop(inner_contents.get()));
  EXPECT_EQ(handler->input_state_model()->get_state_for_testing().active_model,
            omnibox::ModelMode::MODEL_MODE_GEMINI_PRO_AUTOROUTE);
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksUIBrowserTest,
    OnContextRetrievedForActiveTab_NullBrowser_DoesNotCrash) {
  // Call OnContextRetrievedForActiveTab with a null weak pointer.
  base::WeakPtr<BrowserWindowInterface> null_browser;
  int32_t tab_id = 1;
  GURL url("https://example.com");
  contextual_tasks::ContextualTask task(base::Uuid::GenerateRandomV4());
  auto context =
      std::make_unique<contextual_tasks::ContextualTaskContext>(task);

  // This should return early and not crash.
  CallOnContextRetrievedForActiveTab(null_browser, tab_id, url,
                                     std::move(context));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksUIBrowserTest,
                       UpdateZoom_UpdatesInnerWebContentsZoomMode) {
  // Test in tab mode. IsShownInTab() returns true.
  std::unique_ptr<content::WebContents> inner_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(browser()->GetProfile()));

  TriggerOnInnerWebContentsCreated(inner_contents.get());
  TriggerUpdateZoom();

  auto* inner_zoom_controller =
      zoom::ZoomController::FromWebContents(inner_contents.get());
  ASSERT_TRUE(inner_zoom_controller);
  EXPECT_EQ(zoom::ZoomController::ZoomMode::ZOOM_MODE_DEFAULT,
            inner_zoom_controller->zoom_mode());

  // Test in side panel mode, since this WebUI is not added to the tab strip,
  // IsShownInTab() returns false.
  std::unique_ptr<content::WebContents> side_panel_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(browser()->GetProfile()));
  auto side_panel_web_ui = std::make_unique<content::TestWebUI>();
  side_panel_web_ui->set_web_contents(side_panel_contents.get());
  auto side_panel_controller =
      std::make_unique<ContextualTasksUI>(side_panel_web_ui.get());

  std::unique_ptr<content::WebContents> side_panel_inner_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(browser()->GetProfile()));
  TriggerOnInnerWebContentsCreated(side_panel_controller.get(),
                                   side_panel_inner_contents.get());
  TriggerUpdateZoom(side_panel_controller.get());

  auto* side_panel_inner_zoom_controller =
      zoom::ZoomController::FromWebContents(side_panel_inner_contents.get());
  ASSERT_TRUE(side_panel_inner_zoom_controller);
  EXPECT_EQ(zoom::ZoomController::ZoomMode::ZOOM_MODE_DISABLED,
            side_panel_inner_zoom_controller->zoom_mode());
}

class ContextualTasksInternalsLegacyBrowserTest : public InProcessBrowserTest {
 public:
  ContextualTasksInternalsLegacyBrowserTest() {
    feature_list_.InitWithFeatures(
        {contextual_tasks::kContextualTasks},
        {contextual_tasks::kContextualTasksSidePanelRearchitecture});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(ContextualTasksInternalsLegacyBrowserTest,
                       LoadsWithoutCrash) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL("chrome://contextual-tasks/internals")));
  content::WebContents* web_contents =
      TabListInterface::From(browser())->GetActiveTab()->GetContents();
  ASSERT_FALSE(web_contents->IsCrashed());

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(
               web_contents,
               "(() => {"
               "  const app = document.querySelector("
               "      'contextual-tasks-internals-app');"
               "  const status = app?.shadowRoot?.querySelector("
               "      '.eligibility-status');"
               "  const reasons = app?.shadowRoot?.querySelector("
               "      '.eligibility-reasons')?.textContent ?? '';"
               "  return Boolean(status && !reasons.includes("
               "      'Feature flag (kContextualTasks) is not enabled.'));"
               "})()")
        .ExtractBool();
  }));
}

class ContextualTasksInternalsPostRearchitectureBrowserTest
    : public InProcessBrowserTest {
 public:
  ContextualTasksInternalsPostRearchitectureBrowserTest() {
    feature_list_.InitWithFeatures(
        {contextual_tasks::kContextualTasksSidePanelRearchitecture},
        {contextual_tasks::kContextualTasks,
         contextual_tasks::kContextualTasksSidePanel,
         contextual_tasks::kContextualTasksRearchitecture});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(ContextualTasksInternalsPostRearchitectureBrowserTest,
                       LoadsWithoutCrash) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL("chrome://contextual-tasks/internals")));
  content::WebContents* web_contents =
      TabListInterface::From(browser())->GetActiveTab()->GetContents();
  ASSERT_FALSE(web_contents->IsCrashed());

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(
               web_contents,
               "(() => {"
               "  const app = document.querySelector("
               "      'contextual-tasks-internals-app');"
               "  const status = app?.shadowRoot?.querySelector("
               "      '.eligibility-status');"
               "  const reasons = app?.shadowRoot?.querySelector("
               "      '.eligibility-reasons')?.textContent ?? '';"
               "  return Boolean(status && !reasons.includes("
               "      'Feature flag (kContextualTasks) is not enabled.'));"
               "})()")
        .ExtractBool();
  }));

  // Navigating to the root legacy WebUI path after registering the data source
  // must fail with an error document rather than instantiating
  // `ContextualTasksUIPostRearchitecture` with `<contextual-tasks-app>`.
  (void)ui_test_utils::NavigateToURL(browser(),
                                     GURL("chrome://contextual-tasks/"));
  EXPECT_FALSE(web_contents->IsCrashed());
  EXPECT_TRUE(web_contents->GetPrimaryMainFrame()->IsErrorDocument());
  EXPECT_EQ(web_contents->GetWebUI(), nullptr);
}

IN_PROC_BROWSER_TEST_F(ContextualTasksInternalsPostRearchitectureBrowserTest,
                       OnVoiceTranscribedSafelyNoOps) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL("chrome://contextual-tasks/internals")));
  content::WebContents* web_contents =
      TabListInterface::From(browser())->GetActiveTab()->GetContents();
  ASSERT_NE(web_contents->GetWebUI(), nullptr);

  // Invoking `OnVoiceTranscribed()` when the active WebUI controller is
  // `ContextualTasksUIPostRearchitecture` must safely no-op without downcasting
  // to `ContextualTasksUI`.
  auto* ui_service =
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  ASSERT_NE(ui_service, nullptr);
  ui_service->StartPlatformVoiceRecognition(browser(), web_contents);
  ui_service->OnVoiceTranscribed("test voice query");
  EXPECT_EQ(contextual_tasks::GetWebUiInterface(web_contents), nullptr);
}

IN_PROC_BROWSER_TEST_F(ContextualTasksInternalsPostRearchitectureBrowserTest,
                       FiltersLegacyWebUIResources) {
  // Attempting to fetch or import legacy pre-rearchitecture modules (such as
  // `app.js`) from a post-rearchitecture WebUI document must fail rather than
  // executing `BrowserProxyImpl` or terminating the renderer with
  // `RFH_INVALID_WEB_UI_CONTROLLER`.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL("chrome://contextual-tasks/internals")));
  content::WebContents* web_contents =
      TabListInterface::From(browser())->GetActiveTab()->GetContents();
  EXPECT_EQ(false, content::EvalJs(web_contents,
                                   "import('chrome://contextual-tasks/app.js')"
                                   "  .then(() => true, () => false)"));
  EXPECT_FALSE(web_contents->IsCrashed());
}

#if !BUILDFLAG(IS_ANDROID)
class ContextualTasksToolbarPostRearchitectureBrowserTest
    : public InProcessBrowserTest {
 public:
  ContextualTasksToolbarPostRearchitectureBrowserTest() {
    feature_list_.InitWithFeatures(
        {contextual_tasks::kContextualTasks,
         contextual_tasks::kContextualTasksForceEntryPointEligibility,
         contextual_tasks::kContextualTasksSidePanelRearchitecture},
        {contextual_tasks::kContextualTasksRearchitecture});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(ContextualTasksToolbarPostRearchitectureBrowserTest,
                       SidePanelToolbarLoadsUiColorSet) {
  auto* service =
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  auto* tab = TabListInterface::From(browser())->GetActiveTab();
  service->InitSidePanelWithGhostLoader(browser(), tab, nullptr);

  auto* panel_controller =
      contextual_tasks::ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(panel_controller);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return panel_controller->IsPanelOpenForContextualTask(); }));

  content::WebContents* toolbar_contents =
      panel_controller->GetToolbarWebContents();
  ASSERT_TRUE(toolbar_contents);
  EXPECT_TRUE(content::WaitForLoadStop(toolbar_contents));

  // ColorChangeUpdater rewrites the colors.css query string via
  // URLSearchParams, encoding `sets=ui,chrome` as `sets=ui%2Cchrome`. Parse the
  // URL search params and verify `--color-sys-state-focus-ring` resolves.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(
               toolbar_contents,
               "(() => {"
               "  const link = document.querySelector("
               "      'link[href*=\"colors.css\"]');"
               "  if (!link) {"
               "    return false;"
               "  }"
               "  const sets = new URL(link.href, location.href)"
               "      .searchParams.get('sets');"
               "  const focusRing = getComputedStyle(document.documentElement)"
               "      .getPropertyValue('--color-sys-state-focus-ring')"
               "      .trim();"
               "  return sets === 'ui,chrome' && focusRing.length > 0;"
               "})()")
        .ExtractBool();
  }));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksToolbarPostRearchitectureBrowserTest,
                       SidePanelToolbarLocksZoom) {
  content::HostZoomMap* default_zoom_map =
      content::HostZoomMap::GetDefaultForBrowserContext(
          browser()->GetProfile());
  default_zoom_map->SetDefaultZoomLevel(2.0);
  default_zoom_map->SetZoomLevelForHost(chrome::kChromeUIContextualTasksHost,
                                        2.0);

  auto* service =
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  auto* tab = TabListInterface::From(browser())->GetActiveTab();
  service->InitSidePanelWithGhostLoader(browser(), tab, nullptr);

  auto* panel_controller =
      contextual_tasks::ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(panel_controller);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return panel_controller->IsPanelOpenForContextualTask(); }));

  content::WebContents* toolbar_contents =
      panel_controller->GetToolbarWebContents();
  ASSERT_TRUE(toolbar_contents);
  EXPECT_TRUE(content::WaitForLoadStop(toolbar_contents));

  auto* zoom_controller =
      zoom::ZoomController::FromWebContents(toolbar_contents);
  ASSERT_TRUE(zoom_controller);
  EXPECT_EQ(zoom::ZoomController::ZoomMode::ZOOM_MODE_DISABLED,
            zoom_controller->zoom_mode());
  EXPECT_DOUBLE_EQ(0.0, zoom_controller->GetZoomLevel());
}

IN_PROC_BROWSER_TEST_F(ContextualTasksToolbarPostRearchitectureBrowserTest,
                       TabAndNonToolbarNavigationsDoNotLockZoom) {
  content::HostZoomMap* default_zoom_map =
      content::HostZoomMap::GetDefaultForBrowserContext(
          browser()->GetProfile());
  default_zoom_map->SetDefaultZoomLevel(2.0);

  // Full-tab `ContextualTasksUIPostRearchitecture` pages (such as `/internals`)
  // and full-tab `chrome://contextual-tasks/` navigations must keep default
  // zoom enabled on the tab.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL("chrome://contextual-tasks/internals")));
  content::WebContents* tab_contents =
      TabListInterface::From(browser())->GetActiveTab()->GetContents();
  ASSERT_NE(tab_contents->GetWebUI(), nullptr);
  auto* tab_zoom_controller =
      zoom::ZoomController::FromWebContents(tab_contents);
  ASSERT_TRUE(tab_zoom_controller);
  EXPECT_EQ(zoom::ZoomController::ZoomMode::ZOOM_MODE_DEFAULT,
            tab_zoom_controller->zoom_mode());
  EXPECT_DOUBLE_EQ(2.0, tab_zoom_controller->GetZoomLevel());

  (void)ui_test_utils::NavigateToURL(browser(),
                                     GURL(chrome::kChromeUIContextualTasksURL));
  tab_contents =
      TabListInterface::From(browser())->GetActiveTab()->GetContents();
  tab_zoom_controller = zoom::ZoomController::FromWebContents(tab_contents);
  ASSERT_TRUE(tab_zoom_controller);
  EXPECT_EQ(zoom::ZoomController::ZoomMode::ZOOM_MODE_DEFAULT,
            tab_zoom_controller->zoom_mode());

  // Navigating a non-tab WebContents from `toolbar.html` to a non-toolbar URL
  // releases the zoom lock.
  std::unique_ptr<content::WebContents> standalone_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(browser()->GetProfile()));
  standalone_contents->GetController().LoadURL(
      GURL(chrome::kChromeUIContextualTasksToolbarURL), content::Referrer(),
      ui::PAGE_TRANSITION_AUTO_TOPLEVEL, std::string());
  EXPECT_TRUE(content::WaitForLoadStop(standalone_contents.get()));

  auto* standalone_zoom_controller =
      zoom::ZoomController::FromWebContents(standalone_contents.get());
  ASSERT_TRUE(standalone_zoom_controller);
  EXPECT_EQ(zoom::ZoomController::ZoomMode::ZOOM_MODE_DISABLED,
            standalone_zoom_controller->zoom_mode());
  EXPECT_DOUBLE_EQ(0.0, standalone_zoom_controller->GetZoomLevel());

  standalone_contents->GetController().LoadURL(
      GURL("chrome://contextual-tasks/internals"), content::Referrer(),
      ui::PAGE_TRANSITION_AUTO_TOPLEVEL, std::string());
  EXPECT_TRUE(content::WaitForLoadStop(standalone_contents.get()));
  standalone_zoom_controller =
      zoom::ZoomController::FromWebContents(standalone_contents.get());
  ASSERT_TRUE(standalone_zoom_controller);
  EXPECT_EQ(zoom::ZoomController::ZoomMode::ZOOM_MODE_DEFAULT,
            standalone_zoom_controller->zoom_mode());
}

#if defined(USE_AURA)
class ContextualTasksScrimOcclusionBrowserTest : public InProcessBrowserTest {
 public:
  ContextualTasksScrimOcclusionBrowserTest() {
    std::vector<base::test::FeatureRef> disabled_features;
#if BUILDFLAG(IS_WIN)
    // Disable Win32 top-level HWND occlusion tracking so unrelated windows
    // from parallel `browser_tests` workers cannot mark this test's root
    // window occluded, while keeping in-window Aura sibling occlusion active.
    disabled_features.push_back(features::kCalculateNativeWinOcclusion);
#endif
    feature_list_.InitWithFeaturesAndParameters(
        {{contextual_tasks::kContextualTasks, {}},
         {contextual_tasks::kContextualTasksForceEntryPointEligibility, {}},
         {contextual_tasks::kContextualTasksSidePanelRearchitecture, {}},
         // Explicitly opt into task preservation on close so `Close()`/`Show()`
         // reuses the cached task WebContents regardless of fieldtrial config.
         {contextual_tasks::kContextualTasksEphemeralBrandedEntryPoint,
          {{"ContextualTasksEntryPoint", "toolbar-ephemeral-branded"}}}},
        disabled_features);
  }

  void SetUpInProcessBrowserTestFixture() override {
    // Enable Aura occlusion backgrounding so occluded WebContents transition to
    // `content::Visibility::OCCLUDED` and suspend painting, matching
    // production. Mutate the command line here while still single-threaded,
    // after `BrowserTestBase::SetUp()` adds the switch and before
    // `ContentMain()` launches background threads.
    base::CommandLine::ForCurrentProcess()->RemoveSwitch(
        switches::kDisableBackgroundingOccludedWindowsForTesting);
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(
                base::BindRepeating([](content::BrowserContext* context) {
                  AimEligibilityServiceFactory::GetInstance()
                      ->SetTestingFactory(
                          context,
                          base::BindRepeating([](content::BrowserContext* ctx)
                                                  -> std::unique_ptr<
                                                      KeyedService> {
                            Profile* profile = Profile::FromBrowserContext(ctx);
                            auto service = std::make_unique<
                                testing::NiceMock<MockAimEligibilityService>>(
                                *profile->GetPrefs(),
                                TemplateURLServiceFactory::GetForProfile(
                                    profile),
                                profile->GetDefaultStoragePartition()
                                    ->GetURLLoaderFactoryForBrowserProcess(),
                                IdentityManagerFactory::GetForProfile(profile));
                            // Treat test `/search` URLs as non-AI search
                            // results pages on an allowed host so they commit
                            // in the side panel and trigger the ghost loader.
                            ON_CALL(*service, IsAimUrl(_, _))
                                .WillByDefault(testing::Return(false));
                            return service;
                          }));
                }));
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("www.google.com", "127.0.0.1");
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  base::CallbackListSubscription create_services_subscription_;
  gfx::ScopedAnimationDurationScaleMode zero_duration_mode_{
      gfx::ScopedAnimationDurationScaleMode::ZERO_DURATION};
};

IN_PROC_BROWSER_TEST_F(ContextualTasksScrimOcclusionBrowserTest,
                       GhostLoaderScrimDoesNotOccludeContentWebView) {
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  net::EmbeddedTestServer::ServerCertificateConfig cert_config;
  cert_config.dns_names = {"www.google.com"};
  https_server.SetSSLConfig(cert_config);

  // Hold `/hung-image` open so the navigation paints its document body without
  // reaching `DidStopLoading()`, verifying that `DidFirstVisuallyNonEmptyPaint`
  // dismisses the ghost loader while the page is still loading.
  auto hung_image =
      std::make_unique<net::test_server::ControllableHttpResponse>(
          &https_server, "/hung-image");
  https_server.RegisterRequestHandler(base::BindRepeating(
      [](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (!request.relative_url.starts_with("/search")) {
          return nullptr;
        }
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_code(net::HTTP_OK);
        response->set_content_type("text/html");
        if (request.relative_url.find("q=initial") != std::string::npos) {
          response->set_content(
              "<!DOCTYPE html><html><body>Initial</body></html>");
          return response;
        }
        // Emit >200 visible characters so Blink exceeds
        // `kVisualCharacterThreshold` and fires
        // `DidFirstVisuallyNonEmptyPaint()` while `/hung-image` is still open.
        response->set_content(
            "<!DOCTYPE html><html><body style='background:#ffffff'>"
            "<h1>Side panel results</h1><p>" +
            std::string(300, 'a') +
            "</p><img src='/hung-image'></body></html>");
        return response;
      }));
  ASSERT_TRUE(https_server.Start());

  browser()->GetWindow()->SetBounds(gfx::Rect(0, 0, 1200, 800));

  auto* service =
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  auto* tab = TabListInterface::From(browser())->GetActiveTab();
  service->InitSidePanelWithGhostLoader(browser(), tab, nullptr);

  auto* panel_controller =
      contextual_tasks::ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(panel_controller);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return panel_controller->IsPanelOpenForContextualTask(); }));

  auto* web_view = BrowserElementsViews::From(browser())
                       ->GetViewAs<contextual_tasks::ContextualTasksWebView>(
                           kContextualTasksSidePanelWebViewElementId);
  ASSERT_TRUE(web_view);
  ASSERT_TRUE(web_view->scrim_view());
  ASSERT_TRUE(web_view->content_web_view());

  content::WebContents* scrim_contents = web_view->scrim_view()->web_contents();
  content::WebContents* content_contents = web_view->web_contents();
  ASSERT_TRUE(scrim_contents);
  ASSERT_TRUE(content_contents);

  // First navigate `content_contents` to an initial page while the ghost loader
  // is hidden so `content_contents` has a live `RenderWidgetHostViewAura` and
  // is actively visible and laid out in the side panel.
  web_view->SetGhostLoaderVisible(false);
  const GURL initial_url =
      https_server.GetURL("www.google.com", "/search?q=initial");
  content_contents->GetController().LoadURL(initial_url, content::Referrer(),
                                            ui::PAGE_TRANSITION_AUTO_TOPLEVEL,
                                            std::string());
  // Wait for `initial_url` to finish both loading and its first visually
  // non-empty paint so its async paint IPC settles before showing the scrim.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content_contents->GetLastCommittedURL().GetQuery().find(
               "q=initial") != std::string::npos &&
           !content_contents->IsLoading() &&
           content_contents->CompletedFirstVisuallyNonEmptyPaint() &&
           content_contents->GetNativeView()->GetOcclusionState() ==
               aura::Window::OcclusionState::VISIBLE &&
           content_contents->GetVisibility() == content::Visibility::VISIBLE &&
           content_contents->GetRenderWidgetHostView() &&
           content_contents->GetRenderWidgetHostView()->IsShowing();
  })) << "committed="
      << content_contents->GetLastCommittedURL()
      << " visible=" << content_contents->GetVisibleURL()
      << " loading=" << content_contents->IsLoading()
      << " painted=" << content_contents->CompletedFirstVisuallyNonEmptyPaint()
      << " content_bounds=" << web_view->content_web_view()->bounds().ToString()
      << " content_visible=" << content_contents->GetNativeView()->IsVisible()
      << " content_occ="
      << static_cast<int>(
             content_contents->GetNativeView()->GetOcclusionState())
      << " content_vis=" << static_cast<int>(content_contents->GetVisibility())
      << " rwhv=" << content_contents->GetRenderWidgetHostView();

  // Now show the ghost loader and wait until `ghost_loader.html` has committed
  // an opaque compositor frame (`SetTransparent(false)` on its Aura window).
  web_view->SetGhostLoaderVisible(true);
  web_view->GetWidget()->LayoutRootViewIfNecessary();
  ASSERT_TRUE(web_view->IsGhostLoaderVisible());
  ASSERT_TRUE(content::WaitForLoadStop(scrim_contents));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    aura::Window* scrim_rwhv_window = scrim_contents->GetContentNativeView();
    return scrim_rwhv_window && !scrim_rwhv_window->GetTransparent();
  }));
  web_view->GetWidget()->LayoutRootViewIfNecessary();
  ASSERT_TRUE(web_view->IsGhostLoaderVisible());

  // Even while the visually opaque ghost loader scrim covers
  // `content_web_view_`, Aura's `WindowOcclusionTracker` must keep the
  // underlying content window and `WebContents` visible so it can paint.
  EXPECT_EQ(content_contents->GetNativeView()->GetOcclusionState(),
            aura::Window::OcclusionState::VISIBLE);
  EXPECT_EQ(content_contents->GetVisibility(), content::Visibility::VISIBLE);
  ASSERT_TRUE(content_contents->GetRenderWidgetHostView());
  EXPECT_TRUE(content_contents->GetRenderWidgetHostView()->IsShowing());

  // Navigate the side panel content to a search results URL whose subresource
  // stays hung so `DidStopLoading()` cannot fire.
  const GURL search_url = https_server.GetURL("www.google.com", "/search?q=a");
  content_contents->GetController().LoadURL(search_url, content::Referrer(),
                                            ui::PAGE_TRANSITION_AUTO_TOPLEVEL,
                                            std::string());
  hung_image->WaitForRequest();

  // Because `content_web_view_` stays unoccluded, Blink paints the document
  // body and `DidFirstVisuallyNonEmptyPaint()` dismisses the ghost loader
  // before `DidStopLoading()` fires.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !web_view->IsGhostLoaderVisible();
  })) << "committed="
      << content_contents->GetLastCommittedURL()
      << " visible=" << content_contents->GetVisibleURL()
      << " loading=" << content_contents->IsLoading()
      << " painted=" << content_contents->CompletedFirstVisuallyNonEmptyPaint()
      << " content_occ="
      << static_cast<int>(
             content_contents->GetNativeView()->GetOcclusionState())
      << " content_vis=" << static_cast<int>(content_contents->GetVisibility());
  EXPECT_NE(content_contents->GetLastCommittedURL().GetQuery().find("q=a"),
            std::string::npos);
  EXPECT_TRUE(content_contents->CompletedFirstVisuallyNonEmptyPaint());
  EXPECT_TRUE(content_contents->IsLoading());
  EXPECT_EQ(content_contents->GetNativeView()->GetOcclusionState(),
            aura::Window::OcclusionState::VISIBLE);
  EXPECT_EQ(content_contents->GetVisibility(), content::Visibility::VISIBLE);

  // Once the ghost loader is dismissed, the scrim window itself transitions to
  // `HIDDEN` so its animations do not keep running offscreen.
  EXPECT_EQ(scrim_contents->GetNativeView()->GetOcclusionState(),
            aura::Window::OcclusionState::HIDDEN);

  hung_image->Done();
  ASSERT_TRUE(content::WaitForLoadStop(content_contents));

  // Close and reopen the side panel so `ContextualTasksPanelHostDesktop`
  // destroys the first `ContextualTasksScrimView` and reattaches the same
  // cached scrim `WebContents` to a new view, verifying clean un-exclusion and
  // re-exclusion.
  panel_controller->Close();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !panel_controller->IsPanelOpenForContextualTask(); }));

  panel_controller->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT,
      /*use_no_animation=*/true);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    if (!panel_controller->IsPanelOpenForContextualTask()) {
      return false;
    }
    auto* view = BrowserElementsViews::From(browser())
                     ->GetViewAs<contextual_tasks::ContextualTasksWebView>(
                         kContextualTasksSidePanelWebViewElementId);
    return view && view->web_contents() == content_contents &&
           content_contents->GetNativeView()->IsVisible();
  }));
  auto* reopened_web_view =
      BrowserElementsViews::From(browser())
          ->GetViewAs<contextual_tasks::ContextualTasksWebView>(
              kContextualTasksSidePanelWebViewElementId);
  ASSERT_TRUE(reopened_web_view);
  ASSERT_TRUE(reopened_web_view->scrim_view());
  EXPECT_EQ(reopened_web_view->scrim_view()->web_contents(), scrim_contents);

  reopened_web_view->SetGhostLoaderVisible(true);
  reopened_web_view->GetWidget()->LayoutRootViewIfNecessary();
  ASSERT_TRUE(reopened_web_view->IsGhostLoaderVisible());
  EXPECT_EQ(content_contents->GetNativeView()->GetOcclusionState(),
            aura::Window::OcclusionState::VISIBLE);
  EXPECT_EQ(content_contents->GetVisibility(), content::Visibility::VISIBLE);
}
#endif  // defined(USE_AURA)
#endif  // !BUILDFLAG(IS_ANDROID)
