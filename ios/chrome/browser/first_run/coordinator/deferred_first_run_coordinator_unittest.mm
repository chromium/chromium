// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/first_run/coordinator/deferred_first_run_coordinator.h"

#import <UIKit/UIKit.h>

#import <memory>
#import <utility>
#import <vector>

#import "base/apple/foundation_util.h"
#import "base/functional/bind.h"
#import "base/memory/raw_ptr.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/run_until.h"
#import "base/test/scoped_feature_list.h"
#import "base/threading/thread_restrictions.h"
#import "base/values.h"
#import "components/feature_engagement/public/event_constants.h"
#import "components/feature_engagement/test/mock_tracker.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/startup_metric_utils/browser/startup_metric_utils.h"
#import "components/sync/test/test_sync_service.h"
#import "ios/chrome/browser/default_browser/model/utils.h"
#import "ios/chrome/browser/default_browser/model/utils_test_support.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/first_run/model/first_run.h"
#import "ios/chrome/browser/first_run/model/first_run_metrics.h"
#import "ios/chrome/browser/first_run/public/features.h"
#import "ios/chrome/browser/promos_manager/model/constants.h"
#import "ios/chrome/browser/promos_manager/model/mock_promos_manager.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager_factory.h"
#import "ios/chrome/browser/screen/ui_bundled/screen_type.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/promos_manager_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/common/ui/promo_style/promo_style_view_controller.h"
#import "ios/chrome/common/ui/promo_style/promo_style_view_controller_delegate.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {

// Unit tests for `DeferredFirstRunCoordinator`.
class DeferredFirstRunCoordinatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    [UIView setAnimationsEnabled:NO];
    ClearDefaultBrowserPromoData();
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{first_run::kBestFeaturesScreenInFirstRun, {}},
         {kBestOfAppFRE, {{"variant", "2"}}}},
        {});

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    builder.AddTestingFactory(
        feature_engagement::TrackerFactory::GetInstance(),
        base::BindOnce(
            &std::make_unique<
                testing::NiceMock<feature_engagement::test::MockTracker>>));
    builder.AddTestingFactory(
        PromosManagerFactory::GetInstance(),
        base::BindOnce(
            &std::make_unique<testing::StrictMock<MockPromosManager>>));
    profile_ = profile_manager_.AddProfileWithBuilder(std::move(builder));
    mock_tracker_ = static_cast<feature_engagement::test::MockTracker*>(
        feature_engagement::TrackerFactory::GetForProfile(profile_));
    mock_promos_manager_ = static_cast<MockPromosManager*>(
        PromosManagerFactory::GetForProfile(profile_));
    EXPECT_CALL(*mock_promos_manager_, CurrentPromo())
        .Times(testing::AnyNumber())
        .WillRepeatedly(
            testing::Return(promos_manager::Promo::DeferredFirstRun));
    browser_ = std::make_unique<TestBrowser>(profile_);
    base_view_controller_ = [[UIViewController alloc] init];
    [scoped_key_window_.Get() setRootViewController:base_view_controller_];
    mock_promos_manager_handler_ =
        OCMStrictProtocolMock(@protocol(PromosManagerCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_promos_manager_handler_
                     forProtocol:@protocol(PromosManagerCommands)];
  }

  void TearDown() override {
    [coordinator_ stop];
    coordinator_ = nil;
    EXPECT_TRUE(base::test::RunUntil(
        [&] { return base_view_controller_.presentedViewController == nil; }));
    [scoped_key_window_.Get() setRootViewController:nil];
    base_view_controller_ = nil;
    mock_promos_manager_handler_ = nil;
    browser_.reset();
    mock_promos_manager_ = nullptr;
    mock_tracker_ = nullptr;
    profile_ = nullptr;
    ClearDefaultBrowserPromoData();
    [UIView setAnimationsEnabled:YES];
    PlatformTest::TearDown();
  }

  // Persists `screens` into `prefs::kFirstRunDeferredScreens`.
  void SetDeferredScreens(const std::vector<ScreenType>& screens) {
    base::ListValue list;
    for (ScreenType screen : screens) {
      list.Append(static_cast<int>(screen));
    }
    GetApplicationContext()->GetLocalState()->SetList(
        prefs::kFirstRunDeferredScreens, std::move(list));
  }

  // Returns the current contents of `prefs::kFirstRunDeferredScreens`.
  std::vector<ScreenType> GetDeferredScreens() {
    std::vector<ScreenType> screens;
    const base::ListValue& list =
        GetApplicationContext()->GetLocalState()->GetList(
            prefs::kFirstRunDeferredScreens);
    for (const base::Value& entry : list) {
      screens.push_back(static_cast<ScreenType>(entry.GetInt()));
    }
    return screens;
  }

  // Instantiates `coordinator_`.
  void CreateCoordinator() {
    coordinator_ = [[DeferredFirstRunCoordinator alloc]
        initWithBaseViewController:base_view_controller_
                           browser:browser_.get()];
  }

  // Starts `coordinator_` with an eligible deferred `kHistorySync` screen,
  // which requires a signed-in user who has not enabled History Sync, and
  // returns the presented History Sync view controller, or nil if it is not
  // presented.
  PromoStyleViewController* StartWithHistorySyncScreen() {
    FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
    FakeSystemIdentityManager::FromSystemIdentityManager(
        GetApplicationContext()->GetSystemIdentityManager())
        ->AddIdentity(identity);
    AuthenticationServiceFactory::GetForProfile(profile_)->SignIn(
        identity, signin_metrics::AccessPoint::kStartPage);
    static_cast<syncer::TestSyncService*>(
        SyncServiceFactory::GetForProfile(profile_))
        ->GetUserSettings()
        ->SetSelectedTypes(/*sync_everything=*/false, {});
    SetDeferredScreens({ScreenType::kHistorySync});
    CreateCoordinator();
    [coordinator_ start];
    UINavigationController* presented_nav_controller =
        base::apple::ObjCCast<UINavigationController>(
            base_view_controller_.presentedViewController);
    return base::apple::ObjCCast<PromoStyleViewController>(
        presented_nav_controller.topViewController);
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  base::HistogramTester histogram_tester_;
  ScopedKeyWindow scoped_key_window_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> profile_ = nullptr;
  raw_ptr<feature_engagement::test::MockTracker> mock_tracker_ = nullptr;
  raw_ptr<MockPromosManager> mock_promos_manager_ = nullptr;
  std::unique_ptr<TestBrowser> browser_;
  UIViewController* base_view_controller_;
  id mock_promos_manager_handler_;
  DeferredFirstRunCoordinator* coordinator_;
};

// Tests that `DeferredFirstRunCoordinator` presents deferred screens in order,
// progressively removes each screen from `prefs::kFirstRunDeferredScreens` as
// it is shown, avoids `FirstRun.Stage` histograms, notifies
// `kIOSDeferredFirstRunComplete` once the last screen empties the pref, and
// notifies handlers upon completion.
TEST_F(DeferredFirstRunCoordinatorTest,
       PresentsDeferredScreensSequentiallyAndClearsPrefProgressively) {
  SetDeferredScreens(
      {ScreenType::kBestFeatures, ScreenType::kLensAnimatedPromo});
  CreateCoordinator();

  EXPECT_CALL(
      *mock_tracker_,
      NotifyEvent(feature_engagement::events::kIOSDeferredFirstRunComplete))
      .Times(0);
  [coordinator_ start];
  testing::Mock::VerifyAndClearExpectations(mock_tracker_);

  UINavigationController* presented_nav_controller =
      base::apple::ObjCCast<UINavigationController>(
          base_view_controller_.presentedViewController);
  ASSERT_NE(presented_nav_controller, nil);
  EXPECT_EQ(presented_nav_controller.modalPresentationStyle,
            UIModalPresentationFormSheet);

  // `kBestFeatures` was removed when shown; `kLensAnimatedPromo` remains.
  EXPECT_THAT(GetDeferredScreens(),
              ::testing::ElementsAre(ScreenType::kLensAnimatedPromo));

  PromoStyleViewController* first_screen_vc =
      base::apple::ObjCCastStrict<PromoStyleViewController>(
          presented_nav_controller.topViewController);
  ASSERT_NE(first_screen_vc, nil);
  EXPECT_FALSE(first_screen_vc.modalInPresentation);
  histogram_tester_.ExpectTotalCount(first_run::kFirstRunStageHistogram, 0);

  // Completing the first screen advances to `kLensAnimatedPromo`, removes it
  // from `prefs::kFirstRunDeferredScreens`, and notifies the FET event since
  // no screens remain.
  EXPECT_CALL(
      *mock_tracker_,
      NotifyEvent(feature_engagement::events::kIOSDeferredFirstRunComplete))
      .Times(1);
  [first_screen_vc.delegate didTapPrimaryActionButton];
  testing::Mock::VerifyAndClearExpectations(mock_tracker_);
  EXPECT_THAT(GetDeferredScreens(), ::testing::IsEmpty());
  ASSERT_TRUE(base::test::RunUntil([&] {
    return presented_nav_controller.topViewController != first_screen_vc;
  }));

  PromoStyleViewController* second_screen_vc =
      base::apple::ObjCCastStrict<PromoStyleViewController>(
          presented_nav_controller.topViewController);
  ASSERT_NE(second_screen_vc, nil);
  EXPECT_FALSE(second_screen_vc.modalInPresentation);
  histogram_tester_.ExpectTotalCount(first_run::kFirstRunStageHistogram, 0);

  // Completing the final screen notifies `PromosManager` and sends
  // `-hideDeferredFirstRunPromo` without notifying the FET event again.
  EXPECT_CALL(
      *mock_tracker_,
      NotifyEvent(feature_engagement::events::kIOSDeferredFirstRunComplete))
      .Times(0);
  EXPECT_CALL(*mock_promos_manager_, PromoWasDismissed());
  OCMExpect([mock_promos_manager_handler_ hideDeferredFirstRunPromo])
      .andDo(^(NSInvocation* invocation) {
        [coordinator_ stop];
        coordinator_ = nil;
      });

  [second_screen_vc.delegate didTapPrimaryActionButton];
  testing::Mock::VerifyAndClearExpectations(mock_promos_manager_);
  EXPECT_OCMOCK_VERIFY(mock_promos_manager_handler_);
  histogram_tester_.ExpectTotalCount(first_run::kFirstRunStageHistogram, 0);
  histogram_tester_.ExpectBucketCount(
      first_run::kDeferredFirstRunStageHistogram, first_run::kStart, 1);
  histogram_tester_.ExpectBucketCount(
      first_run::kDeferredFirstRunStageHistogram,
      first_run::kBestFeaturesExperienceStart, 1);
  histogram_tester_.ExpectBucketCount(
      first_run::kDeferredFirstRunStageHistogram,
      first_run::kAnimatedLensPromoStart, 1);
  histogram_tester_.ExpectBucketCount(
      first_run::kDeferredFirstRunStageHistogram, first_run::kComplete, 1);
  histogram_tester_.ExpectTotalCount(first_run::kDeferredFirstRunStageHistogram,
                                     4);
  histogram_tester_.ExpectTotalCount(
      first_run::kDeferredFirstRunDaysSinceFirstRunWhenShownHistogram, 0);
}

// Tests that swiping down to dismiss mid-sequence preserves any screens not yet
// shown in `prefs::kFirstRunDeferredScreens`, does not notify
// `kIOSDeferredFirstRunComplete`, and notifies handlers once.
TEST_F(DeferredFirstRunCoordinatorTest,
       SwipeToDismissPreservesUnshownScreensInPref) {
  SetDeferredScreens(
      {ScreenType::kBestFeatures, ScreenType::kLensAnimatedPromo});
  CreateCoordinator();

  EXPECT_CALL(
      *mock_tracker_,
      NotifyEvent(feature_engagement::events::kIOSDeferredFirstRunComplete))
      .Times(0);
  [coordinator_ start];
  UINavigationController* presented_nav_controller =
      base::apple::ObjCCast<UINavigationController>(
          base_view_controller_.presentedViewController);
  ASSERT_NE(presented_nav_controller, nil);
  EXPECT_THAT(GetDeferredScreens(),
              ::testing::ElementsAre(ScreenType::kLensAnimatedPromo));

  EXPECT_CALL(*mock_promos_manager_, PromoWasDismissed());
  OCMExpect([mock_promos_manager_handler_ hideDeferredFirstRunPromo])
      .andDo(^(NSInvocation* invocation) {
        [coordinator_ stop];
        coordinator_ = nil;
      });

  id<UIAdaptivePresentationControllerDelegate> presentation_delegate =
      static_cast<id<UIAdaptivePresentationControllerDelegate>>(coordinator_);
  [presentation_delegate
      presentationControllerDidDismiss:presented_nav_controller
                                           .presentationController];

  testing::Mock::VerifyAndClearExpectations(mock_promos_manager_);
  EXPECT_OCMOCK_VERIFY(mock_promos_manager_handler_);
  EXPECT_THAT(GetDeferredScreens(),
              ::testing::ElementsAre(ScreenType::kLensAnimatedPromo));
  histogram_tester_.ExpectBucketCount(
      first_run::kDeferredFirstRunStageHistogram, first_run::kStart, 1);
  histogram_tester_.ExpectBucketCount(
      first_run::kDeferredFirstRunStageHistogram,
      first_run::kFirstRunInterrupted, 1);
  histogram_tester_.ExpectBucketCount(
      first_run::kDeferredFirstRunStageHistogram, first_run::kComplete, 0);
}

// Tests that swiping down to dismiss on the last deferred screen still notifies
// `kIOSDeferredFirstRunComplete` once when that screen empties
// `prefs::kFirstRunDeferredScreens`.
TEST_F(DeferredFirstRunCoordinatorTest,
       SwipeToDismissOnLastScreenNotifiesDeferredFirstRunCompleteOnce) {
  SetDeferredScreens({ScreenType::kBestFeatures});
  CreateCoordinator();

  EXPECT_CALL(
      *mock_tracker_,
      NotifyEvent(feature_engagement::events::kIOSDeferredFirstRunComplete))
      .Times(1);
  [coordinator_ start];
  testing::Mock::VerifyAndClearExpectations(mock_tracker_);

  UINavigationController* presented_nav_controller =
      base::apple::ObjCCast<UINavigationController>(
          base_view_controller_.presentedViewController);
  ASSERT_NE(presented_nav_controller, nil);
  EXPECT_THAT(GetDeferredScreens(), ::testing::IsEmpty());

  EXPECT_CALL(
      *mock_tracker_,
      NotifyEvent(feature_engagement::events::kIOSDeferredFirstRunComplete))
      .Times(0);
  EXPECT_CALL(*mock_promos_manager_, PromoWasDismissed());
  OCMExpect([mock_promos_manager_handler_ hideDeferredFirstRunPromo])
      .andDo(^(NSInvocation* invocation) {
        [coordinator_ stop];
        coordinator_ = nil;
      });

  id<UIAdaptivePresentationControllerDelegate> presentation_delegate =
      static_cast<id<UIAdaptivePresentationControllerDelegate>>(coordinator_);
  [presentation_delegate
      presentationControllerDidDismiss:presented_nav_controller
                                           .presentationController];

  testing::Mock::VerifyAndClearExpectations(mock_promos_manager_);
  EXPECT_OCMOCK_VERIFY(mock_promos_manager_handler_);
}

// Tests that when `prefs::kFirstRunDeferredScreens` is empty, `-start` does not
// notify `kIOSDeferredFirstRunComplete` and finishes synchronously without
// presenting `_navigationController`.
TEST_F(DeferredFirstRunCoordinatorTest,
       FinishesSynchronouslyWithoutPresentingWhenPrefEmpty) {
  CreateCoordinator();

  EXPECT_CALL(
      *mock_tracker_,
      NotifyEvent(feature_engagement::events::kIOSDeferredFirstRunComplete))
      .Times(0);
  EXPECT_CALL(*mock_promos_manager_, PromoWasDismissed());
  OCMExpect([mock_promos_manager_handler_ hideDeferredFirstRunPromo])
      .andDo(^(NSInvocation* invocation) {
        [coordinator_ stop];
        coordinator_ = nil;
      });

  [coordinator_ start];

  EXPECT_EQ(base_view_controller_.presentedViewController, nil);
  testing::Mock::VerifyAndClearExpectations(mock_promos_manager_);
  EXPECT_OCMOCK_VERIFY(mock_promos_manager_handler_);
  histogram_tester_.ExpectTotalCount(first_run::kDeferredFirstRunStageHistogram,
                                     0);
  histogram_tester_.ExpectTotalCount(
      first_run::kDeferredFirstRunDaysSinceFirstRunWhenShownHistogram, 0);
}

// Tests that when the only deferred screen (`kHistorySync`) is no longer
// eligible because the user is signed out, `-start` removes it before
// presenting, notifies `kIOSDeferredFirstRunComplete` once, and the coordinator
// tears down cleanly without presenting an empty navigation controller.
TEST_F(DeferredFirstRunCoordinatorTest,
       FinishesSynchronouslyWhenHistorySyncSkipsWhileSignedOut) {
  SetDeferredScreens({ScreenType::kHistorySync});
  CreateCoordinator();

  EXPECT_CALL(
      *mock_tracker_,
      NotifyEvent(feature_engagement::events::kIOSDeferredFirstRunComplete))
      .Times(1);
  EXPECT_CALL(*mock_promos_manager_, PromoWasDismissed());
  OCMExpect([mock_promos_manager_handler_ hideDeferredFirstRunPromo])
      .andDo(^(NSInvocation* invocation) {
        [coordinator_ stop];
        coordinator_ = nil;
      });

  [coordinator_ start];

  EXPECT_THAT(GetDeferredScreens(), ::testing::IsEmpty());
  EXPECT_EQ(base_view_controller_.presentedViewController, nil);
  testing::Mock::VerifyAndClearExpectations(mock_promos_manager_);
  EXPECT_OCMOCK_VERIFY(mock_promos_manager_handler_);
}

// Tests that if `kBestFeatures` was persisted in `LocalState` and its feature
// flag is disabled before `DeferredFirstRunCoordinator` runs, it skips cleanly
// without crashing, removes the stale entry from `LocalState`, and notifies
// `kIOSDeferredFirstRunComplete` once.
TEST_F(DeferredFirstRunCoordinatorTest,
       SkipsBestFeaturesWhenDisabledAfterDeferral) {
  base::test::ScopedFeatureList disable_best_features;
  disable_best_features.InitWithFeatures(
      /*enabled_features=*/{},
      /*disabled_features=*/{first_run::kBestFeaturesScreenInFirstRun});

  SetDeferredScreens({ScreenType::kBestFeatures});
  CreateCoordinator();

  EXPECT_CALL(
      *mock_tracker_,
      NotifyEvent(feature_engagement::events::kIOSDeferredFirstRunComplete))
      .Times(1);
  EXPECT_CALL(*mock_promos_manager_, PromoWasDismissed());
  OCMExpect([mock_promos_manager_handler_ hideDeferredFirstRunPromo])
      .andDo(^(NSInvocation* invocation) {
        [coordinator_ stop];
        coordinator_ = nil;
      });

  [coordinator_ start];

  EXPECT_THAT(GetDeferredScreens(), ::testing::IsEmpty());
  EXPECT_EQ(base_view_controller_.presentedViewController, nil);
  testing::Mock::VerifyAndClearExpectations(mock_promos_manager_);
  EXPECT_OCMOCK_VERIFY(mock_promos_manager_handler_);
  histogram_tester_.ExpectTotalCount(first_run::kDeferredFirstRunStageHistogram,
                                     0);
}

// Tests that stopping `DeferredFirstRunCoordinator` externally while a screen
// is active still notifies `PromosManager` once and records
// `kFirstRunInterrupted`.
TEST_F(DeferredFirstRunCoordinatorTest, ExternalStopNotifiesPromosManagerOnce) {
  SetDeferredScreens({ScreenType::kBestFeatures});
  CreateCoordinator();

  EXPECT_CALL(
      *mock_tracker_,
      NotifyEvent(feature_engagement::events::kIOSDeferredFirstRunComplete))
      .Times(1);
  [coordinator_ start];
  EXPECT_NE(base_view_controller_.presentedViewController, nil);

  EXPECT_CALL(*mock_promos_manager_, PromoWasDismissed());
  [coordinator_ stop];
  coordinator_ = nil;
  testing::Mock::VerifyAndClearExpectations(mock_promos_manager_);
  histogram_tester_.ExpectBucketCount(
      first_run::kDeferredFirstRunStageHistogram,
      first_run::kFirstRunInterrupted, 1);
}

// Tests that non-deferrable `ScreenType` values, out-of-range integers, and
// non-integer entries in `prefs::kFirstRunDeferredScreens` are discarded while
// valid deferrable entries are presented in order, and that
// `kIOSDeferredFirstRunComplete` is notified once when the last valid screen is
// shown even though invalid entries follow it in the pref.
TEST_F(DeferredFirstRunCoordinatorTest,
       IgnoresNonDeferrableAndMalformedEntries) {
  base::ListValue deferred_list;
  deferred_list.Append(static_cast<int>(ScreenType::kSignIn));
  deferred_list.Append(static_cast<int>(ScreenType::kChoice));
  deferred_list.Append("invalid_entry");
  deferred_list.Append(-1);
  deferred_list.Append(static_cast<int>(ScreenType::kBestFeatures));
  deferred_list.Append(static_cast<int>(ScreenType::kStepsCompleted));
  deferred_list.Append(999);
  GetApplicationContext()->GetLocalState()->SetList(
      prefs::kFirstRunDeferredScreens, std::move(deferred_list));

  CreateCoordinator();
  EXPECT_CALL(
      *mock_tracker_,
      NotifyEvent(feature_engagement::events::kIOSDeferredFirstRunComplete))
      .Times(1);
  [coordinator_ start];
  testing::Mock::VerifyAndClearExpectations(mock_tracker_);
  EXPECT_TRUE(GetApplicationContext()
                  ->GetLocalState()
                  ->GetList(prefs::kFirstRunDeferredScreens)
                  .empty());

  UINavigationController* presented_nav_controller =
      base::apple::ObjCCast<UINavigationController>(
          base_view_controller_.presentedViewController);
  ASSERT_NE(presented_nav_controller, nil);

  PromoStyleViewController* first_screen_vc =
      base::apple::ObjCCastStrict<PromoStyleViewController>(
          presented_nav_controller.topViewController);
  ASSERT_NE(first_screen_vc, nil);

  EXPECT_CALL(
      *mock_tracker_,
      NotifyEvent(feature_engagement::events::kIOSDeferredFirstRunComplete))
      .Times(0);
  EXPECT_CALL(*mock_promos_manager_, PromoWasDismissed());
  OCMExpect([mock_promos_manager_handler_ hideDeferredFirstRunPromo])
      .andDo(^(NSInvocation* invocation) {
        [coordinator_ stop];
        coordinator_ = nil;
      });

  [first_screen_vc.delegate didTapPrimaryActionButton];
  EXPECT_THAT(GetDeferredScreens(), ::testing::IsEmpty());
  testing::Mock::VerifyAndClearExpectations(mock_promos_manager_);
  EXPECT_OCMOCK_VERIFY(mock_promos_manager_handler_);
}

// Tests that `-start` prunes screens that became ineligible before presentation
// (such as `kHistorySync` while signed out and `kDefaultBrowserPromo` when
// Chrome is likely already the default browser), presents only remaining
// eligible screens, and notifies `kIOSDeferredFirstRunComplete` once.
TEST_F(DeferredFirstRunCoordinatorTest,
       PrunesIneligibleScreensOnStartBeforePresenting) {
  LogOpenHTTPURLFromExternalURL();
  SetDeferredScreens({ScreenType::kHistorySync,
                      ScreenType::kDefaultBrowserPromo,
                      ScreenType::kBestFeatures});
  CreateCoordinator();

  EXPECT_CALL(
      *mock_tracker_,
      NotifyEvent(feature_engagement::events::kIOSDeferredFirstRunComplete))
      .Times(1);
  [coordinator_ start];
  testing::Mock::VerifyAndClearExpectations(mock_tracker_);

  // Both `kHistorySync` and `kDefaultBrowserPromo` were pruned up front, and
  // `kBestFeatures` was popped for presentation, leaving the pref empty.
  EXPECT_THAT(GetDeferredScreens(), ::testing::IsEmpty());
  histogram_tester_.ExpectTotalCount("Signin.HistorySyncOptIn.Skipped", 0);

  UINavigationController* presented_nav_controller =
      base::apple::ObjCCast<UINavigationController>(
          base_view_controller_.presentedViewController);
  ASSERT_NE(presented_nav_controller, nil);
  PromoStyleViewController* first_screen_vc =
      base::apple::ObjCCastStrict<PromoStyleViewController>(
          presented_nav_controller.topViewController);
  ASSERT_NE(first_screen_vc, nil);

  EXPECT_CALL(*mock_promos_manager_, PromoWasDismissed());
  OCMExpect([mock_promos_manager_handler_ hideDeferredFirstRunPromo])
      .andDo(^(NSInvocation* invocation) {
        [coordinator_ stop];
        coordinator_ = nil;
      });

  [first_screen_vc.delegate didTapPrimaryActionButton];
  testing::Mock::VerifyAndClearExpectations(mock_promos_manager_);
  EXPECT_OCMOCK_VERIFY(mock_promos_manager_handler_);
  histogram_tester_.ExpectBucketCount(
      first_run::kDeferredFirstRunScreenRemovedHistogram,
      first_run::DeferredFirstRunScreenRemovedReason::kHistorySyncNotSignedIn,
      1);
  histogram_tester_.ExpectBucketCount(
      first_run::kDeferredFirstRunScreenRemovedHistogram,
      first_run::DeferredFirstRunScreenRemovedReason::
          kDefaultBrowserAlreadyDefault,
      1);
  histogram_tester_.ExpectBucketCount(
      first_run::kDeferredFirstRunStageHistogram,
      first_run::kHistorySyncScreenStart, 0);
}

// Tests that accepting the deferred `kHistorySync` screen records its
// `IOS.DeferredFirstRun.Stage` buckets, and that
// `IOS.DeferredFirstRun.DaysSinceFirstRunWhenShown` is recorded when the First
// Run sentinel exists.
TEST_F(DeferredFirstRunCoordinatorTest,
       RecordsHistorySyncAcceptedStagesAndDaysSinceFirstRunWhenShown) {
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    ASSERT_EQ(FirstRun::CreateSentinel(/*error=*/nullptr),
              startup_metric_utils::FirstRunSentinelCreationResult::kSuccess);
  }
  PromoStyleViewController* history_sync_vc = StartWithHistorySyncScreen();
  ASSERT_NE(history_sync_vc, nil);

  EXPECT_CALL(*mock_promos_manager_, PromoWasDismissed());
  OCMExpect([mock_promos_manager_handler_ hideDeferredFirstRunPromo])
      .andDo(^(NSInvocation* invocation) {
        [coordinator_ stop];
        coordinator_ = nil;
      });

  [history_sync_vc.delegate didTapPrimaryActionButton];

  testing::Mock::VerifyAndClearExpectations(mock_promos_manager_);
  EXPECT_OCMOCK_VERIFY(mock_promos_manager_handler_);
  histogram_tester_.ExpectTotalCount(first_run::kFirstRunStageHistogram, 0);
  histogram_tester_.ExpectBucketCount(
      first_run::kDeferredFirstRunStageHistogram, first_run::kStart, 1);
  histogram_tester_.ExpectBucketCount(
      first_run::kDeferredFirstRunStageHistogram,
      first_run::kHistorySyncScreenStart, 1);
  histogram_tester_.ExpectBucketCount(
      first_run::kDeferredFirstRunStageHistogram,
      first_run::kHistorySyncScreenCompletionWithSync, 1);
  histogram_tester_.ExpectBucketCount(
      first_run::kDeferredFirstRunStageHistogram, first_run::kComplete, 1);
  histogram_tester_.ExpectTotalCount(first_run::kDeferredFirstRunStageHistogram,
                                     4);
  histogram_tester_.ExpectUniqueSample(
      first_run::kDeferredFirstRunDaysSinceFirstRunWhenShownHistogram, 0, 1);
}

// Tests that declining the deferred `kHistorySync` screen records
// `kHistorySyncScreenCompletionWithoutSync` to `IOS.DeferredFirstRun.Stage`.
TEST_F(DeferredFirstRunCoordinatorTest, RecordsHistorySyncDeclinedStage) {
  PromoStyleViewController* history_sync_vc = StartWithHistorySyncScreen();
  ASSERT_NE(history_sync_vc, nil);

  EXPECT_CALL(*mock_promos_manager_, PromoWasDismissed());
  OCMExpect([mock_promos_manager_handler_ hideDeferredFirstRunPromo])
      .andDo(^(NSInvocation* invocation) {
        [coordinator_ stop];
        coordinator_ = nil;
      });

  [history_sync_vc.delegate didTapSecondaryActionButton];

  testing::Mock::VerifyAndClearExpectations(mock_promos_manager_);
  EXPECT_OCMOCK_VERIFY(mock_promos_manager_handler_);
  histogram_tester_.ExpectBucketCount(
      first_run::kDeferredFirstRunStageHistogram,
      first_run::kHistorySyncScreenCompletionWithoutSync, 1);
  histogram_tester_.ExpectBucketCount(
      first_run::kDeferredFirstRunStageHistogram,
      first_run::kHistorySyncScreenCompletionWithSync, 0);
}

// Tests that when `HistorySyncCoordinator` auto-skips mid-flow because History
// Sync became enabled after `-start` ran, neither its start nor its completion
// stage is recorded to `IOS.DeferredFirstRun.Stage`.
TEST_F(DeferredFirstRunCoordinatorTest,
       DoesNotRecordHistorySyncStagesWhenAutoSkippedMidFlow) {
  FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
  FakeSystemIdentityManager::FromSystemIdentityManager(
      GetApplicationContext()->GetSystemIdentityManager())
      ->AddIdentity(identity);
  AuthenticationServiceFactory::GetForProfile(profile_)->SignIn(
      identity, signin_metrics::AccessPoint::kStartPage);
  syncer::TestSyncService* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(profile_));
  sync_service->GetUserSettings()->SetSelectedTypes(/*sync_everything=*/false,
                                                    {});
  SetDeferredScreens({ScreenType::kBestFeatures, ScreenType::kHistorySync});
  CreateCoordinator();
  [coordinator_ start];

  UINavigationController* presented_nav_controller =
      base::apple::ObjCCast<UINavigationController>(
          base_view_controller_.presentedViewController);
  ASSERT_NE(presented_nav_controller, nil);
  PromoStyleViewController* first_screen_vc =
      base::apple::ObjCCastStrict<PromoStyleViewController>(
          presented_nav_controller.topViewController);
  ASSERT_NE(first_screen_vc, nil);

  sync_service->GetUserSettings()->SetSelectedTypes(/*sync_everything=*/true,
                                                    {});
  EXPECT_CALL(*mock_promos_manager_, PromoWasDismissed());
  OCMExpect([mock_promos_manager_handler_ hideDeferredFirstRunPromo])
      .andDo(^(NSInvocation* invocation) {
        [coordinator_ stop];
        coordinator_ = nil;
      });

  [first_screen_vc.delegate didTapPrimaryActionButton];

  testing::Mock::VerifyAndClearExpectations(mock_promos_manager_);
  EXPECT_OCMOCK_VERIFY(mock_promos_manager_handler_);
  histogram_tester_.ExpectBucketCount(
      first_run::kDeferredFirstRunStageHistogram, first_run::kStart, 1);
  histogram_tester_.ExpectBucketCount(
      first_run::kDeferredFirstRunStageHistogram,
      first_run::kBestFeaturesExperienceStart, 1);
  histogram_tester_.ExpectBucketCount(
      first_run::kDeferredFirstRunStageHistogram, first_run::kComplete, 1);
  histogram_tester_.ExpectTotalCount(first_run::kDeferredFirstRunStageHistogram,
                                     3);
}

// Tests that stopping the coordinator does not report a dismissal when another
// promo is currently displayed.
TEST_F(DeferredFirstRunCoordinatorTest, StopDoesNotDismissAnotherCurrentPromo) {
  SetDeferredScreens({ScreenType::kBestFeatures});
  CreateCoordinator();
  [coordinator_ start];

  EXPECT_CALL(*mock_promos_manager_, CurrentPromo())
      .WillOnce(testing::Return(promos_manager::Promo::WhatsNew));
  EXPECT_CALL(*mock_promos_manager_, PromoWasDismissed()).Times(0);

  [coordinator_ stop];
  coordinator_ = nil;

  testing::Mock::VerifyAndClearExpectations(mock_promos_manager_);
}

}  // namespace
