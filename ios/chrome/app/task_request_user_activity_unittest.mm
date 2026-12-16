// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/app/task_request_user_activity.h"

#import <CoreSpotlight/CoreSpotlight.h>
#import <Intents/Intents.h>

#import "base/functional/callback_helpers.h"
#import "base/ios/block_types.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "base/test/test_future.h"
#import "components/handoff/handoff_utility.h"
#import "components/search_engines/template_url.h"
#import "components/search_engines/template_url_data.h"
#import "components/search_engines/template_url_service.h"
#import "ios/chrome/app/app_startup_parameters.h"
#import "ios/chrome/app/application_delegate/tab_opening.h"
#import "ios/chrome/app/application_mode.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/app/spotlight/actions_spotlight_manager.h"
#import "ios/chrome/app/spotlight/spotlight_util.h"
#import "ios/chrome/app/startup/app_launch_metrics.h"
#import "ios/chrome/browser/intents/model/intents_constants.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_controller.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/test/fake_scene_state.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/browser/browser_provider_interface.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/browser/shared/public/commands/browser_coordinator_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/start_surface/ui_bundled/start_surface_recent_tab_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_params.h"
#import "ios/chrome/common/intents/OpenInChromeIntent.h"
#import "ios/chrome/common/intents/SearchInChromeIntent.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/mojom/window_open_disposition.mojom-shared.h"

namespace {

// URL template of the default search engine used in tests.
constexpr char kTestSearchURL[] =
    "https://www.example.com/search?q={searchTerms}";

}  // namespace

// Forward declarations.
@class URLOpenerParams;
@protocol StartupInformation;

@interface TestTabOpener : SceneController <TabOpening>
@property(nonatomic, assign) UrlLoadParams urlLoadParams;
@property(nonatomic, assign) ApplicationModeForTabOpening targetMode;
@property(nonatomic, assign) BOOL dismissOmnibox;
@property(nonatomic, assign) TabOpeningPostOpeningAction recordedAction;
// The completion block passed when opening the tab.
@property(nonatomic, copy) ProceduralBlock completion;
@end

@implementation TestTabOpener
- (void)dismissModalsAndMaybeOpenSelectedTabInMode:
            (ApplicationModeForTabOpening)targetMode
                                 withUrlLoadParams:(UrlLoadParams)urlLoadParams
                                    dismissOmnibox:(BOOL)dismissOmnibox
                                        completion:(ProceduralBlock)completion {
  _urlLoadParams = urlLoadParams;
  _targetMode = targetMode;
  _dismissOmnibox = dismissOmnibox;
  self.completion = completion;
}

- (ProceduralBlock)completionBlockForTriggeringAction:
    (TabOpeningPostOpeningAction)action {
  _recordedAction = action;
  return ^{
  };
}

// Dummy implementations to satisfy TabOpening protocol.
- (void)dismissModalsAndOpenMultipleTabsWithURLs:(const std::vector<GURL>&)URLs
                                 inIncognitoMode:(BOOL)incognitoMode
                                  dismissOmnibox:(BOOL)dismissOmnibox
                                      completion:(ProceduralBlock)completion {
}

- (void)openTabFromLaunchWithParams:(URLOpenerParams*)params
                 startupInformation:(id<StartupInformation>)startupInformation {
}

- (BOOL)shouldOpenNTPTabOnActivationOfBrowser:(Browser*)browser {
  return NO;
}

- (void)openOrReuseTabInMode:(ApplicationMode)targetMode
           withUrlLoadParams:(UrlLoadParams)urlLoadParams
         tabOpenedCompletion:(ProceduralBlock)completion {
}

@end

class TaskRequestForUserActivityTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();

    ResetEnableNewStartupFlowEnabledForTesting();
    scoped_feature_list_.InitAndEnableFeature(kEnableNewStartupFlow);
    SaveEnableNewStartupFlowForNextStart();

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        ios::TemplateURLServiceFactory::GetInstance(),
        ios::TemplateURLServiceFactory::GetDefaultFactory());
    profile_ = std::move(builder).Build();
    SetUpDefaultSearchEngine();

    profile_state_ = [[ProfileState alloc] initWithAppState:nil];
    profile_state_.profile = profile_.get();

    scene_state_ = [[FakeSceneState alloc] initWithProfile:profile_.get()];
    scene_state_.profileState = profile_state_;

    test_tab_opener_ = [[TestTabOpener alloc] initWithSceneState:scene_state_];
    scene_state_.controller = test_tab_opener_;

    browser_ = std::make_unique<TestBrowser>(profile_.get(), scene_state_);
  }

  void TearDown() override {
    executing_request_ = nil;
    browser_.reset();
    [scene_state_ shutdown];
    scene_state_ = nil;
    profile_state_ = nil;
    profile_.reset();
    ResetEnableNewStartupFlowEnabledForTesting();
    PlatformTest::TearDown();
  }

  web::WebTaskEnvironment task_environment_;
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<TestProfileIOS> profile_;
  ProfileState* profile_state_;
  FakeSceneState* scene_state_;
  TestTabOpener* test_tab_opener_;
  std::unique_ptr<TestBrowser> browser_;
  // The last executed request, retained as `TaskOrchestrator` retains requests
  // until their execution completes, as requests don't retain themselves.
  TaskRequestForUserActivity* executing_request_;

  // Helper method to execute a Spotlight action.
  void ExecuteSpotlightAction(NSString* action_name) {
    base::HistogramTester histogram_tester;
    NSUserActivity* user_activity = [[NSUserActivity alloc]
        initWithActivityType:CSSearchableItemActionType];
    NSString* action =
        [NSString stringWithFormat:@"%@.%@",
                                   spotlight::StringFromSpotlightDomain(
                                       spotlight::DOMAIN_ACTIONS),
                                   action_name];
    NSDictionary* user_info = @{CSSearchableItemActivityIdentifier : action};
    [user_activity addUserInfoEntriesFromDictionary:user_info];

    TaskRequestForUserActivity* request =
        [TaskRequestForUserActivity taskRequestWithUserActivity:user_activity
                                                     sceneState:scene_state_
                                                    isColdStart:NO];
    histogram_tester.ExpectTotalCount(kAppLaunchSource, 0);
    histogram_tester.ExpectTotalCount(spotlight::kSpotlightActionsHistogram, 0);

    [request executeWithCompletion:base::DoNothing()];

    histogram_tester.ExpectUniqueSample(kAppLaunchSource,
                                        AppLaunchSource::SPOTLIGHT_CHROME, 1);
    histogram_tester.ExpectTotalCount(spotlight::kSpotlightActionsHistogram, 1);
  }

  // Sets a default search engine so that search URLs can be generated.
  void SetUpDefaultSearchEngine() {
    TemplateURLService* template_url_service =
        ios::TemplateURLServiceFactory::GetForProfile(profile_.get());
    template_url_service->Load();
    TemplateURLData data;
    data.SetShortName(u"Test");
    data.SetKeyword(u"test");
    data.SetURL(kTestSearchURL);
    TemplateURL* template_url =
        template_url_service->Add(std::make_unique<TemplateURL>(data));
    template_url_service->SetUserSelectedDefaultSearchProvider(template_url);
  }

  // Registers a strict `BrowserCoordinatorCommands` mock on the main browser's
  // command dispatcher and returns it.
  id SetUpBrowserCoordinatorCommandsMock() {
    id handler = OCMStrictProtocolMock(@protocol(BrowserCoordinatorCommands));
    [scene_state_.browserProviderInterface.mainBrowser->GetCommandDispatcher()
        startDispatchingToTarget:handler
                     forProtocol:@protocol(BrowserCoordinatorCommands)];
    return handler;
  }

  // Executes a user activity of `activity_type` carrying `intent`, and runs
  // `completion` once the execution completes. The interaction is mocked
  // because `-[INInteraction initWithIntent:response:]` copies the intent,
  // which fails for legacy payloads.
  void ExecuteIntent(NSString* activity_type,
                     INIntent* intent,
                     base::OnceClosure completion = base::DoNothing()) {
    id interaction = OCMClassMock([INInteraction class]);
    OCMStub([(INInteraction*)interaction intent]).andReturn(intent);
    id user_activity = OCMClassMock([NSUserActivity class]);
    OCMStub([(NSUserActivity*)user_activity activityType])
        .andReturn(activity_type);
    OCMStub([(NSUserActivity*)user_activity interaction])
        .andReturn(interaction);

    executing_request_ =
        [TaskRequestForUserActivity taskRequestWithUserActivity:user_activity
                                                     sceneState:scene_state_
                                                    isColdStart:NO];
    [executing_request_ executeWithCompletion:std::move(completion)];
  }

  // Executes a `SearchInChromeIntent` with `search_phrase`.
  void ExecuteSearchInChromeIntent(NSString* search_phrase) {
    SearchInChromeIntent* intent = [[SearchInChromeIntent alloc] init];
    intent.searchPhrase = search_phrase;
    ExecuteIntent(kSiriShortcutSearchInChrome, intent);
  }

  // Executes an `OpenInChromeIntent` whose `url` holds a single `NSURL`, as
  // provided by old versions of the intent, and runs `completion` once the
  // execution completes.
  void ExecuteLegacyOpenInChromeIntent(
      NSString* url_string,
      base::OnceClosure completion = base::DoNothing()) {
    OpenInChromeIntent* intent = [[OpenInChromeIntent alloc] init];
    [intent setValue:[NSURL URLWithString:url_string] forKey:@"url"];
    ExecuteIntent(kSiriShortcutOpenInChrome, intent, std::move(completion));
  }
};

// Tests that a new incognito tab is opened for the New Incognito Tab action.
TEST_F(TaskRequestForUserActivityTest, SpotlightActionNewIncognitoTab) {
  // Only test Spotlight if it is enabled and available on the device.
  if (!spotlight::IsSpotlightAvailable()) {
    return;
  }
  // Action.
  ExecuteSpotlightAction(spotlight::kSpotlightActionNewIncognitoTab);

  // Verify.
  EXPECT_EQ(test_tab_opener_.targetMode,
            ApplicationModeForTabOpening::INCOGNITO);
  EXPECT_EQ(test_tab_opener_.urlLoadParams.web_params.url,
            GURL(kChromeUINewTabURL));
}

// Tests that voice search is started for the Voice Search action.
TEST_F(TaskRequestForUserActivityTest, SpotlightActionVoiceSearch) {
  // Only test Spotlight if it is enabled and available on the device.
  if (!spotlight::IsSpotlightAvailable()) {
    return;
  }
  // Action.
  ExecuteSpotlightAction(spotlight::kSpotlightActionVoiceSearch);

  // Verify.
  EXPECT_EQ(test_tab_opener_.targetMode, ApplicationModeForTabOpening::NORMAL);
  EXPECT_EQ(test_tab_opener_.urlLoadParams.web_params.url,
            GURL(kChromeUINewTabURL));
}

// Tests that the QR scanner is started for the QR Scanner action.
TEST_F(TaskRequestForUserActivityTest, SpotlightActionQRScanner) {
  // Only test Spotlight if it is enabled and available on the device.
  if (!spotlight::IsSpotlightAvailable()) {
    return;
  }
  // Action.
  ExecuteSpotlightAction(spotlight::kSpotlightActionQRScanner);

  // Verify.
  EXPECT_EQ(test_tab_opener_.targetMode, ApplicationModeForTabOpening::NORMAL);
  EXPECT_EQ(test_tab_opener_.urlLoadParams.web_params.url,
            GURL(kChromeUINewTabURL));
}

// Tests that a new tab is opened for the New Tab action.
TEST_F(TaskRequestForUserActivityTest, SpotlightActionNewTab) {
  // Only test Spotlight if it is enabled and available on the device.
  if (!spotlight::IsSpotlightAvailable()) {
    return;
  }
  // Action.
  ExecuteSpotlightAction(spotlight::kSpotlightActionNewTab);

  // Verify.
  EXPECT_EQ(test_tab_opener_.targetMode, ApplicationModeForTabOpening::NORMAL);
  EXPECT_EQ(test_tab_opener_.urlLoadParams.web_params.url,
            GURL(kChromeUINewTabURL));
}

// Tests that the settings are opened for the Set Default Browser action.
TEST_F(TaskRequestForUserActivityTest, SpotlightActionSetDefaultBrowser) {
  // Only test Spotlight if it is enabled and available on the device.
  if (!spotlight::IsSpotlightAvailable()) {
    return;
  }
  // Setup.
  id mock_application = OCMPartialMock([UIApplication sharedApplication]);

  // Expect that openURL:options:completionHandler: is called and prevent it
  // from forwarding to the real UIApplication (which would open Settings).
  [[[mock_application expect] andDo:^(NSInvocation* invocation){
  }] openURL:[NSURL URLWithString:UIApplicationOpenSettingsURLString]
                options:[OCMArg any]
      completionHandler:[OCMArg any]];

  // Action.
  ExecuteSpotlightAction(spotlight::kSpotlightActionSetDefaultBrowser);

  // Verify.
  EXPECT_OCMOCK_VERIFY(mock_application);

  // Cleanup.
  [mock_application stopMocking];
}

// Tests that the execution of a Spotlight URL user activity completes once the
// tab is opened.
TEST_F(TaskRequestForUserActivityTest,
       SpotlightURLExecutionCompletesOnceTabOpened) {
  NSUserActivity* user_activity =
      [[NSUserActivity alloc] initWithActivityType:CSSearchableItemActionType];
  NSString* item_id =
      [NSString stringWithFormat:@"%@.%@",
                                 spotlight::StringFromSpotlightDomain(
                                     spotlight::DOMAIN_BOOKMARKS),
                                 @"bookmark_id"];
  [user_activity addUserInfoEntriesFromDictionary:@{
    CSSearchableItemActivityIdentifier : item_id
  }];
  user_activity.webpageURL = [NSURL URLWithString:@"https://www.chromium.org"];
  executing_request_ =
      [TaskRequestForUserActivity taskRequestWithUserActivity:user_activity
                                                   sceneState:scene_state_
                                                  isColdStart:NO];
  base::test::TestFuture<void> future;

  [executing_request_ executeWithCompletion:future.GetCallback()];

  EXPECT_EQ(test_tab_opener_.urlLoadParams.web_params.url,
            GURL("https://www.chromium.org"));
  EXPECT_FALSE(future.IsReady());
  ASSERT_TRUE(test_tab_opener_.completion);
  test_tab_opener_.completion();
  EXPECT_TRUE(future.IsReady());
}

// Test that metrics for simple user activities are recorded during execute and
// not initialization.
TEST_F(TaskRequestForUserActivityTest,
       SimpleUserActivityMetricsRecordedOnExecute) {
  base::HistogramTester histogram_tester;
  NSUserActivity* user_activity = [[NSUserActivity alloc]
      initWithActivityType:handoff::kChromeHandoffActivityType];
  user_activity.webpageURL = [NSURL URLWithString:@"https://www.chromium.org"];

  TaskRequestForUserActivity* request =
      [TaskRequestForUserActivity taskRequestWithUserActivity:user_activity
                                                   sceneState:scene_state_
                                                  isColdStart:NO];
  histogram_tester.ExpectTotalCount(kAppLaunchSource, 0);

  [request executeWithCompletion:base::DoNothing()];

  histogram_tester.ExpectUniqueSample(kAppLaunchSource,
                                      AppLaunchSource::HANDOFF, 1);
}

// Tests that a `SearchInChromeIntent` with a search phrase opens the default
// search engine results page.
TEST_F(TaskRequestForUserActivityTest, SearchInChromeWithPhraseOpensResults) {
  id handler = SetUpBrowserCoordinatorCommandsMock();

  ExecuteSearchInChromeIntent(@"chromium");

  EXPECT_EQ(test_tab_opener_.targetMode, ApplicationModeForTabOpening::NORMAL);
  EXPECT_EQ(test_tab_opener_.urlLoadParams.web_params.url,
            GURL("https://www.example.com/search?q=chromium"));
  // The omnibox isn't focused once the tab is opened.
  ASSERT_TRUE(test_tab_opener_.completion);
  test_tab_opener_.completion();
  EXPECT_OCMOCK_VERIFY(handler);
}

// Tests that a `SearchInChromeIntent` without a search phrase opens the NTP
// and focuses the omnibox.
TEST_F(TaskRequestForUserActivityTest,
       SearchInChromeWithEmptyPhraseFocusesOmnibox) {
  id handler = SetUpBrowserCoordinatorCommandsMock();
  OCMExpect([handler showComposebox]);

  ExecuteSearchInChromeIntent(nil);

  EXPECT_EQ(test_tab_opener_.urlLoadParams.web_params.url,
            GURL(kChromeUINewTabURL));
  // The omnibox is focused once the tab is opened.
  ASSERT_TRUE(test_tab_opener_.completion);
  test_tab_opener_.completion();
  EXPECT_OCMOCK_VERIFY(handler);
}

// Tests that a `SearchInChromeIntent` with a whitespace-only search phrase, as
// donated by older Chrome versions, opens the NTP and focuses the omnibox.
TEST_F(TaskRequestForUserActivityTest,
       SearchInChromeWithWhitespacePhraseFocusesOmnibox) {
  id handler = SetUpBrowserCoordinatorCommandsMock();
  OCMExpect([handler showComposebox]);

  ExecuteSearchInChromeIntent(@" ");

  EXPECT_EQ(test_tab_opener_.urlLoadParams.web_params.url,
            GURL(kChromeUINewTabURL));
  // The omnibox is focused once the tab is opened.
  ASSERT_TRUE(test_tab_opener_.completion);
  test_tab_opener_.completion();
  EXPECT_OCMOCK_VERIFY(handler);
}

// Tests that the execution of an `OpenInChromeIntent` completes once the tab is
// opened.
TEST_F(TaskRequestForUserActivityTest,
       OpenInChromeExecutionCompletesOnceTabOpened) {
  base::test::TestFuture<void> future;

  ExecuteLegacyOpenInChromeIntent(@"https://www.example.com/",
                                  future.GetCallback());

  EXPECT_EQ(test_tab_opener_.urlLoadParams.web_params.url,
            GURL("https://www.example.com/"));
  EXPECT_FALSE(future.IsReady());
  ASSERT_TRUE(test_tab_opener_.completion);
  test_tab_opener_.completion();
  EXPECT_TRUE(future.IsReady());
}

// Tests that the execution of an Open Latest Tab user activity completes once
// the tab is opened.
TEST_F(TaskRequestForUserActivityTest,
       OpenLatestTabExecutionCompletesOnceTabOpened) {
  StartSurfaceRecentTabBrowserAgent::CreateForBrowser(
      scene_state_.browserProviderInterface.mainBrowser);
  NSUserActivity* user_activity =
      [[NSUserActivity alloc] initWithActivityType:kSiriOpenLatestTab];
  executing_request_ =
      [TaskRequestForUserActivity taskRequestWithUserActivity:user_activity
                                                   sceneState:scene_state_
                                                  isColdStart:NO];
  base::test::TestFuture<void> future;

  [executing_request_ executeWithCompletion:future.GetCallback()];

  EXPECT_EQ(test_tab_opener_.urlLoadParams.disposition,
            ui::mojom::WindowOpenDisposition::kSwitchToTab);
  EXPECT_FALSE(future.IsReady());
  ASSERT_TRUE(test_tab_opener_.completion);
  test_tab_opener_.completion();
  EXPECT_TRUE(future.IsReady());
}

// Tests that an `OpenInChromeIntent` with a legacy single `NSURL` payload opens
// that URL.
TEST_F(TaskRequestForUserActivityTest, OpenInChromeWithLegacySingleURL) {
  ExecuteLegacyOpenInChromeIntent(@"https://www.example.com/");

  EXPECT_EQ(test_tab_opener_.targetMode, ApplicationModeForTabOpening::NORMAL);
  EXPECT_EQ(test_tab_opener_.urlLoadParams.web_params.url,
            GURL("https://www.example.com/"));
}

// Tests that an `OpenInChromeIntent` with a legacy single `NSURL` payload does
// not open non-http(s) URLs, like array payloads.
TEST_F(TaskRequestForUserActivityTest,
       OpenInChromeWithLegacySingleNonHttpURLIsIgnored) {
  ExecuteLegacyOpenInChromeIntent(@"chrome://version/");

  EXPECT_FALSE(test_tab_opener_.urlLoadParams.web_params.url.is_valid());
}

// Tests that an `OpenInChromeIntent` with an array payload only opens
// http(s) URLs.
TEST_F(TaskRequestForUserActivityTest, OpenInChromeWithURLArrayDropsNonHttp) {
  OpenInChromeIntent* intent = [[OpenInChromeIntent alloc] init];
  intent.url = @[
    [NSURL URLWithString:@"chrome://version/"],
    [NSURL URLWithString:@"https://www.example.com/"],
  ];
  ExecuteIntent(kSiriShortcutOpenInChrome, intent);

  EXPECT_EQ(test_tab_opener_.urlLoadParams.web_params.url,
            GURL("https://www.example.com/"));
}
