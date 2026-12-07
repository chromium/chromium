// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/context_menu/ui_bundled/context_menu_configuration_provider.h"

#import "base/apple/foundation_util.h"
#import "base/ios/ios_util.h"
#import "base/json/json_reader.h"
#import "base/memory/raw_ptr.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "components/enterprise/connectors/core/common.h"
#import "components/enterprise/connectors/core/connectors_prefs.h"
#import "components/optimization_guide/core/hints/optimization_guide_decision.h"
#import "components/policy/core/common/policy_pref_names.h"
#import "components/prefs/testing_pref_service.h"
#import "components/search_engines/template_url.h"
#import "components/search_engines/template_url_data.h"
#import "components/search_engines/template_url_service.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#import "components/signin/public/identity_manager/identity_test_environment.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/context_menu/ui_bundled/context_menu_configuration_provider+Testing.h"
#import "ios/chrome/browser/enterprise/data_controls/model/data_controls_tab_helper.h"
#import "ios/chrome/browser/intelligence/bwg/model/fake_gemini_service.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service_factory.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_tab_helper.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/menu/public/menu_histograms.h"
#import "ios/chrome/browser/menu/ui_bundled/browser_action_factory.h"
#import "ios/chrome/browser/optimization_guide/model/optimization_guide_service.h"
#import "ios/chrome/browser/optimization_guide/model/optimization_guide_service_factory.h"
#import "ios/chrome/browser/photos/model/photos_service_factory.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_opener.h"
#import "ios/chrome/browser/shared/public/commands/activity_service_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/country_code_picker_commands.h"
#import "ios/chrome/browser/shared/public/commands/enhanced_calendar_commands.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/commands/mini_map_commands.h"
#import "ios/chrome/browser/shared/public/commands/save_to_photos_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/unit_conversion_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/identity_test_environment_browser_state_adaptor.h"
#import "ios/chrome/browser/web/model/image_fetch/image_fetch_java_script_feature.h"
#import "ios/chrome/browser/web/model/image_fetch/image_fetch_tab_helper.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/providers/intelligence/proto_wrappers/test_page_context_wrapper_api.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/ui/context_menu_params.h"
#import "ios/web/public/web_state_delegate.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/origin.h"

namespace ios::provider {
void SetMockFeatureModeDisabledByQuota(bool disabled);
void SetMockRefillDateForFeatureMode(NSDate* date);
}

namespace {

// Menu scenario to create a BrowserActionFactory.
const MenuScenarioHistogram kTestMenuScenario =
    kMenuScenarioHistogramHistoryEntry;

// Email for the primary account when signing-in.
const char kPrimaryAccountEmail[] = "peter.parker@gmail.com";

// Image source URL for the context menu params.
const char kImageUrl[] = "https://www.example.com/image.jpg";

// Link URL for the context menu params.
const char kLinkUrl[] = "https://www.example.com";

constexpr char kTestUrl[] = "https://allowed.com";
constexpr char kTestDisallowedUrl[] = "https://disallowed.com";
constexpr char16_t kTestSearchEngineName[] = u"TestSearch";

// The pref for Download Connectors Analysis.
constexpr char kDownloadConnectorsAnalysisPref[] = R"([
  {
    "service_provider": "google",
    "enable": [
      {"url_list": ["*"], "tags": ["dlp", "malware"]}
    ],
    "block_until_verdict": 1,
    "block_password_protected": true,
    "block_large_files": true
  }
])";

// Arbitrary timestamp used for mocking refill date.
constexpr NSTimeInterval kArbitraryTimestamp = 1777998600;

// Returns context menu params with `src_url` set to `image_url`.
web::ContextMenuParams GetContextMenuParamsWithImageUrl(const char* image_url) {
  web::ContextMenuParams params;
  params.src_url = GURL(image_url);
  params.frame_id = "fake_frame_id";
  params.frame_security_origin =
      url::Origin::Create(GURL("https://allowed.com/"));
  return params;
}

// Returns context menu params with `link_url` set to `kLinkUrl` and the given
// location.
web::ContextMenuParams GetContextMenuParamsWithLinkURL(const char* link_url,
                                                       CGPoint location) {
  web::ContextMenuParams params;
  params.link_url = GURL(kLinkUrl);
  params.location = location;
  return params;
}

// `FakeWebState` subclass that retains a `WebStateDelegate`.
class TestWebStateWithDelegate : public web::FakeWebState {
 public:
  web::WebStateDelegate* GetDelegate() override { return delegate_.get(); }

  void SetDelegate(web::WebStateDelegate* delegate) override {
    delegate_ = delegate;
  }

 private:
  raw_ptr<web::WebStateDelegate> delegate_ = nullptr;
};

// RAII helper that attaches a `WebStateDelegate` to a
// `TestWebStateWithDelegate` and clears it on scope exit if the `WebState` is
// still alive.
class ScopedTestWebStateDelegate {
 public:
  ScopedTestWebStateDelegate(TestWebStateWithDelegate* web_state,
                             web::WebStateDelegate* delegate)
      : web_state_(web_state->GetWeakPtr()) {
    web_state->SetDelegate(delegate);
  }

  ~ScopedTestWebStateDelegate() {
    if (web_state_) {
      web_state_->SetDelegate(nullptr);
    }
  }

 private:
  base::WeakPtr<web::WebState> web_state_;
};

// `WebStateDelegate` that defers `ShouldAllowCopy` callbacks until resolved.
class DeferredCopyWebStateDelegate : public web::WebStateDelegate {
 public:
  void ShouldAllowCopy(web::WebState* source,
                       base::OnceCallback<void(bool)> callback) override {
    pending_callback_ = std::move(callback);
  }

  bool has_pending_callback() const { return !pending_callback_.is_null(); }

  void ResolvePendingCallback(bool allowed) {
    std::move(pending_callback_).Run(allowed);
  }

 private:
  base::OnceCallback<void(bool)> pending_callback_;
};

// Recursively locates a `UIAction` with `title` inside `menu`.
UIAction* FindActionWithTitle(UIMenu* menu, NSString* title) {
  for (UIMenuElement* element in menu.children) {
    if (UIAction* action = base::apple::ObjCCast<UIAction>(element)) {
      if ([action.title isEqualToString:title]) {
        return action;
      }
    } else if (UIMenu* submenu = base::apple::ObjCCast<UIMenu>(element)) {
      UIAction* found = FindActionWithTitle(submenu, title);
      if (found) {
        return found;
      }
    }
  }
  return nil;
}

// Fake `ImageFetchTabHelper` that records `GetImageData` calls and optionally
// defers completion callbacks without executing JavaScript or network requests.
class FakeImageFetchTabHelper : public ImageFetchTabHelper {
 public:
  static FakeImageFetchTabHelper* CreateForWebState(web::WebState* web_state) {
    auto helper = std::make_unique<FakeImageFetchTabHelper>(web_state);
    FakeImageFetchTabHelper* helper_ptr = helper.get();
    web_state->SetUserData(UserDataKey(), std::move(helper));
    return helper_ptr;
  }

  explicit FakeImageFetchTabHelper(web::WebState* web_state)
      : ImageFetchTabHelper(web_state) {}
  FakeImageFetchTabHelper(const FakeImageFetchTabHelper&) = delete;
  FakeImageFetchTabHelper& operator=(const FakeImageFetchTabHelper&) = delete;
  ~FakeImageFetchTabHelper() override = default;

  void GetImageData(const GURL& url,
                    const web::Referrer& referrer,
                    const std::string& frame_id,
                    const url::Origin& frame_origin,
                    ImageDataCallback callback) override {
    ++get_image_data_call_count_;
    if (defer_callbacks_ && callback) {
      pending_callbacks_.push_back(callback);
    }
  }

  void set_defer_callbacks(bool defer_callbacks) {
    defer_callbacks_ = defer_callbacks;
  }
  int get_image_data_call_count() const { return get_image_data_call_count_; }
  size_t pending_callback_count() const { return pending_callbacks_.size(); }

  void ResolvePendingCallbacks(NSData* data) {
    std::vector<ImageDataCallback> callbacks = std::move(pending_callbacks_);
    pending_callbacks_.clear();
    for (ImageDataCallback callback : callbacks) {
      callback(data);
    }
  }

 private:
  bool defer_callbacks_ = false;
  int get_image_data_call_count_ = 0;
  std::vector<ImageDataCallback> pending_callbacks_;
};

// Configures `web_state` with HTML page context, `GeminiTabHelper`, and a
// `FakeImageFetchTabHelper` for testing image menu actions.
FakeImageFetchTabHelper* ConfigureWebStateForImageMenu(
    web::FakeWebState* web_state) {
  web_state->WasShown();
  web_state->SetContentIsHTML(true);
  web_state->SetContentsMimeType("text/html");
  web_state->SetCurrentURL(GURL(kTestUrl));
  auto page_frames_manager = std::make_unique<web::FakeWebFramesManager>();
  page_frames_manager->AddWebFrame(web::FakeWebFrame::CreateMainWebFrame());
  web_state->SetWebFramesManager(std::move(page_frames_manager));
  GeminiTabHelper::CreateForWebState(web_state);
  return FakeImageFetchTabHelper::CreateForWebState(web_state);
}

}  // namespace

// Unit tests for the ContextMenuConfigurationProvider.
class ContextMenuConfigurationProviderTest : public PlatformTest {
 protected:
  void SetUp() final {
    PlatformTest::SetUp();
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        IdentityManagerFactory::GetInstance(),
        base::BindOnce(&IdentityTestEnvironmentBrowserStateAdaptor::
                           BuildIdentityManagerForTests));
    builder.AddTestingFactory(
        OptimizationGuideServiceFactory::GetInstance(),
        OptimizationGuideServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(PhotosServiceFactory::GetInstance(),
                              PhotosServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        GeminiServiceFactory::GetInstance(),
        base::BindOnce(&std::make_unique<FakeGeminiService>));
    builder.AddTestingFactory(
        ios::TemplateURLServiceFactory::GetInstance(),
        ios::TemplateURLServiceFactory::GetDefaultFactory());
    profile_ = std::move(builder).Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());
    auto web_state = std::make_unique<TestWebStateWithDelegate>();
    web_state->SetBrowserState(profile_.get());
    data_controls::DataControlsTabHelper::CreateForWebState(web_state.get());
    browser_->GetWebStateList()->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::Automatic().Activate());

    base_view_controller_ = [[UIViewController alloc] init];
    configuration_provider_ = [[ContextMenuConfigurationProvider alloc]
           initWithBrowser:browser_.get()
        baseViewController:base_view_controller_];

    mock_scene_handler_ = OCMStrictProtocolMock(@protocol(SceneCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_scene_handler_
                     forProtocol:@protocol(SceneCommands)];
    mock_mini_map_commands_handler_ =
        OCMStrictProtocolMock(@protocol(MiniMapCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_mini_map_commands_handler_
                     forProtocol:@protocol(MiniMapCommands)];
    mock_unit_conversion_handler_ =
        OCMStrictProtocolMock(@protocol(UnitConversionCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_unit_conversion_handler_
                     forProtocol:@protocol(UnitConversionCommands)];
    mock_save_to_photos_commands_handler_ =
        OCMStrictProtocolMock(@protocol(SaveToPhotosCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_save_to_photos_commands_handler_
                     forProtocol:@protocol(SaveToPhotosCommands)];
    mock_activity_service_commands_handler_ =
        OCMStrictProtocolMock(@protocol(ActivityServiceCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_activity_service_commands_handler_
                     forProtocol:@protocol(ActivityServiceCommands)];
    mock_enhanced_calendar_handler_ =
        OCMStrictProtocolMock(@protocol(EnhancedCalendarCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_enhanced_calendar_handler_
                     forProtocol:@protocol(EnhancedCalendarCommands)];
    mock_gemini_handler_ = OCMStrictProtocolMock(@protocol(GeminiCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_gemini_handler_
                     forProtocol:@protocol(GeminiCommands)];
    mock_country_code_handler_ =
        OCMStrictProtocolMock(@protocol(CountryCodePickerCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_country_code_handler_
                     forProtocol:@protocol(CountryCodePickerCommands)];
  }

  void TearDown() final {
    ios::provider::test::SetProtectedUrlForTesting(false);
    ios::provider::SetMockFeatureModeDisabledByQuota(false);
    ios::provider::SetMockRefillDateForFeatureMode(nil);
    [configuration_provider_ stop];
    PlatformTest::TearDown();
  }

  // Signs in with a fake primary account and configures it with model execution
  // capabilities so that Gemini availability checks pass.
  void SignIn() {
    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(profile_.get());
    AccountInfo account = signin::MakePrimaryAccountAvailable(
        identity_manager, kPrimaryAccountEmail, signin::ConsentLevel::kSignin);
    AccountCapabilitiesTestMutator mutator(&account);
    mutator.set_can_use_model_execution_features(true);
    signin::UpdateAccountInfoForAccount(identity_manager, account);
  }

  // Returns a BrowserActionFactory.
  BrowserActionFactory* GetBrowserActionFactory() {
    return [[BrowserActionFactory alloc] initWithBrowser:browser_.get()
                                                scenario:kTestMenuScenario];
  }

  // The UIMenu returned by the action provider from the
  // ContextMenuConfigurationProvider.
  UIMenu* GetContextMenuForParams(const web::ContextMenuParams& params) {
    UIContextMenuActionProvider actionProvider = [configuration_provider_
        contextMenuActionProviderForWebState:browser_->GetWebStateList()
                                                 ->GetActiveWebState()
                                      params:params];
    return actionProvider(@[]);
  }

  // Steps that invalidate the originating `web::WebState` or the provider
  // before an image action is invoked.
  enum class TeardownStep {
    kCloseTab,
    kSwitchTab,
    kStopProvider,
  };

  // Image search and Gemini actions from the image context menu.
  struct ImageSearchActions {
    UIAction* search = nil;
    UIAction* gemini = nil;
  };

  // Returns the browser's active `TestWebStateWithDelegate`.
  TestWebStateWithDelegate* GetActiveTestWebState() {
    return static_cast<TestWebStateWithDelegate*>(
        browser_->GetWebStateList()->GetActiveWebState());
  }

  // Inserts and activates a new `TestWebStateWithDelegate` navigated to `url`.
  TestWebStateWithDelegate* InsertAndActivateNewWebState(const GURL& url) {
    auto web_state = std::make_unique<TestWebStateWithDelegate>();
    web_state->SetBrowserState(profile_.get());
    web_state->SetCurrentURL(url);
    data_controls::DataControlsTabHelper::CreateForWebState(web_state.get());
    TestWebStateWithDelegate* raw_web_state = web_state.get();
    browser_->GetWebStateList()->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::Automatic().Activate());
    return raw_web_state;
  }

  // Stubs the Gemini floaty hide call invoked by `BrowserActionFactory`
  // actions.
  void StubHideGeminiFloaty() {
    OCMStub([mock_gemini_handler_
        hideFloatyIfInvokedAnimated:YES
                         fromSource:gemini::FloatyUpdateSource::ContextMenu]);
  }

  // Configures a default search provider supporting reverse image search.
  void ConfigureSearchByImageProvider() {
    TemplateURLService* template_url_service =
        ios::TemplateURLServiceFactory::GetForProfile(profile_.get());
    template_url_service->Load();
    TemplateURLData data;
    data.SetShortName(kTestSearchEngineName);
    data.SetKeyword(u"testsearch");
    data.SetURL("https://www.google.com/search?q={searchTerms}");
    data.image_url = "https://www.google.com/searchbyimage/upload";
    TemplateURL* template_url =
        template_url_service->Add(std::make_unique<TemplateURL>(data));
    template_url_service->SetUserSelectedDefaultSearchProvider(template_url);
  }

  // Configures sign-in, search-by-image, non-protected URL state, Gemini
  // eligibility, and floaty stubbing for image search and Gemini tests.
  void PrepareEnvironmentForSearchAndGemini() {
    SignIn();
    ConfigureSearchByImageProvider();
    ios::provider::test::SetProtectedUrlForTesting(false);
    FakeGeminiService* fake_gemini_service = static_cast<FakeGeminiService*>(
        GeminiServiceFactory::GetForProfile(profile_.get()));
    fake_gemini_service->SetIsEligible(true);
    StubHideGeminiFloaty();
  }

  // Builds the image context menu for the active `web::WebState` and populates
  // the image search and Gemini actions into `actions`.
  void ExtractImageSearchActions(ImageSearchActions* actions) {
    UIMenu* menu =
        GetContextMenuForParams(GetContextMenuParamsWithImageUrl(kImageUrl));
    actions->search = FindActionWithTitle(
        menu, l10n_util::GetNSStringF(IDS_IOS_CONTEXT_MENU_SEARCHWEBFORIMAGE,
                                      kTestSearchEngineName));
    actions->gemini = FindActionWithTitle(
        menu,
        l10n_util::GetNSString(IDS_IOS_GEMINI_IMAGE_CONTEXT_MENU_ENTRY_POINT));
    ASSERT_NE(actions->search, nil);
    ASSERT_NE(actions->gemini, nil);
  }

  // Configures `web_state`, extracts the image search and Gemini actions,
  // performs `teardown_step`, and verifies invoking both actions is a safe
  // no-op.
  void RunImageSearchTeardownNoOpCase(TestWebStateWithDelegate* web_state,
                                      TeardownStep teardown_step) {
    FakeImageFetchTabHelper* image_fetch_helper =
        ConfigureWebStateForImageMenu(web_state);
    ImageSearchActions actions;
    ASSERT_NO_FATAL_FAILURE(ExtractImageSearchActions(&actions));

    switch (teardown_step) {
      case TeardownStep::kCloseTab: {
        const int index =
            browser_->GetWebStateList()->GetIndexOfWebState(web_state);
        ASSERT_NE(WebStateList::kInvalidIndex, index);
        browser_->GetWebStateList()->CloseWebStateAt(
            index, WebStateList::ClosingReason::kDefault);
        image_fetch_helper = nullptr;
        break;
      }
      case TeardownStep::kSwitchTab:
        InsertAndActivateNewWebState(GURL(kTestUrl));
        break;
      case TeardownStep::kStopProvider:
        [configuration_provider_ stop];
        break;
    }

    [actions.search performWithSender:nil target:nil];
    [actions.gemini performWithSender:nil target:nil];
    if (image_fetch_helper) {
      EXPECT_EQ(0, image_fetch_helper->get_image_data_call_count());
    }
  }

  // Starts deferred image search and Gemini fetches on `web_state`, either
  // stops the provider or switches tabs, and resolves the fetches to verify
  // their completions are ignored.
  void RunAsyncImageFetchIgnoredCase(TestWebStateWithDelegate* web_state,
                                     TeardownStep teardown_step) {
    FakeImageFetchTabHelper* image_fetch_helper =
        ConfigureWebStateForImageMenu(web_state);
    image_fetch_helper->set_defer_callbacks(true);
    ImageSearchActions actions;
    ASSERT_NO_FATAL_FAILURE(ExtractImageSearchActions(&actions));

    [actions.search performWithSender:nil target:nil];
    [actions.gemini performWithSender:nil target:nil];
    ASSERT_EQ(2u, image_fetch_helper->pending_callback_count());

    if (teardown_step == TeardownStep::kStopProvider) {
      [configuration_provider_ stop];
    } else {
      InsertAndActivateNewWebState(GURL(kTestUrl));
    }

    // Resolving the stale fetches must be a safe no-op. The transcoding step is
    // asynchronous (WKWebView), so this only covers the post-fetch guard
    // returning early, not the post-transcoding guard.
    image_fetch_helper->ResolvePendingCallbacks([NSData dataWithBytes:"img"
                                                               length:3]);
  }

  // Returns the browser's active web state.
  web::FakeWebState* GetActiveWebState() {
    return static_cast<web::FakeWebState*>(
        browser_->GetWebStateList()->GetActiveWebState());
  }

  // Returns the FILE_DOWNLOADED analysis Connector.
  enterprise_connectors::AnalysisConnector connector() {
    return enterprise_connectors::AnalysisConnector::FILE_DOWNLOADED;
  }

  // Set the pref to block all download.
  void SetDownloadConnectorsPref(PrefService* pref_service, const char* pref) {
    pref_service->Set(
        enterprise_connectors::AnalysisConnectorPref(connector()),
        *base::JSONReader::Read(pref, base::JSON_PARSE_CHROMIUM_EXTENSIONS));
    pref_service->SetInteger(
        enterprise_connectors::AnalysisConnectorScopePref(connector()),
        policy::POLICY_SCOPE_MACHINE);
  }

  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  UIViewController* base_view_controller_;
  ContextMenuConfigurationProvider* configuration_provider_;

  id mock_mini_map_commands_handler_;
  id mock_unit_conversion_handler_;
  id mock_save_to_photos_commands_handler_;
  id mock_activity_service_commands_handler_;
  id mock_scene_handler_;
  id mock_enhanced_calendar_handler_;
  id mock_gemini_handler_;
  id mock_country_code_handler_;
};

// TODO(crbug.com/484919846): Remove this test once the "Save to Photos for
// signed-out users" experiment is fully launched.
// Test that the "Save Image in Google Photos" action is added to the context
// menu if enough conditions are met when signed-in.
TEST_F(ContextMenuConfigurationProviderTest,
       HasSaveImageToPhotosMenuElementWhenSignedIn) {
  SignIn();

  // Get menu with params containing image source URL.
  web::ContextMenuParams paramsWithImage =
      GetContextMenuParamsWithImageUrl(kImageUrl);
  UIMenu* menu = GetContextMenuForParams(paramsWithImage);

  // Test that there is a UImenu within the image context menu.
  NSUInteger indexOfFoundSubMenu =
      [menu.children indexOfObjectPassingTest:^BOOL(UIMenuElement* menuElement,
                                                    NSUInteger, BOOL*) {
        return [menuElement isKindOfClass:[UIMenu class]];
      }];
  ASSERT_TRUE(indexOfFoundSubMenu != NSNotFound);

  UIMenu* subMenu = (UIMenu*)menu.children[indexOfFoundSubMenu];
  BrowserActionFactory* actionFactory = GetBrowserActionFactory();
  UIMenuElement* expectedMenuElement =
      [actionFactory actionToSaveToPhotosWithImageURL:GURL(kImageUrl)
                                             referrer:web::Referrer()
                                             webState:GetActiveWebState()
                                               params:paramsWithImage
                                                block:nil];

  // Test that there is an element with the expected title in the submenu.
  NSUInteger indexOfFoundMenuElement =
      [subMenu.children indexOfObjectPassingTest:^BOOL(
                            UIMenuElement* menuElement, NSUInteger, BOOL*) {
        return [menuElement.title isEqualToString:expectedMenuElement.title];
      }];
  ASSERT_TRUE(indexOfFoundMenuElement != NSNotFound);

  UIMenuElement* foundMenuElement = subMenu.children[indexOfFoundMenuElement];
  // Test that the element has the expected subtitle.
  EXPECT_EQ(foundMenuElement.subtitle, expectedMenuElement.subtitle);
  // Test that the element has the expected image.
  EXPECT_TRUE([foundMenuElement.image isEqual:expectedMenuElement.image]);
  // Test that the element is not disabled.
  EXPECT_NE(base::apple::ObjCCast<UIAction>(foundMenuElement).attributes,
            UIMenuElementAttributesDisabled);
}

// TODO(crbug.com/484919846): Rename test to HasSaveImageToPhotosMenuElement
// once the "Save to Photos for signed-out users" experiment is fully launched.

// Test that the "Save Image in Google Photos" action is added to the context
// menu if enough conditions are met when signed-out.
TEST_F(ContextMenuConfigurationProviderTest,
       HasSaveImageToPhotosMenuElementWhenSignedOut) {
  // Enables the flag to show the "Save Image in Photos" action when signed-out.
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kIOSSaveToPhotosSignedOut);

  // Get menu with params containing image source URL.
  web::ContextMenuParams paramsWithImage =
      GetContextMenuParamsWithImageUrl(kImageUrl);
  UIMenu* menu = GetContextMenuForParams(paramsWithImage);

  // Test that there is a UImenu within the image context menu.
  NSUInteger indexOfFoundSubMenu =
      [menu.children indexOfObjectPassingTest:^BOOL(UIMenuElement* menuElement,
                                                    NSUInteger, BOOL*) {
        return [menuElement isKindOfClass:[UIMenu class]];
      }];
  ASSERT_TRUE(indexOfFoundSubMenu != NSNotFound);

  UIMenu* subMenu = (UIMenu*)menu.children[indexOfFoundSubMenu];
  BrowserActionFactory* actionFactory = GetBrowserActionFactory();
  UIMenuElement* expectedMenuElement =
      [actionFactory actionToSaveToPhotosWithImageURL:GURL(kImageUrl)
                                             referrer:web::Referrer()
                                             webState:GetActiveWebState()
                                               params:paramsWithImage
                                                block:nil];

  // Test that there is an element with the expected title in the submenu.
  NSUInteger indexOfFoundMenuElement =
      [subMenu.children indexOfObjectPassingTest:^BOOL(
                            UIMenuElement* menuElement, NSUInteger, BOOL*) {
        return [menuElement.title isEqualToString:expectedMenuElement.title];
      }];
  ASSERT_TRUE(indexOfFoundMenuElement != NSNotFound);

  UIMenuElement* foundMenuElement = subMenu.children[indexOfFoundMenuElement];
  // Test that the element has the expected subtitle.
  EXPECT_EQ(foundMenuElement.subtitle, expectedMenuElement.subtitle);
  // Test that the element has the expected image.
  EXPECT_TRUE([foundMenuElement.image isEqual:expectedMenuElement.image]);
  // Test that the element is not disabled.
  EXPECT_NE(base::apple::ObjCCast<UIAction>(foundMenuElement).attributes,
            UIMenuElementAttributesDisabled);
}

// Test that the "Share" action is added to the context
// menu if enough conditions are met.
TEST_F(ContextMenuConfigurationProviderTest, HasShareInWebContextMenuElement) {
  // Get menu with params containing url.
  web::ContextMenuParams params_with_link =
      GetContextMenuParamsWithLinkURL(kLinkUrl, CGPointMake(0, 0));

  UIMenu* menu = GetContextMenuForParams(params_with_link);

  BrowserActionFactory* action_factory = GetBrowserActionFactory();
  UIMenuElement* expected_menu_element =
      [action_factory actionToShareWithBlock:nil];

  ASSERT_NE(expected_menu_element, nil);

  // Test that there is a UIMenu with the expected title in the menu.
  NSUInteger index_of_found_menu_element =
      [menu.children indexOfObjectPassingTest:^BOOL(UIMenuElement* menu_element,
                                                    NSUInteger, BOOL*) {
        return [menu_element.title isEqualToString:expected_menu_element.title];
      }];

  ASSERT_TRUE(index_of_found_menu_element != NSNotFound);

  UIMenuElement* found_menu_element =
      menu.children[index_of_found_menu_element];

  // Test that the element has the expected subtitle.
  EXPECT_NSEQ(found_menu_element.subtitle, expected_menu_element.subtitle);
  // Test that the element has the expected image.
  EXPECT_NSEQ(found_menu_element.image, expected_menu_element.image);
}

TEST_F(ContextMenuConfigurationProviderTest, EntityDetectionAllowedURL) {
  base::HistogramTester histogram_tester;
  web::ContextMenuParams params;

  OptimizationGuideService* optimization_guide_service =
      OptimizationGuideServiceFactory::GetForProfile(profile_.get());
  optimization_guide::proto::Any any_metadata;
  optimization_guide::OptimizationMetadata metadata;
  metadata.set_any_metadata(any_metadata);
  optimization_guide_service->AddHintForTesting(
      GURL(kTestUrl),
      optimization_guide::proto::TEXT_CLASSIFIER_ENTITY_DETECTION, metadata);

  SignIn();
  GetActiveWebState()->SetCurrentURL(GURL(kTestUrl));

  [configuration_provider_
      contextMenuActionProviderForWebState:GetActiveWebState()
                                    params:params];
  histogram_tester.ExpectUniqueSample(
      "IOS.Mobile.ContextMenu.EntitySelectionAllowed", true, 1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ApplyDecision.TextClassifierEntityDetection",
      optimization_guide::OptimizationTypeDecision::kAllowedByHint, 1);
}

TEST_F(ContextMenuConfigurationProviderTest, NoEntityDetectionOnDisallowedURL) {
  base::HistogramTester histogram_tester;
  web::ContextMenuParams params;

  SignIn();
  GetActiveWebState()->SetCurrentURL(GURL(kTestDisallowedUrl));

  [configuration_provider_
      contextMenuActionProviderForWebState:GetActiveWebState()
                                    params:params];
  histogram_tester.ExpectTotalCount(
      "IOS.Mobile.ContextMenu.EntitySelectionAllowed", 0);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ApplyDecision.TextClassifierEntityDetection",
      optimization_guide::OptimizationTypeDecision::kRequestedUnregisteredType,
      1);
}

// Test that "Save in Photos" action is disabled and has a download restriction
// subtitle.
TEST_F(ContextMenuConfigurationProviderTest,
       HasSaveImageWithDownloadRestrictionMenuElement) {
  PrefService* pref_service = profile_->GetPrefs();
  pref_service->SetInteger(
      policy::policy_prefs::kDownloadRestrictions,
      static_cast<int>(policy::DownloadRestriction::ALL_FILES));

  // Get menu with params containing image source URL.
  web::ContextMenuParams paramsWithImage =
      GetContextMenuParamsWithImageUrl(kImageUrl);
  UIMenu* menu = GetContextMenuForParams(paramsWithImage);

  BrowserActionFactory* actionFactory = GetBrowserActionFactory();
  UIMenuElement* expectedMenuElement =
      [actionFactory actionSaveImageWithBlock:nil];

  // Test that there is an element with the expected title in the menu.
  NSUInteger indexOfFoundMenuElement =
      [menu.children indexOfObjectPassingTest:^BOOL(UIMenuElement* menuElement,
                                                    NSUInteger, BOOL*) {
        return [menuElement.title isEqualToString:expectedMenuElement.title];
      }];
  ASSERT_TRUE(indexOfFoundMenuElement != NSNotFound);
  UIMenuElement* foundMenuElement = menu.children[indexOfFoundMenuElement];

  // Test that the element has the expected subtitle.
  EXPECT_TRUE([foundMenuElement.subtitle
      isEqualToString:l10n_util::GetNSString(
                          IDS_POLICY_ACTION_BLOCKED_BY_ORGANIZATION)]);

  // Test that the element is disabled.
  EXPECT_EQ(base::apple::ObjCCast<UIAction>(foundMenuElement).attributes,
            UIMenuElementAttributesDisabled);
}

// TODO(crbug.com/484919846): Remove this test as the test below will cover this
// case once the "Save to Photos for signed-out users" experiment is fully
// launched.
//
// Test that "Save in Photos" action is disabled and has a download blocked
// subtitle if download protection connector is enabled.
TEST_F(ContextMenuConfigurationProviderTest,
       SaveImageBlockedWhenEnableFileDOwnloadConnector) {

  PrefService* pref_service = profile_->GetPrefs();
  SetDownloadConnectorsPref(pref_service, kDownloadConnectorsAnalysisPref);

  // Get menu with params containing image source URL.
  web::ContextMenuParams paramsWithImage =
      GetContextMenuParamsWithImageUrl(kImageUrl);
  UIMenu* menu = GetContextMenuForParams(paramsWithImage);

  BrowserActionFactory* actionFactory = GetBrowserActionFactory();
  UIMenuElement* expectedMenuElement =
      [actionFactory actionSaveImageWithBlock:nil];

  // Test that there is an element with the expected title in the menu.
  NSUInteger indexOfFoundMenuElement =
      [menu.children indexOfObjectPassingTest:^BOOL(UIMenuElement* menuElement,
                                                    NSUInteger, BOOL*) {
        return [menuElement.title isEqualToString:expectedMenuElement.title];
      }];
  ASSERT_TRUE(indexOfFoundMenuElement != NSNotFound);
  UIMenuElement* foundMenuElement = menu.children[indexOfFoundMenuElement];

  // Test that the element has the expected subtitle.
  EXPECT_TRUE([foundMenuElement.subtitle
      isEqualToString:l10n_util::GetNSString(
                          IDS_POLICY_ACTION_BLOCKED_BY_ORGANIZATION)]);

  // Test that the element is disabled.
  EXPECT_EQ(base::apple::ObjCCast<UIAction>(foundMenuElement).attributes,
            UIMenuElementAttributesDisabled);
}

// Tests that all options to save image to different locations are blocked and
// has a download blocked subtitle if download protection connector is enabled.
TEST_F(ContextMenuConfigurationProviderTest,
       AllOptionsToSaveImageBlockedWhenEnableFileDownloadConnector) {

  PrefService* pref_service = profile_->GetPrefs();
  SetDownloadConnectorsPref(pref_service, kDownloadConnectorsAnalysisPref);

  SignIn();

  // Get menu with params containing image source URL.
  web::ContextMenuParams paramsWithImage =
      GetContextMenuParamsWithImageUrl(kImageUrl);
  UIMenu* menu = GetContextMenuForParams(paramsWithImage);

  // Test that there is a UImenu within the image context menu.
  NSUInteger indexOfFoundSubMenu =
      [menu.children indexOfObjectPassingTest:^BOOL(UIMenuElement* menuElement,
                                                    NSUInteger, BOOL*) {
        return [menuElement isKindOfClass:[UIMenu class]];
      }];
  ASSERT_TRUE(indexOfFoundSubMenu != NSNotFound);

  UIMenu* subMenu = (UIMenu*)menu.children[indexOfFoundSubMenu];
  BrowserActionFactory* actionFactory = GetBrowserActionFactory();
  UIMenuElement* expectedMenuElementNativeSave =
      [actionFactory actionSaveImageWithBlock:nil];
  UIMenuElement* expectedMenuElementPhotosSave =
      [actionFactory actionToSaveToPhotosWithImageURL:GURL(kImageUrl)
                                             referrer:web::Referrer()
                                             webState:GetActiveWebState()
                                               params:paramsWithImage
                                                block:nil];

  // Test that there is an element with the expected title in the submenu for
  // saving the image to native photo album.
  NSUInteger indexOfFoundMenuElementNativeSave =
      [subMenu.children indexOfObjectPassingTest:^BOOL(
                            UIMenuElement* menuElement, NSUInteger, BOOL*) {
        return [menuElement.title
            isEqualToString:expectedMenuElementNativeSave.title];
      }];
  ASSERT_TRUE(indexOfFoundMenuElementNativeSave != NSNotFound);

  UIMenuElement* foundMenuElementNativeSave =
      subMenu.children[indexOfFoundMenuElementNativeSave];
  // Test that the element has the expected subtitle.
  EXPECT_TRUE([foundMenuElementNativeSave.subtitle
      isEqualToString:l10n_util::GetNSString(
                          IDS_POLICY_ACTION_BLOCKED_BY_ORGANIZATION)]);

  // Test that the native save element is disabled.
  EXPECT_EQ(
      base::apple::ObjCCast<UIAction>(foundMenuElementNativeSave).attributes,
      UIMenuElementAttributesDisabled);

  // Test that there is an element with the expected title in the submenu for
  // saving the image to Google Photos.
  NSUInteger indexOfFoundMenuElementPhotosSave =
      [subMenu.children indexOfObjectPassingTest:^BOOL(
                            UIMenuElement* menuElement, NSUInteger, BOOL*) {
        return [menuElement.title
            isEqualToString:expectedMenuElementPhotosSave.title];
      }];
  ASSERT_TRUE(indexOfFoundMenuElementPhotosSave != NSNotFound);

  UIMenuElement* foundMenuElementPhotosSave =
      subMenu.children[indexOfFoundMenuElementPhotosSave];
  // Test that the element has the expected subtitle.
  EXPECT_TRUE([foundMenuElementPhotosSave.subtitle
      isEqualToString:l10n_util::GetNSString(
                          IDS_POLICY_ACTION_BLOCKED_BY_ORGANIZATION)]);

  // Test that the element is disabled.
  EXPECT_EQ(
      base::apple::ObjCCast<UIAction>(foundMenuElementPhotosSave).attributes,
      UIMenuElementAttributesDisabled);
}

// Tests that the "Edit Image with Gemini" action is not added to the context
// menu if the page URL is protected.
TEST_F(ContextMenuConfigurationProviderTest, GeminiImageRemix_ProtectedURL) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({kPageActionMenu}, {});

  SignIn();

  // Configure WebState to allow page context extraction.
  web::FakeWebState* web_state = GetActiveWebState();
  web_state->WasShown();
  web_state->SetContentIsHTML(true);
  web_state->SetContentsMimeType("text/html");

  // Configure WebFramesManager and bind GeminiTabHelper to the WebState to
  // satisfy Gemini availability checks for the active WebState.
  auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
  auto main_frame = web::FakeWebFrame::CreateMainWebFrame();
  frames_manager->AddWebFrame(std::move(main_frame));
  web_state->SetWebFramesManager(std::move(frames_manager));

  GeminiTabHelper::CreateForWebState(web_state);

  // Configure the mock Gemini service to mark the profile as eligible.
  FakeGeminiService* fake_gemini_service = static_cast<FakeGeminiService*>(
      GeminiServiceFactory::GetForProfile(profile_.get()));
  fake_gemini_service->SetIsEligible(true);

  NSString* expected_title =
      l10n_util::GetNSString(IDS_IOS_GEMINI_IMAGE_CONTEXT_MENU_ENTRY_POINT);
  web_state->SetCurrentURL(GURL("https://example.com"));

  // Verify that the action is added to the context menu on an unprotected URL.
  ios::provider::test::SetProtectedUrlForTesting(false);
  web::ContextMenuParams params = GetContextMenuParamsWithImageUrl(kImageUrl);
  UIMenu* menu = GetContextMenuForParams(params);

  NSUInteger indexOfGeminiAction =
      [menu.children indexOfObjectPassingTest:^BOOL(UIMenuElement* menuElement,
                                                    NSUInteger, BOOL*) {
        return [menuElement.title isEqualToString:expected_title];
      }];
  EXPECT_NE(indexOfGeminiAction, (NSUInteger)NSNotFound);

  // Verify that the action is not added to the context menu on a protected URL.
  ios::provider::test::SetProtectedUrlForTesting(true);
  UIMenu* protected_menu = GetContextMenuForParams(params);

  NSUInteger indexOfProtectedGeminiAction = [protected_menu.children
      indexOfObjectPassingTest:^BOOL(UIMenuElement* menuElement, NSUInteger,
                                     BOOL*) {
        return [menuElement.title isEqualToString:expected_title];
      }];
  EXPECT_EQ(indexOfProtectedGeminiAction, (NSUInteger)NSNotFound);
}

// Tests that the "Edit Image with Gemini" action is disabled with a limit reset
// subtitle when quota is exhausted.
TEST_F(ContextMenuConfigurationProviderTest,
       GeminiImageRemixActionDisabledWhenQuotaExhausted) {
  // Enable feature flags.
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({kPageActionMenu, kGeminiAureus}, {});

  SignIn();

  // Configure WebState to allow page context extraction.
  web::FakeWebState* web_state = GetActiveWebState();
  web_state->WasShown();
  web_state->SetContentIsHTML(true);
  web_state->SetContentsMimeType("text/html");

  // Configure WebFramesManager and bind GeminiTabHelper to the WebState to
  // satisfy Gemini availability checks for the active WebState.
  auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
  auto main_frame = web::FakeWebFrame::CreateMainWebFrame();
  frames_manager->AddWebFrame(std::move(main_frame));
  web_state->SetWebFramesManager(std::move(frames_manager));

  GeminiTabHelper::CreateForWebState(web_state);

  // Configure the mock Gemini service to mark the profile as eligible.
  FakeGeminiService* fake_gemini_service = static_cast<FakeGeminiService*>(
      GeminiServiceFactory::GetForProfile(profile_.get()));
  fake_gemini_service->SetIsEligible(true);

  NSString* expected_title =
      l10n_util::GetNSString(IDS_IOS_GEMINI_IMAGE_CONTEXT_MENU_ENTRY_POINT);
  web_state->SetCurrentURL(GURL("https://example.com"));

  ios::provider::test::SetProtectedUrlForTesting(false);
  ios::provider::SetMockFeatureModeDisabledByQuota(true);

  NSDate* mock_date =
      [NSDate dateWithTimeIntervalSince1970:kArbitraryTimestamp];
  ios::provider::SetMockRefillDateForFeatureMode(mock_date);

  web::ContextMenuParams params = GetContextMenuParamsWithImageUrl(kImageUrl);
  UIMenu* menu = GetContextMenuForParams(params);

  NSUInteger indexOfGeminiAction =
      [menu.children indexOfObjectPassingTest:^BOOL(UIMenuElement* menuElement,
                                                    NSUInteger, BOOL*) {
        return [menuElement.title isEqualToString:expected_title];
      }];
  ASSERT_NE(indexOfGeminiAction, (NSUInteger)NSNotFound);
  UIAction* action = static_cast<UIAction*>(menu.children[indexOfGeminiAction]);
  // Verify that the action is disabled and displays the limit reset subtitle.
  EXPECT_TRUE(action.attributes & UIMenuElementAttributesDisabled);
  EXPECT_NE(action.subtitle, nil);
  NSString* expected_prefix = l10n_util::GetNSStringF(
      IDS_IOS_GEMINI_IMAGE_REMIX_LIMIT_RESET_SUBTITLE, std::u16string());
  EXPECT_TRUE([action.subtitle hasPrefix:expected_prefix]);
}

// Tests that an image preview provider is created when given valid image params
// with a custom referrer policy, and returning a non-nil view controller.
TEST_F(ContextMenuConfigurationProviderTest, ImagePreviewProvider_ValidUrl) {
  web::FakeWebState* web_state = GetActiveWebState();
  auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
  auto main_frame = web::FakeWebFrame::CreateMainWebFrame();
  frames_manager->AddWebFrame(std::move(main_frame));
  web_state->SetWebFramesManager(
      ImageFetchJavaScriptFeature::GetInstance()->GetSupportedContentWorld(),
      std::move(frames_manager));
  ImageFetchTabHelper::CreateForWebState(web_state);

  web::ContextMenuParams params = GetContextMenuParamsWithImageUrl(kImageUrl);
  params.referrer_policy = web::ReferrerPolicyNever;

  UIContextMenuContentPreviewProvider preview_provider =
      [configuration_provider_
          contextMenuContentPreviewProviderForWebState:web_state
                                                params:params];
  ASSERT_TRUE(preview_provider != nil);

  UIViewController* preview_vc = preview_provider();
  EXPECT_NSNE(nil, preview_vc);
}

// Tests that no preview provider is created for a context menu on a URL.
TEST_F(ContextMenuConfigurationProviderTest, ImagePreviewProvider_LinkUrl) {
  web::FakeWebState* web_state = GetActiveWebState();
  ImageFetchTabHelper::CreateForWebState(web_state);

  web::ContextMenuParams params =
      GetContextMenuParamsWithLinkURL(kLinkUrl, CGPointZero);

  UIContextMenuContentPreviewProvider preview_provider =
      [configuration_provider_
          contextMenuContentPreviewProviderForWebState:web_state
                                                params:params];
  EXPECT_EQ(nil, preview_provider);
}

// Tests that "Search Web for Image" and "Edit Image with Gemini" safely no-op
// after `web::WebState` destruction, tab switch, or provider `-stop`.
TEST_F(ContextMenuConfigurationProviderTest,
       SearchAndGeminiAreSafeNoOpsAfterTeardown) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({kPageActionMenu}, {});
  PrepareEnvironmentForSearchAndGemini();

  // Case A: Invoke actions after the originating `web::WebState` is closed.
  ASSERT_NO_FATAL_FAILURE(RunImageSearchTeardownNoOpCase(
      GetActiveTestWebState(), TeardownStep::kCloseTab));

  // Case B: Invoke actions after switching away to another tab.
  ASSERT_NO_FATAL_FAILURE(RunImageSearchTeardownNoOpCase(
      InsertAndActivateNewWebState(GURL(kTestUrl)), TeardownStep::kSwitchTab));

  // Case C: Invoke actions after `[configuration_provider_ stop]`.
  ASSERT_NO_FATAL_FAILURE(RunImageSearchTeardownNoOpCase(
      InsertAndActivateNewWebState(GURL(kTestUrl)),
      TeardownStep::kStopProvider));
}

// Tests that in-flight `GetImageData` completions for "Search Web for Image"
// and "Edit Image with Gemini" are ignored after a tab switch or `-stop`.
TEST_F(ContextMenuConfigurationProviderTest,
       SearchAndGeminiAsyncCompletionIgnoredAfterTabSwitchOrStop) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({kPageActionMenu}, {});
  PrepareEnvironmentForSearchAndGemini();

  // Case A: Switch tabs while `GetImageData` requests are in flight.
  ASSERT_NO_FATAL_FAILURE(RunAsyncImageFetchIgnoredCase(
      GetActiveTestWebState(), TeardownStep::kSwitchTab));

  // Case B: Call `-stop` while `GetImageData` requests are in flight.
  ASSERT_NO_FATAL_FAILURE(RunAsyncImageFetchIgnoredCase(
      InsertAndActivateNewWebState(GURL(kTestUrl)),
      TeardownStep::kStopProvider));
}

// Tests that "Copy Image" fetches the image from the tab the menu was opened
// on when the policy check resolves after a tab switch, and does nothing if
// that tab was closed.
TEST_F(ContextMenuConfigurationProviderTest,
       CopyImageUsesOriginatingWebStateAfterPolicyCheck) {
  StubHideGeminiFloaty();
  TestWebStateWithDelegate* web_state = GetActiveTestWebState();
  web_state->SetCurrentURL(GURL(kTestUrl));
  FakeImageFetchTabHelper* image_fetch_helper =
      FakeImageFetchTabHelper::CreateForWebState(web_state);
  DeferredCopyWebStateDelegate copy_delegate;
  ScopedTestWebStateDelegate scoped_delegate(web_state, &copy_delegate);
  NSString* copy_image_title =
      l10n_util::GetNSString(IDS_IOS_CONTENT_CONTEXT_COPYIMAGE);

  // Tab switch while the policy check is pending: the copy still targets the
  // originating tab.
  UIAction* copy_image = FindActionWithTitle(
      GetContextMenuForParams(GetContextMenuParamsWithImageUrl(kImageUrl)),
      copy_image_title);
  ASSERT_NE(copy_image, nil);
  [copy_image performWithSender:nil target:nil];
  ASSERT_TRUE(copy_delegate.has_pending_callback());

  TestWebStateWithDelegate* other_web_state =
      InsertAndActivateNewWebState(GURL(kTestUrl));
  FakeImageFetchTabHelper* other_image_fetch_helper =
      FakeImageFetchTabHelper::CreateForWebState(other_web_state);
  copy_delegate.ResolvePendingCallback(true);
  EXPECT_EQ(1, image_fetch_helper->get_image_data_call_count());
  EXPECT_EQ(0, other_image_fetch_helper->get_image_data_call_count());

  // Originating tab closed while the policy check is pending: nothing is
  // fetched.
  const int index = browser_->GetWebStateList()->GetIndexOfWebState(web_state);
  ASSERT_NE(WebStateList::kInvalidIndex, index);
  browser_->GetWebStateList()->ActivateWebStateAt(index);
  copy_image = FindActionWithTitle(
      GetContextMenuForParams(GetContextMenuParamsWithImageUrl(kImageUrl)),
      copy_image_title);
  ASSERT_NE(copy_image, nil);
  [copy_image performWithSender:nil target:nil];
  ASSERT_TRUE(copy_delegate.has_pending_callback());

  browser_->GetWebStateList()->CloseWebStateAt(
      index, WebStateList::ClosingReason::kDefault);
  copy_delegate.ResolvePendingCallback(true);
  EXPECT_EQ(0, other_image_fetch_helper->get_image_data_call_count());
}

// Tests that `URLToLoad` ignores the `chrome:` browser crash URL for link
// previews while still populating normal web link URLs.
TEST_F(ContextMenuConfigurationProviderTest,
       URLToLoadIgnoresChromeBrowserCrashURL) {
  web::ContextMenuParams crash_params;
  crash_params.link_url = GURL("chrome://inducebrowsercrashforrealz/");
  GetContextMenuForParams(crash_params);
  EXPECT_EQ(GURL(), [configuration_provider_ URLToLoad]);

  web::ContextMenuParams web_params;
  web_params.link_url = GURL(kLinkUrl);
  GetContextMenuForParams(web_params);
  EXPECT_EQ(GURL(kLinkUrl), [configuration_provider_ URLToLoad]);
}

// Tests that the "Open Image" action is omitted for the `chrome:` browser
// crash URL while still present for normal image URLs.
TEST_F(ContextMenuConfigurationProviderTest,
       OpenImageOmittedForChromeBrowserCrashURL) {
  NSString* open_image_title =
      l10n_util::GetNSString(IDS_IOS_CONTENT_CONTEXT_OPENIMAGE);

  UIMenu* crash_menu = GetContextMenuForParams(
      GetContextMenuParamsWithImageUrl("chrome://inducebrowsercrashforrealz/"));
  EXPECT_EQ(nil, FindActionWithTitle(crash_menu, open_image_title));

  UIMenu* image_menu =
      GetContextMenuForParams(GetContextMenuParamsWithImageUrl(kImageUrl));
  EXPECT_NE(nil, FindActionWithTitle(image_menu, open_image_title));
}

// Tests that `URLToLoad` is only populated for valid link URLs with web
// schemes (`http:`, `https:`, `data:`).
TEST_F(ContextMenuConfigurationProviderTest, LinkURLToLoadRequiresWebScheme) {
  web::WebState* web_state = GetActiveWebState();

  const GURL allowed_urls[] = {
      GURL("http://example.com/"),
      GURL("https://example.com/"),
      GURL("data:text/plain,hello"),
  };
  for (const GURL& url : allowed_urls) {
    web::ContextMenuParams params;
    params.location = CGPointZero;
    params.link_url = url;
    [configuration_provider_
        contextMenuForWebState:web_state
                        params:params
                      scenario:kMenuScenarioHistogramContextMenuLink];
    EXPECT_EQ(url, configuration_provider_.URLToLoad) << url.spec();
  }

  const GURL disallowed_urls[] = {
      GURL("view-source:javascript:alert(1)"), GURL("javascript:alert(1)"),
      GURL("blob:https://example.com/1234"),   GURL("chrome://settings/"),
      GURL("mailto:someone@example.com"),      GURL("tel:+15555550100"),
  };
  for (const GURL& url : disallowed_urls) {
    web::ContextMenuParams params;
    params.location = CGPointZero;
    params.link_url = url;
    [configuration_provider_
        contextMenuForWebState:web_state
                        params:params
                      scenario:kMenuScenarioHistogramContextMenuLink];
    EXPECT_FALSE(configuration_provider_.URLToLoad.is_valid()) << url.spec();
  }
}

// Tests that image-opening context menu actions are only offered for image URLs
// with web schemes (`http:`, `https:`, `data:`) or the `blob:` scheme.
TEST_F(ContextMenuConfigurationProviderTest,
       ImageOpeningActionsRequireWebOrBlobScheme) {
  web::WebState* web_state = GetActiveWebState();
  NSString* open_image_title =
      l10n_util::GetNSString(IDS_IOS_CONTENT_CONTEXT_OPENIMAGE);
  NSString* open_image_in_new_tab_title =
      l10n_util::GetNSString(IDS_IOS_CONTENT_CONTEXT_OPENIMAGENEWTAB);

  const char* allowed_urls[] = {
      "http://example.com/image.png",
      "https://example.com/image.png",
      "data:image/png;base64,iVBORw0KGgo=",
      "blob:https://example.com/1234",
  };
  for (const char* raw_url : allowed_urls) {
    web::ContextMenuParams params = GetContextMenuParamsWithImageUrl(raw_url);
    UIMenu* menu = [configuration_provider_
        contextMenuForWebState:web_state
                        params:params
                      scenario:kMenuScenarioHistogramContextMenuImage];
    ASSERT_TRUE(menu) << raw_url;
    EXPECT_NE(nil, FindActionWithTitle(menu, open_image_title)) << raw_url;
    EXPECT_NE(nil, FindActionWithTitle(menu, open_image_in_new_tab_title))
        << raw_url;
  }

  const char* disallowed_urls[] = {
      "view-source:javascript:alert(1)",
      "javascript:alert(1)",
      "chrome://settings/",
  };
  for (const char* raw_url : disallowed_urls) {
    web::ContextMenuParams params = GetContextMenuParamsWithImageUrl(raw_url);
    UIMenu* menu = [configuration_provider_
        contextMenuForWebState:web_state
                        params:params
                      scenario:kMenuScenarioHistogramContextMenuImage];
    ASSERT_TRUE(menu) << raw_url;
    EXPECT_EQ(nil, FindActionWithTitle(menu, open_image_title)) << raw_url;
    EXPECT_EQ(nil, FindActionWithTitle(menu, open_image_in_new_tab_title))
        << raw_url;
  }
}
