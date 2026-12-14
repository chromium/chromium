// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/account_picker/ui_bundled/account_picker_coordinator.h"

#import "base/apple/foundation_util.h"
#import "base/check.h"
#import "base/test/scoped_feature_list.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/signin/public/base/signin_pref_names.h"
#import "components/sync/test/test_sync_service.h"
#import "ios/chrome/browser/account_picker/ui_bundled/account_picker_configuration.h"
#import "ios/chrome/browser/account_picker/ui_bundled/account_picker_confirmation/account_picker_confirmation_screen_coordinator.h"
#import "ios/chrome/browser/account_picker/ui_bundled/account_picker_confirmation/account_picker_confirmation_screen_coordinator_delegate.h"
#import "ios/chrome/browser/account_picker/ui_bundled/account_picker_coordinator_delegate.h"
#import "ios/chrome/browser/account_picker/ui_bundled/account_picker_layout_delegate.h"
#import "ios/chrome/browser/account_picker/ui_bundled/account_picker_screen/account_picker_screen_navigation_controller.h"
#import "ios/chrome/browser/account_picker/ui_bundled/account_picker_screen/account_picker_screen_view_controller.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/elements/self_sizing_form_sheet_navigation_controller.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/test/fakes/fake_ui_view_controller.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

// Unit tests for the AccountPickerCoordinator.
class AccountPickerCoordinatorTest : public PlatformTest {
 protected:
  void SetUp() final {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    profile_ = std::move(builder).Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());
    base_view_controller_ = [[FakeUIViewController alloc] init];
    delegate_ =
        OCMStrictProtocolMock(@protocol(AccountPickerCoordinatorDelegate));
  }

  void TearDown() final { EXPECT_OCMOCK_VERIFY((id)delegate_); }

  PrefService* local_state() {
    return GetApplicationContext()->GetLocalState();
  }

  // Create a AccountPickerCoordinator to test.
  AccountPickerCoordinator* CreateAccountPickerCoordinator(
      AccountPickerConfiguration* configuration) {
    AccountPickerCoordinator* coordinator = [[AccountPickerCoordinator alloc]
        initWithBaseViewController:base_view_controller_
                           browser:browser_.get()
                     configuration:configuration
                       accessPoint:signin_metrics::AccessPoint::
                                       kSaveToPhotosIos];
    coordinator.delegate = delegate_;
    return coordinator;
  }

  AccountPickerConfiguration* CreateAccountPickerConfiguration() {
    AccountPickerConfiguration* configuration =
        [[AccountPickerConfiguration alloc] init];
    configuration.titleText = @"Account picker";
    configuration.bodyText = @"This is the body text of the account picker.";
    configuration.submitButtonTitle = @"Submit";
    configuration.askEveryTimeSwitchLabelText = @"Ask every time";
    return configuration;
  }

  // Configures mock expectations for
  // `AccountPickerConfirmationScreenCoordinator` when
  // `kConsistencySigninFormSheet` is enabled.
  id ExpectFormSheetConfirmationScreenCoordinator(
      AccountPickerCoordinator* coordinator,
      AccountPickerConfiguration* configuration,
      id mock_view_controller) {
    id mock_confirmation_screen_coordinator =
        OCMClassMock([AccountPickerConfirmationScreenCoordinator class]);
    OCMExpect([mock_confirmation_screen_coordinator alloc])
        .andReturn(mock_confirmation_screen_coordinator);
    OCMExpect([mock_confirmation_screen_coordinator
                  initWithBaseViewController:OCMOCK_ANY
                                     browser:browser_.get()
                               configuration:configuration])
        .andReturn(mock_confirmation_screen_coordinator);
    OCMExpect([mock_confirmation_screen_coordinator
        setDelegate:static_cast<
                        id<AccountPickerConfirmationScreenCoordinatorDelegate>>(
                        coordinator)]);
    OCMExpect([base::apple::ObjCCastStrict<
        AccountPickerConfirmationScreenCoordinator>(
        mock_confirmation_screen_coordinator) start]);
    OCMStub([mock_confirmation_screen_coordinator viewController])
        .andReturn(mock_view_controller);
    return mock_confirmation_screen_coordinator;
  }

  // Configures mock expectations for `SelfSizingFormSheetNavigationController`
  // with `allow_swipe_to_dismiss`.
  id ExpectFormSheetNavigationController(AccountPickerCoordinator* coordinator,
                                         id mock_root_view_controller,
                                         bool allow_swipe_to_dismiss,
                                         id mock_presentation_controller) {
    CHECK(!allow_swipe_to_dismiss || mock_presentation_controller);
    id mock_navigation_controller =
        OCMClassMock([SelfSizingFormSheetNavigationController class]);
    OCMExpect([mock_navigation_controller alloc])
        .andReturn(mock_navigation_controller);
    OCMExpect([mock_navigation_controller
                  initWithRootViewController:mock_root_view_controller])
        .andReturn(mock_navigation_controller);
    OCMExpect([mock_navigation_controller
        setModalInPresentation:!allow_swipe_to_dismiss]);
    if (allow_swipe_to_dismiss) {
      OCMStub([mock_navigation_controller presentationController])
          .andReturn(mock_presentation_controller);
      OCMExpect([mock_presentation_controller
          setDelegate:static_cast<id<UIAdaptivePresentationControllerDelegate>>(
                          coordinator)]);
    }
    UIView* view = [[UIView alloc] init];
    OCMStub([mock_navigation_controller view]).andReturn(view);
    OCMExpect([mock_navigation_controller
        setDelegate:static_cast<id<UINavigationControllerDelegate>>(
                        coordinator)]);
    return mock_navigation_controller;
  }

  web::WebTaskEnvironment task_environment_;
  // ScopedTestingLocalState needed for the authentication service.
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  id<AccountPickerCoordinatorDelegate> delegate_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  UIViewController* base_view_controller_;
};

// Tests that the AccountPickerCoordinator creates/destroys an
// AccountPickerConfirmationScreenCoordinator with the expected configuration
// when it starts/stops. Also tests that an
// AccountPickerScreenNavigationController is created and presented/dismissed
// and destroyed when the coordinator starts/stops.
TEST_F(AccountPickerCoordinatorTest, PushesAndPopsConfirmationScreen) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kConsistencySigninFormSheet);
  AccountPickerConfiguration* configuration =
      CreateAccountPickerConfiguration();
  AccountPickerCoordinator* coordinator =
      CreateAccountPickerCoordinator(configuration);

  id mock_confirmation_screen_coordinator =
      OCMClassMock([AccountPickerConfirmationScreenCoordinator class]);
  OCMExpect([mock_confirmation_screen_coordinator alloc])
      .andReturn(mock_confirmation_screen_coordinator);
  OCMExpect([mock_confirmation_screen_coordinator
                initWithBaseViewController:OCMOCK_ANY
                                   browser:browser_.get()
                             configuration:configuration])
      .andReturn(mock_confirmation_screen_coordinator);
  ASSERT_TRUE([coordinator
      conformsToProtocol:
          @protocol(AccountPickerConfirmationScreenCoordinatorDelegate)]);
  OCMExpect([mock_confirmation_screen_coordinator
      setDelegate:static_cast<
                      id<AccountPickerConfirmationScreenCoordinatorDelegate>>(
                      coordinator)]);
  ASSERT_TRUE(
      [coordinator conformsToProtocol:@protocol(AccountPickerLayoutDelegate)]);
  OCMExpect([mock_confirmation_screen_coordinator
      setLayoutDelegate:static_cast<id<AccountPickerLayoutDelegate>>(
                            coordinator)]);
  OCMExpect([base::apple::ObjCCast<AccountPickerConfirmationScreenCoordinator>(
      mock_confirmation_screen_coordinator) start]);
  id mock_confirmation_screen_view_controller =
      OCMProtocolMock(@protocol(AccountPickerScreenViewController));
  OCMStub([mock_confirmation_screen_coordinator viewController])
      .andReturn(mock_confirmation_screen_view_controller);

  // Expect that the AccountPickerScreenNavigationController is created and
  // presented.
  id mock_navigation_controller =
      OCMClassMock([AccountPickerScreenNavigationController class]);
  OCMExpect([mock_navigation_controller alloc])
      .andReturn(mock_navigation_controller);
  OCMExpect(
      [mock_navigation_controller
          initWithRootViewController:mock_confirmation_screen_view_controller])
      .andReturn(mock_navigation_controller);
  ASSERT_TRUE([coordinator
      conformsToProtocol:@protocol(UINavigationControllerDelegate)]);
  OCMExpect([mock_navigation_controller
      setDelegate:static_cast<id<UINavigationControllerDelegate>>(
                      coordinator)]);
  OCMExpect([mock_navigation_controller
      setModalPresentationStyle:UIModalPresentationCustom]);
  ASSERT_TRUE([coordinator
      conformsToProtocol:@protocol(UIViewControllerTransitioningDelegate)]);
  OCMExpect([mock_navigation_controller
      setTransitioningDelegate:static_cast<
                                   id<UIViewControllerTransitioningDelegate>>(
                                   coordinator)]);

  // Verify that the confirmation screen has been created and started and that
  // the account picker navigation controller has been created and presented.
  [coordinator start];
  EXPECT_OCMOCK_VERIFY(mock_confirmation_screen_coordinator);
  EXPECT_EQ(base_view_controller_.presentedViewController,
            mock_navigation_controller);

  OCMStub([mock_navigation_controller presentingViewController])
      .andReturn(base_view_controller_);

  // Expect the AccountPickerConfirmationScreenCoordinator is stopped when the
  // account picker is stopped.
  OCMExpect([base::apple::ObjCCast<AccountPickerConfirmationScreenCoordinator>(
      mock_confirmation_screen_coordinator) stop]);
  OCMStub([delegate_ accountPickerCoordinatorDidStop:coordinator]);
  [coordinator stop];

  // Check that the account picker navigation controller is dismissed and verify
  // that the confirmation screen coordinator has been stopped.
  EXPECT_EQ(base_view_controller_.presentedViewController, nil);
  EXPECT_OCMOCK_VERIFY(mock_confirmation_screen_coordinator);
  EXPECT_OCMOCK_VERIFY(mock_navigation_controller);
}

TEST_F(AccountPickerCoordinatorTest, SigninDisabled) {
  AccountPickerConfiguration* configuration =
      CreateAccountPickerConfiguration();
  AccountPickerCoordinator* coordinator =
      CreateAccountPickerCoordinator(configuration);
  OCMExpect([delegate_ accountPickerCoordinatorWantsToBeStopped:coordinator])
      .andDo(^(NSInvocation* invocation) {
        [coordinator stop];
      });
  local_state()->SetBoolean(prefs::kSigninAllowedOnDevice, false);
}

// Tests that `AccountPickerCoordinator` presents a non-dismissible
// `SelfSizingFormSheetNavigationController` when `kConsistencySigninFormSheet`
// is enabled with swipe-to-dismiss disabled.
TEST_F(AccountPickerCoordinatorTest,
       FormSheetPresentationSwipeToDismissDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kConsistencySigninFormSheet,
      {{kConsistencySigninFormSheetAllowSwipeToDismissParam, "false"}});
  AccountPickerConfiguration* configuration =
      CreateAccountPickerConfiguration();
  AccountPickerCoordinator* coordinator =
      CreateAccountPickerCoordinator(configuration);

  id mock_confirmation_screen_view_controller =
      OCMProtocolMock(@protocol(AccountPickerScreenViewController));
  id mock_confirmation_screen_coordinator =
      ExpectFormSheetConfirmationScreenCoordinator(
          coordinator, configuration, mock_confirmation_screen_view_controller);
  id mock_navigation_controller = ExpectFormSheetNavigationController(
      coordinator, mock_confirmation_screen_view_controller,
      /*allow_swipe_to_dismiss=*/false, nil);

  [coordinator start];
  EXPECT_OCMOCK_VERIFY(mock_confirmation_screen_coordinator);
  EXPECT_EQ(base_view_controller_.presentedViewController,
            mock_navigation_controller);

  OCMStub([mock_navigation_controller presentingViewController])
      .andReturn(base_view_controller_);
  OCMExpect(
      [base::apple::ObjCCastStrict<AccountPickerConfirmationScreenCoordinator>(
          mock_confirmation_screen_coordinator) stop]);
  OCMStub([delegate_ accountPickerCoordinatorDidStop:coordinator]);
  [coordinator stop];

  EXPECT_EQ(base_view_controller_.presentedViewController, nil);
  EXPECT_OCMOCK_VERIFY(mock_confirmation_screen_coordinator);
  EXPECT_OCMOCK_VERIFY(mock_navigation_controller);
  [mock_confirmation_screen_coordinator stopMocking];
  [mock_navigation_controller stopMocking];
}

// Tests that `AccountPickerCoordinator` allows interactive dismissal when
// `kConsistencySigninFormSheet` is enabled with swipe-to-dismiss allowed, and
// stops cleanly when dismissed interactively.
TEST_F(AccountPickerCoordinatorTest,
       FormSheetPresentationSwipeToDismissAllowed) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kConsistencySigninFormSheet,
      {{kConsistencySigninFormSheetAllowSwipeToDismissParam, "true"}});
  AccountPickerConfiguration* configuration =
      CreateAccountPickerConfiguration();
  AccountPickerCoordinator* coordinator =
      CreateAccountPickerCoordinator(configuration);

  id mock_confirmation_screen_view_controller =
      OCMProtocolMock(@protocol(AccountPickerScreenViewController));
  id mock_confirmation_screen_coordinator =
      ExpectFormSheetConfirmationScreenCoordinator(
          coordinator, configuration, mock_confirmation_screen_view_controller);
  id mock_presentation_controller =
      OCMStrictClassMock([UIPresentationController class]);
  id mock_navigation_controller = ExpectFormSheetNavigationController(
      coordinator, mock_confirmation_screen_view_controller,
      /*allow_swipe_to_dismiss=*/true, mock_presentation_controller);

  [coordinator start];

  OCMExpect([mock_navigation_controller setDelegate:nil]);
  OCMExpect([mock_presentation_controller setDelegate:nil]);
  OCMExpect(
      [base::apple::ObjCCastStrict<AccountPickerConfirmationScreenCoordinator>(
          mock_confirmation_screen_coordinator) stop]);
  OCMExpect([delegate_ accountPickerCoordinatorWantsToBeStopped:coordinator])
      .andDo(^(NSInvocation* invocation) {
        [coordinator stop];
      });
  OCMExpect([delegate_ accountPickerCoordinatorDidStop:coordinator]);

  ASSERT_TRUE([coordinator
      conformsToProtocol:@protocol(UIAdaptivePresentationControllerDelegate)]);
  [static_cast<id<UIAdaptivePresentationControllerDelegate>>(coordinator)
      presentationControllerDidDismiss:mock_presentation_controller];

  EXPECT_OCMOCK_VERIFY(mock_confirmation_screen_coordinator);
  EXPECT_OCMOCK_VERIFY(mock_navigation_controller);
  EXPECT_OCMOCK_VERIFY(mock_presentation_controller);
  [mock_confirmation_screen_coordinator stopMocking];
  [mock_navigation_controller stopMocking];
  [mock_presentation_controller stopMocking];
}
