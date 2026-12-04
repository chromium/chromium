// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/first_run/model/deferred_first_run_util.h"

#import <utility>
#import <vector>

#import "base/feature_list.h"
#import "base/functional/bind.h"
#import "base/memory/raw_ptr.h"
#import "base/metrics/field_trial.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/time/time.h"
#import "base/values.h"
#import "components/feature_engagement/public/event_constants.h"
#import "components/feature_engagement/test/mock_tracker.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/sync/base/user_selectable_type.h"
#import "components/sync/test/test_sync_service.h"
#import "ios/chrome/browser/authentication/history_sync/model/history_sync_utils.h"
#import "ios/chrome/browser/default_browser/model/utils.h"
#import "ios/chrome/browser/default_browser/model/utils_test_support.h"
#import "ios/chrome/browser/first_run/model/first_run_metrics.h"
#import "ios/chrome/browser/first_run/public/features.h"
#import "ios/chrome/browser/screen/ui_bundled/screen_type.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "ui/base/device_form_factor.h"

namespace {

using first_run::DeferredFirstRunScreenRemovedReason;
using first_run::kDeferredFirstRunScreenRemovedHistogram;

// Unit tests for `deferred_first_run_util`.
class DeferredFirstRunUtilTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    ClearDefaultBrowserPromoData();

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    profile_ = profile_manager_.AddProfileWithBuilder(std::move(builder));
  }

  void TearDown() override {
    ClearDefaultBrowserPromoData();
    profile_ = nullptr;
    PlatformTest::TearDown();
  }

  PrefService* local_state() {
    return GetApplicationContext()->GetLocalState();
  }

  AuthenticationService* auth_service() {
    return AuthenticationServiceFactory::GetForProfile(profile_);
  }

  syncer::TestSyncService* test_sync_service() {
    return static_cast<syncer::TestSyncService*>(
        SyncServiceFactory::GetForProfile(profile_));
  }

  // Signs in a primary account without opting in to History & Tabs sync.
  void SignInWithoutHistorySync() {
    FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
    FakeSystemIdentityManager::FromSystemIdentityManager(
        GetApplicationContext()->GetSystemIdentityManager())
        ->AddIdentity(identity);
    auth_service()->SignIn(identity, signin_metrics::AccessPoint::kStartPage);
    test_sync_service()->GetUserSettings()->SetSelectedTypes(
        /*sync_everything=*/false, {});
  }

  // Persists `screens` into `prefs::kFirstRunDeferredScreens`.
  void SetDeferredScreens(const std::vector<ScreenType>& screens) {
    base::ListValue list;
    for (ScreenType screen : screens) {
      list.Append(static_cast<int>(screen));
    }
    local_state()->SetList(prefs::kFirstRunDeferredScreens, std::move(list));
  }

  // Returns the current contents of `prefs::kFirstRunDeferredScreens`.
  std::vector<ScreenType> GetDeferredScreens() {
    std::vector<ScreenType> screens;
    for (const base::Value& entry :
         local_state()->GetList(prefs::kFirstRunDeferredScreens)) {
      screens.push_back(static_cast<ScreenType>(entry.GetInt()));
    }
    return screens;
  }

  // Invokes `RemoveIneligibleDeferredFirstRunScreens` with the test profile's
  // services.
  void PruneDeferredScreens() {
    RemoveIneligibleDeferredFirstRunScreens(
        *local_state(), *profile_->GetPrefs(), *test_sync_service(),
        *auth_service(), mock_tracker_);
  }

  // Invokes `PopNextDeferredFirstRunScreen` with `mock_tracker_`.
  ScreenType PopNextDeferredScreen() {
    return PopNextDeferredFirstRunScreen(*local_state(), mock_tracker_);
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  base::HistogramTester histogram_tester_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> profile_ = nullptr;
  // Fails tests on any event that is not explicitly expected, so that
  // `kIOSDeferredFirstRunComplete` is only notified when the last deferred
  // screen is removed.
  testing::StrictMock<feature_engagement::test::MockTracker> mock_tracker_;
};

// Tests that `RemoveIneligibleDeferredFirstRunScreens` is a no-op when
// `prefs::kFirstRunDeferredScreens` is unset.
TEST_F(DeferredFirstRunUtilTest, NoOpWhenPrefEmpty) {
  EXPECT_FALSE(local_state()->HasPrefPath(prefs::kFirstRunDeferredScreens));

  PruneDeferredScreens();

  EXPECT_FALSE(local_state()->HasPrefPath(prefs::kFirstRunDeferredScreens));
  EXPECT_THAT(GetDeferredScreens(), ::testing::IsEmpty());
  histogram_tester_.ExpectTotalCount(kDeferredFirstRunScreenRemovedHistogram,
                                     0);
}

// Tests that `kHistorySync` is removed when the user is signed out.
TEST_F(DeferredFirstRunUtilTest, RemovesHistorySyncWhenSignedOut) {
  SetDeferredScreens(
      {ScreenType::kHistorySync, ScreenType::kDefaultBrowserPromo});

  PruneDeferredScreens();

  EXPECT_THAT(GetDeferredScreens(),
              ::testing::ElementsAre(ScreenType::kDefaultBrowserPromo));
  histogram_tester_.ExpectUniqueSample(
      kDeferredFirstRunScreenRemovedHistogram,
      DeferredFirstRunScreenRemovedReason::kHistorySyncNotSignedIn, 1);
}

// Tests that `kHistorySync` is removed when History & Tabs sync is already
// enabled.
TEST_F(DeferredFirstRunUtilTest, RemovesHistorySyncWhenAlreadyOptedIn) {
  SignInWithoutHistorySync();
  test_sync_service()->GetUserSettings()->SetSelectedTypes(
      /*sync_everything=*/false, {syncer::UserSelectableType::kHistory,
                                  syncer::UserSelectableType::kTabs});
  SetDeferredScreens(
      {ScreenType::kHistorySync, ScreenType::kDefaultBrowserPromo});

  PruneDeferredScreens();

  EXPECT_THAT(GetDeferredScreens(),
              ::testing::ElementsAre(ScreenType::kDefaultBrowserPromo));
  histogram_tester_.ExpectUniqueSample(
      kDeferredFirstRunScreenRemovedHistogram,
      DeferredFirstRunScreenRemovedReason::kHistorySyncAlreadyOptedIn, 1);
}

// Tests that `kHistorySync` is removed when sync is disabled by enterprise
// policy.
TEST_F(DeferredFirstRunUtilTest, RemovesHistorySyncWhenForbiddenByPolicy) {
  SignInWithoutHistorySync();
  test_sync_service()->SetAllowedByEnterprisePolicy(false);
  SetDeferredScreens(
      {ScreenType::kHistorySync, ScreenType::kDefaultBrowserPromo});

  PruneDeferredScreens();

  EXPECT_THAT(GetDeferredScreens(),
              ::testing::ElementsAre(ScreenType::kDefaultBrowserPromo));
  histogram_tester_.ExpectUniqueSample(
      kDeferredFirstRunScreenRemovedHistogram,
      DeferredFirstRunScreenRemovedReason::kHistorySyncForbiddenByPolicies, 1);
}

// Tests that `kHistorySync` is removed when optional History Sync prompts were
// recently declined.
TEST_F(DeferredFirstRunUtilTest, RemovesHistorySyncWhenDeclinedTooOften) {
  SignInWithoutHistorySync();
  history_sync::RecordDeclinePrefs(profile_->GetPrefs());
  SetDeferredScreens(
      {ScreenType::kHistorySync, ScreenType::kDefaultBrowserPromo});

  PruneDeferredScreens();

  EXPECT_THAT(GetDeferredScreens(),
              ::testing::ElementsAre(ScreenType::kDefaultBrowserPromo));
  histogram_tester_.ExpectUniqueSample(
      kDeferredFirstRunScreenRemovedHistogram,
      DeferredFirstRunScreenRemovedReason::kHistorySyncDeclinedTooOften, 1);
}

// Tests that `kHistorySync` is kept when the user is signed in and has not
// opted in to History & Tabs sync.
TEST_F(DeferredFirstRunUtilTest, KeepsHistorySyncWhenEligible) {
  SignInWithoutHistorySync();
  SetDeferredScreens({ScreenType::kHistorySync});

  PruneDeferredScreens();

  EXPECT_THAT(GetDeferredScreens(),
              ::testing::ElementsAre(ScreenType::kHistorySync));
  histogram_tester_.ExpectTotalCount(kDeferredFirstRunScreenRemovedHistogram,
                                     0);
}

// Tests that `kDefaultBrowserPromo` is removed when Chrome is likely already
// the default browser, and kept otherwise.
TEST_F(DeferredFirstRunUtilTest, FiltersDefaultBrowserBasedOnLikelyDefault) {
  SetDeferredScreens(
      {ScreenType::kDefaultBrowserPromo, ScreenType::kBestFeatures});
  PruneDeferredScreens();
  EXPECT_THAT(GetDeferredScreens(),
              ::testing::ElementsAre(ScreenType::kDefaultBrowserPromo,
                                     ScreenType::kBestFeatures));
  histogram_tester_.ExpectTotalCount(kDeferredFirstRunScreenRemovedHistogram,
                                     0);

  LogOpenHTTPURLFromExternalURL();
  PruneDeferredScreens();
  EXPECT_THAT(GetDeferredScreens(),
              ::testing::ElementsAre(ScreenType::kBestFeatures));
  histogram_tester_.ExpectUniqueSample(
      kDeferredFirstRunScreenRemovedHistogram,
      DeferredFirstRunScreenRemovedReason::kDefaultBrowserAlreadyDefault, 1);
}

// Tests that `kLensInteractivePromo` is removed when its feature is disabled.
TEST_F(DeferredFirstRunUtilTest, RemovesInteractiveLensWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kBestOfAppFRE);
  SetDeferredScreens(
      {ScreenType::kLensInteractivePromo, ScreenType::kBestFeatures});

  PruneDeferredScreens();

  EXPECT_THAT(GetDeferredScreens(),
              ::testing::ElementsAre(ScreenType::kBestFeatures));
  histogram_tester_.ExpectUniqueSample(
      kDeferredFirstRunScreenRemovedHistogram,
      DeferredFirstRunScreenRemovedReason::kLensPromoFeatureDisabled, 1);
}

// Tests that `kLensInteractivePromo` is kept when enabled on iPhone and Lens
// has not been opened, and removed once `prefs::kLensLastOpened` is recorded.
TEST_F(DeferredFirstRunUtilTest,
       FiltersInteractiveLensBasedOnLensLastOpenedSinceFirstRun) {
  if (ui::GetDeviceFormFactor() != ui::DEVICE_FORM_FACTOR_PHONE) {
    GTEST_SKIP() << "Interactive Lens promo is only enabled on iPhone.";
  }
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(kBestOfAppFRE,
                                                  {{"variant", "1"}});
  SetDeferredScreens(
      {ScreenType::kLensInteractivePromo, ScreenType::kBestFeatures});

  PruneDeferredScreens();
  EXPECT_THAT(GetDeferredScreens(),
              ::testing::ElementsAre(ScreenType::kLensInteractivePromo,
                                     ScreenType::kBestFeatures));
  histogram_tester_.ExpectTotalCount(kDeferredFirstRunScreenRemovedHistogram,
                                     0);

  local_state()->SetTime(prefs::kLensLastOpened, base::Time::Now());
  PruneDeferredScreens();
  EXPECT_THAT(GetDeferredScreens(),
              ::testing::ElementsAre(ScreenType::kBestFeatures));
  histogram_tester_.ExpectUniqueSample(
      kDeferredFirstRunScreenRemovedHistogram,
      DeferredFirstRunScreenRemovedReason::kLensAlreadyOpened, 1);
}

// Tests that `kLensInteractivePromo` is removed when
// `prefs::kLensOverlayLastPresented` is recorded.
TEST_F(DeferredFirstRunUtilTest,
       RemovesInteractiveLensWhenLensOverlayPresentedAfterFirstRun) {
  if (ui::GetDeviceFormFactor() != ui::DEVICE_FORM_FACTOR_PHONE) {
    GTEST_SKIP() << "Interactive Lens promo is only enabled on iPhone.";
  }
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(kBestOfAppFRE,
                                                  {{"variant", "1"}});
  local_state()->SetTime(prefs::kLensOverlayLastPresented, base::Time::Now());
  SetDeferredScreens(
      {ScreenType::kLensInteractivePromo, ScreenType::kBestFeatures});

  PruneDeferredScreens();

  EXPECT_THAT(GetDeferredScreens(),
              ::testing::ElementsAre(ScreenType::kBestFeatures));
  histogram_tester_.ExpectUniqueSample(
      kDeferredFirstRunScreenRemovedHistogram,
      DeferredFirstRunScreenRemovedReason::kLensAlreadyOpened, 1);
}

// Tests that `kLensAnimatedPromo` is kept when enabled and Lens has not been
// opened, and removed when disabled or after Lens is opened.
TEST_F(DeferredFirstRunUtilTest,
       FiltersAnimatedLensBasedOnFeatureAndLensLastOpened) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(kBestOfAppFRE,
                                                    {{"variant", "2"}});
    SetDeferredScreens(
        {ScreenType::kLensAnimatedPromo, ScreenType::kBestFeatures});

    PruneDeferredScreens();
    EXPECT_THAT(GetDeferredScreens(),
                ::testing::ElementsAre(ScreenType::kLensAnimatedPromo,
                                       ScreenType::kBestFeatures));

    local_state()->SetTime(prefs::kLensLastOpened, base::Time::Now());
    PruneDeferredScreens();
    EXPECT_THAT(GetDeferredScreens(),
                ::testing::ElementsAre(ScreenType::kBestFeatures));
    histogram_tester_.ExpectUniqueSample(
        kDeferredFirstRunScreenRemovedHistogram,
        DeferredFirstRunScreenRemovedReason::kLensAlreadyOpened, 1);
  }

  local_state()->ClearPref(prefs::kLensLastOpened);
  base::test::ScopedFeatureList disable_list;
  disable_list.InitAndDisableFeature(kBestOfAppFRE);
  SetDeferredScreens(
      {ScreenType::kLensAnimatedPromo, ScreenType::kBestFeatures});
  PruneDeferredScreens();
  EXPECT_THAT(GetDeferredScreens(),
              ::testing::ElementsAre(ScreenType::kBestFeatures));
  histogram_tester_.ExpectBucketCount(
      kDeferredFirstRunScreenRemovedHistogram,
      DeferredFirstRunScreenRemovedReason::kLensPromoFeatureDisabled, 1);
}

// Tests `HasDeferredFirstRunScreens` (including with a null `local_state`) and
// `PopNextDeferredFirstRunScreen` across valid, malformed, and empty lists, and
// that `kIOSDeferredFirstRunComplete` is notified when the last screen is
// popped.
TEST_F(DeferredFirstRunUtilTest, HasAndPopsDeferredScreensInOrder) {
  EXPECT_FALSE(HasDeferredFirstRunScreens(nullptr));
  EXPECT_FALSE(HasDeferredFirstRunScreens(local_state()));
  EXPECT_EQ(PopNextDeferredScreen(), ScreenType::kStepsCompleted);

  base::ListValue list;
  list.Append("invalid");
  list.Append(static_cast<int>(ScreenType::kSignIn));
  list.Append(static_cast<int>(ScreenType::kHistorySync));
  list.Append(static_cast<int>(ScreenType::kDefaultBrowserPromo));
  local_state()->SetList(prefs::kFirstRunDeferredScreens, std::move(list));

  EXPECT_TRUE(HasDeferredFirstRunScreens(local_state()));
  EXPECT_EQ(PopNextDeferredScreen(), ScreenType::kHistorySync);

  EXPECT_CALL(
      mock_tracker_,
      NotifyEvent(feature_engagement::events::kIOSDeferredFirstRunComplete));
  EXPECT_EQ(PopNextDeferredScreen(), ScreenType::kDefaultBrowserPromo);
  EXPECT_FALSE(HasDeferredFirstRunScreens(local_state()));
  EXPECT_EQ(PopNextDeferredScreen(), ScreenType::kStepsCompleted);
}

// Tests that `PopNextDeferredFirstRunScreen` removes the invalid entries that
// follow the last valid screen and notifies `kIOSDeferredFirstRunComplete` when
// it returns that screen.
TEST_F(DeferredFirstRunUtilTest,
       PopNotifiesCompletionWithLastValidScreenBeforeInvalidEntries) {
  base::ListValue list;
  list.Append(static_cast<int>(ScreenType::kBestFeatures));
  list.Append("invalid");
  list.Append(static_cast<int>(ScreenType::kSignIn));
  local_state()->SetList(prefs::kFirstRunDeferredScreens, std::move(list));

  EXPECT_CALL(
      mock_tracker_,
      NotifyEvent(feature_engagement::events::kIOSDeferredFirstRunComplete));
  EXPECT_EQ(PopNextDeferredScreen(), ScreenType::kBestFeatures);
  EXPECT_FALSE(HasDeferredFirstRunScreens(local_state()));
  testing::Mock::VerifyAndClearExpectations(&mock_tracker_);

  EXPECT_EQ(PopNextDeferredScreen(), ScreenType::kStepsCompleted);
}

// Tests that `ShouldSkipPostFirstRunActionsForFREAblation` avoids activating
// the `kFREAblation` trial when no screens are deferred, and returns true only
// for the `kSkipAllExceptSignInAndChoice` arm when screens are deferred.
TEST_F(DeferredFirstRunUtilTest, ShouldSkipPostFirstRunActionsForFREAblation) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        first_run::kFREAblation,
        {{first_run::kFREAblationParam,
          first_run::kFREAblationParamSkipAllExceptSignInAndChoice}});
    base::FieldTrial* trial =
        base::FeatureList::GetFieldTrial(first_run::kFREAblation);
    ASSERT_NE(trial, nullptr);

    EXPECT_FALSE(ShouldSkipPostFirstRunActionsForFREAblation(local_state()));
    EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

    SetDeferredScreens({ScreenType::kDefaultBrowserPromo});
    EXPECT_TRUE(ShouldSkipPostFirstRunActionsForFREAblation(local_state()));
    EXPECT_TRUE(base::FieldTrialList::IsTrialActive(trial->trial_name()));
  }

  {
    base::test::ScopedFeatureList skip_history_sync_list;
    skip_history_sync_list.InitAndEnableFeatureWithParameters(
        first_run::kFREAblation,
        {{first_run::kFREAblationParam,
          first_run::kFREAblationParamSkipHistorySync}});
    EXPECT_FALSE(ShouldSkipPostFirstRunActionsForFREAblation(local_state()));
  }

  {
    base::test::ScopedFeatureList disabled_list;
    disabled_list.InitAndDisableFeature(first_run::kFREAblation);
    EXPECT_FALSE(ShouldSkipPostFirstRunActionsForFREAblation(local_state()));
  }
}

// Tests that `prefs::kFirstRunDeferredScreens` is cleared and
// `kIOSDeferredFirstRunComplete` is notified when all entries are removed, and
// that malformed or non-deferrable entries are stripped while eligible screens
// preserve their relative order.
TEST_F(DeferredFirstRunUtilTest,
       ClearsPrefWhenAllRemovedAndPreservesOrderForRemainingScreens) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(kBestOfAppFRE,
                                                  {{"variant", "2"}});
  SignInWithoutHistorySync();
  base::ListValue mixed_list;
  mixed_list.Append("invalid_entry");
  mixed_list.Append(static_cast<int>(ScreenType::kSignIn));
  mixed_list.Append(static_cast<int>(ScreenType::kHistorySync));
  mixed_list.Append(static_cast<int>(ScreenType::kBestFeatures));
  mixed_list.Append(static_cast<int>(ScreenType::kDefaultBrowserPromo));
  mixed_list.Append(static_cast<int>(ScreenType::kLensAnimatedPromo));
  mixed_list.Append(static_cast<int>(ScreenType::kStepsCompleted));
  mixed_list.Append(999);
  local_state()->SetList(prefs::kFirstRunDeferredScreens,
                         std::move(mixed_list));

  PruneDeferredScreens();
  EXPECT_THAT(GetDeferredScreens(),
              ::testing::ElementsAre(ScreenType::kHistorySync,
                                     ScreenType::kBestFeatures,
                                     ScreenType::kDefaultBrowserPromo,
                                     ScreenType::kLensAnimatedPromo));

  // Make all remaining screens ineligible and verify the pref is cleared.
  SetDeferredScreens(
      {ScreenType::kHistorySync, ScreenType::kDefaultBrowserPromo});
  auth_service()->SignOut(signin_metrics::ProfileSignout::kTest);
  LogOpenHTTPURLFromExternalURL();

  EXPECT_CALL(
      mock_tracker_,
      NotifyEvent(feature_engagement::events::kIOSDeferredFirstRunComplete));
  PruneDeferredScreens();
  EXPECT_THAT(GetDeferredScreens(), ::testing::IsEmpty());
  EXPECT_FALSE(local_state()->HasPrefPath(prefs::kFirstRunDeferredScreens));
}

// Tests that `prefs::kFirstRunDeferredScreens` is cleared and
// `kIOSDeferredFirstRunComplete` is notified when the list only holds malformed
// or non-deferrable entries.
TEST_F(DeferredFirstRunUtilTest, ClearsPrefWhenOnlyInvalidEntriesRemain) {
  base::ListValue list;
  list.Append("invalid_entry");
  list.Append(static_cast<int>(ScreenType::kSignIn));
  list.Append(999);
  local_state()->SetList(prefs::kFirstRunDeferredScreens, std::move(list));

  EXPECT_CALL(
      mock_tracker_,
      NotifyEvent(feature_engagement::events::kIOSDeferredFirstRunComplete));
  PruneDeferredScreens();

  EXPECT_FALSE(local_state()->HasPrefPath(prefs::kFirstRunDeferredScreens));
}

}  // namespace
