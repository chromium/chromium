// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/web_state/ui/crw_web_view_content_view.h"

#import "base/test/task_environment.h"
#import "ios/web/common/crw_viewport_controller.h"
#import "ios/web/web_state/crw_web_view.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

@interface CRWWebViewContentView (Testing)
@property(nonatomic, assign) WebViewResizingType webViewResizingType;
- (void)setMinimumViewportInset:(UIEdgeInsets)minInset
           maximumViewportInset:(UIEdgeInsets)maxInset;
@end

namespace {

class CRWWebViewContentViewTest : public PlatformTest {
 protected:
  void TearDown() override {
    [content_view_mock_ stopMocking];
    PlatformTest::TearDown();
  }

  // Creates a `CRWWebViewContentView` with `resizing_type`, `bounds`, and a
  // stubbed `safeAreaInsets`. Attaches it to a window in `kContentInset` mode
  // so viewport insets apply immediately instead of being deferred.
  CRWWebViewContentView* CreateContentView(WebViewResizingType resizing_type,
                                           CGRect bounds,
                                           UIEdgeInsets safe_area) {
    [content_view_mock_ stopMocking];
    web_view_ = [[CRWWebView alloc] initWithFrame:bounds];
    web_view_.autoresizingMask =
        UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    scroll_view_ = [[UIScrollView alloc] init];
    [web_view_ addSubview:scroll_view_];

    CRWWebViewContentView* content_view = [[CRWWebViewContentView alloc]
        initWithWebView:web_view_
             scrollView:scroll_view_
        fullscreenState:CrFullscreenState::kNotInFullScreen];
    content_view.webViewResizingType = resizing_type;
    content_view.frame = bounds;
    if (resizing_type == WebViewResizingType::kContentInset) {
      window_ = [[UIWindow alloc] initWithFrame:bounds];
      [window_ addSubview:content_view];
      [content_view layoutIfNeeded];
    }

    content_view_mock_ = OCMPartialMock(content_view);
    OCMStub([content_view_mock_ safeAreaInsets]).andReturn(safe_area);
    return content_view;
  }

  base::test::TaskEnvironment task_environment_;
  UIWindow* window_ = nil;
  CRWWebView* web_view_ = nil;
  UIScrollView* scroll_view_ = nil;
  id content_view_mock_ = nil;
};

// Tests the ContentInset method when shouldUseViewContentInset is set to YES.
TEST_F(CRWWebViewContentViewTest, ContentInsetWithInsetForPadding) {
  CRWWebView* webView = [[CRWWebView alloc] init];
  UIScrollView* scrollView = [[UIScrollView alloc] init];
  [webView addSubview:scrollView];
  CRWWebViewContentView* contentView = [[CRWWebViewContentView alloc]
      initWithWebView:webView
           scrollView:scrollView
      fullscreenState:CrFullscreenState::kNotInFullScreen];
  contentView.shouldUseViewContentInset = YES;

  const UIEdgeInsets contentInset = UIEdgeInsetsMake(10, 10, 10, 10);
  scrollView.contentInset = contentInset;
  EXPECT_TRUE(
      UIEdgeInsetsEqualToEdgeInsets(contentInset, contentView.contentInset));

  scrollView.contentInset = UIEdgeInsetsZero;
  contentView.contentInset = contentInset;
  EXPECT_TRUE(
      UIEdgeInsetsEqualToEdgeInsets(contentInset, scrollView.contentInset));
}

// Tests that viewport insets are not applied to the web view if its frame is
// too small, and that they are applied once the frame is expanded.
TEST_F(CRWWebViewContentViewTest, ViewportInsetsDeferredWhenFrameTooSmall) {
  CRWWebView* webView = [[CRWWebView alloc] initWithFrame:CGRectZero];
  webView.autoresizingMask =
      UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
  UIScrollView* scrollView = [[UIScrollView alloc] init];
  [webView addSubview:scrollView];
  id mockWebView = OCMPartialMock(webView);

  CRWWebViewContentView* contentView = [[CRWWebViewContentView alloc]
      initWithWebView:webView
           scrollView:scrollView
      fullscreenState:CrFullscreenState::kNotInFullScreen];

  contentView.webViewResizingType = WebViewResizingType::kContentInset;

  UIWindow* window = [[UIWindow alloc] init];
  [window addSubview:contentView];
  [contentView layoutIfNeeded];

  UIEdgeInsets minInset = UIEdgeInsetsMake(0, 1, 0, 0);
  UIEdgeInsets maxInset = UIEdgeInsetsMake(100, 1, 300, 0);

  // Frame is CGRectZero (width 0, height 0).
  // The inset requested is much larger. Verify it is safely caught and NOT
  // passed through to the WKWebView.
  __block int insetCallCount = 0;
  [[[mockWebView stub] andDo:^(NSInvocation* invocation) {
    insetCallCount++;
  }] setMinimumViewportInset:minInset maximumViewportInset:maxInset];

  [contentView setMinimumViewportInset:minInset maximumViewportInset:maxInset];
  EXPECT_EQ(0, insetCallCount);

  // Expand the frame to be large enough (e.g. 800x1000).
  // Expect the pending inset to finally be passed through during
  // layoutSubviews.
  contentView.bounds = CGRectMake(0, 0, 800, 1000);
  [contentView layoutSubviews];
  EXPECT_EQ(1, insetCallCount);
}

// Tests that viewport insets are safely deferred even when the 64-bit
// frame is microscopically larger than the inset.
TEST_F(CRWWebViewContentViewTest,
       ViewportInsetsDeferredWhenFloatSizeIsTruncated) {
  CRWWebView* webView =
      [[CRWWebView alloc] initWithFrame:CGRectMake(0, 0, 800, 100.0000001)];
  webView.autoresizingMask =
      UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
  UIScrollView* scrollView = [[UIScrollView alloc] init];
  [webView addSubview:scrollView];
  id mockWebView = OCMPartialMock(webView);

  CRWWebViewContentView* contentView = [[CRWWebViewContentView alloc]
      initWithWebView:webView
           scrollView:scrollView
      fullscreenState:CrFullscreenState::kNotInFullScreen];

  contentView.webViewResizingType = WebViewResizingType::kContentInset;

  UIWindow* window = [[UIWindow alloc] init];
  [window addSubview:contentView];
  [contentView layoutIfNeeded];

  UIEdgeInsets minInset = UIEdgeInsetsMake(0, 1, 0, 0);
  UIEdgeInsets maxInset = UIEdgeInsetsMake(100, 1, 0, 0);

  __block int insetCallCount = 0;
  [[[mockWebView stub] andDo:^(NSInvocation* invocation) {
    insetCallCount++;
  }] setMinimumViewportInset:minInset maximumViewportInset:maxInset];

  [contentView setMinimumViewportInset:minInset maximumViewportInset:maxInset];

  // The call should be safely deferred.
  EXPECT_EQ(0, insetCallCount);

  // Expand the frame to be safely large enough.
  contentView.bounds = CGRectMake(0, 0, 800, 1000);
  [contentView layoutSubviews];
  EXPECT_EQ(1, insetCallCount);
}

// Tests that viewport insets are safely deferred when maxInset exceeds the
// frame but minInset is valid.
TEST_F(CRWWebViewContentViewTest,
       ViewportInsetsDeferredWhenMaxInsetExceedsFrame) {
  CRWWebView* webView =
      [[CRWWebView alloc] initWithFrame:CGRectMake(0, 0, 800, 500)];
  webView.autoresizingMask =
      UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
  UIScrollView* scrollView = [[UIScrollView alloc] init];
  [webView addSubview:scrollView];
  id mockWebView = OCMPartialMock(webView);

  CRWWebViewContentView* contentView = [[CRWWebViewContentView alloc]
      initWithWebView:webView
           scrollView:scrollView
      fullscreenState:CrFullscreenState::kNotInFullScreen];

  contentView.webViewResizingType = WebViewResizingType::kContentInset;

  UIWindow* window = [[UIWindow alloc] init];
  [window addSubview:contentView];
  [contentView layoutIfNeeded];

  // minInset is safely smaller than the 500pt frame.
  UIEdgeInsets minInset = UIEdgeInsetsMake(100, 1, 0, 0);
  // maxInset (mimicking a massive keyboard) exceeds the 500pt frame.
  UIEdgeInsets maxInset = UIEdgeInsetsMake(600, 1, 0, 0);

  __block int insetCallCount = 0;
  [[[mockWebView stub] andDo:^(NSInvocation* invocation) {
    insetCallCount++;
  }] setMinimumViewportInset:minInset maximumViewportInset:maxInset];

  [contentView setMinimumViewportInset:minInset maximumViewportInset:maxInset];

  // The call should be safely deferred.
  EXPECT_EQ(0, insetCallCount);

  // Expand the frame to be safely large enough to fit the keyboard.
  contentView.bounds = CGRectMake(0, 0, 800, 1000);
  [contentView layoutSubviews];
  EXPECT_EQ(1, insetCallCount);
}

// Tests that setting obscuredInsets forwards directly in kContentInset mode.
TEST_F(CRWWebViewContentViewTest, ObscuredInsetsForwardedInContentInsetMode) {
  if (@available(iOS 26, *)) {
    CRWWebView* webView = [[CRWWebView alloc] initWithFrame:CGRectZero];
    UIScrollView* scrollView = [[UIScrollView alloc] init];
    [webView addSubview:scrollView];
    id mockWebView = OCMPartialMock(webView);

    CRWWebViewContentView* contentView = [[CRWWebViewContentView alloc]
        initWithWebView:webView
             scrollView:scrollView
        fullscreenState:CrFullscreenState::kNotInFullScreen];
    contentView.webViewResizingType = WebViewResizingType::kContentInset;

    UIEdgeInsets insets = UIEdgeInsetsMake(10, 20, 30, 40);
    __block int callCount = 0;
    [[[mockWebView stub] andDo:^(NSInvocation* invocation) {
      callCount++;
    }] setObscuredContentInsets:insets];

    contentView.obscuredInsets = insets;
    EXPECT_EQ(1, callCount);
    EXPECT_TRUE(
        UIEdgeInsetsEqualToEdgeInsets(insets, contentView.obscuredInsets));
    EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(insets, scrollView.contentInset));
  }
}

// Tests that scroll view contentInset accounts for safe area insets in
// kContentInset mode.
TEST_F(CRWWebViewContentViewTest, ContentInsetAdjustedForSafeArea) {
  if (!@available(iOS 26, *)) {
    GTEST_SKIP() << "kContentInset mode is only supported on iOS 26+";
  }
  CRWWebView* webView = [[CRWWebView alloc] init];
  UIScrollView* scrollView = [[UIScrollView alloc] init];
  [webView addSubview:scrollView];
  CRWWebViewContentView* contentView = [[CRWWebViewContentView alloc]
      initWithWebView:webView
           scrollView:scrollView
      fullscreenState:CrFullscreenState::kNotInFullScreen];
  contentView.webViewResizingType = WebViewResizingType::kContentInset;

  id mockContentView = OCMPartialMock(contentView);
  const UIEdgeInsets safeArea = UIEdgeInsetsMake(0, 20, 0, 30);
  OCMStub([mockContentView safeAreaInsets]).andReturn(safeArea);

  const UIEdgeInsets obscuredInsets = UIEdgeInsetsMake(10, 5, 10, 5);
  [mockContentView setObscuredInsets:obscuredInsets];

  const UIEdgeInsets expectedContentInset = UIEdgeInsetsMake(10, 20, 10, 30);
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(expectedContentInset,
                                            scrollView.contentInset));
}

// Tests that setting obscuredInsets in kContentInset mode preserves any larger
// bottom contentInset (such as from the keyboard) without clobbering it.
TEST_F(CRWWebViewContentViewTest,
       ObscuredInsetsPreservesLargerBottomContentInset) {
  if (!@available(iOS 26, *)) {
    GTEST_SKIP() << "kContentInset mode is only supported on iOS 26+";
  }
  constexpr CGFloat kInitialTopToolbarHeight = 50.0;
  constexpr CGFloat kBottomToolbarHeight = 30.0;
  constexpr CGFloat kKeyboardHeight = 300.0;
  constexpr CGFloat kCollapsedTopToolbarHeight = 20.0;

  CRWWebView* webView = [[CRWWebView alloc] init];
  UIScrollView* scrollView = [[UIScrollView alloc] init];
  [webView addSubview:scrollView];
  CRWWebViewContentView* contentView = [[CRWWebViewContentView alloc]
      initWithWebView:webView
           scrollView:scrollView
      fullscreenState:CrFullscreenState::kNotInFullScreen];
  contentView.webViewResizingType = WebViewResizingType::kContentInset;

  // Set initial toolbar obscuredInsets.
  const UIEdgeInsets initialObscuredInsets =
      UIEdgeInsetsMake(kInitialTopToolbarHeight, 0, kBottomToolbarHeight, 0);
  [contentView setObscuredInsets:initialObscuredInsets];
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(initialObscuredInsets,
                                            scrollView.contentInset));

  // External caller (such as FullscreenMediator) sets bottom contentInset for
  // the keyboard.
  UIEdgeInsets keyboardContentInset = scrollView.contentInset;
  keyboardContentInset.bottom = kKeyboardHeight;
  scrollView.contentInset = keyboardContentInset;

  // Updating obscuredInsets (such as collapsing top toolbar).
  const UIEdgeInsets newObscuredInsets =
      UIEdgeInsetsMake(kCollapsedTopToolbarHeight, 0, kBottomToolbarHeight, 0);
  [contentView setObscuredInsets:newObscuredInsets];

  const UIEdgeInsets expectedContentInset =
      UIEdgeInsetsMake(kCollapsedTopToolbarHeight, 0, kKeyboardHeight, 0);
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(expectedContentInset,
                                            scrollView.contentInset));
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(newObscuredInsets,
                                            contentView.obscuredInsets));

  // When keyboard dismisses and resets bottom contentInset, updating
  // obscuredInsets reflects the toolbar inset again.
  UIEdgeInsets dismissedContentInset = scrollView.contentInset;
  dismissedContentInset.bottom = kBottomToolbarHeight;
  scrollView.contentInset = dismissedContentInset;

  [contentView setObscuredInsets:initialObscuredInsets];
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(initialObscuredInsets,
                                            scrollView.contentInset));
}

// Tests that min/max viewport insets passed to WKWebView are adjusted for safe
// area insets.
TEST_F(CRWWebViewContentViewTest, ViewportInsetsAdjustedForSafeArea) {
  CRWWebView* webView =
      [[CRWWebView alloc] initWithFrame:CGRectMake(0, 0, 800, 1000)];
  webView.autoresizingMask =
      UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
  UIScrollView* scrollView = [[UIScrollView alloc] init];
  [webView addSubview:scrollView];
  id mockWebView = OCMPartialMock(webView);

  CRWWebViewContentView* contentView = [[CRWWebViewContentView alloc]
      initWithWebView:webView
           scrollView:scrollView
      fullscreenState:CrFullscreenState::kNotInFullScreen];
  contentView.webViewResizingType = WebViewResizingType::kContentInset;

  UIWindow* window = [[UIWindow alloc] init];
  [window addSubview:contentView];
  contentView.frame = CGRectMake(0, 0, 800, 1000);
  [contentView layoutIfNeeded];

  id mockContentView = OCMPartialMock(contentView);
  const UIEdgeInsets safeArea = UIEdgeInsetsMake(0, 25, 0, 35);
  OCMStub([mockContentView safeAreaInsets]).andReturn(safeArea);

  const UIEdgeInsets minInset = UIEdgeInsetsMake(10, 5, 10, 5);
  const UIEdgeInsets maxInset = UIEdgeInsetsMake(50, 10, 50, 10);
  const UIEdgeInsets expectedMinInset = UIEdgeInsetsMake(10, 25, 10, 35);
  const UIEdgeInsets expectedMaxInset = UIEdgeInsetsMake(50, 25, 50, 35);

  OCMExpect([mockWebView setMinimumViewportInset:expectedMinInset
                            maximumViewportInset:expectedMaxInset]);
  [mockContentView setMinimumViewportInset:minInset
                      maximumViewportInset:maxInset];
  EXPECT_OCMOCK_VERIFY(mockWebView);
}

// Tests that the web view frame is adjusted for safe area insets in kFrame mode
// when obscured insets are non-zero.
TEST_F(CRWWebViewContentViewTest, FrameAdjustedForSafeAreaInFrameMode) {
  CRWWebView* webView = [[CRWWebView alloc] init];
  UIScrollView* scrollView = [[UIScrollView alloc] init];
  [webView addSubview:scrollView];
  CRWWebViewContentView* contentView = [[CRWWebViewContentView alloc]
      initWithWebView:webView
           scrollView:scrollView
      fullscreenState:CrFullscreenState::kNotInFullScreen];
  contentView.webViewResizingType = WebViewResizingType::kFrame;
  contentView.frame = CGRectMake(0, 0, 800, 600);

  id mockContentView = OCMPartialMock(contentView);
  const UIEdgeInsets safeArea = UIEdgeInsetsMake(0, 20, 0, 30);
  OCMStub([mockContentView safeAreaInsets]).andReturn(safeArea);

  const UIEdgeInsets obscuredInsets = UIEdgeInsetsMake(50, 5, 0, 5);
  [mockContentView setObscuredInsets:obscuredInsets];

  // Frame should be inset by top: 50, left: 20, bottom: 0, right: 30.
  const CGRect expectedFrame = CGRectMake(20, 50, 750, 550);
  EXPECT_TRUE(CGRectEqualToRect(expectedFrame, webView.frame));
}

// Test that calling `setMinimumViewportInset:maximumViewportInset:` repeatedly
// with identical effective insets only forwards to the underlying web view
// once.
TEST_F(CRWWebViewContentViewTest, ViewportInsetsDeduplicatedWhenUnchanged) {
  CRWWebView* webView =
      [[CRWWebView alloc] initWithFrame:CGRectMake(0, 0, 800, 1000)];
  webView.autoresizingMask =
      UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
  UIScrollView* scrollView = [[UIScrollView alloc] init];
  [webView addSubview:scrollView];
  id mockWebView = OCMPartialMock(webView);

  CRWWebViewContentView* contentView = [[CRWWebViewContentView alloc]
      initWithWebView:webView
           scrollView:scrollView
      fullscreenState:CrFullscreenState::kNotInFullScreen];
  contentView.webViewResizingType = WebViewResizingType::kContentInset;

  UIWindow* window = [[UIWindow alloc] init];
  [window addSubview:contentView];
  contentView.frame = CGRectMake(0, 0, 800, 1000);
  [contentView layoutIfNeeded];

  const UIEdgeInsets minInset = UIEdgeInsetsMake(20, 0, 0, 0);
  const UIEdgeInsets maxInset = UIEdgeInsetsMake(70, 0, 50, 0);

  __block int insetCallCount = 0;
  [[[[mockWebView stub] andDo:^(NSInvocation* invocation) {
    insetCallCount++;
  }] andForwardToRealObject] setMinimumViewportInset:minInset
                                maximumViewportInset:maxInset];

  [contentView setMinimumViewportInset:minInset maximumViewportInset:maxInset];
  EXPECT_EQ(1, insetCallCount);

  // Calling again with identical insets should be a no-op.
  [contentView setMinimumViewportInset:minInset maximumViewportInset:maxInset];
  EXPECT_EQ(1, insetCallCount);
}

// Tests that a bounds size change with unchanged viewport insets (e.g. iPad
// rotation) re-notifies `viewportInsetsDidChangeWithMinInset:maxInset:` on
// layout without re-applying the insets to the underlying web view.
TEST_F(CRWWebViewContentViewTest,
       ViewportInsetsDidChangeNotifiedWhenBoundsSizeChanges) {
  const CGRect kPortraitFrame = CGRectMake(0, 0, 800, 1000);
  const CGRect kLandscapeFrame = CGRectMake(0, 0, 1000, 800);
  const UIEdgeInsets kMinInset = UIEdgeInsetsMake(20, 0, 0, 0);
  const UIEdgeInsets kMaxInset = UIEdgeInsetsMake(70, 0, 50, 0);

  CRWWebView* webView = [[CRWWebView alloc] initWithFrame:kPortraitFrame];
  webView.autoresizingMask =
      UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
  UIScrollView* scrollView = [[UIScrollView alloc] init];
  [webView addSubview:scrollView];
  id mockWebView = OCMPartialMock(webView);

  CRWWebViewContentView* contentView = [[CRWWebViewContentView alloc]
      initWithWebView:webView
           scrollView:scrollView
      fullscreenState:CrFullscreenState::kNotInFullScreen];
  contentView.webViewResizingType = WebViewResizingType::kContentInset;

  UIWindow* window = [[UIWindow alloc] init];
  [window addSubview:contentView];
  contentView.frame = kPortraitFrame;
  [contentView layoutIfNeeded];

  id mockContentView = OCMPartialMock(contentView);
  __block int insetCallCount = 0;
  [[[[mockWebView stub] andDo:^(NSInvocation* invocation) {
    insetCallCount++;
  }] andForwardToRealObject] setMinimumViewportInset:kMinInset
                                maximumViewportInset:kMaxInset];
  __block int notifyCallCount = 0;
  __block CGSize notifiedBoundsSize = CGSizeZero;
  __weak CRWWebViewContentView* weakContentView = contentView;
  [[[mockContentView stub] andDo:^(NSInvocation* invocation) {
    notifyCallCount++;
    notifiedBoundsSize = weakContentView.bounds.size;
  }] viewportInsetsDidChangeWithMinInset:kMinInset maxInset:kMaxInset];

  [mockContentView setMinimumViewportInset:kMinInset
                      maximumViewportInset:kMaxInset];
  EXPECT_EQ(1, insetCallCount);
  EXPECT_EQ(1, notifyCallCount);
  EXPECT_TRUE(CGSizeEqualToSize(kPortraitFrame.size, notifiedBoundsSize));

  // A layout pass without a bounds size change should not re-notify.
  [contentView setNeedsLayout];
  [contentView layoutIfNeeded];
  EXPECT_EQ(1, notifyCallCount);

  contentView.frame = kLandscapeFrame;
  [contentView layoutIfNeeded];
  EXPECT_EQ(1, insetCallCount);
  EXPECT_EQ(2, notifyCallCount);
  EXPECT_TRUE(CGSizeEqualToSize(kLandscapeFrame.size, notifiedBoundsSize));
}

// Tests that `safeAreaInsetsDidChange` re-applies viewport insets and scroll
// view `contentInset` when safe area insets are propagated after initial setup.
TEST_F(CRWWebViewContentViewTest,
       SafeAreaInsetsDidChangeUpdatesViewportAndContentInsets) {
  if (!@available(iOS 26, *)) {
    GTEST_SKIP() << "kContentInset mode is only supported on iOS 26+";
  }
  CRWWebView* webView =
      [[CRWWebView alloc] initWithFrame:CGRectMake(0, 0, 800, 1000)];
  webView.autoresizingMask =
      UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
  UIScrollView* scrollView = [[UIScrollView alloc] init];
  [webView addSubview:scrollView];
  id mockWebView = OCMPartialMock(webView);

  CRWWebViewContentView* contentView = [[CRWWebViewContentView alloc]
      initWithWebView:webView
           scrollView:scrollView
      fullscreenState:CrFullscreenState::kNotInFullScreen];
  contentView.webViewResizingType = WebViewResizingType::kContentInset;

  UIWindow* window = [[UIWindow alloc] init];
  [window addSubview:contentView];
  contentView.frame = CGRectMake(0, 0, 800, 1000);
  [contentView layoutIfNeeded];

  id mockContentView = OCMPartialMock(contentView);
  __block UIEdgeInsets currentSafeArea = UIEdgeInsetsZero;
  OCMStub([mockContentView safeAreaInsets]).andDo(^(NSInvocation* invocation) {
    [invocation setReturnValue:&currentSafeArea];
  });

  const UIEdgeInsets minInset = UIEdgeInsetsMake(20, 0, 0, 0);
  const UIEdgeInsets maxInset = UIEdgeInsetsMake(70, 0, 50, 0);
  const UIEdgeInsets obscuredInsets = UIEdgeInsetsMake(70, 0, 50, 0);

  [[[mockWebView expect] andForwardToRealObject]
      setMinimumViewportInset:minInset
         maximumViewportInset:maxInset];
  [mockContentView setMinimumViewportInset:minInset
                      maximumViewportInset:maxInset];
  [mockContentView setObscuredInsets:obscuredInsets];
  EXPECT_OCMOCK_VERIFY(mockWebView);
  EXPECT_TRUE(
      UIEdgeInsetsEqualToEdgeInsets(obscuredInsets, scrollView.contentInset));

  // Simulate UIKit propagating non-zero horizontal `safeAreaInsets` after the
  // content view is attached to the hierarchy.
  currentSafeArea = UIEdgeInsetsMake(0, 62, 21, 62);
  const UIEdgeInsets expectedMinInset = UIEdgeInsetsMake(20, 62, 0, 62);
  const UIEdgeInsets expectedMaxInset = UIEdgeInsetsMake(70, 62, 50, 62);
  const UIEdgeInsets expectedContentInset = UIEdgeInsetsMake(70, 62, 50, 62);

  [[[mockWebView expect] andForwardToRealObject]
      setMinimumViewportInset:expectedMinInset
         maximumViewportInset:expectedMaxInset];
  [mockContentView safeAreaInsetsDidChange];
  EXPECT_OCMOCK_VERIFY(mockWebView);
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(expectedContentInset,
                                            scrollView.contentInset));
}

// Tests that `kContentInset` mode disables automatic scroll indicator inset
// adjustments and applies `obscuredInsets` expanded for `safeAreaInsets` to
// both vertical and horizontal scroll indicator insets.
TEST_F(CRWWebViewContentViewTest,
       ContentInsetModeUpdatesScrollIndicatorInsets) {
  CRWWebView* web_view = [[CRWWebView alloc] init];
  UIScrollView* scroll_view = [[UIScrollView alloc] init];
  [web_view addSubview:scroll_view];
  CRWWebViewContentView* content_view = [[CRWWebViewContentView alloc]
      initWithWebView:web_view
           scrollView:scroll_view
      fullscreenState:CrFullscreenState::kNotInFullScreen];
  content_view.webViewResizingType = WebViewResizingType::kContentInset;

  id mock_content_view = OCMPartialMock(content_view);
  __block UIEdgeInsets current_safe_area = UIEdgeInsetsZero;
  OCMStub([mock_content_view safeAreaInsets])
      .andDo(^(NSInvocation* invocation) {
        [invocation setReturnValue:&current_safe_area];
      });

  const UIEdgeInsets kInitialObscuredInsets = UIEdgeInsetsMake(70, 0, 50, 84);
  content_view.obscuredInsets = kInitialObscuredInsets;
  EXPECT_FALSE(scroll_view.automaticallyAdjustsScrollIndicatorInsets);
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(
      kInitialObscuredInsets, scroll_view.verticalScrollIndicatorInsets));
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(
      kInitialObscuredInsets, scroll_view.horizontalScrollIndicatorInsets));

  current_safe_area = UIEdgeInsetsMake(20, 62, 21, 0);
  [content_view safeAreaInsetsDidChange];
  const UIEdgeInsets kSafeAreaAdjustedInsets = UIEdgeInsetsMake(70, 62, 50, 84);
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(
      kSafeAreaAdjustedInsets, scroll_view.verticalScrollIndicatorInsets));
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(
      kSafeAreaAdjustedInsets, scroll_view.horizontalScrollIndicatorInsets));

  current_safe_area = UIEdgeInsetsZero;
  const UIEdgeInsets kClearedHorizontalInsets = UIEdgeInsetsMake(70, 0, 50, 0);
  content_view.obscuredInsets = kClearedHorizontalInsets;
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(
      kClearedHorizontalInsets, scroll_view.verticalScrollIndicatorInsets));
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(
      kClearedHorizontalInsets, scroll_view.horizontalScrollIndicatorInsets));

  // Verify re-applying the same `obscuredInsets` restores drifted indicator
  // insets instead of returning early.
  scroll_view.verticalScrollIndicatorInsets = UIEdgeInsetsZero;
  content_view.obscuredInsets = kClearedHorizontalInsets;
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(
      kClearedHorizontalInsets, scroll_view.verticalScrollIndicatorInsets));
}

// Tests that `safeAreaInsetsDidChange` updates `webView.frame` in `kFrame`
// mode when `safeAreaInsets` changes after `obscuredInsets` was set.
TEST_F(CRWWebViewContentViewTest,
       SafeAreaInsetsDidChangeUpdatesFrameInFrameMode) {
  CRWWebView* webView = [[CRWWebView alloc] init];
  UIScrollView* scrollView = [[UIScrollView alloc] init];
  [webView addSubview:scrollView];
  CRWWebViewContentView* contentView = [[CRWWebViewContentView alloc]
      initWithWebView:webView
           scrollView:scrollView
      fullscreenState:CrFullscreenState::kNotInFullScreen];
  contentView.webViewResizingType = WebViewResizingType::kFrame;
  contentView.frame = CGRectMake(0, 0, 800, 600);

  id mockContentView = OCMPartialMock(contentView);
  __block UIEdgeInsets currentSafeArea = UIEdgeInsetsZero;
  OCMStub([mockContentView safeAreaInsets]).andDo(^(NSInvocation* invocation) {
    [invocation setReturnValue:&currentSafeArea];
  });

  const UIEdgeInsets obscuredInsets = UIEdgeInsetsMake(50, 0, 0, 0);
  [mockContentView setObscuredInsets:obscuredInsets];
  EXPECT_TRUE(CGRectEqualToRect(CGRectMake(0, 50, 800, 550), webView.frame));

  currentSafeArea = UIEdgeInsetsMake(0, 20, 0, 30);
  [mockContentView safeAreaInsetsDidChange];
  EXPECT_TRUE(CGRectEqualToRect(CGRectMake(20, 50, 750, 550), webView.frame));
}

// Tests that PDF `kFrame` mode waits for `setMinimumViewportInset:` before
// adjusting `webView.frame` and `scrollView.contentInset`, and updates
// `scrollView.contentInset` when `safeAreaInsetsDidChange` fires.
TEST_F(CRWWebViewContentViewTest,
       PdfFrameModeDefersInsetsUntilViewportInsetsSet) {
  const CGRect kContainerBounds = CGRectMake(0, 0, 800, 600);
  const CGRect kExpectedFrame = CGRectMake(0, 50, 800, 550);
  const UIEdgeInsets kMinInset = UIEdgeInsetsMake(20, 0, 0, 0);
  const UIEdgeInsets kMaxInset = UIEdgeInsetsMake(50, 0, 40, 0);
  const UIEdgeInsets kObscuredInsets = UIEdgeInsetsMake(50, 0, 40, 0);
  const UIEdgeInsets kExpectedInitialContentInset =
      UIEdgeInsetsMake(0, 0, 40, 0);
  const UIEdgeInsets kSafeArea = UIEdgeInsetsMake(0, 20, 0, 30);
  const UIEdgeInsets kExpectedSafeAreaContentInset =
      UIEdgeInsetsMake(0, 20, 40, 30);

  CRWWebView* webView = [[CRWWebView alloc] initWithFrame:kContainerBounds];
  UIScrollView* scrollView = [[UIScrollView alloc] init];
  [webView addSubview:scrollView];
  CRWWebViewContentView* contentView = [[CRWWebViewContentView alloc]
      initWithWebView:webView
           scrollView:scrollView
      fullscreenState:CrFullscreenState::kNotInFullScreen];
  contentView.webViewResizingType = WebViewResizingType::kFrame;
  contentView.frame = kContainerBounds;
  contentView.mimeType = @"application/pdf";

  id mockContentView = OCMPartialMock(contentView);
  __block UIEdgeInsets currentSafeArea = UIEdgeInsetsZero;
  OCMStub([mockContentView safeAreaInsets]).andDo(^(NSInvocation* invocation) {
    [invocation setReturnValue:&currentSafeArea];
  });

  // Calling `setObscuredInsets:` before `setMinimumViewportInset:` caches
  // `obscuredInsets` without applying partial PDF adjustments.
  [mockContentView setObscuredInsets:kObscuredInsets];
  EXPECT_TRUE(CGRectEqualToRect(kContainerBounds, webView.frame));
  EXPECT_TRUE(
      UIEdgeInsetsEqualToEdgeInsets(UIEdgeInsetsZero, scrollView.contentInset));

  // Once `setMinimumViewportInset:maximumViewportInset:` is called, both the
  // frame and reduced PDF `contentInset` are applied.
  [mockContentView setMinimumViewportInset:kMinInset
                      maximumViewportInset:kMaxInset];
  EXPECT_TRUE(CGRectEqualToRect(kExpectedFrame, webView.frame));
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(kExpectedInitialContentInset,
                                            scrollView.contentInset));

  // Propagating `safeAreaInsets` updates the horizontal PDF `contentInset`.
  currentSafeArea = kSafeArea;
  [mockContentView safeAreaInsetsDidChange];
  EXPECT_TRUE(CGRectEqualToRect(kExpectedFrame, webView.frame));
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(kExpectedSafeAreaContentInset,
                                            scrollView.contentInset));
}

// Tests that `accessibilityElements` exposes `webView` and `accessibilityFrame`
// lazily computes the inset visible area in screen coordinates.
TEST_F(CRWWebViewContentViewTest, AccessibilityFrameReflectsVisibleArea) {
  const CGRect kBounds = CGRectMake(0, 0, 800, 600);
  UIWindow* window = [[UIWindow alloc] initWithFrame:kBounds];
  CRWWebView* webView = [[CRWWebView alloc] initWithFrame:kBounds];
  UIScrollView* scrollView = [[UIScrollView alloc] init];
  [webView addSubview:scrollView];
  CRWWebViewContentView* contentView = [[CRWWebViewContentView alloc]
      initWithWebView:webView
           scrollView:scrollView
      fullscreenState:CrFullscreenState::kNotInFullScreen];
  contentView.frame = kBounds;
  [window addSubview:contentView];

  EXPECT_TRUE([@[ webView ] isEqualToArray:contentView.accessibilityElements]);

  // Positive `contentInset` shrinks the visible area.
  scrollView.contentInset = UIEdgeInsetsMake(94, 0, 44, 0);
  EXPECT_TRUE(CGRectEqualToRect(UIAccessibilityConvertFrameToScreenCoordinates(
                                    CGRectMake(0, 94, 800, 462), contentView),
                                contentView.accessibilityFrame));

  // Offset `webView.frame` with negative top `contentInset` (e.g. PDF mode).
  webView.frame = CGRectMake(0, 100, 800, 500);
  scrollView.contentInset = UIEdgeInsetsMake(-30, 0, 50, 0);
  EXPECT_TRUE(CGRectEqualToRect(UIAccessibilityConvertFrameToScreenCoordinates(
                                    CGRectMake(0, 70, 800, 480), contentView),
                                contentView.accessibilityFrame));

  // Empty `webView.frame` with non-zero insets yields `CGRectZero`.
  webView.frame = CGRectZero;
  scrollView.contentInset = UIEdgeInsetsMake(94, 0, 44, 0);
  EXPECT_TRUE(CGRectEqualToRect(CGRectZero, contentView.accessibilityFrame));
}

// Tests that `viewportFitCover` suppresses horizontal `safeAreaInsets`
// expansion in `kContentInset` mode while preserving explicit horizontal
// obscured insets, and re-applies insets immediately when toggled.
TEST_F(CRWWebViewContentViewTest,
       ViewportFitCoverIgnoresHorizontalSafeAreaInContentInsetMode) {
  const UIEdgeInsets kObscuredInsets = UIEdgeInsetsMake(12, 8, 16, 40);
  const UIEdgeInsets kMinInset = UIEdgeInsetsMake(10, 5, 10, 40);
  const UIEdgeInsets kMaxInset = UIEdgeInsetsMake(50, 10, 50, 40);
  const UIEdgeInsets kExpandedObscured = UIEdgeInsetsMake(12, 25, 16, 40);
  const UIEdgeInsets kExpandedMin = UIEdgeInsetsMake(10, 25, 10, 40);
  const UIEdgeInsets kExpandedMax = UIEdgeInsetsMake(50, 25, 50, 40);

  CRWWebViewContentView* content_view = CreateContentView(
      WebViewResizingType::kContentInset, CGRectMake(0, 0, 800, 1000),
      UIEdgeInsetsMake(0, 25, 0, 35));

  [content_view setMinimumViewportInset:kMinInset
                   maximumViewportInset:kMaxInset];
  content_view.obscuredInsets = kObscuredInsets;

  ASSERT_TRUE(UIEdgeInsetsEqualToEdgeInsets(kExpandedMin,
                                            web_view_.minimumViewportInset));
  ASSERT_TRUE(UIEdgeInsetsEqualToEdgeInsets(kExpandedMax,
                                            web_view_.maximumViewportInset));
  ASSERT_TRUE(UIEdgeInsetsEqualToEdgeInsets(kExpandedObscured,
                                            scroll_view_.contentInset));

  content_view.viewportFitCover = YES;
  EXPECT_TRUE(
      UIEdgeInsetsEqualToEdgeInsets(kMinInset, web_view_.minimumViewportInset));
  EXPECT_TRUE(
      UIEdgeInsetsEqualToEdgeInsets(kMaxInset, web_view_.maximumViewportInset));
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(kObscuredInsets,
                                            scroll_view_.contentInset));
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(
      kObscuredInsets, scroll_view_.verticalScrollIndicatorInsets));
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(
      kObscuredInsets, scroll_view_.horizontalScrollIndicatorInsets));

  // Subsequent safe area updates remain ignored while `viewportFitCover` is
  // YES.
  [content_view safeAreaInsetsDidChange];
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(kObscuredInsets,
                                            scroll_view_.contentInset));

  content_view.viewportFitCover = NO;
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(kExpandedMin,
                                            web_view_.minimumViewportInset));
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(kExpandedMax,
                                            web_view_.maximumViewportInset));
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(kExpandedObscured,
                                            scroll_view_.contentInset));
}

// Tests that toggling `viewportFitCover` in `kContentInset` mode updates
// horizontal safe area insets even when `obscuredInsets` was only ever set to
// `UIEdgeInsetsZero` (including when initially set while `viewportFitCover` is
// already YES).
TEST_F(CRWWebViewContentViewTest,
       ViewportFitCoverUpdatesSafeAreaWhenObscuredInsetsZero) {
  const UIEdgeInsets kSafeArea = UIEdgeInsetsMake(0, 62, 0, 62);
  CRWWebViewContentView* content_view =
      CreateContentView(WebViewResizingType::kContentInset,
                        CGRectMake(0, 0, 800, 400), kSafeArea);

  content_view.viewportFitCover = YES;
  content_view.obscuredInsets = UIEdgeInsetsZero;
  ASSERT_TRUE(UIEdgeInsetsEqualToEdgeInsets(UIEdgeInsetsZero,
                                            scroll_view_.contentInset));

  content_view.viewportFitCover = NO;
  EXPECT_TRUE(
      UIEdgeInsetsEqualToEdgeInsets(kSafeArea, scroll_view_.contentInset));

  content_view.viewportFitCover = YES;
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(UIEdgeInsetsZero,
                                            scroll_view_.contentInset));
}

// Tests that `viewportFitCover` suppresses horizontal `safeAreaInsets`
// expansion of `webView.frame` in `kFrame` mode while preserving explicit
// horizontal obscured insets, and updates immediately when toggled.
TEST_F(CRWWebViewContentViewTest,
       ViewportFitCoverIgnoresHorizontalSafeAreaInFrameMode) {
  CRWWebViewContentView* content_view =
      CreateContentView(WebViewResizingType::kFrame, CGRectMake(0, 0, 800, 600),
                        UIEdgeInsetsMake(0, 20, 0, 30));

  content_view.obscuredInsets = UIEdgeInsetsMake(50, 5, 0, 40);
  ASSERT_TRUE(CGRectEqualToRect(CGRectMake(20, 50, 740, 550), web_view_.frame));

  content_view.viewportFitCover = YES;
  EXPECT_TRUE(CGRectEqualToRect(CGRectMake(5, 50, 755, 550), web_view_.frame));

  content_view.viewportFitCover = NO;
  EXPECT_TRUE(CGRectEqualToRect(CGRectMake(20, 50, 740, 550), web_view_.frame));
}

}  // namespace
