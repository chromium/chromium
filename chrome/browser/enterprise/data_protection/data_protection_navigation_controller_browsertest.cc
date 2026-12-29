// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/data_protection/data_protection_navigation_controller.h"

#include <optional>

#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "base/strings/stringprintf.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/enterprise/connectors/referrer_cache_utils.h"
#include "chrome/browser/enterprise/connectors/test/deep_scanning_test_utils.h"
#include "chrome/browser/policy/dm_token_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/safe_browsing/download_protection/download_protection_util.h"
#include "chrome/browser/safe_browsing/navigation_observer/safe_browsing_navigation_observer_manager_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/toasts/api/toast_id.h"
#include "chrome/browser/ui/toasts/toast_controller.h"
#include "chrome/browser/ui/toasts/toast_view.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/download/public/common/mock_download_item.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/enterprise/connectors/core/common.h"
#include "components/enterprise/connectors/core/connectors_prefs.h"
#include "components/enterprise/connectors/core/features.h"
#include "components/enterprise/connectors/core/reporting_constants.h"
#include "components/enterprise/connectors/core/reporting_test_utils.h"
#include "components/enterprise/data_controls/core/browser/test_utils.h"
#include "components/policy/core/common/cloud/dm_token.h"
#include "components/policy/core/common/policy_types.h"
#include "components/prefs/pref_service.h"
#include "components/safe_browsing/content/browser/navigation_observer/safe_browsing_navigation_observer.h"
#include "components/safe_browsing/content/browser/navigation_observer/safe_browsing_navigation_observer_manager.h"
#include "components/safe_browsing/core/common/safe_browsing_prefs.h"
#include "components/sessions/content/session_tab_helper.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_utils.h"
#include "extensions/buildflags/buildflags.h"
#include "net/dns/mock_host_resolver.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/views/controls/label.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) && \
    BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "chrome/browser/enterprise/connectors/reporting/extension_actor_tracker.h"
#include "content/public/test/mock_navigation_handle.h"
#include "ui/base/page_transition_types.h"
#endif

using ::testing::Return;
using ::testing::ReturnRef;

namespace enterprise_data_protection {

namespace {

const char* GetAnalysisPolicy() {
  static base::NoDestructor<std::string> policy(base::StringPrintf(
      R"({
        "service_provider": "google",
        "enable": [
          {
            "url_list": ["*"],
            "tags": ["%s", "%s"]
          }
        ],
        "block_until_verdict": 1
      })",
      enterprise_connectors::kDlpTag, enterprise_connectors::kMalwareTag));
  return policy->c_str();
}

// The network request connector uses an audit-only policy schema.
constexpr char kNetworkRequestPolicy[] = R"({
  "audit": {
    "tab_domain": ["*"],
    "request_domain": ["*"]
  },
  "tags": ["dlp"]
})";

}  // namespace

class DataProtectionNavigationControllerTest : public InProcessBrowserTest {
 public:
  DataProtectionNavigationControllerTest() {}

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();

    ASSERT_TRUE(embedded_test_server()->Start());

    policy::SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
  }

  safe_browsing::NavigationEventList* navigation_event_list() {
    return safe_browsing::SafeBrowsingNavigationObserverManagerFactory::
        GetForBrowserContext(browser()->GetProfile())
            ->navigation_event_list();
  }

  content::WebContents* contents() {
    return browser()->GetTabStripModel()->GetActiveWebContents();
  }

  GURL main_url() {
    return embedded_test_server()->GetURL("/simple_page.html");
  }

  GURL secondary_url() { return GURL("http://a.com/"); }

  void AddFakeNavigationsToChain() {
    base::Time now = base::Time::Now();
    base::Time one_second_ago = base::Time::FromSecondsSinceUnixEpoch(
        now.InSecondsFSinceUnixEpoch() - 1.0);
    auto tab_id = sessions::SessionTabHelper::IdForTab(
        browser()->GetTabStripModel()->GetActiveWebContents());

    std::unique_ptr<safe_browsing::NavigationEvent> first_navigation =
        std::make_unique<safe_browsing::NavigationEvent>();
    first_navigation->original_request_url = secondary_url();
    first_navigation->last_updated = one_second_ago;
    first_navigation->navigation_initiation =
        safe_browsing::ReferrerChainEntry::BROWSER_INITIATED;
    first_navigation->target_tab_id = tab_id;
    navigation_event_list()->RecordNavigationEvent(std::move(first_navigation));

    std::unique_ptr<safe_browsing::NavigationEvent> second_navigation =
        std::make_unique<safe_browsing::NavigationEvent>();
    second_navigation->source_url = secondary_url();
    second_navigation->original_request_url = main_url();
    second_navigation->last_updated = now;
    second_navigation->navigation_initiation =
        safe_browsing::ReferrerChainEntry::BROWSER_INITIATED;
    second_navigation->target_tab_id = tab_id;
    navigation_event_list()->RecordNavigationEvent(
        std::move(second_navigation));
  }

  ~DataProtectionNavigationControllerTest() override = default;
};

IN_PROC_BROWSER_TEST_F(DataProtectionNavigationControllerTest, PolicyUnset) {
  auto chain = enterprise_connectors::GetReferrerChain(
      main_url(), *browser()->GetTabStripModel()->GetActiveWebContents());
  ASSERT_TRUE(chain.empty());

  AddFakeNavigationsToChain();

  // Without any of the policies using the referrer chain cache enabled,
  // navigating should NOT populate the cache.
  ASSERT_FALSE(enterprise_connectors::HasCachedChainForTesting(*contents()));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_url()));
  ASSERT_FALSE(enterprise_connectors::HasCachedChainForTesting(*contents()));

  // The chain can still be retrieved using the SB cache.
  chain = enterprise_connectors::GetReferrerChain(main_url(), *contents());
  ASSERT_EQ(chain.size(), 2);
  ASSERT_EQ(chain[0].url(), main_url());
  ASSERT_EQ(chain[1].url(), secondary_url());
}

IN_PROC_BROWSER_TEST_F(DataProtectionNavigationControllerTest,
                       FromWebContents) {
  EXPECT_EQ(DataProtectionNavigationController::FromWebContents(nullptr),
            nullptr);
  EXPECT_NE(DataProtectionNavigationController::FromWebContents(contents()),
            nullptr);
}

IN_PROC_BROWSER_TEST_F(DataProtectionNavigationControllerTest,
                       SafeBrowsingDisabled_PolicyUnset_NoObserver) {
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kSafeBrowsingEnabled,
                                                  false);
  ASSERT_FALSE(enterprise_connectors::IsReferrerChainNeededForEnterprise(
      browser()->GetProfile()));

  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), main_url(),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));

  EXPECT_FALSE(safe_browsing::SafeBrowsingNavigationObserver::FromWebContents(
      contents()));
}

#if BUILDFLAG(ENTERPRISE_SCREENSHOT_PROTECTION)
IN_PROC_BROWSER_TEST_F(DataProtectionNavigationControllerTest,
                       IsScreenShareBlocked) {
  EXPECT_FALSE(IsScreenShareBlocked(nullptr));
  EXPECT_FALSE(IsScreenShareBlocked(contents()));

  data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(), {R"({
      "name": "block_screenshot",
      "rule_id": "1234",
      "sources": {
        "urls": ["*"]
      },
      "restrictions": [
        {"class": "SCREENSHOT", "level": "BLOCK"}
      ]
    })"});

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_url()));
  EXPECT_TRUE(IsScreenShareBlocked(contents()));

  data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(), {});
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));
  EXPECT_FALSE(IsScreenShareBlocked(contents()));
}
#endif  // BUILDFLAG(ENTERPRISE_SCREENSHOT_PROTECTION)

IN_PROC_BROWSER_TEST_F(DataProtectionNavigationControllerTest, DownloadItem) {
  auto chain = enterprise_connectors::GetReferrerChain(
      main_url(), *browser()->GetTabStripModel()->GetActiveWebContents());
  ASSERT_TRUE(chain.empty());

  enterprise_connectors::test::SetAnalysisConnector(
      browser()->GetProfile()->GetPrefs(),
      enterprise_connectors::AnalysisConnector::FILE_DOWNLOADED,
      GetAnalysisPolicy());
  AddFakeNavigationsToChain();
  ASSERT_FALSE(enterprise_connectors::HasCachedChainForTesting(*contents()));

  GURL download_url("https://fake.download/");
  GURL download_tab_url = main_url();
  std::vector<GURL> download_redirects = {
      GURL("https://foo.com"),
      GURL("https://bar.com"),
  };
  download::MockDownloadItem download;
  EXPECT_CALL(download, GetURL()).WillRepeatedly(ReturnRef(download_url));
  EXPECT_CALL(download, GetTabUrl())
      .WillRepeatedly(ReturnRef(download_tab_url));
  EXPECT_CALL(download, GetUrlChain())
      .WillRepeatedly(ReturnRef(download_redirects));

  auto contents_chain =
      enterprise_connectors::GetReferrerChain(GURL(), *contents());
  ASSERT_TRUE(contents_chain.empty());

  // Since the contents have no chain, the download's chain only consists of its
  // own URL.
  auto download_chain =
      safe_browsing::GetOrIdentifyReferrerChainForEnterprise(download);
  ASSERT_EQ(download_chain.size(), 1);
  ASSERT_EQ(download_chain[0].url(), download_url);
  ASSERT_TRUE(enterprise_connectors::HasCachedChainForTesting(download));

  // Navigating shouldn't affect the already-cached download chain, even though
  // the contents's chain itself will be updated.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_url()));

  download_chain =
      safe_browsing::GetOrIdentifyReferrerChainForEnterprise(download);
  ASSERT_EQ(download_chain.size(), 1);
  ASSERT_EQ(download_chain[0].url(), download_url);
  ASSERT_TRUE(enterprise_connectors::HasCachedChainForTesting(download));

  contents_chain =
      enterprise_connectors::GetReferrerChain(main_url(), *contents());
  ASSERT_EQ(contents_chain.size(), 2);
  ASSERT_EQ(contents_chain[0].url(), main_url());
  ASSERT_EQ(contents_chain[1].url(), secondary_url());
}

class DataProtectionNavigationControllerPolicyTest
    : public DataProtectionNavigationControllerTest,
      public testing::WithParamInterface<
          base::RepeatingCallback<void(PrefService*)>> {
 public:
  DataProtectionNavigationControllerPolicyTest() {
    scoped_feature_list_.InitAndEnableFeature(
        enterprise_connectors::kEnableAuditOnlyNetworkRequestConnector);
  }

  void EnablePolicy() { GetParam().Run(browser()->GetProfile()->GetPrefs()); }

  void TearDownOnMainThread() override {
    enterprise_connectors::test::ClearAnalysisConnector(
        browser()->GetProfile()->GetPrefs(),
        enterprise_connectors::AnalysisConnector::BULK_DATA_ENTRY);
    enterprise_connectors::test::ClearAnalysisConnector(
        browser()->GetProfile()->GetPrefs(),
        enterprise_connectors::AnalysisConnector::FILE_ATTACHED);
    enterprise_connectors::test::ClearAnalysisConnector(
        browser()->GetProfile()->GetPrefs(),
        enterprise_connectors::AnalysisConnector::FILE_DOWNLOADED);
#if BUILDFLAG(IS_CHROMEOS)
    enterprise_connectors::test::ClearAnalysisConnector(
        browser()->GetProfile()->GetPrefs(),
        enterprise_connectors::AnalysisConnector::FILE_TRANSFER);
#endif
    enterprise_connectors::test::ClearAnalysisConnector(
        browser()->GetProfile()->GetPrefs(),
        enterprise_connectors::AnalysisConnector::PRINT);
    enterprise_connectors::test::ClearAnalysisConnector(
        browser()->GetProfile()->GetPrefs(),
        enterprise_connectors::AnalysisConnector::NETWORK_REQUEST);
    enterprise_connectors::test::SetOnSecurityEventReporting(
        browser()->GetProfile()->GetPrefs(), false);
    browser()->GetProfile()->GetPrefs()->ClearPref(
        enterprise_connectors::kEnterpriseRealTimeUrlCheckMode);
    browser()->GetProfile()->GetPrefs()->ClearPref(
        enterprise_connectors::kEnterpriseRealTimeUrlCheckScope);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_P(DataProtectionNavigationControllerPolicyTest,
                       PolicySet) {
  auto chain = enterprise_connectors::GetReferrerChain(
      main_url(), *browser()->GetTabStripModel()->GetActiveWebContents());
  ASSERT_TRUE(chain.empty());

  EnablePolicy();
  AddFakeNavigationsToChain();

  // With one of the policies using the referrer chain cache enabled, navigating
  // should automatically populate the cache.
  ASSERT_FALSE(enterprise_connectors::HasCachedChainForTesting(*contents()));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_url()));
  ASSERT_TRUE(enterprise_connectors::HasCachedChainForTesting(*contents()));

  chain = enterprise_connectors::GetReferrerChain(
      main_url(), *browser()->GetTabStripModel()->GetActiveWebContents());
  ASSERT_EQ(chain.size(), 2);
  ASSERT_EQ(chain[0].url(), main_url());
  ASSERT_EQ(chain[1].url(), secondary_url());
}

IN_PROC_BROWSER_TEST_P(DataProtectionNavigationControllerPolicyTest,
                       IsReferrerChainNeededForEnterprise) {
  EXPECT_FALSE(enterprise_connectors::IsReferrerChainNeededForEnterprise(
      browser()->GetProfile()));

  EnablePolicy();

  EXPECT_TRUE(enterprise_connectors::IsReferrerChainNeededForEnterprise(
      browser()->GetProfile()));
}

IN_PROC_BROWSER_TEST_P(DataProtectionNavigationControllerPolicyTest,
                       SafeBrowsingDisabled_NewTabRecordsReferrerChain) {
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kSafeBrowsingEnabled,
                                                  false);
  EnablePolicy();
  ASSERT_FALSE(safe_browsing::IsSafeBrowsingEnabled(
      *browser()->GetProfile()->GetPrefs()));

  // The observer is attached at tab creation, so open a new tab after the
  // policy is set. Use a page that actually exists: error pages are not
  // recorded by the observer.
  const GURL url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  EXPECT_TRUE(safe_browsing::SafeBrowsingNavigationObserver::FromWebContents(
      contents()));

  auto chain = enterprise_connectors::GetReferrerChain(url, *contents());
  ASSERT_FALSE(chain.empty());
  EXPECT_EQ(chain[0].url(), url);
}

INSTANTIATE_TEST_SUITE_P(
    ,
    DataProtectionNavigationControllerPolicyTest,
    testing::Values(
        base::BindRepeating([](PrefService* prefs) {
          enterprise_connectors::test::SetAnalysisConnector(
              prefs, enterprise_connectors::AnalysisConnector::BULK_DATA_ENTRY,
              GetAnalysisPolicy());
        }),
        base::BindRepeating([](PrefService* prefs) {
          enterprise_connectors::test::SetAnalysisConnector(
              prefs, enterprise_connectors::AnalysisConnector::DATA_COPIED,
              GetAnalysisPolicy());
        }),
        base::BindRepeating([](PrefService* prefs) {
          enterprise_connectors::test::SetAnalysisConnector(
              prefs, enterprise_connectors::AnalysisConnector::FILE_ATTACHED,
              GetAnalysisPolicy());
        }),
        base::BindRepeating([](PrefService* prefs) {
          enterprise_connectors::test::SetAnalysisConnector(
              prefs, enterprise_connectors::AnalysisConnector::FILE_DOWNLOADED,
              GetAnalysisPolicy());
        }),
#if BUILDFLAG(IS_CHROMEOS)
        base::BindRepeating([](PrefService* prefs) {
          enterprise_connectors::test::SetAnalysisConnector(
              prefs, enterprise_connectors::AnalysisConnector::FILE_TRANSFER,
              GetAnalysisPolicy());
        }),
#endif
        base::BindRepeating([](PrefService* prefs) {
          enterprise_connectors::test::SetAnalysisConnector(
              prefs, enterprise_connectors::AnalysisConnector::PRINT,
              GetAnalysisPolicy());
        }),
        base::BindRepeating([](PrefService* prefs) {
          enterprise_connectors::test::SetAnalysisConnector(
              prefs, enterprise_connectors::AnalysisConnector::NETWORK_REQUEST,
              kNetworkRequestPolicy);
        }),
        base::BindRepeating([](PrefService* prefs) {
          enterprise_connectors::test::SetOnSecurityEventReporting(prefs, true);
        }),
        base::BindRepeating([](PrefService* prefs) {
          prefs->SetInteger(
              enterprise_connectors::kEnterpriseRealTimeUrlCheckMode,
              enterprise_connectors::REAL_TIME_CHECK_FOR_MAINFRAME_ENABLED);
          prefs->SetInteger(
              enterprise_connectors::kEnterpriseRealTimeUrlCheckScope,
              policy::POLICY_SCOPE_MACHINE);
        })));

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) && \
    BUILDFLAG(ENABLE_EXTENSIONS_CORE)
class DataProtectionNavigationControllerActorTest
    : public DataProtectionNavigationControllerTest {
 public:
  DataProtectionNavigationControllerActorTest() {
    scoped_feature_list_.InitAndEnableFeature(
        enterprise_connectors::kEnterpriseExtensionActorAttribution);
  }

  void SetUpOnMainThread() override {
    DataProtectionNavigationControllerTest::SetUpOnMainThread();
    enterprise_connectors::test::SetOnSecurityEventReporting(
        browser()->GetProfile()->GetPrefs(), true);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// A user navigation should clear the extension actor by the time the
// controller starts the URL lookup.
IN_PROC_BROWSER_TEST_F(DataProtectionNavigationControllerActorTest,
                       UserNavigationClearsActor) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_url()));
  enterprise_connectors::ExtensionActorTracker::SetActiveActor(
      contents(), "abcdefghijklmnopabcdefghijklmnop", "Runtime.evaluate");

  content::MockNavigationHandle handle(main_url(),
                                       contents()->GetPrimaryMainFrame());
  handle.set_is_renderer_initiated(false);
  handle.set_page_transition(ui::PAGE_TRANSITION_TYPED);
  DataProtectionNavigationController::FromWebContents(contents())
      ->DidStartNavigation(&handle);

  EXPECT_EQ(
      enterprise_connectors::ExtensionActorTracker::GetActiveActor(contents()),
      std::nullopt);
}
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) &&
        // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)
constexpr char kTabDomainNetworkRequestPolicy[] = R"({
  "audit": {
    "tab_domain": ["foo.com"],
    "request_domain": ["bar.org"]
  },
  "tags": ["dlp"]
})";

class DataProtectionNavigationControllerNetworkRequestToastTest
    : public InProcessBrowserTest {
 public:
  DataProtectionNavigationControllerNetworkRequestToastTest() {
    scoped_feature_list_.InitAndEnableFeature(
        enterprise_connectors::kEnableAuditOnlyNetworkRequestConnector);
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_test_server()->Start());
    policy::SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
  }

  void TearDownOnMainThread() override {
    policy::SetDMTokenForTesting(policy::DMToken::CreateEmptyToken());
    InProcessBrowserTest::TearDownOnMainThread();
  }

  void SetNetworkRequestPolicy(const char* policy) {
    enterprise_connectors::test::SetAnalysisConnector(
        browser()->GetProfile()->GetPrefs(),
        enterprise_connectors::AnalysisConnector::NETWORK_REQUEST, policy);
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    DataProtectionNavigationControllerNetworkRequestToastTest,
    ShowsToastOncePerSessionOnFirstMatchingPage) {
  SetNetworkRequestPolicy(kTabDomainNetworkRequestPolicy);

  auto* toast_controller = ToastController::From(browser());
  ASSERT_TRUE(toast_controller);
  EXPECT_FALSE(toast_controller->IsShowingToast());

  // Non-matching domain should not trigger the toast.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("other.com", "/title1.html")));
  EXPECT_FALSE(toast_controller->IsShowingToast());

  // First matching page should trigger the toast with the expected text.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("foo.com", "/title1.html")));
  EXPECT_TRUE(toast_controller->IsShowingToast());
  EXPECT_EQ(toast_controller->GetCurrentToastId(),
            ToastId::kEnterpriseNetworkRequestMonitoringDisclaimer);
  ASSERT_TRUE(toast_controller->GetToastViewForTesting());
  EXPECT_EQ(toast_controller->GetToastViewForTesting()
                ->label_for_testing()
                ->GetText(),
            u"Your organization reviews data sent as you browse sites");

  // Dismiss the toast so subsequent checks observe a clean UI.
  toast_controller->GetToastWidgetForTesting()->CloseNow();
  EXPECT_FALSE(toast_controller->IsShowingToast());

  // Subsequent navigation to a matching page in the same tab should not show it
  // again.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("foo.com", "/title2.html")));
  EXPECT_FALSE(toast_controller->IsShowingToast());

  // Opening a new tab to a matching page should not show it again.
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), embedded_test_server()->GetURL("foo.com", "/title1.html"),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  EXPECT_FALSE(toast_controller->IsShowingToast());

  // Opening a new browser window for the same profile should not show it again.
  BrowserWindowInterface* second_browser =
      CreateBrowser(browser()->GetProfile());
  auto* second_toast_controller = ToastController::From(second_browser);
  ASSERT_TRUE(second_toast_controller);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      second_browser,
      embedded_test_server()->GetURL("foo.com", "/title1.html")));
  EXPECT_FALSE(second_toast_controller->IsShowingToast());
}

IN_PROC_BROWSER_TEST_F(
    DataProtectionNavigationControllerNetworkRequestToastTest,
    RequestDomainOnlyPolicy) {
  SetNetworkRequestPolicy(R"({
    "audit": {
      "request_domain": ["bar.org"]
    },
    "tags": ["dlp"]
  })");

  auto* toast_controller = ToastController::From(browser());
  ASSERT_TRUE(toast_controller);

  // Exempt chrome:// pages and error pages should not show the toast.
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL("chrome://settings")));
  EXPECT_FALSE(toast_controller->IsShowingToast());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("foo.com", "/close-socket")));
  EXPECT_FALSE(toast_controller->IsShowingToast());

  // The first regular web page can trigger the policy and shows the toast.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("other.com", "/title1.html")));
  EXPECT_TRUE(toast_controller->IsShowingToast());
  EXPECT_EQ(toast_controller->GetCurrentToastId(),
            ToastId::kEnterpriseNetworkRequestMonitoringDisclaimer);
}

IN_PROC_BROWSER_TEST_F(
    DataProtectionNavigationControllerNetworkRequestToastTest,
    BackgroundTabShowsToastOnActivation) {
  SetNetworkRequestPolicy(kTabDomainNetworkRequestPolicy);

  auto* toast_controller = ToastController::From(browser());
  ASSERT_TRUE(toast_controller);

  // Start on a non-matching page.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("other.com", "/title1.html")));
  EXPECT_FALSE(toast_controller->IsShowingToast());

  // Open a matching page in a background tab: the toast should not appear over
  // the active non-matching tab.
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), embedded_test_server()->GetURL("foo.com", "/title1.html"),
      ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  EXPECT_FALSE(toast_controller->IsShowingToast());

  // Switching to the background tab should show the toast.
  browser()->GetTabStripModel()->ActivateTabAt(1);
  EXPECT_TRUE(toast_controller->IsShowingToast());
  EXPECT_EQ(toast_controller->GetCurrentToastId(),
            ToastId::kEnterpriseNetworkRequestMonitoringDisclaimer);

  // Dismiss and switch away and back: should not show again.
  toast_controller->GetToastWidgetForTesting()->CloseNow();
  browser()->GetTabStripModel()->ActivateTabAt(0);
  browser()->GetTabStripModel()->ActivateTabAt(1);
  EXPECT_FALSE(toast_controller->IsShowingToast());
}

IN_PROC_BROWSER_TEST_F(
    DataProtectionNavigationControllerNetworkRequestToastTest,
    BackgroundTabDoesNotShowToastIfAlreadyShown) {
  SetNetworkRequestPolicy(kTabDomainNetworkRequestPolicy);

  auto* toast_controller = ToastController::From(browser());
  ASSERT_TRUE(toast_controller);

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("other.com", "/title1.html")));
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), embedded_test_server()->GetURL("foo.com", "/title1.html"),
      ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  EXPECT_FALSE(toast_controller->IsShowingToast());

  // Navigate the active tab to a matching page first, showing the toast.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("foo.com", "/title2.html")));
  EXPECT_TRUE(toast_controller->IsShowingToast());
  toast_controller->GetToastWidgetForTesting()->CloseNow();
  EXPECT_FALSE(toast_controller->IsShowingToast());

  // Activating the background tab should not show the toast a second time.
  browser()->GetTabStripModel()->ActivateTabAt(1);
  EXPECT_FALSE(toast_controller->IsShowingToast());
}

IN_PROC_BROWSER_TEST_F(
    DataProtectionNavigationControllerNetworkRequestToastTest,
    DoesNotShowWithoutDmTokenOrInIncognito) {
  SetNetworkRequestPolicy(kTabDomainNetworkRequestPolicy);

  auto* toast_controller = ToastController::From(browser());
  ASSERT_TRUE(toast_controller);

  // Without a valid DM token, the policy cannot trigger.
  policy::SetDMTokenForTesting(policy::DMToken::CreateEmptyToken());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("foo.com", "/title1.html")));
  EXPECT_FALSE(toast_controller->IsShowingToast());

  // Restore DM token, but navigate in incognito: connectors are disabled.
  policy::SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  auto* incognito_toast_controller = ToastController::From(incognito_browser);
  ASSERT_TRUE(incognito_toast_controller);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      incognito_browser,
      embedded_test_server()->GetURL("foo.com", "/title1.html")));
  EXPECT_FALSE(incognito_toast_controller->IsShowingToast());
}

class DataProtectionNavigationControllerNetworkRequestToastDisabledTest
    : public DataProtectionNavigationControllerNetworkRequestToastTest {
 public:
  DataProtectionNavigationControllerNetworkRequestToastDisabledTest() {
    scoped_feature_list_.Reset();
    scoped_feature_list_.InitAndDisableFeature(
        enterprise_connectors::kEnableAuditOnlyNetworkRequestConnector);
  }
};

IN_PROC_BROWSER_TEST_F(
    DataProtectionNavigationControllerNetworkRequestToastDisabledTest,
    DoesNotShowWhenFeatureDisabled) {
  SetNetworkRequestPolicy(kTabDomainNetworkRequestPolicy);

  auto* toast_controller = ToastController::From(browser());
  ASSERT_TRUE(toast_controller);

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("foo.com", "/title1.html")));
  EXPECT_FALSE(toast_controller->IsShowingToast());
}
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)

}  // namespace enterprise_data_protection
