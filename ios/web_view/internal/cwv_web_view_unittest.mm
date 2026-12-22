// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <WebKit/WebKit.h>

#import <cmath>
#import <memory>

#import "base/apple/foundation_util.h"
#import "base/test/ios/wait_util.h"
#import "ios/web/common/crw_input_view_provider.h"
#import "ios/web/common/uikit_ui_util.h"
#import "ios/web/public/test/scoped_testing_web_client.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/web_client.h"
#import "ios/web_view/internal/browser_state_keyed_service_factories.h"
#import "ios/web_view/internal/cwv_web_view_configuration_internal.h"
#import "ios/web_view/internal/cwv_web_view_internal.h"
#import "ios/web_view/internal/web_view_browser_state.h"
#import "ios/web_view/public/cwv_back_forward_list.h"
#import "ios/web_view/public/cwv_back_forward_list_item.h"
#import "ios/web_view/test/test_with_locale_and_resources.h"
#import "ios/web_view/test/web_view_test_util.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"

using base::test::ios::kWaitForPageLoadTimeout;
using base::test::ios::WaitUntilConditionOrTimeout;

namespace ios_web_view {

namespace {

// Loads `url_string` in `web_view`, failing if `url_string` is not a valid URL.
[[nodiscard]] bool LoadUrlString(CWVWebView* web_view, NSString* url_string) {
  NSURL* url = [NSURL URLWithString:url_string];
  EXPECT_TRUE(url);
  return url && test::LoadUrl(web_view, url);
}

// Returns the first WKWebView found in the view hierarchy of `view`.
WKWebView* FindWKWebView(UIView* view) {
  if (WKWebView* web_view = base::apple::ObjCCast<WKWebView>(view)) {
    return web_view;
  }
  for (UIView* subview in view.subviews) {
    WKWebView* web_view = FindWKWebView(subview);
    if (web_view) {
      return web_view;
    }
  }
  return nil;
}

}  // namespace

class CWVWebViewTest : public TestWithLocaleAndResources {
 public:
  void SetUp() override {
    TestWithLocaleAndResources::SetUp();

    configuration_ = [[CWVWebViewConfiguration alloc]
        initWithBrowserState:std::make_unique<WebViewBrowserState>(
                                 /*off_the_record=*/false)];
  }

  void TearDown() override {
    // The BrowserState owned by `configuration_` cannot outlive the
    // `task_environment_` or it will DCHECK.
    [configuration_ shutDown];
    configuration_ = nil;

    TestWithLocaleAndResources::TearDown();
  }

  CWVWebView* CreateWebView() {
    CGRect frame = CGRectMake(0, 0, 1, 1);
    CWVWebView* web_view = [[CWVWebView alloc] initWithFrame:frame
                                               configuration:configuration_];

    // The WKWebView must be present in the view hierarchy in order to prevent
    // WebKit optimizations which may pause internal parts of the web view
    // without notice. Work around this by adding the view directly.
    UIViewController* view_controller = [GetAnyKeyWindow() rootViewController];
    [view_controller.view addSubview:web_view];

    return web_view;
  }

 protected:
  CWVWebViewTest() : web_client_(std::make_unique<web::WebClient>()) {
    EnsureBrowserStateKeyedServiceFactoriesBuilt();
  }

  web::WebTaskEnvironment task_environment_;
  web::ScopedTestingWebClient web_client_;
  CWVWebViewConfiguration* configuration_;
};

// Test CWVWebView's inputAccessoryView controls whether or not the overriding
// behavior is enabled.
TEST_F(CWVWebViewTest, InputAccessoryView) {
  CWVWebView* web_view = CreateWebView();

  EXPECT_FALSE(web_view.inputAccessoryView);
  EXPECT_FALSE([web_view webStateInputViewProvider:nil]);

  UIView* input_accessory_view = [[UIView alloc] initWithFrame:web_view.frame];
  web_view.inputAccessoryView = input_accessory_view;
  EXPECT_EQ(web_view, [web_view webStateInputViewProvider:nil]);
}

// Tests that -prewarm does not add a back/forward list item, so the first page
// loaded afterwards is the first item.
TEST_F(CWVWebViewTest, Prewarm) {
  CWVWebView* web_view = CreateWebView();

  [web_view prewarm];
  EXPECT_FALSE(web_view.canGoBack);
  EXPECT_FALSE(web_view.canGoForward);
  EXPECT_FALSE(web_view.loading);
  EXPECT_FALSE(web_view.visibleURL);
  EXPECT_FALSE(web_view.backForwardList.currentItem);
  EXPECT_EQ(0U, web_view.backForwardList.backList.count);
  EXPECT_EQ(0U, web_view.backForwardList.forwardList.count);

  NSURL* url = [NSURL URLWithString:@"about:blank"];
  ASSERT_TRUE(test::LoadUrl(web_view, url));
  EXPECT_FALSE(web_view.canGoBack);
  EXPECT_NSEQ(url, web_view.backForwardList.currentItem.URL);
  EXPECT_EQ(0U, web_view.backForwardList.backList.count);
  EXPECT_EQ(0U, web_view.backForwardList.forwardList.count);
}

// Tests that calling -prewarm more than once is safe.
TEST_F(CWVWebViewTest, PrewarmTwice) {
  CWVWebView* web_view = CreateWebView();

  [web_view prewarm];
  [web_view prewarm];
  EXPECT_FALSE(web_view.backForwardList.currentItem);

  NSURL* url = [NSURL URLWithString:@"about:blank"];
  ASSERT_TRUE(test::LoadUrl(web_view, url));
  EXPECT_FALSE(web_view.canGoBack);
  EXPECT_NSEQ(url, web_view.backForwardList.currentItem.URL);
  EXPECT_EQ(0U, web_view.backForwardList.backList.count);
}

// Tests that -prewarm does nothing after a page has been loaded.
TEST_F(CWVWebViewTest, PrewarmAfterLoad) {
  CWVWebView* web_view = CreateWebView();

  NSURL* url = [NSURL URLWithString:@"about:newtab"];
  ASSERT_TRUE(test::LoadUrl(web_view, url));
  CWVBackForwardListItem* item = web_view.backForwardList.currentItem;
  ASSERT_TRUE(item);

  [web_view prewarm];
  EXPECT_FALSE(web_view.loading);
  EXPECT_FALSE(web_view.canGoBack);
  EXPECT_NSEQ(item, web_view.backForwardList.currentItem);
  EXPECT_NSEQ(url, web_view.lastCommittedURL);
  EXPECT_EQ(0U, web_view.backForwardList.backList.count);
  EXPECT_EQ(0U, web_view.backForwardList.forwardList.count);
}

// Tests -prewarm with a non persistent (incognito) configuration: the first
// page loaded is the only back/forward list item, and the prewarmed WKWebView
// uses a non persistent data store.
TEST_F(CWVWebViewTest, PrewarmNonPersistent) {
  CWVWebViewConfiguration* configuration = [[CWVWebViewConfiguration alloc]
      initWithBrowserState:std::make_unique<WebViewBrowserState>(
                               /*off_the_record=*/true,
                               configuration_.browserState)];
  ASSERT_FALSE(configuration.persistent);
  CWVWebView* web_view =
      [[CWVWebView alloc] initWithFrame:CGRectMake(0, 0, 1, 1)
                          configuration:configuration];
  [[GetAnyKeyWindow() rootViewController].view addSubview:web_view];

  [web_view prewarm];
  EXPECT_FALSE(web_view.backForwardList.currentItem);

  NSURL* url = [NSURL URLWithString:@"about:blank"];
  ASSERT_TRUE(test::LoadUrl(web_view, url));
  EXPECT_FALSE(web_view.canGoBack);
  EXPECT_NSEQ(url, web_view.backForwardList.currentItem.URL);
  EXPECT_EQ(0U, web_view.backForwardList.backList.count);
  EXPECT_EQ(0U, web_view.backForwardList.forwardList.count);

  WKWebView* wk_web_view = FindWKWebView(web_view);
  ASSERT_TRUE(wk_web_view);
  EXPECT_FALSE(wk_web_view.configuration.websiteDataStore.persistent);

  [web_view removeFromSuperview];
  [configuration shutDown];
}

// Tests that the restorable state of a prewarmed web view that never loaded
// anything has no history: restoring it gives an empty web view, whose first
// load is the only back/forward list item.
TEST_F(CWVWebViewTest, PrewarmEncodeDecode) {
  NSData* serialized_state = nil;
  {
    CWVWebView* web_view = CreateWebView();
    [web_view prewarm];

    NSKeyedArchiver* archiver =
        [[NSKeyedArchiver alloc] initRequiringSecureCoding:NO];
    [web_view encodeRestorableStateWithCoder:archiver];
    serialized_state = [archiver encodedData];
    ASSERT_TRUE(serialized_state);

    [web_view shutDown];
  }

  CWVWebView* web_view = CreateWebView();
  NSKeyedUnarchiver* unarchiver =
      [[NSKeyedUnarchiver alloc] initForReadingFromData:serialized_state
                                                  error:nil];
  unarchiver.requiresSecureCoding = NO;
  [web_view decodeRestorableStateWithCoder:unarchiver];
  EXPECT_FALSE(web_view.backForwardList.currentItem);
  EXPECT_FALSE(web_view.canGoBack);

  NSURL* url = [NSURL URLWithString:@"about:blank"];
  ASSERT_TRUE(test::LoadUrl(web_view, url));
  EXPECT_FALSE(web_view.canGoBack);
  EXPECT_NSEQ(url, web_view.backForwardList.currentItem.URL);
  EXPECT_EQ(0U, web_view.backForwardList.backList.count);
  EXPECT_EQ(0U, web_view.backForwardList.forwardList.count);
}

// Tests that state can be restored into a prewarmed web view (the restored
// session replaces it, with no extra back/forward list item), and that -prewarm
// does nothing on the restored web view.
TEST_F(CWVWebViewTest, PrewarmThenDecode) {
  NSData* serialized_state = nil;
  {
    CWVWebView* web_view = CreateWebView();
    ASSERT_TRUE(LoadUrlString(web_view, @"about:newtab"));
    ASSERT_TRUE(LoadUrlString(web_view, @"about:blank"));
    ASSERT_TRUE([web_view canGoBack]);

    NSKeyedArchiver* archiver =
        [[NSKeyedArchiver alloc] initRequiringSecureCoding:NO];
    [web_view encodeRestorableStateWithCoder:archiver];
    serialized_state = [archiver encodedData];
    ASSERT_TRUE(serialized_state);

    [web_view shutDown];
  }

  CWVWebView* web_view = CreateWebView();
  [web_view prewarm];

  NSKeyedUnarchiver* unarchiver =
      [[NSKeyedUnarchiver alloc] initForReadingFromData:serialized_state
                                                  error:nil];
  unarchiver.requiresSecureCoding = NO;
  [web_view decodeRestorableStateWithCoder:unarchiver];
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^bool {
    return !web_view.loading;
  }));

  NSURL* url = [NSURL URLWithString:@"about:blank"];
  EXPECT_NSEQ(url, web_view.lastCommittedURL);
  EXPECT_TRUE(web_view.canGoBack);
  EXPECT_EQ(1U, web_view.backForwardList.backList.count);
  EXPECT_EQ(0U, web_view.backForwardList.forwardList.count);

  [web_view prewarm];
  EXPECT_FALSE(web_view.loading);
  EXPECT_NSEQ(url, web_view.lastCommittedURL);
  EXPECT_EQ(1U, web_view.backForwardList.backList.count);
  EXPECT_EQ(0U, web_view.backForwardList.forwardList.count);

  [web_view shutDown];
}

// Tests CWVWebView's session serialization logic by saving and then
// restoring the WebView state (using only legacy code).
TEST_F(CWVWebViewTest, EncodeDecodeLegacy) {
  // Force the use of legacy storage.
  CWVWebView.useOptimizedSessionStorage = NO;

  NSData* serialized_state = nil;
  {
    CWVWebView* web_view = CreateWebView();

    ASSERT_TRUE(LoadUrlString(web_view, @"about:newtab"));
    ASSERT_TRUE(LoadUrlString(web_view, @"about:blank"));
    ASSERT_TRUE([web_view canGoBack]);

    NSKeyedArchiver* archiver =
        [[NSKeyedArchiver alloc] initRequiringSecureCoding:NO];
    [web_view encodeRestorableStateWithCoder:archiver];
    serialized_state = [archiver encodedData];
    ASSERT_TRUE(serialized_state);

    [web_view shutDown];
  }

  {
    // Create a new CWVWebView to restore the state into. Check that there is
    // no navigation history in it and then restore the state.
    CWVWebView* web_view = CreateWebView();
    ASSERT_FALSE([web_view canGoBack]);

    NSKeyedUnarchiver* unarchiver =
        [[NSKeyedUnarchiver alloc] initForReadingFromData:serialized_state
                                                    error:nil];
    unarchiver.requiresSecureCoding = NO;

    // Verify that the state can been restored correctly.
    [web_view decodeRestorableStateWithCoder:unarchiver];
    ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^bool {
      return !web_view.loading;
    }));

    // Verify that the state has been restored correctly.
    EXPECT_NSEQ([NSURL URLWithString:@"about:blank"],
                web_view.lastCommittedURL);
    EXPECT_NSEQ([NSURL URLWithString:@"about:blank"], web_view.visibleURL);
    EXPECT_TRUE([web_view canGoBack]);

    [web_view shutDown];
  }
}

// Tests CWVWebView's session serialization logic by saving and then
// restoring the WebView state (using only optimized code).
TEST_F(CWVWebViewTest, EncodeDecodeOptimized) {
  // Force the use of optimized storage.
  CWVWebView.useOptimizedSessionStorage = YES;

  NSData* serialized_state = nil;
  {
    CWVWebView* web_view = CreateWebView();

    ASSERT_TRUE(LoadUrlString(web_view, @"about:newtab"));
    ASSERT_TRUE(LoadUrlString(web_view, @"about:blank"));
    ASSERT_TRUE([web_view canGoBack]);

    NSKeyedArchiver* archiver =
        [[NSKeyedArchiver alloc] initRequiringSecureCoding:NO];
    [web_view encodeRestorableStateWithCoder:archiver];
    serialized_state = [archiver encodedData];
    ASSERT_TRUE(serialized_state);

    [web_view shutDown];
  }

  {
    // Create a new CWVWebView to restore the state into. Check that there is
    // no navigation history in it and then restore the state.
    CWVWebView* web_view = CreateWebView();
    ASSERT_FALSE([web_view canGoBack]);

    NSKeyedUnarchiver* unarchiver =
        [[NSKeyedUnarchiver alloc] initForReadingFromData:serialized_state
                                                    error:nil];
    unarchiver.requiresSecureCoding = NO;

    // Verify that the state can been restored correctly.
    [web_view decodeRestorableStateWithCoder:unarchiver];
    ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^bool {
      return !web_view.loading;
    }));

    // Verify that the state has been restored correctly.
    EXPECT_NSEQ([NSURL URLWithString:@"about:blank"],
                web_view.lastCommittedURL);
    EXPECT_NSEQ([NSURL URLWithString:@"about:blank"], web_view.visibleURL);
    EXPECT_TRUE([web_view canGoBack]);

    [web_view shutDown];
  }
}

// Tests CWVWebView's session serialization logic by saving and then
// restoring the WebView state (migrate legacy to optimised).
TEST_F(CWVWebViewTest, EncodeDecodeMigrateLegacyToOptimized) {
  NSData* serialized_state = nil;
  {
    // Force the use of legacy storage.
    CWVWebView.useOptimizedSessionStorage = NO;
    CWVWebView* web_view = CreateWebView();

    ASSERT_TRUE(LoadUrlString(web_view, @"about:newtab"));
    ASSERT_TRUE(LoadUrlString(web_view, @"about:blank"));
    ASSERT_TRUE([web_view canGoBack]);

    NSKeyedArchiver* archiver =
        [[NSKeyedArchiver alloc] initRequiringSecureCoding:NO];
    [web_view encodeRestorableStateWithCoder:archiver];
    serialized_state = [archiver encodedData];
    ASSERT_TRUE(serialized_state);

    [web_view shutDown];
  }

  {
    // Force the use of optimized storage.
    CWVWebView.useOptimizedSessionStorage = YES;

    // Create a new CWVWebView to restore the state into. Check that there is
    // no navigation history in it and then restore the state.
    CWVWebView* web_view = CreateWebView();
    ASSERT_FALSE([web_view canGoBack]);

    NSKeyedUnarchiver* unarchiver =
        [[NSKeyedUnarchiver alloc] initForReadingFromData:serialized_state
                                                    error:nil];
    unarchiver.requiresSecureCoding = NO;

    // Verify that the state can been restored correctly.
    [web_view decodeRestorableStateWithCoder:unarchiver];
    ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^bool {
      return !web_view.loading;
    }));

    // Verify that the state has been restored correctly.
    EXPECT_NSEQ([NSURL URLWithString:@"about:blank"],
                web_view.lastCommittedURL);
    EXPECT_NSEQ([NSURL URLWithString:@"about:blank"], web_view.visibleURL);
    EXPECT_TRUE([web_view canGoBack]);

    [web_view shutDown];
  }
}

// Tests CWVWebView's session serialization logic by saving and then
// restoring the WebView state (migrate optimised to legacy).
TEST_F(CWVWebViewTest, EncodeDecodeMigrateOptimizedToLegacy) {
  NSData* serialized_state = nil;
  {
    // Force the use of optimized storage.
    CWVWebView.useOptimizedSessionStorage = YES;
    CWVWebView* web_view = CreateWebView();

    ASSERT_TRUE(LoadUrlString(web_view, @"about:newtab"));
    ASSERT_TRUE(LoadUrlString(web_view, @"about:blank"));
    ASSERT_TRUE([web_view canGoBack]);

    NSKeyedArchiver* archiver =
        [[NSKeyedArchiver alloc] initRequiringSecureCoding:NO];
    [web_view encodeRestorableStateWithCoder:archiver];
    serialized_state = [archiver encodedData];
    ASSERT_TRUE(serialized_state);

    [web_view shutDown];
  }

  {
    // Force the use of legacy storage.
    CWVWebView.useOptimizedSessionStorage = NO;

    // Create a new CWVWebView to restore the state into. Check that there is
    // no navigation history in it and then restore the state.
    CWVWebView* web_view = CreateWebView();
    ASSERT_FALSE([web_view canGoBack]);

    NSKeyedUnarchiver* unarchiver =
        [[NSKeyedUnarchiver alloc] initForReadingFromData:serialized_state
                                                    error:nil];
    unarchiver.requiresSecureCoding = NO;

    // Verify that the state can been restored correctly.
    [web_view decodeRestorableStateWithCoder:unarchiver];
    ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^bool {
      return !web_view.loading;
    }));

    // Verify that the state has been restored correctly.
    EXPECT_NSEQ([NSURL URLWithString:@"about:blank"],
                web_view.lastCommittedURL);
    EXPECT_NSEQ([NSURL URLWithString:@"about:blank"], web_view.visibleURL);
    EXPECT_TRUE([web_view canGoBack]);

    [web_view shutDown];
  }
}

// Tests CWVWebView's session serialization logic by saving and then
// restoring the WebView state (using only legacy code, after shutdown).
TEST_F(CWVWebViewTest, EncodeDecodeLegacyAfterShutdown) {
  // Force the use of legacy storage.
  CWVWebView.useOptimizedSessionStorage = NO;

  NSData* serialized_state = nil;
  {
    CWVWebView* web_view = CreateWebView();

    ASSERT_TRUE(LoadUrlString(web_view, @"about:newtab"));
    ASSERT_TRUE(LoadUrlString(web_view, @"about:blank"));
    ASSERT_TRUE([web_view canGoBack]);

    // Shutdown before serialization.
    [web_view shutDown];

    NSKeyedArchiver* archiver =
        [[NSKeyedArchiver alloc] initRequiringSecureCoding:NO];
    [web_view encodeRestorableStateWithCoder:archiver];
    serialized_state = [archiver encodedData];
    ASSERT_TRUE(serialized_state);
  }

  {
    // Create a new CWVWebView to restore the state into. Check that there is
    // no navigation history in it and then restore the state.
    CWVWebView* web_view = CreateWebView();
    ASSERT_FALSE([web_view canGoBack]);

    NSKeyedUnarchiver* unarchiver =
        [[NSKeyedUnarchiver alloc] initForReadingFromData:serialized_state
                                                    error:nil];
    unarchiver.requiresSecureCoding = NO;

    // Verify that the state can been restored correctly.
    [web_view decodeRestorableStateWithCoder:unarchiver];
    ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^bool {
      return !web_view.loading;
    }));

    // Verify that the state has been restored correctly.
    EXPECT_NSEQ([NSURL URLWithString:@"about:blank"],
                web_view.lastCommittedURL);
    EXPECT_NSEQ([NSURL URLWithString:@"about:blank"], web_view.visibleURL);
    EXPECT_TRUE([web_view canGoBack]);

    [web_view shutDown];
  }
}

// Tests CWVWebView's session serialization logic by saving and then
// restoring the WebView state (using only optimized code, after shutdown).
TEST_F(CWVWebViewTest, EncodeDecodeOptimizedAfterShutdown) {
  // Force the use of optimized storage.
  CWVWebView.useOptimizedSessionStorage = YES;

  NSData* serialized_state = nil;
  {
    CWVWebView* web_view = CreateWebView();

    ASSERT_TRUE(LoadUrlString(web_view, @"about:newtab"));
    ASSERT_TRUE(LoadUrlString(web_view, @"about:blank"));
    ASSERT_TRUE([web_view canGoBack]);

    // Shutdown before serialization.
    [web_view shutDown];

    NSKeyedArchiver* archiver =
        [[NSKeyedArchiver alloc] initRequiringSecureCoding:NO];
    [web_view encodeRestorableStateWithCoder:archiver];
    serialized_state = [archiver encodedData];
    ASSERT_TRUE(serialized_state);
  }

  {
    // Create a new CWVWebView to restore the state into. Check that there is
    // no navigation history in it and then restore the state.
    CWVWebView* web_view = CreateWebView();
    ASSERT_FALSE([web_view canGoBack]);

    NSKeyedUnarchiver* unarchiver =
        [[NSKeyedUnarchiver alloc] initForReadingFromData:serialized_state
                                                    error:nil];
    unarchiver.requiresSecureCoding = NO;

    // Verify that the state can been restored correctly.
    [web_view decodeRestorableStateWithCoder:unarchiver];
    ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^bool {
      return !web_view.loading;
    }));

    // Verify that the state has been restored correctly.
    EXPECT_NSEQ([NSURL URLWithString:@"about:blank"],
                web_view.lastCommittedURL);
    EXPECT_NSEQ([NSURL URLWithString:@"about:blank"], web_view.visibleURL);
    EXPECT_TRUE([web_view canGoBack]);

    [web_view shutDown];
  }
}

// Tests that setting obscuredContentInsets on CWVWebView stores and returns the
// value, and applies it to the underlying proxy/controller on iOS 26+.
TEST_F(CWVWebViewTest, ObscuredContentInsets) {
  if (@available(iOS 26.0, *)) {
    CWVWebView* web_view = CreateWebView();
    ASSERT_TRUE(LoadUrlString(web_view, @"about:blank"));

    UIEdgeInsets insets = UIEdgeInsetsMake(10, 20, 30, 40);
    ASSERT_FALSE(
        UIEdgeInsetsEqualToEdgeInsets(insets, web_view.obscuredContentInsets));
    web_view.obscuredContentInsets = insets;

    EXPECT_TRUE(
        UIEdgeInsetsEqualToEdgeInsets(insets, web_view.obscuredContentInsets));

    [web_view shutDown];
  }
}

// Tests that `extendsContentIntoSafeArea` defaults to NO, sizes the underlying
// WKWebView to full bounds both when set before load and when toggled after
// load, and persists across state restoration.
TEST_F(CWVWebViewTest, ExtendsContentIntoSafeArea) {
  UIViewController* root_vc = [GetAnyKeyWindow() rootViewController];
  UIViewController* container_vc = [[UIViewController alloc] init];
  container_vc.view.frame = CGRectMake(0, 0, 300, 500);
  container_vc.additionalSafeAreaInsets = UIEdgeInsetsMake(50, 0, 30, 0);
  [root_vc addChildViewController:container_vc];
  [root_vc.view addSubview:container_vc.view];
  [container_vc didMoveToParentViewController:root_vc];

  auto layout_web_view = [](CWVWebView* view) {
    [view layoutIfNeeded];
    for (UIView* subview in view.subviews) {
      [subview layoutIfNeeded];
    }
  };

  // Default NO, then toggle YES after load and back to NO.
  CWVWebView* web_view =
      [[CWVWebView alloc] initWithFrame:container_vc.view.bounds
                          configuration:configuration_];
  [container_vc.view addSubview:web_view];
  [container_vc.view layoutIfNeeded];
  EXPECT_FALSE(web_view.extendsContentIntoSafeArea);

  ASSERT_TRUE(LoadUrlString(web_view, @"about:blank"));
  layout_web_view(web_view);
  WKWebView* wk_web_view = FindWKWebView(web_view);
  ASSERT_TRUE(wk_web_view);
  ASSERT_GT(web_view.safeAreaInsets.top, 0);
  ASSERT_GT(web_view.safeAreaInsets.bottom, 0);

  web_view.extendsContentIntoSafeArea = YES;
  layout_web_view(web_view);
  EXPECT_TRUE(web_view.extendsContentIntoSafeArea);
  EXPECT_TRUE(CGRectEqualToRect(web_view.bounds,
                                [wk_web_view convertRect:wk_web_view.bounds
                                                  toView:web_view]));

  web_view.extendsContentIntoSafeArea = NO;
  layout_web_view(web_view);
  EXPECT_FALSE(web_view.extendsContentIntoSafeArea);
  EXPECT_TRUE(CGRectEqualToRect(
      UIEdgeInsetsInsetRect(web_view.bounds, web_view.safeAreaInsets),
      [wk_web_view convertRect:wk_web_view.bounds toView:web_view]));

  // Persists across state restoration.
  web_view.extendsContentIntoSafeArea = YES;
  NSKeyedArchiver* archiver =
      [[NSKeyedArchiver alloc] initRequiringSecureCoding:NO];
  [web_view encodeRestorableStateWithCoder:archiver];
  NSData* serialized_state = [archiver encodedData];
  ASSERT_TRUE(serialized_state);

  NSKeyedUnarchiver* unarchiver =
      [[NSKeyedUnarchiver alloc] initForReadingFromData:serialized_state
                                                  error:nil];
  unarchiver.requiresSecureCoding = NO;
  [web_view decodeRestorableStateWithCoder:unarchiver];
  EXPECT_TRUE(web_view.extendsContentIntoSafeArea);

  [web_view removeFromSuperview];
  [web_view shutDown];

  // Setting YES before the first load also sizes WKWebView to full bounds.
  CWVWebView* full_bleed_web_view =
      [[CWVWebView alloc] initWithFrame:container_vc.view.bounds
                          configuration:configuration_];
  full_bleed_web_view.extendsContentIntoSafeArea = YES;
  [container_vc.view addSubview:full_bleed_web_view];
  [container_vc.view layoutIfNeeded];
  ASSERT_TRUE(LoadUrlString(full_bleed_web_view, @"about:blank"));
  layout_web_view(full_bleed_web_view);
  WKWebView* full_bleed_wk_web_view = FindWKWebView(full_bleed_web_view);
  ASSERT_TRUE(full_bleed_wk_web_view);
  EXPECT_TRUE(CGRectEqualToRect(
      full_bleed_web_view.bounds,
      [full_bleed_wk_web_view convertRect:full_bleed_wk_web_view.bounds
                                   toView:full_bleed_web_view]));

  [full_bleed_web_view removeFromSuperview];
  [full_bleed_web_view shutDown];

  [container_vc willMoveToParentViewController:nil];
  [container_vc.view removeFromSuperview];
  [container_vc removeFromParentViewController];
}

// Tests that `-setMinimumViewportInset:maximumViewportInset:` forwards to the
// underlying WKWebView on iOS 26+, including when called before page load.
TEST_F(CWVWebViewTest, SetMinimumAndMaximumViewportInsets) {
  if (@available(iOS 26.0, *)) {
    CWVWebView* web_view = CreateWebView();
    web_view.frame = CGRectMake(0, 0, 300, 500);
    [web_view layoutIfNeeded];

    const UIEdgeInsets initial_min = UIEdgeInsetsMake(10, 0, 20, 0);
    const UIEdgeInsets initial_max = UIEdgeInsetsMake(50, 0, 60, 0);
    [web_view setMinimumViewportInset:initial_min
                 maximumViewportInset:initial_max];

    ASSERT_TRUE(LoadUrlString(web_view, @"about:blank"));
    [web_view layoutIfNeeded];

    WKWebView* wk_web_view = FindWKWebView(web_view);
    ASSERT_TRUE(wk_web_view);
    EXPECT_EQ(initial_min.top, wk_web_view.minimumViewportInset.top);
    EXPECT_EQ(initial_min.bottom, wk_web_view.minimumViewportInset.bottom);
    EXPECT_EQ(initial_max.top, wk_web_view.maximumViewportInset.top);
    EXPECT_EQ(initial_max.bottom, wk_web_view.maximumViewportInset.bottom);

    const UIEdgeInsets updated_min = UIEdgeInsetsMake(15, 0, 25, 0);
    const UIEdgeInsets updated_max = UIEdgeInsetsMake(55, 0, 75, 0);
    [web_view setMinimumViewportInset:updated_min
                 maximumViewportInset:updated_max];
    EXPECT_EQ(updated_min.top, wk_web_view.minimumViewportInset.top);
    EXPECT_EQ(updated_min.bottom, wk_web_view.minimumViewportInset.bottom);
    EXPECT_EQ(updated_max.top, wk_web_view.maximumViewportInset.top);
    EXPECT_EQ(updated_max.bottom, wk_web_view.maximumViewportInset.bottom);

    // Invalid insets (negative, min > max, non-finite) are ignored.
    [web_view setMinimumViewportInset:UIEdgeInsetsMake(-1, 0, 0, 0)
                 maximumViewportInset:updated_max];
    [web_view setMinimumViewportInset:UIEdgeInsetsMake(60, 0, 0, 0)
                 maximumViewportInset:updated_max];
    [web_view setMinimumViewportInset:UIEdgeInsetsMake(NAN, 0, 0, 0)
                 maximumViewportInset:updated_max];
    EXPECT_EQ(updated_min.top, wk_web_view.minimumViewportInset.top);
    EXPECT_EQ(updated_min.bottom, wk_web_view.minimumViewportInset.bottom);
    EXPECT_EQ(updated_max.top, wk_web_view.maximumViewportInset.top);
    EXPECT_EQ(updated_max.bottom, wk_web_view.maximumViewportInset.bottom);

    // Viewport insets should persist across WebState restoration.
    NSKeyedArchiver* archiver =
        [[NSKeyedArchiver alloc] initRequiringSecureCoding:NO];
    [web_view encodeRestorableStateWithCoder:archiver];
    NSData* serialized_state = [archiver encodedData];
    ASSERT_TRUE(serialized_state);

    NSKeyedUnarchiver* unarchiver =
        [[NSKeyedUnarchiver alloc] initForReadingFromData:serialized_state
                                                    error:nil];
    unarchiver.requiresSecureCoding = NO;
    [web_view decodeRestorableStateWithCoder:unarchiver];
    ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^bool {
      return !web_view.loading;
    }));
    [web_view layoutIfNeeded];

    WKWebView* restored_wk_web_view = FindWKWebView(web_view);
    ASSERT_TRUE(restored_wk_web_view);
    EXPECT_EQ(updated_min.top, restored_wk_web_view.minimumViewportInset.top);
    EXPECT_EQ(updated_min.bottom,
              restored_wk_web_view.minimumViewportInset.bottom);
    EXPECT_EQ(updated_max.top, restored_wk_web_view.maximumViewportInset.top);
    EXPECT_EQ(updated_max.bottom,
              restored_wk_web_view.maximumViewportInset.bottom);

    [web_view removeFromSuperview];
    [web_view shutDown];
  }
}

}  // namespace ios_web_view
