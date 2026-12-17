// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/glic_guest_navigation_throttle.h"

#include <atomic>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/synchronization/lock.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/host/glic_web_contents_manager_impl.h"
#include "chrome/browser/glic/host/guest_util.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/glic/test_support/glic_test_tab_added_waiter.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_switches.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/base/url_util.h"
#include "net/dns/mock_host_resolver.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "services/network/public/cpp/network_switches.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace glic {
namespace {

struct AtomicCounter : public base::RefCountedThreadSafe<AtomicCounter> {
  std::atomic<int> count{0};

 private:
  friend class base::RefCountedThreadSafe<AtomicCounter>;
  ~AtomicCounter() = default;
};

std::unique_ptr<net::test_server::HttpResponse> MakeRedirectResponse(
    const GURL& target_url) {
  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_code(net::HTTP_FOUND);
  response->AddCustomHeader("Location", target_url.spec());
  return response;
}

std::unique_ptr<net::test_server::HttpResponse>
MakeMinimalGlicClientResponse() {
  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_code(net::HTTP_OK);
  response->set_content_type("text/html");
  response->set_content(
      "<!DOCTYPE html><html><body>"
      "<script type=\"module\" src=\"/glic/browser_tests/minimal_client.js\">"
      "</script></body></html>");
  return response;
}

std::unique_ptr<net::test_server::HttpResponse> MakeHtmlResponse(
    std::string_view html) {
  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_code(net::HTTP_OK);
  response->set_content_type("text/html");
  response->set_content(html);
  return response;
}

class GlicGuestNavigationThrottleBrowserTest : public GlicBrowserTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    GlicBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch(::switches::kGlicSkipReloadAfterNavigation);
  }

  void SetUpOnMainThread() override {
    GlicBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("b.com", "127.0.0.1");
    SetFRECompletion(GetProfile(), prefs::FreStatus::kCompleted);
  }
};

// A subframe in the guest cannot move an off-allowlist origin into the guest's
// main frame by navigating it to about:blank. Such a navigation commits without
// a URL loader and would inherit the subframe's origin; the throttle cancels
// it via WillCommitWithoutUrlLoader.
IN_PROC_BROWSER_TEST_F(GlicGuestNavigationThrottleBrowserTest,
                       CancelsAboutBlankMainFrameNavigationFromSubframe) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));

  content::WebContents* guest_contents = instance->host().web_client_contents();
  ASSERT_TRUE(guest_contents);

  GURL initial_guest_url = guest_contents->GetLastCommittedURL();
  url::Origin initial_guest_origin =
      guest_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin();

  GURL subframe_url = embedded_https_test_server().GetURL(
      "b.com", "/glic/browser_tests/minimal_client.html");

  // Embed an off-allowlist cross-origin subframe in the guest.
  ASSERT_TRUE(
      content::ExecJs(guest_contents, content::JsReplace(R"js(
    new Promise((resolve) => {
      const f = document.createElement('iframe');
      f.src = $1;
      f.onload = () => resolve(true);
      document.body.appendChild(f);
    })
  )js",
                                                         subframe_url)));

  content::RenderFrameHost* subframe =
      content::ChildFrameAt(guest_contents->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(subframe);
  ASSERT_EQ(url::Origin::Create(subframe_url),
            subframe->GetLastCommittedOrigin());

  // The subframe navigates the main frame to about:blank. The throttle cancels
  // it, so the main frame stays on the allowlisted origin.
  content::TestNavigationManager nav_manager(guest_contents,
                                             GURL("about:blank"));
  ASSERT_TRUE(content::ExecJs(subframe, "top.location.href = 'about:blank';"));
  ASSERT_TRUE(nav_manager.WaitForNavigationFinished());
  EXPECT_FALSE(nav_manager.was_committed());
  EXPECT_EQ(initial_guest_url, guest_contents->GetLastCommittedURL());
  EXPECT_EQ(initial_guest_origin,
            guest_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin());
  EXPECT_TRUE(instance->host().IsWebClientConnected());
}

// Same-document navigations in the guest main frame commit without a URL loader
// and should proceed normally.
IN_PROC_BROWSER_TEST_F(GlicGuestNavigationThrottleBrowserTest,
                       AllowsSameDocumentNavigation) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));

  content::WebContents* guest_contents = instance->host().web_client_contents();
  ASSERT_TRUE(guest_contents);

  url::Origin initial_origin =
      guest_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin();

  ASSERT_TRUE(content::ExecJs(guest_contents,
                              "window.location.hash = '#test-section';"));
  EXPECT_TRUE(content::WaitForLoadStop(guest_contents));

  EXPECT_TRUE(
      guest_contents->GetLastCommittedURL().spec().ends_with("#test-section"));
  EXPECT_EQ(initial_origin,
            guest_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin());
  EXPECT_TRUE(instance->host().IsWebClientConnected());
}

class GlicGeicRequestHandlerBrowserTestBase : public GlicBrowserTest {
 public:
  using RequestHandler =
      base::RepeatingCallback<std::unique_ptr<net::test_server::HttpResponse>(
          const GURL& url)>;

  GlicGeicRequestHandlerBrowserTestBase(
      std::string guest_url,
      std::vector<std::string> mapped_hostnames)
      : mapped_hostnames_(std::move(mapped_hostnames)) {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {{features::kGeic, {{features::kGeicGuestURL.name, guest_url}}},
         // Disable background warming backfill so request-counting tests
         // observe only the active guest navigation.
         {features::kGlicWebContentsWarming,
          {{features::kGlicWebContentsWarmingDelay.name, "7d"}}}},
        /*disabled_features=*/{});
    std::vector<std::string> cert_hostnames = mapped_hostnames_;
    cert_hostnames.emplace_back("127.0.0.1");
    embedded_https_test_server().SetCertHostnames(cert_hostnames);
    embedded_https_test_server().RegisterRequestHandler(base::BindRepeating(
        &GlicGeicRequestHandlerBrowserTestBase::HandleRequest,
        // Safe because BrowserTestBase::TearDown() shuts down
        // embedded_https_test_server() before this fixture is destroyed.
        base::Unretained(this)));
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    GlicBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch(::switches::kGlicSkipReloadAfterNavigation);
    const int port = embedded_https_test_server().port();
    std::vector<std::string> rules;
    rules.reserve(mapped_hostnames_.size());
    for (const std::string& host : mapped_hostnames_) {
      rules.push_back(
          base::StringPrintf("MAP %s 127.0.0.1:%d", host.c_str(), port));
    }
    command_line->AppendSwitchASCII(network::switches::kHostResolverRules,
                                    base::JoinString(rules, ", "));
  }

  void TearDownOnMainThread() override {
    SetRequestHandler(RequestHandler());
    GlicBrowserTest::TearDownOnMainThread();
  }

  void SetRequestHandler(RequestHandler handler) {
    base::AutoLock lock(lock_);
    request_handler_ = std::move(handler);
  }

 private:
  std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
      const net::test_server::HttpRequest& request) {
    RequestHandler handler;
    {
      base::AutoLock lock(lock_);
      handler = request_handler_;
    }
    if (!handler) {
      return nullptr;
    }
    auto host_it = request.headers.find("Host");
    const GURL url =
        (host_it != request.headers.end() && !host_it->second.empty())
            ? GURL(base::StrCat(
                  {"https://", host_it->second, request.relative_url}))
            : request.GetURL();
    return handler.Run(url);
  }

  std::vector<std::string> mapped_hostnames_;
  base::Lock lock_;
  RequestHandler request_handler_ GUARDED_BY(lock_);
  base::test::ScopedFeatureList scoped_feature_list_;
};

class GlicGeicGuestNavigationThrottleBrowserTest
    : public GlicGeicRequestHandlerBrowserTestBase {
 public:
  GlicGeicGuestNavigationThrottleBrowserTest()
      : GlicGeicRequestHandlerBrowserTestBase(
            "https://vertexaisearch.cloud.google/side-panel?configId=test",
            {"vertexaisearch.cloud.google", "auth.cloud.google",
             "accounts.google.com", "idp.example.com", "evil.example.com"}) {}
};

// Verifies Case 2a: `/side-panel` -> `302 auth.cloud.google/select-session` ->
// `302 /auth/setocookie` -> `302 /side-panel?csesidx=1` -> `200 OK` commits
// cleanly inside `PrivilegedWebContents`.
IN_PROC_BROWSER_TEST_F(GlicGeicGuestNavigationThrottleBrowserTest,
                       AllowsSilentWorkforceAuthPortal302ChainWhenSignedIn) {
  SetRequestHandler(base::BindRepeating(
      [](const GURL& url) -> std::unique_ptr<net::test_server::HttpResponse> {
        if (url.host() == "vertexaisearch.cloud.google" &&
            url.path() == "/side-panel" &&
            url.query().find("csesidx=") == std::string::npos) {
          return MakeRedirectResponse(
              GURL("https://auth.cloud.google/select-session?continueUrl="
                   "https%3A%2F%2Fvertexaisearch.cloud.google%2Fside-panel"));
        }
        if (url.host() == "auth.cloud.google" &&
            url.path() == "/select-session") {
          return MakeRedirectResponse(
              GURL("https://vertexaisearch.cloud.google/auth/setocookie?oct=1&"
                   "continueUrl=https%3A%2F%2Fvertexaisearch.cloud.google"
                   "%2Fside-panel%3FconfigId%3Dtest%26csesidx%3D1"));
        }
        if (url.host() == "vertexaisearch.cloud.google" &&
            url.path() == "/auth/setocookie") {
          return MakeRedirectResponse(
              GURL("https://vertexaisearch.cloud.google/side-panel?"
                   "configId=test&csesidx=1&hl=en"));
        }
        if (url.host() == "vertexaisearch.cloud.google" &&
            url.path() == "/side-panel" &&
            url.query().find("csesidx=1") != std::string::npos) {
          return MakeMinimalGlicClientResponse();
        }
        return nullptr;
      }));

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));

  content::WebContents* guest_contents = instance->host().web_client_contents();
  ASSERT_TRUE(guest_contents);
  EXPECT_EQ(guest_contents->GetLastCommittedURL(),
            GURL("https://vertexaisearch.cloud.google/side-panel?"
                 "configId=test&csesidx=1&hl=en"));
  EXPECT_TRUE(instance->host().IsWebClientConnected());
}

// Verifies Case 2b & 2c: silent 302 hops through `/refreshcookies` and
// `/submit` on the paired Workforce Auth Portal origin proceed cleanly.
IN_PROC_BROWSER_TEST_F(GlicGeicGuestNavigationThrottleBrowserTest,
                       AllowsSilentRefreshCookiesAndSubmit302Chains) {
  auto make_handler = [](std::string auth_hop_path) {
    return base::BindRepeating(
        [](const std::string& hop_path,
           const GURL& url) -> std::unique_ptr<net::test_server::HttpResponse> {
          if (url.host() == "vertexaisearch.cloud.google" &&
              url.path() == "/side-panel" &&
              url.query().find("csesidx=") == std::string::npos) {
            return MakeRedirectResponse(
                GURL("https://auth.cloud.google" + hop_path +
                     "?continueUrl=https%3A%2F%2Fvertexaisearch.cloud."
                     "google%2Fside-panel"));
          }
          if (url.host() == "auth.cloud.google" &&
              (url.path() == "/refreshcookies" || url.path() == "/submit")) {
            return MakeRedirectResponse(
                GURL("https://vertexaisearch.cloud.google/side-panel?"
                     "configId=test&csesidx=1&hl=en"));
          }
          if (url.host() == "vertexaisearch.cloud.google" &&
              url.path() == "/side-panel" &&
              url.query().find("csesidx=1") != std::string::npos) {
            return MakeMinimalGlicClientResponse();
          }
          return nullptr;
        },
        std::move(auth_hop_path));
  };
  SetRequestHandler(make_handler("/refreshcookies"));

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));

  // Now test a `/submit` bounce on reload.
  SetRequestHandler(make_handler("/submit"));
  content::WebContents* guest_contents = instance->host().web_client_contents();
  ASSERT_TRUE(guest_contents);
  ASSERT_TRUE(content::NavigateToURL(
      guest_contents,
      GURL("https://vertexaisearch.cloud.google/side-panel?configId=test"),
      GURL("https://vertexaisearch.cloud.google/side-panel?"
           "configId=test&csesidx=1&hl=en")));
  ASSERT_OK(WaitForGlicClient(instance));
}

// Verifies Case 3c: When `/select-session` on `auth.cloud.google` returns a
// terminal `200 OK` HTML response (e.g. 0 or >=2 sessions),
// `WillProcessResponse()` cancels the navigation before commit and transitions
// the overlay to `ErrorPanelType::kSignIn`.
IN_PROC_BROWSER_TEST_F(
    GlicGeicGuestNavigationThrottleBrowserTest,
    CancelsTerminal200OkOnWorkforceAuthPortalAndShowsSignInOverlay) {
  SetRequestHandler(base::BindRepeating(
      [](const GURL& url) -> std::unique_ptr<net::test_server::HttpResponse> {
        if (url.host() == "vertexaisearch.cloud.google" &&
            url.path() == "/side-panel") {
          return MakeRedirectResponse(
              GURL("https://auth.cloud.google/select-session?continueUrl="
                   "https%3A%2F%2Fvertexaisearch.cloud.google%2Fside-panel"));
        }
        if (url.host() == "auth.cloud.google" &&
            url.path() == "/select-session") {
          return MakeHtmlResponse("<html><body>Choose a session</body></html>");
        }
        return nullptr;
      }));

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForErrorPanelType(mojom::ErrorPanelType::kSignIn, instance));
  ASSERT_OK(WaitForDisplayState(
      GlicWebContentsManagerImpl::DisplayState::kShowingOverlay, instance));

  // Verify no document from `auth.cloud.google` ever committed in the guest.
  content::WebContents* guest_contents = instance->host().web_client_contents();
  ASSERT_TRUE(guest_contents);
  EXPECT_NE(guest_contents->GetLastCommittedURL().host(), "auth.cloud.google");
}

// Verifies Case 3a: Redirecting to `/signin/...` on `auth.cloud.google` is
// cancelled in `WillRedirectRequest()` and transitions the overlay to
// `ErrorPanelType::kSignIn`.
IN_PROC_BROWSER_TEST_F(GlicGeicGuestNavigationThrottleBrowserTest,
                       CancelsInteractiveSignInPathOnWorkforceAuthPortal) {
  SetRequestHandler(base::BindRepeating(
      [](const GURL& url) -> std::unique_ptr<net::test_server::HttpResponse> {
        if (url.host() == "vertexaisearch.cloud.google" &&
            url.path() == "/side-panel") {
          return MakeRedirectResponse(
              GURL("https://auth.cloud.google/signin/locations/global/"
                   "workforcePools/pool-1/providers/idp-1?continueUrl="
                   "https%3A%2F%2Fvertexaisearch.cloud.google%2Fside-panel"));
        }
        return nullptr;
      }));

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForErrorPanelType(mojom::ErrorPanelType::kSignIn, instance));
  ASSERT_OK(WaitForDisplayState(
      GlicWebContentsManagerImpl::DisplayState::kShowingOverlay, instance));
}

// Verifies Case 3b: A `302` redirect from `auth.cloud.google` to an external
// 3P IdP (`https://idp.example.com/authorize`) is classified as
// `kSignInRequired` (`ErrorPanelType::kSignIn`), whereas a direct redirect from
// `/side-panel` to an arbitrary off-allowlist origin
// (`https://evil.example.com`) without visiting the Workforce Auth Portal is
// classified as `kOriginBlocked`
// (`ErrorPanelType::kError`, `ClientLoadErrorReason::kGuestOriginBlocked`).
IN_PROC_BROWSER_TEST_F(
    GlicGeicGuestNavigationThrottleBrowserTest,
    CancelsExternal3pIdpRedirectAfterWorkforceAuthPortalAsSignInRequired) {
  auto make_handler = [](bool redirect_via_auth_portal) {
    return base::BindRepeating(
        [](bool via_auth_portal,
           const GURL& url) -> std::unique_ptr<net::test_server::HttpResponse> {
          if (url.host() == "vertexaisearch.cloud.google" &&
              url.path() == "/side-panel") {
            if (via_auth_portal) {
              return MakeRedirectResponse(GURL(
                  "https://auth.cloud.google/select-session?continueUrl="
                  "https%3A%2F%2Fvertexaisearch.cloud.google%2Fside-panel"));
            }
            return MakeRedirectResponse(GURL("https://evil.example.com/"));
          }
          if (url.host() == "auth.cloud.google" &&
              url.path() == "/select-session") {
            return MakeRedirectResponse(
                GURL("https://idp.example.com/oauth2/authorize"));
          }
          return nullptr;
        },
        redirect_via_auth_portal);
  };
  SetRequestHandler(make_handler(/*redirect_via_auth_portal=*/true));

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForErrorPanelType(mojom::ErrorPanelType::kSignIn, instance));

  // Now test a direct redirect from `/side-panel` to `https://evil.example.com`
  // without visiting `auth.cloud.google`: must transition to `kError`
  // (`kOriginBlocked`).
  SetRequestHandler(make_handler(/*redirect_via_auth_portal=*/false));
  auto* manager = static_cast<GlicWebContentsManagerImpl*>(
      instance->host().contents_manager());
  ASSERT_TRUE(manager);
  manager->guest_contents()->GetController().LoadURLWithParams(
      content::NavigationController::LoadURLParams(GURL(
          "https://vertexaisearch.cloud.google/side-panel?configId=test")));
  ASSERT_OK(WaitForErrorPanelType(mojom::ErrorPanelType::kError, instance));
  EXPECT_EQ(instance->host().client_load_error_reason(),
            ClientLoadErrorReason::kGuestOriginBlocked);
}

// Verifies that if the paired Workforce Auth Portal redirects to a 1P login
// origin allowed by `IsGuestOriginAllowed()` (such as `accounts.google.com`),
// `GlicGuestNavigationThrottle` still cancels the redirect as `kSignInRequired`
// (`ErrorPanelType::kSignIn`) rather than letting `accounts.google.com` commit
// in the guest as `GuestState::kLogin`.
IN_PROC_BROWSER_TEST_F(
    GlicGeicGuestNavigationThrottleBrowserTest,
    Cancels1pLoginOriginRedirectAfterWorkforceAuthPortalAsSignInRequired) {
  SetRequestHandler(base::BindRepeating(
      [](const GURL& url) -> std::unique_ptr<net::test_server::HttpResponse> {
        if (url.host() == "vertexaisearch.cloud.google" &&
            url.path() == "/side-panel") {
          return MakeRedirectResponse(
              GURL("https://auth.cloud.google/select-session?continueUrl="
                   "https%3A%2F%2Fvertexaisearch.cloud.google%2Fside-panel"));
        }
        if (url.host() == "auth.cloud.google" &&
            url.path() == "/select-session") {
          return MakeRedirectResponse(
              GURL("https://accounts.google.com/o/oauth2/v2/auth"));
        }
        if (url.host() == "accounts.google.com") {
          return MakeHtmlResponse("<html><body>Google Sign-In</body></html>");
        }
        return nullptr;
      }));

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForErrorPanelType(mojom::ErrorPanelType::kSignIn, instance));
  ASSERT_OK(WaitForDisplayState(
      GlicWebContentsManagerImpl::DisplayState::kShowingOverlay, instance));
}

class GlicGeicBareUrlRedirectBrowserTest
    : public GlicGeicRequestHandlerBrowserTestBase {
 public:
  GlicGeicBareUrlRedirectBrowserTest()
      : GlicGeicRequestHandlerBrowserTestBase(
            "https://business.gemini.google",
            {"business.gemini.google", "auth.business.gemini.google"}) {}
};

IN_PROC_BROWSER_TEST_F(
    GlicGeicBareUrlRedirectBrowserTest,
    CanonicalizesBareRootRedirectToSidePanelAndRestoresLocale) {
  SetRequestHandler(base::BindRepeating(
      [](const GURL& url) -> std::unique_ptr<net::test_server::HttpResponse> {
        if (url.host() != "business.gemini.google") {
          return nullptr;
        }
        if (url.path() == "/") {
          return MakeRedirectResponse(
              GURL("https://business.gemini.google/admin/?csesidx=7"));
        }
        if (url.path() == "/admin/") {
          return MakeRedirectResponse(
              GURL("https://business.gemini.google/home/cid/abc123?"
                   "csesidx=7&mods="));
        }
        if (url.path() == "/side-panel") {
          return MakeMinimalGlicClientResponse();
        }
        return nullptr;
      }));

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));

  auto* manager = static_cast<GlicWebContentsManagerImpl*>(
      instance->host().contents_manager());
  ASSERT_TRUE(manager);
  EXPECT_EQ(manager->error_type(), std::nullopt);
  EXPECT_TRUE(instance->host().IsWebClientConnected());

  content::WebContents* guest_contents = instance->host().web_client_contents();
  ASSERT_TRUE(guest_contents);
  const GURL committed = guest_contents->GetLastCommittedURL();
  EXPECT_EQ(committed.host(), "business.gemini.google");
  EXPECT_EQ(committed.path(), "/side-panel");

  std::string value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(committed, "configId", &value));
  EXPECT_EQ(value, "abc123");
  EXPECT_TRUE(net::GetValueForKeyInQuery(committed, "csesidx", &value));
  EXPECT_EQ(value, "7");
  EXPECT_TRUE(net::GetValueForKeyInQuery(committed, "mods", &value));
  EXPECT_EQ(value, "");
  EXPECT_TRUE(net::GetValueForKeyInQuery(committed, "hl", &value));
  EXPECT_FALSE(value.empty());
}

IN_PROC_BROWSER_TEST_F(
    GlicGeicBareUrlRedirectBrowserTest,
    CanonicalizesSobiRedirectToSidePanelAndAllowsSameDocumentReplaceState) {
  SetRequestHandler(base::BindRepeating(
      [](const GURL& url) -> std::unique_ptr<net::test_server::HttpResponse> {
        if (url.host() != "business.gemini.google") {
          return nullptr;
        }
        if (url.path() == "/") {
          return MakeRedirectResponse(
              GURL("https://business.gemini.google/admin/"));
        }
        if (url.path() == "/admin/") {
          return MakeRedirectResponse(
              GURL("https://business.gemini.google/work/cid/abc123?"
                   "csesidx=5&mods=&apiEnv=prod"));
        }
        if (url.path() == "/work/cid/abc123/side-panel") {
          return MakeMinimalGlicClientResponse();
        }
        return nullptr;
      }));

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));

  content::WebContents* guest_contents = instance->host().web_client_contents();
  ASSERT_TRUE(guest_contents);
  const GURL committed = guest_contents->GetLastCommittedURL();
  EXPECT_EQ(committed.path(), "/work/cid/abc123/side-panel");

  std::string value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(committed, "apiEnv", &value));
  EXPECT_EQ(value, "prod");
  EXPECT_TRUE(net::GetValueForKeyInQuery(committed, "hl", &value));
  EXPECT_FALSE(value.empty());

  // Simulate Sobi Angular's router normalizing the URL via same-document
  // replaceState (`WillCommitWithoutUrlLoader`). Must not re-trigger rewrite.
  ASSERT_TRUE(content::ExecJs(guest_contents,
                              "history.replaceState({}, '', "
                              "'/work/cid/abc123?csesidx=5&apiEnv=prod');"));
  EXPECT_EQ(guest_contents->GetLastCommittedURL().path(), "/work/cid/abc123");
  EXPECT_TRUE(instance->host().IsWebClientConnected());
}

IN_PROC_BROWSER_TEST_F(GlicGeicBareUrlRedirectBrowserTest,
                       ColdStartSignInThenPostSignInBareRootRedirect) {
  SetRequestHandler(base::BindRepeating(
      [](const GURL& url) -> std::unique_ptr<net::test_server::HttpResponse> {
        if (url.host() == "business.gemini.google" && url.path() == "/") {
          std::string csesidx;
          if (net::GetValueForKeyInQuery(url, "csesidx", &csesidx) &&
              !csesidx.empty()) {
            return MakeRedirectResponse(GURL(base::StrCat(
                {"https://business.gemini.google/admin/?csesidx=", csesidx})));
          }
          return MakeRedirectResponse(
              GURL("https://auth.business.gemini.google/signin/locations/"
                   "global/workforcePools/pool-1/providers/idp-1?"
                   "continueUrl=https%3A%2F%2Fbusiness.gemini.google%2F"));
        }
        if (url.host() == "auth.business.gemini.google" &&
            url.path().starts_with("/signin")) {
          return MakeHtmlResponse("<html><body>BYOID Sign-In</body></html>");
        }
        if (url.host() == "business.gemini.google" && url.path() == "/admin/") {
          std::string csesidx;
          net::GetValueForKeyInQuery(url, "csesidx", &csesidx);
          return MakeRedirectResponse(GURL(
              base::StrCat({"https://business.gemini.google/home/cid/abc123?"
                            "csesidx=",
                            csesidx, "&mods="})));
        }
        if (url.host() == "business.gemini.google" &&
            url.path() == "/home/cid/abc123") {
          return MakeHtmlResponse("<html><body>Standalone App</body></html>");
        }
        if (url.host() == "business.gemini.google" &&
            url.path() == "/side-panel") {
          return MakeMinimalGlicClientResponse();
        }
        return nullptr;
      }));

  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_EQ(tab_list->GetTabCount(), 1);
  tabs::TabInterface* initial_tab = tab_list->GetActiveTab();
  ASSERT_TRUE(initial_tab);

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = static_cast<GlicWebContentsManagerImpl*>(
      instance->host().contents_manager());
  ASSERT_TRUE(manager);
  ASSERT_OK(WaitForErrorPanelType(mojom::ErrorPanelType::kSignIn, instance));
  ASSERT_OK(WaitForDisplayState(
      GlicWebContentsManagerImpl::DisplayState::kShowingOverlay, instance));

  tabs::TabInterface* signin_tab = nullptr;
  {
    GlicTestTabAddedWaiter waiter(GetProfile());
    manager->GetOverlayPageHandlerForTesting()->OnSignInClicked();
    signin_tab = waiter.Wait();
  }
  ASSERT_TRUE(signin_tab);
  ASSERT_TRUE(content::WaitForLoadStop(signin_tab->GetContents()));

  // Simulate IdP login finishing back on `business.gemini.google` through the
  // bare root -> `/admin/` -> `/home/cid/abc123?csesidx=1&mods=` hop.
  signin_tab->GetContents()->GetController().LoadURLWithParams(
      content::NavigationController::LoadURLParams(
          GURL("https://business.gemini.google/?csesidx=1&auth_popout=1")));

  // SignInObserver closes the sign-in tab and reloads the guest at
  // `https://business.gemini.google/?csesidx=1&hl=...`, which redirects via
  // `/admin/` -> `/home/cid/abc123?csesidx=1&mods=` and canonicalizes to
  // `/side-panel`.
  ASSERT_OK(WaitForGlicClient(instance));
  EXPECT_EQ(tab_list->GetTabCount(), 1);
  EXPECT_EQ(tab_list->GetActiveTab(), initial_tab);
  EXPECT_EQ(manager->error_type(), std::nullopt);
  EXPECT_TRUE(instance->host().IsWebClientConnected());

  content::WebContents* guest_contents = instance->host().web_client_contents();
  ASSERT_TRUE(guest_contents);
  const GURL committed = guest_contents->GetLastCommittedURL();
  EXPECT_EQ(committed.path(), "/side-panel");

  std::string value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(committed, "configId", &value));
  EXPECT_EQ(value, "abc123");
  EXPECT_TRUE(net::GetValueForKeyInQuery(committed, "csesidx", &value));
  EXPECT_EQ(value, "1");
  EXPECT_TRUE(net::GetValueForKeyInQuery(committed, "hl", &value));
  EXPECT_FALSE(value.empty());
}

IN_PROC_BROWSER_TEST_F(
    GlicGeicBareUrlRedirectBrowserTest,
    CanonicalizesClientSideStartRequestBeforeClientConnects) {
  SetRequestHandler(base::BindRepeating(
      [](const GURL& url) -> std::unique_ptr<net::test_server::HttpResponse> {
        if (url.host() != "business.gemini.google") {
          return nullptr;
        }
        if (url.path() == "/") {
          return MakeHtmlResponse(
              "<!DOCTYPE html><html><body><script>"
              "window.location.replace('/home/cid/abc123?csesidx=3');"
              "</script></body></html>");
        }
        if (url.path() == "/side-panel") {
          return MakeMinimalGlicClientResponse();
        }
        return nullptr;
      }));

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));

  content::WebContents* guest_contents = instance->host().web_client_contents();
  ASSERT_TRUE(guest_contents);
  EXPECT_EQ(guest_contents->GetLastCommittedURL().path(), "/side-panel");
  EXPECT_EQ(guest_contents->GetController().GetEntryCount(), 1);
  std::string config_id;
  EXPECT_TRUE(net::GetValueForKeyInQuery(guest_contents->GetLastCommittedURL(),
                                         "configId", &config_id));
  EXPECT_EQ(config_id, "abc123");
}

IN_PROC_BROWSER_TEST_F(GlicGeicBareUrlRedirectBrowserTest,
                       BreaksExactCanonicalizationRedirectLoop) {
  auto side_panel_requests = base::MakeRefCounted<AtomicCounter>();
  SetRequestHandler(base::BindRepeating(
      [](scoped_refptr<AtomicCounter> counter,
         const GURL& url) -> std::unique_ptr<net::test_server::HttpResponse> {
        if (url.host() != "business.gemini.google") {
          return nullptr;
        }
        if (url.path() == "/") {
          return MakeRedirectResponse(
              GURL("https://business.gemini.google/home/cid/abc123"));
        }
        if (url.path() == "/side-panel") {
          counter->count.fetch_add(1);
          return MakeRedirectResponse(
              GURL("https://business.gemini.google/home/cid/abc123"));
        }
        if (url.path() == "/home/cid/abc123") {
          return MakeHtmlResponse("<html><body>Fallback</body></html>");
        }
        return nullptr;
      },
      side_panel_requests));

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  content::WebContents* guest_contents = instance->host().web_client_contents();
  ASSERT_TRUE(guest_contents);
  ASSERT_OK(RunUntilEqual<std::string>(
      [&]() {
        return std::string(guest_contents->GetLastCommittedURL().path());
      },
      "/home/cid/abc123"));
  EXPECT_EQ(side_panel_requests->count.load(), 1);
}

IN_PROC_BROWSER_TEST_F(GlicGeicBareUrlRedirectBrowserTest,
                       BoundsMutatingCanonicalizationRedirectLoop) {
  auto side_panel_requests = base::MakeRefCounted<AtomicCounter>();
  SetRequestHandler(base::BindRepeating(
      [](scoped_refptr<AtomicCounter> counter,
         const GURL& url) -> std::unique_ptr<net::test_server::HttpResponse> {
        if (url.host() != "business.gemini.google") {
          return nullptr;
        }
        if (url.path() == "/") {
          return MakeRedirectResponse(
              GURL("https://business.gemini.google/home/cid/abc123?nonce=0"));
        }
        if (url.path() == "/side-panel") {
          const int n = counter->count.fetch_add(1) + 1;
          return MakeRedirectResponse(GURL(base::StringPrintf(
              "https://business.gemini.google/home/cid/abc123?nonce=%d", n)));
        }
        if (url.path() == "/home/cid/abc123") {
          return MakeHtmlResponse("<html><body>Fallback</body></html>");
        }
        return nullptr;
      },
      side_panel_requests));

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  content::WebContents* guest_contents = instance->host().web_client_contents();
  ASSERT_TRUE(guest_contents);
  ASSERT_OK(RunUntilEqual<std::string>(
      [&]() {
        return std::string(guest_contents->GetLastCommittedURL().path());
      },
      "/home/cid/abc123"));
  // Initial rewrite (nonce=0) + 2 more rewrites (nonce=1, nonce=2) exhaust the
  // budget of 3, so the 3rd `/side-panel` bounce (nonce=3) commits directly.
  EXPECT_EQ(side_panel_requests->count.load(), 3);
}

IN_PROC_BROWSER_TEST_F(GlicGeicBareUrlRedirectBrowserTest,
                       BoundsClientSideStartCanonicalizationLoop) {
  auto side_panel_requests = base::MakeRefCounted<AtomicCounter>();
  SetRequestHandler(base::BindRepeating(
      [](scoped_refptr<AtomicCounter> counter,
         const GURL& url) -> std::unique_ptr<net::test_server::HttpResponse> {
        if (url.host() != "business.gemini.google") {
          return nullptr;
        }
        if (url.path() == "/") {
          return MakeRedirectResponse(
              GURL("https://business.gemini.google/home/cid/abc123"));
        }
        if (url.path() == "/side-panel") {
          const int n = counter->count.fetch_add(1) + 1;
          return MakeHtmlResponse(base::StringPrintf(
              "<!DOCTYPE html><html><body><script>"
              "window.location.replace('/home/cid/abc123?nonce=%d');"
              "</script></body></html>",
              n));
        }
        if (url.path() == "/home/cid/abc123") {
          return MakeHtmlResponse("<html><body>Fallback</body></html>");
        }
        return nullptr;
      },
      side_panel_requests));

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  content::WebContents* guest_contents = instance->host().web_client_contents();
  ASSERT_TRUE(guest_contents);
  ASSERT_OK(RunUntilEqual<std::string>(
      [&]() {
        return std::string(guest_contents->GetLastCommittedURL().path());
      },
      "/home/cid/abc123"));
  // Initial server rewrite + 2 client-side kStart rewrites exhaust the budget
  // of 3 without committing resetting the counter.
  EXPECT_EQ(side_panel_requests->count.load(), 3);
}

class GlicGeicEnterpriseRootRedirectBrowserTest
    : public GlicGeicRequestHandlerBrowserTestBase {
 public:
  GlicGeicEnterpriseRootRedirectBrowserTest()
      : GlicGeicRequestHandlerBrowserTestBase(
            "https://enterprise.gemini.google.com",
            {"enterprise.gemini.google.com"}) {}
};

IN_PROC_BROWSER_TEST_F(GlicGeicEnterpriseRootRedirectBrowserTest,
                       BareRootLoadsSidePanelAndFollowsServerCidRedirect) {
  SetRequestHandler(base::BindRepeating(
      [](const GURL& url) -> std::unique_ptr<net::test_server::HttpResponse> {
        if (url.host() != "enterprise.gemini.google.com") {
          return nullptr;
        }
        if (url.path() == "/side-panel") {
          return MakeRedirectResponse(GURL(
              "https://enterprise.gemini.google.com/cid/ent123/side-panel"));
        }
        if (url.path() == "/cid/ent123/side-panel") {
          return MakeMinimalGlicClientResponse();
        }
        return nullptr;
      }));

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));

  auto* manager = static_cast<GlicWebContentsManagerImpl*>(
      instance->host().contents_manager());
  ASSERT_TRUE(manager);
  EXPECT_EQ(manager->error_type(), std::nullopt);
  EXPECT_TRUE(instance->host().IsWebClientConnected());

  content::WebContents* guest_contents = instance->host().web_client_contents();
  ASSERT_TRUE(guest_contents);
  const GURL committed = guest_contents->GetLastCommittedURL();
  EXPECT_EQ(committed.host(), "enterprise.gemini.google.com");
  EXPECT_EQ(committed.path(), "/cid/ent123/side-panel");

  std::string hl;
  EXPECT_TRUE(net::GetValueForKeyInQuery(committed, "hl", &hl));
  EXPECT_FALSE(hl.empty());
}

IN_PROC_BROWSER_TEST_F(GlicGeicEnterpriseRootRedirectBrowserTest,
                       SidePanelRedirectToRootDoesNotLoop) {
  auto side_panel_requests = base::MakeRefCounted<AtomicCounter>();
  SetRequestHandler(base::BindRepeating(
      [](scoped_refptr<AtomicCounter> counter,
         const GURL& url) -> std::unique_ptr<net::test_server::HttpResponse> {
        if (url.host() != "enterprise.gemini.google.com") {
          return nullptr;
        }
        if (url.path() == "/side-panel") {
          counter->count.fetch_add(1);
          return MakeRedirectResponse(
              GURL("https://enterprise.gemini.google.com/"));
        }
        if (url.path() == "/") {
          return MakeHtmlResponse("<html><body>Root Fallback</body></html>");
        }
        return nullptr;
      },
      side_panel_requests));

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  content::WebContents* guest_contents = instance->host().web_client_contents();
  ASSERT_TRUE(guest_contents);
  ASSERT_OK(RunUntilEqual<std::string>(
      [&]() {
        return std::string(guest_contents->GetLastCommittedURL().path());
      },
      "/"));
  EXPECT_EQ(side_panel_requests->count.load(), 1);
}

IN_PROC_BROWSER_TEST_F(GlicGeicEnterpriseRootRedirectBrowserTest,
                       PostConnectRedirectToRootDoesNotLoop) {
  auto bounce_side_panel_requests = base::MakeRefCounted<AtomicCounter>();
  auto bounce_enabled = base::MakeRefCounted<AtomicCounter>();
  SetRequestHandler(base::BindRepeating(
      [](scoped_refptr<AtomicCounter> counter,
         scoped_refptr<AtomicCounter> bounce,
         const GURL& url) -> std::unique_ptr<net::test_server::HttpResponse> {
        if (url.host() != "enterprise.gemini.google.com") {
          return nullptr;
        }
        if (url.path() == "/side-panel") {
          if (bounce->count.load() > 0) {
            counter->count.fetch_add(1);
            return MakeRedirectResponse(
                GURL("https://enterprise.gemini.google.com/"));
          }
          return MakeRedirectResponse(GURL(
              "https://enterprise.gemini.google.com/cid/ent123/side-panel"));
        }
        if (url.path() == "/cid/ent123/side-panel") {
          return MakeMinimalGlicClientResponse();
        }
        if (url.path() == "/bounce") {
          return MakeRedirectResponse(
              GURL("https://enterprise.gemini.google.com/"));
        }
        if (url.path() == "/") {
          return MakeHtmlResponse("<html><body>Root Fallback</body></html>");
        }
        return nullptr;
      },
      bounce_side_panel_requests, bounce_enabled));

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));
  ASSERT_TRUE(instance->host().IsWebClientConnected());

  bounce_enabled->count.store(1);
  content::WebContents* guest_contents = instance->host().web_client_contents();
  ASSERT_TRUE(guest_contents);
  guest_contents->GetController().LoadURLWithParams(
      content::NavigationController::LoadURLParams(
          GURL("https://enterprise.gemini.google.com/bounce")));

  ASSERT_OK(RunUntilEqual<std::string>(
      [&]() {
        return std::string(guest_contents->GetLastCommittedURL().path());
      },
      "/"));
  EXPECT_EQ(bounce_side_panel_requests->count.load(), 1);
}

class GlicGeicEnterpriseByoidRootRedirectBrowserTest
    : public GlicGeicRequestHandlerBrowserTestBase {
 public:
  GlicGeicEnterpriseByoidRootRedirectBrowserTest()
      : GlicGeicRequestHandlerBrowserTestBase(
            "https://auth.cloud.google/signin/locations/global/"
            "workforcePools/pool-1/providers/idp-1?"
            "continueUrl=https%3A%2F%2Fenterprise.gemini.cloud.google%2F",
            {"enterprise.gemini.cloud.google", "auth.cloud.google"}) {}
};

IN_PROC_BROWSER_TEST_F(GlicGeicEnterpriseByoidRootRedirectBrowserTest,
                       BareByoidRootSignInPreservesIdpAcrossCidRedirect) {
  SetRequestHandler(base::BindRepeating(
      [](const GURL& url) -> std::unique_ptr<net::test_server::HttpResponse> {
        if (url.host() == "enterprise.gemini.cloud.google" &&
            url.path() == "/side-panel") {
          std::string csesidx;
          if (net::GetValueForKeyInQuery(url, "csesidx", &csesidx) &&
              !csesidx.empty()) {
            return MakeRedirectResponse(GURL(base::StrCat(
                {"https://enterprise.gemini.cloud.google/cid/byoid123/"
                 "side-panel?csesidx=",
                 csesidx})));
          }
          return MakeRedirectResponse(GURL(
              "https://auth.cloud.google/signin/locations/global/"
              "workforcePools/pool-1/providers/idp-1?continueUrl="
              "https%3A%2F%2Fenterprise.gemini.cloud.google%2Fside-panel"));
        }
        if (url.host() == "auth.cloud.google" &&
            url.path().starts_with("/signin")) {
          return MakeHtmlResponse("<html><body>BYOID Sign-In</body></html>");
        }
        if (url.host() == "enterprise.gemini.cloud.google" &&
            url.path() == "/") {
          return MakeHtmlResponse("<html><body>Signed In</body></html>");
        }
        if (url.host() == "enterprise.gemini.cloud.google" &&
            url.path() == "/cid/byoid123/side-panel") {
          return MakeMinimalGlicClientResponse();
        }
        return nullptr;
      }));

  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_EQ(tab_list->GetTabCount(), 1);
  tabs::TabInterface* initial_tab = tab_list->GetActiveTab();
  ASSERT_TRUE(initial_tab);

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = static_cast<GlicWebContentsManagerImpl*>(
      instance->host().contents_manager());
  ASSERT_TRUE(manager);
  ASSERT_OK(WaitForErrorPanelType(mojom::ErrorPanelType::kSignIn, instance));

  tabs::TabInterface* signin_tab = nullptr;
  {
    GlicTestTabAddedWaiter waiter(GetProfile());
    manager->GetOverlayPageHandlerForTesting()->OnSignInClicked();
    signin_tab = waiter.Wait();
  }
  ASSERT_TRUE(signin_tab);
  ASSERT_TRUE(content::WaitForLoadStop(signin_tab->GetContents()));

  signin_tab->GetContents()->GetController().LoadURLWithParams(
      content::NavigationController::LoadURLParams(GURL(
          "https://enterprise.gemini.cloud.google/?csesidx=9&auth_popout=1")));

  ASSERT_OK(WaitForGlicClient(instance));
  EXPECT_EQ(tab_list->GetTabCount(), 1);
  EXPECT_EQ(tab_list->GetActiveTab(), initial_tab);
  EXPECT_TRUE(instance->host().IsWebClientConnected());

  content::WebContents* guest_contents = instance->host().web_client_contents();
  ASSERT_TRUE(guest_contents);
  const GURL committed = guest_contents->GetLastCommittedURL();
  EXPECT_EQ(committed.host(), "enterprise.gemini.cloud.google");
  EXPECT_EQ(committed.path(), "/cid/byoid123/side-panel");

  std::string value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(committed, "csesidx", &value));
  EXPECT_EQ(value, "9");
  EXPECT_TRUE(net::GetValueForKeyInQuery(committed, "idp", &value));
  EXPECT_EQ(value, "locations/global/workforcePools/pool-1/providers/idp-1");
  EXPECT_TRUE(net::GetValueForKeyInQuery(committed, "hl", &value));
  EXPECT_FALSE(value.empty());
}

}  // namespace
}  // namespace glic
