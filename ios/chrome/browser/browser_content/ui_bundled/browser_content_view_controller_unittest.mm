// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/browser_content/ui_bundled/browser_content_view_controller.h"

#import "testing/platform_test.h"

// Fixture for BrowserContentViewController testing.
class BrowserContentViewControllerTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();

    view_controller_ = [[BrowserContentViewController alloc] init];
    ASSERT_TRUE(view_controller_);
    content_view_ = [[UIView alloc] init];
    ASSERT_TRUE(content_view_);
    content_view_controller_ = [[UIViewController alloc] init];
    ASSERT_TRUE(content_view_controller_);
  }
  BrowserContentViewController* view_controller_;
  UIView* content_view_;
  UIViewController* content_view_controller_;
};

// Tests adding a new content view when BrowserContentViewController does not
// currently have a content view.
TEST_F(BrowserContentViewControllerTest, AddingContentView) {
  ASSERT_FALSE([content_view_ superview]);

  view_controller_.contentView = content_view_;
  EXPECT_EQ(view_controller_.view, content_view_.superview);
}

// Tests adding a new content view when BrowserContentViewController does not
// currently have a content view controller.
TEST_F(BrowserContentViewControllerTest, AddingContentViewController) {
  ASSERT_FALSE([content_view_controller_.view superview]);

  view_controller_.contentViewController = content_view_controller_;
  EXPECT_EQ(view_controller_.view, content_view_controller_.view.superview);
}

// Tests removing previously added content view.
TEST_F(BrowserContentViewControllerTest, RemovingContentView) {
  view_controller_.contentView = content_view_;
  ASSERT_EQ(view_controller_.view, content_view_.superview);

  view_controller_.contentView = nil;
  EXPECT_FALSE([content_view_ superview]);
}

// Tests removing previously added content view controller.
TEST_F(BrowserContentViewControllerTest, RemovingContentViewController) {
  view_controller_.contentViewController = content_view_controller_;
  ASSERT_EQ(view_controller_.view, content_view_controller_.view.superview);

  view_controller_.contentViewController = nil;
  EXPECT_FALSE([content_view_controller_.view superview]);
}

// Tests adding a new content view when BrowserContentViewController already
// has a content view.
TEST_F(BrowserContentViewControllerTest, ReplacingContentView) {
  view_controller_.contentView = content_view_;
  ASSERT_EQ(view_controller_.view, content_view_.superview);

  UIView* content_view2 = [[UIView alloc] init];
  view_controller_.contentView = content_view2;
  EXPECT_FALSE([content_view_ superview]);
  EXPECT_EQ(view_controller_.view, content_view2.superview);
}

// Tests that BrowserContentViewController contentViews and
// contentViewControllers are always added at index zero, with the
// contentViewControllers above the contentView.
TEST_F(BrowserContentViewControllerTest, ContentViewIndex) {
  view_controller_.contentView = content_view_;
  ASSERT_EQ(view_controller_.view, content_view_.superview);

  [view_controller_.view addSubview:[[UIView alloc] init]];

  UIView* content_view2 = [[UIView alloc] init];
  view_controller_.contentView = content_view2;
  EXPECT_EQ([view_controller_.view.subviews indexOfObject:content_view2],
            static_cast<NSUInteger>(0));

  UIViewController* content_view_controller2 = [[UIViewController alloc] init];
  view_controller_.contentViewController = content_view_controller2;
  EXPECT_EQ([view_controller_.view.subviews
                indexOfObject:content_view_controller2.view],
            static_cast<NSUInteger>(1));
}

// Tests adding a new content view controller when
// BrowserContentViewController already has a content view or a content view
// controller.
TEST_F(BrowserContentViewControllerTest, ReplacingContentViewController) {
  view_controller_.contentView = content_view_;
  ASSERT_EQ(view_controller_.view, content_view_.superview);

  UIViewController* content_view_controller2 = [[UIViewController alloc] init];
  view_controller_.contentViewController = content_view_controller2;
  EXPECT_TRUE([content_view_ superview]);
  EXPECT_EQ(view_controller_.view, content_view_controller2.view.superview);

  UIView* content_view2 = [[UIView alloc] init];
  view_controller_.contentView = content_view2;
  EXPECT_FALSE([content_view_ superview]);
  EXPECT_FALSE([content_view_controller2.view superview]);
  EXPECT_EQ(view_controller_.view, content_view2.superview);
}

// Tests that Reader Mode and its blur overlay are inserted above web content
// (`contentView` and `contentViewController`) and remain below overlays
// (watermark, `contentBlockingView`, and
// `webContentsOverlayContainerViewController`).
TEST_F(BrowserContentViewControllerTest,
       ReaderModeViewsRemainBelowOverlayViews) {
  UIView* watermark_overlay_view = [[UIView alloc] init];
  [view_controller_.view addSubview:watermark_overlay_view];

  UIViewController* web_contents_overlay_view_controller =
      [[UIViewController alloc] init];
  [view_controller_
      addChildViewController:web_contents_overlay_view_controller];
  [view_controller_.view addSubview:web_contents_overlay_view_controller.view];
  [web_contents_overlay_view_controller
      didMoveToParentViewController:view_controller_];
  view_controller_.webContentsOverlayContainerViewController =
      web_contents_overlay_view_controller;

  view_controller_.contentView = content_view_;
  view_controller_.contentViewController = content_view_controller_;
  [view_controller_ setContentBlocked:YES];

  UIViewController* blur_view_controller = [[UIViewController alloc] init];
  view_controller_.readerModeBlurOverlayViewController = blur_view_controller;

  UIViewController* reader_mode_view_controller =
      [[UIViewController alloc] init];
  view_controller_.readerModeViewController = reader_mode_view_controller;

  EXPECT_TRUE([view_controller_.childViewControllers
      containsObject:blur_view_controller]);
  EXPECT_TRUE([view_controller_.childViewControllers
      containsObject:reader_mode_view_controller]);

  NSArray<UIView*>* subviews = view_controller_.view.subviews;
  ASSERT_EQ(subviews.count, 7U);
  EXPECT_EQ([subviews indexOfObject:content_view_], 0U);
  EXPECT_EQ([subviews indexOfObject:content_view_controller_.view], 1U);
  EXPECT_EQ([subviews indexOfObject:blur_view_controller.view], 2U);
  EXPECT_EQ([subviews indexOfObject:reader_mode_view_controller.view], 3U);
  EXPECT_EQ([subviews indexOfObject:watermark_overlay_view], 4U);
  // Index 5 is the private `contentBlockingView`, inserted below
  // `web_contents_overlay_view_controller.view`.
  EXPECT_EQ([subviews indexOfObject:web_contents_overlay_view_controller.view],
            6U);

  view_controller_.readerModeBlurOverlayViewController = nil;
  view_controller_.readerModeViewController = nil;
  EXPECT_FALSE([view_controller_.childViewControllers
      containsObject:blur_view_controller]);
  EXPECT_FALSE([view_controller_.childViewControllers
      containsObject:reader_mode_view_controller]);
  EXPECT_FALSE(blur_view_controller.view.superview);
  EXPECT_FALSE(reader_mode_view_controller.view.superview);
}
