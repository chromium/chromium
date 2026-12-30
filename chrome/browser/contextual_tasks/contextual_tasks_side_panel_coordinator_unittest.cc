// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_side_panel_coordinator.h"

#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/field_trial.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/supports_user_data.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/contextual_search/contextual_search_web_contents_helper.h"
#include "chrome/browser/contextual_tasks/active_task_context_provider.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_auto_suggestion_manager.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_cookie_synchronizer.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_eligibility_manager.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_thread_observer.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_permission_controller.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_tab_restore_data.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_test_utils.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_interface.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_utils.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_web_contents_user_data.h"
#include "chrome/browser/contextual_tasks/mock_contextual_tasks_panel_host.h"
#include "chrome/browser/contextual_tasks/mock_contextual_tasks_ui_service_delegate.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/chrome_signin_client_test_util.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/tab_list/mock_tab_list_interface.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/testing_profile.h"
#include "components/content_settings/browser/page_specific_content_settings.h"
#include "components/contextual_search/contextual_search_types.h"
#include "components/contextual_search/mock_contextual_search_context_controller.h"
#include "components/contextual_search/mock_contextual_search_session_handle.h"
#include "components/contextual_tasks/public/context_decoration_params.h"
#include "components/contextual_tasks/public/contextual_task.h"
#include "components/contextual_tasks/public/contextual_task_context.h"
#include "components/contextual_tasks/public/contextual_tasks_service.h"
#include "components/contextual_tasks/public/features.h"
#include "components/contextual_tasks/public/host_override.h"
#include "components/contextual_tasks/public/mock_contextual_tasks_service.h"
#include "components/contextual_tasks/public/prefs.h"
#include "components/lens/contextual_input.h"
#include "components/lens/proto/server/lens_overlay_response.pb.h"
#include "components/omnibox/browser/mock_aim_eligibility_service.h"
#include "components/omnibox/common/composebox_features.h"
#include "components/permissions/permission_recovery_success_rate_tracker.h"
#include "components/permissions/permission_request_manager.h"
#include "components/permissions/test/mock_permission_prompt_factory.h"
#include "components/permissions/test/mock_permission_request.h"
#include "components/prefs/pref_service.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/signin/public/identity_manager/accounts_in_cookie_jar_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/variations/scoped_variations_ids_provider.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/visibility.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/scoped_web_ui_controller_factory_registration.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "extensions/buildflags/buildflags.h"
#include "google_apis/gaia/gaia_auth_util.h"
#include "google_apis/gaia/gaia_constants.h"
#include "google_apis/gaia/gaia_id.h"
#include "google_apis/gaia/gaia_urls.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "net/base/url_util.h"
#include "net/cookies/canonical_cookie.h"
#include "net/cookies/cookie_change_dispatcher.h"
#include "net/cookies/cookie_options.h"
#include "net/http/http_response_headers.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/mojom/cookie_manager.mojom.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/lens_server_proto/aim_communication.pb.h"
#include "third_party/lens_server_proto/search_communication.pb.h"
#include "ui/display/screen.h"
#include "ui/display/test/test_screen.h"

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "chrome/browser/extensions/tab_helper.h"
#endif

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/contextual_tasks/contextual_tasks_location_bar.h"
#include "chrome/browser/contextual_tasks/mock_contextual_tasks_page.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/media/webrtc/media_stream_capture_indicator.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/views/permissions/chip/chip_controller.h"
#include "chrome/browser/ui/views/permissions/chip/webui_permission_chip.h"
#include "chrome/browser/ui/views/permissions/chip/webui_permission_dashboard.h"
#include "components/browser_apis/ui_controllers/toolbar/toolbar_ui_api_data_model.mojom.h"
#include "content/public/browser/media_stream_request.h"
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "chrome/browser/contextual_tasks/contextual_tasks_extension_handler.h"
#endif
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/actions/chrome_actions.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/contextual_search/tab_contextualization_controller.h"
#include "chrome/browser/ui/hats/hats_service_factory.h"
#include "chrome/browser/ui/hats/mock_hats_service.h"
#include "chrome/browser/ui/hats/survey_config.h"
#include "chrome/browser/ui/lens/test_lens_search_controller.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/browser/ui/toolbar/pinned_toolbar/pinned_toolbar_actions_model.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"
#include "third_party/blink/public/common/mediastream/media_stream_request.h"
#include "third_party/blink/public/common/web_preferences/web_preferences.h"
#include "third_party/blink/public/mojom/css/preferred_color_scheme.mojom.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "ui/actions/actions.h"
#include "ui/native_theme/native_theme.h"
#endif

using testing::_;
using testing::Const;
using testing::NiceMock;
using testing::Return;
using testing::ReturnRef;

namespace contextual_tasks {

namespace {

// The AI Mode URL that the side panel shows in zero state. Thread URLs append
// query parameters to it.
constexpr char kAimZeroStateUrl[] = "https://www.google.com/search?udm=50";

class MockContextualTasksUiService : public ContextualTasksUiService {
 public:
  MockContextualTasksUiService(Profile* profile,
                               ContextualTasksService* controller,
                               AimEligibilityService* aim_eligibility_service)
      : ContextualTasksUiService(
            profile,
            std::make_unique<
                testing::NiceMock<MockContextualTasksUiServiceDelegate>>(),
            controller,
            nullptr,
            aim_eligibility_service,
            /*eligibility_manager=*/nullptr,
            /*cookie_synchronizer=*/nullptr) {
    // Restore only AI pages in the side panel by default. Checking other pages,
    // like search results, needs an `AimEligibilityService`.
    ON_CALL(*this, IsRestorableSidePanelUrl(_))
        .WillByDefault([this](const GURL& url) {
          return ContextualTasksUiService::IsAiUrl(url);
        });
  }
  ~MockContextualTasksUiService() override = default;

  bool IsAiUrl(const GURL& url) override {
    if (ContextualTasksUiService::IsAiUrl(url)) {
      return true;
    }
    std::string udm_value;
    return url.is_valid() && url.SchemeIsHTTPOrHTTPS() &&
           net::GetValueForKeyInQuery(url, "udm", &udm_value) &&
           udm_value == "50";
  }

  MOCK_METHOD(GURL,
              GetContextualTaskUrlForTask,
              (const base::Uuid& task_id),
              (override));
  MOCK_METHOD(void,
              SetInitialEntryPointForTask,
              (const base::Uuid& task_id,
               omnibox::ChromeAimEntryPoint entry_point),
              (override));
  MOCK_METHOD(GURL,
              GetDefaultAiPageUrlForTask,
              (const base::Uuid& task_id),
              (override));
  MOCK_METHOD(std::optional<GURL>,
              GetInitialUrlForTask,
              (const base::Uuid& task_id),
              (override));
  MOCK_METHOD(ContextualTasksEligibilityManager*,
              GetEligibilityManager,
              (),
              (const, override));
  MOCK_METHOD(bool,
              IsTaskWaitingForUrl,
              (const base::Uuid& task_id),
              (override));
  MOCK_METHOD(bool,
              HandleNavigation,
              (content::OpenURLParams url_params,
               content::WebContents* source_contents,
               bool is_from_embedded_page,
               bool from_can_create_window,
               bool is_same_site_or_from_ui,
               const std::optional<url::Origin>& initiator_origin,
               const std::optional<content::GlobalRenderFrameHostToken>&
                   initiator_frame_token,
               const blink::mojom::WindowFeatures& window_features),
              (override));
  MOCK_METHOD(bool, IsRestorableSidePanelUrl, (const GURL& url), (override));
  MOCK_METHOD(bool,
              IsPendingErrorPage,
              (const base::Uuid& task_id),
              (override));
  MOCK_METHOD(void,
              ClearWebviewPartitionCookies,
              (base::OnceClosure callback),
              (override));
};

class MockContextualTasksEligibilityManager
    : public ContextualTasksEligibilityManager {
 public:
  MockContextualTasksEligibilityManager()
      : ContextualTasksEligibilityManager(/*pref_service=*/nullptr,
                                          /*identity_manager=*/nullptr,
                                          /*aim_eligibility_service=*/nullptr) {
  }
  ~MockContextualTasksEligibilityManager() override = default;

  MOCK_METHOD(bool, IsSidePanelAvailable, (), (const, override));
  MOCK_METHOD(bool, IsEligibleWithoutIdentity, (), (const, override));
};

class MockActiveTaskContextProvider : public ActiveTaskContextProvider {
 public:
  MOCK_METHOD(void, AddObserver, (Observer * observer), (override));
  MOCK_METHOD(void, RemoveObserver, (Observer * observer), (override));
  MOCK_METHOD(void, RefreshContext, (), (override));
  MOCK_METHOD(void,
              SetContextualTasksPanelController,
              (ContextualTasksPanelController*),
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

#if !BUILDFLAG(IS_ANDROID)
class CountingTabContextualizationController
    : public lens::TabContextualizationController {
 public:
  explicit CountingTabContextualizationController(tabs::TabInterface* tab)
      : lens::TabContextualizationController(tab) {}
  ~CountingTabContextualizationController() override = default;

  void set_return_ineligible_data(bool value) {
    return_ineligible_data_ = value;
  }
  void set_return_eligible_data(bool value) { return_eligible_data_ = value; }

  // lens::TabContextualizationController:
  void GetPageContext(GetPageContextCallback callback) override {
    ++get_page_context_calls_;
    if (return_ineligible_data_) {
      auto data = std::make_unique<lens::ContextualInputData>();
      data->is_page_context_eligible = false;
      std::move(callback).Run(std::move(data));
      return;
    }
    if (return_eligible_data_) {
      auto data = std::make_unique<lens::ContextualInputData>();
      data->is_page_context_eligible = true;
      std::move(callback).Run(std::move(data));
      return;
    }
    std::move(callback).Run(nullptr);
  }
  int get_page_context_calls() const { return get_page_context_calls_; }

 private:
  int get_page_context_calls_ = 0;
  bool return_ineligible_data_ = false;
  bool return_eligible_data_ = false;
};
#endif

}  // namespace

class ContextualTasksSidePanelCoordinatorTest : public testing::Test {
 public:
  void SetUp() override {
    SKIP_IF_CONTEXTUAL_TASKS_UNSUPPORTED();
    TestingProfile::Builder builder;
    builder.AddTestingFactory(
        ChromeSigninClientFactory::GetInstance(),
        base::BindRepeating(&BuildChromeSigninClientWithURLLoader,
                            &test_url_loader_factory_));
    profile_ = builder.Build();
#if !BUILDFLAG(IS_ANDROID)
    InitializeActionIdStringMapping();
#endif

    ContextualTasksServiceFactory::GetInstance()->SetTestingFactory(
        profile_.get(),
        base::BindRepeating(&ContextualTasksSidePanelCoordinatorTest::
                                CreateMockContextController,
                            base::Unretained(this)));

    aim_eligibility_response_.add_interception_allowed_hosts("*.google.com");
    aim_eligibility_response_.add_interception_allowed_hosts("*.google.co.uk");
    aim_eligibility_response_.add_interception_allowed_paths("/search");
    auto* aim_rule = aim_eligibility_response_.add_aim_detection_url_rule();
    auto* udm_param = aim_rule->add_required_params();
    udm_param->set_key("udm");
    udm_param->set_value("50");
    aim_eligibility_service_ =
        std::make_unique<NiceMock<MockAimEligibilityService>>(
            *profile_->GetPrefs(), nullptr, nullptr, nullptr);
    ON_CALL(*aim_eligibility_service_, GetMostRecentResponse())
        .WillByDefault(ReturnRef(aim_eligibility_response_));
    ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
        .WillByDefault(
            [this](const GURL& url, std::optional<HostOverride> host_override) {
              return aim_eligibility_service_->AimEligibilityService::IsAimUrl(
                  url, host_override);
            });
    ON_CALL(*aim_eligibility_service_, IsAimHost(_, _))
        .WillByDefault(
            [this](const GURL& url, std::optional<HostOverride> host_override) {
              return aim_eligibility_service_->AimEligibilityService::IsAimHost(
                  url, host_override);
            });
    ON_CALL(*aim_eligibility_service_, HasAimUrlParams(_))
        .WillByDefault([this](const GURL& url) {
          return aim_eligibility_service_
              ->AimEligibilityService::HasAimUrlParams(url);
        });

    ContextualTasksUiServiceFactory::GetInstance()->SetTestingFactory(
        profile_.get(),
        base::BindRepeating(
            [](AimEligibilityService* aim_eligibility_service,
               content::BrowserContext* context)
                -> std::unique_ptr<KeyedService> {
              Profile* profile = Profile::FromBrowserContext(context);
              return std::make_unique<NiceMock<MockContextualTasksUiService>>(
                  profile,
                  ContextualTasksServiceFactory::GetForProfile(profile),
                  aim_eligibility_service);
            },
            aim_eligibility_service_.get()));
    // Eagerly instantiate the MockContextualTasksUiService (as is done in
    // production) so it exists when retrieved by the coordinator via
    // GetForBrowserContextIfExists.
    ContextualTasksUiServiceFactory::GetForBrowserContext(profile_.get());

    browser_window_ = std::make_unique<NiceMock<MockBrowserWindowInterface>>();
    ON_CALL(*browser_window_, GetProfile())
        .WillByDefault(Return(profile_.get()));

#if !BUILDFLAG(IS_ANDROID)
    ON_CALL(*browser_window_, GetFeatures())
        .WillByDefault(ReturnRef(browser_window_features_));
    ON_CALL(Const(*browser_window_), GetFeatures())
        .WillByDefault(ReturnRef(browser_window_features_));

    tab_strip_model_delegate_ = std::make_unique<TestTabStripModelDelegate>();
    tab_strip_model_ = std::make_unique<TabStripModel>(
        tab_strip_model_delegate_.get(), profile_.get());
    ON_CALL(*browser_window_, GetTabStripModel())
        .WillByDefault(Return(tab_strip_model_.get()));
    ON_CALL(Const(*browser_window_), GetTabStripModel())
        .WillByDefault(Return(tab_strip_model_.get()));
#endif

    ON_CALL(*browser_window_, GetUnownedUserDataHost())
        .WillByDefault(ReturnRef(unowned_user_data_host_));
    ON_CALL(Const(*browser_window_), GetUnownedUserDataHost())
        .WillByDefault(ReturnRef(unowned_user_data_host_));

    tab_list_ = std::make_unique<NiceMock<MockTabListInterface>>();
    tab_list_registration_ =
        std::make_unique<ui::ScopedUnownedUserData<TabListInterface>>(
            unowned_user_data_host_, *tab_list_);

    auto mock_panel_host =
        std::make_unique<NiceMock<MockContextualTasksPanelHost>>();
    ON_CALL(*mock_panel_host, IsPanelInitialized())
        .WillByDefault(testing::Return(true));
    mock_panel_host_ = mock_panel_host.get();

    coordinator_ = std::make_unique<ContextualTasksSidePanelCoordinator>(
        browser_window_.get(), std::move(mock_panel_host),
        &mock_active_task_context_provider_, nullptr);

    // Create a mock tab.
    tabs::TabInterface* tab_ptr = CreateMockTab();

    ON_CALL(*tab_list_, GetActiveTab()).WillByDefault(Return(tab_ptr));
    ON_CALL(*tab_list_, GetAllTabs()).WillByDefault([this]() {
      std::vector<tabs::TabInterface*> result;
      for (const auto& tab : tabs_) {
        result.push_back(tab.get());
      }
      return result;
    });

    ContextualTask expected_task(base::Uuid::GenerateRandomV4());
    ON_CALL(*mock_controller_, CreateTask())
        .WillByDefault(Return(expected_task));

#if !BUILDFLAG(IS_ANDROID)
    HatsServiceFactory::GetInstance()->SetTestingFactory(
        profile_.get(), base::BindRepeating(&BuildMockHatsService));
#endif
  }

  void TearDown() override {
    if (IsSkipped()) {
      return;
    }
    mock_controller_ = nullptr;
    mock_panel_host_ = nullptr;

    coordinator_.reset();
#if !BUILDFLAG(IS_ANDROID)
    if (tab_strip_model_) {
      tab_strip_model_->CloseAllTabs();
    }
    if (tab_strip_model_delegate_) {
      tab_strip_model_delegate_->SetBrowserWindowInterface(nullptr);
    }
    tab_strip_model_.reset();
    tab_strip_model_delegate_.reset();
#endif
    tab_list_registration_.reset();
    tab_list_.reset();
    browser_window_.reset();

    // WebContents must be destroyed before Profile.
    web_contents_list_.clear();
    tabs_.clear();
    mock_tab_user_data_hosts_.clear();

    profile_.reset();
    aim_eligibility_service_.reset();
#if !BUILDFLAG(IS_ANDROID)
    actions::ActionIdMap::ResetMapsForTesting();
#endif
  }

  tabs::TabInterface* CreateMockTab() {
    auto tab = std::make_unique<tabs::MockTabInterface>();
    content::WebContents* web_contents_ptr =
        content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                          nullptr)
            .release();
    sessions::SessionTabHelper::CreateForWebContents(web_contents_ptr,
                                                     base::NullCallback());

    ON_CALL(*tab, GetContents()).WillByDefault(Return(web_contents_ptr));
    ON_CALL(*tab, GetProfile()).WillByDefault(Return(profile_.get()));

    auto host = std::make_unique<ui::UnownedUserDataHost>();
    ON_CALL(*tab, GetUnownedUserDataHost()).WillByDefault(ReturnRef(*host));
    ON_CALL(Const(*tab), GetUnownedUserDataHost())
        .WillByDefault(ReturnRef(*host));
    mock_tab_user_data_hosts_.push_back(std::move(host));

    tabs::TabInterface* tab_ptr = tab.get();
    tabs_.push_back(std::move(tab));
    web_contents_list_.push_back(base::WrapUnique(web_contents_ptr));
    return tab_ptr;
  }

  void TriggerOnEligibilityChange(bool is_eligible) {
    coordinator_->OnEligibilityChange(is_eligible);
  }

  void CreateWebContentsForTesting() {
    coordinator_->CreateCachedWebContentsForTesting(
        base::Uuid::GenerateRandomV4(), true);
  }

  void CreateCachedWebContentsForTesting(base::Uuid task_id, bool is_open) {
    coordinator_->CreateCachedWebContentsForTesting(task_id, is_open);
  }

  void CreateCachedWebContentsWithUrlForTesting(base::Uuid task_id,
                                                bool is_open,
                                                const GURL& url) {
    std::unique_ptr<content::WebContents> wc =
        content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                          nullptr);
    content::WebContents* wc_ptr = wc.get();
    content::WebContentsTester::For(wc_ptr)->NavigateAndCommit(url);
    content::WebContentsTester::For(wc_ptr)->SetTitle(u"");
    coordinator_->task_id_to_web_contents_cache_[task_id] = std::make_unique<
        ContextualTasksSidePanelCoordinator::WebContentsCacheItem>(
        std::move(wc), is_open, base::NullCallback());
  }

  void SetCacheItemLastActiveTimeForTesting(
      base::Uuid task_id,
      base::TimeTicks last_active_time_ticks) {
    auto it = coordinator_->task_id_to_web_contents_cache_.find(task_id);
    if (it != coordinator_->task_id_to_web_contents_cache_.end()) {
      it->second->last_active_time_ticks = last_active_time_ticks;
    }
  }

  void CleanUpUnusedWebContents() { coordinator_->CleanUpUnusedWebContents(); }

  bool UpdateWebContentsForActiveTab() {
    return coordinator_->UpdateWebContentsForActiveTab();
  }

  void ClearCacheForTesting() {
    coordinator_->task_id_to_web_contents_cache_.clear();
  }

  void SetCacheItemEntrySourceForTesting(
      base::Uuid task_id,
      ContextualTasksPanelController::EntrySource entry_source,
      base::TimeTicks open_time_ticks) {
    auto it = coordinator_->task_id_to_web_contents_cache_.find(task_id);
    if (it != coordinator_->task_id_to_web_contents_cache_.end()) {
      it->second->entry_source = entry_source;
      it->second->open_time_ticks = open_time_ticks;
    }
  }

  size_t GetNumberOfActiveTasksForTesting(base::Uuid task_id) {
    return coordinator_->task_id_to_web_contents_cache_.count(task_id);
  }

  content::WebContents* GetWebContentsForTaskForTesting(base::Uuid task_id) {
    auto it = coordinator_->task_id_to_web_contents_cache_.find(task_id);
    return it != coordinator_->task_id_to_web_contents_cache_.end()
               ? it->second->web_contents.get()
               : nullptr;
  }

  bool ShouldBeOpen() { return coordinator_->ShouldBeOpen(); }

  bool IsObservingIdentityManager() {
    return coordinator_->identity_manager_observation_.IsObservingSource(
        IdentityManagerFactory::GetForProfile(profile_.get()));
  }

  bool IsShowingLensResults() { return coordinator_->IsShowingLensResults(); }

  bool IsShowingAimResults() { return coordinator_->IsShowingAimResults(); }

  void SetActiveTab(tabs::TabInterface* tab) {
    ON_CALL(*tab_list_, GetActiveTab()).WillByDefault(Return(tab));
  }

  void SetPermissionControllerForTesting(
      std::unique_ptr<ContextualTasksPermissionController> controller) {
    coordinator_->permission_controller_ = std::move(controller);
  }

  std::unique_ptr<KeyedService> CreateMockContextController(
      content::BrowserContext* context) {
    auto mock = std::make_unique<NiceMock<MockContextualTasksService>>();
    mock_controller_ = mock.get();
    return mock;
  }

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE) && !BUILDFLAG(IS_ANDROID)
  void TriggerOnSeeExtensionsClicked() {
    coordinator_->OnSeeExtensionsClicked();
  }

  ContextualTasksExtensionsContainer* GetExtensionsContainer() {
    return coordinator_->extensions_container_.get();
  }
#endif

  // Makes the mock service keep track of tab associations, so that the
  // coordinator sees them change. Only tasks in `existing_tasks_` can be
  // associated with tabs.
  void TrackTabAssociations() {
    ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
        .WillByDefault(
            [this](SessionID tab_id) -> std::optional<ContextualTask> {
              auto it = tab_to_task_.find(tab_id);
              if (it == tab_to_task_.end()) {
                return std::nullopt;
              }
              return ContextualTask(it->second);
            });
    ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(_))
        .WillByDefault([this](const base::Uuid& task_id) {
          std::vector<SessionID> tab_ids;
          for (const auto& [tab_id, associated_task_id] : tab_to_task_) {
            if (associated_task_id == task_id) {
              tab_ids.push_back(tab_id);
            }
          }
          return tab_ids;
        });
    ON_CALL(*mock_controller_, AssociateTabWithTask(_, _))
        .WillByDefault([this](const base::Uuid& task_id, SessionID tab_id) {
          if (existing_tasks_.contains(task_id)) {
            tab_to_task_[tab_id] = task_id;
          }
        });
  }

  // Attaches the side panel state saved when a tab was closed to `tab`, as if
  // it was reopened from recently closed tabs.
  void SetTabRestoreData(tabs::TabInterface* tab,
                         const base::Uuid& task_id,
                         const GURL& thread_url) {
    ContextualTasksTabRestoreData::RestoreFromExtraData(
        tab->GetContents(),
        {{ContextualTasksTabRestoreData::kTaskIdKey,
          task_id.AsLowercaseString()},
         {ContextualTasksTabRestoreData::kThreadUrlKey, thread_url.spec()}});
  }

  void SetPanelClosedOnTab(tabs::TabInterface* tab) {
    coordinator_->tabs_with_closed_panel_.insert(tab->GetHandle());
  }

  MockContextualTasksUiService* GetMockUiService() {
    return static_cast<MockContextualTasksUiService*>(
        ContextualTasksUiServiceFactory::GetForBrowserContext(profile_.get()));
  }

 protected:
  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  content::RenderViewHostTestEnabler rvh_test_enabler_;
#if !BUILDFLAG(IS_ANDROID)
  tabs::TabModel::PreventFeatureInitializationForTesting prevent_;
  BrowserWindowFeatures browser_window_features_;
  std::unique_ptr<TestTabStripModelDelegate> tab_strip_model_delegate_;
  std::unique_ptr<TabStripModel> tab_strip_model_;
#endif
  omnibox::AimEligibilityResponse aim_eligibility_response_;
  std::unique_ptr<NiceMock<MockAimEligibilityService>> aim_eligibility_service_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<NiceMock<MockBrowserWindowInterface>> browser_window_;
  ui::UnownedUserDataHost unowned_user_data_host_;
  std::unique_ptr<MockTabListInterface> tab_list_;
  std::unique_ptr<ui::ScopedUnownedUserData<TabListInterface>>
      tab_list_registration_;
  NiceMock<MockActiveTaskContextProvider> mock_active_task_context_provider_;
  raw_ptr<MockContextualTasksPanelHost> mock_panel_host_ = nullptr;
  raw_ptr<MockContextualTasksService> mock_controller_ = nullptr;
  base::test::ScopedFeatureList feature_list_;
  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_{
      variations::VariationsIdsProvider::Mode::kUseSignedInState};

  std::unique_ptr<ContextualTasksSidePanelCoordinator> coordinator_;

  std::vector<std::unique_ptr<tabs::TabInterface>> tabs_;
  std::vector<std::unique_ptr<content::WebContents>> web_contents_list_;
  std::vector<std::unique_ptr<ui::UnownedUserDataHost>>
      mock_tab_user_data_hosts_;

  // Used by `TrackTabAssociations()`.
  std::map<SessionID, base::Uuid> tab_to_task_;
  std::set<base::Uuid> existing_tasks_;
};

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       OpenSidePanelWillCreateNewTask) {
  // Verify open the side panel with active tab not associated with a task will
  // create a new task.
  EXPECT_CALL(*mock_controller_, CreateTask()).Times(1);
  coordinator_->Show(false,
                     omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ContextualTasksSidePanelCoordinatorTest,
       ShowDoesNotCountSessionsBeforeAnyTooltipAcknowledged) {
  PrefService* prefs = profile_->GetPrefs();
  ASSERT_EQ(prefs->GetInteger(kContextualTasksSessionCountPostOnboarding), -1);

  coordinator_->Show(false,
                     omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);

  EXPECT_EQ(prefs->GetInteger(kContextualTasksSessionCountPostOnboarding), -1);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       ShowCountsSessionsAfterAskGoogleTooltipAcknowledged) {
  PrefService* prefs = profile_->GetPrefs();
  ASSERT_EQ(prefs->GetInteger(kContextualTasksSessionCountPostOnboarding), -1);
  prefs->SetInteger(kContextualTasksAskGTooltipDismissedCount, 1);

  coordinator_->Show(false,
                     omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
  EXPECT_EQ(prefs->GetInteger(kContextualTasksSessionCountPostOnboarding), 1);

  // Two sessions after the acknowledgement reach the default
  // `ContextualTasksPinPromoSessionDelay`.
  coordinator_->Show(false,
                     omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
  EXPECT_EQ(prefs->GetInteger(kContextualTasksSessionCountPostOnboarding), 2);
  EXPECT_GE(prefs->GetInteger(kContextualTasksSessionCountPostOnboarding),
            GetContextualTasksNumSessionsBeforeRequestPinPromo());
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       ShowDoesNotResetSessionCountWhenAskGoogleTooltipAcknowledged) {
  PrefService* prefs = profile_->GetPrefs();
  prefs->SetInteger(kContextualTasksSessionCountPostOnboarding, 3);
  prefs->SetInteger(kContextualTasksAskGTooltipDismissedCount, 1);

  coordinator_->Show(false,
                     omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);

  EXPECT_EQ(prefs->GetInteger(kContextualTasksSessionCountPostOnboarding), 4);
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(ContextualTasksSidePanelCoordinatorTest, GetActiveEntrySource) {
  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  EXPECT_EQ(ContextualTasksPanelController::EntrySource::kOther,
            coordinator_->GetActiveEntrySource());

  coordinator_->Show(false,
                     omnibox::ChromeAimEntryPoint::
                         DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT);

  EXPECT_EQ(ContextualTasksPanelController::EntrySource::kLensOverlay,
            coordinator_->GetActiveEntrySource());

  coordinator_->Show(
      false, omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT,
      /*use_no_animation=*/false, /*open_time_ticks=*/std::nullopt,
      ContextualTasksPanelController::EntrySource::kEphemeralToolbarButton);

  EXPECT_EQ(
      ContextualTasksPanelController::EntrySource::kEphemeralToolbarButton,
      coordinator_->GetActiveEntrySource());

  coordinator_->Show(false,
                     omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);

  EXPECT_EQ(ContextualTasksPanelController::EntrySource::kOther,
            coordinator_->GetActiveEntrySource());

  coordinator_->Show(
      false, omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_AIO_LINK);

  EXPECT_EQ(ContextualTasksPanelController::EntrySource::kAioToCobr,
            coordinator_->GetActiveEntrySource());

  coordinator_->Show(false, omnibox::ChromeAimEntryPoint::
                                DESKTOP_CHROME_PAGE_CONTEXT_MENU_ASK_GOOGLE);

  EXPECT_EQ(ContextualTasksPanelController::EntrySource::kAskGoogle,
            coordinator_->GetActiveEntrySource());

  coordinator_->Show(
      false, omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_ABA_ONRAMP_IPH);

  EXPECT_EQ(ContextualTasksPanelController::EntrySource::kAbaOnRamp,
            coordinator_->GetActiveEntrySource());
}

TEST_F(ContextualTasksSidePanelCoordinatorTest, ShowSidePanelSetsEntryPoint) {
  // The active tab has no task, so the pinned toolbar button starts a new one.
  ContextualTask task(base::Uuid::GenerateRandomV4());
  EXPECT_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillOnce(Return(std::nullopt))
      .WillRepeatedly(Return(task));

  auto* mock_ui_service = static_cast<MockContextualTasksUiService*>(
      ContextualTasksUiServiceFactory::GetForBrowserContext(profile_.get()));
  EXPECT_CALL(*mock_ui_service,
              SetInitialEntryPointForTask(
                  _, omnibox::ChromeAimEntryPoint::
                         DESKTOP_CHROME_COBROWSE_PINNED_TOOLBAR_BUTTON))
      .Times(1);
  coordinator_->Show(false, omnibox::ChromeAimEntryPoint::
                                DESKTOP_CHROME_COBROWSE_PINNED_TOOLBAR_BUTTON);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       ShowSidePanelEphemeralToolbarButtonDoesNotSetEntryPoint) {
  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  auto* mock_ui_service = static_cast<MockContextualTasksUiService*>(
      ContextualTasksUiServiceFactory::GetForBrowserContext(profile_.get()));
  EXPECT_CALL(
      *mock_ui_service,
      SetInitialEntryPointForTask(
          _, omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT))
      .Times(1);
  coordinator_->Show(
      false, omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT,
      /*use_no_animation=*/false, /*open_time_ticks=*/std::nullopt,
      ContextualTasksPanelController::EntrySource::kEphemeralToolbarButton);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest, CloseClearsLocalTabUnderlines) {
  EXPECT_CALL(mock_active_task_context_provider_, ClearAllLocalTabUnderlines())
      .Times(1);
  coordinator_->Close();
}

TEST_F(ContextualTasksSidePanelCoordinatorTest, CloseSidePanelWhenNotEligible) {
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));

  CreateWebContentsForTesting();
  EXPECT_EQ(1u, coordinator_->GetNumberOfActiveTasks());

  // Verify that the side panel is closed when not eligible and cache is empty.
  EXPECT_CALL(*mock_panel_host_,
              Close(ContextualTasksPanelHost::AnimationStyle::kStandard));
  TriggerOnEligibilityChange(false);
  EXPECT_EQ(0u, coordinator_->GetNumberOfActiveTasks());
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       CloseSidePanelDiscardsCacheIfNoEntryPoint) {
  // Pinning V2 is disabled because it also provides an ephemeral entry point.
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeaturesAndParameters(
      {{kContextualTasks, {}},
       {kContextualTasksEphemeralBrandedEntryPoint,
        {{"ContextualTasksEntryPoint", "no-entry-point"}}}},
      {kContextualTasksPinningV2});

  ClearCacheForTesting();

  base::Uuid active_task_id = base::Uuid::GenerateRandomV4();
  CreateCachedWebContentsForTesting(active_task_id, true);

  base::Uuid inactive_task_id = base::Uuid::GenerateRandomV4();
  CreateCachedWebContentsForTesting(inactive_task_id, true);

  tabs::TabInterface* active_tab = tab_list_->GetActiveTab();
  SessionID active_tab_id =
      sessions::SessionTabHelper::IdForTab(active_tab->GetContents());
  ContextualTask active_task(active_task_id);
  active_task.AddThread(Thread(ThreadType::kAiMode, "thread_1", "Title", 1000));
  std::vector<SessionID> active_task_tabs = {active_tab_id};
  EXPECT_CALL(*mock_controller_, GetContextualTaskForTab(active_tab_id))
      .WillRepeatedly(Return(active_task));
  EXPECT_CALL(*mock_controller_, GetTabsAssociatedWithTask(active_task_id))
      .WillRepeatedly([&] { return active_task_tabs; });
  EXPECT_CALL(*mock_controller_,
              DisassociateTabFromTask(active_task_id, active_tab_id))
      .WillOnce([&] { active_task_tabs.clear(); });
  tabs::TabInterface* inactive_tab = CreateMockTab();
  SessionID inactive_tab_id =
      sessions::SessionTabHelper::IdForTab(inactive_tab->GetContents());
  ContextualTask inactive_task(inactive_task_id);

  EXPECT_CALL(*mock_controller_, GetContextualTaskForTab(inactive_tab_id))
      .WillRepeatedly(Return(inactive_task));
  EXPECT_CALL(*mock_controller_, GetTabsAssociatedWithTask(inactive_task_id))
      .WillRepeatedly(Return(std::vector<SessionID>{inactive_tab_id}));

  UpdateWebContentsForActiveTab();
  ASSERT_EQ(coordinator_->GetActiveWebContents(),
            GetWebContentsForTaskForTesting(active_task_id));

  EXPECT_EQ(2u, coordinator_->GetNumberOfActiveTasks());

  EXPECT_CALL(*mock_panel_host_,
              Close(ContextualTasksPanelHost::AnimationStyle::kStandard));
  coordinator_->Close();

  EXPECT_EQ(1u, coordinator_->GetNumberOfActiveTasks());
  EXPECT_EQ(0u, GetNumberOfActiveTasksForTesting(active_task_id));
  EXPECT_EQ(1u, GetNumberOfActiveTasksForTesting(inactive_task_id));
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       CloseSidePanelKeepsCacheIfEntryPointSet) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeaturesAndParameters(
      {{kContextualTasks, {}},
       {kContextualTasksEphemeralBrandedEntryPoint,
        {{"ContextualTasksEntryPoint", "toolbar-ephemeral-branded"}}}},
      {});

  ClearCacheForTesting();

  base::Uuid active_task_id = base::Uuid::GenerateRandomV4();
  CreateCachedWebContentsForTesting(active_task_id, true);

  tabs::TabInterface* active_tab = tab_list_->GetActiveTab();
  SessionID active_tab_id =
      sessions::SessionTabHelper::IdForTab(active_tab->GetContents());
  ContextualTask active_task(active_task_id);
  active_task.AddThread(
      Thread(ThreadType::kAiMode, "thread_123", "Title", 1000));
  EXPECT_CALL(*mock_controller_, GetContextualTaskForTab(active_tab_id))
      .WillRepeatedly(Return(active_task));
  EXPECT_CALL(*mock_controller_, GetTabsAssociatedWithTask(active_task_id))
      .WillRepeatedly(Return(std::vector<SessionID>{active_tab_id}));

  UpdateWebContentsForActiveTab();
  ASSERT_EQ(coordinator_->GetActiveWebContents(),
            GetWebContentsForTaskForTesting(active_task_id));

  EXPECT_EQ(1u, coordinator_->GetNumberOfActiveTasks());

  EXPECT_CALL(*mock_panel_host_,
              Close(ContextualTasksPanelHost::AnimationStyle::kStandard));
  coordinator_->Close();

  EXPECT_EQ(1u, coordinator_->GetNumberOfActiveTasks());
  EXPECT_EQ(1u, GetNumberOfActiveTasksForTesting(active_task_id));
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ContextualTasksSidePanelCoordinatorTest,
       ShowSidePanelLaunchesSurveyArm1) {
  feature_list_.InitAndEnableFeatureWithParameters(
      kContextualTasks,
      {{"ContextualTasksExpandButtonOptions", "side-panel-expand-button"}});
  base::test::ScopedFeatureList survey_feature_list;
  survey_feature_list.InitAndEnableFeature(
      features::kHappinessTrackingSurveysForDesktopNextPanel);
  profile_->GetPrefs()->SetInteger(prefs::kContextualTasksNextPanelOpenCount,
                                   1);

  auto* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetForProfile(profile_.get(), true));

  EXPECT_CALL(*mock_hats_service,
              LaunchDelayedSurvey(
                  kHatsSurveyTriggerNextPanel, 90000, testing::_,
                  testing::Contains(testing::Pair("Experiment ID", "Arm 1"))))
      .Times(1);

  coordinator_->Show(false,
                     omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       ShowSidePanelLaunchesSurveyArm5) {
  feature_list_.InitAndEnableFeatureWithParameters(
      kContextualTasks,
      {{"ContextualTasksExpandButtonOptions", "toolbar-close-button"}});
  // Arm 5 has no ephemeral entry point, so turn off both ways of enabling it.
  base::test::ScopedFeatureList survey_feature_list;
  survey_feature_list.InitWithFeaturesAndParameters(
      {{features::kHappinessTrackingSurveysForDesktopNextPanel, {}},
       {kContextualTasksEphemeralBrandedEntryPoint,
        {{"ContextualTasksEntryPoint", "no-entry-point"}}}},
      {kContextualTasksPinningV2});
  profile_->GetPrefs()->SetInteger(prefs::kContextualTasksNextPanelOpenCount,
                                   1);

  auto* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetForProfile(profile_.get(), true));

  EXPECT_CALL(*mock_hats_service,
              LaunchDelayedSurvey(
                  kHatsSurveyTriggerNextPanel, 90000, testing::_,
                  testing::Contains(testing::Pair("Experiment ID", "Arm 5"))))
      .Times(1);

  coordinator_->Show(false,
                     omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
}
#endif

TEST_F(ContextualTasksSidePanelCoordinatorTest, CleanUpUnusedWebContents) {
  // Clear any tasks from SetUp.
  ClearCacheForTesting();

  // Ensure mock_controller handles any task_id or tab_id by default.
  EXPECT_CALL(*mock_controller_, GetTabsAssociatedWithTask(_))
      .WillRepeatedly(Return(std::vector<SessionID>{}));
  EXPECT_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillRepeatedly(Return(std::nullopt));

  // task_id1: Not associated with any tab. Should be cleaned up immediately.
  base::Uuid task_id1 = base::Uuid::GenerateRandomV4();
  CreateCachedWebContentsForTesting(task_id1, false);

  // task_id2: Associated with the active tab's web contents.
  base::Uuid task_id2 = base::Uuid::GenerateRandomV4();
  CreateCachedWebContentsForTesting(task_id2, true);

  // Ensure the coordinator knows task_id2 is associated with the active tab.
  tabs::TabInterface* active_tab = tab_list_->GetActiveTab();
  SessionID active_tab_id =
      sessions::SessionTabHelper::IdForTab(active_tab->GetContents());
  EXPECT_CALL(*mock_controller_, GetContextualTaskForTab(active_tab_id))
      .WillRepeatedly(Return(ContextualTask(task_id2)));
  EXPECT_CALL(*mock_controller_, GetTabsAssociatedWithTask(task_id2))
      .WillRepeatedly(Return(std::vector<SessionID>{active_tab_id}));

  // Ensure the coordinator knows task_id2 is the active one.
  UpdateWebContentsForActiveTab();
  ASSERT_EQ(coordinator_->GetActiveWebContents(),
            GetWebContentsForTaskForTesting(task_id2));

  EXPECT_EQ(2u, coordinator_->GetNumberOfActiveTasks());

  // 1. Clean up task_id1 immediately (no associated tabs).
  CleanUpUnusedWebContents();
  EXPECT_EQ(1u, coordinator_->GetNumberOfActiveTasks());
  EXPECT_EQ(0u, GetNumberOfActiveTasksForTesting(task_id1));

  // 2. task_id2 should STILL be there because it's active.
  EXPECT_EQ(1u, GetNumberOfActiveTasksForTesting(task_id2));
}

TEST_F(ContextualTasksSidePanelCoordinatorTest, OpenInZeroStateCreatesNewTask) {
  ContextualTask old_task(base::Uuid::GenerateRandomV4());
  tabs::TabInterface* active_tab = tab_list_->GetActiveTab();
  SessionID active_tab_id =
      sessions::SessionTabHelper::IdForTab(active_tab->GetContents());

  // Setup: The active tab is currently associated with old_task.
  EXPECT_CALL(*mock_controller_, GetContextualTaskForTab(active_tab_id))
      .WillOnce(Return(old_task))
      .WillRepeatedly(Return(std::nullopt));
  EXPECT_CALL(*mock_controller_,
              GetTabsAssociatedWithTask(old_task.GetTaskId()))
      .WillRepeatedly(Return(std::vector<SessionID>{active_tab_id}));

  EXPECT_CALL(*mock_controller_,
              DisassociateTabFromTask(old_task.GetTaskId(), active_tab_id))
      .Times(1);
  EXPECT_CALL(*mock_controller_, CreateTask()).Times(1);

  coordinator_->OpenInZeroState();
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       CloseZeroStateTaskDisassociatesTabWhenEphemeralBranded) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kContextualTasksEphemeralBrandedEntryPoint,
      {{"ContextualTasksEntryPoint", "toolbar-ephemeral-branded"}});

  ContextualTask zero_state_task(base::Uuid::GenerateRandomV4());
  tabs::TabInterface* active_tab = tab_list_->GetActiveTab();
  SessionID active_tab_id =
      sessions::SessionTabHelper::IdForTab(active_tab->GetContents());

  EXPECT_CALL(*mock_controller_, GetContextualTaskForTab(active_tab_id))
      .WillRepeatedly(Return(zero_state_task));
  EXPECT_CALL(*mock_controller_,
              GetTabsAssociatedWithTask(zero_state_task.GetTaskId()))
      .WillRepeatedly(Return(std::vector<SessionID>{active_tab_id}));

  EXPECT_CALL(
      *mock_controller_,
      DisassociateTabFromTask(zero_state_task.GetTaskId(), active_tab_id))
      .Times(1);

  coordinator_->Close();
}

TEST_F(
    ContextualTasksSidePanelCoordinatorTest,
    CloseZeroStateTaskWithUnsubmittedInputPreservesTabWhenEphemeralBranded) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kContextualTasksEphemeralBrandedEntryPoint,
      {{"ContextualTasksEntryPoint", "toolbar-ephemeral-branded"}});

  ContextualTask zero_state_task(base::Uuid::GenerateRandomV4());
  CreateCachedWebContentsWithUrlForTesting(
      zero_state_task.GetTaskId(), /*is_open=*/true, GURL(kAimZeroStateUrl));
  content::WebContents* zero_state_wc =
      GetWebContentsForTaskForTesting(zero_state_task.GetTaskId());
  mock_panel_host_->SetWebContents(zero_state_wc);
  ContextualTasksWebContentsUserData::GetOrCreateForWebContents(zero_state_wc)
      ->set_has_unsubmitted_query(true);

  tabs::TabInterface* active_tab = tab_list_->GetActiveTab();
  SessionID active_tab_id =
      sessions::SessionTabHelper::IdForTab(active_tab->GetContents());

  EXPECT_CALL(*mock_controller_, GetContextualTaskForTab(active_tab_id))
      .WillRepeatedly(Return(zero_state_task));
  EXPECT_CALL(*mock_controller_,
              GetTabsAssociatedWithTask(zero_state_task.GetTaskId()))
      .WillRepeatedly(Return(std::vector<SessionID>{active_tab_id}));

  EXPECT_CALL(
      *mock_controller_,
      DisassociateTabFromTask(zero_state_task.GetTaskId(), active_tab_id))
      .Times(0);

  coordinator_->Close();
  EXPECT_EQ(1u, GetNumberOfActiveTasksForTesting(zero_state_task.GetTaskId()));
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       CloseZeroStateTaskDisassociatesTabInIncognitoWhenEphemeralBranded) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kContextualTasksEphemeralBrandedEntryPoint,
      {{"ContextualTasksEntryPoint", "toolbar-ephemeral-branded"}});

  Profile* otr_profile =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ON_CALL(*browser_window_, GetProfile()).WillByDefault(Return(otr_profile));

  ContextualTask zero_state_task(base::Uuid::GenerateRandomV4());
  tabs::TabInterface* active_tab = tab_list_->GetActiveTab();
  SessionID active_tab_id =
      sessions::SessionTabHelper::IdForTab(active_tab->GetContents());

  EXPECT_CALL(*mock_controller_, GetContextualTaskForTab(active_tab_id))
      .WillRepeatedly(Return(zero_state_task));
  EXPECT_CALL(*mock_controller_,
              GetTabsAssociatedWithTask(zero_state_task.GetTaskId()))
      .WillRepeatedly(Return(std::vector<SessionID>{active_tab_id}));

  EXPECT_CALL(
      *mock_controller_,
      DisassociateTabFromTask(zero_state_task.GetTaskId(), active_tab_id))
      .Times(1);

  coordinator_->Close();
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       CloseZeroStateTaskDisassociatesTabWhenNotEphemeralBranded) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kContextualTasksEphemeralBrandedEntryPoint,
      {{"ContextualTasksEntryPoint", "no-entry-point"}});

  ContextualTask zero_state_task(base::Uuid::GenerateRandomV4());
  tabs::TabInterface* active_tab = tab_list_->GetActiveTab();
  SessionID active_tab_id =
      sessions::SessionTabHelper::IdForTab(active_tab->GetContents());

  EXPECT_CALL(*mock_controller_, GetContextualTaskForTab(active_tab_id))
      .WillRepeatedly(Return(zero_state_task));
  EXPECT_CALL(*mock_controller_,
              GetTabsAssociatedWithTask(zero_state_task.GetTaskId()))
      .WillRepeatedly(Return(std::vector<SessionID>{active_tab_id}));

  EXPECT_CALL(
      *mock_controller_,
      DisassociateTabFromTask(zero_state_task.GetTaskId(), active_tab_id))
      .Times(1);

  coordinator_->Close();
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       CloseTaskWithThreadPreservesTab) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kContextualTasksEphemeralBrandedEntryPoint,
      {{"ContextualTasksEntryPoint", "toolbar-ephemeral-branded"}});

  ContextualTask thread_task(base::Uuid::GenerateRandomV4());
  thread_task.AddThread(
      Thread(ThreadType::kAiMode, "thread_123", "Title", 1000));
  tabs::TabInterface* active_tab = tab_list_->GetActiveTab();
  SessionID active_tab_id =
      sessions::SessionTabHelper::IdForTab(active_tab->GetContents());

  EXPECT_CALL(*mock_controller_, GetContextualTaskForTab(active_tab_id))
      .WillRepeatedly(Return(thread_task));
  EXPECT_CALL(*mock_controller_,
              GetTabsAssociatedWithTask(thread_task.GetTaskId()))
      .WillRepeatedly(Return(std::vector<SessionID>{active_tab_id}));

  EXPECT_CALL(*mock_controller_,
              DisassociateTabFromTask(thread_task.GetTaskId(), active_tab_id))
      .Times(0);

  coordinator_->Close();
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       Close_ScopedToTab_DisassociatesOnlyActiveTab) {
  base::test::ScopedFeatureList feature_list(kContextualTasksSidePanelTabState);

  ContextualTask task(base::Uuid::GenerateRandomV4());
  tabs::TabInterface* tab_a = tab_list_->GetActiveTab();
  tabs::TabInterface* tab_b = CreateMockTab();
  SessionID tab_a_id =
      sessions::SessionTabHelper::IdForTab(tab_a->GetContents());
  SessionID tab_b_id =
      sessions::SessionTabHelper::IdForTab(tab_b->GetContents());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(task.GetTaskId()))
      .WillByDefault(Return(std::vector<SessionID>{tab_a_id, tab_b_id}));
  CreateCachedWebContentsForTesting(task.GetTaskId(), /*is_open=*/true);
  SetActiveTab(tab_b);
  UpdateWebContentsForActiveTab();

  EXPECT_CALL(*mock_controller_,
              DisassociateTabFromTask(task.GetTaskId(), tab_b_id))
      .Times(1);
  EXPECT_CALL(*mock_controller_,
              DisassociateTabFromTask(task.GetTaskId(), tab_a_id))
      .Times(0);

  coordinator_->Close();

  // The panel stays open on the other tab of the task.
  SetActiveTab(tab_a);
  EXPECT_TRUE(ShouldBeOpen());
  EXPECT_EQ(1u, GetNumberOfActiveTasksForTesting(task.GetTaskId()));
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       Close_ScopedToTab_EphemeralBranded_ClosesPanelOnlyOnActiveTab) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{kContextualTasksSidePanelTabState, {}},
       {kContextualTasksEphemeralBrandedEntryPoint,
        {{"ContextualTasksEntryPoint", "toolbar-ephemeral-branded"}}}},
      {});

  ContextualTask task(base::Uuid::GenerateRandomV4());
  task.AddThread(Thread(ThreadType::kAiMode, "thread_123", "Title", 1000));
  tabs::TabInterface* tab_a = tab_list_->GetActiveTab();
  tabs::TabInterface* tab_b = CreateMockTab();
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(task.GetTaskId()))
      .WillByDefault(Return(std::vector<SessionID>{
          sessions::SessionTabHelper::IdForTab(tab_a->GetContents()),
          sessions::SessionTabHelper::IdForTab(tab_b->GetContents())}));
  CreateCachedWebContentsForTesting(task.GetTaskId(), /*is_open=*/true);
  SetActiveTab(tab_b);
  UpdateWebContentsForActiveTab();

  // Tabs stay associated with the task so that the ephemeral button can
  // resume the thread.
  EXPECT_CALL(*mock_controller_, DisassociateTabFromTask(_, _)).Times(0);

  coordinator_->Close();
  EXPECT_FALSE(ShouldBeOpen());

  // The panel stays open on the other tab of the task.
  SetActiveTab(tab_a);
  EXPECT_TRUE(ShouldBeOpen());

  // Reopening the panel on the tab from the ephemeral toolbar button resumes
  // the same task.
  SetActiveTab(tab_b);
  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT,
      /*use_no_animation=*/false, /*open_time_ticks=*/std::nullopt,
      ContextualTasksPanelController::EntrySource::kEphemeralToolbarButton);
  EXPECT_TRUE(ShouldBeOpen());
  EXPECT_EQ(1u, GetNumberOfActiveTasksForTesting(task.GetTaskId()));
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       Close_ScopedToTab_EndsSessionWhenClosedOnLastTab) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{kContextualTasksSidePanelTabState, {}},
       {kContextualTasksEphemeralBrandedEntryPoint,
        {{"ContextualTasksEntryPoint", "toolbar-ephemeral-branded"}}}},
      {});
  base::HistogramTester histogram_tester;

  ContextualTask task(base::Uuid::GenerateRandomV4());
  task.AddThread(Thread(ThreadType::kAiMode, "thread_123", "Title", 1000));
  tabs::TabInterface* tab_a = tab_list_->GetActiveTab();
  tabs::TabInterface* tab_b = CreateMockTab();
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(task.GetTaskId()))
      .WillByDefault(Return(std::vector<SessionID>{
          sessions::SessionTabHelper::IdForTab(tab_a->GetContents()),
          sessions::SessionTabHelper::IdForTab(tab_b->GetContents())}));

  // Open the panel from the ephemeral toolbar button and interact with it.
  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT,
      /*use_no_animation=*/false, /*open_time_ticks=*/std::nullopt,
      ContextualTasksPanelController::EntrySource::kEphemeralToolbarButton);
  coordinator_->OnAiInteraction();

  // Closing the panel on tab A doesn't end the session, since tab B still shows
  // the panel.
  coordinator_->Close();
  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Completed", 0);
  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.EphemeralToolbarButton", 0);

  // Closing the panel on tab B, the last tab that shows it, ends the session.
  SetActiveTab(tab_b);
  UpdateWebContentsForActiveTab();
  coordinator_->Close();
  histogram_tester.ExpectUniqueSample("ContextualTasks.Session.Completed", true,
                                      1);
  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration", 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.EphemeralToolbarButton", 1);
}

TEST_F(
    ContextualTasksSidePanelCoordinatorTest,
    Close_ScopedToTab_ClosedOnAllTabs_KeepsPanelClosedForNewlyAssociatedTab) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{kContextualTasksSidePanelTabState, {}},
       {kContextualTasksEphemeralBrandedEntryPoint,
        {{"ContextualTasksEntryPoint", "toolbar-ephemeral-branded"}}}},
      {});

  ContextualTask task(base::Uuid::GenerateRandomV4());
  tabs::TabInterface* tab_a = tab_list_->GetActiveTab();
  tabs::TabInterface* tab_b = CreateMockTab();
  SessionID tab_a_id =
      sessions::SessionTabHelper::IdForTab(tab_a->GetContents());
  SessionID tab_b_id =
      sessions::SessionTabHelper::IdForTab(tab_b->GetContents());

  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(task.GetTaskId()))
      .WillByDefault(Return(std::vector<SessionID>{tab_a_id}));
  CreateCachedWebContentsForTesting(task.GetTaskId(), /*is_open=*/true);
  SetActiveTab(tab_a);
  UpdateWebContentsForActiveTab();

  // Close the panel on the only associated tab of the task.
  coordinator_->Close();
  EXPECT_FALSE(ShouldBeOpen());

  // If a second tab is later associated with the task while no tab has an open
  // panel, switching to that second tab should keep the panel closed.
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(task.GetTaskId()))
      .WillByDefault(Return(std::vector<SessionID>{tab_a_id, tab_b_id}));
  SetActiveTab(tab_b);
  EXPECT_FALSE(ShouldBeOpen());
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       Close_TabStateDisabled_ClosesPanelOnAllTabsOfTask) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{kContextualTasksEphemeralBrandedEntryPoint,
        {{"ContextualTasksEntryPoint", "toolbar-ephemeral-branded"}}}},
      {kContextualTasksSidePanelTabState});

  ContextualTask task(base::Uuid::GenerateRandomV4());
  tabs::TabInterface* tab_a = tab_list_->GetActiveTab();
  tabs::TabInterface* tab_b = CreateMockTab();
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(task.GetTaskId()))
      .WillByDefault(Return(std::vector<SessionID>{
          sessions::SessionTabHelper::IdForTab(tab_a->GetContents()),
          sessions::SessionTabHelper::IdForTab(tab_b->GetContents())}));
  CreateCachedWebContentsForTesting(task.GetTaskId(), /*is_open=*/true);
  SetActiveTab(tab_b);
  UpdateWebContentsForActiveTab();

  coordinator_->Close();

  SetActiveTab(tab_a);
  EXPECT_FALSE(ShouldBeOpen());
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       OnTaskChanged_ScopedToTab_RebuildsPanelForOtherTabs) {
  base::test::ScopedFeatureList feature_list(kContextualTasksSidePanelTabState);

  ContextualTask old_task(base::Uuid::GenerateRandomV4());
  ContextualTask new_task(base::Uuid::GenerateRandomV4());
  tabs::TabInterface* tab_a = tab_list_->GetActiveTab();
  tabs::TabInterface* tab_b = CreateMockTab();
  SessionID tab_a_id =
      sessions::SessionTabHelper::IdForTab(tab_a->GetContents());
  SessionID tab_b_id =
      sessions::SessionTabHelper::IdForTab(tab_b->GetContents());

  // The thread was changed on tab B, so only tab B moves to the new task.
  ON_CALL(*mock_controller_, GetContextualTaskForTab(tab_a_id))
      .WillByDefault(Return(old_task));
  ON_CALL(*mock_controller_, GetContextualTaskForTab(tab_b_id))
      .WillByDefault(Return(new_task));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(old_task.GetTaskId()))
      .WillByDefault(Return(std::vector<SessionID>{tab_a_id}));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(new_task.GetTaskId()))
      .WillByDefault(Return(std::vector<SessionID>{tab_b_id}));

  CreateCachedWebContentsForTesting(old_task.GetTaskId(), /*is_open=*/true);
  content::WebContents* panel_contents =
      GetWebContentsForTaskForTesting(old_task.GetTaskId());
  SetActiveTab(tab_b);
  coordinator_->OnTaskChanged(panel_contents, new_task.GetTaskId());

  // The panel WebContents moves to the new task with tab B, and tab A's panel
  // is recreated for its thread right away, so that it's ready when tab A
  // becomes active.
  EXPECT_EQ(panel_contents,
            GetWebContentsForTaskForTesting(new_task.GetTaskId()));
  content::WebContents* rebuilt_contents =
      GetWebContentsForTaskForTesting(old_task.GetTaskId());
  ASSERT_TRUE(rebuilt_contents);
  EXPECT_NE(panel_contents, rebuilt_contents);

  SetActiveTab(tab_a);
  coordinator_->OnActiveTabChanged(*tab_list_, tab_a);
  EXPECT_EQ(rebuilt_contents, coordinator_->GetActiveWebContents());
  EXPECT_TRUE(ShouldBeOpen());
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       OnTaskChanged_ScopedToTab_PanelClosedOnOtherTabs_WaitsToRebuildPanel) {
  base::test::ScopedFeatureList feature_list(kContextualTasksSidePanelTabState);

  ContextualTask old_task(base::Uuid::GenerateRandomV4());
  ContextualTask new_task(base::Uuid::GenerateRandomV4());
  tabs::TabInterface* tab_a = tab_list_->GetActiveTab();
  tabs::TabInterface* tab_b = CreateMockTab();
  SessionID tab_a_id =
      sessions::SessionTabHelper::IdForTab(tab_a->GetContents());
  SessionID tab_b_id =
      sessions::SessionTabHelper::IdForTab(tab_b->GetContents());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(tab_a_id))
      .WillByDefault(Return(old_task));
  ON_CALL(*mock_controller_, GetContextualTaskForTab(tab_b_id))
      .WillByDefault(Return(new_task));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(old_task.GetTaskId()))
      .WillByDefault(Return(std::vector<SessionID>{tab_a_id}));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(new_task.GetTaskId()))
      .WillByDefault(Return(std::vector<SessionID>{tab_b_id}));

  CreateCachedWebContentsForTesting(old_task.GetTaskId(), /*is_open=*/true);
  content::WebContents* panel_contents =
      GetWebContentsForTaskForTesting(old_task.GetTaskId());
  SetPanelClosedOnTab(tab_a);
  SetActiveTab(tab_b);
  coordinator_->OnTaskChanged(panel_contents, new_task.GetTaskId());

  // Tab A closed the panel, so its panel isn't recreated until it's reopened.
  EXPECT_EQ(0u, GetNumberOfActiveTasksForTesting(old_task.GetTaskId()));
  SetActiveTab(tab_a);
  coordinator_->OnActiveTabChanged(*tab_list_, tab_a);
  EXPECT_EQ(0u, GetNumberOfActiveTasksForTesting(old_task.GetTaskId()));
  EXPECT_FALSE(ShouldBeOpen());
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       OnTaskChanged_TabStateDisabled_DoesNotRebuildPanel) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kContextualTasksSidePanelTabState);

  ContextualTask old_task(base::Uuid::GenerateRandomV4());
  ContextualTask new_task(base::Uuid::GenerateRandomV4());
  tabs::TabInterface* tab_a = tab_list_->GetActiveTab();
  tabs::TabInterface* tab_b = CreateMockTab();
  SessionID tab_a_id =
      sessions::SessionTabHelper::IdForTab(tab_a->GetContents());
  SessionID tab_b_id =
      sessions::SessionTabHelper::IdForTab(tab_b->GetContents());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(tab_a_id))
      .WillByDefault(Return(old_task));
  ON_CALL(*mock_controller_, GetContextualTaskForTab(tab_b_id))
      .WillByDefault(Return(new_task));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(old_task.GetTaskId()))
      .WillByDefault(Return(std::vector<SessionID>{tab_a_id}));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(new_task.GetTaskId()))
      .WillByDefault(Return(std::vector<SessionID>{tab_b_id}));

  CreateCachedWebContentsForTesting(old_task.GetTaskId(), /*is_open=*/true);
  content::WebContents* panel_contents =
      GetWebContentsForTaskForTesting(old_task.GetTaskId());
  SetActiveTab(tab_b);
  coordinator_->OnTaskChanged(panel_contents, new_task.GetTaskId());

  SetActiveTab(tab_a);
  coordinator_->OnActiveTabChanged(*tab_list_, tab_a);
  EXPECT_EQ(0u, GetNumberOfActiveTasksForTesting(old_task.GetTaskId()));
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       OnTaskChanged_ScopedToTab_Rearchitecture_RebuildsPanelWithThreadUrl) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({kContextualTasksSidePanelTabState,
                                 kContextualTasksSidePanelRearchitecture},
                                {});

  ContextualTask old_task(base::Uuid::GenerateRandomV4());
  ContextualTask new_task(base::Uuid::GenerateRandomV4());
  tabs::TabInterface* tab_a = tab_list_->GetActiveTab();
  tabs::TabInterface* tab_b = CreateMockTab();
  SessionID tab_a_id =
      sessions::SessionTabHelper::IdForTab(tab_a->GetContents());
  SessionID tab_b_id =
      sessions::SessionTabHelper::IdForTab(tab_b->GetContents());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(tab_a_id))
      .WillByDefault(Return(old_task));
  ON_CALL(*mock_controller_, GetContextualTaskForTab(tab_b_id))
      .WillByDefault(Return(new_task));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(old_task.GetTaskId()))
      .WillByDefault(Return(std::vector<SessionID>{tab_a_id}));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(new_task.GetTaskId()))
      .WillByDefault(Return(std::vector<SessionID>{tab_b_id}));
  const GURL thread_url(base::StrCat({kAimZeroStateUrl, "&mtid=thread1"}));
  ON_CALL(*mock_controller_,
          GetThreadUrlFromTaskId(old_task.GetTaskId(), _, _, _))
      .WillByDefault([thread_url](const base::Uuid&, const std::string&,
                                  omnibox::ChromeAimEntryPoint,
                                  base::OnceCallback<void(GURL)> callback) {
        std::move(callback).Run(thread_url);
      });

  // The panel shows the old task's WebContents when the thread is changed.
  CreateCachedWebContentsForTesting(old_task.GetTaskId(), /*is_open=*/true);
  content::WebContents* panel_contents =
      GetWebContentsForTaskForTesting(old_task.GetTaskId());
  UpdateWebContentsForActiveTab();
  ASSERT_EQ(panel_contents, coordinator_->GetActiveWebContents());
  SetActiveTab(tab_b);
  coordinator_->OnTaskChanged(panel_contents, new_task.GetTaskId());

  // The panel WebContents moves to the new task with tab B, and tab A's panel
  // is recreated right away and loads its thread directly.
  EXPECT_EQ(panel_contents,
            GetWebContentsForTaskForTesting(new_task.GetTaskId()));
  content::WebContents* rebuilt_contents =
      GetWebContentsForTaskForTesting(old_task.GetTaskId());
  ASSERT_TRUE(rebuilt_contents);
  EXPECT_NE(panel_contents, rebuilt_contents);
  EXPECT_TRUE(
      ContextualTasksPanelThreadObserver::FromWebContents(rebuilt_contents));
  std::string thread_id;
  EXPECT_TRUE(net::GetValueForKeyInQuery(rebuilt_contents->GetVisibleURL(),
                                         "mtid", &thread_id));
  EXPECT_EQ("thread1", thread_id);

  SetActiveTab(tab_a);
  coordinator_->OnActiveTabChanged(*tab_list_, tab_a);
  EXPECT_EQ(rebuilt_contents, coordinator_->GetActiveWebContents());
  EXPECT_TRUE(ShouldBeOpen());
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       MoveActiveTabToNewThreadIfShared_MovesOnlyActiveTab) {
  base::test::ScopedFeatureList feature_list(kContextualTasksSidePanelTabState);

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ContextualTask new_task(base::Uuid::GenerateRandomV4());
  tabs::TabInterface* tab_a = tab_list_->GetActiveTab();
  tabs::TabInterface* tab_b = CreateMockTab();
  SessionID tab_a_id =
      sessions::SessionTabHelper::IdForTab(tab_a->GetContents());
  SessionID tab_b_id =
      sessions::SessionTabHelper::IdForTab(tab_b->GetContents());

  // Track the tab associations so that the coordinator sees tab B move.
  std::map<SessionID, base::Uuid> tab_to_task = {{tab_a_id, task.GetTaskId()},
                                                 {tab_b_id, task.GetTaskId()}};
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(
          [&tab_to_task](SessionID tab_id) -> std::optional<ContextualTask> {
            auto it = tab_to_task.find(tab_id);
            if (it == tab_to_task.end()) {
              return std::nullopt;
            }
            return ContextualTask(it->second);
          });
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(_))
      .WillByDefault([&tab_to_task](const base::Uuid& task_id) {
        std::vector<SessionID> tab_ids;
        for (const auto& [tab_id, associated_task_id] : tab_to_task) {
          if (associated_task_id == task_id) {
            tab_ids.push_back(tab_id);
          }
        }
        return tab_ids;
      });
  ON_CALL(*mock_controller_, DisassociateTabFromTask(_, _))
      .WillByDefault(
          [&tab_to_task](const base::Uuid& task_id, SessionID tab_id) {
            tab_to_task.erase(tab_id);
          });
  ON_CALL(*mock_controller_, AssociateTabWithTask(_, _))
      .WillByDefault(
          [&tab_to_task](const base::Uuid& task_id, SessionID tab_id) {
            tab_to_task[tab_id] = task_id;
          });
  ON_CALL(*mock_controller_, CreateTask()).WillByDefault(Return(new_task));

  CreateCachedWebContentsForTesting(task.GetTaskId(), /*is_open=*/true);
  content::WebContents* panel_contents =
      GetWebContentsForTaskForTesting(task.GetTaskId());
  SetActiveTab(tab_b);
  UpdateWebContentsForActiveTab();

  EXPECT_TRUE(coordinator_->MoveActiveTabToNewThreadIfShared());

  // Tab B moves to the new task with its own panel `WebContents`, while tab A
  // keeps the existing panel `WebContents` and its thread.
  EXPECT_EQ(new_task.GetTaskId(), tab_to_task[tab_b_id]);
  EXPECT_EQ(task.GetTaskId(), tab_to_task[tab_a_id]);
  content::WebContents* new_panel_contents =
      GetWebContentsForTaskForTesting(new_task.GetTaskId());
  ASSERT_TRUE(new_panel_contents);
  EXPECT_NE(panel_contents, new_panel_contents);
  EXPECT_EQ(new_panel_contents, coordinator_->GetActiveWebContents());
  EXPECT_EQ(panel_contents, GetWebContentsForTaskForTesting(task.GetTaskId()));
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       MoveActiveTabToNewThreadIfShared_PanelClosedOnActiveTab_ReturnsFalse) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{kContextualTasksSidePanelTabState, {}},
       {kContextualTasksEphemeralBrandedEntryPoint,
        {{"ContextualTasksEntryPoint", "toolbar-ephemeral-branded"}}}},
      {});

  ContextualTask task(base::Uuid::GenerateRandomV4());
  task.AddThread(Thread(ThreadType::kAiMode, "thread_123", "Title", 1000));
  tabs::TabInterface* tab_a = tab_list_->GetActiveTab();
  tabs::TabInterface* tab_b = CreateMockTab();
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(task.GetTaskId()))
      .WillByDefault(Return(std::vector<SessionID>{
          sessions::SessionTabHelper::IdForTab(tab_a->GetContents()),
          sessions::SessionTabHelper::IdForTab(tab_b->GetContents())}));
  CreateCachedWebContentsForTesting(task.GetTaskId(), /*is_open=*/true);
  SetActiveTab(tab_b);
  UpdateWebContentsForActiveTab();
  coordinator_->Close();
  ASSERT_FALSE(ShouldBeOpen());

  EXPECT_CALL(*mock_controller_, DisassociateTabFromTask(_, _)).Times(0);
  EXPECT_CALL(*mock_controller_, CreateTask()).Times(0);

  EXPECT_FALSE(coordinator_->MoveActiveTabToNewThreadIfShared());
  EXPECT_FALSE(ShouldBeOpen());
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       MoveActiveTabToNewThreadIfShared_NotShared_ReturnsFalse) {
  base::test::ScopedFeatureList feature_list(kContextualTasksSidePanelTabState);

  ContextualTask task(base::Uuid::GenerateRandomV4());
  tabs::TabInterface* tab_a = tab_list_->GetActiveTab();
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(task.GetTaskId()))
      .WillByDefault(Return(std::vector<SessionID>{
          sessions::SessionTabHelper::IdForTab(tab_a->GetContents())}));
  CreateCachedWebContentsForTesting(task.GetTaskId(), /*is_open=*/true);

  EXPECT_CALL(*mock_controller_, DisassociateTabFromTask(_, _)).Times(0);
  EXPECT_CALL(*mock_controller_, CreateTask()).Times(0);

  EXPECT_FALSE(coordinator_->MoveActiveTabToNewThreadIfShared());
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       GetTabRestoreData_PanelOpen_SavesTask) {
  base::test::ScopedFeatureList feature_list(kContextualTasksSidePanelTabState);

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));
  CreateCachedWebContentsForTesting(task.GetTaskId(), /*is_open=*/true);

  std::map<std::string, std::string> data =
      coordinator_->GetTabRestoreData(tab_list_->GetActiveTab());
  EXPECT_EQ(task.GetTaskId().AsLowercaseString(),
            data[ContextualTasksTabRestoreData::kTaskIdKey]);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       GetTabRestoreData_Rearchitecture_SavesThreadUrl) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({kContextualTasksSidePanelTabState,
                                 kContextualTasksSidePanelRearchitecture},
                                {});

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));
  CreateCachedWebContentsForTesting(task.GetTaskId(), /*is_open=*/true);
  const GURL thread_url("https://g.ai/search?udm=50&mtid=thread1");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      GetWebContentsForTaskForTesting(task.GetTaskId()), thread_url);

  // The rearchitecture panel shows the thread's AI page directly.
  std::map<std::string, std::string> data =
      coordinator_->GetTabRestoreData(tab_list_->GetActiveTab());
  EXPECT_EQ(task.GetTaskId().AsLowercaseString(),
            data[ContextualTasksTabRestoreData::kTaskIdKey]);
  EXPECT_EQ(thread_url.spec(),
            data[ContextualTasksTabRestoreData::kThreadUrlKey]);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       GetTabRestoreData_PanelClosedOnTab_SavesNothing) {
  base::test::ScopedFeatureList feature_list(kContextualTasksSidePanelTabState);

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));
  CreateCachedWebContentsForTesting(task.GetTaskId(), /*is_open=*/true);
  SetPanelClosedOnTab(tab_list_->GetActiveTab());

  EXPECT_TRUE(
      coordinator_->GetTabRestoreData(tab_list_->GetActiveTab()).empty());
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       GetTabRestoreData_TabStateDisabled_SavesNothing) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kContextualTasksSidePanelTabState);

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));
  CreateCachedWebContentsForTesting(task.GetTaskId(), /*is_open=*/true);

  EXPECT_TRUE(
      coordinator_->GetTabRestoreData(tab_list_->GetActiveTab()).empty());
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       GetTabRestoreData_ReopenedTabNotActivated_SavesTaskAndThreadUrl) {
  base::test::ScopedFeatureList feature_list(kContextualTasksSidePanelTabState);
  TrackTabAssociations();
  ContextualTask task(base::Uuid::GenerateRandomV4());
  existing_tasks_.insert(task.GetTaskId());
  const GURL thread_url("https://g.ai/search?udm=50&mtid=thread1");

  // Reopen a tab in the background, so that its panel isn't recreated yet.
  tabs::TabInterface* restored_tab = CreateMockTab();
  SetTabRestoreData(restored_tab, task.GetTaskId(), thread_url);
  coordinator_->OnTabAdded(*tab_list_, restored_tab, /*index=*/1);
  ASSERT_FALSE(GetWebContentsForTaskForTesting(task.GetTaskId()));

  // Closing the tab again still saves its open panel.
  std::map<std::string, std::string> data =
      coordinator_->GetTabRestoreData(restored_tab);
  EXPECT_EQ(task.GetTaskId().AsLowercaseString(),
            data[ContextualTasksTabRestoreData::kTaskIdKey]);
  EXPECT_EQ(thread_url.spec(),
            data[ContextualTasksTabRestoreData::kThreadUrlKey]);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       GetTabRestoreData_RecreatedPanelNotLoaded_SavesRestoredUrl) {
  base::test::ScopedFeatureList feature_list(kContextualTasksSidePanelTabState);
  TrackTabAssociations();
  ContextualTask task(base::Uuid::GenerateRandomV4());
  existing_tasks_.insert(task.GetTaskId());
  const GURL thread_url("https://g.ai/search?udm=50&mtid=thread1");

  // Reopen a tab, so that its panel is recreated with the saved page.
  tabs::TabInterface* restored_tab = CreateMockTab();
  SetTabRestoreData(restored_tab, task.GetTaskId(), thread_url);
  coordinator_->OnTabAdded(*tab_list_, restored_tab, /*index=*/1);
  SetActiveTab(restored_tab);
  coordinator_->OnActiveTabChanged(*tab_list_, restored_tab);
  ASSERT_TRUE(GetWebContentsForTaskForTesting(task.GetTaskId()));

  // Closing the tab again before the panel loads the page still saves it.
  std::map<std::string, std::string> data =
      coordinator_->GetTabRestoreData(restored_tab);
  EXPECT_EQ(task.GetTaskId().AsLowercaseString(),
            data[ContextualTasksTabRestoreData::kTaskIdKey]);
  EXPECT_EQ(thread_url.spec(),
            data[ContextualTasksTabRestoreData::kThreadUrlKey]);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       OnTabAdded_RestoredTab_RejoinsTaskAndRebuildsPanel) {
  base::test::ScopedFeatureList feature_list(kContextualTasksSidePanelTabState);
  TrackTabAssociations();
  ContextualTask task(base::Uuid::GenerateRandomV4());
  existing_tasks_.insert(task.GetTaskId());

  tabs::TabInterface* restored_tab = CreateMockTab();
  SetTabRestoreData(restored_tab, task.GetTaskId(), GURL());
  coordinator_->OnTabAdded(*tab_list_, restored_tab, /*index=*/1);

  // The reopened tab rejoins its task.
  SessionID restored_tab_id =
      sessions::SessionTabHelper::IdForTab(restored_tab->GetContents());
  EXPECT_EQ(task.GetTaskId(), tab_to_task_[restored_tab_id]);
  EXPECT_FALSE(ContextualTasksTabRestoreData::FromWebContents(
      restored_tab->GetContents()));

  // The panel is recreated when the reopened tab becomes active.
  SetActiveTab(restored_tab);
  coordinator_->OnActiveTabChanged(*tab_list_, restored_tab);
  content::WebContents* panel_contents =
      GetWebContentsForTaskForTesting(task.GetTaskId());
  ASSERT_TRUE(panel_contents);
  EXPECT_EQ(panel_contents, coordinator_->GetActiveWebContents());
  EXPECT_TRUE(ShouldBeOpen());
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       OnTabAdded_RestoredTab_TaskDeleted_CreatesTaskForThread) {
  base::test::ScopedFeatureList feature_list(kContextualTasksSidePanelTabState);
  TrackTabAssociations();
  const base::Uuid deleted_task_id = base::Uuid::GenerateRandomV4();
  ContextualTask new_task(base::Uuid::GenerateRandomV4());
  existing_tasks_.insert(new_task.GetTaskId());
  const GURL thread_url("https://g.ai/search?udm=50&mtid=thread1");
  EXPECT_CALL(*mock_controller_, CreateTaskFromUrl(thread_url))
      .WillOnce(Return(new_task));

  tabs::TabInterface* restored_tab = CreateMockTab();
  SetTabRestoreData(restored_tab, deleted_task_id, thread_url);
  coordinator_->OnTabAdded(*tab_list_, restored_tab, /*index=*/1);

  // The task was deleted when the tab closed, so the reopened tab gets a new
  // task whose panel loads the saved thread.
  SessionID restored_tab_id =
      sessions::SessionTabHelper::IdForTab(restored_tab->GetContents());
  EXPECT_EQ(new_task.GetTaskId(), tab_to_task_[restored_tab_id]);
  EXPECT_EQ(thread_url, ContextualTasksUiServiceFactory::GetForBrowserContext(
                            profile_.get())
                            ->GetCreationUrlForTask(new_task.GetTaskId()));

  SetActiveTab(restored_tab);
  coordinator_->OnActiveTabChanged(*tab_list_, restored_tab);
  EXPECT_TRUE(GetWebContentsForTaskForTesting(new_task.GetTaskId()));
  EXPECT_TRUE(ShouldBeOpen());
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       OnTabAdded_RestoredTab_TaskDeleted_CreatesTaskForLensSearch) {
  base::test::ScopedFeatureList feature_list(kContextualTasksSidePanelTabState);
  TrackTabAssociations();
  ContextualTask new_task(base::Uuid::GenerateRandomV4());
  existing_tasks_.insert(new_task.GetTaskId());
  const GURL lens_url("https://www.google.com/search?lns_mode=un&q=dog");
  ON_CALL(*GetMockUiService(), IsRestorableSidePanelUrl(lens_url))
      .WillByDefault(Return(true));
  EXPECT_CALL(*mock_controller_, CreateTaskFromUrl(lens_url))
      .WillOnce(Return(new_task));

  tabs::TabInterface* restored_tab = CreateMockTab();
  SetTabRestoreData(restored_tab, base::Uuid::GenerateRandomV4(), lens_url);
  coordinator_->OnTabAdded(*tab_list_, restored_tab, /*index=*/1);

  // The side panel can show search results pages like a Lens search, so the
  // reopened tab gets a new task whose panel loads the saved page.
  SessionID restored_tab_id =
      sessions::SessionTabHelper::IdForTab(restored_tab->GetContents());
  EXPECT_EQ(new_task.GetTaskId(), tab_to_task_[restored_tab_id]);
  EXPECT_EQ(lens_url,
            GetMockUiService()->GetCreationUrlForTask(new_task.GetTaskId()));
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       OnTabAdded_RestoredTab_DisallowedUrl_DoesNotCreateTask) {
  base::test::ScopedFeatureList feature_list(kContextualTasksSidePanelTabState);
  TrackTabAssociations();
  EXPECT_CALL(*mock_controller_, CreateTaskFromUrl(_)).Times(0);

  tabs::TabInterface* restored_tab = CreateMockTab();
  SetTabRestoreData(restored_tab, base::Uuid::GenerateRandomV4(),
                    GURL("https://example.com/"));
  coordinator_->OnTabAdded(*tab_list_, restored_tab, /*index=*/1);

  // The side panel can't show the saved page, so it isn't used to recreate the
  // deleted task.
  EXPECT_FALSE(tab_to_task_.contains(
      sessions::SessionTabHelper::IdForTab(restored_tab->GetContents())));
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       OnTabAdded_RestoredTab_TabStateDisabled_DoesNotRestorePanel) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kContextualTasksSidePanelTabState);
  TrackTabAssociations();
  ContextualTask task(base::Uuid::GenerateRandomV4());
  existing_tasks_.insert(task.GetTaskId());

  tabs::TabInterface* restored_tab = CreateMockTab();
  SetTabRestoreData(restored_tab, task.GetTaskId(), GURL());
  coordinator_->OnTabAdded(*tab_list_, restored_tab, /*index=*/1);

  EXPECT_FALSE(tab_to_task_.contains(
      sessions::SessionTabHelper::IdForTab(restored_tab->GetContents())));
  EXPECT_FALSE(ContextualTasksTabRestoreData::FromWebContents(
      restored_tab->GetContents()));
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ContextualTasksSidePanelCoordinatorTest,
       CloseTaskPreservesTabWhenToolbarButtonPinned) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{kContextualTasksEphemeralBrandedEntryPoint,
        {{"ContextualTasksEntryPoint", "no-entry-point"}}},
       {kEnableContextualTasksPinButtonInToolbar, {}},
       {kContextualTasksPinningV2, {}}},
      {});

  auto* model = PinnedToolbarActionsModel::Get(profile_.get());
  ASSERT_TRUE(model);
  model->UpdatePinnedState(kActionSidePanelShowContextualTasks,
                           /*should_pin=*/true);

  ContextualTask task(base::Uuid::GenerateRandomV4());
  task.AddThread(Thread(ThreadType::kAiMode, "thread_123", "Title", 1000));
  tabs::TabInterface* active_tab = tab_list_->GetActiveTab();
  SessionID active_tab_id =
      sessions::SessionTabHelper::IdForTab(active_tab->GetContents());

  EXPECT_CALL(*mock_controller_, GetContextualTaskForTab(active_tab_id))
      .WillRepeatedly(Return(task));
  EXPECT_CALL(*mock_controller_, GetTabsAssociatedWithTask(task.GetTaskId()))
      .WillRepeatedly(Return(std::vector<SessionID>{active_tab_id}));

  EXPECT_CALL(*mock_controller_,
              DisassociateTabFromTask(task.GetTaskId(), active_tab_id))
      .Times(0);

  coordinator_->Close();
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       CloseZeroStateTaskDisassociatesTabWhenToolbarButtonPinned) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{kContextualTasksEphemeralBrandedEntryPoint,
        {{"ContextualTasksEntryPoint", "no-entry-point"}}},
       {kEnableContextualTasksPinButtonInToolbar, {}},
       {kContextualTasksPinningV2, {}}},
      {});

  auto* model = PinnedToolbarActionsModel::Get(profile_.get());
  ASSERT_TRUE(model);
  model->UpdatePinnedState(kActionSidePanelShowContextualTasks,
                           /*should_pin=*/true);

  ContextualTask zero_state_task(base::Uuid::GenerateRandomV4());
  CreateCachedWebContentsWithUrlForTesting(
      zero_state_task.GetTaskId(), /*is_open=*/true, GURL(kAimZeroStateUrl));
  content::WebContents* zero_state_wc =
      GetWebContentsForTaskForTesting(zero_state_task.GetTaskId());
  mock_panel_host_->SetWebContents(zero_state_wc);

  tabs::TabInterface* active_tab = tab_list_->GetActiveTab();
  SessionID active_tab_id =
      sessions::SessionTabHelper::IdForTab(active_tab->GetContents());

  std::vector<SessionID> zero_state_tabs = {active_tab_id};
  EXPECT_CALL(*mock_controller_, GetContextualTaskForTab(active_tab_id))
      .WillRepeatedly(Return(zero_state_task));
  EXPECT_CALL(*mock_controller_,
              GetTabsAssociatedWithTask(zero_state_task.GetTaskId()))
      .WillRepeatedly([&] { return zero_state_tabs; });

  EXPECT_CALL(
      *mock_controller_,
      DisassociateTabFromTask(zero_state_task.GetTaskId(), active_tab_id))
      .WillOnce([&] { zero_state_tabs.clear(); });

  coordinator_->Close();
  EXPECT_EQ(0u, GetNumberOfActiveTasksForTesting(zero_state_task.GetTaskId()));
}

TEST_F(
    ContextualTasksSidePanelCoordinatorTest,
    CloseZeroStateTaskWithUnsubmittedInputPreservesTabWhenToolbarButtonPinned) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{kContextualTasksEphemeralBrandedEntryPoint,
        {{"ContextualTasksEntryPoint", "no-entry-point"}}},
       {kEnableContextualTasksPinButtonInToolbar, {}},
       {kContextualTasksPinningV2, {}}},
      {});

  auto* model = PinnedToolbarActionsModel::Get(profile_.get());
  ASSERT_TRUE(model);
  model->UpdatePinnedState(kActionSidePanelShowContextualTasks,
                           /*should_pin=*/true);

  ContextualTask zero_state_task(base::Uuid::GenerateRandomV4());
  CreateCachedWebContentsWithUrlForTesting(
      zero_state_task.GetTaskId(), /*is_open=*/true, GURL(kAimZeroStateUrl));
  content::WebContents* zero_state_wc =
      GetWebContentsForTaskForTesting(zero_state_task.GetTaskId());
  mock_panel_host_->SetWebContents(zero_state_wc);
  ContextualTasksWebContentsUserData::GetOrCreateForWebContents(zero_state_wc)
      ->set_has_unsubmitted_query(true);

  tabs::TabInterface* active_tab = tab_list_->GetActiveTab();
  SessionID active_tab_id =
      sessions::SessionTabHelper::IdForTab(active_tab->GetContents());

  EXPECT_CALL(*mock_controller_, GetContextualTaskForTab(active_tab_id))
      .WillRepeatedly(Return(zero_state_task));
  EXPECT_CALL(*mock_controller_,
              GetTabsAssociatedWithTask(zero_state_task.GetTaskId()))
      .WillRepeatedly(Return(std::vector<SessionID>{active_tab_id}));

  EXPECT_CALL(
      *mock_controller_,
      DisassociateTabFromTask(zero_state_task.GetTaskId(), active_tab_id))
      .Times(0);

  coordinator_->Close();
  EXPECT_EQ(1u, GetNumberOfActiveTasksForTesting(zero_state_task.GetTaskId()));
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       OpenInZeroState_PinnedToolbarButton) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kEnableContextualTasksPinButtonInToolbar);

  // Pin the action in the PinnedToolbarActionsModel.
  auto* model = PinnedToolbarActionsModel::Get(profile_.get());
  ASSERT_TRUE(model);
  model->UpdatePinnedState(kActionSidePanelShowContextualTasks,
                           /*should_pin=*/true);

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  auto* mock_ui_service = static_cast<MockContextualTasksUiService*>(
      ContextualTasksUiServiceFactory::GetForBrowserContext(profile_.get()));

  EXPECT_CALL(
      *mock_ui_service,
      SetInitialEntryPointForTask(
          task.GetTaskId(), omnibox::ChromeAimEntryPoint::
                                DESKTOP_CHROME_COBROWSE_PINNED_TOOLBAR_BUTTON))
      .Times(1);

  coordinator_->OpenInZeroState();
}

// Regression test for b/580017132: a pinned-button new-thread open must be
// attributed to kPermanentToolbarButton (not kOther), so that it lands in the
// PermanentToolbarButton close and session-duration metrics alongside
// continue-thread opens.
TEST_F(ContextualTasksSidePanelCoordinatorTest,
       OpenInZeroState_PinnedToolbarButton_SetsPermanentToolbarButtonSource) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {kEnableContextualTasksPinButtonInToolbar, kContextualTasksPinningV2},
      {});

  auto* model = PinnedToolbarActionsModel::Get(profile_.get());
  ASSERT_TRUE(model);
  model->UpdatePinnedState(kActionSidePanelShowContextualTasks,
                           /*should_pin=*/true);

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  coordinator_->OpenInZeroState();

  EXPECT_EQ(ContextualTasksPanelController::EntrySource::kPermanentToolbarButton,
            coordinator_->GetActiveEntrySource());
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       CloseLensSessionWhenShowingPanel) {
  tabs::TabInterface* active_tab = tab_list_->GetActiveTab();
  ASSERT_TRUE(active_tab);

  testing::NiceMock<lens::MockLensSearchController> mock_lens_controller(
      active_tab);

  EXPECT_CALL(mock_lens_controller, IsActive()).WillOnce(Return(true));
  EXPECT_CALL(
      mock_lens_controller,
      CloseLensSync(lens::LensOverlayDismissalSource::kUnexpectedSidePanelOpen))
      .Times(1);

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT,
      /*use_no_animation=*/false, /*open_time_ticks=*/std::nullopt,
      ContextualTasksPanelController::EntrySource::kEphemeralToolbarButton);
}
#endif

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       CloseSidePanelLogsMetrics_LensOverlay) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  // Show the side panel with Lens Overlay entry point.
  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT);

  // Call Close() programmatically (simulating framework close).
  coordinator_->Close();

  // Trigger the close event via user action (simulating UI transition
  // completion).
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  // Verify that the Lens Overlay close metric and session duration were
  // recorded.
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "ContextualTasks.SidePanel.UserAction.Close.LensOverlay"));
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SidePanel.UserAction.Close.LensOverlay", true, 1);
  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration", 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.LensOverlay", 1);

  // Verify that other close metrics were NOT recorded.
  EXPECT_EQ(0,
            user_action_tester.GetActionCount(
                "ContextualTasks.SidePanel.UserAction.Close.AiModeLinkClick"));
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "ContextualTasks.SidePanel.UserAction.Close.Other"));
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "ContextualTasks.SidePanel.UserAction.Close.AskGoogle"));
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.AiModeLinkClick", 0);
  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration.Other",
                                    0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.AskGoogle", 0);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       CloseSidePanelLogsMetrics_AiModeLinkClick) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  // Show the side panel with transition_from_tab = true (representing AI Mode
  // link click).
  coordinator_->Show(
      /*transition_from_tab=*/true,
      omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);

  // Call Close() programmatically (simulating framework close).
  coordinator_->Close();

  // Trigger the close event via user action (simulating UI transition
  // completion).
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  // Verify that the AI Mode Link Click close metric and session duration were
  // recorded.
  EXPECT_EQ(1,
            user_action_tester.GetActionCount(
                "ContextualTasks.SidePanel.UserAction.Close.AiModeLinkClick"));
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SidePanel.UserAction.Close.AiModeLinkClick", true, 1);
  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration", 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.AiModeLinkClick", 1);

  // Verify that other close metrics were NOT recorded.
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "ContextualTasks.SidePanel.UserAction.Close.LensOverlay"));
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "ContextualTasks.SidePanel.UserAction.Close.Other"));
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "ContextualTasks.SidePanel.UserAction.Close.AskGoogle"));
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.LensOverlay", 0);
  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration.Other",
                                    0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.AskGoogle", 0);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       CloseSidePanelLogsMetrics_Other) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  // Show the side panel with transition_from_tab = false and
  // non-Lens/non-composebox entry point.
  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);

  // Call Close() programmatically (simulating framework close).
  coordinator_->Close();

  // Trigger the close event via user action (simulating UI transition
  // completion).
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  // Verify that the Other close metric was recorded.
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "ContextualTasks.SidePanel.UserAction.Close.Other"));
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SidePanel.UserAction.Close.Other", true, 1);

  // Verify that other close metrics were NOT recorded.
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "ContextualTasks.SidePanel.UserAction.Close.LensOverlay"));
  EXPECT_EQ(0,
            user_action_tester.GetActionCount(
                "ContextualTasks.SidePanel.UserAction.Close.AiModeLinkClick"));
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "ContextualTasks.SidePanel.UserAction.Close.AioToCobr"));
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "ContextualTasks.SidePanel.UserAction.Close.AskGoogle"));
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "ContextualTasks.SidePanel.UserAction.Close."
                   "EphemeralToolbarButton"));
  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration", 1);
  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration.Other",
                                    1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.AioToCobr", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.EphemeralToolbarButton", 0);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       CloseSidePanelLogsMetrics_AskGoogle) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  // Show the side panel with an Ask Google entry point.
  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_PAGE_CONTEXT_MENU_ASK_GOOGLE);

  // Call Close() programmatically (simulating framework close).
  coordinator_->Close();

  // Trigger the close event via user action (simulating UI transition
  // completion).
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  // Verify that the Ask Google close metric and session duration were
  // recorded.
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "ContextualTasks.SidePanel.UserAction.Close.AskGoogle"));
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SidePanel.UserAction.Close.AskGoogle", true, 1);
  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration", 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.AskGoogle", 1);

  // Verify that other close metrics were NOT recorded.
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "ContextualTasks.SidePanel.UserAction.Close.LensOverlay"));
  EXPECT_EQ(0,
            user_action_tester.GetActionCount(
                "ContextualTasks.SidePanel.UserAction.Close.AiModeLinkClick"));
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "ContextualTasks.SidePanel.UserAction.Close.AioToCobr"));
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "ContextualTasks.SidePanel.UserAction.Close.Other"));
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.LensOverlay", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.AiModeLinkClick", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.AioToCobr", 0);
  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration.Other",
                                    0);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       CloseSidePanelLogsMetrics_AioToCobr) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  // Show the side panel with DESKTOP_CHROME_COBROWSE_AIO_LINK entry point.
  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_AIO_LINK);

  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.AioToCobr", 0);

  // Call Close() programmatically (simulating framework close).
  coordinator_->Close();

  // Trigger the close event via user action (simulating UI transition
  // completion).
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  // Verify that the AioToCobr close metric and session duration were recorded.
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "ContextualTasks.SidePanel.UserAction.Close.AioToCobr"));
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SidePanel.UserAction.Close.AioToCobr", true, 1);
  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration", 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.AioToCobr", 1);

  // Verify that other close metrics were NOT recorded.
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "ContextualTasks.SidePanel.UserAction.Close.LensOverlay"));
  EXPECT_EQ(0,
            user_action_tester.GetActionCount(
                "ContextualTasks.SidePanel.UserAction.Close.AiModeLinkClick"));
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "ContextualTasks.SidePanel.UserAction.Close.Other"));
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "ContextualTasks.SidePanel.UserAction.Close.AskGoogle"));
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       CloseSidePanelLogsMetrics_AioToCobr_CustomOpenTime) {
  base::HistogramTester histogram_tester;

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  base::TimeTicks open_time = base::TimeTicks::Now() - base::Seconds(3);
  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_AIO_LINK,
      /*use_no_animation=*/false, open_time);

  coordinator_->Close();

  histogram_tester.ExpectUniqueTimeSample("ContextualTasks.Session.Duration",
                                          base::Seconds(3), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "ContextualTasks.Session.Duration.AioToCobr", base::Seconds(3), 1);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       DestructorLogsMetrics_AioToCobr) {
  base::HistogramTester histogram_tester;

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_AIO_LINK);

  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.AioToCobr", 0);

  // Resetting coordinator triggers the destructor which records session end
  // metrics.
  mock_panel_host_ = nullptr;
  coordinator_.reset();

  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration", 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.AioToCobr", 1);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       CleanUpUnusedWebContentsLogsMetrics_AioToCobr) {
  base::HistogramTester histogram_tester;
  ClearCacheForTesting();

  EXPECT_CALL(*mock_controller_, GetTabsAssociatedWithTask(_))
      .WillRepeatedly(Return(std::vector<SessionID>{}));
  EXPECT_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillRepeatedly(Return(std::nullopt));

  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  CreateCachedWebContentsForTesting(task_id, /*is_open=*/false);
  SetCacheItemEntrySourceForTesting(
      task_id, ContextualTasksPanelController::EntrySource::kAioToCobr,
      base::TimeTicks::Now());

  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.AioToCobr", 0);

  // Clean up unused web contents (task has no associated tabs and is not
  // active).
  CleanUpUnusedWebContents();

  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration", 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.AioToCobr", 1);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       CloseSidePanelLogsMetrics_EphemeralToolbarButton) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT,
      /*use_no_animation=*/false, /*open_time_ticks=*/std::nullopt,
      ContextualTasksPanelController::EntrySource::kEphemeralToolbarButton);

  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.EphemeralToolbarButton", 0);

  coordinator_->Close();

  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "ContextualTasks.SidePanel.UserAction.Close."
                   "EphemeralToolbarButton"));
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SidePanel.UserAction.Close.EphemeralToolbarButton", true,
      1);
  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration", 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.EphemeralToolbarButton", 1);

  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "ContextualTasks.SidePanel.UserAction.Close.LensOverlay"));
  EXPECT_EQ(0,
            user_action_tester.GetActionCount(
                "ContextualTasks.SidePanel.UserAction.Close.AiModeLinkClick"));
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "ContextualTasks.SidePanel.UserAction.Close.AioToCobr"));
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "ContextualTasks.SidePanel.UserAction.Close.AskGoogle"));
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "ContextualTasks.SidePanel.UserAction.Close.Other"));
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       DestructorLogsMetrics_EphemeralToolbarButton) {
  base::HistogramTester histogram_tester;

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT,
      /*use_no_animation=*/false, /*open_time_ticks=*/std::nullopt,
      ContextualTasksPanelController::EntrySource::kEphemeralToolbarButton);

  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.EphemeralToolbarButton", 0);

  mock_panel_host_ = nullptr;
  coordinator_.reset();

  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration", 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.EphemeralToolbarButton", 1);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       CleanUpUnusedWebContentsLogsMetrics_EphemeralToolbarButton) {
  base::HistogramTester histogram_tester;
  ClearCacheForTesting();

  EXPECT_CALL(*mock_controller_, GetTabsAssociatedWithTask(_))
      .WillRepeatedly(Return(std::vector<SessionID>{}));
  EXPECT_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillRepeatedly(Return(std::nullopt));

  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  CreateCachedWebContentsForTesting(task_id, /*is_open=*/false);
  SetCacheItemEntrySourceForTesting(
      task_id,
      ContextualTasksPanelController::EntrySource::kEphemeralToolbarButton,
      base::TimeTicks::Now());

  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.EphemeralToolbarButton", 0);

  CleanUpUnusedWebContents();

  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration", 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.EphemeralToolbarButton", 1);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       CloseSidePanelLogsMetrics_PermanentToolbarButton_PinningV2) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(kContextualTasksPinningV2);

  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;

  auto* mock_ui_service = static_cast<MockContextualTasksUiService*>(
      ContextualTasksUiServiceFactory::GetForBrowserContext(profile_.get()));

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  // Continuing an existing thread via the pinned toolbar button under Pinning
  // v2 must NOT log AEP (DESKTOP_CHROME_COBROWSE_PINNED_TOOLBAR_BUTTON), and
  // should instead pass UNKNOWN_AIM_ENTRY_POINT.
  EXPECT_CALL(*mock_ui_service,
              SetInitialEntryPointForTask(
                  task.GetTaskId(),
                  omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT))
      .Times(1);

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_COBROWSE_PINNED_TOOLBAR_BUTTON);

  EXPECT_EQ(
      coordinator_->GetActiveEntrySource(),
      ContextualTasksPanelController::EntrySource::kPermanentToolbarButton);

  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.PermanentToolbarButton", 0);

  coordinator_->Close();

  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "ContextualTasks.SidePanel.UserAction.Close."
                   "PermanentToolbarButton"));
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SidePanel.UserAction.Close.PermanentToolbarButton", true,
      1);
  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration", 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.PermanentToolbarButton", 1);

  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "ContextualTasks.SidePanel.UserAction.Close.AskGoogle"));
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "ContextualTasks.SidePanel.UserAction.Close."
                   "EphemeralToolbarButton"));
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       DestructorLogsMetrics_PermanentToolbarButton_PinningV2) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(kContextualTasksPinningV2);

  base::HistogramTester histogram_tester;

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_COBROWSE_PINNED_TOOLBAR_BUTTON);

  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.PermanentToolbarButton", 0);

  mock_panel_host_ = nullptr;
  coordinator_.reset();

  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration", 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.PermanentToolbarButton", 1);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       CleanUpUnusedWebContentsLogsMetrics_PermanentToolbarButton_PinningV2) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(kContextualTasksPinningV2);

  base::HistogramTester histogram_tester;
  ClearCacheForTesting();

  EXPECT_CALL(*mock_controller_, GetTabsAssociatedWithTask(_))
      .WillRepeatedly(Return(std::vector<SessionID>{}));
  EXPECT_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillRepeatedly(Return(std::nullopt));

  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  CreateCachedWebContentsForTesting(task_id, /*is_open=*/false);
  SetCacheItemEntrySourceForTesting(
      task_id,
      ContextualTasksPanelController::EntrySource::kPermanentToolbarButton,
      base::TimeTicks::Now());

  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.PermanentToolbarButton", 0);

  CleanUpUnusedWebContents();

  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration", 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.PermanentToolbarButton", 1);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       SessionDuration_RecordsElapsedTimeAndDoesNotDoubleRecord) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeaturesAndParameters(
      {{kContextualTasksSidePanel, {}},
       {kContextualTasksEphemeralBrandedEntryPoint,
        {{"ContextualTasksEntryPoint", "toolbar-ephemeral-branded"}}}},
      {});
  base::HistogramTester histogram_tester;

  tabs::TabInterface* active_tab = tab_list_->GetActiveTab();
  SessionID active_tab_id =
      sessions::SessionTabHelper::IdForTab(active_tab->GetContents());
  ContextualTask task(base::Uuid::GenerateRandomV4());
  task.AddThread(Thread(ThreadType::kAiMode, "thread_123", "Title", 1000));
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(task.GetTaskId()))
      .WillByDefault(Return(std::vector<SessionID>{active_tab_id}));

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_PAGE_CONTEXT_MENU_ASK_GOOGLE);

  task_environment_.FastForwardBy(base::Seconds(12));
  coordinator_->Close();

  // The cache item must stay preserved so follow-up Close() and teardown
  // exercise an existing closed item rather than an empty cache.
  ASSERT_EQ(1u, GetNumberOfActiveTasksForTesting(task.GetTaskId()));

  histogram_tester.ExpectUniqueTimeSample("ContextualTasks.Session.Duration",
                                          base::Seconds(12), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "ContextualTasks.Session.Duration.AskGoogle", base::Seconds(12), 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.AioToCobr", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.AbaOnRamp", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.EphemeralToolbarButton", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.PermanentToolbarButton", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.LensOverlay", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.AiModeLinkClick", 0);
  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration.Other",
                                    0);

  // Subsequent closes and teardown on the preserved cache item must not record
  // a duplicate duration sample.
  task_environment_.FastForwardBy(base::Seconds(5));
  coordinator_->Close();
  ASSERT_EQ(1u, GetNumberOfActiveTasksForTesting(task.GetTaskId()));
  mock_panel_host_ = nullptr;
  coordinator_.reset();

  histogram_tester.ExpectUniqueTimeSample("ContextualTasks.Session.Duration",
                                          base::Seconds(12), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "ContextualTasks.Session.Duration.AskGoogle", base::Seconds(12), 1);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       SessionDuration_PermanentToolbarButton_PinningV2Disabled) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndDisableFeature(kContextualTasksPinningV2);

  base::HistogramTester histogram_tester;

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_COBROWSE_PINNED_TOOLBAR_BUTTON,
      /*use_no_animation=*/false, /*open_time_ticks=*/std::nullopt,
      ContextualTasksPanelController::EntrySource::kPermanentToolbarButton);

  task_environment_.FastForwardBy(base::Seconds(7));
  coordinator_->Close();

  histogram_tester.ExpectUniqueTimeSample("ContextualTasks.Session.Duration",
                                          base::Seconds(7), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "ContextualTasks.Session.Duration.Other", base::Seconds(7), 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.PermanentToolbarButton", 0);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       SessionDuration_NotRecordedForClosedCachedWebContents) {
  // Enable `kContextualTasksSidePanel` so inactive cache retention matches
  // desktop on Android Desktop (where the feature is disabled by default).
  base::test::ScopedFeatureList local_feature_list(kContextualTasksSidePanel);
  base::HistogramTester histogram_tester;
  ClearCacheForTesting();

  tabs::TabInterface* active_tab = tab_list_->GetActiveTab();
  SessionID active_tab_id =
      sessions::SessionTabHelper::IdForTab(active_tab->GetContents());
  base::Uuid unassociated_task_id = base::Uuid::GenerateRandomV4();
  base::Uuid associated_task_id = base::Uuid::GenerateRandomV4();

  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(unassociated_task_id))
      .WillByDefault(Return(std::vector<SessionID>{}));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(associated_task_id))
      .WillByDefault(Return(std::vector<SessionID>{active_tab_id}));
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(std::nullopt));

  CreateCachedWebContentsForTesting(unassociated_task_id, /*is_open=*/false);
  CreateCachedWebContentsForTesting(associated_task_id, /*is_open=*/false);

  task_environment_.FastForwardBy(base::Seconds(10));
  CleanUpUnusedWebContents();
  EXPECT_EQ(0u, GetNumberOfActiveTasksForTesting(unassociated_task_id));
  ASSERT_EQ(1u, GetNumberOfActiveTasksForTesting(associated_task_id));

  mock_panel_host_ = nullptr;
  coordinator_.reset();

  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration", 0);
  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration.Other",
                                    0);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       SessionDuration_ReopenRecordsSecondSession) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeaturesAndParameters(
      {{kContextualTasksSidePanel, {}},
       {kContextualTasksEphemeralBrandedEntryPoint,
        {{"ContextualTasksEntryPoint", "toolbar-ephemeral-branded"}}}},
      {});
  base::HistogramTester histogram_tester;

  tabs::TabInterface* active_tab = tab_list_->GetActiveTab();
  SessionID active_tab_id =
      sessions::SessionTabHelper::IdForTab(active_tab->GetContents());
  ContextualTask task(base::Uuid::GenerateRandomV4());
  task.AddThread(Thread(ThreadType::kAiMode, "thread_123", "Title", 1000));
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(task.GetTaskId()))
      .WillByDefault(Return(std::vector<SessionID>{active_tab_id}));

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_PAGE_CONTEXT_MENU_ASK_GOOGLE);
  content::WebContents* panel_wc =
      GetWebContentsForTaskForTesting(task.GetTaskId());
  ASSERT_TRUE(panel_wc);

  task_environment_.FastForwardBy(base::Seconds(5));
  coordinator_->Close();
  // Verify the cache item is preserved so the second Show() re-arms it.
  ASSERT_EQ(GetWebContentsForTaskForTesting(task.GetTaskId()), panel_wc);

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT);
  EXPECT_EQ(GetWebContentsForTaskForTesting(task.GetTaskId()), panel_wc);

  task_environment_.FastForwardBy(base::Seconds(15));
  coordinator_->Close();

  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration", 2);
  histogram_tester.ExpectTimeBucketCount("ContextualTasks.Session.Duration",
                                         base::Seconds(5), 1);
  histogram_tester.ExpectTimeBucketCount("ContextualTasks.Session.Duration",
                                         base::Seconds(15), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "ContextualTasks.Session.Duration.AskGoogle", base::Seconds(5), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "ContextualTasks.Session.Duration.LensOverlay", base::Seconds(15), 1);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       SessionDuration_CleanUpUnusedWebContents_NonToolbarEntryPoint) {
  base::HistogramTester histogram_tester;
  ClearCacheForTesting();

  EXPECT_CALL(*mock_controller_, GetTabsAssociatedWithTask(_))
      .WillRepeatedly(Return(std::vector<SessionID>{}));
  EXPECT_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillRepeatedly(Return(std::nullopt));

  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  CreateCachedWebContentsForTesting(task_id, /*is_open=*/true);
  task_environment_.FastForwardBy(base::Seconds(4));

  CleanUpUnusedWebContents();

  histogram_tester.ExpectUniqueTimeSample("ContextualTasks.Session.Duration",
                                          base::Seconds(4), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "ContextualTasks.Session.Duration.Other", base::Seconds(4), 1);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       SessionDuration_Destructor_NonToolbarEntryPoint) {
  base::HistogramTester histogram_tester;

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_PAGE_CONTEXT_MENU_ASK_GOOGLE);
  task_environment_.FastForwardBy(base::Seconds(9));

  mock_panel_host_ = nullptr;
  coordinator_.reset();

  histogram_tester.ExpectUniqueTimeSample("ContextualTasks.Session.Duration",
                                          base::Seconds(9), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "ContextualTasks.Session.Duration.AskGoogle", base::Seconds(9), 1);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       Close_TabStateDisabled_DoesNotEndOtherOpenTasksSession) {
  // Enable `kContextualTasksSidePanel` so inactive cache retention matches
  // desktop on Android Desktop (where the feature is disabled by default).
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeatures({kContextualTasksSidePanel},
                                      {kContextualTasksSidePanelTabState});
  base::HistogramTester histogram_tester;

  TrackTabAssociations();
  ON_CALL(*mock_controller_, DisassociateTabFromTask(_, _))
      .WillByDefault([this](const base::Uuid& task_id, SessionID tab_id) {
        auto it = tab_to_task_.find(tab_id);
        if (it != tab_to_task_.end() && it->second == task_id) {
          tab_to_task_.erase(it);
        }
      });

  tabs::TabInterface* tab_a = tab_list_->GetActiveTab();
  tabs::TabInterface* tab_b = CreateMockTab();
  SessionID tab_a_id =
      sessions::SessionTabHelper::IdForTab(tab_a->GetContents());
  SessionID tab_b_id =
      sessions::SessionTabHelper::IdForTab(tab_b->GetContents());

  base::Uuid task_a_id = base::Uuid::GenerateRandomV4();
  base::Uuid task_b_id = base::Uuid::GenerateRandomV4();
  existing_tasks_.insert(task_a_id);
  existing_tasks_.insert(task_b_id);
  tab_to_task_[tab_a_id] = task_a_id;
  tab_to_task_[tab_b_id] = task_b_id;

  // Open panel on tab A and interact with it.
  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_PAGE_CONTEXT_MENU_ASK_GOOGLE);
  coordinator_->OnLinkClicked();
  task_environment_.FastForwardBy(base::Seconds(6));

  // Switch to tab B and open a separate task's panel.
  SetActiveTab(tab_b);
  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT);
  task_environment_.FastForwardBy(base::Seconds(10));

  // Closing tab B's panel must only end tab B's session, leaving tab A's open
  // session intact.
  coordinator_->Close();
  histogram_tester.ExpectUniqueTimeSample("ContextualTasks.Session.Duration",
                                          base::Seconds(10), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "ContextualTasks.Session.Duration.LensOverlay", base::Seconds(10), 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.AskGoogle", 0);
  histogram_tester.ExpectUniqueSample("ContextualTasks.Session.LinkClickCount",
                                      0, 1);
  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Completed", 0);
  EXPECT_EQ(1u, GetNumberOfActiveTasksForTesting(task_a_id));

  // Switching back to tab A and closing it later records tab A's full elapsed
  // session duration and link clicks.
  SetActiveTab(tab_a);
  UpdateWebContentsForActiveTab();
  task_environment_.FastForwardBy(base::Seconds(4));
  coordinator_->Close();

  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration", 2);
  histogram_tester.ExpectTimeBucketCount("ContextualTasks.Session.Duration",
                                         base::Seconds(10), 1);
  histogram_tester.ExpectTimeBucketCount("ContextualTasks.Session.Duration",
                                         base::Seconds(20), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "ContextualTasks.Session.Duration.AskGoogle", base::Seconds(20), 1);
  histogram_tester.ExpectTotalCount("ContextualTasks.Session.LinkClickCount",
                                    2);
  histogram_tester.ExpectBucketCount("ContextualTasks.Session.LinkClickCount",
                                     0, 1);
  histogram_tester.ExpectBucketCount("ContextualTasks.Session.LinkClickCount",
                                     1, 1);
  histogram_tester.ExpectUniqueSample("ContextualTasks.Session.Completed", true,
                                      1);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       SessionDuration_RecordedWhenSuppressedOnActiveTabChanged) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeatures({kContextualTasksSidePanel},
                                      {kContextualTasksSidePanelTabState});
  base::HistogramTester histogram_tester;

  TrackTabAssociations();
  tabs::TabInterface* tab_a = tab_list_->GetActiveTab();
  tabs::TabInterface* tab_b = CreateMockTab();
  SessionID tab_a_id =
      sessions::SessionTabHelper::IdForTab(tab_a->GetContents());
  base::Uuid task_a_id = base::Uuid::GenerateRandomV4();
  existing_tasks_.insert(task_a_id);
  tab_to_task_[tab_a_id] = task_a_id;

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_PAGE_CONTEXT_MENU_ASK_GOOGLE);
  coordinator_->OnLinkClicked();
  task_environment_.FastForwardBy(base::Seconds(6));

  // Switch away, suppress the contextual tasks panel (e.g. Glic panel open),
  // and switch back to tab A.
  SetActiveTab(tab_b);
  ON_CALL(*mock_panel_host_, IsPanelSuppressed()).WillByDefault(Return(true));
  SetActiveTab(tab_a);
  coordinator_->OnActiveTabChanged(*tab_list_, tab_a);

  histogram_tester.ExpectUniqueTimeSample("ContextualTasks.Session.Duration",
                                          base::Seconds(6), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "ContextualTasks.Session.Duration.AskGoogle", base::Seconds(6), 1);
  histogram_tester.ExpectUniqueSample("ContextualTasks.Session.LinkClickCount",
                                      1, 1);
  ASSERT_EQ(1u, GetNumberOfActiveTasksForTesting(task_a_id));

  // Idle time after suppression, cleanup, and teardown must not record a
  // second or inflated sample.
  task_environment_.FastForwardBy(base::Seconds(30));
  CleanUpUnusedWebContents();
  mock_panel_host_ = nullptr;
  coordinator_.reset();

  histogram_tester.ExpectUniqueTimeSample("ContextualTasks.Session.Duration",
                                          base::Seconds(6), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "ContextualTasks.Session.Duration.AskGoogle", base::Seconds(6), 1);
  histogram_tester.ExpectUniqueSample("ContextualTasks.Session.LinkClickCount",
                                      1, 1);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       SessionDuration_SuppressedOnOneTab_ScopedToTab_DoesNotEndSharedSession) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeatures(
      {kContextualTasksSidePanel, kContextualTasksSidePanelTabState}, {});
  base::HistogramTester histogram_tester;

  TrackTabAssociations();
  tabs::TabInterface* tab_a = tab_list_->GetActiveTab();
  tabs::TabInterface* tab_b = CreateMockTab();
  SessionID tab_a_id =
      sessions::SessionTabHelper::IdForTab(tab_a->GetContents());
  SessionID tab_b_id =
      sessions::SessionTabHelper::IdForTab(tab_b->GetContents());
  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  existing_tasks_.insert(task_id);
  tab_to_task_[tab_a_id] = task_id;
  tab_to_task_[tab_b_id] = task_id;

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_PAGE_CONTEXT_MENU_ASK_GOOGLE);
  task_environment_.FastForwardBy(base::Seconds(6));

  // Suppressing the panel on tab A does not end the shared task's session while
  // tab B still has the panel open.
  ON_CALL(*mock_panel_host_, IsPanelSuppressed()).WillByDefault(Return(true));
  SetActiveTab(tab_a);
  coordinator_->OnActiveTabChanged(*tab_list_, tab_a);

  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.AskGoogle", 0);

  // Suppressing the panel on tab B closes the last tab of the shared task and
  // records the full session duration.
  task_environment_.FastForwardBy(base::Seconds(4));
  SetActiveTab(tab_b);
  coordinator_->OnActiveTabChanged(*tab_list_, tab_b);

  histogram_tester.ExpectUniqueTimeSample("ContextualTasks.Session.Duration",
                                          base::Seconds(10), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "ContextualTasks.Session.Duration.AskGoogle", base::Seconds(10), 1);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       CloseSidePanelNoLogging_NonUserAction) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  // Show the side panel.
  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT);

  // Call Close() programmatically (simulating framework close).
  coordinator_->Close();

  // Trigger the close event via a NON-user action (e.g. programmatic close due
  // to navigation or eligibility).
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kSystemAction);

  // Verify that NO close metrics were recorded.
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "ContextualTasks.SidePanel.UserAction.Close.LensOverlay"));
  EXPECT_EQ(0,
            user_action_tester.GetActionCount(
                "ContextualTasks.SidePanel.UserAction.Close.AiModeLinkClick"));
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "ContextualTasks.SidePanel.UserAction.Close.Other"));
}

TEST_F(ContextualTasksSidePanelCoordinatorTest, OnTabRemoved_ActiveTab) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  // Setup: Create a tab with a task, and cache it with is_open = true.
  tabs::TabInterface* tab = tab_list_->GetActiveTab();
  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualTask task(task_id);

  ON_CALL(*mock_controller_,
          GetContextualTaskForTab(
              sessions::SessionTabHelper::IdForTab(tab->GetContents())))
      .WillByDefault(Return(task));

  CreateCachedWebContentsForTesting(task_id, /*is_open=*/true);

  // Make this cached web contents the active one in the panel.
  UpdateWebContentsForActiveTab();
  ASSERT_EQ(coordinator_->GetActiveWebContents(),
            GetWebContentsForTaskForTesting(task_id));

  // Action: Remove the tab.
  coordinator_->OnTabRemoved(*tab_list_, tab, TabRemovedReason::kDeleted);

  // Verify: Recorded kActiveTab (0) and the correct user action.
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.Tab.ClosedWithSidePanelOpenState",
      ContextualTasksTabCloseState::kActiveTab, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.Tab.ClosedWithSidePanelOpenState.WithoutLinkClick",
      ContextualTasksTabCloseState::kActiveTab, 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Tab.ClosedWithSidePanelOpenState.WithLinkClick", 0);
  EXPECT_EQ(
      1,
      user_action_tester.GetActionCount(
          "ContextualTasks.Tab.UserAction.ClosedActiveTabWithSidePanelOpen"));
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "ContextualTasks.Tab.UserAction."
                   "ClosedBackgroundTabWithSidePanelOpen"));
}

TEST_F(ContextualTasksSidePanelCoordinatorTest, OnTabRemoved_BackgroundTab) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  // Setup:
  // 1. Create Tab A (which will be backgrounded) with Task A, cached as open.
  tabs::TabInterface* tab_a = tab_list_->GetActiveTab();
  base::Uuid task_id_a = base::Uuid::GenerateRandomV4();
  ContextualTask task_a(task_id_a);
  ON_CALL(*mock_controller_,
          GetContextualTaskForTab(
              sessions::SessionTabHelper::IdForTab(tab_a->GetContents())))
      .WillByDefault(Return(task_a));
  CreateCachedWebContentsForTesting(task_id_a, /*is_open=*/true);

  // 2. Create Tab B (active) with Task B.
  tabs::TabInterface* tab_b = CreateMockTab();
  base::Uuid task_id_b = base::Uuid::GenerateRandomV4();
  ContextualTask task_b(task_id_b);
  ON_CALL(*mock_controller_,
          GetContextualTaskForTab(
              sessions::SessionTabHelper::IdForTab(tab_b->GetContents())))
      .WillByDefault(Return(task_b));
  CreateCachedWebContentsForTesting(task_id_b, /*is_open=*/false);

  // Make Tab B active in the tab list.
  ON_CALL(*tab_list_, GetActiveTab()).WillByDefault(Return(tab_b));
  UpdateWebContentsForActiveTab();

  // Verify Tab A's task is in cache and has is_open = true, but is not active.
  ASSERT_NE(coordinator_->GetActiveWebContents(),
            GetWebContentsForTaskForTesting(task_id_a));

  // Action: Remove Tab A (background tab).
  coordinator_->OnTabRemoved(*tab_list_, tab_a, TabRemovedReason::kDeleted);

  // Verify: Recorded kBackgroundTab (1) and the correct user
  // action.
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.Tab.ClosedWithSidePanelOpenState",
      ContextualTasksTabCloseState::kBackgroundTab, 1);
  EXPECT_EQ(
      0,
      user_action_tester.GetActionCount(
          "ContextualTasks.Tab.UserAction.ClosedActiveTabWithSidePanelOpen"));
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "ContextualTasks.Tab.UserAction."
                   "ClosedBackgroundTabWithSidePanelOpen"));
}

TEST_F(ContextualTasksSidePanelCoordinatorTest, OnTabRemoved_PanelClosed) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  // Setup: Create a tab with a task, but cached with is_open = false.
  tabs::TabInterface* tab = tab_list_->GetActiveTab();
  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualTask task(task_id);

  ON_CALL(*mock_controller_,
          GetContextualTaskForTab(
              sessions::SessionTabHelper::IdForTab(tab->GetContents())))
      .WillByDefault(Return(task));

  CreateCachedWebContentsForTesting(task_id, /*is_open=*/false);

  // Action: Remove the tab.
  coordinator_->OnTabRemoved(*tab_list_, tab, TabRemovedReason::kDeleted);

  // Verify: No metrics recorded because the panel was closed.
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Tab.ClosedWithSidePanelOpenState", 0);
  EXPECT_EQ(
      0,
      user_action_tester.GetActionCount(
          "ContextualTasks.Tab.UserAction.ClosedActiveTabWithSidePanelOpen"));
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "ContextualTasks.Tab.UserAction."
                   "ClosedBackgroundTabWithSidePanelOpen"));
}

TEST_F(ContextualTasksSidePanelCoordinatorTest, Show_StandardAnimation) {
  EXPECT_CALL(*mock_panel_host_,
              Show(ContextualTasksPanelHost::AnimationStyle::kStandard))
      .Times(1);
  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT,
      /*use_no_animation=*/false);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       Show_TransitionFromTabAnimation) {
  EXPECT_CALL(
      *mock_panel_host_,
      Show(ContextualTasksPanelHost::AnimationStyle::kTransitionFromTab))
      .Times(1);
  coordinator_->Show(
      /*transition_from_tab=*/true,
      omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT,
      /*use_no_animation=*/false);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest, Show_NoAnimation) {
  EXPECT_CALL(*mock_panel_host_,
              Show(ContextualTasksPanelHost::AnimationStyle::kNoAnimation))
      .Times(1);
  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT,
      /*use_no_animation=*/true);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       Show_NoAnimation_OverridesTransition) {
  EXPECT_CALL(*mock_panel_host_,
              Show(ContextualTasksPanelHost::AnimationStyle::kNoAnimation))
      .Times(1);
  coordinator_->Show(
      /*transition_from_tab=*/true,
      omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT,
      /*use_no_animation=*/true);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       Show_LoadsInitialUrl_WithRearchitectureFlag) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      kContextualTasksSidePanelRearchitecture);

  auto* mock_ui_service = static_cast<MockContextualTasksUiService*>(
      ContextualTasksUiServiceFactory::GetForBrowserContext(profile_.get()));

  ContextualTask expected_task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(expected_task));

  GURL initial_url(base::StrCat({kAimZeroStateUrl, "&q=test"}));
  ON_CALL(*mock_ui_service, GetInitialUrlForTask(expected_task.GetTaskId()))
      .WillByDefault(Return(initial_url));

  EXPECT_CALL(*mock_panel_host_, Show(_)).Times(1);

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT,
      /*use_no_animation=*/true);

  content::WebContents* cached_wc =
      GetWebContentsForTaskForTesting(expected_task.GetTaskId());
  ASSERT_TRUE(cached_wc);
  GURL expected_url(
      base::StrCat({kAimZeroStateUrl, "&q=test&cs=0&gsc=2&hl=en"}));
  EXPECT_EQ(cached_wc->GetVisibleURL(), expected_url);
}

TEST_F(
    ContextualTasksSidePanelCoordinatorTest,
    Show_WaitingForUrl_ReplacesInitialEntryWhenUrlCommits_WithRearchitectureFlag) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      kContextualTasksSidePanelRearchitecture);

  auto* mock_ui_service = static_cast<MockContextualTasksUiService*>(
      ContextualTasksUiServiceFactory::GetForBrowserContext(profile_.get()));

  ContextualTask expected_task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(expected_task));
  ON_CALL(*mock_ui_service, GetInitialUrlForTask(expected_task.GetTaskId()))
      .WillByDefault(Return(std::nullopt));
  ON_CALL(*mock_ui_service, IsTaskWaitingForUrl(expected_task.GetTaskId()))
      .WillByDefault(Return(true));

  EXPECT_CALL(*mock_panel_host_, Show(_)).Times(1);

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT,
      /*use_no_animation=*/true);

  content::WebContents* cached_wc =
      GetWebContentsForTaskForTesting(expected_task.GetTaskId());
  ASSERT_TRUE(cached_wc);
  EXPECT_TRUE(cached_wc->GetVisibleURL().is_empty());
  EXPECT_EQ(cached_wc->GetController().GetPendingEntry(), nullptr);
  ASSERT_NE(cached_wc->GetController().GetLastCommittedEntry(), nullptr);
  EXPECT_TRUE(
      cached_wc->GetController().GetLastCommittedEntry()->IsInitialEntry());

  // When the initial results URL arrives and commits, it replaces the initial
  // `NavigationEntry` at index 0 so back-navigation stops at the initial page.
  ON_CALL(*mock_ui_service, IsTaskWaitingForUrl(expected_task.GetTaskId()))
      .WillByDefault(Return(false));
  const GURL results_url =
      ContextualTasksUiService::AddRequiredSidePanelUrlChanges(
          GURL("https://www.google.com/search?vsrid=123&lns_mode=un"),
          cached_wc);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(cached_wc,
                                                             results_url);

  EXPECT_EQ(cached_wc->GetLastCommittedURL(), results_url);
  EXPECT_EQ(cached_wc->GetController().GetEntryCount(), 1);
  EXPECT_FALSE(cached_wc->GetController().CanGoBack());
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       OpenInZeroState_LoadsDefaultAiPageUrl_WithRearchitectureFlag) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      kContextualTasksSidePanelRearchitecture);

  auto* mock_ui_service = static_cast<MockContextualTasksUiService*>(
      ContextualTasksUiServiceFactory::GetForBrowserContext(profile_.get()));

  ContextualTask new_task(base::Uuid::GenerateRandomV4());
  EXPECT_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillOnce(Return(std::nullopt))
      .WillOnce(Return(std::nullopt))
      .WillRepeatedly(Return(new_task));
  EXPECT_CALL(*mock_controller_, CreateTask()).WillOnce(Return(new_task));

  GURL default_ai_url(base::StrCat({kAimZeroStateUrl, "&aep=46"}));
  ON_CALL(*mock_ui_service, GetInitialUrlForTask(new_task.GetTaskId()))
      .WillByDefault(Return(std::nullopt));
  ON_CALL(*mock_ui_service, GetDefaultAiPageUrlForTask(new_task.GetTaskId()))
      .WillByDefault(Return(default_ai_url));

  EXPECT_CALL(
      *mock_ui_service,
      SetInitialEntryPointForTask(
          new_task.GetTaskId(),
          omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT))
      .Times(1);
  EXPECT_CALL(*mock_panel_host_, Show(_)).Times(1);

  coordinator_->OpenInZeroState();

  content::WebContents* cached_wc =
      GetWebContentsForTaskForTesting(new_task.GetTaskId());
  ASSERT_TRUE(cached_wc);
  GURL expected_url(
      base::StrCat({kAimZeroStateUrl, "&aep=46&cs=0&gsc=2&hl=en"}));
  EXPECT_EQ(cached_wc->GetVisibleURL(), expected_url);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       PanelThreadObserver_AttachedOnShow_WithRearchitectureFlag) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      kContextualTasksSidePanelRearchitecture);

  auto* mock_ui_service = static_cast<MockContextualTasksUiService*>(
      ContextualTasksUiServiceFactory::GetForBrowserContext(profile_.get()));
  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));
  ON_CALL(*mock_ui_service, GetInitialUrlForTask(task.GetTaskId()))
      .WillByDefault(Return(GURL(base::StrCat({kAimZeroStateUrl, "&q=test"}))));

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT,
      /*use_no_animation=*/true);

  content::WebContents* cached_wc =
      GetWebContentsForTaskForTesting(task.GetTaskId());
  ASSERT_TRUE(cached_wc);
  EXPECT_TRUE(ContextualTasksPanelThreadObserver::FromWebContents(cached_wc));
}

// Post-rearchitecture, a panel `WebContents` reporting its own task change
// (see `ContextualTasksPanelThreadObserver`) is re-keyed, even if it isn't the
// active panel `WebContents`.
TEST_F(ContextualTasksSidePanelCoordinatorTest,
       OnTaskChanged_RekeysReportingWebContents_WithRearchitectureFlag) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      kContextualTasksSidePanelRearchitecture);

  tabs::TabInterface* active_tab = tab_list_->GetActiveTab();
  base::Uuid active_task_id = base::Uuid::GenerateRandomV4();
  ON_CALL(*mock_controller_,
          GetContextualTaskForTab(
              sessions::SessionTabHelper::IdForTab(active_tab->GetContents())))
      .WillByDefault(Return(ContextualTask(active_task_id)));
  CreateCachedWebContentsForTesting(active_task_id, /*is_open=*/true);
  base::Uuid other_task_id = base::Uuid::GenerateRandomV4();
  CreateCachedWebContentsForTesting(other_task_id, /*is_open=*/false);
  UpdateWebContentsForActiveTab();

  content::WebContents* active_wc =
      GetWebContentsForTaskForTesting(active_task_id);
  content::WebContents* other_wc =
      GetWebContentsForTaskForTesting(other_task_id);
  ASSERT_TRUE(active_wc);
  ASSERT_TRUE(other_wc);
  ASSERT_EQ(coordinator_->GetActiveWebContents(), active_wc);

  base::Uuid new_task_id = base::Uuid::GenerateRandomV4();
  coordinator_->OnTaskChanged(other_wc, new_task_id);

  EXPECT_EQ(GetWebContentsForTaskForTesting(new_task_id), other_wc);
  EXPECT_EQ(GetWebContentsForTaskForTesting(active_task_id), active_wc);
  EXPECT_FALSE(GetWebContentsForTaskForTesting(other_task_id));
}

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
// The extensions menu dereferences extensions::TabHelper::FromWebContents()
// without a null check, so the side panel's WebContents must have one attached
// even though it is not a tab.
TEST_F(ContextualTasksSidePanelCoordinatorTest,
       PanelWebContentsHasExtensionsTabHelper) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      kContextualTasksSidePanelRearchitecture);

  ContextualTask expected_task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(expected_task));

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT,
      /*use_no_animation=*/true);

  content::WebContents* panel_contents =
      GetWebContentsForTaskForTesting(expected_task.GetTaskId());
  ASSERT_TRUE(panel_contents);
  EXPECT_TRUE(extensions::TabHelper::FromWebContents(panel_contents));
  EXPECT_TRUE(
      permissions::PermissionRecoverySuccessRateTracker::FromWebContents(
          panel_contents));
  EXPECT_TRUE(content_settings::PageSpecificContentSettings::GetForFrame(
      panel_contents->GetPrimaryMainFrame()));
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE) && !BUILDFLAG(IS_ANDROID)
TEST_F(ContextualTasksSidePanelCoordinatorTest,
       OnSeeExtensionsClicked_NoActiveContents) {
  TriggerOnSeeExtensionsClicked();
  EXPECT_EQ(GetExtensionsContainer(), nullptr);
}
#endif

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       TimeToFirstContentfulPaint_RecordedOncePerSession) {
  base::HistogramTester histogram_tester;

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_TOOLBAR_BUTTON);

  content::WebContents* cached_wc =
      GetWebContentsForTaskForTesting(task.GetTaskId());
  ASSERT_TRUE(cached_wc);

  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SidePanel.TimeToFirstContentfulPaint", 0);

  // Trigger RecordTimeToFirstContentfulPaint with unrelated WebContents (should
  // be ignored).
  auto other_wc = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), nullptr);
  coordinator_->RecordTimeToFirstContentfulPaint(other_wc.get());
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SidePanel.TimeToFirstContentfulPaint", 0);

  // Trigger RecordTimeToFirstContentfulPaint with the cached WebContents.
  coordinator_->RecordTimeToFirstContentfulPaint(cached_wc);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SidePanel.TimeToFirstContentfulPaint", 1);

  // Duplicate paint event in the same session should NOT record again.
  coordinator_->RecordTimeToFirstContentfulPaint(cached_wc);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SidePanel.TimeToFirstContentfulPaint", 1);

  // Calling Show() again starts a new session, resetting the recorded flag.
  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_TOOLBAR_BUTTON);

  coordinator_->RecordTimeToFirstContentfulPaint(cached_wc);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SidePanel.TimeToFirstContentfulPaint", 2);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       TimeToHandshakeComplete_RecordedOncePerSession) {
  base::HistogramTester histogram_tester;

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_TOOLBAR_BUTTON);

  content::WebContents* cached_wc =
      GetWebContentsForTaskForTesting(task.GetTaskId());
  ASSERT_TRUE(cached_wc);

  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SidePanel.TimeToHandshakeComplete", 0);

  // Trigger RecordTimeToHandshakeComplete with unrelated WebContents (should be
  // ignored).
  auto other_wc = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), nullptr);
  coordinator_->RecordTimeToHandshakeComplete(other_wc.get());
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SidePanel.TimeToHandshakeComplete", 0);

  // Trigger RecordTimeToHandshakeComplete with the cached WebContents.
  coordinator_->RecordTimeToHandshakeComplete(cached_wc);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SidePanel.TimeToHandshakeComplete", 1);

  // Duplicate handshake complete event in the same session should NOT record
  // again.
  coordinator_->RecordTimeToHandshakeComplete(cached_wc);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SidePanel.TimeToHandshakeComplete", 1);

  // Calling Show() again starts a new session, resetting the recorded flag.
  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_TOOLBAR_BUTTON);

  coordinator_->RecordTimeToHandshakeComplete(cached_wc);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SidePanel.TimeToHandshakeComplete", 2);
}

class MockContextualTasksPermissionController
    : public ContextualTasksPermissionController {
 public:
  explicit MockContextualTasksPermissionController(
      BrowserWindowInterface* browser_window)
      : ContextualTasksPermissionController(browser_window) {}

  ~MockContextualTasksPermissionController() override = default;

  MOCK_METHOD(void, PushStateToWebUINow, (), (override));
};

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       OnActiveTabChanged_PushesPermissionState) {
  auto permission_controller =
      std::make_unique<MockContextualTasksPermissionController>(
          browser_window_.get());
  auto* permission_controller_ptr = permission_controller.get();
  SetPermissionControllerForTesting(std::move(permission_controller));

  tabs::TabInterface* tab1 = CreateMockTab();
  ON_CALL(*tab_list_, GetActiveTab()).WillByDefault(Return(tab1));

  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualTask task(task_id);
  EXPECT_CALL(*mock_controller_, GetContextualTaskForTab(testing::_))
      .WillRepeatedly(Return(task));
  EXPECT_CALL(*mock_controller_, GetTabsAssociatedWithTask(task_id))
      .WillRepeatedly(Return(std::vector<SessionID>{
          sessions::SessionTabHelper::IdForTab(tab1->GetContents())}));

  CreateCachedWebContentsForTesting(task_id, /*is_open=*/true);

  content::WebContents* panel_contents =
      GetWebContentsForTaskForTesting(task_id);
  ASSERT_TRUE(panel_contents);

  ON_CALL(*tab_list_, GetActiveTab()).WillByDefault(Return(tab1));

  base::RunLoop run_loop;
  EXPECT_CALL(*permission_controller_ptr, PushStateToWebUINow())
      .WillOnce([&]() { run_loop.Quit(); });
  coordinator_->OnActiveTabChanged(*tab_list_, tab1);
  run_loop.Run();
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ContextualTasksSidePanelCoordinatorTest,
       ShareTabsWithNewThread_CreatesTaskAndAttachesActiveAndValidTabs) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kContextualTasks, kContextualTasksForceEntryPointEligibility,
       kContextualTasksSidePanelRearchitecture},
      {});

  tabs::TabInterface* active_tab = CreateMockTab();
  tabs::TabInterface* valid_tab = CreateMockTab();
  tabs::TabInterface* invalid_tab = CreateMockTab();
  content::WebContentsTester::For(active_tab->GetContents())
      ->NavigateAndCommit(GURL("https://example.com/active"));
  content::WebContentsTester::For(valid_tab->GetContents())
      ->NavigateAndCommit(GURL("https://example.com/shared"));
  content::WebContentsTester::For(invalid_tab->GetContents())
      ->NavigateAndCommit(GURL("chrome://version"));

  ON_CALL(*tab_list_, GetActiveTab()).WillByDefault(Return(active_tab));
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(false));

  base::Uuid new_task_id = base::Uuid::GenerateRandomV4();
  ContextualTask new_task(new_task_id);
  EXPECT_CALL(*mock_controller_, CreateTask()).WillOnce(Return(new_task));
  EXPECT_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillOnce(Return(std::nullopt))
      .WillOnce(Return(std::nullopt))
      .WillRepeatedly(Return(new_task));
  EXPECT_CALL(
      *mock_controller_,
      AssociateTabWithTask(new_task_id, sessions::SessionTabHelper::IdForTab(
                                            active_tab->GetContents())))
      .Times(testing::AtLeast(1));
  EXPECT_CALL(
      *mock_controller_,
      AssociateTabWithTask(new_task_id, sessions::SessionTabHelper::IdForTab(
                                            valid_tab->GetContents())))
      .Times(0);
  EXPECT_CALL(
      *mock_controller_,
      AssociateTabWithTask(new_task_id, sessions::SessionTabHelper::IdForTab(
                                            invalid_tab->GetContents())))
      .Times(0);
  EXPECT_CALL(*mock_panel_host_, Show(_)).Times(1);
  EXPECT_CALL(mock_active_task_context_provider_, ClearAllLocalTabUnderlines())
      .Times(1);
  EXPECT_CALL(mock_active_task_context_provider_,
              AddLocalTabUnderline(active_tab->GetHandle(), testing::NotNull()))
      .Times(1);
  EXPECT_CALL(mock_active_task_context_provider_,
              AddLocalTabUnderline(valid_tab->GetHandle(), testing::NotNull()))
      .Times(1);
  EXPECT_CALL(mock_active_task_context_provider_,
              AddLocalTabUnderline(invalid_tab->GetHandle(), _))
      .Times(0);

  coordinator_->ShareTabsWithNewThread(
      {valid_tab->GetHandle(), invalid_tab->GetHandle()});
}

TEST_F(
    ContextualTasksSidePanelCoordinatorTest,
    ShareTabsWithNewThread_PanelAlreadyOpenInZeroState_AttachesSharedTabToCurrentTask) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kContextualTasks, kContextualTasksForceEntryPointEligibility,
       kContextualTasksSidePanelRearchitecture},
      {});

  tabs::TabInterface* active_tab = CreateMockTab();
  tabs::TabInterface* valid_tab = CreateMockTab();
  content::WebContentsTester::For(active_tab->GetContents())
      ->NavigateAndCommit(GURL("https://example.com/active"));
  content::WebContentsTester::For(valid_tab->GetContents())
      ->NavigateAndCommit(GURL("https://example.com/shared"));

  base::Uuid existing_task_id = base::Uuid::GenerateRandomV4();
  ContextualTask existing_task(existing_task_id);
  CreateCachedWebContentsWithUrlForTesting(existing_task_id, /*is_open=*/true,
                                           GURL(kAimZeroStateUrl));
  mock_panel_host_->SetWebContents(
      GetWebContentsForTaskForTesting(existing_task_id));
  ON_CALL(*tab_list_, GetActiveTab()).WillByDefault(Return(active_tab));
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(existing_task));
  ASSERT_FALSE(coordinator_->IsShowingResults());

  EXPECT_CALL(*mock_controller_, CreateTask()).Times(0);
  EXPECT_CALL(*mock_panel_host_, Show(_)).Times(0);
  EXPECT_CALL(mock_active_task_context_provider_, ClearAllLocalTabUnderlines())
      .Times(0);
  EXPECT_CALL(mock_active_task_context_provider_,
              AddLocalTabUnderline(active_tab->GetHandle(), _))
      .Times(0);
  EXPECT_CALL(
      mock_active_task_context_provider_,
      AddLocalTabUnderline(valid_tab->GetHandle(),
                           GetWebContentsForTaskForTesting(existing_task_id)))
      .Times(1);

  coordinator_->ShareTabsWithNewThread({valid_tab->GetHandle()});
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       ShareTabsWithNewThread_PanelShowingResults_StartsNewZeroStateThread) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kContextualTasks, kContextualTasksForceEntryPointEligibility,
       kContextualTasksSidePanelRearchitecture},
      {});

  tabs::TabInterface* active_tab = CreateMockTab();
  tabs::TabInterface* valid_tab = CreateMockTab();
  content::WebContentsTester::For(active_tab->GetContents())
      ->NavigateAndCommit(GURL("https://example.com/active"));
  content::WebContentsTester::For(valid_tab->GetContents())
      ->NavigateAndCommit(GURL("https://example.com/shared"));

  base::Uuid existing_task_id = base::Uuid::GenerateRandomV4();
  ContextualTask existing_task(existing_task_id);
  CreateCachedWebContentsWithUrlForTesting(
      existing_task_id, /*is_open=*/true,
      GURL(base::StrCat({kAimZeroStateUrl, "&mtid=1&q=Active+Thread"})));
  mock_panel_host_->SetWebContents(
      GetWebContentsForTaskForTesting(existing_task_id));
  ON_CALL(*tab_list_, GetActiveTab()).WillByDefault(Return(active_tab));
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(existing_task));
  ASSERT_TRUE(coordinator_->IsShowingResults());

  base::Uuid new_task_id = base::Uuid::GenerateRandomV4();
  ContextualTask new_task(new_task_id);
  EXPECT_CALL(*mock_controller_,
              DisassociateTabFromTask(existing_task_id,
                                      sessions::SessionTabHelper::IdForTab(
                                          active_tab->GetContents())))
      .WillOnce([this]() {
        ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
            .WillByDefault(Return(std::nullopt));
      });
  EXPECT_CALL(*mock_controller_, CreateTask()).WillOnce(Return(new_task));
  EXPECT_CALL(
      *mock_controller_,
      AssociateTabWithTask(new_task_id, sessions::SessionTabHelper::IdForTab(
                                            active_tab->GetContents())))
      .Times(testing::AtLeast(1))
      .WillRepeatedly([this, new_task]() {
        ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
            .WillByDefault(Return(new_task));
      });
  EXPECT_CALL(*mock_panel_host_, Show(_)).Times(1);
  EXPECT_CALL(mock_active_task_context_provider_, ClearAllLocalTabUnderlines())
      .Times(1);
  EXPECT_CALL(mock_active_task_context_provider_,
              AddLocalTabUnderline(active_tab->GetHandle(), testing::NotNull()))
      .Times(1);
  EXPECT_CALL(mock_active_task_context_provider_,
              AddLocalTabUnderline(valid_tab->GetHandle(), testing::NotNull()))
      .Times(1);

  coordinator_->ShareTabsWithNewThread({valid_tab->GetHandle()});
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       ShareTabsWithNewThread_IgnoresWhenNoValidTabs) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kContextualTasks, kContextualTasksForceEntryPointEligibility,
       kContextualTasksSidePanelRearchitecture},
      {});

  tabs::TabInterface* invalid_tab = CreateMockTab();
  content::WebContentsTester::For(invalid_tab->GetContents())
      ->NavigateAndCommit(GURL("chrome://version"));

  EXPECT_CALL(*mock_controller_, CreateTask()).Times(0);
  EXPECT_CALL(*mock_panel_host_, Show(_)).Times(0);

  coordinator_->ShareTabsWithNewThread({invalid_tab->GetHandle()});
}

// Tab handles from other profiles must be dropped whether or not the side panel
// rearchitecture is enabled, so these tests run in both configurations.
class ContextualTasksSidePanelCoordinatorProfileGateTest
    : public ContextualTasksSidePanelCoordinatorTest,
      public testing::WithParamInterface<bool> {
 protected:
  bool IsRearchitectureEnabled() const { return GetParam(); }

  void InitFeatures(base::test::ScopedFeatureList& feature_list) {
    std::vector<base::test::FeatureRef> enabled = {
        kContextualTasks, kContextualTasksForceEntryPointEligibility};
    std::vector<base::test::FeatureRef> disabled;
    (IsRearchitectureEnabled() ? enabled : disabled)
        .push_back(kContextualTasksSidePanelRearchitecture);
    feature_list.InitWithFeatures(enabled, disabled);
  }
};

INSTANTIATE_TEST_SUITE_P(All,
                         ContextualTasksSidePanelCoordinatorProfileGateTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "Rearchitecture" : "Legacy";
                         });

TEST_P(ContextualTasksSidePanelCoordinatorProfileGateTest,
       ShareTabsWithNewThread_RejectsCrossProfileOtrAndNullProfileTabs) {
  base::test::ScopedFeatureList scoped_feature_list;
  InitFeatures(scoped_feature_list);

  TestingProfile other_profile;
  Profile* otr_profile = profile_->GetPrimaryOTRProfile(true);

  std::unique_ptr<content::WebContents> cross_wc =
      content::WebContentsTester::CreateTestWebContents(&other_profile,
                                                        nullptr);
  sessions::SessionTabHelper::CreateForWebContents(cross_wc.get(),
                                                   base::NullCallback());
  content::WebContentsTester::For(cross_wc.get())
      ->NavigateAndCommit(GURL("https://example.com/cross"));
  ui::UnownedUserDataHost cross_tab_host;
  tabs::MockTabInterface cross_tab;
  ON_CALL(cross_tab, GetContents()).WillByDefault(Return(cross_wc.get()));
  ON_CALL(cross_tab, GetProfile()).WillByDefault(Return(&other_profile));
  ON_CALL(cross_tab, GetUnownedUserDataHost())
      .WillByDefault(ReturnRef(cross_tab_host));
  ON_CALL(Const(cross_tab), GetUnownedUserDataHost())
      .WillByDefault(ReturnRef(cross_tab_host));
  CountingTabContextualizationController cross_ctrl(&cross_tab);

  std::unique_ptr<content::WebContents> otr_wc =
      content::WebContentsTester::CreateTestWebContents(otr_profile, nullptr);
  sessions::SessionTabHelper::CreateForWebContents(otr_wc.get(),
                                                   base::NullCallback());
  content::WebContentsTester::For(otr_wc.get())
      ->NavigateAndCommit(GURL("https://example.com/otr"));
  ui::UnownedUserDataHost otr_tab_host;
  tabs::MockTabInterface otr_tab;
  ON_CALL(otr_tab, GetContents()).WillByDefault(Return(otr_wc.get()));
  ON_CALL(otr_tab, GetProfile()).WillByDefault(Return(otr_profile));
  ON_CALL(otr_tab, GetUnownedUserDataHost())
      .WillByDefault(ReturnRef(otr_tab_host));
  ON_CALL(Const(otr_tab), GetUnownedUserDataHost())
      .WillByDefault(ReturnRef(otr_tab_host));
  CountingTabContextualizationController otr_ctrl(&otr_tab);

  tabs::TabInterface* active_tab = CreateMockTab();
  tabs::TabInterface* same_tab = CreateMockTab();
  content::WebContentsTester::For(active_tab->GetContents())
      ->NavigateAndCommit(GURL("chrome://newtab"));
  content::WebContentsTester::For(same_tab->GetContents())
      ->NavigateAndCommit(GURL("https://example.com/same"));
  CountingTabContextualizationController same_ctrl(same_tab);
  cross_ctrl.set_return_eligible_data(true);
  otr_ctrl.set_return_eligible_data(true);
  same_ctrl.set_return_eligible_data(true);
  const SessionID same_session_id =
      sessions::SessionTabHelper::IdForTab(same_tab->GetContents());
  const SessionID cross_session_id =
      sessions::SessionTabHelper::IdForTab(cross_wc.get());
  const SessionID otr_session_id =
      sessions::SessionTabHelper::IdForTab(otr_wc.get());

  ON_CALL(*tab_list_, GetActiveTab()).WillByDefault(Return(active_tab));
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(false));

  // Foreign-only handles and null browser profile do not create a task, open
  // the panel, capture context, or add underlines.
  EXPECT_CALL(*mock_controller_, CreateTask()).Times(0);
  EXPECT_CALL(*mock_panel_host_, Show(_)).Times(0);
  EXPECT_CALL(mock_active_task_context_provider_, AddLocalTabUnderline(_, _))
      .Times(0);
  coordinator_->ShareTabsWithNewThread(
      {cross_tab.GetHandle(), otr_tab.GetHandle()});

  ON_CALL(*browser_window_, GetProfile()).WillByDefault(Return(nullptr));
  coordinator_->ShareTabsWithNewThread({same_tab->GetHandle()});
  ON_CALL(*browser_window_, GetProfile()).WillByDefault(Return(profile_.get()));
  EXPECT_EQ(cross_ctrl.get_page_context_calls(), 0);
  EXPECT_EQ(otr_ctrl.get_page_context_calls(), 0);
  EXPECT_EQ(same_ctrl.get_page_context_calls(), 0);
  testing::Mock::VerifyAndClearExpectations(mock_controller_);
  testing::Mock::VerifyAndClearExpectations(mock_panel_host_);
  testing::Mock::VerifyAndClearExpectations(
      &mock_active_task_context_provider_);

  // Mixed `{cross_tab, otr_tab, same_tab}` with zero-state panel + session
  // handle captures, associates, records, and attaches ONLY `same_tab`.
  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualTask task(task_id);
  CreateCachedWebContentsWithUrlForTesting(task_id, /*is_open=*/true,
                                           GURL(kAimZeroStateUrl));
  content::WebContents* panel_wc = GetWebContentsForTaskForTesting(task_id);
  mock_panel_host_->SetWebContents(panel_wc);
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  auto session_handle = std::make_unique<
      NiceMock<contextual_search::MockContextualSearchSessionHandle>>();
  session_handle->CheckSearchContentSharingSettings(profile_->GetPrefs());
  auto* session_ptr = session_handle.get();
  ON_CALL(*session_ptr, CreateContextToken()).WillByDefault([session_ptr]() {
    return session_ptr->ContextualSearchSessionHandle::CreateContextToken();
  });
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(panel_wc)
      ->SetTaskSession(task_id, std::move(session_handle),
                       /*input_state_model=*/nullptr);
  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(panel_wc);
  user_data->SetTaskId(task_id);

  EXPECT_CALL(*session_ptr,
              StartTabContextUploadFlow(testing::_, testing::_, testing::_))
      .Times(1);
  // Only the rearchitecture tracks shared tabs in the panel's user data, which
  // associates them with the task and records their tab ID mapping.
  EXPECT_CALL(*mock_controller_, AssociateTabWithTask(task_id, same_session_id))
      .Times(IsRearchitectureEnabled() ? 1 : 0);
  EXPECT_CALL(*mock_controller_,
              AssociateTabWithTask(task_id, cross_session_id))
      .Times(0);
  EXPECT_CALL(*mock_controller_, AssociateTabWithTask(task_id, otr_session_id))
      .Times(0);
  EXPECT_CALL(mock_active_task_context_provider_,
              AddLocalTabUnderline(cross_tab.GetHandle(), testing::_))
      .Times(0);
  EXPECT_CALL(mock_active_task_context_provider_,
              AddLocalTabUnderline(otr_tab.GetHandle(), testing::_))
      .Times(0);

  coordinator_->ShareTabsWithNewThread(
      {cross_tab.GetHandle(), otr_tab.GetHandle(), same_tab->GetHandle()});

  EXPECT_EQ(same_ctrl.get_page_context_calls(), 1);
  EXPECT_EQ(cross_ctrl.get_page_context_calls(), 0);
  EXPECT_EQ(otr_ctrl.get_page_context_calls(), 0);
  ASSERT_EQ(session_ptr->GetTabContextState().attached.size(), 1u);
  EXPECT_EQ(session_ptr->GetTabContextState().attached[0].tab_id,
            same_session_id);
  if (IsRearchitectureEnabled()) {
    EXPECT_EQ(user_data->GetSessionTabIdForTabHandle(same_tab->GetHandle()),
              same_session_id);
  }
  EXPECT_EQ(user_data->GetSessionTabIdForTabHandle(cross_tab.GetHandle()),
            std::nullopt);
  EXPECT_EQ(user_data->GetSessionTabIdForTabHandle(otr_tab.GetHandle()),
            std::nullopt);

  // `UnshareTabs` also ignores live foreign-profile handles without touching
  // local underlines or removing `same_tab`'s attached context.
  EXPECT_CALL(mock_active_task_context_provider_, RemoveLocalTabUnderline(_, _))
      .Times(0);
  coordinator_->UnshareTabs({cross_tab.GetHandle(), otr_tab.GetHandle()});
  EXPECT_EQ(session_ptr->GetTabContextState().attached.size(), 1u);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       ShareTabsWithExistingThread_SwitchesToThreadAndAttachesValidTabs) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kContextualTasks, kContextualTasksForceEntryPointEligibility,
       kContextualTasksSidePanelRearchitecture},
      {});

  tabs::TabInterface* active_tab = CreateMockTab();
  tabs::TabInterface* valid_tab = CreateMockTab();
  tabs::TabInterface* invalid_tab = CreateMockTab();
  content::WebContentsTester::For(active_tab->GetContents())
      ->NavigateAndCommit(GURL("https://example.com/active"));
  content::WebContentsTester::For(valid_tab->GetContents())
      ->NavigateAndCommit(GURL("https://example.com/shared"));
  content::WebContentsTester::For(invalid_tab->GetContents())
      ->NavigateAndCommit(GURL("chrome://version"));

  ON_CALL(*tab_list_, GetActiveTab()).WillByDefault(Return(active_tab));

  base::Uuid previous_task_id = base::Uuid::GenerateRandomV4();
  ContextualTask previous_task(previous_task_id);
  base::Uuid existing_task_id = base::Uuid::GenerateRandomV4();
  ContextualTask existing_task(existing_task_id);
  CreateCachedWebContentsWithUrlForTesting(
      existing_task_id, /*is_open=*/false,
      GURL(base::StrCat({kAimZeroStateUrl, "&mtid=1&q=Existing+Thread"})));
  EXPECT_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillOnce(Return(previous_task))
      .WillOnce(Return(previous_task))
      .WillRepeatedly(Return(existing_task));
  EXPECT_CALL(*mock_controller_,
              DisassociateTabFromTask(previous_task_id,
                                      sessions::SessionTabHelper::IdForTab(
                                          active_tab->GetContents())))
      .Times(1);
  EXPECT_CALL(*mock_controller_,
              AssociateTabWithTask(existing_task_id,
                                   sessions::SessionTabHelper::IdForTab(
                                       active_tab->GetContents())))
      .Times(testing::AtLeast(1));
  EXPECT_CALL(*mock_controller_,
              AssociateTabWithTask(existing_task_id,
                                   sessions::SessionTabHelper::IdForTab(
                                       valid_tab->GetContents())))
      .Times(0);
  EXPECT_CALL(*mock_controller_,
              AssociateTabWithTask(existing_task_id,
                                   sessions::SessionTabHelper::IdForTab(
                                       invalid_tab->GetContents())))
      .Times(0);
  EXPECT_CALL(*mock_panel_host_, Show(_)).Times(1);
  EXPECT_CALL(mock_active_task_context_provider_, ClearAllLocalTabUnderlines())
      .Times(1);
  EXPECT_CALL(mock_active_task_context_provider_,
              AddLocalTabUnderline(active_tab->GetHandle(), testing::NotNull()))
      .Times(1);
  EXPECT_CALL(mock_active_task_context_provider_,
              AddLocalTabUnderline(valid_tab->GetHandle(), testing::NotNull()))
      .Times(1);
  EXPECT_CALL(mock_active_task_context_provider_,
              AddLocalTabUnderline(invalid_tab->GetHandle(), _))
      .Times(0);

  coordinator_->ShareTabsWithExistingThread(
      existing_task_id, {valid_tab->GetHandle(), invalid_tab->GetHandle()},
      omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
  EXPECT_EQ(coordinator_->GetActiveWebContents(),
            GetWebContentsForTaskForTesting(existing_task_id));
  EXPECT_EQ(coordinator_->GetActiveEntrySource(),
            ContextualTasksPanelController::EntrySource::kOther);
}

TEST_F(
    ContextualTasksSidePanelCoordinatorTest,
    ShareTabsWithExistingThread_SameThreadPreservesLocalTabUnderlinesAndIgnoresInvalidInputs) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kContextualTasks, kContextualTasksForceEntryPointEligibility,
       kContextualTasksSidePanelRearchitecture},
      {});

  tabs::TabInterface* active_tab = CreateMockTab();
  tabs::TabInterface* valid_tab = CreateMockTab();
  tabs::TabInterface* invalid_tab = CreateMockTab();
  content::WebContentsTester::For(active_tab->GetContents())
      ->NavigateAndCommit(GURL("https://example.com/active"));
  content::WebContentsTester::For(valid_tab->GetContents())
      ->NavigateAndCommit(GURL("https://example.com/shared"));
  content::WebContentsTester::For(invalid_tab->GetContents())
      ->NavigateAndCommit(GURL("chrome://version"));

  ON_CALL(*tab_list_, GetActiveTab()).WillByDefault(Return(active_tab));

  base::Uuid existing_task_id = base::Uuid::GenerateRandomV4();
  ContextualTask existing_task(existing_task_id);
  CreateCachedWebContentsWithUrlForTesting(
      existing_task_id, /*is_open=*/true,
      GURL(base::StrCat({kAimZeroStateUrl, "&mtid=1&q=Existing+Thread"})));
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(existing_task));

  // Uncached `task_id` or empty valid tabs early-return without modifying
  // panel state or local underlines.
  EXPECT_CALL(*mock_panel_host_, Show(_)).Times(0);
  EXPECT_CALL(mock_active_task_context_provider_, ClearAllLocalTabUnderlines())
      .Times(0);
  coordinator_->ShareTabsWithExistingThread(
      base::Uuid::GenerateRandomV4(), {valid_tab->GetHandle()},
      omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
  coordinator_->ShareTabsWithExistingThread(
      existing_task_id, {invalid_tab->GetHandle()},
      omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);

  // Sharing into the already-active thread (`switching_threads == false`)
  // preserves existing local tab underlines and keeps `active_tab` associated.
  EXPECT_CALL(*mock_controller_, DisassociateTabFromTask(_, _)).Times(0);
  EXPECT_CALL(mock_active_task_context_provider_, ClearAllLocalTabUnderlines())
      .Times(0);
  EXPECT_CALL(*mock_panel_host_, Show(_)).Times(1);
  EXPECT_CALL(
      mock_active_task_context_provider_,
      AddLocalTabUnderline(active_tab->GetHandle(),
                           GetWebContentsForTaskForTesting(existing_task_id)))
      .Times(1);
  EXPECT_CALL(
      mock_active_task_context_provider_,
      AddLocalTabUnderline(valid_tab->GetHandle(),
                           GetWebContentsForTaskForTesting(existing_task_id)))
      .Times(1);

  coordinator_->ShareTabsWithExistingThread(
      existing_task_id, {valid_tab->GetHandle()},
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_PAGE_CONTEXT_MENU_ASK_GOOGLE);
  EXPECT_EQ(coordinator_->GetActiveEntrySource(),
            ContextualTasksPanelController::EntrySource::kAskGoogle);
}

TEST_P(ContextualTasksSidePanelCoordinatorProfileGateTest,
       ShareTabsWithExistingThread_RejectsCrossProfileAndOtrTabs) {
  base::test::ScopedFeatureList scoped_feature_list;
  InitFeatures(scoped_feature_list);

  TestingProfile other_profile;
  Profile* otr_profile = profile_->GetPrimaryOTRProfile(true);

  std::unique_ptr<content::WebContents> cross_wc =
      content::WebContentsTester::CreateTestWebContents(&other_profile,
                                                        nullptr);
  sessions::SessionTabHelper::CreateForWebContents(cross_wc.get(),
                                                   base::NullCallback());
  content::WebContentsTester::For(cross_wc.get())
      ->NavigateAndCommit(GURL("https://example.com/cross"));
  ui::UnownedUserDataHost cross_tab_host;
  tabs::MockTabInterface cross_tab;
  ON_CALL(cross_tab, GetContents()).WillByDefault(Return(cross_wc.get()));
  ON_CALL(cross_tab, GetProfile()).WillByDefault(Return(&other_profile));
  ON_CALL(cross_tab, GetUnownedUserDataHost())
      .WillByDefault(ReturnRef(cross_tab_host));
  ON_CALL(Const(cross_tab), GetUnownedUserDataHost())
      .WillByDefault(ReturnRef(cross_tab_host));
  CountingTabContextualizationController cross_ctrl(&cross_tab);

  std::unique_ptr<content::WebContents> otr_wc =
      content::WebContentsTester::CreateTestWebContents(otr_profile, nullptr);
  sessions::SessionTabHelper::CreateForWebContents(otr_wc.get(),
                                                   base::NullCallback());
  content::WebContentsTester::For(otr_wc.get())
      ->NavigateAndCommit(GURL("https://example.com/otr"));
  ui::UnownedUserDataHost otr_tab_host;
  tabs::MockTabInterface otr_tab;
  ON_CALL(otr_tab, GetContents()).WillByDefault(Return(otr_wc.get()));
  ON_CALL(otr_tab, GetProfile()).WillByDefault(Return(otr_profile));
  ON_CALL(otr_tab, GetUnownedUserDataHost())
      .WillByDefault(ReturnRef(otr_tab_host));
  ON_CALL(Const(otr_tab), GetUnownedUserDataHost())
      .WillByDefault(ReturnRef(otr_tab_host));
  CountingTabContextualizationController otr_ctrl(&otr_tab);

  tabs::TabInterface* active_tab = CreateMockTab();
  tabs::TabInterface* same_tab = CreateMockTab();
  content::WebContentsTester::For(active_tab->GetContents())
      ->NavigateAndCommit(GURL("chrome://newtab"));
  content::WebContentsTester::For(same_tab->GetContents())
      ->NavigateAndCommit(GURL("https://example.com/same"));
  CountingTabContextualizationController same_ctrl(same_tab);
  cross_ctrl.set_return_eligible_data(true);
  otr_ctrl.set_return_eligible_data(true);
  same_ctrl.set_return_eligible_data(true);
  const SessionID same_session_id =
      sessions::SessionTabHelper::IdForTab(same_tab->GetContents());

  ON_CALL(*tab_list_, GetActiveTab()).WillByDefault(Return(active_tab));

  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualTask task(task_id);
  CreateCachedWebContentsWithUrlForTesting(
      task_id, /*is_open=*/true,
      GURL(base::StrCat({kAimZeroStateUrl, "&mtid=1&q=Existing+Thread"})));
  content::WebContents* panel_wc = GetWebContentsForTaskForTesting(task_id);
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  auto session_handle = std::make_unique<
      NiceMock<contextual_search::MockContextualSearchSessionHandle>>();
  session_handle->CheckSearchContentSharingSettings(profile_->GetPrefs());
  auto* session_ptr = session_handle.get();
  ON_CALL(*session_ptr, CreateContextToken()).WillByDefault([session_ptr]() {
    return session_ptr->ContextualSearchSessionHandle::CreateContextToken();
  });
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(panel_wc)
      ->SetTaskSession(task_id, std::move(session_handle),
                       /*input_state_model=*/nullptr);
  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(panel_wc);
  user_data->SetTaskId(task_id);

  // Foreign-only handles and null profile early-return without showing the
  // panel or capturing context.
  EXPECT_CALL(*mock_panel_host_, Show(_)).Times(0);
  coordinator_->ShareTabsWithExistingThread(
      task_id, {cross_tab.GetHandle(), otr_tab.GetHandle()},
      omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
  ON_CALL(*browser_window_, GetProfile()).WillByDefault(Return(nullptr));
  coordinator_->ShareTabsWithExistingThread(
      task_id, {same_tab->GetHandle()},
      omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
  ON_CALL(*browser_window_, GetProfile()).WillByDefault(Return(profile_.get()));
  EXPECT_TRUE(session_ptr->GetTabContextState().attached.empty());
  testing::Mock::VerifyAndClearExpectations(mock_panel_host_);

  // Mixed `{cross_tab, otr_tab, same_tab}` captures and stages only `same_tab`.
  EXPECT_CALL(*mock_panel_host_, Show(_)).Times(1);
  EXPECT_CALL(*session_ptr,
              StartTabContextUploadFlow(testing::_, testing::_, testing::_))
      .Times(1);
  // Only the rearchitecture tracks shared tabs in the panel's user data, which
  // associates them with the task and records their tab ID mapping.
  EXPECT_CALL(*mock_controller_, AssociateTabWithTask(task_id, same_session_id))
      .Times(IsRearchitectureEnabled() ? 1 : 0);
  EXPECT_CALL(mock_active_task_context_provider_,
              AddLocalTabUnderline(cross_tab.GetHandle(), testing::_))
      .Times(0);
  EXPECT_CALL(mock_active_task_context_provider_,
              AddLocalTabUnderline(otr_tab.GetHandle(), testing::_))
      .Times(0);
  coordinator_->ShareTabsWithExistingThread(
      task_id,
      {cross_tab.GetHandle(), otr_tab.GetHandle(), same_tab->GetHandle()},
      omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
  EXPECT_EQ(same_ctrl.get_page_context_calls(), 1);
  EXPECT_EQ(cross_ctrl.get_page_context_calls(), 0);
  EXPECT_EQ(otr_ctrl.get_page_context_calls(), 0);
  ASSERT_EQ(session_ptr->GetTabContextState().attached.size(), 1u);
  EXPECT_EQ(session_ptr->GetTabContextState().attached[0].tab_id,
            same_session_id);
  if (IsRearchitectureEnabled()) {
    EXPECT_EQ(user_data->GetSessionTabIdForTabHandle(same_tab->GetHandle()),
              same_session_id);
  }
  EXPECT_EQ(user_data->GetSessionTabIdForTabHandle(cross_tab.GetHandle()),
            std::nullopt);
  EXPECT_EQ(user_data->GetSessionTabIdForTabHandle(otr_tab.GetHandle()),
            std::nullopt);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       GetAutoSuggestedTabHandle_IgnoresCrossProfileAndOtrSuggestions) {
  // The auto suggestion manager is only consulted without the rearchitecture.
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kContextualTasks}, {kContextualTasksRearchitecture,
                           kContextualTasksSidePanelRearchitecture});
  content::ScopedWebUIConfigRegistration webui_registration(
      std::make_unique<ContextualTasksUIConfig>());

  const base::Uuid task_id = base::Uuid::GenerateRandomV4();
  CreateCachedWebContentsWithUrlForTesting(
      task_id, /*is_open=*/true, GURL(chrome::kChromeUIContextualTasksURL));
  content::WebContents* panel_wc = GetWebContentsForTaskForTesting(task_id);
  ASSERT_NE(panel_wc, nullptr);
  mock_panel_host_->SetWebContents(panel_wc);
  ContextualTasksUIInterface* ui = GetWebUiInterface(panel_wc);
  ASSERT_NE(ui, nullptr);
  ContextualTasksAutoSuggestionManager* suggestion_manager =
      ui->GetAutoSuggestionManager();
  ASSERT_NE(suggestion_manager, nullptr);

  tabs::TabInterface* active_tab = tab_list_->GetActiveTab();
  tabs::TabInterface* same_profile_tab = CreateMockTab();
  ASSERT_NE(same_profile_tab, active_tab);

  TestingProfile other_profile;
  tabs::MockTabInterface cross_profile_tab;
  ON_CALL(cross_profile_tab, GetProfile())
      .WillByDefault(Return(&other_profile));
  tabs::MockTabInterface otr_tab;
  ON_CALL(otr_tab, GetProfile())
      .WillByDefault(
          Return(profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true)));

  auto suggest = [&](tabs::TabInterface* tab, std::string_view url) {
    auto info = std::make_unique<SuggestedTabInfo>();
    info->tab_id = tab->GetHandle().raw_value();
    info->url = GURL(url);
    suggestion_manager->SetCurrentSuggestion(std::move(info));
  };

  // Without a suggestion, there is no auto-suggested tab.
  EXPECT_EQ(coordinator_->GetAutoSuggestedTabHandle(), std::nullopt);

  // A suggested tab from the window's own profile is returned.
  suggest(same_profile_tab, "https://example.com/same");
  EXPECT_EQ(coordinator_->GetAutoSuggestedTabHandle(),
            same_profile_tab->GetHandle());

  // A suggested tab from another profile or from Incognito is never returned.
  // The window's own active tab is used instead.
  suggest(&cross_profile_tab, "https://example.com/cross");
  EXPECT_EQ(coordinator_->GetAutoSuggestedTabHandle(), active_tab->GetHandle());
  suggest(&otr_tab, "https://example.com/otr");
  EXPECT_EQ(coordinator_->GetAutoSuggestedTabHandle(), active_tab->GetHandle());

  // A null browser window profile fails closed instead of returning the active
  // tab.
  ON_CALL(*browser_window_, GetProfile()).WillByDefault(Return(nullptr));
  suggest(same_profile_tab, "https://example.com/same");
  EXPECT_EQ(coordinator_->GetAutoSuggestedTabHandle(), std::nullopt);
  ON_CALL(*browser_window_, GetProfile()).WillByDefault(Return(profile_.get()));

  // Without an active tab there is nothing to fall back to.
  suggest(&otr_tab, "https://example.com/otr");
  ON_CALL(*tab_list_, GetActiveTab()).WillByDefault(Return(nullptr));
  EXPECT_EQ(coordinator_->GetAutoSuggestedTabHandle(), std::nullopt);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       ThemeChangesRefreshAllCachedSidePanelWebContents) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kContextualTasks, kContextualTasksForceEntryPointEligibility,
       kContextualTasksSidePanelRearchitecture},
      {});

  ThemeService* theme_service =
      ThemeServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(theme_service, nullptr);
  theme_service->SetBrowserColorScheme(
      ThemeService::BrowserColorScheme::kLight);

  const base::Uuid active_task_id = base::Uuid::GenerateRandomV4();
  const base::Uuid zero_state_task_id = base::Uuid::GenerateRandomV4();
  const base::Uuid background_task_id = base::Uuid::GenerateRandomV4();
  const base::Uuid waiting_task_id = base::Uuid::GenerateRandomV4();
  const base::Uuid signin_task_id = base::Uuid::GenerateRandomV4();
  const base::Uuid captcha_task_id = base::Uuid::GenerateRandomV4();

  CreateCachedWebContentsForTesting(active_task_id, /*is_open=*/true);
  CreateCachedWebContentsForTesting(zero_state_task_id, /*is_open=*/false);
  CreateCachedWebContentsForTesting(background_task_id, /*is_open=*/false);
  CreateCachedWebContentsForTesting(waiting_task_id, /*is_open=*/true);
  CreateCachedWebContentsForTesting(signin_task_id, /*is_open=*/false);
  CreateCachedWebContentsForTesting(captcha_task_id, /*is_open=*/false);

  content::WebContents* active_wc =
      GetWebContentsForTaskForTesting(active_task_id);
  content::WebContents* zero_state_wc =
      GetWebContentsForTaskForTesting(zero_state_task_id);
  content::WebContents* background_wc =
      GetWebContentsForTaskForTesting(background_task_id);
  content::WebContents* waiting_wc =
      GetWebContentsForTaskForTesting(waiting_task_id);
  content::WebContents* signin_wc =
      GetWebContentsForTaskForTesting(signin_task_id);
  content::WebContents* captcha_wc =
      GetWebContentsForTaskForTesting(captcha_task_id);

  const GURL signin_url("https://login.corp.google.com/request");
  const GURL captcha_url(
      "https://www.google.com/sorry/index?continue=https://www.google.com/"
      "search");

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      active_wc, ContextualTasksUiService::AddRequiredSidePanelUrlChanges(
                     GURL(base::StrCat({kAimZeroStateUrl,
                                        "&q=hello&mstk=turn1&mtid=thread1"})),
                     active_wc));
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      zero_state_wc, ContextualTasksUiService::AddRequiredSidePanelUrlChanges(
                         GURL(kAimZeroStateUrl), zero_state_wc));
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      background_wc,
      ContextualTasksUiService::AddRequiredSidePanelUrlChanges(
          GURL("https://www.google.co.uk/search?q=bg&gl=uk"), background_wc));
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      waiting_wc, GURL("about:blank"));
  content::NavigationSimulator::NavigateAndCommitFromBrowser(signin_wc,
                                                             signin_url);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(captcha_wc,
                                                             captcha_url);

  // When side panel rearchitecture is disabled, theme changes return early
  // without mutating state or reloading cached `WebContents`.
  {
    base::test::ScopedFeatureList disabled_rearch;
    disabled_rearch.InitAndDisableFeature(
        kContextualTasksSidePanelRearchitecture);
    theme_service->SetBrowserColorScheme(
        ThemeService::BrowserColorScheme::kDark);
    EXPECT_EQ(active_wc->GetController().GetPendingEntry(), nullptr);
    theme_service->SetBrowserColorScheme(
        ThemeService::BrowserColorScheme::kLight);
  }

  // Switching Light -> Dark immediately reloads both active AIM and cached
  // background ccTLD SRP `WebContents` with `cs=1` while keeping query params
  // intact, and skips `about:blank`, sign-in, and CAPTCHA URLs.
  theme_service->SetBrowserColorScheme(ThemeService::BrowserColorScheme::kDark);

  ASSERT_NE(active_wc->GetController().GetPendingEntry(), nullptr);
  EXPECT_TRUE(ui::PageTransitionCoreTypeIs(
      active_wc->GetController().GetPendingEntry()->GetTransitionType(),
      ui::PAGE_TRANSITION_RELOAD));
  std::string cs_param;
  std::string q_param;
  std::string mstk_param;
  std::string mtid_param;
  EXPECT_TRUE(
      net::GetValueForKeyInQuery(active_wc->GetVisibleURL(), "cs", &cs_param));
  EXPECT_EQ("1", cs_param);
  EXPECT_TRUE(
      net::GetValueForKeyInQuery(active_wc->GetVisibleURL(), "q", &q_param));
  EXPECT_EQ("hello", q_param);
  EXPECT_TRUE(net::GetValueForKeyInQuery(active_wc->GetVisibleURL(), "mstk",
                                         &mstk_param));
  EXPECT_EQ("turn1", mstk_param);
  EXPECT_TRUE(net::GetValueForKeyInQuery(active_wc->GetVisibleURL(), "mtid",
                                         &mtid_param));
  EXPECT_EQ("thread1", mtid_param);

  ASSERT_NE(zero_state_wc->GetController().GetPendingEntry(), nullptr);
  EXPECT_TRUE(net::GetValueForKeyInQuery(zero_state_wc->GetVisibleURL(), "cs",
                                         &cs_param));
  EXPECT_EQ("1", cs_param);

  ASSERT_NE(background_wc->GetController().GetPendingEntry(), nullptr);
  EXPECT_TRUE(net::GetValueForKeyInQuery(background_wc->GetVisibleURL(), "cs",
                                         &cs_param));
  EXPECT_EQ("1", cs_param);
  EXPECT_TRUE(net::GetValueForKeyInQuery(background_wc->GetVisibleURL(), "q",
                                         &q_param));
  EXPECT_EQ("bg", q_param);

  EXPECT_EQ(waiting_wc->GetController().GetPendingEntry(), nullptr);
  EXPECT_TRUE(waiting_wc->GetLastCommittedURL().IsAboutBlank());
  EXPECT_EQ(signin_wc->GetController().GetPendingEntry(), nullptr);
  EXPECT_EQ(signin_wc->GetLastCommittedURL(), signin_url);
  EXPECT_EQ(captcha_wc->GetController().GetPendingEntry(), nullptr);
  EXPECT_EQ(captcha_wc->GetLastCommittedURL(), captcha_url);
  EXPECT_EQ(active_wc->GetOrCreateWebPreferences().preferred_color_scheme,
            blink::mojom::PreferredColorScheme::kDark);
  EXPECT_EQ(zero_state_wc->GetOrCreateWebPreferences().preferred_color_scheme,
            blink::mojom::PreferredColorScheme::kDark);
  EXPECT_EQ(background_wc->GetOrCreateWebPreferences().preferred_color_scheme,
            blink::mojom::PreferredColorScheme::kDark);
  EXPECT_EQ(waiting_wc->GetOrCreateWebPreferences().preferred_color_scheme,
            blink::mojom::PreferredColorScheme::kDark);
  EXPECT_EQ(signin_wc->GetOrCreateWebPreferences().preferred_color_scheme,
            blink::mojom::PreferredColorScheme::kDark);
  EXPECT_EQ(captcha_wc->GetOrCreateWebPreferences().preferred_color_scheme,
            blink::mojom::PreferredColorScheme::kDark);

  const int active_dark_pending_id =
      active_wc->GetController().GetPendingEntry()->GetUniqueID();
  const int zero_state_dark_pending_id =
      zero_state_wc->GetController().GetPendingEntry()->GetUniqueID();
  const int background_dark_pending_id =
      background_wc->GetController().GetPendingEntry()->GetUniqueID();

  // Switching Dark -> Light reloads with `cs=0`.
  theme_service->SetBrowserColorScheme(
      ThemeService::BrowserColorScheme::kLight);
  ASSERT_NE(active_wc->GetController().GetPendingEntry(), nullptr);
  const int active_light_pending_id =
      active_wc->GetController().GetPendingEntry()->GetUniqueID();
  EXPECT_NE(active_light_pending_id, active_dark_pending_id);
  EXPECT_TRUE(
      net::GetValueForKeyInQuery(active_wc->GetVisibleURL(), "cs", &cs_param));
  EXPECT_EQ("0", cs_param);
  ASSERT_NE(zero_state_wc->GetController().GetPendingEntry(), nullptr);
  EXPECT_NE(zero_state_wc->GetController().GetPendingEntry()->GetUniqueID(),
            zero_state_dark_pending_id);
  EXPECT_TRUE(net::GetValueForKeyInQuery(zero_state_wc->GetVisibleURL(), "cs",
                                         &cs_param));
  EXPECT_EQ("0", cs_param);
  ASSERT_NE(background_wc->GetController().GetPendingEntry(), nullptr);
  const int background_light_pending_id =
      background_wc->GetController().GetPendingEntry()->GetUniqueID();
  EXPECT_NE(background_light_pending_id, background_dark_pending_id);
  EXPECT_TRUE(net::GetValueForKeyInQuery(background_wc->GetVisibleURL(), "cs",
                                         &cs_param));
  EXPECT_EQ("0", cs_param);
  EXPECT_EQ(active_wc->GetOrCreateWebPreferences().preferred_color_scheme,
            blink::mojom::PreferredColorScheme::kLight);

  // Theme notifications that do not change effective dark mode must not reload.
  ui::NativeTheme* native_theme = ui::NativeTheme::GetInstanceForNativeUi();
  const ui::NativeTheme::PreferredColorScheme original_scheme =
      native_theme->preferred_color_scheme();
  absl::Cleanup restore_native_theme = [native_theme, original_scheme] {
    native_theme->set_preferred_color_scheme(original_scheme);
    native_theme->NotifyOnNativeThemeUpdated();
  };
  native_theme->set_preferred_color_scheme(
      ui::NativeTheme::PreferredColorScheme::kLight);
  native_theme->NotifyOnNativeThemeUpdated();
  theme_service->SetBrowserColorScheme(
      ThemeService::BrowserColorScheme::kSystem);
  ASSERT_NE(active_wc->GetController().GetPendingEntry(), nullptr);
  EXPECT_EQ(active_wc->GetController().GetPendingEntry()->GetUniqueID(),
            active_light_pending_id);
  ASSERT_NE(background_wc->GetController().GetPendingEntry(), nullptr);
  EXPECT_EQ(background_wc->GetController().GetPendingEntry()->GetUniqueID(),
            background_light_pending_id);

  // Flipping OS `NativeTheme` from Light -> Dark under `kSystem` dispatches via
  // `native_theme_observation_` and reloads with `cs=1`.
  native_theme->set_preferred_color_scheme(
      ui::NativeTheme::PreferredColorScheme::kDark);
  native_theme->NotifyOnNativeThemeUpdated();

  ASSERT_NE(active_wc->GetController().GetPendingEntry(), nullptr);
  EXPECT_NE(active_wc->GetController().GetPendingEntry()->GetUniqueID(),
            active_light_pending_id);
  EXPECT_TRUE(
      net::GetValueForKeyInQuery(active_wc->GetVisibleURL(), "cs", &cs_param));
  EXPECT_EQ("1", cs_param);
  ASSERT_NE(background_wc->GetController().GetPendingEntry(), nullptr);
  EXPECT_NE(background_wc->GetController().GetPendingEntry()->GetUniqueID(),
            background_light_pending_id);
  EXPECT_TRUE(net::GetValueForKeyInQuery(background_wc->GetVisibleURL(), "cs",
                                         &cs_param));
  EXPECT_EQ("1", cs_param);
  EXPECT_EQ(active_wc->GetOrCreateWebPreferences().preferred_color_scheme,
            blink::mojom::PreferredColorScheme::kDark);
}
#endif

// A same-document navigation changes the active tab's URL without changing the
// page or, necessarily, the title (e.g. a search results page switching to or
// from AI Mode), so it has to refresh the contextual task UI on its own.
TEST_F(ContextualTasksSidePanelCoordinatorTest,
       SameDocumentNavigationOnActiveTabUpdatesContextualTaskUI) {
  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));
  CreateCachedWebContentsForTesting(task.GetTaskId(), /*is_open=*/true);

  tabs::TabInterface* tab = tab_list_->GetActiveTab();
  content::WebContents* tab_contents = tab->GetContents();
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(task.GetTaskId()))
      .WillByDefault(Return(std::vector<SessionID>{
          sessions::SessionTabHelper::IdForTab(tab_contents)}));
  content::WebContentsTester::For(tab_contents)
      ->NavigateAndCommit(GURL("https://www.google.com/search?q=cats"));
  // Starts observing the active tab's WebContents.
  coordinator_->OnActiveTabChanged(*tab_list_, tab);
  ASSERT_TRUE(mock_panel_host_->GetWebContents());
  testing::Mock::VerifyAndClearExpectations(mock_controller_.get());

  EXPECT_CALL(*mock_controller_, SetLastActiveTask(task.GetTaskId()));
  content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://www.google.com/search?q=cats&udm=50"),
      tab_contents->GetPrimaryMainFrame())
      ->CommitSameDocument();
}

TEST_F(
    ContextualTasksSidePanelCoordinatorTest,
    GetRecentThreads_OrdersActiveFirstThenByRecencyAndSkipsZeroStateAndCapsAtFive) {
  base::TimeTicks base_ticks = base::TimeTicks::Now();

  // `about:blank`, non-AI Search SRPs, and zero-state AI URLs must be skipped
  // before querying task metadata.
  base::Uuid about_blank_id = base::Uuid::GenerateRandomV4();
  CreateCachedWebContentsWithUrlForTesting(about_blank_id, /*is_open=*/false,
                                           GURL("about:blank"));
  SetCacheItemLastActiveTimeForTesting(about_blank_id,
                                       base_ticks + base::Seconds(200));

  base::Uuid non_ai_srp_id = base::Uuid::GenerateRandomV4();
  CreateCachedWebContentsWithUrlForTesting(
      non_ai_srp_id, /*is_open=*/false,
      GURL("https://www.google.com/search?q=flowers&gsc=2"));
  SetCacheItemLastActiveTimeForTesting(non_ai_srp_id,
                                       base_ticks + base::Seconds(150));

  base::Uuid zero_state_id = base::Uuid::GenerateRandomV4();
  CreateCachedWebContentsWithUrlForTesting(
      zero_state_id, /*is_open=*/true,
      GURL("https://www.g.ai/search?udm=50&aep=1"));
  SetCacheItemLastActiveTimeForTesting(zero_state_id,
                                       base_ticks + base::Seconds(100));
  EXPECT_CALL(*mock_controller_, GetTabsAssociatedWithTask(zero_state_id))
      .Times(0);

  // Five inactive non-zero-state threads with increasing recency.
  std::vector<base::Uuid> thread_ids;
  for (int i = 1; i <= 5; ++i) {
    base::Uuid id = base::Uuid::GenerateRandomV4();
    thread_ids.push_back(id);
    CreateCachedWebContentsWithUrlForTesting(
        id, /*is_open=*/false,
        GURL(base::StrCat({kAimZeroStateUrl, "&mtid=", base::NumberToString(i),
                           "&q=Thread+", base::NumberToString(i)})));
    SetCacheItemLastActiveTimeForTesting(id, base_ticks + base::Seconds(i));
  }

  // Active thread in an open panel with older timestamp should appear first.
  base::Uuid active_id = base::Uuid::GenerateRandomV4();
  CreateCachedWebContentsWithUrlForTesting(
      active_id, /*is_open=*/true,
      GURL(base::StrCat({kAimZeroStateUrl, "&mtid=99&q=Active+Thread"})));
  content::WebContents* active_wc = GetWebContentsForTaskForTesting(active_id);
  SetCacheItemLastActiveTimeForTesting(active_id,
                                       base_ticks - base::Seconds(10));
  mock_panel_host_->SetWebContents(active_wc);
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));

  std::vector<ContextualTasksPanelController::RecentThreadInfo> recent =
      coordinator_->GetRecentThreads();
  ASSERT_EQ(recent.size(), 5u);
  EXPECT_EQ(recent[0].task_id, active_id);
  EXPECT_EQ(recent[0].title, u"Active Thread");
  EXPECT_EQ(recent[1].task_id, thread_ids[4]);
  EXPECT_EQ(recent[1].title, u"Thread 5");
  EXPECT_EQ(recent[2].task_id, thread_ids[3]);
  EXPECT_EQ(recent[2].title, u"Thread 4");
  EXPECT_EQ(recent[3].task_id, thread_ids[2]);
  EXPECT_EQ(recent[3].title, u"Thread 3");
  EXPECT_EQ(recent[4].task_id, thread_ids[1]);
  EXPECT_EQ(recent[4].title, u"Thread 2");

  // Once the side panel is closed, `active_wc` is no longer open, so pure
  // recency order governs instead of pinning `active_id` first.
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(false));
  recent = coordinator_->GetRecentThreads();
  ASSERT_EQ(recent.size(), 5u);
  EXPECT_EQ(recent[0].task_id, thread_ids[4]);
  EXPECT_EQ(recent[4].task_id, thread_ids[0]);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       GetRecentThreads_ResolvesFallbackTitlesAndSkipsUntitled) {
  base::TimeTicks base_ticks = base::TimeTicks::Now();

  // 1. Thread without `q=` that resolves title via
  // `ContextualTask::GetThread()`.
  base::Uuid thread_struct_id = base::Uuid::GenerateRandomV4();
  CreateCachedWebContentsWithUrlForTesting(
      thread_struct_id, /*is_open=*/false,
      GURL(base::StrCat({kAimZeroStateUrl, "&mtid=1"})));
  SetCacheItemLastActiveTimeForTesting(thread_struct_id,
                                       base_ticks + base::Seconds(3));
  SessionID tab_session_1 = SessionID::FromSerializedValue(101);
  ContextualTask task_with_thread(thread_struct_id);
  task_with_thread.AddThread(Thread(ThreadType::kAiMode, "server_id_1",
                                    "Thread Struct Title",
                                    /*last_turn_time_unix_epoch_millis=*/1));
  EXPECT_CALL(*mock_controller_, GetTabsAssociatedWithTask(thread_struct_id))
      .WillOnce(Return(std::vector<SessionID>{tab_session_1}));
  EXPECT_CALL(*mock_controller_, GetContextualTaskForTab(tab_session_1))
      .WillOnce(Return(task_with_thread));

  // 2. Thread without `q=` or `Thread` struct that resolves via
  // `task.GetTitle()`.
  base::Uuid task_title_id = base::Uuid::GenerateRandomV4();
  CreateCachedWebContentsWithUrlForTesting(
      task_title_id, /*is_open=*/false,
      GURL(base::StrCat({kAimZeroStateUrl, "&mtid=2"})));
  SetCacheItemLastActiveTimeForTesting(task_title_id,
                                       base_ticks + base::Seconds(2));
  SessionID tab_session_2 = SessionID::FromSerializedValue(102);
  ContextualTask task_with_title(task_title_id);
  task_with_title.SetTitle("Task Fallback Title");
  EXPECT_CALL(*mock_controller_, GetTabsAssociatedWithTask(task_title_id))
      .WillOnce(Return(std::vector<SessionID>{tab_session_2}));
  EXPECT_CALL(*mock_controller_, GetContextualTaskForTab(tab_session_2))
      .WillOnce(Return(task_with_title));

  // 3. Zero-state AI URL and non-zero-state `mtid=` threads without `q=` or
  // `ContextualTask` title are skipped even when `WebContents` has a non-empty
  // page title.
  base::Uuid zero_state_titled_id = base::Uuid::GenerateRandomV4();
  CreateCachedWebContentsWithUrlForTesting(
      zero_state_titled_id, /*is_open=*/false, GURL(kAimZeroStateUrl));
  content::WebContentsTester::For(
      GetWebContentsForTaskForTesting(zero_state_titled_id))
      ->SetTitle(u"Google Search");
  SetCacheItemLastActiveTimeForTesting(zero_state_titled_id,
                                       base_ticks + base::Seconds(10));
  EXPECT_CALL(*mock_controller_,
              GetTabsAssociatedWithTask(zero_state_titled_id))
      .Times(0);

  base::Uuid untitled_id = base::Uuid::GenerateRandomV4();
  CreateCachedWebContentsWithUrlForTesting(
      untitled_id, /*is_open=*/false,
      GURL(base::StrCat({kAimZeroStateUrl, "&mtid=4"})));
  content::WebContentsTester::For(GetWebContentsForTaskForTesting(untitled_id))
      ->SetTitle(u"WebContents Page Title");
  SetCacheItemLastActiveTimeForTesting(untitled_id,
                                       base_ticks + base::Seconds(11));
  EXPECT_CALL(*mock_controller_, GetTabsAssociatedWithTask(untitled_id))
      .WillOnce(Return(std::vector<SessionID>{}));

  // 4. Restored thread with whitespace-only `q=+` and whitespace-only fallback
  // `Thread::title` / `ContextualTask::GetTitle()` must be skipped rather than
  // appearing as a blank item in the tab sharing menu.
  base::Uuid whitespace_title_id = base::Uuid::GenerateRandomV4();
  CreateCachedWebContentsWithUrlForTesting(
      whitespace_title_id, /*is_open=*/false,
      GURL(base::StrCat({kAimZeroStateUrl, "&mtid=5&q=+"})));
  SetCacheItemLastActiveTimeForTesting(whitespace_title_id,
                                       base_ticks + base::Seconds(12));
  SessionID tab_session_5 = SessionID::FromSerializedValue(105);
  ContextualTask task_with_whitespace_title(whitespace_title_id);
  task_with_whitespace_title.AddThread(
      Thread(ThreadType::kAiMode, "server_id_5", "   ",
             /*last_turn_time_unix_epoch_millis=*/1));
  task_with_whitespace_title.SetTitle(" \t\n ");
  EXPECT_CALL(*mock_controller_, GetTabsAssociatedWithTask(whitespace_title_id))
      .WillOnce(Return(std::vector<SessionID>{tab_session_5}));
  EXPECT_CALL(*mock_controller_, GetContextualTaskForTab(tab_session_5))
      .WillOnce(Return(task_with_whitespace_title));

  std::vector<ContextualTasksPanelController::RecentThreadInfo> recent =
      coordinator_->GetRecentThreads();
  ASSERT_EQ(recent.size(), 2u);
  EXPECT_EQ(recent[0].task_id, thread_struct_id);
  EXPECT_EQ(recent[0].title, u"Thread Struct Title");
  EXPECT_EQ(recent[1].task_id, task_title_id);
  EXPECT_EQ(recent[1].title, u"Task Fallback Title");
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       CloseSidePanelIgnoresInProgressPermissionRequest) {
  display::test::TestScreen test_screen(
      /*create_display=*/true, /*register_screen=*/!display::Screen::Get());
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeaturesAndParameters(
      {{kContextualTasks, {}},
       {kContextualTasksEphemeralBrandedEntryPoint,
        {{"ContextualTasksEntryPoint", "toolbar-ephemeral-branded"}}}},
      {});

  tabs::TabInterface* active_tab = tab_list_->GetActiveTab();
  ASSERT_TRUE(active_tab);
  SessionID active_tab_id =
      sessions::SessionTabHelper::IdForTab(active_tab->GetContents());

  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualTask task(task_id);
  EXPECT_CALL(*mock_controller_, GetContextualTaskForTab(active_tab_id))
      .WillRepeatedly(Return(task));
  EXPECT_CALL(*mock_controller_, GetTabsAssociatedWithTask(task_id))
      .WillRepeatedly(Return(std::vector<SessionID>{active_tab_id}));

  CreateCachedWebContentsForTesting(task_id, /*is_open=*/true);
  content::WebContents* panel_contents =
      GetWebContentsForTaskForTesting(task_id);
  ASSERT_TRUE(panel_contents);
  mock_panel_host_->SetWebContents(panel_contents);
  mock_panel_host_->Show(
      ContextualTasksPanelHost::AnimationStyle::kNoAnimation);
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kVisible,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      panel_contents, GURL(permissions::MockPermissionRequest::kDefaultOrigin)
                          .Resolve("/search?udm=50&q=test"));

  auto* permission_request_manager =
      permissions::PermissionRequestManager::FromWebContents(panel_contents);
  ASSERT_TRUE(permission_request_manager);
  permissions::MockPermissionPromptFactory prompt_factory(
      permission_request_manager);
  permission_request_manager->DocumentOnLoadCompletedInPrimaryMainFrame();

  auto request = std::make_unique<permissions::MockPermissionRequest>(
      permissions::RequestType::kMicStream,
      permissions::PermissionRequestGestureType::GESTURE);
  permission_request_manager->AddRequest(panel_contents->GetPrimaryMainFrame(),
                                         std::move(request));
  prompt_factory.WaitForPermissionBubble();

  EXPECT_TRUE(permission_request_manager->IsRequestInProgress());
  EXPECT_TRUE(prompt_factory.is_visible());

  coordinator_->Close();

  EXPECT_FALSE(permission_request_manager->IsRequestInProgress());
  EXPECT_FALSE(prompt_factory.is_visible());
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ContextualTasksSidePanelCoordinatorTest,
       CloseSidePanelKeepsPermissionRequestPendingWhenPreservedUnderRearch) {
  display::test::TestScreen test_screen(
      /*create_display=*/true, /*register_screen=*/!display::Screen::Get());
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeaturesAndParameters(
      {{kContextualTasks, {}},
       {kContextualTasksSidePanelRearchitecture, {}},
       {kContextualTasksEphemeralBrandedEntryPoint,
        {{"ContextualTasksEntryPoint", "toolbar-ephemeral-branded"}}}},
      {});

  tabs::TabInterface* active_tab = tab_list_->GetActiveTab();
  ASSERT_TRUE(active_tab);
  SessionID active_tab_id =
      sessions::SessionTabHelper::IdForTab(active_tab->GetContents());

  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualTask task(task_id);
  EXPECT_CALL(*mock_controller_, GetContextualTaskForTab(active_tab_id))
      .WillRepeatedly(Return(task));
  EXPECT_CALL(*mock_controller_, GetTabsAssociatedWithTask(task_id))
      .WillRepeatedly(Return(std::vector<SessionID>{active_tab_id}));

  CreateCachedWebContentsForTesting(task_id, /*is_open=*/true);
  content::WebContents* panel_contents =
      GetWebContentsForTaskForTesting(task_id);
  ASSERT_TRUE(panel_contents);
  mock_panel_host_->SetWebContents(panel_contents);
  mock_panel_host_->Show(
      ContextualTasksPanelHost::AnimationStyle::kNoAnimation);
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kVisible,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      panel_contents, GURL(permissions::MockPermissionRequest::kDefaultOrigin)
                          .Resolve("/search?udm=50&q=test"));

  auto* permission_request_manager =
      permissions::PermissionRequestManager::FromWebContents(panel_contents);
  ASSERT_TRUE(permission_request_manager);
  permissions::MockPermissionPromptFactory prompt_factory(
      permission_request_manager);
  permission_request_manager->DocumentOnLoadCompletedInPrimaryMainFrame();

  permissions::MockPermissionRequest::MockPermissionRequestState request_state;
  auto request = std::make_unique<permissions::MockPermissionRequest>(
      permissions::RequestType::kMicStream,
      permissions::PermissionRequestGestureType::GESTURE,
      request_state.GetWeakPtr());
  permission_request_manager->AddRequest(panel_contents->GetPrimaryMainFrame(),
                                         std::move(request));
  prompt_factory.WaitForPermissionBubble();

  ASSERT_TRUE(permission_request_manager->IsRequestInProgress());
  ASSERT_TRUE(prompt_factory.is_visible());

  coordinator_->Close();

  // Closing the panel hides the WebContents while the preserved task's request
  // stays pending so reopening the panel restores the prompt.
  ASSERT_EQ(GetWebContentsForTaskForTesting(task_id), panel_contents);
  EXPECT_FALSE(prompt_factory.is_visible());
  EXPECT_TRUE(permission_request_manager->IsRequestInProgress());
  EXPECT_FALSE(request_state.cancelled);
  EXPECT_FALSE(request_state.finished);

  mock_panel_host_->Show(
      ContextualTasksPanelHost::AnimationStyle::kNoAnimation);
  EXPECT_TRUE(prompt_factory.is_visible());
}

TEST_F(
    ContextualTasksSidePanelCoordinatorTest,
    CloseSidePanelKeepsPermissionRequestPendingWhenSharedTaskOpenOnOtherTab) {
  display::test::TestScreen test_screen(
      /*create_display=*/true, /*register_screen=*/!display::Screen::Get());
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeatures(
      {kContextualTasks, kContextualTasksSidePanelTabState},
      {kContextualTasksSidePanelRearchitecture});

  tabs::TabInterface* tab_a = tab_list_->GetActiveTab();
  tabs::TabInterface* tab_b = CreateMockTab();
  ASSERT_TRUE(tab_a);
  ASSERT_TRUE(tab_b);
  SessionID tab_a_id =
      sessions::SessionTabHelper::IdForTab(tab_a->GetContents());
  SessionID tab_b_id =
      sessions::SessionTabHelper::IdForTab(tab_b->GetContents());

  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualTask task(task_id);
  ON_CALL(*mock_controller_, GetContextualTaskForTab(tab_a_id))
      .WillByDefault(Return(task));
  ON_CALL(*mock_controller_, GetContextualTaskForTab(tab_b_id))
      .WillByDefault(Return(task));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(task_id))
      .WillByDefault(Return(std::vector<SessionID>{tab_a_id, tab_b_id}));

  CreateCachedWebContentsForTesting(task_id, /*is_open=*/true);
  content::WebContents* panel_contents =
      GetWebContentsForTaskForTesting(task_id);
  ASSERT_TRUE(panel_contents);
  mock_panel_host_->SetWebContents(panel_contents);
  mock_panel_host_->Show(
      ContextualTasksPanelHost::AnimationStyle::kNoAnimation);
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kVisible,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      panel_contents, GURL(permissions::MockPermissionRequest::kDefaultOrigin)
                          .Resolve("/search?udm=50&q=test"));

  auto* permission_request_manager =
      permissions::PermissionRequestManager::FromWebContents(panel_contents);
  ASSERT_TRUE(permission_request_manager);
  permissions::MockPermissionPromptFactory prompt_factory(
      permission_request_manager);
  permission_request_manager->DocumentOnLoadCompletedInPrimaryMainFrame();

  permissions::MockPermissionRequest::MockPermissionRequestState request_state;
  auto request = std::make_unique<permissions::MockPermissionRequest>(
      permissions::RequestType::kMicStream,
      permissions::PermissionRequestGestureType::GESTURE,
      request_state.GetWeakPtr());
  permission_request_manager->AddRequest(panel_contents->GetPrimaryMainFrame(),
                                         std::move(request));
  prompt_factory.WaitForPermissionBubble();
  ASSERT_TRUE(prompt_factory.is_visible());

  // Closing the panel on Tab A while Tab B still has an open panel for the
  // shared task must hide the prompt without cancelling Tab B's pending
  // request.
  coordinator_->Close();

  ASSERT_EQ(GetWebContentsForTaskForTesting(task_id), panel_contents);
  EXPECT_FALSE(prompt_factory.is_visible());
  EXPECT_TRUE(permission_request_manager->IsRequestInProgress());
  EXPECT_FALSE(request_state.cancelled);

  mock_panel_host_->Show(
      ContextualTasksPanelHost::AnimationStyle::kNoAnimation);
  EXPECT_TRUE(prompt_factory.is_visible());
}
#else
TEST_F(ContextualTasksSidePanelCoordinatorTest,
       CloseSidePanelIgnoresPermissionRequestOnAndroidEvenWhenShared) {
  display::test::TestScreen test_screen(
      /*create_display=*/true, /*register_screen=*/!display::Screen::Get());
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeatures(
      {kContextualTasks, kContextualTasksSidePanelRearchitecture,
       kContextualTasksSidePanelTabState},
      {});

  tabs::TabInterface* tab_a = tab_list_->GetActiveTab();
  tabs::TabInterface* tab_b = CreateMockTab();
  ASSERT_TRUE(tab_a);
  ASSERT_TRUE(tab_b);
  SessionID tab_a_id =
      sessions::SessionTabHelper::IdForTab(tab_a->GetContents());
  SessionID tab_b_id =
      sessions::SessionTabHelper::IdForTab(tab_b->GetContents());

  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualTask task(task_id);
  ON_CALL(*mock_controller_, GetContextualTaskForTab(tab_a_id))
      .WillByDefault(Return(task));
  ON_CALL(*mock_controller_, GetContextualTaskForTab(tab_b_id))
      .WillByDefault(Return(task));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(task_id))
      .WillByDefault(Return(std::vector<SessionID>{tab_a_id, tab_b_id}));

  CreateCachedWebContentsForTesting(task_id, /*is_open=*/true);
  content::WebContents* panel_contents =
      GetWebContentsForTaskForTesting(task_id);
  ASSERT_TRUE(panel_contents);
  mock_panel_host_->SetWebContents(panel_contents);
  mock_panel_host_->Show(
      ContextualTasksPanelHost::AnimationStyle::kNoAnimation);
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kVisible,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      panel_contents, GURL(permissions::MockPermissionRequest::kDefaultOrigin)
                          .Resolve("/search?udm=50&q=test"));

  auto* permission_request_manager =
      permissions::PermissionRequestManager::FromWebContents(panel_contents);
  ASSERT_TRUE(permission_request_manager);
  permissions::MockPermissionPromptFactory prompt_factory(
      permission_request_manager);
  permission_request_manager->DocumentOnLoadCompletedInPrimaryMainFrame();

  permissions::MockPermissionRequest::MockPermissionRequestState request_state;
  auto request = std::make_unique<permissions::MockPermissionRequest>(
      permissions::RequestType::kMicStream,
      permissions::PermissionRequestGestureType::GESTURE,
      request_state.GetWeakPtr());
  permission_request_manager->AddRequest(panel_contents->GetPrimaryMainFrame(),
                                         std::move(request));
  prompt_factory.WaitForPermissionBubble();
  ASSERT_TRUE(prompt_factory.is_visible());

  coordinator_->Close();

  ASSERT_EQ(GetWebContentsForTaskForTesting(task_id), panel_contents);
  EXPECT_FALSE(prompt_factory.is_visible());
  EXPECT_FALSE(permission_request_manager->IsRequestInProgress());
  EXPECT_TRUE(request_state.cancelled);
  EXPECT_TRUE(request_state.finished);
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       CloseSidePanelCleansUpPermissionRequestWhenUnpreservedUnderRearch) {
  display::test::TestScreen test_screen(
      /*create_display=*/true, /*register_screen=*/!display::Screen::Get());
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeatures(
      {kContextualTasks, kContextualTasksSidePanelRearchitecture}, {});

  tabs::TabInterface* active_tab = tab_list_->GetActiveTab();
  ASSERT_TRUE(active_tab);
  SessionID active_tab_id =
      sessions::SessionTabHelper::IdForTab(active_tab->GetContents());

  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualTask task(task_id);
  ON_CALL(*mock_controller_, GetContextualTaskForTab(active_tab_id))
      .WillByDefault(Return(task));
  std::vector<SessionID> associated_tabs = {active_tab_id};
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(task_id))
      .WillByDefault(
          [&associated_tabs](const base::Uuid&) { return associated_tabs; });
  ON_CALL(*mock_controller_, DisassociateTabFromTask(task_id, active_tab_id))
      .WillByDefault([&associated_tabs](const base::Uuid&, SessionID) {
        associated_tabs.clear();
      });

  CreateCachedWebContentsForTesting(task_id, /*is_open=*/true);
  content::WebContents* panel_contents =
      GetWebContentsForTaskForTesting(task_id);
  ASSERT_TRUE(panel_contents);
  mock_panel_host_->SetWebContents(panel_contents);
  mock_panel_host_->Show(
      ContextualTasksPanelHost::AnimationStyle::kNoAnimation);
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kVisible,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  // Navigate to zero-state (`HasResults()` is false) so the task is not
  // preserved on close.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      panel_contents, GURL(permissions::MockPermissionRequest::kDefaultOrigin)
                          .Resolve("/search?udm=50"));

  auto* permission_request_manager =
      permissions::PermissionRequestManager::FromWebContents(panel_contents);
  ASSERT_TRUE(permission_request_manager);
  permissions::MockPermissionPromptFactory prompt_factory(
      permission_request_manager);
  permission_request_manager->DocumentOnLoadCompletedInPrimaryMainFrame();

  permissions::MockPermissionRequest::MockPermissionRequestState request_state;
  auto request = std::make_unique<permissions::MockPermissionRequest>(
      permissions::RequestType::kMicStream,
      permissions::PermissionRequestGestureType::GESTURE,
      request_state.GetWeakPtr());
  permission_request_manager->AddRequest(panel_contents->GetPrimaryMainFrame(),
                                         std::move(request));
  prompt_factory.WaitForPermissionBubble();
  ASSERT_TRUE(prompt_factory.is_visible());

  coordinator_->Close();

  EXPECT_EQ(GetWebContentsForTaskForTesting(task_id), nullptr);
  EXPECT_TRUE(request_state.cancelled);
  EXPECT_TRUE(request_state.finished);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest, IsShowingResults) {
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(false));
  EXPECT_FALSE(coordinator_->IsShowingResults());
  EXPECT_FALSE(coordinator_->HasResults());
  EXPECT_FALSE(IsShowingLensResults());
  EXPECT_FALSE(IsShowingAimResults());

  // 1. Open panel in AIM zero state -> false.
  base::Uuid zero_state_id = base::Uuid::GenerateRandomV4();
  CreateCachedWebContentsWithUrlForTesting(zero_state_id, /*is_open=*/true,
                                           GURL(kAimZeroStateUrl));
  content::WebContents* zero_state_wc =
      GetWebContentsForTaskForTesting(zero_state_id);
  mock_panel_host_->SetWebContents(zero_state_wc);
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(ContextualTask(zero_state_id)));
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));
  EXPECT_FALSE(coordinator_->IsShowingResults());
  EXPECT_FALSE(coordinator_->HasResults());
  EXPECT_FALSE(IsShowingLensResults());
  EXPECT_FALSE(IsShowingAimResults());

  // 1a. An unsubmitted query (added context) in AIM zero state
  // counts as having a resumable session (`HasUnsubmittedInput()` is `true`)
  // so the ephemeral and pinned buttons stay active when the side panel
  // is closed, while `IsShowingResults()` and `HasResults()` remain `false`
  // because the panel is still in zero state.
  auto* zero_state_user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          zero_state_wc);
  zero_state_user_data->set_has_unsubmitted_query(true);
  EXPECT_FALSE(coordinator_->IsShowingResults());
  EXPECT_FALSE(coordinator_->HasResults());
  EXPECT_TRUE(coordinator_->HasUnsubmittedInput());
  EXPECT_FALSE(IsShowingLensResults());
  EXPECT_FALSE(IsShowingAimResults());

  // Closing the panel with an unsubmitted query in zero state keeps
  // `HasUnsubmittedInput()` `true` while `IsShowingResults()` and
  // `HasResults()` remain `false`.
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(false));
  EXPECT_FALSE(coordinator_->IsShowingResults());
  EXPECT_FALSE(coordinator_->HasResults());
  EXPECT_TRUE(coordinator_->HasUnsubmittedInput());
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));

  zero_state_user_data->set_has_unsubmitted_query(false);
  EXPECT_FALSE(coordinator_->IsShowingResults());
  EXPECT_FALSE(coordinator_->HasResults());
  EXPECT_FALSE(coordinator_->HasUnsubmittedInput());
  EXPECT_FALSE(IsShowingLensResults());
  EXPECT_FALSE(IsShowingAimResults());

  // 1b. While a navigation to AIM results is still in progress (before commit),
  // HasResults() and IsShowingResults() are already true.
  auto pending_aim_nav = content::NavigationSimulator::CreateBrowserInitiated(
      GURL(base::StrCat({kAimZeroStateUrl, "&mtid=1&q=hello"})), zero_state_wc);
  pending_aim_nav->Start();
  EXPECT_TRUE(coordinator_->IsShowingResults());
  EXPECT_TRUE(coordinator_->HasResults());
  EXPECT_FALSE(IsShowingLensResults());
  EXPECT_TRUE(IsShowingAimResults());

  // 2. Open panel in non-zero-state AIM thread -> true (showing AIM results).
  base::Uuid active_thread_id = base::Uuid::GenerateRandomV4();
  CreateCachedWebContentsWithUrlForTesting(
      active_thread_id, /*is_open=*/true,
      GURL(base::StrCat({kAimZeroStateUrl, "&mtid=1&q=hello"})));
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(ContextualTask(active_thread_id)));
  mock_panel_host_->SetWebContents(
      GetWebContentsForTaskForTesting(active_thread_id));
  EXPECT_TRUE(coordinator_->IsShowingResults());
  EXPECT_TRUE(coordinator_->HasResults());
  EXPECT_FALSE(IsShowingLensResults());
  EXPECT_TRUE(IsShowingAimResults());

  // 3. Open panel with a Lens SRP loaded -> true (showing Lens results).
  base::Uuid lens_srp_id = base::Uuid::GenerateRandomV4();
  CreateCachedWebContentsWithUrlForTesting(
      lens_srp_id, /*is_open=*/true,
      GURL("https://www.google.com/search?lns_mode=un&vsrid=123"));
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(ContextualTask(lens_srp_id)));
  mock_panel_host_->SetWebContents(
      GetWebContentsForTaskForTesting(lens_srp_id));
  EXPECT_TRUE(coordinator_->IsShowingResults());
  EXPECT_TRUE(coordinator_->HasResults());
  EXPECT_TRUE(IsShowingLensResults());
  EXPECT_FALSE(IsShowingAimResults());

  // 3b. Open panel from Lens Overlay entry point before inner frame commits ->
  // true (showing Lens results).
  base::Uuid lens_overlay_id = base::Uuid::GenerateRandomV4();
  CreateCachedWebContentsWithUrlForTesting(
      lens_overlay_id, /*is_open=*/true, GURL("chrome://contextual-tasks"));
  SetCacheItemEntrySourceForTesting(
      lens_overlay_id, ContextualTasksPanelController::EntrySource::kLensOverlay,
      base::TimeTicks::Now());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(ContextualTask(lens_overlay_id)));
  mock_panel_host_->SetWebContents(
      GetWebContentsForTaskForTesting(lens_overlay_id));
  EXPECT_TRUE(coordinator_->IsShowingResults());
  EXPECT_TRUE(coordinator_->HasResults());
  EXPECT_TRUE(IsShowingLensResults());
  EXPECT_FALSE(IsShowingAimResults());

  // 4. Closed panel with an active thread preserved on the active tab (even
  // when the cached WebContents URL is non-HTTP) -> IsShowingResults() is
  // false, while HasResults() and IsShowingAimResults() remain true.
  base::Uuid closed_thread_id = base::Uuid::GenerateRandomV4();
  CreateCachedWebContentsWithUrlForTesting(
      closed_thread_id, /*is_open=*/false, GURL("chrome://contextual-tasks"));
  ContextualTask closed_thread_task(closed_thread_id);
  closed_thread_task.AddThread(
      Thread(ThreadType::kAiMode, "thread_1", "Title", 1000));
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(false));
  mock_panel_host_->SetWebContents(nullptr);
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(closed_thread_task));
  EXPECT_FALSE(coordinator_->IsShowingResults());
  EXPECT_TRUE(coordinator_->HasResults());
  EXPECT_FALSE(IsShowingLensResults());
  EXPECT_TRUE(IsShowingAimResults());

  // 5. Closed panel when the active tab has no associated task -> both false.
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(std::nullopt));
  EXPECT_FALSE(coordinator_->IsShowingResults());
  EXPECT_FALSE(coordinator_->HasResults());
  EXPECT_FALSE(IsShowingLensResults());
  EXPECT_FALSE(IsShowingAimResults());
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       UnshareTabs_RemovesSessionTokensAndLocalTabUnderlines) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{kContextualTasks, {}},
       {kContextualTasksForceEntryPointEligibility, {}},
       {kContextualTasksSidePanelRearchitecture, {}},
       {omnibox::kContextManagementInComposebox,
        {{"enable_tab_deselection", "true"}}}},
      {});

  EXPECT_CALL(mock_active_task_context_provider_, RefreshContext()).Times(0);
  coordinator_->UnshareTabs({});
  testing::Mock::VerifyAndClearExpectations(
      &mock_active_task_context_provider_);

  tabs::TabInterface* tab1 = CreateMockTab();
  tabs::TabInterface* tab2 = CreateMockTab();
  tabs::TabInterface* tab3 = CreateMockTab();
  content::WebContentsTester::For(tab1->GetContents())
      ->NavigateAndCommit(GURL("https://example.com/1"));
  content::WebContentsTester::For(tab2->GetContents())
      ->NavigateAndCommit(GURL("https://example.com/2"));
  content::WebContentsTester::For(tab3->GetContents())
      ->NavigateAndCommit(GURL("https://example.com/3"));
  ON_CALL(*static_cast<tabs::MockTabInterface*>(tab1), GetTitle())
      .WillByDefault(Return(u"Tab 1"));
  ON_CALL(*static_cast<tabs::MockTabInterface*>(tab2), GetTitle())
      .WillByDefault(Return(u"Tab 2"));
  ON_CALL(*static_cast<tabs::MockTabInterface*>(tab3), GetTitle())
      .WillByDefault(Return(u"Tab 3"));

  SessionID session_id1 =
      sessions::SessionTabHelper::IdForTab(tab1->GetContents());
  SessionID session_id2 =
      sessions::SessionTabHelper::IdForTab(tab2->GetContents());
  SessionID session_id3 =
      sessions::SessionTabHelper::IdForTab(tab3->GetContents());
  SetActiveTab(tab1);

  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ON_CALL(*mock_controller_, GetContextualTaskForTab(session_id1))
      .WillByDefault(Return(ContextualTask(task_id)));
  CreateCachedWebContentsWithUrlForTesting(
      task_id, /*is_open=*/true,
      GURL(base::StrCat({kAimZeroStateUrl, "&mtid=1&q=Thread"})));
  content::WebContents* panel_wc = GetWebContentsForTaskForTesting(task_id);
  ASSERT_NE(panel_wc, nullptr);
  webui::SetBrowserWindowInterface(panel_wc, browser_window_.get());
  ASSERT_TRUE(UpdateWebContentsForActiveTab());
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));

  auto session_handle = std::make_unique<
      NiceMock<contextual_search::MockContextualSearchSessionHandle>>();
  auto* session_handle_ptr = session_handle.get();

  base::UnguessableToken token1 = base::UnguessableToken::Create();
  base::UnguessableToken token2 = base::UnguessableToken::Create();
  base::UnguessableToken token3 = base::UnguessableToken::Create();

  NiceMock<contextual_search::MockContextualSearchContextController>
      mock_context_controller;
  contextual_search::FileInfo submitted_file2;
  submitted_file2.file_token = token2;
  submitted_file2.tab_session_id = session_id2;
  submitted_file2.tab_url = GURL("https://example.com/2");
  submitted_file2.tab_title = "Tab 2";
  submitted_file2.upload_status =
      contextual_search::ContextUploadStatus::kUploadSuccessful;
  lens::LensOverlayRequestId req2;
  req2.set_context_id(202);
  submitted_file2.request_id = req2;

  contextual_search::FileInfo submitted_file3;
  submitted_file3.file_token = token3;
  submitted_file3.tab_session_id = session_id3;
  submitted_file3.tab_url = GURL("https://example.com/3");
  submitted_file3.tab_title = "Tab 3";
  submitted_file3.upload_status =
      contextual_search::ContextUploadStatus::kUploadSuccessful;
  lens::LensOverlayRequestId req3;
  req3.set_context_id(303);
  submitted_file3.request_id = req3;

  ON_CALL(*session_handle_ptr, GetController())
      .WillByDefault(Return(&mock_context_controller));
  ON_CALL(*session_handle_ptr, CreateContextToken())
      .WillByDefault([session_handle_ptr]() {
        auto token = base::UnguessableToken::Create();
        session_handle_ptr->GetUploadedContextTokensForTesting().push_back(
            token);
        return token;
      });
  ON_CALL(mock_context_controller, GetFileInfo(token2))
      .WillByDefault(Return(&submitted_file2));
  ON_CALL(mock_context_controller, GetFileInfo(token3))
      .WillByDefault(Return(&submitted_file3));

  session_handle_ptr->GetUploadedContextTokensForTesting() = {token1, token2,
                                                              token3};
  session_handle_ptr->SetSubmittedContextTokens({token2, token3});
  contextual_search::TabInfo restored_tab1;
  restored_tab1.tab_id = session_id1;
  restored_tab1.url = GURL("https://example.com/1");
  restored_tab1.title = "Tab 1";
  session_handle_ptr->SetRestoredTabs({restored_tab1});
  session_handle_ptr->AttachTabPendingUpload(
      token1, session_id1, GURL("https://example.com/1"), "Tab 1");
  session_handle_ptr->AttachTabPendingUpload(
      token2, session_id2, GURL("https://example.com/2"), "Tab 2");
  session_handle_ptr->AttachTabPendingUpload(
      token3, session_id3, GURL("https://example.com/3"), "Tab 3");

  std::vector<contextual_search::FileInfo> submitted_files = {submitted_file2,
                                                              submitted_file3};
  ON_CALL(*session_handle_ptr, GetSubmittedContextFileInfos())
      .WillByDefault(Return(submitted_files));

  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(panel_wc)
      ->SetTaskSession(task_id, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(panel_wc);
  ASSERT_NE(user_data, nullptr);
  user_data->SetTaskId(task_id);
  user_data->SetContextualTasksServiceForTesting(mock_controller_);
  user_data->RecordTabIdMapping(tab1->GetHandle(), session_id1);
  user_data->RecordTabIdMapping(tab2->GetHandle(), session_id2);
  user_data->RecordTabIdMapping(tab3->GetHandle(), session_id3);

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE) && !BUILDFLAG(IS_ANDROID)
  std::vector<int32_t> updated_tab_ids;
  NiceMock<MockContextualTasksExtensionPage> mock_ext_page;
  mojo::Remote<mojom::ExtensionPageHandler> ext_handler_remote;
  auto* ext_handler =
      ContextualTasksExtensionHandler::GetOrCreateForCurrentDocument(
          panel_wc->GetPrimaryMainFrame());
  ASSERT_NE(ext_handler, nullptr);
  ON_CALL(mock_ext_page, OnTabContextUpdated(_, _, _))
      .WillByDefault([&updated_tab_ids](
                         std::vector<searchbox::mojom::TabInfoPtr> tabs,
                         const std::vector<int32_t>& /*submitted_tab_ids*/,
                         mojom::SmartTabSharingStatePtr
                         /*smart_tab_sharing_state*/) {
        updated_tab_ids.clear();
        for (const auto& t : tabs) {
          updated_tab_ids.push_back(t->tab_id);
        }
      });
  ext_handler->CreateExtensionPageHandler(
      mock_ext_page.BindAndGetRemote(),
      ext_handler_remote.BindNewPipeAndPassReceiver());
  mock_ext_page.FlushForTesting();
#else
  const int dummy_handler_id = 0;
  user_data->RegisterExtensionFrame(&dummy_handler_id);
  user_data->UpdateExtensionFrameBound(
      &dummy_handler_id, /*is_page_bound=*/true, base::DoNothing());
#endif

  EXPECT_CALL(mock_active_task_context_provider_,
              RemoveLocalTabUnderline(tab1->GetHandle(), nullptr))
      .Times(1);
  EXPECT_CALL(mock_active_task_context_provider_,
              RemoveLocalTabUnderline(tab1->GetHandle(), panel_wc))
      .Times(1);
  EXPECT_CALL(mock_active_task_context_provider_,
              RemoveLocalTabUnderline(tab2->GetHandle(), nullptr))
      .Times(1);
  EXPECT_CALL(mock_active_task_context_provider_,
              RemoveLocalTabUnderline(tab2->GetHandle(), panel_wc))
      .Times(1);
  EXPECT_CALL(mock_active_task_context_provider_, RefreshContext())
      .Times(testing::AtLeast(1));

  coordinator_->UnshareTabs(
      {tabs::TabHandle::Null(), tab1->GetHandle(), tab2->GetHandle()});
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE) && !BUILDFLAG(IS_ANDROID)
  mock_ext_page.FlushForTesting();
  EXPECT_THAT(updated_tab_ids,
              testing::ElementsAre(tab3->GetHandle().raw_value()));
#endif

  const auto& remaining_attached =
      session_handle_ptr->GetTabContextState().attached;
  ASSERT_EQ(remaining_attached.size(), 1u);
  EXPECT_EQ(remaining_attached[0].tab_id, session_id3);
  EXPECT_THAT(session_handle_ptr->GetSubmittedContextTokens(),
              testing::ElementsAre(token3));
  EXPECT_TRUE(session_handle_ptr->IsTabDeselected(
      session_id1, GURL("https://example.com/1"), "Tab 1"));
  EXPECT_TRUE(session_handle_ptr->IsTabDeselected(
      session_id2, GURL("https://example.com/2"), "Tab 2"));
  EXPECT_FALSE(session_handle_ptr->IsTabDeselected(
      session_id3, GURL("https://example.com/3"), "Tab 3"));

#if !BUILDFLAG(IS_ANDROID)
  // Submitting a follow-up query while `tab1` is the active tab must not
  // recontextualize/re-upload the unshared tab and must report `202` in
  // `removed_contexts`.
  CountingTabContextualizationController tab1_contextualization_controller(
      tab1);
  int on_submit_responses = 0;
  std::vector<uint64_t> removed_context_ids;
  user_data->SetSearchMessageDispatcherForTesting(base::BindRepeating(
      [](int* count, std::vector<uint64_t>* removed_ids,
         const lens::ClientToSearchMessage& msg) {
        if (msg.has_on_submit_query_response()) {
          ++(*count);
          for (const auto& removed :
               msg.on_submit_query_response().removed_contexts()) {
            removed_ids->push_back(removed.request_id().context_id());
          }
        }
      },
      &on_submit_responses, &removed_context_ids));
  user_data->OnHandshakeComplete();
  ON_CALL(*mock_controller_, GetContextForTask(task_id, _, _, _))
      .WillByDefault(
          [task_id, session_id1](
              const base::Uuid&, const std::set<ContextualTaskContextSource>&,
              std::unique_ptr<ContextDecorationParams>,
              base::OnceCallback<void(std::unique_ptr<ContextualTaskContext>)>
                  callback) {
            ContextualTask task_with_tab1(task_id);
            UrlResource resource(GURL("https://example.com/1"),
                                 ResourceType::kWebpage);
            resource.tab_id = session_id1;
            task_with_tab1.AddUrlResource(resource);
            std::move(callback).Run(
                std::make_unique<ContextualTaskContext>(task_with_tab1));
          });

  content::WebContentsTester::For(panel_wc)->TestDidReceiveMouseDownEvent();
  user_data->HandleOnSubmitQueryRequest();
  EXPECT_EQ(on_submit_responses, 1);
  EXPECT_THAT(removed_context_ids, testing::ElementsAre(202u));
  EXPECT_EQ(tab1_contextualization_controller.get_page_context_calls(), 0);

  // Re-sharing `tab1` clears deselected state and restores recontextualization.
  coordinator_->ShareTabsWithExistingThread(
      task_id, {tab1->GetHandle()},
      omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
  EXPECT_EQ(tab1_contextualization_controller.get_page_context_calls(), 1);
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  mock_ext_page.FlushForTesting();
#endif
  EXPECT_FALSE(session_handle_ptr->IsTabDeselected(
      session_id1, GURL("https://example.com/1"), "Tab 1"));

  const int calls_before_followup =
      tab1_contextualization_controller.get_page_context_calls();
  task_environment_.FastForwardBy(base::Milliseconds(1));
  content::WebContentsTester::For(panel_wc)->TestDidReceiveMouseDownEvent();
  user_data->HandleOnSubmitQueryRequest();
  EXPECT_EQ(on_submit_responses, 2);
  EXPECT_EQ(tab1_contextualization_controller.get_page_context_calls(),
            calls_before_followup + 1);
#endif

#if !(BUILDFLAG(ENABLE_EXTENSIONS_CORE) && !BUILDFLAG(IS_ANDROID))
  user_data->UnregisterExtensionFrame(&dummy_handler_id);
#endif
  user_data->SetSearchMessageDispatcherForTesting(base::NullCallback());
  webui::SetBrowserWindowInterface(panel_wc, nullptr);
  ON_CALL(*session_handle_ptr, GetController()).WillByDefault(Return(nullptr));
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       UnshareTabs_RemovesTabFromEveryCachedThread) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{kContextualTasks, {}},
       {kContextualTasksForceEntryPointEligibility, {}},
       {kContextualTasksSidePanelRearchitecture, {}},
       {omnibox::kContextManagementInComposebox,
        {{"enable_tab_deselection", "true"}}}},
      {});

  tabs::TabInterface* tab1 = CreateMockTab();
  tabs::TabInterface* tab2 = CreateMockTab();
  content::WebContentsTester::For(tab1->GetContents())
      ->NavigateAndCommit(GURL("https://example.com/shared"));
  content::WebContentsTester::For(tab2->GetContents())
      ->NavigateAndCommit(GURL("https://example.com/keep"));
  ON_CALL(*static_cast<tabs::MockTabInterface*>(tab1), GetTitle())
      .WillByDefault(Return(u"Shared Tab"));
  ON_CALL(*static_cast<tabs::MockTabInterface*>(tab2), GetTitle())
      .WillByDefault(Return(u"Keep Tab"));

  SessionID session_id1 =
      sessions::SessionTabHelper::IdForTab(tab1->GetContents());
  SessionID session_id2 =
      sessions::SessionTabHelper::IdForTab(tab2->GetContents());

  base::Uuid task_a = base::Uuid::GenerateRandomV4();
  base::Uuid task_b = base::Uuid::GenerateRandomV4();
  CreateCachedWebContentsWithUrlForTesting(
      task_a, /*is_open=*/true,
      GURL(base::StrCat({kAimZeroStateUrl, "&mtid=1&q=Thread+A"})));
  CreateCachedWebContentsWithUrlForTesting(
      task_b, /*is_open=*/false,
      GURL(base::StrCat({kAimZeroStateUrl, "&mtid=2&q=Thread+B"})));

  NiceMock<contextual_search::MockContextualSearchContextController>
      mock_context_controller;
  auto session_a = std::make_unique<
      NiceMock<contextual_search::MockContextualSearchSessionHandle>>();
  auto session_b = std::make_unique<
      NiceMock<contextual_search::MockContextualSearchSessionHandle>>();
  auto* session_a_ptr = session_a.get();
  auto* session_b_ptr = session_b.get();
  ON_CALL(*session_a_ptr, GetController())
      .WillByDefault(Return(&mock_context_controller));
  ON_CALL(*session_b_ptr, GetController())
      .WillByDefault(Return(&mock_context_controller));

  base::UnguessableToken token_a1 = base::UnguessableToken::Create();
  base::UnguessableToken token_b1 = base::UnguessableToken::Create();
  base::UnguessableToken token_b2 = base::UnguessableToken::Create();
  lens::LensOverlayRequestId req_a1;
  req_a1.set_context_id(11);
  lens::LensOverlayRequestId req_b1;
  req_b1.set_context_id(22);

  session_a_ptr->GetUploadedContextTokensForTesting() = {token_a1};
  session_a_ptr->AttachTabPendingUpload(
      token_a1, session_id1, GURL("https://example.com/shared"), "Shared Tab");
  contextual_search::FileInfo file_a1;
  file_a1.file_token = token_a1;
  file_a1.tab_session_id = session_id1;
  file_a1.tab_url = GURL("https://example.com/shared");
  file_a1.tab_title = "Shared Tab";
  file_a1.request_id = req_a1;
  ON_CALL(mock_context_controller, GetFileInfo(token_a1))
      .WillByDefault(Return(&file_a1));
  ON_CALL(*session_a_ptr, GetSubmittedContextFileInfos())
      .WillByDefault(Return(std::vector<contextual_search::FileInfo>{file_a1}));

  session_b_ptr->GetUploadedContextTokensForTesting() = {token_b1, token_b2};
  session_b_ptr->AttachTabPendingUpload(
      token_b1, session_id1, GURL("https://example.com/shared"), "Shared Tab");
  session_b_ptr->AttachTabPendingUpload(
      token_b2, session_id2, GURL("https://example.com/keep"), "Keep Tab");
  contextual_search::FileInfo file_b1;
  file_b1.file_token = token_b1;
  file_b1.tab_session_id = session_id1;
  file_b1.tab_url = GURL("https://example.com/shared");
  file_b1.tab_title = "Shared Tab";
  file_b1.request_id = req_b1;
  ON_CALL(mock_context_controller, GetFileInfo(token_b1))
      .WillByDefault(Return(&file_b1));
  ON_CALL(*session_b_ptr, GetSubmittedContextFileInfos())
      .WillByDefault(Return(std::vector<contextual_search::FileInfo>{file_b1}));

  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
      GetWebContentsForTaskForTesting(task_a))
      ->SetTaskSession(task_a, std::move(session_a),
                       /*input_state_model=*/nullptr);
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
      GetWebContentsForTaskForTesting(task_b))
      ->SetTaskSession(task_b, std::move(session_b),
                       /*input_state_model=*/nullptr);

  coordinator_->UnshareTabs({tab1->GetHandle()});

  EXPECT_TRUE(session_a_ptr->GetTabContextState().attached.empty());
  const auto removed_a = session_a_ptr->TakeRemovedContexts();
  ASSERT_EQ(removed_a.size(), 1u);
  EXPECT_EQ(removed_a[0].context_id(), 11);
  EXPECT_TRUE(session_a_ptr->IsTabDeselected(
      session_id1, GURL("https://example.com/shared"), "Shared Tab"));

  ASSERT_EQ(session_b_ptr->GetTabContextState().attached.size(), 1u);
  EXPECT_EQ(session_b_ptr->GetTabContextState().attached[0].tab_id,
            session_id2);
  const auto removed_b = session_b_ptr->TakeRemovedContexts();
  ASSERT_EQ(removed_b.size(), 1u);
  EXPECT_EQ(removed_b[0].context_id(), 22);
  EXPECT_TRUE(session_b_ptr->IsTabDeselected(
      session_id1, GURL("https://example.com/shared"), "Shared Tab"));
  ON_CALL(*session_a_ptr, GetController()).WillByDefault(Return(nullptr));
  ON_CALL(*session_b_ptr, GetController()).WillByDefault(Return(nullptr));
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       UnshareTabs_RevokesFullTabAiModeSession) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{kContextualTasks, {}},
       {kContextualTasksForceEntryPointEligibility, {}},
       {kContextualTasksSidePanelRearchitecture, {}},
       {omnibox::kContextManagementInComposebox,
        {{"enable_tab_deselection", "true"}}}},
      {});

  tabs::TabInterface* ai_tab = CreateMockTab();
  tabs::TabInterface* tab1 = CreateMockTab();
  tabs::TabInterface* tab2 = CreateMockTab();
  content::WebContentsTester::For(ai_tab->GetContents())
      ->NavigateAndCommit(
          GURL(base::StrCat({kAimZeroStateUrl, "&mtid=9&q=Full+Tab+AI"})));
  content::WebContentsTester::For(tab1->GetContents())
      ->NavigateAndCommit(GURL("https://example.com/1"));
  content::WebContentsTester::For(tab2->GetContents())
      ->NavigateAndCommit(GURL("https://example.com/2"));
  ON_CALL(*static_cast<tabs::MockTabInterface*>(tab1), GetTitle())
      .WillByDefault(Return(u"Tab 1"));
  ON_CALL(*static_cast<tabs::MockTabInterface*>(tab2), GetTitle())
      .WillByDefault(Return(u"Tab 2"));

  SessionID session_id1 =
      sessions::SessionTabHelper::IdForTab(tab1->GetContents());
  SessionID session_id2 =
      sessions::SessionTabHelper::IdForTab(tab2->GetContents());

  base::Uuid full_tab_task_id = base::Uuid::GenerateRandomV4();
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(false));
  webui::SetBrowserWindowInterface(ai_tab->GetContents(),
                                   browser_window_.get());
  auto* ai_user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          ai_tab->GetContents());
  ai_user_data->SetTaskId(full_tab_task_id);
  ai_user_data->RecordTabIdMapping(tab1->GetHandle(), session_id1);
  ai_user_data->RecordTabIdMapping(tab2->GetHandle(), session_id2);

  NiceMock<contextual_search::MockContextualSearchContextController>
      mock_context_controller;
  base::UnguessableToken turn1_token1 = base::UnguessableToken::Create();
  contextual_search::FileInfo controller_file1;
  controller_file1.file_token = turn1_token1;
  controller_file1.tab_session_id = session_id1;
  controller_file1.tab_url = GURL("https://example.com/1");
  controller_file1.tab_title = "Tab 1";
  lens::LensOverlayRequestId req1;
  req1.set_context_id(501);
  controller_file1.request_id = req1;

  base::UnguessableToken turn1_token2 = base::UnguessableToken::Create();
  contextual_search::FileInfo controller_file2;
  controller_file2.file_token = turn1_token2;
  controller_file2.tab_session_id = session_id2;
  controller_file2.tab_url = GURL("https://example.com/2");
  controller_file2.tab_title = "Tab 2";
  lens::LensOverlayRequestId req2;
  req2.set_context_id(502);
  controller_file2.request_id = req2;

  ON_CALL(mock_context_controller, GetFileInfo(turn1_token1))
      .WillByDefault(Return(&controller_file1));
  ON_CALL(mock_context_controller, GetFileInfo(turn1_token2))
      .WillByDefault(Return(&controller_file2));
  ON_CALL(mock_context_controller, DeleteFile(_)).WillByDefault(Return(true));

  auto full_tab_session = std::make_unique<
      NiceMock<contextual_search::MockContextualSearchSessionHandle>>();
  auto* full_tab_session_ptr = full_tab_session.get();
  ON_CALL(*full_tab_session_ptr, GetController())
      .WillByDefault(Return(&mock_context_controller));
  ON_CALL(*full_tab_session_ptr, GetSubmittedContextFileInfos())
      .WillByDefault(Return(std::vector<contextual_search::FileInfo>{
          controller_file1, controller_file2}));

  contextual_search::TabInfo restored_tab1;
  restored_tab1.tab_id = session_id1;
  restored_tab1.url = GURL("https://example.com/1");
  restored_tab1.title = "Tab 1";

  contextual_search::TabInfo restored_tab2;
  restored_tab2.tab_id = session_id2;
  restored_tab2.url = GURL("https://example.com/2");
  restored_tab2.title = "Tab 2";

  full_tab_session_ptr->SetRestoredTabs({restored_tab1, restored_tab2});
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
      ai_tab->GetContents())
      ->SetTaskSession(full_tab_task_id, std::move(full_tab_session),
                       /*input_state_model=*/nullptr);

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE) && !BUILDFLAG(IS_ANDROID)
  std::vector<int32_t> full_tab_ext_ids;
  NiceMock<MockContextualTasksExtensionPage> full_tab_ext_page;
  mojo::Remote<mojom::ExtensionPageHandler> full_tab_ext_remote;
  auto* full_tab_ext_handler =
      ContextualTasksExtensionHandler::GetOrCreateForCurrentDocument(
          ai_tab->GetContents()->GetPrimaryMainFrame());
  ON_CALL(full_tab_ext_page, OnTabContextUpdated(_, _, _))
      .WillByDefault([&full_tab_ext_ids](
                         std::vector<searchbox::mojom::TabInfoPtr> tabs,
                         const std::vector<int32_t>& /*submitted_tab_ids*/,
                         mojom::SmartTabSharingStatePtr
                         /*smart_tab_sharing_state*/) {
        full_tab_ext_ids.clear();
        for (const auto& t : tabs) {
          full_tab_ext_ids.push_back(t->tab_id);
        }
      });
  full_tab_ext_handler->CreateExtensionPageHandler(
      full_tab_ext_page.BindAndGetRemote(),
      full_tab_ext_remote.BindNewPipeAndPassReceiver());
  full_tab_ext_page.FlushForTesting();
#endif

  SetActiveTab(ai_tab);
  coordinator_->UnshareTabs({tab1->GetHandle()});
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE) && !BUILDFLAG(IS_ANDROID)
  full_tab_ext_page.FlushForTesting();
  EXPECT_THAT(full_tab_ext_ids,
              testing::ElementsAre(tab2->GetHandle().raw_value()));
#endif
  const auto removed_turn1 = full_tab_session_ptr->TakeRemovedContexts();
  ASSERT_EQ(removed_turn1.size(), 1u);
  EXPECT_EQ(removed_turn1[0].context_id(), 501);

  SetActiveTab(tab2);
  coordinator_->UnshareTabs({tab2->GetHandle()});
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE) && !BUILDFLAG(IS_ANDROID)
  full_tab_ext_page.FlushForTesting();
  EXPECT_TRUE(full_tab_ext_ids.empty());
#endif
  const auto removed_turn2 = full_tab_session_ptr->TakeRemovedContexts();
  ASSERT_EQ(removed_turn2.size(), 1u);
  EXPECT_EQ(removed_turn2[0].context_id(), 502);

  webui::SetBrowserWindowInterface(ai_tab->GetContents(), nullptr);
  ON_CALL(*full_tab_session_ptr, GetController())
      .WillByDefault(Return(nullptr));
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       UnshareTabs_RevokesZeroStateFullTabAiModeSession) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{kContextualTasks, {}},
       {kContextualTasksForceEntryPointEligibility, {}},
       {kContextualTasksSidePanelRearchitecture, {}},
       {omnibox::kContextManagementInComposebox,
        {{"enable_tab_deselection", "true"}}}},
      {});

  tabs::TabInterface* ai_tab = CreateMockTab();
  tabs::TabInterface* tab1 = CreateMockTab();
  content::WebContentsTester::For(ai_tab->GetContents())
      ->NavigateAndCommit(GURL(base::StrCat({kAimZeroStateUrl, "&aep=11"})));
  content::WebContentsTester::For(tab1->GetContents())
      ->NavigateAndCommit(GURL("https://example.com/1"));
  ON_CALL(*static_cast<tabs::MockTabInterface*>(tab1), GetTitle())
      .WillByDefault(Return(u"Tab 1"));

  SessionID session_id1 =
      sessions::SessionTabHelper::IdForTab(tab1->GetContents());

  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(false));
  webui::SetBrowserWindowInterface(ai_tab->GetContents(),
                                   browser_window_.get());
  auto* ai_user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          ai_tab->GetContents());
  ASSERT_FALSE(ai_user_data->GetEffectiveTaskId().has_value());
  ai_user_data->RecordTabIdMapping(tab1->GetHandle(), session_id1);

  NiceMock<contextual_search::MockContextualSearchContextController>
      mock_context_controller;
  base::UnguessableToken attached_token = base::UnguessableToken::Create();
  contextual_search::FileInfo controller_file;
  controller_file.file_token = attached_token;
  controller_file.tab_session_id = session_id1;
  controller_file.tab_url = GURL("https://example.com/1");
  controller_file.tab_title = "Tab 1";
  ON_CALL(mock_context_controller, GetFileInfo(attached_token))
      .WillByDefault(Return(&controller_file));
  ON_CALL(mock_context_controller, DeleteFile(_)).WillByDefault(Return(true));

  auto zero_state_session = std::make_unique<
      NiceMock<contextual_search::MockContextualSearchSessionHandle>>();
  auto* zero_state_session_ptr = zero_state_session.get();
  ON_CALL(*zero_state_session_ptr, GetController())
      .WillByDefault(Return(&mock_context_controller));
  zero_state_session_ptr->GetUploadedContextTokensForTesting() = {
      attached_token};
  zero_state_session_ptr->AttachTabPendingUpload(
      attached_token, session_id1, GURL("https://example.com/1"), "Tab 1");
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
      ai_tab->GetContents())
      ->SetTaskSession(/*task_id=*/std::nullopt, std::move(zero_state_session),
                       /*input_state_model=*/nullptr);

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE) && !BUILDFLAG(IS_ANDROID)
  std::vector<int32_t> full_tab_ext_ids;
  NiceMock<MockContextualTasksExtensionPage> full_tab_ext_page;
  mojo::Remote<mojom::ExtensionPageHandler> full_tab_ext_remote;
  auto* full_tab_ext_handler =
      ContextualTasksExtensionHandler::GetOrCreateForCurrentDocument(
          ai_tab->GetContents()->GetPrimaryMainFrame());
  ON_CALL(full_tab_ext_page, OnTabContextUpdated(_, _, _))
      .WillByDefault([&full_tab_ext_ids](
                         std::vector<searchbox::mojom::TabInfoPtr> tabs,
                         const std::vector<int32_t>& /*submitted_tab_ids*/,
                         mojom::SmartTabSharingStatePtr
                         /*smart_tab_sharing_state*/) {
        full_tab_ext_ids.clear();
        for (const auto& t : tabs) {
          full_tab_ext_ids.push_back(t->tab_id);
        }
      });
  full_tab_ext_handler->CreateExtensionPageHandler(
      full_tab_ext_page.BindAndGetRemote(),
      full_tab_ext_remote.BindNewPipeAndPassReceiver());
  full_tab_ext_page.FlushForTesting();
  EXPECT_THAT(full_tab_ext_ids,
              testing::ElementsAre(tab1->GetHandle().raw_value()));
#endif

  SetActiveTab(ai_tab);
  coordinator_->UnshareTabs({tab1->GetHandle()});
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE) && !BUILDFLAG(IS_ANDROID)
  full_tab_ext_page.FlushForTesting();
  EXPECT_TRUE(full_tab_ext_ids.empty());
#endif
  EXPECT_TRUE(zero_state_session_ptr->GetTabContextState().attached.empty());
  EXPECT_TRUE(zero_state_session_ptr->GetUploadedContextTokens().empty());

  webui::SetBrowserWindowInterface(ai_tab->GetContents(), nullptr);
  ON_CALL(*zero_state_session_ptr, GetController())
      .WillByDefault(Return(nullptr));
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       NavigationMetrics_RecordsResponseCodesAndNetError) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      kContextualTasksSidePanelRearchitecture);

  base::HistogramTester histogram_tester;
  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  CreateCachedWebContentsForTesting(task_id, /*is_open=*/true);
  content::WebContents* web_contents = GetWebContentsForTaskForTesting(task_id);
  ASSERT_TRUE(web_contents);

  // 1. Successful commit with HTTP 200 on non-zero-state URL.
  auto sim = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://www.google.com/search?q=test"),
      web_contents->GetPrimaryMainFrame());
  sim->SetResponseHeaders(
      net::HttpResponseHeaders::TryToCreate("HTTP/1.1 200 OK\r\n\r\n"));
  sim->Commit();

  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.Navigation.HttpResponseCode", 200, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.Navigation.HttpResponseCode.ExcludeZeroStateLoads", 200,
      1);
  histogram_tester.ExpectUniqueSample("ContextualTasks.Navigation.NetErrorCode",
                                      0, 1);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       NavigationMetrics_ZeroStateExcludeZeroStateLoads) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      kContextualTasksSidePanelRearchitecture);

  base::HistogramTester histogram_tester;
  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  CreateCachedWebContentsForTesting(task_id, /*is_open=*/true);
  content::WebContents* web_contents = GetWebContentsForTaskForTesting(task_id);
  ASSERT_TRUE(web_contents);

  // Navigation to zero-state URL (https://g.ai/).
  auto sim = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://g.ai/"), web_contents->GetPrimaryMainFrame());
  sim->SetResponseHeaders(
      net::HttpResponseHeaders::TryToCreate("HTTP/1.1 200 OK\r\n\r\n"));
  sim->Commit();

  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.Navigation.HttpResponseCode", 200, 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Navigation.HttpResponseCode.ExcludeZeroStateLoads", 0);
  histogram_tester.ExpectUniqueSample("ContextualTasks.Navigation.NetErrorCode",
                                      0, 1);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       NavigationMetrics_NetErrorCodeOnFailure) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      kContextualTasksSidePanelRearchitecture);

  base::HistogramTester histogram_tester;
  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  CreateCachedWebContentsForTesting(task_id, /*is_open=*/true);
  content::WebContents* web_contents = GetWebContentsForTaskForTesting(task_id);
  ASSERT_TRUE(web_contents);

  auto sim = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://www.google.com/search?q=test"),
      web_contents->GetPrimaryMainFrame());
  sim->Fail(net::ERR_TIMED_OUT);
  sim->CommitErrorPage();

  histogram_tester.ExpectBucketCount("ContextualTasks.Navigation.NetErrorCode",
                                     std::abs(net::ERR_TIMED_OUT), 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Navigation.HttpResponseCode", 0);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       NavigationMetrics_RecordedAfterTransferWebContentsFromTab) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      kContextualTasksSidePanelRearchitecture);

  base::HistogramTester histogram_tester;
  base::Uuid task_id = base::Uuid::GenerateRandomV4();

  // Create an existing cached WebContents so TransferWebContentsFromTab
  // replaces it.
  CreateCachedWebContentsForTesting(task_id, /*is_open=*/true);

  auto transferred_wc = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), nullptr);
  content::WebContents* transferred_wc_ptr = transferred_wc.get();
  coordinator_->TransferWebContentsFromTab(task_id, std::move(transferred_wc));

  auto sim = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://www.google.com/search?q=test"),
      transferred_wc_ptr->GetPrimaryMainFrame());
  sim->SetResponseHeaders(
      net::HttpResponseHeaders::TryToCreate("HTTP/1.1 200 OK\r\n\r\n"));
  sim->Commit();

  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.Navigation.HttpResponseCode", 200, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.Navigation.HttpResponseCode.ExcludeZeroStateLoads", 200,
      1);
  histogram_tester.ExpectUniqueSample("ContextualTasks.Navigation.NetErrorCode",
                                      0, 1);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       NavigationMetrics_NotRecordedWhenRearchitectureDisabled) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndDisableFeature(
      kContextualTasksSidePanelRearchitecture);

  base::HistogramTester histogram_tester;
  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  CreateCachedWebContentsForTesting(task_id, /*is_open=*/true);
  content::WebContents* web_contents = GetWebContentsForTaskForTesting(task_id);
  ASSERT_TRUE(web_contents);

  auto sim = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://www.google.com/search?q=test"),
      web_contents->GetPrimaryMainFrame());
  sim->SetResponseHeaders(
      net::HttpResponseHeaders::TryToCreate("HTTP/1.1 200 OK\r\n\r\n"));
  sim->Commit();

  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Navigation.HttpResponseCode", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Navigation.HttpResponseCode.ExcludeZeroStateLoads", 0);
  histogram_tester.ExpectTotalCount("ContextualTasks.Navigation.NetErrorCode",
                                    0);
}

namespace {

signin::AccountsInCookieJarInfo MakeAccountsInCookieJarInfo(bool signed_in) {
  gaia::ListedAccount account;
  account.email = "user@example.com";
  account.gaia_id = GaiaId("12345");
  account.valid = true;
  account.signed_out = !signed_in;
  return signin::AccountsInCookieJarInfo(/*accounts_are_fresh=*/true,
                                         {account});
}

// Re-enters `GetPanelWebContentsList()` during `WebContents` teardown, matching
// `~ContextualSearchboxHandler()` -> `RemoveLocalTabUnderline()` ->
// `IsPanelWebContents()`.
class ReentrantPanelListReader : public base::SupportsUserData::Data {
 public:
  ReentrantPanelListReader(
      ContextualTasksPanelController& controller,
      base::OnceCallback<void(std::vector<content::WebContents*>)> on_destroy)
      : controller_(controller), on_destroy_(std::move(on_destroy)) {}

  ~ReentrantPanelListReader() override {
    std::move(on_destroy_).Run(controller_->GetPanelWebContentsList());
  }

  static void Attach(
      content::WebContents* web_contents,
      ContextualTasksPanelController& controller,
      base::OnceCallback<void(std::vector<content::WebContents*>)> on_destroy) {
    web_contents->SetUserData(&kUserDataKey,
                              std::make_unique<ReentrantPanelListReader>(
                                  controller, std::move(on_destroy)));
  }

 private:
  static constexpr int kUserDataKey = 0;

  const raw_ref<ContextualTasksPanelController> controller_;
  base::OnceCallback<void(std::vector<content::WebContents*>)> on_destroy_;
};

}  // namespace

class ContextualTasksSidePanelCoordinatorWebSignOutTest
    : public ContextualTasksSidePanelCoordinatorTest {
 protected:
  explicit ContextualTasksSidePanelCoordinatorWebSignOutTest(
      bool side_panel_rearchitecture_enabled = true) {
    feature_list_.InitWithFeatureState(kContextualTasksSidePanelRearchitecture,
                                       side_panel_rearchitecture_enabled);
  }

  // Shows the panel for `task_` with a thread loaded, and returns its
  // `WebContents`.
  content::WebContents* ShowPanelWithThread() {
    ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
        .WillByDefault(Return(task_));
    ON_CALL(*mock_ui_service(), GetInitialUrlForTask(task_.GetTaskId()))
        .WillByDefault(Return(kThreadUrl));
    coordinator_->Show(
        /*transition_from_tab=*/false,
        omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT,
        /*use_no_animation=*/true);
    return GetWebContentsForTaskForTesting(task_.GetTaskId());
  }

  MockContextualTasksUiService* mock_ui_service() {
    return static_cast<MockContextualTasksUiService*>(
        ContextualTasksUiServiceFactory::GetForBrowserContext(profile_.get()));
  }

  // Makes the identity manager's cookie jar fresh, with `kTestCookieAccount`
  // signed in if `signed_in` and no accounts otherwise. The coordinator
  // observes the resulting cookie jar update.
  void SetWebSignedIn(bool signed_in) {
    std::vector<signin::CookieParamsForTest> cookie_accounts;
    if (signed_in) {
      cookie_accounts.push_back(
          {.email = "user@example.com", .gaia_id = GaiaId("12345")});
    }
    signin::SetCookieAccounts(
        IdentityManagerFactory::GetForProfile(profile_.get()),
        &test_url_loader_factory_, cookie_accounts);
  }

  // Mocks an eligibility manager for which losing eligibility keeps the panel
  // open, i.e. the side panel is available to signed-out users.
  void SetSidePanelAvailableWhenNotEligible() {
    ON_CALL(eligibility_manager_, IsSidePanelAvailable())
        .WillByDefault(Return(true));
    ON_CALL(eligibility_manager_, IsEligibleWithoutIdentity())
        .WillByDefault(Return(true));
    ON_CALL(*mock_ui_service(), GetEligibilityManager())
        .WillByDefault(Return(&eligibility_manager_));
  }

  const GURL kThreadUrl = GURL(base::StrCat({kAimZeroStateUrl, "&q=hello"}));
  const ContextualTask task_{base::Uuid::GenerateRandomV4()};
  base::test::ScopedFeatureList feature_list_;
  NiceMock<MockContextualTasksEligibilityManager> eligibility_manager_;
};

TEST_F(ContextualTasksSidePanelCoordinatorWebSignOutTest,
       ObservesIdentityManager) {
  EXPECT_TRUE(IsObservingIdentityManager());
}

TEST_F(ContextualTasksSidePanelCoordinatorWebSignOutTest,
       ResetsCachedWebContentsToZeroStateAfterWebSignOut) {
  content::WebContents* panel_contents = ShowPanelWithThread();
  ASSERT_TRUE(panel_contents);

  coordinator_->OnAccountsInCookieUpdated(
      MakeAccountsInCookieJarInfo(/*signed_in=*/true),
      GoogleServiceAuthError::AuthErrorNone());
  EXPECT_EQ(GetWebContentsForTaskForTesting(task_.GetTaskId()), panel_contents);

  // Signing out moves the panel to a new task in zero state.
  ContextualTask new_task(base::Uuid::GenerateRandomV4());
  EXPECT_CALL(*mock_controller_, CreateTask()).WillOnce(Return(new_task));
  ON_CALL(*mock_ui_service(), GetDefaultAiPageUrlForTask(new_task.GetTaskId()))
      .WillByDefault(Return(GURL(base::StrCat({kAimZeroStateUrl, "&aep=46"}))));
  coordinator_->OnAccountsInCookieUpdated(
      MakeAccountsInCookieJarInfo(/*signed_in=*/false),
      GoogleServiceAuthError::AuthErrorNone());

  EXPECT_EQ(GetWebContentsForTaskForTesting(new_task.GetTaskId()),
            panel_contents);
  EXPECT_FALSE(GetWebContentsForTaskForTesting(task_.GetTaskId()));
  EXPECT_EQ(
      panel_contents->GetController().GetPendingEntry()->GetURL(),
      ContextualTasksUiService::AddRequiredSidePanelUrlChanges(
          GURL(base::StrCat({kAimZeroStateUrl, "&aep=46"})), panel_contents));
}

TEST_F(ContextualTasksSidePanelCoordinatorWebSignOutTest,
       KeepsPanelOpenWhenNotEligibleButSidePanelAvailable) {
  // A signed-out desktop user can still use the side panel, so losing entry
  // point eligibility after a web sign-out must not close an open panel; the
  // cookie jar update resets it to a signed-out zero state instead, and the
  // eligibility change doesn't reset it a second time.
  SetSidePanelAvailableWhenNotEligible();
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));

  content::WebContents* panel_contents = ShowPanelWithThread();
  ASSERT_TRUE(panel_contents);
  EXPECT_EQ(1u, coordinator_->GetNumberOfActiveTasks());
  SetWebSignedIn(true);

  ContextualTask new_task(base::Uuid::GenerateRandomV4());
  EXPECT_CALL(*mock_controller_, CreateTask()).WillOnce(Return(new_task));
  SetWebSignedIn(false);
  EXPECT_EQ(GetWebContentsForTaskForTesting(new_task.GetTaskId()),
            panel_contents);

  EXPECT_CALL(*mock_panel_host_, Close(_)).Times(0);
  TriggerOnEligibilityChange(false);
  EXPECT_EQ(1u, coordinator_->GetNumberOfActiveTasks());
  EXPECT_EQ(GetWebContentsForTaskForTesting(new_task.GetTaskId()),
            panel_contents);
}

TEST_F(ContextualTasksSidePanelCoordinatorWebSignOutTest,
       ResetsPanelToZeroStateWhenCredentialsLostWhileSignedInToWeb) {
  // Eligibility can also be lost while the user stays signed in on the web,
  // e.g. when the primary account's refresh token is revoked. The cookie jar
  // doesn't change, so the eligibility change resets the panel instead.
  SetSidePanelAvailableWhenNotEligible();
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));

  content::WebContents* panel_contents = ShowPanelWithThread();
  ASSERT_TRUE(panel_contents);
  SetWebSignedIn(true);

  ContextualTask new_task(base::Uuid::GenerateRandomV4());
  EXPECT_CALL(*mock_controller_, CreateTask()).WillOnce(Return(new_task));
  ON_CALL(*mock_ui_service(), GetDefaultAiPageUrlForTask(new_task.GetTaskId()))
      .WillByDefault(Return(GURL(base::StrCat({kAimZeroStateUrl, "&aep=46"}))));
  EXPECT_CALL(*mock_panel_host_, Close(_)).Times(0);
  TriggerOnEligibilityChange(false);

  EXPECT_EQ(GetWebContentsForTaskForTesting(new_task.GetTaskId()),
            panel_contents);
  EXPECT_FALSE(GetWebContentsForTaskForTesting(task_.GetTaskId()));
  EXPECT_EQ(
      panel_contents->GetController().GetPendingEntry()->GetURL(),
      ContextualTasksUiService::AddRequiredSidePanelUrlChanges(
          GURL(base::StrCat({kAimZeroStateUrl, "&aep=46"})), panel_contents));
}

TEST_F(ContextualTasksSidePanelCoordinatorWebSignOutTest,
       DoesNotResetPanelWhenNotEligibleWithStaleCookieJar) {
  // While the cookie jar is being refreshed, it's unknown whether the user is
  // still signed in on the web, so the reset is left to the fresh update.
  SetSidePanelAvailableWhenNotEligible();
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));

  content::WebContents* panel_contents = ShowPanelWithThread();
  ASSERT_TRUE(panel_contents);
  coordinator_->OnAccountsInCookieUpdated(
      MakeAccountsInCookieJarInfo(/*signed_in=*/true),
      GoogleServiceAuthError::AuthErrorNone());

  EXPECT_CALL(*mock_controller_, CreateTask()).Times(0);
  TriggerOnEligibilityChange(false);
  EXPECT_EQ(GetWebContentsForTaskForTesting(task_.GetTaskId()), panel_contents);
}

TEST_F(ContextualTasksSidePanelCoordinatorWebSignOutTest,
       ClosesPanelWhenNotEligibleAndSidePanelUnavailable) {
  // When the side panel is no longer available at all (e.g. the feature or
  // the content sharing policy was turned off), losing eligibility still
  // closes the panel and discards its cache.
  NiceMock<MockContextualTasksEligibilityManager> eligibility_manager;
  ON_CALL(eligibility_manager, IsSidePanelAvailable())
      .WillByDefault(Return(false));
  ON_CALL(eligibility_manager, IsEligibleWithoutIdentity())
      .WillByDefault(Return(true));
  ON_CALL(*mock_ui_service(), GetEligibilityManager())
      .WillByDefault(Return(&eligibility_manager));
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));

  ASSERT_TRUE(ShowPanelWithThread());
  EXPECT_EQ(1u, coordinator_->GetNumberOfActiveTasks());

  EXPECT_CALL(*mock_panel_host_,
              Close(ContextualTasksPanelHost::AnimationStyle::kStandard));
  TriggerOnEligibilityChange(false);
  EXPECT_EQ(0u, coordinator_->GetNumberOfActiveTasks());
}

TEST_F(ContextualTasksSidePanelCoordinatorWebSignOutTest,
       ClosesPanelWhenNotEligibleWithoutIdentity) {
  // Losing eligibility for a reason other than identity (e.g. AIM was
  // disabled by policy or a default search engine change) closes the panel
  // even though the side panel itself is still available.
  NiceMock<MockContextualTasksEligibilityManager> eligibility_manager;
  ON_CALL(eligibility_manager, IsSidePanelAvailable())
      .WillByDefault(Return(true));
  ON_CALL(eligibility_manager, IsEligibleWithoutIdentity())
      .WillByDefault(Return(false));
  ON_CALL(*mock_ui_service(), GetEligibilityManager())
      .WillByDefault(Return(&eligibility_manager));
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));

  ASSERT_TRUE(ShowPanelWithThread());
  EXPECT_EQ(1u, coordinator_->GetNumberOfActiveTasks());

  EXPECT_CALL(*mock_panel_host_,
              Close(ContextualTasksPanelHost::AnimationStyle::kStandard));
  TriggerOnEligibilityChange(false);
  EXPECT_EQ(0u, coordinator_->GetNumberOfActiveTasks());
}

TEST_F(ContextualTasksSidePanelCoordinatorWebSignOutTest,
       ClosesPanelWhenNotEligibleWithoutEligibilityManager) {
  // Without an eligibility manager the side panel is treated as unavailable.
  ON_CALL(*mock_ui_service(), GetEligibilityManager())
      .WillByDefault(Return(nullptr));
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));

  ASSERT_TRUE(ShowPanelWithThread());
  EXPECT_EQ(1u, coordinator_->GetNumberOfActiveTasks());

  EXPECT_CALL(*mock_panel_host_,
              Close(ContextualTasksPanelHost::AnimationStyle::kStandard));
  TriggerOnEligibilityChange(false);
  EXPECT_EQ(0u, coordinator_->GetNumberOfActiveTasks());
}

TEST_F(ContextualTasksSidePanelCoordinatorWebSignOutTest,
       DoesNotResetCachedWebContentsWhenStillSignedOut) {
  content::WebContents* panel_contents = ShowPanelWithThread();
  ASSERT_TRUE(panel_contents);

  EXPECT_CALL(*mock_controller_, CreateTask()).Times(0);
  coordinator_->OnAccountsInCookieUpdated(
      MakeAccountsInCookieJarInfo(/*signed_in=*/false),
      GoogleServiceAuthError::AuthErrorNone());
  coordinator_->OnAccountsInCookieUpdated(
      MakeAccountsInCookieJarInfo(/*signed_in=*/false),
      GoogleServiceAuthError::AuthErrorNone());
  EXPECT_EQ(GetWebContentsForTaskForTesting(task_.GetTaskId()), panel_contents);
}

TEST_F(ContextualTasksSidePanelCoordinatorWebSignOutTest,
       DoesNotResetCachedWebContentsForStaleCookieJar) {
  content::WebContents* panel_contents = ShowPanelWithThread();
  ASSERT_TRUE(panel_contents);

  EXPECT_CALL(*mock_controller_, CreateTask()).Times(0);
  coordinator_->OnAccountsInCookieUpdated(
      MakeAccountsInCookieJarInfo(/*signed_in=*/true),
      GoogleServiceAuthError::AuthErrorNone());
  coordinator_->OnAccountsInCookieUpdated(
      signin::AccountsInCookieJarInfo(/*accounts_are_fresh=*/false, {}),
      GoogleServiceAuthError::AuthErrorNone());
  EXPECT_EQ(GetWebContentsForTaskForTesting(task_.GetTaskId()), panel_contents);
}

TEST_F(ContextualTasksSidePanelCoordinatorWebSignOutTest,
       ResetsPendingPanelRebuildToZeroStateAfterWebSignOut) {
  base::test::ScopedFeatureList tab_state_feature(
      kContextualTasksSidePanelTabState);
  TrackTabAssociations();
  existing_tasks_.insert(task_.GetTaskId());
  ON_CALL(*mock_ui_service(), GetInitialUrlForTask(_))
      .WillByDefault([this](const base::Uuid& id) {
        return mock_ui_service()
            ->ContextualTasksUiService::GetInitialUrlForTask(id);
      });

  coordinator_->OnAccountsInCookieUpdated(
      MakeAccountsInCookieJarInfo(/*signed_in=*/true),
      GoogleServiceAuthError::AuthErrorNone());

  const GURL saved_thread_url("https://g.ai/search?udm=50&mtid=thread1");
  tabs::TabInterface* restored_tab = CreateMockTab();
  SetTabRestoreData(restored_tab, task_.GetTaskId(), saved_thread_url);
  coordinator_->OnTabAdded(*tab_list_, restored_tab, /*index=*/1);
  const SessionID restored_tab_id =
      sessions::SessionTabHelper::IdForTab(restored_tab->GetContents());
  ASSERT_EQ(tab_to_task_[restored_tab_id], task_.GetTaskId());
  ASSERT_FALSE(GetWebContentsForTaskForTesting(task_.GetTaskId()));

  ContextualTask new_task(base::Uuid::GenerateRandomV4());
  existing_tasks_.insert(new_task.GetTaskId());
  EXPECT_CALL(*mock_controller_, CreateTask()).WillOnce(Return(new_task));
  const GURL zero_state_url("https://g.ai/search?udm=50&aep=46");
  ON_CALL(*mock_ui_service(), GetDefaultAiPageUrlForTask(new_task.GetTaskId()))
      .WillByDefault(Return(zero_state_url));
  coordinator_->OnAccountsInCookieUpdated(
      MakeAccountsInCookieJarInfo(/*signed_in=*/false),
      GoogleServiceAuthError::AuthErrorNone());

  EXPECT_EQ(tab_to_task_[restored_tab_id], new_task.GetTaskId());
  EXPECT_EQ(mock_ui_service()->GetCreationUrlForTask(new_task.GetTaskId()),
            zero_state_url);

  SetActiveTab(restored_tab);
  coordinator_->OnActiveTabChanged(*tab_list_, restored_tab);
  EXPECT_FALSE(GetWebContentsForTaskForTesting(task_.GetTaskId()));
  content::WebContents* rebuilt_contents =
      GetWebContentsForTaskForTesting(new_task.GetTaskId());
  ASSERT_TRUE(rebuilt_contents);
  ASSERT_TRUE(rebuilt_contents->GetController().GetPendingEntry());
  std::string mtid;
  EXPECT_FALSE(net::GetValueForKeyInQuery(
      rebuilt_contents->GetController().GetPendingEntry()->GetURL(), "mtid",
      &mtid));
  EXPECT_TRUE(ShouldBeOpen());
}

TEST_F(ContextualTasksSidePanelCoordinatorWebSignOutTest,
       ResetsSharedTabScopedTaskToZeroStateAfterWebSignOut) {
  base::test::ScopedFeatureList tab_state_feature(
      kContextualTasksSidePanelTabState);
  TrackTabAssociations();
  ON_CALL(*mock_controller_, DisassociateTabFromTask(_, _))
      .WillByDefault([this](const base::Uuid& task_id, SessionID tab_id) {
        if (auto it = tab_to_task_.find(tab_id);
            it != tab_to_task_.end() && it->second == task_id) {
          tab_to_task_.erase(it);
        }
      });

  existing_tasks_.insert(task_.GetTaskId());
  tabs::TabInterface* active_tab = tab_list_->GetActiveTab();
  tabs::TabInterface* background_tab = CreateMockTab();
  const SessionID active_tab_id =
      sessions::SessionTabHelper::IdForTab(active_tab->GetContents());
  const SessionID background_tab_id =
      sessions::SessionTabHelper::IdForTab(background_tab->GetContents());
  tab_to_task_[active_tab_id] = task_.GetTaskId();
  tab_to_task_[background_tab_id] = task_.GetTaskId();

  ON_CALL(*mock_ui_service(), GetInitialUrlForTask(task_.GetTaskId()))
      .WillByDefault(Return(kThreadUrl));
  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT,
      /*use_no_animation=*/true);
  content::WebContents* panel_contents =
      GetWebContentsForTaskForTesting(task_.GetTaskId());
  ASSERT_TRUE(panel_contents);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      panel_contents,
      GURL(base::StrCat({kAimZeroStateUrl, "&mtid=thread1&q=hello"})));

  coordinator_->OnAccountsInCookieUpdated(
      MakeAccountsInCookieJarInfo(/*signed_in=*/true),
      GoogleServiceAuthError::AuthErrorNone());

  ContextualTask new_task(base::Uuid::GenerateRandomV4());
  existing_tasks_.insert(new_task.GetTaskId());
  EXPECT_CALL(*mock_controller_, CreateTask()).WillOnce(Return(new_task));
  ON_CALL(*mock_ui_service(), GetDefaultAiPageUrlForTask(new_task.GetTaskId()))
      .WillByDefault(Return(GURL(base::StrCat({kAimZeroStateUrl, "&aep=46"}))));
  coordinator_->OnAccountsInCookieUpdated(
      MakeAccountsInCookieJarInfo(/*signed_in=*/false),
      GoogleServiceAuthError::AuthErrorNone());

  EXPECT_EQ(tab_to_task_[active_tab_id], new_task.GetTaskId());
  EXPECT_EQ(tab_to_task_[background_tab_id], new_task.GetTaskId());
  EXPECT_FALSE(GetWebContentsForTaskForTesting(task_.GetTaskId()));
  EXPECT_EQ(GetWebContentsForTaskForTesting(new_task.GetTaskId()),
            panel_contents);

  SetActiveTab(background_tab);
  coordinator_->OnActiveTabChanged(*tab_list_, background_tab);
  EXPECT_EQ(coordinator_->GetActiveWebContents(), panel_contents);
  EXPECT_FALSE(GetWebContentsForTaskForTesting(task_.GetTaskId()));
}

TEST_F(ContextualTasksSidePanelCoordinatorWebSignOutTest,
       ResetsCachedWebContentsToZeroStateAfterOffTheRecordCookieSignOut) {
  content::WebContents* panel_contents = ShowPanelWithThread();
  ASSERT_TRUE(panel_contents);

  network::mojom::CookieManager* cookie_manager =
      profile_->GetDefaultStoragePartition()
          ->GetCookieManagerForBrowserProcess();
  std::unique_ptr<net::CanonicalCookie> cookie =
      net::CanonicalCookie::CreateSanitizedCookie(
          GaiaUrls::GetInstance()->secure_google_url(),
          GaiaConstants::kGaiaSigninCookieName, "cookie_value", ".google.com",
          "/", base::Time::Now(), base::Time::Now() + base::Days(1),
          base::Time::Now(), /*secure=*/true, /*http_only=*/false,
          net::CookieSameSite::NO_RESTRICTION, net::COOKIE_PRIORITY_DEFAULT,
          /*partition_key=*/std::nullopt, /*status=*/nullptr);
  ASSERT_TRUE(cookie);

  base::test::TestFuture<net::CookieAccessResult> set_cookie_future;
  cookie_manager->SetCanonicalCookie(
      *cookie, GaiaUrls::GetInstance()->secure_google_url(),
      net::CookieOptions::MakeAllInclusive(), set_cookie_future.GetCallback());
  ASSERT_TRUE(set_cookie_future.Take().status.IsInclude());

  coordinator_->OnCookieChange(net::CookieChangeInfo(
      *cookie, net::CookieAccessResult(), net::CookieChangeCause::INSERTED));
  base::test::TestFuture<void> flush_future;
  cookie_manager->FlushCookieStore(flush_future.GetCallback());
  ASSERT_TRUE(flush_future.Wait());
  EXPECT_EQ(GetWebContentsForTaskForTesting(task_.GetTaskId()), panel_contents);

  // Deleting the Gaia sign-in cookie moves the panel to a new zero-state task.
  ContextualTask new_task(base::Uuid::GenerateRandomV4());
  EXPECT_CALL(*mock_controller_, CreateTask()).WillOnce(Return(new_task));
  ON_CALL(*mock_ui_service(), GetDefaultAiPageUrlForTask(new_task.GetTaskId()))
      .WillByDefault(Return(GURL(base::StrCat({kAimZeroStateUrl, "&aep=46"}))));

  network::mojom::CookieDeletionFilterPtr filter =
      network::mojom::CookieDeletionFilter::New();
  base::test::TestFuture<uint32_t> delete_future;
  cookie_manager->DeleteCookies(std::move(filter), delete_future.GetCallback());
  EXPECT_GT(delete_future.Take(), 0u);

  coordinator_->OnCookieChange(net::CookieChangeInfo(
      *cookie, net::CookieAccessResult(), net::CookieChangeCause::EXPLICIT));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return GetWebContentsForTaskForTesting(new_task.GetTaskId()) ==
           panel_contents;
  }));
  EXPECT_FALSE(GetWebContentsForTaskForTesting(task_.GetTaskId()));
}

// Web sign-out handling without the side panel rearchitecture, where the
// panel hosts the thread inside the chrome://contextual-tasks WebUI.
class ContextualTasksSidePanelCoordinatorLegacyWebSignOutTest
    : public ContextualTasksSidePanelCoordinatorWebSignOutTest {
 protected:
  ContextualTasksSidePanelCoordinatorLegacyWebSignOutTest()
      : ContextualTasksSidePanelCoordinatorWebSignOutTest(
            /*side_panel_rearchitecture_enabled=*/false) {}

  void SetUp() override {
    ContextualTasksSidePanelCoordinatorWebSignOutTest::SetUp();
    if (IsSkipped()) {
      return;
    }
    TrackTabAssociations();
    ON_CALL(*mock_controller_, DisassociateTabFromTask(_, _))
        .WillByDefault([this](const base::Uuid& task_id, SessionID tab_id) {
          if (auto it = tab_to_task_.find(tab_id);
              it != tab_to_task_.end() && it->second == task_id) {
            tab_to_task_.erase(it);
          }
        });
    ON_CALL(*mock_ui_service(), GetContextualTaskUrlForTask(_))
        .WillByDefault([](const base::Uuid& task_id) {
          return GURL(base::StrCat({"chrome://contextual-tasks/?task=",
                                    task_id.AsLowercaseString()}));
        });
    // Clear the webview partition cookies synchronously by default.
    ON_CALL(*mock_ui_service(), ClearWebviewPartitionCookies(_))
        .WillByDefault(
            [](base::OnceClosure callback) { std::move(callback).Run(); });
    existing_tasks_.insert(task_.GetTaskId());
  }

  // Associates `tab` with `task_` and shows its panel, returning the panel's
  // `WebContents`.
  content::WebContents* ShowLegacyPanelForTab(tabs::TabInterface* tab) {
    tab_to_task_[sessions::SessionTabHelper::IdForTab(tab->GetContents())] =
        task_.GetTaskId();
    SetActiveTab(tab);
    ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
        .WillByDefault(Return(true));
    coordinator_->Show(
        /*transition_from_tab=*/false,
        omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT,
        /*use_no_animation=*/true);
    return GetWebContentsForTaskForTesting(task_.GetTaskId());
  }

  void SignIn() {
    coordinator_->OnAccountsInCookieUpdated(
        MakeAccountsInCookieJarInfo(/*signed_in=*/true),
        GoogleServiceAuthError::AuthErrorNone());
  }

  // Signs out, expecting the coordinator to create `new_task` as the
  // replacement zero-state task.
  void SignOutExpectingNewTask(const ContextualTask& new_task) {
    existing_tasks_.insert(new_task.GetTaskId());
    EXPECT_CALL(*mock_controller_, CreateTask()).WillOnce(Return(new_task));
    coordinator_->OnAccountsInCookieUpdated(
        MakeAccountsInCookieJarInfo(/*signed_in=*/false),
        GoogleServiceAuthError::AuthErrorNone());
  }
};

TEST_F(ContextualTasksSidePanelCoordinatorLegacyWebSignOutTest,
       ObservesIdentityManager) {
  EXPECT_TRUE(IsObservingIdentityManager());
}

TEST_F(ContextualTasksSidePanelCoordinatorLegacyWebSignOutTest,
       KeepsPanelOpenWhenNotEligibleButSidePanelAvailable) {
  SetSidePanelAvailableWhenNotEligible();

  content::WebContents* panel_contents =
      ShowLegacyPanelForTab(tab_list_->GetActiveTab());
  ASSERT_TRUE(panel_contents);

  EXPECT_CALL(*mock_panel_host_, Close(_)).Times(0);
  TriggerOnEligibilityChange(false);
  EXPECT_EQ(1u, coordinator_->GetNumberOfActiveTasks());
  EXPECT_EQ(GetWebContentsForTaskForTesting(task_.GetTaskId()), panel_contents);
}

TEST_F(ContextualTasksSidePanelCoordinatorLegacyWebSignOutTest,
       ResetsPanelToZeroStateWhenCredentialsLostWhileSignedInToWeb) {
  SetSidePanelAvailableWhenNotEligible();
  tabs::TabInterface* active_tab = tab_list_->GetActiveTab();
  const SessionID active_tab_id =
      sessions::SessionTabHelper::IdForTab(active_tab->GetContents());
  content::WebContents* panel_contents = ShowLegacyPanelForTab(active_tab);
  ASSERT_TRUE(panel_contents);
  base::WeakPtr<content::WebContents> old_panel_contents =
      panel_contents->GetWeakPtr();
  SetWebSignedIn(true);

  // Losing eligibility while still signed in on the web rebuilds the panel in
  // zero state for a new task, like a web sign-out does.
  ContextualTask new_task(base::Uuid::GenerateRandomV4());
  existing_tasks_.insert(new_task.GetTaskId());
  EXPECT_CALL(*mock_controller_, CreateTask()).WillOnce(Return(new_task));
  EXPECT_CALL(*mock_panel_host_, Close(_)).Times(0);
  TriggerOnEligibilityChange(false);

  EXPECT_EQ(tab_to_task_[active_tab_id], new_task.GetTaskId());
  EXPECT_FALSE(old_panel_contents);
  EXPECT_FALSE(GetWebContentsForTaskForTesting(task_.GetTaskId()));
  content::WebContents* rebuilt_contents =
      GetWebContentsForTaskForTesting(new_task.GetTaskId());
  ASSERT_TRUE(rebuilt_contents);
  ASSERT_TRUE(rebuilt_contents->GetController().GetPendingEntry());
  EXPECT_EQ(
      rebuilt_contents->GetController().GetPendingEntry()->GetURL(),
      mock_ui_service()->GetContextualTaskUrlForTask(new_task.GetTaskId()));
}

TEST_F(ContextualTasksSidePanelCoordinatorLegacyWebSignOutTest,
       RebuildsOpenPanelInZeroStateAfterWebSignOut) {
  tabs::TabInterface* active_tab = tab_list_->GetActiveTab();
  const SessionID active_tab_id =
      sessions::SessionTabHelper::IdForTab(active_tab->GetContents());
  content::WebContents* panel_contents = ShowLegacyPanelForTab(active_tab);
  ASSERT_TRUE(panel_contents);
  base::WeakPtr<content::WebContents> old_panel_contents =
      panel_contents->GetWeakPtr();
  SignIn();
  EXPECT_EQ(GetWebContentsForTaskForTesting(task_.GetTaskId()), panel_contents);
  // Bypass the mock to record an entry point for the old task.
  constexpr omnibox::ChromeAimEntryPoint kEntryPoint = omnibox::
      ChromeAimEntryPoint::DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT;
  mock_ui_service()->ContextualTasksUiService::SetInitialEntryPointForTask(
      task_.GetTaskId(), kEntryPoint);

  // Signing out keeps the panel open, but moves the tab to a new task and
  // rebuilds the panel in zero state rather than keeping the signed-in thread.
  // The old task's entry point carries over to the new task.
  EXPECT_CALL(*mock_panel_host_, Close(_)).Times(0);
  ContextualTask new_task(base::Uuid::GenerateRandomV4());
  EXPECT_CALL(*mock_ui_service(),
              SetInitialEntryPointForTask(new_task.GetTaskId(), kEntryPoint));
  // Hold the webview partition cookie clearing to check that the panel is
  // only rebuilt once the signed-out account's cookies are gone.
  base::OnceClosure cookies_cleared;
  EXPECT_CALL(*mock_ui_service(), ClearWebviewPartitionCookies(_))
      .WillOnce([&](base::OnceClosure callback) {
        cookies_cleared = std::move(callback);
      });
  SignOutExpectingNewTask(new_task);

  EXPECT_EQ(tab_to_task_[active_tab_id], new_task.GetTaskId());
  EXPECT_FALSE(old_panel_contents);
  EXPECT_FALSE(GetWebContentsForTaskForTesting(task_.GetTaskId()));
  EXPECT_FALSE(GetWebContentsForTaskForTesting(new_task.GetTaskId()));

  ASSERT_TRUE(cookies_cleared);
  std::move(cookies_cleared).Run();
  content::WebContents* rebuilt_contents =
      GetWebContentsForTaskForTesting(new_task.GetTaskId());
  ASSERT_TRUE(rebuilt_contents);
  ASSERT_TRUE(rebuilt_contents->GetController().GetPendingEntry());
  EXPECT_EQ(
      rebuilt_contents->GetController().GetPendingEntry()->GetURL(),
      mock_ui_service()->GetContextualTaskUrlForTask(new_task.GetTaskId()));
  EXPECT_EQ(1u, coordinator_->GetNumberOfActiveTasks());
}

TEST_F(ContextualTasksSidePanelCoordinatorLegacyWebSignOutTest,
       RebuildsBackgroundTabPanelInZeroStateAfterWebSignOut) {
  // Open the panel on the first tab, then switch to a second tab without a
  // task, which hides the panel.
  tabs::TabInterface* first_tab = tab_list_->GetActiveTab();
  const SessionID first_tab_id =
      sessions::SessionTabHelper::IdForTab(first_tab->GetContents());
  ASSERT_TRUE(ShowLegacyPanelForTab(first_tab));
  SignIn();

  tabs::TabInterface* second_tab = CreateMockTab();
  SetActiveTab(second_tab);
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(false));
  coordinator_->OnActiveTabChanged(*tab_list_, second_tab);

  // Signing out while on the second tab moves the first tab to a new task,
  // pending a zero-state rebuild.
  ContextualTask new_task(base::Uuid::GenerateRandomV4());
  SignOutExpectingNewTask(new_task);
  EXPECT_EQ(tab_to_task_[first_tab_id], new_task.GetTaskId());
  EXPECT_FALSE(GetWebContentsForTaskForTesting(task_.GetTaskId()));
  EXPECT_FALSE(GetWebContentsForTaskForTesting(new_task.GetTaskId()));

  // Returning to the first tab rebuilds its panel in zero state.
  SetActiveTab(first_tab);
  coordinator_->OnActiveTabChanged(*tab_list_, first_tab);
  content::WebContents* rebuilt_contents =
      GetWebContentsForTaskForTesting(new_task.GetTaskId());
  ASSERT_TRUE(rebuilt_contents);
  ASSERT_TRUE(rebuilt_contents->GetController().GetPendingEntry());
  EXPECT_EQ(
      rebuilt_contents->GetController().GetPendingEntry()->GetURL(),
      mock_ui_service()->GetContextualTaskUrlForTask(new_task.GetTaskId()));
  EXPECT_TRUE(ShouldBeOpen());
}

TEST_F(ContextualTasksSidePanelCoordinatorLegacyWebSignOutTest,
       HoldsBackPendingRebuildUntilCookiesClearedAfterWebSignOut) {
  // Open the panel on the first tab, then switch to a second tab without a
  // task, which hides the panel.
  tabs::TabInterface* first_tab = tab_list_->GetActiveTab();
  ASSERT_TRUE(ShowLegacyPanelForTab(first_tab));
  SignIn();

  tabs::TabInterface* second_tab = CreateMockTab();
  SetActiveTab(second_tab);
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(false));
  coordinator_->OnActiveTabChanged(*tab_list_, second_tab);

  // Sign out while on the second tab, holding the webview partition cookie
  // clearing.
  base::OnceClosure cookies_cleared;
  EXPECT_CALL(*mock_ui_service(), ClearWebviewPartitionCookies(_))
      .WillOnce([&](base::OnceClosure callback) {
        cookies_cleared = std::move(callback);
      });
  ContextualTask new_task(base::Uuid::GenerateRandomV4());
  SignOutExpectingNewTask(new_task);
  ASSERT_TRUE(cookies_cleared);

  // Returning to the first tab while the cookies are still being cleared must
  // not rebuild its panel yet, or it would load with the signed-out account's
  // cookies.
  SetActiveTab(first_tab);
  coordinator_->OnActiveTabChanged(*tab_list_, first_tab);
  EXPECT_FALSE(GetWebContentsForTaskForTesting(new_task.GetTaskId()));
  EXPECT_FALSE(ShouldBeOpen());

  // Once the cookies are cleared, the active tab's panel is rebuilt in zero
  // state and opened.
  EXPECT_CALL(*mock_panel_host_,
              Show(ContextualTasksPanelHost::AnimationStyle::kNoAnimation));
  std::move(cookies_cleared).Run();
  content::WebContents* rebuilt_contents =
      GetWebContentsForTaskForTesting(new_task.GetTaskId());
  ASSERT_TRUE(rebuilt_contents);
  ASSERT_TRUE(rebuilt_contents->GetController().GetPendingEntry());
  EXPECT_EQ(
      rebuilt_contents->GetController().GetPendingEntry()->GetURL(),
      mock_ui_service()->GetContextualTaskUrlForTask(new_task.GetTaskId()));
  EXPECT_TRUE(ShouldBeOpen());
}

TEST_F(ContextualTasksSidePanelCoordinatorLegacyWebSignOutTest,
       DisassociatesTabsOfClosedPanelAfterWebSignOut) {
  // The first tab has an open panel. The second tab's task was closed but
  // preserved, so its panel `WebContents` is cached as closed.
  tabs::TabInterface* first_tab = tab_list_->GetActiveTab();
  const SessionID first_tab_id =
      sessions::SessionTabHelper::IdForTab(first_tab->GetContents());
  ASSERT_TRUE(ShowLegacyPanelForTab(first_tab));
  SignIn();

  tabs::TabInterface* second_tab = CreateMockTab();
  const SessionID second_tab_id =
      sessions::SessionTabHelper::IdForTab(second_tab->GetContents());
  const base::Uuid closed_task_id = base::Uuid::GenerateRandomV4();
  existing_tasks_.insert(closed_task_id);
  tab_to_task_[second_tab_id] = closed_task_id;
  CreateCachedWebContentsForTesting(closed_task_id, /*is_open=*/false);
  EXPECT_EQ(2u, coordinator_->GetNumberOfActiveTasks());

  // Signing out only moves the open panel's tab to a new task. The closed
  // panel's tab is disassociated from its task instead, so that reopening the
  // panel there starts a fresh zero-state task rather than queueing a rebuild.
  ContextualTask new_task(base::Uuid::GenerateRandomV4());
  SignOutExpectingNewTask(new_task);
  EXPECT_EQ(tab_to_task_[first_tab_id], new_task.GetTaskId());
  EXPECT_FALSE(tab_to_task_.contains(second_tab_id));
  EXPECT_FALSE(GetWebContentsForTaskForTesting(closed_task_id));

  // Switching to the second tab doesn't pop the closed panel back open.
  SetActiveTab(second_tab);
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(false));
  EXPECT_CALL(*mock_panel_host_, Show(_)).Times(0);
  coordinator_->OnActiveTabChanged(*tab_list_, second_tab);
  EXPECT_FALSE(GetWebContentsForTaskForTesting(closed_task_id));
  EXPECT_FALSE(ShouldBeOpen());
}

// Regression test for crbug.com/601189499: clearing the panel WebContents cache
// on web sign-out must empty `task_id_to_web_contents_cache_` before destroying
// entries so reentrant `GetPanelWebContentsList()` calls during WebContents
// teardown do not walk freed `std::map` nodes.
TEST_F(ContextualTasksSidePanelCoordinatorLegacyWebSignOutTest,
       ReentrantPanelListReadDuringWebSignOutDoesNotCrash) {
  // Use deterministic task IDs so `first_task_id` is the leftmost node in
  // `task_id_to_web_contents_cache_` and is destroyed before `second_task_id`.
  const base::Uuid first_task_id =
      base::Uuid::ParseLowercase("00000000-0000-4000-8000-000000000001");
  const base::Uuid second_task_id =
      base::Uuid::ParseLowercase("ffffffff-ffff-4000-8000-ffffffffffff");
  ASSERT_LT(first_task_id, second_task_id);

  tabs::TabInterface* first_tab = tab_list_->GetActiveTab();
  tabs::TabInterface* second_tab = CreateMockTab();
  existing_tasks_.insert(first_task_id);
  existing_tasks_.insert(second_task_id);
  tab_to_task_[sessions::SessionTabHelper::IdForTab(first_tab->GetContents())] =
      first_task_id;
  tab_to_task_[sessions::SessionTabHelper::IdForTab(
      second_tab->GetContents())] = second_task_id;

  CreateCachedWebContentsForTesting(first_task_id, /*is_open=*/true);
  CreateCachedWebContentsForTesting(second_task_id, /*is_open=*/true);
  content::WebContents* second_panel_contents =
      GetWebContentsForTaskForTesting(second_task_id);
  ASSERT_TRUE(second_panel_contents);
  SignIn();

  base::test::TestFuture<std::vector<content::WebContents*>> observed_panels;
  ReentrantPanelListReader::Attach(second_panel_contents, *coordinator_,
                                   observed_panels.GetCallback());

  ContextualTask replacement_1(base::Uuid::GenerateRandomV4());
  ContextualTask replacement_2(base::Uuid::GenerateRandomV4());
  existing_tasks_.insert(replacement_1.GetTaskId());
  existing_tasks_.insert(replacement_2.GetTaskId());
  EXPECT_CALL(*mock_controller_, CreateTask())
      .WillOnce(Return(replacement_1))
      .WillOnce(Return(replacement_2));

  coordinator_->OnAccountsInCookieUpdated(
      MakeAccountsInCookieJarInfo(/*signed_in=*/false),
      GoogleServiceAuthError::AuthErrorNone());

  ASSERT_TRUE(observed_panels.IsReady());
  EXPECT_TRUE(observed_panels.Get().empty());
  EXPECT_FALSE(GetWebContentsForTaskForTesting(first_task_id));
  EXPECT_FALSE(GetWebContentsForTaskForTesting(second_task_id));
}

// Regression test for crbug.com/601189499: clearing the panel WebContents cache
// on eligibility loss must empty `task_id_to_web_contents_cache_` before
// destroying entries so reentrant `GetPanelWebContentsList()` calls during
// WebContents teardown do not walk freed `std::map` nodes.
TEST_F(ContextualTasksSidePanelCoordinatorLegacyWebSignOutTest,
       ReentrantPanelListReadDuringEligibilityLossDoesNotCrash) {
  NiceMock<MockContextualTasksEligibilityManager> eligibility_manager;
  ON_CALL(eligibility_manager, IsSidePanelAvailable())
      .WillByDefault(Return(false));
  ON_CALL(eligibility_manager, IsEligibleWithoutIdentity())
      .WillByDefault(Return(true));
  ON_CALL(*mock_ui_service(), GetEligibilityManager())
      .WillByDefault(Return(&eligibility_manager));

  const base::Uuid first_task_id =
      base::Uuid::ParseLowercase("00000000-0000-4000-8000-000000000001");
  const base::Uuid second_task_id =
      base::Uuid::ParseLowercase("ffffffff-ffff-4000-8000-ffffffffffff");
  ASSERT_LT(first_task_id, second_task_id);

  tabs::TabInterface* first_tab = tab_list_->GetActiveTab();
  tabs::TabInterface* second_tab = CreateMockTab();
  existing_tasks_.insert(first_task_id);
  existing_tasks_.insert(second_task_id);
  tab_to_task_[sessions::SessionTabHelper::IdForTab(first_tab->GetContents())] =
      first_task_id;
  tab_to_task_[sessions::SessionTabHelper::IdForTab(
      second_tab->GetContents())] = second_task_id;

  CreateCachedWebContentsForTesting(first_task_id, /*is_open=*/true);
  CreateCachedWebContentsForTesting(second_task_id, /*is_open=*/true);
  content::WebContents* second_panel_contents =
      GetWebContentsForTaskForTesting(second_task_id);
  ASSERT_TRUE(second_panel_contents);

  base::test::TestFuture<std::vector<content::WebContents*>> observed_panels;
  ReentrantPanelListReader::Attach(second_panel_contents, *coordinator_,
                                   observed_panels.GetCallback());

  TriggerOnEligibilityChange(false);

  ASSERT_TRUE(observed_panels.IsReady());
  EXPECT_TRUE(observed_panels.Get().empty());
  EXPECT_EQ(0u, coordinator_->GetNumberOfActiveTasks());
}

// Regression test for crbug.com/601189499: erasing unused cached WebContents
// must remove entries from `task_id_to_web_contents_cache_` before destroying
// them so reentrant `GetPanelWebContentsList()` calls observe only surviving
// panels.
TEST_F(ContextualTasksSidePanelCoordinatorLegacyWebSignOutTest,
       ReentrantPanelListReadDuringCleanUpUnusedWebContentsDoesNotCrash) {
  const base::Uuid unused_task_id =
      base::Uuid::ParseLowercase("00000000-0000-4000-8000-000000000001");
  const base::Uuid active_task_id =
      base::Uuid::ParseLowercase("ffffffff-ffff-4000-8000-ffffffffffff");

  tabs::TabInterface* active_tab = tab_list_->GetActiveTab();
  existing_tasks_.insert(unused_task_id);
  existing_tasks_.insert(active_task_id);
  tab_to_task_[sessions::SessionTabHelper::IdForTab(
      active_tab->GetContents())] = active_task_id;

  CreateCachedWebContentsForTesting(unused_task_id, /*is_open=*/false);
  CreateCachedWebContentsForTesting(active_task_id, /*is_open=*/true);
  content::WebContents* unused_panel_contents =
      GetWebContentsForTaskForTesting(unused_task_id);
  content::WebContents* active_panel_contents =
      GetWebContentsForTaskForTesting(active_task_id);
  ASSERT_TRUE(unused_panel_contents);
  ASSERT_TRUE(active_panel_contents);

  base::test::TestFuture<std::vector<content::WebContents*>> observed_panels;
  ReentrantPanelListReader::Attach(unused_panel_contents, *coordinator_,
                                   observed_panels.GetCallback());

  CleanUpUnusedWebContents();

  ASSERT_TRUE(observed_panels.IsReady());
  EXPECT_THAT(observed_panels.Get(),
              testing::ElementsAre(active_panel_contents));
  EXPECT_FALSE(GetWebContentsForTaskForTesting(unused_task_id));
  EXPECT_EQ(GetWebContentsForTaskForTesting(active_task_id),
            active_panel_contents);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       SessionLinkClickCount_AndCloseSidePanelMetrics_WithoutLinkClick) {
  base::HistogramTester histogram_tester;

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT);

  coordinator_->Close();
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  histogram_tester.ExpectUniqueSample("ContextualTasks.Session.LinkClickCount",
                                      0, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SidePanel.UserAction.CloseHadLinkClick", false, 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SidePanel.TimeFromLastLinkClickToClose", 0);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       AbaOnRampSessionDuration_AndCloseSidePanelMetrics) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_ABA_ONRAMP_IPH);

  coordinator_->Close();
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration", 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.Duration.AbaOnRamp", 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SidePanel.UserAction.Close.AbaOnRamp", true, 1);
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "ContextualTasks.SidePanel.UserAction.Close.AbaOnRamp"));
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       AbaOnRampQuerySubmitCount_RecordedAtSessionEnd) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_ABA_ONRAMP_IPH);

  coordinator_->OnQuerySubmitted();
  coordinator_->OnQuerySubmitted();
  EXPECT_EQ(2, user_action_tester.GetActionCount(
                   "ContextualTasks.SearchJourney.QuerySubmitted"));

  coordinator_->Close();
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.Session.QuerySubmitCount.AbaOnRamp", 2, 1);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       AbaOnRampQuerySubmitCount_ZeroWhenClosedWithoutQuery) {
  base::HistogramTester histogram_tester;

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_ABA_ONRAMP_IPH);
  coordinator_->Close();
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.Session.QuerySubmitCount.AbaOnRamp", 0, 1);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       QuerySubmitCount_NotRecordedForOtherEntryPoints) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT);
  coordinator_->OnQuerySubmitted();
  coordinator_->Close();
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "ContextualTasks.SearchJourney.QuerySubmitted"));
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Session.QuerySubmitCount.AbaOnRamp", 0);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       AbaOnRampQuerySubmitCount_ResetsForEachSession) {
  base::HistogramTester histogram_tester;

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  for (int i = 0; i < 2; ++i) {
    coordinator_->Show(
        /*transition_from_tab=*/false,
        omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_ABA_ONRAMP_IPH);
    coordinator_->OnQuerySubmitted();
    coordinator_->Close();
    coordinator_->OnSurfaceStateChanged(
        ContextualTasksPanelHost::SurfaceState::kClosed,
        ContextualTasksPanelHost::StateChangeReason::kUserAction);
  }

  // Each session records its own single query rather than a running total.
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.Session.QuerySubmitCount.AbaOnRamp", 1, 2);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       AbaOnRampQuerySubmitCount_RecordedAfterMovingToNewThread) {
  base::test::ScopedFeatureList tab_state_feature(
      kContextualTasksSidePanelTabState);
  TrackTabAssociations();
  ON_CALL(*mock_controller_, DisassociateTabFromTask(_, _))
      .WillByDefault([this](const base::Uuid& task_id, SessionID tab_id) {
        if (auto it = tab_to_task_.find(tab_id);
            it != tab_to_task_.end() && it->second == task_id) {
          tab_to_task_.erase(it);
        }
      });

  base::HistogramTester histogram_tester;
  ContextualTask shared_task(base::Uuid::GenerateRandomV4());
  existing_tasks_.insert(shared_task.GetTaskId());

  tabs::TabInterface* tab1 = tab_list_->GetActiveTab();
  tabs::TabInterface* tab2 = CreateMockTab();
  tab_to_task_[sessions::SessionTabHelper::IdForTab(tab1->GetContents())] =
      shared_task.GetTaskId();
  tab_to_task_[sessions::SessionTabHelper::IdForTab(tab2->GetContents())] =
      shared_task.GetTaskId();

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_ABA_ONRAMP_IPH);

  // Move the active tab to a new thread while the panel is already open.
  ContextualTask new_task(base::Uuid::GenerateRandomV4());
  existing_tasks_.insert(new_task.GetTaskId());
  EXPECT_CALL(*mock_controller_, CreateTask()).WillOnce(Return(new_task));
  ASSERT_TRUE(coordinator_->MoveActiveTabToNewThreadIfShared());

  coordinator_->OnQuerySubmitted();
  coordinator_->OnQuerySubmitted();

  coordinator_->Close();
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.Session.QuerySubmitCount.AbaOnRamp", 2, 1);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       SessionLinkClickCount_AndCloseSidePanelMetrics_WithLinkClicks) {
  base::HistogramTester histogram_tester;

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT);

  coordinator_->OnLinkClicked();
  coordinator_->OnLinkClicked();
  coordinator_->OnLinkClicked();

  coordinator_->Close();
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  histogram_tester.ExpectUniqueSample("ContextualTasks.Session.LinkClickCount",
                                      3, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SidePanel.UserAction.CloseHadLinkClick", true, 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SidePanel.TimeFromLastLinkClickToClose", 1);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       SessionLinkClickCount_RecordedAndResetWhenOpenTimeTicksIsNull) {
  // Enable `kContextualTasksSidePanel` (disabled by default on Android) so
  // `ContextualTasksInactiveSidePanelKeepInCacheMinutes()` returns the
  // non-zero cache TTL instead of immediately evicting `shared_task` on tab2
  // after `FastForwardBy()`.
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kContextualTasksSidePanel, kContextualTasksSidePanelTabState}, {});
  TrackTabAssociations();
  ON_CALL(*mock_controller_, DisassociateTabFromTask(_, _))
      .WillByDefault([this](const base::Uuid& task_id, SessionID tab_id) {
        if (auto it = tab_to_task_.find(tab_id);
            it != tab_to_task_.end() && it->second == task_id) {
          tab_to_task_.erase(it);
        }
      });

  base::HistogramTester histogram_tester;
  ContextualTask shared_task(base::Uuid::GenerateRandomV4());
  existing_tasks_.insert(shared_task.GetTaskId());

  tabs::TabInterface* tab1 = tab_list_->GetActiveTab();
  tabs::TabInterface* tab2 = CreateMockTab();
  const SessionID tab1_id =
      sessions::SessionTabHelper::IdForTab(tab1->GetContents());
  const SessionID tab2_id =
      sessions::SessionTabHelper::IdForTab(tab2->GetContents());
  tab_to_task_[tab1_id] = shared_task.GetTaskId();
  tab_to_task_[tab2_id] = shared_task.GetTaskId();

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT);

  // Move the active tab to a new thread while the panel is already open; this
  // creates a cache item with a null `open_time_ticks`.
  ContextualTask new_task(base::Uuid::GenerateRandomV4());
  existing_tasks_.insert(new_task.GetTaskId());
  EXPECT_CALL(*mock_controller_, CreateTask()).WillOnce(Return(new_task));
  ASSERT_TRUE(coordinator_->MoveActiveTabToNewThreadIfShared());

  coordinator_->OnLinkClicked();
  coordinator_->OnLinkClicked();
  task_environment_.FastForwardBy(base::Seconds(4));

  // Closing the new thread's panel on tab1 should record its 2 clicks without
  // recording or resetting `shared_task` on tab2.
  coordinator_->Close();
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  histogram_tester.ExpectUniqueSample("ContextualTasks.Session.LinkClickCount",
                                      2, 1);
  histogram_tester.ExpectTotalCount("ContextualTasks.Session.Duration", 0);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SidePanel.UserAction.CloseHadLinkClick", true, 1);
  histogram_tester.ExpectUniqueTimeSample(
      "ContextualTasks.SidePanel.TimeFromLastLinkClickToClose",
      base::Seconds(4), 1);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       TabScopedClose_DoesNotRecordOrResetOtherOpenTasksSession) {
  base::test::ScopedFeatureList tab_state_feature(
      kContextualTasksSidePanelTabState);
  TrackTabAssociations();
  ON_CALL(*mock_controller_, DisassociateTabFromTask(_, _))
      .WillByDefault([this](const base::Uuid& task_id, SessionID tab_id) {
        if (auto it = tab_to_task_.find(tab_id);
            it != tab_to_task_.end() && it->second == task_id) {
          tab_to_task_.erase(it);
        }
      });

  base::HistogramTester histogram_tester;
  ContextualTask task_a(base::Uuid::GenerateRandomV4());
  ContextualTask task_b(base::Uuid::GenerateRandomV4());
  existing_tasks_.insert(task_a.GetTaskId());
  existing_tasks_.insert(task_b.GetTaskId());

  tabs::TabInterface* tab1 = tab_list_->GetActiveTab();
  tabs::TabInterface* tab2 = CreateMockTab();
  const SessionID tab1_id =
      sessions::SessionTabHelper::IdForTab(tab1->GetContents());
  const SessionID tab2_id =
      sessions::SessionTabHelper::IdForTab(tab2->GetContents());
  tab_to_task_[tab1_id] = task_a.GetTaskId();
  tab_to_task_[tab2_id] = task_b.GetTaskId();

  // Open panel on tab1 (task_a) and click 2 links.
  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT);
  coordinator_->OnLinkClicked();
  coordinator_->OnLinkClicked();

  // Switch to tab2 (task_b), open its panel, and click 1 link.
  SetActiveTab(tab2);
  coordinator_->OnActiveTabChanged(*tab_list_, tab2);
  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT);
  coordinator_->OnLinkClicked();

  // Close task_b's panel on tab2. Only task_b's session should be recorded.
  coordinator_->Close();
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  histogram_tester.ExpectUniqueSample("ContextualTasks.Session.LinkClickCount",
                                      1, 1);

  // Switch back to tab1 and close task_a's panel. Its 2 link clicks should
  // still be intact and recorded now.
  SetActiveTab(tab1);
  coordinator_->OnActiveTabChanged(*tab_list_, tab1);
  coordinator_->Close();
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  histogram_tester.ExpectTotalCount("ContextualTasks.Session.LinkClickCount",
                                    2);
  histogram_tester.ExpectBucketCount("ContextualTasks.Session.LinkClickCount",
                                     1, 1);
  histogram_tester.ExpectBucketCount("ContextualTasks.Session.LinkClickCount",
                                     2, 1);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       TimeFromLastLinkClickToClose_SingleClickExcludesCloseAnimationDelay) {
  base::HistogramTester histogram_tester;

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT);

  task_environment_.FastForwardBy(base::Seconds(10));
  coordinator_->OnLinkClicked();
  task_environment_.FastForwardBy(base::Seconds(5));

  coordinator_->Close();
  // Time between Close() and OnSurfaceStateChanged() (e.g. close animation)
  // should not inflate the recorded click-to-close duration.
  task_environment_.FastForwardBy(base::Milliseconds(500));
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  histogram_tester.ExpectUniqueTimeSample(
      "ContextualTasks.SidePanel.TimeFromLastLinkClickToClose",
      base::Seconds(5), 1);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       TimeFromLastLinkClickToClose_MultipleClicksUsesLastClick) {
  base::HistogramTester histogram_tester;

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT);

  coordinator_->OnLinkClicked();
  task_environment_.FastForwardBy(base::Seconds(10));
  coordinator_->OnLinkClicked();
  task_environment_.FastForwardBy(base::Seconds(2));

  coordinator_->Close();
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  histogram_tester.ExpectUniqueTimeSample(
      "ContextualTasks.SidePanel.TimeFromLastLinkClickToClose",
      base::Seconds(2), 1);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       TimeFromLastLinkClickToClose_ResetsAcrossSessions) {
  base::HistogramTester histogram_tester;

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  // Session 1: click a link and close.
  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT);
  coordinator_->OnLinkClicked();
  task_environment_.FastForwardBy(base::Seconds(3));
  coordinator_->Close();
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  // Session 2: reopen and close without clicking any link.
  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT);
  task_environment_.FastForwardBy(base::Seconds(7));
  coordinator_->Close();
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  histogram_tester.ExpectUniqueTimeSample(
      "ContextualTasks.SidePanel.TimeFromLastLinkClickToClose",
      base::Seconds(3), 1);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       TimeFromLastLinkClickToClose_NotRecordedOnTabSwitchHideOrSystemClose) {
  base::HistogramTester histogram_tester;

  tabs::TabInterface* tab1 = tab_list_->GetActiveTab();
  tabs::TabInterface* tab2 = CreateMockTab();
  const SessionID tab1_id =
      sessions::SessionTabHelper::IdForTab(tab1->GetContents());
  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(tab1_id))
      .WillByDefault(Return(task));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(task.GetTaskId()))
      .WillByDefault(Return(std::vector<SessionID>{tab1_id}));
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT);
  coordinator_->OnLinkClicked();
  task_environment_.FastForwardBy(base::Seconds(3));

  // Switching to an unassociated tab hides the panel without calling Close().
  SetActiveTab(tab2);
  coordinator_->OnActiveTabChanged(*tab_list_, tab2);
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SidePanel.TimeFromLastLinkClickToClose", 0);

  // Return to tab1 and perform a non-user close; it should not record or leave
  // a stale timestamp behind.
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(false));
  SetActiveTab(tab1);
  coordinator_->OnActiveTabChanged(*tab_list_, tab1);
  task_environment_.FastForwardBy(base::Seconds(4));
  coordinator_->Close();
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kSystemAction);

  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SidePanel.TimeFromLastLinkClickToClose", 0);

  // A subsequent user-action surface state notification without another Close()
  // must not emit a stale sample.
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SidePanel.TimeFromLastLinkClickToClose", 0);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       TimeFromLastLinkClickToClose_TabScopedCloseWhileOpenOnOtherTab) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kContextualTasksSidePanel, kContextualTasksSidePanelTabState}, {});
  TrackTabAssociations();
  ON_CALL(*mock_controller_, DisassociateTabFromTask(_, _))
      .WillByDefault([this](const base::Uuid& task_id, SessionID tab_id) {
        if (auto it = tab_to_task_.find(tab_id);
            it != tab_to_task_.end() && it->second == task_id) {
          tab_to_task_.erase(it);
        }
      });

  base::HistogramTester histogram_tester;
  ContextualTask shared_task(base::Uuid::GenerateRandomV4());
  existing_tasks_.insert(shared_task.GetTaskId());

  tabs::TabInterface* tab1 = tab_list_->GetActiveTab();
  tabs::TabInterface* tab2 = CreateMockTab();
  const SessionID tab1_id =
      sessions::SessionTabHelper::IdForTab(tab1->GetContents());
  const SessionID tab2_id =
      sessions::SessionTabHelper::IdForTab(tab2->GetContents());
  tab_to_task_[tab1_id] = shared_task.GetTaskId();
  tab_to_task_[tab2_id] = shared_task.GetTaskId();

  // Open on tab1, click a link, switch to tab2, and close on tab2 while tab1
  // still keeps the task's side panel open.
  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT);
  coordinator_->OnLinkClicked();

  SetActiveTab(tab2);
  coordinator_->OnActiveTabChanged(*tab_list_, tab2);
  task_environment_.FastForwardBy(base::Seconds(2));
  coordinator_->Close();
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  histogram_tester.ExpectUniqueTimeSample(
      "ContextualTasks.SidePanel.TimeFromLastLinkClickToClose",
      base::Seconds(2), 1);
  histogram_tester.ExpectTotalCount("ContextualTasks.Session.LinkClickCount",
                                    0);

  // Switch back to tab1 and close it later.
  SetActiveTab(tab1);
  coordinator_->OnActiveTabChanged(*tab_list_, tab1);
  task_environment_.FastForwardBy(base::Seconds(6));
  coordinator_->Close();
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SidePanel.TimeFromLastLinkClickToClose", 2);
  histogram_tester.ExpectTimeBucketCount(
      "ContextualTasks.SidePanel.TimeFromLastLinkClickToClose",
      base::Seconds(2), 1);
  histogram_tester.ExpectTimeBucketCount(
      "ContextualTasks.SidePanel.TimeFromLastLinkClickToClose",
      base::Seconds(8), 1);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       TimeFromLastLinkClickToClose_OnTaskChangedSplitPreservesTimestamp) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kContextualTasksSidePanel, kContextualTasksSidePanelTabState}, {});
  TrackTabAssociations();

  base::HistogramTester histogram_tester;
  ContextualTask old_task(base::Uuid::GenerateRandomV4());
  ContextualTask new_task(base::Uuid::GenerateRandomV4());
  existing_tasks_.insert(old_task.GetTaskId());
  existing_tasks_.insert(new_task.GetTaskId());

  tabs::TabInterface* tab_a = tab_list_->GetActiveTab();
  tabs::TabInterface* tab_b = CreateMockTab();
  const SessionID tab_a_id =
      sessions::SessionTabHelper::IdForTab(tab_a->GetContents());
  const SessionID tab_b_id =
      sessions::SessionTabHelper::IdForTab(tab_b->GetContents());
  tab_to_task_[tab_a_id] = old_task.GetTaskId();
  tab_to_task_[tab_b_id] = old_task.GetTaskId();

  // Open on tab_a, click a link, then split tab_b onto new_task.
  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT);
  coordinator_->OnLinkClicked();
  task_environment_.FastForwardBy(base::Seconds(5));

  content::WebContents* panel_contents =
      GetWebContentsForTaskForTesting(old_task.GetTaskId());
  tab_to_task_[tab_b_id] = new_task.GetTaskId();
  SetActiveTab(tab_b);
  coordinator_->OnTaskChanged(panel_contents, new_task.GetTaskId());

  // Closing new_task on tab_b should not inherit old_task's link click.
  coordinator_->Close();
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SidePanel.TimeFromLastLinkClickToClose", 0);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SidePanel.UserAction.CloseHadLinkClick", false, 1);

  // Switching back to tab_a and closing old_task should still record the time
  // since old_task's link click.
  SetActiveTab(tab_a);
  coordinator_->OnActiveTabChanged(*tab_list_, tab_a);
  task_environment_.FastForwardBy(base::Seconds(3));
  coordinator_->Close();
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  histogram_tester.ExpectUniqueTimeSample(
      "ContextualTasks.SidePanel.TimeFromLastLinkClickToClose",
      base::Seconds(8), 1);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       TimeFromLastLinkClickToClose_RepeatedClosePreservesSnapshot) {
  base::HistogramTester histogram_tester;

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT);

  coordinator_->OnLinkClicked();
  task_environment_.FastForwardBy(base::Seconds(5));

  // Simulate double-clicking Close before OnSurfaceStateChanged fires.
  coordinator_->Close();
  task_environment_.FastForwardBy(base::Seconds(1));
  coordinator_->Close();
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SidePanel.UserAction.Close.LensOverlay", true, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SidePanel.UserAction.CloseHadLinkClick", true, 1);
  histogram_tester.ExpectUniqueTimeSample(
      "ContextualTasks.SidePanel.TimeFromLastLinkClickToClose",
      base::Seconds(5), 1);
}

TEST_F(
    ContextualTasksSidePanelCoordinatorTest,
    TimeFromLastLinkClickToClose_RepeatedCloseWithPreservedTaskPreservesSnapshot) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeaturesAndParameters(
      {{kContextualTasks, {}},
       {kContextualTasksEphemeralBrandedEntryPoint,
        {{"ContextualTasksEntryPoint", "toolbar-ephemeral-branded"}}}},
      {});

  base::HistogramTester histogram_tester;
  tabs::TabInterface* active_tab = tab_list_->GetActiveTab();
  SessionID active_tab_id =
      sessions::SessionTabHelper::IdForTab(active_tab->GetContents());
  ContextualTask task(base::Uuid::GenerateRandomV4());
  task.AddThread(Thread(ThreadType::kAiMode, "thread_123", "Title", 1000));
  ON_CALL(*mock_controller_, GetContextualTaskForTab(active_tab_id))
      .WillByDefault(Return(task));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(task.GetTaskId()))
      .WillByDefault(Return(std::vector<SessionID>{active_tab_id}));

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT);
  coordinator_->OnLinkClicked();
  task_environment_.FastForwardBy(base::Seconds(5));

  // With the task preserved on close, the cache item stays attached with its
  // session metrics reset after the first Close(). A second Close() before
  // OnSurfaceStateChanged() must not overwrite the pending snapshot.
  coordinator_->Close();
  ASSERT_NE(coordinator_->GetActiveWebContents(), nullptr);
  task_environment_.FastForwardBy(base::Seconds(1));
  coordinator_->Close();
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SidePanel.UserAction.Close.LensOverlay", true, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.SidePanel.UserAction.CloseHadLinkClick", true, 1);
  histogram_tester.ExpectUniqueTimeSample(
      "ContextualTasks.SidePanel.TimeFromLastLinkClickToClose",
      base::Seconds(5), 1);
}

TEST_F(
    ContextualTasksSidePanelCoordinatorTest,
    TimeFromLastLinkClickToClose_AbortedCloseClearedByShowDoesNotLeakToHide) {
  base::HistogramTester histogram_tester;

  tabs::TabInterface* tab1 = tab_list_->GetActiveTab();
  tabs::TabInterface* tab2 = CreateMockTab();
  const SessionID tab1_id =
      sessions::SessionTabHelper::IdForTab(tab1->GetContents());
  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(tab1_id))
      .WillByDefault(Return(task));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(task.GetTaskId()))
      .WillByDefault(Return(std::vector<SessionID>{tab1_id}));
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT);
  coordinator_->OnLinkClicked();
  task_environment_.FastForwardBy(base::Seconds(3));

  // Aborted/no-op Close() without OnSurfaceStateChanged(), followed by Show()
  // and a later tab-switch Hide().
  coordinator_->Close();
  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT);
  SetActiveTab(tab2);
  coordinator_->OnActiveTabChanged(*tab_list_, tab2);
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SidePanel.UserAction.Close.LensOverlay", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SidePanel.UserAction.CloseHadLinkClick", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SidePanel.TimeFromLastLinkClickToClose", 0);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       OnTabRemoved_ActiveTab_WithLinkClicks) {
  base::HistogramTester histogram_tester;

  tabs::TabInterface* tab = tab_list_->GetActiveTab();
  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualTask task(task_id);

  ON_CALL(*mock_controller_,
          GetContextualTaskForTab(
              sessions::SessionTabHelper::IdForTab(tab->GetContents())))
      .WillByDefault(Return(task));

  CreateCachedWebContentsForTesting(task_id, /*is_open=*/true);
  UpdateWebContentsForActiveTab();
  ASSERT_EQ(coordinator_->GetActiveWebContents(),
            GetWebContentsForTaskForTesting(task_id));

  coordinator_->OnLinkClicked();

  coordinator_->OnTabRemoved(*tab_list_, tab, TabRemovedReason::kDeleted);

  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.Tab.ClosedWithSidePanelOpenState",
      ContextualTasksTabCloseState::kActiveTab, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.Tab.ClosedWithSidePanelOpenState.WithLinkClick",
      ContextualTasksTabCloseState::kActiveTab, 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Tab.ClosedWithSidePanelOpenState.WithoutLinkClick", 0);
}

TEST_F(
    ContextualTasksSidePanelCoordinatorTest,
    ProtectedPageErrorScrim_ShownForPendingErrorPageAndDismissedOnTabChange) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kContextualTasks, kContextualTasksSidePanelRearchitecture}, {});

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));
  EXPECT_CALL(*GetMockUiService(), IsPendingErrorPage(task.GetTaskId()))
      .WillOnce(Return(true));
  EXPECT_CALL(*mock_panel_host_, Show(_)).Times(testing::AtLeast(1));

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT);
  EXPECT_TRUE(coordinator_->IsErrorPageVisible());

  // Navigating the active tab's primary page dismisses the error scrim.
  tabs::TabInterface* active_tab = tab_list_->GetActiveTab();
  ASSERT_NE(active_tab, nullptr);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      active_tab->GetContents(), GURL("https://example.com/next"));
  EXPECT_FALSE(coordinator_->IsErrorPageVisible());

  // Re-show the error scrim, then switch tabs: the error scrim is dismissed.
  coordinator_->SetErrorPageVisible(true);
  EXPECT_TRUE(coordinator_->IsErrorPageVisible());
  tabs::TabInterface* second_tab = CreateMockTab();
  SetActiveTab(second_tab);
  coordinator_->OnActiveTabChanged(*tab_list_, second_tab);
  EXPECT_FALSE(coordinator_->IsErrorPageVisible());

  // Re-show the error scrim, then close the panel: the error scrim is
  // dismissed.
  coordinator_->SetErrorPageVisible(true);
  EXPECT_TRUE(coordinator_->IsErrorPageVisible());
  coordinator_->Close();
  EXPECT_FALSE(coordinator_->IsErrorPageVisible());
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ContextualTasksSidePanelCoordinatorTest,
       ProtectedPageErrorScrim_ShownWhenSubmittedTabContextIsIneligible) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kContextualTasks, kContextualTasksSidePanelRearchitecture}, {});

  tabs::TabInterface* active_tab = tab_list_->GetActiveTab();
  ASSERT_NE(active_tab, nullptr);
  content::WebContentsTester::For(active_tab->GetContents())
      ->NavigateAndCommit(GURL("https://protected.example.com"));
  ON_CALL(*static_cast<tabs::MockTabInterface*>(active_tab), GetTitle())
      .WillByDefault(Return(u"Protected Tab"));
  const SessionID active_session_id =
      sessions::SessionTabHelper::IdForTab(active_tab->GetContents());

  const base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ON_CALL(*mock_controller_, GetContextualTaskForTab(active_session_id))
      .WillByDefault(Return(ContextualTask(task_id)));
  ON_CALL(*mock_controller_, GetContextForTask(task_id, _, _, _))
      .WillByDefault(
          [task_id, active_session_id](
              const base::Uuid&, const std::set<ContextualTaskContextSource>&,
              std::unique_ptr<ContextDecorationParams>,
              base::OnceCallback<void(std::unique_ptr<ContextualTaskContext>)>
                  callback) {
            ContextualTask task_with_tab(task_id);
            UrlResource resource(GURL("https://protected.example.com"),
                                 ResourceType::kWebpage);
            resource.tab_id = active_session_id;
            task_with_tab.AddUrlResource(resource);
            std::move(callback).Run(
                std::make_unique<ContextualTaskContext>(task_with_tab));
          });
  CreateCachedWebContentsWithUrlForTesting(
      task_id, /*is_open=*/true,
      GURL(base::StrCat({kAimZeroStateUrl, "&mtid=1&q=Thread"})));
  content::WebContents* panel_wc = GetWebContentsForTaskForTesting(task_id);
  ASSERT_NE(panel_wc, nullptr);
  webui::SetBrowserWindowInterface(panel_wc, browser_window_.get());
  ASSERT_TRUE(UpdateWebContentsForActiveTab());
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));

  auto session_handle = std::make_unique<
      NiceMock<contextual_search::MockContextualSearchSessionHandle>>();
  auto* session_handle_ptr = session_handle.get();
  session_handle_ptr->AddPendingDelayedTab(
      active_session_id, GURL("https://protected.example.com"),
      "Protected Tab");

  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(panel_wc)
      ->SetTaskSession(task_id, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(panel_wc);
  ASSERT_NE(user_data, nullptr);
  user_data->SetTaskId(task_id);
  user_data->SetContextualTasksServiceForTesting(mock_controller_);
  user_data->SetSearchMessageDispatcherForTesting(base::DoNothing());
  user_data->RecordTabIdMapping(active_tab->GetHandle(), active_session_id);

  CountingTabContextualizationController tab_contextualization_controller(
      active_tab);
  tab_contextualization_controller.set_return_ineligible_data(true);

  base::HistogramTester histogram_tester;
  EXPECT_FALSE(coordinator_->IsErrorPageVisible());
  content::WebContentsTester::For(panel_wc)->TestDidReceiveMouseDownEvent();
  user_data->HandleOnSubmitQueryRequest("summarize");
  EXPECT_EQ(tab_contextualization_controller.get_page_context_calls(), 1);
  EXPECT_TRUE(coordinator_->IsErrorPageVisible());
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.PageContextIneligible.Panel", true, 1);
  histogram_tester.ExpectTotalCount("ContextualTasks.PageContextIneligible.Tab",
                                    0);
  histogram_tester.ExpectUniqueSample(
      "ContextualSearch.ErrorPageShown.ContextualTasks",
      contextual_search::ContextualSearchErrorPage::kPageContextNotEligible, 1);

  // When the side panel is closed, submitting on a cached panel WebContents
  // neither shows the error scrim nor records surface metrics.
  coordinator_->SetErrorPageVisible(false);
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(false));
  EXPECT_FALSE(coordinator_->IsErrorPageVisible());

  session_handle_ptr->AddPendingDelayedTab(
      active_session_id, GURL("https://protected.example.com"),
      "Protected Tab");
  task_environment_.FastForwardBy(base::Milliseconds(1));
  content::WebContentsTester::For(panel_wc)->TestDidReceiveMouseDownEvent();
  user_data->HandleOnSubmitQueryRequest("summarize while closed");
  EXPECT_EQ(tab_contextualization_controller.get_page_context_calls(), 2);
  EXPECT_FALSE(coordinator_->IsErrorPageVisible());
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.PageContextIneligible.Panel", true, 1);
  histogram_tester.ExpectTotalCount("ContextualTasks.PageContextIneligible.Tab",
                                    0);
  histogram_tester.ExpectUniqueSample(
      "ContextualSearch.ErrorPageShown.ContextualTasks",
      contextual_search::ContextualSearchErrorPage::kPageContextNotEligible, 1);

  user_data->SetSearchMessageDispatcherForTesting(base::NullCallback());
  webui::SetBrowserWindowInterface(panel_wc, nullptr);
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       ReopenedViaToolbarButton_Rearchitecture_DispatchesSearchMessage) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kContextualTasks, kContextualTasksSidePanelRearchitecture,
       kContextualTasksPinningV2},
      {});

  const SessionID active_session_id = sessions::SessionTabHelper::IdForTab(
      tab_list_->GetActiveTab()->GetContents());
  const base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualTask task(task_id);
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(_))
      .WillByDefault(Return(std::vector<SessionID>{active_session_id}));

  CreateCachedWebContentsWithUrlForTesting(
      task_id, /*is_open=*/false,
      GURL(base::StrCat({kAimZeroStateUrl, "&mtid=1&q=Thread"})));
  content::WebContents* panel_wc = GetWebContentsForTaskForTesting(task_id);
  ASSERT_NE(panel_wc, nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(panel_wc);
  ASSERT_NE(user_data, nullptr);
  user_data->OnHandshakeComplete();

  std::vector<
      lens::ClientToSearchMessage::OnReopenedViaToolbarButton::ToolbarButtonType>
      dispatched_button_types;
  user_data->SetSearchMessageDispatcherForTesting(base::BindRepeating(
      [](std::vector<lens::ClientToSearchMessage::OnReopenedViaToolbarButton::
                         ToolbarButtonType>* out,
         const lens::ClientToSearchMessage& message) {
        if (message.has_on_reopened_via_toolbar_button()) {
          out->push_back(
              message.on_reopened_via_toolbar_button().toolbar_button_type());
        }
      },
      &dispatched_button_types));

  // Reopening an existing thread via the pinned toolbar button dispatches
  // PINNED.
  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_COBROWSE_PINNED_TOOLBAR_BUTTON);
  ASSERT_EQ(dispatched_button_types.size(), 1u);
  EXPECT_EQ(dispatched_button_types[0],
            lens::ClientToSearchMessage::OnReopenedViaToolbarButton::PINNED);

  // Reopening an existing thread via the ephemeral toolbar button dispatches
  // EPHEMERAL.
  dispatched_button_types.clear();
  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_TOOLBAR_BUTTON);
  ASSERT_EQ(dispatched_button_types.size(), 1u);
  EXPECT_EQ(dispatched_button_types[0],
            lens::ClientToSearchMessage::OnReopenedViaToolbarButton::EPHEMERAL);

  // Opening via a non-toolbar entry point does not dispatch the reopen event.
  dispatched_button_types.clear();
  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT);
  EXPECT_TRUE(dispatched_button_types.empty());

  // Switching threads (e.g. from thread history) does not dispatch the reopen
  // event.
  const base::Uuid history_task_id = base::Uuid::GenerateRandomV4();
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(ContextualTask(history_task_id)));
  coordinator_->OnTaskChanged(panel_wc, history_task_id);
  EXPECT_TRUE(dispatched_button_types.empty());

  // Fresh zero-state open does not dispatch the reopen event.
  coordinator_->OpenInZeroState();
  EXPECT_TRUE(dispatched_button_types.empty());

  user_data->SetSearchMessageDispatcherForTesting(base::NullCallback());
}

// If the Search page has not connected / completed its handshake yet (e.g. the
// panel WebContents was just created or rebuilt), reopening via the toolbar
// button must skip the reopen message instead of queuing it on the unconnected
// page, where it would be dropped on commit.
TEST_F(ContextualTasksSidePanelCoordinatorTest,
       ReopenedViaToolbarButton_Rearchitecture_PageNotConnected_DoesNotQueue) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kContextualTasks, kContextualTasksSidePanelRearchitecture,
       kContextualTasksPinningV2},
      {});

  const SessionID active_session_id = sessions::SessionTabHelper::IdForTab(
      tab_list_->GetActiveTab()->GetContents());
  const base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualTask task(task_id);
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(_))
      .WillByDefault(Return(std::vector<SessionID>{active_session_id}));

  CreateCachedWebContentsWithUrlForTesting(
      task_id, /*is_open=*/false,
      GURL(base::StrCat({kAimZeroStateUrl, "&mtid=1&q=Thread"})));
  content::WebContents* panel_wc = GetWebContentsForTaskForTesting(task_id);
  ASSERT_NE(panel_wc, nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(panel_wc);
  ASSERT_NE(user_data, nullptr);
  ASSERT_FALSE(user_data->IsServiceWorkerPortConnected());
  ASSERT_FALSE(user_data->GetPageSearchDebugState().is_handshake_complete);

  int reopen_messages_dispatched = 0;
  user_data->SetSearchMessageDispatcherForTesting(base::BindRepeating(
      [](int* count, const lens::ClientToSearchMessage& message) {
        if (message.has_on_reopened_via_toolbar_button()) {
          ++(*count);
        }
      },
      &reopen_messages_dispatched));

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_COBROWSE_PINNED_TOOLBAR_BUTTON);
  EXPECT_EQ(reopen_messages_dispatched, 0);

  // Completing the handshake flushes any queued messages; the reopen message
  // must not have been queued.
  user_data->OnHandshakeComplete();
  EXPECT_EQ(reopen_messages_dispatched, 0);

  user_data->SetSearchMessageDispatcherForTesting(base::NullCallback());
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ContextualTasksSidePanelCoordinatorTest,
       ReopenedViaToolbarButton_Legacy_DispatchesAimMessage) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kContextualTasks, kContextualTasksPinningV2},
      {kContextualTasksSidePanelRearchitecture});

  content::ScopedWebUIConfigRegistration webui_registration(
      std::make_unique<ContextualTasksUIConfig>());

  const SessionID active_session_id = sessions::SessionTabHelper::IdForTab(
      tab_list_->GetActiveTab()->GetContents());
  const base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualTask task(task_id);
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(_))
      .WillByDefault(Return(std::vector<SessionID>{active_session_id}));

  CreateCachedWebContentsWithUrlForTesting(
      task_id, /*is_open=*/false, GURL(chrome::kChromeUIContextualTasksURL));
  content::WebContents* panel_wc = GetWebContentsForTaskForTesting(task_id);
  ASSERT_NE(panel_wc, nullptr);

  auto* ui = static_cast<ContextualTasksUI*>(GetWebUiInterface(panel_wc));
  ASSERT_NE(ui, nullptr);

  NiceMock<MockContextualTasksPage> mock_page;
  mojo::PendingRemote<contextual_tasks::mojom::PageHandler> handler_remote;
  ui->CreatePageHandler(mock_page.BindAndGetRemote(),
                        handler_remote.InitWithNewPipeAndPassReceiver());

  std::vector<lens::OnReopenedViaToolbarButton::ToolbarButtonType>
      dispatched_button_types;
  ON_CALL(mock_page, PostAimMessage(_))
      .WillByDefault([&dispatched_button_types](
                         const std::vector<uint8_t>& serialized_message) {
        lens::ClientToAimMessage message;
        if (message.ParseFromArray(serialized_message.data(),
                                   serialized_message.size()) &&
            message.has_on_reopened_via_toolbar_button()) {
          dispatched_button_types.push_back(
              message.on_reopened_via_toolbar_button().toolbar_button_type());
        }
      });

  // Reopening an existing thread via the pinned toolbar button dispatches
  // PINNED.
  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_COBROWSE_PINNED_TOOLBAR_BUTTON);
  ui->GetPageRemote().FlushForTesting();
  ASSERT_EQ(dispatched_button_types.size(), 1u);
  EXPECT_EQ(dispatched_button_types[0],
            lens::OnReopenedViaToolbarButton::PINNED);

  // Reopening an existing thread via the ephemeral toolbar button dispatches
  // EPHEMERAL.
  dispatched_button_types.clear();
  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_TOOLBAR_BUTTON);
  ui->GetPageRemote().FlushForTesting();
  ASSERT_EQ(dispatched_button_types.size(), 1u);
  EXPECT_EQ(dispatched_button_types[0],
            lens::OnReopenedViaToolbarButton::EPHEMERAL);

  // Opening via a non-toolbar entry point does not dispatch the reopen event.
  dispatched_button_types.clear();
  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT);
  ui->GetPageRemote().FlushForTesting();
  EXPECT_TRUE(dispatched_button_types.empty());

  // Switching threads (e.g. from thread history) does not dispatch the reopen
  // event.
  const base::Uuid history_task_id = base::Uuid::GenerateRandomV4();
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(ContextualTask(history_task_id)));
  coordinator_->OnTaskChanged(panel_wc, history_task_id);
  ui->GetPageRemote().FlushForTesting();
  EXPECT_TRUE(dispatched_button_types.empty());

  // Fresh zero-state open does not dispatch the reopen event.
  coordinator_->OpenInZeroState();
  ui->GetPageRemote().FlushForTesting();
  EXPECT_TRUE(dispatched_button_types.empty());
}

// If the WebUI's page handler is not bound yet (e.g. the WebUI was recreated),
// reopening via the toolbar button must skip the reopen message instead of
// hitting the CHECK in ContextualTasksUI::PostAimMessage().
TEST_F(ContextualTasksSidePanelCoordinatorTest,
       ReopenedViaToolbarButton_Legacy_PageHandlerNotBound_DoesNotCrash) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kContextualTasks, kContextualTasksPinningV2},
      {kContextualTasksSidePanelRearchitecture});

  content::ScopedWebUIConfigRegistration webui_registration(
      std::make_unique<ContextualTasksUIConfig>());

  const SessionID active_session_id = sessions::SessionTabHelper::IdForTab(
      tab_list_->GetActiveTab()->GetContents());
  const base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualTask task(task_id);
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(_))
      .WillByDefault(Return(std::vector<SessionID>{active_session_id}));

  CreateCachedWebContentsWithUrlForTesting(
      task_id, /*is_open=*/false, GURL(chrome::kChromeUIContextualTasksURL));
  content::WebContents* panel_wc = GetWebContentsForTaskForTesting(task_id);
  ASSERT_NE(panel_wc, nullptr);

  auto* ui = static_cast<ContextualTasksUI*>(GetWebUiInterface(panel_wc));
  ASSERT_NE(ui, nullptr);
  ASSERT_FALSE(ui->IsInitComplete());

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::
          DESKTOP_CHROME_COBROWSE_PINNED_TOOLBAR_BUTTON);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       AnnounceAlertForwardsToPanelHost) {
  EXPECT_CALL(*mock_panel_host_,
              AnnounceAlert(std::u16string(u"Camera in use")))
      .Times(1);
  coordinator_->AnnounceAlert(u"Camera in use");
}

class ContextualTasksSidePanelCoordinatorPermissionTest
    : public ContextualTasksSidePanelCoordinatorTest {
 public:
  ContextualTasksSidePanelCoordinatorPermissionTest() {
    scoped_feature_list_.InitWithFeatures(
        {kContextualTasks, kContextualTasksSidePanelTabState,
         kContextualTasksSidePanelRearchitecture},
        {});
  }

 protected:
  std::unique_ptr<content::MediaStreamUI> StartAudioCapture(
      content::WebContents* wc,
      bool* stopped) {
    scoped_refptr<MediaStreamCaptureIndicator> indicator =
        MediaCaptureDevicesDispatcher::GetInstance()
            ->GetMediaStreamCaptureIndicator();
    blink::mojom::StreamDevices devices;
    devices.audio_device = blink::MediaStreamDevice(
        blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE, "mic", "Mic");
    std::unique_ptr<content::MediaStreamUI> ui =
        indicator->RegisterMediaStream(wc, devices);
    ui->OnStarted(
        base::BindRepeating([](bool* flag) { *flag = true; }, stopped),
        content::MediaStreamUI::SourceCallback(),
        /*label=*/std::string(),
        /*screen_capture_ids=*/{},
        content::MediaStreamUI::StateChangeCallback());
    return ui;
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_F(ContextualTasksSidePanelCoordinatorPermissionTest,
       CloseAndHideInvalidateChipTokensWithoutDetachingWebContents) {
  tabs::TabInterface* tab1 = CreateMockTab();
  tabs::TabInterface* tab2 = CreateMockTab();
  const SessionID tab1_id =
      sessions::SessionTabHelper::IdForTab(tab1->GetContents());
  const SessionID tab2_id =
      sessions::SessionTabHelper::IdForTab(tab2->GetContents());

  // Associate both tabs with the same task while keeping the panel closed on
  // `tab2`, so switching between `tab1` and `tab2` keeps `panel_wc` attached on
  // `mock_panel_host_` (`UpdateWebContentsForActiveTab()` is a no-op) and
  // isolates `Hide()` and `Unhide()`.
  const base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualTask task(task_id);
  ON_CALL(*mock_controller_, GetContextualTaskForTab(tab1_id))
      .WillByDefault(Return(task));
  ON_CALL(*mock_controller_, GetContextualTaskForTab(tab2_id))
      .WillByDefault(Return(task));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(task_id))
      .WillByDefault(Return(std::vector<SessionID>{tab1_id, tab2_id}));

  CreateCachedWebContentsForTesting(task_id, /*is_open=*/true);
  content::WebContents* panel_wc = GetWebContentsForTaskForTesting(task_id);
  ASSERT_NE(panel_wc, nullptr);
  SetPanelClosedOnTab(tab2);

  ContextualTasksPermissionController* permission_controller =
      coordinator_->permission_controller();
  ASSERT_NE(permission_controller, nullptr);
  ContextualTasksLocationBar* location_bar =
      permission_controller->GetLocationBarForTesting();
  ASSERT_NE(location_bar, nullptr);
  WebUIPermissionChip* indicator_chip =
      location_bar->permission_dashboard()->indicator_chip();
  ASSERT_NE(indicator_chip, nullptr);

  SetActiveTab(tab1);
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(false));
  coordinator_->OnActiveTabChanged(*tab_list_, tab1);
  ASSERT_EQ(mock_panel_host_->GetWebContents(), panel_wc);
  EXPECT_EQ(location_bar->GetWebContents(), panel_wc);

  const uint32_t open_token = indicator_chip->state_token();
  int click_count = 0;
  indicator_chip->SetPressedCallback(
      base::BindRepeating([](int* count, bool) { ++(*count); }, &click_count));

  // Switching to `tab2` (same task, per-tab closed state) triggers `Hide()`,
  // which closes with `kNoAnimation` (synchronously firing `kClosed` on
  // desktop). `panel_wc` stays attached on `location_bar`, while chip tokens
  // rotate so late clicks in flight are dropped.
  SetActiveTab(tab2);
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));
  coordinator_->OnActiveTabChanged(*tab_list_, tab2);
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);
  ASSERT_EQ(mock_panel_host_->GetWebContents(), panel_wc);
  EXPECT_EQ(location_bar->GetWebContents(), panel_wc);
  EXPECT_NE(indicator_chip->state_token(), open_token);

  permission_controller->OnChipClicked(
      toolbar_ui_api::mojom::LhsChipIdentifier::kPermissionIndicator,
      /*is_mouse_interaction=*/true, open_token);
  EXPECT_EQ(click_count, 0);

  // Switching back to `tab1` triggers `Unhide()` and keeps `panel_wc` attached.
  SetActiveTab(tab1);
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(false));
  coordinator_->OnActiveTabChanged(*tab_list_, tab1);
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kVisible,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);
  ASSERT_EQ(mock_panel_host_->GetWebContents(), panel_wc);
  EXPECT_EQ(location_bar->GetWebContents(), panel_wc);

  // Side-panel eviction (`kClosed`) keeps `panel_wc` attached while rotating
  // tokens; after re-showing (`kVisible`), clicks carrying the fresh token
  // succeed.
  const uint32_t visible_token = indicator_chip->state_token();
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);
  EXPECT_EQ(location_bar->GetWebContents(), panel_wc);
  EXPECT_NE(indicator_chip->state_token(), visible_token);

  permission_controller->OnChipClicked(
      toolbar_ui_api::mojom::LhsChipIdentifier::kPermissionIndicator,
      /*is_mouse_interaction=*/true, visible_token);
  EXPECT_EQ(click_count, 0);

  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kVisible,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);
  EXPECT_EQ(location_bar->GetWebContents(), panel_wc);
  permission_controller->OnChipClicked(
      toolbar_ui_api::mojom::LhsChipIdentifier::kPermissionIndicator,
      /*is_mouse_interaction=*/true, indicator_chip->state_token());
  EXPECT_EQ(click_count, 1);

  // Closing the panel immediately rotates tokens (covering the animated close
  // window before `kClosed` arrives), and after `Show()` clicks with the
  // current `state_token()` increment `click_count` again.
  const uint32_t reopened_token = indicator_chip->state_token();
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));
  coordinator_->Close();
  ASSERT_EQ(mock_panel_host_->GetWebContents(), panel_wc);
  EXPECT_EQ(location_bar->GetWebContents(), panel_wc);
  EXPECT_NE(indicator_chip->state_token(), reopened_token);

  permission_controller->OnChipClicked(
      toolbar_ui_api::mojom::LhsChipIdentifier::kPermissionIndicator,
      /*is_mouse_interaction=*/true, reopened_token);
  EXPECT_EQ(click_count, 1);

  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(false));
  coordinator_->Show(/*transition_from_tab=*/false,
                     omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kVisible,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);
  EXPECT_EQ(location_bar->GetWebContents(), panel_wc);
  permission_controller->OnChipClicked(
      toolbar_ui_api::mojom::LhsChipIdentifier::kPermissionIndicator,
      /*is_mouse_interaction=*/true, indicator_chip->state_token());
  EXPECT_EQ(click_count, 2);
}

TEST_F(
    ContextualTasksSidePanelCoordinatorPermissionTest,
    PendingRequestChipSurvivesSidePanelReplacementAndSuppressesClosedIndicators) {
  display::test::TestScreen test_screen(
      /*create_display=*/true, /*register_screen=*/!display::Screen::Get());

  tabs::TabInterface* tab1 = CreateMockTab();
  tabs::TabInterface* tab2 = CreateMockTab();
  const SessionID tab1_id =
      sessions::SessionTabHelper::IdForTab(tab1->GetContents());
  const SessionID tab2_id =
      sessions::SessionTabHelper::IdForTab(tab2->GetContents());

  ContextualTask task1(base::Uuid::GenerateRandomV4());
  ContextualTask task2(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(tab1_id))
      .WillByDefault(Return(task1));
  ON_CALL(*mock_controller_, GetContextualTaskForTab(tab2_id))
      .WillByDefault(Return(task2));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(task1.GetTaskId()))
      .WillByDefault(Return(std::vector<SessionID>{tab1_id}));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(task2.GetTaskId()))
      .WillByDefault(Return(std::vector<SessionID>{tab2_id}));

  CreateCachedWebContentsForTesting(task1.GetTaskId(), /*is_open=*/true);
  CreateCachedWebContentsForTesting(task2.GetTaskId(), /*is_open=*/false);
  content::WebContents* panel_wc1 =
      GetWebContentsForTaskForTesting(task1.GetTaskId());
  content::WebContents* panel_wc2 =
      GetWebContentsForTaskForTesting(task2.GetTaskId());
  ASSERT_NE(panel_wc1, nullptr);
  ASSERT_NE(panel_wc2, nullptr);

  SetActiveTab(tab1);
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(false));
  coordinator_->OnActiveTabChanged(*tab_list_, tab1);
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kVisible,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);
  ASSERT_EQ(panel_wc1->GetVisibility(), content::Visibility::VISIBLE);

  ContextualTasksLocationBar* location_bar =
      coordinator_->permission_controller()->GetLocationBarForTesting();
  ASSERT_NE(location_bar, nullptr);
  WebUIPermissionChip* request_chip =
      location_bar->permission_dashboard()->request_chip();
  WebUIPermissionChip* indicator_chip =
      location_bar->permission_dashboard()->indicator_chip();
  ASSERT_NE(request_chip, nullptr);
  ASSERT_NE(indicator_chip, nullptr);

  // Trigger a pending permission request on `panel_wc1`.
  const GURL origin(permissions::MockPermissionRequest::kDefaultOrigin);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(panel_wc1, origin);
  permissions::PermissionRequestManager* prm1 =
      permissions::PermissionRequestManager::FromWebContents(panel_wc1);
  ASSERT_NE(prm1, nullptr);
  prm1->DocumentOnLoadCompletedInPrimaryMainFrame();
  prm1->AddRequest(panel_wc1->GetPrimaryMainFrame(),
                   std::make_unique<permissions::MockPermissionRequest>(
                       permissions::RequestType::kMicStream,
                       permissions::PermissionRequestGestureType::GESTURE));
  base::RunLoop().RunUntilIdle();
  ASSERT_NE(prm1->GetCurrentPrompt(), nullptr);
  EXPECT_TRUE(request_chip->GetVisible());
  const uint32_t initial_request_token = request_chip->state_token();

  // Simulate another side panel entry replacing Contextual Tasks:
  // `SidePanelCoordinator` detaches and caches the view (`WasHidden()`) and
  // notifies `OnEntryHidden()` (`kClosed`).
  panel_wc1->WasHidden();
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(false));
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(request_chip->GetVisible());
  EXPECT_TRUE(prm1->IsRequestInProgress());
  EXPECT_NE(request_chip->state_token(), initial_request_token);

  // Re-showing the cached Contextual Tasks view re-attaches it to the widget
  // (`WasShown()` in `AddedToWidget()`) before `OnEntryShown()` (`kVisible`).
  // Because `location_bar` kept `panel_wc1` attached, `OnSurfaceStateChanged`
  // does not reset the re-created prompt chip.
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));
  panel_wc1->WasShown();
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kVisible,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);
  base::RunLoop().RunUntilIdle();
  EXPECT_NE(prm1->GetCurrentPrompt(), nullptr);
  EXPECT_TRUE(request_chip->GetVisible());

  prm1->Dismiss(/*prompt_options=*/std::monostate());
  base::RunLoop().RunUntilIdle();

  // Now close the panel (`kClosed`) and verify that:
  // 1) background content-setting updates on `panel_wc1` do not surface an
  //    indicator while closed, and
  // 2) switching to `tab2` (whose task has `!ShouldBeOpen()`) keeps `panel_wc2`
  //    hidden and suppresses its indicator until the panel opens.
  mock_panel_host_->Close(ContextualTasksPanelHost::AnimationStyle::kStandard);
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(false));
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  content::NavigationSimulator::NavigateAndCommitFromBrowser(panel_wc2, origin);
  auto* pscs1 = content_settings::PageSpecificContentSettings::GetForFrame(
      panel_wc1->GetPrimaryMainFrame());
  auto* pscs2 = content_settings::PageSpecificContentSettings::GetForFrame(
      panel_wc2->GetPrimaryMainFrame());
  ASSERT_NE(pscs1, nullptr);
  ASSERT_NE(pscs2, nullptr);
  pscs1->OnMediaStreamPermissionSet(
      origin,
      {content_settings::PageSpecificContentSettings::kMicrophoneAccessed,
       content_settings::PageSpecificContentSettings::kMicrophoneBlocked});
  pscs2->OnMediaStreamPermissionSet(
      origin,
      {content_settings::PageSpecificContentSettings::kMicrophoneAccessed,
       content_settings::PageSpecificContentSettings::kMicrophoneBlocked});
  EXPECT_FALSE(indicator_chip->GetVisible());

  SetActiveTab(tab2);
  coordinator_->OnActiveTabChanged(*tab_list_, tab2);
  EXPECT_EQ(panel_wc2->GetVisibility(), content::Visibility::HIDDEN);
  EXPECT_FALSE(indicator_chip->GetVisible());

  // Opening the panel on `tab2` refreshes content-setting icons on `kVisible`
  // and displays the deferred indicator.
  coordinator_->Show(/*transition_from_tab=*/false,
                     omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kVisible,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);
  EXPECT_EQ(panel_wc2->GetVisibility(), content::Visibility::VISIBLE);
  EXPECT_TRUE(indicator_chip->GetVisible());
}

TEST_F(
    ContextualTasksSidePanelCoordinatorPermissionTest,
    BackgroundRebuiltWebContentsStartsHiddenAndDoesNotHijackActivePermissionChip) {
  display::test::TestScreen test_screen(
      /*create_display=*/true, /*register_screen=*/!display::Screen::Get());

  ContextualTask old_task(base::Uuid::GenerateRandomV4());
  ContextualTask new_task(base::Uuid::GenerateRandomV4());
  tabs::TabInterface* tab_a = tab_list_->GetActiveTab();
  tabs::TabInterface* tab_b = CreateMockTab();
  const SessionID tab_a_id =
      sessions::SessionTabHelper::IdForTab(tab_a->GetContents());
  const SessionID tab_b_id =
      sessions::SessionTabHelper::IdForTab(tab_b->GetContents());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(tab_a_id))
      .WillByDefault(Return(old_task));
  ON_CALL(*mock_controller_, GetContextualTaskForTab(tab_b_id))
      .WillByDefault(Return(new_task));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(old_task.GetTaskId()))
      .WillByDefault(Return(std::vector<SessionID>{tab_a_id}));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(new_task.GetTaskId()))
      .WillByDefault(Return(std::vector<SessionID>{tab_b_id}));
  const GURL thread_url(base::StrCat({kAimZeroStateUrl, "&mtid=thread1"}));
  ON_CALL(*mock_controller_,
          GetThreadUrlFromTaskId(old_task.GetTaskId(), _, _, _))
      .WillByDefault([thread_url](const base::Uuid&, const std::string&,
                                  omnibox::ChromeAimEntryPoint,
                                  base::OnceCallback<void(GURL)> callback) {
        std::move(callback).Run(thread_url);
      });

  // Unattached cached `WebContents` starts `HIDDEN`, stays `HIDDEN` when
  // `SetWebContents()` runs while the panel host is closed, and becomes
  // `VISIBLE` once the panel host is shown.
  ContextualTasksPermissionController* permission_controller =
      coordinator_->permission_controller();
  ASSERT_NE(permission_controller, nullptr);
  CreateCachedWebContentsForTesting(old_task.GetTaskId(), /*is_open=*/true);
  content::WebContents* panel_contents =
      GetWebContentsForTaskForTesting(old_task.GetTaskId());
  ASSERT_NE(panel_contents, nullptr);
  EXPECT_EQ(panel_contents->GetVisibility(), content::Visibility::HIDDEN);
  EXPECT_FALSE(permission_controller->IsActiveWebContents(panel_contents));

  UpdateWebContentsForActiveTab();
  ASSERT_EQ(panel_contents, coordinator_->GetActiveWebContents());
  EXPECT_EQ(panel_contents->GetVisibility(), content::Visibility::HIDDEN);
  EXPECT_FALSE(permission_controller->IsActiveWebContents(panel_contents));

  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));
  mock_panel_host_->Show(
      ContextualTasksPanelHost::AnimationStyle::kNoAnimation);
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kVisible,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);
  EXPECT_EQ(panel_contents->GetVisibility(), content::Visibility::VISIBLE);
  EXPECT_TRUE(permission_controller->IsActiveWebContents(panel_contents));

  ContextualTasksLocationBar* location_bar =
      permission_controller->GetLocationBarForTesting();
  ASSERT_NE(location_bar, nullptr);
  ChipController* chip_controller = location_bar->GetChipController();
  ASSERT_NE(chip_controller, nullptr);
  WebUIPermissionChip* request_chip =
      location_bar->permission_dashboard()->request_chip();
  ASSERT_NE(request_chip, nullptr);

  // Trigger a permission request on the active panel `WebContents` so it owns
  // the shared `ChipController`.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      panel_contents, GURL(permissions::MockPermissionRequest::kDefaultOrigin));
  permissions::PermissionRequestManager* active_prm =
      permissions::PermissionRequestManager::FromWebContents(panel_contents);
  ASSERT_NE(active_prm, nullptr);
  active_prm->DocumentOnLoadCompletedInPrimaryMainFrame();
  active_prm->AddRequest(
      panel_contents->GetPrimaryMainFrame(),
      std::make_unique<permissions::MockPermissionRequest>(
          permissions::RequestType::kMicStream,
          permissions::PermissionRequestGestureType::GESTURE));
  base::RunLoop().RunUntilIdle();

  ASSERT_NE(active_prm->GetCurrentPrompt(), nullptr);
  EXPECT_TRUE(request_chip->GetVisible());
  EXPECT_EQ(chip_controller->active_permission_request_manager(), active_prm);
  const uint32_t active_chip_token = request_chip->state_token();

  // Split the active panel onto `new_task` on `tab_b`, triggering a background
  // rebuild of `old_task`'s `WebContents` for `tab_a`.
  SetActiveTab(tab_b);
  coordinator_->OnTaskChanged(panel_contents, new_task.GetTaskId());

  content::WebContents* rebuilt_contents =
      GetWebContentsForTaskForTesting(old_task.GetTaskId());
  ASSERT_NE(rebuilt_contents, nullptr);
  ASSERT_NE(rebuilt_contents, panel_contents);
  EXPECT_EQ(rebuilt_contents->GetVisibility(), content::Visibility::HIDDEN);
  EXPECT_FALSE(permission_controller->IsActiveWebContents(rebuilt_contents));

  // A permission request on the unattached background-rebuilt `WebContents` is
  // cancelled immediately while hidden and cannot hijack the active task's
  // `ChipController`.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      rebuilt_contents,
      GURL(permissions::MockPermissionRequest::kDefaultOrigin));
  permissions::PermissionRequestManager* rebuilt_prm =
      permissions::PermissionRequestManager::FromWebContents(rebuilt_contents);
  ASSERT_NE(rebuilt_prm, nullptr);
  rebuilt_prm->DocumentOnLoadCompletedInPrimaryMainFrame();
  permissions::MockPermissionRequest::MockPermissionRequestState rebuilt_state;
  rebuilt_prm->AddRequest(
      rebuilt_contents->GetPrimaryMainFrame(),
      std::make_unique<permissions::MockPermissionRequest>(
          permissions::RequestType::kGeolocation,
          permissions::PermissionRequestGestureType::NO_GESTURE,
          rebuilt_state.GetWeakPtr()));
  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(rebuilt_state.cancelled);
  EXPECT_EQ(rebuilt_prm->GetCurrentPrompt(), nullptr);
  EXPECT_NE(active_prm->GetCurrentPrompt(), nullptr);
  EXPECT_TRUE(request_chip->GetVisible());
  EXPECT_EQ(chip_controller->active_permission_request_manager(), active_prm);
  EXPECT_EQ(request_chip->state_token(), active_chip_token);

  // Switching back to `tab_a` attaches and activates `rebuilt_contents`,
  // allowing new permission requests to display in the location bar.
  SetActiveTab(tab_a);
  coordinator_->OnActiveTabChanged(*tab_list_, tab_a);
  base::RunLoop().RunUntilIdle();

  EXPECT_EQ(rebuilt_contents->GetVisibility(), content::Visibility::VISIBLE);
  EXPECT_TRUE(permission_controller->IsActiveWebContents(rebuilt_contents));
  permissions::MockPermissionRequest::MockPermissionRequestState
      resumed_rebuilt_state;
  rebuilt_prm->AddRequest(
      rebuilt_contents->GetPrimaryMainFrame(),
      std::make_unique<permissions::MockPermissionRequest>(
          permissions::RequestType::kGeolocation,
          permissions::PermissionRequestGestureType::GESTURE,
          resumed_rebuilt_state.GetWeakPtr()));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return rebuilt_prm->GetCurrentPrompt() != nullptr; }));

  EXPECT_FALSE(resumed_rebuilt_state.cancelled);
  EXPECT_NE(rebuilt_prm->GetCurrentPrompt(), nullptr);
  EXPECT_EQ(chip_controller->active_permission_request_manager(), rebuilt_prm);

  coordinator_->Close();
}

TEST_F(ContextualTasksSidePanelCoordinatorPermissionTest,
       StopsActiveMediaAcrossInactiveTransitions) {
  tabs::TabInterface* tab1 = CreateMockTab();
  tabs::TabInterface* tab1_hidden = CreateMockTab();
  tabs::TabInterface* tab2 = CreateMockTab();
  const SessionID tab1_id =
      sessions::SessionTabHelper::IdForTab(tab1->GetContents());
  const SessionID tab1_hidden_id =
      sessions::SessionTabHelper::IdForTab(tab1_hidden->GetContents());
  const SessionID tab2_id =
      sessions::SessionTabHelper::IdForTab(tab2->GetContents());

  ContextualTask task1(base::Uuid::GenerateRandomV4());
  ContextualTask task2(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(tab1_id))
      .WillByDefault(Return(task1));
  ON_CALL(*mock_controller_, GetContextualTaskForTab(tab1_hidden_id))
      .WillByDefault(Return(task1));
  ON_CALL(*mock_controller_, GetContextualTaskForTab(tab2_id))
      .WillByDefault(Return(task2));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(task1.GetTaskId()))
      .WillByDefault(Return(std::vector<SessionID>{tab1_id, tab1_hidden_id}));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(task2.GetTaskId()))
      .WillByDefault(Return(std::vector<SessionID>{tab2_id}));

  CreateCachedWebContentsForTesting(task1.GetTaskId(), /*is_open=*/true);
  CreateCachedWebContentsForTesting(task2.GetTaskId(), /*is_open=*/true);
  SetPanelClosedOnTab(tab1_hidden);
  content::WebContents* panel_wc1 =
      GetWebContentsForTaskForTesting(task1.GetTaskId());
  content::WebContents* panel_wc2 =
      GetWebContentsForTaskForTesting(task2.GetTaskId());
  ASSERT_NE(panel_wc1, nullptr);
  ASSERT_NE(panel_wc2, nullptr);
  ContextualTasksPermissionController* permission_controller =
      coordinator_->permission_controller();
  ASSERT_NE(permission_controller, nullptr);
  EXPECT_FALSE(permission_controller->IsActiveWebContents(panel_wc1));
  EXPECT_FALSE(permission_controller->IsActiveWebContents(panel_wc2));

  // Open on `tab1`. Mirror `ContextualTasksPanelHostDesktop`'s open state on
  // `Show()` / `Close()` so `Hide()` and `Unhide()` transitions match real
  // desktop behavior.
  bool panel_open = true;
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault([&panel_open]() { return panel_open; });
  ON_CALL(*mock_panel_host_, Show(_)).WillByDefault([&panel_open]() {
    panel_open = true;
  });
  ON_CALL(*mock_panel_host_, Close(_)).WillByDefault([&panel_open]() {
    panel_open = false;
  });
  SetActiveTab(tab1);
  coordinator_->OnActiveTabChanged(*tab_list_, tab1);
  EXPECT_TRUE(permission_controller->IsActiveWebContents(panel_wc1));
  EXPECT_FALSE(permission_controller->IsActiveWebContents(panel_wc2));

  // 1) Closing or replacing the panel surface stops active capture and
  //    deactivates `panel_wc1`; reopening reactivates it.
  bool audio_stopped = false;
  auto audio_ui = StartAudioCapture(panel_wc1, &audio_stopped);
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);
  EXPECT_TRUE(audio_stopped);
  EXPECT_FALSE(permission_controller->IsActiveWebContents(panel_wc1));

  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kVisible,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);
  EXPECT_TRUE(permission_controller->IsActiveWebContents(panel_wc1));

  // 2) Switching to `tab1_hidden` (same task, per-tab closed state) triggers
  //    `Hide()`, stopping active capture and deactivating `panel_wc1`.
  audio_stopped = false;
  audio_ui = StartAudioCapture(panel_wc1, &audio_stopped);
  SetActiveTab(tab1_hidden);
  coordinator_->OnActiveTabChanged(*tab_list_, tab1_hidden);
  EXPECT_TRUE(audio_stopped);
  EXPECT_FALSE(permission_controller->IsActiveWebContents(panel_wc1));

  // 3) Returning to `tab1` unhides and reactivates `panel_wc1`, then switching
  //    to `tab2` stops `panel_wc1`'s capture and activates `panel_wc2`.
  SetActiveTab(tab1);
  coordinator_->OnActiveTabChanged(*tab_list_, tab1);
  EXPECT_TRUE(permission_controller->IsActiveWebContents(panel_wc1));
  audio_stopped = false;
  audio_ui = StartAudioCapture(panel_wc1, &audio_stopped);
  SetActiveTab(tab2);
  coordinator_->OnActiveTabChanged(*tab_list_, tab2);
  EXPECT_TRUE(audio_stopped);
  EXPECT_FALSE(permission_controller->IsActiveWebContents(panel_wc1));
  EXPECT_TRUE(permission_controller->IsActiveWebContents(panel_wc2));

  // 4) Explicitly closing the side panel stops `panel_wc2`'s active capture and
  //    deactivates it.
  audio_stopped = false;
  audio_ui = StartAudioCapture(panel_wc2, &audio_stopped);
  coordinator_->Close();
  EXPECT_TRUE(audio_stopped);
  EXPECT_FALSE(permission_controller->IsActiveWebContents(panel_wc2));

  // 5) `TransferWebContentsFromTab()` while the panel is closed stops active
  //    capture on the transferred `WebContents` and keeps it inactive.
  panel_open = false;
  std::unique_ptr<content::WebContents> transferred =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);
  content::WebContents* transferred_ptr = transferred.get();
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      transferred_ptr, GURL("https://www.google.com/search?q=test"));
  audio_stopped = false;
  audio_ui = StartAudioCapture(transferred_ptr, &audio_stopped);
  ContextualTask task3(base::Uuid::GenerateRandomV4());
  coordinator_->TransferWebContentsFromTab(task3.GetTaskId(),
                                           std::move(transferred));
  EXPECT_TRUE(audio_stopped);
  EXPECT_FALSE(permission_controller->IsActiveWebContents(transferred_ptr));
}

TEST_F(ContextualTasksSidePanelCoordinatorPermissionTest,
       ClosedPreservedTabSwitchDoesNotTransientlyActivateWebContents) {
  tabs::TabInterface* tab1 = CreateMockTab();
  tabs::TabInterface* tab2 = CreateMockTab();
  const SessionID tab1_id =
      sessions::SessionTabHelper::IdForTab(tab1->GetContents());
  const SessionID tab2_id =
      sessions::SessionTabHelper::IdForTab(tab2->GetContents());

  ContextualTask task1(base::Uuid::GenerateRandomV4());
  ContextualTask task2(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(tab1_id))
      .WillByDefault(Return(task1));
  ON_CALL(*mock_controller_, GetContextualTaskForTab(tab2_id))
      .WillByDefault(Return(task2));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(task1.GetTaskId()))
      .WillByDefault(Return(std::vector<SessionID>{tab1_id}));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(task2.GetTaskId()))
      .WillByDefault(Return(std::vector<SessionID>{tab2_id}));

  CreateCachedWebContentsForTesting(task1.GetTaskId(), /*is_open=*/true);
  CreateCachedWebContentsForTesting(task2.GetTaskId(), /*is_open=*/false);
  content::WebContents* panel_wc1 =
      GetWebContentsForTaskForTesting(task1.GetTaskId());
  content::WebContents* panel_wc2 =
      GetWebContentsForTaskForTesting(task2.GetTaskId());
  ASSERT_NE(panel_wc1, nullptr);
  ASSERT_NE(panel_wc2, nullptr);

  ContextualTasksPermissionController* permission_controller =
      coordinator_->permission_controller();
  ASSERT_NE(permission_controller, nullptr);

  // `Show()` fails closed when the panel host reports closed.
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(false));
  SetActiveTab(tab1);
  coordinator_->Show(/*transition_from_tab=*/false,
                     omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
  EXPECT_FALSE(permission_controller->IsActiveWebContents(panel_wc1));

  // Opening the panel host activates `panel_wc1` while keeping `panel_wc2`
  // inactive.
  EXPECT_CALL(*mock_panel_host_, Show(_)).WillOnce([&]() {
    ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
        .WillByDefault(Return(true));
  });
  coordinator_->OnActiveTabChanged(*tab_list_, tab1);
  EXPECT_TRUE(permission_controller->IsActiveWebContents(panel_wc1));
  EXPECT_FALSE(permission_controller->IsActiveWebContents(panel_wc2));

  // Switching from open `tab1` to closed preserved `tab2` stops `panel_wc1`
  // without transiently activating `panel_wc2` or clearing its suppressed
  // state.
  bool audio_stopped = false;
  auto audio_ui = StartAudioCapture(panel_wc1, &audio_stopped);
  SetActiveTab(tab2);
  coordinator_->OnActiveTabChanged(*tab_list_, tab2);
  EXPECT_TRUE(audio_stopped);
  EXPECT_FALSE(permission_controller->IsActiveWebContents(panel_wc1));
  EXPECT_FALSE(permission_controller->IsActiveWebContents(panel_wc2));
}

TEST_F(ContextualTasksSidePanelCoordinatorPermissionTest,
       ReappliesInactivePromptSuppressionAfterHostSetWebContents) {
  display::test::TestScreen test_screen(
      /*create_display=*/true, /*register_screen=*/!display::Screen::Get());

  class ThinWebViewSimulatingPanelHost
      : public NiceMock<MockContextualTasksPanelHost> {
   public:
    void SetWebContents(content::WebContents* web_contents) override {
      MockContextualTasksPanelHost::SetWebContents(web_contents);
      if (web_contents) {
        if (auto* prm = permissions::PermissionRequestManager::FromWebContents(
                web_contents)) {
          prm->set_web_contents_supports_permission_requests(true);
        }
      }
    }
  };

  mock_panel_host_ = nullptr;
  coordinator_.reset();

  auto custom_host = std::make_unique<ThinWebViewSimulatingPanelHost>();
  ON_CALL(*custom_host, IsPanelInitialized()).WillByDefault(Return(true));
  ON_CALL(*custom_host, IsPanelOpenForContextualTask())
      .WillByDefault(Return(false));
  mock_panel_host_ = custom_host.get();

  coordinator_ = std::make_unique<ContextualTasksSidePanelCoordinator>(
      browser_window_.get(), std::move(custom_host),
      &mock_active_task_context_provider_, nullptr);

  tabs::TabInterface* tab1 = CreateMockTab();
  const SessionID tab1_id =
      sessions::SessionTabHelper::IdForTab(tab1->GetContents());
  ContextualTask task1(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(tab1_id))
      .WillByDefault(Return(task1));
  ON_CALL(*mock_controller_, GetTabsAssociatedWithTask(task1.GetTaskId()))
      .WillByDefault(Return(std::vector<SessionID>{tab1_id}));

  CreateCachedWebContentsForTesting(task1.GetTaskId(), /*is_open=*/false);
  content::WebContents* panel_wc =
      GetWebContentsForTaskForTesting(task1.GetTaskId());
  ASSERT_NE(panel_wc, nullptr);

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      panel_wc, GURL(permissions::MockPermissionRequest::kDefaultOrigin));
  permissions::PermissionRequestManager* prm =
      permissions::PermissionRequestManager::FromWebContents(panel_wc);
  ASSERT_NE(prm, nullptr);
  prm->DocumentOnLoadCompletedInPrimaryMainFrame();

  // Switching to `tab1` while the panel is closed runs `SetWebContents()`,
  // which simulates Android `ThinWebView` re-enabling permission requests;
  // `UpdateWebContentsForActiveTab()` must re-apply inactive suppression.
  SetActiveTab(tab1);
  coordinator_->OnActiveTabChanged(*tab_list_, tab1);
  ASSERT_EQ(mock_panel_host_->GetWebContents(), panel_wc);

  permissions::MockPermissionRequest::MockPermissionRequestState request_state;
  prm->AddRequest(panel_wc->GetPrimaryMainFrame(),
                  std::make_unique<permissions::MockPermissionRequest>(
                      permissions::RequestType::kMicStream,
                      permissions::PermissionRequestGestureType::GESTURE,
                      request_state.GetWeakPtr()));
  EXPECT_TRUE(request_state.cancelled);
  EXPECT_EQ(prm->GetCurrentPrompt(), nullptr);
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       ShownDurationRecordedByEntryPointWhenPanelCloses) {
  base::HistogramTester histogram_tester;

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_OMNIBOX_ACTION);
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kVisible,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  task_environment_.FastForwardBy(base::Seconds(12));
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SidePanel.ShownDuration.Omnibox", 0);

  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  histogram_tester.ExpectUniqueTimeSample(
      "ContextualTasks.SidePanel.ShownDuration.Omnibox", base::Seconds(12), 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SidePanel.ShownDuration.Other", 0);

  // A second close without the panel becoming visible again records nothing.
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SidePanel.ShownDuration.Omnibox", 1);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       ShownDurationFallsBackToEntrySource) {
  base::HistogramTester histogram_tester;

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT,
      /*use_no_animation=*/false, /*open_time_ticks=*/std::nullopt,
      ContextualTasksPanelController::EntrySource::kEphemeralToolbarButton);
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kVisible,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);
  task_environment_.FastForwardBy(base::Seconds(7));
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kSystemAction);

  histogram_tester.ExpectUniqueTimeSample(
      "ContextualTasks.SidePanel.ShownDuration.EphemeralToolbarButton",
      base::Seconds(7), 1);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       ShownDurationIgnoresDuplicateVisibleNotifications) {
  base::HistogramTester histogram_tester;

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_AIO_LINK);
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kVisible,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);
  task_environment_.FastForwardBy(base::Seconds(3));

  // A repeated `kVisible` must not restart the timer.
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kVisible,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);
  task_environment_.FastForwardBy(base::Seconds(2));

  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  histogram_tester.ExpectUniqueTimeSample(
      "ContextualTasks.SidePanel.ShownDuration.AioToCobr", base::Seconds(5), 1);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       ShownDurationNotRecordedOnDestruction) {
  base::HistogramTester histogram_tester;

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_OMNIBOX_ACTION);
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kVisible,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);
  task_environment_.FastForwardBy(base::Seconds(4));

  // Matches `SidePanel.ContextualTasks.ShownDuration`, which isn't recorded
  // when the window is closed while the panel is visible.
  mock_panel_host_ = nullptr;
  coordinator_.reset();

  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SidePanel.ShownDuration.Omnibox", 0);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       ShownDurationSplitWhenShownAgainFromDifferentEntryPoint) {
  base::HistogramTester histogram_tester;

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_OMNIBOX_ACTION);
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kVisible,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);
  task_environment_.FastForwardBy(base::Seconds(5));

  // Showing the already visible panel from another entry point ends the
  // segment attributed to the first entry point.
  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_AIO_LINK);
  histogram_tester.ExpectUniqueTimeSample(
      "ContextualTasks.SidePanel.ShownDuration.Omnibox", base::Seconds(5), 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SidePanel.ShownDuration.AioToCobr", 0);

  task_environment_.FastForwardBy(base::Seconds(3));
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  histogram_tester.ExpectUniqueTimeSample(
      "ContextualTasks.SidePanel.ShownDuration.AioToCobr", base::Seconds(3), 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SidePanel.ShownDuration.Omnibox", 1);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       ShownDurationNotSplitWhenShownAgainFromSameEntryPoint) {
  base::HistogramTester histogram_tester;

  ContextualTask task(base::Uuid::GenerateRandomV4());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_OMNIBOX_ACTION);
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kVisible,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);
  task_environment_.FastForwardBy(base::Seconds(5));

  coordinator_->Show(
      /*transition_from_tab=*/false,
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_OMNIBOX_ACTION);
  task_environment_.FastForwardBy(base::Seconds(3));
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  histogram_tester.ExpectUniqueTimeSample(
      "ContextualTasks.SidePanel.ShownDuration.Omnibox", base::Seconds(8), 1);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       ShownDurationSplitWhenSwitchingToTabWithDifferentTask) {
  base::HistogramTester histogram_tester;
  ClearCacheForTesting();
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));

  ContextualTask task_a(base::Uuid::GenerateRandomV4());
  ContextualTask task_b(base::Uuid::GenerateRandomV4());
  tabs::TabInterface* tab_a = tab_list_->GetActiveTab();
  tabs::TabInterface* tab_b = CreateMockTab();
  SessionID tab_a_id =
      sessions::SessionTabHelper::IdForTab(tab_a->GetContents());
  SessionID tab_b_id =
      sessions::SessionTabHelper::IdForTab(tab_b->GetContents());
  ON_CALL(*mock_controller_, GetContextualTaskForTab(tab_a_id))
      .WillByDefault(Return(task_a));
  ON_CALL(*mock_controller_, GetContextualTaskForTab(tab_b_id))
      .WillByDefault(Return(task_b));
  CreateCachedWebContentsForTesting(task_a.GetTaskId(), /*is_open=*/true);
  CreateCachedWebContentsForTesting(task_b.GetTaskId(), /*is_open=*/true);
  SetCacheItemEntrySourceForTesting(
      task_a.GetTaskId(),
      ContextualTasksPanelController::EntrySource::kAioToCobr,
      base::TimeTicks::Now());
  SetCacheItemEntrySourceForTesting(
      task_b.GetTaskId(),
      ContextualTasksPanelController::EntrySource::kAskGoogle,
      base::TimeTicks::Now());

  // The panel becomes visible on `tab_a`.
  UpdateWebContentsForActiveTab();
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kVisible,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);
  task_environment_.FastForwardBy(base::Seconds(5));

  // Switching to `tab_b` swaps in its task without closing the panel.
  SetActiveTab(tab_b);
  ASSERT_TRUE(UpdateWebContentsForActiveTab());
  histogram_tester.ExpectUniqueTimeSample(
      "ContextualTasks.SidePanel.ShownDuration.AioToCobr", base::Seconds(5), 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SidePanel.ShownDuration.AskGoogle", 0);

  task_environment_.FastForwardBy(base::Seconds(3));
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  histogram_tester.ExpectUniqueTimeSample(
      "ContextualTasks.SidePanel.ShownDuration.AskGoogle", base::Seconds(3), 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.SidePanel.ShownDuration.AioToCobr", 1);
}

TEST_F(ContextualTasksSidePanelCoordinatorTest,
       ShownDurationNotSplitWhenSwitchingToTabWithSameTask) {
  base::HistogramTester histogram_tester;
  ClearCacheForTesting();
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));

  ContextualTask task(base::Uuid::GenerateRandomV4());
  tabs::TabInterface* tab_b = CreateMockTab();
  ON_CALL(*mock_controller_, GetContextualTaskForTab(_))
      .WillByDefault(Return(task));
  CreateCachedWebContentsForTesting(task.GetTaskId(), /*is_open=*/true);
  SetCacheItemEntrySourceForTesting(
      task.GetTaskId(), ContextualTasksPanelController::EntrySource::kAioToCobr,
      base::TimeTicks::Now());

  UpdateWebContentsForActiveTab();
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kVisible,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);
  task_environment_.FastForwardBy(base::Seconds(5));

  SetActiveTab(tab_b);
  ASSERT_FALSE(UpdateWebContentsForActiveTab());
  task_environment_.FastForwardBy(base::Seconds(3));
  coordinator_->OnSurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);

  histogram_tester.ExpectUniqueTimeSample(
      "ContextualTasks.SidePanel.ShownDuration.AioToCobr", base::Seconds(8), 1);
}

TEST(ContextualTasksSidePanelCoordinatorEntryPointMetricVariantTest,
     MapsEntryPointToVariant) {
  using EntrySource = ContextualTasksPanelController::EntrySource;
  const struct {
    omnibox::ChromeAimEntryPoint entry_point;
    std::string_view expected_variant;
  } kTestCases[] = {
      {omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_OMNIBOX_ACTION,
       "Omnibox"},
      {omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_OMNIBOX_TAB_SEARCH,
       "Omnibox"},
      {omnibox::ChromeAimEntryPoint::
           DESKTOP_CHROME_COBROWSE_OMNIBOX_CONTEXTUAL_SUGGESTION,
       "Omnibox"},
      {omnibox::ChromeAimEntryPoint::
           DESKTOP_CHROME_COBROWSE_OMNIBOX_POPUP_BUTTON,
       "Omnibox"},
      {omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_OMNIBOX_KEYWORD_ENTRY_POINT,
       "Omnibox"},
      {omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_OMNIBOX_EVERYWHERE,
       "Omnibox"},
      {omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COMPOSEBOX_EVERYWHERE,
       "Omnibox"},
      {omnibox::ChromeAimEntryPoint::
           DESKTOP_CHROME_SRP_OMNIBOX_COMPOSEBOX_ENTRY_POINT,
       "Omnibox"},
      {omnibox::ChromeAimEntryPoint::
           DESKTOP_CHROME_OTHER_OMNIBOX_COMPOSEBOX_ENTRY_POINT,
       "Omnibox"},
      {omnibox::ChromeAimEntryPoint::
           DESKTOP_CHROME_COBROWSE_PINNED_TOOLBAR_BUTTON,
       "PermanentToolbarButton"},
      {omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_TOOLBAR_BUTTON,
       "EphemeralToolbarButton"},
      {omnibox::ChromeAimEntryPoint::
           DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT,
       "LensOverlay"},
      {omnibox::ChromeAimEntryPoint::
           DESKTOP_CHROME_PAGE_CONTEXT_MENU_ASK_GOOGLE,
       "AskGoogle"},
      {omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_APP_MENU_ASK_GOOGLE,
       "AskGoogle"},
      {omnibox::ChromeAimEntryPoint::
           DESKTOP_CHROME_CHROMNIENT_HOMEWORK_ACTION_CHIP,
       "AskGoogle"},
      {omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_AIO_LINK,
       "AioToCobr"},
      {omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_ABA_ONRAMP_IPH,
       "AbaOnRamp"},
      {omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_CONTEXTUAL_CUE,
       "ContextualCue"},
      // NTP entry points have no dedicated variant.
      {omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_NTP_REALBOX_ENTRY_POINT,
       "Other"},
      {omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT, "Other"},
  };

  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(test_case.entry_point);
    EXPECT_EQ(
        test_case.expected_variant,
        GetEntryPointMetricVariant(test_case.entry_point, EntrySource::kOther));
  }
}

TEST(ContextualTasksSidePanelCoordinatorEntryPointMetricVariantTest,
     FallsBackToEntrySource) {
  using EntrySource = ContextualTasksPanelController::EntrySource;
  const struct {
    EntrySource entry_source;
    std::string_view expected_variant;
  } kTestCases[] = {
      {EntrySource::kOther, "Other"},
      {EntrySource::kLensOverlay, "LensOverlay"},
      {EntrySource::kAiModeLinkClick, "AiModeLinkClick"},
      {EntrySource::kAioToCobr, "AioToCobr"},
      {EntrySource::kAskGoogle, "AskGoogle"},
      {EntrySource::kEphemeralToolbarButton, "EphemeralToolbarButton"},
      {EntrySource::kPermanentToolbarButton, "PermanentToolbarButton"},
      {EntrySource::kAbaOnRamp, "AbaOnRamp"},
  };

  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(static_cast<int>(test_case.entry_source));
    EXPECT_EQ(test_case.expected_variant,
              GetEntryPointMetricVariant(
                  omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT,
                  test_case.entry_source));
  }
}

TEST(ContextualTasksSidePanelCoordinatorEntryPointMetricVariantTest,
     EntryPointTakesPrecedenceOverEntrySource) {
  EXPECT_EQ(
      "Omnibox",
      GetEntryPointMetricVariant(
          omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_OMNIBOX_ACTION,
          ContextualTasksPanelController::EntrySource::
              kEphemeralToolbarButton));
}

}  // namespace contextual_tasks
