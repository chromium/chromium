// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/level_up/coordinator/level_up_coordinator.h"

#import <UIKit/UIKit.h>

#import <memory>
#import <optional>
#import <utility>

#import "base/functional/bind.h"
#import "base/memory/raw_ptr.h"
#import "base/test/metrics/histogram_tester.h"
#import "components/feature_engagement/test/mock_tracker.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/level_up/model/level_up_metrics.h"
#import "ios/chrome/browser/level_up/public/level_up_entry_point.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/level_up_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_sign_in_commands.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/common/ui/promo_style/constants.h"
#import "ios/chrome/common/ui/promo_style/promo_style_view_controller_delegate.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {

class LevelUpCoordinatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        feature_engagement::TrackerFactory::GetInstance(),
        base::BindOnce(
            &std::make_unique<
                testing::NiceMock<feature_engagement::test::MockTracker>>));
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    profile_ = profile_manager_.AddProfileWithBuilder(std::move(builder));

    browser_.emplace(profile_.get());
    base_view_controller_ = [[UIViewController alloc] init];

    mock_level_up_handler_ = OCMStrictProtocolMock(@protocol(LevelUpCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_level_up_handler_
                     forProtocol:@protocol(LevelUpCommands)];

    mock_scene_signin_handler_ =
        OCMStrictProtocolMock(@protocol(SceneSignInCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_scene_signin_handler_
                     forProtocol:@protocol(SceneSignInCommands)];
  }

  void TearDown() override {
    [coordinator_ stop];
    coordinator_ = nil;
    EXPECT_OCMOCK_VERIFY((id)mock_level_up_handler_);
    EXPECT_OCMOCK_VERIFY((id)mock_scene_signin_handler_);
    mock_level_up_handler_ = nil;
    mock_scene_signin_handler_ = nil;
    base_view_controller_ = nil;
    browser_.reset();
    profile_ = nullptr;
    PlatformTest::TearDown();
  }

  // Creates and starts a `LevelUpCoordinator` for `entry_point`.
  void StartCoordinator(LevelUpEntryPoint entry_point) {
    coordinator_ = [[LevelUpCoordinator alloc]
        initWithBaseViewController:base_view_controller_
                           browser:&browser_.value()
                        entryPoint:entry_point];
    [coordinator_ start];
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> profile_ = nullptr;
  std::optional<TestBrowser> browser_;
  UIViewController* base_view_controller_ = nil;
  id<LevelUpCommands> mock_level_up_handler_ = nil;
  id<SceneSignInCommands> mock_scene_signin_handler_ = nil;
  LevelUpCoordinator* coordinator_ = nil;
};

// Tests that starting the coordinator from the Promos Manager records `kPromo`
// when the Level Up promo screen is displayed.
TEST_F(LevelUpCoordinatorTest, RecordsPromoEntryPointWhenShownFromPromo) {
  base::HistogramTester histogram_tester;
  profile_->GetPrefs()->SetBoolean(prefs::kLevelUpOptIn, false);

  StartCoordinator(LevelUpEntryPoint::kPromo);

  histogram_tester.ExpectUniqueSample(kLevelUpPromoEntryPointHistogram,
                                      LevelUpPromoEntryPoint::kPromo, 1);
}

// Tests that starting the coordinator from the overflow menu records
// `kOverflowMenu` when the Level Up promo screen is displayed.
TEST_F(LevelUpCoordinatorTest,
       RecordsOverflowMenuEntryPointWhenShownFromOverflowMenu) {
  base::HistogramTester histogram_tester;
  profile_->GetPrefs()->SetBoolean(prefs::kLevelUpOptIn, false);

  StartCoordinator(LevelUpEntryPoint::kOverflowMenu);

  histogram_tester.ExpectUniqueSample(kLevelUpPromoEntryPointHistogram,
                                      LevelUpPromoEntryPoint::kOverflowMenu, 1);
}

// Tests that starting the coordinator from the Magic Stack records
// `kMagicStack` when the Level Up promo screen is displayed.
TEST_F(LevelUpCoordinatorTest,
       RecordsMagicStackEntryPointWhenShownFromMagicStack) {
  base::HistogramTester histogram_tester;
  profile_->GetPrefs()->SetBoolean(prefs::kLevelUpOptIn, false);

  StartCoordinator(LevelUpEntryPoint::kMagicStack);

  histogram_tester.ExpectUniqueSample(kLevelUpPromoEntryPointHistogram,
                                      LevelUpPromoEntryPoint::kMagicStack, 1);
}

// Tests that starting the coordinator from the snackbar records `kSnackbar`
// when the Level Up promo screen is displayed.
TEST_F(LevelUpCoordinatorTest, RecordsSnackbarEntryPointWhenShownFromSnackbar) {
  base::HistogramTester histogram_tester;
  profile_->GetPrefs()->SetBoolean(prefs::kLevelUpOptIn, false);

  StartCoordinator(LevelUpEntryPoint::kSnackbar);

  histogram_tester.ExpectUniqueSample(kLevelUpPromoEntryPointHistogram,
                                      LevelUpPromoEntryPoint::kSnackbar, 1);
}

// Tests that starting the coordinator when the user has already opted in does
// not record a promo entry point sample.
TEST_F(LevelUpCoordinatorTest, DoesNotRecordPromoEntryPointWhenAlreadyOptedIn) {
  base::HistogramTester histogram_tester;
  profile_->GetPrefs()->SetBoolean(prefs::kLevelUpOptIn, true);
  OCMExpect([mock_scene_signin_handler_ showSignin:[OCMArg any]
                                baseViewController:base_view_controller_]);

  StartCoordinator(LevelUpEntryPoint::kOverflowMenu);

  histogram_tester.ExpectTotalCount(kLevelUpPromoEntryPointHistogram, 0);
}

// Tests that tapping the primary action button on a promo opened from the
// Promos Manager records both the aggregate and `.Promo` action histograms.
TEST_F(LevelUpCoordinatorTest, RecordsPrimaryActionForPromoEntryPoint) {
  base::HistogramTester histogram_tester;
  profile_->GetPrefs()->SetBoolean(prefs::kLevelUpOptIn, false);
  StartCoordinator(LevelUpEntryPoint::kPromo);

  ASSERT_TRUE([coordinator_
      conformsToProtocol:@protocol(PromoStyleViewControllerDelegate)]);
  [(id<PromoStyleViewControllerDelegate>)
          coordinator_ didTapPrimaryActionButton];

  histogram_tester.ExpectUniqueSample(
      kLevelUpPromoActionHistogram, PromoStyleSheetAction::kPrimaryButtonTapped,
      1);
  histogram_tester.ExpectUniqueSample(
      kLevelUpPromoActionPromoHistogram,
      PromoStyleSheetAction::kPrimaryButtonTapped, 1);
  histogram_tester.ExpectTotalCount(kLevelUpPromoActionOverflowMenuHistogram,
                                    0);
  histogram_tester.ExpectTotalCount(kLevelUpPromoActionMagicStackHistogram, 0);
  histogram_tester.ExpectTotalCount(kLevelUpPromoActionSnackbarHistogram, 0);
}

// Tests that tapping the dismiss button on a promo opened from the overflow
// menu records both the aggregate and `.OverflowMenu` action histograms.
TEST_F(LevelUpCoordinatorTest, RecordsDismissActionForOverflowMenuEntryPoint) {
  base::HistogramTester histogram_tester;
  profile_->GetPrefs()->SetBoolean(prefs::kLevelUpOptIn, false);
  StartCoordinator(LevelUpEntryPoint::kOverflowMenu);
  OCMExpect([mock_level_up_handler_ dismissLevelUp]);

  ASSERT_TRUE([coordinator_
      conformsToProtocol:@protocol(PromoStyleViewControllerDelegate)]);
  [(id<PromoStyleViewControllerDelegate>)coordinator_ didTapDismissButton];

  histogram_tester.ExpectUniqueSample(
      kLevelUpPromoActionHistogram, PromoStyleSheetAction::kDismissButtonTapped,
      1);
  histogram_tester.ExpectUniqueSample(
      kLevelUpPromoActionOverflowMenuHistogram,
      PromoStyleSheetAction::kDismissButtonTapped, 1);
  histogram_tester.ExpectTotalCount(kLevelUpPromoActionPromoHistogram, 0);
  histogram_tester.ExpectTotalCount(kLevelUpPromoActionMagicStackHistogram, 0);
  histogram_tester.ExpectTotalCount(kLevelUpPromoActionSnackbarHistogram, 0);
}

// Tests that dismissing a promo via swipe down records both the aggregate and
// entry-point-specific action histograms.
TEST_F(LevelUpCoordinatorTest, RecordsSwipeDismissActionForPromoEntryPoint) {
  base::HistogramTester histogram_tester;
  profile_->GetPrefs()->SetBoolean(prefs::kLevelUpOptIn, false);
  StartCoordinator(LevelUpEntryPoint::kPromo);
  OCMExpect([mock_level_up_handler_ dismissLevelUp]);

  ASSERT_TRUE([coordinator_
      conformsToProtocol:@protocol(UIAdaptivePresentationControllerDelegate)]);
  UIPresentationController* presentation_controller =
      [[UIPresentationController alloc]
          initWithPresentedViewController:[[UIViewController alloc] init]
                 presentingViewController:base_view_controller_];
  [(id<UIAdaptivePresentationControllerDelegate>)coordinator_
      presentationControllerDidDismiss:presentation_controller];

  histogram_tester.ExpectUniqueSample(
      kLevelUpPromoActionHistogram, PromoStyleSheetAction::kDismissViaSwipe, 1);
  histogram_tester.ExpectUniqueSample(kLevelUpPromoActionPromoHistogram,
                                      PromoStyleSheetAction::kDismissViaSwipe,
                                      1);
  histogram_tester.ExpectTotalCount(kLevelUpPromoActionOverflowMenuHistogram,
                                    0);
  histogram_tester.ExpectTotalCount(kLevelUpPromoActionMagicStackHistogram, 0);
  histogram_tester.ExpectTotalCount(kLevelUpPromoActionSnackbarHistogram, 0);
}

// Tests that tapping the dismiss button on a promo opened from the Magic Stack
// records both the aggregate and `.MagicStack` action histograms.
TEST_F(LevelUpCoordinatorTest, RecordsDismissActionForMagicStackEntryPoint) {
  base::HistogramTester histogram_tester;
  profile_->GetPrefs()->SetBoolean(prefs::kLevelUpOptIn, false);
  StartCoordinator(LevelUpEntryPoint::kMagicStack);
  OCMExpect([mock_level_up_handler_ dismissLevelUp]);

  ASSERT_TRUE([coordinator_
      conformsToProtocol:@protocol(PromoStyleViewControllerDelegate)]);
  [(id<PromoStyleViewControllerDelegate>)coordinator_ didTapDismissButton];

  histogram_tester.ExpectUniqueSample(
      kLevelUpPromoActionHistogram, PromoStyleSheetAction::kDismissButtonTapped,
      1);
  histogram_tester.ExpectUniqueSample(
      kLevelUpPromoActionMagicStackHistogram,
      PromoStyleSheetAction::kDismissButtonTapped, 1);
  histogram_tester.ExpectTotalCount(kLevelUpPromoActionPromoHistogram, 0);
  histogram_tester.ExpectTotalCount(kLevelUpPromoActionOverflowMenuHistogram,
                                    0);
  histogram_tester.ExpectTotalCount(kLevelUpPromoActionSnackbarHistogram, 0);
}

// Tests that tapping the dismiss button on a promo opened from the snackbar
// records both the aggregate and `.Snackbar` action histograms.
TEST_F(LevelUpCoordinatorTest, RecordsDismissActionForSnackbarEntryPoint) {
  base::HistogramTester histogram_tester;
  profile_->GetPrefs()->SetBoolean(prefs::kLevelUpOptIn, false);
  StartCoordinator(LevelUpEntryPoint::kSnackbar);
  OCMExpect([mock_level_up_handler_ dismissLevelUp]);

  ASSERT_TRUE([coordinator_
      conformsToProtocol:@protocol(PromoStyleViewControllerDelegate)]);
  [(id<PromoStyleViewControllerDelegate>)coordinator_ didTapDismissButton];

  histogram_tester.ExpectUniqueSample(
      kLevelUpPromoActionHistogram, PromoStyleSheetAction::kDismissButtonTapped,
      1);
  histogram_tester.ExpectUniqueSample(
      kLevelUpPromoActionSnackbarHistogram,
      PromoStyleSheetAction::kDismissButtonTapped, 1);
  histogram_tester.ExpectTotalCount(kLevelUpPromoActionPromoHistogram, 0);
  histogram_tester.ExpectTotalCount(kLevelUpPromoActionOverflowMenuHistogram,
                                    0);
  histogram_tester.ExpectTotalCount(kLevelUpPromoActionMagicStackHistogram, 0);
}

}  // namespace
