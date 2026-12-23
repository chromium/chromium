// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/lens/lens_query_flow_router.h"

#include "base/check_deref.h"
#include "base/logging.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/contextual_search/contextual_search_web_contents_helper.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_cookie_synchronizer.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_eligibility_manager.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_web_contents_user_data.h"
#include "chrome/browser/contextual_tasks/mock_contextual_tasks_panel_controller.h"
#include "chrome/browser/contextual_tasks/mock_contextual_tasks_ui_service_delegate.h"
#include "chrome/browser/optimization_guide/mock_optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/contextual_search/tab_contextualization_controller.h"
#include "chrome/browser/ui/lens/lens_overlay_controller.h"
#include "chrome/browser/ui/lens/lens_overlay_url_builder.h"
#include "chrome/browser/ui/lens/lens_search_feature_flag_utils.h"
#include "chrome/browser/ui/lens/test_lens_overlay_query_controller.h"
#include "chrome/browser/ui/lens/test_lens_search_contextualization_controller.h"
#include "chrome/browser/ui/lens/test_lens_search_controller.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/browser/ui/webui/new_tab_page/composebox/variations/composebox_fieldtrial.h"
#include "chrome/test/base/testing_profile.h"
#include "components/contextual_search/mock_contextual_search_context_controller.h"
#include "components/contextual_search/mock_contextual_search_session_handle.h"
#include "components/contextual_tasks/public/features.h"
#include "components/contextual_tasks/public/mock_contextual_tasks_service.h"
#include "components/lens/contextual_input.h"
#include "components/lens/lens_features.h"
#include "components/lens/lens_overlay_metrics.h"
#include "components/lens/lens_overlay_permission_utils.h"
#include "components/lens/lens_url_utils.h"
#include "components/lens/proto/server/lens_overlay_response.pb.h"
#include "components/omnibox/browser/mock_aim_eligibility_service.h"
#include "components/omnibox/common/composebox_features.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/prefs/pref_service.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/lens_server_proto/lens_overlay_image_crop.pb.h"
#include "third_party/omnibox_proto/chrome_aim_entry_point.pb.h"
#include "ui/gfx/skia_util.h"

using ::testing::_;
using ::testing::Return;
using ::testing::ReturnRef;

namespace lens {

namespace {

MATCHER_P(OptionalBitmapEquals,
          expected_bitmap,
          "Compares two bitmaps with the argument being an optional bitmap") {
  return arg.has_value() && gfx::BitmapsAreEqual(expected_bitmap, arg.value());
}

MATCHER_P(BitmapEquals, expected_bitmap, "Compares two bitmaps") {
  return gfx::BitmapsAreEqual(expected_bitmap, arg);
}

MATCHER_P(ContextualInputDataMatches,
          expected,
          "Compares ContextualInputData") {
  // The viewport screenshots are optional so if they both do not have a value,
  // they are considered equal. This prevents a compile error when trying to
  // compare optional SkBitmaps.
  const bool are_bitmaps_equal =
      (!arg->viewport_screenshot.has_value() &&
       !expected.viewport_screenshot.has_value()) ||
      gfx::BitmapsAreEqual(arg->viewport_screenshot.value(),
                           expected.viewport_screenshot.value());

  bool context_inputs_match = true;
  if (arg->context_input.has_value() != expected.context_input.has_value()) {
    context_inputs_match = false;
  } else if (arg->context_input.has_value()) {
    if (arg->context_input->size() != expected.context_input->size()) {
      context_inputs_match = false;
    } else {
      for (size_t i = 0; i < arg->context_input->size(); ++i) {
        if (arg->context_input.value()[i].bytes_ !=
                expected.context_input.value()[i].bytes_ ||
            arg->context_input.value()[i].content_type_ !=
                expected.context_input.value()[i].content_type_) {
          context_inputs_match = false;
          break;
        }
      }
    }
  }

  return arg->page_url == expected.page_url &&
         arg->page_title == expected.page_title &&
         arg->tab_session_id == expected.tab_session_id &&
         arg->primary_content_type == expected.primary_content_type &&
         arg->pdf_current_page == expected.pdf_current_page &&
         arg->is_page_context_eligible == expected.is_page_context_eligible &&
         arg->upload_type == expected.upload_type && are_bitmaps_equal &&
         context_inputs_match;
}

using CreateSearchUrlRequestInfo = contextual_search::
    ContextualSearchContextController::CreateSearchUrlRequestInfo;

MATCHER_P(CreateSearchUrlRequestInfoMatches,
          expected,
          "Compares CreateSearchUrlRequestInfo") {
  return arg->search_url_type == expected->search_url_type &&
         arg->query_text == expected->query_text &&
         arg->lens_overlay_selection_type ==
             expected->lens_overlay_selection_type &&
         arg->additional_params == expected->additional_params &&
         arg->image_crop.has_value() == expected->image_crop.has_value() &&
         arg->aim_entry_point == expected->aim_entry_point &&
         arg->file_tokens == expected->file_tokens;
}

MATCHER_P(ImageEncodingOptionsMatches,
          expected,
          "Compares ImageEncodingOptions") {
  if (!arg.has_value()) {
    return false;
  }
  const auto& actual = arg.value();
  return actual.max_size == expected.max_size &&
         actual.max_height == expected.max_height &&
         actual.max_width == expected.max_width &&
         actual.compression_quality == expected.compression_quality;
}

class FakeQueryContextualizerDelegate
    : public contextual_tasks::QueryContextualizer::Delegate {
 public:
  GURL GetTabUrl(contextual_tasks::QueryContextualizer::TabId id) override {
    return GURL();
  }
  SessionID GetTabSessionId(
      contextual_tasks::QueryContextualizer::TabId id) override {
    return SessionID::InvalidValue();
  }
  void GetPageContext(
      contextual_tasks::QueryContextualizer::TabId id,
      base::OnceCallback<void(std::unique_ptr<lens::ContextualInputData>)>
          callback) override {
    std::move(callback).Run(nullptr);
  }
  bool IsTabValid(contextual_tasks::QueryContextualizer::TabId id) override {
    return false;
  }
  std::optional<lens::ImageEncodingOptions>
  GetTabViewportEncodingOptionsForQueryContextualizer() override {
    return std::nullopt;
  }

  contextual_search::ContextualSearchSessionHandle*
  GetOrCreateSessionHandleForQueryContextualizer() override {
    return nullptr;
  }
  void GetRelevantTabsForQuery(
      const std::string& query_text,
      const std::vector<GURL>& attached_context_urls,
      base::OnceCallback<void(
          std::vector<contextual_tasks::QueryContextualizer::TabId>)> callback)
      override {
    std::move(callback).Run({});
  }
};

class MockQueryContextualizer : public contextual_tasks::QueryContextualizer {
 public:
  MockQueryContextualizer(
      contextual_tasks::ContextualTasksService* service,
      contextual_tasks::QueryContextualizer::Delegate* delegate)
      : QueryContextualizer(service, delegate) {}
  ~MockQueryContextualizer() override = default;

  void Contextualize(contextual_tasks::QueryContextualizer::ContextualizeParams
                         params) override {
    std::vector<contextual_tasks::QueryContextualizer::TabId> force_tabs =
        params.auto_suggested_chip_tabs;
    if (force_tabs.empty()) {
      force_tabs = params.tabs_for_contextual_searchbox_first_turn;
    }
    MockContextualize(params.task_id, params.query_text,
                      params.tabs_to_recontextualize, force_tabs);
    auto callback = params.on_uploads_started_callback
                        ? std::move(params.on_uploads_started_callback)
                        : std::move(params.complete_callback);
    MockContextualizeWithCallbacks(
        params.task_id, params.query_text, params.tabs_to_recontextualize,
        force_tabs, params.on_processed_callback, std::move(callback));
  }

  MOCK_METHOD(void,
              MockContextualize,
              (const std::optional<base::Uuid>& task_id,
               const std::string& query_text,
               const std::vector<contextual_tasks::QueryContextualizer::TabId>&
                   tabs_to_recontextualize,
               const std::vector<contextual_tasks::QueryContextualizer::TabId>&
                   tabs_to_force_contextualize),
              ());

  MOCK_METHOD(
      void,
      MockContextualizeWithCallbacks,
      (const std::optional<base::Uuid>& task_id,
       const std::string& query_text,
       const std::vector<contextual_tasks::QueryContextualizer::TabId>&
           tabs_to_recontextualize,
       const std::vector<contextual_tasks::QueryContextualizer::TabId>&
           tabs_to_force_contextualize,
       contextual_tasks::QueryContextualizer::TabProcessedCallback&
           on_processed_callback,
       contextual_tasks::QueryContextualizer::ContextualizedCallback callback),
      ());
};

class TestLensQueryFlowRouter : public LensQueryFlowRouter {
 public:
  using LensQueryFlowRouter::ShouldPopulateFullPageContext;

  explicit TestLensQueryFlowRouter(
      LensSearchController* lens_search_controller,
      contextual_search::MockContextualSearchContextController*
          mock_context_controller,
      TestingProfile* profile)
      : LensQueryFlowRouter(lens_search_controller) {
    // Create the session handle immediately so that mock calls can be added
    // immediately.
    pending_mock_session_handle_ = std::make_unique<
        contextual_search::MockContextualSearchSessionHandle>();
    raw_mock_session_handle_ = pending_mock_session_handle_.get();
    ON_CALL(*pending_mock_session_handle_, GetController())
        .WillByDefault(Return(mock_context_controller));
    ON_CALL(*pending_mock_session_handle_, CreateContextToken())
        .WillByDefault(Return(base::UnguessableToken::Create()));
    pending_mock_session_handle_->CheckSearchContentSharingSettings(
        profile->GetPrefs());
    viewport_screenshot_.allocN32Pixels(10, 10);
  }
  ~TestLensQueryFlowRouter() override {
    raw_mock_session_handle_ = nullptr;
    side_panel_session_handle_ = nullptr;
  }

  std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
  CreateContextualSearchSessionHandle() override {
    CHECK(pending_mock_session_handle_);
    return std::move(pending_mock_session_handle_);
  }

  const SkBitmap& GetViewportScreenshot() const override {
    return viewport_screenshot_;
  }

  contextual_search::MockContextualSearchSessionHandle* mock_session_handle() {
    return raw_mock_session_handle_;
  }

  void ClearMockSessionHandle() { raw_mock_session_handle_ = nullptr; }

  void SetSidePanelSessionHandle(
      contextual_search::ContextualSearchSessionHandle* handle) {
    side_panel_session_handle_ = handle;
  }

  void SetTransferredSessionHandle(
      std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
          handle) {
    transferred_session_handle_ = std::move(handle);
  }

  void SetPendingSessionHandle(
      std::unique_ptr<contextual_search::MockContextualSearchSessionHandle>
          handle) {
    raw_mock_session_handle_ = handle.get();
    pending_mock_session_handle_ = std::move(handle);
  }

  contextual_search::ContextualSearchSessionHandle*
  GetContextualSearchSessionHandle() const override {
    if (transferred_session_handle_) {
      return transferred_session_handle_.get();
    }
    if (side_panel_session_handle_) {
      return side_panel_session_handle_;
    }
    return LensQueryFlowRouter::GetContextualSearchSessionHandle();
  }

  void SetTabContextualizationController(
      TabContextualizationController* controller) {
    tab_contextualization_controller_ = controller;
  }

 protected:
  TabContextualizationController* GetTabContextualizationController()
      const override {
    if (tab_contextualization_controller_) {
      return tab_contextualization_controller_;
    }
    return LensQueryFlowRouter::GetTabContextualizationController();
  }

 private:
  SkBitmap viewport_screenshot_;
  std::unique_ptr<contextual_search::MockContextualSearchSessionHandle>
      pending_mock_session_handle_;
  // A reference to the raw pointer of the pending mock session handle. This is
  // needed since the LensQueryFlowRouter::StartQueryFlow() calls std::move on
  // the pending handle. Without this, the session handle will be gone and the
  // test will seg fault.
  raw_ptr<contextual_search::MockContextualSearchSessionHandle>
      raw_mock_session_handle_;
  std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
      transferred_session_handle_;
  raw_ptr<contextual_search::ContextualSearchSessionHandle>
      side_panel_session_handle_ = nullptr;
  raw_ptr<TabContextualizationController> tab_contextualization_controller_ =
      nullptr;
};

class MockTabContextualizationController
    : public TabContextualizationController {
 public:
  explicit MockTabContextualizationController(tabs::TabInterface* tab)
      : TabContextualizationController(tab) {}
  ~MockTabContextualizationController() override = default;

  MOCK_METHOD(void,
              GetPageContext,
              (GetPageContextCallback callback),
              (override));
};

class MockLensOverlayController : public LensOverlayController {
 public:
  MockLensOverlayController(tabs::TabInterface* tab,
                            LensSearchController* search_controller,
                            Profile* profile)
      : LensOverlayController(tab, search_controller, profile->GetPrefs()) {}
  ~MockLensOverlayController() override = default;

  MOCK_METHOD(void, NotifyResultsPanelOpened, (), (override));
  MOCK_METHOD(void,
              HandleStartQueryResponse,
              (std::vector<lens::mojom::OverlayObjectPtr> objects,
               lens::mojom::TextPtr text,
               bool is_error),
              (override));
};

class FakeContextualTasksEligibilityManager
    : public contextual_tasks::ContextualTasksEligibilityManager {
 public:
  FakeContextualTasksEligibilityManager()
      : ContextualTasksEligibilityManager(nullptr, nullptr, nullptr) {}
  ~FakeContextualTasksEligibilityManager() override = default;

  bool IsSidePanelAvailable() const override { return true; }
};

class MockContextualTasksUiService
    : public contextual_tasks::ContextualTasksUiService {
 public:
  explicit MockContextualTasksUiService(Profile* profile)
      : ContextualTasksUiService(
            profile,
            std::make_unique<testing::NiceMock<
                contextual_tasks::MockContextualTasksUiServiceDelegate>>(),
            /*contextual_tasks_service=*/nullptr,
            /*identity_manager=*/nullptr,
            /*aim_eligibility_service=*/nullptr,
            std::make_unique<FakeContextualTasksEligibilityManager>(),
            /*cookie_synchronizer=*/nullptr) {}
  ~MockContextualTasksUiService() override = default;

  MOCK_METHOD(void,
              StartTaskUiInSidePanelImpl,
              (BrowserWindowInterface * browser_window_interface,
               tabs::TabInterface* tab_interface,
               const GURL& url,
               std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                   session_handle,
               contextual_tasks::StartTaskUiOptions options),
              (override));

  MOCK_METHOD(void,
              InitSidePanelWithGhostLoader,
              (BrowserWindowInterface * browser_window_interface,
               tabs::TabInterface* tab_interface,
               std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                   session_handle,
               omnibox::ChromeAimEntryPoint entry_point),
              (override));

  MOCK_METHOD(void,
              StartTaskUiInSidePanelWithErrorPage,
              (BrowserWindowInterface * browser_window_interface,
               tabs::TabInterface* tab_interface,
               std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                   session_handle,
               omnibox::ChromeAimEntryPoint entry_point),
              (override));

  MOCK_METHOD(GURL, GetDefaultAiPageUrl, (), (override));
  MOCK_METHOD(GURL,
              GetDefaultAiPageUrlForTask,
              (const base::Uuid& task_id),
              (override));
  MOCK_METHOD(void,
              SetInitialEntryPointForTask,
              (const base::Uuid& task_id,
               omnibox::ChromeAimEntryPoint entry_point),
              (override));
};

class MockLensOverlayGen204Controller : public LensOverlayGen204Controller {
 public:
  MockLensOverlayGen204Controller() = default;
  ~MockLensOverlayGen204Controller() override = default;

  MOCK_METHOD(void,
              SendTaskCompletionGen204IfEnabled,
              (std::string encoded_analytics_id,
               lens::mojom::UserAction user_action,
               lens::LensOverlayRequestId request_id),
              (override));

  MOCK_METHOD(void,
              SendSemanticEventGen204IfEnabled,
              (lens::mojom::SemanticEvent event,
               std::optional<lens::LensOverlayRequestId> request_id),
              (override));
};

std::unique_ptr<KeyedService> CreateMockContextualTasksUiService(
    content::BrowserContext* context) {
  return std::make_unique<MockContextualTasksUiService>(
      Profile::FromBrowserContext(context));
}

}  // namespace

class LensQueryFlowRouterTest : public testing::Test {
 public:
  LensQueryFlowRouterTest() = default;
  ~LensQueryFlowRouterTest() override = default;

  void SetUp() override {
    InitFeatureList();

    TestingProfile::Builder profile_builder;
    profile_builder.AddTestingFactories(
        IdentityTestEnvironmentProfileAdaptor::
            GetIdentityTestEnvironmentFactories());
    profile_builder.AddTestingFactory(
        OptimizationGuideKeyedServiceFactory::GetInstance(),
        base::BindRepeating([](content::BrowserContext* context)
                                -> std::unique_ptr<KeyedService> {
          return std::make_unique<
              testing::NiceMock<MockOptimizationGuideKeyedService>>();
        }));
    profile_ = profile_builder.Build();
    identity_test_env_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile_.get());
    web_contents_ = content::WebContentsTester::CreateTestWebContents(
        profile_.get(), content::SiteInstance::Create(profile_.get()));

    // The Lens search controller calls `GetUnownedUserDataHost` on the tab
    // interface in its constructor, so set up the mock responses before it is
    // created.
    mock_browser_window_interface_ =
        std::make_unique<MockBrowserWindowInterface>();
    ON_CALL(*mock_browser_window_interface_, GetUnownedUserDataHost())
        .WillByDefault(ReturnRef(user_data_host_));
    ON_CALL(*mock_browser_window_interface_, GetProfile())
        .WillByDefault(Return(profile_.get()));
    ON_CALL(testing::Const(*mock_browser_window_interface_), GetProfile())
        .WillByDefault(Return(profile_.get()));
    ON_CALL(mock_tab_interface_, GetUnownedUserDataHost())
        .WillByDefault(ReturnRef(user_data_host_));
    ON_CALL(testing::Const(mock_tab_interface_), GetUnownedUserDataHost())
        .WillByDefault(ReturnRef(user_data_host_));
    ON_CALL(mock_tab_interface_, GetBrowserWindowInterface())
        .WillByDefault(Return(mock_browser_window_interface_.get()));
    ON_CALL(mock_tab_interface_, GetContents())
        .WillByDefault(Return(web_contents_.get()));
    ON_CALL(mock_tab_interface_, GetProfile())
        .WillByDefault(Return(profile_.get()));

    // Create a mock Lens search controller that returns a mock Lens overlay
    // query controller.
    mock_gen204_controller_ =
        std::make_unique<MockLensOverlayGen204Controller>();
    mock_query_controller_ = std::make_unique<MockLensOverlayQueryController>(
        mock_gen204_controller_.get());
    mock_lens_search_controller_ =
        std::make_unique<MockLensSearchController>(&mock_tab_interface_);
    mock_lens_overlay_controller_ = std::make_unique<MockLensOverlayController>(
        &mock_tab_interface_, mock_lens_search_controller_.get(),
        profile_.get());
    contextualization_controller_ =
        std::make_unique<TestLensSearchContextualizationController>(
            mock_lens_search_controller_.get());

    ON_CALL(*mock_lens_search_controller_, gen204_controller())
        .WillByDefault(Return(mock_gen204_controller_.get()));
    ON_CALL(*mock_lens_search_controller_,
            lens_search_contextualization_controller())
        .WillByDefault(Return(contextualization_controller_.get()));
  }

  void TearDown() override {
    mock_query_controller_.reset();
    mock_gen204_controller_.reset();
    mock_lens_overlay_controller_.reset();
    contextualization_controller_.reset();
    mock_lens_search_controller_.reset();
    mock_browser_window_interface_.reset();
    identity_test_env_adaptor_.reset();
  }

  void SignInUser() {
    identity_test_env_adaptor_->identity_test_env()
        ->MakePrimaryAccountAvailable("test@example.com",
                                      signin::ConsentLevel::kSignin);
  }

  void SignOutUser() {
    identity_test_env_adaptor_->identity_test_env()->ClearPrimaryAccount();
  }

 protected:
  virtual void InitFeatureList() {
    feature_list_.InitWithFeaturesAndParameters(
        {}, {contextual_tasks::kContextualTasks,
             contextual_tasks::kContextualTasksContext});
  }

  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  base::test::ScopedFeatureList feature_list_;
  ui::UnownedUserDataHost user_data_host_;
  tabs::MockTabInterface mock_tab_interface_;
  std::unique_ptr<MockBrowserWindowInterface> mock_browser_window_interface_;
  std::unique_ptr<MockLensOverlayController> mock_lens_overlay_controller_;
  std::unique_ptr<LensSearchContextualizationController>
      contextualization_controller_;
  std::unique_ptr<MockLensOverlayQueryController> mock_query_controller_;
  std::unique_ptr<MockLensOverlayGen204Controller> mock_gen204_controller_;
  std::unique_ptr<MockLensSearchController> mock_lens_search_controller_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_adaptor_;
  std::unique_ptr<content::WebContents> web_contents_;
};

TEST_F(LensQueryFlowRouterTest, StartQueryFlow_RoutesToLensQueryController) {
  // Arrange: Set up and create the router.
  EXPECT_CALL(*mock_lens_search_controller_, lens_overlay_query_controller())
      .WillOnce(Return(mock_query_controller_.get()));
  LensQueryFlowRouter router(mock_lens_search_controller_.get());

  // Arrange: Set up the start query flow parameters.
  SkBitmap screenshot;
  screenshot.allocN32Pixels(10, 10);
  GURL example_url("https://example.com");
  std::string page_title = "Title";
  lens::MimeType primary_content_type = lens::MimeType::kAnnotatedPageContent;
  float ui_scale_factor = 1.0f;
  base::TimeTicks invocation_time = base::TimeTicks::Now();

  // Assert: Create start query flow function call expectation.
  EXPECT_CALL(*mock_query_controller_,
              StartQueryFlow(BitmapEquals(screenshot), BitmapEquals(screenshot),
                             example_url, testing::Eq(page_title),
                             testing::IsEmpty(), testing::IsEmpty(),
                             primary_content_type, testing::Eq(std::nullopt),
                             ui_scale_factor, invocation_time));

  // Act: Start query flow.
  router.StartQueryFlow(screenshot, screenshot, example_url, page_title, {}, {},
                        primary_content_type, std::nullopt, ui_scale_factor,
                        invocation_time);
}

TEST_F(LensQueryFlowRouterTest, SendRegionSearch_RoutesToLensQueryController) {
  // Arrange: Set up and create the router.
  EXPECT_CALL(*mock_lens_search_controller_, lens_overlay_query_controller())
      .WillOnce(Return(mock_query_controller_.get()));
  LensQueryFlowRouter router(mock_lens_search_controller_.get());

  // Arrange: Set up the parameters.
  base::Time query_start_time = base::Time::Now();
  auto region = lens::mojom::CenterRotatedBox::New();
  lens::LensOverlaySelectionType selection_type =
      lens::LensOverlaySelectionType::REGION_SEARCH;
  std::map<std::string, std::string> additional_params;
  SkBitmap region_bytes;
  region_bytes.allocN32Pixels(10, 10);

  // Assert: Create expectation.
  EXPECT_CALL(
      *mock_query_controller_,
      SendRegionSearch(query_start_time, _, selection_type, additional_params,
                       OptionalBitmapEquals(region_bytes)));

  // Act: Call the method.
  router.SendRegionSearch(query_start_time, std::move(region), selection_type,
                          additional_params, region_bytes,
                          lens::LensOverlayInvocationSource::kAppMenu);
}

TEST_F(LensQueryFlowRouterTest,
       SendRegionSearch_NotEligible_DoesNotSendRequest) {
  // Arrange: Set up and create the router.
  LensQueryFlowRouter router(mock_lens_search_controller_.get());

  // Set eligibility to false.
  auto* test_controller =
      static_cast<TestLensSearchContextualizationController*>(
          contextualization_controller_.get());
  test_controller->SetContextEligible(false);

  // Arrange: Set up the parameters.
  base::Time query_start_time = base::Time::Now();
  auto region = lens::mojom::CenterRotatedBox::New();
  lens::LensOverlaySelectionType selection_type =
      lens::LensOverlaySelectionType::REGION_SEARCH;
  std::map<std::string, std::string> additional_params;
  SkBitmap region_bytes;
  region_bytes.allocN32Pixels(10, 10);

  // Assert: Expect SendRegionSearch to NOT be called.
  EXPECT_CALL(*mock_query_controller_,
              SendRegionSearch(testing::_, testing::_, testing::_, testing::_,
                               testing::_))
      .Times(0);

  // Act: Call the method.
  router.SendRegionSearch(query_start_time, std::move(region), selection_type,
                          additional_params, region_bytes,
                          lens::LensOverlayInvocationSource::kAppMenu);
}

TEST_F(LensQueryFlowRouterTest, SendTextOnlyQuery_RoutesToLensQueryController) {
  // Arrange: Set up and create the router.
  EXPECT_CALL(*mock_lens_search_controller_, lens_overlay_query_controller())
      .WillOnce(Return(mock_query_controller_.get()));
  LensQueryFlowRouter router(mock_lens_search_controller_.get());

  // Arrange: Set up the parameters.
  base::Time query_start_time = base::Time::Now();
  std::string query_text = "test query";
  lens::LensOverlaySelectionType selection_type =
      lens::LensOverlaySelectionType::TRANSLATE_CHIP;
  std::map<std::string, std::string> additional_params;

  // Assert: Create expectation.
  EXPECT_CALL(*mock_query_controller_,
              SendTextOnlyQuery(query_start_time, query_text, selection_type,
                                additional_params));

  // Act: Call the method.
  router.SendTextOnlyQuery(query_start_time, query_text, selection_type,
                           additional_params,
                           lens::LensOverlayInvocationSource::kAppMenu);
}

TEST_F(LensQueryFlowRouterTest,
       SendTextOnlyQuery_NotEligible_DoesNotSendRequest) {
  // Arrange: Set up and create the router.
  LensQueryFlowRouter router(mock_lens_search_controller_.get());

  // Set eligibility to false.
  auto* test_controller =
      static_cast<TestLensSearchContextualizationController*>(
          contextualization_controller_.get());
  test_controller->SetContextEligible(false);

  // Arrange: Set up the parameters.
  base::Time query_start_time = base::Time::Now();
  std::string query_text = "test query";
  lens::LensOverlaySelectionType selection_type =
      lens::LensOverlaySelectionType::TRANSLATE_CHIP;
  std::map<std::string, std::string> additional_params;

  // Assert: Expect SendTextOnlyQuery to NOT be called.
  EXPECT_CALL(*mock_query_controller_,
              SendTextOnlyQuery(testing::_, testing::_, testing::_, testing::_))
      .Times(0);

  // Act: Call the method.
  router.SendTextOnlyQuery(query_start_time, query_text, selection_type,
                           additional_params,
                           lens::LensOverlayInvocationSource::kAppMenu);
}

TEST_F(LensQueryFlowRouterTest,
       SendTaskCompletionGen204IfEnabled_RoutesToLensQueryController) {
  // Arrange: Set up and create the router.
  EXPECT_CALL(*mock_lens_search_controller_, lens_overlay_query_controller())
      .WillOnce(Return(mock_query_controller_.get()));
  LensQueryFlowRouter router(mock_lens_search_controller_.get());

  // Arrange: Set up the parameters.
  auto user_action = lens::mojom::UserAction::kTranslateText;

  // Assert: Create expectation.
  EXPECT_CALL(
      *mock_query_controller_,
      SendTaskCompletionGen204IfEnabled(testing::_, user_action, testing::_));

  // Act: Call the method.
  router.SendTaskCompletionGen204IfEnabled(user_action);
}

TEST_F(LensQueryFlowRouterTest,
       SendSemanticEventGen204IfEnabled_RoutesToLensQueryController) {
  // Arrange: Set up and create the router.
  EXPECT_CALL(*mock_lens_search_controller_, lens_overlay_query_controller())
      .WillOnce(Return(mock_query_controller_.get()));
  LensQueryFlowRouter router(mock_lens_search_controller_.get());

  // Arrange: Set up the parameters.
  auto semantic_event = lens::mojom::SemanticEvent::kTextGleamsViewStart;

  // Assert: Create expectation.
  EXPECT_CALL(*mock_query_controller_,
              SendSemanticEventGen204IfEnabled(semantic_event, testing::_));

  // Act: Call the method.
  router.SendSemanticEventGen204IfEnabled(semantic_event);
}

TEST_F(LensQueryFlowRouterTest, GetSuggestInputs_RoutesToLensQueryController) {
  // Arrange
  EXPECT_CALL(*mock_lens_search_controller_, lens_overlay_query_controller())
      .WillRepeatedly(Return(mock_query_controller_.get()));
  LensQueryFlowRouter router(mock_lens_search_controller_.get());

  lens::proto::LensOverlaySuggestInputs expected_inputs;
  expected_inputs.set_encoded_request_id("test_id");

  EXPECT_CALL(*mock_query_controller_, IsOff()).WillRepeatedly(Return(false));
  EXPECT_CALL(*mock_query_controller_, GetLensSuggestInputs())
      .WillRepeatedly(ReturnRef(expected_inputs));

  // Act
  auto result = router.GetSuggestInputs();

  // Assert
  EXPECT_TRUE(result.has_value());
  EXPECT_EQ(result->encoded_request_id(), "test_id");
}

TEST_F(LensQueryFlowRouterTest,
       SetSuggestInputsReadyCallback_RoutesToLensQueryController) {
  // Arrange
  EXPECT_CALL(*mock_lens_search_controller_, lens_overlay_query_controller())
      .WillRepeatedly(Return(mock_query_controller_.get()));
  LensQueryFlowRouter router(mock_lens_search_controller_.get());

  // The router checks if inputs are ready before setting the callback.
  lens::proto::LensOverlaySuggestInputs empty_inputs;
  EXPECT_CALL(*mock_query_controller_, IsOff()).WillRepeatedly(Return(false));
  EXPECT_CALL(*mock_query_controller_, GetLensSuggestInputs())
      .WillOnce(ReturnRef(empty_inputs));
  EXPECT_CALL(*mock_query_controller_, SetSuggestInputsReadyCallback(_));

  // Act
  router.SetSuggestInputsReadyCallback(base::DoNothing());
}

TEST_F(LensQueryFlowRouterTest,
       SendContextualTextQuery_RoutesToLensQueryController) {
  // Arrange: Set up and create the router.
  EXPECT_CALL(*mock_lens_search_controller_, lens_overlay_query_controller())
      .WillOnce(Return(mock_query_controller_.get()));
  LensQueryFlowRouter router(mock_lens_search_controller_.get());

  // Arrange: Set up the parameters.
  base::Time query_start_time = base::Time::Now();
  std::string query_text = "test query";
  lens::LensOverlaySelectionType selection_type =
      lens::LensOverlaySelectionType::MULTIMODAL_SUGGEST_TYPEAHEAD;
  std::map<std::string, std::string> additional_params;

  // Assert: Create expectation.
  EXPECT_CALL(*mock_query_controller_,
              SendContextualTextQuery(query_start_time, query_text,
                                      selection_type, additional_params));

  // Act: Call the method.
  router.SendContextualTextQuery(query_start_time, query_text, selection_type,
                                 additional_params,
                                 lens::LensOverlayInvocationSource::kAppMenu);
}

TEST_F(LensQueryFlowRouterTest,
       SendContextualTextQuery_NotEligible_DoesNotSendRequest) {
  // Arrange: Set up and create the router.
  LensQueryFlowRouter router(mock_lens_search_controller_.get());

  // Set eligibility to false.
  auto* test_controller =
      static_cast<TestLensSearchContextualizationController*>(
          contextualization_controller_.get());
  test_controller->SetContextEligible(false);

  // Arrange: Set up the parameters.
  base::Time query_start_time = base::Time::Now();
  std::string query_text = "test query";
  lens::LensOverlaySelectionType selection_type =
      lens::LensOverlaySelectionType::MULTIMODAL_SUGGEST_TYPEAHEAD;
  std::map<std::string, std::string> additional_params;

  // Assert: Expect SendContextualTextQuery to NOT be called.
  EXPECT_CALL(
      *mock_query_controller_,
      SendContextualTextQuery(testing::_, testing::_, testing::_, testing::_))
      .Times(0);

  // Act: Call the method.
  router.SendContextualTextQuery(query_start_time, query_text, selection_type,
                                 additional_params,
                                 lens::LensOverlayInvocationSource::kAppMenu);
}

TEST_F(LensQueryFlowRouterTest,
       SendMultimodalRequest_RoutesToLensQueryController) {
  // Arrange: Set up and create the router.
  EXPECT_CALL(*mock_lens_search_controller_, lens_overlay_query_controller())
      .WillOnce(Return(mock_query_controller_.get()));
  LensQueryFlowRouter router(mock_lens_search_controller_.get());

  // Arrange: Set up the parameters.
  base::Time query_start_time = base::Time::Now();
  auto region = lens::mojom::CenterRotatedBox::New();
  std::string query_text = "test query";
  lens::LensOverlaySelectionType selection_type =
      lens::LensOverlaySelectionType::MULTIMODAL_SEARCH;
  std::map<std::string, std::string> additional_params;
  SkBitmap region_bytes;
  region_bytes.allocN32Pixels(10, 10);

  // Assert: Create expectation.
  EXPECT_CALL(*mock_query_controller_,
              SendMultimodalRequest(query_start_time, _, query_text,
                                    selection_type, additional_params,
                                    OptionalBitmapEquals(region_bytes)));

  // Act: Call the method.
  router.SendMultimodalRequest(query_start_time, std::move(region), query_text,
                               selection_type, additional_params, region_bytes,
                               lens::LensOverlayInvocationSource::kAppMenu);
}

TEST_F(LensQueryFlowRouterTest,
       SendMultimodalRequest_NotEligible_DoesNotSendRequest) {
  // Arrange: Set up and create the router.
  LensQueryFlowRouter router(mock_lens_search_controller_.get());

  // Set eligibility to false.
  auto* test_controller =
      static_cast<TestLensSearchContextualizationController*>(
          contextualization_controller_.get());
  test_controller->SetContextEligible(false);

  // Arrange: Set up the parameters.
  base::Time query_start_time = base::Time::Now();
  auto region = lens::mojom::CenterRotatedBox::New();
  std::string query_text = "test query";
  lens::LensOverlaySelectionType selection_type =
      lens::LensOverlaySelectionType::MULTIMODAL_SEARCH;
  std::map<std::string, std::string> additional_params;
  SkBitmap region_bytes;
  region_bytes.allocN32Pixels(10, 10);

  // Assert: Expect SendMultimodalRequest to NOT be called.
  EXPECT_CALL(*mock_query_controller_,
              SendMultimodalRequest(testing::_, testing::_, testing::_,
                                    testing::_, testing::_, testing::_))
      .Times(0);

  // Act: Call the method.
  router.SendMultimodalRequest(query_start_time, std::move(region), query_text,
                               selection_type, additional_params, region_bytes,
                               lens::LensOverlayInvocationSource::kAppMenu);
}

class LensQueryFlowRouterContextualTaskEnabledTest
    : public LensQueryFlowRouterTest {
 protected:
  void InitFeatureList() override {
    feature_list_.InitWithFeaturesAndParameters(
        {
            {contextual_tasks::kContextualTasksContext, {}},
            {contextual_tasks::kContextualTasks, {}},
        },
        {});
  }

  void SetUp() override {
    LensQueryFlowRouterTest::SetUp();
    PrefService* prefs = profile_->GetPrefs();
    prefs->SetBoolean(lens::prefs::kLensSharingPageScreenshotEnabled, true);
    prefs->SetBoolean(lens::prefs::kLensSharingPageContentEnabled, true);
    AimEligibilityServiceFactory::GetInstance()->SetTestingFactory(
        profile_.get(),
        base::BindRepeating([](content::BrowserContext* context)
                                -> std::unique_ptr<KeyedService> {
          Profile* profile = Profile::FromBrowserContext(context);
          auto aim_service =
              std::make_unique<testing::NiceMock<MockAimEligibilityService>>(
                  CHECK_DEREF(profile->GetPrefs()),
                  /*template_url_service=*/nullptr,
                  /*url_loader_factory=*/nullptr,
                  /*identity_manager=*/nullptr);
          ON_CALL(*aim_service, IsAimEligible()).WillByDefault(Return(true));
          ON_CALL(*aim_service, IsCobrowseEligible())
              .WillByDefault(Return(true));
          ON_CALL(*aim_service, IsCobrowseServerEligible())
              .WillByDefault(Return(true));
          return aim_service;
        }));
    mock_context_controller_ = std::make_unique<
        contextual_search::MockContextualSearchContextController>();
    contextual_tasks::ContextualTasksUiServiceFactory::GetInstance()
        ->SetTestingFactory(
            profile_.get(),
            base::BindRepeating(&CreateMockContextualTasksUiService));
    mock_tab_contextualization_controller_ =
        std::make_unique<MockTabContextualizationController>(
            &mock_tab_interface_);

    ON_CALL(*mock_lens_search_controller_, lens_overlay_controller())
        .WillByDefault(Return(mock_lens_overlay_controller_.get()));
    ON_CALL(*mock_lens_search_controller_, should_route_to_contextual_tasks())
        .WillByDefault(Return(true));
    ON_CALL(*mock_lens_search_controller_, invocation_source())
        .WillByDefault(Return(lens::LensOverlayInvocationSource::kAppMenu));
  }

  void TearDown() override {
    // Controller must be destroyed before the tab interface and user data host.
    mock_tab_contextualization_controller_.reset();
    mock_context_controller_.reset();
    LensQueryFlowRouterTest::TearDown();
  }

  void SetFileInfoWithEligibility(const base::UnguessableToken& file_token,
                                  bool is_eligible) {
    file_info_.upload_status =
        is_eligible ? contextual_search::ContextUploadStatus::kUploadSuccessful
                    : contextual_search::ContextUploadStatus::kValidationFailed;
    EXPECT_CALL(*mock_context_controller_, GetFileInfo(file_token))
        .WillRepeatedly(Return(&file_info_));
  }

  std::unique_ptr<MockTabContextualizationController>
      mock_tab_contextualization_controller_;
  std::unique_ptr<contextual_search::MockContextualSearchContextController>
      mock_context_controller_;
  contextual_search::FileInfo file_info_;
};

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       SendContextualTextQuery_SetsContextualLensSession) {
  // Inject the mock contextualizer dependencies.
  auto mock_service = std::make_unique<
      testing::NiceMock<contextual_tasks::MockContextualTasksService>>();
  auto fake_delegate = std::make_unique<FakeQueryContextualizerDelegate>();

  // Arrange: Set up and create the router.
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());

  auto mock_contextualizer = std::make_unique<MockQueryContextualizer>(
      mock_service.get(), fake_delegate.get());
  ON_CALL(*mock_contextualizer,
          MockContextualizeWithCallbacks(_, _, _, _, _, _))
      .WillByDefault(
          [](const std::optional<base::Uuid>& task_id,
             const std::string& query_text,
             const std::vector<contextual_tasks::QueryContextualizer::TabId>&
                 tabs_to_recontextualize,
             const std::vector<contextual_tasks::QueryContextualizer::TabId>&
                 tabs_to_force_contextualize,
             contextual_tasks::QueryContextualizer::TabProcessedCallback&
                 on_processed_callback,
             contextual_tasks::QueryContextualizer::ContextualizedCallback
                 callback) { std::move(callback).Run(nullptr); });
  auto* mock_contextualizer_ptr = mock_contextualizer.get();
  router.SetQueryContextualizerForTesting(std::move(mock_contextualizer));

  // Mock StartQueryFlow on mock_query_controller_ to avoid real network calls.
  EXPECT_CALL(*mock_lens_search_controller_, lens_overlay_query_controller())
      .WillRepeatedly(Return(mock_query_controller_.get()));

  // Mock CreateContextToken to return a known token.
  base::UnguessableToken expected_token = base::UnguessableToken::Create();
  EXPECT_CALL(*router.mock_session_handle(), CreateContextToken())
      .WillRepeatedly(Return(expected_token));

  SkBitmap screenshot;
  screenshot.allocN32Pixels(10, 10);
  GURL example_url("https://example.com");

  // Call StartQueryFlow to generate the token.
  router.StartQueryFlow(screenshot, screenshot, example_url, "Title", {}, {},
                        lens::MimeType::kAnnotatedPageContent, std::nullopt,
                        1.0f, base::TimeTicks::Now());

  // Mock GetFileInfo to return a valid FileInfo to avoid early return.
  contextual_search::FileInfo file_info;
  file_info.tab_session_id = SessionID::FromSerializedValue(123);

  EXPECT_CALL(*mock_context_controller_, GetFileInfo(expected_token))
      .WillRepeatedly(testing::Return(&file_info));

  // Call `SendContextualTextQuery`.
  // MockContextualizeWithCallbacks is expected to be called.
  EXPECT_CALL(*mock_contextualizer_ptr,
              MockContextualizeWithCallbacks(_, _, _, _, _, _))
      .WillOnce(
          [&](const std::optional<base::Uuid>& task_id,
              const std::string& query_text,
              const std::vector<contextual_tasks::QueryContextualizer::TabId>&
                  tabs_to_recontextualize,
              const std::vector<contextual_tasks::QueryContextualizer::TabId>&
                  tabs_to_force_contextualize,
              contextual_tasks::QueryContextualizer::TabProcessedCallback&
                  on_processed,
              contextual_tasks::QueryContextualizer::ContextualizedCallback
                  cb) {
            // Call on_processed to simulate tab context added!
            on_processed.Run(123);  // Just pass a dummy tab ID!
            // And then call the final callback with a transient weak pointer!
            base::WeakPtrFactory<
                contextual_search::MockContextualSearchSessionHandle>
                weak_factory(router.mock_session_handle());
            std::move(cb).Run(weak_factory.GetWeakPtr());
          });

  router.SendContextualTextQuery(
      base::Time::Now(), "test query",
      lens::LensOverlaySelectionType::MULTIMODAL_SUGGEST_TYPEAHEAD, {},
      lens::LensOverlayInvocationSource::kAppMenu);

  // Assert: Verify that the boolean flag was set on the session handle.
  EXPECT_TRUE(router.mock_session_handle()->is_contextual_lens_session());
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       StartQueryFlow_RoutesToContextualTasks) {
  lens::GrantLensOverlayNeededPermissions(profile_.get());

  // Arrange: Set up and create the router.
  EXPECT_CALL(*mock_lens_search_controller_,
              lens_search_contextualization_controller())
      .WillOnce(Return(contextualization_controller_.get()));
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());

  GURL example_url("https://example.com");
  std::string page_title = "Title";
  lens::MimeType primary_content_type = lens::MimeType::kAnnotatedPageContent;
  float ui_scale_factor = 1.0f;
  base::TimeTicks invocation_time = base::TimeTicks::Now();

  // Arrange: Create expected contextual input data.
  lens::ContextualInputData expected_input_data;
  expected_input_data.tab_session_id = SessionID::InvalidValue();
  expected_input_data.page_url = example_url;
  expected_input_data.page_title = page_title;
  expected_input_data.primary_content_type = primary_content_type;
  expected_input_data.viewport_screenshot = router.GetViewportScreenshot();
  expected_input_data.pdf_current_page = std::nullopt;
  expected_input_data.is_page_context_eligible = true;
  expected_input_data.upload_type = lens::LensOverlayContextualInputUploadType::
      CONTEXTUAL_INPUT_UPLOAD_TYPE_CONTEXTUAL_SEARCHBOX_INITIAL_QUERY;
  expected_input_data.context_input = std::vector<lens::ContextualInput>();

  // TODO(crbug.com/463400248): Use contextual tasks image upload config params
  // for Lens requests.
  // Arrange: Create expected image encoding options..
  auto image_upload_config =
      ntp_composebox::FeatureConfig::Get().config.composebox().image_upload();
  lens::ImageEncodingOptions expected_image_options{
      .max_size = image_upload_config.downscale_max_image_size(),
      .max_height = image_upload_config.downscale_max_image_height(),
      .max_width = image_upload_config.downscale_max_image_width(),
      .compression_quality = image_upload_config.image_compression_quality()};

  // Assert: Create expectation.
  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(
                  _, ContextualInputDataMatches(expected_input_data),
                  ImageEncodingOptionsMatches(expected_image_options)));
  // Assert: Expect NotifyResultsPanelOpened to not be called.
  EXPECT_CALL(*mock_lens_overlay_controller_, NotifyResultsPanelOpened())
      .Times(0);

  // Act: Start query flow.
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, page_title,
                        {}, {}, primary_content_type, std::nullopt,
                        ui_scale_factor, invocation_time);
}

TEST_F(
    LensQueryFlowRouterContextualTaskEnabledTest,
    StartQueryFlow_RoutesToContextualTasks_OnlyViewport_WhenContextualSearchboxDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      lens::features::kLensOverlayContextualSearchbox);

  // Arrange: Set up and create the router.
  EXPECT_CALL(*mock_lens_search_controller_,
              lens_search_contextualization_controller())
      .WillOnce(Return(contextualization_controller_.get()));
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());

  GURL example_url("https://example.com");
  std::string page_title = "Title";
  lens::MimeType primary_content_type = lens::MimeType::kAnnotatedPageContent;
  float ui_scale_factor = 1.0f;
  base::TimeTicks invocation_time = base::TimeTicks::Now();

  // Arrange: Create expected contextual input data (viewport only).
  lens::ContextualInputData expected_input_data;
  expected_input_data.page_url = std::nullopt;
  expected_input_data.page_title = std::nullopt;
  expected_input_data.primary_content_type = lens::MimeType::kImage;
  expected_input_data.viewport_screenshot = router.GetViewportScreenshot();
  expected_input_data.pdf_current_page = std::nullopt;
  expected_input_data.is_page_context_eligible = true;
  expected_input_data.upload_type = lens::LensOverlayContextualInputUploadType::
      CONTEXTUAL_INPUT_UPLOAD_TYPE_CONTEXTUAL_SEARCHBOX_INITIAL_QUERY;
  expected_input_data.context_input = std::vector<lens::ContextualInput>();

  auto image_upload_config =
      ntp_composebox::FeatureConfig::Get().config.composebox().image_upload();
  lens::ImageEncodingOptions expected_image_options{
      .max_size = image_upload_config.downscale_max_image_size(),
      .max_height = image_upload_config.downscale_max_image_height(),
      .max_width = image_upload_config.downscale_max_image_width(),
      .compression_quality = image_upload_config.image_compression_quality()};

  // Assert: Create expectation.
  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(
                  _, ContextualInputDataMatches(expected_input_data),
                  ImageEncodingOptionsMatches(expected_image_options)));

  // Act: Start query flow.
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, page_title,
                        {}, {}, primary_content_type, std::nullopt,
                        ui_scale_factor, invocation_time);
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       ShouldPopulateFullPageContext_PermissionsGranted_ReturnsTrue) {
  lens::GrantLensOverlayNeededPermissions(profile_.get());
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());
  EXPECT_TRUE(router.ShouldPopulateFullPageContext());
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       ShouldPopulateFullPageContext_PermissionsNotGranted_ReturnsFalse) {
  profile_->GetPrefs()->SetBoolean(lens::prefs::kLensSharingPageContentEnabled,
                                   false);
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());
  EXPECT_FALSE(router.ShouldPopulateFullPageContext());
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       ShouldPopulateFullPageContext_OmniboxPopupButton_ReturnsFalse) {
  SignInUser();
  lens::GrantLensOverlayNeededPermissions(profile_.get());
  EXPECT_CALL(*mock_lens_search_controller_, invocation_source())
      .WillRepeatedly(
          Return(lens::LensOverlayInvocationSource::kOmniboxPopupButton));
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(),
                        GURL("https://example.com"), "Title", {}, {},
                        lens::MimeType::kAnnotatedPageContent, std::nullopt,
                        1.0f, base::TimeTicks::Now());
  EXPECT_EQ(router.context_upload_mode(),
            LensQueryFlowRouter::ContextUploadMode::kSelectedRegionOnly);
  EXPECT_FALSE(router.ShouldPopulateFullPageContext());
}

TEST_F(
    LensQueryFlowRouterContextualTaskEnabledTest,
    StartQueryFlow_RoutesToContextualTasks_SelectedRegionOnly_WhenOmniboxPopupButtonSource) {
  SignInUser();
  lens::GrantLensOverlayNeededPermissions(profile_.get());
  // Arrange: Set up invocation source to kOmniboxPopupButton.
  EXPECT_CALL(*mock_lens_search_controller_, invocation_source())
      .WillRepeatedly(
          Return(lens::LensOverlayInvocationSource::kOmniboxPopupButton));
  EXPECT_CALL(*mock_lens_search_controller_,
              lens_search_contextualization_controller())
      .Times(0);

  // Arrange: Set up and create the router.
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());

  GURL example_url("https://example.com");
  std::string page_title = "Title";
  lens::MimeType primary_content_type = lens::MimeType::kAnnotatedPageContent;
  float ui_scale_factor = 1.0f;
  base::TimeTicks invocation_time = base::TimeTicks::Now();

  // Arrange: Create some page content.
  std::vector<uint8_t> bytes = {1, 2, 3};
  std::vector<lens::PageContent> page_contents;
  page_contents.emplace_back(bytes, lens::MimeType::kPlainText);

  // Act: Start query flow.
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, page_title,
                        {}, page_contents, primary_content_type, std::nullopt,
                        ui_scale_factor, invocation_time);
  EXPECT_EQ(router.context_upload_mode(),
            LensQueryFlowRouter::ContextUploadMode::kSelectedRegionOnly);
}

TEST_F(
    LensQueryFlowRouterContextualTaskEnabledTest,
    StartQueryFlow_RoutesToContextualTasks_SelectedRegionOnly_WhenImageSearchNonBlockingNotice) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {lens::features::kLensOverlayNonBlockingPrivacyNotice,
       lens::features::kLensOverlayNonBlockingPrivacyNoticeForImageSearch},
      {});
  SignInUser();
  // Image search routes to selected region only regardless of permission state.
  profile_->GetPrefs()->SetBoolean(
      lens::prefs::kLensSharingPageScreenshotEnabled, true);
  profile_->GetPrefs()->SetBoolean(lens::prefs::kLensSharingPageContentEnabled,
                                   true);

  // Arrange: Set up invocation source to kContentAreaContextMenuImage.
  EXPECT_CALL(*mock_lens_search_controller_, invocation_source())
      .WillRepeatedly(Return(
          lens::LensOverlayInvocationSource::kContentAreaContextMenuImage));
  EXPECT_CALL(*mock_lens_search_controller_,
              lens_search_contextualization_controller())
      .Times(0);

  // Arrange: Set up and create the router.
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());

  GURL example_url("https://example.com");
  std::string page_title = "Title";
  lens::MimeType primary_content_type = lens::MimeType::kAnnotatedPageContent;
  float ui_scale_factor = 1.0f;
  base::TimeTicks invocation_time = base::TimeTicks::Now();

  // Arrange: Create some page content.
  std::vector<uint8_t> bytes = {1, 2, 3};
  std::vector<lens::PageContent> page_contents;
  page_contents.emplace_back(bytes, lens::MimeType::kPlainText);

  // Act: Start query flow.
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, page_title,
                        {}, page_contents, primary_content_type, std::nullopt,
                        ui_scale_factor, invocation_time);
  EXPECT_EQ(router.context_upload_mode(),
            LensQueryFlowRouter::ContextUploadMode::kSelectedRegionOnly);
  EXPECT_FALSE(router.ShouldPopulateFullPageContext());
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       ShouldPopulateFullPageContext_UpdatedEntryPoints_ReturnsFalse) {
  base::test::ScopedFeatureList feature_list{
      contextual_tasks::kContextualTasksUpdatedEntryPoints};
  SignInUser();
  lens::GrantLensOverlayNeededPermissions(profile_.get());
  for (auto source :
       {lens::LensOverlayInvocationSource::kContentAreaContextMenuPage,
        lens::LensOverlayInvocationSource::kAppMenu,
        lens::LensOverlayInvocationSource::kToolbar}) {
    EXPECT_CALL(*mock_lens_search_controller_, invocation_source())
        .WillRepeatedly(Return(source));
    TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                   mock_context_controller_.get(),
                                   profile_.get());
    router.StartQueryFlow(router.GetViewportScreenshot(),
                          router.GetViewportScreenshot(),
                          GURL("https://example.com"), "Title", {}, {},
                          lens::MimeType::kAnnotatedPageContent, std::nullopt,
                          1.0f, base::TimeTicks::Now());
    EXPECT_EQ(router.context_upload_mode(),
              LensQueryFlowRouter::ContextUploadMode::kSelectedRegionOnly);
    EXPECT_FALSE(router.ShouldPopulateFullPageContext());
  }
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       ShouldPopulateFullPageContext_UpdatedEntryPointsDisabled_ReturnsTrue) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      contextual_tasks::kContextualTasksUpdatedEntryPoints);
  SignInUser();
  lens::GrantLensOverlayNeededPermissions(profile_.get());
  for (auto source :
       {lens::LensOverlayInvocationSource::kContentAreaContextMenuPage,
        lens::LensOverlayInvocationSource::kAppMenu,
        lens::LensOverlayInvocationSource::kToolbar}) {
    EXPECT_CALL(*mock_lens_search_controller_, invocation_source())
        .WillRepeatedly(Return(source));
    TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                   mock_context_controller_.get(),
                                   profile_.get());
    EXPECT_TRUE(router.ShouldPopulateFullPageContext());
  }
}

TEST_F(
    LensQueryFlowRouterContextualTaskEnabledTest,
    StartQueryFlow_RoutesToContextualTasks_SelectedRegionOnly_WhenUpdatedEntryPointsEnabled) {
  base::test::ScopedFeatureList feature_list{
      contextual_tasks::kContextualTasksUpdatedEntryPoints};
  SignInUser();
  lens::GrantLensOverlayNeededPermissions(profile_.get());
  for (auto source :
       {lens::LensOverlayInvocationSource::kContentAreaContextMenuPage,
        lens::LensOverlayInvocationSource::kAppMenu,
        lens::LensOverlayInvocationSource::kToolbar}) {
    EXPECT_CALL(*mock_lens_search_controller_, invocation_source())
        .WillRepeatedly(Return(source));
    EXPECT_CALL(*mock_lens_search_controller_,
                lens_search_contextualization_controller())
        .Times(0);
    TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                   mock_context_controller_.get(),
                                   profile_.get());

    std::vector<uint8_t> bytes = {1, 2, 3};
    std::vector<lens::PageContent> page_contents;
    page_contents.push_back({bytes, lens::MimeType::kPlainText});

    router.StartQueryFlow(router.GetViewportScreenshot(),
                          router.GetViewportScreenshot(),
                          GURL("https://example.com"), "Title", {},
                          page_contents, lens::MimeType::kAnnotatedPageContent,
                          std::nullopt, 1.0f, base::TimeTicks::Now());
    EXPECT_EQ(router.context_upload_mode(),
              LensQueryFlowRouter::ContextUploadMode::kSelectedRegionOnly);
  }
}

TEST_F(
    LensQueryFlowRouterContextualTaskEnabledTest,
    StartQueryFlow_RoutesToContextualTasks_OnlyViewport_WhenComposeboxSource) {
  lens::GrantLensOverlayNeededPermissions(profile_.get());

  // Arrange: Set up invocation source to composebox.
  EXPECT_CALL(*mock_lens_search_controller_, invocation_source())
      .WillRepeatedly(Return(
          lens::LensOverlayInvocationSource::kContextualTasksComposebox));

  // Arrange: Set up and create the router.
  EXPECT_CALL(*mock_lens_search_controller_,
              lens_search_contextualization_controller())
      .WillOnce(Return(contextualization_controller_.get()));
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());

  GURL example_url("https://example.com");
  std::string page_title = "Title";
  lens::MimeType primary_content_type = lens::MimeType::kAnnotatedPageContent;
  float ui_scale_factor = 1.0f;
  base::TimeTicks invocation_time = base::TimeTicks::Now();

  // Arrange: Create some page content.
  std::vector<uint8_t> bytes = {1, 2, 3};
  std::vector<lens::PageContent> page_contents;
  page_contents.emplace_back(bytes, lens::MimeType::kPlainText);

  // Arrange: Create expected contextual input data.
  lens::ContextualInputData expected_input_data;
  // Expect empty page URL, title, and tab session ID because we only upload
  // viewport.
  expected_input_data.tab_session_id = std::nullopt;
  expected_input_data.page_url = std::nullopt;
  expected_input_data.page_title = std::nullopt;
  // Expect kImage because we only upload viewport.
  expected_input_data.primary_content_type = lens::MimeType::kImage;
  expected_input_data.viewport_screenshot = router.GetViewportScreenshot();
  expected_input_data.pdf_current_page = std::nullopt;
  expected_input_data.is_page_context_eligible = true;
  expected_input_data.upload_type = lens::LensOverlayContextualInputUploadType::
      CONTEXTUAL_INPUT_UPLOAD_TYPE_CONTEXTUAL_SEARCHBOX_INITIAL_QUERY;
  // Expect empty context input.
  expected_input_data.context_input = std::vector<lens::ContextualInput>();

  // Assert: Create expectation.
  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(
                  _, ContextualInputDataMatches(expected_input_data), _));

  // Act: Start query flow.
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, page_title,
                        {}, page_contents, primary_content_type, std::nullopt,
                        ui_scale_factor, invocation_time);
  EXPECT_EQ(router.context_upload_mode(),
            LensQueryFlowRouter::ContextUploadMode::kViewportOnly);
  EXPECT_FALSE(router.ShouldPopulateFullPageContext());
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       SendTextOnlyQuery_NotEligible_RoutesToContextualTasks) {
  // Arrange: Set up and create the router.
  EXPECT_CALL(*mock_lens_search_controller_,
              lens_search_contextualization_controller())
      .WillRepeatedly(Return(contextualization_controller_.get()));
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());

  // Initialize session handle and token via StartQueryFlow.
  base::UnguessableToken file_token = base::UnguessableToken::Create();
  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*router.mock_session_handle(), CreateContextToken())
      .WillOnce(Return(file_token));
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(_, _, _));

  GURL example_url("https://example.com");
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, "Title",
                        {}, {}, lens::MimeType::kAnnotatedPageContent,
                        std::nullopt, 1.0f, base::TimeTicks::Now());

  // Mock GetFileInfo to return validation failed status.
  SetFileInfoWithEligibility(file_token, /*is_eligible=*/false);

  // Arrange: Set up the parameters.
  base::Time query_start_time = base::Time::Now();
  std::string query_text = "test query";
  lens::LensOverlaySelectionType selection_type =
      lens::LensOverlaySelectionType::TRANSLATE_CHIP;
  std::map<std::string, std::string> additional_params;

  // Assert: Expect NotifyResultsPanelOpened to be called.
  EXPECT_CALL(*mock_lens_overlay_controller_, NotifyResultsPanelOpened())
      .Times(1);

  // Assert: Expect StartTaskUiInSidePanelWithErrorPage to be called.
  auto* service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          profile_.get()));
  EXPECT_CALL(*service,
              StartTaskUiInSidePanelWithErrorPage(
                  mock_browser_window_interface_.get(), &mock_tab_interface_,
                  testing::Pointer(router.mock_session_handle()), testing::_))
      .WillOnce(
          [&router](
              BrowserWindowInterface*, tabs::TabInterface*,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                  handle,
              omnibox::ChromeAimEntryPoint entry_point) {
            router.SetTransferredSessionHandle(std::move(handle));
          });

  // Assert: Expect CreateSearchUrl to NOT be called.
  EXPECT_CALL(*router.mock_session_handle(), CreateSearchUrl(_, _)).Times(0);

  // Act: Call the method.
  router.SendTextOnlyQuery(query_start_time, query_text, selection_type,
                           additional_params,
                           lens::LensOverlayInvocationSource::kAppMenu);
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       SendContextualTextQuery_NotEligible_RoutesToContextualTasks) {
  // Arrange: Set up and create the router.
  EXPECT_CALL(*mock_lens_search_controller_,
              lens_search_contextualization_controller())
      .WillRepeatedly(Return(contextualization_controller_.get()));
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());

  // Initialize session handle and token via StartQueryFlow.
  base::UnguessableToken file_token = base::UnguessableToken::Create();
  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*router.mock_session_handle(), CreateContextToken())
      .WillOnce(Return(file_token));
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(_, _, _));

  GURL example_url("https://example.com");
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, "Title",
                        {}, {}, lens::MimeType::kAnnotatedPageContent,
                        std::nullopt, 1.0f, base::TimeTicks::Now());

  // Mock GetFileInfo to return validation failed status.
  SetFileInfoWithEligibility(file_token, /*is_eligible=*/false);

  // Arrange: Set up the parameters.
  base::Time query_start_time = base::Time::Now();
  std::string query_text = "test query";
  lens::LensOverlaySelectionType selection_type =
      lens::LensOverlaySelectionType::MULTIMODAL_SUGGEST_TYPEAHEAD;
  std::map<std::string, std::string> additional_params;

  // Assert: Expect NotifyResultsPanelOpened to be called.
  EXPECT_CALL(*mock_lens_overlay_controller_, NotifyResultsPanelOpened())
      .Times(1);

  // Assert: Expect StartTaskUiInSidePanelWithErrorPage to be called.
  auto* service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          profile_.get()));
  EXPECT_CALL(*service,
              StartTaskUiInSidePanelWithErrorPage(
                  mock_browser_window_interface_.get(), &mock_tab_interface_,
                  testing::Pointer(router.mock_session_handle()), testing::_))
      .WillOnce(
          [&router](
              BrowserWindowInterface*, tabs::TabInterface*,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                  handle,
              omnibox::ChromeAimEntryPoint entry_point) {
            router.SetTransferredSessionHandle(std::move(handle));
          });

  // Assert: Expect CreateSearchUrl to NOT be called.
  EXPECT_CALL(*router.mock_session_handle(), CreateSearchUrl(_, _)).Times(0);

  // Act: Call the method.
  router.SendContextualTextQuery(query_start_time, query_text, selection_type,
                                 additional_params,
                                 lens::LensOverlayInvocationSource::kAppMenu);
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       SendMultimodalRequest_NotEligible_RoutesToContextualTasks) {
  // Arrange: Set up and create the router.
  EXPECT_CALL(*mock_lens_search_controller_,
              lens_search_contextualization_controller())
      .WillRepeatedly(Return(contextualization_controller_.get()));
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());

  // Initialize session handle and token via StartQueryFlow.
  base::UnguessableToken file_token = base::UnguessableToken::Create();
  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*router.mock_session_handle(), CreateContextToken())
      .WillOnce(Return(file_token));
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(_, _, _));

  GURL example_url("https://example.com");
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, "Title",
                        {}, {}, lens::MimeType::kAnnotatedPageContent,
                        std::nullopt, 1.0f, base::TimeTicks::Now());

  // Mock GetFileInfo to return validation failed status.
  SetFileInfoWithEligibility(file_token, /*is_eligible=*/false);

  // Arrange: Set up the parameters.
  base::Time query_start_time = base::Time::Now();
  auto region = lens::mojom::CenterRotatedBox::New();
  std::string query_text = "test query";
  lens::LensOverlaySelectionType selection_type =
      lens::LensOverlaySelectionType::MULTIMODAL_SEARCH;
  std::map<std::string, std::string> additional_params;
  SkBitmap region_bytes;
  region_bytes.allocN32Pixels(10, 10);

  // Assert: Expect NotifyResultsPanelOpened to be called.
  EXPECT_CALL(*mock_lens_overlay_controller_, NotifyResultsPanelOpened())
      .Times(1);

  // Assert: Expect StartTaskUiInSidePanelWithErrorPage to be called.
  auto* service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          profile_.get()));
  EXPECT_CALL(*service,
              StartTaskUiInSidePanelWithErrorPage(
                  mock_browser_window_interface_.get(), &mock_tab_interface_,
                  testing::Pointer(router.mock_session_handle()), testing::_))
      .WillOnce(
          [&router](
              BrowserWindowInterface*, tabs::TabInterface*,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                  handle,
              omnibox::ChromeAimEntryPoint entry_point) {
            router.SetTransferredSessionHandle(std::move(handle));
          });

  // Assert: Expect CreateSearchUrl to NOT be called.
  EXPECT_CALL(*router.mock_session_handle(), CreateSearchUrl(_, _)).Times(0);

  // Act: Call the method.
  router.SendMultimodalRequest(query_start_time, std::move(region), query_text,
                               selection_type, additional_params, region_bytes,
                               lens::LensOverlayInvocationSource::kAppMenu);
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       SendRegionSearch_RoutesToContextualTasks) {
  // Arrange: Set up and create the router.
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());
  router.SetTabContextualizationController(
      mock_tab_contextualization_controller_.get());

  // Arrange: Set up the parameters.
  base::Time query_start_time = base::Time::Now();
  auto region = lens::mojom::CenterRotatedBox::New();
  lens::LensOverlaySelectionType selection_type =
      lens::LensOverlaySelectionType::REGION_SEARCH;
  std::map<std::string, std::string> additional_params;
  additional_params["lns_fp"] = "1";
  additional_params["lns_mode"] = "un";
  additional_params["plla"] = "0";
  base::UnguessableToken file_token = base::UnguessableToken::Create();

  SkBitmap region_bytes;
  region_bytes.allocN32Pixels(10, 10);

  // Assert: Expect NotifyResultsPanelOpened to be called.
  EXPECT_CALL(*mock_lens_overlay_controller_, NotifyResultsPanelOpened())
      .Times(1);

  // Mock GetFileInfo to return valid status so IsActiveTabContextEligible
  // returns true.
  SetFileInfoWithEligibility(file_token, /*is_eligible=*/true);

  // Arrange: Create expected request info.
  auto expected_request_info = std::make_unique<CreateSearchUrlRequestInfo>();
  expected_request_info->search_url_type = contextual_search::
      ContextualSearchContextController::SearchUrlType::kStandard;
  expected_request_info->query_start_time = query_start_time;
  expected_request_info->lens_overlay_selection_type = selection_type;
  lens::AppendLensOverlaySidePanelParams(additional_params, router.gen204_id(),
                                         /*has_text=*/false,
                                         /*has_image=*/true);
  expected_request_info->additional_params = additional_params;
  expected_request_info->image_crop = lens::ImageCrop();
  expected_request_info->aim_entry_point =
      omnibox::DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT;
  expected_request_info->file_tokens.push_back(file_token);

  // Assert: Create expectation to call CreateSearchUrl. We also expect a call
  // to open the side panel, but that is harder to mock, so we omit it for now.
  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*router.mock_session_handle(), CreateContextToken())
      .WillOnce(Return(file_token));
  // StartTabContextUploadFlow is called as part of UploadContextualInputData.
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(_, _, _));

  GURL example_url("https://example.com");
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, "Title",
                        {}, {}, lens::MimeType::kAnnotatedPageContent,
                        std::nullopt, 1.0f, base::TimeTicks::Now());
  expected_request_info->additional_params["plla"] =
      base::NumberToString(router.gen204_id());
  EXPECT_CALL(
      *router.mock_session_handle(),
      CreateSearchUrl(
          CreateSearchUrlRequestInfoMatches(expected_request_info.get()), _))
      .WillOnce(base::test::RunOnceCallback<1>(
          GURL("https://www.google.com/search?q=test")));
  auto* service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          profile_.get()));
  // Clear the mock session handle when the side panel is opened to avoid a
  // dangling pointer.
  EXPECT_CALL(*service,
              InitSidePanelWithGhostLoader(
                  mock_browser_window_interface_.get(), &mock_tab_interface_,
                  testing::Pointer(router.mock_session_handle()), testing::_))
      .WillOnce(
          [&router](
              BrowserWindowInterface*, tabs::TabInterface*,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                  handle,
              omnibox::ChromeAimEntryPoint entry_point) {
            router.SetTransferredSessionHandle(std::move(handle));
          });

  EXPECT_CALL(*service,
              StartTaskUiInSidePanelImpl(
                  mock_browser_window_interface_.get(), &mock_tab_interface_,
                  GURL("https://www.google.com/search?q=test"),
                  testing::IsNull(), testing::_))
      .Times(1);

  // Act: Call the method.
  router.SendRegionSearch(query_start_time, std::move(region), selection_type,
                          additional_params, region_bytes,
                          lens::LensOverlayInvocationSource::kAppMenu);
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       SendRegionSearch_SelectedRegionOnly_RemapsTextCoordinates) {
  SignInUser();
  lens::GrantLensOverlayNeededPermissions(profile_.get());
  // Arrange: Set up invocation source to kOmniboxPopupButton (selected region
  // only).
  EXPECT_CALL(*mock_lens_search_controller_, invocation_source())
      .WillRepeatedly(
          Return(lens::LensOverlayInvocationSource::kOmniboxPopupButton));

  EXPECT_CALL(*mock_lens_search_controller_,
              lens_search_contextualization_controller())
      .WillRepeatedly(Return(contextualization_controller_.get()));
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());
  router.SetTabContextualizationController(
      mock_tab_contextualization_controller_.get());

  base::UnguessableToken file_token = base::UnguessableToken::Create();
  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*router.mock_session_handle(), CreateContextToken())
      .WillRepeatedly(Return(file_token));
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(_, _, _));

  GURL example_url("https://example.com");
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, "Title",
                        {}, {}, lens::MimeType::kAnnotatedPageContent,
                        std::nullopt, 1.0f, base::TimeTicks::Now());
  EXPECT_EQ(router.context_upload_mode(),
            LensQueryFlowRouter::ContextUploadMode::kSelectedRegionOnly);

  // Arrange: Region selection in the viewport.
  auto region = lens::mojom::CenterRotatedBox::New();
  region->box = gfx::RectF(0.6f, 0.4f, 0.2f, 0.2f);
  region->coordinate_type =
      lens::mojom::CenterRotatedBox_CoordinateType::kNormalized;

  base::OnceCallback<void(lens::LensOverlayInteractionResponse)>
      captured_interaction_callback;

  auto* service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          profile_.get()));
  EXPECT_CALL(*service,
              InitSidePanelWithGhostLoader(
                  mock_browser_window_interface_.get(), &mock_tab_interface_,
                  testing::Pointer(router.mock_session_handle()), testing::_))
      .WillOnce(
          [&router](
              BrowserWindowInterface*, tabs::TabInterface*,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                  handle,
              omnibox::ChromeAimEntryPoint entry_point) {
            router.SetTransferredSessionHandle(std::move(handle));
          });

  EXPECT_CALL(*router.mock_session_handle(), CreateSearchUrl(_, _))
      .WillOnce([&](std::unique_ptr<CreateSearchUrlRequestInfo> request_info,
                    base::OnceCallback<void(GURL)> callback) {
        // Assert: image_crop sent to server has 0.5, 0.5, 1.0, 1.0.
        EXPECT_TRUE(request_info->image_crop.has_value());
        EXPECT_FLOAT_EQ(
            request_info->image_crop->zoomed_crop().crop().center_x(), 0.5f);
        EXPECT_FLOAT_EQ(
            request_info->image_crop->zoomed_crop().crop().center_y(), 0.5f);
        EXPECT_FLOAT_EQ(request_info->image_crop->zoomed_crop().crop().width(),
                        1.0f);
        EXPECT_FLOAT_EQ(request_info->image_crop->zoomed_crop().crop().height(),
                        1.0f);
        EXPECT_FLOAT_EQ(request_info->image_crop->zoomed_crop().zoom(), 1.0f);
        EXPECT_EQ(request_info->image_crop->zoomed_crop().parent_width(), 10);
        EXPECT_EQ(request_info->image_crop->zoomed_crop().parent_height(), 10);

        captured_interaction_callback =
            std::move(request_info->interaction_response_callback);
      });

  SkBitmap region_bytes;
  region_bytes.allocN32Pixels(10, 10);
  router.SendRegionSearch(
      base::Time::Now(), std::move(region),
      lens::LensOverlaySelectionType::REGION_SEARCH, {}, region_bytes,
      lens::LensOverlayInvocationSource::kOmniboxPopupButton);

  ASSERT_TRUE(captured_interaction_callback);

  // Arrange: Server response with word in center of cropped image (0.5, 0.5).
  lens::LensOverlayInteractionResponse server_response;
  auto* text = server_response.mutable_text();
  text->set_content_language("en");
  auto* paragraph = text->mutable_text_layout()->add_paragraphs();
  auto* line = paragraph->add_lines();
  auto* word = line->add_words();
  word->set_plain_text("hello");
  auto* word_box = word->mutable_geometry()->mutable_bounding_box();
  word_box->set_center_x(0.5f);
  word_box->set_center_y(0.5f);
  word_box->set_width(0.5f);
  word_box->set_height(0.5f);
  word_box->set_coordinate_type(lens::CoordinateType::NORMALIZED);

  // Assert: HandleInteractionResponse maps word box to viewport space:
  // origin_x = 0.6 - 0.2/2 = 0.5. center_x = 0.5 + 0.5 * 0.2 = 0.6.
  // origin_y = 0.4 - 0.2/2 = 0.3. center_y = 0.3 + 0.5 * 0.2 = 0.4.
  // width = 0.5 * 0.2 = 0.1.
  // height = 0.5 * 0.2 = 0.1.
  EXPECT_CALL(*mock_lens_search_controller_, HandleInteractionResponse(_))
      .WillOnce([](lens::mojom::TextPtr response_text) {
        ASSERT_TRUE(response_text);
        ASSERT_EQ(response_text->text_layout->paragraphs.size(), 1u);
        ASSERT_EQ(response_text->text_layout->paragraphs[0]->lines.size(), 1u);
        ASSERT_EQ(
            response_text->text_layout->paragraphs[0]->lines[0]->words.size(),
            1u);
        const auto& word_mojo =
            response_text->text_layout->paragraphs[0]->lines[0]->words[0];
        EXPECT_NEAR(word_mojo->geometry->bounding_box->box.x(), 0.6f, 0.001f);
        EXPECT_NEAR(word_mojo->geometry->bounding_box->box.y(), 0.4f, 0.001f);
        EXPECT_NEAR(word_mojo->geometry->bounding_box->box.width(), 0.1f,
                    0.001f);
        EXPECT_NEAR(word_mojo->geometry->bounding_box->box.height(), 0.1f,
                    0.001f);
      });

  std::move(captured_interaction_callback).Run(server_response);
}

// Regression test for b/578839213. In selected-region-only mode, each region
// selection starts a new context upload. If a second region selection happens
// while the first selection's search URL request is still pending, the new
// upload fails the stale request, which runs its callback with an empty URL.
// The router must ignore the empty URL and only open the side panel for the
// newest request.
TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       SendRegionSearch_SelectedRegionOnly_SupersededRequestIsIgnored) {
  SignInUser();
  lens::GrantLensOverlayNeededPermissions(profile_.get());
  // Arrange: Set up invocation source to kOmniboxPopupButton (selected region
  // only).
  EXPECT_CALL(*mock_lens_search_controller_, invocation_source())
      .WillRepeatedly(
          Return(lens::LensOverlayInvocationSource::kOmniboxPopupButton));
  EXPECT_CALL(*mock_lens_search_controller_,
              lens_search_contextualization_controller())
      .WillRepeatedly(Return(contextualization_controller_.get()));
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());
  router.SetTabContextualizationController(
      mock_tab_contextualization_controller_.get());

  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*router.mock_session_handle(), CreateContextToken())
      .WillRepeatedly(Return(base::UnguessableToken::Create()));

  GURL example_url("https://example.com");
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, "Title",
                        {}, {}, lens::MimeType::kAnnotatedPageContent,
                        std::nullopt, 1.0f, base::TimeTicks::Now());
  ASSERT_EQ(router.context_upload_mode(),
            LensQueryFlowRouter::ContextUploadMode::kSelectedRegionOnly);

  auto* service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          profile_.get()));
  EXPECT_CALL(*service,
              InitSidePanelWithGhostLoader(
                  mock_browser_window_interface_.get(), &mock_tab_interface_,
                  testing::Pointer(router.mock_session_handle()), testing::_))
      .WillOnce(
          [&router](
              BrowserWindowInterface*, tabs::TabInterface*,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                  handle,
              omnibox::ChromeAimEntryPoint entry_point) {
            router.SetTransferredSessionHandle(std::move(handle));
          });

  // Arrange: The first region selection's search URL request stays pending,
  // as it does while its context upload is still in flight. The second
  // request completes with a valid URL.
  const GURL search_url("https://www.google.com/search?q=second");
  base::OnceCallback<void(GURL)> stale_callback;
  EXPECT_CALL(*router.mock_session_handle(), CreateSearchUrl(_, _))
      .WillOnce([&stale_callback](
                    std::unique_ptr<CreateSearchUrlRequestInfo> request_info,
                    base::OnceCallback<void(GURL)> callback) {
        stale_callback = std::move(callback);
      })
      .WillOnce(base::test::RunOnceCallback<1>(search_url));

  // Arrange: Starting the second region selection's context upload fails the
  // stale pending request with an empty URL, as ComposeboxQueryController
  // does in StartFileUploadFlow.
  EXPECT_CALL(*router.mock_session_handle(), StartTabContextUploadFlow(_, _, _))
      .WillOnce(testing::Return())
      .WillOnce([&stale_callback](
                    const base::UnguessableToken& file_token,
                    std::unique_ptr<lens::ContextualInputData> input_data,
                    std::optional<lens::ImageEncodingOptions> image_options) {
        ASSERT_TRUE(stale_callback);
        std::move(stale_callback).Run(GURL());
      });

  // Assert: The side panel is opened exactly once, for the newest request, and
  // never with an empty URL.
  EXPECT_CALL(*service, StartTaskUiInSidePanelImpl(_, _, GURL(), _, _))
      .Times(0);
  EXPECT_CALL(*service, StartTaskUiInSidePanelImpl(
                            mock_browser_window_interface_.get(),
                            &mock_tab_interface_, search_url, _, _))
      .Times(1);
  EXPECT_CALL(*mock_lens_overlay_controller_, NotifyResultsPanelOpened())
      .Times(1);

  // Act: Make two region selections in quick succession.
  SkBitmap region_bytes;
  region_bytes.allocN32Pixels(10, 10);
  auto first_region = lens::mojom::CenterRotatedBox::New();
  first_region->box = gfx::RectF(0.3f, 0.3f, 0.2f, 0.2f);
  first_region->coordinate_type =
      lens::mojom::CenterRotatedBox_CoordinateType::kNormalized;
  router.SendRegionSearch(
      base::Time::Now(), std::move(first_region),
      lens::LensOverlaySelectionType::REGION_SEARCH, {}, region_bytes,
      lens::LensOverlayInvocationSource::kOmniboxPopupButton);
  auto second_region = lens::mojom::CenterRotatedBox::New();
  second_region->box = gfx::RectF(0.6f, 0.6f, 0.2f, 0.2f);
  second_region->coordinate_type =
      lens::mojom::CenterRotatedBox_CoordinateType::kNormalized;
  router.SendRegionSearch(
      base::Time::Now(), std::move(second_region),
      lens::LensOverlaySelectionType::REGION_SEARCH, {}, region_bytes,
      lens::LensOverlayInvocationSource::kOmniboxPopupButton);

  EXPECT_FALSE(stale_callback);
}

TEST_F(
    LensQueryFlowRouterContextualTaskEnabledTest,
    SendRegionSearch_SelectedRegionOnly_RemapsTextCoordinatesWithDownscaledRegion) {
  SignInUser();
  lens::GrantLensOverlayNeededPermissions(profile_.get());
  EXPECT_CALL(*mock_lens_search_controller_, invocation_source())
      .WillRepeatedly(
          Return(lens::LensOverlayInvocationSource::kOmniboxPopupButton));

  EXPECT_CALL(*mock_lens_search_controller_,
              lens_search_contextualization_controller())
      .WillRepeatedly(Return(contextualization_controller_.get()));
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());
  router.SetTabContextualizationController(
      mock_tab_contextualization_controller_.get());

  base::UnguessableToken file_token = base::UnguessableToken::Create();
  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*router.mock_session_handle(), CreateContextToken())
      .WillRepeatedly(Return(file_token));
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(_, _, _));

  GURL example_url("https://example.com");
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, "Title",
                        {}, {}, lens::MimeType::kAnnotatedPageContent,
                        std::nullopt, 1.0f, base::TimeTicks::Now());
  EXPECT_EQ(router.context_upload_mode(),
            LensQueryFlowRouter::ContextUploadMode::kSelectedRegionOnly);

  auto region = lens::mojom::CenterRotatedBox::New();
  region->box = gfx::RectF(0.6f, 0.4f, 0.2f, 0.2f);
  region->coordinate_type =
      lens::mojom::CenterRotatedBox_CoordinateType::kNormalized;

  base::OnceCallback<void(lens::LensOverlayInteractionResponse)>
      captured_interaction_callback;
  float captured_zoom = 1.0f;

  auto* service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          profile_.get()));
  EXPECT_CALL(*service,
              InitSidePanelWithGhostLoader(
                  mock_browser_window_interface_.get(), &mock_tab_interface_,
                  testing::Pointer(router.mock_session_handle()), testing::_))
      .WillOnce(
          [&router](
              BrowserWindowInterface*, tabs::TabInterface*,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                  handle,
              omnibox::ChromeAimEntryPoint entry_point) {
            router.SetTransferredSessionHandle(std::move(handle));
          });

  EXPECT_CALL(*router.mock_session_handle(), CreateSearchUrl(_, _))
      .WillOnce([&](std::unique_ptr<CreateSearchUrlRequestInfo> request_info,
                    base::OnceCallback<void(GURL)> callback) {
        EXPECT_TRUE(request_info->image_crop.has_value());
        captured_zoom = request_info->image_crop->zoomed_crop().zoom();
        // A 2000x2000 image exceeds default max area and should be downscaled.
        EXPECT_LT(captured_zoom, 1.0f);

        captured_interaction_callback =
            std::move(request_info->interaction_response_callback);
      });

  SkBitmap region_bytes;
  region_bytes.allocN32Pixels(2000, 2000);
  router.SendRegionSearch(
      base::Time::Now(), std::move(region),
      lens::LensOverlaySelectionType::REGION_SEARCH, {}, region_bytes,
      lens::LensOverlayInvocationSource::kOmniboxPopupButton);

  ASSERT_TRUE(captured_interaction_callback);
  ASSERT_LT(captured_zoom, 1.0f);

  lens::LensOverlayInteractionResponse server_response;
  auto* text = server_response.mutable_text();
  text->set_content_language("en");
  auto* paragraph = text->mutable_text_layout()->add_paragraphs();
  auto* line = paragraph->add_lines();
  auto* word = line->add_words();
  word->set_plain_text("hello");
  auto* word_box = word->mutable_geometry()->mutable_bounding_box();
  // Server coordinates on the downscaled image:
  word_box->set_center_x(0.5f / captured_zoom);
  word_box->set_center_y(0.5f / captured_zoom);
  word_box->set_width(0.5f / captured_zoom);
  word_box->set_height(0.5f / captured_zoom);
  word_box->set_coordinate_type(lens::CoordinateType::NORMALIZED);

  // When remapped, zoom cancels out and coordinates match the expected viewport
  // geometry.
  EXPECT_CALL(*mock_lens_search_controller_, HandleInteractionResponse(_))
      .WillOnce([](lens::mojom::TextPtr response_text) {
        ASSERT_TRUE(response_text);
        ASSERT_EQ(response_text->text_layout->paragraphs.size(), 1u);
        ASSERT_EQ(response_text->text_layout->paragraphs[0]->lines.size(), 1u);
        ASSERT_EQ(
            response_text->text_layout->paragraphs[0]->lines[0]->words.size(),
            1u);
        const auto& word_mojo =
            response_text->text_layout->paragraphs[0]->lines[0]->words[0];
        EXPECT_NEAR(word_mojo->geometry->bounding_box->box.x(), 0.6f, 0.001f);
        EXPECT_NEAR(word_mojo->geometry->bounding_box->box.y(), 0.4f, 0.001f);
        EXPECT_NEAR(word_mojo->geometry->bounding_box->box.width(), 0.1f,
                    0.001f);
        EXPECT_NEAR(word_mojo->geometry->bounding_box->box.height(), 0.1f,
                    0.001f);
      });

  std::move(captured_interaction_callback).Run(server_response);
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       SendRegionSearch_NotEligible_RoutesToContextualTasks) {
  // Arrange: Set up and create the router.
  EXPECT_CALL(*mock_lens_search_controller_,
              lens_search_contextualization_controller())
      .WillRepeatedly(Return(contextualization_controller_.get()));
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());

  // Initialize session handle and token via StartQueryFlow.
  base::UnguessableToken file_token = base::UnguessableToken::Create();
  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*router.mock_session_handle(), CreateContextToken())
      .WillOnce(Return(file_token));
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(_, _, _));

  GURL example_url("https://example.com");
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, "Title",
                        {}, {}, lens::MimeType::kAnnotatedPageContent,
                        std::nullopt, 1.0f, base::TimeTicks::Now());

  // Mock GetFileInfo to return validation failed status.
  SetFileInfoWithEligibility(file_token, /*is_eligible=*/false);

  // Arrange: Set up the SendRegionSearch parameters.
  base::Time query_start_time = base::Time::Now();
  auto region = lens::mojom::CenterRotatedBox::New();
  lens::LensOverlaySelectionType selection_type =
      lens::LensOverlaySelectionType::REGION_SEARCH;
  std::map<std::string, std::string> additional_params;
  SkBitmap region_bytes;
  region_bytes.allocN32Pixels(10, 10);

  // Assert: Expect NotifyResultsPanelOpened to be called.
  EXPECT_CALL(*mock_lens_overlay_controller_, NotifyResultsPanelOpened())
      .Times(1);

  // Assert: Expect StartTaskUiInSidePanelWithErrorPage to be called.
  auto* service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          profile_.get()));
  EXPECT_CALL(*service,
              StartTaskUiInSidePanelWithErrorPage(
                  mock_browser_window_interface_.get(), &mock_tab_interface_,
                  testing::Pointer(router.mock_session_handle()), testing::_))
      .WillOnce(
          [&router](
              BrowserWindowInterface*, tabs::TabInterface*,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                  handle,
              omnibox::ChromeAimEntryPoint entry_point) {
            router.SetTransferredSessionHandle(std::move(handle));
          });

  // Assert: Expect CreateSearchUrl to NOT be called.
  EXPECT_CALL(*router.mock_session_handle(), CreateSearchUrl(_, _)).Times(0);

  // Act: Call the method.
  router.SendRegionSearch(query_start_time, std::move(region), selection_type,
                          additional_params, region_bytes,
                          lens::LensOverlayInvocationSource::kAppMenu);
}

TEST_F(
    LensQueryFlowRouterContextualTaskEnabledTest,
    SendRegionSearch_SelectedRegionOnly_NotEligible_ShowsErrorPageWithoutUpload) {
  SignInUser();
  lens::GrantLensOverlayNeededPermissions(profile_.get());
  EXPECT_CALL(*mock_lens_search_controller_, invocation_source())
      .WillRepeatedly(
          Return(lens::LensOverlayInvocationSource::kOmniboxPopupButton));
  EXPECT_CALL(*mock_lens_search_controller_,
              lens_search_contextualization_controller())
      .WillRepeatedly(Return(contextualization_controller_.get()));

  static_cast<lens::TestLensSearchContextualizationController*>(
      contextualization_controller_.get())
      ->SetContextEligible(false);

  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());

  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  // Neither StartQueryFlow nor SendRegionSearch should upload any data when
  // the page is protected.
  EXPECT_CALL(*router.mock_session_handle(), StartTabContextUploadFlow(_, _, _))
      .Times(0);
  EXPECT_CALL(*router.mock_session_handle(), CreateSearchUrl(_, _)).Times(0);

  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(),
                        GURL("https://example.com"), "Title", {}, {},
                        lens::MimeType::kAnnotatedPageContent, std::nullopt,
                        1.0f, base::TimeTicks::Now());
  EXPECT_EQ(router.context_upload_mode(),
            LensQueryFlowRouter::ContextUploadMode::kSelectedRegionOnly);

  EXPECT_CALL(*mock_lens_overlay_controller_, NotifyResultsPanelOpened())
      .Times(1);
  auto* service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          profile_.get()));
  EXPECT_CALL(*service,
              StartTaskUiInSidePanelWithErrorPage(
                  mock_browser_window_interface_.get(), &mock_tab_interface_,
                  testing::Pointer(router.mock_session_handle()), testing::_))
      .WillOnce(
          [&router](
              BrowserWindowInterface*, tabs::TabInterface*,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                  handle,
              omnibox::ChromeAimEntryPoint entry_point) {
            router.SetTransferredSessionHandle(std::move(handle));
          });

  auto region = lens::mojom::CenterRotatedBox::New();
  region->box = gfx::RectF(0.5f, 0.5f, 0.2f, 0.2f);
  region->coordinate_type =
      lens::mojom::CenterRotatedBox_CoordinateType::kNormalized;
  SkBitmap region_bytes;
  region_bytes.allocN32Pixels(10, 10);
  router.SendRegionSearch(
      base::Time::Now(), std::move(region),
      lens::LensOverlaySelectionType::REGION_SEARCH, {}, region_bytes,
      lens::LensOverlayInvocationSource::kOmniboxPopupButton);
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       SendRegionSearch_SelectedRegionOnly_RecreatesSessionHandleWhenNull) {
  SignInUser();
  lens::GrantLensOverlayNeededPermissions(profile_.get());
  EXPECT_CALL(*mock_lens_search_controller_, invocation_source())
      .WillRepeatedly(
          Return(lens::LensOverlayInvocationSource::kOmniboxPopupButton));
  EXPECT_CALL(*mock_lens_search_controller_,
              lens_search_contextualization_controller())
      .WillRepeatedly(Return(contextualization_controller_.get()));

  contextual_search::MockContextualSearchContextController
      second_context_controller;
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());

  // First session handle created in StartQueryFlow.
  base::UnguessableToken first_token = base::UnguessableToken::Create();
  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*mock_context_controller_, AddObserver(&router));
  EXPECT_CALL(*router.mock_session_handle(), CreateContextToken())
      .WillOnce(Return(first_token));
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(first_token, _, _));

  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(),
                        GURL("https://example.com"), "Title", {}, {},
                        lens::MimeType::kAnnotatedPageContent, std::nullopt,
                        1.0f, base::TimeTicks::Now());
  EXPECT_EQ(router.context_upload_mode(),
            LensQueryFlowRouter::ContextUploadMode::kSelectedRegionOnly);

  auto* service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          profile_.get()));
  EXPECT_CALL(*service,
              InitSidePanelWithGhostLoader(
                  mock_browser_window_interface_.get(), &mock_tab_interface_,
                  testing::Pointer(router.mock_session_handle()), testing::_))
      .WillOnce(
          [&router](
              BrowserWindowInterface*, tabs::TabInterface*,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                  handle,
              omnibox::ChromeAimEntryPoint) {
            router.SetTransferredSessionHandle(std::move(handle));
          });
  EXPECT_CALL(*router.mock_session_handle(), CreateSearchUrl(_, _));

  auto make_region = []() {
    auto region = lens::mojom::CenterRotatedBox::New();
    region->box = gfx::RectF(0.5f, 0.5f, 0.2f, 0.2f);
    region->coordinate_type =
        lens::mojom::CenterRotatedBox_CoordinateType::kNormalized;
    return region;
  };
  SkBitmap region_bytes;
  region_bytes.allocN32Pixels(10, 10);

  router.SendRegionSearch(
      base::Time::Now(), make_region(),
      lens::LensOverlaySelectionType::REGION_SEARCH, {}, region_bytes,
      lens::LensOverlayInvocationSource::kOmniboxPopupButton);

  // Simulate the side panel closing so GetContextualSearchSessionHandle()
  // returns nullptr on the next region selection.
  auto second_handle =
      std::make_unique<contextual_search::MockContextualSearchSessionHandle>();
  auto* second_handle_ptr = second_handle.get();
  base::UnguessableToken second_token = base::UnguessableToken::Create();
  ON_CALL(*second_handle, GetController())
      .WillByDefault(Return(&second_context_controller));
  second_handle->CheckSearchContentSharingSettings(profile_->GetPrefs());

  router.SetPendingSessionHandle(std::move(second_handle));
  router.SetTransferredSessionHandle(nullptr);

  EXPECT_CALL(*second_handle_ptr, NotifySessionStarted());
  EXPECT_CALL(*mock_context_controller_, RemoveObserver(&router));
  EXPECT_CALL(second_context_controller, AddObserver(&router));
  EXPECT_CALL(second_context_controller, RemoveObserver(&router));
  EXPECT_CALL(*second_handle_ptr, CreateContextToken())
      .WillOnce(Return(second_token));
  EXPECT_CALL(*second_handle_ptr,
              StartTabContextUploadFlow(second_token, _, _));
  EXPECT_CALL(*service,
              InitSidePanelWithGhostLoader(
                  mock_browser_window_interface_.get(), &mock_tab_interface_,
                  testing::Pointer(second_handle_ptr), testing::_))
      .WillOnce(
          [&router](
              BrowserWindowInterface*, tabs::TabInterface*,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                  handle,
              omnibox::ChromeAimEntryPoint) {
            router.SetTransferredSessionHandle(std::move(handle));
          });
  EXPECT_CALL(*second_handle_ptr, CreateSearchUrl(_, _));

  router.SendRegionSearch(
      base::Time::Now(), make_region(),
      lens::LensOverlaySelectionType::REGION_SEARCH, {}, region_bytes,
      lens::LensOverlayInvocationSource::kOmniboxPopupButton);
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       SendRegionSearch_SelectedRegionOnly_DoesNotUploadOrSendWhenClosing) {
  SignInUser();
  lens::GrantLensOverlayNeededPermissions(profile_.get());
  EXPECT_CALL(*mock_lens_search_controller_, invocation_source())
      .WillRepeatedly(
          Return(lens::LensOverlayInvocationSource::kOmniboxPopupButton));
  EXPECT_CALL(*mock_lens_search_controller_,
              lens_search_contextualization_controller())
      .WillRepeatedly(Return(contextualization_controller_.get()));

  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());

  // First session handle created in StartQueryFlow.
  base::UnguessableToken first_token = base::UnguessableToken::Create();
  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*mock_context_controller_, AddObserver(&router));
  EXPECT_CALL(*router.mock_session_handle(), CreateContextToken())
      .WillOnce(Return(first_token));
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(first_token, _, _));

  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(),
                        GURL("https://example.com"), "Title", {}, {},
                        lens::MimeType::kAnnotatedPageContent, std::nullopt,
                        1.0f, base::TimeTicks::Now());
  EXPECT_EQ(router.context_upload_mode(),
            LensQueryFlowRouter::ContextUploadMode::kSelectedRegionOnly);

  auto* service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          profile_.get()));
  EXPECT_CALL(*service,
              InitSidePanelWithGhostLoader(
                  mock_browser_window_interface_.get(), &mock_tab_interface_,
                  testing::Pointer(router.mock_session_handle()), testing::_))
      .WillOnce(
          [&router](
              BrowserWindowInterface*, tabs::TabInterface*,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                  handle,
              omnibox::ChromeAimEntryPoint) {
            router.SetTransferredSessionHandle(std::move(handle));
          });
  EXPECT_CALL(*router.mock_session_handle(), CreateSearchUrl(_, _));

  auto make_region = []() {
    auto region = lens::mojom::CenterRotatedBox::New();
    region->box = gfx::RectF(0.5f, 0.5f, 0.2f, 0.2f);
    region->coordinate_type =
        lens::mojom::CenterRotatedBox_CoordinateType::kNormalized;
    return region;
  };
  SkBitmap region_bytes;
  region_bytes.allocN32Pixels(10, 10);

  router.SendRegionSearch(
      base::Time::Now(), make_region(),
      lens::LensOverlaySelectionType::REGION_SEARCH, {}, region_bytes,
      lens::LensOverlayInvocationSource::kOmniboxPopupButton);

  // Simulate the side panel closing and initiating async Lens close while a
  // stale token is still present.
  auto second_handle =
      std::make_unique<contextual_search::MockContextualSearchSessionHandle>();
  auto* second_handle_ptr = second_handle.get();
  router.SetPendingSessionHandle(std::move(second_handle));
  router.SetTransferredSessionHandle(nullptr);

  EXPECT_CALL(*mock_lens_search_controller_, IsClosing())
      .WillOnce(Return(true));
  EXPECT_CALL(*second_handle_ptr, NotifySessionStarted()).Times(0);
  EXPECT_CALL(*second_handle_ptr, CreateContextToken()).Times(0);
  EXPECT_CALL(*second_handle_ptr, StartTabContextUploadFlow(_, _, _)).Times(0);
  EXPECT_CALL(*second_handle_ptr, CreateSearchUrl(_, _)).Times(0);
  EXPECT_CALL(*service, InitSidePanelWithGhostLoader(_, _, _, _)).Times(0);

  router.SendRegionSearch(
      base::Time::Now(), make_region(),
      lens::LensOverlaySelectionType::REGION_SEARCH, {}, region_bytes,
      lens::LensOverlayInvocationSource::kOmniboxPopupButton);
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       SendRegionSearch_DoesNotCrashWhenSessionHandleNullAfterGhostLoader) {
  EXPECT_CALL(*mock_lens_search_controller_,
              lens_search_contextualization_controller())
      .WillRepeatedly(Return(contextualization_controller_.get()));
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());

  base::UnguessableToken file_token = base::UnguessableToken::Create();
  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*router.mock_session_handle(), CreateContextToken())
      .WillOnce(Return(file_token));
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(_, _, _));

  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(),
                        GURL("https://example.com"), "Title", {}, {},
                        lens::MimeType::kAnnotatedPageContent, std::nullopt,
                        1.0f, base::TimeTicks::Now());
  SetFileInfoWithEligibility(file_token, /*is_eligible=*/true);

  // Simulate InitSidePanelWithGhostLoader taking ownership of the pending
  // session handle without exposing a side panel session handle.
  auto* service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          profile_.get()));
  EXPECT_CALL(*service,
              InitSidePanelWithGhostLoader(
                  mock_browser_window_interface_.get(), &mock_tab_interface_,
                  testing::Pointer(router.mock_session_handle()), testing::_))
      .WillOnce(
          [&router](
              BrowserWindowInterface*, tabs::TabInterface*,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>,
              omnibox::ChromeAimEntryPoint) {
            router.ClearMockSessionHandle();
          });

  auto region = lens::mojom::CenterRotatedBox::New();
  region->box = gfx::RectF(0.5f, 0.5f, 0.2f, 0.2f);
  region->coordinate_type =
      lens::mojom::CenterRotatedBox_CoordinateType::kNormalized;
  SkBitmap region_bytes;
  region_bytes.allocN32Pixels(10, 10);

  router.SendRegionSearch(base::Time::Now(), std::move(region),
                          lens::LensOverlaySelectionType::REGION_SEARCH, {},
                          region_bytes,
                          lens::LensOverlayInvocationSource::kAppMenu);
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       SendRegionSearch_WithExistingToken_RoutesToContextualTasks) {
  // Arrange: Set up and create the router.
  EXPECT_CALL(*mock_lens_search_controller_,
              lens_search_contextualization_controller())
      .WillRepeatedly(Return(contextualization_controller_.get()));
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());

  // Initialize session handle and token via StartQueryFlow.
  base::UnguessableToken file_token = base::UnguessableToken::Create();
  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*router.mock_session_handle(), CreateContextToken())
      .WillOnce(Return(file_token));
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(_, _, _));

  GURL example_url("https://example.com");
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, "Title",
                        {}, {}, lens::MimeType::kAnnotatedPageContent,
                        std::nullopt, 1.0f, base::TimeTicks::Now());

  // Arrange: Set up the SendRegionSearch parameters.
  base::Time query_start_time = base::Time::Now();
  auto region = lens::mojom::CenterRotatedBox::New();
  lens::LensOverlaySelectionType selection_type =
      lens::LensOverlaySelectionType::REGION_SEARCH;
  std::map<std::string, std::string> additional_params;
  additional_params["lns_fp"] = "1";
  additional_params["lns_mode"] = "un";
  additional_params["plla"] = "0";

  SkBitmap region_bytes;
  region_bytes.allocN32Pixels(10, 10);

  // Assert: Expect NotifyResultsPanelOpened to be called.
  EXPECT_CALL(*mock_lens_overlay_controller_, NotifyResultsPanelOpened())
      .Times(1);

  // Mock GetFileInfo to return valid status so IsActiveTabContextEligible
  // returns true.
  SetFileInfoWithEligibility(file_token, /*is_eligible=*/true);

  // Arrange: Create expected request info.
  auto expected_request_info = std::make_unique<CreateSearchUrlRequestInfo>();
  expected_request_info->search_url_type = contextual_search::
      ContextualSearchContextController::SearchUrlType::kStandard;
  expected_request_info->query_start_time = query_start_time;
  expected_request_info->lens_overlay_selection_type = selection_type;

  lens::AppendLensOverlaySidePanelParams(additional_params, router.gen204_id(),
                                         /*has_text=*/false,
                                         /*has_image=*/true);
  expected_request_info->additional_params = additional_params;
  expected_request_info->image_crop = lens::ImageCrop();
  expected_request_info->aim_entry_point =
      omnibox::DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT;
  expected_request_info->file_tokens.push_back(file_token);

  // Assert: Expect CreateSearchUrl to be called immediately.
  EXPECT_CALL(
      *router.mock_session_handle(),
      CreateSearchUrl(
          CreateSearchUrlRequestInfoMatches(expected_request_info.get()), _))
      .WillOnce(base::test::RunOnceCallback<1>(
          GURL("https://www.google.com/search?q=test")));

  // Assert: Ensure these are NOT called again.
  EXPECT_CALL(*router.mock_session_handle(), CreateContextToken()).Times(0);
  EXPECT_CALL(*router.mock_session_handle(), StartTabContextUploadFlow(_, _, _))
      .Times(0);
  EXPECT_CALL(*mock_tab_contextualization_controller_, GetPageContext(_))
      .Times(0);

  auto* service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          profile_.get()));
  EXPECT_CALL(*service,
              InitSidePanelWithGhostLoader(
                  mock_browser_window_interface_.get(), &mock_tab_interface_,
                  testing::Pointer(router.mock_session_handle()), testing::_))
      .WillOnce(
          [&router](
              BrowserWindowInterface*, tabs::TabInterface*,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                  handle,
              omnibox::ChromeAimEntryPoint entry_point) {
            router.SetTransferredSessionHandle(std::move(handle));
          });

  EXPECT_CALL(*service,
              StartTaskUiInSidePanelImpl(
                  mock_browser_window_interface_.get(), &mock_tab_interface_,
                  GURL("https://www.google.com/search?q=test"),
                  testing::IsNull(), testing::_))
      .Times(1);

  // Act: Call the method.
  router.SendRegionSearch(query_start_time, std::move(region), selection_type,
                          additional_params, region_bytes,
                          lens::LensOverlayInvocationSource::kAppMenu);
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       SendTextOnlyQuery_RoutesToContextualTasks) {
  // Arrange: Set up and create the router.
  EXPECT_CALL(*mock_lens_search_controller_,
              lens_search_contextualization_controller())
      .WillRepeatedly(Return(contextualization_controller_.get()));
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());
  router.SetTabContextualizationController(
      mock_tab_contextualization_controller_.get());

  // Arrange: Set up the parameters.
  base::Time query_start_time = base::Time::Now();
  std::string query_text = "test query";
  lens::LensOverlaySelectionType selection_type =
      lens::LensOverlaySelectionType::TRANSLATE_CHIP;
  std::map<std::string, std::string> additional_params;
  additional_params["lns_fp"] = "1";
  additional_params["lns_mode"] = "text";
  additional_params["plla"] = "0";
  base::UnguessableToken file_token = base::UnguessableToken::Create();

  // Arrange: Create expected request info.
  auto expected_request_info = std::make_unique<CreateSearchUrlRequestInfo>();
  expected_request_info->search_url_type = contextual_search::
      ContextualSearchContextController::SearchUrlType::kStandard;
  expected_request_info->query_text = query_text;
  expected_request_info->query_start_time = query_start_time;
  expected_request_info->lens_overlay_selection_type = selection_type;
  lens::AppendLensOverlaySidePanelParams(additional_params, router.gen204_id(),
                                         /*has_text=*/true,
                                         /*has_image=*/false);
  expected_request_info->additional_params = additional_params;
  expected_request_info->image_crop = std::nullopt;
  expected_request_info->aim_entry_point =
      omnibox::DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT;
  expected_request_info->file_tokens.push_back(file_token);

  // Assert: Expect NotifyResultsPanelOpened to be called.
  EXPECT_CALL(*mock_lens_overlay_controller_, NotifyResultsPanelOpened())
      .Times(1);

  // Mock GetFileInfo to return valid status so IsActiveTabContextEligible
  // returns true.
  SetFileInfoWithEligibility(file_token, /*is_eligible=*/true);

  // Assert: Create expectation to call CreateSearchUrl.
  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*router.mock_session_handle(), CreateContextToken())
      .WillOnce(Return(file_token));
  // StartTabContextUploadFlow is called as part of UploadContextualInputData.
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(_, _, _));

  GURL example_url("https://example.com");
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, "Title",
                        {}, {}, lens::MimeType::kAnnotatedPageContent,
                        std::nullopt, 1.0f, base::TimeTicks::Now());
  expected_request_info->additional_params["plla"] =
      base::NumberToString(router.gen204_id());
  EXPECT_CALL(
      *router.mock_session_handle(),
      CreateSearchUrl(
          CreateSearchUrlRequestInfoMatches(expected_request_info.get()), _))
      .WillOnce(base::test::RunOnceCallback<1>(
          GURL("https://www.google.com/search?q=test")));
  auto* service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          profile_.get()));
  // Clear the mock session handle when the side panel is opened to avoid a
  // dangling pointer.
  EXPECT_CALL(*service,
              InitSidePanelWithGhostLoader(
                  mock_browser_window_interface_.get(), &mock_tab_interface_,
                  testing::Pointer(router.mock_session_handle()), testing::_))
      .WillOnce(
          [&router](
              BrowserWindowInterface*, tabs::TabInterface*,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                  handle,
              omnibox::ChromeAimEntryPoint entry_point) {
            router.SetTransferredSessionHandle(std::move(handle));
          });

  EXPECT_CALL(*service,
              StartTaskUiInSidePanelImpl(
                  mock_browser_window_interface_.get(), &mock_tab_interface_,
                  GURL("https://www.google.com/search?q=test"),
                  testing::IsNull(), testing::_))
      .Times(1);

  // Act: Call the method.
  router.SendTextOnlyQuery(query_start_time, query_text, selection_type,
                           additional_params,
                           lens::LensOverlayInvocationSource::kAppMenu);
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       SendTaskCompletionGen204IfEnabled) {
  // Arrange: Set up and create the router.
  EXPECT_CALL(*mock_lens_search_controller_,
              lens_search_contextualization_controller())
      .WillRepeatedly(Return(contextualization_controller_.get()));
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());

  // Initialize session handle and token.
  base::UnguessableToken file_token = base::UnguessableToken::Create();
  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*router.mock_session_handle(), CreateContextToken())
      .WillOnce(Return(file_token));
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(_, _, _));

  GURL example_url("https://example.com");
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, "Title",
                        {}, {}, lens::MimeType::kAnnotatedPageContent,
                        std::nullopt, 1.0f, base::TimeTicks::Now());

  // Mock GetFileInfo.
  contextual_search::FileInfo file_info;
  lens::LensOverlayRequestId request_id;
  request_id.set_uuid(12345);
  request_id.set_analytics_id("analytics_id");
  file_info.request_id = request_id;
  EXPECT_CALL(*mock_context_controller_, GetFileInfo(file_token))
      .WillOnce(Return(&file_info));

  // Arrange: Set up parameters.
  auto user_action = lens::mojom::UserAction::kTranslateText;

  // Assert: Create expectation.
  EXPECT_CALL(*mock_gen204_controller_,
              SendTaskCompletionGen204IfEnabled("analytics_id", user_action,
                                                testing::_));

  // Act: Call the method.
  router.SendTaskCompletionGen204IfEnabled(user_action);
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       SendSemanticEventGen204IfEnabled) {
  // Arrange: Set up and create the router.
  EXPECT_CALL(*mock_lens_search_controller_,
              lens_search_contextualization_controller())
      .WillRepeatedly(Return(contextualization_controller_.get()));
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());

  // Initialize session handle and token.
  base::UnguessableToken file_token = base::UnguessableToken::Create();
  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*router.mock_session_handle(), CreateContextToken())
      .WillOnce(Return(file_token));
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(_, _, _));

  GURL example_url("https://example.com");
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, "Title",
                        {}, {}, lens::MimeType::kAnnotatedPageContent,
                        std::nullopt, 1.0f, base::TimeTicks::Now());

  // Mock GetFileInfo.
  contextual_search::FileInfo file_info;
  lens::LensOverlayRequestId request_id;
  request_id.set_uuid(12345);
  file_info.request_id = request_id;
  EXPECT_CALL(*mock_context_controller_, GetFileInfo(file_token))
      .WillOnce(Return(&file_info));

  // Arrange: Set up parameters.
  auto semantic_event = lens::mojom::SemanticEvent::kTextGleamsViewStart;

  // Assert: Create expectation.
  EXPECT_CALL(*mock_gen204_controller_,
              SendSemanticEventGen204IfEnabled(semantic_event, testing::_));
  EXPECT_CALL(*mock_gen204_controller_,
              SendSemanticEventGen204IfEnabled(
                  lens::mojom::SemanticEvent::kTextGleamsViewEnd, testing::_));

  // Act: Call the method.
  router.SendSemanticEventGen204IfEnabled(semantic_event);
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       SendContextualTextQuery_RoutesToContextualTasks) {
  // Arrange: Set up and create the router.
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());
  router.SetTabContextualizationController(
      mock_tab_contextualization_controller_.get());

  // Arrange: Set up the parameters.
  base::Time query_start_time = base::Time::Now();
  std::string query_text = "test query";
  lens::LensOverlaySelectionType selection_type =
      lens::LensOverlaySelectionType::MULTIMODAL_SUGGEST_TYPEAHEAD;
  std::map<std::string, std::string> additional_params;
  additional_params["lns_fp"] = "1";
  additional_params["lns_mode"] = "text";
  additional_params["plla"] = "0";
  base::UnguessableToken file_token = base::UnguessableToken::Create();

  // Arrange: Create expected request info.
  auto expected_request_info = std::make_unique<CreateSearchUrlRequestInfo>();
  expected_request_info->search_url_type =
      contextual_search::ContextualSearchContextController::SearchUrlType::kAim;
  expected_request_info->query_text = query_text;
  expected_request_info->query_start_time = query_start_time;
  expected_request_info->lens_overlay_selection_type = selection_type;
  lens::AppendLensOverlaySidePanelParams(additional_params, router.gen204_id(),
                                         /*has_text=*/true,
                                         /*has_image=*/false);
  expected_request_info->additional_params = additional_params;
  expected_request_info->image_crop = std::nullopt;
  expected_request_info->aim_entry_point =
      omnibox::DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT;
  expected_request_info->file_tokens.push_back(file_token);

  // Assert: Expect NotifyResultsPanelOpened to be called.
  EXPECT_CALL(*mock_lens_overlay_controller_, NotifyResultsPanelOpened())
      .Times(1);

  // Mock GetFileInfo to return valid status so IsActiveTabContextEligible
  // returns true.
  SetFileInfoWithEligibility(file_token, /*is_eligible=*/true);

  // Assert: Create expectation to call CreateSearchUrl.
  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*router.mock_session_handle(), CreateContextToken())
      .WillOnce(Return(file_token));
  // StartTabContextUploadFlow is called as part of UploadContextualInputData.
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(_, _, _));

  GURL example_url("https://example.com");
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, "Title",
                        {}, {}, lens::MimeType::kAnnotatedPageContent,
                        std::nullopt, 1.0f, base::TimeTicks::Now());
  expected_request_info->additional_params["plla"] =
      base::NumberToString(router.gen204_id());
  EXPECT_CALL(
      *router.mock_session_handle(),
      CreateSearchUrl(
          CreateSearchUrlRequestInfoMatches(expected_request_info.get()), _))
      .WillOnce(base::test::RunOnceCallback<1>(
          GURL("https://www.google.com/search?q=test")));
  auto* service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          profile_.get()));
  // Expect StartTaskUiInSidePanel to be called with the real URL and the
  // session handle.
  EXPECT_CALL(*service,
              StartTaskUiInSidePanelImpl(
                  mock_browser_window_interface_.get(), &mock_tab_interface_,
                  GURL("https://www.google.com/search?q=test"),
                  testing::Pointer(router.mock_session_handle()), testing::_))
      .WillOnce(
          [&router](
              BrowserWindowInterface*, tabs::TabInterface*, const GURL&,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                  handle,
              contextual_tasks::StartTaskUiOptions options) {
            router.SetTransferredSessionHandle(std::move(handle));
          });

  // Act: Call the method.
  router.SendContextualTextQuery(query_start_time, query_text, selection_type,
                                 additional_params,
                                 lens::LensOverlayInvocationSource::kAppMenu);
}

TEST_F(
    LensQueryFlowRouterContextualTaskEnabledTest,
    SendContextualTextQuery_OmniboxContextualSuggestion_RoutesToContextualTasks_FeatureDisabled) {
  // Arrange: Set up and create the router.
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());
  router.SetTabContextualizationController(
      mock_tab_contextualization_controller_.get());

  // Arrange: Set up the parameters.
  base::Time query_start_time = base::Time::Now();
  std::string query_text = "test query";
  lens::LensOverlaySelectionType selection_type =
      lens::LensOverlaySelectionType::MULTIMODAL_SUGGEST_TYPEAHEAD;
  std::map<std::string, std::string> additional_params;
  additional_params["lns_fp"] = "1";
  additional_params["lns_mode"] = "text";
  additional_params["plla"] = "0";
  base::UnguessableToken file_token = base::UnguessableToken::Create();

  // Arrange: Create expected request info.
  auto expected_request_info = std::make_unique<CreateSearchUrlRequestInfo>();
  expected_request_info->search_url_type =
      contextual_search::ContextualSearchContextController::SearchUrlType::kAim;
  expected_request_info->query_text = query_text;
  expected_request_info->query_start_time = query_start_time;
  expected_request_info->lens_overlay_selection_type = selection_type;
  lens::AppendLensOverlaySidePanelParams(additional_params, router.gen204_id(),
                                         /*has_text=*/true,
                                         /*has_image=*/false);
  expected_request_info->additional_params = additional_params;
  expected_request_info->image_crop = std::nullopt;
  expected_request_info->aim_entry_point =
      omnibox::DESKTOP_CHROME_OTHER_OMNIBOX_COMPOSEBOX_ENTRY_POINT;
  expected_request_info->file_tokens.push_back(file_token);

  // Assert: Expect NotifyResultsPanelOpened to be called.
  EXPECT_CALL(*mock_lens_overlay_controller_, NotifyResultsPanelOpened())
      .Times(1);

  // Mock GetFileInfo to return valid status so IsActiveTabContextEligible
  // returns true.
  SetFileInfoWithEligibility(file_token, /*is_eligible=*/true);

  // Assert: Create expectation to call CreateSearchUrl.
  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*router.mock_session_handle(), CreateContextToken())
      .WillOnce(Return(file_token));
  // StartTabContextUploadFlow is called as part of UploadContextualInputData.
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(_, _, _));

  GURL example_url("https://example.com");
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, "Title",
                        {}, {}, lens::MimeType::kAnnotatedPageContent,
                        std::nullopt, 1.0f, base::TimeTicks::Now());
  expected_request_info->additional_params["plla"] =
      base::NumberToString(router.gen204_id());
  EXPECT_CALL(
      *router.mock_session_handle(),
      CreateSearchUrl(
          CreateSearchUrlRequestInfoMatches(expected_request_info.get()), _))
      .WillOnce(base::test::RunOnceCallback<1>(
          GURL("https://www.google.com/search?q=test")));
  auto* service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          profile_.get()));
  // Expect StartTaskUiInSidePanel to be called with the real URL and the
  // session handle.
  EXPECT_CALL(*service,
              StartTaskUiInSidePanelImpl(
                  mock_browser_window_interface_.get(), &mock_tab_interface_,
                  GURL("https://www.google.com/search?q=test"),
                  testing::Pointer(router.mock_session_handle()), testing::_))
      .WillOnce(
          [&router](
              BrowserWindowInterface*, tabs::TabInterface*, const GURL&,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                  handle,
              contextual_tasks::StartTaskUiOptions options) {
            router.SetTransferredSessionHandle(std::move(handle));
          });

  // Act: Call the method.
  router.SendContextualTextQuery(
      query_start_time, query_text, selection_type, additional_params,
      lens::LensOverlayInvocationSource::kOmniboxContextualSuggestion);
}

TEST_F(
    LensQueryFlowRouterContextualTaskEnabledTest,
    SendContextualTextQuery_OmniboxContextualSuggestion_RoutesToContextualTasks_FeatureEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      omnibox::kWebUIOmniboxAskGAboutThisPage);

  // Arrange: Set up and create the router.
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());
  router.SetTabContextualizationController(
      mock_tab_contextualization_controller_.get());

  // Arrange: Set up the parameters.
  base::Time query_start_time = base::Time::Now();
  std::string query_text = "test query";
  lens::LensOverlaySelectionType selection_type =
      lens::LensOverlaySelectionType::MULTIMODAL_SUGGEST_TYPEAHEAD;
  std::map<std::string, std::string> additional_params;
  additional_params["lns_fp"] = "1";
  additional_params["lns_mode"] = "text";
  additional_params["plla"] = "0";
  base::UnguessableToken file_token = base::UnguessableToken::Create();

  // Arrange: Create expected request info.
  auto expected_request_info = std::make_unique<CreateSearchUrlRequestInfo>();
  expected_request_info->search_url_type =
      contextual_search::ContextualSearchContextController::SearchUrlType::kAim;
  expected_request_info->query_text = query_text;
  expected_request_info->query_start_time = query_start_time;
  expected_request_info->lens_overlay_selection_type = selection_type;
  lens::AppendLensOverlaySidePanelParams(additional_params, router.gen204_id(),
                                         /*has_text=*/true,
                                         /*has_image=*/false);
  expected_request_info->additional_params = additional_params;
  expected_request_info->image_crop = std::nullopt;
  expected_request_info->aim_entry_point =
      omnibox::DESKTOP_CHROME_COBROWSE_OMNIBOX_CONTEXTUAL_SUGGESTION;
  expected_request_info->file_tokens.push_back(file_token);

  // Assert: Expect NotifyResultsPanelOpened to be called.
  EXPECT_CALL(*mock_lens_overlay_controller_, NotifyResultsPanelOpened())
      .Times(1);

  // Mock GetFileInfo to return valid status so IsActiveTabContextEligible
  // returns true.
  SetFileInfoWithEligibility(file_token, /*is_eligible=*/true);

  // Assert: Create expectation to call CreateSearchUrl.
  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*router.mock_session_handle(), CreateContextToken())
      .WillOnce(Return(file_token));
  // StartTabContextUploadFlow is called as part of UploadContextualInputData.
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(_, _, _));

  GURL example_url("https://example.com");
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, "Title",
                        {}, {}, lens::MimeType::kAnnotatedPageContent,
                        std::nullopt, 1.0f, base::TimeTicks::Now());
  expected_request_info->additional_params["plla"] =
      base::NumberToString(router.gen204_id());
  EXPECT_CALL(
      *router.mock_session_handle(),
      CreateSearchUrl(
          CreateSearchUrlRequestInfoMatches(expected_request_info.get()), _))
      .WillOnce(base::test::RunOnceCallback<1>(
          GURL("https://www.google.com/search?q=test")));
  auto* service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          profile_.get()));
  // Expect StartTaskUiInSidePanel to be called with the real URL and the
  // session handle.
  EXPECT_CALL(*service,
              StartTaskUiInSidePanelImpl(
                  mock_browser_window_interface_.get(), &mock_tab_interface_,
                  GURL("https://www.google.com/search?q=test"),
                  testing::Pointer(router.mock_session_handle()), testing::_))
      .WillOnce(
          [&router](
              BrowserWindowInterface*, tabs::TabInterface*, const GURL&,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                  handle,
              contextual_tasks::StartTaskUiOptions options) {
            router.SetTransferredSessionHandle(std::move(handle));
          });

  // Act: Call the method.
  router.SendContextualTextQuery(
      query_start_time, query_text, selection_type, additional_params,
      lens::LensOverlayInvocationSource::kOmniboxContextualSuggestion);
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       SendContextualTextQuery_OmniboxContextualQuery_RoutesToContextualTasks) {
  // Arrange: Set up and create the router.
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());
  router.SetTabContextualizationController(
      mock_tab_contextualization_controller_.get());

  // Arrange: Set up the parameters.
  base::Time query_start_time = base::Time::Now();
  std::string query_text = "test query";
  lens::LensOverlaySelectionType selection_type =
      lens::LensOverlaySelectionType::MULTIMODAL_SUGGEST_TYPEAHEAD;
  std::map<std::string, std::string> additional_params;
  additional_params["lns_fp"] = "1";
  additional_params["lns_mode"] = "text";
  additional_params["plla"] = "0";
  base::UnguessableToken file_token = base::UnguessableToken::Create();

  // Arrange: Create expected request info.
  auto expected_request_info = std::make_unique<CreateSearchUrlRequestInfo>();
  expected_request_info->search_url_type =
      contextual_search::ContextualSearchContextController::SearchUrlType::kAim;
  expected_request_info->query_text = query_text;
  expected_request_info->query_start_time = query_start_time;
  expected_request_info->lens_overlay_selection_type = selection_type;
  lens::AppendLensOverlaySidePanelParams(additional_params, router.gen204_id(),
                                         /*has_text=*/true,
                                         /*has_image=*/false);
  expected_request_info->additional_params = additional_params;
  expected_request_info->image_crop = std::nullopt;
  expected_request_info->aim_entry_point =
      omnibox::DESKTOP_CHROME_OTHER_OMNIBOX_COMPOSEBOX_ENTRY_POINT;
  expected_request_info->file_tokens.push_back(file_token);

  // Assert: Expect NotifyResultsPanelOpened to be called.
  EXPECT_CALL(*mock_lens_overlay_controller_, NotifyResultsPanelOpened())
      .Times(1);

  // Mock GetFileInfo to return valid status so IsActiveTabContextEligible
  // returns true.
  SetFileInfoWithEligibility(file_token, /*is_eligible=*/true);

  // Assert: Create expectation to call CreateSearchUrl.
  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*router.mock_session_handle(), CreateContextToken())
      .WillOnce(Return(file_token));
  // StartTabContextUploadFlow is called as part of UploadContextualInputData.
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(_, _, _));

  GURL example_url("https://example.com");
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, "Title",
                        {}, {}, lens::MimeType::kAnnotatedPageContent,
                        std::nullopt, 1.0f, base::TimeTicks::Now());
  expected_request_info->additional_params["plla"] =
      base::NumberToString(router.gen204_id());
  EXPECT_CALL(
      *router.mock_session_handle(),
      CreateSearchUrl(
          CreateSearchUrlRequestInfoMatches(expected_request_info.get()), _))
      .WillOnce(base::test::RunOnceCallback<1>(
          GURL("https://www.google.com/search?q=test")));
  auto* service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          profile_.get()));
  // Expect StartTaskUiInSidePanel to be called with the real URL and the
  // session handle.
  EXPECT_CALL(*service,
              StartTaskUiInSidePanelImpl(
                  mock_browser_window_interface_.get(), &mock_tab_interface_,
                  GURL("https://www.google.com/search?q=test"),
                  testing::Pointer(router.mock_session_handle()), testing::_))
      .WillOnce(
          [&router](
              BrowserWindowInterface*, tabs::TabInterface*, const GURL&,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                  handle,
              contextual_tasks::StartTaskUiOptions options) {
            router.SetTransferredSessionHandle(std::move(handle));
          });

  // Act: Call the method.
  router.SendContextualTextQuery(
      query_start_time, query_text, selection_type, additional_params,
      lens::LensOverlayInvocationSource::kOmniboxContextualQuery);
}

TEST_F(
    LensQueryFlowRouterContextualTaskEnabledTest,
    SendContextualTextQuery_OmniboxContextualQuery_WithExplicitAepParam_PreservesAep) {
  // Arrange: Set up and create the router.
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());
  router.SetTabContextualizationController(
      mock_tab_contextualization_controller_.get());

  // Arrange: Set up the parameters with an explicit AEP parameter (e.g. 110 for
  // SRP).
  base::Time query_start_time = base::Time::Now();
  std::string query_text = "test query";
  lens::LensOverlaySelectionType selection_type =
      lens::LensOverlaySelectionType::MULTIMODAL_SUGGEST_TYPEAHEAD;
  std::map<std::string, std::string> additional_params;
  additional_params["lns_fp"] = "1";
  additional_params["lns_mode"] = "text";
  additional_params["plla"] = "0";
  additional_params["aep"] = "110";
  base::UnguessableToken file_token = base::UnguessableToken::Create();

  // Arrange: Create expected request info where aim_entry_point is 110 (SRP)
  // and "aep" has been extracted and erased from additional_params.
  auto expected_request_info = std::make_unique<CreateSearchUrlRequestInfo>();
  expected_request_info->search_url_type =
      contextual_search::ContextualSearchContextController::SearchUrlType::kAim;
  expected_request_info->query_text = query_text;
  expected_request_info->query_start_time = query_start_time;
  expected_request_info->lens_overlay_selection_type = selection_type;
  std::map<std::string, std::string> expected_additional_params =
      additional_params;
  expected_additional_params.erase("aep");
  lens::AppendLensOverlaySidePanelParams(expected_additional_params,
                                         router.gen204_id(),
                                         /*has_text=*/true,
                                         /*has_image=*/false);
  expected_request_info->additional_params = expected_additional_params;
  expected_request_info->image_crop = std::nullopt;
  expected_request_info->aim_entry_point =
      omnibox::DESKTOP_CHROME_SRP_OMNIBOX_COMPOSEBOX_ENTRY_POINT;
  expected_request_info->file_tokens.push_back(file_token);

  // Assert: Expect NotifyResultsPanelOpened to be called.
  EXPECT_CALL(*mock_lens_overlay_controller_, NotifyResultsPanelOpened())
      .Times(1);

  // Mock GetFileInfo to return valid status so IsActiveTabContextEligible
  // returns true.
  SetFileInfoWithEligibility(file_token, /*is_eligible=*/true);

  // Assert: Create expectation to call CreateSearchUrl.
  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*router.mock_session_handle(), CreateContextToken())
      .WillOnce(Return(file_token));
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(_, _, _));

  GURL example_url("https://example.com");
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, "Title",
                        {}, {}, lens::MimeType::kAnnotatedPageContent,
                        std::nullopt, 1.0f, base::TimeTicks::Now());
  expected_request_info->additional_params["plla"] =
      base::NumberToString(router.gen204_id());
  EXPECT_CALL(
      *router.mock_session_handle(),
      CreateSearchUrl(
          CreateSearchUrlRequestInfoMatches(expected_request_info.get()), _))
      .WillOnce(base::test::RunOnceCallback<1>(
          GURL("https://www.google.com/search?q=test")));
  auto* service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          profile_.get()));
  EXPECT_CALL(*service,
              StartTaskUiInSidePanelImpl(
                  mock_browser_window_interface_.get(), &mock_tab_interface_,
                  GURL("https://www.google.com/search?q=test"),
                  testing::Pointer(router.mock_session_handle()), testing::_))
      .WillOnce(
          [&router](
              BrowserWindowInterface*, tabs::TabInterface*, const GURL&,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                  handle,
              contextual_tasks::StartTaskUiOptions options) {
            router.SetTransferredSessionHandle(std::move(handle));
          });

  // Act: Call the method with additional_params containing aep=110.
  router.SendContextualTextQuery(
      query_start_time, query_text, selection_type, additional_params,
      lens::LensOverlayInvocationSource::kOmniboxContextualQuery);
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       SendContextualTextQuery_OmniboxPageAction_SetsAimEntryPoint206) {
  // Arrange: Set up and create the router.
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());
  router.SetTabContextualizationController(
      mock_tab_contextualization_controller_.get());

  // Arrange: Set up the parameters for OmniboxPageAction query.
  base::Time query_start_time = base::Time::Now();
  std::string query_text = "test query";
  lens::LensOverlaySelectionType selection_type =
      lens::LensOverlaySelectionType::MULTIMODAL_SUGGEST_TYPEAHEAD;
  std::map<std::string, std::string> additional_params;
  additional_params["lns_fp"] = "1";
  additional_params["lns_mode"] = "text";
  additional_params["plla"] = "0";
  base::UnguessableToken file_token = base::UnguessableToken::Create();

  // Arrange: Create expected request info where aim_entry_point is 206
  // (DESKTOP_CHROME_COBROWSE_OMNIBOX_TAB_SEARCH).
  auto expected_request_info = std::make_unique<CreateSearchUrlRequestInfo>();
  expected_request_info->search_url_type =
      contextual_search::ContextualSearchContextController::SearchUrlType::kAim;
  expected_request_info->query_text = query_text;
  expected_request_info->query_start_time = query_start_time;
  expected_request_info->lens_overlay_selection_type = selection_type;
  std::map<std::string, std::string> expected_additional_params =
      additional_params;
  lens::AppendLensOverlaySidePanelParams(expected_additional_params,
                                         router.gen204_id(),
                                         /*has_text=*/true,
                                         /*has_image=*/false);
  expected_request_info->additional_params = expected_additional_params;
  expected_request_info->image_crop = std::nullopt;
  expected_request_info->aim_entry_point =
      omnibox::DESKTOP_CHROME_COBROWSE_OMNIBOX_TAB_SEARCH;
  expected_request_info->file_tokens.push_back(file_token);

  // Assert: Expect NotifyResultsPanelOpened to be called.
  EXPECT_CALL(*mock_lens_overlay_controller_, NotifyResultsPanelOpened())
      .Times(1);

  // Mock GetFileInfo to return valid status so IsActiveTabContextEligible
  // returns true.
  SetFileInfoWithEligibility(file_token, /*is_eligible=*/true);

  // Assert: Create expectation to call CreateSearchUrl.
  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*router.mock_session_handle(), CreateContextToken())
      .WillOnce(Return(file_token));
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(_, _, _));

  GURL example_url("https://example.com");
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, "Title",
                        {}, {}, lens::MimeType::kAnnotatedPageContent,
                        std::nullopt, 1.0f, base::TimeTicks::Now());
  expected_request_info->additional_params["plla"] =
      base::NumberToString(router.gen204_id());
  EXPECT_CALL(
      *router.mock_session_handle(),
      CreateSearchUrl(
          CreateSearchUrlRequestInfoMatches(expected_request_info.get()), _))
      .WillOnce(base::test::RunOnceCallback<1>(
          GURL("https://www.google.com/search?q=test")));
  auto* service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          profile_.get()));
  EXPECT_CALL(*service,
              StartTaskUiInSidePanelImpl(
                  mock_browser_window_interface_.get(), &mock_tab_interface_,
                  GURL("https://www.google.com/search?q=test"),
                  testing::Pointer(router.mock_session_handle()), testing::_))
      .WillOnce(
          [&router](
              BrowserWindowInterface*, tabs::TabInterface*, const GURL&,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                  handle,
              contextual_tasks::StartTaskUiOptions options) {
            router.SetTransferredSessionHandle(std::move(handle));
          });

  // Act: Call the method with kOmniboxPageAction.
  router.SendContextualTextQuery(
      query_start_time, query_text, selection_type, additional_params,
      lens::LensOverlayInvocationSource::kOmniboxPageAction);
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       SendMultimodalRequest_RoutesToContextualTasks) {
  // Arrange: Set up and create the router.
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());
  router.SetTabContextualizationController(
      mock_tab_contextualization_controller_.get());

  // Arrange: Set up the parameters.
  base::Time query_start_time = base::Time::Now();
  auto region = lens::mojom::CenterRotatedBox::New();
  std::string query_text = "test query";
  lens::LensOverlaySelectionType selection_type =
      lens::LensOverlaySelectionType::MULTIMODAL_SEARCH;
  std::map<std::string, std::string> additional_params;
  additional_params["lns_fp"] = "1";
  additional_params["lns_mode"] = "mu";
  additional_params["plla"] = "0";
  base::UnguessableToken file_token = base::UnguessableToken::Create();
  SkBitmap region_bytes;
  region_bytes.allocN32Pixels(10, 10);

  // Arrange: Create expected request info.
  auto expected_request_info = std::make_unique<CreateSearchUrlRequestInfo>();
  expected_request_info->search_url_type = contextual_search::
      ContextualSearchContextController::SearchUrlType::kStandard;
  expected_request_info->query_text = query_text;
  expected_request_info->query_start_time = query_start_time;
  expected_request_info->lens_overlay_selection_type = selection_type;
  lens::AppendLensOverlaySidePanelParams(additional_params, router.gen204_id(),
                                         /*has_text=*/true,
                                         /*has_image=*/true);
  expected_request_info->additional_params = additional_params;
  expected_request_info->image_crop = lens::ImageCrop();
  expected_request_info->aim_entry_point =
      omnibox::DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT;
  expected_request_info->file_tokens.push_back(file_token);

  // Assert: Expect NotifyResultsPanelOpened to be called.
  EXPECT_CALL(*mock_lens_overlay_controller_, NotifyResultsPanelOpened())
      .Times(1);

  // Mock GetFileInfo to return valid status so IsActiveTabContextEligible
  // returns true.
  SetFileInfoWithEligibility(file_token, /*is_eligible=*/true);

  // Assert: Create expectation to call CreateSearchUrl. We also expect a call
  // to open the side panel, but that is harder to mock, so we omit it for now.
  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*router.mock_session_handle(), CreateContextToken())
      .WillOnce(Return(file_token));
  // StartTabContextUploadFlow is called as part of UploadContextualInputData.
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(_, _, _));

  GURL example_url("https://example.com");
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, "Title",
                        {}, {}, lens::MimeType::kAnnotatedPageContent,
                        std::nullopt, 1.0f, base::TimeTicks::Now());
  expected_request_info->additional_params["plla"] =
      base::NumberToString(router.gen204_id());
  EXPECT_CALL(
      *router.mock_session_handle(),
      CreateSearchUrl(
          CreateSearchUrlRequestInfoMatches(expected_request_info.get()), _))
      .WillOnce(base::test::RunOnceCallback<1>(
          GURL("https://www.google.com/search?q=test")));
  auto* service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          profile_.get()));
  // Clear the mock session handle when the side panel is opened to avoid a
  // dangling pointer.
  EXPECT_CALL(*service,
              InitSidePanelWithGhostLoader(
                  mock_browser_window_interface_.get(), &mock_tab_interface_,
                  testing::Pointer(router.mock_session_handle()), testing::_))
      .WillOnce(
          [&router](
              BrowserWindowInterface*, tabs::TabInterface*,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                  handle,
              omnibox::ChromeAimEntryPoint entry_point) {
            router.SetTransferredSessionHandle(std::move(handle));
          });

  EXPECT_CALL(*service,
              StartTaskUiInSidePanelImpl(
                  mock_browser_window_interface_.get(), &mock_tab_interface_,
                  GURL("https://www.google.com/search?q=test"),
                  testing::IsNull(), testing::_))
      .Times(1);

  // Act: Call the method.
  router.SendMultimodalRequest(query_start_time, std::move(region), query_text,
                               selection_type, additional_params, region_bytes,
                               lens::LensOverlayInvocationSource::kAppMenu);
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       GetSuggestInputs_RoutesToContextualTasks) {
  // Arrange
  EXPECT_CALL(*mock_lens_search_controller_,
              lens_search_contextualization_controller())
      .WillOnce(Return(contextualization_controller_.get()));
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());

  // Start the query flow to initialize the session handle.
  GURL example_url("https://example.com");
  std::string page_title = "Title";
  lens::MimeType primary_content_type = lens::MimeType::kAnnotatedPageContent;
  float ui_scale_factor = 1.0f;
  base::TimeTicks invocation_time = base::TimeTicks::Now();

  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*mock_context_controller_, AddObserver(&router));
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(_, _, _));

  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, page_title,
                        {}, {}, primary_content_type, std::nullopt,
                        ui_scale_factor, invocation_time);

  // Test GetSuggestInputs.
  lens::proto::LensOverlaySuggestInputs expected_inputs;
  expected_inputs.set_encoded_request_id("test_id");
  EXPECT_CALL(*router.mock_session_handle(), GetSuggestInputs())
      .WillOnce(Return(expected_inputs));

  // Act
  auto result = router.GetSuggestInputs();

  // Assert
  EXPECT_TRUE(result.has_value());
  EXPECT_EQ(result->encoded_request_id(), "test_id");
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       SetSuggestInputsReadyCallback_RoutesToContextualTasks) {
  // Arrange
  EXPECT_CALL(*mock_lens_search_controller_,
              lens_search_contextualization_controller())
      .WillOnce(Return(contextualization_controller_.get()));
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());

  // Start the query flow to initialize the session handle.
  GURL example_url("https://example.com");
  std::string page_title = "Title";
  lens::MimeType primary_content_type = lens::MimeType::kAnnotatedPageContent;
  float ui_scale_factor = 1.0f;
  base::TimeTicks invocation_time = base::TimeTicks::Now();

  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*mock_context_controller_, AddObserver(&router));
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(_, _, _));

  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, page_title,
                        {}, {}, primary_content_type, std::nullopt,
                        ui_scale_factor, invocation_time);

  // Test SetSuggestInputsReadyCallback.
  // The router checks if inputs are ready first. Return empty to simulate not
  // ready.
  EXPECT_CALL(*router.mock_session_handle(), GetSuggestInputs())
      .WillOnce(Return(std::nullopt));
  // Act
  router.SetSuggestInputsReadyCallback(base::DoNothing());
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       OnContextUploadStatusChanged_PassesTextAndObjectsToOverlay) {
  // Arrange: Set up and create the router.
  EXPECT_CALL(*mock_lens_search_controller_,
              lens_search_contextualization_controller())
      .WillRepeatedly(Return(contextualization_controller_.get()));
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());

  GURL example_url("https://example.com");
  std::string page_title = "Title";
  lens::MimeType primary_content_type = lens::MimeType::kAnnotatedPageContent;
  float ui_scale_factor = 1.0f;
  base::TimeTicks invocation_time = base::TimeTicks::Now();
  base::UnguessableToken file_token = base::UnguessableToken::Create();

  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*router.mock_session_handle(), CreateContextToken())
      .WillOnce(Return(file_token));
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(_, _, _));
  // Act: Start query flow to set the token.
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, page_title,
                        {}, {}, primary_content_type, std::nullopt,
                        ui_scale_factor, invocation_time);

  contextualization_controller_->SetPageContent(
      {lens::PageContent({'h', 'e', 'l', 'l', 'o'},
                         lens::MimeType::kPlainText)},
      lens::MimeType::kPlainText);

  // Arrange: Mock GetFileInfo to return text.
  contextual_search::FileInfo file_info;
  lens::LensOverlayServerResponse server_response;
  auto* proto_text = server_response.mutable_objects_response()->mutable_text();
  proto_text->set_content_language("en");
  proto_text->mutable_text_layout()
      ->add_paragraphs()
      ->add_lines()
      ->add_words()
      ->set_plain_text("hello");
  auto* object =
      server_response.mutable_objects_response()->add_overlay_objects();
  object->set_id("test_id");
  object->mutable_interaction_properties()->set_select_on_tap(true);
  std::string serialized_response;
  server_response.SerializeToString(&serialized_response);
  file_info.response_bodies.push_back(serialized_response);
  EXPECT_CALL(*mock_context_controller_, GetFileInfo(file_token))
      .WillOnce(Return(&file_info));

  // Assert: Expect HandleStartQueryResponse to be called with text.
  EXPECT_CALL(*mock_lens_overlay_controller_, HandleStartQueryResponse(_, _, _))
      .WillOnce([](std::vector<lens::mojom::OverlayObjectPtr> objects,
                   lens::mojom::TextPtr text, bool is_error) {
        EXPECT_EQ(text->content_language, "en");
        EXPECT_EQ(objects.size(), 1u);
        EXPECT_EQ(objects[0]->id, "test_id");
        EXPECT_FALSE(is_error);
      });

  // Act: Trigger file upload status changed.
  router.OnContextUploadStatusChangedForTesting(
      file_token, lens::MimeType::kPdf,
      contextual_search::ContextUploadStatus::kUploadSuccessful, std::nullopt);

  // Assert: OCR text was forwarded to the contextualization controller for
  // OCR-DOM similarity recording.
  base::HistogramTester histogram_tester;
  contextualization_controller_->TryCalculateAndRecordOcrDomSimilarity();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return histogram_tester.GetBucketCount("Lens.Overlay.OcrDomSimilarity",
                                           100) == 1;
  }));
  histogram_tester.ExpectUniqueSample("Lens.Overlay.OcrDomSimilarity", 100, 1);
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       OnContextUploadStatusChanged_DoesNotOverwriteTextWhenResponseHasNoText) {
  // Arrange: Set up and create the router.
  EXPECT_CALL(*mock_lens_search_controller_,
              lens_search_contextualization_controller())
      .WillRepeatedly(Return(contextualization_controller_.get()));
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());

  GURL example_url("https://example.com");
  std::string page_title = "Title";
  lens::MimeType primary_content_type = lens::MimeType::kAnnotatedPageContent;
  float ui_scale_factor = 1.0f;
  base::TimeTicks invocation_time = base::TimeTicks::Now();
  base::UnguessableToken file_token = base::UnguessableToken::Create();

  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*router.mock_session_handle(), CreateContextToken())
      .WillOnce(Return(file_token));
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(_, _, _));
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, page_title,
                        {}, {}, primary_content_type, std::nullopt,
                        ui_scale_factor, invocation_time);

  // Pre-seed page content and previously stored OCR text.
  contextualization_controller_->SetPageContent(
      {lens::PageContent({'h', 'e', 'l', 'l', 'o'},
                         lens::MimeType::kPlainText)},
      lens::MimeType::kPlainText);
  auto existing_word = lens::mojom::Word::New();
  existing_word->plain_text = "hello";
  auto existing_line = lens::mojom::Line::New();
  existing_line->words.push_back(std::move(existing_word));
  auto existing_paragraph = lens::mojom::Paragraph::New();
  existing_paragraph->lines.push_back(std::move(existing_line));
  auto existing_layout = lens::mojom::TextLayout::New();
  existing_layout->paragraphs.push_back(std::move(existing_paragraph));
  auto existing_text = lens::mojom::Text::New();
  existing_text->content_language = "en";
  existing_text->text_layout = std::move(existing_layout);
  contextualization_controller_->SetText(std::move(existing_text));

  // Arrange: Mock GetFileInfo to return a response without objects_response.
  contextual_search::FileInfo file_info;
  lens::LensOverlayServerResponse server_response;
  std::string serialized_response;
  server_response.SerializeToString(&serialized_response);
  file_info.response_bodies.push_back(serialized_response);
  EXPECT_CALL(*mock_context_controller_, GetFileInfo(file_token))
      .WillOnce(Return(&file_info));

  EXPECT_CALL(*mock_lens_overlay_controller_, HandleStartQueryResponse(_, _, _))
      .WillOnce([](std::vector<lens::mojom::OverlayObjectPtr> objects,
                   lens::mojom::TextPtr text, bool is_error) {
        EXPECT_FALSE(text);
        EXPECT_TRUE(objects.empty());
        EXPECT_FALSE(is_error);
      });

  // Act: Trigger file upload status changed.
  router.OnContextUploadStatusChangedForTesting(
      file_token, lens::MimeType::kAnnotatedPageContent,
      contextual_search::ContextUploadStatus::kUploadSuccessful, std::nullopt);

  // Assert: Previously stored OCR text was preserved instead of overwritten
  // with nullptr.
  base::HistogramTester histogram_tester;
  contextualization_controller_->TryCalculateAndRecordOcrDomSimilarity();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return histogram_tester.GetBucketCount("Lens.Overlay.OcrDomSimilarity",
                                           100) == 1;
  }));
  histogram_tester.ExpectUniqueSample("Lens.Overlay.OcrDomSimilarity", 100, 1);
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       OnContextUploadStatusChanged_DoesNotSetTextInSelectedRegionOnlyMode) {
  SignInUser();
  lens::GrantLensOverlayNeededPermissions(profile_.get());
  EXPECT_CALL(*mock_lens_search_controller_, invocation_source())
      .WillRepeatedly(
          Return(lens::LensOverlayInvocationSource::kOmniboxPopupButton));
  EXPECT_CALL(*mock_lens_search_controller_,
              lens_search_contextualization_controller())
      .WillRepeatedly(Return(contextualization_controller_.get()));
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());

  base::UnguessableToken region_file_token = base::UnguessableToken::Create();
  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*router.mock_session_handle(), CreateContextToken())
      .WillOnce(Return(region_file_token));
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(region_file_token, _, _));
  EXPECT_CALL(*router.mock_session_handle(), CreateSearchUrl(_, _));

  auto* service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          profile_.get()));
  EXPECT_CALL(*service,
              InitSidePanelWithGhostLoader(
                  mock_browser_window_interface_.get(), &mock_tab_interface_,
                  testing::Pointer(router.mock_session_handle()), testing::_))
      .WillOnce(
          [&router](
              BrowserWindowInterface*, tabs::TabInterface*,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                  handle,
              omnibox::ChromeAimEntryPoint entry_point) {
            router.SetTransferredSessionHandle(std::move(handle));
          });

  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(),
                        GURL("https://example.com"), "Title", {}, {},
                        lens::MimeType::kAnnotatedPageContent, std::nullopt,
                        1.0f, base::TimeTicks::Now());
  ASSERT_EQ(router.context_upload_mode(),
            LensQueryFlowRouter::ContextUploadMode::kSelectedRegionOnly);

  // Full-page DOM is populated even in kSelectedRegionOnly mode.
  contextualization_controller_->SetPageContent(
      {lens::PageContent({'h', 'e', 'l', 'l', 'o'},
                         lens::MimeType::kPlainText)},
      lens::MimeType::kPlainText);

  // Trigger a region search to upload the cropped region and set
  // `overlay_tab_context_file_token_`.
  SkBitmap region_bytes;
  region_bytes.allocN32Pixels(10, 10);
  auto region = lens::mojom::CenterRotatedBox::New();
  region->box = gfx::RectF(0.3f, 0.3f, 0.2f, 0.2f);
  region->coordinate_type =
      lens::mojom::CenterRotatedBox_CoordinateType::kNormalized;
  router.SendRegionSearch(
      base::Time::Now(), std::move(region),
      lens::LensOverlaySelectionType::REGION_SEARCH, {}, region_bytes,
      lens::LensOverlayInvocationSource::kOmniboxPopupButton);

  contextual_search::FileInfo file_info;
  lens::LensOverlayServerResponse server_response;
  auto* proto_text = server_response.mutable_objects_response()->mutable_text();
  proto_text->set_content_language("en");
  proto_text->mutable_text_layout()
      ->add_paragraphs()
      ->add_lines()
      ->add_words()
      ->set_plain_text("hello");
  auto* object =
      server_response.mutable_objects_response()->add_overlay_objects();
  object->set_id("region_id");
  object->mutable_interaction_properties()->set_select_on_tap(true);
  std::string serialized_response;
  server_response.SerializeToString(&serialized_response);
  file_info.response_bodies.push_back(serialized_response);
  EXPECT_CALL(*mock_context_controller_, GetFileInfo(region_file_token))
      .WillOnce(Return(&file_info));

  EXPECT_CALL(*mock_lens_overlay_controller_, HandleStartQueryResponse(_, _, _))
      .WillOnce([](std::vector<lens::mojom::OverlayObjectPtr> objects,
                   lens::mojom::TextPtr text, bool is_error) {
        ASSERT_TRUE(text);
        EXPECT_EQ(text->content_language, "en");
        EXPECT_EQ(objects.size(), 1u);
        EXPECT_EQ(objects[0]->id, "region_id");
        EXPECT_FALSE(is_error);
      });

  // Act: Trigger file upload status changed for the cropped region upload.
  router.OnContextUploadStatusChangedForTesting(
      region_file_token, lens::MimeType::kImage,
      contextual_search::ContextUploadStatus::kUploadSuccessful, std::nullopt);

  // Assert: Cropped-region OCR text was NOT forwarded to the contextualization
  // controller, so OCR-DOM similarity is not recorded against the full DOM.
  base::HistogramTester histogram_tester;
  contextualization_controller_->TryCalculateAndRecordOcrDomSimilarity();
  base::ThreadPoolInstance::Get()->FlushForTesting();
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
  histogram_tester.ExpectTotalCount("Lens.Overlay.OcrDomSimilarity", 0);
}

TEST_F(
    LensQueryFlowRouterContextualTaskEnabledTest,
    OnContextUploadStatusChanged_DoesNotPassTextAndObjectsToOverlayIfTokensDoNotMatch) {
  // Arrange: Set up and create the router.
  EXPECT_CALL(*mock_lens_search_controller_,
              lens_search_contextualization_controller())
      .WillRepeatedly(Return(contextualization_controller_.get()));
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());

  GURL example_url("https://example.com");
  std::string page_title = "Title";
  lens::MimeType primary_content_type = lens::MimeType::kAnnotatedPageContent;
  float ui_scale_factor = 1.0f;
  base::TimeTicks invocation_time = base::TimeTicks::Now();

  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*router.mock_session_handle(), CreateContextToken());
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(_, _, _));

  // Act: Start query flow to set the token.
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, page_title,
                        {}, {}, primary_content_type, std::nullopt,
                        ui_scale_factor, invocation_time);

  // Assert: Expect HandleStartQueryResponse to NOT be called.
  EXPECT_CALL(*mock_lens_overlay_controller_, HandleStartQueryResponse(_, _, _))
      .Times(0);

  // Act: Trigger file upload status changed with a different token.
  router.OnContextUploadStatusChangedForTesting(
      base::UnguessableToken::Create(), lens::MimeType::kPdf,
      contextual_search::ContextUploadStatus::kUploadSuccessful, std::nullopt);
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       HandleInteractionResponse_ExtractsTextAndRoutesToLensSearchController) {
  // Arrange: Set up and create the router.
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());

  // Arrange: Set up the interaction response.
  lens::LensOverlayInteractionResponse interaction_response;
  interaction_response.mutable_text()->set_content_language("en");

  // Assert: Create expectation.
  EXPECT_CALL(*mock_lens_search_controller_, HandleInteractionResponse(_))
      .WillOnce([](lens::mojom::TextPtr text) {
        EXPECT_EQ(text->content_language, "en");
      });

  // Act: Call the method.
  router.HandleInteractionResponse(std::nullopt, interaction_response);
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       StartQueryFlow_AddsObserver_WhenNoSessionHandle) {
  // Arrange
  EXPECT_CALL(*mock_lens_search_controller_,
              lens_search_contextualization_controller())
      .WillOnce(Return(contextualization_controller_.get()));
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());

  GURL example_url("https://example.com");
  std::string page_title = "Title";
  lens::MimeType primary_content_type = lens::MimeType::kAnnotatedPageContent;
  float ui_scale_factor = 1.0f;
  base::TimeTicks invocation_time = base::TimeTicks::Now();

  // Assert: Expect AddObserver to be called on the controller.
  EXPECT_CALL(*mock_context_controller_, AddObserver(&router));
  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(_, _, _));

  // Act
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, page_title,
                        {}, {}, primary_content_type, std::nullopt,
                        ui_scale_factor, invocation_time);
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       OnControllerDestroyed_ResetsObservation) {
  // Arrange
  EXPECT_CALL(*mock_lens_search_controller_,
              lens_search_contextualization_controller())
      .WillOnce(Return(contextualization_controller_.get()));
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());

  GURL example_url("https://example.com");
  std::string page_title = "Title";
  lens::MimeType primary_content_type = lens::MimeType::kAnnotatedPageContent;
  float ui_scale_factor = 1.0f;
  base::TimeTicks invocation_time = base::TimeTicks::Now();

  EXPECT_CALL(*mock_context_controller_, AddObserver(&router));
  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(_, _, _));

  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, page_title,
                        {}, {}, primary_content_type, std::nullopt,
                        ui_scale_factor, invocation_time);

  // When the controller is destroyed, OnControllerDestroyed should reset the
  // observation so that subsequent resets do not call RemoveObserver on a
  // dangling pointer.
  EXPECT_CALL(*mock_context_controller_, RemoveObserver(&router)).Times(1);
  router.OnControllerDestroyedForTesting();

  // Subsequent call to reset_context_upload_status_observation should be a
  // no-op and NOT call RemoveObserver again.
  router.reset_context_upload_status_observation();
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       StartQueryFlow_AddsObserver_WhenSessionHandleExists) {
  // Arrange
  // Simulate an existing session handle from the side panel.
  auto side_panel_session_handle =
      std::make_unique<contextual_search::MockContextualSearchSessionHandle>();
  ON_CALL(*side_panel_session_handle, GetController())
      .WillByDefault(Return(mock_context_controller_.get()));

  EXPECT_CALL(*mock_lens_search_controller_,
              lens_search_contextualization_controller())
      .WillOnce(Return(contextualization_controller_.get()));
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());

  router.SetSidePanelSessionHandle(side_panel_session_handle.get());

  GURL example_url("https://example.com");
  std::string page_title = "Title";
  lens::MimeType primary_content_type = lens::MimeType::kAnnotatedPageContent;
  float ui_scale_factor = 1.0f;
  base::TimeTicks invocation_time = base::TimeTicks::Now();

  // Assert: Expect AddObserver to be called on the controller even when a
  // session handle already exists.
  EXPECT_CALL(*mock_context_controller_, AddObserver(&router)).Times(1);

  // Expect StartTabContextUploadFlow on the SIDE PANEL handle.
  EXPECT_CALL(*side_panel_session_handle, CreateContextToken())
      .WillOnce(Return(base::UnguessableToken::Create()));
  EXPECT_CALL(*side_panel_session_handle, StartTabContextUploadFlow(_, _, _));

  // Act
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, page_title,
                        {}, {}, primary_content_type, std::nullopt,
                        ui_scale_factor, invocation_time);
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       SendContextualTextQuery_WithExistingToken_PassesEmptyForceTabs) {
  auto mock_service = std::make_unique<
      testing::NiceMock<contextual_tasks::MockContextualTasksService>>();
  // FakeQueryContextualizerDelegate must outlive router.
  auto fake_delegate = std::make_unique<FakeQueryContextualizerDelegate>();

  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());
  router.SetTabContextualizationController(
      mock_tab_contextualization_controller_.get());

  auto mock_query_contextualizer = std::make_unique<MockQueryContextualizer>(
      mock_service.get(), fake_delegate.get());
  auto* mock_contextualizer_ptr = mock_query_contextualizer.get();
  ON_CALL(*mock_contextualizer_ptr,
          MockContextualizeWithCallbacks(_, _, _, _, _, _))
      .WillByDefault(
          [](const std::optional<base::Uuid>& task_id,
             const std::string& query_text,
             const std::vector<contextual_tasks::QueryContextualizer::TabId>&
                 tabs_to_recontextualize,
             const std::vector<contextual_tasks::QueryContextualizer::TabId>&
                 tabs_to_force_contextualize,
             contextual_tasks::QueryContextualizer::TabProcessedCallback&
                 on_processed_callback,
             contextual_tasks::QueryContextualizer::ContextualizedCallback
                 callback) { std::move(callback).Run(nullptr); });
  router.SetQueryContextualizerForTesting(std::move(mock_query_contextualizer));

  // Initialize session handle and token via StartQueryFlow.
  base::UnguessableToken file_token = base::UnguessableToken::Create();
  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*router.mock_session_handle(), CreateContextToken())
      .WillOnce(Return(file_token));
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(_, _, _));

  GURL example_url("https://example.com");
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, "Title",
                        {}, {}, lens::MimeType::kAnnotatedPageContent,
                        std::nullopt, 1.0f, base::TimeTicks::Now());

  // Arrange: Set up the parameters.
  base::Time query_start_time = base::Time::Now();
  std::string query_text = "test query";
  lens::LensOverlaySelectionType selection_type =
      lens::LensOverlaySelectionType::MULTIMODAL_SUGGEST_TYPEAHEAD;
  std::map<std::string, std::string> additional_params;

  // Mock GetFileInfo to return valid status so IsActiveTabContextEligible
  // returns true.
  SetFileInfoWithEligibility(file_token, /*is_eligible=*/true);

  // Assert: Expect MockContextualize to be called with empty force_tabs.
  EXPECT_CALL(*mock_contextualizer_ptr,
              MockContextualize(testing::Eq(std::nullopt), query_text,
                                testing::IsEmpty(), testing::IsEmpty()))
      .Times(1);

  EXPECT_CALL(*router.mock_session_handle(), CreateSearchUrl(_, _))
      .WillOnce(base::test::RunOnceCallback<1>(
          GURL("https://www.google.com/search?q=test")));

  auto* service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          profile_.get()));

  EXPECT_CALL(*service,
              StartTaskUiInSidePanelImpl(
                  mock_browser_window_interface_.get(), &mock_tab_interface_,
                  GURL("https://www.google.com/search?q=test"),
                  testing::Pointer(router.mock_session_handle()), testing::_))
      .WillOnce(
          [&router](
              BrowserWindowInterface*, tabs::TabInterface*, const GURL&,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                  handle,
              contextual_tasks::StartTaskUiOptions options) {
            router.SetTransferredSessionHandle(std::move(handle));
          });

  // Act: Call the method.
  router.SendContextualTextQuery(query_start_time, query_text, selection_type,
                                 additional_params,
                                 lens::LensOverlayInvocationSource::kAppMenu);
}

TEST_F(
    LensQueryFlowRouterContextualTaskEnabledTest,
    SendContextualTextQuery_WithoutExistingToken_PassesActiveTabToForceTabs) {
  lens::GrantLensOverlayNeededPermissions(profile_.get());
  auto mock_service = std::make_unique<
      testing::NiceMock<contextual_tasks::MockContextualTasksService>>();
  // FakeQueryContextualizerDelegate must outlive router.
  auto fake_delegate = std::make_unique<FakeQueryContextualizerDelegate>();

  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());
  router.SetTabContextualizationController(
      mock_tab_contextualization_controller_.get());

  auto mock_query_contextualizer = std::make_unique<MockQueryContextualizer>(
      mock_service.get(), fake_delegate.get());
  auto* mock_contextualizer_ptr = mock_query_contextualizer.get();
  ON_CALL(*mock_contextualizer_ptr,
          MockContextualizeWithCallbacks(_, _, _, _, _, _))
      .WillByDefault(
          [](const std::optional<base::Uuid>& task_id,
             const std::string& query_text,
             const std::vector<contextual_tasks::QueryContextualizer::TabId>&
                 tabs_to_recontextualize,
             const std::vector<contextual_tasks::QueryContextualizer::TabId>&
                 tabs_to_force_contextualize,
             contextual_tasks::QueryContextualizer::TabProcessedCallback&
                 on_processed_callback,
             contextual_tasks::QueryContextualizer::ContextualizedCallback
                 callback) { std::move(callback).Run(nullptr); });
  router.SetQueryContextualizerForTesting(std::move(mock_query_contextualizer));

  // Arrange: Set up the parameters.
  base::Time query_start_time = base::Time::Now();
  std::string query_text = "test query";
  lens::LensOverlaySelectionType selection_type =
      lens::LensOverlaySelectionType::MULTIMODAL_SUGGEST_TYPEAHEAD;
  std::map<std::string, std::string> additional_params;

  EXPECT_CALL(*mock_contextualizer_ptr,
              MockContextualize(testing::Eq(std::nullopt), query_text,
                                testing::IsEmpty(), testing::_))
      .WillOnce(
          [](const std::optional<base::Uuid>& task_id,
             const std::string& query_text,
             const std::vector<contextual_tasks::QueryContextualizer::TabId>&
                 tabs_to_recontextualize,
             const std::vector<contextual_tasks::QueryContextualizer::TabId>&
                 tabs_to_force_contextualize) {
            EXPECT_THAT(tabs_to_force_contextualize, testing::SizeIs(1));
          });

  EXPECT_CALL(*router.mock_session_handle(), CreateSearchUrl(_, _))
      .WillOnce(base::test::RunOnceCallback<1>(
          GURL("https://www.google.com/search?q=test")));

  auto* service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          profile_.get()));

  EXPECT_CALL(*service,
              StartTaskUiInSidePanelImpl(
                  mock_browser_window_interface_.get(), &mock_tab_interface_,
                  GURL("https://www.google.com/search?q=test"),
                  testing::Pointer(router.mock_session_handle()), testing::_))
      .WillOnce(
          [&router](
              BrowserWindowInterface*, tabs::TabInterface*, const GURL&,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                  handle,
              contextual_tasks::StartTaskUiOptions options) {
            router.SetTransferredSessionHandle(std::move(handle));
          });

  // Act: Call the method.
  router.SendContextualTextQuery(query_start_time, query_text, selection_type,
                                 additional_params,
                                 lens::LensOverlayInvocationSource::kAppMenu);
}

TEST_F(
    LensQueryFlowRouterContextualTaskEnabledTest,
    SendContextualTextQuery_WithoutPermissions_DoesNotForceTabContextualization) {
  // Do not grant permissions. Full page context should not be populated.
  profile_->GetPrefs()->SetBoolean(lens::prefs::kLensSharingPageContentEnabled,
                                   false);
  auto mock_service = std::make_unique<
      testing::NiceMock<contextual_tasks::MockContextualTasksService>>();
  // FakeQueryContextualizerDelegate must outlive router.
  auto fake_delegate = std::make_unique<FakeQueryContextualizerDelegate>();

  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());
  router.SetTabContextualizationController(
      mock_tab_contextualization_controller_.get());

  auto mock_query_contextualizer = std::make_unique<MockQueryContextualizer>(
      mock_service.get(), fake_delegate.get());
  auto* mock_contextualizer_ptr = mock_query_contextualizer.get();
  ON_CALL(*mock_contextualizer_ptr,
          MockContextualizeWithCallbacks(_, _, _, _, _, _))
      .WillByDefault(
          [](const std::optional<base::Uuid>& task_id,
             const std::string& query_text,
             const std::vector<contextual_tasks::QueryContextualizer::TabId>&
                 tabs_to_recontextualize,
             const std::vector<contextual_tasks::QueryContextualizer::TabId>&
                 tabs_to_force_contextualize,
             contextual_tasks::QueryContextualizer::TabProcessedCallback&
                 on_processed_callback,
             contextual_tasks::QueryContextualizer::ContextualizedCallback
                 callback) { std::move(callback).Run(nullptr); });
  router.SetQueryContextualizerForTesting(std::move(mock_query_contextualizer));

  base::Time query_start_time = base::Time::Now();
  std::string query_text = "test query";
  lens::LensOverlaySelectionType selection_type =
      lens::LensOverlaySelectionType::MULTIMODAL_SUGGEST_TYPEAHEAD;
  std::map<std::string, std::string> additional_params;

  EXPECT_CALL(*mock_contextualizer_ptr,
              MockContextualize(testing::Eq(std::nullopt), query_text,
                                testing::IsEmpty(), testing::_))
      .WillOnce(
          [](const std::optional<base::Uuid>& task_id,
             const std::string& query_text,
             const std::vector<contextual_tasks::QueryContextualizer::TabId>&
                 tabs_to_recontextualize,
             const std::vector<contextual_tasks::QueryContextualizer::TabId>&
                 tabs_to_force_contextualize) {
            EXPECT_THAT(tabs_to_force_contextualize, testing::IsEmpty());
          });

  EXPECT_CALL(*router.mock_session_handle(), CreateSearchUrl(_, _))
      .WillOnce(base::test::RunOnceCallback<1>(
          GURL("https://www.google.com/search?q=test")));

  auto* service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          profile_.get()));

  EXPECT_CALL(*service,
              StartTaskUiInSidePanelImpl(
                  mock_browser_window_interface_.get(), &mock_tab_interface_,
                  GURL("https://www.google.com/search?q=test"),
                  testing::Pointer(router.mock_session_handle()), testing::_))
      .WillOnce(
          [&router](
              BrowserWindowInterface*, tabs::TabInterface*, const GURL&,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                  handle,
              contextual_tasks::StartTaskUiOptions options) {
            router.SetTransferredSessionHandle(std::move(handle));
          });

  router.SendContextualTextQuery(query_start_time, query_text, selection_type,
                                 additional_params,
                                 lens::LensOverlayInvocationSource::kAppMenu);
}

TEST_F(
    LensQueryFlowRouterContextualTaskEnabledTest,
    SendContextualTextQuery_CrossOriginTab_DoesNotForceTabContextualization) {
  lens::GrantLensOverlayNeededPermissions(profile_.get());
  EXPECT_CALL(*mock_lens_search_controller_, IsCurrentTabSameOrigin())
      .WillRepeatedly(Return(false));

  auto mock_service = std::make_unique<
      testing::NiceMock<contextual_tasks::MockContextualTasksService>>();
  // FakeQueryContextualizerDelegate must outlive router.
  auto fake_delegate = std::make_unique<FakeQueryContextualizerDelegate>();

  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());
  router.SetTabContextualizationController(
      mock_tab_contextualization_controller_.get());

  auto mock_query_contextualizer = std::make_unique<MockQueryContextualizer>(
      mock_service.get(), fake_delegate.get());
  auto* mock_contextualizer_ptr = mock_query_contextualizer.get();
  ON_CALL(*mock_contextualizer_ptr,
          MockContextualizeWithCallbacks(_, _, _, _, _, _))
      .WillByDefault(
          [](const std::optional<base::Uuid>& task_id,
             const std::string& query_text,
             const std::vector<contextual_tasks::QueryContextualizer::TabId>&
                 tabs_to_recontextualize,
             const std::vector<contextual_tasks::QueryContextualizer::TabId>&
                 tabs_to_force_contextualize,
             contextual_tasks::QueryContextualizer::TabProcessedCallback&
                 on_processed_callback,
             contextual_tasks::QueryContextualizer::ContextualizedCallback
                 callback) { std::move(callback).Run(nullptr); });
  router.SetQueryContextualizerForTesting(std::move(mock_query_contextualizer));

  base::Time query_start_time = base::Time::Now();
  std::string query_text = "test query";
  lens::LensOverlaySelectionType selection_type =
      lens::LensOverlaySelectionType::MULTIMODAL_SUGGEST_TYPEAHEAD;
  std::map<std::string, std::string> additional_params;

  EXPECT_CALL(*mock_contextualizer_ptr,
              MockContextualize(testing::Eq(std::nullopt), query_text,
                                testing::IsEmpty(), testing::_))
      .WillOnce(
          [](const std::optional<base::Uuid>& task_id,
             const std::string& query_text,
             const std::vector<contextual_tasks::QueryContextualizer::TabId>&
                 tabs_to_recontextualize,
             const std::vector<contextual_tasks::QueryContextualizer::TabId>&
                 tabs_to_force_contextualize) {
            EXPECT_THAT(tabs_to_force_contextualize, testing::IsEmpty());
          });

  EXPECT_CALL(*router.mock_session_handle(), CreateSearchUrl(_, _))
      .WillOnce(base::test::RunOnceCallback<1>(
          GURL("https://www.google.com/search?q=test")));

  auto* service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          profile_.get()));

  EXPECT_CALL(*service,
              StartTaskUiInSidePanelImpl(
                  mock_browser_window_interface_.get(), &mock_tab_interface_,
                  GURL("https://www.google.com/search?q=test"),
                  testing::Pointer(router.mock_session_handle()), testing::_))
      .WillOnce(
          [&router](
              BrowserWindowInterface*, tabs::TabInterface*, const GURL&,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                  handle,
              contextual_tasks::StartTaskUiOptions options) {
            router.SetTransferredSessionHandle(std::move(handle));
          });

  router.SendContextualTextQuery(query_start_time, query_text, selection_type,
                                 additional_params,
                                 lens::LensOverlayInvocationSource::kAppMenu);
}

TEST_F(
    LensQueryFlowRouterContextualTaskEnabledTest,
    SendContextualTextQuery_OmniboxContextualQuery_WithoutExistingToken_DoesNotForceTabContextualization) {
  auto mock_service = std::make_unique<
      testing::NiceMock<contextual_tasks::MockContextualTasksService>>();
  // FakeQueryContextualizerDelegate must outlive router.
  auto fake_delegate = std::make_unique<FakeQueryContextualizerDelegate>();

  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());
  router.SetTabContextualizationController(
      mock_tab_contextualization_controller_.get());

  auto mock_query_contextualizer = std::make_unique<MockQueryContextualizer>(
      mock_service.get(), fake_delegate.get());
  auto* mock_contextualizer_ptr = mock_query_contextualizer.get();
  ON_CALL(*mock_contextualizer_ptr,
          MockContextualizeWithCallbacks(_, _, _, _, _, _))
      .WillByDefault(
          [](const std::optional<base::Uuid>& task_id,
             const std::string& query_text,
             const std::vector<contextual_tasks::QueryContextualizer::TabId>&
                 tabs_to_recontextualize,
             const std::vector<contextual_tasks::QueryContextualizer::TabId>&
                 tabs_to_force_contextualize,
             contextual_tasks::QueryContextualizer::TabProcessedCallback&
                 on_processed_callback,
             contextual_tasks::QueryContextualizer::ContextualizedCallback
                 callback) { std::move(callback).Run(nullptr); });
  router.SetQueryContextualizerForTesting(std::move(mock_query_contextualizer));

  // Arrange: Set up the parameters.
  router.mock_session_handle()->GetUploadedContextTokensForTesting() = {
      base::UnguessableToken::Create()};
  base::Time query_start_time = base::Time::Now();
  std::string query_text = "test query";
  lens::LensOverlaySelectionType selection_type =
      lens::LensOverlaySelectionType::MULTIMODAL_SUGGEST_TYPEAHEAD;
  std::map<std::string, std::string> additional_params;

  EXPECT_CALL(*mock_contextualizer_ptr,
              MockContextualize(testing::Eq(std::nullopt), query_text,
                                testing::IsEmpty(), testing::_))
      .WillOnce(
          [](const std::optional<base::Uuid>& task_id,
             const std::string& query_text,
             const std::vector<contextual_tasks::QueryContextualizer::TabId>&
                 tabs_to_recontextualize,
             const std::vector<contextual_tasks::QueryContextualizer::TabId>&
                 tabs_to_force_contextualize) {
            EXPECT_THAT(tabs_to_force_contextualize, testing::IsEmpty());
          });

  EXPECT_CALL(*router.mock_session_handle(), CreateSearchUrl(_, _))
      .WillOnce(base::test::RunOnceCallback<1>(
          GURL("https://www.google.com/search?q=test")));

  auto* service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          profile_.get()));

  EXPECT_CALL(*service,
              StartTaskUiInSidePanelImpl(
                  mock_browser_window_interface_.get(), &mock_tab_interface_,
                  GURL("https://www.google.com/search?q=test"),
                  testing::Pointer(router.mock_session_handle()), testing::_))
      .WillOnce(
          [&router](
              BrowserWindowInterface*, tabs::TabInterface*, const GURL&,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                  handle,
              contextual_tasks::StartTaskUiOptions options) {
            router.SetTransferredSessionHandle(std::move(handle));
          });

  // Act: Call the method with Omnibox contextual query.
  router.SendContextualTextQuery(
      query_start_time, query_text, selection_type, additional_params,
      lens::LensOverlayInvocationSource::kOmniboxContextualQuery);
}

TEST_F(
    LensQueryFlowRouterContextualTaskEnabledTest,
    SendContextualTextQuery_OmniboxContextualSuggestion_WithoutExistingToken_ForcesTabContextualization) {
  lens::GrantLensOverlayNeededPermissions(profile_.get());
  auto mock_service = std::make_unique<
      testing::NiceMock<contextual_tasks::MockContextualTasksService>>();
  // FakeQueryContextualizerDelegate must outlive router.
  auto fake_delegate = std::make_unique<FakeQueryContextualizerDelegate>();

  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());
  router.SetTabContextualizationController(
      mock_tab_contextualization_controller_.get());

  auto mock_query_contextualizer = std::make_unique<MockQueryContextualizer>(
      mock_service.get(), fake_delegate.get());
  auto* mock_contextualizer_ptr = mock_query_contextualizer.get();
  ON_CALL(*mock_contextualizer_ptr,
          MockContextualizeWithCallbacks(_, _, _, _, _, _))
      .WillByDefault(
          [](const std::optional<base::Uuid>& task_id,
             const std::string& query_text,
             const std::vector<contextual_tasks::QueryContextualizer::TabId>&
                 tabs_to_recontextualize,
             const std::vector<contextual_tasks::QueryContextualizer::TabId>&
                 tabs_to_force_contextualize,
             contextual_tasks::QueryContextualizer::TabProcessedCallback&
                 on_processed_callback,
             contextual_tasks::QueryContextualizer::ContextualizedCallback
                 callback) { std::move(callback).Run(nullptr); });
  router.SetQueryContextualizerForTesting(std::move(mock_query_contextualizer));

  // Arrange: Set up the parameters.
  base::Time query_start_time = base::Time::Now();
  std::string query_text = "test query";
  lens::LensOverlaySelectionType selection_type =
      lens::LensOverlaySelectionType::MULTIMODAL_SUGGEST_TYPEAHEAD;
  std::map<std::string, std::string> additional_params;

  EXPECT_CALL(*mock_contextualizer_ptr,
              MockContextualize(testing::Eq(std::nullopt), query_text,
                                testing::IsEmpty(), testing::_))
      .WillOnce(
          [](const std::optional<base::Uuid>& task_id,
             const std::string& query_text,
             const std::vector<contextual_tasks::QueryContextualizer::TabId>&
                 tabs_to_recontextualize,
             const std::vector<contextual_tasks::QueryContextualizer::TabId>&
                 tabs_to_force_contextualize) {
            EXPECT_THAT(tabs_to_force_contextualize, testing::SizeIs(1));
          });

  EXPECT_CALL(*router.mock_session_handle(), CreateSearchUrl(_, _))
      .WillOnce(base::test::RunOnceCallback<1>(
          GURL("https://www.google.com/search?q=test")));

  auto* service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          profile_.get()));

  EXPECT_CALL(*service,
              StartTaskUiInSidePanelImpl(
                  mock_browser_window_interface_.get(), &mock_tab_interface_,
                  GURL("https://www.google.com/search?q=test"),
                  testing::Pointer(router.mock_session_handle()), testing::_))
      .WillOnce(
          [&router](
              BrowserWindowInterface*, tabs::TabInterface*, const GURL&,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                  handle,
              contextual_tasks::StartTaskUiOptions options) {
            router.SetTransferredSessionHandle(std::move(handle));
          });

  // Act: Call the method with Omnibox contextual suggestion.
  router.SendContextualTextQuery(
      query_start_time, query_text, selection_type, additional_params,
      lens::LensOverlayInvocationSource::kOmniboxContextualSuggestion);
}

class
    LensQueryFlowRouterContextualTaskEnabledNonBlockingPrivacyNoticeEnabledTest
    : public LensQueryFlowRouterContextualTaskEnabledTest {
 protected:
  void InitFeatureList() override {
    feature_list_.InitWithFeaturesAndParameters(
        {
            {contextual_tasks::kContextualTasksContext, {}},
            {contextual_tasks::kContextualTasks, {}},
            {features::kLensOverlayNonBlockingPrivacyNotice, {}},
        },
        {});
  }

  void SetUp() override {
    LensQueryFlowRouterContextualTaskEnabledTest::SetUp();
    PrefService* prefs = profile_->GetPrefs();
    prefs->SetBoolean(lens::prefs::kLensSharingPageScreenshotEnabled, false);
    prefs->SetBoolean(lens::prefs::kLensSharingPageContentEnabled, false);
  }
};

TEST_F(
    LensQueryFlowRouterContextualTaskEnabledNonBlockingPrivacyNoticeEnabledTest,
    StartQueryFlow_PendingIfNoPermission) {
  // Arrange
  EXPECT_CALL(*mock_lens_search_controller_,
              lens_search_contextualization_controller())
      .WillOnce(Return(contextualization_controller_.get()));
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());

  // Start the query flow to initialize the session handle.
  GURL example_url("https://example.com");
  std::string page_title = "Title";
  lens::MimeType primary_content_type = lens::MimeType::kAnnotatedPageContent;
  float ui_scale_factor = 1.0f;
  base::TimeTicks invocation_time = base::TimeTicks::Now();

  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*mock_context_controller_, AddObserver(&router));
  EXPECT_CALL(*router.mock_session_handle(), StartTabContextUploadFlow(_, _, _))
      .Times(0);

  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, page_title,
                        {}, {}, primary_content_type, std::nullopt,
                        ui_scale_factor, invocation_time);
}

TEST_F(
    LensQueryFlowRouterContextualTaskEnabledNonBlockingPrivacyNoticeEnabledTest,
    StartQueryFlow_ResumeAfterPending) {
  // Arrange
  EXPECT_CALL(*mock_lens_search_controller_,
              lens_search_contextualization_controller())
      .WillOnce(Return(contextualization_controller_.get()));
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());

  // Start the query flow to initialize the session handle.
  GURL example_url("https://example.com");
  std::string page_title = "Title";
  lens::MimeType primary_content_type = lens::MimeType::kAnnotatedPageContent;
  float ui_scale_factor = 1.0f;
  base::TimeTicks invocation_time = base::TimeTicks::Now();

  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*mock_context_controller_, AddObserver(&router));
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(_, _, _));

  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, page_title,
                        {}, {}, primary_content_type, std::nullopt,
                        ui_scale_factor, invocation_time);
  router.MaybeResumeQueryFlow();
}

TEST_F(LensQueryFlowRouterTest,
       RecordQueryEligibility_ContextualTasksDisabled) {
  base::HistogramTester histogram_tester;

  LensQueryFlowRouter router(mock_lens_search_controller_.get());

  EXPECT_CALL(*mock_lens_search_controller_, lens_overlay_query_controller())
      .WillOnce(Return(mock_query_controller_.get()));
  EXPECT_CALL(*mock_query_controller_, SendTextOnlyQuery(_, _, _, _));

  router.SendTextOnlyQuery(base::Time::Now(), "test query",
                           lens::LensOverlaySelectionType::TRANSLATE_CHIP, {},
                           lens::LensOverlayInvocationSource::kAppMenu);

  histogram_tester.ExpectTotalCount(
      "Lens.Overlay.ContextualTasks.QueryEligibility", 0);
  histogram_tester.ExpectTotalCount(
      "Lens.Overlay.ContextualTasks.QueryEligibility.ByInvocationSource."
      "AppMenu",
      0);
}

TEST_F(
    LensQueryFlowRouterContextualTaskEnabledNonBlockingPrivacyNoticeEnabledTest,
    MaybeResumeQueryFlow_RecreatesSessionHandleWhenNull) {
  contextual_search::MockContextualSearchContextController
      side_panel_context_controller;
  auto side_panel_session_handle =
      std::make_unique<contextual_search::MockContextualSearchSessionHandle>();
  ON_CALL(*side_panel_session_handle, GetController())
      .WillByDefault(Return(&side_panel_context_controller));

  EXPECT_CALL(*mock_lens_search_controller_,
              lens_search_contextualization_controller())
      .WillOnce(Return(contextualization_controller_.get()));
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());
  router.SetSidePanelSessionHandle(side_panel_session_handle.get());

  // StartQueryFlow uses the existing side panel session handle and defers
  // UploadContextualInputData until privacy permissions are granted.
  EXPECT_CALL(side_panel_context_controller, AddObserver(&router));
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(),
                        GURL("https://example.com"), "Title", {}, {},
                        lens::MimeType::kAnnotatedPageContent, std::nullopt,
                        1.0f, base::TimeTicks::Now());

  // Simulate the side panel closing before MaybeResumeQueryFlow() runs.
  router.SetSidePanelSessionHandle(nullptr);

  base::UnguessableToken file_token = base::UnguessableToken::Create();
  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(side_panel_context_controller, RemoveObserver(&router));
  EXPECT_CALL(*mock_context_controller_, AddObserver(&router));
  EXPECT_CALL(*mock_context_controller_, RemoveObserver(&router));
  EXPECT_CALL(*router.mock_session_handle(), CreateContextToken())
      .WillOnce(Return(file_token));
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(file_token, _, _));

  router.MaybeResumeQueryFlow();
}

TEST_F(
    LensQueryFlowRouterContextualTaskEnabledNonBlockingPrivacyNoticeEnabledTest,
    MaybeResumeQueryFlow_DoesNotUploadWhenClosing) {
  auto side_panel_session_handle =
      std::make_unique<contextual_search::MockContextualSearchSessionHandle>();
  ON_CALL(*side_panel_session_handle, GetController())
      .WillByDefault(Return(mock_context_controller_.get()));

  EXPECT_CALL(*mock_lens_search_controller_,
              lens_search_contextualization_controller())
      .WillOnce(Return(contextualization_controller_.get()));
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());
  router.SetSidePanelSessionHandle(side_panel_session_handle.get());

  EXPECT_CALL(*mock_context_controller_, AddObserver(&router));
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(),
                        GURL("https://example.com"), "Title", {}, {},
                        lens::MimeType::kAnnotatedPageContent, std::nullopt,
                        1.0f, base::TimeTicks::Now());

  // Simulate the side panel closing and initiating async Lens close.
  router.SetSidePanelSessionHandle(nullptr);
  EXPECT_CALL(*mock_lens_search_controller_, IsClosing())
      .WillOnce(Return(true));
  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted()).Times(0);
  EXPECT_CALL(*router.mock_session_handle(), StartTabContextUploadFlow(_, _, _))
      .Times(0);

  router.MaybeResumeQueryFlow();
}

class LensQueryFlowRouterUnifiedEligibilityTest
    : public LensQueryFlowRouterContextualTaskEnabledTest {
 protected:
  void SetUp() override {
    LensQueryFlowRouterContextualTaskEnabledTest::SetUp();
    AimEligibilityServiceFactory::GetInstance()->SetTestingFactory(
        profile_.get(),
        base::BindRepeating([](content::BrowserContext* context)
                                -> std::unique_ptr<KeyedService> {
          Profile* profile = Profile::FromBrowserContext(context);
          return std::make_unique<testing::NiceMock<MockAimEligibilityService>>(
              CHECK_DEREF(profile->GetPrefs()),
              /*template_url_service=*/nullptr,
              /*url_loader_factory=*/nullptr,
              /*identity_manager=*/nullptr);
        }));
  }
};

TEST_F(LensQueryFlowRouterUnifiedEligibilityTest,
       RecordQueryEligibility_Eligible) {
  base::HistogramTester histogram_tester;

  auto* mock_aim = static_cast<MockAimEligibilityService*>(
      AimEligibilityServiceFactory::GetForProfile(profile_.get()));
  ASSERT_TRUE(mock_aim);
  EXPECT_CALL(*mock_aim, IsAimEligible()).WillRepeatedly(Return(true));
  EXPECT_CALL(*mock_aim, IsCobrowseEligible()).WillRepeatedly(Return(true));

  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());

  base::UnguessableToken file_token = base::UnguessableToken::Create();
  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*router.mock_session_handle(), CreateContextToken())
      .WillOnce(Return(file_token));
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(_, _, _));

  GURL example_url("https://example.com");
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, "Title",
                        {}, {}, lens::MimeType::kAnnotatedPageContent,
                        std::nullopt, 1.0f, base::TimeTicks::Now());

  SetFileInfoWithEligibility(file_token, /*is_eligible=*/true);

  auto* service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          profile_.get()));
  EXPECT_CALL(*service, InitSidePanelWithGhostLoader(_, _, _, _))
      .WillOnce(
          [&router](
              BrowserWindowInterface*, tabs::TabInterface*,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                  handle,
              omnibox::ChromeAimEntryPoint entry_point) {
            router.SetTransferredSessionHandle(std::move(handle));
          });
  EXPECT_CALL(*router.mock_session_handle(), CreateSearchUrl(_, _))
      .WillOnce(base::test::RunOnceCallback<1>(
          GURL("https://www.google.com/search?q=test")));
  EXPECT_CALL(*service,
              StartTaskUiInSidePanelImpl(
                  _, _, GURL("https://www.google.com/search?q=test"), _, _))
      .Times(1);

  router.SendTextOnlyQuery(base::Time::Now(), "test query",
                           lens::LensOverlaySelectionType::TRANSLATE_CHIP, {},
                           lens::LensOverlayInvocationSource::kAppMenu);

  histogram_tester.ExpectUniqueSample(
      "Lens.Overlay.ContextualTasks.QueryEligibility",
      lens::LensContextualTasksQueryEligibility::kEligible, 1);
  histogram_tester.ExpectUniqueSample(
      "Lens.Overlay.ContextualTasks.QueryEligibility.ByInvocationSource."
      "AppMenu",
      lens::LensContextualTasksQueryEligibility::kEligible, 1);
}

TEST_F(LensQueryFlowRouterUnifiedEligibilityTest,
       RecordQueryEligibility_AimIneligible) {
  base::HistogramTester histogram_tester;

  auto* mock_aim = static_cast<MockAimEligibilityService*>(
      AimEligibilityServiceFactory::GetForProfile(profile_.get()));
  ASSERT_TRUE(mock_aim);
  EXPECT_CALL(*mock_aim, IsAimEligible()).WillRepeatedly(Return(false));

  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());

  base::UnguessableToken file_token = base::UnguessableToken::Create();
  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*router.mock_session_handle(), CreateContextToken())
      .WillOnce(Return(file_token));
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(_, _, _));

  GURL example_url("https://example.com");
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, "Title",
                        {}, {}, lens::MimeType::kAnnotatedPageContent,
                        std::nullopt, 1.0f, base::TimeTicks::Now());

  SetFileInfoWithEligibility(file_token, /*is_eligible=*/true);

  auto* service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          profile_.get()));
  EXPECT_CALL(*service, InitSidePanelWithGhostLoader(_, _, _, _))
      .WillOnce(
          [&router](
              BrowserWindowInterface*, tabs::TabInterface*,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                  handle,
              omnibox::ChromeAimEntryPoint entry_point) {
            router.SetTransferredSessionHandle(std::move(handle));
          });
  EXPECT_CALL(*router.mock_session_handle(), CreateSearchUrl(_, _))
      .WillOnce(base::test::RunOnceCallback<1>(
          GURL("https://www.google.com/search?q=test")));
  EXPECT_CALL(*service,
              StartTaskUiInSidePanelImpl(
                  _, _, GURL("https://www.google.com/search?q=test"), _, _))
      .Times(1);

  router.SendTextOnlyQuery(base::Time::Now(), "test query",
                           lens::LensOverlaySelectionType::TRANSLATE_CHIP, {},
                           lens::LensOverlayInvocationSource::kAppMenu);

  histogram_tester.ExpectUniqueSample(
      "Lens.Overlay.ContextualTasks.QueryEligibility",
      lens::LensContextualTasksQueryEligibility::kAimIneligible, 1);
  histogram_tester.ExpectUniqueSample(
      "Lens.Overlay.ContextualTasks.QueryEligibility.ByInvocationSource."
      "AppMenu",
      lens::LensContextualTasksQueryEligibility::kAimIneligible, 1);
}

TEST_F(LensQueryFlowRouterUnifiedEligibilityTest,
       RecordQueryEligibility_CobrowseIneligible) {
  base::HistogramTester histogram_tester;

  auto* mock_aim = static_cast<MockAimEligibilityService*>(
      AimEligibilityServiceFactory::GetForProfile(profile_.get()));
  ASSERT_TRUE(mock_aim);
  EXPECT_CALL(*mock_aim, IsAimEligible()).WillRepeatedly(Return(true));
  EXPECT_CALL(*mock_aim, IsCobrowseEligible()).WillRepeatedly(Return(false));

  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());

  base::UnguessableToken file_token = base::UnguessableToken::Create();
  EXPECT_CALL(*router.mock_session_handle(), NotifySessionStarted());
  EXPECT_CALL(*router.mock_session_handle(), CreateContextToken())
      .WillOnce(Return(file_token));
  EXPECT_CALL(*router.mock_session_handle(),
              StartTabContextUploadFlow(_, _, _));

  GURL example_url("https://example.com");
  router.StartQueryFlow(router.GetViewportScreenshot(),
                        router.GetViewportScreenshot(), example_url, "Title",
                        {}, {}, lens::MimeType::kAnnotatedPageContent,
                        std::nullopt, 1.0f, base::TimeTicks::Now());

  SetFileInfoWithEligibility(file_token, /*is_eligible=*/true);

  auto* service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          profile_.get()));
  EXPECT_CALL(*service, InitSidePanelWithGhostLoader(_, _, _, _))
      .WillOnce(
          [&router](
              BrowserWindowInterface*, tabs::TabInterface*,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                  handle,
              omnibox::ChromeAimEntryPoint entry_point) {
            router.SetTransferredSessionHandle(std::move(handle));
          });
  EXPECT_CALL(*router.mock_session_handle(), CreateSearchUrl(_, _))
      .WillOnce(base::test::RunOnceCallback<1>(
          GURL("https://www.google.com/search?q=test")));
  EXPECT_CALL(*service,
              StartTaskUiInSidePanelImpl(
                  _, _, GURL("https://www.google.com/search?q=test"), _, _))
      .Times(1);

  router.SendTextOnlyQuery(base::Time::Now(), "test query",
                           lens::LensOverlaySelectionType::TRANSLATE_CHIP, {},
                           lens::LensOverlayInvocationSource::kAppMenu);

  histogram_tester.ExpectUniqueSample(
      "Lens.Overlay.ContextualTasks.QueryEligibility",
      lens::LensContextualTasksQueryEligibility::kCobrowseIneligible, 1);
  histogram_tester.ExpectUniqueSample(
      "Lens.Overlay.ContextualTasks.QueryEligibility.ByInvocationSource."
      "AppMenu",
      lens::LensContextualTasksQueryEligibility::kCobrowseIneligible, 1);
}

TEST_F(LensQueryFlowRouterTest, IsOmniboxInvocationSource) {
  EXPECT_TRUE(
      IsOmniboxInvocationSource(lens::LensOverlayInvocationSource::kOmnibox));
  EXPECT_TRUE(IsOmniboxInvocationSource(
      lens::LensOverlayInvocationSource::kOmniboxPageAction));
  EXPECT_TRUE(IsOmniboxInvocationSource(
      lens::LensOverlayInvocationSource::kOmniboxContextualSuggestion));
  EXPECT_TRUE(IsOmniboxInvocationSource(
      lens::LensOverlayInvocationSource::kOmniboxContextualQuery));
  EXPECT_TRUE(IsOmniboxInvocationSource(
      lens::LensOverlayInvocationSource::kOmniboxPopupButton));

  EXPECT_FALSE(IsOmniboxInvocationSource(std::nullopt));
  EXPECT_FALSE(
      IsOmniboxInvocationSource(lens::LensOverlayInvocationSource::kAppMenu));
  EXPECT_FALSE(
      IsOmniboxInvocationSource(lens::LensOverlayInvocationSource::kToolbar));
  EXPECT_FALSE(IsOmniboxInvocationSource(
      lens::LensOverlayInvocationSource::kContentAreaContextMenuPage));
  EXPECT_FALSE(IsOmniboxInvocationSource(
      lens::LensOverlayInvocationSource::kNtpContextualQuery));
  EXPECT_FALSE(IsOmniboxInvocationSource(
      lens::LensOverlayInvocationSource::kOmniboxEverywhereComposebox));
}

TEST_F(LensQueryFlowRouterTest, ShouldFetchActiveTabForInvocationSource) {
  contextual_search::MockContextualSearchSessionHandle session_handle;
  session_handle.GetUploadedContextTokensForTesting() = {
      base::UnguessableToken::Create()};
  EXPECT_FALSE(ShouldFetchActiveTabForInvocationSource(
      lens::LensOverlayInvocationSource::kOmniboxContextualQuery,
      &session_handle));

  contextual_search::MockContextualSearchSessionHandle submitted_session_handle;
  submitted_session_handle.SetSubmittedContextTokens(
      {base::UnguessableToken::Create()});
  EXPECT_FALSE(ShouldFetchActiveTabForInvocationSource(
      lens::LensOverlayInvocationSource::kOmniboxContextualQuery,
      &submitted_session_handle));

  EXPECT_TRUE(ShouldFetchActiveTabForInvocationSource(
      lens::LensOverlayInvocationSource::kOmniboxContextualQuery));
  EXPECT_TRUE(ShouldFetchActiveTabForInvocationSource(std::nullopt));
  EXPECT_TRUE(ShouldFetchActiveTabForInvocationSource(
      lens::LensOverlayInvocationSource::kOmniboxContextualSuggestion));
  EXPECT_TRUE(ShouldFetchActiveTabForInvocationSource(
      lens::LensOverlayInvocationSource::kOmnibox));
  EXPECT_TRUE(ShouldFetchActiveTabForInvocationSource(
      lens::LensOverlayInvocationSource::kOmniboxPageAction));
  EXPECT_TRUE(ShouldFetchActiveTabForInvocationSource(
      lens::LensOverlayInvocationSource::kOmniboxPopupButton));
  EXPECT_TRUE(ShouldFetchActiveTabForInvocationSource(
      lens::LensOverlayInvocationSource::kAppMenu));
  EXPECT_TRUE(ShouldFetchActiveTabForInvocationSource(
      lens::LensOverlayInvocationSource::kToolbar));
  EXPECT_TRUE(ShouldFetchActiveTabForInvocationSource(
      lens::LensOverlayInvocationSource::kContentAreaContextMenuPage));
  EXPECT_TRUE(ShouldFetchActiveTabForInvocationSource(
      lens::LensOverlayInvocationSource::kNtpContextualQuery));
  EXPECT_TRUE(ShouldFetchActiveTabForInvocationSource(
      lens::LensOverlayInvocationSource::kOmniboxEverywhereComposebox));
}

namespace {
class TestQueryContextualizer : public contextual_tasks::QueryContextualizer {
 public:
  TestQueryContextualizer(
      contextual_tasks::ContextualTasksService* service,
      contextual_tasks::QueryContextualizer::Delegate* delegate)
      : QueryContextualizer(service, delegate) {}
  ~TestQueryContextualizer() override = default;

  void Contextualize(contextual_tasks::QueryContextualizer::ContextualizeParams
                         params) override {
    has_on_uploads_started_callback =
        !params.on_uploads_started_callback.is_null();
    has_complete_callback = !params.complete_callback.is_null();
  }

  bool has_on_uploads_started_callback = false;
  bool has_complete_callback = false;
};
}  // namespace

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       SendContextualTextQuery_OmniboxSource_UsesOnUploadsStartedCallback) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      contextual_tasks::kContextualTasksNonBlockingUrlNavigation);

  auto mock_service = std::make_unique<
      testing::NiceMock<contextual_tasks::MockContextualTasksService>>();
  auto fake_delegate = std::make_unique<FakeQueryContextualizerDelegate>();

  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());
  router.SetTabContextualizationController(
      mock_tab_contextualization_controller_.get());

  auto test_contextualizer = std::make_unique<TestQueryContextualizer>(
      mock_service.get(), fake_delegate.get());
  auto* test_contextualizer_ptr = test_contextualizer.get();
  router.SetQueryContextualizerForTesting(std::move(test_contextualizer));

  router.SendContextualTextQuery(
      base::Time::Now(), "test query",
      lens::LensOverlaySelectionType::MULTIMODAL_SUGGEST_TYPEAHEAD, {},
      lens::LensOverlayInvocationSource::kOmniboxContextualQuery);

  EXPECT_TRUE(test_contextualizer_ptr->has_on_uploads_started_callback);
  // complete_callback is true because base::DoNothing() is passed as a dummy
  // completion callback when non-blocking navigation is active.
  EXPECT_TRUE(test_contextualizer_ptr->has_complete_callback);
}

TEST_F(
    LensQueryFlowRouterContextualTaskEnabledTest,
    SendContextualTextQuery_OmniboxPageActionSource_UsesOnUploadsStartedCallback) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      contextual_tasks::kContextualTasksNonBlockingUrlNavigation);

  auto mock_service = std::make_unique<
      testing::NiceMock<contextual_tasks::MockContextualTasksService>>();
  auto fake_delegate = std::make_unique<FakeQueryContextualizerDelegate>();

  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());
  router.SetTabContextualizationController(
      mock_tab_contextualization_controller_.get());

  auto test_contextualizer = std::make_unique<TestQueryContextualizer>(
      mock_service.get(), fake_delegate.get());
  auto* test_contextualizer_ptr = test_contextualizer.get();
  router.SetQueryContextualizerForTesting(std::move(test_contextualizer));

  router.SendContextualTextQuery(
      base::Time::Now(), "test query",
      lens::LensOverlaySelectionType::MULTIMODAL_SUGGEST_TYPEAHEAD, {},
      lens::LensOverlayInvocationSource::kOmniboxPageAction);

  EXPECT_TRUE(test_contextualizer_ptr->has_on_uploads_started_callback);
  EXPECT_TRUE(test_contextualizer_ptr->has_complete_callback);
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       SendContextualTextQuery_NonOmniboxSource_UsesCompleteCallback) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      contextual_tasks::kContextualTasksNonBlockingUrlNavigation);

  auto mock_service = std::make_unique<
      testing::NiceMock<contextual_tasks::MockContextualTasksService>>();
  auto fake_delegate = std::make_unique<FakeQueryContextualizerDelegate>();

  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());
  router.SetTabContextualizationController(
      mock_tab_contextualization_controller_.get());

  auto test_contextualizer = std::make_unique<TestQueryContextualizer>(
      mock_service.get(), fake_delegate.get());
  auto* test_contextualizer_ptr = test_contextualizer.get();
  router.SetQueryContextualizerForTesting(std::move(test_contextualizer));

  router.SendContextualTextQuery(
      base::Time::Now(), "test query",
      lens::LensOverlaySelectionType::MULTIMODAL_SUGGEST_TYPEAHEAD, {},
      lens::LensOverlayInvocationSource::kAppMenu);

  EXPECT_FALSE(test_contextualizer_ptr->has_on_uploads_started_callback);
  EXPECT_TRUE(test_contextualizer_ptr->has_complete_callback);
}

TEST_F(
    LensQueryFlowRouterContextualTaskEnabledTest,
    SendContextualTextQuery_OmniboxSource_FeatureDisabled_UsesCompleteCallback) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      contextual_tasks::kContextualTasksNonBlockingUrlNavigation);

  auto mock_service = std::make_unique<
      testing::NiceMock<contextual_tasks::MockContextualTasksService>>();
  auto fake_delegate = std::make_unique<FakeQueryContextualizerDelegate>();

  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());
  router.SetTabContextualizationController(
      mock_tab_contextualization_controller_.get());

  auto test_contextualizer = std::make_unique<TestQueryContextualizer>(
      mock_service.get(), fake_delegate.get());
  auto* test_contextualizer_ptr = test_contextualizer.get();
  router.SetQueryContextualizerForTesting(std::move(test_contextualizer));

  router.SendContextualTextQuery(
      base::Time::Now(), "test query",
      lens::LensOverlaySelectionType::MULTIMODAL_SUGGEST_TYPEAHEAD, {},
      lens::LensOverlayInvocationSource::kOmniboxContextualQuery);

  EXPECT_FALSE(test_contextualizer_ptr->has_on_uploads_started_callback);
  EXPECT_TRUE(test_contextualizer_ptr->has_complete_callback);
}

TEST_F(
    LensQueryFlowRouterContextualTaskEnabledTest,
    RemoveContextualSearchContextIfNecessary_PreservesTokenReferencedByPendingSubmit) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      omnibox::kContextManagementInComposebox);

  EXPECT_CALL(*mock_lens_search_controller_, invocation_source())
      .WillRepeatedly(Return(
          lens::LensOverlayInvocationSource::kContextualTasksComposebox));
  EXPECT_CALL(*mock_lens_search_controller_, lens_overlay_query_controller())
      .WillRepeatedly(Return(mock_query_controller_.get()));

  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());

  base::UnguessableToken expected_token = base::UnguessableToken::Create();
  EXPECT_CALL(*router.mock_session_handle(), CreateContextToken())
      .WillRepeatedly(Return(expected_token));

  SkBitmap screenshot;
  screenshot.allocN32Pixels(10, 10);
  router.StartQueryFlow(screenshot, screenshot, GURL("https://example.com"),
                        "Title", {}, {}, lens::MimeType::kImage, std::nullopt,
                        1.0f, base::TimeTicks::Now());
  ASSERT_EQ(expected_token, router.overlay_tab_context_file_token());

  std::unique_ptr<content::WebContents> panel_contents =
      content::WebContentsTester::CreateTestWebContents(
          profile_.get(), content::SiteInstance::Create(profile_.get()));
  testing::NiceMock<contextual_tasks::MockContextualTasksPanelController>
      mock_panel_controller(mock_browser_window_interface_.get());
  ON_CALL(mock_panel_controller, GetActiveWebContents())
      .WillByDefault(Return(panel_contents.get()));
  ON_CALL(mock_panel_controller, GetPanelWebContentsList())
      .WillByDefault(
          Return(std::vector<content::WebContents*>{panel_contents.get()}));

  auto panel_session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_panel_handle = panel_session_handle.get();
  ON_CALL(*mock_panel_handle, search_session_id())
      .WillByDefault(Return("panel_session"));

  contextual_search::FileInfo overlay_file;
  overlay_file.file_token = expected_token;
  overlay_file.is_implicit_upload = true;
  lens::LensOverlayRequestId req_id;
  req_id.set_uuid(42);
  overlay_file.request_id = req_id;
  overlay_file.upload_status =
      contextual_search::ContextUploadStatus::kUploadSuccessful;
  overlay_file.input_data = std::make_unique<lens::ContextualInputData>();
  overlay_file.input_data->upload_type =
      lens::LensOverlayContextualInputUploadType::
          CONTEXTUAL_INPUT_UPLOAD_TYPE_CONTEXTUAL_SEARCHBOX_INITIAL_QUERY;
  std::vector<contextual_search::FileInfo> uploaded_files = {overlay_file};
  ON_CALL(*mock_panel_handle, GetUploadedContextFileInfos())
      .WillByDefault(testing::ReturnPointee(&uploaded_files));
  ON_CALL(*mock_context_controller_, GetFileInfo(expected_token))
      .WillByDefault(Return(&uploaded_files[0]));

  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
      panel_contents.get())
      ->SetTaskSession(std::nullopt, std::move(panel_session_handle), nullptr);
  router.SetSidePanelSessionHandle(mock_panel_handle);
  ON_CALL(*mock_panel_handle, GetController())
      .WillByDefault(Return(mock_context_controller_.get()));

  EXPECT_CALL(*mock_context_controller_, DeleteFile(expected_token))
      .WillOnce(Return(true));
  router.RemoveContextualSearchContextIfNecessary(false);
  testing::Mock::VerifyAndClearExpectations(mock_context_controller_.get());
  ON_CALL(*mock_context_controller_, GetFileInfo(expected_token))
      .WillByDefault(Return(&uploaded_files[0]));

  auto* user_data = contextual_tasks::ContextualTasksWebContentsUserData::
      GetOrCreateForWebContents(panel_contents.get());
  ASSERT_NE(user_data, nullptr);
  user_data->OnHandshakeComplete();
  user_data->SetSearchMessageDispatcherForTesting(base::DoNothing());
  user_data->OnLensThumbnailCreated("data:image/png;base64,crop");

  base::UnguessableToken manual_token = base::UnguessableToken::Create();
  user_data->OnTabContextUploadStarted(manual_token);
  mock_panel_handle->GetUploadedContextTokensForTesting().push_back(
      manual_token);
  mock_panel_handle->AttachTabPendingUpload(
      manual_token, 88, GURL("https://example.com/manual"), "Manual");

  content::WebContentsTester::For(panel_contents.get())
      ->TestDidReceiveMouseDownEvent();
  user_data->HandleOnSubmitQueryRequest("query text");
  ASSERT_EQ(expected_token, user_data->pending_submit_overlay_token());

  EXPECT_CALL(*mock_context_controller_, DeleteFile(_)).Times(0);
  router.RemoveContextualSearchContextIfNecessary(false);
  testing::Mock::VerifyAndClearExpectations(mock_context_controller_.get());
  ON_CALL(*mock_context_controller_, GetFileInfo(expected_token))
      .WillByDefault(Return(&uploaded_files[0]));

  user_data->OnContextUploadStatusChanged(
      manual_token, lens::MimeType::kHtml,
      contextual_search::ContextUploadStatus::kUploadSuccessful, std::nullopt);
  EXPECT_EQ(std::nullopt, user_data->pending_submit_overlay_token());

  EXPECT_CALL(*mock_context_controller_, DeleteFile(_)).Times(0);
  router.RemoveContextualSearchContextIfNecessary(false);

  router.SetSidePanelSessionHandle(nullptr);
  user_data->SetSearchMessageDispatcherForTesting(base::NullCallback());
}

TEST_F(
    LensQueryFlowRouterContextualTaskEnabledTest,
    GetSuggestInputs_ResolvesBackgroundTabSessionAndIgnoresClosedActivePanel) {
  sessions::SessionTabHelper::CreateForWebContents(
      web_contents_.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));
  SessionID tab_id = sessions::SessionTabHelper::IdForTab(web_contents_.get());

  testing::NiceMock<contextual_tasks::MockContextualTasksService>*
      mock_tasks_service = nullptr;
  contextual_tasks::ContextualTasksServiceFactory::GetInstance()
      ->SetTestingFactory(
          profile_.get(),
          base::BindRepeating(
              [](testing::NiceMock<
                     contextual_tasks::MockContextualTasksService>** out_ptr,
                 content::BrowserContext*) -> std::unique_ptr<KeyedService> {
                auto service = std::make_unique<testing::NiceMock<
                    contextual_tasks::MockContextualTasksService>>();
                *out_ptr = service.get();
                return service;
              },
              &mock_tasks_service));
  ASSERT_NE(contextual_tasks::ContextualTasksServiceFactory::GetForProfile(
                profile_.get()),
            nullptr);
  ASSERT_NE(mock_tasks_service, nullptr);

  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());

  contextual_tasks::ContextualTask bg_task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_tasks_service, GetContextualTaskForTab(tab_id))
      .WillByDefault(Return(bg_task));

  std::unique_ptr<content::WebContents> bg_panel_contents =
      content::WebContentsTester::CreateTestWebContents(
          profile_.get(), content::SiteInstance::Create(profile_.get()));
  auto bg_session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  lens::proto::LensOverlaySuggestInputs bg_inputs;
  bg_inputs.set_search_session_id("bg_session_id");
  ON_CALL(*bg_session_handle, GetSuggestInputs())
      .WillByDefault(Return(bg_inputs));
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
      bg_panel_contents.get())
      ->SetTaskSession(bg_task.GetTaskId(), std::move(bg_session_handle),
                       nullptr);

  auto fg_session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  lens::proto::LensOverlaySuggestInputs fg_inputs;
  fg_inputs.set_search_session_id("fg_session_id");
  ON_CALL(*fg_session_handle, GetSuggestInputs())
      .WillByDefault(Return(fg_inputs));

  testing::NiceMock<contextual_tasks::MockContextualTasksPanelController>
      mock_panel_controller(mock_browser_window_interface_.get());
  ON_CALL(mock_panel_controller, GetPanelWebContentsList())
      .WillByDefault(Return(std::vector<content::WebContents*>{
          nullptr, bg_panel_contents.get()}));
  ON_CALL(mock_panel_controller, GetContextualSearchSessionHandleForPanel())
      .WillByDefault(Return(fg_session_handle.get()));

  // When the tab is active and its side panel is closed, a preserved cached
  // panel `WebContents` must not be reused.
  ON_CALL(mock_tab_interface_, IsActivated()).WillByDefault(Return(true));
  ON_CALL(mock_panel_controller, IsPanelOpenForContextualTask())
      .WillByDefault(Return(false));
  EXPECT_EQ(router.GetSuggestInputs(), std::nullopt);

  // When the tab is in the background while another tab's side panel is open in
  // the foreground, the router resolves the background tab's own cached session
  // handle.
  ON_CALL(mock_tab_interface_, IsActivated()).WillByDefault(Return(false));
  ON_CALL(mock_panel_controller, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));
  std::optional<lens::proto::LensOverlaySuggestInputs> resolved_inputs =
      router.GetSuggestInputs();
  ASSERT_TRUE(resolved_inputs.has_value());
  EXPECT_EQ(resolved_inputs->search_session_id(), "bg_session_id");
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       ContextualizerDelegate_EnforcesOwningProfileAndFiltersForeignTabs) {
  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());
  auto* delegate = router.contextualizer_delegate_for_testing();
  ASSERT_NE(delegate, nullptr);

  auto attach_session_helper = [](content::WebContents* contents) {
    sessions::SessionTabHelper::CreateForWebContents(
        contents,
        base::BindRepeating(
            [](content::WebContents*) -> sessions::SessionTabHelperDelegate* {
              return nullptr;
            }));
  };

  attach_session_helper(web_contents_.get());
  const GURL kSameUrl("https://same.example.com");
  content::WebContentsTester::For(web_contents_.get())
      ->NavigateAndCommit(kSameUrl);
  const int32_t owning_id = mock_tab_interface_.GetHandle().raw_value();
  EXPECT_TRUE(delegate->IsTabValid(owning_id));
  EXPECT_EQ(delegate->GetTabUrl(owning_id), kSameUrl);
  EXPECT_TRUE(delegate->GetTabSessionId(owning_id).is_valid());

  EXPECT_CALL(*mock_tab_contextualization_controller_, GetPageContext(_))
      .WillOnce(
          [kSameUrl](
              lens::TabContextualizationController::GetPageContextCallback cb) {
            auto data = std::make_unique<lens::ContextualInputData>();
            data->page_url = kSameUrl;
            std::move(cb).Run(std::move(data));
          });
  std::unique_ptr<lens::ContextualInputData> owning_data;
  delegate->GetPageContext(
      owning_id, base::BindLambdaForTesting(
                     [&](std::unique_ptr<lens::ContextualInputData> data) {
                       owning_data = std::move(data);
                     }));
  ASSERT_NE(owning_data, nullptr);
  EXPECT_EQ(owning_data->page_url, kSameUrl);

  Profile* incognito =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  std::unique_ptr<content::WebContents> incognito_contents =
      content::WebContentsTester::CreateTestWebContents(incognito, nullptr);
  attach_session_helper(incognito_contents.get());
  content::WebContentsTester::For(incognito_contents.get())
      ->NavigateAndCommit(GURL("https://incognito.example.com"));
  tabs::MockTabInterface incognito_tab;
  ON_CALL(incognito_tab, GetProfile()).WillByDefault(Return(incognito));
  ON_CALL(incognito_tab, GetContents())
      .WillByDefault(Return(incognito_contents.get()));
  MockTabContextualizationController incognito_ctrl(&incognito_tab);
  EXPECT_CALL(incognito_ctrl, GetPageContext(_)).Times(0);

  TestingProfile other_profile;
  std::unique_ptr<content::WebContents> other_contents =
      content::WebContentsTester::CreateTestWebContents(&other_profile,
                                                        nullptr);
  attach_session_helper(other_contents.get());
  content::WebContentsTester::For(other_contents.get())
      ->NavigateAndCommit(GURL("https://other.example.com"));
  tabs::MockTabInterface other_tab;
  ON_CALL(other_tab, GetProfile()).WillByDefault(Return(&other_profile));
  ON_CALL(other_tab, GetContents()).WillByDefault(Return(other_contents.get()));
  MockTabContextualizationController other_ctrl(&other_tab);
  EXPECT_CALL(other_ctrl, GetPageContext(_)).Times(0);

  for (int32_t rejected_id :
       {incognito_tab.GetHandle().raw_value(),
        other_tab.GetHandle().raw_value(), tabs::TabHandle::NullValue}) {
    EXPECT_FALSE(delegate->IsTabValid(rejected_id));
    EXPECT_EQ(delegate->GetTabUrl(rejected_id), GURL());
    EXPECT_FALSE(delegate->GetTabSessionId(rejected_id).is_valid());
    bool context_called = false;
    std::unique_ptr<lens::ContextualInputData> received =
        std::make_unique<lens::ContextualInputData>();
    delegate->GetPageContext(
        rejected_id, base::BindLambdaForTesting(
                         [&](std::unique_ptr<lens::ContextualInputData> data) {
                           context_called = true;
                           received = std::move(data);
                         }));
    EXPECT_TRUE(context_called);
    EXPECT_EQ(received, nullptr);
  }
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       NullWebContentsAtConstruction_UsesTabProfileAndNullBothFailsClosed) {
  content::WebContentsTester::For(web_contents_.get())
      ->NavigateAndCommit(GURL("https://reattached.example.com"));

  // Unloaded tab at construction (`GetContents() == nullptr`) with a valid
  // `GetProfile()` still binds `profile_` cleanly for later tab lookups.
  ON_CALL(mock_tab_interface_, GetContents()).WillByDefault(Return(nullptr));
  TestLensQueryFlowRouter unloaded_router(mock_lens_search_controller_.get(),
                                          mock_context_controller_.get(),
                                          profile_.get());
  ON_CALL(mock_tab_interface_, GetContents())
      .WillByDefault(Return(web_contents_.get()));

  auto* unloaded_delegate =
      unloaded_router.contextualizer_delegate_for_testing();
  ASSERT_NE(unloaded_delegate, nullptr);
  const int32_t owning_id = mock_tab_interface_.GetHandle().raw_value();
  EXPECT_TRUE(unloaded_delegate->IsTabValid(owning_id));
  EXPECT_EQ(unloaded_delegate->GetTabUrl(owning_id),
            GURL("https://reattached.example.com"));

  Profile* incognito =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  tabs::MockTabInterface incognito_tab;
  ON_CALL(incognito_tab, GetProfile()).WillByDefault(Return(incognito));
  EXPECT_FALSE(
      unloaded_delegate->IsTabValid(incognito_tab.GetHandle().raw_value()));

  // When both `GetContents()` and `GetProfile()` are null at construction, the
  // delegate latches `nullptr` and fails closed on every tab lookup.
  ON_CALL(mock_tab_interface_, GetContents()).WillByDefault(Return(nullptr));
  ON_CALL(mock_tab_interface_, GetProfile()).WillByDefault(Return(nullptr));
  TestLensQueryFlowRouter null_router(mock_lens_search_controller_.get(),
                                      mock_context_controller_.get(),
                                      profile_.get());
  ON_CALL(mock_tab_interface_, GetContents())
      .WillByDefault(Return(web_contents_.get()));
  ON_CALL(mock_tab_interface_, GetProfile())
      .WillByDefault(Return(profile_.get()));

  auto* null_delegate = null_router.contextualizer_delegate_for_testing();
  ASSERT_NE(null_delegate, nullptr);
  EXPECT_FALSE(null_delegate->IsTabValid(owning_id));
  EXPECT_EQ(null_delegate->GetTabUrl(owning_id), GURL());
}

TEST_F(LensQueryFlowRouterContextualTaskEnabledTest,
       SendContextualTextQuery_RealDelegateContextualizesOwningTabOnly) {
  lens::GrantLensOverlayNeededPermissions(profile_.get());
  contextual_tasks::ContextualTasksServiceFactory::GetInstance()
      ->SetTestingFactory(
          profile_.get(),
          base::BindRepeating(
              [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
                return std::make_unique<testing::NiceMock<
                    contextual_tasks::MockContextualTasksService>>();
              }));
  sessions::SessionTabHelper::CreateForWebContents(
      web_contents_.get(),
      base::BindRepeating(
          [](content::WebContents*) -> sessions::SessionTabHelperDelegate* {
            return nullptr;
          }));
  const GURL kSameUrl("https://same.example.com");
  content::WebContentsTester::For(web_contents_.get())
      ->NavigateAndCommit(kSameUrl);

  EXPECT_CALL(*mock_lens_search_controller_, IsCurrentTabSameOrigin())
      .WillRepeatedly(Return(true));

  base::WeakPtrFactory<contextual_search::ContextualSearchContextController>
      controller_weak_factory(mock_context_controller_.get());
  std::vector<contextual_search::ContextualSearchContextController::
                  ContextUploadStatusObserver*>
      upload_observers;
  ON_CALL(*mock_context_controller_, AsWeakPtr()).WillByDefault([&]() {
    return controller_weak_factory.GetWeakPtr();
  });
  ON_CALL(*mock_context_controller_, AddObserver(_))
      .WillByDefault([&](contextual_search::ContextualSearchContextController::
                             ContextUploadStatusObserver* observer) {
        upload_observers.push_back(observer);
      });
  ON_CALL(*mock_context_controller_, RemoveObserver(_))
      .WillByDefault([&](contextual_search::ContextualSearchContextController::
                             ContextUploadStatusObserver* observer) {
        std::erase(upload_observers, observer);
      });

  TestLensQueryFlowRouter router(mock_lens_search_controller_.get(),
                                 mock_context_controller_.get(),
                                 profile_.get());
  router.SetTabContextualizationController(
      mock_tab_contextualization_controller_.get());

  // Exercise `SendContextualTextQuery` through the production
  // `query_contextualizer_` and `DesktopQueryContextualizerDelegate` without
  // calling `SetQueryContextualizerForTesting`.
  const base::UnguessableToken token = base::UnguessableToken::Create();
  ON_CALL(*router.mock_session_handle(), CreateContextToken())
      .WillByDefault(Return(token));
  EXPECT_CALL(*mock_tab_contextualization_controller_, GetPageContext(_))
      .WillOnce(
          [kSameUrl](
              lens::TabContextualizationController::GetPageContextCallback cb) {
            auto data = std::make_unique<lens::ContextualInputData>();
            data->page_url = kSameUrl;
            data->is_page_context_eligible = true;
            std::move(cb).Run(std::move(data));
          });
  bool upload_started = false;
  EXPECT_CALL(*router.mock_session_handle(), StartTabContextUploadFlow(_, _, _))
      .WillOnce([&](const base::UnguessableToken&,
                    std::unique_ptr<lens::ContextualInputData> input_data,
                    std::optional<lens::ImageEncodingOptions>) {
        ASSERT_NE(input_data, nullptr);
        EXPECT_EQ(input_data->page_url, kSameUrl);
        upload_started = true;
      });

  router.SendContextualTextQuery(
      base::Time::Now(), "summarize page",
      lens::LensOverlaySelectionType::MULTIMODAL_SUGGEST_TYPEAHEAD, {},
      lens::LensOverlayInvocationSource::kAppMenu);
  EXPECT_TRUE(upload_started);
  ASSERT_FALSE(upload_observers.empty());
  for (auto* observer : std::exchange(upload_observers, {})) {
    observer->OnControllerDestroyed();
  }
  {
    base::RunLoop flush_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, flush_loop.QuitClosure());
    flush_loop.Run();
  }

  // If `mock_tab_interface_` subsequently reports a foreign Profile, a fresh
  // submission through a router bound to `profile_` must skip `GetPageContext`.
  TestLensQueryFlowRouter second_router(mock_lens_search_controller_.get(),
                                        mock_context_controller_.get(),
                                        profile_.get());
  second_router.SetTabContextualizationController(
      mock_tab_contextualization_controller_.get());
  Profile* incognito =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ON_CALL(mock_tab_interface_, GetProfile()).WillByDefault(Return(incognito));
  EXPECT_CALL(*mock_tab_contextualization_controller_, GetPageContext(_))
      .Times(0);
  EXPECT_CALL(*second_router.mock_session_handle(),
              StartTabContextUploadFlow(_, _, _))
      .Times(0);

  second_router.SendContextualTextQuery(
      base::Time::Now(), "summarize page",
      lens::LensOverlaySelectionType::MULTIMODAL_SUGGEST_TYPEAHEAD, {},
      lens::LensOverlayInvocationSource::kAppMenu);
  for (auto* observer : std::exchange(upload_observers, {})) {
    observer->OnControllerDestroyed();
  }
  {
    base::RunLoop flush_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, flush_loop.QuitClosure());
    flush_loop.Run();
  }

  ON_CALL(mock_tab_interface_, GetProfile())
      .WillByDefault(Return(profile_.get()));
  ON_CALL(*mock_context_controller_, AsWeakPtr())
      .WillByDefault(Return(nullptr));
  ON_CALL(*mock_context_controller_, AddObserver(_)).WillByDefault(Return());
  ON_CALL(*mock_context_controller_, RemoveObserver(_)).WillByDefault(Return());
}

}  // namespace lens
