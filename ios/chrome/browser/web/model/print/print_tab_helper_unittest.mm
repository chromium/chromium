// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/web/model/print/print_tab_helper.h"

#import <array>

#import "base/test/task_environment.h"
#import "base/time/time.h"
#import "components/sync_preferences/pref_service_mock_factory.h"
#import "components/sync_preferences/pref_service_syncable.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/web/model/print/print_handler.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/web_state.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

@interface PrintTabHelperTestPrinter : NSObject <PrintHandler>
@property(nonatomic, readwrite) int printCount;
@end

@implementation PrintTabHelperTestPrinter
- (void)printView:(UIView*)view withTitle:(NSString*)title {
  self.printCount++;
}

- (void)printView:(UIView*)view
             withTitle:(NSString*)title
    baseViewController:(UIViewController*)baseViewController {
  self.printCount++;
}

- (void)printImage:(UIImage*)image
                 title:(NSString*)title
    baseViewController:(UIViewController*)baseViewController {
  self.printCount++;
}
@end

class PrintTabHelperTest : public PlatformTest {
 protected:
  PrintTabHelperTest() {
    profile_ = TestProfileIOS::Builder().Build();
    web_state_.SetBrowserState(profile_.get());

    printer_ = [[PrintTabHelperTestPrinter alloc] init];
    PrintTabHelper::CreateForWebState(&web_state_);
    PrintTabHelper::FromWebState(&web_state_)->set_printer(printer_);
  }

  PrintTabHelper* tab_helper() {
    return PrintTabHelper::FromWebState(&web_state_);
  }

  // Notifies `web_state_` observers of a finished navigation with the given
  // properties.
  void FinishNavigation(bool has_committed,
                        bool is_same_document,
                        bool is_renderer_initiated,
                        bool has_user_gesture) {
    web::FakeNavigationContext context;
    context.SetWebState(&web_state_);
    context.SetHasCommitted(has_committed);
    context.SetIsSameDocument(is_same_document);
    context.SetIsRendererInitiated(is_renderer_initiated);
    context.SetHasUserGesture(has_user_gesture);
    web_state_.OnNavigationFinished(&context);
  }

  PrintTabHelperTestPrinter* printer_;
  web::WebTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  std::unique_ptr<TestProfileIOS> profile_;
  web::FakeWebState web_state_;
};

// Tests that printing succeeds when the pref controlling printing is enabled.
TEST_F(PrintTabHelperTest, PrintEnabled) {
  ASSERT_EQ(printer_.printCount, 0);

  tab_helper()->Print(/*is_user_initiated=*/false);
  EXPECT_EQ(printer_.printCount, 1);
}

// Tests that printing is ignored when the pref controlling printing is
// disabled and does not advance the throttle state.
TEST_F(PrintTabHelperTest, PrintDisabled) {
  ASSERT_EQ(printer_.printCount, 0);
  profile_->GetPrefs()->SetBoolean(prefs::kPrintingEnabled, false);

  tab_helper()->Print(/*is_user_initiated=*/false);
  EXPECT_EQ(printer_.printCount, 0);

  profile_->GetPrefs()->SetBoolean(prefs::kPrintingEnabled, true);
  tab_helper()->Print(/*is_user_initiated=*/false);
  EXPECT_EQ(printer_.printCount, 1);
}

// Tests that an ungestured print call without an attached printer does not
// advance the throttle state.
TEST_F(PrintTabHelperTest, NoPrinterDoesNotAdvanceThrottle) {
  tab_helper()->set_printer(nil);
  tab_helper()->Print(/*is_user_initiated=*/false);
  EXPECT_EQ(printer_.printCount, 0);

  tab_helper()->set_printer(printer_);
  tab_helper()->Print(/*is_user_initiated=*/false);
  EXPECT_EQ(printer_.printCount, 1);
}

// Tests that repeated ungestured print calls follow the [2, 2, 2, 4, 8, 16, 32]
// second backoff schedule and remain capped at 32 seconds without overflow.
TEST_F(PrintTabHelperTest, UngesturedPrintsUseExponentialBackoff) {
  tab_helper()->Print(/*is_user_initiated=*/false);
  int expected_count = 1;
  ASSERT_EQ(printer_.printCount, expected_count);

  constexpr auto kExpectedIntervals = std::to_array<base::TimeDelta>({
      base::Seconds(2),
      base::Seconds(2),
      base::Seconds(2),
      base::Seconds(4),
      base::Seconds(8),
      base::Seconds(16),
      base::Seconds(32),
      base::Seconds(32),
  });
  for (size_t i = 0; i < kExpectedIntervals.size(); ++i) {
    SCOPED_TRACE(i);
    task_environment_.FastForwardBy(kExpectedIntervals[i] -
                                    base::Milliseconds(1));
    tab_helper()->Print(/*is_user_initiated=*/false);
    EXPECT_EQ(printer_.printCount, expected_count);

    task_environment_.FastForwardBy(base::Milliseconds(1));
    tab_helper()->Print(/*is_user_initiated=*/false);
    ++expected_count;
    EXPECT_EQ(printer_.printCount, expected_count);
  }

  // Advance well past 32-bit shift width to ensure the cap stays at 32 seconds
  // without integer overflow.
  for (int i = 0; i < 32; ++i) {
    SCOPED_TRACE(i);
    task_environment_.FastForwardBy(base::Seconds(31));
    tab_helper()->Print(/*is_user_initiated=*/false);
    EXPECT_EQ(printer_.printCount, expected_count);

    task_environment_.FastForwardBy(base::Seconds(1));
    tab_helper()->Print(/*is_user_initiated=*/false);
    ++expected_count;
    EXPECT_EQ(printer_.printCount, expected_count);
  }
}

// Tests that user-initiated print calls bypass active throttling without
// resetting the ungestured backoff interval.
TEST_F(PrintTabHelperTest, UserInitiatedPrintBypassesWithoutResettingThrottle) {
  // Advance until the next ungestured print requires an 8-second wait.
  tab_helper()->Print(/*is_user_initiated=*/false);
  for (base::TimeDelta interval : {base::Seconds(2), base::Seconds(2),
                                   base::Seconds(2), base::Seconds(4)}) {
    task_environment_.FastForwardBy(interval);
    tab_helper()->Print(/*is_user_initiated=*/false);
  }
  ASSERT_EQ(printer_.printCount, 5);

  tab_helper()->Print(/*is_user_initiated=*/false);
  EXPECT_EQ(printer_.printCount, 5);

  tab_helper()->Print(/*is_user_initiated=*/true);
  EXPECT_EQ(printer_.printCount, 6);
  tab_helper()->Print(/*is_user_initiated=*/true);
  EXPECT_EQ(printer_.printCount, 7);

  // Ungestured print remains subject to the full 8-second backoff.
  tab_helper()->Print(/*is_user_initiated=*/false);
  EXPECT_EQ(printer_.printCount, 7);
  task_environment_.FastForwardBy(base::Seconds(7));
  tab_helper()->Print(/*is_user_initiated=*/false);
  EXPECT_EQ(printer_.printCount, 7);

  task_environment_.FastForwardBy(base::Seconds(1));
  tab_helper()->Print(/*is_user_initiated=*/false);
  EXPECT_EQ(printer_.printCount, 8);
}

// Tests that a committed cross-document browser-initiated navigation resets
// both the active cooldown and the escalated backoff counter.
TEST_F(PrintTabHelperTest, ThrottleResetsOnBrowserInitiatedNavigation) {
  // Advance past the constant-interval phase so the next interval is 4 seconds.
  tab_helper()->Print(/*is_user_initiated=*/false);
  for (int i = 0; i < 3; ++i) {
    SCOPED_TRACE(i);
    task_environment_.FastForwardBy(base::Seconds(2));
    tab_helper()->Print(/*is_user_initiated=*/false);
  }
  ASSERT_EQ(printer_.printCount, 4);

  FinishNavigation(/*has_committed=*/true, /*is_same_document=*/false,
                   /*is_renderer_initiated=*/false, /*has_user_gesture=*/false);

  tab_helper()->Print(/*is_user_initiated=*/false);
  EXPECT_EQ(printer_.printCount, 5);

  // The backoff counter is also reset, so the subsequent wait is 2 seconds.
  task_environment_.FastForwardBy(base::Seconds(2));
  tab_helper()->Print(/*is_user_initiated=*/false);
  EXPECT_EQ(printer_.printCount, 6);
}

// Tests that a committed cross-document renderer-initiated navigation with a
// user gesture resets throttling.
TEST_F(PrintTabHelperTest, ThrottleResetsOnUserGestureRendererNavigation) {
  tab_helper()->Print(/*is_user_initiated=*/false);
  ASSERT_EQ(printer_.printCount, 1);

  tab_helper()->Print(/*is_user_initiated=*/false);
  EXPECT_EQ(printer_.printCount, 1);

  FinishNavigation(/*has_committed=*/true, /*is_same_document=*/false,
                   /*is_renderer_initiated=*/true, /*has_user_gesture=*/true);

  tab_helper()->Print(/*is_user_initiated=*/false);
  EXPECT_EQ(printer_.printCount, 2);
}

// Tests that uncommitted, same-document, and ungestured renderer-initiated
// navigations do not reset throttling.
TEST_F(PrintTabHelperTest, ThrottlePersistsAcrossIneligibleNavigations) {
  tab_helper()->Print(/*is_user_initiated=*/false);
  ASSERT_EQ(printer_.printCount, 1);

  // Uncommitted navigation.
  FinishNavigation(/*has_committed=*/false, /*is_same_document=*/false,
                   /*is_renderer_initiated=*/false, /*has_user_gesture=*/true);
  tab_helper()->Print(/*is_user_initiated=*/false);
  EXPECT_EQ(printer_.printCount, 1);

  // Same-document navigation.
  FinishNavigation(/*has_committed=*/true, /*is_same_document=*/true,
                   /*is_renderer_initiated=*/false, /*has_user_gesture=*/true);
  tab_helper()->Print(/*is_user_initiated=*/false);
  EXPECT_EQ(printer_.printCount, 1);

  // Ungestured renderer-initiated navigation (e.g. `location.reload()`).
  FinishNavigation(/*has_committed=*/true, /*is_same_document=*/false,
                   /*is_renderer_initiated=*/true, /*has_user_gesture=*/false);
  tab_helper()->Print(/*is_user_initiated=*/false);
  EXPECT_EQ(printer_.printCount, 1);

  task_environment_.FastForwardBy(base::Seconds(2));
  tab_helper()->Print(/*is_user_initiated=*/false);
  EXPECT_EQ(printer_.printCount, 2);
}
