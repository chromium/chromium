// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/safe_browsing/suspicious_site_warnings/suspicious_site_controller_desktop.h"

#include <memory>
#include <string>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/safe_browsing/safe_browsing_service.h"
#include "chrome/browser/safe_browsing/suspicious_site_warnings/suspicious_site_ui.h"
#include "chrome/browser/safe_browsing/test_safe_browsing_service.h"
#include "chrome/browser/safe_browsing/url_checker_delegate_impl.h"
#include "chrome/browser/ssl/chrome_security_state_util.h"
#include "chrome/browser/ui/hats/hats_service_factory.h"
#include "chrome/browser/ui/hats/mock_hats_service.h"
#include "chrome/browser/ui/hats/survey_config.h"
#include "chrome/common/url_constants.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_browser_process.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/history/core/browser/history_database_params.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/test/history_service_test_util.h"
#include "components/history/core/test/test_history_database.h"
#include "components/keyed_service/core/service_access_type.h"
#include "components/safe_browsing/content/browser/interstitials/base_ui_manager.h"
#include "components/safe_browsing/content/browser/interstitials/ui_manager.h"
#include "components/safe_browsing/content/browser/url_checker/async_check_tracker.h"
#include "components/safe_browsing/content/browser/url_checker/url_checker_holder.h"
#include "components/safe_browsing/core/browser/suspicious_site_warning_allowlist.h"
#include "components/safe_browsing/core/browser/url_checker/safe_browsing_url_checker_impl.h"
#include "components/safe_browsing/core/common/features.h"
#include "components/safe_browsing/core/common/hashprefix_realtime/hash_realtime_utils.h"
#include "components/safe_browsing/core/common/safe_browsing_prefs.h"
#include "components/security_interstitials/content/security_interstitial_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "content/public/browser/frame_tree_node_id.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/prerender_test_util.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "net/base/net_errors.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/loader/referrer.mojom.h"

namespace safe_browsing {

namespace {

std::unique_ptr<KeyedService> BuildTestHistoryService(
    content::BrowserContext* context) {
  auto history_service = std::make_unique<history::HistoryService>();
  history_service->Init(
      history::TestHistoryDatabaseParamsForPath(context->GetPath()));
  return history_service;
}

}  // namespace

class SuspiciousSiteControllerDesktopTest
    : public ChromeRenderViewHostTestHarness {
 public:
  SuspiciousSiteControllerDesktopTest()
      : ChromeRenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();

    sb_service_ =
        base::MakeRefCounted<safe_browsing::TestSafeBrowsingService>();
    test_ui_manager_ =
        base::MakeRefCounted<safe_browsing::TestSafeBrowsingUIManager>();
    sb_service_->SetUIManager(test_ui_manager_.get());
    TestingBrowserProcess::GetGlobal()->SetSafeBrowsingService(
        sb_service_.get());
  }

  void TearDown() override {
    SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
        base::NullCallback());
    SuspiciousSiteControllerDesktop::SetBubbleDestroyedCallbackForTesting(
        base::NullCallback());
    DeleteContents();
    TestingBrowserProcess::GetGlobal()->SetSafeBrowsingService(nullptr);
    sb_service_.reset();
    test_ui_manager_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  SuspiciousSiteControllerDesktop* MakeController(
      int64_t navigation_id = 1,
      const GURL& flagged_url = GURL()) {
    security_interstitials::UnsafeResource resource;
    if (flagged_url.is_valid()) {
      resource.url = flagged_url;
    } else {
      resource.url = web_contents()->GetLastCommittedURL().is_valid()
                         ? web_contents()->GetLastCommittedURL()
                         : GURL("https://suspicious.example.com");
    }
    resource.threat_type =
        SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE;
    resource.threat_source = safe_browsing::ThreatSource::URL_REAL_TIME_CHECK;
    resource.is_async_check = true;
    resource.navigation_id = navigation_id;
    resource.rfh_locator =
        security_interstitials::UnsafeResourceLocator::CreateForFrameTreeNodeId(
            web_contents()
                ->GetPrimaryMainFrame()
                ->GetFrameTreeNodeId()
                .value());
    SuspiciousSiteControllerDesktop::ShowForWebContents(web_contents(),
                                                        resource);
    return SuspiciousSiteControllerDesktop::FromWebContents(web_contents());
  }

  bool HasShown(SuspiciousSiteControllerDesktop* controller) {
    return controller->has_shown_;
  }

  bool IsSuspended(SuspiciousSiteControllerDesktop* controller) {
    return controller->is_suspended_;
  }

  bool IsDismissed(SuspiciousSiteControllerDesktop* controller) {
    return controller->is_dismissed_;
  }

  bool IsObservingAsyncCheckTracker(
      const SuspiciousSiteControllerDesktop* controller) const {
    return controller->async_check_observation_.IsObserving();
  }

  void TransferUrlChecker(AsyncCheckTracker* tracker, int64_t navigation_id) {
    auto checker = std::make_unique<UrlCheckerHolder>(
        /*delegate_getter=*/base::NullCallback(), content::FrameTreeNodeId(),
        navigation_id,
        base::BindRepeating([](content::WebContents* wc) { return wc; },
                            base::Unretained(web_contents())),
        /*complete_callback=*/base::NullCallback(),
        /*url_real_time_lookup_enabled=*/false,
        /*can_check_db=*/true,
        /*can_check_high_confidence_allowlist=*/true,
        /*url_lookup_service_metric_suffix=*/"",
        /*url_lookup_service=*/nullptr,
        /*hash_realtime_service=*/nullptr,
        /*hash_realtime_selection=*/
        hash_realtime_utils::HashRealTimeSelection::kNone,
        /*is_async_check=*/true,
        /*tab_id=*/SessionID::InvalidValue(),
        /*referring_app_info=*/std::nullopt,
        /*v5_get_hash_protocol_manager=*/nullptr,
        /*prioritize_navigation_callbacks=*/false,
        /*profile_mode_suffix=*/"Regular");
    tracker->TransferUrlChecker(std::move(checker));
  }

  void CompleteAsyncCheck(AsyncCheckTracker* tracker, int64_t navigation_id) {
    tracker->PendingCheckerCompleted(
        navigation_id,
        UrlCheckerHolder::OnCompleteCheckResult(
            /*proceed=*/true, /*showed_interstitial=*/false,
            /*has_post_commit_interstitial_skipped=*/false,
            SafeBrowsingUrlCheckerImpl::PerformedCheck::kUrlRealTimeCheck,
            /*all_checks_completed=*/true));
  }

  TestSafeBrowsingUIManager* test_ui_manager() {
    return test_ui_manager_.get();
  }

 private:
  scoped_refptr<TestSafeBrowsingService> sb_service_;
  scoped_refptr<safe_browsing::TestSafeBrowsingUIManager> test_ui_manager_;
};

TEST_F(SuspiciousSiteControllerDesktopTest, OnBackToSafetyClicked) {
  base::HistogramTester histogram_tester;
  SuspiciousSiteControllerDesktop* controller = MakeController();

  controller->OnBackToSafetyClicked();

  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
      SuspiciousSiteControllerDesktop::WarningOutcome::kAdhered,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerDesktop::UserInteraction::kBackToSafetyButton,
      /*expected_bucket_count=*/1);

  EXPECT_FALSE(
      SuspiciousSiteControllerDesktop::FromWebContents(web_contents()));
}

TEST_F(SuspiciousSiteControllerDesktopTest, OnMarkAsSafeClicked) {
  NavigateAndCommit(GURL("https://suspicious.example.com"));

  base::HistogramTester histogram_tester;
  SuspiciousSiteControllerDesktop* controller = MakeController();

  controller->OnMarkAsSafeClicked();

  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
      SuspiciousSiteControllerDesktop::WarningOutcome::kBypassed,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerDesktop::UserInteraction::kMarkAsSafe,
      /*expected_bucket_count=*/1);

  HostContentSettingsMap* hcsm =
      HostContentSettingsMapFactory::GetForProfile(profile());
  EXPECT_TRUE(SuspiciousSiteWarningAllowlist(hcsm).IsSiteAllowedForHost(
      "suspicious.example.com"));

  EXPECT_FALSE(
      SuspiciousSiteControllerDesktop::FromWebContents(web_contents()));
}

TEST_F(SuspiciousSiteControllerDesktopTest, OnLearnMoreClicked) {
  base::HistogramTester histogram_tester;
  SuspiciousSiteControllerDesktop* controller = MakeController();

  controller->OnLearnMoreClicked();
  // Subsequent clicks should not log duplicate interaction metrics.
  controller->OnLearnMoreClicked();

  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerDesktop::UserInteraction::kLearnMore,
      /*expected_bucket_count=*/1);
}

TEST_F(SuspiciousSiteControllerDesktopTest, OnBubbleDestroyed) {
  base::HistogramTester histogram_tester;
  SuspiciousSiteControllerDesktop* controller = MakeController();
  controller->ShowBubble();

  controller->OnBubbleDestroyed();

  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerDesktop::UserInteraction::kDestroyed,
      /*expected_count=*/1);

  // Destructor logs outcome.
  web_contents()->RemoveUserData(
      SuspiciousSiteControllerDesktop::UserDataKey());

  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
      SuspiciousSiteControllerDesktop::WarningOutcome::kUnknown,
      /*expected_bucket_count=*/1);
}

TEST_F(SuspiciousSiteControllerDesktopTest, SuppressIfAllowlisted) {
  HostContentSettingsMap* hcsm =
      HostContentSettingsMapFactory::GetForProfile(profile());
  SuspiciousSiteWarningAllowlist(hcsm).AllowSiteForHost(
      "suspicious.example.com");

  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://suspicious.example.com"), web_contents());
  navigation->Start();

  SuspiciousSiteControllerDesktop* controller =
      MakeController(navigation->GetNavigationHandle()->GetNavigationId());
  ASSERT_NE(controller, nullptr);

  navigation->Commit();

  // Controller should be dismissed immediately because host is allowlisted.
  EXPECT_FALSE(
      SuspiciousSiteControllerDesktop::FromWebContents(web_contents()));
}

TEST_F(SuspiciousSiteControllerDesktopTest, ShowsWarningAfterCommit) {
  bool shown = false;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      base::BindOnce([](bool* shown) { *shown = true; }, &shown));

  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://suspicious.example.com"), web_contents());
  navigation->Start();

  SuspiciousSiteControllerDesktop* controller =
      MakeController(navigation->GetNavigationHandle()->GetNavigationId());
  ASSERT_NE(controller, nullptr);

  navigation->Commit();

  EXPECT_TRUE(shown);
  EXPECT_TRUE(HasShown(controller));
}

TEST_F(SuspiciousSiteControllerDesktopTest, DeferIfNavigationNotCommitted) {
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://suspicious.example.com"), web_contents());
  navigation->Start();

  bool shown = false;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      base::BindOnce([](bool* shown) { *shown = true; }, &shown));

  SuspiciousSiteControllerDesktop* controller =
      MakeController(navigation->GetNavigationHandle()->GetNavigationId());
  ASSERT_NE(controller, nullptr);

  // Should not show before commit.
  EXPECT_FALSE(shown);

  navigation->Commit();

  // Should show once committed.
  EXPECT_TRUE(shown);
  EXPECT_TRUE(HasShown(controller));
}

TEST_F(SuspiciousSiteControllerDesktopTest, DiscardOnErrorPage) {
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://suspicious.example.com"), web_contents());
  navigation->Start();

  SuspiciousSiteControllerDesktop* controller =
      MakeController(navigation->GetNavigationHandle()->GetNavigationId());
  ASSERT_NE(controller, nullptr);

  navigation->Fail(net::ERR_CONNECTION_FAILED);
  navigation->CommitErrorPage();
  EXPECT_FALSE(
      SuspiciousSiteControllerDesktop::FromWebContents(web_contents()));
}

TEST_F(SuspiciousSiteControllerDesktopTest, DiscardOnDifferentNavigation) {
  auto navigation1 = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://suspicious.example.com"), web_contents());
  navigation1->Start();

  SuspiciousSiteControllerDesktop* controller =
      MakeController(navigation1->GetNavigationHandle()->GetNavigationId());
  ASSERT_NE(controller, nullptr);

  auto navigation2 = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://other.example.com"), web_contents());
  navigation2->Commit();

  EXPECT_FALSE(
      SuspiciousSiteControllerDesktop::FromWebContents(web_contents()));
}

TEST_F(SuspiciousSiteControllerDesktopTest, OnVisibilityChanged) {
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://suspicious.example.com"), web_contents());
  navigation->Start();

  bool shown = false;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      base::BindOnce([](bool* shown) { *shown = true; }, &shown));

  SuspiciousSiteControllerDesktop* controller =
      MakeController(navigation->GetNavigationHandle()->GetNavigationId());
  ASSERT_NE(controller, nullptr);

  // Hide web contents before commit.
  web_contents()->WasHidden();
  navigation->Commit();

  // Should not show while hidden.
  EXPECT_FALSE(shown);

  // Show web contents.
  web_contents()->WasShown();
  EXPECT_TRUE(shown);
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       OnVisibilityChangedAfterBubbleShown) {
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://suspicious.example.com"), web_contents());
  navigation->Start();

  bool shown = false;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      base::BindOnce([](bool* shown) { *shown = true; }, &shown));

  SuspiciousSiteControllerDesktop* controller =
      MakeController(navigation->GetNavigationHandle()->GetNavigationId());
  ASSERT_NE(controller, nullptr);

  navigation->Commit();
  EXPECT_TRUE(shown);

  // Tab is switched away (hidden).
  web_contents()->WasHidden();
  EXPECT_TRUE(IsSuspended(controller));

  // Tab is switched back (visible). Bubble should show again.
  shown = false;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      base::BindOnce([](bool* shown) { *shown = true; }, &shown));
  web_contents()->WasShown();
  EXPECT_TRUE(shown);
}

TEST_F(SuspiciousSiteControllerDesktopTest, OnVisibilityChangedAfterDismissed) {
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://suspicious.example.com"), web_contents());
  navigation->Start();

  bool shown = false;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      base::BindOnce([](bool* shown) { *shown = true; }, &shown));

  SuspiciousSiteControllerDesktop* controller =
      MakeController(navigation->GetNavigationHandle()->GetNavigationId());
  ASSERT_NE(controller, nullptr);

  navigation->Commit();
  EXPECT_TRUE(shown);

  // User explicitly dismisses the bubble.
  controller->OnBubbleDismissed();
  EXPECT_TRUE(IsDismissed(controller));
  EXPECT_FALSE(IsSuspended(controller));

  // Tab is hidden.
  web_contents()->WasHidden();
  EXPECT_FALSE(IsSuspended(controller));

  // Tab is shown. Bubble should NOT show again.
  shown = false;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      base::BindOnce([](bool* shown) { *shown = true; }, &shown));
  web_contents()->WasShown();
  EXPECT_FALSE(shown);
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       SendsWarningShownCSBRROnShowBubble) {
  SetSafeBrowsingState(profile()->GetPrefs(),
                       SafeBrowsingState::ENHANCED_PROTECTION);
  NavigateAndCommit(GURL("https://suspicious.example.com/path"));

  SuspiciousSiteControllerDesktop* controller = MakeController();
  ASSERT_NE(controller, nullptr);
  controller->ShowBubble();

  std::list<std::string>* details = test_ui_manager()->GetThreatDetails();
  ASSERT_EQ(details->size(), 1u);

  ClientSafeBrowsingReportRequest report;
  ASSERT_TRUE(report.ParseFromString(details->front()));
  EXPECT_EQ(report.type(), ClientSafeBrowsingReportRequest::WARNING_SHOWN);
  EXPECT_EQ(report.url(), "https://suspicious.example.com/path");
  EXPECT_EQ(report.page_url(), "https://suspicious.example.com/path");
  EXPECT_EQ(report.url_request_destination(),
            ClientSafeBrowsingReportRequest::DOCUMENT);
  EXPECT_EQ(report.client_properties().url_api_type(),
            ClientSafeBrowsingReportRequest::REAL_TIME);
  EXPECT_TRUE(report.client_properties().is_async_check());
  EXPECT_EQ(report.warning_shown_info().warning_type(),
            ClientSafeBrowsingReportRequest::WarningShownInfo::
                SUSPICIOUS_SITE_WARNING);

  // Subsequent ShowBubble() calls for the same warning should not send
  // duplicate CSBRR reports.
  controller->ShowBubble();
  EXPECT_EQ(details->size(), 1u);
}

TEST_F(SuspiciousSiteControllerDesktopTest, HatsSurveyTriggeredOnBackToSafety) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kSuspiciousSiteWarningSurvey);

  auto* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  NavigateAndCommit(GURL("https://suspicious.example.com/path"));
  SuspiciousSiteControllerDesktop* controller = MakeController();
  controller->ShowBubble();

  EXPECT_CALL(
      *mock_hats_service,
      LaunchSurveyForWebContents(
          kHatsSurveyTriggerSuspiciousSiteWarning, web_contents(),
          testing::UnorderedElementsAre(
              testing::Pair("Did proceed", false),
              testing::Pair("Learn more clicked", false),
              testing::Pair("Repeat visit", false)),
          testing::UnorderedElementsAre(
              testing::Pair("Site origin", "https://suspicious.example.com"),
              testing::Pair("User choice", "back_to_safety"),
              testing::Pair("Time prompt visible", "0.00"),
              testing::Pair("Referrer origin", "")),
          testing::_, testing::_,
          testing::Optional(std::string("BjcqKTVFY0ugnJ3q1cK0VD1dNzUU")),
          testing::_))
      .Times(1);

  controller->OnBackToSafetyClicked();
}

TEST_F(SuspiciousSiteControllerDesktopTest, HatsSurveyTriggeredOnMarkAsSafe) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kSuspiciousSiteWarningSurvey);

  auto* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  NavigateAndCommit(GURL("https://suspicious.example.com/path"));
  SuspiciousSiteControllerDesktop* controller = MakeController();
  controller->ShowBubble();

  EXPECT_CALL(
      *mock_hats_service,
      LaunchSurveyForWebContents(
          kHatsSurveyTriggerSuspiciousSiteWarning, web_contents(),
          testing::Contains(testing::Pair("Did proceed", true)),
          testing::AllOf(
              testing::Contains(testing::Pair(
                  "Site origin", "https://suspicious.example.com")),
              testing::Contains(testing::Pair("User choice", "mark_as_safe"))),
          testing::_, testing::_,
          testing::Optional(std::string("qKoRRzn180ugnJ3q1cK0WX7PXscX")),
          testing::_))
      .Times(1);

  controller->OnMarkAsSafeClicked();
}

TEST_F(SuspiciousSiteControllerDesktopTest, HatsSurveyTriggeredOnDismiss) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kSuspiciousSiteWarningSurvey);
  base::HistogramTester histogram_tester;

  auto* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  NavigateAndCommit(GURL("https://suspicious.example.com/path"));
  SuspiciousSiteControllerDesktop* controller = MakeController();
  controller->ShowBubble();

  EXPECT_CALL(
      *mock_hats_service,
      LaunchSurveyForWebContents(
          kHatsSurveyTriggerSuspiciousSiteWarning, web_contents(),
          testing::Contains(testing::Pair("Did proceed", true)),
          testing::AllOf(
              testing::Contains(testing::Pair(
                  "Site origin", "https://suspicious.example.com")),
              testing::Contains(testing::Pair("User choice", "dismiss"))),
          testing::_, testing::_,
          testing::Optional(std::string("qKoRRzn180ugnJ3q1cK0WX7PXscX")),
          testing::_))
      .Times(1);

  controller->OnBubbleDismissed();

  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerDesktop::UserInteraction::kDismissed, 1);

  web_contents()->RemoveUserData(
      SuspiciousSiteControllerDesktop::UserDataKey());
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
      SuspiciousSiteControllerDesktop::WarningOutcome::kBypassed, 1);
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       HatsSurveyTriggeredOnManualNavigation) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kSuspiciousSiteWarningSurvey);
  base::HistogramTester histogram_tester;

  auto* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  auto navigation1 = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://suspicious.example.com/path"), web_contents());
  navigation1->SetReferrer(
      blink::mojom::Referrer::New(GURL("https://referrer.example.com/page"),
                                  network::mojom::ReferrerPolicy::kDefault));
  navigation1->Start();

  SuspiciousSiteControllerDesktop* controller =
      MakeController(navigation1->GetNavigationHandle()->GetNavigationId());
  ASSERT_NE(controller, nullptr);
  navigation1->Commit();
  EXPECT_TRUE(HasShown(controller));

  EXPECT_CALL(
      *mock_hats_service,
      LaunchSurveyForWebContents(
          kHatsSurveyTriggerSuspiciousSiteWarning, web_contents(),
          testing::Contains(testing::Pair("Did proceed", false)),
          testing::AllOf(
              testing::Contains(testing::Pair(
                  "Site origin", "https://suspicious.example.com")),
              testing::Contains(testing::Pair("Referrer origin",
                                              "https://referrer.example.com")),
              testing::Contains(
                  testing::Pair("User choice", "manual_navigation"))),
          testing::_, testing::_,
          testing::Optional(std::string("BjcqKTVFY0ugnJ3q1cK0VD1dNzUU")),
          testing::_))
      .Times(1);

  auto navigation2 = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://other.example.com/"), web_contents());
  navigation2->Commit();

  EXPECT_FALSE(
      SuspiciousSiteControllerDesktop::FromWebContents(web_contents()));
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerDesktop::UserInteraction::kManualNavigation, 1);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
      SuspiciousSiteControllerDesktop::WarningOutcome::kAdhered, 1);
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       DidFinishNavigation_ErrorPageAfterBubbleShownTriggersSurvey) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kSuspiciousSiteWarningSurvey);
  base::HistogramTester histogram_tester;

  auto* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  auto navigation1 = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://suspicious.example.com/path"), web_contents());
  navigation1->Start();

  SuspiciousSiteControllerDesktop* controller =
      MakeController(navigation1->GetNavigationHandle()->GetNavigationId());
  ASSERT_NE(controller, nullptr);
  navigation1->Commit();
  EXPECT_TRUE(HasShown(controller));

  EXPECT_CALL(
      *mock_hats_service,
      LaunchSurveyForWebContents(
          kHatsSurveyTriggerSuspiciousSiteWarning, web_contents(),
          testing::Contains(testing::Pair("Did proceed", false)),
          testing::Contains(testing::Pair("User choice", "manual_navigation")),
          testing::_, testing::_,
          testing::Optional(std::string("BjcqKTVFY0ugnJ3q1cK0VD1dNzUU")),
          testing::_))
      .Times(1);

  auto navigation2 = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://other.example.com/"), web_contents());
  navigation2->Fail(net::ERR_CONNECTION_FAILED);
  navigation2->CommitErrorPage();

  EXPECT_FALSE(
      SuspiciousSiteControllerDesktop::FromWebContents(web_contents()));
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerDesktop::UserInteraction::kManualNavigation, 1);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
      SuspiciousSiteControllerDesktop::WarningOutcome::kAdhered, 1);
}

TEST_F(
    SuspiciousSiteControllerDesktopTest,
    OnVisibilityChanged_TabSwitched_SuspendsWithoutSurveyAndAccumulatesTime) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kSuspiciousSiteWarningSurvey);

  auto* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://suspicious.example.com"), web_contents());
  navigation->Start();

  SuspiciousSiteControllerDesktop* controller =
      MakeController(navigation->GetNavigationHandle()->GetNavigationId());
  ASSERT_NE(controller, nullptr);
  navigation->Commit();
  EXPECT_TRUE(HasShown(controller));

  task_environment()->FastForwardBy(base::Seconds(2));

  // Tab switch (hidden) should not trigger the survey.
  EXPECT_CALL(*mock_hats_service,
              LaunchSurveyForWebContents(testing::_, testing::_, testing::_,
                                         testing::_, testing::_, testing::_,
                                         testing::_, testing::_))
      .Times(0);
  web_contents()->WasHidden();
  testing::Mock::VerifyAndClearExpectations(mock_hats_service);

  // Time spent while hidden should not be counted.
  task_environment()->FastForwardBy(base::Seconds(10));

  // Tab becomes visible again for 1.5 seconds before dismissal.
  web_contents()->WasShown();
  task_environment()->FastForwardBy(base::Milliseconds(1500));

  EXPECT_CALL(
      *mock_hats_service,
      LaunchSurveyForWebContents(
          kHatsSurveyTriggerSuspiciousSiteWarning, web_contents(), testing::_,
          testing::Contains(testing::Pair("Time prompt visible", "3.50")),
          testing::_, testing::_, testing::_, testing::_))
      .Times(1);
  controller->OnBubbleDismissed();
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       FetchRepeatVisitCount_PopulatesRepeatVisitInSurvey) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kSuspiciousSiteWarningSurvey);

  HistoryServiceFactory::GetInstance()->SetTestingFactory(
      profile(), base::BindRepeating(&BuildTestHistoryService));

  history::HistoryService* history_service =
      HistoryServiceFactory::GetForProfile(profile(),
                                           ServiceAccessType::EXPLICIT_ACCESS);
  ASSERT_TRUE(history_service);

  GURL url("https://suspicious.example.com");
  NavigateAndCommit(url);
  history_service->AddPage(url, base::Time::Now(), history::SOURCE_BROWSED);
  history_service->AddPage(url, base::Time::Now(), history::SOURCE_BROWSED);

  auto* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  SuspiciousSiteControllerDesktop* controller = MakeController();
  controller->ShowBubble();

  history::BlockUntilHistoryProcessesPendingRequests(history_service);

  EXPECT_CALL(*mock_hats_service,
              LaunchSurveyForWebContents(
                  kHatsSurveyTriggerSuspiciousSiteWarning, web_contents(),
                  testing::Contains(testing::Pair("Repeat visit", true)),
                  testing::_, testing::_, testing::_, testing::_, testing::_))
      .Times(1);

  controller->OnBubbleDismissed();
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       OnLearnMoreClicked_PopulatesLearnMoreClickedInSurvey) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kSuspiciousSiteWarningSurvey);

  auto* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  NavigateAndCommit(GURL("https://suspicious.example.com"));
  SuspiciousSiteControllerDesktop* controller = MakeController();
  controller->ShowBubble();
  controller->OnLearnMoreClicked();

  EXPECT_CALL(*mock_hats_service,
              LaunchSurveyForWebContents(
                  kHatsSurveyTriggerSuspiciousSiteWarning, web_contents(),
                  testing::Contains(testing::Pair("Learn more clicked", true)),
                  testing::_, testing::_, testing::_, testing::_, testing::_))
      .Times(1);

  controller->OnBubbleDismissed();
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       HatsSurveyNotTriggeredAgainAfterDismissal) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kSuspiciousSiteWarningSurvey);

  auto* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  NavigateAndCommit(GURL("https://suspicious.example.com/path"));
  SuspiciousSiteControllerDesktop* controller = MakeController();
  controller->ShowBubble();

  EXPECT_CALL(
      *mock_hats_service,
      LaunchSurveyForWebContents(
          kHatsSurveyTriggerSuspiciousSiteWarning, web_contents(),
          testing::Contains(testing::Pair("Did proceed", true)),
          testing::Contains(testing::Pair("User choice", "dismiss")),
          testing::_, testing::_,
          testing::Optional(std::string("qKoRRzn180ugnJ3q1cK0WX7PXscX")),
          testing::_))
      .Times(1);

  controller->OnBubbleDismissed();
  testing::Mock::VerifyAndClearExpectations(mock_hats_service);

  // Resolving the warning later via Page Info should not trigger a second
  // survey.
  EXPECT_CALL(*mock_hats_service, LaunchSurveyForWebContents).Times(0);
  controller->OnMarkAsSafeClicked();
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       SuppressesWarningOnCrossHostRedirect) {
  SetSafeBrowsingState(profile()->GetPrefs(),
                       SafeBrowsingState::ENHANCED_PROTECTION);
  base::HistogramTester histogram_tester;

  bool shown = false;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      base::BindOnce([](bool* shown) { *shown = true; }, &shown));

  const GURL flagged_url("https://suspicious.example.com/lure");
  const GURL clean_url("https://clean.example.com/landing");
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      flagged_url, web_contents());
  navigation->Start();

  SuspiciousSiteControllerDesktop* controller = MakeController(
      navigation->GetNavigationHandle()->GetNavigationId(), flagged_url);
  ASSERT_NE(controller, nullptr);

  navigation->Redirect(clean_url);
  navigation->Commit();

  EXPECT_FALSE(shown);
  EXPECT_FALSE(
      SuspiciousSiteControllerDesktop::FromWebContents(web_contents()));
  EXPECT_TRUE(test_ui_manager()->GetThreatDetails()->empty());

  SBThreatType threat_type = SBThreatType::SB_THREAT_TYPE_SAFE;
  EXPECT_FALSE(test_ui_manager()->IsUrlAllowlistedOrPendingForWebContents(
      clean_url, web_contents()->GetController().GetLastCommittedEntry(),
      web_contents(), /*allowlist_only=*/false, &threat_type));

  histogram_tester.ExpectTotalCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction", 0);
  histogram_tester.ExpectTotalCount(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome", 0);
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       ShowsWarningOnSameHostSchemeRedirect) {
  bool shown = false;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      base::BindOnce([](bool* shown) { *shown = true; }, &shown));

  const GURL flagged_url("http://suspicious.example.com/lure");
  const GURL upgraded_url("https://suspicious.example.com/landing");
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      flagged_url, web_contents());
  navigation->Start();

  SuspiciousSiteControllerDesktop* controller = MakeController(
      navigation->GetNavigationHandle()->GetNavigationId(), flagged_url);
  ASSERT_NE(controller, nullptr);

  navigation->Redirect(upgraded_url);
  navigation->Commit();

  EXPECT_TRUE(shown);
  EXPECT_TRUE(HasShown(controller));

  SBThreatType threat_type = SBThreatType::SB_THREAT_TYPE_SAFE;
  EXPECT_TRUE(test_ui_manager()->IsUrlAllowlistedOrPendingForWebContents(
      upgraded_url, web_contents()->GetController().GetLastCommittedEntry(),
      web_contents(), /*allowlist_only=*/false, &threat_type));
  EXPECT_EQ(threat_type, SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       SuppressesWarningOnCrossHostRedirectPostCommitAsyncVerdict) {
  SetSafeBrowsingState(profile()->GetPrefs(),
                       SafeBrowsingState::ENHANCED_PROTECTION);
  AsyncCheckTracker::CreateForWebContents(web_contents(), test_ui_manager());
  base::HistogramTester histogram_tester;

  bool shown = false;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      base::BindOnce([](bool* shown) { *shown = true; }, &shown));

  const GURL flagged_url("https://suspicious.example.com/lure");
  const GURL clean_url("https://clean.example.com/landing");
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      flagged_url, web_contents());
  navigation->Start();
  const int64_t navigation_id =
      navigation->GetNavigationHandle()->GetNavigationId();
  navigation->Redirect(clean_url);
  navigation->Commit();

  SuspiciousSiteControllerDesktop* controller =
      MakeController(navigation_id, flagged_url);
  EXPECT_EQ(controller, nullptr);
  EXPECT_FALSE(shown);
  EXPECT_FALSE(
      SuspiciousSiteControllerDesktop::FromWebContents(web_contents()));
  EXPECT_TRUE(test_ui_manager()->GetThreatDetails()->empty());

  SBThreatType threat_type = SBThreatType::SB_THREAT_TYPE_SAFE;
  EXPECT_FALSE(test_ui_manager()->IsUrlAllowlistedOrPendingForWebContents(
      clean_url, web_contents()->GetController().GetLastCommittedEntry(),
      web_contents(), /*allowlist_only=*/false, &threat_type));

  histogram_tester.ExpectTotalCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction", 0);
  histogram_tester.ExpectTotalCount(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome", 0);
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       ShowsWarningOnCleanToFlaggedCrossHostRedirect) {
  bool shown = false;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      base::BindOnce([](bool* shown) { *shown = true; }, &shown));

  const GURL clean_url("https://clean.example.com/start");
  const GURL flagged_url("https://suspicious.example.com/landing");
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      clean_url, web_contents());
  navigation->Start();
  navigation->Redirect(flagged_url);

  SuspiciousSiteControllerDesktop* controller = MakeController(
      navigation->GetNavigationHandle()->GetNavigationId(), flagged_url);
  ASSERT_NE(controller, nullptr);

  navigation->Commit();

  EXPECT_TRUE(shown);
  EXPECT_TRUE(HasShown(controller));

  SBThreatType threat_type = SBThreatType::SB_THREAT_TYPE_SAFE;
  EXPECT_TRUE(test_ui_manager()->IsUrlAllowlistedOrPendingForWebContents(
      flagged_url, web_contents()->GetController().GetLastCommittedEntry(),
      web_contents(), /*allowlist_only=*/false, &threat_type));
  EXPECT_EQ(threat_type, SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       ShowForWebContents_OlderNavigationDoesNotReplaceNewerController) {
  AsyncCheckTracker::CreateForWebContents(web_contents(), test_ui_manager());

  const GURL first_url("https://suspicious.example.com/first");
  auto nav_1 = content::NavigationSimulator::CreateBrowserInitiated(
      first_url, web_contents());
  nav_1->Start();
  const int64_t nav_id_1 = nav_1->GetNavigationHandle()->GetNavigationId();
  nav_1->Commit();

  const GURL second_url("https://suspicious.example.com/second");
  auto nav_2 = content::NavigationSimulator::CreateRendererInitiated(
      second_url, main_rfh());
  nav_2->Start();
  const int64_t nav_id_2 = nav_2->GetNavigationHandle()->GetNavigationId();
  nav_2->Commit();

  int shown_count = 0;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      base::BindOnce([](int* count) { (*count)++; }, &shown_count));

  SuspiciousSiteControllerDesktop* controller =
      MakeController(nav_id_2, second_url);
  ASSERT_NE(controller, nullptr);
  EXPECT_EQ(shown_count, 1);
  EXPECT_TRUE(HasShown(controller));

  controller->OnBubbleDismissed();
  EXPECT_TRUE(IsDismissed(controller));

  // A late verdict for the older retained navigation must not replace the
  // dismissed controller for the newer navigation.
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      base::BindOnce([](int* count) { (*count)++; }, &shown_count));
  SuspiciousSiteControllerDesktop* after_stale_verdict =
      MakeController(nav_id_1, first_url);
  EXPECT_EQ(after_stale_verdict, controller);
  EXPECT_TRUE(IsDismissed(after_stale_verdict));
  EXPECT_EQ(shown_count, 1);
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       AsyncCheckCompletionAfterBubbleShownDoesNotReshowBubble) {
  AsyncCheckTracker::CreateForWebContents(web_contents(), test_ui_manager());
  AsyncCheckTracker* tracker =
      AsyncCheckTracker::FromWebContents(web_contents());

  const GURL first_url("https://suspicious.example.com/first");
  auto nav_1 = content::NavigationSimulator::CreateBrowserInitiated(
      first_url, web_contents());
  nav_1->Start();
  const int64_t nav_id_1 = nav_1->GetNavigationHandle()->GetNavigationId();
  nav_1->Commit();

  const GURL second_url("https://suspicious.example.com/second");
  auto nav_2 = content::NavigationSimulator::CreateRendererInitiated(
      second_url, main_rfh());
  nav_2->Start();
  const int64_t nav_id_2 = nav_2->GetNavigationHandle()->GetNavigationId();
  TransferUrlChecker(tracker, nav_id_2);
  nav_2->Commit();

  int shown_count = 0;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      base::BindOnce([](int* count) { (*count)++; }, &shown_count));

  // Reverse ordering: retained `nav_1` finishes suspicious first and displays
  // the warning bubble while `nav_2`'s check is still in flight.
  SuspiciousSiteControllerDesktop* controller =
      MakeController(nav_id_1, first_url);
  ASSERT_NE(controller, nullptr);
  EXPECT_EQ(shown_count, 1);
  EXPECT_TRUE(HasShown(controller));
  EXPECT_FALSE(IsSuspended(controller));
  EXPECT_FALSE(IsObservingAsyncCheckTracker(controller));

  // Subsequent completion for `nav_2` must not spawn a duplicate bubble.
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      base::BindOnce([](int* count) { (*count)++; }, &shown_count));
  CompleteAsyncCheck(tracker, nav_id_2);
  EXPECT_EQ(shown_count, 1);

  // Dismissing the bubble and receiving a subsequent tracker completion must
  // not re-open it.
  controller->OnBubbleDismissed();
  TransferUrlChecker(tracker, nav_id_2);
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      base::BindOnce([](int* count) { (*count)++; }, &shown_count));
  CompleteAsyncCheck(tracker, nav_id_2);
  EXPECT_EQ(shown_count, 1);
}

TEST_F(
    SuspiciousSiteControllerDesktopTest,
    ShowForWebContents_NewerCommittedNavigationDoesNotReplaceActiveOrDismissedController) {
  AsyncCheckTracker::CreateForWebContents(web_contents(), test_ui_manager());

  const GURL first_url("https://suspicious.example.com/first");
  auto nav_1 = content::NavigationSimulator::CreateBrowserInitiated(
      first_url, web_contents());
  nav_1->Start();
  const int64_t nav_id_1 = nav_1->GetNavigationHandle()->GetNavigationId();
  nav_1->Commit();

  const GURL second_url("https://suspicious.example.com/second");
  auto nav_2 = content::NavigationSimulator::CreateRendererInitiated(
      second_url, main_rfh());
  nav_2->Start();
  const int64_t nav_id_2 = nav_2->GetNavigationHandle()->GetNavigationId();
  nav_2->Commit();

  int shown_count = 0;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      base::BindOnce([](int* count) { (*count)++; }, &shown_count));

  // Reverse ordering: retained `nav_1` finishes suspicious first and displays
  // the warning bubble on the already-committed `nav_2` page.
  SuspiciousSiteControllerDesktop* controller =
      MakeController(nav_id_1, first_url);
  ASSERT_NE(controller, nullptr);
  EXPECT_EQ(shown_count, 1);
  EXPECT_TRUE(HasShown(controller));

  // A subsequent suspicious verdict for the already-committed `nav_2` must not
  // tear down the active controller or spawn a duplicate bubble.
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      base::BindOnce([](int* count) { (*count)++; }, &shown_count));
  SuspiciousSiteControllerDesktop* after_active_verdict =
      MakeController(nav_id_2, second_url);
  EXPECT_EQ(after_active_verdict, controller);
  EXPECT_EQ(shown_count, 1);

  // Dismissing the bubble and receiving `nav_2`'s verdict must not replace the
  // dismissed controller or re-open the bubble.
  controller->OnBubbleDismissed();
  EXPECT_TRUE(IsDismissed(controller));
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      base::BindOnce([](int* count) { (*count)++; }, &shown_count));
  SuspiciousSiteControllerDesktop* after_dismissed_verdict =
      MakeController(nav_id_2, second_url);
  EXPECT_EQ(after_dismissed_verdict, controller);
  EXPECT_TRUE(IsDismissed(after_dismissed_verdict));
  EXPECT_EQ(shown_count, 1);

  // An uncommitted newer navigation (`nav_3`) is staged on the existing
  // controller and promoted so its warning displays once `nav_3` commits.
  const GURL third_url("https://suspicious.example.com/third");
  auto nav_3 = content::NavigationSimulator::CreateRendererInitiated(
      third_url, main_rfh());
  nav_3->Start();
  const int64_t nav_id_3 = nav_3->GetNavigationHandle()->GetNavigationId();

  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      base::BindOnce([](int* count) { (*count)++; }, &shown_count));
  SuspiciousSiteControllerDesktop* pending_controller =
      MakeController(nav_id_3, third_url);
  ASSERT_EQ(pending_controller, controller);
  EXPECT_TRUE(controller->HasPendingResourceForTesting());
  EXPECT_EQ(shown_count, 1);

  nav_3->Commit();
  EXPECT_EQ(shown_count, 2);
  SuspiciousSiteControllerDesktop* promoted_controller =
      SuspiciousSiteControllerDesktop::FromWebContents(web_contents());
  ASSERT_NE(promoted_controller, nullptr);
  EXPECT_TRUE(HasShown(promoted_controller));
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       KeepWarningOnSameOriginBlobNavigation) {
  base::HistogramTester histogram_tester;
  const GURL suspicious_url("https://suspicious.example.com/path");
  const GURL blob_url("blob:https://suspicious.example.com/1234-5678");

  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      suspicious_url, web_contents());
  navigation->Start();

  SuspiciousSiteControllerDesktop* controller = MakeController(
      navigation->GetNavigationHandle()->GetNavigationId(), suspicious_url);
  ASSERT_NE(controller, nullptr);
  navigation->Commit();
  EXPECT_TRUE(HasShown(controller));

  content::NavigationSimulator::CreateRendererInitiated(
      blob_url, web_contents()->GetPrimaryMainFrame())
      ->Commit();

  EXPECT_EQ(SuspiciousSiteControllerDesktop::FromWebContents(web_contents()),
            controller);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerDesktop::UserInteraction::kManualNavigation, 0);
  histogram_tester.ExpectTotalCount(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome", 0);

  EXPECT_EQ(chrome_security_state::GetMaliciousContentStatus(web_contents()),
            security_state::MALICIOUS_CONTENT_STATUS_WARNABLE_SUSPICIOUS_SITE);

  // Marking the site as safe while on the blob document allowlists the
  // suspicious origin host and cleans up the pending allowlist entry.
  controller->OnMarkAsSafeClicked();
  HostContentSettingsMap* hcsm =
      HostContentSettingsMapFactory::GetForProfile(profile());
  EXPECT_TRUE(SuspiciousSiteWarningAllowlist(hcsm).IsSiteAllowedForHost(
      "suspicious.example.com"));
  EXPECT_FALSE(
      SuspiciousSiteControllerDesktop::FromWebContents(web_contents()));
  EXPECT_EQ(chrome_security_state::GetMaliciousContentStatus(web_contents()),
            security_state::MALICIOUS_CONTENT_STATUS_NONE);
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       KeepWarningOnRendererInitiatedAboutBlank) {
  base::HistogramTester histogram_tester;
  const GURL suspicious_url("https://suspicious.example.com/path");

  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      suspicious_url, web_contents());
  navigation->Start();

  SuspiciousSiteControllerDesktop* controller = MakeController(
      navigation->GetNavigationHandle()->GetNavigationId(), suspicious_url);
  ASSERT_NE(controller, nullptr);
  navigation->Commit();
  EXPECT_TRUE(HasShown(controller));

  content::NavigationSimulator::CreateRendererInitiated(
      GURL("about:blank"), web_contents()->GetPrimaryMainFrame())
      ->Commit();

  EXPECT_EQ(SuspiciousSiteControllerDesktop::FromWebContents(web_contents()),
            controller);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerDesktop::UserInteraction::kManualNavigation, 0);
  histogram_tester.ExpectTotalCount(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome", 0);

  // Tab switch away and back should re-show the warning while on about:blank.
  web_contents()->WasHidden();
  EXPECT_TRUE(IsSuspended(controller));

  bool reshown = false;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      base::BindOnce([](bool* reshown) { *reshown = true; }, &reshown));
  web_contents()->WasShown();
  EXPECT_TRUE(reshown);
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       ClosesWarningOnBrowserInitiatedAboutBlank) {
  base::HistogramTester histogram_tester;
  const GURL suspicious_url("https://suspicious.example.com/path");

  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      suspicious_url, web_contents());
  navigation->Start();

  SuspiciousSiteControllerDesktop* controller = MakeController(
      navigation->GetNavigationHandle()->GetNavigationId(), suspicious_url);
  ASSERT_NE(controller, nullptr);
  navigation->Commit();
  EXPECT_TRUE(HasShown(controller));

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("about:blank"));

  EXPECT_FALSE(
      SuspiciousSiteControllerDesktop::FromWebContents(web_contents()));
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerDesktop::UserInteraction::kManualNavigation, 1);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
      SuspiciousSiteControllerDesktop::WarningOutcome::kAdhered, 1);
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       BackToSafetySkipsSuspiciousAndBlobEntries) {
  const GURL safe_url("https://safe.example.com/");
  const GURL suspicious_url("https://suspicious.example.com/path");
  const GURL first_blob_url("blob:https://suspicious.example.com/1234-5678");
  const GURL second_blob_url("blob:https://suspicious.example.com/5678-9012");

  NavigateAndCommit(safe_url);

  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      suspicious_url, web_contents());
  navigation->Start();

  SuspiciousSiteControllerDesktop* controller = MakeController(
      navigation->GetNavigationHandle()->GetNavigationId(), suspicious_url);
  ASSERT_NE(controller, nullptr);
  navigation->Commit();

  content::NavigationSimulator::CreateRendererInitiated(
      first_blob_url, web_contents()->GetPrimaryMainFrame())
      ->Commit();
  content::NavigationSimulator::CreateRendererInitiated(
      second_blob_url, web_contents()->GetPrimaryMainFrame())
      ->Commit();
  ASSERT_EQ(SuspiciousSiteControllerDesktop::FromWebContents(web_contents()),
            controller);

  controller->OnBackToSafetyClicked();

  ASSERT_NE(web_contents()->GetController().GetPendingEntry(), nullptr);
  EXPECT_EQ(web_contents()->GetController().GetPendingEntry()->GetURL(),
            safe_url);
  EXPECT_FALSE(
      SuspiciousSiteControllerDesktop::FromWebContents(web_contents()));
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       DoesNotPersistBeforeFlaggedNavigationCommits) {
  const GURL existing_url("https://suspicious.example.com/safe");
  const GURL flagged_url("https://suspicious.example.com/flagged");

  NavigateAndCommit(existing_url);

  auto flagged_nav = content::NavigationSimulator::CreateBrowserInitiated(
      flagged_url, web_contents());
  flagged_nav->Start();

  SuspiciousSiteControllerDesktop* controller = MakeController(
      flagged_nav->GetNavigationHandle()->GetNavigationId(), flagged_url);
  ASSERT_NE(controller, nullptr);
  ASSERT_FALSE(HasShown(controller));

  // Existing same-host page commits about:blank before `flagged_nav` commits.
  content::NavigationSimulator::CreateRendererInitiated(
      GURL("about:blank"), web_contents()->GetPrimaryMainFrame())
      ->Commit();

  EXPECT_FALSE(
      SuspiciousSiteControllerDesktop::FromWebContents(web_contents()));
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       BackToSafetySkipsSameHostPushStateAndDataEntries) {
  const GURL safe_url("https://safe.example.com/");
  const GURL suspicious_url("https://suspicious.example.com/path");
  const GURL push_state_url("https://suspicious.example.com/spoof");
  const GURL data_url("data:text/html,spoof");
  const GURL blob_url("blob:https://suspicious.example.com/1234-5678");

  NavigateAndCommit(safe_url);

  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      suspicious_url, web_contents());
  navigation->Start();

  SuspiciousSiteControllerDesktop* controller = MakeController(
      navigation->GetNavigationHandle()->GetNavigationId(), suspicious_url);
  ASSERT_NE(controller, nullptr);
  navigation->Commit();

  content::NavigationSimulator::CreateRendererInitiated(
      push_state_url, web_contents()->GetPrimaryMainFrame())
      ->CommitSameDocument();
  content::NavigationSimulator::CreateRendererInitiated(
      data_url, web_contents()->GetPrimaryMainFrame())
      ->Commit();
  content::NavigationSimulator::CreateRendererInitiated(
      blob_url, web_contents()->GetPrimaryMainFrame())
      ->Commit();
  ASSERT_EQ(SuspiciousSiteControllerDesktop::FromWebContents(web_contents()),
            controller);

  controller->OnBackToSafetyClicked();

  ASSERT_NE(web_contents()->GetController().GetPendingEntry(), nullptr);
  EXPECT_EQ(web_contents()->GetController().GetPendingEntry()->GetURL(),
            safe_url);
  EXPECT_FALSE(
      SuspiciousSiteControllerDesktop::FromWebContents(web_contents()));
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       CrossHostRedirectFollowedByBlobSuppressesWarning) {
  AsyncCheckTracker::CreateForWebContents(web_contents(), test_ui_manager());
  const GURL initial_url("https://initial.example.com/start");
  const GURL redirect_url("https://redirect.example.com/landing");
  const GURL blob_url("blob:https://redirect.example.com/1234-5678");

  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      initial_url, web_contents());
  navigation->Start();
  const int64_t navigation_id =
      navigation->GetNavigationHandle()->GetNavigationId();
  navigation->Redirect(redirect_url);
  navigation->Commit();

  content::NavigationSimulator::CreateRendererInitiated(
      blob_url, web_contents()->GetPrimaryMainFrame())
      ->Commit();
  ASSERT_TRUE(web_contents()->GetLastCommittedURL().SchemeIsBlob());

  EXPECT_EQ(MakeController(navigation_id, initial_url), nullptr);
  EXPECT_FALSE(
      SuspiciousSiteControllerDesktop::FromWebContents(web_contents()));
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       EmptyReferrerNotOverwrittenOnBlobReshow) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kSuspiciousSiteWarningSurvey);

  auto* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  const GURL suspicious_url("https://suspicious.example.com/path");
  const GURL blob_url("blob:https://suspicious.example.com/1234-5678");

  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      suspicious_url, web_contents());
  navigation->Start();
  SuspiciousSiteControllerDesktop* controller = MakeController(
      navigation->GetNavigationHandle()->GetNavigationId(), suspicious_url);
  ASSERT_NE(controller, nullptr);
  navigation->Commit();
  ASSERT_TRUE(HasShown(controller));

  auto blob_nav = content::NavigationSimulator::CreateRendererInitiated(
      blob_url, web_contents()->GetPrimaryMainFrame());
  blob_nav->SetReferrer(blink::mojom::Referrer::New(
      suspicious_url, network::mojom::ReferrerPolicy::kDefault));
  blob_nav->Commit();

  // Hide and show the tab so ShowBubble() runs again on the blob document.
  web_contents()->WasHidden();
  web_contents()->WasShown();

  EXPECT_CALL(
      *mock_hats_service,
      LaunchSurveyForWebContents(
          kHatsSurveyTriggerSuspiciousSiteWarning, web_contents(), testing::_,
          testing::Contains(testing::Pair("Referrer origin", "")), testing::_,
          testing::_, testing::_, testing::_))
      .Times(1);

  controller->OnBubbleDismissed();
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       ShouldPersistWarningForPageFalseBeforeFlaggedNavigationCommits) {
  const GURL existing_url("https://suspicious.example.com/safe");
  const GURL flagged_url("https://suspicious.example.com/flagged");

  NavigateAndCommit(existing_url);
  content::NavigationSimulator::CreateRendererInitiated(
      GURL("about:blank"), web_contents()->GetPrimaryMainFrame())
      ->Commit();

  auto flagged_nav = content::NavigationSimulator::CreateBrowserInitiated(
      flagged_url, web_contents());
  flagged_nav->Start();
  SuspiciousSiteControllerDesktop* controller = MakeController(
      flagged_nav->GetNavigationHandle()->GetNavigationId(), flagged_url);
  ASSERT_NE(controller, nullptr);

  EXPECT_FALSE(controller->ShouldPersistWarningForPage(
      web_contents()->GetPrimaryPage()));
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       KillSwitchDisablesPersistenceAndHistoryWalk) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      kSuspiciousSiteWarningPersistOnNonHttpNavigation);

  base::HistogramTester histogram_tester;
  const GURL prev_same_host_url("https://suspicious.example.com/prev");
  const GURL suspicious_url("https://suspicious.example.com/path");
  const GURL blob_url("blob:https://suspicious.example.com/1234-5678");

  NavigateAndCommit(prev_same_host_url);

  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      suspicious_url, web_contents());
  navigation->Start();
  SuspiciousSiteControllerDesktop* controller = MakeController(
      navigation->GetNavigationHandle()->GetNavigationId(), suspicious_url);
  ASSERT_NE(controller, nullptr);
  navigation->Commit();
  ASSERT_TRUE(HasShown(controller));

  content::NavigationSimulator::CreateRendererInitiated(
      blob_url, web_contents()->GetPrimaryMainFrame())
      ->Commit();

  EXPECT_FALSE(
      SuspiciousSiteControllerDesktop::FromWebContents(web_contents()));
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerDesktop::UserInteraction::kManualNavigation, 1);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
      SuspiciousSiteControllerDesktop::WarningOutcome::kAdhered, 1);

  // With the kill switch disabled, OnBackToSafetyClicked() reverts to GoBack()
  // instead of walking past same-host entries.
  auto second_nav = content::NavigationSimulator::CreateBrowserInitiated(
      suspicious_url, web_contents());
  second_nav->Start();
  controller = MakeController(
      second_nav->GetNavigationHandle()->GetNavigationId(), suspicious_url);
  ASSERT_NE(controller, nullptr);
  second_nav->Commit();
  ASSERT_TRUE(HasShown(controller));

  controller->OnBackToSafetyClicked();
  ASSERT_NE(web_contents()->GetController().GetPendingEntry(), nullptr);
  EXPECT_EQ(web_contents()->GetController().GetPendingEntry()->GetURL(),
            blob_url);
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       StalledPendingFlaggedNavigationDoesNotDropActiveWarning) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kSuspiciousSiteWarningSurvey);
  auto* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  base::HistogramTester histogram_tester;
  const GURL first_url("https://suspicious.example.com/p1");
  const GURL stalled_url("https://suspicious.example.com/p2");
  const GURL blob_url("blob:https://suspicious.example.com/1234-5678");
  const GURL next_url("https://suspicious.example.com/p4");
  const GURL error_url("https://suspicious.example.com/p5");
  const GURL redirect_flagged_url("https://suspicious.example.com/redirect");
  const GURL clean_dest_url("https://clean.example.com/landing");

  auto first_nav = content::NavigationSimulator::CreateBrowserInitiated(
      first_url, web_contents());
  first_nav->Start();
  SuspiciousSiteControllerDesktop* controller = MakeController(
      first_nav->GetNavigationHandle()->GetNavigationId(), first_url);
  ASSERT_NE(controller, nullptr);
  first_nav->Commit();
  ASSERT_TRUE(HasShown(controller));

  // 1. Start a stalled flagged navigation and deliver its pre-commit verdict;
  // canceling it via a same-origin blob: keeps the active warning intact.
  auto stalled_nav = content::NavigationSimulator::CreateRendererInitiated(
      stalled_url, web_contents()->GetPrimaryMainFrame());
  stalled_nav->Start();
  EXPECT_EQ(
      MakeController(stalled_nav->GetNavigationHandle()->GetNavigationId(),
                     stalled_url),
      controller);
  EXPECT_TRUE(controller->HasPendingResourceForTesting());

  content::NavigationSimulator::CreateRendererInitiated(
      blob_url, web_contents()->GetPrimaryMainFrame())
      ->Commit();
  EXPECT_EQ(SuspiciousSiteControllerDesktop::FromWebContents(web_contents()),
            controller);
  EXPECT_FALSE(controller->HasPendingResourceForTesting());
  EXPECT_EQ(chrome_security_state::GetMaliciousContentStatus(web_contents()),
            security_state::MALICIOUS_CONTENT_STATUS_WARNABLE_SUSPICIOUS_SITE);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerDesktop::UserInteraction::kManualNavigation, 0);

  // 2. When a stashed pending flagged navigation commits on its flagged host,
  // the controller flushes kManualNavigation/kAdhered without firing HaTS over
  // the incoming warning bubble and promotes the new controller.
  EXPECT_CALL(*mock_hats_service,
              LaunchSurveyForWebContents(testing::_, testing::_, testing::_,
                                         testing::_, testing::_, testing::_,
                                         testing::_, testing::_))
      .Times(0);
  auto next_nav = content::NavigationSimulator::CreateBrowserInitiated(
      next_url, web_contents());
  next_nav->Start();
  EXPECT_EQ(MakeController(next_nav->GetNavigationHandle()->GetNavigationId(),
                           next_url),
            controller);
  next_nav->Commit();
  SuspiciousSiteControllerDesktop* next_controller =
      SuspiciousSiteControllerDesktop::FromWebContents(web_contents());
  ASSERT_NE(next_controller, nullptr);
  EXPECT_TRUE(HasShown(next_controller));
  EXPECT_FALSE(next_controller->HasPendingResourceForTesting());
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerDesktop::UserInteraction::kShown, 2);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerDesktop::UserInteraction::kManualNavigation, 1);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
      SuspiciousSiteControllerDesktop::WarningOutcome::kAdhered, 1);
  testing::Mock::VerifyAndClearExpectations(mock_hats_service);

  // 3. When a stashed pending flagged navigation commits an error page, the
  // controller tears down, records kManualNavigation / kAdhered, and triggers
  // HaTS.
  EXPECT_CALL(
      *mock_hats_service,
      LaunchSurveyForWebContents(
          kHatsSurveyTriggerSuspiciousSiteWarning, web_contents(), testing::_,
          testing::_, testing::_, testing::_, testing::_, testing::_))
      .Times(1);
  auto error_nav = content::NavigationSimulator::CreateBrowserInitiated(
      error_url, web_contents());
  error_nav->Start();
  EXPECT_EQ(MakeController(error_nav->GetNavigationHandle()->GetNavigationId(),
                           error_url),
            next_controller);
  error_nav->Fail(net::ERR_CONNECTION_REFUSED);
  error_nav->CommitErrorPage();
  EXPECT_FALSE(
      SuspiciousSiteControllerDesktop::FromWebContents(web_contents()));
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerDesktop::UserInteraction::kManualNavigation, 2);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
      SuspiciousSiteControllerDesktop::WarningOutcome::kAdhered, 2);
  testing::Mock::VerifyAndClearExpectations(mock_hats_service);

  // 4. When a stashed pending flagged hop redirects to a clean host before
  // committing, do not promote it: tear down, log kManualNavigation / kAdhered,
  // and fire HaTS on the clean destination.
  auto third_nav = content::NavigationSimulator::CreateBrowserInitiated(
      first_url, web_contents());
  third_nav->Start();
  SuspiciousSiteControllerDesktop* third_controller = MakeController(
      third_nav->GetNavigationHandle()->GetNavigationId(), first_url);
  ASSERT_NE(third_controller, nullptr);
  third_nav->Commit();
  ASSERT_TRUE(HasShown(third_controller));

  EXPECT_CALL(
      *mock_hats_service,
      LaunchSurveyForWebContents(
          kHatsSurveyTriggerSuspiciousSiteWarning, web_contents(), testing::_,
          testing::_, testing::_, testing::_, testing::_, testing::_))
      .Times(1);
  auto redirect_nav = content::NavigationSimulator::CreateBrowserInitiated(
      redirect_flagged_url, web_contents());
  redirect_nav->Start();
  EXPECT_EQ(
      MakeController(redirect_nav->GetNavigationHandle()->GetNavigationId(),
                     redirect_flagged_url),
      third_controller);
  redirect_nav->Redirect(clean_dest_url);
  redirect_nav->Commit();
  EXPECT_FALSE(
      SuspiciousSiteControllerDesktop::FromWebContents(web_contents()));
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerDesktop::UserInteraction::kManualNavigation, 3);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
      SuspiciousSiteControllerDesktop::WarningOutcome::kAdhered, 3);
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       KillSwitchDisablesPendingResourceStaging) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      kSuspiciousSiteWarningPersistOnNonHttpNavigation);

  const GURL first_url("https://suspicious.example.com/p1");
  const GURL second_url("https://suspicious.example.com/p2");

  auto first_nav = content::NavigationSimulator::CreateBrowserInitiated(
      first_url, web_contents());
  first_nav->Start();
  SuspiciousSiteControllerDesktop* first_controller = MakeController(
      first_nav->GetNavigationHandle()->GetNavigationId(), first_url);
  ASSERT_NE(first_controller, nullptr);
  first_nav->Commit();
  ASSERT_TRUE(HasShown(first_controller));
  base::WeakPtr<SuspiciousSiteControllerDesktop> first_weak =
      first_controller->GetWeakPtr();

  auto second_nav = content::NavigationSimulator::CreateBrowserInitiated(
      second_url, web_contents());
  second_nav->Start();
  SuspiciousSiteControllerDesktop* second_controller = MakeController(
      second_nav->GetNavigationHandle()->GetNavigationId(), second_url);
  ASSERT_NE(second_controller, nullptr);
  EXPECT_FALSE(first_weak);
  EXPECT_FALSE(HasShown(second_controller));
  EXPECT_FALSE(second_controller->HasPendingResourceForTesting());
}

TEST_F(SuspiciousSiteControllerDesktopTest, PrerenderedFrameResourceIsIgnored) {
  content::test::ScopedPrerenderFeatureList prerender_feature_list;
  content::test::ScopedPrerenderWebContentsDelegate web_contents_delegate(
      *web_contents());

  const GURL initial_url("https://example.com/");
  const GURL prerender_url("https://example.com/prerender");

  NavigateAndCommit(initial_url);
  content::RenderFrameHost* prerender_rfh =
      content::WebContentsTester::For(web_contents())
          ->AddPrerenderAndCommitNavigation(prerender_url);
  ASSERT_NE(prerender_rfh, nullptr);

  security_interstitials::UnsafeResource resource;
  resource.url = prerender_url;
  resource.threat_type = SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE;
  resource.threat_source = ThreatSource::URL_REAL_TIME_CHECK;
  resource.is_async_check = true;
  resource.navigation_id = 12345;
  resource.rfh_locator =
      security_interstitials::UnsafeResourceLocator::CreateForFrameTreeNodeId(
          prerender_rfh->GetFrameTreeNodeId().value());

  SuspiciousSiteControllerDesktop::ShowForWebContents(web_contents(), resource);
  EXPECT_FALSE(
      SuspiciousSiteControllerDesktop::FromWebContents(web_contents()));
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       DismissedWarningStaysAttachedWithoutReshowingOnBlob) {
  const GURL suspicious_url("https://suspicious.example.com/path");
  const GURL blob_url("blob:https://suspicious.example.com/1234-5678");

  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      suspicious_url, web_contents());
  navigation->Start();
  SuspiciousSiteControllerDesktop* controller = MakeController(
      navigation->GetNavigationHandle()->GetNavigationId(), suspicious_url);
  ASSERT_NE(controller, nullptr);
  navigation->Commit();
  ASSERT_TRUE(HasShown(controller));

  controller->OnBubbleDismissed();
  ASSERT_TRUE(IsDismissed(controller));

  bool reshown = false;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      base::BindOnce([](bool* reshown) { *reshown = true; }, &reshown));

  content::NavigationSimulator::CreateRendererInitiated(
      blob_url, web_contents()->GetPrimaryMainFrame())
      ->Commit();

  EXPECT_EQ(SuspiciousSiteControllerDesktop::FromWebContents(web_contents()),
            controller);
  EXPECT_FALSE(reshown);
  EXPECT_EQ(chrome_security_state::GetMaliciousContentStatus(web_contents()),
            security_state::MALICIOUS_CONTENT_STATUS_WARNABLE_SUSPICIOUS_SITE);
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       SuspendedPreShowBlobCommitTriggersMaybeShowBubble) {
  const GURL suspicious_url("https://suspicious.example.com/path");
  const GURL first_blob_url("blob:https://suspicious.example.com/1234-5678");
  const GURL second_blob_url("blob:https://suspicious.example.com/5678-9012");

  // 1. Hidden tab commits flagged page and then blob: before becoming visible.
  web_contents()->WasHidden();
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      suspicious_url, web_contents());
  navigation->Start();
  SuspiciousSiteControllerDesktop* controller = MakeController(
      navigation->GetNavigationHandle()->GetNavigationId(), suspicious_url);
  ASSERT_NE(controller, nullptr);
  navigation->Commit();
  EXPECT_FALSE(HasShown(controller));
  EXPECT_TRUE(IsSuspended(controller));

  content::NavigationSimulator::CreateRendererInitiated(
      first_blob_url, web_contents()->GetPrimaryMainFrame())
      ->Commit();
  EXPECT_EQ(SuspiciousSiteControllerDesktop::FromWebContents(web_contents()),
            controller);
  EXPECT_FALSE(HasShown(controller));
  EXPECT_TRUE(IsSuspended(controller));

  bool shown_on_visible = false;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      base::BindOnce([](bool* shown) { *shown = true; }, &shown_on_visible));
  web_contents()->WasShown();
  EXPECT_TRUE(shown_on_visible);
  EXPECT_TRUE(HasShown(controller));
  EXPECT_FALSE(IsSuspended(controller));

  // 2. A suspended controller on a visible WebContents directly calls
  // MaybeShowBubble() when a persisted blob: navigation commits.
  controller->OnVisibilityChanged(content::Visibility::HIDDEN);
  ASSERT_TRUE(IsSuspended(controller));

  bool reshown_on_blob = false;
  SuspiciousSiteControllerDesktop::SetBubbleShownCallbackForTesting(
      base::BindOnce([](bool* shown) { *shown = true; }, &reshown_on_blob));
  content::NavigationSimulator::CreateRendererInitiated(
      second_blob_url, web_contents()->GetPrimaryMainFrame())
      ->Commit();
  EXPECT_TRUE(reshown_on_blob);
  EXPECT_FALSE(IsSuspended(controller));
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       CrossHostBlobTearsDownActiveController) {
  base::HistogramTester histogram_tester;
  const GURL suspicious_url("https://suspicious.example.com/path");

  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      suspicious_url, web_contents());
  navigation->Start();
  SuspiciousSiteControllerDesktop* controller = MakeController(
      navigation->GetNavigationHandle()->GetNavigationId(), suspicious_url);
  ASSERT_NE(controller, nullptr);
  navigation->Commit();
  ASSERT_TRUE(HasShown(controller));

  content::NavigationSimulator::CreateRendererInitiated(
      GURL("blob:https://other.example.com/1234-5678"),
      web_contents()->GetPrimaryMainFrame())
      ->Commit();

  EXPECT_FALSE(
      SuspiciousSiteControllerDesktop::FromWebContents(web_contents()));
  EXPECT_EQ(chrome_security_state::GetMaliciousContentStatus(web_contents()),
            security_state::MALICIOUS_CONTENT_STATUS_NONE);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerDesktop::UserInteraction::kManualNavigation, 1);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
      SuspiciousSiteControllerDesktop::WarningOutcome::kAdhered, 1);
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       NonHttpErrorDocumentTearsDownActiveController) {
  base::HistogramTester histogram_tester;
  const GURL suspicious_url("https://suspicious.example.com/path");

  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      suspicious_url, web_contents());
  navigation->Start();
  SuspiciousSiteControllerDesktop* controller = MakeController(
      navigation->GetNavigationHandle()->GetNavigationId(), suspicious_url);
  ASSERT_NE(controller, nullptr);
  navigation->Commit();
  ASSERT_TRUE(HasShown(controller));

  auto failed_blob = content::NavigationSimulator::CreateRendererInitiated(
      GURL("blob:https://suspicious.example.com/1234-5678"),
      web_contents()->GetPrimaryMainFrame());
  failed_blob->Fail(net::ERR_FILE_NOT_FOUND);
  failed_blob->CommitErrorPage();

  EXPECT_FALSE(
      SuspiciousSiteControllerDesktop::FromWebContents(web_contents()));
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerDesktop::UserInteraction::kManualNavigation, 1);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
      SuspiciousSiteControllerDesktop::WarningOutcome::kAdhered, 1);
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       BrowserInitiatedDataUrlTearsDownActiveController) {
  base::HistogramTester histogram_tester;
  const GURL suspicious_url("https://suspicious.example.com/path");

  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      suspicious_url, web_contents());
  navigation->Start();
  SuspiciousSiteControllerDesktop* controller = MakeController(
      navigation->GetNavigationHandle()->GetNavigationId(), suspicious_url);
  ASSERT_NE(controller, nullptr);
  navigation->Commit();
  ASSERT_TRUE(HasShown(controller));

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("data:text/html,safe"));

  EXPECT_FALSE(
      SuspiciousSiteControllerDesktop::FromWebContents(web_contents()));
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerDesktop::UserInteraction::kManualNavigation, 1);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
      SuspiciousSiteControllerDesktop::WarningOutcome::kAdhered, 1);
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       NonEmptyReferrerPreservedAcrossBlobReshow) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kSuspiciousSiteWarningSurvey);

  auto* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  const GURL referrer_url("https://referrer.example.com/from");
  const GURL suspicious_url("https://suspicious.example.com/path");
  const GURL blob_url("blob:https://suspicious.example.com/1234-5678");

  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      suspicious_url, web_contents());
  navigation->SetReferrer(blink::mojom::Referrer::New(
      referrer_url, network::mojom::ReferrerPolicy::kDefault));
  navigation->Start();
  SuspiciousSiteControllerDesktop* controller = MakeController(
      navigation->GetNavigationHandle()->GetNavigationId(), suspicious_url);
  ASSERT_NE(controller, nullptr);
  navigation->Commit();
  ASSERT_TRUE(HasShown(controller));

  auto blob_nav = content::NavigationSimulator::CreateRendererInitiated(
      blob_url, web_contents()->GetPrimaryMainFrame());
  blob_nav->SetReferrer(blink::mojom::Referrer::New(
      suspicious_url, network::mojom::ReferrerPolicy::kDefault));
  blob_nav->Commit();

  web_contents()->WasHidden();
  web_contents()->WasShown();

  EXPECT_CALL(
      *mock_hats_service,
      LaunchSurveyForWebContents(
          kHatsSurveyTriggerSuspiciousSiteWarning, web_contents(), testing::_,
          testing::Contains(
              testing::Pair("Referrer origin", "https://referrer.example.com")),
          testing::_, testing::_, testing::_, testing::_))
      .Times(1);

  controller->OnBubbleDismissed();
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       FastBlobNavigationDoesNotAdoptUnrelatedPriorReferrer) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kSuspiciousSiteWarningSurvey);
  AsyncCheckTracker::CreateForWebContents(web_contents(), test_ui_manager());

  auto* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  const GURL unrelated_referrer("https://unrelated.example.com/from");
  const GURL prior_same_host("https://suspicious.example.com/earlier");
  const GURL suspicious_url("https://suspicious.example.com/path");
  const GURL blob_url("blob:https://suspicious.example.com/1234-5678");

  auto prior_nav = content::NavigationSimulator::CreateBrowserInitiated(
      prior_same_host, web_contents());
  prior_nav->SetReferrer(blink::mojom::Referrer::New(
      unrelated_referrer, network::mojom::ReferrerPolicy::kDefault));
  prior_nav->Commit();

  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      suspicious_url, web_contents());
  navigation->Start();
  const int64_t flagged_nav_id =
      navigation->GetNavigationHandle()->GetNavigationId();
  navigation->Commit();

  // Commit a blob: navigation before ShowForWebContents() runs.
  auto blob_nav = content::NavigationSimulator::CreateRendererInitiated(
      blob_url, web_contents()->GetPrimaryMainFrame());
  blob_nav->SetReferrer(blink::mojom::Referrer::New(
      suspicious_url, network::mojom::ReferrerPolicy::kDefault));
  blob_nav->Commit();

  SuspiciousSiteControllerDesktop* controller =
      MakeController(flagged_nav_id, suspicious_url);
  ASSERT_NE(controller, nullptr);
  ASSERT_TRUE(HasShown(controller));

  // Neither the blob: entry's referrer nor an unrelated earlier same-host
  // history entry's referrer should be reported.
  EXPECT_CALL(
      *mock_hats_service,
      LaunchSurveyForWebContents(
          kHatsSurveyTriggerSuspiciousSiteWarning, web_contents(), testing::_,
          testing::Contains(testing::Pair("Referrer origin", "")), testing::_,
          testing::_, testing::_, testing::_))
      .Times(1);

  controller->OnBubbleDismissed();
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       FirstShowOnPersistedBlobPopulatesCsbrrPageAndReferrerUrls) {
  SetSafeBrowsingState(profile()->GetPrefs(),
                       SafeBrowsingState::ENHANCED_PROTECTION);
  const GURL referrer_url("https://referrer.example.com/from");
  const GURL suspicious_url("https://suspicious.example.com/path");
  const GURL blob_url("blob:https://suspicious.example.com/1234-5678");

  web_contents()->WasHidden();
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      suspicious_url, web_contents());
  navigation->SetReferrer(blink::mojom::Referrer::New(
      referrer_url, network::mojom::ReferrerPolicy::kDefault));
  navigation->Start();
  SuspiciousSiteControllerDesktop* controller = MakeController(
      navigation->GetNavigationHandle()->GetNavigationId(), suspicious_url);
  ASSERT_NE(controller, nullptr);
  navigation->Commit();
  ASSERT_FALSE(HasShown(controller));

  auto blob_nav = content::NavigationSimulator::CreateRendererInitiated(
      blob_url, web_contents()->GetPrimaryMainFrame());
  blob_nav->SetReferrer(blink::mojom::Referrer::New(
      suspicious_url, network::mojom::ReferrerPolicy::kDefault));
  blob_nav->Commit();
  ASSERT_FALSE(HasShown(controller));

  web_contents()->WasShown();
  ASSERT_TRUE(HasShown(controller));

  std::list<std::string>* details = test_ui_manager()->GetThreatDetails();
  ASSERT_EQ(details->size(), 1u);
  ClientSafeBrowsingReportRequest report;
  ASSERT_TRUE(report.ParseFromString(details->front()));
  EXPECT_EQ(report.url(), suspicious_url.spec());
  EXPECT_EQ(report.page_url(), suspicious_url.spec());
  EXPECT_EQ(report.referrer_url(), "https://referrer.example.com/");
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       ViewSourceFilesystemDoesNotPersistWarning) {
  const GURL suspicious_url("https://suspicious.example.com/path");
  const GURL view_source_fs_url(
      "view-source:filesystem:https://suspicious.example.com/temporary/a.html");

  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      suspicious_url, web_contents());
  navigation->Start();
  SuspiciousSiteControllerDesktop* controller = MakeController(
      navigation->GetNavigationHandle()->GetNavigationId(), suspicious_url);
  ASSERT_NE(controller, nullptr);
  navigation->Commit();
  ASSERT_TRUE(HasShown(controller));

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), view_source_fs_url);
  ASSERT_TRUE(web_contents()
                  ->GetController()
                  .GetLastCommittedEntry()
                  ->IsViewSourceMode());
  EXPECT_FALSE(
      SuspiciousSiteControllerDesktop::FromWebContents(web_contents()));
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       BackToSafetyHandlesOpaqueAndCrossHostBlobsRedirectsAndNtpFallback) {
  const GURL other_blob_url("blob:https://other.example.com/keep");
  const GURL safe_url("https://safe.example.com/");
  const GURL original_hop_url("https://origin-hop.example.com/start");
  const GURL redirect_hop_url("https://mid-hop.example.com/mid");
  const GURL suspicious_url("https://suspicious.example.com/path");
  const GURL opaque_blob_url("blob:null/opaque-1");
  const GURL same_host_blob_url("blob:https://suspicious.example.com/second");

  // 1. Preceding cross-host non-opaque blob: entry must not be skipped, while
  // opaque blob:null and flagged entries are skipped.
  NavigateAndCommit(other_blob_url);
  auto nav1 = content::NavigationSimulator::CreateBrowserInitiated(
      suspicious_url, web_contents());
  nav1->Start();
  SuspiciousSiteControllerDesktop* controller = MakeController(
      nav1->GetNavigationHandle()->GetNavigationId(), suspicious_url);
  ASSERT_NE(controller, nullptr);
  nav1->Commit();
  content::NavigationSimulator::CreateRendererInitiated(
      opaque_blob_url, web_contents()->GetPrimaryMainFrame())
      ->Commit();
  content::NavigationSimulator::CreateRendererInitiated(
      same_host_blob_url, web_contents()->GetPrimaryMainFrame())
      ->Commit();
  ASSERT_EQ(SuspiciousSiteControllerDesktop::FromWebContents(web_contents()),
            controller);

  controller->OnBackToSafetyClicked();
  ASSERT_NE(web_contents()->GetController().GetPendingEntry(), nullptr);
  EXPECT_EQ(web_contents()->GetController().GetPendingEntry()->GetURL(),
            other_blob_url);

  // 2. resource->original_url and resource->redirect_urls are skipped.
  NavigateAndCommit(safe_url);
  NavigateAndCommit(original_hop_url);
  NavigateAndCommit(redirect_hop_url);
  auto nav2 = content::NavigationSimulator::CreateBrowserInitiated(
      suspicious_url, web_contents());
  nav2->Start();
  security_interstitials::UnsafeResource resource;
  resource.original_url = original_hop_url;
  resource.redirect_urls = {redirect_hop_url};
  resource.url = suspicious_url;
  resource.threat_type = SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE;
  resource.threat_source = ThreatSource::URL_REAL_TIME_CHECK;
  resource.is_async_check = true;
  resource.navigation_id = nav2->GetNavigationHandle()->GetNavigationId();
  resource.rfh_locator =
      security_interstitials::UnsafeResourceLocator::CreateForFrameTreeNodeId(
          web_contents()->GetPrimaryMainFrame()->GetFrameTreeNodeId().value());
  SuspiciousSiteControllerDesktop::ShowForWebContents(web_contents(), resource);
  controller = SuspiciousSiteControllerDesktop::FromWebContents(web_contents());
  ASSERT_NE(controller, nullptr);
  nav2->Commit();
  content::NavigationSimulator::CreateRendererInitiated(
      same_host_blob_url, web_contents()->GetPrimaryMainFrame())
      ->Commit();

  controller->OnBackToSafetyClicked();
  ASSERT_NE(web_contents()->GetController().GetPendingEntry(), nullptr);
  EXPECT_EQ(web_contents()->GetController().GetPendingEntry()->GetURL(),
            safe_url);

  // 3. Exhausting all entries falls back to the New Tab Page.
  SetContents(CreateTestWebContents());
  auto nav3 = content::NavigationSimulator::CreateBrowserInitiated(
      suspicious_url, web_contents());
  nav3->Start();
  controller = MakeController(nav3->GetNavigationHandle()->GetNavigationId(),
                              suspicious_url);
  ASSERT_NE(controller, nullptr);
  nav3->Commit();
  content::NavigationSimulator::CreateRendererInitiated(
      same_host_blob_url, web_contents()->GetPrimaryMainFrame())
      ->Commit();

  controller->OnBackToSafetyClicked();
  ASSERT_NE(web_contents()->GetController().GetPendingEntry(), nullptr);
  EXPECT_EQ(web_contents()->GetVisibleURL(), GURL(chrome::kChromeUINewTabURL));
}

TEST_F(SuspiciousSiteControllerDesktopTest,
       UiFallbackHelpersRespectKillSwitchAndHostlessOrigins) {
  const GURL cross_site_blob_url("blob:https://other-site.test/keep");
  const GURL same_site_blob_url("blob:https://other.example.com/skip");
  const GURL suspicious_url("https://suspicious.example.com/path");
  const GURL blob_url("blob:https://suspicious.example.com/1234-5678");
  const GURL opaque_blob_url("blob:null/opaque-1");
  const GURL data_url("data:text/html,spoof");

  NavigateAndCommit(cross_site_blob_url);
  NavigateAndCommit(same_site_blob_url);
  NavigateAndCommit(suspicious_url);
  content::NavigationSimulator::CreateRendererInitiated(
      opaque_blob_url, web_contents()->GetPrimaryMainFrame())
      ->Commit();
  content::NavigationSimulator::CreateRendererInitiated(
      data_url, web_contents()->GetPrimaryMainFrame())
      ->Commit();
  content::NavigationSimulator::CreateRendererInitiated(
      GURL("about:blank"), web_contents()->GetPrimaryMainFrame())
      ->Commit();
  content::NavigationSimulator::CreateRendererInitiated(
      blob_url, web_contents()->GetPrimaryMainFrame())
      ->Commit();

  EXPECT_EQ(GetEffectiveSuspiciousSiteUrl(web_contents()),
            GURL("https://suspicious.example.com/"));

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(
        kSuspiciousSiteWarningPersistOnNonHttpNavigation);
    EXPECT_EQ(GetEffectiveSuspiciousSiteUrl(web_contents()), blob_url);
  }

  NavigateBackFromSuspiciousSiteFallback(web_contents());
  ASSERT_NE(web_contents()->GetController().GetPendingEntry(), nullptr);
  EXPECT_EQ(web_contents()->GetController().GetPendingEntry()->GetURL(),
            cross_site_blob_url);
}

}  // namespace safe_browsing
