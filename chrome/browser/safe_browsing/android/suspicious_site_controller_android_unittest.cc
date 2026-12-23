// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/safe_browsing/android/suspicious_site_controller_android.h"

#include <memory>
#include <string>
#include <string_view>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/safe_browsing/test_safe_browsing_service.h"
#include "chrome/browser/ssl/chrome_security_state_util.h"
#include "chrome/browser/ui/android/hats/hats_service_android.h"
#include "chrome/browser/ui/hats/hats_service_factory.h"
#include "chrome/browser/ui/hats/survey_config.h"
#include "chrome/common/url_constants.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_browser_process.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/history/core/browser/history_database_params.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/test/history_service_test_util.h"
#include "components/history/core/test/test_history_database.h"
#include "components/safe_browsing/content/browser/interstitials/base_ui_manager.h"
#include "components/safe_browsing/content/browser/interstitials/ui_manager.h"
#include "components/safe_browsing/content/browser/url_checker/async_check_tracker.h"
#include "components/safe_browsing/content/browser/url_checker/url_checker_holder.h"
#include "components/safe_browsing/core/browser/url_checker/safe_browsing_url_checker_impl.h"
#include "components/safe_browsing/core/common/features.h"
#include "components/safe_browsing/core/common/hashprefix_realtime/hash_realtime_utils.h"
#include "components/safe_browsing/core/common/safe_browsing_prefs.h"
#include "components/security_state/core/security_state.h"
#include "components/sessions/core/session_id.h"
#include "content/public/browser/frame_tree_node_id.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/prerender_test_util.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "net/base/net_errors.h"
#include "net/http/http_response_headers.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/loader/referrer.mojom.h"
#include "ui/android/window_android.h"
#include "url/origin.h"
#include "url/scheme_host_port.h"

namespace safe_browsing {

namespace {

class MockHatsService : public HatsServiceAndroid {
 public:
  explicit MockHatsService(Profile* profile) : HatsServiceAndroid(profile) {}
  ~MockHatsService() override = default;

  MOCK_METHOD(HatsService::LaunchError,
              LaunchSurveyForWebContents,
              (const std::string& trigger,
               content::WebContents* web_contents,
               const SurveyBitsData& product_specific_bits_data,
               const SurveyStringData& product_specific_string_data,
               base::OnceClosure success_callback,
               base::OnceClosure failure_callback,
               const std::optional<std::string>& supplied_trigger_id,
               const SurveyOptions& survey_options),
              (override));
};

std::unique_ptr<KeyedService> BuildMockHatsService(
    content::BrowserContext* context) {
  return std::make_unique<MockHatsService>(
      Profile::FromBrowserContext(context));
}

std::unique_ptr<KeyedService> BuildTestHistoryService(
    content::BrowserContext* context) {
  auto history_service = std::make_unique<history::HistoryService>();
  history_service->Init(
      history::TestHistoryDatabaseParamsForPath(context->GetPath()));
  return history_service;
}

class TestWebContentsDelegate : public content::WebContentsDelegate {
 public:
  content::WebContents* OpenURLFromTab(
      content::WebContents* source,
      const content::OpenURLParams& params,
      base::OnceCallback<void(content::NavigationHandle&)>
          navigation_handle_callback) override {
    opened_url_ = params.url;
    return source;
  }
  const GURL& opened_url() const { return opened_url_; }

 private:
  GURL opened_url_;
};

}  // namespace

class SuspiciousSiteControllerAndroidTest
    : public ChromeRenderViewHostTestHarness {
 public:
  void SetUp() override {
    sb_service_ =
        base::MakeRefCounted<safe_browsing::TestSafeBrowsingService>();
    test_ui_manager_ =
        base::MakeRefCounted<safe_browsing::TestSafeBrowsingUIManager>();
    sb_service_->SetUIManager(test_ui_manager_.get());
    sb_service_->Initialize();
    TestingBrowserProcess::GetGlobal()->SetSafeBrowsingService(
        sb_service_.get());
    ChromeRenderViewHostTestHarness::SetUp();
  }

  void TearDown() override {
    SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
        base::NullCallback());
    SuspiciousSiteControllerAndroid::SetDialogDismissedCallbackForTesting(
        base::NullCallback());
    TestingBrowserProcess::GetGlobal()->SetSafeBrowsingService(nullptr);
    sb_service_.reset();
    test_ui_manager_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
    window_.reset();
  }

  TestSafeBrowsingUIManager* test_ui_manager() {
    return test_ui_manager_.get();
  }

  SuspiciousSiteControllerAndroid* MakeController(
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
    SuspiciousSiteControllerAndroid::ShowForWebContents(web_contents(),
                                                        resource);
    return SuspiciousSiteControllerAndroid::FromWebContents(web_contents());
  }

  void SetIsSuspended(SuspiciousSiteControllerAndroid* controller,
                      bool is_suspended) {
    controller->state_ =
        is_suspended ? SuspiciousSiteControllerAndroid::DialogState::kSuspended
                     : SuspiciousSiteControllerAndroid::DialogState::kShowing;
  }

  bool GetIsSuspended(SuspiciousSiteControllerAndroid* controller) {
    return controller->state_ ==
           SuspiciousSiteControllerAndroid::DialogState::kSuspended;
  }

  void AttachWindow() {
    if (!window_) {
      window_ = ui::WindowAndroid::CreateForTesting();
    }
    if (!web_contents()->GetTopLevelNativeWindow()) {
      window_->get()->AddChild(web_contents()->GetNativeView());
    }
  }

  SuspiciousSiteControllerAndroid* AttachWindowAndCommitFlaggedNavigation(
      const GURL& url,
      const GURL& referrer = GURL()) {
    AttachWindow();
    auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
        url, web_contents());
    if (referrer.is_valid()) {
      navigation->SetReferrer(blink::mojom::Referrer::New(
          referrer, network::mojom::ReferrerPolicy::kDefault));
    }
    navigation->Start();
    SuspiciousSiteControllerAndroid* controller = MakeController(
        navigation->GetNavigationHandle()->GetNavigationId(), url);
    EXPECT_NE(controller, nullptr);
    navigation->Commit();
    controller =
        SuspiciousSiteControllerAndroid::FromWebContents(web_contents());
    EXPECT_NE(controller, nullptr);
    if (controller) {
      EXPECT_TRUE(HasShown(controller));
      SetIsSuspended(controller, false);
    }
    return controller;
  }

  void VerifyReferrerPreservedAcrossBlobReshow(
      const GURL& initial_referrer,
      std::string_view expected_referrer_origin) {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(kSuspiciousSiteWarningSurvey);

    auto* mock_hats_service = static_cast<MockHatsService*>(
        HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
            profile(), base::BindRepeating(&BuildMockHatsService)));

    const GURL suspicious_url("https://suspicious.com/page");
    const GURL blob_url("blob:https://suspicious.com/1234-5678");

    SuspiciousSiteControllerAndroid* controller =
        AttachWindowAndCommitFlaggedNavigation(suspicious_url,
                                               initial_referrer);
    ASSERT_NE(controller, nullptr);

    controller->CloseDialog(ui::ModalDialogWrapper::DismissalCause::NAVIGATE);

    auto blob_nav = content::NavigationSimulator::CreateRendererInitiated(
        blob_url, web_contents()->GetPrimaryMainFrame());
    blob_nav->SetReferrer(blink::mojom::Referrer::New(
        suspicious_url, network::mojom::ReferrerPolicy::kDefault));
    blob_nav->Commit();
    ASSERT_EQ(SuspiciousSiteControllerAndroid::FromWebContents(web_contents()),
              controller);
    SetIsSuspended(controller, false);

    EXPECT_CALL(
        *mock_hats_service,
        LaunchSurveyForWebContents(
            kHatsSurveyTriggerSuspiciousSiteWarning, web_contents(), testing::_,
            testing::Contains(testing::Pair(
                "Referrer origin", std::string(expected_referrer_origin))),
            testing::_, testing::_, testing::_, testing::_))
        .Times(1);

    controller->CloseDialog(
        ui::ModalDialogWrapper::DismissalCause::TOUCH_OUTSIDE);
  }

  void ExpectControllerTornDownWithManualNavigation(
      const base::HistogramTester& histogram_tester) const {
    EXPECT_FALSE(
        SuspiciousSiteControllerAndroid::FromWebContents(web_contents()));
    EXPECT_EQ(chrome_security_state::GetMaliciousContentStatus(web_contents()),
              security_state::MALICIOUS_CONTENT_STATUS_NONE);
    histogram_tester.ExpectBucketCount(
        "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
        SuspiciousSiteControllerAndroid::UserInteraction::kManualNavigation, 1);
    histogram_tester.ExpectUniqueSample(
        "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
        SuspiciousSiteControllerAndroid::WarningOutcome::kAdhered, 1);
  }

  void SetDialogShownTime(SuspiciousSiteControllerAndroid* controller,
                          base::TimeTicks shown_time) {
    controller->dialog_shown_time_ = shown_time;
  }

  base::TimeDelta GetAccumulatedVisibleTime(
      const SuspiciousSiteControllerAndroid* controller) const {
    return controller->survey_state_.accumulated_visible_time;
  }

  bool HasFlaggedDocument(
      const SuspiciousSiteControllerAndroid* controller) const {
    return controller->flagged_document_.AsRenderFrameHostIfValid() != nullptr;
  }

  void SetNavigationCommitted(SuspiciousSiteControllerAndroid* controller,
                              bool navigation_committed) {
    controller->navigation_committed_ = navigation_committed;
  }

  bool IsObservingAsyncCheckTracker(
      const SuspiciousSiteControllerAndroid* controller) const {
    return controller->async_check_observation_.IsObserving();
  }

  bool HasShown(const SuspiciousSiteControllerAndroid* controller) const {
    return controller->has_shown_;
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

 private:
  scoped_refptr<TestSafeBrowsingService> sb_service_;
  scoped_refptr<safe_browsing::TestSafeBrowsingUIManager> test_ui_manager_;
  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window_;
};

TEST_F(SuspiciousSiteControllerAndroidTest, HandleBackNavigation) {
  base::HistogramTester histogram_tester;
  SuspiciousSiteControllerAndroid* controller = MakeController();

  controller->HandleBackNavigation(
      SuspiciousSiteControllerAndroid::UserInteraction::kBackToSafetyButton);

  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
      SuspiciousSiteControllerAndroid::WarningOutcome::kAdhered,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kBackToSafetyButton,
      /*expected_bucket_count=*/1);

  EXPECT_FALSE(
      SuspiciousSiteControllerAndroid::FromWebContents(web_contents()));
}

TEST_F(SuspiciousSiteControllerAndroidTest, CloseDialog_NavigateBack) {
  NavigateAndCommit(GURL("https://safe.com"));
  NavigateAndCommit(GURL("https://suspicious.com"));

  base::HistogramTester histogram_tester;

  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();
  window->get()->AddChild(web_contents()->GetNativeView());

  SuspiciousSiteControllerAndroid* controller = MakeController();
  controller->ShowDialog();
  SetIsSuspended(controller, false);

  controller->CloseDialog(
      ui::ModalDialogWrapper::DismissalCause::NAVIGATE_BACK);

  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
      SuspiciousSiteControllerAndroid::WarningOutcome::kAdhered,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kShown,
      /*expected_count=*/1);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kSystemBack,
      /*expected_count=*/1);

  EXPECT_EQ(web_contents()->GetController().GetPendingEntry()->GetURL(),
            GURL("https://safe.com"));
  EXPECT_FALSE(
      SuspiciousSiteControllerAndroid::FromWebContents(web_contents()));
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       CloseDialog_NavigateBackOrTouchOutside) {
  NavigateAndCommit(GURL("https://safe.com"));
  NavigateAndCommit(GURL("https://suspicious.com"));

  base::HistogramTester histogram_tester;

  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();
  window->get()->AddChild(web_contents()->GetNativeView());

  SuspiciousSiteControllerAndroid* controller = MakeController();
  controller->ShowDialog();
  SetIsSuspended(controller, false);

  controller->CloseDialog(
      ui::ModalDialogWrapper::DismissalCause::NAVIGATE_BACK_OR_TOUCH_OUTSIDE);

  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
      SuspiciousSiteControllerAndroid::WarningOutcome::kAdhered,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kShown,
      /*expected_count=*/1);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kSystemBack,
      /*expected_count=*/1);

  EXPECT_EQ(web_contents()->GetController().GetPendingEntry()->GetURL(),
            GURL("https://safe.com"));
  EXPECT_FALSE(
      SuspiciousSiteControllerAndroid::FromWebContents(web_contents()));
}

TEST_F(SuspiciousSiteControllerAndroidTest, OnContinueButtonClicked) {
  base::HistogramTester histogram_tester;
  SuspiciousSiteControllerAndroid* controller = MakeController();

  controller->OnContinueButtonClicked();

  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
      SuspiciousSiteControllerAndroid::WarningOutcome::kBypassed,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kMarkAsSafe,
      /*expected_bucket_count=*/1);
}

TEST_F(SuspiciousSiteControllerAndroidTest, CloseDialogOutside) {
  base::HistogramTester histogram_tester;
  NavigateAndCommit(GURL("https://suspicious.com"));

  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();
  window->get()->AddChild(web_contents()->GetNativeView());

  SuspiciousSiteControllerAndroid* controller = MakeController();
  controller->ShowDialog();
  // Un-suspend controller state: in headless unit tests, ShowDialog() calls
  // Java showDialog() which triggers ACTIVITY_DESTROYED (due to null Activity
  // in testing WindowAndroid), setting state_ to DialogState::kSuspended.
  SetIsSuspended(controller, false);

  // TOUCH_OUTSIDE closes the dialog view while keeping the controller active.
  controller->CloseDialog(
      ui::ModalDialogWrapper::DismissalCause::TOUCH_OUTSIDE);

  // Destroying the controller on tab close logs the tracked outcome
  // (kBypassed).
  web_contents()->RemoveUserData(
      SuspiciousSiteControllerAndroid::UserDataKey());

  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
      SuspiciousSiteControllerAndroid::WarningOutcome::kBypassed,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kShown, 1);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kDismissed, 1);
}

TEST_F(SuspiciousSiteControllerAndroidTest, CloseDialogNavigateSameUrl) {
  GURL malicious_url("https://malicious.com");
  NavigateAndCommit(malicious_url);
  SuspiciousSiteControllerAndroid* controller = MakeController();

  // Dialog posts a task to show itself again if on Same URL.
  controller->CloseDialog(ui::ModalDialogWrapper::DismissalCause::NAVIGATE);
}

TEST_F(SuspiciousSiteControllerAndroidTest, CloseDialogNavigateDifferentUrl) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kSuspiciousSiteWarningSurvey);
  base::HistogramTester histogram_tester;

  auto* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  EXPECT_CALL(
      *mock_hats_service,
      LaunchSurveyForWebContents(
          kHatsSurveyTriggerSuspiciousSiteWarning, web_contents(),
          testing::Contains(testing::Pair("Did proceed", false)),
          testing::AllOf(testing::Contains(
                             testing::Pair("User choice", "manual_navigation")),
                         testing::Contains(testing::Pair(
                             "Site origin", "https://malicious.com")),
                         testing::Contains(testing::Pair(
                             "Referrer origin", "https://referrer.com"))),
          testing::_, testing::_,
          testing::Optional(std::string("LZD24fmuf0tK1KeaPYj0Z79hw2qC")),
          testing::_))
      .Times(1);

  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();
  window->get()->AddChild(web_contents()->GetNativeView());

  GURL malicious_url("https://malicious.com");
  NavigateAndCommit(malicious_url);
  web_contents()->GetController().GetLastCommittedEntry()->SetReferrer(
      content::Referrer(GURL("https://referrer.com/page"),
                        network::mojom::ReferrerPolicy::kDefault));
  SuspiciousSiteControllerAndroid* controller = MakeController();
  controller->ShowDialog();
  SetIsSuspended(controller, false);

  // Navigate to a new distinct URL.
  GURL safe_url("https://safe.com");
  NavigateAndCommit(safe_url);

  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kManualNavigation, 1);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
      SuspiciousSiteControllerAndroid::WarningOutcome::kAdhered, 1);

  // Controller will delete itself immediately on cross-origin navigation.
  EXPECT_FALSE(
      SuspiciousSiteControllerAndroid::FromWebContents(web_contents()));
}

TEST_F(SuspiciousSiteControllerAndroidTest, CloseDialogSuspendsOnTabSwitched) {
  MakeController();

  SuspiciousSiteControllerAndroid::FromWebContents(web_contents())
      ->CloseDialog(ui::ModalDialogWrapper::DismissalCause::TAB_SWITCHED);

  // The controller should not be deleted, as it is suspended.
  EXPECT_TRUE(SuspiciousSiteControllerAndroid::FromWebContents(web_contents()));
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       CloseDialogSuspendsOnActivityDestroyed) {
  MakeController();

  SuspiciousSiteControllerAndroid::FromWebContents(web_contents())
      ->CloseDialog(ui::ModalDialogWrapper::DismissalCause::ACTIVITY_DESTROYED);

  // The controller should not be deleted, as it is suspended.
  EXPECT_TRUE(SuspiciousSiteControllerAndroid::FromWebContents(web_contents()));
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       CloseDialogSuspendsOnInteractionDeferred) {
  MakeController();

  SuspiciousSiteControllerAndroid::FromWebContents(web_contents())
      ->CloseDialog(
          ui::ModalDialogWrapper::DismissalCause::DIALOG_INTERACTION_DEFERRED);

  // The controller should not be deleted, as it is suspended.
  EXPECT_TRUE(SuspiciousSiteControllerAndroid::FromWebContents(web_contents()));
}

TEST_F(SuspiciousSiteControllerAndroidTest, CloseDialogDismissedBySystem) {
  base::HistogramTester histogram_tester;
  NavigateAndCommit(GURL("https://suspicious.com"));

  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();
  window->get()->AddChild(web_contents()->GetNativeView());

  SuspiciousSiteControllerAndroid* controller = MakeController();
  controller->ShowDialog();
  // Un-suspend controller state: in headless unit tests, ShowDialog() calls
  // Java showDialog() which triggers ACTIVITY_DESTROYED (due to null Activity
  // in testing WindowAndroid), setting state_ to DialogState::kSuspended.
  SetIsSuspended(controller, false);

  controller->CloseDialog(ui::ModalDialogWrapper::DismissalCause::UNKNOWN);

  // Closing the dialog view with an unhandled/UNKNOWN dismiss cause records
  // kUnknown on teardown.
  web_contents()->RemoveUserData(
      SuspiciousSiteControllerAndroid::UserDataKey());

  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
      SuspiciousSiteControllerAndroid::WarningOutcome::kUnknown,
      /*expected_bucket_count=*/1);
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       CloseDialog_DismissedByCloseButton_PreservesAllowlistUrlSet) {
  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();
  window->get()->AddChild(web_contents()->GetNativeView());

  GURL malicious_url("https://suspicious.com");
  NavigateAndCommit(malicious_url);
  SuspiciousSiteControllerAndroid* controller = MakeController();

  // Calling ShowDialog adds the URL to the allowlist set as pending.
  controller->ShowDialog();

  SBThreatType threat_type;
  scoped_refptr<SafeBrowsingUIManager> ui_manager =
      g_browser_process->safe_browsing_service()->ui_manager();
  ASSERT_NE(ui_manager, nullptr);

  EXPECT_TRUE(ui_manager->IsUrlAllowlistedOrPendingForWebContents(
      malicious_url, /*entry=*/nullptr, web_contents(),
      /*allowlist_only=*/false, &threat_type));
  EXPECT_EQ(threat_type, SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  // Closing/dismissing the dialog view leaves the URL in AllowlistUrlSet while
  // the user stays on the page so that the red Omnibox warning icon stays
  // active.
  controller->CloseDialog(ui::ModalDialogWrapper::DismissalCause::UNKNOWN);

  EXPECT_TRUE(ui_manager->IsUrlAllowlistedOrPendingForWebContents(
      malicious_url, /*entry=*/nullptr, web_contents(),
      /*allowlist_only=*/false, &threat_type));
  EXPECT_EQ(threat_type, SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  // Destroying the controller (e.g. navigating away or closing tab) removes
  // current_suspicious_url_ from the allowlist set.
  web_contents()->RemoveUserData(
      SuspiciousSiteControllerAndroid::UserDataKey());

  EXPECT_FALSE(ui_manager->IsUrlAllowlistedOrPendingForWebContents(
      malicious_url, /*entry=*/nullptr, web_contents(),
      /*allowlist_only=*/false, &threat_type));
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       ShowDialog_ReplacesPreviousSuspiciousUrlInAllowlist) {
  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();
  window->get()->AddChild(web_contents()->GetNativeView());

  GURL url1("https://suspicious1.com");
  NavigateAndCommit(url1);
  SuspiciousSiteControllerAndroid* controller = MakeController();
  controller->ShowDialog();

  scoped_refptr<SafeBrowsingUIManager> ui_manager =
      g_browser_process->safe_browsing_service()->ui_manager();
  ASSERT_NE(ui_manager, nullptr);

  SBThreatType threat_type;
  EXPECT_TRUE(ui_manager->IsUrlAllowlistedOrPendingForWebContents(
      url1, /*entry=*/nullptr, web_contents(),
      /*allowlist_only=*/false, &threat_type));

  GURL url2("https://suspicious2.com");
  NavigateAndCommit(url2);
  SuspiciousSiteControllerAndroid* controller2 =
      MakeController(/*navigation_id=*/2);
  controller2->ShowDialog();

  // Old URL is removed from AllowlistUrlSet, and new URL is added.
  EXPECT_FALSE(ui_manager->IsUrlAllowlistedOrPendingForWebContents(
      url1, /*entry=*/nullptr, web_contents(),
      /*allowlist_only=*/false, &threat_type));
  EXPECT_TRUE(ui_manager->IsUrlAllowlistedOrPendingForWebContents(
      url2, /*entry=*/nullptr, web_contents(),
      /*allowlist_only=*/false, &threat_type));
}

TEST_F(SuspiciousSiteControllerAndroidTest, OnHelpCenterLinkClicked) {
  base::HistogramTester histogram_tester;
  MakeController();
  TestWebContentsDelegate delegate;
  web_contents()->SetDelegate(&delegate);

  SuspiciousSiteControllerAndroid::FromWebContents(web_contents())
      ->OnHelpCenterLinkClicked();

  EXPECT_EQ(delegate.opened_url(),
            GURL(chrome::kUnsafeSiteWarningHelpCenterURL));
  web_contents()->SetDelegate(nullptr);

  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kLearnMore,
      /*expected_bucket_count=*/1);
}

TEST_F(SuspiciousSiteControllerAndroidTest, HatsSurveyTriggeredOnGoBack) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kSuspiciousSiteWarningSurvey);

  auto* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  EXPECT_CALL(
      *mock_hats_service,
      LaunchSurveyForWebContents(
          kHatsSurveyTriggerSuspiciousSiteWarning, web_contents(),
          testing::Contains(testing::Pair("Did proceed", false)),
          testing::Contains(testing::Pair("User choice", "back_to_safety")),
          testing::_, testing::_,
          testing::Optional(std::string("LZD24fmuf0tK1KeaPYj0Z79hw2qC")),
          testing::_))
      .Times(1);

  SuspiciousSiteControllerAndroid* controller = MakeController();
  controller->HandleBackNavigation(
      SuspiciousSiteControllerAndroid::UserInteraction::kBackToSafetyButton);
}

TEST_F(SuspiciousSiteControllerAndroidTest, HatsSurveyTriggeredOnContinue) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kSuspiciousSiteWarningSurvey);

  auto* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  EXPECT_CALL(
      *mock_hats_service,
      LaunchSurveyForWebContents(
          kHatsSurveyTriggerSuspiciousSiteWarning, web_contents(),
          testing::Contains(testing::Pair("Did proceed", true)),
          testing::Contains(testing::Pair("User choice", "mark_as_safe")),
          testing::_, testing::_,
          testing::Optional(std::string("HguD8vrc50tK1KeaPYj0R37AzmWa")),
          testing::_))
      .Times(1);

  SuspiciousSiteControllerAndroid* controller = MakeController();
  controller->OnContinueButtonClicked();
}

TEST_F(SuspiciousSiteControllerAndroidTest, HatsSurveyTriggeredOnDismiss) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kSuspiciousSiteWarningSurvey);

  auto* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  EXPECT_CALL(
      *mock_hats_service,
      LaunchSurveyForWebContents(
          kHatsSurveyTriggerSuspiciousSiteWarning, web_contents(),
          testing::Contains(testing::Pair("Did proceed", true)),
          testing::Contains(testing::Pair("User choice", "dismiss")),
          testing::_, testing::_,
          testing::Optional(std::string("HguD8vrc50tK1KeaPYj0R37AzmWa")),
          testing::_))
      .Times(1);

  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();
  window->get()->AddChild(web_contents()->GetNativeView());

  SuspiciousSiteControllerAndroid* controller = MakeController();
  controller->ShowDialog();
  // Un-suspend controller state: in headless unit tests, ShowDialog() calls
  // Java showDialog() which triggers ACTIVITY_DESTROYED (due to null Activity
  // in testing WindowAndroid), setting state_ to DialogState::kSuspended.
  SetIsSuspended(controller, false);
  controller->CloseDialog(
      ui::ModalDialogWrapper::DismissalCause::TOUCH_OUTSIDE);
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       CloseDialog_TabSwitched_SuspendsWithoutSurvey) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kSuspiciousSiteWarningSurvey);

  auto* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  EXPECT_CALL(*mock_hats_service,
              LaunchSurveyForWebContents(testing::_, testing::_, testing::_,
                                         testing::_, testing::_, testing::_,
                                         testing::_, testing::_))
      .Times(0);

  SuspiciousSiteControllerAndroid* controller = MakeController();
  controller->CloseDialog(ui::ModalDialogWrapper::DismissalCause::TAB_SWITCHED);
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       FetchRepeatVisitCount_PopulatesRepeatVisitInSurvey) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kSuspiciousSiteWarningSurvey);

  HistoryServiceFactory::GetInstance()->SetTestingFactory(
      profile(), base::BindRepeating(&BuildTestHistoryService));

  history::HistoryService* history_service =
      HistoryServiceFactory::GetForProfile(profile(),
                                           ServiceAccessType::EXPLICIT_ACCESS);
  ASSERT_TRUE(history_service);

  GURL url("https://malicious.com");
  NavigateAndCommit(url);
  history_service->AddPage(url, base::Time::Now(), history::SOURCE_BROWSED);
  history_service->AddPage(url, base::Time::Now(), history::SOURCE_BROWSED);

  auto* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();
  window->get()->AddChild(web_contents()->GetNativeView());

  SuspiciousSiteControllerAndroid* controller = MakeController();
  controller->ShowDialog();
  // Un-suspend controller state: in headless unit tests, ShowDialog() calls
  // Java showDialog() which triggers ACTIVITY_DESTROYED (due to null Activity
  // in testing WindowAndroid), setting state_ to DialogState::kSuspended.
  SetIsSuspended(controller, false);

  history::BlockUntilHistoryProcessesPendingRequests(history_service);

  EXPECT_CALL(*mock_hats_service,
              LaunchSurveyForWebContents(
                  kHatsSurveyTriggerSuspiciousSiteWarning, web_contents(),
                  testing::Contains(testing::Pair("Repeat visit", true)),
                  testing::_, testing::_, testing::_, testing::_, testing::_))
      .Times(1);

  controller->CloseDialog(
      ui::ModalDialogWrapper::DismissalCause::TOUCH_OUTSIDE);
}

TEST_F(SuspiciousSiteControllerAndroidTest, CloseDialog_ManualNavigation) {
  base::HistogramTester histogram_tester;
  NavigateAndCommit(GURL("https://suspicious.com"));

  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();
  window->get()->AddChild(web_contents()->GetNativeView());

  SuspiciousSiteControllerAndroid* controller = MakeController();
  controller->ShowDialog();
  SetIsSuspended(controller, false);

  controller->CloseDialog(ui::ModalDialogWrapper::DismissalCause::NAVIGATE);

  // Manual navigation outcome is deferred until the new navigation commits so
  // persisted non-HTTP(S) or aborted navigations are not misattributed.
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kShown, 1);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kManualNavigation, 0);
  histogram_tester.ExpectTotalCount(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome", 0);

  NavigateAndCommit(GURL("https://other.com"));

  EXPECT_FALSE(
      SuspiciousSiteControllerAndroid::FromWebContents(web_contents()));
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kManualNavigation, 1);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
      SuspiciousSiteControllerAndroid::WarningOutcome::kAdhered, 1);
}

TEST_F(SuspiciousSiteControllerAndroidTest, CloseDialog_CloseTab) {
  base::HistogramTester histogram_tester;
  NavigateAndCommit(GURL("https://suspicious.com"));

  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();
  window->get()->AddChild(web_contents()->GetNativeView());

  SuspiciousSiteControllerAndroid* controller = MakeController();
  controller->ShowDialog();
  SetIsSuspended(controller, false);

  controller->CloseDialog(
      ui::ModalDialogWrapper::DismissalCause::WEB_CONTENTS_DESTROYED);

  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kShown, 1);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kCloseTab, 1);

  // WarningOutcome is logged on destruction of the controller.
  web_contents()->RemoveUserData(
      SuspiciousSiteControllerAndroid::UserDataKey());
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
      SuspiciousSiteControllerAndroid::WarningOutcome::kAdhered, 1);
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       CloseDialog_ThenOnContinueButtonClicked) {
  base::HistogramTester histogram_tester;
  GURL malicious_url("https://suspicious.com");
  NavigateAndCommit(malicious_url);

  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();
  window->get()->AddChild(web_contents()->GetNativeView());

  SuspiciousSiteControllerAndroid* controller = MakeController();
  controller->ShowDialog();
  SetIsSuspended(controller, false);

  // User dismisses dialog by clicking close button (ACTION_ON_CONTENT).
  controller->CloseDialog(
      ui::ModalDialogWrapper::DismissalCause::ACTION_ON_CONTENT);

  // Controller should still be active on WebContents.
  EXPECT_TRUE(SuspiciousSiteControllerAndroid::FromWebContents(web_contents()));

  HostContentSettingsMap* hcsm =
      HostContentSettingsMapFactory::GetForProfile(profile());
  ASSERT_TRUE(hcsm);
  EXPECT_FALSE(SuspiciousSiteWarningAllowlist(hcsm).IsSiteAllowedForHost(
      std::string(malicious_url.host())));

  // User opens Page Info and clicks "Mark as safe", which calls
  // OnContinueButtonClicked.
  controller->OnContinueButtonClicked();

  // Site should now be in the local allowlist.
  EXPECT_TRUE(SuspiciousSiteWarningAllowlist(hcsm).IsSiteAllowedForHost(
      std::string(malicious_url.host())));

  // Interaction and outcome metrics should be logged.
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kShown, 1);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kDismissed, 1);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kMarkAsSafe, 1);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
      SuspiciousSiteControllerAndroid::WarningOutcome::kBypassed, 1);

  // Controller should be deleted.
  EXPECT_FALSE(
      SuspiciousSiteControllerAndroid::FromWebContents(web_contents()));
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       CloseDialog_ThenHandleBackNavigation) {
  NavigateAndCommit(GURL("https://safe.com"));
  NavigateAndCommit(GURL("https://suspicious.com"));

  base::HistogramTester histogram_tester;

  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();
  window->get()->AddChild(web_contents()->GetNativeView());

  SuspiciousSiteControllerAndroid* controller = MakeController();
  controller->ShowDialog();
  SetIsSuspended(controller, false);

  // User dismisses dialog with close button.
  controller->CloseDialog(
      ui::ModalDialogWrapper::DismissalCause::ACTION_ON_CONTENT);

  EXPECT_TRUE(SuspiciousSiteControllerAndroid::FromWebContents(web_contents()));

  // User opens Page Info and clicks "Back to safety", which calls
  // HandleBackNavigation.
  controller->HandleBackNavigation(
      SuspiciousSiteControllerAndroid::UserInteraction::kBackToSafetyButton);

  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kShown, 1);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kDismissed, 1);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kBackToSafetyButton, 1);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
      SuspiciousSiteControllerAndroid::WarningOutcome::kAdhered, 1);

  EXPECT_EQ(web_contents()->GetController().GetPendingEntry()->GetURL(),
            GURL("https://safe.com"));
  EXPECT_FALSE(
      SuspiciousSiteControllerAndroid::FromWebContents(web_contents()));
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       OnVisibilityChanged_ReshowsDialogAfterTabHiddenAndShown) {
  NavigateAndCommit(GURL("https://suspicious.com"));

  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();
  window->get()->AddChild(web_contents()->GetNativeView());

  SuspiciousSiteControllerAndroid* controller = MakeController();
  SetNavigationCommitted(controller, true);
  controller->ShowDialog();
  SetIsSuspended(controller, false);

  // Tab is hidden (e.g. user clicks Learn More or switches tabs).
  web_contents()->WasHidden();
  EXPECT_TRUE(GetIsSuspended(controller));

  base::RunLoop run_loop;
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      run_loop.QuitClosure());

  // Tab is shown again (e.g. user navigates back to the tab).
  web_contents()->WasShown();

  // Dialog show is posted to UI thread; wait for callback.
  run_loop.Run();
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       SendsWarningShownCSBRROnShowDialog) {
  SetSafeBrowsingState(profile()->GetPrefs(),
                       SafeBrowsingState::ENHANCED_PROTECTION);
  NavigateAndCommit(GURL("https://suspicious.example.com/path"));

  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();
  window->get()->AddChild(web_contents()->GetNativeView());

  SuspiciousSiteControllerAndroid* controller = MakeController();
  SetNavigationCommitted(controller, true);
  controller->ShowDialog();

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

  // Subsequent ShowDialog() calls for the same warning should not send
  // duplicate CSBRR reports.
  controller->ShowDialog();
  EXPECT_EQ(details->size(), 1u);
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       DidFinishNavigation_ErrorPageClosesDialogAndTriggersSurvey) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kSuspiciousSiteWarningSurvey);
  base::HistogramTester histogram_tester;

  auto* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));
  EXPECT_CALL(
      *mock_hats_service,
      LaunchSurveyForWebContents(
          kHatsSurveyTriggerSuspiciousSiteWarning, web_contents(),
          testing::Contains(testing::Pair("Did proceed", false)),
          testing::AllOf(testing::Contains(
                             testing::Pair("User choice", "manual_navigation")),
                         testing::Contains(testing::Pair(
                             "Site origin", "https://malicious.com"))),
          testing::_, testing::_,
          testing::Optional(std::string("LZD24fmuf0tK1KeaPYj0Z79hw2qC")),
          testing::_))
      .Times(1);

  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();
  window->get()->AddChild(web_contents()->GetNativeView());

  NavigateAndCommit(GURL("https://malicious.com"));
  SuspiciousSiteControllerAndroid* controller = MakeController();
  controller->ShowDialog();
  SetIsSuspended(controller, false);

  // Navigate to a URL that fails and commits an error page.
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://unreachable.example.com"), web_contents());
  navigation->Fail(net::ERR_TIMED_OUT);
  navigation->CommitErrorPage();

  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kManualNavigation, 1);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
      SuspiciousSiteControllerAndroid::WarningOutcome::kAdhered, 1);
  EXPECT_FALSE(
      SuspiciousSiteControllerAndroid::FromWebContents(web_contents()));
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       SuppressesWarningOnCrossHostRedirect) {
  SetSafeBrowsingState(profile()->GetPrefs(),
                       SafeBrowsingState::ENHANCED_PROTECTION);
  base::HistogramTester histogram_tester;

  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();
  window->get()->AddChild(web_contents()->GetNativeView());

  bool shown = false;
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      base::BindOnce([](bool* shown) { *shown = true; }, &shown));

  const GURL flagged_url("https://suspicious.example.com/lure");
  const GURL clean_url("https://clean.example.com/landing");
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      flagged_url, web_contents());
  navigation->Start();

  SuspiciousSiteControllerAndroid* controller = MakeController(
      navigation->GetNavigationHandle()->GetNavigationId(), flagged_url);
  ASSERT_NE(controller, nullptr);

  navigation->Redirect(clean_url);
  navigation->Commit();

  EXPECT_FALSE(shown);
  EXPECT_FALSE(
      SuspiciousSiteControllerAndroid::FromWebContents(web_contents()));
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

TEST_F(SuspiciousSiteControllerAndroidTest,
       ShowsWarningOnSameHostSchemeRedirect) {
  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();
  window->get()->AddChild(web_contents()->GetNativeView());

  bool shown = false;
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      base::BindOnce([](bool* shown) { *shown = true; }, &shown));

  const GURL flagged_url("http://suspicious.example.com/lure");
  const GURL upgraded_url("https://suspicious.example.com/landing");
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      flagged_url, web_contents());
  navigation->Start();

  SuspiciousSiteControllerAndroid* controller = MakeController(
      navigation->GetNavigationHandle()->GetNavigationId(), flagged_url);
  ASSERT_NE(controller, nullptr);

  navigation->Redirect(upgraded_url);
  navigation->Commit();

  EXPECT_TRUE(shown);
  EXPECT_TRUE(SuspiciousSiteControllerAndroid::FromWebContents(web_contents()));

  SBThreatType threat_type = SBThreatType::SB_THREAT_TYPE_SAFE;
  EXPECT_TRUE(test_ui_manager()->IsUrlAllowlistedOrPendingForWebContents(
      upgraded_url, web_contents()->GetController().GetLastCommittedEntry(),
      web_contents(), /*allowlist_only=*/false, &threat_type));
  EXPECT_EQ(threat_type, SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       SuppressesWarningOnCrossHostRedirectPostCommitAsyncVerdict) {
  SetSafeBrowsingState(profile()->GetPrefs(),
                       SafeBrowsingState::ENHANCED_PROTECTION);
  AsyncCheckTracker::CreateForWebContents(web_contents(), test_ui_manager());
  base::HistogramTester histogram_tester;

  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();
  window->get()->AddChild(web_contents()->GetNativeView());

  bool shown = false;
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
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

  SuspiciousSiteControllerAndroid* controller =
      MakeController(navigation_id, flagged_url);
  EXPECT_EQ(controller, nullptr);
  EXPECT_FALSE(shown);
  EXPECT_FALSE(
      SuspiciousSiteControllerAndroid::FromWebContents(web_contents()));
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

TEST_F(SuspiciousSiteControllerAndroidTest,
       ShowsWarningOnCleanToFlaggedCrossHostRedirect) {
  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();
  window->get()->AddChild(web_contents()->GetNativeView());

  bool shown = false;
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      base::BindOnce([](bool* shown) { *shown = true; }, &shown));

  const GURL clean_url("https://clean.example.com/start");
  const GURL flagged_url("https://suspicious.example.com/landing");
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      clean_url, web_contents());
  navigation->Start();
  navigation->Redirect(flagged_url);

  SuspiciousSiteControllerAndroid* controller = MakeController(
      navigation->GetNavigationHandle()->GetNavigationId(), flagged_url);
  ASSERT_NE(controller, nullptr);

  navigation->Commit();

  EXPECT_TRUE(shown);
  EXPECT_TRUE(SuspiciousSiteControllerAndroid::FromWebContents(web_contents()));

  SBThreatType threat_type = SBThreatType::SB_THREAT_TYPE_SAFE;
  EXPECT_TRUE(test_ui_manager()->IsUrlAllowlistedOrPendingForWebContents(
      flagged_url, web_contents()->GetController().GetLastCommittedEntry(),
      web_contents(), /*allowlist_only=*/false, &threat_type));
  EXPECT_EQ(threat_type, SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       ShowForWebContents_OlderNavigationDoesNotReplaceNewerController) {
  AsyncCheckTracker::CreateForWebContents(web_contents(), test_ui_manager());

  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();
  window->get()->AddChild(web_contents()->GetNativeView());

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
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      base::BindOnce([](int* count) { (*count)++; }, &shown_count));

  SuspiciousSiteControllerAndroid* controller =
      MakeController(nav_id_2, second_url);
  ASSERT_NE(controller, nullptr);
  EXPECT_EQ(shown_count, 1);

  controller->CloseDialog(
      ui::ModalDialogWrapper::DismissalCause::TOUCH_OUTSIDE);

  // A late verdict for the older retained navigation must not replace or
  // re-open the controller for the newer navigation.
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      base::BindOnce([](int* count) { (*count)++; }, &shown_count));
  SuspiciousSiteControllerAndroid* after_stale_verdict =
      MakeController(nav_id_1, first_url);
  EXPECT_EQ(after_stale_verdict, controller);
  EXPECT_EQ(shown_count, 1);
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       AsyncCheckCompletionAfterDialogShownDoesNotReopenDialog) {
  AsyncCheckTracker::CreateForWebContents(web_contents(), test_ui_manager());
  AsyncCheckTracker* tracker =
      AsyncCheckTracker::FromWebContents(web_contents());

  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();
  window->get()->AddChild(web_contents()->GetNativeView());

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
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      base::BindOnce([](int* count) { (*count)++; }, &shown_count));

  // Reverse ordering: retained `nav_1` finishes suspicious first and displays
  // the modal dialog while `nav_2`'s check is still in flight.
  SuspiciousSiteControllerAndroid* controller =
      MakeController(nav_id_1, first_url);
  ASSERT_NE(controller, nullptr);
  EXPECT_EQ(shown_count, 1);
  EXPECT_FALSE(IsObservingAsyncCheckTracker(controller));

  // Un-suspend controller state (headless unit tests trigger ACTIVITY_DESTROYED
  // when showing the dialog on a testing WindowAndroid).
  SetIsSuspended(controller, false);

  // Subsequent completion for `nav_2` must not recreate an open dialog.
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      base::BindOnce([](int* count) { (*count)++; }, &shown_count));
  CompleteAsyncCheck(tracker, nav_id_2);
  EXPECT_EQ(shown_count, 1);

  // Dismissing via TOUCH_OUTSIDE and receiving a subsequent tracker completion
  // must not re-open the dismissed dialog.
  controller->CloseDialog(
      ui::ModalDialogWrapper::DismissalCause::TOUCH_OUTSIDE);
  TransferUrlChecker(tracker, nav_id_2);
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      base::BindOnce([](int* count) { (*count)++; }, &shown_count));
  CompleteAsyncCheck(tracker, nav_id_2);
  EXPECT_EQ(shown_count, 1);
}

TEST_F(
    SuspiciousSiteControllerAndroidTest,
    ShowForWebContents_NewerCommittedNavigationDoesNotReplaceActiveOrDismissedController) {
  AsyncCheckTracker::CreateForWebContents(web_contents(), test_ui_manager());

  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();
  window->get()->AddChild(web_contents()->GetNativeView());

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
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      base::BindOnce([](int* count) { (*count)++; }, &shown_count));

  // Reverse ordering: retained `nav_1` finishes suspicious first and displays
  // the modal dialog on the already-committed `nav_2` page.
  SuspiciousSiteControllerAndroid* controller =
      MakeController(nav_id_1, first_url);
  ASSERT_NE(controller, nullptr);
  EXPECT_EQ(shown_count, 1);
  EXPECT_TRUE(HasShown(controller));

  // Un-suspend controller state (headless unit tests trigger ACTIVITY_DESTROYED
  // when showing the dialog on a testing WindowAndroid).
  SetIsSuspended(controller, false);

  // A subsequent suspicious verdict for the already-committed `nav_2` must not
  // tear down the active controller or recreate the dialog.
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      base::BindOnce([](int* count) { (*count)++; }, &shown_count));
  SuspiciousSiteControllerAndroid* after_active_verdict =
      MakeController(nav_id_2, second_url);
  EXPECT_EQ(after_active_verdict, controller);
  EXPECT_EQ(shown_count, 1);

  // Dismissing via TOUCH_OUTSIDE and receiving `nav_2`'s verdict must not
  // replace the controller or re-open the dialog.
  controller->CloseDialog(
      ui::ModalDialogWrapper::DismissalCause::TOUCH_OUTSIDE);
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      base::BindOnce([](int* count) { (*count)++; }, &shown_count));
  SuspiciousSiteControllerAndroid* after_dismissed_verdict =
      MakeController(nav_id_2, second_url);
  EXPECT_EQ(after_dismissed_verdict, controller);
  EXPECT_EQ(shown_count, 1);

  // An uncommitted newer navigation (`nav_3`) is staged on the existing
  // controller and promoted so its warning displays once `nav_3` commits.
  const GURL third_url("https://suspicious.example.com/third");
  auto nav_3 = content::NavigationSimulator::CreateRendererInitiated(
      third_url, main_rfh());
  nav_3->Start();
  const int64_t nav_id_3 = nav_3->GetNavigationHandle()->GetNavigationId();

  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      base::BindOnce([](int* count) { (*count)++; }, &shown_count));
  SuspiciousSiteControllerAndroid* pending_controller =
      MakeController(nav_id_3, third_url);
  ASSERT_EQ(pending_controller, controller);
  EXPECT_TRUE(controller->HasPendingResourceForTesting());
  EXPECT_EQ(shown_count, 1);

  nav_3->Commit();
  EXPECT_EQ(shown_count, 2);
  SuspiciousSiteControllerAndroid* promoted_controller =
      SuspiciousSiteControllerAndroid::FromWebContents(web_contents());
  ASSERT_NE(promoted_controller, nullptr);
  EXPECT_TRUE(HasShown(promoted_controller));
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       VisibilityResumeTaskDoesNotRecreateDialogAlreadyShownByAsyncCheck) {
  AsyncCheckTracker::CreateForWebContents(web_contents(), test_ui_manager());
  AsyncCheckTracker* tracker =
      AsyncCheckTracker::FromWebContents(web_contents());

  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();
  window->get()->AddChild(web_contents()->GetNativeView());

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

  // Defer the retained warning while the tab is hidden.
  web_contents()->WasHidden();

  int shown_count = 0;
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      base::BindOnce([](int* count) { (*count)++; }, &shown_count));
  SuspiciousSiteControllerAndroid* controller =
      MakeController(nav_id_1, first_url);
  ASSERT_NE(controller, nullptr);
  EXPECT_EQ(shown_count, 0);
  EXPECT_FALSE(HasShown(controller));
  EXPECT_TRUE(GetIsSuspended(controller));
  EXPECT_TRUE(IsObservingAsyncCheckTracker(controller));

  // Becoming visible posts a MaybeShowDialog() task while still suspended.
  web_contents()->WasShown();

  // If `nav_2`'s async check completes before the posted task runs, it displays
  // the dialog first and stops observing AsyncCheckTracker.
  CompleteAsyncCheck(tracker, nav_id_2);
  EXPECT_EQ(shown_count, 1);
  EXPECT_TRUE(HasShown(controller));
  EXPECT_FALSE(IsObservingAsyncCheckTracker(controller));

  // Un-suspend controller state (headless unit tests trigger ACTIVITY_DESTROYED
  // when showing the dialog on a testing WindowAndroid).
  SetIsSuspended(controller, false);

  // Flushing the already-queued visibility task must not recreate the dialog.
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      base::BindOnce([](int* count) { (*count)++; }, &shown_count));
  base::RunLoop run_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_EQ(shown_count, 1);
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       KeepWarningOnSameOriginBlobNavigationAfterNavigateDismissal) {
  base::HistogramTester histogram_tester;
  const GURL suspicious_url("https://suspicious.com/page");
  const GURL blob_url("blob:https://suspicious.com/1234-5678");

  SuspiciousSiteControllerAndroid* controller =
      AttachWindowAndCommitFlaggedNavigation(suspicious_url);
  ASSERT_NE(controller, nullptr);

  // Simulate TabModalLifetimeHandler dismissing the dialog on navigation start.
  controller->CloseDialog(ui::ModalDialogWrapper::DismissalCause::NAVIGATE);
  EXPECT_EQ(SuspiciousSiteControllerAndroid::FromWebContents(web_contents()),
            controller);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kManualNavigation, 0);

  bool reshown = false;
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      base::BindOnce([](bool* reshown) { *reshown = true; }, &reshown));

  content::NavigationSimulator::CreateRendererInitiated(
      blob_url, web_contents()->GetPrimaryMainFrame())
      ->Commit();

  EXPECT_TRUE(reshown);
  EXPECT_EQ(SuspiciousSiteControllerAndroid::FromWebContents(web_contents()),
            controller);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kManualNavigation, 0);
  histogram_tester.ExpectTotalCount(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome", 0);

  EXPECT_EQ(chrome_security_state::GetMaliciousContentStatus(web_contents()),
            security_state::MALICIOUS_CONTENT_STATUS_WARNABLE_SUSPICIOUS_SITE);

  // Marking the site as safe while on the blob URL allowlists the suspicious
  // host and cleans up the pending allowlist entry.
  controller->OnContinueButtonClicked();
  HostContentSettingsMap* hcsm =
      HostContentSettingsMapFactory::GetForProfile(profile());
  EXPECT_TRUE(SuspiciousSiteWarningAllowlist(hcsm).IsSiteAllowedForHost(
      "suspicious.com"));
  EXPECT_FALSE(
      SuspiciousSiteControllerAndroid::FromWebContents(web_contents()));
  EXPECT_EQ(chrome_security_state::GetMaliciousContentStatus(web_contents()),
            security_state::MALICIOUS_CONTENT_STATUS_NONE);
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       KeepWarningOnOpaqueOriginWithMatchingPrecursor) {
  base::HistogramTester histogram_tester;
  const GURL suspicious_url("https://suspicious.com/page");

  SuspiciousSiteControllerAndroid* controller =
      AttachWindowAndCommitFlaggedNavigation(suspicious_url);
  ASSERT_NE(controller, nullptr);

  controller->CloseDialog(ui::ModalDialogWrapper::DismissalCause::NAVIGATE);

  bool reshown = false;
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      base::BindOnce([](bool* reshown) { *reshown = true; }, &reshown));

  auto sandboxed_blob_nav =
      content::NavigationSimulator::CreateRendererInitiated(
          GURL("blob:https://suspicious.com/1234-5678"),
          web_contents()->GetPrimaryMainFrame());
  auto response_headers =
      base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK");
  response_headers->SetHeader("Content-Security-Policy", "sandbox");
  sandboxed_blob_nav->SetResponseHeaders(response_headers);
  sandboxed_blob_nav->Commit();

  ASSERT_TRUE(web_contents()->GetLastCommittedURL().SchemeIsBlob());

  const url::Origin& committed_origin =
      web_contents()->GetPrimaryMainFrame()->GetLastCommittedOrigin();
  ASSERT_TRUE(committed_origin.opaque());
  ASSERT_EQ(committed_origin.GetTupleOrPrecursorTupleIfOpaque().host(),
            "suspicious.com");

  EXPECT_TRUE(reshown);
  EXPECT_EQ(SuspiciousSiteControllerAndroid::FromWebContents(web_contents()),
            controller);
  EXPECT_EQ(chrome_security_state::GetMaliciousContentStatus(web_contents()),
            security_state::MALICIOUS_CONTENT_STATUS_WARNABLE_SUSPICIOUS_SITE);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kManualNavigation, 0);
  histogram_tester.ExpectTotalCount(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome", 0);
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       SameDocumentNavigationRestoresDialogAfterAbortedNavigation) {
  base::HistogramTester histogram_tester;
  const GURL suspicious_url("https://suspicious.com/page");

  SuspiciousSiteControllerAndroid* controller =
      AttachWindowAndCommitFlaggedNavigation(suspicious_url);
  ASSERT_NE(controller, nullptr);

  controller->CloseDialog(ui::ModalDialogWrapper::DismissalCause::NAVIGATE);

  base::test::TestFuture<void> reshown_future;
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      reshown_future.GetCallback());

  content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://suspicious.com/page#section"),
      web_contents()->GetPrimaryMainFrame())
      ->CommitSameDocument();

  EXPECT_FALSE(reshown_future.IsReady());
  EXPECT_TRUE(reshown_future.Wait());
  EXPECT_EQ(SuspiciousSiteControllerAndroid::FromWebContents(web_contents()),
            controller);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kManualNavigation, 0);
  histogram_tester.ExpectTotalCount(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome", 0);
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       WebContentsDestroyedDuringInFlightNavigationLogsCloseTabAndAdhered) {
  base::HistogramTester histogram_tester;
  const GURL suspicious_url("https://suspicious.com/page");

  SuspiciousSiteControllerAndroid* controller =
      AttachWindowAndCommitFlaggedNavigation(suspicious_url);
  ASSERT_NE(controller, nullptr);

  controller->CloseDialog(ui::ModalDialogWrapper::DismissalCause::NAVIGATE);

  auto in_flight_nav = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://other.com/"), web_contents());
  in_flight_nav->Start();

  bool reshown = false;
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      base::BindOnce([](bool* reshown) { *reshown = true; }, &reshown));

  // Closing the tab while the navigation is in flight must not attempt to
  // re-show the dialog during teardown and should log kCloseTab / kAdhered.
  DeleteContents();

  EXPECT_FALSE(reshown);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kCloseTab, 1);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kManualNavigation, 0);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
      SuspiciousSiteControllerAndroid::WarningOutcome::kAdhered, 1);
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       SupersededNavigationPreservesManualNavigationOutcome) {
  base::HistogramTester histogram_tester;
  const GURL suspicious_url("https://suspicious.com/page");

  SuspiciousSiteControllerAndroid* controller =
      AttachWindowAndCommitFlaggedNavigation(suspicious_url);
  ASSERT_NE(controller, nullptr);

  controller->CloseDialog(ui::ModalDialogWrapper::DismissalCause::NAVIGATE);

  auto nav_a = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://other1.com/"), web_contents());
  nav_a->Start();

  // Hide the tab so an aborted navigation would not immediately re-show the
  // dialog, then supersede nav_a with nav_b.
  web_contents()->WasHidden();
  auto nav_b = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://other2.com/"), web_contents());
  nav_b->Start();
  {
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }
  nav_b->Commit();

  ExpectControllerTornDownWithManualNavigation(histogram_tester);
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       DoesNotPersistBeforeFlaggedNavigationCommits) {
  const GURL existing_url("https://suspicious.com/safe");
  const GURL flagged_url("https://suspicious.com/flagged");

  NavigateAndCommit(existing_url);

  auto flagged_nav = content::NavigationSimulator::CreateBrowserInitiated(
      flagged_url, web_contents());
  flagged_nav->Start();

  SuspiciousSiteControllerAndroid* controller = MakeController(
      flagged_nav->GetNavigationHandle()->GetNavigationId(), flagged_url);
  ASSERT_NE(controller, nullptr);

  content::NavigationSimulator::CreateRendererInitiated(
      GURL("about:blank"), web_contents()->GetPrimaryMainFrame())
      ->Commit();

  EXPECT_FALSE(
      SuspiciousSiteControllerAndroid::FromWebContents(web_contents()));
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       MaybeShowDialogDeferredWhileDismissedByNavigation) {
  base::HistogramTester histogram_tester;
  const GURL suspicious_url("https://suspicious.com/page");

  SuspiciousSiteControllerAndroid* controller =
      AttachWindowAndCommitFlaggedNavigation(suspicious_url);
  ASSERT_NE(controller, nullptr);

  controller->CloseDialog(ui::ModalDialogWrapper::DismissalCause::NAVIGATE);

  auto in_flight_nav = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://other.com/"), web_contents());
  in_flight_nav->Start();

  base::test::TestFuture<void> reshown_future;
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      reshown_future.GetCallback());

  // Visibility changes and async check completions must not re-show the dialog
  // while the navigation that dismissed it is still in flight.
  web_contents()->WasHidden();
  web_contents()->WasShown();
  {
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }
  controller->OnAsyncSafeBrowsingCheckCompleted();
  EXPECT_FALSE(reshown_future.IsReady());

  // Once the navigation aborts, the posted restoration task shows the dialog
  // asynchronously without recording a manual navigation outcome.
  in_flight_nav->Fail(net::ERR_ABORTED);
  EXPECT_FALSE(reshown_future.IsReady());
  EXPECT_TRUE(reshown_future.Wait());
  EXPECT_EQ(SuspiciousSiteControllerAndroid::FromWebContents(web_contents()),
            controller);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kManualNavigation, 0);
  histogram_tester.ExpectTotalCount(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome", 0);
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       CrossHostRedirectFollowedByBlobSuppressesWarning) {
  AsyncCheckTracker::CreateForWebContents(web_contents(), test_ui_manager());
  const GURL initial_url("https://initial.com/start");
  const GURL redirect_url("https://redirect.com/landing");
  const GURL blob_url("blob:https://redirect.com/1234-5678");

  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();
  window->get()->AddChild(web_contents()->GetNativeView());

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
      SuspiciousSiteControllerAndroid::FromWebContents(web_contents()));
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       PostCommitErrorDocumentBeforeVerdictRemovesController) {
  AsyncCheckTracker::CreateForWebContents(web_contents(), test_ui_manager());
  AttachWindow();
  const GURL suspicious_url("https://suspicious.com/page");

  bool shown = false;
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      base::BindOnce([](bool* shown) { *shown = true; }, &shown));

  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      suspicious_url, web_contents());
  navigation->Start();
  const int64_t navigation_id =
      navigation->GetNavigationHandle()->GetNavigationId();
  navigation->Fail(net::ERR_CONNECTION_REFUSED);
  navigation->CommitErrorPage();

  EXPECT_EQ(MakeController(navigation_id, suspicious_url), nullptr);
  EXPECT_FALSE(shown);
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       EmptyReferrerNotOverwrittenOnBlobReshow) {
  VerifyReferrerPreservedAcrossBlobReshow(/*initial_referrer=*/GURL(),
                                          /*expected_referrer_origin=*/"");
}

TEST_F(SuspiciousSiteControllerAndroidTest, KillSwitchDisablesPersistence) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      kSuspiciousSiteWarningPersistOnNonHttpNavigation);

  base::HistogramTester histogram_tester;
  const GURL suspicious_url("https://suspicious.com/page");
  const GURL blob_url("blob:https://suspicious.com/1234-5678");

  SuspiciousSiteControllerAndroid* controller =
      AttachWindowAndCommitFlaggedNavigation(suspicious_url);
  ASSERT_NE(controller, nullptr);

  // With the kill switch disabled, CloseDialog(NAVIGATE) records
  // kManualNavigation immediately rather than deferring until commit, and a
  // same-origin blob: commit tears down the controller.
  controller->CloseDialog(ui::ModalDialogWrapper::DismissalCause::NAVIGATE);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kManualNavigation, 1);

  content::NavigationSimulator::CreateRendererInitiated(
      blob_url, web_contents()->GetPrimaryMainFrame())
      ->Commit();

  ExpectControllerTornDownWithManualNavigation(histogram_tester);
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       DuplicateVerdictForCommittedNavigationDoesNotRecreateController) {
  base::HistogramTester histogram_tester;
  const GURL suspicious_url("https://suspicious.com/page");
  const GURL blob_url("blob:https://suspicious.com/1234-5678");

  AttachWindow();

  // 1. Already-shown navigation keeps the existing controller on a duplicate
  // same-navigation, same-host verdict.
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      suspicious_url, web_contents());
  navigation->Start();
  const int64_t nav_id = navigation->GetNavigationHandle()->GetNavigationId();
  SuspiciousSiteControllerAndroid* controller =
      MakeController(nav_id, suspicious_url);
  ASSERT_NE(controller, nullptr);
  navigation->Commit();
  ASSERT_TRUE(HasShown(controller));

  EXPECT_EQ(MakeController(nav_id, suspicious_url), controller);
  histogram_tester.ExpectTotalCount(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome", 0);

  // 2. Hidden committed navigation on a persisted blob: also keeps the existing
  // controller (preserving `flagged_document_`) on a duplicate verdict.
  web_contents()->WasHidden();
  auto hidden_nav = content::NavigationSimulator::CreateBrowserInitiated(
      suspicious_url, web_contents());
  hidden_nav->Start();
  const int64_t hidden_nav_id =
      hidden_nav->GetNavigationHandle()->GetNavigationId();
  SuspiciousSiteControllerAndroid* hidden_controller =
      MakeController(hidden_nav_id, suspicious_url);
  ASSERT_NE(hidden_controller, nullptr);
  hidden_nav->Commit();
  ASSERT_FALSE(HasShown(hidden_controller));

  content::NavigationSimulator::CreateRendererInitiated(
      blob_url, web_contents()->GetPrimaryMainFrame())
      ->Commit();
  EXPECT_EQ(MakeController(hidden_nav_id, suspicious_url), hidden_controller);
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       DismissedWarningStaysAttachedWithoutReshowingOnBlob) {
  const GURL suspicious_url("https://suspicious.com/page");
  const GURL blob_url("blob:https://suspicious.com/1234-5678");

  SuspiciousSiteControllerAndroid* controller =
      AttachWindowAndCommitFlaggedNavigation(suspicious_url);
  ASSERT_NE(controller, nullptr);

  controller->CloseDialog(
      ui::ModalDialogWrapper::DismissalCause::TOUCH_OUTSIDE);

  bool reshown = false;
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      base::BindOnce([](bool* reshown) { *reshown = true; }, &reshown));

  // Visibility transitions and same-origin blob: commits must not re-show a
  // user-dismissed dialog, even after queued tasks run.
  web_contents()->WasHidden();
  web_contents()->WasShown();
  content::NavigationSimulator::CreateRendererInitiated(
      blob_url, web_contents()->GetPrimaryMainFrame())
      ->Commit();
  {
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  EXPECT_EQ(SuspiciousSiteControllerAndroid::FromWebContents(web_contents()),
            controller);
  EXPECT_FALSE(reshown);
  EXPECT_EQ(chrome_security_state::GetMaliciousContentStatus(web_contents()),
            security_state::MALICIOUS_CONTENT_STATUS_WARNABLE_SUSPICIOUS_SITE);
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       CrossHostBlobTearsDownActiveController) {
  base::HistogramTester histogram_tester;
  ASSERT_NE(AttachWindowAndCommitFlaggedNavigation(
                GURL("https://suspicious.com/page")),
            nullptr);

  content::NavigationSimulator::CreateRendererInitiated(
      GURL("blob:https://other.com/1234-5678"),
      web_contents()->GetPrimaryMainFrame())
      ->Commit();

  ExpectControllerTornDownWithManualNavigation(histogram_tester);
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       NonHttpErrorDocumentTearsDownActiveController) {
  base::HistogramTester histogram_tester;
  ASSERT_NE(AttachWindowAndCommitFlaggedNavigation(
                GURL("https://suspicious.com/page")),
            nullptr);

  auto failed_blob = content::NavigationSimulator::CreateRendererInitiated(
      GURL("blob:https://suspicious.com/1234-5678"),
      web_contents()->GetPrimaryMainFrame());
  failed_blob->Fail(net::ERR_FILE_NOT_FOUND);
  failed_blob->CommitErrorPage();

  ExpectControllerTornDownWithManualNavigation(histogram_tester);
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       BrowserInitiatedDataUrlTearsDownActiveController) {
  base::HistogramTester histogram_tester;
  ASSERT_NE(AttachWindowAndCommitFlaggedNavigation(
                GURL("https://suspicious.com/page")),
            nullptr);

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("data:text/html,safe"));

  ExpectControllerTornDownWithManualNavigation(histogram_tester);
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       NonEmptyReferrerPreservedAcrossBlobReshow) {
  VerifyReferrerPreservedAcrossBlobReshow(
      GURL("https://referrer.com/from"),
      /*expected_referrer_origin=*/"https://referrer.com");
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       FastBlobNavigationBeforeVerdictKeepsReferrerEmpty) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kSuspiciousSiteWarningSurvey);
  AsyncCheckTracker::CreateForWebContents(web_contents(), test_ui_manager());

  auto* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  AttachWindow();

  const GURL suspicious_url("https://suspicious.com/page");
  const GURL blob_url("blob:https://suspicious.com/1234-5678");

  // Direct visit to the flagged URL (empty referrer), followed by a same-origin
  // blob: commit before ShowForWebContents() runs.
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      suspicious_url, web_contents());
  navigation->Start();
  const int64_t flagged_nav_id =
      navigation->GetNavigationHandle()->GetNavigationId();
  navigation->Commit();

  auto blob_nav = content::NavigationSimulator::CreateRendererInitiated(
      blob_url, web_contents()->GetPrimaryMainFrame());
  blob_nav->SetReferrer(blink::mojom::Referrer::New(
      suspicious_url, network::mojom::ReferrerPolicy::kDefault));
  blob_nav->Commit();

  SuspiciousSiteControllerAndroid* controller =
      MakeController(flagged_nav_id, suspicious_url);
  ASSERT_NE(controller, nullptr);
  ASSERT_TRUE(HasShown(controller));
  SetIsSuspended(controller, false);

  EXPECT_CALL(
      *mock_hats_service,
      LaunchSurveyForWebContents(
          kHatsSurveyTriggerSuspiciousSiteWarning, web_contents(), testing::_,
          testing::Contains(testing::Pair("Referrer origin", "")), testing::_,
          testing::_, testing::_, testing::_))
      .Times(1);

  controller->CloseDialog(
      ui::ModalDialogWrapper::DismissalCause::TOUCH_OUTSIDE);
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       FirstShowOnPersistedBlobPopulatesCsbrrPageAndReferrerUrls) {
  SetSafeBrowsingState(profile()->GetPrefs(),
                       SafeBrowsingState::ENHANCED_PROTECTION);
  const GURL referrer_url("https://referrer.com/from");
  const GURL suspicious_url("https://suspicious.com/page");
  const GURL blob_url("blob:https://suspicious.com/1234-5678");

  AttachWindow();

  // Hide the tab so the flagged page commits and captures its original referrer
  // without showing the dialog yet.
  web_contents()->WasHidden();
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      suspicious_url, web_contents());
  navigation->SetReferrer(blink::mojom::Referrer::New(
      referrer_url, network::mojom::ReferrerPolicy::kDefault));
  navigation->Start();
  SuspiciousSiteControllerAndroid* controller = MakeController(
      navigation->GetNavigationHandle()->GetNavigationId(), suspicious_url);
  ASSERT_NE(controller, nullptr);
  navigation->Commit();
  ASSERT_FALSE(HasShown(controller));

  // Commit a same-origin blob: whose NavigationEntry referrer is
  // `suspicious_url`, then show the tab so ShowDialog() runs for the first time
  // while on the blob: entry.
  auto blob_nav = content::NavigationSimulator::CreateRendererInitiated(
      blob_url, web_contents()->GetPrimaryMainFrame());
  blob_nav->SetReferrer(blink::mojom::Referrer::New(
      suspicious_url, network::mojom::ReferrerPolicy::kDefault));
  blob_nav->Commit();
  ASSERT_FALSE(HasShown(controller));

  base::test::TestFuture<void> shown_future;
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      shown_future.GetCallback());
  web_contents()->WasShown();
  ASSERT_TRUE(shown_future.Wait());

  std::list<std::string>* details = test_ui_manager()->GetThreatDetails();
  ASSERT_EQ(details->size(), 1u);
  ClientSafeBrowsingReportRequest report;
  ASSERT_TRUE(report.ParseFromString(details->front()));
  EXPECT_EQ(report.url(), suspicious_url.spec());
  EXPECT_EQ(report.page_url(), suspicious_url.spec());
  EXPECT_EQ(report.referrer_url(), "https://referrer.com/");
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       ViewSourceFilesystemDoesNotPersistWarning) {
  const GURL suspicious_url("https://suspicious.com/page");
  const GURL view_source_fs_url(
      "view-source:filesystem:https://suspicious.com/temporary/a.html");

  ASSERT_NE(AttachWindowAndCommitFlaggedNavigation(suspicious_url), nullptr);

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), view_source_fs_url);
  ASSERT_TRUE(web_contents()
                  ->GetController()
                  .GetLastCommittedEntry()
                  ->IsViewSourceMode());
  ASSERT_EQ(web_contents()
                ->GetPrimaryMainFrame()
                ->GetLastCommittedOrigin()
                .GetTupleOrPrecursorTupleIfOpaque()
                .host(),
            "suspicious.com");
  EXPECT_FALSE(
      SuspiciousSiteControllerAndroid::FromWebContents(web_contents()));
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       TabHideBeforeCloseDialogAccumulatesVisibleTime) {
  SuspiciousSiteControllerAndroid* controller =
      AttachWindowAndCommitFlaggedNavigation(
          GURL("https://suspicious.com/page"));
  ASSERT_NE(controller, nullptr);

  SetDialogShownTime(controller, base::TimeTicks::Now() - base::Seconds(5));

  // On Android tab switches, OnVisibilityChanged(HIDDEN) runs synchronously
  // before CloseDialog(TAB_SWITCHED); visible time must be accumulated once.
  web_contents()->WasHidden();
  EXPECT_TRUE(GetIsSuspended(controller));
  controller->CloseDialog(ui::ModalDialogWrapper::DismissalCause::TAB_SWITCHED);

  EXPECT_GE(GetAccumulatedVisibleTime(controller), base::Seconds(5));
  EXPECT_LT(GetAccumulatedVisibleTime(controller), base::Seconds(10));
}

TEST_F(
    SuspiciousSiteControllerAndroidTest,
    SupersededSameOriginHttpNavigationClearsCsbrrReferrerAndSkipsFlaggedDocument) {
  SetSafeBrowsingState(profile()->GetPrefs(),
                       SafeBrowsingState::ENHANCED_PROTECTION);
  AsyncCheckTracker::CreateForWebContents(web_contents(), test_ui_manager());
  AttachWindow();

  const GURL flagged_url("https://suspicious.com/flagged");
  const GURL second_url("https://suspicious.com/clean");

  auto first_nav = content::NavigationSimulator::CreateBrowserInitiated(
      flagged_url, web_contents());
  first_nav->Start();
  const int64_t flagged_nav_id =
      first_nav->GetNavigationHandle()->GetNavigationId();
  first_nav->Commit();

  auto second_nav = content::NavigationSimulator::CreateRendererInitiated(
      second_url, web_contents()->GetPrimaryMainFrame());
  second_nav->SetReferrer(blink::mojom::Referrer::New(
      flagged_url, network::mojom::ReferrerPolicy::kDefault));
  second_nav->Commit();

  SuspiciousSiteControllerAndroid* controller =
      MakeController(flagged_nav_id, flagged_url);
  ASSERT_NE(controller, nullptr);
  ASSERT_TRUE(HasShown(controller));
  EXPECT_FALSE(HasFlaggedDocument(controller));

  std::list<std::string>* details = test_ui_manager()->GetThreatDetails();
  ASSERT_EQ(details->size(), 1u);
  ClientSafeBrowsingReportRequest report;
  ASSERT_TRUE(report.ParseFromString(details->front()));
  EXPECT_EQ(report.url(), flagged_url.spec());
  EXPECT_EQ(report.page_url(), flagged_url.spec());
  EXPECT_TRUE(report.referrer_url().empty());
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       StalledPendingFlaggedNavigationDoesNotDropActiveWarning) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kSuspiciousSiteWarningSurvey);
  auto* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  base::HistogramTester histogram_tester;
  const GURL first_url("https://suspicious.com/p1");
  const GURL stalled_url("https://suspicious.com/p2");
  const GURL blob_url("blob:https://suspicious.com/1234-5678");
  const GURL next_url("https://suspicious.com/p4");
  const GURL error_url("https://suspicious.com/p5");
  const GURL redirect_flagged_url("https://suspicious.com/redirect");
  const GURL clean_dest_url("https://clean.com/landing");

  SuspiciousSiteControllerAndroid* controller =
      AttachWindowAndCommitFlaggedNavigation(first_url);
  ASSERT_NE(controller, nullptr);

  // 1. Stalled flagged navigation canceled by a same-origin blob: keeps the
  // active warning intact and re-shows the dialog.
  controller->CloseDialog(ui::ModalDialogWrapper::DismissalCause::NAVIGATE);
  auto stalled_nav = content::NavigationSimulator::CreateRendererInitiated(
      stalled_url, web_contents()->GetPrimaryMainFrame());
  stalled_nav->Start();
  EXPECT_EQ(
      MakeController(stalled_nav->GetNavigationHandle()->GetNavigationId(),
                     stalled_url),
      controller);
  EXPECT_TRUE(controller->HasPendingResourceForTesting());

  bool reshown = false;
  SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
      base::BindOnce([](bool* reshown) { *reshown = true; }, &reshown));
  content::NavigationSimulator::CreateRendererInitiated(
      blob_url, web_contents()->GetPrimaryMainFrame())
      ->Commit();
  EXPECT_TRUE(reshown);
  EXPECT_EQ(SuspiciousSiteControllerAndroid::FromWebContents(web_contents()),
            controller);
  EXPECT_FALSE(controller->HasPendingResourceForTesting());
  EXPECT_EQ(chrome_security_state::GetMaliciousContentStatus(web_contents()),
            security_state::MALICIOUS_CONTENT_STATUS_WARNABLE_SUSPICIOUS_SITE);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kManualNavigation, 0);

  // 2. When a stashed pending flagged navigation commits on its flagged host,
  // the controller flushes kManualNavigation/kAdhered without firing HaTS over
  // the incoming warning dialog and promotes the new controller.
  EXPECT_CALL(*mock_hats_service,
              LaunchSurveyForWebContents(testing::_, testing::_, testing::_,
                                         testing::_, testing::_, testing::_,
                                         testing::_, testing::_))
      .Times(0);
  SetIsSuspended(controller, false);
  controller->CloseDialog(ui::ModalDialogWrapper::DismissalCause::NAVIGATE);
  auto next_nav = content::NavigationSimulator::CreateBrowserInitiated(
      next_url, web_contents());
  next_nav->Start();
  EXPECT_EQ(MakeController(next_nav->GetNavigationHandle()->GetNavigationId(),
                           next_url),
            controller);
  next_nav->Commit();
  SuspiciousSiteControllerAndroid* next_controller =
      SuspiciousSiteControllerAndroid::FromWebContents(web_contents());
  ASSERT_NE(next_controller, nullptr);
  EXPECT_TRUE(HasShown(next_controller));
  EXPECT_FALSE(next_controller->HasPendingResourceForTesting());
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kShown, 2);
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kManualNavigation, 1);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
      SuspiciousSiteControllerAndroid::WarningOutcome::kAdhered, 1);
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
  SetIsSuspended(next_controller, false);
  controller = next_controller;
  controller->CloseDialog(ui::ModalDialogWrapper::DismissalCause::NAVIGATE);
  auto error_nav = content::NavigationSimulator::CreateBrowserInitiated(
      error_url, web_contents());
  error_nav->Start();
  EXPECT_EQ(MakeController(error_nav->GetNavigationHandle()->GetNavigationId(),
                           error_url),
            controller);
  error_nav->Fail(net::ERR_CONNECTION_REFUSED);
  error_nav->CommitErrorPage();
  EXPECT_FALSE(
      SuspiciousSiteControllerAndroid::FromWebContents(web_contents()));
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kManualNavigation, 2);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
      SuspiciousSiteControllerAndroid::WarningOutcome::kAdhered, 2);
  testing::Mock::VerifyAndClearExpectations(mock_hats_service);

  // 4. When a stashed pending flagged hop redirects to a clean host before
  // committing, do not promote it: tear down, log kManualNavigation / kAdhered,
  // and fire HaTS on the clean destination.
  SuspiciousSiteControllerAndroid* third_controller =
      AttachWindowAndCommitFlaggedNavigation(first_url);
  ASSERT_NE(third_controller, nullptr);

  EXPECT_CALL(
      *mock_hats_service,
      LaunchSurveyForWebContents(
          kHatsSurveyTriggerSuspiciousSiteWarning, web_contents(), testing::_,
          testing::_, testing::_, testing::_, testing::_, testing::_))
      .Times(1);
  third_controller->CloseDialog(
      ui::ModalDialogWrapper::DismissalCause::NAVIGATE);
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
      SuspiciousSiteControllerAndroid::FromWebContents(web_contents()));
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kManualNavigation, 3);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
      SuspiciousSiteControllerAndroid::WarningOutcome::kAdhered, 3);
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       KillSwitchDisablesPendingResourceStaging) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kSuspiciousSiteWarningSurvey},
      /*disabled_features=*/{kSuspiciousSiteWarningPersistOnNonHttpNavigation});

  auto* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));
  EXPECT_CALL(*mock_hats_service,
              LaunchSurveyForWebContents(testing::_, testing::_, testing::_,
                                         testing::_, testing::_, testing::_,
                                         testing::_, testing::_))
      .Times(0);

  base::HistogramTester histogram_tester;
  const GURL first_url("https://suspicious.com/p1");
  const GURL second_url("https://suspicious.com/p2");

  SuspiciousSiteControllerAndroid* first_controller =
      AttachWindowAndCommitFlaggedNavigation(first_url);
  ASSERT_NE(first_controller, nullptr);

  auto second_nav = content::NavigationSimulator::CreateBrowserInitiated(
      second_url, web_contents());
  second_nav->Start();
  SuspiciousSiteControllerAndroid* second_controller = MakeController(
      second_nav->GetNavigationHandle()->GetNavigationId(), second_url);
  ASSERT_NE(second_controller, nullptr);
  EXPECT_FALSE(HasShown(second_controller));
  EXPECT_FALSE(second_controller->HasPendingResourceForTesting());
  histogram_tester.ExpectBucketCount(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      SuspiciousSiteControllerAndroid::UserInteraction::kManualNavigation, 1);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
      SuspiciousSiteControllerAndroid::WarningOutcome::kAdhered, 1);
}

TEST_F(SuspiciousSiteControllerAndroidTest, PrerenderedFrameResourceIsIgnored) {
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

  SuspiciousSiteControllerAndroid::ShowForWebContents(web_contents(), resource);
  EXPECT_FALSE(
      SuspiciousSiteControllerAndroid::FromWebContents(web_contents()));
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       BackToSafetySkipsSuspiciousAndBlobEntries) {
  const GURL safe_url("https://safe.com/");
  const GURL suspicious_url("https://suspicious.com/page");
  const GURL first_blob_url("blob:https://suspicious.com/1234-5678");
  const GURL second_blob_url("blob:https://suspicious.com/5678-9012");

  NavigateAndCommit(safe_url);

  SuspiciousSiteControllerAndroid* controller =
      AttachWindowAndCommitFlaggedNavigation(suspicious_url);
  ASSERT_NE(controller, nullptr);

  content::NavigationSimulator::CreateRendererInitiated(
      first_blob_url, web_contents()->GetPrimaryMainFrame())
      ->Commit();
  content::NavigationSimulator::CreateRendererInitiated(
      second_blob_url, web_contents()->GetPrimaryMainFrame())
      ->Commit();
  ASSERT_EQ(SuspiciousSiteControllerAndroid::FromWebContents(web_contents()),
            controller);

  controller->HandleBackNavigation(
      SuspiciousSiteControllerAndroid::UserInteraction::kBackToSafetyButton);

  ASSERT_NE(web_contents()->GetController().GetPendingEntry(), nullptr);
  EXPECT_EQ(web_contents()->GetController().GetPendingEntry()->GetURL(),
            safe_url);
  EXPECT_FALSE(
      SuspiciousSiteControllerAndroid::FromWebContents(web_contents()));
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       BackToSafetySkipsSameHostPushStateAndDataEntries) {
  const GURL safe_url("https://safe.com/");
  const GURL suspicious_url("https://suspicious.com/page");
  const GURL push_state_url("https://suspicious.com/spoof");
  const GURL data_url("data:text/html,spoof");
  const GURL blob_url("blob:https://suspicious.com/1234-5678");

  NavigateAndCommit(safe_url);

  SuspiciousSiteControllerAndroid* controller =
      AttachWindowAndCommitFlaggedNavigation(suspicious_url);
  ASSERT_NE(controller, nullptr);

  content::NavigationSimulator::CreateRendererInitiated(
      push_state_url, web_contents()->GetPrimaryMainFrame())
      ->CommitSameDocument();
  content::NavigationSimulator::CreateRendererInitiated(
      data_url, web_contents()->GetPrimaryMainFrame())
      ->Commit();
  content::NavigationSimulator::CreateRendererInitiated(
      blob_url, web_contents()->GetPrimaryMainFrame())
      ->Commit();
  ASSERT_EQ(SuspiciousSiteControllerAndroid::FromWebContents(web_contents()),
            controller);

  controller->HandleBackNavigation(
      SuspiciousSiteControllerAndroid::UserInteraction::kBackToSafetyButton);

  ASSERT_NE(web_contents()->GetController().GetPendingEntry(), nullptr);
  EXPECT_EQ(web_contents()->GetController().GetPendingEntry()->GetURL(),
            safe_url);
  EXPECT_FALSE(
      SuspiciousSiteControllerAndroid::FromWebContents(web_contents()));
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       BackToSafetyHandlesOpaqueAndCrossHostBlobsRedirectsAndNtpFallback) {
  const GURL other_blob_url("blob:https://other.com/keep");
  const GURL safe_url("https://safe.com/");
  const GURL original_hop_url("https://origin-hop.com/start");
  const GURL redirect_hop_url("https://mid-hop.com/mid");
  const GURL suspicious_url("https://suspicious.com/page");
  const GURL opaque_blob_url("blob:null/opaque-1");
  const GURL same_host_blob_url("blob:https://suspicious.com/second");

  // 1. Preceding cross-host non-opaque blob: entry must not be skipped, while
  // opaque blob:null and flagged entries are skipped.
  NavigateAndCommit(other_blob_url);
  SuspiciousSiteControllerAndroid* controller =
      AttachWindowAndCommitFlaggedNavigation(suspicious_url);
  ASSERT_NE(controller, nullptr);
  content::NavigationSimulator::CreateRendererInitiated(
      opaque_blob_url, web_contents()->GetPrimaryMainFrame())
      ->Commit();
  content::NavigationSimulator::CreateRendererInitiated(
      same_host_blob_url, web_contents()->GetPrimaryMainFrame())
      ->Commit();
  ASSERT_EQ(SuspiciousSiteControllerAndroid::FromWebContents(web_contents()),
            controller);

  controller->HandleBackNavigation(
      SuspiciousSiteControllerAndroid::UserInteraction::kBackToSafetyButton);
  ASSERT_NE(web_contents()->GetController().GetPendingEntry(), nullptr);
  EXPECT_EQ(web_contents()->GetController().GetPendingEntry()->GetURL(),
            other_blob_url);

  // 2. resource->original_url and resource->redirect_urls are skipped.
  NavigateAndCommit(safe_url);
  NavigateAndCommit(original_hop_url);
  NavigateAndCommit(redirect_hop_url);
  AttachWindow();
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
  SuspiciousSiteControllerAndroid::ShowForWebContents(web_contents(), resource);
  controller = SuspiciousSiteControllerAndroid::FromWebContents(web_contents());
  ASSERT_NE(controller, nullptr);
  nav2->Commit();
  content::NavigationSimulator::CreateRendererInitiated(
      same_host_blob_url, web_contents()->GetPrimaryMainFrame())
      ->Commit();

  controller->HandleBackNavigation(
      SuspiciousSiteControllerAndroid::UserInteraction::kBackToSafetyButton);
  ASSERT_NE(web_contents()->GetController().GetPendingEntry(), nullptr);
  EXPECT_EQ(web_contents()->GetController().GetPendingEntry()->GetURL(),
            safe_url);

  // 3. Exhausting all entries falls back to the New Tab Page.
  SetContents(CreateTestWebContents());
  controller = AttachWindowAndCommitFlaggedNavigation(suspicious_url);
  ASSERT_NE(controller, nullptr);
  content::NavigationSimulator::CreateRendererInitiated(
      same_host_blob_url, web_contents()->GetPrimaryMainFrame())
      ->Commit();

  controller->HandleBackNavigation(
      SuspiciousSiteControllerAndroid::UserInteraction::kBackToSafetyButton);
  ASSERT_NE(web_contents()->GetController().GetPendingEntry(), nullptr);
  EXPECT_EQ(web_contents()->GetVisibleURL(), GURL(chrome::kChromeUINewTabURL));
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       BackToSafetyHandlesFilesystemAboutBlankAndFileEntries) {
  const GURL other_fs_url("filesystem:https://other.com/temporary/keep.html");
  const GURL same_host_fs_url(
      "filesystem:https://suspicious.com/temporary/skip.html");
  const GURL suspicious_url("https://suspicious.com/page");
  const GURL blob_url("blob:https://suspicious.com/1234-5678");
  const GURL file_url("file:///tmp/safe.html");

  // 1. Same-host filesystem: and about:blank entries are skipped, while a
  // preceding cross-host filesystem: entry is preserved.
  NavigateAndCommit(other_fs_url);
  NavigateAndCommit(same_host_fs_url);
  SuspiciousSiteControllerAndroid* controller =
      AttachWindowAndCommitFlaggedNavigation(suspicious_url);
  ASSERT_NE(controller, nullptr);
  content::NavigationSimulator::CreateRendererInitiated(
      GURL("about:blank"), web_contents()->GetPrimaryMainFrame())
      ->Commit();
  ASSERT_EQ(web_contents()->GetLastCommittedURL(), GURL("about:blank"));
  content::NavigationSimulator::CreateRendererInitiated(
      blob_url, web_contents()->GetPrimaryMainFrame())
      ->Commit();
  ASSERT_EQ(SuspiciousSiteControllerAndroid::FromWebContents(web_contents()),
            controller);

  controller->HandleBackNavigation(
      SuspiciousSiteControllerAndroid::UserInteraction::kBackToSafetyButton);
  ASSERT_NE(web_contents()->GetController().GetPendingEntry(), nullptr);
  EXPECT_EQ(web_contents()->GetController().GetPendingEntry()->GetURL(),
            other_fs_url);

  // 2. A preceding file:/// entry is preserved.
  SetContents(CreateTestWebContents());
  NavigateAndCommit(file_url);
  controller = AttachWindowAndCommitFlaggedNavigation(suspicious_url);
  ASSERT_NE(controller, nullptr);
  content::NavigationSimulator::CreateRendererInitiated(
      blob_url, web_contents()->GetPrimaryMainFrame())
      ->Commit();
  ASSERT_EQ(SuspiciousSiteControllerAndroid::FromWebContents(web_contents()),
            controller);

  controller->HandleBackNavigation(
      SuspiciousSiteControllerAndroid::UserInteraction::kBackToSafetyButton);
  ASSERT_NE(web_contents()->GetController().GetPendingEntry(), nullptr);
  EXPECT_EQ(web_contents()->GetController().GetPendingEntry()->GetURL(),
            file_url);
}

TEST_F(SuspiciousSiteControllerAndroidTest,
       KillSwitchDisablesBackToSafetyHistoryWalk) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      kSuspiciousSiteWarningPersistOnNonHttpNavigation);

  const GURL prev_same_host_url("https://suspicious.com/prev");
  const GURL suspicious_url("https://suspicious.com/page");

  NavigateAndCommit(prev_same_host_url);

  SuspiciousSiteControllerAndroid* controller =
      AttachWindowAndCommitFlaggedNavigation(suspicious_url);
  ASSERT_NE(controller, nullptr);

  // With the kill switch disabled, HandleBackNavigation() reverts to GoBack()
  // instead of walking past same-host entries.
  controller->HandleBackNavigation(
      SuspiciousSiteControllerAndroid::UserInteraction::kBackToSafetyButton);
  ASSERT_NE(web_contents()->GetController().GetPendingEntry(), nullptr);
  EXPECT_EQ(web_contents()->GetController().GetPendingEntry()->GetURL(),
            prev_same_host_url);
}

}  // namespace safe_browsing
