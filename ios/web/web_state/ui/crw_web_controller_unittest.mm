// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/web_state/ui/crw_web_controller.h"

#import <WebKit/WebKit.h>

#import <cmath>
#import <memory>
#import <optional>
#import <string_view>
#import <utility>

#import "base/apple/bridging.h"
#import "base/apple/bundle_locations.h"
#import "base/apple/foundation_util.h"
#import "base/apple/scoped_cftyperef.h"
#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/scoped_observation.h"
#import "base/strings/sys_string_conversions.h"
#import "base/strings/utf_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_timeouts.h"
#import "components/test/ios/test_utils.h"
#import "ios/testing/ocmock_complex_type_helper.h"
#import "ios/web/common/features.h"
#import "ios/web/common/uikit_ui_util.h"
#import "ios/web/js_messaging/web_view_js_utils.h"
#import "ios/web/navigation/block_universal_links_buildflags.h"
#import "ios/web/navigation/crw_error_page_helper.h"
#import "ios/web/navigation/crw_navigation_item_holder.h"
#import "ios/web/navigation/crw_web_view_navigation_observer.h"
#import "ios/web/navigation/crw_wk_navigation_handler.h"
#import "ios/web/navigation/crw_wk_navigation_states.h"
#import "ios/web/navigation/navigation_context_impl.h"
#import "ios/web/navigation/navigation_item_impl.h"
#import "ios/web/navigation/navigation_manager_impl.h"
#import "ios/web/navigation/wk_navigation_action_policy_util.h"
#import "ios/web/public/download/crw_web_view_download.h"
#import "ios/web/public/download/download_controller.h"
#import "ios/web/public/download/download_task.h"
#import "ios/web/public/navigation/referrer.h"
#import "ios/web/public/navigation/web_state_policy_decider_bridge.h"
#import "ios/web/public/test/fakes/crw_fake_web_state_policy_decider.h"
#import "ios/web/public/test/fakes/fake_browser_state.h"
#import "ios/web/public/test/fakes/fake_download_controller_delegate.h"
#import "ios/web/public/test/fakes/fake_web_client.h"
#import "ios/web/public/test/fakes/fake_web_state_delegate.h"
#import "ios/web/public/test/fakes/fake_web_state_observer.h"
#import "ios/web/public/test/fakes/fake_web_state_policy_decider.h"
#import "ios/web/public/test/web_view_content_test_util.h"
#import "ios/web/public/ui/crw_web_view_proxy.h"
#import "ios/web/public/ui/crw_web_view_scroll_view_proxy.h"
#import "ios/web/public/web_state_observer.h"
#import "ios/web/public/webui/web_ui_ios_controller.h"
#import "ios/web/public/webui/web_ui_ios_controller_factory.h"
#import "ios/web/security/wk_web_view_security_util.h"
#import "ios/web/test/cert_test_util.h"
#import "ios/web/test/fakes/crw_fake_back_forward_list.h"
#import "ios/web/test/fakes/crw_fake_web_view_content_view.h"
#import "ios/web/test/fakes/crw_fake_wk_navigation_action.h"
#import "ios/web/test/test_url_constants.h"
#import "ios/web/test/web_test_with_web_controller.h"
#import "ios/web/test/wk_web_view_crash_utils.h"
#import "ios/web/web_state/crw_web_view.h"
#import "ios/web/web_state/ui/crw_content_view.h"
#import "ios/web/web_state/ui/crw_web_controller.h"
#import "ios/web/web_state/ui/crw_web_controller_container_view.h"
#import "ios/web/web_state/ui/crw_web_view_content_view.h"
#import "ios/web/web_state/web_state_impl.h"
#import "net/base/apple/url_conversions.h"
#import "net/cert/x509_util_apple.h"
#import "net/ssl/ssl_info.h"
#import "net/test/cert_test_util.h"
#import "net/test/embedded_test_server/default_handlers.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "net/test/test_data_directory.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "third_party/ocmock/ocmock_extensions.h"
#import "url/scheme_host_port.h"
#import "url/url_constants.h"

@interface CRWWebController (Testing)
@property(nonatomic, readonly) CRWWKNavigationHandler* navigationHandler;
- (void)setWebView:(WKWebView*)webView;
- (void)webViewSecurityFeaturesDidChange;
@end

@interface CRWWKNavigationHandler (Testing)
@property(nonatomic, copy) NSURL* allowedErrorPageFileURL;
@end

@interface CRWWebController (KVOForgeryTesting)
// Exposes the observer that receives WKWebView KVO notifications so tests can
// deliver a URL-change notification exactly as Foundation would when the
// WebContent process updates WKWebView.URL.
@property(nonatomic, strong, readonly)
    CRWWebViewNavigationObserver* webViewNavigationObserver;
@end
@interface FakeWKFrameInfo : NSObject <NSCopying>
@property(nonatomic, assign, getter=isMainFrame) BOOL mainFrame;
@property(nonatomic, weak) WKWebView* webView;
@property(nonatomic, strong) WKSecurityOrigin* securityOrigin;
@end

@implementation FakeWKFrameInfo
@synthesize mainFrame = _mainFrame;

- (id)copyWithZone:(NSZone*)zone {
  FakeWKFrameInfo* copy = [[[self class] allocWithZone:zone] init];
  copy.mainFrame = self.mainFrame;
  copy.webView = self.webView;
  copy.securityOrigin = self.securityOrigin;
  return copy;
}
@end

using base::test::ios::kWaitForJSCompletionTimeout;
using base::test::ios::kWaitForPageLoadTimeout;
using base::test::ios::WaitUntilConditionOrTimeout;

// Subclass of `CRWWebView` to check that the observers are removed when the web
// state is destroyed.
@interface CRWFakeWKWebViewObserverCount : CRWWebView

// Array storing the different key paths observed.
@property(nonatomic, strong) NSMutableArray<NSString*>* keyPaths;
// Whether there was observers when the WebView was stopped.
@property(nonatomic, assign) BOOL hadObserversWhenStopping;

@end

@implementation CRWFakeWKWebViewObserverCount

- (void)stopLoading {
  [super stopLoading];
  self.hadObserversWhenStopping =
      self.hadObserversWhenStopping || self.keyPaths.count > 0;
}

- (void)removeObserver:(NSObject*)observer forKeyPath:(NSString*)keyPath {
  [super removeObserver:observer forKeyPath:keyPath];
  [self.keyPaths removeObject:keyPath];
}

- (void)addObserver:(NSObject*)observer
         forKeyPath:(NSString*)keyPath
            options:(NSKeyValueObservingOptions)options
            context:(void*)context {
  [super addObserver:observer
          forKeyPath:keyPath
             options:options
             context:context];
  if (!self.keyPaths) {
    self.keyPaths = [[NSMutableArray alloc] init];
  }
  [self.keyPaths addObject:keyPath];
}

@end

namespace web {
namespace {

// Syntactically invalid URL per rfc3986.
const char kInvalidURL[] = "http://%3";

const char kTestDataURL[] = "data:text/html,";

const char kTestURLString[] = "http://www.google.com/";
const char kTestAppSpecificURL[] = "testwebui://test/";
const char kTestAttackerURL[] = "https://attacker.example/";

const char kTestMimeType[] = "application/vnd.test";

// Returns HTML for an optionally zoomable test page with `zoom_state`.
enum PageScalabilityType {
  PAGE_SCALABILITY_DISABLED = 0,
  PAGE_SCALABILITY_ENABLED,
};

// Tolerance for comparing sRGB color components read back from WebKit.
constexpr CGFloat kColorComponentTolerance = 0.01;

// Returns whether `color` is an opaque sRGB color matching `expected_red`,
// `expected_green`, and `expected_blue` within `kColorComponentTolerance`.
bool IsOpaqueColor(UIColor* color,
                   CGFloat expected_red,
                   CGFloat expected_green,
                   CGFloat expected_blue) {
  CGFloat red = 0;
  CGFloat green = 0;
  CGFloat blue = 0;
  CGFloat alpha = 0;
  if (![color getRed:&red green:&green blue:&blue alpha:&alpha]) {
    return false;
  }
  return std::abs(red - expected_red) < kColorComponentTolerance &&
         std::abs(green - expected_green) < kColorComponentTolerance &&
         std::abs(blue - expected_blue) < kColorComponentTolerance &&
         std::abs(alpha - 1) < kColorComponentTolerance;
}

// Records `UnderPageBackgroundColorChanged()` notifications and the color
// observed when each notification fires.
class UnderPageBackgroundColorObserver : public WebStateObserver {
 public:
  UnderPageBackgroundColorObserver() = default;

  UnderPageBackgroundColorObserver(const UnderPageBackgroundColorObserver&) =
      delete;
  UnderPageBackgroundColorObserver& operator=(
      const UnderPageBackgroundColorObserver&) = delete;

  int color_change_count() const { return color_change_count_; }
  UIColor* notified_color() const { return notified_color_; }

  void Reset() {
    color_change_count_ = 0;
    notified_color_ = nil;
  }

  // WebStateObserver overrides:
  void UnderPageBackgroundColorChanged(WebState* web_state) override {
    color_change_count_++;
    notified_color_ = web_state->GetUnderPageBackgroundColor();
  }
  void WebStateDestroyed(WebState* web_state) override { NOTREACHED(); }

 private:
  int color_change_count_ = 0;
  UIColor* notified_color_ = nil;
};

}  // namespace

// Test fixture for testing CRWWebController. Stubs out web view.
class CRWWebControllerTest : public WebTestWithWebController {
 protected:
  CRWWebControllerTest()
      : WebTestWithWebController(std::make_unique<FakeWebClient>()) {}

  void SetUp() override {
    WebTestWithWebController::SetUp();

    fake_wk_list_ = [[CRWFakeBackForwardList alloc] init];
    mock_web_view_ = CreateMockWebView(fake_wk_list_);
    scroll_view_ = [[UIScrollView alloc] init];
    SetWebViewURL(@(kTestURLString));
    [[[mock_web_view_ stub] andReturn:scroll_view_] scrollView];

    CRWFakeWebViewContentView* web_view_content_view =
        [[CRWFakeWebViewContentView alloc] initWithMockWebView:mock_web_view_
                                                    scrollView:scroll_view_];
    [web_controller() injectWebViewContentView:web_view_content_view];
    // navigation_delegate_ should have been set by the web controller.
    ASSERT_TRUE(navigation_delegate_ != nil);
  }

  void TearDown() override {
    EXPECT_OCMOCK_VERIFY(mock_web_view_);
    [web_controller() resetInjectedWebViewContentView];
    WebTestWithWebController::TearDown();
  }

  FakeWebClient* GetWebClient() override {
    return static_cast<FakeWebClient*>(
        WebTestWithWebController::GetWebClient());
  }

  // The value for web view OCMock objects to expect for `-setFrame:`.
  CGRect GetExpectedWebViewFrame() const {
    CGSize container_view_size = GetAnyKeyWindow().bounds.size;

    container_view_size.height -= CGRectGetHeight(
        GetAnyKeyWindow().windowScene.statusBarManager.statusBarFrame);
    return {CGPointZero, container_view_size};
  }

  void SetWebViewURL(NSString* url_string) {
    test_url_ = [NSURL URLWithString:url_string];
  }

  // Sets the server trust of the web view to a trust for the test certificate
  // `cert_file_name` and `host`, and returns the certificate. If
  // `trust_test_root` is true, the trust is anchored to the test root
  // certificate so that its evaluation succeeds.
  scoped_refptr<net::X509Certificate> SetWebViewServerTrust(
      std::string_view cert_file_name,
      NSString* host,
      bool trust_test_root) {
    scoped_refptr<net::X509Certificate> cert =
        net::ImportCertFromFile(net::GetTestCertsDirectory(), cert_file_name);
    base::apple::ScopedCFTypeRef<CFMutableArrayRef> chain(
        net::x509_util::CreateSecCertificateArrayForX509Certificate(
            cert.get()));
    server_trust_ = CreateServerTrustFromChain(
        base::apple::CFToNSPtrCast(chain.get()), host);
    if (trust_test_root) {
      scoped_refptr<net::X509Certificate> root = net::ImportCertFromFile(
          net::GetTestCertsDirectory(), "root_ca_cert.pem");
      base::apple::ScopedCFTypeRef<CFMutableArrayRef> anchors(
          net::x509_util::CreateSecCertificateArrayForX509Certificate(
              root.get()));
      SecTrustSetAnchorCertificates(server_trust_.get(), anchors.get());
    }
    return cert;
  }

  // Commits a navigation to `url` and waits until the SSL status of its item
  // is computed.
  NavigationItem* CommitNavigationAndWaitForSSLStatus(NSString* url) {
    SetWebViewURL(url);
    [navigation_delegate_ webView:mock_web_view_
        didStartProvisionalNavigation:nil];
    [fake_wk_list_ setCurrentURL:url];
    [navigation_delegate_ webView:mock_web_view_ didCommitNavigation:nil];
    NavigationItem* item =
        web_state()->GetNavigationManager()->GetLastCommittedItem();
    EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForActionTimeout, ^{
          return item->GetSSL().security_style != SECURITY_STYLE_UNKNOWN;
        }));
    return item;
  }

  // Creates WebView mock.
  UIView* CreateMockWebView(CRWFakeBackForwardList* wk_list) {
    CRWWebView* result = [OCMockObject mockForClass:[CRWWebView class]];

    OCMStub([result backForwardList]).andReturn(wk_list);
    // This uses `andDo` rather than `andReturn` since the URL it returns needs
    // to change when `test_url_` changes.
    OCMStub([result URL]).andDo(^(NSInvocation* invocation) {
      [invocation setReturnValue:&test_url_];
    });
    OCMStub([result
        setNavigationDelegate:AssignValueToVariable(navigation_delegate_)]);
    OCMStub([result serverTrust]).andDo(^(NSInvocation* invocation) {
      SecTrustRef trust = server_trust_.get();
      [invocation setReturnValue:&trust];
    });
    OCMStub([result setUIDelegate:AssignValueToVariable(ui_delegate_)]);
    OCMStub([result UIDelegate]).andDo(^(NSInvocation* invocation) {
      id<WKUIDelegate> ui_delegate = ui_delegate_;
      [invocation setReturnValue:&ui_delegate];
    });
    OCMStub([result frame]).andReturn(UIScreen.mainScreen.bounds);
    OCMStub(
        [result setCustomUserAgent:AssignValueToVariable(custom_user_agent_)]);
    OCMStub([result customUserAgent]).andDo(^(NSInvocation* invocation) {
      [invocation setReturnValue:&custom_user_agent_];
    });
    OCMStub([static_cast<WKWebView*>(result) loadRequest:OCMOCK_ANY]);
    OCMStub([static_cast<WKWebView*>(result) loadFileURL:OCMOCK_ANY
                                 allowingReadAccessToURL:OCMOCK_ANY]);
    OCMStub([result setFrame:GetExpectedWebViewFrame()]);
    OCMStub([result addObserver:OCMOCK_ANY
                     forKeyPath:OCMOCK_ANY
                        options:0
                        context:nullptr]);
    OCMStub([result removeObserver:OCMOCK_ANY forKeyPath:OCMOCK_ANY]);
    if (@available(iOS 17.0, *)) {
      OCMStub([result registerForTraitChanges:OCMOCK_ANY
                                   withTarget:OCMOCK_ANY
                                       action:[OCMArg anySelector]]);
    }
    OCMStub([result evaluateJavaScript:OCMOCK_ANY
                     completionHandler:OCMOCK_ANY]);
    OCMStub([result evaluateJavaScript:OCMOCK_ANY
                               inFrame:OCMOCK_ANY
                        inContentWorld:OCMOCK_ANY
                     completionHandler:OCMOCK_ANY]);
    OCMStub([result allowsBackForwardNavigationGestures]);
    OCMStub([result setAllowsBackForwardNavigationGestures:NO]);
    OCMStub([result setAllowsBackForwardNavigationGestures:YES]);
    OCMStub([result allowsLinkPreview]);
    OCMStub([result setAllowsLinkPreview:NO]);
    OCMStub([result setAllowsLinkPreview:YES]);
    if (@available(iOS 26.0, *)) {
      OCMStub([result obscuredContentInsets])
          .andDo(^(NSInvocation* invocation) {
            [invocation setReturnValue:&mock_web_view_obscured_content_insets_];
          });
    }
    OCMStub([result setShouldSuppressInputViews:NO]);
    OCMStub([result isLoading]);
    OCMStub([result stopLoading]);
    OCMStub([result removeFromSuperview]);
    OCMStub([result hasOnlySecureContent]).andReturn(YES);
    OCMStub([(WKWebView*)result title]).andReturn(@"Title");

    return result;
  }

  using SnapshotCompletionHandler = void (^)(UIImage*, NSError*);

  // Starts a snapshot on `web_controller()`, forwarding the result to
  // `completion`, and returns the handler captured from `mock_web_view_`.
  SnapshotCompletionHandler StartSnapshotAndCaptureHandler(
      void (^completion)(UIImage*)) {
    const CGRect snapshot_rect = CGRectMake(0, 0, 10, 10);
    OCMStub([mock_web_view_ convertRect:snapshot_rect fromView:OCMOCK_ANY])
        .andReturn(snapshot_rect);
    __block SnapshotCompletionHandler captured_completion = nil;
    OCMStub([static_cast<WKWebView*>(mock_web_view_)
        takeSnapshotWithConfiguration:OCMOCK_ANY
                    completionHandler:[OCMArg checkWithBlock:^BOOL(
                                                  SnapshotCompletionHandler
                                                      handler) {
                      captured_completion = [handler copy];
                      return YES;
                    }]]);
    [web_controller() takeSnapshotWithRect:snapshot_rect completion:completion];

    return captured_completion;
  }

  // Installs a fresh mock web view on `web_controller()`.
  void ReplaceWebView() {
    CRWFakeBackForwardList* replacement_list =
        [[CRWFakeBackForwardList alloc] init];
    replacement_web_view_ = CreateMockWebView(replacement_list);
    UIScrollView* replacement_scroll_view = [[UIScrollView alloc] init];
    OCMStub([replacement_web_view_ scrollView])
        .andReturn(replacement_scroll_view);
    [web_controller() setWebView:replacement_web_view_];
  }

  __weak id<WKNavigationDelegate> navigation_delegate_;
  __weak id<WKUIDelegate> ui_delegate_;
  base::apple::ScopedCFTypeRef<SecTrustRef> server_trust_;
  NSString* custom_user_agent_;
  UIEdgeInsets mock_web_view_obscured_content_insets_ = UIEdgeInsetsZero;
  UIScrollView* scroll_view_;
  id mock_web_view_;
  id replacement_web_view_;
  CRWFakeBackForwardList* fake_wk_list_;
  NSURL* test_url_;
};

// Tests that when a committed but not-yet-finished navigation is cancelled,
// the navigation item's ErrorRetryStateMachine is updated correctly.
TEST_F(CRWWebControllerTest, CancelCommittedNavigation) {
  [[[mock_web_view_ stub] andReturnBool:NO] hasOnlySecureContent];
  [static_cast<WKWebView*>([[mock_web_view_ stub] andReturn:@""]) title];

  WKNavigation* navigation =
      static_cast<WKNavigation*>([[NSObject alloc] init]);
  SetWebViewURL(@"http://chromium.test");
  [navigation_delegate_ webView:mock_web_view_
      didStartProvisionalNavigation:navigation];
  [fake_wk_list_ setCurrentURL:@"http://chromium.test"];
  [navigation_delegate_ webView:mock_web_view_ didCommitNavigation:navigation];
  NSError* error = [NSError errorWithDomain:NSURLErrorDomain
                                       code:NSURLErrorCancelled
                                   userInfo:nil];
  [navigation_delegate_ webView:mock_web_view_
              didFailNavigation:navigation
                      withError:error];
}

// Tests that a server trust change notified before the commit of a new
// document, as WebKit does, does not update the SSL status of the previous
// document's item.
TEST_F(CRWWebControllerTest, ServerTrustChangeBeforeCommitIgnoresPreviousItem) {
  [static_cast<WKWebView*>([[mock_web_view_ stub] andReturn:@""]) title];
  scoped_refptr<net::X509Certificate> cert_a = SetWebViewServerTrust(
      "ok_cert.pem", @"127.0.0.1", /*trust_test_root=*/true);
  NavigationItem* item_a =
      CommitNavigationAndWaitForSSLStatus(@"https://127.0.0.1/");
  ASSERT_TRUE(item_a);
  ASSERT_EQ(SECURITY_STYLE_AUTHENTICATED, item_a->GetSSL().security_style);
  ASSERT_TRUE(item_a->GetSSL().certificate);
  ASSERT_TRUE(item_a->GetSSL().certificate->EqualsExcludingChain(cert_a.get()));

  // Renderer-initiated navigation to b.test, with WebKit's ordering of the
  // server trust KVO before `webView:didCommitNavigation:`.
  SetWebViewURL(@"https://b.test/");
  [navigation_delegate_ webView:mock_web_view_
      didStartProvisionalNavigation:nil];
  scoped_refptr<net::X509Certificate> cert_b = SetWebViewServerTrust(
      "expired_cert.pem", @"b.test", /*trust_test_root=*/false);
  [web_controller() webViewSecurityFeaturesDidChange];
  [fake_wk_list_ setCurrentURL:@"https://b.test/"];
  [navigation_delegate_ webView:mock_web_view_ didCommitNavigation:nil];
  NavigationItem* item_b =
      web_state()->GetNavigationManager()->GetLastCommittedItem();
  ASSERT_NE(item_a, item_b);
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForActionTimeout, /*run_message_loop=*/true, ^{
        return item_b->GetSSL().security_style != SECURITY_STYLE_UNKNOWN;
      }));
  EXPECT_EQ("b.test", item_b->GetURL().GetHost());
  ASSERT_TRUE(item_b->GetSSL().certificate);
  EXPECT_TRUE(item_b->GetSSL().certificate->EqualsExcludingChain(cert_b.get()));
  ASSERT_TRUE(item_a->GetSSL().certificate);
  EXPECT_TRUE(item_a->GetSSL().certificate->EqualsExcludingChain(cert_a.get()));
}

// Tests that a server trust change for the current document updates the SSL
// status of the last committed item on the next run loop iteration when
// `kDeferSSLStatusUpdateOnSecurityFeaturesChange` is enabled.
TEST_F(CRWWebControllerTest, ServerTrustChangeUpdatesCurrentItem) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      web::features::kDeferSSLStatusUpdateOnSecurityFeaturesChange);
  [static_cast<WKWebView*>([[mock_web_view_ stub] andReturn:@""]) title];
  scoped_refptr<net::X509Certificate> initial_cert = SetWebViewServerTrust(
      "ok_cert.pem", @"127.0.0.1", /*trust_test_root=*/true);
  NavigationItem* item =
      CommitNavigationAndWaitForSSLStatus(@"https://127.0.0.1/");
  ASSERT_TRUE(item);
  ASSERT_EQ(SECURITY_STYLE_AUTHENTICATED, item->GetSSL().security_style);
  ASSERT_TRUE(item->GetSSL().certificate);
  ASSERT_TRUE(
      item->GetSSL().certificate->EqualsExcludingChain(initial_cert.get()));

  scoped_refptr<net::X509Certificate> new_cert = SetWebViewServerTrust(
      "expired_cert.pem", @"127.0.0.1", /*trust_test_root=*/false);
  [web_controller() webViewSecurityFeaturesDidChange];
  EXPECT_TRUE(
      item->GetSSL().certificate->EqualsExcludingChain(initial_cert.get()));

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForActionTimeout, /*run_message_loop=*/true, ^{
        return item->GetSSL().certificate &&
               item->GetSSL().certificate->EqualsExcludingChain(new_cert.get());
      }));
}

// Tests that a server trust change for the current document synchronously
// updates the SSL status of the last committed item when
// `kDeferSSLStatusUpdateOnSecurityFeaturesChange` is disabled.
TEST_F(CRWWebControllerTest,
       ServerTrustChangeUpdatesCurrentItemSynchronouslyWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      web::features::kDeferSSLStatusUpdateOnSecurityFeaturesChange);
  [static_cast<WKWebView*>([[mock_web_view_ stub] andReturn:@""]) title];
  scoped_refptr<net::X509Certificate> initial_cert = SetWebViewServerTrust(
      "ok_cert.pem", @"127.0.0.1", /*trust_test_root=*/true);
  NavigationItem* item =
      CommitNavigationAndWaitForSSLStatus(@"https://127.0.0.1/");
  ASSERT_TRUE(item);
  ASSERT_EQ(SECURITY_STYLE_AUTHENTICATED, item->GetSSL().security_style);
  ASSERT_TRUE(item->GetSSL().certificate);
  ASSERT_TRUE(
      item->GetSSL().certificate->EqualsExcludingChain(initial_cert.get()));

  scoped_refptr<net::X509Certificate> new_cert = SetWebViewServerTrust(
      "expired_cert.pem", @"127.0.0.1", /*trust_test_root=*/false);
  [web_controller() webViewSecurityFeaturesDidChange];
  ASSERT_TRUE(item->GetSSL().certificate);
  EXPECT_TRUE(item->GetSSL().certificate->EqualsExcludingChain(new_cert.get()));
}

// Tests returning pending item stored in navigation context.
TEST_F(CRWWebControllerTest, TestPendingItem) {
  ASSERT_FALSE([web_controller() lastPendingItemForNewNavigation]);

  // Create pending item by simulating a renderer-initiated navigation.
  [navigation_delegate_ webView:mock_web_view_
      didStartProvisionalNavigation:nil];

  NavigationItemImpl* item = [web_controller() lastPendingItemForNewNavigation];

  ASSERT_TRUE(item);
  EXPECT_EQ(kTestURLString, item->GetURL());
}

// Tests that loading a `javascript:` URL leaves `about:blank`, not the
// `javascript:` URL, on the pending item.
TEST_F(CRWWebControllerTest, LoadCurrentURLWithJavaScriptURLLoadsAboutBlank) {
  NavigationManager::WebLoadParams params(GURL("javascript:alert(1)"));
  params.transition_type = ui::PAGE_TRANSITION_TYPED;
  web_state()->GetNavigationManager()->LoadURLWithParams(params);

  EXPECT_FALSE(web_state()->GetVisibleURL().SchemeIs(url::kJavaScriptScheme));
  NavigationItem* pending_item =
      web_state()->GetNavigationManager()->GetPendingItem();
  ASSERT_TRUE(pending_item);
  EXPECT_EQ(GURL(url::kAboutBlankURL), pending_item->GetURL());
  EXPECT_EQ(GURL(url::kAboutBlankURL), pending_item->GetVirtualURL());
}

// Tests that loading a `view-source:javascript:` URL does not unwrap it into a
// `javascript:` URL on the pending item.
TEST_F(CRWWebControllerTest,
       LoadCurrentURLWithViewSourceJavaScriptURLDoesNotUnwrapJavaScript) {
  const GURL view_source_js_url("view-source:javascript:alert(1)");
  NavigationManager::WebLoadParams params(view_source_js_url);
  params.transition_type = ui::PAGE_TRANSITION_TYPED;
  web_state()->GetNavigationManager()->LoadURLWithParams(params);

  EXPECT_FALSE(web_state()->GetVisibleURL().SchemeIs(url::kJavaScriptScheme));
  NavigationItem* pending_item =
      web_state()->GetNavigationManager()->GetPendingItem();
  ASSERT_TRUE(pending_item);
  EXPECT_EQ(view_source_js_url, pending_item->GetURL());
  EXPECT_EQ(view_source_js_url, pending_item->GetVirtualURL());
}

// Tests allowsBackForwardNavigationGestures default value and negating this
// property.
TEST_F(CRWWebControllerTest, SetAllowsBackForwardNavigationGestures) {
  EXPECT_TRUE(web_controller().allowsBackForwardNavigationGestures);
  web_controller().allowsBackForwardNavigationGestures = NO;
  EXPECT_FALSE(web_controller().allowsBackForwardNavigationGestures);
}

// Tests allowsLinkPreview default value and negating this property.
TEST_F(CRWWebControllerTest, SetAllowsLinkPreview) {
  EXPECT_TRUE(web_controller().allowsLinkPreview);
  web_controller().allowsLinkPreview = NO;
  EXPECT_FALSE(web_controller().allowsLinkPreview);
}

// Tests obscuredContentInsets default value and setting this property.
TEST_F(CRWWebControllerTest, SetObscuredContentInsets) {
  if (@available(iOS 26.0, *)) {
    ASSERT_TRUE(UIEdgeInsetsEqualToEdgeInsets(
        UIEdgeInsetsZero, web_controller().obscuredContentInsets));
    UIEdgeInsets test_insets = UIEdgeInsetsMake(10, 20, 30, 40);
    OCMExpect([mock_web_view_ setObscuredContentInsets:test_insets])
        .andDo(^(NSInvocation* invocation) {
          mock_web_view_obscured_content_insets_ = test_insets;
        });
    web_controller().obscuredContentInsets = test_insets;
    EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(
        test_insets, web_controller().obscuredContentInsets));
  }
}

// Tests that unconfigured obscuredContentInsets does not overwrite
// existing webView obscuredContentInsets.
TEST_F(CRWWebControllerTest, UnsetObscuredContentInsetsPreservesWebViewInsets) {
  if (@available(iOS 26.0, *)) {
    [web_controller() setWebView:nil];
    UIEdgeInsets external_insets = UIEdgeInsetsMake(10, 20, 30, 40);
    mock_web_view_obscured_content_insets_ = external_insets;

    OCMReject([mock_web_view_ setObscuredContentInsets:UIEdgeInsetsZero]);
    [web_controller() setWebView:mock_web_view_];

    EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(
        external_insets, web_controller().obscuredContentInsets));
  }
}

// Tests `shouldSuppressInputViews` default value, toggling this property, and
// propagating the state when creating a new web view.
TEST_F(CRWWebControllerTest, SetShouldSuppressInputViews) {
  EXPECT_FALSE(web_controller().shouldSuppressInputViews);

  OCMExpect([mock_web_view_ setShouldSuppressInputViews:YES]);
  web_controller().shouldSuppressInputViews = YES;
  EXPECT_TRUE(web_controller().shouldSuppressInputViews);
  EXPECT_OCMOCK_VERIFY(mock_web_view_);

  [web_controller() removeWebView];
  EXPECT_TRUE(web_controller().shouldSuppressInputViews);

  CRWWebView* created_web_view = base::apple::ObjCCastStrict<CRWWebView>(
      [web_controller() ensureWebViewCreated]);
  ASSERT_TRUE(created_web_view);
  EXPECT_TRUE(created_web_view.shouldSuppressInputViews);

  web_controller().shouldSuppressInputViews = NO;
  EXPECT_FALSE(web_controller().shouldSuppressInputViews);
  EXPECT_FALSE(created_web_view.shouldSuppressInputViews);

  web_controller().shouldSuppressInputViews = YES;
  EXPECT_TRUE(web_controller().shouldSuppressInputViews);
  EXPECT_TRUE(created_web_view.shouldSuppressInputViews);
}

// Tests `extendsContentIntoSafeArea` default value and toggling it to fill the
// container's full bounds instead of insetting by `safeAreaInsets`.
TEST_F(CRWWebControllerTest, SetExtendsContentIntoSafeArea) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(web::features::kSmoothScrollingDefault);

  EXPECT_FALSE(web_controller().extendsContentIntoSafeArea);

  CRWWebControllerContainerView* container_view =
      base::apple::ObjCCastStrict<CRWWebControllerContainerView>(
          web_controller().view);
  container_view.frame = CGRectMake(0, 0, 300, 500);

  const UIEdgeInsets safe_area_insets = UIEdgeInsetsMake(44, 0, 34, 0);
  id mock_container_view = OCMPartialMock(container_view);
  OCMStub([mock_container_view safeAreaInsets]).andReturn(safe_area_insets);

  [container_view setNeedsLayout];
  [container_view layoutIfNeeded];
  EXPECT_FALSE(container_view.extendsContentIntoSafeArea);
  EXPECT_TRUE(CGRectEqualToRect(
      UIEdgeInsetsInsetRect(container_view.bounds, safe_area_insets),
      container_view.webViewContentView.frame));

  web_controller().extendsContentIntoSafeArea = YES;
  [container_view layoutIfNeeded];
  EXPECT_TRUE(web_controller().extendsContentIntoSafeArea);
  EXPECT_TRUE(container_view.extendsContentIntoSafeArea);
  EXPECT_TRUE(CGRectEqualToRect(container_view.bounds,
                                container_view.webViewContentView.frame));

  web_controller().extendsContentIntoSafeArea = NO;
  [container_view layoutIfNeeded];
  EXPECT_FALSE(container_view.extendsContentIntoSafeArea);
  EXPECT_TRUE(CGRectEqualToRect(
      UIEdgeInsetsInsetRect(container_view.bounds, safe_area_insets),
      container_view.webViewContentView.frame));

  [mock_container_view stopMocking];
}

// Tests that setting `extendsContentIntoSafeArea` before the container view is
// created applies once the container view is lazily instantiated.
TEST_F(CRWWebControllerTest, ExtendsContentIntoSafeAreaBeforeContainerView) {
  WebState::CreateParams params(GetBrowserState());
  std::unique_ptr<WebState> local_web_state = WebState::Create(params);
  local_web_state->GetWebViewProxy().extendsContentIntoSafeArea = YES;
  CRWWebControllerContainerView* lazy_container_view =
      base::apple::ObjCCastStrict<CRWWebControllerContainerView>(
          local_web_state->GetView());
  EXPECT_TRUE(lazy_container_view.extendsContentIntoSafeArea);
}

// Tests that a web view is created after calling -[ensureWebViewCreated] and
// check its user agent.
TEST_F(CRWWebControllerTest, WebViewCreatedAfterEnsureWebViewCreated) {
  FakeWebClient* web_client = static_cast<FakeWebClient*>(GetWebClient());

  [web_controller() removeWebView];
  WKWebView* web_view = [web_controller() ensureWebViewCreated];
  EXPECT_TRUE(web_view);
  EXPECT_NSEQ(
      base::SysUTF8ToNSString(web_client->GetUserAgent(UserAgentType::MOBILE)),
      web_view.customUserAgent);

  web_client->SetDefaultUserAgent(UserAgentType::DESKTOP);
  [web_controller() removeWebView];
  web_view = [web_controller() ensureWebViewCreated];
  EXPECT_NSEQ(
      base::SysUTF8ToNSString(web_client->GetUserAgent(UserAgentType::DESKTOP)),
      web_view.customUserAgent);
}

// Tests that loadSimulatedRequest automatically creates and sets up a standard
// WKWebView if none exists.
TEST_F(CRWWebControllerTest, EnsureWebViewCreatedDuringLoadSimulatedRequest) {
  // Remove the injected mock web view first so the controller has no active
  // WKWebView.
  [web_controller() removeWebView];

  CRWWebControllerContainerView* container_view =
      base::apple::ObjCCastStrict<CRWWebControllerContainerView>(
          web_controller().view);
  ASSERT_EQ(nil, container_view.webViewContentView.webView);

  GURL simulated_url("http://simulated.test");
  [web_controller() loadSimulatedRequest:simulated_url
                      responseHTMLString:@"<html><body>Content</body></html>"];

  // Verify that a real WKWebView has been created.
  UIView* web_view = container_view.webViewContentView.webView;
  ASSERT_NE(nil, web_view);
  EXPECT_TRUE([web_view isKindOfClass:[WKWebView class]]);
}

// Tests that `viewportFitCover` is forwarded to active and newly displayed
// content views, preserved across non-shutdown resets, and cleared on shutdown.
TEST_F(CRWWebControllerTest, ViewportFitCoverForwardingAndReset) {
  CRWWebControllerContainerView* container_view =
      base::apple::ObjCCastStrict<CRWWebControllerContainerView>(
          web_controller().view);
  ASSERT_TRUE(container_view.webViewContentView);
  ASSERT_FALSE(container_view.webViewContentView.viewportFitCover);

  [web_controller() handleViewportFit:YES];
  EXPECT_TRUE(container_view.webViewContentView.viewportFitCover);

  // Non-shutdown reset (e.g. temporarily covering web content) preserves the
  // flag and forwards it when a new content view is displayed.
  [container_view resetContentForShutdown:NO];
  EXPECT_TRUE(container_view.viewportFitCover);
  CRWWebView* replacement_web_view = [[CRWWebView alloc] init];
  CRWWebViewContentView* replacement_content_view =
      [[CRWWebViewContentView alloc]
          initWithWebView:replacement_web_view
               scrollView:replacement_web_view.scrollView
          fullscreenState:CrFullscreenState::kNotInFullScreen];
  [container_view displayWebViewContentView:replacement_content_view];
  EXPECT_TRUE(replacement_content_view.viewportFitCover);

  // Shutdown reset clears the flag without mutating the detached content view.
  [container_view resetContentForShutdown:YES];
  EXPECT_FALSE(container_view.viewportFitCover);
  EXPECT_TRUE(replacement_content_view.viewportFitCover);
}

// Tests that setting UserAgentOverride is reflected in WKWebView during
// navigation.
TEST_F(CRWWebControllerTest, UserAgentOverrideUsedInNavigation) {
  std::string alternate_ua = "Alternate UA";
  web_state()->SetUserAgentOverride(alternate_ua);

  // navigation_delegate_ should have been set by the web controller.
  ASSERT_TRUE(navigation_delegate_ != nil);

  // Trigger a navigation action that would call userAgentForNavigationAction.
  CRWFakeWKNavigationAction* navigation_action =
      [[CRWFakeWKNavigationAction alloc] init];
  navigation_action.request =
      [NSURLRequest requestWithURL:[NSURL URLWithString:@"http://test.com"]];

  [navigation_delegate_ webView:mock_web_view_
      decidePolicyForNavigationAction:navigation_action
                          preferences:[[WKWebpagePreferences alloc] init]
                      decisionHandler:^(WKNavigationActionPolicy policy,
                                        WKWebpagePreferences* prefs){
                      }];

  EXPECT_NSEQ(base::SysUTF8ToNSString(alternate_ua),
              [mock_web_view_ customUserAgent]);

  // An explicit empty string is treated as no override.
  web_state()->SetUserAgentOverride("");
  [navigation_delegate_ webView:mock_web_view_
      decidePolicyForNavigationAction:navigation_action
                          preferences:[[WKWebpagePreferences alloc] init]
                      decisionHandler:^(WKNavigationActionPolicy policy,
                                        WKWebpagePreferences* prefs){
                      }];

  EXPECT_NSEQ(base::SysUTF8ToNSString(
                  GetWebClient()->GetUserAgent(UserAgentType::MOBILE)),
              [mock_web_view_ customUserAgent]);
}

// Tests that the WebView is correctly removed/added from the view hierarchy.
TEST_F(CRWWebControllerTest, RemoveWebViewFromViewHierarchy) {
  // Make sure that the WebController view has a window to avoid stashing the
  // WebView once created.
  [GetAnyKeyWindow() addSubview:web_controller().view];

  // Get the web view.
  [web_controller() removeWebView];
  WKWebView* web_view = [web_controller() ensureWebViewCreated];

  ASSERT_EQ(web_controller().view, web_view.superview.superview);

  [web_controller() removeWebViewFromViewHierarchyForShutdown:NO];
  EXPECT_EQ(nil, web_view.superview.superview);

  [web_controller() addWebViewToViewHierarchy];
  EXPECT_EQ(web_controller().view, web_view.superview.superview);
}

// Tests that `downloadCurrentPageToDestinationPath` method starts downloading
// the current page.
TEST_F(CRWWebControllerTest, DownloadCurrentPageToDestinationPath) {
  NSString* destination = @"/path/to/destination";
  id delegate = OCMStrictProtocolMock(@protocol(CRWWebViewDownloadDelegate));

  __block bool download_started = false;
  id wk_download = OCMStrictClassMock([WKDownload class]);
  [[wk_download expect] setDelegate:[OCMArg any]];
  [[mock_web_view_ stub]
      startDownloadUsingRequest:OCMOCK_ANY
              completionHandler:[OCMArg checkWithBlock:^(void (^completion)(
                                    WKDownload* download)) {
                completion(wk_download);
                download_started = true;
                return YES;
              }]];

  __block id<CRWWebViewDownload> output = nil;
  [web_controller()
      downloadCurrentPageToDestinationPath:destination
                                  delegate:delegate
                                   handler:^(id<CRWWebViewDownload> download) {
                                     output = download;
                                   }];

  EXPECT_NE(nil, output);
  EXPECT_TRUE(download_started);
}

// Tests that `downloadCurrentPageToDestinationPath` method starts downloading
// the current page without a handler.
TEST_F(CRWWebControllerTest,
       DownloadCurrentPageToDestinationPathWithoutHandler) {
  NSString* destination = @"/path/to/destination";
  id delegate = OCMStrictProtocolMock(@protocol(CRWWebViewDownloadDelegate));

  __block bool download_started = false;
  id wk_download = OCMStrictClassMock([WKDownload class]);
  [[wk_download expect] setDelegate:[OCMArg any]];
  [[mock_web_view_ stub]
      startDownloadUsingRequest:OCMOCK_ANY
              completionHandler:[OCMArg checkWithBlock:^(void (^completion)(
                                    WKDownload* download)) {
                completion(wk_download);
                download_started = true;
                return YES;
              }]];

  [web_controller() downloadCurrentPageToDestinationPath:destination
                                                delegate:delegate
                                                 handler:nil];

  EXPECT_TRUE(download_started);
}

// Tests `currentURL` method.
TEST_F(CRWWebControllerTest, CurrentUrl) {
  GURL url("http://chromium.test");
  AddPendingItem(url, ui::PAGE_TRANSITION_TYPED);

  [[[mock_web_view_ stub] andReturnBool:NO] hasOnlySecureContent];
  [static_cast<WKWebView*>([[mock_web_view_ stub] andReturn:@""]) title];
  SetWebViewURL(@"http://chromium.test");

  // Stub out the injection process.
  [[mock_web_view_ stub] evaluateJavaScript:OCMOCK_ANY
                          completionHandler:OCMOCK_ANY];

  // Simulate a page load to trigger a URL update.
  [navigation_delegate_ webView:mock_web_view_
      didStartProvisionalNavigation:nil];
  [fake_wk_list_ setCurrentURL:@"http://chromium.test"];
  [navigation_delegate_ webView:mock_web_view_ didCommitNavigation:nil];

  EXPECT_EQ(url, [web_controller() currentURL]);
}

// Tests that `takeSnapshotWithRect:completion:` delivers the snapshot when the
// web view is unchanged and no error occurred.
TEST_F(CRWWebControllerTest, TakeSnapshotReturnsImageWhenWebViewUnchanged) {
  __block UIImage* result = nil;
  __block bool completion_called = false;
  SnapshotCompletionHandler captured_completion =
      StartSnapshotAndCaptureHandler(^(UIImage* image) {
        result = image;
        completion_called = true;
      });
  ASSERT_TRUE(captured_completion);

  UIImage* expected_image = [[UIImage alloc] init];
  captured_completion(expected_image, nil);
  EXPECT_TRUE(completion_called);
  EXPECT_EQ(result, expected_image);
}

// Tests that `takeSnapshotWithRect:completion:` completes with `nil` when
// WebKit reports an error.
TEST_F(CRWWebControllerTest, TakeSnapshotReturnsNilOnError) {
  __block UIImage* result = nil;
  __block bool completion_called = false;
  SnapshotCompletionHandler captured_completion =
      StartSnapshotAndCaptureHandler(^(UIImage* image) {
        result = image;
        completion_called = true;
      });
  ASSERT_TRUE(captured_completion);

  NSError* error = [NSError errorWithDomain:NSURLErrorDomain
                                       code:NSURLErrorUnknown
                                   userInfo:nil];
  captured_completion([[UIImage alloc] init], error);
  EXPECT_TRUE(completion_called);
  EXPECT_EQ(result, nil);
}

// Tests that `takeSnapshotWithRect:completion:` completes with `nil` when the
// web view is removed before the snapshot callback runs.
TEST_F(CRWWebControllerTest, TakeSnapshotReturnsNilWhenWebViewRemoved) {
  __block UIImage* result = nil;
  __block bool completion_called = false;
  SnapshotCompletionHandler captured_completion =
      StartSnapshotAndCaptureHandler(^(UIImage* image) {
        result = image;
        completion_called = true;
      });
  ASSERT_TRUE(captured_completion);

  [web_controller() removeWebView];
  captured_completion([[UIImage alloc] init], nil);
  EXPECT_TRUE(completion_called);
  EXPECT_EQ(result, nil);

  // Destroy the `WebState` so `TearDown()` skips
  // `resetInjectedWebViewContentView` after `removeWebView` already cleared
  // `_webView`.
  DestroyWebState();
}

// Tests that `takeSnapshotWithRect:completion:` completes with `nil` when the
// web view is replaced before the snapshot callback runs.
TEST_F(CRWWebControllerTest, TakeSnapshotReturnsNilWhenWebViewReplaced) {
  __block UIImage* result = nil;
  __block bool completion_called = false;
  SnapshotCompletionHandler captured_completion =
      StartSnapshotAndCaptureHandler(^(UIImage* image) {
        result = image;
        completion_called = true;
      });
  ASSERT_TRUE(captured_completion);

  ReplaceWebView();
  captured_completion([[UIImage alloc] init], nil);
  EXPECT_TRUE(completion_called);
  EXPECT_EQ(result, nil);
}

// Tests that `takeSnapshotWithRect:completion:` completes with `nil` when the
// web controller is torn down before the snapshot callback runs.
TEST_F(CRWWebControllerTest, TakeSnapshotReturnsNilWhenControllerDestroyed) {
  __block UIImage* result = nil;
  __block bool completion_called = false;
  SnapshotCompletionHandler captured_completion =
      StartSnapshotAndCaptureHandler(^(UIImage* image) {
        result = image;
        completion_called = true;
      });
  ASSERT_TRUE(captured_completion);

  DestroyWebState();
  captured_completion([[UIImage alloc] init], nil);
  EXPECT_TRUE(completion_called);
  EXPECT_EQ(result, nil);
}

// Test fixture to test JavaScriptDialogPresenter.
class JavaScriptDialogPresenterTest : public WebTestWithWebController {
 protected:
  JavaScriptDialogPresenterTest() : page_url_("https://chromium.test/") {}
  void SetUp() override {
    WebTestWithWebState::SetUp();
    web_state()->WasShown();
    LoadHtml(@"<html><body></body></html>", page_url_);
    web_state()->SetDelegate(&web_state_delegate_);
  }
  void TearDown() override {
    web_state()->SetDelegate(nullptr);
    WebTestWithWebState::TearDown();
  }
  FakeJavaScriptDialogPresenter* js_dialog_presenter() {
    return web_state_delegate_.GetFakeJavaScriptDialogPresenter();
  }
  const std::vector<std::unique_ptr<FakeJavaScriptAlertDialog>>&
  requested_alert_dialogs() {
    return js_dialog_presenter()->requested_alert_dialogs();
  }
  const std::vector<std::unique_ptr<FakeJavaScriptConfirmDialog>>&
  requested_confirm_dialogs() {
    return js_dialog_presenter()->requested_confirm_dialogs();
  }
  const std::vector<std::unique_ptr<FakeJavaScriptPromptDialog>>&
  requested_prompt_dialogs() {
    return js_dialog_presenter()->requested_prompt_dialogs();
  }
  bool JSDialogPresenterHasDialogs() {
    return !requested_alert_dialogs().empty() ||
           !requested_confirm_dialogs().empty() ||
           !requested_prompt_dialogs().empty();
  }
  const url::Origin page_origin() { return url::Origin::Create(page_url_); }

 private:
  FakeWebStateDelegate web_state_delegate_;
  GURL page_url_;
};

// Tests that window.alert dialog is shown.
TEST_F(JavaScriptDialogPresenterTest, Alert) {
  ASSERT_FALSE(JSDialogPresenterHasDialogs());

  ExecuteJavaScript(@"alert('test')");

  ASSERT_EQ(1U, requested_alert_dialogs().size());
  ASSERT_TRUE(requested_confirm_dialogs().empty());
  ASSERT_TRUE(requested_prompt_dialogs().empty());
  auto& dialog = requested_alert_dialogs().front();
  EXPECT_EQ(web_state(), dialog->web_state);
  EXPECT_EQ(page_origin(), dialog->origin);
  EXPECT_NSEQ(@"test", dialog->message_text);
}

// Tests that window.confirm dialog is shown and its result is true.
TEST_F(JavaScriptDialogPresenterTest, ConfirmWithTrue) {
  ASSERT_FALSE(JSDialogPresenterHasDialogs());

  js_dialog_presenter()->set_callback_success_argument(true);

  EXPECT_NSEQ(@YES, ExecuteJavaScript(@"confirm('test')"));

  ASSERT_TRUE(requested_alert_dialogs().empty());
  ASSERT_EQ(1U, requested_confirm_dialogs().size());
  ASSERT_TRUE(requested_prompt_dialogs().empty());
  auto& dialog = requested_confirm_dialogs().front();
  EXPECT_EQ(web_state(), dialog->web_state);
  EXPECT_EQ(page_origin(), dialog->origin);
  EXPECT_NSEQ(@"test", dialog->message_text);
}

// Tests that window.confirm dialog is shown and its result is false.
TEST_F(JavaScriptDialogPresenterTest, ConfirmWithFalse) {
  ASSERT_FALSE(JSDialogPresenterHasDialogs());

  EXPECT_NSEQ(@NO, ExecuteJavaScript(@"confirm('test')"));

  ASSERT_TRUE(requested_alert_dialogs().empty());
  ASSERT_EQ(1U, requested_confirm_dialogs().size());
  ASSERT_TRUE(requested_prompt_dialogs().empty());
  auto& dialog = requested_confirm_dialogs().front();
  EXPECT_EQ(web_state(), dialog->web_state);
  EXPECT_EQ(page_origin(), dialog->origin);
  EXPECT_NSEQ(@"test", dialog->message_text);
}

// Tests that window.prompt dialog is shown.
TEST_F(JavaScriptDialogPresenterTest, Prompt) {
  ASSERT_FALSE(JSDialogPresenterHasDialogs());

  js_dialog_presenter()->set_callback_user_input_argument(@"Maybe");

  EXPECT_NSEQ(@"Maybe", ExecuteJavaScript(@"prompt('Yes?', 'No')"));

  ASSERT_TRUE(requested_alert_dialogs().empty());
  ASSERT_TRUE(requested_confirm_dialogs().empty());
  ASSERT_EQ(1U, requested_prompt_dialogs().size());
  auto& dialog = requested_prompt_dialogs().front();
  EXPECT_EQ(web_state(), dialog->web_state);
  EXPECT_EQ(page_origin(), dialog->origin);
  EXPECT_NSEQ(@"Yes?", dialog->message_text);
  EXPECT_NSEQ(@"No", dialog->default_prompt_text);
}

// Tests that window.prompt dialog is shown even when the given message and
// default value are empty.
TEST_F(JavaScriptDialogPresenterTest, PromptEmpty) {
  ASSERT_FALSE(JSDialogPresenterHasDialogs());

  js_dialog_presenter()->set_callback_user_input_argument(@"Maybe");

  EXPECT_NSEQ(@"Maybe", ExecuteJavaScript(@"prompt('', '')"));

  ASSERT_TRUE(requested_alert_dialogs().empty());
  ASSERT_TRUE(requested_confirm_dialogs().empty());
  ASSERT_EQ(1U, requested_prompt_dialogs().size());
  auto& dialog = requested_prompt_dialogs().front();
  EXPECT_EQ(web_state(), dialog->web_state);
  EXPECT_EQ(page_origin(), dialog->origin);
  EXPECT_NSEQ(@"", dialog->message_text);
  EXPECT_NSEQ(@"", dialog->default_prompt_text);
}

// Tests that window.alert, window.confirm and window.prompt dialogs are not
// shown if URL of presenting main frame is different from visible URL.
TEST_F(JavaScriptDialogPresenterTest, DifferentVisibleUrl) {
  ASSERT_FALSE(JSDialogPresenterHasDialogs());

  // Change visible URL.
  AddPendingItem(GURL("https://pending.test/"), ui::PAGE_TRANSITION_TYPED);
  web_controller().webStateImpl->SetIsLoading(true);
  ASSERT_NE(page_origin().GetURL(),
            web_state()->GetVisibleURL().DeprecatedGetOriginAsURL());

  ExecuteJavaScript(@"alert('test')");
  ASSERT_TRUE(requested_alert_dialogs().empty());

  EXPECT_NSEQ(@NO, ExecuteJavaScript(@"confirm('test')"));
  ASSERT_TRUE(requested_confirm_dialogs().empty());

  EXPECT_NSEQ([NSNull null], ExecuteJavaScript(@"prompt('Yes?', 'No')"));
  ASSERT_TRUE(requested_prompt_dialogs().empty());
}

// Tests that window.alert, window.confirm and window.prompt dialogs are not
// shown if the WebState is not visible.
TEST_F(JavaScriptDialogPresenterTest, InvisibleWebState) {
  ASSERT_FALSE(JSDialogPresenterHasDialogs());

  web_state()->WasHidden();
  ASSERT_FALSE(web_state()->IsVisible());

  ExecuteJavaScript(@"alert('test')");
  ASSERT_TRUE(requested_alert_dialogs().empty());

  EXPECT_NSEQ(@NO, ExecuteJavaScript(@"confirm('test')"));
  ASSERT_TRUE(requested_confirm_dialogs().empty());

  EXPECT_NSEQ([NSNull null], ExecuteJavaScript(@"prompt('Yes?', 'No')"));
  ASSERT_TRUE(requested_prompt_dialogs().empty());
}

// Test fixture for testing JavaScript dialog presentation with a mocked
// WKWebView.
class CRWWebControllerJavaScriptDialogTest : public CRWWebControllerTest {
 protected:
  CRWWebControllerJavaScriptDialogTest() : page_url_(kTestURLString) {}

  void SetUp() override {
    CRWWebControllerTest::SetUp();
    web_state()->WasShown();

    // Simulate a committed navigation to `page_url_`.
    NSString* url_string = base::SysUTF8ToNSString(page_url_.spec());
    SetWebViewURL(url_string);
    [navigation_delegate_ webView:mock_web_view_
        didStartProvisionalNavigation:nil];
    [fake_wk_list_ setCurrentURL:url_string];
    [navigation_delegate_ webView:mock_web_view_ didCommitNavigation:nil];

    web_state()->SetDelegate(&web_state_delegate_);
  }

  void TearDown() override {
    web_state()->SetDelegate(nullptr);
    CRWWebControllerTest::TearDown();
  }

  // Creates a mocked `WKFrameInfo` for a subframe with `subframe_url`.
  WKFrameInfo* CreateSubframeInfo(const GURL& subframe_url) {
    url::Origin origin = url::Origin::Create(subframe_url);
    WKSecurityOrigin* security_origin = OCMClassMock([WKSecurityOrigin class]);
    OCMStub([security_origin protocol])
        .andReturn(base::SysUTF8ToNSString(origin.scheme()));
    OCMStub([security_origin host])
        .andReturn(base::SysUTF8ToNSString(origin.host()));
    OCMStub([security_origin port]).andReturn(origin.port());

    NSURLRequest* request =
        [NSURLRequest requestWithURL:net::NSURLWithGURL(subframe_url)];
    WKFrameInfo* frame_info = OCMClassMock([WKFrameInfo class]);
    OCMStub([frame_info isMainFrame]).andReturn(NO);
    OCMStub([frame_info request]).andReturn(request);
    OCMStub([frame_info securityOrigin]).andReturn(security_origin);
    return frame_info;
  }

  // Invokes the `WKUIDelegate` alert panel callback for `frame_info`.
  void RunAlertForFrame(WKFrameInfo* frame_info, NSString* message) {
    __block bool completed = false;
    [ui_delegate_ webView:mock_web_view_
        runJavaScriptAlertPanelWithMessage:message
                          initiatedByFrame:frame_info
                         completionHandler:^{
                           completed = true;
                         }];
    EXPECT_TRUE(completed);
  }

  // Invokes the `WKUIDelegate` confirm panel callback for `frame_info` and
  // returns the result passed to its completion handler.
  BOOL RunConfirmForFrame(WKFrameInfo* frame_info, NSString* message) {
    __block bool completed = false;
    __block BOOL confirm_result = NO;
    [ui_delegate_ webView:mock_web_view_
        runJavaScriptConfirmPanelWithMessage:message
                            initiatedByFrame:frame_info
                           completionHandler:^(BOOL result) {
                             confirm_result = result;
                             completed = true;
                           }];
    EXPECT_TRUE(completed);
    return confirm_result;
  }

  // Invokes the `WKUIDelegate` prompt panel callback for `frame_info` and
  // returns the result passed to its completion handler.
  NSString* RunPromptForFrame(WKFrameInfo* frame_info,
                              NSString* prompt,
                              NSString* default_text) {
    __block bool completed = false;
    __block NSString* prompt_result = nil;
    [ui_delegate_ webView:mock_web_view_
        runJavaScriptTextInputPanelWithPrompt:prompt
                                  defaultText:default_text
                             initiatedByFrame:frame_info
                            completionHandler:^(NSString* result) {
                              prompt_result = result;
                              completed = true;
                            }];
    EXPECT_TRUE(completed);
    return prompt_result;
  }

  // Returns the fake JavaScript dialog presenter.
  FakeJavaScriptDialogPresenter* js_dialog_presenter() {
    return web_state_delegate_.GetFakeJavaScriptDialogPresenter();
  }

  // Returns the list of requested alert dialogs.
  const std::vector<std::unique_ptr<FakeJavaScriptAlertDialog>>&
  requested_alert_dialogs() {
    return js_dialog_presenter()->requested_alert_dialogs();
  }

  // Returns the list of requested confirm dialogs.
  const std::vector<std::unique_ptr<FakeJavaScriptConfirmDialog>>&
  requested_confirm_dialogs() {
    return js_dialog_presenter()->requested_confirm_dialogs();
  }

  // Returns the list of requested prompt dialogs.
  const std::vector<std::unique_ptr<FakeJavaScriptPromptDialog>>&
  requested_prompt_dialogs() {
    return js_dialog_presenter()->requested_prompt_dialogs();
  }

  // Returns whether any dialog has been requested.
  bool JSDialogPresenterHasDialogs() {
    return !requested_alert_dialogs().empty() ||
           !requested_confirm_dialogs().empty() ||
           !requested_prompt_dialogs().empty();
  }

  // Returns the origin of `page_url_`.
  const url::Origin page_origin() { return url::Origin::Create(page_url_); }

 private:
  FakeWebStateDelegate web_state_delegate_;
  GURL page_url_;
};

// Tests that `window.alert`, `window.confirm` and `window.prompt` dialogs
// initiated by a subframe are not shown if the visible URL has a different
// origin from the main frame's committed URL.
TEST_F(CRWWebControllerJavaScriptDialogTest, DifferentVisibleUrlSubframe) {
  static constexpr std::string_view kPendingURL = "https://pending.test/";
  static constexpr std::string_view kSubframeURL = "https://subframe.test/";
  ASSERT_FALSE(JSDialogPresenterHasDialogs());

  // Change visible URL.
  AddPendingItem(GURL(kPendingURL), ui::PAGE_TRANSITION_TYPED);
  web_controller().webStateImpl->SetIsLoading(true);
  ASSERT_NE(page_origin().GetURL(),
            web_state()->GetVisibleURL().DeprecatedGetOriginAsURL());

  WKFrameInfo* frame_info = CreateSubframeInfo(GURL(kSubframeURL));

  RunAlertForFrame(frame_info, @"test");
  ASSERT_TRUE(requested_alert_dialogs().empty());

  EXPECT_FALSE(RunConfirmForFrame(frame_info, @"test"));
  ASSERT_TRUE(requested_confirm_dialogs().empty());

  EXPECT_FALSE(RunPromptForFrame(frame_info, @"Yes?", @"No"));
  ASSERT_TRUE(requested_prompt_dialogs().empty());
}

// Tests that a `window.alert` dialog initiated by a subframe with a different
// origin from the main frame is shown when the visible URL matches the main
// frame's committed URL.
TEST_F(CRWWebControllerJavaScriptDialogTest, DifferentOriginSubframe) {
  static constexpr std::string_view kSubframeURL = "https://subframe.test/";
  ASSERT_FALSE(JSDialogPresenterHasDialogs());

  GURL subframe_url(kSubframeURL);
  WKFrameInfo* frame_info = CreateSubframeInfo(subframe_url);

  RunAlertForFrame(frame_info, @"test");

  ASSERT_EQ(1U, requested_alert_dialogs().size());
  ASSERT_TRUE(requested_confirm_dialogs().empty());
  ASSERT_TRUE(requested_prompt_dialogs().empty());
  auto& dialog = requested_alert_dialogs().front();
  EXPECT_EQ(web_state(), dialog->web_state);
  EXPECT_EQ(url::Origin::Create(subframe_url), dialog->origin);
  EXPECT_NE(page_origin(), dialog->origin);
  EXPECT_NSEQ(@"test", dialog->message_text);
}

// Test fixture for testing visible security state.
typedef WebTestWithWebState CRWWebStateSecurityStateTest;

// Tests that loading HTTP page updates the SSLStatus.
TEST_F(CRWWebStateSecurityStateTest, LoadHttpPage) {
  FakeWebStateObserver observer(web_state());
  ASSERT_FALSE(observer.did_change_visible_security_state_info());
  LoadHtml(@"<html><body></body></html>", GURL("http://chromium.test"));
  NavigationManager* nav_manager = web_state()->GetNavigationManager();
  NavigationItem* item = nav_manager->GetLastCommittedItem();
  EXPECT_EQ(SECURITY_STYLE_UNAUTHENTICATED, item->GetSSL().security_style);
  ASSERT_TRUE(observer.did_change_visible_security_state_info());
  EXPECT_EQ(web_state(),
            observer.did_change_visible_security_state_info()->web_state);
}

// Real WKWebView is required for CRWWebControllerInvalidUrlTest.
typedef WebTestWithWebState CRWWebControllerInvalidUrlTest;

// Tests that web controller does not navigate to about:blank if iframe src
// has invalid url. Web controller loads about:blank if page navigates to
// invalid url, but should do nothing if navigation is performed in iframe. This
// test prevents crbug.com/694865 regression.
TEST_F(CRWWebControllerInvalidUrlTest, IFrameWithInvalidURL) {
  GURL url("http://chromium.test");
  ASSERT_FALSE(GURL(kInvalidURL).is_valid());
  LoadHtml([NSString stringWithFormat:@"<iframe src='%s'/>", kInvalidURL], url);
  EXPECT_EQ(url, web_state()->GetLastCommittedURL());
}

// Real WKWebView is required for CRWWebControllerJSExecutionTest.
typedef WebTestWithWebController CRWWebControllerJSExecutionTest;

// Tests that a script correctly evaluates to boolean.
TEST_F(CRWWebControllerJSExecutionTest, Execution) {
  LoadHtml(@"<p></p>");
  EXPECT_NSEQ(@YES, ExecuteJavaScript(@"true"));
  EXPECT_NSEQ(@NO, ExecuteJavaScript(@"false"));
}

// Test fixture to test decidePolicyForNavigationResponse:decisionHandler:
// delegate method.
class CRWWebControllerResponseTest : public CRWWebControllerTest {
 protected:
  CRWWebControllerResponseTest() {}

  void SetUp() override {
    CRWWebControllerTest::SetUp();
    download_delegate_ =
        std::make_unique<FakeDownloadControllerDelegate>(download_controller());
  }

  void TearDown() override {
    download_delegate_.reset();
    CRWWebControllerTest::TearDown();
  }

  // Calls webView:decidePolicyForNavigationResponse:decisionHandler: callback
  // and waits for decision handler call. Returns false if decision handler call
  // times out.
  [[nodiscard]] bool CallDecidePolicyForNavigationResponseWithResponse(
      NSURLResponse* response,
      BOOL for_main_frame,
      BOOL can_show_mime_type,
      WKNavigationResponsePolicy* out_policy) {
    id navigation_response =
        [OCMockObject mockForClass:[WKNavigationResponse class]];
    OCMStub([navigation_response response]).andReturn(response);
    OCMStub([navigation_response isForMainFrame]).andReturn(for_main_frame);
    OCMStub([navigation_response canShowMIMEType])
        .andReturn(can_show_mime_type);

    // Check whether the NavigationController has been configured to simulate
    // a POST request (which is required to recreate a correct NSURLRequest
    // object when mocking the new download API on iOS 15+).
    NavigationItemImpl* pending_item =
        web_controller()
            .webStateImpl->GetNavigationManagerImpl()
            .GetPendingItemImpl();
    const bool has_post_data =
        pending_item && pending_item->GetPostData() != nil;

    // Call decidePolicyForNavigationResponse and wait for decisionHandler's
    // callback.
    __block bool callback_called = false;
    if (for_main_frame) {
      // webView:didStartProvisionalNavigation: is not called for iframes.
      [navigation_delegate_ webView:mock_web_view_
          didStartProvisionalNavigation:nil];
    }
    [navigation_delegate_ webView:mock_web_view_
        decidePolicyForNavigationResponse:navigation_response
                          decisionHandler:^(WKNavigationResponsePolicy policy) {
                            *out_policy = policy;
                            callback_called = true;
                          }];
    if (!WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^{
          return callback_called;
        })) {
      return false;
    }

    // When the new download API is enabled (which can only happen on iOS 15),
    // the interaction is a bit more complex as WebKit will call additional
    // methods on the WKNavigationDelegate before the DownloadTask is created.
    // Mock those necessary interactions.
    if (*out_policy == WKNavigationResponsePolicyDownload) {
      id mock_download = [OCMockObject mockForClass:[WKDownload class]];

      __block id<WKDownloadDelegate> download_delegate = nil;
      OCMStub(
          [mock_download setDelegate:AssignValueToVariable(download_delegate)]);

      [navigation_delegate_ webView:mock_web_view_
                 navigationResponse:navigation_response
                  didBecomeDownload:mock_download];

      if (!WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^{
            return download_delegate != nil;
          })) {
        return false;
      }

      NSMutableURLRequest* request =
          [[NSURLRequest requestWithURL:response.URL] mutableCopy];
      if (has_post_data) {
        request.HTTPMethod = @"POST";
      }
      OCMStub([mock_download originalRequest]).andReturn(request);

      if (@available(iOS 18.2, *)) {
        WKFrameInfo* mock_frame_info = OCMClassMock([WKFrameInfo class]);
        OCMStub([mock_frame_info isMainFrame]).andReturn(YES);
        OCMStub([mock_frame_info request]).andReturn(request);
        OCMStub([mock_frame_info webView]).andReturn(mock_web_view_);
        OCMStub([mock_download originatingFrame]).andReturn(mock_frame_info);
      }

      OCMStub([mock_download cancel:[OCMArg checkWithBlock:^BOOL(id obj) {
                               void (^block)(NSData* data) = obj;
                               block(nil);
                               return YES;
                             }]]);

      [download_delegate download:mock_download
          decideDestinationUsingResponse:response
                       suggestedFilename:@"filename.txt"
                       completionHandler:^(NSURL* destination){
                       }];
    }

    return true;
  }

  // The expectation varies depending on whether the new download API is used
  // or not (as the new download API requires CRWWKNavigationHandler to return
  // a different policy). This method returns the expected policy for the test.
  [[nodiscard]] static WKNavigationResponsePolicy ExpectedPolicyForDownload() {
    return WKNavigationResponsePolicyDownload;
  }

  DownloadController* download_controller() {
    return DownloadController::FromBrowserState(GetBrowserState());
  }

  std::unique_ptr<FakeDownloadControllerDelegate> download_delegate_;
};

// Tests that webView:decidePolicyForNavigationResponse:decisionHandler: allows
// renderer-initiated navigations in main frame for http: URLs.
TEST_F(CRWWebControllerResponseTest, AllowRendererInitiatedResponse) {
  // Simulate regular navigation response with text/html MIME type.
  NSURLResponse* response = [[NSHTTPURLResponse alloc]
       initWithURL:[NSURL URLWithString:@(kTestURLString)]
        statusCode:200
       HTTPVersion:nil
      headerFields:nil];
  WKNavigationResponsePolicy policy = WKNavigationResponsePolicyCancel;
  ASSERT_TRUE(CallDecidePolicyForNavigationResponseWithResponse(
      response, /*for_main_frame=*/YES, /*can_show_mime_type=*/YES, &policy));
  EXPECT_EQ(WKNavigationResponsePolicyAllow, policy);

  // Verify that download task was not created for html response.
  ASSERT_TRUE(download_delegate_->alive_download_tasks().empty());
}

// Tests that webView:decidePolicyForNavigationResponse:decisionHandler: allows
// renderer-initiated navigations in iframe for data: URLs.
TEST_F(CRWWebControllerResponseTest,
       AllowRendererInitiatedDataUrlResponseInIFrame) {
  // Simulate data:// url response with text/html MIME type.
  SetWebViewURL(@(kTestDataURL));
  NSURLResponse* response = [[NSHTTPURLResponse alloc]
       initWithURL:[NSURL URLWithString:@(kTestDataURL)]
        statusCode:200
       HTTPVersion:nil
      headerFields:nil];
  WKNavigationResponsePolicy policy = WKNavigationResponsePolicyCancel;
  ASSERT_TRUE(CallDecidePolicyForNavigationResponseWithResponse(
      response, /*for_main_frame=*/NO, /*can_show_mime_type=*/YES, &policy));
  EXPECT_EQ(WKNavigationResponsePolicyAllow, policy);

  // Verify that download task was not created for html response.
  ASSERT_TRUE(download_delegate_->alive_download_tasks().empty());
}

// Tests that webView:decidePolicyForNavigationResponse:decisionHandler: blocks
// rendering data URLs for renderer-initiated navigations in main frame to
// prevent abusive behavior (crbug.com/890558) and presents the download option.
TEST_F(CRWWebControllerResponseTest,
       DownloadRendererInitiatedDataUrlResponseInMainFrame) {
  // Simulate data:// url response with text/html MIME type.
  SetWebViewURL(@(kTestDataURL));
  NSURLResponse* response = [[NSHTTPURLResponse alloc]
       initWithURL:[NSURL URLWithString:@(kTestDataURL)]
        statusCode:200
       HTTPVersion:nil
      headerFields:nil];
  WKNavigationResponsePolicy policy = WKNavigationResponsePolicyAllow;
  ASSERT_TRUE(CallDecidePolicyForNavigationResponseWithResponse(
      response, /*for_main_frame=*/YES, /*can_show_mime_type=*/YES, &policy));
  EXPECT_EQ(ExpectedPolicyForDownload(), policy);

  // Verify that download task was created (see crbug.com/949114).
  ASSERT_EQ(1U, download_delegate_->alive_download_tasks().size());
  DownloadTask* task =
      download_delegate_->alive_download_tasks()[0].second.get();
  ASSERT_TRUE(task);
  EXPECT_TRUE(task->GetIdentifier());
  EXPECT_EQ(kTestDataURL, task->GetOriginalUrl());
  EXPECT_EQ(-1, task->GetTotalBytes());
  EXPECT_TRUE(task->GetContentDisposition().empty());
  EXPECT_TRUE(task->GetMimeType().empty());
  EXPECT_NSEQ(@"GET", task->GetHttpMethod());
}

// Tests that webView:decidePolicyForNavigationResponse:decisionHandler: allows
// rendering data URLs for browser-initiated navigations in main frame.
TEST_F(CRWWebControllerResponseTest,
       AllowBrowserInitiatedDataUrlResponseInMainFrame) {
  // Simulate data:// url response with text/html MIME type.
  GURL url(kTestDataURL);
  AddPendingItem(url, ui::PAGE_TRANSITION_TYPED);
  [web_controller() loadCurrentURLWithRendererInitiatedNavigation:NO];
  SetWebViewURL(@(kTestDataURL));
  NSURLResponse* response = [[NSHTTPURLResponse alloc]
       initWithURL:[NSURL URLWithString:@(kTestDataURL)]
        statusCode:200
       HTTPVersion:nil
      headerFields:nil];
  WKNavigationResponsePolicy policy = WKNavigationResponsePolicyCancel;
  ASSERT_TRUE(CallDecidePolicyForNavigationResponseWithResponse(
      response, /*for_main_frame=*/YES, /*can_show_mime_type=*/YES, &policy));
  EXPECT_EQ(WKNavigationResponsePolicyAllow, policy);

  // Verify that download task was not created for html response.
  ASSERT_TRUE(download_delegate_->alive_download_tasks().empty());
}

// Tests that webView:decidePolicyForNavigationResponse:decisionHandler:
// correctly uses POST HTTP method for post requests.
TEST_F(CRWWebControllerResponseTest, DownloadForPostRequest) {
  // Simulate regular navigation response for post request with text/html MIME
  // type.
  GURL url(kTestURLString);
  AddPendingItem(url, ui::PAGE_TRANSITION_TYPED);
  web_controller()
      .webStateImpl->GetNavigationManagerImpl()
      .GetPendingItemImpl()
      ->SetPostData([NSData data]);
  [web_controller() loadCurrentURLWithRendererInitiatedNavigation:NO];
  NSURLResponse* response = [[NSHTTPURLResponse alloc]
       initWithURL:[NSURL URLWithString:@(kTestURLString)]
        statusCode:200
       HTTPVersion:nil
      headerFields:nil];
  WKNavigationResponsePolicy policy = WKNavigationResponsePolicyAllow;
  ASSERT_TRUE(CallDecidePolicyForNavigationResponseWithResponse(
      response, /*for_main_frame=*/YES, /*can_show_mime_type=*/NO, &policy));
  EXPECT_EQ(ExpectedPolicyForDownload(), policy);

  // Verify that download task was created with POST method (crbug.com/.
  ASSERT_EQ(1U, download_delegate_->alive_download_tasks().size());
  DownloadTask* task =
      download_delegate_->alive_download_tasks()[0].second.get();
  ASSERT_TRUE(task);
  EXPECT_TRUE(task->GetIdentifier());
  EXPECT_NSEQ(@"POST", task->GetHttpMethod());
}

// Tests that webView:decidePolicyForNavigationResponse:decisionHandler: creates
// the DownloadTask for NSURLResponse.
TEST_F(CRWWebControllerResponseTest, DownloadWithNSURLResponse) {
  // Simulate download response.
  int64_t content_length = 10;
  NSURLResponse* response =
      [[NSURLResponse alloc] initWithURL:[NSURL URLWithString:@(kTestURLString)]
                                MIMEType:@(kTestMimeType)
                   expectedContentLength:content_length
                        textEncodingName:nil];
  WKNavigationResponsePolicy policy = WKNavigationResponsePolicyAllow;
  ASSERT_TRUE(CallDecidePolicyForNavigationResponseWithResponse(
      response, /*for_main_frame=*/YES, /*can_show_mime_type=*/NO, &policy));
  EXPECT_EQ(ExpectedPolicyForDownload(), policy);

  // Verify that download task was created.
  ASSERT_EQ(1U, download_delegate_->alive_download_tasks().size());
  DownloadTask* task =
      download_delegate_->alive_download_tasks()[0].second.get();
  ASSERT_TRUE(task);
  EXPECT_TRUE(task->GetIdentifier());
  EXPECT_EQ(kTestURLString, task->GetOriginalUrl());
  EXPECT_EQ(content_length, task->GetTotalBytes());
  EXPECT_EQ("", task->GetContentDisposition());
  EXPECT_EQ(kTestMimeType, task->GetMimeType());
}

// Tests that webView:decidePolicyForNavigationResponse:decisionHandler: creates
// the DownloadTask for NSHTTPURLResponse.
TEST_F(CRWWebControllerResponseTest, DownloadWithNSHTTPURLResponse) {
  // Simulate download response.
  const char kContentDisposition[] = "attachment; filename=download.test";
  NSURLResponse* response = [[NSHTTPURLResponse alloc]
       initWithURL:[NSURL URLWithString:@(kTestURLString)]
        statusCode:200
       HTTPVersion:nil
      headerFields:@{
        @"content-disposition" : @(kContentDisposition),
      }];
  WKNavigationResponsePolicy policy = WKNavigationResponsePolicyAllow;
  ASSERT_TRUE(CallDecidePolicyForNavigationResponseWithResponse(
      response, /*for_main_frame=*/YES, /*can_show_mime_type=*/NO, &policy));
  EXPECT_EQ(ExpectedPolicyForDownload(), policy);

  // Verify that download task was created.
  ASSERT_EQ(1U, download_delegate_->alive_download_tasks().size());
  DownloadTask* task =
      download_delegate_->alive_download_tasks()[0].second.get();
  ASSERT_TRUE(task);
  EXPECT_TRUE(task->GetIdentifier());
  EXPECT_EQ(kTestURLString, task->GetOriginalUrl());
  EXPECT_EQ(-1, task->GetTotalBytes());
  EXPECT_EQ(kContentDisposition, task->GetContentDisposition());
  EXPECT_EQ("", task->GetMimeType());
}

// Tests that webView:decidePolicyForNavigationResponse:decisionHandler:
// discards pending URL.
TEST_F(CRWWebControllerResponseTest, DownloadDiscardsPendingUrl) {
  GURL url(kTestURLString);
  AddPendingItem(url, ui::PAGE_TRANSITION_TYPED);

  // Simulate download response.
  NSURLResponse* response =
      [[NSURLResponse alloc] initWithURL:[NSURL URLWithString:@(kTestURLString)]
                                MIMEType:@(kTestMimeType)
                   expectedContentLength:10
                        textEncodingName:nil];
  WKNavigationResponsePolicy policy = WKNavigationResponsePolicyAllow;
  ASSERT_TRUE(CallDecidePolicyForNavigationResponseWithResponse(
      response, /*for_main_frame=*/YES, /*can_show_mime_type=*/NO, &policy));
  EXPECT_EQ(ExpectedPolicyForDownload(), policy);

  // Verify that download task was created and pending URL discarded.
  ASSERT_EQ(1U, download_delegate_->alive_download_tasks().size());
  EXPECT_EQ("", web_state()->GetVisibleURL());
}

// Tests that webView:decidePolicyForNavigationResponse:decisionHandler: creates
// the DownloadTask for NSHTTPURLResponse and iframes.
TEST_F(CRWWebControllerResponseTest, IFrameDownloadWithNSHTTPURLResponse) {
  // Simulate download response.
  const char kContentDisposition[] = "attachment; filename=download.test";
  NSURLResponse* response = [[NSHTTPURLResponse alloc]
       initWithURL:[NSURL URLWithString:@(kTestURLString)]
        statusCode:200
       HTTPVersion:nil
      headerFields:@{
        @"content-disposition" : @(kContentDisposition),
      }];
  WKNavigationResponsePolicy policy = WKNavigationResponsePolicyAllow;
  ASSERT_TRUE(CallDecidePolicyForNavigationResponseWithResponse(
      response, /*for_main_frame=*/NO, /*can_show_mime_type=*/NO, &policy));
  EXPECT_EQ(ExpectedPolicyForDownload(), policy);

  // Verify that download task was created.
  ASSERT_EQ(1U, download_delegate_->alive_download_tasks().size());
  DownloadTask* task =
      download_delegate_->alive_download_tasks()[0].second.get();
  ASSERT_TRUE(task);
  EXPECT_TRUE(task->GetIdentifier());
  EXPECT_EQ(kTestURLString, task->GetOriginalUrl());
  EXPECT_EQ(-1, task->GetTotalBytes());
  EXPECT_EQ(kContentDisposition, task->GetContentDisposition());
  EXPECT_EQ("", task->GetMimeType());
}

// Test fixture to test decidePolicyForNavigationAction:decisionHandler:
// decisionHandler's callback result.
class CRWWebControllerPolicyDeciderTest : public CRWWebControllerTest {
 protected:
  void SetUp() override { CRWWebControllerTest::SetUp(); }
  // Calls webView:decidePolicyForNavigationAction:preferences:decisionHandler:
  // callback and waits for decision handler call. Returns false if decision
  // handler policy parameter didn't match `expected_policy` or if the call
  // timed out.
  [[nodiscard]] bool VerifyDecidePolicyForNavigationAction(
      NSURLRequest* request,
      WKNavigationActionPolicy expected_policy,
      BOOL target_frame_is_main_frame = YES) {
    CRWFakeWKNavigationAction* navigation_action =
        [[CRWFakeWKNavigationAction alloc] init];
    navigation_action.request = request;

    FakeWKFrameInfo* frame_info = [[FakeWKFrameInfo alloc] init];
    frame_info.mainFrame = target_frame_is_main_frame;
    frame_info.webView = mock_web_view_;
    navigation_action.targetFrame = (WKFrameInfo*)frame_info;
    return VerifyDecidePolicyForNavigationAction(navigation_action,
                                                 expected_policy);
  }

  // Calls webView:decidePolicyForNavigationAction:preferences:decisionHandler:
  // with `navigation_action` and waits for the decision handler call. Returns
  // false if the policy didn't match `expected_policy` or if the call timed
  // out.
  [[nodiscard]] bool VerifyDecidePolicyForNavigationAction(
      WKNavigationAction* navigation_action,
      WKNavigationActionPolicy expected_policy) {
    WKWebpagePreferences* preferences = [[WKWebpagePreferences alloc] init];

    // Call webView:decidePolicyForNavigationAction:preferences:decisionHandler:
    // and wait for decisionHandler's callback.
    __block bool policy_match = false;
    __block bool callback_called = false;
    [navigation_delegate_ webView:mock_web_view_
        decidePolicyForNavigationAction:navigation_action
                            preferences:preferences
                        decisionHandler:^(WKNavigationActionPolicy policy,
                                          WKWebpagePreferences* ignored) {
                          policy_match = expected_policy == policy;
                          callback_called = true;
                        }];
    callback_called = WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^{
      return callback_called;
    });

    return policy_match;
  }

  // Evaluates `decidePolicyForNavigationAction:` for `target_url` with the
  // given `nav_type` and `main_frame`, returning the resulting policy.
  WKNavigationActionPolicy DecidePolicyForNavigationAction(
      NSURL* target_url,
      WKNavigationType nav_type,
      bool main_frame) {
    NSMutableURLRequest* request =
        [NSMutableURLRequest requestWithURL:target_url];
    request.mainDocumentURL = target_url;
    FakeWKFrameInfo* fake_frame = [[FakeWKFrameInfo alloc] init];
    fake_frame.mainFrame = main_frame ? YES : NO;
    CRWFakeWKNavigationAction* action =
        [[CRWFakeWKNavigationAction alloc] init];
    action.request = request;
    action.targetFrame = static_cast<WKFrameInfo*>(static_cast<id>(fake_frame));
    action.navigationType = nav_type;

    __block WKNavigationActionPolicy result = WKNavigationActionPolicyCancel;
    __block bool done = false;
    [navigation_delegate_ webView:mock_web_view_
        decidePolicyForNavigationAction:action
                            preferences:[[WKWebpagePreferences alloc] init]
                        decisionHandler:^(WKNavigationActionPolicy policy,
                                          WKWebpagePreferences* ignored) {
                          result = policy;
                          done = true;
                        }];
    EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^{
      return done;
    }));
    return result;
  }

  // Simulates start, commit, and finish delegate callbacks for `url_string`
  // using `navigation` (or a newly allocated `WKNavigation` if `navigation` is
  // nil).
  void SimulateCommittedNavigation(NSString* url_string,
                                   WKNavigation* navigation = nil) {
    WKNavigation* nav =
        navigation ?: static_cast<WKNavigation*>([[NSObject alloc] init]);
    SetWebViewURL(url_string);
    [navigation_delegate_ webView:mock_web_view_
        didStartProvisionalNavigation:nav];
    [navigation_delegate_ webView:mock_web_view_ didCommitNavigation:nav];
    [navigation_delegate_ webView:mock_web_view_ didFinishNavigation:nav];
  }

  // Commits `kTestURLString` on a fresh `WKBackForwardListItem` with a
  // matching `NavigationItemImpl` so `currentItem.URL` holds the web URL.
  void CommitInitialWebPage() {
    NSString* web_url_string = @(kTestURLString);
    GURL web_url(kTestURLString);
    [fake_wk_list_ setCurrentURL:web_url_string];
    auto initial_item = std::make_unique<NavigationItemImpl>();
    initial_item->SetURL(web_url);
    initial_item->SetVirtualURL(web_url);
    [[CRWNavigationItemHolder
        holderForBackForwardListItem:fake_wk_list_.currentItem]
        setNavigationItem:std::move(initial_item)];
    SimulateCommittedNavigation(web_url_string);
  }

  // Fails a reload of `kTestURLString` and commits the resulting
  // `loadHTMLString:baseURL:` error page while `currentItem.URL` stays at the
  // web URL. Returns the committed error page URL, or `nil` if the error page
  // token was not set.
  NSURL* CommitLoadHTMLStringErrorPage() {
    NSString* web_url_string = @(kTestURLString);
    NSError* error = [NSError errorWithDomain:NSURLErrorDomain
                                         code:NSURLErrorNetworkConnectionLost
                                     userInfo:@{
                                       NSURLErrorFailingURLErrorKey :
                                           [NSURL URLWithString:web_url_string],
                                     }];
    WKNavigation* error_nav =
        static_cast<WKNavigation*>([[NSObject alloc] init]);
    OCMExpect([static_cast<WKWebView*>(mock_web_view_)
                  loadHTMLString:@""
                         baseURL:OCMOCK_ANY])
        .andReturn(error_nav);

    SetWebViewURL(web_url_string);
    WKNavigation* failed_nav =
        static_cast<WKNavigation*>([[NSObject alloc] init]);
    [navigation_delegate_ webView:mock_web_view_
        didStartProvisionalNavigation:failed_nav];
    [navigation_delegate_ webView:mock_web_view_
        didFailProvisionalNavigation:failed_nav
                           withError:error];

    CRWWKNavigationHandler* navigation_handler =
        web_controller().navigationHandler;
    NSURL* url = navigation_handler.allowedErrorPageFileURL;
    EXPECT_TRUE(url);
    if (!url) {
      return nil;
    }
    EXPECT_EQ(WKNavigationActionPolicyAllow,
              DecidePolicyForNavigationAction(url, WKNavigationTypeOther,
                                              /*main_frame=*/true));
    EXPECT_FALSE(navigation_handler.allowedErrorPageFileURL);

    SimulateCommittedNavigation(url.absoluteString, error_nav);
    return url;
  }

  std::unique_ptr<BrowserState> CreateBrowserState() override {
    return std::make_unique<FakeBrowserState>();
  }

  FakeBrowserState* GetFakeBrowserState() {
    return static_cast<FakeBrowserState*>(GetBrowserState());
  }
};

// Tests that App specific URLs in iframes are allowed if the main frame is App
// specific URL. App specific pages have elevated privileges and WKWebView uses
// the same renderer process for all page frames. With that running App specific
// pages are not allowed in the same process as a web site from the internet.
TEST_F(CRWWebControllerPolicyDeciderTest,
       AllowAppSpecificIFrameFromAppSpecificPage) {
  NSURL* app_url = [NSURL URLWithString:@(kTestAppSpecificURL)];
  NSMutableURLRequest* app_url_request =
      [NSMutableURLRequest requestWithURL:app_url];
  app_url_request.mainDocumentURL = app_url;
  EXPECT_TRUE(VerifyDecidePolicyForNavigationAction(
      app_url_request, WKNavigationActionPolicyAllow,
      /*target_frame_is_main_frame=*/NO));
}

// Tests that URL is allowed in OffTheRecord mode when the
// `kBlockUniversalLinksInOffTheRecordMode` feature is disabled.
TEST_F(CRWWebControllerPolicyDeciderTest, AllowOffTheRecordNavigation) {
  GetFakeBrowserState()->SetOffTheRecord(true);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      web::features::kBlockUniversalLinksInOffTheRecordMode);

  NSURL* url = [NSURL URLWithString:@(kTestURLString)];
  NSMutableURLRequest* url_request = [NSMutableURLRequest requestWithURL:url];
  url_request.mainDocumentURL = url;
  EXPECT_TRUE(VerifyDecidePolicyForNavigationAction(
      url_request, WKNavigationActionPolicyAllow));
}

// Tests that URL is allowed in OffTheRecord mode and that universal links are
// blocked when the `kBlockUniversalLinksInOffTheRecordMode` feature is enabled
// and the BLOCK_UNIVERSAL_LINKS_IN_OFF_THE_RECORD_MODE buildflag is set.
TEST_F(CRWWebControllerPolicyDeciderTest,
       AllowOffTheRecordNavigationBlockUniversalLinks) {
  GetFakeBrowserState()->SetOffTheRecord(true);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      web::features::kBlockUniversalLinksInOffTheRecordMode);

  NSURL* url = [NSURL URLWithString:@(kTestURLString)];
  NSMutableURLRequest* url_request = [NSMutableURLRequest requestWithURL:url];
  url_request.mainDocumentURL = url;

  WKNavigationActionPolicy expected_policy = WKNavigationActionPolicyAllow;
#if BUILDFLAG(BLOCK_UNIVERSAL_LINKS_IN_OFF_THE_RECORD_MODE)
  expected_policy = kNavigationActionPolicyAllowAndBlockUniversalLinks;
#endif  // BUILDFLAG(BLOCK_UNIVERSAL_LINKS_IN_OFF_THE_RECORD_MODE)

  EXPECT_TRUE(
      VerifyDecidePolicyForNavigationAction(url_request, expected_policy));
}

// Tests that Universal Links are blocked on a regular (non-OffTheRecord)
// `WebState` when `WebClient::ShouldBlockUniversalLinksForURL` returns true,
// and allowed when it returns false.
TEST_F(CRWWebControllerPolicyDeciderTest,
       BlockUniversalLinksWhenWebClientRequestsIt) {
  NSURL* url = [NSURL URLWithString:@(kTestURLString)];
  NSMutableURLRequest* url_request = [NSMutableURLRequest requestWithURL:url];
  url_request.mainDocumentURL = url;

  GetWebClient()->SetBlockUniversalLinks(false);
  EXPECT_TRUE(VerifyDecidePolicyForNavigationAction(
      url_request, WKNavigationActionPolicyAllow));

  GetWebClient()->SetBlockUniversalLinks(true);
  WKNavigationActionPolicy expected_policy = WKNavigationActionPolicyAllow;
#if BUILDFLAG(BLOCK_UNIVERSAL_LINKS_IN_OFF_THE_RECORD_MODE)
  expected_policy = kNavigationActionPolicyAllowAndBlockUniversalLinks;
#endif  // BUILDFLAG(BLOCK_UNIVERSAL_LINKS_IN_OFF_THE_RECORD_MODE)

  EXPECT_TRUE(
      VerifyDecidePolicyForNavigationAction(url_request, expected_policy));
}

// Tests that App specific URLs in iframes are not allowed if the main frame is
// not App specific URL.
TEST_F(CRWWebControllerPolicyDeciderTest,
       DisallowAppSpecificIFrameFromRegularPage) {
  NSURL* app_url = [NSURL URLWithString:@(kTestAppSpecificURL)];
  NSMutableURLRequest* app_url_request =
      [NSMutableURLRequest requestWithURL:app_url];
  app_url_request.mainDocumentURL = [NSURL URLWithString:@(kTestURLString)];
  EXPECT_TRUE(VerifyDecidePolicyForNavigationAction(
      app_url_request, WKNavigationActionPolicyCancel,
      /*target_frame_is_main_frame=*/NO));
}

// Tests that a subframe cannot navigate the top-level main frame to an
// App-specific URL even if the request's `mainDocumentURL` is set to the
// destination URL.
TEST_F(CRWWebControllerPolicyDeciderTest,
       DisallowAppSpecificMainFrameNavigationFromIFrame) {
  NSURL* app_url = [NSURL URLWithString:@(kTestAppSpecificURL)];
  NSMutableURLRequest* app_url_request =
      [NSMutableURLRequest requestWithURL:app_url];
  // WebKit sets `mainDocumentURL` to destination URL for main-frame requests.
  app_url_request.mainDocumentURL = app_url;

  CRWFakeWKNavigationAction* action = [[CRWFakeWKNavigationAction alloc] init];
  action.request = app_url_request;

  FakeWKFrameInfo* target_frame = [[FakeWKFrameInfo alloc] init];
  target_frame.mainFrame = YES;
  target_frame.webView = mock_web_view_;
  action.targetFrame = (WKFrameInfo*)target_frame;

  FakeWKFrameInfo* source_frame = [[FakeWKFrameInfo alloc] init];
  source_frame.mainFrame = NO;
  source_frame.webView = mock_web_view_;
  action.sourceFrame = (WKFrameInfo*)source_frame;

  __block bool callback_called = false;
  [navigation_delegate_ webView:mock_web_view_
      decidePolicyForNavigationAction:action
                          preferences:[[WKWebpagePreferences alloc] init]
                      decisionHandler:^(WKNavigationActionPolicy policy,
                                        WKWebpagePreferences* ignored) {
                        EXPECT_EQ(policy, WKNavigationActionPolicyCancel);
                        callback_called = true;
                      }];
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^{
    return callback_called;
  }));
}

// Tests that blob URL navigation is allowed.
TEST_F(CRWWebControllerPolicyDeciderTest, BlobUrl) {
  NSURL* blob_url = [NSURL URLWithString:@"blob://aslfkh-asdkjh"];
  NSMutableURLRequest* blob_url_request =
      [NSMutableURLRequest requestWithURL:blob_url];
  EXPECT_TRUE(VerifyDecidePolicyForNavigationAction(
      blob_url_request, WKNavigationActionPolicyAllow));
}

// Tests that navigations which close the WebState cancels the navigation.
// This occurs, for example, when a new page is opened with a link that is
// handled by a native application.
TEST_F(CRWWebControllerPolicyDeciderTest, ClosedWebState) {
  static CRWWebControllerPolicyDeciderTest* test_fixture = nullptr;
  test_fixture = this;
  class CloseWebStateDelegate : public FakeWebStateDelegate {
   public:
    void CloseWebState(WebState* source) override {
      test_fixture->DestroyWebState();
    }
  };
  CloseWebStateDelegate delegate;
  web_state()->SetDelegate(&delegate);

  FakeWebStatePolicyDecider policy_decider(web_state());
  policy_decider.SetShouldAllowRequest(
      web::WebStatePolicyDecider::PolicyDecision::Cancel());

  NSURL* url =
      [NSURL URLWithString:@"https://itunes.apple.com/us/album/american-radio/"
                           @"1449089454?fbclid=IwAR2NKLvDGH_YY4uZbU7Cj_"
                           @"e3h7q7DvORCI4Edvi1K9LjcUHfYObmOWl-YgE"];
  NSMutableURLRequest* url_request = [NSMutableURLRequest requestWithURL:url];
  EXPECT_TRUE(VerifyDecidePolicyForNavigationAction(
      url_request, WKNavigationActionPolicyCancel));
}

// Tests that navigations are cancelled if the web state is closed in
// `ShouldAllowRequest`.
TEST_F(CRWWebControllerPolicyDeciderTest, ClosedWebStateInShouldAllowRequest) {
  static CRWWebControllerPolicyDeciderTest* test_fixture = nullptr;
  test_fixture = this;

  class TestWebStatePolicyDecider : public WebStatePolicyDecider {
   public:
    explicit TestWebStatePolicyDecider(WebState* web_state)
        : WebStatePolicyDecider(web_state) {}
    ~TestWebStatePolicyDecider() override = default;

    // WebStatePolicyDecider overrides
    void ShouldAllowRequest(NSURLRequest* request,
                            RequestInfo request_info,
                            PolicyDecisionCallback callback) override {
      test_fixture->DestroyWebState();
      std::move(callback).Run(PolicyDecision::Allow());
    }
    void ShouldAllowResponse(NSURLResponse* response,
                             ResponseInfo response_info,
                             PolicyDecisionCallback callback) override {
      std::move(callback).Run(PolicyDecision::Allow());
    }
    void WebStateDestroyed() override {}
  };
  TestWebStatePolicyDecider policy_decider(web_state());

  NSURL* url = [NSURL URLWithString:@(kTestURLString)];
  NSMutableURLRequest* url_request = [NSMutableURLRequest requestWithURL:url];
  EXPECT_TRUE(VerifyDecidePolicyForNavigationAction(
      url_request, WKNavigationActionPolicyCancel));
}

// Tests that navigations are allowed if `ShouldAllowRequest` returns a
// PolicyDecision which returns true from `ShouldAllowNavigation()`.
TEST_F(CRWWebControllerPolicyDeciderTest, AllowRequest) {
  FakeWebStatePolicyDecider policy_decider(web_state());
  policy_decider.SetShouldAllowRequest(
      web::WebStatePolicyDecider::PolicyDecision::Allow());

  NSURL* url = [NSURL URLWithString:@(kTestURLString)];
  NSMutableURLRequest* url_request = [NSMutableURLRequest requestWithURL:url];
  EXPECT_TRUE(VerifyDecidePolicyForNavigationAction(
      url_request, WKNavigationActionPolicyAllow));
}

// Tests that a `WKNavigationAction` with a nil `sourceFrame` leaves
// `RequestInfo::source_frame_origin` as `std::nullopt`.
TEST_F(CRWWebControllerPolicyDeciderTest,
       NilSourceFrameSetsNulloptSourceFrameOrigin) {
  CRWFakeWebStatePolicyDecider* decider =
      [[CRWFakeWebStatePolicyDecider alloc] init];
  WebStatePolicyDeciderBridge decider_bridge(web_state(), decider);

  NSURL* url = [NSURL URLWithString:@(kTestURLString)];
  NSMutableURLRequest* url_request = [NSMutableURLRequest requestWithURL:url];
  ASSERT_TRUE(VerifyDecidePolicyForNavigationAction(
      url_request, WKNavigationActionPolicyAllow));
  const FakeShouldAllowRequestInfo* should_allow_request_info =
      decider.shouldAllowRequestInfo;
  ASSERT_TRUE(should_allow_request_info);
  EXPECT_EQ(should_allow_request_info->request_info.source_frame_origin,
            std::nullopt);
}

// Tests that a `WKNavigationAction` with a non-nil `sourceFrame` and a nil
// `securityOrigin` sets `RequestInfo::source_frame_origin` to an engaged opaque
// `url::Origin` rather than `std::nullopt`.
TEST_F(CRWWebControllerPolicyDeciderTest,
       NilSourceSecurityOriginSetsOpaqueSourceFrameOrigin) {
  CRWFakeWebStatePolicyDecider* decider =
      [[CRWFakeWebStatePolicyDecider alloc] init];
  WebStatePolicyDeciderBridge decider_bridge(web_state(), decider);

  CRWFakeWKNavigationAction* action = [[CRWFakeWKNavigationAction alloc] init];
  action.request =
      [NSURLRequest requestWithURL:[NSURL URLWithString:@(kTestURLString)]];
  action.sourceFrame = (WKFrameInfo*)[[FakeWKFrameInfo alloc] init];
  ASSERT_TRUE(VerifyDecidePolicyForNavigationAction(
      action, WKNavigationActionPolicyAllow));

  const FakeShouldAllowRequestInfo* should_allow_request_info =
      decider.shouldAllowRequestInfo;
  ASSERT_TRUE(should_allow_request_info);
  const std::optional<url::Origin>& source_frame_origin =
      should_allow_request_info->request_info.source_frame_origin;
  ASSERT_TRUE(source_frame_origin.has_value());
  EXPECT_TRUE(source_frame_origin->opaque());
}

// Tests that navigations are cancelled if `ShouldAllowRequest` returns a
// PolicyDecision which returns false from `ShouldAllowNavigation()`.
TEST_F(CRWWebControllerPolicyDeciderTest, CancelRequest) {
  FakeWebStatePolicyDecider policy_decider(web_state());
  policy_decider.SetShouldAllowRequest(
      web::WebStatePolicyDecider::PolicyDecision::Cancel());

  NSURL* url = [NSURL URLWithString:@(kTestURLString)];
  NSMutableURLRequest* url_request = [NSMutableURLRequest requestWithURL:url];
  EXPECT_TRUE(VerifyDecidePolicyForNavigationAction(
      url_request, WKNavigationActionPolicyCancel));
}

// Tests that navigations are cancelled if `ShouldAllowRequest` returns a
// PolicyDecision which returns true from `ShouldBlockNavigation()`.
TEST_F(CRWWebControllerPolicyDeciderTest, CancelRequestAndDisplayError) {
  FakeWebStatePolicyDecider policy_decider(web_state());
  NSError* error = [NSError errorWithDomain:@"Error domain"
                                       code:123
                                   userInfo:nil];
  policy_decider.SetShouldAllowRequest(
      web::WebStatePolicyDecider::PolicyDecision::CancelAndDisplayError(error));

  NSURL* url = [NSURL URLWithString:@(kTestURLString)];
  NSMutableURLRequest* url_request = [NSMutableURLRequest requestWithURL:url];
  EXPECT_TRUE(VerifyDecidePolicyForNavigationAction(
      url_request, WKNavigationActionPolicyCancel));
}

// Tests that a forged navigation to an error page URL is blocked/cancelled
// when the browser didn't initiate it, and successfully allowed when the
// browser did, but restricted strictly to main frame navigations and cleared.
TEST_F(CRWWebControllerPolicyDeciderTest, RejectForgedErrorPageNavigation) {
  NSString* path =
      [base::apple::FrameworkBundle() pathForResource:@"error_page_loaded"
                                               ofType:@"html"];
  ASSERT_TRUE(path);
  NSURL* forged_error_url = [NSURL
      URLWithString:[NSString
                        stringWithFormat:@"file://%@?url=chrome://settings",
                                         path]];
  NSMutableURLRequest* forged_request =
      [NSMutableURLRequest requestWithURL:forged_error_url];
  forged_request.mainDocumentURL = forged_error_url;

  // Use FakeWKFrameInfo to avoid OCMock copying and swizzling issues.
  FakeWKFrameInfo* fake_frame = [[FakeWKFrameInfo alloc] init];

  CRWFakeWKNavigationAction* action = [[CRWFakeWKNavigationAction alloc] init];
  action.request = forged_request;

  // Default case: error page load is blocked when not initiated by browser.
  fake_frame.mainFrame = YES;
  action.targetFrame = (WKFrameInfo*)fake_frame;
  __block bool callback_called = false;
  [navigation_delegate_ webView:mock_web_view_
      decidePolicyForNavigationAction:action
                          preferences:[[WKWebpagePreferences alloc] init]
                      decisionHandler:^(WKNavigationActionPolicy policy,
                                        WKWebpagePreferences* ignored) {
                        EXPECT_EQ(policy, WKNavigationActionPolicyCancel);
                        callback_called = true;
                      }];
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^{
    return callback_called;
  }));

  [web_controller() navigationHandler].allowedErrorPageFileURL =
      forged_error_url;

  // Subframe error page load is blocked and does not clear the flag.
  fake_frame.mainFrame = NO;
  action.targetFrame = (WKFrameInfo*)fake_frame;
  callback_called = false;
  [navigation_delegate_ webView:mock_web_view_
      decidePolicyForNavigationAction:action
                          preferences:[[WKWebpagePreferences alloc] init]
                      decisionHandler:^(WKNavigationActionPolicy policy,
                                        WKWebpagePreferences* ignored) {
                        EXPECT_EQ(policy, WKNavigationActionPolicyCancel);
                        callback_called = true;
                      }];
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^{
    return callback_called;
  }));

  EXPECT_TRUE([[web_controller() navigationHandler].allowedErrorPageFileURL
      isEqual:forged_error_url]);

  // Main frame navigation is allowed and clears the flag.
  fake_frame.mainFrame = YES;
  action.targetFrame = (WKFrameInfo*)fake_frame;
  callback_called = false;
  [navigation_delegate_ webView:mock_web_view_
      decidePolicyForNavigationAction:action
                          preferences:[[WKWebpagePreferences alloc] init]
                      decisionHandler:^(WKNavigationActionPolicy policy,
                                        WKWebpagePreferences* ignored) {
                        EXPECT_EQ(policy, WKNavigationActionPolicyAllow);
                        callback_called = true;
                      }];
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^{
    return callback_called;
  }));

  EXPECT_FALSE([web_controller() navigationHandler].allowedErrorPageFileURL);
}

// Tests that attempting to bypass the `allowedErrorPageFileURL` gate via a
// forged error-page file URL through the KVO URL-change channel does not grant
// navigation to an app-specific URL:
//
// 1. A cross-origin web page (the attacker's page) is committed.
// 2. Baseline: a renderer-initiated navigation action to an app-specific
//    (WebUI) URL is cancelled, and no WebUI is created.
// 3. WKWebView.URL changes to a forged error-page file URL embedding
//    `?url=<app-specific URL>` while webView.loading == NO. The observer
//    ignores bare URL changes to bundled error page file URLs, so the committed
//    NavigationItem and `_documentURL` are not poisoned.
// 4. The subsequent renderer-initiated navigation action to the app-specific
//    URL is still cancelled, and no WebUI is created.
TEST_F(CRWWebControllerPolicyDeciderTest,
       ForgedErrorPageURLViaKVODoesNotGrantAppSpecificNavigation) {
  // Step 1: commit an ordinary cross-origin web page (the attacker's page).
  WKNavigation* navigation =
      static_cast<WKNavigation*>([[NSObject alloc] init]);
  SetWebViewURL(@"https://attacker.example/");
  [navigation_delegate_ webView:mock_web_view_
      didStartProvisionalNavigation:navigation];
  [fake_wk_list_ setCurrentURL:@"https://attacker.example/"];
  [navigation_delegate_ webView:mock_web_view_ didCommitNavigation:navigation];
  [navigation_delegate_ webView:mock_web_view_ didFinishNavigation:navigation];

  // A renderer-initiated (link-click) main-frame navigation action to the
  // app-specific WebUI URL.
  NSURL* app_url = [NSURL URLWithString:@(kTestAppSpecificURL)];
  NSMutableURLRequest* app_request =
      [NSMutableURLRequest requestWithURL:app_url];
  // For a renderer-initiated navigation away from the attacker's page, the
  // request's mainDocumentURL is the current (attacker) page.
  app_request.mainDocumentURL =
      [NSURL URLWithString:@"https://attacker.example/"];
  FakeWKFrameInfo* main_frame = [[FakeWKFrameInfo alloc] init];
  main_frame.mainFrame = YES;
  main_frame.webView = mock_web_view_;
  CRWFakeWKNavigationAction* action = [[CRWFakeWKNavigationAction alloc] init];
  action.request = app_request;
  action.navigationType = WKNavigationTypeLinkActivated;
  // Leave sourceFrame nil (like VerifyDecidePolicyForNavigationAction does):
  // the cross-origin-frame heuristics at the end of
  // decidePolicyForNavigationAction dereference live WKFrameInfo/WKWebView
  // state that the OCMock fixture cannot provide; they run after the
  // app-specific policy decision under test and do not affect it.
  action.targetFrame = (WKFrameInfo*)main_frame;

  // Step 2: baseline — the renderer-initiated app-specific navigation is
  // cancelled and no WebUI exists.
  __block bool callback_called = false;
  [navigation_delegate_ webView:mock_web_view_
      decidePolicyForNavigationAction:action
                          preferences:[[WKWebpagePreferences alloc] init]
                      decisionHandler:^(WKNavigationActionPolicy policy,
                                        WKWebpagePreferences* ignored) {
                        EXPECT_EQ(policy, WKNavigationActionPolicyCancel);
                        callback_called = true;
                      }];
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^{
    return callback_called;
  }));
  EXPECT_FALSE(WebStateImpl::FromWebState(web_state())->HasWebUI());

  // Step 3: attempt to poison `_documentURL` through the KVO channel. The
  // forged URL uses the app's real bundled error page path, exactly as a
  // compromised WebContent process would after observing one genuine error page
  // load.
  NSString* error_page_path =
      [base::apple::FrameworkBundle() pathForResource:@"error_page_loaded"
                                               ofType:@"html"];
  ASSERT_TRUE(error_page_path);
  NSString* forged_url_string =
      [NSString stringWithFormat:@"file://%@?url=%@&dontLoad=true",
                                 error_page_path, @(kTestAppSpecificURL)];
  FakeWebStateObserver observer(web_state());
  SetWebViewURL(forged_url_string);
  // Deliver the KVO notification as Foundation would when WKWebView.URL changes
  // while webView.loading == NO.
  [[web_controller() webViewNavigationObserver]
      observeValueForKeyPath:@"URL"
                    ofObject:mock_web_view_
                      change:@{}
                     context:nullptr];

  // The forged error-page file URL must be ignored by the observer: the
  // committed NavigationItem is NOT updated and remains the attacker page URL.
  NavigationItem* last_committed =
      web_state()->GetNavigationManager()->GetLastCommittedItem();
  ASSERT_TRUE(last_committed);
  EXPECT_EQ(GURL("https://attacker.example/"), last_committed->GetURL());
  // And the ignored change does not dispatch any navigation events.
  EXPECT_FALSE(observer.did_start_navigation_info());
  EXPECT_FALSE(observer.did_finish_navigation_info());

  // Step 4: the identical renderer-initiated app-specific navigation action
  // is still cancelled because the forged error-page URL was ignored and the
  // browser never displayed an error page for this URL.
  callback_called = false;
  [navigation_delegate_ webView:mock_web_view_
      decidePolicyForNavigationAction:action
                          preferences:[[WKWebpagePreferences alloc] init]
                      decisionHandler:^(WKNavigationActionPolicy policy,
                                        WKWebpagePreferences* ignored) {
                        EXPECT_EQ(policy, WKNavigationActionPolicyCancel);
                        callback_called = true;
                      }];
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^{
    return callback_called;
  }));
  EXPECT_FALSE(WebStateImpl::FromWebState(web_state())->HasWebUI());
}

// Tests that reloading an error page is only allowed if it is currently active,
// and back/forward is only allowed if the error page exists in session history.
TEST_F(CRWWebControllerPolicyDeciderTest,
       AllowOrRejectHistoryAndReloadErrorPageNavigation) {
  NSString* path =
      [base::apple::FrameworkBundle() pathForResource:@"error_page_loaded"
                                               ofType:@"html"];
  ASSERT_TRUE(path);
  NSURL* error_url = [NSURL
      URLWithString:[NSString
                        stringWithFormat:@"file://%@?url=chrome://settings",
                                         path]];
  NSMutableURLRequest* request = [NSMutableURLRequest requestWithURL:error_url];
  request.mainDocumentURL = error_url;

  FakeWKFrameInfo* fake_frame = [[FakeWKFrameInfo alloc] init];
  fake_frame.mainFrame = YES;

  CRWFakeWKNavigationAction* action = [[CRWFakeWKNavigationAction alloc] init];
  action.request = request;
  action.targetFrame = (WKFrameInfo*)fake_frame;

  // 1. Reload when current item is NOT the error page (even if present in
  // backList) -> Cancel.
  [fake_wk_list_ setCurrentURL:@"http://www.example.com"
                  backListURLs:@[ [error_url absoluteString] ]
               forwardListURLs:nil];
  action.navigationType = WKNavigationTypeReload;
  __block bool callback_called = false;
  [navigation_delegate_ webView:mock_web_view_
      decidePolicyForNavigationAction:action
                          preferences:[[WKWebpagePreferences alloc] init]
                      decisionHandler:^(WKNavigationActionPolicy policy,
                                        WKWebpagePreferences* ignored) {
                        EXPECT_EQ(policy, WKNavigationActionPolicyCancel);
                        callback_called = true;
                      }];
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^{
    return callback_called;
  }));

  // 2. Reload when current item IS the error page and matches browser
  // NavigationItem -> Allow.
  [fake_wk_list_ setCurrentURL:[error_url absoluteString]];
  auto nav_item = std::make_unique<NavigationItemImpl>();
  nav_item->SetURL(net::GURLWithNSURL(error_url));
  nav_item->SetVirtualURL(GURL("chrome://settings"));
  [[CRWNavigationItemHolder
      holderForBackForwardListItem:fake_wk_list_.currentItem]
      setNavigationItem:std::move(nav_item)];
  action.navigationType = WKNavigationTypeReload;
  callback_called = false;
  [navigation_delegate_ webView:mock_web_view_
      decidePolicyForNavigationAction:action
                          preferences:[[WKWebpagePreferences alloc] init]
                      decisionHandler:^(WKNavigationActionPolicy policy,
                                        WKWebpagePreferences* ignored) {
                        EXPECT_EQ(policy, WKNavigationActionPolicyAllow);
                        callback_called = true;
                      }];
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^{
    return callback_called;
  }));

  // 3. Back/forward targeting an error page while current item is on another
  // page (even if error page is present in backList) -> Cancel.
  [fake_wk_list_ setCurrentURL:@"http://www.example.com"
                  backListURLs:@[ [error_url absoluteString] ]
               forwardListURLs:nil];
  action.navigationType = WKNavigationTypeBackForward;
  callback_called = false;
  [navigation_delegate_ webView:mock_web_view_
      decidePolicyForNavigationAction:action
                          preferences:[[WKWebpagePreferences alloc] init]
                      decisionHandler:^(WKNavigationActionPolicy policy,
                                        WKWebpagePreferences* ignored) {
                        EXPECT_EQ(policy, WKNavigationActionPolicyCancel);
                        callback_called = true;
                      }];
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^{
    return callback_called;
  }));

  // 4. Back/forward when error page is NOT in history -> Cancel.
  [fake_wk_list_ setCurrentURL:@"http://www.example.com"
                  backListURLs:@[ @"http://www.other.com" ]
               forwardListURLs:nil];
  action.navigationType = WKNavigationTypeBackForward;
  callback_called = false;
  [navigation_delegate_ webView:mock_web_view_
      decidePolicyForNavigationAction:action
                          preferences:[[WKWebpagePreferences alloc] init]
                      decisionHandler:^(WKNavigationActionPolicy policy,
                                        WKWebpagePreferences* ignored) {
                        EXPECT_EQ(policy, WKNavigationActionPolicyCancel);
                        callback_called = true;
                      }];
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^{
    return callback_called;
  }));

  // 5. Back/forward when currentItem IS the error page (WebKit updates
  // currentItem to the destination item before calling decidePolicy) -> Allow.
  [fake_wk_list_ setCurrentURL:[error_url absoluteString]];
  auto bf_nav_item = std::make_unique<NavigationItemImpl>();
  bf_nav_item->SetURL(net::GURLWithNSURL(error_url));
  bf_nav_item->SetVirtualURL(GURL("chrome://settings"));
  [[CRWNavigationItemHolder
      holderForBackForwardListItem:fake_wk_list_.currentItem]
      setNavigationItem:std::move(bf_nav_item)];
  action.navigationType = WKNavigationTypeBackForward;
  callback_called = false;
  [navigation_delegate_ webView:mock_web_view_
      decidePolicyForNavigationAction:action
                          preferences:[[WKWebpagePreferences alloc] init]
                      decisionHandler:^(WKNavigationActionPolicy policy,
                                        WKWebpagePreferences* ignored) {
                        EXPECT_EQ(policy, WKNavigationActionPolicyAllow);
                        callback_called = true;
                      }];
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^{
    return callback_called;
  }));

  // 6. Reload/BackForward in subframe -> Cancel.
  fake_frame.mainFrame = NO;
  action.targetFrame = (WKFrameInfo*)fake_frame;
  [fake_wk_list_ setCurrentURL:[error_url absoluteString]];
  action.navigationType = WKNavigationTypeReload;
  callback_called = false;
  [navigation_delegate_ webView:mock_web_view_
      decidePolicyForNavigationAction:action
                          preferences:[[WKWebpagePreferences alloc] init]
                      decisionHandler:^(WKNavigationActionPolicy policy,
                                        WKWebpagePreferences* ignored) {
                        EXPECT_EQ(policy, WKNavigationActionPolicyCancel);
                        callback_called = true;
                      }];
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^{
    return callback_called;
  }));
}

// Tests that reloading an error page whose URL was modified (e.g. via
// history.replaceState) is rejected.
TEST_F(CRWWebControllerPolicyDeciderTest,
       RejectReloadErrorPageWithReplacedState) {
  NSString* path =
      [base::apple::FrameworkBundle() pathForResource:@"error_page_loaded"
                                               ofType:@"html"];
  ASSERT_TRUE(path);

  NSURL* original_error_url = [NSURL
      URLWithString:[NSString stringWithFormat:
                                  @"file://%@?url=http://www.example.com/fail",
                                  path]];
  NSURL* replaced_error_url = [NSURL
      URLWithString:[NSString stringWithFormat:@"file://%@?url=chrome://flags",
                                               path]];

  // In WebKit, history.replaceState mutates currentItem.URL to
  // replaced_error_url.
  [fake_wk_list_ setCurrentURL:[replaced_error_url absoluteString]];

  // Associate a NavigationItemImpl representing the original legitimate error
  // page.
  auto nav_item = std::make_unique<NavigationItemImpl>();
  nav_item->SetURL(net::GURLWithNSURL(original_error_url));
  nav_item->SetVirtualURL(GURL("http://www.example.com/fail"));
  [[CRWNavigationItemHolder
      holderForBackForwardListItem:fake_wk_list_.currentItem]
      setNavigationItem:std::move(nav_item)];

  NSMutableURLRequest* request =
      [NSMutableURLRequest requestWithURL:replaced_error_url];
  request.mainDocumentURL = replaced_error_url;

  FakeWKFrameInfo* fake_frame = [[FakeWKFrameInfo alloc] init];
  fake_frame.mainFrame = YES;

  CRWFakeWKNavigationAction* action = [[CRWFakeWKNavigationAction alloc] init];
  action.request = request;
  action.targetFrame = (WKFrameInfo*)fake_frame;
  action.navigationType = WKNavigationTypeReload;

  __block bool callback_called = false;
  [navigation_delegate_ webView:mock_web_view_
      decidePolicyForNavigationAction:action
                          preferences:[[WKWebpagePreferences alloc] init]
                      decisionHandler:^(WKNavigationActionPolicy policy,
                                        WKWebpagePreferences* ignored) {
                        EXPECT_EQ(policy, WKNavigationActionPolicyCancel);
                        callback_called = true;
                      }];
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^{
    return callback_called;
  }));
}

// Tests that reloading an error page committed via `loadHTMLString:baseURL:`
// over an existing web history item is allowed even though `currentItem.URL`
// remains the web URL, preserves the failed URL as the virtual URL on
// renderer-initiated reload, and clears reload authorization across item
// switches, non-error commits, BFCache restores, WebContent crashes, and
// WebView removal.
TEST_F(CRWWebControllerPolicyDeciderTest,
       AllowReloadForCommittedLoadHTMLStringErrorPageOverWebItem) {
  NSString* web_url_string = @(kTestURLString);
  GURL web_url(kTestURLString);
  CRWWKNavigationHandler* navigation_handler =
      web_controller().navigationHandler;

  CommitInitialWebPage();

  NSURL* error_url = CommitLoadHTMLStringErrorPage();
  ASSERT_TRUE(error_url);

  // Browser reload delegates directly to `[WKWebView reload]` when enabled.
  WKNavigation* browser_reload_nav =
      static_cast<WKNavigation*>([[NSObject alloc] init]);
  OCMExpect([static_cast<WKWebView*>(mock_web_view_) reload])
      .andReturn(browser_reload_nav);
  [web_controller() reloadWithRendererInitiatedNavigation:NO];

  // Reloading the committed `loadHTMLString:` error page in the main frame
  // must be allowed.
  EXPECT_EQ(WKNavigationActionPolicyAllow,
            DecidePolicyForNavigationAction(error_url, WKNavigationTypeReload,
                                            /*main_frame=*/true));

  // Renderer-initiated reload of the error page over a web item must preserve
  // `web_url` as the virtual URL rather than exposing the `file:` URL.
  SimulateCommittedNavigation(error_url.absoluteString);
  NavigationItem* committed_item =
      web_state()->GetNavigationManager()->GetLastCommittedItem();
  ASSERT_TRUE(committed_item);
  EXPECT_EQ(web_url, committed_item->GetVirtualURL());
  // Reload authorization remains intact on the same item if the redirect is
  // cancelled before committing.
  EXPECT_EQ(WKNavigationActionPolicyAllow,
            DecidePolicyForNavigationAction(error_url, WKNavigationTypeReload,
                                            /*main_frame=*/true));

  // Subframe reload and forged error URL reload must still be cancelled.
  EXPECT_EQ(WKNavigationActionPolicyCancel,
            DecidePolicyForNavigationAction(error_url, WKNavigationTypeReload,
                                            /*main_frame=*/false));
  NSURL* forged_error_url =
      [NSURL URLWithString:[NSString stringWithFormat:@"file://%@?url=%@",
                                                      error_url.path,
                                                      @(kTestAppSpecificURL)]];
  EXPECT_EQ(
      WKNavigationActionPolicyCancel,
      DecidePolicyForNavigationAction(forged_error_url, WKNavigationTypeReload,
                                      /*main_frame=*/true));

  // Back/forward to `error_url` while `currentItem.URL` is the web URL must
  // still be cancelled.
  EXPECT_EQ(WKNavigationActionPolicyCancel,
            DecidePolicyForNavigationAction(
                error_url, WKNavigationTypeBackForward, /*main_frame=*/true));

  // Switching to a different `WKBackForwardListItem` with the same web URL
  // (e.g. a BFCache restore of an earlier live visit) must not reuse reload
  // authorization from the error page item, and committing the same error URL
  // on that other item must clear the prior item's reload binding.
  WKBackForwardListItem* original_item = fake_wk_list_.currentItem;
  [fake_wk_list_ setCurrentURL:web_url_string];
  ASSERT_NE(original_item, fake_wk_list_.currentItem);
  auto bf_live_item = std::make_unique<NavigationItemImpl>();
  bf_live_item->SetURL(web_url);
  bf_live_item->SetVirtualURL(web_url);
  [[CRWNavigationItemHolder
      holderForBackForwardListItem:fake_wk_list_.currentItem]
      setNavigationItem:std::move(bf_live_item)];
  EXPECT_EQ(WKNavigationActionPolicyCancel,
            DecidePolicyForNavigationAction(error_url, WKNavigationTypeReload,
                                            /*main_frame=*/true));
  SimulateCommittedNavigation(error_url.absoluteString);
  // Restore `original_item` as `currentItem` to prove that committing the
  // error URL on the other item actually cleared `_committedErrorPageItem`.
  WKBackForwardListItem* second_item = fake_wk_list_.currentItem;
  fake_wk_list_.currentItem = original_item;
  EXPECT_EQ(WKNavigationActionPolicyCancel,
            DecidePolicyForNavigationAction(error_url, WKNavigationTypeReload,
                                            /*main_frame=*/true));
  fake_wk_list_.currentItem = second_item;

  // Re-commit the error page on the new item, then verify that committing a
  // subsequent non-error page clears reload authorization (even if
  // `webView.URL` were later set back to `error_url`).
  ASSERT_TRUE(CommitLoadHTMLStringErrorPage());
  EXPECT_EQ(WKNavigationActionPolicyAllow,
            DecidePolicyForNavigationAction(error_url, WKNavigationTypeReload,
                                            /*main_frame=*/true));
  SimulateCommittedNavigation(web_url_string);
  SetWebViewURL(error_url.absoluteString);
  EXPECT_EQ(WKNavigationActionPolicyCancel,
            DecidePolicyForNavigationAction(error_url, WKNavigationTypeReload,
                                            /*main_frame=*/true));

  // Re-commit the error page, then verify that a quiet `webView.URL` change to
  // a non-error URL (e.g. a KVO-only BFCache restore that skips both
  // `didCommitNavigation:` and `webPageChangedWithContext:`) immediately blocks
  // reload authorization even when `currentItem` is unchanged.
  ASSERT_TRUE(CommitLoadHTMLStringErrorPage());
  EXPECT_EQ(WKNavigationActionPolicyAllow,
            DecidePolicyForNavigationAction(error_url, WKNavigationTypeReload,
                                            /*main_frame=*/true));
  SetWebViewURL(web_url_string);
  EXPECT_EQ(WKNavigationActionPolicyCancel,
            DecidePolicyForNavigationAction(error_url, WKNavigationTypeReload,
                                            /*main_frame=*/true));

  // Verify that a non-error fast page change
  // (`webPageChangedWithContext:webView:`) also clears tracked reload
  // authorization even when `currentItem` is unchanged.
  std::unique_ptr<NavigationContextImpl> bf_context =
      NavigationContextImpl::CreateNavigationContext(
          web_state(), web_url, /*has_user_gesture=*/true,
          ui::PAGE_TRANSITION_FORWARD_BACK, /*is_renderer_initiated=*/false);
  [navigation_handler webPageChangedWithContext:bf_context.get()
                                        webView:mock_web_view_];
  SetWebViewURL(error_url.absoluteString);
  EXPECT_EQ(WKNavigationActionPolicyCancel,
            DecidePolicyForNavigationAction(error_url, WKNavigationTypeReload,
                                            /*main_frame=*/true));

  // Re-commit the error page, verify reload is allowed, then arm a pending
  // `allowedErrorPageFileURL` and verify WebContent termination clears both.
  ASSERT_TRUE(CommitLoadHTMLStringErrorPage());
  EXPECT_EQ(WKNavigationActionPolicyAllow,
            DecidePolicyForNavigationAction(error_url, WKNavigationTypeReload,
                                            /*main_frame=*/true));
  navigation_handler.allowedErrorPageFileURL = error_url;
  ASSERT_TRUE(navigation_handler.allowedErrorPageFileURL);
  StopObservingWebStatesForRenderProcessGone();
  [navigation_delegate_ webViewWebContentProcessDidTerminate:mock_web_view_];
  EXPECT_FALSE(navigation_handler.allowedErrorPageFileURL);
  EXPECT_EQ(WKNavigationActionPolicyCancel,
            DecidePolicyForNavigationAction(error_url, WKNavigationTypeReload,
                                            /*main_frame=*/true));

  // Re-commit the error page, verify reload is allowed, then arm a pending
  // `allowedErrorPageFileURL` and verify `removeWebView` (via
  // `setWebView:nil`) clears both.
  ASSERT_TRUE(CommitLoadHTMLStringErrorPage());
  EXPECT_EQ(WKNavigationActionPolicyAllow,
            DecidePolicyForNavigationAction(error_url, WKNavigationTypeReload,
                                            /*main_frame=*/true));
  navigation_handler.allowedErrorPageFileURL = error_url;
  ASSERT_TRUE(navigation_handler.allowedErrorPageFileURL);
  [web_controller() removeWebView];
  EXPECT_FALSE(navigation_handler.allowedErrorPageFileURL);
  // Re-inject the mock web view so `navigation_delegate_` is restored for the
  // policy check and `TearDown()`.
  CRWFakeWebViewContentView* reinjected_content_view =
      [[CRWFakeWebViewContentView alloc] initWithMockWebView:mock_web_view_
                                                  scrollView:scroll_view_];
  [web_controller() injectWebViewContentView:reinjected_content_view];
  EXPECT_EQ(WKNavigationActionPolicyCancel,
            DecidePolicyForNavigationAction(error_url, WKNavigationTypeReload,
                                            /*main_frame=*/true));
}

// Helper base class that disables `kUseWebViewReloadForErrorPages` before
// `WebTest` constructs `WebTaskEnvironment`, avoiding FeatureList data races.
class ScopedDisableUseWebViewReloadForErrorPages {
 protected:
  ScopedDisableUseWebViewReloadForErrorPages() {
    scoped_feature_list_.InitAndDisableFeature(
        web::features::kUseWebViewReloadForErrorPages);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

class CRWWebControllerPolicyDeciderErrorReloadDisabledTest
    : private ScopedDisableUseWebViewReloadForErrorPages,
      public CRWWebControllerPolicyDeciderTest {};

// Tests that disabling `kUseWebViewReloadForErrorPages` restores pre-fix
// behavior: `reloadWithRendererInitiatedNavigation:` falls back to
// `loadCurrentURLWithRendererInitiatedNavigation:` instead of calling
// `[WKWebView reload]`, and reloads of `loadHTMLString:baseURL:` error pages
// over web history items are not authorized.
TEST_F(CRWWebControllerPolicyDeciderErrorReloadDisabledTest,
       FallbackAndCancelReloadWhenFeatureDisabled) {
  CommitInitialWebPage();
  NSURL* error_url = CommitLoadHTMLStringErrorPage();
  ASSERT_TRUE(error_url);

  // When disabled, reloading an error page must bypass `[WKWebView reload]`
  // and navigate to the current back/forward item instead.
  OCMReject([static_cast<WKWebView*>(mock_web_view_) reload]);
  OCMExpect([static_cast<WKWebView*>(mock_web_view_)
      goToBackForwardListItem:fake_wk_list_.currentItem]);
  [web_controller() reloadWithRendererInitiatedNavigation:NO];

  EXPECT_EQ(WKNavigationActionPolicyCancel,
            DecidePolicyForNavigationAction(error_url, WKNavigationTypeReload,
                                            /*main_frame=*/true));
}

// Tests that when a provisional navigation fails with an NSError reporting a
// forged failing URL that does not match the navigation context URL, the
// error's failing URL is rewritten to the navigation context URL, and
// navigation to an error page embedding the forged URL is cancelled.
TEST_F(CRWWebControllerPolicyDeciderTest,
       RejectNavigationToForgedErrorPageURLAfterFailingNavigation) {
  WKNavigation* navigation =
      static_cast<WKNavigation*>([[NSObject alloc] init]);
  SetWebViewURL(@(kTestAttackerURL));
  [navigation_delegate_ webView:mock_web_view_
      didStartProvisionalNavigation:navigation];

  NSURL* forged_failing_url = [NSURL URLWithString:@(kTestAppSpecificURL)];
  NSDictionary* user_info = @{
    NSURLErrorFailingURLErrorKey : forged_failing_url,
  };
  NSError* error = [NSError errorWithDomain:NSURLErrorDomain
                                       code:NSURLErrorCannotConnectToHost
                                   userInfo:user_info];

  [navigation_delegate_ webView:mock_web_view_
      didFailProvisionalNavigation:navigation
                         withError:error];

  NSURL* allowed_error_url =
      [web_controller() navigationHandler].allowedErrorPageFileURL;
  ASSERT_TRUE(allowed_error_url);

  // The allowed error page file URL must embed the legitimate navigation
  // context URL, not the forged failing URL.
  GURL allowed_failing_url = [CRWErrorPageHelper
      failedNavigationURLFromErrorPageFileURL:net::GURLWithNSURL(
                                                  allowed_error_url)];
  EXPECT_EQ(GURL(kTestAttackerURL), allowed_failing_url);
  EXPECT_NE(GURL(kTestAppSpecificURL), allowed_failing_url);

  // A navigation to the forged error page URL embedding the app-specific URL
  // must be cancelled because the handler did not authorize it.
  NSString* path =
      [base::apple::FrameworkBundle() pathForResource:@"error_page_loaded"
                                               ofType:@"html"];
  ASSERT_TRUE(path);
  NSURL* forged_error_page_url =
      [NSURL URLWithString:[NSString stringWithFormat:@"file://%@?url=%@", path,
                                                      @(kTestAppSpecificURL)]];
  NSMutableURLRequest* forged_request =
      [NSMutableURLRequest requestWithURL:forged_error_page_url];
  forged_request.mainDocumentURL = forged_error_page_url;

  FakeWKFrameInfo* fake_frame = [[FakeWKFrameInfo alloc] init];
  fake_frame.mainFrame = YES;

  CRWFakeWKNavigationAction* action = [[CRWFakeWKNavigationAction alloc] init];
  action.request = forged_request;
  action.targetFrame = (WKFrameInfo*)fake_frame;

  __block bool callback_called = false;
  [navigation_delegate_ webView:mock_web_view_
      decidePolicyForNavigationAction:action
                          preferences:[[WKWebpagePreferences alloc] init]
                      decisionHandler:^(WKNavigationActionPolicy policy,
                                        WKWebpagePreferences* ignored) {
                        EXPECT_EQ(policy, WKNavigationActionPolicyCancel);
                        callback_called = true;
                      }];
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^{
    return callback_called;
  }));
}

// Tests that when a provisional navigation fails with a forged failing URL,
// navigation to the legitimate error page with the rewritten failing URL is
// allowed and clears `allowedErrorPageFileURL`.
TEST_F(CRWWebControllerPolicyDeciderTest,
       AllowNavigationToRewrittenErrorPageURLAfterFailingNavigation) {
  WKNavigation* navigation =
      static_cast<WKNavigation*>([[NSObject alloc] init]);
  SetWebViewURL(@(kTestAttackerURL));
  [navigation_delegate_ webView:mock_web_view_
      didStartProvisionalNavigation:navigation];

  NSURL* forged_failing_url = [NSURL URLWithString:@(kTestAppSpecificURL)];
  NSDictionary* user_info = @{
    NSURLErrorFailingURLErrorKey : forged_failing_url,
  };
  NSError* error = [NSError errorWithDomain:NSURLErrorDomain
                                       code:NSURLErrorCannotConnectToHost
                                   userInfo:user_info];

  [navigation_delegate_ webView:mock_web_view_
      didFailProvisionalNavigation:navigation
                         withError:error];

  NSURL* allowed_error_url =
      [web_controller() navigationHandler].allowedErrorPageFileURL;
  ASSERT_TRUE(allowed_error_url);

  // The legitimate error page load with the rewritten context URL is allowed
  // and clears `allowedErrorPageFileURL`.
  NSMutableURLRequest* allowed_request =
      [NSMutableURLRequest requestWithURL:allowed_error_url];
  allowed_request.mainDocumentURL = allowed_error_url;

  FakeWKFrameInfo* fake_frame = [[FakeWKFrameInfo alloc] init];
  fake_frame.mainFrame = YES;

  CRWFakeWKNavigationAction* action = [[CRWFakeWKNavigationAction alloc] init];
  action.request = allowed_request;
  action.targetFrame = (WKFrameInfo*)fake_frame;

  __block bool callback_called = false;
  [navigation_delegate_ webView:mock_web_view_
      decidePolicyForNavigationAction:action
                          preferences:[[WKWebpagePreferences alloc] init]
                      decisionHandler:^(WKNavigationActionPolicy policy,
                                        WKWebpagePreferences* ignored) {
                        EXPECT_EQ(policy, WKNavigationActionPolicyAllow);
                        callback_called = true;
                      }];
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^{
    return callback_called;
  }));

  EXPECT_FALSE([web_controller() navigationHandler].allowedErrorPageFileURL);
}

// Tests that when a provisional navigation fails with an NSError reporting the
// actual URL of the navigation context, the failing URL is preserved.
TEST_F(CRWWebControllerPolicyDeciderTest,
       MatchingFailingURLInErrorPreservedInAllowedErrorPage) {
  WKNavigation* navigation =
      static_cast<WKNavigation*>([[NSObject alloc] init]);
  SetWebViewURL(@(kTestAttackerURL));
  [navigation_delegate_ webView:mock_web_view_
      didStartProvisionalNavigation:navigation];

  NSURL* legitimate_failing_url = [NSURL URLWithString:@(kTestAttackerURL)];
  NSDictionary* user_info = @{
    NSURLErrorFailingURLErrorKey : legitimate_failing_url,
  };
  NSError* error = [NSError errorWithDomain:NSURLErrorDomain
                                       code:NSURLErrorCannotConnectToHost
                                   userInfo:user_info];

  [navigation_delegate_ webView:mock_web_view_
      didFailProvisionalNavigation:navigation
                         withError:error];

  NSURL* allowed_error_url =
      [web_controller() navigationHandler].allowedErrorPageFileURL;
  ASSERT_TRUE(allowed_error_url);

  GURL allowed_failing_url = [CRWErrorPageHelper
      failedNavigationURLFromErrorPageFileURL:net::GURLWithNSURL(
                                                  allowed_error_url)];
  EXPECT_EQ(GURL(kTestAttackerURL), allowed_failing_url);
}

// Tests that when a provisional navigation fails with NSURLErrorCancelled and a
// forged app-specific failing URL, the error is sanitized so the load is
// correctly cancelled instead of ignored.
TEST_F(CRWWebControllerPolicyDeciderTest,
       CancelledErrorWithForgedAppSpecificURLStillCancelsNavigation) {
  WKNavigation* navigation =
      static_cast<WKNavigation*>([[NSObject alloc] init]);
  SetWebViewURL(@(kTestAttackerURL));
  [navigation_delegate_ webView:mock_web_view_
      didStartProvisionalNavigation:navigation];

  ASSERT_TRUE([[web_controller() navigationHandler].navigationStates
      contextForNavigation:navigation]);

  NSURL* forged_failing_url = [NSURL URLWithString:@(kTestAppSpecificURL)];
  NSDictionary* user_info = @{
    NSURLErrorFailingURLErrorKey : forged_failing_url,
  };
  NSError* error = [NSError errorWithDomain:NSURLErrorDomain
                                       code:NSURLErrorCancelled
                                   userInfo:user_info];

  [navigation_delegate_ webView:mock_web_view_
      didFailProvisionalNavigation:navigation
                         withError:error];

  // The navigation should be cancelled and removed from active navigations.
  EXPECT_FALSE([[web_controller() navigationHandler].navigationStates
      contextForNavigation:navigation]);
}

// Tests that when a provisional navigation is redirected and fails with an
// NSError containing the pre-redirect URL in NSURLErrorFailingURLErrorKey,
// the failing URL is rewritten to the navigation context's redirected URL in
// the allowed error page.
TEST_F(CRWWebControllerPolicyDeciderTest,
       RedirectFailingURLRewrittenToNavigationContextURL) {
  WKNavigation* navigation =
      static_cast<WKNavigation*>([[NSObject alloc] init]);
  const char kInitialURL[] = "https://initial.example/";
  const char kRedirectURL[] = "https://redirect.example/";

  SetWebViewURL(@(kInitialURL));
  [navigation_delegate_ webView:mock_web_view_
      didStartProvisionalNavigation:navigation];

  // Simulate server redirect to kRedirectURL.
  SetWebViewURL(@(kRedirectURL));
  [navigation_delegate_ webView:mock_web_view_
      didReceiveServerRedirectForProvisionalNavigation:navigation];

  // The error still reports the pre-redirect URL.
  NSURL* initial_failing_url = [NSURL URLWithString:@(kInitialURL)];
  NSDictionary* user_info = @{
    NSURLErrorFailingURLErrorKey : initial_failing_url,
  };
  NSError* error = [NSError errorWithDomain:NSURLErrorDomain
                                       code:NSURLErrorCannotConnectToHost
                                   userInfo:user_info];

  [navigation_delegate_ webView:mock_web_view_
      didFailProvisionalNavigation:navigation
                         withError:error];

  NSURL* allowed_error_url =
      [web_controller() navigationHandler].allowedErrorPageFileURL;
  ASSERT_TRUE(allowed_error_url);

  // The allowed error page must embed the redirected navigation context URL,
  // not the pre-redirect URL from the NSError.
  GURL allowed_failing_url = [CRWErrorPageHelper
      failedNavigationURLFromErrorPageFileURL:net::GURLWithNSURL(
                                                  allowed_error_url)];
  EXPECT_EQ(GURL(kRedirectURL), allowed_failing_url);
}

// Tests that a committed NavigationItem with an app-specific VirtualURL but a
// non-app-specific actual URL (such as `about://newtab/` with virtual URL
// `chrome://newtab/`) does not grant privileges to navigate to app-specific
// WebUI URLs via renderer-initiated navigations.
TEST_F(
    CRWWebControllerPolicyDeciderTest,
    NonAppSpecificURLWithAppSpecificVirtualURLDoesNotGrantAppSpecificNavigation) {
  WKNavigation* navigation =
      static_cast<WKNavigation*>([[NSObject alloc] init]);
  SetWebViewURL(@"about://newtab/");
  [navigation_delegate_ webView:mock_web_view_
      didStartProvisionalNavigation:navigation];
  [fake_wk_list_ setCurrentURL:@"about://newtab/"];
  [navigation_delegate_ webView:mock_web_view_ didCommitNavigation:navigation];
  [navigation_delegate_ webView:mock_web_view_ didFinishNavigation:navigation];

  NavigationItem* last_committed =
      web_state()->GetNavigationManager()->GetLastCommittedItem();
  ASSERT_TRUE(last_committed);
  last_committed->SetVirtualURL(GURL(kTestAppSpecificURL));
  EXPECT_EQ(GURL("about://newtab/"), last_committed->GetURL());
  EXPECT_EQ(GURL(kTestAppSpecificURL), last_committed->GetVirtualURL());

  NSURL* app_url = [NSURL URLWithString:@(kTestAppSpecificURL)];
  NSMutableURLRequest* app_request =
      [NSMutableURLRequest requestWithURL:app_url];
  app_request.mainDocumentURL = [NSURL URLWithString:@"about://newtab/"];

  FakeWKFrameInfo* main_frame = [[FakeWKFrameInfo alloc] init];
  main_frame.mainFrame = YES;
  main_frame.webView = mock_web_view_;

  CRWFakeWKNavigationAction* action = [[CRWFakeWKNavigationAction alloc] init];
  action.request = app_request;
  action.navigationType = WKNavigationTypeLinkActivated;
  action.targetFrame = (WKFrameInfo*)main_frame;

  // Because the committed actual URL (`about://newtab/`) is not app-specific,
  // a renderer-initiated navigation to an app-specific URL must be cancelled.
  __block bool callback_called = false;
  [navigation_delegate_ webView:mock_web_view_
      decidePolicyForNavigationAction:action
                          preferences:[[WKWebpagePreferences alloc] init]
                      decisionHandler:^(WKNavigationActionPolicy policy,
                                        WKWebpagePreferences* ignored) {
                        EXPECT_EQ(policy, WKNavigationActionPolicyCancel);
                        callback_called = true;
                      }];
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^{
    return callback_called;
  }));
  EXPECT_FALSE(WebStateImpl::FromWebState(web_state())->HasWebUI());

  // When both the actual URL and VirtualURL of the committed item are
  // app-specific, the renderer-initiated navigation is allowed.
  last_committed->SetURL(GURL(kTestAppSpecificURL));
  app_request.mainDocumentURL = app_url;
  callback_called = false;
  [navigation_delegate_ webView:mock_web_view_
      decidePolicyForNavigationAction:action
                          preferences:[[WKWebpagePreferences alloc] init]
                      decisionHandler:^(WKNavigationActionPolicy policy,
                                        WKWebpagePreferences* ignored) {
                        EXPECT_EQ(policy, WKNavigationActionPolicyAllow);
                        callback_called = true;
                      }];
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^{
    return callback_called;
  }));
}

// Tests that WebUI is not created when a navigation is cancelled by a policy
// decider, and is created when the policy decider allows the navigation.
TEST_F(CRWWebControllerPolicyDeciderTest,
       WebUINotCreatedWhenPolicyDeciderCancelsNavigation) {
  class MinimalWebUIControllerFactory : public WebUIIOSControllerFactory {
   public:
    std::unique_ptr<WebUIIOSController> CreateWebUIIOSControllerForURL(
        WebUIIOS* web_ui,
        const GURL& url) const override {
      return std::make_unique<WebUIIOSController>(web_ui, url.GetHost());
    }
    NSInteger GetErrorCodeForWebUIURL(const GURL& url) const override {
      return url.SchemeIs(kTestWebUIScheme) ? 0 : NSURLErrorUnsupportedURL;
    }
  };

  MinimalWebUIControllerFactory factory;
  WebUIIOSControllerFactory::RegisterFactory(&factory);

  [fake_wk_list_ setCurrentURL:@(kTestAppSpecificURL)];
  NSURL* app_url = [NSURL URLWithString:@(kTestAppSpecificURL)];
  NSMutableURLRequest* app_request =
      [NSMutableURLRequest requestWithURL:app_url];
  app_request.mainDocumentURL = app_url;

  FakeWKFrameInfo* main_frame = [[FakeWKFrameInfo alloc] init];
  main_frame.mainFrame = YES;
  main_frame.webView = mock_web_view_;

  CRWFakeWKNavigationAction* action = [[CRWFakeWKNavigationAction alloc] init];
  action.request = app_request;
  action.navigationType = WKNavigationTypeBackForward;
  action.targetFrame = (WKFrameInfo*)main_frame;

  FakeWebStatePolicyDecider policy_decider(web_state());
  policy_decider.SetShouldAllowRequest(
      web::WebStatePolicyDecider::PolicyDecision::Cancel());

  WebStateImpl* web_state_impl = WebStateImpl::FromWebState(web_state());

  // 1. Back-forward navigation to an app-specific URL cancelled by a policy
  // decider must not create a WebUI instance on the WebState.
  __block bool callback_called = false;
  [navigation_delegate_ webView:mock_web_view_
      decidePolicyForNavigationAction:action
                          preferences:[[WKWebpagePreferences alloc] init]
                      decisionHandler:^(WKNavigationActionPolicy policy,
                                        WKWebpagePreferences* ignored) {
                        EXPECT_EQ(policy, WKNavigationActionPolicyCancel);
                        callback_called = true;
                      }];
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^{
    return callback_called;
  }));
  EXPECT_FALSE(web_state_impl->HasWebUI());

  // 2. When the policy decider allows the navigation, WebUI is created.
  policy_decider.SetShouldAllowRequest(
      web::WebStatePolicyDecider::PolicyDecision::Allow());
  callback_called = false;
  [navigation_delegate_ webView:mock_web_view_
      decidePolicyForNavigationAction:action
                          preferences:[[WKWebpagePreferences alloc] init]
                      decisionHandler:^(WKNavigationActionPolicy policy,
                                        WKWebpagePreferences* ignored) {
                        EXPECT_EQ(policy, WKNavigationActionPolicyAllow);
                        callback_called = true;
                      }];
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^{
    return callback_called;
  }));
  EXPECT_TRUE(web_state_impl->HasWebUI());

  web_state_impl->ClearWebUI();
  WebUIIOSControllerFactory::DeregisterFactory(&factory);
}

// Tests that a back-forward navigation to an app-specific URL is only allowed
// when `backForwardList.currentItem.URL` matches the requested app-specific
// URL, and is rejected when a back-forward navigation to a regular web URL
// redirects to an app-specific URL.
TEST_F(CRWWebControllerPolicyDeciderTest,
       BackForwardAppSpecificNavigationRequiresMatchingCurrentItemURL) {
  NSURL* app_url = [NSURL URLWithString:@(kTestAppSpecificURL)];
  NSMutableURLRequest* app_request =
      [NSMutableURLRequest requestWithURL:app_url];
  app_request.mainDocumentURL = app_url;

  FakeWKFrameInfo* main_frame = [[FakeWKFrameInfo alloc] init];
  main_frame.mainFrame = YES;
  main_frame.webView = mock_web_view_;

  CRWFakeWKNavigationAction* action = [[CRWFakeWKNavigationAction alloc] init];
  action.request = app_request;
  action.navigationType = WKNavigationTypeBackForward;
  action.targetFrame = (WKFrameInfo*)main_frame;

  // 1. Back-forward navigation where `currentItem` is a web URL (e.g. a server
  // redirect from a history entry to an app-specific URL) must be cancelled.
  [fake_wk_list_ setCurrentURL:@(kTestURLString)];
  __block bool callback_called = false;
  [navigation_delegate_ webView:mock_web_view_
      decidePolicyForNavigationAction:action
                          preferences:[[WKWebpagePreferences alloc] init]
                      decisionHandler:^(WKNavigationActionPolicy policy,
                                        WKWebpagePreferences* ignored) {
                        EXPECT_EQ(policy, WKNavigationActionPolicyCancel);
                        callback_called = true;
                      }];
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^{
    return callback_called;
  }));
  EXPECT_FALSE(WebStateImpl::FromWebState(web_state())->HasWebUI());

  // 2. Back-forward navigation where `currentItem` matches the requested
  // app-specific URL is allowed.
  [fake_wk_list_ setCurrentURL:@(kTestAppSpecificURL)];
  callback_called = false;
  [navigation_delegate_ webView:mock_web_view_
      decidePolicyForNavigationAction:action
                          preferences:[[WKWebpagePreferences alloc] init]
                      decisionHandler:^(WKNavigationActionPolicy policy,
                                        WKWebpagePreferences* ignored) {
                        EXPECT_EQ(policy, WKNavigationActionPolicyAllow);
                        callback_called = true;
                      }];
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^{
    return callback_called;
  }));
}

// Test fixture for window.open tests.
class WindowOpenByDomTest : public WebTestWithWebController {
 protected:
  void SetUp() override {
    WebTestWithWebController::SetUp();
    net::test_server::RegisterDefaultHandlers(&server_);
    ASSERT_TRUE(server_.Start());
    // The opener URL must be the origin root: WKWebView reports the opener of
    // a popup through the origin-only Referer header, which is what the popup
    // tests compare against.
    opener_url_ = server_.GetURL("/");
    web_state()->SetDelegate(&delegate_);
    LoadHtml(@"<html><body></body></html>", opener_url_);
  }
  // Executes JavaScript that opens a new window and returns evaluation result
  // as a string.
  id OpenWindowByDom() {
    NSString* const kOpenWindowScript =
        @"w = window.open('javascript:void(0);', target='_blank');"
         "w ? w.toString() : null;";
    return ExecuteJavaScript(kOpenWindowScript);
  }

  // Executes JavaScript that closes previously opened window.
  void CloseWindow() { ExecuteJavaScript(@"w.close()"); }

  // URL of a page which opens child windows.
  GURL opener_url_;
  net::EmbeddedTestServer server_;
  FakeWebStateDelegate delegate_;
};

// Tests that absence of web state delegate is handled gracefully.
TEST_F(WindowOpenByDomTest, NoDelegate) {
  web_state()->SetDelegate(nullptr);

  EXPECT_NSEQ([NSNull null], OpenWindowByDom());

  EXPECT_TRUE(delegate_.child_windows().empty());
  EXPECT_TRUE(delegate_.popups().empty());
}

// Tests that window.open triggered by user gesture opens a new non-popup
// window.
TEST_F(WindowOpenByDomTest, OpenWithUserGesture) {
  [web_controller() touched:YES];
  EXPECT_NSEQ(@"[object Window]", OpenWindowByDom());

  ASSERT_EQ(1U, delegate_.child_windows().size());
  ASSERT_TRUE(delegate_.child_windows()[0]);
  EXPECT_TRUE(delegate_.popups().empty());
}

// Tests that window.open executed w/o user gesture does not open a new window,
// but blocks popup instead.
TEST_F(WindowOpenByDomTest, BlockPopup) {
  EXPECT_NSEQ([NSNull null], OpenWindowByDom());

  EXPECT_TRUE(delegate_.child_windows().empty());
  ASSERT_EQ(1U, delegate_.popups().size());
  EXPECT_EQ(GURL("javascript:void(0);"), delegate_.popups()[0].url);
  EXPECT_EQ(opener_url_, delegate_.popups()[0].opener_url);
}

// Tests that window.open executed w/o user gesture opens a new window, assuming
// that delegate allows popups.
TEST_F(WindowOpenByDomTest, DontBlockPopup) {
  delegate_.allow_popups(opener_url_);
  EXPECT_NSEQ(@"[object Window]", OpenWindowByDom());

  ASSERT_EQ(1U, delegate_.child_windows().size());
  ASSERT_TRUE(delegate_.child_windows()[0]);
  EXPECT_TRUE(delegate_.popups().empty());
}

// Tests that window.close closes the web state.
// TODO(crbug.com/40218609): Flaky test.
TEST_F(WindowOpenByDomTest, CloseWindow) {
  delegate_.allow_popups(opener_url_);
  ASSERT_NSEQ(@"[object Window]", OpenWindowByDom());

  ASSERT_EQ(1U, delegate_.child_windows().size());
  ASSERT_TRUE(delegate_.child_windows()[0]);
  EXPECT_TRUE(delegate_.popups().empty());

  delegate_.child_windows()[0]->SetDelegate(&delegate_);
  CloseWindow();
  base::test::ios::SpinRunLoopWithMinDelay(base::Seconds(1));
  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(delegate_.child_windows().empty());
  EXPECT_TRUE(delegate_.popups().empty());
}

// Tests that calling document.write() on a newly-opened window doesn't crash.
TEST_F(WindowOpenByDomTest, DocumentWrite) {
  delegate_.allow_popups(opener_url_);

  // Reload the child window with a page served by the test server so the
  // meta-refresh navigation completes and replaces the written content.
  NSString* const kDocumentWriteScript = [NSString
      stringWithFormat:@"var w = window.open();"
                        "w.document.write('<p>Hello</p>');"
                        "w.document.write(\"<meta http-equiv='refresh' "
                        "content='0; url=%s'>\");"
                        "w.document.close();",
                       server_.GetURL("/echo").spec().c_str()];

  ExecuteJavaScript(kDocumentWriteScript);
  EXPECT_EQ(1U, delegate_.child_windows().size());

  EXPECT_TRUE(test::WaitForWebViewNotContainingText(
      delegate_.child_windows()[0].get(), "Hello"));
}

// Tests page title changes.
typedef WebTestWithWebState CRWWebControllerTitleTest;

TEST_F(CRWWebControllerTitleTest, TitleChange) {
  // Observes and waits for TitleWasSet call.
  class TitleObserver : public WebStateObserver {
   public:
    TitleObserver() = default;

    TitleObserver(const TitleObserver&) = delete;
    TitleObserver& operator=(const TitleObserver&) = delete;

    // Returns number of times `TitleWasSet` was called.
    int title_change_count() { return title_change_count_; }
    // WebStateObserver overrides:
    void TitleWasSet(WebState* web_state) override { title_change_count_++; }
    void WebStateDestroyed(WebState* web_state) override { NOTREACHED(); }

   private:
    int title_change_count_ = 0;
  };

  TitleObserver observer;
  base::ScopedObservation<WebState, WebStateObserver> scoped_observer(
      &observer);
  scoped_observer.Observe(web_state());
  ASSERT_EQ(0, observer.title_change_count());

  // Expect TitleWasSet callback after the page is loaded and due to WKWebView
  // title change KVO. Title updates happen asynchronously, so wait until the
  // title is updated.
  LoadHtml(@"<title>Title1</title>");
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return web_state()->GetTitle() == u"Title1";
  }));
  EXPECT_EQ(2, observer.title_change_count());

  // Expect at least one more TitleWasSet callback after changing title via
  // JavaScript. On iOS 10 WKWebView fires 3 callbacks after JS excucution
  // with the following title changes: "Title2", "" and "Title2".
  // TODO(crbug.com/40508196): There should be only 2 calls of TitleWasSet.
  // Fix expecteation when WKWebView stops sending extra KVO calls.
  ExecuteJavaScript(@"window.document.title = 'Title2';");
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return web_state()->GetTitle() == u"Title2";
  }));
  EXPECT_GE(observer.title_change_count(), 3);
}

// Tests that fragment change navigations use title from the previous page.
TEST_F(CRWWebControllerTitleTest, FragmentChangeNavigationsUsePreviousTitle) {
  LoadHtml(@"<title>Title1</title>");
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return web_state()->GetTitle() == u"Title1";
  }));
  ExecuteJavaScript(@"window.location.hash = '#1'");
  EXPECT_EQ(u"Title1", web_state()->GetTitle());
}

typedef WebTestWithWebState CRWWebControllerObscuredInsetsTest;

// Tests that obscured insets are not reset when a cross-document navigation
// commits. Resetting them, even briefly, visibly shifts the page content by the
// top inset (crbug.com/585623239).
TEST_F(CRWWebControllerObscuredInsetsTest, PreservedAcrossNavigation) {
  if (!@available(iOS 26, *)) {
    GTEST_SKIP() << "kContentInset mode is only supported on iOS 26+";
  }
  LoadHtml(@"<p>Page1</p>", GURL("https://chromium.test/1"));
  id<CRWWebViewProxy> web_view_proxy = web_state()->GetWebViewProxy();
  const UIEdgeInsets obscured_insets = UIEdgeInsetsMake(100, 0, 50, 0);
  web_view_proxy.obscuredInsets = obscured_insets;
  CRWWebViewScrollViewProxy* scroll_view_proxy = web_view_proxy.scrollViewProxy;
  ASSERT_EQ(obscured_insets.top, scroll_view_proxy.contentInset.top);

  LoadHtml(@"<p>Page2</p>", GURL("https://chromium.test/2"));
  EXPECT_EQ(obscured_insets.top, scroll_view_proxy.contentInset.top);
}

// Tests page under-page background color changes.
typedef WebTestWithWebState CRWWebControllerUnderPageBackgroundColorTest;

// Tests that observers are notified when the page's background color changes.
TEST_F(CRWWebControllerUnderPageBackgroundColorTest,
       NotifiesObserversOnColorChange) {
  UnderPageBackgroundColorObserver observer;
  base::ScopedObservation<WebState, WebStateObserver> scoped_observer(
      &observer);
  scoped_observer.Observe(web_state());
  // Blocks can't copy `observer`, so they capture a pointer.
  UnderPageBackgroundColorObserver* observer_ptr = &observer;

  LoadHtml(@"<html><body style='background-color:rgb(255, 0, 0)'></body>"
           @"</html>");
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return observer_ptr->color_change_count() > 0 &&
           IsOpaqueColor(observer_ptr->notified_color(), 1, 0, 0);
  }));

  const int count_after_load = observer.color_change_count();
  ExecuteJavaScript(@"document.body.style.backgroundColor = 'rgb(0, 0, 255)';");
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return observer_ptr->color_change_count() > count_after_load &&
           IsOpaqueColor(observer_ptr->notified_color(), 0, 0, 1);
  }));
}

// Tests that observers are notified, and see the current color, when the user
// interface style may change the under-page background color, e.g. when an
// ancestor view or window's overridden dark style is lifted.
TEST_F(CRWWebControllerUnderPageBackgroundColorTest,
       NotifiesObserversOnUserInterfaceStyleChange) {
  if (!@available(iOS 17.0, *)) {
    GTEST_SKIP() << "Trait change registration requires iOS 17+";
  }

  // The web view only inherits its ancestors' style while the web state's view
  // is in a window. Otherwise, it's stashed elsewhere.
  UIView* view = web_state()->GetView();
  [GetAnyKeyWindow() addSubview:view];
  base::ScopedClosureRunner remove_view(base::BindOnce(
      [](UIView* view_to_remove) { [view_to_remove removeFromSuperview]; },
      view));
  view.overrideUserInterfaceStyle = UIUserInterfaceStyleLight;
  LoadHtml(@"<html><body style='background-color:white'></body></html>");
  // The page's color arrives after the load.
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return IsOpaqueColor(web_state()->GetUnderPageBackgroundColor(), 1, 1, 1);
  }));
  UIColor* light_color = web_state()->GetUnderPageBackgroundColor();

  UnderPageBackgroundColorObserver observer;
  base::ScopedObservation<WebState, WebStateObserver> scoped_observer(
      &observer);
  scoped_observer.Observe(web_state());

  view.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
  if (@available(iOS 17.0, *)) {
    [view updateTraitsIfNeeded];
  }
  // Whether WebKit resolves the page's color differently in the dark style
  // depends on the iOS version, so only the notification is checked.
  UIColor* dark_color = web_state()->GetUnderPageBackgroundColor();
  EXPECT_GT(observer.color_change_count(), 0);
  EXPECT_NSEQ(dark_color, observer.notified_color());

  observer.Reset();
  view.overrideUserInterfaceStyle = UIUserInterfaceStyleLight;
  if (@available(iOS 17.0, *)) {
    [view updateTraitsIfNeeded];
  }
  EXPECT_GT(observer.color_change_count(), 0);
  EXPECT_NSEQ(light_color, web_state()->GetUnderPageBackgroundColor());
  EXPECT_NSEQ(light_color, observer.notified_color());
}

// Tests that tearing down the web view (e.g. disabling web usage) notifies
// observers that the under-page background color became nil.
TEST_F(CRWWebControllerUnderPageBackgroundColorTest,
       NotifiesObserversOnWebViewTeardown) {
  LoadHtml(@"<html><body style='background-color:rgb(255, 0, 0)'></body>"
           @"</html>");
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return IsOpaqueColor(web_state()->GetUnderPageBackgroundColor(), 1, 0, 0);
  }));

  UnderPageBackgroundColorObserver observer;
  base::ScopedObservation<WebState, WebStateObserver> scoped_observer(
      &observer);
  scoped_observer.Observe(web_state());

  web_state()->SetWebUsageEnabled(false);
  EXPECT_EQ(1, observer.color_change_count());
  EXPECT_EQ(nil, observer.notified_color());
  EXPECT_EQ(nil, web_state()->GetUnderPageBackgroundColor());
}

// Test fixture for JavaScript execution.
class ScriptExecutionTest : public WebTestWithWebController {
 protected:
  // Calls `executeUserJavaScript:completionHandler:`, waits for script
  // execution completion, and synchronously returns the result.
  id ExecuteUserJavaScript(NSString* java_script, NSError** error) {
    __block id script_result = nil;
    __block NSError* script_error = nil;
    __block bool script_executed = false;
    [web_controller()
        executeUserJavaScript:java_script
            completionHandler:^(id local_result, NSError* local_error) {
              script_result = local_result;
              script_error = local_error;
              script_executed = true;
            }];

    EXPECT_TRUE(WaitForCondition(^{
      return script_executed;
    }));

    if (error) {
      *error = script_error;
    }
    return script_result;
  }
};

// Tests evaluating user script on an http page.
TEST_F(ScriptExecutionTest, UserScriptOnHttpPage) {
  LoadHtml(@"<html></html>", GURL(kTestURLString));
  NSError* error = nil;
  EXPECT_NSEQ(@0, ExecuteUserJavaScript(@"window.w = 0;", &error));
  EXPECT_FALSE(error);

  EXPECT_NSEQ(@0, ExecuteJavaScript(@"window.w"));
}

// Tests evaluating user script on app-specific page. Pages with app-specific
// URLs have elevated privileges and JavaScript execution should not be allowed
// for them.
TEST_F(ScriptExecutionTest, UserScriptOnAppSpecificPage) {
  LoadHtml(@"<html></html>", GURL(kTestAppSpecificURL));

  NSError* error = nil;
  EXPECT_FALSE(ExecuteUserJavaScript(@"window.w = 0;", &error));
  ASSERT_TRUE(error);
  EXPECT_NSEQ(kJSEvaluationErrorDomain, error.domain);
  EXPECT_EQ(JS_EVALUATION_ERROR_CODE_REJECTED, error.code);

  EXPECT_FALSE(ExecuteJavaScript(@"window.w"));
}

// Tests that user script is rejected when there is no main frame to execute it
// in.
TEST_F(ScriptExecutionTest, UserScriptRejectedWithoutMainFrame) {
  LoadHtml(@"<html></html>", GURL(kTestURLString));

  // Simulate the embedder having no main frame for the current page (e.g.
  // because the page navigated away before frame registration completed).
  [web_controller() webStateImpl]->RemoveAllWebFrames();

  NSError* error = nil;
  EXPECT_FALSE(ExecuteUserJavaScript(@"window.w = 0;", &error));
  ASSERT_TRUE(error);
  EXPECT_NSEQ(kJSEvaluationErrorDomain, error.domain);
  EXPECT_EQ(JS_EVALUATION_ERROR_CODE_REJECTED, error.code);

  EXPECT_FALSE(ExecuteJavaScript(@"window.w"));
}

// Fixture class to test WKWebView crashes.
class CRWWebControllerWebProcessTest : public WebTestWithWebController {
 protected:
  void SetUp() override {
    WebTestWithWebController::SetUp();
    web_view_ = BuildTerminatedWKWebView();
    CRWFakeWebViewContentView* webViewContentView =
        [[CRWFakeWebViewContentView alloc]
            initWithMockWebView:web_view_
                     scrollView:[web_view_ scrollView]];
    [web_controller() injectWebViewContentView:webViewContentView];

    // This test intentionally crashes the render process.
    StopObservingWebStatesForRenderProcessGone();
  }
  WKWebView* web_view_;
};

// Tests that WebStateDelegate::RenderProcessGone is called when WKWebView web
// process has crashed.
TEST_F(CRWWebControllerWebProcessTest, Crash) {
  ASSERT_TRUE([web_controller() isViewAlive]);
  ASSERT_FALSE([web_controller() isWebProcessCrashed]);
  ASSERT_FALSE(web_state()->IsCrashed());
  ASSERT_FALSE(web_state()->IsEvicted());

  FakeWebStateObserver observer(web_state());
  FakeWebStateObserver* observer_ptr = &observer;
  SimulateWKWebViewCrash(web_view_);
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      TestTimeouts::action_timeout(), ^bool() {
        return observer_ptr->render_process_gone_info();
      }));
  EXPECT_EQ(web_state(), observer.render_process_gone_info()->web_state);
  EXPECT_FALSE([web_controller() isViewAlive]);
  EXPECT_TRUE([web_controller() isWebProcessCrashed]);
  EXPECT_TRUE(web_state()->IsCrashed());
  EXPECT_TRUE(web_state()->IsEvicted());
}

// Tests that WebState is considered as evicted but not crashed when calling
// SetWebUsageEnabled(false).
TEST_F(CRWWebControllerWebProcessTest, Eviction) {
  ASSERT_TRUE([web_controller() isViewAlive]);
  ASSERT_FALSE([web_controller() isWebProcessCrashed]);
  ASSERT_FALSE(web_state()->IsCrashed());
  ASSERT_FALSE(web_state()->IsEvicted());

  web_state()->SetWebUsageEnabled(false);
  EXPECT_FALSE([web_controller() isViewAlive]);
  EXPECT_FALSE([web_controller() isWebProcessCrashed]);
  EXPECT_FALSE(web_state()->IsCrashed());
  EXPECT_TRUE(web_state()->IsEvicted());
}

// Fixture class to test WKWebView crashes.
class CRWWebControllerWebViewTest : public WebTestWithWebController {
 protected:
  void SetUp() override {
    WebTestWithWebController::SetUp();

    web_view_ = [[CRWFakeWKWebViewObserverCount alloc] init];
    CRWFakeWebViewContentView* webViewContentView =
        [[CRWFakeWebViewContentView alloc]
            initWithMockWebView:web_view_
                     scrollView:web_view_.scrollView];
    [web_controller() injectWebViewContentView:webViewContentView];
  }
  CRWFakeWKWebViewObserverCount* web_view_;
};

// Tests that the KVO for the WebView are removed when the WebState is
// destroyed. See crbug.com/1002786.
TEST_F(CRWWebControllerWebViewTest, CheckNoKVOWhenWebStateDestroyed) {
  // Load a first URL.
  NSURL* URL = [NSURL URLWithString:@"about:blank"];
  NSURLRequest* request = [NSURLRequest requestWithURL:URL];
  [web_view_ loadRequest:request];
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      TestTimeouts::action_timeout(), ^bool() {
        return !web_view_.loading;
      }));

  // Destroying the WebState should call stop at a point where all observers are
  // supposed to be removed.
  DestroyWebState();

  EXPECT_FALSE(web_view_.hadObserversWhenStopping);
}

}  // namespace web
