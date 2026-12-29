// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/omnibox_everywhere/omnibox_everywhere_handler.h"

#include <memory>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/rtl.h"
#include "base/memory/raw_ptr.h"
#include "base/notreached.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/icu_test_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/autocomplete/chrome_aim_eligibility_service.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/contextual_search/contextual_search_service_factory.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_init_params.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/search_engines/template_url_service_test_util.h"
#include "chrome/browser/signin/signin_util.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/desktop_windows/desktop_window_service.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/desktop_windows/window_chips.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_fre_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_prefs.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere_service.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere_service_factory.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/searchbox_utils.h"
#include "chrome/browser/ui/webui/omnibox_everywhere/composebox_everywhere_handler.h"
#include "chrome/browser/ui/webui/omnibox_everywhere/debug/omnibox_everywhere_debug.mojom.h"
#include "chrome/browser/ui/webui/omnibox_everywhere/mojom/omnibox_everywhere.mojom.h"
#include "chrome/browser/ui/webui/omnibox_everywhere/omnibox_everywhere_file_selector.h"
#include "chrome/browser/ui/webui/omnibox_everywhere/omnibox_everywhere_page_handler.h"
#include "chrome/browser/ui/webui/omnibox_everywhere/omnibox_everywhere_ui.h"
#include "chrome/browser/ui/webui/searchbox/contextual_searchbox_test_utils.h"
#include "chrome/browser/ui/webui/searchbox/searchbox_test_utils.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/test/bookmark_test_helpers.h"
#include "components/contextual_search/contextual_search_service.h"
#include "components/contextual_search/pref_names.h"
#include "components/keyed_service/content/browser_context_keyed_service_factory.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/autocomplete_match_type.h"
#include "components/omnibox/browser/omnibox_client.h"
#include "components/omnibox/browser/searchbox.mojom.h"
#include "components/omnibox/common/input_state.h"
#include "components/prefs/pref_service.h"
#include "components/search/search.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "components/variations/scoped_variations_ids_provider.h"
#include "content/public/browser/desktop_media_id.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/desktop_capture_test_utils.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_web_ui.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/base/url_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_capturer.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_frame.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/shell_dialogs/fake_select_file_dialog.h"
#include "url/gurl.h"

namespace {

constexpr char kVoiceSearchQueryParameterKey[] = "gs_ivs";
constexpr char kVoiceSearchQueryParameterValue[] = "1";
// Used by these tests as a proxy for "the query was routed to AI Mode". It is
// emitted by `ContextualSearchboxHandler::ContextualizeQueryAndOpenUrl()`,
// which `ContextualSearchboxHandler::SubmitQuery()` calls to send a query to
// AI Mode.
constexpr char kAiModeQuerySubmittedHistogram[] =
    "ContextualSearch.SmartTabSharing.ThreadWithTabsSubmitted";

class TestingAimEligibilityService : public ChromeAimEligibilityService {
 public:
  explicit TestingAimEligibilityService(Profile* profile,
                                        bool is_fusebox_eligible)
      : ChromeAimEligibilityService(*profile->GetPrefs(),
                                    /*template_url_service=*/nullptr,
                                    /*url_loader_factory=*/nullptr,
                                    /*identity_manager=*/nullptr,
                                    /*configuration=*/{}),
        is_fusebox_eligible_(is_fusebox_eligible) {}

  variations::VariationsService* GetVariationsService() const override {
    return nullptr;
  }

  bool IsAimEligible() const override { return is_fusebox_eligible_; }
  bool IsFuseboxEligible() const override { return is_fusebox_eligible_; }
  bool IsAimAllowedByDse() const override { return is_fusebox_eligible_; }

  base::CallbackListSubscription RegisterEligibilityChangedCallback(
      base::RepeatingClosure callback) override {
    return callback_list_.Add(std::move(callback));
  }

  void SetFuseboxEligible(bool eligible) {
    is_fusebox_eligible_ = eligible;
    callback_list_.Notify();
  }

 private:
  bool is_fusebox_eligible_;
  base::RepeatingClosureList callback_list_;
};

// An AimEligibilityService that computes AI Mode eligibility from the real
// default search engine. Only the server and feature/policy inputs are fixed,
// so eligibility follows `IsAimAllowedByDse()`.
class DseDrivenAimEligibilityService : public ChromeAimEligibilityService {
 public:
  DseDrivenAimEligibilityService(Profile* profile,
                                 TemplateURLService* template_url_service)
      : ChromeAimEligibilityService(*profile->GetPrefs(),
                                    template_url_service,
                                    // Null, so no server request is sent.
                                    /*url_loader_factory=*/nullptr,
                                    /*identity_manager=*/nullptr,
                                    /*configuration=*/{}) {}

  variations::VariationsService* GetVariationsService() const override {
    return nullptr;
  }
  bool IsServerEligibilityEnabled() const override { return false; }
  bool IsAimAllowedByFeatureAndPolicy() const override { return true; }
};

class MockOmniboxEverywhereService : public OmniboxEverywhereService {
 public:
  explicit MockOmniboxEverywhereService(Profile* profile)
      : OmniboxEverywhereService(profile) {
    ON_CALL(*this, IsPopupVisibleForProfile)
        .WillByDefault(testing::Return(true));
  }
  ~MockOmniboxEverywhereService() override = default;

  MOCK_METHOD(void,
              OpenUrl,
              (const GURL& url,
               ui::mojom::WindowOpenDisposition disposition,
               ui::PageTransition transition,
               const std::string& extra_headers,
               base::OnceCallback<void(content::NavigationHandle&)>
                   navigation_handle_callback),
              (override));
  MOCK_METHOD(void,
              OpenUrlInNewWindow,
              (const GURL& url,
               ui::PageTransition transition,
               const std::string& extra_headers,
               base::OnceCallback<void(content::NavigationHandle&)>
                   navigation_handle_callback),
              (override));
  MOCK_METHOD(void, ShowProfilePicker, (), (override));
  MOCK_METHOD(void,
              SwitchToProfile,
              (const base::FilePath& profile_path, gfx::NativeWindow context),
              (override));
  MOCK_METHOD(void, HidePopup, (), (override));
  MOCK_METHOD(bool, IsPopupVisibleForProfile, (), (const, override));
  MOCK_METHOD(omnibox_everywhere::DesktopWindowService*,
              GetDesktopWindowService,
              (),
              (override));
  MOCK_METHOD(void, OnLensSearchClicked, (), (override));
  MOCK_METHOD(void,
              ShowScreenshotDisclosureDialog,
              (base::OnceClosure on_accepted, base::OnceClosure on_cancelled),
              (override));
  MOCK_METHOD(void, OnDrivePickerOpened, (), (override));
  MOCK_METHOD(void, OnDrivePickerClosed, (), (override));
  MOCK_METHOD(void, OnHotkeyDropdownOpened, (), (override));
  MOCK_METHOD(void, OnHotkeyDropdownClosed, (), (override));
  MOCK_METHOD(void,
              ShowRegionSelectOverlayForDisplays,
              (const RegionSelectDisplaysParams& params,
               RegionSelectDisplaysCallback callback),
              (override));
};

class MockDesktopWindowService
    : public omnibox_everywhere::DesktopWindowService {
 public:
  MOCK_METHOD(void, GetSnapshot, (SnapshotCallback callback), (override));
  MOCK_METHOD(void,
              GetCurrentWindow,
              (omnibox_everywhere::WindowId id, CurrentWindowCallback callback),
              (override));
};

class MockOmniboxEverywherePage : public omnibox_everywhere::mojom::Page {
 public:
  MOCK_METHOD(void, OnContextMenuClosed, (), (override));
  MOCK_METHOD(void, OnOverflowMenuClosed, (), (override));
  MOCK_METHOD(void,
              OpenComposebox,
              (omnibox_everywhere::mojom::ComposeboxInitialStatePtr),
              (override));
  MOCK_METHOD(void, OnContextUploadCancelled, (), (override));
  MOCK_METHOD(void, FocusInput, (), (override));
  MOCK_METHOD(void, OnDemoted, (), (override));
  MOCK_METHOD(
      void,
      UpdateOtherEligibleProfilesForSwitch,
      (std::vector<omnibox_everywhere::mojom::OtherEligibleProfileInfoPtr>),
      (override));

  mojo::PendingRemote<omnibox_everywhere::mojom::Page> BindAndGetRemote() {
    receiver_.reset();
    return receiver_.BindNewPipeAndPassRemote();
  }

  void FlushForTesting() { receiver_.FlushForTesting(); }

 private:
  mojo::Receiver<omnibox_everywhere::mojom::Page> receiver_{this};
};

class OmniboxEverywhereHandlerPublic : public OmniboxEverywhereHandler {
 public:
  using OmniboxEverywhereHandler::OmniboxEverywhereHandler;
  using SearchboxHandler::client;
  using SearchboxHandler::CreateAutocompleteMatch;
};

class OmniboxEverywhereHandlerTest
    : public ContextualSearchboxHandlerTestHarness {
 public:
  OmniboxEverywhereHandlerTest() {
    feature_list_.InitAndEnableFeature(omnibox::kOmniboxEverywhere);
  }
  ~OmniboxEverywhereHandlerTest() override = default;

  testing::NiceMock<MockOmniboxEverywhereService>* SetUpMockService() {
    return static_cast<testing::NiceMock<MockOmniboxEverywhereService>*>(
        OmniboxEverywhereServiceFactory::GetInstance()->SetTestingFactoryAndUse(
            profile(),
            base::BindRepeating([](content::BrowserContext* context)
                                    -> std::unique_ptr<KeyedService> {
              return std::make_unique<
                  testing::NiceMock<MockOmniboxEverywhereService>>(
                  Profile::FromBrowserContext(context));
            })));
  }

  TestingAimEligibilityService* SetUpAimEligibilityService(
      bool is_fusebox_eligible) {
    return static_cast<TestingAimEligibilityService*>(
        AimEligibilityServiceFactory::GetInstance()->SetTestingFactoryAndUse(
            profile(),
            base::BindRepeating(
                [](bool fusebox_eligible, content::BrowserContext* context)
                    -> std::unique_ptr<KeyedService> {
                  return std::make_unique<TestingAimEligibilityService>(
                      static_cast<TestingProfile*>(context), fusebox_eligible);
                },
                is_fusebox_eligible)));
  }

  TestingProfile::TestingFactories GetTestingFactories() const override {
    auto factories =
        ContextualSearchboxHandlerTestHarness::GetTestingFactories();
    factories.push_back(TestingProfile::TestingFactory{
        BookmarkModelFactory::GetInstance(),
        BookmarkModelFactory::GetDefaultFactory()});
    // Prevent the profile from creating its own OmniboxEverywhereService (and
    // therefore a second OmniboxEverywhereFreController observing the same
    // prefs). Tests use the standalone `mock_service_` instead, or install a
    // service explicitly via `SetTestingFactoryAndUse()`.
    factories.push_back(TestingProfile::TestingFactory{
        OmniboxEverywhereServiceFactory::GetInstance(),
        BrowserContextKeyedServiceFactory::TestingFactory()});
    return factories;
  }

  void SetUp() override {
    ContextualSearchboxHandlerTestHarness::SetUp();

    auto query_controller_config_params = std::make_unique<
        contextual_search::ContextualSearchContextController::ConfigParams>();
    auto query_controller_ptr = std::make_unique<MockQueryController>(
        /*identity_manager=*/nullptr, url_loader_factory(),
        version_info::Channel::UNKNOWN, "en-US", template_url_service(),
        /*variations_client=*/nullptr,
        std::move(query_controller_config_params));
    query_controller_ = query_controller_ptr.get();
    ON_CALL(*query_controller_, GetFileInfo)
        .WillByDefault(testing::Invoke(query_controller_.get(),
                                       &MockQueryController::FakeGetFileInfo));
    auto metrics_recorder_ptr =
        std::make_unique<MockContextualSearchMetricsRecorder>();

    contextual_session_handle_ =
        ContextualSearchServiceFactory::GetForProfile(profile())
            ->CreateSessionForTesting(std::move(query_controller_ptr),
                                      std::move(metrics_recorder_ptr));
    contextual_session_handle_->CheckSearchContentSharingSettings(
        profile()->GetPrefs());

    web_ui_.set_web_contents(web_contents());
    mock_service_ =
        std::make_unique<testing::NiceMock<MockOmniboxEverywhereService>>(
            profile());

    handler_ = std::make_unique<OmniboxEverywhereHandlerPublic>(
        handler_remote_.BindNewPipeAndPassReceiver(), page_.BindAndGetRemote(),
        /*metrics_reporter=*/nullptr, &web_ui_, mock_service_.get(),
        base::BindLambdaForTesting(
            [&]() { return contextual_session_handle_.get(); }));
  }

  void TearDown() override {
    if (g_browser_process && g_browser_process->local_state()) {
      g_browser_process->local_state()->ClearPref(
          omnibox_everywhere::prefs::kOmniboxEverywhereHotkey);
      g_browser_process->local_state()->ClearPref(
          omnibox_everywhere::prefs::kHotkeyEnabled);
    }
    handler_.reset();
    query_controller_ = nullptr;
    contextual_session_handle_.reset();
    mock_service_.reset();
    ContextualSearchboxHandlerTestHarness::TearDown();
  }

 protected:
  std::unique_ptr<OmniboxEverywhereHandler> CreateHandlerWithPage(
      MockSearchboxPage& mock_page,
      mojo::Remote<searchbox::mojom::PageHandler>& handler_remote) {
    return std::make_unique<OmniboxEverywhereHandler>(
        handler_remote.BindNewPipeAndPassReceiver(),
        mock_page.BindAndGetRemote(), /*metrics_reporter=*/nullptr, &web_ui_,
        mock_service_.get(),
        base::BindRepeating(
            []() -> contextual_search::ContextualSearchSessionHandle* {
              return nullptr;
            }));
  }

  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_{
      variations::VariationsIdsProvider::Mode::kUseSignedInState};
  base::test::ScopedFeatureList feature_list_;
  content::TestWebUI web_ui_;
  std::unique_ptr<testing::NiceMock<MockOmniboxEverywhereService>>
      mock_service_;
  testing::NiceMock<MockSearchboxPage> page_;
  mojo::Remote<searchbox::mojom::PageHandler> handler_remote_;
  raw_ptr<MockQueryController> query_controller_ = nullptr;
  std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
      contextual_session_handle_;
  std::unique_ptr<OmniboxEverywhereHandlerPublic> handler_;
};

TEST_F(OmniboxEverywhereHandlerTest,
       SubmitQueryVoiceSearchNavigatesToSearchUrlWithVoiceParam) {
  GURL captured_url;
  ui::mojom::WindowOpenDisposition captured_disposition;
  ui::PageTransition captured_transition;

  EXPECT_CALL(*mock_service_,
              OpenUrl(testing::_, testing::_, testing::_, "", testing::_))
      .WillOnce(
          [&](const GURL& url, ui::mojom::WindowOpenDisposition disposition,
              ui::PageTransition transition, const std::string& extra_headers,
              base::OnceCallback<void(content::NavigationHandle&)> callback) {
            captured_url = url;
            captured_disposition = disposition;
            captured_transition = transition;
          });

  handler_->SubmitQuery("weather today", /*mouse_button=*/0, /*alt_key=*/false,
                        /*ctrl_key=*/false, /*meta_key=*/false,
                        /*shift_key=*/false, /*is_voice_search=*/true);

  EXPECT_TRUE(captured_url.is_valid());
  EXPECT_EQ(ui::mojom::WindowOpenDisposition::kCurrentTab,
            captured_disposition);
  EXPECT_TRUE(ui::PageTransitionCoreTypeIs(captured_transition,
                                           ui::PAGE_TRANSITION_GENERATED));

  std::string query_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(captured_url, "q", &query_value));
  EXPECT_EQ("weather today", query_value);

  std::string voice_param;
  EXPECT_TRUE(net::GetValueForKeyInQuery(
      captured_url, kVoiceSearchQueryParameterKey, &voice_param));
  EXPECT_EQ(kVoiceSearchQueryParameterValue, voice_param);

  std::string udm_param;
  EXPECT_FALSE(net::GetValueForKeyInQuery(captured_url, "udm", &udm_param));
}

TEST_F(OmniboxEverywhereHandlerTest,
       SubmitQueryVoiceSearchNonGoogleProviderDoesNotAttachGoogleParams) {
  // Set up a non-Google search provider.
  TemplateURLData data;
  data.SetShortName(u"example");
  data.SetKeyword(u"example");
  data.SetURL("https://example.com/search?q={searchTerms}");
  TemplateURL* non_google_provider =
      template_url_service()->Add(std::make_unique<TemplateURL>(data));
  template_url_service()->SetUserSelectedDefaultSearchProvider(
      non_google_provider);

  GURL captured_url;
  ui::mojom::WindowOpenDisposition captured_disposition;
  ui::PageTransition captured_transition;

  EXPECT_CALL(*mock_service_,
              OpenUrl(testing::_, testing::_, testing::_, "", testing::_))
      .WillOnce(
          [&](const GURL& url, ui::mojom::WindowOpenDisposition disposition,
              ui::PageTransition transition, const std::string& extra_headers,
              base::OnceCallback<void(content::NavigationHandle&)> callback) {
            captured_url = url;
            captured_disposition = disposition;
            captured_transition = transition;
          });

  handler_->SubmitQuery("weather today", /*mouse_button=*/0, /*alt_key=*/false,
                        /*ctrl_key=*/false, /*meta_key=*/false,
                        /*shift_key=*/false, /*is_voice_search=*/true);

  EXPECT_TRUE(captured_url.is_valid());
  EXPECT_EQ(ui::mojom::WindowOpenDisposition::kCurrentTab,
            captured_disposition);
  EXPECT_TRUE(ui::PageTransitionCoreTypeIs(captured_transition,
                                           ui::PAGE_TRANSITION_GENERATED));

  std::string query_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(captured_url, "q", &query_value));
  EXPECT_EQ("weather today", query_value);

  std::string voice_param;
  EXPECT_FALSE(net::GetValueForKeyInQuery(
      captured_url, kVoiceSearchQueryParameterKey, &voice_param));
}

TEST_F(OmniboxEverywhereHandlerTest,
       SubmitQueryRoutesToAiModeOnlyWhenAvailable) {
  AimEligibilityServiceFactory::GetInstance()->SetTestingFactoryAndUse(
      profile(),
      base::BindLambdaForTesting([&](content::BrowserContext* context)
                                     -> std::unique_ptr<KeyedService> {
        return std::make_unique<DseDrivenAimEligibilityService>(
            Profile::FromBrowserContext(context), template_url_service());
      }));
  profile()->GetPrefs()->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereShowAiMode, true);
  ASSERT_TRUE(search::DefaultSearchProviderIsGoogle(template_url_service()));
  base::HistogramTester histogram_tester;

  // 1. With Google DSE and the pref enabled, a typed query goes to AI Mode.
  EXPECT_CALL(*mock_service_, OpenUrl(testing::_, testing::_, testing::_,
                                      testing::_, testing::_))
      .Times(testing::AnyNumber());
  handler_->SubmitQuery("weather today", /*mouse_button=*/0, /*alt_key=*/false,
                        /*ctrl_key=*/false, /*meta_key=*/false,
                        /*shift_key=*/false, /*is_voice_search=*/false);
  histogram_tester.ExpectTotalCount(kAiModeQuerySubmittedHistogram, 1);
  testing::Mock::VerifyAndClearExpectations(mock_service_.get());

  // 2. With the "Show AI Mode" pref off, the query goes to the DSE instead.
  profile()->GetPrefs()->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereShowAiMode, false);
  EXPECT_CALL(*mock_service_,
              OpenUrl(testing::_, testing::_, testing::_, "", testing::_))
      .Times(1);
  handler_->SubmitQuery("weather today", /*mouse_button=*/0, /*alt_key=*/false,
                        /*ctrl_key=*/false, /*meta_key=*/false,
                        /*shift_key=*/false, /*is_voice_search=*/false);
  histogram_tester.ExpectTotalCount(kAiModeQuerySubmittedHistogram, 1);
  testing::Mock::VerifyAndClearExpectations(mock_service_.get());

  // 3. With the pref re-enabled but a non-Google DSE, the query goes to that
  // engine instead of AI Mode.
  profile()->GetPrefs()->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereShowAiMode, true);
  TemplateURLData data;
  data.SetShortName(u"example");
  data.SetKeyword(u"example");
  data.SetURL("https://example.com/search?q={searchTerms}");
  template_url_service()->SetUserSelectedDefaultSearchProvider(
      template_url_service()->Add(std::make_unique<TemplateURL>(data)));

  GURL captured_url;
  EXPECT_CALL(*mock_service_,
              OpenUrl(testing::_, testing::_, testing::_, "", testing::_))
      .WillOnce([&](const GURL& url, ui::mojom::WindowOpenDisposition,
                    ui::PageTransition, const std::string&,
                    base::OnceCallback<void(content::NavigationHandle&)>) {
        captured_url = url;
      });
  handler_->SubmitQuery("weather today", /*mouse_button=*/0, /*alt_key=*/false,
                        /*ctrl_key=*/false, /*meta_key=*/false,
                        /*shift_key=*/false, /*is_voice_search=*/false);

  ASSERT_TRUE(captured_url.is_valid());
  EXPECT_EQ("example.com", captured_url.GetHost());
  std::string udm_param;
  EXPECT_FALSE(net::GetValueForKeyInQuery(captured_url, "udm", &udm_param));
  histogram_tester.ExpectTotalCount(kAiModeQuerySubmittedHistogram, 1);
}

TEST_F(OmniboxEverywhereHandlerTest, OpenProfilePickerCallsService) {
  EXPECT_CALL(*mock_service_, ShowProfilePicker()).Times(1);

  handler_->OpenProfilePicker();
}

TEST_F(OmniboxEverywhereHandlerTest,
       BuildOtherEligibleProfilesForSwitchAndSwitchToProfileWithOpaqueToken) {
  TestingProfileManager testing_profile_manager(
      TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(testing_profile_manager.SetUp());
  ProfileAttributesStorage* storage =
      testing_profile_manager.profile_attributes_storage();
  ASSERT_TRUE(storage);

  const base::FilePath other_path =
      testing_profile_manager.profile_manager()->user_data_dir().AppendASCII(
          "OtherProfile");
  ProfileAttributesInitParams params;
  params.profile_path = other_path;
  params.profile_name = u"Work";
  storage->AddProfile(std::move(params));
  ProfileAttributesEntry* other_entry =
      storage->GetProfileAttributesWithPath(other_path);
  ASSERT_TRUE(other_entry);
  other_entry->SetGAIAName(u"Elisa Beckett");

  const base::FilePath omitted_path =
      testing_profile_manager.profile_manager()->user_data_dir().AppendASCII(
          "OmittedProfile");
  ProfileAttributesInitParams omitted_params;
  omitted_params.profile_path = omitted_path;
  omitted_params.profile_name = u"Omitted";
  omitted_params.is_ephemeral = true;
  omitted_params.is_omitted = true;
  storage->AddProfile(std::move(omitted_params));

  ProfileAttributesInitParams guest_params;
  guest_params.profile_path = ProfileManager::GetGuestProfilePath();
  guest_params.profile_name = u"Guest";
  storage->AddProfile(std::move(guest_params));

  auto* factory_service = SetUpMockService();

  OmniboxEverywhereUI ui(&web_ui_);
  auto profiles = ui.BuildOtherEligibleProfilesForSwitch();
  ASSERT_EQ(profiles.size(), 1u);
  EXPECT_EQ(profiles[0]->name, "Elisa Beckett (Work)");
  EXPECT_FALSE(profiles[0]->id.is_empty());

  // Rebuilding preserves the opaque token for unchanged profiles.
  auto rebuilt_profiles = ui.BuildOtherEligibleProfilesForSwitch();
  ASSERT_EQ(rebuilt_profiles.size(), 1u);
  EXPECT_EQ(rebuilt_profiles[0]->id, profiles[0]->id);

  ASSERT_TRUE(factory_service);
  EXPECT_CALL(*factory_service, SwitchToProfile(other_path, testing::_))
      .Times(1);
  ui.SwitchToProfile(profiles[0]->id);

  // Unknown tokens are safely ignored.
  EXPECT_CALL(*factory_service, SwitchToProfile(testing::_, testing::_))
      .Times(0);
  ui.SwitchToProfile(base::UnguessableToken::Create());
}

TEST_F(OmniboxEverywhereHandlerTest, SwitchToLockedProfileOpensProfilePicker) {
  TestingProfileManager testing_profile_manager(
      TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(testing_profile_manager.SetUp());
  ProfileAttributesStorage* storage =
      testing_profile_manager.profile_attributes_storage();
  ASSERT_TRUE(storage);

  const base::FilePath locked_path =
      testing_profile_manager.profile_manager()->user_data_dir().AppendASCII(
          "LockedProfile");
  ProfileAttributesInitParams params;
  params.profile_path = locked_path;
  params.profile_name = u"Locked";
  storage->AddProfile(std::move(params));
  ProfileAttributesEntry* entry =
      storage->GetProfileAttributesWithPath(locked_path);
  ASSERT_TRUE(entry);
  signin_util::ScopedForceSigninSetterForTesting force_signin_setter(true);
  entry->LockForceSigninProfile(true);

  auto* factory_service = SetUpMockService();

  OmniboxEverywhereUI ui(&web_ui_);
  auto profiles = ui.BuildOtherEligibleProfilesForSwitch();
  ASSERT_EQ(profiles.size(), 1u);

  ASSERT_TRUE(factory_service);
  EXPECT_CALL(*factory_service, ShowProfilePicker()).Times(1);
  EXPECT_CALL(*factory_service, SwitchToProfile(testing::_, testing::_))
      .Times(0);
  ui.SwitchToProfile(profiles[0]->id);
}

TEST_F(OmniboxEverywhereHandlerTest,
       PageHandlerGetAndSwitchOtherProfilesAndNullControllerGuards) {
  mojo::Remote<omnibox_everywhere::mojom::PageHandler> page_handler_remote;
  testing::NiceMock<MockOmniboxEverywherePage> mock_page;

  // Null `web_ui_controller_` safely returns empty list and no-ops switch.
  OmniboxEverywherePageHandler null_controller_handler(
      page_handler_remote.BindNewPipeAndPassReceiver(),
      mock_page.BindAndGetRemote(), /*web_ui_controller=*/nullptr);
  base::test::TestFuture<
      std::vector<omnibox_everywhere::mojom::OtherEligibleProfileInfoPtr>>
      empty_future;
  null_controller_handler.GetOtherEligibleProfilesForSwitch(
      empty_future.GetCallback());
  EXPECT_TRUE(empty_future.Get().empty());
  null_controller_handler.SwitchToProfile(base::UnguessableToken::Create());

  // With an attached `OmniboxEverywhereUI`,
  // `PageHandler::GetOtherEligibleProfilesForSwitch`, `SwitchToProfile`, and
  // `UpdateOtherEligibleProfilesForSwitch` forward to the controller/page.
  TestingProfileManager testing_profile_manager(
      TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(testing_profile_manager.SetUp());
  const base::FilePath other_path =
      testing_profile_manager.profile_manager()->user_data_dir().AppendASCII(
          "PageHandlerOther");
  ProfileAttributesInitParams other_params;
  other_params.profile_path = other_path;
  other_params.profile_name = u"Personal";
  testing_profile_manager.profile_attributes_storage()->AddProfile(
      std::move(other_params));

  auto* factory_service = SetUpMockService();

  mojo::Remote<omnibox_everywhere::mojom::PageHandler> bound_remote;
  testing::NiceMock<MockOmniboxEverywherePage> bound_page;
  OmniboxEverywhereUI ui(&web_ui_);
  OmniboxEverywherePageHandler bound_handler(
      bound_remote.BindNewPipeAndPassReceiver(), bound_page.BindAndGetRemote(),
      &ui);

  base::test::TestFuture<
      std::vector<omnibox_everywhere::mojom::OtherEligibleProfileInfoPtr>>
      profiles_future;
  bound_handler.GetOtherEligibleProfilesForSwitch(
      profiles_future.GetCallback());
  const auto& got_profiles = profiles_future.Get();
  ASSERT_EQ(got_profiles.size(), 1u);
  EXPECT_EQ(got_profiles[0]->name, "Personal");

  ASSERT_TRUE(factory_service);
  EXPECT_CALL(*factory_service, SwitchToProfile(other_path, testing::_))
      .Times(1);
  bound_handler.SwitchToProfile(got_profiles[0]->id);

  base::RunLoop run_loop;
  EXPECT_CALL(bound_page, UpdateOtherEligibleProfilesForSwitch(testing::_))
      .WillOnce([&](std::vector<
                    omnibox_everywhere::mojom::OtherEligibleProfileInfoPtr>) {
        run_loop.Quit();
      });
  bound_handler.UpdateOtherEligibleProfilesForSwitch(
      ui.BuildOtherEligibleProfilesForSwitch());
  run_loop.Run();
}

TEST_F(OmniboxEverywhereHandlerTest,
       ObserverProfileListChangesPushOtherEligibleProfilesForSwitch) {
  TestingProfileManager testing_profile_manager(
      TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(testing_profile_manager.SetUp());

  NavigateAndCommit(GURL(chrome::kChromeUIOmniboxEverywhereURL));
  auto* ui =
      web_contents()->GetWebUI()->GetController()->GetAs<OmniboxEverywhereUI>();
  ASSERT_TRUE(ui);
  mojo::Remote<omnibox_everywhere::mojom::PageHandler> page_handler_remote;
  testing::NiceMock<MockOmniboxEverywherePage> mock_page;
  ui->CreatePageHandler(mock_page.BindAndGetRemote(),
                        page_handler_remote.BindNewPipeAndPassReceiver());

  int push_count = 0;
  base::RunLoop run_loop;
  EXPECT_CALL(mock_page, UpdateOtherEligibleProfilesForSwitch(testing::_))
      .Times(6)
      .WillRepeatedly(
          [&](std::vector<
              omnibox_everywhere::mojom::OtherEligibleProfileInfoPtr>) {
            if (++push_count == 6) {
              run_loop.Quit();
            }
          });

  const base::FilePath other_path(FILE_PATH_LITERAL("Other1"));
  handler_->OnProfileAdded(other_path);
  handler_->OnProfileWasRemoved(other_path, u"Other1");
  handler_->OnProfileIsOmittedChanged(other_path);
  handler_->OnProfileNameChanged(other_path, u"OldName");
  handler_->OnProfileAvatarChanged(other_path);
  handler_->OnProfileHighResAvatarLoaded(other_path);
  run_loop.Run();
}

TEST_F(OmniboxEverywhereHandlerTest, CleanupDrivePickerNotifiesService) {
  EXPECT_CALL(*mock_service_, OnDrivePickerClosed()).Times(1);

  handler_->CleanupDrivePicker();
}

TEST_F(OmniboxEverywhereHandlerTest, CreateAutocompleteMatchWithKeyword) {
  TemplateURLData data;
  data.SetShortName(u"example");
  data.SetKeyword(u"example");
  data.SetURL("https://example.com/search?q={searchTerms}");
  template_url_service()->Add(std::make_unique<TemplateURL>(data));

  AutocompleteMatch match;
  match.destination_url = GURL("https://example.com");
  match.associated_keyword = u"example";
  match.keyword = u"example";

  bookmarks::BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile());
  bookmarks::test::WaitForBookmarkModelToLoad(bookmark_model);

  auto mojom_match = handler_->CreateAutocompleteMatch(
      match, bookmark_model, omnibox::GroupConfigMap(), template_url_service());

  ASSERT_TRUE(mojom_match.has_value());
  ASSERT_TRUE(mojom_match.value()->keyword_model);
  EXPECT_EQ(searchbox::mojom::KeywordType::kChip,
            mojom_match.value()->keyword_model->type);
  EXPECT_EQ("example", mojom_match.value()->keyword_model->keyword);
}

TEST_F(OmniboxEverywhereHandlerTest, ActivateKeywordDoesNotCrash) {
  handler_->ActivateKeyword(0, GURL("https://example.com"),
                            base::TimeTicks::Now(),
                            searchbox::mojom::KeywordActivationMethod::kClick);
}

TEST_F(OmniboxEverywhereHandlerTest, OpenUrlForwardsToService) {
  GURL test_url("https://www.google.com");
  EXPECT_CALL(*mock_service_,
              OpenUrl(test_url, ui::mojom::WindowOpenDisposition::kCurrentTab,
                      testing::_, "", testing::_))
      .WillOnce(
          [&](const GURL& url, ui::mojom::WindowOpenDisposition disposition,
              ui::PageTransition transition, const std::string& extra_headers,
              base::OnceCallback<void(content::NavigationHandle&)> callback) {
            EXPECT_TRUE(ui::PageTransitionCoreTypeIs(
                transition, ui::PAGE_TRANSITION_GENERATED));
          });

  handler_->OpenUrl(test_url, ui::mojom::WindowOpenDisposition::kCurrentTab,
                    base::NullCallback());
}

TEST_F(OmniboxEverywhereHandlerTest, OpenUrlOpensNewWindowForAllQueries) {
  base::test::ScopedFeatureList feature_list(
      omnibox::kOmniboxEverywhereNewWindowForAllQueries);
  const GURL test_url("https://www.google.com");

  EXPECT_CALL(*mock_service_, OpenUrl).Times(0);
  EXPECT_CALL(*mock_service_,
              OpenUrlInNewWindow(test_url, testing::_, "", testing::_));
  handler_->OpenUrl(test_url, ui::mojom::WindowOpenDisposition::kCurrentTab,
                    base::NullCallback());
  testing::Mock::VerifyAndClearExpectations(mock_service_.get());

  // An explicit new tab disposition still opens a tab.
  EXPECT_CALL(*mock_service_, OpenUrlInNewWindow).Times(0);
  EXPECT_CALL(
      *mock_service_,
      OpenUrl(test_url, ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
              testing::_, "", testing::_));
  handler_->OpenUrl(test_url,
                    ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
                    base::NullCallback());
}

TEST_F(OmniboxEverywhereHandlerTest, OnAutocompleteAcceptForwardsExtraHeaders) {
  const GURL kGeminiUrl("https://gemini.google.com/prompt");
  AutocompleteMatch match;
  match.destination_url = kGeminiUrl;
  match.extra_headers = {
      {"X-Omnibox-Gemini", "hello%20world"},
      {"X-Test-Header", "value"},
  };

  EXPECT_CALL(
      *mock_service_,
      OpenUrl(kGeminiUrl, ui::mojom::WindowOpenDisposition::kCurrentTab,
              testing::_,
              "X-Omnibox-Gemini: hello%20world\r\nX-Test-Header: value\r\n",
              testing::_))
      .WillOnce([](const GURL&, ui::mojom::WindowOpenDisposition,
                   ui::PageTransition transition, const std::string&,
                   base::OnceCallback<void(content::NavigationHandle&)>) {
        EXPECT_TRUE(ui::PageTransitionCoreTypeIs(transition,
                                                 ui::PAGE_TRANSITION_KEYWORD));
      });

  handler_->client()->OnAutocompleteAccept(
      kGeminiUrl, /*post_content=*/nullptr,
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui::PAGE_TRANSITION_KEYWORD,
      omnibox::AutocompleteMatchType::kSearchOtherEngine,
      base::TimeTicks::Now(), /*destination_url_entered_without_scheme=*/false,
      /*destination_url_entered_with_http_scheme=*/false,
      u"@gemini hello world", match, AutocompleteMatch());
  testing::Mock::VerifyAndClearExpectations(mock_service_.get());

  const GURL kPlainUrl("https://www.google.com/search?q=hello");
  AutocompleteMatch plain_match;
  plain_match.destination_url = kPlainUrl;
  EXPECT_CALL(*mock_service_,
              OpenUrl(kPlainUrl, ui::mojom::WindowOpenDisposition::kCurrentTab,
                      testing::_, "", testing::_));
  handler_->client()->OnAutocompleteAccept(
      kPlainUrl, /*post_content=*/nullptr,
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui::PAGE_TRANSITION_GENERATED,
      omnibox::AutocompleteMatchType::kSearchWhatYouTyped,
      base::TimeTicks::Now(), /*destination_url_entered_without_scheme=*/false,
      /*destination_url_entered_with_http_scheme=*/false, u"hello", plain_match,
      AutocompleteMatch());
}

TEST_F(OmniboxEverywhereHandlerTest,
       OnAutocompleteAcceptForwardsExtraHeadersInNewWindow) {
  base::test::ScopedFeatureList feature_list(
      omnibox::kOmniboxEverywhereNewWindowForAllQueries);
  const GURL kGeminiUrl("https://gemini.google.com/prompt");
  AutocompleteMatch match;
  match.destination_url = kGeminiUrl;
  match.extra_headers = {{"X-Omnibox-Gemini", "hello%20world"}};

  EXPECT_CALL(*mock_service_, OpenUrl).Times(0);
  EXPECT_CALL(
      *mock_service_,
      OpenUrlInNewWindow(kGeminiUrl, testing::_,
                         "X-Omnibox-Gemini: hello%20world\r\n", testing::_));

  handler_->client()->OnAutocompleteAccept(
      kGeminiUrl, /*post_content=*/nullptr,
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui::PAGE_TRANSITION_KEYWORD,
      omnibox::AutocompleteMatchType::kSearchOtherEngine,
      base::TimeTicks::Now(), /*destination_url_entered_without_scheme=*/false,
      /*destination_url_entered_with_http_scheme=*/false,
      u"@gemini hello world", match, AutocompleteMatch());
}

TEST_F(OmniboxEverywhereHandlerTest, DismissPromoUpdatesFrePreference) {
  EXPECT_FALSE(profile()->GetPrefs()->GetBoolean(
      omnibox_everywhere::prefs::kFreIntroDismissed));

  handler_->DismissFre(searchbox::mojom::FreStage::kIntroModal);

  EXPECT_TRUE(profile()->GetPrefs()->GetBoolean(
      omnibox_everywhere::prefs::kFreIntroDismissed));
}

TEST_F(OmniboxEverywhereHandlerTest,
       DismissShortcutSetupWithoutHotkeySkipsReminder) {
  g_browser_process->local_state()->SetBoolean(
      omnibox_everywhere::prefs::kHotkeyEnabled, false);
  EXPECT_FALSE(profile()->GetPrefs()->GetBoolean(
      omnibox_everywhere::prefs::kFreShortcutSetupDismissed));

  handler_->DismissFre(searchbox::mojom::FreStage::kShortcutSetupChin);

  EXPECT_TRUE(profile()->GetPrefs()->GetBoolean(
      omnibox_everywhere::prefs::kFreShortcutSetupDismissed));
  EXPECT_TRUE(profile()->GetPrefs()->GetBoolean(
      omnibox_everywhere::prefs::kFreShortcutReminderDismissed));
  EXPECT_TRUE(profile()->GetPrefs()->GetBoolean(
      omnibox_everywhere::prefs::kFreDismissed));
}

TEST_F(OmniboxEverywhereHandlerTest,
       DismissShortcutSetupWithHotkeySkipsReminder) {
  // Open a Stage 2 (ShortcutSetupChin) session, then select a hotkey from the
  // chin. Stage 2 stays latched for the open session, so it is not marked
  // dismissed yet.
  mock_service_->fre_controller()->OnStageDismissed(
      omnibox_everywhere::FreStage::kIntroModal);
  handler_->RecordFreImpression(searchbox::mojom::FreStage::kShortcutSetupChin);
  handler_->SetHotkey("Ctrl+Shift+Space");
  EXPECT_FALSE(profile()->GetPrefs()->GetBoolean(
      omnibox_everywhere::prefs::kFreShortcutSetupDismissed));

  handler_->DismissFre(searchbox::mojom::FreStage::kShortcutSetupChin);

  EXPECT_TRUE(profile()->GetPrefs()->GetBoolean(
      omnibox_everywhere::prefs::kFreShortcutSetupDismissed));
  EXPECT_TRUE(profile()->GetPrefs()->GetBoolean(
      omnibox_everywhere::prefs::kFreShortcutReminderDismissed));
  EXPECT_TRUE(profile()->GetPrefs()->GetBoolean(
      omnibox_everywhere::prefs::kFreDismissed));
}

TEST_F(OmniboxEverywhereHandlerTest, FrePromoStateGatedByImpressionCount) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(omnibox::kOmniboxEverywhereFre);

  testing::NiceMock<MockSearchboxPage> mock_page;
  EXPECT_CALL(mock_page, SetFreState(testing::_))
      .WillOnce([](searchbox::mojom::FreStatePtr state) {
        EXPECT_EQ(state->stage, searchbox::mojom::FreStage::kIntroModal);
      });

  mojo::Remote<searchbox::mojom::PageHandler> test_handler_remote;
  auto handler = CreateHandlerWithPage(mock_page, test_handler_remote);
  mock_page.FlushForTesting();

  EXPECT_CALL(mock_page, SetFreState(testing::_))
      .WillOnce([](searchbox::mojom::FreStatePtr state) {
        EXPECT_EQ(state->stage, searchbox::mojom::FreStage::kShortcutSetupChin);
      });
  profile()->GetPrefs()->SetInteger(
      omnibox_everywhere::prefs::kFreIntroImpressionCount,
      omnibox::kOmniboxEverywhereFreMaxIntroImpressionsParam.Get());
  mock_page.FlushForTesting();
}

TEST_F(OmniboxEverywhereHandlerTest,
       RecordFreImpressionLatchesStageUntilSessionEnds) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kOmniboxEverywhereFre,
      {{omnibox::kOmniboxEverywhereFreMaxIntroImpressionsParam.name, "1"}});

  testing::NiceMock<MockSearchboxPage> mock_page;
  EXPECT_CALL(mock_page, SetFreState(testing::_))
      .WillOnce([](searchbox::mojom::FreStatePtr state) {
        EXPECT_EQ(state->stage, searchbox::mojom::FreStage::kIntroModal);
      });

  mojo::Remote<searchbox::mojom::PageHandler> test_handler_remote;
  auto handler = CreateHandlerWithPage(mock_page, test_handler_remote);
  mock_page.FlushForTesting();

  // Recording an impression while hidden, occluded, or when the popup is not
  // visibly shown (e.g. closing or demoted) is ignored without latching.
  EXPECT_CALL(mock_page, SetFreState(testing::_)).Times(0);
  web_contents()->WasHidden();
  handler->RecordFreImpression(searchbox::mojom::FreStage::kIntroModal);
  web_contents()->WasOccluded();
  handler->RecordFreImpression(searchbox::mojom::FreStage::kIntroModal);
  web_contents()->WasShown();
  ON_CALL(*mock_service_, IsPopupVisibleForProfile)
      .WillByDefault(testing::Return(false));
  handler->RecordFreImpression(searchbox::mojom::FreStage::kIntroModal);
  EXPECT_EQ(profile()->GetPrefs()->GetInteger(
                omnibox_everywhere::prefs::kFreIntroImpressionCount),
            0);

  // Once visibly shown, a mismatched stage is ignored, while the active stage
  // persists immediately to prefs, ignores duplicate calls in the same session,
  // and keeps the stage latched.
  ON_CALL(*mock_service_, IsPopupVisibleForProfile)
      .WillByDefault(testing::Return(true));
  handler->RecordFreImpression(searchbox::mojom::FreStage::kShortcutSetupChin);
  EXPECT_EQ(profile()->GetPrefs()->GetInteger(
                omnibox_everywhere::prefs::kFreIntroImpressionCount),
            0);
  handler->RecordFreImpression(searchbox::mojom::FreStage::kIntroModal);
  handler->RecordFreImpression(searchbox::mojom::FreStage::kIntroModal);
  EXPECT_EQ(profile()->GetPrefs()->GetInteger(
                omnibox_everywhere::prefs::kFreIntroImpressionCount),
            1);
  mock_page.FlushForTesting();

  // Ending the session unlatches the stage and pushes the next stage to WebUI.
  EXPECT_CALL(mock_page, SetFreState(testing::_))
      .WillOnce([](searchbox::mojom::FreStatePtr state) {
        EXPECT_EQ(state->stage, searchbox::mojom::FreStage::kShortcutSetupChin);
      });
  mock_service_->fre_controller()->EndSession();
  mock_page.FlushForTesting();
}

TEST_F(OmniboxEverywhereHandlerTest,
       SetHotkeyDuringSetupStageRecordsImpressionAndKeepsStageLatched) {
  // Start in Stage 2 (ShortcutSetupChin) with no hotkey configured.
  mock_service_->fre_controller()->OnStageDismissed(
      omnibox_everywhere::FreStage::kIntroModal);

  testing::NiceMock<MockSearchboxPage> mock_page;
  EXPECT_CALL(mock_page, SetFreState(testing::_))
      .WillOnce([](searchbox::mojom::FreStatePtr state) {
        EXPECT_EQ(state->stage, searchbox::mojom::FreStage::kShortcutSetupChin);
        EXPECT_TRUE(state->current_hotkey_tokens.empty());
      });

  mojo::Remote<searchbox::mojom::PageHandler> test_handler_remote;
  auto handler = CreateHandlerWithPage(mock_page, test_handler_remote);
  mock_page.FlushForTesting();

  // Showing Stage 2 with no hotkey does not increment the setup impression
  // count or push a state change.
  EXPECT_CALL(mock_page, SetFreState(testing::_)).Times(0);
  handler->RecordFreImpression(searchbox::mojom::FreStage::kShortcutSetupChin);
  EXPECT_EQ(profile()->GetPrefs()->GetInteger(
                omnibox_everywhere::prefs::kFreShortcutSetupImpressionCount),
            0);
  mock_page.FlushForTesting();

  // Selecting a hotkey from the Stage 2 dropdown records the impression, keeps
  // Stage 2 latched for the open session, and pushes the updated hotkey tokens.
  // `SetOmniboxEverywhereHotkey()` writes both `kOmniboxEverywhereHotkey` and
  // `kHotkeyEnabled`, so more than one push may occur; every push must keep
  // Stage 2 latched.
  EXPECT_CALL(mock_page, SetFreState(testing::_))
      .Times(testing::AtLeast(1))
      .WillRepeatedly([](searchbox::mojom::FreStatePtr state) {
        EXPECT_EQ(state->stage, searchbox::mojom::FreStage::kShortcutSetupChin);
        EXPECT_FALSE(state->current_hotkey_tokens.empty());
      });
  handler->SetHotkey("Ctrl+Shift+Space");
  EXPECT_EQ(profile()->GetPrefs()->GetInteger(
                omnibox_everywhere::prefs::kFreShortcutSetupImpressionCount),
            1);
  mock_page.FlushForTesting();

  // Ending the session unlatches Stage 2 and advances to Stage 3
  // (ShortcutReminderChin).
  EXPECT_CALL(mock_page, SetFreState(testing::_))
      .WillOnce([](searchbox::mojom::FreStatePtr state) {
        EXPECT_EQ(state->stage,
                  searchbox::mojom::FreStage::kShortcutReminderChin);
        EXPECT_FALSE(state->current_hotkey_tokens.empty());
      });
  mock_service_->fre_controller()->EndSession();
  mock_page.FlushForTesting();
}

TEST_F(OmniboxEverywhereHandlerTest, FreDisabledFeatureFlagEmitsNoneStage) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(omnibox::kOmniboxEverywhereFre);

  testing::NiceMock<MockSearchboxPage> mock_page;
  EXPECT_CALL(mock_page, SetFreState(testing::_))
      .WillOnce([](searchbox::mojom::FreStatePtr state) {
        EXPECT_EQ(state->stage, searchbox::mojom::FreStage::kNone);
      });

  mojo::Remote<searchbox::mojom::PageHandler> test_handler_remote;
  auto handler = CreateHandlerWithPage(mock_page, test_handler_remote);
  mock_page.FlushForTesting();
}

TEST_F(OmniboxEverywhereHandlerTest, PushFreStateReflectsDefaultSearchEngine) {
  testing::NiceMock<MockSearchboxPage> mock_page;
  searchbox::mojom::FreStatePtr last_state;
  EXPECT_CALL(mock_page, SetFreState(testing::_))
      .Times(testing::AtLeast(1))
      .WillRepeatedly([&](searchbox::mojom::FreStatePtr state) {
        last_state = std::move(state);
      });

  mojo::Remote<searchbox::mojom::PageHandler> test_handler_remote;
  auto handler = CreateHandlerWithPage(mock_page, test_handler_remote);
  mock_page.FlushForTesting();
  ASSERT_TRUE(last_state);
  EXPECT_EQ(last_state->stage, searchbox::mojom::FreStage::kIntroModal);
  EXPECT_TRUE(last_state->is_google_dse);

  TemplateURLData other_data;
  other_data.SetShortName(u"Other");
  other_data.SetKeyword(u"other.com");
  other_data.SetURL("https://other.com/search?q={searchTerms}");
  template_url_service()->SetUserSelectedDefaultSearchProvider(
      template_url_service()->Add(std::make_unique<TemplateURL>(other_data)));
  mock_page.FlushForTesting();
  ASSERT_TRUE(last_state);
  EXPECT_FALSE(last_state->is_google_dse);

  // Dismiss Stage 1 & 2 on non-Google DSE, then switch back to Google to verify
  // the handler pushes regular Stage 1 with `is_google_dse = true`.
  handler->DismissFre(searchbox::mojom::FreStage::kIntroModal);
  handler->DismissFre(searchbox::mojom::FreStage::kShortcutSetupChin);
  mock_page.FlushForTesting();
  EXPECT_EQ(last_state->stage, searchbox::mojom::FreStage::kNone);

  TemplateURLData google_data;
  google_data.SetShortName(u"Google");
  google_data.SetKeyword(u"google.com");
  google_data.SetURL("https://www.google.com/search?q={searchTerms}");
  template_url_service()->SetUserSelectedDefaultSearchProvider(
      template_url_service()->Add(std::make_unique<TemplateURL>(google_data)));
  mock_page.FlushForTesting();
  ASSERT_TRUE(last_state);
  EXPECT_EQ(last_state->stage, searchbox::mojom::FreStage::kIntroModal);
  EXPECT_TRUE(last_state->is_google_dse);
}

TEST_F(OmniboxEverywhereHandlerTest, SessionLifecycleDoesNotCrash) {
  handler_->NotifySessionStarted();
  handler_->NotifySessionAbandoned();
}

TEST_F(OmniboxEverywhereHandlerTest, FileContextHandoffDoesNotCrash) {
  const auto token = base::UnguessableToken::Create();
  auto file_info = searchbox::mojom::SelectedFileInfo::New();
  file_info->file_name = "test.png";
  file_info->mime_type = "image/png";
  file_info->is_deletable = true;

  handler_->AddFileContextFromBrowser(token, std::move(file_info));
  handler_->OnContextUploadStatusChanged(
      token, lens::MimeType::kImage,
      contextual_search::ContextUploadStatus::kUploadSuccessful, std::nullopt);
}

TEST_F(OmniboxEverywhereHandlerTest,
       AddFileContextToPageInvokesAddFileContextFromBrowser) {
  const auto token = base::UnguessableToken::Create();
  auto file_info = searchbox::mojom::SelectedFileInfo::New();
  file_info->file_name = "screenshot.png";
  file_info->mime_type = "image/png";
  file_info->is_deletable = true;

  // AddFileContextToPage (called by ContextualSearchboxScreenshareController)
  // should dynamically route through AddFileContextFromBrowser without
  // crashing.
  handler_->AddFileContextToPage(token, std::move(file_info));
}

TEST_F(OmniboxEverywhereHandlerTest, FileContextValidationErrorHandoff) {
  const auto token = base::UnguessableToken::Create();
  auto file_info = searchbox::mojom::SelectedFileInfo::New();
  file_info->file_name = "oversized.png";
  file_info->mime_type = "image/png";
  file_info->is_deletable = true;

  handler_->AddFileContextFromBrowser(token, std::move(file_info));
  handler_->OnContextUploadStatusChanged(
      token, lens::MimeType::kImage,
      contextual_search::ContextUploadStatus::kValidationFailed,
      contextual_search::ContextUploadErrorType::
          kBrowserProcessingFileTooLargeError);
}

TEST_F(OmniboxEverywhereHandlerTest, ScreenshotMenuDisabledAtMaxFiles) {
  // Screenshot commands are disabled when handler is null.
  EXPECT_FALSE(OmniboxEverywhereUI::IsScreenshotCommandEnabled(nullptr));

  // Screenshot commands are enabled initially with 0 files.
  EXPECT_TRUE(OmniboxEverywhereUI::IsScreenshotCommandEnabled(handler_.get()));

  // Add default max inputs.
  for (size_t i = 0; i < omnibox::kDefaultMaxTotalInputs; ++i) {
    contextual_session_handle_->CreateContextToken();
  }

  // Screenshot commands are disabled once max files limit is reached.
  EXPECT_FALSE(OmniboxEverywhereUI::IsScreenshotCommandEnabled(handler_.get()));
}

TEST_F(OmniboxEverywhereHandlerTest,
       SetHotkeyUpdatesLocalStateAndDispatchesState) {
  PrefService* local_state = g_browser_process->local_state();
  ASSERT_TRUE(local_state);

  testing::NiceMock<MockSearchboxPage> mock_page;
  EXPECT_CALL(mock_page, SetFreState(testing::_)).Times(testing::AtLeast(1));

  mojo::Remote<searchbox::mojom::PageHandler> test_handler_remote;
  auto handler = CreateHandlerWithPage(mock_page, test_handler_remote);

  local_state->SetBoolean(omnibox_everywhere::prefs::kHotkeyEnabled, false);
  handler->SetHotkey("Space+Alt+Shift");
  EXPECT_EQ(local_state->GetString(
                omnibox_everywhere::prefs::kOmniboxEverywhereHotkey),
            "Space+Alt+Shift");
  EXPECT_TRUE(
      local_state->GetBoolean(omnibox_everywhere::prefs::kHotkeyEnabled));
  // Because the profile is still in Stage 1 (kIntroModal), setting a hotkey
  // does not prematurely mark Stage 2 dismissed before Stage 1 completes.
  EXPECT_FALSE(profile()->GetPrefs()->GetBoolean(
      omnibox_everywhere::prefs::kFreShortcutSetupDismissed));
  mock_page.FlushForTesting();
}

TEST_F(OmniboxEverywhereHandlerTest,
       ShowAiModePrefChangeUpdatesAimPopupEligibility) {
  SetUpAimEligibilityService(/*is_fusebox_eligible=*/true);

  testing::NiceMock<MockSearchboxPage> mock_page;
  mojo::Remote<searchbox::mojom::PageHandler> test_handler_remote;
  auto handler = CreateHandlerWithPage(mock_page, test_handler_remote);

  // Disabling pref should push UpdateAimPopupEligibility(false).
  EXPECT_CALL(mock_page, UpdateAimPopupEligibility(false)).Times(1);
  profile()->GetPrefs()->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereShowAiMode, false);
  mock_page.FlushForTesting();

  // Re-enabling pref should push UpdateAimPopupEligibility(true).
  EXPECT_CALL(mock_page, UpdateAimPopupEligibility(true)).Times(1);
  profile()->GetPrefs()->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereShowAiMode, true);
  mock_page.FlushForTesting();
}

TEST_F(OmniboxEverywhereHandlerTest,
       AimEligibilityChangeUpdatesAimPopupEligibility) {
  auto* aim_service = SetUpAimEligibilityService(/*is_fusebox_eligible=*/true);

  testing::NiceMock<MockSearchboxPage> mock_page;
  mojo::Remote<searchbox::mojom::PageHandler> test_handler_remote;
  auto handler = CreateHandlerWithPage(mock_page, test_handler_remote);

  // Becoming ineligible via AimEligibilityService callback should push
  // UpdateAimPopupEligibility(false).
  EXPECT_CALL(mock_page, UpdateAimPopupEligibility(false)).Times(1);
  aim_service->SetFuseboxEligible(false);
  mock_page.FlushForTesting();

  // Re-enabling eligibility should push UpdateAimPopupEligibility(true).
  EXPECT_CALL(mock_page, UpdateAimPopupEligibility(true)).Times(1);
  aim_service->SetFuseboxEligible(true);
  mock_page.FlushForTesting();
}

TEST_F(OmniboxEverywhereHandlerTest,
       SetIsComposeboxDoesNotCrashWithNullController) {
  mojo::Remote<omnibox_everywhere::mojom::PageHandler> page_handler_remote;
  OmniboxEverywherePageHandler page_handler(
      page_handler_remote.BindNewPipeAndPassReceiver(), mojo::NullRemote(),
      /*web_ui_controller=*/nullptr);

  page_handler.SetIsComposebox(true);
  page_handler.SetIsComposebox(false);
}

TEST_F(OmniboxEverywhereHandlerTest,
       OnDismissMostVisitedDoesNotCrashWithNullController) {
  mojo::Remote<omnibox_everywhere::mojom::PageHandler> page_handler_remote;
  OmniboxEverywherePageHandler page_handler(
      page_handler_remote.BindNewPipeAndPassReceiver(), mojo::NullRemote(),
      /*web_ui_controller=*/nullptr);

  page_handler.OnDismissMostVisited();
}

TEST_F(OmniboxEverywhereHandlerTest,
       OnDismissMostVisitedUpdatesShowShortcutsPrefToDisabled) {
  OmniboxEverywhereUI ui(&web_ui_);
  mojo::Remote<omnibox_everywhere::mojom::PageHandler> page_handler_remote;
  OmniboxEverywherePageHandler page_handler(
      page_handler_remote.BindNewPipeAndPassReceiver(), mojo::NullRemote(),
      &ui);

  profile()->GetPrefs()->SetInteger(
      omnibox_everywhere::prefs::kOmniboxEverywhereShowShortcuts,
      static_cast<int>(
          omnibox_everywhere::prefs::ShowShortcutsPrefValue::kShortcuts));
  EXPECT_TRUE(omnibox_everywhere::prefs::IsOmniboxEverywhereShortcutsVisible(
      profile()));

  page_handler.OnDismissMostVisited();

  EXPECT_EQ(profile()->GetPrefs()->GetInteger(
                omnibox_everywhere::prefs::kOmniboxEverywhereShowShortcuts),
            static_cast<int>(
                omnibox_everywhere::prefs::ShowShortcutsPrefValue::kNone));
  EXPECT_FALSE(omnibox_everywhere::prefs::IsOmniboxEverywhereShortcutsVisible(
      profile()));
}

// Regression test for crbug.com/579037685: `OmniboxEverywhereUI::BindInterface`
// must reject `omnibox_everywhere_debug::mojom::PageHandlerFactory` bindings
// when hosted in a standalone non-tab WebContents (such as the floating popup).
TEST_F(OmniboxEverywhereHandlerTest,
       BindDebugPageHandlerFactoryRejectedForNonTabWebContents) {
  OmniboxEverywhereUI ui(&web_ui_);
  mojo::Remote<omnibox_everywhere_debug::mojom::PageHandlerFactory>
      factory_remote;
  mojo::PendingReceiver<omnibox_everywhere_debug::mojom::PageHandlerFactory>
      factory_receiver = factory_remote.BindNewPipeAndPassReceiver();
  base::RunLoop disconnect_loop;
  factory_remote.set_disconnect_handler(disconnect_loop.QuitClosure());

  ui.BindInterface(std::move(factory_receiver));
  disconnect_loop.Run();

  EXPECT_FALSE(factory_remote.is_connected());
}

TEST_F(OmniboxEverywhereHandlerTest, CalculateContextMenuAnchorPoint_LTR) {
  base::test::ScopedRestoreICUDefaultLocale locale("en_US");
  ASSERT_FALSE(base::i18n::IsRTL());

  gfx::Rect anchor_rect(10, 20, 30, 40);
  gfx::Rect container_bounds(100, 200, 800, 600);

  // In LTR, anchor point should be anchor_rect.bottom_left() + container
  // offset. anchor_rect.bottom_left() is (10, 60), container offset is (100,
  // 200) -> (110, 260).
  gfx::Point expected_point =
      anchor_rect.bottom_left() + container_bounds.OffsetFromOrigin();
  EXPECT_EQ(OmniboxEverywhereUI::CalculateContextMenuAnchorPoint(
                anchor_rect, container_bounds),
            expected_point);
  EXPECT_EQ(OmniboxEverywhereUI::CalculateContextMenuAnchorPoint(
                anchor_rect, container_bounds),
            gfx::Point(110, 260));
}

TEST_F(OmniboxEverywhereHandlerTest, CalculateContextMenuAnchorPoint_RTL) {
  base::test::ScopedRestoreICUDefaultLocale locale("ar");
  ASSERT_TRUE(base::i18n::IsRTL());

  gfx::Rect anchor_rect(10, 20, 30, 40);
  gfx::Rect container_bounds(100, 200, 800, 600);

  // In RTL, anchor point should be anchor_rect.bottom_right() + container
  // offset. anchor_rect.bottom_right() is (40, 60), container offset is (100,
  // 200) -> (140, 260).
  gfx::Point expected_point =
      anchor_rect.bottom_right() + container_bounds.OffsetFromOrigin();
  EXPECT_EQ(OmniboxEverywhereUI::CalculateContextMenuAnchorPoint(
                anchor_rect, container_bounds),
            expected_point);
  EXPECT_EQ(OmniboxEverywhereUI::CalculateContextMenuAnchorPoint(
                anchor_rect, container_bounds),
            gfx::Point(140, 260));
}

TEST_F(OmniboxEverywhereHandlerTest, OnEscapePressedHidesPopup) {
  base::RunLoop run_loop;
  EXPECT_CALL(*mock_service_, HidePopup()).WillOnce([&]() { run_loop.Quit(); });
  handler_->OnEscapePressed();
  run_loop.Run();
}

class ComposeboxEverywhereHandlerPublic : public ComposeboxEverywhereHandler {
 public:
  using ComposeboxEverywhereHandler::ComposeboxEverywhereHandler;
  using SearchboxHandler::omnibox_controller;
};

TEST_F(OmniboxEverywhereHandlerTest,
       ComposeboxEverywhereOpenUrlUsesGeneratedTransition) {
  MockOmniboxEverywhereService* factory_service = nullptr;
  OmniboxEverywhereServiceFactory::GetInstance()->SetTestingFactoryAndUse(
      profile(),
      base::BindLambdaForTesting(
          [&](content::BrowserContext* context)
              -> std::unique_ptr<KeyedService> {
            auto service = std::make_unique<MockOmniboxEverywhereService>(
                Profile::FromBrowserContext(context));
            factory_service = service.get();
            return service;
          }));
  ASSERT_TRUE(factory_service);

  mojo::Remote<composebox::mojom::PageHandler> composebox_remote;
  mojo::Remote<searchbox::mojom::PageHandler> searchbox_remote;
  testing::NiceMock<MockSearchboxPage> mock_page;
  ComposeboxEverywhereHandlerPublic composebox_handler(
      composebox_remote.BindNewPipeAndPassReceiver(),
      searchbox_remote.BindNewPipeAndPassReceiver(),
      mock_page.BindAndGetRemote(), profile(), web_contents(),
      base::BindLambdaForTesting(
          [&]() { return contextual_session_handle_.get(); }),
      base::DoNothing(), /*screenshare_delegate=*/nullptr);

  ASSERT_TRUE(composebox_handler.omnibox_controller());
  ASSERT_TRUE(composebox_handler.omnibox_controller()->client());
  EXPECT_EQ(metrics::OmniboxEventProto::COMPOSEBOX_EVERYWHERE,
            composebox_handler.omnibox_controller()
                ->client()
                ->GetPageClassification(/*is_prefetch=*/false));

  const GURL kTestUrl("https://www.google.com/search?q=aim+query&udm=50");
  GURL captured_url;
  ui::mojom::WindowOpenDisposition captured_disposition;
  ui::PageTransition captured_transition;
  EXPECT_CALL(*factory_service,
              OpenUrl(testing::_, testing::_, testing::_, "", testing::_))
      .WillOnce(
          [&](const GURL& url, ui::mojom::WindowOpenDisposition disposition,
              ui::PageTransition transition, const std::string& extra_headers,
              base::OnceCallback<void(content::NavigationHandle&)> callback) {
            captured_url = url;
            captured_disposition = disposition;
            captured_transition = transition;
          });

  composebox_handler.OpenUrl(kTestUrl,
                             ui::mojom::WindowOpenDisposition::kCurrentTab,
                             base::NullCallback());

  EXPECT_EQ(kTestUrl, captured_url);
  EXPECT_EQ(ui::mojom::WindowOpenDisposition::kCurrentTab,
            captured_disposition);
  EXPECT_TRUE(ui::PageTransitionCoreTypeIs(captured_transition,
                                           ui::PAGE_TRANSITION_GENERATED));
}

TEST_F(OmniboxEverywhereHandlerTest,
       ExecuteScreenshotOptionGatingAndDisclosureCancel) {
  SetUpAimEligibilityService(/*is_fusebox_eligible=*/true);
  testing::NiceMock<MockOmniboxEverywhereService>* factory_service = nullptr;
  OmniboxEverywhereServiceFactory::GetInstance()->SetTestingFactoryAndUse(
      profile(),
      base::BindLambdaForTesting([&](content::BrowserContext* context)
                                     -> std::unique_ptr<KeyedService> {
        auto service =
            std::make_unique<testing::NiceMock<MockOmniboxEverywhereService>>(
                Profile::FromBrowserContext(context));
        factory_service = service.get();
        return service;
      }));
  ASSERT_TRUE(factory_service);

  OmniboxEverywhereUI ui(&web_ui_);
  testing::NiceMock<MockOmniboxEverywherePage> mock_everywhere_page;
  mojo::Remote<omnibox_everywhere::mojom::PageHandler> page_handler_remote;
  ui.CreatePageHandler(mock_everywhere_page.BindAndGetRemote(),
                       page_handler_remote.BindNewPipeAndPassReceiver());

  testing::NiceMock<MockSearchboxPage> mock_searchbox_page;
  mojo::Remote<searchbox::mojom::PageHandler> searchbox_handler_remote;
  ui.CreatePageHandler(mock_searchbox_page.BindAndGetRemote(),
                       searchbox_handler_remote.BindNewPipeAndPassReceiver());
  ASSERT_NE(nullptr, ui.omnibox_handler());
  auto* screenshare_controller =
      ui.omnibox_handler()->screenshare_controller_for_testing();
  ASSERT_NE(nullptr, screenshare_controller);

  // Null controller or Fusebox disabled immediately notifies upload cancelled.
  EXPECT_CALL(mock_everywhere_page, OnContextUploadCancelled()).Times(1);
  ui.ExecuteScreenshotOption(OmniboxEverywhereUI::kScreenshotEntireScreen,
                             /*controller=*/nullptr);
  mock_everywhere_page.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&mock_everywhere_page);

  profile()->GetPrefs()->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereShowAiMode, false);
  EXPECT_CALL(mock_everywhere_page, OnContextUploadCancelled()).Times(1);
  ui.ExecuteScreenshotOption(OmniboxEverywhereUI::kScreenshotEntireScreen,
                             screenshare_controller->GetWeakPtr());
  mock_everywhere_page.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&mock_everywhere_page);

  // With Fusebox enabled and disclosure unaccepted, cancelling the disclosure
  // dialog notifies upload cancelled.
  profile()->GetPrefs()->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereShowAiMode, true);
  base::OnceClosure captured_on_cancelled;
  EXPECT_CALL(*factory_service, OnLensSearchClicked()).Times(0);
  EXPECT_CALL(*factory_service,
              ShowScreenshotDisclosureDialog(testing::_, testing::_))
      .WillOnce([&](base::OnceClosure /*on_accepted*/,
                    base::OnceClosure on_cancelled) {
        captured_on_cancelled = std::move(on_cancelled);
      });
  ui.ExecuteScreenshotOption(OmniboxEverywhereUI::kScreenshotRegion,
                             screenshare_controller->GetWeakPtr());
  ASSERT_TRUE(captured_on_cancelled);
  EXPECT_CALL(mock_everywhere_page, OnContextUploadCancelled()).Times(1);
  std::move(captured_on_cancelled).Run();
  mock_everywhere_page.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&mock_everywhere_page);

  // Both OmniboxEverywhereHandler and ComposeboxEverywhereHandler resolve
  // StartScreenshare and CaptureRegionScreenshot callbacks with std::nullopt.
  bool omnibox_start_called = false;
  handler_->StartScreenshare(
      /*prefer_entire_screen=*/true,
      base::BindLambdaForTesting(
          [&](const std::optional<base::UnguessableToken>& token) {
            omnibox_start_called = true;
            EXPECT_FALSE(token.has_value());
          }));
  EXPECT_TRUE(omnibox_start_called);

  bool omnibox_region_called = false;
  handler_->CaptureRegionScreenshot(base::BindLambdaForTesting(
      [&](const std::optional<base::UnguessableToken>& token) {
        omnibox_region_called = true;
        EXPECT_FALSE(token.has_value());
      }));
  EXPECT_TRUE(omnibox_region_called);

  mojo::Remote<composebox::mojom::PageHandler> composebox_remote;
  mojo::Remote<searchbox::mojom::PageHandler> composebox_searchbox_remote;
  testing::NiceMock<MockSearchboxPage> composebox_mock_page;
  ComposeboxEverywhereHandlerPublic composebox_handler(
      composebox_remote.BindNewPipeAndPassReceiver(),
      composebox_searchbox_remote.BindNewPipeAndPassReceiver(),
      composebox_mock_page.BindAndGetRemote(), profile(), web_contents(),
      base::BindLambdaForTesting(
          [&]() { return contextual_session_handle_.get(); }),
      base::DoNothing(), /*screenshare_delegate=*/nullptr);

  bool composebox_start_called = false;
  composebox_handler.StartScreenshare(
      /*prefer_entire_screen=*/false,
      base::BindLambdaForTesting(
          [&](const std::optional<base::UnguessableToken>& token) {
            composebox_start_called = true;
            EXPECT_FALSE(token.has_value());
          }));
  EXPECT_TRUE(composebox_start_called);

  bool composebox_region_called = false;
  composebox_handler.CaptureRegionScreenshot(base::BindLambdaForTesting(
      [&](const std::optional<base::UnguessableToken>& token) {
        composebox_region_called = true;
        EXPECT_FALSE(token.has_value());
      }));
  EXPECT_TRUE(composebox_region_called);
}

TEST_F(OmniboxEverywhereHandlerTest, NoWindowChipsWithoutDesktopWindowService) {
  base::HistogramTester histograms;
  // The mock browser process has no `OmniboxEverywhereService` (and therefore
  // no `DesktopWindowService`), like with `kOmniboxEverywhereSmartChips` off.
  OmniboxEverywhereUI ui(&web_ui_);
  testing::NiceMock<MockOmniboxEverywherePage> mock_everywhere_page;
  mojo::Remote<omnibox_everywhere::mojom::PageHandler> page_handler_remote;
  ui.CreatePageHandler(mock_everywhere_page.BindAndGetRemote(),
                       page_handler_remote.BindNewPipeAndPassReceiver());

  base::test::TestFuture<std::vector<omnibox_everywhere::WindowChips::Chip>>
      chips;
  ui.GetWindowChips(chips.GetCallback());
  EXPECT_TRUE(chips.Get().empty());

  base::test::TestFuture<bool> attached;
  ui.AddWindowChipContext(/*chip_id=*/0, attached.GetCallback());
  EXPECT_FALSE(attached.Get());
  histograms.ExpectTotalCount("OmniboxEverywhere.WindowChips.Result", 0);
}

class FakeWindowCapturer : public webrtc::DesktopCapturer {
 public:
  enum class Mode {
    kFailSelectSource,
    kStallCapture,
    kSucceed,
  };

  explicit FakeWindowCapturer(
      Mode mode,
      std::optional<SourceId>* selected_source_id = nullptr)
      : mode_(mode), selected_source_id_(selected_source_id) {}
  ~FakeWindowCapturer() override = default;

  void Start(Callback* callback) override { callback_ = callback; }
  void CaptureFrame() override {
    switch (mode_) {
      case Mode::kStallCapture:
        return;
      case Mode::kSucceed: {
        auto frame = std::make_unique<webrtc::BasicDesktopFrame>(
            webrtc::DesktopSize(2, 2));
        frame->SetFrameDataToBlack();
        callback_->OnCaptureResult(Result::SUCCESS, std::move(frame));
        return;
      }
      case Mode::kFailSelectSource:
        NOTREACHED();
    }
  }
  bool GetSourceList(SourceList* sources) override { return true; }
  bool SelectSource(SourceId id) override {
    if (selected_source_id_) {
      *selected_source_id_ = id;
      // Clear once recorded so later calls won't dereference a dead test local.
      selected_source_id_ = nullptr;
    }
    return mode_ != Mode::kFailSelectSource;
  }

 private:
  Mode mode_;
  raw_ptr<std::optional<SourceId>> selected_source_id_;
  raw_ptr<Callback> callback_ = nullptr;
};

class OmniboxEverywhereWindowChipsTest : public OmniboxEverywhereHandlerTest {
 public:
  TestingProfile::TestingFactories GetTestingFactories() const override {
    auto factories = OmniboxEverywhereHandlerTest::GetTestingFactories();
    // Use a mock contextual search service so fake-captured screenshots can
    // attach to the query in tests.
    factories.push_back(TestingProfile::TestingFactory{
        ContextualSearchServiceFactory::GetInstance(),
        base::BindRepeating(&BuildMockContextualSearchServiceInstance)});
    return factories;
  }

  void SetUp() override {
    smart_chips_feature_.InitAndEnableFeature(
        omnibox::kOmniboxEverywhereSmartChips);
    OmniboxEverywhereHandlerTest::SetUp();
    omnibox_everywhere::prefs::SetShowShortcutsPrefValue(
        profile(),
        omnibox_everywhere::prefs::ShowShortcutsPrefValue::kSmartChips);
    // Configure attachment limits so fake-captured PNG screenshots can attach.
    auto* composebox = scoped_config().config.mutable_composebox();
    composebox->set_max_num_files(5);
    composebox->mutable_attachment_upload()->set_max_size_bytes(1024 * 1024);
    composebox->mutable_image_upload()->set_mime_types_allowed("image/png");

    web_ui_.set_render_frame_host(web_contents()->GetPrimaryMainFrame());
    SetUpAimEligibilityService(/*is_fusebox_eligible=*/true);
    service_ = SetUpMockService();
    ON_CALL(*service_, GetDesktopWindowService)
        .WillByDefault(testing::Return(&desktop_windows_));
    web_contents()->WasShown();

    ui_ = std::make_unique<OmniboxEverywhereUI>(&web_ui_);
    ui_->CreatePageHandler(mock_everywhere_page_.BindAndGetRemote(),
                           page_handler_remote_.BindNewPipeAndPassReceiver());
    ui_->CreatePageHandler(
        mock_searchbox_page_.BindAndGetRemote(),
        searchbox_handler_remote_.BindNewPipeAndPassReceiver());
  }

  void TearDown() override {
    page_handler_remote_.reset();
    searchbox_handler_remote_.reset();
    ui_.reset();
    service_ = nullptr;
    web_ui_.set_render_frame_host(nullptr);
    OmniboxEverywhereHandlerTest::TearDown();
  }

 protected:
  static constexpr content::DesktopMediaID kWindowMediaId{
      content::DesktopMediaID::TYPE_WINDOW, 42};

  void ExpectSnapshot(std::vector<omnibox_everywhere::WindowInfo> windows) {
    EXPECT_CALL(desktop_windows_, GetSnapshot(testing::_))
        .WillOnce([windows = std::move(windows)](
                      omnibox_everywhere::DesktopWindowService::SnapshotCallback
                          callback) mutable {
          omnibox_everywhere::DesktopWindowSnapshot snapshot;
          snapshot.windows = std::move(windows);
          std::move(callback).Run(std::move(snapshot));
        });
  }

  std::vector<omnibox_everywhere::WindowChips::Chip> GetWindowChips() {
    base::test::TestFuture<std::vector<omnibox_everywhere::WindowChips::Chip>>
        chips;
    ui_->GetWindowChips(chips.GetCallback());
    return chips.Take();
  }

  uint32_t LoadSingleChip() {
    omnibox_everywhere::WindowInfo window;
    window.id = omnibox_everywhere::WindowId(42);
    window.title = u"Notes";
    ExpectSnapshot({std::move(window)});
    auto chips = GetWindowChips();
    EXPECT_EQ(chips.size(), 1u);
    return chips.empty() ? 0 : chips[0].id;
  }

  void StartAddWindowChipContext(uint32_t chip_id,
                                 base::OnceCallback<void(bool)> callback,
                                 bool with_user_activation = true) {
    if (with_user_activation) {
      content::RenderFrameHostTester::For(web_contents()->GetPrimaryMainFrame())
          ->SimulateUserActivation();
    }
    ui_->AddWindowChipContext(chip_id, std::move(callback));
  }

  bool AddWindowChipContext(uint32_t chip_id,
                            bool with_user_activation = true) {
    base::test::TestFuture<bool> attached;
    StartAddWindowChipContext(chip_id, attached.GetCallback(),
                              with_user_activation);
    return attached.Get();
  }

  void StubDisclosure(bool accept) {
    EXPECT_CALL(*service_,
                ShowScreenshotDisclosureDialog(testing::_, testing::_))
        .WillOnce([accept](base::OnceClosure on_accepted,
                           base::OnceClosure on_cancelled) {
          std::move(accept ? on_accepted : on_cancelled).Run();
        });
  }

  void HoldNextDisclosure(base::OnceClosure* on_accepted_out) {
    EXPECT_CALL(*service_,
                ShowScreenshotDisclosureDialog(testing::_, testing::_))
        .WillOnce([on_accepted_out](base::OnceClosure on_accepted,
                                    base::OnceClosure /*on_cancelled*/) {
          *on_accepted_out = std::move(on_accepted);
        });
  }

  void StubWindowLookup(
      base::expected<omnibox_everywhere::CurrentWindow,
                     omnibox_everywhere::WindowUnavailable> result) {
    EXPECT_CALL(desktop_windows_,
                GetCurrentWindow(omnibox_everywhere::WindowId(42), testing::_))
        .WillOnce(base::test::RunOnceCallback<1>(std::move(result)));
  }

  void HoldNextWindowLookup(
      omnibox_everywhere::DesktopWindowService::CurrentWindowCallback*
          callback_out) {
    EXPECT_CALL(desktop_windows_,
                GetCurrentWindow(omnibox_everywhere::WindowId(42), testing::_))
        .WillOnce(
            [callback_out](
                omnibox_everywhere::WindowId,
                omnibox_everywhere::DesktopWindowService::CurrentWindowCallback
                    cb) { *callback_out = std::move(cb); });
  }

  std::unique_ptr<content::desktop_capture::ScopedDesktopCapturerForTesting>
  StartStalledCapture(uint32_t chip_id,
                      base::test::TestFuture<bool>* result_out) {
    omnibox_everywhere::prefs::SetScreenshotDisclosureAccepted(profile(), true);
    StubWindowLookup(
        omnibox_everywhere::CurrentWindow{.media_id = kWindowMediaId});
    auto capturer = std::make_unique<
        content::desktop_capture::ScopedDesktopCapturerForTesting>(
        std::make_unique<FakeWindowCapturer>(
            FakeWindowCapturer::Mode::kStallCapture));
    StartAddWindowChipContext(chip_id, result_out->GetCallback());
    return capturer;
  }

  base::test::ScopedFeatureList smart_chips_feature_;
  testing::StrictMock<MockDesktopWindowService> desktop_windows_;
  raw_ptr<testing::NiceMock<MockOmniboxEverywhereService>> service_ = nullptr;
  testing::NiceMock<MockOmniboxEverywherePage> mock_everywhere_page_;
  mojo::Remote<omnibox_everywhere::mojom::PageHandler> page_handler_remote_;
  testing::NiceMock<MockSearchboxPage> mock_searchbox_page_;
  mojo::Remote<searchbox::mojom::PageHandler> searchbox_handler_remote_;
  std::unique_ptr<OmniboxEverywhereUI> ui_;
};

// `GetWindowChips()` returns chips when eligible, and drops calls
// without hitting `DesktopWindowService` when hidden, AI Mode is off, or
// content sharing is disabled.
TEST_F(OmniboxEverywhereWindowChipsTest, GetWindowChipsRespectsGating) {
  omnibox_everywhere::WindowInfo window;
  window.id = omnibox_everywhere::WindowId(42);
  window.title = u"Notes";
  ExpectSnapshot({std::move(window)});

  EXPECT_THAT(GetWindowChips(),
              testing::ElementsAre(testing::Field(
                  &omnibox_everywhere::WindowChips::Chip::title, u"Notes")));

  // Demoted popup returns empty without calling GetSnapshot().
  EXPECT_CALL(desktop_windows_, GetSnapshot).Times(0);
  ON_CALL(*service_, IsPopupVisibleForProfile)
      .WillByDefault(testing::Return(false));
  EXPECT_TRUE(GetWindowChips().empty());
  ON_CALL(*service_, IsPopupVisibleForProfile)
      .WillByDefault(testing::Return(true));

  // Hidden WebContents returns empty without calling GetSnapshot().
  web_contents()->WasHidden();
  EXPECT_TRUE(GetWindowChips().empty());
  web_contents()->WasShown();

  // Disabled AI Mode returns empty without calling GetSnapshot().
  profile()->GetPrefs()->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereShowAiMode, false);
  EXPECT_TRUE(GetWindowChips().empty());
  profile()->GetPrefs()->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereShowAiMode, true);

  // Disabled content sharing returns empty without calling GetSnapshot().
  profile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kDisabled));
  EXPECT_TRUE(GetWindowChips().empty());
  profile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kEnabled));

  // Disabled smart chips pref or explicitly enabled shortcuts returns empty
  // without calling GetSnapshot().
  omnibox_everywhere::prefs::SetShowShortcutsPrefValue(
      profile(), omnibox_everywhere::prefs::ShowShortcutsPrefValue::kNone);
  EXPECT_TRUE(GetWindowChips().empty());

  omnibox_everywhere::prefs::SetShowShortcutsPrefValue(
      profile(), omnibox_everywhere::prefs::ShowShortcutsPrefValue::kShortcuts);
  EXPECT_TRUE(GetWindowChips().empty());
}

TEST_F(OmniboxEverywhereWindowChipsTest,
       OnDismissMostVisitedDoesNotDisableSmartChips) {
  ui_->page_handler()->OnDismissMostVisited();

  EXPECT_EQ(
      profile()->GetPrefs()->GetInteger(
          omnibox_everywhere::prefs::kOmniboxEverywhereShowShortcuts),
      static_cast<int>(
          omnibox_everywhere::prefs::ShowShortcutsPrefValue::kSmartChips));
  EXPECT_TRUE(omnibox_everywhere::prefs::IsOmniboxEverywhereSmartChipsVisible(
      profile(), /*smart_chips_available=*/true));
}

// `AddWindowChipContext()` rejects clicks without transient user activation
// or for an unknown chip id before reaching disclosure or capture.
TEST_F(OmniboxEverywhereWindowChipsTest,
       AddWindowChipContextRequiresUserActivationAndValidChip) {
  base::HistogramTester histograms;
  const uint32_t chip_id = LoadSingleChip();

  EXPECT_CALL(*service_, ShowScreenshotDisclosureDialog).Times(0);
  EXPECT_CALL(desktop_windows_, GetCurrentWindow).Times(0);

  EXPECT_FALSE(AddWindowChipContext(chip_id, /*with_user_activation=*/false));
  EXPECT_FALSE(
      AddWindowChipContext(chip_id + 1, /*with_user_activation=*/false));

  // Stale clicks when window chips are unavailable don't record `kStaleChip`.
  ON_CALL(*service_, IsPopupVisibleForProfile)
      .WillByDefault(testing::Return(false));
  EXPECT_FALSE(
      AddWindowChipContext(chip_id + 1, /*with_user_activation=*/true));
  ON_CALL(*service_, IsPopupVisibleForProfile)
      .WillByDefault(testing::Return(true));
  histograms.ExpectTotalCount("OmniboxEverywhere.WindowChips.Result", 0);

  EXPECT_FALSE(
      AddWindowChipContext(chip_id + 1, /*with_user_activation=*/true));
  histograms.ExpectUniqueSample(
      "OmniboxEverywhere.WindowChips.Result",
      OmniboxEverywhereUI::WindowChipResult::kStaleChip, 1);
}

// Cancelling screenshot disclosure or finding the window unavailable after
// disclosure returns false without opening Composebox.
TEST_F(OmniboxEverywhereWindowChipsTest,
       AddWindowChipContextDisclosureCancelAndUnavailableWindow) {
  base::HistogramTester histograms;
  const uint32_t chip_id = LoadSingleChip();

  // Declining disclosure notifies upload cancelled without checking the window
  // or recording a chip result.
  StubDisclosure(/*accept=*/false);
  EXPECT_CALL(mock_everywhere_page_, OnContextUploadCancelled()).Times(1);
  EXPECT_CALL(desktop_windows_, GetCurrentWindow).Times(0);
  EXPECT_CALL(mock_everywhere_page_, OpenComposebox).Times(0);
  EXPECT_FALSE(AddWindowChipContext(chip_id));
  mock_everywhere_page_.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&mock_everywhere_page_);
  histograms.ExpectTotalCount("OmniboxEverywhere.WindowChips.Result", 0);

  // Accepting disclosure proceeds to window re-check; closed or hidden windows
  // fail and record the matching result without opening Composebox.
  StubDisclosure(/*accept=*/true);
  StubWindowLookup(
      base::unexpected(omnibox_everywhere::WindowUnavailable::kClosed));
  EXPECT_CALL(mock_everywhere_page_, OpenComposebox).Times(0);
  EXPECT_FALSE(AddWindowChipContext(chip_id));
  histograms.ExpectUniqueSample(
      "OmniboxEverywhere.WindowChips.Result",
      OmniboxEverywhereUI::WindowChipResult::kWindowClosed, 1);

  StubDisclosure(/*accept=*/true);
  StubWindowLookup(
      base::unexpected(omnibox_everywhere::WindowUnavailable::kNotVisible));
  EXPECT_CALL(mock_everywhere_page_, OpenComposebox).Times(0);
  EXPECT_FALSE(AddWindowChipContext(chip_id));
  histograms.ExpectBucketCount(
      "OmniboxEverywhere.WindowChips.Result",
      OmniboxEverywhereUI::WindowChipResult::kWindowNotVisible, 1);
  histograms.ExpectTotalCount("OmniboxEverywhere.WindowChips.Result", 2);
}

// After window re-check, `StartWindowChipCapture()` aborts if popup
// visibility was lost, and otherwise delegates capture to `CaptureWindow()`.
TEST_F(OmniboxEverywhereWindowChipsTest,
       AddWindowChipContextRechecksEligibilityAndDelegatesCapture) {
  base::HistogramTester histograms;
  omnibox_everywhere::prefs::SetScreenshotDisclosureAccepted(profile(), true);
  const uint32_t chip_id = LoadSingleChip();

  // Popup demoted while `GetCurrentWindow()` is in flight aborts cleanly
  // before calling `CaptureWindow()`.
  omnibox_everywhere::DesktopWindowService::CurrentWindowCallback
      pending_window_callback;
  HoldNextWindowLookup(&pending_window_callback);
  base::test::TestFuture<bool> demoted_result;
  StartAddWindowChipContext(chip_id, demoted_result.GetCallback());
  ASSERT_TRUE(pending_window_callback);

  EXPECT_CALL(*service_, IsPopupVisibleForProfile())
      .WillRepeatedly(testing::Return(false));
  EXPECT_CALL(mock_everywhere_page_, OpenComposebox).Times(0);
  std::move(pending_window_callback)
      .Run(omnibox_everywhere::CurrentWindow{.media_id = kWindowMediaId});
  EXPECT_FALSE(demoted_result.Get());
  histograms.ExpectTotalCount("OmniboxEverywhere.WindowChips.Result", 0);
  testing::Mock::VerifyAndClearExpectations(service_);
  testing::Mock::VerifyAndClearExpectations(&mock_everywhere_page_);

  // Eligible re-check delegates capture to `CaptureWindow()` without opening
  // Composebox up front or sending `OnContextUploadCancelled()`.
  ON_CALL(*service_, IsPopupVisibleForProfile)
      .WillByDefault(testing::Return(true));
  StubWindowLookup(
      omnibox_everywhere::CurrentWindow{.media_id = kWindowMediaId});
  std::optional<webrtc::DesktopCapturer::SourceId> selected_source_id;
  content::desktop_capture::ScopedDesktopCapturerForTesting fail_capturer(
      std::make_unique<FakeWindowCapturer>(
          FakeWindowCapturer::Mode::kFailSelectSource, &selected_source_id));
  EXPECT_CALL(mock_everywhere_page_, OpenComposebox).Times(0);
  EXPECT_CALL(mock_everywhere_page_, OnContextUploadCancelled()).Times(0);

  EXPECT_FALSE(AddWindowChipContext(chip_id));
  mock_everywhere_page_.FlushForTesting();
  EXPECT_EQ(selected_source_id, 42);
  histograms.ExpectUniqueSample(
      "OmniboxEverywhere.WindowChips.Result",
      OmniboxEverywhereUI::WindowChipResult::kCaptureFailed, 1);
}

// Successful capture attaches the screenshot and records `kAttached`.
TEST_F(OmniboxEverywhereWindowChipsTest,
       AddWindowChipContextAttachesAndRecordsMetric) {
  base::HistogramTester histograms;
  omnibox_everywhere::prefs::SetScreenshotDisclosureAccepted(profile(), true);
  const uint32_t chip_id = LoadSingleChip();

  StubWindowLookup(
      omnibox_everywhere::CurrentWindow{.media_id = kWindowMediaId});
  std::optional<webrtc::DesktopCapturer::SourceId> selected_source_id;
  content::desktop_capture::ScopedDesktopCapturerForTesting success_capturer(
      std::make_unique<FakeWindowCapturer>(FakeWindowCapturer::Mode::kSucceed,
                                           &selected_source_id));

  EXPECT_TRUE(AddWindowChipContext(chip_id));
  EXPECT_EQ(selected_source_id, 42);
  histograms.ExpectUniqueSample(
      "OmniboxEverywhere.WindowChips.Result",
      OmniboxEverywhereUI::WindowChipResult::kAttached, 1);
}

// Busy clicks before disclosure, after disclosure, or after the window
// re-check record `kBusy` once without also recording `kCaptureFailed`.
TEST_F(OmniboxEverywhereWindowChipsTest,
       AddWindowChipContextRecordsBusyWhenScreenshareInProgress) {
  base::HistogramTester histograms;
  const uint32_t chip_id = LoadSingleChip();

  base::OnceClosure pending_disclosure;
  HoldNextDisclosure(&pending_disclosure);
  base::test::TestFuture<bool> post_disclosure_result;
  StartAddWindowChipContext(chip_id, post_disclosure_result.GetCallback());

  omnibox_everywhere::prefs::SetScreenshotDisclosureAccepted(profile(), true);

  omnibox_everywhere::DesktopWindowService::CurrentWindowCallback
      pending_window_callback;
  HoldNextWindowLookup(&pending_window_callback);
  base::test::TestFuture<bool> post_recheck_result;
  StartAddWindowChipContext(chip_id, post_recheck_result.GetCallback());

  base::test::TestFuture<bool> stalled_capture_result;
  auto stall_capturer = StartStalledCapture(chip_id, &stalled_capture_result);

  EXPECT_FALSE(AddWindowChipContext(chip_id));
  std::move(pending_disclosure).Run();
  EXPECT_FALSE(post_disclosure_result.Get());
  std::move(pending_window_callback)
      .Run(omnibox_everywhere::CurrentWindow{.media_id = kWindowMediaId});
  EXPECT_FALSE(post_recheck_result.Get());

  histograms.ExpectUniqueSample("OmniboxEverywhere.WindowChips.Result",
                                OmniboxEverywhereUI::WindowChipResult::kBusy,
                                3);
}

// Tearing down the UI mid-capture records `kCaptureFailed`.
TEST_F(OmniboxEverywhereWindowChipsTest,
       AddWindowChipContextMidCaptureTeardownRecordsCaptureFailed) {
  base::HistogramTester histograms;
  const uint32_t chip_id = LoadSingleChip();

  base::test::TestFuture<bool> capture_result;
  auto stall_capturer = StartStalledCapture(chip_id, &capture_result);

  page_handler_remote_.reset();
  searchbox_handler_remote_.reset();
  ui_.reset();
  EXPECT_FALSE(capture_result.Get());
  histograms.ExpectUniqueSample(
      "OmniboxEverywhere.WindowChips.Result",
      OmniboxEverywhereUI::WindowChipResult::kCaptureFailed, 1);
}

TEST_F(OmniboxEverywhereHandlerTest,
       ComposeboxEverywhereScreenshotOpensWithInPlaceWindow) {
  MockOmniboxEverywhereService* factory_service = nullptr;
  OmniboxEverywhereServiceFactory::GetInstance()->SetTestingFactoryAndUse(
      profile(),
      base::BindLambdaForTesting([&](content::BrowserContext* context)
                                     -> std::unique_ptr<KeyedService> {
        auto service = std::make_unique<MockOmniboxEverywhereService>(
            Profile::FromBrowserContext(context));
        factory_service = service.get();
        return service;
      }));
  ASSERT_TRUE(factory_service);

  mojo::Remote<composebox::mojom::PageHandler> composebox_remote;
  mojo::Remote<searchbox::mojom::PageHandler> searchbox_remote;
  testing::NiceMock<MockSearchboxPage> mock_page;
  ComposeboxEverywhereHandlerPublic composebox_handler(
      composebox_remote.BindNewPipeAndPassReceiver(),
      searchbox_remote.BindNewPipeAndPassReceiver(),
      mock_page.BindAndGetRemote(), profile(), web_contents(),
      base::BindLambdaForTesting(
          [&]() { return contextual_session_handle_.get(); }),
      base::DoNothing(), /*screenshare_delegate=*/nullptr);

  // Regular uploaded images (not added via AddFileContextToPage) should open
  // via OpenUrl, not OpenUrlInNewWindow.
  const base::UnguessableToken uploaded_image_token =
      contextual_session_handle_->CreateContextToken();
  query_controller_->AddFileInfoForTesting(uploaded_image_token,
                                           lens::MimeType::kImage);

  const GURL kUploadedImageUrl(
      "https://www.google.com/search?q=uploaded+image+query&udm=50");
  EXPECT_CALL(*factory_service, OpenUrlInNewWindow(testing::_, testing::_,
                                                   testing::_, testing::_))
      .Times(0);
  EXPECT_CALL(
      *factory_service,
      OpenUrl(kUploadedImageUrl, ui::mojom::WindowOpenDisposition::kCurrentTab,
              testing::_, "", testing::_))
      .Times(1);
  composebox_handler.ProcessContextAndOpenUrl(
      kUploadedImageUrl, ui::mojom::WindowOpenDisposition::kCurrentTab);
  testing::Mock::VerifyAndClearExpectations(factory_service);

  // Screenshots (added via AddFileContextToPage) should open with an in-place
  // window.
  const base::UnguessableToken screenshot_token =
      contextual_session_handle_->CreateContextToken();
  query_controller_->AddFileInfoForTesting(screenshot_token,
                                           lens::MimeType::kImage);
  composebox_handler.AddFileContextToPage(
      screenshot_token, searchbox::mojom::SelectedFileInfo::New());

  const GURL kScreenshotUrl(
      "https://www.google.com/search?q=screenshot+query&udm=50");

  // An explicit new tab request still opens a tab.
  EXPECT_CALL(*factory_service, OpenUrlInNewWindow).Times(0);
  EXPECT_CALL(*factory_service,
              OpenUrl(kScreenshotUrl,
                      ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
                      testing::_, "", testing::_));
  composebox_handler.OpenUrl(
      kScreenshotUrl, ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      base::NullCallback());
  testing::Mock::VerifyAndClearExpectations(factory_service);

  GURL captured_url;
  ui::PageTransition captured_transition;
  EXPECT_CALL(*factory_service, OpenUrl(testing::_, testing::_, testing::_,
                                        testing::_, testing::_))
      .Times(0);
  EXPECT_CALL(*factory_service,
              OpenUrlInNewWindow(testing::_, testing::_, "", testing::_))
      .WillOnce(
          [&](const GURL& url, ui::PageTransition transition,
              const std::string& extra_headers,
              base::OnceCallback<void(content::NavigationHandle&)> callback) {
            captured_url = url;
            captured_transition = transition;
          });

  composebox_handler.ProcessContextAndOpenUrl(
      kScreenshotUrl, ui::mojom::WindowOpenDisposition::kCurrentTab);

  EXPECT_EQ(kScreenshotUrl, captured_url);
  EXPECT_TRUE(ui::PageTransitionCoreTypeIs(captured_transition,
                                           ui::PAGE_TRANSITION_GENERATED));
}

TEST_F(OmniboxEverywhereHandlerTest, PushesSearchEngineInfoOnConstruction) {
  const std::string expected_icon_path = GetDefaultSearchProviderIcon(
      template_url_service(), /*is_dark_mode=*/false);
  const std::string expected_dark_mode_icon_path = GetDefaultSearchProviderIcon(
      template_url_service(), /*is_dark_mode=*/true);
  EXPECT_CALL(page_, SetSearchEngineInfo(testing::_))
      .WillOnce([&](searchbox::mojom::SearchEngineInfoPtr info) {
        ASSERT_TRUE(info);
        // Matches the text Omnibox Everywhere showed before the placeholder
        // became DSE-specific.
        EXPECT_EQ("Search Google or type a URL", info->placeholder_text);
        EXPECT_EQ(expected_icon_path, info->icon_path);
        EXPECT_EQ(expected_dark_mode_icon_path, info->dark_mode_icon_path);
      });
  page_.FlushForTesting();
}

TEST_F(OmniboxEverywhereHandlerTest,
       PushesSearchEngineInfoWhenDefaultSearchEngineChanges) {
  // Drain the push from construction.
  page_.FlushForTesting();

  searchbox::mojom::SearchEngineInfoPtr last_info;
  EXPECT_CALL(page_, SetSearchEngineInfo(testing::_))
      .Times(testing::AtLeast(1))
      .WillRepeatedly([&](searchbox::mojom::SearchEngineInfoPtr info) {
        last_info = std::move(info);
      });
  EXPECT_CALL(page_, SetAvailableKeywordModels(testing::_, testing::_))
      .Times(testing::AnyNumber());
  EXPECT_CALL(page_, SetAvailableKeywordModels(testing::_, "example.com"))
      .Times(testing::AtLeast(1));

  TemplateURLData data;
  data.SetShortName(u"Example");
  data.SetKeyword(u"example.com");
  data.SetURL("https://example.com/search?q={searchTerms}");
  data.favicon_url = GURL("https://example.com/favicon.ico");
  template_url_service()->SetUserSelectedDefaultSearchProvider(
      template_url_service()->Add(std::make_unique<TemplateURL>(data)));
  page_.FlushForTesting();

  ASSERT_TRUE(last_info);
  EXPECT_EQ("Search Example or type a URL", last_info->placeholder_text);
  EXPECT_THAT(last_info->icon_path,
              testing::StartsWith(
                  "chrome://favicon2/?iconUrl=https%3A%2F%2Fexample.com%2F"
                  "favicon.ico"));
  EXPECT_EQ(last_info->icon_path, last_info->dark_mode_icon_path);
}

TEST_F(OmniboxEverywhereHandlerTest,
       PushesNullSearchEngineInfoWhenNoDefaultSearchEngine) {
  // Drain the push from construction.
  page_.FlushForTesting();

  EXPECT_CALL(page_, SetSearchEngineInfo(testing::IsFalse()))
      .Times(testing::AtLeast(1));

  // Equivalent to the DefaultSearchProviderEnabled=false policy.
  SetManagedDefaultSearchPreferences(TemplateURLData(), /*enabled=*/false,
                                     profile());
  ASSERT_FALSE(template_url_service()->GetDefaultSearchProvider());
  page_.FlushForTesting();
}

TEST_F(OmniboxEverywhereHandlerTest,
       ShowRegionSelectOverlayForDisplaysForwardsToService) {
  MockOmniboxEverywhereService* factory_service = nullptr;
  OmniboxEverywhereServiceFactory::GetInstance()->SetTestingFactoryAndUse(
      profile(),
      base::BindLambdaForTesting([&](content::BrowserContext* context)
                                     -> std::unique_ptr<KeyedService> {
        auto service = std::make_unique<MockOmniboxEverywhereService>(
            Profile::FromBrowserContext(context));
        factory_service = service.get();
        return service;
      }));
  ASSERT_TRUE(factory_service);

  SkBitmap input_bitmap;
  input_bitmap.allocN32Pixels(20, 20);
  input_bitmap.eraseColor(SK_ColorRED);
  SkBitmap result_bitmap;
  result_bitmap.allocN32Pixels(10, 10);
  result_bitmap.eraseColor(SK_ColorBLUE);

  EXPECT_CALL(*factory_service,
              ShowRegionSelectOverlayForDisplays(testing::_, testing::_))
      .WillOnce(
          [&](const OmniboxEverywhereService::RegionSelectDisplaysParams&
                  params,
              OmniboxEverywhereService::RegionSelectDisplaysCallback callback) {
            ASSERT_EQ(params.screenshots.size(), 1u);
            ASSERT_TRUE(params.screenshots.contains(7));
            EXPECT_EQ(params.screenshots.at(7).getColor(0, 0), SK_ColorRED);
            std::move(callback).Run(
                {.outcome = OmniboxEverywhereService::
                     RegionSelectDisplaysResult::Outcome::kSelected,
                 .bitmap = result_bitmap});
          });

  OmniboxEverywhereUI ui(&web_ui_);
  OmniboxEverywhereUI::RegionSelectDisplaysParams params;
  params.screenshots.emplace(7, input_bitmap);
  base::test::TestFuture<const OmniboxEverywhereUI::RegionSelectDisplaysResult&>
      future;
  ui.ShowRegionSelectOverlayForDisplays(params, future.GetCallback());

  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(
      future.Get().outcome,
      OmniboxEverywhereUI::RegionSelectDisplaysResult::Outcome::kSelected);
  EXPECT_EQ(future.Get().bitmap.width(), 10);
  EXPECT_EQ(future.Get().bitmap.getColor(0, 0), SK_ColorBLUE);
}

TEST_F(OmniboxEverywhereHandlerTest,
       ShowRegionSelectOverlayForDisplaysWithoutServiceCancels) {
  OmniboxEverywhereServiceFactory::GetInstance()->SetTestingFactory(
      profile(),
      base::BindLambdaForTesting(
          [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
            return nullptr;
          }));

  OmniboxEverywhereUI ui(&web_ui_);
  base::test::TestFuture<const OmniboxEverywhereUI::RegionSelectDisplaysResult&>
      future;
  ui.ShowRegionSelectOverlayForDisplays({}, future.GetCallback());

  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(
      future.Get().outcome,
      OmniboxEverywhereUI::RegionSelectDisplaysResult::Outcome::kCancelled);
  EXPECT_TRUE(future.Get().bitmap.empty());
}

TEST_F(OmniboxEverywhereHandlerTest, OpenFileUploadDialogGatingAndReuse) {
  int dialog_opened_count = 0;
  ui::FakeSelectFileDialog::ScopedFactory dialog_factory;
  dialog_factory.SetOpenCallback(base::BindRepeating(
      [](int* count) { ++(*count); }, &dialog_opened_count));
  SetUpAimEligibilityService(/*is_fusebox_eligible=*/true);

  OmniboxEverywhereUI ui(&web_ui_);
  testing::NiceMock<MockOmniboxEverywherePage> mock_page;
  mojo::Remote<omnibox_everywhere::mojom::PageHandler> page_handler_remote;
  ui.CreatePageHandler(mock_page.BindAndGetRemote(),
                       page_handler_remote.BindNewPipeAndPassReceiver());

  // With Fusebox disabled, OpenFileUploadDialog returns early without
  // creating `file_selector_` and notifies the page that upload was cancelled.
  profile()->GetPrefs()->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereShowAiMode, false);
  EXPECT_CALL(mock_page, OnContextUploadCancelled()).Times(1);
  page_handler_remote->OpenFileUploadDialog(/*is_image=*/false);
  page_handler_remote.FlushForTesting();
  mock_page.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&mock_page);
  EXPECT_EQ(nullptr, ui.file_selector_for_testing());
  EXPECT_EQ(0, dialog_opened_count);

  // With Fusebox enabled, OpenFileUploadDialog creates `file_selector_` and
  // reuses it across image/file calls, cancelling cleanly on teardown.
  profile()->GetPrefs()->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereShowAiMode, true);
  base::RunLoop first_open_loop;
  dialog_factory.SetOpenCallback(base::BindRepeating(
      [](int* count, base::RunLoop* loop) {
        ++(*count);
        loop->Quit();
      },
      &dialog_opened_count, &first_open_loop));
  page_handler_remote->OpenFileUploadDialog(/*is_image=*/true);
  page_handler_remote.FlushForTesting();
  first_open_loop.Run();
  EXPECT_NE(nullptr, ui.file_selector_for_testing());
  EXPECT_EQ(1, dialog_opened_count);
  auto* first_selector = ui.file_selector_for_testing();

  base::RunLoop second_open_loop;
  dialog_factory.SetOpenCallback(base::BindRepeating(
      [](int* count, base::RunLoop* loop) {
        ++(*count);
        loop->Quit();
      },
      &dialog_opened_count, &second_open_loop));
  page_handler_remote->OpenFileUploadDialog(/*is_image=*/false);
  page_handler_remote.FlushForTesting();
  second_open_loop.Run();
  EXPECT_EQ(first_selector, ui.file_selector_for_testing());
  EXPECT_EQ(2, dialog_opened_count);

  EXPECT_CALL(mock_page, OnContextUploadCancelled()).Times(1);
  ui.file_selector_for_testing()->Cancel();
  mock_page.FlushForTesting();
}

TEST_F(OmniboxEverywhereHandlerTest, OnLensSearchClickedNotifiesService) {
  MockOmniboxEverywhereService* factory_service = nullptr;
  OmniboxEverywhereServiceFactory::GetInstance()->SetTestingFactoryAndUse(
      profile(),
      base::BindLambdaForTesting([&](content::BrowserContext* context)
                                     -> std::unique_ptr<KeyedService> {
        auto service = std::make_unique<MockOmniboxEverywhereService>(
            Profile::FromBrowserContext(context));
        factory_service = service.get();
        return service;
      }));
  ASSERT_TRUE(factory_service);

  OmniboxEverywhereUI ui(&web_ui_);
  testing::NiceMock<MockOmniboxEverywherePage> mock_page;
  mojo::Remote<omnibox_everywhere::mojom::PageHandler> page_handler_remote;
  ui.CreatePageHandler(mock_page.BindAndGetRemote(),
                       page_handler_remote.BindNewPipeAndPassReceiver());

  EXPECT_CALL(*factory_service, OnLensSearchClicked()).Times(1);
  page_handler_remote->OnLensSearchClicked();
  page_handler_remote.FlushForTesting();
}

}  // namespace
