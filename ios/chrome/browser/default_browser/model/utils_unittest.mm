// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/default_browser/model/utils.h"

#import <limits>

#import "base/ios/ios_util.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "base/time/time.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "components/feature_engagement/test/mock_tracker.h"
#import "components/prefs/pref_service.h"
#import "components/segmentation_platform/public/features.h"
#import "components/sync_preferences/testing_pref_service_syncable.h"
#import "ios/chrome/browser/default_browser/model/features.h"
#import "ios/chrome/browser/default_browser/model/utils_test_support.h"
#import "ios/chrome/browser/default_browser/promo/contextual/public/contextual_default_browser_promo_constants.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/contextual_default_browser_promo_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util_mac.h"

namespace {

// About 5 months.
constexpr base::TimeDelta k5Months = base::Days(5 * 365 / 12);

// About 1 year.
constexpr base::TimeDelta kMoreThan1Year = base::Days(365) + base::Days(1);

// TODO(crbug.com/41496010): We should reuse the ones from utils directly to
// avoid manual errors. Test key for recording the last time a http link
// was opened via Chrome, which indicates that it's set as default browser.
NSString* const kLastHTTPURLOpenTime = @"lastHTTPURLOpenTime";

// Histogram names for fullscreen default browser video promo opportunity
// telemetry.
constexpr char kOpportunityFirstTime[] =
    "IOS.DefaultBrowserVideoPromo.Fullscreen.Opportunity2.FirstTime";
constexpr char kOpportunityRegular[] =
    "IOS.DefaultBrowserVideoPromo.Fullscreen.Opportunity2.Regular";
constexpr char kOpportunityScoreFirstTime[] =
    "IOS.DefaultBrowserVideoPromo.Fullscreen.OpportunityScore2.FirstTime";
constexpr char kOpportunityScoreRegular[] =
    "IOS.DefaultBrowserVideoPromo.Fullscreen.OpportunityScore2.Regular";

class DefaultBrowserUtilsTest : public PlatformTest {
 public:
  void SetUp() override {
    PlatformTest::SetUp();
    ClearDefaultBrowserPromoData();
  }

  void TearDown() override {
    ClearDefaultBrowserPromoData();
    PlatformTest::TearDown();
  }

  PrefService* local_state() {
    return GetApplicationContext()->GetLocalState();
  }

 protected:
  web::WebTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::test::ScopedFeatureList feature_list_;
  IOSChromeScopedTestingLocalState testing_local_state_;
};

// Tests logging user interactions with a non-modal promo multiple times with
// the same current interactions count doesn't over-increment the value.
TEST_F(DefaultBrowserUtilsTest,
       LogNonModalUserInteractionMultipleTimesSameArguments) {
  LogUserInteractionWithNonModalPromo(2);
  EXPECT_EQ(UserInteractionWithNonModalPromoCount(), 3);

  LogUserInteractionWithNonModalPromo(2);
  EXPECT_EQ(UserInteractionWithNonModalPromoCount(), 3);

  LogUserInteractionWithNonModalPromo(2);
  EXPECT_EQ(UserInteractionWithNonModalPromoCount(), 3);
}

// Test IsChromeLikelyDefaultBrowser in multiple senarios.
TEST_F(DefaultBrowserUtilsTest, IsChromeLikelyDefaultBrowser) {
  // Initial test with no value kLastHTTPURLOpenTime value recorded.
  EXPECT_FALSE(IsChromeLikelyDefaultBrowser());  // 21 days.
  EXPECT_FALSE(IsChromeLikelyDefaultBrowser7Days());
  EXPECT_FALSE(IsChromeLikelyDefaultBrowserXDays(60));
  EXPECT_FALSE(IsChromeLikelyDefaultBrowserXDays(120));

  NSDate* just_less_than_sixty_days_ago =
      (base::Time::Now() - base::Days(60) + base::Minutes(10)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime,
                             just_less_than_sixty_days_ago);
  EXPECT_FALSE(IsChromeLikelyDefaultBrowser());  // 21 days.
  EXPECT_FALSE(IsChromeLikelyDefaultBrowser7Days());
  EXPECT_TRUE(IsChromeLikelyDefaultBrowserXDays(60));
  EXPECT_FALSE(IsChromeLikelyDefaultBrowserXDays(59));
  EXPECT_TRUE(IsChromeLikelyDefaultBrowserXDays(80));

  NSDate* just_less_than_twenty_one_days_ago =
      (base::Time::Now() - base::Days(21) + base::Minutes(10)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime,
                             just_less_than_twenty_one_days_ago);
  EXPECT_TRUE(IsChromeLikelyDefaultBrowser());  // 21 days.
  EXPECT_FALSE(IsChromeLikelyDefaultBrowser7Days());
  EXPECT_TRUE(IsChromeLikelyDefaultBrowserXDays(21));
  EXPECT_FALSE(IsChromeLikelyDefaultBrowserXDays(20));
  EXPECT_TRUE(IsChromeLikelyDefaultBrowserXDays(40));

  NSDate* just_less_than_seven_days_ago =
      (base::Time::Now() - base::Days(7) + base::Minutes(10)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime,
                             just_less_than_seven_days_ago);
  EXPECT_TRUE(IsChromeLikelyDefaultBrowser());  // 21 days.
  EXPECT_TRUE(IsChromeLikelyDefaultBrowser7Days());
  EXPECT_TRUE(IsChromeLikelyDefaultBrowserXDays(7));
  EXPECT_FALSE(IsChromeLikelyDefaultBrowserXDays(6));
  EXPECT_TRUE(IsChromeLikelyDefaultBrowserXDays(15));

  NSDate* just_less_than_two_days_ago =
      (base::Time::Now() - base::Days(2) + base::Minutes(10)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime, just_less_than_two_days_ago);
  EXPECT_TRUE(IsChromeLikelyDefaultBrowser());  // 21 days.
  EXPECT_TRUE(IsChromeLikelyDefaultBrowser7Days());
  EXPECT_TRUE(IsChromeLikelyDefaultBrowserXDays(2));
  EXPECT_FALSE(IsChromeLikelyDefaultBrowserXDays(1));
  EXPECT_TRUE(IsChromeLikelyDefaultBrowserXDays(8));
}

// Test IsChromePotentiallyNoLongerDefaultBrowser* in multiple senarios.
TEST_F(DefaultBrowserUtilsTest, IsChromePotentiallyNoLongerDefaultBrowser) {
  // Initial test with no kLastHTTPURLOpenTime value recorded.
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(10, 4));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(21, 7));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(28, 14));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(35, 14));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(42, 21));

  NSDate* under_four_days_ago =
      (base::Time::Now() - base::Days(4) + base::Minutes(10)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime, under_four_days_ago);
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(10, 4));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(21, 7));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(28, 14));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(35, 14));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(42, 21));

  NSDate* over_four_days_ago =
      (base::Time::Now() - base::Days(4) - base::Minutes(10)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime, over_four_days_ago);
  EXPECT_TRUE(IsChromePotentiallyNoLongerDefaultBrowser(10, 4));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(21, 7));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(28, 14));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(35, 14));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(42, 21));

  NSDate* under_seven_days_ago =
      (base::Time::Now() - base::Days(7) + base::Minutes(10)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime, under_seven_days_ago);
  EXPECT_TRUE(IsChromePotentiallyNoLongerDefaultBrowser(10, 4));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(21, 7));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(28, 14));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(35, 14));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(42, 21));

  NSDate* over_seven_days_ago =
      (base::Time::Now() - base::Days(7) - base::Minutes(10)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime, over_seven_days_ago);
  EXPECT_TRUE(IsChromePotentiallyNoLongerDefaultBrowser(10, 4));
  EXPECT_TRUE(IsChromePotentiallyNoLongerDefaultBrowser(21, 7));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(28, 14));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(35, 14));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(42, 21));

  NSDate* under_ten_days_ago =
      (base::Time::Now() - base::Days(10) + base::Minutes(10)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime, under_ten_days_ago);
  EXPECT_TRUE(IsChromePotentiallyNoLongerDefaultBrowser(10, 4));
  EXPECT_TRUE(IsChromePotentiallyNoLongerDefaultBrowser(21, 7));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(28, 14));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(35, 14));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(42, 21));

  NSDate* over_ten_days_ago =
      (base::Time::Now() - base::Days(10) - base::Minutes(10)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime, over_ten_days_ago);
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(10, 4));
  EXPECT_TRUE(IsChromePotentiallyNoLongerDefaultBrowser(21, 7));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(28, 14));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(35, 14));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(42, 21));

  NSDate* under_fourteen_days_ago =
      (base::Time::Now() - base::Days(14) + base::Minutes(10)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime, under_fourteen_days_ago);
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(10, 4));
  EXPECT_TRUE(IsChromePotentiallyNoLongerDefaultBrowser(21, 7));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(28, 14));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(35, 14));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(42, 21));

  NSDate* over_fourteen_days_ago =
      (base::Time::Now() - base::Days(14) - base::Minutes(10)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime, over_fourteen_days_ago);
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(10, 4));
  EXPECT_TRUE(IsChromePotentiallyNoLongerDefaultBrowser(21, 7));
  EXPECT_TRUE(IsChromePotentiallyNoLongerDefaultBrowser(28, 14));
  EXPECT_TRUE(IsChromePotentiallyNoLongerDefaultBrowser(35, 14));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(42, 21));

  NSDate* under_twenty_one_days_ago =
      (base::Time::Now() - base::Days(21) + base::Minutes(10)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime, under_twenty_one_days_ago);
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(10, 4));
  EXPECT_TRUE(IsChromePotentiallyNoLongerDefaultBrowser(21, 7));
  EXPECT_TRUE(IsChromePotentiallyNoLongerDefaultBrowser(28, 14));
  EXPECT_TRUE(IsChromePotentiallyNoLongerDefaultBrowser(35, 14));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(42, 21));

  NSDate* over_twenty_one_days_ago =
      (base::Time::Now() - base::Days(21) - base::Minutes(10)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime, over_twenty_one_days_ago);
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(10, 4));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(21, 7));
  EXPECT_TRUE(IsChromePotentiallyNoLongerDefaultBrowser(28, 14));
  EXPECT_TRUE(IsChromePotentiallyNoLongerDefaultBrowser(35, 14));
  EXPECT_TRUE(IsChromePotentiallyNoLongerDefaultBrowser(42, 21));

  NSDate* under_twenty_eight_days_ago =
      (base::Time::Now() - base::Days(28) + base::Minutes(10)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime, under_twenty_eight_days_ago);
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(10, 4));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(21, 7));
  EXPECT_TRUE(IsChromePotentiallyNoLongerDefaultBrowser(28, 14));
  EXPECT_TRUE(IsChromePotentiallyNoLongerDefaultBrowser(35, 14));
  EXPECT_TRUE(IsChromePotentiallyNoLongerDefaultBrowser(42, 21));

  NSDate* over_twenty_eight_days_ago =
      (base::Time::Now() - base::Days(28) - base::Minutes(10)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime, over_twenty_eight_days_ago);
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(10, 4));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(21, 7));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(28, 14));
  EXPECT_TRUE(IsChromePotentiallyNoLongerDefaultBrowser(35, 14));
  EXPECT_TRUE(IsChromePotentiallyNoLongerDefaultBrowser(42, 21));

  NSDate* under_thirty_five_days_ago =
      (base::Time::Now() - base::Days(35) + base::Minutes(10)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime, under_thirty_five_days_ago);
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(10, 4));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(21, 7));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(28, 14));
  EXPECT_TRUE(IsChromePotentiallyNoLongerDefaultBrowser(35, 14));
  EXPECT_TRUE(IsChromePotentiallyNoLongerDefaultBrowser(42, 21));

  NSDate* over_thirty_five_days_ago =
      (base::Time::Now() - base::Days(35) - base::Minutes(10)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime, over_thirty_five_days_ago);
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(10, 4));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(21, 7));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(28, 14));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(35, 14));
  EXPECT_TRUE(IsChromePotentiallyNoLongerDefaultBrowser(42, 21));

  NSDate* under_fourty_two_days_ago =
      (base::Time::Now() - base::Days(42) + base::Minutes(10)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime, under_fourty_two_days_ago);
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(10, 4));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(21, 7));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(28, 14));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(35, 14));
  EXPECT_TRUE(IsChromePotentiallyNoLongerDefaultBrowser(42, 21));

  NSDate* over_fourty_two_days_ago =
      (base::Time::Now() - base::Days(42) - base::Minutes(10)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime, over_fourty_two_days_ago);
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(10, 4));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(21, 7));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(28, 14));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(35, 14));
  EXPECT_FALSE(IsChromePotentiallyNoLongerDefaultBrowser(42, 21));
}

// Test that Blue dot display timestamp is recorded first time and is not
// updated afterwards.
TEST_F(DefaultBrowserUtilsTest, TestDefaultBrowserBlueDotFirstDisplay) {
  EXPECT_FALSE(HasDefaultBrowserBlueDotDisplayTimestamp());

  RecordDefaultBrowserBlueDotFirstDisplay();
  EXPECT_TRUE(HasDefaultBrowserBlueDotDisplayTimestamp());

  // Save current pref value and try calling
  // `RecordDefaultBrowserBlueDotFirstDisplay` again.
  base::Time timestamp =
      local_state()->GetTime(prefs::kIosDefaultBrowserBlueDotPromoFirstDisplay);
  task_environment_.FastForwardBy(base::Seconds(1));
  RecordDefaultBrowserBlueDotFirstDisplay();

  // Get pref value again and check that it's same.
  EXPECT_EQ(timestamp, local_state()->GetTime(
                           prefs::kIosDefaultBrowserBlueDotPromoFirstDisplay));
}

// Test that timestamp will be reset when needed.
TEST_F(DefaultBrowserUtilsTest,
       TestResetDefaultBrowserBlueDotDisplayTimestampIfNeeded) {
  // It will not recent if the timestamp is less than 1 year old.
  base::Time timestamp = base::Time::Now() - k5Months;
  local_state()->SetTime(prefs::kIosDefaultBrowserBlueDotPromoFirstDisplay,
                         timestamp);
  ResetDefaultBrowserBlueDotDisplayTimestampIfNeeded();

  // Check that didn't reset.
  EXPECT_EQ(timestamp, local_state()->GetTime(
                           prefs::kIosDefaultBrowserBlueDotPromoFirstDisplay));
  EXPECT_TRUE(HasDefaultBrowserBlueDotDisplayTimestamp());

  // Set the timestamp to over 1 year ago.
  local_state()->SetTime(prefs::kIosDefaultBrowserBlueDotPromoFirstDisplay,
                         base::Time::Now() - kMoreThan1Year);
  ResetDefaultBrowserBlueDotDisplayTimestampIfNeeded();

  // Check that it got reset.
  EXPECT_FALSE(HasDefaultBrowserBlueDotDisplayTimestamp());
}

// Test LogOpenHTTPURLFromExternalURL conversion metric logging.
TEST_F(DefaultBrowserUtilsTest,
       TestLogOpenHTTPURLFromExternalURLConversionMetrics) {
  // When user opens a link for the first time ever without having clicked the
  // promo action button, all conversion histograms should record true and
  // PromoSurface should not be recorded.
  {
    base::HistogramTester histogram_tester;
    LogOpenHTTPURLFromExternalURL();
    histogram_tester.ExpectTotalCount(
        "IOS.DefaultBrowser.Conversion.PromoSurface", 0);
    histogram_tester.ExpectBucketCount("IOS.DefaultBrowser.Conversion7", true,
                                       1);
    histogram_tester.ExpectBucketCount("IOS.DefaultBrowser.Conversion14", true,
                                       1);
    histogram_tester.ExpectBucketCount("IOS.DefaultBrowser.Conversion28", true,
                                       1);
    histogram_tester.ExpectBucketCount("IOS.DefaultBrowser.Conversion90", true,
                                       1);
    histogram_tester.ExpectBucketCount("IOS.DefaultBrowser.Conversion180", true,
                                       1);
  }

  // Opening again immediately should record false for all day-window histograms
  // and should not record PromoSurface.
  {
    base::HistogramTester histogram_tester;
    LogOpenHTTPURLFromExternalURL();
    histogram_tester.ExpectTotalCount(
        "IOS.DefaultBrowser.Conversion.PromoSurface", 0);
    histogram_tester.ExpectBucketCount("IOS.DefaultBrowser.Conversion7", false,
                                       1);
    histogram_tester.ExpectBucketCount("IOS.DefaultBrowser.Conversion14", false,
                                       1);
    histogram_tester.ExpectBucketCount("IOS.DefaultBrowser.Conversion28", false,
                                       1);
    histogram_tester.ExpectBucketCount("IOS.DefaultBrowser.Conversion90", false,
                                       1);
    histogram_tester.ExpectBucketCount("IOS.DefaultBrowser.Conversion180",
                                       false, 1);
  }

  // Simulate clicking the promo action button ("Open Settings") on the First
  // Run promo, then dismissing a subsequent promo, and opening a link after 30
  // days. The conversion should still be attributed to kFirstRun.
  RecordDefaultBrowserPromoLastAction(
      IOSDefaultBrowserPromoAction::kActionButton,
      IOSDefaultBrowserPromoSurface::kFirstRun);
  RecordDefaultBrowserPromoLastAction(IOSDefaultBrowserPromoAction::kDismiss);
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime,
                             (base::Time::Now() - base::Days(30)).ToNSDate());
  {
    base::HistogramTester histogram_tester;
    LogOpenHTTPURLFromExternalURL();
    histogram_tester.ExpectUniqueSample(
        "IOS.DefaultBrowser.Conversion.PromoSurface",
        IOSDefaultBrowserPromoSurface::kFirstRun, 1);
    histogram_tester.ExpectBucketCount("IOS.DefaultBrowser.Conversion7", true,
                                       1);
    histogram_tester.ExpectBucketCount("IOS.DefaultBrowser.Conversion14", true,
                                       1);
    histogram_tester.ExpectBucketCount("IOS.DefaultBrowser.Conversion28", true,
                                       1);
    histogram_tester.ExpectBucketCount("IOS.DefaultBrowser.Conversion90", false,
                                       1);
    histogram_tester.ExpectBucketCount("IOS.DefaultBrowser.Conversion180",
                                       false, 1);
  }

  // Simulate a subsequent conversion after 30 days without clicking any new
  // promo action button. Because the previous surface was reset after logging,
  // PromoSurface should not be recorded.
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime,
                             (base::Time::Now() - base::Days(30)).ToNSDate());
  {
    base::HistogramTester histogram_tester;
    LogOpenHTTPURLFromExternalURL();
    histogram_tester.ExpectTotalCount(
        "IOS.DefaultBrowser.Conversion.PromoSurface", 0);
  }

  // Simulate clicking the promo action button on a Tailored promo and opening a
  // link after 100 days.
  RecordDefaultBrowserPromoLastAction(
      IOSDefaultBrowserPromoAction::kActionButton,
      IOSDefaultBrowserPromoSurface::kTailored);
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime,
                             (base::Time::Now() - base::Days(100)).ToNSDate());
  {
    base::HistogramTester histogram_tester;
    LogOpenHTTPURLFromExternalURL();
    histogram_tester.ExpectUniqueSample(
        "IOS.DefaultBrowser.Conversion.PromoSurface",
        IOSDefaultBrowserPromoSurface::kTailored, 1);
    histogram_tester.ExpectBucketCount("IOS.DefaultBrowser.Conversion7", true,
                                       1);
    histogram_tester.ExpectBucketCount("IOS.DefaultBrowser.Conversion14", true,
                                       1);
    histogram_tester.ExpectBucketCount("IOS.DefaultBrowser.Conversion28", true,
                                       1);
    histogram_tester.ExpectBucketCount("IOS.DefaultBrowser.Conversion90", true,
                                       1);
    histogram_tester.ExpectBucketCount("IOS.DefaultBrowser.Conversion180",
                                       false, 1);
  }
}

// Tests ShouldShowDefaultBrowserPromoOverflowMenu under various
// conditions including multi-window and dismissal behavior.
TEST_F(DefaultBrowserUtilsTest, TestShouldShowDefaultBrowserPromoOverflowMenu) {
  testing::NiceMock<feature_engagement::test::MockTracker> mock_tracker;

  EXPECT_FALSE(ShouldShowDefaultBrowserPromoOverflowMenu(
      DefaultBrowserPromoOverflowMenuType::kShortcuts, nullptr));

  EXPECT_FALSE(ShouldShowDefaultBrowserPromoOverflowMenu(
      DefaultBrowserPromoOverflowMenuType::kShortcuts, &mock_tracker));

  // Enable feature flag with Shortcuts variation.
  feature_list_.InitAndEnableFeatureWithParameters(
      kDefaultBrowserPromoOverflowMenu,
      {{kDefaultBrowserPromoOverflowMenuTypeParam, "1"}});

  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime,
                             (base::Time::Now() - base::Days(2)).ToNSDate());
  EXPECT_TRUE(IsChromeLikelyDefaultBrowser());
  EXPECT_FALSE(ShouldShowDefaultBrowserPromoOverflowMenu(
      DefaultBrowserPromoOverflowMenuType::kShortcuts, &mock_tracker));

  // Clear HTTP URL open time so Chrome is not default.
  ClearDefaultBrowserPromoData();
  EXPECT_FALSE(IsChromeLikelyDefaultBrowser());

  EXPECT_CALL(mock_tracker,
              ShouldTriggerHelpUI(testing::Ref(
                  feature_engagement::
                      kIPHiOSPromoOverflowMenuShortcutsDefaultBrowserFeature)))
      .WillOnce(testing::Return(false));
  EXPECT_FALSE(ShouldShowDefaultBrowserPromoOverflowMenu(
      DefaultBrowserPromoOverflowMenuType::kShortcuts, &mock_tracker));

  EXPECT_CALL(mock_tracker,
              ShouldTriggerHelpUI(testing::Ref(
                  feature_engagement::
                      kIPHiOSPromoOverflowMenuShortcutsDefaultBrowserFeature)))
      .WillOnce(testing::Return(true));
  EXPECT_TRUE(ShouldShowDefaultBrowserPromoOverflowMenu(
      DefaultBrowserPromoOverflowMenuType::kShortcuts, &mock_tracker));

  // In multi-window setup, ShouldTriggerHelpUI is NOT queried again and returns
  // true.
  EXPECT_TRUE(ShouldShowDefaultBrowserPromoOverflowMenu(
      DefaultBrowserPromoOverflowMenuType::kShortcuts, &mock_tracker));

  // Dismissing first window should not dismiss FET yet.
  EXPECT_CALL(mock_tracker,
              Dismissed(testing::Ref(
                  feature_engagement::
                      kIPHiOSPromoOverflowMenuShortcutsDefaultBrowserFeature)))
      .Times(0);
  DismissDefaultBrowserPromoOverflowMenu(
      DefaultBrowserPromoOverflowMenuType::kShortcuts, &mock_tracker);

  // Dismissing second window should dismiss FET.
  EXPECT_CALL(mock_tracker,
              Dismissed(testing::Ref(
                  feature_engagement::
                      kIPHiOSPromoOverflowMenuShortcutsDefaultBrowserFeature)))
      .Times(1);
  DismissDefaultBrowserPromoOverflowMenu(
      DefaultBrowserPromoOverflowMenuType::kShortcuts, &mock_tracker);
}

// Tests ShouldShowDefaultBrowserPromoOverflowMenu with Destination type.
TEST_F(DefaultBrowserUtilsTest,
       TestShouldShowDefaultBrowserPromoOverflowMenuDestination) {
  testing::NiceMock<feature_engagement::test::MockTracker> mock_tracker;

  // Enable feature flag with Destination variation.
  feature_list_.InitAndEnableFeatureWithParameters(
      kDefaultBrowserPromoOverflowMenu,
      {{kDefaultBrowserPromoOverflowMenuTypeParam, "0"}});

  EXPECT_FALSE(IsChromeLikelyDefaultBrowser());

  // Mismatch in type param: querying kShortcuts should return false when
  // kDestination is active.
  EXPECT_FALSE(ShouldShowDefaultBrowserPromoOverflowMenu(
      DefaultBrowserPromoOverflowMenuType::kShortcuts, &mock_tracker));

  EXPECT_CALL(
      mock_tracker,
      ShouldTriggerHelpUI(testing::Ref(
          feature_engagement::
              kIPHiOSPromoOverflowMenuDestinationDefaultBrowserFeature)))
      .WillOnce(testing::Return(true));
  EXPECT_TRUE(ShouldShowDefaultBrowserPromoOverflowMenu(
      DefaultBrowserPromoOverflowMenuType::kDestination, &mock_tracker));

  // In multi-window setup, ShouldTriggerHelpUI is NOT queried again and returns
  // true.
  EXPECT_TRUE(ShouldShowDefaultBrowserPromoOverflowMenu(
      DefaultBrowserPromoOverflowMenuType::kDestination, &mock_tracker));

  // Dismissing first window should not dismiss FET yet.
  EXPECT_CALL(
      mock_tracker,
      Dismissed(testing::Ref(
          feature_engagement::
              kIPHiOSPromoOverflowMenuDestinationDefaultBrowserFeature)))
      .Times(0);
  DismissDefaultBrowserPromoOverflowMenu(
      DefaultBrowserPromoOverflowMenuType::kDestination, &mock_tracker);

  // Dismissing second window should dismiss FET.
  EXPECT_CALL(
      mock_tracker,
      Dismissed(testing::Ref(
          feature_engagement::
              kIPHiOSPromoOverflowMenuDestinationDefaultBrowserFeature)))
      .Times(1);
  DismissDefaultBrowserPromoOverflowMenu(
      DefaultBrowserPromoOverflowMenuType::kDestination, &mock_tracker);
}

// Tests `ShouldShowDefaultBrowserPromoOverflowMenu()` and independent
// multi-window refcounting per placement when `kBoth` is active.
TEST_F(DefaultBrowserUtilsTest,
       TestShouldShowDefaultBrowserPromoOverflowMenuBoth) {
  testing::NiceMock<feature_engagement::test::MockTracker> mock_tracker;

  feature_list_.InitAndEnableFeatureWithParameters(
      kDefaultBrowserPromoOverflowMenu,
      {{kDefaultBrowserPromoOverflowMenuTypeParam, "2"}});

  EXPECT_FALSE(IsChromeLikelyDefaultBrowser());

  // Eligibility is evaluated independently per placement.
  EXPECT_CALL(
      mock_tracker,
      ShouldTriggerHelpUI(testing::Ref(
          feature_engagement::
              kIPHiOSPromoOverflowMenuDestinationDefaultBrowserFeature)))
      .WillOnce(testing::Return(false))
      .WillOnce(testing::Return(true));
  EXPECT_CALL(mock_tracker,
              ShouldTriggerHelpUI(testing::Ref(
                  feature_engagement::
                      kIPHiOSPromoOverflowMenuShortcutsDefaultBrowserFeature)))
      .WillOnce(testing::Return(true));

  EXPECT_FALSE(ShouldShowDefaultBrowserPromoOverflowMenu(
      DefaultBrowserPromoOverflowMenuType::kDestination, &mock_tracker));
  EXPECT_TRUE(ShouldShowDefaultBrowserPromoOverflowMenu(
      DefaultBrowserPromoOverflowMenuType::kShortcuts, &mock_tracker));
  EXPECT_TRUE(ShouldShowDefaultBrowserPromoOverflowMenu(
      DefaultBrowserPromoOverflowMenuType::kDestination, &mock_tracker));

  // Second window increments each placement's refcount without re-querying FET.
  EXPECT_TRUE(ShouldShowDefaultBrowserPromoOverflowMenu(
      DefaultBrowserPromoOverflowMenuType::kDestination, &mock_tracker));
  EXPECT_TRUE(ShouldShowDefaultBrowserPromoOverflowMenu(
      DefaultBrowserPromoOverflowMenuType::kShortcuts, &mock_tracker));

  // Dismissing destination across both windows only dismisses destination.
  EXPECT_CALL(
      mock_tracker,
      Dismissed(testing::Ref(
          feature_engagement::
              kIPHiOSPromoOverflowMenuDestinationDefaultBrowserFeature)))
      .Times(0);
  EXPECT_CALL(mock_tracker,
              Dismissed(testing::Ref(
                  feature_engagement::
                      kIPHiOSPromoOverflowMenuShortcutsDefaultBrowserFeature)))
      .Times(0);
  DismissDefaultBrowserPromoOverflowMenu(
      DefaultBrowserPromoOverflowMenuType::kDestination, &mock_tracker);

  EXPECT_CALL(
      mock_tracker,
      Dismissed(testing::Ref(
          feature_engagement::
              kIPHiOSPromoOverflowMenuDestinationDefaultBrowserFeature)))
      .Times(1);
  DismissDefaultBrowserPromoOverflowMenu(
      DefaultBrowserPromoOverflowMenuType::kDestination, &mock_tracker);

  // Shortcuts remains refcounted across both windows after destination clears.
  DismissDefaultBrowserPromoOverflowMenu(
      DefaultBrowserPromoOverflowMenuType::kShortcuts, &mock_tracker);

  EXPECT_CALL(mock_tracker,
              Dismissed(testing::Ref(
                  feature_engagement::
                      kIPHiOSPromoOverflowMenuShortcutsDefaultBrowserFeature)))
      .Times(1);
  DismissDefaultBrowserPromoOverflowMenu(
      DefaultBrowserPromoOverflowMenuType::kShortcuts, &mock_tracker);
}

// Tests MaybeShowContextualDefaultBrowserPromo under various conditions.
TEST_F(DefaultBrowserUtilsTest, TestMaybeShowContextualDefaultBrowserPromo) {
  testing::NiceMock<feature_engagement::test::MockTracker> mock_tracker;
  id mock_handler =
      OCMProtocolMock(@protocol(ContextualDefaultBrowserPromoCommands));

  // Should not trigger when tracker or handler is nil.
  MaybeShowContextualDefaultBrowserPromo(nullptr, mock_handler);
  MaybeShowContextualDefaultBrowserPromo(&mock_tracker, nil);

  // Should not trigger when Chrome is likely default browser.
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime,
                             (base::Time::Now() - base::Days(2)).ToNSDate());
  EXPECT_TRUE(IsChromeLikelyDefaultBrowser());
  OCMReject([mock_handler showContextualDefaultBrowserPromoWithType:
                              ContextualDefaultBrowserPromoType::kGemini]);
  MaybeShowContextualDefaultBrowserPromo(&mock_tracker, mock_handler);

  // Clear HTTP URL open time so Chrome is not default.
  ClearDefaultBrowserPromoData();
  EXPECT_FALSE(IsChromeLikelyDefaultBrowser());

  // Should not trigger when feature flag is disabled.
  MaybeShowContextualDefaultBrowserPromo(&mock_tracker, mock_handler);

  // Enable feature flag.
  feature_list_.InitAndEnableFeature(kIOSDefaultBrowserContextualPromo);

  // Should not trigger handler when FET returns false.
  EXPECT_CALL(mock_tracker,
              ShouldTriggerHelpUI(testing::Ref(
                  feature_engagement::
                      kIPHiOSPromoContextualDefaultBrowserGeminiFeature)))
      .WillOnce(testing::Return(false));
  MaybeShowContextualDefaultBrowserPromo(&mock_tracker, mock_handler);
  EXPECT_OCMOCK_VERIFY(mock_handler);

  // Should trigger handler when FET returns true.
  mock_handler =
      OCMProtocolMock(@protocol(ContextualDefaultBrowserPromoCommands));
  EXPECT_CALL(mock_tracker,
              ShouldTriggerHelpUI(testing::Ref(
                  feature_engagement::
                      kIPHiOSPromoContextualDefaultBrowserGeminiFeature)))
      .WillOnce(testing::Return(true));
  OCMExpect([mock_handler showContextualDefaultBrowserPromoWithType:
                              ContextualDefaultBrowserPromoType::kGemini]);
  MaybeShowContextualDefaultBrowserPromo(&mock_tracker, mock_handler);
  EXPECT_OCMOCK_VERIFY(mock_handler);
}

// Tests that `LogDefaultBrowserFullscreenPromoOpportunity()` records
// `FirstTime` and `Regular` histograms across score buckets, cohort updates,
// and model failures.
TEST_F(DefaultBrowserUtilsTest, LogDefaultBrowserFullscreenPromoOpportunity) {
  base::HistogramTester histogram_tester;

  // 1. First eligible opportunity with score 0.05 (bucket < 0.1).
  LogDefaultBrowserFullscreenPromoOpportunity(0.05f);

  histogram_tester.ExpectUniqueSample(
      kOpportunityFirstTime,
      IOSDefaultBrowserVideoPromoOpportunity::kScoreUnder0_1, 1);
  histogram_tester.ExpectUniqueSample(kOpportunityScoreFirstTime, 5, 1);
  histogram_tester.ExpectUniqueSample(
      kOpportunityRegular,
      IOSDefaultBrowserVideoPromoOpportunity::kScoreUnder0_1, 1);
  histogram_tester.ExpectUniqueSample(kOpportunityScoreRegular, 5, 1);

  // 2. Second eligible opportunity with score 0.35 (bucket 0.2 - 0.4).
  // FirstTime histograms should NOT be re-recorded.
  LogDefaultBrowserFullscreenPromoOpportunity(0.35f);

  histogram_tester.ExpectTotalCount(kOpportunityFirstTime, 1);
  histogram_tester.ExpectTotalCount(kOpportunityScoreFirstTime, 1);
  histogram_tester.ExpectBucketCount(
      kOpportunityRegular,
      IOSDefaultBrowserVideoPromoOpportunity::kScore0_2To0_4, 1);
  histogram_tester.ExpectBucketCount(kOpportunityScoreRegular, 35, 1);

  // 3. Third eligible opportunity with model failure (`std::nullopt`).
  // Records `kModelExecutionFailed` only in `Opportunity2.Regular`.
  LogDefaultBrowserFullscreenPromoOpportunity(std::nullopt);

  histogram_tester.ExpectTotalCount(kOpportunityFirstTime, 1);
  histogram_tester.ExpectTotalCount(kOpportunityScoreFirstTime, 1);
  histogram_tester.ExpectBucketCount(
      kOpportunityRegular,
      IOSDefaultBrowserVideoPromoOpportunity::kModelExecutionFailed, 1);
  histogram_tester.ExpectBucketCount(
      kOpportunityRegular,
      IOSDefaultBrowserVideoPromoOpportunity::kScore0_6AndAbove, 0);
  histogram_tester.ExpectTotalCount(kOpportunityScoreRegular, 2);
  histogram_tester.ExpectBucketCount(kOpportunityScoreRegular, 100, 0);

  // 4. Fourth opportunity with a new Finch experiment cohort (cohort 2).
  // FirstTime histograms should record again for the new cohort.
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      segmentation_platform::features::kDefaultBrowserPromoPropensityModel,
      {{"opportunity_experiment_cohort", "2"}});

  LogDefaultBrowserFullscreenPromoOpportunity(0.15f);

  histogram_tester.ExpectTotalCount(kOpportunityFirstTime, 2);
  histogram_tester.ExpectBucketCount(
      kOpportunityFirstTime,
      IOSDefaultBrowserVideoPromoOpportunity::kScore0_1To0_2, 1);
  histogram_tester.ExpectBucketCount(kOpportunityScoreFirstTime, 15, 1);
}

// Tests that model failures (`std::nullopt` or non-finite scores) do not log
// `FirstTime` or `OpportunityScore2.*` histograms, do not lock the `FirstTime`
// cohort pref, and allow a subsequent valid score to record `FirstTime`.
TEST_F(DefaultBrowserUtilsTest,
       DoesNotLockFirstTimeCohortOrLogScoreOnModelFailure) {
  base::HistogramTester histogram_tester;

  LogDefaultBrowserFullscreenPromoOpportunity(std::nullopt);
  LogDefaultBrowserFullscreenPromoOpportunity(
      std::numeric_limits<float>::quiet_NaN());
  LogDefaultBrowserFullscreenPromoOpportunity(
      std::numeric_limits<float>::infinity());
  LogDefaultBrowserFullscreenPromoOpportunity(
      -std::numeric_limits<float>::infinity());

  EXPECT_EQ(local_state()->GetInteger(
                prefs::kIosDefaultBrowserPromoOpportunityFirstTimeCohort),
            0);
  histogram_tester.ExpectTotalCount(kOpportunityFirstTime, 0);
  histogram_tester.ExpectTotalCount(kOpportunityScoreFirstTime, 0);
  histogram_tester.ExpectTotalCount(kOpportunityScoreRegular, 0);
  histogram_tester.ExpectUniqueSample(
      kOpportunityRegular,
      IOSDefaultBrowserVideoPromoOpportunity::kModelExecutionFailed, 4);

  // A subsequent valid evaluation records `FirstTime` and locks the cohort.
  LogDefaultBrowserFullscreenPromoOpportunity(0.25f);
  EXPECT_EQ(local_state()->GetInteger(
                prefs::kIosDefaultBrowserPromoOpportunityFirstTimeCohort),
            1);
  LogDefaultBrowserFullscreenPromoOpportunity(0.75f);

  histogram_tester.ExpectUniqueSample(
      kOpportunityFirstTime,
      IOSDefaultBrowserVideoPromoOpportunity::kScore0_2To0_4, 1);
  histogram_tester.ExpectUniqueSample(kOpportunityScoreFirstTime, 25, 1);
  histogram_tester.ExpectTotalCount(kOpportunityRegular, 6);
  histogram_tester.ExpectBucketCount(
      kOpportunityRegular,
      IOSDefaultBrowserVideoPromoOpportunity::kScore0_2To0_4, 1);
  histogram_tester.ExpectBucketCount(
      kOpportunityRegular,
      IOSDefaultBrowserVideoPromoOpportunity::kScore0_6AndAbove, 1);
  histogram_tester.ExpectTotalCount(kOpportunityScoreRegular, 2);
  histogram_tester.ExpectBucketCount(kOpportunityScoreRegular, 25, 1);
  histogram_tester.ExpectBucketCount(kOpportunityScoreRegular, 75, 1);
  histogram_tester.ExpectBucketCount(kOpportunityScoreRegular, 100, 0);
}

// Tests that `RecordDefaultBrowserFREPromoShown()` persists the display time
// and `WasDefaultBrowserFREPromoShownRecently()` enforces the requested window,
// rejecting timestamps in the future.
TEST_F(DefaultBrowserUtilsTest,
       WasDefaultBrowserFREPromoShownRecentlyRespectsWindow) {
  EXPECT_FALSE(
      WasDefaultBrowserFREPromoShownRecently(kDefaultBrowserFREPromoWindow));

  RecordDefaultBrowserFREPromoShown();
  EXPECT_EQ(local_state()->GetTime(prefs::kIosDefaultBrowserFREPromoShownTime),
            base::Time::Now());
  EXPECT_TRUE(
      WasDefaultBrowserFREPromoShownRecently(kDefaultBrowserFREPromoWindow));

  task_environment_.FastForwardBy(kDefaultBrowserFREPromoWindow);
  EXPECT_TRUE(
      WasDefaultBrowserFREPromoShownRecently(kDefaultBrowserFREPromoWindow));

  task_environment_.FastForwardBy(base::Minutes(1));
  EXPECT_FALSE(
      WasDefaultBrowserFREPromoShownRecently(kDefaultBrowserFREPromoWindow));

  // Timestamps in the future (e.g., after a backward clock adjustment) are
  // outside the window.
  local_state()->SetTime(prefs::kIosDefaultBrowserFREPromoShownTime,
                         base::Time::Now() + base::Minutes(1));
  EXPECT_FALSE(
      WasDefaultBrowserFREPromoShownRecently(kDefaultBrowserFREPromoWindow));
}
}  // namespace
