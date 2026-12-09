// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/public/test/javascript_test.h"
#import "ios/web/public/test/js_test_util.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"

namespace {

NSString* const kGetChildTokenForElement =
    @"__gCrWeb.getRegisteredApi('frame_tree_utils_tests')"
    @".getFunction('getChildTokenForElement')";

}  // namespace

// Test fixture for frame_tree_utils.ts.
class FrameTreeUtilsJavaScriptTest : public web::JavascriptTest {
 protected:
  void SetUp() override {
    JavascriptTest::SetUp();
    AddUserScript(@"frame_tree_utils_test_api");
    ASSERT_TRUE(LoadHtml(@"<html><body><iframe id='registered'></iframe>"
                         @"<iframe id='unregistered'></iframe></body></html>"));
  }

  // Initializes the registered children map on `window` with the `#registered`
  // iframe mapped to `child_token_1`.
  void RegisterChildIframe() {
    web::test::ExecuteJavaScriptInWebView(
        web_view(),
        @"const iframe = document.getElementById('registered');"
        @"const map = new Map();"
        @"map.set('child_token_1', {"
        @"  window: new WeakRef(iframe.contentWindow),"
        @"  element: new WeakRef(iframe),"
        @"});"
        @"window[Symbol.for('__gCrWebRegisteredChildren')] = map; void 0;");
  }
};

// Tests that getChildTokenForElement returns null when the registered children
// map has not been initialized on `window`.
TEST_F(FrameTreeUtilsJavaScriptTest, ReturnsNullWithoutRegisteredChildrenMap) {
  id result = web::test::ExecuteJavaScript(
      web_view(),
      [kGetChildTokenForElement
          stringByAppendingString:@"(document.getElementById('registered'))"]);
  EXPECT_NSEQ([NSNull null], result);
}

// Tests that getChildTokenForElement returns the token for a registered iframe.
TEST_F(FrameTreeUtilsJavaScriptTest, ReturnsTokenForRegisteredIframe) {
  RegisterChildIframe();

  id result = web::test::ExecuteJavaScript(
      web_view(),
      [kGetChildTokenForElement
          stringByAppendingString:@"(document.getElementById('registered'))"]);
  EXPECT_NSEQ(@"child_token_1", result);
}

// Tests that getChildTokenForElement returns null for an unregistered iframe.
TEST_F(FrameTreeUtilsJavaScriptTest, ReturnsNullForUnregisteredIframe) {
  RegisterChildIframe();

  id result = web::test::ExecuteJavaScript(
      web_view(), [kGetChildTokenForElement
                      stringByAppendingString:
                          @"(document.getElementById('unregistered'))"]);
  EXPECT_NSEQ([NSNull null], result);
}

// Tests that getChildTokenForElement returns null for a detached iframe.
TEST_F(FrameTreeUtilsJavaScriptTest, ReturnsNullForDetachedIframe) {
  RegisterChildIframe();

  id result = web::test::ExecuteJavaScript(
      web_view(),
      [kGetChildTokenForElement
          stringByAppendingString:@"(document.createElement('iframe'))"]);
  EXPECT_NSEQ([NSNull null], result);
}
