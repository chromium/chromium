// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/webui/crw_web_ui_scheme_handler.h"

#import "base/run_loop.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "ios/web/js_messaging/web_view_web_state_map.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_test.h"
#import "ios/web/public/webui/web_ui_ios_controller.h"
#import "ios/web/public/webui/web_ui_ios_controller_factory.h"
#import "ios/web/test/test_url_constants.h"
#import "net/base/apple/url_conversions.h"
#import "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#import "services/network/test/test_url_loader_factory.h"
#import "third_party/ocmock/OCMock/OCMock.h"

namespace {
const char kOfflineHost[] = "offline";
const char kChromeScheme[] = "chrome";
}  // namespace

@interface FakeSchemeTask : NSObject <WKURLSchemeTask>

// Override from the protocol to have it readwrite.
@property(nonatomic, readwrite, copy) NSURLRequest* request;

// Response.
@property(nonatomic, readwrite, copy) NSURLResponse* response;

// The error received.
@property(nonatomic, strong) NSError* error;

@property(nonatomic, assign) BOOL receivedData;
@property(nonatomic, assign) BOOL receivedError;

@end

@implementation FakeSchemeTask

@synthesize request = _request;

- (void)didReceiveResponse:(NSURLResponse*)response {
  self.response = response;
}

- (void)didReceiveData:(NSData*)data {
  self.receivedData = YES;
}

- (void)didFinish {
}

- (void)didFailWithError:(NSError*)error {
  self.receivedError = YES;
  self.error = error;
}

#pragma mark - test utils

- (BOOL)responseHasMimetype:(NSString*)mimeType {
  if (![self.response isKindOfClass:NSHTTPURLResponse.class]) {
    return NO;
  }
  NSHTTPURLResponse* httpResponse =
      static_cast<NSHTTPURLResponse*>(self.response);
  return
      [httpResponse.allHeaderFields[@"Content-Type"] containsString:mimeType];
}
@end

namespace web {

namespace {
class FakeWebUIIOSControllerFactory : public WebUIIOSControllerFactory {
  NSInteger GetErrorCodeForWebUIURL(const GURL& url) const override {
    if (!url.SchemeIs(kTestWebUIScheme) && !url.SchemeIs(kChromeScheme)) {
      return NSURLErrorUnsupportedURL;
    }
    if (url.GetHost() == kOfflineHost) {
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
}  // namespace

// Test fixture for testing CRWWebUISchemeManager.
class CRWWebUISchemeManagerTest : public WebTest {
 public:
  CRWWebUISchemeManagerTest()
      : test_shared_loader_factory_(
            test_url_loader_factory_.GetSafeWeakWrapper()) {
    WebUIIOSControllerFactory::RegisterFactory(&factory_);
  }

  ~CRWWebUISchemeManagerTest() override {
    WebUIIOSControllerFactory::DeregisterFactory(&factory_);
  }

 protected:
  CRWWebUISchemeHandler* CreateSchemeHandler() {
    return [[CRWWebUISchemeHandler alloc]
        initWithURLLoaderFactory:GetSharedURLLoaderFactory()];
  }

  CRWWebUISchemeHandler* CreateHostPinnedSchemeHandler(
      std::string_view allowed_host) {
    return [[CRWWebUISchemeHandler alloc]
        initWithURLLoaderFactory:GetSharedURLLoaderFactory()
                     allowedHost:allowed_host];
  }

  NSURL* GetWebUIURL() {
    NSString* url = [base::SysUTF8ToNSString(kTestWebUIScheme)
        stringByAppendingString:@"://testpage"];
    return [NSURL URLWithString:url];
  }

  scoped_refptr<network::SharedURLLoaderFactory> GetSharedURLLoaderFactory() {
    return test_shared_loader_factory_;
  }

  network::TestURLLoaderFactory* GetURLLoaderFactory() {
    return &test_url_loader_factory_;
  }

  void RespondWithData(const GURL& url, const std::string& data) {
    GetURLLoaderFactory()->AddResponse(url.spec(), data);
    base::RunLoop().RunUntilIdle();
  }

  network::TestURLLoaderFactory test_url_loader_factory_;
  scoped_refptr<network::SharedURLLoaderFactory> test_shared_loader_factory_;
  FakeWebUIIOSControllerFactory factory_;
};

// Tests that calling start on the scheme handler returns some data when the URL
// is a WebUI URL.
TEST_F(CRWWebUISchemeManagerTest, StartTaskWithCorrectURL) {
  CRWWebUISchemeHandler* scheme_handler = CreateSchemeHandler();
  id web_view = OCMClassMock([WKWebView class]);
  FakeSchemeTask* url_scheme_task = [[FakeSchemeTask alloc] init];
  NSMutableURLRequest* request =
      [NSMutableURLRequest requestWithURL:GetWebUIURL()];
  request.mainDocumentURL = GetWebUIURL();
  OCMStub([web_view URL]).andReturn(request.mainDocumentURL);

  web::FakeWebState web_state;
  web_state.SetCurrentURL(net::GURLWithNSURL(request.mainDocumentURL));
  web::SetAssociatedWebViewForWebState(web_view, &web_state);

  url_scheme_task.request = request;

  [scheme_handler webView:web_view startURLSchemeTask:url_scheme_task];

  RespondWithData(net::GURLWithNSURL(request.URL), "{}");
  EXPECT_TRUE(url_scheme_task.receivedData);
  EXPECT_FALSE(url_scheme_task.receivedError);

  web::ClearAssociatedWebViewForWebState(web_view, &web_state);
}

// Tests that the error returned is the same as the error from the factory.
TEST_F(CRWWebUISchemeManagerTest, ErrorReceived) {
  CRWWebUISchemeHandler* scheme_handler = CreateSchemeHandler();
  id web_view = OCMClassMock([WKWebView class]);
  FakeSchemeTask* url_scheme_task = [[FakeSchemeTask alloc] init];
  NSURLComponents* components_url = [[NSURLComponents alloc] init];
  components_url.scheme = base::SysUTF8ToNSString(kTestWebUIScheme);
  components_url.host = base::SysUTF8ToNSString(kOfflineHost);
  NSMutableURLRequest* request =
      [NSMutableURLRequest requestWithURL:components_url.URL];
  request.mainDocumentURL = request.URL;
  url_scheme_task.request = request;
  OCMStub([web_view URL]).andReturn(request.URL);

  web::FakeWebState web_state;
  web_state.SetCurrentURL(net::GURLWithNSURL(request.mainDocumentURL));
  web::SetAssociatedWebViewForWebState(web_view, &web_state);

  [scheme_handler webView:web_view startURLSchemeTask:url_scheme_task];

  RespondWithData(net::GURLWithNSURL(request.URL), "{}");
  EXPECT_FALSE(url_scheme_task.receivedData);
  EXPECT_TRUE(url_scheme_task.receivedError);
  EXPECT_EQ(NSURLErrorNotConnectedToInternet, url_scheme_task.error.code);

  // Check with a different URL.
  request.mainDocumentURL = [NSURL URLWithString:@"invalidScheme://page"];
  OCMStub([web_view URL]).andReturn(request.mainDocumentURL);
  url_scheme_task.request = request;

  web_state.SetCurrentURL(net::GURLWithNSURL(request.mainDocumentURL));

  [scheme_handler webView:web_view startURLSchemeTask:url_scheme_task];

  RespondWithData(net::GURLWithNSURL(request.URL), "{}");
  EXPECT_FALSE(url_scheme_task.receivedData);
  EXPECT_TRUE(url_scheme_task.receivedError);
  EXPECT_EQ(NSURLErrorUnsupportedURL, url_scheme_task.error.code);

  web::ClearAssociatedWebViewForWebState(web_view, &web_state);
}

// Tests that calling start on the scheme handler returns an error when the URL
// is correct but the mainDocumentURL is wrong.
TEST_F(CRWWebUISchemeManagerTest, StartTaskWithWrongMainDocumentURL) {
  CRWWebUISchemeHandler* scheme_handler = CreateSchemeHandler();
  id web_view = OCMClassMock([WKWebView class]);
  FakeSchemeTask* url_scheme_task = [[FakeSchemeTask alloc] init];
  NSMutableURLRequest* request =
      [NSMutableURLRequest requestWithURL:GetWebUIURL()];
  request.mainDocumentURL = [NSURL URLWithString:@"https://notAWebUIURL"];
  OCMStub([web_view URL]).andReturn(request.mainDocumentURL);
  url_scheme_task.request = request;

  web::FakeWebState web_state;
  web_state.SetCurrentURL(net::GURLWithNSURL(request.mainDocumentURL));
  web::SetAssociatedWebViewForWebState(web_view, &web_state);

  [scheme_handler webView:web_view startURLSchemeTask:url_scheme_task];

  RespondWithData(net::GURLWithNSURL(request.URL), "{}");
  EXPECT_FALSE(url_scheme_task.receivedData);
  EXPECT_TRUE(url_scheme_task.receivedError);

  web::ClearAssociatedWebViewForWebState(web_view, &web_state);
}

// Tests that same-origin logic blocks subresource requests from non-WebUI pages
// during provisional navigation. See crbug.com/516894682 for more details.
TEST_F(CRWWebUISchemeManagerTest, WebUISourcesBlockedDuringProvisionalLoads) {
  CRWWebUISchemeHandler* scheme_handler = CreateSchemeHandler();

  // State during navigation: committed document is https://evil.com,
  // but provisional webView.URL is chrome://version/
  NSURL* committed_url = [NSURL URLWithString:@"https://evil.com/"];
  NSURL* provisional_url = [NSURL URLWithString:@"chrome://version/"];

  id current_item = OCMClassMock([WKBackForwardListItem class]);
  OCMStub([current_item URL]).andReturn(committed_url);
  id bf_list = OCMClassMock([WKBackForwardList class]);
  OCMStub([bf_list currentItem]).andReturn(current_item);
  id web_view = OCMClassMock([WKWebView class]);
  OCMStub([web_view backForwardList]).andReturn(bf_list);
  OCMStub([web_view URL]).andReturn(provisional_url);

  web::FakeWebState web_state;
  web_state.SetCurrentURL(net::GURLWithNSURL(committed_url));
  web::SetAssociatedWebViewForWebState(web_view, &web_state);

  // Attacker-crafted subresource task from evil.com targeting chrome://version
  FakeSchemeTask* url_scheme_task = [[FakeSchemeTask alloc] init];
  NSMutableURLRequest* request = [NSMutableURLRequest
      requestWithURL:[NSURL URLWithString:@"chrome://version/version.js"]];
  request.mainDocumentURL = [NSURL URLWithString:@"chrome://version/"];
  url_scheme_task.request = request;

  [scheme_handler webView:web_view startURLSchemeTask:url_scheme_task];
  RespondWithData(net::GURLWithNSURL(request.URL), "SECRET-WEBUI-PAYLOAD");

  // The request should be blocked.
  EXPECT_FALSE(url_scheme_task.receivedData);
  EXPECT_TRUE(url_scheme_task.receivedError);
  EXPECT_EQ(NSURLErrorNoPermissionsToReadFile, url_scheme_task.error.code);

  web::ClearAssociatedWebViewForWebState(web_view, &web_state);
}

// Tests that calling stop right after start prevent the handler from returning
// data.
TEST_F(CRWWebUISchemeManagerTest, StopTask) {
  CRWWebUISchemeHandler* scheme_handler = CreateSchemeHandler();
  id web_view = OCMClassMock([WKWebView class]);
  FakeSchemeTask* url_scheme_task = [[FakeSchemeTask alloc] init];
  NSMutableURLRequest* request =
      [NSMutableURLRequest requestWithURL:GetWebUIURL()];
  request.mainDocumentURL = GetWebUIURL();
  OCMStub([web_view URL]).andReturn(request.mainDocumentURL);
  url_scheme_task.request = request;

  web::FakeWebState web_state;
  web_state.SetCurrentURL(net::GURLWithNSURL(request.mainDocumentURL));
  web::SetAssociatedWebViewForWebState(web_view, &web_state);

  [scheme_handler webView:web_view startURLSchemeTask:url_scheme_task];
  [scheme_handler webView:web_view stopURLSchemeTask:url_scheme_task];

  RespondWithData(net::GURLWithNSURL(request.URL), "{}");
  EXPECT_FALSE(url_scheme_task.receivedData);
  EXPECT_FALSE(url_scheme_task.receivedError);

  web::ClearAssociatedWebViewForWebState(web_view, &web_state);
}

// Tests that proper mime-type is returned for a given chrome:// request.
TEST_F(CRWWebUISchemeManagerTest, CheckMimetypeOfChromeScheme) {
  CRWWebUISchemeHandler* scheme_handler = CreateSchemeHandler();
  id web_view = OCMClassMock([WKWebView class]);
  FakeSchemeTask* url_scheme_task = [[FakeSchemeTask alloc] init];

  web::FakeWebState web_state;
  web_state.SetCurrentURL(GURL("chrome://clown/"));
  web::SetAssociatedWebViewForWebState(web_view, &web_state);

  // Check javascript
  NSMutableURLRequest* request = [NSMutableURLRequest
      requestWithURL:[NSURL URLWithString:@"chrome://clown/res/clown.js"]];
  request.mainDocumentURL = [NSURL URLWithString:@"chrome://clown/"];
  OCMStub([web_view URL]).andReturn(request.mainDocumentURL);
  url_scheme_task.request = request;
  [scheme_handler webView:web_view startURLSchemeTask:url_scheme_task];
  RespondWithData(net::GURLWithNSURL(request.URL), "{}");

  EXPECT_TRUE([url_scheme_task responseHasMimetype:@"text/javascript"]);
  EXPECT_TRUE(url_scheme_task.receivedData);
  EXPECT_FALSE(url_scheme_task.receivedError);

  // Check css.
  request = [NSMutableURLRequest
      requestWithURL:[NSURL URLWithString:@"chrome://clown/res/clown.css"]];
  request.mainDocumentURL = [NSURL URLWithString:@"chrome://clown/"];
  OCMStub([web_view URL]).andReturn(request.mainDocumentURL);
  url_scheme_task.request = request;
  [scheme_handler webView:web_view startURLSchemeTask:url_scheme_task];
  RespondWithData(net::GURLWithNSURL(request.URL), "{}");

  EXPECT_TRUE([url_scheme_task responseHasMimetype:@"text/css"]);
  EXPECT_TRUE(url_scheme_task.receivedData);
  EXPECT_FALSE(url_scheme_task.receivedError);

  // Check svg.
  request = [NSMutableURLRequest
      requestWithURL:[NSURL URLWithString:@"chrome://clown/res/clown.svg"]];
  request.mainDocumentURL = [NSURL URLWithString:@"chrome://clown/"];
  OCMStub([web_view URL]).andReturn(request.mainDocumentURL);
  url_scheme_task.request = request;
  [scheme_handler webView:web_view startURLSchemeTask:url_scheme_task];
  RespondWithData(net::GURLWithNSURL(request.URL), "{}");

  EXPECT_TRUE([url_scheme_task responseHasMimetype:@"image/svg+xml"]);
  EXPECT_TRUE(url_scheme_task.receivedData);
  EXPECT_FALSE(url_scheme_task.receivedError);

  // Anything else, is 'html'.
  request = [NSMutableURLRequest
      requestWithURL:[NSURL
                         URLWithString:@"chrome://clown/res/clown.anything"]];
  request.mainDocumentURL = [NSURL URLWithString:@"chrome://clown/"];
  OCMStub([web_view URL]).andReturn(request.mainDocumentURL);
  url_scheme_task.request = request;
  [scheme_handler webView:web_view startURLSchemeTask:url_scheme_task];
  RespondWithData(net::GURLWithNSURL(request.URL), "{}");

  EXPECT_TRUE([url_scheme_task responseHasMimetype:@"text/html"]);
  EXPECT_TRUE(url_scheme_task.receivedData);
  EXPECT_FALSE(url_scheme_task.receivedError);

  web::ClearAssociatedWebViewForWebState(web_view, &web_state);
}

// Tests that starting a task with a nil request URL fails cleanly without
// setting `NSURLErrorFailingURLErrorKey` in the error's `userInfo`, including
// when `mainDocumentURL` and `webView.URL` are valid WebUI URLs before the
// WebState has committed a URL.
TEST_F(CRWWebUISchemeManagerTest, StartTaskWithNilRequestURL) {
  CRWWebUISchemeHandler* scheme_handler = CreateSchemeHandler();
  id web_view = OCMClassMock([WKWebView class]);
  OCMStub([web_view URL]).andReturn(GetWebUIURL());

  // Both `request.URL` and `request.mainDocumentURL` are nil.
  FakeSchemeTask* nil_main_doc_task = [[FakeSchemeTask alloc] init];
  nil_main_doc_task.request = [[NSURLRequest alloc] init];
  ASSERT_EQ(nil, nil_main_doc_task.request.URL);

  [scheme_handler webView:web_view startURLSchemeTask:nil_main_doc_task];

  EXPECT_FALSE(nil_main_doc_task.receivedData);
  EXPECT_TRUE(nil_main_doc_task.receivedError);
  EXPECT_EQ(NSURLErrorUnsupportedURL, nil_main_doc_task.error.code);
  EXPECT_EQ(nil,
            nil_main_doc_task.error.userInfo[NSURLErrorFailingURLErrorKey]);

  // `request.URL` is nil while `mainDocumentURL` and `webView.URL` are valid
  // WebUI URLs and `web_state` has an empty last committed URL.
  web::FakeWebState web_state;
  web::SetAssociatedWebViewForWebState(web_view, &web_state);

  FakeSchemeTask* valid_main_doc_task = [[FakeSchemeTask alloc] init];
  NSMutableURLRequest* request = [[NSMutableURLRequest alloc] init];
  request.mainDocumentURL = GetWebUIURL();
  ASSERT_EQ(nil, request.URL);
  valid_main_doc_task.request = request;

  [scheme_handler webView:web_view startURLSchemeTask:valid_main_doc_task];

  EXPECT_FALSE(valid_main_doc_task.receivedData);
  EXPECT_TRUE(valid_main_doc_task.receivedError);
  EXPECT_EQ(NSURLErrorNoPermissionsToReadFile, valid_main_doc_task.error.code);
  EXPECT_EQ(nil,
            valid_main_doc_task.error.userInfo[NSURLErrorFailingURLErrorKey]);

  web::ClearAssociatedWebViewForWebState(web_view, &web_state);
}

// Tests that subdomains of `resources` (e.g., `evil.resources`) are not treated
// as shared WebUI resources.
TEST_F(CRWWebUISchemeManagerTest, RejectsSubdomainOfResourcesHost) {
  CRWWebUISchemeHandler* scheme_handler = CreateSchemeHandler();
  WKWebView* web_view = OCMClassMock([WKWebView class]);
  OCMStub([web_view URL]).andReturn(GetWebUIURL());

  web::FakeWebState web_state;
  web_state.SetCurrentURL(net::GURLWithNSURL(GetWebUIURL()));
  web::SetAssociatedWebViewForWebState(web_view, &web_state);

  FakeSchemeTask* task = [[FakeSchemeTask alloc] init];
  NSString* spoofed_url = base::SysUTF8ToNSString(
      std::string(kTestWebUIScheme) + "://evil.resources/x.js");
  NSMutableURLRequest* request =
      [NSMutableURLRequest requestWithURL:[NSURL URLWithString:spoofed_url]];
  request.mainDocumentURL = GetWebUIURL();
  task.request = request;

  [scheme_handler webView:web_view startURLSchemeTask:task];

  EXPECT_FALSE(task.receivedData);
  EXPECT_TRUE(task.receivedError);
  EXPECT_EQ(NSURLErrorNoPermissionsToReadFile, task.error.code);

  web::ClearAssociatedWebViewForWebState(web_view, &web_state);
}

// Tests that an exact `resources` host request from a committed WebUI page is
// allowed and delivers data.
TEST_F(CRWWebUISchemeManagerTest, AllowsExactResourcesHost) {
  CRWWebUISchemeHandler* scheme_handler = CreateSchemeHandler();
  WKWebView* web_view = OCMClassMock([WKWebView class]);
  OCMStub([web_view URL]).andReturn(GetWebUIURL());

  web::FakeWebState web_state;
  web_state.SetCurrentURL(net::GURLWithNSURL(GetWebUIURL()));
  web::SetAssociatedWebViewForWebState(web_view, &web_state);

  FakeSchemeTask* task = [[FakeSchemeTask alloc] init];
  NSString* resources_url = base::SysUTF8ToNSString(
      std::string(kTestWebUIScheme) + "://resources/x.js");
  NSMutableURLRequest* request =
      [NSMutableURLRequest requestWithURL:[NSURL URLWithString:resources_url]];
  request.mainDocumentURL = GetWebUIURL();
  task.request = request;

  [scheme_handler webView:web_view startURLSchemeTask:task];
  RespondWithData(net::GURLWithNSURL(request.URL), "{}");

  EXPECT_TRUE(task.receivedData);
  EXPECT_FALSE(task.receivedError);

  web::ClearAssociatedWebViewForWebState(web_view, &web_state);
}

// Tests that a host-pinned CRWWebUISchemeHandler serves the pinned host and
// shared resources host without consulting webView.URL or mainDocumentURL.
TEST_F(CRWWebUISchemeManagerTest, HostPinnedAllowsPinnedHostAndResources) {
  CRWWebUISchemeHandler* scheme_handler =
      CreateHostPinnedSchemeHandler("TestPage");
  id web_view = OCMClassMock([WKWebView class]);
  // Forge unrelated webView.URL to verify host-pinned mode ignores it.
  OCMStub([web_view URL])
      .andReturn([NSURL URLWithString:@"testwebui://otherpage/"]);

  const std::string scheme(kTestWebUIScheme);
  const std::vector<std::string> allowed_urls = {
      scheme + "://testpage/",
      scheme + "://testpage/script.js",
      scheme + "://resources/js/cr.js",
  };

  // Forged mainDocumentURL should be ignored in host-pinned mode.
  NSURL* evil_main_document_url =
      [NSURL URLWithString:@"https://evil.example/"];
  for (const std::string& url_str : allowed_urls) {
    FakeSchemeTask* task = [[FakeSchemeTask alloc] init];
    NSMutableURLRequest* request = [NSMutableURLRequest
        requestWithURL:[NSURL URLWithString:base::SysUTF8ToNSString(url_str)]];
    request.mainDocumentURL = evil_main_document_url;
    task.request = request;

    [scheme_handler webView:web_view startURLSchemeTask:task];
    RespondWithData(GURL(url_str), "ok");

    EXPECT_TRUE(task.receivedData) << url_str;
    EXPECT_FALSE(task.receivedError) << url_str;
  }
}

// Tests that a host-pinned CRWWebUISchemeHandler rejects other WebUI hosts,
// subdomain-spoofed resources hosts, and non-app-specific schemes even when
// webView.URL and mainDocumentURL are forged to the pinned host.
TEST_F(CRWWebUISchemeManagerTest, HostPinnedRejectsOtherHostsAndSchemes) {
  CRWWebUISchemeHandler* scheme_handler =
      CreateHostPinnedSchemeHandler("testpage");
  NSURL* web_ui_url = GetWebUIURL();
  id web_view = OCMClassMock([WKWebView class]);
  OCMStub([web_view URL]).andReturn(web_ui_url);

  const std::string scheme(kTestWebUIScheme);
  const std::vector<std::string> blocked_urls = {
      scheme + "://otherpage/",
      scheme + "://otherpage/secret.js",
      scheme + "://evil.resources/x.js",
      "https://testpage/",
      scheme + "://testpage:8080/",
      scheme + "://testpage:/",
      scheme + "://user@testpage/",
      scheme + "://@testpage/",
      scheme + "://testpage\\@otherpage/",
      scheme + "://otherpage\\@testpage/",
      scheme + "://%74estpage/",
      scheme + "://%72esources/js/cr.js",
  };

  for (const std::string& url_str : blocked_urls) {
    NSURL* url = [NSURL URLWithString:base::SysUTF8ToNSString(url_str)];
    ASSERT_TRUE(url) << url_str;
    FakeSchemeTask* task = [[FakeSchemeTask alloc] init];
    NSMutableURLRequest* request = [NSMutableURLRequest requestWithURL:url];
    request.mainDocumentURL = web_ui_url;
    task.request = request;

    [scheme_handler webView:web_view startURLSchemeTask:task];

    EXPECT_FALSE(task.receivedData) << url_str;
    EXPECT_TRUE(task.receivedError) << url_str;
    EXPECT_EQ(NSURLErrorNoPermissionsToReadFile, task.error.code) << url_str;
  }
}

// Tests that a host-pinned CRWWebUISchemeHandler safely fails tasks with a nil
// request URL without crashing when building the NSError.
TEST_F(CRWWebUISchemeManagerTest, HostPinnedRejectsNilRequestURL) {
  CRWWebUISchemeHandler* scheme_handler =
      CreateHostPinnedSchemeHandler("testpage");
  id web_view = OCMClassMock([WKWebView class]);

  FakeSchemeTask* task = [[FakeSchemeTask alloc] init];
  task.request = [[NSURLRequest alloc] init];
  ASSERT_EQ(nil, task.request.URL);

  [scheme_handler webView:web_view startURLSchemeTask:task];

  EXPECT_FALSE(task.receivedData);
  EXPECT_TRUE(task.receivedError);
  EXPECT_EQ(NSURLErrorNoPermissionsToReadFile, task.error.code);
  EXPECT_EQ(nil, task.error.userInfo[NSURLErrorFailingURLErrorKey]);
}

// Tests that a host-pinned CRWWebUISchemeHandler propagates factory error codes
// (e.g., NSURLErrorNotConnectedToInternet for offline/dino host).
TEST_F(CRWWebUISchemeManagerTest, HostPinnedPropagatesFactoryErrorCode) {
  CRWWebUISchemeHandler* scheme_handler =
      CreateHostPinnedSchemeHandler(kOfflineHost);
  id web_view = OCMClassMock([WKWebView class]);

  FakeSchemeTask* task = [[FakeSchemeTask alloc] init];
  NSString* url_str = base::SysUTF8ToNSString(std::string(kTestWebUIScheme) +
                                              "://" + kOfflineHost + "/");
  task.request = [NSURLRequest requestWithURL:[NSURL URLWithString:url_str]];

  [scheme_handler webView:web_view startURLSchemeTask:task];

  EXPECT_FALSE(task.receivedData);
  EXPECT_TRUE(task.receivedError);
  EXPECT_EQ(NSURLErrorNotConnectedToInternet, task.error.code);
}

}  // namespace web
