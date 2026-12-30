// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/fullscreen/coordinator/fullscreen_mediator.h"

#import "base/memory/raw_ptr.h"
#import "base/memory/ref_counted.h"
#import "base/memory/scoped_refptr.h"
#import "base/test/ios/wait_util.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent_observer_bridge.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_constants.h"
#import "ios/chrome/browser/fullscreen/public/fullscreen_metrics.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/scoped_fullscreen_disabler.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/browser_layout_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/scene_layout_state.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/web/model/web_view_proxy/web_view_proxy_tab_helper.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/testing/scoped_block_swizzler.h"
#import "ios/web/public/navigation/navigation_context.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/ui/crw_web_view_proxy.h"
#import "ios/web/public/ui/crw_web_view_scroll_view_proxy.h"
#import "ios/web/public/web_state_observer_bridge.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/page_transition_types.h"

namespace {

// Software keyboard height used by keyboard inset tests.
constexpr CGFloat kKeyboardHeight = 300.0;

}  // namespace

// Test pan gesture recognizer subclass that stores translation without
// requiring an active touch sequence.
@interface FullscreenTestPanGestureRecognizer : UIPanGestureRecognizer
@end

@implementation FullscreenTestPanGestureRecognizer {
  CGPoint _translationOverride;
}
- (CGPoint)translationInView:(UIView*)view {
  return _translationOverride;
}
- (void)setTranslation:(CGPoint)translation inView:(UIView*)view {
  _translationOverride = translation;
}
@end

// Test scroll view subclass allowing gesture state properties to be configured.
@interface FullscreenTestScrollView : UIScrollView
@property(nonatomic, assign) BOOL isDraggingOverride;
@property(nonatomic, assign) BOOL isTrackingOverride;
@property(nonatomic, assign) BOOL isDeceleratingOverride;
@property(nonatomic, assign, getter=isZooming) BOOL zooming;
@property(nonatomic, assign, getter=isZoomBouncing) BOOL zoomBouncing;
@end

@implementation FullscreenTestScrollView {
  FullscreenTestPanGestureRecognizer* _testPanGestureRecognizer;
}
@synthesize zooming = _zooming;
@synthesize zoomBouncing = _zoomBouncing;
- (instancetype)initWithFrame:(CGRect)frame {
  if ((self = [super initWithFrame:frame])) {
    _testPanGestureRecognizer =
        [[FullscreenTestPanGestureRecognizer alloc] init];
  }
  return self;
}
- (UIPanGestureRecognizer*)panGestureRecognizer {
  return _testPanGestureRecognizer;
}
- (BOOL)isDragging {
  return _isDraggingOverride;
}
- (BOOL)isTracking {
  return _isTrackingOverride;
}
- (BOOL)isDecelerating {
  return _isDeceleratingOverride;
}
@end

namespace {

// Observer to track calls to WillUpdateObscuredInsetRange.
class FullscreenMediatorTestObserver : public FullscreenBrowserAgentObserver {
 public:
  void WillUpdateState(FullscreenBrowserAgent* agent) override {
    if (top_obscured_inset_ > 0) {
      agent->AddObscuredInset(UIRectEdgeTop, top_obscured_inset_);
    }
    if (max_bottom_inset_ > 0) {
      agent->AddObscuredInset(UIRectEdgeBottom,
                              max_bottom_inset_ * agent->bottom_progress());
    }
  }

  void WillUpdateObscuredInsetRange(FullscreenBrowserAgent* agent) override {
    agent->AddObscuredInsetRange(UIRectEdgeTop, min_top_inset_, 50);
    if (max_bottom_inset_ > 0 || min_bottom_inset_ > 0) {
      agent->AddObscuredInsetRange(UIRectEdgeBottom, min_bottom_inset_,
                                   max_bottom_inset_);
    }
    will_update_obscured_inset_range_count_++;
  }

  void set_top_obscured_inset(CGFloat inset) { top_obscured_inset_ = inset; }

  void set_min_top_inset(CGFloat min_top_inset) {
    min_top_inset_ = min_top_inset;
  }

  void set_min_bottom_inset(CGFloat min_bottom_inset) {
    min_bottom_inset_ = min_bottom_inset;
  }

  void set_max_bottom_inset(CGFloat max_bottom_inset) {
    max_bottom_inset_ = max_bottom_inset;
  }
  int will_update_obscured_inset_range_count() const {
    return will_update_obscured_inset_range_count_;
  }

 private:
  CGFloat min_top_inset_ = 0;
  CGFloat min_bottom_inset_ = 0;
  CGFloat max_bottom_inset_ = 0;
  int will_update_obscured_inset_range_count_ = 0;
  CGFloat top_obscured_inset_ = 0;
};

}  // namespace

@interface FullscreenMediator (Testing)
- (BOOL)isVoiceOverRunning;
@end

// Test fixture for testing FullscreenMediator class.
class FullscreenMediatorTest : public PlatformTest {
 protected:
  FullscreenMediatorTest() {
    scene_state_ = [[SceneState alloc] init];

    profile_ = TestProfileIOS::Builder().Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get(), scene_state_);
    FullscreenBrowserAgent::CreateForBrowser(browser_.get());
    agent_ = FullscreenBrowserAgent::FromBrowser(browser_.get());
    agent_->AddObserver(&observer_);
    agent_->InvalidateInsetRange();
    mediator_ = [[FullscreenMediator alloc]
        initWithBrowserAgent:agent_
                webStateList:browser_->GetWebStateList()
          browserLayoutState:browser_->GetBrowserLayoutState()];
  }

  void TearDown() override {
    agent_->RemoveObserver(&observer_);
    [mediator_ disconnect];
  }

  struct ScrollViewSetup {
    FullscreenTestScrollView* scroll_view;
    CRWWebViewScrollViewProxy* scroll_view_proxy;
  };

  class ObscuredInsetsCapture : public base::RefCounted<ObscuredInsetsCapture> {
   public:
    UIEdgeInsets applied_insets = UIEdgeInsetsZero;
    int call_count = 0;

   private:
    friend class base::RefCounted<ObscuredInsetsCapture>;
    ~ObscuredInsetsCapture() = default;
  };

  // Stubs `-setObscuredInsets:` on `web_state`'s mock proxy to record each
  // applied inset and call count in a block-owned capture object.
  scoped_refptr<ObscuredInsetsCapture> CaptureObscuredInsets(
      web::WebState* web_state) {
    auto capture = base::MakeRefCounted<ObscuredInsetsCapture>();
    id<CRWWebViewProxy> web_view_proxy_mock =
        WebViewProxyTabHelper::FromWebState(web_state)->GetWebViewProxy();
    OCMStub([web_view_proxy_mock setObscuredInsets:UIEdgeInsetsZero])
        .ignoringNonObjectArgs()
        .andDo(^(NSInvocation* invocation) {
          [invocation getArgument:&capture->applied_insets atIndex:2];
          capture->call_count++;
        });
    return capture;
  }

  // Sets up an active WebState with a scroll view proxy and returns the
  // test UIScrollView and CRWWebViewScrollViewProxy.
  ScrollViewSetup SetUpActiveWebStateWithScrollView() {
    auto web_state = std::make_unique<web::FakeWebState>();
    WebViewProxyTabHelper::CreateForWebState(web_state.get());

    FullscreenTestScrollView* scroll_view = [[FullscreenTestScrollView alloc]
        initWithFrame:CGRectMake(0, 0, 320, 480)];
    scroll_view.contentSize = CGSizeMake(320, 2000);
    scroll_view.contentOffset = CGPointMake(0, 100);
    scroll_view.isDraggingOverride = YES;

    CRWWebViewScrollViewProxy* scroll_view_proxy =
        [[CRWWebViewScrollViewProxy alloc] init];
    [scroll_view_proxy setScrollView:scroll_view];

    id web_view_proxy_mock = OCMProtocolMock(@protocol(CRWWebViewProxy));
    OCMStub([web_view_proxy_mock scrollViewProxy]).andReturn(scroll_view_proxy);

    WebViewProxyTabHelper::FromWebState(web_state.get())
        ->SetOverridingWebViewProxy(web_view_proxy_mock);

    browser_->GetWebStateList()->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::Automatic().Activate());

    return {scroll_view, scroll_view_proxy};
  }

  // Collapses the toolbars without animation and asserts the collapsed state.
  void CollapseToolbars() {
    [mediator_ enterFullscreenWithTrigger:FullscreenModeTransitionTrigger::
                                              kUserControlled
                                 animated:NO];
    ASSERT_EQ(FullscreenState::kUICollapsed, agent_->State());
  }

  // Simulates `webState:didFinishNavigation:` on the active WebState.
  void FinishNavigation(bool is_same_document, ui::PageTransition transition) {
    web::WebState* web_state = browser_->GetWebStateList()->GetActiveWebState();
    id<CRWWebStateObserver> web_state_observer =
        static_cast<id<CRWWebStateObserver>>(mediator_);
    web::FakeNavigationContext context;
    context.SetIsSameDocument(is_same_document);
    context.SetPageTransition(transition);
    [web_state_observer webState:web_state didFinishNavigation:&context];
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};

  SceneState* scene_state_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  raw_ptr<FullscreenBrowserAgent> agent_;
  FullscreenMediatorTestObserver observer_;
  FullscreenMediator* mediator_;
};

// Tests that the mediator can be disconnected.
TEST_F(FullscreenMediatorTest, Disconnect) {
  [mediator_ disconnect];
}

// Tests that the mediator starts observing the scroll view proxy when the
// active web state changes.
TEST_F(FullscreenMediatorTest, ObservesScrollViewProxy) {
  auto web_state = std::make_unique<web::FakeWebState>();
  WebViewProxyTabHelper::CreateForWebState(web_state.get());

  id scroll_view_proxy_mock = OCMClassMock([CRWWebViewScrollViewProxy class]);
  id web_view_proxy_mock = OCMProtocolMock(@protocol(CRWWebViewProxy));
  OCMStub([web_view_proxy_mock scrollViewProxy])
      .andReturn(scroll_view_proxy_mock);

  WebViewProxyTabHelper::FromWebState(web_state.get())
      ->SetOverridingWebViewProxy(web_view_proxy_mock);

  OCMExpect([scroll_view_proxy_mock
      addObserver:static_cast<id<CRWWebViewScrollViewProxyObserver>>(
                      mediator_)]);

  browser_->GetWebStateList()->InsertWebState(
      std::move(web_state),
      WebStateList::InsertionParams::Automatic().Activate());

  EXPECT_OCMOCK_VERIFY(scroll_view_proxy_mock);
  [mediator_ disconnect];
}

// Tests that webStateWasShown invalidates the inset range only once on startup.
TEST_F(FullscreenMediatorTest, WebStateWasShownInvalidatesInsetsOnce) {
  auto web_state = std::make_unique<web::FakeWebState>();
  WebViewProxyTabHelper::CreateForWebState(web_state.get());
  web::FakeWebState* web_state_ptr = web_state.get();

  browser_->GetWebStateList()->InsertWebState(
      std::move(web_state),
      WebStateList::InsertionParams::Automatic().Activate());

  int initial_count = observer_.will_update_obscured_inset_range_count();

  // First WebState shown should invalidate.
  id<CRWWebStateObserver> web_state_observer =
      static_cast<id<CRWWebStateObserver>>(mediator_);
  [web_state_observer webStateWasShown:web_state_ptr];
  EXPECT_EQ(observer_.will_update_obscured_inset_range_count(),
            initial_count + 1);

  // Subsequent calls should NOT invalidate.
  [web_state_observer webStateWasShown:web_state_ptr];
  EXPECT_EQ(observer_.will_update_obscured_inset_range_count(),
            initial_count + 1);
}

// Tests that scrolling down past the threshold triggers EnterFullscreen.
TEST_F(FullscreenMediatorTest, EnterFullscreenWhenThresholdHit) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kFullscreenEasedTransitions);

  auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();

  id<CRWWebViewScrollViewProxyObserver> observer =
      static_cast<id<CRWWebViewScrollViewProxyObserver>>(mediator_);
  [observer webViewScrollViewWillBeginDragging:scroll_view_proxy];

  // Scroll down past threshold (kEnterFullscreenProgressThreshold).
  scroll_view.contentOffset = CGPointMake(
      0, scroll_view.contentOffset.y + kEasedTransitionScrollDistance * 0.5);
  [observer webViewScrollViewDidScroll:scroll_view_proxy];

  EXPECT_TRUE(agent_->is_animating());
  EXPECT_EQ(agent_->top_progress(), 0.0);
}

// Tests that scrolling below the threshold updates progress without triggering
// an animated fullscreen transition.
TEST_F(FullscreenMediatorTest, IncrementalScrollBelowThreshold) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kFullscreenEasedTransitions);

  auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();

  id<CRWWebViewScrollViewProxyObserver> observer =
      static_cast<id<CRWWebViewScrollViewProxyObserver>>(mediator_);
  [observer webViewScrollViewWillBeginDragging:scroll_view_proxy];

  // Scroll down 10pt, which is below the threshold.
  constexpr CGFloat kScrollDistance = 10.0;
  scroll_view.contentOffset =
      CGPointMake(0, scroll_view.contentOffset.y + kScrollDistance);
  [observer webViewScrollViewDidScroll:scroll_view_proxy];

  EXPECT_FALSE(agent_->is_animating());
  EXPECT_EQ(agent_->top_progress(),
            1.0 - (kScrollDistance / kEasedTransitionScrollDistance));
}

// Tests that scrolling up past the threshold triggers ExitFullscreen.
TEST_F(FullscreenMediatorTest, ExitFullscreenWhenThresholdHit) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kFullscreenEasedTransitions);

  auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();

  // Transition to collapsed first.
  [mediator_
      enterFullscreenWithTrigger:FullscreenModeTransitionTrigger::kForcedByCode
                        animated:NO];
  EXPECT_EQ(agent_->top_progress(), 0.0);
  EXPECT_EQ(agent_->settled_state(), FullscreenState::kUICollapsed);

  id<CRWWebViewScrollViewProxyObserver> observer =
      static_cast<id<CRWWebViewScrollViewProxyObserver>>(mediator_);
  scroll_view.contentOffset = CGPointMake(0, 300);
  [observer webViewScrollViewWillBeginDragging:scroll_view_proxy];

  // Scroll up past threshold (kExitFullscreenProgressThreshold).
  scroll_view.contentOffset = CGPointMake(
      0, scroll_view.contentOffset.y - kEasedTransitionScrollDistance * 0.5);
  [observer webViewScrollViewDidScroll:scroll_view_proxy];

  EXPECT_TRUE(agent_->is_animating());
  EXPECT_EQ(agent_->top_progress(), 1.0);
}

// Tests that scrolling to the bottom records the scroll to bottom time metric.
TEST_F(FullscreenMediatorTest, ScrollToTheBottomTime) {
  base::HistogramTester histogram_tester;
  auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();
  id<CRWWebViewScrollViewProxyObserver> observer =
      static_cast<id<CRWWebViewScrollViewProxyObserver>>(mediator_);

  // Start dragging.
  [observer webViewScrollViewWillBeginDragging:scroll_view_proxy];

  // Advance time by 3 seconds.
  task_environment_.FastForwardBy(base::Seconds(3));

  // Scroll to bottom (content height 2000 - scroll view height 480 = 1520).
  scroll_view.contentOffset = CGPointMake(0, 1520);
  [observer webViewScrollViewDidScroll:scroll_view_proxy];

  // End dragging without decelerating.
  [observer webViewScrollViewDidEndDragging:scroll_view_proxy
                             willDecelerate:NO];

  histogram_tester.ExpectTotalCount(kFullscreenScrollToTheBottomTime, 1);
  histogram_tester.ExpectTimeBucketCount(kFullscreenScrollToTheBottomTime,
                                         base::Seconds(3), 1);

  // Subsequent drags at the bottom should not record duplicate metrics.
  [observer webViewScrollViewWillBeginDragging:scroll_view_proxy];
  task_environment_.FastForwardBy(base::Seconds(2));
  [observer webViewScrollViewDidEndDragging:scroll_view_proxy
                             willDecelerate:NO];
  histogram_tester.ExpectTotalCount(kFullscreenScrollToTheBottomTime, 1);
}

// Tests that scroll to bottom time metric is recorded after deceleration ends.
TEST_F(FullscreenMediatorTest, ScrollToTheBottomTimeDecelerating) {
  base::HistogramTester histogram_tester;
  auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();
  id<CRWWebViewScrollViewProxyObserver> observer =
      static_cast<id<CRWWebViewScrollViewProxyObserver>>(mediator_);

  [observer webViewScrollViewWillBeginDragging:scroll_view_proxy];
  task_environment_.FastForwardBy(base::Seconds(2));

  scroll_view.contentOffset = CGPointMake(0, 1520);
  [observer webViewScrollViewDidScroll:scroll_view_proxy];

  // End dragging with deceleration pending.
  [observer webViewScrollViewDidEndDragging:scroll_view_proxy
                             willDecelerate:YES];
  histogram_tester.ExpectTotalCount(kFullscreenScrollToTheBottomTime, 0);

  task_environment_.FastForwardBy(base::Seconds(1));
  [observer webViewScrollViewDidEndDecelerating:scroll_view_proxy];

  histogram_tester.ExpectTotalCount(kFullscreenScrollToTheBottomTime, 1);
  histogram_tester.ExpectTimeBucketCount(kFullscreenScrollToTheBottomTime,
                                         base::Seconds(3), 1);
}

// Tests that navigation resets the scroll to bottom time recording state.
TEST_F(FullscreenMediatorTest, ScrollToTheBottomTimeResetsOnNavigation) {
  base::HistogramTester histogram_tester;
  auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();
  id<CRWWebViewScrollViewProxyObserver> observer =
      static_cast<id<CRWWebViewScrollViewProxyObserver>>(mediator_);

  [observer webViewScrollViewWillBeginDragging:scroll_view_proxy];
  task_environment_.FastForwardBy(base::Seconds(3));
  scroll_view.contentOffset = CGPointMake(0, 1520);
  [observer webViewScrollViewDidEndDragging:scroll_view_proxy
                             willDecelerate:NO];
  histogram_tester.ExpectTotalCount(kFullscreenScrollToTheBottomTime, 1);

  // Same-document navigation should not reset recording state.
  id<CRWWebStateObserver> web_state_observer =
      static_cast<id<CRWWebStateObserver>>(mediator_);
  web::FakeNavigationContext same_doc_context;
  same_doc_context.SetIsSameDocument(true);
  [web_state_observer webState:browser_->GetWebStateList()->GetActiveWebState()
           didFinishNavigation:&same_doc_context];

  [observer webViewScrollViewWillBeginDragging:scroll_view_proxy];
  task_environment_.FastForwardBy(base::Seconds(2));
  [observer webViewScrollViewDidEndDragging:scroll_view_proxy
                             willDecelerate:NO];
  histogram_tester.ExpectTotalCount(kFullscreenScrollToTheBottomTime, 1);

  // New page navigation should reset recording state.
  web::FakeNavigationContext new_page_context;
  new_page_context.SetIsSameDocument(false);
  [web_state_observer webState:browser_->GetWebStateList()->GetActiveWebState()
           didFinishNavigation:&new_page_context];

  scroll_view.contentOffset = CGPointMake(0, 100);
  [observer webViewScrollViewWillBeginDragging:scroll_view_proxy];
  task_environment_.FastForwardBy(base::Seconds(5));
  scroll_view.contentOffset = CGPointMake(0, 1520);
  [observer webViewScrollViewDidEndDragging:scroll_view_proxy
                             willDecelerate:NO];

  histogram_tester.ExpectTotalCount(kFullscreenScrollToTheBottomTime, 2);
  histogram_tester.ExpectTimeBucketCount(kFullscreenScrollToTheBottomTime,
                                         base::Seconds(5), 1);
}

// Tests that scroll to bottom time metric is not recorded if content cannot
// collapse toolbar.
TEST_F(FullscreenMediatorTest,
       ScrollToTheBottomTimeNotRecordedIfCannotCollapse) {
  base::HistogramTester histogram_tester;
  auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();
  id<CRWWebViewScrollViewProxyObserver> observer =
      static_cast<id<CRWWebViewScrollViewProxyObserver>>(mediator_);

  // Set content size smaller than scroll view height.
  scroll_view.contentSize = CGSizeMake(320, 400);

  [observer webViewScrollViewWillBeginDragging:scroll_view_proxy];
  task_environment_.FastForwardBy(base::Seconds(3));
  scroll_view.contentOffset = CGPointMake(0, 0);
  [observer webViewScrollViewDidEndDragging:scroll_view_proxy
                             willDecelerate:NO];

  histogram_tester.ExpectTotalCount(kFullscreenScrollToTheBottomTime, 0);
}

// Test that the browser remains in fullscreen after the first scroll to bottom.
TEST_F(FullscreenMediatorTest, StaysFullscreenOnFirstScrollToBottom) {
  auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();
  id<CRWWebViewScrollViewProxyObserver> observer =
      static_cast<id<CRWWebViewScrollViewProxyObserver>>(mediator_);

  [observer webViewScrollViewWillBeginDragging:scroll_view_proxy];
  scroll_view.contentOffset = CGPointMake(0, 1520);
  [observer webViewScrollViewDidScroll:scroll_view_proxy];
  [observer webViewScrollViewDidEndDragging:scroll_view_proxy
                             willDecelerate:NO];

  EXPECT_EQ(agent_->State(), FullscreenState::kUICollapsed);
  EXPECT_EQ(agent_->top_progress(), 0.0);
}

// Test that starting a new scroll while already scrolled to the bottom in
// fullscreen exits fullscreen when dragging ends at the bottom.
TEST_F(FullscreenMediatorTest, ExitsFullscreenOnSecondScrollToBottom) {
  auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();
  id<CRWWebViewScrollViewProxyObserver> observer =
      static_cast<id<CRWWebViewScrollViewProxyObserver>>(mediator_);

  // First scroll to bottom enters fullscreen.
  [observer webViewScrollViewWillBeginDragging:scroll_view_proxy];
  scroll_view.contentOffset = CGPointMake(0, 1520);
  [observer webViewScrollViewDidScroll:scroll_view_proxy];
  [observer webViewScrollViewDidEndDragging:scroll_view_proxy
                             willDecelerate:NO];
  EXPECT_EQ(agent_->State(), FullscreenState::kUICollapsed);

  // Second drag starting at the bottom and ending at the bottom exits
  // fullscreen.
  [observer webViewScrollViewWillBeginDragging:scroll_view_proxy];
  scroll_view.contentOffset = CGPointMake(0, 1550);
  [observer webViewScrollViewDidScroll:scroll_view_proxy];
  [observer webViewScrollViewDidEndDragging:scroll_view_proxy
                             willDecelerate:NO];

  EXPECT_EQ(agent_->State(), FullscreenState::kUIExpanded);
  EXPECT_EQ(agent_->top_progress(), 1.0);
}

// Tests that programmatic `contentOffset` adjustments (during `contentSize`
// updates, active tracking without pan movement, or opposing momentum
// deceleration) are ignored and that adjustments during tracking or opposing
// deceleration restore the previous `contentOffset`.
TEST_F(FullscreenMediatorTest, IgnoresAndRestoresProgrammaticScrolls) {
  auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();
  scroll_view.isTrackingOverride = YES;
  id<CRWWebViewScrollViewProxyObserver> observer =
      static_cast<id<CRWWebViewScrollViewProxyObserver>>(mediator_);
  id<CRWWebStateObserver> web_state_observer =
      static_cast<id<CRWWebStateObserver>>(mediator_);

  base::HistogramTester histogram_tester;

  [observer webViewScrollViewWillBeginDragging:scroll_view_proxy];

  // Scroll accompanied by a `contentSize.height` change is ignored.
  [scroll_view.panGestureRecognizer setTranslation:CGPointMake(0, -10.0)
                                            inView:scroll_view];
  scroll_view.contentSize = CGSizeMake(scroll_view.contentSize.width, 2100.0);
  scroll_view.contentOffset = CGPointMake(0, 110.0);
  EXPECT_EQ(agent_->top_progress(), 1.0);

  // User drags finger up (`panTranslation.y` decreases), scrolling content down
  // (`delta` > 0).
  constexpr CGFloat kTrackedOffsetY = 125.0;
  [scroll_view.panGestureRecognizer setTranslation:CGPointMake(0, -25.0)
                                            inView:scroll_view];
  scroll_view.contentOffset = CGPointMake(0, kTrackedOffsetY);
  CGFloat progress_after_user_scroll = agent_->top_progress();
  EXPECT_LT(progress_after_user_scroll, 1.0);

  // Programmatic scroll snapping `contentOffset` backward without pan movement
  // is ignored and restored.
  scroll_view.contentOffset = CGPointMake(0, 112.0);
  EXPECT_EQ(agent_->top_progress(), progress_after_user_scroll);
  EXPECT_EQ(scroll_view.contentOffset.y, kTrackedOffsetY);

  // A `contentSize.height` clamp moving in the opposite direction while
  // tracking is ignored and does not poison the tracked scroll direction used
  // during subsequent deceleration.
  [scroll_view.panGestureRecognizer setTranslation:CGPointMake(0, -30.0)
                                            inView:scroll_view];
  scroll_view.contentSize = CGSizeMake(scroll_view.contentSize.width, 2050.0);
  scroll_view.contentOffset = CGPointMake(0, 120.0);
  EXPECT_EQ(agent_->top_progress(), progress_after_user_scroll);

  // Finger lifts into downward deceleration (without a velocity override);
  // momentum scroll proceeds in the tracked downward direction, while an
  // opposing programmatic adjustment is ignored and restored.
  CGPoint target_offset = CGPointMake(0, 300.0);
  [observer webViewScrollViewWillEndDragging:scroll_view_proxy
                                withVelocity:CGPointZero
                         targetContentOffset:&target_offset];
  scroll_view.isTrackingOverride = NO;
  scroll_view.isDeceleratingOverride = YES;

  constexpr CGFloat kDecelerationOffsetY = 135.0;
  scroll_view.contentOffset = CGPointMake(0, kDecelerationOffsetY);
  CGFloat progress_after_deceleration = agent_->top_progress();
  EXPECT_LT(progress_after_deceleration, progress_after_user_scroll);

  scroll_view.contentOffset = CGPointMake(0, 120.0);
  EXPECT_EQ(agent_->top_progress(), progress_after_deceleration);
  EXPECT_EQ(scroll_view.contentOffset.y, kDecelerationOffsetY);

  // Navigating to a new page flushes the restored jump count (1 during tracking
  // + 1 during deceleration = 2).
  web::FakeNavigationContext new_page_nav;
  new_page_nav.SetIsSameDocument(false);
  [web_state_observer webState:browser_->GetWebStateList()->GetActiveWebState()
           didFinishNavigation:&new_page_nav];
  histogram_tester.ExpectUniqueSample(
      kFullscreenUnexpectedScrollOffsetJumpRestoredCountHistogram, 2, 1);
}

// Tests that dragging the native scroll indicator, where `panGestureRecognizer`
// translation moves in the same direction as `contentOffset`, is allowed to
// scroll instead of being treated as a programmatic adjustment, while
// programmatic scrolls without pan movement are still restored.
TEST_F(FullscreenMediatorTest, AllowsScrollbarIndicatorScrubbing) {
  auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();
  scroll_view.isTrackingOverride = YES;
  id<CRWWebViewScrollViewProxyObserver> observer =
      static_cast<id<CRWWebViewScrollViewProxyObserver>>(mediator_);

  [observer webViewScrollViewWillBeginDragging:scroll_view_proxy];

  // Dragging the scrollbar down increases both `panTranslation.y` and
  // `contentOffset.y`.
  [scroll_view.panGestureRecognizer setTranslation:CGPointMake(0, 10.0)
                                            inView:scroll_view];
  scroll_view.contentOffset = CGPointMake(0, 200.0);
  EXPECT_EQ(scroll_view.contentOffset.y, 200.0);
  CGFloat progress_after_scrub_down = agent_->top_progress();
  EXPECT_LT(progress_after_scrub_down, 1.0);

  // A programmatic scroll without pan movement mid-scrub is still ignored and
  // restored.
  scroll_view.contentOffset = CGPointMake(0, 180.0);
  EXPECT_EQ(scroll_view.contentOffset.y, 200.0);
  EXPECT_EQ(agent_->top_progress(), progress_after_scrub_down);

  // Dragging the scrollbar back up decreases both `panTranslation.y` and
  // `contentOffset.y`.
  [scroll_view.panGestureRecognizer setTranslation:CGPointMake(0, 5.0)
                                            inView:scroll_view];
  scroll_view.contentOffset = CGPointMake(0, 150.0);
  EXPECT_EQ(scroll_view.contentOffset.y, 150.0);
  CGFloat progress_after_scrub_up = agent_->top_progress();
  EXPECT_GT(progress_after_scrub_up, progress_after_scrub_down);

  // Subsequent deceleration inherits the last upward scrub direction and
  // rejects an opposing downward programmatic jump.
  scroll_view.isTrackingOverride = NO;
  scroll_view.isDeceleratingOverride = YES;
  scroll_view.contentOffset = CGPointMake(0, 170.0);
  EXPECT_EQ(scroll_view.contentOffset.y, 150.0);
  EXPECT_EQ(agent_->top_progress(), progress_after_scrub_up);
}

// Tests that active zooming and zoom bouncing suppress fullscreen progress
// updates, short-content exits, snapping, and programmatic `contentOffset`
// restoration, and resync scroll baselines once zooming finishes.
TEST_F(FullscreenMediatorTest, LocksFullscreenAndOffsetDuringZoomAndBounce) {
  auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();
  scroll_view.isTrackingOverride = YES;
  id<CRWWebViewScrollViewProxyObserver> observer =
      static_cast<id<CRWWebViewScrollViewProxyObserver>>(mediator_);
  id<CRWWebStateObserver> web_state_observer =
      static_cast<id<CRWWebStateObserver>>(mediator_);
  base::HistogramTester histogram_tester;

  // Partially collapse the toolbar before a second finger begins pinching.
  [observer webViewScrollViewWillBeginDragging:scroll_view_proxy];
  [scroll_view.panGestureRecognizer setTranslation:CGPointMake(0, -10.0)
                                            inView:scroll_view];
  scroll_view.contentOffset = CGPointMake(0, 110.0);
  const CGFloat partial_progress = agent_->top_progress();
  ASSERT_GT(partial_progress, 0.0);
  ASSERT_LT(partial_progress, 1.0);

  [observer webViewScrollViewWillBeginZooming:scroll_view_proxy];

  // Offset changes without pan movement must not be restored or change
  // progress.
  scroll_view.contentOffset = CGPointMake(0, 250.0);
  EXPECT_EQ(scroll_view.contentOffset.y, 250.0);
  EXPECT_EQ(agent_->top_progress(), partial_progress);

  // Offset changes with pan movement must also leave progress unchanged.
  [scroll_view.panGestureRecognizer setTranslation:CGPointMake(0, -40.0)
                                            inView:scroll_view];
  scroll_view.contentOffset = CGPointMake(0, 300.0);
  EXPECT_EQ(agent_->top_progress(), partial_progress);

  // Rubber-banding content shorter than the viewport must not exit fullscreen.
  scroll_view.contentSize = CGSizeMake(160, 200);
  [observer webViewScrollViewWillBeginDragging:scroll_view_proxy];
  scroll_view.contentOffset = CGPointMake(0, 50.0);
  EXPECT_EQ(agent_->top_progress(), partial_progress);

  // Ending a drag mid-zoom must not snap or record scroll-to-bottom while
  // content is rubber-banded shorter than the viewport.
  scroll_view.isDraggingOverride = NO;
  [observer webViewScrollViewDidEndDragging:scroll_view_proxy
                             willDecelerate:NO];
  EXPECT_EQ(agent_->top_progress(), partial_progress);
  histogram_tester.ExpectTotalCount(kFullscreenScrollToTheBottomTime, 0);

  // While zoom-bouncing back to 1.0x (without an active delegate zoom span),
  // scroll updates remain ignored and unrestored, and `willEndDragging`
  // velocity does not poison subsequent deceleration tracking.
  scroll_view.contentSize = CGSizeMake(320, 2000);
  scroll_view.isDraggingOverride = YES;
  [observer webViewScrollViewDidEndZooming:scroll_view_proxy atScale:1.0];
  scroll_view.zoomBouncing = YES;
  scroll_view.contentOffset = CGPointMake(0, 180.0);
  EXPECT_EQ(scroll_view.contentOffset.y, 180.0);
  EXPECT_EQ(agent_->top_progress(), partial_progress);
  CGPoint target_offset = CGPointMake(0, 500.0);
  [observer webViewScrollViewWillEndDragging:scroll_view_proxy
                                withVelocity:CGPointMake(0, 2.0)
                         targetContentOffset:&target_offset];
  scroll_view.zoomBouncing = NO;
  scroll_view.isDraggingOverride = NO;
  scroll_view.isTrackingOverride = NO;
  scroll_view.isDeceleratingOverride = YES;
  scroll_view.contentOffset = CGPointMake(0, 175.0);
  EXPECT_EQ(scroll_view.contentOffset.y, 175.0);
  const CGFloat progress_after_deceleration = agent_->top_progress();
  EXPECT_GT(progress_after_deceleration, partial_progress);

  // Once bouncing finishes, a continued drag uses the synced baseline rather
  // than the pre-zoom offset or pan translation.
  scroll_view.isDeceleratingOverride = NO;
  scroll_view.isDraggingOverride = YES;
  scroll_view.isTrackingOverride = YES;
  [scroll_view.panGestureRecognizer setTranslation:CGPointMake(0, -45.0)
                                            inView:scroll_view];
  scroll_view.contentOffset = CGPointMake(0, 180.0);
  EXPECT_EQ(scroll_view.contentOffset.y, 180.0);
  EXPECT_LT(agent_->top_progress(), progress_after_deceleration);
  EXPECT_GT(agent_->top_progress(), 0.0);

  // A zoom detected purely via `isZooming` (before `willBeginZooming`) is also
  // ignored.
  const CGFloat progress_before_proxy_zoom = agent_->top_progress();
  scroll_view.zooming = YES;
  scroll_view.contentOffset = CGPointMake(0, 260.0);
  EXPECT_EQ(scroll_view.contentOffset.y, 260.0);
  EXPECT_EQ(agent_->top_progress(), progress_before_proxy_zoom);
  scroll_view.zooming = NO;

  // No zoom-driven offset change should have been counted as a restored jump.
  web::FakeNavigationContext new_page_nav;
  new_page_nav.SetIsSameDocument(false);
  [web_state_observer webState:browser_->GetWebStateList()->GetActiveWebState()
           didFinishNavigation:&new_page_nav];
  histogram_tester.ExpectTotalCount(
      kFullscreenUnexpectedScrollOffsetJumpRestoredCountHistogram, 0);
}

// Tests that partial fullscreen progress snaps once zooming ends when idle.
TEST_F(FullscreenMediatorTest, SnapsAfterZoomEnds) {
  auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();
  id<CRWWebViewScrollViewProxyObserver> observer =
      static_cast<id<CRWWebViewScrollViewProxyObserver>>(mediator_);

  [observer webViewScrollViewWillBeginDragging:scroll_view_proxy];
  scroll_view.contentOffset = CGPointMake(0, 110.0);
  ASSERT_GT(agent_->top_progress(), 0.5);
  ASSERT_LT(agent_->top_progress(), 1.0);

  [observer webViewScrollViewWillBeginZooming:scroll_view_proxy];
  scroll_view.isDraggingOverride = NO;
  [observer webViewScrollViewDidEndZooming:scroll_view_proxy atScale:1.0];
  EXPECT_EQ(agent_->top_progress(), 1.0);
}

// Tests that replacing the underlying scroll view or navigating clears a zoom
// lock when `webViewScrollViewDidEndZooming:atScale:` is not delivered.
TEST_F(FullscreenMediatorTest, ClearsZoomLockOnReset) {
  auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();
  id<CRWWebViewScrollViewProxyObserver> observer =
      static_cast<id<CRWWebViewScrollViewProxyObserver>>(mediator_);
  id<CRWWebStateObserver> web_state_observer =
      static_cast<id<CRWWebStateObserver>>(mediator_);

  // Replacing the underlying scroll view mid-zoom clears the zoom lock.
  [observer webViewScrollViewWillBeginZooming:scroll_view_proxy];
  FullscreenTestScrollView* replacement = [[FullscreenTestScrollView alloc]
      initWithFrame:CGRectMake(0, 0, 320, 480)];
  replacement.contentSize = CGSizeMake(320, 2000);
  replacement.contentOffset = CGPointMake(0, 100);
  replacement.isDraggingOverride = YES;
  [scroll_view_proxy setScrollView:replacement];
  [observer webViewScrollViewWillBeginDragging:scroll_view_proxy];
  replacement.contentOffset = CGPointMake(0, 120.0);
  EXPECT_LT(agent_->top_progress(), 1.0);

  // Cross-document navigation mid-zoom also clears the zoom lock.
  [observer webViewScrollViewWillBeginZooming:scroll_view_proxy];
  web::FakeNavigationContext new_page_nav;
  new_page_nav.SetIsSameDocument(false);
  [web_state_observer webState:browser_->GetWebStateList()->GetActiveWebState()
           didFinishNavigation:&new_page_nav];
  [mediator_
      exitFullscreenWithTrigger:FullscreenModeTransitionTrigger::kForcedByCode
                       animated:NO];
  [observer webViewScrollViewWillBeginDragging:scroll_view_proxy];
  replacement.contentOffset = CGPointMake(0, 140.0);
  EXPECT_LT(agent_->top_progress(), 1.0);
}

// Tests that forced fullscreen prevents scroll snapping from exiting
// fullscreen.
TEST_F(FullscreenMediatorTest, ForcedFullscreenIgnoresScrollSnap) {
  auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();
  id<CRWWebViewScrollViewProxyObserver> scroll_observer =
      static_cast<id<CRWWebViewScrollViewProxyObserver>>(mediator_);

  [mediator_ forceFullscreen:YES feature:ForceFullscreenFeature::kKeyboard];
  EXPECT_EQ(agent_->State(), FullscreenState::kUICollapsed);

  // Dragging to the top of the page (`contentOffset == 0`) and ending the drag
  // must not snap out of fullscreen while `kKeyboard` is active.
  scroll_view.contentOffset = CGPointMake(0, 100);
  [scroll_observer webViewScrollViewWillBeginDragging:scroll_view_proxy];
  scroll_view.contentOffset = CGPointMake(0, 0);
  [scroll_observer webViewScrollViewDidScroll:scroll_view_proxy];
  [scroll_observer webViewScrollViewDidEndDragging:scroll_view_proxy
                                    willDecelerate:NO];
  EXPECT_EQ(agent_->State(), FullscreenState::kUICollapsed);

  [mediator_ forceFullscreen:NO feature:ForceFullscreenFeature::kKeyboard];
  EXPECT_EQ(agent_->State(), FullscreenState::kUIExpanded);
}

// Tests that `webState:didFinishNavigation:` forwards `obscuredInsets` to the
// web view proxy even when `scrollViewProxy.contentInset` already matches the
// unadjusted toolbar insets.
TEST_F(FullscreenMediatorTest,
       DidFinishNavigationForwardsObscuredInsetsWhenContentInsetMatches) {
  const UIEdgeInsets expected_insets = UIEdgeInsetsMake(50, 0, 0, 0);
  observer_.set_top_obscured_inset(expected_insets.top);
  agent_->InvalidateInsetRange();
  ASSERT_TRUE(UIEdgeInsetsEqualToEdgeInsets(agent_->insets(), expected_insets));

  auto web_state = std::make_unique<web::FakeWebState>();
  WebViewProxyTabHelper::CreateForWebState(web_state.get());

  FullscreenTestScrollView* scroll_view = [[FullscreenTestScrollView alloc]
      initWithFrame:CGRectMake(0, 0, 320, 480)];
  scroll_view.contentInset = expected_insets;

  CRWWebViewScrollViewProxy* scroll_view_proxy =
      [[CRWWebViewScrollViewProxy alloc] init];
  [scroll_view_proxy setScrollView:scroll_view];

  id web_view_proxy_mock = OCMProtocolMock(@protocol(CRWWebViewProxy));
  OCMStub([web_view_proxy_mock scrollViewProxy]).andReturn(scroll_view_proxy);
  OCMStub([web_view_proxy_mock obscuredInsets]).andReturn(expected_insets);

  WebViewProxyTabHelper::FromWebState(web_state.get())
      ->SetOverridingWebViewProxy(web_view_proxy_mock);

  web::FakeWebState* web_state_ptr = web_state.get();
  browser_->GetWebStateList()->InsertWebState(
      std::move(web_state),
      WebStateList::InsertionParams::Automatic().Activate());

  OCMExpect([web_view_proxy_mock setObscuredInsets:expected_insets]);

  id<CRWWebStateObserver> web_state_observer =
      static_cast<id<CRWWebStateObserver>>(mediator_);
  web::FakeNavigationContext context;
  context.SetIsSameDocument(false);
  [web_state_observer webState:web_state_ptr didFinishNavigation:&context];

  EXPECT_OCMOCK_VERIFY(web_view_proxy_mock);
}

// Tests that setting the keyboard obscured inset updates the scroll view's
// bottom content inset (and scroll indicator insets only when automatic
// indicator adjustment is disabled) without modifying toolbar or viewport
// insets.
TEST_F(FullscreenMediatorTest, KeyboardInsetUpdatesScrollViewInsetsOnly) {
  constexpr CGFloat kBottomToolbarHeight = 60.0;

  observer_.set_max_bottom_inset(kBottomToolbarHeight);
  auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();
  scroll_view.automaticallyAdjustsScrollIndicatorInsets = YES;
  agent_->InvalidateInsetRange();

  CGFloat expected_resting_bottom_inset = 0.0;
  CGFloat expected_keyboard_bottom_inset =
      kKeyboardHeight - kBottomToolbarHeight;
  if (@available(iOS 26, *)) {
    expected_resting_bottom_inset = kBottomToolbarHeight;
    expected_keyboard_bottom_inset = kKeyboardHeight;
  }

  // Initial toolbar bottom inset is `kBottomToolbarHeight`.
  EXPECT_EQ(agent_->insets().bottom, kBottomToolbarHeight);
  EXPECT_EQ(scroll_view.contentInset.bottom, expected_resting_bottom_inset);

  // With automatic indicator adjustment enabled, showing and hiding the
  // keyboard updates `contentInset.bottom` without mutating explicit indicator
  // insets.
  agent_->SetKeyboardObscuredInset(kKeyboardHeight);
  EXPECT_EQ(scroll_view.contentInset.bottom, expected_keyboard_bottom_inset);
  EXPECT_EQ(scroll_view.verticalScrollIndicatorInsets.bottom, 0.0);
  EXPECT_EQ(scroll_view.horizontalScrollIndicatorInsets.bottom, 0.0);
  EXPECT_EQ(agent_->insets().bottom, kBottomToolbarHeight);

  agent_->SetKeyboardObscuredInset(0.0);
  EXPECT_EQ(scroll_view.contentInset.bottom, expected_resting_bottom_inset);

  // With automatic indicator adjustment disabled, both scroll indicator insets
  // track `contentInset.bottom` across keyboard show and hide.
  scroll_view.automaticallyAdjustsScrollIndicatorInsets = NO;
  agent_->SetKeyboardObscuredInset(kKeyboardHeight);
  EXPECT_EQ(scroll_view.contentInset.bottom, expected_keyboard_bottom_inset);
  EXPECT_EQ(scroll_view.verticalScrollIndicatorInsets.bottom,
            expected_keyboard_bottom_inset);
  EXPECT_EQ(scroll_view.horizontalScrollIndicatorInsets.bottom,
            expected_keyboard_bottom_inset);
  EXPECT_EQ(agent_->insets().bottom, kBottomToolbarHeight);

  agent_->SetKeyboardObscuredInset(0.0);
  EXPECT_EQ(scroll_view.contentInset.bottom, expected_resting_bottom_inset);
  EXPECT_EQ(scroll_view.verticalScrollIndicatorInsets.bottom,
            expected_resting_bottom_inset);
  EXPECT_EQ(scroll_view.horizontalScrollIndicatorInsets.bottom,
            expected_resting_bottom_inset);
}

// Tests that keyboard-forced fullscreen (bottom omnibox collapsing above the
// keyboard) preserves `webView.obscuredInsets` while still expanding the
// scroll view's bottom `contentInset` for the keyboard.
TEST_F(FullscreenMediatorTest,
       KeyboardForceFullscreenPreservesWebViewObscuredInsets) {
  constexpr CGFloat kBottomToolbarHeight = 96.0;

  observer_.set_max_bottom_inset(kBottomToolbarHeight);
  auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();
  auto capture =
      CaptureObscuredInsets(browser_->GetWebStateList()->GetActiveWebState());
  agent_->InvalidateInsetRange();

  CGFloat expected_resting_bottom_inset = 0.0;
  CGFloat expected_keyboard_bottom_inset =
      kKeyboardHeight - kBottomToolbarHeight;
  if (@available(iOS 26, *)) {
    expected_resting_bottom_inset = kBottomToolbarHeight;
    expected_keyboard_bottom_inset = kKeyboardHeight;
  }

  ASSERT_EQ(capture->applied_insets.bottom, kBottomToolbarHeight);
  ASSERT_EQ(scroll_view.contentInset.bottom, expected_resting_bottom_inset);

  // Collapse the bottom toolbar above the keyboard and apply the keyboard
  // obscured inset. Reset `applied_insets` and wait for the animation to settle
  // so iOS 26+'s per-frame settle path actively applies the preserved insets.
  capture->applied_insets = UIEdgeInsetsZero;
  [mediator_ forceFullscreen:YES feature:ForceFullscreenFeature::kKeyboard];
  agent_->SetKeyboardObscuredInset(kKeyboardHeight);
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^bool {
        return !agent_->is_animating();
      }));

  EXPECT_EQ(agent_->State(), FullscreenState::kUICollapsed);
  EXPECT_EQ(capture->applied_insets.bottom, kBottomToolbarHeight);
  EXPECT_EQ(scroll_view.contentInset.bottom, expected_keyboard_bottom_inset);

  // Dismiss the keyboard and release forced fullscreen.
  agent_->SetKeyboardObscuredInset(0.0);
  capture->applied_insets = UIEdgeInsetsZero;
  [mediator_ forceFullscreen:NO feature:ForceFullscreenFeature::kKeyboard];
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^bool {
        return !agent_->is_animating();
      }));

  EXPECT_EQ(agent_->State(), FullscreenState::kUIExpanded);
  EXPECT_EQ(capture->applied_insets.bottom, kBottomToolbarHeight);
  EXPECT_EQ(scroll_view.contentInset.bottom, expected_resting_bottom_inset);
}

// Tests that transitioning from a docked keyboard to a floating keyboard via
// `UIKeyboardWillChangeFrameNotification` clears the keyboard bottom inset.
TEST_F(FullscreenMediatorTest, KeyboardTransitionFromDockedToFloating) {
  auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();

  UIWindow* window = [[UIWindow alloc]
      initWithWindowScene:chrome_test_util::GetAnyWindowScene()];
  UIScreen* screen = window.windowScene.screen;
  ASSERT_TRUE(screen);
  CGRect screen_bounds = screen.coordinateSpace.bounds;
  ASSERT_FALSE(CGRectIsEmpty(screen_bounds));
  window.frame = screen_bounds;

  UIView* web_view = [[UIView alloc] initWithFrame:window.bounds];
  [window addSubview:web_view];
  static_cast<web::FakeWebState*>(
      browser_->GetWebStateList()->GetActiveWebState())
      ->SetView(web_view);

  auto post_keyboard_frame = ^(NSNotificationName name, CGRect frame) {
    [[NSNotificationCenter defaultCenter]
        postNotificationName:name
                      object:screen
                    userInfo:@{
                      UIKeyboardFrameEndUserInfoKey :
                          [NSValue valueWithCGRect:frame],
                    }];
  };

  constexpr CGFloat kDockedKeyboardHeight = 250.0;
  CGRect docked_frame =
      CGRectMake(0, CGRectGetHeight(screen_bounds) - kDockedKeyboardHeight,
                 CGRectGetWidth(screen_bounds), kDockedKeyboardHeight);
  CGRect floating_frame =
      CGRectMake(40.0, CGRectGetHeight(screen_bounds) - 300.0,
                 CGRectGetWidth(screen_bounds) / 2.0, 200.0);

  // Show a docked keyboard.
  post_keyboard_frame(UIKeyboardWillShowNotification, docked_frame);
  EXPECT_EQ(agent_->keyboard_obscured_inset(), kDockedKeyboardHeight);
  EXPECT_EQ(scroll_view.contentInset.bottom, kDockedKeyboardHeight);

  // Switch to a floating keyboard (narrower than the screen).
  post_keyboard_frame(UIKeyboardWillChangeFrameNotification, floating_frame);
  EXPECT_EQ(agent_->keyboard_obscured_inset(), 0.0);
  EXPECT_EQ(scroll_view.contentInset.bottom, 0.0);

  // Redock the keyboard.
  post_keyboard_frame(UIKeyboardWillChangeFrameNotification, docked_frame);
  EXPECT_EQ(agent_->keyboard_obscured_inset(), kDockedKeyboardHeight);
  EXPECT_EQ(scroll_view.contentInset.bottom, kDockedKeyboardHeight);

  // Hide the keyboard.
  [[NSNotificationCenter defaultCenter]
      postNotificationName:UIKeyboardWillHideNotification
                    object:screen
                  userInfo:nil];
  EXPECT_EQ(agent_->keyboard_obscured_inset(), 0.0);
  EXPECT_EQ(scroll_view.contentInset.bottom, 0.0);
}

// Tests that `UIKeyboardDidChangeFrameNotification` clears a stale keyboard
// inset when an iPad keyboard collapses to an input-accessory-only bar without
// posting `UIKeyboardWillHideNotification`, and that cross-screen keyboard
// notifications are ignored.
TEST_F(FullscreenMediatorTest, KeyboardDidChangeFrameClearsStaleIPadInset) {
  auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();

  UIWindow* window = [[UIWindow alloc]
      initWithWindowScene:chrome_test_util::GetAnyWindowScene()];
  UIScreen* screen = window.windowScene.screen;
  ASSERT_TRUE(screen);
  CGRect screen_bounds = screen.coordinateSpace.bounds;
  ASSERT_FALSE(CGRectIsEmpty(screen_bounds));
  window.frame = screen_bounds;
  window.traitOverrides.userInterfaceIdiom = UIUserInterfaceIdiomPad;
  [window updateTraitsIfNeeded];

  UIView* web_view = [[UIView alloc] initWithFrame:window.bounds];
  [window addSubview:web_view];
  static_cast<web::FakeWebState*>(
      browser_->GetWebStateList()->GetActiveWebState())
      ->SetView(web_view);

  NSNotificationCenter* center = [NSNotificationCenter defaultCenter];

  // Show a 300pt docked keyboard.
  CGRect docked_frame = CGRectMake(0, CGRectGetHeight(screen_bounds) - 300.0,
                                   CGRectGetWidth(screen_bounds), 300.0);
  [center postNotificationName:UIKeyboardWillShowNotification
                        object:screen
                      userInfo:@{
                        UIKeyboardFrameEndUserInfoKey :
                            [NSValue valueWithCGRect:docked_frame],
                      }];
  EXPECT_EQ(agent_->keyboard_obscured_inset(), 300.0);
  EXPECT_EQ(scroll_view.contentInset.bottom, 300.0);

  // Notifications from another screen must not clear the active inset.
  id other_screen = OCMClassMock([UIScreen class]);
  CGRect accessory_frame = CGRectMake(0, CGRectGetHeight(screen_bounds) - 79.0,
                                      CGRectGetWidth(screen_bounds), 79.0);
  [center postNotificationName:UIKeyboardDidChangeFrameNotification
                        object:other_screen
                      userInfo:@{
                        UIKeyboardFrameEndUserInfoKey :
                            [NSValue valueWithCGRect:accessory_frame],
                      }];
  [center postNotificationName:UIKeyboardWillHideNotification
                        object:other_screen
                      userInfo:nil];
  EXPECT_EQ(agent_->keyboard_obscured_inset(), 300.0);
  EXPECT_EQ(scroll_view.contentInset.bottom, 300.0);

  // Collapsing to an iPad accessory-only bar via
  // `UIKeyboardDidChangeFrameNotification` must clear both the agent's keyboard
  // inset and the scroll view inset.
  [center postNotificationName:UIKeyboardDidChangeFrameNotification
                        object:screen
                      userInfo:@{
                        UIKeyboardFrameEndUserInfoKey :
                            [NSValue valueWithCGRect:accessory_frame],
                      }];
  EXPECT_EQ(agent_->keyboard_obscured_inset(), 0.0);
  EXPECT_EQ(scroll_view.contentInset.bottom, 0.0);
}

// Tests that `FullscreenMediator` exits fullscreen when content shrinks to fit
// within the collapsed viewport (including exact collapsed viewport height) and
// clamps `contentOffset`.
TEST_F(FullscreenMediatorTest,
       ExitsFullscreenWhenContentFitsCollapsedViewport) {
  constexpr CGFloat kMinTopInset = 20.0;
  constexpr CGFloat kMinBottomInset = 10.0;
  constexpr CGFloat kMaxBottomInset = 60.0;
  // Scroll view frame height is 480.0; subtracting `kMinTopInset` (20.0) and
  // `kMinBottomInset` (10.0) yields a collapsed viewport height of 450.0
  // (expanded viewport height is 370.0).
  constexpr CGFloat kCollapsedViewportHeight = 450.0;

  observer_.set_min_top_inset(kMinTopInset);
  observer_.set_min_bottom_inset(kMinBottomInset);
  observer_.set_max_bottom_inset(kMaxBottomInset);
  agent_->InvalidateInsetRange();

  auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();
  scroll_view.isDraggingOverride = NO;

  [mediator_ enterFullscreenWithTrigger:FullscreenModeTransitionTrigger::
                                            kUserControlled
                               animated:NO];
  ASSERT_EQ(agent_->State(), FullscreenState::kUICollapsed);

  base::HistogramTester histogram_tester;

  // Shrink `contentSize` to `collapsedViewportHeight` (450.0), leaving no
  // scrollable range while still taller than the expanded viewport (370.0), and
  // simulate WebKit clamping `contentOffset`.
  scroll_view.contentSize =
      CGSizeMake(scroll_view.frame.size.width, kCollapsedViewportHeight);
  scroll_view.contentOffset = CGPointZero;

  EXPECT_EQ(agent_->State(), FullscreenState::kUIExpanded);
  histogram_tester.ExpectUniqueSample(
      kExitFullscreenModeTransitionTriggerHistogram,
      FullscreenModeTransitionTrigger::kForcedByCode, 1);
}

// Tests that `FullscreenMediator` stays in fullscreen when shrunk content is
// still taller than the collapsed viewport, when `contentSize` is empty, or
// when frame height is zero.
TEST_F(FullscreenMediatorTest,
       StaysFullscreenWhenShrunkContentStillFillsCollapsedViewport) {
  constexpr CGFloat kMinTopInset = 20.0;
  constexpr CGFloat kMinBottomInset = 10.0;
  constexpr CGFloat kMaxBottomInset = 60.0;
  // Scroll view frame height is 480.0; subtracting `kMinTopInset` (20.0) and
  // `kMinBottomInset` (10.0) yields a collapsed viewport height of 450.0.
  constexpr CGFloat kJustAboveCollapsedViewportHeight = 451.0;

  observer_.set_min_top_inset(kMinTopInset);
  observer_.set_min_bottom_inset(kMinBottomInset);
  observer_.set_max_bottom_inset(kMaxBottomInset);
  agent_->InvalidateInsetRange();

  auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();
  scroll_view.isDraggingOverride = NO;

  [mediator_ enterFullscreenWithTrigger:FullscreenModeTransitionTrigger::
                                            kUserControlled
                               animated:NO];
  ASSERT_EQ(agent_->State(), FullscreenState::kUICollapsed);

  base::HistogramTester histogram_tester;

  // Content taller than the collapsed viewport height remains collapsed.
  scroll_view.contentSize = CGSizeMake(scroll_view.frame.size.width,
                                       kJustAboveCollapsedViewportHeight);
  scroll_view.contentOffset = CGPointZero;
  EXPECT_EQ(agent_->State(), FullscreenState::kUICollapsed);

  // Empty `contentSize` is ignored instead of prematurely exiting fullscreen.
  scroll_view.contentSize = CGSizeMake(scroll_view.frame.size.width, 0.0);
  scroll_view.contentOffset = CGPointMake(0.0, 10.0);
  EXPECT_EQ(agent_->State(), FullscreenState::kUICollapsed);

  // Zero frame height is ignored instead of exiting fullscreen.
  const CGFloat scroll_view_width = scroll_view.frame.size.width;
  scroll_view.frame = CGRectZero;
  scroll_view.contentSize = CGSizeMake(scroll_view_width, 200.0);
  scroll_view.contentOffset = CGPointMake(0.0, 20.0);
  EXPECT_EQ(agent_->State(), FullscreenState::kUICollapsed);

  histogram_tester.ExpectTotalCount(
      kExitFullscreenModeTransitionTriggerHistogram, 0);
}

// Tests that forced fullscreen does not exit when content shrinks below the
// collapsed viewport.
TEST_F(FullscreenMediatorTest, DoesNotExitForceFullscreenWhenContentShrinks) {
  auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();
  scroll_view.isDraggingOverride = NO;

  [mediator_ forceFullscreen:YES feature:ForceFullscreenFeature::kKeyboard];
  ASSERT_EQ(agent_->State(), FullscreenState::kUICollapsed);

  base::HistogramTester histogram_tester;

  scroll_view.contentSize = CGSizeMake(scroll_view.frame.size.width, 200.0);
  scroll_view.contentOffset = CGPointZero;

  EXPECT_EQ(agent_->State(), FullscreenState::kUICollapsed);
  histogram_tester.ExpectTotalCount(
      kExitFullscreenModeTransitionTriggerHistogram, 0);
}

// Tests that short pages whose content is shorter than the scroll view cannot
// collapse toolbars during drag or snap, even when expanded `contentInset`
// creates scrollable range.
TEST_F(FullscreenMediatorTest, ShortPageDoesNotCollapseToolbars) {
  for (bool eased_transitions : {false, true}) {
    SCOPED_TRACE(eased_transitions ? "eased" : "default");
    base::test::ScopedFeatureList feature_list;
    if (eased_transitions) {
      feature_list.InitAndEnableFeature(kFullscreenEasedTransitions);
    } else {
      feature_list.InitAndDisableFeature(kFullscreenEasedTransitions);
    }

    auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();
    scroll_view.isDraggingOverride = NO;
    // Scroll view height is 480.0 with a 50.0 top inset (expanded viewport
    // 430.0), so 460.0 content has 30pt of scrollable range but cannot collapse
    // toolbars (`460 <= 480 + 50`).
    scroll_view.contentInset = UIEdgeInsetsMake(50.0, 0.0, 0.0, 0.0);
    scroll_view.contentSize = CGSizeMake(scroll_view.frame.size.width, 460.0);
    scroll_view.contentOffset = CGPointMake(0.0, -50.0);
    ASSERT_EQ(agent_->State(), FullscreenState::kUIExpanded);

    base::HistogramTester histogram_tester;

    scroll_view.isDraggingOverride = YES;
    scroll_view.isTrackingOverride = YES;
    id<CRWWebViewScrollViewProxyObserver> observer =
        static_cast<id<CRWWebViewScrollViewProxyObserver>>(mediator_);
    [observer webViewScrollViewWillBeginDragging:scroll_view_proxy];

    [scroll_view.panGestureRecognizer setTranslation:CGPointMake(0.0, -25.0)
                                              inView:scroll_view];
    scroll_view.contentOffset = CGPointMake(0.0, -25.0);
    EXPECT_EQ(agent_->State(), FullscreenState::kUIExpanded);
    EXPECT_EQ(agent_->top_progress(), 1.0);

    scroll_view.isDraggingOverride = NO;
    scroll_view.isTrackingOverride = NO;
    [observer webViewScrollViewDidEndDragging:scroll_view_proxy
                               willDecelerate:NO];
    EXPECT_EQ(agent_->State(), FullscreenState::kUIExpanded);
    EXPECT_EQ(agent_->top_progress(), 1.0);
    histogram_tester.ExpectTotalCount(
        kEnterFullscreenModeTransitionTriggerHistogram, 0);
    histogram_tester.ExpectTotalCount(
        kExitFullscreenModeTransitionTriggerHistogram, 0);
  }
}

// Tests that dynamically shrinking content exits fullscreen across drag
// lifecycle events (mid-drag `contentHeightChanged`, drag end `snap`, starting
// a new drag after shrinking while resting at `-contentInset.top`), refreshes
// cached collapsibility mid-drag, and allows bottom-drag exit when shrunken.
TEST_F(FullscreenMediatorTest,
       ExitsFullscreenWhenContentShrinksAcrossDragLifecycle) {
  id<CRWWebViewScrollViewProxyObserver> observer =
      static_cast<id<CRWWebViewScrollViewProxyObserver>>(mediator_);

  auto enter_collapsed = ^() {
    [mediator_ enterFullscreenWithTrigger:FullscreenModeTransitionTrigger::
                                              kUserControlled
                                 animated:NO];
    ASSERT_EQ(agent_->State(), FullscreenState::kUICollapsed);
  };

  // 1. Shrinking mid-drag to fit the collapsed viewport exits fullscreen on
  // `contentHeightChanged`.
  {
    auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();
    enter_collapsed();
    scroll_view.isDraggingOverride = YES;
    scroll_view.isTrackingOverride = YES;
    [observer webViewScrollViewWillBeginDragging:scroll_view_proxy];
    scroll_view.contentSize = CGSizeMake(scroll_view.frame.size.width, 480.0);
    scroll_view.contentOffset = CGPointZero;
    EXPECT_EQ(agent_->State(), FullscreenState::kUIExpanded);
  }

  // 2. Shrinking during drag with no subsequent `didScroll:` exits in `snap`.
  {
    auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();
    enter_collapsed();
    scroll_view.isDraggingOverride = YES;
    scroll_view.isTrackingOverride = YES;
    [observer webViewScrollViewWillBeginDragging:scroll_view_proxy];
    scroll_view.contentSize = CGSizeMake(scroll_view.frame.size.width, 200.0);
    scroll_view.isDraggingOverride = NO;
    scroll_view.isTrackingOverride = NO;
    [observer webViewScrollViewDidEndDragging:scroll_view_proxy
                               willDecelerate:NO];
    EXPECT_EQ(agent_->State(), FullscreenState::kUIExpanded);
  }

  // 3. Shrinking while idle at `-contentInset.top` (no programmatic
  // `didScroll:` fired) exits as soon as the user begins dragging.
  {
    auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();
    scroll_view.isDraggingOverride = NO;
    scroll_view.contentOffset = CGPointZero;
    enter_collapsed();
    scroll_view.contentSize = CGSizeMake(scroll_view.frame.size.width, 200.0);
    scroll_view.isDraggingOverride = YES;
    [observer webViewScrollViewWillBeginDragging:scroll_view_proxy];
    EXPECT_EQ(agent_->State(), FullscreenState::kUIExpanded);
  }

  // 4. Shrinking mid-drag into the non-collapsible range (480 < 500 <= 530)
  // refreshes `_canCollapseToolbar` so subsequent downward scroll ticks in the
  // same drag do not collapse toolbars.
  {
    auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();
    scroll_view.isDraggingOverride = YES;
    scroll_view.isTrackingOverride = YES;
    scroll_view.contentOffset = CGPointMake(0.0, 5.0);
    [observer webViewScrollViewWillBeginDragging:scroll_view_proxy];
    [scroll_view.panGestureRecognizer setTranslation:CGPointMake(0.0, -5.0)
                                              inView:scroll_view];
    scroll_view.contentSize = CGSizeMake(scroll_view.frame.size.width, 500.0);
    scroll_view.contentOffset = CGPointMake(0.0, 10.0);
    ASSERT_EQ(agent_->State(), FullscreenState::kUIExpanded);

    [scroll_view.panGestureRecognizer setTranslation:CGPointMake(0.0, -15.0)
                                              inView:scroll_view];
    scroll_view.contentOffset = CGPointMake(0.0, 20.0);
    EXPECT_EQ(agent_->State(), FullscreenState::kUIExpanded);
    EXPECT_EQ(agent_->top_progress(), 1.0);
  }

  // 5. Starting and ending a drag at the bottom of a collapsed page that
  // shrunk into the non-collapsible range still exits fullscreen.
  {
    auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();
    scroll_view.isDraggingOverride = NO;
    scroll_view.contentSize = CGSizeMake(scroll_view.frame.size.width, 500.0);
    scroll_view.contentOffset = CGPointMake(0.0, 20.0);
    enter_collapsed();

    scroll_view.isDraggingOverride = YES;
    [observer webViewScrollViewWillBeginDragging:scroll_view_proxy];
    scroll_view.isDraggingOverride = NO;
    [observer webViewScrollViewDidEndDragging:scroll_view_proxy
                               willDecelerate:NO];
    EXPECT_EQ(agent_->State(), FullscreenState::kUIExpanded);
  }
}

// Tests that `snap` exits rather than enters fullscreen if content shrinks
// below the collapsible threshold while a transition is in progress, for both
// default and eased transitions.
TEST_F(FullscreenMediatorTest,
       SnapExitsWhenContentShrinksBelowCollapsibleThresholdMidDrag) {
  for (bool eased_transitions : {false, true}) {
    SCOPED_TRACE(eased_transitions ? "eased" : "default");
    base::test::ScopedFeatureList feature_list;
    if (eased_transitions) {
      feature_list.InitAndEnableFeature(kFullscreenEasedTransitions);
    } else {
      feature_list.InitAndDisableFeature(kFullscreenEasedTransitions);
    }

    auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();
    scroll_view.isDraggingOverride = YES;
    scroll_view.isTrackingOverride = YES;
    id<CRWWebViewScrollViewProxyObserver> observer =
        static_cast<id<CRWWebViewScrollViewProxyObserver>>(mediator_);

    if (eased_transitions) {
      // Enter collapsed (`settled_state == kUICollapsed`), then drag slightly
      // up into `kInProgress` below `kExitFullscreenProgressThreshold` so
      // `snap` would normally re-enter fullscreen if `canCollapseToolbar` were
      // true.
      [mediator_ enterFullscreenWithTrigger:FullscreenModeTransitionTrigger::
                                                kUserControlled
                                   animated:NO];
      ASSERT_EQ(agent_->settled_state(), FullscreenState::kUICollapsed);
      [observer webViewScrollViewWillBeginDragging:scroll_view_proxy];
      [scroll_view.panGestureRecognizer setTranslation:CGPointMake(0.0, 10.0)
                                                inView:scroll_view];
      scroll_view.contentOffset = CGPointMake(0.0, 90.0);
    } else {
      [observer webViewScrollViewWillBeginDragging:scroll_view_proxy];
      [scroll_view.panGestureRecognizer setTranslation:CGPointMake(0.0, -35.0)
                                                inView:scroll_view];
      scroll_view.contentOffset = CGPointMake(0.0, 135.0);
    }
    ASSERT_EQ(agent_->State(), FullscreenState::kInProgress);

    // Shrink content into the non-collapsible range (480 < 500 <= 530) before
    // releasing the drag.
    scroll_view.contentSize = CGSizeMake(scroll_view.frame.size.width, 500.0);
    scroll_view.isDraggingOverride = NO;
    scroll_view.isTrackingOverride = NO;
    [observer webViewScrollViewDidEndDragging:scroll_view_proxy
                               willDecelerate:NO];

    EXPECT_EQ(agent_->State(), FullscreenState::kUIExpanded);
    EXPECT_EQ(agent_->top_progress(), 1.0);
  }
}

// Tests that upward scroll-to-exit is not blocked when `contentHeight` is
// shorter than the scroll view (`maxOffset < minOffset` before clamping), for
// both top and bottom omnibox inset ranges, while bottom bounce-back on a tall
// page still keeps toolbars collapsed.
TEST_F(FullscreenMediatorTest,
       ScrollToExitWorksWhenContentShorterThanScrollView) {
  id<CRWWebViewScrollViewProxyObserver> observer =
      static_cast<id<CRWWebViewScrollViewProxyObserver>>(mediator_);

  auto drag_to = ^(FullscreenTestScrollView* scroll_view, CGFloat translation_y,
                   CGFloat offset_y) {
    [scroll_view.panGestureRecognizer
        setTranslation:CGPointMake(0.0, translation_y)
                inView:scroll_view];
    scroll_view.contentOffset = CGPointMake(0.0, offset_y);
  };

  // 1. Top omnibox: `collapsedViewportHeight` is 450.0 (`480 - 20 - 10`),
  // while `contentInset` is zero (`minOffset = 0`). With `contentHeight = 460`,
  // the unclamped `maxOffset` is `-20 < minOffset`, so clamped `maxOffset ==
  // minOffset == 0`. Both upward scrolls above `maxOffset` (`+20 -> +10`) and
  // below `minOffset` (`0 -> -10`) must expand toolbars.
  {
    observer_.set_top_obscured_inset(0.0);
    observer_.set_min_top_inset(20.0);
    observer_.set_min_bottom_inset(10.0);
    observer_.set_max_bottom_inset(60.0);
    agent_->InvalidateInsetRange();

    auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();
    scroll_view.isDraggingOverride = NO;
    scroll_view.contentInset = UIEdgeInsetsZero;
    scroll_view.contentSize = CGSizeMake(scroll_view.frame.size.width, 460.0);
    scroll_view.contentOffset = CGPointMake(0.0, 20.0);
    [mediator_ enterFullscreenWithTrigger:FullscreenModeTransitionTrigger::
                                              kUserControlled
                                 animated:NO];
    ASSERT_EQ(agent_->State(), FullscreenState::kUICollapsed);

    scroll_view.isDraggingOverride = YES;
    scroll_view.isTrackingOverride = YES;
    [observer webViewScrollViewWillBeginDragging:scroll_view_proxy];
    drag_to(scroll_view, 10.0, 10.0);
    CGFloat progress_above_max = agent_->top_progress();
    EXPECT_GT(progress_above_max, 0.0);

    drag_to(scroll_view, 30.0, -10.0);
    EXPECT_GT(agent_->top_progress(), progress_above_max);

    drag_to(scroll_view, 70.0, -50.0);
    EXPECT_EQ(agent_->State(), FullscreenState::kUIExpanded);
  }

  // 2. Bottom omnibox (`insets().top == max_insets().top == 50`, so
  // `topInsetRemaining == 0`): with `min_bottom_inset = 20`, `contentHeight =
  // 470` exceeds `collapsedViewportHeight` on both iOS 26 (410) and pre-iOS 26
  // (460) while `unclampedMaxOffset = -10 < minOffset = 0`. Pulling up past
  // `minOffset` must still expand the bottom toolbar.
  {
    observer_.set_top_obscured_inset(50.0);
    observer_.set_min_top_inset(50.0);
    observer_.set_min_bottom_inset(20.0);
    observer_.set_max_bottom_inset(60.0);
    agent_->InvalidateInsetRange();

    auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();
    scroll_view.isDraggingOverride = NO;
    scroll_view.contentInset = UIEdgeInsetsZero;
    scroll_view.contentSize = CGSizeMake(scroll_view.frame.size.width, 470.0);
    scroll_view.contentOffset = CGPointZero;
    [mediator_ enterFullscreenWithTrigger:FullscreenModeTransitionTrigger::
                                              kUserControlled
                                 animated:NO];
    ASSERT_EQ(agent_->State(), FullscreenState::kUICollapsed);
    ASSERT_EQ(agent_->max_insets().top - agent_->insets().top, 0.0);

    scroll_view.isDraggingOverride = YES;
    scroll_view.isTrackingOverride = YES;
    [observer webViewScrollViewWillBeginDragging:scroll_view_proxy];
    drag_to(scroll_view, 5.0, -5.0);
    EXPECT_GT(agent_->bottom_progress(), 0.0);

    drag_to(scroll_view, 60.0, -60.0);
    EXPECT_EQ(agent_->State(), FullscreenState::kUIExpanded);
  }

  // 3. Normal tall page: rubber-banding back from bottom overscroll
  // (`contentOffset > maxOffset` with `maxOffset > minOffset`) still keeps
  // toolbars collapsed.
  {
    observer_.set_top_obscured_inset(0.0);
    observer_.set_min_top_inset(0.0);
    observer_.set_min_bottom_inset(0.0);
    observer_.set_max_bottom_inset(0.0);
    agent_->InvalidateInsetRange();

    auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();
    scroll_view.isDraggingOverride = NO;
    scroll_view.contentInset = UIEdgeInsetsZero;
    scroll_view.contentSize = CGSizeMake(scroll_view.frame.size.width, 2000.0);
    scroll_view.contentOffset = CGPointMake(0.0, 1580.0);
    [mediator_ enterFullscreenWithTrigger:FullscreenModeTransitionTrigger::
                                              kUserControlled
                                 animated:NO];
    ASSERT_EQ(agent_->State(), FullscreenState::kUICollapsed);

    scroll_view.isDraggingOverride = YES;
    scroll_view.isTrackingOverride = YES;
    [observer webViewScrollViewWillBeginDragging:scroll_view_proxy];
    drag_to(scroll_view, 30.0, 1550.0);
    EXPECT_EQ(agent_->State(), FullscreenState::kUICollapsed);
    EXPECT_EQ(agent_->top_progress(), 0.0);

    // Landing directly on `maxOffset` (1520.0) from bottom overscroll must also
    // keep toolbars collapsed.
    drag_to(scroll_view, 60.0, 1520.0);
    EXPECT_EQ(agent_->State(), FullscreenState::kUICollapsed);
    EXPECT_EQ(agent_->top_progress(), 0.0);

    // Crossing from bottom overscroll into the scrollable range only applies
    // the in-bounds delta (1520.0 -> 1510.0 = 10pt, not 1550.0 -> 1510.0).
    const CGFloat top_delta =
        agent_->max_insets().top - agent_->min_insets().top;
    ASSERT_GE(top_delta, 40.0);
    drag_to(scroll_view, 30.0, 1550.0);
    drag_to(scroll_view, 70.0, 1510.0);
    EXPECT_NEAR(agent_->top_progress(), 10.0 / top_delta, 1e-4);
  }
}

// Tests that scrolling while fullscreen is disabled does not accumulate
// `_scrollTotal` and cause an unexpected collapse snap once re-enabled.
TEST_F(FullscreenMediatorTest, DoesNotAccumulateScrollTotalWhileDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kFullscreenEasedTransitions);

  auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();
  id<CRWWebViewScrollViewProxyObserver> observer =
      static_cast<id<CRWWebViewScrollViewProxyObserver>>(mediator_);

  [mediator_ disableFullscreenWithTrigger:FullscreenModeTransitionTrigger::
                                              kDisabledByOverlay
                                 animated:NO];
  ASSERT_FALSE(agent_->IsEnabled());
  ASSERT_EQ(agent_->State(), FullscreenState::kUIExpanded);

  [observer webViewScrollViewWillBeginDragging:scroll_view_proxy];

  // Scroll down well past `kFullscreenSnapThreshold` while disabled.
  scroll_view.contentOffset = CGPointMake(
      0, scroll_view.contentOffset.y + kFullscreenSnapThreshold * 3);
  ASSERT_EQ(agent_->State(), FullscreenState::kUIExpanded);

  // Re-enable fullscreen and scroll slightly (below `kFullscreenSnapThreshold`,
  // keeping progress > 0.5). Ending the drag should snap back to expanded
  // rather than collapsing from the earlier disabled scroll distance.
  [mediator_ reenableFullscreen];
  ASSERT_TRUE(agent_->IsEnabled());

  constexpr CGFloat kSmallScrollDelta = 5.0;
  scroll_view.contentOffset =
      CGPointMake(0, scroll_view.contentOffset.y + kSmallScrollDelta);
  ASSERT_EQ(agent_->State(), FullscreenState::kInProgress);
  ASSERT_GT(agent_->top_progress(), 0.5);

  [observer webViewScrollViewDidEndDragging:scroll_view_proxy
                             willDecelerate:NO];
  EXPECT_EQ(agent_->State(), FullscreenState::kUIExpanded);
}

// Tests that exiting fullscreen on `kBottomReached` advances `contentOffset.y`
// so the bottom of the page rests above the expanded bottom inset (preserving
// `contentOffset.x`), and is a no-op when a taller keyboard inset already
// covers the bottom bar.
TEST_F(FullscreenMediatorTest,
       ExitFullscreenOnBottomReachedScrollsAboveBottomInset) {
  constexpr CGFloat kBottomBarHeight = 60.0;
  constexpr CGFloat kHorizontalOffset = 25.0;

  observer_.set_max_bottom_inset(kBottomBarHeight);
  agent_->InvalidateInsetRange();

  ScrollViewSetup setup = SetUpActiveWebStateWithScrollView();
  FullscreenTestScrollView* scroll_view = setup.scroll_view;
  CRWWebViewScrollViewProxy* scroll_view_proxy = setup.scroll_view_proxy;
  // Make the content wider than the frame so `UIScrollView` does not clamp
  // `kHorizontalOffset` back to 0 when `contentInset` updates.
  scroll_view.contentSize = CGSizeMake(CGRectGetWidth(scroll_view.frame) * 2,
                                       scroll_view.contentSize.height);
  const CGRect initial_frame = scroll_view.frame;
  if (!@available(iOS 26, *)) {
    // Below iOS 26, `CRWWebViewContentView` shrinks the scroll view's frame by
    // `obscuredInsets`. Mirror that frame resize on the mock proxy.
    id<CRWWebViewProxy> web_view_proxy =
        WebViewProxyTabHelper::FromWebState(
            browser_->GetWebStateList()->GetActiveWebState())
            ->GetWebViewProxy();
    OCMStub([web_view_proxy setObscuredInsets:UIEdgeInsetsZero])
        .ignoringNonObjectArgs()
        .andDo(^(NSInvocation* invocation) {
          UIEdgeInsets insets;
          [invocation getArgument:&insets atIndex:2];
          scroll_view.frame = UIEdgeInsetsInsetRect(initial_frame, insets);
        });
  }

  id<CRWWebViewScrollViewProxyObserver> observer =
      static_cast<id<CRWWebViewScrollViewProxyObserver>>(mediator_);

  auto drag_at_collapsed_bottom = [&]() -> CGFloat {
    [mediator_ enterFullscreenWithTrigger:FullscreenModeTransitionTrigger::
                                              kUserControlled
                                 animated:NO];
    EXPECT_EQ(agent_->State(), FullscreenState::kUICollapsed);
    const CGFloat bottom_offset = scroll_view.contentSize.height -
                                  CGRectGetHeight(scroll_view.frame) +
                                  scroll_view.contentInset.bottom;
    scroll_view.contentOffset = CGPointMake(kHorizontalOffset, bottom_offset);
    scroll_view.isDraggingOverride = YES;
    [observer webViewScrollViewWillBeginDragging:scroll_view_proxy];
    scroll_view.isDraggingOverride = NO;
    [observer webViewScrollViewDidEndDragging:scroll_view_proxy
                               willDecelerate:NO];
    return bottom_offset;
  };

  // Bottom-reached exit advances `contentOffset.y` by `kBottomBarHeight` while
  // preserving `contentOffset.x`.
  const CGFloat collapsed_bottom_offset = drag_at_collapsed_bottom();
  EXPECT_EQ(agent_->State(), FullscreenState::kUIExpanded);
  EXPECT_EQ(scroll_view.contentOffset.x, kHorizontalOffset);
  EXPECT_EQ(scroll_view.contentOffset.y,
            collapsed_bottom_offset + kBottomBarHeight);
  EXPECT_TRUE([mediator_ isScrolledToBottomForTesting]);

  // When a taller keyboard inset already covers the bottom bar, exiting on
  // `kBottomReached` does not advance `contentOffset.y` further.
  agent_->SetKeyboardObscuredInset(300.0);
  const CGFloat keyboard_bottom_offset = drag_at_collapsed_bottom();
  EXPECT_EQ(agent_->State(), FullscreenState::kUIExpanded);
  EXPECT_EQ(scroll_view.contentOffset.y, keyboard_bottom_offset);
}

// Tests that on iOS 26+, animated fullscreen transitions drive `obscuredInsets`
// via `fullscreenDidUpdateInterpolatedProgress:`, while syncing keyboard and
// mid-animation `InvalidateInsetRange()` updates without premature jumps.
TEST_F(FullscreenMediatorTest,
       AnimatedTransitionDefersObscuredInsetsToInterpolatedProgress) {
  if (!@available(iOS 26, *)) {
    GTEST_SKIP() << "Per-frame inset interpolation is iOS 26+ only.";
  }

  const UIEdgeInsets expanded_insets = UIEdgeInsetsMake(50.0, 0, 60.0, 0);
  observer_.set_top_obscured_inset(expanded_insets.top);
  observer_.set_max_bottom_inset(expanded_insets.bottom);

  auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();
  web::WebState* web_state = browser_->GetWebStateList()->GetActiveWebState();
  auto capture = CaptureObscuredInsets(web_state);

  agent_->InvalidateInsetRange();
  ASSERT_TRUE(
      UIEdgeInsetsEqualToEdgeInsets(expanded_insets, capture->applied_insets));

  // Animated enter must not jump `obscuredInsets` to the collapsed target.
  const int calls_before_animation = capture->call_count;
  [mediator_
      enterFullscreenWithTrigger:FullscreenModeTransitionTrigger::kForcedByCode
                        animated:YES];
  ASSERT_TRUE(agent_->is_animating());
  EXPECT_EQ(calls_before_animation, capture->call_count);

  // Interpolated progress updates apply `interpolated_insets()`.
  [static_cast<id<FullscreenBrowserAgentObserving>>(mediator_)
      fullscreenDidUpdateInterpolatedProgress:agent_];
  EXPECT_EQ(calls_before_animation + 1, capture->call_count);
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(agent_->interpolated_insets(),
                                            capture->applied_insets));

  // Keyboard inset changes mid-animation update `scrollView.contentInset`
  // without jumping `obscuredInsets`.
  const int calls_before_keyboard = capture->call_count;
  agent_->SetKeyboardObscuredInset(kKeyboardHeight);
  EXPECT_EQ(calls_before_keyboard, capture->call_count);
  EXPECT_EQ(scroll_view.contentInset.bottom, kKeyboardHeight);

  // `InvalidateInsetRange()` mid-animation applies updated insets immediately.
  const UIEdgeInsets updated_collapsed_insets = UIEdgeInsetsMake(60.0, 0, 0, 0);
  observer_.set_top_obscured_inset(updated_collapsed_insets.top);
  agent_->InvalidateInsetRange();
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(updated_collapsed_insets,
                                            capture->applied_insets));

  // Non-animated interruption snaps to target while preserving keyboard inset.
  const int calls_before_interrupt = capture->call_count;
  capture->applied_insets = UIEdgeInsetsZero;
  [mediator_
      enterFullscreenWithTrigger:FullscreenModeTransitionTrigger::kForcedByCode
                        animated:NO];
  EXPECT_FALSE(agent_->is_animating());
  EXPECT_EQ(calls_before_interrupt + 1, capture->call_count);
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(updated_collapsed_insets,
                                            capture->applied_insets));
  EXPECT_EQ(scroll_view.contentInset.bottom, kKeyboardHeight);

  // Navigation finish while collapsed starts an animated exit without jumping
  // `obscuredInsets`. Clearing the keyboard inset before exit confirms that
  // intermediate expansion ticks keep `scrollView.contentInset.bottom` at the
  // expanded target instead of clamping it down.
  agent_->SetKeyboardObscuredInset(0.0);
  const int calls_before_navigation = capture->call_count;
  web::FakeNavigationContext context;
  context.SetIsSameDocument(false);
  [static_cast<id<CRWWebStateObserver>>(mediator_) webState:web_state
                                        didFinishNavigation:&context];
  EXPECT_TRUE(agent_->is_animating());
  EXPECT_EQ(calls_before_navigation, capture->call_count);
  EXPECT_EQ(scroll_view.contentInset.bottom, expanded_insets.bottom);

  [static_cast<id<FullscreenBrowserAgentObserving>>(mediator_)
      fullscreenDidUpdateInterpolatedProgress:agent_];
  EXPECT_EQ(calls_before_navigation + 1, capture->call_count);
  EXPECT_EQ(capture->applied_insets.bottom, 0.0);
  EXPECT_EQ(scroll_view.contentInset.bottom, expanded_insets.bottom);
}

// Tests that fractional obscured insets are floored to physical pixel
// boundaries across both immediate and per-frame interpolated updates.
TEST_F(FullscreenMediatorTest, ObscuredInsetsFlooredToLowerPixel) {
  const CGFloat scale = UIScreen.mainScreen.scale;
  const CGFloat half_pixel = 0.5 / scale;

  observer_.set_top_obscured_inset(50.0 + half_pixel);
  observer_.set_max_bottom_inset(60.0 + half_pixel);

  auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();
  web::WebState* web_state = browser_->GetWebStateList()->GetActiveWebState();
  auto capture = CaptureObscuredInsets(web_state);

  agent_->InvalidateInsetRange();

  const UIEdgeInsets expected_insets = UIEdgeInsetsMake(50.0, 0.0, 60.0, 0.0);
  EXPECT_TRUE(
      UIEdgeInsetsEqualToEdgeInsets(expected_insets, capture->applied_insets));
  if (@available(iOS 26, *)) {
    EXPECT_DOUBLE_EQ(60.0, scroll_view.contentInset.bottom);

    // Per-frame interpolated ticks also floor fractional insets.
    [mediator_ enterFullscreenWithTrigger:FullscreenModeTransitionTrigger::
                                              kForcedByCode
                                 animated:YES];
    capture->applied_insets = UIEdgeInsetsZero;
    [static_cast<id<FullscreenBrowserAgentObserving>>(mediator_)
        fullscreenDidUpdateInterpolatedProgress:agent_];
    EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(expected_insets,
                                              capture->applied_insets));
    EXPECT_DOUBLE_EQ(60.0, scroll_view.contentInset.bottom);
  }
}

// Tests that `ScopedFullscreenDisabler` forwards its transition trigger
// through `FullscreenCommands` to `FullscreenBrowserAgent` (and that the
// temporary no-trigger overload defaults to `kForcedByCode`) and re-enables
// fullscreen on destruction.
TEST_F(FullscreenMediatorTest, ScopedFullscreenDisablerForwardsTrigger) {
  SetUpActiveWebStateWithScrollView();
  [mediator_ enterFullscreenWithTrigger:FullscreenModeTransitionTrigger::
                                            kUserInitiatedFinishedByCode
                               animated:NO];
  ASSERT_EQ(FullscreenState::kUICollapsed, agent_->State());

  base::HistogramTester histogram_tester;
  {
    ScopedFullscreenDisabler disabler(
        mediator_, FullscreenModeTransitionTrigger::kDisabledByOverlay,
        /*animated=*/false);
    EXPECT_FALSE(agent_->IsEnabled());
    EXPECT_EQ(FullscreenState::kUIExpanded, agent_->State());
  }
  EXPECT_TRUE(agent_->IsEnabled());
  histogram_tester.ExpectUniqueSample(
      kExitFullscreenModeTransitionTriggerHistogram,
      FullscreenModeTransitionTrigger::kDisabledByOverlay, 1);

  // Verify the temporary no-trigger overload defaults to `kForcedByCode`.
  [mediator_ enterFullscreenWithTrigger:FullscreenModeTransitionTrigger::
                                            kUserInitiatedFinishedByCode
                               animated:NO];
  ASSERT_EQ(FullscreenState::kUICollapsed, agent_->State());
  {
    ScopedFullscreenDisabler disabler(mediator_, /*animated=*/false);
    EXPECT_FALSE(agent_->IsEnabled());
  }
  EXPECT_TRUE(agent_->IsEnabled());
  histogram_tester.ExpectBucketCount(
      kExitFullscreenModeTransitionTriggerHistogram,
      FullscreenModeTransitionTrigger::kForcedByCode, 1);
}

// Tests that `webState:didFinishNavigation:` exits fullscreen with
// `kPageReload` for reload navigations and `kNavigation` for other
// cross-document navigations (including back/forward navigations to previously
// reloaded history entries), while ignoring same-document navigations.
TEST_F(FullscreenMediatorTest, DidFinishNavigationRecordsExitTrigger) {
  SetUpActiveWebStateWithScrollView();

  base::HistogramTester histogram_tester;

  // Same-document navigation does not exit fullscreen or record a trigger.
  ASSERT_NO_FATAL_FAILURE(CollapseToolbars());
  FinishNavigation(/*is_same_document=*/true, ui::PAGE_TRANSITION_RELOAD);
  EXPECT_EQ(FullscreenState::kUICollapsed, agent_->State());
  histogram_tester.ExpectTotalCount(
      kExitFullscreenModeTransitionTriggerHistogram, 0);

  // Regular cross-document navigation exits fullscreen with `kNavigation`.
  FinishNavigation(/*is_same_document=*/false, ui::PAGE_TRANSITION_LINK);
  EXPECT_EQ(FullscreenState::kUIExpanded, agent_->State());
  histogram_tester.ExpectBucketCount(
      kExitFullscreenModeTransitionTriggerHistogram,
      FullscreenModeTransitionTrigger::kNavigation, 1);

  // Navigating while already expanded does not record another exit sample.
  FinishNavigation(/*is_same_document=*/false, ui::PAGE_TRANSITION_LINK);
  histogram_tester.ExpectTotalCount(
      kExitFullscreenModeTransitionTriggerHistogram, 1);

  // Reload navigation exits fullscreen with `kPageReload`.
  ASSERT_NO_FATAL_FAILURE(CollapseToolbars());
  FinishNavigation(/*is_same_document=*/false, ui::PAGE_TRANSITION_RELOAD);
  EXPECT_EQ(FullscreenState::kUIExpanded, agent_->State());
  histogram_tester.ExpectBucketCount(
      kExitFullscreenModeTransitionTriggerHistogram,
      FullscreenModeTransitionTrigger::kPageReload, 1);

  // Qualified reload navigation (e.g. from the address bar) still records
  // `kPageReload`.
  ASSERT_NO_FATAL_FAILURE(CollapseToolbars());
  FinishNavigation(
      /*is_same_document=*/false,
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_RELOAD |
                                ui::PAGE_TRANSITION_FROM_ADDRESS_BAR));
  EXPECT_EQ(FullscreenState::kUIExpanded, agent_->State());
  histogram_tester.ExpectBucketCount(
      kExitFullscreenModeTransitionTriggerHistogram,
      FullscreenModeTransitionTrigger::kPageReload, 2);

  // Back/forward navigation to a previously reloaded history entry preserves
  // `PAGE_TRANSITION_RELOAD` as its core type but must record `kNavigation`.
  ASSERT_NO_FATAL_FAILURE(CollapseToolbars());
  FinishNavigation(
      /*is_same_document=*/false,
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_RELOAD |
                                ui::PAGE_TRANSITION_FORWARD_BACK));
  EXPECT_EQ(FullscreenState::kUIExpanded, agent_->State());
  histogram_tester.ExpectBucketCount(
      kExitFullscreenModeTransitionTriggerHistogram,
      FullscreenModeTransitionTrigger::kNavigation, 2);

  // Cross-document navigation while forced fullscreen via `kHideToolbars`
  // clears the force feature and exits with `kNavigation`.
  [mediator_ forceFullscreen:YES feature:ForceFullscreenFeature::kHideToolbars];
  ASSERT_TRUE(agent_->IsForceFullscreen());
  ASSERT_EQ(FullscreenState::kUICollapsed, agent_->State());
  FinishNavigation(/*is_same_document=*/false, ui::PAGE_TRANSITION_TYPED);
  EXPECT_FALSE(agent_->IsForceFullscreen());
  EXPECT_EQ(FullscreenState::kUIExpanded, agent_->State());
  histogram_tester.ExpectBucketCount(
      kExitFullscreenModeTransitionTriggerHistogram,
      FullscreenModeTransitionTrigger::kNavigation, 3);

  histogram_tester.ExpectTotalCount(
      kExitFullscreenModeTransitionTriggerHistogram, 5);
}

// Tests that backgrounding and foregrounding the app while in fullscreen
// records `kAppBackgrounded` once, `kAppForegrounded` zero times, and
// `IOS.Fullscreen.BackgroundDurationFromFullscreen` once (and not when
// subsequently backgrounded while expanded).
TEST_F(FullscreenMediatorTest,
       BackgroundAndForegroundRecordsAppBackgroundedOnce) {
  SetUpActiveWebStateWithScrollView();
  [mediator_ enterFullscreenWithTrigger:FullscreenModeTransitionTrigger::
                                            kUserInitiatedFinishedByCode
                               animated:NO];
  ASSERT_EQ(agent_->State(), FullscreenState::kUICollapsed);

  base::HistogramTester histogram_tester;

  [[NSNotificationCenter defaultCenter]
      postNotificationName:UIApplicationDidEnterBackgroundNotification
                    object:nil];
  EXPECT_EQ(agent_->State(), FullscreenState::kUIExpanded);
  histogram_tester.ExpectUniqueSample(
      kExitFullscreenModeTransitionTriggerHistogram,
      FullscreenModeTransitionTrigger::kAppBackgrounded, 1);

  task_environment_.FastForwardBy(base::Seconds(2));
  [[NSNotificationCenter defaultCenter]
      postNotificationName:UIApplicationWillEnterForegroundNotification
                    object:nil];
  histogram_tester.ExpectUniqueSample(
      kExitFullscreenModeTransitionTriggerHistogram,
      FullscreenModeTransitionTrigger::kAppBackgrounded, 1);
  histogram_tester.ExpectBucketCount(
      kExitFullscreenModeTransitionTriggerHistogram,
      FullscreenModeTransitionTrigger::kAppForegrounded, 0);
  histogram_tester.ExpectUniqueTimeSample(
      kFullscreenBackgroundDurationHistogram, base::Seconds(2), 1);

  // A subsequent background/foreground cycle while toolbars are expanded must
  // not record `IOS.Fullscreen.BackgroundDurationFromFullscreen`.
  [[NSNotificationCenter defaultCenter]
      postNotificationName:UIApplicationDidEnterBackgroundNotification
                    object:nil];
  task_environment_.FastForwardBy(base::Seconds(3));
  [[NSNotificationCenter defaultCenter]
      postNotificationName:UIApplicationWillEnterForegroundNotification
                    object:nil];
  histogram_tester.ExpectTotalCount(kFullscreenBackgroundDurationHistogram, 1);
}

// Tests that foregrounding the app while in fullscreen exits fullscreen and
// records `kAppForegrounded` once without recording background duration.
TEST_F(FullscreenMediatorTest, ForegroundRecordsAppForegrounded) {
  SetUpActiveWebStateWithScrollView();
  [mediator_ enterFullscreenWithTrigger:FullscreenModeTransitionTrigger::
                                            kUserInitiatedFinishedByCode
                               animated:NO];
  ASSERT_EQ(agent_->State(), FullscreenState::kUICollapsed);

  base::HistogramTester histogram_tester;

  [[NSNotificationCenter defaultCenter]
      postNotificationName:UIApplicationWillEnterForegroundNotification
                    object:nil];
  EXPECT_EQ(agent_->State(), FullscreenState::kUIExpanded);
  histogram_tester.ExpectUniqueSample(
      kExitFullscreenModeTransitionTriggerHistogram,
      FullscreenModeTransitionTrigger::kAppForegrounded, 1);
  histogram_tester.ExpectTotalCount(kFullscreenBackgroundDurationHistogram, 0);
}

// Tests that backgrounding and foregrounding while toolbars are partially
// collapsed (`kInProgress`) records
// `IOS.Fullscreen.BackgroundDurationFromFullscreen`.
TEST_F(FullscreenMediatorTest,
       BackgroundDurationRecordedWhenPartiallyCollapsed) {
  auto [scroll_view, scroll_view_proxy] = SetUpActiveWebStateWithScrollView();
  id<CRWWebViewScrollViewProxyObserver> observer =
      static_cast<id<CRWWebViewScrollViewProxyObserver>>(mediator_);
  base::HistogramTester histogram_tester;

  [observer webViewScrollViewWillBeginDragging:scroll_view_proxy];
  [scroll_view.panGestureRecognizer setTranslation:CGPointMake(0.0, -20.0)
                                            inView:scroll_view];
  scroll_view.contentOffset =
      CGPointMake(0.0, scroll_view.contentOffset.y + 20.0);
  ASSERT_EQ(agent_->State(), FullscreenState::kInProgress);

  [[NSNotificationCenter defaultCenter]
      postNotificationName:UIApplicationDidEnterBackgroundNotification
                    object:nil];
  task_environment_.FastForwardBy(base::Seconds(4));
  [[NSNotificationCenter defaultCenter]
      postNotificationName:UIApplicationWillEnterForegroundNotification
                    object:nil];
  histogram_tester.ExpectUniqueTimeSample(
      kFullscreenBackgroundDurationHistogram, base::Seconds(4), 1);
}

// Tests that backgrounding and foregrounding during a non-`kHideToolbars`
// forced-fullscreen mode (such as `kFindInPage`) does not record
// `IOS.Fullscreen.BackgroundDurationFromFullscreen`.
TEST_F(FullscreenMediatorTest,
       BackgroundDurationNotRecordedDuringForceFullscreen) {
  SetUpActiveWebStateWithScrollView();
  base::HistogramTester histogram_tester;

  [mediator_ forceFullscreen:YES feature:ForceFullscreenFeature::kFindInPage];
  ASSERT_TRUE(agent_->IsForceFullscreen());
  ASSERT_EQ(agent_->State(), FullscreenState::kUICollapsed);

  [[NSNotificationCenter defaultCenter]
      postNotificationName:UIApplicationDidEnterBackgroundNotification
                    object:nil];
  task_environment_.FastForwardBy(base::Seconds(5));
  [[NSNotificationCenter defaultCenter]
      postNotificationName:UIApplicationWillEnterForegroundNotification
                    object:nil];
  histogram_tester.ExpectTotalCount(kFullscreenBackgroundDurationHistogram, 0);
}

// Tests that backgrounding during `kHideToolbars` forced fullscreen clears
// `kHideToolbars` and records `IOS.Fullscreen.BackgroundDurationFromFullscreen`
// upon returning to the foreground.
TEST_F(FullscreenMediatorTest,
       BackgroundDurationRecordedForHideToolbarsForceFullscreen) {
  SetUpActiveWebStateWithScrollView();
  base::HistogramTester histogram_tester;

  [mediator_ forceFullscreen:YES feature:ForceFullscreenFeature::kHideToolbars];
  ASSERT_TRUE(agent_->IsForceFullscreen());
  ASSERT_EQ(agent_->State(), FullscreenState::kUICollapsed);

  [[NSNotificationCenter defaultCenter]
      postNotificationName:UIApplicationDidEnterBackgroundNotification
                    object:nil];
  EXPECT_FALSE(agent_->IsForceFullscreen());
  EXPECT_EQ(agent_->State(), FullscreenState::kUIExpanded);
  task_environment_.FastForwardBy(base::Seconds(6));
  [[NSNotificationCenter defaultCenter]
      postNotificationName:UIApplicationWillEnterForegroundNotification
                    object:nil];
  histogram_tester.ExpectUniqueTimeSample(
      kFullscreenBackgroundDurationHistogram, base::Seconds(6), 1);
}

// Tests that `RecordFullscreenBackgroundDuration()` skips recording when given
// a negative duration.
TEST_F(FullscreenMediatorTest, BackgroundDurationIgnoredWhenNegative) {
  base::HistogramTester histogram_tester;
  RecordFullscreenBackgroundDuration(base::Seconds(-1));
  histogram_tester.ExpectTotalCount(kFullscreenBackgroundDurationHistogram, 0);
}

// Tests that enabling VoiceOver disables fullscreen and records
// `kDisabledByVoiceOver` both during initialization and on status change
// notifications, and that disabling VoiceOver or disconnecting re-enables
// fullscreen.
TEST_F(FullscreenMediatorTest, VoiceOverDisablerRecordsTrigger) {
  __block bool voice_over_running = false;
  ScopedBlockSwizzler swizzler([FullscreenMediator class],
                               @selector(isVoiceOverRunning),
                               ^BOOL(FullscreenMediator* self_mediator) {
                                 return voice_over_running;
                               });

  base::HistogramTester histogram_tester;

  // Initializing `FullscreenMediator` while VoiceOver is already running and
  // toolbars are collapsed disables fullscreen without animation and records
  // `kDisabledByVoiceOver`.
  [mediator_ enterFullscreenWithTrigger:FullscreenModeTransitionTrigger::
                                            kUserInitiatedFinishedByCode
                               animated:NO];
  ASSERT_EQ(FullscreenState::kUICollapsed, agent_->State());
  voice_over_running = true;
  FullscreenMediator* init_mediator = [[FullscreenMediator alloc]
      initWithBrowserAgent:agent_
              webStateList:browser_->GetWebStateList()
        browserLayoutState:browser_->GetBrowserLayoutState()];
  EXPECT_FALSE(agent_->IsEnabled());
  EXPECT_FALSE(agent_->is_animating());
  EXPECT_EQ(FullscreenState::kUIExpanded, agent_->State());
  histogram_tester.ExpectUniqueSample(
      kExitFullscreenModeTransitionTriggerHistogram,
      FullscreenModeTransitionTrigger::kDisabledByVoiceOver, 1);

  // Disconnecting releases `_voiceOverDisabler` and re-enables fullscreen.
  [init_mediator disconnect];
  EXPECT_TRUE(agent_->IsEnabled());

  // Posting `UIAccessibilityVoiceOverStatusDidChangeNotification` while
  // collapsed disables fullscreen and records `kDisabledByVoiceOver`.
  SetUpActiveWebStateWithScrollView();
  ASSERT_NO_FATAL_FAILURE(CollapseToolbars());
  [[NSNotificationCenter defaultCenter]
      postNotificationName:UIAccessibilityVoiceOverStatusDidChangeNotification
                    object:nil];
  EXPECT_FALSE(agent_->IsEnabled());
  EXPECT_EQ(FullscreenState::kUIExpanded, agent_->State());
  histogram_tester.ExpectUniqueSample(
      kExitFullscreenModeTransitionTriggerHistogram,
      FullscreenModeTransitionTrigger::kDisabledByVoiceOver, 2);

  // Posting the notification again after VoiceOver stops releases the disabler
  // without recording another exit.
  voice_over_running = false;
  [[NSNotificationCenter defaultCenter]
      postNotificationName:UIAccessibilityVoiceOverStatusDidChangeNotification
                    object:nil];
  EXPECT_TRUE(agent_->IsEnabled());
  histogram_tester.ExpectTotalCount(
      kExitFullscreenModeTransitionTriggerHistogram, 2);
}

// Tests that switching the active WebState exits fullscreen with `kTabSwitch`,
// clears `kHideToolbars` forced fullscreen, and does not record when already
// expanded or when no active WebState remains.
TEST_F(FullscreenMediatorTest, ActiveWebStateSwitchRecordsTabSwitchTrigger) {
  SetUpActiveWebStateWithScrollView();
  SetUpActiveWebStateWithScrollView();
  ASSERT_EQ(2, browser_->GetWebStateList()->count());
  ASSERT_EQ(1, browser_->GetWebStateList()->active_index());

  base::HistogramTester histogram_tester;

  // Switching active tabs while collapsed exits fullscreen with `kTabSwitch`.
  ASSERT_NO_FATAL_FAILURE(CollapseToolbars());
  browser_->GetWebStateList()->ActivateWebStateAt(0);
  EXPECT_EQ(FullscreenState::kUIExpanded, agent_->State());
  histogram_tester.ExpectUniqueSample(
      kExitFullscreenModeTransitionTriggerHistogram,
      FullscreenModeTransitionTrigger::kTabSwitch, 1);

  // Switching active tabs while already expanded does not record another exit.
  browser_->GetWebStateList()->ActivateWebStateAt(1);
  histogram_tester.ExpectTotalCount(
      kExitFullscreenModeTransitionTriggerHistogram, 1);

  // Switching active tabs while forced fullscreen via `kHideToolbars` clears
  // the force feature and exits with `kTabSwitch`.
  [mediator_ forceFullscreen:YES feature:ForceFullscreenFeature::kHideToolbars];
  ASSERT_TRUE(agent_->IsForceFullscreen());
  ASSERT_EQ(FullscreenState::kUICollapsed, agent_->State());
  browser_->GetWebStateList()->ActivateWebStateAt(0);
  EXPECT_FALSE(agent_->IsForceFullscreen());
  EXPECT_EQ(FullscreenState::kUIExpanded, agent_->State());
  histogram_tester.ExpectUniqueSample(
      kExitFullscreenModeTransitionTriggerHistogram,
      FullscreenModeTransitionTrigger::kTabSwitch, 2);

  // Closing the active tab activates the remaining tab and exits fullscreen
  // with `kTabSwitch`.
  ASSERT_NO_FATAL_FAILURE(CollapseToolbars());
  browser_->GetWebStateList()->CloseWebStateAt(
      0, WebStateList::ClosingReason::kDefault);
  EXPECT_EQ(FullscreenState::kUIExpanded, agent_->State());
  histogram_tester.ExpectUniqueSample(
      kExitFullscreenModeTransitionTriggerHistogram,
      FullscreenModeTransitionTrigger::kTabSwitch, 3);

  // Closing the last tab sets active WebState to null without exiting
  // fullscreen or recording a trigger.
  ASSERT_NO_FATAL_FAILURE(CollapseToolbars());
  browser_->GetWebStateList()->CloseWebStateAt(
      0, WebStateList::ClosingReason::kDefault);
  EXPECT_EQ(FullscreenState::kUICollapsed, agent_->State());
  histogram_tester.ExpectTotalCount(
      kExitFullscreenModeTransitionTriggerHistogram, 3);
}
