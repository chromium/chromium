// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/authentication/consistency_promo_signin/coordinator/consistency_promo_signin_coordinator.h"

#import <UIKit/UIKit.h>

#import <utility>

#import "base/notreached.h"
#import "base/test/scoped_feature_list.h"
#import "base/types/expected.h"
#import "components/signin/core/browser/account_reconcilor.h"
#import "components/test/ios/test_utils.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/browser/authentication/consistency_promo_signin/coordinator/consistency_promo_signin_mediator.h"
#import "ios/chrome/browser/authentication/ui_bundled/not_reached_continuation.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/consistency_promo_signin/consistency_default_account/consistency_default_account_coordinator.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/consistency_promo_signin/consistency_sheet/consistency_sheet_navigation_controller.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_constants.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_context_style.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/elements/self_sizing_form_sheet_navigation_controller.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {

// Presentation modes supported by `ConsistencyPromoSigninCoordinator`.
enum class PresentationMode {
  kLegacyCustom,
  kFormSheetWithoutSwipe,
  kFormSheetWithSwipe,
};

class ConsistencyPromoSigninCoordinatorTest : public PlatformTest {
 public:
  ConsistencyPromoSigninCoordinatorTest() {
    profile_state_ = [[ProfileState alloc] initWithAppState:nil];
    scene_state_ = [[SceneState alloc] init];
    scene_state_.profileState = profile_state_;
    TestProfileIOS::Builder builder = TestProfileIOS::Builder();
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    profile_ = std::move(builder).Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get(), scene_state_);
    base_view_controller_mock_ = OCMStrictClassMock([UIViewController class]);

    coordinator_ = [[ConsistencyPromoSigninCoordinator alloc]
        initWithBaseViewController:base_view_controller_mock_
                           browser:browser_.get()
                      contextStyle:SigninContextStyle::kDefault
                       accessPoint:access_point_
                    prefilledEmail:nil
              confirmChangeProfile:nil
              prepareChangeProfile:nil
              continuationProvider:NotReachedContinuationProvider()];
    mediator_mock_ = OCMStrictClassMock([ConsistencyPromoSigninMediator class]);
    consistency_default_account_coordinator_mock_ =
        OCMStrictClassMock([ConsistencyDefaultAccountCoordinator class]);
    consistency_sheet_navigation_controller_mock_ =
        OCMStrictClassMock([ConsistencySheetNavigationController class]);
    form_sheet_navigation_controller_mock_ =
        OCMStrictClassMock([SelfSizingFormSheetNavigationController class]);
  }

  void TearDown() override {
    EXPECT_OCMOCK_VERIFY((id)mediator_mock_);
    EXPECT_OCMOCK_VERIFY((id)base_view_controller_mock_);
    EXPECT_OCMOCK_VERIFY((id)consistency_default_account_coordinator_mock_);
    EXPECT_OCMOCK_VERIFY((id)consistency_sheet_navigation_controller_mock_);
    EXPECT_OCMOCK_VERIFY((id)form_sheet_navigation_controller_mock_);
    if (presentation_controller_mock_) {
      EXPECT_OCMOCK_VERIFY((id)presentation_controller_mock_);
    }
    [coordinator_ stop];
    [(id)mediator_mock_ stopMocking];
    [(id)consistency_default_account_coordinator_mock_ stopMocking];
    [(id)consistency_sheet_navigation_controller_mock_ stopMocking];
    [(id)form_sheet_navigation_controller_mock_ stopMocking];
    PlatformTest::TearDown();
  }

  // Returns the active navigation controller mock for `presentation_mode`.
  UINavigationController* NavigationControllerMock(
      PresentationMode presentation_mode) {
    switch (presentation_mode) {
      case PresentationMode::kLegacyCustom:
        return consistency_sheet_navigation_controller_mock_;
      case PresentationMode::kFormSheetWithoutSwipe:
      case PresentationMode::kFormSheetWithSwipe:
        return form_sheet_navigation_controller_mock_;
    }
    NOTREACHED();
  }

  // Starts `coordinator_`, expecting it to initialize
  // `ConsistencyDefaultAccountCoordinator` with `expected_prefilled_email`.
  void StartCoordinator(
      NSString* expected_prefilled_email,
      PresentationMode presentation_mode = PresentationMode::kLegacyCustom) {
    // View controller for default account coordinator.
    UIViewController* default_account_view_controller =
        [[UIViewController alloc] init];
    UINavigationController* navigation_controller_mock =
        NavigationControllerMock(presentation_mode);
    // Setup the navigation controller.
    OCMStub([(id)navigation_controller_mock alloc])
        .andReturn(navigation_controller_mock);
    OCMStub([navigation_controller_mock presentingViewController])
        .andReturn(base_view_controller_mock_);
    OCMExpect([navigation_controller_mock initWithNibName:nil bundle:nil])
        .andReturn(navigation_controller_mock);
    OCMExpect([navigation_controller_mock setDelegate:(id)coordinator_]);
    switch (presentation_mode) {
      case PresentationMode::kLegacyCustom:
        OCMExpect([navigation_controller_mock
            setModalPresentationStyle:UIModalPresentationCustom]);
        OCMExpect([navigation_controller_mock
            setTransitioningDelegate:(id)coordinator_]);
        break;
      case PresentationMode::kFormSheetWithoutSwipe:
      case PresentationMode::kFormSheetWithSwipe: {
        UIView* view = [[UIView alloc] init];
        OCMStub([navigation_controller_mock view]).andReturn(view);
        const bool allow_swipe =
            presentation_mode == PresentationMode::kFormSheetWithSwipe;
        OCMExpect(
            [navigation_controller_mock setModalInPresentation:!allow_swipe]);
        if (allow_swipe) {
          presentation_controller_mock_ =
              OCMStrictClassMock([UIPresentationController class]);
          OCMStub([navigation_controller_mock presentationController])
              .andReturn(presentation_controller_mock_);
          OCMExpect(
              [presentation_controller_mock_ setDelegate:(id)coordinator_]);
        }
        break;
      }
    }
    OCMExpect([navigation_controller_mock
        setViewControllers:@[ default_account_view_controller ]]);
    // Setup the account coordinator.
    OCMStub([(id)consistency_default_account_coordinator_mock_ alloc])
        .andReturn(consistency_default_account_coordinator_mock_);
    OCMExpect([consistency_default_account_coordinator_mock_
                  initWithBaseViewController:navigation_controller_mock
                                     browser:browser_.get()
                                contextStyle:SigninContextStyle::kDefault
                                 accessPoint:access_point_
                              prefilledEmail:expected_prefilled_email])
        .andReturn(consistency_default_account_coordinator_mock_);
    OCMExpect([consistency_default_account_coordinator_mock_
        setDelegate:(id)coordinator_]);
    if (presentation_mode == PresentationMode::kLegacyCustom) {
      OCMExpect([consistency_default_account_coordinator_mock_
          setLayoutDelegate:(id)coordinator_]);
    }
    OCMExpect([consistency_default_account_coordinator_mock_ start]);
    OCMStub([consistency_default_account_coordinator_mock_ viewController])
        .andReturn(default_account_view_controller);
    // Setup the mediator.
    OCMExpect([(id)mediator_mock_ alloc]).andReturn(mediator_mock_);
    OCMExpect(
        [mediator_mock_
            initWithAccountManagerService:ios::OCM::AnyPointer<
                                              ChromeAccountManagerService>()
                    authenticationService:ios::OCM::AnyPointer<
                                              AuthenticationService>()
                          identityManager:ios::OCM::AnyPointer<
                                              signin::IdentityManager>()
                        accountReconcilor:ios::OCM::AnyPointer<
                                              AccountReconcilor>()
                          userPrefService:ios::OCM::AnyPointer<PrefService>()
                              accessPoint:access_point_
                     prepareChangeProfile:nil
                     continuationProvider:NotReachedContinuationProvider()])
        .ignoringNonObjectArgs()
        .andReturn(mediator_mock_);
    OCMExpect([base_view_controller_mock_ presentViewController:[OCMArg any]
                                                       animated:YES
                                                     completion:nil]);
    OCMExpect([mediator_mock_ setDelegate:(id)coordinator_]);
    [coordinator_ start];
  }

  // Sets up expectations for `coordinator_` dismissing its navigation
  // controller and stopping its child coordinator and mediator with
  // `expected_result`.
  void ExpectStopCoordinator(
      bool dismiss_animated,
      id dismiss_completion,
      SigninCoordinatorResult expected_result,
      PresentationMode presentation_mode = PresentationMode::kLegacyCustom) {
    OCMExpect([base_view_controller_mock_
        dismissViewControllerAnimated:dismiss_animated
                           completion:dismiss_completion]);
    UINavigationController* navigation_controller_mock =
        NavigationControllerMock(presentation_mode);
    // Expect the navigation controller delegates to be reset.
    OCMExpect([navigation_controller_mock setDelegate:nil]);
    switch (presentation_mode) {
      case PresentationMode::kLegacyCustom:
        OCMExpect([navigation_controller_mock setTransitioningDelegate:nil]);
        break;
      case PresentationMode::kFormSheetWithoutSwipe:
        // Neither `transitioningDelegate` nor
        // `presentationController.delegate` is set.
        break;
      case PresentationMode::kFormSheetWithSwipe:
        OCMExpect([presentation_controller_mock_ setDelegate:nil]);
        break;
    }
    // Expect account coordinator delegates to be reset.
    OCMExpect([consistency_default_account_coordinator_mock_ setDelegate:nil]);
    if (presentation_mode == PresentationMode::kLegacyCustom) {
      OCMExpect([consistency_default_account_coordinator_mock_
          setLayoutDelegate:nil]);
    }
    OCMExpect([consistency_default_account_coordinator_mock_ stop]);
    // Expect the mediator to be stopped and the delegate to be reset.
    OCMExpect([mediator_mock_ setDelegate:nil]);
    OCMExpect([[(id)mediator_mock_ ignoringNonObjectArgs]
                  disconnectWithResult:base::unexpected(expected_result)])
        .andCallBlockWithParameterAtIndex(
            const SigninCoordinatorResultOrIdentity, 0,
            ^(const SigninCoordinatorResultOrIdentity* result) {
              EXPECT_EQ(*result, base::unexpected(expected_result));
            });
  }

  // Returns coordinator_ as a ConsistencyDefaultAccountCoordinatorDelegate.
  id<ConsistencyDefaultAccountCoordinatorDelegate>
  GetConsistencyDefaultAccountCoordinatorDelegate() {
    return static_cast<id<ConsistencyDefaultAccountCoordinatorDelegate>>(
        coordinator_);
  }

  // Returns coordinator_ as a ConsistencyPromoSigninMediatorDelegate.
  id<ConsistencyPromoSigninMediatorDelegate>
  GetConsistencyPromoSigninMediatorDelegate() {
    return static_cast<id<ConsistencyPromoSigninMediatorDelegate>>(
        coordinator_);
  }

 protected:
  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  ProfileState* profile_state_;
  SceneState* scene_state_;
  std::unique_ptr<TestBrowser> browser_;
  ConsistencyPromoSigninCoordinator* coordinator_ = nil;
  ConsistencyPromoSigninMediator* mediator_mock_ = nil;
  UIViewController* base_view_controller_mock_ = nil;
  const signin_metrics::AccessPoint access_point_ =
      signin_metrics::AccessPoint::kStartPage;
  ConsistencyDefaultAccountCoordinator*
      consistency_default_account_coordinator_mock_ = nil;
  ConsistencySheetNavigationController*
      consistency_sheet_navigation_controller_mock_ = nil;
  SelfSizingFormSheetNavigationController*
      form_sheet_navigation_controller_mock_ = nil;
  UIPresentationController* presentation_controller_mock_ = nil;
};

// Tests that all coordinators are stopped and delegates are set to nil when
// cancelling ConsistencyPromoSigninCoordinator.
// See crbug.com/372272374.
TEST_F(ConsistencyPromoSigninCoordinatorTest, StartAndCancel) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kConsistencySigninFormSheet);
  __block SigninCoordinatorResultOrIdentity coordinator_result =
      base::unexpected(SigninCoordinatorResultInterrupted);
  __block bool signin_completion_called = false;
  coordinator_.signinCompletion = ^(SigninCoordinator* coordinator,
                                    SigninCoordinatorResultOrIdentity result) {
    coordinator_result = std::move(result);
    signin_completion_called = true;
  };
  StartCoordinator(nil);
  // Simulate cancel from the user.
  ExpectStopCoordinator(/*dismiss_animated=*/true, [OCMArg invokeBlock],
                        SigninCoordinatorResultCanceledByUser);
  // Call the cancel skip method.
  [GetConsistencyDefaultAccountCoordinatorDelegate()
      consistencyDefaultAccountCoordinatorSkip:
          consistency_default_account_coordinator_mock_];
  // Expect the sign-in completion block called.
  EXPECT_TRUE(signin_completion_called);
  EXPECT_EQ(base::unexpected(SigninCoordinatorResultCanceledByUser),
            coordinator_result);
  EXPECT_TRUE(scene_state_.signinInProgress);
  [coordinator_ stop];
  coordinator_ = nil;
  EXPECT_FALSE(scene_state_.signinInProgress);
}

// Tests that `ConsistencyPromoSigninCoordinator` passes `prefilledEmail` to
// `ConsistencyDefaultAccountCoordinator`.
TEST_F(ConsistencyPromoSigninCoordinatorTest, PrefilledEmailForwarded) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kConsistencySigninFormSheet);
  NSString* prefilled_email = @"user@example.com";
  coordinator_ = [[ConsistencyPromoSigninCoordinator alloc]
      initWithBaseViewController:base_view_controller_mock_
                         browser:browser_.get()
                    contextStyle:SigninContextStyle::kDefault
                     accessPoint:access_point_
                  prefilledEmail:prefilled_email
            confirmChangeProfile:nil
            prepareChangeProfile:nil
            continuationProvider:NotReachedContinuationProvider()];
  coordinator_.signinCompletion = ^(SigninCoordinator* coordinator,
                                    SigninCoordinatorResultOrIdentity result) {
  };

  StartCoordinator(prefilled_email);

  ExpectStopCoordinator(/*dismiss_animated=*/false, nil,
                        SigninCoordinatorResultInterrupted);

  [coordinator_ stop];
  coordinator_ = nil;
}

// Tests that `ConsistencyPromoSigninCoordinator` uses a non-dismissible form
// sheet when `kConsistencySigninFormSheet` is enabled with interactive
// dismissal disabled.
TEST_F(ConsistencyPromoSigninCoordinatorTest,
       FormSheetPresentationSwipeToDismissDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kConsistencySigninFormSheet,
      {{kConsistencySigninFormSheetAllowSwipeToDismissParam, "false"}});
  coordinator_.signinCompletion = ^(SigninCoordinator* coordinator,
                                    SigninCoordinatorResultOrIdentity result) {
  };

  StartCoordinator(nil, PresentationMode::kFormSheetWithoutSwipe);
  ExpectStopCoordinator(/*dismiss_animated=*/false, nil,
                        SigninCoordinatorResultInterrupted,
                        PresentationMode::kFormSheetWithoutSwipe);

  [coordinator_ stop];
  coordinator_ = nil;
}

// Tests that `ConsistencyPromoSigninCoordinator` allows interactive dismissal
// when `kConsistencySigninFormSheet` is enabled with interactive dismissal
// allowed, blocks dismissal while sign-in is in progress, and cancels on
// dismissal.
TEST_F(ConsistencyPromoSigninCoordinatorTest,
       FormSheetPresentationSwipeToDismissAllowed) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kConsistencySigninFormSheet,
      {{kConsistencySigninFormSheetAllowSwipeToDismissParam, "true"}});
  __block SigninCoordinatorResultOrIdentity coordinator_result =
      base::unexpected(SigninCoordinatorResultInterrupted);
  __block bool signin_completion_called = false;
  coordinator_.signinCompletion = ^(SigninCoordinator* coordinator,
                                    SigninCoordinatorResultOrIdentity result) {
    coordinator_result = std::move(result);
    signin_completion_called = true;
  };

  StartCoordinator(nil, PresentationMode::kFormSheetWithSwipe);

  id<UIAdaptivePresentationControllerDelegate> presentation_delegate =
      static_cast<id<UIAdaptivePresentationControllerDelegate>>(coordinator_);
  OCMExpect([mediator_mock_ isSigninInProgress]).andReturn(NO);
  EXPECT_TRUE([presentation_delegate
      presentationControllerShouldDismiss:presentation_controller_mock_]);

  // Dismissal is blocked while sign-in is in progress.
  OCMExpect([mediator_mock_ isSigninInProgress]).andReturn(YES);
  EXPECT_FALSE([presentation_delegate
      presentationControllerShouldDismiss:presentation_controller_mock_]);

  // Dismissal is re-enabled after sign-in ends.
  OCMExpect([mediator_mock_ isSigninInProgress]).andReturn(NO);
  EXPECT_TRUE([presentation_delegate
      presentationControllerShouldDismiss:presentation_controller_mock_]);

  // Simulate interactive dismissal.
  OCMExpect([form_sheet_navigation_controller_mock_ setDelegate:nil]);
  OCMExpect([presentation_controller_mock_ setDelegate:nil]);
  OCMExpect([mediator_mock_ setDelegate:nil]);
  OCMExpect([mediator_mock_ disconnectWithSwipeDismissal]);
  [presentation_delegate
      presentationControllerDidDismiss:presentation_controller_mock_];

  EXPECT_TRUE(signin_completion_called);
  EXPECT_EQ(base::unexpected(SigninCoordinatorResultCanceledByUser),
            coordinator_result);

  OCMExpect([consistency_default_account_coordinator_mock_ setDelegate:nil]);
  OCMExpect([consistency_default_account_coordinator_mock_ stop]);
  [coordinator_ stop];
  coordinator_ = nil;
}

}  // namespace
