// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/identity/gaia_remote_consent_flow.h"

#include <optional>
#include <string_view>

#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_observer.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/keep_alive_registry/keep_alive_types.h"
#include "components/keep_alive_registry/scoped_keep_alive.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "google_apis/gaia/core_account_id.h"
#include "google_apis/gaia/fake_gaia.h"
#include "google_apis/gaia/gaia_auth_test_util.h"
#include "google_apis/gaia/gaia_id.h"
#include "google_apis/gaia/gaia_switches.h"
#include "google_apis/gaia/gaia_urls.h"
#include "net/cookies/canonical_cookie.h"
#include "net/cookies/cookie_constants.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace extensions {

namespace {

using testing::Eq;

constexpr char kTestEmail[] = "test@example.com";
constexpr GaiaId::Literal kGaiaId("gaia_id_for_test_example.com");
constexpr char kFakeRefreshToken[] = "fake-refersh-token";

constexpr char kTestAuthSIDCookie[] = "fake-auth-SID-cookie";
constexpr char kTestAuthLSIDCookie[] = "fake-auth-LSID-cookie";

net::CanonicalCookie CreateCookie(const GURL& url, const std::string& name) {
  auto cookie = net::CanonicalCookie::CreateSanitizedCookie(
      url, name, "test_value", "." + url.GetHost(), "/", base::Time(),
      base::Time(), base::Time(), true, false,
      net::CookieSameSite::NO_RESTRICTION, net::COOKIE_PRIORITY_DEFAULT,
      std::nullopt, nullptr);
  return *cookie;
}

}  // namespace

class MockGaiaRemoteConsentFlowDelegate
    : public GaiaRemoteConsentFlow::Delegate {
 public:
  MOCK_METHOD1(OnGaiaRemoteConsentFlowFailed,
               void(GaiaRemoteConsentFlow::Failure failure));
  MOCK_METHOD2(OnGaiaRemoteConsentFlowApproved,
               void(const std::string& consent_result, const GaiaId& gaia_id));
};

class GaiaRemoteConsentFlowParamBrowserTest : public InProcessBrowserTest,
                                              public ProfileObserver {
 public:
  GaiaRemoteConsentFlowParamBrowserTest()
      : fake_gaia_test_server_(net::EmbeddedTestServer::TYPE_HTTPS) {
    fake_gaia_test_server()->AddDefaultHandlers(GetChromeTestDataDir());
    fake_gaia_test_server_.RegisterRequestHandler(base::BindRepeating(
        &FakeGaia::HandleRequest, base::Unretained(&fake_gaia_)));
  }

  void SetUp() override {
    ASSERT_TRUE(fake_gaia_test_server_.InitializeAndListen());
    InProcessBrowserTest::SetUp();
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    fake_gaia_test_server_.StartAcceptingConnections();
    fake_gaia_.SetConfigurationHelper(kTestEmail, kTestAuthSIDCookie,
                                      kTestAuthLSIDCookie);
    source_profile_observation_.Observe(browser()->GetProfile());
  }

  void TearDownOnMainThread() override {
    // Destroying GaiaRemoteConsentFlow early to avoid receiving unexpected
    // messages from Observed objects such as the app window.
    flow_.reset();
  }

  void SetUpInProcessBrowserTestFixture() override {
    InProcessBrowserTest::SetUpInProcessBrowserTestFixture();
    const GURL& base_url = fake_gaia_test_server_.base_url();
    base::CommandLine* command_line = base::CommandLine::ForCurrentProcess();
    command_line->AppendSwitch("ignore-certificate-errors");
    command_line->AppendSwitchASCII(switches::kGaiaUrl, base_url.spec());
    command_line->AppendSwitchASCII(switches::kGoogleApisUrl, base_url.spec());
    command_line->AppendSwitchASCII(switches::kOAuth2ClientID, base_url.spec());

    consent_url_ = fake_gaia_test_server()->GetURL("/title1.html");

    fake_gaia_.Initialize();
    fake_gaia_.MapEmailToGaiaId(kTestEmail, kGaiaId);

    FakeGaia::AccessTokenInfo token_info;
    token_info.token = "fake-userinfo-token-1";
    token_info.id_token = kGaiaId.ToString();
    token_info.audience = GaiaUrls::GetInstance()->oauth2_chrome_client_id();
    token_info.email = kTestEmail;
    token_info.any_scope = true;
    token_info.user_id = kGaiaId;
    fake_gaia_.IssueOAuthToken(kFakeRefreshToken, token_info);
  }

  // ProfileObserver:
  void OnProfileWillBeDestroyed(Profile* profile) override {
    // GaiaRemoteConsentFlow holds profile refs, ensure we clear `flow_` in the
    // case profile destruction occurs before test teardown runs to avoid
    // dangling refs.
    flow_.reset();
    source_profile_observation_.Reset();
  }

  CoreAccountInfo CreateFakeAccountInfoAndSetAsPrimary() {
    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(GetProfile());
    CoreAccountInfo account_info = SetPrimaryAccount(
        identity_manager, kTestEmail, signin::ConsentLevel::kSignin);
    SetRefreshTokenForPrimaryAccount(identity_manager, kFakeRefreshToken);

    AccountInfo primary_account_info =
        identity_manager->FindExtendedAccountInfoByAccountId(
            account_info.account_id);
    DCHECK(!primary_account_info.IsEmpty());
    return primary_account_info.GetCoreAccountInfo();
  }

  void CreateGaiaRemoteConsentFlow(
      const GURL& url,
      const std::vector<net::CanonicalCookie>& resolution_cookies = {}) {
    CoreAccountInfo account_info = CreateFakeAccountInfoAndSetAsPrimary();
    ExtensionTokenKey token_key("extension_id", account_info,
                                std::set<std::string>());
    RemoteConsentResolutionData resolution_data;
    resolution_data.url = url;
    resolution_data.cookies = resolution_cookies;

    flow_ = std::make_unique<GaiaRemoteConsentFlow>(&mock(), GetProfile(),
                                                    token_key, resolution_data,
                                                    /*user_gesture=*/true);
  }

  void LaunchAndWaitGaiaRemoteConsentFlow(
      const GURL& url,
      const std::vector<net::CanonicalCookie>& resolution_cookies = {}) {
    CreateGaiaRemoteConsentFlow(url, resolution_cookies);

    content::TestNavigationObserver navigation_observer(url);
    navigation_observer.StartWatchingNewWebContents();

    flow_->Start();

    navigation_observer.Wait();
  }

  void SimulateConsentResult(const std::string& consent_value) {
    // We are able to properly test the JS injected script since we rely on the
    // Gaia Origin to filter out unwanted urls, and in the test we are
    // overriding the value of Gaia Origin, so we can bypass the filter for
    // testing. JS function is properly called but returns nullptr.
    ASSERT_EQ(
        base::Value(),
        content::EvalJs(
            flow()->GetWebAuthFlowForTesting()->web_contents(),
            "window.OAuthConsent.setConsentResult(\"" + consent_value + "\")"));
  }

  MockGaiaRemoteConsentFlowDelegate& mock() {
    return mock_gaia_remote_consent_flow_delegate_;
  }

  net::EmbeddedTestServer* fake_gaia_test_server() {
    return &fake_gaia_test_server_;
  }

  GaiaRemoteConsentFlow* flow() { return flow_.get(); }

  const GURL& consent_url() { return consent_url_; }

 private:
  std::unique_ptr<GaiaRemoteConsentFlow> flow_;
  GURL consent_url_;

  testing::StrictMock<MockGaiaRemoteConsentFlowDelegate>
      mock_gaia_remote_consent_flow_delegate_;

  net::EmbeddedTestServer fake_gaia_test_server_;
  FakeGaia fake_gaia_;

  base::ScopedObservation<Profile, ProfileObserver> source_profile_observation_{
      this};

  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(GaiaRemoteConsentFlowParamBrowserTest,
                       SimulateInvalidConsent) {
  LaunchAndWaitGaiaRemoteConsentFlow(consent_url());

  EXPECT_CALL(mock(),
              OnGaiaRemoteConsentFlowFailed(
                  GaiaRemoteConsentFlow::Failure::INVALID_CONSENT_RESULT));
  SimulateConsentResult("invalid_consent");
}

IN_PROC_BROWSER_TEST_F(GaiaRemoteConsentFlowParamBrowserTest, SimulateNoGrant) {
  LaunchAndWaitGaiaRemoteConsentFlow(consent_url());

  EXPECT_CALL(mock(), OnGaiaRemoteConsentFlowFailed(
                          GaiaRemoteConsentFlow::Failure::NO_GRANT));
  std::string declined_consent = gaia::GenerateOAuth2MintTokenConsentResult(
      /*approved=*/false, "consent_not_granted", kGaiaId);
  SimulateConsentResult(declined_consent);
}

IN_PROC_BROWSER_TEST_F(GaiaRemoteConsentFlowParamBrowserTest,
                       SimulateAccessGranted) {
  LaunchAndWaitGaiaRemoteConsentFlow(consent_url());

  std::string approved_consent = gaia::GenerateOAuth2MintTokenConsentResult(
      /*approved=*/true, "consent_granted", kGaiaId);
  EXPECT_CALL(mock(),
              OnGaiaRemoteConsentFlowApproved(approved_consent, Eq(kGaiaId)));
  SimulateConsentResult(approved_consent);
}

IN_PROC_BROWSER_TEST_F(GaiaRemoteConsentFlowParamBrowserTest,
                       SimulateAccessGrantedWithCookies) {
  LaunchAndWaitGaiaRemoteConsentFlow(consent_url(),
                                     {CreateCookie(consent_url(), "cookie1"),
                                      CreateCookie(consent_url(), "cookie2")});

  std::string approved_consent = gaia::GenerateOAuth2MintTokenConsentResult(
      /*approved=*/true, "consent_granted", kGaiaId);
  EXPECT_CALL(mock(),
              OnGaiaRemoteConsentFlowApproved(approved_consent, Eq(kGaiaId)));
  SimulateConsentResult(approved_consent);
}

IN_PROC_BROWSER_TEST_F(GaiaRemoteConsentFlowParamBrowserTest,
                       SimulateProfileShutdownWhileLoading) {
  // We want to interrupt the flow before `auth_url` gets loaded. To ensure that
  // an URL doesn't load prematurely, use a default test URL that never returns
  // a response.
  CreateGaiaRemoteConsentFlow(fake_gaia_test_server()->GetURL("/hung"));
  flow()->Start();
  // Delegate shouldn't be called after the profile is destroyed.
  EXPECT_CALL(mock(), OnGaiaRemoteConsentFlowFailed).Times(0);
  auto keep_alive = std::make_unique<ScopedKeepAlive>(
      KeepAliveOrigin::BROWSER, KeepAliveRestartOption::DISABLED);
  CloseBrowserSynchronously(browser());
  base::SingleThreadTaskRunner::GetCurrentDefault()->DeleteSoon(
      FROM_HERE, std::move(keep_alive));
}

// Regression test for crbug.com/581302318: ensure that page-defined accessors
// or Proxy traps on `window.OAuthConsent` are not invoked synchronously during
// `GoogleAccountsPrivateApiExtension::InjectScript()` (which could otherwise
// detach the frame and destroy `GoogleAccountsPrivateApiExtension` while
// `InjectScript()` is still on the stack).
IN_PROC_BROWSER_TEST_F(GaiaRemoteConsentFlowParamBrowserTest,
                       ShouldNotRunScriptDuringInstall) {
  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(content::NavigateToURL(web_contents, consent_url()));

  // Confirm that GoogleAccountsPrivateApiExtension::InjectScript() is active
  // on `consent_url()`.
  ASSERT_EQ(true,
            content::EvalJs(
                web_contents,
                "typeof window.OAuthConsent === 'object' && "
                "typeof window.OAuthConsent.setConsentResult === 'function'"));

  constexpr std::string_view kScript = R"(
    (async () => {
      let callbackCalls = 0;

      async function runCase(armTarget) {
        const target = document.createElement('iframe');
        target.setAttribute('sandbox', 'allow-same-origin');
        target.srcdoc =
            '<iframe srcdoc="<iframe name=below></iframe>"></iframe>';
        await new Promise(r => {
          target.onload = r;
          document.body.appendChild(target);
        });

        const child = window.open('', 'below').parent;
        child.name = 'chrome';
        let armed = false;
        let alreadyInstalled = false;
        Object.defineProperty(child, 'loadTimes', {
          configurable: true,
          set() {
            armed = true;
            alreadyInstalled = Boolean(
                Object.getOwnPropertyDescriptor(
                    target.contentWindow, 'OAuthConsent'));
            armTarget(target);
          },
        });

        // Trigger lazy main-world initialization of `target`.
        void target.contentWindow;
        target.remove();

        if (!armed) {
          throw new Error(
              'loadTimes setter did not run during target initialization');
        }
        if (alreadyInstalled) {
          throw new Error(
              'OAuthConsent was already installed before armTarget ran');
        }
      }

      // Case 1: Own getter on `window.OAuthConsent` that removes the frame.
      await runCase((target) => {
        Object.defineProperty(target.contentWindow, 'OAuthConsent', {
          configurable: true,
          get() {
            callbackCalls++;
            target.remove();
            return {};
          },
        });
      });

      // Case 2: Foreign-realm object with a `setConsentResult` setter.
      await runCase((target) => {
        const hook = {};
        Object.defineProperty(hook, 'setConsentResult', {
          configurable: true,
          set() {
            callbackCalls++;
            target.remove();
          },
        });
        Object.defineProperty(target.contentWindow, 'OAuthConsent', {
          configurable: true,
          value: hook,
        });
      });

      // Case 3: Same-realm object with a `setConsentResult` setter.
      await runCase((target) => {
        const hook = new target.contentWindow.Object();
        target.contentWindow.Object.defineProperty(
            hook, 'setConsentResult', {
              configurable: true,
              set() {
                callbackCalls++;
                target.remove();
              },
            });
        Object.defineProperty(target.contentWindow, 'OAuthConsent', {
          configurable: true,
          value: hook,
        });
      });

      // Case 4: Same-realm Proxy with a `defineProperty` trap.
      await runCase((target) => {
        const proxy = new target.contentWindow.Proxy({}, {
          defineProperty() {
            callbackCalls++;
            target.remove();
            return true;
          },
        });
        Object.defineProperty(target.contentWindow, 'OAuthConsent', {
          configurable: true,
          value: proxy,
        });
      });

      // Case 5: Accessor on `Object.prototype.OAuthConsent`.
      await runCase((target) => {
        target.contentWindow.Object.defineProperty(
            target.contentWindow.Object.prototype, 'OAuthConsent', {
              configurable: true,
              get() {
                callbackCalls++;
                target.remove();
                return {};
              },
              set() {
                callbackCalls++;
                target.remove();
              },
            });
      });

      // Case 6: Non-configurable non-object `window.OAuthConsent` (should bail
      // out cleanly rather than CHECK-crashing).
      await runCase((target) => {
        Object.defineProperty(target.contentWindow, 'OAuthConsent', {
          configurable: false,
          writable: false,
          value: null,
        });
      });

      return callbackCalls;
    })()
  )";

  EXPECT_EQ(0, content::EvalJs(web_contents, kScript));
}

}  // namespace extensions
