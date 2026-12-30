// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_web_contents_user_data.h"

#include <algorithm>
#include <array>
#include <concepts>
#include <optional>
#include <utility>
#include <variant>

#include "base/check_deref.h"
#include "base/containers/flat_map.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/supports_user_data.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/unguessable_token.h"
#include "build/build_config.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/contextual_search/contextual_search_service_factory.h"
#include "chrome/browser/contextual_search/contextual_search_web_contents_helper.h"
#include "chrome/browser/contextual_tasks/active_task_context_provider.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_context_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_context_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_cookie_synchronizer.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_eligibility_manager.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_permission_controller.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_delegate.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_utils.h"
#include "chrome/browser/contextual_tasks/mock_contextual_tasks_panel_controller.h"
#include "chrome/browser/contextual_tasks/mock_contextual_tasks_ui_service_delegate.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/media/webrtc/media_stream_capture_indicator.h"
#include "chrome/browser/permissions/chrome_permissions_client.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/tab_list/mock_tab_list_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/contextual_search/tab_contextualization_controller.h"
#include "chrome/browser/ui/tabs/page_context_eligibility_helper.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/test/base/testing_profile.h"
#include "components/contextual_search/contextual_search_metrics_recorder.h"
#include "components/contextual_search/contextual_search_service.h"
#include "components/contextual_search/contextual_search_session_handle.h"
#include "components/contextual_search/contextual_search_types.h"
#include "components/contextual_search/input_state_model.h"
#include "components/contextual_search/mock_contextual_search_context_controller.h"
#include "components/contextual_search/mock_contextual_search_session_handle.h"
#include "components/contextual_search/pref_names.h"
#include "components/contextual_tasks/public/features.h"
#include "components/contextual_tasks/public/mock_contextual_tasks_service.h"
#include "components/contextual_tasks/public/prefs.h"
#include "components/contextual_tasks/public/query_contextualizer.h"
#include "components/lens/contextual_input.h"
#include "components/lens/lens_features.h"
#include "components/lens/lens_overlay_mime_type.h"
#include "components/omnibox/browser/mock_aim_eligibility_service.h"
#include "components/omnibox/common/composebox_features.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/optimization_guide/content/browser/page_context_eligibility_observer.h"
#include "components/permissions/permission_request_manager.h"
#include "components/permissions/request_type.h"
#include "components/permissions/test/mock_permission_prompt_factory.h"
#include "components/permissions/test/mock_permission_request.h"
#include "components/prefs/pref_service.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/signin/public/base/test_signin_client.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/media_stream_request.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_web_contents_factory.h"
#include "content/public/test/web_contents_tester.h"
#include "extensions/buildflags/buildflags.h"
#include "net/base/net_errors.h"
#include "net/http/http_response_headers.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/mediastream/media_stream_request.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "third_party/lens_server_proto/lens_overlay_contextual_inputs.pb.h"
#include "third_party/lens_server_proto/search_communication.pb.h"
#include "third_party/omnibox_proto/input_type.pb.h"
#include "third_party/omnibox_proto/searchbox_config.pb.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "ui/display/screen.h"
#include "ui/display/test/test_screen.h"
#include "url/gurl.h"
#include "url/origin.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/lens/lens_search_controller.h"
#include "components/lens/lens_overlay_invocation_source.h"
#endif  // !BUILDFLAG(IS_ANDROID)

namespace contextual_tasks {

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
namespace {

class TestLensSearchController : public LensSearchController {
 public:
  explicit TestLensSearchController(tabs::TabInterface* tab)
      : LensSearchController(tab) {}
  ~TestLensSearchController() override = default;

  LensOverlayController* lens_overlay_controller() override { return nullptr; }
  bool IsClosing() override { return is_closing_; }
  std::optional<lens::LensOverlayInvocationSource> invocation_source()
      override {
    return invocation_source_;
  }

  void set_is_closing(bool is_closing) { is_closing_ = is_closing; }
  void set_invocation_source(
      std::optional<lens::LensOverlayInvocationSource> invocation_source) {
    invocation_source_ = invocation_source;
  }

 private:
  bool is_closing_ = false;
  std::optional<lens::LensOverlayInvocationSource> invocation_source_ =
      lens::LensOverlayInvocationSource::kContextualTasksComposebox;
};

}  // namespace
#endif  // !BUILDFLAG(IS_ANDROID)

std::unique_ptr<KeyedService> BuildTestSigninClient(
    content::BrowserContext* context) {
  Profile* profile = Profile::FromBrowserContext(context);
  return std::make_unique<TestSigninClient>(profile->GetPrefs());
}

lens::ClientToSearchMessage CreateInjectChromeInputMessage(
    lens::ClientToSearchMessage::InjectChromeInput::InputType input_type,
    bool is_active) {
  lens::ClientToSearchMessage message;
  auto* inject_input = message.mutable_inject_chrome_input();
  inject_input->set_input_type(input_type);
  inject_input->set_is_active(is_active);
  return message;
}

class ContextualTasksWebContentsUserDataTest : public testing::Test {
 protected:
  explicit ContextualTasksWebContentsUserDataTest(
      base::test::TaskEnvironment::TimeSource time_source =
          base::test::TaskEnvironment::TimeSource::DEFAULT)
      : task_environment_(time_source) {}

  void SetUp() override {
    TestingProfile::Builder builder;
    builder.AddTestingFactories(IdentityTestEnvironmentProfileAdaptor::
                                    GetIdentityTestEnvironmentFactories());
    builder.AddTestingFactory(ChromeSigninClientFactory::GetInstance(),
                              base::BindRepeating(&BuildTestSigninClient));
    profile_ = builder.Build();
    identity_test_env_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile_.get());

    auto* signin_client = static_cast<TestSigninClient*>(
        identity_test_env_adaptor_->identity_test_env()->signin_client());
    identity_test_env_adaptor_->identity_test_env()->SetTestURLLoaderFactory(
        signin_client->GetTestURLLoaderFactory());

    web_contents_factory_ = std::make_unique<content::TestWebContentsFactory>();
    web_contents_ = web_contents_factory_->CreateWebContents(profile_.get());
  }

  void TearDown() override {
    web_contents_ = nullptr;
    web_contents_factory_.reset();
    identity_test_env_adaptor_.reset();
    profile_.reset();
  }

  content::BrowserTaskEnvironment task_environment_;
  base::test::ScopedFeatureList default_feature_list_{
      kContextualTasksForceEntryPointEligibility};
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor> identity_test_env_adaptor_;
  std::unique_ptr<content::TestWebContentsFactory> web_contents_factory_;
  raw_ptr<content::WebContents> web_contents_;
};

TEST_F(ContextualTasksWebContentsUserDataTest, GetOrCreate) {
  // Initially null.
  EXPECT_FALSE(
      ContextualTasksWebContentsUserData::FromWebContents(web_contents_));

  // Create it.
  ContextualTasksWebContentsUserData::CreateForWebContents(web_contents_);
  auto* user_data =
      ContextualTasksWebContentsUserData::FromWebContents(web_contents_);
  EXPECT_TRUE(user_data);

  // Get it again.
  auto* user_data2 =
      ContextualTasksWebContentsUserData::FromWebContents(web_contents_);
  EXPECT_EQ(user_data, user_data2);
}

TEST_F(ContextualTasksWebContentsUserDataTest, SetAndGetModel) {
  ContextualTasksWebContentsUserData::CreateForWebContents(web_contents_);
  auto* user_data =
      ContextualTasksWebContentsUserData::FromWebContents(web_contents_);

  EXPECT_FALSE(user_data->input_state_model());

  auto mock_handle =
      std::make_shared<contextual_search::MockContextualSearchSessionHandle>();
  omnibox::SearchboxConfig config;
  auto input_state_model = std::make_unique<contextual_search::InputStateModel>(
      *mock_handle, config, GURL(), false, false, false);

  auto weak_ptr = input_state_model->AsWeakPtr();

  user_data->set_input_state_model(std::move(input_state_model));
  EXPECT_EQ(user_data->input_state_model().get(), weak_ptr.get());
}

class FakeUiService : public ContextualTasksUiService {
 public:
  explicit FakeUiService(Profile* profile)
      : ContextualTasksUiService(
            profile,
            std::make_unique<
                testing::NiceMock<MockContextualTasksUiServiceDelegate>>(),
            /*contextual_tasks_service=*/nullptr,
            /*identity_manager=*/nullptr,
            /*aim_eligibility_service=*/nullptr,
            /*eligibility_manager=*/nullptr,
            /*cookie_synchronizer=*/nullptr) {}

  bool IsSignedInToBrowserWithValidCredentials() override { return true; }
  bool IsUrlForPrimaryAccount(const GURL& url) override { return true; }
  bool IsAiUrl(const GURL& url) override {
    return url.GetHost() == "www.google.com" && url.GetPath() == "/search" &&
           url.GetQuery().find("udm=50") != std::string::npos;
  }
};

namespace {

// Tabs are identified by `tabs::TabHandle` in the WebUI and mojo APIs and by
// `SessionID` in the session handle. The assertions below verify that the two
// ID spaces cannot be mixed up: neither type converts to or compares with the
// other or with a raw integer, and `ContextualTasksWebContentsUserData` stores
// them as these types.
template <typename T, typename U>
concept EqualityComparable = requires(const T& t, const U& u) { t == u; };

static_assert(!std::convertible_to<tabs::TabHandle, SessionID>);
static_assert(!std::convertible_to<SessionID, tabs::TabHandle>);
static_assert(!std::convertible_to<int32_t, tabs::TabHandle>);
static_assert(!std::convertible_to<int32_t, SessionID>);
static_assert(!std::convertible_to<tabs::TabHandle, int32_t>);
static_assert(!std::convertible_to<SessionID, int32_t>);
static_assert(EqualityComparable<tabs::TabHandle, tabs::TabHandle>);
static_assert(EqualityComparable<SessionID, SessionID>);
static_assert(!EqualityComparable<tabs::TabHandle, SessionID>);
static_assert(!EqualityComparable<tabs::TabHandle, int32_t>);
static_assert(!EqualityComparable<SessionID, int32_t>);

using ContextLibraryTab = ContextualTasksWebContentsUserData::ContextLibraryTab;

static_assert(std::same_as<decltype(ContextLibraryTab::tab_handle),
                           std::optional<tabs::TabHandle>>);
static_assert(
    std::same_as<decltype(ContextLibraryTab::session_tab_id), SessionID>);
static_assert(
    std::same_as<decltype(std::declval<ContextualTasksWebContentsUserData>()
                              .tab_handle_to_session_id()),
                 const base::flat_map<tabs::TabHandle, SessionID>&>);

void InstallFakeUiService(Profile* profile) {
  ContextualTasksUiServiceFactory::GetInstance()->SetTestingFactory(
      profile, base::BindRepeating([](content::BrowserContext* context)
                                       -> std::unique_ptr<KeyedService> {
        return std::make_unique<FakeUiService>(
            Profile::FromBrowserContext(context));
      }));
}

}  // namespace

TEST_F(ContextualTasksWebContentsUserDataTest,
       GetOrCreateInputStateModel_UiServicePath) {
  ContextualTasksUiServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(),
      base::BindRepeating([](content::BrowserContext* context)
                              -> std::unique_ptr<KeyedService> {
        return std::make_unique<FakeUiService>(
            Profile::FromBrowserContext(context));
      }));

  ContextualTasksWebContentsUserData::CreateForWebContents(web_contents_);
  auto* user_data =
      ContextualTasksWebContentsUserData::FromWebContents(web_contents_);

  auto mock_handle =
      std::make_shared<contextual_search::MockContextualSearchSessionHandle>();

  auto model_weak = user_data->GetOrCreateInputStateModel(*mock_handle);
  ASSERT_TRUE(model_weak);
  EXPECT_TRUE(model_weak->browser_identity_matches_aim_identity_for_testing());

  ContextualTasksUiServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), base::NullCallback());
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       GetOrCreateInputStateModel_IdentityFallback_DefaultTrue) {
  ContextualTasksUiServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), base::BindRepeating([](content::BrowserContext*) {
        return std::unique_ptr<KeyedService>();
      }));

  AccountInfo account_info =
      identity_test_env_adaptor_->identity_test_env()->MakePrimaryAccountAvailable(
          "primary@example.com", signin::ConsentLevel::kSignin);
  identity_test_env_adaptor_->identity_test_env()->SetCookieAccounts(
      {{std::string(account_info.GetEmail()), account_info.GetGaiaId()}});

  ContextualTasksWebContentsUserData::CreateForWebContents(web_contents_);
  auto* user_data =
      ContextualTasksWebContentsUserData::FromWebContents(web_contents_);

  auto mock_handle =
      std::make_shared<contextual_search::MockContextualSearchSessionHandle>();

  auto model_weak = user_data->GetOrCreateInputStateModel(*mock_handle);
  ASSERT_TRUE(model_weak);
  EXPECT_TRUE(model_weak->browser_identity_matches_aim_identity_for_testing());

  // Reset testing factory to prevent dangling references to stack variables.
  ContextualTasksUiServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), base::NullCallback());
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       GetOrCreateInputStateModel_IdentityFallback_FalseBypassesIdentityManager) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kComposeboxDriveContextMenuOption,
      {{"enable_identity_fallback", "false"}});

  ContextualTasksUiServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), base::BindRepeating([](content::BrowserContext*) {
        return std::unique_ptr<KeyedService>();
      }));

  AccountInfo account_info =
      identity_test_env_adaptor_->identity_test_env()->MakePrimaryAccountAvailable(
          "primary@example.com", signin::ConsentLevel::kSignin);
  identity_test_env_adaptor_->identity_test_env()->SetCookieAccounts(
      {{std::string(account_info.GetEmail()), account_info.GetGaiaId()}});

  ContextualTasksWebContentsUserData::CreateForWebContents(web_contents_);
  auto* user_data =
      ContextualTasksWebContentsUserData::FromWebContents(web_contents_);

  auto mock_handle =
      std::make_shared<contextual_search::MockContextualSearchSessionHandle>();

  auto model_weak = user_data->GetOrCreateInputStateModel(*mock_handle);
  ASSERT_TRUE(model_weak);
  EXPECT_FALSE(model_weak->browser_identity_matches_aim_identity_for_testing());

  // Reset testing factory to prevent dangling references to stack variables.
  ContextualTasksUiServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), base::NullCallback());
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       GetOrCreateInputStateModel_MultipleSessions) {
  ContextualTasksWebContentsUserData::CreateForWebContents(web_contents_);
  auto* user_data =
      ContextualTasksWebContentsUserData::FromWebContents(web_contents_);

  auto mock_handle_a =
      std::make_shared<contextual_search::MockContextualSearchSessionHandle>();
  auto mock_handle_b =
      std::make_shared<contextual_search::MockContextualSearchSessionHandle>();

  ASSERT_NE(mock_handle_a->session_id(), mock_handle_b->session_id());

  // Create model for Session A
  auto model_a_weak = user_data->GetOrCreateInputStateModel(*mock_handle_a);
  ASSERT_TRUE(model_a_weak);

  // Create model for Session B. Model A should not be destroyed.
  auto model_b_weak = user_data->GetOrCreateInputStateModel(*mock_handle_b);
  ASSERT_TRUE(model_b_weak);
  EXPECT_TRUE(model_a_weak);

  // Retrieve Model A again. Verify it returns the existing Model A instance.
  auto model_a_weak_2 = user_data->GetOrCreateInputStateModel(*mock_handle_a);
  EXPECT_EQ(model_a_weak.get(), model_a_weak_2.get());

  // Destroy Session A. It should be garbage collected on next GetOrCreate call.
  mock_handle_a.reset();

  auto mock_handle_c =
      std::make_shared<contextual_search::MockContextualSearchSessionHandle>();
  user_data->GetOrCreateInputStateModel(*mock_handle_c);

  // Model A weak pointer should now be null (deleted from map).
  EXPECT_FALSE(model_a_weak);
}

TEST_F(
    ContextualTasksWebContentsUserDataTest,
    GetOrCreateInputStateModel_UpdatesStaleEmptyConfigWhenValidConfigAvailable) {
  // Prepare a valid searchbox config containing active tool definitions.
  omnibox::SearchboxConfig valid_config;
  valid_config.mutable_rule_set();
  auto* tool = valid_config.add_tool_configs();
  tool->set_tool_key(omnibox::TOOL_MODE_DEEP_SEARCH);
  // Set up MockAimEligibilityService to dynamically return `current_config`.
  const omnibox::SearchboxConfig* current_config = nullptr;
  AimEligibilityServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(),
      base::BindRepeating(
          [](const omnibox::SearchboxConfig** config_ptr,
             content::BrowserContext* context)
              -> std::unique_ptr<KeyedService> {
            auto mock =
                std::make_unique<testing::NiceMock<MockAimEligibilityService>>(
                    *Profile::FromBrowserContext(context)->GetPrefs(),
                    /*template_url_service=*/nullptr,
                    /*url_loader_factory=*/nullptr,
                    /*identity_manager=*/nullptr);
            ON_CALL(*mock, GetSearchboxConfig()).WillByDefault([config_ptr]() {
              return *config_ptr;
            });
            return mock;
          },
          &current_config));
  // Initialize WebContents user data and create a mock session handle.
  ContextualTasksWebContentsUserData::CreateForWebContents(web_contents_);
  auto* user_data =
      ContextualTasksWebContentsUserData::FromWebContents(web_contents_);
  auto mock_handle =
      std::make_shared<contextual_search::MockContextualSearchSessionHandle>();

  // Initial creation with empty/null config: model has has_valid_config() ==
  // false.
  auto model_initial = user_data->GetOrCreateInputStateModel(*mock_handle);
  ASSERT_TRUE(model_initial);
  EXPECT_FALSE(model_initial->has_valid_config());
  std::array<contextual_search::MockContextualSearchSessionHandle, 4>
      other_handles;
  int notify_count = 0;
  auto subscription = model_initial->Subscribe(
      base::BindLambdaForTesting([&](const omnibox::InputState&) {
        ++notify_count;
        for (auto& other_handle : other_handles) {
          EXPECT_TRUE(user_data->GetOrCreateInputStateModel(other_handle));
        }
      }));
  // A non-empty searchbox configuration becomes available.
  current_config = &valid_config;

  // Calling `GetOrCreateInputStateModel` again should update the existing
  // cached model in-place rather than invalidating it, preserving
  // subscriptions.
  auto model_updated = user_data->GetOrCreateInputStateModel(*mock_handle);
  EXPECT_EQ(1, notify_count);
  ASSERT_TRUE(model_updated);
  EXPECT_TRUE(model_updated->has_valid_config());
  EXPECT_THAT(model_updated->GetInputState().allowed_tools,
              testing::ElementsAre(omnibox::TOOL_MODE_DEEP_SEARCH));
  // The existing instance is updated in-place without destroying weak pointers.
  EXPECT_TRUE(model_initial);
  EXPECT_EQ(model_initial.get(), model_updated.get());

  // Reset testing factory to prevent dangling references to stack variables.
  AimEligibilityServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), base::NullCallback());
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       GetOrCreateInputStateModel_UpdatesIdentityStateOnCacheHit) {
  class ConfigurableUiService : public FakeUiService {
   public:
    ConfigurableUiService(Profile* profile, bool* signed_in, bool* url_match)
        : FakeUiService(profile),
          signed_in_(signed_in),
          url_match_(url_match) {}
    bool IsSignedInToBrowserWithValidCredentials() override {
      return *signed_in_;
    }
    bool IsUrlForPrimaryAccount(const GURL& url) override {
      return *url_match_;
    }

   private:
    raw_ptr<bool> signed_in_;
    raw_ptr<bool> url_match_;
  };

  bool is_signed_in = true;
  bool is_url_for_primary = true;
  ContextualTasksUiServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(),
      base::BindRepeating(
          [](bool* signed_in, bool* url_match, content::BrowserContext* context)
              -> std::unique_ptr<KeyedService> {
            return std::make_unique<ConfigurableUiService>(
                Profile::FromBrowserContext(context), signed_in, url_match);
          },
          &is_signed_in, &is_url_for_primary));

  ContextualTasksWebContentsUserData::CreateForWebContents(web_contents_);
  auto* user_data =
      ContextualTasksWebContentsUserData::FromWebContents(web_contents_);
  auto mock_handle =
      std::make_shared<contextual_search::MockContextualSearchSessionHandle>();

  auto model_initial = user_data->GetOrCreateInputStateModel(*mock_handle);
  ASSERT_TRUE(model_initial);
  EXPECT_TRUE(model_initial->is_signed_in_for_testing());
  EXPECT_TRUE(
      model_initial->browser_identity_matches_aim_identity_for_testing());

  // Simulate signing out and retrieving the cached InputStateModel again.
  is_signed_in = false;
  is_url_for_primary = false;
  auto model_updated = user_data->GetOrCreateInputStateModel(*mock_handle);
  ASSERT_TRUE(model_updated);
  EXPECT_EQ(model_initial.get(), model_updated.get());
  EXPECT_FALSE(model_updated->is_signed_in_for_testing());
  EXPECT_FALSE(
      model_updated->browser_identity_matches_aim_identity_for_testing());

  std::array<contextual_search::MockContextualSearchSessionHandle, 4>
      other_handles;
  int notify_count = 0;
  auto subscription = model_initial->Subscribe(
      base::BindLambdaForTesting([&](const omnibox::InputState&) {
        ++notify_count;
        for (auto& other_handle : other_handles) {
          EXPECT_TRUE(user_data->GetOrCreateInputStateModel(other_handle));
        }
      }));
  is_signed_in = true;
  is_url_for_primary = true;
  auto model_reentered = user_data->GetOrCreateInputStateModel(*mock_handle);
  EXPECT_EQ(1, notify_count);
  ASSERT_TRUE(model_reentered);
  EXPECT_EQ(model_initial.get(), model_reentered.get());
  EXPECT_TRUE(model_reentered->is_signed_in_for_testing());

  ContextualTasksUiServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), base::NullCallback());
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       OnSuggestInputsChanged_DisabledByDefault) {
  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();
  ON_CALL(*mock_handle, search_session_id())
      .WillByDefault(testing::Return("suggest_session_disabled"));

  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  user_data->OnHandshakeComplete();

  std::vector<lens::ClientToSearchMessage> suggest_messages;
  user_data->SetSearchMessageDispatcherForTesting(base::BindLambdaForTesting(
      [&](const lens::ClientToSearchMessage& message) {
        if (message.has_on_suggest_inputs_changed()) {
          suggest_messages.push_back(message);
        }
      }));

  base::UnguessableToken token = base::UnguessableToken::Create();
  mock_handle->GetUploadedContextTokensForTesting().push_back(token);
  mock_handle->AttachTabPendingUpload(token, SessionID::FromSerializedValue(10),
                                      GURL("https://example.com/1"), "Tab 1");
  contextual_search::FileInfo file_info;
  file_info.file_token = token;
  lens::LensOverlayRequestId req_id;
  req_id.set_context_id(101);
  file_info.request_id = req_id;
  file_info.upload_status =
      contextual_search::ContextUploadStatus::kUploadSuccessful;
  std::vector<contextual_search::FileInfo> uploaded_files = {file_info};
  ON_CALL(*mock_handle, GetUploadedContextFileInfos())
      .WillByDefault(testing::ReturnPointee(&uploaded_files));

  user_data->OnTabContextUploadStarted(token);
  user_data->OnContextUploadStatusChanged(
      token, lens::MimeType::kHtml,
      contextual_search::ContextUploadStatus::kUploadSuccessful, std::nullopt);
  EXPECT_TRUE(suggest_messages.empty());
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       OnSuggestInputsChanged_ExplicitTabUploadAndRemovalLifecycle) {
  base::test::ScopedFeatureList feature_list{
      kContextualTasksTabBasedSuggestions};

  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();
  ON_CALL(*mock_handle, search_session_id())
      .WillByDefault(testing::Return("suggest_session_123"));

  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  user_data->OnHandshakeComplete();

  std::vector<lens::ClientToSearchMessage> suggest_messages;
  user_data->SetSearchMessageDispatcherForTesting(base::BindLambdaForTesting(
      [&](const lens::ClientToSearchMessage& message) {
        if (message.has_on_suggest_inputs_changed()) {
          suggest_messages.push_back(message);
        }
      }));

  // Attach Tab 1 and start uploading: no OnSuggestInputsChanged while in
  // flight.
  base::UnguessableToken token1 = base::UnguessableToken::Create();
  contextual_search::FileInfo file1;
  file1.file_token = token1;
  lens::LensOverlayRequestId req1;
  req1.set_context_id(101);
  file1.request_id = req1;
  file1.upload_status =
      contextual_search::ContextUploadStatus::kUploadSuccessful;
  file1.input_data = std::make_unique<lens::ContextualInputData>();
  file1.input_data->upload_type = lens::LensOverlayContextualInputUploadType::
      CONTEXTUAL_INPUT_UPLOAD_TYPE_EXPLICIT;

  std::vector<contextual_search::FileInfo> uploaded_files;
  uploaded_files.push_back(file1);
  ON_CALL(*mock_handle, GetUploadedContextFileInfos())
      .WillByDefault(testing::ReturnPointee(&uploaded_files));

  // Attaching the tab notifies `user_data` of the tab context change, which
  // updates its context library input state and suggest inputs.
  user_data->OnTabContextUploadStarted(token1);
  mock_handle->GetUploadedContextTokensForTesting().push_back(token1);
  mock_handle->AttachTabPendingUpload(token1,
                                      SessionID::FromSerializedValue(10),
                                      GURL("https://example.com/1"), "Tab 1");
  EXPECT_TRUE(suggest_messages.empty());

  // Tab 1 finishes uploading -> emits OnSuggestInputsChanged with Tab 1.
  user_data->OnContextUploadStatusChanged(
      token1, lens::MimeType::kHtml,
      contextual_search::ContextUploadStatus::kUploadSuccessful, std::nullopt);
  ASSERT_EQ(suggest_messages.size(), 1u);
  const auto& first_update =
      suggest_messages.back().on_suggest_inputs_changed();
  ASSERT_EQ(first_update.added_contexts_size(), 1);
  EXPECT_EQ(first_update.added_contexts(0).search_session_id(),
            "suggest_session_123");
  EXPECT_EQ(first_update.added_contexts(0).request_id().context_id(), 101);
  EXPECT_EQ(first_update.added_contexts(0).contextual_input_upload_type(),
            lens::LensOverlayContextualInputUploadType::
                CONTEXTUAL_INPUT_UPLOAD_TYPE_EXPLICIT);

  // Attach Tab 2 and start uploading: no redundant OnSuggestInputsChanged while
  // Tab 2 is still uploading.
  base::UnguessableToken token2 = base::UnguessableToken::Create();
  contextual_search::FileInfo file2;
  file2.file_token = token2;
  lens::LensOverlayRequestId req2;
  req2.set_context_id(202);
  file2.request_id = req2;
  file2.upload_status =
      contextual_search::ContextUploadStatus::kUploadSuccessful;
  uploaded_files.push_back(file2);

  user_data->OnTabContextUploadStarted(token2);
  mock_handle->GetUploadedContextTokensForTesting().push_back(token2);
  mock_handle->AttachTabPendingUpload(token2,
                                      SessionID::FromSerializedValue(20),
                                      GURL("https://example.com/2"), "Tab 2");
  EXPECT_EQ(suggest_messages.size(), 1u);

  // Tab 2 finishes uploading -> emits OnSuggestInputsChanged with both tabs.
  user_data->OnContextUploadStatusChanged(
      token2, lens::MimeType::kHtml,
      contextual_search::ContextUploadStatus::kUploadSuccessful, std::nullopt);
  ASSERT_EQ(suggest_messages.size(), 2u);
  const auto& second_update =
      suggest_messages.back().on_suggest_inputs_changed();
  ASSERT_EQ(second_update.added_contexts_size(), 2);
  EXPECT_EQ(second_update.added_contexts(0).request_id().context_id(), 101);
  EXPECT_EQ(second_update.added_contexts(1).request_id().context_id(), 202);

  // Removing Tab 1 emits OnSuggestInputsChanged with only Tab 2.
  user_data->DeleteContext(token1);
  ASSERT_EQ(suggest_messages.size(), 3u);
  const auto& third_update =
      suggest_messages.back().on_suggest_inputs_changed();
  ASSERT_EQ(third_update.added_contexts_size(), 1);
  EXPECT_EQ(third_update.added_contexts(0).request_id().context_id(), 202);

  // Clearing all files emits an empty OnSuggestInputsChanged once.
  user_data->ClearFiles();
  ASSERT_EQ(suggest_messages.size(), 4u);
  EXPECT_EQ(
      suggest_messages.back().on_suggest_inputs_changed().added_contexts_size(),
      0);

  // Subsequent no-op updates do not emit duplicate empty messages.
  user_data->ClearFiles();
  EXPECT_EQ(suggest_messages.size(), 4u);
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       OnSuggestInputsChanged_ImplicitAndDelayedTabsExcluded) {
  base::test::ScopedFeatureList feature_list{
      kContextualTasksTabBasedSuggestions};

  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();
  ON_CALL(*mock_handle, search_session_id())
      .WillByDefault(testing::Return("suggest_session_implicit"));

  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  user_data->OnHandshakeComplete();

  std::vector<lens::ClientToSearchMessage> suggest_messages;
  user_data->SetSearchMessageDispatcherForTesting(base::BindLambdaForTesting(
      [&](const lens::ClientToSearchMessage& message) {
        if (message.has_on_suggest_inputs_changed()) {
          suggest_messages.push_back(message);
        }
      }));

  // 1. Implicit upload (`is_implicit_upload = true`) must not emit suggest
  // inputs.
  base::UnguessableToken implicit_token = base::UnguessableToken::Create();
  mock_handle->GetUploadedContextTokensForTesting().push_back(implicit_token);
  mock_handle->AttachTabPendingUpload(
      implicit_token, SessionID::FromSerializedValue(10),
      GURL("https://example.com/implicit"), "Implicit Tab");
  contextual_search::FileInfo implicit_file;
  implicit_file.file_token = implicit_token;
  implicit_file.is_implicit_upload = true;
  lens::LensOverlayRequestId req_id;
  req_id.set_context_id(303);
  implicit_file.request_id = req_id;
  implicit_file.upload_status =
      contextual_search::ContextUploadStatus::kUploadSuccessful;

  std::vector<contextual_search::FileInfo> uploaded_files = {implicit_file};
  ON_CALL(*mock_handle, GetUploadedContextFileInfos())
      .WillByDefault(testing::ReturnPointee(&uploaded_files));

  user_data->OnContextUploadStatusChanged(
      implicit_token, lens::MimeType::kHtml,
      contextual_search::ContextUploadStatus::kUploadSuccessful, std::nullopt);
  EXPECT_TRUE(suggest_messages.empty());

  // 2. Delayed tab (`AddPendingDelayedTab`) must not emit suggest inputs.
  // Adding it notifies `user_data` of the tab context change.
  mock_handle->AddPendingDelayedTab(SessionID::FromSerializedValue(20),
                                    GURL("https://example.com/delayed"),
                                    "Delayed Tab");
  EXPECT_TRUE(suggest_messages.empty());
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       OnSuggestInputsChanged_UploadFailureClearsAndRecoveryRestores) {
  base::test::ScopedFeatureList feature_list{
      kContextualTasksTabBasedSuggestions};

  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();
  ON_CALL(*mock_handle, search_session_id())
      .WillByDefault(testing::Return("suggest_session_recovery"));

  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  user_data->OnHandshakeComplete();

  std::vector<lens::ClientToSearchMessage> suggest_messages;
  user_data->SetSearchMessageDispatcherForTesting(base::BindLambdaForTesting(
      [&](const lens::ClientToSearchMessage& message) {
        if (message.has_on_suggest_inputs_changed()) {
          suggest_messages.push_back(message);
        }
      }));

  base::UnguessableToken token = base::UnguessableToken::Create();
  mock_handle->GetUploadedContextTokensForTesting().push_back(token);
  mock_handle->AttachTabPendingUpload(token, SessionID::FromSerializedValue(10),
                                      GURL("https://example.com/1"), "Tab 1");
  contextual_search::FileInfo file_info;
  file_info.file_token = token;
  lens::LensOverlayRequestId req_id;
  req_id.set_context_id(404);
  file_info.request_id = req_id;
  file_info.upload_status =
      contextual_search::ContextUploadStatus::kUploadSuccessful;
  std::vector<contextual_search::FileInfo> uploaded_files = {file_info};
  ON_CALL(*mock_handle, GetUploadedContextFileInfos())
      .WillByDefault(testing::ReturnPointee(&uploaded_files));

  user_data->OnTabContextUploadStarted(token);
  user_data->OnContextUploadStatusChanged(
      token, lens::MimeType::kHtml,
      contextual_search::ContextUploadStatus::kUploadSuccessful, std::nullopt);
  ASSERT_EQ(suggest_messages.size(), 1u);
  EXPECT_EQ(
      suggest_messages.back().on_suggest_inputs_changed().added_contexts_size(),
      1);

  // Expiry or failure removes the tab from suggest inputs.
  user_data->OnContextUploadStatusChanged(
      token, lens::MimeType::kHtml,
      contextual_search::ContextUploadStatus::kUploadExpired, std::nullopt);
  ASSERT_EQ(suggest_messages.size(), 2u);
  EXPECT_EQ(
      suggest_messages.back().on_suggest_inputs_changed().added_contexts_size(),
      0);

  // Re-upload completion restores the tab in suggest inputs.
  user_data->OnContextUploadStatusChanged(
      token, lens::MimeType::kHtml,
      contextual_search::ContextUploadStatus::kUploadSuccessful, std::nullopt);
  ASSERT_EQ(suggest_messages.size(), 3u);
  ASSERT_EQ(
      suggest_messages.back().on_suggest_inputs_changed().added_contexts_size(),
      1);
  EXPECT_EQ(suggest_messages.back()
                .on_suggest_inputs_changed()
                .added_contexts(0)
                .request_id()
                .context_id(),
            404);
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       OnTaskDisassociatedFromTab_RemovesContextAndUnmountsContextLibrary) {
  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();

  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(task_id, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  user_data->SetTaskId(task_id);
  user_data->OnHandshakeComplete();

  std::vector<lens::ClientToSearchMessage> inject_messages;
  user_data->SetSearchMessageDispatcherForTesting(base::BindLambdaForTesting(
      [&](const lens::ClientToSearchMessage& message) {
        if (message.has_inject_chrome_input() &&
            message.inject_chrome_input().input_type() ==
                lens::ClientToSearchMessage::InjectChromeInput::
                    CONTEXT_LIBRARY) {
          inject_messages.push_back(message);
        }
      }));

  // Attach Tab 10: mounts the context library button (`is_active = true`).
  const SessionID tab_id = SessionID::FromSerializedValue(10);
  base::UnguessableToken token = base::UnguessableToken::Create();
  mock_handle->GetUploadedContextTokensForTesting().push_back(token);
  mock_handle->AttachTabPendingUpload(token, tab_id,
                                      GURL("https://example.com/1"), "Tab 1");
  ASSERT_EQ(inject_messages.size(), 1u);
  EXPECT_TRUE(inject_messages.back().inject_chrome_input().is_active());
  EXPECT_EQ(user_data->GetSelectedTabs().size(), 1u);

  // Disassociating Tab 10 from the task removes its context and unmounts the
  // context library button (`is_active = false`).
  user_data->OnTaskDisassociatedFromTab(task_id, tab_id);
  EXPECT_TRUE(user_data->GetSelectedTabs().empty());
  ASSERT_EQ(inject_messages.size(), 2u);
  EXPECT_FALSE(inject_messages.back().inject_chrome_input().is_active());
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       AppendTabContextsToOnSubmitQueryResponse_RecordsZeroAttachedCount) {
  base::HistogramTester histogram_tester;

  ContextualTasksWebContentsUserData::CreateForWebContents(web_contents_);
  auto* user_data =
      ContextualTasksWebContentsUserData::FromWebContents(web_contents_);

  auto mock_handle =
      std::make_unique<contextual_search::MockContextualSearchSessionHandle>();
  auto* session_handle_ptr = mock_handle.get();

  auto* helper = ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
      web_contents_);
  helper->SetTaskSession(std::nullopt, std::move(mock_handle), nullptr);

  lens::ClientToSearchMessage response_message;
  user_data->AppendTabContextsToOnSubmitQueryResponseForTesting(
      &response_message, session_handle_ptr, std::nullopt);

  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.TabCoins.AttachedCountAtSubmission", 0, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.TabCoins.AttachedCountAtSubmission.Explicit", 0, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.TabCoins.AttachedCountAtSubmission.Implicit", 0, 1);
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       AppendTabContextsToOnSubmitQueryResponse_RecordsAttachedCount) {
  base::HistogramTester histogram_tester;

  ContextualTasksWebContentsUserData::CreateForWebContents(web_contents_);
  auto* user_data =
      ContextualTasksWebContentsUserData::FromWebContents(web_contents_);

  auto mock_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* session_handle_ptr = mock_handle.get();
  ON_CALL(*session_handle_ptr, search_session_id())
      .WillByDefault(testing::Return("mock_session_id"));

  auto token1 = base::UnguessableToken::Create();
  auto token2 = base::UnguessableToken::Create();
  auto token3 = base::UnguessableToken::Create();
  auto token_missing_req = base::UnguessableToken::Create();
  session_handle_ptr->GetUploadedContextTokensForTesting().push_back(token1);
  session_handle_ptr->GetUploadedContextTokensForTesting().push_back(token2);
  session_handle_ptr->GetUploadedContextTokensForTesting().push_back(token3);
  session_handle_ptr->GetUploadedContextTokensForTesting().push_back(
      token_missing_req);
  session_handle_ptr->AttachTabPendingUpload(
      token1, SessionID::FromSerializedValue(1), GURL("https://example.com/1"),
      "Tab 1");
  session_handle_ptr->AttachTabPendingUpload(
      token2, SessionID::FromSerializedValue(2), GURL("https://example.com/2"),
      "Tab 2");
  session_handle_ptr->AttachTabPendingUpload(
      token3, SessionID::FromSerializedValue(3), GURL("https://example.com/3"),
      "Tab 3");
  session_handle_ptr->AttachTabPendingUpload(
      token_missing_req, SessionID::FromSerializedValue(4),
      GURL("https://example.com/4"), "Tab 4");

  contextual_search::FileInfo file1;
  file1.file_token = token1;
  lens::LensOverlayRequestId req1;
  req1.set_context_id(101);
  file1.request_id = req1;
  file1.upload_status =
      contextual_search::ContextUploadStatus::kUploadSuccessful;
  file1.input_data = std::make_unique<lens::ContextualInputData>();
  file1.input_data->upload_type = lens::LensOverlayContextualInputUploadType::
      CONTEXTUAL_INPUT_UPLOAD_TYPE_EXPLICIT;

  contextual_search::FileInfo file2;
  file2.file_token = token2;
  lens::LensOverlayRequestId req2;
  req2.set_context_id(202);
  file2.request_id = req2;
  file2.upload_status =
      contextual_search::ContextUploadStatus::kUploadSuccessful;

  contextual_search::FileInfo file3_implicit;
  file3_implicit.file_token = token3;
  file3_implicit.is_implicit_upload = true;
  lens::LensOverlayRequestId req3;
  req3.set_context_id(303);
  req3.set_media_type(lens::LensOverlayRequestId::MEDIA_TYPE_WEBPAGE_AND_IMAGE);
  file3_implicit.request_id = req3;
  file3_implicit.upload_status =
      contextual_search::ContextUploadStatus::kUploadSuccessful;
  lens::LensOverlayRequestId viewport_req3;
  viewport_req3.set_uuid(304);
  viewport_req3.set_context_id(303);
  file3_implicit.viewport_request_id = viewport_req3;
  file3_implicit.input_data = std::make_unique<lens::ContextualInputData>();
  file3_implicit.input_data->is_implicit_upload = true;
  file3_implicit.input_data->upload_type =
      lens::LensOverlayContextualInputUploadType::
          CONTEXTUAL_INPUT_UPLOAD_TYPE_RECONTEXTUALIZATION;

  // `file4_no_req` has no `request_id` and must not be added to the submission
  // proto or counted in the submission histograms.
  contextual_search::FileInfo file4_no_req;
  file4_no_req.file_token = token_missing_req;

  std::vector<contextual_search::FileInfo> uploaded_files = {
      file1, file2, file3_implicit, file4_no_req};
  ON_CALL(*session_handle_ptr, GetUploadedContextFileInfos())
      .WillByDefault(testing::ReturnPointee(&uploaded_files));

  auto* helper = ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
      web_contents_);
  helper->SetTaskSession(std::nullopt, std::move(mock_handle), nullptr);

  lens::ClientToSearchMessage response_message;
  user_data->AppendTabContextsToOnSubmitQueryResponseForTesting(
      &response_message, session_handle_ptr, std::nullopt);

  const auto& response = response_message.on_submit_query_response();
  ASSERT_EQ(response.added_contexts_size(), 4);
  EXPECT_EQ(response.added_contexts(2).request_id().context_id(), 303);
  EXPECT_EQ(response.added_contexts(2).request_id().media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_WEBPAGE_AND_IMAGE);
  EXPECT_EQ(response.added_contexts(3).search_session_id(), "mock_session_id");
  EXPECT_EQ(response.added_contexts(3).request_id().uuid(), 304u);
  EXPECT_EQ(response.added_contexts(3).request_id().context_id(), 303);
  EXPECT_EQ(response.added_contexts(3).request_id().media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_DEFAULT_IMAGE);
  EXPECT_EQ(response.added_contexts(3).contextual_input_upload_type(),
            lens::LensOverlayContextualInputUploadType::
                CONTEXTUAL_INPUT_UPLOAD_TYPE_RECONTEXTUALIZATION);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.TabCoins.AttachedCountAtSubmission", 3, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.TabCoins.AttachedCountAtSubmission.Explicit", 2, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.TabCoins.AttachedCountAtSubmission.Implicit", 1, 1);
}

TEST_F(
    ContextualTasksWebContentsUserDataTest,
    HandleOnSubmitQueryRequest_WithoutRecentInteraction_PostsEmptyResponseAndPreservesContext) {
  auto mock_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* session_handle_ptr = mock_handle.get();
  ON_CALL(*session_handle_ptr, search_session_id())
      .WillByDefault(testing::Return("mock_session_id"));

  auto token1 = base::UnguessableToken::Create();
  session_handle_ptr->GetUploadedContextTokensForTesting().push_back(token1);
  session_handle_ptr->AttachTabPendingUpload(
      token1, SessionID::FromSerializedValue(1), GURL("https://example.com/1"),
      "Tab 1");

  contextual_search::FileInfo file1;
  file1.file_token = token1;
  lens::LensOverlayRequestId req1;
  req1.set_context_id(101);
  file1.request_id = req1;
  file1.upload_status =
      contextual_search::ContextUploadStatus::kUploadSuccessful;
  std::vector<contextual_search::FileInfo> uploaded_files = {file1};
  ON_CALL(*session_handle_ptr, GetUploadedContextFileInfos())
      .WillByDefault(testing::ReturnPointee(&uploaded_files));

  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(mock_handle), nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  user_data->OnHandshakeComplete();

  std::vector<lens::ClientToSearchMessage> submit_responses;
  user_data->SetSearchMessageDispatcherForTesting(base::BindLambdaForTesting(
      [&submit_responses](const lens::ClientToSearchMessage& message) {
        if (message.has_on_submit_query_response()) {
          submit_responses.push_back(message);
        }
      }));

  ASSERT_FALSE(web_contents_->HasRecentInteraction());

  user_data->HandleOnSubmitQueryRequest();

  ASSERT_EQ(submit_responses.size(), 1u);
  EXPECT_EQ(
      submit_responses[0].on_submit_query_response().added_contexts_size(), 0);
  EXPECT_EQ(
      submit_responses[0].on_submit_query_response().removed_contexts_size(),
      0);
  EXPECT_EQ(user_data->GetSelectedTabs().size(), 1u);
  EXPECT_EQ(session_handle_ptr->GetUploadedContextTokens().size(), 1u);
  EXPECT_EQ(session_handle_ptr->GetSubmittedContextTokens().size(), 0u);
}

TEST_F(
    ContextualTasksWebContentsUserDataTest,
    HandleOnSubmitQueryRequest_ReplayInteraction_PostsEmptyResponseAndPreservesContext) {
  auto mock_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* session_handle_ptr = mock_handle.get();
  ON_CALL(*session_handle_ptr, search_session_id())
      .WillByDefault(testing::Return("mock_session_id"));

  auto token1 = base::UnguessableToken::Create();
  session_handle_ptr->GetUploadedContextTokensForTesting().push_back(token1);
  session_handle_ptr->AttachTabPendingUpload(
      token1, SessionID::FromSerializedValue(1), GURL("https://example.com/1"),
      "Tab 1");

  contextual_search::FileInfo file1;
  file1.file_token = token1;
  lens::LensOverlayRequestId req1;
  req1.set_context_id(101);
  file1.request_id = req1;
  file1.upload_status =
      contextual_search::ContextUploadStatus::kUploadSuccessful;
  std::vector<contextual_search::FileInfo> uploaded_files = {file1};
  ON_CALL(*session_handle_ptr, GetUploadedContextFileInfos())
      .WillByDefault(testing::ReturnPointee(&uploaded_files));

  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(mock_handle), nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  user_data->OnHandshakeComplete();

  std::vector<lens::ClientToSearchMessage> submit_responses;
  user_data->SetSearchMessageDispatcherForTesting(base::BindLambdaForTesting(
      [&submit_responses](const lens::ClientToSearchMessage& message) {
        if (message.has_on_submit_query_response()) {
          submit_responses.push_back(message);
        }
      }));

  // 1. First submission with user interaction attaches context.
  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  user_data->HandleOnSubmitQueryRequest();

  ASSERT_EQ(submit_responses.size(), 1u);
  ASSERT_EQ(
      submit_responses[0].on_submit_query_response().added_contexts_size(), 1);
  EXPECT_EQ(submit_responses[0]
                .on_submit_query_response()
                .added_contexts(0)
                .request_id()
                .context_id(),
            101);
  EXPECT_EQ(session_handle_ptr->GetUploadedContextTokens().size(), 0u);
  EXPECT_EQ(session_handle_ptr->GetSubmittedContextTokens().size(), 1u);

  // 2. Attach a second tab and replay `OnSubmitQueryRequest` without a new
  // interaction: posts an empty response and preserves the pending tab context.
  submit_responses.clear();
  auto token2 = base::UnguessableToken::Create();
  session_handle_ptr->GetUploadedContextTokensForTesting().push_back(token2);
  session_handle_ptr->AttachTabPendingUpload(
      token2, SessionID::FromSerializedValue(2), GURL("https://example.com/2"),
      "Tab 2");
  contextual_search::FileInfo file2;
  file2.file_token = token2;
  lens::LensOverlayRequestId req2;
  req2.set_context_id(202);
  file2.request_id = req2;
  file2.upload_status =
      contextual_search::ContextUploadStatus::kUploadSuccessful;
  uploaded_files = {file2};

  user_data->HandleOnSubmitQueryRequest();

  ASSERT_EQ(submit_responses.size(), 1u);
  EXPECT_EQ(
      submit_responses[0].on_submit_query_response().added_contexts_size(), 0);
  EXPECT_EQ(
      submit_responses[0].on_submit_query_response().removed_contexts_size(),
      0);
  EXPECT_EQ(session_handle_ptr->GetUploadedContextTokens().size(), 1u);
  EXPECT_EQ(session_handle_ptr->GetSubmittedContextTokens().size(), 1u);
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       HandleOnSubmitQueryRequest_WhileSubmitPending_IgnoresDuplicateRequest) {
  auto mock_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* session_handle_ptr = mock_handle.get();
  ON_CALL(*session_handle_ptr, search_session_id())
      .WillByDefault(testing::Return("mock_session_id"));

  base::UnguessableToken token1 = base::UnguessableToken::Create();
  session_handle_ptr->GetUploadedContextTokensForTesting().push_back(token1);
  session_handle_ptr->AttachTabPendingUpload(
      token1, SessionID::FromSerializedValue(1), GURL("https://example.com/1"),
      "Tab 1");

  contextual_search::FileInfo file1;
  file1.file_token = token1;
  lens::LensOverlayRequestId req1;
  req1.set_context_id(101);
  file1.request_id = req1;
  file1.upload_status =
      contextual_search::ContextUploadStatus::kUploadSuccessful;
  std::vector<contextual_search::FileInfo> uploaded_files = {file1};
  ON_CALL(*session_handle_ptr, GetUploadedContextFileInfos())
      .WillByDefault(testing::ReturnPointee(&uploaded_files));

  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(task_id, std::move(mock_handle), nullptr);

  testing::NiceMock<MockContextualTasksService> mock_tasks_service;
  base::OnceCallback<void(std::unique_ptr<ContextualTaskContext>)>
      pending_context_callback;
  EXPECT_CALL(mock_tasks_service,
              GetContextForTask(task_id, testing::_, testing::_, testing::_))
      .WillOnce(
          [&pending_context_callback](
              const base::Uuid&, const std::set<ContextualTaskContextSource>&,
              std::unique_ptr<ContextDecorationParams>,
              base::OnceCallback<void(std::unique_ptr<ContextualTaskContext>)>
                  callback) {
            pending_context_callback = std::move(callback);
          });

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  user_data->SetTaskId(task_id);
  user_data->SetContextualTasksServiceForTesting(&mock_tasks_service);
  user_data->OnHandshakeComplete();

  std::vector<lens::ClientToSearchMessage> submit_responses;
  user_data->SetSearchMessageDispatcherForTesting(base::BindLambdaForTesting(
      [&submit_responses](const lens::ClientToSearchMessage& message) {
        if (message.has_on_submit_query_response()) {
          submit_responses.push_back(message);
        }
      }));

  // 1. Start the first submission; `GetContextForTask` holds completion so
  // `submit_pending()` remains true.
  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  user_data->HandleOnSubmitQueryRequest();
  EXPECT_TRUE(user_data->submit_pending());
  ASSERT_TRUE(pending_context_callback);
  EXPECT_TRUE(submit_responses.empty());

  // 2. A duplicate `OnSubmitQueryRequest` arriving while `submit_pending()` is
  // true returns early without posting a premature empty response.
  user_data->HandleOnSubmitQueryRequest();
  EXPECT_TRUE(user_data->submit_pending());
  EXPECT_TRUE(submit_responses.empty());

  // 3. Completing the in-flight contextualization dispatches the single
  // contextualized response.
  std::move(pending_context_callback)
      .Run(std::make_unique<ContextualTaskContext>(ContextualTask(task_id)));
  EXPECT_FALSE(user_data->submit_pending());
  ASSERT_EQ(submit_responses.size(), 1u);
  ASSERT_EQ(
      submit_responses[0].on_submit_query_response().added_contexts_size(), 1);
  EXPECT_EQ(submit_responses[0]
                .on_submit_query_response()
                .added_contexts(0)
                .request_id()
                .context_id(),
            101);

  user_data->SetContextualTasksServiceForTesting(nullptr);
}

TEST_F(
    ContextualTasksWebContentsUserDataTest,
    HandleOnSubmitQueryRequest_BeforeHandshakeComplete_DoesNotQueueEmptyResponse) {
  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);

  std::vector<lens::ClientToSearchMessage> submit_responses;
  user_data->SetSearchMessageDispatcherForTesting(base::BindLambdaForTesting(
      [&submit_responses](const lens::ClientToSearchMessage& message) {
        if (message.has_on_submit_query_response()) {
          submit_responses.push_back(message);
        }
      }));

  // Before `OnHandshakeComplete()` is called, a rejected `OnSubmitQueryRequest`
  // should not queue an empty `OnSubmitQueryResponse` into
  // `pending_search_messages`.
  user_data->HandleOnSubmitQueryRequest();
  EXPECT_TRUE(submit_responses.empty());

  user_data->OnHandshakeComplete();
  EXPECT_TRUE(submit_responses.empty());
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       TabContextSubscriptionUpdatesContextLibraryInputState) {
  ContextualTasksWebContentsUserData::CreateForWebContents(web_contents_);
  auto* user_data =
      ContextualTasksWebContentsUserData::FromWebContents(web_contents_);

  auto mock_handle =
      std::make_unique<contextual_search::MockContextualSearchSessionHandle>();
  auto* session_handle = mock_handle.get();
  auto* helper = ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
      web_contents_);
  helper->SetTaskSession(std::nullopt, std::move(mock_handle),
                         /*input_state_model=*/nullptr);

  std::vector<lens::ClientToSearchMessage> dispatched_messages;
  user_data->SetSearchMessageDispatcherForTesting(base::BindRepeating(
      [](std::vector<lens::ClientToSearchMessage>* messages,
         const lens::ClientToSearchMessage& msg) { messages->push_back(msg); },
      &dispatched_messages));
  user_data->OnHandshakeComplete();
  dispatched_messages.clear();

  // Adding tab context directly to the session handle should notify user_data
  // and dispatch InjectChromeInput(CONTEXT_LIBRARY, true) followed by
  // OnContextLibraryStateChanged(1) and OnContextStateChanged(READY).
  base::UnguessableToken token = base::UnguessableToken::Create();
  session_handle->GetUploadedContextTokensForTesting().push_back(token);
  session_handle->AttachTabPendingUpload(
      token, SessionID::FromSerializedValue(1), GURL("https://example.com"),
      "Example");

  ASSERT_EQ(dispatched_messages.size(), 3u);
  ASSERT_TRUE(dispatched_messages[0].has_inject_chrome_input());
  EXPECT_EQ(dispatched_messages[0].inject_chrome_input().input_type(),
            lens::ClientToSearchMessage::InjectChromeInput::CONTEXT_LIBRARY);
  EXPECT_TRUE(dispatched_messages[0].inject_chrome_input().is_active());
  ASSERT_TRUE(dispatched_messages[1].has_on_context_library_state_changed());
  EXPECT_EQ(
      dispatched_messages[1].on_context_library_state_changed().tab_count(), 1);
  ASSERT_TRUE(dispatched_messages[2].has_on_context_state_changed());
  EXPECT_EQ(
      dispatched_messages[2].on_context_state_changed().context_state(),
      lens::ClientToSearchMessage::OnContextStateChanged::CONTEXT_STATE_READY);
  EXPECT_THAT(dispatched_messages[2].on_context_state_changed().input_types(),
              testing::ElementsAre(omnibox::INPUT_TYPE_BROWSER_TAB));

  // Removing tab context from the session handle should dispatch
  // InjectChromeInput(CONTEXT_LIBRARY, false) followed by
  // OnContextLibraryStateChanged(0).
  dispatched_messages.clear();
  session_handle->RemoveUploadedContextToken(token);

  ASSERT_EQ(dispatched_messages.size(), 3u);
  ASSERT_TRUE(dispatched_messages[0].has_inject_chrome_input());
  EXPECT_EQ(dispatched_messages[0].inject_chrome_input().input_type(),
            lens::ClientToSearchMessage::InjectChromeInput::CONTEXT_LIBRARY);
  EXPECT_FALSE(dispatched_messages[0].inject_chrome_input().is_active());
  ASSERT_TRUE(dispatched_messages[1].has_on_context_library_state_changed());
  EXPECT_EQ(
      dispatched_messages[1].on_context_library_state_changed().tab_count(), 0);
  ASSERT_TRUE(dispatched_messages[2].has_on_context_state_changed());
  EXPECT_EQ(
      dispatched_messages[2].on_context_state_changed().context_state(),
      lens::ClientToSearchMessage::OnContextStateChanged::CONTEXT_STATE_NONE);
  EXPECT_THAT(dispatched_messages[2].on_context_state_changed().input_types(),
              testing::IsEmpty());

  // Replacing the session with a new session that already has attached tab
  // context should immediately update the context library input state via
  // OnSessionChanged().
  dispatched_messages.clear();
  auto mock_handle2 =
      std::make_unique<contextual_search::MockContextualSearchSessionHandle>();
  base::UnguessableToken token2 = base::UnguessableToken::Create();
  mock_handle2->GetUploadedContextTokensForTesting().push_back(token2);
  mock_handle2->AttachTabPendingUpload(
      token2, SessionID::FromSerializedValue(2), GURL("https://example.com/2"),
      "Example 2");
  helper->SetTaskSession(std::nullopt, std::move(mock_handle2),
                         /*input_state_model=*/nullptr);

  ASSERT_EQ(dispatched_messages.size(), 3u);
  ASSERT_TRUE(dispatched_messages[0].has_inject_chrome_input());
  EXPECT_EQ(dispatched_messages[0].inject_chrome_input().input_type(),
            lens::ClientToSearchMessage::InjectChromeInput::CONTEXT_LIBRARY);
  EXPECT_TRUE(dispatched_messages[0].inject_chrome_input().is_active());
  ASSERT_TRUE(dispatched_messages[1].has_on_context_library_state_changed());
  EXPECT_EQ(
      dispatched_messages[1].on_context_library_state_changed().tab_count(), 1);
  ASSERT_TRUE(dispatched_messages[2].has_on_context_state_changed());
  EXPECT_EQ(
      dispatched_messages[2].on_context_state_changed().context_state(),
      lens::ClientToSearchMessage::OnContextStateChanged::CONTEXT_STATE_READY);
  EXPECT_THAT(dispatched_messages[2].on_context_state_changed().input_types(),
              testing::ElementsAre(omnibox::INPUT_TYPE_BROWSER_TAB));

  // Taking the session handle should notify OnSessionChanged(nullptr) and
  // clear the context library input state.
  dispatched_messages.clear();
  auto taken_handle = helper->TakeSessionHandle();
  ASSERT_TRUE(taken_handle);

  ASSERT_EQ(dispatched_messages.size(), 3u);
  ASSERT_TRUE(dispatched_messages[0].has_inject_chrome_input());
  EXPECT_EQ(dispatched_messages[0].inject_chrome_input().input_type(),
            lens::ClientToSearchMessage::InjectChromeInput::CONTEXT_LIBRARY);
  EXPECT_FALSE(dispatched_messages[0].inject_chrome_input().is_active());
  ASSERT_TRUE(dispatched_messages[1].has_on_context_library_state_changed());
  EXPECT_EQ(
      dispatched_messages[1].on_context_library_state_changed().tab_count(), 0);
  ASSERT_TRUE(dispatched_messages[2].has_on_context_state_changed());
  EXPECT_EQ(
      dispatched_messages[2].on_context_state_changed().context_state(),
      lens::ClientToSearchMessage::OnContextStateChanged::CONTEXT_STATE_NONE);
  EXPECT_THAT(dispatched_messages[2].on_context_state_changed().input_types(),
              testing::IsEmpty());
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       HandleThreadContextLibraryUpdateFromAim_FeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kContextualTasksContextLibrary);
  base::HistogramTester histogram_tester;
  InstallFakeUiService(profile_.get());
  content::WebContentsTester::For(web_contents_)
      ->NavigateAndCommit(GURL("https://www.google.com/search?udm=50"));

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);

  lens::SearchToClientMessage::UpdateThreadContextLibrary update;
  auto* ctx = update.add_contexts();
  ctx->set_context_id(1);
  ctx->mutable_webpage()->set_url("https://example.com");

  user_data->HandleThreadContextLibraryUpdateFromAim(update);

  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.ThreadContextLibrary.UpdateOutcome",
      ContextualTasksWebContentsUserData::ThreadContextLibraryUpdateOutcome::
          kFeatureDisabled,
      1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.ThreadContextLibrary.CommittedContextCount", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.ThreadContextLibrary.CommittedTabContextCount", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.ThreadContextLibrary.RestoredTabCount", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.ThreadContextLibrary.TimeFromHandshakeToFirstUpdate", 0);
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       ContextLibraryAndThreadUpdate_BlockedWhenCanShareTabContextFalse) {
  base::test::ScopedFeatureList feature_list{kContextualTasksContextLibrary};
  base::HistogramTester histogram_tester;
  InstallFakeUiService(profile_.get());
  content::WebContentsTester::For(web_contents_)
      ->NavigateAndCommit(GURL("https://www.google.com/search?udm=50"));

  // Disable tab context sharing via pref so `CanShareTabContext(profile_)` is
  // false.
  profile_->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kDisabled));

  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);

  std::vector<lens::ClientToSearchMessage> dispatched_messages;
  user_data->SetSearchMessageDispatcherForTesting(base::BindRepeating(
      [](std::vector<lens::ClientToSearchMessage>* messages,
         const lens::ClientToSearchMessage& msg) { messages->push_back(msg); },
      &dispatched_messages));
  user_data->OnHandshakeComplete();
  dispatched_messages.clear();

  // Attaching a tab to the session handle should neither mount
  // `CONTEXT_LIBRARY` nor emit `OnContextStateChanged` when
  // `CanShareTabContext()` is false.
  base::UnguessableToken token = base::UnguessableToken::Create();
  mock_handle->GetUploadedContextTokensForTesting().push_back(token);
  mock_handle->AttachTabPendingUpload(token, SessionID::FromSerializedValue(1),
                                      GURL("https://example.com"), "Example");
  EXPECT_TRUE(dispatched_messages.empty());

  // `HandleThreadContextLibraryUpdateFromAim()` should return early and record
  // `kFeatureDisabled` without populating restored tabs.
  lens::SearchToClientMessage::UpdateThreadContextLibrary update;
  auto* ctx = update.add_contexts();
  ctx->set_context_id(1);
  ctx->set_has_chrome_tab_data(true);
  ctx->mutable_webpage()->set_url("https://example.com");
  ctx->mutable_webpage()->set_title("Example");

  user_data->HandleThreadContextLibraryUpdateFromAim(update);

  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.ThreadContextLibrary.UpdateOutcome",
      ContextualTasksWebContentsUserData::ThreadContextLibraryUpdateOutcome::
          kFeatureDisabled,
      1);
  EXPECT_TRUE(mock_handle->GetTabContextState().restored.empty());
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       HandshakeResponseWithoutTabsCapability_DisablesTabFeatures) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{kContextualTasksContextLibrary, {}},
       {kContextualTasksTabBasedSuggestions, {}},
       {kContextualTasksContext,
        {{kContextualTasksContextSmartTabSharing.name, "true"},
         {kContextualTasksContextSmartTabSharingRearchitecture.name, "true"}}},
       {kContextualTasksContextSmartTabSharingDefaultOnAvailability, {}}},
      {});
  profile_->GetPrefs()->SetBoolean(kContextualTasksShareOpenTabsEveryThread,
                                   true);
  base::HistogramTester histogram_tester;
  InstallFakeUiService(profile_.get());
  content::WebContentsTester::For(web_contents_)
      ->NavigateAndCommit(GURL("https://www.google.com/search?udm=50"));

  std::vector<contextual_search::FileInfo> uploaded_files;
  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();
  ON_CALL(*mock_handle, search_session_id())
      .WillByDefault(testing::Return("suggest_session_123"));
  ON_CALL(*mock_handle, GetUploadedContextFileInfos())
      .WillByDefault(testing::ReturnPointee(&uploaded_files));
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);
  base::ScopedClosureRunner clear_session(base::BindOnce(
      [](content::WebContents* wc) {
        ContextualSearchWebContentsHelper::GetOrCreateForWebContents(wc)
            ->SetTaskSession(std::nullopt, /*handle=*/nullptr,
                             /*input_state_model=*/nullptr);
      },
      web_contents_.get()));

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);

  ui::UnownedUserDataHost unowned_user_data_host;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_window;
  ON_CALL(mock_browser_window, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(unowned_user_data_host));
  ON_CALL(mock_browser_window, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(testing::Const(mock_browser_window), GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  testing::NiceMock<MockActiveTaskContextProvider>
      mock_active_task_context_provider;
  ui::ScopedUnownedUserData<ActiveTaskContextProvider>
      active_task_context_provider_registration(
          unowned_user_data_host, mock_active_task_context_provider);
  webui::SetBrowserWindowInterface(web_contents_, &mock_browser_window);
  base::ScopedClosureRunner clear_browser_window(base::BindOnce(
      [](content::WebContents* wc) {
        webui::SetBrowserWindowInterface(wc, nullptr);
      },
      web_contents_.get()));

  // Before `HandshakeResponse` disables `TABS`, Smart Tab Sharing is active by
  // default when `CanShareTabContext(profile_)` is true.
  EXPECT_TRUE(user_data->IsSmartTabSharingEnabled());
  EXPECT_TRUE(user_data->IsSmartTabSharingActive());

  std::vector<lens::ClientToSearchMessage> dispatched_messages;
  user_data->SetSearchMessageDispatcherForTesting(base::BindRepeating(
      [](std::vector<lens::ClientToSearchMessage>* messages,
         const lens::ClientToSearchMessage& msg) { messages->push_back(msg); },
      &dispatched_messages));
  base::ScopedClosureRunner reset_dispatcher(base::BindOnce(
      [](ContextualTasksWebContentsUserData* ud) {
        ud->SetSearchMessageDispatcherForTesting(base::NullCallback());
      },
      user_data));

  // Receive a `HandshakeResponse` without `LENS` (simulating a server before
  // the `capabilities` rollout). Tab sharing should remain active as normal.
  lens::SearchToClientMessage handshake_msg;
  auto* resp = handshake_msg.mutable_handshake_response();
  resp->set_auth_user_index(0);
  std::vector<uint8_t> handshake_bytes(handshake_msg.ByteSizeLong());
  handshake_msg.SerializeToArray(handshake_bytes.data(),
                                 handshake_bytes.size());
  EXPECT_TRUE(user_data->OnSearchMessageReceived(handshake_bytes));
  EXPECT_TRUE(user_data->IsSmartTabSharingActive());

  // Stage a ready manual tab while `TABS` is active so context state becomes
  // `CONTEXT_STATE_READY` and suggest inputs populate `added_contexts`.
  base::UnguessableToken ready_token = base::UnguessableToken::Create();
  contextual_search::FileInfo ready_file;
  ready_file.file_token = ready_token;
  lens::LensOverlayRequestId ready_req;
  ready_req.set_context_id(101);
  ready_file.request_id = ready_req;
  ready_file.upload_status =
      contextual_search::ContextUploadStatus::kUploadSuccessful;
  uploaded_files.push_back(ready_file);
  mock_handle->GetUploadedContextTokensForTesting().push_back(ready_token);
  mock_handle->AttachTabPendingUpload(
      ready_token, SessionID::FromSerializedValue(10),
      GURL("https://ready.example.com"), "Ready");

  // Receive a `HandshakeResponse` that advertises `LENS` only (omitting
  // `TABS`).
  dispatched_messages.clear();
  EXPECT_CALL(mock_active_task_context_provider, RefreshContext()).Times(1);
  resp->add_capabilities(lens::SearchToClientMessage::HandshakeResponse::LENS);
  handshake_bytes.resize(handshake_msg.ByteSizeLong());
  handshake_msg.SerializeToArray(handshake_bytes.data(),
                                 handshake_bytes.size());
  EXPECT_TRUE(user_data->OnSearchMessageReceived(handshake_bytes));
  testing::Mock::VerifyAndClearExpectations(&mock_active_task_context_provider);

  // Smart Tab Sharing should now be inactive, `CONTEXT_LIBRARY` must be
  // unmounted, context state must reset to `CONTEXT_STATE_NONE`, and suggest
  // inputs must clear `added_contexts`.
  EXPECT_FALSE(user_data->IsSmartTabSharingActive());
  bool saw_context_library_unmount = false;
  bool saw_context_state_none = false;
  bool saw_suggest_inputs_cleared = false;
  for (const auto& msg : dispatched_messages) {
    if (msg.has_inject_chrome_input() &&
        msg.inject_chrome_input().input_type() ==
            lens::ClientToSearchMessage::InjectChromeInput::CONTEXT_LIBRARY) {
      EXPECT_FALSE(msg.inject_chrome_input().is_active());
      saw_context_library_unmount = true;
    }
    if (msg.has_on_context_state_changed()) {
      EXPECT_EQ(msg.on_context_state_changed().context_state(),
                lens::ClientToSearchMessage::OnContextStateChanged::
                    CONTEXT_STATE_NONE);
      EXPECT_TRUE(msg.on_context_state_changed().input_types().empty());
      saw_context_state_none = true;
    }
    if (msg.has_on_suggest_inputs_changed()) {
      EXPECT_TRUE(msg.on_suggest_inputs_changed().added_contexts().empty());
      saw_suggest_inputs_cleared = true;
    }
  }
  EXPECT_TRUE(saw_context_library_unmount);
  EXPECT_TRUE(saw_context_state_none);
  EXPECT_TRUE(saw_suggest_inputs_cleared);

  // Attaching tab context to the session handle should not mount
  // `CONTEXT_LIBRARY`, emit `OnContextStateChanged`, or emit
  // `OnSuggestInputsChanged` while the page lacks the `TABS` capability.
  dispatched_messages.clear();
  base::UnguessableToken token = base::UnguessableToken::Create();
  contextual_search::FileInfo extra_file;
  extra_file.file_token = token;
  lens::LensOverlayRequestId extra_req;
  extra_req.set_context_id(102);
  extra_file.request_id = extra_req;
  extra_file.upload_status =
      contextual_search::ContextUploadStatus::kUploadSuccessful;
  uploaded_files.push_back(extra_file);
  mock_handle->GetUploadedContextTokensForTesting().push_back(token);
  mock_handle->AttachTabPendingUpload(token, SessionID::FromSerializedValue(1),
                                      GURL("https://example.com"), "Example");
  EXPECT_TRUE(dispatched_messages.empty());

  // `HandleThreadContextLibraryUpdateFromAim()` should also be blocked when the
  // server handshake omitted `TABS`.
  lens::SearchToClientMessage::UpdateThreadContextLibrary update;
  auto* ctx = update.add_contexts();
  ctx->set_context_id(1);
  ctx->set_has_chrome_tab_data(true);
  ctx->mutable_webpage()->set_url("https://example.com");
  ctx->mutable_webpage()->set_title("Example");
  user_data->HandleThreadContextLibraryUpdateFromAim(update);

  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.ThreadContextLibrary.UpdateOutcome",
      ContextualTasksWebContentsUserData::ThreadContextLibraryUpdateOutcome::
          kFeatureDisabled,
      1);
  EXPECT_TRUE(mock_handle->GetTabContextState().restored.empty());

  // If a subsequent `HandshakeResponse` includes `TABS`, Smart Tab Sharing,
  // `CONTEXT_LIBRARY` mounting, and suggest inputs become active again.
  dispatched_messages.clear();
  resp->add_capabilities(lens::SearchToClientMessage::HandshakeResponse::TABS);
  handshake_bytes.resize(handshake_msg.ByteSizeLong());
  handshake_msg.SerializeToArray(handshake_bytes.data(),
                                 handshake_bytes.size());
  EXPECT_TRUE(user_data->OnSearchMessageReceived(handshake_bytes));
  EXPECT_TRUE(user_data->IsSmartTabSharingActive());
  bool saw_context_library_mount = false;
  bool saw_suggest_inputs_restored = false;
  for (const auto& msg : dispatched_messages) {
    if (msg.has_inject_chrome_input() &&
        msg.inject_chrome_input().input_type() ==
            lens::ClientToSearchMessage::InjectChromeInput::CONTEXT_LIBRARY &&
        msg.inject_chrome_input().is_active()) {
      saw_context_library_mount = true;
    }
    if (msg.has_on_suggest_inputs_changed()) {
      EXPECT_EQ(msg.on_suggest_inputs_changed().added_contexts_size(), 2);
      saw_suggest_inputs_restored = true;
    }
  }
  EXPECT_TRUE(saw_context_library_mount);
  EXPECT_TRUE(saw_suggest_inputs_restored);
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       HandleThreadContextLibraryUpdateFromAim_NoSessionHandle) {
  base::test::ScopedFeatureList feature_list{kContextualTasksContextLibrary};
  base::HistogramTester histogram_tester;
  InstallFakeUiService(profile_.get());
  content::WebContentsTester::For(web_contents_)
      ->NavigateAndCommit(GURL("https://www.google.com/search?udm=50"));

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  // Setting a task_id without registering a session in
  // ContextualSearchWebContentsHelper causes GetOrCreateContextualSessionHandle
  // to return nullptr.
  user_data->SetTaskId(base::Uuid::GenerateRandomV4());

  lens::SearchToClientMessage::UpdateThreadContextLibrary update;
  auto* ctx = update.add_contexts();
  ctx->set_context_id(1);
  ctx->mutable_webpage()->set_url("https://example.com");

  user_data->HandleThreadContextLibraryUpdateFromAim(update);

  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.ThreadContextLibrary.UpdateOutcome",
      ContextualTasksWebContentsUserData::ThreadContextLibraryUpdateOutcome::
          kNoSessionHandle,
      1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.ThreadContextLibrary.CommittedContextCount", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.ThreadContextLibrary.RestoredTabCount", 0);
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       HandleThreadContextLibraryUpdateFromAim_EmptyConvertedContext) {
  base::test::ScopedFeatureList feature_list{kContextualTasksContextLibrary};
  base::HistogramTester histogram_tester;
  InstallFakeUiService(profile_.get());
  content::WebContentsTester::For(web_contents_)
      ->NavigateAndCommit(GURL("https://www.google.com/search?udm=50"));

  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);

  lens::SearchToClientMessage::UpdateThreadContextLibrary empty_update;
  user_data->HandleThreadContextLibraryUpdateFromAim(empty_update);

  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.ThreadContextLibrary.UpdateOutcome",
      ContextualTasksWebContentsUserData::ThreadContextLibraryUpdateOutcome::
          kEmptyConvertedContext,
      1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.ThreadContextLibrary.CommittedContextCount", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.ThreadContextLibrary.RestoredTabCount", 0);
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       HandleThreadContextLibraryUpdateFromAim_SuccessWithoutTaskIdAndLatency) {
  base::test::ScopedFeatureList feature_list{kContextualTasksContextLibrary};
  base::HistogramTester histogram_tester;
  InstallFakeUiService(profile_.get());
  content::WebContentsTester::For(web_contents_)
      ->NavigateAndCommit(GURL("https://www.google.com/search?udm=50"));

  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  user_data->OnHandshakeComplete();

  lens::SearchToClientMessage message;
  auto* update = message.mutable_update_thread_context_library();
  auto* tab_ctx = update->add_contexts();
  tab_ctx->set_context_id(101);
  tab_ctx->set_has_chrome_tab_data(true);
  tab_ctx->mutable_webpage()->set_url("https://example.com/tab");
  tab_ctx->mutable_webpage()->set_title("Example Tab");

  auto* pdf_ctx = update->add_contexts();
  pdf_ctx->set_context_id(102);
  pdf_ctx->set_has_chrome_tab_data(false);
  pdf_ctx->mutable_pdf()->set_url("https://example.com/doc.pdf");
  pdf_ctx->mutable_pdf()->set_title("Doc PDF");

  std::vector<uint8_t> bytes(message.ByteSizeLong());
  message.SerializeToArray(bytes.data(), bytes.size());

  // First update after handshake records latency and counts.
  EXPECT_TRUE(user_data->OnSearchMessageReceived(bytes));

  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.ThreadContextLibrary.UpdateOutcome",
      ContextualTasksWebContentsUserData::ThreadContextLibraryUpdateOutcome::
          kSuccessWithoutTaskId,
      1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.ThreadContextLibrary.CommittedContextCount", 2, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.ThreadContextLibrary.CommittedTabContextCount", 1, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.ThreadContextLibrary.RestoredTabCount", 0, 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.ThreadContextLibrary.TimeFromHandshakeToFirstUpdate", 1);

  // A second update on the same page state does not re-record the first-update
  // latency histogram, but still records outcome and counts.
  EXPECT_TRUE(user_data->OnSearchMessageReceived(bytes));
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.ThreadContextLibrary.TimeFromHandshakeToFirstUpdate", 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.ThreadContextLibrary.UpdateOutcome",
      ContextualTasksWebContentsUserData::ThreadContextLibraryUpdateOutcome::
          kSuccessWithoutTaskId,
      2);

  // Receiving OnPageChanged while connected resets the first-update timer so
  // the next thread update records latency again.
  lens::SearchToClientMessage page_changed_msg;
  page_changed_msg.mutable_on_page_changed()->set_is_zero_state(false);
  std::vector<uint8_t> page_changed_bytes(page_changed_msg.ByteSizeLong());
  page_changed_msg.SerializeToArray(page_changed_bytes.data(),
                                    page_changed_bytes.size());
  EXPECT_TRUE(user_data->OnSearchMessageReceived(page_changed_bytes));

  EXPECT_TRUE(user_data->OnSearchMessageReceived(bytes));
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.ThreadContextLibrary.TimeFromHandshakeToFirstUpdate", 2);
}

TEST_F(
    ContextualTasksWebContentsUserDataTest,
    HandleThreadContextLibraryUpdateFromAim_SuccessWithTaskIdAndRestoredTabs) {
  base::test::ScopedFeatureList feature_list{kContextualTasksContextLibrary};
  base::HistogramTester histogram_tester;
  InstallFakeUiService(profile_.get());
  content::WebContentsTester::For(web_contents_)
      ->NavigateAndCommit(GURL("https://www.google.com/search?udm=50"));

  ContextualTasksServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), base::BindRepeating([](content::BrowserContext*) {
        return std::unique_ptr<KeyedService>(
            std::make_unique<testing::NiceMock<MockContextualTasksService>>());
      }));
  auto* mock_tasks_service = static_cast<MockContextualTasksService*>(
      ContextualTasksServiceFactory::GetForProfile(profile_.get()));
  ASSERT_NE(mock_tasks_service, nullptr);

  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();

  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(task_id, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  // Set up a mock BrowserWindowInterface with an open tab matching one of the
  // incoming tab contexts.
  ui::UnownedUserDataHost unowned_user_data_host;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_window;
  ON_CALL(mock_browser_window, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(unowned_user_data_host));
  ON_CALL(mock_browser_window, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(testing::Const(mock_browser_window), GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  testing::NiceMock<MockTabListInterface> mock_tab_list;
  ui::ScopedUnownedUserData<TabListInterface> tab_list_registration(
      unowned_user_data_host, mock_tab_list);

  content::WebContents* open_tab_contents =
      web_contents_factory_->CreateWebContents(profile_.get());
  sessions::SessionTabHelper::CreateForWebContents(open_tab_contents,
                                                   base::NullCallback());
  content::WebContentsTester::For(open_tab_contents)
      ->NavigateAndCommit(GURL("https://example.com/open-tab"));

  tabs::MockTabInterface mock_open_tab;
  ON_CALL(mock_open_tab, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(mock_open_tab, GetContents())
      .WillByDefault(testing::Return(open_tab_contents));
  std::vector<tabs::TabInterface*> all_tabs = {&mock_open_tab};
  ON_CALL(mock_tab_list, GetAllTabs()).WillByDefault(testing::Return(all_tabs));

  webui::SetBrowserWindowInterface(web_contents_, &mock_browser_window);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  user_data->SetTaskId(task_id);

  const SessionID open_tab_session_id =
      sessions::SessionTabHelper::IdForTab(open_tab_contents);
  EXPECT_CALL(*mock_tasks_service,
              SetUrlResourcesFromServer(task_id, testing::_))
      .WillOnce([open_tab_session_id](const base::Uuid&,
                                      std::vector<UrlResource> resources) {
        ASSERT_EQ(resources.size(), 2u);
        EXPECT_EQ(resources[0].tab_id, open_tab_session_id);
        EXPECT_FALSE(resources[1].tab_id.has_value());
      });

  lens::SearchToClientMessage::UpdateThreadContextLibrary update;
  // Tab 1: matches `open_tab_contents`.
  auto* open_tab_ctx = update.add_contexts();
  open_tab_ctx->set_context_id(201);
  open_tab_ctx->set_has_chrome_tab_data(true);
  open_tab_ctx->mutable_webpage()->set_url("https://example.com/open-tab");
  open_tab_ctx->mutable_webpage()->set_title("Open Tab");

  // Tab 2: closed tab (not in `all_tabs`).
  auto* closed_tab_ctx = update.add_contexts();
  closed_tab_ctx->set_context_id(202);
  closed_tab_ctx->set_has_chrome_tab_data(true);
  closed_tab_ctx->mutable_webpage()->set_url("https://example.com/closed-tab");
  closed_tab_ctx->mutable_webpage()->set_title("Closed Tab");

  user_data->HandleThreadContextLibraryUpdateFromAim(update);

  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.ThreadContextLibrary.UpdateOutcome",
      ContextualTasksWebContentsUserData::ThreadContextLibraryUpdateOutcome::
          kSuccessWithTaskId,
      1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.ThreadContextLibrary.CommittedContextCount", 2, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.ThreadContextLibrary.CommittedTabContextCount", 2, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.ThreadContextLibrary.RestoredTabCount", 1, 1);
  EXPECT_EQ(mock_handle->GetTabContextState().restored.size(), 1u);

  // Destroy WebContents (and ContextualTasksWebContentsUserData, which observes
  // `mock_tab_list` and `mock_tasks_service`) before stack-allocated mocks are
  // torn down.
  webui::SetBrowserWindowInterface(web_contents_, nullptr);
  web_contents_ = nullptr;
  web_contents_factory_.reset();
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       HandleThreadContextLibraryUpdateFromAim_FiltersInternalAndInvalidUrls) {
  base::test::ScopedFeatureList feature_list{kContextualTasksContextLibrary};
  base::HistogramTester histogram_tester;
  InstallFakeUiService(profile_.get());
  content::WebContentsTester::For(web_contents_)
      ->NavigateAndCommit(GURL("https://www.google.com/search?udm=50"));

  ui::UnownedUserDataHost unowned_user_data_host;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_window;
  ON_CALL(mock_browser_window, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(unowned_user_data_host));
  ON_CALL(mock_browser_window, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(testing::Const(mock_browser_window), GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  testing::NiceMock<MockTabListInterface> mock_tab_list;
  ui::ScopedUnownedUserData<TabListInterface> tab_list_registration(
      unowned_user_data_host, mock_tab_list);

  const std::vector<GURL> kDisallowedUrls = {
      GURL("chrome://settings"),
      GURL("chrome-untrusted://print"),
      GURL("chrome-extension://abcdefghijklmnopabcdefghijklmnop/page.html"),
      GURL("about:blank"),
  };

  std::vector<std::unique_ptr<tabs::MockTabInterface>> mock_tabs;
  std::vector<tabs::TabInterface*> all_tabs;
  for (const GURL& url : kDisallowedUrls) {
    content::WebContents* tab_contents =
        web_contents_factory_->CreateWebContents(profile_.get());
    sessions::SessionTabHelper::CreateForWebContents(tab_contents,
                                                     base::NullCallback());
    content::WebContentsTester::For(tab_contents)->SetLastCommittedURL(url);

    auto mock_tab = std::make_unique<tabs::MockTabInterface>();
    ON_CALL(*mock_tab, GetProfile())
        .WillByDefault(testing::Return(profile_.get()));
    ON_CALL(*mock_tab, GetContents())
        .WillByDefault(testing::Return(tab_contents));
    all_tabs.push_back(mock_tab.get());
    mock_tabs.push_back(std::move(mock_tab));
  }
  ON_CALL(mock_tab_list, GetAllTabs()).WillByDefault(testing::Return(all_tabs));

  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);
  webui::SetBrowserWindowInterface(web_contents_, &mock_browser_window);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);

  lens::SearchToClientMessage::UpdateThreadContextLibrary update;
  int64_t next_context_id = 301;
  for (const GURL& url : kDisallowedUrls) {
    auto* ctx = update.add_contexts();
    ctx->set_context_id(next_context_id++);
    ctx->set_has_chrome_tab_data(true);
    ctx->mutable_webpage()->set_url(url.spec());
    ctx->mutable_webpage()->set_title("Disallowed Tab");
  }

  user_data->HandleThreadContextLibraryUpdateFromAim(update);

  EXPECT_TRUE(mock_handle->GetTabContextState().restored.empty());
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.ThreadContextLibrary.RestoredTabCount", 0, 1);

  webui::SetBrowserWindowInterface(web_contents_, nullptr);
  web_contents_ = nullptr;
  web_contents_factory_.reset();
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       HandleThreadContextLibraryUpdateFromAim_IgnoresNonAiUrls) {
  base::test::ScopedFeatureList feature_list{kContextualTasksContextLibrary};
  InstallFakeUiService(profile_.get());

  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);

  std::vector<lens::ClientToSearchMessage> dispatched_messages;
  user_data->SetSearchMessageDispatcherForTesting(base::BindRepeating(
      [](std::vector<lens::ClientToSearchMessage>* messages,
         const lens::ClientToSearchMessage& msg) { messages->push_back(msg); },
      &dispatched_messages));

  const std::vector<GURL> kNonAiUrls = {
      GURL("https://www.google.com/search?q=foo"),
      GURL("https://www.google.com/search?udm=26&lns_mode=un"),
      GURL("http://www.google.com/search?udm=50"),
      GURL("https://example.com/"),
  };
  for (const GURL& url : kNonAiUrls) {
    base::HistogramTester histogram_tester;
    content::WebContentsTester::For(web_contents_)->NavigateAndCommit(url);
    dispatched_messages.clear();

    lens::SearchToClientMessage::UpdateThreadContextLibrary update;
    auto* ctx = update.add_contexts();
    ctx->set_context_id(401);
    ctx->set_has_chrome_tab_data(true);
    ctx->mutable_webpage()->set_url("https://example.com/open-tab");
    ctx->mutable_webpage()->set_title("Open Tab");

    user_data->HandleThreadContextLibraryUpdateFromAim(update);

    EXPECT_TRUE(mock_handle->GetTabContextState().restored.empty()) << url;
    EXPECT_TRUE(dispatched_messages.empty()) << url;
    histogram_tester.ExpectTotalCount(
        "ContextualTasks.ThreadContextLibrary.UpdateOutcome", 0);
    histogram_tester.ExpectTotalCount(
        "ContextualTasks.ThreadContextLibrary.TimeFromHandshakeToFirstUpdate",
        0);
  }
  user_data->SetSearchMessageDispatcherForTesting(base::NullCallback());
}

// Verifies that error documents and sandboxed opaque-origin documents on an AI
// Mode URL do not process UpdateThreadContextLibrary messages.
TEST_F(ContextualTasksWebContentsUserDataTest,
       HandleThreadContextLibraryUpdateFromAim_IgnoresErrorAndOpaqueDocuments) {
  base::test::ScopedFeatureList feature_list{kContextualTasksContextLibrary};
  InstallFakeUiService(profile_.get());

  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);

  std::vector<lens::ClientToSearchMessage> dispatched_messages;
  user_data->SetSearchMessageDispatcherForTesting(base::BindRepeating(
      [](std::vector<lens::ClientToSearchMessage>* messages,
         const lens::ClientToSearchMessage& msg) { messages->push_back(msg); },
      &dispatched_messages));

  const GURL ai_url("https://www.google.com/search?udm=50");
  lens::SearchToClientMessage::UpdateThreadContextLibrary update;
  auto* ctx = update.add_contexts();
  ctx->set_context_id(401);
  ctx->set_has_chrome_tab_data(true);
  ctx->mutable_webpage()->set_url("https://example.com/open-tab");
  ctx->mutable_webpage()->set_title("Open Tab");

  // Failed navigation commits an error document while preserving `ai_url`.
  {
    base::HistogramTester histogram_tester;
    content::NavigationSimulator::NavigateAndFailFromBrowser(
        web_contents_, ai_url, net::ERR_FAILED);
    ASSERT_TRUE(web_contents_->GetPrimaryMainFrame()->IsErrorDocument());
    dispatched_messages.clear();

    user_data->HandleThreadContextLibraryUpdateFromAim(update);

    EXPECT_TRUE(mock_handle->GetTabContextState().restored.empty());
    EXPECT_TRUE(dispatched_messages.empty());
    histogram_tester.ExpectTotalCount(
        "ContextualTasks.ThreadContextLibrary.UpdateOutcome", 0);
  }

  // CSP-sandboxed document commits an opaque origin while preserving `ai_url`.
  {
    base::HistogramTester histogram_tester;
    auto sandboxed_nav = content::NavigationSimulator::CreateBrowserInitiated(
        ai_url, web_contents_);
    sandboxed_nav->SetResponseHeaders(net::HttpResponseHeaders::TryToCreate(
        "HTTP/1.1 200 OK\nContent-Security-Policy: sandbox\n\n"));
    sandboxed_nav->Commit();
    ASSERT_FALSE(web_contents_->GetPrimaryMainFrame()->IsErrorDocument());
    ASSERT_TRUE(web_contents_->GetPrimaryMainFrame()
                    ->GetLastCommittedOrigin()
                    .opaque());
    dispatched_messages.clear();

    user_data->HandleThreadContextLibraryUpdateFromAim(update);

    EXPECT_TRUE(mock_handle->GetTabContextState().restored.empty());
    EXPECT_TRUE(dispatched_messages.empty());
    histogram_tester.ExpectTotalCount(
        "ContextualTasks.ThreadContextLibrary.UpdateOutcome", 0);
  }

  user_data->SetSearchMessageDispatcherForTesting(base::NullCallback());
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       SmartTabSharing_DisabledWhenRearchitectureParamFalse) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{kContextualTasksForceEntryPointEligibility, {}},
       {kContextualTasksContext,
        {{kContextualTasksContextSmartTabSharing.name, "true"}}}},
      {});

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  EXPECT_FALSE(user_data->IsSmartTabSharingEnabled());
  EXPECT_FALSE(user_data->IsSmartTabSharingActive());
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       SmartTabSharing_ToggleMountsContextLibraryAndClearsManualTabs) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{kContextualTasksForceEntryPointEligibility, {}},
       {kContextualTasksContext,
        {{kContextualTasksContextSmartTabSharing.name, "true"},
         {kContextualTasksContextSmartTabSharingRearchitecture.name,
          "true"}}}},
      {});

  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();
  ON_CALL(*mock_handle, search_session_id())
      .WillByDefault(testing::Return("sts_session_123"));

  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  user_data->OnHandshakeComplete();

  std::vector<lens::ClientToSearchMessage> sent_messages;
  user_data->SetSearchMessageDispatcherForTesting(base::BindLambdaForTesting(
      [&sent_messages](const lens::ClientToSearchMessage& message) {
        sent_messages.push_back(message);
      }));

  int tab_context_updated_notifications = 0;
  constexpr int kFrameId = 1;
  user_data->RegisterExtensionFrame(&kFrameId);
  user_data->UpdateExtensionFrameBound(
      &kFrameId, /*is_page_bound=*/true, base::DoNothing(),
      base::BindLambdaForTesting([&tab_context_updated_notifications]() {
        ++tab_context_updated_notifications;
      }));

  EXPECT_TRUE(user_data->IsSmartTabSharingEnabled());
  EXPECT_FALSE(user_data->IsSmartTabSharingActive());

  // Attach both a pending delayed manual tab and an uploaded manual tab first.
  mock_handle->AddPendingDelayedTab(SessionID::FromSerializedValue(10),
                                    GURL("https://example.com/manual"),
                                    "Manual Tab");
  base::UnguessableToken uploaded_manual_token =
      base::UnguessableToken::Create();
  mock_handle->GetUploadedContextTokensForTesting().push_back(
      uploaded_manual_token);
  mock_handle->AttachTabPendingUpload(
      uploaded_manual_token, SessionID::FromSerializedValue(20),
      GURL("https://example.com/manual2"), "Manual Tab 2");
  EXPECT_EQ(user_data->GetSelectedTabs().size(), 2u);

  // Toggling Smart Tab Sharing ON should clear manual unsubmitted tabs,
  // mount `CONTEXT_LIBRARY` (`is_active = true`), and notify bound extension
  // frames.
  sent_messages.clear();
  user_data->SetSmartTabSharingActive(true);
  EXPECT_TRUE(user_data->IsSmartTabSharingActive());
  EXPECT_TRUE(user_data->GetSelectedTabs().empty());
  EXPECT_TRUE(mock_handle->GetTabContextState().attached.empty());
  EXPECT_GE(tab_context_updated_notifications, 1);

  // Even after clearing manual tabs, `CONTEXT_LIBRARY` remains active because
  // Smart Tab Sharing is active.
  bool saw_inactive_context_library = false;
  for (const auto& msg : sent_messages) {
    if (msg.has_inject_chrome_input() &&
        msg.inject_chrome_input().input_type() ==
            lens::ClientToSearchMessage::InjectChromeInput::CONTEXT_LIBRARY &&
        !msg.inject_chrome_input().is_active()) {
      saw_inactive_context_library = true;
    }
  }
  EXPECT_FALSE(saw_inactive_context_library);

  // Toggling Smart Tab Sharing OFF with 0 manual tabs should unmount
  // `CONTEXT_LIBRARY` (`is_active = false`) and notify extension frames.
  sent_messages.clear();
  int notifications_before_off = tab_context_updated_notifications;
  user_data->SetSmartTabSharingActive(false);
  EXPECT_FALSE(user_data->IsSmartTabSharingActive());
  EXPECT_GT(tab_context_updated_notifications, notifications_before_off);

  bool saw_unmount = false;
  for (const auto& msg : sent_messages) {
    if (msg.has_inject_chrome_input() &&
        msg.inject_chrome_input().input_type() ==
            lens::ClientToSearchMessage::InjectChromeInput::CONTEXT_LIBRARY &&
        !msg.inject_chrome_input().is_active()) {
      saw_unmount = true;
    }
  }
  EXPECT_TRUE(saw_unmount);

  // Toggling Smart Tab Sharing ON again with 0 manual tabs should mount
  // `CONTEXT_LIBRARY` (`is_active = true`).
  sent_messages.clear();
  user_data->SetSmartTabSharingActive(true);
  bool saw_mount = false;
  for (const auto& msg : sent_messages) {
    if (msg.has_inject_chrome_input() &&
        msg.inject_chrome_input().input_type() ==
            lens::ClientToSearchMessage::InjectChromeInput::CONTEXT_LIBRARY &&
        msg.inject_chrome_input().is_active()) {
      saw_mount = true;
    }
  }
  EXPECT_TRUE(saw_mount);
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       SmartTabSharing_ImplicitTabsExcludedFromGetSelectedTabs) {
  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();

  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);

  // An implicit smart-shared tab has `is_implicit_upload = true` in its
  // `FileInfo`.
  base::UnguessableToken implicit_token = base::UnguessableToken::Create();
  mock_handle->GetUploadedContextTokensForTesting().push_back(implicit_token);
  mock_handle->AttachTabPendingUpload(
      implicit_token, SessionID::FromSerializedValue(10),
      GURL("https://example.com/implicit"), "Implicit Tab");
  contextual_search::FileInfo implicit_file;
  implicit_file.file_token = implicit_token;
  implicit_file.is_implicit_upload = true;

  // An explicit manual tab has `is_implicit_upload = false`.
  base::UnguessableToken manual_token = base::UnguessableToken::Create();
  mock_handle->GetUploadedContextTokensForTesting().push_back(manual_token);
  mock_handle->AttachTabPendingUpload(
      manual_token, SessionID::FromSerializedValue(20),
      GURL("https://example.com/manual"), "Manual Tab");
  contextual_search::FileInfo manual_file;
  manual_file.file_token = manual_token;
  manual_file.is_implicit_upload = false;

  std::vector<contextual_search::FileInfo> uploaded_files = {implicit_file,
                                                             manual_file};
  ON_CALL(*mock_handle, GetUploadedContextFileInfos())
      .WillByDefault(testing::ReturnPointee(&uploaded_files));

  // `GetSelectedTabs()` must only return the manual tab, excluding the
  // implicit smart-shared tab.
  std::vector<contextual_search::TabInfo> selected_tabs =
      user_data->GetSelectedTabs();
  ASSERT_EQ(selected_tabs.size(), 1u);
  EXPECT_EQ(selected_tabs[0].tab_id, SessionID::FromSerializedValue(20));
  EXPECT_EQ(selected_tabs[0].context_token, manual_token);
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       SmartTabSharing_ClearInputPlateStateResetsOverrideToDefault) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{kContextualTasksForceEntryPointEligibility, {}},
       {kContextualTasksContext,
        {{kContextualTasksContextSmartTabSharing.name, "true"},
         {kContextualTasksContextSmartTabSharingRearchitecture.name, "true"}}},
       {kContextualTasksContextSmartTabSharingDefaultOnAvailability, {}}},
      {});
  profile_->GetPrefs()->SetBoolean(kContextualTasksShareOpenTabsEveryThread,
                                   true);

  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();

  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);

  // Default-on when enabled and no per-thread override exists.
  EXPECT_TRUE(user_data->IsSmartTabSharingEnabled());
  EXPECT_TRUE(user_data->IsSmartTabSharingActive());

  // User opts out mid-thread.
  user_data->SetSmartTabSharingActive(false);
  EXPECT_FALSE(user_data->IsSmartTabSharingActive());

  // Starting a new thread (`ClearInputPlateState`) resets the per-thread
  // override back to the default-on state.
  user_data->ClearInputPlateState();
  EXPECT_TRUE(user_data->IsSmartTabSharingActive());
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       ConstDebugAccessorsDoNotMutateOrCreateSession) {
  ContextualTasksWebContentsUserData::CreateForWebContents(web_contents_);
  const auto* const_user_data =
      ContextualTasksWebContentsUserData::FromWebContents(web_contents_);
  ASSERT_NE(const_user_data, nullptr);

  ContextualTasksWebContentsUserData::PageSearchDebugState initial_debug_state =
      const_user_data->GetPageSearchDebugState();
  EXPECT_TRUE(initial_debug_state.connected_document_id.empty());
  EXPECT_FALSE(initial_debug_state.is_handshake_complete);
  EXPECT_EQ(initial_debug_state.pending_search_messages_count, 0u);
  EXPECT_TRUE(const_user_data->extension_frames().empty());
  EXPECT_TRUE(const_user_data->pending_context_uploads().empty());
  EXPECT_TRUE(const_user_data->failed_context_uploads().empty());
  EXPECT_FALSE(const_user_data->submit_pending());
  EXPECT_TRUE(const_user_data->GetSelectedTabsSnapshot().empty());
  EXPECT_EQ(const_user_data->GetExistingContextualSessionHandle(), nullptr);

  auto* mutable_user_data =
      ContextualTasksWebContentsUserData::FromWebContents(web_contents_);
  mutable_user_data->OnDocumentConnected(web_contents_->GetPrimaryMainFrame());
  mutable_user_data->OnHandshakeComplete();
  mutable_user_data->RecordTabIdMapping(tabs::TabHandle(42),
                                        SessionID::FromSerializedValue(99));

  ContextualTasksWebContentsUserData::PageSearchDebugState updated_debug_state =
      const_user_data->GetPageSearchDebugState();
  EXPECT_EQ(updated_debug_state.connected_document_id.empty(),
            !BUILDFLAG(ENABLE_EXTENSIONS_CORE));
  EXPECT_TRUE(updated_debug_state.is_handshake_complete);

  const base::flat_map<tabs::TabHandle, SessionID>& mappings =
      const_user_data->tab_handle_to_session_id();
  ASSERT_EQ(mappings.size(), 1u);
  EXPECT_EQ(mappings.at(tabs::TabHandle(42)),
            SessionID::FromSerializedValue(99));
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       AppendTabContextsToOnSubmitQueryResponse_ExcludesInvalidUploads) {
  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* session_handle_ptr = session_handle.get();
  ON_CALL(*session_handle_ptr, search_session_id())
      .WillByDefault(testing::Return("mock_session_id"));

  auto token1 = base::UnguessableToken::Create();  // superseded
  auto token2 = base::UnguessableToken::Create();  // failed
  auto token3 = base::UnguessableToken::Create();  // expired
  auto token4 = base::UnguessableToken::Create();  // un-uploaded
  auto token5 = base::UnguessableToken::Create();  // valid

  session_handle_ptr->GetUploadedContextTokensForTesting() = {
      token1, token2, token3, token4, token5};

  session_handle_ptr->AttachTabPendingUpload(
      token1, SessionID::FromSerializedValue(1), GURL("https://example.com/1"),
      "Tab 1");
  session_handle_ptr->AttachTabPendingUpload(
      token2, SessionID::FromSerializedValue(2), GURL("https://example.com/2"),
      "Tab 2");
  session_handle_ptr->AttachTabPendingUpload(
      token3, SessionID::FromSerializedValue(3), GURL("https://example.com/3"),
      "Tab 3");
  session_handle_ptr->AttachTabPendingUpload(
      token4, SessionID::FromSerializedValue(4), GURL("https://example.com/4"),
      "Tab 4");
  session_handle_ptr->AttachTabPendingUpload(
      token5, SessionID::FromSerializedValue(5), GURL("https://example.com/5"),
      "Tab 5");

  contextual_search::FileInfo file1;
  file1.file_token = token1;
  lens::LensOverlayRequestId req1;
  req1.set_context_id(101);
  file1.request_id = req1;
  file1.is_superceded = true;
  file1.upload_status =
      contextual_search::ContextUploadStatus::kUploadSuccessful;
  file1.input_data = std::make_unique<lens::ContextualInputData>();
  file1.input_data->upload_type = lens::LensOverlayContextualInputUploadType::
      CONTEXTUAL_INPUT_UPLOAD_TYPE_EXPLICIT;

  contextual_search::FileInfo file2;
  file2.file_token = token2;
  lens::LensOverlayRequestId req2;
  req2.set_context_id(102);
  file2.request_id = req2;
  file2.upload_status = contextual_search::ContextUploadStatus::kUploadFailed;

  contextual_search::FileInfo file3;
  file3.file_token = token3;
  lens::LensOverlayRequestId req3;
  req3.set_context_id(103);
  file3.request_id = req3;
  file3.upload_status = contextual_search::ContextUploadStatus::kUploadExpired;

  contextual_search::FileInfo file4;
  file4.file_token = token4;
  lens::LensOverlayRequestId req4;
  req4.set_context_id(104);
  file4.request_id = req4;
  file4.upload_status = contextual_search::ContextUploadStatus::kNotUploaded;

  contextual_search::FileInfo file5;
  file5.file_token = token5;
  lens::LensOverlayRequestId req5;
  req5.set_context_id(105);
  file5.request_id = req5;
  file5.upload_status =
      contextual_search::ContextUploadStatus::kUploadSuccessful;
  file5.input_data = std::make_unique<lens::ContextualInputData>();
  file5.input_data->upload_type = lens::LensOverlayContextualInputUploadType::
      CONTEXTUAL_INPUT_UPLOAD_TYPE_EXPLICIT;

  std::vector<contextual_search::FileInfo> uploaded_files = {
      file1, file2, file3, file4, file5};
  ON_CALL(*session_handle_ptr, GetUploadedContextFileInfos())
      .WillByDefault(testing::ReturnPointee(&uploaded_files));

  auto* helper = ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
      web_contents_);
  helper->SetTaskSession(std::nullopt, std::move(session_handle), nullptr);

  lens::ClientToSearchMessage response_message;
  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  user_data->AppendTabContextsToOnSubmitQueryResponseForTesting(
      &response_message, session_handle_ptr, std::nullopt);

  ASSERT_TRUE(response_message.has_on_submit_query_response());
  const auto& response = response_message.on_submit_query_response();
  ASSERT_EQ(response.added_contexts_size(), 1);
  EXPECT_EQ(response.added_contexts(0).request_id().context_id(), 105);
}

namespace {

class FakePageContextEligibilityHelper
    : public tabs::PageContextEligibilityHelper {
 public:
  FakePageContextEligibilityHelper(
      tabs::TabInterface& tab,
      optimization_guide::PageContextEligibilityStatus status)
      : tabs::PageContextEligibilityHelper(tab) {
    set_status(status);
  }

  // Mirrors the real helper: `kUnknown` keeps the last known result.
  void set_status(optimization_guide::PageContextEligibilityStatus status) {
    status_ = status;
    if (status != optimization_guide::PageContextEligibilityStatus::kUnknown) {
      last_known_status_ = status;
    }
  }

  optimization_guide::PageContextEligibilityStatus IsPageContextEligible()
      const override {
    return status_;
  }

  optimization_guide::PageContextEligibilityStatus
  GetLastKnownPageContextEligibility() const override {
    return last_known_status_;
  }

 private:
  optimization_guide::PageContextEligibilityStatus status_ =
      optimization_guide::PageContextEligibilityStatus::kUnknown;
  optimization_guide::PageContextEligibilityStatus last_known_status_ =
      optimization_guide::PageContextEligibilityStatus::kUnknown;
};

}  // namespace

TEST_F(ContextualTasksWebContentsUserDataTest,
       UpdateTabPickerVisibility_InjectsAndHidesTabPicker) {
  ui::UnownedUserDataHost unowned_user_data_host;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_window;
  ON_CALL(mock_browser_window, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(unowned_user_data_host));
  ON_CALL(mock_browser_window, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(testing::Const(mock_browser_window), GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  testing::NiceMock<MockTabListInterface> mock_tab_list;
  ui::ScopedUnownedUserData<TabListInterface> tab_list_registration(
      unowned_user_data_host, mock_tab_list);

  webui::SetBrowserWindowInterface(web_contents_, &mock_browser_window);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);

  std::vector<lens::ClientToSearchMessage> tab_picker_messages;
  user_data->SetSearchMessageDispatcherForTesting(base::BindLambdaForTesting(
      [&](const lens::ClientToSearchMessage& message) {
        if (message.has_inject_chrome_input() &&
            message.inject_chrome_input().input_type() ==
                lens::ClientToSearchMessage::InjectChromeInput::TAB_PICKER) {
          tab_picker_messages.push_back(message);
        }
      }));

  // Pre-handshake calls do not queue or dispatch `TAB_PICKER`, and handshake
  // with no eligible tabs does not inject `TAB_PICKER`.
  content::WebContents* other_tab_contents =
      web_contents_factory_->CreateWebContents(profile_.get());
  content::WebContentsTester::For(other_tab_contents)
      ->NavigateAndCommit(GURL("https://example.com/pre-handshake"));
  tabs::MockTabInterface mock_other_tab;
  ON_CALL(mock_other_tab, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(mock_other_tab, GetContents())
      .WillByDefault(testing::Return(other_tab_contents));
  FakePageContextEligibilityHelper eligibility_helper(
      mock_other_tab,
      optimization_guide::PageContextEligibilityStatus::kEligible);
  std::vector<tabs::TabInterface*> all_tabs = {&mock_other_tab};
  ON_CALL(mock_tab_list, GetAllTabs())
      .WillByDefault(testing::ReturnPointee(&all_tabs));
  user_data->UpdateTabPickerVisibility();
  EXPECT_TRUE(tab_picker_messages.empty());

  all_tabs.clear();
  user_data->OnHandshakeComplete();
  EXPECT_TRUE(tab_picker_messages.empty());

  // An ineligible tab (`chrome://newtab`, an AIM search URL, or an AIM
  // zero-state URL) or the host WebContents itself does not inject
  // `TAB_PICKER`.
  content::WebContentsTester::For(other_tab_contents)
      ->NavigateAndCommit(GURL("chrome://newtab"));
  tabs::MockTabInterface mock_self_tab;
  ON_CALL(mock_self_tab, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(mock_self_tab, GetContents())
      .WillByDefault(testing::Return(web_contents_));
  all_tabs = {&mock_other_tab, &mock_self_tab};
  user_data->UpdateTabPickerVisibility();
  EXPECT_TRUE(tab_picker_messages.empty());

  content::WebContentsTester::For(other_tab_contents)
      ->NavigateAndCommit(GURL("https://www.google.com/search?udm=50&q=test"));
  user_data->UpdateTabPickerVisibility();
  EXPECT_TRUE(tab_picker_messages.empty());

  content::WebContentsTester::For(other_tab_contents)
      ->NavigateAndCommit(GURL("https://www.google.com/search?udm=50"));
  user_data->UpdateTabPickerVisibility();
  EXPECT_TRUE(tab_picker_messages.empty());

  // Navigating `other_tab_contents` to an eligible URL injects `TAB_PICKER`
  // (`is_active = true`), and redundant calls are deduplicated.
  content::WebContentsTester::For(other_tab_contents)
      ->NavigateAndCommit(GURL("https://example.com/page"));
  user_data->UpdateTabPickerVisibility();
  ASSERT_EQ(tab_picker_messages.size(), 1u);
  EXPECT_TRUE(tab_picker_messages.back().inject_chrome_input().is_active());

  user_data->UpdateTabPickerVisibility();
  EXPECT_EQ(tab_picker_messages.size(), 1u);

  // When no eligible tabs remain, `UpdateTabPickerVisibility()` sends
  // `INJECT_INPUT` (`is_active = false`) to hide the tab picker.
  all_tabs.clear();
  user_data->UpdateTabPickerVisibility();
  ASSERT_EQ(tab_picker_messages.size(), 2u);
  EXPECT_FALSE(tab_picker_messages.back().inject_chrome_input().is_active());

  user_data->UpdateTabPickerVisibility();
  EXPECT_EQ(tab_picker_messages.size(), 2u);

  // Reconnecting a document resets `tab_picker_is_active` and injects
  // `TAB_PICKER` on handshake when an eligible tab is already open.
  all_tabs = {&mock_other_tab};
  tab_picker_messages.clear();
  user_data->OnDocumentConnected(web_contents_->GetPrimaryMainFrame());
  user_data->OnHandshakeComplete();
  ASSERT_EQ(tab_picker_messages.size(), 1u);
  EXPECT_TRUE(tab_picker_messages.back().inject_chrome_input().is_active());

  webui::SetBrowserWindowInterface(web_contents_, nullptr);
}

TEST_F(
    ContextualTasksWebContentsUserDataTest,
    AppendTabContextsToOnSubmitQueryResponse_PopulatesActiveTabContextTurnMetadata) {
  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();
  ON_CALL(*mock_handle, search_session_id())
      .WillByDefault(testing::Return("test_session"));

  ui::UnownedUserDataHost unowned_user_data_host;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_window;
  ON_CALL(mock_browser_window, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(unowned_user_data_host));
  ON_CALL(mock_browser_window, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(testing::Const(mock_browser_window), GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  testing::NiceMock<MockTabListInterface> mock_tab_list;
  ui::ScopedUnownedUserData<TabListInterface> tab_list_registration(
      unowned_user_data_host, mock_tab_list);

  content::WebContents* active_tab_contents =
      web_contents_factory_->CreateWebContents(profile_.get());
  sessions::SessionTabHelper::CreateForWebContents(active_tab_contents,
                                                   base::NullCallback());
  const SessionID active_tab_id =
      sessions::SessionTabHelper::IdForTab(active_tab_contents);

  content::WebContents* background_tab_contents =
      web_contents_factory_->CreateWebContents(profile_.get());
  sessions::SessionTabHelper::CreateForWebContents(background_tab_contents,
                                                   base::NullCallback());
  const SessionID background_tab_id =
      sessions::SessionTabHelper::IdForTab(background_tab_contents);

  tabs::MockTabInterface mock_active_tab;
  ON_CALL(mock_active_tab, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(mock_active_tab, GetContents())
      .WillByDefault(testing::Return(active_tab_contents));
  ON_CALL(mock_tab_list, GetActiveTab())
      .WillByDefault(testing::Return(&mock_active_tab));

  webui::SetBrowserWindowInterface(web_contents_, &mock_browser_window);

  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);

  base::UnguessableToken active_token = base::UnguessableToken::Create();
  base::UnguessableToken background_token = base::UnguessableToken::Create();
  mock_handle->GetUploadedContextTokensForTesting() = {active_token,
                                                       background_token};
  mock_handle->AttachTabPendingUpload(active_token, active_tab_id,
                                      GURL("https://example.com/active"),
                                      "Active Tab");
  mock_handle->AttachTabPendingUpload(background_token, background_tab_id,
                                      GURL("https://example.com/background"),
                                      "Background Tab");

  contextual_search::FileInfo active_file;
  active_file.file_token = active_token;
  active_file.tab_session_id = active_tab_id;
  active_file.upload_status =
      contextual_search::ContextUploadStatus::kUploadSuccessful;
  lens::LensOverlayRequestId active_req;
  active_req.set_context_id(101);
  active_file.request_id = active_req;

  contextual_search::FileInfo background_file;
  background_file.file_token = background_token;
  background_file.tab_session_id = background_tab_id;
  background_file.upload_status =
      contextual_search::ContextUploadStatus::kUploadSuccessful;
  lens::LensOverlayRequestId background_req;
  background_req.set_context_id(202);
  background_file.request_id = background_req;

  std::vector<contextual_search::FileInfo> uploaded_files = {active_file,
                                                             background_file};
  ON_CALL(*mock_handle, GetUploadedContextFileInfos())
      .WillByDefault(testing::ReturnPointee(&uploaded_files));

  lens::ClientToSearchMessage response_message;
  user_data->AppendTabContextsToOnSubmitQueryResponseForTesting(
      &response_message, mock_handle, std::nullopt);

  const auto& submit_response = response_message.on_submit_query_response();
  EXPECT_EQ(submit_response.added_contexts_size(), 2);
  ASSERT_EQ(submit_response.context_turn_metadata_size(), 1);
  EXPECT_EQ(submit_response.context_turn_metadata(0).context_id(), 101);
  EXPECT_TRUE(
      submit_response.context_turn_metadata(0).tab_metadata().is_active_tab());

  webui::SetBrowserWindowInterface(web_contents_, nullptr);
}

TEST_F(
    ContextualTasksWebContentsUserDataTest,
    AppendTabContextsToOnSubmitQueryResponse_PopulatesActiveTabFromSubmittedContext) {
  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();
  ON_CALL(*mock_handle, search_session_id())
      .WillByDefault(testing::Return("test_session"));

  ui::UnownedUserDataHost unowned_user_data_host;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_window;
  ON_CALL(mock_browser_window, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(unowned_user_data_host));
  ON_CALL(mock_browser_window, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(testing::Const(mock_browser_window), GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  testing::NiceMock<MockTabListInterface> mock_tab_list;
  ui::ScopedUnownedUserData<TabListInterface> tab_list_registration(
      unowned_user_data_host, mock_tab_list);

  content::WebContents* active_tab_contents =
      web_contents_factory_->CreateWebContents(profile_.get());
  sessions::SessionTabHelper::CreateForWebContents(active_tab_contents,
                                                   base::NullCallback());
  const SessionID active_tab_id =
      sessions::SessionTabHelper::IdForTab(active_tab_contents);

  tabs::MockTabInterface mock_active_tab;
  ON_CALL(mock_active_tab, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(mock_active_tab, GetContents())
      .WillByDefault(testing::Return(active_tab_contents));
  ON_CALL(mock_tab_list, GetActiveTab())
      .WillByDefault(testing::Return(&mock_active_tab));

  webui::SetBrowserWindowInterface(web_contents_, &mock_browser_window);

  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);

  lens::LensOverlayRequestId submitted_req;
  submitted_req.set_context_id(303);
  mock_handle->SetPersistedTabs(
      {{active_tab_id, {base::UnguessableToken::Create(), submitted_req}}});

  lens::ClientToSearchMessage response_message;
  user_data->AppendTabContextsToOnSubmitQueryResponseForTesting(
      &response_message, mock_handle, std::nullopt);

  const auto& submit_response = response_message.on_submit_query_response();
  EXPECT_EQ(submit_response.added_contexts_size(), 0);
  ASSERT_EQ(submit_response.context_turn_metadata_size(), 1);
  EXPECT_EQ(submit_response.context_turn_metadata(0).context_id(), 303);
  EXPECT_TRUE(
      submit_response.context_turn_metadata(0).tab_metadata().is_active_tab());

  webui::SetBrowserWindowInterface(web_contents_, nullptr);
}

TEST_F(
    ContextualTasksWebContentsUserDataTest,
    AppendTabContextsToOnSubmitQueryResponse_OmitsContextTurnMetadataWhenActiveTabNotAttached) {
  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();
  ON_CALL(*mock_handle, search_session_id())
      .WillByDefault(testing::Return("test_session"));

  ui::UnownedUserDataHost unowned_user_data_host;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_window;
  ON_CALL(mock_browser_window, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(unowned_user_data_host));
  ON_CALL(mock_browser_window, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(testing::Const(mock_browser_window), GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  testing::NiceMock<MockTabListInterface> mock_tab_list;
  ui::ScopedUnownedUserData<TabListInterface> tab_list_registration(
      unowned_user_data_host, mock_tab_list);

  content::WebContents* active_tab_contents =
      web_contents_factory_->CreateWebContents(profile_.get());
  sessions::SessionTabHelper::CreateForWebContents(active_tab_contents,
                                                   base::NullCallback());

  content::WebContents* background_tab_contents =
      web_contents_factory_->CreateWebContents(profile_.get());
  sessions::SessionTabHelper::CreateForWebContents(background_tab_contents,
                                                   base::NullCallback());
  const SessionID background_tab_id =
      sessions::SessionTabHelper::IdForTab(background_tab_contents);

  tabs::MockTabInterface mock_active_tab;
  ON_CALL(mock_active_tab, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(mock_active_tab, GetContents())
      .WillByDefault(testing::Return(active_tab_contents));
  ON_CALL(mock_tab_list, GetActiveTab())
      .WillByDefault(testing::Return(&mock_active_tab));

  webui::SetBrowserWindowInterface(web_contents_, &mock_browser_window);

  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);

  base::UnguessableToken background_token = base::UnguessableToken::Create();
  mock_handle->GetUploadedContextTokensForTesting() = {background_token};
  mock_handle->AttachTabPendingUpload(background_token, background_tab_id,
                                      GURL("https://example.com/background"),
                                      "Background Tab");

  contextual_search::FileInfo background_file;
  background_file.file_token = background_token;
  background_file.tab_session_id = background_tab_id;
  background_file.upload_status =
      contextual_search::ContextUploadStatus::kUploadSuccessful;
  lens::LensOverlayRequestId background_req;
  background_req.set_context_id(202);
  background_file.request_id = background_req;

  std::vector<contextual_search::FileInfo> uploaded_files = {background_file};
  ON_CALL(*mock_handle, GetUploadedContextFileInfos())
      .WillByDefault(testing::ReturnPointee(&uploaded_files));

  lens::ClientToSearchMessage response_message;
  user_data->AppendTabContextsToOnSubmitQueryResponseForTesting(
      &response_message, mock_handle, std::nullopt);

  const auto& submit_response = response_message.on_submit_query_response();
  EXPECT_EQ(submit_response.added_contexts_size(), 1);
  EXPECT_EQ(submit_response.context_turn_metadata_size(), 0);

  webui::SetBrowserWindowInterface(web_contents_, nullptr);
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       UpdateContextState_PopulatesInputTypesAndDeduplicatesBySerializedBytes) {
  ContextualTasksWebContentsUserData::CreateForWebContents(web_contents_);
  auto* user_data =
      ContextualTasksWebContentsUserData::FromWebContents(web_contents_);
  ASSERT_NE(user_data, nullptr);

  auto mock_handle =
      std::make_unique<contextual_search::MockContextualSearchSessionHandle>();
  auto* session_handle = mock_handle.get();
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(mock_handle),
                       /*input_state_model=*/nullptr);

  std::vector<lens::ClientToSearchMessage::OnContextStateChanged>
      context_state_messages;
  user_data->SetSearchMessageDispatcherForTesting(base::BindLambdaForTesting(
      [&context_state_messages](const lens::ClientToSearchMessage& message) {
        if (message.has_on_context_state_changed()) {
          context_state_messages.push_back(message.on_context_state_changed());
        }
      }));

  // Initial handshake with no attached context should not emit a spurious
  // CONTEXT_STATE_NONE message.
  user_data->OnHandshakeComplete();
  EXPECT_TRUE(context_state_messages.empty());

  // Mounting a Lens region crop emits CONTEXT_STATE_READY with
  // INPUT_TYPE_LENS_IMAGE and `has_explicit_context = true`.
  user_data->OnLensThumbnailCreated("data:image/png;base64,crop_1");
  ASSERT_EQ(context_state_messages.size(), 1u);
  EXPECT_EQ(
      context_state_messages.back().context_state(),
      lens::ClientToSearchMessage::OnContextStateChanged::CONTEXT_STATE_READY);
  EXPECT_THAT(context_state_messages.back().input_types(),
              testing::ElementsAre(omnibox::INPUT_TYPE_LENS_IMAGE));
  EXPECT_TRUE(context_state_messages.back().has_explicit_context());

  // Replacing the Lens crop URI in-place keeps serialized OnContextStateChanged
  // bytes identical, so no duplicate message is emitted.
  context_state_messages.clear();
  user_data->OnLensThumbnailCreated("data:image/png;base64,crop_2");
  EXPECT_TRUE(context_state_messages.empty());

  // Attaching Tab 1 (uploading) emits CONTEXT_STATE_UPLOADING with both the
  // Lens crop and 1 browser tab.
  base::UnguessableToken token1 = base::UnguessableToken::Create();
  user_data->OnTabContextUploadStarted(token1);
  session_handle->GetUploadedContextTokensForTesting().push_back(token1);
  session_handle->AttachTabPendingUpload(
      token1, SessionID::FromSerializedValue(1), GURL("https://example.com/1"),
      "Tab 1");
  ASSERT_EQ(context_state_messages.size(), 1u);
  EXPECT_EQ(context_state_messages.back().context_state(),
            lens::ClientToSearchMessage::OnContextStateChanged::
                CONTEXT_STATE_UPLOADING);
  EXPECT_THAT(context_state_messages.back().input_types(),
              testing::ElementsAre(omnibox::INPUT_TYPE_LENS_IMAGE,
                                   omnibox::INPUT_TYPE_BROWSER_TAB));

  // Attaching Tab 2 (also uploading) while ContextState is already
  // CONTEXT_STATE_UPLOADING changes `input_types`, so serialized-bytes
  // deduplication dispatches an updated message.
  context_state_messages.clear();
  base::UnguessableToken token2 = base::UnguessableToken::Create();
  user_data->OnTabContextUploadStarted(token2);
  session_handle->GetUploadedContextTokensForTesting().push_back(token2);
  session_handle->AttachTabPendingUpload(
      token2, SessionID::FromSerializedValue(2), GURL("https://example.com/2"),
      "Tab 2");
  ASSERT_EQ(context_state_messages.size(), 1u);
  EXPECT_EQ(context_state_messages.back().context_state(),
            lens::ClientToSearchMessage::OnContextStateChanged::
                CONTEXT_STATE_UPLOADING);
  EXPECT_THAT(context_state_messages.back().input_types(),
              testing::ElementsAre(omnibox::INPUT_TYPE_LENS_IMAGE,
                                   omnibox::INPUT_TYPE_BROWSER_TAB,
                                   omnibox::INPUT_TYPE_BROWSER_TAB));

  // Failing Tab 1's upload excludes it from `input_types` and emits an updated
  // message even though Tab 2 keeps ContextState at UPLOADING.
  context_state_messages.clear();
  user_data->OnContextUploadStatusChanged(
      token1, lens::MimeType::kAnnotatedPageContent,
      contextual_search::ContextUploadStatus::kValidationFailed, std::nullopt);
  ASSERT_EQ(context_state_messages.size(), 1u);
  EXPECT_EQ(context_state_messages.back().context_state(),
            lens::ClientToSearchMessage::OnContextStateChanged::
                CONTEXT_STATE_UPLOADING);
  EXPECT_THAT(context_state_messages.back().input_types(),
              testing::ElementsAre(omnibox::INPUT_TYPE_LENS_IMAGE,
                                   omnibox::INPUT_TYPE_BROWSER_TAB));

  // Redundant status notification with identical serialized bytes is
  // deduplicated.
  context_state_messages.clear();
  user_data->OnContextUploadStatusChanged(
      token1, lens::MimeType::kAnnotatedPageContent,
      contextual_search::ContextUploadStatus::kValidationFailed, std::nullopt);
  EXPECT_TRUE(context_state_messages.empty());

  // Completing Tab 2's upload transitions to CONTEXT_STATE_READY while keeping
  // `[LENS_IMAGE, BROWSER_TAB]`.
  user_data->OnContextUploadStatusChanged(
      token2, lens::MimeType::kAnnotatedPageContent,
      contextual_search::ContextUploadStatus::kUploadSuccessful, std::nullopt);
  ASSERT_EQ(context_state_messages.size(), 1u);
  EXPECT_EQ(
      context_state_messages.back().context_state(),
      lens::ClientToSearchMessage::OnContextStateChanged::CONTEXT_STATE_READY);
  EXPECT_THAT(context_state_messages.back().input_types(),
              testing::ElementsAre(omnibox::INPUT_TYPE_LENS_IMAGE,
                                   omnibox::INPUT_TYPE_BROWSER_TAB));

  // Attaching Tab 3 (already ready) while ContextState is already
  // CONTEXT_STATE_READY emits a new message with 2 BROWSER_TAB entries.
  context_state_messages.clear();
  base::UnguessableToken token3 = base::UnguessableToken::Create();
  session_handle->GetUploadedContextTokensForTesting().push_back(token3);
  session_handle->AttachTabPendingUpload(
      token3, SessionID::FromSerializedValue(3), GURL("https://example.com/3"),
      "Tab 3");
  ASSERT_EQ(context_state_messages.size(), 1u);
  EXPECT_EQ(
      context_state_messages.back().context_state(),
      lens::ClientToSearchMessage::OnContextStateChanged::CONTEXT_STATE_READY);
  EXPECT_THAT(context_state_messages.back().input_types(),
              testing::ElementsAre(omnibox::INPUT_TYPE_LENS_IMAGE,
                                   omnibox::INPUT_TYPE_BROWSER_TAB,
                                   omnibox::INPUT_TYPE_BROWSER_TAB));

  // Removing the Lens crop while remaining CONTEXT_STATE_READY drops
  // INPUT_TYPE_LENS_IMAGE and emits an updated message.
  context_state_messages.clear();
  user_data->RemoveLensCrop();
  ASSERT_EQ(context_state_messages.size(), 1u);
  EXPECT_EQ(
      context_state_messages.back().context_state(),
      lens::ClientToSearchMessage::OnContextStateChanged::CONTEXT_STATE_READY);
  EXPECT_THAT(context_state_messages.back().input_types(),
              testing::ElementsAre(omnibox::INPUT_TYPE_BROWSER_TAB,
                                   omnibox::INPUT_TYPE_BROWSER_TAB));

  // Reconnecting the document resets serialized deduplication state so
  // OnHandshakeComplete() re-sends the active context state.
  context_state_messages.clear();
  user_data->OnDocumentConnected(web_contents_->GetPrimaryMainFrame());
  user_data->OnHandshakeComplete();
  ASSERT_EQ(context_state_messages.size(), 1u);
  EXPECT_EQ(
      context_state_messages.back().context_state(),
      lens::ClientToSearchMessage::OnContextStateChanged::CONTEXT_STATE_READY);
  EXPECT_THAT(context_state_messages.back().input_types(),
              testing::ElementsAre(omnibox::INPUT_TYPE_BROWSER_TAB,
                                   omnibox::INPUT_TYPE_BROWSER_TAB));

  // Removing `token1` (already failed) does not change the serialized message,
  // whereas removing `token2` and `token3` emits 2 messages (`[BROWSER_TAB]`
  // followed by `CONTEXT_STATE_NONE` with empty `input_types`).
  context_state_messages.clear();
  session_handle->RemoveUploadedContextToken(token1);
  session_handle->RemoveUploadedContextToken(token2);
  session_handle->RemoveUploadedContextToken(token3);
  ASSERT_EQ(context_state_messages.size(), 2u);
  EXPECT_EQ(
      context_state_messages[0].context_state(),
      lens::ClientToSearchMessage::OnContextStateChanged::CONTEXT_STATE_READY);
  EXPECT_THAT(context_state_messages[0].input_types(),
              testing::ElementsAre(omnibox::INPUT_TYPE_BROWSER_TAB));
  EXPECT_TRUE(context_state_messages[0].has_explicit_context());
  EXPECT_EQ(
      context_state_messages[1].context_state(),
      lens::ClientToSearchMessage::OnContextStateChanged::CONTEXT_STATE_NONE);
  EXPECT_THAT(context_state_messages[1].input_types(), testing::IsEmpty());
  EXPECT_TRUE(context_state_messages[1].has_has_explicit_context());
  EXPECT_FALSE(context_state_messages[1].has_explicit_context());
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       HandleOnSubmitQueryRequest_WaitsForInFlightManualTabUpload) {
  std::vector<contextual_search::FileInfo> uploaded_files;
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_context_controller;
  ON_CALL(mock_context_controller, GetFileInfo(testing::_))
      .WillByDefault([&uploaded_files](const base::UnguessableToken& id)
                         -> const contextual_search::FileInfo* {
        for (const auto& info : uploaded_files) {
          if (info.file_token == id) {
            return &info;
          }
        }
        return nullptr;
      });
  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();
  ON_CALL(*mock_handle, search_session_id())
      .WillByDefault(testing::Return("manual_upload_session"));
  ON_CALL(*mock_handle, GetController())
      .WillByDefault(testing::Return(&mock_context_controller));
  ON_CALL(*mock_handle, GetUploadedContextFileInfos())
      .WillByDefault(testing::ReturnPointee(&uploaded_files));

  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  user_data->OnHandshakeComplete();

  std::vector<lens::ClientToSearchMessage> sent_messages;
  user_data->SetSearchMessageDispatcherForTesting(base::BindLambdaForTesting(
      [&sent_messages](const lens::ClientToSearchMessage& message) {
        sent_messages.push_back(message);
      }));

  // 1. Attach a manual tab whose upload is still in flight.
  base::UnguessableToken token = base::UnguessableToken::Create();
  user_data->OnTabContextUploadStarted(token);
  mock_handle->GetUploadedContextTokensForTesting().push_back(token);
  mock_handle->AttachTabPendingUpload(token, SessionID::FromSerializedValue(10),
                                      GURL("https://example.com/1"), "Tab 1");

  // 2. Submit a query while the manual tab upload is still in flight.
  sent_messages.clear();

  lens::SearchToClientMessage submit_msg;
  submit_msg.mutable_on_submit_query_request()->set_query_text("summarize tab");
  std::vector<uint8_t> submit_bytes(submit_msg.ByteSizeLong());
  submit_msg.SerializeToArray(submit_bytes.data(), submit_bytes.size());

  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  EXPECT_TRUE(user_data->OnSearchMessageReceived(submit_bytes));
  EXPECT_TRUE(sent_messages.empty());
  EXPECT_TRUE(mock_handle->previous_turns().empty());

  // Non-terminal upload status updates (`kProcessing`, `kUploadStarted`) and a
  // duplicate submit request while deferred must not prematurely send
  // `OnSubmitQueryResponse`.
  user_data->OnContextUploadStatusChanged(
      token, lens::MimeType::kHtml,
      contextual_search::ContextUploadStatus::kProcessing, std::nullopt);
  user_data->OnContextUploadStatusChanged(
      token, lens::MimeType::kHtml,
      contextual_search::ContextUploadStatus::kUploadStarted, std::nullopt);
  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  user_data->HandleOnSubmitQueryRequest("duplicate submit");
  EXPECT_TRUE(sent_messages.empty());
  EXPECT_TRUE(mock_handle->previous_turns().empty());

  // 3. When the manual tab upload finishes with `kUploadSuccessful`, the
  // deferred `OnSubmitQueryResponse` is sent with the uploaded tab's
  // `AddedContext` and the original query text is recorded in the thread turn.
  contextual_search::FileInfo file_info;
  file_info.file_token = token;
  file_info.tab_session_id = SessionID::FromSerializedValue(10);
  lens::LensOverlayRequestId req_id;
  req_id.set_context_id(101);
  file_info.request_id = req_id;
  file_info.upload_status =
      contextual_search::ContextUploadStatus::kUploadSuccessful;
  file_info.input_data = std::make_unique<lens::ContextualInputData>();
  file_info.input_data->upload_type =
      lens::LensOverlayContextualInputUploadType::
          CONTEXTUAL_INPUT_UPLOAD_TYPE_EXPLICIT;
  uploaded_files.push_back(std::move(file_info));

  user_data->OnContextUploadStatusChanged(
      token, lens::MimeType::kHtml,
      contextual_search::ContextUploadStatus::kUploadSuccessful, std::nullopt);

  ASSERT_EQ(mock_handle->previous_turns().size(), 1u);
  EXPECT_EQ(mock_handle->previous_turns()[0].query, "summarize tab");

  ASSERT_GE(sent_messages.size(), 2u);
  ASSERT_TRUE(sent_messages[0].has_on_submit_query_response());
  const auto& submit_response = sent_messages[0].on_submit_query_response();
  ASSERT_EQ(submit_response.added_contexts_size(), 1);
  EXPECT_EQ(submit_response.added_contexts(0).search_session_id(),
            "manual_upload_session");
  EXPECT_EQ(submit_response.added_contexts(0).request_id().context_id(), 101);
  EXPECT_EQ(submit_response.added_contexts(0).contextual_input_upload_type(),
            lens::LensOverlayContextualInputUploadType::
                CONTEXTUAL_INPUT_UPLOAD_TYPE_EXPLICIT);

  ASSERT_TRUE(sent_messages[1].has_on_context_state_changed());
  EXPECT_EQ(
      sent_messages[1].on_context_state_changed().context_state(),
      lens::ClientToSearchMessage::OnContextStateChanged::CONTEXT_STATE_NONE);

  user_data->SetSearchMessageDispatcherForTesting(base::NullCallback());
  ON_CALL(*mock_handle, GetController())
      .WillByDefault(testing::Return(nullptr));
  ON_CALL(*mock_handle, GetUploadedContextFileInfos())
      .WillByDefault(
          testing::Return(std::vector<contextual_search::FileInfo>{}));
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       HandleOnSubmitQueryRequest_WaitsForAllMultipleInFlightManualTabUploads) {
  std::vector<contextual_search::FileInfo> uploaded_files;
  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();
  ON_CALL(*mock_handle, search_session_id())
      .WillByDefault(testing::Return("multi_manual_session"));
  ON_CALL(*mock_handle, GetUploadedContextFileInfos())
      .WillByDefault(testing::ReturnPointee(&uploaded_files));

  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  user_data->OnHandshakeComplete();

  std::vector<lens::ClientToSearchMessage> submit_responses;
  user_data->SetSearchMessageDispatcherForTesting(base::BindLambdaForTesting(
      [&submit_responses](const lens::ClientToSearchMessage& message) {
        if (message.has_on_submit_query_response()) {
          submit_responses.push_back(message);
        }
      }));

  base::UnguessableToken token1 = base::UnguessableToken::Create();
  base::UnguessableToken token2 = base::UnguessableToken::Create();
  user_data->OnTabContextUploadStarted(token1);
  mock_handle->GetUploadedContextTokensForTesting().push_back(token1);
  mock_handle->AttachTabPendingUpload(token1,
                                      SessionID::FromSerializedValue(10),
                                      GURL("https://example.com/1"), "Tab 1");
  user_data->OnTabContextUploadStarted(token2);
  mock_handle->GetUploadedContextTokensForTesting().push_back(token2);
  mock_handle->AttachTabPendingUpload(token2,
                                      SessionID::FromSerializedValue(20),
                                      GURL("https://example.com/2"), "Tab 2");

  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  user_data->HandleOnSubmitQueryRequest("compare tabs");
  EXPECT_TRUE(submit_responses.empty());

  // Tab 1 finishes uploading first; Tab 2 is still in flight, so submission
  // remains deferred.
  contextual_search::FileInfo file1;
  file1.file_token = token1;
  lens::LensOverlayRequestId req1;
  req1.set_context_id(101);
  file1.request_id = req1;
  file1.upload_status =
      contextual_search::ContextUploadStatus::kUploadSuccessful;
  uploaded_files.push_back(file1);

  user_data->OnContextUploadStatusChanged(
      token1, lens::MimeType::kHtml,
      contextual_search::ContextUploadStatus::kUploadSuccessful, std::nullopt);
  EXPECT_TRUE(submit_responses.empty());

  // Tab 2 finishes uploading -> `OnSubmitQueryResponse` is sent with both tabs.
  contextual_search::FileInfo file2;
  file2.file_token = token2;
  lens::LensOverlayRequestId req2;
  req2.set_context_id(202);
  file2.request_id = req2;
  file2.upload_status =
      contextual_search::ContextUploadStatus::kUploadSuccessful;
  uploaded_files.push_back(file2);

  user_data->OnContextUploadStatusChanged(
      token2, lens::MimeType::kHtml,
      contextual_search::ContextUploadStatus::kUploadSuccessful, std::nullopt);

  ASSERT_EQ(submit_responses.size(), 1u);
  const auto& resp = submit_responses[0].on_submit_query_response();
  ASSERT_EQ(resp.added_contexts_size(), 2);
  EXPECT_EQ(resp.added_contexts(0).request_id().context_id(), 101);
  EXPECT_EQ(resp.added_contexts(1).request_id().context_id(), 202);

  user_data->SetSearchMessageDispatcherForTesting(base::NullCallback());
  ON_CALL(*mock_handle, GetUploadedContextFileInfos())
      .WillByDefault(
          testing::Return(std::vector<contextual_search::FileInfo>{}));
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       HandleOnSubmitQueryRequest_UnblocksOnTerminalUploadFailureStatuses) {
  std::vector<contextual_search::FileInfo> uploaded_files;
  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();
  ON_CALL(*mock_handle, search_session_id())
      .WillByDefault(testing::Return("failure_session"));
  ON_CALL(*mock_handle, GetUploadedContextFileInfos())
      .WillByDefault(testing::ReturnPointee(&uploaded_files));

  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  user_data->OnHandshakeComplete();

  std::vector<lens::ClientToSearchMessage> submit_responses;
  user_data->SetSearchMessageDispatcherForTesting(base::BindLambdaForTesting(
      [&submit_responses](const lens::ClientToSearchMessage& message) {
        if (message.has_on_submit_query_response()) {
          submit_responses.push_back(message);
        }
      }));

  const contextual_search::ContextUploadStatus kFailureStatuses[] = {
      contextual_search::ContextUploadStatus::kUploadFailed,
      contextual_search::ContextUploadStatus::kValidationFailed,
      contextual_search::ContextUploadStatus::kUploadExpired,
      contextual_search::ContextUploadStatus::kUploadReplaced,
  };

  for (auto failure_status : kFailureStatuses) {
    submit_responses.clear();

    base::UnguessableToken ready_token = base::UnguessableToken::Create();
    base::UnguessableToken failing_token = base::UnguessableToken::Create();

    contextual_search::FileInfo ready_file;
    ready_file.file_token = ready_token;
    lens::LensOverlayRequestId ready_req;
    ready_req.set_context_id(101);
    ready_file.request_id = ready_req;
    ready_file.upload_status =
        contextual_search::ContextUploadStatus::kUploadSuccessful;
    uploaded_files = {ready_file};

    mock_handle->GetUploadedContextTokensForTesting() = {ready_token,
                                                         failing_token};
    mock_handle->AttachTabPendingUpload(
        ready_token, SessionID::FromSerializedValue(10),
        GURL("https://example.com/ready"), "Ready Tab");
    user_data->OnTabContextUploadStarted(failing_token);
    mock_handle->AttachTabPendingUpload(
        failing_token, SessionID::FromSerializedValue(20),
        GURL("https://example.com/failing"), "Failing Tab");

    content::WebContentsTester::For(web_contents_)
        ->TestDidReceiveMouseDownEvent();
    user_data->HandleOnSubmitQueryRequest("query with failing tab");
    EXPECT_TRUE(submit_responses.empty());

    // Terminal failure unblocks the pending query and sends the ready tab.
    user_data->OnContextUploadStatusChanged(
        failing_token, lens::MimeType::kHtml, failure_status,
        contextual_search::ContextUploadErrorType::kServerError);

    ASSERT_EQ(submit_responses.size(), 1u);
    const auto& resp = submit_responses[0].on_submit_query_response();
    ASSERT_EQ(resp.added_contexts_size(), 1);
    EXPECT_EQ(resp.added_contexts(0).request_id().context_id(), 101);
  }

  user_data->SetSearchMessageDispatcherForTesting(base::NullCallback());
  ON_CALL(*mock_handle, GetUploadedContextFileInfos())
      .WillByDefault(
          testing::Return(std::vector<contextual_search::FileInfo>{}));
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       HandleOnSubmitQueryRequest_UnblocksWhenInFlightManualTabRemoved) {
  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();

  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  user_data->OnHandshakeComplete();

  std::vector<lens::ClientToSearchMessage> submit_responses;
  user_data->SetSearchMessageDispatcherForTesting(base::BindLambdaForTesting(
      [&submit_responses](const lens::ClientToSearchMessage& message) {
        if (message.has_on_submit_query_response()) {
          submit_responses.push_back(message);
        }
      }));

  // Case 1: Deleting the in-flight tab via `DeleteContext` unblocks submit.
  base::UnguessableToken token1 = base::UnguessableToken::Create();
  user_data->OnTabContextUploadStarted(token1);
  mock_handle->GetUploadedContextTokensForTesting().push_back(token1);
  mock_handle->AttachTabPendingUpload(token1,
                                      SessionID::FromSerializedValue(10),
                                      GURL("https://example.com/1"), "Tab 1");

  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  user_data->HandleOnSubmitQueryRequest("delete context query");
  EXPECT_TRUE(submit_responses.empty());

  user_data->DeleteContext(token1);
  ASSERT_EQ(submit_responses.size(), 1u);
  EXPECT_EQ(
      submit_responses[0].on_submit_query_response().added_contexts_size(), 0);

  // Case 2: Removing the token via `OnTabContextRemoved` unblocks submit.
  submit_responses.clear();
  base::UnguessableToken token2 = base::UnguessableToken::Create();
  user_data->OnTabContextUploadStarted(token2);
  mock_handle->GetUploadedContextTokensForTesting().push_back(token2);
  mock_handle->AttachTabPendingUpload(token2,
                                      SessionID::FromSerializedValue(20),
                                      GURL("https://example.com/2"), "Tab 2");

  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  user_data->HandleOnSubmitQueryRequest("remove token query");
  EXPECT_TRUE(submit_responses.empty());

  user_data->OnTabContextRemoved(token2);
  ASSERT_EQ(submit_responses.size(), 1u);

  // Case 3: Removing the uploaded token on `session_handle` unblocks submit via
  // `UpdateContextLibraryInputState()`.
  submit_responses.clear();
  base::UnguessableToken token3 = base::UnguessableToken::Create();
  user_data->OnTabContextUploadStarted(token3);
  mock_handle->GetUploadedContextTokensForTesting().push_back(token3);
  mock_handle->AttachTabPendingUpload(token3,
                                      SessionID::FromSerializedValue(30),
                                      GURL("https://example.com/3"), "Tab 3");

  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  user_data->HandleOnSubmitQueryRequest("session remove token query");
  EXPECT_TRUE(submit_responses.empty());

  mock_handle->RemoveUploadedContextToken(token3);
  ASSERT_EQ(submit_responses.size(), 1u);

  user_data->SetSearchMessageDispatcherForTesting(base::NullCallback());
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       HandleOnSubmitQueryRequest_ClearInputPlateStateCancelsDeferredSubmit) {
  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();

  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  user_data->OnHandshakeComplete();

  std::vector<lens::ClientToSearchMessage> submit_responses;
  user_data->SetSearchMessageDispatcherForTesting(base::BindLambdaForTesting(
      [&submit_responses](const lens::ClientToSearchMessage& message) {
        if (message.has_on_submit_query_response()) {
          submit_responses.push_back(message);
        }
      }));

  base::UnguessableToken token = base::UnguessableToken::Create();
  user_data->OnTabContextUploadStarted(token);
  mock_handle->GetUploadedContextTokensForTesting().push_back(token);
  mock_handle->AttachTabPendingUpload(token, SessionID::FromSerializedValue(10),
                                      GURL("https://example.com/1"), "Tab 1");

  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  user_data->HandleOnSubmitQueryRequest("stale query");
  EXPECT_TRUE(submit_responses.empty());

  // Clearing input plate state (e.g. on page/thread change) cancels the
  // deferred submit without sending `OnSubmitQueryResponse`.
  user_data->ClearInputPlateState();
  EXPECT_TRUE(submit_responses.empty());
  EXPECT_TRUE(mock_handle->previous_turns().empty());

  // A late upload completion for the cleared tab must not trigger the cancelled
  // submit.
  user_data->OnContextUploadStatusChanged(
      token, lens::MimeType::kHtml,
      contextual_search::ContextUploadStatus::kUploadSuccessful, std::nullopt);
  EXPECT_TRUE(submit_responses.empty());

  // A subsequent fresh submission on the new thread succeeds immediately.
  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  user_data->HandleOnSubmitQueryRequest("fresh query");
  ASSERT_EQ(submit_responses.size(), 1u);
  ASSERT_EQ(mock_handle->previous_turns().size(), 1u);
  EXPECT_EQ(mock_handle->previous_turns()[0].query, "fresh query");

  user_data->SetSearchMessageDispatcherForTesting(base::NullCallback());
}

namespace {

class StubTabContextualizationController
    : public lens::TabContextualizationController {
 public:
  using CallbackHandler =
      base::RepeatingCallback<void(GetPageContextCallback callback)>;

  StubTabContextualizationController(tabs::TabInterface* tab,
                                     CallbackHandler handler)
      : lens::TabContextualizationController(tab),
        handler_(std::move(handler)) {}
  ~StubTabContextualizationController() override = default;

  void GetPageContext(GetPageContextCallback callback) override {
    ++get_page_context_calls_;
    handler_.Run(std::move(callback));
  }

  int get_page_context_calls() const { return get_page_context_calls_; }

 private:
  CallbackHandler handler_;
  int get_page_context_calls_ = 0;
};

}  // namespace

TEST_F(
    ContextualTasksWebContentsUserDataTest,
    HandleOnSubmitQueryRequest_ActiveTabRecontextualizationSkipStillWaitsForManualUpload) {
  ui::UnownedUserDataHost unowned_user_data_host;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_window;
  ON_CALL(mock_browser_window, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(unowned_user_data_host));
  ON_CALL(mock_browser_window, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(testing::Const(mock_browser_window), GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  testing::NiceMock<MockTabListInterface> mock_tab_list;
  ui::ScopedUnownedUserData<TabListInterface> tab_list_registration(
      unowned_user_data_host, mock_tab_list);
  webui::SetBrowserWindowInterface(web_contents_, &mock_browser_window);

  content::WebContents* active_contents =
      web_contents_factory_->CreateWebContents(profile_.get());
  sessions::SessionTabHelper::CreateForWebContents(active_contents,
                                                   base::NullCallback());
  const GURL active_url("https://example.com/active");
  content::WebContentsTester::For(active_contents)
      ->NavigateAndCommit(active_url);
  const SessionID active_session_id =
      sessions::SessionTabHelper::IdForTab(active_contents);

  tabs::MockTabInterface mock_active_tab;
  ON_CALL(mock_active_tab, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(mock_active_tab, GetContents())
      .WillByDefault(testing::Return(active_contents));
  ON_CALL(mock_active_tab, GetBrowserWindowInterface())
      .WillByDefault(testing::Return(&mock_browser_window));
  std::vector<tabs::TabInterface*> all_tabs = {&mock_active_tab};
  ON_CALL(mock_tab_list, GetActiveTab())
      .WillByDefault(testing::Return(&mock_active_tab));
  ON_CALL(mock_tab_list, GetAllTabs())
      .WillByDefault(testing::ReturnPointee(&all_tabs));

  StubTabContextualizationController tab_controller(
      &mock_active_tab,
      base::BindLambdaForTesting(
          [&](lens::TabContextualizationController::GetPageContextCallback
                  callback) {
            auto data = std::make_unique<lens::ContextualInputData>();
            data->tab_session_id = active_session_id;
            data->page_url = active_url;
            data->page_title = "Active Tab";
            data->is_page_context_eligible = true;
            data->viewport_screenshot_bytes = {1, 2, 3};
            std::move(callback).Run(std::move(data));
          }));

  const base::UnguessableToken manual_token = base::UnguessableToken::Create();
  lens::LensOverlayRequestId req_id;
  req_id.set_context_id(101);

  contextual_search::FileInfo in_flight_file;
  in_flight_file.file_token = manual_token;
  in_flight_file.tab_session_id = active_session_id;
  in_flight_file.tab_url = active_url;
  in_flight_file.tab_title = "Active Tab";
  in_flight_file.request_id = req_id;
  in_flight_file.upload_status =
      contextual_search::ContextUploadStatus::kUploadStarted;
  in_flight_file.input_data = std::make_unique<lens::ContextualInputData>();
  in_flight_file.input_data->tab_session_id = active_session_id;
  in_flight_file.input_data->page_url = active_url;
  in_flight_file.input_data->page_title = "Active Tab";
  in_flight_file.input_data->viewport_screenshot_bytes = {1, 2, 3};
  in_flight_file.input_data->upload_type =
      lens::LensOverlayContextualInputUploadType::
          CONTEXTUAL_INPUT_UPLOAD_TYPE_EXPLICIT;

  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_context_controller;
  ON_CALL(mock_context_controller, GetFileInfoList())
      .WillByDefault([&in_flight_file]() {
        return std::vector<raw_ptr<const contextual_search::FileInfo>>{
            &in_flight_file};
      });
  ON_CALL(mock_context_controller, GetFileInfo(manual_token))
      .WillByDefault(testing::Return(&in_flight_file));

  std::vector<contextual_search::FileInfo> uploaded_files;
  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();
  ON_CALL(*mock_handle, search_session_id())
      .WillByDefault(testing::Return("active_tab_manual_session"));
  ON_CALL(*mock_handle, GetController())
      .WillByDefault(testing::Return(&mock_context_controller));
  ON_CALL(*mock_handle, GetUploadedContextFileInfos())
      .WillByDefault(testing::ReturnPointee(&uploaded_files));
  // Recontextualization sees unchanged content and must not start a new upload.
  EXPECT_CALL(*mock_handle,
              StartTabContextUploadFlow(testing::_, testing::_, testing::_))
      .Times(0);

  const base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(task_id, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  testing::NiceMock<MockContextualTasksService> mock_tasks_service;
  ON_CALL(mock_tasks_service,
          GetContextForTask(task_id, testing::_, testing::_, testing::_))
      .WillByDefault(
          [task_id, active_url, active_session_id](
              const base::Uuid&, const std::set<ContextualTaskContextSource>&,
              std::unique_ptr<ContextDecorationParams>,
              base::OnceCallback<void(std::unique_ptr<ContextualTaskContext>)>
                  callback) {
            ContextualTask task(task_id);
            UrlResource resource(active_url, ResourceType::kWebpage);
            resource.tab_id = active_session_id;
            task.AddUrlResource(resource);
            std::move(callback).Run(
                std::make_unique<ContextualTaskContext>(task));
          });

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  user_data->SetTaskId(task_id);
  user_data->SetContextualTasksServiceForTesting(&mock_tasks_service);
  user_data->RecordTabIdMapping(mock_active_tab.GetHandle(), active_session_id);
  user_data->OnHandshakeComplete();

  std::vector<lens::ClientToSearchMessage> submit_responses;
  user_data->SetSearchMessageDispatcherForTesting(base::BindLambdaForTesting(
      [&submit_responses](const lens::ClientToSearchMessage& message) {
        if (message.has_on_submit_query_response()) {
          submit_responses.push_back(message);
        }
      }));

  // Manually attach the active tab while its network upload is still in flight.
  user_data->OnTabContextUploadStarted(manual_token);
  mock_handle->GetUploadedContextTokensForTesting().push_back(manual_token);
  mock_handle->AttachTabPendingUpload(manual_token, active_session_id,
                                      active_url, "Active Tab");

  // Submit while the manual upload is still in `kUploadStarted`.
  // `QueryContextualizer` recontextualizes the active tab, sees unchanged
  // content, and skips starting a new upload, but submission must remain
  // deferred until `manual_token` finishes uploading.
  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  user_data->HandleOnSubmitQueryRequest("summarize active tab");
  EXPECT_EQ(tab_controller.get_page_context_calls(), 1);
  EXPECT_TRUE(user_data->submit_pending());
  EXPECT_TRUE(submit_responses.empty());

  // Completing the in-flight manual upload sends `OnSubmitQueryResponse` with
  // the manual tab's context.
  in_flight_file.upload_status =
      contextual_search::ContextUploadStatus::kUploadSuccessful;
  contextual_search::FileInfo completed_file;
  completed_file.file_token = manual_token;
  completed_file.request_id = req_id;
  completed_file.upload_status =
      contextual_search::ContextUploadStatus::kUploadSuccessful;
  completed_file.input_data = std::make_unique<lens::ContextualInputData>();
  completed_file.input_data->upload_type =
      lens::LensOverlayContextualInputUploadType::
          CONTEXTUAL_INPUT_UPLOAD_TYPE_EXPLICIT;
  uploaded_files.push_back(std::move(completed_file));

  user_data->OnContextUploadStatusChanged(
      manual_token, lens::MimeType::kHtml,
      contextual_search::ContextUploadStatus::kUploadSuccessful, std::nullopt);
  EXPECT_FALSE(user_data->submit_pending());
  ASSERT_EQ(submit_responses.size(), 1u);
  const auto& resp = submit_responses[0].on_submit_query_response();
  ASSERT_EQ(resp.added_contexts_size(), 1);
  EXPECT_EQ(resp.added_contexts(0).request_id().context_id(), 101);

  user_data->SetContextualTasksServiceForTesting(nullptr);
  user_data->SetSearchMessageDispatcherForTesting(base::NullCallback());
  ON_CALL(*mock_handle, GetController())
      .WillByDefault(testing::Return(nullptr));
  ON_CALL(*mock_handle, GetUploadedContextFileInfos())
      .WillByDefault(
          testing::Return(std::vector<contextual_search::FileInfo>{}));
  webui::SetBrowserWindowInterface(web_contents_, nullptr);
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ContextualTasksWebContentsUserDataTest,
       HandleOnSubmitQueryRequest_DelegateDropsIncognitoAndCrossProfileTabs) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{kContextualTasksForceEntryPointEligibility, {}},
       {kContextualTasksContext,
        {{kContextualTasksContextSmartTabSharing.name, "true"},
         {kContextualTasksContextSmartTabSharingRearchitecture.name, "true"}}},
       {kContextualTasksContextSmartTabSharingDefaultOnAvailability, {}}},
      {});
  profile_->GetPrefs()->SetBoolean(kContextualTasksShareOpenTabsEveryThread,
                                   true);

  class LocalMockContextService : public ContextualTasksContextService {
   public:
    explicit LocalMockContextService(Profile* p)
        : ContextualTasksContextService(p) {}
    MOCK_METHOD(void,
                GetRelevantTabsForConversationThread,
                (const TabSelectionOptions&,
                 const ConversationThread&,
                 const std::vector<GURL>&,
                 base::OnceCallback<
                     void(std::vector<base::WeakPtr<content::WebContents>>)>),
                (override));
  };

  raw_ptr<LocalMockContextService> mock_context_service =
      static_cast<LocalMockContextService*>(
          ContextualTasksContextServiceFactory::GetInstance()
              ->SetTestingFactoryAndUse(
                  profile_.get(),
                  base::BindRepeating([](content::BrowserContext* context)
                                          -> std::unique_ptr<KeyedService> {
                    return std::make_unique<
                        testing::NiceMock<LocalMockContextService>>(
                        Profile::FromBrowserContext(context));
                  })));

  ui::UnownedUserDataHost unowned_user_data_host;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_window;
  base::WeakPtrFactory<BrowserWindowInterface> window_weak_factory(
      &mock_browser_window);
  ON_CALL(mock_browser_window, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(unowned_user_data_host));
  ON_CALL(mock_browser_window, GetWeakPtr())
      .WillByDefault(testing::Return(window_weak_factory.GetWeakPtr()));
  ON_CALL(mock_browser_window, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(testing::Const(mock_browser_window), GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  webui::SetBrowserWindowInterface(web_contents_, &mock_browser_window);

  struct ScopedCandidateTab {
    ScopedCandidateTab(Profile* owner, const GURL& url)
        : contents(content::WebContentsTester::CreateTestWebContents(owner,
                                                                     nullptr)),
          ctrl(&tab,
               base::BindLambdaForTesting(
                   [url, this](lens::TabContextualizationController::
                                   GetPageContextCallback cb) {
                     auto data = std::make_unique<lens::ContextualInputData>();
                     data->page_url = url;
                     data->tab_session_id =
                         sessions::SessionTabHelper::IdForTab(contents.get());
                     data->is_page_context_eligible = true;
                     std::move(cb).Run(std::move(data));
                   })) {
      sessions::SessionTabHelper::CreateForWebContents(contents.get(),
                                                       base::NullCallback());
      content::WebContentsTester::For(contents.get())->NavigateAndCommit(url);
      tabs::TabLookupFromWebContents::CreateForWebContents(contents.get(),
                                                           &tab);
      ON_CALL(tab, GetProfile()).WillByDefault(testing::Return(owner));
      ON_CALL(tab, GetContents())
          .WillByDefault(testing::Return(contents.get()));
    }

    tabs::MockTabInterface tab;
    std::unique_ptr<content::WebContents> contents;
    StubTabContextualizationController ctrl;
  };

  const GURL kSameUrl("https://same.example.com");
  ScopedCandidateTab same_tab(profile_.get(), kSameUrl);
  Profile* incognito =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ScopedCandidateTab incognito_tab(incognito,
                                   GURL("https://incognito.example.com"));
  TestingProfile other_profile;
  ScopedCandidateTab other_tab(&other_profile,
                               GURL("https://other.example.com"));

  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_context_controller;
  base::WeakPtrFactory<contextual_search::ContextualSearchContextController>
      controller_weak_factory(&mock_context_controller);
  std::vector<contextual_search::ContextualSearchContextController::
                  ContextUploadStatusObserver*>
      upload_observers;
  ON_CALL(mock_context_controller, AsWeakPtr()).WillByDefault([&]() {
    return controller_weak_factory.GetWeakPtr();
  });
  ON_CALL(mock_context_controller, AddObserver(testing::_))
      .WillByDefault([&](contextual_search::ContextualSearchContextController::
                             ContextUploadStatusObserver* observer) {
        upload_observers.push_back(observer);
      });
  ON_CALL(mock_context_controller, RemoveObserver(testing::_))
      .WillByDefault([&](contextual_search::ContextualSearchContextController::
                             ContextUploadStatusObserver* observer) {
        std::erase(upload_observers, observer);
      });
  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();
  ON_CALL(*mock_handle, search_session_id())
      .WillByDefault(testing::Return("sts_profile_gate_session"));
  ON_CALL(*mock_handle, GetController())
      .WillByDefault(testing::Return(&mock_context_controller));
  const base::UnguessableToken upload_token = base::UnguessableToken::Create();
  ON_CALL(*mock_handle, CreateContextToken())
      .WillByDefault(testing::Return(upload_token));

  std::vector<GURL> uploaded_urls;
  EXPECT_CALL(*mock_handle,
              StartTabContextUploadFlow(testing::_, testing::_, testing::_))
      .WillOnce([&](const base::UnguessableToken&,
                    std::unique_ptr<lens::ContextualInputData> input_data,
                    std::optional<lens::ImageEncodingOptions>) {
        ASSERT_NE(input_data, nullptr);
        if (input_data->page_url.has_value()) {
          uploaded_urls.push_back(*input_data->page_url);
        }
      });

  const base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(task_id, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  testing::NiceMock<MockContextualTasksService> mock_tasks_service;
  ON_CALL(mock_tasks_service,
          GetContextForTask(task_id, testing::_, testing::_, testing::_))
      .WillByDefault(
          [task_id](
              const base::Uuid&, const std::set<ContextualTaskContextSource>&,
              std::unique_ptr<ContextDecorationParams>,
              base::OnceCallback<void(std::unique_ptr<ContextualTaskContext>)>
                  cb) {
            std::move(cb).Run(std::make_unique<ContextualTaskContext>(
                ContextualTask(task_id)));
          });

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  ASSERT_NE(mock_context_service, nullptr);
  user_data->SetTaskId(task_id);
  user_data->SetContextualTasksServiceForTesting(&mock_tasks_service);
  user_data->SetSmartTabSharingActive(true);
  user_data->OnHandshakeComplete();

  EXPECT_CALL(*mock_context_service,
              GetRelevantTabsForConversationThread(testing::_, testing::_,
                                                   testing::_, testing::_))
      .WillOnce([&](const TabSelectionOptions&, const ConversationThread&,
                    const std::vector<GURL>&,
                    base::OnceCallback<void(
                        std::vector<base::WeakPtr<content::WebContents>>)> cb) {
        std::move(cb).Run({same_tab.contents->GetWeakPtr(),
                           incognito_tab.contents->GetWeakPtr(),
                           other_tab.contents->GetWeakPtr()});
      });

  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  user_data->HandleOnSubmitQueryRequest("compare tabs");

  EXPECT_EQ(same_tab.ctrl.get_page_context_calls(), 1);
  EXPECT_EQ(incognito_tab.ctrl.get_page_context_calls(), 0);
  EXPECT_EQ(other_tab.ctrl.get_page_context_calls(), 0);
  EXPECT_THAT(uploaded_urls, testing::ElementsAre(kSameUrl));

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

  mock_context_service = nullptr;
  user_data->SetContextualTasksServiceForTesting(nullptr);
  ON_CALL(*mock_handle, GetController())
      .WillByDefault(testing::Return(nullptr));
  webui::SetBrowserWindowInterface(web_contents_, nullptr);
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       CaptureAndUploadTabContext_NullPageContextUnblocksSubmit) {
  content::WebContents* tab_contents =
      web_contents_factory_->CreateWebContents(profile_.get());
  sessions::SessionTabHelper::CreateForWebContents(tab_contents,
                                                   base::NullCallback());
  const GURL tab_url("https://example.com/null-context");
  content::WebContentsTester::For(tab_contents)->NavigateAndCommit(tab_url);
  const SessionID session_id =
      sessions::SessionTabHelper::IdForTab(tab_contents);

  tabs::MockTabInterface mock_tab;
  ON_CALL(mock_tab, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(mock_tab, GetContents()).WillByDefault(testing::Return(tab_contents));

  bool hold_callback = false;
  lens::TabContextualizationController::GetPageContextCallback held_callback;
  StubTabContextualizationController tab_controller(
      &mock_tab,
      base::BindLambdaForTesting(
          [&](lens::TabContextualizationController::GetPageContextCallback
                  callback) {
            if (hold_callback) {
              held_callback = std::move(callback);
            } else {
              std::move(callback).Run(nullptr);
            }
          }));

  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();
  ON_CALL(*mock_handle, CreateContextToken()).WillByDefault([mock_handle]() {
    auto token = base::UnguessableToken::Create();
    mock_handle->GetUploadedContextTokensForTesting().push_back(token);
    return token;
  });

  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  user_data->OnHandshakeComplete();

  std::vector<lens::ClientToSearchMessage> submit_responses;
  user_data->SetSearchMessageDispatcherForTesting(base::BindLambdaForTesting(
      [&submit_responses](const lens::ClientToSearchMessage& message) {
        if (message.has_on_submit_query_response()) {
          submit_responses.push_back(message);
        }
      }));

  // Synchronous null `GetPageContext` result does not leave a pending upload
  // token blocking submission.
  auto sync_result = CaptureAndUploadTabContext(
      mock_tab.GetHandle(), profile_.get(), mock_handle, base::DoNothing(),
      /*browser_window_interface=*/nullptr, user_data);
  ASSERT_TRUE(sync_result.has_value());
  user_data->RecordTabIdMapping(mock_tab.GetHandle(), session_id);
  mock_handle->AttachTabPendingUpload(*sync_result, session_id, tab_url,
                                      "Null Context Tab");

  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  user_data->HandleOnSubmitQueryRequest("sync null query");
  ASSERT_EQ(submit_responses.size(), 1u);

  // Asynchronous null `GetPageContext` result holds submission while in flight
  // and unblocks submission as soon as `GetPageContext` finishes null.
  submit_responses.clear();
  hold_callback = true;

  auto async_result = CaptureAndUploadTabContext(
      mock_tab.GetHandle(), profile_.get(), mock_handle, base::DoNothing(),
      /*browser_window_interface=*/nullptr, user_data);
  ASSERT_TRUE(async_result.has_value());
  ASSERT_TRUE(held_callback);
  mock_handle->AttachTabPendingUpload(*async_result, session_id, tab_url,
                                      "Null Context Tab");

  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  user_data->HandleOnSubmitQueryRequest("async null query");
  EXPECT_TRUE(submit_responses.empty());

  std::move(held_callback).Run(nullptr);
  ASSERT_EQ(submit_responses.size(), 1u);

  user_data->SetSearchMessageDispatcherForTesting(base::NullCallback());
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(ContextualTasksWebContentsUserDataTest,
       HandleOnSubmitQueryRequest_RecordsSubmitMetricsAndPanelInteraction) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  ui::UnownedUserDataHost unowned_user_data_host;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_window;
  ON_CALL(mock_browser_window, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(unowned_user_data_host));
  ON_CALL(mock_browser_window, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(testing::Const(mock_browser_window), GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  testing::NiceMock<MockContextualTasksPanelController> mock_panel_controller(
      &mock_browser_window);
  ON_CALL(mock_panel_controller, IsPanelOpenForContextualTask())
      .WillByDefault(testing::Return(true));
  ON_CALL(mock_panel_controller, GetActiveWebContents())
      .WillByDefault(testing::Return(web_contents_));
  webui::SetBrowserWindowInterface(web_contents_, &mock_browser_window);

  auto metrics_recorder =
      std::make_unique<contextual_search::ContextualSearchMetricsRecorder>(
          contextual_search::ContextualSearchSource::kOmnibox);
  metrics_recorder->NotifySessionStateChanged(
      contextual_search::SessionState::kSessionStarted);

  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();
  ON_CALL(*mock_handle, GetMetricsRecorder())
      .WillByDefault(testing::Return(metrics_recorder.get()));

  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle), nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  user_data->OnHandshakeComplete();
  user_data->SetSearchMessageDispatcherForTesting(base::DoNothing());

  EXPECT_CALL(mock_panel_controller, OnAiInteraction()).Times(1);
  EXPECT_CALL(mock_panel_controller, OnQuerySubmitted()).Times(1);

  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  user_data->HandleOnSubmitQueryRequest("hello world");

  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualTasks.Composebox.UserAction.QuerySubmitted"),
            1);
  EXPECT_EQ(metrics_recorder->source(),
            contextual_search::ContextualSearchSource::kContextualTasks);
  histogram_tester.ExpectUniqueSample(
      "ContextualSearch.Query.TextLength.ContextualTasks", 11, 1);

  ON_CALL(*mock_handle, GetMetricsRecorder())
      .WillByDefault(testing::Return(nullptr));
  metrics_recorder.reset();
  histogram_tester.ExpectTotalCount(
      "ContextualSearch.Session.Duration.Abandoned.ContextualTasks", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualSearch.Session.Duration.QuerySubmitted.ContextualTasks", 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualSearch.Session.QueryCount.ContextualTasks", 1, 1);

  user_data->SetSearchMessageDispatcherForTesting(base::NullCallback());
  webui::SetBrowserWindowInterface(web_contents_, nullptr);
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       HandleOnSubmitQueryRequest_FullTabRecordsPageContextIneligibleMetric) {
  ui::UnownedUserDataHost unowned_user_data_host;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_window;
  ON_CALL(mock_browser_window, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(mock_browser_window, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(unowned_user_data_host));

  tabs::MockTabInterface mock_aim_tab;
  ON_CALL(mock_aim_tab, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(mock_aim_tab, GetContents())
      .WillByDefault(testing::Return(web_contents_.get()));
  ON_CALL(mock_aim_tab, GetBrowserWindowInterface())
      .WillByDefault(testing::Return(&mock_browser_window));
  tabs::TabLookupFromWebContents::CreateForWebContents(web_contents_,
                                                       &mock_aim_tab);
  base::ScopedClosureRunner cleanup_tab_lookup(base::BindOnce(
      [](content::WebContents* wc) {
        wc->RemoveUserData(tabs::TabLookupFromWebContents::UserDataKey());
      },
      base::Unretained(web_contents_)));

  content::WebContents* protected_contents =
      web_contents_factory_->CreateWebContents(profile_.get());
  sessions::SessionTabHelper::CreateForWebContents(protected_contents,
                                                   base::NullCallback());
  const GURL protected_url("https://protected.example.com/doc");
  content::WebContentsTester::For(protected_contents)
      ->NavigateAndCommit(protected_url);
  const SessionID protected_session_id =
      sessions::SessionTabHelper::IdForTab(protected_contents);

  tabs::MockTabInterface mock_protected_tab;
  ON_CALL(mock_protected_tab, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(mock_protected_tab, GetContents())
      .WillByDefault(testing::Return(protected_contents));
  ON_CALL(mock_protected_tab, GetBrowserWindowInterface())
      .WillByDefault(testing::Return(&mock_browser_window));

  testing::NiceMock<MockTabListInterface> mock_tab_list;
  ui::ScopedUnownedUserData<TabListInterface> tab_list_registration(
      unowned_user_data_host, mock_tab_list);
  std::vector<tabs::TabInterface*> all_tabs = {&mock_aim_tab,
                                               &mock_protected_tab};
  ON_CALL(mock_tab_list, GetActiveTab())
      .WillByDefault(testing::Return(&mock_aim_tab));
  ON_CALL(mock_tab_list, GetAllTabs())
      .WillByDefault(testing::ReturnPointee(&all_tabs));

  StubTabContextualizationController tab_controller(
      &mock_protected_tab,
      base::BindLambdaForTesting(
          [&](lens::TabContextualizationController::GetPageContextCallback
                  callback) {
            auto data = std::make_unique<lens::ContextualInputData>();
            data->tab_session_id = protected_session_id;
            data->page_url = protected_url;
            data->page_title = "Protected Tab";
            data->is_page_context_eligible = false;
            std::move(callback).Run(std::move(data));
          }));

  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();

  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  user_data->OnHandshakeComplete();
  user_data->RecordTabIdMapping(mock_protected_tab.GetHandle(),
                                protected_session_id);

  std::vector<lens::ClientToSearchMessage> submit_responses;
  user_data->SetSearchMessageDispatcherForTesting(base::BindLambdaForTesting(
      [&submit_responses](const lens::ClientToSearchMessage& message) {
        if (message.has_on_submit_query_response()) {
          submit_responses.push_back(message);
        }
      }));
  base::ScopedClosureRunner cleanup_dispatcher(base::BindOnce(
      [](ContextualTasksWebContentsUserData* ud) {
        ud->SetSearchMessageDispatcherForTesting(base::NullCallback());
      },
      base::Unretained(user_data)));

  // Simulate manually attaching a CSE-protected tab whose initial upload failed
  // page context validation.
  const base::UnguessableToken failed_manual_token =
      base::UnguessableToken::Create();
  user_data->OnTabContextUploadStarted(failed_manual_token);
  mock_handle->GetUploadedContextTokensForTesting().push_back(
      failed_manual_token);
  mock_handle->AttachTabPendingUpload(failed_manual_token, protected_session_id,
                                      protected_url, "Protected Tab");
  user_data->OnContextUploadStatusChanged(
      failed_manual_token, lens::MimeType::kHtml,
      contextual_search::ContextUploadStatus::kValidationFailed, std::nullopt);

  base::HistogramTester histogram_tester;
  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  user_data->HandleOnSubmitQueryRequest("summarize protected tab");

  EXPECT_EQ(tab_controller.get_page_context_calls(), 1);
  EXPECT_FALSE(user_data->submit_pending());
  ASSERT_EQ(submit_responses.size(), 1u);
  EXPECT_EQ(
      submit_responses[0].on_submit_query_response().added_contexts_size(), 0);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.PageContextIneligible.Tab", true, 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.PageContextIneligible.Panel", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualSearch.ErrorPageShown.ContextualTasks", 0);

  // Verify an unhosted WebContents (neither in a panel nor attached to a
  // TabInterface) emits neither Tab nor Panel metrics.
  content::WebContents* unhosted_contents =
      web_contents_factory_->CreateWebContents(profile_.get());
  auto unhosted_session = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* unhosted_handle = unhosted_session.get();
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
      unhosted_contents)
      ->SetTaskSession(std::nullopt, std::move(unhosted_session),
                       /*input_state_model=*/nullptr);
  auto* unhosted_user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          unhosted_contents);
  ASSERT_NE(unhosted_user_data, nullptr);
  unhosted_user_data->OnHandshakeComplete();
  unhosted_user_data->RecordTabIdMapping(mock_protected_tab.GetHandle(),
                                         protected_session_id);
  submit_responses.clear();
  unhosted_user_data->SetSearchMessageDispatcherForTesting(
      base::BindLambdaForTesting(
          [&submit_responses](const lens::ClientToSearchMessage& message) {
            if (message.has_on_submit_query_response()) {
              submit_responses.push_back(message);
            }
          }));
  base::ScopedClosureRunner cleanup_unhosted_dispatcher(base::BindOnce(
      [](ContextualTasksWebContentsUserData* ud) {
        ud->SetSearchMessageDispatcherForTesting(base::NullCallback());
      },
      base::Unretained(unhosted_user_data)));

  unhosted_handle->AddPendingDelayedTab(protected_session_id, protected_url,
                                        "Protected Tab");
  content::WebContentsTester::For(unhosted_contents)
      ->TestDidReceiveMouseDownEvent();
  unhosted_user_data->HandleOnSubmitQueryRequest("summarize unhosted");

  EXPECT_EQ(tab_controller.get_page_context_calls(), 2);
  ASSERT_EQ(submit_responses.size(), 1u);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.PageContextIneligible.Tab", true, 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.PageContextIneligible.Panel", 0);
  histogram_tester.ExpectTotalCount(
      "ContextualSearch.ErrorPageShown.ContextualTasks", 0);
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       ImplicitLensOverlayTabUpload_DoesNotEmitUploadingOrReadyContextState) {
  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);

  std::vector<lens::ClientToSearchMessage> context_state_messages;
  user_data->SetSearchMessageDispatcherForTesting(base::BindLambdaForTesting(
      [&context_state_messages](const lens::ClientToSearchMessage& message) {
        if (message.has_on_context_state_changed()) {
          context_state_messages.push_back(message);
        }
      }));
  base::ScopedClosureRunner reset_dispatcher(base::BindOnce(
      [](ContextualTasksWebContentsUserData* ud) {
        ud->SetSearchMessageDispatcherForTesting(base::NullCallback());
      },
      user_data));
  user_data->OnHandshakeComplete();
  context_state_messages.clear();

  contextual_search::ContextualSearchContextController::
      ContextUploadStatusObserver* registered_observer = nullptr;
  std::optional<contextual_search::FileInfo> stored_file_info;
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_context_controller;
  base::WeakPtrFactory<contextual_search::ContextualSearchContextController>
      controller_weak_factory(&mock_context_controller);
  ON_CALL(mock_context_controller, AsWeakPtr())
      .WillByDefault([&controller_weak_factory]() {
        return controller_weak_factory.GetWeakPtr();
      });
  EXPECT_CALL(mock_context_controller, AddObserver(testing::_))
      .WillOnce(testing::SaveArg<0>(&registered_observer));

  ON_CALL(mock_context_controller, GetFileInfo(testing::_))
      .WillByDefault([&stored_file_info](const base::UnguessableToken& token)
                         -> const contextual_search::FileInfo* {
        if (stored_file_info && stored_file_info->file_token == token) {
          return &*stored_file_info;
        }
        return nullptr;
      });
  ON_CALL(mock_context_controller,
          StartFileUploadFlow(testing::_, testing::_, testing::_))
      .WillByDefault([&](const base::UnguessableToken& file_token,
                         std::unique_ptr<lens::ContextualInputData> input_data,
                         std::optional<lens::ImageEncodingOptions>) {
        contextual_search::FileInfo info;
        info.file_token = file_token;
        info.is_implicit_upload = input_data->is_implicit_upload;
        info.upload_status =
            contextual_search::ContextUploadStatus::kProcessing;
        info.input_data = std::move(input_data);
        stored_file_info = std::move(info);
        if (registered_observer) {
          registered_observer->OnContextUploadStatusChanged(
              file_token, lens::MimeType::kAnnotatedPageContent,
              contextual_search::ContextUploadStatus::kProcessing,
              std::nullopt);
        }
      });

  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();
  ON_CALL(*mock_handle, GetController())
      .WillByDefault(testing::Return(&mock_context_controller));
  ON_CALL(*mock_handle, GetUploadedContextFileInfos())
      .WillByDefault([&stored_file_info]() {
        std::vector<contextual_search::FileInfo> infos;
        if (stored_file_info) {
          contextual_search::FileInfo copy;
          copy.file_token = stored_file_info->file_token;
          copy.is_implicit_upload = stored_file_info->is_implicit_upload;
          copy.upload_status = stored_file_info->upload_status;
          infos.push_back(std::move(copy));
        }
        return infos;
      });
  ON_CALL(*mock_handle,
          StartTabContextUploadFlow(testing::_, testing::_, testing::_))
      .WillByDefault(
          [mock_handle](
              const base::UnguessableToken& file_token,
              std::unique_ptr<lens::ContextualInputData> contextual_input_data,
              std::optional<lens::ImageEncodingOptions> image_options) {
            mock_handle
                ->ContextualSearchSessionHandle::StartTabContextUploadFlow(
                    file_token, std::move(contextual_input_data),
                    image_options);
          });

  // Attaching the session via `SetTaskSession` (`OnSessionChanged`) subscribes
  // `user_data` to `mock_context_controller`.
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);
  base::ScopedClosureRunner clear_session(base::BindOnce(
      [](content::WebContents* wc) {
        ContextualSearchWebContentsHelper::GetOrCreateForWebContents(wc)
            ->SetTaskSession(std::nullopt, /*handle=*/nullptr,
                             /*input_state_model=*/nullptr);
      },
      web_contents_.get()));
  EXPECT_EQ(registered_observer, user_data);
  context_state_messages.clear();

  // Opening/reopening the Lens Overlay starts an implicit tab context upload.
  // Neither `StartTabContextUploadFlow` nor `kUploadSuccessful` may emit
  // `CONTEXT_STATE_UPLOADING` or `CONTEXT_STATE_READY`.
  const base::UnguessableToken overlay_token = base::UnguessableToken::Create();
  mock_handle->GetUploadedContextTokensForTesting().push_back(overlay_token);
  auto input_data = std::make_unique<lens::ContextualInputData>();
  input_data->tab_session_id = SessionID::FromSerializedValue(42);
  input_data->page_url = GURL("https://www.wikipedia.org/");
  input_data->page_title = "Wikipedia";
  input_data->is_implicit_upload = true;
  mock_handle->StartTabContextUploadFlow(overlay_token, std::move(input_data),
                                         std::nullopt);
  EXPECT_TRUE(context_state_messages.empty());

  ASSERT_TRUE(stored_file_info.has_value());
  stored_file_info->upload_status =
      contextual_search::ContextUploadStatus::kUploadSuccessful;
  ASSERT_NE(registered_observer, nullptr);
  registered_observer->OnContextUploadStatusChanged(
      overlay_token, lens::MimeType::kAnnotatedPageContent,
      contextual_search::ContextUploadStatus::kUploadSuccessful, std::nullopt);
  EXPECT_TRUE(context_state_messages.empty());

  EXPECT_CALL(mock_context_controller, RemoveObserver(user_data)).Times(1);
  clear_session.RunAndReset();
  reset_dispatcher.RunAndReset();
}

TEST_F(
    ContextualTasksWebContentsUserDataTest,
    HandleOnSubmitQueryRequest_RecontextualizesReopenedThreadRestoredActiveTab) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {kContextualTasksRearchitecture, kContextualTasksContextLibrary}, {});

  ContextualTasksServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), base::BindRepeating([](content::BrowserContext*) {
        return std::unique_ptr<KeyedService>(
            std::make_unique<testing::NiceMock<MockContextualTasksService>>());
      }));
  auto* mock_tasks_service = static_cast<MockContextualTasksService*>(
      ContextualTasksServiceFactory::GetForProfile(profile_.get()));
  ASSERT_NE(mock_tasks_service, nullptr);

  ui::UnownedUserDataHost unowned_user_data_host;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_window;
  ON_CALL(mock_browser_window, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(mock_browser_window, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(unowned_user_data_host));
  testing::NiceMock<MockTabListInterface> mock_tab_list;
  ui::ScopedUnownedUserData<TabListInterface> tab_list_registration(
      unowned_user_data_host, mock_tab_list);
  webui::SetBrowserWindowInterface(web_contents_, &mock_browser_window);

  content::WebContents* active_contents =
      web_contents_factory_->CreateWebContents(profile_.get());
  sessions::SessionTabHelper::CreateForWebContents(active_contents,
                                                   base::NullCallback());
  const GURL reopened_url("https://example.com/reopened-tab");
  content::WebContentsTester::For(active_contents)
      ->NavigateAndCommit(reopened_url);
  content::WebContentsTester::For(active_contents)->SetTitle(u"Reopened Tab");
  const SessionID active_session_id =
      sessions::SessionTabHelper::IdForTab(active_contents);

  tabs::MockTabInterface mock_active_tab;
  ON_CALL(mock_active_tab, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(mock_active_tab, GetContents())
      .WillByDefault(testing::Return(active_contents));
  ON_CALL(mock_active_tab, GetTitle())
      .WillByDefault(testing::Return(u"Reopened Tab"));
  ON_CALL(mock_active_tab, GetBrowserWindowInterface())
      .WillByDefault(testing::Return(&mock_browser_window));
  std::vector<tabs::TabInterface*> all_tabs = {&mock_active_tab};
  ON_CALL(mock_tab_list, GetActiveTab())
      .WillByDefault(testing::Return(&mock_active_tab));
  ON_CALL(mock_tab_list, GetAllTabs())
      .WillByDefault(testing::ReturnPointee(&all_tabs));

  StubTabContextualizationController tab_controller(
      &mock_active_tab,
      base::BindLambdaForTesting(
          [active_session_id, active_contents](
              lens::TabContextualizationController::GetPageContextCallback
                  callback) {
            auto data = std::make_unique<lens::ContextualInputData>();
            data->tab_session_id = active_session_id;
            data->page_url = active_contents->GetLastCommittedURL();
            data->page_title = "Reopened Tab";
            data->is_page_context_eligible = true;
            data->viewport_screenshot_bytes = {4, 5, 6};
            std::move(callback).Run(std::move(data));
          }));

  contextual_search::ContextualSearchContextController::
      ContextUploadStatusObserver* captured_observer = nullptr;
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_context_controller;
  base::WeakPtrFactory<contextual_search::ContextualSearchContextController>
      controller_weak_factory(&mock_context_controller);
  ON_CALL(mock_context_controller, AsWeakPtr())
      .WillByDefault([&controller_weak_factory]() {
        return controller_weak_factory.GetWeakPtr();
      });
  ON_CALL(mock_context_controller, AddObserver(testing::_))
      .WillByDefault([&captured_observer](
                         contextual_search::ContextualSearchContextController::
                             ContextUploadStatusObserver* obs) {
        captured_observer = obs;
      });
  ON_CALL(mock_context_controller, RemoveObserver(testing::_))
      .WillByDefault([&captured_observer](
                         contextual_search::ContextualSearchContextController::
                             ContextUploadStatusObserver* obs) {
        if (captured_observer == obs) {
          captured_observer = nullptr;
        }
      });

  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();
  ON_CALL(*mock_handle, GetController())
      .WillByDefault(testing::Return(&mock_context_controller));
  ON_CALL(*mock_handle, CreateContextToken()).WillByDefault([]() {
    return base::UnguessableToken::Create();
  });
  int recontextualization_uploads = 0;
  ON_CALL(*mock_handle,
          StartTabContextUploadFlow(testing::_, testing::_, testing::_))
      .WillByDefault([&recontextualization_uploads, &captured_observer](
                         const base::UnguessableToken& file_token,
                         std::unique_ptr<lens::ContextualInputData> data,
                         std::optional<lens::ImageEncodingOptions>) {
        ++recontextualization_uploads;
        EXPECT_EQ(data->upload_type,
                  lens::LensOverlayContextualInputUploadType::
                      CONTEXTUAL_INPUT_UPLOAD_TYPE_RECONTEXTUALIZATION);
        if (captured_observer) {
          captured_observer->OnContextUploadStatusChanged(
              file_token, lens::MimeType::kUnknown,
              contextual_search::ContextUploadStatus::kUploadSuccessful,
              std::nullopt);
        }
      });

  const base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(task_id, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  ContextualTask stored_task(task_id);
  ON_CALL(*mock_tasks_service, SetUrlResourcesFromServer(task_id, testing::_))
      .WillByDefault([&stored_task](const base::Uuid&,
                                    std::vector<UrlResource> resources) {
        stored_task.SetUrlResourcesFromServer(std::move(resources));
      });
  ON_CALL(*mock_tasks_service,
          GetContextForTask(task_id, testing::_, testing::_, testing::_))
      .WillByDefault(
          [&stored_task](
              const base::Uuid&, const std::set<ContextualTaskContextSource>&,
              std::unique_ptr<ContextDecorationParams>,
              base::OnceCallback<void(std::unique_ptr<ContextualTaskContext>)>
                  callback) {
            std::move(callback).Run(
                std::make_unique<ContextualTaskContext>(stored_task));
          });

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  InstallFakeUiService(profile_.get());
  content::WebContentsTester::For(web_contents_)
      ->NavigateAndCommit(GURL("https://www.google.com/search?udm=50"));
  user_data->SetTaskId(task_id);
  user_data->OnHandshakeComplete();
  user_data->SetSearchMessageDispatcherForTesting(base::DoNothing());

  // Reopen the thread: AIM sends committed tab contexts while
  // `submitted_context` on `session_handle` is empty.
  lens::SearchToClientMessage::UpdateThreadContextLibrary update;
  auto* open_tab_ctx = update.add_contexts();
  open_tab_ctx->set_context_id(301);
  open_tab_ctx->set_has_chrome_tab_data(true);
  open_tab_ctx->mutable_webpage()->set_url(reopened_url.spec());
  open_tab_ctx->mutable_webpage()->set_title("Reopened Tab");

  const GURL closed_url("https://example.com/closed-tab");
  auto* closed_tab_ctx = update.add_contexts();
  closed_tab_ctx->set_context_id(302);
  closed_tab_ctx->set_has_chrome_tab_data(true);
  closed_tab_ctx->mutable_webpage()->set_url(closed_url.spec());
  closed_tab_ctx->mutable_webpage()->set_title("Closed Tab");

  user_data->HandleThreadContextLibraryUpdateFromAim(update);
  ASSERT_TRUE(mock_handle->GetTabContextState().ContainsTab(active_session_id));

  // 1. Submitting on the reopened thread recontextualizes the open restored
  // active tab because `HandleThreadContextLibraryUpdateFromAim` populated both
  // `restored` tabs and `UrlResource::tab_id`.
  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  user_data->HandleOnSubmitQueryRequest("follow up on reopened thread");
  EXPECT_EQ(tab_controller.get_page_context_calls(), 1);
  EXPECT_EQ(recontextualization_uploads, 1);

  // 2. Deselecting the restored tab stops recontextualization on submit.
  mock_handle->DeleteTabContext(active_session_id, reopened_url,
                                "Reopened Tab");
  ASSERT_TRUE(mock_handle->IsTabDeselected(active_session_id, reopened_url,
                                           "Reopened Tab"));
  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  user_data->HandleOnSubmitQueryRequest("after deselect");
  EXPECT_EQ(tab_controller.get_page_context_calls(), 1);
  EXPECT_EQ(recontextualization_uploads, 1);

  // 3. Navigating to an unaffiliated URL (or a URL that was closed when the
  // thread reopened and therefore excluded from `restored`) does not
  // recontextualize.
  content::WebContentsTester::For(active_contents)
      ->NavigateAndCommit(closed_url);
  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  user_data->HandleOnSubmitQueryRequest("on previously closed url");
  EXPECT_EQ(tab_controller.get_page_context_calls(), 1);
  EXPECT_EQ(recontextualization_uploads, 1);

  user_data->SetSearchMessageDispatcherForTesting(base::NullCallback());
  ON_CALL(*mock_handle, GetController())
      .WillByDefault(testing::Return(nullptr));
  webui::SetBrowserWindowInterface(web_contents_, nullptr);
  web_contents_ = nullptr;
  web_contents_factory_.reset();
}

TEST_F(
    ContextualTasksWebContentsUserDataTest,
    HandleOnSubmitQueryRequest_UntaskedZeroStateOnlyUploadsAutoSuggestedTabs) {
  ui::UnownedUserDataHost unowned_user_data_host;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_window;
  ON_CALL(mock_browser_window, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(mock_browser_window, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(unowned_user_data_host));
  testing::NiceMock<MockTabListInterface> mock_tab_list;
  ui::ScopedUnownedUserData<TabListInterface> tab_list_registration(
      unowned_user_data_host, mock_tab_list);
  webui::SetBrowserWindowInterface(web_contents_, &mock_browser_window);

  // Active tab in the browser window (unaffiliated with any task).
  content::WebContents* active_contents =
      web_contents_factory_->CreateWebContents(profile_.get());
  sessions::SessionTabHelper::CreateForWebContents(active_contents,
                                                   base::NullCallback());
  const GURL active_url("https://example.com/unaffiliated-active");
  content::WebContentsTester::For(active_contents)
      ->NavigateAndCommit(active_url);
  const SessionID active_session_id =
      sessions::SessionTabHelper::IdForTab(active_contents);

  tabs::MockTabInterface mock_active_tab;
  ON_CALL(mock_active_tab, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(mock_active_tab, GetContents())
      .WillByDefault(testing::Return(active_contents));
  ON_CALL(mock_active_tab, GetBrowserWindowInterface())
      .WillByDefault(testing::Return(&mock_browser_window));

  // Auto-suggested delayed chip tab.
  content::WebContents* chip_contents =
      web_contents_factory_->CreateWebContents(profile_.get());
  sessions::SessionTabHelper::CreateForWebContents(chip_contents,
                                                   base::NullCallback());
  const GURL chip_url("https://example.com/auto-chip");
  content::WebContentsTester::For(chip_contents)->NavigateAndCommit(chip_url);
  const SessionID chip_session_id =
      sessions::SessionTabHelper::IdForTab(chip_contents);

  tabs::MockTabInterface mock_chip_tab;
  ON_CALL(mock_chip_tab, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(mock_chip_tab, GetContents())
      .WillByDefault(testing::Return(chip_contents));
  ON_CALL(mock_chip_tab, GetBrowserWindowInterface())
      .WillByDefault(testing::Return(&mock_browser_window));

  std::vector<tabs::TabInterface*> all_tabs = {&mock_active_tab,
                                               &mock_chip_tab};
  ON_CALL(mock_tab_list, GetActiveTab())
      .WillByDefault(testing::Return(&mock_active_tab));
  ON_CALL(mock_tab_list, GetAllTabs())
      .WillByDefault(testing::ReturnPointee(&all_tabs));

  StubTabContextualizationController active_tab_controller(
      &mock_active_tab,
      base::BindLambdaForTesting(
          [active_session_id, active_url](
              lens::TabContextualizationController::GetPageContextCallback
                  callback) {
            auto data = std::make_unique<lens::ContextualInputData>();
            data->tab_session_id = active_session_id;
            data->page_url = active_url;
            data->is_page_context_eligible = true;
            std::move(callback).Run(std::move(data));
          }));
  StubTabContextualizationController chip_tab_controller(
      &mock_chip_tab,
      base::BindLambdaForTesting(
          [chip_session_id, chip_url](
              lens::TabContextualizationController::GetPageContextCallback
                  callback) {
            auto data = std::make_unique<lens::ContextualInputData>();
            data->tab_session_id = chip_session_id;
            data->page_url = chip_url;
            data->is_page_context_eligible = true;
            std::move(callback).Run(std::move(data));
          }));

  contextual_search::ContextualSearchContextController::
      ContextUploadStatusObserver* captured_observer = nullptr;
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_context_controller;
  base::WeakPtrFactory<contextual_search::ContextualSearchContextController>
      controller_weak_factory(&mock_context_controller);
  ON_CALL(mock_context_controller, AsWeakPtr())
      .WillByDefault([&controller_weak_factory]() {
        return controller_weak_factory.GetWeakPtr();
      });
  ON_CALL(mock_context_controller, AddObserver(testing::_))
      .WillByDefault([&captured_observer](
                         contextual_search::ContextualSearchContextController::
                             ContextUploadStatusObserver* obs) {
        captured_observer = obs;
      });
  ON_CALL(mock_context_controller, RemoveObserver(testing::_))
      .WillByDefault([&captured_observer](
                         contextual_search::ContextualSearchContextController::
                             ContextUploadStatusObserver* obs) {
        if (captured_observer == obs) {
          captured_observer = nullptr;
        }
      });

  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();
  ON_CALL(*mock_handle, GetController())
      .WillByDefault(testing::Return(&mock_context_controller));
  ON_CALL(*mock_handle, CreateContextToken()).WillByDefault([]() {
    return base::UnguessableToken::Create();
  });

  std::vector<GURL> uploaded_tab_urls;
  ON_CALL(*mock_handle,
          StartTabContextUploadFlow(testing::_, testing::_, testing::_))
      .WillByDefault([&uploaded_tab_urls, &captured_observer](
                         const base::UnguessableToken& file_token,
                         std::unique_ptr<lens::ContextualInputData> data,
                         std::optional<lens::ImageEncodingOptions>) {
        ASSERT_TRUE(data->page_url.has_value());
        uploaded_tab_urls.push_back(*data->page_url);
        EXPECT_EQ(data->upload_type,
                  lens::LensOverlayContextualInputUploadType::
                      CONTEXTUAL_INPUT_UPLOAD_TYPE_AUTO_TAB_CHIP);
        if (captured_observer) {
          captured_observer->OnContextUploadStatusChanged(
              file_token, lens::MimeType::kUnknown,
              contextual_search::ContextUploadStatus::kUploadSuccessful,
              std::nullopt);
        }
      });

  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(/*task_id=*/std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  testing::NiceMock<MockContextualTasksService> mock_tasks_service;
  EXPECT_CALL(mock_tasks_service,
              GetContextForTask(testing::_, testing::_, testing::_, testing::_))
      .Times(0);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  user_data->SetContextualTasksServiceForTesting(&mock_tasks_service);
  user_data->RecordTabIdMapping(mock_active_tab.GetHandle(), active_session_id);
  user_data->RecordTabIdMapping(mock_chip_tab.GetHandle(), chip_session_id);
  user_data->OnHandshakeComplete();
  user_data->SetSearchMessageDispatcherForTesting(base::DoNothing());

  mock_handle->AddPendingDelayedTab(chip_session_id, chip_url, "Chip Tab");

  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  user_data->HandleOnSubmitQueryRequest("zero state submit");

  EXPECT_EQ(active_tab_controller.get_page_context_calls(), 0);
  EXPECT_EQ(chip_tab_controller.get_page_context_calls(), 1);
  EXPECT_THAT(uploaded_tab_urls, testing::ElementsAre(chip_url));

  user_data->SetSearchMessageDispatcherForTesting(base::NullCallback());
  user_data->SetContextualTasksServiceForTesting(nullptr);
  ON_CALL(*mock_handle, GetController())
      .WillByDefault(testing::Return(nullptr));
  webui::SetBrowserWindowInterface(web_contents_, nullptr);
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(
    ContextualTasksWebContentsUserDataTest,
    CachedVisualSelection_InvalidatedOnTabCloseOrUrlChangeAndClearedOnRemoveLensCrop) {
  std::vector<contextual_search::FileInfo> uploaded_files;
  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();
  ON_CALL(*mock_handle, search_session_id())
      .WillByDefault(testing::Return("visual_selection_session"));
  ON_CALL(*mock_handle, GetUploadedContextFileInfos())
      .WillByDefault(testing::ReturnPointee(&uploaded_files));

  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle), nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);

  const SessionID tab_session_id = SessionID::FromSerializedValue(99);
  const GURL initial_url("https://example.com/page1");
  const base::UnguessableToken token1 = base::UnguessableToken::Create();

  contextual_search::FileInfo file_info1;
  file_info1.file_token = token1;
  file_info1.tab_session_id = tab_session_id;
  file_info1.tab_url = initial_url;
  file_info1.tab_title = "Page 1";
  file_info1.is_implicit_upload = true;
  lens::LensOverlayRequestId req_id1;
  req_id1.set_uuid(101);
  file_info1.request_id = req_id1;
  file_info1.upload_status =
      contextual_search::ContextUploadStatus::kUploadSuccessful;
  file_info1.input_data = std::make_unique<lens::ContextualInputData>();
  file_info1.input_data->upload_type =
      lens::LensOverlayContextualInputUploadType::
          CONTEXTUAL_INPUT_UPLOAD_TYPE_CONTEXTUAL_SEARCHBOX_INITIAL_QUERY;
  uploaded_files.push_back(std::move(file_info1));

  user_data->OnLensThumbnailCreated("data:image/png;base64,crop");
  uploaded_files.clear();
  EXPECT_EQ(token1, user_data->GetLensOverlayToken());

  user_data->OnBrowserTabClosedOrNavigated(tab_session_id, initial_url,
                                           std::string("Page 1"));
  EXPECT_EQ(token1, user_data->GetLensOverlayToken());

  user_data->OnBrowserTabClosedOrNavigated(
      tab_session_id, GURL("https://example.com/page2"), std::string("Page 2"));
  EXPECT_EQ(std::nullopt, user_data->GetLensOverlayToken());

  const base::UnguessableToken token2 = base::UnguessableToken::Create();
  contextual_search::FileInfo file_info2;
  file_info2.file_token = token2;
  file_info2.tab_session_id = tab_session_id;
  file_info2.tab_url = initial_url;
  file_info2.is_implicit_upload = true;
  lens::LensOverlayRequestId req_id2;
  req_id2.set_uuid(102);
  file_info2.request_id = req_id2;
  file_info2.upload_status =
      contextual_search::ContextUploadStatus::kUploadSuccessful;
  file_info2.input_data = std::make_unique<lens::ContextualInputData>();
  file_info2.input_data->upload_type =
      lens::LensOverlayContextualInputUploadType::
          CONTEXTUAL_INPUT_UPLOAD_TYPE_CONTEXTUAL_SEARCHBOX_INITIAL_QUERY;
  uploaded_files.push_back(std::move(file_info2));

  user_data->OnLensThumbnailCreated("data:image/png;base64,crop");
  uploaded_files.clear();
  EXPECT_EQ(token2, user_data->GetLensOverlayToken());

  user_data->OnBrowserTabClosedOrNavigated(tab_session_id, std::nullopt,
                                           std::nullopt);
  EXPECT_EQ(std::nullopt, user_data->GetLensOverlayToken());

  uploaded_files.clear();
  contextual_search::FileInfo file_info3;
  const base::UnguessableToken token3 = base::UnguessableToken::Create();
  file_info3.file_token = token3;
  file_info3.is_implicit_upload = true;
  lens::LensOverlayRequestId req_id3;
  req_id3.set_uuid(103);
  file_info3.request_id = req_id3;
  file_info3.upload_status =
      contextual_search::ContextUploadStatus::kUploadSuccessful;
  file_info3.input_data = std::make_unique<lens::ContextualInputData>();
  file_info3.input_data->upload_type =
      lens::LensOverlayContextualInputUploadType::
          CONTEXTUAL_INPUT_UPLOAD_TYPE_CONTEXTUAL_SEARCHBOX_INITIAL_QUERY;
  uploaded_files.push_back(std::move(file_info3));

  user_data->OnLensThumbnailCreated("data:image/png;base64,crop");
  EXPECT_EQ(token3, user_data->GetLensOverlayToken());
  user_data->RemoveLensCrop();
  EXPECT_EQ(std::nullopt, user_data->GetLensOverlayToken());
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       GetLensSearchController_HandlesNullBrowserAndTabWithoutController) {
  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);

  // Null BrowserWindowInterface returns nullptr.
  EXPECT_EQ(user_data->GetLensSearchController(), nullptr);

  tabs::MockTabInterface tab_without_controller;
  ui::UnownedUserDataHost unowned_user_data_host;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_window;
  ON_CALL(mock_browser_window, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(unowned_user_data_host));
  ON_CALL(mock_browser_window, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(testing::Const(mock_browser_window), GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(mock_browser_window, GetActiveTabInterface())
      .WillByDefault(testing::Return(&tab_without_controller));

  webui::SetBrowserWindowInterface(web_contents_, &mock_browser_window);
  base::ScopedClosureRunner clear_browser_window(
      base::BindOnce(&webui::SetBrowserWindowInterface,
                     base::Unretained(web_contents_), nullptr));

  // Non-null active tab with no attached LensSearchController returns nullptr.
  EXPECT_EQ(user_data->GetLensSearchController(), nullptr);
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       OnLensThumbnailCreatedForController_ValidatesOriginatingController) {
  tabs::MockTabInterface tab_a;
  tabs::MockTabInterface tab_b;
  auto controller_a = std::make_unique<TestLensSearchController>(&tab_a);
  TestLensSearchController controller_b(&tab_b);
  tabs::TabInterface* active_tab = &tab_b;
  bool is_panel_open = true;
  content::WebContents* active_panel_contents = web_contents_;
  std::vector<content::WebContents*> cached_panel_contents = {web_contents_};

  ui::UnownedUserDataHost unowned_user_data_host;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_window;
  ON_CALL(mock_browser_window, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(unowned_user_data_host));
  ON_CALL(mock_browser_window, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(testing::Const(mock_browser_window), GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  testing::NiceMock<MockTabListInterface> mock_tab_list;
  ui::ScopedUnownedUserData<TabListInterface> tab_list_registration(
      unowned_user_data_host, mock_tab_list);
  testing::NiceMock<MockContextualTasksPanelController> mock_panel_controller(
      &mock_browser_window);

  ON_CALL(mock_browser_window, GetActiveTabInterface())
      .WillByDefault([&active_tab]() { return active_tab; });
  ON_CALL(mock_tab_list, GetActiveTab()).WillByDefault([&active_tab]() {
    return active_tab;
  });
  ON_CALL(mock_panel_controller, IsPanelOpenForContextualTask())
      .WillByDefault([&is_panel_open]() { return is_panel_open; });
  ON_CALL(mock_panel_controller, GetActiveWebContents())
      .WillByDefault(
          [&active_panel_contents]() { return active_panel_contents; });
  ON_CALL(mock_panel_controller, GetPanelWebContentsList())
      .WillByDefault(
          [&cached_panel_contents]() { return cached_panel_contents; });

  webui::SetBrowserWindowInterface(web_contents_, &mock_browser_window);
  base::ScopedClosureRunner clear_browser_window(
      base::BindOnce(&webui::SetBrowserWindowInterface,
                     base::Unretained(web_contents_), nullptr));

  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  base::WeakPtr<contextual_search::InputStateModel> model =
      user_data->GetOrCreateInputStateModel();
  ASSERT_TRUE(model);

  // A stale callback from backgrounded Tab A before any crop exists leaves the
  // model empty.
  EXPECT_EQ(user_data->GetLensSearchController(), &controller_b);
  user_data->OnLensThumbnailCreatedForController(
      controller_a->GetWeakPtr(), "data:image/png;base64,initial_stale_crop");
  EXPECT_FALSE(model->lens_crop().has_value());

  // Matching originating controller on the active open side panel applies the
  // thumbnail crop.
  active_tab = &tab_a;
  EXPECT_EQ(user_data->GetLensSearchController(), controller_a.get());
  user_data->OnLensThumbnailCreatedForController(
      controller_a->GetWeakPtr(), "data:image/png;base64,tab_a_crop");
  ASSERT_TRUE(model->lens_crop().has_value());
  EXPECT_EQ(model->lens_crop()->data_uri, "data:image/png;base64,tab_a_crop");
  const uint64_t seq_after_tab_a = model->lens_crop_sequence();

  // Callbacks arriving while the controller is closing are ignored.
  controller_a->set_is_closing(true);
  user_data->OnLensThumbnailCreatedForController(
      controller_a->GetWeakPtr(), "data:image/png;base64,closing_crop");
  EXPECT_EQ(model->lens_crop()->data_uri, "data:image/png;base64,tab_a_crop");
  EXPECT_EQ(model->lens_crop_sequence(), seq_after_tab_a);
  controller_a->set_is_closing(false);

  // Callbacks from a non-composebox invocation source are ignored.
  controller_a->set_invocation_source(
      lens::LensOverlayInvocationSource::kAppMenu);
  user_data->OnLensThumbnailCreatedForController(
      controller_a->GetWeakPtr(), "data:image/png;base64,other_source_crop");
  EXPECT_EQ(model->lens_crop()->data_uri, "data:image/png;base64,tab_a_crop");
  EXPECT_EQ(model->lens_crop_sequence(), seq_after_tab_a);
  controller_a->set_invocation_source(
      lens::LensOverlayInvocationSource::kContextualTasksComposebox);

  // Callbacks are ignored when the side panel is closed or showing another
  // WebContents (cached thread or expanded to full tab).
  is_panel_open = false;
  user_data->OnLensThumbnailCreatedForController(
      controller_a->GetWeakPtr(), "data:image/png;base64,closed_panel_crop");
  EXPECT_EQ(model->lens_crop()->data_uri, "data:image/png;base64,tab_a_crop");
  EXPECT_EQ(model->lens_crop_sequence(), seq_after_tab_a);
  is_panel_open = true;

  active_panel_contents = nullptr;
  user_data->OnLensThumbnailCreatedForController(
      controller_a->GetWeakPtr(), "data:image/png;base64,cached_panel_crop");
  EXPECT_EQ(model->lens_crop()->data_uri, "data:image/png;base64,tab_a_crop");
  EXPECT_EQ(model->lens_crop_sequence(), seq_after_tab_a);
  active_panel_contents = web_contents_;

  // After switching to Tab B, a late callback from Tab A is ignored.
  active_tab = &tab_b;
  EXPECT_EQ(user_data->GetLensSearchController(), &controller_b);
  user_data->OnLensThumbnailCreatedForController(
      controller_a->GetWeakPtr(), "data:image/png;base64,stale_tab_a_crop");
  ASSERT_TRUE(model->lens_crop().has_value());
  EXPECT_EQ(model->lens_crop()->data_uri, "data:image/png;base64,tab_a_crop");
  EXPECT_EQ(model->lens_crop_sequence(), seq_after_tab_a);

  // When no active tab is present, late callbacks are ignored.
  active_tab = nullptr;
  EXPECT_EQ(user_data->GetLensSearchController(), nullptr);
  user_data->OnLensThumbnailCreatedForController(
      controller_a->GetWeakPtr(), "data:image/png;base64,no_active_tab_crop");
  EXPECT_EQ(model->lens_crop()->data_uri, "data:image/png;base64,tab_a_crop");
  EXPECT_EQ(model->lens_crop_sequence(), seq_after_tab_a);

  // A destroyed originating controller is safely ignored even when active tab
  // is also null (both WeakPtr::get() and GetLensSearchController() are null).
  base::WeakPtr<LensSearchController> destroyed_controller =
      controller_a->GetWeakPtr();
  controller_a.reset();
  user_data->OnLensThumbnailCreatedForController(
      destroyed_controller, "data:image/png;base64,destroyed_crop");
  EXPECT_EQ(model->lens_crop()->data_uri, "data:image/png;base64,tab_a_crop");
  EXPECT_EQ(model->lens_crop_sequence(), seq_after_tab_a);

  // A callback from the currently active Tab B controller succeeds.
  active_tab = &tab_b;
  user_data->OnLensThumbnailCreatedForController(
      controller_b.GetWeakPtr(), "data:image/png;base64,tab_b_crop");
  ASSERT_TRUE(model->lens_crop().has_value());
  EXPECT_EQ(model->lens_crop()->data_uri, "data:image/png;base64,tab_b_crop");
  EXPECT_GT(model->lens_crop_sequence(), seq_after_tab_a);
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(
    ContextualTasksWebContentsUserDataTest,
    UpdateTabPickerVisibility_ExcludesPageContextIneligibleTabsExceptAttached) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kContextualTasksRearchitecture);

  ui::UnownedUserDataHost unowned_user_data_host;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_window;
  ON_CALL(mock_browser_window, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(unowned_user_data_host));
  testing::NiceMock<MockTabListInterface> mock_tab_list;
  ui::ScopedUnownedUserData<TabListInterface> tab_list_registration(
      unowned_user_data_host, mock_tab_list);

  webui::SetBrowserWindowInterface(web_contents_, &mock_browser_window);

  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);

  std::vector<bool> tab_picker_states;
  user_data->SetSearchMessageDispatcherForTesting(base::BindLambdaForTesting(
      [&](const lens::ClientToSearchMessage& message) {
        if (message.has_inject_chrome_input() &&
            message.inject_chrome_input().input_type() ==
                lens::ClientToSearchMessage::InjectChromeInput::TAB_PICKER) {
          tab_picker_states.push_back(
              message.inject_chrome_input().is_active());
        }
      }));

  content::WebContents* other_tab_contents =
      web_contents_factory_->CreateWebContents(profile_.get());
  sessions::SessionTabHelper::CreateForWebContents(other_tab_contents,
                                                   base::NullCallback());
  const SessionID other_session_id =
      sessions::SessionTabHelper::IdForTab(other_tab_contents);
  const GURL kIneligibleUrl("https://restricted.example.com/doc");
  content::WebContentsTester::For(other_tab_contents)
      ->NavigateAndCommit(kIneligibleUrl);

  tabs::MockTabInterface mock_other_tab;
  ON_CALL(mock_other_tab, GetContents())
      .WillByDefault(testing::Return(other_tab_contents));
  ON_CALL(mock_other_tab, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(mock_other_tab, GetURL())
      .WillByDefault(testing::Return(kIneligibleUrl));
  EXPECT_FALSE(
      IsRecentTabSelectable(mock_other_tab, GURL("https://example.com/page"),
                            /*always_include_tab_ids=*/{},
                            /*exclude_page_context_ineligible_tabs=*/true));
  FakePageContextEligibilityHelper eligibility_helper(
      mock_other_tab,
      optimization_guide::PageContextEligibilityStatus::kNotEligible);

  std::vector<tabs::TabInterface*> all_tabs = {&mock_other_tab};
  ON_CALL(mock_tab_list, GetAllTabs())
      .WillByDefault(testing::ReturnPointee(&all_tabs));

  // 1. Handshake with only a `kNotEligible` tab open does not inject
  // `TAB_PICKER`.
  user_data->OnHandshakeComplete();
  EXPECT_TRUE(tab_picker_states.empty());

  // 2. A `kUnknown` tab (for example during a reload) keeps its last known
  // result, so `TAB_PICKER` doesn't flash. Only `kEligible` injects
  // `TAB_PICKER` (`true`), and `kNotEligible` hides it (`false`).
  eligibility_helper.set_status(
      optimization_guide::PageContextEligibilityStatus::kUnknown);
  user_data->UpdateTabPickerVisibility();
  EXPECT_TRUE(tab_picker_states.empty());

  eligibility_helper.set_status(
      optimization_guide::PageContextEligibilityStatus::kEligible);
  user_data->UpdateTabPickerVisibility();
  EXPECT_THAT(tab_picker_states, testing::ElementsAre(true));

  eligibility_helper.set_status(
      optimization_guide::PageContextEligibilityStatus::kUnknown);
  user_data->UpdateTabPickerVisibility();
  EXPECT_THAT(tab_picker_states, testing::ElementsAre(true));

  eligibility_helper.set_status(
      optimization_guide::PageContextEligibilityStatus::kNotEligible);
  user_data->UpdateTabPickerVisibility();
  EXPECT_THAT(tab_picker_states, testing::ElementsAre(true, false));

  // 3. When the `kNotEligible` tab is already attached to the session,
  // `TAB_PICKER` stays visible (`true`) so the user can unselect it, and
  // unselecting it via `DeleteTabContext()` immediately hides `TAB_PICKER`
  // (`false`).
  const tabs::TabHandle tab_handle = mock_other_tab.GetHandle();
  user_data->RecordTabIdMapping(tab_handle, other_session_id);
  mock_handle->AddPendingDelayedTab(other_session_id, kIneligibleUrl,
                                    "Restricted Doc");
  EXPECT_THAT(tab_picker_states, testing::ElementsAre(true, false, true));

  user_data->DeleteTabContext(tab_handle);
  EXPECT_THAT(tab_picker_states,
              testing::ElementsAre(true, false, true, false));

  user_data->SetSearchMessageDispatcherForTesting(base::NullCallback());
  webui::SetBrowserWindowInterface(web_contents_, nullptr);
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ContextualTasksWebContentsUserDataTest,
       CaptureAndUploadTabContext_RejectsCrossProfileAndNullProfile) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(omnibox::kContextManagementInComposebox);

  TestingProfile other_profile;
  std::unique_ptr<content::WebContents> cross_contents =
      content::WebContentsTester::CreateTestWebContents(&other_profile,
                                                        nullptr);
  sessions::SessionTabHelper::CreateForWebContents(cross_contents.get(),
                                                   base::NullCallback());
  content::WebContentsTester::For(cross_contents.get())
      ->NavigateAndCommit(GURL("https://example.com/cross"));

  ui::UnownedUserDataHost own_host;
  testing::NiceMock<MockBrowserWindowInterface> own_window;
  ON_CALL(own_window, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(own_window, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(own_host));
  testing::NiceMock<MockActiveTaskContextProvider> own_provider;
  ui::ScopedUnownedUserData<ActiveTaskContextProvider> own_reg(own_host,
                                                               own_provider);

  tabs::MockTabInterface same_tab;
  content::WebContents* same_contents =
      web_contents_factory_->CreateWebContents(profile_.get());
  ON_CALL(same_tab, GetContents())
      .WillByDefault(testing::Return(same_contents));
  ON_CALL(same_tab, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(same_tab, GetBrowserWindowInterface())
      .WillByDefault(testing::Return(&own_window));

  tabs::MockTabInterface cross_tab;
  ON_CALL(cross_tab, GetContents())
      .WillByDefault(testing::Return(cross_contents.get()));
  ON_CALL(cross_tab, GetProfile())
      .WillByDefault(testing::Return(&other_profile));

  Profile* otr_profile = profile_->GetPrimaryOTRProfile(true);
  tabs::MockTabInterface otr_tab;
  ON_CALL(otr_tab, GetContents()).WillByDefault(testing::Return(same_contents));
  ON_CALL(otr_tab, GetProfile()).WillByDefault(testing::Return(otr_profile));

  bool get_page_context_called = false;
  auto fail_on_capture = base::BindLambdaForTesting(
      [&](lens::TabContextualizationController::GetPageContextCallback cb) {
        get_page_context_called = true;
        std::move(cb).Run(nullptr);
      });
  StubTabContextualizationController same_ctrl(&same_tab, fail_on_capture);
  StubTabContextualizationController cross_ctrl(&cross_tab, fail_on_capture);
  StubTabContextualizationController otr_ctrl(&otr_tab, fail_on_capture);

  tabs::MockTabInterface no_controller_tab;
  ON_CALL(no_controller_tab, GetContents())
      .WillByDefault(testing::Return(same_contents));
  ON_CALL(no_controller_tab, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(no_controller_tab, GetBrowserWindowInterface())
      .WillByDefault(testing::Return(&own_window));

  testing::NiceMock<contextual_search::MockContextualSearchSessionHandle>
      mock_handle;
  EXPECT_CALL(mock_handle, CreateContextToken()).Times(0);
  EXPECT_CALL(own_provider, AddLocalTabUnderline(testing::_, testing::_))
      .Times(0);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);

  // Cross-profile, OTR, missing controller, closed/invalid handle, and null
  // expected_profile all fail closed without extracting context, creating
  // tokens, or underlining.
  for (const auto& [tab_handle, expected_profile] :
       {std::pair{cross_tab.GetHandle(),
                  static_cast<const Profile*>(profile_.get())},
        std::pair{otr_tab.GetHandle(),
                  static_cast<const Profile*>(profile_.get())},
        std::pair{same_tab.GetHandle(),
                  static_cast<const Profile*>(otr_profile)},
        std::pair{no_controller_tab.GetHandle(),
                  static_cast<const Profile*>(profile_.get())},
        std::pair{same_tab.GetHandle(), static_cast<const Profile*>(nullptr)},
        std::pair{tabs::TabHandle::Null(),
                  static_cast<const Profile*>(profile_.get())}}) {
    auto res =
        CaptureAndUploadTabContext(tab_handle, expected_profile, &mock_handle,
                                   base::DoNothing(), &own_window, user_data);
    ASSERT_FALSE(res.has_value());
    EXPECT_EQ(
        res.error(),
        contextual_search::ContextUploadErrorType::kBrowserProcessingError);
  }
  EXPECT_FALSE(get_page_context_called);
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(ContextualTasksWebContentsUserDataTest,
       DeleteTabContext_RejectsCrossProfileAndHandlesDetachedWindowSafely) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(omnibox::kContextManagementInComposebox);

  ui::UnownedUserDataHost own_host;
  testing::NiceMock<MockBrowserWindowInterface> own_window;
  ON_CALL(own_window, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(own_window, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(own_host));
  testing::NiceMock<MockTabListInterface> own_tab_list;
  ui::ScopedUnownedUserData<TabListInterface> own_tab_list_reg(own_host,
                                                               own_tab_list);
  testing::NiceMock<MockActiveTaskContextProvider> own_provider;
  ui::ScopedUnownedUserData<ActiveTaskContextProvider> own_provider_reg(
      own_host, own_provider);

  TestingProfile other_profile;
  ui::UnownedUserDataHost other_host;
  testing::NiceMock<MockBrowserWindowInterface> other_window;
  ON_CALL(other_window, GetProfile())
      .WillByDefault(testing::Return(&other_profile));
  ON_CALL(other_window, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(other_host));
  testing::NiceMock<MockActiveTaskContextProvider> other_provider;
  ui::ScopedUnownedUserData<ActiveTaskContextProvider> other_provider_reg(
      other_host, other_provider);

  content::WebContents* same_contents =
      web_contents_factory_->CreateWebContents(profile_.get());
  sessions::SessionTabHelper::CreateForWebContents(same_contents,
                                                   base::NullCallback());
  const GURL same_url("https://example.com/same");
  content::WebContentsTester::For(same_contents)->NavigateAndCommit(same_url);
  const SessionID same_session_id =
      sessions::SessionTabHelper::IdForTab(same_contents);

  tabs::MockTabInterface same_tab;
  ON_CALL(same_tab, GetContents())
      .WillByDefault(testing::Return(same_contents));
  ON_CALL(same_tab, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(same_tab, GetBrowserWindowInterface())
      .WillByDefault(testing::Return(&own_window));
  std::vector<tabs::TabInterface*> own_tabs = {&same_tab};
  ON_CALL(own_tab_list, GetAllTabs())
      .WillByDefault(testing::ReturnPointee(&own_tabs));

  std::unique_ptr<content::WebContents> cross_contents =
      content::WebContentsTester::CreateTestWebContents(&other_profile,
                                                        nullptr);
  sessions::SessionTabHelper::CreateForWebContents(cross_contents.get(),
                                                   base::NullCallback());
  const GURL cross_url("https://example.com/secret");
  content::WebContentsTester::For(cross_contents.get())
      ->NavigateAndCommit(cross_url);
  const SessionID cross_session_id =
      sessions::SessionTabHelper::IdForTab(cross_contents.get());

  tabs::MockTabInterface cross_tab;
  ON_CALL(cross_tab, GetContents())
      .WillByDefault(testing::Return(cross_contents.get()));
  ON_CALL(cross_tab, GetProfile())
      .WillByDefault(testing::Return(&other_profile));
  ON_CALL(cross_tab, GetBrowserWindowInterface())
      .WillByDefault(testing::Return(&other_window));

  Profile* otr_profile = profile_->GetPrimaryOTRProfile(true);
  std::unique_ptr<content::WebContents> otr_contents =
      content::WebContentsTester::CreateTestWebContents(otr_profile, nullptr);
  sessions::SessionTabHelper::CreateForWebContents(otr_contents.get(),
                                                   base::NullCallback());
  const GURL otr_url("https://example.com/otr-secret");
  content::WebContentsTester::For(otr_contents.get())
      ->NavigateAndCommit(otr_url);
  tabs::MockTabInterface otr_tab;
  ON_CALL(otr_tab, GetContents())
      .WillByDefault(testing::Return(otr_contents.get()));
  ON_CALL(otr_tab, GetProfile()).WillByDefault(testing::Return(otr_profile));
  ON_CALL(otr_tab, GetBrowserWindowInterface())
      .WillByDefault(testing::Return(&other_window));

  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();
  const base::UnguessableToken attached_token =
      base::UnguessableToken::Create();
  mock_handle->GetUploadedContextTokensForTesting().push_back(attached_token);
  mock_handle->AttachTabPendingUpload(attached_token, same_session_id, same_url,
                                      "Same Tab");

  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);
  webui::SetBrowserWindowInterface(web_contents_, &own_window);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);

  // Unmapped cross-profile and OTR handles leave session context and both
  // windows' underlines untouched.
  EXPECT_CALL(own_provider, RemoveLocalTabUnderline(testing::_, testing::_))
      .Times(0);
  EXPECT_CALL(other_provider, RemoveLocalTabUnderline(testing::_, testing::_))
      .Times(0);
  user_data->DeleteTabContext(cross_tab.GetHandle());
  user_data->DeleteTabContext(otr_tab.GetHandle());
  ASSERT_EQ(mock_handle->GetTabContextState().attached.size(), 1u);

  // Keep `own_window` attached with an empty open-tab list (`same_tab` closed)
  // and record a collided handle->SessionID entry whose handle now resolves to
  // live `cross_tab`. Both `DeleteTabContext` (via `RemoveAttachedTabUnderline`
  // recorded-handle fallback and `GetTabForProfile` URL lookup) and
  // `DeleteContext(token)` must never remove underlines on either window or
  // deselect `cross_url`.
  own_tabs.clear();
  user_data->RecordTabIdMapping(cross_tab.GetHandle(), same_session_id);
  EXPECT_CALL(own_provider, RemoveLocalTabUnderline(testing::_, testing::_))
      .Times(0);
  EXPECT_CALL(other_provider, RemoveLocalTabUnderline(testing::_, testing::_))
      .Times(0);
  user_data->DeleteTabContext(cross_tab.GetHandle());
  EXPECT_TRUE(mock_handle->GetTabContextState().attached.empty());
  EXPECT_FALSE(mock_handle->IsTabDeselected(cross_session_id, cross_url, ""));

  const base::UnguessableToken token_collided =
      base::UnguessableToken::Create();
  mock_handle->GetUploadedContextTokensForTesting().push_back(token_collided);
  mock_handle->AttachTabPendingUpload(token_collided, same_session_id, same_url,
                                      "Same Tab");
  user_data->DeleteContext(token_collided);
  EXPECT_TRUE(mock_handle->GetTabContextState().attached.empty());
  EXPECT_FALSE(mock_handle->IsTabDeselected(cross_session_id, cross_url, ""));
  testing::Mock::VerifyAndClearExpectations(&own_provider);
  testing::Mock::VerifyAndClearExpectations(&other_provider);

  // Detached panel (`GetBrowserWindowInterface() == nullptr`) also stays safe.
  webui::SetBrowserWindowInterface(web_contents_, nullptr);
  const base::UnguessableToken token_detached =
      base::UnguessableToken::Create();
  mock_handle->GetUploadedContextTokensForTesting().push_back(token_detached);
  mock_handle->AttachTabPendingUpload(token_detached, same_session_id, same_url,
                                      "Same Tab");
  EXPECT_CALL(other_provider, RemoveLocalTabUnderline(testing::_, testing::_))
      .Times(0);
  user_data->DeleteTabContext(cross_tab.GetHandle());
  EXPECT_TRUE(mock_handle->GetTabContextState().attached.empty());

  // Re-attach `same_tab` on `own_window` and verify same-profile
  // `DeleteTabContext` clears the local underline and removes the attached tab.
  own_tabs = {&same_tab};
  webui::SetBrowserWindowInterface(web_contents_, &own_window);
  user_data->RecordTabIdMapping(same_tab.GetHandle(), same_session_id);
  const base::UnguessableToken token2 = base::UnguessableToken::Create();
  mock_handle->GetUploadedContextTokensForTesting().push_back(token2);
  mock_handle->AttachTabPendingUpload(token2, same_session_id, same_url,
                                      "Same Tab");
  EXPECT_CALL(other_provider, RemoveLocalTabUnderline(testing::_, testing::_))
      .Times(0);
#if !BUILDFLAG(IS_ANDROID)
  EXPECT_CALL(own_provider,
              RemoveLocalTabUnderline(same_tab.GetHandle(), testing::_))
      .Times(testing::AtLeast(1));
#endif  // !BUILDFLAG(IS_ANDROID)
  user_data->DeleteTabContext(same_tab.GetHandle());
  EXPECT_TRUE(mock_handle->GetTabContextState().attached.empty());

  // Reverse direction: an OTR-hosted `ContextualTasksWebContentsUserData` must
  // reject deleting a regular-profile tab.
  auto otr_session = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* otr_mock_handle = otr_session.get();
  const base::UnguessableToken otr_token = base::UnguessableToken::Create();
  const SessionID otr_session_id =
      sessions::SessionTabHelper::IdForTab(otr_contents.get());
  otr_mock_handle->GetUploadedContextTokensForTesting().push_back(otr_token);
  otr_mock_handle->AttachTabPendingUpload(otr_token, otr_session_id, otr_url,
                                          "OTR Tab");
  std::unique_ptr<content::WebContents> otr_host_contents =
      content::WebContentsTester::CreateTestWebContents(otr_profile, nullptr);
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
      otr_host_contents.get())
      ->SetTaskSession(std::nullopt, std::move(otr_session),
                       /*input_state_model=*/nullptr);
  auto* otr_user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          otr_host_contents.get());
  EXPECT_CALL(own_provider, RemoveLocalTabUnderline(testing::_, testing::_))
      .Times(0);
  otr_user_data->DeleteTabContext(same_tab.GetHandle());
  EXPECT_EQ(otr_mock_handle->GetTabContextState().attached.size(), 1u);

  webui::SetBrowserWindowInterface(web_contents_, nullptr);
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       ResolveAndRecordTabHandleForSessionTabId_ResolvesOnlyMatchingProfile) {
  class SessionMappedMockTab : public tabs::MockTabInterface {
   public:
    using tabs::SupportsTabHandles::SetSessionId;
  };

  TestingProfile other_profile;
  Profile* otr_profile = profile_->GetPrimaryOTRProfile(true);

  SessionMappedMockTab other_window_same_profile_tab;
  ON_CALL(other_window_same_profile_tab, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  const SessionID same_session_id = SessionID::NewUnique();
  other_window_same_profile_tab.SetSessionId(same_session_id.id());

  SessionMappedMockTab cross_profile_tab;
  ON_CALL(cross_profile_tab, GetProfile())
      .WillByDefault(testing::Return(&other_profile));
  const SessionID cross_session_id = SessionID::NewUnique();
  cross_profile_tab.SetSessionId(cross_session_id.id());

  SessionMappedMockTab otr_tab;
  ON_CALL(otr_tab, GetProfile()).WillByDefault(testing::Return(otr_profile));
  const SessionID otr_session_id = SessionID::NewUnique();
  otr_tab.SetSessionId(otr_session_id.id());

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);

  // Live tab in another window of the same profile resolves and records its
  // `TabHandle`.
  EXPECT_EQ(
      user_data->ResolveAndRecordTabHandleForSessionTabId(same_session_id),
      other_window_same_profile_tab.GetHandle());
  EXPECT_EQ(user_data->GetTabHandleForSessionTabId(same_session_id),
            other_window_same_profile_tab.GetHandle());

  // Cross-profile and OTR session IDs do not resolve or record a mapping.
  EXPECT_EQ(
      user_data->ResolveAndRecordTabHandleForSessionTabId(cross_session_id),
      std::nullopt);
  EXPECT_EQ(user_data->ResolveAndRecordTabHandleForSessionTabId(otr_session_id),
            std::nullopt);
  EXPECT_EQ(user_data->GetTabHandleForSessionTabId(cross_session_id),
            std::nullopt);
  EXPECT_EQ(user_data->GetTabHandleForSessionTabId(otr_session_id),
            std::nullopt);
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       HasUnsubmittedQuery_ManualTabAndLensCrop) {
  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();

  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  user_data->OnHandshakeComplete();
  user_data->SetSearchMessageDispatcherForTesting(base::DoNothing());

  EXPECT_FALSE(user_data->HasUnsubmittedQuery());

  // Attaching a manual tab sets `HasUnsubmittedQuery()` to true.
  base::UnguessableToken token = base::UnguessableToken::Create();
  mock_handle->GetUploadedContextTokensForTesting().push_back(token);
  mock_handle->AttachTabPendingUpload(token, SessionID::FromSerializedValue(10),
                                      GURL("https://example.com/1"), "Tab 1");
  EXPECT_TRUE(user_data->HasUnsubmittedQuery());

  // Removing the tab resets `HasUnsubmittedQuery()` to false.
  user_data->DeleteContext(token);
  EXPECT_FALSE(user_data->HasUnsubmittedQuery());

  // Mounting a Lens region crop sets `HasUnsubmittedQuery()` to true.
  user_data->OnLensThumbnailCreated("raw-jpeg-bytes");
  EXPECT_TRUE(user_data->HasUnsubmittedQuery());

  // Removing the Lens crop resets `HasUnsubmittedQuery()` to false.
  user_data->RemoveLensCrop();
  EXPECT_FALSE(user_data->HasUnsubmittedQuery());
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       HasUnsubmittedQuery_OnInputPlateStateChanged) {
  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  user_data->OnHandshakeComplete();

  EXPECT_FALSE(user_data->HasUnsubmittedQuery());

  using OnInputPlateStateChanged =
      lens::SearchToClientMessage::OnInputPlateStateChanged;
  auto send_input_plate_state =
      [&](OnInputPlateStateChanged::CompositionState composition_state) {
        lens::SearchToClientMessage message;
        message.mutable_on_input_plate_state_changed()->set_composition_state(
            composition_state);
        std::vector<uint8_t> bytes(message.ByteSizeLong());
        message.SerializeToArray(bytes.data(), bytes.size());
        return user_data->OnSearchMessageReceived(bytes);
      };

  EXPECT_TRUE(send_input_plate_state(OnInputPlateStateChanged::COMPOSING));
  EXPECT_TRUE(user_data->HasUnsubmittedQuery());

  EXPECT_TRUE(send_input_plate_state(OnInputPlateStateChanged::EMPTY));
  EXPECT_FALSE(user_data->HasUnsubmittedQuery());

  EXPECT_TRUE(send_input_plate_state(OnInputPlateStateChanged::COMPOSING));
  EXPECT_TRUE(user_data->HasUnsubmittedQuery());

  EXPECT_TRUE(send_input_plate_state(OnInputPlateStateChanged::DISABLED));
  EXPECT_FALSE(user_data->HasUnsubmittedQuery());

  // `ClearFiles()` only drops files and tabs, so text typed in the AIM input
  // plate still counts as unsubmitted input.
  EXPECT_TRUE(send_input_plate_state(OnInputPlateStateChanged::COMPOSING));
  user_data->ClearFiles();
  EXPECT_TRUE(user_data->HasUnsubmittedQuery());

  // `ClearInputPlateState()` also resets the AIM input plate unsubmitted state.
  user_data->ClearInputPlateState();
  EXPECT_FALSE(user_data->HasUnsubmittedQuery());
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       UpdateContextState_AutoAttachedTabSetsHasExplicitContextFalse) {
  ui::UnownedUserDataHost unowned_user_data_host;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_window;
  ON_CALL(mock_browser_window, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(unowned_user_data_host));
  testing::NiceMock<MockTabListInterface> mock_tab_list;
  ui::ScopedUnownedUserData<TabListInterface> tab_list_registration(
      unowned_user_data_host, mock_tab_list);
  testing::NiceMock<MockContextualTasksPanelController> mock_panel_controller(
      &mock_browser_window);
  ON_CALL(mock_panel_controller, IsPanelOpenForContextualTask())
      .WillByDefault(testing::Return(true));
  ON_CALL(mock_panel_controller, GetActiveWebContents())
      .WillByDefault(testing::Return(web_contents_.get()));
  ON_CALL(mock_panel_controller, GetPanelWebContentsList())
      .WillByDefault(testing::Return(
          std::vector<content::WebContents*>{web_contents_.get()}));
  webui::SetBrowserWindowInterface(web_contents_, &mock_browser_window);

  content::WebContents* active_contents =
      web_contents_factory_->CreateWebContents(profile_.get());
  sessions::SessionTabHelper::CreateForWebContents(active_contents,
                                                   base::NullCallback());
  const GURL active_url("https://example.com/auto-tab");
  content::WebContentsTester::For(active_contents)
      ->NavigateAndCommit(active_url);
  content::WebContentsTester::For(active_contents)->SetTitle(u"Auto Tab");

  tabs::MockTabInterface mock_active_tab;
  ON_CALL(mock_active_tab, GetContents())
      .WillByDefault(testing::Return(active_contents));
  ON_CALL(mock_active_tab, GetBrowserWindowInterface())
      .WillByDefault(testing::Return(&mock_browser_window));
  std::vector<tabs::TabInterface*> all_tabs = {&mock_active_tab};
  ON_CALL(mock_tab_list, GetActiveTab())
      .WillByDefault(testing::Return(&mock_active_tab));
  ON_CALL(mock_tab_list, GetAllTabs())
      .WillByDefault(testing::ReturnPointee(&all_tabs));

  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);

  std::vector<lens::ClientToSearchMessage::OnContextStateChanged>
      context_state_messages;
  user_data->SetSearchMessageDispatcherForTesting(base::BindLambdaForTesting(
      [&context_state_messages](const lens::ClientToSearchMessage& message) {
        if (message.has_on_context_state_changed()) {
          context_state_messages.push_back(message.on_context_state_changed());
        }
      }));

  // 1. Auto-attaching the active tab on handshake emits a single
  // `OnContextStateChanged` message with `CONTEXT_STATE_READY`,
  // `INPUT_TYPE_BROWSER_TAB`, and `has_explicit_context = false` (with no
  // transient `has_explicit_context = true` during `AddPendingDelayedTab`).
  user_data->OnHandshakeComplete();
  ASSERT_EQ(context_state_messages.size(), 1u);
  EXPECT_EQ(
      context_state_messages.back().context_state(),
      lens::ClientToSearchMessage::OnContextStateChanged::CONTEXT_STATE_READY);
  EXPECT_THAT(context_state_messages.back().input_types(),
              testing::ElementsAre(omnibox::INPUT_TYPE_BROWSER_TAB));
  EXPECT_TRUE(context_state_messages.back().has_has_explicit_context());
  EXPECT_FALSE(context_state_messages.back().has_explicit_context());
  EXPECT_FALSE(user_data->HasUnsubmittedQuery());

  // 2. Mounting a Lens region crop alongside the auto-attached tab sets
  // `has_explicit_context = true`, and removing the Lens crop transitions back
  // to `has_explicit_context = false` while preserving `CONTEXT_STATE_READY`
  // and `INPUT_TYPE_BROWSER_TAB`.
  context_state_messages.clear();
  user_data->OnLensThumbnailCreated("data:image/png;base64,crop");
  ASSERT_EQ(context_state_messages.size(), 1u);
  EXPECT_EQ(
      context_state_messages.back().context_state(),
      lens::ClientToSearchMessage::OnContextStateChanged::CONTEXT_STATE_READY);
  EXPECT_THAT(context_state_messages.back().input_types(),
              testing::ElementsAre(omnibox::INPUT_TYPE_LENS_IMAGE,
                                   omnibox::INPUT_TYPE_BROWSER_TAB));
  EXPECT_TRUE(context_state_messages.back().has_explicit_context());
  EXPECT_TRUE(user_data->HasUnsubmittedQuery());

  context_state_messages.clear();
  user_data->RemoveLensCrop();
  ASSERT_EQ(context_state_messages.size(), 1u);
  EXPECT_EQ(
      context_state_messages.back().context_state(),
      lens::ClientToSearchMessage::OnContextStateChanged::CONTEXT_STATE_READY);
  EXPECT_THAT(context_state_messages.back().input_types(),
              testing::ElementsAre(omnibox::INPUT_TYPE_BROWSER_TAB));
  EXPECT_TRUE(context_state_messages.back().has_has_explicit_context());
  EXPECT_FALSE(context_state_messages.back().has_explicit_context());
  EXPECT_FALSE(user_data->HasUnsubmittedQuery());

  // 3. Attaching a manual tab sets `has_explicit_context = true`; if that
  // manual upload fails, only the auto-attached tab remains valid, so
  // `has_explicit_context` resets to `false`.
  context_state_messages.clear();
  const base::UnguessableToken manual_token = base::UnguessableToken::Create();
  user_data->OnTabContextUploadStarted(manual_token);
  mock_handle->GetUploadedContextTokensForTesting().push_back(manual_token);
  mock_handle->AttachTabPendingUpload(
      manual_token, SessionID::FromSerializedValue(99),
      GURL("https://example.com/manual"), "Manual");
  ASSERT_EQ(context_state_messages.size(), 1u);
  EXPECT_EQ(context_state_messages.back().context_state(),
            lens::ClientToSearchMessage::OnContextStateChanged::
                CONTEXT_STATE_UPLOADING);
  EXPECT_THAT(context_state_messages.back().input_types(),
              testing::ElementsAre(omnibox::INPUT_TYPE_BROWSER_TAB,
                                   omnibox::INPUT_TYPE_BROWSER_TAB));
  EXPECT_TRUE(context_state_messages.back().has_explicit_context());

  context_state_messages.clear();
  user_data->OnContextUploadStatusChanged(
      manual_token, lens::MimeType::kAnnotatedPageContent,
      contextual_search::ContextUploadStatus::kValidationFailed, std::nullopt);
  ASSERT_EQ(context_state_messages.size(), 1u);
  EXPECT_EQ(
      context_state_messages.back().context_state(),
      lens::ClientToSearchMessage::OnContextStateChanged::CONTEXT_STATE_READY);
  EXPECT_THAT(context_state_messages.back().input_types(),
              testing::ElementsAre(omnibox::INPUT_TYPE_BROWSER_TAB));
  EXPECT_FALSE(context_state_messages.back().has_explicit_context());

  // 4. Removing the remaining auto-attached tab transitions to
  // `CONTEXT_STATE_NONE` with empty `input_types` and
  // `has_explicit_context = false`.
  mock_handle->RemoveUploadedContextToken(manual_token);
  context_state_messages.clear();
  user_data->RemoveImplicitTabContext();
  ASSERT_EQ(context_state_messages.size(), 1u);
  EXPECT_EQ(
      context_state_messages.back().context_state(),
      lens::ClientToSearchMessage::OnContextStateChanged::CONTEXT_STATE_NONE);
  EXPECT_THAT(context_state_messages.back().input_types(), testing::IsEmpty());
  EXPECT_TRUE(context_state_messages.back().has_has_explicit_context());
  EXPECT_FALSE(context_state_messages.back().has_explicit_context());

  user_data->SetSearchMessageDispatcherForTesting(base::NullCallback());
  webui::SetBrowserWindowInterface(web_contents_, nullptr);
}

TEST_F(
    ContextualTasksWebContentsUserDataTest,
    UpdateContextState_ManualTabPromotionAndTabPickerSetsHasExplicitContextTrue) {
  ui::UnownedUserDataHost unowned_user_data_host;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_window;
  ON_CALL(mock_browser_window, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(unowned_user_data_host));
  testing::NiceMock<MockTabListInterface> mock_tab_list;
  ui::ScopedUnownedUserData<TabListInterface> tab_list_registration(
      unowned_user_data_host, mock_tab_list);
  testing::NiceMock<MockContextualTasksPanelController> mock_panel_controller(
      &mock_browser_window);
  ON_CALL(mock_panel_controller, IsPanelOpenForContextualTask())
      .WillByDefault(testing::Return(true));
  ON_CALL(mock_panel_controller, GetActiveWebContents())
      .WillByDefault(testing::Return(web_contents_.get()));
  ON_CALL(mock_panel_controller, GetPanelWebContentsList())
      .WillByDefault(testing::Return(
          std::vector<content::WebContents*>{web_contents_.get()}));
  webui::SetBrowserWindowInterface(web_contents_, &mock_browser_window);

  content::WebContents* active_contents =
      web_contents_factory_->CreateWebContents(profile_.get());
  sessions::SessionTabHelper::CreateForWebContents(active_contents,
                                                   base::NullCallback());
  const GURL active_url("https://example.com/active");
  content::WebContentsTester::For(active_contents)
      ->NavigateAndCommit(active_url);
  content::WebContentsTester::For(active_contents)->SetTitle(u"Active Tab");
  const SessionID active_session_id =
      sessions::SessionTabHelper::IdForTab(active_contents);

  tabs::MockTabInterface mock_active_tab;
  ON_CALL(mock_active_tab, GetContents())
      .WillByDefault(testing::Return(active_contents));
  ON_CALL(mock_active_tab, GetBrowserWindowInterface())
      .WillByDefault(testing::Return(&mock_browser_window));
  std::vector<tabs::TabInterface*> all_tabs = {&mock_active_tab};
  ON_CALL(mock_tab_list, GetActiveTab())
      .WillByDefault(testing::Return(&mock_active_tab));
  ON_CALL(mock_tab_list, GetAllTabs())
      .WillByDefault(testing::ReturnPointee(&all_tabs));

  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);

  std::vector<lens::ClientToSearchMessage::OnContextStateChanged>
      context_state_messages;
  user_data->SetSearchMessageDispatcherForTesting(base::BindLambdaForTesting(
      [&context_state_messages](const lens::ClientToSearchMessage& message) {
        if (message.has_on_context_state_changed()) {
          context_state_messages.push_back(message.on_context_state_changed());
        }
      }));

  // 1. Start with the active tab auto-attached (`has_explicit_context =
  // false`).
  user_data->OnHandshakeComplete();
  ASSERT_EQ(context_state_messages.size(), 1u);
  EXPECT_EQ(
      context_state_messages.back().context_state(),
      lens::ClientToSearchMessage::OnContextStateChanged::CONTEXT_STATE_READY);
  EXPECT_THAT(context_state_messages.back().input_types(),
              testing::ElementsAre(omnibox::INPUT_TYPE_BROWSER_TAB));
  EXPECT_FALSE(context_state_messages.back().has_explicit_context());

  // 2. Promoting the auto-attached tab via `OnManualTabContextAdded` flips
  // `has_explicit_context` to `true` immediately.
  context_state_messages.clear();
  user_data->OnManualTabContextAdded(active_url, active_session_id);
  ASSERT_EQ(context_state_messages.size(), 1u);
  EXPECT_EQ(
      context_state_messages.back().context_state(),
      lens::ClientToSearchMessage::OnContextStateChanged::CONTEXT_STATE_READY);
  EXPECT_THAT(context_state_messages.back().input_types(),
              testing::ElementsAre(omnibox::INPUT_TYPE_BROWSER_TAB));
  EXPECT_TRUE(context_state_messages.back().has_explicit_context());
  EXPECT_TRUE(user_data->HasUnsubmittedQuery());

  // 3. Clearing files returns to `CONTEXT_STATE_NONE` with
  // `has_explicit_context = false`.
  context_state_messages.clear();
  user_data->ClearFiles();
  ASSERT_EQ(context_state_messages.size(), 1u);
  EXPECT_EQ(
      context_state_messages.back().context_state(),
      lens::ClientToSearchMessage::OnContextStateChanged::CONTEXT_STATE_NONE);
  EXPECT_THAT(context_state_messages.back().input_types(), testing::IsEmpty());
  EXPECT_FALSE(context_state_messages.back().has_explicit_context());

  // 4. Re-attach the auto-suggested tab (`has_explicit_context = false`), then
  // run the tab-picker replacement flow (`OnManualTabContextAdded`, delete the
  // delayed token, attach the uploading manual token, and complete the upload).
  context_state_messages.clear();
  user_data->UpdateImplicitTabContext();
  ASSERT_EQ(context_state_messages.size(), 1u);
  EXPECT_FALSE(context_state_messages.back().has_explicit_context());
  ASSERT_EQ(user_data->GetSelectedTabs().size(), 1u);
  const base::UnguessableToken delayed_token =
      user_data->GetSelectedTabs()[0].context_token;

  user_data->OnManualTabContextAdded(active_url, active_session_id);
  user_data->OnTabContextRemoved(delayed_token);
  mock_handle->DeleteTabContext(delayed_token);

  context_state_messages.clear();
  const base::UnguessableToken manual_token = base::UnguessableToken::Create();
  user_data->OnTabContextUploadStarted(manual_token);
  mock_handle->GetUploadedContextTokensForTesting().push_back(manual_token);
  mock_handle->AttachTabPendingUpload(manual_token, active_session_id,
                                      active_url, "Active Tab");
  ASSERT_EQ(context_state_messages.size(), 1u);
  EXPECT_EQ(context_state_messages.back().context_state(),
            lens::ClientToSearchMessage::OnContextStateChanged::
                CONTEXT_STATE_UPLOADING);
  EXPECT_THAT(context_state_messages.back().input_types(),
              testing::ElementsAre(omnibox::INPUT_TYPE_BROWSER_TAB));
  EXPECT_TRUE(context_state_messages.back().has_explicit_context());

  context_state_messages.clear();
  user_data->OnContextUploadStatusChanged(
      manual_token, lens::MimeType::kAnnotatedPageContent,
      contextual_search::ContextUploadStatus::kUploadSuccessful, std::nullopt);
  ASSERT_EQ(context_state_messages.size(), 1u);
  EXPECT_EQ(
      context_state_messages.back().context_state(),
      lens::ClientToSearchMessage::OnContextStateChanged::CONTEXT_STATE_READY);
  EXPECT_THAT(context_state_messages.back().input_types(),
              testing::ElementsAre(omnibox::INPUT_TYPE_BROWSER_TAB));
  EXPECT_TRUE(context_state_messages.back().has_explicit_context());

  // Removing the manual tab resets to `CONTEXT_STATE_NONE` with
  // `has_explicit_context = false`.
  context_state_messages.clear();
  user_data->DeleteContext(manual_token);
  ASSERT_EQ(context_state_messages.size(), 1u);
  EXPECT_EQ(
      context_state_messages.back().context_state(),
      lens::ClientToSearchMessage::OnContextStateChanged::CONTEXT_STATE_NONE);
  EXPECT_THAT(context_state_messages.back().input_types(), testing::IsEmpty());
  EXPECT_FALSE(context_state_messages.back().has_explicit_context());

  user_data->SetSearchMessageDispatcherForTesting(base::NullCallback());
  webui::SetBrowserWindowInterface(web_contents_, nullptr);
}

TEST_F(
    ContextualTasksWebContentsUserDataTest,
    UpdateImplicitTabContext_TabSwitchWithTitleChangeKeepsRestoredTabsAndUnderline) {
  base::test::ScopedFeatureList feature_list{kContextualTasksContextLibrary};
  InstallFakeUiService(profile_.get());
  content::WebContentsTester::For(web_contents_)
      ->NavigateAndCommit(GURL("https://www.google.com/search?udm=50"));

  ui::UnownedUserDataHost unowned_user_data_host;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_window;
  ON_CALL(mock_browser_window, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(unowned_user_data_host));
  testing::NiceMock<MockTabListInterface> mock_tab_list;
  ui::ScopedUnownedUserData<TabListInterface> tab_list_registration(
      unowned_user_data_host, mock_tab_list);
  testing::NiceMock<MockActiveTaskContextProvider>
      mock_active_task_context_provider;
  ui::ScopedUnownedUserData<ActiveTaskContextProvider>
      active_task_context_provider_registration(
          unowned_user_data_host, mock_active_task_context_provider);
  testing::NiceMock<MockContextualTasksPanelController> mock_panel_controller(
      &mock_browser_window);
  ON_CALL(mock_panel_controller, IsPanelOpenForContextualTask())
      .WillByDefault(testing::Return(true));
  ON_CALL(mock_panel_controller, GetActiveWebContents())
      .WillByDefault(testing::Return(web_contents_.get()));
  ON_CALL(mock_panel_controller, GetPanelWebContentsList())
      .WillByDefault(testing::Return(
          std::vector<content::WebContents*>{web_contents_.get()}));
  webui::SetBrowserWindowInterface(web_contents_, &mock_browser_window);

  content::WebContents* giant_panda_contents =
      web_contents_factory_->CreateWebContents(profile_.get());
  sessions::SessionTabHelper::CreateForWebContents(giant_panda_contents,
                                                   base::NullCallback());
  const GURL giant_panda_url("https://en.wikipedia.org/wiki/Giant_panda");
  content::WebContentsTester::For(giant_panda_contents)
      ->NavigateAndCommit(giant_panda_url);
  content::WebContentsTester::For(giant_panda_contents)
      ->SetTitle(u"Giant panda - Wikipedia");
  const SessionID giant_panda_id =
      sessions::SessionTabHelper::IdForTab(giant_panda_contents);

  content::WebContents* red_panda_contents =
      web_contents_factory_->CreateWebContents(profile_.get());
  sessions::SessionTabHelper::CreateForWebContents(red_panda_contents,
                                                   base::NullCallback());
  const GURL red_panda_url("https://en.wikipedia.org/wiki/Red_panda");
  content::WebContentsTester::For(red_panda_contents)
      ->NavigateAndCommit(red_panda_url);
  content::WebContentsTester::For(red_panda_contents)
      ->SetTitle(u"Red panda - Wikipedia");
  const SessionID red_panda_id =
      sessions::SessionTabHelper::IdForTab(red_panda_contents);

  tabs::MockTabInterface giant_panda_tab;
  ON_CALL(giant_panda_tab, GetContents())
      .WillByDefault(testing::Return(giant_panda_contents));
  ON_CALL(giant_panda_tab, GetBrowserWindowInterface())
      .WillByDefault(testing::Return(&mock_browser_window));

  tabs::MockTabInterface red_panda_tab;
  ON_CALL(red_panda_tab, GetContents())
      .WillByDefault(testing::Return(red_panda_contents));
  ON_CALL(red_panda_tab, GetBrowserWindowInterface())
      .WillByDefault(testing::Return(&mock_browser_window));

  std::vector<tabs::TabInterface*> all_tabs = {&giant_panda_tab,
                                               &red_panda_tab};
  tabs::TabInterface* active_tab = &giant_panda_tab;
  ON_CALL(mock_tab_list, GetActiveTab()).WillByDefault([&active_tab]() {
    return active_tab;
  });
  ON_CALL(mock_tab_list, GetAllTabs())
      .WillByDefault(testing::ReturnPointee(&all_tabs));

  auto* search_service =
      ContextualSearchServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(search_service, nullptr);
  auto session_handle = search_service->CreateSessionForTesting(
      std::make_unique<testing::NiceMock<
          contextual_search::MockContextualSearchContextController>>(),
      nullptr);
  session_handle->CheckSearchContentSharingSettings(profile_->GetPrefs());
  auto* real_handle = session_handle.get();
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  user_data->OnHandshakeComplete();

  lens::SearchToClientMessage page_changed_msg;
  page_changed_msg.mutable_on_page_changed()->set_is_zero_state(false);
  std::vector<uint8_t> page_changed_bytes(page_changed_msg.ByteSizeLong());
  page_changed_msg.SerializeToArray(page_changed_bytes.data(),
                                    page_changed_bytes.size());
  ASSERT_TRUE(user_data->OnSearchMessageReceived(page_changed_bytes));

  // Restore both tabs with server-normalized titles that differ from the live
  // WebContents titles.
  lens::SearchToClientMessage message;
  auto* update = message.mutable_update_thread_context_library();
  auto* tab1_ctx = update->add_contexts();
  tab1_ctx->set_context_id(101);
  tab1_ctx->set_has_chrome_tab_data(true);
  tab1_ctx->mutable_webpage()->set_url(giant_panda_url.spec());
  tab1_ctx->mutable_webpage()->set_title("Giant panda");

  auto* tab2_ctx = update->add_contexts();
  tab2_ctx->set_context_id(102);
  tab2_ctx->set_has_chrome_tab_data(true);
  tab2_ctx->mutable_webpage()->set_url(red_panda_url.spec());
  tab2_ctx->mutable_webpage()->set_title("Red panda");

  std::vector<uint8_t> bytes(message.ByteSizeLong());
  message.SerializeToArray(bytes.data(), bytes.size());
  ASSERT_TRUE(user_data->OnSearchMessageReceived(bytes));

  ASSERT_EQ(real_handle->GetTabContextState().restored.size(), 2u);
  EXPECT_EQ(real_handle->GetTabContextState().restored[0].tab_id,
            giant_panda_id);
  EXPECT_EQ(real_handle->GetTabContextState().restored[1].tab_id, red_panda_id);
  EXPECT_TRUE(real_handle->GetTabContextState().attached.empty());

  // Switching to the Red panda tab (even after a dynamic title change) and
  // back to Giant panda must not remove tab underlines, evict restored context,
  // or demote either tab to an ephemeral `implicit_tab_`.
  EXPECT_CALL(mock_active_task_context_provider,
              RemoveLocalTabUnderline(testing::_, testing::_))
      .Times(0);
  content::WebContentsTester::For(red_panda_contents)
      ->SetTitle(u"Red panda (updated) - Wikipedia");
  active_tab = &red_panda_tab;
  user_data->UpdateImplicitTabContext();
  EXPECT_EQ(real_handle->GetTabContextState().restored.size(), 2u);
  EXPECT_TRUE(real_handle->GetTabContextState().attached.empty());

  active_tab = &giant_panda_tab;
  user_data->UpdateImplicitTabContext();
  ASSERT_EQ(real_handle->GetTabContextState().restored.size(), 2u);
  EXPECT_EQ(real_handle->GetTabContextState().restored[0].tab_id,
            giant_panda_id);
  EXPECT_EQ(real_handle->GetTabContextState().restored[1].tab_id, red_panda_id);
  EXPECT_TRUE(real_handle->GetTabContextState().attached.empty());

  webui::SetBrowserWindowInterface(web_contents_, nullptr);
}

TEST_F(
    ContextualTasksWebContentsUserDataTest,
    OnContextLibraryStateChanged_RestoredThreadsDeduplicateAndSkipClosedOrDeselected) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {kContextualTasksRearchitecture, kContextualTasksContextLibrary}, {});
  InstallFakeUiService(profile_.get());
  content::WebContentsTester::For(web_contents_)
      ->NavigateAndCommit(GURL("https://www.google.com/search?udm=50"));

  ui::UnownedUserDataHost unowned_user_data_host;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_window;
  ON_CALL(mock_browser_window, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(unowned_user_data_host));
  testing::NiceMock<MockTabListInterface> mock_tab_list;
  ui::ScopedUnownedUserData<TabListInterface> tab_list_registration(
      unowned_user_data_host, mock_tab_list);

  auto make_open_tab = [&](const GURL& url, const std::u16string& title,
                           tabs::MockTabInterface& mock_tab) -> SessionID {
    content::WebContents* contents =
        web_contents_factory_->CreateWebContents(profile_.get());
    sessions::SessionTabHelper::CreateForWebContents(contents,
                                                     base::NullCallback());
    content::WebContentsTester::For(contents)->NavigateAndCommit(url);
    content::WebContentsTester::For(contents)->SetTitle(title);
    ON_CALL(mock_tab, GetContents()).WillByDefault(testing::Return(contents));
    ON_CALL(mock_tab, GetURL()).WillByDefault(testing::Return(url));
    ON_CALL(mock_tab, GetTitle()).WillByDefault(testing::Return(title));
    ON_CALL(mock_tab, GetBrowserWindowInterface())
        .WillByDefault(testing::Return(&mock_browser_window));
    return sessions::SessionTabHelper::IdForTab(contents);
  };

  const GURL url_a("https://example.com/tab-a");
  const GURL url_b("https://example.com/tab-b");
  const GURL url_c("https://example.com/tab-c-deselected");
  const GURL url_closed("https://example.com/closed-tab");

  tabs::MockTabInterface mock_tab_a;
  tabs::MockTabInterface mock_tab_b;
  tabs::MockTabInterface mock_tab_c;
  const SessionID session_a = make_open_tab(url_a, u"Tab A", mock_tab_a);
  make_open_tab(url_b, u"Tab B", mock_tab_b);
  const SessionID session_c = make_open_tab(url_c, u"Tab C", mock_tab_c);

  std::vector<tabs::TabInterface*> all_tabs = {&mock_tab_a, &mock_tab_b,
                                               &mock_tab_c};
  ON_CALL(mock_tab_list, GetAllTabs())
      .WillByDefault(testing::ReturnPointee(&all_tabs));
  webui::SetBrowserWindowInterface(web_contents_, &mock_browser_window);

  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();
  mock_handle->AddDeselectedTab(session_c, url_c, "Tab C");
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle), nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  user_data->OnHandshakeComplete();

  std::vector<int32_t> reported_tab_counts;
  user_data->SetSearchMessageDispatcherForTesting(base::BindLambdaForTesting(
      [&](const lens::ClientToSearchMessage& message) {
        if (message.has_on_context_library_state_changed()) {
          reported_tab_counts.push_back(
              message.on_context_library_state_changed().tab_count());
        }
      }));

  // Restoring a thread with 2 open non-deselected tabs, a duplicate of Tab B's
  // URL, a closed tab, and a deselected tab reports `tab_count = 2`.
  lens::SearchToClientMessage::UpdateThreadContextLibrary update;
  auto add_webpage = [&](int64_t context_id, const GURL& url,
                         const std::string& title) {
    auto* ctx = update.add_contexts();
    ctx->set_context_id(context_id);
    ctx->set_has_chrome_tab_data(true);
    ctx->mutable_webpage()->set_url(url.spec());
    ctx->mutable_webpage()->set_title(title);
  };
  add_webpage(101, url_a, "Tab A");
  add_webpage(102, url_b, "Tab B");
  add_webpage(103, url_b, "Tab B Duplicate");
  add_webpage(104, url_closed, "Closed Tab");
  add_webpage(105, url_c, "Tab C");

  user_data->HandleThreadContextLibraryUpdateFromAim(update);
  EXPECT_THAT(reported_tab_counts, testing::ElementsAre(2));
  EXPECT_EQ(user_data->GetContextLibraryTabCount(), 2);

  // Also attaching `session_a` in the same session deduplicates against the
  // restored entry for `session_a`, keeping `tab_count = 2`.
  reported_tab_counts.clear();
  mock_handle->AddPendingDelayedTab(session_a, url_a, "Tab A");
  EXPECT_TRUE(reported_tab_counts.empty());
  EXPECT_EQ(user_data->GetContextLibraryTabCount(), 2);

  // Deselecting Tab B reduces the displayed count from 2 to 1.
  user_data->DeleteTabContext(mock_tab_b.GetHandle());
  EXPECT_THAT(reported_tab_counts, testing::ElementsAre(1));
  EXPECT_EQ(user_data->GetContextLibraryTabCount(), 1);

  // Verify `GetContextLibraryTabs()` skips missing `tab_id` and deselected
  // restored entries even when present in `TabContextState`.
  contextual_search::TabContextState synthetic_state;
  contextual_search::TabInfo missing_id_tab;
  missing_id_tab.url = GURL("https://example.com/missing-id");
  synthetic_state.restored.push_back(std::move(missing_id_tab));
  contextual_search::TabInfo deselected_restored_tab;
  deselected_restored_tab.tab_id = session_c;
  deselected_restored_tab.url = url_c;
  deselected_restored_tab.title = "Tab C";
  synthetic_state.restored.push_back(std::move(deselected_restored_tab));
  synthetic_state.deselected[session_c] = {url_c, "Tab C"};
  EXPECT_TRUE(
      user_data->GetContextLibraryTabs(synthetic_state, /*uploaded_tokens=*/{})
          .empty());

  user_data->SetSearchMessageDispatcherForTesting(base::NullCallback());
  webui::SetBrowserWindowInterface(web_contents_, nullptr);
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       OnContextLibraryStateChanged_SelectionAndDeselectionTransitions) {
  base::test::ScopedFeatureList feature_list{kContextualTasksRearchitecture};

  auto mock_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* session_handle = mock_handle.get();
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(mock_handle), nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  user_data->OnHandshakeComplete();

  std::vector<int32_t> reported_tab_counts;
  user_data->SetSearchMessageDispatcherForTesting(base::BindLambdaForTesting(
      [&](const lens::ClientToSearchMessage& message) {
        if (message.has_on_context_library_state_changed()) {
          reported_tab_counts.push_back(
              message.on_context_library_state_changed().tab_count());
        }
      }));

  // 0 -> 1 -> 2.
  const base::UnguessableToken token1 = base::UnguessableToken::Create();
  session_handle->GetUploadedContextTokensForTesting().push_back(token1);
  session_handle->AttachTabPendingUpload(
      token1, SessionID::FromSerializedValue(1), GURL("https://example.com/1"),
      "Tab 1");
  user_data->RecordTabIdMapping(tabs::TabHandle(101),
                                SessionID::FromSerializedValue(1));

  const base::UnguessableToken token2 = base::UnguessableToken::Create();
  session_handle->GetUploadedContextTokensForTesting().push_back(token2);
  session_handle->AttachTabPendingUpload(
      token2, SessionID::FromSerializedValue(2), GURL("https://example.com/2"),
      "Tab 2");
  user_data->RecordTabIdMapping(tabs::TabHandle(102),
                                SessionID::FromSerializedValue(2));

  // Repeating identical tab updates should not emit duplicate events.
  session_handle->AttachTabPendingUpload(
      token2, SessionID::FromSerializedValue(2), GURL("https://example.com/2"),
      "Tab 2");

  // 2 -> 1 -> 0 via deselection/removal.
  user_data->DeleteTabContext(tabs::TabHandle(102));
  session_handle->RemoveUploadedContextToken(token1);

  EXPECT_THAT(reported_tab_counts, testing::ElementsAre(1, 2, 1, 0));
  EXPECT_EQ(user_data->GetContextLibraryTabCount(), 0);
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       OnContextLibraryStateChanged_PersistsAfterQuerySubmission) {
  base::test::ScopedFeatureList feature_list{kContextualTasksRearchitecture};

  std::vector<contextual_search::FileInfo> uploaded_files;
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_context_controller;
  ON_CALL(mock_context_controller, GetFileInfo(testing::_))
      .WillByDefault([&uploaded_files](const base::UnguessableToken& id)
                         -> const contextual_search::FileInfo* {
        for (const auto& info : uploaded_files) {
          if (info.file_token == id) {
            return &info;
          }
        }
        return nullptr;
      });
  auto mock_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* session_handle = mock_handle.get();
  ON_CALL(*session_handle, search_session_id())
      .WillByDefault(testing::Return("submit_persist_session"));
  ON_CALL(*session_handle, GetController())
      .WillByDefault(testing::Return(&mock_context_controller));
  ON_CALL(*session_handle, GetUploadedContextFileInfos())
      .WillByDefault(testing::ReturnPointee(&uploaded_files));

  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(mock_handle), nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  user_data->OnHandshakeComplete();

  std::vector<int32_t> reported_tab_counts;
  bool saw_context_state_none = false;
  user_data->SetSearchMessageDispatcherForTesting(base::BindLambdaForTesting(
      [&](const lens::ClientToSearchMessage& message) {
        if (message.has_on_context_library_state_changed()) {
          reported_tab_counts.push_back(
              message.on_context_library_state_changed().tab_count());
        }
        if (message.has_on_context_state_changed() &&
            message.on_context_state_changed().context_state() ==
                lens::ClientToSearchMessage::OnContextStateChanged::
                    CONTEXT_STATE_NONE) {
          saw_context_state_none = true;
        }
      }));

  // Attach Tab 1 -> count is 1.
  const base::UnguessableToken token1 = base::UnguessableToken::Create();
  session_handle->GetUploadedContextTokensForTesting().push_back(token1);
  session_handle->AttachTabPendingUpload(
      token1, SessionID::FromSerializedValue(1), GURL("https://example.com/1"),
      "Tab 1");
  user_data->RecordTabIdMapping(tabs::TabHandle(101),
                                SessionID::FromSerializedValue(1));

  contextual_search::FileInfo file1;
  file1.file_token = token1;
  file1.tab_session_id = SessionID::FromSerializedValue(1);
  lens::LensOverlayRequestId req1;
  req1.set_context_id(101);
  file1.request_id = req1;
  file1.upload_status =
      contextual_search::ContextUploadStatus::kUploadSuccessful;
  uploaded_files.push_back(file1);

  ASSERT_THAT(reported_tab_counts, testing::ElementsAre(1));
  reported_tab_counts.clear();

  // Submitting resets `OnContextStateChanged` to NONE, while keeping Tab 1
  // persisted in the context library so count remains 1 (no `0` emitted).
  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  user_data->HandleOnSubmitQueryRequest("first query");
  EXPECT_TRUE(saw_context_state_none);
  EXPECT_TRUE(reported_tab_counts.empty());
  EXPECT_EQ(user_data->GetContextLibraryTabCount(), 1);

  // Attaching Tab 2 while Tab 1 is persisted increases count to 2.
  const base::UnguessableToken token2 = base::UnguessableToken::Create();
  session_handle->GetUploadedContextTokensForTesting().push_back(token2);
  session_handle->AttachTabPendingUpload(
      token2, SessionID::FromSerializedValue(2), GURL("https://example.com/2"),
      "Tab 2");
  EXPECT_THAT(reported_tab_counts, testing::ElementsAre(2));

  // Deselecting persisted Tab 1 decreases count from 2 to 1.
  user_data->DeleteTabContext(tabs::TabHandle(101));
  EXPECT_THAT(reported_tab_counts, testing::ElementsAre(2, 1));
  EXPECT_EQ(user_data->GetContextLibraryTabCount(), 1);
  ON_CALL(*session_handle, GetController())
      .WillByDefault(testing::Return(nullptr));
}

TEST_F(
    ContextualTasksWebContentsUserDataTest,
    OnContextLibraryStateChanged_ResetsOnClearPageChangeTabCloseAndSmartTabSharing) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{kContextualTasksForceEntryPointEligibility, {}},
       {kContextualTasksRearchitecture, {}},
       {kContextualTasksContextLibrary, {}},
       {kContextualTasksContext,
        {{kContextualTasksContextSmartTabSharing.name, "true"},
         {kContextualTasksContextSmartTabSharingRearchitecture.name, "true"}}}},
      {});

  auto mock_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* session_handle = mock_handle.get();
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(mock_handle), nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  user_data->OnHandshakeComplete();

  std::vector<int32_t> reported_tab_counts;
  bool saw_context_library_unmount = false;
  user_data->SetSearchMessageDispatcherForTesting(base::BindLambdaForTesting(
      [&](const lens::ClientToSearchMessage& message) {
        if (message.has_on_context_library_state_changed()) {
          reported_tab_counts.push_back(
              message.on_context_library_state_changed().tab_count());
        }
        if (message.has_inject_chrome_input() &&
            message.inject_chrome_input().input_type() ==
                lens::ClientToSearchMessage::InjectChromeInput::
                    CONTEXT_LIBRARY &&
            !message.inject_chrome_input().is_active()) {
          saw_context_library_unmount = true;
        }
      }));

  // 1. Attach 2 tabs and add 1 restored tab (`tab_count = 3`), then call
  // `ClearInputPlateState()` -> emits a single `0` without intermediate steps.
  session_handle->AddPendingDelayedTab(SessionID::FromSerializedValue(1),
                                       GURL("https://example.com/1"), "Tab 1");
  session_handle->AddPendingDelayedTab(SessionID::FromSerializedValue(2),
                                       GURL("https://example.com/2"), "Tab 2");
  contextual_search::TabInfo restored_tab;
  restored_tab.tab_id = SessionID::FromSerializedValue(3);
  restored_tab.url = GURL("https://example.com/3");
  restored_tab.title = "Tab 3";
  session_handle->SetRestoredTabs({restored_tab});
  ASSERT_THAT(reported_tab_counts, testing::ElementsAre(1, 2, 3));

  reported_tab_counts.clear();
  user_data->ClearInputPlateState();
  EXPECT_THAT(reported_tab_counts, testing::ElementsAre(0));

  // 2. Receiving `OnPageChanged(true)` clears input plate state and resets
  // `tab_count` to `0`.
  reported_tab_counts.clear();
  session_handle->AddPendingDelayedTab(SessionID::FromSerializedValue(1),
                                       GURL("https://example.com/1"), "Tab 1");
  ASSERT_THAT(reported_tab_counts, testing::ElementsAre(1));

  reported_tab_counts.clear();
  lens::SearchToClientMessage page_changed_msg;
  page_changed_msg.mutable_on_page_changed()->set_is_zero_state(true);
  std::vector<uint8_t> serialized_page_changed(page_changed_msg.ByteSizeLong());
  page_changed_msg.SerializeToArray(serialized_page_changed.data(),
                                    serialized_page_changed.size());
  EXPECT_TRUE(user_data->OnSearchMessageReceived(serialized_page_changed));
  EXPECT_THAT(reported_tab_counts, testing::ElementsAre(0));

  // 3. When `PreservePreStagedContext()` is set before `OnPageChanged(true)`,
  // the pre-staged tab is retained and its count is re-emitted.
  reported_tab_counts.clear();
  session_handle->AddPendingDelayedTab(SessionID::FromSerializedValue(1),
                                       GURL("https://example.com/1"), "Tab 1");
  ASSERT_THAT(reported_tab_counts, testing::ElementsAre(1));

  reported_tab_counts.clear();
  user_data->PreservePreStagedContext();
  EXPECT_TRUE(user_data->OnSearchMessageReceived(serialized_page_changed));
  EXPECT_THAT(reported_tab_counts, testing::ElementsAre(1));

  // 4. Closing the tab resets `tab_count` to `0`.
  reported_tab_counts.clear();
  EXPECT_TRUE(user_data->OnBrowserTabClosedOrNavigated(
      SessionID::FromSerializedValue(1), std::nullopt, std::nullopt));
  EXPECT_THAT(reported_tab_counts, testing::ElementsAre(0));

  // 5. Activating Smart Tab Sharing with 2 manual tabs emits a single `0`
  // while keeping `CONTEXT_LIBRARY` mounted.
  session_handle->AddPendingDelayedTab(SessionID::FromSerializedValue(10),
                                       GURL("https://example.com/10"),
                                       "Tab 10");
  session_handle->AddPendingDelayedTab(SessionID::FromSerializedValue(20),
                                       GURL("https://example.com/20"),
                                       "Tab 20");
  reported_tab_counts.clear();
  saw_context_library_unmount = false;
  user_data->SetSmartTabSharingActive(true);
  EXPECT_TRUE(user_data->IsSmartTabSharingActive());
  EXPECT_FALSE(saw_context_library_unmount);
  EXPECT_THAT(reported_tab_counts, testing::ElementsAre(0));
  EXPECT_EQ(user_data->GetContextLibraryTabCount(), 0);

  user_data->SetSmartTabSharingActive(false);

  // 6. Disabling tab content sharing reports `0` and emits no count updates.
  profile_->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kDisabled));
  reported_tab_counts.clear();
  session_handle->AddPendingDelayedTab(SessionID::FromSerializedValue(30),
                                       GURL("https://example.com/30"),
                                       "Tab 30");
  EXPECT_EQ(user_data->GetContextLibraryTabCount(), 0);
  EXPECT_TRUE(reported_tab_counts.empty());
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       TabIdMapping_TranslatesBetweenTabHandleAndSessionId) {
  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);

  // Each `TabHandle` has the same underlying value as the `SessionID` of the
  // other tab, so a lookup that mixed up the two ID spaces would return the
  // wrong tab.
  const tabs::TabHandle handle_a(7);
  const SessionID session_a = SessionID::FromSerializedValue(8);
  const tabs::TabHandle handle_b(8);
  const SessionID session_b = SessionID::FromSerializedValue(7);

  EXPECT_EQ(std::nullopt, user_data->GetSessionTabIdForTabHandle(handle_a));
  EXPECT_EQ(std::nullopt, user_data->GetTabHandleForSessionTabId(session_a));

  user_data->RecordTabIdMapping(handle_a, session_a);
  EXPECT_EQ(session_a, user_data->GetSessionTabIdForTabHandle(handle_a));
  EXPECT_EQ(handle_a, user_data->GetTabHandleForSessionTabId(session_a));
  EXPECT_EQ(std::nullopt, user_data->GetSessionTabIdForTabHandle(handle_b));
  EXPECT_EQ(std::nullopt, user_data->GetTabHandleForSessionTabId(session_b));

  user_data->RecordTabIdMapping(handle_b, session_b);
  EXPECT_EQ(session_a, user_data->GetSessionTabIdForTabHandle(handle_a));
  EXPECT_EQ(session_b, user_data->GetSessionTabIdForTabHandle(handle_b));
  EXPECT_EQ(handle_a, user_data->GetTabHandleForSessionTabId(session_a));
  EXPECT_EQ(handle_b, user_data->GetTabHandleForSessionTabId(session_b));

  // Without an open tab to scan, resolving a `SessionID` only consults the
  // recorded mappings.
  EXPECT_EQ(handle_b,
            user_data->ResolveAndRecordTabHandleForSessionTabId(session_b));
  EXPECT_EQ(std::nullopt, user_data->ResolveAndRecordTabHandleForSessionTabId(
                              SessionID::FromSerializedValue(9)));

  // Recording a `TabHandle` again replaces its `SessionID`.
  user_data->RecordTabIdMapping(handle_a, session_b);
  EXPECT_EQ(session_b, user_data->GetSessionTabIdForTabHandle(handle_a));
  EXPECT_EQ(std::nullopt, user_data->GetTabHandleForSessionTabId(session_a));
  EXPECT_EQ(2u, user_data->tab_handle_to_session_id().size());
}

class ContextualTasksWebContentsUserDataContextLibraryTabsTest
    : public ContextualTasksWebContentsUserDataTest {
 protected:
  void SetUp() override {
    ContextualTasksWebContentsUserDataTest::SetUp();
    auto mock_handle = std::make_unique<testing::NiceMock<
        contextual_search::MockContextualSearchSessionHandle>>();
    session_handle_ = mock_handle.get();
    ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
        ->SetTaskSession(std::nullopt, std::move(mock_handle), nullptr);
    user_data_ = ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
        web_contents_);
    ASSERT_NE(user_data_, nullptr);
    user_data_->OnHandshakeComplete();
  }

  void TearDown() override {
    session_handle_ = nullptr;
    user_data_ = nullptr;
    ContextualTasksWebContentsUserDataTest::TearDown();
  }

  std::vector<ContextLibraryTab> GetContextLibraryTabs() {
    return user_data_->GetContextLibraryTabs(
        session_handle_->GetTabContextState(), /*uploaded_tokens=*/{});
  }

  base::test::ScopedFeatureList feature_list_{kContextualTasksRearchitecture};
  raw_ptr<contextual_search::MockContextualSearchSessionHandle>
      session_handle_ = nullptr;
  raw_ptr<ContextualTasksWebContentsUserData> user_data_ = nullptr;
};

TEST_F(ContextualTasksWebContentsUserDataContextLibraryTabsTest,
       ReportsTabHandleAndSessionId) {
  const SessionID mapped_session_id = SessionID::FromSerializedValue(1);
  const tabs::TabHandle mapped_handle(101);
  const SessionID unmapped_session_id = SessionID::FromSerializedValue(2);
  user_data_->RecordTabIdMapping(mapped_handle, mapped_session_id);
  session_handle_->AddPendingDelayedTab(mapped_session_id,
                                        GURL("https://example.com/1"), "Tab 1");
  session_handle_->AddPendingDelayedTab(unmapped_session_id,
                                        GURL("https://example.com/2"), "Tab 2");

  const std::vector<ContextLibraryTab> tabs = GetContextLibraryTabs();
  // Attached tabs are listed newest first.
  ASSERT_EQ(2u, tabs.size());
  EXPECT_EQ(std::nullopt, tabs[0].tab_handle);
  EXPECT_EQ(unmapped_session_id, tabs[0].session_tab_id);
  EXPECT_EQ("Tab 2", tabs[0].title);
  EXPECT_EQ(unmapped_session_id.id(), tabs[0].GetMojoTabId());
  EXPECT_EQ(mapped_handle, tabs[1].tab_handle);
  EXPECT_EQ(mapped_session_id, tabs[1].session_tab_id);
  EXPECT_EQ("Tab 1", tabs[1].title);
  EXPECT_EQ(mapped_handle.raw_value(), tabs[1].GetMojoTabId());
}

TEST_F(ContextualTasksWebContentsUserDataContextLibraryTabsTest,
       DeduplicatesTabsWithoutTabHandleBySessionId) {
  // The tab is both attached and restored, at different URLs so that it is not
  // deduplicated by URL. It has no `TabHandle`.
  const SessionID session_id = SessionID::FromSerializedValue(2);
  contextual_search::TabInfo restored_tab;
  restored_tab.tab_id = session_id;
  restored_tab.url = GURL("https://example.com/restored");
  restored_tab.title = "Restored";
  session_handle_->SetRestoredTabs({restored_tab});
  session_handle_->AddPendingDelayedTab(
      session_id, GURL("https://example.com/attached"), "Attached");

  const std::vector<ContextLibraryTab> tabs = GetContextLibraryTabs();
  // The attached entry takes precedence over the restored one.
  ASSERT_EQ(1u, tabs.size());
  EXPECT_EQ(std::nullopt, tabs[0].tab_handle);
  EXPECT_EQ(session_id, tabs[0].session_tab_id);
  EXPECT_EQ("Attached", tabs[0].title);
}

// TODO(crbug.com/568858103): A tab without a `TabHandle` is sent to WebUI with
// its `SessionID` value, which can equal the `TabHandle` value of another tab.
// Only the first of the two tabs is listed, so that WebUI never receives two
// tabs with the same ID. Both should be listed once such tabs get an ID from a
// distinct space.
TEST_F(ContextualTasksWebContentsUserDataContextLibraryTabsTest,
       DropsTabWhoseSessionIdValueEqualsAnotherTabHandleValue) {
  const SessionID mapped_session_id = SessionID::FromSerializedValue(1);
  const tabs::TabHandle mapped_handle(2);
  const SessionID unmapped_session_id = SessionID::FromSerializedValue(2);
  ASSERT_EQ(mapped_handle.raw_value(), unmapped_session_id.id());
  user_data_->RecordTabIdMapping(mapped_handle, mapped_session_id);
  session_handle_->AddPendingDelayedTab(unmapped_session_id,
                                        GURL("https://example.com/2"), "Tab 2");
  session_handle_->AddPendingDelayedTab(mapped_session_id,
                                        GURL("https://example.com/1"), "Tab 1");

  const std::vector<ContextLibraryTab> tabs = GetContextLibraryTabs();
  // "Tab 1" is listed first, as it was attached last.
  ASSERT_EQ(1u, tabs.size());
  EXPECT_EQ(mapped_handle, tabs[0].tab_handle);
  EXPECT_EQ(mapped_session_id, tabs[0].session_tab_id);
  EXPECT_EQ("Tab 1", tabs[0].title);
}

TEST_F(ContextualTasksWebContentsUserDataTest, ContextLibraryTab_GetMojoTabId) {
  ContextLibraryTab tab;
  tab.session_tab_id = SessionID::FromSerializedValue(5);
  // Without a `TabHandle`, the tab is identified by its `SessionID` value.
  EXPECT_EQ(5, tab.GetMojoTabId());

  tab.tab_handle = tabs::TabHandle(9);
  EXPECT_EQ(9, tab.GetMojoTabId());
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       OnPageChanged_PreservePreStagedContextReEmitsContextState) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {kContextualTasksForceEntryPointEligibility,
       kContextualTasksRearchitecture, kContextualTasksContextLibrary,
       kContextualTasksTabBasedSuggestions},
      {});

  auto mock_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* session_handle = mock_handle.get();
  ON_CALL(*session_handle, search_session_id())
      .WillByDefault(testing::Return("prestaged_suggest_session"));
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(mock_handle), nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  user_data->OnHandshakeComplete();

  std::vector<int32_t> reported_tab_counts;
  std::vector<lens::ClientToSearchMessage::OnContextStateChanged>
      reported_context_states;
  std::vector<lens::ClientToSearchMessage::OnSuggestInputsChanged>
      reported_suggest_inputs;
  user_data->SetSearchMessageDispatcherForTesting(base::BindLambdaForTesting(
      [&](const lens::ClientToSearchMessage& message) {
        if (message.has_on_context_library_state_changed()) {
          reported_tab_counts.push_back(
              message.on_context_library_state_changed().tab_count());
        }
        if (message.has_on_context_state_changed()) {
          reported_context_states.push_back(message.on_context_state_changed());
        }
        if (message.has_on_suggest_inputs_changed()) {
          reported_suggest_inputs.push_back(
              message.on_suggest_inputs_changed());
        }
      }));

  // Stage an explicit uploading tab so `OnContextStateChanged` reports
  // `CONTEXT_STATE_UPLOADING` with `has_explicit_context = true`.
  const base::UnguessableToken token = base::UnguessableToken::Create();
  user_data->OnTabContextUploadStarted(token);
  session_handle->GetUploadedContextTokensForTesting().push_back(token);
  session_handle->AttachTabPendingUpload(
      token, SessionID::FromSerializedValue(42),
      GURL("https://example.com/page"), "Example Page");
  ASSERT_THAT(reported_tab_counts, testing::ElementsAre(1));
  ASSERT_FALSE(reported_context_states.empty());
  EXPECT_EQ(reported_context_states.back().context_state(),
            lens::ClientToSearchMessage::OnContextStateChanged::
                CONTEXT_STATE_UPLOADING);
  EXPECT_TRUE(reported_context_states.back().has_explicit_context());

  // `OnPageChanged(true)` with `PreservePreStagedContext()` preserves the
  // explicit upload and re-emits both tab count and context state.
  reported_tab_counts.clear();
  reported_context_states.clear();
  reported_suggest_inputs.clear();
  user_data->PreservePreStagedContext();
  lens::SearchToClientMessage page_changed_msg;
  page_changed_msg.mutable_on_page_changed()->set_is_zero_state(true);
  std::vector<uint8_t> serialized_page_changed(page_changed_msg.ByteSizeLong());
  page_changed_msg.SerializeToArray(serialized_page_changed.data(),
                                    serialized_page_changed.size());
  EXPECT_TRUE(user_data->OnSearchMessageReceived(serialized_page_changed));
  EXPECT_THAT(reported_tab_counts, testing::ElementsAre(1));
  ASSERT_EQ(reported_context_states.size(), 1u);
  EXPECT_EQ(reported_context_states[0].context_state(),
            lens::ClientToSearchMessage::OnContextStateChanged::
                CONTEXT_STATE_UPLOADING);
  EXPECT_TRUE(reported_context_states[0].has_explicit_context());
  EXPECT_THAT(reported_context_states[0].input_types(),
              testing::ElementsAre(omnibox::INPUT_TYPE_BROWSER_TAB));

  // Complete the upload, preserve again, and verify both `CONTEXT_STATE_READY`
  // and `OnSuggestInputsChanged` are re-emitted on `OnPageChanged(true)`.
  contextual_search::FileInfo uploaded_file;
  uploaded_file.file_token = token;
  lens::LensOverlayRequestId request_id;
  request_id.set_context_id(4242);
  uploaded_file.request_id = request_id;
  uploaded_file.upload_status =
      contextual_search::ContextUploadStatus::kUploadSuccessful;
  std::vector<contextual_search::FileInfo> uploaded_files = {uploaded_file};
  ON_CALL(*session_handle, GetUploadedContextFileInfos())
      .WillByDefault(testing::Return(uploaded_files));
  user_data->OnContextUploadStatusChanged(
      token, lens::MimeType::kHtml,
      contextual_search::ContextUploadStatus::kUploadSuccessful, std::nullopt);
  ASSERT_EQ(
      reported_context_states.back().context_state(),
      lens::ClientToSearchMessage::OnContextStateChanged::CONTEXT_STATE_READY);
  ASSERT_FALSE(reported_suggest_inputs.empty());
  ASSERT_EQ(reported_suggest_inputs.back().added_contexts_size(), 1);
  EXPECT_EQ(reported_suggest_inputs.back()
                .added_contexts(0)
                .request_id()
                .context_id(),
            4242);

  reported_tab_counts.clear();
  reported_context_states.clear();
  reported_suggest_inputs.clear();
  user_data->PreservePreStagedContext();
  EXPECT_TRUE(user_data->OnSearchMessageReceived(serialized_page_changed));
  EXPECT_THAT(reported_tab_counts, testing::ElementsAre(1));
  ASSERT_EQ(reported_context_states.size(), 1u);
  EXPECT_EQ(
      reported_context_states[0].context_state(),
      lens::ClientToSearchMessage::OnContextStateChanged::CONTEXT_STATE_READY);
  EXPECT_TRUE(reported_context_states[0].has_explicit_context());
  ASSERT_EQ(reported_suggest_inputs.size(), 1u);
  ASSERT_EQ(reported_suggest_inputs[0].added_contexts_size(), 1);
  EXPECT_EQ(
      reported_suggest_inputs[0].added_contexts(0).request_id().context_id(),
      4242);

  // A subsequent `OnPageChanged(true)` without `PreservePreStagedContext()`
  // clears input plate state normally.
  reported_tab_counts.clear();
  reported_context_states.clear();
  reported_suggest_inputs.clear();
  EXPECT_TRUE(user_data->OnSearchMessageReceived(serialized_page_changed));
  EXPECT_THAT(reported_tab_counts, testing::ElementsAre(0));
  ASSERT_FALSE(reported_context_states.empty());
  EXPECT_EQ(
      reported_context_states.back().context_state(),
      lens::ClientToSearchMessage::OnContextStateChanged::CONTEXT_STATE_NONE);
  EXPECT_FALSE(reported_context_states.back().has_explicit_context());
  ASSERT_FALSE(reported_suggest_inputs.empty());
  EXPECT_EQ(reported_suggest_inputs.back().added_contexts_size(), 0);
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       OnContextLibraryStateChanged_ReplaysOnHandshakeCompleteWhenTabsPresent) {
  auto mock_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* session_handle = mock_handle.get();
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(mock_handle), nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);

  std::vector<lens::ClientToSearchMessage> dispatched_messages;
  user_data->SetSearchMessageDispatcherForTesting(base::BindLambdaForTesting(
      [&](const lens::ClientToSearchMessage& message) {
        dispatched_messages.push_back(message);
      }));

  // Completing handshake with 0 tabs does not emit
  // `OnContextLibraryStateChanged`.
  user_data->OnDocumentConnected(web_contents_->GetPrimaryMainFrame());
  user_data->OnHandshakeComplete();
  for (const auto& msg : dispatched_messages) {
    EXPECT_FALSE(msg.has_on_context_library_state_changed());
  }

  // Attach a tab, then reconnect and complete handshake -> emits both
  // `InjectChromeInput(CONTEXT_LIBRARY, true)` and
  // `OnContextLibraryStateChanged(1)`.
  session_handle->AddPendingDelayedTab(SessionID::FromSerializedValue(1),
                                       GURL("https://example.com/1"), "Tab 1");
  dispatched_messages.clear();
  user_data->OnDocumentConnected(web_contents_->GetPrimaryMainFrame());
  user_data->OnHandshakeComplete();

  ASSERT_GE(dispatched_messages.size(), 2u);
  ASSERT_TRUE(dispatched_messages[0].has_inject_chrome_input());
  EXPECT_EQ(dispatched_messages[0].inject_chrome_input().input_type(),
            lens::ClientToSearchMessage::InjectChromeInput::CONTEXT_LIBRARY);
  EXPECT_TRUE(dispatched_messages[0].inject_chrome_input().is_active());
  ASSERT_TRUE(dispatched_messages[1].has_on_context_library_state_changed());
  EXPECT_EQ(
      dispatched_messages[1].on_context_library_state_changed().tab_count(), 1);
}

class ContextualTasksWebContentsUserDataMockTimeTest
    : public ContextualTasksWebContentsUserDataTest {
 protected:
  ContextualTasksWebContentsUserDataMockTimeTest()
      : ContextualTasksWebContentsUserDataTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void TearDown() override {
    user_data_ = nullptr;
    session_handle_ptr_ = nullptr;
    uploaded_files_.clear();
    submit_responses_.clear();
    ContextualTasksWebContentsUserDataTest::TearDown();
  }

  void InitVoiceSubmitSession() {
    auto mock_handle = std::make_unique<testing::NiceMock<
        contextual_search::MockContextualSearchSessionHandle>>();
    session_handle_ptr_ = mock_handle.get();
    ON_CALL(*session_handle_ptr_, search_session_id())
        .WillByDefault(testing::Return("mock_session_id"));
    ON_CALL(*session_handle_ptr_, GetUploadedContextFileInfos())
        .WillByDefault(testing::ReturnPointee(&uploaded_files_));

    ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
        ->SetTaskSession(std::nullopt, std::move(mock_handle), nullptr);

    user_data_ = ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
        web_contents_);
    ASSERT_NE(user_data_, nullptr);
    user_data_->OnHandshakeComplete();
    user_data_->SetSearchMessageDispatcherForTesting(base::BindLambdaForTesting(
        [this](const lens::ClientToSearchMessage& message) {
          if (message.has_on_submit_query_response()) {
            submit_responses_.push_back(message);
          }
        }));
  }

  void AttachUploadedTab(int32_t tab_id,
                         uint64_t context_id,
                         bool clear_existing = true) {
    if (clear_existing) {
      uploaded_files_.clear();
    }
    const base::UnguessableToken token = base::UnguessableToken::Create();
    session_handle_ptr_->GetUploadedContextTokensForTesting().push_back(token);
    session_handle_ptr_->AttachTabPendingUpload(
        token, SessionID::FromSerializedValue(tab_id),
        GURL("https://example.com/" + base::NumberToString(tab_id)),
        "Tab " + base::NumberToString(tab_id));

    contextual_search::FileInfo file;
    file.file_token = token;
    lens::LensOverlayRequestId req;
    req.set_uuid(context_id);
    req.set_context_id(static_cast<int64_t>(context_id));
    file.request_id = req;
    file.upload_status =
        contextual_search::ContextUploadStatus::kUploadSuccessful;
    uploaded_files_.push_back(std::move(file));
  }

  lens::ClientToSearchMessage::OnSubmitQueryResponse SubmitQuery(
      std::string_view query_text) {
    submit_responses_.clear();
    user_data_->HandleOnSubmitQueryRequest(query_text);
    EXPECT_EQ(submit_responses_.size(), 1u);
    return submit_responses_.empty()
               ? lens::ClientToSearchMessage::OnSubmitQueryResponse()
               : submit_responses_[0].on_submit_query_response();
  }

  std::unique_ptr<content::MediaStreamUI> StartAudioCapture(
      content::WebContents* contents) {
    scoped_refptr<MediaStreamCaptureIndicator> indicator =
        MediaCaptureDevicesDispatcher::GetInstance()
            ->GetMediaStreamCaptureIndicator();
    blink::mojom::StreamDevices devices;
    devices.audio_device = blink::MediaStreamDevice(
        blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE, "mic_id", "Mic");
    std::unique_ptr<content::MediaStreamUI> stream =
        indicator->RegisterMediaStream(contents, devices);
    stream->OnStarted(base::DoNothing(),
                      content::MediaStreamUI::SourceCallback(), std::string(),
                      {}, content::MediaStreamUI::StateChangeCallback());
    return stream;
  }

  raw_ptr<
      testing::NiceMock<contextual_search::MockContextualSearchSessionHandle>>
      session_handle_ptr_ = nullptr;
  raw_ptr<ContextualTasksWebContentsUserData> user_data_ = nullptr;
  std::vector<contextual_search::FileInfo> uploaded_files_;
  std::vector<lens::ClientToSearchMessage> submit_responses_;
};

TEST_F(
    ContextualTasksWebContentsUserDataMockTimeTest,
    HandleOnSubmitQueryRequest_VoiceCaptureExceedingInteractionWindow_AttachesTabAndRegionContexts) {
  InitVoiceSubmitSession();
  AttachUploadedTab(/*tab_id=*/1, /*context_id=*/101);

#if !BUILDFLAG(IS_ANDROID)
  // Also attach a Lens region search crop.
  const base::UnguessableToken region_token = base::UnguessableToken::Create();
  contextual_search::FileInfo region_file;
  region_file.file_token = region_token;
  region_file.is_implicit_upload = true;
  lens::LensOverlayRequestId region_req;
  region_req.set_uuid(202);
  region_req.set_context_id(202);
  region_file.request_id = region_req;
  region_file.upload_status =
      contextual_search::ContextUploadStatus::kUploadSuccessful;
  region_file.input_data = std::make_unique<lens::ContextualInputData>();
  region_file.input_data->upload_type =
      lens::LensOverlayContextualInputUploadType::
          CONTEXTUAL_INPUT_UPLOAD_TYPE_CONTEXTUAL_SEARCHBOX_INITIAL_QUERY;

  lens::LensOverlayVisualSearchInteractionData interaction_data;
  interaction_data.set_interaction_type(
      lens::LensOverlayInteractionRequestMetadata::REGION_SEARCH);
  ON_CALL(*session_handle_ptr_,
          GetVisualSearchInteractionData(
              region_token, std::optional<std::string>("explain this region")))
      .WillByDefault(testing::Return(interaction_data));
  uploaded_files_.push_back(std::move(region_file));
  user_data_->OnLensThumbnailCreated("data:image/png;base64,crop");
#endif

  // 1. User clicks the microphone button and starts speaking.
  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  std::unique_ptr<content::MediaStreamUI> mic_stream =
      StartAudioCapture(web_contents_);

  // 2. Utterance + 3s post-speech silence delay exceeds the 5s DOM interaction
  // window, and `recognition.abort()` stops audio capture right before submit.
  task_environment_.FastForwardBy(base::Seconds(8));
  ASSERT_FALSE(web_contents_->HasRecentInteraction());
  mic_stream.reset();
  task_environment_.FastForwardBy(base::Milliseconds(100));

  const lens::ClientToSearchMessage::OnSubmitQueryResponse response =
      SubmitQuery("explain this region");
  ASSERT_EQ(response.added_contexts_size(), BUILDFLAG(IS_ANDROID) ? 1 : 2);
#if !BUILDFLAG(IS_ANDROID)
  EXPECT_EQ(response.added_contexts(0).request_id().uuid(), 202u);
  EXPECT_TRUE(response.added_contexts(0).has_visual_search_interaction_data());
#endif
  EXPECT_EQ(response.added_contexts(BUILDFLAG(IS_ANDROID) ? 0 : 1)
                .request_id()
                .context_id(),
            101);

  // 3. Replaying `OnSubmitQueryRequest` without a new interaction or audio
  // capture posts an empty response.
  AttachUploadedTab(/*tab_id=*/2, /*context_id=*/303);
  EXPECT_EQ(SubmitQuery("replay").added_contexts_size(), 0);
}

TEST_F(
    ContextualTasksWebContentsUserDataMockTimeTest,
    HandleOnSubmitQueryRequest_DualVoiceStreams_ClosingTrailingStreamDoesNotAllowReplay) {
  InitVoiceSubmitSession();
  AttachUploadedTab(/*tab_id=*/1, /*context_id=*/101);

  // Start both speech recognition and waveform monitoring streams on mic click.
  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  std::unique_ptr<content::MediaStreamUI> speech_stream =
      StartAudioCapture(web_contents_);
  std::unique_ptr<content::MediaStreamUI> waveform_stream =
      StartAudioCapture(web_contents_);

  task_environment_.FastForwardBy(base::Seconds(8));
  ASSERT_FALSE(web_contents_->HasRecentInteraction());

  // Speech recognition aborts while the waveform stream is still tearing down.
  speech_stream.reset();
  const lens::ClientToSearchMessage::OnSubmitQueryResponse response =
      SubmitQuery("voice query");
  ASSERT_EQ(response.added_contexts_size(), 1);
  EXPECT_EQ(response.added_contexts(0).request_id().context_id(), 101);

  // When the trailing waveform stream closes afterward, it must not open a
  // second 5s submission window.
  AttachUploadedTab(/*tab_id=*/2, /*context_id=*/202);
  waveform_stream.reset();
  EXPECT_EQ(SubmitQuery("replay").added_contexts_size(), 0);
  EXPECT_EQ(session_handle_ptr_->GetUploadedContextTokens().size(), 1u);
}

TEST_F(ContextualTasksWebContentsUserDataMockTimeTest,
       HandleOnSubmitQueryRequest_UnactivatedAudioCapture_PostsEmptyResponse) {
  InitVoiceSubmitSession();
  AttachUploadedTab(/*tab_id=*/1, /*context_id=*/101);

  // Starting audio capture without a recent user interaction does not authorize
  // context attachment while active or after stopping.
  ASSERT_FALSE(web_contents_->HasRecentInteraction());
  std::unique_ptr<content::MediaStreamUI> unactivated_stream =
      StartAudioCapture(web_contents_);
  EXPECT_EQ(SubmitQuery("unactivated active").added_contexts_size(), 0);

  unactivated_stream.reset();
  EXPECT_EQ(SubmitQuery("unactivated ended").added_contexts_size(), 0);
  EXPECT_EQ(session_handle_ptr_->GetUploadedContextTokens().size(), 1u);
}

TEST_F(
    ContextualTasksWebContentsUserDataMockTimeTest,
    HandleOnSubmitQueryRequest_ExpiredAudioCaptureGraceWindow_PostsEmptyResponse) {
  InitVoiceSubmitSession();
  AttachUploadedTab(/*tab_id=*/1, /*context_id=*/101);

  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  std::unique_ptr<content::MediaStreamUI> mic_stream =
      StartAudioCapture(web_contents_);
  task_environment_.FastForwardBy(base::Seconds(6));
  mic_stream.reset();

  // Waiting more than 5s after audio capture stops expires the grace window.
  task_environment_.FastForwardBy(base::Seconds(6));
  EXPECT_EQ(SubmitQuery("expired voice query").added_contexts_size(), 0);
  EXPECT_EQ(session_handle_ptr_->GetUploadedContextTokens().size(), 1u);
}

TEST_F(
    ContextualTasksWebContentsUserDataMockTimeTest,
    HandleOnSubmitQueryRequest_FastVoiceSubmitWithinInteractionWindow_PreventsReplay) {
  InitVoiceSubmitSession();
  AttachUploadedTab(/*tab_id=*/1, /*context_id=*/101);

  // Voice submission completing within 5s of the click must consume both the
  // DOM interaction timestamp and the audio capture token.
  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  std::unique_ptr<content::MediaStreamUI> mic_stream =
      StartAudioCapture(web_contents_);
  task_environment_.FastForwardBy(base::Seconds(2));
  mic_stream.reset();
  ASSERT_TRUE(web_contents_->HasRecentInteraction());

  ASSERT_EQ(SubmitQuery("fast voice query").added_contexts_size(), 1);

  AttachUploadedTab(/*tab_id=*/2, /*context_id=*/202);
  EXPECT_EQ(SubmitQuery("replay").added_contexts_size(), 0);
}

TEST_F(
    ContextualTasksWebContentsUserDataMockTimeTest,
    HandleOnSubmitQueryRequest_NavigationAndInputPlateResetClearAudioCaptureState) {
  content::WebContentsTester::For(web_contents_)
      ->NavigateAndCommit(GURL("https://www.google.com/search?udm=50"));
  InitVoiceSubmitSession();
  AttachUploadedTab(/*tab_id=*/1, /*context_id=*/101);

  // 1. `ClearInputPlateState()` (e.g. task switch) resets recently ended audio
  // capture state on the same page.
  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  std::unique_ptr<content::MediaStreamUI> mic_stream =
      StartAudioCapture(web_contents_);
  task_environment_.FastForwardBy(base::Seconds(6));
  ASSERT_FALSE(web_contents_->HasRecentInteraction());
  mic_stream.reset();

  user_data_->ClearInputPlateState();
  user_data_->OnHandshakeComplete();
  AttachUploadedTab(/*tab_id=*/2, /*context_id=*/202);
  EXPECT_EQ(SubmitQuery("after ClearInputPlateState").added_contexts_size(), 0);

  // 2. Cross-document navigation and primary main-frame `RenderFrameHost`
  // swaps (including BFCache deactivation) reset audio capture authorization.
  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  mic_stream = StartAudioCapture(web_contents_);
  task_environment_.FastForwardBy(base::Seconds(6));
  ASSERT_FALSE(web_contents_->HasRecentInteraction());

  content::WebContentsTester::For(web_contents_)
      ->NavigateAndCommit(GURL("https://www.google.com/search?udm=50&q=next"));
  user_data_->OnHandshakeComplete();
  mic_stream.reset();

  AttachUploadedTab(/*tab_id=*/3, /*context_id=*/303);
  EXPECT_EQ(SubmitQuery("post-nav query").added_contexts_size(), 0);

  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  mic_stream = StartAudioCapture(web_contents_);
  task_environment_.FastForwardBy(base::Seconds(6));
  mic_stream.reset();
  std::unique_ptr<content::WebContents> other_contents(
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr));
  user_data_->RenderFrameHostChanged(web_contents_->GetPrimaryMainFrame(),
                                     other_contents->GetPrimaryMainFrame());
  AttachUploadedTab(/*tab_id=*/4, /*context_id=*/404);
  EXPECT_EQ(SubmitQuery("after rfh swap").added_contexts_size(), 0);
}

TEST_F(
    ContextualTasksWebContentsUserDataMockTimeTest,
    HandleOnSubmitQueryRequest_SlowMicPermissionPrompt_AttachesWhenGrantedAndRejectsWhenDenied) {
  ChromePermissionsClient::GetInstance();
  std::optional<display::test::TestScreen> test_screen;
  if (!display::Screen::HasScreen()) {
    test_screen.emplace(/*create_display=*/true, /*register_screen=*/true);
  }
  content::WebContentsTester::For(web_contents_)
      ->NavigateAndCommit(
          GURL(permissions::MockPermissionRequest::kDefaultOrigin));

  permissions::PermissionRequestManager::CreateForWebContents(web_contents_);
  auto* permission_request_manager =
      permissions::PermissionRequestManager::FromWebContents(web_contents_);
  ASSERT_NE(permission_request_manager, nullptr);
  auto prompt_factory =
      std::make_unique<permissions::MockPermissionPromptFactory>(
          permission_request_manager);
  permission_request_manager->DocumentOnLoadCompletedInPrimaryMainFrame();
  task_environment_.FastForwardBy(base::Milliseconds(1));

  InitVoiceSubmitSession();
  AttachUploadedTab(/*tab_id=*/1, /*context_id=*/101);

  // 1. User clicks the microphone icon and waits >5s on Chrome's native
  // permission bubble before clicking Allow; the prompt grant refreshes the
  // window so the subsequent voice stream attaches context.
  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  permission_request_manager->AddRequest(
      web_contents_->GetPrimaryMainFrame(),
      std::make_unique<permissions::MockPermissionRequest>(
          permissions::RequestType::kMicStream,
          permissions::PermissionRequestGestureType::GESTURE));
  task_environment_.FastForwardBy(base::Milliseconds(1));
  ASSERT_TRUE(permission_request_manager->IsRequestInProgress());

  task_environment_.FastForwardBy(base::Seconds(120));
  ASSERT_FALSE(web_contents_->HasRecentInteraction());

  permission_request_manager->Accept(/*prompt_options=*/std::monostate());
  task_environment_.FastForwardBy(base::Milliseconds(50));

  std::unique_ptr<content::MediaStreamUI> mic_stream =
      StartAudioCapture(web_contents_);
  task_environment_.FastForwardBy(base::Seconds(6));
  mic_stream.reset();

  const lens::ClientToSearchMessage::OnSubmitQueryResponse response =
      SubmitQuery("query after slow prompt grant");
  ASSERT_EQ(response.added_contexts_size(), 1);
  EXPECT_EQ(response.added_contexts(0).request_id().context_id(), 101);

  // 2. Denying a microphone permission prompt does not record a grant, so an
  // unactivated stream started afterward cannot attach context.
  AttachUploadedTab(/*tab_id=*/2, /*context_id=*/202);
  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  permission_request_manager->AddRequest(
      web_contents_->GetPrimaryMainFrame(),
      std::make_unique<permissions::MockPermissionRequest>(
          permissions::RequestType::kMicStream,
          permissions::PermissionRequestGestureType::GESTURE));
  task_environment_.FastForwardBy(base::Seconds(10));
  ASSERT_FALSE(web_contents_->HasRecentInteraction());

  permission_request_manager->Deny(/*prompt_options=*/std::monostate());
  task_environment_.FastForwardBy(base::Milliseconds(1));

  std::unique_ptr<content::MediaStreamUI> unactivated_stream =
      StartAudioCapture(web_contents_);
  EXPECT_EQ(SubmitQuery("query after denied prompt").added_contexts_size(), 0);
  unactivated_stream.reset();
  prompt_factory.reset();
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       UpdateThreadTitle_ActiveAndBackgroundFiltering) {
  InstallFakeUiService(profile_.get());
  const GURL active_url(
      "https://www.google.com/search?udm=50&q=initial&mtid=active-thread");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents_,
                                                             active_url);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  int notify_count = 0;
  base::CallbackListSubscription subscription =
      user_data->RegisterThreadTitleChangedCallback(
          base::BindLambdaForTesting([&]() { ++notify_count; }));

  auto send_update_thread_title = [&](const std::string& title,
                                      std::optional<std::string> thread_id =
                                          std::nullopt) {
    lens::SearchToClientMessage message;
    auto* update = message.mutable_update_thread_title();
    update->set_title(title);
    if (thread_id.has_value()) {
      update->set_thread_id(*thread_id);
    }
    std::vector<uint8_t> bytes(message.ByteSizeLong());
    message.SerializeToArray(bytes.data(), bytes.size());
    return user_data->OnSearchMessageReceived(bytes);
  };

  // Whitespace-only titles are ignored.
  EXPECT_TRUE(send_update_thread_title("   \t\n ", "active-thread"));
  EXPECT_EQ(notify_count, 0);
  EXPECT_EQ(user_data->GetSyncedThreadTitle(), std::nullopt);

  // Active thread update trims whitespace and notifies observers.
  EXPECT_TRUE(
      send_update_thread_title("  Generated Title  ", " active-thread "));
  EXPECT_EQ(notify_count, 1);
  EXPECT_EQ(user_data->GetSyncedThreadTitle(), "Generated Title");

  // Background thread rename does not overwrite the active synced title or
  // fire the active title callback.
  EXPECT_TRUE(send_update_thread_title("Renamed BG", "bg-thread"));
  EXPECT_EQ(notify_count, 1);
  EXPECT_EQ(user_data->GetSyncedThreadTitle(), "Generated Title");

  // Navigating to another thread's `mtid` does not reuse the prior thread's
  // synced title.
  content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://www.google.com/search?udm=50&mtid=bg-thread"),
      web_contents_->GetPrimaryMainFrame())
      ->CommitSameDocument();
  EXPECT_EQ(user_data->GetSyncedThreadTitle(), std::nullopt);
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       UpdateThreadTitle_EmptyThreadIdAndPreMtidRaceAndOnPageChanged) {
  InstallFakeUiService(profile_.get());
  const GURL zero_state_url("https://www.google.com/search?udm=50");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents_,
                                                             zero_state_url);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  int notify_count = 0;
  base::CallbackListSubscription subscription =
      user_data->RegisterThreadTitleChangedCallback(
          base::BindLambdaForTesting([&]() { ++notify_count; }));

  auto send_update_thread_title = [&](const std::string& title,
                                      std::optional<std::string> thread_id =
                                          std::nullopt) {
    lens::SearchToClientMessage message;
    auto* update = message.mutable_update_thread_title();
    update->set_title(title);
    if (thread_id.has_value()) {
      update->set_thread_id(*thread_id);
    }
    std::vector<uint8_t> bytes(message.ByteSizeLong());
    message.SerializeToArray(bytes.data(), bytes.size());
    return user_data->OnSearchMessageReceived(bytes);
  };
  auto send_page_changed = [&](bool is_zero_state) {
    lens::SearchToClientMessage message;
    message.mutable_on_page_changed()->set_is_zero_state(is_zero_state);
    std::vector<uint8_t> bytes(message.ByteSizeLong());
    message.SerializeToArray(bytes.data(), bytes.size());
    return user_data->OnSearchMessageReceived(bytes);
  };

  // In zero state, a background thread rename with a non-empty `thread_id` does
  // not set an active title or notify.
  EXPECT_TRUE(send_page_changed(/*is_zero_state=*/true));
  EXPECT_EQ(user_data->GetPageState(),
            ContextualTasksWebContentsUserData::PageState::kZeroState);
  EXPECT_EQ(notify_count, 1);

  EXPECT_TRUE(send_update_thread_title("Background Rename", "bg-1"));
  EXPECT_EQ(notify_count, 1);
  EXPECT_EQ(user_data->GetPageState(),
            ContextualTasksWebContentsUserData::PageState::kZeroState);
  EXPECT_EQ(user_data->GetSyncedThreadTitle(), std::nullopt);

  // Submitting Turn 1 sends an untagged title (`thread_id` unset) which lifts
  // zero state and notifies observers.
  const GURL turn1_url("https://www.google.com/search?udm=50&vsrid=abc");
  content::NavigationSimulator::CreateRendererInitiated(
      turn1_url, web_contents_->GetPrimaryMainFrame())
      ->CommitSameDocument();
  EXPECT_TRUE(send_update_thread_title("Initial Fallback"));
  EXPECT_EQ(notify_count, 2);
  EXPECT_EQ(user_data->GetPageState(),
            ContextualTasksWebContentsUserData::PageState::kThread);
  EXPECT_EQ(user_data->GetSyncedThreadTitle(), "Initial Fallback");

  // If the server-generated title with `thread_id="t1"` arrives before
  // `mtid=t1` commits to the URL, it applies immediately and remains valid once
  // `mtid=t1` commits via same-document navigation.
  EXPECT_TRUE(send_update_thread_title("Streamed Title", "t1"));
  EXPECT_EQ(notify_count, 3);
  EXPECT_EQ(user_data->GetSyncedThreadTitle(), "Streamed Title");

  const GURL mtid_url(
      "https://www.google.com/search?udm=50&vsrid=abc&mtid=t1&mstk=m1");
  content::NavigationSimulator::CreateRendererInitiated(
      mtid_url, web_contents_->GetPrimaryMainFrame())
      ->CommitSameDocument();
  EXPECT_EQ(user_data->GetSyncedThreadTitle(), "Streamed Title");

  // Same-document Service Worker reconnect preserves the synced title.
  user_data->OnDocumentConnected(web_contents_->GetPrimaryMainFrame());
  EXPECT_EQ(user_data->GetSyncedThreadTitle(), "Streamed Title");

  // `OnPageChanged(false)` clears the synced title without marking zero state.
  EXPECT_TRUE(send_page_changed(/*is_zero_state=*/false));
  EXPECT_EQ(notify_count, 4);
  EXPECT_EQ(user_data->GetPageState(),
            ContextualTasksWebContentsUserData::PageState::kThread);
  EXPECT_EQ(user_data->GetSyncedThreadTitle(), std::nullopt);
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ContextualTasksWebContentsUserDataMockTimeTest,
       CaptureAndUploadTabContext_CaptureTimeoutCancelsAndUnblocksSubmit) {
  ui::UnownedUserDataHost unowned_user_data_host;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_window;
  ON_CALL(mock_browser_window, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(unowned_user_data_host));
  testing::NiceMock<MockTabListInterface> mock_tab_list;
  ui::ScopedUnownedUserData<TabListInterface> tab_list_registration(
      unowned_user_data_host, mock_tab_list);
  webui::SetBrowserWindowInterface(web_contents_, &mock_browser_window);

  content::WebContents* tab_contents =
      web_contents_factory_->CreateWebContents(profile_.get());
  sessions::SessionTabHelper::CreateForWebContents(tab_contents,
                                                   base::NullCallback());
  const GURL tab_url("https://example.com/hung-context");
  content::WebContentsTester::For(tab_contents)->NavigateAndCommit(tab_url);
  const SessionID session_id =
      sessions::SessionTabHelper::IdForTab(tab_contents);

  tabs::MockTabInterface mock_tab;
  ON_CALL(mock_tab, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(mock_tab, GetContents()).WillByDefault(testing::Return(tab_contents));
  ON_CALL(mock_tab, GetBrowserWindowInterface())
      .WillByDefault(testing::Return(&mock_browser_window));
  std::vector<tabs::TabInterface*> all_tabs = {&mock_tab};
  ON_CALL(mock_tab_list, GetAllTabs())
      .WillByDefault(testing::ReturnPointee(&all_tabs));

  lens::TabContextualizationController::GetPageContextCallback held_callback;
  StubTabContextualizationController tab_controller(
      &mock_tab,
      base::BindLambdaForTesting(
          [&](lens::TabContextualizationController::GetPageContextCallback
                  callback) { held_callback = std::move(callback); }));

  auto session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* mock_handle = session_handle.get();
  ON_CALL(*mock_handle, CreateContextToken()).WillByDefault([mock_handle]() {
    auto token = base::UnguessableToken::Create();
    mock_handle->GetUploadedContextTokensForTesting().push_back(token);
    return token;
  });

  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  user_data->OnHandshakeComplete();

  // Attach one already-ready tab alongside the hung tab so `ContextState`
  // transitions from `kUploading` -> `kReady` when the hung capture times out.
  const base::UnguessableToken ready_token = mock_handle->CreateContextToken();
  mock_handle->AttachTabPendingUpload(
      ready_token, SessionID::FromSerializedValue(777),
      GURL("https://example.com/ready"), "Ready Tab");

  std::vector<lens::ClientToSearchMessage> submit_responses;
  user_data->SetSearchMessageDispatcherForTesting(base::BindLambdaForTesting(
      [&](const lens::ClientToSearchMessage& message) {
        if (message.has_on_submit_query_response()) {
          submit_responses.push_back(message);
        }
      }));

  // 1. A hung capture removes the timed-out tab from the session after 10s,
  // transitions `ContextState` from `kUploading` -> `kReady`, and does not
  // re-queue the hung tab into `QueryContextualizer` on a subsequent submit.
  auto hung_result = CaptureAndUploadTabContext(
      mock_tab.GetHandle(), profile_.get(), mock_handle, base::DoNothing(),
      &mock_browser_window, user_data);
  ASSERT_TRUE(hung_result.has_value());
  ASSERT_TRUE(held_callback);
  user_data->RecordTabIdMapping(mock_tab.GetHandle(), session_id);
  mock_handle->AttachTabPendingUpload(*hung_result, session_id, tab_url,
                                      "Hung Tab");
  EXPECT_EQ(user_data->GetPageSearchDebugState().last_sent_context_state,
            ContextualTasksWebContentsUserData::ContextState::kUploading);
  EXPECT_EQ(tab_controller.get_page_context_calls(), 1);

  task_environment_.FastForwardBy(base::Seconds(10));
  EXPECT_EQ(user_data->GetPageSearchDebugState().last_sent_context_state,
            ContextualTasksWebContentsUserData::ContextState::kReady);
  EXPECT_FALSE(user_data->pending_context_uploads().contains(*hung_result));
  EXPECT_FALSE(user_data->failed_context_uploads().contains(*hung_result));
  EXPECT_FALSE(mock_handle->GetTabContextState().ContainsTab(session_id));

  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  user_data->HandleOnSubmitQueryRequest("post-timeout query");
  ASSERT_EQ(submit_responses.size(), 1u);
  EXPECT_FALSE(user_data->submit_pending());
  EXPECT_EQ(tab_controller.get_page_context_calls(), 1);

  // 2. Submitting while a hung capture is in flight also unblocks once the 10s
  // capture timeout fires.
  submit_responses.clear();
  held_callback.Reset();
  const base::UnguessableToken ready_token_2 =
      mock_handle->CreateContextToken();
  mock_handle->AttachTabPendingUpload(
      ready_token_2, SessionID::FromSerializedValue(778),
      GURL("https://example.com/ready2"), "Ready Tab 2");

  auto hung_submit_result = CaptureAndUploadTabContext(
      mock_tab.GetHandle(), profile_.get(), mock_handle, base::DoNothing(),
      &mock_browser_window, user_data);
  ASSERT_TRUE(hung_submit_result.has_value());
  ASSERT_TRUE(held_callback);
  mock_handle->AttachTabPendingUpload(*hung_submit_result, session_id, tab_url,
                                      "Hung Tab 2");

  task_environment_.FastForwardBy(base::Milliseconds(1));
  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  user_data->HandleOnSubmitQueryRequest("hung capture query");
  EXPECT_TRUE(submit_responses.empty());
  EXPECT_TRUE(user_data->submit_pending());

  task_environment_.FastForwardBy(base::Seconds(10));
  ASSERT_EQ(submit_responses.size(), 1u);
  EXPECT_FALSE(user_data->submit_pending());
  EXPECT_EQ(tab_controller.get_page_context_calls(), 2);

  // 3. Destroying `ContextualTasksWebContentsUserData` cancels pending captures
  // on `TabContextualizationController`.
  content::WebContents* loading_tab_contents =
      web_contents_factory_->CreateWebContents(profile_.get());
  sessions::SessionTabHelper::CreateForWebContents(loading_tab_contents,
                                                   base::NullCallback());
  content::WebContentsTester::For(loading_tab_contents)
      ->NavigateAndCommit(GURL("https://example.com/loading"));
  content::WebContentsTester::For(loading_tab_contents)->TestSetIsLoading(true);

  tabs::MockTabInterface loading_mock_tab;
  ON_CALL(loading_mock_tab, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(loading_mock_tab, GetContents())
      .WillByDefault(testing::Return(loading_tab_contents));
  lens::TabContextualizationController real_controller(&loading_mock_tab);

  std::unique_ptr<content::WebContents> panel_contents(
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr));
  auto panel_session_handle = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  auto* panel_mock_handle = panel_session_handle.get();
  ON_CALL(*panel_mock_handle, CreateContextToken())
      .WillByDefault([panel_mock_handle]() {
        auto token = base::UnguessableToken::Create();
        panel_mock_handle->GetUploadedContextTokensForTesting().push_back(
            token);
        return token;
      });
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
      panel_contents.get())
      ->SetTaskSession(std::nullopt, std::move(panel_session_handle),
                       /*input_state_model=*/nullptr);
  auto* panel_user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          panel_contents.get());
  auto teardown_token = CaptureAndUploadTabContext(
      loading_mock_tab.GetHandle(), profile_.get(), panel_mock_handle,
      base::DoNothing(),
      /*browser_window_interface=*/nullptr, panel_user_data);
  ASSERT_TRUE(teardown_token.has_value());

  panel_contents.reset();
  EXPECT_FALSE(real_controller.CancelPageContextRequest(*teardown_token));

  user_data->SetSearchMessageDispatcherForTesting(base::NullCallback());
  webui::SetBrowserWindowInterface(web_contents_, nullptr);
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(ContextualTasksWebContentsUserDataTest,
       UpdateThreadTitle_UpdatesMatchingTasksInContextualTasksService) {
  InstallFakeUiService(profile_.get());
  auto* mock_service =
      static_cast<testing::NiceMock<MockContextualTasksService>*>(
          ContextualTasksServiceFactory::GetInstance()->SetTestingFactoryAndUse(
              profile_.get(),
              base::BindRepeating([](content::BrowserContext*)
                                      -> std::unique_ptr<KeyedService> {
                return std::make_unique<
                    testing::NiceMock<MockContextualTasksService>>();
              })));
  ASSERT_NE(mock_service, nullptr);

  const GURL active_url(
      "https://www.google.com/search?udm=50&q=initial&mtid=active-thread");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents_,
                                                             active_url);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);

  auto send_update_thread_title = [&](const std::string& title,
                                      std::optional<std::string> thread_id =
                                          std::nullopt) {
    lens::SearchToClientMessage message;
    auto* update = message.mutable_update_thread_title();
    update->set_title(title);
    if (thread_id.has_value()) {
      update->set_thread_id(*thread_id);
    }
    std::vector<uint8_t> bytes(message.ByteSizeLong());
    message.SerializeToArray(bytes.data(), bytes.size());
    return user_data->OnSearchMessageReceived(bytes);
  };

  // Active thread update writes the trimmed title to the matching task.
  const base::Uuid active_task_id = base::Uuid::GenerateRandomV4();
  ContextualTask active_task(active_task_id);
  active_task.AddThread(
      Thread(ThreadType::kAiMode, "active-thread", "initial", 0));
  ON_CALL(*mock_service,
          GetTaskFromServerId(ThreadType::kAiMode, "active-thread"))
      .WillByDefault(testing::Return(active_task));
  EXPECT_CALL(
      *mock_service,
      UpdateThreadForTask(active_task_id, ThreadType::kAiMode, "active-thread",
                          testing::Eq(std::nullopt),
                          testing::Optional(std::string("Generated Title"))));
  EXPECT_TRUE(
      send_update_thread_title("  Generated Title  ", " active-thread "));
  testing::Mock::VerifyAndClearExpectations(mock_service);

  // Background thread updates with a mismatched `thread_id` are ignored and do
  // not mutate tasks in `ContextualTasksService` or overwrite the active title.
  const base::Uuid bg_task_id = base::Uuid::GenerateRandomV4();
  ContextualTask bg_task(bg_task_id);
  bg_task.AddThread(Thread(ThreadType::kAiMode, "bg-thread", "old bg", 0));
  ON_CALL(*mock_service, GetTaskFromServerId(ThreadType::kAiMode, "bg-thread"))
      .WillByDefault(testing::Return(bg_task));
  EXPECT_CALL(*mock_service, UpdateThreadForTask).Times(0);
  EXPECT_TRUE(send_update_thread_title("Renamed BG", "bg-thread"));
  EXPECT_EQ(user_data->GetSyncedThreadTitle(), "Generated Title");
  testing::Mock::VerifyAndClearExpectations(mock_service);

  // Pages without a committed `mtid` do not directly mutate tasks in
  // `ContextualTasksService`, even when `thread_id` matches an existing task.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents_, GURL("https://www.google.com/search?udm=50"));
  EXPECT_CALL(*mock_service, UpdateThreadForTask).Times(0);
  EXPECT_TRUE(send_update_thread_title("Pre-Mtid BG", "bg-thread"));
  EXPECT_EQ(user_data->GetSyncedThreadTitleForThread("bg-thread"),
            "Pre-Mtid BG");
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       UpdateThreadTitle_RejectsNonAiUrlsAndNormalizesTitle) {
  InstallFakeUiService(profile_.get());
  auto* mock_service =
      static_cast<testing::NiceMock<MockContextualTasksService>*>(
          ContextualTasksServiceFactory::GetInstance()->SetTestingFactoryAndUse(
              profile_.get(),
              base::BindRepeating([](content::BrowserContext*)
                                      -> std::unique_ptr<KeyedService> {
                return std::make_unique<
                    testing::NiceMock<MockContextualTasksService>>();
              })));
  ASSERT_NE(mock_service, nullptr);

  const base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualTask task(task_id);
  task.AddThread(Thread(ThreadType::kAiMode, "t1", "initial", 0));
  ON_CALL(*mock_service, GetTaskFromServerId(ThreadType::kAiMode, "t1"))
      .WillByDefault(testing::Return(task));

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  int notify_count = 0;
  base::CallbackListSubscription subscription =
      user_data->RegisterThreadTitleChangedCallback(
          base::BindLambdaForTesting([&]() { ++notify_count; }));

  auto send_update_thread_title = [&](const std::string& title,
                                      std::optional<std::string> thread_id =
                                          std::nullopt) {
    lens::SearchToClientMessage message;
    auto* update = message.mutable_update_thread_title();
    update->set_title(title);
    if (thread_id.has_value()) {
      update->set_thread_id(*thread_id);
    }
    std::vector<uint8_t> bytes(message.ByteSizeLong());
    message.SerializeToArray(bytes.data(), bytes.size());
    return user_data->OnSearchMessageReceived(bytes);
  };

  // Non-AI Google Search pages cannot mutate tasks or set a synced title.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents_, GURL("https://www.google.com/search?q=normal&mtid=t1"));
  EXPECT_CALL(*mock_service, UpdateThreadForTask).Times(0);
  EXPECT_TRUE(send_update_thread_title("Spoofed Title", "t1"));
  EXPECT_EQ(notify_count, 0);
  EXPECT_EQ(user_data->GetSyncedThreadTitle(), std::nullopt);
  testing::Mock::VerifyAndClearExpectations(mock_service);

  // AI Mode pages collapse internal whitespace and newlines to single spaces.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents_, GURL("https://www.google.com/search?udm=50&mtid=t1"));
  EXPECT_CALL(*mock_service,
              UpdateThreadForTask(
                  task_id, ThreadType::kAiMode, "t1", testing::Eq(std::nullopt),
                  testing::Optional(std::string("Line 1 Line 2 Line 3"))));
  EXPECT_TRUE(
      send_update_thread_title("  Line 1\r\n\tLine 2  \n  Line 3  ", "t1"));
  EXPECT_EQ(notify_count, 1);
  EXPECT_EQ(user_data->GetSyncedThreadTitle(), "Line 1 Line 2 Line 3");
  testing::Mock::VerifyAndClearExpectations(mock_service);

  // Overlong ASCII titles are bounded to 512 bytes without trailing spaces.
  const std::string padded_long_title = std::string(511, 'a') + " bbb";
  const std::string expected_trimmed_title(511, 'a');
  EXPECT_CALL(*mock_service,
              UpdateThreadForTask(task_id, ThreadType::kAiMode, "t1",
                                  testing::Eq(std::nullopt),
                                  testing::Optional(expected_trimmed_title)));
  EXPECT_TRUE(send_update_thread_title(padded_long_title, "t1"));
  EXPECT_EQ(user_data->GetSyncedThreadTitle(), expected_trimmed_title);
  testing::Mock::VerifyAndClearExpectations(mock_service);

  // Overlong multi-byte UTF-8 titles are truncated on UTF-8 character
  // boundaries.
  std::string long_utf8_title;
  for (int i = 0; i < 200; ++i) {
    long_utf8_title += "\xE3\x81\x82";  // U+3042 (3 UTF-8 bytes)
  }
  std::string expected_utf8_title;
  for (int i = 0; i < 170; ++i) {
    expected_utf8_title += "\xE3\x81\x82";  // 510 UTF-8 bytes
  }
  EXPECT_CALL(*mock_service,
              UpdateThreadForTask(task_id, ThreadType::kAiMode, "t1",
                                  testing::Eq(std::nullopt),
                                  testing::Optional(expected_utf8_title)));
  EXPECT_TRUE(send_update_thread_title(long_utf8_title, "t1"));
  ASSERT_TRUE(user_data->GetSyncedThreadTitle().has_value());
  EXPECT_LE(user_data->GetSyncedThreadTitle()->size(), 512u);
  EXPECT_TRUE(base::IsStringUTF8(*user_data->GetSyncedThreadTitle()));
  EXPECT_EQ(user_data->GetSyncedThreadTitle(), expected_utf8_title);
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       OnTaskUpdated_RefreshesCachedSyncedThreadTitle) {
  InstallFakeUiService(profile_.get());
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents_, GURL("https://www.google.com/search?udm=50&mtid=t1"));

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  int notify_count = 0;
  base::CallbackListSubscription subscription =
      user_data->RegisterThreadTitleChangedCallback(
          base::BindLambdaForTesting([&]() { ++notify_count; }));

  auto make_task = [](const std::string& server_id, const std::string& title) {
    ContextualTask task(base::Uuid::GenerateRandomV4());
    task.AddThread(Thread(ThreadType::kAiMode, server_id, title, 0));
    return task;
  };

  // Without a cached synced title, `OnTaskUpdated()` does not synthesize one.
  user_data->OnTaskUpdated(make_task("t1", "Stored Title"),
                           ContextualTasksService::TriggerSource::kRemote);
  EXPECT_EQ(notify_count, 0);
  EXPECT_EQ(user_data->GetSyncedThreadTitle(), std::nullopt);

  // Seed a tagged cached title for `t1`.
  lens::SearchToClientMessage message;
  message.mutable_update_thread_title()->set_title("Old Title");
  message.mutable_update_thread_title()->set_thread_id("t1");
  std::vector<uint8_t> bytes(message.ByteSizeLong());
  message.SerializeToArray(bytes.data(), bytes.size());
  EXPECT_TRUE(user_data->OnSearchMessageReceived(bytes));
  EXPECT_EQ(notify_count, 1);
  EXPECT_EQ(user_data->GetSyncedThreadTitle(), "Old Title");

  // Unrelated threads, empty titles, and unchanged titles do not modify state.
  user_data->OnTaskUpdated(make_task("t2", "Other Thread Title"),
                           ContextualTasksService::TriggerSource::kLocal);
  user_data->OnTaskUpdated(make_task("t1", ""),
                           ContextualTasksService::TriggerSource::kLocal);
  user_data->OnTaskUpdated(make_task("t1", "Old Title"),
                           ContextualTasksService::TriggerSource::kLocal);
  EXPECT_EQ(notify_count, 1);
  EXPECT_EQ(user_data->GetSyncedThreadTitle(), "Old Title");

  // Local and remote updates for `t1` refresh the cached title and notify.
  user_data->OnTaskUpdated(make_task("t1", "Local Rename"),
                           ContextualTasksService::TriggerSource::kLocal);
  EXPECT_EQ(notify_count, 2);
  EXPECT_EQ(user_data->GetSyncedThreadTitle(), "Local Rename");
  EXPECT_EQ(user_data->GetSyncedThreadTitleForThread("t1"), "Local Rename");

  user_data->OnTaskUpdated(make_task("t1", "  Remote\nRename  "),
                           ContextualTasksService::TriggerSource::kRemote);
  EXPECT_EQ(notify_count, 3);
  EXPECT_EQ(user_data->GetSyncedThreadTitle(), "Remote Rename");
  EXPECT_EQ(user_data->GetSyncedThreadTitleForThread("t1"), "Remote Rename");

  // Untagged cached titles on an `mtid=t1` page are also refreshed and tagged.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents_, GURL("https://www.google.com/search?udm=50&vsrid=abc"));
  lens::SearchToClientMessage untagged_message;
  untagged_message.mutable_update_thread_title()->set_title("Initial Fallback");
  std::vector<uint8_t> untagged_bytes(untagged_message.ByteSizeLong());
  untagged_message.SerializeToArray(untagged_bytes.data(),
                                    untagged_bytes.size());
  EXPECT_TRUE(user_data->OnSearchMessageReceived(untagged_bytes));
  EXPECT_EQ(notify_count, 4);
  content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://www.google.com/search?udm=50&vsrid=abc&mtid=t1"),
      web_contents_->GetPrimaryMainFrame())
      ->CommitSameDocument();
  user_data->OnTaskUpdated(make_task("t1", "Synced Rename"),
                           ContextualTasksService::TriggerSource::kRemote);
  EXPECT_EQ(notify_count, 5);
  EXPECT_EQ(user_data->GetSyncedThreadTitleForThread("t1"), "Synced Rename");
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       GetSyncedThreadTitleForThread_DistinguishesTaggedAndUntaggedTitles) {
  InstallFakeUiService(profile_.get());
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents_, GURL("https://www.google.com/search?udm=50&vsrid=abc"));

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);

  auto send_update_thread_title = [&](const std::string& title,
                                      std::optional<std::string> thread_id =
                                          std::nullopt) {
    lens::SearchToClientMessage message;
    auto* update = message.mutable_update_thread_title();
    update->set_title(title);
    if (thread_id.has_value()) {
      update->set_thread_id(*thread_id);
    }
    std::vector<uint8_t> bytes(message.ByteSizeLong());
    message.SerializeToArray(bytes.data(), bytes.size());
    return user_data->OnSearchMessageReceived(bytes);
  };

  // Untagged title is only returned when `allow_untagged` is true.
  EXPECT_TRUE(send_update_thread_title("Untagged Title"));
  EXPECT_EQ(user_data->GetSyncedThreadTitleForThread("t1"), std::nullopt);
  EXPECT_EQ(
      user_data->GetSyncedThreadTitleForThread("t1", /*allow_untagged=*/true),
      "Untagged Title");

  // Tagged title matches only its own thread ID regardless of `allow_untagged`.
  EXPECT_TRUE(send_update_thread_title("Tagged Title", "t1"));
  EXPECT_EQ(user_data->GetSyncedThreadTitleForThread("t1"), "Tagged Title");
  EXPECT_EQ(user_data->GetSyncedThreadTitleForThread("t2"), std::nullopt);
  EXPECT_EQ(
      user_data->GetSyncedThreadTitleForThread("t2", /*allow_untagged=*/true),
      std::nullopt);

  // Zero state clears synced titles for all threads.
  lens::SearchToClientMessage zero_state_message;
  zero_state_message.mutable_on_page_changed()->set_is_zero_state(true);
  std::vector<uint8_t> zero_state_bytes(zero_state_message.ByteSizeLong());
  zero_state_message.SerializeToArray(zero_state_bytes.data(),
                                      zero_state_bytes.size());
  EXPECT_TRUE(user_data->OnSearchMessageReceived(zero_state_bytes));
  EXPECT_EQ(
      user_data->GetSyncedThreadTitleForThread("t1", /*allow_untagged=*/true),
      std::nullopt);
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       GetAutoSuggestedTabHandle_RejectsCrossProfileAndOtrTabs) {
  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);

  TestingProfile other_profile;
  Profile* otr_profile =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);

  tabs::MockTabInterface same_profile_tab;
  ON_CALL(same_profile_tab, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  tabs::MockTabInterface other_profile_tab;
  ON_CALL(other_profile_tab, GetProfile())
      .WillByDefault(testing::Return(&other_profile));
  tabs::MockTabInterface otr_tab;
  ON_CALL(otr_tab, GetProfile()).WillByDefault(testing::Return(otr_profile));

  user_data->SetAutoSuggestedTabForTesting(same_profile_tab.GetHandle());
  EXPECT_EQ(user_data->GetAutoSuggestedTabHandle(),
            same_profile_tab.GetHandle());

  user_data->SetAutoSuggestedTabForTesting(other_profile_tab.GetHandle());
  EXPECT_EQ(user_data->GetAutoSuggestedTabHandle(), std::nullopt);

  user_data->SetAutoSuggestedTabForTesting(otr_tab.GetHandle());
  EXPECT_EQ(user_data->GetAutoSuggestedTabHandle(), std::nullopt);
}

TEST_F(
    ContextualTasksWebContentsUserDataMockTimeTest,
    HandleOnSubmitQueryRequest_ResetAudioCaptureAndPanelDeactivationClearAuthorization) {
  ChromePermissionsClient::GetInstance();
  std::optional<display::test::TestScreen> test_screen;
  if (!display::Screen::HasScreen()) {
    test_screen.emplace(/*create_display=*/true, /*register_screen=*/true);
  }
  content::WebContentsTester::For(web_contents_)
      ->NavigateAndCommit(
          GURL(permissions::MockPermissionRequest::kDefaultOrigin));

  permissions::PermissionRequestManager::CreateForWebContents(web_contents_);
  auto* permission_request_manager =
      permissions::PermissionRequestManager::FromWebContents(web_contents_);
  ASSERT_NE(permission_request_manager, nullptr);
  auto prompt_factory =
      std::make_unique<permissions::MockPermissionPromptFactory>(
          permission_request_manager);
  permission_request_manager->DocumentOnLoadCompletedInPrimaryMainFrame();
  task_environment_.FastForwardBy(base::Milliseconds(1));

  InitVoiceSubmitSession();

  // 1. `ResetAudioCapture()` clears the post-stop audio capture grace window.
  AttachUploadedTab(/*tab_id=*/1, /*context_id=*/101);
  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  std::unique_ptr<content::MediaStreamUI> mic_stream =
      StartAudioCapture(web_contents_);
  task_environment_.FastForwardBy(base::Seconds(6));
  ASSERT_FALSE(web_contents_->HasRecentInteraction());
  mic_stream.reset();

  user_data_->ResetAudioCapture();
  EXPECT_EQ(SubmitQuery("after ResetAudioCapture").added_contexts_size(), 0);

  // 2. `ResetAudioCapture()` clears a pending microphone permission grant.
  AttachUploadedTab(/*tab_id=*/2, /*context_id=*/202);
  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  permission_request_manager->AddRequest(
      web_contents_->GetPrimaryMainFrame(),
      std::make_unique<permissions::MockPermissionRequest>(
          permissions::RequestType::kMicStream,
          permissions::PermissionRequestGestureType::GESTURE));
  task_environment_.FastForwardBy(base::Milliseconds(1));
  ASSERT_TRUE(permission_request_manager->IsRequestInProgress());
  task_environment_.FastForwardBy(base::Seconds(10));
  ASSERT_FALSE(web_contents_->HasRecentInteraction());
  permission_request_manager->Accept(/*prompt_options=*/std::monostate());
  task_environment_.FastForwardBy(base::Milliseconds(50));

  user_data_->ResetAudioCapture();
  mic_stream = StartAudioCapture(web_contents_);
  EXPECT_EQ(SubmitQuery("after reset pending grant").added_contexts_size(), 0);
  mic_stream.reset();

  // 3. `ContextualTasksPermissionController::DeactivateWebContents()` stops
  // active capture and clears the post-stop submit grace window.
  AttachUploadedTab(/*tab_id=*/3, /*context_id=*/303);
  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  scoped_refptr<MediaStreamCaptureIndicator> indicator =
      MediaCaptureDevicesDispatcher::GetInstance()
          ->GetMediaStreamCaptureIndicator();
  blink::mojom::StreamDevices devices;
  devices.audio_device = blink::MediaStreamDevice(
      blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE, "mic_id", "Mic");
  bool audio_stopped = false;
  std::unique_ptr<content::MediaStreamUI> active_stream =
      indicator->RegisterMediaStream(web_contents_, devices);
  active_stream->OnStarted(
      base::BindLambdaForTesting([&audio_stopped, &active_stream]() {
        audio_stopped = true;
        active_stream.reset();
      }),
      content::MediaStreamUI::SourceCallback(), std::string(), {},
      content::MediaStreamUI::StateChangeCallback());
  task_environment_.FastForwardBy(base::Seconds(6));
  ASSERT_FALSE(web_contents_->HasRecentInteraction());

  ContextualTasksPermissionController permission_controller(
      /*browser_window=*/nullptr);
  permission_controller.DeactivateWebContents(web_contents_);
  EXPECT_TRUE(audio_stopped);
  EXPECT_EQ(SubmitQuery("after panel deactivation").added_contexts_size(), 0);
  prompt_factory.reset();
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       SidePanelWebContents_ResolvesBrowserWindowAndRecordsHandshakeTime) {
  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  ASSERT_NE(user_data, nullptr);
  EXPECT_EQ(user_data->GetBrowserWindowInterface(), nullptr);

  ui::UnownedUserDataHost unowned_user_data_host;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_window;
  ON_CALL(mock_browser_window, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(unowned_user_data_host));
  testing::NiceMock<MockContextualTasksPanelController> mock_panel_controller(
      &mock_browser_window);

  webui::SetBrowserWindowInterface(web_contents_, &mock_browser_window);
  EXPECT_EQ(user_data->GetBrowserWindowInterface(), &mock_browser_window);

  // Handshake completion records side-panel handshake latency once per page.
  EXPECT_CALL(mock_panel_controller,
              RecordTimeToHandshakeComplete(web_contents_.get()))
      .Times(1);
  user_data->OnHandshakeComplete();
  user_data->OnHandshakeComplete();

  webui::SetBrowserWindowInterface(web_contents_, nullptr);
  EXPECT_EQ(user_data->GetBrowserWindowInterface(), nullptr);
}

namespace {

// Context controller mock that tracks observers and notifies
// `OnControllerDestroyed()` in its destructor, matching
// `ComposeboxQueryController::~ComposeboxQueryController()`.
class DestroyingContextController
    : public testing::NiceMock<
          contextual_search::MockContextualSearchContextController> {
 public:
  explicit DestroyingContextController(
      base::OnceClosure on_destroying = base::NullCallback())
      : on_destroying_(std::move(on_destroying)) {
    ON_CALL(*this, AddObserver(testing::_))
        .WillByDefault([this](ContextUploadStatusObserver* observer) {
          observers_.AddObserver(observer);
        });
    ON_CALL(*this, RemoveObserver(testing::_))
        .WillByDefault([this](ContextUploadStatusObserver* observer) {
          observers_.RemoveObserver(observer);
        });
    ON_CALL(*this, AsWeakPtr()).WillByDefault([this]() {
      return weak_factory_.GetWeakPtr();
    });
  }

  ~DestroyingContextController() override {
    if (on_destroying_) {
      std::move(on_destroying_).Run();
    }
    observers_.Notify(&ContextUploadStatusObserver::OnControllerDestroyed);
  }

 private:
  base::OnceClosure on_destroying_;
  base::ObserverList<ContextUploadStatusObserver> observers_;
  base::WeakPtrFactory<contextual_search::ContextualSearchContextController>
      weak_factory_{this};
};

// Session handle mock that owns a `DestroyingContextController` so destroying
// `ContextualSearchWebContentsHelper` synchronously destroys the controller.
class OwningControllerSessionHandle
    : public testing::NiceMock<
          contextual_search::MockContextualSearchSessionHandle> {
 public:
  explicit OwningControllerSessionHandle(
      std::unique_ptr<DestroyingContextController> controller)
      : controller_(std::move(controller)) {
    ON_CALL(*this, GetController()).WillByDefault([this]() {
      return controller_.get();
    });
    ON_CALL(*this, CreateContextToken()).WillByDefault([]() {
      return base::UnguessableToken::Create();
    });
  }

  ~OwningControllerSessionHandle() override = default;

  void DestroyController() { controller_.reset(); }

 private:
  std::unique_ptr<DestroyingContextController> controller_;
};

class DummyUserData : public base::SupportsUserData::Data {};

void FlushCurrentSequence() {
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

}  // namespace

TEST_F(ContextualTasksWebContentsUserDataTest,
       WebContentsTeardownWithPendingSubmit_DoesNotRecreateUserData) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      lens::features::kLensSendUrlsInComposeboxes);

  bool helper_destroyed_before_user_data = false;
  int submit_response_count = 0;

  // Vary the number of user-data entries across attempts so
  // `absl::flat_hash_map` allocates distinct table capacities/slabs and hits
  // the teardown order where `ContextualSearchWebContentsHelper` is destroyed
  // before `ContextualTasksWebContentsUserData` inside `~SupportsUserData()`.
  std::array<int, 128> dummy_keys{};
  for (size_t attempt = 0; attempt < 32 && !helper_destroyed_before_user_data;
       ++attempt) {
    bool user_data_destroyed = false;
    std::unique_ptr<content::WebContents> contents =
        content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                          nullptr);
    for (size_t i = 0; i < std::min(attempt * 4, dummy_keys.size()); ++i) {
      contents->SetUserData(&dummy_keys[i], std::make_unique<DummyUserData>());
    }

    auto controller = std::make_unique<DestroyingContextController>(
        base::BindLambdaForTesting(
            [&helper_destroyed_before_user_data, &user_data_destroyed]() {
              if (!user_data_destroyed) {
                helper_destroyed_before_user_data = true;
              }
            }));
    auto session_handle =
        std::make_unique<OwningControllerSessionHandle>(std::move(controller));

    ContextualSearchWebContentsHelper::GetOrCreateForWebContents(contents.get())
        ->SetTaskSession(std::nullopt, std::move(session_handle),
                         /*input_state_model=*/nullptr);

    auto* user_data =
        ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
            contents.get());
    user_data->OnHandshakeComplete();
    // `base::Owned` destroys the `ScopedClosureRunner` immediately when
    // `~ContextualTasksWebContentsUserData()` destroys this callback.
    user_data->SetSearchMessageDispatcherForTesting(base::BindRepeating(
        [](int* response_count, base::ScopedClosureRunner*,
           const lens::ClientToSearchMessage& message) {
          if (message.has_on_submit_query_response()) {
            ++(*response_count);
          }
        },
        base::Unretained(&submit_response_count),
        base::Owned(std::make_unique<base::ScopedClosureRunner>(
            base::BindLambdaForTesting(
                [&user_data_destroyed]() { user_data_destroyed = true; })))));

    content::WebContentsTester::For(contents.get())
        ->TestDidReceiveMouseDownEvent();
    user_data->HandleOnSubmitQueryRequest("check https://example.com");
    ASSERT_TRUE(user_data->submit_pending());

    // Destroy `WebContents` while `UploadTracker` is observing the controller.
    contents.reset();
  }

  FlushCurrentSequence();
  ASSERT_TRUE(helper_destroyed_before_user_data);
  EXPECT_EQ(submit_response_count, 0);
}

TEST_F(
    ContextualTasksWebContentsUserDataTest,
    WebContentsDestroyed_AbandonsPendingSubmitDuringEarlierObserverTeardown) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      lens::features::kLensSendUrlsInComposeboxes);

  std::unique_ptr<content::WebContents> contents =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);

  // Register an observer before `ContextualTasksWebContentsUserData` so its
  // `WebContentsDestroyed()` destroys the controller while
  // `web_contents->IsBeingDestroyed()` is true and before
  // `ContextualTasksWebContentsUserData::WebContentsDestroyed()` runs.
  class EarlierTeardownObserver : public content::WebContentsObserver {
   public:
    EarlierTeardownObserver(content::WebContents* contents,
                            base::OnceClosure on_destroyed)
        : content::WebContentsObserver(contents),
          on_destroyed_(std::move(on_destroyed)) {}

    void WebContentsDestroyed() override {
      if (on_destroyed_) {
        std::move(on_destroyed_).Run();
      }
    }

   private:
    base::OnceClosure on_destroyed_;
  };

  OwningControllerSessionHandle* session_handle_ptr = nullptr;
  ContextualTasksWebContentsUserData* user_data_ptr = nullptr;
  bool observer_ran = false;
  bool got_session_handle_during_teardown = true;
  bool submit_pending_after_controller_destroyed = true;

  EarlierTeardownObserver earlier_observer(
      contents.get(), base::BindLambdaForTesting([&]() {
        observer_ran = true;
        session_handle_ptr->DestroyController();
        got_session_handle_during_teardown =
            user_data_ptr->GetOrCreateContextualSessionHandle() != nullptr;
        submit_pending_after_controller_destroyed =
            user_data_ptr->submit_pending();
        session_handle_ptr = nullptr;
        user_data_ptr = nullptr;
      }));

  auto session_handle = std::make_unique<OwningControllerSessionHandle>(
      std::make_unique<DestroyingContextController>());
  session_handle_ptr = session_handle.get();
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(contents.get())
      ->SetTaskSession(std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  user_data_ptr = ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
      contents.get());
  user_data_ptr->OnHandshakeComplete();

  int submit_response_count = 0;
  user_data_ptr->SetSearchMessageDispatcherForTesting(
      base::BindLambdaForTesting(
          [&submit_response_count](const lens::ClientToSearchMessage& message) {
            if (message.has_on_submit_query_response()) {
              ++submit_response_count;
            }
          }));

  content::WebContentsTester::For(contents.get())
      ->TestDidReceiveMouseDownEvent();
  user_data_ptr->HandleOnSubmitQueryRequest("check https://example.com");
  ASSERT_TRUE(user_data_ptr->submit_pending());

  contents.reset();
  FlushCurrentSequence();

  EXPECT_TRUE(observer_ran);
  EXPECT_FALSE(got_session_handle_during_teardown);
  EXPECT_FALSE(submit_pending_after_controller_destroyed);
  EXPECT_EQ(submit_response_count, 0);
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       NonTeardownControllerDestruction_StillFinishesPendingSubmit) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      lens::features::kLensSendUrlsInComposeboxes);

  auto session_handle = std::make_unique<OwningControllerSessionHandle>(
      std::make_unique<DestroyingContextController>());
  OwningControllerSessionHandle* session_handle_ptr = session_handle.get();
  ContextualSearchWebContentsHelper::GetOrCreateForWebContents(web_contents_)
      ->SetTaskSession(std::nullopt, std::move(session_handle),
                       /*input_state_model=*/nullptr);

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents_);
  user_data->OnHandshakeComplete();

  int submit_response_count = 0;
  user_data->SetSearchMessageDispatcherForTesting(base::BindLambdaForTesting(
      [&submit_response_count](const lens::ClientToSearchMessage& message) {
        if (message.has_on_submit_query_response()) {
          ++submit_response_count;
        }
      }));

  content::WebContentsTester::For(web_contents_)
      ->TestDidReceiveMouseDownEvent();
  user_data->HandleOnSubmitQueryRequest("check https://example.com");
  ASSERT_TRUE(user_data->submit_pending());
  EXPECT_EQ(submit_response_count, 0);

  // Destroying the controller while the `WebContents` is alive finishes the
  // pending submit so AIM does not hang waiting for a response.
  session_handle_ptr->DestroyController();
  FlushCurrentSequence();

  EXPECT_FALSE(user_data->submit_pending());
  EXPECT_EQ(submit_response_count, 1);

  user_data->SetSearchMessageDispatcherForTesting(base::NullCallback());
}

namespace {

// RAII harness for side-panel implicit-tab swap tests that owns the mock
// browser/panel/tab-list state, records outbound search and tab-context
// notifications, and detaches stack-bound state on teardown.
class ImplicitTabSwapTestHarness {
 public:
  // `profile`, `factory`, and `panel_web_contents` must be non-null and
  // outlive this harness.
  ImplicitTabSwapTestHarness(TestingProfile* profile,
                             content::TestWebContentsFactory* factory,
                             content::WebContents* panel_web_contents,
                             std::optional<base::Uuid> task_id = std::nullopt)
      : profile_(CHECK_DEREF(profile)),
        web_contents_factory_(CHECK_DEREF(factory)),
        panel_web_contents_(CHECK_DEREF(panel_web_contents)),
        tab_list_registration_(mock_browser_window_.GetUnownedUserDataHost(),
                               mock_tab_list_),
        mock_panel_controller_(&mock_browser_window_) {
    SetUpMockBrowserAndPanel();
    SetUpSessionAndDispatchers(task_id);
  }

  ~ImplicitTabSwapTestHarness() {
    tab_context_sub_ = {};
    if (user_data_) {
      user_data_->SetSearchMessageDispatcherForTesting(base::NullCallback());
      user_data_ = nullptr;
    }
    session_handle_ = nullptr;
    active_tab_ = nullptr;
    webui::SetBrowserWindowInterface(&panel_web_contents_.get(), nullptr);
  }

  tabs::MockTabInterface& AddTab(const GURL& url,
                                 const std::u16string& title = u"") {
    content::WebContents* contents =
        web_contents_factory_->CreateWebContents(&profile_.get());
    sessions::SessionTabHelper::CreateForWebContents(contents,
                                                     base::NullCallback());
    content::WebContentsTester::For(contents)->NavigateAndCommit(url);
    if (!title.empty()) {
      content::WebContentsTester::For(contents)->SetTitle(title);
    }

    auto tab = std::make_unique<tabs::MockTabInterface>();
    ON_CALL(*tab, GetContents()).WillByDefault(testing::Return(contents));
    ON_CALL(*tab, GetProfile()).WillByDefault(testing::Return(&profile_.get()));
    ON_CALL(*tab, GetURL()).WillByDefault([contents]() {
      return contents->GetLastCommittedURL();
    });
    ON_CALL(*tab, GetBrowserWindowInterface())
        .WillByDefault(testing::Return(&mock_browser_window_));

    tabs::MockTabInterface* tab_ptr = tab.get();
    owned_tabs_.push_back(std::move(tab));
    if (!active_tab_) {
      active_tab_ = tab_ptr;
    }
    return *tab_ptr;
  }

  void SetActiveTab(tabs::TabInterface* tab) { active_tab_ = tab; }

  void ClearEvents() {
    context_library_active_events_.clear();
    reported_tab_counts_.clear();
    context_states_.clear();
    subscriber_attached_counts_.clear();
    subscriber_first_urls_.clear();
  }

  contextual_search::MockContextualSearchSessionHandle& session_handle() {
    return *session_handle_;
  }
  ContextualTasksWebContentsUserData& user_data() { return *user_data_; }
  const std::vector<bool>& context_library_active_events() const {
    return context_library_active_events_;
  }
  const std::vector<int32_t>& reported_tab_counts() const {
    return reported_tab_counts_;
  }
  const std::vector<
      lens::ClientToSearchMessage::OnContextStateChanged::ContextState>&
  context_states() const {
    return context_states_;
  }
  const std::vector<size_t>& subscriber_attached_counts() const {
    return subscriber_attached_counts_;
  }
  const std::vector<GURL>& subscriber_first_urls() const {
    return subscriber_first_urls_;
  }

 private:
  void SetUpMockBrowserAndPanel() {
    ON_CALL(mock_panel_controller_, IsPanelOpenForContextualTask())
        .WillByDefault(testing::Return(true));
    ON_CALL(mock_panel_controller_, GetActiveWebContents())
        .WillByDefault(testing::Return(&panel_web_contents_.get()));
    ON_CALL(mock_tab_list_, GetActiveTab()).WillByDefault([this]() {
      return active_tab_.get();
    });
    ON_CALL(mock_tab_list_, GetAllTabs()).WillByDefault([this]() {
      std::vector<tabs::TabInterface*> tabs;
      tabs.reserve(owned_tabs_.size());
      for (const auto& tab : owned_tabs_) {
        tabs.push_back(tab.get());
      }
      return tabs;
    });
    webui::SetBrowserWindowInterface(&panel_web_contents_.get(),
                                     &mock_browser_window_);
  }

  void SetUpSessionAndDispatchers(std::optional<base::Uuid> task_id) {
    auto session = std::make_unique<testing::NiceMock<
        contextual_search::MockContextualSearchSessionHandle>>();
    session_handle_ = session.get();
    ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
        &panel_web_contents_.get())
        ->SetTaskSession(task_id, std::move(session),
                         /*input_state_model=*/nullptr);

    user_data_ = ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
        &panel_web_contents_.get());
    user_data_->SetSearchMessageDispatcherForTesting(
        base::BindRepeating(&ImplicitTabSwapTestHarness::RecordSearchMessage,
                            // Cleared in `~ImplicitTabSwapTestHarness()`.
                            base::Unretained(this)));
    tab_context_sub_ =
        session_handle_->SubscribeTabContext(base::BindLambdaForTesting(
            [this](const contextual_search::TabContextState& state) {
              subscriber_attached_counts_.push_back(state.attached.size());
              subscriber_first_urls_.push_back(
                  state.attached.empty() ? GURL() : state.attached[0].url);
            }));
  }

  void RecordSearchMessage(const lens::ClientToSearchMessage& message) {
    if (message.has_inject_chrome_input() &&
        message.inject_chrome_input().input_type() ==
            lens::ClientToSearchMessage::InjectChromeInput::CONTEXT_LIBRARY) {
      context_library_active_events_.push_back(
          message.inject_chrome_input().is_active());
    }
    if (message.has_on_context_library_state_changed()) {
      reported_tab_counts_.push_back(
          message.on_context_library_state_changed().tab_count());
    }
    if (message.has_on_context_state_changed()) {
      context_states_.push_back(
          message.on_context_state_changed().context_state());
    }
  }

  const raw_ref<TestingProfile> profile_;
  const raw_ref<content::TestWebContentsFactory> web_contents_factory_;
  const raw_ref<content::WebContents> panel_web_contents_;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_window_;
  testing::NiceMock<MockTabListInterface> mock_tab_list_;
  ui::ScopedUnownedUserData<TabListInterface> tab_list_registration_;
  testing::NiceMock<MockContextualTasksPanelController> mock_panel_controller_;
  std::vector<std::unique_ptr<tabs::MockTabInterface>> owned_tabs_;
  raw_ptr<tabs::TabInterface> active_tab_ = nullptr;
  raw_ptr<contextual_search::MockContextualSearchSessionHandle>
      session_handle_ = nullptr;
  raw_ptr<ContextualTasksWebContentsUserData> user_data_ = nullptr;
  base::CallbackListSubscription tab_context_sub_;

  std::vector<bool> context_library_active_events_;
  std::vector<int32_t> reported_tab_counts_;
  std::vector<lens::ClientToSearchMessage::OnContextStateChanged::ContextState>
      context_states_;
  std::vector<size_t> subscriber_attached_counts_;
  std::vector<GURL> subscriber_first_urls_;
};

}  // namespace

TEST_F(ContextualTasksWebContentsUserDataTest,
       UpdateImplicitTabContext_TabSwitchDoesNotDropContextLibrary) {
  ImplicitTabSwapTestHarness harness(
      profile_.get(), web_contents_factory_.get(), web_contents_.get());
  const GURL url1("https://example.com/tab-1");
  const GURL url2("https://example.com/tab-2");
  harness.AddTab(url1, u"Tab 1");
  tabs::MockTabInterface& tab2 = harness.AddTab(url2, u"Tab 2");

  // Initial handshake mounts `CONTEXT_LIBRARY` with `tab1` as the sole
  // implicit tab.
  harness.user_data().OnHandshakeComplete();
  ASSERT_THAT(harness.context_library_active_events(),
              testing::ElementsAre(true));
  ASSERT_THAT(harness.reported_tab_counts(), testing::ElementsAre(1));
  ASSERT_EQ(harness.user_data().GetSelectedTabs().size(), 1u);
  ASSERT_EQ(harness.user_data().GetSelectedTabs()[0].url, url1);

  harness.ClearEvents();

  // Switching to eligible `tab2` replaces the implicit tab without emitting a
  // transient `CONTEXT_LIBRARY` unmount, `tab_count = 0`, `CONTEXT_STATE_NONE`,
  // or empty subscriber update.
  harness.SetActiveTab(&tab2);
  harness.user_data().UpdateImplicitTabContext();

  EXPECT_TRUE(harness.context_library_active_events().empty());
  EXPECT_TRUE(harness.reported_tab_counts().empty());
  EXPECT_TRUE(harness.context_states().empty());
  EXPECT_THAT(harness.subscriber_attached_counts(), testing::ElementsAre(1u));
  EXPECT_THAT(harness.subscriber_first_urls(), testing::ElementsAre(url2));
  EXPECT_TRUE(
      harness.user_data().GetPageSearchDebugState().context_library_is_active);
  ASSERT_EQ(harness.user_data().GetSelectedTabs().size(), 1u);
  EXPECT_EQ(harness.user_data().GetSelectedTabs()[0].url, url2);
  EXPECT_EQ(harness.user_data().GetAutoSuggestedTabHandle(), tab2.GetHandle());
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       UpdateImplicitTabContext_SameTabNavigationDoesNotDropContextLibrary) {
  base::test::ScopedFeatureList feature_list{
      lens::features::kLensDeleteContextOnPageNavigation};

  auto* mock_tasks_service =
      static_cast<testing::NiceMock<MockContextualTasksService>*>(
          ContextualTasksServiceFactory::GetInstance()->SetTestingFactoryAndUse(
              profile_.get(),
              base::BindRepeating([](content::BrowserContext*)
                                      -> std::unique_ptr<KeyedService> {
                return std::make_unique<
                    testing::NiceMock<MockContextualTasksService>>();
              })));
  ASSERT_NE(mock_tasks_service, nullptr);

  const base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ImplicitTabSwapTestHarness harness(profile_.get(),
                                     web_contents_factory_.get(),
                                     web_contents_.get(), task_id);
  const GURL url1("https://example.com/page-1");
  const GURL url2("https://example.com/page-2");
  tabs::MockTabInterface& tab = harness.AddTab(url1, u"Page 1");

  // Verify synchronous extension-frame notifications triggered during
  // `RemoveTabFromTaskState()` wait until the replacement tab is attached.
  static constexpr int kFakeFrameHandler = 0;
  std::vector<size_t> extension_frame_tab_counts;
  std::vector<GURL> extension_frame_first_urls;
  harness.user_data().RegisterExtensionFrame(&kFakeFrameHandler);
  base::ScopedClosureRunner unregister_frame(base::BindOnce(
      &ContextualTasksWebContentsUserData::UnregisterExtensionFrame,
      harness.user_data().AsWeakPtr(), &kFakeFrameHandler));
  harness.user_data().UpdateExtensionFrameBound(
      &kFakeFrameHandler, /*is_page_bound=*/true, base::NullCallback(),
      base::BindLambdaForTesting([&]() {
        const auto& attached =
            harness.session_handle().GetTabContextState().attached;
        extension_frame_tab_counts.push_back(attached.size());
        extension_frame_first_urls.push_back(
            attached.empty() ? GURL() : attached[0].url);
      }));

  harness.user_data().OnHandshakeComplete();
  ASSERT_THAT(harness.context_library_active_events(),
              testing::ElementsAre(true));
  ASSERT_THAT(harness.reported_tab_counts(), testing::ElementsAre(1));
  ASSERT_EQ(harness.user_data().GetSelectedTabs().size(), 1u);
  ASSERT_EQ(harness.user_data().GetSelectedTabs()[0].url, url1);

  harness.ClearEvents();
  extension_frame_tab_counts.clear();
  extension_frame_first_urls.clear();

  EXPECT_CALL(*mock_tasks_service, DetachUrlFromTask(task_id, url1))
      .WillOnce([&harness](const base::Uuid&, const GURL&) {
        harness.user_data().NotifyExtensionFramesTabContextUpdated();
      });

  // Navigating the sole implicit tab to another eligible URL evicts `url1` and
  // attaches `url2` without emitting a transient `CONTEXT_LIBRARY` unmount,
  // `tab_count = 0`, `CONTEXT_STATE_NONE`, or empty subscriber update.
  content::WebContentsTester::For(tab.GetContents())->NavigateAndCommit(url2);
  content::WebContentsTester::For(tab.GetContents())->SetTitle(u"Page 2");
  harness.user_data().UpdateImplicitTabContext();

  EXPECT_TRUE(harness.context_library_active_events().empty());
  EXPECT_TRUE(harness.reported_tab_counts().empty());
  EXPECT_TRUE(harness.context_states().empty());
  EXPECT_THAT(harness.subscriber_attached_counts(), testing::ElementsAre(1u));
  EXPECT_THAT(harness.subscriber_first_urls(), testing::ElementsAre(url2));
  EXPECT_THAT(extension_frame_tab_counts, testing::ElementsAre(1u));
  EXPECT_THAT(extension_frame_first_urls, testing::ElementsAre(url2));
  EXPECT_TRUE(
      harness.user_data().GetPageSearchDebugState().context_library_is_active);
  ASSERT_EQ(harness.user_data().GetSelectedTabs().size(), 1u);
  EXPECT_EQ(harness.user_data().GetSelectedTabs()[0].url, url2);
  EXPECT_EQ(harness.user_data().GetAutoSuggestedTabHandle(), tab.GetHandle());
}

TEST_F(ContextualTasksWebContentsUserDataTest,
       UpdateImplicitTabContext_IneligibleTabUnmountsContextLibrary) {
  base::test::ScopedFeatureList feature_list{
      lens::features::kLensDeleteContextOnPageNavigation};

  ImplicitTabSwapTestHarness harness(
      profile_.get(), web_contents_factory_.get(), web_contents_.get());
  const GURL eligible_url("https://example.com/eligible");
  const GURL ineligible_url("about:blank");
  tabs::MockTabInterface& eligible_tab =
      harness.AddTab(eligible_url, u"Eligible");
  tabs::MockTabInterface& ineligible_tab = harness.AddTab(ineligible_url);

  harness.user_data().OnHandshakeComplete();
  ASSERT_THAT(harness.context_library_active_events(),
              testing::ElementsAre(true));
  ASSERT_THAT(harness.reported_tab_counts(), testing::ElementsAre(1));

  // 1. Switching to an ineligible tab flushes the removal and unmounts
  // `CONTEXT_LIBRARY`.
  harness.ClearEvents();
  harness.SetActiveTab(&ineligible_tab);
  harness.user_data().UpdateImplicitTabContext();

  EXPECT_THAT(harness.context_library_active_events(),
              testing::ElementsAre(false));
  EXPECT_THAT(harness.reported_tab_counts(), testing::ElementsAre(0));
  EXPECT_THAT(harness.subscriber_attached_counts(), testing::ElementsAre(0u));
  EXPECT_FALSE(
      harness.user_data().GetPageSearchDebugState().context_library_is_active);
  EXPECT_TRUE(harness.user_data().GetSelectedTabs().empty());
  EXPECT_FALSE(harness.user_data().GetAutoSuggestedTabHandle().has_value());

  // 2. Switching back to the eligible tab re-mounts `CONTEXT_LIBRARY`, and
  // navigating that tab to `about:blank` flushes eviction and unmounts it.
  harness.ClearEvents();
  harness.SetActiveTab(&eligible_tab);
  harness.user_data().UpdateImplicitTabContext();
  ASSERT_THAT(harness.context_library_active_events(),
              testing::ElementsAre(true));
  ASSERT_THAT(harness.reported_tab_counts(), testing::ElementsAre(1));

  harness.ClearEvents();
  content::WebContentsTester::For(eligible_tab.GetContents())
      ->NavigateAndCommit(ineligible_url);
  harness.user_data().UpdateImplicitTabContext();

  EXPECT_THAT(harness.context_library_active_events(),
              testing::ElementsAre(false));
  EXPECT_THAT(harness.reported_tab_counts(), testing::ElementsAre(0));
  EXPECT_THAT(harness.subscriber_attached_counts(), testing::ElementsAre(0u));
  EXPECT_FALSE(
      harness.user_data().GetPageSearchDebugState().context_library_is_active);
  EXPECT_TRUE(harness.user_data().GetSelectedTabs().empty());
  EXPECT_FALSE(harness.user_data().GetAutoSuggestedTabHandle().has_value());
}

}  // namespace contextual_tasks
