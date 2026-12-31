// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/new_tab_footer/footer_controller.h"

#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/extensions/extension_browsertest.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_tabrestore.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/contents_container_view.h"
#include "chrome/browser/ui/views/frame/contents_web_view.h"
#include "chrome/browser/ui/views/new_tab_footer/footer_web_view.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#include "components/prefs/pref_service.h"
#include "components/search/ntp_features.h"
#include "components/sessions/core/serialized_navigation_entry.h"
#include "components/sessions/core/serialized_user_agent_override.h"
#include "components/split_tabs/split_update_type.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "extensions/common/extension.h"
#include "extensions/test/test_extension_dir.h"
#include "net/base/url_util.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/views/test/views_test_utils.h"
#include "url/gurl.h"

namespace {
const char kNonNtpUrl[] = "https://www.google.com";
}

class FooterControllerExtensionTestBase
    : public extensions::ExtensionBrowserTest {
 public:
  void SetUpOnMainThread() override {
    extensions::ExtensionBrowserTest::SetUpOnMainThread();
    profile()->GetPrefs()->SetBoolean(prefs::kNtpFooterVisible, true);
    new_tab_footer::NewTabFooterController::From(browser())
        ->SkipErrorPageCheckForTesting(true);
  }

  scoped_refptr<const extensions::Extension> LoadNtpExtension() {
    extensions::TestExtensionDir extension_dir;
    constexpr char kManifest[] = R"(
                            {
                              "chrome_url_overrides": {
                                  "newtab": "ext.html"
                              },
                              "name": "Extension-overridden NTP",
                              "manifest_version": 3,
                              "version": "0.1"
                            })";
    extension_dir.WriteManifest(kManifest);
    extension_dir.WriteFile(FILE_PATH_LITERAL("ext.html"),
                            "<body>Extension-overridden NTP</body>");
    scoped_refptr<const extensions::Extension> extension =
        LoadExtension(extension_dir.Pack());
    return extension;
  }

  void NavigateCurrentTab(const GURL& url) {
    ui_test_utils::NavigateToURLWithDisposition(
        browser(), url, ui::mojom::WindowOpenDisposition::kCurrentTab,
        ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  }

  void OpenNewTab(const GURL& url) {
    ui_test_utils::NavigateToURLWithDisposition(
        browser(), url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
        ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  }

  void VerifyNoticeMetricsRecorded(int total_count,
                                   int management_count = 0,
                                   int extension_count = 0) {
    const std::string& notice_item = "NewTabPage.Footer.NoticeItem";
    histogram_tester_.ExpectTotalCount(notice_item, total_count);
    histogram_tester_.ExpectBucketCount(
        notice_item, new_tab_footer::FooterNoticeItem::kManagementNotice,
        management_count);
    histogram_tester_.ExpectBucketCount(
        notice_item, new_tab_footer::FooterNoticeItem::kExtensionAttribution,
        extension_count);
  }

  void TestUserPrefChanged() {
    profile()->GetPrefs()->SetBoolean(prefs::kNtpFooterVisible, false);
    auto extension = LoadNtpExtension();
    NavigateCurrentTab(extension->url());
    ASSERT_FALSE(footer()->GetVisible());

    profile()->GetPrefs()->SetBoolean(prefs::kNtpFooterVisible, true);
    EXPECT_TRUE(footer()->GetVisible());

    profile()->GetPrefs()->SetBoolean(prefs::kNtpFooterVisible, false);
    EXPECT_FALSE(footer()->GetVisible());
  }

  void TestAttributionPolicyChanged() {
    auto extension = LoadNtpExtension();
    ASSERT_FALSE(footer()->GetVisible());

    NavigateCurrentTab(extension->url());
    EXPECT_TRUE(footer()->GetVisible());

    profile()->GetPrefs()->SetBoolean(
        prefs::kNTPFooterExtensionAttributionEnabled, false);
    EXPECT_FALSE(footer()->GetVisible());

    profile()->GetPrefs()->SetBoolean(
        prefs::kNTPFooterExtensionAttributionEnabled, true);
    EXPECT_TRUE(footer()->GetVisible());
  }

  void TestMetricsRecorded() {
    const std::string& visible_on_load = "NewTabPage.Footer.VisibleOnLoad";

    auto extension = LoadNtpExtension();
    histogram_tester_.ExpectTotalCount(visible_on_load, 0);
    VerifyNoticeMetricsRecorded(0);

    NavigateCurrentTab(extension->url());
    histogram_tester_.ExpectTotalCount(visible_on_load, 1);
    histogram_tester_.ExpectBucketCount(visible_on_load, true, 1);
    VerifyNoticeMetricsRecorded(/*total_count= */ 1, /*management_count= */ 0,
                                /*extension_count= */ 1);

    profile()->GetPrefs()->SetBoolean(
        prefs::kNTPFooterExtensionAttributionEnabled, false);
    histogram_tester_.ExpectTotalCount(visible_on_load, 1);
    histogram_tester_.ExpectBucketCount(visible_on_load, true, 1);

    NavigateCurrentTab(extension->url());
    histogram_tester_.ExpectTotalCount(visible_on_load, 2);
    histogram_tester_.ExpectBucketCount(visible_on_load, true, 1);
    histogram_tester_.ExpectBucketCount(visible_on_load, false, 1);
    VerifyNoticeMetricsRecorded(/*total_count= */ 1, /*management_count= */ 0,
                                /*extension_count= */ 1);
  }

  void TestShownTimeRecorded() {
    const std::string& shown_time = "NewTabPage.Footer.ShownTime";

    auto extension = LoadNtpExtension();
    histogram_tester_.ExpectTotalCount(shown_time, 0);

    base::TimeTicks start = base::TimeTicks::Now();
    NavigateCurrentTab(extension->url());
    int max_expected = (base::TimeTicks::Now() - start).InMilliseconds();

    histogram_tester_.ExpectTotalCount(shown_time, 1);
    int actual = histogram_tester_.GetAllSamples(shown_time)[0].min;
    EXPECT_GT(actual, 1);
    EXPECT_LE(actual, max_expected);
  }

  new_tab_footer::NewTabFooterWebView* footer() {
    return BrowserView::GetBrowserViewForBrowser(browser())
        ->GetActiveContentsContainerView()
        ->new_tab_footer_view();
  }

 protected:
  base::HistogramTester histogram_tester_;
  base::test::ScopedFeatureList feature_list_;
};

class FooterControllerExtensionTest : public FooterControllerExtensionTestBase {
 public:
  FooterControllerExtensionTest() {
    feature_list_.InitWithFeatureStates({{ntp_features::kNtpFooter, true}});
  }
  ~FooterControllerExtensionTest() override = default;
};

IN_PROC_BROWSER_TEST_F(FooterControllerExtensionTest, TabChanged) {
  ASSERT_FALSE(footer()->GetVisible());

  auto extension = LoadNtpExtension();
  ASSERT_FALSE(footer()->GetVisible());

  OpenNewTab(GURL(extension->url()));
  EXPECT_TRUE(footer()->GetVisible());

  NavigateCurrentTab(GURL(kNonNtpUrl));
  EXPECT_FALSE(footer()->GetVisible());

  NavigateCurrentTab(extension->url());
  EXPECT_TRUE(footer()->GetVisible());

  OpenNewTab(chrome::ChromeUINewTabPageURLAsGURL());
  EXPECT_FALSE(footer()->GetVisible());
}

IN_PROC_BROWSER_TEST_F(FooterControllerExtensionTest, UserPrefChanged) {
  TestUserPrefChanged();
}

IN_PROC_BROWSER_TEST_F(FooterControllerExtensionTest,
                       AttributionPolicyChanged) {
  TestAttributionPolicyChanged();
}

IN_PROC_BROWSER_TEST_F(FooterControllerExtensionTest, MetricsRecorded) {
  TestMetricsRecorded();
}

IN_PROC_BROWSER_TEST_F(FooterControllerExtensionTest, ShownTimeRecorded) {
  TestShownTimeRecorded();
}

// Restoring an active tab that shows the footer into a browser window that has
// not been shown yet must size the WebContents to the area above the footer
// (crbug.com/585689488).
class FooterControllerRestoreTest : public FooterControllerExtensionTest,
                                    public testing::WithParamInterface<bool> {};

INSTANTIATE_TEST_SUITE_P(, FooterControllerRestoreTest, testing::Bool());

IN_PROC_BROWSER_TEST_P(FooterControllerRestoreTest,
                       RestoreActiveTabToNewWindow) {
  auto extension = LoadNtpExtension();

  BrowserWindowInterface* restored_browser = CreateBrowserWindowForTesting(
      BrowserWindowCreateParams(*profile(), /*from_user_gesture=*/true));
  new_tab_footer::NewTabFooterController::From(restored_browser)
      ->SkipErrorPageCheckForTesting(true);

  sessions::SerializedNavigationEntry navigation_entry;
  navigation_entry.set_index(0);
  navigation_entry.set_virtual_url(extension->url());

  content::WebContents* web_contents = chrome::AddRestoredTab(
      restored_browser, {navigation_entry}, /*tab_index=*/0,
      /*selected_navigation=*/0, /*extension_app_id=*/std::string(),
      /*group=*/std::nullopt, /*select=*/true, /*pin=*/false,
      /*last_active_time_ticks=*/base::TimeTicks::Now(),
      /*last_active_time=*/base::Time::Now(),
      /*storage_namespace=*/nullptr,
      /*user_agent_override=*/sessions::SerializedUserAgentOverride(),
      /*extra_data=*/std::map<std::string, std::string>(),
      /*from_session_restore=*/GetParam(), /*is_active_browser=*/true);

  restored_browser->GetWindow()->Show();
  ContentsContainerView* container =
      BrowserView::GetBrowserViewForBrowser(restored_browser)
          ->GetActiveContentsContainerView();
  views::test::RunScheduledLayout(container);
  ASSERT_TRUE(container->new_tab_footer_view()->GetVisible());
  EXPECT_EQ(container->contents_view()->size(), web_contents->GetSize());
}

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
class FooterControllerEnterpriseTest
    : public FooterControllerExtensionTestBase,
      public testing::WithParamInterface<bool> {
 public:
  FooterControllerEnterpriseTest() {
    feature_list_.InitWithFeatureStates({{ntp_features::kNtpFooter, true}});
  }
  ~FooterControllerEnterpriseTest() override = default;

  bool managed() { return GetParam(); }
  PrefService* local_state() { return g_browser_process->local_state(); }
};

INSTANTIATE_TEST_SUITE_P(, FooterControllerEnterpriseTest, testing::Bool());

IN_PROC_BROWSER_TEST_P(FooterControllerEnterpriseTest, NoticePolicyEnabled) {
  policy::ScopedManagementServiceOverrideForTesting browser_management(
      policy::ManagementServiceFactory::GetForProfile(profile()),
      managed() ? policy::EnterpriseManagementAuthority::DOMAIN_LOCAL
                : policy::EnterpriseManagementAuthority::NONE);

  // Non-NTP
  ASSERT_FALSE(footer()->GetVisible());

  // Default NTP
  NavigateCurrentTab(chrome::ChromeUINewTabURLAsGURL());
  EXPECT_EQ(managed(), footer()->GetVisible());

  // 1P NTP
  NavigateCurrentTab(chrome::ChromeUINewTabPageURLAsGURL());
  EXPECT_EQ(managed(), footer()->GetVisible());

  // 3P NTP
  NavigateCurrentTab(GURL(chrome::kChromeUINewTabPageThirdPartyURL));
  EXPECT_EQ(managed(), footer()->GetVisible());

  // Extension NTP
  auto extension = LoadNtpExtension();
  NavigateCurrentTab(extension->url());
  EXPECT_TRUE(footer()->GetVisible());

  // Non-NTP
  NavigateCurrentTab(GURL(kNonNtpUrl));
  EXPECT_FALSE(footer()->GetVisible());
}

IN_PROC_BROWSER_TEST_P(FooterControllerEnterpriseTest, NoticePolicyDisabled) {
  policy::ScopedManagementServiceOverrideForTesting browser_management(
      policy::ManagementServiceFactory::GetForProfile(profile()),
      managed() ? policy::EnterpriseManagementAuthority::DOMAIN_LOCAL
                : policy::EnterpriseManagementAuthority::NONE);
  local_state()->SetBoolean(prefs::kNTPFooterManagementNoticeEnabled, false);

  NavigateCurrentTab(chrome::ChromeUINewTabPageURLAsGURL());
  EXPECT_FALSE(footer()->GetVisible());
}

IN_PROC_BROWSER_TEST_P(FooterControllerEnterpriseTest, NoticePolicyChanged) {
  policy::ScopedManagementServiceOverrideForTesting browser_management(
      policy::ManagementServiceFactory::GetForProfile(profile()),
      managed() ? policy::EnterpriseManagementAuthority::DOMAIN_LOCAL
                : policy::EnterpriseManagementAuthority::NONE);
  ASSERT_FALSE(footer()->GetVisible());

  NavigateCurrentTab(chrome::ChromeUINewTabURLAsGURL());
  EXPECT_EQ(managed(), footer()->GetVisible());

  local_state()->SetBoolean(prefs::kNTPFooterManagementNoticeEnabled, false);
  EXPECT_FALSE(footer()->GetVisible());

  local_state()->SetBoolean(prefs::kNTPFooterManagementNoticeEnabled, true);
  EXPECT_EQ(managed(), footer()->GetVisible());
}

IN_PROC_BROWSER_TEST_P(FooterControllerEnterpriseTest,
                       NoticeItemMetricsRecorded) {
  if (!managed()) {
    GTEST_SKIP() << "This test is relevant only for managed case. Unmanaged "
                    "case is covered by the extension test.";
  }

  policy::ScopedManagementServiceOverrideForTesting browser_management(
      policy::ManagementServiceFactory::GetForProfile(profile()),
      policy::EnterpriseManagementAuthority::DOMAIN_LOCAL);
  VerifyNoticeMetricsRecorded(0);

  NavigateCurrentTab(chrome::ChromeUINewTabURLAsGURL());
  ASSERT_EQ(managed(), footer()->GetVisible());
  VerifyNoticeMetricsRecorded(/*total_count= */ 1, /*management_count= */ 1);

  auto extension = LoadNtpExtension();
  NavigateCurrentTab(extension->url());
  VerifyNoticeMetricsRecorded(/*total_count= */ 3, /*management_count= */ 2,
                              /*extension_count= */ 1);

  local_state()->SetBoolean(prefs::kNTPFooterManagementNoticeEnabled, false);
  profile()->GetPrefs()->SetBoolean(
      prefs::kNTPFooterExtensionAttributionEnabled, false);
  NavigateCurrentTab(extension->url());
  VerifyNoticeMetricsRecorded(/*total_count= */ 3, /*management_count= */ 2,
                              /*extension_count= */ 1);
}

class FooterController1PFooterRedesignTest
    : public FooterControllerExtensionTestBase {
 public:
  FooterController1PFooterRedesignTest() {
    feature_list_.InitWithFeatures(
        {ntp_features::kNtpFooter, ntp_features::kNtp1PFooterRedesign}, {});
  }
  ~FooterController1PFooterRedesignTest() override = default;

  PrefService* local_state() { return g_browser_process->local_state(); }
};

IN_PROC_BROWSER_TEST_F(FooterController1PFooterRedesignTest,
                       SuppressesNativeFooterOn1PNtp) {
  policy::ScopedManagementServiceOverrideForTesting browser_management(
      policy::ManagementServiceFactory::GetForProfile(profile()),
      policy::EnterpriseManagementAuthority::DOMAIN_LOCAL);

  // Non-NTP
  ASSERT_FALSE(footer()->GetVisible());

  // Default NTP
  NavigateCurrentTab(chrome::ChromeUINewTabURLAsGURL());
  EXPECT_FALSE(footer()->GetVisible());

  // 1P NTP
  NavigateCurrentTab(chrome::ChromeUINewTabPageURLAsGURL());
  EXPECT_FALSE(footer()->GetVisible());

  // Toggling the management notice policy does not show the native footer on
  // 1P NTP.
  local_state()->SetBoolean(prefs::kNTPFooterManagementNoticeEnabled, false);
  EXPECT_FALSE(footer()->GetVisible());

  local_state()->SetBoolean(prefs::kNTPFooterManagementNoticeEnabled, true);
  EXPECT_FALSE(footer()->GetVisible());

  // 3P NTP
  NavigateCurrentTab(GURL(chrome::kChromeUINewTabPageThirdPartyURL));
  EXPECT_TRUE(footer()->GetVisible());

  // Extension NTP
  auto extension = LoadNtpExtension();
  NavigateCurrentTab(extension->url());
  EXPECT_TRUE(footer()->GetVisible());

  // Non-NTP
  NavigateCurrentTab(GURL(kNonNtpUrl));
  EXPECT_FALSE(footer()->GetVisible());
}

IN_PROC_BROWSER_TEST_F(FooterController1PFooterRedesignTest,
                       RecordsOnLoadMetricsOn1PNtp) {
  policy::ScopedManagementServiceOverrideForTesting browser_management(
      policy::ManagementServiceFactory::GetForProfile(profile()),
      policy::EnterpriseManagementAuthority::DOMAIN_LOCAL);
  constexpr char kVisibleOnLoad[] = "NewTabPage.Footer.VisibleOnLoad";

  histogram_tester_.ExpectTotalCount(kVisibleOnLoad, 0);
  VerifyNoticeMetricsRecorded(0);

  // Default NTP: native footer stays hidden, on-load metrics still record.
  NavigateCurrentTab(chrome::ChromeUINewTabURLAsGURL());
  EXPECT_FALSE(footer()->GetVisible());
  histogram_tester_.ExpectTotalCount(kVisibleOnLoad, 1);
  histogram_tester_.ExpectBucketCount(kVisibleOnLoad, true, 1);
  VerifyNoticeMetricsRecorded(/*total_count=*/1, /*management_count=*/1);

  // 1P NTP
  NavigateCurrentTab(chrome::ChromeUINewTabPageURLAsGURL());
  EXPECT_FALSE(footer()->GetVisible());
  histogram_tester_.ExpectTotalCount(kVisibleOnLoad, 2);
  histogram_tester_.ExpectBucketCount(kVisibleOnLoad, true, 2);
  VerifyNoticeMetricsRecorded(/*total_count=*/2, /*management_count=*/2);

  // 1P NTP with user-hidden footer: pref update alone does not log; navigation
  // records VisibleOnLoad=false without a notice item.
  profile()->GetPrefs()->SetBoolean(prefs::kNtpFooterVisible, false);
  histogram_tester_.ExpectTotalCount(kVisibleOnLoad, 2);
  NavigateCurrentTab(chrome::ChromeUINewTabPageURLAsGURL());
  EXPECT_FALSE(footer()->GetVisible());
  histogram_tester_.ExpectTotalCount(kVisibleOnLoad, 3);
  histogram_tester_.ExpectBucketCount(kVisibleOnLoad, true, 2);
  histogram_tester_.ExpectBucketCount(kVisibleOnLoad, false, 1);
  VerifyNoticeMetricsRecorded(/*total_count=*/2, /*management_count=*/2);
  profile()->GetPrefs()->SetBoolean(prefs::kNtpFooterVisible, true);

  // 3P NTP
  NavigateCurrentTab(GURL(chrome::kChromeUINewTabPageThirdPartyURL));
  histogram_tester_.ExpectTotalCount(kVisibleOnLoad, 4);
  histogram_tester_.ExpectBucketCount(kVisibleOnLoad, true, 3);
  VerifyNoticeMetricsRecorded(/*total_count=*/3, /*management_count=*/3);

  // Extension NTP
  auto extension = LoadNtpExtension();
  NavigateCurrentTab(extension->url());
  histogram_tester_.ExpectTotalCount(kVisibleOnLoad, 5);
  histogram_tester_.ExpectBucketCount(kVisibleOnLoad, true, 4);
  VerifyNoticeMetricsRecorded(/*total_count=*/5, /*management_count=*/4,
                              /*extension_count=*/1);
}
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)

class FooterControllerSplitViewTest : public FooterControllerExtensionTestBase {
 public:
  FooterControllerSplitViewTest() {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{ntp_features::kNtpFooter},
        /*disabled_features=*/{});
  }
  ~FooterControllerSplitViewTest() override = default;

  void SetUpOnMainThread() override {
    FooterControllerExtensionTestBase::SetUpOnMainThread();
    NavigateCurrentTab(GURL(kNonNtpUrl));
    OpenNewTab(GURL(kNonNtpUrl));
    tab_strip_model()->AddToNewSplit(
        {0}, split_tabs::SplitTabVisualData(),
        split_tabs::SplitTabCreatedSource::kToolbarButton);
  }

  TabStripModel* tab_strip_model() { return browser()->GetTabStripModel(); }
};

class FooterControllerSplitViewSingleTabTest
    : public FooterControllerSplitViewTest,
      public testing::WithParamInterface<size_t> {
  void SetUpOnMainThread() override {
    FooterControllerSplitViewTest::SetUpOnMainThread();
    tab_strip_model()->ActivateTabAt(1);
  }
};

IN_PROC_BROWSER_TEST_F(FooterControllerSplitViewSingleTabTest, TabChanged) {
  auto extension = LoadNtpExtension();

  ASSERT_FALSE(footer()->GetVisible());

  NavigateCurrentTab(GURL(extension->url()));
  EXPECT_TRUE(footer()->GetVisible());

  NavigateCurrentTab(GURL(kNonNtpUrl));
  EXPECT_FALSE(footer()->GetVisible());

  NavigateCurrentTab(chrome::ChromeUINewTabPageURLAsGURL());
  EXPECT_FALSE(footer()->GetVisible());

  OpenNewTab(GURL(extension->url()));
  EXPECT_TRUE(footer()->GetVisible());
}

IN_PROC_BROWSER_TEST_F(FooterControllerSplitViewSingleTabTest,
                       UserPrefChanged) {
  TestUserPrefChanged();
}

IN_PROC_BROWSER_TEST_F(FooterControllerSplitViewSingleTabTest,
                       AttributionPolicyChanged) {
  TestAttributionPolicyChanged();
}

IN_PROC_BROWSER_TEST_F(FooterControllerSplitViewSingleTabTest,
                       MetricsRecorded) {
  TestMetricsRecorded();
}

IN_PROC_BROWSER_TEST_F(FooterControllerSplitViewSingleTabTest,
                       ShownTimeRecorded) {
  TestShownTimeRecorded();
}

IN_PROC_BROWSER_TEST_F(FooterControllerSplitViewTest, SwapTabInSplit) {
  auto extension = LoadNtpExtension();

  // Create a non-split tab.
  OpenNewTab(GURL(extension->url()));
  ASSERT_TRUE(footer()->GetVisible());
  const int non_split_tab_index = tab_strip_model()->active_index();

  for (size_t index : {0, 1}) {
    tab_strip_model()->ActivateTabAt(index);

    ASSERT_FALSE(footer()->GetVisible());

    tab_strip_model()->UpdateTabInSplit(
        tab_strip_model()->GetActiveTab()->GetHandle(),
        tab_strip_model()->GetTabAtIndex(non_split_tab_index)->GetHandle(),
        split_tabs::SplitUpdateType::kSwap);
    EXPECT_TRUE(footer()->GetVisible());

    tab_strip_model()->UpdateTabInSplit(
        tab_strip_model()->GetActiveTab()->GetHandle(),
        tab_strip_model()->GetTabAtIndex(non_split_tab_index)->GetHandle(),
        split_tabs::SplitUpdateType::kSwap);
    EXPECT_FALSE(footer()->GetVisible());
  }
}

IN_PROC_BROWSER_TEST_F(FooterControllerSplitViewTest, ReverseSplit) {
  auto extension = LoadNtpExtension();

  tab_strip_model()->ActivateTabAt(0);
  ASSERT_FALSE(footer()->GetVisible());
  tab_strip_model()->ActivateTabAt(1);
  NavigateCurrentTab(GURL(extension->url()));
  ASSERT_TRUE(footer()->GetVisible());

  tab_strip_model()->ReverseTabsInSplit(
      tab_strip_model()->GetActiveTab()->GetSplit().value());
  tab_strip_model()->ActivateTabAt(0);
  EXPECT_TRUE(footer()->GetVisible());
  tab_strip_model()->ActivateTabAt(1);
  EXPECT_FALSE(footer()->GetVisible());
}

IN_PROC_BROWSER_TEST_F(FooterControllerSplitViewTest, CloseLeftTabInSplit) {
  auto extension = LoadNtpExtension();

  tab_strip_model()->ActivateTabAt(0);
  ASSERT_FALSE(footer()->GetVisible());
  tab_strip_model()->ActivateTabAt(1);
  NavigateCurrentTab(GURL(extension->url()));
  ASSERT_TRUE(footer()->GetVisible());

  tab_strip_model()->CloseWebContentsAt(
      0, TabCloseTypes::CLOSE_USER_GESTURE |
             TabCloseTypes::CLOSE_CREATE_HISTORICAL_TAB);
  EXPECT_TRUE(footer()->GetVisible());
}

IN_PROC_BROWSER_TEST_F(FooterControllerSplitViewTest, CloseRightTabInSplit) {
  auto extension = LoadNtpExtension();

  tab_strip_model()->ActivateTabAt(0);
  ASSERT_FALSE(footer()->GetVisible());
  tab_strip_model()->ActivateTabAt(1);
  NavigateCurrentTab(GURL(extension->url()));
  ASSERT_TRUE(footer()->GetVisible());

  tab_strip_model()->CloseWebContentsAt(
      1, TabCloseTypes::CLOSE_USER_GESTURE |
             TabCloseTypes::CLOSE_CREATE_HISTORICAL_TAB);
  EXPECT_FALSE(footer()->GetVisible());
}

IN_PROC_BROWSER_TEST_F(FooterControllerSplitViewTest, OpenUrlFromTabInSplit) {
  auto extension = LoadNtpExtension();

  tab_strip_model()->ActivateTabAt(0);
  NavigateCurrentTab(GURL(extension->url()));
  content::WebContents* ntp_tab_contents =
      tab_strip_model()->GetWebContentsAt(0);

  tab_strip_model()->ActivateTabAt(1);
  content::WebContents* active_tab_contents =
      tab_strip_model()->GetActiveWebContents();
  ASSERT_NE(ntp_tab_contents, active_tab_contents);

  auto* ntp_container = BrowserView::GetBrowserViewForBrowser(browser())
                            ->GetContentsContainerViewFor(ntp_tab_contents);
  ASSERT_TRUE(ntp_container);
  auto* ntp_footer = ntp_container->new_tab_footer_view();
  ASSERT_TRUE(ntp_footer);

  const GURL kTargetUrl("https://www.google.com/");
  content::OpenURLParams params =
      content::OpenURLParams::CreateBrowserInitiated(
          kTargetUrl, ui::mojom::WindowOpenDisposition::kCurrentTab,
          ui::PAGE_TRANSITION_LINK);
  content::TestNavigationObserver nav_observer(ntp_tab_contents);
  ntp_footer->OpenURLFromTab(ntp_footer->GetWebContents(), params, {});
  nav_observer.Wait();

  EXPECT_EQ(kTargetUrl, ntp_tab_contents->GetLastCommittedURL());
  EXPECT_EQ(GURL(kNonNtpUrl), active_tab_contents->GetLastCommittedURL());
}
