// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <WebKit/WebKit.h>

#import <memory>
#import <optional>
#import <string>

#import "base/functional/bind.h"
#import "base/run_loop.h"
#import "base/test/ios/wait_util.h"
#import "base/test/run_until.h"
#import "ios/web/grit/ios_web_resources.h"
#import "ios/web/navigation/navigation_context_impl.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/test/navigation_test_util.h"
#import "ios/web/public/test/web_test_with_web_state.h"
#import "ios/web/public/test/web_view_content_test_util.h"
#import "ios/web/public/test/web_view_interaction_test_util.h"
#import "ios/web/public/webui/web_ui_ios_controller.h"
#import "ios/web/public/webui/web_ui_ios_controller_factory.h"
#import "ios/web/public/webui/web_ui_ios_data_source.h"
#import "ios/web/test/fakes/crw_fake_wk_navigation_action.h"
#import "ios/web/test/grit/test_resources.h"
#import "ios/web/test/test_url_constants.h"
#import "ios/web/web_state/ui/crw_web_controller.h"
#import "ios/web/web_state/web_state_impl.h"
#import "net/base/apple/url_conversions.h"
#import "url/gurl.h"
#import "url/scheme_host_port.h"

using base::test::ios::kWaitForPageLoadTimeout;
using base::test::ios::WaitUntilConditionOrTimeout;
using web::test::TapWebViewElementWithId;
using web::test::WaitForWebViewContainingText;

// Fake `WKFrameInfo` whose main frame status and security origin can be set.
// Policy decisions access `securityOrigin` for non-nil source frames. It does
// not implement `webView`, so it must not be passed as both the source and
// target frame of a navigation action.
@interface WebUITestFakeWKFrameInfo : NSObject <NSCopying>
@property(nonatomic, assign, getter=isMainFrame) BOOL mainFrame;
@property(nonatomic, strong) WKSecurityOrigin* securityOrigin;
@end

@implementation WebUITestFakeWKFrameInfo

- (id)copyWithZone:(NSZone*)zone {
  WebUITestFakeWKFrameInfo* copy = [[[self class] allocWithZone:zone] init];
  copy.mainFrame = self.mainFrame;
  copy.securityOrigin = self.securityOrigin;
  return copy;
}

@end

namespace web {

namespace {

// Hostname for test WebUI page.
const char kTestWebUIURLHost[] = "testwebui";
const char kTestWebUIURLHost2[] = "testwebui2";

// The element id of the link to load a webUI page.
const char kWebUIPageLinkID[] = "link";
// Text present on the sample WebUI page.
const char kWebUIPageText[] = "WebUI page";

// Controller for test WebUI.
class TestUI : public WebUIIOSController {
 public:
  // Constructs controller from `web_ui` and `ui_handler` which will communicate
  // with test WebUI page.
  TestUI(WebUIIOS* web_ui, const std::string& host, int resource_id)
      : WebUIIOSController(web_ui, host) {
    web::WebUIIOSDataSource* source = web::WebUIIOSDataSource::Create(host);

    source->SetDefaultResource(resource_id);

    web::WebState* web_state = web_ui->GetWebState();
    web::WebUIIOSDataSource::Add(web_state->GetBrowserState(), source);
  }

  ~TestUI() override = default;
};

// Factory that creates TestUI controller.
class TestWebUIControllerFactory : public WebUIIOSControllerFactory {
 public:
  // Constructs a controller factory.
  TestWebUIControllerFactory() {}

  // Returns the number of controllers created by this factory.
  int created_controller_count() const { return created_controller_count_; }

  // WebUIIOSControllerFactory overrides.
  std::unique_ptr<WebUIIOSController> CreateWebUIIOSControllerForURL(
      WebUIIOS* web_ui,
      const GURL& url) const override {
    if (!url.SchemeIs(kTestWebUIScheme)) {
      return nullptr;
    }
    ++created_controller_count_;
    if (url.GetHost() == kTestWebUIURLHost) {
      return std::make_unique<TestUI>(web_ui, url.GetHost(),
                                      IDR_WEBUI_TEST_HTML);
    }
    DCHECK_EQ(url.GetHost(), kTestWebUIURLHost2);
    return std::make_unique<TestUI>(web_ui, url.GetHost(),
                                    IDR_WEBUI_TEST_HTML_2);
  }

  NSInteger GetErrorCodeForWebUIURL(const GURL& url) const override {
    if (url.SchemeIs(kTestWebUIScheme)) {
      return 0;
    }
    return NSURLErrorUnsupportedURL;
  }

 private:
  // Mutable because `CreateWebUIIOSControllerForURL` is const.
  mutable int created_controller_count_ = 0;
};
}  // namespace

// A test fixture for verifying WebUI.
class WebUITest : public WebTestWithWebState {
 protected:
  WebUITest() : WebTestWithWebState() {}

  void SetUp() override {
    WebTestWithWebState::SetUp();
    factory_ = std::make_unique<TestWebUIControllerFactory>();
    WebUIIOSControllerFactory::RegisterFactory(factory_.get());

    url::SchemeHostPort tuple(kTestWebUIScheme, kTestWebUIURLHost, 0);
    GURL url(tuple.Serialize());
    test::LoadUrl(web_state(), url);

    // LoadIfNecessary is needed because the view is not created (but needed)
    // when loading the page. TODO(crbug.com/41309809): Remove this call.
    web_state()->GetNavigationManager()->LoadIfNecessary();

    ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^{
      base::RunLoop().RunUntilIdle();
      return !web_state()->IsLoading();
    }));

    ASSERT_EQ(url.spec(), BaseUrl());
  }

  void TearDown() override {
    WebUIIOSControllerFactory::DeregisterFactory(factory_.get());
    WebTestWithWebState::TearDown();
  }

  TestWebUIControllerFactory* factory() { return factory_.get(); }

  // Asks the web view's navigation delegate to decide the policy for a
  // navigation to the second test WebUI host from the current WebUI page, and
  // waits for the decision, which is stored in `policy`. Returns false if no
  // decision was made before the run loop timed out.
  [[nodiscard]] bool DecidePolicyForWebUINavigation(
      WKFrameInfo* target_frame,
      WKFrameInfo* source_frame,
      WKNavigationActionPolicy* policy) {
    WKWebView* web_view =
        [WebStateImpl::FromWebState(web_state())->GetWebController()
            ensureWebViewCreated];
    url::SchemeHostPort tuple(kTestWebUIScheme, kTestWebUIURLHost2, 0);
    NSMutableURLRequest* request = [NSMutableURLRequest
        requestWithURL:net::NSURLWithGURL(GURL(tuple.Serialize()))];
    request.mainDocumentURL = web_view.URL;

    CRWFakeWKNavigationAction* action =
        [[CRWFakeWKNavigationAction alloc] init];
    action.request = request;
    action.targetFrame = target_frame;
    action.sourceFrame = source_frame;

    // Heap-allocated so a late decision cannot write to a destroyed frame.
    auto decided_policy =
        std::make_shared<std::optional<WKNavigationActionPolicy>>();
    [web_view.navigationDelegate webView:web_view
         decidePolicyForNavigationAction:action
                             preferences:[[WKWebpagePreferences alloc] init]
                         decisionHandler:^(WKNavigationActionPolicy result,
                                           WKWebpagePreferences* preferences) {
                           *decided_policy = result;
                         }];
    if (!base::test::RunUntil([&]() { return decided_policy->has_value(); })) {
      return false;
    }
    *policy = decided_policy->value();
    return true;
  }

 private:
  std::unique_ptr<TestWebUIControllerFactory> factory_;
};

// Tests that a web UI page is loaded and that the WebState correctly reports
// `WebStateImpl::HasWebUI`.
TEST_F(WebUITest, LoadWebUIPage) {
  ASSERT_TRUE(WebStateImpl::FromWebState(web_state())->HasWebUI());

  EXPECT_TRUE(WaitForWebViewContainingText(web_state(), kWebUIPageText));
}

// Tests that a web UI page is correctly loaded when navigated to from another
// webUI page.
TEST_F(WebUITest, LoadWebUIPageLoadViaLinkClick) {
  ASSERT_TRUE(TapWebViewElementWithId(web_state(), kWebUIPageLinkID));

  url::SchemeHostPort tuple(kTestWebUIScheme, kTestWebUIURLHost2, 0);
  GURL url(tuple.Serialize());

  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^{
    base::RunLoop().RunUntilIdle();
    return !web_state()->IsLoading() && url.spec() == BaseUrl();
  }));

  ASSERT_TRUE(WebStateImpl::FromWebState(web_state())->HasWebUI());
}

// Tests that WebUI is cleared if a subsequent navigation fails to commit.
TEST_F(WebUITest, WebUIClearedOnFailedNavigation) {
  WebStateImpl* web_state_impl = WebStateImpl::FromWebState(web_state());
  ASSERT_TRUE(web_state_impl->HasWebUI());

  // Simulate a navigation that cancels or fails before committing.
  std::unique_ptr<NavigationContextImpl> context =
      NavigationContextImpl::CreateNavigationContext(
          web_state(), GURL("testwebui://testwebui2"),
          /*has_user_gesture=*/true, ui::PAGE_TRANSITION_TYPED,
          /*is_renderer_initiated=*/false);
  context->SetHasCommitted(false);
  web_state_impl->OnNavigationFinished(context.get());

  // WebUI must be cleared.
  EXPECT_FALSE(web_state_impl->HasWebUI());
}

TEST_F(WebUITest, WebUIClearedOnNavigatingToNonWebUIPage) {
  WebStateImpl* web_state_impl = WebStateImpl::FromWebState(web_state());
  ASSERT_TRUE(web_state_impl->HasWebUI());

  // Navigation successfully to a regular, non-WebUI webpage.
  std::unique_ptr<NavigationContextImpl> context =
      NavigationContextImpl::CreateNavigationContext(
          web_state(), GURL("https://www.google.com"),
          /*has_user_gesture=*/true, ui::PAGE_TRANSITION_LINK,
          /*is_renderer_initiated=*/false);
  context->SetHasCommitted(true);
  web_state_impl->OnNavigationFinished(context.get());

  // WebUI must be cleared.
  EXPECT_FALSE(web_state_impl->HasWebUI());
}

// Tests that allowing a WebUI navigation in a subframe of a WebUI page does not
// replace the WebUI controller bound to the main frame.
TEST_F(WebUITest, SubframeWebUINavigationDoesNotReplaceWebUI) {
  ASSERT_EQ(1, factory()->created_controller_count());

  WebUITestFakeWKFrameInfo* subframe = [[WebUITestFakeWKFrameInfo alloc] init];
  subframe.mainFrame = NO;
  WKNavigationActionPolicy policy = WKNavigationActionPolicyCancel;
  ASSERT_TRUE(DecidePolicyForWebUINavigation(
      /*target_frame=*/(WKFrameInfo*)subframe, /*source_frame=*/nil, &policy));

  // The navigation itself is allowed, but must not create a new controller.
  EXPECT_EQ(WKNavigationActionPolicyAllow, policy);

  EXPECT_EQ(1, factory()->created_controller_count());
  EXPECT_TRUE(WebStateImpl::FromWebState(web_state())->HasWebUI());
}

// Tests that allowing a new-window WebUI navigation from a WebUI page, for
// which WebKit provides no target frame, does not replace the WebUI controller
// bound to the opener's main frame.
TEST_F(WebUITest, NewWindowWebUINavigationDoesNotReplaceWebUI) {
  ASSERT_EQ(1, factory()->created_controller_count());

  WebUITestFakeWKFrameInfo* main_frame =
      [[WebUITestFakeWKFrameInfo alloc] init];
  main_frame.mainFrame = YES;
  WKNavigationActionPolicy policy = WKNavigationActionPolicyCancel;
  ASSERT_TRUE(DecidePolicyForWebUINavigation(
      /*target_frame=*/nil, /*source_frame=*/(WKFrameInfo*)main_frame,
      &policy));

  // The navigation itself is allowed, but must not create a new controller.
  EXPECT_EQ(WKNavigationActionPolicyAllow, policy);

  EXPECT_EQ(1, factory()->created_controller_count());
  EXPECT_TRUE(WebStateImpl::FromWebState(web_state())->HasWebUI());
}

}  // namespace web
