// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/login/login_handler.h"

#include <stddef.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/functional/callback.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "build/build_config.h"
#include "chrome/browser/ui/login/login_tab_helper.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "content/public/browser/login_delegate.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/mock_navigation_handle.h"
#include "net/base/auth.h"
#include "net/http/http_response_headers.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/scheme_host_port.h"

namespace {

const char kHttpUrl[] = "http://example.com/foo/bar";
const char kBasicAuthScheme[] = "Basic";
const char kFooRealm[] = "Foo";
const char kInsecureProxy[] = "Your connection to this site is not private";

enum TargetType { PROXY, SERVER };

const struct TestCase {
  const char* const request_url;
  struct {
    TargetType target_type;
    const char* const scheme;
    const char* const realm;
    const char* const challenger;
  } auth_info;
  struct {
    const char* const authority;
    const char* const explanation;
    const char* const signon_realm;
  } expected;
} kTestCases[]{
    // Insecure proxy
    {kHttpUrl,
     {PROXY, kBasicAuthScheme, kFooRealm, "http://example.com"},
     {"The proxy http://example.com", kInsecureProxy, "example.com:80/Foo"}},

    // Insecure proxy on non-standard port
    {kHttpUrl,
     {PROXY, kBasicAuthScheme, kFooRealm, "http://example.com:8009"},
     {"The proxy http://example.com:8009", kInsecureProxy,
      "example.com:8009/Foo"}},

    // Secure proxy
    {kHttpUrl,
     {PROXY, kBasicAuthScheme, kFooRealm, "https://example.com"},
     {"The proxy https://example.com", "", "example.com:443/Foo"}},

    // Secure proxy on non-standard port
    {kHttpUrl,
     {PROXY, kBasicAuthScheme, kFooRealm, "https://example.com:446"},
     {"The proxy https://example.com:446", "", "example.com:446/Foo"}},

    // localhost
    {kHttpUrl,
     {PROXY, kBasicAuthScheme, kFooRealm, "http://localhost:7323"},
     {"The proxy http://localhost:7323", "", "localhost:7323/Foo"}},

    // Secure server
    {"https://www.nowhere.org/dir/index.html",
     {SERVER, kBasicAuthScheme, kFooRealm, nullptr},
     {"https://www.nowhere.org", "", "https://www.nowhere.org/Foo"}},

    // URL uses default port.
    {"https://www.nowhere.org:443/dir/index.html",
     {SERVER, kBasicAuthScheme, kFooRealm, nullptr},
     {"https://www.nowhere.org", "", "https://www.nowhere.org/Foo"}},

    // URL uses non-default port.
    {"https://www.nowhere.org:8443/dir/index.html",
     {SERVER, kBasicAuthScheme, kFooRealm, nullptr},
     {"https://www.nowhere.org:8443", "", "https://www.nowhere.org:8443/Foo"}},

    // URL has no trailing slash.
    {"https://www.nowhere.org",
     {SERVER, kBasicAuthScheme, kFooRealm, nullptr},
     {"https://www.nowhere.org", "", "https://www.nowhere.org/Foo"}},

    // username:password
    {"https://foo:bar@www.nowhere.org/dir/index.html",
     {SERVER, kBasicAuthScheme, kFooRealm, nullptr},
     {"https://www.nowhere.org", "", "https://www.nowhere.org/Foo"}},

    // query
    {"https://www.nowhere.org/dir/index.html?id=965362",
     {SERVER, kBasicAuthScheme, kFooRealm, nullptr},
     {"https://www.nowhere.org", "", "https://www.nowhere.org/Foo"}},

    // reference
    {"https://www.nowhere.org/dir/index.html#toc",
     {SERVER, kBasicAuthScheme, kFooRealm, nullptr},
     {"https://www.nowhere.org", "", "https://www.nowhere.org/Foo"}},
};

std::u16string ExpectedAuthority(bool is_proxy, const char* prefix) {
  std::u16string str = base::ASCIIToUTF16(prefix);
  // Proxies and Android have additional surrounding text. Otherwise, only the
  // host URL is shown.
  bool extra_text = is_proxy;
#if BUILDFLAG(IS_ANDROID)
  extra_text = true;
#endif
  if (extra_text) {
    str += u" requires a username and password.";
  }

  return str;
}

class LoginHandlerWithWebContentsTest : public ChromeRenderViewHostTestHarness {
 public:
  LoginHandlerWithWebContentsTest() = default;

  LoginHandlerWithWebContentsTest(const LoginHandlerWithWebContentsTest&) =
      delete;
  LoginHandlerWithWebContentsTest& operator=(
      const LoginHandlerWithWebContentsTest&) = delete;

  ~LoginHandlerWithWebContentsTest() override = default;
};

// A LoginHandler that does not build any UI and optionally invokes callbacks
// during dialog lifecycle hooks.
class TestLoginHandler : public LoginHandler {
 public:
  TestLoginHandler(
      const net::AuthChallengeInfo& auth_info,
      content::WebContents* web_contents,
      content::LoginDelegate::LoginAuthRequiredCallback auth_required_callback,
      base::RepeatingClosure on_close_dialog = base::RepeatingClosure(),
      base::RepeatingClosure on_build_view = base::RepeatingClosure(),
      bool propagate_notifications = true)
      : LoginHandler(auth_info,
                     web_contents,
                     std::move(auth_required_callback)),
        on_close_dialog_(std::move(on_close_dialog)),
        on_build_view_(std::move(on_build_view)),
        propagate_notifications_(propagate_notifications) {}
  ~TestLoginHandler() override = default;

 protected:
  // LoginHandler:
  bool BuildViewImpl(const std::u16string& authority,
                     const std::u16string& explanation,
                     LoginModelData* login_model_data) override {
    if (on_build_view_) {
      on_build_view_.Run();
    }
    return true;
  }
  void CloseDialog() override {
    if (on_close_dialog_) {
      on_close_dialog_.Run();
    }
  }
  void NotifyAuthSupplied(std::u16string_view username,
                          std::u16string_view password) override {
    if (propagate_notifications_) {
      LoginHandler::NotifyAuthSupplied(username, password);
    }
  }
  void NotifyAuthCancelled() override {
    if (propagate_notifications_) {
      LoginHandler::NotifyAuthCancelled();
    }
  }

 private:
  base::RepeatingClosure on_close_dialog_;
  base::RepeatingClosure on_build_view_;
  bool propagate_notifications_;
};

// A LoginTabHelper that creates TestLoginHandlers and counts them.
class TestLoginTabHelper : public LoginTabHelper {
 public:
  explicit TestLoginTabHelper(
      content::WebContents* web_contents,
      base::RepeatingClosure on_build_view = base::RepeatingClosure())
      : LoginTabHelper(web_contents),
        on_build_view_(std::move(on_build_view)) {}
  ~TestLoginTabHelper() override = default;

  int handlers_created() const { return handlers_created_; }

 protected:
  // LoginTabHelper:
  std::unique_ptr<LoginHandler> CreateLoginHandler(
      const net::AuthChallengeInfo& auth_info,
      content::WebContents* web_contents,
      content::LoginDelegate::LoginAuthRequiredCallback auth_required_callback)
      override {
    ++handlers_created_;
    return std::make_unique<TestLoginHandler>(
        auth_info, web_contents, std::move(auth_required_callback),
        /*on_close_dialog=*/base::RepeatingClosure(), on_build_view_);
  }

 private:
  int handlers_created_ = 0;
  base::RepeatingClosure on_build_view_;
};

net::AuthChallengeInfo MakeAuthChallenge(const GURL& url,
                                         std::string_view realm = kFooRealm,
                                         bool is_proxy = false) {
  net::AuthChallengeInfo challenge;
  challenge.is_proxy = is_proxy;
  challenge.challenger = url::SchemeHostPort(url);
  challenge.scheme = kBasicAuthScheme;
  challenge.realm = std::string(realm);
  return challenge;
}

// Sets up `handle` as a navigation to `url` that received an HTTP 401 response
// with an auth challenge from the server at `url`.
void SetUpUnauthorizedResponse(content::MockNavigationHandle& handle,
                               const GURL& url) {
  handle.SetAuthChallengeInfo(MakeAuthChallenge(url));
  handle.set_response_headers(net::HttpResponseHeaders::TryToCreate(
      "HTTP/1.1 401 Unauthorized\r\n\r\n"));
}

}  // namespace

TEST(LoginHandlerTest, DialogStringsAndRealm) {
  for (const auto& test_case : kTestCases) {
    net::AuthChallengeInfo auth_info;
    GURL request_url(test_case.request_url);
    auth_info.is_proxy = test_case.auth_info.target_type == PROXY;
    auth_info.scheme = test_case.auth_info.scheme;
    auth_info.realm = test_case.auth_info.realm;
    auth_info.challenger = url::SchemeHostPort(
        test_case.auth_info.challenger ? GURL(test_case.auth_info.challenger)
                                       : request_url);

    SCOPED_TRACE(::testing::Message()
                 << "request_url:" << test_case.request_url
                 << " auth_info: { is_proxy:" << auth_info.is_proxy
                 << " scheme:'" << auth_info.scheme << "' realm:'"
                 << auth_info.realm << "' challenger:'"
                 << auth_info.challenger.Serialize() << "' }");
    std::u16string authority;
    std::u16string explanation;

    LoginHandler::GetDialogStrings(request_url, auth_info, &authority,
                                   &explanation);
    EXPECT_EQ(ExpectedAuthority(test_case.auth_info.target_type == PROXY,
                                test_case.expected.authority),
              authority);
    EXPECT_STREQ(test_case.expected.explanation,
                 base::UTF16ToASCII(explanation).c_str());

    EXPECT_STREQ(test_case.expected.signon_realm,
                 LoginHandler::GetSignonRealm(request_url, auth_info).c_str());
  }
}

// Tests that LoginTabHelper does not crash if
// WillProcessMainFrameUnauthorizedResponse() is called when there is no pending
// entry. Regression test for https://crbug.com/40653919.
TEST_F(LoginHandlerWithWebContentsTest, NoPendingEntryDoesNotCrash) {
  LoginTabHelper::CreateForWebContents(web_contents());
  LoginTabHelper* helper = LoginTabHelper::FromWebContents(web_contents());
  net::AuthChallengeInfo challenge;
  content::MockNavigationHandle handle;
  handle.SetAuthChallengeInfo(challenge);
  handle.set_global_request_id({network::OriginatingProcessId::browser(), 1});
  content::NavigationThrottle::ThrottleCheckResult result =
      helper->WillProcessMainFrameUnauthorizedResponse(&handle);
  EXPECT_EQ(content::NavigationThrottle::CANCEL, result.action());
}

// Tests that WillProcessMainFrameUnauthorizedResponse() cancels the navigation
// to show a login prompt when the auth challenge's challenger matches the
// navigation URL.
TEST_F(LoginHandlerWithWebContentsTest, MatchingChallengerCancelsForPrompt) {
  LoginTabHelper::CreateForWebContents(web_contents());
  LoginTabHelper* helper = LoginTabHelper::FromWebContents(web_contents());

  net::AuthChallengeInfo challenge;
  challenge.is_proxy = false;
  challenge.challenger = url::SchemeHostPort(GURL("https://requested.test"));

  content::MockNavigationHandle handle;
  handle.set_url(GURL("https://requested.test/page"));
  handle.SetAuthChallengeInfo(challenge);
  handle.set_global_request_id({network::OriginatingProcessId::browser(), 1});

  content::NavigationThrottle::ThrottleCheckResult result =
      helper->WillProcessMainFrameUnauthorizedResponse(&handle);
  EXPECT_EQ(content::NavigationThrottle::CANCEL, result.action());
}

// Tests that WillProcessMainFrameUnauthorizedResponse() does not cancel the
// navigation to show a login prompt when the auth challenge's challenger does
// not match the navigation URL. This can occur when a service worker responds
// to a navigation with a 401 response that it fetched from a different origin.
TEST_F(LoginHandlerWithWebContentsTest, MismatchedChallengerDoesNotShowPrompt) {
  LoginTabHelper::CreateForWebContents(web_contents());
  LoginTabHelper* helper = LoginTabHelper::FromWebContents(web_contents());

  net::AuthChallengeInfo challenge;
  challenge.is_proxy = false;
  challenge.challenger = url::SchemeHostPort(GURL("https://other.test"));

  content::MockNavigationHandle handle;
  handle.set_url(GURL("https://requested.test/page"));
  handle.SetAuthChallengeInfo(challenge);
  handle.set_global_request_id({network::OriginatingProcessId::browser(), 1});

  content::NavigationThrottle::ThrottleCheckResult result =
      helper->WillProcessMainFrameUnauthorizedResponse(&handle);
  EXPECT_EQ(content::NavigationThrottle::PROCEED, result.action());
}

// Tests that proxy authentication challenges are processed for prompts even
// when the proxy challenger host differs from the navigation URL.
TEST_F(LoginHandlerWithWebContentsTest, ProxyChallengerCancelsForPrompt) {
  LoginTabHelper::CreateForWebContents(web_contents());
  LoginTabHelper* helper = LoginTabHelper::FromWebContents(web_contents());

  net::AuthChallengeInfo challenge;
  challenge.is_proxy = true;
  challenge.challenger = url::SchemeHostPort(GURL("http://proxy.test:8080"));

  content::MockNavigationHandle handle;
  handle.set_url(GURL("https://requested.test/page"));
  handle.SetAuthChallengeInfo(challenge);
  handle.set_global_request_id({network::OriginatingProcessId::browser(), 1});

  content::NavigationThrottle::ThrottleCheckResult result =
      helper->WillProcessMainFrameUnauthorizedResponse(&handle);
  EXPECT_EQ(content::NavigationThrottle::CANCEL, result.action());
}

// Tests that DidFinishNavigation() does not show a login prompt for a
// navigation that received an auth challenge but finished without committing.
TEST_F(LoginHandlerWithWebContentsTest, NoPromptForUncommittedNavigation) {
  TestLoginTabHelper helper(web_contents());
  const GURL url("https://requested.test/page");

  testing::NiceMock<content::MockNavigationHandle> handle(url, main_rfh());
  SetUpUnauthorizedResponse(handle, url);
  handle.set_has_committed(false);

  helper.DidFinishNavigation(&handle);

  EXPECT_FALSE(helper.IsShowingPrompt());
  EXPECT_EQ(0, helper.handlers_created());
}

// Tests that DidFinishNavigation() shows a login prompt for a committed
// navigation that received an auth challenge.
TEST_F(LoginHandlerWithWebContentsTest, PromptForCommittedNavigation) {
  TestLoginTabHelper helper(web_contents());
  const GURL url("https://requested.test/page");

  testing::NiceMock<content::MockNavigationHandle> handle(url, main_rfh());
  SetUpUnauthorizedResponse(handle, url);
  handle.set_has_committed(true);

  helper.DidFinishNavigation(&handle);

  EXPECT_TRUE(helper.IsShowingPrompt());
  EXPECT_EQ(1, helper.handlers_created());
}

TEST(LoginHandlerTest, MakeInputForPasswordManager) {
  GURL request_url("https://requested.test/page");
  net::AuthChallengeInfo auth_info;
  auth_info.is_proxy = false;
  auth_info.challenger = url::SchemeHostPort(request_url);
  auth_info.scheme = "basic";
  auth_info.realm = "realm";

  password_manager::PasswordForm form =
      LoginHandler::MakeInputForPasswordManager(request_url, auth_info);
  EXPECT_EQ(form.url, GURL("https://requested.test"));
  EXPECT_EQ(form.scheme, password_manager::PasswordForm::Scheme::kBasic);
}

TEST_F(LoginHandlerWithWebContentsTest,
       CancelAuthWhenSiblingCloseDestroysHandler) {
  const GURL url("https://requested.test/page");
  const net::AuthChallengeInfo matching_challenge = MakeAuthChallenge(url);
  const net::AuthChallengeInfo other_challenge =
      MakeAuthChallenge(url, "OtherRealm");

  std::unique_ptr<content::WebContents> web_contents_2 =
      CreateTestWebContents();
  std::unique_ptr<content::WebContents> web_contents_3 =
      CreateTestWebContents();
  std::unique_ptr<content::WebContents> web_contents_other =
      CreateTestWebContents();

  int handler_1_close_count = 0;
  bool handler_1_callback_called = false;
  int handler_2_close_count = 0;
  bool handler_2_callback_called = false;
  int handler_3_close_count = 0;
  bool handler_3_callback_called = false;
  int handler_other_close_count = 0;
  bool handler_other_callback_called = false;
  std::optional<net::AuthCredentials> handler_2_credentials;
  std::optional<net::AuthCredentials> handler_3_credentials;

  std::unique_ptr<TestLoginHandler> handler_1;
  handler_1 = std::make_unique<TestLoginHandler>(
      matching_challenge, web_contents(),
      base::BindLambdaForTesting(
          [&](const std::optional<net::AuthCredentials>&) {
            handler_1_callback_called = true;
          }),
      base::BindLambdaForTesting([&]() { ++handler_1_close_count; }));
  // Disable recursive propagation on `handler_2` so `handler_3` is notified by
  // `handler_1`'s resumed loop after `handler_1` has been destroyed.
  auto handler_2 = std::make_unique<TestLoginHandler>(
      matching_challenge, web_contents_2.get(),
      base::BindLambdaForTesting(
          [&](const std::optional<net::AuthCredentials>& credentials) {
            handler_2_callback_called = true;
            handler_2_credentials = credentials;
          }),
      base::BindLambdaForTesting([&]() {
        ++handler_2_close_count;
        EXPECT_FALSE(handler_3_callback_called);
        handler_1.reset();
      }),
      /*on_build_view=*/base::RepeatingClosure(),
      /*propagate_notifications=*/false);
  auto handler_3 = std::make_unique<TestLoginHandler>(
      matching_challenge, web_contents_3.get(),
      base::BindLambdaForTesting(
          [&](const std::optional<net::AuthCredentials>& credentials) {
            handler_3_callback_called = true;
            handler_3_credentials = credentials;
          }),
      base::BindLambdaForTesting([&]() { ++handler_3_close_count; }));
  auto handler_other = std::make_unique<TestLoginHandler>(
      other_challenge, web_contents_other.get(),
      base::BindLambdaForTesting(
          [&](const std::optional<net::AuthCredentials>&) {
            handler_other_callback_called = true;
          }),
      base::BindLambdaForTesting([&]() { ++handler_other_close_count; }));

  handler_1->CancelAuth(/*notify_others=*/true);

  EXPECT_FALSE(handler_1);
  EXPECT_EQ(0, handler_1_close_count);
  EXPECT_FALSE(handler_1_callback_called);
  EXPECT_EQ(1, handler_2_close_count);
  EXPECT_TRUE(handler_2_callback_called);
  EXPECT_EQ(std::nullopt, handler_2_credentials);
  EXPECT_EQ(1, handler_3_close_count);
  EXPECT_TRUE(handler_3_callback_called);
  EXPECT_EQ(std::nullopt, handler_3_credentials);
  EXPECT_EQ(0, handler_other_close_count);
  EXPECT_FALSE(handler_other_callback_called);
}

TEST_F(LoginHandlerWithWebContentsTest,
       SetAuthWhenSiblingCloseDestroysHandlerAndBuffers) {
  const GURL url("https://requested.test/page");
  const net::AuthChallengeInfo matching_challenge = MakeAuthChallenge(url);
  const net::AuthChallengeInfo other_challenge =
      MakeAuthChallenge(url, "OtherRealm");

  std::unique_ptr<content::WebContents> web_contents_2 =
      CreateTestWebContents();
  std::unique_ptr<content::WebContents> web_contents_3 =
      CreateTestWebContents();
  std::unique_ptr<content::WebContents> web_contents_other =
      CreateTestWebContents();

  // Use strings longer than small-string optimization capacity so freeing the
  // backing heap buffers would invalidate raw string_views.
  const std::u16string kExpectedUser(64, u'u');
  const std::u16string kExpectedPass(64, u'p');
  auto username = std::make_unique<std::u16string>(kExpectedUser);
  auto password = std::make_unique<std::u16string>(kExpectedPass);

  int handler_1_close_count = 0;
  bool handler_1_callback_called = false;
  int handler_2_close_count = 0;
  int handler_3_close_count = 0;
  int handler_other_close_count = 0;
  bool handler_other_callback_called = false;
  std::optional<net::AuthCredentials> handler_2_credentials;
  std::optional<net::AuthCredentials> handler_3_credentials;

  std::unique_ptr<TestLoginHandler> handler_1;
  handler_1 = std::make_unique<TestLoginHandler>(
      matching_challenge, web_contents(),
      base::BindLambdaForTesting(
          [&](const std::optional<net::AuthCredentials>&) {
            handler_1_callback_called = true;
          }),
      base::BindLambdaForTesting([&]() { ++handler_1_close_count; }));
  // Disable recursive propagation on `handler_2` so `handler_3` is notified by
  // `handler_1`'s resumed loop after `handler_1` and the caller's credential
  // string buffers have been destroyed.
  auto handler_2 = std::make_unique<TestLoginHandler>(
      matching_challenge, web_contents_2.get(),
      base::BindLambdaForTesting(
          [&](const std::optional<net::AuthCredentials>& credentials) {
            handler_2_credentials = credentials;
          }),
      base::BindLambdaForTesting([&]() {
        ++handler_2_close_count;
        EXPECT_FALSE(handler_3_credentials.has_value());
        handler_1.reset();
        username->assign(64, u'x');
        password->assign(64, u'y');
        username.reset();
        password.reset();
      }),
      /*on_build_view=*/base::RepeatingClosure(),
      /*propagate_notifications=*/false);
  auto handler_3 = std::make_unique<TestLoginHandler>(
      matching_challenge, web_contents_3.get(),
      base::BindLambdaForTesting(
          [&](const std::optional<net::AuthCredentials>& credentials) {
            handler_3_credentials = credentials;
          }),
      base::BindLambdaForTesting([&]() { ++handler_3_close_count; }));
  auto handler_other = std::make_unique<TestLoginHandler>(
      other_challenge, web_contents_other.get(),
      base::BindLambdaForTesting(
          [&](const std::optional<net::AuthCredentials>&) {
            handler_other_callback_called = true;
          }),
      base::BindLambdaForTesting([&]() { ++handler_other_close_count; }));

  handler_1->SetAuth(*username, *password);

  EXPECT_FALSE(handler_1);
  EXPECT_EQ(0, handler_1_close_count);
  EXPECT_FALSE(handler_1_callback_called);
  EXPECT_EQ(1, handler_2_close_count);
  ASSERT_TRUE(handler_2_credentials.has_value());
  EXPECT_EQ(kExpectedUser, handler_2_credentials->username());
  EXPECT_EQ(kExpectedPass, handler_2_credentials->password());
  EXPECT_EQ(1, handler_3_close_count);
  ASSERT_TRUE(handler_3_credentials.has_value());
  EXPECT_EQ(kExpectedUser, handler_3_credentials->username());
  EXPECT_EQ(kExpectedPass, handler_3_credentials->password());
  EXPECT_EQ(0, handler_other_close_count);
  EXPECT_FALSE(handler_other_callback_called);
}

TEST_F(LoginHandlerWithWebContentsTest,
       AuthCallbacksNotRunWhenOwnCloseDialogDestroysHandler) {
  const net::AuthChallengeInfo challenge =
      MakeAuthChallenge(GURL("https://requested.test/page"));

  {
    int close_count = 0;
    bool callback_called = false;
    std::unique_ptr<TestLoginHandler> handler;
    handler = std::make_unique<TestLoginHandler>(
        challenge, web_contents(),
        base::BindLambdaForTesting(
            [&](const std::optional<net::AuthCredentials>&) {
              callback_called = true;
            }),
        base::BindLambdaForTesting([&]() {
          ++close_count;
          handler.reset();
        }));
    handler->CancelAuth(/*notify_others=*/false);
    EXPECT_FALSE(handler);
    EXPECT_EQ(1, close_count);
    EXPECT_FALSE(callback_called);
  }

  {
    int close_count = 0;
    bool callback_called = false;
    std::unique_ptr<TestLoginHandler> handler;
    handler = std::make_unique<TestLoginHandler>(
        challenge, web_contents(),
        base::BindLambdaForTesting(
            [&](const std::optional<net::AuthCredentials>&) {
              callback_called = true;
            }),
        base::BindLambdaForTesting([&]() {
          ++close_count;
          handler.reset();
        }));
    handler->SetAuth(u"sample_user", u"sample_pass");
    EXPECT_FALSE(handler);
    EXPECT_EQ(1, close_count);
    EXPECT_FALSE(callback_called);
  }
}

TEST_F(LoginHandlerWithWebContentsTest,
       LoginTabHelperDidStartNavigationDuringCancelAuth) {
  TestLoginTabHelper helper(web_contents());
  const GURL url("https://requested.test/page");

  testing::NiceMock<content::MockNavigationHandle> finish_handle(url,
                                                                 main_rfh());
  SetUpUnauthorizedResponse(finish_handle, url);
  finish_handle.set_has_committed(true);
  helper.DidFinishNavigation(&finish_handle);
  ASSERT_TRUE(helper.IsShowingPrompt());
  ASSERT_EQ(1u, LoginHandler::GetAllLoginHandlersForTest().size());
  LoginHandler* helper_handler =
      LoginHandler::GetAllLoginHandlersForTest().front();

  int other_callback_count = 0;
  auto other_handler = std::make_unique<TestLoginHandler>(
      MakeAuthChallenge(url), web_contents(),
      base::BindLambdaForTesting(
          [&](const std::optional<net::AuthCredentials>& creds) {
            EXPECT_FALSE(creds.has_value());
            ++other_callback_count;
          }),
      base::BindLambdaForTesting([&]() {
        testing::NiceMock<content::MockNavigationHandle> start_handle(
            url, main_rfh());
        start_handle.set_is_same_document(false);
        helper.DidStartNavigation(&start_handle);
      }));

  helper_handler->CancelAuth(/*notify_others=*/true);

  EXPECT_FALSE(helper.IsShowingPrompt());
  EXPECT_EQ(1, other_callback_count);
}

TEST_F(LoginHandlerWithWebContentsTest,
       ShowLoginPromptDestroyingWebContentsDoesNotCrash) {
  const GURL url("https://requested.test/page");
  const GURL proxy_url("http://proxy.test:8080");

  bool build_view_ran = false;
  auto owned_helper = std::make_unique<TestLoginTabHelper>(
      web_contents(), base::BindLambdaForTesting([&]() {
        build_view_ran = true;
        DeleteContents();
      }));
  TestLoginTabHelper* helper = owned_helper.get();
  web_contents()->SetUserData(LoginTabHelper::UserDataKey(),
                              std::move(owned_helper));

  testing::NiceMock<content::MockNavigationHandle> handle(url, main_rfh());
  handle.SetAuthChallengeInfo(
      MakeAuthChallenge(proxy_url, kFooRealm, /*is_proxy=*/true));
  handle.set_response_headers(net::HttpResponseHeaders::TryToCreate(
      "HTTP/1.1 407 Proxy Authentication Required\r\n\r\n"));
  handle.set_has_committed(true);

  helper->DidFinishNavigation(&handle);

  EXPECT_TRUE(build_view_ran);
  EXPECT_EQ(nullptr, web_contents());
  EXPECT_TRUE(LoginHandler::GetAllLoginHandlersForTest().empty());
}

TEST_F(LoginHandlerWithWebContentsTest,
       NotifyOtherHandlersContinuesWhenSourceWebContentsDestroyed) {
  const net::AuthChallengeInfo challenge =
      MakeAuthChallenge(GURL("https://requested.test/page"));

  std::unique_ptr<content::WebContents> web_contents_1 =
      CreateTestWebContents();
  std::unique_ptr<content::WebContents> web_contents_2 =
      CreateTestWebContents();
  std::unique_ptr<content::WebContents> web_contents_3 =
      CreateTestWebContents();

  bool handler_1_callback_called = false;
  bool handler_2_callback_called = false;
  bool handler_3_callback_called = false;

  std::unique_ptr<TestLoginHandler> handler_1;
  handler_1 = std::make_unique<TestLoginHandler>(
      challenge, web_contents_1.get(),
      base::BindLambdaForTesting(
          [&](const std::optional<net::AuthCredentials>&) {
            handler_1_callback_called = true;
          }));
  auto handler_2 = std::make_unique<TestLoginHandler>(
      challenge, web_contents_2.get(),
      base::BindLambdaForTesting(
          [&](const std::optional<net::AuthCredentials>&) {
            handler_2_callback_called = true;
          }),
      base::BindLambdaForTesting([&]() {
        EXPECT_FALSE(handler_3_callback_called);
        handler_1.reset();
        web_contents_1.reset();
      }),
      /*on_build_view=*/base::RepeatingClosure(),
      /*propagate_notifications=*/false);
  auto handler_3 = std::make_unique<TestLoginHandler>(
      challenge, web_contents_3.get(),
      base::BindLambdaForTesting(
          [&](const std::optional<net::AuthCredentials>&) {
            handler_3_callback_called = true;
          }));

  handler_1->CancelAuth(/*notify_others=*/true);

  EXPECT_FALSE(handler_1);
  EXPECT_FALSE(web_contents_1);
  EXPECT_FALSE(handler_1_callback_called);
  EXPECT_TRUE(handler_2_callback_called);
  // `handler_3` is still notified even though the source handler and its
  // WebContents were destroyed while `handler_2` was being notified.
  EXPECT_TRUE(handler_3_callback_called);
}

TEST_F(LoginHandlerWithWebContentsTest,
       PrepareForDestructionPreventsReentrancyDuringDestructor) {
  class DestructorClosingLoginHandler final : public TestLoginHandler {
   public:
    using TestLoginHandler::TestLoginHandler;
    ~DestructorClosingLoginHandler() override {
      PrepareForDestruction();
      CloseDialog();
    }
  };

  const net::AuthChallengeInfo challenge =
      MakeAuthChallenge(GURL("https://requested.test/page"));
  std::unique_ptr<content::WebContents> web_contents_2 =
      CreateTestWebContents();

  int handler_1_close_count = 0;
  bool handler_1_callback_called = false;
  int handler_2_close_count = 0;
  bool handler_2_callback_called = false;

  auto handler_2 = std::make_unique<TestLoginHandler>(
      challenge, web_contents_2.get(),
      base::BindLambdaForTesting(
          [&](const std::optional<net::AuthCredentials>& creds) {
            EXPECT_FALSE(creds.has_value());
            handler_2_callback_called = true;
          }),
      base::BindLambdaForTesting([&]() { ++handler_2_close_count; }));
  auto handler_1 = std::make_unique<DestructorClosingLoginHandler>(
      challenge, web_contents(),
      base::BindLambdaForTesting(
          [&](const std::optional<net::AuthCredentials>&) {
            handler_1_callback_called = true;
          }),
      base::BindLambdaForTesting([&]() {
        ++handler_1_close_count;
        handler_2->CancelAuth(/*notify_others=*/true);
      }));

  handler_1.reset();

  EXPECT_EQ(1, handler_1_close_count);
  EXPECT_FALSE(handler_1_callback_called);
  EXPECT_EQ(1, handler_2_close_count);
  EXPECT_TRUE(handler_2_callback_called);
}

TEST_F(LoginHandlerWithWebContentsTest,
       NormalSetAuthAndCancelAuthNotifyMatchingHandlers) {
  const GURL url("https://requested.test/page");
  const net::AuthChallengeInfo matching_challenge = MakeAuthChallenge(url);
  const net::AuthChallengeInfo other_challenge =
      MakeAuthChallenge(url, "OtherRealm");

  // Positive path for SetAuth().
  {
    int h1_close_count = 0;
    int h2_close_count = 0;
    int unrelated_close_count = 0;
    std::optional<net::AuthCredentials> h1_creds;
    std::optional<net::AuthCredentials> h2_creds;
    bool unrelated_callback_called = false;

    auto h1 = std::make_unique<TestLoginHandler>(
        matching_challenge, web_contents(),
        base::BindLambdaForTesting(
            [&](const std::optional<net::AuthCredentials>& creds) {
              h1_creds = creds;
            }),
        base::BindLambdaForTesting([&]() { ++h1_close_count; }));
    auto h2 = std::make_unique<TestLoginHandler>(
        matching_challenge, web_contents(),
        base::BindLambdaForTesting(
            [&](const std::optional<net::AuthCredentials>& creds) {
              h2_creds = creds;
            }),
        base::BindLambdaForTesting([&]() { ++h2_close_count; }));
    auto unrelated = std::make_unique<TestLoginHandler>(
        other_challenge, web_contents(),
        base::BindLambdaForTesting(
            [&](const std::optional<net::AuthCredentials>&) {
              unrelated_callback_called = true;
            }),
        base::BindLambdaForTesting([&]() { ++unrelated_close_count; }));

    h1->SetAuth(u"sample_user", u"sample_pass");

    EXPECT_EQ(1, h1_close_count);
    EXPECT_EQ(1, h2_close_count);
    EXPECT_EQ(0, unrelated_close_count);
    EXPECT_FALSE(unrelated_callback_called);
    ASSERT_TRUE(h1_creds.has_value());
    EXPECT_EQ(u"sample_user", h1_creds->username());
    EXPECT_EQ(u"sample_pass", h1_creds->password());
    ASSERT_TRUE(h2_creds.has_value());
    EXPECT_EQ(u"sample_user", h2_creds->username());
    EXPECT_EQ(u"sample_pass", h2_creds->password());
  }

  // Positive path for CancelAuth(/*notify_others=*/true).
  {
    int h1_close_count = 0;
    int h2_close_count = 0;
    int unrelated_close_count = 0;
    bool h1_callback_called = false;
    bool h2_callback_called = false;
    bool unrelated_callback_called = false;

    auto h1 = std::make_unique<TestLoginHandler>(
        matching_challenge, web_contents(),
        base::BindLambdaForTesting(
            [&](const std::optional<net::AuthCredentials>& creds) {
              EXPECT_FALSE(creds.has_value());
              h1_callback_called = true;
            }),
        base::BindLambdaForTesting([&]() { ++h1_close_count; }));
    auto h2 = std::make_unique<TestLoginHandler>(
        matching_challenge, web_contents(),
        base::BindLambdaForTesting(
            [&](const std::optional<net::AuthCredentials>& creds) {
              EXPECT_FALSE(creds.has_value());
              h2_callback_called = true;
            }),
        base::BindLambdaForTesting([&]() { ++h2_close_count; }));
    auto unrelated = std::make_unique<TestLoginHandler>(
        other_challenge, web_contents(),
        base::BindLambdaForTesting(
            [&](const std::optional<net::AuthCredentials>&) {
              unrelated_callback_called = true;
            }),
        base::BindLambdaForTesting([&]() { ++unrelated_close_count; }));

    h1->CancelAuth(/*notify_others=*/true);

    EXPECT_EQ(1, h1_close_count);
    EXPECT_EQ(1, h2_close_count);
    EXPECT_TRUE(h1_callback_called);
    EXPECT_TRUE(h2_callback_called);
    EXPECT_EQ(0, unrelated_close_count);
    EXPECT_FALSE(unrelated_callback_called);
  }

  // Positive path for CancelAuth(/*notify_others=*/false).
  {
    int h1_close_count = 0;
    int h2_close_count = 0;
    bool h1_callback_called = false;
    bool h2_callback_called = false;

    auto h1 = std::make_unique<TestLoginHandler>(
        matching_challenge, web_contents(),
        base::BindLambdaForTesting(
            [&](const std::optional<net::AuthCredentials>& creds) {
              EXPECT_FALSE(creds.has_value());
              h1_callback_called = true;
            }),
        base::BindLambdaForTesting([&]() { ++h1_close_count; }));
    auto h2 = std::make_unique<TestLoginHandler>(
        matching_challenge, web_contents(),
        base::BindLambdaForTesting(
            [&](const std::optional<net::AuthCredentials>&) {
              h2_callback_called = true;
            }),
        base::BindLambdaForTesting([&]() { ++h2_close_count; }));

    h1->CancelAuth(/*notify_others=*/false);

    EXPECT_EQ(1, h1_close_count);
    EXPECT_TRUE(h1_callback_called);
    EXPECT_EQ(0, h2_close_count);
    EXPECT_FALSE(h2_callback_called);
  }
}
