// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/safe_browsing/android/suspicious_site_controller_android.h"
#include "chrome/browser/safe_browsing/test_safe_browsing_service.h"
#include "chrome/browser/ssl/chrome_security_state_util.h"
#include "chrome/test/base/android/android_browser_test.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "components/prefs/pref_service.h"
#include "components/safe_browsing/core/browser/db/fake_database_manager.h"
#include "components/safe_browsing/core/browser/db/sb_protocol_manager_util.h"
#include "components/safe_browsing/core/browser/suspicious_site_warning_allowlist.h"
#include "components/safe_browsing/core/common/features.h"
#include "components/security_state/core/security_state.h"
#include "content/public/browser/back_forward_cache.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/controllable_http_response.h"
#include "net/test/embedded_test_server/embedded_test_server.h"

namespace safe_browsing {

class SuspiciousSiteBrowserTest : public AndroidBrowserTest {
 public:
  SuspiciousSiteBrowserTest() {
    feature_list_.InitAndEnableFeature(kSuspiciousSiteWarnings);
  }

  void CreatedBrowserMainParts(
      content::BrowserMainParts* browser_main_parts) override {
    AndroidBrowserTest::CreatedBrowserMainParts(browser_main_parts);
    factory_.SetTestUIManager(new TestSafeBrowsingUIManager());
    factory_.SetTestDatabaseManager(
        base::MakeRefCounted<FakeSafeBrowsingDatabaseManager>(
            content::GetUIThreadTaskRunner({})));
    SafeBrowsingService::RegisterFactory(&factory_);
  }

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_test_server()->Start());
    safe_browsing::SetSafeBrowsingState(
        Profile::FromBrowserContext(GetActiveWebContents()->GetBrowserContext())
            ->GetPrefs(),
        safe_browsing::SafeBrowsingState::ENHANCED_PROTECTION);
    PlatformBrowserTest::SetUpOnMainThread();
  }

  void TearDown() override {
    SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
        base::NullCallback());
    SuspiciousSiteControllerAndroid::SetDialogDismissedCallbackForTesting(
        base::NullCallback());
    PlatformBrowserTest::TearDown();
    SafeBrowsingService::RegisterFactory(nullptr);
  }

  void SetURLThreatType(const GURL& url, SBThreatType threat_type) {
    TestSafeBrowsingService* service = factory_.test_safe_browsing_service();
    ASSERT_TRUE(service);

    static_cast<FakeSafeBrowsingDatabaseManager*>(
        service->database_manager().get())
        ->AddDangerousUrl(url, threat_type);
  }

  content::WebContents* GetActiveWebContents() {
    return chrome_test_utils::GetActiveWebContents(this);
  }

  TestSafeBrowsingServiceFactory* factory() { return &factory_; }

 private:
  base::test::ScopedFeatureList feature_list_;
  TestSafeBrowsingServiceFactory factory_;
};

IN_PROC_BROWSER_TEST_F(SuspiciousSiteBrowserTest, ShowsWarningBeforeCommit) {
  GURL malicious_url = embedded_test_server()->GetURL("/title1.html");
  SetURLThreatType(malicious_url,
                   SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  // Navigate to an empty page first to flush initial loads.
  content::NavigateToURLBlockUntilNavigationsComplete(
      GetActiveWebContents(), GURL("about:blank"),
      /* number_of_navigations= */ 1);

  base::test::TestFuture<void> shown_future;
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      shown_future.GetCallback());

  content::NavigateToURLBlockUntilNavigationsComplete(
      GetActiveWebContents(), malicious_url,
      /* number_of_navigations= */ 1);

  EXPECT_TRUE(shown_future.Wait());
  EXPECT_TRUE(safe_browsing::SuspiciousSiteControllerAndroid::FromWebContents(
      GetActiveWebContents()));
}

IN_PROC_BROWSER_TEST_F(SuspiciousSiteBrowserTest, DismissalNavigateBack) {
  GURL malicious_url = embedded_test_server()->GetURL("/title1.html");
  SetURLThreatType(malicious_url,
                   SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  base::test::TestFuture<void> shown_future;
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      shown_future.GetCallback());

  content::NavigateToURLBlockUntilNavigationsComplete(
      GetActiveWebContents(), malicious_url,
      /* number_of_navigations= */ 1);

  EXPECT_TRUE(shown_future.Wait());
  auto* controller =
      safe_browsing::SuspiciousSiteControllerAndroid::FromWebContents(
          GetActiveWebContents());
  ASSERT_TRUE(controller);

  content::TestNavigationObserver observer(GetActiveWebContents(), 1);
  controller->HandleBackNavigation(
      safe_browsing::SuspiciousSiteWarningUserInteraction::kBackToSafetyButton);
  observer.Wait();
}

IN_PROC_BROWSER_TEST_F(SuspiciousSiteBrowserTest, DismissalContinueAnyway) {
  GURL malicious_url = embedded_test_server()->GetURL("/title1.html");
  SetURLThreatType(malicious_url,
                   SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  base::test::TestFuture<void> shown_future;
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      shown_future.GetCallback());

  content::NavigateToURLBlockUntilNavigationsComplete(
      GetActiveWebContents(), malicious_url,
      /* number_of_navigations= */ 1);

  EXPECT_TRUE(shown_future.Wait());
  auto* controller =
      safe_browsing::SuspiciousSiteControllerAndroid::FromWebContents(
          GetActiveWebContents());
  ASSERT_TRUE(controller);

  controller->OnContinueButtonClicked();

  EXPECT_FALSE(safe_browsing::SuspiciousSiteControllerAndroid::FromWebContents(
      GetActiveWebContents()));
}

IN_PROC_BROWSER_TEST_F(SuspiciousSiteBrowserTest,
                       AllowlistedSiteBypassesWarning) {
  GURL malicious_url = embedded_test_server()->GetURL("/title1.html");
  SetURLThreatType(malicious_url,
                   SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  // 1. Navigate and click Continue anyway to allowlist the site.
  content::NavigateToURLBlockUntilNavigationsComplete(
      GetActiveWebContents(), malicious_url,
      /* number_of_navigations= */ 1);

  auto* controller =
      safe_browsing::SuspiciousSiteControllerAndroid::FromWebContents(
          GetActiveWebContents());
  ASSERT_TRUE(controller);
  controller->OnContinueButtonClicked();
  EXPECT_FALSE(safe_browsing::SuspiciousSiteControllerAndroid::FromWebContents(
      GetActiveWebContents()));

  // 2. Navigate away to reset state.
  content::NavigateToURLBlockUntilNavigationsComplete(
      GetActiveWebContents(), GURL("about:blank"),
      /* number_of_navigations= */ 1);

  // 3. Navigate back to the malicious URL. Because it was allowlisted, no
  // dialog should be shown.
  base::test::TestFuture<void> shown_future;
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      shown_future.GetCallback());
  content::NavigateToURLBlockUntilNavigationsComplete(
      GetActiveWebContents(), malicious_url,
      /* number_of_navigations= */ 1);

  EXPECT_FALSE(shown_future.IsReady());
  EXPECT_FALSE(safe_browsing::SuspiciousSiteControllerAndroid::FromWebContents(
      GetActiveWebContents()));
}

IN_PROC_BROWSER_TEST_F(SuspiciousSiteBrowserTest,
                       NavigateAwayDismissesWarning) {
  GURL malicious_url = embedded_test_server()->GetURL("/title1.html");
  GURL safe_url = embedded_test_server()->GetURL("/title2.html");
  SetURLThreatType(malicious_url,
                   SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  base::test::TestFuture<void> shown_future;
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      shown_future.GetCallback());

  content::NavigateToURLBlockUntilNavigationsComplete(
      GetActiveWebContents(), malicious_url,
      /* number_of_navigations= */ 1);

  EXPECT_TRUE(shown_future.Wait());
  EXPECT_TRUE(safe_browsing::SuspiciousSiteControllerAndroid::FromWebContents(
      GetActiveWebContents()));

  // Navigate to a distinct safe URL without dismissing the dialog.
  content::NavigateToURLBlockUntilNavigationsComplete(
      GetActiveWebContents(), safe_url,
      /* number_of_navigations= */ 1);

  EXPECT_FALSE(safe_browsing::SuspiciousSiteControllerAndroid::FromWebContents(
      GetActiveWebContents()));
}

IN_PROC_BROWSER_TEST_F(SuspiciousSiteBrowserTest,
                       TabSwitchingHidesAndRestoresWarning) {
  GURL malicious_url = embedded_test_server()->GetURL("/title1.html");
  SetURLThreatType(malicious_url,
                   SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  base::test::TestFuture<void> shown_future;
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      shown_future.GetCallback());

  content::NavigateToURLBlockUntilNavigationsComplete(
      GetActiveWebContents(), malicious_url,
      /* number_of_navigations= */ 1);

  EXPECT_TRUE(shown_future.Wait());
  auto* controller =
      safe_browsing::SuspiciousSiteControllerAndroid::FromWebContents(
          GetActiveWebContents());
  ASSERT_TRUE(controller);

  // 1. Wait for Dialog Dismissal on Hide
  base::test::TestFuture<void> dismissed_future;
  SuspiciousSiteControllerAndroid::SetDialogDismissedCallbackForTesting(
      dismissed_future.GetCallback());

  // Hide tab (simulating switching away to another tab).
  // Note: In an AndroidBrowserTest, calling WebContents::WasHidden() doesn't
  // reliably trigger the Java-side ModalDialogManager to dismiss the dialog
  // with TAB_SWITCHED. We simulate the dismissal from Java directly.
  GetActiveWebContents()->WasHidden();
  controller->CloseDialog(ui::ModalDialogWrapper::DismissalCause::TAB_SWITCHED);

  EXPECT_TRUE(dismissed_future.Wait());

  // 2. Wait for Dialog Reshown on Show
  base::test::TestFuture<void> restored_shown_future;
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      restored_shown_future.GetCallback());

  // Show tab again (simulating switching back to this tab).
  GetActiveWebContents()->WasShown();
  EXPECT_TRUE(restored_shown_future.Wait());

  EXPECT_TRUE(safe_browsing::SuspiciousSiteControllerAndroid::FromWebContents(
      GetActiveWebContents()));
}

IN_PROC_BROWSER_TEST_F(SuspiciousSiteBrowserTest,
                       InterstitialPrecedenceOverWarning) {
  GURL phishing_url = embedded_test_server()->GetURL("/title1.html");
  GURL redirect_url =
      embedded_test_server()->GetURL("/server-redirect?" + phishing_url.spec());

  // Mark 1st URL in redirect chain as suspicious warning, and 2nd URL as
  // phishing interstitial.
  SetURLThreatType(redirect_url,
                   SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);
  SetURLThreatType(phishing_url, SBThreatType::SB_THREAT_TYPE_URL_PHISHING);

  base::test::TestFuture<void> shown_future;
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      shown_future.GetCallback());

  content::NavigateToURLBlockUntilNavigationsComplete(
      GetActiveWebContents(), redirect_url,
      /* number_of_navigations= */ 1);

  // Full page interstitial takes precedence; warning dialog should not be
  // shown.
  EXPECT_FALSE(shown_future.IsReady());
  EXPECT_FALSE(safe_browsing::SuspiciousSiteControllerAndroid::FromWebContents(
      GetActiveWebContents()));
}

IN_PROC_BROWSER_TEST_F(SuspiciousSiteBrowserTest,
                       WarningOnIntermediateRedirect) {
  GURL target_url = embedded_test_server()->GetURL("/title1.html");
  GURL redirect_url =
      embedded_test_server()->GetURL("/server-redirect?" + target_url.spec());

  // Mark intermediate redirect URL as suspicious, but final destination as
  // safe.
  SetURLThreatType(redirect_url,
                   SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  base::test::TestFuture<void> shown_future;
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      shown_future.GetCallback());

  content::NavigateToURLBlockUntilNavigationsComplete(
      GetActiveWebContents(), redirect_url,
      /* number_of_navigations= */ 1);

  EXPECT_TRUE(shown_future.Wait());
  EXPECT_TRUE(safe_browsing::SuspiciousSiteControllerAndroid::FromWebContents(
      GetActiveWebContents()));
}

// Regression test for crbug.com/553253227.
IN_PROC_BROWSER_TEST_F(SuspiciousSiteBrowserTest,
                       CrossHostRedirectSuppressesWarning) {
  GURL clean_url = embedded_test_server()->GetURL("clean.test", "/title1.html");
  GURL redirect_url = embedded_test_server()->GetURL(
      "suspicious.test", "/server-redirect?" + clean_url.spec());

  SetURLThreatType(redirect_url,
                   SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  base::test::TestFuture<void> shown_future;
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      shown_future.GetCallback());

  content::NavigateToURLBlockUntilNavigationsComplete(
      GetActiveWebContents(), redirect_url,
      /* number_of_navigations= */ 1);

  EXPECT_EQ(GetActiveWebContents()->GetLastCommittedURL(), clean_url);
  EXPECT_FALSE(shown_future.IsReady());
  EXPECT_FALSE(safe_browsing::SuspiciousSiteControllerAndroid::FromWebContents(
      GetActiveWebContents()));

  std::unique_ptr<security_state::VisibleSecurityState> security_state =
      chrome_security_state::GetVisibleSecurityState(GetActiveWebContents());
  ASSERT_TRUE(security_state);
  EXPECT_NE(security_state->malicious_content_status,
            security_state::MALICIOUS_CONTENT_STATUS_WARNABLE_SUSPICIOUS_SITE);

  Profile* profile =
      Profile::FromBrowserContext(GetActiveWebContents()->GetBrowserContext());
  HostContentSettingsMap* hcsm =
      HostContentSettingsMapFactory::GetForProfile(profile);
  EXPECT_FALSE(SuspiciousSiteWarningAllowlist(hcsm).IsSiteAllowedForHost(
      std::string(clean_url.host())));
}

IN_PROC_BROWSER_TEST_F(SuspiciousSiteBrowserTest, ErrorPageDismissesWarning) {
  GURL error_url("https://127.0.0.1:1/");
  SetURLThreatType(error_url,
                   SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  content::NavigateToURLBlockUntilNavigationsComplete(
      GetActiveWebContents(), error_url,
      /* number_of_navigations= */ 1);

  // Error page should dismiss warning controller.
  EXPECT_FALSE(safe_browsing::SuspiciousSiteControllerAndroid::FromWebContents(
      GetActiveWebContents()));
}

IN_PROC_BROWSER_TEST_F(SuspiciousSiteBrowserTest,
                       WarningPersistsAcrossSameOriginBlobNavigation) {
  base::HistogramTester histogram_tester;
  GURL suspicious_url = embedded_test_server()->GetURL("/title1.html");
  SetURLThreatType(suspicious_url,
                   SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  base::test::TestFuture<void> shown_future;
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      shown_future.GetCallback());

  content::NavigateToURLBlockUntilNavigationsComplete(
      GetActiveWebContents(), suspicious_url,
      /*number_of_navigations=*/1);

  ASSERT_TRUE(shown_future.Wait());
  ASSERT_TRUE(
      SuspiciousSiteControllerAndroid::FromWebContents(GetActiveWebContents()));

  // Page script navigates top frame to a same-origin blob: document.
  content::TestNavigationObserver nav_observer(GetActiveWebContents());
  content::ExecuteScriptAsync(GetActiveWebContents(), R"(
    const blob = new Blob(['<html><body>spoof</body></html>'],
                          {type: 'text/html'});
    location.replace(URL.createObjectURL(blob));
  )");
  nav_observer.Wait();

  EXPECT_TRUE(GetActiveWebContents()->GetLastCommittedURL().SchemeIsBlob());
  auto* controller =
      SuspiciousSiteControllerAndroid::FromWebContents(GetActiveWebContents());
  ASSERT_TRUE(controller);
  EXPECT_TRUE(controller->HasDialogViewForTesting());

  std::unique_ptr<security_state::VisibleSecurityState> security_state =
      chrome_security_state::GetVisibleSecurityState(GetActiveWebContents());
  ASSERT_TRUE(security_state);
  EXPECT_EQ(security_state->malicious_content_status,
            security_state::MALICIOUS_CONTENT_STATUS_WARNABLE_SUSPICIOUS_SITE);

  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteWarningUserInteraction::kShown, 1);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteWarningUserInteraction::kManualNavigation, 0);
  histogram_tester.ExpectTotalCount(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome", 0);

  // Navigating away to a safe HTTP page should cleanly dismiss the warning.
  GURL safe_url = embedded_test_server()->GetURL("/title2.html");
  content::NavigateToURLBlockUntilNavigationsComplete(
      GetActiveWebContents(), safe_url,
      /*number_of_navigations=*/1);

  EXPECT_FALSE(
      SuspiciousSiteControllerAndroid::FromWebContents(GetActiveWebContents()));
  security_state =
      chrome_security_state::GetVisibleSecurityState(GetActiveWebContents());
  ASSERT_TRUE(security_state);
  EXPECT_NE(security_state->malicious_content_status,
            security_state::MALICIOUS_CONTENT_STATUS_WARNABLE_SUSPICIOUS_SITE);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteWarningUserInteraction::kManualNavigation, 1);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
      SuspiciousSiteWarningOutcome::kAdhered, 1);
}

IN_PROC_BROWSER_TEST_F(
    SuspiciousSiteBrowserTest,
    WarningPersistsAcrossHistoryAssignBlobAndBackBFCacheRoundTrip) {
  if (!content::BackForwardCache::IsBackForwardCacheFeatureEnabled()) {
    GTEST_SKIP();
  }

  base::HistogramTester histogram_tester;
  GURL suspicious_url =
      embedded_test_server()->GetURL("suspicious.test", "/title1.html");
  SetURLThreatType(suspicious_url,
                   SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  // Flush the initial tab load, then navigate to `suspicious_url` via a
  // renderer-initiated navigation so both the initial load and the later
  // `history.back()` go through RequestDesktopSiteWebContentsObserverAndroid
  // with matching UA override state (otherwise on desktop/tablet Android,
  // C++ browser-initiated LoadURL commits with UA override false while
  // renderer-initiated `history.back()` sets it true, evicting BFCache with
  // kUserAgentOverrideDiffers).
  content::NavigateToURLBlockUntilNavigationsComplete(
      GetActiveWebContents(), GURL("about:blank"),
      /*number_of_navigations=*/1);

  base::test::TestFuture<void> shown_future;
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      shown_future.GetCallback());

  content::TestNavigationObserver suspicious_observer(GetActiveWebContents());
  content::ExecuteScriptAsync(
      GetActiveWebContents(),
      content::JsReplace("location.href = $1;", suspicious_url));
  suspicious_observer.Wait();

  ASSERT_EQ(GetActiveWebContents()->GetLastCommittedURL(), suspicious_url);
  ASSERT_TRUE(shown_future.Wait());
  ASSERT_TRUE(
      SuspiciousSiteControllerAndroid::FromWebContents(GetActiveWebContents()));
  content::RenderFrameHostWrapper initial_rfh(
      GetActiveWebContents()->GetPrimaryMainFrame());

  // History-pushing location.assign() to a same-origin blob: caches the flagged
  // HTTP(S) page in BFCache while keeping the warning active.
  content::TestNavigationObserver blob_observer(GetActiveWebContents());
  content::ExecuteScriptAsync(GetActiveWebContents(), R"(
    const blob = new Blob(['<html><body>blob</body></html>'],
                          {type: 'text/html'});
    location.assign(URL.createObjectURL(blob));
  )");
  blob_observer.Wait();

  EXPECT_TRUE(GetActiveWebContents()->GetLastCommittedURL().SchemeIsBlob());
  ASSERT_TRUE(initial_rfh.get());
  EXPECT_EQ(initial_rfh->GetLifecycleState(),
            content::RenderFrameHost::LifecycleState::kInBackForwardCache);
  EXPECT_TRUE(
      SuspiciousSiteControllerAndroid::FromWebContents(GetActiveWebContents()));

  // Restoring the flagged page from BFCache via history.back() must keep the
  // controller and Suspicious indicator intact.
  content::TestNavigationObserver back_observer(GetActiveWebContents());
  content::ExecuteScriptAsync(GetActiveWebContents(), "history.back();");
  back_observer.Wait();

  EXPECT_EQ(GetActiveWebContents()->GetLastCommittedURL(), suspicious_url);
  EXPECT_EQ(GetActiveWebContents()->GetPrimaryMainFrame(), initial_rfh.get());
  auto* controller =
      SuspiciousSiteControllerAndroid::FromWebContents(GetActiveWebContents());
  ASSERT_TRUE(controller);
  EXPECT_TRUE(controller->HasDialogViewForTesting());

  std::unique_ptr<security_state::VisibleSecurityState> security_state =
      chrome_security_state::GetVisibleSecurityState(GetActiveWebContents());
  ASSERT_TRUE(security_state);
  EXPECT_EQ(security_state->malicious_content_status,
            security_state::MALICIOUS_CONTENT_STATUS_WARNABLE_SUSPICIOUS_SITE);

  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteWarningUserInteraction::kShown, 1);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteWarningUserInteraction::kManualNavigation, 0);
  histogram_tester.ExpectTotalCount(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome", 0);
}

IN_PROC_BROWSER_TEST_F(SuspiciousSiteBrowserTest,
                       LateVerdictOnFastBlobNavigationFlushesBackForwardCache) {
  if (!content::BackForwardCache::IsBackForwardCacheFeatureEnabled()) {
    GTEST_SKIP();
  }

  GURL suspicious_url =
      embedded_test_server()->GetURL("suspicious.test", "/title1.html");

  content::NavigateToURLBlockUntilNavigationsComplete(
      GetActiveWebContents(), GURL("about:blank"),
      /*number_of_navigations=*/1);

  content::TestNavigationManager nav_manager(GetActiveWebContents(),
                                             suspicious_url);
  content::ExecuteScriptAsync(
      GetActiveWebContents(),
      content::JsReplace("location.href = $1;", suspicious_url));
  ASSERT_TRUE(nav_manager.WaitForRequestStart());
  const int64_t flagged_nav_id =
      nav_manager.GetNavigationHandle()->GetNavigationId();
  ASSERT_TRUE(nav_manager.WaitForNavigationFinished());
  ASSERT_TRUE(content::WaitForLoadStop(GetActiveWebContents()));
  ASSERT_EQ(GetActiveWebContents()->GetLastCommittedURL(), suspicious_url);
  content::RenderFrameHostWrapper initial_rfh(
      GetActiveWebContents()->GetPrimaryMainFrame());

  // Push a same-origin blob: navigation before the verdict arrives so
  // `initial_rfh` enters BFCache with no controller attached yet.
  content::TestNavigationObserver blob_observer(GetActiveWebContents());
  content::ExecuteScriptAsync(GetActiveWebContents(), R"(
    const blob = new Blob(['<html><body>blob</body></html>'],
                          {type: 'text/html'});
    location.assign(URL.createObjectURL(blob));
  )");
  blob_observer.Wait();
  ASSERT_TRUE(GetActiveWebContents()->GetLastCommittedURL().SchemeIsBlob());
  ASSERT_TRUE(initial_rfh.get());
  ASSERT_EQ(initial_rfh->GetLifecycleState(),
            content::RenderFrameHost::LifecycleState::kInBackForwardCache);

  // Deliver the late verdict while on the blob: document. Because
  // `flagged_document_` could not be recorded for `initial_rfh`,
  // `MaybeShowDialog()` must flush BFCache so `history.back()` cannot restore
  // the cached page unwarned.
  base::test::TestFuture<void> shown_future;
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      shown_future.GetCallback());

  security_interstitials::UnsafeResource resource;
  resource.url = suspicious_url;
  resource.threat_type = SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE;
  resource.threat_source = ThreatSource::URL_REAL_TIME_CHECK;
  resource.is_async_check = true;
  resource.navigation_id = flagged_nav_id;
  resource.rfh_locator =
      security_interstitials::UnsafeResourceLocator::CreateForFrameTreeNodeId(
          GetActiveWebContents()
              ->GetPrimaryMainFrame()
              ->GetFrameTreeNodeId()
              .value());
  SuspiciousSiteControllerAndroid::ShowForWebContents(GetActiveWebContents(),
                                                      resource);

  ASSERT_TRUE(shown_future.Wait());
  auto* controller =
      SuspiciousSiteControllerAndroid::FromWebContents(GetActiveWebContents());
  ASSERT_TRUE(controller);
  EXPECT_TRUE(controller->HasDialogViewForTesting());
  EXPECT_TRUE(initial_rfh.WaitUntilRenderFrameDeleted());
}

IN_PROC_BROWSER_TEST_F(
    SuspiciousSiteBrowserTest,
    WarningPersistsWhenStalledPendingFlaggedNavCanceledByBlob) {
  base::HistogramTester histogram_tester;
  net::EmbeddedTestServer stalled_server;
  net::test_server::ControllableHttpResponse stalled_response(&stalled_server,
                                                              "/stalled");
  ASSERT_TRUE(stalled_server.Start());

  GURL suspicious_url =
      embedded_test_server()->GetURL("suspicious.test", "/title1.html");
  GURL stalled_url = stalled_server.GetURL("suspicious.test", "/stalled");
  SetURLThreatType(suspicious_url,
                   SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);
  SetURLThreatType(stalled_url,
                   SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  base::test::TestFuture<void> shown_future;
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      shown_future.GetCallback());

  content::NavigateToURLBlockUntilNavigationsComplete(
      GetActiveWebContents(), suspicious_url,
      /*number_of_navigations=*/1);

  ASSERT_TRUE(shown_future.Wait());
  auto* initial_controller =
      SuspiciousSiteControllerAndroid::FromWebContents(GetActiveWebContents());
  ASSERT_TRUE(initial_controller);

  // Start a stalled navigation to a second flagged URL and wait until its
  // Safe Browsing verdict has stashed pending_resource_ pre-commit.
  content::ExecuteScriptAsync(
      GetActiveWebContents(),
      content::JsReplace("location.href = $1;", stalled_url));
  stalled_response.WaitForRequest();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    auto* current = SuspiciousSiteControllerAndroid::FromWebContents(
        GetActiveWebContents());
    return current != initial_controller ||
           current->HasPendingResourceForTesting();
  }));

  ASSERT_EQ(
      SuspiciousSiteControllerAndroid::FromWebContents(GetActiveWebContents()),
      initial_controller);

  // Cancel the stalled navigation with a same-origin blob: replacement.
  content::TestNavigationObserver blob_observer(GetActiveWebContents());
  content::ExecuteScriptAsync(GetActiveWebContents(), R"(
    const blob = new Blob(['<html><body>spoof</body></html>'],
                          {type: 'text/html'});
    location.replace(URL.createObjectURL(blob));
  )");
  blob_observer.Wait();

  EXPECT_TRUE(GetActiveWebContents()->GetLastCommittedURL().SchemeIsBlob());
  ASSERT_EQ(
      SuspiciousSiteControllerAndroid::FromWebContents(GetActiveWebContents()),
      initial_controller);
  EXPECT_FALSE(initial_controller->HasPendingResourceForTesting());
  EXPECT_TRUE(initial_controller->HasDialogViewForTesting());

  std::unique_ptr<security_state::VisibleSecurityState> security_state =
      chrome_security_state::GetVisibleSecurityState(GetActiveWebContents());
  ASSERT_TRUE(security_state);
  EXPECT_EQ(security_state->malicious_content_status,
            security_state::MALICIOUS_CONTENT_STATUS_WARNABLE_SUSPICIOUS_SITE);

  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteWarningUserInteraction::kShown, 1);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteWarningUserInteraction::kManualNavigation, 0);
  histogram_tester.ExpectTotalCount(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome", 0);
}

}  // namespace safe_browsing
