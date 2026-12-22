// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/blocked_content/ad_script_navigation_throttle.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/memory/raw_ptr.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/page_load_metrics/browser/metrics_web_contents_observer.h"
#include "components/page_load_metrics/browser/test_metrics_web_contents_observer_embedder.h"
#include "content/public/browser/navigation_throttle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/mock_navigation_handle.h"
#include "content/public/test/mock_navigation_throttle_registry.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "extensions/buildflags/buildflags.h"
#include "services/network/public/mojom/source_location.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/devtools/inspector_issue.mojom.h"
#include "third_party/blink/public/mojom/use_counter/metrics/web_feature.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace {

constexpr char kStartVisibilityHistogram[] =
    "Navigation.AdScriptMainFrameNavigation.WithoutUserGesture."
    "StartVisibility";

class TestNavigationHandle : public content::MockNavigationHandle {
 public:
  TestNavigationHandle(const GURL& url,
                       content::RenderFrameHost* render_frame_host)
      : content::MockNavigationHandle(url, render_frame_host) {}

  ~TestNavigationHandle() override = default;

  content::MockNavigationThrottleRegistry& registry() { return registry_; }

  void set_started_by_ad(bool started_by_ad) { started_by_ad_ = started_by_ad; }
  bool StartedByAd() override { return started_by_ad_; }

  void set_started_with_transient_activation(bool val) {
    started_with_transient_activation_ = val;
  }
  bool StartedWithTransientActivation() override {
    return started_with_transient_activation_;
  }

  void set_is_navigating_from_initial_empty_document(bool val) {
    is_navigating_from_initial_empty_document_ = val;
  }
  bool IsNavigatingFromInitialEmptyDocument() const override {
    return is_navigating_from_initial_empty_document_;
  }

  void set_origin_to_commit(std::optional<url::Origin> origin_to_commit) {
    origin_to_commit_ = std::move(origin_to_commit);
    has_custom_origin_to_commit_ = true;
  }
  std::optional<url::Origin> GetOriginToCommit() override {
    if (has_custom_origin_to_commit_) {
      return origin_to_commit_;
    }
    return url::Origin::Create(GetURL());
  }

 private:
  bool started_by_ad_ = false;
  bool started_with_transient_activation_ = false;
  bool is_navigating_from_initial_empty_document_ = false;
  bool has_custom_origin_to_commit_ = false;
  std::optional<url::Origin> origin_to_commit_;
  content::MockNavigationThrottleRegistry registry_{this};
};

}  // namespace

class AdScriptNavigationThrottleTest : public ChromeRenderViewHostTestHarness {
 public:
  explicit AdScriptNavigationThrottleTest(bool enable_intervention = true) {
    feature_list_.InitWithFeatureState(
        kBlockAdScriptMainFrameNavigationsWithoutUserGesture,
        enable_intervention);
  }

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    auto embedder_interface = std::make_unique<
        page_load_metrics::TestMetricsWebContentsObserverEmbedder>();
    embedder_interface_ = embedder_interface.get();
    auto* observer =
        page_load_metrics::MetricsWebContentsObserver::CreateForWebContents(
            web_contents(), std::move(embedder_interface));
    observer->OnVisibilityChanged(content::Visibility::VISIBLE);
  }

  void TearDown() override {
    embedder_interface_ = nullptr;
    initiator_subframe_ = nullptr;
    ChromeRenderViewHostTestHarness::TearDown();
  }

  std::unique_ptr<AdScriptNavigationThrottle> CreateThrottle(
      TestNavigationHandle* handle) {
    return std::make_unique<AdScriptNavigationThrottle>(handle->registry());
  }

  void NavigateToInitialPage() {
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents(), GURL("https://a.com/page"));
  }

  void HideWebContents() {
    web_contents()->UpdateWebContentsVisibility(content::Visibility::VISIBLE);
    web_contents()->UpdateWebContentsVisibility(content::Visibility::HIDDEN);
  }

  std::unique_ptr<TestNavigationHandle> CreateAdNavigation(
      const GURL& target_url) {
    content::RenderFrameHostTester::For(main_rfh())
        ->InitializeRenderFrameIfNeeded();
    initiator_subframe_ = content::RenderFrameHostTester::For(main_rfh())
                              ->AppendChild("initiator");

    auto handle =
        std::make_unique<TestNavigationHandle>(target_url, main_rfh());
    handle->set_initiator_frame_token(&initiator_subframe_->GetFrameToken());
    handle->set_initiator_process_id(
        initiator_subframe_->GetProcess()->GetID());
    handle->set_is_renderer_initiated(true);
    handle->set_started_by_ad(true);
    handle->set_initiator_origin(url::Origin::Create(GURL("https://a.com")));
    handle->set_source_location(
        network::mojom::SourceLocation("https://a.com/ad.js", 42, 10));
    return handle;
  }

  struct ExpectedSignals {
    int main_frame_issues = 0;
    int initiator_issues = 0;
    size_t main_frame_reports = 0;
    size_t initiator_reports = 0;
    std::optional<std::string> source_url = "https://a.com/ad.js";
    uint32_t source_line = 41u;
    uint32_t source_column = 9u;
  };

  void ExpectSignals(const ExpectedSignals& expected) {
    auto count_ad_nav_issues = [](content::RenderFrameHostTester* tester) {
      int count = 0;
      for (const auto& issue : tester->GetGenericIssues()) {
        if (issue->error_type ==
            blink::mojom::GenericIssueErrorType::
                kAdScriptMainFrameNavigationWithoutUserGesture) {
          ++count;
        }
      }
      return count;
    };
    auto check_issue_details = [&](content::RenderFrameHost* rfh) {
      auto* tester = content::RenderFrameHostTester::For(rfh);
      const auto& issues = tester->GetGenericIssues();
      ASSERT_FALSE(issues.empty());
      EXPECT_EQ(blink::mojom::GenericIssueErrorType::
                    kAdScriptMainFrameNavigationWithoutUserGesture,
                issues.back()->error_type);
      EXPECT_EQ(rfh->GetDevToolsFrameToken().ToString(),
                issues.back()->frame_id);
      if (expected.source_url) {
        ASSERT_TRUE(issues.back()->source_code_location);
        EXPECT_EQ(*expected.source_url,
                  issues.back()->source_code_location->url);
        EXPECT_EQ(expected.source_line,
                  issues.back()->source_code_location->line);
        EXPECT_EQ(expected.source_column,
                  issues.back()->source_code_location->column);
      } else {
        EXPECT_FALSE(issues.back()->source_code_location);
      }
    };

    auto* main_tester = content::RenderFrameHostTester::For(main_rfh());
    EXPECT_EQ(expected.main_frame_issues, count_ad_nav_issues(main_tester));
    if (expected.main_frame_issues > 0) {
      check_issue_details(main_rfh());
    }
    EXPECT_EQ(expected.main_frame_reports,
              main_tester->GetInterventionReports().size());

    ASSERT_TRUE(initiator_subframe_);
    auto* initiator_tester =
        content::RenderFrameHostTester::For(initiator_subframe_);
    EXPECT_EQ(expected.initiator_issues, count_ad_nav_issues(initiator_tester));
    if (expected.initiator_issues > 0) {
      check_issue_details(initiator_subframe_);
    }
    EXPECT_EQ(expected.initiator_reports,
              initiator_tester->GetInterventionReports().size());
  }

 protected:
  bool HasRecordedUseCounter() const {
    for (const auto& feature : embedder_interface_->observed_features()) {
      if (feature.type() == blink::mojom::UseCounterFeatureType::kWebFeature &&
          feature.value() ==
              static_cast<uint32_t>(
                  blink::mojom::WebFeature::
                      kAdScriptMainFrameNavigationWithoutUserGesture)) {
        return true;
      }
    }
    return false;
  }

  base::test::ScopedFeatureList feature_list_;
  raw_ptr<content::RenderFrameHost> initiator_subframe_ = nullptr;
  raw_ptr<page_load_metrics::TestMetricsWebContentsObserverEmbedder>
      embedder_interface_ = nullptr;
};

class AdScriptNavigationThrottleDisabledTest
    : public AdScriptNavigationThrottleTest {
 public:
  AdScriptNavigationThrottleDisabledTest()
      : AdScriptNavigationThrottleTest(/*enable_intervention=*/false) {}
};

TEST_F(AdScriptNavigationThrottleTest, MaybeCreateAndAdd) {
  content::MockNavigationHandle handle(GURL("https://example.com"), main_rfh());
  content::MockNavigationThrottleRegistry registry(
      &handle,
      content::MockNavigationThrottleRegistry::RegistrationMode::kHold);

  AdScriptNavigationThrottle::MaybeCreateAndAdd(registry);
  EXPECT_TRUE(registry.ContainsHeldThrottle("AdScriptNavigationThrottle"));
}

TEST_F(AdScriptNavigationThrottleTest, MaybeCreateAndAdd_Subframe) {
  content::MockNavigationHandle handle(GURL("https://example.com"), main_rfh());
  handle.set_is_in_primary_main_frame(false);
  content::MockNavigationThrottleRegistry registry(
      &handle,
      content::MockNavigationThrottleRegistry::RegistrationMode::kHold);

  AdScriptNavigationThrottle::MaybeCreateAndAdd(registry);
  EXPECT_FALSE(registry.ContainsHeldThrottle("AdScriptNavigationThrottle"));
}

TEST_F(AdScriptNavigationThrottleTest, Allowed_BrowserInitiated) {
  NavigateToInitialPage();

  auto handle = CreateAdNavigation(GURL("https://b.com/target"));
  handle->set_is_renderer_initiated(false);
  auto throttle = CreateThrottle(handle.get());

  base::HistogramTester histograms;
  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle->WillProcessResponse());
  histograms.ExpectTotalCount(kStartVisibilityHistogram, 0);
  EXPECT_FALSE(HasRecordedUseCounter());
  ExpectSignals({});
}

TEST_F(AdScriptNavigationThrottleTest, Allowed_NonAdNavigation) {
  NavigateToInitialPage();

  auto handle = CreateAdNavigation(GURL("https://b.com/target"));
  handle->set_started_by_ad(false);
  auto throttle = CreateThrottle(handle.get());

  base::HistogramTester histograms;
  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle->WillProcessResponse());
  histograms.ExpectTotalCount(kStartVisibilityHistogram, 0);
  EXPECT_FALSE(HasRecordedUseCounter());
  ExpectSignals({});
}

TEST_F(AdScriptNavigationThrottleTest, Allowed_StartedWithTransientActivation) {
  NavigateToInitialPage();

  auto handle = CreateAdNavigation(GURL("https://b.com/target"));
  handle->set_started_with_transient_activation(true);
  auto throttle = CreateThrottle(handle.get());

  base::HistogramTester histograms;
  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle->WillProcessResponse());
  histograms.ExpectTotalCount(kStartVisibilityHistogram, 0);
  EXPECT_FALSE(HasRecordedUseCounter());
  ExpectSignals({});
}

TEST_F(AdScriptNavigationThrottleTest, Allowed_NoOriginToCommit) {
  NavigateToInitialPage();

  // `GetOriginToCommit()` returns `std::nullopt` for responses that do not
  // commit a document (such as downloads or HTTP 204/205 responses).
  auto handle = CreateAdNavigation(GURL("https://b.com/target"));
  handle->set_origin_to_commit(std::nullopt);
  auto throttle = CreateThrottle(handle.get());

  base::HistogramTester histograms;
  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle->WillProcessResponse());
  histograms.ExpectTotalCount(kStartVisibilityHistogram, 0);
  EXPECT_FALSE(HasRecordedUseCounter());
  ExpectSignals({});
}

TEST_F(AdScriptNavigationThrottleTest, Allowed_SameSite) {
  NavigateToInitialPage();

  auto handle = CreateAdNavigation(GURL("https://sub.a.com/target"));
  auto throttle = CreateThrottle(handle.get());

  base::HistogramTester histograms;
  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle->WillProcessResponse());
  histograms.ExpectTotalCount(kStartVisibilityHistogram, 0);
  EXPECT_FALSE(HasRecordedUseCounter());
  ExpectSignals({});
}

TEST_F(AdScriptNavigationThrottleTest, Allowed_SameSiteBlobUrl) {
  NavigateToInitialPage();

  auto handle = CreateAdNavigation(GURL("blob:https://a.com/some-uuid"));
  auto throttle = CreateThrottle(handle.get());

  base::HistogramTester histograms;
  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle->WillProcessResponse());
  histograms.ExpectTotalCount(kStartVisibilityHistogram, 0);
  EXPECT_FALSE(HasRecordedUseCounter());
  ExpectSignals({});
}

TEST_F(AdScriptNavigationThrottleTest,
       Allowed_NavigatingFromInitialEmptyDocument) {
  auto handle = CreateAdNavigation(GURL("https://b.com/target"));
  handle->set_is_navigating_from_initial_empty_document(true);
  auto throttle = CreateThrottle(handle.get());

  base::HistogramTester histograms;
  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle->WillProcessResponse());
  histograms.ExpectTotalCount(kStartVisibilityHistogram, 0);
  EXPECT_FALSE(HasRecordedUseCounter());
  ExpectSignals({});
}

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
TEST_F(AdScriptNavigationThrottleTest, Allowed_ExtensionSchemeTarget) {
  NavigateToInitialPage();

  auto handle = CreateAdNavigation(
      GURL("chrome-extension://abcdefghijklmnopqrstuvwxyzabcdef/page.html"));
  auto throttle = CreateThrottle(handle.get());

  base::HistogramTester histograms;
  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle->WillProcessResponse());
  histograms.ExpectTotalCount(kStartVisibilityHistogram, 0);
  EXPECT_FALSE(HasRecordedUseCounter());
  ExpectSignals({});
}

TEST_F(AdScriptNavigationThrottleTest, Allowed_ExtensionSchemeSource) {
  NavigateToInitialPage();
  content::WebContentsTester::For(web_contents())
      ->SetLastCommittedURL(GURL(
          "chrome-extension://abcdefghijklmnopqrstuvwxyzabcdef/page.html"));

  auto handle = CreateAdNavigation(GURL("https://b.com/target"));
  auto throttle = CreateThrottle(handle.get());

  base::HistogramTester histograms;
  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle->WillProcessResponse());
  histograms.ExpectTotalCount(kStartVisibilityHistogram, 0);
  EXPECT_FALSE(HasRecordedUseCounter());
  ExpectSignals({});
}
#endif

TEST_F(AdScriptNavigationThrottleTest,
       Blocked_CrossSiteToPage_EvenIfSameSiteToInitiatorOrigin) {
  // Top-level page is a.com.
  NavigateToInitialPage();

  // Ad iframe from b.com navigates main frame to b.com/target without gesture.
  auto handle = CreateAdNavigation(GURL("https://b.com/target"));
  content::RenderFrameHost* old_subframe = initiator_subframe_;
  initiator_subframe_ = nullptr;
  initiator_subframe_ =
      content::NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("https://b.com/ad"), old_subframe);
  handle->set_initiator_frame_token(&initiator_subframe_->GetFrameToken());
  handle->set_initiator_process_id(initiator_subframe_->GetProcess()->GetID());
  handle->set_initiator_origin(url::Origin::Create(GURL("https://b.com")));
  auto throttle = CreateThrottle(handle.get());

  base::HistogramTester histograms;
  EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
            throttle->WillProcessResponse());
  histograms.ExpectUniqueSample(kStartVisibilityHistogram, true, 1);
  EXPECT_TRUE(HasRecordedUseCounter());
  // Both the cross-origin initiator (b.com) and the main frame (a.com) should
  // receive the intervention report.
  ExpectSignals(
      {.initiator_issues = 1, .main_frame_reports = 1, .initiator_reports = 1});
}

TEST_F(AdScriptNavigationThrottleDisabledTest, Disabled_Foreground) {
  NavigateToInitialPage();

  auto handle = CreateAdNavigation(GURL("https://b.com/target"));
  auto throttle = CreateThrottle(handle.get());

  base::HistogramTester histograms;
  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle->WillProcessResponse());
  histograms.ExpectUniqueSample(kStartVisibilityHistogram, true, 1);
  EXPECT_TRUE(HasRecordedUseCounter());
  ExpectSignals({});
}

TEST_F(AdScriptNavigationThrottleDisabledTest, Disabled_Background) {
  NavigateToInitialPage();
  HideWebContents();

  auto handle = CreateAdNavigation(GURL("https://b.com/target"));
  auto throttle = CreateThrottle(handle.get());

  base::HistogramTester histograms;
  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle->WillProcessResponse());
  histograms.ExpectUniqueSample(kStartVisibilityHistogram, false, 1);
  EXPECT_TRUE(HasRecordedUseCounter());
  ExpectSignals({});
}

TEST_F(AdScriptNavigationThrottleDisabledTest, Disabled_OnServerRedirect) {
  NavigateToInitialPage();

  auto handle = CreateAdNavigation(GURL("https://sub.a.com/start"));
  auto throttle = CreateThrottle(handle.get());

  base::HistogramTester histograms;
  EXPECT_EQ(content::NavigationThrottle::PROCEED, throttle->WillStartRequest());
  histograms.ExpectTotalCount(kStartVisibilityHistogram, 0);
  EXPECT_FALSE(HasRecordedUseCounter());
  ExpectSignals({});

  handle->set_url(GURL("https://b.com/redirected"));
  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle->WillRedirectRequest());
  histograms.ExpectTotalCount(kStartVisibilityHistogram, 0);
  EXPECT_FALSE(HasRecordedUseCounter());
  ExpectSignals({});

  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle->WillProcessResponse());
  histograms.ExpectUniqueSample(kStartVisibilityHistogram, true, 1);
  EXPECT_TRUE(HasRecordedUseCounter());
  ExpectSignals({});
}

TEST_F(AdScriptNavigationThrottleTest, Blocked_Foreground) {
  NavigateToInitialPage();

  auto handle = CreateAdNavigation(GURL("https://b.com/target"));
  auto throttle = CreateThrottle(handle.get());

  base::HistogramTester histograms;
  EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
            throttle->WillProcessResponse());
  histograms.ExpectUniqueSample(kStartVisibilityHistogram, true, 1);
  EXPECT_TRUE(HasRecordedUseCounter());
  ExpectSignals(
      {.initiator_issues = 1, .main_frame_reports = 1, .initiator_reports = 1});
}

TEST_F(AdScriptNavigationThrottleTest, Blocked_OnServerRedirect) {
  NavigateToInitialPage();

  auto handle = CreateAdNavigation(GURL("https://sub.a.com/start"));
  auto throttle = CreateThrottle(handle.get());

  base::HistogramTester histograms;
  EXPECT_EQ(content::NavigationThrottle::PROCEED, throttle->WillStartRequest());
  histograms.ExpectTotalCount(kStartVisibilityHistogram, 0);
  EXPECT_FALSE(HasRecordedUseCounter());
  ExpectSignals({});

  handle->set_url(GURL("https://b.com/redirected"));
  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle->WillRedirectRequest());
  histograms.ExpectTotalCount(kStartVisibilityHistogram, 0);
  EXPECT_FALSE(HasRecordedUseCounter());
  ExpectSignals({});

  EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
            throttle->WillProcessResponse());
  histograms.ExpectUniqueSample(kStartVisibilityHistogram, true, 1);
  EXPECT_TRUE(HasRecordedUseCounter());
  ExpectSignals(
      {.initiator_issues = 1, .main_frame_reports = 1, .initiator_reports = 1});
}

TEST_F(AdScriptNavigationThrottleTest,
       Allowed_CrossSiteBounceRedirectBackToSameSite) {
  NavigateToInitialPage();

  // Starts cross-site to b.com.
  auto handle = CreateAdNavigation(GURL("https://b.com/bounce"));
  auto throttle = CreateThrottle(handle.get());

  base::HistogramTester histograms;
  EXPECT_EQ(content::NavigationThrottle::PROCEED, throttle->WillStartRequest());

  // Redirects back to a.com before response is processed.
  handle->set_url(GURL("https://sub.a.com/final"));
  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle->WillRedirectRequest());
  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle->WillProcessResponse());
  histograms.ExpectTotalCount(kStartVisibilityHistogram, 0);
  EXPECT_FALSE(HasRecordedUseCounter());
  ExpectSignals({});
}

TEST_F(AdScriptNavigationThrottleTest, Blocked_Background) {
  NavigateToInitialPage();
  HideWebContents();

  auto handle = CreateAdNavigation(GURL("https://b.com/target"));
  auto throttle = CreateThrottle(handle.get());

  base::HistogramTester histograms;
  EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
            throttle->WillProcessResponse());
  histograms.ExpectUniqueSample(kStartVisibilityHistogram, false, 1);
  EXPECT_TRUE(HasRecordedUseCounter());
  ExpectSignals(
      {.initiator_issues = 1, .main_frame_reports = 1, .initiator_reports = 1});
}

TEST_F(AdScriptNavigationThrottleTest, Blocked_NoSourceLocation) {
  NavigateToInitialPage();

  auto handle = CreateAdNavigation(GURL("https://b.com/target"));
  handle->set_source_location(network::mojom::SourceLocation());
  auto throttle = CreateThrottle(handle.get());

  base::HistogramTester histograms;
  EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
            throttle->WillProcessResponse());
  histograms.ExpectUniqueSample(kStartVisibilityHistogram, true, 1);
  EXPECT_TRUE(HasRecordedUseCounter());
  ExpectSignals({.initiator_issues = 1,
                 .main_frame_reports = 1,
                 .initiator_reports = 1,
                 .source_url = std::nullopt});
}

TEST_F(AdScriptNavigationThrottleTest, Blocked_UnknownLineNumber) {
  NavigateToInitialPage();

  auto handle = CreateAdNavigation(GURL("https://b.com/target"));
  handle->set_source_location(
      network::mojom::SourceLocation("https://a.com/ad.js", 0, 0));
  auto throttle = CreateThrottle(handle.get());

  base::HistogramTester histograms;
  EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
            throttle->WillProcessResponse());
  histograms.ExpectUniqueSample(kStartVisibilityHistogram, true, 1);
  EXPECT_TRUE(HasRecordedUseCounter());
  ExpectSignals({.initiator_issues = 1,
                 .main_frame_reports = 1,
                 .initiator_reports = 1,
                 .source_line = 0u,
                 .source_column = 0u});
}

TEST_F(AdScriptNavigationThrottleTest, Blocked_InitiatorIsMainFrame) {
  NavigateToInitialPage();

  auto handle = CreateAdNavigation(GURL("https://b.com/target"));
  handle->set_initiator_frame_token(&main_rfh()->GetFrameToken());
  handle->set_initiator_process_id(main_rfh()->GetProcess()->GetID());
  auto throttle = CreateThrottle(handle.get());

  base::HistogramTester histograms;
  EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
            throttle->WillProcessResponse());
  histograms.ExpectUniqueSample(kStartVisibilityHistogram, true, 1);
  EXPECT_TRUE(HasRecordedUseCounter());
  // Main frame is the initiator, so it should receive the intervention report.
  ExpectSignals({.main_frame_issues = 1,
                 .main_frame_reports = 1,
                 .initiator_reports = 0});
}

TEST_F(AdScriptNavigationThrottleTest, Blocked_NoInitiatorFrameToken) {
  NavigateToInitialPage();

  auto handle = CreateAdNavigation(GURL("https://b.com/target"));
  handle->set_initiator_frame_token(nullptr);
  auto throttle = CreateThrottle(handle.get());

  base::HistogramTester histograms;
  EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
            throttle->WillProcessResponse());
  histograms.ExpectUniqueSample(kStartVisibilityHistogram, true, 1);
  EXPECT_TRUE(HasRecordedUseCounter());
  // Main frame still receives the intervention report and DevTools issue even
  // without an initiator frame token.
  ExpectSignals({.main_frame_issues = 1,
                 .main_frame_reports = 1,
                 .initiator_reports = 0});
}

TEST_F(AdScriptNavigationThrottleTest, Blocked_GrandchildFrameInitiator) {
  NavigateToInitialPage();

  auto handle = CreateAdNavigation(GURL("https://b.com/target"));
  content::RenderFrameHost* child = initiator_subframe_;
  content::RenderFrameHost* grandchild =
      content::RenderFrameHostTester::For(child)->AppendChild("grandchild");
  grandchild = content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://a.com/grandchild"), grandchild);
  initiator_subframe_ = grandchild;
  handle->set_initiator_frame_token(&grandchild->GetFrameToken());
  handle->set_initiator_process_id(grandchild->GetProcess()->GetID());
  auto throttle = CreateThrottle(handle.get());

  base::HistogramTester histograms;
  EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
            throttle->WillProcessResponse());
  histograms.ExpectUniqueSample(kStartVisibilityHistogram, true, 1);
  EXPECT_TRUE(HasRecordedUseCounter());
  ExpectSignals(
      {.initiator_issues = 1, .main_frame_reports = 1, .initiator_reports = 1});
}

TEST_F(AdScriptNavigationThrottleTest, Blocked_InitiatorOriginMismatch) {
  NavigateToInitialPage();

  auto handle = CreateAdNavigation(GURL("https://b.com/target"));
  // Simulate the initiator frame's committed origin no longer matching
  // `GetInitiatorOrigin()` by the time `WillProcessResponse()` runs.
  handle->set_initiator_origin(url::Origin::Create(GURL("https://c.com")));
  auto throttle = CreateThrottle(handle.get());

  base::HistogramTester histograms;
  EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
            throttle->WillProcessResponse());
  histograms.ExpectUniqueSample(kStartVisibilityHistogram, true, 1);
  EXPECT_TRUE(HasRecordedUseCounter());
  // The initiator frame should not receive the intervention report due to the
  // origin mismatch, while the main frame still does.
  ExpectSignals(
      {.initiator_issues = 1, .main_frame_reports = 1, .initiator_reports = 0});
}

TEST_F(AdScriptNavigationThrottleTest,
       Blocked_VisibilityChangedToBackgroundMidNavigation) {
  NavigateToInitialPage();
  web_contents()->UpdateWebContentsVisibility(content::Visibility::VISIBLE);

  auto handle = CreateAdNavigation(GURL("https://b.com/target"));
  auto throttle = CreateThrottle(handle.get());

  // Hide the tab after the navigation has started, before response processing.
  HideWebContents();

  base::HistogramTester histograms;
  EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
            throttle->WillProcessResponse());
  histograms.ExpectUniqueSample(kStartVisibilityHistogram, true, 1);
  EXPECT_TRUE(HasRecordedUseCounter());
  ExpectSignals(
      {.initiator_issues = 1, .main_frame_reports = 1, .initiator_reports = 1});
}
