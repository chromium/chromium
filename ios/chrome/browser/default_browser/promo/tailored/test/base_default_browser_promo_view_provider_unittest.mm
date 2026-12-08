// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/default_browser/promo/tailored/ui/base_default_browser_promo_view_provider.h"

#import "base/apple/foundation_util.h"
#import "base/feature_list.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/metrics/user_action_tester.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "ios/chrome/browser/default_browser/model/utils.h"
#import "ios/chrome/browser/default_browser/model/utils_test_support.h"
#import "ios/chrome/browser/default_browser/promo/tailored/ui/all_tabs_default_browser_promo_view_provider.h"
#import "ios/chrome/browser/default_browser/promo/tailored/ui/made_for_ios_default_browser_promo_view_provider.h"
#import "ios/chrome/browser/default_browser/promo/tailored/ui/stay_safe_default_browser_promo_view_provider.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

#pragma mark - Fixture.

@interface TestDefaultBrowserPromoViewProvider
    : BaseDefaultBrowserPromoViewProvider
@end

@implementation TestDefaultBrowserPromoViewProvider

- (UIImage*)promoImage {
  return [UIImage imageNamed:@"all_your_tabs"];
}

- (NSString*)promoTitle {
  return @"Test Title";
}

- (NSString*)promoSubtitle {
  return @"Test Subtitle";
}

- (promos_manager::Promo)promoIdentifier {
  return promos_manager::Promo::AllTabsDefaultBrowser;
}

- (const base::Feature&)featureEngagementIdentifier {
  return feature_engagement::kIPHiOSPromoAllTabsFeature;
}

- (IOSDefaultBrowserPromoType)defaultBrowserPromoType {
  return IOSDefaultBrowserPromoType::kAllTabs;
}

@end

// Fixture to test BaseDefaultBrowserPromoViewProvider.
class BaseDefaultBrowserPromoViewProviderTest : public PlatformTest {
 public:
  ~BaseDefaultBrowserPromoViewProviderTest() override {
    EXPECT_OCMOCK_VERIFY(mock_application_);
  }

 protected:
  void SetUp() override {
    PlatformTest::SetUp();

    test_provider_ = [[TestDefaultBrowserPromoViewProvider alloc] init];
    mock_application_ = OCMStrictClassMock([UIApplication class]);
    test_provider_.application = mock_application_;

    ClearDefaultBrowserPromoData();
  }

  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestDefaultBrowserPromoViewProvider* test_provider_;
  id mock_application_;
};

#pragma mark - Tests.

// Tests that all expected metrics and logs are recorded on promo display.
TEST_F(BaseDefaultBrowserPromoViewProviderTest, TestRecordMetricsOnDisplay) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;

  // Notify the view provider that promo was displayed.
  [test_provider_ promoWasDisplayed];

  // Check that all expected UMA histograms are recorded.
  histogram_tester.ExpectTotalCount("IOS.DefaultBrowserPromo.Shown", 1);
  histogram_tester.ExpectBucketCount("IOS.DefaultBrowserPromo.Shown", 3, 1);

  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "IOS.DefaultBrowserPromo.TailoredFullscreen.Appear"));
}

// Tests that the Stay Safe promo is recorded in its own `Shown` bucket.
TEST_F(BaseDefaultBrowserPromoViewProviderTest,
       TestRecordShownMetricForStaySafe) {
  base::HistogramTester histogram_tester;
  StaySafeDefaultBrowserPromoViewProvider* provider =
      [[StaySafeDefaultBrowserPromoViewProvider alloc] init];

  [provider promoWasDisplayed];

  // Stay Safe is bucket 2 of the persisted `IOSDefaultBrowserPromoType`.
  histogram_tester.ExpectUniqueSample("IOS.DefaultBrowserPromo.Shown", 2, 1);
}

// Tests that the Made for iOS promo is recorded in its own `Shown` bucket.
TEST_F(BaseDefaultBrowserPromoViewProviderTest,
       TestRecordShownMetricForMadeForIOS) {
  base::HistogramTester histogram_tester;
  MadeForIOSDefaultBrowserPromoViewProvider* provider =
      [[MadeForIOSDefaultBrowserPromoViewProvider alloc] init];

  [provider promoWasDisplayed];

  // Made for iOS is bucket 1 of the persisted `IOSDefaultBrowserPromoType`.
  histogram_tester.ExpectUniqueSample("IOS.DefaultBrowserPromo.Shown", 1, 1);
}

// Tests that all expected metrics and logs are recorded on primary action.
TEST_F(BaseDefaultBrowserPromoViewProviderTest,
       TestRecordMetricsOnPrimaryAction) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;

  OCMExpect([mock_application_ openURL:[OCMArg any]
                               options:[OCMArg any]
                     completionHandler:[OCMArg any]]);

  // Notify the view provider that primary button was tapped.
  [test_provider_ standardPromoPrimaryAction];

  // Check that all expected UMA histograms are recorded.
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultBrowserFullscreenTailoredPromoAllTabs", 1);
  histogram_tester.ExpectBucketCount(
      "IOS.DefaultBrowserFullscreenTailoredPromoAllTabs", 0, 1);

  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "IOS.DefaultBrowserPromo.TailoredFullscreen.Accepted"));
}

// Tests that all expected metrics and logs are recorded on secondary action.
TEST_F(BaseDefaultBrowserPromoViewProviderTest,
       TestRecordMetricsOnSecondaryAction) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;

  // Notify the view provider that secondary button was tapped.
  [test_provider_ standardPromoSecondaryAction];

  // Check that all expected UMA histograms are recorded.
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultBrowserFullscreenTailoredPromoAllTabs", 1);
  histogram_tester.ExpectBucketCount(
      "IOS.DefaultBrowserFullscreenTailoredPromoAllTabs", 1, 1);

  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "IOS.DefaultBrowserPromo.TailoredFullscreen.Cancel"));
}

// Tests that all expected metrics and logs are recorded on learn more.
TEST_F(BaseDefaultBrowserPromoViewProviderTest, TestRecordMetricsOnLearnMore) {
  base::UserActionTester user_action_tester;

  // Notify the view provider that learn more was tapped.
  UIViewController* view_controller =
      [test_provider_ viewControllerWithActionHandler:nil];
  ASSERT_TRUE([view_controller isKindOfClass:[UINavigationController class]]);
  UINavigationController* navigation_controller =
      base::apple::ObjCCastStrict<UINavigationController>(view_controller);
  UIBarButtonItem* learn_more_item =
      navigation_controller.topViewController.navigationItem.leftBarButtonItem;
  [[UIApplication sharedApplication] sendAction:learn_more_item.action
                                             to:learn_more_item.target
                                           from:learn_more_item
                                       forEvent:nil];

  // Check that all expected UMA histograms are recorded.
  EXPECT_EQ(1,
            user_action_tester.GetActionCount(
                "IOS.DefaultBrowserPromo.TailoredFullscreen.MoreInfoTapped"));
}

// Tests that all expected metrics and logs are recorded on dismiss.
TEST_F(BaseDefaultBrowserPromoViewProviderTest, TestRecordMetricsOnDismiss) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;

  // Notify the view provider that promo was dismissed.
  [test_provider_ standardPromoDismissSwipe];

  // Check that all expected UMA histograms are recorded.
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultBrowserFullscreenTailoredPromoAllTabs", 1);
  histogram_tester.ExpectBucketCount(
      "IOS.DefaultBrowserFullscreenTailoredPromoAllTabs", 3, 1);
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "IOS.DefaultBrowserPromo.TailoredFullscreen.Dismiss"));
}
