// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/ui_bundled/password/passwords_coordinator.h"

#import <UIKit/UIKit.h>

#import "base/apple/foundation_util.h"
#import "base/memory/raw_ptr.h"
#import "base/test/metrics/histogram_tester.h"
#import "components/affiliations/core/browser/fake_affiliation_service.h"
#import "components/password_manager/core/browser/leak_detection/leak_detection_request_utils.h"
#import "components/password_manager/core/browser/leak_detection/mock_bulk_leak_check_service.h"
#import "components/password_manager/core/browser/password_manager_test_utils.h"
#import "components/password_manager/core/browser/password_store/test_password_store.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/base/signin_pref_names.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "ios/chrome/browser/affiliations/model/ios_chrome_affiliation_service_factory.h"
#import "ios/chrome/browser/authentication/trusted_vault_reauthentication/coordinator/trusted_vault_reauthentication_coordinator.h"
#import "ios/chrome/browser/device_reauth/model/fake_reauthentication_service_util.h"
#import "ios/chrome/browser/device_reauth/model/reauthentication_service.h"
#import "ios/chrome/browser/device_reauth/model/reauthentication_service_factory.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_bulk_leak_check_service_factory.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_profile_password_store_factory.h"
#import "ios/chrome/browser/settings/password/reauthentication/coordinator/local_reauthentication_coordinator.h"
#import "ios/chrome/browser/settings/password/reauthentication/ui/local_reauthentication_view_controller.h"
#import "ios/chrome/browser/settings/ui_bundled/password/passwords_coordinator+Testing.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/common/ui/reauthentication/fake_reauthentication_module.h"
#import "ios/chrome/test/fakes/fake_ui_navigation_controller.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {

// Histogram logged when a bulk password check is triggered on iOS.
constexpr char kGeneralUserActionHistogram[] =
    "PasswordManager.BulkCheck.UserAction.IOS.General";

// Bucket for
// `PasswordCheckInteractionIOSWithoutContext::kAutomaticPasswordCheck`.
constexpr int kAutomaticPasswordCheckSample = 0;

// Builds a `NiceMock<MockBulkLeakCheckService>` for testing.
std::unique_ptr<KeyedService> CreateNiceMockBulkLeakCheckService(
    ProfileIOS& profile) {
  return std::make_unique<
      testing::NiceMock<password_manager::MockBulkLeakCheckService>>();
}

}  // namespace

// Navigation controller that simulates a failed push by doing nothing.
@interface FailedPushPasswordsNavigationController : UINavigationController
@end

@implementation FailedPushPasswordsNavigationController

- (void)pushViewController:(UIViewController*)viewController
                  animated:(BOOL)animated {
  // Simulate push failure by doing nothing.
}

@end

// Delegate that mirrors an owner (such as `AutofillAndPasswordsCoordinator`)
// starting `PasswordsCoordinator` via an ivar and stopping it synchronously on
// failed reauthentication.
@interface FakePasswordsCoordinatorDelegate
    : NSObject <PasswordsCoordinatorDelegate>

// Whether `-dismissPasswordManagerAfterFailedReauthentication` releases the
// owned `PasswordsCoordinator` after stopping it. Defaults to `NO`.
@property(nonatomic, assign) BOOL shouldReleaseOnDismiss;

// Whether `-dismissPasswordManagerAfterFailedReauthentication` has been called.
// Defaults to `NO`.
@property(nonatomic, assign, readonly) BOOL hasDismissedPasswordManager;

// Weak reference to the most recently started `PasswordsCoordinator`, or `nil`
// if none has been started or it has been deallocated.
@property(nonatomic, weak, readonly)
    PasswordsCoordinator* weakPasswordsCoordinator;

// Creates and starts a `PasswordsCoordinator` stored in an ivar using
// `navigationController` and `browser`, setting `self` as its delegate.
- (void)startPasswordsCoordinatorWithNavigationController:
            (UINavigationController*)navigationController
                                                  browser:(Browser*)browser;

// Clears the delegate, stops the owned `PasswordsCoordinator` if any, and
// releases it.
- (void)stopPasswordsCoordinator;

@end

@interface FakePasswordsCoordinatorDelegate ()

// Redeclared as readwrite for internal updates.
@property(nonatomic, assign, readwrite) BOOL hasDismissedPasswordManager;

// Redeclared as readwrite for internal updates.
@property(nonatomic, weak, readwrite)
    PasswordsCoordinator* weakPasswordsCoordinator;

@end

@implementation FakePasswordsCoordinatorDelegate {
  // Owned coordinator started directly via ivar to mirror production callers.
  PasswordsCoordinator* _passwordsCoordinator;
}

- (void)startPasswordsCoordinatorWithNavigationController:
            (UINavigationController*)navigationController
                                                  browser:(Browser*)browser {
  _passwordsCoordinator = [[PasswordsCoordinator alloc]
      initWithBaseNavigationController:navigationController
                               browser:browser];
  self.weakPasswordsCoordinator = _passwordsCoordinator;
  _passwordsCoordinator.delegate = self;
  [_passwordsCoordinator start];
}

- (void)stopPasswordsCoordinator {
  _passwordsCoordinator.delegate = nil;
  [_passwordsCoordinator stop];
  _passwordsCoordinator = nil;
}

#pragma mark - PasswordsCoordinatorDelegate

- (void)passwordsCoordinatorDidRemove:(PasswordsCoordinator*)coordinator {
  [self stopPasswordsCoordinator];
}

- (void)dismissPasswordManagerAfterFailedReauthentication {
  self.hasDismissedPasswordManager = YES;
  _passwordsCoordinator.delegate = nil;
  [_passwordsCoordinator stop];
  if (self.shouldReleaseOnDismiss) {
    _passwordsCoordinator = nil;
  }
}

@end

class PasswordsCoordinatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        IOSChromeBulkLeakCheckServiceFactory::GetInstance(),
        base::BindOnce(&CreateNiceMockBulkLeakCheckService));
    builder.AddTestingFactory(
        IOSChromeProfilePasswordStoreFactory::GetInstance(),
        base::BindOnce(&password_manager::BuildPasswordStore<
                       password_manager::TestPasswordStore>));
    builder.AddTestingFactory(
        IOSChromeAffiliationServiceFactory::GetInstance(),
        base::BindOnce(
            &std::make_unique<affiliations::FakeAffiliationService>));
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    builder.AddTestingFactory(ReauthenticationServiceFactory::GetInstance(),
                              base::BindOnce(&CreateFakeReauthService));
    scene_state_ = [[SceneState alloc] init];
    scene_state_.activationLevel = SceneActivationLevelForegroundActive;

    profile_ = std::move(builder).Build();
    bulk_leak_check_service_ = static_cast<
        testing::NiceMock<password_manager::MockBulkLeakCheckService>*>(
        IOSChromeBulkLeakCheckServiceFactory::GetForProfile(profile_.get()));
    browser_ = std::make_unique<TestBrowser>(profile_.get(), scene_state_);

    mock_scene_handler_ = OCMProtocolMock(@protocol(SceneCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_scene_handler_
                     forProtocol:@protocol(SceneCommands)];
    mock_settings_handler_ = OCMProtocolMock(@protocol(SettingsCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_settings_handler_
                     forProtocol:@protocol(SettingsCommands)];
    mock_snackbar_handler_ = OCMProtocolMock(@protocol(SnackbarCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_snackbar_handler_
                     forProtocol:@protocol(SnackbarCommands)];

    navigation_controller_ = [[FakeUINavigationController alloc] init];
    coordinator_ = [[PasswordsCoordinator alloc]
        initWithBaseNavigationController:navigation_controller_
                                 browser:browser_.get()];

    ASSERT_TRUE([coordinator_
        conformsToProtocol:@protocol(
                               LocalReauthenticationCoordinatorDelegate)]);

    trusted_vault_reauthentication_coordinator_mock_ =
        OCMStrictClassMock([TrustedVaultReauthenticationCoordinator class]);
  }

  // Starts a `PasswordsCoordinator` owned by a
  // `FakePasswordsCoordinatorDelegate` on a navigation controller whose push
  // always fails. Returns the delegate so callers can inspect dismissal and
  // coordinator lifetime state.
  FakePasswordsCoordinatorDelegate* StartCoordinatorWithFailedPush(
      bool should_release_on_dismiss) {
    FailedPushPasswordsNavigationController* navigation_controller =
        [[FailedPushPasswordsNavigationController alloc]
            initWithRootViewController:[[UIViewController alloc] init]];
    FakePasswordsCoordinatorDelegate* delegate =
        [[FakePasswordsCoordinatorDelegate alloc] init];
    delegate.shouldReleaseOnDismiss = should_release_on_dismiss;

    @autoreleasepool {
      [delegate
          startPasswordsCoordinatorWithNavigationController:
              navigation_controller
                                                    browser:browser_.get()];
    }
    return delegate;
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  SceneState* scene_state_;
  raw_ptr<testing::NiceMock<password_manager::MockBulkLeakCheckService>>
      bulk_leak_check_service_;
  id<SceneCommands> mock_scene_handler_;
  id<SettingsCommands> mock_settings_handler_;
  id<SnackbarCommands> mock_snackbar_handler_;
  FakeUINavigationController* navigation_controller_;
  PasswordsCoordinator* coordinator_;
  id trusted_vault_reauthentication_coordinator_mock_;
};

// Tests that coordinator is being correctly dismissed during the preparation
// to Local Authentication.
// TODO(crbug.com/417667093): Remove this after adding EarlGrey tests of the
// Trusted Vault GPM management UI widget.
TEST_F(
    PasswordsCoordinatorTest,
    DismissesTrustedVaultCoordinatorOnWillPushReauthenticationViewController) {
  [coordinator_ setTrustedVaultReauthenticationCoordinator:
                    trusted_vault_reauthentication_coordinator_mock_];

  OCMExpect([trusted_vault_reauthentication_coordinator_mock_ stop]);
  OCMExpect([trusted_vault_reauthentication_coordinator_mock_ setDelegate:nil]);

  [(id<LocalReauthenticationCoordinatorDelegate>)
          coordinator_ willPushReauthenticationViewController];

  EXPECT_OCMOCK_VERIFY(trusted_vault_reauthentication_coordinator_mock_);
  EXPECT_EQ([coordinator_ trustedVaultReauthenticationCoordinator], nil);
}

// Tests that credential import flow is canceled when sign-in is disabled.
TEST_F(PasswordsCoordinatorTest, CancelsCredentialImportWhenSigninDisabled) {
  if (@available(iOS 26, *)) {
    GetApplicationContext()->GetLocalState()->SetBoolean(
        prefs::kSigninAllowedOnDevice, false);
    signin::IdentityManager* identityManager =
        IdentityManagerFactory::GetForProfile(profile_.get());
    ASSERT_FALSE(
        identityManager->HasPrimaryAccount(signin::ConsentLevel::kSignin));

    // Simulate start of the credential import flow, which should trigger after
    // successful reauth with non-empty `credentialImportUUID`.
    coordinator_.credentialImportUUID = [NSUUID UUID];
    [(id<LocalReauthenticationCoordinatorDelegate>)coordinator_
        successfulReauthenticationWithCoordinator:nil];

    // Verify that the coordinator does not crash and the UUID is cleared.
    EXPECT_EQ(coordinator_.credentialImportUUID, nil);
  } else {
    GTEST_SKIP() << "Credential import flow is only available on iOS 26+";
  }
}

// Tests that starting the coordinator does not crash when pushing the
// reauthentication view controller fails and the delegate synchronously stops
// and releases the coordinator.
TEST_F(PasswordsCoordinatorTest,
       DoesNotCrashWhenDismissedAndDeallocatedDuringStart) {
  base::HistogramTester histogram_tester;
  EXPECT_CALL(*bulk_leak_check_service_, CheckUsernamePasswordPairs).Times(0);

  FakePasswordsCoordinatorDelegate* delegate =
      StartCoordinatorWithFailedPush(/*should_release_on_dismiss=*/true);
  task_environment_.RunUntilIdle();

  EXPECT_TRUE(delegate.hasDismissedPasswordManager);
  EXPECT_EQ(delegate.weakPasswordsCoordinator, nil);
  histogram_tester.ExpectTotalCount(kGeneralUserActionHistogram, 0);
}

// Tests that starting the coordinator does not crash or start a password check
// when pushing the reauthentication view controller fails and the delegate
// synchronously stops the coordinator while still retaining it.
TEST_F(PasswordsCoordinatorTest,
       DoesNotCrashWhenStoppedAndRetainedDuringStart) {
  base::HistogramTester histogram_tester;
  EXPECT_CALL(*bulk_leak_check_service_, CheckUsernamePasswordPairs).Times(0);

  FakePasswordsCoordinatorDelegate* delegate =
      StartCoordinatorWithFailedPush(/*should_release_on_dismiss=*/false);
  task_environment_.RunUntilIdle();

  EXPECT_TRUE(delegate.hasDismissedPasswordManager);
  EXPECT_NE(delegate.weakPasswordsCoordinator, nil);
  histogram_tester.ExpectTotalCount(kGeneralUserActionHistogram, 0);

  [delegate stopPasswordsCoordinator];
}

// Tests that the automatic password check runs once after the initial
// successful local reauthentication, and is not re-triggered on subsequent
// background/foreground reauthentications.
TEST_F(PasswordsCoordinatorTest,
       StartsPasswordCheckOnceAfterSuccessfulReauthentication) {
  base::HistogramTester histogram_tester;
  FakeReauthenticationModule* fake_reauthentication_module =
      base::apple::ObjCCastStrict<FakeReauthenticationModule>(
          ReauthenticationServiceFactory::GetForProfile(profile_.get())
              ->GetReauthModule());
  fake_reauthentication_module.expectedResult =
      ReauthenticationResult::kSuccess;

  // Password check should not start before local authentication succeeds.
  EXPECT_CALL(*bulk_leak_check_service_, CheckUsernamePasswordPairs).Times(0);
  [coordinator_ start];
  task_environment_.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(bulk_leak_check_service_);
  histogram_tester.ExpectTotalCount(kGeneralUserActionHistogram, 0);

  // Trigger initial local authentication on the pushed reauth view controller.
  EXPECT_CALL(
      *bulk_leak_check_service_,
      CheckUsernamePasswordPairs(
          password_manager::LeakDetectionInitiator::kBulkSyncedPasswordsCheck,
          testing::_))
      .Times(1);
  LocalReauthenticationViewController* local_reauthentication_view_controller =
      base::apple::ObjCCastStrict<LocalReauthenticationViewController>(
          navigation_controller_.topViewController);
  [local_reauthentication_view_controller requestAuthentication];
  task_environment_.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(bulk_leak_check_service_);

  EXPECT_EQ(navigation_controller_.topViewController,
            coordinator_.viewController);
  histogram_tester.ExpectUniqueSample(kGeneralUserActionHistogram,
                                      kAutomaticPasswordCheckSample, 1);

  // Backgrounding and foregrounding triggers a second reauthentication, which
  // should not start another automatic password check.
  EXPECT_CALL(*bulk_leak_check_service_, CheckUsernamePasswordPairs).Times(0);
  scene_state_.activationLevel = SceneActivationLevelBackground;
  ASSERT_TRUE([navigation_controller_.topViewController
      isKindOfClass:[LocalReauthenticationViewController class]]);
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  task_environment_.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(bulk_leak_check_service_);

  EXPECT_EQ(navigation_controller_.topViewController,
            coordinator_.viewController);
  histogram_tester.ExpectUniqueSample(kGeneralUserActionHistogram,
                                      kAutomaticPasswordCheckSample, 1);

  [coordinator_ stop];
}
