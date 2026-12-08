// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <string>

#import "components/feature_engagement/public/feature_constants.h"
#import "ios/chrome/browser/metrics/model/metrics_app_interface.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/chrome/test/earl_grey/chrome_test_case.h"
#import "ios/testing/earl_grey/app_launch_configuration.h"
#import "ios/testing/earl_grey/app_launch_manager.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "ui/base/l10n/l10n_util.h"

using chrome_test_util::ButtonStackPrimaryButton;
using chrome_test_util::ButtonStackSecondaryButton;
using chrome_test_util::ButtonStackTertiaryButton;

namespace {

// Experimental setting forcing the Promos Manager to display a given promo.
NSString* const kNextPromoForDisplayOverrideKey =
    @"NextPromoForDisplayOverride";

// Promos Manager name of the fullscreen default browser promo.
const char kDefaultBrowserPromoName[] = "promos_manager::Promo::DefaultBrowser";

// Histogram recording the actions taken on the promo, and its buckets. The
// buckets should match `IOSDefaultBrowserVideoPromoAction`.
NSString* const kPromoActionHistogram =
    @"IOS.DefaultBrowserVideoPromo.Fullscreen";
const int kSecondaryActionBucket = 1;
const int kSwipeDownBucket = 2;
const int kTertiaryActionBucket = 3;

// Returns a matcher for the promo title.
id<GREYMatcher> PromoTitle() {
  return grey_text(
      l10n_util::GetNSString(IDS_IOS_DEFAULT_BROWSER_VIDEO_PROMO_TITLE_TEXT));
}

// Returns a matcher for the promo subtitle.
id<GREYMatcher> PromoSubtitle() {
  // The instructions lead to the Default Apps settings when available.
  int subtitle_id = IDS_IOS_DEFAULT_BROWSER_VIDEO_PROMO_SUBTITLE_TEXT;
  if (@available(iOS 18.3, *)) {
    subtitle_id =
        IDS_IOS_DEFAULT_BROWSER_VIDEO_PROMO_DEFAULT_APPS_SUBTITLE_TEXT;
  }
  return grey_text(l10n_util::GetNSString(subtitle_id));
}

// Checks that the promo is displayed, with or without its "Remind me later"
// button.
void VerifyPromoDisplayedWithRemindMeLater(BOOL has_remind_me_later) {
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:PromoTitle()];
  [[EarlGrey selectElementWithMatcher:PromoSubtitle()]
      assertWithMatcher:grey_sufficientlyVisible()];
  [[EarlGrey selectElementWithMatcher:ButtonStackPrimaryButton()]
      assertWithMatcher:grey_sufficientlyVisible()];
  [[EarlGrey selectElementWithMatcher:ButtonStackSecondaryButton()]
      assertWithMatcher:grey_sufficientlyVisible()];
  [[EarlGrey selectElementWithMatcher:ButtonStackTertiaryButton()]
      assertWithMatcher:has_remind_me_later ? grey_sufficientlyVisible()
                                            : grey_notVisible()];
}

// Checks that the promo was dismissed and that `bucket` is the only action
// recorded.
void VerifyPromoDismissedWithActionBucket(int bucket) {
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:PromoTitle()];
  chrome_test_util::GREYAssertErrorNil([MetricsAppInterface
      expectUniqueSampleWithCount:1
                        forBucket:bucket
                     forHistogram:kPromoActionHistogram]);
}

}  // namespace

// Tests the fullscreen default browser promo showing the instructions video.
@interface DefaultBrowserGenericPromoTestCase : ChromeTestCase
@end

@implementation DefaultBrowserGenericPromoTestCase

#pragma mark - BaseEarlGreyTestCase

- (void)setUp {
  [super setUp];
  chrome_test_util::GREYAssertErrorNil(
      [MetricsAppInterface setupHistogramTester]);
}

- (AppLaunchConfiguration)appConfigurationForTestCase {
  AppLaunchConfiguration config = [super appConfigurationForTestCase];
  config.relaunch_policy = ForceRelaunchByCleanShutdown;
  config.additional_args.push_back("-NextPromoForDisplayOverride");
  config.additional_args.push_back(kDefaultBrowserPromoName);
  if ([self isRunningTest:@selector(testRemindMeLater)]) {
    config.features_enabled.push_back(
        feature_engagement::kIPHiOSPromoDefaultBrowserReminderFeature);
  }
  return config;
}

#pragma mark - ChromeTestCase

- (void)tearDownHelper {
  chrome_test_util::GREYAssertErrorNil(
      [MetricsAppInterface releaseHistogramTester]);
  [ChromeEarlGrey
      removeUserDefaultsObjectForKey:kNextPromoForDisplayOverrideKey];
  [ChromeEarlGrey
      resetDataForLocalStatePref:prefs::kIosDefaultBrowserPromoLastAction];
  [ChromeEarlGrey resetDataForLocalStatePref:
                      prefs::kIosDefaultBrowserPromoLastActionSurface];
  [ChromeEarlGrey
      clearUserPrefWithName:prefs::kIosPromosManagerSingleDisplayActivePromos];
  [super tearDownHelper];
}

#pragma mark - Tests

// Tests that the promo is displayed and dismissed with its secondary action.
- (void)testDismissWithSecondaryAction {
  VerifyPromoDisplayedWithRemindMeLater(/*has_remind_me_later=*/NO);

  [[EarlGrey selectElementWithMatcher:ButtonStackSecondaryButton()]
      performAction:grey_tap()];

  VerifyPromoDismissedWithActionBucket(kSecondaryActionBucket);
}

// Tests that the promo is dismissed when swiped down.
- (void)testDismissBySwipingDown {
  VerifyPromoDisplayedWithRemindMeLater(/*has_remind_me_later=*/NO);

  [[EarlGrey selectElementWithMatcher:PromoTitle()]
      performAction:grey_swipeFastInDirection(kGREYDirectionDown)];

  VerifyPromoDismissedWithActionBucket(kSwipeDownBucket);
}

// Tests that the promo can be postponed with "Remind me later", and that the
// registered reminder promo is displayed on the next launch without offering
// to postpone it again.
- (void)testRemindMeLater {
  VerifyPromoDisplayedWithRemindMeLater(/*has_remind_me_later=*/YES);

  [[EarlGrey selectElementWithMatcher:ButtonStackTertiaryButton()]
      performAction:grey_tap()];

  VerifyPromoDismissedWithActionBucket(kTertiaryActionBucket);

  // Clear the forced promo override and relaunch with the reminder IPH enabled
  // so the Promos Manager displays the registered reminder promo.
  [ChromeEarlGrey
      removeUserDefaultsObjectForKey:kNextPromoForDisplayOverrideKey];
  chrome_test_util::GREYAssertErrorNil(
      [MetricsAppInterface releaseHistogramTester]);

  AppLaunchConfiguration config = [super appConfigurationForTestCase];
  config.relaunch_policy = ForceRelaunchByCleanShutdown;
  config.features_enabled.push_back(
      feature_engagement::kIPHiOSPromoDefaultBrowserReminderFeature);
  config.iph_feature_enabled =
      feature_engagement::kIPHiOSPromoDefaultBrowserReminderFeature.name;
  [[AppLaunchManager sharedManager] ensureAppLaunchedWithConfiguration:config];
  chrome_test_util::GREYAssertErrorNil(
      [MetricsAppInterface setupHistogramTester]);

  VerifyPromoDisplayedWithRemindMeLater(/*has_remind_me_later=*/NO);

  [[EarlGrey selectElementWithMatcher:ButtonStackSecondaryButton()]
      performAction:grey_tap()];

  VerifyPromoDismissedWithActionBucket(kSecondaryActionBucket);
}

@end
