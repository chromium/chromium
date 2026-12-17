// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/default_browser/model/default_browser_interest_signals.h"

#import "base/time/time.h"
#import "components/feature_engagement/public/event_constants.h"
#import "components/feature_engagement/test/mock_tracker.h"
#import "ios/chrome/browser/default_browser/model/utils.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/platform_test.h"

namespace {

using DefaultBrowserInterestSignalsTest = PlatformTest;

// Tests that pasting and navigating to a URL records the promo signal.
TEST_F(DefaultBrowserInterestSignalsTest,
       URLCopyPasteAndNavigateNotifiesTracker) {
  feature_engagement::test::MockTracker tracker;
  EXPECT_CALL(tracker,
              NotifyEvent(feature_engagement::events::
                              kGenericDefaultBrowserPromoConditionsMet));

  default_browser::NotifyOmniboxURLCopyPasteAndNavigate(
      /*is_off_record=*/false, &tracker, /*scene_state=*/nil);
}

// Tests that pasting and navigating to a URL in Incognito records nothing.
TEST_F(DefaultBrowserInterestSignalsTest,
       URLCopyPasteAndNavigateInIncognitoDoesNotNotifyTracker) {
  feature_engagement::test::MockTracker tracker;
  EXPECT_CALL(tracker, NotifyEvent(testing::_)).Times(0);

  default_browser::NotifyOmniboxURLCopyPasteAndNavigate(
      /*is_off_record=*/true, &tracker, /*scene_state=*/nil);
}

// Tests that pasting and searching a text records the promo signal.
TEST_F(DefaultBrowserInterestSignalsTest,
       TextCopyPasteAndNavigateNotifiesTracker) {
  feature_engagement::test::MockTracker tracker;
  EXPECT_CALL(tracker,
              NotifyEvent(feature_engagement::events::
                              kGenericDefaultBrowserPromoConditionsMet));

  default_browser::NotifyOmniboxTextCopyPasteAndNavigate(
      /*is_off_record=*/false, &tracker);
}

// Tests that pasting and searching a text in Incognito records nothing.
TEST_F(DefaultBrowserInterestSignalsTest,
       TextCopyPasteAndNavigateInIncognitoDoesNotNotifyTracker) {
  feature_engagement::test::MockTracker tracker;
  EXPECT_CALL(tracker, NotifyEvent(testing::_)).Times(0);

  default_browser::NotifyOmniboxTextCopyPasteAndNavigate(
      /*is_off_record=*/true, &tracker);
}

// Tests that showing the Default Browser FRE promo notifies the tracker and
// records the display timestamp.
TEST_F(DefaultBrowserInterestSignalsTest,
       DefaultBrowserFREPromoShownNotifiesTrackerAndRecordsTimestamp) {
  IOSChromeScopedTestingLocalState testing_local_state;
  feature_engagement::test::MockTracker tracker;
  EXPECT_CALL(
      tracker,
      NotifyEvent(feature_engagement::events::kIOSDefaultBrowserFREShown));
  ASSERT_FALSE(
      WasDefaultBrowserFREPromoShownRecently(kDefaultBrowserFREPromoWindow));

  default_browser::NotifyDefaultBrowserFREPromoShown(&tracker);

  EXPECT_TRUE(
      WasDefaultBrowserFREPromoShownRecently(kDefaultBrowserFREPromoWindow));
}

// Tests that showing the Default Browser FRE promo still records the display
// timestamp when the tracker is null.
TEST_F(DefaultBrowserInterestSignalsTest,
       DefaultBrowserFREPromoShownRecordsTimestampWithoutTracker) {
  IOSChromeScopedTestingLocalState testing_local_state;
  ASSERT_FALSE(
      WasDefaultBrowserFREPromoShownRecently(kDefaultBrowserFREPromoWindow));

  default_browser::NotifyDefaultBrowserFREPromoShown(/*tracker=*/nullptr);

  EXPECT_TRUE(
      WasDefaultBrowserFREPromoShownRecently(kDefaultBrowserFREPromoWindow));
}

}  // namespace
