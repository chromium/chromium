// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/shared/coordinator/scene/scene_controller.h"

#import <cstdint>
#import <optional>
#import <string>
#import <utility>
#import <vector>

#import "base/ios/ios_util.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "base/threading/thread_restrictions.h"
#import "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_result.h"
#import "components/password_manager/core/common/remote_actor/remote_actor_features.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/identity_manager/identity_test_utils.h"
#import "components/supervised_user/test_support/kids_chrome_management_test_utils.h"
#import "components/sync/test/test_sync_service.h"
#import "components/variations/scoped_variations_ids_provider.h"
#import "components/variations/variations_ids_provider.h"
#import "ios/chrome/app/actor_request.h"
#import "ios/chrome/app/app_startup_parameters.h"
#import "ios/chrome/app/application_delegate/tab_opening.h"
#import "ios/chrome/app/profile/profile_init_stage.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/app/profile/profile_state_test_utils.h"
#import "ios/chrome/browser/bookmarks/model/bookmark_model_factory.h"
#import "ios/chrome/browser/enterprise/data_protection/coordinator/data_protection_scene_agent.h"
#import "ios/chrome/browser/favicon/model/favicon_service_factory.h"
#import "ios/chrome/browser/favicon/model/ios_chrome_favicon_loader_factory.h"
#import "ios/chrome/browser/favicon/model/ios_chrome_large_icon_service_factory.h"
#import "ios/chrome/browser/first_run/model/first_run.h"
#import "ios/chrome/browser/history/model/history_service_factory.h"
#import "ios/chrome/browser/incognito_reauth/ui_bundled/incognito_reauth_scene_agent.h"
#import "ios/chrome/browser/intelligence/bwg/metrics/gemini_metrics.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/intents/model/intents_constants.h"
#import "ios/chrome/browser/intents/model/user_activity_browser_agent.h"
#import "ios/chrome/browser/main/ui_bundled/browser_lifecycle_manager.h"
#import "ios/chrome/browser/main/ui_bundled/wrangled_browser.h"
#import "ios/chrome/browser/menu/public/menu_action_type.h"
#import "ios/chrome/browser/menu/public/menu_histograms.h"
#import "ios/chrome/browser/passwords/model/remote_actor/proto/remote_actor_password_upload_request.pb.h"
#import "ios/chrome/browser/passwords/model/remote_actor/remote_actor_constants.h"
#import "ios/chrome/browser/passwords/model/remote_actor/remote_actor_keychain_util.h"
#import "ios/chrome/browser/passwords/model/remote_actor/remote_actor_metrics.h"
#import "ios/chrome/browser/passwords/model/remote_actor/test/remote_actor_test_util.h"
#import "ios/chrome/browser/passwords/model/remote_actor/test/scoped_keychain_access_group_override.h"
#import "ios/chrome/browser/saved_tab_groups/model/tab_group_sync_service_factory.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/sessions/model/session_restoration_service_factory.h"
#import "ios/chrome/browser/sessions/model/test_session_restoration_service.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_scene_agent.h"
#import "ios/chrome/browser/shared/coordinator/scene/chrome_connection_options.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_controller_testing.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/incognito_state.h"
#import "ios/chrome/browser/shared/model/browser/browser_list_factory.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_sign_in_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/identity_test_environment_browser_state_adaptor.h"
#import "ios/chrome/browser/sync/model/send_tab_to_self_sync_service_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/browser/url_loading/model/url_loading_params.h"
#import "ios/chrome/browser/window_activities/model/window_activity_helpers.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/public/provider/chrome/browser/user_feedback/user_feedback_data.h"
#import "ios/testing/scoped_block_swizzler.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#import "services/network/test/test_url_loader_factory.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/page_transition_types.h"

@interface InternalFakeSceneController : SceneController
// Browser and ProfileIOS used to mock the currentInterface.
@property(nonatomic, assign) Browser* browser;
@property(nonatomic, assign) ProfileIOS* profile;
// Mocked currentInterface.
@property(nonatomic, strong) WrangledBrowser* currentInterface;
@property(nonatomic, strong) BrowserLifecycleManager* browserLifecycleManager;
// Argument for
// -dismissModalsAndMaybeOpenSelectedTabInMode:withUrlLoadParams:dismissOmnibox:
//  completion:.
@property(nonatomic, readonly) ApplicationModeForTabOpening applicationMode;
@property(nonatomic, assign) BOOL simulateTabOpening;
@end

@implementation InternalFakeSceneController

- (BOOL)isIncognitoForced {
  return NO;
}

- (void)dismissModalsAndMaybeOpenSelectedTabInMode:
            (ApplicationModeForTabOpening)targetMode
                                 withUrlLoadParams:(UrlLoadParams)urlLoadParams
                                    dismissOmnibox:(BOOL)dismissOmnibox
                                        completion:(ProceduralBlock)completion {
  _applicationMode = targetMode;
  if (self.simulateTabOpening) {
    [super dismissModalsAndMaybeOpenSelectedTabInMode:targetMode
                                    withUrlLoadParams:urlLoadParams
                                       dismissOmnibox:dismissOmnibox
                                           completion:completion];
  }
}
@end

namespace {

class SceneControllerTest : public PlatformTest {
 protected:
  SceneControllerTest() {
    ResetEnableNewStartupFlowEnabledForTesting();
    scoped_feature_list_.InitAndDisableFeature(kEnableNewStartupFlow);
    SaveEnableNewStartupFlowForNextStart();

    base_view_controller_ = [[UIViewController alloc] init];

    profile_state_ = CreateProfileState(ProfileInitStage::kFinal);
    scene_state_ = [[SceneState alloc] init];

    scene_controller_ =
        [[InternalFakeSceneController alloc] initWithSceneState:scene_state_];
    scene_state_.controller = scene_controller_;
    scene_state_.profileState = profile_state_;
    scene_state_.sceneSessionID = "scene-id";

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        IdentityManagerFactory::GetInstance(),
        base::BindRepeating(IdentityTestEnvironmentBrowserStateAdaptor::
                                BuildIdentityManagerForTests));
    builder.AddTestingFactory(
        SendTabToSelfSyncServiceFactory::GetInstance(),
        SendTabToSelfSyncServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        ios::TemplateURLServiceFactory::GetInstance(),
        ios::TemplateURLServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        IOSChromeFaviconLoaderFactory::GetInstance(),
        IOSChromeFaviconLoaderFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        IOSChromeLargeIconServiceFactory::GetInstance(),
        IOSChromeLargeIconServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(ios::FaviconServiceFactory::GetInstance(),
                              ios::FaviconServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(ios::HistoryServiceFactory::GetInstance(),
                              ios::HistoryServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(ios::BookmarkModelFactory::GetInstance(),
                              ios::BookmarkModelFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        SessionRestorationServiceFactory::GetInstance(),
        TestSessionRestorationService::GetTestingFactory());
    builder.AddTestingFactory(
        tab_groups::TabGroupSyncServiceFactory::GetInstance(),
        tab_groups::TabGroupSyncServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindRepeating(&CreateTestSyncService));
    builder.SetSharedURLLoaderFactory(
        test_loader_factory_.GetSafeWeakWrapper());
    profile_ = profile_manager_.AddProfileWithBuilder(std::move(builder));

    browser_ = std::make_unique<TestBrowser>(profile_.get(), scene_state_);
    UserActivityBrowserAgent::CreateForBrowser(browser_.get());

    mock_scene_handler_ = OCMProtocolMock(@protocol(SceneCommands));
    mock_settings_handler_ = OCMProtocolMock(@protocol(SettingsCommands));
    mock_gemini_handler_ = OCMProtocolMock(@protocol(GeminiCommands));
    mock_scene_sign_in_handler_ =
        OCMProtocolMock(@protocol(SceneSignInCommands));
    CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
    [dispatcher startDispatchingToTarget:mock_scene_handler_
                             forProtocol:@protocol(SceneCommands)];
    [dispatcher startDispatchingToTarget:mock_settings_handler_
                             forProtocol:@protocol(SettingsCommands)];
    [dispatcher startDispatchingToTarget:mock_gemini_handler_
                             forProtocol:@protocol(GeminiCommands)];
    [dispatcher startDispatchingToTarget:mock_scene_sign_in_handler_
                             forProtocol:@protocol(SceneSignInCommands)];

    LayoutGuideSceneAgent* layout_guide_scene_agent =
        [[LayoutGuideSceneAgent alloc] init];
    [scene_state_ addAgent:layout_guide_scene_agent];

    IncognitoReauthSceneAgent* reauth_agent =
        [[IncognitoReauthSceneAgent alloc] init];
    [scene_state_ addAgent:reauth_agent];

    BrowserCommandEndpoints command_endpoints = {
        .sceneEndpoint = mock_scene_handler_,
        .settingsEndpoint = mock_settings_handler_,
        .geminiEndpoint = mock_gemini_handler_,
        .sceneSignInEndpoint = mock_scene_sign_in_handler_,
    };
    scene_controller_.browserLifecycleManager =
        [[BrowserLifecycleManager alloc] initWithProfile:profile_.get()
                                              sceneState:scene_state_
                                        commandEndpoints:command_endpoints];
    [scene_controller_
            .browserLifecycleManager createMainCoordinatorAndInterface];

    scene_controller_.browser = browser_.get();
    scene_controller_.profile = profile_.get();
    scene_controller_.currentInterface = CreateMockCurrentInterface();
    connection_information_ = scene_state_.controller;
  }

  ~SceneControllerTest() override {
    [scene_controller_ teardownUI];
    ResetEnableNewStartupFlowEnabledForTesting();
  }

  // Creates a ProfileState object with an arbitrary `init_stage` property.
  ProfileState* CreateProfileState(ProfileInitStage init_stage) {
    ProfileState* profile_state = [[ProfileState alloc] initWithAppState:nil];
    SetProfileStateInitStage(profile_state, init_stage);
    profile_state.profile = profile_.get();
    return profile_state;
  }

  // Mock & stub a WrangledBrowser object.
  id CreateMockCurrentInterface() {
    id mock_wrangled_browser = OCMClassMock(WrangledBrowser.class);
    OCMStub([mock_wrangled_browser profile]).andReturn(profile_.get());
    OCMStub([mock_wrangled_browser browser]).andReturn(browser_.get());
    return mock_wrangled_browser;
  }

  signin::IdentityManager* GetIdentityManager() {
    return IdentityManagerFactory::GetForProfile(profile_.get());
  }

  void MakePrimaryAccountAvailable(const std::string& email) {
    signin::MakePrimaryAccountAvailable(
        IdentityManagerFactory::GetForProfile(profile_.get()), email,
        signin::ConsentLevel::kSignin);
  }

  void SetAutomaticIssueOfAccessTokens(bool grant) {
    signin::SetAutomaticIssueOfAccessTokens(GetIdentityManager(), grant);
  }

  // Returns a `ScopedBlockSwizzler` that swizzles `applicationState` with the
  // given `state`.
  std::unique_ptr<ScopedBlockSwizzler> SwizzleApplicationState(
      UIApplicationState state) {
    return std::make_unique<ScopedBlockSwizzler>([UIApplication class],
                                                 @selector(applicationState), ^{
                                                   return state;
                                                 });
  }
  web::WebTaskEnvironment task_environment_{
      web::WebTaskEnvironment::MainThreadType::UI,
      web::WebTaskEnvironment::IOThreadType::REAL_THREAD,
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_{
      variations::VariationsIdsProvider::Mode::kUseSignedInState};
  base::test::ScopedFeatureList scoped_feature_list_;
  TestProfileManagerIOS profile_manager_;

  raw_ptr<TestProfileIOS> profile_;
  std::unique_ptr<Browser> browser_;
  InternalFakeSceneController* scene_controller_;
  id mock_scene_handler_;
  id mock_settings_handler_;
  id mock_gemini_handler_;
  id mock_scene_sign_in_handler_;
  SceneState* scene_state_;
  ProfileState* profile_state_;
  id<ConnectionInformation> connection_information_;
  UIViewController* base_view_controller_;
  network::TestURLLoaderFactory test_loader_factory_;
};

// TODO(crbug.com/40693350): Add a test for keeping validity of detecting a
// fresh open in new window coming from ios dock. 'Dock' is considered the
// default when the new window opening request is external to chrome and
// unknown.

// Tests that `UpdateParamsForDinoGame` correctly updates the page transition
// type to PAGE_TRANSITION_AUTO_BOOKMARK for dino game URLs (chrome://dino),
// while leaving other URLs unaffected.
TEST_F(SceneControllerTest, TestUpdateParamsForDinoGame) {
  UrlLoadParams params = UrlLoadParams::InNewTab(GURL("chrome://dino"));
  params.from_widget_or_siri = true;
  params = UpdateParamsForDinoGame(params);
  EXPECT_TRUE(ui::PageTransitionCoreTypeIs(params.web_params.transition_type,
                                           ui::PAGE_TRANSITION_AUTO_BOOKMARK));

  UrlLoadParams normal_params =
      UrlLoadParams::InNewTab(GURL("https://google.com"));
  normal_params.from_widget_or_siri = true;
  normal_params = UpdateParamsForDinoGame(normal_params);
  EXPECT_TRUE(ui::PageTransitionCoreTypeIs(
      normal_params.web_params.transition_type, ui::PAGE_TRANSITION_LINK));

  UrlLoadParams not_allowed_params =
      UrlLoadParams::InNewTab(GURL("chrome://dino"));
  not_allowed_params.from_widget_or_siri = false;
  not_allowed_params = UpdateParamsForDinoGame(not_allowed_params);
  EXPECT_TRUE(ui::PageTransitionCoreTypeIs(
      not_allowed_params.web_params.transition_type, ui::PAGE_TRANSITION_LINK));
}

// Tests that scene controller correctly handles an external intent to
// OpenIncognitoSearch.
TEST_F(SceneControllerTest, TestOpenIncognitoSearchForShortcutItem) {
  auto app_state_swizzler = SwizzleApplicationState(UIApplicationStateActive);
  UIApplicationShortcutItem* shortcut = [[UIApplicationShortcutItem alloc]
        initWithType:kShortcutNewIncognitoSearch
      localizedTitle:kShortcutNewIncognitoSearch];
  [scene_controller_ performActionForShortcutItem:shortcut
                                completionHandler:nil];
  EXPECT_EQ(ApplicationModeForTabOpening::INCOGNITO,
            [scene_controller_ applicationMode]);
  EXPECT_EQ(FOCUS_OMNIBOX,
            [connection_information_ startupParameters].postOpeningAction);
}

// Tests that scene controller correctly handles an external intent to
// OpenNewSearch.
TEST_F(SceneControllerTest, TestOpenNewSearchForShortcutItem) {
  auto app_state_swizzler = SwizzleApplicationState(UIApplicationStateActive);
  UIApplicationShortcutItem* shortcut =
      [[UIApplicationShortcutItem alloc] initWithType:kShortcutNewSearch
                                       localizedTitle:kShortcutNewSearch];
  [scene_controller_ performActionForShortcutItem:shortcut
                                completionHandler:nil];
  EXPECT_EQ(ApplicationModeForTabOpening::NORMAL,
            [scene_controller_ applicationMode]);
  EXPECT_EQ(FOCUS_OMNIBOX,
            [connection_information_ startupParameters].postOpeningAction);
}

// Tests that scene controller correctly handles an external intent to
// OpenVoiceSearch.
TEST_F(SceneControllerTest, TestOpenVoiceSearchForShortcutItem) {
  auto app_state_swizzler = SwizzleApplicationState(UIApplicationStateActive);
  UIApplicationShortcutItem* shortcut =
      [[UIApplicationShortcutItem alloc] initWithType:kShortcutVoiceSearch
                                       localizedTitle:kShortcutVoiceSearch];
  [scene_controller_ performActionForShortcutItem:shortcut
                                completionHandler:nil];
  EXPECT_EQ(ApplicationModeForTabOpening::NORMAL,
            [scene_controller_ applicationMode]);
  EXPECT_EQ(START_VOICE_SEARCH,
            [connection_information_ startupParameters].postOpeningAction);
}

// Tests that scene controller correctly handles an external intent to
// OpenQRScanner.
TEST_F(SceneControllerTest, TestOpenQRScannerForShortcutItem) {
  auto app_state_swizzler = SwizzleApplicationState(UIApplicationStateActive);
  UIApplicationShortcutItem* shortcut =
      [[UIApplicationShortcutItem alloc] initWithType:kShortcutQRScanner
                                       localizedTitle:kShortcutQRScanner];
  [scene_controller_ performActionForShortcutItem:shortcut
                                completionHandler:nil];
  EXPECT_EQ(ApplicationModeForTabOpening::NORMAL,
            [scene_controller_ applicationMode]);
  EXPECT_EQ(START_QR_CODE_SCANNER,
            [connection_information_ startupParameters].postOpeningAction);
}

// Tests that DataProtectionSceneAgent is added to the scene state.
TEST_F(SceneControllerTest, TestDataProtectionSceneAgent) {
  SceneState* scene_state = [[SceneState alloc] init];
  scene_state.sceneSessionID = "other-id";

  SceneController* scene_controller =
      [[SceneController alloc] initWithSceneState:scene_state];

  EXPECT_EQ(nil, [DataProtectionSceneAgent agentFromScene:scene_state]);

  ProfileState* profile_state = CreateProfileState(ProfileInitStage::kFinal);
  [scene_controller setProfileState:profile_state];

  EXPECT_NE(nil, [DataProtectionSceneAgent agentFromScene:scene_state]);
}

// Tests that the -prefs property of SceneState is set when the profile is
// fully loaded.
TEST_F(SceneControllerTest, CreateSceneStatePrefsOnProfileLoad) {
  SceneState* scene_state = [[SceneState alloc] init];
  scene_state.sceneSessionID = "other-id";

  SceneController* scene_controller =
      [[SceneController alloc] initWithSceneState:scene_state];
  ASSERT_EQ(scene_state.prefs, nil);

  // The profile is not yet loaded, so the -prefs property should still be nil.
  ProfileState* profile_state = [[ProfileState alloc] initWithAppState:nil];
  [scene_controller setProfileState:profile_state];
  EXPECT_EQ(scene_state.prefs, nil);

  // Pretend the profile is loaded, -prefs should be created.
  profile_state.profile = profile_.get();
  SetProfileStateInitStage(profile_state, ProfileInitStage::kProfileLoaded);
  EXPECT_NE(scene_state.prefs, nil);
}

// Tests that the -prefs property of SceneState is created immediately if
// the profile is already loaded when the SceneController is connected.
TEST_F(SceneControllerTest, CreateSceneStatePrefsOnConnectionIfProfileLoaded) {
  ProfileState* profile_state = [[ProfileState alloc] initWithAppState:nil];
  SetProfileStateInitStage(profile_state, ProfileInitStage::kFinal);
  profile_state.profile = profile_.get();

  SceneState* scene_state = [[SceneState alloc] init];
  scene_state.sceneSessionID = "other-id";

  SceneController* scene_controller =
      [[SceneController alloc] initWithSceneState:scene_state];
  ASSERT_EQ(scene_state.prefs, nil);

  // The profile is already loaded, so the -prefs property should be created.
  [scene_controller setProfileState:profile_state];
  EXPECT_NE(scene_state.prefs, nil);
}

// Tests that the -prefs property of SceneState is not changed after the
// ProfileState reaches kProfileLoaded stage.
TEST_F(SceneControllerTest, SceneStatePrefsNotRecreatedAsProfileStageAdvance) {
  SceneState* scene_state = [[SceneState alloc] init];
  scene_state.sceneSessionID = "other-id";

  SceneController* scene_controller =
      [[SceneController alloc] initWithSceneState:scene_state];
  ASSERT_EQ(scene_state.prefs, nil);

  // The profile is not yet loaded, so the -prefs property should still be nil.
  ProfileState* profile_state = [[ProfileState alloc] initWithAppState:nil];
  [scene_controller setProfileState:profile_state];
  EXPECT_EQ(scene_state.prefs, nil);

  // Pretend the profile is loaded, -prefs should be created.
  profile_state.profile = profile_.get();
  SetProfileStateInitStage(profile_state, ProfileInitStage::kProfileLoaded);
  SceneStatePrefs* prefs = scene_state.prefs;
  EXPECT_NE(prefs, nil);

  // Pretend the initialisation of the ProfileState progress to kFinal. The
  // SceneStatePrefs should not be recreated.
  SetProfileStateInitStage(profile_state, ProfileInitStage::kFinal);
  EXPECT_EQ(scene_state.prefs, prefs);
}

// Tests that the AccountStatus metric is recorded when handling
// START_GEMINI_AI_SUMMARIZATION post-opening action.
TEST_F(SceneControllerTest, TestAppSwitcherAISummarizationAccountStatusMetric) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kPageActionMenu, kAppSwitcherAISummarization}, {});

  auto web_state = std::make_unique<web::FakeWebState>();
  web_state->SetCurrentURL(GURL("https://example.com"));
  browser_->GetWebStateList()->InsertWebState(
      std::move(web_state),
      WebStateList::InsertionParams::AtIndex(0).Activate());

  base::HistogramTester histogram_tester;

  ProceduralBlock action = [scene_controller_
      completionBlockForTriggeringAction:START_GEMINI_AI_SUMMARIZATION];
  ASSERT_NE(action, nil);

  action();

  histogram_tester.ExpectUniqueSample(
      "IOS.Gemini.AISummarization.AccountStatus",
      static_cast<int>(GeminiAppSwitcherAccountStatus::kBothSignedOut), 1);
}

// Tests that connecting a new scene with an activity that has a menu scenario
// attached records the `OpenInNewWindow` menu action histogram for that
// scenario.
TEST_F(SceneControllerTest, RecordWindowCreationMenuActionHistogram) {
  if (!base::ios::IsMultipleScenesSupported()) {
    GTEST_SKIP() << "Multiple scenes not supported on this device.";
  }

  [profile_state_ sceneStateConnected:[[SceneState alloc] init]];
  [profile_state_ sceneStateConnected:scene_state_];
  scene_state_.currentOrigin = WindowActivityContextMenuOrigin;

  NSUserActivity* activity = ActivityToLoadURL(WindowActivityContextMenuOrigin,
                                               GURL("https://example.com"));
  AttachMenuScenarioToActivity(activity, kMenuScenarioHistogramHistoryEntry);

  NSSet<NSUserActivity*>* activities = [NSSet setWithObject:activity];
  scene_state_.connectionOptions =
      [[ChromeConnectionOptions alloc] initWithUserActivities:activities
                                                  URLContexts:nil
                                                 shortcutItem:nil];

  base::HistogramTester histogram_tester;
  [scene_controller_ sceneState:scene_state_
      transitionedToActivationLevel:SceneActivationLevelBackground];

  histogram_tester.ExpectUniqueSample(
      GetActionsHistogramName(kMenuScenarioHistogramHistoryEntry),
      MenuActionType::OpenInNewWindow, 1);
}

// Tests that REMOTE_ACTOR_CREDENTIAL_SHARING opens the Gemini callback URL
// when preconditions fail (e.g., signed out) and does not open it when they
// pass.
TEST_F(SceneControllerTest,
       RemoteActorCredentialSharingOpensCallbackOnPreconditionFailure) {
  base::File::Error file_error;
  FirstRun::RemoveSentinel();
  FirstRun::CreateSentinel(&file_error);
  FirstRun::LoadSentinelInfo();
  FirstRun::ClearStateForTesting();

  AppStartupParameters* startup_params = [[AppStartupParameters alloc]
       initWithExternalURL:GURL()
               completeURL:GURL()
           applicationMode:ApplicationModeForTabOpening::UNDETERMINED
      forceApplicationMode:NO];
  RemoteActorRequest actor_request;
  actor_request.request.emplace();
  actor_request.request->set_task_id("task-123");
  actor_request.request->set_gaia_id("expected-gaia-id");
  actor_request.request->set_domain("https://example.com");
  startup_params.remoteActorRequest = actor_request;
  [connection_information_ setStartupParameters:startup_params];

  id mock_application = OCMClassMock([UIApplication class]);
  OCMStub([mock_application sharedApplication]).andReturn(mock_application);

  // When signed out, opens the callback URL with CANCELLED / NOT_SIGNED_IN.
  NSURL* expected_callback_url = [NSURL
      URLWithString:[NSString
                        stringWithFormat:@"%s?task_id=task-123&status="
                                         @"CANCELLED&reason=NOT_SIGNED_IN",
                                         kRemoteActorGeminiCallbackBaseURL]];
  OCMExpect([mock_application openURL:expected_callback_url
                              options:@{}
                    completionHandler:[OCMArg any]]);

  ProceduralBlock action = [scene_controller_
      completionBlockForTriggeringAction:REMOTE_ACTOR_CREDENTIAL_SHARING];
  ASSERT_NE(action, nil);
  {
    base::HistogramTester histogram_tester;
    action();
    histogram_tester.ExpectUniqueSample(
        kRemoteActorPreconditionFailureHistogram,
        IOSRemoteActorPreconditionFailure::kNotSignedIn, 1);
    histogram_tester.ExpectUniqueSample(
        kRemoteActorCredentialSharingResultHistogram,
        password_manager::RemoteActorCredentialSharingResult::
            kUserIdentityOrSyncStateInvalid,
        1);
    histogram_tester.ExpectUniqueSample(
        kRemoteActorCredentialSharingGeminiResultHistogram,
        password_manager::RemoteActorCredentialSharingResult::
            kUserIdentityOrSyncStateInvalid,
        1);
  }
  EXPECT_OCMOCK_VERIFY(mock_application);

  // When signed in with matching GAIA ID, preconditions succeed and the
  // Remote Actor bottom sheet command is dispatched without opening an error
  // callback URL.
  MakePrimaryAccountAvailable("user@example.com");
  CoreAccountInfo primary_account = GetIdentityManager()->GetPrimaryAccountInfo(
      signin::ConsentLevel::kSignin);
  actor_request.request->set_gaia_id(primary_account.gaia.ToString());
  startup_params.remoteActorRequest = actor_request;

  [[[mock_scene_handler_ expect] ignoringNonObjectArgs]
      showRemoteActorCredentialBottomSheetWithRequest:*actor_request.request];
  OCMReject([mock_application openURL:[OCMArg any]
                              options:[OCMArg any]
                    completionHandler:[OCMArg any]]);
  {
    base::HistogramTester histogram_tester;
    action();
    histogram_tester.ExpectTotalCount(kRemoteActorPreconditionFailureHistogram,
                                      0);
    histogram_tester.ExpectTotalCount(
        kRemoteActorCredentialSharingResultHistogram, 0);
    histogram_tester.ExpectTotalCount(
        kRemoteActorCredentialSharingGeminiResultHistogram, 0);
  }
  EXPECT_OCMOCK_VERIFY(mock_application);
  EXPECT_OCMOCK_VERIFY(mock_scene_handler_);

  // When the scene handler / browser is unavailable, opens the callback URL
  // with FAILED / UPLOAD_FAILED rather than silently returning.
  [mock_application stopMocking];
  mock_application = OCMClassMock([UIApplication class]);
  OCMStub([mock_application sharedApplication]).andReturn(mock_application);
  [browser_->GetCommandDispatcher()
      stopDispatchingToTarget:mock_scene_handler_];
  NSURL* expected_failed_url = [NSURL
      URLWithString:[NSString stringWithFormat:
                                  @"%s?task_id=task-123&status=FAILED&reason="
                                  @"UPLOAD_FAILED",
                                  kRemoteActorGeminiCallbackBaseURL]];
  OCMExpect([mock_application openURL:expected_failed_url
                              options:@{}
                    completionHandler:[OCMArg any]]);
  {
    base::HistogramTester histogram_tester;
    action();
    histogram_tester.ExpectTotalCount(kRemoteActorPreconditionFailureHistogram,
                                      0);
    histogram_tester.ExpectUniqueSample(
        kRemoteActorCredentialSharingResultHistogram,
        password_manager::RemoteActorCredentialSharingResult::kOtherError, 1);
    histogram_tester.ExpectUniqueSample(
        kRemoteActorCredentialSharingGeminiResultHistogram,
        password_manager::RemoteActorCredentialSharingResult::kOtherError, 1);
  }
  EXPECT_OCMOCK_VERIFY(mock_application);

  [mock_application stopMocking];
  FirstRun::RemoveSentinel();
  FirstRun::ClearStateForTesting();
}

// Tests that `openSelectedTabInMode:withUrlLoadParams:completion:` caches
// `remoteActorRequest` before `startupParameters` is cleared, consumes it once
// when handling the action, and resets any cached request when a subsequent
// tab opening has no `remoteActorRequest`.
TEST_F(SceneControllerTest,
       RemoteActorCredentialSharingConsumesAndResetsCachedRequest) {
  scene_controller_.simulateTabOpening = YES;
  id mock_scene_state = OCMPartialMock(scene_state_);
  OCMStub([mock_scene_state activationLevel])
      .andReturn(SceneActivationLevelForegroundActive);

  base::File::Error file_error;
  FirstRun::RemoveSentinel();
  FirstRun::CreateSentinel(&file_error);
  FirstRun::LoadSentinelInfo();
  FirstRun::ClearStateForTesting();

  MakePrimaryAccountAvailable("user@example.com");
  CoreAccountInfo primary_account = GetIdentityManager()->GetPrimaryAccountInfo(
      signin::ConsentLevel::kSignin);

  AppStartupParameters* startup_params = [[AppStartupParameters alloc]
       initWithExternalURL:GURL()
               completeURL:GURL()
           applicationMode:ApplicationModeForTabOpening::UNDETERMINED
      forceApplicationMode:NO];
  startup_params.postOpeningAction = REMOTE_ACTOR_CREDENTIAL_SHARING;
  RemoteActorRequest actor_request;
  actor_request.request.emplace();
  actor_request.request->set_task_id("task-cached");
  actor_request.request->set_gaia_id(primary_account.gaia.ToString());
  actor_request.request->set_domain("https://example.com");
  startup_params.remoteActorRequest = actor_request;
  [connection_information_ setStartupParameters:startup_params];

  // Clear `startupParameters` before the tab-opened completion runs so that
  // `handleRemoteActorCredentialSharing` relies on the cached request.
  id partial_scene_controller = OCMPartialMock(scene_controller_);
  OCMStub(
      [partial_scene_controller
          completionBlockForTriggeringAction:REMOTE_ACTOR_CREDENTIAL_SHARING])
      .andDo(^(NSInvocation* invocation) {
        [connection_information_ setStartupParameters:nil];
      })
      .andForwardToRealObject();

  OCMStub([partial_scene_controller
      dismissModalDialogsWithCompletion:[OCMArg invokeBlock]
                         dismissOmnibox:YES
                geminiDismissalBehavior:GeminiDismissalBehavior::kDefault]);

  [[[mock_scene_handler_ expect] ignoringNonObjectArgs]
      showRemoteActorCredentialBottomSheetWithRequest:*actor_request.request];

  [(id<TabOpening>)scene_controller_
      dismissModalsAndMaybeOpenSelectedTabInMode:ApplicationModeForTabOpening::
                                                     NORMAL
                               withUrlLoadParams:UrlLoadParams::InNewTab(GURL())
                                  dismissOmnibox:YES
                                      completion:nil];
  EXPECT_OCMOCK_VERIFY(mock_scene_handler_);

  // The cached request was consumed, so triggering the action again is a
  // no-op.
  [[[mock_scene_handler_ reject] ignoringNonObjectArgs]
      showRemoteActorCredentialBottomSheetWithRequest:*actor_request.request];
  ProceduralBlock action = [scene_controller_
      completionBlockForTriggeringAction:REMOTE_ACTOR_CREDENTIAL_SHARING];
  ASSERT_NE(action, nil);
  action();
  EXPECT_OCMOCK_VERIFY(mock_scene_handler_);

  // Opening a tab without a `remoteActorRequest` clears any previously cached
  // request.
  AppStartupParameters* empty_params = [[AppStartupParameters alloc]
       initWithExternalURL:GURL()
               completeURL:GURL()
           applicationMode:ApplicationModeForTabOpening::UNDETERMINED
      forceApplicationMode:NO];
  empty_params.remoteActorRequest = actor_request;
  [connection_information_ setStartupParameters:empty_params];
  [(id<TabOpening>)scene_controller_
      dismissModalsAndMaybeOpenSelectedTabInMode:ApplicationModeForTabOpening::
                                                     NORMAL
                               withUrlLoadParams:UrlLoadParams::InNewTab(GURL())
                                  dismissOmnibox:YES
                                      completion:nil];

  empty_params.remoteActorRequest = std::nullopt;
  [connection_information_ setStartupParameters:empty_params];
  [(id<TabOpening>)scene_controller_
      dismissModalsAndMaybeOpenSelectedTabInMode:ApplicationModeForTabOpening::
                                                     NORMAL
                               withUrlLoadParams:UrlLoadParams::InNewTab(GURL())
                                  dismissOmnibox:YES
                                      completion:nil];

  [[[mock_scene_handler_ reject] ignoringNonObjectArgs]
      showRemoteActorCredentialBottomSheetWithRequest:*actor_request.request];
  action();
  EXPECT_OCMOCK_VERIFY(mock_scene_handler_);
  [partial_scene_controller stopMocking];
  [mock_scene_state stopMocking];

  FirstRun::RemoveSentinel();
  FirstRun::ClearStateForTesting();
}

// Tests that `REMOTE_ACTOR_CREDENTIAL_SHARING` decrypts encrypted `payload` and
// `nonce` on a background thread without blocking the UI thread.
TEST_F(SceneControllerTest,
       RemoteActorCredentialSharingDecryptsOnBackgroundThread) {
  base::File::Error file_error;
  FirstRun::RemoveSentinel();
  FirstRun::CreateSentinel(&file_error);
  FirstRun::LoadSentinelInfo();
  FirstRun::ClearStateForTesting();

  ScopedRemoteActorKeychainAccessGroupOverrideForTesting keychain_override(nil);
  std::vector<uint8_t> key(32, 0xAB);
  ASSERT_TRUE(SetRemoteActorSharedSymmetricKeyForTesting(
      key, nil, kRemoteActorKeychainAccount, kRemoteActorKeychainService));

  MakePrimaryAccountAvailable("user@example.com");
  CoreAccountInfo primary_account = GetIdentityManager()->GetPrimaryAccountInfo(
      signin::ConsentLevel::kSignin);

  remote_actor::proto::RemoteActorPasswordUploadRequest proto_request;
  proto_request.set_task_id("task-async");
  proto_request.set_gaia_id(primary_account.gaia.ToString());
  proto_request.set_domain("example.com");

  std::optional<std::pair<std::string, std::string>> encrypted =
      CreateEncryptedRemoteActorPayloadForTesting(proto_request, key);
  ASSERT_TRUE(encrypted.has_value());

  AppStartupParameters* startup_params = [[AppStartupParameters alloc]
       initWithExternalURL:GURL()
               completeURL:GURL()
           applicationMode:ApplicationModeForTabOpening::UNDETERMINED
      forceApplicationMode:NO];
  RemoteActorRequest actor_request;
  actor_request.payload = encrypted->first;
  actor_request.nonce = encrypted->second;
  startup_params.remoteActorRequest = actor_request;
  [connection_information_ setStartupParameters:startup_params];

  [[[mock_scene_handler_ expect] ignoringNonObjectArgs]
      showRemoteActorCredentialBottomSheetWithRequest:proto_request];

  base::HistogramTester histogram_tester;
  ProceduralBlock action = [scene_controller_
      completionBlockForTriggeringAction:REMOTE_ACTOR_CREDENTIAL_SHARING];
  ASSERT_NE(action, nil);

  {
    base::ScopedDisallowBlocking disallow_blocking;
    action();
  }
  task_environment_.RunUntilIdle();

  EXPECT_OCMOCK_VERIFY(mock_scene_handler_);
  histogram_tester.ExpectUniqueSample(
      kRemoteActorRequestParsingResultHistogram,
      IOSRemoteActorRequestParsingResult::kSuccess, 1);
  histogram_tester.ExpectTotalCount(kRemoteActorPreconditionFailureHistogram,
                                    0);
  DeleteRemoteActorSharedSymmetricKeyForTesting(
      nil, kRemoteActorKeychainAccount, kRemoteActorKeychainService);
  FirstRun::RemoveSentinel();
  FirstRun::ClearStateForTesting();
}

// Tests that `dismissModalsAndMaybeOpenSelectedTabInMode:` uses
// `GeminiDismissalBehavior::kDefault` by default.
TEST_F(SceneControllerTest, TestDismissModalsForTabOpeningUsesDefaultGemini) {
  scene_controller_.simulateTabOpening = YES;

  OCMExpect([mock_scene_handler_
      dismissModalDialogsWithCompletion:[OCMArg any]
                         dismissOmnibox:YES
                       dismissSnackbars:YES
                geminiDismissalBehavior:GeminiDismissalBehavior::kDefault]);
  [scene_controller_
      dismissModalsAndMaybeOpenSelectedTabInMode:ApplicationModeForTabOpening::
                                                     NORMAL
                               withUrlLoadParams:UrlLoadParams::InNewTab(GURL(
                                                     "https://example.com"))
                                  dismissOmnibox:YES
                                      completion:nil];
  EXPECT_OCMOCK_VERIFY(mock_scene_handler_);
}

// Tests that `dismissModalsAndMaybeOpenSelectedTabInMode:` preserves Gemini
// (`GeminiDismissalBehavior::kNone`) when opening a tab with
// `START_GEMINI_AI_SUMMARIZATION`.
TEST_F(SceneControllerTest,
       TestDismissModalsForTabOpeningPreservesGeminiForSummarization) {
  scene_controller_.simulateTabOpening = YES;

  AppStartupParameters* startup_params = [[AppStartupParameters alloc]
       initWithExternalURL:GURL()
               completeURL:GURL()
           applicationMode:ApplicationModeForTabOpening::UNDETERMINED
      forceApplicationMode:NO];
  startup_params.postOpeningAction = START_GEMINI_AI_SUMMARIZATION;
  [connection_information_ setStartupParameters:startup_params];

  OCMExpect([mock_scene_handler_
      dismissModalDialogsWithCompletion:[OCMArg any]
                         dismissOmnibox:YES
                       dismissSnackbars:YES
                geminiDismissalBehavior:GeminiDismissalBehavior::kNone]);
  [scene_controller_
      dismissModalsAndMaybeOpenSelectedTabInMode:ApplicationModeForTabOpening::
                                                     NORMAL
                               withUrlLoadParams:UrlLoadParams::InNewTab(GURL(
                                                     "https://example.com"))
                                  dismissOmnibox:YES
                                      completion:nil];
  EXPECT_OCMOCK_VERIFY(mock_scene_handler_);
}

// Tests that `dismissModalsAndOpenMultipleTabsWithURLs:` uses
// `GeminiDismissalBehavior::kDefault` by default.
TEST_F(SceneControllerTest,
       TestDismissModalsAndOpenMultipleTabsUsesDefaultGemini) {
  std::vector<GURL> urls = {GURL("https://example.com")};

  OCMExpect([mock_scene_handler_
      dismissModalDialogsWithCompletion:[OCMArg any]
                         dismissOmnibox:YES
                       dismissSnackbars:YES
                geminiDismissalBehavior:GeminiDismissalBehavior::kDefault]);
  [scene_controller_ dismissModalsAndOpenMultipleTabsWithURLs:urls
                                              inIncognitoMode:NO
                                               dismissOmnibox:YES
                                                   completion:nil];
  EXPECT_OCMOCK_VERIFY(mock_scene_handler_);
}

// Tests that `REMOTE_ACTOR_CREDENTIAL_SHARING` records a decryption/parsing
// failure metric when background decryption fails (e.g., missing Keychain key).
TEST_F(SceneControllerTest,
       RemoteActorCredentialSharingRecordsDecryptionFailureMetric) {
  ScopedRemoteActorKeychainAccessGroupOverrideForTesting keychain_override(nil);
  DeleteRemoteActorSharedSymmetricKeyForTesting(
      nil, kRemoteActorKeychainAccount, kRemoteActorKeychainService);

  std::vector<uint8_t> key(32, 0xCD);
  remote_actor::proto::RemoteActorPasswordUploadRequest proto_request;
  proto_request.set_task_id("task-missing-key");
  proto_request.set_gaia_id("gaia-id");
  proto_request.set_domain("example.com");

  std::optional<std::pair<std::string, std::string>> encrypted =
      CreateEncryptedRemoteActorPayloadForTesting(proto_request, key);
  ASSERT_TRUE(encrypted.has_value());

  AppStartupParameters* startup_params = [[AppStartupParameters alloc]
       initWithExternalURL:GURL()
               completeURL:GURL()
           applicationMode:ApplicationModeForTabOpening::UNDETERMINED
      forceApplicationMode:NO];
  RemoteActorRequest actor_request;
  actor_request.payload = encrypted->first;
  actor_request.nonce = encrypted->second;
  startup_params.remoteActorRequest = actor_request;
  [connection_information_ setStartupParameters:startup_params];

  [[[mock_scene_handler_ reject] ignoringNonObjectArgs]
      showRemoteActorCredentialBottomSheetWithRequest:proto_request];

  base::HistogramTester histogram_tester;
  ProceduralBlock action = [scene_controller_
      completionBlockForTriggeringAction:REMOTE_ACTOR_CREDENTIAL_SHARING];
  ASSERT_NE(action, nil);
  action();
  task_environment_.RunUntilIdle();

  EXPECT_OCMOCK_VERIFY(mock_scene_handler_);
  histogram_tester.ExpectUniqueSample(
      kRemoteActorRequestParsingResultHistogram,
      IOSRemoteActorRequestParsingResult::kMissingKeyInKeychain, 1);
  histogram_tester.ExpectTotalCount(kRemoteActorPreconditionFailureHistogram,
                                    0);
  histogram_tester.ExpectTotalCount(
      kRemoteActorCredentialSharingResultHistogram, 0);
  histogram_tester.ExpectTotalCount(
      kRemoteActorCredentialSharingGeminiResultHistogram, 0);
}

// Tests that `REMOTE_ACTOR_CREDENTIAL_SHARING` records a presentation failure
// and opens the Gemini callback URL with FAILED / UPLOAD_FAILED when
// the browser is destroyed while decryption is in flight.
TEST_F(
    SceneControllerTest,
    RemoteActorCredentialSharingOpensCallbackWhenBrowserUnavailableAfterDecryption) {
  ScopedRemoteActorKeychainAccessGroupOverrideForTesting keychain_override(nil);
  std::vector<uint8_t> key(32, 0xEF);
  ASSERT_TRUE(SetRemoteActorSharedSymmetricKeyForTesting(
      key, nil, kRemoteActorKeychainAccount, kRemoteActorKeychainService));

  remote_actor::proto::RemoteActorPasswordUploadRequest proto_request;
  proto_request.set_task_id("task-no-browser");
  proto_request.set_gaia_id("gaia-id");
  proto_request.set_domain("example.com");

  std::optional<std::pair<std::string, std::string>> encrypted =
      CreateEncryptedRemoteActorPayloadForTesting(proto_request, key);
  ASSERT_TRUE(encrypted.has_value());

  AppStartupParameters* startup_params = [[AppStartupParameters alloc]
       initWithExternalURL:GURL()
               completeURL:GURL()
           applicationMode:ApplicationModeForTabOpening::UNDETERMINED
      forceApplicationMode:NO];
  RemoteActorRequest actor_request;
  actor_request.payload = encrypted->first;
  actor_request.nonce = encrypted->second;
  startup_params.remoteActorRequest = actor_request;
  [connection_information_ setStartupParameters:startup_params];

  id mock_application = OCMClassMock([UIApplication class]);
  OCMStub([mock_application sharedApplication]).andReturn(mock_application);
  NSURL* expected_failed_url = [NSURL
      URLWithString:[NSString stringWithFormat:
                                  @"%s?task_id=task-no-browser&status=FAILED&"
                                  @"reason=UPLOAD_FAILED",
                                  kRemoteActorGeminiCallbackBaseURL]];
  OCMExpect([mock_application openURL:expected_failed_url
                              options:@{}
                    completionHandler:[OCMArg any]]);

  base::HistogramTester histogram_tester;
  ProceduralBlock action = [scene_controller_
      completionBlockForTriggeringAction:REMOTE_ACTOR_CREDENTIAL_SHARING];
  ASSERT_NE(action, nil);
  action();
  scene_controller_.currentInterface = nil;
  scene_controller_.browser = nullptr;
  browser_.reset();
  task_environment_.RunUntilIdle();

  EXPECT_OCMOCK_VERIFY(mock_application);
  histogram_tester.ExpectUniqueSample(
      kRemoteActorRequestParsingResultHistogram,
      IOSRemoteActorRequestParsingResult::kSuccess, 1);
  histogram_tester.ExpectTotalCount(kRemoteActorPreconditionFailureHistogram,
                                    0);
  histogram_tester.ExpectUniqueSample(
      kRemoteActorCredentialSharingResultHistogram,
      password_manager::RemoteActorCredentialSharingResult::kOtherError, 1);
  histogram_tester.ExpectUniqueSample(
      kRemoteActorCredentialSharingGeminiResultHistogram,
      password_manager::RemoteActorCredentialSharingResult::kOtherError, 1);

  [mock_application stopMocking];
  DeleteRemoteActorSharedSymmetricKeyForTesting(
      nil, kRemoteActorKeychainAccount, kRemoteActorKeychainService);
}

// Tests that when `kRemoteActorCredentialSharingSaveNewCredential` is disabled,
// incoming requests with `new_credential_options` are ignored without calling
// `SceneCommands` or opening a Gemini callback URL.
TEST_F(SceneControllerTest,
       RemoteActorCredentialSharingIgnoresNewCredentialWhenSaveFlagDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      password_manager::features::
          kRemoteActorCredentialSharingSaveNewCredential);

  base::File::Error file_error;
  FirstRun::RemoveSentinel();
  FirstRun::CreateSentinel(&file_error);
  FirstRun::LoadSentinelInfo();
  FirstRun::ClearStateForTesting();

  MakePrimaryAccountAvailable("user@example.com");
  CoreAccountInfo primary_account = GetIdentityManager()->GetPrimaryAccountInfo(
      signin::ConsentLevel::kSignin);

  AppStartupParameters* startup_params = [[AppStartupParameters alloc]
       initWithExternalURL:GURL()
               completeURL:GURL()
           applicationMode:ApplicationModeForTabOpening::UNDETERMINED
      forceApplicationMode:NO];
  RemoteActorRequest actor_request;
  actor_request.request.emplace();
  actor_request.request->set_task_id("task-123");
  actor_request.request->set_gaia_id(primary_account.gaia.ToString());
  actor_request.request->set_domain("https://example.com");
  actor_request.request->mutable_new_credential_options()->set_username(
      "new_user@example.com");
  actor_request.request->mutable_new_credential_options()->set_password(
      "new_secret");
  startup_params.remoteActorRequest = actor_request;
  [connection_information_ setStartupParameters:startup_params];

  id mock_application = OCMClassMock([UIApplication class]);
  OCMStub([mock_application sharedApplication]).andReturn(mock_application);
  OCMReject([mock_application openURL:[OCMArg any]
                              options:[OCMArg any]
                    completionHandler:[OCMArg any]]);
  [[[mock_scene_handler_ reject] ignoringNonObjectArgs]
      showRemoteActorCredentialBottomSheetWithRequest:*actor_request.request];

  ProceduralBlock action = [scene_controller_
      completionBlockForTriggeringAction:REMOTE_ACTOR_CREDENTIAL_SHARING];
  ASSERT_NE(action, nil);
  action();

  EXPECT_OCMOCK_VERIFY(mock_scene_handler_);
  EXPECT_OCMOCK_VERIFY(mock_application);
  [mock_application stopMocking];
  FirstRun::RemoveSentinel();
  FirstRun::ClearStateForTesting();
}

// Tests that when `kRemoteActorCredentialSharingSaveNewCredential` is enabled,
// requests with `new_credential_options` dispatch `SceneCommands`.
TEST_F(SceneControllerTest,
       RemoteActorCredentialSharingDispatchesNewCredentialWhenSaveFlagEnabled) {
  base::test::ScopedFeatureList scoped_feature_list(
      password_manager::features::
          kRemoteActorCredentialSharingSaveNewCredential);

  base::File::Error file_error;
  FirstRun::RemoveSentinel();
  FirstRun::CreateSentinel(&file_error);
  FirstRun::LoadSentinelInfo();
  FirstRun::ClearStateForTesting();

  MakePrimaryAccountAvailable("user@example.com");
  CoreAccountInfo primary_account = GetIdentityManager()->GetPrimaryAccountInfo(
      signin::ConsentLevel::kSignin);

  AppStartupParameters* startup_params = [[AppStartupParameters alloc]
       initWithExternalURL:GURL()
               completeURL:GURL()
           applicationMode:ApplicationModeForTabOpening::UNDETERMINED
      forceApplicationMode:NO];
  RemoteActorRequest actor_request;
  actor_request.request.emplace();
  actor_request.request->set_task_id("task-123");
  actor_request.request->set_gaia_id(primary_account.gaia.ToString());
  actor_request.request->set_domain("https://example.com");
  actor_request.request->mutable_new_credential_options()->set_username(
      "new_user@example.com");
  actor_request.request->mutable_new_credential_options()->set_password(
      "new_secret");
  startup_params.remoteActorRequest = actor_request;
  [connection_information_ setStartupParameters:startup_params];

  id mock_application = OCMClassMock([UIApplication class]);
  OCMStub([mock_application sharedApplication]).andReturn(mock_application);
  OCMReject([mock_application openURL:[OCMArg any]
                              options:[OCMArg any]
                    completionHandler:[OCMArg any]]);
  [[[mock_scene_handler_ expect] ignoringNonObjectArgs]
      showRemoteActorCredentialBottomSheetWithRequest:*actor_request.request];

  ProceduralBlock action = [scene_controller_
      completionBlockForTriggeringAction:REMOTE_ACTOR_CREDENTIAL_SHARING];
  ASSERT_NE(action, nil);
  action();

  EXPECT_OCMOCK_VERIFY(mock_scene_handler_);
  EXPECT_OCMOCK_VERIFY(mock_application);
  [mock_application stopMocking];
  FirstRun::RemoveSentinel();
  FirstRun::ClearStateForTesting();
}

// Tests that disabling `kRemoteActorCredentialSharingSaveNewCredential` does
// not block existing-credential requests without `new_credential_options`.
TEST_F(
    SceneControllerTest,
    RemoteActorCredentialSharingDispatchesExistingCredentialWhenSaveFlagDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      password_manager::features::
          kRemoteActorCredentialSharingSaveNewCredential);

  base::File::Error file_error;
  FirstRun::RemoveSentinel();
  FirstRun::CreateSentinel(&file_error);
  FirstRun::LoadSentinelInfo();
  FirstRun::ClearStateForTesting();

  MakePrimaryAccountAvailable("user@example.com");
  CoreAccountInfo primary_account = GetIdentityManager()->GetPrimaryAccountInfo(
      signin::ConsentLevel::kSignin);

  AppStartupParameters* startup_params = [[AppStartupParameters alloc]
       initWithExternalURL:GURL()
               completeURL:GURL()
           applicationMode:ApplicationModeForTabOpening::UNDETERMINED
      forceApplicationMode:NO];
  RemoteActorRequest actor_request;
  actor_request.request.emplace();
  actor_request.request->set_task_id("task-123");
  actor_request.request->set_gaia_id(primary_account.gaia.ToString());
  actor_request.request->set_domain("https://example.com");
  startup_params.remoteActorRequest = actor_request;
  [connection_information_ setStartupParameters:startup_params];

  id mock_application = OCMClassMock([UIApplication class]);
  OCMStub([mock_application sharedApplication]).andReturn(mock_application);
  OCMReject([mock_application openURL:[OCMArg any]
                              options:[OCMArg any]
                    completionHandler:[OCMArg any]]);
  [[[mock_scene_handler_ expect] ignoringNonObjectArgs]
      showRemoteActorCredentialBottomSheetWithRequest:*actor_request.request];

  ProceduralBlock action = [scene_controller_
      completionBlockForTriggeringAction:REMOTE_ACTOR_CREDENTIAL_SHARING];
  ASSERT_NE(action, nil);
  action();

  EXPECT_OCMOCK_VERIFY(mock_scene_handler_);
  EXPECT_OCMOCK_VERIFY(mock_application);
  [mock_application stopMocking];
  FirstRun::RemoveSentinel();
  FirstRun::ClearStateForTesting();
}
}  // namespace
