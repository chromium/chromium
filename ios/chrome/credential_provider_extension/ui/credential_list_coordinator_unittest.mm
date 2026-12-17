// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/credential_provider_extension/ui/credential_list_coordinator.h"

#import "base/apple/foundation_util.h"
#import "base/test/ios/wait_util.h"
#import "base/test/task_environment.h"
#import "ios/chrome/common/credential_provider/archivable_credential.h"
#import "ios/chrome/common/credential_provider/archivable_credential_test_util.h"
#import "ios/chrome/common/credential_provider/mock_credential_store.h"
#import "ios/chrome/common/ui/reauthentication/fake_reauthentication_module.h"
#import "ios/chrome/credential_provider_extension/reauthentication_handler.h"
#import "ios/chrome/credential_provider_extension/ui/credential_details_consumer.h"
#import "ios/chrome/credential_provider_extension/ui/credential_details_view_controller.h"
#import "ios/chrome/credential_provider_extension/ui/credential_list_ui_handler.h"
#import "ios/chrome/credential_provider_extension/ui/empty_credentials_view_controller.h"
#import "ios/chrome/credential_provider_extension/ui/mock_credential_response_handler.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

namespace {

using base::test::ios::kWaitForFileOperationTimeout;
using base::test::ios::WaitUntilConditionOrTimeout;

ArchivableCredential* TestPasswordCredential() {
  return [[ArchivableCredential alloc] initWithFavicon:nil
                                                  gaia:nil
                                              password:@"qwerty123"
                                                  rank:1
                                      recordIdentifier:@"recordIdentifier"
                                     serviceIdentifier:@"http://www.example.com"
                                           serviceName:nil
                              registryControlledDomain:@"example.com"
                                              username:@"username_value"
                                                  note:@"note"
                                          lastUsedTime:0];
}

}  // namespace

namespace credential_provider_extension {

class CredentialListCoordinatorTest : public PlatformTest {
 public:
  void SetUp() override;
  void TearDown() override;
};

void CredentialListCoordinatorTest::SetUp() {}

void CredentialListCoordinatorTest::TearDown() {}

// Tests that a user selecting a credential will trigger the appropriate
// function in the CredentialResponseHandler.
TEST_F(CredentialListCoordinatorTest, CredentialResponseHandler) {
  base::test::SingleThreadTaskEnvironment task_environment;

  FakeReauthenticationModule* reauthenticationModule =
      [[FakeReauthenticationModule alloc] init];
  reauthenticationModule.canAttemptWithBiometrics = YES;
  reauthenticationModule.canAttempt = YES;
  reauthenticationModule.expectedResult = ReauthenticationResult::kSuccess;

  ReauthenticationHandler* reauthenticationHandler =
      [[ReauthenticationHandler alloc]
          initWithReauthenticationModule:reauthenticationModule];

  MockCredentialResponseHandler* credentialResponseHandler =
      [[MockCredentialResponseHandler alloc] init];

  CredentialListCoordinator* credentialListCoordinator =
      [[CredentialListCoordinator alloc]
          initWithBaseViewController:nil
                     credentialStore:nil
                  serviceIdentifiers:nil
             reauthenticationHandler:reauthenticationHandler
           credentialResponseHandler:credentialResponseHandler];
  EXPECT_TRUE([credentialListCoordinator
      conformsToProtocol:@protocol(CredentialListUIHandler)]);
  id<CredentialListUIHandler> credentialListUIHandler =
      (id<CredentialListUIHandler>)credentialListCoordinator;

  __block BOOL blockWaitCompleted = NO;
  credentialResponseHandler.receivedCredentialBlock = ^() {
    blockWaitCompleted = YES;
  };

  id<Credential> credential = TestPasswordCredential();
  [credentialListUIHandler userSelectedCredential:credential];
  EXPECT_TRUE(
      WaitUntilConditionOrTimeout(kWaitForFileOperationTimeout, true, ^BOOL {
        return blockWaitCompleted;
      }));

  blockWaitCompleted = NO;
  credentialResponseHandler.receivedCredentialBlock = nil;
  credentialResponseHandler.receivedPasskeyBlock = ^() {
    blockWaitCompleted = YES;
  };

  credential = TestPasskeyCredential();
  [credentialListUIHandler userSelectedCredential:credential];
  EXPECT_TRUE(
      WaitUntilConditionOrTimeout(kWaitForFileOperationTimeout, true, ^BOOL {
        return blockWaitCompleted;
      }));
}

// Tests that in `forTextToInsert` mode, selecting a credential pushes
// `CredentialDetailsViewController` configured for text insertion and field
// selections forward text through `CredentialResponseHandler`.
TEST_F(CredentialListCoordinatorTest, TextToInsertModeForwardsSelectedText) {
  base::test::SingleThreadTaskEnvironment task_environment;

  UIWindow* window =
      [[UIWindow alloc] initWithFrame:CGRectMake(0, 0, 500, 500)];
  UIViewController* base_view_controller = [[UIViewController alloc] init];
  window.rootViewController = base_view_controller;
  [window makeKeyAndVisible];

  FakeReauthenticationModule* reauthentication_module =
      [[FakeReauthenticationModule alloc] init];
  reauthentication_module.canAttemptWithBiometrics = YES;
  reauthentication_module.canAttempt = YES;
  reauthentication_module.expectedResult = ReauthenticationResult::kSuccess;

  ReauthenticationHandler* reauthentication_handler =
      [[ReauthenticationHandler alloc]
          initWithReauthenticationModule:reauthentication_module];

  MockCredentialResponseHandler* credential_response_handler =
      [[MockCredentialResponseHandler alloc] init];

  id<Credential> credential = TestPasswordCredential();
  MockCredentialStore* credential_store =
      [[MockCredentialStore alloc] initWithCredentials:@[ credential ]];

  CredentialListCoordinator* coordinator = [[CredentialListCoordinator alloc]
      initWithBaseViewController:base_view_controller
                 credentialStore:credential_store
              serviceIdentifiers:@[]
         reauthenticationHandler:reauthentication_handler
       credentialResponseHandler:credential_response_handler];
  coordinator.forTextToInsert = YES;
  [coordinator start];

  id<CredentialListUIHandler> ui_handler =
      (id<CredentialListUIHandler>)coordinator;
  [ui_handler userSelectedCredential:credential];

  // Selecting a credential in text-to-insert mode opens details instead of
  // immediately completing with an `ASPasswordCredential`.
  EXPECT_FALSE(credential_response_handler.passwordCredential);
  UINavigationController* nav_controller =
      base::apple::ObjCCast<UINavigationController>(
          base_view_controller.presentedViewController);
  ASSERT_TRUE(nav_controller);
  CredentialDetailsViewController* details_vc =
      base::apple::ObjCCast<CredentialDetailsViewController>(
          nav_controller.topViewController);
  ASSERT_TRUE(details_vc);
  EXPECT_TRUE(details_vc.forTextToInsert);

  // Plain-text selection forwards directly to `CredentialResponseHandler`.
  id<CredentialDetailsConsumerDelegate> details_delegate =
      (id<CredentialDetailsConsumerDelegate>)coordinator;
  [details_delegate userSelectedTextToInsert:credential.username];
  EXPECT_NSEQ(credential_response_handler.textToInsert, credential.username);

  // Password selection reauthenticates and forwards `credential.password`.
  __block bool block_wait_completed = false;
  credential_response_handler.textToInsert = nil;
  credential_response_handler.receivedTextToInsertBlock = ^() {
    block_wait_completed = true;
  };
  [details_delegate userSelectedPasswordToInsertForCredential:credential];
  EXPECT_TRUE(
      WaitUntilConditionOrTimeout(kWaitForFileOperationTimeout, true, ^BOOL {
        return block_wait_completed;
      }));
  EXPECT_NSEQ(credential_response_handler.textToInsert, credential.password);

  // Empty password does not trigger reauthentication or forwarding.
  credential_response_handler.textToInsert = nil;
  credential_response_handler.receivedTextToInsertBlock = nil;
  reauthentication_module.localizedReasonForAuthentication = nil;
  ArchivableCredential* empty_password_credential =
      [[ArchivableCredential alloc] initWithFavicon:nil
                                               gaia:nil
                                           password:@""
                                               rank:1
                                   recordIdentifier:@"empty-password"
                                  serviceIdentifier:@"http://www.example.com"
                                        serviceName:@"example.com"
                           registryControlledDomain:@"example.com"
                                           username:@"username_value"
                                               note:nil
                                       lastUsedTime:0];
  [details_delegate
      userSelectedPasswordToInsertForCredential:empty_password_credential];
  EXPECT_NSEQ(reauthentication_module.localizedReasonForAuthentication, nil);
  EXPECT_NSEQ(credential_response_handler.textToInsert, nil);

  // Failed reauthentication does not forward the password.
  credential_response_handler.textToInsert = nil;
  credential_response_handler.receivedTextToInsertBlock = nil;
  reauthentication_module.shouldSkipReAuth = NO;
  reauthentication_module.expectedResult = ReauthenticationResult::kFailure;
  [details_delegate userSelectedPasswordToInsertForCredential:credential];
  [reauthentication_module returnMockedReauthenticationResult];
  EXPECT_NSEQ(credential_response_handler.textToInsert, nil);

  [coordinator stop];
  window.rootViewController = nil;
  window.hidden = YES;
}

// Tests that `forTextToInsert` presents `EmptyCredentialsViewController` when
// the store contains no saved passwords.
TEST_F(CredentialListCoordinatorTest,
       TextToInsertModeShowsEmptyCredentialsWhenStoreIsEmpty) {
  base::test::SingleThreadTaskEnvironment task_environment;

  UIWindow* window =
      [[UIWindow alloc] initWithFrame:CGRectMake(0, 0, 500, 500)];
  UIViewController* base_view_controller = [[UIViewController alloc] init];
  window.rootViewController = base_view_controller;
  [window makeKeyAndVisible];

  FakeReauthenticationModule* reauthentication_module =
      [[FakeReauthenticationModule alloc] init];
  ReauthenticationHandler* reauthentication_handler =
      [[ReauthenticationHandler alloc]
          initWithReauthenticationModule:reauthentication_module];
  MockCredentialResponseHandler* credential_response_handler =
      [[MockCredentialResponseHandler alloc] init];
  MockCredentialStore* empty_store =
      [[MockCredentialStore alloc] initWithCredentials:@[]];

  CredentialListCoordinator* coordinator = [[CredentialListCoordinator alloc]
      initWithBaseViewController:base_view_controller
                 credentialStore:empty_store
              serviceIdentifiers:@[]
         reauthenticationHandler:reauthentication_handler
       credentialResponseHandler:credential_response_handler];
  coordinator.forTextToInsert = YES;
  [coordinator start];

  UINavigationController* list_nav_controller =
      base::apple::ObjCCast<UINavigationController>(
          base_view_controller.presentedViewController);
  ASSERT_TRUE(list_nav_controller);

  ASSERT_TRUE(
      WaitUntilConditionOrTimeout(kWaitForFileOperationTimeout, true, ^BOOL {
        UINavigationController* empty_nav_controller =
            base::apple::ObjCCast<UINavigationController>(
                list_nav_controller.presentedViewController);
        return [empty_nav_controller.topViewController
            isKindOfClass:[EmptyCredentialsViewController class]];
      }));

  [coordinator stop];
  window.rootViewController = nil;
  window.hidden = YES;
}

// Tests that popping back from `CredentialDetailsViewController` while
// password reauthentication is pending suppresses `userSelectedTextToInsert:`.
TEST_F(CredentialListCoordinatorTest,
       TextToInsertPasswordReauthIgnoredAfterNavigatingBack) {
  base::test::SingleThreadTaskEnvironment task_environment;

  UIWindow* window =
      [[UIWindow alloc] initWithFrame:CGRectMake(0, 0, 500, 500)];
  UIViewController* base_view_controller = [[UIViewController alloc] init];
  window.rootViewController = base_view_controller;
  [window makeKeyAndVisible];

  FakeReauthenticationModule* reauthentication_module =
      [[FakeReauthenticationModule alloc] init];
  reauthentication_module.shouldSkipReAuth = NO;
  reauthentication_module.expectedResult = ReauthenticationResult::kSuccess;

  ReauthenticationHandler* reauthentication_handler =
      [[ReauthenticationHandler alloc]
          initWithReauthenticationModule:reauthentication_module];
  MockCredentialResponseHandler* credential_response_handler =
      [[MockCredentialResponseHandler alloc] init];
  id<Credential> credential = TestPasswordCredential();
  MockCredentialStore* credential_store =
      [[MockCredentialStore alloc] initWithCredentials:@[ credential ]];

  CredentialListCoordinator* coordinator = [[CredentialListCoordinator alloc]
      initWithBaseViewController:base_view_controller
                 credentialStore:credential_store
              serviceIdentifiers:@[]
         reauthenticationHandler:reauthentication_handler
       credentialResponseHandler:credential_response_handler];
  coordinator.forTextToInsert = YES;
  [coordinator start];

  id<CredentialListUIHandler> ui_handler =
      (id<CredentialListUIHandler>)coordinator;
  [ui_handler userSelectedCredential:credential];

  UINavigationController* nav_controller =
      base::apple::ObjCCast<UINavigationController>(
          base_view_controller.presentedViewController);
  ASSERT_TRUE(nav_controller);
  ASSERT_TRUE([nav_controller.topViewController
      isKindOfClass:[CredentialDetailsViewController class]]);

  // Start password reauthentication, then navigate back before it resolves.
  id<CredentialDetailsConsumerDelegate> details_delegate =
      (id<CredentialDetailsConsumerDelegate>)coordinator;
  [details_delegate userSelectedPasswordToInsertForCredential:credential];
  [nav_controller popViewControllerAnimated:NO];

  [reauthentication_module returnMockedReauthenticationResult];
  EXPECT_NSEQ(credential_response_handler.textToInsert, nil);

  [coordinator stop];
  window.rootViewController = nil;
  window.hidden = YES;
}

// Tests that double-tapping rows in `forTextToInsert` mode does not push a
// second `CredentialDetailsViewController`.
TEST_F(CredentialListCoordinatorTest, TextToInsertDoubleTapPushesDetailsOnce) {
  base::test::SingleThreadTaskEnvironment task_environment;

  UIWindow* window =
      [[UIWindow alloc] initWithFrame:CGRectMake(0, 0, 500, 500)];
  UIViewController* base_view_controller = [[UIViewController alloc] init];
  window.rootViewController = base_view_controller;
  [window makeKeyAndVisible];

  FakeReauthenticationModule* reauthentication_module =
      [[FakeReauthenticationModule alloc] init];
  ReauthenticationHandler* reauthentication_handler =
      [[ReauthenticationHandler alloc]
          initWithReauthenticationModule:reauthentication_module];
  MockCredentialResponseHandler* credential_response_handler =
      [[MockCredentialResponseHandler alloc] init];
  id<Credential> credential = TestPasswordCredential();
  MockCredentialStore* credential_store =
      [[MockCredentialStore alloc] initWithCredentials:@[ credential ]];

  CredentialListCoordinator* coordinator = [[CredentialListCoordinator alloc]
      initWithBaseViewController:base_view_controller
                 credentialStore:credential_store
              serviceIdentifiers:@[]
         reauthenticationHandler:reauthentication_handler
       credentialResponseHandler:credential_response_handler];
  coordinator.forTextToInsert = YES;
  [coordinator start];

  id<CredentialListUIHandler> ui_handler =
      (id<CredentialListUIHandler>)coordinator;
  [ui_handler userSelectedCredential:credential];

  UINavigationController* nav_controller =
      base::apple::ObjCCast<UINavigationController>(
          base_view_controller.presentedViewController);
  ASSERT_TRUE(nav_controller);
  UIViewController* first_details_vc = nav_controller.topViewController;
  ASSERT_TRUE(
      [first_details_vc isKindOfClass:[CredentialDetailsViewController class]]);
  ASSERT_EQ(nav_controller.viewControllers.count, 2u);

  // A second selection while details is already on top is ignored.
  [ui_handler userSelectedCredential:credential];
  EXPECT_EQ(nav_controller.viewControllers.count, 2u);
  EXPECT_EQ(nav_controller.topViewController, first_details_vc);

  [coordinator stop];
  window.rootViewController = nil;
  window.hidden = YES;
}

// Tests that a second password text-to-insert request while reauthentication is
// pending is ignored, and a subsequent tap after failure succeeds once the
// in-flight guard resets.
TEST_F(CredentialListCoordinatorTest,
       TextToInsertPasswordReauthIgnoresReentrancyAndResetsAfterFailure) {
  base::test::SingleThreadTaskEnvironment task_environment;

  UIWindow* window =
      [[UIWindow alloc] initWithFrame:CGRectMake(0, 0, 500, 500)];
  UIViewController* base_view_controller = [[UIViewController alloc] init];
  window.rootViewController = base_view_controller;
  [window makeKeyAndVisible];

  FakeReauthenticationModule* reauthentication_module =
      [[FakeReauthenticationModule alloc] init];
  reauthentication_module.shouldSkipReAuth = NO;
  reauthentication_module.expectedResult = ReauthenticationResult::kFailure;

  ReauthenticationHandler* reauthentication_handler =
      [[ReauthenticationHandler alloc]
          initWithReauthenticationModule:reauthentication_module];
  MockCredentialResponseHandler* credential_response_handler =
      [[MockCredentialResponseHandler alloc] init];
  id<Credential> credential = TestPasswordCredential();
  MockCredentialStore* credential_store =
      [[MockCredentialStore alloc] initWithCredentials:@[ credential ]];

  CredentialListCoordinator* coordinator = [[CredentialListCoordinator alloc]
      initWithBaseViewController:base_view_controller
                 credentialStore:credential_store
              serviceIdentifiers:@[]
         reauthenticationHandler:reauthentication_handler
       credentialResponseHandler:credential_response_handler];
  coordinator.forTextToInsert = YES;
  [coordinator start];

  id<CredentialListUIHandler> ui_handler =
      (id<CredentialListUIHandler>)coordinator;
  [ui_handler userSelectedCredential:credential];

  id<CredentialDetailsConsumerDelegate> details_delegate =
      (id<CredentialDetailsConsumerDelegate>)coordinator;
  [details_delegate userSelectedPasswordToInsertForCredential:credential];
  ASSERT_TRUE(reauthentication_module.localizedReasonForAuthentication);

  // A second call while reauthentication is pending should be ignored.
  reauthentication_module.localizedReasonForAuthentication = nil;
  [details_delegate userSelectedPasswordToInsertForCredential:credential];
  EXPECT_NSEQ(reauthentication_module.localizedReasonForAuthentication, nil);

  // Resolve the first request with failure; nothing should be forwarded and the
  // in-flight guard should reset.
  [reauthentication_module returnMockedReauthenticationResult];
  EXPECT_NSEQ(credential_response_handler.textToInsert, nil);

  // A subsequent tap should start a new reauthentication and forward the
  // password upon success.
  reauthentication_module.expectedResult = ReauthenticationResult::kSuccess;
  [details_delegate userSelectedPasswordToInsertForCredential:credential];
  EXPECT_TRUE(reauthentication_module.localizedReasonForAuthentication);
  [reauthentication_module returnMockedReauthenticationResult];
  EXPECT_NSEQ(credential_response_handler.textToInsert, credential.password);

  [coordinator stop];
  window.rootViewController = nil;
  window.hidden = YES;
}

}  // namespace credential_provider_extension
