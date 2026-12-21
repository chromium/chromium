// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/web_state/web_state_impl.h"

#import <stddef.h>

#import <memory>
#import <optional>
#import <utility>

#import "base/apple/foundation_util.h"
#import "base/base64.h"
#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/functional/callback_helpers.h"
#import "base/logging.h"
#import "base/scoped_observation.h"
#import "base/strings/sys_string_conversions.h"
#import "base/strings/utf_string_conversions.h"
#import "base/task/sequenced_task_runner.h"
#import "base/test/gmock_callback_support.h"
#import "base/test/ios/wait_util.h"
#import "base/test/scoped_feature_list.h"
#import "base/trace_event/named_trigger.h"
#import "components/sessions/core/session_id.h"
#import "ios/web/common/features.h"
#import "ios/web/common/uikit_ui_util.h"
#import "ios/web/js_messaging/web_frames_manager_impl.h"
#import "ios/web/navigation/crw_error_page_helper.h"
#import "ios/web/navigation/navigation_context_impl.h"
#import "ios/web/navigation/navigation_item_impl.h"
#import "ios/web/navigation/navigation_manager_impl.h"
#import "ios/web/navigation/wk_navigation_util.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/navigation/navigation_util.h"
#import "ios/web/public/navigation/referrer.h"
#import "ios/web/public/navigation/web_state_policy_decider.h"
#import "ios/web/public/session/proto/proto_util.h"
#import "ios/web/public/session/proto/storage.pb.h"
#import "ios/web/public/sustained_page_mode.h"
#import "ios/web/public/test/fakes/async_web_state_policy_decider.h"
#import "ios/web/public/test/fakes/fake_java_script_dialog_presenter.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_state_delegate.h"
#import "ios/web/public/test/fakes/fake_web_state_observer.h"
#import "ios/web/public/test/web_view_content_test_util.h"
#import "ios/web/public/ui/context_menu_params.h"
#import "ios/web/public/ui/java_script_dialog_presenter.h"
#import "ios/web/public/web_client.h"
#import "ios/web/public/web_state_delegate.h"
#import "ios/web/public/web_state_observer.h"
#import "ios/web/public/webui/web_ui_ios.h"
#import "ios/web/public/webui/web_ui_ios_controller.h"
#import "ios/web/public/webui/web_ui_ios_controller_factory.h"
#import "ios/web/test/test_url_constants.h"
#import "ios/web/test/web_test_with_web_state_impl.h"
#import "ios/web/web_state/ui/crw_web_controller.h"
#import "ios/web/web_state/web_state_policy_decider_test_util.h"
#import "net/base/apple/url_conversions.h"
#import "net/http/http_response_headers.h"
#import "net/http/http_util.h"
#import "net/test/embedded_test_server/default_handlers.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "ui/base/mojom/window_open_disposition.mojom-shared.h"
#import "ui/base/page_transition_types.h"
#import "url/gurl.h"
#import "url/origin.h"

using base::test::RunOnceCallback;
using base::test::ios::kWaitForPageLoadTimeout;
using base::test::ios::WaitUntilConditionOrTimeout;
using testing::_;
using testing::Assign;
using testing::AtMost;
using testing::DoAll;
using testing::Return;

namespace web {
namespace {

// Test decider to check that the WebStatePolicyDecider methods are called as
// expected.
class MockWebStatePolicyDecider : public WebStatePolicyDecider {
 public:
  explicit MockWebStatePolicyDecider(WebState* web_state)
      : WebStatePolicyDecider(web_state) {}
  ~MockWebStatePolicyDecider() override {}

  MOCK_METHOD3(ShouldAllowRequest,
               void(NSURLRequest* request,
                    WebStatePolicyDecider::RequestInfo request_info,
                    WebStatePolicyDecider::PolicyDecisionCallback callback));
  MOCK_METHOD3(ShouldAllowResponse,
               void(NSURLResponse* response,
                    WebStatePolicyDecider::ResponseInfo response_info,
                    WebStatePolicyDecider::PolicyDecisionCallback callback));
  MOCK_METHOD0(WebStateDestroyed, void());
};

// Stops mocking on `mock_controller`.
void StopMockingWebController(OCMockObject* mock_controller) {
  [mock_controller stopMocking];
}

// Destroys the `WebState` owned by `web_state`.
void DestroyWebState(std::unique_ptr<WebStateImpl>* web_state) {
  web_state->reset();
}

// Observer that runs `closure` the first time the under page background color
// changes, which `-[CRWWebController removeWebView]` reports once the web view
// is gone.
class WebViewRemovalObserver : public WebStateObserver {
 public:
  WebViewRemovalObserver(WebState* web_state, base::OnceClosure closure)
      : closure_(std::move(closure)) {
    observation_.Observe(web_state);
  }

  // WebStateObserver:
  void UnderPageBackgroundColorChanged(WebState* web_state) override {
    if (closure_) {
      std::move(closure_).Run();
    }
  }

  void WebStateDestroyed(WebState* web_state) override { observation_.Reset(); }

 private:
  base::OnceClosure closure_;
  base::ScopedObservation<WebState, WebStateObserver> observation_{this};
};

}  // namespace

// Test fixture for web::WebStateImpl class.
class WebStateImplTest : public WebTestWithWebStateImpl {
 public:
  using PassKey = base::PassKey<WebStateImplTest>;
  WebStateImplTest() : WebTestWithWebStateImpl(PassKey{}) {
    IgnoreOverRealizationCheck();
  }

 protected:
  // Creates a `WebStateImpl` with `delegate` and loads a simple HTML page.
  // Returns nullptr if the page fails to load.
  std::unique_ptr<WebStateImpl> CreateWebStateForPdfDialogTest(
      FakeWebStateDelegate* delegate) {
    std::unique_ptr<WebStateImpl> web_state =
        CreateWebStateImpl(WebState::CreateParams(GetBrowserState()));
    web_state->SetDelegate(delegate);
    NSString* html_content =
        @"<html><body><div style='background-color:#FF0000; width:50%; "
         "height:100%;'></div>Hello world</body></html>";
    [web_state->GetWebController() loadHTML:html_content
                                     forURL:GURL("http://example.org")];
    if (!test::WaitForWebViewContainingText(web_state.get(), "Hello world")) {
      return nullptr;
    }

    return web_state;
  }

  // Calls `CreatePdf()` with `params` on `web_state` and waits for completion.
  // Returns whether non-nil PDF data was produced, or `std::nullopt` on
  // timeout. Assumes `web_state` is non-null.
  std::optional<bool> CreatePdfProducesData(
      WebStateImpl* web_state,
      const WebState::CreatePdfParams& params) {
    __block NSData* callback_data = nil;
    __block bool callback_called = false;
    web_state->CreatePdf(params, base::BindOnce(^(NSData* pdf_document_data) {
                           callback_data = [pdf_document_data copy];
                           callback_called = true;
                         }));
    if (!WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^bool {
          return callback_called;
        })) {
      return std::nullopt;
    }

    return callback_data != nil;
  }

  // Creates a `WebStateImpl` whose web view finished loading the "/echo" page
  // of `test_server_`, starting the server if needed. Returns nullptr if the
  // page fails to load.
  std::unique_ptr<WebStateImpl> CreateWebStateWithLoadedEchoPage() {
    if (!test_server_.Started()) {
      net::test_server::RegisterDefaultHandlers(&test_server_);
      if (!test_server_.Start()) {
        return nullptr;
      }
    }

    std::unique_ptr<WebStateImpl> web_state =
        CreateWebStateImpl(WebState::CreateParams(GetBrowserState()));
    web_state->GetView();
    NavigationManager::WebLoadParams load_params(test_server_.GetURL("/echo"));
    web_state->GetNavigationManager()->LoadURLWithParams(load_params);
    if (!test::WaitForWebViewContainingText(web_state.get(), "Echo")) {
      return nullptr;
    }

    WebStateImpl* web_state_ptr = web_state.get();
    const bool finished_loading =
        WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^bool {
          NavigationManager* navigation_manager =
              web_state_ptr->GetNavigationManager();
          return !web_state_ptr->IsLoading() &&
                 navigation_manager->GetItemCount() == 1 &&
                 navigation_manager->GetPendingItem() == nullptr;
        });
    if (!finished_loading) {
      return nullptr;
    }

    return web_state;
  }

  // Waits until `web_state` is done loading and restoring its session and has
  // no pending navigation. Returns false on timeout. Assumes `web_state` is
  // non-null.
  [[nodiscard]] bool WaitUntilLoadedAndRestored(WebStateImpl* web_state) {
    return WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^bool {
      NavigationManagerImpl& navigation_manager =
          web_state->GetNavigationManagerImpl();
      return !web_state->IsLoading() &&
             !navigation_manager.IsRestoreSessionInProgress() &&
             navigation_manager.GetPendingItem() == nullptr;
    });
  }

  // Serves the page loaded by `CreateWebStateWithLoadedEchoPage()`.
  net::EmbeddedTestServer test_server_;
};

// Tests WebState::GetWeakPtr.
TEST_F(WebStateImplTest, GetWeakPtr) {
  // Create a WebState as a unique pointer to allow destruction.
  std::unique_ptr<WebStateImpl> web_state =
      CreateWebStateImpl(WebState::CreateParams(GetBrowserState()));

  // Verify that `weak_ptr` points to `web_state`.
  base::WeakPtr<WebState> weak_ptr = web_state->GetWeakPtr();
  EXPECT_EQ(weak_ptr.get(), web_state.get());

  // Verify that `weak_ptr` is null after `web_state` destruction.
  web_state.reset();
  EXPECT_EQ(weak_ptr.get(), nullptr);
}

TEST_F(WebStateImplTest, WebUsageEnabled) {
  // Default is false.
  std::unique_ptr<WebStateImpl> web_state =
      CreateWebStateImpl(WebState::CreateParams(GetBrowserState()));
  ASSERT_TRUE(web_state->IsWebUsageEnabled());

  web_state->SetWebUsageEnabled(false);
  EXPECT_FALSE(web_state->IsWebUsageEnabled());
  EXPECT_FALSE(web_state->GetWebController().webUsageEnabled);

  web_state->SetWebUsageEnabled(true);
  EXPECT_TRUE(web_state->IsWebUsageEnabled());
  EXPECT_TRUE(web_state->GetWebController().webUsageEnabled);
}

// Tests forwarding to WebStateObserver callbacks.
TEST_F(WebStateImplTest, ObserverTest) {
  // Create a WebState as a unique pointer to allow destruction.
  std::unique_ptr<WebStateImpl> web_state =
      CreateWebStateImpl(WebState::CreateParams(GetBrowserState()));

  auto observer = std::make_unique<FakeWebStateObserver>(web_state.get());
  EXPECT_EQ(web_state.get(), observer->web_state());

  // Test that WasShown() is called.
  ASSERT_FALSE(web_state->IsVisible());
  ASSERT_FALSE(observer->was_shown_info());
  web_state->WasShown();
  ASSERT_TRUE(observer->was_shown_info());
  EXPECT_EQ(web_state.get(), observer->was_shown_info()->web_state);
  EXPECT_TRUE(web_state->IsVisible());

  // Test that WasShown() callback is not called for the second time.
  observer = std::make_unique<FakeWebStateObserver>(web_state.get());
  web_state->WasShown();
  EXPECT_FALSE(observer->was_shown_info());

  // Test that WasHidden() is called.
  ASSERT_TRUE(web_state->IsVisible());
  ASSERT_FALSE(observer->was_hidden_info());
  web_state->WasHidden();
  ASSERT_TRUE(observer->was_hidden_info());
  EXPECT_EQ(web_state.get(), observer->was_hidden_info()->web_state);
  EXPECT_FALSE(web_state->IsVisible());

  // Test that WasHidden() callback is not called for the second time.
  observer = std::make_unique<FakeWebStateObserver>(web_state.get());
  web_state->WasHidden();
  EXPECT_FALSE(observer->was_hidden_info());

  // Test that LoadProgressChanged() is called.
  ASSERT_FALSE(observer->change_loading_progress_info());
  const double kTestLoadProgress = 0.75;
  web_state->SendChangeLoadProgress(kTestLoadProgress);
  ASSERT_TRUE(observer->change_loading_progress_info());
  EXPECT_EQ(web_state.get(),
            observer->change_loading_progress_info()->web_state);
  EXPECT_EQ(kTestLoadProgress,
            observer->change_loading_progress_info()->progress);

  // Test that TitleWasSet() is called.
  ASSERT_FALSE(observer->title_was_set_info());
  web_state->OnTitleChanged();
  ASSERT_TRUE(observer->title_was_set_info());
  EXPECT_EQ(web_state.get(), observer->title_was_set_info()->web_state);

  // Test that DidChangeVisibleSecurityState() is called.
  ASSERT_FALSE(observer->did_change_visible_security_state_info());
  web_state->DidChangeVisibleSecurityState();
  ASSERT_TRUE(observer->did_change_visible_security_state_info());
  EXPECT_EQ(web_state.get(),
            observer->did_change_visible_security_state_info()->web_state);

  // Test that FaviconUrlUpdated() is called.
  ASSERT_FALSE(observer->update_favicon_url_candidates_info());
  web::FaviconURL favicon_url(GURL("https://chromium.test/"),
                              web::FaviconURL::IconType::kTouchIcon,
                              {gfx::Size(5, 6)});
  web_state->OnFaviconUrlUpdated({favicon_url});
  ASSERT_TRUE(observer->update_favicon_url_candidates_info());
  EXPECT_EQ(web_state.get(),
            observer->update_favicon_url_candidates_info()->web_state);
  ASSERT_EQ(1U,
            observer->update_favicon_url_candidates_info()->candidates.size());
  const web::FaviconURL& actual_favicon_url =
      observer->update_favicon_url_candidates_info()->candidates[0];
  EXPECT_EQ(favicon_url.icon_url, actual_favicon_url.icon_url);
  EXPECT_EQ(favicon_url.icon_type, actual_favicon_url.icon_type);
  ASSERT_EQ(favicon_url.icon_sizes.size(),
            actual_favicon_url.icon_sizes.size());
  EXPECT_EQ(favicon_url.icon_sizes[0].width(),
            actual_favicon_url.icon_sizes[0].width());
  EXPECT_EQ(favicon_url.icon_sizes[0].height(),
            actual_favicon_url.icon_sizes[0].height());

  // Test that UnderPageBackgroundColorChanged() is called.
  ASSERT_FALSE(observer->under_page_background_color_changed_info());
  web_state->OnUnderPageBackgroundColorChanged();
  ASSERT_TRUE(observer->under_page_background_color_changed_info());
  EXPECT_EQ(web_state.get(),
            observer->under_page_background_color_changed_info()->web_state);

  // Test that RenderProcessGone() is called.
  StopObservingWebStatesForRenderProcessGone();
  ASSERT_FALSE(observer->render_process_gone_info());
  web_state->OnRenderProcessGone();
  ASSERT_TRUE(observer->render_process_gone_info());
  EXPECT_EQ(web_state.get(), observer->render_process_gone_info()->web_state);

  // Test that DidFinishNavigation() is called.
  ASSERT_FALSE(observer->did_finish_navigation_info());
  const GURL url("http://test");
  std::unique_ptr<NavigationContextImpl> context =
      NavigationContextImpl::CreateNavigationContext(
          web_state.get(), url, /*has_user_gesture=*/true,
          ui::PageTransition::PAGE_TRANSITION_AUTO_BOOKMARK,
          /*is_renderer_initiated=*/true);
  web_state->OnNavigationFinished(context.get());
  ASSERT_TRUE(observer->did_finish_navigation_info());
  EXPECT_EQ(web_state.get(), observer->did_finish_navigation_info()->web_state);
  NavigationContext* actual_context =
      observer->did_finish_navigation_info()->context.get();
  EXPECT_EQ(context->GetUrl(), actual_context->GetUrl());
  EXPECT_TRUE(PageTransitionTypeIncludingQualifiersIs(
      context->GetPageTransition(), actual_context->GetPageTransition()));
  EXPECT_FALSE(actual_context->IsSameDocument());
  EXPECT_FALSE(actual_context->IsPost());
  EXPECT_FALSE(actual_context->GetError());
  EXPECT_FALSE(actual_context->GetResponseHeaders());

  // Test that DidStartNavigation() is called.
  ASSERT_FALSE(observer->did_start_navigation_info());
  web_state->OnNavigationStarted(context.get());
  ASSERT_TRUE(observer->did_start_navigation_info());
  EXPECT_EQ(web_state.get(), observer->did_start_navigation_info()->web_state);
  actual_context = observer->did_start_navigation_info()->context.get();
  EXPECT_EQ(context->GetUrl(), actual_context->GetUrl());
  EXPECT_TRUE(PageTransitionTypeIncludingQualifiersIs(
      context->GetPageTransition(), actual_context->GetPageTransition()));
  EXPECT_FALSE(actual_context->IsSameDocument());
  EXPECT_FALSE(actual_context->IsPost());
  EXPECT_FALSE(actual_context->GetError());
  EXPECT_FALSE(actual_context->GetResponseHeaders());

  // Test that OnPageLoaded() is called with success when there is no error.
  ASSERT_FALSE(observer->load_page_info());
  web_state->OnPageLoaded(url, false);
  ASSERT_TRUE(observer->load_page_info());
  EXPECT_EQ(web_state.get(), observer->load_page_info()->web_state);
  EXPECT_FALSE(observer->load_page_info()->success);
  web_state->OnPageLoaded(url, true);
  ASSERT_TRUE(observer->load_page_info());
  EXPECT_EQ(web_state.get(), observer->load_page_info()->web_state);
  EXPECT_TRUE(observer->load_page_info()->success);

  // Test that OnTitleChanged() is called.
  observer = std::make_unique<FakeWebStateObserver>(web_state.get());
  ASSERT_FALSE(observer->title_was_set_info());
  web_state->OnTitleChanged();
  ASSERT_TRUE(observer->title_was_set_info());
  EXPECT_EQ(web_state.get(), observer->title_was_set_info()->web_state);

  // Test that WebStateDestroyed() is called.
  EXPECT_FALSE(observer->web_state_destroyed_info());
  web_state.reset();
  EXPECT_TRUE(observer->web_state_destroyed_info());

  EXPECT_EQ(nullptr, observer->web_state());
}

// Tests that WebStateDelegate methods appropriately called.
TEST_F(WebStateImplTest, DelegateTest) {
  std::unique_ptr<WebStateImpl> web_state =
      CreateWebStateImpl(WebState::CreateParams(GetBrowserState()));

  FakeWebStateDelegate delegate;
  web_state->SetDelegate(&delegate);

  // Test that CreateNewWebState() is called.
  GURL child_url("https://child.test/");
  GURL opener_url("https://opener.test/");
  EXPECT_FALSE(delegate.last_create_new_web_state_request());
  web_state->CreateNewWebState(child_url, opener_url, true);
  FakeCreateNewWebStateRequest* create_new_web_state_request =
      delegate.last_create_new_web_state_request();
  ASSERT_TRUE(create_new_web_state_request);
  EXPECT_EQ(web_state.get(), create_new_web_state_request->web_state);
  EXPECT_EQ(child_url, create_new_web_state_request->url);
  EXPECT_EQ(opener_url, create_new_web_state_request->opener_url);
  EXPECT_TRUE(create_new_web_state_request->initiated_by_user);

  // Test that CloseWebState() is called.
  EXPECT_FALSE(delegate.last_close_web_state_request());
  web_state->CloseWebState();
  ASSERT_TRUE(delegate.last_close_web_state_request());
  EXPECT_EQ(web_state.get(),
            delegate.last_close_web_state_request()->web_state);

  // Test that OpenURLFromWebState() is called without a virtual URL.
  WebState::OpenURLParams params(GURL("https://chromium.test/"), Referrer(),
                                 ui::mojom::WindowOpenDisposition::kCurrentTab,
                                 ui::PAGE_TRANSITION_LINK, true);
  EXPECT_FALSE(delegate.last_open_url_request());
  web_state->OpenURL(params);
  FakeOpenURLRequest* open_url_request = delegate.last_open_url_request();
  ASSERT_TRUE(open_url_request);
  EXPECT_EQ(web_state.get(), open_url_request->web_state);
  WebState::OpenURLParams actual_params = open_url_request->params;
  EXPECT_EQ(params.url, actual_params.url);
  EXPECT_EQ(GURL(), params.virtual_url);
  EXPECT_EQ(GURL(), actual_params.virtual_url);
  EXPECT_EQ(params.referrer.url, actual_params.referrer.url);
  EXPECT_EQ(params.referrer.policy, actual_params.referrer.policy);
  EXPECT_EQ(params.disposition, actual_params.disposition);
  EXPECT_TRUE(
      PageTransitionCoreTypeIs(params.transition, actual_params.transition));
  EXPECT_EQ(params.is_renderer_initiated, actual_params.is_renderer_initiated);

  // Test that OpenURLFromWebState() is called with a virtual URL.
  params = WebState::OpenURLParams(
      GURL("https://chromium.test/"), GURL("https://virtual.chromium.test/"),
      Referrer(), ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui::PAGE_TRANSITION_LINK, true);
  web_state->OpenURL(params);
  open_url_request = delegate.last_open_url_request();
  ASSERT_TRUE(open_url_request);
  EXPECT_EQ(web_state.get(), open_url_request->web_state);
  actual_params = open_url_request->params;
  EXPECT_EQ(params.url, actual_params.url);
  EXPECT_EQ(params.virtual_url, actual_params.virtual_url);
  EXPECT_EQ(params.referrer.url, actual_params.referrer.url);
  EXPECT_EQ(params.referrer.policy, actual_params.referrer.policy);
  EXPECT_EQ(params.disposition, actual_params.disposition);
  EXPECT_TRUE(
      PageTransitionCoreTypeIs(params.transition, actual_params.transition));
  EXPECT_EQ(params.is_renderer_initiated, actual_params.is_renderer_initiated);

  // Test that ShowRepostFormWarningDialog() is called.
  EXPECT_FALSE(delegate.last_repost_form_request());
  base::OnceCallback<void(bool)> repost_callback;
  web_state->ShowRepostFormWarningDialog(web::FormWarningType::kRepost,
                                         std::move(repost_callback));
  ASSERT_TRUE(delegate.last_repost_form_request());
  EXPECT_EQ(delegate.last_repost_form_request()->web_state, web_state.get());

  // TODO(crbug.com/40941405): Check web::FormWarningType::kInsecureForm as
  // well.

  // Test that GetJavaScriptDialogPresenter() is called.
  FakeJavaScriptDialogPresenter* presenter =
      delegate.GetFakeJavaScriptDialogPresenter();
  EXPECT_FALSE(delegate.get_java_script_dialog_presenter_called());
  EXPECT_TRUE(presenter->requested_alert_dialogs().empty());
  EXPECT_FALSE(presenter->cancel_dialogs_called());

  __block bool callback_called = false;
  web_state->RunJavaScriptAlertDialog(url::Origin(), @"", base::BindOnce(^() {
                                        callback_called = true;
                                      }));

  EXPECT_TRUE(delegate.get_java_script_dialog_presenter_called());
  EXPECT_EQ(1U, presenter->requested_alert_dialogs().size());
  EXPECT_TRUE(callback_called);

  EXPECT_FALSE(presenter->cancel_dialogs_called());
  web_state->CancelDialogs();
  EXPECT_TRUE(presenter->cancel_dialogs_called());

  // Test that OnAuthRequired() for HTTP authentication method is called.
  EXPECT_FALSE(delegate.last_authentication_request());
  NSURLProtectionSpace* protection_space = [[NSURLProtectionSpace alloc] init];
  NSURLCredential* credential = [[NSURLCredential alloc] init];
  WebStateDelegate::HTTPAuthCallback http_callback = base::DoNothing();
  web_state->OnAuthRequired(protection_space, credential,
                            std::move(http_callback));
  ASSERT_TRUE(delegate.last_authentication_request());
  EXPECT_EQ(delegate.last_authentication_request()->web_state, web_state.get());
  EXPECT_EQ(delegate.last_authentication_request()->protection_space,
            protection_space);
  EXPECT_EQ(delegate.last_authentication_request()->credential, credential);
  ASSERT_TRUE(delegate.last_authentication_request()->http_auth_callback);
  ASSERT_FALSE(
      delegate.last_authentication_request()->client_cert_auth_callback);

  delegate.ClearLastAuthenticationRequest();

  // Test that OnAuthRequired() for Client Cert authentication method is called.
  EXPECT_FALSE(delegate.last_authentication_request());
  WebStateDelegate::ClientCertAuthCallback client_cert_callback =
      base::DoNothing();
  web_state->OnAuthRequired(protection_space, std::move(client_cert_callback));
  ASSERT_TRUE(delegate.last_authentication_request());
  EXPECT_EQ(delegate.last_authentication_request()->web_state, web_state.get());
  EXPECT_EQ(delegate.last_authentication_request()->protection_space,
            protection_space);
  EXPECT_EQ(delegate.last_authentication_request()->credential, nullptr);
  ASSERT_TRUE(
      delegate.last_authentication_request()->client_cert_auth_callback);
  ASSERT_FALSE(delegate.last_authentication_request()->http_auth_callback);

  delegate.ClearLastAuthenticationRequest();

  if (@available(iOS 18.1, *)) {
    // Test that OnProxyAuthChallenge() for Proxy authentication is called.
    EXPECT_FALSE(delegate.last_proxy_authentication_request());
    NSURLResponse* failure_response = [[NSURLResponse alloc] init];
    WebStateDelegate::ProxyAuthCallback proxy_callback = base::DoNothing();
    web_state->OnProxyAuthChallenge(protection_space, credential,
                                    failure_response,
                                    std::move(proxy_callback));
    ASSERT_TRUE(delegate.last_proxy_authentication_request());
    EXPECT_EQ(delegate.last_proxy_authentication_request()->web_state,
              web_state.get());
    EXPECT_EQ(delegate.last_proxy_authentication_request()->protection_space,
              protection_space);
    EXPECT_EQ(delegate.last_proxy_authentication_request()->proposed_credential,
              credential);
    EXPECT_EQ(delegate.last_proxy_authentication_request()->failure_response,
              failure_response);
    ASSERT_TRUE(
        delegate.last_proxy_authentication_request()->proxy_auth_callback);

    delegate.ClearLastProxyAuthenticationRequest();
  }
}

// A Google Mock matcher which matches WebStatePolicyDecider::RequestInfo.
// This is needed because WebStatePolicyDecider::RequestInfo doesn't support
// operator==.
MATCHER_P(RequestInfoMatch, expected_request_info, /* argument_name = */ "") {
  return ::web::RequestInfoMatch(expected_request_info, arg);
}

// A Google Mock matcher which matches WebStatePolicyDecider::ResponseInfo.
// This is needed because WebStatePolicyDecider::ResponseInfo doesn't support
// operator==.
MATCHER_P(ResponseInfoMatch, expected_response_info, /* argument_name = */ "") {
  return ::web::ResponseInfoMatch(expected_response_info, arg);
}

// Verifies that policy deciders are correctly called by the web state.
TEST_F(WebStateImplTest, PolicyDeciderTest) {
  // Create a WebState as a unique pointer to allow destruction.
  std::unique_ptr<WebStateImpl> web_state =
      CreateWebStateImpl(WebState::CreateParams(GetBrowserState()));

  MockWebStatePolicyDecider decider(web_state.get());
  MockWebStatePolicyDecider decider2(web_state.get());
  EXPECT_EQ(web_state.get(), decider.web_state());

  NSURL* url = [NSURL URLWithString:@"http://example.com"];
  NSURLRequest* request = [NSURLRequest requestWithURL:url];
  NSURLResponse* response = [[NSURLResponse alloc] initWithURL:url
                                                      MIMEType:@"text/html"
                                         expectedContentLength:0
                                              textEncodingName:nil];

  // Test that ShouldAllowRequest() is called for the same parameters.
  const WebStatePolicyDecider::RequestInfo request_info_main_frame(
      ui::PageTransition::PAGE_TRANSITION_LINK,
      /*target_main_frame=*/true,
      /*target_frame_is_cross_origin=*/false,
      /*target_window_is_cross_origin=*/false,
      /*is_user_initiated=*/false, /*user_tapped_recently=*/false,
      /*source_frame_origin=*/std::nullopt);
  EXPECT_CALL(
      decider,
      ShouldAllowRequest(request, RequestInfoMatch(request_info_main_frame), _))
      .Times(1)
      .WillOnce(
          RunOnceCallback<2>(WebStatePolicyDecider::PolicyDecision::Allow()));
  EXPECT_CALL(
      decider2,
      ShouldAllowRequest(request, RequestInfoMatch(request_info_main_frame), _))
      .Times(1)
      .WillOnce(
          RunOnceCallback<2>(WebStatePolicyDecider::PolicyDecision::Allow()));

  WebStatePolicyDecider::PolicyDecision policy_decision =
      WebStatePolicyDecider::PolicyDecision::Cancel();
  auto callback = base::BindRepeating(
      [](WebStatePolicyDecider::PolicyDecision* policy_decision,
         WebStatePolicyDecider::PolicyDecision result) {
        *policy_decision = result;
      },
      base::Unretained(&policy_decision));
  web_state->ShouldAllowRequest(request, request_info_main_frame, callback);
  EXPECT_TRUE(policy_decision.ShouldAllowNavigation());
  EXPECT_FALSE(policy_decision.ShouldCancelNavigation());

  const WebStatePolicyDecider::RequestInfo request_info_iframe(
      ui::PageTransition::PAGE_TRANSITION_LINK,
      /*target_main_frame=*/false,
      /*target_frame_is_cross_origin=*/false,
      /*target_window_is_cross_origin=*/false,
      /*is_user_initiated=*/false, /*user_tapped_recently=*/false,
      /*source_frame_origin=*/std::nullopt);
  EXPECT_CALL(decider, ShouldAllowRequest(
                           request, RequestInfoMatch(request_info_iframe), _))
      .Times(1)
      .WillOnce(
          RunOnceCallback<2>(WebStatePolicyDecider::PolicyDecision::Allow()));
  EXPECT_CALL(decider2, ShouldAllowRequest(
                            request, RequestInfoMatch(request_info_iframe), _))
      .Times(1)
      .WillOnce(
          RunOnceCallback<2>(WebStatePolicyDecider::PolicyDecision::Allow()));

  web_state->ShouldAllowRequest(request, request_info_iframe, callback);
  EXPECT_TRUE(policy_decision.ShouldAllowNavigation());
  EXPECT_FALSE(policy_decision.ShouldCancelNavigation());

  // Test that ShouldAllowRequest() is stopping on negative answer. Only one
  // of the deciders should be called.
  {
    bool decider_called = false;
    bool decider2_called = false;
    EXPECT_CALL(decider,
                ShouldAllowRequest(
                    request, RequestInfoMatch(request_info_main_frame), _))
        .Times(AtMost(1))
        .WillOnce(DoAll(Assign(&decider_called, true),
                        RunOnceCallback<2>(
                            WebStatePolicyDecider::PolicyDecision::Cancel())));
    EXPECT_CALL(decider2,
                ShouldAllowRequest(
                    request, RequestInfoMatch(request_info_main_frame), _))
        .Times(AtMost(1))
        .WillOnce(DoAll(Assign(&decider2_called, true),
                        RunOnceCallback<2>(
                            WebStatePolicyDecider::PolicyDecision::Cancel())));

    web_state->ShouldAllowRequest(request, request_info_main_frame, callback);
    EXPECT_FALSE(policy_decision.ShouldAllowNavigation());
    EXPECT_TRUE(policy_decision.ShouldCancelNavigation());
    EXPECT_FALSE(decider_called && decider2_called);
  }

  const WebStatePolicyDecider::ResponseInfo response_info_main_frame(
      /* for_main_frame = */ true);

  // Test that ShouldAllowResponse() is called.
  EXPECT_CALL(decider,
              ShouldAllowResponse(
                  response, ResponseInfoMatch(response_info_main_frame), _))
      .Times(1)
      .WillOnce(
          RunOnceCallback<2>(WebStatePolicyDecider::PolicyDecision::Allow()));
  EXPECT_CALL(decider2,
              ShouldAllowResponse(
                  response, ResponseInfoMatch(response_info_main_frame), _))
      .Times(1)
      .WillOnce(
          RunOnceCallback<2>(WebStatePolicyDecider::PolicyDecision::Allow()));

  web_state->ShouldAllowResponse(response, response_info_main_frame, callback);
  EXPECT_TRUE(policy_decision.ShouldAllowNavigation());
  EXPECT_FALSE(policy_decision.ShouldCancelNavigation());

  // Test that ShouldAllowResponse() is stopping on negative answer. Only the
  // first decider should be called.
  {
    const WebStatePolicyDecider::ResponseInfo response_info_iframe(
        /* for_main_frame = */ false);

    EXPECT_CALL(decider,
                ShouldAllowResponse(response,
                                    ResponseInfoMatch(response_info_iframe), _))
        .Times(1)
        .WillOnce(RunOnceCallback<2>(
            WebStatePolicyDecider::PolicyDecision::Cancel()));

    web_state->ShouldAllowResponse(response, response_info_iframe,
                                   std::move(callback));
    EXPECT_FALSE(policy_decision.ShouldAllowNavigation());
    EXPECT_TRUE(policy_decision.ShouldCancelNavigation());
  }

  EXPECT_CALL(decider, WebStateDestroyed()).Times(1);
  EXPECT_CALL(decider2, WebStateDestroyed()).Times(1);
  web_state.reset();
  EXPECT_EQ(nullptr, decider.web_state());
}

// Verifies that asynchronous decisions for
// WebStatePolicyDecider::ShouldAllowResponse are correctly handled by
// WebStateImpl::ShouldAllowResponse.
TEST_F(WebStateImplTest, AsyncShouldAllowResponseTest) {
  std::unique_ptr<WebStateImpl> web_state =
      CreateWebStateImpl(WebState::CreateParams(GetBrowserState()));

  MockWebStatePolicyDecider sync_decider(web_state.get());
  AsyncWebStatePolicyDecider async_decider1(web_state.get());
  AsyncWebStatePolicyDecider async_decider2(web_state.get());

  NSURL* url = [NSURL URLWithString:@"http://example.com"];
  NSURLResponse* response = [[NSURLResponse alloc] initWithURL:url
                                                      MIMEType:@"text/html"
                                         expectedContentLength:0
                                              textEncodingName:nil];

  __block WebStatePolicyDecider::PolicyDecision policy_decision =
      WebStatePolicyDecider::PolicyDecision::Allow();
  __block bool callback_called = false;

  const WebStatePolicyDecider::ResponseInfo expected_response_info(
      /*for_main_frame=*/true);

  base::RepeatingCallback<void(WebStatePolicyDecider::PolicyDecision)>
      callback =
          base::BindRepeating(^(WebStatePolicyDecider::PolicyDecision result) {
            policy_decision = result;
            callback_called = true;
          });

  // Case 1: All deciders allow the navigation.
  EXPECT_CALL(sync_decider,
              ShouldAllowResponse(response,
                                  ResponseInfoMatch(expected_response_info), _))
      .Times(1)
      .WillOnce(
          RunOnceCallback<2>(WebStatePolicyDecider::PolicyDecision::Allow()));
  web_state->ShouldAllowResponse(response, expected_response_info, callback);
  EXPECT_FALSE(callback_called);
  async_decider1.InvokeCallback(WebStatePolicyDecider::PolicyDecision::Allow());
  EXPECT_FALSE(callback_called);
  async_decider2.InvokeCallback(WebStatePolicyDecider::PolicyDecision::Allow());
  EXPECT_TRUE(callback_called);
  EXPECT_TRUE(policy_decision.ShouldAllowNavigation());

  // Case 2: One decider allows the navigation, one decider wants to show an
  // error, and another decider wants to cancel the navigation. In this case,
  // the navigation should be cancelled, with no error shown.
  EXPECT_CALL(sync_decider,
              ShouldAllowResponse(response,
                                  ResponseInfoMatch(expected_response_info), _))
      .Times(1)
      .WillOnce(
          RunOnceCallback<2>(WebStatePolicyDecider::PolicyDecision::Allow()));
  callback_called = false;
  web_state->ShouldAllowResponse(response, expected_response_info, callback);
  EXPECT_FALSE(callback_called);
  NSError* error1 = [NSError errorWithDomain:@"ErrorDomain"
                                        code:1
                                    userInfo:nil];
  async_decider2.InvokeCallback(
      WebStatePolicyDecider::PolicyDecision::CancelAndDisplayError(error1));
  EXPECT_FALSE(callback_called);
  async_decider1.InvokeCallback(
      WebStatePolicyDecider::PolicyDecision::Cancel());
  EXPECT_TRUE(callback_called);
  EXPECT_TRUE(policy_decision.ShouldCancelNavigation());
  EXPECT_FALSE(policy_decision.ShouldDisplayError());

  // Case 3: Two deciders want to show an error. In this case, the error to be
  // shown should be from the decider that responded first.
  EXPECT_CALL(sync_decider,
              ShouldAllowResponse(response,
                                  ResponseInfoMatch(expected_response_info), _))
      .Times(1)
      .WillOnce(
          RunOnceCallback<2>(WebStatePolicyDecider::PolicyDecision::Allow()));
  callback_called = false;
  web_state->ShouldAllowResponse(response, expected_response_info, callback);
  EXPECT_FALSE(callback_called);
  NSError* error2 = [NSError errorWithDomain:@"ErrorDomain"
                                        code:2
                                    userInfo:nil];
  async_decider1.InvokeCallback(
      WebStatePolicyDecider::PolicyDecision::CancelAndDisplayError(error2));
  EXPECT_FALSE(callback_called);
  async_decider2.InvokeCallback(
      WebStatePolicyDecider::PolicyDecision::CancelAndDisplayError(error1));
  EXPECT_TRUE(callback_called);
  EXPECT_TRUE(policy_decision.ShouldCancelNavigation());
  EXPECT_TRUE(policy_decision.ShouldDisplayError());
  EXPECT_EQ(policy_decision.GetDisplayError().code, error2.code);
}

// Tests that WebState::CreateParams::created_with_opener is translated to
// WebState::HasOpener() return values.
TEST_F(WebStateImplTest, CreatedWithOpener) {
  std::unique_ptr<WebStateImpl> web_state =
      CreateWebStateImpl(WebState::CreateParams(GetBrowserState()));

  // Verify that the HasOpener() returns false if not specified in the create
  // params.
  EXPECT_FALSE(web_state->HasOpener());
  // Set `created_with_opener` to true and verify that HasOpener() returns true.
  WebState::CreateParams params_with_opener =
      WebState::CreateParams(GetBrowserState());
  params_with_opener.created_with_opener = true;
  std::unique_ptr<WebState> web_state_with_opener =
      WebState::Create(params_with_opener);
  EXPECT_TRUE(web_state_with_opener->HasOpener());
}

// Tests that WebStateObserver::FaviconUrlUpdated is called for same-document
// navigations.
TEST_F(WebStateImplTest, FaviconUpdateForSameDocumentNavigations) {
  std::unique_ptr<WebStateImpl> web_state =
      CreateWebStateImpl(WebState::CreateParams(GetBrowserState()));
  auto observer = std::make_unique<FakeWebStateObserver>(web_state.get());

  // No callback if icons has not been fetched yet.
  std::unique_ptr<NavigationContextImpl> context =
      NavigationContextImpl::CreateNavigationContext(
          web_state.get(), GURL(),
          /*has_user_gesture=*/false, ui::PageTransition::PAGE_TRANSITION_LINK,
          /*is_renderer_initiated=*/false);
  context->SetIsSameDocument(true);
  web_state->OnNavigationFinished(context.get());
  EXPECT_FALSE(observer->update_favicon_url_candidates_info());

  // Callback is called when icons were fetched.
  observer = std::make_unique<FakeWebStateObserver>(web_state.get());
  web::FaviconURL favicon_url(GURL("https://chromium.test/"),
                              web::FaviconURL::IconType::kTouchIcon,
                              {gfx::Size(5, 6)});
  web_state->OnFaviconUrlUpdated({favicon_url});
  EXPECT_TRUE(observer->update_favicon_url_candidates_info());

  // Callback is now called after same-document navigation.
  observer = std::make_unique<FakeWebStateObserver>(web_state.get());
  web_state->OnNavigationFinished(context.get());
  ASSERT_TRUE(observer->update_favicon_url_candidates_info());
  ASSERT_EQ(1U,
            observer->update_favicon_url_candidates_info()->candidates.size());
  const web::FaviconURL& actual_favicon_url =
      observer->update_favicon_url_candidates_info()->candidates[0];
  EXPECT_EQ(favicon_url.icon_url, actual_favicon_url.icon_url);
  EXPECT_EQ(favicon_url.icon_type, actual_favicon_url.icon_type);
  ASSERT_EQ(favicon_url.icon_sizes.size(),
            actual_favicon_url.icon_sizes.size());
  EXPECT_EQ(favicon_url.icon_sizes[0].width(),
            actual_favicon_url.icon_sizes[0].width());
  EXPECT_EQ(favicon_url.icon_sizes[0].height(),
            actual_favicon_url.icon_sizes[0].height());

  // Document change navigation does not call callback.
  observer = std::make_unique<FakeWebStateObserver>(web_state.get());
  context->SetIsSameDocument(false);
  web_state->OnNavigationFinished(context.get());
  EXPECT_FALSE(observer->update_favicon_url_candidates_info());

  // Previous candidates were invalidated by the document change. No callback
  // if icons has not been fetched yet.
  context->SetIsSameDocument(true);
  web_state->OnNavigationFinished(context.get());
  EXPECT_FALSE(observer->update_favicon_url_candidates_info());
}

// Tests that RemoveAllWebFrames() clears cached favicon URLs so subsequent
// same-document navigations do not replay stale candidates.
TEST_F(WebStateImplTest, RemoveAllWebFramesClearsCachedFaviconUrls) {
  std::unique_ptr<WebStateImpl> web_state =
      CreateWebStateImpl(WebState::CreateParams(GetBrowserState()));
  web::FaviconURL favicon_url(GURL("https://chromium.test/icon.png"),
                              web::FaviconURL::IconType::kFavicon,
                              {gfx::Size(16, 16)});
  web_state->OnFaviconUrlUpdated({favicon_url});

  web_state->RemoveAllWebFrames();

  auto observer = std::make_unique<FakeWebStateObserver>(web_state.get());
  std::unique_ptr<NavigationContextImpl> context =
      NavigationContextImpl::CreateNavigationContext(
          web_state.get(), GURL(),
          /*has_user_gesture=*/false, ui::PageTransition::PAGE_TRANSITION_LINK,
          /*is_renderer_initiated=*/false);
  context->SetIsSameDocument(true);
  web_state->OnNavigationFinished(context.get());
  EXPECT_FALSE(observer->update_favicon_url_candidates_info());

  // Calling RemoveAllWebFrames() on an unrealized WebState must not force
  // realization.
  proto::WebStateStorage storage;
  proto::WebStateMetadataStorage metadata;
  std::unique_ptr<WebStateImpl> unrealized_web_state = CreateWebStateImpl(
      GetBrowserState(), WebStateID::NewUnique(), metadata,
      base::ReturnValueOnce(std::make_optional(std::move(storage))),
      base::ReturnValueOnce<NSData*>(nil));
  ASSERT_FALSE(unrealized_web_state->IsRealized());
  unrealized_web_state->RemoveAllWebFrames();
  EXPECT_FALSE(unrealized_web_state->IsRealized());
}

// Tests that SerializeToProto() and GetTitle() return information about the
// most recently restored session if no navigation item has been committed. Also
// tests that re-restoring that session includes updated userData.
TEST_F(WebStateImplTest, UncommittedRestoreSession) {
  GURL url("http://test.com");
  proto::WebStateStorage storage;
  proto::NavigationStorage* navigation_storage = storage.mutable_navigation();
  navigation_storage->set_last_committed_item_index(0);
  proto::NavigationItemStorage* navigation_item_storage =
      navigation_storage->add_items();
  navigation_item_storage->set_title("Title");
  navigation_item_storage->set_virtual_url(url.spec());

  proto::WebStateMetadataStorage metadata;
  metadata.set_navigation_item_count(navigation_storage->items_size());
  proto::PageMetadataStorage* active_page = metadata.mutable_active_page();
  active_page->set_page_title("Title");
  active_page->set_page_url(url.spec());

  std::unique_ptr<WebStateImpl> web_state = CreateWebStateImpl(
      GetBrowserState(), web::WebStateID::NewUnique(), metadata,
      base::ReturnValueOnce(std::make_optional(std::move(storage))),
      base::ReturnValueOnce<NSData*>(nil));

  // Check that the title and url are correct.
  ASSERT_FALSE(web_state->IsRealized());
  EXPECT_EQ(u"Title", web_state->GetTitle());
  EXPECT_EQ(url, web_state->GetVisibleURL());

  // Check that even if the WebState becomes realized, then GetTitle() and
  // GetVisibleURL() are correct during the navigation history restoration.
  web_state->SetWebUsageEnabled(false);
  web_state->ForceRealized();

  ASSERT_TRUE(web_state->IsRealized());
  EXPECT_EQ(u"Title", web_state->GetTitle());
  EXPECT_EQ(url, web_state->GetVisibleURL());
}

// Test that lastCommittedItemIndex is end-of-list when there's no defined
// index, such as during a restore.
TEST_F(WebStateImplTest, NoUncommittedRestoreSession) {
  std::unique_ptr<WebStateImpl> web_state =
      CreateWebStateImpl(WebState::CreateParams(GetBrowserState()));

  proto::WebStateStorage storage;
  web_state->SerializeToProto(storage);
  EXPECT_EQ(-1, storage.navigation().last_committed_item_index());
  EXPECT_EQ(0, storage.navigation().items_size());

  EXPECT_TRUE(web_state->GetTitle().empty());
  EXPECT_EQ(GURL(), web_state->GetVisibleURL());
}

// Tests that CanTakeSnapshot() is false when a JavaScript dialog is being
// presented.
TEST_F(WebStateImplTest, DisallowSnapshotsDuringDialogPresentation) {
  std::unique_ptr<WebStateImpl> web_state =
      CreateWebStateImpl(WebState::CreateParams(GetBrowserState()));

  FakeWebStateDelegate delegate;
  web_state->SetDelegate(&delegate);

  EXPECT_TRUE(web_state->CanTakeSnapshot());

  // Pause the callback execution to allow testing while the dialog is
  // presented.
  delegate.GetFakeJavaScriptDialogPresenter()->set_callback_execution_paused(
      true);
  web_state->RunJavaScriptAlertDialog(url::Origin(), @"message",
                                      base::DoNothing());

  // Verify that CanTakeSnapshot() returns no while the dialog is presented.
  EXPECT_FALSE(web_state->CanTakeSnapshot());

  // Unpause the presenter and verify that snapshots are enabled again.
  delegate.GetFakeJavaScriptDialogPresenter()->set_callback_execution_paused(
      false);
  EXPECT_TRUE(web_state->CanTakeSnapshot());
}

// Tests that IsJavaScriptDialogRunning() is true when a JavaScript dialog is
// being presented.
TEST_F(WebStateImplTest, VerifyDialogRunningBoolean) {
  std::unique_ptr<WebStateImpl> web_state =
      CreateWebStateImpl(WebState::CreateParams(GetBrowserState()));

  FakeWebStateDelegate delegate;
  web_state->SetDelegate(&delegate);

  EXPECT_FALSE(web_state->IsJavaScriptDialogRunning());

  // Pause the callback execution to allow testing while the dialog is
  // presented.
  delegate.GetFakeJavaScriptDialogPresenter()->set_callback_execution_paused(
      true);
  web_state->RunJavaScriptAlertDialog(url::Origin(), @"message",
                                      base::DoNothing());

  // Verify that IsJavaScriptDialogRunning() returns true while the dialog is
  // presented.
  EXPECT_TRUE(web_state->IsJavaScriptDialogRunning());

  // Unpause the presenter and verify that IsJavaScriptDialogRunning() returns
  // false when the dialog is no longer presented
  delegate.GetFakeJavaScriptDialogPresenter()->set_callback_execution_paused(
      false);
  EXPECT_FALSE(web_state->IsJavaScriptDialogRunning());
}

// Tests that `CreatePdf()` with default full-page parameters invokes the
// completion callback with nil while a JavaScript dialog is running, and
// produces PDF data once the dialog is dismissed.
TEST_F(WebStateImplTest, CreatePdfJavaScriptDialog) {
  FakeWebStateDelegate delegate;
  std::unique_ptr<WebStateImpl> web_state =
      CreateWebStateForPdfDialogTest(&delegate);
  ASSERT_TRUE(web_state);

  delegate.GetFakeJavaScriptDialogPresenter()->set_callback_execution_paused(
      true);
  web_state->RunJavaScriptAlertDialog(url::Origin(), @"message",
                                      base::DoNothing());
  EXPECT_EQ(false, CreatePdfProducesData(web_state.get(), {}));

  delegate.GetFakeJavaScriptDialogPresenter()->set_callback_execution_paused(
      false);
  EXPECT_EQ(true, CreatePdfProducesData(web_state.get(), {}));
}

// Tests that `CreatePdf()` with a document rect invokes the completion callback
// with nil while a JavaScript dialog is running, and produces PDF data once the
// dialog is dismissed.
TEST_F(WebStateImplTest, CreatePdfWithDocumentRectJavaScriptDialog) {
  FakeWebStateDelegate delegate;
  std::unique_ptr<WebStateImpl> web_state =
      CreateWebStateForPdfDialogTest(&delegate);
  ASSERT_TRUE(web_state);

  const WebState::CreatePdfParams params{.document_rect =
                                             CGRectMake(0, 0, 100, 100)};
  delegate.GetFakeJavaScriptDialogPresenter()->set_callback_execution_paused(
      true);
  web_state->RunJavaScriptAlertDialog(url::Origin(), @"message",
                                      base::DoNothing());
  EXPECT_EQ(false, CreatePdfProducesData(web_state.get(), params));

  delegate.GetFakeJavaScriptDialogPresenter()->set_callback_execution_paused(
      false);
  EXPECT_EQ(true, CreatePdfProducesData(web_state.get(), params));
}

// Tests that the WebView is removed from the view hierarchy and the
// visibilitychange JavaScript event is fired when covering/revealing the
// WebContent.
TEST_F(WebStateImplTest, VisibilitychangeEventFired) {
  std::unique_ptr<WebStateImpl> web_state =
      CreateWebStateImpl(WebState::CreateParams(GetBrowserState()));

  // Mark the WebState as visibile before adding the observer.
  web_state->WasShown();

  auto observer = std::make_unique<FakeWebStateObserver>(web_state.get());

  // Add the WebState to the view hierarchy so the visibilitychange event is
  // fired.
  UIWindow* window = GetAnyKeyWindow();
  [window addSubview:web_state->GetView()];

  // Load the HTML content.
  CRWWebController* web_controller = web_state->GetWebController();
  NSString* html_content = @"<html><head><script>"
                            "document.addEventListener('visibilitychange', "
                            "function() {document.body.innerHTML = "
                            "document.visibilityState;});</script>"
                            "</head><body>Hello world</body></html>";
  [web_controller loadHTML:html_content forURL:GURL("http://example.org")];

  ASSERT_TRUE(
      test::WaitForWebViewContainingText(web_state.get(), "Hello world"));

  // Check that covering the WebState is notifying the observers that it is
  // hidden and that the visibilitychange event is fired
  ASSERT_EQ(nullptr, observer->was_hidden_info());

  web_state->DidCoverWebContent();
  ASSERT_TRUE(test::WaitForWebViewContainingText(web_state.get(), "hidden"));
  ASSERT_NE(nullptr, observer->was_hidden_info());
  EXPECT_EQ(web_state.get(), observer->was_hidden_info()->web_state);

  // Check that revealing the WebState is notifying the observers that it is
  // shown and that the visibilitychange event is fired
  ASSERT_EQ(nullptr, observer->was_shown_info());

  web_state->DidRevealWebContent();
  ASSERT_TRUE(test::WaitForWebViewContainingText(web_state.get(), "visible"));
  ASSERT_NE(nullptr, observer->was_shown_info());
  EXPECT_EQ(web_state.get(), observer->was_shown_info()->web_state);

  // Cleanup.
  [web_state->GetView() removeFromSuperview];
}

// Test that changing visibility update the WebState last active time.
TEST_F(WebStateImplTest, LastActiveTimeUpdatedWhenBecomeVisible) {
  std::unique_ptr<WebStateImpl> web_state =
      CreateWebStateImpl(WebState::CreateParams(GetBrowserState()));

  base::Time last_active_time = web_state->GetLastActiveTime();
  base::Time creation_time = web_state->GetCreationTime();

  // Spin the RunLoop a bit to ensure that the active time changes.
  {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, run_loop.QuitClosure(), base::Milliseconds(1));
    run_loop.Run();
  }

  // Check that the last active time has not changed.
  EXPECT_EQ(web_state->GetLastActiveTime(), last_active_time);

  // Mark the WebState has visible. The last active time should be updated.
  web_state->WasShown();
  EXPECT_GT(web_state->GetLastActiveTime(), last_active_time);
  EXPECT_EQ(web_state->GetCreationTime(), creation_time);
}

// Tests that at creation the last active time is initialized to the creation
// time if unspecified in CreateParams.
TEST_F(WebStateImplTest, LastActiveTimeSetOnCreation) {
  std::unique_ptr<WebStateImpl> web_state =
      CreateWebStateImpl(WebState::CreateParams(GetBrowserState()));

  EXPECT_NE(web_state->GetLastActiveTime(), base::Time());
  EXPECT_EQ(web_state->GetLastActiveTime(), web_state->GetCreationTime());
}

// Tests that at creation the last active time is initialized to the time
// specified in CreateParams.
TEST_F(WebStateImplTest, LastActiveTimeSetOnCreationToCreateParamsValue) {
  const base::Time last_active_time = base::Time::Now() + base::Days(1);
  WebState::CreateParams params = WebState::CreateParams(GetBrowserState());
  params.last_active_time = last_active_time;

  std::unique_ptr<WebStateImpl> web_state = CreateWebStateImpl(params);

  EXPECT_NE(web_state->GetLastActiveTime(), base::Time());
  EXPECT_NE(web_state->GetLastActiveTime(), web_state->GetCreationTime());
  EXPECT_EQ(web_state->GetLastActiveTime(), last_active_time);
}

// Tests that at creation the last active time is initialized to the time
// specified in CreateParams, even if set to the epoch.
TEST_F(WebStateImplTest, LastActiveTimeCanBeForcedToEpochViaCreateParams) {
  WebState::CreateParams params = WebState::CreateParams(GetBrowserState());
  params.last_active_time = base::Time();

  std::unique_ptr<WebStateImpl> web_state = CreateWebStateImpl(params);

  EXPECT_EQ(web_state->GetLastActiveTime(), base::Time());
  EXPECT_NE(web_state->GetLastActiveTime(), web_state->GetCreationTime());
}

// Tests that WebState sessionState data can be read and writen.
TEST_F(WebStateImplTest, ReadAndWriteSessionStateData) {
  net::EmbeddedTestServer test_server;
  net::test_server::RegisterDefaultHandlers(&test_server);
  ASSERT_TRUE(test_server.Start());

  // Create a WebState, navigate and capture the session state data.
  std::unique_ptr<WebStateImpl> web_state =
      CreateWebStateImpl(web::WebState::CreateParams(GetBrowserState()));
  web_state->GetView();

  const GURL url = test_server.GetURL("/echo");
  NavigationManager::WebLoadParams load_params(url);
  web_state->GetNavigationManager()->LoadURLWithParams(load_params);
  ASSERT_TRUE(test::WaitForWebViewContainingText(web_state.get(), "Echo"));

  NSData* data = web_state->SessionStateData();
  EXPECT_NE(nullptr, data);

  // Create another WebState, set the session state and check the two WebState
  // eventually display the same URL.
  std::unique_ptr<WebStateImpl> other_web_state =
      CreateWebStateImpl(web::WebState::CreateParams(GetBrowserState()));
  EXPECT_TRUE(other_web_state->SetSessionStateData(data));

  // Use pointers as the block cannot reference WebState via object.
  WebStateImpl* web_state_ptr = web_state.get();
  WebStateImpl* other_web_state_ptr = other_web_state.get();

  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^{
    return web_state_ptr->GetVisibleURL() ==
           other_web_state_ptr->GetVisibleURL();
  }));
}

// Tests that SerializeMetadataToProto() can be called on an unrealized
// or realized WebState.
TEST_F(WebStateImplTest, SerializeMetadataToProto) {
  const std::u16string title = u"Title";
  const base::Time creation_time = base::Time::Now();
  const GURL visible_url = GURL("testwebui://test/");

  proto::WebStateStorage storage = CreateWebStateStorage(
      NavigationManager::WebLoadParams(visible_url), title,
      /*created_with_opener=*/false, UserAgentType::MOBILE, creation_time);
  ASSERT_TRUE(storage.has_metadata());

  proto::WebStateMetadataStorage original_metadata;
  original_metadata.Swap(storage.mutable_metadata());

  // Create an unrealized WebState.
  std::unique_ptr<WebStateImpl> web_state = CreateWebStateImpl(
      GetBrowserState(), WebStateID::NewUnique(), original_metadata,
      base::ReturnValueOnce(std::make_optional(std::move(storage))),
      base::ReturnValueOnce<NSData*>(nil));

  // Check that the metadata can be fetched from the unrealized WebState.
  {
    proto::WebStateMetadataStorage metadata;
    web_state->SerializeMetadataToProto(metadata);

    EXPECT_EQ(metadata.navigation_item_count(), 1);
    EXPECT_EQ(TimeFromProto(metadata.creation_time()), creation_time);
    EXPECT_EQ(TimeFromProto(metadata.last_active_time()), creation_time);
    EXPECT_EQ(metadata.active_page().page_title(), base::UTF16ToUTF8(title));
    EXPECT_EQ(metadata.active_page().page_url(), visible_url.spec());
  }

  // Force realization of the WebState.
  web_state->ForceRealized();
  ASSERT_TRUE(web_state->IsRealized());

  // Calling WasShown() will change the last active time for the WebState.
  web_state->WasShown();
  ASSERT_NE(web_state->GetLastActiveTime(), creation_time);

  // Check that the metadata can be fetched from the WebState after realization.
  {
    proto::WebStateMetadataStorage metadata;
    web_state->SerializeMetadataToProto(metadata);

    EXPECT_EQ(metadata.navigation_item_count(), 1);
    EXPECT_EQ(TimeFromProto(metadata.creation_time()), creation_time);
    EXPECT_NE(TimeFromProto(metadata.last_active_time()), creation_time);
    EXPECT_EQ(metadata.active_page().page_title(), base::UTF16ToUTF8(title));
    EXPECT_EQ(metadata.active_page().page_url(), visible_url.spec());
  }
}

TEST_F(WebStateImplTest, TestIsCustomOpenPanelSupported) {
  // Test realized state created via CreateParams.
  std::unique_ptr<WebStateImpl> web_state =
      CreateWebStateImpl(WebState::CreateParams(GetBrowserState()));

  EXPECT_FALSE(web_state->IsCustomOpenPanelSupported());

  web_state->SetCustomOpenPanelSupported(true);
  EXPECT_TRUE(web_state->IsCustomOpenPanelSupported());

  web_state->SetCustomOpenPanelSupported(false);
  EXPECT_FALSE(web_state->IsCustomOpenPanelSupported());

  // Test unrealized state.
  proto::WebStateStorage storage;
  proto::WebStateMetadataStorage metadata;
  std::unique_ptr<WebStateImpl> unrealized_web_state = CreateWebStateImpl(
      GetBrowserState(), web::WebStateID::NewUnique(), metadata,
      base::ReturnValueOnce(std::make_optional(std::move(storage))),
      base::ReturnValueOnce<NSData*>(nil));

  ASSERT_FALSE(unrealized_web_state->IsRealized());
  EXPECT_FALSE(unrealized_web_state->IsCustomOpenPanelSupported());
}

class TestNamedTriggerManager : public base::trace_event::NamedTriggerManager {
 public:
  TestNamedTriggerManager() {
    base::trace_event::NamedTriggerManager::SetInstance(this);
  }
  ~TestNamedTriggerManager() override {
    base::trace_event::NamedTriggerManager::SetInstance(nullptr);
  }

  bool DoEmitNamedTrigger(const std::string& trigger_name,
                          std::optional<int32_t> value,
                          uint64_t flow_id) override {
    last_trigger_name_ = trigger_name;
    return true;
  }

  const std::string& last_trigger_name() const { return last_trigger_name_; }

 private:
  std::string last_trigger_name_;
};

// Verifies that "navigation-start" trigger is emitted when navigation starts.
TEST_F(WebStateImplTest, NavigationStartTrigger) {
  TestNamedTriggerManager trigger_manager;

  std::unique_ptr<WebStateImpl> web_state =
      CreateWebStateImpl(WebState::CreateParams(GetBrowserState()));

  EXPECT_TRUE(trigger_manager.last_trigger_name().empty());

  std::unique_ptr<NavigationContextImpl> context =
      NavigationContextImpl::CreateNavigationContext(
          web_state.get(), GURL(), /*has_user_gesture=*/true,
          ui::PageTransition::PAGE_TRANSITION_AUTO_BOOKMARK,
          /*is_renderer_initiated=*/true);
  web_state->OnNavigationStarted(context.get());

  EXPECT_EQ(trigger_manager.last_trigger_name(), "navigation-start");
}

// Tests that `OnNavigationStarted` cancels dialogs for document-changing
// navigations, but preserves dialogs for same-document navigations.
TEST_F(WebStateImplTest, OnNavigationStartedClearsDialogsOnlyOnDocumentChange) {
  std::unique_ptr<WebStateImpl> web_state =
      CreateWebStateImpl(WebState::CreateParams(GetBrowserState()));
  FakeWebStateDelegate delegate;
  web_state->SetDelegate(&delegate);

  FakeJavaScriptDialogPresenter* presenter =
      delegate.GetFakeJavaScriptDialogPresenter();
  const GURL url("https://chromium.test/");

  std::unique_ptr<NavigationContextImpl> same_document_context =
      NavigationContextImpl::CreateNavigationContext(
          web_state.get(), url, /*has_user_gesture=*/false,
          ui::PageTransition::PAGE_TRANSITION_CLIENT_REDIRECT,
          /*is_renderer_initiated=*/true);
  same_document_context->SetIsSameDocument(true);
  web_state->OnNavigationStarted(same_document_context.get());
  EXPECT_FALSE(delegate.get_java_script_dialog_presenter_called());
  EXPECT_FALSE(presenter->cancel_dialogs_called());

  std::unique_ptr<NavigationContextImpl> document_change_context =
      NavigationContextImpl::CreateNavigationContext(
          web_state.get(), url, /*has_user_gesture=*/false,
          ui::PageTransition::PAGE_TRANSITION_CLIENT_REDIRECT,
          /*is_renderer_initiated=*/true);
  web_state->OnNavigationStarted(document_change_context.get());
  EXPECT_TRUE(delegate.get_java_script_dialog_presenter_called());
  EXPECT_TRUE(presenter->cancel_dialogs_called());
}

// Tests that RequestGeolocationPermissionWithDecisionHandler denies permission
// for non-secure origins.
TEST_F(WebStateImplTest, RequestGeolocationPermissionInsecureOrigin) {
  std::unique_ptr<WebStateImpl> web_state =
      CreateWebStateImpl(WebState::CreateParams(GetBrowserState()));
  FakeWebStateDelegate delegate;
  delegate.SetPermissionDecision(PermissionDecisionGrant);
  web_state->SetDelegate(&delegate);

  __block bool called = false;
  __block WKPermissionDecision result_decision = WKPermissionDecisionPrompt;
  const GURL insecure_origin("http://insecure.example.com");

  web_state->RequestGeolocationPermissionWithDecisionHandler(
      insecure_origin, ^(WKPermissionDecision decision) {
        called = true;
        result_decision = decision;
      });

  EXPECT_TRUE(called);
  EXPECT_EQ(result_decision, WKPermissionDecisionDeny);
  // Delegate should not have been called for insecure origin.
  EXPECT_TRUE(delegate.last_requested_geolocation_origin().is_empty());
}

// Tests that RequestGeolocationPermissionWithDecisionHandler forwards the
// request to the delegate for secure origins.
TEST_F(WebStateImplTest, RequestGeolocationPermissionSecureOriginWithDelegate) {
  std::unique_ptr<WebStateImpl> web_state =
      CreateWebStateImpl(WebState::CreateParams(GetBrowserState()));
  FakeWebStateDelegate delegate;
  delegate.SetPermissionDecision(PermissionDecisionGrant);
  web_state->SetDelegate(&delegate);

  __block bool called = false;
  __block WKPermissionDecision result_decision = WKPermissionDecisionPrompt;
  const GURL secure_origin("https://secure.example.com");

  web_state->RequestGeolocationPermissionWithDecisionHandler(
      secure_origin, ^(WKPermissionDecision decision) {
        called = true;
        result_decision = decision;
      });

  EXPECT_TRUE(called);
  EXPECT_EQ(result_decision, WKPermissionDecisionGrant);
  EXPECT_EQ(delegate.last_requested_geolocation_origin(), secure_origin);
}

// Tests that RequestGeolocationPermissionWithDecisionHandler falls back to
// prompt when no delegate is set.
TEST_F(WebStateImplTest,
       RequestGeolocationPermissionSecureOriginWithoutDelegate) {
  std::unique_ptr<WebStateImpl> web_state =
      CreateWebStateImpl(WebState::CreateParams(GetBrowserState()));

  __block bool called = false;
  __block WKPermissionDecision result_decision = WKPermissionDecisionDeny;
  const GURL secure_origin("https://secure.example.com");

  web_state->RequestGeolocationPermissionWithDecisionHandler(
      secure_origin, ^(WKPermissionDecision decision) {
        called = true;
        result_decision = decision;
      });

  EXPECT_TRUE(called);
  EXPECT_EQ(result_decision, WKPermissionDecisionPrompt);
}

// Tests that RequestPermissionsWithDecisionHandler forwards the requesting
// origin to the delegate, even when it differs from the last committed URL.
TEST_F(WebStateImplTest, RequestPermissionsForwardsOriginToDelegate) {
  std::unique_ptr<WebStateImpl> web_state =
      CreateWebStateImpl(WebState::CreateParams(GetBrowserState()));
  FakeWebStateDelegate delegate;
  delegate.SetPermissionDecision(PermissionDecisionGrant);
  web_state->SetDelegate(&delegate);
  ASSERT_TRUE(web_state->GetLastCommittedURL().is_empty());

  __block bool called = false;
  __block WKPermissionDecision result_decision = WKPermissionDecisionPrompt;
  const url::Origin secure_origin =
      url::Origin::Create(GURL("https://secure.example.com"));

  web_state->RequestPermissionsWithDecisionHandler(
      @[ @(PermissionMicrophone) ], secure_origin,
      ^(WKPermissionDecision decision) {
        called = true;
        result_decision = decision;
      });

  EXPECT_TRUE(called);
  EXPECT_EQ(result_decision, WKPermissionDecisionGrant);
  EXPECT_EQ(delegate.last_requested_permissions_origin(), secure_origin);
}

// Tests that RequestPermissionsWithDecisionHandler denies non-secure origins
// without consulting the delegate.
TEST_F(WebStateImplTest, RequestPermissionsInsecureOrigin) {
  std::unique_ptr<WebStateImpl> web_state =
      CreateWebStateImpl(WebState::CreateParams(GetBrowserState()));
  FakeWebStateDelegate delegate;
  delegate.SetPermissionDecision(PermissionDecisionGrant);
  web_state->SetDelegate(&delegate);

  __block WKPermissionDecision result_decision = WKPermissionDecisionPrompt;
  web_state->RequestPermissionsWithDecisionHandler(
      @[ @(PermissionCamera) ],
      url::Origin::Create(GURL("http://insecure.example.com")),
      ^(WKPermissionDecision decision) {
        result_decision = decision;
      });

  EXPECT_EQ(result_decision, WKPermissionDecisionDeny);
  EXPECT_FALSE(delegate.last_requested_permissions());
}

namespace {

// Test WebUI controller that registers a Mojo interface in its constructor and
// removes it in its destructor.
class TestInterfaceBinderWebUIController : public WebUIIOSController {
 public:
  TestInterfaceBinderWebUIController(WebUIIOS* web_ui, const std::string& host)
      : WebUIIOSController(web_ui, host) {
    WebState::InterfaceBinder* binder =
        web_ui->GetWebState()->GetInterfaceBinderForMainFrame();
    EXPECT_NE(nullptr, binder);
    if (binder) {
      binder->AddInterface("TestInterface", base::DoNothing());
    }
  }

  ~TestInterfaceBinderWebUIController() override {
    WebState::InterfaceBinder* binder =
        web_ui()->GetWebState()->GetInterfaceBinderForMainFrame();
    EXPECT_NE(nullptr, binder);
    if (binder) {
      binder->RemoveInterface("TestInterface");
    }
  }
};

// Test WebUI controller factory for `InterfaceBinder` lifetime tests.
// Automatically registers itself on construction and deregisters on
// destruction.
class TestInterfaceBinderWebUIFactory : public WebUIIOSControllerFactory {
 public:
  TestInterfaceBinderWebUIFactory() {
    WebUIIOSControllerFactory::RegisterFactory(this);
  }

  TestInterfaceBinderWebUIFactory(const TestInterfaceBinderWebUIFactory&) =
      delete;
  TestInterfaceBinderWebUIFactory& operator=(
      const TestInterfaceBinderWebUIFactory&) = delete;

  ~TestInterfaceBinderWebUIFactory() override {
    WebUIIOSControllerFactory::DeregisterFactory(this);
  }

  std::unique_ptr<WebUIIOSController> CreateWebUIIOSControllerForURL(
      WebUIIOS* web_ui,
      const GURL& url) const override {
    if (!IsSupportedWebUIURL(url)) {
      return nullptr;
    }
    return std::make_unique<TestInterfaceBinderWebUIController>(web_ui,
                                                                url.GetHost());
  }

  NSInteger GetErrorCodeForWebUIURL(const GURL& url) const override {
    return IsSupportedWebUIURL(url) ? 0 : NSURLErrorUnsupportedURL;
  }

 private:
  bool IsSupportedWebUIURL(const GURL& url) const {
    return (url.SchemeIs(kTestWebUIScheme) ||
            url.SchemeIs(kTestAppSpecificScheme)) &&
           url.GetHost() != "unknown";
  }
};

constexpr char kTestWebUIURL[] = "testwebui://host1/";

// Options configuring a synthetic `NavigationContextImpl` dispatched to
// `WebStateImpl::OnNavigationFinished()`.
struct FinishedNavigationOptions {
  bool has_committed = true;
  bool is_same_document = false;
  bool is_loading_error_page = false;
  bool is_renderer_initiated = true;
  ui::PageTransition transition = ui::PAGE_TRANSITION_LINK;
  NSError* error = nil;
};

}  // namespace

// Tests that `GetInterfaceBinderForMainFrame()` returns `nullptr` on unrealized
// and regular-web `WebState`s without forcing realization, and scopes the
// binder lifetime to the active WebUI instance.
TEST_F(WebStateImplTest, InterfaceBinderScopedToWebUILifetime) {
  // Unrealized `WebState` returns `nullptr` without forcing realization.
  proto::WebStateStorage storage;
  proto::WebStateMetadataStorage metadata;
  std::unique_ptr<WebStateImpl> unrealized_web_state = CreateWebStateImpl(
      GetBrowserState(), WebStateID::NewUnique(), metadata,
      base::ReturnValueOnce(std::make_optional(std::move(storage))),
      base::ReturnValueOnce<NSData*>(nil));
  ASSERT_FALSE(unrealized_web_state->IsRealized());
  EXPECT_EQ(nullptr, unrealized_web_state->GetInterfaceBinderForMainFrame());
  EXPECT_FALSE(unrealized_web_state->IsRealized());

  // Regular realized `WebState` returns `nullptr` when no WebUI is active.
  std::unique_ptr<WebStateImpl> web_state =
      CreateWebStateImpl(WebState::CreateParams(GetBrowserState()));
  EXPECT_EQ(nullptr, web_state->GetInterfaceBinderForMainFrame());

  TestInterfaceBinderWebUIFactory factory;

  // Unknown host returns null controller and leaves binder `nullptr`.
  web_state->CreateWebUI(GURL("testwebui://unknown/"));
  EXPECT_FALSE(web_state->HasWebUI());
  EXPECT_EQ(nullptr, web_state->GetInterfaceBinderForMainFrame());

  // Valid host creates WebUI and registers an interface on its binder. Add a
  // second interface that is never explicitly removed to verify teardown clears
  // all bindings.
  web_state->CreateWebUI(GURL("testwebui://host1/"));
  ASSERT_TRUE(web_state->HasWebUI());
  WebState::InterfaceBinder* binder1 =
      web_state->GetInterfaceBinderForMainFrame();
  ASSERT_NE(nullptr, binder1);
  EXPECT_TRUE(binder1->HasRegisteredInterfaces());
  binder1->AddInterface("LeakedInterface", base::DoNothing());

  // Clearing WebUI runs the controller destructor (which calls
  // `RemoveInterface()` without null dereference) and destroys the binder.
  web_state->ClearWebUI();
  EXPECT_FALSE(web_state->HasWebUI());
  EXPECT_EQ(nullptr, web_state->GetInterfaceBinderForMainFrame());

  // Re-creating WebUI gets a fresh binder with no leaked bindings from `host1`.
  web_state->CreateWebUI(GURL("testwebui://host2/"));
  ASSERT_TRUE(web_state->HasWebUI());
  WebState::InterfaceBinder* binder2 =
      web_state->GetInterfaceBinderForMainFrame();
  ASSERT_NE(nullptr, binder2);
  EXPECT_TRUE(binder2->HasRegisteredInterfaces());

  // Removing `host2`'s interface leaves `HasRegisteredInterfaces()` false,
  // confirming `"LeakedInterface"` did not survive from `host1`.
  binder2->RemoveInterface("TestInterface");
  EXPECT_FALSE(binder2->HasRegisteredInterfaces());

  web_state->ClearWebUI();
  EXPECT_EQ(nullptr, web_state->GetInterfaceBinderForMainFrame());

  // Creating a WebUI and destroying the `WebState` directly also tears down
  // cleanly while the controller calls `RemoveInterface()` in its destructor.
  web_state->CreateWebUI(GURL("testwebui://host3/"));
  ASSERT_NE(nullptr, web_state->GetInterfaceBinderForMainFrame());
  web_state.reset();
}

// Tests that a newly created `WebStateImpl` starts in
// `SustainedPageMode::kDefault`.
TEST_F(WebStateImplTest, SustainedPageModeDefaultsToDefault) {
  std::unique_ptr<WebStateImpl> web_state =
      CreateWebStateImpl(WebState::CreateParams(GetBrowserState()));

  EXPECT_EQ(web_state->GetSustainedPageMode(), SustainedPageMode::kDefault);
}

// Tests that `SetSustainedPageMode(kActive)` is ignored when
// `kSustainedPageMode` is disabled.
TEST_F(WebStateImplTest, SetSustainedPageModeIgnoredWhenFlagDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(features::kSustainedPageMode);
  std::unique_ptr<WebStateImpl> web_state =
      CreateWebStateImpl(WebState::CreateParams(GetBrowserState()));

  EXPECT_FALSE(web_state->SetSustainedPageMode(SustainedPageMode::kActive));
  EXPECT_EQ(web_state->GetSustainedPageMode(), SustainedPageMode::kDefault);
}

// Tests that `SetSustainedPageMode(kActive)` is ignored when the provider says
// the mode is unsupported.
TEST_F(WebStateImplTest, SetSustainedPageModeIgnoredWhenUnsupported) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kSustainedPageMode);
  // Runs when the linked provider reports the mode unsupported; skip otherwise.
  if (IsSustainedPageModeSupported()) {
    GTEST_SKIP() << "Sustained page mode is supported by the linked provider.";
  }

  std::unique_ptr<WebStateImpl> web_state =
      CreateWebStateImpl(WebState::CreateParams(GetBrowserState()));

  EXPECT_FALSE(web_state->SetSustainedPageMode(SustainedPageMode::kActive));
  EXPECT_EQ(web_state->GetSustainedPageMode(), SustainedPageMode::kDefault);
}

// Tests that `SetSustainedPageMode()` does not realize an unrealized
// `WebStateImpl`.
TEST_F(WebStateImplTest, SetSustainedPageModeDoesNotRealize) {
  proto::WebStateStorage storage;
  proto::WebStateMetadataStorage metadata;
  std::unique_ptr<WebStateImpl> web_state = CreateWebStateImpl(
      GetBrowserState(), WebStateID::NewUnique(), metadata,
      base::ReturnValueOnce(std::make_optional(std::move(storage))),
      base::ReturnValueOnce<NSData*>(nil));
  ASSERT_FALSE(web_state->IsRealized());

  EXPECT_FALSE(web_state->SetSustainedPageMode(SustainedPageMode::kDefault));
  EXPECT_FALSE(web_state->IsRealized());
}

// Tests that `SetSustainedPageMode()` keeps a web view created in the other
// mode when `kSustainedPageMode` is disabled.
TEST_F(WebStateImplTest, SetSustainedPageModeKeepsWebViewWhenFlagDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(features::kSustainedPageMode);
  std::unique_ptr<WebStateImpl> web_state = CreateWebStateWithLoadedEchoPage();
  ASSERT_TRUE(web_state);
  id<CRWWebViewNavigationProxy> initial_web_view =
      web_state->GetWebViewNavigationProxy();
  ASSERT_NE(initial_web_view, nil);
  id mock_controller = OCMPartialMock(web_state->GetWebController());
  base::ScopedClosureRunner stop_mocking(
      base::BindOnce(&StopMockingWebController, mock_controller));
  OCMStub([mock_controller isWebViewCreatedInSustainedPageMode]).andReturn(YES);

  EXPECT_FALSE(web_state->SetSustainedPageMode(SustainedPageMode::kDefault));
  EXPECT_EQ(web_state->GetWebViewNavigationProxy(), initial_web_view);
}

// Tests that `SetSustainedPageMode()` refuses to replace a live web view on a
// `WebState` opened by another page (`HasOpener()`).
TEST_F(WebStateImplTest, SetSustainedPageModeRefusesWithOpener) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kSustainedPageMode);
  WebState::CreateParams params(GetBrowserState());
  params.created_with_opener = true;
  std::unique_ptr<WebStateImpl> web_state = CreateWebStateImpl(params);
  CRWWebController* web_controller = web_state->GetWebController();
  [web_controller loadHTML:@"<html><body>Foo</body></html>"
                    forURL:GURL("https://chromium.test/")];
  ASSERT_TRUE(test::WaitForWebViewContainingText(web_state.get(), "Foo"));
  id<CRWWebViewNavigationProxy> initial_web_view =
      web_state->GetWebViewNavigationProxy();
  ASSERT_NE(initial_web_view, nil);

  id mock_controller = OCMPartialMock(web_controller);
  base::ScopedClosureRunner stop_mocking(
      base::BindOnce(&StopMockingWebController, mock_controller));
  OCMStub([mock_controller isWebViewCreatedInSustainedPageMode]).andReturn(YES);

  ASSERT_EQ(web_state->GetNavigationManager()->GetPendingItem(), nullptr);
  EXPECT_FALSE(web_state->SetSustainedPageMode(SustainedPageMode::kDefault));
  EXPECT_EQ(web_state->GetWebViewNavigationProxy(), initial_web_view);
}

// Tests that `SetSustainedPageMode()` refuses replacement while a navigation is
// pending and replaces the web view once the pending item is cleared.
TEST_F(WebStateImplTest, SetSustainedPageModeRefusesWithPendingNavigation) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kSustainedPageMode);
  std::unique_ptr<WebStateImpl> web_state = CreateWebStateWithLoadedEchoPage();
  ASSERT_TRUE(web_state);
  const GURL url = test_server_.GetURL("/echo");

  CRWWebController* web_controller = web_state->GetWebController();
  id<CRWWebViewNavigationProxy> initial_web_view =
      web_state->GetWebViewNavigationProxy();
  ASSERT_NE(initial_web_view, nil);
  ASSERT_EQ(web_state->GetNavigationManager()->GetItemCount(), 1);

  EXPECT_FALSE(web_state->SetSustainedPageMode(SustainedPageMode::kDefault));
  EXPECT_EQ(web_state->GetWebViewNavigationProxy(), initial_web_view);

  id mock_controller = OCMPartialMock(web_controller);
  base::ScopedClosureRunner stop_mocking(
      base::BindOnce(&StopMockingWebController, mock_controller));
  OCMStub([mock_controller isWebViewCreatedInSustainedPageMode]).andReturn(YES);

  NavigationManagerImpl& navigation_manager =
      web_state->GetNavigationManagerImpl();
  navigation_manager.AddPendingItem(
      GURL("https://chromium.test/p2"), Referrer(), ui::PAGE_TRANSITION_TYPED,
      NavigationInitiationType::BROWSER_INITIATED,
      /*is_post_navigation=*/false, /*is_error_navigation=*/false,
      HttpsUpgradeType::kNone);
  ASSERT_NE(navigation_manager.GetPendingItem(), nullptr);

  EXPECT_FALSE(web_state->SetSustainedPageMode(SustainedPageMode::kDefault));
  EXPECT_EQ(web_state->GetWebViewNavigationProxy(), initial_web_view);

  navigation_manager.DiscardNonCommittedItems();
  ASSERT_EQ(navigation_manager.GetPendingItem(), nullptr);

  EXPECT_TRUE(web_state->SetSustainedPageMode(SustainedPageMode::kDefault));
  EXPECT_NE(web_state->GetWebViewNavigationProxy(), nil);
  EXPECT_NE(web_state->GetWebViewNavigationProxy(), initial_web_view);
  ASSERT_TRUE(test::WaitForWebViewContainingText(web_state.get(), "Echo"));
  ASSERT_TRUE(WaitUntilLoadedAndRestored(web_state.get()));
  EXPECT_EQ(navigation_manager.GetItemCount(), 1);
  EXPECT_EQ(web_state->GetLastCommittedURL(), url);
}

// Tests that `SetSustainedPageMode()` refuses replacement while a back
// navigation that has no pending item yet is in flight, and that the navigation
// then finishes in the kept web view.
TEST_F(WebStateImplTest,
       SetSustainedPageModeRefusesWithBackNavigationInFlight) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kSustainedPageMode);
  std::unique_ptr<WebStateImpl> web_state = CreateWebStateWithLoadedEchoPage();
  ASSERT_TRUE(web_state);
  NavigationManager* navigation_manager = web_state->GetNavigationManager();
  navigation_manager->LoadURLWithParams(
      NavigationManager::WebLoadParams(test_server_.GetURL("/echo?Foo")));
  ASSERT_TRUE(WaitUntilLoadedAndRestored(web_state.get()));
  ASSERT_EQ(navigation_manager->GetItemCount(), 2);
  id<CRWWebViewNavigationProxy> initial_web_view =
      web_state->GetWebViewNavigationProxy();
  ASSERT_NE(initial_web_view, nil);
  id mock_controller = OCMPartialMock(web_state->GetWebController());
  base::ScopedClosureRunner stop_mocking(
      base::BindOnce(&StopMockingWebController, mock_controller));
  OCMStub([mock_controller isWebViewCreatedInSustainedPageMode]).andReturn(YES);

  navigation_manager->GoBack();
  ASSERT_EQ(navigation_manager->GetPendingItem(), nullptr);

  EXPECT_FALSE(web_state->SetSustainedPageMode(SustainedPageMode::kDefault));
  EXPECT_EQ(web_state->GetWebViewNavigationProxy(), initial_web_view);
  ASSERT_TRUE(WaitUntilLoadedAndRestored(web_state.get()));
  EXPECT_EQ(navigation_manager->GetItemCount(), 2);
  EXPECT_EQ(navigation_manager->GetLastCommittedItemIndex(), 0);
  EXPECT_EQ(web_state->GetLastCommittedURL(), test_server_.GetURL("/echo"));
}

// Tests that `SetSustainedPageMode()` returns false without restoring when an
// observer destroys the `WebState` while the web view is removed.
TEST_F(WebStateImplTest,
       SetSustainedPageModeAbortsWhenObserverDestroysWebState) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kSustainedPageMode);
  std::unique_ptr<WebStateImpl> web_state = CreateWebStateWithLoadedEchoPage();
  ASSERT_TRUE(web_state);
  id mock_controller = OCMPartialMock(web_state->GetWebController());
  base::ScopedClosureRunner stop_mocking(
      base::BindOnce(&StopMockingWebController, mock_controller));
  OCMStub([mock_controller isWebViewCreatedInSustainedPageMode]).andReturn(YES);
  WebViewRemovalObserver observer(
      web_state.get(),
      base::BindOnce(&DestroyWebState, base::Unretained(&web_state)));

  EXPECT_FALSE(web_state->SetSustainedPageMode(SustainedPageMode::kDefault));
  EXPECT_EQ(web_state, nullptr);
}

// Tests that `SetSustainedPageMode()` returns false without restoring when an
// observer disables web usage while the web view is removed.
TEST_F(WebStateImplTest,
       SetSustainedPageModeAbortsWhenObserverDisablesWebUsage) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kSustainedPageMode);
  std::unique_ptr<WebStateImpl> web_state = CreateWebStateWithLoadedEchoPage();
  ASSERT_TRUE(web_state);
  id mock_controller = OCMPartialMock(web_state->GetWebController());
  base::ScopedClosureRunner stop_mocking(
      base::BindOnce(&StopMockingWebController, mock_controller));
  OCMStub([mock_controller isWebViewCreatedInSustainedPageMode]).andReturn(YES);
  WebViewRemovalObserver observer(
      web_state.get(),
      base::BindOnce(&WebState::SetWebUsageEnabled,
                     base::Unretained(web_state.get()), false));

  EXPECT_FALSE(web_state->SetSustainedPageMode(SustainedPageMode::kDefault));
  EXPECT_FALSE(web_state->IsWebUsageEnabled());
  EXPECT_EQ(web_state->GetWebViewNavigationProxy(), nil);
  EXPECT_FALSE(
      web_state->GetNavigationManagerImpl().IsRestoreSessionInProgress());
  EXPECT_EQ(web_state->GetNavigationManager()->GetItemCount(), 1);
}

// Tests that `SetSustainedPageMode()` returns false without restoring again
// when an observer recreates the web view while the previous one is removed,
// and that the restore started by the observer still loads the page.
TEST_F(WebStateImplTest,
       SetSustainedPageModeAbortsWhenObserverRecreatesWebView) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kSustainedPageMode);
  std::unique_ptr<WebStateImpl> web_state = CreateWebStateWithLoadedEchoPage();
  ASSERT_TRUE(web_state);
  id<CRWWebViewNavigationProxy> initial_web_view =
      web_state->GetWebViewNavigationProxy();
  ASSERT_NE(initial_web_view, nil);
  id mock_controller = OCMPartialMock(web_state->GetWebController());
  base::ScopedClosureRunner stop_mocking(
      base::BindOnce(&StopMockingWebController, mock_controller));
  OCMStub([mock_controller isWebViewCreatedInSustainedPageMode]).andReturn(YES);
  WebViewRemovalObserver observer(
      web_state.get(),
      base::BindOnce(&NavigationManager::LoadIfNecessary,
                     base::Unretained(web_state->GetNavigationManager())));

  EXPECT_FALSE(web_state->SetSustainedPageMode(SustainedPageMode::kDefault));
  EXPECT_NE(web_state->GetWebViewNavigationProxy(), nil);
  EXPECT_NE(web_state->GetWebViewNavigationProxy(), initial_web_view);

  // TODO(crbug.com/587358758): Expect `!IsEvicted()` right after
  // `SetSustainedPageMode()` once `-[CRWWebController removeWebView]` stops
  // when an observer recreates the web view. Until then, the new web view is
  // only displayed once its load commits.
  ASSERT_TRUE(test::WaitForWebViewContainingText(web_state.get(), "Echo"));
  ASSERT_TRUE(WaitUntilLoadedAndRestored(web_state.get()));
  EXPECT_FALSE(web_state->IsEvicted());
  EXPECT_EQ(web_state->GetNavigationManager()->GetItemCount(), 1);
  EXPECT_EQ(web_state->GetLastCommittedURL(), test_server_.GetURL("/echo"));
}

// Test fixture for main-frame Mojo capability origin-gate tests on
// `WebStateImpl`.
class WebStateImplMainFrameMojoCapabilityTest : public WebStateImplTest {
 protected:
  void SetUp() override {
    WebStateImplTest::SetUp();
    factory_.emplace();
    web_state_ = CreateWebStateImpl(WebState::CreateParams(GetBrowserState()));
  }

  void TearDown() override {
    web_state_.reset();
    factory_.reset();
    WebStateImplTest::TearDown();
  }

  // Creates a WebUI for `url` on `web_state_` and verifies that the WebUI and
  // its main-frame `InterfaceBinder` are active.
  void CreateInitialWebUI(const GURL& url = GURL(kTestWebUIURL)) {
    web_state_->CreateWebUI(url);
    ASSERT_TRUE(web_state_->HasWebUI());
    ASSERT_NE(nullptr, web_state_->GetInterfaceBinderForMainFrame());
  }

  // Dispatches a finished navigation for `url` to `web_state_`.
  void DispatchNavigationFinished(
      const GURL& url,
      const FinishedNavigationOptions& options = {}) {
    std::unique_ptr<NavigationContextImpl> context =
        NavigationContextImpl::CreateNavigationContext(
            web_state_.get(), url, /*has_user_gesture=*/true,
            options.transition, options.is_renderer_initiated);
    context->SetHasCommitted(options.has_committed);
    if (options.is_same_document) {
      context->SetIsSameDocument(true);
    }
    if (options.is_loading_error_page) {
      context->SetLoadingErrorPage(true);
    }
    if (options.error) {
      context->SetError(options.error);
    }
    web_state_->OnNavigationFinished(context.get());
  }

  WebStateImpl* web_state() { return web_state_.get(); }

 private:
  std::optional<TestInterfaceBinderWebUIFactory> factory_;
  std::unique_ptr<WebStateImpl> web_state_;
};

// Tests that `CreateWebUI()` rejects non-app-specific URLs without creating a
// binder and clears any active WebUI (even when the host matches).
TEST_F(WebStateImplMainFrameMojoCapabilityTest, RejectsNonAppSpecificURL) {
  web_state()->CreateWebUI(GURL("https://not-webui.example/"));
  EXPECT_FALSE(web_state()->HasWebUI());
  EXPECT_EQ(nullptr, web_state()->GetInterfaceBinderForMainFrame());

  ASSERT_NO_FATAL_FAILURE(CreateInitialWebUI());
  web_state()->CreateWebUI(GURL("https://host1/"));
  EXPECT_FALSE(web_state()->HasWebUI());
  EXPECT_EQ(nullptr, web_state()->GetInterfaceBinderForMainFrame());
}

// Tests that `CreateWebUI()` rejects an app-specific URL with an opaque origin
// without creating a binder and clears any active WebUI.
TEST_F(WebStateImplMainFrameMojoCapabilityTest, RejectsOpaqueAppSpecificURL) {
  const GURL opaque_url("testwebui://");
  ASSERT_TRUE(GetWebClient()->IsAppSpecificURL(opaque_url));
  ASSERT_TRUE(url::Origin::Create(opaque_url).opaque());

  web_state()->CreateWebUI(opaque_url);
  EXPECT_FALSE(web_state()->HasWebUI());
  EXPECT_EQ(nullptr, web_state()->GetInterfaceBinderForMainFrame());

  ASSERT_NO_FATAL_FAILURE(CreateInitialWebUI());
  web_state()->CreateWebUI(opaque_url);
  EXPECT_FALSE(web_state()->HasWebUI());
  EXPECT_EQ(nullptr, web_state()->GetInterfaceBinderForMainFrame());
}

// Tests that `CreateWebUI()` with the same host but a different app-specific
// scheme does not reuse the prior capability or binder.
TEST_F(WebStateImplMainFrameMojoCapabilityTest, NotReusedAcrossSchemes) {
  ASSERT_NO_FATAL_FAILURE(CreateInitialWebUI());
  web_state()->GetInterfaceBinderForMainFrame()->AddInterface(
      "SchemeSpecificInterface", base::DoNothing());

  web_state()->CreateWebUI(GURL("testappspecific://host1/"));
  ASSERT_TRUE(web_state()->HasWebUI());
  WebState::InterfaceBinder* app_specific_binder =
      web_state()->GetInterfaceBinderForMainFrame();
  ASSERT_NE(nullptr, app_specific_binder);
  app_specific_binder->RemoveInterface("TestInterface");
  EXPECT_FALSE(app_specific_binder->HasRegisteredInterfaces());
}

// Tests that a provisional WebUI capability is revoked if a navigation finishes
// without committing.
TEST_F(WebStateImplMainFrameMojoCapabilityTest,
       RevokedOnUncommittedNavigation) {
  const GURL webui_url(kTestWebUIURL);
  ASSERT_NO_FATAL_FAILURE(CreateInitialWebUI(webui_url));

  DispatchNavigationFinished(webui_url,
                             {.has_committed = false,
                              .is_renderer_initiated = false,
                              .transition = ui::PAGE_TRANSITION_TYPED});
  EXPECT_FALSE(web_state()->HasWebUI());
  EXPECT_EQ(nullptr, web_state()->GetInterfaceBinderForMainFrame());
}

// Tests that a same-origin committed navigation preserves the WebUI capability.
TEST_F(WebStateImplMainFrameMojoCapabilityTest,
       PreservedOnSameOriginNavigation) {
  ASSERT_NO_FATAL_FAILURE(CreateInitialWebUI());
  WebState::InterfaceBinder* initial_binder =
      web_state()->GetInterfaceBinderForMainFrame();

  DispatchNavigationFinished(GURL("testwebui://host1/next"));
  EXPECT_TRUE(web_state()->HasWebUI());
  EXPECT_EQ(initial_binder, web_state()->GetInterfaceBinderForMainFrame());
}

// Tests that a same-document navigation preserves the WebUI capability.
TEST_F(WebStateImplMainFrameMojoCapabilityTest,
       PreservedOnSameDocumentNavigation) {
  ASSERT_NO_FATAL_FAILURE(CreateInitialWebUI());
  WebState::InterfaceBinder* initial_binder =
      web_state()->GetInterfaceBinderForMainFrame();

  DispatchNavigationFinished(GURL("testwebui://host1/next"));
  DispatchNavigationFinished(GURL("testwebui://host1/next#section"),
                             {.is_same_document = true});
  EXPECT_TRUE(web_state()->HasWebUI());
  EXPECT_EQ(initial_binder, web_state()->GetInterfaceBinderForMainFrame());
}

// Tests that a committed navigation with an error for the same origin revokes
// the WebUI capability.
TEST_F(WebStateImplMainFrameMojoCapabilityTest, RevokedOnNavigationError) {
  const GURL webui_url(kTestWebUIURL);
  ASSERT_NO_FATAL_FAILURE(CreateInitialWebUI(webui_url));

  DispatchNavigationFinished(
      webui_url, {.is_renderer_initiated = false,
                  .transition = ui::PAGE_TRANSITION_RELOAD,
                  .error = [NSError errorWithDomain:NSURLErrorDomain
                                               code:NSURLErrorTimedOut
                                           userInfo:nil]});
  EXPECT_FALSE(web_state()->HasWebUI());
  EXPECT_EQ(nullptr, web_state()->GetInterfaceBinderForMainFrame());
}

// Tests that a committed error page flagged via `SetLoadingErrorPage(true)`
// without an `NSError` revokes the WebUI capability.
TEST_F(WebStateImplMainFrameMojoCapabilityTest, RevokedOnLoadingErrorPage) {
  const GURL webui_url(kTestWebUIURL);
  ASSERT_NO_FATAL_FAILURE(CreateInitialWebUI(webui_url));

  DispatchNavigationFinished(webui_url,
                             {.is_loading_error_page = true,
                              .is_renderer_initiated = false,
                              .transition = ui::PAGE_TRANSITION_RELOAD});
  EXPECT_FALSE(web_state()->HasWebUI());
  EXPECT_EQ(nullptr, web_state()->GetInterfaceBinderForMainFrame());
}

// Tests that a committed opaque navigation (`about:blank`) revokes the WebUI
// capability.
TEST_F(WebStateImplMainFrameMojoCapabilityTest, RevokedOnOpaqueNavigation) {
  ASSERT_NO_FATAL_FAILURE(CreateInitialWebUI());

  DispatchNavigationFinished(GURL("about:blank"));
  EXPECT_FALSE(web_state()->HasWebUI());
  EXPECT_EQ(nullptr, web_state()->GetInterfaceBinderForMainFrame());
}

// Tests that a cross-origin committed navigation revokes the WebUI capability.
TEST_F(WebStateImplMainFrameMojoCapabilityTest,
       RevokedOnCrossOriginNavigation) {
  ASSERT_NO_FATAL_FAILURE(CreateInitialWebUI());

  DispatchNavigationFinished(GURL("https://evil.example/"));
  EXPECT_FALSE(web_state()->HasWebUI());
  EXPECT_EQ(nullptr, web_state()->GetInterfaceBinderForMainFrame());
}

// Tests that a back-forward commit to an error page file URL revokes the active
// WebUI capability and clears WebUI.
TEST_F(WebStateImplMainFrameMojoCapabilityTest, RevokedOnErrorPageFileURL) {
  const GURL webui_url(kTestWebUIURL);
  ASSERT_NO_FATAL_FAILURE(CreateInitialWebUI(webui_url));

  NSError* failing_error = [NSError
      errorWithDomain:NSURLErrorDomain
                 code:NSURLErrorTimedOut
             userInfo:@{
               NSURLErrorFailingURLErrorKey : net::NSURLWithGURL(webui_url),
             }];
  CRWErrorPageHelper* error_helper =
      [[CRWErrorPageHelper alloc] initWithError:failing_error];
  const GURL error_page_file_url =
      net::GURLWithNSURL(error_helper.errorPageFileURL);
  ASSERT_TRUE([CRWErrorPageHelper isErrorPageFileURL:error_page_file_url]);

  DispatchNavigationFinished(error_page_file_url,
                             {.is_renderer_initiated = false,
                              .transition = ui::PAGE_TRANSITION_FORWARD_BACK});
  EXPECT_FALSE(web_state()->HasWebUI());
  EXPECT_EQ(nullptr, web_state()->GetInterfaceBinderForMainFrame());
}

// Tests that committing to a different WebUI origin revokes the stale
// capability and clears WebUI.
TEST_F(WebStateImplMainFrameMojoCapabilityTest, RevokedOnDifferentWebUIOrigin) {
  ASSERT_NO_FATAL_FAILURE(CreateInitialWebUI());

  DispatchNavigationFinished(GURL("testwebui://host2/"));
  EXPECT_FALSE(web_state()->HasWebUI());
  EXPECT_EQ(nullptr, web_state()->GetInterfaceBinderForMainFrame());
}

}  // namespace web
