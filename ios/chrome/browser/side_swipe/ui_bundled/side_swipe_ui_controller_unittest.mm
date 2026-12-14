// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/side_swipe/ui_bundled/side_swipe_ui_controller.h"

#import <memory>

#import "base/i18n/language_tag.h"
#import "base/i18n/rtl.h"
#import "base/i18n/test/scoped_icu_locale.h"
#import "base/ios/block_types.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/test/test_fullscreen_controller.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/fullscreen_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/side_swipe/ui_bundled/side_swipe_constants.h"
#import "ios/chrome/browser/side_swipe/ui_bundled/side_swipe_gesture_recognizer.h"
#import "ios/chrome/browser/side_swipe/ui_bundled/side_swipe_tab_delegate.h"
#import "ios/chrome/browser/side_swipe/ui_bundled/side_swipe_ui_controller+Testing.h"
#import "ios/chrome/browser/side_swipe/ui_bundled/side_swipe_ui_controller_delegate.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

// Gesture recognizer subclass that exposes writable state and touch geometry
// for testing.
@interface TestSideSwipeGestureRecognizer : SideSwipeGestureRecognizer
@property(nonatomic, assign) UIGestureRecognizerState testState;
@property(nonatomic, assign) CGPoint testStartPoint;
@property(nonatomic, assign) CGPoint testLocation;
@end

@implementation TestSideSwipeGestureRecognizer

- (UIGestureRecognizerState)state {
  return self.testState;
}

- (CGPoint)startPoint {
  return self.testStartPoint;
}

- (CGPoint)locationInView:(UIView*)view {
  return self.testLocation;
}

@end

// Fake `SideSwipeTabDelegate` that records snapshot requests and tab switches
// without running snapshot callbacks synchronously.
@interface FakeSideSwipeTabDelegate : NSObject <SideSwipeTabDelegate>
@property(nonatomic, assign) int tabCount;
@property(nonatomic, assign) int activeTabIndex;
@property(nonatomic, assign) int snapshotUpdateCalls;
@property(nonatomic, assign) int didCompleteCalls;
@property(nonatomic, copy) ProceduralBlock lastSnapshotCallback;
@property(nonatomic, readonly) NSMutableArray<NSNumber*>* willSwitchHistory;
@property(nonatomic, readonly) NSMutableArray<NSNumber*>* tabSwitchHistory;
@end

@implementation FakeSideSwipeTabDelegate

- (instancetype)init {
  self = [super init];
  if (self) {
    _willSwitchHistory = [[NSMutableArray alloc] init];
    _tabSwitchHistory = [[NSMutableArray alloc] init];
  }
  return self;
}

#pragma mark - SideSwipeTabDelegate

- (void)willTabSwitchWithSwipeToTabIndex:(int)newTabIndex {
  [self.willSwitchHistory addObject:@(newTabIndex)];
}

- (void)tabSwitchWithSwipeToTabIndex:(int)newTabIndex {
  self.activeTabIndex = newTabIndex;
  [self.tabSwitchHistory addObject:@(newTabIndex)];
}

- (void)didCompleteTabSwitchWithSwipe {
  self.didCompleteCalls += 1;
}

- (void)updateActiveTabSnapshot:(ProceduralBlock)callback {
  self.snapshotUpdateCalls += 1;
  self.lastSnapshotCallback = callback;
}

@end

class SideSwipeUIControllerTest : public PlatformTest {
 public:
  SideSwipeUIControllerTest() : view_([[UIView alloc] init]) {
    side_swipe_ui_controller_ = [[SideSwipeUIController alloc] init];
  }

  void TearDown() override {
    [side_swipe_ui_controller_ disconnect];
    PlatformTest::TearDown();
  }

  UIView* view_;
  SideSwipeUIController* side_swipe_ui_controller_;
};

// Fixture for iPad toolbar tab-swipe tests with fullscreen, delegate, and
// notification tracking.
class SideSwipeUIControllerIPadTabSwipeTest : public SideSwipeUIControllerTest {
 public:
  void SetUp() override {
    SideSwipeUIControllerTest::SetUp();
    profile_ = TestProfileIOS::Builder().Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());
    TestFullscreenController::CreateForBrowser(browser_.get());

    fullscreen_handler_ = OCMProtocolMock(@protocol(FullscreenCommands));
    int* disable_count = &fullscreen_handler_disable_count_;
    OCMStub([fullscreen_handler_ disableFullscreenAnimated:NO])
        .andDo(^(NSInvocation* invocation) {
          ++(*disable_count);
        });
    OCMStub([fullscreen_handler_ reenableFullscreen])
        .andDo(^(NSInvocation* invocation) {
          --(*disable_count);
        });

    controller_delegate_ =
        OCMProtocolMock(@protocol(SideSwipeUIControllerDelegate));
    tab_delegate_ = [[FakeSideSwipeTabDelegate alloc] init];

    side_swipe_ui_controller_.fullscreenController =
        TestFullscreenController::FromBrowser(browser_.get());
    side_swipe_ui_controller_.fullscreenHandler = fullscreen_handler_;
    side_swipe_ui_controller_.sideSwipeUIControllerDelegate =
        controller_delegate_;
    side_swipe_ui_controller_.tabsDelegate = tab_delegate_;

    notifications_ = [[NSMutableArray alloc] init];
    NSNotificationCenter* center = [NSNotificationCenter defaultCenter];
    NSMutableArray<NSString*>* notifications = notifications_;
    will_start_observer_ =
        [center addObserverForName:kSideSwipeWillStartNotification
                            object:nil
                             queue:nil
                        usingBlock:^(NSNotification* notification) {
                          [notifications addObject:notification.name];
                        }];
    did_stop_observer_ =
        [center addObserverForName:kSideSwipeDidStopNotification
                            object:nil
                             queue:nil
                        usingBlock:^(NSNotification* notification) {
                          [notifications addObject:notification.name];
                        }];

    gesture_ = [[TestSideSwipeGestureRecognizer alloc] init];
    gesture_.direction = UISwipeGestureRecognizerDirectionRight;
    gesture_.testStartPoint = CGPointMake(500, 100);
    gesture_.testLocation = CGPointMake(530, 100);
    [view_ addGestureRecognizer:gesture_];
  }

  void TearDown() override {
    NSNotificationCenter* center = [NSNotificationCenter defaultCenter];
    [center removeObserver:will_start_observer_];
    [center removeObserver:did_stop_observer_];
    // Disconnect before tearing down `browser_` and retained mocks so any
    // active `ScopedFullscreenDisabler` is destroyed first.
    SideSwipeUIControllerTest::TearDown();
  }

 protected:
  bool IsFullscreenDisabled() const {
    if (IsFullscreenRefactoringEnabled()) {
      return fullscreen_handler_disable_count_ > 0;
    }
    return !TestFullscreenController::FromBrowser(browser_.get())->IsEnabled();
  }

  web::WebTaskEnvironment task_environment_;
  base::i18n::ScopedDefaultIcuLocale scoped_locale_{
      base::i18n::GetKnownLanguageTag("en")};
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  int fullscreen_handler_disable_count_ = 0;
  id<FullscreenCommands> fullscreen_handler_;
  id<SideSwipeUIControllerDelegate> controller_delegate_;
  FakeSideSwipeTabDelegate* tab_delegate_;
  NSMutableArray<NSString*>* notifications_;
  id<NSObject> will_start_observer_;
  id<NSObject> did_stop_observer_;
  TestSideSwipeGestureRecognizer* gesture_;
};

// Tests if edge navigation is enabled on an RTL layout for a given direction.
TEST_F(SideSwipeUIControllerTest, TestNativeSwipeIsEnabledOnRtlEnv) {
  [side_swipe_ui_controller_ setLeadingEdgeNavigationEnabled:YES];
  [side_swipe_ui_controller_ setTrailingEdgeNavigationEnabled:NO];

  // Set the env lang to Arabic.
  base::i18n::ScopedDefaultIcuLocale scoped_locale(
      base::i18n::GetKnownLanguageTag("ar"));

  BOOL edgeNavigationIsEnabledOnLeftDirection =
      [side_swipe_ui_controller_ edgeNavigationIsEnabledForDirection:
                                     UISwipeGestureRecognizerDirectionLeft];

  // On an RTL layout, edge navigation is enabled on left direction since
  // leading edge navigation is enabled.
  EXPECT_TRUE(edgeNavigationIsEnabledOnLeftDirection);

  BOOL edgeNavigationIsEnabledOnRightDirection =
      [side_swipe_ui_controller_ edgeNavigationIsEnabledForDirection:
                                     UISwipeGestureRecognizerDirectionRight];

  // On an RTL layout, edge navigation is disabled on right direction since
  // trailing edge navigation is disabled.
  EXPECT_FALSE(edgeNavigationIsEnabledOnRightDirection);
}

// Tests if edge navigation is enabled on an LTR layout for a given direction.
TEST_F(SideSwipeUIControllerTest, TestNativeSwipeIsEnabledOnLtrEnv) {
  [side_swipe_ui_controller_ setLeadingEdgeNavigationEnabled:YES];
  [side_swipe_ui_controller_ setTrailingEdgeNavigationEnabled:NO];

  BOOL edgeNavigationIsEnabledOnLeftDirection =
      [side_swipe_ui_controller_ edgeNavigationIsEnabledForDirection:
                                     UISwipeGestureRecognizerDirectionLeft];

  // On an LTR layout, edge navigation is disabled on left direction since
  // trailing edge navigation is disabled.
  EXPECT_FALSE(edgeNavigationIsEnabledOnLeftDirection);

  BOOL edgeNavigationIsEnabledOnRightDirection =
      [side_swipe_ui_controller_ edgeNavigationIsEnabledForDirection:
                                     UISwipeGestureRecognizerDirectionRight];

  // On an LTR layout, edge navigation is enabled on right direction since
  // leading edge navigation is enabled.
  EXPECT_TRUE(edgeNavigationIsEnabledOnRightDirection);
}

// Tests that gesture recognizers are removed from the original view that
// requested these when the UIViewController is disconnected.
TEST_F(SideSwipeUIControllerTest, TestGestureRecognizerRemovedOnDisconnect) {
  [side_swipe_ui_controller_ addHorizontalGesturesToView:view_];
  EXPECT_EQ(2U, view_.gestureRecognizers.count);

  [side_swipe_ui_controller_ disconnect];
  EXPECT_EQ(0U, view_.gestureRecognizers.count);
}

// Tests that tab swipe pan gestures route to the card swipe handler in compact
// size classes and to the iPad tab strip swipe handler in Regular x Regular
// size classes, even after a previous compact swipe has occurred.
TEST_F(SideSwipeUIControllerTest, TestTabSwipeRoutingBySizeClass) {
  UIWindow* window = [[UIWindow alloc] init];
  [window addSubview:view_];

  id controller_mock = OCMPartialMock(side_swipe_ui_controller_);
  __block int iphone_swipe_calls = 0;
  __block int ipad_swipe_calls = 0;
  OCMStub([controller_mock handleiPhoneTabSwipe:[OCMArg any]])
      .andDo(^(NSInvocation* invocation) {
        ++iphone_swipe_calls;
      });
  OCMStub([controller_mock handleiPadTabSwipe:[OCMArg any]])
      .andDo(^(NSInvocation* invocation) {
        ++ipad_swipe_calls;
      });

  TestSideSwipeGestureRecognizer* gesture =
      [[TestSideSwipeGestureRecognizer alloc] init];
  [view_ addGestureRecognizer:gesture];

  // Compact width: routes to handleiPhoneTabSwipe:.
  view_.traitOverrides.horizontalSizeClass = UIUserInterfaceSizeClassCompact;
  view_.traitOverrides.verticalSizeClass = UIUserInterfaceSizeClassRegular;
  [view_ updateTraitsIfNeeded];

  gesture.testState = UIGestureRecognizerStateBegan;
  [side_swipe_ui_controller_ handlePan:gesture];
  gesture.testState = UIGestureRecognizerStateEnded;
  [side_swipe_ui_controller_ handlePan:gesture];
  EXPECT_EQ(2, iphone_swipe_calls);
  EXPECT_EQ(0, ipad_swipe_calls);

  // Regular x Regular: routes to handleiPadTabSwipe:.
  view_.traitOverrides.horizontalSizeClass = UIUserInterfaceSizeClassRegular;
  view_.traitOverrides.verticalSizeClass = UIUserInterfaceSizeClassRegular;
  [view_ updateTraitsIfNeeded];

  gesture.testState = UIGestureRecognizerStateBegan;
  [side_swipe_ui_controller_ handlePan:gesture];
  gesture.testState = UIGestureRecognizerStateEnded;
  [side_swipe_ui_controller_ handlePan:gesture];
  EXPECT_EQ(2, iphone_swipe_calls);
  EXPECT_EQ(2, ipad_swipe_calls);
}

// Tests that a tab swipe gesture latches its handler on Began and continues
// routing subsequent events to the same handler if size classes change
// mid-gesture.
TEST_F(SideSwipeUIControllerTest,
       TestTabSwipeLatchesHandlerAcrossMidGestureSizeClassChange) {
  UIWindow* window = [[UIWindow alloc] init];
  [window addSubview:view_];

  id controller_mock = OCMPartialMock(side_swipe_ui_controller_);
  __block int iphone_swipe_calls = 0;
  __block int ipad_swipe_calls = 0;
  OCMStub([controller_mock handleiPhoneTabSwipe:[OCMArg any]])
      .andDo(^(NSInvocation* invocation) {
        ++iphone_swipe_calls;
      });
  OCMStub([controller_mock handleiPadTabSwipe:[OCMArg any]])
      .andDo(^(NSInvocation* invocation) {
        ++ipad_swipe_calls;
      });

  TestSideSwipeGestureRecognizer* gesture =
      [[TestSideSwipeGestureRecognizer alloc] init];
  [view_ addGestureRecognizer:gesture];

  // Start in Compact width, then transition to Regular x Regular mid-gesture.
  view_.traitOverrides.horizontalSizeClass = UIUserInterfaceSizeClassCompact;
  view_.traitOverrides.verticalSizeClass = UIUserInterfaceSizeClassRegular;
  [view_ updateTraitsIfNeeded];

  gesture.testState = UIGestureRecognizerStateBegan;
  [side_swipe_ui_controller_ handlePan:gesture];

  view_.traitOverrides.horizontalSizeClass = UIUserInterfaceSizeClassRegular;
  [view_ updateTraitsIfNeeded];

  gesture.testState = UIGestureRecognizerStateChanged;
  [side_swipe_ui_controller_ handlePan:gesture];
  gesture.testState = UIGestureRecognizerStateEnded;
  [side_swipe_ui_controller_ handlePan:gesture];
  EXPECT_EQ(3, iphone_swipe_calls);
  EXPECT_EQ(0, ipad_swipe_calls);

  // Start in Regular x Regular, then transition to Compact width mid-gesture.
  gesture.testState = UIGestureRecognizerStateBegan;
  [side_swipe_ui_controller_ handlePan:gesture];

  view_.traitOverrides.horizontalSizeClass = UIUserInterfaceSizeClassCompact;
  [view_ updateTraitsIfNeeded];

  gesture.testState = UIGestureRecognizerStateChanged;
  [side_swipe_ui_controller_ handlePan:gesture];
  gesture.testState = UIGestureRecognizerStateEnded;
  [side_swipe_ui_controller_ handlePan:gesture];
  EXPECT_EQ(3, iphone_swipe_calls);
  EXPECT_EQ(3, ipad_swipe_calls);
}

// Tests that iPad toolbar tab swiping latches the starting tab index and posts
// `kSideSwipeWillStartNotification` synchronously on Began, so early Changed
// events do not switch to a stale index while snapshotting runs.
TEST_F(SideSwipeUIControllerIPadTabSwipeTest,
       TestIPadTabSwipeLatchesStartingIndexSynchronously) {
  tab_delegate_.tabCount = 2;
  tab_delegate_.activeTabIndex = 1;
  EXPECT_FALSE(IsFullscreenDisabled());

  // Began: requests snapshot without waiting on a callback, disables
  // fullscreen, and posts WillStart synchronously.
  gesture_.testState = UIGestureRecognizerStateBegan;
  [side_swipe_ui_controller_ handleiPadTabSwipe:gesture_];
  EXPECT_TRUE(IsFullscreenDisabled());
  EXPECT_EQ(1, tab_delegate_.snapshotUpdateCalls);
  EXPECT_FALSE(tab_delegate_.lastSnapshotCallback);
  ASSERT_EQ(1U, notifications_.count);
  EXPECT_NSEQ(kSideSwipeWillStartNotification, notifications_[0]);

  // Changed under `kIpadTabSwipeDistance` (100pt): stays on tab 1 rather than
  // jumping to tab 0.
  gesture_.testState = UIGestureRecognizerStateChanged;
  gesture_.testLocation = CGPointMake(540, 100);
  [side_swipe_ui_controller_ handleiPadTabSwipe:gesture_];
  EXPECT_EQ(1, tab_delegate_.activeTabIndex);
  EXPECT_EQ(0U, tab_delegate_.tabSwitchHistory.count);

  // Changed past `kIpadTabSwipeDistance` (100pt): switches from tab 1 to tab 0.
  gesture_.testLocation = CGPointMake(620, 100);
  [side_swipe_ui_controller_ handleiPadTabSwipe:gesture_];
  EXPECT_EQ(0, tab_delegate_.activeTabIndex);
  EXPECT_NSEQ((@[ @0 ]), tab_delegate_.willSwitchHistory);
  EXPECT_NSEQ((@[ @0 ]), tab_delegate_.tabSwitchHistory);

  // Changed past `count * kIpadTabSwipeDistance` (200pt): stays on tab 0.
  gesture_.testLocation = CGPointMake(750, 100);
  [side_swipe_ui_controller_ handleiPadTabSwipe:gesture_];
  EXPECT_EQ(0, tab_delegate_.activeTabIndex);
  EXPECT_EQ(1U, tab_delegate_.tabSwitchHistory.count);

  // Ended: completes switch, redisplays tab view, re-enables fullscreen, and
  // posts DidStop.
  OCMExpect([controller_delegate_ sideSwipeRedisplayTabView]);
  gesture_.testState = UIGestureRecognizerStateEnded;
  [side_swipe_ui_controller_ handleiPadTabSwipe:gesture_];
  EXPECT_FALSE(IsFullscreenDisabled());
  EXPECT_EQ(1, tab_delegate_.didCompleteCalls);
  EXPECT_OCMOCK_VERIFY(static_cast<id>(controller_delegate_));
  ASSERT_EQ(2U, notifications_.count);
  EXPECT_NSEQ(kSideSwipeDidStopNotification, notifications_[1]);
}

// Tests that a subsequent iPad tab swipe updates the starting tab index
// synchronously instead of reusing the starting index from an earlier swipe.
TEST_F(SideSwipeUIControllerIPadTabSwipeTest,
       TestIPadTabSwipeUpdatesStartingIndexOnSubsequentSwipe) {
  tab_delegate_.tabCount = 3;
  tab_delegate_.activeTabIndex = 0;

  // First swipe starts on tab 0 and ends immediately.
  gesture_.testState = UIGestureRecognizerStateBegan;
  [side_swipe_ui_controller_ handleiPadTabSwipe:gesture_];
  gesture_.testState = UIGestureRecognizerStateEnded;
  [side_swipe_ui_controller_ handleiPadTabSwipe:gesture_];

  // Switch externally to tab 2, then start a second swipe.
  tab_delegate_.activeTabIndex = 2;
  gesture_.testState = UIGestureRecognizerStateBegan;
  gesture_.testLocation = CGPointMake(530, 100);
  [side_swipe_ui_controller_ handleiPadTabSwipe:gesture_];

  // Changed under 100pt must stay on tab 2, not revert to tab 0.
  gesture_.testState = UIGestureRecognizerStateChanged;
  gesture_.testLocation = CGPointMake(540, 100);
  [side_swipe_ui_controller_ handleiPadTabSwipe:gesture_];
  EXPECT_EQ(2, tab_delegate_.activeTabIndex);

  // Changed past 100pt advances from tab 2 to tab 0 (wrapping mod 3).
  gesture_.testLocation = CGPointMake(620, 100);
  [side_swipe_ui_controller_ handleiPadTabSwipe:gesture_];
  EXPECT_EQ(0, tab_delegate_.activeTabIndex);

  gesture_.testState = UIGestureRecognizerStateEnded;
  [side_swipe_ui_controller_ handleiPadTabSwipe:gesture_];
  EXPECT_EQ(2, tab_delegate_.didCompleteCalls);
}

// Tests that swiping left in LTR decrements the active tab index relative to
// the synchronously latched starting index.
TEST_F(SideSwipeUIControllerIPadTabSwipeTest,
       TestIPadTabSwipeLeftDecrementsActiveTabIndex) {
  tab_delegate_.tabCount = 3;
  tab_delegate_.activeTabIndex = 2;

  gesture_.direction = UISwipeGestureRecognizerDirectionLeft;
  gesture_.testLocation = CGPointMake(470, 100);

  gesture_.testState = UIGestureRecognizerStateBegan;
  [side_swipe_ui_controller_ handleiPadTabSwipe:gesture_];

  gesture_.testState = UIGestureRecognizerStateChanged;
  gesture_.testLocation = CGPointMake(380, 100);
  [side_swipe_ui_controller_ handleiPadTabSwipe:gesture_];
  EXPECT_EQ(1, tab_delegate_.activeTabIndex);

  gesture_.testState = UIGestureRecognizerStateEnded;
  [side_swipe_ui_controller_ handleiPadTabSwipe:gesture_];
  EXPECT_EQ(1, tab_delegate_.didCompleteCalls);
}

// Tests that ending or cancelling a swipe cleans up fullscreen and posts
// DidStop without redisplaying a missing tab view when all tabs close
// mid-swipe.
TEST_F(SideSwipeUIControllerIPadTabSwipeTest,
       TestIPadTabSwipeCleansUpWhenTabsCloseMidSwipe) {
  tab_delegate_.tabCount = 2;
  tab_delegate_.activeTabIndex = 1;

  gesture_.testState = UIGestureRecognizerStateBegan;
  [side_swipe_ui_controller_ handleiPadTabSwipe:gesture_];
  EXPECT_TRUE(IsFullscreenDisabled());
  ASSERT_EQ(1U, notifications_.count);
  EXPECT_NSEQ(kSideSwipeWillStartNotification, notifications_[0]);

  OCMReject([controller_delegate_ sideSwipeRedisplayTabView]);
  tab_delegate_.tabCount = 0;
  tab_delegate_.activeTabIndex = -1;
  gesture_.testState = UIGestureRecognizerStateCancelled;
  [side_swipe_ui_controller_ handleiPadTabSwipe:gesture_];
  EXPECT_FALSE(IsFullscreenDisabled());
  EXPECT_EQ(1, tab_delegate_.didCompleteCalls);
  EXPECT_OCMOCK_VERIFY(static_cast<id>(controller_delegate_));
  ASSERT_EQ(2U, notifications_.count);
  EXPECT_NSEQ(kSideSwipeDidStopNotification, notifications_[1]);
}

// Tests that disconnecting mid-swipe re-enables fullscreen, posts DidStop, and
// ignores any late Ended gesture event.
TEST_F(SideSwipeUIControllerIPadTabSwipeTest,
       TestIPadTabSwipeDisconnectMidSwipePostsDidStopAndIgnoresLateEnd) {
  tab_delegate_.tabCount = 2;
  tab_delegate_.activeTabIndex = 1;

  gesture_.testState = UIGestureRecognizerStateBegan;
  [side_swipe_ui_controller_ handleiPadTabSwipe:gesture_];
  EXPECT_TRUE(IsFullscreenDisabled());
  ASSERT_EQ(1U, notifications_.count);
  EXPECT_NSEQ(kSideSwipeWillStartNotification, notifications_[0]);

  OCMReject([controller_delegate_ sideSwipeRedisplayTabView]);
  [side_swipe_ui_controller_ disconnect];
  EXPECT_FALSE(IsFullscreenDisabled());
  ASSERT_EQ(2U, notifications_.count);
  EXPECT_NSEQ(kSideSwipeDidStopNotification, notifications_[1]);

  gesture_.testState = UIGestureRecognizerStateEnded;
  [side_swipe_ui_controller_ handleiPadTabSwipe:gesture_];
  EXPECT_EQ(0, tab_delegate_.didCompleteCalls);
  EXPECT_EQ(2U, notifications_.count);
  EXPECT_OCMOCK_VERIFY(static_cast<id>(controller_delegate_));
}

// Tests that an invalid active tab index on Began is ignored without disabling
// fullscreen or posting start/stop notifications.
TEST_F(SideSwipeUIControllerIPadTabSwipeTest,
       TestIPadTabSwipeIgnoresInvalidActiveTabIndex) {
  tab_delegate_.tabCount = 2;
  tab_delegate_.activeTabIndex = -1;

  gesture_.testState = UIGestureRecognizerStateBegan;
  [side_swipe_ui_controller_ handleiPadTabSwipe:gesture_];
  EXPECT_FALSE(IsFullscreenDisabled());
  EXPECT_EQ(0, tab_delegate_.snapshotUpdateCalls);
  EXPECT_EQ(0U, notifications_.count);

  gesture_.testState = UIGestureRecognizerStateChanged;
  gesture_.testLocation = CGPointMake(620, 100);
  [side_swipe_ui_controller_ handleiPadTabSwipe:gesture_];
  EXPECT_EQ(0U, tab_delegate_.tabSwitchHistory.count);

  gesture_.testState = UIGestureRecognizerStateEnded;
  [side_swipe_ui_controller_ handleiPadTabSwipe:gesture_];
  EXPECT_EQ(0, tab_delegate_.didCompleteCalls);
  EXPECT_EQ(0U, notifications_.count);
}
