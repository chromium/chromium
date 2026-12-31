// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/push_notification/model/push_notification_delegate.h"

#import <optional>
#import <utility>

#import "base/functional/callback.h"
#import "base/functional/callback_helpers.h"
#import "base/run_loop.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/scoped_run_loop_timeout.h"
#import "base/values.h"
#import "components/affiliations/core/browser/fake_affiliation_service.h"
#import "ios/chrome/app/application_delegate/app_state.h"
#import "ios/chrome/app/change_profile_commands.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/app/test/fake_change_profile_commands.h"
#import "ios/chrome/browser/affiliations/model/ios_chrome_affiliation_service_factory.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_password_check_manager_factory.h"
#import "ios/chrome/browser/push_notification/model/constants.h"
#import "ios/chrome/browser/push_notification/model/push_notification_client_id.h"
#import "ios/chrome/browser/push_notification/model/push_notification_client_manager.h"
#import "ios/chrome/browser/push_notification/model/push_notification_profile_service.h"
#import "ios/chrome/browser/push_notification/model/push_notification_profile_service_factory.h"
#import "ios/chrome/browser/push_notification/model/push_notification_service.h"
#import "ios/chrome/browser/push_notification/model/test_push_notification_client.h"
#import "ios/chrome/browser/safety_check/model/ios_chrome_safety_check_manager_factory.h"
#import "ios/chrome/browser/shared/coordinator/scene/test/fake_scene_state.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/browser_list.h"
#import "ios/chrome/browser/shared/model/browser/browser_list_factory.h"
#import "ios/chrome/browser/shared/model/browser/browser_provider_interface.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/profile_attributes_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/testing/scoped_block_swizzler.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

using base::test::ScopedRunLoopTimeout;

namespace {

constexpr char kLifecycleEventsHistogram[] =
    "IOS.PushNotification.LifecyleEvents";
constexpr char kIncomingNotificationProcessingTimeHistogram[] =
    "IOS.PushNotification.IncomingNotificationProcessingTime";
constexpr char kClientManagerAccessFailureHistogram[] =
    "IOS.PushNotification.ClientManagerAccessFailure";

}  // namespace

// Fake handler for `-[SettingsCommands
// showNotificationsSettingsAndHighlightClient:]`, since OCMock cannot box
// by-value `std::optional` arguments.
@interface FakeNotificationSettingsHandler : NSObject

// Whether `-showNotificationsSettingsAndHighlightClient:` has been invoked.
@property(nonatomic, readonly, getter=isCalled) BOOL called;

// The client ID passed to the most recent
// `-showNotificationsSettingsAndHighlightClient:` call.
@property(nonatomic, readonly) std::optional<PushNotificationClientId>
    highlightedClient;

// Records the invocation and `clientID`.
- (void)showNotificationsSettingsAndHighlightClient:
    (std::optional<PushNotificationClientId>)clientID;

@end

@implementation FakeNotificationSettingsHandler

- (instancetype)init {
  if ((self = [super init])) {
    // Initialize to a non-empty sentinel so tests asserting `std::nullopt`
    // verify the property was overwritten by the call.
    _highlightedClient = PushNotificationClientId::kTips;
  }
  return self;
}

- (void)showNotificationsSettingsAndHighlightClient:
    (std::optional<PushNotificationClientId>)clientID {
  _called = YES;
  _highlightedClient = clientID;
}

@end

// Test fixture for PushNotificationDelegate.
// class PushNotificationDelegateTest : public TestWithProfile {
class PushNotificationDelegateTest : public PlatformTest {
 protected:
  PushNotificationDelegateTest() {}

  ~PushNotificationDelegateTest() override {}

  void SetUp() override {
    app_state_ = [[AppState alloc] initWithStartupInformation:nil];
    [app_state_ startInitialization];
    profile_ = BuildProfile();
    scene_state_ = [[FakeSceneState alloc] initWithProfile:profile_];
    profile_state_ = [[ProfileState alloc] initWithAppState:app_state_];
    profile_state_.profile = profile_;
    [app_state_ profileStateCreated:profile_state_];
    scene_state_.profileState = profile_state_;
    [profile_state_ sceneStateConnected:scene_state_];

    CreateUserNotificationCenter();
    delegate_ = [[PushNotificationDelegate alloc]
              initWithAppState:app_state_
        userNotificationCenter:user_notification_center_];
    [app_state_ sceneStateConnected:scene_state_];
  }

  void TearDown() override {
    // Flush pending tasks before tearing down the scene and local state.
    task_environment_.RunUntilIdle();
    [app_state_ sceneStateDisconnected:scene_state_];
    [scene_state_ shutdown];
    profile_state_.profile = nullptr;
  }

  // Returns a mock `UNNotification` object with the given `identifier` and
  // optional `user_info`.
  id MockNotification(NSString* identifier, NSDictionary* user_info = nil) {
    UNMutableNotificationContent* content =
        [[UNMutableNotificationContent alloc] init];
    if (user_info) {
      content.userInfo = user_info;
    }
    UNNotificationRequest* request =
        [UNNotificationRequest requestWithIdentifier:identifier
                                             content:content
                                             trigger:nil];
    id mock_notification = OCMClassMock([UNNotification class]);
    OCMStub([mock_notification request]).andReturn(request);
    return mock_notification;
  }

  // Creates a mock UNUserNotificationCenter that returns an empty array for
  // getDeliveredNotificationsWithCompletionHandler.
  void CreateUserNotificationCenter() {
    user_notification_center_ = OCMClassMock([UNUserNotificationCenter class]);
    id block = ^(void (^completionHandler)(NSArray<UNNotification*>*)) {
      completionHandler(@[]);
      return YES;
    };
    OCMStub([user_notification_center_
        getDeliveredNotificationsWithCompletionHandler:
            [OCMArg checkWithBlock:block]]);

    // Swizzle `currentNotificationCenter` because there is other code besides
    // the PushNotificationDelegate that accesses it.
    UNUserNotificationCenter* (^swizzle_block)() =
        ^UNUserNotificationCenter*() {
          return user_notification_center_;
        };
    user_notification_center_swizzler_ = std::make_unique<ScopedBlockSwizzler>(
        [UNUserNotificationCenter class], @selector(currentNotificationCenter),
        swizzle_block);
  }

  // Builds a TestProfileIOS with all the required factories.
  TestProfileIOS* BuildProfile() {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        IOSChromeAffiliationServiceFactory::GetInstance(),
        base::BindOnce(
            &std::make_unique<affiliations::FakeAffiliationService>));
    builder.AddTestingFactory(
        IOSChromePasswordCheckManagerFactory::GetInstance(),
        IOSChromePasswordCheckManagerFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        IOSChromeSafetyCheckManagerFactory::GetInstance(),
        IOSChromeSafetyCheckManagerFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        PushNotificationProfileServiceFactory::GetInstance(),
        PushNotificationProfileServiceFactory::GetDefaultFactory());
    return profile_manager_.AddProfileWithBuilder(std::move(builder));
  }

  // Creates a TestBrowser object and adds it to the Profile's BrowserList.
  void CreateBrowser() {
    browser_ = std::make_unique<TestBrowser>(profile_, scene_state_);
    BrowserList* browser_list = BrowserListFactory::GetForProfile(profile_);
    browser_list->AddBrowser(browser_.get());
  }

  // Advances the AppState's initStage to `kFinal`.
  void SimulateAppStateFinal() {
    while (app_state_.initStage != AppInitStage::kFinal) {
      [app_state_ queueTransitionToNextInitStage];
    }
    EXPECT_EQ(app_state_.initStage, AppInitStage::kFinal);
  }

  // Advances the ProfileState's initStage to `kFinal`.
  void SimulateProfileStateFinal() {
    while (profile_state_.initStage != ProfileInitStage::kFinal) {
      [profile_state_ queueTransitionToNextInitStage];
    }
    EXPECT_EQ(profile_state_.initStage, ProfileInitStage::kFinal);
  }

  // Creates a browser, advances AppState and ProfileState to `kFinal`, and
  // activates `scene_state_` in the foreground.
  void ActivateForegroundScene() {
    CreateBrowser();
    SimulateAppStateFinal();
    scene_state_.activationLevel = SceneActivationLevelForegroundActive;
    SimulateProfileStateFinal();
  }

  // Waits for any blocks already scheduled on the main GCD queue (such as
  // `-appDidEnterForeground:`'s `dispatch_async`) to finish in FIFO order.
  void WaitForMainQueueDispatch() {
    base::RunLoop run_loop;
    dispatch_async(dispatch_get_main_queue(),
                   base::CallbackToBlock(run_loop.QuitClosure()));
    run_loop.Run();
  }

  // Replaces the profile's `kContent` client with a
  // `TestPushNotificationClient` so tests can observe
  // `OnSceneActiveForegroundBrowserReady()` calls.
  TestPushNotificationClient* RegisterTestClient() {
    PushNotificationClientManager* client_manager =
        PushNotificationProfileServiceFactory::GetForProfile(profile_)
            ->GetPushNotificationClientManager();
    client_manager->RemovePushNotificationClient(
        PushNotificationClientId::kContent);
    auto client = std::make_unique<TestPushNotificationClient>(
        static_cast<size_t>(PushNotificationClientId::kContent));
    TestPushNotificationClient* test_client = client.get();
    client_manager->AddPushNotificationClient(std::move(client));
    return test_client;
  }

  // Registers `scene_handler`, `settings_handler`, and `fake_settings_handler`
  // on `scene_state_`'s main browser `CommandDispatcher`. Callers must retain
  // all three handlers because `CommandDispatcher` stores weak references.
  void RegisterNotificationSettingsHandlers(
      id<SceneCommands> scene_handler,
      id<SettingsCommands> settings_handler,
      FakeNotificationSettingsHandler* fake_settings_handler) {
    CommandDispatcher* dispatcher = scene_state_.browserProviderInterface
                                        .mainBrowser->GetCommandDispatcher();
    [dispatcher startDispatchingToTarget:scene_handler
                             forProtocol:@protocol(SceneCommands)];
    // `CommandDispatcher` requires full protocol coverage and rejects duplicate
    // selector registration, so register the protocol mock first, unregister
    // the single selector with a `std::optional` argument, and route it to the
    // fake.
    [dispatcher startDispatchingToTarget:settings_handler
                             forProtocol:@protocol(SettingsCommands)];
    [dispatcher stopDispatchingForSelector:
                    @selector(showNotificationsSettingsAndHighlightClient:)];
    [dispatcher
        startDispatchingToTarget:fake_settings_handler
                     forSelector:
                         @selector(
                             showNotificationsSettingsAndHighlightClient:)];
  }

  // Marks `profile_` as signed in with cached notification permissions so
  // `-applicationDidRegisterWithAPNS:profile:` does not return early.
  void SignInProfileForAPNSRegistration() {
    profile_manager_.GetProfileAttributesStorage()
        ->UpdateAttributesForProfileWithName(
            profile_->GetProfileName(),
            base::BindOnce([](ProfileAttributesIOS& attr) {
              attr.SetAuthenticationInfo(GaiaId("12345"), "test@example.com");
              // `ProfileAttributesIOS` drops empty dicts, so populate one
              // entry to keep the cached permissions map non-empty.
              attr.SetNotificationPermissions(
                  base::DictValue().Set(kCommerceNotificationKey, true));
            }));
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  AppState* app_state_;
  FakeSceneState* scene_state_;
  ProfileState* profile_state_;
  UNUserNotificationCenter* user_notification_center_;
  std::unique_ptr<ScopedBlockSwizzler> user_notification_center_swizzler_;
  PushNotificationDelegate* delegate_;
};

// Tests that willPresentNotification runs after the app is foreground active
// in order to avoid crashing because something is not fully loaded yet.
TEST_F(PushNotificationDelegateTest, WillPresentNotification) {
  ScopedRunLoopTimeout scoped_timeout(FROM_HERE, base::Seconds(5));
  __block bool completion_handler_called = false;
  base::RunLoop run_loop;
  base::RepeatingClosure quit = run_loop.QuitClosure();
  UNNotification* notification = MockNotification(@"identifier");

  // Call willPresentNotification: before the app is fully initialized.
  // The completion handler should be queued.
  [delegate_
       userNotificationCenter:user_notification_center_
      willPresentNotification:notification
        withCompletionHandler:^(UNNotificationPresentationOptions options) {
          completion_handler_called = true;
          std::move(quit).Run();
        }];

  // The handler should not have been called yet.
  EXPECT_FALSE(completion_handler_called);

  // Simulate the AppState and ProfileState going to final, and SceneState
  // foreground active.
  CreateBrowser();
  SimulateAppStateFinal();
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  SimulateProfileStateFinal();

  // Wait for the completion block to run.
  run_loop.Run();
  EXPECT_TRUE(completion_handler_called);
}

// Tests that when the notification response doesn't contain a direct profile
// name but contains a Chime Gaia ID, the delegate maps it to the corresponding
// profile name and calls the ChangeProfileCommands handler.
TEST_F(PushNotificationDelegateTest,
       HandleNotificationResponseWithChimeGaiaID) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kContentPushNotifications);

  // Assign Gaia ID "12345" to the test profile.
  profile_manager_.GetProfileAttributesStorage()
      ->UpdateAttributesForProfileWithName(
          profile_->GetProfileName(),
          base::BindOnce([](ProfileAttributesIOS& attr) {
            ProfileAttributesIOS::GaiaIdSet gaia_ids;
            gaia_ids.insert(GaiaId("12345"));
            attr.SetAttachedGaiaIds(gaia_ids);
          }));

  // Setup the fake ChangeProfileCommands handler.
  FakeChangeProfileCommands* fake_handler =
      [[FakeChangeProfileCommands alloc] init];
  [app_state_.appCommandDispatcher
      startDispatchingToTarget:fake_handler
                   forProtocol:@protocol(ChangeProfileCommands)];

  // Create a mock UNNotificationResponse with nested Chime payload holding
  // target user's Gaia ID.
  UNMutableNotificationContent* content =
      [[UNMutableNotificationContent alloc] init];
  content.userInfo = @{@"$" : @{@"u" : @"12345"}};
  UNNotificationRequest* request =
      [UNNotificationRequest requestWithIdentifier:@"identifier"
                                           content:content
                                           trigger:nil];
  id mock_response = OCMClassMock([UNNotificationResponse class]);
  id mock_notification = OCMClassMock([UNNotification class]);
  OCMStub([mock_response notification]).andReturn(mock_notification);
  OCMStub([mock_notification request]).andReturn(request);

  // Set the scene activation level to foreground active.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  CreateBrowser();
  SimulateAppStateFinal();
  SimulateProfileStateFinal();

  // Stub foregroundActiveScene on the delegate to return our scene_state_.
  id mock_delegate = OCMPartialMock(delegate_);
  OCMStub([mock_delegate foregroundActiveScene]).andReturn(scene_state_);

  // Trigger the delegate's didReceiveNotificationResponse method.
  [mock_delegate userNotificationCenter:user_notification_center_
         didReceiveNotificationResponse:mock_response
                  withCompletionHandler:^{
                  }];

  // Verify that changeProfile was called on the fake handler with the mapped
  // profile name.
  const ChangeProfileParams expected_params{
      profile_->GetProfileName(), scene_state_,
      ChangeProfileReason::kHandlePushNotification};
  EXPECT_EQ(fake_handler.lastChangeProfileParams, expected_params);
  ASSERT_TRUE(fake_handler.hasContinuation);
  [fake_handler runContinuationForSceneState:scene_state_];
  [fake_handler shutdown];
  [mock_delegate stopMocking];
}

// Tests that queued blocks are preserved if the scene leaves foreground before
// the async dispatch runs, and execute on the next foreground-active
// transition.
TEST_F(PushNotificationDelegateTest,
       QueuedBlocksPreservedWhenSceneLeavesForegroundBeforeDispatch) {
  __block bool completion_handler_called = false;
  UNNotification* notification = MockNotification(@"identifier");

  [delegate_
       userNotificationCenter:user_notification_center_
      willPresentNotification:notification
        withCompletionHandler:^(UNNotificationPresentationOptions options) {
          completion_handler_called = true;
        }];

  ActivateForegroundScene();

  // Drop the scene below foreground active before the async block executes.
  scene_state_.activationLevel = SceneActivationLevelForegroundInactive;
  WaitForMainQueueDispatch();
  EXPECT_FALSE(completion_handler_called);

  // Re-entering foreground active executes the preserved block.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  WaitForMainQueueDispatch();
  EXPECT_TRUE(completion_handler_called);
}

// Tests that if a queued block deactivates the scene, remaining queued blocks
// are preserved and the profile client manager is not notified until the next
// foreground-active transition.
TEST_F(PushNotificationDelegateTest,
       QueuedBlockDeactivationPreservesRemainingBlocksAndSkipsManagerNotify) {
  TestPushNotificationClient* test_client = RegisterTestClient();

  __block bool first_block_called = false;
  __block bool second_block_called = false;
  FakeSceneState* scene_state = scene_state_;
  UNNotification* first_notification = MockNotification(@"first");
  UNNotification* second_notification = MockNotification(@"second");

  [delegate_
       userNotificationCenter:user_notification_center_
      willPresentNotification:first_notification
        withCompletionHandler:^(UNNotificationPresentationOptions options) {
          first_block_called = true;
          scene_state.activationLevel = SceneActivationLevelForegroundInactive;
        }];
  [delegate_
       userNotificationCenter:user_notification_center_
      willPresentNotification:second_notification
        withCompletionHandler:^(UNNotificationPresentationOptions options) {
          second_block_called = true;
        }];

  ActivateForegroundScene();
  WaitForMainQueueDispatch();
  EXPECT_TRUE(first_block_called);
  EXPECT_FALSE(second_block_called);
  EXPECT_FALSE(test_client->IsBrowserReady());

  // Re-entering foreground active runs the remaining block and notifies the
  // profile client manager.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  WaitForMainQueueDispatch();
  EXPECT_TRUE(second_block_called);
  EXPECT_TRUE(test_client->IsBrowserReady());
}

// Tests that the profile client manager is not notified if the scene leaves
// foreground before the async dispatch runs when no blocks are queued.
TEST_F(PushNotificationDelegateTest,
       SkipsManagerNotifyWhenSceneLeavesForegroundBeforeDispatch) {
  TestPushNotificationClient* test_client = RegisterTestClient();

  ActivateForegroundScene();

  // Drop the scene below foreground active before the async block executes.
  scene_state_.activationLevel = SceneActivationLevelForegroundInactive;
  WaitForMainQueueDispatch();
  EXPECT_FALSE(test_client->IsBrowserReady());

  // Re-entering foreground active notifies the profile client manager.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  WaitForMainQueueDispatch();
  EXPECT_TRUE(test_client->IsBrowserReady());
}

// Tests that if the last queued block deactivates the scene, the profile client
// manager is not notified until the next foreground-active transition.
TEST_F(PushNotificationDelegateTest,
       LastQueuedBlockDeactivationSkipsManagerNotify) {
  TestPushNotificationClient* test_client = RegisterTestClient();

  __block bool block_called = false;
  FakeSceneState* scene_state = scene_state_;
  UNNotification* notification = MockNotification(@"identifier");

  [delegate_
       userNotificationCenter:user_notification_center_
      willPresentNotification:notification
        withCompletionHandler:^(UNNotificationPresentationOptions options) {
          block_called = true;
          scene_state.activationLevel = SceneActivationLevelForegroundInactive;
        }];

  ActivateForegroundScene();
  WaitForMainQueueDispatch();
  EXPECT_TRUE(block_called);
  EXPECT_FALSE(test_client->IsBrowserReady());

  // Re-entering foreground active notifies the profile client manager.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  WaitForMainQueueDispatch();
  EXPECT_TRUE(test_client->IsBrowserReady());
}

// Tests that incoming remote notifications are ignored with NoData before
// browser objects for background handlers are initialized, and processed once
// that init stage is reached.
TEST_F(PushNotificationDelegateTest,
       IncomingRemoteNotificationIgnoredBeforeBrowserObjectsInitialized) {
  TestPushNotificationClient* test_client = RegisterTestClient();
  test_client->SetBackgroundFetchResult(UIBackgroundFetchResultNewData);

  NSDictionary* user_info = @{
    kOriginatingProfileNameKey :
        base::SysUTF8ToNSString(profile_->GetProfileName()),
    kSerializedChimePayloadKey :
        @{kChimeNotificationClientIdKey : @"chime:content_push_notify"},
  };

  base::HistogramTester histogram_tester;
  while (app_state_.initStage <
         AppInitStage::kBrowserObjectsForBackgroundHandlers) {
    __block bool completion_called = false;
    __block UIBackgroundFetchResult fetch_result =
        UIBackgroundFetchResultFailed;
    [delegate_ applicationWillProcessIncomingRemoteNotification:user_info
                                         fetchCompletionHandler:^(
                                             UIBackgroundFetchResult result) {
                                           completion_called = true;
                                           fetch_result = result;
                                         }];
    EXPECT_TRUE(completion_called);
    EXPECT_EQ(fetch_result, UIBackgroundFetchResultNoData);

    // A nil completion handler should also be safely ignored.
    [delegate_ applicationWillProcessIncomingRemoteNotification:user_info
                                         fetchCompletionHandler:nil];

    [app_state_ queueTransitionToNextInitStage];
  }

  histogram_tester.ExpectTotalCount(kLifecycleEventsHistogram, 0);
  histogram_tester.ExpectTotalCount(
      kIncomingNotificationProcessingTimeHistogram, 0);

  ASSERT_EQ(app_state_.initStage,
            AppInitStage::kBrowserObjectsForBackgroundHandlers);
  __block bool completion_called = false;
  __block UIBackgroundFetchResult fetch_result = UIBackgroundFetchResultNoData;
  [delegate_ applicationWillProcessIncomingRemoteNotification:user_info
                                       fetchCompletionHandler:^(
                                           UIBackgroundFetchResult result) {
                                         completion_called = true;
                                         fetch_result = result;
                                       }];
  EXPECT_TRUE(completion_called);
  EXPECT_EQ(fetch_result, UIBackgroundFetchResultNewData);
  histogram_tester.ExpectTotalCount(kLifecycleEventsHistogram, 1);
  histogram_tester.ExpectTotalCount(
      kIncomingNotificationProcessingTimeHistogram, 1);
}

// Tests that `openSettingsForNotification:` defers profile lookup until the app
// is foreground active so it does not access `ApplicationContext` or
// `ProfileManager` during early startup.
TEST_F(PushNotificationDelegateTest,
       OpenSettingsForNotificationDefersProfileLookupUntilForeground) {
  UNNotification* notification =
      MockNotification(@"identifier", @{kOriginatingGaiaIDKey : @"12345"});

  base::HistogramTester histogram_tester;
  [delegate_ userNotificationCenter:user_notification_center_
        openSettingsForNotification:notification];

  // Profile lookup must not have run before foregrounding.
  histogram_tester.ExpectTotalCount(kClientManagerAccessFailureHistogram, 0);

  // Populate the Gaia ID mapping and transition the app to foreground active.
  profile_manager_.GetProfileAttributesStorage()
      ->UpdateAttributesForProfileWithName(
          profile_->GetProfileName(),
          base::BindOnce([](ProfileAttributesIOS& attributes) {
            attributes.SetAttachedGaiaIds({GaiaId("12345")});
          }));

  FakeChangeProfileCommands* fake_handler =
      [[FakeChangeProfileCommands alloc] init];
  [app_state_.appCommandDispatcher
      startDispatchingToTarget:fake_handler
                   forProtocol:@protocol(ChangeProfileCommands)];

  ActivateForegroundScene();
  WaitForMainQueueDispatch();

  const ChangeProfileParams expected_params{
      profile_->GetProfileName(), scene_state_,
      ChangeProfileReason::kHandlePushNotification};
  EXPECT_EQ(fake_handler.lastChangeProfileParams, expected_params);
  EXPECT_TRUE(fake_handler.hasContinuation);
  histogram_tester.ExpectTotalCount(kClientManagerAccessFailureHistogram, 0);

  [fake_handler shutdown];
}

// Tests that `openSettingsForNotification:nil` skips profile lookup and opens
// notification settings without highlighting a client once foreground active.
TEST_F(PushNotificationDelegateTest,
       OpenSettingsForNilNotificationSkipsProfileLookup) {
  id mock_scene_handler = OCMStrictProtocolMock(@protocol(SceneCommands));
  OCMExpect([mock_scene_handler
      prepareToPresentModalWithSnackbarDismissal:YES
                                      completion:[OCMArg invokeBlock]]);
  id mock_settings_handler = OCMStrictProtocolMock(@protocol(SettingsCommands));
  FakeNotificationSettingsHandler* fake_settings_handler =
      [[FakeNotificationSettingsHandler alloc] init];
  RegisterNotificationSettingsHandlers(
      mock_scene_handler, mock_settings_handler, fake_settings_handler);

  base::HistogramTester histogram_tester;
  [delegate_ userNotificationCenter:user_notification_center_
        openSettingsForNotification:nil];
  EXPECT_FALSE(fake_settings_handler.called);
  histogram_tester.ExpectTotalCount(kClientManagerAccessFailureHistogram, 0);

  ActivateForegroundScene();
  WaitForMainQueueDispatch();

  EXPECT_TRUE(fake_settings_handler.called);
  EXPECT_FALSE(fake_settings_handler.highlightedClient.has_value());
  histogram_tester.ExpectTotalCount(kClientManagerAccessFailureHistogram, 0);
  EXPECT_OCMOCK_VERIFY(mock_scene_handler);
  EXPECT_OCMOCK_VERIFY(mock_settings_handler);
}

// Tests that `openSettingsForNotification:` with a non-nil notification whose
// originating profile cannot be resolved defers lookup until foreground active
// and falls through to open settings highlighting the matching client.
TEST_F(PushNotificationDelegateTest,
       OpenSettingsForUnresolvedProfileNotificationHighlightsClient) {
  RegisterTestClient();

  id mock_scene_handler = OCMStrictProtocolMock(@protocol(SceneCommands));
  OCMExpect([mock_scene_handler
      prepareToPresentModalWithSnackbarDismissal:YES
                                      completion:[OCMArg invokeBlock]]);
  id mock_settings_handler = OCMStrictProtocolMock(@protocol(SettingsCommands));
  FakeNotificationSettingsHandler* fake_settings_handler =
      [[FakeNotificationSettingsHandler alloc] init];
  RegisterNotificationSettingsHandlers(
      mock_scene_handler, mock_settings_handler, fake_settings_handler);

  UNNotification* notification = MockNotification(
      @"identifier", @{
        kSerializedChimePayloadKey :
            @{kChimeNotificationClientIdKey : @"chime:content_push_notify"},
      });

  base::HistogramTester histogram_tester;
  [delegate_ userNotificationCenter:user_notification_center_
        openSettingsForNotification:notification];
  EXPECT_FALSE(fake_settings_handler.called);
  histogram_tester.ExpectTotalCount(kClientManagerAccessFailureHistogram, 0);

  ActivateForegroundScene();
  WaitForMainQueueDispatch();

  EXPECT_TRUE(fake_settings_handler.called);
  EXPECT_EQ(fake_settings_handler.highlightedClient,
            PushNotificationClientId::kContent);
  histogram_tester.ExpectUniqueSample(
      kClientManagerAccessFailureHistogram,
      PushNotificationClientManagerFailurePoint::
          kGetProfileNameMissingOrEmptyGaiaID,
      1);
  EXPECT_OCMOCK_VERIFY(mock_scene_handler);
  EXPECT_OCMOCK_VERIFY(mock_settings_handler);
}

// Tests that wrong-typed profile name, Gaia ID, and Chime routing fields don't
// crash and don't request a profile switch.
TEST_F(PushNotificationDelegateTest,
       HandleNotificationResponseWithWrongTypedRoutingFields) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kContentPushNotifications);

  FakeChangeProfileCommands* fake_handler =
      [[FakeChangeProfileCommands alloc] init];
  [app_state_.appCommandDispatcher
      startDispatchingToTarget:fake_handler
                   forProtocol:@protocol(ChangeProfileCommands)];

  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  CreateBrowser();
  SimulateAppStateFinal();
  SimulateProfileStateFinal();

  id mock_delegate = OCMPartialMock(delegate_);
  OCMStub([mock_delegate foregroundActiveScene]).andReturn(scene_state_);

  NSArray<NSDictionary*>* payloads = @[
    @{@"originating_profile_name" : @42},
    @{@"SenderGaiaId" : @[ @"12345" ]},
    @{@"SenderGaiaId" : [NSNull null], @"$" : @"not_a_dictionary"},
  ];
  for (NSDictionary* payload in payloads) {
    UNMutableNotificationContent* content =
        [[UNMutableNotificationContent alloc] init];
    content.userInfo = payload;
    UNNotificationRequest* request =
        [UNNotificationRequest requestWithIdentifier:@"identifier"
                                             content:content
                                             trigger:nil];
    id mock_response = OCMClassMock([UNNotificationResponse class]);
    id mock_notification = OCMClassMock([UNNotification class]);
    OCMStub([mock_response notification]).andReturn(mock_notification);
    OCMStub([mock_notification request]).andReturn(request);

    [mock_delegate userNotificationCenter:user_notification_center_
           didReceiveNotificationResponse:mock_response
                    withCompletionHandler:^{
                    }];
    EXPECT_FALSE(fake_handler.lastChangeProfileParams.has_value())
        << base::SysNSStringToUTF8(payload.description);
  }

  [fake_handler shutdown];
  [mock_delegate stopMocking];
}

// Tests that the Actionable Notification categories of the per-profile and
// app-wide client managers are registered with iOS together in a single
// `setNotificationCategories:` call.
TEST_F(PushNotificationDelegateTest,
       RegistersProfileAndAppWideCategoriesInSingleCall) {
  SignInProfileForAPNSRegistration();

  // Use a synthetic ID past `kMaxValue` so the test clients never collide with
  // any production `PushNotificationClientId`.
  constexpr PushNotificationClientId kTestClientId =
      static_cast<PushNotificationClientId>(
          static_cast<int>(PushNotificationClientId::kMaxValue) + 1);

  PushNotificationClientManager* profile_client_manager =
      PushNotificationProfileServiceFactory::GetForProfile(profile_)
          ->GetPushNotificationClientManager();
  ASSERT_TRUE(profile_client_manager);
  PushNotificationClientManager* app_wide_client_manager =
      GetApplicationContext()
          ->GetPushNotificationService()
          ->GetPushNotificationClientManager();
  ASSERT_TRUE(app_wide_client_manager);

  auto profile_client = std::make_unique<TestPushNotificationClient>(
      static_cast<size_t>(kTestClientId));
  profile_client->SetActionableNotificationCategories(@[
    [UNNotificationCategory
        categoryWithIdentifier:@"ProfileCategory"
                       actions:@[]
             intentIdentifiers:@[]
                       options:UNNotificationCategoryOptionCustomDismissAction]
  ]);
  profile_client_manager->AddPushNotificationClient(std::move(profile_client));

  auto app_wide_client = std::make_unique<TestPushNotificationClient>(
      static_cast<size_t>(kTestClientId));
  app_wide_client->SetActionableNotificationCategories(
      @[ [UNNotificationCategory
          categoryWithIdentifier:@"AppWideCategory"
                         actions:@[]
               intentIdentifiers:@[]
                         options:UNNotificationCategoryOptionNone] ]);
  app_wide_client_manager->AddPushNotificationClient(
      std::move(app_wide_client));
  // The app-wide client manager outlives this test, so remove the test client
  // even if an assertion fails early.
  base::ScopedClosureRunner cleanup_app_wide_client(base::BindOnce(
      [](PushNotificationClientManager* manager,
         PushNotificationClientId client_id) {
        manager->RemovePushNotificationClient(client_id);
      },
      app_wide_client_manager, kTestClientId));

  // The registered set must contain every category of both managers,
  // including the production clients' categories, and preserve options such as
  // `UNNotificationCategoryOptionCustomDismissAction`.
  NSMutableSet<NSString*>* expected_identifiers = [NSMutableSet set];
  for (UNNotificationCategory* category in profile_client_manager
           ->GetActionableNotificationCategories()) {
    [expected_identifiers addObject:category.identifier];
  }
  for (UNNotificationCategory* category in app_wide_client_manager
           ->GetActionableNotificationCategories()) {
    [expected_identifiers addObject:category.identifier];
  }
  EXPECT_TRUE([expected_identifiers containsObject:@"ProfileCategory"]);
  EXPECT_TRUE([expected_identifiers containsObject:@"AppWideCategory"]);
  NSSet<NSString*>* expected = [expected_identifiers copy];

  id check_categories =
      [OCMArg checkWithBlock:^BOOL(NSSet<UNNotificationCategory*>* categories) {
        NSMutableSet<NSString*>* registered_identifiers = [NSMutableSet set];
        UNNotificationCategory* registered_profile_category = nil;
        for (UNNotificationCategory* category in categories) {
          [registered_identifiers addObject:category.identifier];
          if ([category.identifier isEqualToString:@"ProfileCategory"]) {
            registered_profile_category = category;
          }
        }
        EXPECT_NSEQ(expected, registered_identifiers);
        EXPECT_NE(nil, registered_profile_category);
        EXPECT_TRUE(registered_profile_category.options &
                    UNNotificationCategoryOptionCustomDismissAction);
        return YES;
      }];
  OCMExpect(
      [user_notification_center_ setNotificationCategories:check_categories]);
  // Reject any second call so a duplicate registration cannot wipe the first.
  OCMReject([user_notification_center_ setNotificationCategories:OCMOCK_ANY]);

  [delegate_ applicationDidRegisterWithAPNS:[NSData data] profile:profile_];

  EXPECT_OCMOCK_VERIFY((id)user_notification_center_);
}

// Tests that category registration is skipped when `profile` is null (e.g. cold
// start before a profile has loaded), so persisted per-profile categories are
// not wiped out with an incomplete set.
TEST_F(PushNotificationDelegateTest,
       SkipsCategoryRegistrationWhenProfileIsNull) {
  SignInProfileForAPNSRegistration();
  base::HistogramTester histogram_tester;
  OCMReject([user_notification_center_ setNotificationCategories:OCMOCK_ANY]);

  [delegate_ applicationDidRegisterWithAPNS:[NSData data] profile:nullptr];

  histogram_tester.ExpectBucketCount(
      kClientManagerAccessFailureHistogram,
      PushNotificationClientManagerFailurePoint::kDidRegisterWithAPNS, 1);
  EXPECT_OCMOCK_VERIFY((id)user_notification_center_);
}
