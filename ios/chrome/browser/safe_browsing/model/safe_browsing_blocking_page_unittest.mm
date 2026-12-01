// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/safe_browsing/model/safe_browsing_blocking_page.h"

#import <string_view>

#import "base/feature_list.h"
#import "base/memory/raw_ptr.h"
#import "base/strings/string_number_conversions.h"
#import "base/test/ios/wait_util.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/values.h"
#import "components/safe_browsing/core/common/features.h"
#import "components/safe_browsing/ios/browser/safe_browsing_url_allow_list.h"
#import "components/security_interstitials/core/metrics_helper.h"
#import "components/security_interstitials/core/unsafe_resource.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/components/security_interstitials/safe_browsing/fake_safe_browsing_client.h"
#import "ios/components/security_interstitials/safe_browsing/safe_browsing_query_manager.h"
#import "ios/components/security_interstitials/safe_browsing/safe_browsing_tab_helper.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/platform_test.h"

using base::test::ios::kSpinDelaySeconds;
using base::test::ios::WaitUntilConditionOrTimeout;
using safe_browsing::SBThreatType;
using security_interstitials::IOSSecurityInterstitialPage;
using security_interstitials::MetricsHelper;
using security_interstitials::SecurityInterstitialCommand;
using security_interstitials::UnsafeResource;

namespace {
// Name of the metric recorded when a malware interstitial is shown or closed.
const char kMalwareDecisionMetric[] = "interstitial.malware.decision";

// Creates an UnsafeResource for `web_state` using `url`.
UnsafeResource CreateResource(web::WebState* web_state, const GURL& url) {
  UnsafeResource resource;
  resource.url = url;
  resource.threat_type =
      safe_browsing::SBThreatType::SB_THREAT_TYPE_URL_MALWARE;
  resource.weak_web_state = web_state->GetWeakPtr();
  resource.threat_source =
      base::FeatureList::IsEnabled(safe_browsing::kLocalListsUseSBv5)
          ? safe_browsing::ThreatSource::LOCAL_PVER5_LOCAL_BLOCKLIST
          : safe_browsing::ThreatSource::LOCAL_PVER4;
  return resource;
}
}  // namespace

// Test fixture for SafeBrowsingBlockingPage.
class SafeBrowsingBlockingPageTest : public PlatformTest {
 public:
  SafeBrowsingBlockingPageTest()
      : profile_(TestProfileIOS::Builder().Build()),
        client_(std::make_unique<FakeSafeBrowsingClient>(profile_->GetPrefs())),
        url_("http://www.chromium.test"),
        resource_(CreateResource(&web_state_, url_)) {
    auto navigation_manager = std::make_unique<web::FakeNavigationManager>();
    navigation_manager->SetBrowserState(profile_.get());
    navigation_manager_ = navigation_manager.get();
    web_state_.SetNavigationManager(std::move(navigation_manager));
    web_state_.SetBrowserState(profile_.get());
    SafeBrowsingQueryManager::CreateForWebState(&web_state_, client_.get());
    SafeBrowsingTabHelper::CreateForWebState(&web_state_, client_.get());
    page_ = SafeBrowsingBlockingPage::Create(resource_);
    SafeBrowsingUrlAllowList::CreateForWebState(&web_state_);
    SafeBrowsingUrlAllowList::FromWebState(&web_state_)
        ->AddPendingUnsafeNavigationDecision(url_, resource_.threat_type);
  }

  void SendCommand(SecurityInterstitialCommand command) {
    page_->HandleCommand(command);
  }

  void VerifyProfileModeDecisionMetrics(
      bool is_off_the_record,
      std::string_view expected_histogram_name,
      std::string_view unexpected_histogram_name) {
    page_.reset();
    base::HistogramTester histogram_tester;
    ProfileIOS* profile =
        is_off_the_record ? profile_->GetOffTheRecordProfile() : profile_.get();
    navigation_manager_->SetBrowserState(profile);
    web_state_.SetBrowserState(profile);
    SafeBrowsingUrlAllowList::FromWebState(&web_state_)
        ->AddPendingUnsafeNavigationDecision(url_, resource_.threat_type);
    page_ = SafeBrowsingBlockingPage::Create(resource_);

    SendCommand(security_interstitials::CMD_PROCEED);

    histogram_tester.ExpectTotalCount(expected_histogram_name,
                                      /*expected_count=*/2);
    histogram_tester.ExpectBucketCount(expected_histogram_name,
                                       MetricsHelper::SHOW,
                                       /*expected_count=*/1);
    histogram_tester.ExpectBucketCount(expected_histogram_name,
                                       MetricsHelper::PROCEED,
                                       /*expected_count=*/1);
    histogram_tester.ExpectTotalCount(unexpected_histogram_name,
                                      /*expected_count=*/0);
  }

 protected:
  web::WebTaskEnvironment task_environment_{
      web::WebTaskEnvironment::MainThreadType::IO};
  std::unique_ptr<ProfileIOS> profile_;
  std::unique_ptr<FakeSafeBrowsingClient> client_;
  web::FakeWebState web_state_;
  raw_ptr<web::FakeNavigationManager> navigation_manager_ = nullptr;
  GURL url_;
  UnsafeResource resource_;
  std::unique_ptr<IOSSecurityInterstitialPage> page_;
  base::HistogramTester histogram_tester_;
};

class SafeBrowsingBlockingPageTest_V4V5
    : public SafeBrowsingBlockingPageTest,
      public ::testing::WithParamInterface<bool> {
 public:
  SafeBrowsingBlockingPageTest_V4V5() {
    feature_list_.InitWithFeatureState(safe_browsing::kLocalListsUseSBv5,
                                       GetParam());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         SafeBrowsingBlockingPageTest_V4V5,
                         ::testing::Bool(),
                         testing::PrintToStringParamName());

// Tests that the blocking page reports to SafeBrowsingClient on creation.
TEST_P(SafeBrowsingBlockingPageTest_V4V5, ReportsOnCreation) {
  EXPECT_TRUE(client_->on_security_interstitial_shown_called());
}

// Tests that the blocking page generates HTML.
TEST_P(SafeBrowsingBlockingPageTest_V4V5, GenerateHTML) {
  EXPECT_GT(page_->GetHtmlContents().size(), 0U);
}

// Tests that the blocking page handles the proceed command by updating the
// allow list and reloading the page.
TEST_P(SafeBrowsingBlockingPageTest_V4V5, HandleProceedCommand) {
  SafeBrowsingUrlAllowList* allow_list =
      SafeBrowsingUrlAllowList::FromWebState(&web_state_);
  ASSERT_FALSE(allow_list->AreUnsafeNavigationsAllowed(url_));
  ASSERT_FALSE(navigation_manager_->ReloadWasCalled());

  // Send the proceed command.
  SendCommand(security_interstitials::CMD_PROCEED);

  safe_browsing::SBThreatTypeSet allowed_threats;
  EXPECT_TRUE(allow_list->AreUnsafeNavigationsAllowed(url_, &allowed_threats));
  EXPECT_TRUE(allowed_threats.Has(resource_.threat_type));
  EXPECT_TRUE(navigation_manager_->ReloadWasCalled());

  // Verify that metrics are recorded correctly.
  histogram_tester_.ExpectTotalCount(kMalwareDecisionMetric, 2);
  histogram_tester_.ExpectBucketCount(kMalwareDecisionMetric,
                                      MetricsHelper::PROCEED, 1);
  histogram_tester_.ExpectBucketCount(kMalwareDecisionMetric,
                                      MetricsHelper::SHOW, 1);
}

// Tests that the blocking page handles the don't proceed command by navigating
// back.
TEST_P(SafeBrowsingBlockingPageTest_V4V5, HandleDontProceedCommand) {
  // Insert a safe navigation so that the page can navigate back to safety, then
  // add a navigation for the committed interstitial page.
  GURL kSafeUrl("http://www.safe.test");
  navigation_manager_->AddItem(kSafeUrl, ui::PAGE_TRANSITION_TYPED);
  navigation_manager_->AddItem(url_, ui::PAGE_TRANSITION_LINK);
  ASSERT_EQ(1, navigation_manager_->GetLastCommittedItemIndex());
  ASSERT_TRUE(navigation_manager_->CanGoBack());

  // Send the don't proceed command.
  SendCommand(security_interstitials::CMD_DONT_PROCEED);

  // Verify that the NavigationManager has navigated back.
  EXPECT_EQ(0, navigation_manager_->GetLastCommittedItemIndex());
  EXPECT_FALSE(navigation_manager_->CanGoBack());

  // Verify that metrics are recorded correctly.
  histogram_tester_.ExpectTotalCount(kMalwareDecisionMetric, 2);
  histogram_tester_.ExpectBucketCount(kMalwareDecisionMetric,
                                      MetricsHelper::DONT_PROCEED, 1);
  histogram_tester_.ExpectBucketCount(kMalwareDecisionMetric,
                                      MetricsHelper::SHOW, 1);
}

// Tests that the blocking page handles the don't proceed command by closing the
// WebState if there is no safe NavigationItem to navigate back to.
TEST_P(SafeBrowsingBlockingPageTest_V4V5,
       HandleDontProceedCommandWithoutSafeItem) {
  // Send the don't proceed command.
  SendCommand(security_interstitials::CMD_DONT_PROCEED);

  // Wait for the WebState to be closed.  The close command run asynchronously
  // on the UI thread, so the runloop needs to be spun before it is handled.
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kSpinDelaySeconds, ^{
    return web_state_.IsClosed();
  }));
}

// Tests that the blocking page removes pending allow list decisions if
// destroyed.
TEST_P(SafeBrowsingBlockingPageTest_V4V5,
       RemovePendingDecisionsUponDestruction) {
  SafeBrowsingUrlAllowList* allow_list =
      SafeBrowsingUrlAllowList::FromWebState(&web_state_);
  safe_browsing::SBThreatTypeSet pending_threats;
  ASSERT_TRUE(
      allow_list->IsUnsafeNavigationDecisionPending(url_, &pending_threats));
  ASSERT_EQ(1U, pending_threats.size());
  ASSERT_TRUE(pending_threats.Has(resource_.threat_type));

  page_ = nullptr;

  EXPECT_FALSE(allow_list->IsUnsafeNavigationDecisionPending(url_));
}

// Tests that client side detection interstitials record decision metrics with
// both the threat source suffix and the threat subtype suffix.
TEST_F(SafeBrowsingBlockingPageTest, RecordsClientSideDetectionSubtypeMetrics) {
  constexpr char kCsdDecisionMetric[] =
      "interstitial.phishing.decision.from_client_side_detection";
  constexpr char kCsdSubtypeDecisionMetric[] =
      "interstitial.phishing.decision.from_client_side_detection."
      "scam_experiment_verdict_1";
  constexpr char kCsdNonNotificationDecisionMetric[] =
      "interstitial.phishing.decision.from_client_side_detection."
      "non_notification_permission_prompt";

  GURL csd_url("http://www.csd.test");
  UnsafeResource csd_resource;
  csd_resource.url = csd_url;
  csd_resource.threat_type =
      SBThreatType::SB_THREAT_TYPE_URL_CLIENT_SIDE_PHISHING;
  csd_resource.threat_source =
      safe_browsing::ThreatSource::CLIENT_SIDE_DETECTION;
  csd_resource.threat_subtype =
      safe_browsing::ThreatSubtype::SCAM_EXPERIMENT_VERDICT_1;
  csd_resource.is_from_notification_permission_prompt = false;
  csd_resource.weak_web_state = web_state_.GetWeakPtr();
  SafeBrowsingUrlAllowList::FromWebState(&web_state_)
      ->AddPendingUnsafeNavigationDecision(csd_url, csd_resource.threat_type);
  page_ = SafeBrowsingBlockingPage::Create(csd_resource);

  SendCommand(security_interstitials::CMD_PROCEED);

  histogram_tester_.ExpectBucketCount(kCsdDecisionMetric, MetricsHelper::SHOW,
                                      1);
  histogram_tester_.ExpectBucketCount(kCsdDecisionMetric,
                                      MetricsHelper::PROCEED, 1);
  histogram_tester_.ExpectBucketCount(kCsdSubtypeDecisionMetric,
                                      MetricsHelper::SHOW, 1);
  histogram_tester_.ExpectBucketCount(kCsdSubtypeDecisionMetric,
                                      MetricsHelper::PROCEED, 1);
  histogram_tester_.ExpectBucketCount(kCsdNonNotificationDecisionMetric,
                                      MetricsHelper::SHOW, 1);
  histogram_tester_.ExpectBucketCount(kCsdNonNotificationDecisionMetric,
                                      MetricsHelper::PROCEED, 1);
}

// Tests that regular-profile interstitials record decision metrics with the
// ".regular" profile mode suffix.
TEST_F(SafeBrowsingBlockingPageTest, RecordsProfileModeDecisionMetricsRegular) {
  VerifyProfileModeDecisionMetrics(
      /*is_off_the_record=*/false,
      /*expected_histogram_name=*/"interstitial.malware.decision.regular",
      /*unexpected_histogram_name=*/"interstitial.malware.decision.incognito");
}

// Tests that incognito-profile interstitials record decision metrics with the
// ".incognito" profile mode suffix.
TEST_F(SafeBrowsingBlockingPageTest,
       RecordsProfileModeDecisionMetricsIncognito) {
  VerifyProfileModeDecisionMetrics(
      /*is_off_the_record=*/true,
      /*expected_histogram_name=*/"interstitial.malware.decision.incognito",
      /*unexpected_histogram_name=*/"interstitial.malware.decision.regular");
}
