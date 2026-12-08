// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <atomic>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/json/json_writer.h"
#include "base/strings/escape.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/content_settings/cookie_settings_factory.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/prefs/session_startup_pref.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/sessions/session_data_deleter.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/omnibox/omnibox_view.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/search_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/base/web_feature_histogram_tester.h"
#include "components/content_settings/core/browser/cookie_settings.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_pattern.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/metrics/content/subprocess_metrics_provider.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "components/unexportable_keys/features.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "extensions/buildflags/buildflags.h"
#include "net/base/features.h"
#include "net/cookies/canonical_cookie_test_helpers.h"
#include "net/device_bound_sessions/session_access.h"
#include "net/device_bound_sessions/session_key.h"
#include "net/device_bound_sessions/session_usage.h"
#include "net/device_bound_sessions/test_support.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "services/network/public/cpp/network_switches.h"
#include "services/network/public/mojom/cookie_manager.mojom.h"
#include "services/network/public/mojom/device_bound_sessions.mojom.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/mojom/use_counter/metrics/web_feature.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"
#if BUILDFLAG(ENABLE_EXTENSIONS)
#include "chrome/browser/extensions/chrome_test_extension_loader.h"
#include "chrome/browser/extensions/scoped_test_mv2_enabler.h"
#include "extensions/browser/browsertest_util.h"
#include "extensions/test/test_extension_dir.h"
#endif

using net::device_bound_sessions::SessionAccess;
using net::device_bound_sessions::SessionKey;

namespace {

class DeviceBoundSessionAccessObserver : public content::WebContentsObserver {
 public:
  DeviceBoundSessionAccessObserver(
      content::WebContents* web_contents,
      base::RepeatingCallback<void(const SessionAccess&)> on_access_callback)
      : WebContentsObserver(web_contents),
        on_access_callback_(std::move(on_access_callback)) {}

  void OnDeviceBoundSessionAccessed(content::NavigationHandle* navigation,
                                    const SessionAccess& access) override {
    on_access_callback_.Run(access);
  }
  void OnDeviceBoundSessionAccessed(content::RenderFrameHost* rfh,
                                    const SessionAccess& access) override {
    on_access_callback_.Run(access);
  }

 private:
  base::RepeatingCallback<void(const SessionAccess&)> on_access_callback_;
};

class DeviceBoundSessionBrowserTest : public InProcessBrowserTest {
 public:
  DeviceBoundSessionBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        {net::features::kDeviceBoundSessions,
         net::features::kDeviceBoundSessionsBypassDeferralsForRefreshRequests,
         unexportable_keys::
             kEnableBoundSessionCredentialsSoftwareKeysForManualTesting},
        {});
  }

  void SetUp() override {
    // Listen before the command line is set up, so that subclasses can map
    // hosts to the server's port in `SetUpCommandLine()`.
    embedded_https_test_server().SetSSLConfig(
        net::EmbeddedTestServer::CERT_TEST_NAMES);
    ASSERT_TRUE(embedded_https_test_server().InitializeAndListen());
    InProcessBrowserTest::SetUp();
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    embedded_https_test_server().RegisterRequestHandler(
        net::device_bound_sessions::GetTestRequestHandler(GetURL("/")));
    embedded_https_test_server().StartAcceptingConnections();
  }

  virtual GURL GetURL(std::string_view relative_url) {
    // We use one of the SSL certificates configured by CERT_TEST_NAMES
    // so we can do a DBSC session in a secure context.
    return GetURLForHost("a.test", relative_url);
  }

  GURL GetURLForHost(std::string_view host, std::string_view relative_url) {
    return embedded_https_test_server().GetURL(host, relative_url);
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitchASCII(
        "origin-trial-public-key",
        net::device_bound_sessions::kTestOriginTrialPublicKey);
  }

  bool NavigateToUrl(GURL url) {
    EXPECT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
    return WasLatestNavigationValid();
  }

  // Registers a session for `GetURL("/")` and waits for it to exist. Optional
  // `query` is appended to `/resource_triggered_dbsc_registration`.
  void RegisterSession(std::string_view query = "") {
    base::test::TestFuture<SessionAccess> future;
    DeviceBoundSessionAccessObserver observer(
        browser()->tab_strip_model()->GetActiveWebContents(),
        future.GetRepeatingCallback<const SessionAccess&>());
    ASSERT_TRUE(NavigateToUrl(GetURL(
        query.empty() ? std::string("/resource_triggered_dbsc_registration")
                      : base::StrCat({"/resource_triggered_dbsc_registration?",
                                      query}))));
    ASSERT_TRUE(future.Wait());
  }

  std::vector<SessionKey> GetAllSessions() {
    base::test::TestFuture<const std::vector<SessionKey>&> future;
    browser()
        ->GetProfile()
        ->GetDefaultStoragePartition()
        ->GetDeviceBoundSessionManager()
        ->GetAllSessions(future.GetCallback());
    return future.Get();
  }

  void SetDefaultCookieSetting(ContentSetting setting) {
    CookieSettingsFactory::GetForProfile(browser()->GetProfile())
        ->SetDefaultCookieSetting(setting);
  }

  void SetCookieSettingForHost(std::string_view host, ContentSetting setting) {
    HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
        ->SetContentSettingCustomScope(
            ContentSettingsPattern::FromString(std::string(host)),
            ContentSettingsPattern::Wildcard(), ContentSettingsType::COOKIES,
            setting);
  }

  void RunDeleteOnExit() {
    base::RunLoop run_loop;
    SessionDataDeleter deleter(browser()->GetProfile());
    deleter.DeleteSessionOnlyData(/*skip_session_cookies=*/false,
                                  run_loop.QuitClosure());
    run_loop.Run();
  }

  // Clears device bound sessions through the `StorageKey` overload of
  // `StoragePartition::ClearData()`, which is what DevTools
  // Storage.clearDataForStorageKey uses.
  void ClearDataForStorageKey(const GURL& url) {
    base::RunLoop run_loop;
    browser()->GetProfile()->GetDefaultStoragePartition()->ClearData(
        content::StoragePartition::REMOVE_DATA_MASK_DEVICE_BOUND_SESSIONS,
        blink::StorageKey::CreateFirstParty(url::Origin::Create(url)),
        base::Time(), base::Time::Max(), run_loop.QuitClosure());
    run_loop.Run();
  }

 private:
  bool WasLatestNavigationValid() {
    content::WebContents* tab =
        browser()->tab_strip_model()->GetActiveWebContents();
    return tab->GetController().GetLastCommittedEntry()->GetPageType() ==
           content::PAGE_TYPE_NORMAL;
  }

  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(DeviceBoundSessionBrowserTest,
                       AccessCalledOnRegistrationFromNavigation) {
  base::test::TestFuture<SessionAccess> future;
  DeviceBoundSessionAccessObserver observer(
      browser()->tab_strip_model()->GetActiveWebContents(),
      future.GetRepeatingCallback<const SessionAccess&>());
  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(NavigateToUrl(GetURL("/dbsc_login_page")));
  ASSERT_TRUE(
      content::ExecJs(web_contents, "document.location = \"/dbsc_required\""));

  SessionAccess access = future.Take();
  EXPECT_EQ(access.session_key.site, net::SchemefulSite(GetURL("/")));
  EXPECT_EQ(access.session_key.id, SessionKey::Id("session_id"));
}

IN_PROC_BROWSER_TEST_F(DeviceBoundSessionBrowserTest,
                       AccessCalledOnRegistrationFromResource) {
  base::test::TestFuture<SessionAccess> future;
  DeviceBoundSessionAccessObserver observer(
      browser()->tab_strip_model()->GetActiveWebContents(),
      future.GetRepeatingCallback<const SessionAccess&>());
  ASSERT_TRUE(NavigateToUrl(GetURL("/resource_triggered_dbsc_registration")));

  SessionAccess access = future.Take();
  EXPECT_EQ(access.session_key.site, net::SchemefulSite(GetURL("/")));
  EXPECT_EQ(access.session_key.id, SessionKey::Id("session_id"));

  EXPECT_THAT(GetCanonicalCookies(browser()
                                      ->tab_strip_model()
                                      ->GetActiveWebContents()
                                      ->GetBrowserContext(),
                                  GetURL("/dbsc_required")),
              testing::Contains(net::MatchesCookieWithName("auth_cookie")));
}

IN_PROC_BROWSER_TEST_F(DeviceBoundSessionBrowserTest, UseCounterOnNavigation) {
  WebFeatureHistogramTester histograms;

  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(NavigateToUrl(GetURL("/dbsc_login_page")));
  ASSERT_TRUE(
      content::ExecJs(web_contents, "document.location = \"/dbsc_required\""));

  // Navigate away in order to flush use counters.
  ASSERT_TRUE(NavigateToUrl(GURL(url::kAboutBlankURL)));

  EXPECT_EQ(histograms.GetCount(
                blink::mojom::WebFeature::kDeviceBoundSessionRegistered),
            1);
}

// A default cookie setting of delete-on-exit deletes the session.
IN_PROC_BROWSER_TEST_F(DeviceBoundSessionBrowserTest, DeleteOnExitDefault) {
  RegisterSession();
  ASSERT_THAT(GetAllSessions(), testing::SizeIs(1));

  SetDefaultCookieSetting(CONTENT_SETTING_SESSION_ONLY);
  RunDeleteOnExit();

  EXPECT_THAT(GetAllSessions(), testing::IsEmpty());
}

// An allow exception for the session's site keeps the session when the
// default is delete-on-exit.
IN_PROC_BROWSER_TEST_F(DeviceBoundSessionBrowserTest,
                       DeleteOnExitDefaultWithAllowException) {
  RegisterSession();
  ASSERT_THAT(GetAllSessions(), testing::SizeIs(1));

  SetDefaultCookieSetting(CONTENT_SETTING_SESSION_ONLY);
  SetCookieSettingForHost(GetURL("/").host(), CONTENT_SETTING_ALLOW);
  RunDeleteOnExit();

  EXPECT_THAT(GetAllSessions(),
              testing::ElementsAre(testing::Field(
                  &SessionKey::site, net::SchemefulSite(GetURL("/")))));
}

// Delete-on-exit for an unrelated site must not delete this site's session.
IN_PROC_BROWSER_TEST_F(DeviceBoundSessionBrowserTest,
                       DeleteOnExitForOtherSiteKeepsSession) {
  RegisterSession();
  ASSERT_THAT(GetAllSessions(), testing::SizeIs(1));

  SetCookieSettingForHost("b.test", CONTENT_SETTING_SESSION_ONLY);
  RunDeleteOnExit();

  EXPECT_THAT(GetAllSessions(),
              testing::ElementsAre(testing::Field(
                  &SessionKey::site, net::SchemefulSite(GetURL("/")))));
}

// Delete-on-exit for the session's site deletes the session.
IN_PROC_BROWSER_TEST_F(DeviceBoundSessionBrowserTest,
                       DeleteOnExitForSessionSiteDeletesSession) {
  RegisterSession();
  ASSERT_THAT(GetAllSessions(), testing::SizeIs(1));

  SetCookieSettingForHost(GetURL("/").host(), CONTENT_SETTING_SESSION_ONLY);
  RunDeleteOnExit();

  EXPECT_THAT(GetAllSessions(), testing::IsEmpty());
}

// Clearing data for the session's storage key deletes the session.
IN_PROC_BROWSER_TEST_F(DeviceBoundSessionBrowserTest,
                       ClearDataForStorageKeyDeletesSession) {
  RegisterSession();
  ASSERT_THAT(GetAllSessions(), testing::SizeIs(1));

  ClearDataForStorageKey(GetURL("/"));

  EXPECT_THAT(GetAllSessions(), testing::IsEmpty());
}

// Clearing data for another storage key keeps the session.
IN_PROC_BROWSER_TEST_F(DeviceBoundSessionBrowserTest,
                       ClearDataForOtherStorageKeyKeepsSession) {
  RegisterSession();
  ASSERT_THAT(GetAllSessions(), testing::SizeIs(1));

  ClearDataForStorageKey(GURL("https://b.test/"));

  EXPECT_THAT(GetAllSessions(),
              testing::ElementsAre(testing::Field(
                  &SessionKey::site, net::SchemefulSite(GetURL("/")))));
}

// Restarts the browser between a PRE_ test and the main test. A session keeps
// the origin it was registered on, but the test server listens on a new port
// after a restart, so these tests use port-less URLs and map `a.test` to the
// server through the host resolver.
class DeviceBoundSessionRestartBrowserTest
    : public DeviceBoundSessionBrowserTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    DeviceBoundSessionBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitchASCII(
        network::switches::kHostResolverRules,
        "MAP a.test " +
            embedded_https_test_server().host_port_pair().ToString());
  }

  GURL GetURL(std::string_view relative_url) override {
    return GURL("https://a.test").Resolve(relative_url);
  }

  std::vector<net::CanonicalCookie> GetBoundCookies() {
    std::vector<net::CanonicalCookie> cookies =
        GetCanonicalCookies(browser()->GetProfile(), GetURL("/"));
    std::erase_if(cookies, [](const net::CanonicalCookie& cookie) {
      return cookie.Name() != "auth_cookie";
    });
    return cookies;
  }
};

// Session cookies don't survive a restart unless the last session is restored.
// The session must survive it, and the next request must restore its bound
// cookie, which the test server sets without an expiry.
IN_PROC_BROWSER_TEST_F(DeviceBoundSessionRestartBrowserTest,
                       PRE_SessionCookieClearedOnRestartKeepsSession) {
  // Restoring the last session would also restore session cookies.
  SessionStartupPref::SetStartupPref(
      browser()->GetProfile(), SessionStartupPref(SessionStartupPref::DEFAULT));

  RegisterSession();

  std::vector<net::CanonicalCookie> bound_cookies = GetBoundCookies();
  ASSERT_THAT(bound_cookies, testing::SizeIs(1));
  ASSERT_FALSE(bound_cookies[0].IsPersistent());
}

IN_PROC_BROWSER_TEST_F(DeviceBoundSessionRestartBrowserTest,
                       SessionCookieClearedOnRestartKeepsSession) {
  EXPECT_THAT(GetAllSessions(),
              testing::ElementsAre(testing::Field(
                  &SessionKey::site, net::SchemefulSite(GetURL("/")))));
  EXPECT_THAT(GetBoundCookies(), testing::IsEmpty());

  // The next request is deferred, and the refresh restores the bound cookie.
  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  base::HistogramTester histogram_tester;
  ASSERT_TRUE(NavigateToUrl(GetURL("/ensure_authenticated")));
  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  histogram_tester.ExpectBucketCount(
      "Net.DeviceBoundSessions.RequestDeferralDecision3",
      net::device_bound_sessions::SessionUsage::kDeferred, 1);
  EXPECT_THAT(GetBoundCookies(), testing::SizeIs(1));
}

IN_PROC_BROWSER_TEST_F(DeviceBoundSessionBrowserTest, UseCounterOnResource) {
  WebFeatureHistogramTester histograms;

  base::test::TestFuture<SessionAccess> future;
  DeviceBoundSessionAccessObserver observer(
      browser()->tab_strip_model()->GetActiveWebContents(),
      future.GetRepeatingCallback<const SessionAccess&>());
  ASSERT_TRUE(NavigateToUrl(GetURL("/resource_triggered_dbsc_registration")));

  ASSERT_TRUE(future.Wait());

  // Navigate away in order to flush use counters.
  ASSERT_TRUE(NavigateToUrl(GURL(url::kAboutBlankURL)));

  EXPECT_EQ(histograms.GetCount(
                blink::mojom::WebFeature::kDeviceBoundSessionRegistered),
            1);
}

IN_PROC_BROWSER_TEST_F(DeviceBoundSessionBrowserTest,
                       UseCounterForNotDeferred) {
  WebFeatureHistogramTester histograms;

  base::test::TestFuture<SessionAccess> future;
  DeviceBoundSessionAccessObserver observer(
      browser()->tab_strip_model()->GetActiveWebContents(),
      future.GetRepeatingCallback<const SessionAccess&>());
  ASSERT_TRUE(NavigateToUrl(GetURL("/resource_triggered_dbsc_registration")));

  ASSERT_TRUE(future.Wait());

  ASSERT_TRUE(NavigateToUrl(GetURL("/ensure_authenticated")));

  // Navigate away in order to flush use counters.
  ASSERT_TRUE(NavigateToUrl(GURL(url::kAboutBlankURL)));

  EXPECT_EQ(histograms.GetCount(
                blink::mojom::WebFeature::kDeviceBoundSessionRequestInScope),
            1);
  EXPECT_EQ(histograms.GetCount(
                blink::mojom::WebFeature::kDeviceBoundSessionRequestDeferral),
            0);
}

IN_PROC_BROWSER_TEST_F(DeviceBoundSessionBrowserTest, UseCounterForDeferred) {
  WebFeatureHistogramTester histograms;

  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  {
    base::test::TestFuture<SessionAccess> future;
    DeviceBoundSessionAccessObserver observer(
        web_contents, future.GetRepeatingCallback<const SessionAccess&>());
    ASSERT_TRUE(NavigateToUrl(GetURL("/resource_triggered_dbsc_registration")));
    ASSERT_TRUE(future.Wait());
  }

  // Force a refresh
  ASSERT_TRUE(
      content::ExecJs(web_contents, "cookieStore.delete('auth_cookie')"));
  ASSERT_TRUE(NavigateToUrl(GetURL("/ensure_authenticated")));

  // Navigate away in order to flush use counters.
  ASSERT_TRUE(NavigateToUrl(GURL(url::kAboutBlankURL)));

  EXPECT_EQ(histograms.GetCount(
                blink::mojom::WebFeature::kDeviceBoundSessionRequestInScope),
            1);
  EXPECT_EQ(histograms.GetCount(
                blink::mojom::WebFeature::kDeviceBoundSessionRequestDeferral),
            1);
}

IN_PROC_BROWSER_TEST_F(DeviceBoundSessionBrowserTest,
                       UseCounterForMultipleRequestsOnePage) {
  WebFeatureHistogramTester histograms;

  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  {
    base::test::TestFuture<SessionAccess> future;
    DeviceBoundSessionAccessObserver observer(
        web_contents, future.GetRepeatingCallback<const SessionAccess&>());
    ASSERT_TRUE(NavigateToUrl(GetURL("/resource_triggered_dbsc_registration")));
    ASSERT_TRUE(future.Wait());
  }

  // Make several requests with JS
  ASSERT_TRUE(content::ExecJs(web_contents, "fetch('/ensure_authenticated')"));
  ASSERT_TRUE(content::ExecJs(web_contents, "fetch('/ensure_authenticated')"));
  ASSERT_TRUE(content::ExecJs(web_contents, "fetch('/ensure_authenticated')"));

  // Navigate away in order to flush use counters.
  ASSERT_TRUE(NavigateToUrl(GURL(url::kAboutBlankURL)));

  // Expect only one use counter
  EXPECT_EQ(histograms.GetCount(
                blink::mojom::WebFeature::kDeviceBoundSessionRequestInScope),
            1);
}

IN_PROC_BROWSER_TEST_F(DeviceBoundSessionBrowserTest,
                       UseCounterForMultipleRequestsTwoPages) {
  WebFeatureHistogramTester histograms;

  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  {
    base::test::TestFuture<SessionAccess> future;
    DeviceBoundSessionAccessObserver observer(
        web_contents, future.GetRepeatingCallback<const SessionAccess&>());
    ASSERT_TRUE(NavigateToUrl(GetURL("/resource_triggered_dbsc_registration")));
    ASSERT_TRUE(future.Wait());
  }

  // Make several requests with JS
  ASSERT_TRUE(content::ExecJs(web_contents, "fetch('/ensure_authenticated')"));
  ASSERT_TRUE(content::ExecJs(web_contents, "fetch('/ensure_authenticated')"));
  ASSERT_TRUE(content::ExecJs(web_contents, "fetch('/ensure_authenticated')"));

  // Navigate again
  ASSERT_TRUE(NavigateToUrl(GetURL("/ensure_authenticated")));

  // Make several more in-scope requests
  ASSERT_TRUE(content::ExecJs(web_contents, "fetch('/ensure_authenticated')"));
  ASSERT_TRUE(content::ExecJs(web_contents, "fetch('/ensure_authenticated')"));
  ASSERT_TRUE(content::ExecJs(web_contents, "fetch('/ensure_authenticated')"));

  // Navigate away in order to flush use counters.
  ASSERT_TRUE(NavigateToUrl(GURL(url::kAboutBlankURL)));

  // Expect two use counters, one for each page load
  EXPECT_EQ(histograms.GetCount(
                blink::mojom::WebFeature::kDeviceBoundSessionRequestInScope),
            2);
}

IN_PROC_BROWSER_TEST_F(DeviceBoundSessionBrowserTest, NotDeferredLogs) {
  base::HistogramTester histogram_tester;

  base::test::TestFuture<SessionAccess> future;
  DeviceBoundSessionAccessObserver observer(
      browser()->tab_strip_model()->GetActiveWebContents(),
      future.GetRepeatingCallback<const SessionAccess&>());
  ASSERT_TRUE(NavigateToUrl(GetURL("/resource_triggered_dbsc_registration")));

  ASSERT_TRUE(future.Wait());

  ASSERT_TRUE(NavigateToUrl(GetURL("/ensure_authenticated")));

  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  histogram_tester.ExpectBucketCount(
      "Net.DeviceBoundSessions.RequestDeferralDecision3",
      /*sample=*/
      net::device_bound_sessions::SessionUsage::kInScopeRefreshNotYetNeeded,
      /*expected_count=*/1);
}

IN_PROC_BROWSER_TEST_F(DeviceBoundSessionBrowserTest, DeferredLogs) {
  base::HistogramTester histogram_tester;

  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  {
    base::test::TestFuture<SessionAccess> future;
    DeviceBoundSessionAccessObserver observer(
        web_contents, future.GetRepeatingCallback<const SessionAccess&>());
    ASSERT_TRUE(NavigateToUrl(GetURL("/resource_triggered_dbsc_registration")));
    ASSERT_TRUE(future.Wait());
  }

  // Force a refresh.
  ASSERT_TRUE(
      content::ExecJs(web_contents, "cookieStore.delete('auth_cookie')"));
  ASSERT_TRUE(NavigateToUrl(GetURL("/ensure_authenticated")));

  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  histogram_tester.ExpectBucketCount(
      "Net.DeviceBoundSessions.RequestDeferralDecision3",
      /*sample=*/net::device_bound_sessions::SessionUsage::kDeferred,
      /*expected_count=*/1);
}

IN_PROC_BROWSER_TEST_F(DeviceBoundSessionBrowserTest,
                       OneSessionDeferredOneNot) {
  base::HistogramTester histogram_tester;

  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  // Create session 1.
  {
    base::test::TestFuture<SessionAccess> future;
    DeviceBoundSessionAccessObserver observer(
        web_contents, future.GetRepeatingCallback<const SessionAccess&>());
    ASSERT_TRUE(NavigateToUrl(GetURL("/resource_triggered_dbsc_registration")));
    ASSERT_TRUE(future.Wait());
  }
  // Create session 2.
  {
    base::test::TestFuture<SessionAccess> future;
    DeviceBoundSessionAccessObserver observer(
        web_contents, future.GetRepeatingCallback<const SessionAccess&>());
    ASSERT_TRUE(
        NavigateToUrl(GetURL("/resource_triggered_dbsc_registration?session_id="
                             "session2&cookie_name=cookie2")));
    ASSERT_TRUE(future.Wait());
  }

  // Set up proactive refresh for session 2.
  ASSERT_TRUE(content::ExecJs(
      web_contents,
      "cookieStore.set({name: 'cookie2', value: 'abcdef0123', expires: "
      "Date.now() + 60000, sameSite: 'strict', secure: true})"));
  ASSERT_TRUE(NavigateToUrl(GetURL("/ensure_authenticated")));
  // We get a proactive refresh attempted log.
  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  histogram_tester.ExpectBucketCount(
      "Net.DeviceBoundSessions.RequestDeferralDecision3",
      /*sample=*/net::device_bound_sessions::SessionUsage::kDeferred,
      /*expected_count=*/0);
  histogram_tester.ExpectBucketCount(
      "Net.DeviceBoundSessions.RequestDeferralDecision3",
      /*sample=*/
      net::device_bound_sessions::SessionUsage::
          kInScopeProactiveRefreshAttempted,
      /*expected_count=*/1);

  // Set up proactive refresh for session 2 and force a deferred refresh for
  // session 1.
  ASSERT_TRUE(
      content::ExecJs(web_contents, "cookieStore.delete('auth_cookie')"));
  ASSERT_TRUE(content::ExecJs(
      web_contents,
      "cookieStore.set({name: 'cookie2', value: 'abcdef0123', expires: "
      "Date.now() + 60000, sameSite: 'none', secure: true})"));
  ASSERT_TRUE(NavigateToUrl(GetURL("/ensure_authenticated")));
  // We get a deferred log but no additional proactive refresh log because the
  // deferred log takes precedence.
  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  histogram_tester.ExpectBucketCount(
      "Net.DeviceBoundSessions.RequestDeferralDecision3",
      /*sample=*/net::device_bound_sessions::SessionUsage::kDeferred,
      /*expected_count=*/1);
  histogram_tester.ExpectBucketCount(
      "Net.DeviceBoundSessions.RequestDeferralDecision3",
      /*sample=*/
      net::device_bound_sessions::SessionUsage::
          kInScopeProactiveRefreshAttempted,
      /*expected_count=*/1);
}

IN_PROC_BROWSER_TEST_F(DeviceBoundSessionBrowserTest,
                       RefreshWithoutResigningMultipleTimes) {
  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  // Register a session. When "OriginTrialFeedback" is enabled, this triggers
  // one signing occurrence.
  {
    base::test::TestFuture<SessionAccess> future;
    DeviceBoundSessionAccessObserver observer(
        web_contents, future.GetRepeatingCallback<const SessionAccess&>());
    ASSERT_TRUE(NavigateToUrl(GetURL("/resource_triggered_dbsc_registration")));
    ASSERT_TRUE(future.Wait());
  }
  // Set an early challenge.
  ASSERT_TRUE(
      NavigateToUrl(GetURL("/set_early_challenge?consistent_challenge")));

  // Force a refresh 6 times with the same challenge.
  for (size_t i = 0; i < 6; i++) {
    ASSERT_TRUE(
        content::ExecJs(web_contents, "cookieStore.delete('auth_cookie')"));
    ASSERT_TRUE(NavigateToUrl(GetURL("/ensure_authenticated")));
  }

  // Force one more refresh.
  ASSERT_TRUE(
      content::ExecJs(web_contents, "cookieStore.delete('auth_cookie')"));
  // The signing quota is not exceeded because the consistent challenge
  // has allowed reusing the stored signed challenge.
  ASSERT_TRUE(NavigateToUrl(GetURL("/ensure_authenticated")));
}

IN_PROC_BROWSER_TEST_F(DeviceBoundSessionBrowserTest,
                       RefreshWithResigningMultipleTimes) {
  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  // Register a session. This causes the first signing, only when
  // "OriginTrialFeedback" is enabled.
  {
    base::test::TestFuture<SessionAccess> future;
    DeviceBoundSessionAccessObserver observer(
        web_contents, future.GetRepeatingCallback<const SessionAccess&>());
    ASSERT_TRUE(NavigateToUrl(GetURL("/resource_triggered_dbsc_registration")));
    ASSERT_TRUE(future.Wait());
  }

  // Force a refresh 5 times with different early challenges for each.
  for (size_t i = 0; i < 5; i++) {
    ASSERT_TRUE(NavigateToUrl(
        GetURL("/set_early_challenge?challenge" + base::NumberToString(i))));
    ASSERT_TRUE(
        content::ExecJs(web_contents, "cookieStore.delete('auth_cookie')"));
    ASSERT_TRUE(NavigateToUrl(GetURL("/ensure_authenticated")));
  }

  // The initial registration signing counts towards the quota, so the next
  // refresh hits the quota.
  ASSERT_TRUE(NavigateToUrl(GetURL("/set_early_challenge?challenge5")));
  ASSERT_TRUE(
      content::ExecJs(web_contents, "cookieStore.delete('auth_cookie')"));
  // This hits the signing quota.
  std::string signing_quota_query_param = base::EscapeQueryParamValue(
      "quota_exceeded;session_identifier=\"session_id\"", /*use_plus=*/false);
  ASSERT_FALSE(NavigateToUrl(GetURL("/ensure_authenticated?debug_header=" +
                                    signing_quota_query_param)));
}

IN_PROC_BROWSER_TEST_F(DeviceBoundSessionBrowserTest,
                       RefreshRequestPassesChallenge) {
  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);

  // Register session.
  // We use a query param that will trigger a challenge on refresh.
  {
    base::test::TestFuture<SessionAccess> future;
    DeviceBoundSessionAccessObserver observer(
        web_contents, future.GetRepeatingCallback<const SessionAccess&>());
    ASSERT_TRUE(
        NavigateToUrl(GetURL("/resource_triggered_dbsc_registration?trigger_"
                             "challenge=test_challenge")));
    ASSERT_TRUE(future.Wait());
  }

  // Force a refresh that will require signing a challenge.
  ASSERT_TRUE(
      content::ExecJs(web_contents, "cookieStore.delete('auth_cookie')"));
  ASSERT_TRUE(NavigateToUrl(GetURL("/ensure_authenticated")));
}

IN_PROC_BROWSER_TEST_F(DeviceBoundSessionBrowserTest,
                       InterlockedDeviceBoundSessions) {
  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);

  // Register session 1.
  {
    base::test::TestFuture<SessionAccess> future;
    DeviceBoundSessionAccessObserver observer(
        web_contents, future.GetRepeatingCallback<const SessionAccess&>());
    ASSERT_TRUE(NavigateToUrl(GetURL(
        "/resource_triggered_dbsc_registration?trigger_challenge=challenge1")));
    ASSERT_TRUE(future.Wait());
  }

  // Register session 2.
  {
    base::test::TestFuture<SessionAccess> future;
    DeviceBoundSessionAccessObserver observer(
        web_contents, future.GetRepeatingCallback<const SessionAccess&>());
    // It's important to pass a different refresh path for the second session
    // for it to be in scope of the first session.
    ASSERT_TRUE(NavigateToUrl(
        GetURL("/resource_triggered_dbsc_registration?session_id="
               "session2&cookie_name=cookie2&refresh_path=/"
               "dbsc_refresh_session_2&trigger_challenge=challenge2")));
    ASSERT_TRUE(future.Wait());
  }

  // Delete both cookies to require refresh on next access.
  ASSERT_TRUE(
      content::ExecJs(web_contents, "cookieStore.delete('auth_cookie')"));
  ASSERT_TRUE(content::ExecJs(web_contents, "cookieStore.delete('cookie2')"));

  // Trigger refresh for both sessions.
  ASSERT_TRUE(NavigateToUrl(GetURL("/ensure_authenticated")));
}

#if BUILDFLAG(ENABLE_EXTENSIONS)
IN_PROC_BROWSER_TEST_F(DeviceBoundSessionBrowserTest,
                       ExtensionTriggersRefresh) {
  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);

  // Register a session.
  {
    base::test::TestFuture<SessionAccess> future;
    DeviceBoundSessionAccessObserver observer(
        web_contents, future.GetRepeatingCallback<const SessionAccess&>());
    ASSERT_TRUE(NavigateToUrl(GetURL("/resource_triggered_dbsc_registration")));
    ASSERT_TRUE(future.Wait());
  }

  // Set an early challenge.
  ASSERT_TRUE(
      NavigateToUrl(GetURL("/set_early_challenge?consistent_challenge")));

  // Load an extension.
  extensions::ScopedTestMV2Enabler mv2_enabler;
  extensions::TestExtensionDir extension_dir;
  extension_dir.WriteManifest(R"({
    "name": "DBSC Test",
    "manifest_version": 2,
    "version": "1.0",
    "background": {
      "scripts": ["background.js"]
    },
    "incognito": "split",
    "permissions": ["<all_urls>"]
   })");
  extension_dir.WriteFile(FILE_PATH_LITERAL("background.js"), "");
  extensions::ChromeTestExtensionLoader loader(browser()->GetProfile());
  scoped_refptr<const extensions::Extension> extension =
      loader.LoadExtension(extension_dir.UnpackedPath());
  ASSERT_TRUE(extension);

  // Delete auth cookie to trigger refresh.
  ASSERT_TRUE(
      content::ExecJs(web_contents, "cookieStore.delete('auth_cookie')"));

  GURL url = GetURL("/ensure_authenticated");

  std::string script = R"((url => {
  fetch(url, {method: 'GET', credentials: 'include'})
    .then(response => chrome.test.sendScriptResult(response.status))
    .catch(err => chrome.test.sendScriptResult(err.message));
    }))";
  base::Value result =
      extensions::browsertest_util::ExecuteScriptInBackgroundPage(
          browser()->GetProfile(), extension->id(),
          script + "('" + url.spec() + "')");

  // DBSC cookie was set successfully because force_ignore_site_for_cookies
  // was correctly threaded to the refresh request.
  EXPECT_EQ(200, result.GetInt());
}

IN_PROC_BROWSER_TEST_F(DeviceBoundSessionBrowserTest,
                       ExtensionWithoutPermissionFailsRefresh) {
  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);

  // Register a session.
  {
    base::test::TestFuture<SessionAccess> future;
    DeviceBoundSessionAccessObserver observer(
        web_contents, future.GetRepeatingCallback<const SessionAccess&>());
    ASSERT_TRUE(NavigateToUrl(GetURL("/resource_triggered_dbsc_registration")));
    ASSERT_TRUE(future.Wait());
  }

  // Set an early challenge.
  ASSERT_TRUE(
      NavigateToUrl(GetURL("/set_early_challenge?consistent_challenge")));

  // Load an extension without <all_urls> permission.
  extensions::ScopedTestMV2Enabler mv2_enabler;
  extensions::TestExtensionDir extension_dir;
  extension_dir.WriteManifest(R"({
    "name": "DBSC Test",
    "manifest_version": 2,
    "version": "1.0",
    "background": {
      "scripts": ["background.js"]
    },
    "incognito": "split"
   })");
  extension_dir.WriteFile(FILE_PATH_LITERAL("background.js"), "");
  extensions::ChromeTestExtensionLoader loader(browser()->GetProfile());
  scoped_refptr<const extensions::Extension> extension =
      loader.LoadExtension(extension_dir.UnpackedPath());
  ASSERT_TRUE(extension);

  // Delete auth cookie to trigger refresh.
  ASSERT_TRUE(
      content::ExecJs(web_contents, "cookieStore.delete('auth_cookie')"));

  GURL url = GetURL("/ensure_authenticated");

  std::string script = R"((url => {
  fetch(url, {method: 'GET', credentials: 'include'})
    .then(response => chrome.test.sendScriptResult(response.status))
    .catch(err => chrome.test.sendScriptResult(err.message));
    }))";
  base::Value result =
      extensions::browsertest_util::ExecuteScriptInBackgroundPage(
          browser()->GetProfile(), extension->id(),
          script + "('" + url.spec() + "')");

  // Fetch should fail due to missing permissions.
  EXPECT_TRUE(result.is_string());
  EXPECT_EQ("Failed to fetch", result.GetString());
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

// Regression test for https://crbug.com/545350631.
// Verifies that when an omnibox query triggers a DBSC refresh (where
// IsolationInfo has an empty site_for_cookies, but the URLRequest has a valid
// SiteForCookies), the refresh request includes same-site cookies and
// successfully refreshes the session.
IN_PROC_BROWSER_TEST_F(DeviceBoundSessionBrowserTest,
                       OmniboxQueryWithExpiredCookieTriggersRefresh) {
  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);

  // Register a session.
  {
    base::test::TestFuture<SessionAccess> future;
    DeviceBoundSessionAccessObserver observer(
        web_contents, future.GetRepeatingCallback<const SessionAccess&>());
    ASSERT_TRUE(NavigateToUrl(GetURL("/resource_triggered_dbsc_registration")));
    ASSERT_TRUE(future.Wait());
  }

  ASSERT_THAT(GetCanonicalCookies(browser()
                                      ->tab_strip_model()
                                      ->GetActiveWebContents()
                                      ->GetBrowserContext(),
                                  GetURL("/dbsc_required")),
              testing::Contains(net::MatchesCookieWithName("auth_cookie")));

  // Configure default search engine with suggest URL in scope of the session.
  TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  search_test_utils::WaitForTemplateURLServiceToLoad(template_url_service);

  TemplateURLData data;
  data.SetShortName(u"Test DSE");
  data.SetKeyword(u"testdse");
  data.SetURL(GetURL("/search?q={searchTerms}").spec());
  data.suggestions_url = GetURL("/suggest?q={searchTerms}").spec();
  TemplateURL* template_url =
      template_url_service->Add(std::make_unique<TemplateURL>(data));
  ASSERT_TRUE(template_url);
  template_url_service->SetUserSelectedDefaultSearchProvider(template_url);

  // Delete the auth cookie to force a refresh on the next request.
  ASSERT_TRUE(
      content::ExecJs(web_contents, "cookieStore.delete('auth_cookie')"));
  ASSERT_THAT(GetCanonicalCookies(browser()
                                      ->tab_strip_model()
                                      ->GetActiveWebContents()
                                      ->GetBrowserContext(),
                                  GetURL("/dbsc_required")),
              testing::Not(testing::Contains(
                  net::MatchesCookieWithName("auth_cookie"))));

  // Trigger an Omnibox autocomplete search suggestion request.
  LocationBar* location_bar =
      BrowserWindow::FromBrowser(browser())->GetLocationBar();
  location_bar->FocusLocation(/*is_user_initiated=*/true,
                              /*clear_focus_if_failed=*/false);
  OmniboxView* omnibox_view = location_bar->GetOmniboxView();
  omnibox_view->OnBeforePossibleChange();
  omnibox_view->SetUserText(u"search_term");
  omnibox_view->OnAfterPossibleChange(/*allow_keyword_ui_change=*/true);
  ui_test_utils::WaitForAutocompleteDone(browser());

  // The bound cookie should be restored via DBSC refresh.
  EXPECT_THAT(GetCanonicalCookies(browser()
                                      ->tab_strip_model()
                                      ->GetActiveWebContents()
                                      ->GetBrowserContext(),
                                  GetURL("/dbsc_required")),
              testing::Contains(net::MatchesCookieWithName("auth_cookie")));

  // Navigating to an authenticated endpoint succeeds.
  ASSERT_TRUE(NavigateToUrl(GetURL("/ensure_authenticated")));
}

// Tests for cross-site subresource fetches: a page on b.test executing a
// fetch() with credentials to a.test, verifying DBSC deferral and refresh
// behavior under cross-site IsolationInfo constraints.

// When a session's bound cookie is SameSite=Strict, a cross-site subresource
// fetch from b.test to a.test cannot send SameSite=Strict cookies under
// cross-site IsolationInfo constraints. Consequently, the missing cookie does
// not defer the request.
IN_PROC_BROWSER_TEST_F(DeviceBoundSessionBrowserTest,
                       CrossSiteFetchWithSameSiteStrictNotDeferred) {
  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);

  // Register a session on a.test with the default SameSite=Strict cookie.
  {
    base::test::TestFuture<SessionAccess> future;
    DeviceBoundSessionAccessObserver observer(
        web_contents, future.GetRepeatingCallback<const SessionAccess&>());
    ASSERT_TRUE(NavigateToUrl(GetURL("/resource_triggered_dbsc_registration")));
    ASSERT_TRUE(future.Wait());
  }

  ASSERT_THAT(GetCanonicalCookies(web_contents->GetBrowserContext(),
                                  GetURL("/dbsc_required")),
              testing::Contains(net::MatchesCookieWithName("auth_cookie")));

  // Delete the auth cookie to test deferral behavior.
  ASSERT_TRUE(
      content::ExecJs(web_contents, "cookieStore.delete('auth_cookie')"));
  ASSERT_THAT(GetCanonicalCookies(web_contents->GetBrowserContext(),
                                  GetURL("/dbsc_required")),
              testing::Not(testing::Contains(
                  net::MatchesCookieWithName("auth_cookie"))));

  // Navigate to a page on b.test.
  ASSERT_TRUE(NavigateToUrl(GetURLForHost("b.test", "/dbsc_login_page")));

  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  base::HistogramTester histogram_tester;

  // Perform cross-site fetch from b.test to a.test with credentials.
  // Because SameSite=Strict cookies are never included in cross-site requests,
  // the cookie craving is not included and the request is not deferred.
  EXPECT_EQ(401, content::EvalJs(
                     web_contents,
                     content::JsReplace(
                         "fetch($1, {method: 'GET', credentials: 'include'})"
                         ".then(resp => resp.status)",
                         GetURL("/ensure_authenticated?cors=1"))));

  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  histogram_tester.ExpectBucketCount(
      "Net.DeviceBoundSessions.RequestDeferralDecision3",
      net::device_bound_sessions::SessionUsage::kInScopeRefreshNotYetNeeded, 1);
  histogram_tester.ExpectBucketCount(
      "Net.DeviceBoundSessions.RequestDeferralDecision3",
      net::device_bound_sessions::SessionUsage::kDeferred, 0);

  // The cookie remains deleted since no refresh occurred.
  EXPECT_THAT(GetCanonicalCookies(web_contents->GetBrowserContext(),
                                  GetURL("/dbsc_required")),
              testing::Not(testing::Contains(
                  net::MatchesCookieWithName("auth_cookie"))));
}

// When a session is registered with a SameSite=None; Secure bound cookie,
// a cross-site subresource fetch from b.test to a.test includes the cookie
// craving. When the cookie is missing, the request is deferred and triggers
// a DBSC refresh under cross-site IsolationInfo constraints. The refresh
// request sets the SameSite=None cookie (which is valid cross-site), and the
// restarted fetch completes authenticated.
IN_PROC_BROWSER_TEST_F(DeviceBoundSessionBrowserTest,
                       CrossSiteFetchWithSameSiteNoneTriggersRefresh) {
  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);

  // Register a session on a.test with SameSite=None; Secure cookie.
  std::string registration_query =
      base::StrCat({"cookie_attributes=",
                    base::EscapeQueryParamValue("SameSite=None; Secure",
                                                /*use_plus=*/false)});
  {
    base::test::TestFuture<SessionAccess> future;
    DeviceBoundSessionAccessObserver observer(
        web_contents, future.GetRepeatingCallback<const SessionAccess&>());
    ASSERT_TRUE(NavigateToUrl(
        GetURL("/resource_triggered_dbsc_registration?" + registration_query)));
    ASSERT_TRUE(future.Wait());
  }

  ASSERT_THAT(GetCanonicalCookies(web_contents->GetBrowserContext(),
                                  GetURL("/dbsc_required")),
              testing::Contains(net::MatchesCookieWithName("auth_cookie")));

  // Delete the auth cookie to force a refresh on the next request.
  ASSERT_TRUE(
      content::ExecJs(web_contents, "cookieStore.delete('auth_cookie')"));
  ASSERT_THAT(GetCanonicalCookies(web_contents->GetBrowserContext(),
                                  GetURL("/dbsc_required")),
              testing::Not(testing::Contains(
                  net::MatchesCookieWithName("auth_cookie"))));

  // Navigate to a page on b.test.
  ASSERT_TRUE(NavigateToUrl(GetURLForHost("b.test", "/dbsc_login_page")));

  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  base::HistogramTester histogram_tester;

  // Perform cross-site fetch from b.test to a.test with credentials.
  // The request is deferred, refreshed with cross-site IsolationInfo, and
  // succeeds with HTTP 200.
  EXPECT_EQ(200, content::EvalJs(
                     web_contents,
                     content::JsReplace(
                         "fetch($1, {method: 'GET', credentials: 'include'})"
                         ".then(resp => resp.status)",
                         GetURL("/ensure_authenticated?cors=1"))));

  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  histogram_tester.ExpectBucketCount(
      "Net.DeviceBoundSessions.RequestDeferralDecision3",
      net::device_bound_sessions::SessionUsage::kDeferred, 1);

  // The bound cookie was restored via cross-site DBSC refresh.
  EXPECT_THAT(GetCanonicalCookies(web_contents->GetBrowserContext(),
                                  GetURL("/dbsc_required")),
              testing::Contains(net::MatchesCookieWithName("auth_cookie")));
}

// When a session restricts allowed_refresh_initiators to a.test, a cross-site
// subresource fetch initiated by b.test is not permitted to trigger a refresh,
// even if the missing cookie is SameSite=None.
IN_PROC_BROWSER_TEST_F(DeviceBoundSessionBrowserTest,
                       CrossSiteFetchBlockedByAllowedInitiators) {
  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);

  // Register a session on a.test with SameSite=None; Secure cookie, but only
  // allow refresh requests initiated by a.test.
  std::string registration_query =
      base::StrCat({"cookie_attributes=",
                    base::EscapeQueryParamValue("SameSite=None; Secure",
                                                /*use_plus=*/false),
                    "&allowed_refresh_initiators=a.test"});
  {
    base::test::TestFuture<SessionAccess> future;
    DeviceBoundSessionAccessObserver observer(
        web_contents, future.GetRepeatingCallback<const SessionAccess&>());
    ASSERT_TRUE(NavigateToUrl(
        GetURL("/resource_triggered_dbsc_registration?" + registration_query)));
    ASSERT_TRUE(future.Wait());
  }

  ASSERT_THAT(GetCanonicalCookies(web_contents->GetBrowserContext(),
                                  GetURL("/dbsc_required")),
              testing::Contains(net::MatchesCookieWithName("auth_cookie")));

  // Delete the auth cookie.
  ASSERT_TRUE(
      content::ExecJs(web_contents, "cookieStore.delete('auth_cookie')"));
  ASSERT_THAT(GetCanonicalCookies(web_contents->GetBrowserContext(),
                                  GetURL("/dbsc_required")),
              testing::Not(testing::Contains(
                  net::MatchesCookieWithName("auth_cookie"))));

  // Navigate to a page on b.test.
  ASSERT_TRUE(NavigateToUrl(GetURLForHost("b.test", "/dbsc_login_page")));

  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  base::HistogramTester histogram_tester;

  // Cross-site fetch initiated by b.test should not defer because b.test is not
  // an allowed refresh initiator.
  EXPECT_EQ(401, content::EvalJs(
                     web_contents,
                     content::JsReplace(
                         "fetch($1, {method: 'GET', credentials: 'include'})"
                         ".then(resp => resp.status)",
                         GetURL("/ensure_authenticated?cors=1"))));

  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  histogram_tester.ExpectBucketCount(
      "Net.DeviceBoundSessions.RequestDeferralDecision3",
      net::device_bound_sessions::SessionUsage::kInScopeRefreshNotAllowed, 1);
  histogram_tester.ExpectBucketCount(
      "Net.DeviceBoundSessions.RequestDeferralDecision3",
      net::device_bound_sessions::SessionUsage::kDeferred, 0);

  // The cookie remains deleted since no refresh occurred.
  EXPECT_THAT(GetCanonicalCookies(web_contents->GetBrowserContext(),
                                  GetURL("/dbsc_required")),
              testing::Not(testing::Contains(
                  net::MatchesCookieWithName("auth_cookie"))));
}

// When a session is registered with both a SameSite=Strict cookie and a
// SameSite=None cookie (a realistic multi-cookie session configuration), a
// cross-site subresource fetch only craves the SameSite=None cookie. If the
// cookies are missing, the cross-site fetch triggers a DBSC refresh under
// cross-site IsolationInfo constraints. The refresh response attempts to set
// both cookies, but only the SameSite=None cookie is stored; the
// SameSite=Strict cookie is rejected due to cross-site constraints. The
// deferred fetch succeeds with the refreshed SameSite=None cookie.
IN_PROC_BROWSER_TEST_F(DeviceBoundSessionBrowserTest,
                       CrossSiteFetchRefreshesSameSiteNoneCookieOnly) {
  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);

  // Register a session on a.test with two cookies:
  // - strict_cookie: SameSite=Strict; Secure
  // - none_cookie: SameSite=None; Secure
  std::string registration_query =
      base::StrCat({"cookie_name=strict_cookie&cookie_attributes=",
                    base::EscapeQueryParamValue("SameSite=Strict; Secure",
                                                /*use_plus=*/false),
                    "&extra_cookie_name=none_cookie&extra_cookie_attributes=",
                    base::EscapeQueryParamValue("SameSite=None; Secure",
                                                /*use_plus=*/false)});
  {
    base::test::TestFuture<SessionAccess> future;
    DeviceBoundSessionAccessObserver observer(
        web_contents, future.GetRepeatingCallback<const SessionAccess&>());
    ASSERT_TRUE(NavigateToUrl(
        GetURL("/resource_triggered_dbsc_registration?" + registration_query)));
    ASSERT_TRUE(future.Wait());
  }

  ASSERT_THAT(GetCanonicalCookies(web_contents->GetBrowserContext(),
                                  GetURL("/dbsc_required")),
              testing::Contains(net::MatchesCookieWithName("strict_cookie")));
  ASSERT_THAT(GetCanonicalCookies(web_contents->GetBrowserContext(),
                                  GetURL("/dbsc_required")),
              testing::Contains(net::MatchesCookieWithName("none_cookie")));

  // Delete both cookies.
  ASSERT_TRUE(
      content::ExecJs(web_contents, "cookieStore.delete('strict_cookie')"));
  ASSERT_TRUE(
      content::ExecJs(web_contents, "cookieStore.delete('none_cookie')"));
  ASSERT_THAT(GetCanonicalCookies(web_contents->GetBrowserContext(),
                                  GetURL("/dbsc_required")),
              testing::Not(testing::Contains(
                  net::MatchesCookieWithName("strict_cookie"))));
  ASSERT_THAT(GetCanonicalCookies(web_contents->GetBrowserContext(),
                                  GetURL("/dbsc_required")),
              testing::Not(testing::Contains(
                  net::MatchesCookieWithName("none_cookie"))));

  // Navigate to a page on b.test.
  ASSERT_TRUE(NavigateToUrl(GetURLForHost("b.test", "/dbsc_login_page")));

  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  base::HistogramTester histogram_tester;

  // Perform cross-site fetch from b.test to a.test with credentials.
  // Because strict_cookie is SameSite=Strict, it is not craved for a cross-site
  // request. none_cookie is SameSite=None, so it is craved; its absence defers
  // the fetch and triggers a DBSC refresh with cross-site IsolationInfo.
  // The refresh response sets both cookies, but under cross-site constraints
  // only none_cookie is stored in the cookie jar, while strict_cookie is
  // rejected. The deferred request is restarted with none_cookie and succeeds.
  EXPECT_EQ(200, content::EvalJs(
                     web_contents,
                     content::JsReplace(
                         "fetch($1, {method: 'GET', credentials: 'include'})"
                         ".then(resp => resp.status)",
                         GetURL("/ensure_authenticated?cors=1&expected_cookie="
                                "none_cookie"))));

  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  histogram_tester.ExpectBucketCount(
      "Net.DeviceBoundSessions.RequestDeferralDecision3",
      net::device_bound_sessions::SessionUsage::kDeferred, 1);

  // The SameSite=None cookie was restored via cross-site DBSC refresh.
  EXPECT_THAT(GetCanonicalCookies(web_contents->GetBrowserContext(),
                                  GetURL("/dbsc_required")),
              testing::Contains(net::MatchesCookieWithName("none_cookie")));

  // The SameSite=Strict cookie was not restored because it cannot be set in a
  // cross-site context.
  EXPECT_THAT(GetCanonicalCookies(web_contents->GetBrowserContext(),
                                  GetURL("/dbsc_required")),
              testing::Not(testing::Contains(
                  net::MatchesCookieWithName("strict_cookie"))));
}

// Tests for cross-site iframe refresh: a page on b.test containing an iframe
// to a.test with an expired bound cookie, verifying DBSC deferral/refresh
// behavior under cross-site IsolationInfo constraints and cookie updates
// permitted in third-party contexts (SameSite=None; Secure).

// When a session is registered with a SameSite=None; Secure bound cookie,
// navigating to a page on b.test containing an iframe to a.test triggers
// a DBSC deferral and refresh for the subframe navigation under cross-site
// IsolationInfo constraints. The refresh sets the SameSite=None cookie (which
// is permitted in third-party contexts), the deferred navigation resumes, and
// the subframe loads authenticated.
IN_PROC_BROWSER_TEST_F(
    DeviceBoundSessionBrowserTest,
    CrossSiteIframeNavigationWithSameSiteNoneTriggersRefresh) {
  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);

  // Register a session on a.test with SameSite=None; Secure cookie.
  std::string registration_query =
      base::StrCat({"cookie_attributes=",
                    base::EscapeQueryParamValue("SameSite=None; Secure",
                                                /*use_plus=*/false)});
  {
    base::test::TestFuture<SessionAccess> future;
    DeviceBoundSessionAccessObserver observer(
        web_contents, future.GetRepeatingCallback<const SessionAccess&>());
    ASSERT_TRUE(NavigateToUrl(
        GetURL("/resource_triggered_dbsc_registration?" + registration_query)));
    ASSERT_TRUE(future.Wait());
  }

  GURL iframe_url = GetURL("/ensure_authenticated");
  ASSERT_THAT(
      GetCanonicalCookies(web_contents->GetBrowserContext(), iframe_url),
      testing::Contains(net::MatchesCookieWithName("auth_cookie")));

  // Delete the auth cookie to test deferral behavior.
  ASSERT_TRUE(
      content::ExecJs(web_contents, "cookieStore.delete('auth_cookie')"));
  ASSERT_THAT(
      GetCanonicalCookies(web_contents->GetBrowserContext(), iframe_url),
      testing::Not(
          testing::Contains(net::MatchesCookieWithName("auth_cookie"))));

  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  base::HistogramTester histogram_tester;

  // Navigate to b.test containing an iframe to a.test/ensure_authenticated.
  content::TestNavigationObserver subframe_observer(iframe_url);
  subframe_observer.WatchExistingWebContents();
  ASSERT_TRUE(NavigateToUrl(GetURLForHost(
      "b.test", "/page_with_subframe?iframe_src=" +
                    base::EscapeQueryParamValue(iframe_url.spec(),
                                                /*use_plus=*/false))));
  subframe_observer.Wait();
  EXPECT_TRUE(subframe_observer.last_navigation_succeeded());
  EXPECT_EQ(net::HTTP_OK, subframe_observer.last_http_response_code());

  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  histogram_tester.ExpectBucketCount(
      "Net.DeviceBoundSessions.RequestDeferralDecision3",
      /*sample=*/net::device_bound_sessions::SessionUsage::kDeferred,
      /*expected_count=*/1);

  // Verify that the cookie was restored in the cookie jar.
  EXPECT_THAT(
      GetCanonicalCookies(web_contents->GetBrowserContext(), iframe_url),
      testing::Contains(net::MatchesCookieWithName("auth_cookie")));

  // Verify that the subframe committed.
  content::RenderFrameHost* subframe =
      content::ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  ASSERT_NE(subframe, nullptr);
  EXPECT_EQ(iframe_url, subframe->GetLastCommittedURL());

  // Subsequent fetch inside the cross-site subframe to a.test also succeeds.
  EXPECT_EQ(200, content::EvalJs(subframe,
                                 "fetch('/ensure_authenticated')"
                                 ".then(resp => resp.status)"));

  // Subsequent fetch reuses the session without deferral.
  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  histogram_tester.ExpectBucketCount(
      "Net.DeviceBoundSessions.RequestDeferralDecision3",
      /*sample=*/net::device_bound_sessions::SessionUsage::kDeferred,
      /*expected_count=*/1);
  histogram_tester.ExpectBucketCount(
      "Net.DeviceBoundSessions.RequestDeferralDecision3",
      /*sample=*/
      net::device_bound_sessions::SessionUsage::kInScopeRefreshNotYetNeeded,
      /*expected_count=*/1);
}

// When a session is registered with a SameSite=Strict bound cookie, navigating
// to a page on b.test containing an iframe to a.test cannot send
// SameSite=Strict cookies under cross-site IsolationInfo constraints.
// Consequently, the missing cookie does not defer the subframe navigation, and
// the iframe loads 401.
IN_PROC_BROWSER_TEST_F(DeviceBoundSessionBrowserTest,
                       CrossSiteIframeNavigationWithSameSiteStrictNotDeferred) {
  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);

  // Register a session on a.test with the default SameSite=Strict cookie.
  {
    base::test::TestFuture<SessionAccess> future;
    DeviceBoundSessionAccessObserver observer(
        web_contents, future.GetRepeatingCallback<const SessionAccess&>());
    ASSERT_TRUE(NavigateToUrl(GetURL("/resource_triggered_dbsc_registration")));
    ASSERT_TRUE(future.Wait());
  }

  GURL iframe_url = GetURL("/ensure_authenticated");
  ASSERT_THAT(
      GetCanonicalCookies(web_contents->GetBrowserContext(), iframe_url),
      testing::Contains(net::MatchesCookieWithName("auth_cookie")));

  // Delete the auth cookie.
  ASSERT_TRUE(
      content::ExecJs(web_contents, "cookieStore.delete('auth_cookie')"));
  ASSERT_THAT(
      GetCanonicalCookies(web_contents->GetBrowserContext(), iframe_url),
      testing::Not(
          testing::Contains(net::MatchesCookieWithName("auth_cookie"))));

  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  base::HistogramTester histogram_tester;

  // Navigate to b.test containing an iframe pointing to
  // a.test/ensure_authenticated.
  content::TestNavigationObserver subframe_observer(iframe_url);
  subframe_observer.WatchExistingWebContents();
  ASSERT_TRUE(NavigateToUrl(GetURLForHost(
      "b.test", "/page_with_subframe?iframe_src=" +
                    base::EscapeQueryParamValue(iframe_url.spec(),
                                                /*use_plus=*/false))));
  subframe_observer.Wait();
  // An HTTP 401 response is still considered a successful navigation at the
  // network level (net::OK).
  EXPECT_TRUE(subframe_observer.last_navigation_succeeded());
  EXPECT_EQ(net::HTTP_UNAUTHORIZED,
            subframe_observer.last_http_response_code());

  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  histogram_tester.ExpectBucketCount(
      "Net.DeviceBoundSessions.RequestDeferralDecision3",
      net::device_bound_sessions::SessionUsage::kInScopeRefreshNotYetNeeded, 1);
  histogram_tester.ExpectBucketCount(
      "Net.DeviceBoundSessions.RequestDeferralDecision3",
      net::device_bound_sessions::SessionUsage::kDeferred, 0);

  // The cookie remains deleted since no refresh occurred.
  EXPECT_THAT(
      GetCanonicalCookies(web_contents->GetBrowserContext(), iframe_url),
      testing::Not(
          testing::Contains(net::MatchesCookieWithName("auth_cookie"))));

  // The subframe committed 401 unauthorized.
  content::RenderFrameHost* subframe =
      content::ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  ASSERT_NE(subframe, nullptr);
  EXPECT_EQ(iframe_url, subframe->GetLastCommittedURL());
}

// A subresource fetch() to a.test from inside a cross-site iframe on b.test
// triggers DBSC deferral and refresh when the bound cookie is SameSite=None;
// Secure, restoring the cookie and completing successfully.
IN_PROC_BROWSER_TEST_F(DeviceBoundSessionBrowserTest,
                       CrossSiteIframeFetchTriggersRefresh) {
  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);

  // Register a session on a.test with SameSite=None; Secure cookie.
  std::string registration_query =
      base::StrCat({"cookie_attributes=",
                    base::EscapeQueryParamValue("SameSite=None; Secure",
                                                /*use_plus=*/false)});
  {
    base::test::TestFuture<SessionAccess> future;
    DeviceBoundSessionAccessObserver observer(
        web_contents, future.GetRepeatingCallback<const SessionAccess&>());
    ASSERT_TRUE(NavigateToUrl(
        GetURL("/resource_triggered_dbsc_registration?" + registration_query)));
    ASSERT_TRUE(future.Wait());
  }

  GURL iframe_url = GetURL("/ensure_authenticated");
  ASSERT_THAT(
      GetCanonicalCookies(web_contents->GetBrowserContext(), iframe_url),
      testing::Contains(net::MatchesCookieWithName("auth_cookie")));

  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  base::HistogramTester histogram_tester;

  // Navigate to b.test containing an iframe to a.test/ensure_authenticated
  // while the auth cookie is present so the navigation itself does not defer.
  content::TestNavigationObserver subframe_observer(iframe_url);
  subframe_observer.WatchExistingWebContents();
  ASSERT_TRUE(NavigateToUrl(GetURLForHost(
      "b.test", "/page_with_subframe?iframe_src=" +
                    base::EscapeQueryParamValue(iframe_url.spec(),
                                                /*use_plus=*/false))));
  subframe_observer.Wait();
  EXPECT_TRUE(subframe_observer.last_navigation_succeeded());
  EXPECT_EQ(net::HTTP_OK, subframe_observer.last_http_response_code());

  content::RenderFrameHost* subframe =
      content::ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  ASSERT_NE(subframe, nullptr);
  EXPECT_EQ(iframe_url, subframe->GetLastCommittedURL());

  // Delete the auth cookie to test subresource fetch deferral.
  network::mojom::CookieDeletionFilter filter;
  filter.cookie_name = "auth_cookie";
  filter.url = iframe_url;
  ASSERT_EQ(1u, content::DeleteCookies(web_contents->GetBrowserContext(),
                                       std::move(filter)));
  ASSERT_THAT(
      GetCanonicalCookies(web_contents->GetBrowserContext(), iframe_url),
      testing::Not(
          testing::Contains(net::MatchesCookieWithName("auth_cookie"))));

  // Prior to the fetch, the initial subframe navigation succeeded with the
  // existing bound cookie, recording kInScopeRefreshNotYetNeeded without
  // deferral.
  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  histogram_tester.ExpectBucketCount(
      "Net.DeviceBoundSessions.RequestDeferralDecision3",
      /*sample=*/net::device_bound_sessions::SessionUsage::kDeferred,
      /*expected_count=*/0);
  histogram_tester.ExpectBucketCount(
      "Net.DeviceBoundSessions.RequestDeferralDecision3",
      /*sample=*/
      net::device_bound_sessions::SessionUsage::kInScopeRefreshNotYetNeeded,
      /*expected_count=*/1);

  // A subresource fetch() inside the cross-site subframe to a.test triggers
  // DBSC deferral and refresh, restoring the cookie and completing with 200.
  EXPECT_EQ(200, content::EvalJs(subframe,
                                 "fetch('/ensure_authenticated')"
                                 ".then(resp => resp.status)"));

  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  histogram_tester.ExpectBucketCount(
      "Net.DeviceBoundSessions.RequestDeferralDecision3",
      /*sample=*/net::device_bound_sessions::SessionUsage::kDeferred,
      /*expected_count=*/1);
  histogram_tester.ExpectBucketCount(
      "Net.DeviceBoundSessions.RequestDeferralDecision3",
      /*sample=*/
      net::device_bound_sessions::SessionUsage::kInScopeRefreshNotYetNeeded,
      /*expected_count=*/1);

  // Verify that the cookie was restored in the cookie jar.
  EXPECT_THAT(
      GetCanonicalCookies(web_contents->GetBrowserContext(), iframe_url),
      testing::Contains(net::MatchesCookieWithName("auth_cookie")));
}

// `MonitorRequest()` runs on `EmbeddedTestServer`'s background IO thread,
// while test bodies and `refresh_request_count()` / `register_request_count()`
// run on the main test thread. Cross-thread access to the request counters
// (`refresh_request_count_` and `register_request_count_`) is synchronized via
// `std::atomic<int>` operations.
class DeviceBoundSessionCredentiallessIframeBrowserTest
    : public DeviceBoundSessionBrowserTest {
 public:
  void SetUpOnMainThread() override {
    embedded_https_test_server().RegisterRequestMonitor(base::BindRepeating(
        &DeviceBoundSessionCredentiallessIframeBrowserTest::MonitorRequest,
        base::Unretained(this)));
    DeviceBoundSessionBrowserTest::SetUpOnMainThread();
  }

  int refresh_request_count() const {
    return refresh_request_count_.load(std::memory_order_relaxed);
  }

  int register_request_count() const {
    return register_request_count_.load(std::memory_order_relaxed);
  }

  // Navigates to a same-site cross-origin COOP + COEP (cross-origin isolation)
  // page on `sub.a.test` embedding `iframe_url` in `<iframe credentialless>`,
  // returning the committed subframe or `nullptr` on failure.
  content::RenderFrameHost* NavigateToCredentiallessIframe(
      const GURL& iframe_url) {
    if (!NavigateToUrl(
            GetURLForHost("sub.a.test",
                          "/set-header?Cross-Origin-Opener-Policy: same-origin&"
                          "Cross-Origin-Embedder-Policy: credentialless"))) {
      ADD_FAILURE() << "Embedder navigation failed";
      return nullptr;
    }
    content::WebContents* const web_contents =
        chrome_test_utils::GetActiveWebContents(this);
    const content::EvalJsResult is_isolated =
        content::EvalJs(web_contents, "self.crossOriginIsolated");
    if (is_isolated != true) {
      ADD_FAILURE() << "Embedder page is not crossOriginIsolated: "
                    << is_isolated;
      return nullptr;
    }

    content::TestNavigationObserver subframe_observer(iframe_url);
    subframe_observer.WatchExistingWebContents();
    if (const testing::AssertionResult result = content::ExecJs(
            web_contents,
            content::JsReplace("const f = document.createElement('iframe');"
                               "f.credentialless = true;"
                               "f.src = $1;"
                               "document.body.appendChild(f);",
                               iframe_url));
        !result) {
      ADD_FAILURE() << "Failed to inject credentialless iframe: " << result;
      return nullptr;
    }
    subframe_observer.Wait();
    if (!subframe_observer.last_navigation_succeeded()) {
      ADD_FAILURE() << "Credentialless iframe navigation failed: "
                    << iframe_url;
      return nullptr;
    }

    content::RenderFrameHost* const subframe =
        content::ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
    if (!subframe) {
      ADD_FAILURE() << "Missing credentialless iframe";
      return nullptr;
    }
    const content::EvalJsResult is_credentialless =
        content::EvalJs(subframe, "window.credentialless");
    if (is_credentialless != true) {
      ADD_FAILURE() << "Subframe is not credentialless: " << is_credentialless;
      return nullptr;
    }
    return subframe;
  }

 private:
  void MonitorRequest(const net::test_server::HttpRequest& request) {
    if (request.relative_url.starts_with("/dbsc_refresh_session")) {
      refresh_request_count_.fetch_add(1, std::memory_order_relaxed);
    } else if (request.relative_url.starts_with("/dbsc_register_session")) {
      register_request_count_.fetch_add(1, std::memory_order_relaxed);
    }
  }

  std::atomic<int> refresh_request_count_{0};
  std::atomic<int> register_request_count_{0};
};

// Regression test for crbug.com/577040284: a same-site cross-origin page with
// COOP + COEP (cross-origin isolation) embedding a user origin in
// `<iframe credentialless>` must not trigger a DBSC deferral/refresh into the
// iframe's nonced cookie jar after the first-party bound cookie expires.
IN_PROC_BROWSER_TEST_F(DeviceBoundSessionCredentiallessIframeBrowserTest,
                       CredentiallessIframeDoesNotTriggerDeferredRefresh) {
  RegisterSession();

  content::WebContents* const web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_THAT(GetCanonicalCookies(web_contents->GetBrowserContext(),
                                  GetURL("/ensure_authenticated")),
              testing::Contains(net::MatchesCookieWithName("auth_cookie")));

  // Expire/delete the first-party bound cookie.
  ASSERT_TRUE(
      content::ExecJs(web_contents, "cookieStore.delete('auth_cookie')"));
  ASSERT_THAT(GetCanonicalCookies(web_contents->GetBrowserContext(),
                                  GetURL("/ensure_authenticated")),
              testing::Not(testing::Contains(
                  net::MatchesCookieWithName("auth_cookie"))));

  // Navigate to a same-site cross-origin COOP + COEP (cross-origin isolation)
  // page embedding `a.test` in a credentialless iframe.
  content::RenderFrameHost* const subframe =
      NavigateToCredentiallessIframe(GetURL("/empty.html"));
  ASSERT_NE(subframe, nullptr);

  // A fetch from the credentialless iframe must stay unauthenticated and must
  // not trigger any DBSC refresh.
  ASSERT_EQ(content::EvalJs(subframe,
                            "fetch('/ensure_authenticated')"
                            ".then(resp => resp.status)"),
            401);
  ASSERT_EQ(refresh_request_count(), 0);

  // Sanity check: a legitimate first-party navigation to `a.test` still
  // refreshes.
  ASSERT_TRUE(NavigateToUrl(GetURL("/ensure_authenticated")));

  EXPECT_EQ(refresh_request_count(), 1);
  EXPECT_THAT(GetCanonicalCookies(web_contents->GetBrowserContext(),
                                  GetURL("/ensure_authenticated")),
              testing::Contains(net::MatchesCookieWithName("auth_cookie")));
}

// Regression test for crbug.com/581394793: a same-site cross-origin page with
// COOP + COEP (cross-origin isolation) embedding a user origin in
// `<iframe credentialless>` must not trigger a DBSC proactive refresh into the
// iframe's nonced cookie jar while the first-party bound cookie is inside the
// 120s proactive refresh window.
IN_PROC_BROWSER_TEST_F(DeviceBoundSessionCredentiallessIframeBrowserTest,
                       CredentiallessIframeDoesNotTriggerProactiveRefresh) {
  RegisterSession();

  // Replace the bound cookie with a persistent cookie expiring in 90s (within
  // the 120s proactive refresh window, with headroom for slow bots) while
  // keeping the session key loaded.
  content::WebContents* const web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(content::ExecJs(web_contents,
                              "document.cookie = "
                              "'auth_cookie=short_lived; Secure; "
                              "SameSite=Strict; Path=/; Max-Age=90'"));
  ASSERT_THAT(GetCanonicalCookies(web_contents->GetBrowserContext(),
                                  GetURL("/ensure_authenticated")),
              testing::Contains(
                  net::MatchesCookieNameValue("auth_cookie", "short_lived")));

  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  base::HistogramTester histogram_tester;

  content::RenderFrameHost* const subframe =
      NavigateToCredentiallessIframe(GetURL("/empty.html"));
  ASSERT_NE(subframe, nullptr);

  // Neither poll from the credentialless iframe should trigger a proactive
  // refresh or authenticate the iframe's nonced partition.
  ASSERT_EQ(content::EvalJs(subframe,
                            "fetch('/ensure_authenticated')"
                            ".then(resp => resp.status)"),
            401);
  ASSERT_EQ(content::EvalJs(subframe,
                            "fetch('/ensure_authenticated')"
                            ".then(resp => resp.status)"),
            401);
  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  histogram_tester.ExpectBucketCount(
      "Net.DeviceBoundSessions.RequestDeferralDecision3",
      /*sample=*/
      net::device_bound_sessions::SessionUsage::
          kInScopeProactiveRefreshAttempted,
      /*expected_count=*/0);
  ASSERT_EQ(refresh_request_count(), 0);

  // Sanity check: a legitimate first-party navigation to `a.test` with the
  // short-lived cookie still triggers a proactive refresh, and it is the only
  // one.
  ASSERT_TRUE(NavigateToUrl(GetURL("/ensure_authenticated")));
  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  histogram_tester.ExpectBucketCount(
      "Net.DeviceBoundSessions.RequestDeferralDecision3",
      /*sample=*/
      net::device_bound_sessions::SessionUsage::
          kInScopeProactiveRefreshAttempted,
      /*expected_count=*/1);
}

// Responses in `<iframe credentialless>` must not register DBSC sessions,
// because sessions are stored in a single unpartitioned map keyed by (site, id)
// and a nonced registration could create or overwrite a first-party session.
IN_PROC_BROWSER_TEST_F(DeviceBoundSessionCredentiallessIframeBrowserTest,
                       CredentiallessIframeDoesNotRegisterSession) {
  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  base::HistogramTester histogram_tester;

  content::RenderFrameHost* const subframe = NavigateToCredentiallessIframe(
      GetURL("/dbsc_required?session_id=credentialless_session"));
  ASSERT_NE(subframe, nullptr);

  // Sanity check: register a legitimate first-party session afterward; waiting
  // for it to complete also drains the key service queue (which runs
  // same-priority tasks FIFO) for any earlier registration attempt.
  RegisterSession("session_id=control_session");

  // Every registration is charged to the site's signing quota once its key is
  // ready, so a registration started by the iframe would have been charged
  // before the control registration completed (producing a sample of 2).
  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  histogram_tester.ExpectUniqueSample(
      "Net.DeviceBoundSessions.SigningQuotaUnitsNeeded.Registration",
      /*sample=*/1, /*expected_bucket_count=*/1);
  EXPECT_EQ(register_request_count(), 1);
  EXPECT_THAT(GetAllSessions(), testing::ElementsAre(SessionKey{
                                    net::SchemefulSite(GetURL("/")),
                                    SessionKey::Id("control_session")}));
}

}  // namespace
