// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/default_browser/promo/generic/coordinator/default_browser_generic_promo_coordinator.h"

#import "base/apple/foundation_util.h"
#import "base/memory/raw_ptr.h"
#import "base/test/ios/wait_util.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/metrics/user_action_tester.h"
#import "base/test/scoped_feature_list.h"
#import "components/feature_engagement/public/event_constants.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "components/feature_engagement/test/mock_tracker.h"
#import "ios/chrome/browser/default_browser/model/features.h"
#import "ios/chrome/browser/default_browser/model/utils.h"
#import "ios/chrome/browser/default_browser/promo/generic/coordinator/default_browser_generic_promo_mediator.h"
#import "ios/chrome/browser/default_browser/promo/generic/public/default_browser_generic_promo_commands.h"
#import "ios/chrome/browser/default_browser/promo/ui/default_browser_instructions_view_controller.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/picture_in_picture/public/picture_in_picture_configuration.h"
#import "ios/chrome/browser/picture_in_picture/public/picture_in_picture_constants.h"
#import "ios/chrome/browser/promos_manager/model/constants.h"
#import "ios/chrome/browser/promos_manager/model/mock_promos_manager.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager_factory.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/picture_in_picture_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/common/ui/button_stack/button_stack_action_delegate.h"
#import "ios/chrome/common/ui/button_stack/button_stack_constants.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util.h"

#pragma mark - Fixture.

// Fixture to test DefaultBrowserGenericPromoCoordinator.
class DefaultBrowserGenericPromoCoordinatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        feature_engagement::TrackerFactory::GetInstance(),
        base::BindOnce(
            &std::make_unique<feature_engagement::test::MockTracker>));
    builder.AddTestingFactory(
        PromosManagerFactory::GetInstance(),
        base::BindOnce(
            &std::make_unique<testing::NiceMock<MockPromosManager>>));

    profile_ = std::move(builder).Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());
    view_controller_ = [[UIViewController alloc] init];
    [scoped_key_window_.Get() setRootViewController:view_controller_];

    mock_tracker_ = static_cast<feature_engagement::test::MockTracker*>(
        feature_engagement::TrackerFactory::GetForProfile(profile_.get()));
    mock_promos_manager_ = static_cast<MockPromosManager*>(
        PromosManagerFactory::GetForProfile(profile_.get()));

    coordinator_ = [[DefaultBrowserGenericPromoCoordinator alloc]
        initWithBaseViewController:view_controller_
                           browser:browser_.get()];
    default_browser_generic_promo_handler_ =
        OCMStrictProtocolMock(@protocol(DefaultBrowserGenericPromoCommands));
    coordinator_.handler = default_browser_generic_promo_handler_;
  }

  void TearDown() override {
    if (coordinator_) {
      [coordinator_ stop];
      coordinator_ = nil;
    }
    PlatformTest::TearDown();
  }

  // Starts the coordinator and returns the promo it presents.
  DefaultBrowserInstructionsViewController* StartAndGetPromo() {
    [coordinator_ start];
    return base::apple::ObjCCast<DefaultBrowserInstructionsViewController>(
        view_controller_.presentedViewController);
  }

  // Returns the button of `promo` with `accessibility_identifier`, if any.
  UIButton* FindButton(DefaultBrowserInstructionsViewController* promo,
                       NSString* accessibility_identifier) {
    return chrome_test_util::FindViewById<UIButton>(promo.view,
                                                    accessibility_identifier);
  }

  // Returns whether `promo` displays a visible button with
  // `accessibility_identifier`.
  bool IsButtonVisible(DefaultBrowserInstructionsViewController* promo,
                       NSString* accessibility_identifier) {
    UIButton* button = FindButton(promo, accessibility_identifier);
    return button && !button.hidden;
  }

  // Taps the button of `promo` with `accessibility_identifier`.
  void TapButton(DefaultBrowserInstructionsViewController* promo,
                 NSString* accessibility_identifier) {
    UIButton* button = FindButton(promo, accessibility_identifier);
    ASSERT_NSNE(nil, button);
    ASSERT_FALSE(button.hidden);
    [button sendActionsForControlEvents:UIControlEventTouchUpInside];
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  DefaultBrowserGenericPromoCoordinator* coordinator_;
  ScopedKeyWindow scoped_key_window_;
  UIViewController* view_controller_;
  raw_ptr<feature_engagement::test::MockTracker> mock_tracker_;
  raw_ptr<MockPromosManager> mock_promos_manager_;
  id<DefaultBrowserGenericPromoCommands> default_browser_generic_promo_handler_;
};

#pragma mark - Tests.

// Tests that the promo is presented without the "Remind me later" button by
// default, and that its impression is recorded.
TEST_F(DefaultBrowserGenericPromoCoordinatorTest, TestImpression) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;

  DefaultBrowserInstructionsViewController* promo = StartAndGetPromo();
  ASSERT_NSNE(nil, promo);

  EXPECT_TRUE(
      IsButtonVisible(promo, kButtonStackPrimaryActionAccessibilityIdentifier));
  EXPECT_TRUE(IsButtonVisible(
      promo, kButtonStackSecondaryActionAccessibilityIdentifier));
  EXPECT_FALSE(IsButtonVisible(
      promo, kButtonStackTertiaryActionAccessibilityIdentifier));
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "IOS.DefaultBrowserVideoPromo.Appear"));
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "IOS.DefaultBrowserVideoPromo.Fullscreen.Impression"));
  histogram_tester.ExpectUniqueSample("IOS.DefaultBrowserPromo.Shown",
                                      IOSDefaultBrowserPromoType::kGeneral, 1);
}

// Tests that the primary action opens the default browser settings flow and
// hides the promo.
TEST_F(DefaultBrowserGenericPromoCoordinatorTest, TestPrimaryAction) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;
  id pip_handler = OCMProtocolMock(@protocol(PictureInPictureCommands));
  [browser_->GetCommandDispatcher()
      startDispatchingToTarget:pip_handler
                   forProtocol:@protocol(PictureInPictureCommands)];

  DefaultBrowserInstructionsViewController* promo = StartAndGetPromo();
  ASSERT_NSNE(nil, promo);
  id mediator = OCMClassMock([DefaultBrowserGenericPromoMediator class]);
  coordinator_.mediator = mediator;

  // The instructions are shown in Picture-in-Picture over the Default Apps
  // settings when available. Otherwise, the mediator opens the app settings.
  if (IsDefaultAppsDestinationAvailable()) {
    OCMExpect([pip_handler
        showPictureInPictureWithConfig:
            [OCMArg checkWithBlock:^BOOL(
                        PictureInPictureConfiguration* config) {
              return config.feature == PictureInPictureFeature::kDefaultBrowser;
            }]]);
    OCMReject([mediator didTapPrimaryActionButton:YES]);
    OCMReject([mediator didTapPrimaryActionButton:NO]);
  } else {
    OCMExpect([mediator didTapPrimaryActionButton:NO]);
    OCMReject([pip_handler showPictureInPictureWithConfig:[OCMArg any]]);
  }
  OCMExpect([default_browser_generic_promo_handler_ hidePromo]);

  TapButton(promo, kButtonStackPrimaryActionAccessibilityIdentifier);

  EXPECT_OCMOCK_VERIFY(pip_handler);
  EXPECT_OCMOCK_VERIFY(mediator);
  EXPECT_OCMOCK_VERIFY((id)default_browser_generic_promo_handler_);
  EXPECT_EQ(IOSDefaultBrowserPromoAction::kActionButton,
            DefaultBrowserPromoLastAction());
  EXPECT_EQ(IOSDefaultBrowserPromoSurface::kFullscreenGeneric,
            DefaultBrowserPromoLastActionSurface());
  EXPECT_EQ(1,
            user_action_tester.GetActionCount(
                "IOS.DefaultBrowserVideoPromo.Fullscreen.OpenSettingsTapped"));
  histogram_tester.ExpectUniqueSample(
      "IOS.DefaultBrowserVideoPromo.Fullscreen",
      IOSDefaultBrowserVideoPromoAction::kPrimaryActionTapped, 1);
}

// Tests that the secondary action hides the promo.
TEST_F(DefaultBrowserGenericPromoCoordinatorTest, TestSecondaryAction) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;
  DefaultBrowserInstructionsViewController* promo = StartAndGetPromo();
  ASSERT_NSNE(nil, promo);
  OCMExpect([default_browser_generic_promo_handler_ hidePromo]);

  TapButton(promo, kButtonStackSecondaryActionAccessibilityIdentifier);

  EXPECT_OCMOCK_VERIFY((id)default_browser_generic_promo_handler_);
  EXPECT_EQ(IOSDefaultBrowserPromoAction::kCancel,
            DefaultBrowserPromoLastAction());
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "IOS.DefaultBrowserVideoPromo.Fullscreen.Dismiss"));
  histogram_tester.ExpectUniqueSample(
      "IOS.DefaultBrowserVideoPromo.Fullscreen",
      IOSDefaultBrowserVideoPromoAction::kSecondaryActionTapped, 1);
}

// Tests that the proper metrics, FET events, and Promos Manager registration
// happen when tapping "Remind me later".
TEST_F(DefaultBrowserGenericPromoCoordinatorTest, TestRemindMeLater) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {feature_engagement::kIPHiOSPromoDefaultBrowserReminderFeature}, {});
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;

  EXPECT_NSEQ(nil, view_controller_.presentedViewController);

  coordinator_.promoWasFromRemindMeLater = NO;
  DefaultBrowserInstructionsViewController* promo = StartAndGetPromo();
  ASSERT_NSNE(nil, promo);
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "IOS.DefaultBrowserVideoPromo.Appear"));

  // Prepare to tap tertiary action.
  EXPECT_CALL(
      *mock_tracker_,
      NotifyEvent(
          feature_engagement::events::kDefaultBrowserPromoRemindMeLater));
  EXPECT_CALL(*mock_promos_manager_,
              RegisterPromoForSingleDisplay(
                  promos_manager::Promo::DefaultBrowserRemindMeLater));
  OCMExpect([default_browser_generic_promo_handler_ hidePromo]);

  TapButton(promo, kButtonStackTertiaryActionAccessibilityIdentifier);

  EXPECT_OCMOCK_VERIFY((id)default_browser_generic_promo_handler_);
  EXPECT_EQ(IOSDefaultBrowserPromoAction::kRemindMeLater,
            DefaultBrowserPromoLastAction());
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "IOS.DefaultBrowserVideoPromo.Fullscreen.RemindMeLater"));
  histogram_tester.ExpectUniqueSample(
      "IOS.DefaultBrowserVideoPromo.Fullscreen",
      IOSDefaultBrowserVideoPromoAction::kTertiaryActionTapped, 1);
}

// Tests that swiping the promo down does not stop the coordinator prematurely
// in `-didDismissButtonStackViewController` and records swipe-down metrics in
// `-presentationControllerDidDismiss:`.
TEST_F(DefaultBrowserGenericPromoCoordinatorTest, TestSwipeDown) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;
  DefaultBrowserInstructionsViewController* promo = StartAndGetPromo();
  ASSERT_NSNE(nil, promo);

  // During a swipe-down, `-viewDidDisappear:` notifies the button stack
  // delegate before UIKit invokes `-presentationControllerDidDismiss:`. Because
  // `default_browser_generic_promo_handler_` is strict, calling `-hidePromo`
  // here would fail the test.
  [promo.actionDelegate didDismissButtonStackViewController];

  OCMExpect([default_browser_generic_promo_handler_ hidePromo]);
  UIPresentationController* presentation_controller =
      promo.presentationController;
  [presentation_controller.delegate
      presentationControllerDidDismiss:presentation_controller];

  EXPECT_OCMOCK_VERIFY((id)default_browser_generic_promo_handler_);
  EXPECT_EQ(IOSDefaultBrowserPromoAction::kDismiss,
            DefaultBrowserPromoLastAction());
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "IOS.DefaultBrowserVideoPromo.Fullscreen.Dismiss"));
  histogram_tester.ExpectUniqueSample(
      "IOS.DefaultBrowserVideoPromo.Fullscreen",
      IOSDefaultBrowserVideoPromoAction::kSwipeDown, 1);
}

// Tests that the promo shown from a reminder cannot be postponed again, and
// that stopping it notifies the Promos Manager without directly dismissing the
// FET feature (which the Promos Manager handles).
TEST_F(DefaultBrowserGenericPromoCoordinatorTest, TestShownFromRemindMeLater) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {feature_engagement::kIPHiOSPromoDefaultBrowserReminderFeature}, {});
  coordinator_.promoWasFromRemindMeLater = YES;

  DefaultBrowserInstructionsViewController* promo = StartAndGetPromo();
  ASSERT_NSNE(nil, promo);
  EXPECT_FALSE(IsButtonVisible(
      promo, kButtonStackTertiaryActionAccessibilityIdentifier));

  EXPECT_CALL(*mock_tracker_, Dismissed(testing::_)).Times(0);
  ON_CALL(*mock_promos_manager_, CurrentPromo())
      .WillByDefault(
          testing::Return(promos_manager::Promo::DefaultBrowserRemindMeLater));
  EXPECT_CALL(*mock_promos_manager_, PromoWasDismissed());
  [coordinator_ stop];
  coordinator_ = nil;
  testing::Mock::VerifyAndClearExpectations(mock_promos_manager_);
  testing::Mock::VerifyAndClearExpectations(mock_tracker_);
}

// Tests that the promo shown from the off-cycle trigger gives the Default Apps
// instructions, and that stopping it notifies the Promos Manager without
// directly dismissing the FET feature (which the Promos Manager handles).
TEST_F(DefaultBrowserGenericPromoCoordinatorTest,
       TestShownFromOffCycleTrigger) {
  if (!IsDefaultAppsDestinationAvailable()) {
    GTEST_SKIP() << "The off-cycle promo requires iOS 18.3+.";
  }
  coordinator_.promoWasFromOffCycleTrigger = YES;

  DefaultBrowserInstructionsViewController* promo = StartAndGetPromo();
  ASSERT_NSNE(nil, promo);
  EXPECT_NSNE(
      nil,
      chrome_test_util::FindLabelWithText(
          promo.view,
          l10n_util::GetNSString(
              IDS_IOS_DEFAULT_BROWSER_VIDEO_PROMO_DEFAULT_APPS_SUBTITLE_TEXT)));

  EXPECT_CALL(*mock_tracker_, Dismissed(testing::_)).Times(0);
  ON_CALL(*mock_promos_manager_, CurrentPromo())
      .WillByDefault(
          testing::Return(promos_manager::Promo::DefaultBrowserOffCycle));
  EXPECT_CALL(*mock_promos_manager_, PromoWasDismissed());
  [coordinator_ stop];
  coordinator_ = nil;
  testing::Mock::VerifyAndClearExpectations(mock_promos_manager_);
  testing::Mock::VerifyAndClearExpectations(mock_tracker_);
}

// Tests that stopping the coordinator dismisses the promo and notifies the
// Promos Manager.
TEST_F(DefaultBrowserGenericPromoCoordinatorTest, TestStop) {
  ASSERT_NSNE(nil, StartAndGetPromo());
  ON_CALL(*mock_promos_manager_, CurrentPromo())
      .WillByDefault(testing::Return(promos_manager::Promo::DefaultBrowser));
  EXPECT_CALL(*mock_promos_manager_, PromoWasDismissed());

  [coordinator_ stop];
  coordinator_ = nil;

  testing::Mock::VerifyAndClearExpectations(mock_promos_manager_);
  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^{
        return view_controller_.presentedViewController == nil;
      }));
}
