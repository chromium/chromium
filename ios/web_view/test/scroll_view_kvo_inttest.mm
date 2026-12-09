// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <ChromeWebView/ChromeWebView.h>
#import <Foundation/Foundation.h>

#import "base/test/ios/wait_util.h"
#import "ios/web_view/test/observer.h"
#import "ios/web_view/test/web_view_inttest_base.h"
#import "ios/web_view/test/web_view_test_util.h"
#import "testing/gtest_mac.h"

namespace ios_web_view {

// Tests that the KVO compliant properties of UIScrollView correctly report
// changes.
typedef ios_web_view::WebViewInttestBase ScrollViewKvoTest;

// Tests that UIScrollView correctly reports |contentOffset| state.
TEST_F(ScrollViewKvoTest, contentOffset) {
  UIScrollView* scroll_view = web_view_.scrollView;
  ASSERT_TRUE(scroll_view);
  Observer* offset_observer = [[Observer alloc] init];
  [offset_observer setObservedObject:scroll_view keyPath:@"contentOffset"];
  Observer* size_observer = [[Observer alloc] init];
  [size_observer setObservedObject:scroll_view keyPath:@"contentSize"];

  // A page must be loaded before changing |contentOffset|. Otherwise the change
  // is ignored because the underlying UIScrollView hasn't been created.
  NSURL* blank_url = [NSURL URLWithString:@"about:blank"];
  ASSERT_TRUE(blank_url);
  [web_view_ loadRequest:[NSURLRequest requestWithURL:blank_url]];
  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^bool {
        return size_observer.lastValue;
      }));

  web_view_.scrollView.contentOffset = CGPointMake(10, 20);
  EXPECT_NSEQ([NSValue valueWithCGPoint:CGPointMake(10, 20)],
              offset_observer.lastValue);

  [web_view_.scrollView setContentOffset:CGPointMake(30, 40) animated:YES];
  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^{
        return static_cast<bool>([offset_observer.lastValue
            isEqual:[NSValue valueWithCGPoint:CGPointMake(30, 40)]]);
      }));
}

}  // namespace ios_web_view
