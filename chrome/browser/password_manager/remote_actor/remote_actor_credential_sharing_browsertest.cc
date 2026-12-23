// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string_view>
#include <vector>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/strings/strcat.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/password_manager/remote_actor/remote_actor_credential_sharing_impl.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/password_manager/remote_actor_credential_sharing.mojom.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/autofill/core/common/autofill_test_util.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_result.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_manual_authentication_result.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_features.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/security_principal.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/no_renderer_crashes_assertion.h"
#include "content/public/test/url_loader_interceptor.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace {

constexpr char kAllowedHost[] = "gemini.google.com";
constexpr char kSearchAllowedHost[] = "search.google.com";
constexpr char kDisallowedHost[] = "google.com";
constexpr char kCrossSiteHost[] = "example.com";

bool HandleTestRequest(content::URLLoaderInterceptor::RequestParams* params) {
  const GURL& url = params->url_request.url;
  if (!url.SchemeIs(url::kHttpsScheme)) {
    return false;
  }
  const std::string_view host = url.host();
  if (host != kAllowedHost && host != kSearchAllowedHost &&
      host != kDisallowedHost && host != kCrossSiteHost) {
    return false;
  }
  content::URLLoaderInterceptor::WriteResponse(
      "HTTP/1.1 200 OK\nContent-Type: text/html\n\n",
      "<!doctype html><html><body></body></html>", params->client.get(),
      /*ssl_info=*/std::nullopt, url);
  return true;
}

}  // namespace

class RemoteActorCredentialSharingBrowserTest : public InProcessBrowserTest {
 public:
  explicit RemoteActorCredentialSharingBrowserTest(
      bool enable_gemini_feature = true,
      bool enable_search_feature = false,
      bool require_user_activation = true,
      bool enable_already_consented = true) {
    scoped_feature_list_.InitWithFeatureStates({
        {password_manager::features::kRemoteActorCredentialSharing,
         enable_gemini_feature},
        {password_manager::features::kRemoteActorCredentialSharingSearch,
         enable_search_feature},
        {password_manager::features::
             kRemoteActorCredentialSharingRequireUserActivation,
         require_user_activation},
        {password_manager::features::
             kRemoteActorCredentialSharingAlreadyConsented,
         enable_already_consented},
    });
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    InProcessBrowserTest::SetUpCommandLine(command_line);
    // Force strict site isolation for all sites in the test to ensure
    // IsLockedToSite() passes.
    command_line->AppendSwitch(switches::kSitePerProcess);
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    // Mac and Windows CI bots may run on enterprise-managed host machines,
    // which would cause `IsAllowedByPolicy()` to reject requests with
    // `kBlockedByPolicy` unless management state is overridden for testing.
    platform_management_override_ =
        std::make_unique<policy::ScopedManagementServiceOverrideForTesting>(
            policy::ManagementServiceFactory::GetForPlatform(),
            policy::EnterpriseManagementAuthority::NONE);
    profile_management_override_ =
        std::make_unique<policy::ScopedManagementServiceOverrideForTesting>(
            policy::ManagementServiceFactory::GetForProfile(GetProfile()),
            policy::EnterpriseManagementAuthority::NONE);
    // Serve HTTPS origins on default port 443 so tests exercise the compiled-in
    // remote actor origin allowlist directly.
    url_loader_interceptor_ = std::make_unique<content::URLLoaderInterceptor>(
        base::BindRepeating(&HandleTestRequest));
  }

  void TearDownOnMainThread() override {
    url_loader_interceptor_.reset();
    profile_management_override_.reset();
    platform_management_override_.reset();
    InProcessBrowserTest::TearDownOnMainThread();
  }

 protected:
  content::WebContents* GetWebContents() {
    return browser()->tab_strip_model()->GetActiveWebContents();
  }

  GURL GetURLForHost(std::string_view host, std::string_view path) {
    return GURL(base::StrCat({"https://", host, path}));
  }

 private:
  autofill::test::AutofillBrowserTestEnvironment autofill_environment_;
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<policy::ScopedManagementServiceOverrideForTesting>
      platform_management_override_;
  std::unique_ptr<policy::ScopedManagementServiceOverrideForTesting>
      profile_management_override_;
  std::unique_ptr<content::URLLoaderInterceptor> url_loader_interceptor_;
};

// 1. Verify JS API Injection (only exposed on allowed origin)
IN_PROC_BROWSER_TEST_F(RemoteActorCredentialSharingBrowserTest,
                       ApiInjectionRestriction) {
  // Navigate to disallowed origin
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GetURLForHost(kDisallowedHost, "/title1.html")));
  EXPECT_EQ(false, content::EvalJs(
                       GetWebContents(),
                       "typeof chrome !== 'undefined' && typeof "
                       "chrome.requestAgentAuthentication !== 'undefined'"));

  // Navigate to allowed origin
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GetURLForHost(kAllowedHost, "/title1.html")));
  EXPECT_EQ(true, content::EvalJs(
                      GetWebContents(),
                      "typeof chrome !== 'undefined' && typeof "
                      "chrome.requestAgentAuthentication === 'function'"));
}

// 2. Verify callback receives mock result
IN_PROC_BROWSER_TEST_F(RemoteActorCredentialSharingBrowserTest,
                       AuthenticationResolvesWithFalseForInvalidCredentials) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GetURLForHost(kAllowedHost, "/title1.html")));

  // TODO(crbug.com/532482931): Update assertions once real backend
  // authentication is integrated. Trigger requestAgentAuthentication API
  // call
  EXPECT_EQ(false, content::EvalJs(GetWebContents(), R"(
    new Promise((resolve) => {
      chrome.requestAgentAuthentication('gaia_id_123', 'example.com', 'task_id_456', (success) => {
        resolve(success);
      });
    });
  )"));
}

IN_PROC_BROWSER_TEST_F(RemoteActorCredentialSharingBrowserTest,
                       PopupAllowsSingleCallWithoutAdditionalUserGesture) {
  constexpr char kResultHistogram[] =
      "PasswordManager.RemoteActorCredentialSharing.Result";
  constexpr char kRequestScript[] = R"(
    new Promise((resolve) => {
      chrome.requestAgentAuthentication(
          'gaia_id_123', 'example.com', 'task_id_456', (success) => {
            resolve(success);
          });
    });
  )";

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GetURLForHost(kAllowedHost, "/title1.html")));

  // In a regular (non-popup) tab, calling without a user gesture is rejected in
  // the renderer and never reaches the browser.
  base::HistogramTester histogram_tester;
  EXPECT_EQ(false, content::EvalJs(GetWebContents(), kRequestScript,
                                   content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  histogram_tester.ExpectTotalCount(kResultHistogram, 0);

  // Open a popup window via `window.open` with a user gesture (simulating an
  // `onclick` handler).
  const GURL popup_url = GetURLForHost(kAllowedHost, "/title2.html");
  content::WebContentsAddedObserver popup_observer;
  ASSERT_TRUE(content::ExecJs(
      GetWebContents(),
      content::JsReplace("window.open($1, '_blank', 'popup');", popup_url)));
  content::WebContents* popup_contents = popup_observer.GetWebContents();
  ASSERT_TRUE(content::WaitForLoadStop(popup_contents));

  // The first call inside the popup without an additional click succeeds in
  // reaching the browser (using the popup-opening user gesture).
  EXPECT_EQ(false, content::EvalJs(popup_contents, kRequestScript,
                                   content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  histogram_tester.ExpectUniqueSample(
      kResultHistogram,
      password_manager::RemoteActorCredentialSharingResult::
          kUserIdentityOrSyncStateInvalid,
      1);

  // A second call inside the same popup without a user gesture is rejected by
  // the renderer because the one-time popup activation was consumed.
  EXPECT_EQ(false, content::EvalJs(popup_contents, kRequestScript,
                                   content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  histogram_tester.ExpectTotalCount(kResultHistogram, 1);

  // A subsequent call with an explicit user gesture in the popup still works.
  EXPECT_EQ(false, content::EvalJs(popup_contents, kRequestScript));
  histogram_tester.ExpectUniqueSample(
      kResultHistogram,
      password_manager::RemoteActorCredentialSharingResult::
          kUserIdentityOrSyncStateInvalid,
      2);
}

IN_PROC_BROWSER_TEST_F(RemoteActorCredentialSharingBrowserTest,
                       CrossSitePopupRequiresUserGesture) {
  constexpr char kResultHistogram[] =
      "PasswordManager.RemoteActorCredentialSharing.Result";
  constexpr char kRequestScript[] = R"(
    new Promise((resolve) => {
      chrome.requestAgentAuthentication(
          'gaia_id_123', 'example.com', 'task_id_456', (success) => {
            resolve(success);
          });
    });
  )";

  // Open a popup from a cross-site opener (`example.com`). The popup activation
  // fallback must not apply across sites.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GetURLForHost(kCrossSiteHost, "/title1.html")));
  const GURL popup_url = GetURLForHost(kAllowedHost, "/title2.html");
  content::WebContentsAddedObserver popup_observer;
  ASSERT_TRUE(content::ExecJs(
      GetWebContents(),
      content::JsReplace("window.open($1, '_blank', 'popup');", popup_url)));
  content::WebContents* popup_contents = popup_observer.GetWebContents();
  ASSERT_TRUE(content::WaitForLoadStop(popup_contents));

  base::HistogramTester histogram_tester;
  EXPECT_EQ(false, content::EvalJs(popup_contents, kRequestScript,
                                   content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  histogram_tester.ExpectTotalCount(kResultHistogram, 0);

  // Calling with an explicit user gesture in the popup still works.
  EXPECT_EQ(false, content::EvalJs(popup_contents, kRequestScript));
  histogram_tester.ExpectUniqueSample(
      kResultHistogram,
      password_manager::RemoteActorCredentialSharingResult::
          kUserIdentityOrSyncStateInvalid,
      1);
}

// 3. Verify Bad Message Handling on Origin Violation (Compromised Renderer
// simulation)
IN_PROC_BROWSER_TEST_F(RemoteActorCredentialSharingBrowserTest,
                       BadMessageProcessTerminationOnOriginViolation) {
  content::ScopedAllowRendererCrashes scoped_allow_renderer_crashes;

  // Navigate to the disallowed domain.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GetURLForHost(kDisallowedHost, "/title1.html")));

  content::RenderFrameHost* compromised_rfh =
      GetWebContents()->GetPrimaryMainFrame();
  content::RenderProcessHostWatcher crash_observer(
      compromised_rfh->GetProcess(),
      content::RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);

  // Request the Mojo interface from the disallowed origin (bypassing JS
  // checks). The browser-side binder registry must check the origin and
  // terminate the process.
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote;
  password_manager::RemoteActorCredentialSharingImpl::BindReceiver(
      remote.BindNewEndpointAndPassReceiver(), compromised_rfh);

  crash_observer.Wait();
  EXPECT_FALSE(crash_observer.did_exit_normally());
}

class RemoteActorCredentialSharingDisabledBrowserTest
    : public RemoteActorCredentialSharingBrowserTest {
 public:
  RemoteActorCredentialSharingDisabledBrowserTest()
      : RemoteActorCredentialSharingBrowserTest(
            /*enable_gemini_feature=*/false) {}
};

IN_PROC_BROWSER_TEST_F(RemoteActorCredentialSharingDisabledBrowserTest,
                       ApiNotExposedWhenDisabled) {
  // Navigate to allowed origin
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GetURLForHost(kAllowedHost, "/title1.html")));
  // Verify JS API is NOT exposed even on allowed origin
  EXPECT_EQ(false, content::EvalJs(
                       GetWebContents(),
                       "typeof chrome !== 'undefined' && typeof "
                       "chrome.requestAgentAuthentication !== 'undefined'"));
}

class RemoteActorCredentialSharingSearchBrowserTest
    : public RemoteActorCredentialSharingBrowserTest {
 public:
  RemoteActorCredentialSharingSearchBrowserTest()
      : RemoteActorCredentialSharingBrowserTest(
            /*enable_gemini_feature=*/false,
            /*enable_search_feature=*/true) {}
};

class RemoteActorCredentialSharingSearchDisabledBrowserTest
    : public RemoteActorCredentialSharingBrowserTest {
 public:
  RemoteActorCredentialSharingSearchDisabledBrowserTest()
      : RemoteActorCredentialSharingBrowserTest(
            /*enable_gemini_feature=*/true,
            /*enable_search_feature=*/false) {}
};

IN_PROC_BROWSER_TEST_F(RemoteActorCredentialSharingSearchDisabledBrowserTest,
                       SearchOriginNotExposedWhenSearchFeatureDisabled) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GetURLForHost(kSearchAllowedHost, "/title1.html")));
  EXPECT_EQ(false, content::EvalJs(
                       GetWebContents(),
                       "typeof chrome !== 'undefined' && typeof "
                       "chrome.requestAgentAuthentication !== 'undefined'"));
}

IN_PROC_BROWSER_TEST_F(RemoteActorCredentialSharingSearchBrowserTest,
                       GeminiOriginNotExposedWhenGeminiFeatureDisabled) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GetURLForHost(kAllowedHost, "/title1.html")));
  EXPECT_EQ(false, content::EvalJs(
                       GetWebContents(),
                       "typeof chrome !== 'undefined' && typeof "
                       "chrome.requestAgentAuthentication !== 'undefined'"));
}

IN_PROC_BROWSER_TEST_F(RemoteActorCredentialSharingSearchBrowserTest,
                       SearchOriginExposesApiAndInvokesController) {
  base::HistogramTester histograms;
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GetURLForHost(kSearchAllowedHost, "/title1.html")));
  EXPECT_EQ(true, content::EvalJs(
                      GetWebContents(),
                      "typeof chrome !== 'undefined' && typeof "
                      "chrome.requestAgentAuthentication === 'function'"));

  EXPECT_EQ(false, content::EvalJs(GetWebContents(), R"(
    new Promise((resolve) => {
      chrome.requestAgentAuthentication(
          'gaia_id_123', 'example.com', 'search_task_456', (success) => {
        resolve(success);
      });
    });
  )"));
  histograms.ExpectUniqueSample(
      "PasswordManager.RemoteActorCredentialSharing.Result",
      password_manager::RemoteActorCredentialSharingResult::
          kUserIdentityOrSyncStateInvalid,
      1);
}

class RemoteActorCredentialSharingRelaxUserActivationBrowserTest
    : public RemoteActorCredentialSharingBrowserTest {
 public:
  RemoteActorCredentialSharingRelaxUserActivationBrowserTest()
      : RemoteActorCredentialSharingBrowserTest(
            /*enable_gemini_feature=*/true,
            /*enable_search_feature=*/false,
            /*require_user_activation=*/false) {}
};

IN_PROC_BROWSER_TEST_F(
    RemoteActorCredentialSharingRelaxUserActivationBrowserTest,
    AllowsRequestWithoutUserGesture) {
  constexpr char kResultHistogram[] =
      "PasswordManager.RemoteActorCredentialSharing.Result";
  constexpr char kRequestScript[] = R"(
    new Promise((resolve) => {
      chrome.requestAgentAuthentication(
          'gaia_id_123', 'example.com', 'task_id_no_gesture', (success) => {
        resolve(success);
      });
    });
  )";

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GetURLForHost(kAllowedHost, "/title1.html")));

  base::HistogramTester histograms;
  EXPECT_EQ(false, content::EvalJs(GetWebContents(), kRequestScript,
                                   content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  EXPECT_EQ(false, content::EvalJs(GetWebContents(), kRequestScript,
                                   content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  histograms.ExpectUniqueSample(
      kResultHistogram,
      password_manager::RemoteActorCredentialSharingResult::
          kUserIdentityOrSyncStateInvalid,
      2);
}

class RemoteActorCredentialSharingAlreadyConsentedDisabledBrowserTest
    : public RemoteActorCredentialSharingBrowserTest {
 public:
  RemoteActorCredentialSharingAlreadyConsentedDisabledBrowserTest()
      : RemoteActorCredentialSharingBrowserTest(
            /*enable_gemini_feature=*/true,
            /*enable_search_feature=*/false,
            /*require_user_activation=*/true,
            /*enable_already_consented=*/false) {}
};

IN_PROC_BROWSER_TEST_F(
    RemoteActorCredentialSharingAlreadyConsentedDisabledBrowserTest,
    FiveArgOptionsReachBrowserWhenFeatureDisabled) {
  constexpr char kResultHistogram[] =
      "PasswordManager.RemoteActorCredentialSharing.Result";
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GetURLForHost(kAllowedHost, "/title1.html")));

  // When `kRemoteActorCredentialSharingAlreadyConsented` is disabled, a 5-arg
  // call must not throw: it succeeds as a 4-arg call with default options and
  // reaches the browser (which returns false because the profile is unsigned).
  base::HistogramTester histograms;
  EXPECT_EQ(false, content::EvalJs(GetWebContents(), R"(
    new Promise((resolve) => {
      chrome.requestAgentAuthentication(
          'gaia_id_123', 'example.com', 'task_id_456',
          {userHasAlreadyConsented: true}, (result) => resolve(result));
    });
  )"));
  histograms.ExpectUniqueSample(
      kResultHistogram,
      password_manager::RemoteActorCredentialSharingResult::
          kUserIdentityOrSyncStateInvalid,
      1);
}

IN_PROC_BROWSER_TEST_F(RemoteActorCredentialSharingBrowserTest,
                       FourArgAndFiveArgOptionsReachBrowser) {
  constexpr char kResultHistogram[] =
      "PasswordManager.RemoteActorCredentialSharing.Result";
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GetURLForHost(kAllowedHost, "/title1.html")));

  base::HistogramTester histograms;

  // 5-arg without a user gesture is rejected in the renderer and never reaches
  // the browser (must run before any user-activated `EvalJs` on this document).
  EXPECT_EQ(false, content::EvalJs(GetWebContents(), R"(
    new Promise((resolve) => {
      chrome.requestAgentAuthentication(
          'gaia_id_123', 'example.com', 'task_id_no_gesture',
          {userHasAlreadyConsented: true}, (success) => {
        resolve(success);
      });
    });
  )",
                                   content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  histograms.ExpectTotalCount(kResultHistogram, 0);

  // 4-arg backwards compatibility.
  EXPECT_EQ(false, content::EvalJs(GetWebContents(), R"(
    new Promise((resolve) => {
      chrome.requestAgentAuthentication(
          'gaia_id_123', 'example.com', 'task_id_4', (success) => {
        resolve(success);
      });
    });
  )"));

  // 5-arg with `{userHasAlreadyConsented: true}`,
  // `{userHasAlreadyConsented: false}`, and `{}`.
  for (const char* options_js : {"{userHasAlreadyConsented: true}",
                                 "{userHasAlreadyConsented: false}", "{}"}) {
    SCOPED_TRACE(options_js);
    EXPECT_EQ(
        false,
        content::EvalJs(GetWebContents(),
                        base::StrCat({
                            "new Promise((resolve) => {"
                            "  chrome.requestAgentAuthentication("
                            "      'gaia_id_123', 'example.com', 'task_id_5', ",
                            options_js,
                            ", (success) => { resolve(success); });"
                            "});",
                        })));
  }

  histograms.ExpectUniqueSample(
      kResultHistogram,
      password_manager::RemoteActorCredentialSharingResult::
          kUserIdentityOrSyncStateInvalid,
      4);

  // Invalid option types throw TypeError in JS and never reach the browser.
  for (const char* invalid_options_js :
       {"null", "[]", "{userHasAlreadyConsented: 'true'}"}) {
    SCOPED_TRACE(invalid_options_js);
    EXPECT_EQ(true, content::EvalJs(
                        GetWebContents(),
                        base::StrCat({
                            "(() => {"
                            "  try {"
                            "    chrome.requestAgentAuthentication("
                            "        'gaia_id_123', 'example.com', 'task_id', ",
                            invalid_options_js,
                            ", () => {});"
                            "    return false;"
                            "  } catch (e) {"
                            "    return e instanceof TypeError;"
                            "  }"
                            "})();",
                        })));
  }
  histograms.ExpectTotalCount(kResultHistogram, 4);
}

namespace {

bool HandleSearchIframeTestRequest(
    content::URLLoaderInterceptor::RequestParams* params) {
  const GURL& url = params->url_request.url;
  if (!url.SchemeIs(url::kHttpsScheme)) {
    return false;
  }

  std::string_view body;
  if (url.path() == "/host_with_search_iframe") {
    body =
        "<!doctype html><html><body>"
        "<iframe id='child' src='https://search.google.com/button'></iframe>"
        "</body></html>";
  } else if (url.path() == "/nested_search_iframe") {
    body =
        "<!doctype html><html><body>"
        "<iframe id='middle' "
        "src='https://www.google.com/host_with_search_iframe'></iframe>"
        "</body></html>";
  } else if (url.path() == "/host_with_gemini_iframe") {
    body =
        "<!doctype html><html><body>"
        "<iframe id='child' src='https://gemini.google.com/app'></iframe>"
        "</body></html>";
  } else if (url.path() == "/host_with_sandboxed_search_iframe") {
    body =
        "<!doctype html><html><body>"
        "<iframe id='child' sandbox='allow-scripts' "
        "src='https://search.google.com/button'></iframe>"
        "</body></html>";
  } else if (url.path() == "/button" || url.path() == "/app") {
    body = "<!doctype html><html><body>iframe content</body></html>";
  } else {
    return false;
  }

  content::URLLoaderInterceptor::WriteResponse(
      "HTTP/1.1 200 OK\nContent-Type: text/html\n\n", body,
      params->client.get(), /*ssl_info=*/std::nullopt, url);
  return true;
}

constexpr char kCheckSearchIframeApiExposed[] =
    "typeof chrome !== 'undefined' && "
    "(typeof chrome.requestAgentAuthentication !== 'undefined' || "
    "typeof chrome.requestAgentManualAuthentication !== 'undefined')";

}  // namespace

// End-to-end OOPIF tests for `https://search.google.com` iframes embedded in
// `https://www.google.com`. Uses `content::URLLoaderInterceptor` on default
// port 443 and explicitly disables `kOriginKeyedProcessesByDefault` so process
// isolation comes from `kRemoteActorCredentialSharingOriginIsolation`.
class RemoteActorCredentialSharingSearchIframeBrowserTest
    : public InProcessBrowserTest {
 public:
  explicit RemoteActorCredentialSharingSearchIframeBrowserTest(
      bool enable_search_iframe = true,
      bool enable_origin_isolation = true) {
    std::vector<base::test::FeatureRef> enabled_features = {
        password_manager::features::kRemoteActorCredentialSharing,
        password_manager::features::kRemoteActorCredentialSharingSearch,
        password_manager::features::
            kRemoteActorCredentialSharingAlreadyConsented,
        password_manager::features::
            kRemoteActorCredentialSharingSaveNewCredential,
        password_manager::features::kRemoteActorManualAuthenticationSearch,
    };
    std::vector<base::test::FeatureRef> disabled_features = {
        // Keep `RequireUserActivation` flags OFF globally to prove subframes
        // still strictly require transient user activation (checked for auth,
        // consumed for manual auth).
        password_manager::features::
            kRemoteActorCredentialSharingRequireUserActivation,
        password_manager::features::
            kRemoteActorManualAuthenticationRequireUserActivation,
        // Disable default origin-keyed processes to verify that
        // `kRemoteActorCredentialSharingOriginIsolation` isolates
        // `https://search.google.com` from `https://www.google.com`.
        features::kOriginKeyedProcessesByDefault,
    };
    if (enable_search_iframe) {
      enabled_features.push_back(password_manager::features::
                                     kRemoteActorCredentialSharingSearchIframe);
    } else {
      disabled_features.push_back(
          password_manager::features::
              kRemoteActorCredentialSharingSearchIframe);
    }
    if (enable_origin_isolation) {
      enabled_features.push_back(
          password_manager::features::
              kRemoteActorCredentialSharingOriginIsolation);
    } else {
      disabled_features.push_back(
          password_manager::features::
              kRemoteActorCredentialSharingOriginIsolation);
    }
    scoped_feature_list_.InitWithFeatures(enabled_features, disabled_features);
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    InProcessBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch(switches::kSitePerProcess);
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    url_loader_interceptor_.emplace(
        base::BindRepeating(&HandleSearchIframeTestRequest));
  }

  void TearDownOnMainThread() override {
    url_loader_interceptor_.reset();
    InProcessBrowserTest::TearDownOnMainThread();
  }

 protected:
  content::WebContents* GetWebContents() {
    return browser()->tab_strip_model()->GetActiveWebContents();
  }

  void ExpectBindReceiverDropsFrame(content::RenderFrameHost* rfh) {
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote;
    password_manager::RemoteActorCredentialSharingImpl::BindReceiver(
        remote.BindNewEndpointAndPassDedicatedReceiver(), rfh);
    remote.FlushForTesting();
    EXPECT_FALSE(remote.is_connected());
    EXPECT_EQ(password_manager::RemoteActorCredentialSharingImpl::
                  GetForCurrentDocument(rfh),
              nullptr);
  }

 private:
  autofill::test::AutofillBrowserTestEnvironment autofill_environment_;
  base::test::ScopedFeatureList scoped_feature_list_;
  std::optional<content::URLLoaderInterceptor> url_loader_interceptor_;
};

IN_PROC_BROWSER_TEST_F(RemoteActorCredentialSharingSearchIframeBrowserTest,
                       IsolatedSearchIframeExposesApisAndEnforcesActivation) {
  constexpr char kSearchResultHistogram[] =
      "PasswordManager.RemoteActorCredentialSharing.Search.Result";
  constexpr char kRequestScript[] = R"(
    new Promise((resolve) => {
      chrome.requestAgentAuthentication(
          'gaia_id_123', 'example.com', 'search_iframe_task',
          {userHasAlreadyConsented: true}, (success) => resolve(success));
    });
  )";

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL("https://www.google.com/host_with_search_iframe")));
  content::RenderFrameHost* main_rfh = GetWebContents()->GetPrimaryMainFrame();
  content::RenderFrameHost* subframe = content::ChildFrameAt(main_rfh, 0);
  ASSERT_NE(subframe, nullptr);

  // `search.google.com` must be isolated into a dedicated OOPIF process locked
  // to `search.google.com`, separate from `www.google.com`.
  EXPECT_NE(main_rfh->GetProcess(), subframe->GetProcess());
  EXPECT_NE(main_rfh->GetSiteInstance(), subframe->GetSiteInstance());
  EXPECT_TRUE(subframe->GetSiteInstance()->RequiresDedicatedProcess());
  EXPECT_EQ(subframe->GetSiteInstance()->GetSecurityPrincipal().GetHost(),
            kSearchAllowedHost);

  // Parent `www.google.com` does not see any remote actor API.
  EXPECT_EQ(false, content::EvalJs(main_rfh, kCheckSearchIframeApiExposed,
                                   content::EXECUTE_SCRIPT_NO_USER_GESTURE));

  // Subframe sees `requestAgentAuthentication` and
  // `requestAgentManualAuthentication`, but not `saveAgentPassword`.
  EXPECT_EQ(true, content::EvalJs(
                      subframe,
                      "typeof chrome !== 'undefined' && "
                      "typeof chrome.requestAgentAuthentication === 'function'",
                      content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  EXPECT_EQ(true,
            content::EvalJs(
                subframe,
                "typeof chrome !== 'undefined' && "
                "typeof chrome.requestAgentManualAuthentication === 'function'",
                content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  EXPECT_EQ(false,
            content::EvalJs(subframe,
                            "typeof chrome !== 'undefined' && "
                            "typeof chrome.saveAgentPassword !== 'undefined'",
                            content::EXECUTE_SCRIPT_NO_USER_GESTURE));

  base::HistogramTester histograms;

  constexpr char kManualAuthSearchResultHistogram[] =
      "PasswordManager.RemoteActorManualAuthentication.Search.Result";
  constexpr char kManualRequestScript[] = R"(
    chrome.requestAgentManualAuthentication({
      gaiaId: 'gaia_id_123',
      domain: 'example.com',
      taskId: 'search_iframe_manual_task',
      defaultSaveToGpm: true,
    }).then((res) => `${res.status}:${res.reason ?? 'NONE'}`);
  )";

  // Calling either API without a user gesture fails in the subframe even though
  // both `RequireUserActivation` flags are disabled globally.
  EXPECT_EQ(false, content::EvalJs(subframe, kRequestScript,
                                   content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  EXPECT_EQ("FAILED:NONE",
            content::EvalJs(subframe, kManualRequestScript,
                            content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  histograms.ExpectTotalCount(kSearchResultHistogram, 0);
  histograms.ExpectTotalCount(kManualAuthSearchResultHistogram, 0);

  // A user gesture in the parent `www.google.com` frame does NOT activate the
  // child `search.google.com` OOPIF.
  EXPECT_EQ(true, content::EvalJs(main_rfh, "true"));
  EXPECT_EQ(false, content::EvalJs(subframe, kRequestScript,
                                   content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  EXPECT_EQ("FAILED:NONE",
            content::EvalJs(subframe, kManualRequestScript,
                            content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  histograms.ExpectTotalCount(kSearchResultHistogram, 0);
  histograms.ExpectTotalCount(kManualAuthSearchResultHistogram, 0);

  // Invalid `userHasAlreadyConsented` type still throws TypeError.
  EXPECT_EQ(true, content::EvalJs(
                      subframe,
                      "(() => {"
                      "  try {"
                      "    chrome.requestAgentAuthentication("
                      "        'g1', 'example.com', 't1',"
                      "        {userHasAlreadyConsented: 'true'}, () => {});"
                      "    return false;"
                      "  } catch (e) {"
                      "    return e instanceof TypeError;"
                      "  }"
                      "})()",
                      content::EXECUTE_SCRIPT_NO_USER_GESTURE));

  // Calling `requestAgentAuthentication` with a user gesture inside the iframe
  // reaches the browser (returns false because the test profile is unsigned)
  // without consuming transient activation.
  EXPECT_EQ(false, content::EvalJs(subframe, kRequestScript));
  EXPECT_TRUE(subframe->HasTransientUserActivation());
  histograms.ExpectUniqueSample(
      kSearchResultHistogram,
      password_manager::RemoteActorCredentialSharingResult::
          kUserIdentityOrSyncStateInvalid,
      1);

  // Chaining `requestAgentManualAuthentication` on that same unconsumed click
  // reaches the browser (returning ACCOUNT_MISMATCH for the unsigned test
  // profile) and consumes transient activation.
  EXPECT_EQ("FAILED:ACCOUNT_MISMATCH",
            content::EvalJs(subframe, kManualRequestScript,
                            content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  EXPECT_FALSE(subframe->HasTransientUserActivation());
  histograms.ExpectUniqueSample(
      kManualAuthSearchResultHistogram,
      password_manager::RemoteActorManualAuthenticationResult::kAccountMismatch,
      1);

  // Once activation is consumed, calling either API without a fresh click fails
  // without reaching the browser.
  EXPECT_EQ(false, content::EvalJs(subframe, kRequestScript,
                                   content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  EXPECT_EQ("FAILED:NONE",
            content::EvalJs(subframe, kManualRequestScript,
                            content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  histograms.ExpectTotalCount(kSearchResultHistogram, 1);
  histograms.ExpectTotalCount(kManualAuthSearchResultHistogram, 1);
}

IN_PROC_BROWSER_TEST_F(RemoteActorCredentialSharingSearchIframeBrowserTest,
                       DisallowedSubframeTopologiesDoNotExposeOrBindApi) {
  // 1. Nested grandchild iframe (`www.google.com -> www.google.com ->
  //    search.google.com`).
  {
    SCOPED_TRACE("nested grandchild iframe");
    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser(), GURL("https://www.google.com/nested_search_iframe")));
    content::RenderFrameHost* middle =
        content::ChildFrameAt(GetWebContents()->GetPrimaryMainFrame(), 0);
    ASSERT_NE(middle, nullptr);
    content::RenderFrameHost* grandchild = content::ChildFrameAt(middle, 0);
    ASSERT_NE(grandchild, nullptr);
    ASSERT_EQ(grandchild->GetLastCommittedURL(),
              GURL("https://search.google.com/button"));
    ASSERT_FALSE(grandchild->IsErrorDocument());
    EXPECT_EQ(false, content::EvalJs(grandchild, kCheckSearchIframeApiExposed,
                                     content::EXECUTE_SCRIPT_NO_USER_GESTURE));
    ExpectBindReceiverDropsFrame(grandchild);
  }

  // 2. Untrusted embedder (`evil.example -> search.google.com`).
  {
    SCOPED_TRACE("untrusted embedder");
    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser(), GURL("https://evil.example/host_with_search_iframe")));
    content::RenderFrameHost* subframe =
        content::ChildFrameAt(GetWebContents()->GetPrimaryMainFrame(), 0);
    ASSERT_NE(subframe, nullptr);
    ASSERT_EQ(subframe->GetLastCommittedURL(),
              GURL("https://search.google.com/button"));
    ASSERT_FALSE(subframe->IsErrorDocument());
    EXPECT_EQ(false, content::EvalJs(subframe, kCheckSearchIframeApiExposed,
                                     content::EXECUTE_SCRIPT_NO_USER_GESTURE));
    ExpectBindReceiverDropsFrame(subframe);
  }

  // 3. Gemini iframe inside `www.google.com`.
  {
    SCOPED_TRACE("gemini iframe");
    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser(), GURL("https://www.google.com/host_with_gemini_iframe")));
    content::RenderFrameHost* main_rfh =
        GetWebContents()->GetPrimaryMainFrame();
    content::RenderFrameHost* subframe = content::ChildFrameAt(main_rfh, 0);
    ASSERT_NE(subframe, nullptr);
    EXPECT_NE(main_rfh->GetProcess(), subframe->GetProcess());
    EXPECT_EQ(subframe->GetSiteInstance()->GetSecurityPrincipal().GetHost(),
              kAllowedHost);
    EXPECT_EQ(false, content::EvalJs(subframe, kCheckSearchIframeApiExposed,
                                     content::EXECUTE_SCRIPT_NO_USER_GESTURE));
    ExpectBindReceiverDropsFrame(subframe);
  }

  // 4. Sandboxed opaque `search.google.com` iframe.
  {
    SCOPED_TRACE("sandboxed opaque iframe");
    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser(),
        GURL("https://www.google.com/host_with_sandboxed_search_iframe")));
    content::RenderFrameHost* subframe =
        content::ChildFrameAt(GetWebContents()->GetPrimaryMainFrame(), 0);
    ASSERT_NE(subframe, nullptr);
    ASSERT_EQ(subframe->GetLastCommittedURL(),
              GURL("https://search.google.com/button"));
    ASSERT_FALSE(subframe->IsErrorDocument());
    EXPECT_TRUE(subframe->GetLastCommittedOrigin().opaque());
    EXPECT_EQ(false, content::EvalJs(subframe, kCheckSearchIframeApiExposed,
                                     content::EXECUTE_SCRIPT_NO_USER_GESTURE));
    ExpectBindReceiverDropsFrame(subframe);
  }
}

class RemoteActorCredentialSharingSearchIframeDisabledBrowserTest
    : public RemoteActorCredentialSharingSearchIframeBrowserTest {
 public:
  RemoteActorCredentialSharingSearchIframeDisabledBrowserTest()
      : RemoteActorCredentialSharingSearchIframeBrowserTest(
            /*enable_search_iframe=*/false,
            /*enable_origin_isolation=*/true) {}
};

IN_PROC_BROWSER_TEST_F(
    RemoteActorCredentialSharingSearchIframeDisabledBrowserTest,
    KillSwitchDisablesIframeApiWhileKeepingDedicatedProcess) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL("https://www.google.com/host_with_search_iframe")));
  content::RenderFrameHost* main_rfh = GetWebContents()->GetPrimaryMainFrame();
  content::RenderFrameHost* subframe = content::ChildFrameAt(main_rfh, 0);
  ASSERT_NE(subframe, nullptr);

  // One-way decoupling: disabling `kRemoteActorCredentialSharingSearchIframe`
  // keeps `search.google.com` isolated in its own process, while turning off
  // subframe API exposure and Mojo binding.
  EXPECT_NE(main_rfh->GetProcess(), subframe->GetProcess());
  EXPECT_EQ(subframe->GetSiteInstance()->GetSecurityPrincipal().GetHost(),
            kSearchAllowedHost);
  EXPECT_EQ(false, content::EvalJs(subframe, kCheckSearchIframeApiExposed,
                                   content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  ExpectBindReceiverDropsFrame(subframe);
}

class RemoteActorCredentialSharingOriginIsolationDisabledBrowserTest
    : public RemoteActorCredentialSharingSearchIframeBrowserTest {
 public:
  RemoteActorCredentialSharingOriginIsolationDisabledBrowserTest()
      : RemoteActorCredentialSharingSearchIframeBrowserTest(
            /*enable_search_iframe=*/true,
            /*enable_origin_isolation=*/false) {}
};

IN_PROC_BROWSER_TEST_F(
    RemoteActorCredentialSharingOriginIsolationDisabledBrowserTest,
    DisablingOriginIsolationSharesProcessAndDisablesIframeApi) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL("https://www.google.com/host_with_search_iframe")));
  content::RenderFrameHost* main_rfh = GetWebContents()->GetPrimaryMainFrame();
  content::RenderFrameHost* subframe = content::ChildFrameAt(main_rfh, 0);
  ASSERT_NE(subframe, nullptr);
  ASSERT_EQ(subframe->GetLastCommittedURL(),
            GURL("https://search.google.com/button"));
  ASSERT_FALSE(subframe->IsErrorDocument());

  // With both origin isolation and default origin-keyed processes disabled,
  // `search.google.com` shares the `https://google.com` process with
  // `www.google.com` and must not expose or bind the iframe API.
  EXPECT_EQ(main_rfh->GetProcess(), subframe->GetProcess());
  EXPECT_EQ(main_rfh->GetSiteInstance(), subframe->GetSiteInstance());
  EXPECT_EQ(false, content::EvalJs(subframe, kCheckSearchIframeApiExposed,
                                   content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  ExpectBindReceiverDropsFrame(subframe);

  // Main-frame Search API remains unaffected by disabling origin isolation.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL("https://search.google.com/button")));
  EXPECT_EQ(true, content::EvalJs(
                      GetWebContents()->GetPrimaryMainFrame(),
                      "typeof chrome !== 'undefined' && "
                      "typeof chrome.requestAgentAuthentication === 'function'",
                      content::EXECUTE_SCRIPT_NO_USER_GESTURE));
}
