// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <WebKit/WebKit.h>

#import <memory>
#import <string>
#import <string_view>
#import <vector>

#import "base/apple/foundation_util.h"
#import "base/functional/callback_helpers.h"
#import "base/ios/block_types.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/test_future.h"
#import "ios/web/public/browser_state.h"
#import "ios/web/public/test/js_test_util.h"
#import "ios/web/public/test/web_test.h"
#import "ios/web/public/webui/web_ui_ios_controller.h"
#import "ios/web/public/webui/web_ui_ios_controller_factory.h"
#import "ios/web/public/webui/web_ui_ios_data_source.h"
#import "ios/web/test/grit/test_resources.h"
#import "ios/web/test/test_url_constants.h"
#import "ios/web/webui/crw_web_ui_scheme_handler.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "ui/base/webui/web_ui_util.h"
#import "url/gurl.h"

// Navigation delegate that records the outcome of a single navigation in a
// standalone `WKWebView`.
@interface CRWTestSchemeHandlerNavigationDelegate
    : NSObject <WKNavigationDelegate>

// YES once `-webView:didFinishNavigation:` fires for the current navigation.
@property(nonatomic, assign, getter=isNavigationFinished)
    BOOL navigationFinished;

// Non-nil if provisional or committed navigation failed with an error.
@property(nonatomic, strong) NSError* navigationError;

// Invoked once when the current navigation finishes or fails.
@property(nonatomic, copy) ProceduralBlock onNavigationComplete;

// Resets recorded navigation state before starting a new navigation.
- (void)reset;

@end

@implementation CRWTestSchemeHandlerNavigationDelegate

#pragma mark - Public

- (void)reset {
  self.navigationFinished = NO;
  self.navigationError = nil;
  self.onNavigationComplete = nil;
}

#pragma mark - WKNavigationDelegate

- (void)webView:(WKWebView*)webView
    didFinishNavigation:(WKNavigation*)navigation {
  self.navigationFinished = YES;
  [self notifyNavigationComplete];
}

- (void)webView:(WKWebView*)webView
    didFailProvisionalNavigation:(WKNavigation*)navigation
                       withError:(NSError*)error {
  self.navigationError = error;
  [self notifyNavigationComplete];
}

- (void)webView:(WKWebView*)webView
    didFailNavigation:(WKNavigation*)navigation
            withError:(NSError*)error {
  self.navigationError = error;
  [self notifyNavigationComplete];
}

#pragma mark - Private

// Runs and clears `onNavigationComplete` if set.
- (void)notifyNavigationComplete {
  ProceduralBlock callback = self.onNavigationComplete;
  self.onNavigationComplete = nil;
  if (callback) {
    callback();
  }
}

@end

namespace web {

namespace {

constexpr char kPinnedHost[] = "testwebui";
constexpr char kOtherHost[] = "testwebui2";
constexpr char kEvilResourcesHost[] = "evil.resources";
constexpr char kOfflineHost[] = "offline";
NSString* const kExpectedPinnedPageText = @"WebUI page";

// Test WebUI factory allowing `kTestWebUIScheme` hosts except `kOfflineHost`.
class TestSchemeHandlerWebUIFactory : public WebUIIOSControllerFactory {
 public:
  NSInteger GetErrorCodeForWebUIURL(const GURL& url) const override {
    if (!url.SchemeIs(kTestWebUIScheme)) {
      return NSURLErrorUnsupportedURL;
    }
    if (url.host() == kOfflineHost) {
      return NSURLErrorNotConnectedToInternet;
    }
    return 0;
  }

  std::unique_ptr<WebUIIOSController> CreateWebUIIOSControllerForURL(
      WebUIIOS* web_ui,
      const GURL& url) const override {
    return nullptr;
  }
};

// Registers a `WebUIIOSDataSource` serving `resource_id` for `host`.
void RegisterDataSource(BrowserState* browser_state,
                        std::string_view host,
                        int resource_id) {
  WebUIIOSDataSource* source = WebUIIOSDataSource::Create(host);
  source->SetDefaultResource(resource_id);
  WebUIIOSDataSource::Add(browser_state, source);
}

}  // namespace

// Integration tests exercising `CRWWebUISchemeHandler`'s host-pinned
// initializer against a real `WKWebView` and `URLDataManagerIOSBackend`.
class CRWWebUISchemeHandlerIntTest : public WebTest {
 protected:
  void SetUp() override {
    WebTest::SetUp();
    WebUIIOSControllerFactory::RegisterFactory(&factory_);
    RegisterDataSource(GetBrowserState(), kPinnedHost, IDR_WEBUI_TEST_HTML);
    RegisterDataSource(GetBrowserState(), kOtherHost, IDR_WEBUI_TEST_HTML_2);
    RegisterDataSource(GetBrowserState(), kEvilResourcesHost,
                       IDR_WEBUI_TEST_HTML_2);
    RegisterDataSource(GetBrowserState(), kOfflineHost, IDR_WEBUI_TEST_HTML);
  }

  void TearDown() override {
    // Release the `WKWebView` and `CRWWebUISchemeHandler` before tearing down
    // `BrowserState` and `WebTaskEnvironment`.
    @autoreleasepool {
      web_view_.navigationDelegate = nil;
      web_view_ = nil;
      delegate_ = nil;
      scheme_handler_ = nil;
    }
    WebUIIOSControllerFactory::DeregisterFactory(&factory_);
    WebTest::TearDown();
  }

  // Creates a standalone ephemeral `WKWebView` wired only with a host-pinned
  // `CRWWebUISchemeHandler` for `allowed_host` (and no `WebState`).
  void CreatePinnedWebView(std::string_view allowed_host) {
    WKWebViewConfiguration* config = [[WKWebViewConfiguration alloc] init];
    config.websiteDataStore = [WKWebsiteDataStore nonPersistentDataStore];
    scheme_handler_ = [[CRWWebUISchemeHandler alloc]
        initWithURLLoaderFactory:GetBrowserState()->GetSharedURLLoaderFactory()
                     allowedHost:allowed_host];
    [config setURLSchemeHandler:scheme_handler_
                   forURLScheme:base::SysUTF8ToNSString(kTestWebUIScheme)];
    web_view_ = [[WKWebView alloc] initWithFrame:CGRectZero
                                   configuration:config];
    delegate_ = [[CRWTestSchemeHandlerNavigationDelegate alloc] init];
    web_view_.navigationDelegate = delegate_;
  }

  // Starts loading `url_string` in `web_view_` and waits until the navigation
  // finishes or fails. Returns `false` if `url_string` is invalid or the wait
  // times out, and `true` once the navigation finishes or fails.
  [[nodiscard]] bool LoadURLAndWait(const std::string& url_string) {
    [delegate_ reset];
    NSURL* url = [NSURL URLWithString:base::SysUTF8ToNSString(url_string)];
    if (!url) {
      return false;
    }
    base::test::TestFuture<void> future;
    delegate_.onNavigationComplete =
        base::CallbackToBlock(future.GetCallback());
    [web_view_ loadRequest:[NSURLRequest requestWithURL:url]];
    bool completed = future.Wait();
    delegate_.onNavigationComplete = nil;
    return completed;
  }

  // Executes `fetch(url_string)` inside `web_view_` and returns a dictionary
  // with `ok` (`NSNumber` boolean) and `text` (`NSString`, when `ok` is YES).
  NSDictionary* FetchFromPage(const std::string& url_string) {
    base::test::TestFuture<id, NSError*> future;
    NSString* script =
        @"try {"
         "  const response = await fetch(url);"
         "  return {ok: response.ok, text: await response.text()};"
         "} catch (e) {"
         "  return {ok: false, error: String(e)};"
         "}";
    [web_view_
        callAsyncJavaScript:script
                  arguments:@{@"url" : base::SysUTF8ToNSString(url_string)}
                    inFrame:nil
             inContentWorld:WKContentWorld.pageWorld
          completionHandler:base::CallbackToBlock(future.GetCallback())];
    EXPECT_TRUE(future.Wait()) << url_string;
    if (!future.IsReady()) {
      return nil;
    }
    auto [result, error] = future.Take();
    EXPECT_EQ(nil, error) << url_string;
    return base::apple::ObjCCast<NSDictionary>(result);
  }

  TestSchemeHandlerWebUIFactory factory_;
  CRWWebUISchemeHandler* scheme_handler_ = nil;
  CRWTestSchemeHandlerNavigationDelegate* delegate_ = nil;
  WKWebView* web_view_ = nil;
};

// Tests that a host-pinned `CRWWebUISchemeHandler` loads its pinned WebUI host
// in a standalone `WKWebView` without any `WebState` association.
TEST_F(CRWWebUISchemeHandlerIntTest, LoadsPinnedHostDocument) {
  CreatePinnedWebView(kPinnedHost);

  const std::string pinned_url =
      std::string(kTestWebUIScheme) + "://" + kPinnedHost + "/";
  ASSERT_TRUE(LoadURLAndWait(pinned_url));
  EXPECT_TRUE(delegate_.isNavigationFinished);
  EXPECT_EQ(nil, delegate_.navigationError);

  NSString* body_text = base::apple::ObjCCast<NSString>(
      web::test::ExecuteJavaScript(web_view_, @"document.body.innerText"));
  ASSERT_NE(nil, body_text);
  EXPECT_TRUE([body_text containsString:kExpectedPinnedPageText]);
}

// Tests that a loaded host-pinned WebUI document can fetch both its own pinned
// host and shared `resources` subresources through the real WebKit stack.
TEST_F(CRWWebUISchemeHandlerIntTest,
       AllowsSubresourceFetchFromPinnedHostAndResources) {
  CreatePinnedWebView(kPinnedHost);

  const std::string pinned_url =
      std::string(kTestWebUIScheme) + "://" + kPinnedHost + "/";
  ASSERT_TRUE(LoadURLAndWait(pinned_url));
  ASSERT_TRUE(delegate_.isNavigationFinished);

  NSDictionary* same_host_result = FetchFromPage(pinned_url);
  ASSERT_NE(nil, same_host_result);
  EXPECT_TRUE([same_host_result[@"ok"] boolValue]);
  NSString* same_host_text =
      base::apple::ObjCCast<NSString>(same_host_result[@"text"]);
  ASSERT_NE(nil, same_host_text);
  EXPECT_TRUE([same_host_text containsString:kExpectedPinnedPageText]);

  const std::string shared_resource_url =
      std::string(kTestWebUIScheme) + "://resources/css/text_defaults.css";
  NSDictionary* resource_result = FetchFromPage(shared_resource_url);
  ASSERT_NE(nil, resource_result);
  EXPECT_TRUE([resource_result[@"ok"] boolValue]);
  NSString* resource_text =
      base::apple::ObjCCast<NSString>(resource_result[@"text"]);
  ASSERT_NE(nil, resource_text);
  EXPECT_NSEQ(base::SysUTF8ToNSString(webui::GetWebUiCssTextDefaults()),
              resource_text);
}

// Tests that a host-pinned `CRWWebUISchemeHandler` rejects navigation to other
// registered WebUI hosts and authority-spoofed URLs targeting the pinned host
// with `NSURLErrorNoPermissionsToReadFile`.
TEST_F(CRWWebUISchemeHandlerIntTest,
       BlocksNavigationToOtherHostAndAuthorityMismatches) {
  CreatePinnedWebView(kPinnedHost);

  const std::string scheme(kTestWebUIScheme);
  const std::vector<std::string> blocked_urls = {
      scheme + "://" + kOtherHost + "/",
      scheme + "://" + kEvilResourcesHost + "/css/text_defaults.css",
      scheme + "://%74estwebui/",
      scheme + "://other@" + kPinnedHost + "/",
      scheme + "://" + kPinnedHost + ":8080/",
  };

  for (const std::string& url_str : blocked_urls) {
    ASSERT_TRUE(LoadURLAndWait(url_str)) << url_str;
    EXPECT_FALSE(delegate_.isNavigationFinished) << url_str;
    NSError* error = delegate_.navigationError;
    ASSERT_NE(nil, error) << url_str;
    EXPECT_NSEQ(NSURLErrorDomain, error.domain) << url_str;
    EXPECT_EQ(NSURLErrorNoPermissionsToReadFile, error.code) << url_str;
  }
}

// Tests that a loaded host-pinned WebUI document cannot fetch another
// registered WebUI host or authority-spoofed URLs targeting the pinned host.
TEST_F(CRWWebUISchemeHandlerIntTest,
       BlocksSubresourceFetchToOtherHostAndAuthorityMismatches) {
  CreatePinnedWebView(kPinnedHost);

  const std::string scheme(kTestWebUIScheme);
  ASSERT_TRUE(LoadURLAndWait(scheme + "://" + kPinnedHost + "/"));
  ASSERT_TRUE(delegate_.isNavigationFinished);

  // Credentialed URLs (e.g., `other@<host>`) are rejected by WebKit's Fetch API
  // before reaching `CRWWebUISchemeHandler`, so they are tested via navigation
  // in `BlocksNavigationToOtherHostAndAuthorityMismatches`.
  const std::vector<std::string> blocked_urls = {
      scheme + "://" + kOtherHost + "/",
      scheme + "://" + kEvilResourcesHost + "/css/text_defaults.css",
      scheme + "://%74estwebui/",
      scheme + "://" + kPinnedHost + ":8080/",
  };

  for (const std::string& url_str : blocked_urls) {
    NSDictionary* result = FetchFromPage(url_str);
    ASSERT_NE(nil, result) << url_str;
    EXPECT_FALSE([result[@"ok"] boolValue]) << url_str;
  }
}

// Tests that a host-pinned `CRWWebUISchemeHandler` propagates the WebUI
// controller factory's error code for the pinned host.
TEST_F(CRWWebUISchemeHandlerIntTest, PropagatesFactoryErrorCodeForPinnedHost) {
  CreatePinnedWebView(kOfflineHost);

  const std::string offline_url =
      std::string(kTestWebUIScheme) + "://" + kOfflineHost + "/";
  ASSERT_TRUE(LoadURLAndWait(offline_url));
  EXPECT_FALSE(delegate_.isNavigationFinished);
  NSError* error = delegate_.navigationError;
  ASSERT_NE(nil, error);
  EXPECT_NSEQ(NSURLErrorDomain, error.domain);
  EXPECT_EQ(NSURLErrorNotConnectedToInternet, error.code);
}

}  // namespace web
