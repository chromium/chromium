// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <map>
#include <optional>
#include <vector>

#include "base/auto_reset.h"
#include "base/base64url.h"
#include "base/callback_list.h"
#include "base/check_deref.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/uuid.h"
#include "build/build_config.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/autocomplete/chrome_autocomplete_provider_client.h"
#include "chrome/browser/contextual_search/contextual_search_service_factory.h"
#include "chrome/browser/contextual_search/contextual_search_web_contents_helper.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_cookie_synchronizer.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_eligibility_manager.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_controller.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_side_panel_coordinator.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_utils.h"
#include "chrome/browser/contextual_tasks/mock_contextual_tasks_ui_service_delegate.h"
#include "chrome/browser/lens/core/mojom/lens.mojom.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/contextual_search/tab_contextualization_controller.h"
#include "chrome/browser/ui/lens/lens_overlay_controller.h"
#include "chrome/browser/ui/lens/lens_overlay_query_controller.h"
#include "chrome/browser/ui/lens/lens_overlay_side_panel_coordinator.h"
#include "chrome/browser/ui/lens/lens_overlay_wait_for_paint_utils.h"
#include "chrome/browser/ui/lens/lens_preselection_bubble.h"
#include "chrome/browser/ui/lens/lens_search_contextualization_controller.h"
#include "chrome/browser/ui/lens/lens_search_controller.h"
#include "chrome/browser/ui/lens/lens_search_feature_flag_utils.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_state_manager.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/location_bar/lens_overlay_homework_page_action_controller.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/search_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/contextual_search/contextual_search_service.h"
#include "components/contextual_search/contextual_search_session_handle.h"
#include "components/contextual_search/contextual_search_types.h"
#include "components/contextual_search/internal/composebox_query_controller.h"
#include "components/contextual_search/mock_contextual_search_session_handle.h"
#include "components/contextual_search/pref_names.h"
#include "components/contextual_tasks/public/features.h"
#include "components/contextual_tasks/public/host_override.h"
#include "components/contextual_tasks/public/mock_contextual_tasks_service.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/lens/lens_features.h"
#include "components/lens/lens_overlay_dismissal_source.h"
#include "components/lens/lens_overlay_invocation_source.h"
#include "components/lens/lens_overlay_permission_utils.h"
#include "components/omnibox/browser/aim_eligibility_service_features.h"
#include "components/omnibox/browser/mock_aim_eligibility_service.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/optimization_guide/content/browser/page_context_eligibility.h"
#include "components/optimization_guide/content/browser/page_context_eligibility_api.h"
#include "components/prefs/pref_service.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/ukm/test_ukm_recorder.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/base/url_util.h"
#include "net/test/embedded_test_server/controllable_http_response.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "pdf/buildflags.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "third_party/lens_server_proto/lens_overlay_contextual_inputs.pb.h"
#include "third_party/lens_server_proto/lens_overlay_server.pb.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/view_utils.h"

#if BUILDFLAG(ENABLE_PDF)
#include "chrome/browser/pdf/pdf_extension_test_util.h"
#include "components/pdf/browser/pdf_document_helper.h"
#endif  // BUILDFLAG(ENABLE_PDF)

namespace {

GURL g_test_server_url;

class TestingContextualTasksUiService
    : public contextual_tasks::ContextualTasksUiService,
      public content::WebContentsObserver {
 public:
  TestingContextualTasksUiService(
      Profile* profile,
      contextual_tasks::ContextualTasksService* contextual_tasks_service,
      signin::IdentityManager* identity_manager,
      AimEligibilityService* aim_eligibility_service)
      : ContextualTasksUiService(
            profile,
            std::make_unique<testing::NiceMock<
                contextual_tasks::MockContextualTasksUiServiceDelegate>>(),
            contextual_tasks_service,
            identity_manager,
            aim_eligibility_service,
            std::make_unique<
                contextual_tasks::ContextualTasksEligibilityManager>(
                profile->GetPrefs(),
                identity_manager,
                aim_eligibility_service),
            std::unique_ptr<
                contextual_tasks::ContextualTasksCookieSynchronizer>()),
        profile_(profile),
        contextual_tasks_service_(contextual_tasks_service) {}
  ~TestingContextualTasksUiService() override = default;

  void Shutdown() override {
    stub_web_contents_ = nullptr;
    contextual_tasks::ContextualTasksUiService::Shutdown();
  }

  bool CookieJarContainsPrimaryAccount() override {
    return cookie_jar_contains_primary_account_;
  }

  void SetCookieJarContainsPrimaryAccount(bool contains) {
    cookie_jar_contains_primary_account_ = contains;
  }

  void StartTaskUiInSidePanelImpl(
      BrowserWindowInterface* browser_window_interface,
      tabs::TabInterface* tab_interface,
      const GURL& url,
      std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
          session_handle,
      contextual_tasks::StartTaskUiOptions options) override {
    is_panel_open_ = true;
    last_task_url_ = url;
    if (session_handle) {
      session_handle_ = std::move(session_handle);
    }
    if (!stub_web_contents_) {
      content::WebContents::CreateParams params(profile_);
      auto web_contents = content::WebContents::Create(params);
      stub_web_contents_ = web_contents.get();
      Observe(stub_web_contents_);
      browser_window_interface->GetTabStripModel()->AppendWebContents(
          std::move(web_contents), /*foreground=*/false);
    }
    std::string webui_url = "chrome://contextual-tasks/?aimUrl=" + url.spec();
    stub_web_contents_->GetController().LoadURL(
        GURL(webui_url), content::Referrer(), ui::PAGE_TRANSITION_LINK,
        std::string());
  }

  content::WebContents* stub_web_contents() { return stub_web_contents_.get(); }

  bool IsWebContentsInSidePanel(
      content::WebContents* web_contents) const override {
    if (stub_web_contents_ && web_contents == stub_web_contents_) {
      return true;
    }
    return contextual_tasks::ContextualTasksUiService::IsWebContentsInSidePanel(
        web_contents);
  }

  void InitSidePanelWithGhostLoader(
      BrowserWindowInterface* browser_window_interface,
      tabs::TabInterface* tab_interface,
      std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
          session_handle,
      omnibox::ChromeAimEntryPoint entry_point =
          omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT) override {
    is_panel_open_ = true;
    session_handle_ = std::move(session_handle);
  }

  void StartTaskUiInSidePanelWithErrorPage(
      BrowserWindowInterface* browser_window_interface,
      tabs::TabInterface* tab_interface,
      std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
          session_handle,
      omnibox::ChromeAimEntryPoint entry_point) override {
    is_panel_open_ = true;
    session_handle_ = std::move(session_handle);

    auto web_contents = content::WebContents::Create(
        content::WebContents::CreateParams(profile_));
    stub_web_contents_ = web_contents.get();
    Observe(stub_web_contents_);
    browser_window_interface->GetTabStripModel()->AppendWebContents(
        std::move(web_contents), /*foreground=*/false);
    stub_web_contents_->GetController().LoadURL(
        GURL("about:blank"), content::Referrer(), ui::PAGE_TRANSITION_LINK,
        std::string());

    if (contextual_tasks_service_ && tab_interface) {
      auto task = contextual_tasks_service_->CreateTask();
      pending_error_page_task_id_ = task.GetTaskId();
      SessionID session_id =
          sessions::SessionTabHelper::IdForTab(tab_interface->GetContents());
      if (session_id.is_valid()) {
        contextual_tasks_service_->AssociateTabWithTask(task.GetTaskId(),
                                                        session_id);
      }
    }

    contextual_tasks::RecordErrorPageShown(
        contextual_search::ContextualSearchSource::kLens);

    auto* controller = contextual_tasks::ContextualTasksPanelController::From(
        browser_window_interface);
    if (controller) {
      controller->Show();
    }
  }

  bool IsPendingErrorPage(const base::Uuid& task_id) override {
    return task_id == pending_error_page_task_id_;
  }

  bool HasPendingErrorPage() const {
    return pending_error_page_task_id_.is_valid();
  }

  std::optional<GURL> GetInitialUrlForTask(const base::Uuid& uuid) override {
    if (uuid == pending_task_id_) {
      return pending_task_url_;
    }
    return std::nullopt;
  }

  bool IsAiUrl(const GURL& url) override {
    return (ai_url_for_testing_.is_valid() && url == ai_url_for_testing_) ||
           contextual_tasks::ContextualTasksUiService::IsAiUrl(url);
  }

  // Makes `url` be treated as an AI Mode page (e.g. like g.ai).
  void SetAiUrlForTesting(const GURL& url) { ai_url_for_testing_ = url; }

  bool IsPanelOpen() const { return is_panel_open_; }
  void SetPanelOpen(bool open) { is_panel_open_ = open; }

  contextual_search::ContextualSearchSessionHandle* GetSessionHandle() {
    return session_handle_.get();
  }

  const GURL& last_task_url() const { return last_task_url_; }

 private:
  bool cookie_jar_contains_primary_account_ = true;
  bool is_panel_open_ = false;
  raw_ptr<Profile> profile_;
  raw_ptr<content::WebContents, DanglingUntriaged> stub_web_contents_ = nullptr;
  raw_ptr<contextual_tasks::ContextualTasksService> contextual_tasks_service_;
  base::Uuid pending_error_page_task_id_;
  base::Uuid pending_task_id_;
  GURL pending_task_url_;
  GURL last_task_url_;
  GURL ai_url_for_testing_;
  std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
      session_handle_;
};

std::unique_ptr<KeyedService> BuildMockAimServiceEligibilityServiceInstance(
    content::BrowserContext* context) {
  Profile* profile = Profile::FromBrowserContext(context);
  std::unique_ptr<MockAimEligibilityService> mock_aim_eligibility_service =
      std::make_unique<MockAimEligibilityService>(
          CHECK_DEREF(profile->GetPrefs()), /*template_url_service=*/nullptr,
          /*url_loader_factory=*/nullptr, /*identity_manager=*/nullptr,
          AimEligibilityService::Configuration{});

  omnibox::RuleSet* rule_set =
      mock_aim_eligibility_service->config().mutable_rule_set();
  auto* input_rule = rule_set->add_input_type_rules();
  input_rule->set_input_type(omnibox::INPUT_TYPE_LENS_IMAGE);
  input_rule->set_max_instance(1);
  input_rule->add_allowed_input_types(omnibox::INPUT_TYPE_LENS_IMAGE);

  auto* input_rule2 = rule_set->add_input_type_rules();
  input_rule2->set_input_type(omnibox::INPUT_TYPE_BROWSER_TAB);
  input_rule2->set_max_instance(5);
  input_rule2->add_allowed_input_types(omnibox::INPUT_TYPE_LENS_IMAGE);
  input_rule2->add_allowed_input_types(omnibox::INPUT_TYPE_LENS_FILE);
  input_rule2->add_allowed_input_types(omnibox::INPUT_TYPE_BROWSER_TAB);

  mock_aim_eligibility_service->config()
      .add_input_type_configs()
      ->set_input_type(omnibox::INPUT_TYPE_LENS_IMAGE);
  mock_aim_eligibility_service->config()
      .add_input_type_configs()
      ->set_input_type(omnibox::INPUT_TYPE_LENS_FILE);
  mock_aim_eligibility_service->config()
      .add_input_type_configs()
      ->set_input_type(omnibox::INPUT_TYPE_BROWSER_TAB);

  EXPECT_CALL(*mock_aim_eligibility_service, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&mock_aim_eligibility_service->config()));

  return std::move(mock_aim_eligibility_service);
}

constexpr char kDocumentWithNamedElement[] = "/select.html";

class MockLensSearchContextualizationController
    : public lens::LensSearchContextualizationController {
 public:
  explicit MockLensSearchContextualizationController(
      LensSearchController* lens_search_controller)
      : lens::LensSearchContextualizationController(lens_search_controller) {}
  ~MockLensSearchContextualizationController() override = default;

  void SetEligibility(bool eligible) { eligible_ = eligible; }

  bool GetCurrentPageContextEligibility() override { return eligible_; }

 private:
  bool eligible_ = true;
};

class TestingLensQueryFlowRouter : public lens::LensQueryFlowRouter {
 public:
  explicit TestingLensQueryFlowRouter(LensSearchController* controller)
      : LensQueryFlowRouter(controller) {
    mock_handle_ = std::make_unique<
        contextual_search::MockContextualSearchSessionHandle>();
    ON_CALL(*mock_handle_, CreateSearchUrl(::testing::_, ::testing::_))
        .WillByDefault(
            [this](std::unique_ptr<
                       contextual_search::ContextualSearchContextController::
                           CreateSearchUrlRequestInfo> Info,
                   base::OnceCallback<void(GURL)> callback) {
              GURL url = g_test_server_url;
              if (call_count_ > 0) {
                url = GURL(url.spec() +
                           "?q=" + base::NumberToString(call_count_));
              }
              call_count_++;
              base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
                  FROM_HERE, base::BindOnce(std::move(callback), url));
            });
  }
  ~TestingLensQueryFlowRouter() override = default;

  contextual_search::ContextualSearchSessionHandle*
  GetContextualSearchSessionHandle() const override {
    return mock_handle_.get();
  }

  bool IsActiveTabContextEligible() const override { return eligible_; }

  void SetEligibility(bool eligible) { eligible_ = eligible; }

 private:
  bool eligible_ = true;
  int call_count_ = 0;
  std::unique_ptr<contextual_search::MockContextualSearchSessionHandle>
      mock_handle_;
};

static bool g_use_real_query_flow_router = false;

class RealQueryFlowRouterForTesting : public lens::LensQueryFlowRouter {
 public:
  explicit RealQueryFlowRouterForTesting(LensSearchController* controller)
      : LensQueryFlowRouter(controller) {}

  std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
  CreateContextualSearchSessionHandle() override {
    auto handle = LensQueryFlowRouter::CreateContextualSearchSessionHandle();
    saved_session_handle_ = handle ? handle->AsWeakPtr() : nullptr;
    return handle;
  }

  contextual_search::ContextualSearchSessionHandle*
  GetContextualSearchSessionHandle() const override {
    if (auto* handle =
            LensQueryFlowRouter::GetContextualSearchSessionHandle()) {
      return handle;
    }
    return saved_session_handle_.get();
  }

  bool IsActiveTabContextEligible() const override { return true; }

 private:
  base::WeakPtr<contextual_search::ContextualSearchSessionHandle>
      saved_session_handle_;
};

class MockTabContextualizationController
    : public lens::TabContextualizationController {
 public:
  explicit MockTabContextualizationController(tabs::TabInterface* tab)
      : TabContextualizationController(tab) {}
  ~MockTabContextualizationController() override = default;

  void GetPageContext(GetPageContextCallback callback) override {
    auto data = std::make_unique<lens::ContextualInputData>();
    if (g_use_real_query_flow_router) {
      data->primary_content_type = lens::MimeType::kAnnotatedPageContent;
      data->page_url = GURL("https://example.com");
      data->page_title = "Example Title";
      data->context_input.emplace();
      data->context_input->emplace_back(std::vector<uint8_t>{1, 2, 3, 4},
                                        lens::MimeType::kAnnotatedPageContent);
      data->is_page_context_eligible = true;
      SkBitmap bitmap;
      bitmap.allocN32Pixels(10, 10);
      bitmap.eraseColor(SK_ColorRED);
      data->viewport_screenshot = bitmap;
    }
    std::move(callback).Run(std::move(data));
  }
};

class LensSearchControllerHelper : public LensSearchController {
 public:
  explicit LensSearchControllerHelper(tabs::TabInterface* tab)
      : LensSearchController(tab) {}
  ~LensSearchControllerHelper() override = default;

  std::unique_ptr<lens::LensQueryFlowRouter> CreateLensQueryFlowRouter()
      override {
    if (g_use_real_query_flow_router) {
      return std::make_unique<RealQueryFlowRouterForTesting>(this);
    }
    auto router = std::make_unique<TestingLensQueryFlowRouter>(this);
    router->SetEligibility(eligibility_);
    mock_router_ = router.get();
    return router;
  }

  void SetContextEligibility(bool eligible) {
    eligibility_ = eligible;
    if (mock_controller_) {
      mock_controller_->SetEligibility(eligible);
    }
    if (mock_router_) {
      mock_router_->SetEligibility(eligible);
    }
  }

 protected:
  std::unique_ptr<lens::LensSearchContextualizationController>
  CreateLensSearchContextualizationController() override {
    auto controller =
        std::make_unique<MockLensSearchContextualizationController>(this);
    controller->SetEligibility(eligibility_);
    mock_controller_ = controller.get();
    return controller;
  }

 private:
  bool eligibility_ = true;
  raw_ptr<MockLensSearchContextualizationController> mock_controller_ = nullptr;
  raw_ptr<TestingLensQueryFlowRouter, DisableDanglingPtrDetection>
      mock_router_ = nullptr;
};

// Override the factory to create our helper.
std::unique_ptr<LensSearchController> CreateLensSearchControllerHelper(
    tabs::TabInterface& tab) {
  return std::make_unique<LensSearchControllerHelper>(&tab);
}

}  // namespace

class ContextualTasksLensInteractionBrowserTestBase
    : public InProcessBrowserTest {
 public:
  ContextualTasksLensInteractionBrowserTestBase() {
    controller_override_ =
        tabs::TabFeatures::GetUserDataFactoryForTesting().AddOverrideForTesting(
            base::BindRepeating(
                [](tabs::TabInterface& tab)
                    -> std::unique_ptr<lens::TabContextualizationController> {
                  return std::make_unique<MockTabContextualizationController>(
                      &tab);
                }));
  }

  ui::UserDataFactory::ScopedOverride controller_override_;

  void SetUp() override {
    ASSERT_TRUE(embedded_test_server()->InitializeAndListen());
    InProcessBrowserTest::SetUp();
  }

  void SetUpInProcessBrowserTestFixture() override {
    InProcessBrowserTest::SetUpInProcessBrowserTestFixture();
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(base::BindRepeating(
                &ContextualTasksLensInteractionBrowserTestBase::
                    OnWillCreateBrowserContextServices,
                base::Unretained(this)));
  }

  void OnWillCreateBrowserContextServices(content::BrowserContext* context) {
    AimEligibilityServiceFactory::GetInstance()->SetTestingFactory(
        context,
        base::BindOnce(&BuildMockAimServiceEligibilityServiceInstance));

    contextual_tasks::ContextualTasksServiceFactory::GetInstance()
        ->SetTestingFactory(
            context, base::BindOnce([](content::BrowserContext* context)
                                        -> std::unique_ptr<KeyedService> {
              auto mock_service = std::make_unique<
                  contextual_tasks::MockContextualTasksService>();
              auto tab_to_task = std::make_shared<
                  std::map<SessionID, contextual_tasks::ContextualTask>>();
              ON_CALL(*mock_service, CreateTask()).WillByDefault([]() {
                return contextual_tasks::ContextualTask(
                    base::Uuid::GenerateRandomV4());
              });
              ON_CALL(*mock_service, CreateTaskFromUrl(::testing::_))
                  .WillByDefault([](const GURL& url) {
                    return contextual_tasks::ContextualTask(
                        base::Uuid::GenerateRandomV4());
                  });
              ON_CALL(*mock_service,
                      AssociateTabWithTask(::testing::_, ::testing::_))
                  .WillByDefault([tab_to_task](const base::Uuid& task_id,
                                               SessionID tab_id) {
                    tab_to_task->insert_or_assign(
                        tab_id, contextual_tasks::ContextualTask(task_id));
                  });
              ON_CALL(*mock_service, GetContextualTaskForTab(::testing::_))
                  .WillByDefault(
                      [tab_to_task](SessionID tab_id)
                          -> std::optional<contextual_tasks::ContextualTask> {
                        auto it = tab_to_task->find(tab_id);
                        return (it != tab_to_task->end())
                                   ? std::make_optional(it->second)
                                   : std::nullopt;
                      });
              ON_CALL(*mock_service,
                      GetContextForTask(::testing::_, ::testing::_,
                                        ::testing::_, ::testing::_))
                  .WillByDefault(::testing::WithArg<3>(
                      [](base::OnceCallback<void(
                             std::unique_ptr<
                                 contextual_tasks::ContextualTaskContext>)>
                             callback) {
                        contextual_tasks::ContextualTask dummy_task(
                            base::Uuid::GenerateRandomV4());
                        std::move(callback).Run(
                            std::make_unique<
                                contextual_tasks::ContextualTaskContext>(
                                dummy_task));
                      }));
              ON_CALL(*mock_service,
                      GetThreadUrlFromTaskId(::testing::_, ::testing::_,
                                             ::testing::_, ::testing::_))
                  .WillByDefault(::testing::WithArg<3>(
                      [](base::OnceCallback<void(GURL)> callback) {
                        std::move(callback).Run(GURL("https://www.google.com"));
                      }));
              return mock_service;
            }));

    contextual_tasks::ContextualTasksUiServiceFactory::GetInstance()
        ->SetTestingFactory(
            context,
            base::BindOnce(&ContextualTasksLensInteractionBrowserTestBase::
                               CreateTestingUiService,
                           base::Unretained(this)));
  }

 public:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();

    g_test_server_url = embedded_test_server()->GetURL("/empty.html");
    sessions::SessionTabHelper::CreateForWebContents(
        browser()->GetActiveTabInterface()->GetContents(),
        base::BindRepeating(
            [](content::WebContents*) -> sessions::SessionTabHelperDelegate* {
              return nullptr;
            }));
    embedded_test_server()->StartAcceptingConnections();

    // Permits sharing the page screenshot by default.
    PrefService* prefs = browser()->GetProfile()->GetPrefs();
    prefs->SetBoolean(lens::prefs::kLensSharingPageScreenshotEnabled, true);
    prefs->SetBoolean(lens::prefs::kLensSharingPageContentEnabled, true);

    // Ensure the DSE is Google.
    TemplateURLService* service =
        TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
    TemplateURLData data;
    data.SetShortName(u"Google");
    data.SetKeyword(u"google.com");
    data.SetURL("https://www.google.com/search?q={searchTerms}");
    data.image_url = "https://www.google.com/searchbyimage/upload";
    data.image_translate_url = "https://www.google.com/search?q={searchTerms}";
    data.new_tab_url = "https://www.google.com/_/chrome/newtab";
    data.contextual_search_url = "https://www.google.com/_/contextualsearch";
    data.logo_url = GURL(
        "https://www.google.com/images/branding/googlelogo/2x/"
        "googlelogo_color_272x92dp.png");
    data.alternate_urls = {"https://google.com/search?q={searchTerms}"};
    data.search_intent_params = {"q", "sclient", "tbm", "source", "tbs"};

    TemplateURL* template_url =
        service->Add(std::make_unique<TemplateURL>(data));
    service->SetUserSelectedDefaultSearchProvider(template_url);
  }

  void TearDownOnMainThread() override {
    testing_ui_service_ = nullptr;
    InProcessBrowserTest::TearDownOnMainThread();
  }

  LensSearchController* GetLensSearchController() {
    return LensSearchController::From(browser()->GetActiveTabInterface());
  }

  bool IsLensSidePanelOpen() {
    auto* coordinator =
        GetLensSearchController()->lens_overlay_side_panel_coordinator();
    return coordinator && coordinator->IsEntryShowing();
  }

  bool IsContextualTasksSidePanelOpen() {
    return testing_ui_service_ && testing_ui_service_->IsPanelOpen();
  }

  GURL GetLastContextualTasksUrl() const {
    return testing_ui_service_ ? testing_ui_service_->last_task_url() : GURL();
  }

  // Returns the session handle that Lens handed off to the side panel.
  contextual_search::ContextualSearchSessionHandle*
  GetContextualTasksSessionHandle() {
    return testing_ui_service_ ? testing_ui_service_->GetSessionHandle()
                               : nullptr;
  }

  void SetAiUrl(const GURL& url) {
    ASSERT_TRUE(testing_ui_service_);
    testing_ui_service_->SetAiUrlForTesting(url);
  }

  content::WebContents* GetContextualTasksWebContents() {
    if (testing_ui_service_ && testing_ui_service_->stub_web_contents()) {
      return testing_ui_service_->stub_web_contents();
    }

    auto* controller = contextual_tasks::ContextualTasksPanelController::From(
        GetBrowserWindowInterface());
    if (!controller) {
      return nullptr;
    }
    auto contents_list = controller->GetPanelWebContentsList();
    if (!contents_list.empty()) {
      return contents_list[0];
    }
    return controller->GetActiveWebContents();
  }

  content::WebContents* GetContextualTasksInnerWebContents() {
    auto* panel_contents = GetContextualTasksWebContents();
    if (!panel_contents) {
      return nullptr;
    }
    auto inner_contents = panel_contents->GetInnerWebContents();
    if (inner_contents.empty()) {
      return panel_contents;
    }
    return inner_contents[0];
  }

  bool IsContextualTasksErrorPageOpen() {
    if (auto* panel_controller =
            contextual_tasks::ContextualTasksPanelController::From(browser());
        panel_controller && panel_controller->IsErrorPageVisible()) {
      return true;
    }

    auto* ui_service = static_cast<TestingContextualTasksUiService*>(
        contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
            browser()->GetProfile()));
    if (ui_service && ui_service->HasPendingErrorPage()) {
      return true;
    }

    auto* contents = GetContextualTasksWebContents();
    if (!contents || !contents->GetWebUI()) {
      return false;
    }
    return content::EvalJs(contents,
                           "document.querySelector('contextual-tasks-app') ?"
                           "document.querySelector('contextual-tasks-app')."
                           "hasAttribute('is-error-page-visible_') : false;")
        .ExtractBool();
  }

  // Lens overlay takes a screenshot of the tab. In order to take a screenshot
  // the tab must not be about:blank and must be painted. By default opens in
  // the current tab.
  void WaitForPaint(
      std::string_view relative_url = kDocumentWithNamedElement,
      ui::mojom::WindowOpenDisposition disposition =
          ui::mojom::WindowOpenDisposition::kCurrentTab,
      int browser_test_flags = ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP) {
    const GURL url = embedded_test_server()->GetURL(relative_url);
    lens::WaitForPaint(browser(), url, disposition, browser_test_flags);
  }

  void WaitForOverlayToOpen(LensSearchController* controller) {
    auto* overlay_controller = controller->lens_overlay_controller();
    ASSERT_EQ(overlay_controller->state(),
              LensOverlayController::State::kScreenshot);
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return overlay_controller->state() ==
             LensOverlayController::State::kOverlay;
    }));
  }

 private:
  BrowserWindowInterface* GetBrowserWindowInterface() {
    return browser()->GetActiveTabInterface()->GetBrowserWindowInterface();
  }

  std::unique_ptr<KeyedService> CreateTestingUiService(
      content::BrowserContext* context) {
    Profile* profile = Profile::FromBrowserContext(context);
    auto service = std::make_unique<TestingContextualTasksUiService>(
        profile,
        contextual_tasks::ContextualTasksServiceFactory::GetForProfile(profile),
        IdentityManagerFactory::GetForProfile(profile),
        AimEligibilityServiceFactory::GetForProfile(profile));
    this->testing_ui_service_ = service.get();
    return service;
  }

  raw_ptr<TestingContextualTasksUiService> testing_ui_service_ = nullptr;
  base::CallbackListSubscription create_services_subscription_;
};

class ContextualTasksLensInteractionBrowserTest
    : public ContextualTasksLensInteractionBrowserTestBase {
 public:
  ContextualTasksLensInteractionBrowserTest() {
    lens_search_controller_override_ =
        tabs::TabFeatures::GetUserDataFactoryForTesting().AddOverrideForTesting(
            base::BindRepeating(&CreateLensSearchControllerHelper));
  }

  void SetUp() override {
    // Mock the cluster info and upload endpoints so `ComposeboxQueryController`
    // correctly transitions background file uploads to `kUploadSuccessful`.
    embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
        [](const net::test_server::HttpRequest& request)
            -> std::unique_ptr<net::test_server::HttpResponse> {
          if (base::StartsWith(request.relative_url, "/v1/clusterinfo",
                               base::CompareCase::SENSITIVE)) {
            lens::LensOverlayServerClusterInfoResponse response;
            response.set_search_session_id("search_session_id");
            response.set_server_session_id("server_session_id");
            std::string response_string;
            response.SerializeToString(&response_string);

            auto http_response =
                std::make_unique<net::test_server::BasicHttpResponse>();
            http_response->set_code(net::HTTP_OK);
            http_response->set_content(response_string);
            return http_response;
          }
          if (base::StartsWith(request.relative_url, "/v1/crupload",
                               base::CompareCase::SENSITIVE)) {
            lens::LensOverlayServerResponse response;
            std::string response_string;
            response.SerializeToString(&response_string);

            auto http_response =
                std::make_unique<net::test_server::BasicHttpResponse>();
            http_response->set_code(net::HTTP_OK);
            http_response->set_content(response_string);
            return http_response;
          }
          return nullptr;
        }));
    ASSERT_TRUE(embedded_test_server()->InitializeAndListen());
    std::vector<base::test::FeatureRefAndParams> enabled_features;
    enabled_features.reserve(10);
    enabled_features.push_back(
        {lens::features::kLensOverlay,
         {{"endpoint-url",
           embedded_test_server()->GetURL("/v1/crupload").spec()}}});
    enabled_features.push_back(
        {lens::features::kLensOverlayContextualSearchbox,
         {{"cluster-info-endpoint-url",
           embedded_test_server()->GetURL("/v1/clusterinfo").spec()}}});
    enabled_features.push_back(
        {lens::features::kLensComposeboxIdentityDelegation,
         {{"lens-composebox-cluster-info-endpoint-url",
           embedded_test_server()->GetURL("/v1/clusterinfo").spec()},
          {"lens-composebox-endpoint-url",
           embedded_test_server()->GetURL("/v1/crupload").spec()}}});
    for (auto& feature : GetAdditionalEnabledFeatures()) {
      enabled_features.push_back(std::move(feature));
    }
    feature_list_.InitWithFeaturesAndParameters(
        enabled_features, GetAdditionalDisabledFeatures());
    InProcessBrowserTest::SetUp();
  }

 protected:
  virtual std::vector<base::test::FeatureRefAndParams>
  GetAdditionalEnabledFeatures() {
    return {};
  }

  virtual std::vector<base::test::FeatureRef> GetAdditionalDisabledFeatures() {
    return {};
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  ui::UserDataFactory::ScopedOverride lens_search_controller_override_;
  base::AutoReset<bool> ignore_non_official_api_keys_{
      ComposeboxQueryController::SetIgnoreNonOfficialApiKeysForTesting()};
};

class ContextualTasksLensInteractionSeparateViewportRequestIdsBrowserTest
    : public ContextualTasksLensInteractionBrowserTest {
 public:
  ContextualTasksLensInteractionSeparateViewportRequestIdsBrowserTest() {
    g_use_real_query_flow_router = true;
  }
  ~ContextualTasksLensInteractionSeparateViewportRequestIdsBrowserTest()
      override {
    g_use_real_query_flow_router = false;
  }

  void SetUpOnMainThread() override {
    ContextualTasksLensInteractionBrowserTest::SetUpOnMainThread();
    browser()->GetProfile()->GetPrefs()->SetBoolean(
        lens::prefs::kLensSharingPageScreenshotEnabled, true);
    browser()->GetProfile()->GetPrefs()->SetBoolean(
        lens::prefs::kLensSharingPageContentEnabled, true);
    browser()->GetProfile()->GetPrefs()->SetInteger(
        contextual_search::kSearchContentSharingSettings,
        static_cast<int>(
            contextual_search::SearchContentSharingSettingsValue::kEnabled));
    search_test_utils::WaitForTemplateURLServiceToLoad(
        TemplateURLServiceFactory::GetForProfile(browser()->GetProfile()));
  }

 protected:
  std::vector<base::test::FeatureRefAndParams> GetAdditionalEnabledFeatures()
      override {
    return {{lens::features::kLensUseSeparateRequestIdForViewportImages, {}}};
  }

  std::vector<base::test::FeatureRef> GetAdditionalDisabledFeatures() override {
    // Disable kContextualTasksUpdatedEntryPoints because this test verifies the
    // upload flow that sends both the viewport image and page content when
    // invoked from the app menu, whereas kContextualTasksUpdatedEntryPoints
    // treats the app menu invocation as region-only.
    return {contextual_tasks::kContextualTasksUpdatedEntryPoints};
  }

  lens::LensOverlayContextualInputs GetContextualInputsFromUrl(
      const GURL& url) {
    std::string contextual_inputs_param;
    EXPECT_TRUE(
        net::GetValueForKeyInQuery(url, "cinpts", &contextual_inputs_param));
    std::string serialized_proto;
    EXPECT_TRUE(base::Base64UrlDecode(
        contextual_inputs_param, base::Base64UrlDecodePolicy::DISALLOW_PADDING,
        &serialized_proto));
    lens::LensOverlayContextualInputs proto;
    EXPECT_TRUE(proto.ParseFromString(serialized_proto));
    return proto;
  }
};

#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_TextQueryFromComposeboxLoadsResultWithSeparateViewportRequestIds \
  DISABLED_TextQueryFromComposeboxLoadsResultWithSeparateViewportRequestIds
#else
#define MAYBE_TextQueryFromComposeboxLoadsResultWithSeparateViewportRequestIds \
  TextQueryFromComposeboxLoadsResultWithSeparateViewportRequestIds
#endif
IN_PROC_BROWSER_TEST_F(
    ContextualTasksLensInteractionSeparateViewportRequestIdsBrowserTest,
    MAYBE_TextQueryFromComposeboxLoadsResultWithSeparateViewportRequestIds) {
  // Wait for the page to be painted to prevent flakiness when screenshotting.
  WaitForPaint();

  auto* controller = GetLensSearchController();
  ASSERT_TRUE(controller);

  // Open Lens Overlay via App Menu so full page content and viewport are
  // uploaded.
  controller->OpenLensOverlay(lens::LensOverlayInvocationSource::kAppMenu);

  // Wait for the screenshot to be captured and overlay to be shown.
  WaitForOverlayToOpen(controller);
  ASSERT_TRUE(controller->IsShowingUI());

  // Issue a text query from composebox.
  controller->IssueTextSearchRequest(
      lens::LensOverlayInvocationSource::kContextualTasksComposebox,
      "test query", /*additional_query_parameters=*/{},
      omnibox::AutocompleteMatchType::kSearchWhatYouTyped,
      /*is_zero_prefix_suggestion=*/false,
      /*suppress_contextualization=*/false);

  // Wait for the side panel to open and the last task URL to be populated.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !GetLastContextualTasksUrl().is_empty(); }));

  lens::LensOverlayContextualInputs contextual_inputs =
      GetContextualInputsFromUrl(GetLastContextualTasksUrl());
  ASSERT_EQ(contextual_inputs.inputs_size(), 2);
  bool viewport_is_first = contextual_inputs.inputs(0).is_viewport_image();
  const auto& viewport_input =
      contextual_inputs.inputs(viewport_is_first ? 0 : 1);
  const auto& page_input = contextual_inputs.inputs(viewport_is_first ? 1 : 0);
  EXPECT_TRUE(viewport_input.is_viewport_image());
  EXPECT_EQ(viewport_input.request_id().media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_DEFAULT_IMAGE);
  EXPECT_FALSE(page_input.is_viewport_image());
  EXPECT_EQ(page_input.request_id().media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_WEBPAGE);
  EXPECT_EQ(viewport_input.request_id().context_id(),
            page_input.request_id().context_id());
  EXPECT_NE(viewport_input.request_id().uuid(), page_input.request_id().uuid());
}

#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_TextQueryOnAiModePageKeepsTabDeselectable \
  DISABLED_TextQueryOnAiModePageKeepsTabDeselectable
#else
#define MAYBE_TextQueryOnAiModePageKeepsTabDeselectable \
  TextQueryOnAiModePageKeepsTabDeselectable
#endif
class ContextualTasksLensInteractionSidePanelRearchitectureBrowserTest
    : public ContextualTasksLensInteractionSeparateViewportRequestIdsBrowserTest {
 protected:
  std::vector<base::test::FeatureRefAndParams> GetAdditionalEnabledFeatures()
      override {
    std::vector<base::test::FeatureRefAndParams> features =
        ContextualTasksLensInteractionSeparateViewportRequestIdsBrowserTest::
            GetAdditionalEnabledFeatures();
    // Tabs that were already submitted can only be deselected in the
    // rearchitected side panel.
    features.push_back(
        {contextual_tasks::kContextualTasksSidePanelRearchitecture, {}});
    return features;
  }
};

// AI Mode pages cannot be picked in the tab picker. If Lens attaches one as
// page context before the side panel opens, the tab picker must still list it
// so that the user can deselect it.
IN_PROC_BROWSER_TEST_F(
    ContextualTasksLensInteractionSidePanelRearchitectureBrowserTest,
    MAYBE_TextQueryOnAiModePageKeepsTabDeselectable) {
  // Wait for the page to be painted to prevent flakiness when screenshotting.
  WaitForPaint();

  tabs::TabInterface* tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(tab);
  const GURL page_url = tab->GetContents()->GetLastCommittedURL();
  const SessionID tab_id =
      sessions::SessionTabHelper::IdForTab(tab->GetContents());
  ASSERT_TRUE(tab_id.is_valid());

  // Treat the page as an AI Mode page (e.g. g.ai). It cannot be picked while
  // it is not attached.
  SetAiUrl(page_url);
  EXPECT_FALSE(contextual_tasks::IsRecentTabSelectable(
      *tab, page_url, /*always_include_tab_ids=*/{},
      /*exclude_page_context_ineligible_tabs=*/false));

  auto* controller = GetLensSearchController();
  ASSERT_TRUE(controller);

  // Open Lens Overlay via App Menu so the full page content is uploaded.
  controller->OpenLensOverlay(lens::LensOverlayInvocationSource::kAppMenu);
  WaitForOverlayToOpen(controller);
  ASSERT_TRUE(controller->IsShowingUI());

  // Issue a contextual searchbox query, which opens the side panel.
  controller->IssueTextSearchRequest(
      lens::LensOverlayInvocationSource::kContextualTasksComposebox,
      "test query", /*additional_query_parameters=*/{},
      omnibox::AutocompleteMatchType::kSearchWhatYouTyped,
      /*is_zero_prefix_suggestion=*/false,
      /*suppress_contextualization=*/false);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !GetLastContextualTasksUrl().is_empty(); }));

  // Lens attached the AI Mode page to the session that the side panel uses, so
  // the tab picker lists it.
  contextual_search::ContextualSearchSessionHandle* session_handle =
      GetContextualTasksSessionHandle();
  ASSERT_TRUE(session_handle);
  EXPECT_TRUE(session_handle->GetNonDeselectedTabSessionIds().contains(tab_id));
  EXPECT_TRUE(contextual_tasks::IsRecentTabSelectable(
      *tab, page_url, session_handle->GetNonDeselectedTabSessionIds(),
      /*exclude_page_context_ineligible_tabs=*/false));

  // Deselecting the tab in the tab picker removes it from the session.
  EXPECT_TRUE(session_handle->DeleteTabContext(
      tab_id, page_url, base::UTF16ToUTF8(tab->GetContents()->GetTitle())));

  EXPECT_FALSE(session_handle->GetTabContextState().ContainsTab(tab_id));
  EXPECT_FALSE(
      session_handle->GetNonDeselectedTabSessionIds().contains(tab_id));
  EXPECT_FALSE(contextual_tasks::IsRecentTabSelectable(
      *tab, page_url, session_handle->GetNonDeselectedTabSessionIds(),
      /*exclude_page_context_ineligible_tabs=*/false));
}

#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_RegionSelectionLoadsResultWithSeparateViewportRequestIds \
  DISABLED_RegionSelectionLoadsResultWithSeparateViewportRequestIds
#else
#define MAYBE_RegionSelectionLoadsResultWithSeparateViewportRequestIds \
  RegionSelectionLoadsResultWithSeparateViewportRequestIds
#endif
IN_PROC_BROWSER_TEST_F(
    ContextualTasksLensInteractionSeparateViewportRequestIdsBrowserTest,
    MAYBE_RegionSelectionLoadsResultWithSeparateViewportRequestIds) {
  // Wait for the page to be painted to prevent flakiness when screenshotting.
  WaitForPaint();

  auto* controller = GetLensSearchController();
  ASSERT_TRUE(controller);

  // Open Lens Overlay via App Menu.
  controller->OpenLensOverlay(lens::LensOverlayInvocationSource::kAppMenu);

  // Wait for the screenshot to be captured and overlay to be shown.
  WaitForOverlayToOpen(controller);
  ASSERT_TRUE(controller->IsShowingUI());

  // Simulate a region selection which calls IssueLensRegionRequest.
  auto region = lens::mojom::CenterRotatedBox::New();
  region->box = gfx::RectF(0.5, 0.5, 0.1, 0.1);
  region->coordinate_type =
      lens::mojom::CenterRotatedBox_CoordinateType::kNormalized;
  controller->lens_overlay_controller()->IssueLensRegionRequestForTesting(
      std::move(region), /*is_click=*/false);

  // Wait for the side panel to open and the last task URL to be populated.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !GetLastContextualTasksUrl().is_empty(); }));

  lens::LensOverlayContextualInputs contextual_inputs =
      GetContextualInputsFromUrl(GetLastContextualTasksUrl());
  ASSERT_EQ(contextual_inputs.inputs_size(), 2);
  bool viewport_is_first = contextual_inputs.inputs(0).is_viewport_image();
  const auto& viewport_input =
      contextual_inputs.inputs(viewport_is_first ? 0 : 1);
  const auto& page_input = contextual_inputs.inputs(viewport_is_first ? 1 : 0);
  EXPECT_TRUE(viewport_input.is_viewport_image());
  EXPECT_EQ(viewport_input.request_id().media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_DEFAULT_IMAGE);
  EXPECT_FALSE(page_input.is_viewport_image());
  EXPECT_EQ(page_input.request_id().media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_WEBPAGE);
  EXPECT_EQ(viewport_input.request_id().context_id(),
            page_input.request_id().context_id());
  EXPECT_NE(viewport_input.request_id().uuid(), page_input.request_id().uuid());
}

IN_PROC_BROWSER_TEST_F(ContextualTasksLensInteractionBrowserTest,
                       RegionSelectionCapturesContextAndKeepsOverlayOpen) {
  // Wait for the page to be painted to prevent flakiness when screenshotting.
  WaitForPaint();

  // Verify feature flag is enabled.
  ASSERT_TRUE(contextual_tasks::GetEnableLensInContextualTasks());

  auto* controller = GetLensSearchController();
  ASSERT_TRUE(controller);

  // Open Lens Overlay via Composebox button.
  controller->OpenLensOverlay(
      lens::LensOverlayInvocationSource::kContextualTasksComposebox);

  // Wait for the screenshot to be captured.
  WaitForOverlayToOpen(controller);
  ASSERT_TRUE(controller->IsShowingUI());

  // Simulate a region selection which calls IssueLensRegionRequest.
  auto region = lens::mojom::CenterRotatedBox::New();
  region->box = gfx::RectF(0.5, 0.5, 0.1, 0.1);
  region->coordinate_type =
      lens::mojom::CenterRotatedBox_CoordinateType::kNormalized;
  controller->lens_overlay_controller()->IssueLensRegionRequestForTesting(
      std::move(region), /*is_click=*/false);

  // This should trigger the logic to capture the region, but the overlay should
  // remain open.

  // Verify Side Panel is NOT open (Lens results panel shouldn't open).
  EXPECT_FALSE(IsLensSidePanelOpen());

  // Verify Overlay state is STILL showing.
  EXPECT_TRUE(controller->IsShowingUI());
}

IN_PROC_BROWSER_TEST_F(ContextualTasksLensInteractionBrowserTest,
                       TextQueryFromComposeboxLoadsResult) {
  // Wait for the page to be painted to prevent flakiness when screenshotting.
  WaitForPaint();

  auto* controller = GetLensSearchController();
  ASSERT_TRUE(controller);

  // Open Lens Overlay via Composebox button.
  controller->OpenLensOverlay(
      lens::LensOverlayInvocationSource::kContextualTasksComposebox);

  // Wait for the screenshot to be captured and overlay to be shown.
  WaitForOverlayToOpen(controller);
  ASSERT_TRUE(controller->IsShowingUI());

  // Issue a text query from composebox.
  controller->IssueTextSearchRequest(
      lens::LensOverlayInvocationSource::kContextualTasksComposebox,
      "test query", /*additional_query_parameters=*/{},
      omnibox::AutocompleteMatchType::kSearchWhatYouTyped,
      /*is_zero_prefix_suggestion=*/false,
      /*suppress_contextualization=*/false);

  // Wait for the side panel to open and the inner WebContents to be created.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetContextualTasksInnerWebContents() != nullptr; }));
  content::WebContents* inner_contents = GetContextualTasksInnerWebContents();

  // Wait for the first navigation to finish.
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !inner_contents->IsLoading(); }));
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksLensInteractionBrowserTest,
    OmniboxContextualSuggestionClosesSessionAndAllowsComposeboxOverlay) {
  WaitForPaint();

  auto* controller = GetLensSearchController();
  ASSERT_TRUE(controller);
  ASSERT_TRUE(controller->IsOff());

  // Issue a headless contextual text query via Omnibox contextual suggestion
  // (which starts a Lens session without showing the overlay).
  controller->IssueContextualSearchRequest(
      lens::LensOverlayInvocationSource::kOmniboxContextualSuggestion,
      GURL("https://www.google.com/search?q=test+query"),
      omnibox::AutocompleteMatchType::kSearchSuggest,
      /*is_zero_prefix_suggestion=*/true,
      /*grant_session_permission=*/true);
  EXPECT_FALSE(controller->IsOff());
  EXPECT_FALSE(controller->lens_overlay_controller()->IsOverlayShowing());

  // Wait for the side panel to open and the posted CloseLensSync task to reset
  // the controller back to kOff.
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return IsContextualTasksSidePanelOpen(); }));
  ASSERT_TRUE(base::test::RunUntil([&]() { return controller->IsOff(); }));

  // Clicking the Lens icon in the Contextual Tasks composebox should now
  // open the Lens Overlay.
  controller->OpenLensOverlay(
      lens::LensOverlayInvocationSource::kContextualTasksComposebox);
  WaitForOverlayToOpen(controller);
  EXPECT_TRUE(controller->IsShowingUI());
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksLensInteractionBrowserTest,
    OmniboxContextualSuggestionRecordsInvocationResultedInSearch) {
  base::HistogramTester histogram_tester;
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;
  WaitForPaint();

  auto* controller = GetLensSearchController();
  ASSERT_TRUE(controller);
  ASSERT_TRUE(controller->IsOff());

  // Issue a headless contextual text query via Omnibox contextual suggestion.
  controller->IssueContextualSearchRequest(
      lens::LensOverlayInvocationSource::kOmniboxContextualSuggestion,
      GURL("https://www.google.com/search?q=test+query"),
      omnibox::AutocompleteMatchType::kSearchSuggest,
      /*is_zero_prefix_suggestion=*/true,
      /*grant_session_permission=*/true);

  // Wait for the side panel to open and the posted CloseLensSync task to end
  // the Lens session and record end-of-session metrics.
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return IsContextualTasksSidePanelOpen(); }));
  ASSERT_TRUE(base::test::RunUntil([&]() { return controller->IsOff(); }));

  histogram_tester.ExpectUniqueSample(
      "Lens.Overlay.Dismissed",
      lens::LensOverlayDismissalSource::kContextualTasksQuerySubmitted, 1);
  histogram_tester.ExpectUniqueSample("Lens.Overlay.InvocationResultedInSearch",
                                      true, 1);
  histogram_tester.ExpectUniqueSample(
      "Lens.Overlay.ByInvocationSource.OmniboxContextualSuggestion."
      "InvocationResultedInSearch",
      true, 1);
  histogram_tester.ExpectTotalCount("Lens.Overlay.TimeToFirstInteraction", 0);

  auto entries = test_ukm_recorder.GetEntriesByName(
      ukm::builders::Lens_Overlay_SessionEnd::kEntryName);
  ASSERT_EQ(1u, entries.size());
  test_ukm_recorder.ExpectEntryMetric(
      entries[0], ukm::builders::Lens_Overlay_SessionEnd::kInvocationSourceName,
      static_cast<int64_t>(
          lens::LensOverlayInvocationSource::kOmniboxContextualSuggestion));
  test_ukm_recorder.ExpectEntryMetric(
      entries[0],
      ukm::builders::Lens_Overlay_SessionEnd::kInvocationResultedInSearchName,
      true);
}

#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_SubsequentRegionSelectionLoadsNewResult \
  DISABLED_SubsequentRegionSelectionLoadsNewResult
#else
#define MAYBE_SubsequentRegionSelectionLoadsNewResult \
  SubsequentRegionSelectionLoadsNewResult
#endif
IN_PROC_BROWSER_TEST_F(ContextualTasksLensInteractionBrowserTest,
                       MAYBE_SubsequentRegionSelectionLoadsNewResult) {
  // Wait for the page to be painted to prevent flakiness when screenshotting.
  WaitForPaint();

  auto* controller = GetLensSearchController();

  ASSERT_TRUE(controller);

  // Open Lens Overlay via App Menu.
  controller->OpenLensOverlay(lens::LensOverlayInvocationSource::kAppMenu);

  // Wait for the screenshot to be captured and overlay to be shown.
  WaitForOverlayToOpen(controller);
  ASSERT_TRUE(controller->IsShowingUI());

  // Simulate a region selection which calls IssueLensRegionRequest.
  auto region = lens::mojom::CenterRotatedBox::New();
  region->box = gfx::RectF(0.5, 0.5, 0.1, 0.1);
  region->coordinate_type =
      lens::mojom::CenterRotatedBox_CoordinateType::kNormalized;
  controller->lens_overlay_controller()->IssueLensRegionRequestForTesting(
      region->Clone(), /*is_click=*/false);

  // Wait for the side panel to open and the inner WebContents to be created.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetContextualTasksInnerWebContents() != nullptr; }));
  content::WebContents* inner_contents = GetContextualTasksInnerWebContents();

  // Wait for the first navigation to finish (it will abort because
  // www.google.com is not resolvable in the test environment).
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !inner_contents->IsLoading(); }));

  // Create a navigation observer for the second region request
  content::TestNavigationObserver second_search_observer(inner_contents);

  // Issue the second region request
  controller->lens_overlay_controller()->IssueLensRegionRequestForTesting(
      region->Clone(), /*is_click=*/false);

  // Wait for the URL to update to reflect the second request
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return inner_contents->GetLastCommittedURL().spec().find("q=1") !=
           std::string::npos;
  }));
}

class ContextualTasksLensInteractionWebUiComposeboxBrowserTest
    : public ContextualTasksLensInteractionBrowserTest {
 protected:
  std::vector<base::test::FeatureRef> GetAdditionalDisabledFeatures() override {
    // Disable rearchitecture flags to exercise the WebUI
    // <contextual-tasks-composebox> path directly.
    return {contextual_tasks::kContextualTasksRearchitecture,
            contextual_tasks::kContextualTasksSidePanelRearchitecture};
  }
};

// This test turns off the rearchitecture flags, so the Contextual Tasks WebUI
// runs its legacy composebox app. On Linux ASan that page takes 12-35 seconds
// to load and the test takes 40-90 seconds, so it hits the 90 second test
// launcher timeout.
#if BUILDFLAG(IS_LINUX) && defined(ADDRESS_SANITIZER)
#define MAYBE_SubsequentRegionSelectionFromComposeboxAddsVisualSelection \
  DISABLED_SubsequentRegionSelectionFromComposeboxAddsVisualSelection
#else
#define MAYBE_SubsequentRegionSelectionFromComposeboxAddsVisualSelection \
  SubsequentRegionSelectionFromComposeboxAddsVisualSelection
#endif
IN_PROC_BROWSER_TEST_F(
    ContextualTasksLensInteractionWebUiComposeboxBrowserTest,
    MAYBE_SubsequentRegionSelectionFromComposeboxAddsVisualSelection) {
  // Wait for the page to be painted to prevent flakiness when screenshotting.
  WaitForPaint();

  auto* controller = GetLensSearchController();
  ASSERT_TRUE(controller);

  // Open Lens Overlay via App Menu.
  controller->OpenLensOverlay(lens::LensOverlayInvocationSource::kAppMenu);

  // Wait for the screenshot to be captured and overlay to be shown.
  WaitForOverlayToOpen(controller);
  ASSERT_TRUE(controller->IsShowingUI());

  // Simulate a region selection which calls IssueLensRegionRequest.
  auto region = lens::mojom::CenterRotatedBox::New();
  region->box = gfx::RectF(0.5, 0.5, 0.1, 0.1);
  region->coordinate_type =
      lens::mojom::CenterRotatedBox_CoordinateType::kNormalized;
  controller->lens_overlay_controller()->IssueLensRegionRequestForTesting(
      region->Clone(), /*is_click=*/false);

  // Wait for the side panel to open and the inner WebContents to be created.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetContextualTasksInnerWebContents() != nullptr; }));
  content::WebContents* inner_contents = GetContextualTasksInnerWebContents();

  // Wait for the first navigation to finish (it will abort because
  // www.google.com is not resolvable in the test environment).
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !inner_contents->IsLoading(); }));

  // Simulate a click on the Lens icon in the composebox by calling
  // onLensClick_() directly.
  content::WebContents* panel_contents = GetContextualTasksWebContents();
  EXPECT_TRUE(content::ExecJs(
      panel_contents,
      "document.querySelector('contextual-tasks-app').shadowRoot."
      "querySelector('contextual-tasks-composebox').shadowRoot."
      "querySelector('#composebox').onLensClick_()"));

  // Wait for the invocation source to be updated to ContextualTasksComposebox.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return controller->invocation_source() ==
           lens::LensOverlayInvocationSource::kContextualTasksComposebox;
  }));

  // Issue the second region request
  controller->lens_overlay_controller()->IssueLensRegionRequestForTesting(
      region->Clone(), /*is_click=*/false);

  // Wait for the visual selection to be added to the composebox.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(
               panel_contents,
               "document.querySelector('contextual-tasks-app').shadowRoot."
               "querySelector('contextual-tasks-composebox').shadowRoot."
               "querySelector('#composebox').hasFiles()")
        .ExtractBool();
  }));

  // Verify that the inner contents did not navigate again. It should be the
  // same state as before the second region selection.
  EXPECT_FALSE(inner_contents->IsLoading());
  // The invocation source should remain ContextualTasksComposebox.
  EXPECT_EQ(controller->invocation_source(),
            lens::LensOverlayInvocationSource::kContextualTasksComposebox);
}

IN_PROC_BROWSER_TEST_F(ContextualTasksLensInteractionBrowserTest,
                       OverlayClosesOnNavigation) {
  // Wait for the page to be painted to prevent flakiness when screenshotting.
  WaitForPaint();

  auto* controller = GetLensSearchController();
  ASSERT_TRUE(controller);

  // Open Lens Overlay via App Menu.
  controller->OpenLensOverlay(lens::LensOverlayInvocationSource::kAppMenu);

  // Wait for the screenshot to be captured and overlay to be shown.
  WaitForOverlayToOpen(controller);
  ASSERT_TRUE(controller->IsShowingUI());

  // Simulate a region selection which calls IssueLensRegionRequest.
  auto region = lens::mojom::CenterRotatedBox::New();
  region->box = gfx::RectF(0.5, 0.5, 0.1, 0.1);
  region->coordinate_type =
      lens::mojom::CenterRotatedBox_CoordinateType::kNormalized;
  controller->lens_overlay_controller()->IssueLensRegionRequestForTesting(
      std::move(region), /*is_click=*/false);

  // This should trigger the logic to capture the region, but the overlay should
  // remain open. It should also open the side panel.
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return IsContextualTasksSidePanelOpen(); }));
  ASSERT_TRUE(controller->IsShowingUI());

  // Navigate to a new URL.
  const GURL new_url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), new_url));

  // Verify Overlay state is kOff.
  auto* overlay_controller = controller->lens_overlay_controller();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return overlay_controller->state() == LensOverlayController::State::kOff;
  }));
  ASSERT_FALSE(controller->IsShowingUI());
}

IN_PROC_BROWSER_TEST_F(ContextualTasksLensInteractionBrowserTest,
                       ProtectedPageTriggersErrorPage) {
  base::HistogramTester histogram_tester;
  // Wait for the page to be painted to prevent flakiness when screenshotting.
  WaitForPaint();

  auto* controller =
      static_cast<LensSearchControllerHelper*>(GetLensSearchController());
  ASSERT_TRUE(controller);
  controller->SetContextEligibility(false);

  // Open Lens Overlay via App Menu.
  controller->OpenLensOverlay(lens::LensOverlayInvocationSource::kAppMenu);

  // Wait for the screenshot to be captured and overlay to be shown.
  WaitForOverlayToOpen(controller);
  ASSERT_TRUE(controller->IsShowingUI());

  // Simulate a region selection which calls IssueLensRegionRequest.
  auto region = lens::mojom::CenterRotatedBox::New();
  region->box = gfx::RectF(0.5, 0.5, 0.1, 0.1);
  region->coordinate_type =
      lens::mojom::CenterRotatedBox_CoordinateType::kNormalized;
  controller->lens_overlay_controller()->IssueLensRegionRequestForTesting(
      std::move(region), /*is_click=*/false);

  // This should trigger the logic to capture the region, but the overlay should
  // remain open. It should also open the side panel.
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return IsContextualTasksSidePanelOpen(); }));

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return IsContextualTasksErrorPageOpen(); }));
  ASSERT_TRUE(controller->IsShowingUI());
  histogram_tester.ExpectUniqueSample(
      "ContextualSearch.ErrorPageShown.Lens",
      contextual_search::ContextualSearchErrorPage::kPageContextNotEligible, 1);
}

IN_PROC_BROWSER_TEST_F(ContextualTasksLensInteractionBrowserTest,
                       NonProtectedPageDoesNotTriggerErrorPage) {
  base::HistogramTester histogram_tester;
  // Wait for the page to be painted to prevent flakiness when screenshotting.
  WaitForPaint();

  auto* controller =
      static_cast<LensSearchControllerHelper*>(GetLensSearchController());
  ASSERT_TRUE(controller);
  controller->SetContextEligibility(true);

  // Open Lens Overlay via App Menu.
  controller->OpenLensOverlay(lens::LensOverlayInvocationSource::kAppMenu);

  // Wait for the screenshot to be captured and overlay to be shown.
  WaitForOverlayToOpen(controller);
  ASSERT_TRUE(controller->IsShowingUI());

  // Simulate a region selection which calls IssueLensRegionRequest.
  auto region = lens::mojom::CenterRotatedBox::New();
  region->box = gfx::RectF(0.5, 0.5, 0.1, 0.1);
  region->coordinate_type =
      lens::mojom::CenterRotatedBox_CoordinateType::kNormalized;
  controller->lens_overlay_controller()->IssueLensRegionRequestForTesting(
      std::move(region), /*is_click=*/false);

  // This should trigger the logic to capture the region, but the overlay should
  // remain open. It should also open the side panel.
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return IsContextualTasksSidePanelOpen(); }));
  // The error page should not be open.
  EXPECT_FALSE(IsContextualTasksErrorPageOpen());
  ASSERT_TRUE(controller->IsShowingUI());
  histogram_tester.ExpectTotalCount("ContextualSearch.ErrorPageShown.Lens", 0);
}

IN_PROC_BROWSER_TEST_F(ContextualTasksLensInteractionBrowserTestBase,
                       UpdatePageContextDoesNotCrashWhenQueryControllerIsOff) {
  WaitForPaint();

  auto* controller = GetLensSearchController();
  ASSERT_TRUE(controller);

  controller->OpenLensOverlay(
      lens::LensOverlayInvocationSource::kContextualTasksComposebox);

  WaitForOverlayToOpen(controller);

  EXPECT_TRUE(controller->lens_overlay_query_controller()->IsOff());

  base::RunLoop run_loop;
  controller->lens_search_contextualization_controller()
      ->TryUpdatePageContextualization(run_loop.QuitClosure());
  run_loop.Run();
}

class OmniboxContextualSuggestionPrivacyNoticeBypassBrowserTest
    : public ContextualTasksLensInteractionBrowserTestBase {
 public:
  void SetUp() override {
    ASSERT_TRUE(embedded_test_server()->InitializeAndListen());
    feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/{{contextual_tasks::kContextualTasksContext, {}},
                              {lens::features::kLensOverlay, {}},
                              {lens::features::kLensOverlayContextualSearchbox,
                               {}},
                              {omnibox::kWebUIOmniboxAskGAboutThisPage,
                               {{"Omnibox_AskGBypassPrivacyNotice", "true"}}}},
        /*disabled_features=*/{});
    InProcessBrowserTest::SetUp();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    OmniboxContextualSuggestionPrivacyNoticeBypassBrowserTest,
    IssueContextualSearchRequest_GrantsSessionPermission) {
  // Ensure user has not permanently granted Lens permissions in prefs.
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      lens::prefs::kLensSharingPageScreenshotEnabled, false);
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      lens::prefs::kLensSharingPageContentEnabled, false);

  auto* controller = GetLensSearchController();
  ASSERT_TRUE(controller);
  ASSERT_TRUE(controller->IsOff());

  // Issue a contextual search request via ChromeAutocompleteProviderClient.
  ChromeAutocompleteProviderClient client(
      browser()->GetProfile(),
      base::BindRepeating(&TabStripModel::GetActiveWebContents,
                          base::Unretained(browser()->tab_strip_model())));
  client.IssueContextualSearchRequest(
      GURL("https://www.google.com/search?q=Help+me+with+this+page"),
      omnibox::AutocompleteMatchType::kSearchSuggest,
      /*is_zero_prefix_suggestion=*/true);

  EXPECT_FALSE(controller->IsOff());
  ASSERT_TRUE(controller->lens_overlay_query_controller());
  EXPECT_TRUE(
      controller->lens_overlay_query_controller()->HasPermissionForSession());
}

IN_PROC_BROWSER_TEST_F(
    OmniboxContextualSuggestionPrivacyNoticeBypassBrowserTest,
    IssueContextualSearchRequest_WithoutBypass_DoesNotGrantSessionPermission) {
  // Ensure user has not permanently granted Lens permissions in prefs.
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      lens::prefs::kLensSharingPageScreenshotEnabled, false);
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      lens::prefs::kLensSharingPageContentEnabled, false);

  auto* controller = GetLensSearchController();
  ASSERT_TRUE(controller);
  ASSERT_TRUE(controller->IsOff());

  // Issue a contextual search request without session permissions.
  controller->IssueContextualSearchRequest(
      lens::LensOverlayInvocationSource::kOmniboxContextualSuggestion,
      GURL("https://www.google.com/search?q=Help+me+with+this+page"),
      omnibox::AutocompleteMatchType::kSearchSuggest,
      /*is_zero_prefix_suggestion=*/true,
      /*grant_session_permission=*/false);

  EXPECT_FALSE(controller->IsOff());
  ASSERT_TRUE(controller->lens_overlay_query_controller());
  EXPECT_FALSE(
      controller->lens_overlay_query_controller()->HasPermissionForSession());
}

class LensSearchControllerStartZeroStateSessionTest
    : public InProcessBrowserTest {
 public:
  LensSearchControllerStartZeroStateSessionTest() {
    feature_list_.InitAndDisableFeature(omnibox::kAimServerEligibilityEnabled);
  }

  void SetUpInProcessBrowserTestFixture() override {
    InProcessBrowserTest::SetUpInProcessBrowserTestFixture();
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(base::BindRepeating(
                &LensSearchControllerStartZeroStateSessionTest::
                    OnWillCreateBrowserContextServices,
                base::Unretained(this)));
  }

  void OnWillCreateBrowserContextServices(content::BrowserContext* context) {
    AimEligibilityServiceFactory::GetInstance()->SetTestingFactory(
        context,
        base::BindOnce(&BuildMockAimServiceEligibilityServiceInstance));
  }

  bool IsContextualTasksSidePanelOpen() {
    auto* controller = contextual_tasks::ContextualTasksPanelController::From(
        browser()->GetActiveTabInterface()->GetBrowserWindowInterface());
    return controller && controller->IsPanelOpenForContextualTask();
  }

  LensSearchController* GetLensSearchController() {
    return LensSearchController::From(browser()->GetActiveTabInterface());
  }

  // Lens overlay takes a screenshot of the tab. In order to take a screenshot
  // the tab must not be about:blank and must be painted.
  void WaitForPaint() {
    ASSERT_TRUE(embedded_test_server()->Start());
    const GURL url = embedded_test_server()->GetURL(kDocumentWithNamedElement);
    lens::WaitForPaint(browser(), url);
  }

 private:
  base::CallbackListSubscription create_services_subscription_;
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(LensSearchControllerStartZeroStateSessionTest,
                       CreatesSessionHandleWhenNoneExists) {
  ASSERT_TRUE(browser()->tab_strip_model()->GetActiveWebContents());
  auto* controller = GetLensSearchController();
  ASSERT_TRUE(controller);

  controller->StartZeroStateSessionInSidePanel(
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_OMNIBOX_ACTION,
      lens::LensOverlayInvocationSource::kOmniboxPageAction,
      LensSearchController::ZeroStateSidePanelOptions{});

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return IsContextualTasksSidePanelOpen(); }));

  auto* panel_controller =
      contextual_tasks::ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(panel_controller);
  auto* session_handle =
      panel_controller->GetContextualSearchSessionHandleForPanel();
  ASSERT_TRUE(session_handle);
  EXPECT_EQ(session_handle->invocation_source(),
            lens::LensOverlayInvocationSource::kOmniboxPageAction);
  // ContextualSearchSessionHandle::CreateContextToken() contains a strict
  // CHECK(policy_checked_). Verifying this call succeeds confirms policy was
  // checked.
  EXPECT_FALSE(session_handle->CreateContextToken().is_empty());

  content::WebContents* side_panel_contents =
      panel_controller->GetActiveWebContents();
  ASSERT_TRUE(side_panel_contents);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return side_panel_contents->ContainsOrIsFocusedWebContents(); }));
}

IN_PROC_BROWSER_TEST_F(LensSearchControllerStartZeroStateSessionTest,
                       ReusesExistingSessionHandle) {
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(web_contents);

  auto* contextual_search_service =
      ContextualSearchServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(contextual_search_service);
  auto existing_session = contextual_search_service->CreateSession(
      contextual_tasks::CreateQueryControllerConfigParams(),
      contextual_search::ContextualSearchSource::kLens,
      lens::LensOverlayInvocationSource::kAppMenu);
  auto* raw_existing_session = existing_session.get();

  auto* tab_helper =
      ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
          web_contents);
  tab_helper->SetTaskSession(std::nullopt, std::move(existing_session),
                             nullptr);

  auto* controller = GetLensSearchController();
  ASSERT_TRUE(controller);

  controller->StartZeroStateSessionInSidePanel(
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_OMNIBOX_ACTION,
      lens::LensOverlayInvocationSource::kAppMenu,
      LensSearchController::ZeroStateSidePanelOptions{});

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return IsContextualTasksSidePanelOpen(); }));

  auto* panel_controller =
      contextual_tasks::ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(panel_controller);
  EXPECT_EQ(panel_controller->GetContextualSearchSessionHandleForPanel(),
            raw_existing_session);
}

IN_PROC_BROWSER_TEST_F(LensSearchControllerStartZeroStateSessionTest,
                       OpensLensOverlayWhenRequested) {
  WaitForPaint();
  ASSERT_TRUE(browser()->tab_strip_model()->GetActiveWebContents());
  auto* controller = GetLensSearchController();
  ASSERT_TRUE(controller);
  ASSERT_TRUE(controller->IsOff());

  controller->StartZeroStateSessionInSidePanel(
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_OMNIBOX_ACTION,
      lens::LensOverlayInvocationSource::kOmniboxPageAction,
      LensSearchController::ZeroStateSidePanelOptions{
          .open_lens_overlay = true,
      });

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return IsContextualTasksSidePanelOpen(); }));
  EXPECT_FALSE(controller->IsOff());
}

IN_PROC_BROWSER_TEST_F(LensSearchControllerStartZeroStateSessionTest,
                       ExecAskGoogleAboutThisPageOpensSidePanel) {
  base::HistogramTester histogram_tester;
  ASSERT_TRUE(browser()->tab_strip_model()->GetActiveWebContents());
  chrome::ExecAskGoogleAboutThisPage(
      browser()->GetActiveTabInterface()->GetBrowserWindowInterface(),
      lens::LensOverlayInvocationSource::kContentAreaContextMenuPageAskGoogle,
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_PAGE_CONTEXT_MENU_ASK_GOOGLE,
      /*upload_active_tab_context=*/true);

  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.AskGoogle.Invoked",
      lens::LensOverlayInvocationSource::kContentAreaContextMenuPageAskGoogle,
      1);

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return IsContextualTasksSidePanelOpen(); }));

  auto* panel_controller =
      contextual_tasks::ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(panel_controller);
  EXPECT_EQ(panel_controller->GetActiveEntrySource(),
            contextual_tasks::ContextualTasksPanelController::EntrySource::
                kAskGoogle);
  auto* session_handle =
      panel_controller->GetContextualSearchSessionHandleForPanel();
  ASSERT_TRUE(session_handle);
  EXPECT_EQ(
      session_handle->invocation_source(),
      lens::LensOverlayInvocationSource::kContentAreaContextMenuPageAskGoogle);

  auto* ui_service =
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  ASSERT_TRUE(ui_service);
  std::optional<contextual_tasks::ContextualTask> task =
      panel_controller->GetCurrentTask();
  ASSERT_TRUE(task.has_value());
  EXPECT_EQ(ui_service->GetInitialEntryPointForTask(task->GetTaskId()),
            omnibox::ChromeAimEntryPoint::
                DESKTOP_CHROME_PAGE_CONTEXT_MENU_ASK_GOOGLE);
}

IN_PROC_BROWSER_TEST_F(LensSearchControllerStartZeroStateSessionTest,
                       ExecAskGoogleAboutThisPageFromAppMenuOpensSidePanel) {
  base::HistogramTester histogram_tester;
  ASSERT_TRUE(browser()->tab_strip_model()->GetActiveWebContents());
  chrome::ExecAskGoogleAboutThisPage(
      browser()->GetActiveTabInterface()->GetBrowserWindowInterface(),
      lens::LensOverlayInvocationSource::kAppMenuAskGoogle,
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_APP_MENU_ASK_GOOGLE,
      /*upload_active_tab_context=*/true);

  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.AskGoogle.Invoked",
      lens::LensOverlayInvocationSource::kAppMenuAskGoogle, 1);

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return IsContextualTasksSidePanelOpen(); }));

  auto* panel_controller =
      contextual_tasks::ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(panel_controller);
  EXPECT_EQ(panel_controller->GetActiveEntrySource(),
            contextual_tasks::ContextualTasksPanelController::EntrySource::
                kAskGoogle);
  auto* session_handle =
      panel_controller->GetContextualSearchSessionHandleForPanel();
  ASSERT_TRUE(session_handle);
  EXPECT_EQ(session_handle->invocation_source(),
            lens::LensOverlayInvocationSource::kAppMenuAskGoogle);

  auto* ui_service =
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  ASSERT_TRUE(ui_service);
  std::optional<contextual_tasks::ContextualTask> task =
      panel_controller->GetCurrentTask();
  ASSERT_TRUE(task.has_value());
  EXPECT_EQ(ui_service->GetInitialEntryPointForTask(task->GetTaskId()),
            omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_APP_MENU_ASK_GOOGLE);
}

IN_PROC_BROWSER_TEST_F(LensSearchControllerStartZeroStateSessionTest,
                       IssueContextualSearchRequestPermittedSources) {
  ASSERT_TRUE(browser()->tab_strip_model()->GetActiveWebContents());
  auto* controller = GetLensSearchController();
  ASSERT_TRUE(controller);

  // Verifies that calling IssueContextualSearchRequest with contextual /
  // omnibox entry points succeeds.
  controller->IssueContextualSearchRequest(
      lens::LensOverlayInvocationSource::kContentAreaContextMenuPage,
      GURL("https://www.google.com/search?q=test"),
      omnibox::AutocompleteMatchType::kSearchWhatYouTyped,
      /*is_zero_prefix_suggestion=*/false,
      /*grant_session_permission=*/false);

  controller->IssueContextualSearchRequest(
      lens::LensOverlayInvocationSource::kOmniboxPageAction,
      GURL("https://www.google.com/search?q=test2"),
      omnibox::AutocompleteMatchType::kSearchWhatYouTyped,
      /*is_zero_prefix_suggestion=*/false,
      /*grant_session_permission=*/false);

  controller->IssueContextualSearchRequest(
      lens::LensOverlayInvocationSource::kAppMenu,
      GURL("https://www.google.com/search?q=test3"),
      omnibox::AutocompleteMatchType::kSearchWhatYouTyped,
      /*is_zero_prefix_suggestion=*/false,
      /*grant_session_permission=*/false);

  controller->IssueContextualSearchRequest(
      lens::LensOverlayInvocationSource::kHomeworkActionChip,
      GURL("https://www.google.com/search?q=test5"),
      omnibox::AutocompleteMatchType::kSearchWhatYouTyped,
      /*is_zero_prefix_suggestion=*/false,
      /*grant_session_permission=*/false);
}

class LensSearchControllerUpdatedEntryPointsTest
    : public LensSearchControllerStartZeroStateSessionTest {
 public:
  LensSearchControllerUpdatedEntryPointsTest() {
    feature_list_.InitAndEnableFeature(
        contextual_tasks::kContextualTasksUpdatedEntryPoints);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(LensSearchControllerUpdatedEntryPointsTest,
                       HomeworkActionChipOpensSidePanel) {
  ASSERT_TRUE(browser()->tab_strip_model()->GetActiveWebContents());
  LensOverlayHomeworkPageActionController::From(
      *browser()->GetActiveTabInterface())
      ->HandlePageActionEvent(/*is_from_keyboard=*/false);

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return IsContextualTasksSidePanelOpen(); }));

  auto* panel_controller =
      contextual_tasks::ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(panel_controller);
  auto* session_handle =
      panel_controller->GetContextualSearchSessionHandleForPanel();
  ASSERT_TRUE(session_handle);
  EXPECT_EQ(session_handle->invocation_source(),
            lens::LensOverlayInvocationSource::kHomeworkActionChip);

  auto* ui_service =
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  ASSERT_TRUE(ui_service);
  std::optional<contextual_tasks::ContextualTask> task =
      panel_controller->GetCurrentTask();
  ASSERT_TRUE(task.has_value());
  EXPECT_EQ(ui_service->GetInitialEntryPointForTask(task->GetTaskId()),
            omnibox::ChromeAimEntryPoint::
                DESKTOP_CHROME_CHROMNIENT_HOMEWORK_ACTION_CHIP);
}

class LensSearchControllerSideDoorTest
    : public LensSearchControllerStartZeroStateSessionTest {
 public:
  LensSearchControllerSideDoorTest() {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{lens::features::kLensOverlaySideDoor},
        /*disabled_features=*/{
            contextual_tasks::kContextualTasksUpdatedEntryPoints});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(LensSearchControllerSideDoorTest,
                       OverlayShowsAskAboutThisPageButtonAndHidesCsb) {
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      lens::prefs::kLensSharingPageScreenshotEnabled, true);
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      lens::prefs::kLensSharingPageContentEnabled, true);
  browser()->GetProfile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kEnabled));
  search_test_utils::WaitForTemplateURLServiceToLoad(
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile()));
  WaitForPaint();

  auto* search_controller = GetLensSearchController();
  ASSERT_TRUE(search_controller);
  auto* overlay_controller = search_controller->lens_overlay_controller();
  ASSERT_TRUE(overlay_controller);

  // With ContextualTasksUpdatedEntryPoints disabled, ExecLensOverlay passes
  // should_show_csb=true; LensOverlaySideDoor should still hide the CSB and
  // show the button.
  chrome::ExecLensOverlay(browser());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return overlay_controller->state() ==
           LensOverlayController::State::kOverlay;
  }));

  EXPECT_TRUE(search_controller->should_show_csb());
  EXPECT_TRUE(overlay_controller->ShouldShowAskAboutThisPageButton());

  auto* web_contents =
      overlay_controller->GetOverlayWebViewForTesting()->GetWebContents();
  content::WaitForLoadStop(web_contents);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(
               web_contents,
               "!!document.querySelector('lens-overlay-app')"
               "?.shadowRoot?.querySelector('#askAboutThisPageButton')"
               "?.getBoundingClientRect().width")
        .ExtractBool();
  }));
  EXPECT_EQ(
      "Ask about this page",
      content::EvalJs(web_contents,
                      "document.querySelector('lens-overlay-app')"
                      ".shadowRoot.querySelector('#askAboutThisPageButton')"
                      ".textContent.trim()"));
  const content::EvalJsResult rects_result = content::EvalJs(
      web_contents,
      "(() => {"
      "  const app = document.querySelector('lens-overlay-app');"
      "  const askBtn = app.shadowRoot"
      "      .querySelector('#askAboutThisPageButton');"
      "  const searchbox = app.shadowRoot.querySelector('#searchboxContainer');"
      "  const moreOptions = app.shadowRoot.querySelector('#moreOptions');"
      "  const moreBtn = app.shadowRoot.querySelector('#moreOptionsButton');"
      "  const closeBtn = app.shadowRoot.querySelector('#closeButton');"
      "  const askRect = askBtn.getBoundingClientRect();"
      "  const moreRect = moreBtn.getBoundingClientRect();"
      "  const closeRect = closeBtn.getBoundingClientRect();"
      "  return {"
      "    csbEnabled: app.isLensOverlayContextualSearchboxEnabled,"
      "    csbHidden: getComputedStyle(searchbox).display === 'none',"
      "    askWidth: askBtn.offsetWidth, askHeight: askBtn.offsetHeight,"
      "    askRight: askRect.right, moreLeft: moreRect.left,"
      "    moreRight: moreRect.right, closeLeft: closeRect.left,"
      "    closeWidth: closeBtn.offsetWidth,"
      "    closeHeight: closeBtn.offsetHeight,"
      "    moreOptionsVisible: getComputedStyle(moreOptions).display !== "
      "'none',"
      "  };"
      "})()");
  const base::DictValue& rects = rects_result.ExtractDict();
  EXPECT_FALSE(*rects.FindBool("csbEnabled"));
  EXPECT_TRUE(*rects.FindBool("csbHidden"));
  EXPECT_GT(*rects.FindDouble("askWidth"), *rects.FindDouble("closeWidth"));
  EXPECT_EQ(*rects.FindDouble("askHeight"), *rects.FindDouble("closeHeight"));
  EXPECT_LT(*rects.FindDouble("askRight"), *rects.FindDouble("moreLeft"));
  EXPECT_LT(*rects.FindDouble("moreRight"), *rects.FindDouble("closeLeft"));
  EXPECT_TRUE(*rects.FindBool("moreOptionsVisible"));

  // The "More options" button should be hidden in the preselection bubble since
  // it is displayed in the overlay instead.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    auto* preselection_widget =
        overlay_controller->get_preselection_widget_for_testing();
    return preselection_widget && preselection_widget->IsVisible();
  }));
  auto* preselection_bubble = static_cast<lens::LensPreselectionBubble*>(
      overlay_controller->get_preselection_widget_for_testing()
          ->widget_delegate());
  ASSERT_TRUE(preselection_bubble);
  EXPECT_EQ(preselection_bubble->more_info_button_for_testing(), nullptr);
}

IN_PROC_BROWSER_TEST_F(
    LensSearchControllerSideDoorTest,
    OverlayAskAboutThisPageButtonClosesOverlayAndOpensSidePanel) {
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      lens::prefs::kLensSharingPageScreenshotEnabled, true);
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      lens::prefs::kLensSharingPageContentEnabled, true);
  browser()->GetProfile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kEnabled));
  search_test_utils::WaitForTemplateURLServiceToLoad(
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile()));
  WaitForPaint();

  auto* search_controller = GetLensSearchController();
  ASSERT_TRUE(search_controller);
  auto* overlay_controller = search_controller->lens_overlay_controller();
  ASSERT_TRUE(overlay_controller);

  chrome::ExecLensOverlay(browser());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return overlay_controller->state() ==
           LensOverlayController::State::kOverlay;
  }));

  auto* web_contents =
      overlay_controller->GetOverlayWebViewForTesting()->GetWebContents();
  content::WaitForLoadStop(web_contents);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(
               web_contents,
               "!!document.querySelector('lens-overlay-app')"
               "?.shadowRoot?.querySelector('#askAboutThisPageButton')"
               "?.getBoundingClientRect().width")
        .ExtractBool();
  }));

  base::HistogramTester histogram_tester;
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  content::ExecuteScriptAsync(
      web_contents,
      "document.querySelector('lens-overlay-app')"
      ".shadowRoot.querySelector('#askAboutThisPageButton').click();");

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return IsContextualTasksSidePanelOpen(); }));
  EXPECT_TRUE(search_controller->IsOff());
  EXPECT_EQ(overlay_controller->state(), LensOverlayController::State::kOff);

  auto* panel_controller =
      contextual_tasks::ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(panel_controller);
  auto* session_handle =
      panel_controller->GetContextualSearchSessionHandleForPanel();
  ASSERT_TRUE(session_handle);
  EXPECT_EQ(session_handle->invocation_source(),
            lens::LensOverlayInvocationSource::kAppMenuAskGoogle);

  auto* ui_service =
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  ASSERT_TRUE(ui_service);
  std::optional<contextual_tasks::ContextualTask> task =
      panel_controller->GetCurrentTask();
  ASSERT_TRUE(task.has_value());
  EXPECT_EQ(ui_service->GetInitialEntryPointForTask(task->GetTaskId()),
            omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_APP_MENU_ASK_GOOGLE);

  histogram_tester.ExpectUniqueSample(
      "Lens.Overlay.Dismissed",
      lens::LensOverlayDismissalSource::kOverlayAskAboutThisPageButton, 1);
  histogram_tester.ExpectTotalCount("ContextualTasks.AskGoogle.Invoked", 0);
  const auto ukm_entries = ukm_recorder.GetEntriesByName(
      ukm::builders::Lens_Overlay_Overlay_UserAction::kEntryName);
  ASSERT_EQ(ukm_entries.size(), 1u);
  ukm_recorder.ExpectEntryMetric(
      ukm_entries[0],
      ukm::builders::Lens_Overlay_Overlay_UserAction::kUserActionName,
      static_cast<int64_t>(lens::mojom::UserAction::kAskAboutThisPage));

  // Verify reopening Lens Overlay from the side panel composebox works cleanly.
  search_controller->OpenLensOverlay(
      lens::LensOverlayInvocationSource::kContextualTasksComposebox);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return overlay_controller->state() ==
           LensOverlayController::State::kOverlay;
  }));
}

IN_PROC_BROWSER_TEST_F(
    LensSearchControllerSideDoorTest,
    OverlayAskAboutThisPageButtonFromContextMenuMapsEntryPoint) {
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      lens::prefs::kLensSharingPageScreenshotEnabled, true);
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      lens::prefs::kLensSharingPageContentEnabled, true);
  browser()->GetProfile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kEnabled));
  search_test_utils::WaitForTemplateURLServiceToLoad(
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile()));
  WaitForPaint();

  auto* search_controller = GetLensSearchController();
  ASSERT_TRUE(search_controller);
  auto* overlay_controller = search_controller->lens_overlay_controller();
  ASSERT_TRUE(overlay_controller);

  search_controller->OpenLensOverlay(
      lens::LensOverlayInvocationSource::kContentAreaContextMenuPage);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return overlay_controller->state() ==
           LensOverlayController::State::kOverlay;
  }));

  auto* web_contents =
      overlay_controller->GetOverlayWebViewForTesting()->GetWebContents();
  content::WaitForLoadStop(web_contents);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(
               web_contents,
               "!!document.querySelector('lens-overlay-app')"
               "?.shadowRoot?.querySelector('#askAboutThisPageButton')"
               "?.getBoundingClientRect().width")
        .ExtractBool();
  }));

  content::ExecuteScriptAsync(
      web_contents,
      "document.querySelector('lens-overlay-app')"
      ".shadowRoot.querySelector('#askAboutThisPageButton').click();");

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return IsContextualTasksSidePanelOpen(); }));
  EXPECT_TRUE(search_controller->IsOff());

  auto* panel_controller =
      contextual_tasks::ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(panel_controller);
  auto* session_handle =
      panel_controller->GetContextualSearchSessionHandleForPanel();
  ASSERT_TRUE(session_handle);
  EXPECT_EQ(
      session_handle->invocation_source(),
      lens::LensOverlayInvocationSource::kContentAreaContextMenuPageAskGoogle);

  auto* ui_service =
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  ASSERT_TRUE(ui_service);
  std::optional<contextual_tasks::ContextualTask> task =
      panel_controller->GetCurrentTask();
  ASSERT_TRUE(task.has_value());
  EXPECT_EQ(ui_service->GetInitialEntryPointForTask(task->GetTaskId()),
            omnibox::ChromeAimEntryPoint::
                DESKTOP_CHROME_PAGE_CONTEXT_MENU_ASK_GOOGLE);
}

IN_PROC_BROWSER_TEST_F(LensSearchControllerSideDoorTest,
                       DoesNotShowOrHideCsbForOtherInvocationSources) {
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      lens::prefs::kLensSharingPageScreenshotEnabled, true);
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      lens::prefs::kLensSharingPageContentEnabled, true);
  browser()->GetProfile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kEnabled));
  search_test_utils::WaitForTemplateURLServiceToLoad(
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile()));
  WaitForPaint();

  auto* search_controller = GetLensSearchController();
  ASSERT_TRUE(search_controller);
  auto* overlay_controller = search_controller->lens_overlay_controller();
  ASSERT_TRUE(overlay_controller);

  search_controller->OpenLensOverlay(
      lens::LensOverlayInvocationSource::kOmnibox);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return overlay_controller->state() ==
           LensOverlayController::State::kOverlay;
  }));

  EXPECT_FALSE(overlay_controller->ShouldShowAskAboutThisPageButton());
  auto* web_contents =
      overlay_controller->GetOverlayWebViewForTesting()->GetWebContents();
  content::WaitForLoadStop(web_contents);
  EXPECT_EQ(true, content::EvalJs(web_contents,
                                  "document.querySelector('lens-overlay-app')."
                                  "isLensOverlayContextualSearchboxEnabled"));
}

IN_PROC_BROWSER_TEST_F(LensSearchControllerUpdatedEntryPointsTest,
                       OverlayHidesAskAboutThisPageButtonWhenSideDoorDisabled) {
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      lens::prefs::kLensSharingPageScreenshotEnabled, true);
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      lens::prefs::kLensSharingPageContentEnabled, true);
  search_test_utils::WaitForTemplateURLServiceToLoad(
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile()));
  WaitForPaint();

  auto* search_controller = GetLensSearchController();
  ASSERT_TRUE(search_controller);
  auto* overlay_controller = search_controller->lens_overlay_controller();
  ASSERT_TRUE(overlay_controller);

  chrome::ExecLensOverlay(browser());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return overlay_controller->state() ==
           LensOverlayController::State::kOverlay;
  }));

  EXPECT_FALSE(overlay_controller->ShouldShowAskAboutThisPageButton());

  auto* web_contents =
      overlay_controller->GetOverlayWebViewForTesting()->GetWebContents();
  content::WaitForLoadStop(web_contents);
  EXPECT_EQ(
      true,
      content::EvalJs(
          web_contents,
          "(() => {"
          "  const app = document.querySelector('lens-overlay-app');"
          "  if (!app) return false;"
          "  const askBtn = "
          "app.shadowRoot.querySelector('#askAboutThisPageButton');"
          "  return !!askBtn && getComputedStyle(askBtn).display === 'none';"
          "})()"));
}

class LensSearchControllerRearchitectureZeroStateUploadTest
    : public LensSearchControllerStartZeroStateSessionTest {
 public:
  LensSearchControllerRearchitectureZeroStateUploadTest() {
    feature_list_.InitWithFeatures(
        {contextual_tasks::kContextualTasks,
         contextual_tasks::kContextualTasksRearchitecture,
         contextual_tasks::kContextualTasksSidePanelRearchitecture,
         contextual_tasks::kContextualTasksTabBasedSuggestions,
         contextual_tasks::kContextualTasksUpdatedEntryPoints,
         contextual_tasks::kContextualTasksForceEntryPointEligibility,
         omnibox::kWebUIOmniboxAskGAboutThisPage},
        {});
  }

  void SetUpOnMainThread() override {
    LensSearchControllerStartZeroStateSessionTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
    auto* aim_service = static_cast<MockAimEligibilityService*>(
        AimEligibilityServiceFactory::GetForProfile(browser()->GetProfile()));
    ASSERT_NE(aim_service, nullptr);
    ON_CALL(*aim_service, IsAimUrl(testing::_, testing::_))
        .WillByDefault([](const GURL& url,
                          std::optional<contextual_tasks::HostOverride>) {
          return url.host() == "www.google.com" || url.host() == "google.com";
        });
    ON_CALL(*aim_service, IsAimHost(testing::_, testing::_))
        .WillByDefault([](const GURL& url,
                          std::optional<contextual_tasks::HostOverride>) {
          return url.host() == "www.google.com" || url.host() == "google.com";
        });
    browser()->GetProfile()->GetPrefs()->SetBoolean(
        lens::prefs::kLensSharingPageScreenshotEnabled, true);
    browser()->GetProfile()->GetPrefs()->SetBoolean(
        lens::prefs::kLensSharingPageContentEnabled, true);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(LensSearchControllerRearchitectureZeroStateUploadTest,
                       ExecAskGoogleAboutThisPageUploadsActiveTabImmediately) {
  const GURL page_url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), page_url));
  content::WebContents* active_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_NE(active_contents, nullptr);
  const SessionID tab_session_id =
      sessions::SessionTabHelper::IdForTab(active_contents);

  chrome::ExecAskGoogleAboutThisPage(
      browser()->GetActiveTabInterface()->GetBrowserWindowInterface(),
      lens::LensOverlayInvocationSource::kContentAreaContextMenuPageAskGoogle,
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_PAGE_CONTEXT_MENU_ASK_GOOGLE,
      /*upload_active_tab_context=*/true);

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return IsContextualTasksSidePanelOpen(); }));

  auto* panel_controller =
      contextual_tasks::ContextualTasksPanelController::From(browser());
  ASSERT_NE(panel_controller, nullptr);
  contextual_search::ContextualSearchSessionHandle* session_handle =
      panel_controller->GetContextualSearchSessionHandleForPanel();
  ASSERT_NE(session_handle, nullptr);
  const auto& attached = session_handle->GetTabContextState().attached;
  ASSERT_EQ(attached.size(), 1u);
  EXPECT_EQ(attached[0].tab_id, tab_session_id);
  EXPECT_FALSE(attached[0].pending_delayed_upload);
}

IN_PROC_BROWSER_TEST_F(LensSearchControllerRearchitectureZeroStateUploadTest,
                       HomeworkActionChipKeepsActiveTabUploadDelayed) {
  const GURL page_url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), page_url));

  LensOverlayHomeworkPageActionController::From(
      *browser()->GetActiveTabInterface())
      ->HandlePageActionEvent(/*is_from_keyboard=*/false);

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return IsContextualTasksSidePanelOpen(); }));

  auto* panel_controller =
      contextual_tasks::ContextualTasksPanelController::From(browser());
  ASSERT_NE(panel_controller, nullptr);
  contextual_search::ContextualSearchSessionHandle* session_handle =
      panel_controller->GetContextualSearchSessionHandleForPanel();
  ASSERT_NE(session_handle, nullptr);
  for (const auto& tab_info : session_handle->GetTabContextState().attached) {
    EXPECT_TRUE(tab_info.pending_delayed_upload);
  }
}

IN_PROC_BROWSER_TEST_F(
    LensSearchControllerRearchitectureZeroStateUploadTest,
    StartZeroStateSessionInSidePanel_SkipsUploadForIneligibleUrlAndDisabledSharing) {
  // Ineligible URL (`about:blank`) skips immediate active-tab upload.
  auto* controller = GetLensSearchController();
  ASSERT_NE(controller, nullptr);
  controller->StartZeroStateSessionInSidePanel(
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_OMNIBOX_ACTION,
      lens::LensOverlayInvocationSource::kOmniboxPageAction,
      LensSearchController::ZeroStateSidePanelOptions{
          .upload_active_tab_context_immediately = true,
      });

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return IsContextualTasksSidePanelOpen(); }));

  auto* panel_controller =
      contextual_tasks::ContextualTasksPanelController::From(browser());
  ASSERT_NE(panel_controller, nullptr);
  contextual_search::ContextualSearchSessionHandle* session_handle =
      panel_controller->GetContextualSearchSessionHandleForPanel();
  ASSERT_NE(session_handle, nullptr);
  for (const auto& tab_info : session_handle->GetTabContextState().attached) {
    EXPECT_TRUE(tab_info.pending_delayed_upload);
  }

  // Disabled search content sharing pref skips immediate active-tab upload on
  // an otherwise eligible URL.
  const GURL page_url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), page_url));
  browser()->GetProfile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kDisabled));

  controller->StartZeroStateSessionInSidePanel(
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_OMNIBOX_ACTION,
      lens::LensOverlayInvocationSource::kOmniboxPageAction,
      LensSearchController::ZeroStateSidePanelOptions{
          .upload_active_tab_context_immediately = true,
      });

  session_handle = panel_controller->GetContextualSearchSessionHandleForPanel();
  ASSERT_NE(session_handle, nullptr);
  for (const auto& tab_info : session_handle->GetTabContextState().attached) {
    EXPECT_TRUE(tab_info.pending_delayed_upload);
  }
}

IN_PROC_BROWSER_TEST_F(
    LensSearchControllerRearchitectureZeroStateUploadTest,
    StartZeroStateSessionInSidePanel_AlreadyOpenPanelResetsAndUploads) {
  const GURL page_url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), page_url));
  tabs::TabInterface* active_tab = browser()->GetActiveTabInterface();
  const SessionID tab_session_id =
      sessions::SessionTabHelper::IdForTab(active_tab->GetContents());

  auto* ui_service =
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  ASSERT_NE(ui_service, nullptr);
  ui_service->StartTaskUiInSidePanel(
      browser(), active_tab,
      GURL("https://www.google.com/search?udm=50&mtid=thread_1&mstk=turn_1"),
      nullptr);

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return IsContextualTasksSidePanelOpen(); }));
  auto* panel_controller =
      contextual_tasks::ContextualTasksPanelController::From(browser());
  ASSERT_NE(panel_controller, nullptr);
  content::WebContents* panel_contents =
      panel_controller->GetActiveWebContents();
  ASSERT_NE(panel_contents, nullptr);
  content::WaitForLoadStopWithoutSuccessCheck(panel_contents);

  auto* helper =
      ContextualSearchWebContentsHelper::FromWebContents(panel_contents);
  ASSERT_NE(helper, nullptr);
  ASSERT_TRUE(helper->task_id().has_value());
  const base::Uuid old_task_id = *helper->task_id();

  auto* controller = GetLensSearchController();
  ASSERT_NE(controller, nullptr);
  controller->StartZeroStateSessionInSidePanel(
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_OMNIBOX_ACTION,
      lens::LensOverlayInvocationSource::kOmniboxPageAction,
      LensSearchController::ZeroStateSidePanelOptions{
          .upload_active_tab_context_immediately = true,
      });

  ASSERT_TRUE(helper->task_id().has_value());
  EXPECT_NE(*helper->task_id(), old_task_id);
  contextual_search::ContextualSearchSessionHandle* session_handle =
      panel_controller->GetContextualSearchSessionHandleForPanel();
  ASSERT_NE(session_handle, nullptr);
  const auto& attached = session_handle->GetTabContextState().attached;
  ASSERT_EQ(attached.size(), 1u);
  EXPECT_EQ(attached[0].tab_id, tab_session_id);
  EXPECT_FALSE(attached[0].pending_delayed_upload);
}

class LensSearchControllerRearchitectureZeroStateUploadNoSuggestionsTest
    : public LensSearchControllerRearchitectureZeroStateUploadTest {
 public:
  LensSearchControllerRearchitectureZeroStateUploadNoSuggestionsTest() {
    feature_list_.InitAndDisableFeature(
        contextual_tasks::kContextualTasksTabBasedSuggestions);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    LensSearchControllerRearchitectureZeroStateUploadNoSuggestionsTest,
    ExecAskGoogleAboutThisPageKeepsUploadDelayedWhenSuggestionsDisabled) {
  const GURL page_url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), page_url));

  chrome::ExecAskGoogleAboutThisPage(
      browser()->GetActiveTabInterface()->GetBrowserWindowInterface(),
      lens::LensOverlayInvocationSource::kContentAreaContextMenuPageAskGoogle,
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_PAGE_CONTEXT_MENU_ASK_GOOGLE,
      /*upload_active_tab_context=*/true);

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return IsContextualTasksSidePanelOpen(); }));

  auto* panel_controller =
      contextual_tasks::ContextualTasksPanelController::From(browser());
  ASSERT_NE(panel_controller, nullptr);
  contextual_search::ContextualSearchSessionHandle* session_handle =
      panel_controller->GetContextualSearchSessionHandleForPanel();
  ASSERT_NE(session_handle, nullptr);
  for (const auto& tab_info : session_handle->GetTabContextState().attached) {
    EXPECT_TRUE(tab_info.pending_delayed_upload);
  }
}

class LensSearchControllerAskGoogleOmniboxRoutingTest
    : public LensSearchControllerStartZeroStateSessionTest {
 public:
  LensSearchControllerAskGoogleOmniboxRoutingTest() {
    // Ask Google opens the omnibox only for profiles that get the AIM popup,
    // which requires fusebox eligibility. Use local eligibility since tests
    // get no server response. Bots disable the AIM popup by default.
    feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {{contextual_tasks::kContextualTasksUpdatedEntryPoints,
          {{"ContextualTasksContextMenuRouteAskGoogleToOmnibox", "true"}}},
         {omnibox::internal::kWebUIOmniboxAimPopup, {}}},
        /*disabled_features=*/{omnibox::kAimServerEligibilityEnabled});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(LensSearchControllerAskGoogleOmniboxRoutingTest,
                       ExecAskGoogleAboutThisPageOpensOmniboxComposebox) {
  ASSERT_TRUE(browser()->tab_strip_model()->GetActiveWebContents());
  chrome::ExecAskGoogleAboutThisPage(
      browser()->GetActiveTabInterface()->GetBrowserWindowInterface(),
      lens::LensOverlayInvocationSource::kContentAreaContextMenuPageAskGoogle,
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_PAGE_CONTEXT_MENU_ASK_GOOGLE,
      /*upload_active_tab_context=*/true);

  LocationBar* location_bar =
      BrowserWindow::FromBrowser(browser())->GetLocationBar();
  ASSERT_TRUE(location_bar);
  OmniboxController* omnibox_controller = location_bar->GetOmniboxController();
  ASSERT_TRUE(omnibox_controller);
  EXPECT_EQ(omnibox_controller->popup_state_manager()->popup_state(),
            OmniboxPopupState::kAim);
}

IN_PROC_BROWSER_TEST_F(LensSearchControllerAskGoogleOmniboxRoutingTest,
                       HomeworkActionChipOpensOmniboxComposebox) {
  ASSERT_TRUE(browser()->tab_strip_model()->GetActiveWebContents());
  LensOverlayHomeworkPageActionController::From(
      *browser()->GetActiveTabInterface())
      ->HandlePageActionEvent(/*is_from_keyboard=*/false);

  LocationBar* location_bar =
      BrowserWindow::FromBrowser(browser())->GetLocationBar();
  ASSERT_TRUE(location_bar);
  OmniboxController* omnibox_controller = location_bar->GetOmniboxController();
  ASSERT_TRUE(omnibox_controller);
  EXPECT_EQ(omnibox_controller->popup_state_manager()->popup_state(),
            OmniboxPopupState::kAim);
}

// The profile is AIM eligible, but the AIM popup feature is off (as on some
// bots), so the window has no AIM popup.
class LensSearchControllerAskGoogleNoAimPopupTest
    : public LensSearchControllerStartZeroStateSessionTest {
 public:
  LensSearchControllerAskGoogleNoAimPopupTest() {
    feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {{contextual_tasks::kContextualTasksUpdatedEntryPoints,
          {{"ContextualTasksContextMenuRouteAskGoogleToOmnibox", "true"}}}},
        /*disabled_features=*/{omnibox::internal::kWebUIOmniboxAimPopup});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(LensSearchControllerAskGoogleNoAimPopupTest,
                       ExecAskGoogleAboutThisPageFallsBackToSidePanel) {
  ASSERT_TRUE(browser()->tab_strip_model()->GetActiveWebContents());
  chrome::ExecAskGoogleAboutThisPage(
      browser()->GetActiveTabInterface()->GetBrowserWindowInterface(),
      lens::LensOverlayInvocationSource::kContentAreaContextMenuPageAskGoogle,
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_PAGE_CONTEXT_MENU_ASK_GOOGLE,
      /*upload_active_tab_context=*/true);

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return IsContextualTasksSidePanelOpen(); }));
  OmniboxController* omnibox_controller = BrowserWindow::FromBrowser(browser())
                                              ->GetLocationBar()
                                              ->GetOmniboxController();
  ASSERT_TRUE(omnibox_controller);
  EXPECT_NE(omnibox_controller->popup_state_manager()->popup_state(),
            OmniboxPopupState::kAim);
}

class LensSearchControllerBackgroundRegionQueryTest
    : public LensSearchControllerStartZeroStateSessionTest {
 public:
  void SetUp() override {
    ASSERT_TRUE(embedded_test_server()->InitializeAndListen());
    feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {{contextual_tasks::kContextualTasks, {}},
         {contextual_tasks::kContextualTasksSidePanelRearchitecture, {}},
         {contextual_tasks::kContextualTasksUpdatedEntryPoints, {}},
         {contextual_tasks::kContextualTasksEphemeralBrandedEntryPoint,
          {{"ContextualTasksEntryPoint", "toolbar-ephemeral-branded"}}},
         // The test holds the cluster info response until after it switches
         // tabs. Set the server request timeout in milliseconds (10 minutes),
         // above the test fixture timeout, so slow bots do not time out early
         // while failure cases still abort at the fixture timeout.
         {lens::features::kLensOverlay,
          {{"endpoint-url",
            embedded_test_server()->GetURL("/v1/crupload").spec()},
           {"server-request-timeout", "600000"}}},
         {lens::features::kLensOverlayContextualSearchbox,
          {{"cluster-info-endpoint-url",
            embedded_test_server()->GetURL("/v1/clusterinfo").spec()}}},
         {lens::features::kLensComposeboxIdentityDelegation,
          {{"lens-composebox-cluster-info-endpoint-url",
            embedded_test_server()->GetURL("/v1/clusterinfo").spec()},
           {"lens-composebox-endpoint-url",
            embedded_test_server()->GetURL("/v1/crupload").spec()}}}},
        /*disabled_features=*/{});
    InProcessBrowserTest::SetUp();
  }

  void SetUpOnMainThread() override {
    LensSearchControllerStartZeroStateSessionTest::SetUpOnMainThread();
    SidePanelUI::From(browser())->DisableAnimationsForTesting();
    browser()->GetProfile()->GetPrefs()->SetBoolean(
        lens::prefs::kLensSharingPageScreenshotEnabled, true);
    browser()->GetProfile()->GetPrefs()->SetBoolean(
        lens::prefs::kLensSharingPageContentEnabled, true);
    browser()->GetProfile()->GetPrefs()->SetInteger(
        contextual_search::kSearchContentSharingSettings,
        static_cast<int>(
            contextual_search::SearchContentSharingSettingsValue::kEnabled));
    search_test_utils::WaitForTemplateURLServiceToLoad(
        TemplateURLServiceFactory::GetForProfile(browser()->GetProfile()));
    cluster_info_response_ =
        std::make_unique<net::test_server::ControllableHttpResponse>(
            embedded_test_server(), "/v1/clusterinfo",
            /*relative_url_is_prefix=*/true);
    upload_response_ =
        std::make_unique<net::test_server::ControllableHttpResponse>(
            embedded_test_server(), "/v1/crupload",
            /*relative_url_is_prefix=*/true);
    embedded_test_server()->StartAcceptingConnections();
  }

  void SendClusterInfoAndUploadResponses() {
    cluster_info_response_->WaitForRequest();
    lens::LensOverlayServerClusterInfoResponse cluster_info;
    cluster_info.set_search_session_id("search_session_id");
    cluster_info.set_server_session_id("server_session_id");
    std::string cluster_info_bytes;
    cluster_info.SerializeToString(&cluster_info_bytes);
    cluster_info_response_->Send(net::HTTP_OK, "application/x-protobuf",
                                 cluster_info_bytes);
    cluster_info_response_->Done();

    upload_response_->WaitForRequest();
    lens::LensOverlayServerResponse upload_response;
    std::string upload_bytes;
    upload_response.SerializeToString(&upload_bytes);
    upload_response_->Send(net::HTTP_OK, "application/x-protobuf",
                           upload_bytes);
    upload_response_->Done();
  }

 private:
  std::unique_ptr<net::test_server::ControllableHttpResponse>
      cluster_info_response_;
  std::unique_ptr<net::test_server::ControllableHttpResponse> upload_response_;
  base::test::ScopedFeatureList feature_list_;
  base::AutoReset<bool> ignore_non_official_api_keys_{
      ComposeboxQueryController::SetIgnoreNonOfficialApiKeysForTesting()};
};

IN_PROC_BROWSER_TEST_F(
    LensSearchControllerBackgroundRegionQueryTest,
    SwitchingTabsWhileWaitingForRegionResultsLoadsInBackground) {
  const GURL url = embedded_test_server()->GetURL(kDocumentWithNamedElement);
  lens::WaitForPaint(browser(), url);

  tabs::TabInterface* original_tab = browser()->GetActiveTabInterface();
  auto* controller = LensSearchController::From(original_tab);
  ASSERT_TRUE(controller);

  controller->OpenLensOverlay(lens::LensOverlayInvocationSource::kAppMenu);
  auto* overlay_controller = controller->lens_overlay_controller();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return overlay_controller->state() ==
           LensOverlayController::State::kOverlay;
  }));

  auto region = lens::mojom::CenterRotatedBox::New();
  region->box = gfx::RectF(0.5f, 0.5f, 0.2f, 0.2f);
  region->coordinate_type =
      lens::mojom::CenterRotatedBox_CoordinateType::kNormalized;
  overlay_controller->IssueLensRegionRequestForTesting(std::move(region),
                                                       /*is_click=*/false);

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return IsContextualTasksSidePanelOpen(); }));

  auto* panel_controller =
      contextual_tasks::ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(panel_controller);
  content::WebContents* panel_contents =
      panel_controller->GetActiveWebContents();
  ASSERT_TRUE(panel_contents);
  EXPECT_TRUE(panel_contents->GetVisibleURL().is_empty());
  ASSERT_NE(panel_contents->GetController().GetLastCommittedEntry(), nullptr);
  EXPECT_TRUE(panel_contents->GetController()
                  .GetLastCommittedEntry()
                  ->IsInitialEntry());

  auto* ui_service =
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  ASSERT_TRUE(ui_service);
  std::optional<contextual_tasks::ContextualTask> task =
      panel_controller->GetCurrentTask();
  ASSERT_TRUE(task.has_value());
  const base::Uuid task_id = task->GetTaskId();
  EXPECT_TRUE(ui_service->IsTaskWaitingForUrl(task_id));

  // Switch to a new tab while the region search URL is still waiting on
  // cluster info and image upload.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(url::kAboutBlankURL),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  ASSERT_EQ(browser()->tab_strip_model()->active_index(), 1);

  EXPECT_FALSE(controller->IsOff());
  EXPECT_FALSE(IsContextualTasksSidePanelOpen());
  EXPECT_TRUE(ui_service->IsTaskWaitingForUrl(task_id));

  // Complete the background upload and search URL generation while the user
  // remains on the new tab.
  SendClusterInfoAndUploadResponses();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !ui_service->IsTaskWaitingForUrl(task_id) &&
           panel_contents->GetVisibleURL().SchemeIsHTTPOrHTTPS();
  }));
  // The side panel stays hidden on the unrelated foreground tab.
  EXPECT_FALSE(IsContextualTasksSidePanelOpen());

  // Switching back to the original tab reveals both the Lens overlay and the
  // side panel with the search results URL loaded.
  browser()->tab_strip_model()->ActivateTabAt(0);
  ASSERT_EQ(browser()->tab_strip_model()->active_index(), 0);

  EXPECT_TRUE(IsContextualTasksSidePanelOpen());
  EXPECT_EQ(panel_controller->GetActiveWebContents(), panel_contents);
  EXPECT_TRUE(panel_contents->GetVisibleURL().SchemeIsHTTPOrHTTPS());
  std::string gsessionid;
  EXPECT_TRUE(net::GetValueForKeyInQuery(panel_contents->GetVisibleURL(),
                                         "gsessionid", &gsessionid));
  EXPECT_EQ(gsessionid, "search_session_id");
  EXPECT_FALSE(ui_service->IsTaskWaitingForUrl(task_id));
  EXPECT_FALSE(controller->IsOff());
  EXPECT_TRUE(overlay_controller->IsOverlayShowing());

  content::WaitForLoadStopWithoutSuccessCheck(panel_contents);
  EXPECT_EQ(panel_contents->GetController().GetEntryCount(), 1);
  EXPECT_FALSE(panel_contents->GetController().CanGoBack());
}

IN_PROC_BROWSER_TEST_F(LensSearchControllerBackgroundRegionQueryTest,
                       RegionSearchBackNavigationStopsAtInitialPage) {
  const GURL url = embedded_test_server()->GetURL(kDocumentWithNamedElement);
  lens::WaitForPaint(browser(), url);

  tabs::TabInterface* original_tab = browser()->GetActiveTabInterface();
  auto* controller = LensSearchController::From(original_tab);
  ASSERT_TRUE(controller);

  controller->OpenLensOverlay(lens::LensOverlayInvocationSource::kAppMenu);
  auto* overlay_controller = controller->lens_overlay_controller();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return overlay_controller->state() ==
           LensOverlayController::State::kOverlay;
  }));

  auto region = lens::mojom::CenterRotatedBox::New();
  region->box = gfx::RectF(0.5f, 0.5f, 0.2f, 0.2f);
  region->coordinate_type =
      lens::mojom::CenterRotatedBox_CoordinateType::kNormalized;
  overlay_controller->IssueLensRegionRequestForTesting(std::move(region),
                                                       /*is_click=*/false);

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return IsContextualTasksSidePanelOpen(); }));

  auto* panel_controller =
      contextual_tasks::ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(panel_controller);
  content::WebContents* panel_contents =
      panel_controller->GetActiveWebContents();
  ASSERT_TRUE(panel_contents);
  EXPECT_TRUE(panel_contents->GetVisibleURL().is_empty());

  auto* ui_service =
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser()->GetProfile());
  ASSERT_TRUE(ui_service);
  std::optional<contextual_tasks::ContextualTask> task =
      panel_controller->GetCurrentTask();
  ASSERT_TRUE(task.has_value());
  const base::Uuid task_id = task->GetTaskId();
  EXPECT_TRUE(ui_service->IsTaskWaitingForUrl(task_id));

  SendClusterInfoAndUploadResponses();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !ui_service->IsTaskWaitingForUrl(task_id) &&
           panel_contents->GetVisibleURL().SchemeIsHTTPOrHTTPS();
  }));
  content::WaitForLoadStopWithoutSuccessCheck(panel_contents);

  const GURL initial_results_url = panel_contents->GetLastCommittedURL();
  EXPECT_TRUE(initial_results_url.SchemeIsHTTPOrHTTPS());
  EXPECT_EQ(panel_contents->GetController().GetEntryCount(), 1);
  EXPECT_FALSE(panel_contents->GetController().CanGoBack());

  // Navigate to a follow-up page inside the side panel, then navigate back and
  // verify history stops at `initial_results_url` with no blank entry behind
  // it.
  const GURL follow_up_url = contextual_tasks::ContextualTasksUiService::
      AddRequiredSidePanelUrlChanges(
          GURL("https://www.google.com/search?udm=50&q=followup"),
          panel_contents);
  panel_contents->GetController().LoadURL(follow_up_url, content::Referrer(),
                                          ui::PAGE_TRANSITION_LINK,
                                          std::string());
  content::WaitForLoadStopWithoutSuccessCheck(panel_contents);
  EXPECT_EQ(panel_contents->GetController().GetEntryCount(), 2);
  EXPECT_TRUE(panel_contents->GetController().CanGoBack());

  panel_contents->GetController().GoBack();
  content::WaitForLoadStopWithoutSuccessCheck(panel_contents);
  EXPECT_EQ(panel_contents->GetLastCommittedURL(), initial_results_url);
  EXPECT_FALSE(panel_contents->GetLastCommittedURL().IsAboutBlank());
  EXPECT_FALSE(panel_contents->GetController().CanGoBack());
}

namespace {

constexpr char kTestProtectedMetaTagName[] = "test-protected-tag";
constexpr char kTestProtectedMetaTagContent[] = "protected";

// Mimics a potential-denylist host: fails closed when `frames` is empty,
// returns false when the protected meta tag is present, and returns true
// otherwise.
bool CheckTestPageContextEligibility(
    const std::vector<optimization_guide::FrameMetadata>& frames) {
  if (frames.empty()) {
    return false;
  }
  for (const auto& frame : frames) {
    for (const auto& tag : frame.meta_tags) {
      if (tag.name == kTestProtectedMetaTagName &&
          tag.content == kTestProtectedMetaTagContent) {
        return false;
      }
    }
  }
  return true;
}

constexpr optimization_guide::PageContextEligibilityAPI kTestEligibilityApi = {
    .IsPageContextEligible =
        [](const std::string&,
           const std::string&,
           const std::vector<optimization_guide::FrameMetadata>& frames) {
          return CheckTestPageContextEligibility(frames);
        },
    .IsPageContextEligibleWithAccount =
        [](const std::string&,
           const std::string&,
           const std::string&,
           const std::vector<optimization_guide::FrameMetadata>& frames) {
          return CheckTestPageContextEligibility(frames);
        },
    .ShouldReextractPageContext =
        [](const std::string&,
           const std::string&,
           const std::vector<std::string>&) { return false; },
    .GetMetaTagNamesAffectingEligibility =
        [](std::string_view,
           std::string_view,
           const std::vector<optimization_guide::FrameMetadata>&) {
          return optimization_guide::StringViewSpan{.data = nullptr, .size = 0};
        },
    .CheckPageEligibility =
        [](const std::vector<optimization_guide::FrameUrl>&) {
          return optimization_guide::PageEligibilityResult{
              .status = optimization_guide::PageEligibility::kEligible,
              .meta_tag_names_affecting_eligibility = {.data = nullptr,
                                                       .size = 0}};
        },
};

}  // namespace

// Regression tests for b/592628864: in kSelectedRegionOnly mode, a page whose
// eligibility depends on frame metadata must retain the APC-based eligibility
// result rather than being overwritten by an empty-metadata check, while
// genuinely protected pages must remain ineligible.
class LensSearchControllerSelectedRegionOnlyProtectedPageTest
    : public LensSearchControllerStartZeroStateSessionTest {
 public:
  void SetUpInProcessBrowserTestFixture() override {
    LensSearchControllerStartZeroStateSessionTest::
        SetUpInProcessBrowserTestFixture();
    optimization_guide::PageContextEligibility::SetForTesting(
        &eligibility_holder_);
  }

  void TearDownInProcessBrowserTestFixture() override {
    optimization_guide::PageContextEligibility::SetForTesting(nullptr);
    LensSearchControllerStartZeroStateSessionTest::
        TearDownInProcessBrowserTestFixture();
  }

  void SetUpOnMainThread() override {
    LensSearchControllerStartZeroStateSessionTest::SetUpOnMainThread();
    lens::GrantLensOverlayNeededPermissions(browser()->GetProfile());
  }

 private:
  base::test::ScopedFeatureList protected_page_feature_list_{
      lens::features::kLensSearchProtectedPage};
  optimization_guide::PageContextEligibility eligibility_holder_{
      &kTestEligibilityApi};
};

IN_PROC_BROWSER_TEST_F(LensSearchControllerSelectedRegionOnlyProtectedPageTest,
                       EligiblePagePreservesEligibilityInSelectedRegionOnly) {
  WaitForPaint();
  auto* controller = GetLensSearchController();
  ASSERT_TRUE(controller);

  controller->OpenLensOverlay(
      lens::LensOverlayInvocationSource::kOmniboxPopupButton);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return controller->lens_overlay_controller()->state() ==
           LensOverlayController::State::kOverlay;
  }));

  EXPECT_EQ(controller->query_router()->context_upload_mode(),
            lens::LensQueryFlowRouter::ContextUploadMode::kSelectedRegionOnly);
  EXPECT_TRUE(controller->lens_search_contextualization_controller()
                  ->GetCurrentPageContextEligibility());
}

IN_PROC_BROWSER_TEST_F(LensSearchControllerSelectedRegionOnlyProtectedPageTest,
                       ProtectedPageIsIneligibleInSelectedRegionOnly) {
  WaitForPaint();
  ASSERT_TRUE(content::ExecJs(
      browser()->tab_strip_model()->GetActiveWebContents(),
      content::JsReplace("const meta = document.createElement('meta');"
                         "meta.name = $1;"
                         "meta.content = $2;"
                         "document.head.appendChild(meta);",
                         kTestProtectedMetaTagName,
                         kTestProtectedMetaTagContent)));

  auto* controller = GetLensSearchController();
  ASSERT_TRUE(controller);

  controller->OpenLensOverlay(
      lens::LensOverlayInvocationSource::kOmniboxPopupButton);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return controller->lens_overlay_controller()->state() ==
           LensOverlayController::State::kOverlay;
  }));

  EXPECT_EQ(controller->query_router()->context_upload_mode(),
            lens::LensQueryFlowRouter::ContextUploadMode::kSelectedRegionOnly);
  EXPECT_FALSE(controller->lens_search_contextualization_controller()
                   ->GetCurrentPageContextEligibility());
}

#if BUILDFLAG(ENABLE_PDF)
IN_PROC_BROWSER_TEST_F(LensSearchControllerSelectedRegionOnlyProtectedPageTest,
                       ProtectedPdfIsIneligibleInSelectedRegionOnly) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url = embedded_test_server()->GetURL("/pdf/test.pdf");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(pdf_extension_test_util::EnsurePDFHasLoaded(web_contents));
  ASSERT_TRUE(pdf::PDFDocumentHelper::MaybeGetForFullPagePdf(*web_contents));

  auto* controller = GetLensSearchController();
  ASSERT_TRUE(controller);

  // Full-page PDFs check eligibility with empty frame metadata, for which
  // `CheckTestPageContextEligibility` returns false. Verify the real
  // `LensSearchContextualizationController` records the page as ineligible.
  controller->OpenLensOverlay(
      lens::LensOverlayInvocationSource::kOmniboxPopupButton);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return controller->lens_overlay_controller()->state() ==
           LensOverlayController::State::kOverlay;
  }));

  EXPECT_EQ(controller->query_router()->context_upload_mode(),
            lens::LensQueryFlowRouter::ContextUploadMode::kSelectedRegionOnly);
  EXPECT_FALSE(controller->lens_search_contextualization_controller()
                   ->GetCurrentPageContextEligibility());
  EXPECT_EQ(controller->lens_search_contextualization_controller()
                ->primary_content_type(),
            lens::MimeType::kUnknown);
}
#endif  // BUILDFLAG(ENABLE_PDF)
