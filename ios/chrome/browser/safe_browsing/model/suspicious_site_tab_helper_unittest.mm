// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/safe_browsing/model/suspicious_site_tab_helper.h"

#import <Foundation/Foundation.h>

#import <memory>
#import <optional>
#import <string>
#import <string_view>
#import <utility>

#import "base/memory/raw_ptr.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/run_until.h"
#import "base/test/test_future.h"
#import "components/content_settings/core/browser/host_content_settings_map.h"
#import "components/safe_browsing/core/browser/suspicious_site_warning_allowlist.h"
#import "components/safe_browsing/ios/browser/safe_browsing_url_allow_list.h"
#import "components/security_interstitials/core/unsafe_resource.h"
#import "ios/chrome/browser/content_settings/model/host_content_settings_map_factory.h"
#import "ios/chrome/browser/safe_browsing/model/suspicious_site_tab_helper_delegate.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/components/security_interstitials/safe_browsing/fake_safe_browsing_client.h"
#import "ios/components/security_interstitials/safe_browsing/fake_safe_browsing_service.h"
#import "ios/components/security_interstitials/safe_browsing/safe_browsing_query_manager.h"
#import "ios/components/security_interstitials/safe_browsing/safe_browsing_tab_helper.h"
#import "ios/components/security_interstitials/safe_browsing/safe_browsing_unsafe_resource_container.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "net/base/apple/url_conversions.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "ui/base/page_transition_types.h"
#import "url/gurl.h"

namespace {

constexpr std::string_view kSuspiciousUrl =
    "https://suspicious.chromium.test/page";
constexpr std::string_view kSameHostSuspiciousUrl2 =
    "https://suspicious.chromium.test/other";
constexpr std::string_view kSuspiciousHost = "suspicious.chromium.test";
constexpr std::string_view kSafeUrl = "https://safe.chromium.test/home";
constexpr std::string_view kOtherSafeUrl =
    "https://another-safe.chromium.test/";
constexpr std::string_view kWarningOutcomeHistogram =
    "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome";
constexpr std::string_view kUserInteractionHistogram =
    "SafeBrowsing.SuspiciousSiteWarning.UserInteraction";

// Subclass of `web::FakeNavigationManager` that records `GoToIndex` calls by
// updating the last committed item index instead of hitting `NOTREACHED()`.
class TestNavigationManager : public web::FakeNavigationManager {
 public:
  void GoToIndex(int index) override { SetLastCommittedItemIndex(index); }
};

}  // namespace

// Fake `SuspiciousSiteTabHelperDelegate` that records presentation and
// dismissal calls.
@interface FakeSuspiciousSiteTabHelperDelegate
    : NSObject <SuspiciousSiteTabHelperDelegate>
@property(nonatomic, assign) NSUInteger showCount;
@property(nonatomic, assign) NSUInteger dismissCount;
@property(nonatomic, assign) BOOL warningVisible;
@property(nonatomic, assign) BOOL canShowWarning;
@end

@implementation FakeSuspiciousSiteTabHelperDelegate

- (instancetype)init {
  self = [super init];
  if (self) {
    _canShowWarning = YES;
  }
  return self;
}

- (BOOL)showSuspiciousSiteWarning {
  if (!self.canShowWarning) {
    return NO;
  }
  self.showCount++;
  self.warningVisible = YES;
  return YES;
}

- (void)dismissSuspiciousSiteWarning {
  self.dismissCount++;
  self.warningVisible = NO;
}

@end

class SuspiciousSiteTabHelperTest : public PlatformTest {
 protected:
  SuspiciousSiteTabHelperTest()
      : profile_(TestProfileIOS::Builder().Build()),
        client_(profile_->GetPrefs()),
        web_state_(std::make_unique<web::FakeWebState>()),
        delegate_([[FakeSuspiciousSiteTabHelperDelegate alloc] init]) {
    auto navigation_manager = std::make_unique<TestNavigationManager>();
    navigation_manager_ = navigation_manager.get();
    web_state_->SetNavigationManager(std::move(navigation_manager));
    web_state_->SetBrowserState(profile_.get());
    web_state_->WasShown();

    SafeBrowsingQueryManager::CreateForWebState(web_state_.get(), &client_);
    SafeBrowsingTabHelper::CreateForWebState(web_state_.get(), &client_);
    SafeBrowsingUrlAllowList::CreateForWebState(web_state_.get());
    SafeBrowsingUnsafeResourceContainer::CreateForWebState(web_state_.get());
    SuspiciousSiteTabHelper::CreateForWebState(
        web_state_.get(),
        ios::HostContentSettingsMapFactory::GetForProfile(profile_.get()));
    tab_helper()->SetDelegate(delegate_);
  }

  SuspiciousSiteTabHelper* tab_helper() {
    return SuspiciousSiteTabHelper::FromWebState(web_state_.get());
  }

  scoped_refptr<HostContentSettingsMap> host_content_settings_map() {
    return ios::HostContentSettingsMapFactory::GetForProfile(profile_.get());
  }

  // Builds a suspicious site `UnsafeResource` for `url`.
  security_interstitials::UnsafeResource MakeSuspiciousResource(
      const GURL& url) {
    security_interstitials::UnsafeResource resource;
    resource.url = url;
    resource.threat_type =
        safe_browsing::SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE;
    resource.weak_web_state = web_state_->GetWeakPtr();
    return resource;
  }

  // Starts a main-frame policy request for `url` and notifies `web_state_` that
  // the navigation started.
  void StartMainFrameNavigation(const GURL& url) {
    navigation_context_ = std::make_unique<web::FakeNavigationContext>();
    navigation_context_->SetUrl(url);
    navigation_context_->SetIsSameDocument(false);
    web_state_->OnNavigationStarted(navigation_context_.get());

    const web::WebStatePolicyDecider::RequestInfo request_info(
        ui::PageTransition::PAGE_TRANSITION_TYPED,
        /*target_frame_is_main=*/true,
        /*target_frame_is_cross_origin=*/false,
        /*target_window_is_cross_origin=*/false,
        /*is_user_initiated=*/true, /*user_tapped_recently=*/true,
        /*source_frame_origin=*/std::nullopt);
    base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
        decision_future;
    web_state_->ShouldAllowRequest(
        [NSURLRequest requestWithURL:net::NSURLWithGURL(url)], request_info,
        decision_future.GetCallback());
    EXPECT_TRUE(decision_future.Wait());
  }

  // Evaluates the main-frame response policy decision for `url` and commits the
  // navigation item in `navigation_manager_` and `web_state_`.
  void CommitMainFrameNavigation(const GURL& url) {
    NSURLResponse* response =
        [[NSURLResponse alloc] initWithURL:net::NSURLWithGURL(url)
                                  MIMEType:@"text/html"
                     expectedContentLength:0
                          textEncodingName:nil];
    web::WebStatePolicyDecider::ResponseInfo response_info(
        /*for_main_frame=*/true);
    base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
        decision_future;
    web_state_->ShouldAllowResponse(response, response_info,
                                    decision_future.GetCallback());
    EXPECT_TRUE(decision_future.Wait());

    navigation_manager_->AddItem(url, ui::PAGE_TRANSITION_TYPED);
    const int last_index = navigation_manager_->GetItemCount() - 1;
    navigation_manager_->SetLastCommittedItemIndex(last_index);
    web_state_->SetCurrentURL(url);

    std::unique_ptr<web::FakeNavigationContext> context =
        std::move(navigation_context_);
    if (!context) {
      context = std::make_unique<web::FakeNavigationContext>();
    }
    context->SetUrl(url);
    context->SetHasCommitted(true);
    context->SetIsSameDocument(false);
    web_state_->OnNavigationFinished(context.get());
  }

  // Runs a full main-frame navigation to `url` where both sync and async Safe
  // Browsing checks complete and the navigation commits.
  void CompleteSafeNavigation(const GURL& url) {
    StartMainFrameNavigation(url);
    client_.run_sync_callbacks();
    client_.run_async_callbacks();
    CommitMainFrameNavigation(url);
  }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  FakeSafeBrowsingClient client_;
  std::unique_ptr<web::FakeWebState> web_state_;
  std::unique_ptr<web::FakeNavigationContext> navigation_context_;
  raw_ptr<TestNavigationManager> navigation_manager_ = nullptr;
  FakeSuspiciousSiteTabHelperDelegate* delegate_ = nil;
};

// Tests that a suspicious site warning is presented once the navigation has
// committed and all pending main-frame Safe Browsing checks have finished.
TEST_F(SuspiciousSiteTabHelperTest,
       ShowsWarningWhenTriggeredAfterCommitAndChecksComplete) {
  base::HistogramTester histogram_tester;
  const GURL url(kSuspiciousUrl);

  StartMainFrameNavigation(url);
  tab_helper()->OnSuspiciousSiteWarningTriggered(MakeSuspiciousResource(url));
  client_.run_sync_callbacks();
  client_.run_async_callbacks();
  CommitMainFrameNavigation(url);

  EXPECT_EQ(delegate_.showCount, 1u);
  EXPECT_TRUE(delegate_.warningVisible);
  histogram_tester.ExpectUniqueSample(
      kUserInteractionHistogram,
      safe_browsing::SuspiciousSiteWarningUserInteraction::kShown, 1);
  histogram_tester.ExpectTotalCount(kWarningOutcomeHistogram, 0);
}

// Tests that the warning is deferred until `DidFinishNavigation` commits the
// navigation even if all Safe Browsing checks have already completed.
TEST_F(SuspiciousSiteTabHelperTest, DefersWarningUntilNavigationCommits) {
  const GURL url(kSuspiciousUrl);

  StartMainFrameNavigation(url);
  tab_helper()->OnSuspiciousSiteWarningTriggered(MakeSuspiciousResource(url));
  client_.run_sync_callbacks();
  client_.run_async_callbacks();

  // Checks are complete, but the navigation has not committed yet.
  EXPECT_EQ(delegate_.showCount, 0u);

  CommitMainFrameNavigation(url);
  EXPECT_EQ(delegate_.showCount, 1u);
  EXPECT_TRUE(delegate_.warningVisible);
}

// Tests that the warning is deferred after commit while an async Safe Browsing
// check is still pending, and presented once the async check finishes safe.
TEST_F(SuspiciousSiteTabHelperTest, DefersWarningUntilAsyncCheckCompletes) {
  const GURL url(kSuspiciousUrl);

  StartMainFrameNavigation(url);
  tab_helper()->OnSuspiciousSiteWarningTriggered(MakeSuspiciousResource(url));
  client_.run_sync_callbacks();
  CommitMainFrameNavigation(url);

  // Sync check finished and navigation committed, but async check is still in
  // flight.
  EXPECT_EQ(delegate_.showCount, 0u);

  client_.run_async_callbacks();
  EXPECT_EQ(delegate_.showCount, 1u);
  EXPECT_TRUE(delegate_.warningVisible);
}

// Tests that reloading an already-committed suspicious URL when
// `ShouldAllowRequest` and cached Safe Browsing checks complete before
// `DidStartNavigation` (as happens in `WKWebView`) defers the warning until the
// reload commits in `DidFinishNavigation`.
TEST_F(SuspiciousSiteTabHelperTest,
       DefersWarningOnReloadWhenChecksCompleteBeforeDidStartNavigation) {
  const GURL url(kSuspiciousUrl);
  CompleteSafeNavigation(url);

  // Simulate `WKWebView` reload ordering: `ShouldAllowRequest` and cached
  // sync/async Safe Browsing checks run before `DidStartNavigation`.
  const web::WebStatePolicyDecider::RequestInfo request_info(
      ui::PageTransition::PAGE_TRANSITION_RELOAD,
      /*target_frame_is_main=*/true,
      /*target_frame_is_cross_origin=*/false,
      /*target_window_is_cross_origin=*/false,
      /*is_user_initiated=*/true, /*user_tapped_recently=*/true,
      /*source_frame_origin=*/std::nullopt);
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      decision_future;
  web_state_->ShouldAllowRequest(
      [NSURLRequest requestWithURL:net::NSURLWithGURL(url)], request_info,
      decision_future.GetCallback());
  EXPECT_TRUE(decision_future.Wait());

  client_.run_sync_callbacks();
  tab_helper()->OnSuspiciousSiteWarningTriggered(MakeSuspiciousResource(url));
  client_.run_async_callbacks();

  // The reload has not started or committed yet, so the warning must not be
  // shown prematurely against the previous navigation's committed state.
  EXPECT_EQ(delegate_.showCount, 0u);

  navigation_context_ = std::make_unique<web::FakeNavigationContext>();
  navigation_context_->SetUrl(url);
  navigation_context_->SetIsSameDocument(false);
  web_state_->OnNavigationStarted(navigation_context_.get());

  CommitMainFrameNavigation(url);
  EXPECT_EQ(delegate_.showCount, 1u);
  EXPECT_EQ(delegate_.dismissCount, 0u);
  EXPECT_TRUE(delegate_.warningVisible);
}

// Tests that a pending suspicious site warning is suppressed and cleared if an
// async Safe Browsing check on the redirect chain triggers a blocking
// interstitial.
TEST_F(SuspiciousSiteTabHelperTest,
       SuppressesWarningWhenBlockingInterstitialCancelsNavigation) {
  base::HistogramTester histogram_tester;
  const GURL url("https://" + FakeSafeBrowsingService::kAsyncUnsafeHost +
                 "/phishing");

  StartMainFrameNavigation(url);
  tab_helper()->OnSuspiciousSiteWarningTriggered(MakeSuspiciousResource(url));
  client_.run_sync_callbacks();
  CommitMainFrameNavigation(url);
  EXPECT_EQ(delegate_.showCount, 0u);

  // Running the async callback for `kAsyncUnsafeHost` returns `proceed=false`,
  // which triggers the blocking interstitial path and clears the redirect
  // chain in `SafeBrowsingTabHelper`.
  client_.run_async_callbacks();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !SafeBrowsingTabHelper::FromWebState(web_state_.get())
                ->IsUrlInCurrentOrPendingNavigation(url);
  }));

  EXPECT_EQ(delegate_.showCount, 0u);
  EXPECT_FALSE(delegate_.warningVisible);
  histogram_tester.ExpectTotalCount(kUserInteractionHistogram, 0);
  histogram_tester.ExpectTotalCount(kWarningOutcomeHistogram, 0);
}

// Tests that no warning is shown if the committed host is already on the
// 30-day suspicious site allowlist.
TEST_F(SuspiciousSiteTabHelperTest, SuppressesWarningWhenHostIsAllowlisted) {
  base::HistogramTester histogram_tester;
  safe_browsing::SuspiciousSiteWarningAllowlist allowlist(
      host_content_settings_map());
  allowlist.AllowSiteForHost(std::string(kSuspiciousHost));

  const GURL url(kSuspiciousUrl);
  StartMainFrameNavigation(url);
  tab_helper()->OnSuspiciousSiteWarningTriggered(MakeSuspiciousResource(url));
  client_.run_sync_callbacks();
  client_.run_async_callbacks();
  CommitMainFrameNavigation(url);

  EXPECT_EQ(delegate_.showCount, 0u);
  EXPECT_FALSE(delegate_.warningVisible);
  histogram_tester.ExpectTotalCount(kUserInteractionHistogram, 0);
}

// Tests that a warning triggered in a hidden tab is deferred until `WasShown`
// is called.
TEST_F(SuspiciousSiteTabHelperTest,
       DefersWarningWhileHiddenAndPresentsWhenShown) {
  web_state_->WasHidden();

  const GURL url(kSuspiciousUrl);
  StartMainFrameNavigation(url);
  tab_helper()->OnSuspiciousSiteWarningTriggered(MakeSuspiciousResource(url));
  client_.run_sync_callbacks();
  client_.run_async_callbacks();
  CommitMainFrameNavigation(url);

  EXPECT_EQ(delegate_.showCount, 0u);

  web_state_->WasShown();
  EXPECT_EQ(delegate_.showCount, 1u);
  EXPECT_TRUE(delegate_.warningVisible);
}

// Tests that hiding a tab dismisses the visible warning without logging a
// system dismissal, and showing the tab again re-presents the warning without
// double-logging `kShown`.
TEST_F(SuspiciousSiteTabHelperTest,
       SuspendsAndRePresentsAcrossVisibilityChangesWithoutDoubleLoggingShown) {
  base::HistogramTester histogram_tester;
  const GURL url(kSuspiciousUrl);

  StartMainFrameNavigation(url);
  tab_helper()->OnSuspiciousSiteWarningTriggered(MakeSuspiciousResource(url));
  client_.run_sync_callbacks();
  client_.run_async_callbacks();
  CommitMainFrameNavigation(url);

  EXPECT_EQ(delegate_.showCount, 1u);
  EXPECT_EQ(delegate_.dismissCount, 0u);

  web_state_->WasHidden();
  EXPECT_EQ(delegate_.dismissCount, 1u);
  EXPECT_FALSE(delegate_.warningVisible);

  // If the coordinator notifies `OnWarningDismissedBySystem` during a
  // programmatic hide, it must be ignored.
  tab_helper()->OnWarningDismissedBySystem();
  histogram_tester.ExpectTotalCount(kWarningOutcomeHistogram, 0);

  web_state_->WasShown();
  EXPECT_EQ(delegate_.showCount, 2u);
  EXPECT_TRUE(delegate_.warningVisible);
  histogram_tester.ExpectUniqueSample(
      kUserInteractionHistogram,
      safe_browsing::SuspiciousSiteWarningUserInteraction::kShown, 1);
}

// Tests that clicking "Back to safety" skips contiguous back items sharing the
// suspicious host and navigates to the most recent item with a different host.
TEST_F(SuspiciousSiteTabHelperTest, BackToSafetyNavigatesToMostRecentSafeHost) {
  base::HistogramTester histogram_tester;
  CompleteSafeNavigation(GURL(kSafeUrl));
  CompleteSafeNavigation(GURL(kSuspiciousUrl));

  const GURL second_suspicious_url(kSameHostSuspiciousUrl2);
  StartMainFrameNavigation(second_suspicious_url);
  tab_helper()->OnSuspiciousSiteWarningTriggered(
      MakeSuspiciousResource(second_suspicious_url));
  client_.run_sync_callbacks();
  client_.run_async_callbacks();
  CommitMainFrameNavigation(second_suspicious_url);

  ASSERT_EQ(navigation_manager_->GetLastCommittedItemIndex(), 2);
  ASSERT_EQ(delegate_.showCount, 1u);

  tab_helper()->OnBackToSafetyClicked();

  // Index 1 shares `kSuspiciousHost`, so `OnBackToSafetyClicked` must jump back
  // to index 0 (`kSafeUrl`).
  EXPECT_EQ(navigation_manager_->GetLastCommittedItemIndex(), 0);
  histogram_tester.ExpectBucketCount(
      kUserInteractionHistogram,
      safe_browsing::SuspiciousSiteWarningUserInteraction::kShown, 1);
  histogram_tester.ExpectBucketCount(
      kUserInteractionHistogram,
      safe_browsing::SuspiciousSiteWarningUserInteraction::kBackToSafetyButton,
      1);
  histogram_tester.ExpectUniqueSample(
      kWarningOutcomeHistogram,
      safe_browsing::SuspiciousSiteWarningOutcome::kAdhered, 1);
}

// Tests that clicking "Back to safety" loads `kChromeUINewTabURL` when no prior
// back item with a different host exists.
TEST_F(SuspiciousSiteTabHelperTest,
       BackToSafetyLoadsNewTabPageWhenNoSafeBackItemExists) {
  base::HistogramTester histogram_tester;
  const GURL url(kSuspiciousUrl);

  StartMainFrameNavigation(url);
  tab_helper()->OnSuspiciousSiteWarningTriggered(MakeSuspiciousResource(url));
  client_.run_sync_callbacks();
  client_.run_async_callbacks();
  CommitMainFrameNavigation(url);

  ASSERT_EQ(delegate_.showCount, 1u);
  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  tab_helper()->OnBackToSafetyClicked();

  EXPECT_TRUE(navigation_manager_->LoadURLWithParamsWasCalled());
  ASSERT_TRUE(navigation_manager_->GetLastLoadURLWithParams().has_value());
  EXPECT_EQ(navigation_manager_->GetLastLoadURLWithParams()->url,
            GURL(kChromeUINewTabURL));
  histogram_tester.ExpectBucketCount(
      kUserInteractionHistogram,
      safe_browsing::SuspiciousSiteWarningUserInteraction::kBackToSafetyButton,
      1);
  histogram_tester.ExpectUniqueSample(
      kWarningOutcomeHistogram,
      safe_browsing::SuspiciousSiteWarningOutcome::kAdhered, 1);
}

// Tests that clicking "Mark as safe" adds the committed host to the 30-day
// allowlist and records `kMarkAsSafe` and `kBypassed`.
TEST_F(SuspiciousSiteTabHelperTest, MarkAsSafeAllowlistsHostAndLogsBypassed) {
  base::HistogramTester histogram_tester;
  const GURL url(kSuspiciousUrl);

  StartMainFrameNavigation(url);
  tab_helper()->OnSuspiciousSiteWarningTriggered(MakeSuspiciousResource(url));
  client_.run_sync_callbacks();
  client_.run_async_callbacks();
  CommitMainFrameNavigation(url);

  ASSERT_EQ(delegate_.showCount, 1u);

  tab_helper()->OnMarkAsSafeClicked();

  safe_browsing::SuspiciousSiteWarningAllowlist allowlist(
      host_content_settings_map());
  EXPECT_TRUE(allowlist.IsSiteAllowedForHost(std::string(kSuspiciousHost)));
  histogram_tester.ExpectBucketCount(
      kUserInteractionHistogram,
      safe_browsing::SuspiciousSiteWarningUserInteraction::kMarkAsSafe, 1);
  histogram_tester.ExpectUniqueSample(
      kWarningOutcomeHistogram,
      safe_browsing::SuspiciousSiteWarningOutcome::kBypassed, 1);
}

// Tests that an external system dismissal of the visible warning records
// `kDismissedBySystem`.
TEST_F(SuspiciousSiteTabHelperTest,
       WarningDismissedBySystemLogsDismissedBySystem) {
  base::HistogramTester histogram_tester;
  const GURL url(kSuspiciousUrl);

  StartMainFrameNavigation(url);
  tab_helper()->OnSuspiciousSiteWarningTriggered(MakeSuspiciousResource(url));
  client_.run_sync_callbacks();
  client_.run_async_callbacks();
  CommitMainFrameNavigation(url);

  ASSERT_EQ(delegate_.showCount, 1u);

  tab_helper()->OnWarningDismissedBySystem();

  histogram_tester.ExpectUniqueSample(
      kUserInteractionHistogram,
      safe_browsing::SuspiciousSiteWarningUserInteraction::kShown, 1);
  histogram_tester.ExpectUniqueSample(
      kWarningOutcomeHistogram,
      safe_browsing::SuspiciousSiteWarningOutcome::kDismissedBySystem, 1);
}

// Tests that manually navigating to another page while the warning is shown
// dismisses the warning and records `kManualNavigation` and `kAdhered`.
TEST_F(SuspiciousSiteTabHelperTest, ManualNavigationAwayAfterShownLogsAdhered) {
  base::HistogramTester histogram_tester;
  const GURL url(kSuspiciousUrl);

  StartMainFrameNavigation(url);
  tab_helper()->OnSuspiciousSiteWarningTriggered(MakeSuspiciousResource(url));
  client_.run_sync_callbacks();
  client_.run_async_callbacks();
  CommitMainFrameNavigation(url);

  ASSERT_EQ(delegate_.showCount, 1u);
  EXPECT_EQ(delegate_.dismissCount, 0u);

  CompleteSafeNavigation(GURL(kOtherSafeUrl));

  EXPECT_EQ(delegate_.dismissCount, 1u);
  histogram_tester.ExpectBucketCount(
      kUserInteractionHistogram,
      safe_browsing::SuspiciousSiteWarningUserInteraction::kManualNavigation,
      1);
  histogram_tester.ExpectUniqueSample(
      kWarningOutcomeHistogram,
      safe_browsing::SuspiciousSiteWarningOutcome::kAdhered, 1);
}

// Tests that closing the tab while a warning is active records `kCloseTab` and
// `kAdhered`.
TEST_F(SuspiciousSiteTabHelperTest,
       WebStateDestroyedAfterShownLogsCloseTabAndAdhered) {
  base::HistogramTester histogram_tester;
  const GURL url(kSuspiciousUrl);

  StartMainFrameNavigation(url);
  tab_helper()->OnSuspiciousSiteWarningTriggered(MakeSuspiciousResource(url));
  client_.run_sync_callbacks();
  client_.run_async_callbacks();
  CommitMainFrameNavigation(url);

  ASSERT_EQ(delegate_.showCount, 1u);

  navigation_manager_ = nullptr;
  web_state_.reset();

  histogram_tester.ExpectBucketCount(
      kUserInteractionHistogram,
      safe_browsing::SuspiciousSiteWarningUserInteraction::kCloseTab, 1);
  histogram_tester.ExpectUniqueSample(
      kWarningOutcomeHistogram,
      safe_browsing::SuspiciousSiteWarningOutcome::kAdhered, 1);
}

// Tests that if the delegate refuses presentation (returns NO), `kShown` is not
// recorded and the warning can still be shown once presentation becomes
// possible.
TEST_F(SuspiciousSiteTabHelperTest,
       DoesNotRecordShownWhenDelegateCannotPresent) {
  base::HistogramTester histogram_tester;
  const GURL url(kSuspiciousUrl);
  delegate_.canShowWarning = NO;

  StartMainFrameNavigation(url);
  tab_helper()->OnSuspiciousSiteWarningTriggered(MakeSuspiciousResource(url));
  client_.run_sync_callbacks();
  client_.run_async_callbacks();
  CommitMainFrameNavigation(url);

  EXPECT_EQ(delegate_.showCount, 0u);
  EXPECT_FALSE(delegate_.warningVisible);
  histogram_tester.ExpectTotalCount(kUserInteractionHistogram, 0);

  // Once the delegate can present, re-showing the tab presents the warning and
  // records `kShown`.
  delegate_.canShowWarning = YES;
  web_state_->WasHidden();
  web_state_->WasShown();
  EXPECT_EQ(delegate_.showCount, 1u);
  EXPECT_TRUE(delegate_.warningVisible);
  histogram_tester.ExpectUniqueSample(
      kUserInteractionHistogram,
      safe_browsing::SuspiciousSiteWarningUserInteraction::kShown, 1);
}

// Tests that a suspicious site warning triggered on an intermediate hop is
// suppressed when the navigation redirects to a different host
// (crbug.com/553253227).
TEST_F(SuspiciousSiteTabHelperTest, SuppressesWarningOnCrossHostRedirect) {
  base::HistogramTester histogram_tester;
  const GURL flagged_url(kSuspiciousUrl);
  const GURL clean_url(kSafeUrl);

  StartMainFrameNavigation(flagged_url);
  tab_helper()->OnSuspiciousSiteWarningTriggered(
      MakeSuspiciousResource(flagged_url));
  client_.run_sync_callbacks();
  client_.run_async_callbacks();

  // Simulate a server-side redirect from `flagged_url` to `clean_url`.
  // In `WKWebView`, `ShouldAllowRequest` runs for the redirect target before
  // `DidRedirectNavigation`.
  const web::WebStatePolicyDecider::RequestInfo request_info(
      ui::PageTransition::PAGE_TRANSITION_TYPED,
      /*target_frame_is_main=*/true,
      /*target_frame_is_cross_origin=*/true,
      /*target_window_is_cross_origin=*/false,
      /*is_user_initiated=*/true, /*user_tapped_recently=*/true,
      /*source_frame_origin=*/std::nullopt);
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      decision_future;
  web_state_->ShouldAllowRequest(
      [NSURLRequest requestWithURL:net::NSURLWithGURL(clean_url)], request_info,
      decision_future.GetCallback());
  EXPECT_TRUE(decision_future.Wait());
  navigation_context_->SetUrl(clean_url);
  web_state_->OnNavigationRedirected(navigation_context_.get());
  client_.run_sync_callbacks();
  client_.run_async_callbacks();

  CommitMainFrameNavigation(clean_url);

  ASSERT_EQ(SafeBrowsingTabHelper::FromWebState(web_state_.get())
                ->GetRedirectChain()
                .size(),
            2u);
  EXPECT_EQ(delegate_.showCount, 0u);
  EXPECT_FALSE(delegate_.warningVisible);
  histogram_tester.ExpectTotalCount(kUserInteractionHistogram, 0);
  histogram_tester.ExpectTotalCount(kWarningOutcomeHistogram, 0);
  EXPECT_FALSE(
      safe_browsing::SuspiciousSiteWarningAllowlist(host_content_settings_map())
          .IsSiteAllowedForHost(std::string(clean_url.host())));
}

// Tests that a suspicious site warning still displays when a flagged URL
// redirects to the same host (e.g., an HTTP-to-HTTPS upgrade).
TEST_F(SuspiciousSiteTabHelperTest, ShowsWarningOnSameHostSchemeRedirect) {
  base::HistogramTester histogram_tester;
  const GURL flagged_url("http://suspicious.chromium.test/lure");
  const GURL upgraded_url("https://suspicious.chromium.test/landing");

  StartMainFrameNavigation(flagged_url);
  tab_helper()->OnSuspiciousSiteWarningTriggered(
      MakeSuspiciousResource(flagged_url));
  client_.run_sync_callbacks();
  client_.run_async_callbacks();

  const web::WebStatePolicyDecider::RequestInfo request_info(
      ui::PageTransition::PAGE_TRANSITION_TYPED,
      /*target_frame_is_main=*/true,
      /*target_frame_is_cross_origin=*/true,
      /*target_window_is_cross_origin=*/false,
      /*is_user_initiated=*/true, /*user_tapped_recently=*/true,
      /*source_frame_origin=*/std::nullopt);
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      decision_future;
  web_state_->ShouldAllowRequest(
      [NSURLRequest requestWithURL:net::NSURLWithGURL(upgraded_url)],
      request_info, decision_future.GetCallback());
  EXPECT_TRUE(decision_future.Wait());
  navigation_context_->SetUrl(upgraded_url);
  web_state_->OnNavigationRedirected(navigation_context_.get());
  client_.run_sync_callbacks();
  client_.run_async_callbacks();

  CommitMainFrameNavigation(upgraded_url);

  ASSERT_EQ(SafeBrowsingTabHelper::FromWebState(web_state_.get())
                ->GetRedirectChain()
                .size(),
            2u);
  EXPECT_EQ(delegate_.showCount, 1u);
  EXPECT_TRUE(delegate_.warningVisible);
  histogram_tester.ExpectUniqueSample(
      kUserInteractionHistogram,
      safe_browsing::SuspiciousSiteWarningUserInteraction::kShown, 1);
}

// Tests that when both hops of a cross-host redirect are flagged and their
// async checks complete out of order (destination first, earlier hop second),
// the warning still shows for the flagged committed host and "Mark as safe"
// allowlists only the committed host.
TEST_F(SuspiciousSiteTabHelperTest,
       ShowsWarningOnOutOfOrderConcurrentFlaggedRedirectHops) {
  base::HistogramTester histogram_tester;
  const GURL hop1_url("https://hop1.suspicious.chromium.test/lure");
  const GURL hop2_url("https://hop2.suspicious.chromium.test/landing");

  StartMainFrameNavigation(hop1_url);

  const web::WebStatePolicyDecider::RequestInfo request_info(
      ui::PageTransition::PAGE_TRANSITION_TYPED,
      /*target_frame_is_main=*/true,
      /*target_frame_is_cross_origin=*/true,
      /*target_window_is_cross_origin=*/false,
      /*is_user_initiated=*/true, /*user_tapped_recently=*/true,
      /*source_frame_origin=*/std::nullopt);
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      decision_future;
  web_state_->ShouldAllowRequest(
      [NSURLRequest requestWithURL:net::NSURLWithGURL(hop2_url)], request_info,
      decision_future.GetCallback());
  EXPECT_TRUE(decision_future.Wait());
  navigation_context_->SetUrl(hop2_url);
  web_state_->OnNavigationRedirected(navigation_context_.get());

  // Sync checks finish and the navigation commits while both async checks are
  // still in flight.
  client_.run_sync_callbacks();
  CommitMainFrameNavigation(hop2_url);
  ASSERT_EQ(SafeBrowsingTabHelper::FromWebState(web_state_.get())
                ->GetRedirectChain()
                .size(),
            2u);

  // Destination hop's verdict arrives first (deferred while hop1's async check
  // is still pending), followed by hop1's verdict arriving second.
  tab_helper()->OnSuspiciousSiteWarningTriggered(
      MakeSuspiciousResource(hop2_url));
  EXPECT_EQ(delegate_.showCount, 0u);
  tab_helper()->OnSuspiciousSiteWarningTriggered(
      MakeSuspiciousResource(hop1_url));
  EXPECT_EQ(delegate_.showCount, 0u);

  client_.run_async_callbacks();

  EXPECT_EQ(delegate_.showCount, 1u);
  EXPECT_TRUE(delegate_.warningVisible);
  histogram_tester.ExpectUniqueSample(
      kUserInteractionHistogram,
      safe_browsing::SuspiciousSiteWarningUserInteraction::kShown, 1);

  tab_helper()->OnMarkAsSafeClicked();
  safe_browsing::SuspiciousSiteWarningAllowlist allowlist(
      host_content_settings_map());
  EXPECT_TRUE(allowlist.IsSiteAllowedForHost(std::string(hop2_url.host())));
  EXPECT_FALSE(allowlist.IsSiteAllowedForHost(std::string(hop1_url.host())));
}

// Tests that a clean-to-flagged cross-host redirect still presents the warning
// for the flagged destination host.
TEST_F(SuspiciousSiteTabHelperTest,
       ShowsWarningOnCleanToFlaggedCrossHostRedirect) {
  base::HistogramTester histogram_tester;
  const GURL clean_url(kSafeUrl);
  const GURL flagged_url(kSuspiciousUrl);

  StartMainFrameNavigation(clean_url);
  client_.run_sync_callbacks();
  client_.run_async_callbacks();

  const web::WebStatePolicyDecider::RequestInfo request_info(
      ui::PageTransition::PAGE_TRANSITION_TYPED,
      /*target_frame_is_main=*/true,
      /*target_frame_is_cross_origin=*/true,
      /*target_window_is_cross_origin=*/false,
      /*is_user_initiated=*/true, /*user_tapped_recently=*/true,
      /*source_frame_origin=*/std::nullopt);
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      decision_future;
  web_state_->ShouldAllowRequest(
      [NSURLRequest requestWithURL:net::NSURLWithGURL(flagged_url)],
      request_info, decision_future.GetCallback());
  EXPECT_TRUE(decision_future.Wait());
  navigation_context_->SetUrl(flagged_url);
  web_state_->OnNavigationRedirected(navigation_context_.get());
  tab_helper()->OnSuspiciousSiteWarningTriggered(
      MakeSuspiciousResource(flagged_url));
  client_.run_sync_callbacks();
  client_.run_async_callbacks();

  CommitMainFrameNavigation(flagged_url);

  ASSERT_EQ(SafeBrowsingTabHelper::FromWebState(web_state_.get())
                ->GetRedirectChain()
                .size(),
            2u);
  EXPECT_EQ(delegate_.showCount, 1u);
  EXPECT_TRUE(delegate_.warningVisible);
  histogram_tester.ExpectUniqueSample(
      kUserInteractionHistogram,
      safe_browsing::SuspiciousSiteWarningUserInteraction::kShown, 1);
}

// Tests that a stale trigger from an unrelated/cancelled navigation does not
// dismiss an already-shown warning or record spurious metrics.
TEST_F(SuspiciousSiteTabHelperTest, IgnoresStaleTriggerWhileWarningIsShown) {
  base::HistogramTester histogram_tester;
  const GURL url(kSuspiciousUrl);

  StartMainFrameNavigation(url);
  tab_helper()->OnSuspiciousSiteWarningTriggered(MakeSuspiciousResource(url));
  client_.run_sync_callbacks();
  client_.run_async_callbacks();
  CommitMainFrameNavigation(url);

  ASSERT_EQ(delegate_.showCount, 1u);
  ASSERT_TRUE(delegate_.warningVisible);

  tab_helper()->OnSuspiciousSiteWarningTriggered(
      MakeSuspiciousResource(GURL("https://stale.chromium.test/old")));

  EXPECT_EQ(delegate_.dismissCount, 0u);
  EXPECT_TRUE(delegate_.warningVisible);
  histogram_tester.ExpectUniqueSample(
      kUserInteractionHistogram,
      safe_browsing::SuspiciousSiteWarningUserInteraction::kShown, 1);
  histogram_tester.ExpectTotalCount(kWarningOutcomeHistogram, 0);
}
