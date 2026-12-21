// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <UIKit/UIKit.h>
#import <WebKit/WebKit.h>

#import <climits>
#import <cmath>
#import <string>
#import <string_view>

#import "base/apple/foundation_util.h"
#import "base/strings/stringprintf.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "components/content_extraction/core/test/annotated_page_content_extraction_js_test_suite.h"
#import "ios/web/public/test/javascript_test.h"
#import "ios/web/public/test/js_test_util.h"
#import "net/base/apple/url_conversions.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "url/gurl.h"

@interface ApcJsTestNavigationDelegate : NSObject <WKNavigationDelegate>
@property(nonatomic, strong) WKNavigation* expectedNavigation;
@property(nonatomic, assign) BOOL finished;
@property(nonatomic, assign) BOOL failed;
@property(nonatomic, copy) NSString* errorDescription;
- (void)resetForNavigation:(WKNavigation*)navigation;
@end

@implementation ApcJsTestNavigationDelegate

- (void)resetForNavigation:(WKNavigation*)navigation {
  _expectedNavigation = navigation;
  _finished = NO;
  _failed = NO;
  _errorDescription = nil;
}

- (void)webView:(WKWebView*)webView
    didFinishNavigation:(WKNavigation*)navigation {
  if (_expectedNavigation && navigation != _expectedNavigation) {
    return;
  }
  _finished = YES;
}

- (void)webView:(WKWebView*)webView
    didFailNavigation:(WKNavigation*)navigation
            withError:(NSError*)error {
  if (_expectedNavigation && navigation != _expectedNavigation) {
    return;
  }
  _failed = YES;
  _errorDescription = [error.localizedDescription copy];
}

- (void)webView:(WKWebView*)webView
    didFailProvisionalNavigation:(WKNavigation*)navigation
                       withError:(NSError*)error {
  if (_expectedNavigation && navigation != _expectedNavigation) {
    return;
  }
  _failed = YES;
  _errorDescription = [error.localizedDescription copy];
}

@end

namespace content_extraction::test {
namespace {

class AnnotatedPageContentExtractionJsTest
    : public web::JavascriptTest,
      public testing::WithParamInterface<
          AnnotatedPageContentExtractionJsTestCase>,
      public AnnotatedPageContentExtractionJsTestDriver {
 public:
  AnnotatedPageContentExtractionJsTest() = default;
  ~AnnotatedPageContentExtractionJsTest() override = default;

  void SetUp() override {
    web::JavascriptTest::SetUp();

    web_view().scrollView.contentInsetAdjustmentBehavior =
        UIScrollViewContentInsetAdjustmentNever;
    web_view().frame = CGRectMake(0.0, 0.0, 800.0, 600.0);
    ASSERT_TRUE(AttachWebViewToWindow());
    [web_view() layoutIfNeeded];

    navigation_delegate_ = [[ApcJsTestNavigationDelegate alloc] init];
    web_view().navigationDelegate = navigation_delegate_;

    ASSERT_TRUE(StartAnnotatedPageContentTestServers(servers_));
  }

  void TearDown() override {
    [web_view() stopLoading];
    web_view().navigationDelegate = nil;
    [web_view() removeFromSuperview];
    navigation_delegate_ = nil;
    web::JavascriptTest::TearDown();
  }

 protected:
  testing::AssertionResult NavigateAndInject(const GURL& url) override {
    [navigation_delegate_ resetForNavigation:nil];
    NSURL* ns_url = net::NSURLWithGURL(url);
    if (!ns_url) {
      return testing::AssertionFailure() << "Invalid URL: " << url;
    }
    WKNavigation* navigation =
        [web_view() loadRequest:[NSURLRequest requestWithURL:ns_url]];
    navigation_delegate_.expectedNavigation = navigation;

    bool loaded = base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForPageLoadTimeout, ^{
          return !web_view().loading &&
                 (navigation_delegate_.finished || navigation_delegate_.failed);
        });
    if (!loaded) {
      return testing::AssertionFailure()
             << "Timed out waiting for WKWebView navigation to " << url;
    }
    if (navigation_delegate_.failed) {
      return testing::AssertionFailure()
             << "WKWebView failed loading " << url << ": "
             << base::SysNSStringToUTF8(navigation_delegate_.errorDescription);
    }

    __block std::string ready_state;
    bool ready = base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForPageLoadTimeout, ^{
          std::string state;
          if (!EvalJsString("document.readyState", state)) {
            return false;
          }
          ready_state = state;
          return state == "complete";
        });
    if (!ready) {
      return testing::AssertionFailure()
             << "Timed out waiting for document.readyState === 'complete' (was "
                "'"
             << ready_state << "') at " << url;
    }

    std::string load_module_script = base::StringPrintf(
        R"js(
          window.__apcTestModuleState = 'loading';
          const script = document.createElement('script');
          script.type = 'module';
          script.src = '%s';
          script.onload = () => {
            script.remove();
            window.__apcTestModuleState =
                window.__apcExtractorTest ? 'loaded' : 'missing_api';
          };
          script.onerror = () => {
            script.remove();
            window.__apcTestModuleState = 'error';
          };
          (document.head || document.documentElement).appendChild(script);
        )js",
        std::string(kApcTestModuleEntryUrl).c_str());
    if (testing::AssertionResult result = ExecJs(load_module_script); !result) {
      return testing::AssertionFailure()
             << "Failed to inject APC test module tag: " << result.message();
    }

    __block std::string module_state;
    bool module_settled = base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForJSCompletionTimeout, ^{
          std::string state;
          if (!EvalJsString("window.__apcTestModuleState || 'loading'",
                            state)) {
            return false;
          }
          module_state = state;
          return state != "loading";
        });
    if (!module_settled || module_state != "loaded") {
      return testing::AssertionFailure()
             << "Failed to load APC test ES module (state=" << module_state
             << ") at " << url;
    }
    return testing::AssertionSuccess();
  }

  testing::AssertionResult ExecJs(std::string_view script) override {
    // Wrap statements in an IIFE returning `true` so `WKWebView` neither fails
    // with `WKErrorJavaScriptResultTypeIsUnsupported` (e.g. `undefined` or DOM
    // nodes) nor collides on repeated `const` bindings across steps.
    std::string wrapped = "(() => {\n";
    wrapped.append(script);
    wrapped.append("\nreturn true;\n})();");
    NSString* ns_script = base::SysUTF8ToNSString(wrapped);
    if (!ns_script) {
      return testing::AssertionFailure() << "Invalid UTF-8 JavaScript script";
    }
    NSError* error = nil;
    web::test::ExecuteJavaScriptInWebView(web_view(), ns_script, &error);
    if (error) {
      return testing::AssertionFailure()
             << "WKWebView ExecJs error: "
             << base::SysNSStringToUTF8(error.description);
    }
    return testing::AssertionSuccess();
  }

  testing::AssertionResult EvalJsString(std::string_view script,
                                        std::string& out) override {
    NSString* ns_script = base::SysUTF8ToNSString(script);
    if (!ns_script) {
      return testing::AssertionFailure() << "Invalid UTF-8 JavaScript script";
    }
    NSError* error = nil;
    id result = web::test::ExecuteJavaScript(web_view(), ns_script, &error);
    if (error) {
      return testing::AssertionFailure()
             << "WKWebView EvalJsString error: "
             << base::SysNSStringToUTF8(error.description);
    }
    if (![result isKindOfClass:[NSString class]]) {
      return testing::AssertionFailure()
             << "Expected NSString result from WKWebView";
    }
    out =
        base::SysNSStringToUTF8(base::apple::ObjCCastStrict<NSString>(result));
    return testing::AssertionSuccess();
  }

  testing::AssertionResult EvalJsInt(std::string_view script,
                                     int& out) override {
    NSString* ns_script = base::SysUTF8ToNSString(script);
    if (!ns_script) {
      return testing::AssertionFailure() << "Invalid UTF-8 JavaScript script";
    }
    NSError* error = nil;
    id result = web::test::ExecuteJavaScript(web_view(), ns_script, &error);
    if (error) {
      return testing::AssertionFailure()
             << "WKWebView EvalJsInt error: "
             << base::SysNSStringToUTF8(error.description);
    }
    if (![result isKindOfClass:[NSNumber class]] ||
        CFGetTypeID((__bridge CFTypeRef)result) == CFBooleanGetTypeID()) {
      return testing::AssertionFailure()
             << "Expected integer NSNumber result from WKWebView";
    }
    double value = [base::apple::ObjCCastStrict<NSNumber>(result) doubleValue];
    if (!std::isfinite(value) || std::trunc(value) != value ||
        value < INT_MIN || value > INT_MAX) {
      return testing::AssertionFailure()
             << "Expected finite 32-bit integer from WKWebView, got: " << value;
    }
    out = static_cast<int>(value);
    return testing::AssertionSuccess();
  }

  GURL GetPrimaryUrl(std::string_view relative_url) const override {
    return servers_.primary_server->GetURL(relative_url);
  }

  GURL GetCrossOriginUrl(std::string_view relative_url) const override {
    return servers_.cross_origin_server->GetURL(relative_url);
  }

 private:
  testing::AssertionResult AttachWebViewToWindow() {
    UIWindowScene* window_scene = nil;
    for (UIScene* scene in UIApplication.sharedApplication.connectedScenes) {
      window_scene = base::apple::ObjCCast<UIWindowScene>(scene);
      if (window_scene) {
        break;
      }
    }
    if (!window_scene) {
      return testing::AssertionFailure() << "No UIWindowScene found!";
    }
    if (!window_scene.keyWindow.rootViewController.view) {
      return testing::AssertionFailure()
             << "Key window has no rootViewController view!";
    }
    [window_scene.keyWindow.rootViewController.view addSubview:web_view()];
    return testing::AssertionSuccess();
  }

  AnnotatedPageContentExtractionJsTestServers servers_;
  ApcJsTestNavigationDelegate* navigation_delegate_ = nil;
};

TEST_P(AnnotatedPageContentExtractionJsTest, Run) {
  GetParam().run(*this);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    AnnotatedPageContentExtractionJsTest,
    testing::ValuesIn(GetAnnotatedPageContentExtractionJsTestCases()),
    AnnotatedPageContentExtractionJsTestCaseName);

}  // namespace
}  // namespace content_extraction::test
