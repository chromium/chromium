// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/manual_fill/coordinator/manual_fill_all_password_coordinator.h"

#import <UIKit/UIKit.h>

#import <string>

#import "base/apple/foundation_util.h"
#import "base/test/bind.h"
#import "base/test/ios/wait_util.h"
#import "components/password_manager/core/browser/password_manager_test_utils.h"
#import "components/password_manager/core/browser/password_store/test_password_store.h"
#import "ios/chrome/browser/autofill/manual_fill/coordinator/manual_fill_all_password_coordinator_delegate.h"
#import "ios/chrome/browser/autofill/manual_fill/coordinator/manual_fill_credentials_mediator.h"
#import "ios/chrome/browser/autofill/manual_fill/model/manual_fill_credential.h"
#import "ios/chrome/browser/autofill/manual_fill/model/manual_fill_injection_handler.h"
#import "ios/chrome/browser/autofill/manual_fill/ui/password_view_controller.h"
#import "ios/chrome/browser/device_reauth/model/fake_reauthentication_service_util.h"
#import "ios/chrome/browser/device_reauth/model/reauthentication_service.h"
#import "ios/chrome/browser/device_reauth/model/reauthentication_service_factory.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_profile_password_store_factory.h"
#import "ios/chrome/browser/settings/password/reauthentication/ui/local_reauthentication_view_controller.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_opener.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/sync/model/mock_sync_service_utils.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/common/ui/reauthentication/fake_reauthentication_module.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace {

constexpr char kConfirmedURL[] = "https://example.com/";
constexpr char kConfirmedFrameID[] = "frame-1";

}  // namespace

// Exposes the credentials mediator owned by `ManualFillAllPasswordCoordinator`
// for testing.
@interface ManualFillAllPasswordCoordinator (Testing)
@property(nonatomic, strong) ManualFillCredentialsMediator* credentialsMediator;
@end

// `ManualFillInjectionHandler` subclass returning a configurable active origin
// and frame ID while tracking injection calls.
@interface FakeAllPasswordInjectionHandler : ManualFillInjectionHandler
// Security origin reported by `-activeWebFrameOrigin`.
@property(nonatomic, assign) url::Origin activeOrigin;
// Frame ID reported by `-activeWebFrameID`.
@property(nonatomic, assign) std::string activeFrameID;
// Number of times `-userDidPickContent:...` was called.
@property(nonatomic, assign) int didPickContentCount;
@end

@implementation FakeAllPasswordInjectionHandler

#pragma mark - ManualFillContentInjector

- (void)userDidPickContent:(NSString*)content
             passwordField:(BOOL)passwordField
             requiresHTTPS:(BOOL)requiresHTTPS
           jumpToNextField:(BOOL)jumpToNextField
         requiresSameFrame:(BOOL)requiresSameFrame {
  self.didPickContentCount++;
}

- (BOOL)isActiveFormAPasswordForm {
  return NO;
}

- (url::Origin)activeWebFrameOrigin {
  return self.activeOrigin;
}

- (std::string)activeWebFrameID {
  return self.activeFrameID;
}

@end

// Test fixture for ManualFillAllPasswordCoordinator.
class ManualFillAllPasswordCoordinatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();

    TestProfileIOS::Builder builder;

    // Mediator dependencies.
    // Add test password store.
    builder.AddTestingFactory(
        IOSChromeProfilePasswordStoreFactory::GetInstance(),
        base::BindOnce(&password_manager::BuildPasswordStore<
                       password_manager::TestPasswordStore>));

    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateMockSyncService));
    builder.AddTestingFactory(ReauthenticationServiceFactory::GetInstance(),
                              base::BindOnce(&CreateFakeReauthService));

    // Create scene state for reauthentication coordinator.
    scene_state_ = [[SceneState alloc] init];
    scene_state_.activationLevel = SceneActivationLevelForegroundActive;

    profile_ = std::move(builder).Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get(), scene_state_);

    // Add fake web state.
    auto fake_web_state = std::make_unique<web::FakeWebState>();
    browser_->GetWebStateList()->InsertWebState(
        std::move(fake_web_state),
        WebStateList::InsertionParams::Automatic().Activate());

    // Mock SceneCommands. Since SceneCommands conforms to
    // SettingsCommands, it must be mocked as well.
    mocked_scene_handler_ = OCMStrictProtocolMock(@protocol(SceneCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mocked_scene_handler_
                     forProtocol:@protocol(SceneCommands)];
    id mocked_application_settings_command_handler =
        OCMProtocolMock(@protocol(SettingsCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mocked_application_settings_command_handler
                     forProtocol:@protocol(SettingsCommands)];

    fake_reauth_module_ =
        base::apple::ObjCCastStrict<FakeReauthenticationModule>(
            ReauthenticationServiceFactory::GetForProfile(profile_.get())
                ->GetReauthModule());

    // Delay auth result so auth doesn't pass right after starting coordinator.
    // Needed for verifying behavior when auth is required.
    fake_reauth_module_.shouldSkipReAuth = NO;
    fake_reauth_module_.expectedResult = ReauthenticationResult::kSuccess;

    root_view_controller_ = [[UIViewController alloc] init];
    scoped_window_.Get().rootViewController = root_view_controller_;

    injection_handler_ = [[FakeAllPasswordInjectionHandler alloc]
          initWithWebStateList:browser_->GetWebStateList()
          securityAlertHandler:nil
        reauthenticationModule:nil
          formSuggestionClient:nil
        autofillProviderGetter:base::BindRepeating(
                                   [](web::WebState* web_state)
                                       -> id<FormSuggestionProvider> {
                                     return nil;
                                   })];
    injection_handler_.activeOrigin = url::Origin::Create(GURL(kConfirmedURL));
    injection_handler_.activeFrameID = std::string(kConfirmedFrameID);

    coordinator_ = [[ManualFillAllPasswordCoordinator alloc]
        initWithBaseViewController:root_view_controller_
                           browser:browser_.get()
                  injectionHandler:injection_handler_
                   confirmedOrigin:url::Origin::Create(GURL(kConfirmedURL))
                  confirmedFrameID:std::string(kConfirmedFrameID)];
  }

  void TearDown() override {
    [coordinator_ stop];
    PlatformTest::TearDown();
  }

  // Starts the coordinator.
  void StartCoordinator() {
    [coordinator_ start];

    // Wait for presentation animation of the coordinator's view controller.
    base::test::ios::SpinRunLoopWithMaxDelay(
        base::test::ios::kWaitForUIElementTimeout);
  }

  // Whether the view controller with the password list was pushed in the
  // navigation controller.
  bool ArePasswordsVisible() {
    UINavigationController* navigation_controller =
        base::apple::ObjCCastStrict<UINavigationController>(
            root_view_controller_.presentedViewController);

    return [navigation_controller.topViewController
        isKindOfClass:[PasswordViewController class]];
  }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<ProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  SceneState* scene_state_;
  UIViewController* root_view_controller_;
  ScopedKeyWindow scoped_window_;
  FakeReauthenticationModule* fake_reauth_module_ = nil;
  id mocked_scene_handler_;
  FakeAllPasswordInjectionHandler* injection_handler_ = nil;
  ManualFillAllPasswordCoordinator* coordinator_ = nil;
};

// Tests that passwords are revealed only after passing authentication.
TEST_F(ManualFillAllPasswordCoordinatorTest,
       PasswordSettingsPresentedWithAuth) {
  StartCoordinator();

  // Passwords should be covered until auth is passed.
  ASSERT_FALSE(ArePasswordsVisible());

  [fake_reauth_module_ returnMockedReauthenticationResult];

  // Successful auth should leave Passwords visible.
  ASSERT_TRUE(ArePasswordsVisible());
}

// Tests that `ManualFillAllPasswordCoordinator` pins its mediator to the
// confirmed origin and frame ID and forwards dismissal without injecting when
// the active frame changes.
TEST_F(ManualFillAllPasswordCoordinatorTest,
       DismissesCoordinatorWithoutInjectionWhenConfirmedFrameDrifts) {
  OCMockObject<ManualFillAllPasswordCoordinatorDelegate>* mock_delegate =
      OCMStrictProtocolMock(
          @protocol(ManualFillAllPasswordCoordinatorDelegate));
  coordinator_.manualFillAllPasswordCoordinatorDelegate = mock_delegate;
  StartCoordinator();

  ASSERT_NE(coordinator_.credentialsMediator, nil);

  ManualFillCredential* credential =
      [[ManualFillCredential alloc] initWithUsername:@"user@example.com"
                                            password:@"secret"
                                         displayName:nil
                                            siteName:@"example.com"
                                                host:@"example.com"
                                                 URL:GURL(kConfirmedURL)
                                  isBackupCredential:NO];

  // A same-origin frame switch must reject injection and ask the delegate to
  // dismiss the stale sheet.
  injection_handler_.activeFrameID = "frame-2";
  OCMExpect([mock_delegate
      manualFillAllPasswordCoordinatorWantsToBeDismissed:coordinator_]);
  [coordinator_.credentialsMediator didTapUsernameChipForCredential:credential];
  EXPECT_OCMOCK_VERIFY(mock_delegate);
  EXPECT_EQ(injection_handler_.didPickContentCount, 0);

  // Restoring the confirmed origin and frame ID allows injection and notifies
  // the delegate to dismiss the coordinator.
  injection_handler_.activeFrameID = std::string(kConfirmedFrameID);
  OCMExpect([mock_delegate
      manualFillAllPasswordCoordinatorWantsToBeDismissed:coordinator_]);
  [coordinator_.credentialsMediator didTapUsernameChipForCredential:credential];
  EXPECT_OCMOCK_VERIFY(mock_delegate);
  EXPECT_EQ(injection_handler_.didPickContentCount, 1);
}
