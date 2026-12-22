// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/cr_components/searchbox/contextual_searchbox_handler.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/callback_list.h"
#include "base/compiler_specific.h"
#include "base/containers/flat_set.h"
#include "base/containers/to_vector.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/strcat.h"
#include "base/test/bind.h"
#include "base/test/gmock_move_support.h"
#include "base/test/gtest_util.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/unguessable_token.h"
#include "base/version_info/channel.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/autocomplete/chrome_autocomplete_scheme_classifier.h"
#include "chrome/browser/contextual_search/contextual_search_service_factory.h"
#include "chrome/browser/contextual_search/contextual_search_web_contents_helper.h"
#include "chrome/browser/contextual_tasks/active_task_context_provider.h"
#include "chrome/browser/contextual_tasks/active_task_context_provider_impl.h"
#include "chrome/browser/contextual_tasks/contextual_tasks.mojom.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_context_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_context_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_cookie_synchronizer.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_eligibility_manager.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_toolbar.mojom.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_interface.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_delegate.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_web_contents_user_data.h"
#include "chrome/browser/contextual_tasks/smart_tab_sharing_metrics.h"
#include "chrome/browser/feature_engagement/tracker_factory.h"
#include "chrome/browser/media/webrtc/fake_desktop_media_picker_factory.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/tab_list/mock_tab_list_interface.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/contextual_search/tab_contextualization_controller.h"
#include "chrome/browser/ui/tab_ui_helper.h"
#include "chrome/browser/ui/tabs/alert/tab_alert_controller.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/drive_picker_host/drive_picker_host_controller.h"
#include "chrome/browser/ui/views/drive_picker_host/drive_picker_sanitizer.h"
#include "chrome/browser/ui/webui/cr_components/composebox/composebox_handler.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/searchbox_utils.h"
#include "chrome/browser/ui/webui/drive_picker_host/drive_picker_host_request.h"
#include "chrome/browser/ui/webui/new_tab_page/composebox/variations/composebox_fieldtrial.h"
#include "chrome/browser/ui/webui/searchbox/contextual_searchbox_test_utils.h"
#include "chrome/browser/ui/webui/searchbox/searchbox_test_utils.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_profile.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/testing_profile.h"
#include "components/contextual_search/contextual_search_metrics_recorder.h"
#include "components/contextual_search/contextual_search_service.h"
#include "components/contextual_search/footprints/public/drive_disclaimer_controller.h"
#include "components/contextual_search/footprints/public/fpop_service.h"
#include "components/contextual_search/footprints/public/proto/footprints_oneplatform.pb.h"
#include "components/contextual_search/internal/test_composebox_query_controller.h"
#include "components/contextual_search/pref_names.h"
#include "components/contextual_tasks/public/features.h"
#include "components/contextual_tasks/public/mock_contextual_tasks_service.h"
#include "components/contextual_tasks/public/prefs.h"
#include "components/contextual_tasks/public/query_contextualizer.h"
#include "components/feature_engagement/test/mock_tracker.h"
#include "components/lens/lens_features.h"
#include "components/lens/lens_overlay_invocation_source.h"
#include "components/lens/proto/server/lens_overlay_response.pb.h"
#include "components/omnibox/browser/autocomplete_input.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/autocomplete_result.h"
#include "components/omnibox/browser/fake_autocomplete_controller.h"
#include "components/omnibox/browser/mock_aim_eligibility_service.h"
#include "components/omnibox/browser/searchbox.mojom.h"
#include "components/omnibox/common/composebox_features.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/omnibox/composebox/composebox_query.mojom.h"
#include "components/omnibox/composebox/contextual_search_mojom_traits.h"
#include "components/prefs/pref_service.h"
#include "components/search/ntp_features.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/browser/desktop_capture.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/test/desktop_capture_test_utils.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/web_contents_tester.h"
#include "media/base/media_switches.h"
#include "mojo/public/cpp/base/unguessable_token_mojom_traits.h"
#include "mojo/public/cpp/test_support/fake_message_dispatch_context.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/omnibox_proto/aim_eligibility_response.pb.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_capturer.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_frame.h"
#include "ui/base/base_window.h"
#include "ui/base/test/mock_base_window.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "ui/base/webui/web_ui_util.h"
#include "ui/gfx/codec/png_codec.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chromeos/ash/components/network/network_handler_test_helper.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_MAC)
#include "base/mac/mac_util.h"
#endif  // BUILDFLAG(IS_MAC)

using contextual_search::SessionState;
using SearchUrlType =
    contextual_search::ContextualSearchContextController::SearchUrlType;

namespace {
constexpr char kClientUploadDurationQueryParameter[] = "cud";
constexpr char kQuerySubmissionTimeQueryParameter[] = "qsubts";
constexpr char kQueryText[] = "query";
constexpr char kUdmQueryParameter[] = "udm";
constexpr char kUdmQueryParameterValue[] = "50";

GURL StripTimestampsFromAimUrl(const GURL& url) {
  std::string qsubts_param;
  EXPECT_TRUE(net::GetValueForKeyInQuery(
      url, kQuerySubmissionTimeQueryParameter, &qsubts_param));

  std::string cud_param;
  EXPECT_TRUE(net::GetValueForKeyInQuery(
      url, kClientUploadDurationQueryParameter, &cud_param));

  GURL result_url = url;
  result_url = net::AppendOrReplaceQueryParameter(
      result_url, kQuerySubmissionTimeQueryParameter, std::nullopt);
  result_url = net::AppendOrReplaceQueryParameter(
      result_url, kClientUploadDurationQueryParameter, std::nullopt);
  return result_url;
}

class FakeContextualTasksUIInterface
    : public contextual_tasks::ContextualTasksUIInterface {
 public:
  FakeContextualTasksUIInterface() {
    page_receiver_ = page_remote_.BindNewPipeAndPassReceiver();
  }
  ~FakeContextualTasksUIInterface() override = default;

  // TaskInfoDelegate:
  const std::optional<base::Uuid>& GetTaskId() override {
    static const std::optional<base::Uuid> id;
    return id;
  }
  void SetTaskId(std::optional<base::Uuid> id) override {}
  const std::optional<std::string>& GetThreadId() override {
    static const std::optional<std::string> id;
    return id;
  }
  void SetThreadId(std::optional<std::string> id) override {}
  const std::optional<std::string>& GetThreadTitle() override {
    static const std::optional<std::string> title;
    return title;
  }
  void SetThreadTitle(std::optional<std::string> title) override {}
  void SetIsAiPage(bool is_ai_page) override {}
  void UpdateStateFromUrl(const GURL& url) override {}
  bool IsShownInTab() override { return false; }
  BrowserWindowInterface* GetBrowser() override { return nullptr; }
  content::WebContents* GetWebUIWebContents() override { return nullptr; }
  void OnZeroStateChange(bool is_zero_state) override {}
  void SetInNlm(bool in_nlm) override {}
  void PushTaskDetailsToPage(std::optional<base::Uuid> id,
                             const GURL& url,
                             bool replace_navigation_entry) override {}
  void PrepareForTaskChange() override {}
  void OnTaskChanged() override {}
  void MaybeTriggerPinningPromo() override {}

  // ContextualTasksUIInterface:
  mojo::Remote<contextual_tasks::mojom::Page>& GetPageRemote() override {
    return page_remote_;
  }
  contextual_tasks_toolbar::mojom::Page* GetToolbarPageRemote() override {
    return nullptr;
  }
  contextual_tasks::ContextualTasksAutoSuggestionManager*
  GetAutoSuggestionManager() override {
    return nullptr;
  }
  Profile* GetProfile() override { return nullptr; }
  void TransferNavigationToEmbeddedPage(
      content::OpenURLParams params) override {}
  void CloseSidePanel() override {}
  void OnSidePanelStateChanged() override {}
  void OnActiveTabContextStatusChanged() override {}
  void SyncAutoSuggestedTabContext() override {}
  void ResetForNewThread(const base::Uuid& task_id, const GURL& url) override {}
  void OnLensOverlayStateChanged(
      bool is_showing,
      std::optional<lens::LensOverlayInvocationSource> invocation_source)
      override {}
  bool IsLensOverlayShowing() const override { return false; }
  void StartPlatformVoiceRecognition() override {}
  void OnVoiceTranscribed(const std::string& query) override {}
  void OnPageContextEligibilityChecked(bool is_page_context_eligible) override {
  }
  bool IsActiveTabContextSuggestionShowing() const override { return false; }
  bool CanExpandToFullTab() const override { return false; }
  void MoveTaskUiToNewTab() override {}
  void UpdateExpandButtonEnabled(bool enabled) override {}
  GURL GetWebUiUrl() override { return GURL(); }
  void PostAimMessage(const lens::ClientToAimMessage& message) override {}
  contextual_search::ContextualSearchSessionHandle*
  GetOrCreateContextualSessionHandle() override {
    return nullptr;
  }
  std::unique_ptr<contextual_search::InputStateModel> TakeInputStateModel()
      override {
    return nullptr;
  }
  const std::vector<int32_t>& GetRestoredTabIds() override {
    return restored_tab_ids_;
  }
  void OnRestoredTabsFetched(
      std::vector<searchbox::mojom::TabInfoPtr> tabs) override {}
  void SetComposeboxHandler(
      contextual_tasks::ContextualTasksComposeboxHandlerInterface* handler)
      override {}
  const GURL& GetInnerFrameUrl() const override { return GURL::EmptyGURL(); }
  content::WebContents* GetInnerWebContents() const override { return nullptr; }
  bool IsContextualTasksEligibleOnInit() const override { return false; }
  bool IsInitComplete() override { return false; }
  void OnInitComplete() override {}
  void AddObserver(Observer* observer) override {}
  void RemoveObserver(Observer* observer) override {}
  bool is_history_thread_loading() const override { return false; }
  void set_is_history_thread_loading(bool loading) override {}
  base::WeakPtr<contextual_tasks::ContextualTasksUIInterface> GetWeakPtr()
      override {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  std::vector<int32_t> restored_tab_ids_;
  mojo::Remote<contextual_tasks::mojom::Page> page_remote_;
  mojo::PendingReceiver<contextual_tasks::mojom::Page> page_receiver_;
  base::WeakPtrFactory<FakeContextualTasksUIInterface> weak_ptr_factory_{this};
};

class FakeContextualSearchboxHandler : public ContextualSearchboxHandler {
 public:
  FakeContextualSearchboxHandler(
      mojo::PendingReceiver<searchbox::mojom::PageHandler> pending_page_handler,
      mojo::PendingRemote<searchbox::mojom::Page> pending_page,
      Profile* profile,
      content::WebContents* web_contents,
      std::unique_ptr<OmniboxClient> client,
      GetSessionHandleCallback get_session_callback)
      : ContextualSearchboxHandler(std::move(pending_page_handler),
                                   std::move(pending_page),
                                   profile,
                                   web_contents,
                                   std::move(client),
                                   std::move(get_session_callback)) {}
  ~FakeContextualSearchboxHandler() override {
#if !BUILDFLAG(IS_ANDROID)
    OnDrivePickerDisconnected();
#endif
  }

  using SearchboxHandler::client;
  using SearchboxHandler::SetAutocompleteControllerForTesting;

  // searchbox::mojom::PageHandler
  void ExecuteAction(uint8_t line,
                     uint8_t action_index,
                     const GURL& url,
                     base::TimeTicks match_selection_timestamp,
                     uint8_t mouse_button,
                     bool alt_key,
                     bool ctrl_key,
                     bool meta_key,
                     bool shift_key) override {}
  void OnThumbnailRemoved() override {}

  contextual_search::ContextualSearchMetricsRecorder* GetMetricsRecorder() {
    return ContextualSearchboxHandler::GetMetricsRecorder();
  }

  void NotifySessionStateChanged(
      contextual_search::SessionState session_state) {
    GetContextualSessionHandle()
        ->GetMetricsRecorder()
        ->NotifySessionStateChanged(session_state);
  }

  using ContextualSearchboxHandler::ContextualizeQueryAndOpenUrl;
  using ContextualSearchboxHandler::InitializeInputStateModel;
  using ContextualSearchboxHandler::ProcessContextAndOpenUrl;

  contextual_search::InputStateModel* input_state_model() {
    return input_state_model_.get();
  }

  void set_smart_tab_sharing_active_override(bool active) {
    smart_tab_sharing_active_override_ = active;
  }

  void clear_smart_tab_sharing_active_for_thread() {
    smart_tab_sharing_active_for_thread_.reset();
  }

  bool IsSmartTabSharingActive() const override {
    if (smart_tab_sharing_active_override_.has_value()) {
      return *smart_tab_sharing_active_override_;
    }
    return ContextualSearchboxHandler::IsSmartTabSharingActive();
  }

  void SetDrivePickerController(
      std::unique_ptr<DrivePickerHostController> controller) {
    drive_picker_controller_ = std::move(controller);
  }

  void SetDriveDisclaimerController(
      std::unique_ptr<drive_picker::DriveDisclaimerController> controller) {
    drive_disclaimer_controller_ = std::move(controller);
  }

  drive_picker::DriveDisclaimerController* drive_disclaimer_controller() {
    return drive_disclaimer_controller_.get();
  }

  bool IsDrivePickerReceiverBound() const {
    return drive_picker_result_handler_receiver_.is_bound();
  }

  void OnDrivePickerDisconnected() {
    ContextualSearchboxHandler::OnDrivePickerDisconnected();
  }

  contextual_tasks::ContextualTasksUIInterface* GetContextualTasksUiInterface()
      override {
    return &fake_ui_interface_;
  }

  bool IsContextualSearchTabSharingEligible() const override {
    return tab_sharing_eligible_;
  }

  void set_tab_sharing_eligible(bool eligible) {
    tab_sharing_eligible_ = eligible;
  }

 private:
  std::optional<bool> smart_tab_sharing_active_override_;
  bool tab_sharing_eligible_ = true;
  FakeContextualTasksUIInterface fake_ui_interface_;
};

class MockDrivePickerHostController : public DrivePickerHostController {
 public:
  MockDrivePickerHostController(
      Profile* profile,
      BrowserWindowInterface* browser_window_interface)
      : DrivePickerHostController(profile, browser_window_interface) {}
  ~MockDrivePickerHostController() override = default;
  MOCK_METHOD(void,
              ShowDrivePickerHost,
              (std::unique_ptr<drive_picker_host::DrivePickerHostRequest>),
              (override));
};

class MockFpopService : public contextual_search::FpopService {
 public:
  MOCK_METHOD(
      void,
      GetFacs,
      (const footprints::oneplatform::GetFacsRequest& request,
       base::OnceCallback<void(
           bool success,
           const footprints::oneplatform::GetFacsResponse& response)> callback),
      (override));
  MOCK_METHOD(
      void,
      UpdateActivityControlsSettings,
      (const footprints::oneplatform::UpdateActivityControlsSettingsRequest&
           request,
       base::OnceCallback<void(
           bool success,
           const footprints::oneplatform::
               UpdateActivityControlsSettingsResponse& response)> callback),
      (override));
  MOCK_METHOD(
      void,
      ShouldShowMobileConsentFlow,
      (const footprints::oneplatform::ShouldShowMobileConsentFlowRequest&
           request,
       base::OnceCallback<void(
           bool success,
           const footprints::oneplatform::ShouldShowMobileConsentFlowResponse&
               response)> callback),
      (override));
};

class MockContextualTasksContextService
    : public contextual_tasks::ContextualTasksContextService {
 public:
  explicit MockContextualTasksContextService(Profile* profile)
      : ContextualTasksContextService(profile) {}
  MOCK_METHOD(void,
              GetRelevantTabsForConversationThread,
              (const contextual_tasks::TabSelectionOptions&,
               const contextual_tasks::ConversationThread&,
               const std::vector<GURL>&,
               base::OnceCallback<
                   void(std::vector<base::WeakPtr<content::WebContents>>)>),
              (override));
  MOCK_METHOD(void,
              OnTypedQuery,
              (base::WeakPtr<BrowserWindowInterface>),
              (override));
};

class MockActiveTaskContextProvider
    : public contextual_tasks::ActiveTaskContextProvider {
 public:
  MOCK_METHOD(void, AddObserver, (Observer * observer), (override));
  MOCK_METHOD(void, RemoveObserver, (Observer * observer), (override));
  MOCK_METHOD(void, RefreshContext, (), (override));
  MOCK_METHOD(void,
              SetContextualTasksPanelController,
              (contextual_tasks::ContextualTasksPanelController*),
              (override));
  MOCK_METHOD(void,
              AddLocalTabUnderline,
              (tabs::TabHandle, content::WebContents*),
              (override));
  MOCK_METHOD(void,
              RemoveLocalTabUnderline,
              (tabs::TabHandle, content::WebContents*),
              (override));
  MOCK_METHOD(void, ClearAllLocalTabUnderlines, (), (override));
};

// A `ContextualTasksUiService` that treats g.ai as the only AI Mode host.
class FakeContextualTasksUiService
    : public contextual_tasks::ContextualTasksUiService {
 public:
  explicit FakeContextualTasksUiService(Profile* profile)
      : ContextualTasksUiService(profile,
                                 /*delegate=*/nullptr,
                                 /*contextual_tasks_service=*/nullptr,
                                 /*identity_manager=*/nullptr,
                                 /*aim_eligibility_service=*/nullptr,
                                 /*eligibility_manager=*/nullptr,
                                 /*cookie_synchronizer=*/nullptr) {}

  bool IsAiUrl(const GURL& url) override { return url.host() == "g.ai"; }
};

}  // namespace

// TODO(crbug.com/458086158): Make dedicated unit tests for the
// ContextualSessionHandle for testing query controller and metrics recorder
// interactions.
class ContextualSearchboxHandlerTest
    : public ContextualSearchboxHandlerTestHarness {
 public:
  ~ContextualSearchboxHandlerTest() override = default;

  TestingProfile::TestingFactories GetTestingFactories() const override {
    auto factories =
        ContextualSearchboxHandlerTestHarness::GetTestingFactories();
    factories.push_back(TestingProfile::TestingFactory{
        AimEligibilityServiceFactory::GetInstance(),
        base::BindRepeating([](content::BrowserContext* context)
                                -> std::unique_ptr<KeyedService> {
          Profile* profile = Profile::FromBrowserContext(context);
          return std::make_unique<MockAimEligibilityService>(
              *profile->GetPrefs(),
              /*template_url_service=*/nullptr,
              /*url_loader_factory=*/nullptr,
              /*identity_manager=*/nullptr);
        })});
    return factories;
  }

  void SetUp() override {
    ContextualSearchboxHandlerTestHarness::SetUp();

    auto* aim_service = static_cast<MockAimEligibilityService*>(
        AimEligibilityServiceFactory::GetForProfile(profile()));
    if (aim_service) {
      aim_service->config().add_input_type_configs()->set_input_type(
          omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
      aim_service->config().add_input_type_configs()->set_input_type(
          omnibox::InputType::INPUT_TYPE_LENS_FILE);
      aim_service->config().add_input_type_configs()->set_input_type(
          omnibox::InputType::INPUT_TYPE_BROWSER_TAB);

      auto* canvas_config = aim_service->config().add_tool_configs();
      canvas_config->set_tool(omnibox::ToolMode::TOOL_MODE_CANVAS);
      auto* canvas_rule = canvas_config->mutable_rule();
      canvas_rule->set_tool(omnibox::ToolMode::TOOL_MODE_CANVAS);
      canvas_rule->add_allowed_input_types(
          omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
    }
    // TODO(crbug.com/503732217): Fix tests to support lazy fetching of cluster
    // info and enable this feature by default in tests.
    scoped_feature_list_.InitWithFeatures(
        {omnibox::kComposeboxDriveContextMenuOption,
         omnibox::kForceDriveDisclaimerAccepted},
        {contextual_tasks::kContextualTasksLazyFetchClusterInfo,
         // Context management is enabled by the tests that cover it.
         omnibox::kContextManagementInComposebox});

    auto query_controller_config_params = std::make_unique<
        contextual_search::ContextualSearchContextController::ConfigParams>();
    query_controller_config_params->send_lns_surface = false;
    query_controller_config_params->enable_viewport_images = true;
    auto query_controller_ptr = std::make_unique<MockQueryController>(
        /*identity_manager=*/nullptr, url_loader_factory(),
        version_info::Channel::UNKNOWN, "en-US", template_url_service(),
        fake_variations_client(), std::move(query_controller_config_params));
    query_controller_ = query_controller_ptr.get();

    auto metrics_recorder_ptr =
        std::make_unique<MockContextualSearchMetricsRecorder>();
    ON_CALL(*metrics_recorder_ptr, RecordZeroSuggestClick)
        .WillByDefault(testing::Invoke(
            metrics_recorder_ptr.get(),
            &MockContextualSearchMetricsRecorder::RecordZeroSuggestClickBase));

    service_ = ContextualSearchServiceFactory::GetForProfile(profile());
    contextual_session_handle_ = service_->CreateSessionForTesting(
        std::move(query_controller_ptr), std::move(metrics_recorder_ptr));
    // Check the search content sharing settings to notify the session handle
    // that the policy has been checked.
    contextual_session_handle_->CheckSearchContentSharingSettings(
        profile()->GetPrefs());

    webui::SetBrowserWindowInterface(web_contents(),
                                     &mock_browser_window_interface_);

    ON_CALL(mock_browser_window_interface_, GetUnownedUserDataHost())
        .WillByDefault(testing::ReturnRef(unowned_user_data_host_));
    ON_CALL(mock_browser_window_interface_, GetProfile())
        .WillByDefault(testing::Return(profile()));
    ON_CALL(testing::Const(mock_browser_window_interface_), GetProfile())
        .WillByDefault(testing::Return(profile()));
    ON_CALL(mock_browser_window_interface_, GetWindow())
        .WillByDefault(testing::Return(&mock_base_window_));
    ON_CALL(mock_browser_window_interface_, GetFeatures())
        .WillByDefault(testing::ReturnRef(browser_window_features_));
    ON_CALL(mock_base_window_, GetNativeWindow())
        .WillByDefault(
            testing::Return(web_contents()->GetTopLevelNativeWindow()));

    web_contents()->SetDelegate(&delegate_);
    handler_ = std::make_unique<FakeContextualSearchboxHandler>(
        mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
        mock_searchbox_page_.BindAndGetRemote(), profile(), web_contents(),
        std::make_unique<TestOmniboxClient>(),
        base::BindLambdaForTesting(
            [&]() { return contextual_session_handle_.get(); }));

    auto mock_drive_picker_controller =
        std::make_unique<MockDrivePickerHostController>(
            profile(), &mock_browser_window_interface_);
    handler().SetDrivePickerController(std::move(mock_drive_picker_controller));

    // Drain the Mojo pipe and clear setup-related calls to searchbox page.
    mock_searchbox_page_.FlushForTesting();
    base::RunLoop().RunUntilIdle();
    testing::Mock::VerifyAndClearExpectations(&mock_searchbox_page_);

    ON_CALL(query_controller(), GetFileInfo)
        .WillByDefault(testing::Invoke(query_controller_.get(),
                                       &MockQueryController::FakeGetFileInfo));

    ON_CALL(query_controller(), CreateSearchUrl)
        .WillByDefault(
            [](auto&& request_info, base::OnceCallback<void(GURL)> callback) {
              GURL url("https://www.google.com/search?q=" +
                       request_info->query_text);
              for (auto const& [key, val] : request_info->additional_params) {
                url = net::AppendOrReplaceQueryParameter(url, key, val);
              }
              url = net::AppendOrReplaceQueryParameter(
                  url, kQuerySubmissionTimeQueryParameter, "0");
              url = net::AppendOrReplaceQueryParameter(
                  url, kClientUploadDurationQueryParameter, "0");
              std::move(callback).Run(url);
            });
  }

  void SubmitQueryAndWaitForNavigation() {
    content::TestNavigationObserver navigation_observer(web_contents());
    handler().SubmitQuery(kQueryText, 1, false, false, false, false,
                          /*is_voice_search=*/false);
    // The handler posts the navigation rather than starting it directly.
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return web_contents()->GetController().GetPendingEntry() != nullptr;
    }));
    auto navigation = content::NavigationSimulator::CreateFromPending(
        web_contents()->GetController());
    ASSERT_TRUE(navigation);
    auto callback = delegate_.TakeCallback();
    if (callback) {
      std::move(callback).Run(*(navigation->GetNavigationHandle()));
    }
    navigation->Commit();
    navigation_observer.Wait();
  }

  FakeContextualSearchboxHandler& handler() { return *handler_; }
  MockQueryController& query_controller() { return *query_controller_; }

  void SetupScreenshotUploadConfig() {
    profile()->GetPrefs()->SetInteger(
        contextual_search::kSearchContentSharingSettings,
        static_cast<int>(
            contextual_search::SearchContentSharingSettingsValue::kEnabled));
    scoped_config().config.mutable_composebox()->set_max_num_files(5);
    scoped_config()
        .config.mutable_composebox()
        ->mutable_attachment_upload()
        ->set_max_size_bytes(1024 * 1024);
    scoped_config()
        .config.mutable_composebox()
        ->mutable_image_upload()
        ->set_mime_types_allowed("image/png");
  }

  void SetUpMockFpopService(bool accepted) {
    SetUpMockFpopServiceWithStatus(
        accepted ? drive_picker::DriveDisclaimerController::
                       ConsentEligibilityStatus::kAlreadyConsented
                 : drive_picker::DriveDisclaimerController::
                       ConsentEligibilityStatus::kCanConsent);
  }

  void SetUpMockFpopServiceWithStatus(
      drive_picker::DriveDisclaimerController::ConsentEligibilityStatus
          status) {
    auto mock_fpop_service = std::make_unique<MockFpopService>();
    EXPECT_CALL(*mock_fpop_service,
                ShouldShowMobileConsentFlow(testing::_, testing::_))
        .WillOnce([status](const auto& request, auto callback) {
          footprints::oneplatform::ShouldShowMobileConsentFlowResponse response;
          response.mutable_should_show_flow_result()
              ->mutable_eligibility()
              ->set_status(static_cast<int32_t>(status));
          std::move(callback).Run(true, response);
        });
    handler().SetDriveDisclaimerController(
        std::make_unique<drive_picker::DriveDisclaimerController>(
            std::move(mock_fpop_service)));
  }

  MockContextualSearchMetricsRecorder* GetMetricsRecorderPtr() {
    if (handler_) {
      /* Cast since what we pass into the handler was a mock version to begin
       * with. */
      return static_cast<MockContextualSearchMetricsRecorder*>(
          handler_->GetMetricsRecorder());
    }
    return nullptr;
  }

  void TearDown() override {
    query_controller_ = nullptr;
    mock_drive_picker_controller_ = nullptr;
    metrics_recorder_ = nullptr;
    service_ = nullptr;
    handler_.reset();
    contextual_session_handle_.reset();
    delegate_.ClearCallback();
    ContextualSearchboxHandlerTestHarness::TearDown();
  }

 protected:
  testing::NiceMock<MockSearchboxPage> mock_searchbox_page_;
  std::unique_ptr<FakeContextualSearchboxHandler> handler_;
  std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
      contextual_session_handle_;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_window_interface_;
  BrowserWindowFeatures browser_window_features_;
  testing::NiceMock<ui::MockBaseWindow> mock_base_window_;
  ui::UnownedUserDataHost unowned_user_data_host_;
#if BUILDFLAG(IS_CHROMEOS)
  ash::NetworkHandlerTestHelper network_handler_test_helper_;
#endif  // BUILDFLAG(IS_CHROMEOS)
  raw_ptr<MockQueryController> query_controller_;
  raw_ptr<contextual_search::ContextualSearchService> service_;
  raw_ptr<MockContextualSearchMetricsRecorder> metrics_recorder_;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  TestWebContentsDelegate delegate_;
  raw_ptr<MockDrivePickerHostController> mock_drive_picker_controller_;
};

TEST_F(ContextualSearchboxHandlerTest,
       DriveDisclaimerControllerDoesNotCrashForIncognito) {
  // Use an incognito profile.
  Profile* incognito_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_TRUE(incognito_profile->IsOffTheRecord());

  // IdentityManager is null for incognito profiles in this test setup.
  ASSERT_EQ(nullptr, IdentityManagerFactory::GetForProfile(incognito_profile));

  // Feature is enabled by default in SetUp().

  // Create a handler for the incognito profile.
  testing::NiceMock<MockSearchboxPage> incognito_mock_searchbox_page;
  auto incognito_handler = std::make_unique<FakeContextualSearchboxHandler>(
      mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
      incognito_mock_searchbox_page.BindAndGetRemote(), incognito_profile,
      web_contents(), std::make_unique<TestOmniboxClient>(),
      base::BindLambdaForTesting(
          [&]() { return contextual_session_handle_.get(); }));

  // Without the fix, the constructor above would have crashed.
  // With the fix, the disclaimer controller should be null.
  EXPECT_EQ(nullptr, incognito_handler->drive_disclaimer_controller());
}

TEST_F(ContextualSearchboxHandlerTest, SessionStarted) {
  SessionState state_arg = SessionState::kNone;
  auto* metrics_recorder_ptr = GetMetricsRecorderPtr();
  ASSERT_THAT(metrics_recorder_ptr, testing::NotNull());

  EXPECT_CALL(query_controller(), InitializeIfNeeded);
  EXPECT_CALL(*metrics_recorder_ptr, NotifySessionStateChanged(testing::_))
      .WillOnce(testing::SaveArg<0>(&state_arg));
  handler().NotifySessionStarted();
  EXPECT_EQ(state_arg, SessionState::kSessionStarted);
}

TEST_F(ContextualSearchboxHandlerTest, ActivateMetricsFunnel) {
  auto* metrics_recorder_ptr = GetMetricsRecorderPtr();
  ASSERT_THAT(metrics_recorder_ptr, testing::NotNull());

  EXPECT_CALL(*metrics_recorder_ptr, ActivateMetricsFunnel("AiMode")).Times(1);
  handler().ActivateMetricsFunnel("AiMode");
}

TEST_F(ContextualSearchboxHandlerTest, AddFile_Pdf) {
  searchbox::mojom::SelectedFileInfoPtr file_info =
      searchbox::mojom::SelectedFileInfo::New();
  file_info->file_name = "test.pdf";
  file_info->selection_time = base::Time::Now();
  file_info->mime_type = "application/pdf";

  std::vector<uint8_t> test_data = {1, 2, 3, 4};
  auto test_data_span = base::span<const uint8_t>(test_data);
  mojo_base::BigBuffer file_data(test_data_span);

  base::MockCallback<ComposeboxHandler::AddFileContextCallback> callback;
  base::UnguessableToken controller_file_info_token;
  std::optional<base::UnguessableToken> callback_token;
  EXPECT_CALL(query_controller(), StartFileUploadFlow)
      .WillOnce(testing::SaveArg<0>(&controller_file_info_token));
  EXPECT_CALL(callback, Run).WillOnce([&](const auto& result) {
    ASSERT_TRUE(result.has_value());
    callback_token = result.value();
  });
  handler().AddFileContext(std::move(file_info), std::move(file_data),
                           callback.Get());

  EXPECT_EQ(callback_token, controller_file_info_token);
}

TEST_F(ContextualSearchboxHandlerTest, AddFile_Image) {
  searchbox::mojom::SelectedFileInfoPtr file_info =
      searchbox::mojom::SelectedFileInfo::New();
  file_info->file_name = "test.png";
  file_info->selection_time = base::Time::Now();
  file_info->mime_type = "application/image";

  std::vector<uint8_t> test_data = {1, 2, 3, 4};
  auto test_data_span = base::span<const uint8_t>(test_data);
  mojo_base::BigBuffer file_data(test_data_span);

  std::optional<lens::ImageEncodingOptions> image_options;
  base::UnguessableToken controller_file_info_token;
  EXPECT_CALL(query_controller(), StartFileUploadFlow)
      .WillOnce([&](const base::UnguessableToken& file_token, auto,
                    std::optional<lens::ImageEncodingOptions> options_arg) {
        controller_file_info_token = file_token;
        image_options = std::move(options_arg);
      });
  base::MockCallback<ComposeboxHandler::AddFileContextCallback> callback;
  std::optional<base::UnguessableToken> callback_token;
  EXPECT_CALL(callback, Run).WillOnce([&](const auto& result) {
    ASSERT_TRUE(result.has_value());
    callback_token = result.value();
  });

  handler().AddFileContext(std::move(file_info), std::move(file_data),
                           callback.Get());

  EXPECT_EQ(callback_token, controller_file_info_token);
  EXPECT_TRUE(image_options.has_value());

  auto image_upload = scoped_config().Get().config.composebox().image_upload();
  EXPECT_EQ(image_options->max_height,
            image_upload.downscale_max_image_height());
  EXPECT_EQ(image_options->max_size, image_upload.downscale_max_image_size());
  EXPECT_EQ(image_options->max_width, image_upload.downscale_max_image_width());
  EXPECT_EQ(image_options->compression_quality,
            image_upload.image_compression_quality());
}

TEST_F(ContextualSearchboxHandlerTest, SetActiveToolModeHistogram) {
  base::HistogramTester histogram_tester;
  handler().SetActiveToolMode(omnibox::TOOL_MODE_CANVAS,
                              /*is_set_by_aim=*/false);
  handler().SetActiveToolMode(omnibox::TOOL_MODE_DEEP_SEARCH,
                              /*is_set_by_aim=*/false);
  handler().SetActiveToolMode(omnibox::TOOL_MODE_CANVAS,
                              /*is_set_by_aim=*/false);

  histogram_tester.ExpectTotalCount(
      "ContextualSearch.Tools.ChangedByAIM.NewTabPage", 0);
}

TEST_F(ContextualSearchboxHandlerTest, SetActiveModelModeHistogram) {
  base::HistogramTester histogram_tester;
  handler().SetActiveModelMode(omnibox::MODEL_MODE_GEMINI_PRO,
                               /*is_set_by_aim=*/false);
  handler().SetActiveModelMode(omnibox::MODEL_MODE_GEMINI_REGULAR,
                               /*is_set_by_aim=*/false);
  handler().SetActiveModelMode(omnibox::MODEL_MODE_GEMINI_PRO,
                               /*is_set_by_aim=*/false);

  histogram_tester.ExpectTotalCount(
      "ContextualSearch.Models.ChangedByAIM.NewTabPage", 0);
}

TEST_F(ContextualSearchboxHandlerTest, SetActiveToolModeSetByServerHistogram) {
  base::HistogramTester histogram_tester;
  handler().SetActiveToolMode(omnibox::TOOL_MODE_CANVAS,
                              /*is_set_by_aim=*/true);
  handler().SetActiveToolMode(omnibox::TOOL_MODE_DEEP_SEARCH,
                              /*is_set_by_aim=*/true);
  handler().SetActiveToolMode(omnibox::TOOL_MODE_CANVAS,
                              /*is_set_by_aim=*/true);

  histogram_tester.ExpectBucketCount(
      "ContextualSearch.Tools.ChangedByAIM.NewTabPage",
      omnibox::TOOL_MODE_CANVAS, 2);
  histogram_tester.ExpectBucketCount(
      "ContextualSearch.Tools.ChangedByAIM.NewTabPage",
      omnibox::TOOL_MODE_DEEP_SEARCH, 1);
  histogram_tester.ExpectTotalCount(
      "ContextualSearch.Tools.ChangedByAIM.NewTabPage", 3);
}

TEST_F(ContextualSearchboxHandlerTest, SetActiveModelModeSetByServerHistogram) {
  base::HistogramTester histogram_tester;
  handler().SetActiveModelMode(omnibox::MODEL_MODE_GEMINI_PRO,
                               /*is_set_by_aim=*/true);
  handler().SetActiveModelMode(omnibox::MODEL_MODE_GEMINI_REGULAR,
                               /*is_set_by_aim=*/true);
  handler().SetActiveModelMode(omnibox::MODEL_MODE_GEMINI_PRO,
                               /*is_set_by_aim=*/true);

  histogram_tester.ExpectBucketCount(
      "ContextualSearch.Models.ChangedByAIM.NewTabPage",
      omnibox::MODEL_MODE_GEMINI_PRO, 2);
  histogram_tester.ExpectBucketCount(
      "ContextualSearch.Models.ChangedByAIM.NewTabPage",
      omnibox::MODEL_MODE_GEMINI_REGULAR, 1);
  histogram_tester.ExpectTotalCount(
      "ContextualSearch.Models.ChangedByAIM.NewTabPage", 3);
}

using ContextualSearchboxHandlerDeathTest = ContextualSearchboxHandlerTest;

// Each death check runs in its own test case so TSan runs stay well below the
// test launcher timeout.
TEST_F(ContextualSearchboxHandlerDeathTest,
       SetActiveToolModeNegativeKeyCheckFails) {
  EXPECT_CHECK_DEATH(handler().SetActiveToolMode(-1, false));
}

TEST_F(ContextualSearchboxHandlerDeathTest,
       RecordToolSelectionActionNegativeKeyCheckFails) {
  EXPECT_CHECK_DEATH(handler().RecordToolSelectionAction(-1));
}

TEST_F(ContextualSearchboxHandlerDeathTest,
       SetActiveModelModeNegativeKeyCheckFails) {
  EXPECT_CHECK_DEATH(handler().SetActiveModelMode(-1, false));
}

TEST_F(ContextualSearchboxHandlerDeathTest,
       RecordModelSelectionActionNegativeKeyCheckFails) {
  EXPECT_CHECK_DEATH(handler().RecordModelSelectionAction(-1));
}

TEST_F(ContextualSearchboxHandlerTest, ClearFiles) {
  searchbox::mojom::SelectedFileInfoPtr file_info =
      searchbox::mojom::SelectedFileInfo::New();
  file_info->file_name = "test.png";
  file_info->selection_time = base::Time::Now();
  file_info->mime_type = "application/image";

  std::vector<uint8_t> test_data = {1, 2, 3, 4};
  auto test_data_span = base::span<const uint8_t>(test_data);
  mojo_base::BigBuffer file_data(test_data_span);

  std::optional<lens::ImageEncodingOptions> image_options;
  base::UnguessableToken controller_file_info_token;
  EXPECT_CALL(query_controller(), StartFileUploadFlow)
      .WillOnce([&](const base::UnguessableToken& file_token, auto,
                    std::optional<lens::ImageEncodingOptions> options_arg) {
        controller_file_info_token = file_token;
        image_options = std::move(options_arg);
      });
  base::MockCallback<ComposeboxHandler::AddFileContextCallback> callback;
  std::optional<base::UnguessableToken> callback_token;
  EXPECT_CALL(callback, Run).WillOnce([&](const auto& result) {
    ASSERT_TRUE(result.has_value());
    callback_token = result.value();
  });

  handler().AddFileContext(std::move(file_info), std::move(file_data),
                           callback.Get());
  EXPECT_EQ(handler().GetUploadedContextTokens().size(), 1u);

  EXPECT_CALL(query_controller(), ClearFiles).Times(0);
  EXPECT_CALL(mock_searchbox_page_, OnInputStateChanged).Times(1);
  handler().ClearFiles(/*should_block_auto_suggested_tabs=*/false);
  EXPECT_EQ(handler().GetUploadedContextTokens().size(), 0u);
}

TEST_F(ContextualSearchboxHandlerTest, AddFile_PolicyDisabled) {
  profile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kDisabled));

  searchbox::mojom::SelectedFileInfoPtr file_info =
      searchbox::mojom::SelectedFileInfo::New();
  file_info->file_name = "test.pdf";
  file_info->selection_time = base::Time::Now();
  file_info->mime_type = "application/pdf";

  std::vector<uint8_t> test_data = {1, 2, 3, 4};
  auto test_data_span = base::span<const uint8_t>(test_data);
  mojo_base::BigBuffer file_data(test_data_span);

  base::MockCallback<ComposeboxHandler::AddFileContextCallback> callback;
  base::expected<base::UnguessableToken,
                 contextual_search::ContextUploadErrorType>
      callback_result =
          base::ok(base::UnguessableToken());  // Initialize with dummy

  EXPECT_CALL(query_controller(), StartFileUploadFlow).Times(0);
  EXPECT_CALL(callback, Run).WillOnce(testing::SaveArg<0>(&callback_result));
  handler().AddFileContext(std::move(file_info), std::move(file_data),
                           callback.Get());

  EXPECT_FALSE(callback_result.has_value());
  EXPECT_EQ(callback_result.error(),
            contextual_search::ContextUploadErrorType::kBrowserProcessingError);
}

TEST_F(ContextualSearchboxHandlerTest, AddFile_PolicyToggled) {
  // Start with disabled.
  profile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kDisabled));

  searchbox::mojom::SelectedFileInfoPtr file_info_1 =
      searchbox::mojom::SelectedFileInfo::New();
  file_info_1->file_name = "test1.pdf";
  file_info_1->mime_type = "application/pdf";
  std::vector<uint8_t> test_data_1 = {1};
  auto test_data_span_1 = base::span<const uint8_t>(test_data_1);
  mojo_base::BigBuffer file_data_1(test_data_span_1);

  base::MockCallback<ComposeboxHandler::AddFileContextCallback> callback_1;
  base::expected<base::UnguessableToken,
                 contextual_search::ContextUploadErrorType>
      callback_result_1 =
          base::ok(base::UnguessableToken());  // Initialize with dummy

  EXPECT_CALL(query_controller(), StartFileUploadFlow).Times(0);
  EXPECT_CALL(callback_1, Run)
      .WillOnce(testing::SaveArg<0>(&callback_result_1));
  handler().AddFileContext(std::move(file_info_1), std::move(file_data_1),
                           callback_1.Get());

  EXPECT_FALSE(callback_result_1.has_value());
  EXPECT_EQ(callback_result_1.error(),
            contextual_search::ContextUploadErrorType::kBrowserProcessingError);

  // Enable policy.
  profile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kEnabled));

  searchbox::mojom::SelectedFileInfoPtr file_info_2 =
      searchbox::mojom::SelectedFileInfo::New();
  file_info_2->file_name = "test2.pdf";
  file_info_2->mime_type = "application/pdf";
  std::vector<uint8_t> test_data_2 = {2};
  auto test_data_span_2 = base::span<const uint8_t>(test_data_2);
  mojo_base::BigBuffer file_data_2(test_data_span_2);

  base::MockCallback<ComposeboxHandler::AddFileContextCallback> callback_2;
  std::optional<base::UnguessableToken> callback_token_2;

  EXPECT_CALL(query_controller(), StartFileUploadFlow).Times(1);
  EXPECT_CALL(callback_2, Run).WillOnce([&](const auto& result) {
    ASSERT_TRUE(result.has_value());
    callback_token_2 = result.value();
  });
  handler().AddFileContext(std::move(file_info_2), std::move(file_data_2),
                           callback_2.Get());

  EXPECT_TRUE(callback_token_2.has_value());
}

TEST_F(ContextualSearchboxHandlerTest, AddFileFromBrowser_PolicyDisabled) {
  profile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kDisabled));

  std::string file_name = "test.pdf";
  std::string mime_type = "application/pdf";
  std::vector<uint8_t> test_data = {1, 2, 3, 4};
  auto test_data_span = base::span<const uint8_t>(test_data);
  mojo_base::BigBuffer file_data(test_data_span);
  std::optional<lens::ImageEncodingOptions> image_options;

  base::MockCallback<ComposeboxHandler::AddFileContextCallback> callback;
  base::expected<base::UnguessableToken,
                 contextual_search::ContextUploadErrorType>
      callback_result =
          base::ok(base::UnguessableToken());  // Initialize with dummy

  EXPECT_CALL(query_controller(), StartFileUploadFlow).Times(0);
  EXPECT_CALL(callback, Run).WillOnce(testing::SaveArg<0>(&callback_result));
  handler().AddFileContextFromBrowser(file_name, mime_type,
                                      std::move(file_data), image_options,
                                      callback.Get());

  EXPECT_FALSE(callback_result.has_value());
  EXPECT_EQ(callback_result.error(),
            contextual_search::ContextUploadErrorType::kBrowserProcessingError);
}

TEST_F(ContextualSearchboxHandlerTest, AddFileFromBrowser_PolicyEnabled) {
  profile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kEnabled));

  scoped_config().config.mutable_composebox()->set_max_num_files(5);
  scoped_config()
      .config.mutable_composebox()
      ->mutable_attachment_upload()
      ->set_max_size_bytes(100);
  scoped_config()
      .config.mutable_composebox()
      ->mutable_attachment_upload()
      ->set_mime_types_allowed("application/pdf");

  std::string file_name = "test.pdf";
  std::string mime_type = "application/pdf";
  std::vector<uint8_t> test_data = {1, 2, 3, 4};
  auto test_data_span = base::span<const uint8_t>(test_data);
  mojo_base::BigBuffer file_data(test_data_span);
  std::optional<lens::ImageEncodingOptions> image_options;

  base::MockCallback<ComposeboxHandler::AddFileContextCallback> callback;
  base::UnguessableToken controller_file_info_token;
  std::optional<base::UnguessableToken> callback_token;

  EXPECT_CALL(query_controller(), StartFileUploadFlow)
      .WillOnce(testing::SaveArg<0>(&controller_file_info_token));
  EXPECT_CALL(callback, Run).WillOnce([&](const auto& result) {
    ASSERT_TRUE(result.has_value());
    callback_token = result.value();
  });
  handler().AddFileContextFromBrowser(file_name, mime_type,
                                      std::move(file_data), image_options,
                                      callback.Get());

  EXPECT_EQ(callback_token, controller_file_info_token);
  EXPECT_TRUE(callback_token.has_value());
}

TEST_F(ContextualSearchboxHandlerTest,
       AddFileFromBrowser_DeepSearchNotAllowed) {
  profile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kEnabled));

  // Set the active tool to Deep Search.
  handler().input_state_model()->SetActiveTool(omnibox::TOOL_MODE_DEEP_SEARCH);

  std::string file_name = "test.pdf";
  std::string mime_type = "application/pdf";
  std::vector<uint8_t> test_data = {1, 2, 3};
  mojo_base::BigBuffer file_data(test_data);

  base::test::TestFuture<base::expected<
      base::UnguessableToken, contextual_search::ContextUploadErrorType>>
      future;
  handler().AddFileContextFromBrowser(file_name, mime_type,
                                      std::move(file_data), std::nullopt,
                                      future.GetCallback());

  auto result = future.Take();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), contextual_search::ContextUploadErrorType::
                                kBrowserProcessingFileUploadNotAllowedError);
}

TEST_F(ContextualSearchboxHandlerTest, AddFileFromBrowser_DisabledInputType) {
  profile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kEnabled));

  // Set the active tool to something other than Unspecified or Deep Search.
  omnibox::InputState state = handler().input_state_model()->GetInputState();
  state.active_tool = omnibox::TOOL_MODE_IMAGE_GEN;
  state.disabled_input_types.push_back(omnibox::INPUT_TYPE_LENS_FILE);
  handler().input_state_model()->set_state_for_testing(state);

  std::string file_name = "test.pdf";
  std::string mime_type = "application/pdf";
  std::vector<uint8_t> test_data = {1, 2, 3};
  mojo_base::BigBuffer file_data(test_data);

  base::test::TestFuture<base::expected<
      base::UnguessableToken, contextual_search::ContextUploadErrorType>>
      future;
  handler().AddFileContextFromBrowser(file_name, mime_type,
                                      std::move(file_data), std::nullopt,
                                      future.GetCallback());

  auto result = future.Take();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), contextual_search::ContextUploadErrorType::
                                kBrowserProcessingUnsupportedFileTypeError);
}

TEST_F(ContextualSearchboxHandlerTest, AddFileFromBrowser_FileEmpty) {
  profile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kEnabled));

  std::string file_name = "empty.pdf";
  std::string mime_type = "application/pdf";
  std::vector<uint8_t> test_data = {};
  mojo_base::BigBuffer file_data(test_data);

  base::test::TestFuture<base::expected<
      base::UnguessableToken, contextual_search::ContextUploadErrorType>>
      future;
  handler().AddFileContextFromBrowser(file_name, mime_type,
                                      std::move(file_data), std::nullopt,
                                      future.GetCallback());

  auto result = future.Take();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), contextual_search::ContextUploadErrorType::
                                kBrowserProcessingFileEmptyError);
}

TEST_F(ContextualSearchboxHandlerTest, AddFileFromBrowser_FileTooLarge) {
  profile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kEnabled));

  // Set the maximum file size to 2 bytes.
  scoped_config()
      .config.mutable_composebox()
      ->mutable_attachment_upload()
      ->set_max_size_bytes(2);

  std::string file_name = "large.pdf";
  std::string mime_type = "application/pdf";
  std::vector<uint8_t> test_data = {1, 2, 3};  // 3 bytes > 2 bytes limit
  mojo_base::BigBuffer file_data(test_data);

  base::test::TestFuture<base::expected<
      base::UnguessableToken, contextual_search::ContextUploadErrorType>>
      future;
  handler().AddFileContextFromBrowser(file_name, mime_type,
                                      std::move(file_data), std::nullopt,
                                      future.GetCallback());

  auto result = future.Take();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), contextual_search::ContextUploadErrorType::
                                kBrowserProcessingFileTooLargeError);
}

TEST_F(ContextualSearchboxHandlerTest,
       AddFileFromBrowser_ImageSizeLimitDefaultLimitsAllImages) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kComposeboxImageFileSizeLimit,
      {{"max_image_size_bytes", "10"}, {"limit_all_images", "true"}});

  profile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kEnabled));

  scoped_config()
      .config.mutable_composebox()
      ->mutable_attachment_upload()
      ->set_max_size_bytes(100);
  scoped_config()
      .config.mutable_composebox()
      ->mutable_attachment_upload()
      ->set_mime_types_allowed("application/pdf");
  scoped_config()
      .config.mutable_composebox()
      ->mutable_image_upload()
      ->set_mime_types_allowed("image/png,image/heic");

  // 15-byte HEIC and PNG exceed the 10-byte image limit.
  for (const std::string& mime_type : {"image/heic", "image/png"}) {
    std::vector<uint8_t> test_data(15, 1);
    base::test::TestFuture<base::expected<
        base::UnguessableToken, contextual_search::ContextUploadErrorType>>
        future;
    handler().AddFileContextFromBrowser("large_image", mime_type,
                                        mojo_base::BigBuffer(test_data),
                                        std::nullopt, future.GetCallback());
    auto result = future.Take();
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), contextual_search::ContextUploadErrorType::
                                  kBrowserProcessingFileTooLargeError);
  }
}

TEST_F(ContextualSearchboxHandlerTest,
       AddFileFromBrowser_ImageSizeLimitFallbackLimitsHeifOnly) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kComposeboxImageFileSizeLimit,
      {{"max_image_size_bytes", "10"}, {"limit_all_images", "false"}});

  profile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kEnabled));

  scoped_config().config.mutable_composebox()->set_max_num_files(5);
  scoped_config()
      .config.mutable_composebox()
      ->mutable_attachment_upload()
      ->set_max_size_bytes(100);
  scoped_config()
      .config.mutable_composebox()
      ->mutable_image_upload()
      ->set_mime_types_allowed("image/png,image/heic");

  // 15-byte HEIC fails when limit_all_images=false.
  {
    std::vector<uint8_t> heic_data(15, 1);
    base::test::TestFuture<base::expected<
        base::UnguessableToken, contextual_search::ContextUploadErrorType>>
        future;
    handler().AddFileContextFromBrowser("photo.heic", "image/heic",
                                        mojo_base::BigBuffer(heic_data),
                                        std::nullopt, future.GetCallback());
    auto result = future.Take();
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), contextual_search::ContextUploadErrorType::
                                  kBrowserProcessingFileTooLargeError);
  }

  // 15-byte PNG succeeds when limit_all_images=false (under 100-byte attachment
  // limit).
  {
    EXPECT_CALL(query_controller(), StartFileUploadFlow);
    std::vector<uint8_t> png_data(15, 1);
    base::test::TestFuture<base::expected<
        base::UnguessableToken, contextual_search::ContextUploadErrorType>>
        future;
    handler().AddFileContextFromBrowser("photo.png", "image/png",
                                        mojo_base::BigBuffer(png_data),
                                        std::nullopt, future.GetCallback());
    auto result = future.Take();
    EXPECT_TRUE(result.has_value());
  }
}

TEST_F(ContextualSearchboxHandlerTest, AddFileFromBrowser_UnsupportedType) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndDisableFeature(
      lens::features::kLensSendRawFileMediaTypes);

  profile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kEnabled));

  // Only allow PDF.
  scoped_config()
      .config.mutable_composebox()
      ->mutable_attachment_upload()
      ->set_mime_types_allowed("application/pdf");
  scoped_config()
      .config.mutable_composebox()
      ->mutable_image_upload()
      ->set_mime_types_allowed("");

  std::string file_name = "test.txt";
  std::string mime_type = "text/plain";
  std::vector<uint8_t> test_data = {1, 2, 3};
  mojo_base::BigBuffer file_data(test_data);

  base::test::TestFuture<base::expected<
      base::UnguessableToken, contextual_search::ContextUploadErrorType>>
      future;
  handler().AddFileContextFromBrowser(file_name, mime_type,
                                      std::move(file_data), std::nullopt,
                                      future.GetCallback());

  auto result = future.Take();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), contextual_search::ContextUploadErrorType::
                                kBrowserProcessingUnsupportedFileTypeError);
}

TEST_F(ContextualSearchboxHandlerTest, AddFileFromBrowser_MaxImagesExceeded) {
  profile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kEnabled));

  omnibox::InputState state = handler().input_state_model()->GetInputState();
  state.max_inputs_by_type[omnibox::INPUT_TYPE_LENS_IMAGE] = 0;
  handler().input_state_model()->set_state_for_testing(state);

  scoped_config()
      .config.mutable_composebox()
      ->mutable_image_upload()
      ->set_mime_types_allowed("image/jpeg");

  std::string file_name = "test.jpg";
  std::string mime_type = "image/jpeg";
  std::vector<uint8_t> test_data = {1, 2, 3};
  mojo_base::BigBuffer file_data(test_data);

  base::test::TestFuture<base::expected<
      base::UnguessableToken, contextual_search::ContextUploadErrorType>>
      future;
  handler().AddFileContextFromBrowser(file_name, mime_type,
                                      std::move(file_data), std::nullopt,
                                      future.GetCallback());

  auto result = future.Take();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), contextual_search::ContextUploadErrorType::
                                kBrowserProcessingMaxImagesExceededError);
}

TEST_F(ContextualSearchboxHandlerTest, AddFileFromBrowser_MaxPdfsExceeded) {
  profile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kEnabled));

  omnibox::InputState state = handler().input_state_model()->GetInputState();
  state.max_inputs_by_type[omnibox::INPUT_TYPE_LENS_FILE] = 0;
  handler().input_state_model()->set_state_for_testing(state);

  scoped_config()
      .config.mutable_composebox()
      ->mutable_attachment_upload()
      ->set_mime_types_allowed("application/pdf");

  std::string file_name = "test.pdf";
  std::string mime_type = "application/pdf";
  std::vector<uint8_t> test_data = {1, 2, 3};
  mojo_base::BigBuffer file_data(test_data);

  base::test::TestFuture<base::expected<
      base::UnguessableToken, contextual_search::ContextUploadErrorType>>
      future;
  handler().AddFileContextFromBrowser(file_name, mime_type,
                                      std::move(file_data), std::nullopt,
                                      future.GetCallback());

  auto result = future.Take();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), contextual_search::ContextUploadErrorType::
                                kBrowserProcessingMaxPdfsExceededError);
}

TEST_F(ContextualSearchboxHandlerTest, AddFileFromBrowser_MaxFilesExceeded) {
  profile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kEnabled));

  omnibox::InputState state = handler().input_state_model()->GetInputState();
  state.max_inputs_by_type[omnibox::INPUT_TYPE_BROWSER_TAB] = 0;
  handler().input_state_model()->set_state_for_testing(state);

  scoped_config()
      .config.mutable_composebox()
      ->mutable_attachment_upload()
      ->set_mime_types_allowed("tab");

  std::string file_name = "test.tab";
  std::string mime_type = "tab";
  std::vector<uint8_t> test_data = {1, 2, 3};
  mojo_base::BigBuffer file_data(test_data);

  base::test::TestFuture<base::expected<
      base::UnguessableToken, contextual_search::ContextUploadErrorType>>
      future;
  handler().AddFileContextFromBrowser(file_name, mime_type,
                                      std::move(file_data), std::nullopt,
                                      future.GetCallback());

  auto result = future.Take();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), contextual_search::ContextUploadErrorType::
                                kBrowserProcessingMaxFilesExceededError);
}

TEST_F(ContextualSearchboxHandlerTest,
       AddFileFromBrowser_MaxTotalFilesExceeded) {
  profile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kEnabled));

  omnibox::InputState state = handler().input_state_model()->GetInputState();
  state.max_total_inputs = 0;
  state.max_inputs_by_type[omnibox::INPUT_TYPE_LENS_FILE] =
      1;  // bypass specific type check
  handler().input_state_model()->set_state_for_testing(state);

  scoped_config()
      .config.mutable_composebox()
      ->mutable_attachment_upload()
      ->set_mime_types_allowed("application/pdf");

  std::string file_name = "test.pdf";
  std::string mime_type = "application/pdf";
  std::vector<uint8_t> test_data = {1, 2, 3};
  mojo_base::BigBuffer file_data(test_data);

  base::test::TestFuture<base::expected<
      base::UnguessableToken, contextual_search::ContextUploadErrorType>>
      future;
  handler().AddFileContextFromBrowser(file_name, mime_type,
                                      std::move(file_data), std::nullopt,
                                      future.GetCallback());

  auto result = future.Take();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), contextual_search::ContextUploadErrorType::
                                kBrowserProcessingMaxFilesExceededError);
}

TEST_F(ContextualSearchboxHandlerTest, SubmitQuery) {
  std::vector<SessionState> session_states;
  auto* metrics_recorder_ptr = GetMetricsRecorderPtr();
  ASSERT_THAT(metrics_recorder_ptr, testing::NotNull());

  EXPECT_CALL(*metrics_recorder_ptr, NotifySessionStateChanged(testing::_))
      .Times(3)
      .WillRepeatedly([&](SessionState session_state) {
        session_states.push_back(session_state);
      });
  EXPECT_CALL(*metrics_recorder_ptr,
              NotifyQuerySubmitted(testing::_, testing::_, testing::_,
                                   testing::_, testing::_))
      .Times(1)
      .WillOnce(testing::Invoke(
          metrics_recorder_ptr,
          &MockContextualSearchMetricsRecorder::NotifyQuerySubmittedBase));

  // Start the session.
  EXPECT_CALL(query_controller(), InitializeIfNeeded)
      .Times(1)
      .WillOnce(testing::Invoke(&query_controller(),
                                &MockQueryController::InitializeIfNeededBase));

  // There should be no delayed uploads if there are no cached tab snapshot.
  EXPECT_CALL(query_controller(),
              StartFileUploadFlow(testing::_, testing::NotNull(), testing::_))
      .Times(0);

  handler().NotifySessionStarted();

  SubmitQueryAndWaitForNavigation();

  std::unique_ptr<ComposeboxQueryController::CreateSearchUrlRequestInfo>
      search_url_request_info = std::make_unique<
          ComposeboxQueryController::CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = kQueryText;
  search_url_request_info->query_start_time = base::Time::Now();
  search_url_request_info->additional_params = {
      {kUdmQueryParameter, kUdmQueryParameterValue}};
  base::test::TestFuture<GURL> future;
  query_controller().CreateSearchUrl(std::move(search_url_request_info),
                                     future.GetCallback());
  GURL expected_url = future.Take();
  GURL actual_url =
      web_contents()->GetController().GetLastCommittedEntry()->GetURL();

  // Ensure navigation occurred.
  EXPECT_EQ(StripTimestampsFromAimUrl(expected_url),
            StripTimestampsFromAimUrl(actual_url));

  EXPECT_THAT(session_states,
              testing::ElementsAre(SessionState::kSessionStarted,
                                   SessionState::kQuerySubmitted,
                                   SessionState::kNavigationOccurred));
}

TEST_F(ContextualSearchboxHandlerTest, SubmitQuery_VoiceSearch) {
  bool was_voice_search = false;
  EXPECT_CALL(query_controller(), CreateSearchUrl)
      .WillOnce(
          [&](auto&& request_info, base::OnceCallback<void(GURL)> callback) {
            was_voice_search = request_info->is_voice_search;
          });

  handler().SubmitQuery(kQueryText, 1, false, false, false, false,
                        /*is_voice_search=*/true);
  EXPECT_TRUE(was_voice_search);
}

TEST_F(ContextualSearchboxHandlerTest, SubmitQuery_DelayUpload) {
  // Arrange

  std::vector<SessionState> session_states;
  auto* metrics_recorder_ptr = GetMetricsRecorderPtr();
  ASSERT_THAT(metrics_recorder_ptr, testing::NotNull());

  EXPECT_CALL(*metrics_recorder_ptr, NotifySessionStateChanged(testing::_))
      .Times(3)
      .WillRepeatedly([&](SessionState session_state) {
        session_states.push_back(session_state);
      });
  EXPECT_CALL(*metrics_recorder_ptr,
              NotifyQuerySubmitted(testing::_, testing::_, testing::_,
                                   testing::_, testing::_))
      .Times(1)
      .WillOnce(testing::Invoke(
          metrics_recorder_ptr,
          &MockContextualSearchMetricsRecorder::NotifyQuerySubmittedBase));

  // Start the session.
  EXPECT_CALL(query_controller(), InitializeIfNeeded)
      .Times(1)
      .WillOnce(testing::Invoke(&query_controller(),
                                &MockQueryController::InitializeIfNeededBase));

  // Set a cached tab context snapshot.
  auto token = base::UnguessableToken::Create();
  handler()
      .GetContextualSessionHandle()
      ->GetUploadedContextTokensForTesting()
      .push_back(token);
  handler().tab_context_snapshot_ =
      std::make_pair(token, std::make_unique<lens::ContextualInputData>());
  ASSERT_TRUE(handler().tab_context_snapshot_.has_value());

  // The file should be uploaded if there is a cached tab snapshot.
  EXPECT_CALL(query_controller(),
              StartFileUploadFlow(testing::_, testing::NotNull(), testing::_))
      .Times(1);

  handler().NotifySessionStarted();

  // Act
  SubmitQueryAndWaitForNavigation();

  // Assert
  // Once the cached tab snapshot is uploaded, it should be cleared.
  ASSERT_FALSE(handler().tab_context_snapshot_.has_value());

  std::unique_ptr<ComposeboxQueryController::CreateSearchUrlRequestInfo>
      search_url_request_info = std::make_unique<
          ComposeboxQueryController::CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = kQueryText;
  search_url_request_info->query_start_time = base::Time::Now();
  search_url_request_info->file_tokens.push_back(token);
  search_url_request_info->additional_params = {
      {kUdmQueryParameter, kUdmQueryParameterValue}};
  base::test::TestFuture<GURL> future;
  query_controller().CreateSearchUrl(std::move(search_url_request_info),
                                     future.GetCallback());
  GURL expected_url = future.Take();
  GURL actual_url =
      web_contents()->GetController().GetLastCommittedEntry()->GetURL();

  // Ensure navigation occurred.
  EXPECT_EQ(StripTimestampsFromAimUrl(expected_url),
            StripTimestampsFromAimUrl(actual_url));

  EXPECT_THAT(session_states,
              testing::ElementsAre(SessionState::kSessionStarted,
                                   SessionState::kQuerySubmitted,
                                   SessionState::kNavigationOccurred));
}

TEST_F(ContextualSearchboxHandlerTest, SubmitQuery_TabAttachmentCount) {
  // Arrange
  auto* metrics_recorder_ptr = GetMetricsRecorderPtr();
  ASSERT_THAT(metrics_recorder_ptr, testing::NotNull());

  EXPECT_CALL(*metrics_recorder_ptr, NotifySessionStateChanged(testing::_))
      .Times(3);
  EXPECT_CALL(*metrics_recorder_ptr,
              NotifyQuerySubmitted(testing::_, testing::_, testing::_,
                                   testing::_, testing::_))
      .WillOnce(testing::Invoke(
          metrics_recorder_ptr,
          &MockContextualSearchMetricsRecorder::NotifyQuerySubmittedBase));

  // Start the session.
  EXPECT_CALL(query_controller(), InitializeIfNeeded)
      .WillOnce(testing::Invoke(&query_controller(),
                                &MockQueryController::InitializeIfNeededBase));

  auto token_tab = base::UnguessableToken::Create();

  auto& uploaded_tokens = handler()
                              .GetContextualSessionHandle()
                              ->GetUploadedContextTokensForTesting();
  uploaded_tokens.push_back(token_tab);

  query_controller().AddTabFileInfoForTesting(
      token_tab, GURL("https://www.google.com"),
      lens::MimeType::kAnnotatedPageContent);

  handler().NotifySessionStarted();

  // Act
  SubmitQueryAndWaitForNavigation();

  // Assert
  histogram_tester().ExpectUniqueSample(
      "ContextualSearch.Query.AttachmentCount.Tab.NewTabPage", 1, 1);
}

class SmartTabSharingTest : public ContextualSearchboxHandlerTestHarness {
 public:
  ~SmartTabSharingTest() override = default;

  TestingProfile::TestingFactories GetTestingFactories() const override {
    auto factories =
        ContextualSearchboxHandlerTestHarness::GetTestingFactories();
    factories.emplace_back(
        feature_engagement::TrackerFactory::GetInstance(),
        base::BindRepeating([](content::BrowserContext* context)
                                -> std::unique_ptr<KeyedService> {
          auto tracker = std::make_unique<
              testing::NiceMock<feature_engagement::test::MockTracker>>();
          ON_CALL(*tracker, IsInFeatureTestMode)
              .WillByDefault(testing::Return(true));
          return tracker;
        }));
    return factories;
  }

  feature_engagement::test::MockTracker* mock_tracker() {
    return static_cast<feature_engagement::test::MockTracker*>(
        feature_engagement::TrackerFactory::GetForBrowserContext(profile()));
  }

  void SetUp() override {
    ContextualSearchboxHandlerTestHarness::SetUp();

    webui::SetBrowserWindowInterface(web_contents(),
                                     &mock_browser_window_interface_);

    ON_CALL(mock_browser_window_interface_, GetUnownedUserDataHost())
        .WillByDefault(testing::ReturnRef(unowned_user_data_host_));
    ON_CALL(mock_browser_window_interface_, GetWeakPtr())
        .WillByDefault(testing::Return(weak_factory_.GetWeakPtr()));
    ON_CALL(mock_browser_window_interface_, GetProfile())
        .WillByDefault(testing::Return(profile()));
    ON_CALL(testing::Const(mock_browser_window_interface_), GetProfile())
        .WillByDefault(testing::Return(profile()));

    feature_list_.InitWithFeaturesAndParameters(
        {{contextual_tasks::kContextualTasks, {}},
         {contextual_tasks::kContextualTasksForceEntryPointEligibility, {}},
         {contextual_tasks::kContextualTasksContext,
          {{"ContextualTasksContextSmartTabSharing", "true"}}},
         {contextual_tasks::
              kContextualTasksContextSmartTabSharingDefaultOnAvailability,
          {}}},
        {});

    auto query_controller_config_params = std::make_unique<
        contextual_search::ContextualSearchContextController::ConfigParams>();
    query_controller_config_params->send_lns_surface = false;
    query_controller_config_params->enable_viewport_images = true;
    auto query_controller_ptr = std::make_unique<MockQueryController>(
        /*identity_manager=*/nullptr, url_loader_factory(),
        version_info::Channel::UNKNOWN, "en-US", template_url_service(),
        fake_variations_client(), std::move(query_controller_config_params));
    query_controller_ = query_controller_ptr.get();

    auto metrics_recorder_ptr =
        std::make_unique<MockContextualSearchMetricsRecorder>();
    ON_CALL(*metrics_recorder_ptr, RecordZeroSuggestClick)
        .WillByDefault(testing::Invoke(
            metrics_recorder_ptr.get(),
            &MockContextualSearchMetricsRecorder::RecordZeroSuggestClickBase));

    service_ = ContextualSearchServiceFactory::GetForProfile(profile());
    contextual_session_handle_ = service_->CreateSessionForTesting(
        std::move(query_controller_ptr), std::move(metrics_recorder_ptr));
    contextual_session_handle_->CheckSearchContentSharingSettings(
        profile()->GetPrefs());

    web_contents()->SetDelegate(&delegate_);

    // Set testing factory BEFORE creating handler.
    contextual_tasks::ContextualTasksContextServiceFactory::GetInstance()
        ->SetTestingFactory(
            profile(),
            base::BindRepeating(
                [](SmartTabSharingTest* test, content::BrowserContext* context)
                    -> std::unique_ptr<KeyedService> {
                  auto service =
                      std::make_unique<MockContextualTasksContextService>(
                          static_cast<Profile*>(context));
                  test->mock_service_ = service.get();
                  return service;
                },
                this));

    contextual_tasks::ContextualTasksServiceFactory::GetInstance()
        ->SetTestingFactory(
            profile(),
            base::BindRepeating([](content::BrowserContext* context)
                                    -> std::unique_ptr<KeyedService> {
              return std::make_unique<testing::NiceMock<
                  contextual_tasks::MockContextualTasksService>>();
            }));

    handler_ = std::make_unique<FakeContextualSearchboxHandler>(
        mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
        mock_searchbox_page_.BindAndGetRemote(), profile(), web_contents(),
        std::make_unique<TestOmniboxClient>(),
        base::BindLambdaForTesting(
            [&]() { return contextual_session_handle_.get(); }));

    // Drain the Mojo pipe and clear setup-related calls to searchbox page.
    mock_searchbox_page_.FlushForTesting();
    base::RunLoop().RunUntilIdle();
    testing::Mock::VerifyAndClearExpectations(&mock_searchbox_page_);

    ON_CALL(query_controller(), CreateSearchUrl)
        .WillByDefault(
            [](auto&& request_info, base::OnceCallback<void(GURL)> callback) {
              GURL url(base::StrCat({"https://www.google.com/search?q=",
                                     request_info->query_text}));
              url = net::AppendOrReplaceQueryParameter(url, "qsubts", "0");
              url = net::AppendOrReplaceQueryParameter(url, "cud", "0");
              std::move(callback).Run(url);
            });
  }

  void SubmitQueryAndWaitForNavigation() {
    content::TestNavigationObserver navigation_observer(web_contents());
    handler().SubmitQuery(kQueryText, 1, false, false, false, false,
                          /*is_voice_search=*/false);
    // The handler posts the navigation rather than starting it directly.
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return web_contents()->GetController().GetPendingEntry() != nullptr;
    }));
    auto navigation = content::NavigationSimulator::CreateFromPending(
        web_contents()->GetController());
    ASSERT_TRUE(navigation);
    auto callback = delegate_.TakeCallback();
    if (callback) {
      std::move(callback).Run(*(navigation->GetNavigationHandle()));
    }
    navigation->Commit();
    navigation_observer.Wait();
  }

  FakeContextualSearchboxHandler& handler() { return *handler_; }
  MockQueryController& query_controller() { return *query_controller_; }

  void TearDown() override {
    auto* mock_service = static_cast<MockContextualTasksContextService*>(
        contextual_tasks::ContextualTasksContextServiceFactory::GetForProfile(
            profile()));
    if (mock_service) {
      testing::Mock::VerifyAndClearExpectations(mock_service);
    }
    mock_service_ = nullptr;
    query_controller_ = nullptr;
    handler_.reset();
    service_ = nullptr;
    delegate_.ClearCallback();
    ContextualSearchboxHandlerTestHarness::TearDown();
  }

 protected:
  testing::NiceMock<MockSearchboxPage> mock_searchbox_page_;
  std::unique_ptr<FakeContextualSearchboxHandler> handler_;
  base::test::ScopedFeatureList feature_list_;
  raw_ptr<MockContextualTasksContextService> mock_service_;
  std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
      contextual_session_handle_;
  TestWebContentsDelegate delegate_;
  raw_ptr<MockQueryController> query_controller_;
  raw_ptr<contextual_search::ContextualSearchService> service_;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_window_interface_;
  ui::UnownedUserDataHost unowned_user_data_host_;
  base::WeakPtrFactory<MockBrowserWindowInterface> weak_factory_{
      &mock_browser_window_interface_};
};

TEST_F(SmartTabSharingTest, IsSmartTabSharingActive_ReadsPref) {
  profile()->GetPrefs()->SetBoolean(
      contextual_tasks::kContextualTasksShareOpenTabsEveryThread, true);
  EXPECT_TRUE(handler().IsSmartTabSharingActive());

  profile()->GetPrefs()->SetBoolean(
      contextual_tasks::kContextualTasksShareOpenTabsEveryThread, false);
  EXPECT_FALSE(handler().IsSmartTabSharingActive());
}

TEST_F(SmartTabSharingTest, IsSmartTabSharingActive_AvailabilityDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      contextual_tasks::
          kContextualTasksContextSmartTabSharingDefaultOnAvailability);

  profile()->GetPrefs()->SetBoolean(
      contextual_tasks::kContextualTasksShareOpenTabsEveryThread, true);
  EXPECT_FALSE(handler().IsSmartTabSharingActive());
}

TEST_F(SmartTabSharingTest, QueryAutocomplete_CallsOnTypedQueryWhenActive) {
  handler().set_smart_tab_sharing_active_override(true);

  ASSERT_TRUE(mock_service_);
  EXPECT_CALL(*mock_service_, OnTypedQuery(testing::_)).Times(1);

  handler().QueryAutocomplete(
      0, /*tab_id=*/std::nullopt, u"test",
      /*prevent_inline_autocomplete=*/false, 0,
      omnibox::SuggestInventory::SUGGEST_INVENTORY_DEFAULT,
      /*is_on_focus=*/false, /*keyword=*/"",
      searchbox::mojom::InputMethod::kKeyboard);
}

TEST_F(SmartTabSharingTest,
       QueryAutocomplete_DoesNotCallOnTypedQueryWhenInactive) {
  handler().set_smart_tab_sharing_active_override(false);

  ASSERT_TRUE(mock_service_);
  EXPECT_CALL(*mock_service_, OnTypedQuery(testing::_)).Times(0);

  handler().QueryAutocomplete(
      0, /*tab_id=*/std::nullopt, u"test",
      /*prevent_inline_autocomplete=*/false, 0,
      omnibox::SuggestInventory::SUGGEST_INVENTORY_DEFAULT,
      /*is_on_focus=*/false, /*keyword=*/"",
      searchbox::mojom::InputMethod::kKeyboard);
}

TEST_F(SmartTabSharingTest, SubmitQuery_SmartTabSharingOverrideDisabled) {
  handler().set_smart_tab_sharing_active_override(false);

  ASSERT_TRUE(mock_service_);

  EXPECT_CALL(*mock_service_,
              GetRelevantTabsForConversationThread(testing::_, testing::_,
                                                   testing::_, testing::_))
      .Times(0);

  SubmitQueryAndWaitForNavigation();
  histogram_tester().ExpectUniqueSample(
      "ContextualSearch.SmartTabSharing.ThreadWithTabsSubmitted", false, 1);
}

TEST_F(SmartTabSharingTest,
       SubmitQuery_SmartTabSharingOverrideEnabledAndActive) {
  ASSERT_TRUE(mock_service_);

  handler().set_smart_tab_sharing_active_override(true);

  EXPECT_CALL(*mock_service_,
              GetRelevantTabsForConversationThread(testing::_, testing::_,
                                                   testing::_, testing::_))
      .Times(1)
      .WillOnce([](const auto& options, const auto& conversation_thread,
                   const auto& explicit_urls, auto callback) {
        ASSERT_FALSE(options.min_model_score.has_value());
        std::move(callback).Run({});
      });

  SubmitQueryAndWaitForNavigation();
  histogram_tester().ExpectUniqueSample(
      "ContextualSearch.SmartTabSharing.ThreadWithTabsSubmitted", true, 1);
}

TEST_F(SmartTabSharingTest,
       SubmitQuery_ContextualizesSameProfileTabsAndRejectsForeignTabs) {
  ASSERT_TRUE(mock_service_);
  handler().set_smart_tab_sharing_active_override(true);

  struct ScopedCandidateTab {
    ScopedCandidateTab(Profile* owner, const GURL& url)
        : contents(content::WebContentsTester::CreateTestWebContents(owner,
                                                                     nullptr)),
          ctrl(&tab) {
      sessions::SessionTabHelper::CreateForWebContents(
          contents.get(),
          base::BindRepeating(
              [](content::WebContents*) -> sessions::SessionTabHelperDelegate* {
                return nullptr;
              }));
      content::WebContentsTester::For(contents.get())->NavigateAndCommit(url);
      tabs::TabLookupFromWebContents::CreateForWebContents(contents.get(),
                                                           &tab);
      ON_CALL(tab, GetProfile()).WillByDefault(testing::Return(owner));
      ON_CALL(tab, GetContents())
          .WillByDefault(testing::Return(contents.get()));
    }

    std::unique_ptr<content::WebContents> contents;
    tabs::MockTabInterface tab;
    MockTabContextualizationController ctrl;
  };

  const GURL kSameUrl("https://same.example.com");
  ScopedCandidateTab same_tab(profile(), kSameUrl);
  Profile* incognito =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ScopedCandidateTab incognito_tab(incognito,
                                   GURL("https://incognito.example.com"));
  TestingProfile other_profile;
  ScopedCandidateTab other_tab(&other_profile,
                               GURL("https://other.example.com"));

  int same_calls = 0;
  EXPECT_CALL(same_tab.ctrl, GetPageContext(testing::_))
      .WillOnce(
          [&](lens::TabContextualizationController::GetPageContextCallback cb) {
            ++same_calls;
            auto data = std::make_unique<lens::ContextualInputData>();
            data->page_url = kSameUrl;
            data->tab_session_id =
                sessions::SessionTabHelper::IdForTab(same_tab.contents.get());
            data->is_page_context_eligible = true;
            std::move(cb).Run(std::move(data));
          });
  EXPECT_CALL(incognito_tab.ctrl, GetPageContext(testing::_)).Times(0);
  EXPECT_CALL(other_tab.ctrl, GetPageContext(testing::_)).Times(0);

  std::vector<GURL> uploaded_urls;
  EXPECT_CALL(query_controller(), StartFileUploadFlow)
      .WillOnce([&](const base::UnguessableToken& file_token,
                    std::unique_ptr<lens::ContextualInputData> input_data,
                    std::optional<lens::ImageEncodingOptions>) {
        ASSERT_NE(input_data, nullptr);
        if (input_data->page_url.has_value()) {
          uploaded_urls.push_back(*input_data->page_url);
        }
        query_controller().NotifySuccess(file_token);
      });

  EXPECT_CALL(*mock_service_,
              GetRelevantTabsForConversationThread(testing::_, testing::_,
                                                   testing::_, testing::_))
      .WillOnce(
          [&](const contextual_tasks::TabSelectionOptions&,
              const contextual_tasks::ConversationThread&,
              const std::vector<GURL>&,
              base::OnceCallback<void(
                  std::vector<base::WeakPtr<content::WebContents>>)> callback) {
            std::move(callback).Run({same_tab.contents->GetWeakPtr(),
                                     incognito_tab.contents->GetWeakPtr(),
                                     other_tab.contents->GetWeakPtr()});
          });

  SubmitQueryAndWaitForNavigation();

  EXPECT_EQ(same_calls, 1);
  EXPECT_THAT(uploaded_urls, testing::ElementsAre(kSameUrl));
}

TEST_F(SmartTabSharingTest, SubmitQuery_NullProfileFailsClosed) {
  ASSERT_TRUE(mock_service_);

  testing::NiceMock<MockSearchboxPage> null_page;
  FakeContextualSearchboxHandler null_handler(
      mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
      null_page.BindAndGetRemote(), /*profile=*/nullptr, web_contents(),
      std::make_unique<TestOmniboxClient>(), base::BindLambdaForTesting([&]() {
        return contextual_session_handle_.get();
      }));
  null_handler.set_smart_tab_sharing_active_override(true);

  std::unique_ptr<content::WebContents> same_contents =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  tabs::MockTabInterface same_tab;
  tabs::TabLookupFromWebContents::CreateForWebContents(same_contents.get(),
                                                       &same_tab);
  ON_CALL(same_tab, GetProfile()).WillByDefault(testing::Return(profile()));
  ON_CALL(same_tab, GetContents())
      .WillByDefault(testing::Return(same_contents.get()));
  MockTabContextualizationController same_ctrl(&same_tab);
  EXPECT_CALL(same_ctrl, GetPageContext(testing::_)).Times(0);
  EXPECT_CALL(*mock_service_,
              GetRelevantTabsForConversationThread(testing::_, testing::_,
                                                   testing::_, testing::_))
      .Times(0);
  EXPECT_CALL(query_controller(), StartFileUploadFlow).Times(0);

  null_handler.SubmitQuery(kQueryText, 1, false, false, false, false,
                           /*is_voice_search=*/false);
  EXPECT_EQ(web_contents()->GetController().GetPendingEntry(), nullptr);
}

TEST_F(SmartTabSharingTest,
       ProcessContextAndOpenUrl_NullSessionOrServiceFailsClosed) {
  ASSERT_TRUE(mock_service_);

  // Null ContextualSearchSessionHandle fails closed without navigating.
  {
    testing::NiceMock<MockSearchboxPage> null_session_page;
    FakeContextualSearchboxHandler null_session_handler(
        mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
        null_session_page.BindAndGetRemote(), profile(), web_contents(),
        std::make_unique<TestOmniboxClient>(),
        base::BindLambdaForTesting(
            []() -> contextual_search::ContextualSearchSessionHandle* {
              return nullptr;
            }));
    null_session_handler.set_smart_tab_sharing_active_override(true);
    null_session_handler.SubmitQuery(kQueryText, 1, false, false, false, false,
                                     /*is_voice_search=*/false);
    EXPECT_EQ(web_contents()->GetController().GetPendingEntry(), nullptr);
  }

  // Null ContextualSearchService fails closed without navigating. Use a
  // separate TestingProfile so replacing the factory does not free the
  // service still referenced by `contextual_session_handle_`.
  TestingProfile no_service_profile;
  ContextualSearchServiceFactory::GetInstance()->SetTestingFactory(
      &no_service_profile,
      base::BindRepeating(
          [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
            return nullptr;
          }));
  std::unique_ptr<content::WebContents> no_service_contents =
      content::WebContentsTester::CreateTestWebContents(&no_service_profile,
                                                        nullptr);
  testing::NiceMock<MockSearchboxPage> no_service_page;
  FakeContextualSearchboxHandler no_service_handler(
      mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
      no_service_page.BindAndGetRemote(), &no_service_profile,
      no_service_contents.get(), std::make_unique<TestOmniboxClient>(),
      base::BindLambdaForTesting(
          [&]() { return contextual_session_handle_.get(); }));
  no_service_handler.set_smart_tab_sharing_active_override(true);
  EXPECT_CALL(*mock_service_,
              GetRelevantTabsForConversationThread(testing::_, testing::_,
                                                   testing::_, testing::_))
      .Times(0);
  no_service_handler.SubmitQuery(kQueryText, 1, false, false, false, false,
                                 /*is_voice_search=*/false);
  EXPECT_EQ(no_service_contents->GetController().GetPendingEntry(), nullptr);

  // Missing session in ContextualSearchService (GetSession() returns nullptr)
  // fails closed without crashing or navigating.
  TestingProfile missing_session_profile;
  auto* missing_session_service =
      ContextualSearchServiceFactory::GetForProfile(&missing_session_profile);
  ASSERT_NE(missing_session_service, nullptr);
  ASSERT_EQ(missing_session_service->GetSession(
                contextual_session_handle_->session_id(),
                contextual_session_handle_->invocation_source()),
            nullptr);
  std::unique_ptr<content::WebContents> missing_session_contents =
      content::WebContentsTester::CreateTestWebContents(
          &missing_session_profile, nullptr);
  testing::NiceMock<MockSearchboxPage> missing_session_page;
  FakeContextualSearchboxHandler missing_session_handler(
      mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
      missing_session_page.BindAndGetRemote(), &missing_session_profile,
      missing_session_contents.get(), std::make_unique<TestOmniboxClient>(),
      base::BindLambdaForTesting(
          [&]() { return contextual_session_handle_.get(); }));
  missing_session_handler.ProcessContextAndOpenUrl(
      GURL("https://www.google.com/search?udm=50&q=query"),
      ui::mojom::WindowOpenDisposition::kCurrentTab);
  EXPECT_EQ(missing_session_contents->GetController().GetPendingEntry(),
            nullptr);
}

TEST_F(SmartTabSharingTest, SetSmartTabSharingActive_FeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(contextual_tasks::kContextualTasksContext);

  EXPECT_FALSE(handler().IsSmartTabSharingActive());

  handler().SetSmartTabSharingActive(true);
  EXPECT_FALSE(handler().IsSmartTabSharingActive());
}

TEST_F(SmartTabSharingTest, SetSmartTabSharingActive_AvailabilityDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      contextual_tasks::
          kContextualTasksContextSmartTabSharingDefaultOnAvailability);

  EXPECT_CALL(*mock_tracker(), NotifyEvent("smart_tab_sharing_activated"))
      .Times(1);
  EXPECT_CALL(*mock_tracker(), ShouldTriggerHelpUI(testing::_)).Times(0);

  profile()->GetPrefs()->SetBoolean(
      contextual_tasks::kContextualTasksShareOpenTabsEveryThread, false);

  handler().SetSmartTabSharingActive(true);
}

TEST_F(SmartTabSharingTest,
       SetSmartTabSharingActive_AvailabilityEnabled_RequestPromo) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      contextual_tasks::
          kContextualTasksContextSmartTabSharingDefaultOnAvailability);

  EXPECT_CALL(*mock_tracker(), NotifyEvent("smart_tab_sharing_activated"))
      .Times(1);
  EXPECT_CALL(*mock_tracker(),
              ShouldTriggerHelpUI(testing::Ref(
                  feature_engagement::kIPHSmartTabSharingDefaultOnFeature)))
      .Times(1)
      .WillOnce(testing::Return(false));

  profile()->GetPrefs()->SetBoolean(
      contextual_tasks::kContextualTasksShareOpenTabsEveryThread, false);

  handler().SetSmartTabSharingActive(true);
}

TEST_F(SmartTabSharingTest,
       SetSmartTabSharingActive_AvailabilityEnabled_StsAlreadyDefaultOn) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      contextual_tasks::
          kContextualTasksContextSmartTabSharingDefaultOnAvailability);

  EXPECT_CALL(*mock_tracker(), NotifyEvent("smart_tab_sharing_activated"))
      .Times(1);
  EXPECT_CALL(*mock_tracker(), ShouldTriggerHelpUI(testing::_)).Times(0);

  profile()->GetPrefs()->SetBoolean(
      contextual_tasks::kContextualTasksShareOpenTabsEveryThread, true);

  handler().SetSmartTabSharingActive(true);
}

TEST_F(SmartTabSharingTest, GetSmartTabSharingActive) {
  handler().SetSmartTabSharingActive(true);
  base::test::TestFuture<bool> future;
  handler().GetSmartTabSharingActive(future.GetCallback());
  EXPECT_TRUE(future.Get());
}

TEST_F(SmartTabSharingTest, InitializationFromPref) {
  profile()->GetPrefs()->SetBoolean(
      contextual_tasks::kContextualTasksShareOpenTabsEveryThread, true);

  // Recreate handler to test initialization.
  mock_searchbox_page_.receiver_.reset();
  auto handler = std::make_unique<FakeContextualSearchboxHandler>(
      mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
      mock_searchbox_page_.BindAndGetRemote(), profile(), web_contents(),
      std::make_unique<TestOmniboxClient>(), base::BindLambdaForTesting([&]() {
        return contextual_session_handle_.get();
      }));

  EXPECT_TRUE(handler->IsSmartTabSharingActive());
}

TEST_F(SmartTabSharingTest, FallbackToPrefChanges) {
  EXPECT_FALSE(handler().IsSmartTabSharingActive());

  profile()->GetPrefs()->SetBoolean(
      contextual_tasks::kContextualTasksShareOpenTabsEveryThread, true);
  EXPECT_TRUE(handler().IsSmartTabSharingActive());

  handler().SetSmartTabSharingActive(false);
  EXPECT_FALSE(handler().IsSmartTabSharingActive());

  // Now that it is overridden, changing the pref should NOT take effect!
  profile()->GetPrefs()->SetBoolean(
      contextual_tasks::kContextualTasksShareOpenTabsEveryThread, true);
  EXPECT_FALSE(handler().IsSmartTabSharingActive());
}

TEST_F(SmartTabSharingTest, SetSmartTabSharingActive_ClearsFiles) {
  auto file_info = searchbox::mojom::SelectedFileInfo::New();
  file_info->file_name = "test.png";
  file_info->selection_time = base::Time::Now();
  file_info->mime_type = "application/image";
  std::vector<uint8_t> test_data = {1, 2, 3, 4};
  auto test_data_span = base::span<const uint8_t>(test_data);
  mojo_base::BigBuffer file_data(test_data_span);

  base::MockCallback<ComposeboxHandler::AddFileContextCallback> callback;
  EXPECT_CALL(callback, Run).WillOnce([](const auto& result) {
    ASSERT_TRUE(result.has_value());
  });

  handler().AddFileContext(std::move(file_info), std::move(file_data),
                           callback.Get());
  EXPECT_EQ(handler().GetUploadedContextTokens().size(), 1u);

  // Toggling STS ON should clear uploaded files.
  handler().SetSmartTabSharingActive(true);
  EXPECT_EQ(handler().GetUploadedContextTokens().size(), 0u);

  // Add file again.
  auto file_info2 = searchbox::mojom::SelectedFileInfo::New();
  file_info2->file_name = "test2.png";
  file_info2->selection_time = base::Time::Now();
  file_info2->mime_type = "application/image";
  mojo_base::BigBuffer file_data2(test_data_span);
  base::MockCallback<ComposeboxHandler::AddFileContextCallback> callback2;
  EXPECT_CALL(callback2, Run).WillOnce([](const auto& result) {
    ASSERT_TRUE(result.has_value());
  });
  handler().AddFileContext(std::move(file_info2), std::move(file_data2),
                           callback2.Get());
  EXPECT_EQ(handler().GetUploadedContextTokens().size(), 1u);

  // Toggling STS OFF should also clear uploaded files.
  handler().SetSmartTabSharingActive(false);
  EXPECT_EQ(handler().GetUploadedContextTokens().size(), 0u);
}

TEST_F(SmartTabSharingTest, SubmitQuery_PersistsSmartTabSharingActive) {
  handler().SetSmartTabSharingActive(true);
  EXPECT_TRUE(handler().IsSmartTabSharingActive());

  ASSERT_TRUE(mock_service_);
  EXPECT_CALL(*mock_service_,
              GetRelevantTabsForConversationThread(testing::_, testing::_,
                                                   testing::_, testing::_))
      .Times(1)
      .WillOnce([](const auto& options, const auto& conversation_thread,
                   const auto& explicit_urls,
                   auto callback) { std::move(callback).Run({}); });

  SubmitQueryAndWaitForNavigation();

  auto* helper =
      ContextualSearchWebContentsHelper::FromWebContents(web_contents());
  ASSERT_TRUE(helper);
  auto* new_session_handle = helper->session_handle();
  ASSERT_TRUE(new_session_handle);
  EXPECT_TRUE(new_session_handle->smart_tab_sharing_active().has_value());
  EXPECT_TRUE(*new_session_handle->smart_tab_sharing_active());
}

TEST_F(SmartTabSharingTest, SubmitQuery_PersistsSmartTabSharingInactive) {
  handler().SetSmartTabSharingActive(false);
  EXPECT_FALSE(handler().IsSmartTabSharingActive());

  ASSERT_TRUE(mock_service_);
  EXPECT_CALL(*mock_service_,
              GetRelevantTabsForConversationThread(testing::_, testing::_,
                                                   testing::_, testing::_))
      .Times(0);

  SubmitQueryAndWaitForNavigation();

  auto* helper =
      ContextualSearchWebContentsHelper::FromWebContents(web_contents());
  ASSERT_TRUE(helper);
  auto* new_session_handle = helper->session_handle();
  ASSERT_TRUE(new_session_handle);
  EXPECT_TRUE(new_session_handle->smart_tab_sharing_active().has_value());
  EXPECT_FALSE(*new_session_handle->smart_tab_sharing_active());
}

TEST_F(SmartTabSharingTest,
       SubmitQuery_ComposeboxEverywhereDoesNotUseBrowserWindowContext) {
  static_cast<TestOmniboxClient*>(handler().client())
      ->location_bar_model()
      ->set_page_classification(
          metrics::OmniboxEventProto::COMPOSEBOX_EVERYWHERE);
  handler().SetSmartTabSharingActive(true);
  EXPECT_TRUE(handler().IsSmartTabSharingActive());

  ASSERT_TRUE(mock_service_);
  EXPECT_CALL(*mock_service_,
              GetRelevantTabsForConversationThread(testing::_, testing::_,
                                                   testing::_, testing::_))
      .Times(0);

  SubmitQueryAndWaitForNavigation();
}

TEST_F(SmartTabSharingTest, LogMenuOptionClickedMetrics) {
  ASSERT_TRUE(contextual_tasks::ContextualTasksContextService::
                  GetIsSmartTabSharingEnabled(profile()));

  handler().SetSmartTabSharingActive(true);
  histogram_tester().ExpectUniqueSample(
      "ContextualSearch.SmartTabSharing.MenuOptionClicked",
      contextual_tasks::SmartTabSharingToggleState::kToggledOn, 1);

  handler().SetSmartTabSharingActive(false);
  histogram_tester().ExpectBucketCount(
      "ContextualSearch.SmartTabSharing.MenuOptionClicked",
      contextual_tasks::SmartTabSharingToggleState::kToggledOff, 1);
}

TEST_F(SmartTabSharingTest, LogOptOutMidThread) {
  ASSERT_TRUE(contextual_tasks::ContextualTasksContextService::
                  GetIsSmartTabSharingEnabled(profile()));

  // Enable STS.
  handler().SetSmartTabSharingActive(true);
  histogram_tester().ExpectUniqueSample(
      "ContextualSearch.SmartTabSharing.MenuOptionClicked",
      contextual_tasks::SmartTabSharingToggleState::kToggledOn, 1);

  // Add a turn to session handle.
  contextual_tasks::ThreadTurn turn;
  turn.query = "test";
  contextual_session_handle_->AddThreadTurn(turn);

  // Disable STS.
  handler().SetSmartTabSharingActive(false);

  // Verify kToggledOff is logged.
  histogram_tester().ExpectBucketCount(
      "ContextualSearch.SmartTabSharing.MenuOptionClicked",
      contextual_tasks::SmartTabSharingToggleState::kToggledOff, 1);

  // Verify OptOutMidThread is logged.
  histogram_tester().ExpectUniqueSample(
      "ContextualSearch.SmartTabSharing.OptOutMidThread", true, 1);
}

TEST_F(SmartTabSharingTest, ResetSmartTabSharing_DeactivatesSts) {
  EXPECT_CALL(mock_searchbox_page_, UpdateSmartTabSharingActive(true)).Times(1);
  handler().SetSmartTabSharingActive(true);
  mock_searchbox_page_.FlushForTesting();
  ASSERT_TRUE(handler().IsSmartTabSharingActive());
  ASSERT_EQ(contextual_session_handle_->smart_tab_sharing_active(), true);

  // The page learns the new value from the reply, not from a push.
  EXPECT_CALL(mock_searchbox_page_, UpdateSmartTabSharingActive(testing::_))
      .Times(0);
  base::test::TestFuture<bool> future;
  handler().ResetSmartTabSharing(future.GetCallback());
  mock_searchbox_page_.FlushForTesting();

  EXPECT_FALSE(future.Get());
  EXPECT_FALSE(handler().IsSmartTabSharingActive());
  EXPECT_EQ(contextual_session_handle_->smart_tab_sharing_active(),
            std::nullopt);
  EXPECT_FALSE(
      contextual_session_handle_->smart_tab_sharing_toggled_since_last_turn());
  EXPECT_TRUE(
      contextual_session_handle_->sts_toggled_removed_contexts().empty());
  // Clearing the override is not a user toggle.
  histogram_tester().ExpectBucketCount(
      "ContextualSearch.SmartTabSharing.MenuOptionClicked",
      contextual_tasks::SmartTabSharingToggleState::kToggledOff, 0);

  // Subsequent activation pushes to the page again because last-sent was reset.
  EXPECT_CALL(mock_searchbox_page_, UpdateSmartTabSharingActive(true)).Times(1);
  handler().SetSmartTabSharingActive(true);
  mock_searchbox_page_.FlushForTesting();
}

TEST_F(SmartTabSharingTest, ResetSmartTabSharing_RestoresPrefDefault) {
  profile()->GetPrefs()->SetBoolean(
      contextual_tasks::kContextualTasksShareOpenTabsEveryThread, true);
  ASSERT_TRUE(handler().IsSmartTabSharingActive());

  handler().SetSmartTabSharingActive(false);
  ASSERT_FALSE(handler().IsSmartTabSharingActive());
  ASSERT_TRUE(
      contextual_session_handle_->smart_tab_sharing_toggled_since_last_turn());

  base::test::TestFuture<bool> future;
  handler().ResetSmartTabSharing(future.GetCallback());
  EXPECT_TRUE(future.Get());
  EXPECT_TRUE(handler().IsSmartTabSharingActive());
  EXPECT_EQ(contextual_session_handle_->smart_tab_sharing_active(),
            std::nullopt);
  EXPECT_FALSE(
      contextual_session_handle_->smart_tab_sharing_toggled_since_last_turn());
  EXPECT_TRUE(
      contextual_session_handle_->sts_toggled_removed_contexts().empty());
}

TEST_F(SmartTabSharingTest, ResetSmartTabSharing_UpdatesInputState) {
  handler().InitializeInputStateModel();
  ASSERT_TRUE(handler().input_state_model());

  handler().SetSmartTabSharingActive(true);
  ASSERT_TRUE(handler().input_state_model()->IsSmartTabSharingActive());

  // Subscribers must be told about the reset so dependent UI can update.
  int notifications = 0;
  base::CallbackListSubscription subscription =
      handler().input_state_model()->Subscribe(base::BindRepeating(
          [](int* count, const omnibox::InputState&) { ++(*count); },
          &notifications));

  base::test::TestFuture<bool> future;
  handler().ResetSmartTabSharing(future.GetCallback());
  ASSERT_TRUE(future.Wait());
  EXPECT_FALSE(handler().input_state_model()->IsSmartTabSharingActive());
  EXPECT_GT(notifications, 0);
}

TEST_F(ContextualSearchboxHandlerTest, OnInputStateChanged) {
  omnibox::InputState received_state_1;
  omnibox::InputState received_state_2;

  EXPECT_CALL(mock_searchbox_page_, OnInputStateChanged)
      .Times(2)
      .WillOnce(
          [&](const omnibox::InputState& state) { received_state_1 = state; })
      .WillOnce(
          [&](const omnibox::InputState& state) { received_state_2 = state; });
  EXPECT_CALL(*GetMetricsRecorderPtr(),
              RecordToolMode(omnibox::ToolMode::TOOL_MODE_CANVAS))
      .WillOnce(testing::Invoke(
          GetMetricsRecorderPtr(),
          &MockContextualSearchMetricsRecorder::RecordToolModeBase));

  handler_->SetActiveToolMode(omnibox::ToolMode::TOOL_MODE_CANVAS,
                              /*is_set_by_aim=*/false);
  handler_->RecordToolSelectionAction(omnibox::ToolMode::TOOL_MODE_CANVAS);
  mock_searchbox_page_.FlushForTesting();
  EXPECT_EQ(received_state_1.active_tool, omnibox::ToolMode::TOOL_MODE_CANVAS);
  histogram_tester().ExpectUniqueSample("ContextualSearch.Tools.NewTabPage",
                                        omnibox::ToolMode::TOOL_MODE_CANVAS, 1);

  EXPECT_CALL(*GetMetricsRecorderPtr(),
              RecordModelMode(omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR))
      .WillOnce(testing::Invoke(
          GetMetricsRecorderPtr(),
          &MockContextualSearchMetricsRecorder::RecordModelModeBase));

  handler().SetActiveModelMode(omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR,
                               /*is_set_by_aim=*/false);
  handler().RecordModelSelectionAction(
      omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  mock_searchbox_page_.FlushForTesting();
  EXPECT_EQ(received_state_2.active_tool, omnibox::ToolMode::TOOL_MODE_CANVAS);
  EXPECT_EQ(received_state_2.active_model,
            omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  histogram_tester().ExpectUniqueSample(
      "ContextualSearch.Models.NewTabPage",
      omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR, 1);
}

TEST_F(ContextualSearchboxHandlerTest, OnDriveUploadClicked_DoubleClick) {
  EXPECT_FALSE(handler().IsDrivePickerReceiverBound());

  auto mock_drive_picker_controller =
      std::make_unique<MockDrivePickerHostController>(
          profile(), &mock_browser_window_interface_);
  auto* mock_ptr = mock_drive_picker_controller.get();
  handler().SetDrivePickerController(std::move(mock_drive_picker_controller));

  // Verify that the controller is only shown once even if clicked multiple
  // times.
  EXPECT_CALL(*mock_ptr, ShowDrivePickerHost(testing::_)).Times(1);

  base::test::TestFuture<searchbox::mojom::DriveUploadResponsePtr> future;
  handler().OnDriveUploadClicked(future.GetCallback());
  EXPECT_TRUE(handler().IsDrivePickerReceiverBound());

  // Subsequent clicks while the picker is active should be ignored.
  base::test::TestFuture<searchbox::mojom::DriveUploadResponsePtr>
      second_future;
  handler().OnDriveUploadClicked(second_future.GetCallback());
}

TEST_F(ContextualSearchboxHandlerTest, OnDrivePickerDisconnected) {
  base::test::TestFuture<searchbox::mojom::DriveUploadResponsePtr> future;
  handler().OnDriveUploadClicked(future.GetCallback());
  EXPECT_TRUE(handler().IsDrivePickerReceiverBound());

  handler().OnDrivePickerDisconnected();
  EXPECT_FALSE(handler().IsDrivePickerReceiverBound());
  EXPECT_TRUE(future.Wait());
}

TEST_F(ContextualSearchboxHandlerTest, OnDrivePickerResult_OnSelection) {
  base::test::TestFuture<searchbox::mojom::DriveUploadResponsePtr> future;
  handler().OnDriveUploadClicked(future.GetCallback());
  EXPECT_TRUE(handler().IsDrivePickerReceiverBound());

  std::vector<drive_picker_host::mojom::DriveFilePtr> files;
  handler().OnSelection(std::move(files));

  EXPECT_FALSE(handler().IsDrivePickerReceiverBound());
  EXPECT_TRUE(future.Wait());
}

TEST_F(ContextualSearchboxHandlerTest,
       OnDrivePickerResult_OnSelection_InvalidFiles) {
  base::test::TestFuture<searchbox::mojom::DriveUploadResponsePtr> future;
  handler().OnDriveUploadClicked(future.GetCallback());
  EXPECT_TRUE(handler().IsDrivePickerReceiverBound());

  // Set max_total_inputs to 5.
  omnibox::InputState state;
  state.max_total_inputs = 5;
  handler().input_state_model()->set_state_for_testing(state);

  std::vector<drive_picker_host::mojom::DriveFilePtr> files;

  // 1. Valid file
  auto file1 = drive_picker_host::mojom::DriveFile::New();
  file1->id = "valid_id";
  file1->name = "valid_name";
  file1->mime_type = "text/plain";
  file1->type = "document";
  file1->size_bytes = 100;
  files.push_back(std::move(file1));

  // 2. Invalid file (invalid ID)
  auto file2 = drive_picker_host::mojom::DriveFile::New();
  file2->id = "invalid id with spaces";
  file2->name = "invalid_id_name";
  file2->mime_type = "text/plain";
  file2->type = "document";
  file2->size_bytes = 100;
  files.push_back(std::move(file2));

  // Expect only file 1 to be processed because processing aborts on invalid
  // file 2.
  EXPECT_CALL(query_controller(), StartFileUploadFlow).Times(1);

  {
    mojo::FakeMessageDispatchContext context;
    handler().OnSelection(std::move(files));
  }

  auto response = future.Take();
  ASSERT_TRUE(response);
  // An empty response should be returned if any file is invalid.
  EXPECT_TRUE(response->files.empty());

  EXPECT_FALSE(handler().IsDrivePickerReceiverBound());
}

TEST_F(ContextualSearchboxHandlerTest, OnDrivePickerResult_OnCancel) {
  base::test::TestFuture<searchbox::mojom::DriveUploadResponsePtr> future;
  handler().OnDriveUploadClicked(future.GetCallback());
  EXPECT_TRUE(handler().IsDrivePickerReceiverBound());

  handler().OnCancel();

  EXPECT_FALSE(handler().IsDrivePickerReceiverBound());
  EXPECT_TRUE(future.Wait());
}

TEST_F(ContextualSearchboxHandlerTest, OnDrivePickerResult_OnError) {
  base::test::TestFuture<searchbox::mojom::DriveUploadResponsePtr> future;
  handler().OnDriveUploadClicked(future.GetCallback());
  EXPECT_TRUE(handler().IsDrivePickerReceiverBound());

  handler().OnError(drive_picker_host::mojom::DrivePickerError::kUnknown);

  EXPECT_FALSE(handler().IsDrivePickerReceiverBound());
  EXPECT_TRUE(future.Wait());
}

TEST_F(ContextualSearchboxHandlerTest, DriveDisclaimer_NotAccepted) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({omnibox::kComposeboxDriveContextMenuOption},
                                {omnibox::kForceDriveDisclaimerAccepted});

  SetUpMockFpopService(/*accepted=*/false);

  base::test::TestFuture<searchbox::mojom::DriveDisclaimerStatus> future;
  handler().GetDriveDisclaimerStatus(future.GetCallback());
  EXPECT_EQ(searchbox::mojom::DriveDisclaimerStatus::kNotAccepted,
            future.Get());
  EXPECT_EQ(
      profile()->GetPrefs()->GetInteger(contextual_search::kDriveConsentState),
      static_cast<int>(contextual_search::DriveConsentState::kNotConsent));
}

TEST_F(ContextualSearchboxHandlerTest, DriveDisclaimer_Accepted) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({omnibox::kComposeboxDriveContextMenuOption},
                                {omnibox::kForceDriveDisclaimerAccepted});

  SetUpMockFpopService(/*accepted=*/true);

  base::test::TestFuture<searchbox::mojom::DriveDisclaimerStatus> future;
  handler().GetDriveDisclaimerStatus(future.GetCallback());
  EXPECT_EQ(searchbox::mojom::DriveDisclaimerStatus::kAccepted, future.Get());
  EXPECT_EQ(
      profile()->GetPrefs()->GetInteger(contextual_search::kDriveConsentState),
      static_cast<int>(contextual_search::DriveConsentState::kConsent));
}

TEST_F(ContextualSearchboxHandlerTest, DriveDisclaimer_Restricted) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({omnibox::kComposeboxDriveContextMenuOption},
                                {omnibox::kForceDriveDisclaimerAccepted});

  SetUpMockFpopServiceWithStatus(drive_picker::DriveDisclaimerController::
                                     ConsentEligibilityStatus::kCannotConsent);

  base::test::TestFuture<searchbox::mojom::DriveDisclaimerStatus> future;
  handler().GetDriveDisclaimerStatus(future.GetCallback());
  EXPECT_EQ(searchbox::mojom::DriveDisclaimerStatus::kRestricted, future.Get());
  EXPECT_EQ(
      profile()->GetPrefs()->GetInteger(contextual_search::kDriveConsentState),
      static_cast<int>(contextual_search::DriveConsentState::kRestricted));
}

TEST_F(ContextualSearchboxHandlerTest, DriveDisclaimer_NoEagerRpcOnInitialize) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(omnibox::kComposeboxDriveContextMenuOption);

  auto mock_fpop_service = std::make_unique<MockFpopService>();
  EXPECT_CALL(*mock_fpop_service,
              ShouldShowMobileConsentFlow(testing::_, testing::_))
      .Times(0);
  handler().SetDriveDisclaimerController(
      std::make_unique<drive_picker::DriveDisclaimerController>(
          std::move(mock_fpop_service)));

  // Initializing the input state model (as done on page load) should NOT
  // trigger the RPC.
  handler().InitializeInputStateModel();
}

TEST_F(ContextualSearchboxHandlerTest, DriveDisclaimer_FlagDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      omnibox::kComposeboxDriveContextMenuOption);

  base::test::TestFuture<searchbox::mojom::DriveDisclaimerStatus> future;
  handler().GetDriveDisclaimerStatus(future.GetCallback());
  EXPECT_EQ(searchbox::mojom::DriveDisclaimerStatus::kRestricted, future.Get());
}

TEST_F(ContextualSearchboxHandlerTest, OnDriveUploadClicked) {
  EXPECT_FALSE(handler().IsDrivePickerReceiverBound());

  omnibox::InputState state;
  state.max_total_inputs = 10;
  handler().input_state_model()->set_state_for_testing(state);
  handler().OnInputStateChangedForTesting(state);

  auto mock_drive_picker_controller =
      std::make_unique<MockDrivePickerHostController>(
          profile(), &mock_browser_window_interface_);
  auto* mock_ptr = mock_drive_picker_controller.get();
  handler().SetDrivePickerController(std::move(mock_drive_picker_controller));

  // The call should bind the receiver and show the picker.
  mojo::PendingRemote<drive_picker_host::mojom::DrivePickerResultHandler>
      pending_remote;
  EXPECT_CALL(*mock_ptr, ShowDrivePickerHost(testing::_))
      .WillOnce(
          [&](std::unique_ptr<drive_picker_host::DrivePickerHostRequest>
                  request) { pending_remote = request->TakeResultHandler(); });

  base::test::TestFuture<searchbox::mojom::DriveUploadResponsePtr> future;
  handler().OnDriveUploadClicked(future.GetCallback());
  EXPECT_TRUE(handler().IsDrivePickerReceiverBound());

  // Set max_total_inputs to 2.
  omnibox::InputState state_2;
  state_2.max_total_inputs = 2;
  handler().input_state_model()->set_state_for_testing(state_2);

  const GURL photo_icon_url(
      "https://drive-thirdparty.googleusercontent.com/16/type/image/jpeg");
  const GURL video_icon_url(
      "https://drive-thirdparty.googleusercontent.com/16/type/video/mp4");

  // Simulate user selecting a photo and a video.
  {
    testing::InSequence seq;
    EXPECT_CALL(query_controller(),
                StartFileUploadFlow(testing::_, testing::_, testing::_))
        .WillOnce([&](const base::UnguessableToken& token,
                      std::unique_ptr<lens::ContextualInputData> input_data,
                      std::optional<lens::ImageEncodingOptions> image_options) {
          EXPECT_EQ(input_data->drive_id, "mock_photo_id");
          EXPECT_EQ(input_data->resource_key, "mock_resource_key");
          EXPECT_EQ(input_data->mime_type_string, "image/jpeg");
        });
    EXPECT_CALL(query_controller(),
                StartFileUploadFlow(testing::_, testing::_, testing::_))
        .WillOnce([&](const base::UnguessableToken& token,
                      std::unique_ptr<lens::ContextualInputData> input_data,
                      std::optional<lens::ImageEncodingOptions> image_options) {
          EXPECT_EQ(input_data->drive_id, "mock_video_id");
          EXPECT_EQ(input_data->mime_type_string, "video/mp4");
        });
  }

  std::vector<drive_picker_host::mojom::DriveFilePtr> files;
  auto photo = drive_picker_host::mojom::DriveFile::New();
  photo->id = "mock_photo_id";
  photo->name = "photo.jpg";
  photo->mime_type = "image/jpeg";
  photo->type = "photo";
  photo->size_bytes = 100;
  photo->resource_key = "mock_resource_key";
  photo->icon_url = photo_icon_url;
  files.push_back(std::move(photo));

  auto video = drive_picker_host::mojom::DriveFile::New();
  video->id = "mock_video_id";
  video->name = "clip.mp4";
  video->mime_type = "video/mp4";
  video->type = "video";
  video->size_bytes = 200;
  video->icon_url = video_icon_url;
  files.push_back(std::move(video));

  handler().OnSelection(std::move(files));

  // The callback should be run with both selected files and their icon URLs.
  auto response = future.Take();
  ASSERT_TRUE(response);
  ASSERT_EQ(response->files.size(), 2u);
  EXPECT_EQ(response->files[0]->file_name, "photo.jpg");
  EXPECT_EQ(response->files[0]->mime_type, "image/jpeg");
  EXPECT_EQ(response->files[0]->icon_url, photo_icon_url);
  EXPECT_EQ(response->files[1]->file_name, "clip.mp4");
  EXPECT_EQ(response->files[1]->mime_type, "video/mp4");
  EXPECT_EQ(response->files[1]->icon_url, video_icon_url);
  EXPECT_FALSE(response->error.has_value());

  EXPECT_FALSE(handler().IsDrivePickerReceiverBound());
  EXPECT_FALSE(handler().has_drive_picker_deactivation_blocker_for_testing());
}

TEST_F(ContextualSearchboxHandlerTest,
       OnDrivePickerResult_OnSelection_MaxTotalInputsZero) {
  // Set max_total_inputs to 0.
  omnibox::InputState state;
  state.max_total_inputs = 0;
  handler().input_state_model()->set_state_for_testing(state);
  handler().OnInputStateChangedForTesting(state);

  base::test::TestFuture<searchbox::mojom::DriveUploadResponsePtr> future;
  handler().OnDriveUploadClicked(future.GetCallback());
  EXPECT_TRUE(handler().IsDrivePickerReceiverBound());

  std::vector<drive_picker_host::mojom::DriveFilePtr> files;
  auto file = drive_picker_host::mojom::DriveFile::New();
  file->id = "mock_id";
  file->name = "mock_name";
  file->mime_type = "text/plain";
  file->type = "document";
  file->size_bytes = 100;
  file->resource_key = "mock_resource_key";
  files.push_back(std::move(file));

  // If max_total_inputs is 0, OnSelection should return an empty list of files.
  EXPECT_CALL(query_controller(), StartFileUploadFlow).Times(0);

  handler().OnSelection(std::move(files));

  auto response = future.Take();
  ASSERT_TRUE(response);
  EXPECT_EQ(0u, response->files.size());
  EXPECT_FALSE(response->error.has_value());

  EXPECT_FALSE(handler().IsDrivePickerReceiverBound());
}

// TODO(crbug.com/508693783): Update these tests once the Drive file upload flow
// is implemented.
TEST_F(ContextualSearchboxHandlerTest, OnDriveUploadClicked_SizeLimitExceeded) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(omnibox::kComposeboxDriveContextMenuOption);

  omnibox::InputState state;
  state.max_total_inputs = 10;
  handler().input_state_model()->set_state_for_testing(state);
  handler().OnInputStateChangedForTesting(state);

  auto mock_drive_picker_controller =
      std::make_unique<MockDrivePickerHostController>(
          profile(), &mock_browser_window_interface_);
  auto* mock_ptr = mock_drive_picker_controller.get();
  handler().SetDrivePickerController(std::move(mock_drive_picker_controller));

  EXPECT_CALL(*mock_ptr, ShowDrivePickerHost(testing::_));

  base::test::TestFuture<searchbox::mojom::DriveUploadResponsePtr> future;
  handler().OnDriveUploadClicked(future.GetCallback());

  std::vector<drive_picker_host::mojom::DriveFilePtr> files;
  // 1. Valid file
  auto file1 = drive_picker_host::mojom::DriveFile::New();
  file1->id = "id1";
  file1->name = "name1";
  file1->mime_type = "text/plain";
  file1->type = "document";
  file1->size_bytes = 100;
  files.push_back(std::move(file1));

  // 2. Large file (exceeds size limit)
  auto file2 = drive_picker_host::mojom::DriveFile::New();
  file2->id = "id2";
  file2->name = "name2";
  file2->mime_type = "text/plain";
  file2->type = "document";
  file2->size_bytes = 101 * 1000 * 1000;  // 101MB
  files.push_back(std::move(file2));

  EXPECT_CALL(query_controller(), StartFileUploadFlow).Times(1);
  handler().OnSelection(std::move(files));

  auto response = future.Take();
  ASSERT_TRUE(response);
  EXPECT_EQ(response->files.size(), 1u);
  EXPECT_EQ(response->error,
            searchbox::mojom::DriveUploadError::kSizeLimitExceeded);
}

TEST_F(ContextualSearchboxHandlerTest, OnDriveUploadClicked_MaxFilesExceeded) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(omnibox::kComposeboxDriveContextMenuOption);

  omnibox::InputState state;
  state.max_total_inputs = 1;
  handler().input_state_model()->set_state_for_testing(state);
  handler().OnInputStateChangedForTesting(state);

  auto mock_drive_picker_controller =
      std::make_unique<MockDrivePickerHostController>(
          profile(), &mock_browser_window_interface_);
  auto* mock_ptr = mock_drive_picker_controller.get();
  handler().SetDrivePickerController(std::move(mock_drive_picker_controller));

  EXPECT_CALL(*mock_ptr, ShowDrivePickerHost(testing::_));

  base::test::TestFuture<searchbox::mojom::DriveUploadResponsePtr> future;
  handler().OnDriveUploadClicked(future.GetCallback());

  std::vector<drive_picker_host::mojom::DriveFilePtr> files;
  auto file1 = drive_picker_host::mojom::DriveFile::New();
  file1->id = "id1";
  file1->name = "name1";
  file1->mime_type = "text/plain";
  file1->type = "document";
  file1->size_bytes = 100;
  files.push_back(std::move(file1));

  auto file2 = drive_picker_host::mojom::DriveFile::New();
  file2->id = "id2";
  file2->name = "name2";
  file2->mime_type = "text/plain";
  file2->type = "document";
  file2->size_bytes = 100;
  files.push_back(std::move(file2));

  EXPECT_CALL(query_controller(), StartFileUploadFlow).Times(1);
  handler().OnSelection(std::move(files));

  auto response = future.Take();
  ASSERT_TRUE(response);
  EXPECT_EQ(response->files.size(), 1u);
  EXPECT_EQ(response->error,
            searchbox::mojom::DriveUploadError::kMaxFilesExceeded);
}

TEST_F(ContextualSearchboxHandlerTest, OpenAutocompleteMatch_ZeroSuggestClick) {
  base::UserActionTester user_action_tester;

  // Set up a zero-suggest input.
  AutocompleteInput input(std::u16string(),
                          metrics::OmniboxEventProto::NTP_OMNIBOX_COMPOSEBOX,
                          ChromeAutocompleteSchemeClassifier(profile()));
  input.set_focus_type(metrics::OmniboxFocusType::INTERACTION_FOCUS);

  // Set the page classification on the client's location bar model.
  static_cast<TestOmniboxClient*>(handler().client())
      ->location_bar_model()
      ->set_page_classification(
          metrics::OmniboxEventProto::NTP_OMNIBOX_COMPOSEBOX);

  // 1. Test normal zero-suggest click.
  {
    // Use FakeAutocompleteController to easily set input and results.
    auto fake_controller =
        std::make_unique<FakeAutocompleteController>(nullptr);
    fake_controller->input_ = input;

    AutocompleteMatch match;
    match.provider = &fake_controller->GetFakeProvider();
    match.destination_url = GURL("https://www.google.com");

    fake_controller->published_result_.AppendMatches({match});

    handler().SetAutocompleteControllerForTesting(std::move(fake_controller));

    EXPECT_CALL(*GetMetricsRecorderPtr(), RecordZeroSuggestClick(false))
        .WillOnce(testing::Invoke(
            GetMetricsRecorderPtr(),
            &MockContextualSearchMetricsRecorder::RecordZeroSuggestClickBase));

    auto modifiers = searchbox::mojom::ActionModifiers::New();
    handler().OpenAutocompleteMatch(
        handler().autocomplete_controller()->result().sequence_id(), 0,
        GURL("https://www.google.com"), /*are_matches_showing=*/true,
        /*mouse_button=*/0, std::move(modifiers),
        /*via_keyboard=*/false);

    histogram_tester().ExpectBucketCount(
        "ContextualSearch.ZeroSuggestClickV2.IsContextual.NewTabPage", false,
        1);
    EXPECT_EQ(
        user_action_tester.GetActionCount(
            "ContextualSearch.ZeroSuggestClickV2.NonContextual.NewTabPage"),
        1);
  }

  // 2. Test contextual zero-suggest click.
  {
    // Need a new controller since we moved it.
    auto fake_controller =
        std::make_unique<FakeAutocompleteController>(nullptr);
    fake_controller->input_ = input;

    AutocompleteMatch match;
    match.provider = &fake_controller->GetFakeProvider();
    match.destination_url = GURL("https://www.contextual.com");
    match.subtypes.insert(omnibox::SuggestSubtype::SUBTYPE_CONTEXTUAL_SEARCH);

    fake_controller->published_result_.AppendMatches({match});

    handler().SetAutocompleteControllerForTesting(std::move(fake_controller));

    EXPECT_CALL(*GetMetricsRecorderPtr(), RecordZeroSuggestClick(true))
        .WillOnce(testing::Invoke(
            GetMetricsRecorderPtr(),
            &MockContextualSearchMetricsRecorder::RecordZeroSuggestClickBase));

    auto modifiers = searchbox::mojom::ActionModifiers::New();
    handler().OpenAutocompleteMatch(
        handler().autocomplete_controller()->result().sequence_id(), 0,
        GURL("https://www.contextual.com"), /*are_matches_showing=*/true,
        /*mouse_button=*/0, std::move(modifiers),
        /*via_keyboard=*/false);

    histogram_tester().ExpectBucketCount(
        "ContextualSearch.ZeroSuggestClickV2.IsContextual.NewTabPage", true, 1);
    EXPECT_EQ(user_action_tester.GetActionCount(
                  "ContextualSearch.ZeroSuggestClickV2.Contextual.NewTabPage"),
              1);
  }
}

TEST_F(ContextualSearchboxHandlerTest,
       OpenAutocompleteMatch_TypedSuggestNavigation) {
  base::UserActionTester user_action_tester;

  // Set up a typed input (non-zero suggest).
  AutocompleteInput input(u"test",
                          metrics::OmniboxEventProto::NTP_OMNIBOX_COMPOSEBOX,
                          ChromeAutocompleteSchemeClassifier(profile()));

  // Set the page classification on the client's location bar model.
  static_cast<TestOmniboxClient*>(handler().client())
      ->location_bar_model()
      ->set_page_classification(
          metrics::OmniboxEventProto::NTP_OMNIBOX_COMPOSEBOX);

  // 1. Test verbatim typed click (line == 0).
  {
    auto fake_controller =
        std::make_unique<FakeAutocompleteController>(nullptr);
    fake_controller->input_ = input;

    AutocompleteMatch match;
    match.provider = &fake_controller->GetFakeProvider();
    match.destination_url = GURL("https://www.google.com");
    match.type = omnibox::AutocompleteMatchType::kSearchWhatYouTyped;

    fake_controller->published_result_.AppendMatches({match});

    handler().SetAutocompleteControllerForTesting(std::move(fake_controller));

    EXPECT_CALL(*GetMetricsRecorderPtr(), RecordTypedSuggestNavigation(true))
        .WillOnce(testing::Invoke(GetMetricsRecorderPtr(),
                                  &MockContextualSearchMetricsRecorder::
                                      RecordTypedSuggestNavigationBase));

    auto modifiers = searchbox::mojom::ActionModifiers::New();
    handler().OpenAutocompleteMatch(
        handler().autocomplete_controller()->result().sequence_id(), 0,
        GURL("https://www.google.com"), /*are_matches_showing=*/true,
        /*mouse_button=*/0, std::move(modifiers),
        /*via_keyboard=*/false);

    histogram_tester().ExpectBucketCount(
        "ContextualSearch.TypedSuggestNavigation.IsVerbatim.NewTabPage", true,
        1);
    EXPECT_EQ(
        user_action_tester.GetActionCount(
            "ContextualSearch.TypedSuggestNavigation.Verbatim.NewTabPage"),
        1);
  }

  // 2. Test non-verbatim typed click (line != 0).
  {
    auto fake_controller =
        std::make_unique<FakeAutocompleteController>(nullptr);
    fake_controller->input_ = input;

    AutocompleteMatch match0;
    match0.provider = &fake_controller->GetFakeProvider();
    match0.destination_url = GURL("https://www.google.com");
    match0.type = omnibox::AutocompleteMatchType::kSearchWhatYouTyped;

    AutocompleteMatch match1;
    match1.provider = &fake_controller->GetFakeProvider();
    match1.destination_url = GURL("https://www.google.com/search?q=suggestion");
    match1.type = omnibox::AutocompleteMatchType::kSearchSuggest;

    fake_controller->published_result_.AppendMatches({match0, match1});

    handler().SetAutocompleteControllerForTesting(std::move(fake_controller));

    EXPECT_CALL(*GetMetricsRecorderPtr(), RecordTypedSuggestNavigation(false))
        .WillOnce(testing::Invoke(GetMetricsRecorderPtr(),
                                  &MockContextualSearchMetricsRecorder::
                                      RecordTypedSuggestNavigationBase));

    auto modifiers = searchbox::mojom::ActionModifiers::New();
    handler().OpenAutocompleteMatch(
        handler().autocomplete_controller()->result().sequence_id(), 1,
        GURL("https://www.google.com/search?q=suggestion"),
        /*are_matches_showing=*/true, /*mouse_button=*/0, std::move(modifiers),
        /*via_keyboard=*/false);

    histogram_tester().ExpectBucketCount(
        "ContextualSearch.TypedSuggestNavigation.IsVerbatim.NewTabPage", false,
        1);
    EXPECT_EQ(
        user_action_tester.GetActionCount(
            "ContextualSearch.TypedSuggestNavigation.SearchSuggest.NewTabPage"),
        1);
  }
}

// Enabling applies to the current model and whenever the handler re-attaches.
TEST_F(ContextualSearchboxHandlerTest, EnableDynamicAimFulfillment) {
  ASSERT_TRUE(handler().input_state_model());
  EXPECT_FALSE(
      handler().input_state_model()->dynamic_aim_fulfillment_enabled());

  handler().EnableDynamicAimFulfillment();
  EXPECT_TRUE(handler().input_state_model()->dynamic_aim_fulfillment_enabled());

  handler().InitializeInputStateModel();
  ASSERT_TRUE(handler().input_state_model());
  EXPECT_TRUE(handler().input_state_model()->dynamic_aim_fulfillment_enabled());
}

// Enabled, a query with nothing that needs AIM opens the Search results page
// without `udm`, and the session isn't handed to the tab.
TEST_F(ContextualSearchboxHandlerTest, DynamicAimFulfillment_QueryToSrp) {
  handler().EnableDynamicAimFulfillment();
  SearchUrlType search_url_type = SearchUrlType::kAim;
  EXPECT_CALL(query_controller(), CreateSearchUrl)
      .WillOnce([&](auto&& request_info,
                    base::OnceCallback<void(GURL)> callback) {
        search_url_type = request_info->search_url_type;
        EXPECT_FALSE(request_info->additional_params.contains("udm"));
        std::move(callback).Run(GURL("https://www.google.com/search?q=query"));
      });

  SubmitQueryAndWaitForNavigation();
  EXPECT_EQ(search_url_type, SearchUrlType::kSrp);
  auto* helper =
      ContextualSearchWebContentsHelper::FromWebContents(web_contents());
  EXPECT_FALSE(helper && helper->session_handle());
  histogram_tester().ExpectUniqueSample(
      "ContextualSearch.DynamicAimFulfillment.Destination.NewTabPage",
      contextual_search::ContextualSearchDynamicAimFulfillmentDestination::kSrp,
      1);
}

// Enabled, a query in AI Mode (here, a picked model) still opens AIM.
TEST_F(ContextualSearchboxHandlerTest, DynamicAimFulfillment_AimModeToAim) {
  handler().EnableDynamicAimFulfillment();
  handler().input_state_model()->SetActiveModel(omnibox::MODEL_MODE_GEMINI_PRO);
  SearchUrlType search_url_type = SearchUrlType::kSrp;
  EXPECT_CALL(query_controller(), CreateSearchUrl)
      .WillOnce([&](auto&& request_info, auto callback) {
        search_url_type = request_info->search_url_type;
      });

  handler().SubmitQuery(kQueryText, 1, false, false, false, false,
                        /*is_voice_search=*/false);
  EXPECT_EQ(search_url_type, SearchUrlType::kAim);
  histogram_tester().ExpectUniqueSample(
      "ContextualSearch.DynamicAimFulfillment.Destination.NewTabPage",
      contextual_search::ContextualSearchDynamicAimFulfillmentDestination::kAim,
      1);
}

// Enabled, a submitted match follows its own params: the typed query's match
// (no `udm`) opens SRP with its params kept, and an AI Mode suggestion opens
// AIM.
TEST_F(ContextualSearchboxHandlerTest, DynamicAimFulfillment_MatchParams) {
  handler().EnableDynamicAimFulfillment();
  std::vector<std::pair<SearchUrlType, std::map<std::string, std::string>>>
      requests;
  EXPECT_CALL(query_controller(), CreateSearchUrl)
      .Times(2)
      .WillRepeatedly([&](auto&& request_info, auto callback) {
        requests.emplace_back(request_info->search_url_type,
                              request_info->additional_params);
      });

  auto submit_match = [&](std::map<std::string, std::string> params) {
    handler().ContextualizeQueryAndOpenUrl(
        kQueryText, ui::mojom::WindowOpenDisposition::kCurrentTab,
        omnibox::UNKNOWN_AIM_ENTRY_POINT, std::move(params),
        /*is_voice_search=*/false);
  };
  submit_match({{"oq", "query"}});
  submit_match({{"oq", "query"}, {"udm", "50"}});

  ASSERT_EQ(requests.size(), 2u);
  EXPECT_EQ(requests[0].first, SearchUrlType::kSrp);
  EXPECT_EQ(requests[0].second,
            (std::map<std::string, std::string>{{"oq", "query"}}));
  EXPECT_EQ(requests[1].first, SearchUrlType::kAim);
  EXPECT_EQ(requests[1].second.at("udm"), "50");
  histogram_tester().ExpectBucketCount(
      "ContextualSearch.DynamicAimFulfillment.Destination.NewTabPage",
      contextual_search::ContextualSearchDynamicAimFulfillmentDestination::kSrp,
      1);
  histogram_tester().ExpectBucketCount(
      "ContextualSearch.DynamicAimFulfillment.Destination.NewTabPage",
      contextual_search::ContextualSearchDynamicAimFulfillmentDestination::kAim,
      1);
  histogram_tester().ExpectTotalCount(
      "ContextualSearch.DynamicAimFulfillment.Destination.NewTabPage", 2);
}

// A handler without dynamic AIM fulfillment enabled keeps today's AIM URL, even
// if another handler enabled it on the shared model.
TEST_F(ContextualSearchboxHandlerTest, DynamicAimFulfillment_NotEnabled) {
  handler().input_state_model()->EnableDynamicAimFulfillment();
  SearchUrlType search_url_type = SearchUrlType::kSrp;
  EXPECT_CALL(query_controller(), CreateSearchUrl)
      .WillOnce([&](auto&& request_info, auto callback) {
        search_url_type = request_info->search_url_type;
        EXPECT_EQ(request_info->additional_params.at("udm"), "50");
      });

  handler().SubmitQuery(kQueryText, 1, false, false, false, false,
                        /*is_voice_search=*/false);
  EXPECT_EQ(search_url_type, SearchUrlType::kAim);
  histogram_tester().ExpectTotalCount(
      "ContextualSearch.DynamicAimFulfillment.Destination.NewTabPage", 0);
}

TEST_F(ContextualSearchboxHandlerTest,
       DynamicAimFulfillment_DestinationRecordedForOmniboxSource) {
  GetMetricsRecorderPtr()->UpdateContextualSearchSource(
      contextual_search::ContextualSearchSource::kOmnibox);
  handler().EnableDynamicAimFulfillment();
  EXPECT_CALL(query_controller(), CreateSearchUrl).Times(2);

  handler().SubmitQuery(kQueryText, 1, false, false, false, false,
                        /*is_voice_search=*/false);
  handler().ContextualizeQueryAndOpenUrl(
      kQueryText, ui::mojom::WindowOpenDisposition::kCurrentTab,
      omnibox::UNKNOWN_AIM_ENTRY_POINT, {{"udm", "50"}},
      /*is_voice_search=*/false);

  histogram_tester().ExpectBucketCount(
      "ContextualSearch.DynamicAimFulfillment.Destination.Omnibox",
      contextual_search::ContextualSearchDynamicAimFulfillmentDestination::kSrp,
      1);
  histogram_tester().ExpectBucketCount(
      "ContextualSearch.DynamicAimFulfillment.Destination.Omnibox",
      contextual_search::ContextualSearchDynamicAimFulfillmentDestination::kAim,
      1);
  histogram_tester().ExpectTotalCount(
      "ContextualSearch.DynamicAimFulfillment.Destination.Omnibox", 2);
  histogram_tester().ExpectTotalCount(
      "ContextualSearch.DynamicAimFulfillment.Destination.NewTabPage", 0);
}

TEST_F(ContextualSearchboxHandlerTest, PassesServerSrpInputModeToModel) {
  auto* aim_service = static_cast<MockAimEligibilityService*>(
      AimEligibilityServiceFactory::GetForProfile(profile()));
  ASSERT_TRUE(aim_service);

  omnibox::AimEligibilityResponse response;
  response.set_srp_input_mode(
      omnibox::AimEligibilityResponse::SRP_INPUT_MODE_MULTI_IMAGE);
  EXPECT_CALL(*aim_service, GetMostRecentResponse())
      .WillRepeatedly(testing::ReturnRef(response));

  // When not enabled, the model does not receive the server mode.
  ASSERT_TRUE(handler().input_state_model());
  EXPECT_EQ(handler().input_state_model()->server_srp_input_mode(),
            std::nullopt);

  // Enabling passes the server mode from the response.
  handler().EnableDynamicAimFulfillment();
  EXPECT_EQ(handler().input_state_model()->server_srp_input_mode(),
            contextual_search::SrpInputMode::kMultiImage);

  // When eligibility changes, the updated mode is forwarded.
  omnibox::AimEligibilityResponse updated_response;
  updated_response.set_srp_input_mode(
      omnibox::AimEligibilityResponse::SRP_INPUT_MODE_NONE);
  EXPECT_CALL(*aim_service, GetMostRecentResponse())
      .WillRepeatedly(testing::ReturnRef(updated_response));
  handler().OnAimEligibilityChanged();
  EXPECT_EQ(handler().input_state_model()->server_srp_input_mode(),
            contextual_search::SrpInputMode::kNone);

  // If the field is unset, server_srp_input_mode is cleared.
  omnibox::AimEligibilityResponse empty_response;
  EXPECT_CALL(*aim_service, GetMostRecentResponse())
      .WillRepeatedly(testing::ReturnRef(empty_response));
  handler().OnAimEligibilityChanged();
  EXPECT_EQ(handler().input_state_model()->server_srp_input_mode(),
            std::nullopt);

  // If the server sends an unknown/newer enum value, it falls back to
  // kAnyCombinationAllTypes.
  omnibox::AimEligibilityResponse unknown_response;
  unknown_response.set_srp_input_mode(
      static_cast<omnibox::AimEligibilityResponse::SrpInputMode>(999));
  EXPECT_CALL(*aim_service, GetMostRecentResponse())
      .WillRepeatedly(testing::ReturnRef(unknown_response));
  handler().OnAimEligibilityChanged();
  EXPECT_EQ(handler().input_state_model()->server_srp_input_mode(),
            contextual_search::SrpInputMode::kAnyCombinationAllTypes);
}

TEST_F(ContextualSearchboxHandlerTest, SubmitQueryWithAdditionalParams) {
  // Ensure udm param is always set as an additional param.
  SubmitQueryAndWaitForNavigation();
  GURL query_url =
      web_contents()->GetController().GetLastCommittedEntry()->GetURL();
  std::string udm_param;
  EXPECT_TRUE(net::GetValueForKeyInQuery(query_url, "udm", &udm_param));
  EXPECT_EQ("50", udm_param);
}

TEST_F(ContextualSearchboxHandlerTest,
       SubmitQuery_OmniboxPageActionInvocationSource) {
  omnibox::ChromeAimEntryPoint captured_aim_entry_point =
      omnibox::UNKNOWN_AIM_ENTRY_POINT;
  std::optional<lens::LensOverlayInvocationSource> captured_invocation_source;

  EXPECT_CALL(query_controller(), CreateSearchUrl)
      .WillOnce(
          [&](auto&& request_info, base::OnceCallback<void(GURL)> callback) {
            captured_aim_entry_point = request_info->aim_entry_point;
            captured_invocation_source = request_info->invocation_source;
            std::move(callback).Run(GURL("https://www.google.com"));
          });

  contextual_session_handle_->set_invocation_source(
      lens::LensOverlayInvocationSource::kOmniboxPageAction);
  handler().SubmitQuery(kQueryText, 1, false, false, false, false,
                        /*is_voice_search=*/false);

  EXPECT_EQ(
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_OMNIBOX_TAB_SEARCH,
      captured_aim_entry_point);
  EXPECT_EQ(lens::LensOverlayInvocationSource::kOmniboxPageAction,
            captured_invocation_source);
}

TEST_F(ContextualSearchboxHandlerTest, GetAimEntryPoint) {
  contextual_session_handle_->set_invocation_source(
      lens::LensOverlayInvocationSource::kOmniboxPageAction);
  EXPECT_EQ(
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_OMNIBOX_TAB_SEARCH,
      GetAimEntryPoint(metrics::OmniboxEventProto::OTHER_OMNIBOX_COMPOSEBOX,
                       contextual_session_handle_.get()));

  contextual_session_handle_->set_invocation_source(
      lens::LensOverlayInvocationSource::kOmniboxContextualQuery);
  EXPECT_EQ(
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_OTHER_OMNIBOX_COMPOSEBOX_ENTRY_POINT,
      GetAimEntryPoint(metrics::OmniboxEventProto::OTHER_OMNIBOX_COMPOSEBOX,
                       contextual_session_handle_.get()));

  EXPECT_EQ(
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_OTHER_OMNIBOX_COMPOSEBOX_ENTRY_POINT,
      GetAimEntryPoint(metrics::OmniboxEventProto::OTHER_OMNIBOX_COMPOSEBOX));
}

TEST_F(ContextualSearchboxHandlerTest, SubmitQuery_NoContextualTasksService) {
  handler_.reset();
  web_contents()->RemoveUserData(
      contextual_tasks::ContextualTasksWebContentsUserData::UserDataKey());

  // Force the ContextualTasksService to be null.
  contextual_tasks::ContextualTasksServiceFactory::GetInstance()
      ->SetTestingFactory(
          profile(), base::BindRepeating([](content::BrowserContext* context)
                                             -> std::unique_ptr<KeyedService> {
            return nullptr;
          }));

  // Recreate handler to test initialization with a null service.
  mock_searchbox_page_.receiver_.reset();
  auto handler_without_service =
      std::make_unique<FakeContextualSearchboxHandler>(
          mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
          mock_searchbox_page_.BindAndGetRemote(), profile(), web_contents(),
          std::make_unique<TestOmniboxClient>(),
          base::BindLambdaForTesting(
              [&]() { return contextual_session_handle_.get(); }));

  content::TestNavigationObserver navigation_observer(web_contents());
  handler_without_service->SubmitQuery(kQueryText, 1, false, false, false,
                                       false, /*is_voice_search=*/false);
  // The handler posts the navigation rather than starting it directly.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return web_contents()->GetController().GetPendingEntry() != nullptr;
  }));
  auto navigation = content::NavigationSimulator::CreateFromPending(
      web_contents()->GetController());
  ASSERT_TRUE(navigation);
  navigation->Commit();
  navigation_observer.Wait();

  GURL query_url =
      web_contents()->GetController().GetLastCommittedEntry()->GetURL();
  EXPECT_TRUE(query_url.spec().find(kQueryText) != std::string::npos);
}

TEST_F(ContextualSearchboxHandlerTest, QueryAutocomplete_SetsLensInputs) {
  // Set suggest inputs on the client.
  lens::proto::LensOverlaySuggestInputs suggest_inputs;
  suggest_inputs.set_encoded_image_signals("xyz");
  EXPECT_CALL(*static_cast<TestOmniboxClient*>(handler().client()),
              GetLensOverlaySuggestInputs())
      .WillRepeatedly(testing::Return(suggest_inputs));

  // Set input state where `image_gen_upload_active` is false and active_tool is
  // not CANVAS.
  omnibox::InputState state;
  state.image_gen_upload_active = false;
  state.active_tool = omnibox::ToolMode::TOOL_MODE_UNSPECIFIED;
  handler().input_state_model()->set_state_for_testing(state);
  handler().OnInputStateChangedForTesting(state);

  // Set mock AutocompleteController.
  auto autocomplete_controller =
      std::make_unique<testing::NiceMock<MockAutocompleteController>>(
          std::make_unique<MockAutocompleteProviderClient>(), 0);
  AutocompleteInput input;
  EXPECT_CALL(*autocomplete_controller, Start(_))
      .WillOnce(testing::SaveArg<0>(&input));
  handler().SetAutocompleteControllerForTesting(
      std::move(autocomplete_controller));

  handler().QueryAutocomplete(
      0, /*tab_id=*/std::nullopt, u"test",
      /*prevent_inline_autocomplete=*/false, 0,
      omnibox::SuggestInventory::SUGGEST_INVENTORY_DEFAULT,
      /*is_on_focus=*/false, /*keyword=*/"",
      searchbox::mojom::InputMethod::kKeyboard);

  EXPECT_TRUE(input.lens_overlay_suggest_inputs().has_value());
  EXPECT_EQ(input.lens_overlay_suggest_inputs()->encoded_image_signals(),
            "xyz");
}

TEST_F(ContextualSearchboxHandlerTest,
       QueryAutocomplete_NullBrowserWindowInterfaceDoesNotCrash) {
  // Ensure BrowserWindowInterface is null for web_contents.
  webui::SetBrowserWindowInterface(web_contents(), nullptr);

  auto autocomplete_controller =
      std::make_unique<testing::NiceMock<MockAutocompleteController>>(
          std::make_unique<MockAutocompleteProviderClient>(), 0);
  EXPECT_CALL(*autocomplete_controller, Start(_));
  handler().SetAutocompleteControllerForTesting(
      std::move(autocomplete_controller));

  // Should execute cleanly without crashing even when BrowserWindowInterface
  // is null.
  handler().QueryAutocomplete(
      0, /*tab_id=*/std::nullopt, u"test",
      /*prevent_inline_autocomplete=*/false, 0,
      omnibox::SuggestInventory::SUGGEST_INVENTORY_DEFAULT,
      /*is_on_focus=*/false, /*keyword=*/"",
      searchbox::mojom::InputMethod::kKeyboard);
}

TEST_F(ContextualSearchboxHandlerTest,
       QueryAutocomplete_SetsLensInputs_InToolModes) {
  lens::proto::LensOverlaySuggestInputs suggest_inputs;
  suggest_inputs.set_encoded_image_signals("xyz");
  EXPECT_CALL(*static_cast<TestOmniboxClient*>(handler().client()),
              GetLensOverlaySuggestInputs())
      .WillRepeatedly(testing::Return(suggest_inputs));

  // 1. Case: `image_gen_upload_active = true`.
  {
    omnibox::InputState state;
    state.image_gen_upload_active = true;
    state.active_tool = omnibox::ToolMode::TOOL_MODE_UNSPECIFIED;
    handler().input_state_model()->set_state_for_testing(state);
    handler().OnInputStateChangedForTesting(state);

    auto autocomplete_controller =
        std::make_unique<testing::NiceMock<MockAutocompleteController>>(
            std::make_unique<MockAutocompleteProviderClient>(), 0);
    AutocompleteInput input;
    EXPECT_CALL(*autocomplete_controller, Start(_))
        .WillOnce(testing::SaveArg<0>(&input));
    handler().SetAutocompleteControllerForTesting(
        std::move(autocomplete_controller));

    handler().QueryAutocomplete(
        0, /*tab_id=*/std::nullopt, u"test",
        /*prevent_inline_autocomplete=*/false, 0,
        omnibox::SuggestInventory::SUGGEST_INVENTORY_DEFAULT,
        /*is_on_focus=*/false, /*keyword=*/"",
        searchbox::mojom::InputMethod::kKeyboard);
    EXPECT_TRUE(input.lens_overlay_suggest_inputs().has_value());
    EXPECT_EQ(input.lens_overlay_suggest_inputs()->encoded_image_signals(),
              "xyz");
  }

  // 2. Case: `active_tool = TOOL_MODE_CANVAS`.
  {
    omnibox::InputState state;
    state.image_gen_upload_active = false;
    state.active_tool = omnibox::ToolMode::TOOL_MODE_CANVAS;
    handler().input_state_model()->set_state_for_testing(state);
    handler().OnInputStateChangedForTesting(state);

    auto autocomplete_controller =
        std::make_unique<testing::NiceMock<MockAutocompleteController>>(
            std::make_unique<MockAutocompleteProviderClient>(), 0);
    AutocompleteInput input;
    EXPECT_CALL(*autocomplete_controller, Start(_))
        .WillOnce(testing::SaveArg<0>(&input));
    handler().SetAutocompleteControllerForTesting(
        std::move(autocomplete_controller));

    handler().QueryAutocomplete(
        0, /*tab_id=*/std::nullopt, u"test",
        /*prevent_inline_autocomplete=*/false, 0,
        omnibox::SuggestInventory::SUGGEST_INVENTORY_DEFAULT,
        /*is_on_focus=*/false, /*keyword=*/"",
        searchbox::mojom::InputMethod::kKeyboard);
    EXPECT_TRUE(input.lens_overlay_suggest_inputs().has_value());
    EXPECT_EQ(input.lens_overlay_suggest_inputs()->encoded_image_signals(),
              "xyz");
  }
}

class ContextualSearchboxHandlerTestTabsTest
    : public ContextualSearchboxHandlerTest {
 public:
  ContextualSearchboxHandlerTestTabsTest() = default;

  ~ContextualSearchboxHandlerTestTabsTest() override = default;

  TestingProfile::TestingFactories GetTestingFactories() const override {
    auto factories = ContextualSearchboxHandlerTest::GetTestingFactories();
    factories.push_back(TestingProfile::TestingFactory{
        ContextualSearchServiceFactory::GetInstance(),
        base::BindRepeating(&BuildMockContextualSearchServiceInstance)});
    factories.push_back(TestingProfile::TestingFactory{
        contextual_tasks::ContextualTasksServiceFactory::GetInstance(),
        base::BindRepeating([](content::BrowserContext* context)
                                -> std::unique_ptr<KeyedService> {
          return std::make_unique<testing::NiceMock<
              contextual_tasks::MockContextualTasksService>>();
        })});
    return factories;
  }

  void SetUp() override {
    ContextualSearchboxHandlerTest::SetUp();
    last_active_time_ticks_ = base::TimeTicks::Now();
    tab_list_ = std::make_unique<testing::NiceMock<MockTabListInterface>>();
    tab_list_registration_ =
        std::make_unique<ui::ScopedUnownedUserData<TabListInterface>>(
            user_data_host_, *tab_list_);
    ON_CALL(browser_window_interface_, GetUnownedUserDataHost)
        .WillByDefault(::testing::ReturnRef(user_data_host_));
    ON_CALL(browser_window_interface_, GetProfile())
        .WillByDefault(::testing::Return(profile()));
    ON_CALL(::testing::Const(browser_window_interface_), GetProfile())
        .WillByDefault(::testing::Return(profile()));
    webui::SetBrowserWindowInterface(web_contents(),
                                     &browser_window_interface_);
  }

  void TearDown() override {
    // Clear TabContextualizationController to avoid dangling pointers.
    for (tabs::TabInterface* tab : all_tabs_) {
      if (tab && tab->GetTabFeatures()) {
        tab->GetTabFeatures()->SetTabContextualizationControllerForTesting(
            nullptr);
      }
    }
    handler_.reset();
    tab_list_registration_.reset();
    tab_list_.reset();
    all_tabs_.clear();
    owned_tabs_.clear();
    other_profile_.reset();
    ContextualSearchboxHandlerTest::TearDown();
  }

  base::TimeTicks IncrementTimeTicksAndGet() {
    last_active_time_ticks_ += base::Seconds(1);
    return last_active_time_ticks_;
  }

  MockTabListInterface* tab_list() { return tab_list_.get(); }
  MockBrowserWindowInterface* browser_window_interface() {
    return &browser_window_interface_;
  }
  // Returns a second regular profile, distinct from `profile()` and its
  // OTR profiles, creating it on first use.
  TestingProfile* GetOrCreateOtherProfile() {
    if (!other_profile_) {
      other_profile_ = std::make_unique<TestingProfile>();
    }
    return other_profile_.get();
  }

  std::unique_ptr<content::WebContents> CreateWebContents(
      Profile* tab_profile = nullptr) {
    return content::WebContentsTester::CreateTestWebContents(
        tab_profile ? tab_profile : profile(), nullptr);
  }

  tabs::TabInterface* AddTab(GURL url, Profile* tab_profile = nullptr) {
    std::unique_ptr<content::WebContents> contents_unique_ptr =
        CreateWebContents(tab_profile);
    content::WebContentsTester::For(contents_unique_ptr.get())
        ->NavigateAndCommit(url);
    content::WebContents* content_ptr = contents_unique_ptr.get();
    content::WebContentsTester::For(content_ptr)
        ->SetLastActiveTimeTicks(IncrementTimeTicksAndGet());

    auto tab_model = std::make_unique<tabs::TabModel>(
        std::move(contents_unique_ptr), nullptr);
    tabs::TabInterface* tab_interface = tab_model.get();

    tabs::TabFeatures* const tab_features = tab_interface->GetTabFeatures();
    std::unique_ptr<TabUIHelper> tab_ui_helper =
        tabs::TabFeatures::GetUserDataFactoryForTesting()
            .CreateInstance<TabUIHelper>(*tab_interface, *tab_interface);
    tab_features->SetTabUIHelperForTesting(std::move(tab_ui_helper));
    std::unique_ptr<lens::TabContextualizationController>
        tab_contextualization_controller =
            tabs::TabFeatures::GetUserDataFactoryForTesting()
                .CreateInstance<MockTabContextualizationController>(
                    *tab_interface, tab_interface);
    tab_features->SetTabContextualizationControllerForTesting(
        std::move(tab_contextualization_controller));
    ON_CALL(*static_cast<MockTabContextualizationController*>(
                lens::TabContextualizationController::From(tab_interface)),
            GetInitialPageContextEligibility())
        .WillByDefault(testing::Return(true));
    std::unique_ptr<tabs::TabAlertController> tab_alert_controller =
        tabs::TabFeatures::GetUserDataFactoryForTesting()
            .CreateInstance<tabs::TabAlertController>(*tab_interface,
                                                      *tab_interface);
    tab_features->SetTabAlertControllerForTesting(
        std::move(tab_alert_controller));

    owned_tabs_.push_back(std::move(tab_model));
    all_tabs_.push_back(tab_interface);
    ON_CALL(*tab_list_, GetAllTabs())
        .WillByDefault(testing::Return(
            base::ToVector(all_tabs_, &raw_ptr<tabs::TabInterface>::get)));
    ON_CALL(*tab_list_, GetTabCount())
        .WillByDefault(testing::Return(static_cast<int>(all_tabs_.size())));
    ON_CALL(*tab_list_, GetIndexOfTab(tab_interface->GetHandle()))
        .WillByDefault(testing::Return(static_cast<int>(all_tabs_.size()) - 1));

    ON_CALL(*tab_list_, GetActiveTab())
        .WillByDefault(testing::Return(tab_interface));

    return tab_interface;
  }

 protected:
  base::TimeTicks last_active_time_ticks_;
  std::unique_ptr<TestingProfile> other_profile_;
  std::vector<std::unique_ptr<tabs::TabModel>> owned_tabs_;
  std::vector<raw_ptr<tabs::TabInterface>> all_tabs_;
  std::unique_ptr<MockTabListInterface> tab_list_;
  std::unique_ptr<ui::ScopedUnownedUserData<TabListInterface>>
      tab_list_registration_;
  ui::UnownedUserDataHost user_data_host_;
  MockBrowserWindowInterface browser_window_interface_;
  base::HistogramTester histogram_tester_;
  variations::test::ScopedVariationsIdsProvider get_variations_ids_provider_{
      variations::VariationsIdsProvider::Mode::kUseSignedInState};
  const tabs::TabModel::PreventFeatureInitializationForTesting prevent_;
};

TEST_F(ContextualSearchboxHandlerTestTabsTest, AddTabContext) {
  auto sample_url = GURL("https://www.google.com");
  tabs::TabInterface* tab = AddTab(sample_url);
  const int sample_tab_id = tab->GetHandle().raw_value();

  MockTabContextualizationController* tab_contextualization_controller =
      static_cast<MockTabContextualizationController*>(
          lens::TabContextualizationController::From(tab));
  EXPECT_CALL(*tab_contextualization_controller, GetPageContext(testing::_))
      .Times(1)
      .WillRepeatedly(
          [](lens::TabContextualizationController::GetPageContextCallback
                 callback) {
            std::move(callback).Run(
                std::make_unique<lens::ContextualInputData>());
          });

  EXPECT_CALL(query_controller(),
              StartFileUploadFlow(testing::_, testing::NotNull(), testing::_))
      .Times(1);
  EXPECT_CALL(mock_searchbox_page_, OnInputStateChanged).Times(1);
  base::MockCallback<ComposeboxHandler::AddTabContextCallback> callback;
  EXPECT_CALL(callback, Run).Times(1);

  auto sample_contextual_input_data =
      std::make_unique<lens::ContextualInputData>();
  sample_contextual_input_data->page_url = sample_url;
  handler().AddTabContext(sample_tab_id, /*delay_upload=*/false,
                          searchbox::mojom::TabAttachmentSource::kContextMenu,
                          callback.Get());

  // Flush the mojo pipe to ensure the callback is run.
  mock_searchbox_page_.FlushForTesting();

  histogram_tester_.ExpectUniqueSample(
      "ContextualSearch.AttachmentButtonUsed.NewTabPage",
      contextual_search::ContextualSearchAttachmentButtonType::kCurrentTab, 1);
}

TEST_F(ContextualSearchboxHandlerTestTabsTest,
       AddTabContext_EvaluatesInputStateWhileGetPageContextPending) {
  auto sample_url = GURL("https://www.google.com");
  tabs::TabInterface* tab = AddTab(sample_url);
  const int sample_tab_id = tab->GetHandle().raw_value();

  ASSERT_TRUE(handler().input_state_model());
  EXPECT_THAT(
      handler().input_state_model()->GetInputState().disabled_tools,
      testing::Not(testing::Contains(omnibox::ToolMode::TOOL_MODE_CANVAS)));

  lens::TabContextualizationController::GetPageContextCallback
      pending_page_context_callback;
  MockTabContextualizationController* tab_contextualization_controller =
      static_cast<MockTabContextualizationController*>(
          lens::TabContextualizationController::From(tab));
  EXPECT_CALL(*tab_contextualization_controller, GetPageContext(testing::_))
      .WillOnce([&pending_page_context_callback](
                    lens::TabContextualizationController::GetPageContextCallback
                        callback) {
        pending_page_context_callback = std::move(callback);
      });

  EXPECT_CALL(mock_searchbox_page_, OnInputStateChanged).Times(1);
  base::test::TestFuture<base::expected<
      base::UnguessableToken, contextual_search::ContextUploadErrorType>>
      future;
  handler().AddTabContext(sample_tab_id, /*delay_upload=*/false,
                          searchbox::mojom::TabAttachmentSource::kContextMenu,
                          future.GetCallback());
  mock_searchbox_page_.FlushForTesting();

  ASSERT_TRUE(future.Get().has_value());
  EXPECT_TRUE(pending_page_context_callback);
  // Incompatible tools (e.g. Canvas, which only allows image input in SetUp)
  // must already be disabled before GetPageContext finishes.
  EXPECT_THAT(handler().input_state_model()->GetInputState().disabled_tools,
              testing::Contains(omnibox::ToolMode::TOOL_MODE_CANVAS));
}

// The session lookup in `OnGetTabPageContext()` can replace and destroy the
// session that started the tab context fetch, e.g. when the WebUI's task no
// longer matches its session.
TEST_F(ContextualSearchboxHandlerTestTabsTest,
       AddTabContext_SessionReplacedWhenPageContextArrives) {
  tabs::TabInterface* tab = AddTab(GURL("https://www.google.com"));

  auto create_session = [&]() {
    auto session = service_->CreateSessionForTesting(
        std::make_unique<testing::NiceMock<MockQueryController>>(
            /*identity_manager=*/nullptr, url_loader_factory(),
            version_info::Channel::UNKNOWN, "en-US", template_url_service(),
            fake_variations_client(),
            std::make_unique<
                contextual_search::ContextualSearchContextController::
                    ConfigParams>()),
        std::make_unique<
            testing::NiceMock<MockContextualSearchMetricsRecorder>>());
    session->CheckSearchContentSharingSettings(profile()->GetPrefs());
    return session;
  };
  std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
      active_session = create_session();
  std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
      replacement_session = create_session();
  bool replace_on_next_lookup = false;

  testing::NiceMock<MockSearchboxPage> page;
  auto handler = std::make_unique<FakeContextualSearchboxHandler>(
      mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
      page.BindAndGetRemote(), profile(), web_contents(),
      std::make_unique<TestOmniboxClient>(), base::BindLambdaForTesting([&]() {
        if (replace_on_next_lookup) {
          replace_on_next_lookup = false;
          active_session = std::move(replacement_session);
        }
        return active_session.get();
      }));
  page.FlushForTesting();

  lens::TabContextualizationController::GetPageContextCallback
      pending_page_context_callback;
  MockTabContextualizationController* tab_contextualization_controller =
      static_cast<MockTabContextualizationController*>(
          lens::TabContextualizationController::From(tab));
  EXPECT_CALL(*tab_contextualization_controller, GetPageContext(testing::_))
      .WillOnce([&pending_page_context_callback](
                    lens::TabContextualizationController::GetPageContextCallback
                        callback) {
        pending_page_context_callback = std::move(callback);
      });
  base::test::TestFuture<base::expected<
      base::UnguessableToken, contextual_search::ContextUploadErrorType>>
      future;
  handler->AddTabContext(tab->GetHandle().raw_value(), /*delay_upload=*/false,
                         searchbox::mojom::TabAttachmentSource::kContextMenu,
                         future.GetCallback());
  page.FlushForTesting();
  ASSERT_TRUE(future.Get().has_value());
  const base::UnguessableToken context_token = future.Get().value();
  ASSERT_TRUE(pending_page_context_callback);
  base::WeakPtr<contextual_search::ContextualSearchSessionHandle>
      original_session = active_session->AsWeakPtr();

  EXPECT_CALL(
      page,
      OnContextualInputStatusChanged(
          context_token, contextual_search::ContextUploadStatus::kUploadFailed,
          testing::Optional(contextual_search::ContextUploadErrorType::
                                kBrowserProcessingError)));
  replace_on_next_lookup = true;
  std::move(pending_page_context_callback)
      .Run(std::make_unique<lens::ContextualInputData>());
  page.FlushForTesting();

  // The lookup freed the session that started the fetch.
  EXPECT_FALSE(original_session);
}

TEST_F(ContextualSearchboxHandlerTestTabsTest, ClearFiles_KeepTabs) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(omnibox::kContextManagementInComposebox);

  // Add a file context:
  searchbox::mojom::SelectedFileInfoPtr file_info =
      searchbox::mojom::SelectedFileInfo::New();
  file_info->file_name = "test.png";
  file_info->selection_time = base::Time::Now();
  file_info->mime_type = "application/image";

  std::vector<uint8_t> test_data = {1, 2, 3, 4};
  auto test_data_span = base::span<const uint8_t>(test_data);
  mojo_base::BigBuffer file_data(test_data_span);

  base::UnguessableToken file_token;
  EXPECT_CALL(query_controller(), StartFileUploadFlow)
      .WillOnce([&](const base::UnguessableToken& token, auto, auto) {
        file_token = token;
        query_controller().AddFileInfoForTesting(token, lens::MimeType::kImage);
      });
  base::MockCallback<ComposeboxHandler::AddFileContextCallback> file_callback;
  EXPECT_CALL(file_callback, Run).Times(1);
  handler().AddFileContext(std::move(file_info), std::move(file_data),
                           file_callback.Get());

  // Add a tab context:
  auto sample_url = GURL("https://www.google.com");
  tabs::TabInterface* tab = AddTab(sample_url);
  const int sample_tab_id = tab->GetHandle().raw_value();

  MockTabContextualizationController* tab_contextualization_controller =
      static_cast<MockTabContextualizationController*>(
          lens::TabContextualizationController::From(tab));
  EXPECT_CALL(*tab_contextualization_controller, GetPageContext(testing::_))
      .Times(1)
      .WillRepeatedly(
          [](lens::TabContextualizationController::GetPageContextCallback
                 callback) {
            std::move(callback).Run(
                std::make_unique<lens::ContextualInputData>());
          });

  base::UnguessableToken tab_token;
  EXPECT_CALL(query_controller(),
              StartFileUploadFlow(testing::_, testing::NotNull(), testing::_))
      .WillOnce([&](const base::UnguessableToken& token, auto, auto) {
        tab_token = token;
        query_controller().AddTabFileInfoForTesting(
            token, sample_url, lens::MimeType::kAnnotatedPageContent,
            SessionID::FromSerializedValue(sample_tab_id));
      });
  EXPECT_CALL(mock_searchbox_page_, OnInputStateChanged).Times(2);
  base::MockCallback<ComposeboxHandler::AddTabContextCallback> tab_callback;
  EXPECT_CALL(tab_callback, Run).Times(1);
  handler().AddTabContext(sample_tab_id, /*delay_upload=*/false,
                          searchbox::mojom::TabAttachmentSource::kContextMenu,
                          tab_callback.Get());

  // Verify both tokens are uploaded:
  EXPECT_EQ(handler().GetUploadedContextTokens().size(), 2u);

  handler().ClearFiles(/*should_block_auto_suggested_tabs=*/false,
                       /*query_submitted=*/true);

  // Verify all uploaded tokens are cleared:
  EXPECT_EQ(handler().GetUploadedContextTokens().size(), 0u);

  // Verify tab token remains in submitted tabs:
  const auto& submitted_tabs = contextual_session_handle_->GetPersistedTabs();
  EXPECT_EQ(submitted_tabs.size(), 1u);
  auto it = submitted_tabs.find(SessionID::FromSerializedValue(sample_tab_id));
  ASSERT_NE(it, submitted_tabs.end());
  EXPECT_EQ(it->second.first, tab_token);
}

TEST_F(ContextualSearchboxHandlerTestTabsTest,
       ClearFiles_DoNotKeepTabsIfFlagDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(omnibox::kContextManagementInComposebox);

  // Add a file context:
  searchbox::mojom::SelectedFileInfoPtr file_info =
      searchbox::mojom::SelectedFileInfo::New();
  file_info->file_name = "test.png";
  file_info->selection_time = base::Time::Now();
  file_info->mime_type = "application/image";

  std::vector<uint8_t> test_data = {1, 2, 3, 4};
  auto test_data_span = base::span<const uint8_t>(test_data);
  mojo_base::BigBuffer file_data(test_data_span);

  base::UnguessableToken file_token;
  EXPECT_CALL(query_controller(), StartFileUploadFlow)
      .WillOnce([&](const base::UnguessableToken& token, auto, auto) {
        file_token = token;
        query_controller().AddFileInfoForTesting(token, lens::MimeType::kImage);
      });
  base::MockCallback<ComposeboxHandler::AddFileContextCallback> file_callback;
  EXPECT_CALL(file_callback, Run).Times(1);
  handler().AddFileContext(std::move(file_info), std::move(file_data),
                           file_callback.Get());

  // Add a tab context:
  auto sample_url = GURL("https://www.google.com");
  tabs::TabInterface* tab = AddTab(sample_url);
  const int sample_tab_id = tab->GetHandle().raw_value();

  MockTabContextualizationController* tab_contextualization_controller =
      static_cast<MockTabContextualizationController*>(
          lens::TabContextualizationController::From(tab));
  EXPECT_CALL(*tab_contextualization_controller, GetPageContext(testing::_))
      .Times(1)
      .WillRepeatedly(
          [](lens::TabContextualizationController::GetPageContextCallback
                 callback) {
            std::move(callback).Run(
                std::make_unique<lens::ContextualInputData>());
          });

  base::UnguessableToken tab_token;
  EXPECT_CALL(query_controller(),
              StartFileUploadFlow(testing::_, testing::NotNull(), testing::_))
      .WillOnce([&](const base::UnguessableToken& token, auto, auto) {
        tab_token = token;
        query_controller().AddTabFileInfoForTesting(
            token, sample_url, lens::MimeType::kAnnotatedPageContent,
            SessionID::FromSerializedValue(sample_tab_id));
      });
  EXPECT_CALL(mock_searchbox_page_, OnInputStateChanged).Times(2);
  base::MockCallback<ComposeboxHandler::AddTabContextCallback> tab_callback;
  EXPECT_CALL(tab_callback, Run).Times(1);
  handler().AddTabContext(sample_tab_id, /*delay_upload=*/false,
                          searchbox::mojom::TabAttachmentSource::kContextMenu,
                          tab_callback.Get());

  // Verify both tokens are uploaded:
  EXPECT_EQ(handler().GetUploadedContextTokens().size(), 2u);

  handler().ClearFiles(/*should_block_auto_suggested_tabs=*/false,
                       /*query_submitted=*/true);

  // Verify no tokens remain since the feature is disabled:
  auto remaining_tokens = handler().GetUploadedContextTokens();
  EXPECT_EQ(remaining_tokens.size(), 0u);
}

TEST_F(ContextualSearchboxHandlerTestTabsTest, AddTabContextNotFound) {
  base::MockCallback<ComposeboxHandler::AddTabContextCallback> callback;
  base::expected<base::UnguessableToken,
                 contextual_search::ContextUploadErrorType>
      callback_result =
          base::ok(base::UnguessableToken());  // Initialize with dummy

  EXPECT_CALL(callback, Run).WillOnce(testing::SaveArg<0>(&callback_result));

  handler().AddTabContext(0, false,
                          searchbox::mojom::TabAttachmentSource::kContextMenu,
                          callback.Get());

  // Flush the mojo pipe to ensure the callback is run.
  mock_searchbox_page_.FlushForTesting();

  EXPECT_FALSE(callback_result.has_value());
  EXPECT_EQ(callback_result.error(),
            contextual_search::ContextUploadErrorType::kBrowserProcessingError);
}

TEST_F(ContextualSearchboxHandlerTestTabsTest, AddTabContext_PolicyDisabled) {
  profile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kDisabled));

  auto sample_url = GURL("https://www.google.com");
  tabs::TabInterface* tab = AddTab(sample_url);
  const int sample_tab_id = tab->GetHandle().raw_value();

  EXPECT_CALL(query_controller(), StartFileUploadFlow).Times(0);
  base::MockCallback<ComposeboxHandler::AddTabContextCallback> callback;
  base::expected<base::UnguessableToken,
                 contextual_search::ContextUploadErrorType>
      callback_result =
          base::ok(base::UnguessableToken());  // Initialize with dummy

  EXPECT_CALL(callback, Run).WillOnce(testing::SaveArg<0>(&callback_result));

  handler().AddTabContext(sample_tab_id, /*delay_upload=*/false,
                          searchbox::mojom::TabAttachmentSource::kContextMenu,
                          callback.Get());

  // Flush the mojo pipe to ensure the callback is run.
  mock_searchbox_page_.FlushForTesting();

  EXPECT_FALSE(callback_result.has_value());
  EXPECT_EQ(callback_result.error(),
            contextual_search::ContextUploadErrorType::kBrowserProcessingError);
}

TEST_F(ContextualSearchboxHandlerTestTabsTest, AddTabContext_DelayUpload) {
  // Arrange
  auto sample_url = GURL("https://www.google.com");
  tabs::TabInterface* tab = AddTab(sample_url);
  const int sample_tab_id = tab->GetHandle().raw_value();

  contextual_search::ContextUploadStatus status;

  MockTabContextualizationController* tab_contextualization_controller =
      static_cast<MockTabContextualizationController*>(
          lens::TabContextualizationController::From(tab));
  EXPECT_CALL(*tab_contextualization_controller, GetPageContext(testing::_))
      .Times(1)
      .WillRepeatedly(
          [](lens::TabContextualizationController::GetPageContextCallback
                 callback) {
            std::move(callback).Run(
                std::make_unique<lens::ContextualInputData>());
          });

  // `ComposeboxQueryController::StartFileUploadFlow` should not be called when
  // tab context is added, upload should be delayed, and the tab context
  // should be cached.
  ASSERT_FALSE(handler().tab_context_snapshot_.has_value());
  EXPECT_CALL(query_controller(),
              StartFileUploadFlow(testing::_, testing::NotNull(), testing::_))
      .Times(0);
  EXPECT_CALL(mock_searchbox_page_, OnContextualInputStatusChanged)
      .Times(1)
      .WillOnce(
          [&status](
              const base::UnguessableToken& context_token,
              contextual_search::ContextUploadStatus context_upload_status,
              std::optional<contextual_search::ContextUploadErrorType>
                  context_upload_error_type) {
            status = context_upload_status;
          });
  EXPECT_CALL(mock_searchbox_page_, OnInputStateChanged).Times(1);

  base::MockCallback<ComposeboxHandler::AddTabContextCallback> callback;
  EXPECT_CALL(callback, Run).Times(1);

  auto sample_contextual_input_data =
      std::make_unique<lens::ContextualInputData>();
  sample_contextual_input_data->page_url = sample_url;

  // Act
  handler().AddTabContext(sample_tab_id, /*delay_upload=*/true,
                          searchbox::mojom::TabAttachmentSource::kContextMenu,
                          callback.Get());
  // Flush the mojo pipe to ensure the callback is run and captures the status.
  mock_searchbox_page_.FlushForTesting();

  // Assert
  ASSERT_TRUE(handler().tab_context_snapshot_.has_value());
  ASSERT_TRUE(handler().context_input_data().has_value());
  ASSERT_EQ(contextual_search::ContextUploadStatus::kProcessing, status);

  histogram_tester_.ExpectUniqueSample(
      "ContextualSearch.AttachmentButtonUsed.NewTabPage",
      contextual_search::ContextualSearchAttachmentButtonType::kSuggestedTab, 1);
}

TEST_F(ContextualSearchboxHandlerTestTabsTest, AddTabContext_RecentTab) {
  auto sample_url_1 = GURL("https://www.google.com");
  auto sample_url_2 = GURL("https://www.youtube.com");
  tabs::TabInterface* tab1 = AddTab(sample_url_1);
  AddTab(sample_url_2);
  const int sample_tab_id_1 = tab1->GetHandle().raw_value();

  MockTabContextualizationController* tab_contextualization_controller =
      static_cast<MockTabContextualizationController*>(
          lens::TabContextualizationController::From(tab1));
  EXPECT_CALL(*tab_contextualization_controller, GetPageContext(testing::_))
      .WillOnce(
          [](lens::TabContextualizationController::GetPageContextCallback
                 callback) {
            std::move(callback).Run(
                std::make_unique<lens::ContextualInputData>());
          });

  EXPECT_CALL(query_controller(),
              StartFileUploadFlow(testing::_, testing::NotNull(), testing::_));
  EXPECT_CALL(mock_searchbox_page_, OnInputStateChanged);
  base::MockCallback<ComposeboxHandler::AddTabContextCallback> callback;
  EXPECT_CALL(callback, Run);

  handler().AddTabContext(sample_tab_id_1, /*delay_upload=*/false,
                          searchbox::mojom::TabAttachmentSource::kContextMenu,
                          callback.Get());

  // Flush the mojo pipe to ensure the callback is run.
  mock_searchbox_page_.FlushForTesting();

  histogram_tester_.ExpectUniqueSample(
      "ContextualSearch.AttachmentButtonUsed.NewTabPage",
      contextual_search::ContextualSearchAttachmentButtonType::kRecentTab, 1);
}

TEST_F(ContextualSearchboxHandlerTestTabsTest, DeleteContext_DelayUpload) {
  // Arrange
  auto sample_url = GURL("https://www.google.com");
  tabs::TabInterface* tab = AddTab(sample_url);
  const int sample_tab_id = tab->GetHandle().raw_value();

  MockTabContextualizationController* tab_contextualization_controller =
      static_cast<MockTabContextualizationController*>(
          lens::TabContextualizationController::From(tab));
  EXPECT_CALL(*tab_contextualization_controller, GetPageContext(testing::_))
      .Times(1)
      .WillRepeatedly(
          [](lens::TabContextualizationController::GetPageContextCallback
                 callback) {
            std::move(callback).Run(
                std::make_unique<lens::ContextualInputData>());
          });

  // `ComposeboxQueryController::StartFileUploadFlow` should not be called when
  // tab context is added and upload should be delayed.
  EXPECT_CALL(query_controller(),
              StartFileUploadFlow(testing::_, testing::NotNull(), testing::_))
      .Times(0);
  EXPECT_CALL(mock_searchbox_page_, OnInputStateChanged).Times(2);
  base::test::TestFuture<base::expected<
      base::UnguessableToken, contextual_search::ContextUploadErrorType>>
      future;
  auto sample_contextual_input_data =
      std::make_unique<lens::ContextualInputData>();
  sample_contextual_input_data->page_url = sample_url;
  handler().AddTabContext(sample_tab_id, /*delay_upload=*/true,
                          searchbox::mojom::TabAttachmentSource::kContextMenu,
                          future.GetCallback());
  // Flush the mojo pipe to ensure the callback is run.
  mock_searchbox_page_.FlushForTesting();

  ASSERT_TRUE(future.Get().has_value());
  auto file_token = future.Get().value();
  ASSERT_TRUE(handler().tab_context_snapshot_.has_value());
  ASSERT_EQ(file_token, handler().tab_context_snapshot_.value().first);

  // Act
  // Delete context.
  handler().DeleteContext(file_token, /*from_automatic_chip=*/false);
  mock_searchbox_page_.FlushForTesting();

  // Assert
  ASSERT_FALSE(handler().tab_context_snapshot_.has_value());
  ASSERT_FALSE(handler().context_input_data().has_value());
}

// Tests that context input data is set when there is delayed
// context, and cleared when in multi-context mode.
TEST_F(ContextualSearchboxHandlerTestTabsTest,
       ContextInputDataChangesOnMultiContext) {
  // Add delayed context and ensure context input data is set.
  auto url1 = GURL("https://www.google.com");
  tabs::TabInterface* tab1 = AddTab(url1);
  const int tab_id1 = tab1->GetHandle().raw_value();

  MockTabContextualizationController* tab_contextualization_controller1 =
      static_cast<MockTabContextualizationController*>(
          lens::TabContextualizationController::From(tab1));
  EXPECT_CALL(*tab_contextualization_controller1, GetPageContext(testing::_))
      .WillOnce([](lens::TabContextualizationController::GetPageContextCallback
                       callback) {
        std::move(callback).Run(std::make_unique<lens::ContextualInputData>());
      });

  EXPECT_CALL(mock_searchbox_page_, OnInputStateChanged).Times(3);

  base::MockCallback<ComposeboxHandler::AddTabContextCallback> callback;
  handler().AddTabContext(tab_id1, /*delay_upload=*/true,
                          searchbox::mojom::TabAttachmentSource::kContextMenu,
                          callback.Get());
  // Flush the mojo pipe to ensure the callback is run.
  mock_searchbox_page_.FlushForTesting();
  ASSERT_TRUE(handler().context_input_data().has_value());

  // Add non-delayed context and ensure context input data has no value.
  auto url2 = GURL("https://www.wikipedia.com");
  tabs::TabInterface* tab2 = AddTab(url2);
  const int tab_id2 = tab2->GetHandle().raw_value();
  MockTabContextualizationController* tab_contextualization_controller2 =
      static_cast<MockTabContextualizationController*>(
          lens::TabContextualizationController::From(tab2));
  EXPECT_CALL(*tab_contextualization_controller2, GetPageContext(testing::_))
      .WillOnce([](lens::TabContextualizationController::GetPageContextCallback
                       callback) {
        std::move(callback).Run(std::make_unique<lens::ContextualInputData>());
      });

  EXPECT_CALL(query_controller(),
              StartFileUploadFlow(testing::_, testing::NotNull(), testing::_))
      .Times(1);
  base::test::TestFuture<base::expected<
      base::UnguessableToken, contextual_search::ContextUploadErrorType>>
      future;
  handler().AddTabContext(tab_id2, /*delay_upload=*/false,
                          searchbox::mojom::TabAttachmentSource::kContextMenu,
                          future.GetCallback());
  mock_searchbox_page_.FlushForTesting();
  ASSERT_FALSE(handler().context_input_data().has_value());

  // Delete the non-delayed context and ensure context input data now has a
  // value again because the only context left is of delayed type.
  auto token = future.Get().value();
  handler().DeleteContext(token, /*from_automatic_chip=*/false);
  mock_searchbox_page_.FlushForTesting();
  mock_searchbox_page_.FlushForTesting();
  ASSERT_TRUE(handler().context_input_data().has_value());
}

TEST_F(ContextualSearchboxHandlerTestTabsTest, TabContextAddedMetric) {
  // Add a tab.
  tabs::TabInterface* tab = AddTab(GURL("https://example.com"));
  const int tab_id = tab->GetHandle().raw_value();

  // Mock the call to AddTabContext.
  MockTabContextualizationController* controller =
      static_cast<MockTabContextualizationController*>(
          lens::TabContextualizationController::From(tab));
  EXPECT_CALL(*controller, GetPageContext(testing::_))
      .WillOnce([](lens::TabContextualizationController::GetPageContextCallback
                       callback) {
        std::move(callback).Run(std::make_unique<lens::ContextualInputData>());
      });
  EXPECT_CALL(query_controller(),
              StartFileUploadFlow(testing::_, testing::NotNull(), testing::_))
      .Times(1);
  EXPECT_CALL(mock_searchbox_page_, OnInputStateChanged).Times(1);

  auto* metrics_recorder_ptr = GetMetricsRecorderPtr();
  ASSERT_THAT(metrics_recorder_ptr, testing::NotNull());
  EXPECT_CALL(*metrics_recorder_ptr, NotifySessionStateChanged(testing::_))
      .WillRepeatedly(testing::Invoke(
          metrics_recorder_ptr,
          &MockContextualSearchMetricsRecorder::NotifySessionStateChangedBase));

  base::test::TestFuture<base::expected<
      base::UnguessableToken, contextual_search::ContextUploadErrorType>>
      future;
  handler().NotifySessionStarted();
  handler().AddTabContext(tab_id, false,
                          searchbox::mojom::TabAttachmentSource::kContextMenu,
                          future.GetCallback());
  ASSERT_TRUE(future.Wait());
  EXPECT_TRUE(future.Get().has_value());

  // Check that the histogram was recorded.
  handler().NotifySessionStateChanged(SessionState::kSessionAbandoned);
  histogram_tester().ExpectUniqueSample(
      "ContextualSearch.TabContextAdded.V2.NewTabPage", 1, 1);
  histogram_tester().ExpectUniqueSample(
      "ContextualSearch.TabWithDuplicateTitleClicked.V2.NewTabPage", 0, 1);
}

TEST_F(ContextualSearchboxHandlerTestTabsTest,
       OnContextUploadStatusChanged_TerminalFailureRemovesUnderline) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(omnibox::kContextManagementInComposebox);

  auto* contextual_tasks_service =
      static_cast<contextual_tasks::MockContextualTasksService*>(
          contextual_tasks::ContextualTasksServiceFactory::GetForProfile(
              profile()));
  ASSERT_TRUE(contextual_tasks_service);

  auto tab_contents = CreateWebContents();
  tabs::MockTabInterface window_tab;
  ON_CALL(window_tab, GetBrowserWindowInterface())
      .WillByDefault(testing::Return(browser_window_interface()));
  ON_CALL(window_tab, GetProfile()).WillByDefault(testing::Return(profile()));
  ON_CALL(window_tab, GetContents())
      .WillByDefault(testing::Return(tab_contents.get()));

  auto active_task_context_provider =
      std::make_unique<contextual_tasks::ActiveTaskContextProviderImpl>(
          browser_window_interface(), contextual_tasks_service);

  base::UnguessableToken context_token = base::UnguessableToken::Create();
  int32_t tab_id = window_tab.GetHandle().raw_value();

  struct TestObserver
      : public contextual_tasks::ActiveTaskContextProvider::Observer {
    void OnContextTabsChanged(
        const std::set<tabs::TabHandle>& context_tabs) override {
      context_tabs_ = context_tabs;
    }
    std::set<tabs::TabHandle> context_tabs_;
  } observer;
  active_task_context_provider->AddObserver(&observer);

  handler().selected_tabs[context_token] = tab_id;
  active_task_context_provider->AddLocalTabUnderline(tabs::TabHandle(tab_id),
                                                     web_contents());

  // Verify that the underline is initially added.
  EXPECT_FALSE(observer.context_tabs_.find(tabs::TabHandle(tab_id)) ==
               observer.context_tabs_.end());

  handler().OnContextUploadStatusChanged(
      context_token, lens::MimeType::kUnknown,
      contextual_search::ContextUploadStatus::kValidationFailed,
      contextual_search::ContextUploadErrorType::kImageProcessingError);

  EXPECT_TRUE(handler().selected_tabs.find(context_token) ==
              handler().selected_tabs.end());
  EXPECT_TRUE(observer.context_tabs_.find(tabs::TabHandle(tab_id)) ==
              observer.context_tabs_.end());

  active_task_context_provider->RemoveObserver(&observer);
  active_task_context_provider.reset();
}

TEST_F(ContextualSearchboxHandlerTestTabsTest,
       OnContextUploadStatusChanged_SuccessDoesNotRemoveUnderline) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(omnibox::kContextManagementInComposebox);

  auto* contextual_tasks_service =
      static_cast<contextual_tasks::MockContextualTasksService*>(
          contextual_tasks::ContextualTasksServiceFactory::GetForProfile(
              profile()));
  ASSERT_TRUE(contextual_tasks_service);

  auto tab_contents = CreateWebContents();
  tabs::MockTabInterface window_tab;
  ON_CALL(window_tab, GetBrowserWindowInterface())
      .WillByDefault(testing::Return(browser_window_interface()));
  ON_CALL(window_tab, GetProfile()).WillByDefault(testing::Return(profile()));
  ON_CALL(window_tab, GetContents())
      .WillByDefault(testing::Return(tab_contents.get()));

  auto active_task_context_provider =
      std::make_unique<contextual_tasks::ActiveTaskContextProviderImpl>(
          browser_window_interface(), contextual_tasks_service);

  base::UnguessableToken context_token = base::UnguessableToken::Create();
  int32_t tab_id = window_tab.GetHandle().raw_value();

  struct TestObserver
      : public contextual_tasks::ActiveTaskContextProvider::Observer {
    void OnContextTabsChanged(
        const std::set<tabs::TabHandle>& context_tabs) override {
      context_tabs_ = context_tabs;
    }
    std::set<tabs::TabHandle> context_tabs_;
  } observer;
  active_task_context_provider->AddObserver(&observer);

  handler().selected_tabs[context_token] = tab_id;
  active_task_context_provider->AddLocalTabUnderline(tabs::TabHandle(tab_id),
                                                     web_contents());

  // Verify that the underline is initially added.
  EXPECT_FALSE(observer.context_tabs_.find(tabs::TabHandle(tab_id)) ==
               observer.context_tabs_.end());

  handler().OnContextUploadStatusChanged(
      context_token, lens::MimeType::kUnknown,
      contextual_search::ContextUploadStatus::kUploadSuccessful, std::nullopt);

  EXPECT_FALSE(handler().selected_tabs.find(context_token) ==
               handler().selected_tabs.end());
  EXPECT_FALSE(observer.context_tabs_.find(tabs::TabHandle(tab_id)) ==
               observer.context_tabs_.end());

  active_task_context_provider->RemoveObserver(&observer);
  active_task_context_provider.reset();
}

TEST_F(ContextualSearchboxHandlerTestTabsTest,
       OnContextUploadStatusChanged_MissingTokenDoesNotAffectOtherUnderlines) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(omnibox::kContextManagementInComposebox);

  auto* contextual_tasks_service =
      static_cast<contextual_tasks::MockContextualTasksService*>(
          contextual_tasks::ContextualTasksServiceFactory::GetForProfile(
              profile()));
  ASSERT_TRUE(contextual_tasks_service);

  auto tab_contents1 = CreateWebContents();
  tabs::MockTabInterface window_tab1;
  ON_CALL(window_tab1, GetBrowserWindowInterface())
      .WillByDefault(testing::Return(browser_window_interface()));
  ON_CALL(window_tab1, GetProfile()).WillByDefault(testing::Return(profile()));
  ON_CALL(window_tab1, GetContents())
      .WillByDefault(testing::Return(tab_contents1.get()));

  auto tab_contents2 = CreateWebContents();
  tabs::MockTabInterface window_tab2;
  ON_CALL(window_tab2, GetBrowserWindowInterface())
      .WillByDefault(testing::Return(browser_window_interface()));
  ON_CALL(window_tab2, GetProfile()).WillByDefault(testing::Return(profile()));
  ON_CALL(window_tab2, GetContents())
      .WillByDefault(testing::Return(tab_contents2.get()));

  auto active_task_context_provider =
      std::make_unique<contextual_tasks::ActiveTaskContextProviderImpl>(
          browser_window_interface(), contextual_tasks_service);

  base::UnguessableToken context_token1 = base::UnguessableToken::Create();
  base::UnguessableToken context_token2 = base::UnguessableToken::Create();
  int32_t tab_id1 = window_tab1.GetHandle().raw_value();
  int32_t tab_id2 = window_tab2.GetHandle().raw_value();

  struct TestObserver
      : public contextual_tasks::ActiveTaskContextProvider::Observer {
    void OnContextTabsChanged(
        const std::set<tabs::TabHandle>& context_tabs) override {
      context_tabs_ = context_tabs;
    }
    std::set<tabs::TabHandle> context_tabs_;
  } observer;
  active_task_context_provider->AddObserver(&observer);

  handler().selected_tabs[context_token1] = tab_id1;
  active_task_context_provider->AddLocalTabUnderline(tabs::TabHandle(tab_id1),
                                                     web_contents());
  active_task_context_provider->AddLocalTabUnderline(tabs::TabHandle(tab_id2),
                                                     web_contents());

  // Verify both underlines are initially added.
  EXPECT_FALSE(observer.context_tabs_.find(tabs::TabHandle(tab_id1)) ==
               observer.context_tabs_.end());
  EXPECT_FALSE(observer.context_tabs_.find(tabs::TabHandle(tab_id2)) ==
               observer.context_tabs_.end());

  handler().OnContextUploadStatusChanged(
      context_token2, lens::MimeType::kUnknown,
      contextual_search::ContextUploadStatus::kValidationFailed,
      contextual_search::ContextUploadErrorType::kImageProcessingError);

  EXPECT_FALSE(observer.context_tabs_.find(tabs::TabHandle(tab_id1)) ==
               observer.context_tabs_.end());
  EXPECT_FALSE(observer.context_tabs_.find(tabs::TabHandle(tab_id2)) ==
               observer.context_tabs_.end());

  active_task_context_provider->RemoveObserver(&observer);
  active_task_context_provider.reset();
}

// Clearing the input plate via the clear button must recompute the tab strip
// underlines. Tabs attached from an AIM page are underlined through the backend
// task context rather than only through local underlines, so removing the
// local underlines alone leaves stale underlines behind.
TEST_F(ContextualSearchboxHandlerTestTabsTest,
       ClearFiles_RefreshesActiveTaskContextProviderOnClear) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(omnibox::kContextManagementInComposebox);

  testing::StrictMock<MockActiveTaskContextProvider> provider;
  ui::ScopedUnownedUserData<contextual_tasks::ActiveTaskContextProvider>
      provider_registration(user_data_host_, provider);

  // Seed a tab token submitted in an earlier turn so the test verifies that
  // clearing unsubmitted tabs preserves prior-turn submitted tab tokens and
  // does not remove their local tab underline.
  const int32_t submitted_tab_id = 123;
  const SessionID submitted_session_tab_id =
      SessionID::FromSerializedValue(submitted_tab_id);
  base::UnguessableToken submitted_token =
      contextual_session_handle_->CreateContextToken();
  query_controller().AddTabFileInfoForTesting(
      submitted_token, GURL("https://submitted.example.com"),
      lens::MimeType::kAnnotatedPageContent, submitted_session_tab_id);

  // Also seed a submitted tab that was subsequently deselected in the context
  // library so the test verifies deselected tabs are NOT preserved in
  // `selected_tabs` on clear.
  const int32_t deselected_tab_id = 321;
  const SessionID deselected_session_tab_id =
      SessionID::FromSerializedValue(deselected_tab_id);
  base::UnguessableToken deselected_token =
      contextual_session_handle_->CreateContextToken();
  query_controller().AddTabFileInfoForTesting(
      deselected_token, GURL("https://deselected.example.com"),
      lens::MimeType::kAnnotatedPageContent, deselected_session_tab_id);

  contextual_session_handle_->ClearFiles(/*query_submitted=*/true);
  // Keep only `submitted_token` in `submitted_context_tokens_` and mark
  // `deselected_session_tab_id` deselected in `tab_context_`.
  contextual_session_handle_->SetSubmittedContextTokens({submitted_token});
  contextual_session_handle_->set_deselected_tabs_urls(
      {{deselected_session_tab_id,
        {GURL("https://deselected.example.com"), "Deselected"}}});
  ASSERT_EQ(
      contextual_session_handle_->GetTokenForTab(submitted_session_tab_id),
      submitted_token);

  // Seed an unsubmitted tab token on the session handle so the test verifies
  // that `ClearFiles()` drops unsubmitted session tokens before
  // `RefreshContext()` recomputes backend underlines.
  const SessionID session_tab_id = SessionID::FromSerializedValue(456);
  base::UnguessableToken token1 =
      contextual_session_handle_->CreateContextToken();
  query_controller().AddTabFileInfoForTesting(
      token1, GURL("https://example.com"),
      lens::MimeType::kAnnotatedPageContent, session_tab_id);
  ASSERT_EQ(contextual_session_handle_->GetTokenForTab(session_tab_id), token1);

  base::UnguessableToken token2 = base::UnguessableToken::Create();
  int32_t tab_id1 = 456;
  int32_t tab_id2 = 789;
  handler().selected_tabs[submitted_token] = submitted_tab_id;
  handler().selected_tabs[deselected_token] = deselected_tab_id;
  handler().selected_tabs[token1] = tab_id1;
  handler().selected_tabs[token2] = tab_id2;

  testing::Expectation remove_deselected = EXPECT_CALL(
      provider, RemoveLocalTabUnderline(tabs::TabHandle(deselected_tab_id),
                                        web_contents()));
  testing::Expectation remove1 = EXPECT_CALL(
      provider,
      RemoveLocalTabUnderline(tabs::TabHandle(tab_id1), web_contents()));
  testing::Expectation remove2 = EXPECT_CALL(
      provider,
      RemoveLocalTabUnderline(tabs::TabHandle(tab_id2), web_contents()));
  EXPECT_CALL(provider, RefreshContext())
      .After(remove_deselected, remove1, remove2)
      .WillOnce([&]() {
        // Unsubmitted session tokens must already be cleared when
        // `RefreshContext()` runs (so their backend underlines are dropped),
        // while tokens from tabs submitted in earlier turns must remain intact.
        EXPECT_TRUE(handler().GetUploadedContextTokens().empty());
        EXPECT_TRUE(contextual_session_handle_->GetTokenForTab(session_tab_id)
                        .is_empty());
        EXPECT_EQ(contextual_session_handle_->GetTokenForTab(
                      submitted_session_tab_id),
                  submitted_token);
      });

  handler().ClearFiles(/*should_block_auto_suggested_tabs=*/false);

  ASSERT_EQ(handler().selected_tabs.size(), 1u);
  EXPECT_EQ(handler().selected_tabs[submitted_token], submitted_tab_id);
}

// Even when `selected_tabs` is empty (for example, when only delayed or
// session-level context is being cleared), `ClearFiles()` must still call
// `RefreshContext()` once so backend underlines are recomputed.
TEST_F(ContextualSearchboxHandlerTestTabsTest,
       ClearFiles_RefreshesContextWhenSelectedTabsEmpty) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(omnibox::kContextManagementInComposebox);

  testing::StrictMock<MockActiveTaskContextProvider> provider;
  ui::ScopedUnownedUserData<contextual_tasks::ActiveTaskContextProvider>
      provider_registration(user_data_host_, provider);

  ASSERT_TRUE(handler().selected_tabs.empty());

  EXPECT_CALL(provider, RemoveLocalTabUnderline).Times(0);
  EXPECT_CALL(provider, RefreshContext()).Times(1);

  handler().ClearFiles(/*should_block_auto_suggested_tabs=*/false);
}

// Submitting a query keeps the attached tabs in context, so the underlines
// must not be touched on that path.
TEST_F(ContextualSearchboxHandlerTestTabsTest,
       ClearFiles_DoesNotTouchUnderlinesOnSubmit) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(omnibox::kContextManagementInComposebox);

  testing::StrictMock<MockActiveTaskContextProvider> provider;
  ui::ScopedUnownedUserData<contextual_tasks::ActiveTaskContextProvider>
      provider_registration(user_data_host_, provider);

  base::UnguessableToken context_token = base::UnguessableToken::Create();
  int32_t tab_id = 456;
  handler().selected_tabs[context_token] = tab_id;

  EXPECT_CALL(provider, RemoveLocalTabUnderline).Times(0);
  EXPECT_CALL(provider, RefreshContext).Times(0);

  handler().ClearFiles(/*should_block_auto_suggested_tabs=*/false,
                       /*query_submitted=*/true);

  EXPECT_EQ(handler().selected_tabs.size(), 1u);
}

TEST_F(ContextualSearchboxHandlerTestTabsTest,
       TabStripModelObserverIsAddedWithValidSession) {
  EXPECT_CALL(mock_searchbox_page_, OnTabStripChanged).Times(1);
  handler().OnTabAdded(*tab_list(), nullptr, 0);
  mock_searchbox_page_.FlushForTesting();
}

TEST_F(ContextualSearchboxHandlerTestTabsTest,
       TabStripModelObserverSelectivelyNotifies) {
  {
    // Tab insert updates notify.
    EXPECT_CALL(mock_searchbox_page_, OnTabStripChanged).Times(1);
    handler().OnTabAdded(*tab_list(), nullptr, 0);
    mock_searchbox_page_.FlushForTesting();
  }
  {
    // Tab active updates notify.
    EXPECT_CALL(mock_searchbox_page_, OnTabStripChanged).Times(1);
    handler().OnActiveTabChanged(*tab_list(), nullptr);
    mock_searchbox_page_.FlushForTesting();
  }
}

TEST_F(ContextualSearchboxHandlerTestTabsTest,
       ActiveTabNavigationObserverNotifies) {
  tabs::TabInterface* tab = AddTab(GURL("https://example.com"));

  mock_searchbox_page_.receiver_.reset();
  handler_ = std::make_unique<FakeContextualSearchboxHandler>(
      mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
      mock_searchbox_page_.BindAndGetRemote(), profile(), web_contents(),
      std::make_unique<TestOmniboxClient>(), base::BindLambdaForTesting([&]() {
        return contextual_session_handle_.get();
      }));

  EXPECT_CALL(mock_searchbox_page_, OnTabStripChanged).Times(1);

  content::WebContents* active_contents = tab->GetContents();
  content::WebContentsTester::For(active_contents)
      ->NavigateAndCommit(GURL("https://example.com/new_path"));

  mock_searchbox_page_.FlushForTesting();
}

TEST_F(ContextualSearchboxHandlerTestTabsTest,
       ActiveTabNavigationObserverNotifiesOnTitleSet) {
  tabs::TabInterface* tab = AddTab(GURL("https://example.com"));

  mock_searchbox_page_.receiver_.reset();
  handler_ = std::make_unique<FakeContextualSearchboxHandler>(
      mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
      mock_searchbox_page_.BindAndGetRemote(), profile(), web_contents(),
      std::make_unique<TestOmniboxClient>(), base::BindLambdaForTesting([&]() {
        return contextual_session_handle_.get();
      }));

  EXPECT_CALL(mock_searchbox_page_, OnTabStripChanged).Times(1);

  content::WebContents* active_contents = tab->GetContents();
  active_contents->UpdateTitleForEntry(
      active_contents->GetController().GetActiveEntry(), u"New Title");

  mock_searchbox_page_.FlushForTesting();
}

TEST_F(ContextualSearchboxHandlerTestTabsTest,
       ActiveTabNavigationObserverUpdatesOnActiveTabChanged) {
  tabs::TabInterface* tab1 = AddTab(GURL("https://example.com/tab1"));
  tabs::TabInterface* tab2 = AddTab(GURL("https://example.com/tab2"));

  mock_searchbox_page_.receiver_.reset();
  handler_ = std::make_unique<FakeContextualSearchboxHandler>(
      mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
      mock_searchbox_page_.BindAndGetRemote(), profile(), web_contents(),
      std::make_unique<TestOmniboxClient>(), base::BindLambdaForTesting([&]() {
        return contextual_session_handle_.get();
      }));

  EXPECT_CALL(mock_searchbox_page_, OnTabStripChanged).Times(0);
  content::WebContentsTester::For(tab1->GetContents())
      ->NavigateAndCommit(GURL("https://example.com/tab1_navigated"));
  mock_searchbox_page_.FlushForTesting();

  EXPECT_CALL(mock_searchbox_page_, OnTabStripChanged).Times(1);
  content::WebContentsTester::For(tab2->GetContents())
      ->NavigateAndCommit(GURL("https://example.com/tab2_navigated"));
  mock_searchbox_page_.FlushForTesting();

  ON_CALL(*tab_list_, GetActiveTab()).WillByDefault(testing::Return(tab1));
  EXPECT_CALL(mock_searchbox_page_, OnTabStripChanged).Times(1);
  handler().OnActiveTabChanged(*tab_list(), tab1);
  mock_searchbox_page_.FlushForTesting();

  EXPECT_CALL(mock_searchbox_page_, OnTabStripChanged).Times(1);
  content::WebContentsTester::For(tab1->GetContents())
      ->NavigateAndCommit(GURL("https://example.com/tab1_navigated_again"));
  mock_searchbox_page_.FlushForTesting();

  EXPECT_CALL(mock_searchbox_page_, OnTabStripChanged).Times(0);
  content::WebContentsTester::For(tab2->GetContents())
      ->NavigateAndCommit(GURL("https://example.com/tab2_navigated_again"));
  mock_searchbox_page_.FlushForTesting();
}

// TODO(b:466469292): Figure out how to null-ify the session handle so we can
//   test the handler behaves correctly in that case.
TEST_F(ContextualSearchboxHandlerTestTabsTest,
       DISABLED_TabStripModelObserverIsNotAddedWithNullSession) {
  // Create a handler with a null session handle.
  // Use a new MockSearchboxPage for the new handler.
  testing::NiceMock<MockSearchboxPage> local_mock_searchbox_page;
  auto handler_with_null_session =
      std::make_unique<FakeContextualSearchboxHandler>(
          mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
          local_mock_searchbox_page.BindAndGetRemote(), profile(),
          web_contents(), std::make_unique<TestOmniboxClient>(),
          base::BindLambdaForTesting(
              []() -> contextual_search::ContextualSearchSessionHandle* {
                return nullptr;
              }));

  // The observer should not be added, so OnTabStripChanged should not be
  // called.
  EXPECT_CALL(local_mock_searchbox_page, OnTabStripChanged).Times(0);
  handler_with_null_session->OnTabAdded(*tab_list(), nullptr, 0);
  local_mock_searchbox_page.FlushForTesting();
}

TEST_F(ContextualSearchboxHandlerTestTabsTest,
       TabWithDuplicateTitleClickedMetric) {
  // Add tabs with duplicate titles.
  tabs::TabInterface* tab_a1 = AddTab(GURL("https://a1.com"));
  content::WebContentsTester::For(tab_a1->GetContents())->SetTitle(u"Title A");
  tabs::TabInterface* tab_b1 = AddTab(GURL("https://b1.com"));
  content::WebContentsTester::For(tab_b1->GetContents())->SetTitle(u"Title B");
  tabs::TabInterface* tab_a2 = AddTab(GURL("https://a2.com"));
  content::WebContentsTester::For(tab_a2->GetContents())->SetTitle(u"Title A");

  // Mock tab upload flow.
  MockTabContextualizationController* controller_a1 =
      static_cast<MockTabContextualizationController*>(
          lens::TabContextualizationController::From(tab_a1));
  EXPECT_CALL(*controller_a1, GetPageContext(testing::_))
      .WillOnce([](lens::TabContextualizationController::GetPageContextCallback
                       callback) {
        std::move(callback).Run(std::make_unique<lens::ContextualInputData>());
      });

  MockTabContextualizationController* controller_b1 =
      static_cast<MockTabContextualizationController*>(
          lens::TabContextualizationController::From(tab_b1));
  EXPECT_CALL(*controller_b1, GetPageContext(testing::_))
      .WillOnce([](lens::TabContextualizationController::GetPageContextCallback
                       callback) {
        std::move(callback).Run(std::make_unique<lens::ContextualInputData>());
      });
  EXPECT_CALL(query_controller(),
              StartFileUploadFlow(testing::_, testing::NotNull(), testing::_))
      .Times(2);
  EXPECT_CALL(mock_searchbox_page_, OnInputStateChanged).Times(2);

  auto* metrics_recorder_ptr = GetMetricsRecorderPtr();
  ASSERT_THAT(metrics_recorder_ptr, testing::NotNull());
  EXPECT_CALL(*metrics_recorder_ptr, NotifySessionStateChanged(testing::_))
      .WillRepeatedly(testing::Invoke(
          metrics_recorder_ptr,
          &MockContextualSearchMetricsRecorder::NotifySessionStateChangedBase));

  // Click on a tab with a duplicate title.
  base::test::TestFuture<base::expected<
      base::UnguessableToken, contextual_search::ContextUploadErrorType>>
      future1;
  handler().NotifySessionStarted();
  handler().AddTabContext(tab_a1->GetHandle().raw_value(), false,
                          searchbox::mojom::TabAttachmentSource::kContextMenu,
                          future1.GetCallback());
  ASSERT_TRUE(future1.Wait());
  EXPECT_TRUE(future1.Get().has_value());

  // Click on a tab with a unique title.
  base::test::TestFuture<base::expected<
      base::UnguessableToken, contextual_search::ContextUploadErrorType>>
      future2;
  handler().AddTabContext(tab_b1->GetHandle().raw_value(), false,
                          searchbox::mojom::TabAttachmentSource::kContextMenu,
                          future2.GetCallback());
  ASSERT_TRUE(future2.Wait());

  // End the session to log the metrics.
  handler().NotifySessionStateChanged(SessionState::kSessionAbandoned);
  histogram_tester().ExpectUniqueSample(
      "ContextualSearch.TabWithDuplicateTitleClicked.V2.NewTabPage", 1, 1);
  histogram_tester().ExpectUniqueSample(
      "ContextualSearch.TabContextAdded.V2.NewTabPage", 2, 1);
}

TEST_F(ContextualSearchboxHandlerTestTabsTest,
       TabWithDuplicateTitleClickedMetric_NoDuplicates) {
  // Add tabs with unique titles.
  tabs::TabInterface* tab_a1 = AddTab(GURL("https://a1.com"));
  content::WebContentsTester::For(tab_a1->GetContents())->SetTitle(u"Title A");
  tabs::TabInterface* tab_b1 = AddTab(GURL("https://b1.com"));
  content::WebContentsTester::For(tab_b1->GetContents())->SetTitle(u"Title B");

  // Mock the call to GetPageContext.
  MockTabContextualizationController* controller_a1 =
      static_cast<MockTabContextualizationController*>(
          lens::TabContextualizationController::From(tab_a1));
  EXPECT_CALL(*controller_a1, GetPageContext(testing::_))
      .WillOnce([](lens::TabContextualizationController::GetPageContextCallback
                       callback) {
        std::move(callback).Run(std::make_unique<lens::ContextualInputData>());
      });

  EXPECT_CALL(query_controller(),
              StartFileUploadFlow(testing::_, testing::NotNull(), testing::_))
      .Times(1);
  EXPECT_CALL(mock_searchbox_page_, OnInputStateChanged).Times(1);

  auto* metrics_recorder_ptr = GetMetricsRecorderPtr();
  ASSERT_THAT(metrics_recorder_ptr, testing::NotNull());
  EXPECT_CALL(*metrics_recorder_ptr, NotifySessionStateChanged(testing::_))
      .WillRepeatedly(testing::Invoke(
          metrics_recorder_ptr,
          &MockContextualSearchMetricsRecorder::NotifySessionStateChangedBase));

  // Click on a tab with a unique title.
  base::test::TestFuture<base::expected<
      base::UnguessableToken, contextual_search::ContextUploadErrorType>>
      future;
  handler().NotifySessionStarted();
  handler().AddTabContext(tab_a1->GetHandle().raw_value(), false,
                          searchbox::mojom::TabAttachmentSource::kContextMenu,
                          future.GetCallback());
  ASSERT_TRUE(future.Wait());
  EXPECT_TRUE(future.Get().has_value());

  // End the session to log the metrics.
  EXPECT_CALL(*GetMetricsRecorderPtr(),
              NotifySessionStateChanged(SessionState::kSessionAbandoned))
      .WillOnce([this](SessionState session_state) {
        GetMetricsRecorderPtr()->NotifySessionStateChangedBase(session_state);
      });
  handler().NotifySessionStateChanged(SessionState::kSessionAbandoned);
  histogram_tester().ExpectUniqueSample(
      "ContextualSearch.TabWithDuplicateTitleClicked.V2.NewTabPage", 0, 1);
  histogram_tester().ExpectUniqueSample(
      "ContextualSearch.TabContextAdded.V2.NewTabPage", 1, 1);
}

TEST_F(ContextualSearchboxHandlerTestTabsTest, TabContextRecencyRankingMetric) {
  // Add tabs with unique titles.
  tabs::TabInterface* tab_a1 = AddTab(GURL("https://a1.com"));
  content::WebContentsTester::For(tab_a1->GetContents())->SetTitle(u"Title A");
  AddTab(GURL("https://b1.com"));
  content::WebContentsTester::For(all_tabs_.back()->GetContents())
      ->SetTitle(u"Title B");

  // Mock the call to GetPageContext.
  MockTabContextualizationController* controller_a1 =
      static_cast<MockTabContextualizationController*>(
          lens::TabContextualizationController::From(tab_a1));
  EXPECT_CALL(*controller_a1, GetPageContext(testing::_))
      .WillOnce([](lens::TabContextualizationController::GetPageContextCallback
                       callback) {
        std::move(callback).Run(std::make_unique<lens::ContextualInputData>());
      });

  EXPECT_CALL(query_controller(),
              StartFileUploadFlow(testing::_, testing::NotNull(), testing::_))
      .Times(1);
  EXPECT_CALL(mock_searchbox_page_, OnInputStateChanged).Times(1);

  // Click on the first tab.
  base::test::TestFuture<base::expected<
      base::UnguessableToken, contextual_search::ContextUploadErrorType>>
      future;
  handler().AddTabContext(tab_a1->GetHandle().raw_value(), false,
                          searchbox::mojom::TabAttachmentSource::kContextMenu,
                          future.GetCallback());
  ASSERT_TRUE(future.Wait());
  histogram_tester().ExpectUniqueSample(
      "ContextualSearch.AddedTabContextRecencyRanking.NewTabPage", 1, 1);
}

TEST_F(ContextualSearchboxHandlerTestTabsTest, GetRecentTabs) {
  base::FieldTrialParams params;
  params[ntp_composebox::kContextMenuMaxTabSuggestions.name] = "2";
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      ntp_composebox::kNtpComposebox, params);

  // Add only 1 valid tab, and ensure it is the only one returned.
  auto* example_tab = AddTab(GURL("https://www.example.com"));
  AddTab(GURL("about:blank"));
  AddTab(GURL("chrome://webui-is-ignored"));

  {
    // Add only 1 valid tab, and ensure it is the only one returned.
    base::test::TestFuture<std::vector<searchbox::mojom::TabInfoPtr>> future;
    handler().GetRecentTabs(future.GetCallback());
    auto tabs = future.Take();
    ASSERT_EQ(tabs.size(), 1u);
    EXPECT_EQ(tabs[0]->tab_id, example_tab->GetHandle().raw_value());
  }

  auto* contextual_tasks_tab =
      AddTab(GURL(chrome::kChromeUIContextualTasksURL));

  // Case A: Test when the contextual tasks tab is the ACTIVE tab.
  ON_CALL(*tab_list(), GetActiveTab())
      .WillByDefault(testing::Return(contextual_tasks_tab));

  {
    // Verify that the active contextual tasks tab is successfully filtered out,
    // and only the regular example tab is returned.
    base::test::TestFuture<std::vector<searchbox::mojom::TabInfoPtr>> future;
    handler().GetRecentTabs(future.GetCallback());
    auto tabs = future.Take();
    ASSERT_EQ(tabs.size(), 1u);
    EXPECT_EQ(tabs[0]->tab_id, example_tab->GetHandle().raw_value());
  }

  // Case B: Test when the contextual tasks tab is an INACTIVE tab.
  ON_CALL(*tab_list(), GetActiveTab())
      .WillByDefault(testing::Return(example_tab));

  {
    // Verify that even when the contextual tasks tab is inactive,
    // it is still correctly filtered out.
    base::test::TestFuture<std::vector<searchbox::mojom::TabInfoPtr>> future;
    handler().GetRecentTabs(future.GetCallback());
    auto tabs = future.Take();
    ASSERT_EQ(tabs.size(), 1u);
    EXPECT_EQ(tabs[0]->tab_id, example_tab->GetHandle().raw_value());
  }

  AddTab(GURL("https://www.google.com"));
  auto* youtube_tab = AddTab(GURL("https://www.youtube.com"));
  auto* gmail_tab = AddTab(GURL("https://www.gmail.com"));

  {
    // Add more tabs, and ensure no more than the max allowed tabs are returned.
    base::test::TestFuture<std::vector<searchbox::mojom::TabInfoPtr>> future;
    handler().GetRecentTabs(future.GetCallback());
    auto tabs = future.Take();
    ASSERT_EQ(tabs.size(), 2u);
    EXPECT_EQ(tabs[0]->tab_id, gmail_tab->GetHandle().raw_value());
    EXPECT_TRUE(tabs[0]->recent_tab);
    EXPECT_EQ(tabs[1]->tab_id, youtube_tab->GetHandle().raw_value());
    EXPECT_FALSE(tabs[1]->recent_tab);
  }

  content::WebContentsTester::For(example_tab->GetContents())
      ->SetLastActiveTimeTicks(IncrementTimeTicksAndGet());
  ON_CALL(*tab_list(), GetActiveTab())
      .WillByDefault(testing::Return(example_tab));

  {
    // Activate an older tab, and ensure it is returned first.
    base::test::TestFuture<std::vector<searchbox::mojom::TabInfoPtr>> future;
    handler().GetRecentTabs(future.GetCallback());
    auto tabs = future.Take();
    EXPECT_EQ(tabs[0]->tab_id, example_tab->GetHandle().raw_value());
    EXPECT_TRUE(tabs[0]->recent_tab);
    EXPECT_EQ(tabs[1]->tab_id, gmail_tab->GetHandle().raw_value());
    EXPECT_FALSE(tabs[1]->recent_tab);
  }
}

TEST_F(ContextualSearchboxHandlerTestTabsTest,
       GetRecentTabs_FiltersAiModeTabs) {
  auto* regular_search_tab =
      AddTab(GURL("https://www.google.com/search?q=test"));
  auto* aim_search_tab =
      AddTab(GURL("https://www.google.com/search?q=test&udm=50"));
  AddTab(GURL("https://www.google.com/?udm=50"));
  AddTab(GURL("https://www.google.com/search?udm=50"));

  // Verify that when an AI Mode search tab is active, it is filtered out and
  // only the regular Google search tab is returned.
  ON_CALL(*tab_list(), GetActiveTab())
      .WillByDefault(testing::Return(aim_search_tab));
  {
    base::test::TestFuture<std::vector<searchbox::mojom::TabInfoPtr>> future;
    handler().GetRecentTabs(future.GetCallback());
    auto tabs = future.Take();
    ASSERT_EQ(tabs.size(), 1u);
    EXPECT_EQ(tabs[0]->tab_id, regular_search_tab->GetHandle().raw_value());
  }

  // Verify that when AI Mode tabs are inactive, they remain filtered out.
  ON_CALL(*tab_list(), GetActiveTab())
      .WillByDefault(testing::Return(regular_search_tab));
  {
    base::test::TestFuture<std::vector<searchbox::mojom::TabInfoPtr>> future;
    handler().GetRecentTabs(future.GetCallback());
    auto tabs = future.Take();
    ASSERT_EQ(tabs.size(), 1u);
    EXPECT_EQ(tabs[0]->tab_id, regular_search_tab->GetHandle().raw_value());
  }
}

TEST_F(ContextualSearchboxHandlerTestTabsTest,
       GetRecentTabInfos_AlwaysIncludesAttachedAiModeTabs) {
  auto* regular_tab = AddTab(GURL("https://www.example.com"));
  auto* attached_aim_search_tab =
      AddTab(GURL("https://www.google.com/search?q=test&udm=50"));
  auto* attached_aim_zero_state_tab =
      AddTab(GURL("https://www.google.com/?udm=50"));
  auto* unattached_aim_search_tab =
      AddTab(GURL("https://www.google.com/search?q=other&udm=50"));

  base::flat_set<SessionID> always_include_tab_ids;
  for (tabs::TabInterface* tab :
       {attached_aim_search_tab, attached_aim_zero_state_tab}) {
    sessions::SessionTabHelper::CreateForWebContents(tab->GetContents(),
                                                     base::NullCallback());
    always_include_tab_ids.insert(
        sessions::SessionTabHelper::IdForTab(tab->GetContents()));
  }

  // AI Mode tabs that are already attached stay listed so that they can be
  // deselected, while an unattached AI Mode tab is still filtered out.
  std::vector<int32_t> tab_ids;
  for (const auto& tab : ContextualSearchboxHandler::GetRecentTabInfos(
           browser_window_interface(), /*max_tab_suggestions=*/std::nullopt,
           always_include_tab_ids)) {
    tab_ids.push_back(tab->tab_id);
  }
  EXPECT_THAT(tab_ids,
              testing::UnorderedElementsAre(
                  regular_tab->GetHandle().raw_value(),
                  attached_aim_search_tab->GetHandle().raw_value(),
                  attached_aim_zero_state_tab->GetHandle().raw_value()));
  EXPECT_THAT(tab_ids,
              testing::Not(testing::Contains(
                  unattached_aim_search_tab->GetHandle().raw_value())));
}

TEST_F(ContextualSearchboxHandlerTestTabsTest,
       GetRecentTabInfos_FiltersUiServiceAiUrls) {
  contextual_tasks::ContextualTasksUiServiceFactory::GetInstance()
      ->SetTestingFactory(
          profile(), base::BindRepeating([](content::BrowserContext* context)
                                             -> std::unique_ptr<KeyedService> {
            return std::make_unique<FakeContextualTasksUiService>(
                Profile::FromBrowserContext(context));
          }));
  ASSERT_TRUE(
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          profile()));

  auto* regular_tab = AddTab(GURL("https://www.example.com"));
  auto* attached_ai_tab = AddTab(GURL("https://g.ai/attached"));
  auto* unattached_ai_tab = AddTab(GURL("https://g.ai/unattached"));

  sessions::SessionTabHelper::CreateForWebContents(
      attached_ai_tab->GetContents(), base::NullCallback());
  const base::flat_set<SessionID> always_include_tab_ids = {
      sessions::SessionTabHelper::IdForTab(attached_ai_tab->GetContents())};

  // AI Mode pages that only the UI service knows about (e.g. g.ai) cannot be
  // picked either, but one that is already attached stays listed so that it
  // can be deselected.
  std::vector<int32_t> tab_ids;
  for (const auto& tab : ContextualSearchboxHandler::GetRecentTabInfos(
           browser_window_interface(), /*max_tab_suggestions=*/std::nullopt,
           always_include_tab_ids)) {
    tab_ids.push_back(tab->tab_id);
  }
  EXPECT_THAT(tab_ids, testing::UnorderedElementsAre(
                           regular_tab->GetHandle().raw_value(),
                           attached_ai_tab->GetHandle().raw_value()));
  EXPECT_THAT(tab_ids, testing::Not(testing::Contains(
                           unattached_ai_tab->GetHandle().raw_value())));
}

TEST_F(ContextualSearchboxHandlerTestTabsTest,
       GetRecentTabs_ActiveTabPrioritizedOverNewerBackgroundTab) {
  auto* active_tab = AddTab(GURL("https://www.example.com"));
  // Simulate opening a duplicate URL tab in the background (e.g., via
  // Ctrl+clicking a link), which initializes `LastActiveTimeTicks` on the new
  // background WebContents to a newer timestamp while `active_tab` remains the
  // active tab in the tab strip.
  auto* background_tab = AddTab(GURL("https://www.example.com"));
  ON_CALL(*tab_list(), GetActiveTab())
      .WillByDefault(testing::Return(active_tab));

  base::test::TestFuture<std::vector<searchbox::mojom::TabInfoPtr>> future;
  handler().GetRecentTabs(future.GetCallback());
  auto tabs = future.Take();

  ASSERT_EQ(tabs.size(), 2u);
  EXPECT_EQ(tabs[0]->tab_id, active_tab->GetHandle().raw_value());
  EXPECT_TRUE(tabs[0]->show_in_current_tab_chip);
  EXPECT_TRUE(tabs[0]->recent_tab);
  EXPECT_EQ(tabs[1]->tab_id, background_tab->GetHandle().raw_value());
  EXPECT_FALSE(tabs[1]->show_in_current_tab_chip);
  EXPECT_FALSE(tabs[1]->recent_tab);
}

TEST_F(ContextualSearchboxHandlerTestTabsTest,
       GetRecentTabs_IncludesUnloadedTab) {
  auto* loaded_tab = AddTab(GURL("https://www.google.com"));
  auto unloaded_mock_tab = std::make_unique<tabs::MockTabInterface>();
  tabs::TabInterface* unloaded_tab = unloaded_mock_tab.get();

  ui::UnownedUserDataHost unloaded_user_data_host;
  ON_CALL(*unloaded_mock_tab, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(unloaded_user_data_host));
  ON_CALL(testing::Const(*unloaded_mock_tab), GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(unloaded_user_data_host));
  ON_CALL(*unloaded_mock_tab, GetTabFeatures())
      .WillByDefault(testing::Return(nullptr));
  ON_CALL(testing::Const(*unloaded_mock_tab), GetTabFeatures())
      .WillByDefault(testing::Return(nullptr));
  ON_CALL(*unloaded_mock_tab, GetContents)
      .WillByDefault(testing::Return(nullptr));
  ON_CALL(*unloaded_mock_tab, GetURL)
      .WillByDefault(testing::Return(GURL("https://www.unloaded.com")));
  ON_CALL(*unloaded_mock_tab, GetTitle)
      .WillByDefault(testing::Return(u"Unloaded Tab"));
  ON_CALL(*unloaded_mock_tab, GetLastActiveTime)
      .WillByDefault(testing::Return(base::Time::Now() - base::Days(10)));
  ON_CALL(*unloaded_mock_tab, GetTabHandle).WillByDefault(testing::Return(999));

  all_tabs_.push_back(unloaded_tab);
  ON_CALL(*tab_list(), GetAllTabs())
      .WillByDefault(testing::Return(
          base::ToVector(all_tabs_, &raw_ptr<tabs::TabInterface>::get)));

  base::test::TestFuture<std::vector<searchbox::mojom::TabInfoPtr>> future;
  handler().GetRecentTabs(future.GetCallback());
  auto tabs = future.Take();

  ASSERT_EQ(tabs.size(), 2u);
  EXPECT_EQ(tabs[0]->tab_id, loaded_tab->GetHandle().raw_value());
  EXPECT_EQ(tabs[1]->tab_id, unloaded_tab->GetHandle().raw_value());
  EXPECT_EQ(tabs[1]->url, GURL("https://www.unloaded.com"));
  EXPECT_EQ(tabs[1]->title, "Unloaded Tab");

  all_tabs_.pop_back();
}

TEST_F(ContextualSearchboxHandlerTestTabsTest,
       GetRecentTabs_SetsIsLoadingForLoadingTabs) {
  auto* loading_tab = AddTab(GURL("https://www.google.com"));
  auto* loaded_tab = AddTab(GURL("https://www.youtube.com"));
  // A started, uncommitted navigation leaves the tab loading.
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://www.google.com/search"), loading_tab->GetContents());
  navigation->Start();

  base::test::TestFuture<std::vector<searchbox::mojom::TabInfoPtr>> future;
  handler().GetRecentTabs(future.GetCallback());
  auto tabs = future.Take();

  // Tabs are ordered most recently active first.
  ASSERT_EQ(tabs.size(), 2u);
  EXPECT_EQ(tabs[0]->tab_id, loaded_tab->GetHandle().raw_value());
  EXPECT_FALSE(tabs[0]->is_loading);
  EXPECT_EQ(tabs[1]->tab_id, loading_tab->GetHandle().raw_value());
  EXPECT_TRUE(tabs[1]->is_loading);
}

TEST_F(ContextualSearchboxHandlerTestTabsTest,
       GetRecentTabs_NotifiesPageWhenLoadingTabStops) {
  auto* loading_tab = AddTab(GURL("https://www.google.com"));
  // Keep `loading_tab` inactive so the active-tab navigation observer does not
  // also notify the page when the navigation commits.
  AddTab(GURL("https://www.youtube.com"));
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://www.google.com/search"), loading_tab->GetContents());
  navigation->Start();

  base::test::TestFuture<std::vector<searchbox::mojom::TabInfoPtr>> future;
  handler().GetRecentTabs(future.GetCallback());
  auto tabs = future.Take();
  ASSERT_EQ(tabs.size(), 2u);
  ASSERT_TRUE(tabs[1]->is_loading);

  // The tab finishing its load prompts the page to refresh its tab list.
  EXPECT_CALL(mock_searchbox_page_, OnTabStripChanged).Times(1);
  navigation->Commit();
  mock_searchbox_page_.FlushForTesting();
}

TEST_F(ContextualSearchboxHandlerTestTabsTest,
       AddTabContext_NotifiesPageWhenReloadStartsAndStops) {
  auto* stale_tab = AddTab(GURL("https://www.google.com"));
  // Keep `stale_tab` inactive so the active-tab navigation observer does not
  // also notify the page when the navigation commits.
  AddTab(GURL("https://www.youtube.com"));
  const int stale_tab_id = stale_tab->GetHandle().raw_value();

  std::unique_ptr<content::NavigationSimulator> reload_navigation;
  lens::TabContextualizationController::GetPageContextCallback
      pending_page_context_callback;
  MockTabContextualizationController* tab_contextualization_controller =
      static_cast<MockTabContextualizationController*>(
          lens::TabContextualizationController::From(stale_tab));
  EXPECT_CALL(*tab_contextualization_controller, GetPageContext(testing::_))
      .WillOnce([&reload_navigation, &pending_page_context_callback, stale_tab](
                    lens::TabContextualizationController::GetPageContextCallback
                        callback) {
        // Simulate `GetPageContext()` starting an in-place reload of the tab.
        reload_navigation =
            content::NavigationSimulator::CreateBrowserInitiated(
                GURL("https://www.google.com"), stale_tab->GetContents());
        reload_navigation->Start();
        pending_page_context_callback = std::move(callback);
      });

  // `OnTabStripChanged()` should be called immediately when `GetPageContext()`
  // transitions the tab into a loading state.
  EXPECT_CALL(mock_searchbox_page_, OnTabStripChanged).Times(1);
  EXPECT_CALL(mock_searchbox_page_, OnInputStateChanged).Times(1);
  base::test::TestFuture<base::expected<
      base::UnguessableToken, contextual_search::ContextUploadErrorType>>
      future;
  handler().AddTabContext(stale_tab_id, /*delay_upload=*/false,
                          searchbox::mojom::TabAttachmentSource::kContextMenu,
                          future.GetCallback());
  mock_searchbox_page_.FlushForTesting();
  ASSERT_TRUE(future.Get().has_value());
  testing::Mock::VerifyAndClearExpectations(&mock_searchbox_page_);

  // When the reload finishes (`DidStopLoading()`), `TabLoadStopObserver` must
  // notify the page again so the loading spinner clears, and the pending page
  // context callback proceeds to upload the extracted context.
  EXPECT_CALL(mock_searchbox_page_, OnTabStripChanged).Times(1);
  EXPECT_CALL(
      query_controller(),
      StartFileUploadFlow(future.Get().value(), testing::NotNull(), testing::_))
      .Times(1);
  reload_navigation->Commit();
  std::move(pending_page_context_callback)
      .Run(std::make_unique<lens::ContextualInputData>());
  mock_searchbox_page_.FlushForTesting();
}

TEST_F(ContextualSearchboxHandlerTestTabsTest,
       AddTabContext_AlreadyLoadingTabDoesNotNotifyOnStart) {
  auto* loading_tab = AddTab(GURL("https://www.google.com"));
  AddTab(GURL("https://www.youtube.com"));
  const int loading_tab_id = loading_tab->GetHandle().raw_value();

  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://www.google.com/search"), loading_tab->GetContents());
  navigation->Start();

  MockTabContextualizationController* tab_contextualization_controller =
      static_cast<MockTabContextualizationController*>(
          lens::TabContextualizationController::From(loading_tab));
  EXPECT_CALL(*tab_contextualization_controller, GetPageContext(testing::_))
      .Times(1);

  // Because the tab was already loading before `GetPageContext()` was called,
  // `OnTabStripChanged()` should not fire on start.
  EXPECT_CALL(mock_searchbox_page_, OnTabStripChanged).Times(0);
  EXPECT_CALL(mock_searchbox_page_, OnInputStateChanged).Times(1);
  base::test::TestFuture<base::expected<
      base::UnguessableToken, contextual_search::ContextUploadErrorType>>
      future;
  handler().AddTabContext(loading_tab_id, /*delay_upload=*/false,
                          searchbox::mojom::TabAttachmentSource::kContextMenu,
                          future.GetCallback());
  mock_searchbox_page_.FlushForTesting();
  ASSERT_TRUE(future.Get().has_value());
}

TEST_F(ContextualSearchboxHandlerTestTabsTest, GetRecentTabs_UsesServerLimit) {
  base::FieldTrialParams params;
  params[ntp_composebox::kContextMenuMaxTabSuggestions.name] = "2";
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      ntp_composebox::kNtpComposebox, params);

  // Add 5 valid tabs.
  AddTab(GURL("https://www.google.com"));
  AddTab(GURL("https://www.youtube.com"));
  AddTab(GURL("https://www.gmail.com"));
  auto* example_tab = AddTab(GURL("https://www.example.com"));
  auto* chromium_tab = AddTab(GURL("https://www.chromium.org"));

  // Initially, it should use the feature param limit.
  base::test::TestFuture<std::vector<searchbox::mojom::TabInfoPtr>> future1;
  handler().GetRecentTabs(future1.GetCallback());
  auto tabs = future1.Take();
  ASSERT_EQ(tabs.size(), 2u);
  EXPECT_EQ(tabs[0]->tab_id, chromium_tab->GetHandle().raw_value());
  EXPECT_EQ(tabs[1]->tab_id, example_tab->GetHandle().raw_value());

  // Now set a server-side limit of 1.
  omnibox::InputState state;
  state.max_inputs_by_type[omnibox::InputType::INPUT_TYPE_BROWSER_TAB] = 1;
  handler().input_state_model()->set_state_for_testing(state);

  base::test::TestFuture<std::vector<searchbox::mojom::TabInfoPtr>> future2;
  handler().GetRecentTabs(future2.GetCallback());
  tabs = future2.Take();
  ASSERT_EQ(tabs.size(), 1u);
  EXPECT_EQ(tabs[0]->tab_id, chromium_tab->GetHandle().raw_value());

  // Fallback to feature param limit if not in map.
  state.max_inputs_by_type.erase(omnibox::InputType::INPUT_TYPE_BROWSER_TAB);
  handler().input_state_model()->set_state_for_testing(state);

  base::test::TestFuture<std::vector<searchbox::mojom::TabInfoPtr>> future3;
  handler().GetRecentTabs(future3.GetCallback());
  tabs = future3.Take();
  ASSERT_EQ(tabs.size(), 2u);
  EXPECT_EQ(tabs[0]->tab_id, chromium_tab->GetHandle().raw_value());
  EXPECT_EQ(tabs[1]->tab_id, example_tab->GetHandle().raw_value());
}

class ContextualSearchboxHandlerSignedInTestTabsTest
    : public ContextualSearchboxHandlerTestTabsTest {};

TEST_F(ContextualSearchboxHandlerSignedInTestTabsTest,
       GetRecentTabs_SetsShowInRecentTabChip) {
  // Disable modules so that NTP does not try to initialize modules as
  // test set up does not support this flow.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(/*enabled_features=*/{},
                                /*disabled_features=*/{
                                    ntp_features::kNtpCalendarModule,
                                    ntp_features::kNtpOutlookCalendarModule,
                                    ntp_features::kNtpDriveModule,
                                });
  // Add a regular tab, a google search tab, and another regular tab.
  auto* example_tab = AddTab(GURL("https://www.example.com"));
  auto* search_tab = AddTab(GURL("https://www.google.com/search?q=test"));
  auto* chromium_tab = AddTab(GURL("https://www.chromium.org"));

  // Navigate to NTP
  AddTab(GURL("chrome://newtab"));

  // Get the recent tabs.
  base::test::TestFuture<std::vector<searchbox::mojom::TabInfoPtr>> future;
  handler().GetRecentTabs(future.GetCallback());
  auto tabs = future.Take();

  // Expect all three non chrome WebUI tabs to be returned.
  ASSERT_EQ(tabs.size(), 3u);
  EXPECT_EQ(tabs[0]->tab_id, chromium_tab->GetHandle().raw_value());
  EXPECT_FALSE(tabs[0]->show_in_current_tab_chip);
  EXPECT_TRUE(tabs[0]->show_in_previous_tab_chip);
  EXPECT_EQ(tabs[1]->tab_id, search_tab->GetHandle().raw_value());
  EXPECT_FALSE(tabs[1]->show_in_previous_tab_chip);
  EXPECT_EQ(tabs[2]->tab_id, example_tab->GetHandle().raw_value());
  EXPECT_TRUE(tabs[2]->show_in_previous_tab_chip);
}

TEST_F(ContextualSearchboxHandlerTestTabsTest, DuplicateTabsShownMetric) {
  // Add tabs with duplicate titles.
  AddTab(GURL("https://a1.com"));
  content::WebContentsTester::For(all_tabs_[0]->GetContents())
      ->SetTitle(u"Title A");
  AddTab(GURL("https://b1.com"));
  content::WebContentsTester::For(all_tabs_[1]->GetContents())
      ->SetTitle(u"Title B");
  AddTab(GURL("https://a2.com"));
  content::WebContentsTester::For(all_tabs_[2]->GetContents())
      ->SetTitle(u"Title A");
  AddTab(GURL("https://c1.com"));
  content::WebContentsTester::For(all_tabs_[3]->GetContents())
      ->SetTitle(u"Title C");
  AddTab(GURL("https://a3.com"));
  content::WebContentsTester::For(all_tabs_[4]->GetContents())
      ->SetTitle(u"Title A");
  AddTab(GURL("https://b2.com"));
  content::WebContentsTester::For(all_tabs_[5]->GetContents())
      ->SetTitle(u"Title B");
  AddTab(GURL("https://b3.com"));
  content::WebContentsTester::For(all_tabs_[6]->GetContents())
      ->SetTitle(u"Title B");

  base::test::TestFuture<std::vector<searchbox::mojom::TabInfoPtr>>
      tab_info_future;
  handler().GetRecentTabs(tab_info_future.GetCallback());
  EXPECT_TRUE(tab_info_future.Wait());

  // Even though there are more duplicates above, only three tabs are kept
  // by `GetRecentTabs` with the default configuration, so there can only
  // be one title with more than one instance in the list.
  histogram_tester().ExpectUniqueSample(
      "ContextualSearch.DuplicateTabTitlesShownCount.NewTabPage", 1, 1);
}

TEST_F(ContextualSearchboxHandlerTestTabsTest, ActiveTabsCountMetric) {
  AddTab(GURL("https://a1.com"));
  AddTab(GURL("https://b1.com"));
  AddTab(GURL("https://a2.com"));

  base::test::TestFuture<std::vector<searchbox::mojom::TabInfoPtr>>
      tab_info_future;
  handler().GetRecentTabs(tab_info_future.GetCallback());
  EXPECT_TRUE(tab_info_future.Wait());

  histogram_tester().ExpectUniqueSample(
      "ContextualSearch.ActiveTabsCountOnContextMenuOpen.NewTabPage", 3, 1);
}

TEST_F(ContextualSearchboxHandlerTestTabsTest, GetTabPreview_InvalidTab) {
  base::test::TestFuture<const std::optional<std::string>&> future;
  handler().GetTabPreview(12345, future.GetCallback());
  std::optional<std::string> preview = future.Get();
  ASSERT_FALSE(preview.has_value());
}

TEST_F(ContextualSearchboxHandlerTestTabsTest, GetTabPreview_CaptureFails) {
  tabs::TabInterface* tab = AddTab(GURL("https://a1.com"));

  MockTabContextualizationController* controller =
      static_cast<MockTabContextualizationController*>(
          lens::TabContextualizationController::From(tab));
  EXPECT_CALL(*controller, CaptureScreenshot(testing::_, testing::_))
      .WillOnce(
          [](std::optional<lens::ImageEncodingOptions> image_options,
             lens::TabContextualizationController::CaptureScreenshotCallback
                 callback) { std::move(callback).Run(SkBitmap()); });

  base::test::TestFuture<const std::optional<std::string>&> future;
  handler().GetTabPreview(tab->GetHandle().raw_value(), future.GetCallback());
  std::optional<std::string> preview = future.Get();
  ASSERT_FALSE(preview.has_value());
}

TEST_F(ContextualSearchboxHandlerTestTabsTest, GetTabPreview_Success) {
  tabs::TabInterface* tab = AddTab(GURL("https://a1.com"));

  SkBitmap bitmap;
  bitmap.allocN32Pixels(1, 1);
  bitmap.eraseColor(SK_ColorRED);

  MockTabContextualizationController* controller =
      static_cast<MockTabContextualizationController*>(
          lens::TabContextualizationController::From(tab));
  EXPECT_CALL(*controller, CaptureScreenshot(testing::_, testing::_))
      .WillOnce(
          [&bitmap](
              std::optional<lens::ImageEncodingOptions> image_options,
              lens::TabContextualizationController::CaptureScreenshotCallback
                  callback) { std::move(callback).Run(bitmap); });

  base::test::TestFuture<const std::optional<std::string>&> future;
  handler().GetTabPreview(tab->GetHandle().raw_value(), future.GetCallback());
  std::optional<std::string> preview = future.Get();
  ASSERT_TRUE(preview.has_value());
  EXPECT_EQ(preview.value(), webui::GetBitmapDataUrl(bitmap));
}

TEST_F(ContextualSearchboxHandlerTestTabsTest,
       GetTabPreview_CrossProfileRejected) {
  Profile* incognito_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  tabs::TabInterface* incognito_tab =
      AddTab(GURL("https://a1.com"), incognito_profile);

  MockTabContextualizationController* controller =
      static_cast<MockTabContextualizationController*>(
          lens::TabContextualizationController::From(incognito_tab));
  EXPECT_CALL(*controller, CaptureScreenshot(testing::_, testing::_)).Times(0);

  base::test::TestFuture<const std::optional<std::string>&> future;
  handler().GetTabPreview(incognito_tab->GetHandle().raw_value(),
                          future.GetCallback());
  EXPECT_FALSE(future.Get().has_value());
}

TEST_F(ContextualSearchboxHandlerTestTabsTest,
       AddTabContext_CrossProfileRejected) {
  Profile* incognito_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  tabs::TabInterface* incognito_tab =
      AddTab(GURL("https://a1.com"), incognito_profile);

  MockTabContextualizationController* controller =
      static_cast<MockTabContextualizationController*>(
          lens::TabContextualizationController::From(incognito_tab));
  EXPECT_CALL(*controller, GetPageContext(testing::_)).Times(0);

  base::test::TestFuture<base::expected<
      base::UnguessableToken, contextual_search::ContextUploadErrorType>>
      future;
  handler().AddTabContext(incognito_tab->GetHandle().raw_value(),
                          /*delay_upload=*/false,
                          searchbox::mojom::TabAttachmentSource::kContextMenu,
                          future.GetCallback());
  const base::expected<base::UnguessableToken,
                       contextual_search::ContextUploadErrorType>& result =
      future.Get();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(),
            contextual_search::ContextUploadErrorType::kBrowserProcessingError);
}

TEST_F(ContextualSearchboxHandlerTestTabsTest,
       WaitForTabFaviconLoad_CrossProfileRejected) {
  Profile* incognito_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  tabs::TabInterface* incognito_tab =
      AddTab(GURL("https://a1.com"), incognito_profile);

  base::test::TestFuture<const std::optional<GURL>&> future;
  handler().WaitForTabFaviconLoad(incognito_tab->GetHandle().raw_value(),
                                  future.GetCallback());
  // The tab has no favicon, so only a synchronous rejection completes the
  // future here; otherwise the helper waits for a favicon until it times out.
  ASSERT_TRUE(future.IsReady());
  EXPECT_FALSE(future.Get().has_value());
}

TEST_F(ContextualSearchboxHandlerTestTabsTest,
       ContinueAddTabContext_RejectsInvalidAndCrossProfileTabAndRemovesToken) {
  Profile* incognito_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  tabs::TabInterface* incognito_tab =
      AddTab(GURL("https://incognito.example.com"), incognito_profile);
  tabs::TabInterface* other_profile_tab =
      AddTab(GURL("https://other.example.com"), GetOrCreateOtherProfile());
  tabs::TabInterface* controllerless_tab =
      AddTab(GURL("https://controllerless.example.com"));
  controllerless_tab->GetTabFeatures()
      ->SetTabContextualizationControllerForTesting(nullptr);
  tabs::TabInterface* same_profile_tab =
      AddTab(GURL("https://same.example.com"));

  EXPECT_CALL(*static_cast<MockTabContextualizationController*>(
                  lens::TabContextualizationController::From(incognito_tab)),
              GetPageContext(testing::_))
      .Times(0);
  EXPECT_CALL(
      *static_cast<MockTabContextualizationController*>(
          lens::TabContextualizationController::From(other_profile_tab)),
      GetPageContext(testing::_))
      .Times(0);
  EXPECT_CALL(query_controller(), StartFileUploadFlow).Times(0);

  const base::UnguessableToken preserved_token =
      contextual_session_handle_->CreateContextToken();
  for (bool delay_upload : {false, true}) {
    for (int32_t tab_id :
         {incognito_tab->GetHandle().raw_value(),
          other_profile_tab->GetHandle().raw_value(),
          controllerless_tab->GetHandle().raw_value(), int32_t{999999}}) {
      const base::UnguessableToken token =
          contextual_session_handle_->CreateContextToken();
      ASSERT_EQ(handler().GetUploadedContextTokens().size(), 2u);

      base::test::TestFuture<base::expected<
          base::UnguessableToken, contextual_search::ContextUploadErrorType>>
          future;
      handler().ContinueAddTabContext(tab_id, delay_upload, token,
                                      future.GetCallback());
      ASSERT_FALSE(future.Get().has_value());
      EXPECT_EQ(
          future.Get().error(),
          contextual_search::ContextUploadErrorType::kBrowserProcessingError);
      EXPECT_THAT(handler().GetUploadedContextTokens(),
                  testing::ElementsAre(preserved_token));
      EXPECT_TRUE(handler().selected_tabs.empty());
    }
  }

  // Null session handle still fails closed without crashing during rollback.
  {
    testing::NiceMock<MockSearchboxPage> null_session_page;
    FakeContextualSearchboxHandler null_session_handler(
        mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
        null_session_page.BindAndGetRemote(), profile(), web_contents(),
        std::make_unique<TestOmniboxClient>(),
        base::BindLambdaForTesting(
            []() -> contextual_search::ContextualSearchSessionHandle* {
              return nullptr;
            }));
    base::test::TestFuture<base::expected<
        base::UnguessableToken, contextual_search::ContextUploadErrorType>>
        null_session_future;
    null_session_handler.ContinueAddTabContext(
        incognito_tab->GetHandle().raw_value(), /*delay_upload=*/false,
        base::UnguessableToken::Create(), null_session_future.GetCallback());
    ASSERT_FALSE(null_session_future.Get().has_value());
    EXPECT_EQ(
        null_session_future.Get().error(),
        contextual_search::ContextUploadErrorType::kBrowserProcessingError);
  }

  EXPECT_CALL(*static_cast<MockTabContextualizationController*>(
                  lens::TabContextualizationController::From(same_profile_tab)),
              GetPageContext(testing::_))
      .Times(1);
  const base::UnguessableToken valid_token =
      contextual_session_handle_->CreateContextToken();
  base::test::TestFuture<base::expected<
      base::UnguessableToken, contextual_search::ContextUploadErrorType>>
      same_future;
  handler().ContinueAddTabContext(same_profile_tab->GetHandle().raw_value(),
                                  /*delay_upload=*/false, valid_token,
                                  same_future.GetCallback());
  auto same_result = same_future.Take();
  ASSERT_TRUE(same_result.has_value());
  EXPECT_EQ(same_result.value(), valid_token);
}

TEST_F(ContextualSearchboxHandlerTestTabsTest,
       WaitForTabFaviconLoad_RejectsIneligibleHandler) {
  tabs::TabInterface* loading_tab = AddTab(GURL("https://same.example.com"));
  std::unique_ptr<content::NavigationSimulator> navigation =
      content::NavigationSimulator::CreateBrowserInitiated(
          GURL("https://same.example.com/next"), loading_tab->GetContents());
  navigation->Start();
  const int32_t tab_id = loading_tab->GetHandle().raw_value();

  // An ineligible handler resolves synchronously with nullopt instead of
  // queueing an async waiter on the loading tab.
  handler().set_tab_sharing_eligible(false);
  base::test::TestFuture<const std::optional<GURL>&> ineligible_future;
  handler().WaitForTabFaviconLoad(tab_id, ineligible_future.GetCallback());
  ASSERT_TRUE(ineligible_future.IsReady());
  EXPECT_FALSE(ineligible_future.Get().has_value());

  // An eligible handler queues a waiter for the same loading tab.
  handler().set_tab_sharing_eligible(true);
  base::test::TestFuture<const std::optional<GURL>&> eligible_future;
  handler().WaitForTabFaviconLoad(tab_id, eligible_future.GetCallback());
  EXPECT_FALSE(eligible_future.IsReady());
  handler().set_tab_sharing_eligible(false);
}

TEST_F(ContextualSearchboxHandlerTestTabsTest,
       GetTabPreviewAndAddTabContext_MissingControllerFailsClosed) {
  tabs::TabInterface* tab = AddTab(GURL("https://same.example.com"));
  tab->GetTabFeatures()->SetTabContextualizationControllerForTesting(nullptr);

  base::test::TestFuture<const std::optional<std::string>&> preview_future;
  handler().GetTabPreview(tab->GetHandle().raw_value(),
                          preview_future.GetCallback());
  EXPECT_FALSE(preview_future.Get().has_value());

  base::test::TestFuture<base::expected<
      base::UnguessableToken, contextual_search::ContextUploadErrorType>>
      add_future;
  handler().AddTabContext(tab->GetHandle().raw_value(), /*delay_upload=*/false,
                          searchbox::mojom::TabAttachmentSource::kContextMenu,
                          add_future.GetCallback());
  ASSERT_FALSE(add_future.Get().has_value());
  EXPECT_EQ(add_future.Get().error(),
            contextual_search::ContextUploadErrorType::kBrowserProcessingError);
  EXPECT_TRUE(handler().GetUploadedContextTokens().empty());
  EXPECT_TRUE(handler().selected_tabs.empty());

  // A same-profile tab with a controller but null WebContents (e.g. an
  // unloaded Android tab) also fails closed without invoking CaptureScreenshot.
  ui::UnownedUserDataHost unloaded_host;
  tabs::MockTabInterface unloaded_tab;
  ON_CALL(unloaded_tab, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(unloaded_host));
  ON_CALL(testing::Const(unloaded_tab), GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(unloaded_host));
  ON_CALL(unloaded_tab, GetProfile()).WillByDefault(testing::Return(profile()));
  ON_CALL(unloaded_tab, GetContents()).WillByDefault(testing::Return(nullptr));
  MockTabContextualizationController unloaded_controller(&unloaded_tab);
  EXPECT_CALL(unloaded_controller, CaptureScreenshot(testing::_, testing::_))
      .Times(0);

  base::test::TestFuture<const std::optional<std::string>&> unloaded_future;
  handler().GetTabPreview(unloaded_tab.GetHandle().raw_value(),
                          unloaded_future.GetCallback());
  EXPECT_FALSE(unloaded_future.Get().has_value());

  // Revoking tab-sharing eligibility while screenshot capture is in flight
  // drops the async bitmap instead of encoding and returning it.
  tabs::TabInterface* live_tab = AddTab(GURL("https://live.example.com"));
  lens::TabContextualizationController::CaptureScreenshotCallback
      pending_screenshot_cb;
  EXPECT_CALL(*static_cast<MockTabContextualizationController*>(
                  lens::TabContextualizationController::From(live_tab)),
              CaptureScreenshot(testing::_, testing::_))
      .WillOnce(
          [&pending_screenshot_cb](
              std::optional<lens::ImageEncodingOptions>,
              lens::TabContextualizationController::CaptureScreenshotCallback
                  callback) { pending_screenshot_cb = std::move(callback); });
  base::test::TestFuture<const std::optional<std::string>&> revoked_preview;
  handler().GetTabPreview(live_tab->GetHandle().raw_value(),
                          revoked_preview.GetCallback());
  ASSERT_TRUE(pending_screenshot_cb);
  EXPECT_FALSE(revoked_preview.IsReady());
  handler().set_tab_sharing_eligible(false);
  SkBitmap bitmap;
  bitmap.allocN32Pixels(1, 1);
  bitmap.eraseColor(SK_ColorGREEN);
  std::move(pending_screenshot_cb).Run(bitmap);
  EXPECT_FALSE(revoked_preview.Get().has_value());
}

TEST_F(ContextualSearchboxHandlerTestTabsTest,
       DeleteContext_CancelsPendingTabContextFetch) {
  profile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kEnabled));

  tabs::TabInterface* tab1 = AddTab(GURL("https://one.example.com"));
  tabs::TabInterface* tab2 = AddTab(GURL("https://two.example.com"));
  tab1->GetTabFeatures()->SetTabContextualizationControllerForTesting(nullptr);
  tab1->GetTabFeatures()->SetTabContextualizationControllerForTesting(
      tabs::TabFeatures::GetUserDataFactoryForTesting()
          .CreateInstance<lens::TabContextualizationController>(*tab1, tab1));
  tab2->GetTabFeatures()->SetTabContextualizationControllerForTesting(nullptr);
  tab2->GetTabFeatures()->SetTabContextualizationControllerForTesting(
      tabs::TabFeatures::GetUserDataFactoryForTesting()
          .CreateInstance<lens::TabContextualizationController>(*tab2, tab2));
  auto* controller1 = lens::TabContextualizationController::From(tab1);
  auto* controller2 = lens::TabContextualizationController::From(tab2);
  ASSERT_NE(controller1, nullptr);
  ASSERT_NE(controller2, nullptr);

  // Leave uncommitted primary-frame navigations active so real
  // `GetPageContext(..., token)` calls defer and record `cancellation_id`.
  auto nav1 = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://one.example.com/loading"), tab1->GetContents());
  nav1->Start();
  auto nav2 = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://two.example.com/loading"), tab2->GetContents());
  nav2->Start();

  base::test::TestFuture<base::expected<
      base::UnguessableToken, contextual_search::ContextUploadErrorType>>
      add1;
  handler().AddTabContext(tab1->GetHandle().raw_value(), /*delay_upload=*/false,
                          searchbox::mojom::TabAttachmentSource::kContextMenu,
                          add1.GetCallback());
  ASSERT_TRUE(add1.Get().has_value());
  const base::UnguessableToken token1 = add1.Get().value();

  base::test::TestFuture<base::expected<
      base::UnguessableToken, contextual_search::ContextUploadErrorType>>
      add2;
  handler().AddTabContext(tab2->GetHandle().raw_value(), /*delay_upload=*/false,
                          searchbox::mojom::TabAttachmentSource::kContextMenu,
                          add2.GetCallback());
  ASSERT_TRUE(add2.Get().has_value());
  const base::UnguessableToken token2 = add2.Get().value();

  handler().DeleteContext(token1, /*from_automatic_chip=*/false);

  // `ReleaseTabContextFetchResources` already resolved `tab1` via
  // `GetTabForProfile` and cancelled `token1`, leaving `token2` active on
  // `controller2`.
  EXPECT_FALSE(controller1->CancelPageContextRequest(token1));
  EXPECT_TRUE(controller2->CancelPageContextRequest(token2));
}

TEST_F(ContextualSearchboxHandlerTestTabsTest,
       AddTabContext_RejectedTabDoesNotClearDeselectedTabOrMintToken) {
  base::test::ScopedFeatureList deselection_features;
  deselection_features.InitAndEnableFeatureWithParameters(
      omnibox::kContextManagementInComposebox,
      {{"enable_tab_deselection", "true"}});
  ASSERT_TRUE(omnibox::IsTabDeselectionInComposeboxEnabled());
  profile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kEnabled));

  Profile* incognito_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  tabs::TabInterface* incognito_tab =
      AddTab(GURL("https://incognito.example.com"), incognito_profile);
  tabs::TabInterface* other_profile_tab =
      AddTab(GURL("https://other.example.com"), GetOrCreateOtherProfile());
  tabs::TabInterface* controllerless_tab =
      AddTab(GURL("https://controllerless.example.com"));
  controllerless_tab->GetTabFeatures()
      ->SetTabContextualizationControllerForTesting(nullptr);
  tabs::TabInterface* valid_tab = AddTab(GURL("https://valid.example.com"));

  const std::vector<int32_t> rejected_ids = {
      incognito_tab->GetHandle().raw_value(),
      other_profile_tab->GetHandle().raw_value(),
      controllerless_tab->GetHandle().raw_value(),
      int32_t{999999},
  };
  for (int32_t id : rejected_ids) {
    contextual_session_handle_->AddDeselectedTab(
        SessionID::FromSerializedValue(id), GURL("https://seeded.example.com"),
        "Seeded");
  }
  const SessionID valid_deselected_id =
      SessionID::FromSerializedValue(valid_tab->GetHandle().raw_value());
  contextual_session_handle_->AddDeselectedTab(
      valid_deselected_id, GURL("https://valid.example.com"), "Valid");
  ASSERT_EQ(contextual_session_handle_->deselected_tabs_urls().size(), 5u);

  for (bool delay_upload : {false, true}) {
    for (int32_t id : rejected_ids) {
      base::test::TestFuture<base::expected<
          base::UnguessableToken, contextual_search::ContextUploadErrorType>>
          rejected_future;
      handler().AddTabContext(
          id, delay_upload, searchbox::mojom::TabAttachmentSource::kContextMenu,
          rejected_future.GetCallback());
      ASSERT_FALSE(rejected_future.Get().has_value());
      EXPECT_EQ(
          rejected_future.Get().error(),
          contextual_search::ContextUploadErrorType::kBrowserProcessingError);
    }
  }
  for (int32_t id : rejected_ids) {
    EXPECT_TRUE(contextual_session_handle_->deselected_tabs_urls().contains(
        SessionID::FromSerializedValue(id)));
  }
  EXPECT_EQ(contextual_session_handle_->deselected_tabs_urls().size(), 5u);
  EXPECT_TRUE(handler().GetUploadedContextTokens().empty());

  // Positive control: a valid same-profile tab clears its deselected entry.
  EXPECT_CALL(*static_cast<MockTabContextualizationController*>(
                  lens::TabContextualizationController::From(valid_tab)),
              GetPageContext(testing::_))
      .Times(1);
  base::test::TestFuture<base::expected<
      base::UnguessableToken, contextual_search::ContextUploadErrorType>>
      valid_future;
  handler().AddTabContext(valid_tab->GetHandle().raw_value(),
                          /*delay_upload=*/false,
                          searchbox::mojom::TabAttachmentSource::kContextMenu,
                          valid_future.GetCallback());
  ASSERT_TRUE(valid_future.Get().has_value());
  EXPECT_FALSE(contextual_session_handle_->deselected_tabs_urls().contains(
      valid_deselected_id));
  EXPECT_EQ(contextual_session_handle_->deselected_tabs_urls().size(), 4u);
}

TEST_F(ContextualSearchboxHandlerTestTabsTest,
       TabEndpoints_NullProfileHandlerFailsClosed) {
  tabs::TabInterface* live_tab = AddTab(GURL("https://same.example.com"));
  const int32_t tab_id = live_tab->GetHandle().raw_value();
  auto* controller = static_cast<MockTabContextualizationController*>(
      lens::TabContextualizationController::From(live_tab));
  EXPECT_CALL(*controller, CaptureScreenshot(testing::_, testing::_)).Times(0);
  EXPECT_CALL(*controller, GetPageContext(testing::_)).Times(0);

  testing::NiceMock<MockSearchboxPage> null_profile_page;
  FakeContextualSearchboxHandler null_profile_handler(
      mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
      null_profile_page.BindAndGetRemote(), /*profile=*/nullptr, web_contents(),
      std::make_unique<TestOmniboxClient>(), base::BindLambdaForTesting([&]() {
        return contextual_session_handle_.get();
      }));

  base::test::TestFuture<const std::optional<std::string>&> preview_future;
  null_profile_handler.GetTabPreview(tab_id, preview_future.GetCallback());
  EXPECT_FALSE(preview_future.Get().has_value());

  base::test::TestFuture<const std::optional<GURL>&> favicon_future;
  null_profile_handler.WaitForTabFaviconLoad(tab_id,
                                             favicon_future.GetCallback());
  EXPECT_FALSE(favicon_future.Get().has_value());

  for (bool delay_upload : {false, true}) {
    base::test::TestFuture<base::expected<
        base::UnguessableToken, contextual_search::ContextUploadErrorType>>
        add_future;
    null_profile_handler.AddTabContext(
        tab_id, delay_upload,
        searchbox::mojom::TabAttachmentSource::kContextMenu,
        add_future.GetCallback());
    ASSERT_FALSE(add_future.Get().has_value());
    EXPECT_EQ(
        add_future.Get().error(),
        contextual_search::ContextUploadErrorType::kBrowserProcessingError);
  }
  EXPECT_TRUE(contextual_session_handle_->GetUploadedContextTokens().empty());

  const base::UnguessableToken pre_minted =
      contextual_session_handle_->CreateContextToken();
  base::test::TestFuture<base::expected<
      base::UnguessableToken, contextual_search::ContextUploadErrorType>>
      continue_future;
  null_profile_handler.ContinueAddTabContext(tab_id, /*delay_upload=*/false,
                                             pre_minted,
                                             continue_future.GetCallback());
  ASSERT_FALSE(continue_future.Get().has_value());
  EXPECT_EQ(continue_future.Get().error(),
            contextual_search::ContextUploadErrorType::kBrowserProcessingError);
  EXPECT_TRUE(contextual_session_handle_->GetUploadedContextTokens().empty());
}

TEST_F(ContextualSearchboxHandlerTestTabsTest,
       GetRecentTabs_IgnoresCrossProfileLoadingTabStop) {
  tabs::TabInterface* other_loading_tab =
      AddTab(GURL("https://other.example.com"), GetOrCreateOtherProfile());
  tabs::TabInterface* active_same_tab =
      AddTab(GURL("https://active.example.com"));
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://other.example.com/search"),
      other_loading_tab->GetContents());
  navigation->Start();

  // Force `tab_list_` to expose the loading cross-profile handle so
  // `UpdateTabLoadStopObservers` exercises its `GetTabForProfile` filter.
  const std::vector<tabs::TabInterface*> forced_tabs = {other_loading_tab,
                                                        active_same_tab};
  ON_CALL(*tab_list(), GetAllTabs())
      .WillByDefault(testing::Return(forced_tabs));
  ON_CALL(*tab_list(), GetTabCount()).WillByDefault(testing::Return(2));

  base::test::TestFuture<std::vector<searchbox::mojom::TabInfoPtr>> future;
  handler().GetRecentTabs(future.GetCallback());
  auto tabs = future.Take();
  ASSERT_EQ(tabs.size(), 2u);
  ASSERT_EQ(tabs[1]->tab_id, other_loading_tab->GetHandle().raw_value());
  ASSERT_TRUE(tabs[1]->is_loading);

  EXPECT_CALL(mock_searchbox_page_, OnTabStripChanged).Times(0);
  navigation->Commit();
  mock_searchbox_page_.FlushForTesting();
}

TEST_F(ContextualSearchboxHandlerTest,
       IncompatibleToolDisablesSmartTabSharing) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeaturesAndParameters(
      {{contextual_tasks::kContextualTasksContext,
        {{"ContextualTasksContextSmartTabSharing", "true"}}},
       {contextual_tasks::kContextualTasksForceEntryPointEligibility, {}}},
      {});

  // Enable STS.
  EXPECT_CALL(mock_searchbox_page_, UpdateSmartTabSharingActive(true)).Times(1);
  handler().SetSmartTabSharingActive(true);
  mock_searchbox_page_.FlushForTesting();
  EXPECT_TRUE(handler().IsSmartTabSharingActive());

  // Select Canvas.
  EXPECT_CALL(mock_searchbox_page_, UpdateSmartTabSharingActive(false))
      .Times(1);
  handler().SetActiveToolMode(omnibox::TOOL_MODE_CANVAS,
                              /*is_set_by_aim=*/false);
  mock_searchbox_page_.FlushForTesting();

  // STS should now be effectively inactive.
  EXPECT_FALSE(handler().IsSmartTabSharingActive());

  // Select Unspecified again.
  EXPECT_CALL(mock_searchbox_page_, UpdateSmartTabSharingActive(true)).Times(1);
  handler().SetActiveToolMode(omnibox::TOOL_MODE_UNSPECIFIED,
                              /*is_set_by_aim=*/false);
  mock_searchbox_page_.FlushForTesting();

  // STS should be active again.
  EXPECT_TRUE(handler().IsSmartTabSharingActive());
}

TEST_F(ContextualSearchboxHandlerTest,
       ResetInputStateModelResetsSmartTabSharingActiveState) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeaturesAndParameters(
      {{contextual_tasks::kContextualTasksContext,
        {{"ContextualTasksContextSmartTabSharing", "true"}}},
       {contextual_tasks::kContextualTasksForceEntryPointEligibility, {}}},
      {});

  // Enable STS on current handler.
  handler().SetSmartTabSharingActive(true);
  EXPECT_TRUE(handler().IsSmartTabSharingActive());
  ASSERT_TRUE(handler().input_state_model());
  EXPECT_TRUE(handler().input_state_model()->IsSmartTabSharingActive());

  // Simulate starting a new session (new model) and resetting input state model.
  query_controller_ = nullptr;
  metrics_recorder_ = nullptr;

  auto query_controller_config_params = std::make_unique<
      contextual_search::ContextualSearchContextController::ConfigParams>();
  auto query_controller_ptr = std::make_unique<MockQueryController>(
      /*identity_manager=*/nullptr, url_loader_factory(),
      version_info::Channel::UNKNOWN, "en-US", template_url_service(),
      fake_variations_client(), std::move(query_controller_config_params));
  auto metrics_recorder_ptr =
      std::make_unique<MockContextualSearchMetricsRecorder>();

  query_controller_ = query_controller_ptr.get();
  metrics_recorder_ = metrics_recorder_ptr.get();

  contextual_session_handle_ = service_->CreateSessionForTesting(
      std::move(query_controller_ptr), std::move(metrics_recorder_ptr));
  contextual_session_handle_->CheckSearchContentSharingSettings(
      profile()->GetPrefs());

  handler().ResetInputStateModel();
  handler().NotifySessionStarted();

  // Trigger model recreation.
  handler().GetValidInputState();

  // ResetInputStateModel() should have cleared the active state back to default (false).
  ASSERT_TRUE(handler().input_state_model());
  EXPECT_FALSE(handler().input_state_model()->IsSmartTabSharingActive());
  EXPECT_FALSE(handler().IsSmartTabSharingActive());
}

TEST_F(ContextualSearchboxHandlerTest,
       GetInputStateReturnsDefaultWithoutModel) {
  contextual_session_handle_.reset();
  handler().ResetInputStateModel();

  base::test::TestFuture<const omnibox::InputState&> future;
  static_cast<searchbox::mojom::PageHandler&>(handler()).GetInputState(
      future.GetCallback());
  const omnibox::InputState& state = future.Get();
  EXPECT_EQ(state.active_tool, omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  EXPECT_EQ(state.active_model, omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);
  EXPECT_TRUE(state.allowed_input_types.empty());
  EXPECT_TRUE(state.will_fulfill_in_aim);
}

TEST_F(ContextualSearchboxHandlerTest,
       GetInputStateReturnsDefaultRespectsDynamicAimFulfillment) {
  handler().EnableDynamicAimFulfillment();
  contextual_session_handle_.reset();
  handler().ResetInputStateModel();

  base::test::TestFuture<const omnibox::InputState&> future;
  static_cast<searchbox::mojom::PageHandler&>(handler()).GetInputState(
      future.GetCallback());
  const omnibox::InputState& state = future.Get();
  EXPECT_EQ(state.active_tool, omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  EXPECT_EQ(state.active_model, omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);
  EXPECT_TRUE(state.allowed_input_types.empty());
  EXPECT_FALSE(state.will_fulfill_in_aim);
}

TEST_F(ContextualSearchboxHandlerTest, GetInputStateReturnsModelState) {
  ASSERT_TRUE(handler().input_state_model());
  handler().input_state_model()->SetActiveTool(
      omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);

  base::test::TestFuture<const omnibox::InputState&> future;
  static_cast<searchbox::mojom::PageHandler&>(handler()).GetInputState(
      future.GetCallback());
  EXPECT_EQ(future.Get().active_tool, omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
}

class ContextualSearchboxHandlerContextUploadStatusTest
    : public ContextualSearchboxHandlerTest,
      public testing::WithParamInterface<
          composebox_query::mojom::ContextUploadStatus> {};

TEST_P(ContextualSearchboxHandlerContextUploadStatusTest,
       OnContextUploadStatusChanged) {
  contextual_search::ContextUploadStatus status;
  EXPECT_CALL(mock_searchbox_page_, OnContextualInputStatusChanged)
      .Times(1)
      .WillOnce(
          [&status](
              const base::UnguessableToken& context_token,
              contextual_search::ContextUploadStatus context_upload_status,
              std::optional<contextual_search::ContextUploadErrorType>
                  context_upload_error_type) {
            status = context_upload_status;
          });
  EXPECT_CALL(mock_searchbox_page_, OnInputStateChanged).Times(1);

  const auto expected_status = GetParam();
  contextual_search::ContextUploadStatus status_cpp = mojo::EnumTraits<
      composebox_query::mojom::ContextUploadStatus,
      contextual_search::ContextUploadStatus>::FromMojom(expected_status);
  base::UnguessableToken token = base::UnguessableToken::Create();
  handler().OnContextUploadStatusChanged(token, lens::MimeType::kPdf,
                                         status_cpp, std::nullopt);
  mock_searchbox_page_.FlushForTesting();

  EXPECT_EQ(status_cpp, status);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    ContextualSearchboxHandlerContextUploadStatusTest,
    testing::Values(
        composebox_query::mojom::ContextUploadStatus::kNotUploaded,
        composebox_query::mojom::ContextUploadStatus::kProcessing,
        composebox_query::mojom::ContextUploadStatus::kValidationFailed,
        composebox_query::mojom::ContextUploadStatus::kUploadStarted,
        composebox_query::mojom::ContextUploadStatus::kUploadSuccessful,
        composebox_query::mojom::ContextUploadStatus::kUploadFailed,
        composebox_query::mojom::ContextUploadStatus::kUploadExpired,
        composebox_query::mojom::ContextUploadStatus::kUploadReplaced));

#if !BUILDFLAG(IS_ANDROID)
class MockScreenshareDelegate
    : public ContextualSearchboxScreenshareController::Delegate {
 public:
  MOCK_METHOD(void,
              ShowScreenshotMenu,
              (const gfx::Rect&,
               base::WeakPtr<ContextualSearchboxScreenshareController>),
              (override));
};

TEST_F(ContextualSearchboxHandlerTest, ShowScreenshotMenu_ForwardsToDelegate) {
  MockScreenshareDelegate delegate;
  EXPECT_CALL(delegate, ShowScreenshotMenu(gfx::Rect(1, 2, 3, 4), testing::_));
  handler().set_screenshare_delegate_for_testing(&delegate);

  handler().ShowScreenshotMenu(gfx::Rect(1, 2, 3, 4));
}

TEST_F(ContextualSearchboxHandlerTest,
       ShowScreenshotMenu_NoDelegate_NotifiesClosed) {
  handler().set_screenshare_delegate_for_testing(nullptr);
  EXPECT_CALL(mock_searchbox_page_, OnScreenshotMenuClosed());
  handler().ShowScreenshotMenu(gfx::Rect(1, 2, 3, 4));
  mock_searchbox_page_.FlushForTesting();
}

TEST_F(ContextualSearchboxHandlerTest, AddFileContextToPage_ForwardsToPage) {
  const auto token = base::UnguessableToken::Create();
  auto file_info = searchbox::mojom::SelectedFileInfo::New();
  file_info->file_name = "test.png";
  file_info->mime_type = "image/png";
  file_info->is_deletable = true;

  EXPECT_CALL(
      mock_searchbox_page_,
      AddFileContext(token, testing::Pointee(testing::Field(
                                &searchbox::mojom::SelectedFileInfo::file_name,
                                "test.png"))));

  handler().AddFileContextToPage(token, std::move(file_info));
  mock_searchbox_page_.FlushForTesting();
}

TEST_F(ContextualSearchboxHandlerTestTabsTest,
       InitializeInputStateModel_TopChromeWebUIWithoutActiveTab) {
  webui::ScopedTopChromeWebUIProfileForTesting scoped_top_chrome_profile;
  auto top_chrome_web_contents =
      content::WebContentsTester::CreateTestWebContents(
          webui::GetTopChromeWebUIProfile(), /*instance=*/nullptr);
  webui::SetBrowserWindowInterface(top_chrome_web_contents.get(),
                                   browser_window_interface());

  testing::NiceMock<MockSearchboxPage> local_page;
  FakeContextualSearchboxHandler top_chrome_handler(
      mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
      local_page.BindAndGetRemote(), profile(), top_chrome_web_contents.get(),
      std::make_unique<TestOmniboxClient>(), base::BindLambdaForTesting([&]() {
        return contextual_session_handle_.get();
      }));

  // With no active tab, the handler must not fall back to the
  // `TopChromeWebUIProfile` host `WebContents`.
  EXPECT_EQ(top_chrome_handler.input_state_model(), nullptr);
  EXPECT_EQ(
      contextual_tasks::ContextualTasksWebContentsUserData::FromWebContents(
          top_chrome_web_contents.get()),
      nullptr);

  // Once a tab is active, `OnActiveTabChanged()` initializes the model and
  // attaches it to the active tab's `WebContents`.
  tabs::TabInterface* active_tab = AddTab(GURL("https://example.com"));
  top_chrome_handler.OnActiveTabChanged(*tab_list(), active_tab);
  EXPECT_NE(top_chrome_handler.input_state_model(), nullptr);
  EXPECT_NE(
      contextual_tasks::ContextualTasksWebContentsUserData::FromWebContents(
          active_tab->GetContents()),
      nullptr);
  EXPECT_EQ(
      contextual_tasks::ContextualTasksWebContentsUserData::FromWebContents(
          top_chrome_web_contents.get()),
      nullptr);

  webui::SetBrowserWindowInterface(top_chrome_web_contents.get(),
                                   /*browser_window_interface=*/nullptr);
}
#else
TEST_F(ContextualSearchboxHandlerTest, StartScreenshare_AndroidAlwaysFails) {
  base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
  handler().StartScreenshare(/*prefer_entire_screen=*/false,
                             future.GetCallback());
  EXPECT_FALSE(future.Get().has_value());
}

// Tests that CaptureRegionScreenshot on Android immediately fails and returns
// an empty token since desktop screen capture is unsupported on Android.
TEST_F(ContextualSearchboxHandlerTest,
       CaptureRegionScreenshot_AndroidAlwaysFails) {
  base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
  handler().CaptureRegionScreenshot(future.GetCallback());
  EXPECT_FALSE(future.Get().has_value());
}
#endif
