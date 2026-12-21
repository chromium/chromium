// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/safe_browsing/safe_browsing_service.h"
#include "chrome/browser/safe_browsing/suspicious_site_warnings/suspicious_site_controller_desktop.h"
#include "chrome/browser/safe_browsing/test_safe_browsing_service.h"
#include "chrome/browser/ssl/chrome_security_state_util.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/hats/hats_service_factory.h"
#include "chrome/browser/ui/hats/mock_hats_service.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/location_bar/location_icon_test_accessor.h"
#include "chrome/browser/ui/views/page_info/page_info_bubble_view_base.h"
#include "chrome/browser/ui/views/page_info/page_info_view_factory.h"
#include "chrome/browser/ui/views/page_info/suspicious_site_bubble_view.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/prefs/pref_service.h"
#include "components/safe_browsing/core/browser/db/fake_database_manager.h"
#include "components/safe_browsing/core/browser/db/sb_protocol_manager_util.h"
#include "components/safe_browsing/core/browser/suspicious_site_warning_allowlist.h"
#include "components/safe_browsing/core/common/features.h"
#include "components/safe_browsing/core/common/safe_browsing_prefs.h"
#include "components/security_state/core/security_state.h"
#include "content/public/browser/back_forward_cache.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/controllable_http_response.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/views/accessibility/ax_update_notifier.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/test/ax_event_counter.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"

namespace safe_browsing {

class SuspiciousSiteDesktopBrowserTest : public InProcessBrowserTest {
 public:
  SuspiciousSiteDesktopBrowserTest() {
    feature_list_.InitWithFeatures(
        {kSuspiciousSiteWarnings, kSuspiciousSiteWarningSurvey}, {});
  }

  void CreatedBrowserMainParts(
      content::BrowserMainParts* browser_main_parts) override {
    InProcessBrowserTest::CreatedBrowserMainParts(browser_main_parts);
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
        browser()->GetProfile()->GetPrefs(),
        safe_browsing::SafeBrowsingState::ENHANCED_PROTECTION);
    InProcessBrowserTest::SetUpOnMainThread();
  }

  void TearDown() override {
    SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
        base::NullCallback());
    SuspiciousSiteControllerDesktop::SetBubbleDestroyedCallbackForTesting(
        base::NullCallback());
    InProcessBrowserTest::TearDown();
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
    return browser()->GetTabStripModel()->GetActiveWebContents();
  }

  views::BubbleDialogDelegateView* GetPageInfoBubbleForTesting() {
    return PageInfoBubbleViewBase::GetPageInfoBubbleForTesting(
        GetActiveWebContents());
  }

  void RunCheckWarningWithProtectionLevelTest(
      safe_browsing::SafeBrowsingState state,
      bool expect_warning) {
    safe_browsing::SetSafeBrowsingState(browser()->GetProfile()->GetPrefs(),
                                        state);

    GURL malicious_url = embedded_test_server()->GetURL("/title1.html");
    SetURLThreatType(malicious_url,
                     SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

    base::test::TestFuture<void> shown_future;
    SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
        shown_future.GetCallback());

    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), malicious_url));

    if (expect_warning) {
      EXPECT_TRUE(shown_future.Wait());
      EXPECT_TRUE(
          safe_browsing::SuspiciousSiteControllerDesktop::FromWebContents(
              GetActiveWebContents()));

      views::BubbleDialogDelegateView* bubble = GetPageInfoBubbleForTesting();
      ASSERT_TRUE(bubble);
      ASSERT_TRUE(bubble->GetWidget());
      EXPECT_TRUE(bubble->GetWidget()->IsVisible());

      EXPECT_TRUE(GetActiveWebContents()->ShouldIgnoreInputEventsForTesting());
      EXPECT_TRUE(browser()->GetTabStripModel()->IsTabBlocked(0));

      auto security_state = chrome_security_state::GetVisibleSecurityState(
          GetActiveWebContents());
      ASSERT_TRUE(security_state);
      EXPECT_EQ(
          security_state->malicious_content_status,
          security_state::MALICIOUS_CONTENT_STATUS_WARNABLE_SUSPICIOUS_SITE);
    } else {
      EXPECT_FALSE(shown_future.IsReady());
      EXPECT_FALSE(
          safe_browsing::SuspiciousSiteControllerDesktop::FromWebContents(
              GetActiveWebContents()));
      EXPECT_FALSE(GetPageInfoBubbleForTesting());

      auto security_state = chrome_security_state::GetVisibleSecurityState(
          GetActiveWebContents());
      ASSERT_TRUE(security_state);
      EXPECT_NE(
          security_state->malicious_content_status,
          security_state::MALICIOUS_CONTENT_STATUS_WARNABLE_SUSPICIOUS_SITE);
    }
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  TestSafeBrowsingServiceFactory factory_;
};

IN_PROC_BROWSER_TEST_F(SuspiciousSiteDesktopBrowserTest,
                       ShowsWarningOnNavigation) {
  RunCheckWarningWithProtectionLevelTest(
      safe_browsing::SafeBrowsingState::ENHANCED_PROTECTION,
      /*expect_warning=*/true);
}

IN_PROC_BROWSER_TEST_F(SuspiciousSiteDesktopBrowserTest, MarkAsSafeAllowsHost) {
  GURL malicious_url = embedded_test_server()->GetURL("/title1.html");
  SetURLThreatType(malicious_url,
                   SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  base::test::TestFuture<void> shown_future;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      shown_future.GetCallback());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), malicious_url));
  EXPECT_TRUE(shown_future.Wait());

  auto* bubble_view =
      static_cast<SuspiciousSiteBubbleView*>(GetPageInfoBubbleForTesting());
  ASSERT_TRUE(bubble_view);
  ASSERT_TRUE(bubble_view->GetWidget());
  EXPECT_TRUE(bubble_view->GetWidget()->IsVisible());
  EXPECT_TRUE(GetActiveWebContents()->ShouldIgnoreInputEventsForTesting());
  EXPECT_TRUE(browser()->GetTabStripModel()->IsTabBlocked(0));

  views::test::ButtonTestApi(bubble_view->mark_as_safe_button_for_testing())
      .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                  gfx::Point(), base::TimeTicks(),
                                  ui::EF_LEFT_MOUSE_BUTTON,
                                  ui::EF_LEFT_MOUSE_BUTTON));

  HostContentSettingsMap* hcsm =
      HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile());
  EXPECT_TRUE(SuspiciousSiteWarningAllowlist(hcsm).IsSiteAllowedForHost(
      std::string(malicious_url.host())));

  EXPECT_FALSE(safe_browsing::SuspiciousSiteControllerDesktop::FromWebContents(
      GetActiveWebContents()));
  EXPECT_FALSE(GetActiveWebContents()->ShouldIgnoreInputEventsForTesting());
  EXPECT_FALSE(browser()->GetTabStripModel()->IsTabBlocked(0));

  auto security_state =
      chrome_security_state::GetVisibleSecurityState(GetActiveWebContents());
  ASSERT_TRUE(security_state);
  EXPECT_NE(security_state->malicious_content_status,
            security_state::MALICIOUS_CONTENT_STATUS_WARNABLE_SUSPICIOUS_SITE);
}

IN_PROC_BROWSER_TEST_F(SuspiciousSiteDesktopBrowserTest,
                       BackToSafetyNavigatesAway) {
  GURL safe_url = embedded_test_server()->GetURL("/title2.html");
  GURL malicious_url = embedded_test_server()->GetURL("/title1.html");
  SetURLThreatType(malicious_url,
                   SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), safe_url));

  base::test::TestFuture<void> shown_future;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      shown_future.GetCallback());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), malicious_url));
  EXPECT_TRUE(shown_future.Wait());

  auto* bubble_view =
      static_cast<SuspiciousSiteBubbleView*>(GetPageInfoBubbleForTesting());
  ASSERT_TRUE(bubble_view);
  ASSERT_TRUE(bubble_view->GetWidget());
  EXPECT_TRUE(bubble_view->GetWidget()->IsVisible());
  EXPECT_TRUE(GetActiveWebContents()->ShouldIgnoreInputEventsForTesting());
  EXPECT_TRUE(browser()->GetTabStripModel()->IsTabBlocked(0));

  views::test::ButtonTestApi(bubble_view->back_to_safety_button_for_testing())
      .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                  gfx::Point(), base::TimeTicks(),
                                  ui::EF_LEFT_MOUSE_BUTTON,
                                  ui::EF_LEFT_MOUSE_BUTTON));

  EXPECT_FALSE(safe_browsing::SuspiciousSiteControllerDesktop::FromWebContents(
      GetActiveWebContents()));
  EXPECT_FALSE(GetActiveWebContents()->ShouldIgnoreInputEventsForTesting());
  EXPECT_FALSE(browser()->GetTabStripModel()->IsTabBlocked(0));
}

IN_PROC_BROWSER_TEST_F(SuspiciousSiteDesktopBrowserTest,
                       DoesNotShowWarningInStandardProtection) {
  RunCheckWarningWithProtectionLevelTest(
      safe_browsing::SafeBrowsingState::STANDARD_PROTECTION,
      /*expect_warning=*/false);
}

IN_PROC_BROWSER_TEST_F(SuspiciousSiteDesktopBrowserTest,
                       DoesNotShowWarningInNoProtection) {
  RunCheckWarningWithProtectionLevelTest(
      safe_browsing::SafeBrowsingState::NO_SAFE_BROWSING,
      /*expect_warning=*/false);
}

IN_PROC_BROWSER_TEST_F(SuspiciousSiteDesktopBrowserTest,
                       ShowsWarningWhenAsyncCheckCompletesAfterNavigation) {
  GURL malicious_url = embedded_test_server()->GetURL("/title1.html");
  SetURLThreatType(malicious_url,
                   SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  base::test::TestFuture<void> shown_future;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      shown_future.GetCallback());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), malicious_url));
  EXPECT_TRUE(shown_future.Wait());

  auto* controller =
      safe_browsing::SuspiciousSiteControllerDesktop::FromWebContents(
          GetActiveWebContents());
  ASSERT_TRUE(controller);

  // Trigger OnAsyncSafeBrowsingCheckCompleted callback.
  controller->OnAsyncSafeBrowsingCheckCompleted();

  views::BubbleDialogDelegateView* bubble = GetPageInfoBubbleForTesting();
  ASSERT_TRUE(bubble);
  ASSERT_TRUE(bubble->GetWidget());
  EXPECT_TRUE(bubble->GetWidget()->IsVisible());
}

IN_PROC_BROWSER_TEST_F(SuspiciousSiteDesktopBrowserTest,
                       MarkAsSafeInPageInfoBubbleRemovesWarningChip) {
  GURL malicious_url = embedded_test_server()->GetURL("/title1.html");
  SetURLThreatType(malicious_url,
                   SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  base::test::TestFuture<void> shown_future;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      shown_future.GetCallback());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), malicious_url));
  EXPECT_TRUE(shown_future.Wait());

  // Dismiss the initial warning bubble.
  auto* bubble_view =
      static_cast<SuspiciousSiteBubbleView*>(GetPageInfoBubbleForTesting());
  ASSERT_TRUE(bubble_view);
  views::test::WidgetDestroyedWaiter waiter(bubble_view->GetWidget());
  bubble_view->GetWidget()->CloseWithReason(
      views::Widget::ClosedReason::kCloseButtonClicked);
  waiter.Wait();
  EXPECT_FALSE(GetPageInfoBubbleForTesting());

  // Suspicious security state and controller should still be active.
  EXPECT_TRUE(safe_browsing::SuspiciousSiteControllerDesktop::FromWebContents(
      GetActiveWebContents()));
  auto security_state =
      chrome_security_state::GetVisibleSecurityState(GetActiveWebContents());
  ASSERT_TRUE(security_state);
  EXPECT_EQ(security_state->malicious_content_status,
            security_state::MALICIOUS_CONTENT_STATUS_WARNABLE_SUSPICIOUS_SITE);

  // Open Page Info bubble via location icon.
  LocationIconTestAccessor(browser()).ShowBubble();
  views::BubbleDialogDelegateView* page_info = GetPageInfoBubbleForTesting();
  ASSERT_TRUE(page_info);

  views::View* mark_as_safe_btn =
      page_info->GetWidget()->GetRootView()->GetViewByID(
          PageInfoViewFactory::
              VIEW_ID_PAGE_INFO_SUSPICIOUS_SITE_MARK_AS_SAFE_BUTTON);
  ASSERT_TRUE(mark_as_safe_btn);

  views::test::ButtonTestApi(
      static_cast<views::MdTextButton*>(mark_as_safe_btn))
      .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                  gfx::Point(), base::TimeTicks(),
                                  ui::EF_LEFT_MOUSE_BUTTON,
                                  ui::EF_LEFT_MOUSE_BUTTON));

  // Site should be allowed in settings.
  HostContentSettingsMap* hcsm =
      HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile());
  EXPECT_TRUE(SuspiciousSiteWarningAllowlist(hcsm).IsSiteAllowedForHost(
      std::string(malicious_url.host())));

  // Controller should be destroyed.
  EXPECT_FALSE(safe_browsing::SuspiciousSiteControllerDesktop::FromWebContents(
      GetActiveWebContents()));

  // Security state should immediately revert to normal without needing a page
  // refresh.
  security_state =
      chrome_security_state::GetVisibleSecurityState(GetActiveWebContents());
  ASSERT_TRUE(security_state);
  EXPECT_NE(security_state->malicious_content_status,
            security_state::MALICIOUS_CONTENT_STATUS_WARNABLE_SUSPICIOUS_SITE);
}

IN_PROC_BROWSER_TEST_F(SuspiciousSiteDesktopBrowserTest,
                       WarningReappearsAfterTabSwitch) {
  GURL malicious_url = embedded_test_server()->GetURL("/title1.html");
  SetURLThreatType(malicious_url,
                   SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  base::test::TestFuture<void> shown_future;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      shown_future.GetCallback());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), malicious_url));
  EXPECT_TRUE(shown_future.Wait());

  views::BubbleDialogDelegateView* bubble = GetPageInfoBubbleForTesting();
  ASSERT_TRUE(bubble);
  EXPECT_TRUE(bubble->GetWidget()->IsVisible());
  EXPECT_TRUE(GetActiveWebContents()->ShouldIgnoreInputEventsForTesting());
  EXPECT_TRUE(browser()->GetTabStripModel()->IsTabBlocked(0));

  // Open a new tab in the foreground.
  base::test::TestFuture<void> second_shown_future;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      second_shown_future.GetCallback());

  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL("about:blank"),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));

  // Switch back to the malicious site tab (index 0).
  browser()->GetTabStripModel()->ActivateTabAt(0);

  // Warning bubble should reappear and web contents should be blocked again.
  EXPECT_TRUE(second_shown_future.Wait());
  bubble = GetPageInfoBubbleForTesting();
  ASSERT_TRUE(bubble);
  EXPECT_TRUE(bubble->GetWidget()->IsVisible());
  EXPECT_TRUE(GetActiveWebContents()->ShouldIgnoreInputEventsForTesting());
  EXPECT_TRUE(browser()->GetTabStripModel()->IsTabBlocked(0));
}

IN_PROC_BROWSER_TEST_F(SuspiciousSiteDesktopBrowserTest,
                       WarningReappearsAfterLearnMoreClicked) {
  GURL malicious_url = embedded_test_server()->GetURL("/title1.html");
  SetURLThreatType(malicious_url,
                   SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  base::test::TestFuture<void> shown_future;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      shown_future.GetCallback());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), malicious_url));
  EXPECT_TRUE(shown_future.Wait());

  auto* bubble_view =
      static_cast<SuspiciousSiteBubbleView*>(GetPageInfoBubbleForTesting());
  ASSERT_TRUE(bubble_view);
  EXPECT_TRUE(bubble_view->GetWidget()->IsVisible());

  // Click the Learn More link in the bubble.
  base::test::TestFuture<void> second_shown_future;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      second_shown_future.GetCallback());

  ui_test_utils::TabAddedWaiter tab_waiter(browser());
  auto* controller =
      safe_browsing::SuspiciousSiteControllerDesktop::FromWebContents(
          GetActiveWebContents());
  ASSERT_TRUE(controller);
  controller->OnLearnMoreClicked();
  tab_waiter.Wait();

  EXPECT_EQ(browser()->GetTabStripModel()->count(), 2);
  EXPECT_EQ(browser()->GetTabStripModel()->active_index(), 1);

  // Switch back to the malicious tab (index 0).
  browser()->GetTabStripModel()->ActivateTabAt(0);

  // Warning bubble should reappear.
  EXPECT_TRUE(second_shown_future.Wait());
  bubble_view =
      static_cast<SuspiciousSiteBubbleView*>(GetPageInfoBubbleForTesting());
  ASSERT_TRUE(bubble_view);
  EXPECT_TRUE(bubble_view->GetWidget()->IsVisible());
  EXPECT_TRUE(GetActiveWebContents()->ShouldIgnoreInputEventsForTesting());
  EXPECT_TRUE(browser()->GetTabStripModel()->IsTabBlocked(0));
}

IN_PROC_BROWSER_TEST_F(SuspiciousSiteDesktopBrowserTest,
                       WarningDoesNotReappearAfterExplicitDismissal) {
  GURL malicious_url = embedded_test_server()->GetURL("/title1.html");
  SetURLThreatType(malicious_url,
                   SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  base::test::TestFuture<void> shown_future;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      shown_future.GetCallback());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), malicious_url));
  EXPECT_TRUE(shown_future.Wait());

  auto* bubble_view =
      static_cast<SuspiciousSiteBubbleView*>(GetPageInfoBubbleForTesting());
  ASSERT_TRUE(bubble_view);

  // Explicitly close the bubble using close button.
  views::test::WidgetDestroyedWaiter waiter(bubble_view->GetWidget());
  bubble_view->GetWidget()->CloseWithReason(
      views::Widget::ClosedReason::kCloseButtonClicked);
  waiter.Wait();
  EXPECT_FALSE(GetPageInfoBubbleForTesting());

  // Input events should no longer be ignored and tab is not blocked.
  EXPECT_FALSE(GetActiveWebContents()->ShouldIgnoreInputEventsForTesting());
  EXPECT_FALSE(browser()->GetTabStripModel()->IsTabBlocked(0));

  // Open a new tab in foreground and switch back.
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL("about:blank"),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));

  base::test::TestFuture<void> unexpected_shown_future;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      unexpected_shown_future.GetCallback());

  browser()->GetTabStripModel()->ActivateTabAt(0);

  // Bubble should NOT reappear.
  EXPECT_FALSE(unexpected_shown_future.IsReady());
  EXPECT_FALSE(GetPageInfoBubbleForTesting());
  EXPECT_FALSE(GetActiveWebContents()->ShouldIgnoreInputEventsForTesting());
  EXPECT_FALSE(browser()->GetTabStripModel()->IsTabBlocked(0));

  // Suspicious chip should still be present.
  auto security_state =
      chrome_security_state::GetVisibleSecurityState(GetActiveWebContents());
  ASSERT_TRUE(security_state);
  EXPECT_EQ(security_state->malicious_content_status,
            security_state::MALICIOUS_CONTENT_STATUS_WARNABLE_SUSPICIOUS_SITE);
}

IN_PROC_BROWSER_TEST_F(SuspiciousSiteDesktopBrowserTest,
                       UnspecifiedCloseDoesNotTriggerDismissalOrSurvey) {
  base::HistogramTester histogram_tester;
  auto* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          browser()->GetProfile(), base::BindRepeating(&BuildMockHatsService)));
  EXPECT_CALL(*mock_hats_service, LaunchSurveyForWebContents).Times(0);

  GURL malicious_url = embedded_test_server()->GetURL("/title1.html");
  SetURLThreatType(malicious_url,
                   SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  base::test::TestFuture<void> shown_future;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      shown_future.GetCallback());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), malicious_url));
  EXPECT_TRUE(shown_future.Wait());

  auto* bubble_view =
      static_cast<SuspiciousSiteBubbleView*>(GetPageInfoBubbleForTesting());
  ASSERT_TRUE(bubble_view);

  // Close the bubble widget with kUnspecified (simulating tab/window close
  // teardown).
  views::test::WidgetDestroyedWaiter waiter(bubble_view->GetWidget());
  bubble_view->GetWidget()->CloseWithReason(
      views::Widget::ClosedReason::kUnspecified);
  waiter.Wait();
  EXPECT_FALSE(GetPageInfoBubbleForTesting());

  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteWarningUserInteraction::kDismissed, 0);
}

IN_PROC_BROWSER_TEST_F(SuspiciousSiteDesktopBrowserTest,
                       WarningStaysOpenOnSecurityStateChange) {
  base::HistogramTester histogram_tester;
  GURL suspicious_url = embedded_test_server()->GetURL("/title1.html");
  SetURLThreatType(suspicious_url,
                   SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  base::test::TestFuture<void> shown_future;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      shown_future.GetCallback());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), suspicious_url));
  EXPECT_TRUE(shown_future.Wait());

  views::BubbleDialogDelegateView* bubble = GetPageInfoBubbleForTesting();
  ASSERT_TRUE(bubble);
  ASSERT_TRUE(bubble->GetWidget());
  EXPECT_TRUE(bubble->GetWidget()->IsVisible());
  EXPECT_TRUE(GetActiveWebContents()->ShouldIgnoreInputEventsForTesting());
  EXPECT_TRUE(browser()->GetTabStripModel()->IsTabBlocked(0));

  class VisibleSecurityStateObserver : public content::WebContentsObserver {
   public:
    explicit VisibleSecurityStateObserver(content::WebContents* web_contents)
        : content::WebContentsObserver(web_contents) {}

    void DidChangeVisibleSecurityState() override {
      if (!future_.IsReady()) {
        future_.SetValue();
      }
    }

    bool Wait() { return future_.Wait(); }

   private:
    base::test::TestFuture<void> future_;
  };

  // Trigger a same-document navigation and security state change from the page.
  VisibleSecurityStateObserver security_state_observer(GetActiveWebContents());
  ASSERT_TRUE(
      content::ExecJs(GetActiveWebContents(), "location.hash = '#section';"));
  ASSERT_TRUE(security_state_observer.Wait());
  GetActiveWebContents()->DidChangeVisibleSecurityState();

  // The warning bubble must remain open and the tab must stay blocked.
  bubble = GetPageInfoBubbleForTesting();
  ASSERT_TRUE(bubble);
  ASSERT_TRUE(bubble->GetWidget());
  EXPECT_FALSE(bubble->GetWidget()->IsClosed());
  EXPECT_TRUE(bubble->GetWidget()->IsVisible());
  EXPECT_TRUE(GetActiveWebContents()->ShouldIgnoreInputEventsForTesting());
  EXPECT_TRUE(browser()->GetTabStripModel()->IsTabBlocked(0));
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteWarningUserInteraction::kDismissed, 0);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteWarningUserInteraction::kDestroyed, 0);

  // Switching to a new tab and back should still re-show the warning bubble.
  base::test::TestFuture<void> second_shown_future;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      second_shown_future.GetCallback());

  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL("about:blank"),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  browser()->GetTabStripModel()->ActivateTabAt(0);

  EXPECT_TRUE(second_shown_future.Wait());
  bubble = GetPageInfoBubbleForTesting();
  ASSERT_TRUE(bubble);
  ASSERT_TRUE(bubble->GetWidget());
  EXPECT_TRUE(bubble->GetWidget()->IsVisible());
  EXPECT_TRUE(GetActiveWebContents()->ShouldIgnoreInputEventsForTesting());
  EXPECT_TRUE(browser()->GetTabStripModel()->IsTabBlocked(0));

  // Navigating to a different page should close the bubble and unblock the tab.
  GURL safe_url = embedded_test_server()->GetURL("/title2.html");
  views::test::WidgetDestroyedWaiter waiter(bubble->GetWidget());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), safe_url));
  waiter.Wait();
  EXPECT_FALSE(GetPageInfoBubbleForTesting());
  EXPECT_FALSE(GetActiveWebContents()->ShouldIgnoreInputEventsForTesting());
  EXPECT_FALSE(browser()->GetTabStripModel()->IsTabBlocked(0));
}

// Regression test for crbug.com/585350626.
IN_PROC_BROWSER_TEST_F(SuspiciousSiteDesktopBrowserTest,
                       MarkAsSafeOnAccessibilityAlertEvent) {
  base::HistogramTester histogram_tester;
  GURL malicious_url = embedded_test_server()->GetURL("/title1.html");
  SetURLThreatType(malicious_url,
                   SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  views::test::AXEventCounter ax_counter(views::AXUpdateNotifier::Get());
  base::test::TestFuture<void> alert_handled_future;
  // Simulate an accessibility client synchronously invoking the "Mark as safe"
  // button upon receiving ax::mojom::Event::kAlert during Widget::Show()
  // inside SuspiciousSiteControllerDesktop::ShowBubble(). Trigger the click
  // from AnyWidgetObserver::set_shown_callback (which runs inside
  // Widget::Show() right after NotifyViewEvent(kAlert) unwinds) because
  // AXUpdateNotifier disallows re-entrant notifications.
  views::AnyWidgetObserver widget_observer(views::test::AnyWidgetTestPasskey{});
  widget_observer.set_shown_callback(
      base::BindLambdaForTesting([&](views::Widget* widget) {
        auto* bubble_view = static_cast<SuspiciousSiteBubbleView*>(
            GetPageInfoBubbleForTesting());
        if (!bubble_view || bubble_view->GetWidget() != widget ||
            alert_handled_future.IsReady()) {
          return;
        }
        EXPECT_GE(ax_counter.GetCount(ax::mojom::Event::kAlert), 1);
        views::test::ButtonTestApi(
            bubble_view->mark_as_safe_button_for_testing())
            .NotifyClick(ui::MouseEvent(
                ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
                base::TimeTicks(), ui::EF_LEFT_MOUSE_BUTTON,
                ui::EF_LEFT_MOUSE_BUTTON));
        alert_handled_future.SetValue();
      }));

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), malicious_url));
  ASSERT_TRUE(alert_handled_future.Wait());

  HostContentSettingsMap* hcsm =
      HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile());
  EXPECT_TRUE(SuspiciousSiteWarningAllowlist(hcsm).IsSiteAllowedForHost(
      std::string(malicious_url.host())));

  EXPECT_FALSE(safe_browsing::SuspiciousSiteControllerDesktop::FromWebContents(
      GetActiveWebContents()));
  EXPECT_FALSE(GetActiveWebContents()->ShouldIgnoreInputEventsForTesting());
  EXPECT_FALSE(browser()->GetTabStripModel()->IsTabBlocked(0));

  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteWarningUserInteraction::kShown, 1);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteWarningUserInteraction::kMarkAsSafe, 1);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
      SuspiciousSiteWarningOutcome::kBypassed, 1);
}

// Regression test for crbug.com/553253227.
IN_PROC_BROWSER_TEST_F(SuspiciousSiteDesktopBrowserTest,
                       CrossHostRedirectSuppressesWarning) {
  base::HistogramTester histogram_tester;
  GURL clean_url = embedded_test_server()->GetURL("clean.test", "/title1.html");
  GURL redirect_url = embedded_test_server()->GetURL(
      "suspicious.test", "/server-redirect?" + clean_url.spec());
  SetURLThreatType(redirect_url,
                   SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  base::test::TestFuture<void> shown_future;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      shown_future.GetCallback());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), redirect_url));
  EXPECT_EQ(GetActiveWebContents()->GetLastCommittedURL(), clean_url);

  EXPECT_FALSE(shown_future.IsReady());
  EXPECT_FALSE(GetPageInfoBubbleForTesting());
  EXPECT_FALSE(
      SuspiciousSiteControllerDesktop::FromWebContents(GetActiveWebContents()));

  auto security_state =
      chrome_security_state::GetVisibleSecurityState(GetActiveWebContents());
  ASSERT_TRUE(security_state);
  EXPECT_NE(security_state->malicious_content_status,
            security_state::MALICIOUS_CONTENT_STATUS_WARNABLE_SUSPICIOUS_SITE);

  HostContentSettingsMap* hcsm =
      HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile());
  EXPECT_FALSE(SuspiciousSiteWarningAllowlist(hcsm).IsSiteAllowedForHost(
      std::string(clean_url.host())));

  histogram_tester.ExpectTotalCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction", 0);
  histogram_tester.ExpectTotalCount(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome", 0);
}

IN_PROC_BROWSER_TEST_F(SuspiciousSiteDesktopBrowserTest,
                       WarningPersistsAcrossSameOriginBlobNavigation) {
  base::HistogramTester histogram_tester;
  GURL suspicious_url = embedded_test_server()->GetURL("/title1.html");
  SetURLThreatType(suspicious_url,
                   SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  base::test::TestFuture<void> shown_future;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      shown_future.GetCallback());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), suspicious_url));
  ASSERT_TRUE(shown_future.Wait());

  views::BubbleDialogDelegateView* initial_bubble =
      GetPageInfoBubbleForTesting();
  ASSERT_TRUE(initial_bubble);
  ASSERT_TRUE(initial_bubble->GetWidget());
  EXPECT_TRUE(initial_bubble->GetWidget()->IsVisible());
  EXPECT_TRUE(GetActiveWebContents()->ShouldIgnoreInputEventsForTesting());
  EXPECT_TRUE(browser()->GetTabStripModel()->IsTabBlocked(0));

  // Page script navigates top frame to a same-origin blob: document.
  content::TestNavigationObserver nav_observer(GetActiveWebContents());
  content::ExecuteScriptAsync(GetActiveWebContents(), R"(
    const blob = new Blob(['<html><body>spoof</body></html>'],
                          {type: 'text/html'});
    location.replace(URL.createObjectURL(blob));
  )");
  nav_observer.Wait();

  EXPECT_TRUE(GetActiveWebContents()->GetLastCommittedURL().SchemeIsBlob());
  EXPECT_TRUE(
      SuspiciousSiteControllerDesktop::FromWebContents(GetActiveWebContents()));
  EXPECT_EQ(GetPageInfoBubbleForTesting(), initial_bubble);
  EXPECT_FALSE(initial_bubble->GetWidget()->IsClosed());
  EXPECT_TRUE(initial_bubble->GetWidget()->IsVisible());
  EXPECT_TRUE(GetActiveWebContents()->ShouldIgnoreInputEventsForTesting());
  EXPECT_TRUE(browser()->GetTabStripModel()->IsTabBlocked(0));

  auto security_state =
      chrome_security_state::GetVisibleSecurityState(GetActiveWebContents());
  ASSERT_TRUE(security_state);
  EXPECT_EQ(security_state->malicious_content_status,
            security_state::MALICIOUS_CONTENT_STATUS_WARNABLE_SUSPICIOUS_SITE);

  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteWarningUserInteraction::kManualNavigation, 0);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteWarningUserInteraction::kDestroyed, 0);
  histogram_tester.ExpectTotalCount(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome", 0);

  // Navigating away to a safe HTTP page should cleanly dismiss the warning.
  GURL safe_url = embedded_test_server()->GetURL("/title2.html");
  views::test::WidgetDestroyedWaiter waiter(initial_bubble->GetWidget());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), safe_url));
  waiter.Wait();

  EXPECT_FALSE(
      SuspiciousSiteControllerDesktop::FromWebContents(GetActiveWebContents()));
  EXPECT_FALSE(GetPageInfoBubbleForTesting());
  EXPECT_FALSE(GetActiveWebContents()->ShouldIgnoreInputEventsForTesting());
  EXPECT_FALSE(browser()->GetTabStripModel()->IsTabBlocked(0));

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
    SuspiciousSiteDesktopBrowserTest,
    WarningPersistsAcrossSandboxedIframeOpaqueBlobNavigation) {
  base::HistogramTester histogram_tester;
  GURL suspicious_url = embedded_test_server()->GetURL("/title1.html");
  SetURLThreatType(suspicious_url,
                   SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  base::test::TestFuture<void> shown_future;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      shown_future.GetCallback());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), suspicious_url));
  ASSERT_TRUE(shown_future.Wait());

  views::BubbleDialogDelegateView* initial_bubble =
      GetPageInfoBubbleForTesting();
  ASSERT_TRUE(initial_bubble);
  ASSERT_TRUE(initial_bubble->GetWidget());

  // Sandboxed iframe creates an opaque `blob:null/...` URL and navigates the
  // top frame to it.
  content::TestNavigationObserver nav_observer(GetActiveWebContents());
  content::ExecuteScriptAsync(GetActiveWebContents(), R"(
    const iframe = document.createElement('iframe');
    iframe.sandbox = 'allow-scripts allow-top-navigation';
    iframe.srcdoc = `<script>
      const blob = new Blob(['<html><body>opaque spoof</body></html>'],
                            {type: 'text/html'});
      window.top.location.replace(URL.createObjectURL(blob));
    <\/script>`;
    document.body.appendChild(iframe);
  )");
  nav_observer.Wait();

  EXPECT_TRUE(GetActiveWebContents()->GetLastCommittedURL().SchemeIsBlob());
  EXPECT_TRUE(GetActiveWebContents()
                  ->GetPrimaryMainFrame()
                  ->GetLastCommittedOrigin()
                  .opaque());
  EXPECT_EQ(GetActiveWebContents()
                ->GetPrimaryMainFrame()
                ->GetLastCommittedOrigin()
                .GetTupleOrPrecursorTupleIfOpaque()
                .host(),
            suspicious_url.host());

  EXPECT_TRUE(
      SuspiciousSiteControllerDesktop::FromWebContents(GetActiveWebContents()));
  EXPECT_EQ(GetPageInfoBubbleForTesting(), initial_bubble);
  EXPECT_FALSE(initial_bubble->GetWidget()->IsClosed());
  EXPECT_TRUE(initial_bubble->GetWidget()->IsVisible());
  EXPECT_TRUE(GetActiveWebContents()->ShouldIgnoreInputEventsForTesting());
  EXPECT_TRUE(browser()->GetTabStripModel()->IsTabBlocked(0));

  auto security_state =
      chrome_security_state::GetVisibleSecurityState(GetActiveWebContents());
  ASSERT_TRUE(security_state);
  EXPECT_EQ(security_state->malicious_content_status,
            security_state::MALICIOUS_CONTENT_STATUS_WARNABLE_SUSPICIOUS_SITE);

  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteWarningUserInteraction::kManualNavigation, 0);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteWarningUserInteraction::kDestroyed, 0);
  histogram_tester.ExpectTotalCount(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome", 0);
}

IN_PROC_BROWSER_TEST_F(
    SuspiciousSiteDesktopBrowserTest,
    WarningPersistsAcrossHistoryAssignBlobAndBackBFCacheRoundTrip) {
  if (!content::BackForwardCache::IsBackForwardCacheFeatureEnabled()) {
    GTEST_SKIP();
  }

  base::HistogramTester histogram_tester;
  GURL suspicious_url =
      embedded_test_server()->GetURL("suspicious.test", "/title1.html");
  SetURLThreatType(suspicious_url,
                   SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  base::test::TestFuture<void> shown_future;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      shown_future.GetCallback());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), suspicious_url));
  ASSERT_TRUE(shown_future.Wait());

  views::BubbleDialogDelegateView* initial_bubble =
      GetPageInfoBubbleForTesting();
  ASSERT_TRUE(initial_bubble);
  ASSERT_TRUE(initial_bubble->GetWidget());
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
  EXPECT_EQ(GetPageInfoBubbleForTesting(), initial_bubble);

  // Restoring the flagged page from BFCache via history.back() must keep the
  // controller, bubble, input block, and Suspicious indicator intact.
  content::TestNavigationObserver back_observer(GetActiveWebContents());
  content::ExecuteScriptAsync(GetActiveWebContents(), "history.back();");
  back_observer.Wait();

  EXPECT_EQ(GetActiveWebContents()->GetLastCommittedURL(), suspicious_url);
  EXPECT_EQ(GetActiveWebContents()->GetPrimaryMainFrame(), initial_rfh.get());
  EXPECT_TRUE(
      SuspiciousSiteControllerDesktop::FromWebContents(GetActiveWebContents()));
  EXPECT_EQ(GetPageInfoBubbleForTesting(), initial_bubble);
  EXPECT_FALSE(initial_bubble->GetWidget()->IsClosed());
  EXPECT_TRUE(initial_bubble->GetWidget()->IsVisible());
  EXPECT_TRUE(GetActiveWebContents()->ShouldIgnoreInputEventsForTesting());
  EXPECT_TRUE(browser()->GetTabStripModel()->IsTabBlocked(0));

  auto security_state =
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

IN_PROC_BROWSER_TEST_F(
    SuspiciousSiteDesktopBrowserTest,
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
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      shown_future.GetCallback());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), suspicious_url));
  ASSERT_TRUE(shown_future.Wait());

  views::BubbleDialogDelegateView* initial_bubble =
      GetPageInfoBubbleForTesting();
  ASSERT_TRUE(initial_bubble);
  ASSERT_TRUE(initial_bubble->GetWidget());
  auto* initial_controller =
      SuspiciousSiteControllerDesktop::FromWebContents(GetActiveWebContents());
  ASSERT_TRUE(initial_controller);

  // Start a stalled navigation to a second flagged URL and wait until its
  // Safe Browsing verdict has posted ShowForWebContents() pre-commit.
  content::ExecuteScriptAsync(
      GetActiveWebContents(),
      content::JsReplace("location.href = $1;", stalled_url));
  stalled_response.WaitForRequest();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    auto* current = SuspiciousSiteControllerDesktop::FromWebContents(
        GetActiveWebContents());
    return current && current->HasPendingResourceForTesting();
  }));
  ASSERT_EQ(
      SuspiciousSiteControllerDesktop::FromWebContents(GetActiveWebContents()),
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
  EXPECT_EQ(
      SuspiciousSiteControllerDesktop::FromWebContents(GetActiveWebContents()),
      initial_controller);
  EXPECT_EQ(GetPageInfoBubbleForTesting(), initial_bubble);
  EXPECT_FALSE(initial_bubble->GetWidget()->IsClosed());
  EXPECT_TRUE(initial_bubble->GetWidget()->IsVisible());
  EXPECT_TRUE(GetActiveWebContents()->ShouldIgnoreInputEventsForTesting());
  EXPECT_TRUE(browser()->GetTabStripModel()->IsTabBlocked(0));

  auto security_state =
      chrome_security_state::GetVisibleSecurityState(GetActiveWebContents());
  ASSERT_TRUE(security_state);
  EXPECT_EQ(security_state->malicious_content_status,
            security_state::MALICIOUS_CONTENT_STATUS_WARNABLE_SUSPICIOUS_SITE);

  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteWarningUserInteraction::kManualNavigation, 0);
  histogram_tester.ExpectTotalCount(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome", 0);
}

IN_PROC_BROWSER_TEST_F(
    SuspiciousSiteDesktopBrowserTest,
    PageInfoShowsSuspiciousWarningOnAboutBlankWithFragmentAfterDismissal) {
  GURL suspicious_url =
      embedded_test_server()->GetURL("suspicious.test", "/title1.html");
  SetURLThreatType(suspicious_url,
                   SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  base::test::TestFuture<void> shown_future;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      shown_future.GetCallback());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), suspicious_url));
  ASSERT_TRUE(shown_future.Wait());

  views::BubbleDialogDelegateView* initial_bubble =
      GetPageInfoBubbleForTesting();
  ASSERT_TRUE(initial_bubble);
  ASSERT_TRUE(initial_bubble->GetWidget());

  // Navigate to about:blank#frag and dismiss the warning bubble.
  content::TestNavigationObserver nav_observer(GetActiveWebContents());
  content::ExecuteScriptAsync(GetActiveWebContents(),
                              "location.replace('about:blank#frag');");
  nav_observer.Wait();
  EXPECT_EQ(GetActiveWebContents()->GetLastCommittedURL(),
            GURL("about:blank#frag"));
  EXPECT_EQ(GetPageInfoBubbleForTesting(), initial_bubble);

  views::test::WidgetDestroyedWaiter waiter(initial_bubble->GetWidget());
  initial_bubble->GetWidget()->CloseWithReason(
      views::Widget::ClosedReason::kCloseButtonClicked);
  waiter.Wait();
  EXPECT_FALSE(GetPageInfoBubbleForTesting());

  EXPECT_TRUE(
      SuspiciousSiteControllerDesktop::FromWebContents(GetActiveWebContents()));
  auto security_state =
      chrome_security_state::GetVisibleSecurityState(GetActiveWebContents());
  ASSERT_TRUE(security_state);
  EXPECT_EQ(security_state->malicious_content_status,
            security_state::MALICIOUS_CONTENT_STATUS_WARNABLE_SUSPICIOUS_SITE);

  // Open Page Info on about:blank#frag: it must not trip the about:blank DCHECK
  // and must surface the Suspicious Site actions.
  LocationIconTestAccessor(browser()).ShowBubble();
  views::BubbleDialogDelegateView* page_info = GetPageInfoBubbleForTesting();
  ASSERT_TRUE(page_info);

  views::View* mark_as_safe_btn =
      page_info->GetWidget()->GetRootView()->GetViewByID(
          PageInfoViewFactory::
              VIEW_ID_PAGE_INFO_SUSPICIOUS_SITE_MARK_AS_SAFE_BUTTON);
  ASSERT_TRUE(mark_as_safe_btn);

  views::test::ButtonTestApi(
      static_cast<views::MdTextButton*>(mark_as_safe_btn))
      .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                  gfx::Point(), base::TimeTicks(),
                                  ui::EF_LEFT_MOUSE_BUTTON,
                                  ui::EF_LEFT_MOUSE_BUTTON));

  HostContentSettingsMap* hcsm =
      HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile());
  EXPECT_TRUE(SuspiciousSiteWarningAllowlist(hcsm).IsSiteAllowedForHost(
      std::string(suspicious_url.host())));
  EXPECT_FALSE(
      SuspiciousSiteControllerDesktop::FromWebContents(GetActiveWebContents()));

  security_state =
      chrome_security_state::GetVisibleSecurityState(GetActiveWebContents());
  ASSERT_TRUE(security_state);
  EXPECT_EQ(security_state->malicious_content_status,
            security_state::MALICIOUS_CONTENT_STATUS_NONE);
}

}  // namespace safe_browsing
