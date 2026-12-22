// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_load_metrics/google/browser/gws_abandoned_page_load_metrics_observer.h"

#include <vector>

#include "base/command_line.h"
#include "base/memory/weak_ptr.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/threading/platform_thread.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/page_load_metrics/integration_tests/metric_integration_test.h"
#include "chrome/browser/page_load_metrics/observers/chrome_gws_abandoned_page_load_metrics_observer.h"
#include "chrome/browser/page_load_metrics/observers/chrome_gws_page_load_metrics_observer.h"
#include "chrome/browser/page_load_metrics/observers/gws_abandoned_page_load_metrics_observer_browsertest.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ssl/https_upgrades_util.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/enterprise/isolated_mode/scoped_isolated_mode_override_for_testing.h"
#include "components/page_load_metrics/browser/observers/abandoned_page_load_metrics_observer.h"
#include "components/page_load_metrics/browser/page_load_metrics_test_waiter.h"
#include "components/page_load_metrics/browser/page_load_metrics_util.h"
#include "components/page_load_metrics/common/test/page_load_metrics_test_util.h"
#include "components/page_load_metrics/google/browser/google_url_util.h"
#include "components/ukm/test_ukm_recorder.h"
#include "content/public/browser/back_forward_cache.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/prerender_test_util.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_navigation_throttle.h"
#include "content/public/test/test_navigation_throttle_inserter.h"
#include "net/test/embedded_test_server/request_handler_util.h"
#include "services/metrics/public/cpp/metrics_utils.h"
#include "services/network/public/cpp/network_quality_tracker.h"
#include "ui/base/page_transition_types.h"
#include "url/url_constants.h"

namespace {

// Waits until `base::TimeTicks::Now()` advances by at least one tick.
// `AbandonedPageLoadMetricsObserver::GetHistogramSuffix()` uses strict `>`
// comparisons against visibility timestamps (`event_time >
// first_hidden_timestamp_` and `event_time > first_shown_timestamp_`). Calling
// this after visibility transitions ensures subsequent navigation milestones do
// not share the same tick as the transition.
void AdvanceTimeTicks() {
  const base::TimeTicks start = base::TimeTicks::Now();
  while (base::TimeTicks::Now() <= start) {
    if (base::TimeTicks::IsHighResolution()) {
      base::PlatformThread::YieldCurrentThread();
    } else {
      base::PlatformThread::Sleep(base::Milliseconds(1));
    }
  }
}

const char kSRPDomain[] = "www.google.com";
const char kSRPPath[] = "/search?q=";
const char kSRPRedirectPath[] = "/custom?redirect&q=";

std::unique_ptr<net::test_server::HttpResponse> SRPHandler(
    const net::test_server::HttpRequest& request) {
  auto http_response = std::make_unique<net::test_server::BasicHttpResponse>();
  http_response->set_code(net::HttpStatusCode::HTTP_OK);
  http_response->set_content_type("text/html");
  http_response->set_content(R"(
    <html>
      <body>
        SRP Content
        <!-- for CSI beacon tests -->
        <script>
          performance.mark('SearchHeadStart');
          performance.mark('SearchHeadEnd');
          performance.mark('SearchBodyStart');
          performance.mark('SearchBodyEnd');
        </script>
      </body>
    </html>
  )");
  return http_response;
}

std::unique_ptr<net::test_server::HttpResponse> SRPRedirectHandler(
    const net::test_server::HttpRequest& request) {
  auto http_response = std::make_unique<net::test_server::BasicHttpResponse>();
  http_response->set_code(net::HttpStatusCode::HTTP_MOVED_PERMANENTLY);
  http_response->AddCustomHeader("Location", kSRPPath);
  return http_response;
}

}  // namespace

using AbandonReason = GWSAbandonedPageLoadMetricsObserver::AbandonReason;
using NavigationMilestone =
    GWSAbandonedPageLoadMetricsObserver::NavigationMilestone;
using page_load_metrics::PageLoadMetricsTestWaiter;

std::vector<NavigationMilestone>
GWSAbandonedPageLoadMetricsObserverBrowserTest::all_milestones() {
  return {
      NavigationMilestone::kNavigationStart,
      NavigationMilestone::kLoaderStart,
      NavigationMilestone::kFirstRedirectedRequestStart,
      NavigationMilestone::kFirstRedirectResponseStart,
      NavigationMilestone::kFirstRedirectResponseLoaderCallback,
      NavigationMilestone::kNonRedirectedRequestStart,
      NavigationMilestone::kNonRedirectResponseStart,
      NavigationMilestone::kNonRedirectResponseLoaderCallback,
      NavigationMilestone::kCommitSent,
      NavigationMilestone::kCommitReceived,
      NavigationMilestone::kCommitReplySent,
      NavigationMilestone::kDidCommit,
      // TODO(crbug.com/352578800): Add other loading milestones.
      NavigationMilestone::kParseStart,
  };
}

std::vector<NavigationMilestone>
GWSAbandonedPageLoadMetricsObserverBrowserTest::all_testable_milestones() {
  return {NavigationMilestone::kLoaderStart,
          NavigationMilestone::kFirstRedirectResponseLoaderCallback,
          NavigationMilestone::kNonRedirectResponseLoaderCallback};
}

std::vector<NavigationMilestone>
GWSAbandonedPageLoadMetricsObserverBrowserTest::all_throttleable_milestones() {
  return {NavigationMilestone::kNavigationStart,
          NavigationMilestone::kFirstRedirectResponseLoaderCallback,
          NavigationMilestone::kNonRedirectResponseLoaderCallback};
}

std::vector<NavigationMilestone>
GWSAbandonedPageLoadMetricsObserverBrowserTest::
    all_milestones_with_performance_mark() {
  auto milestones = all_milestones();

  milestones.insert(milestones.end(),
                    {
                        NavigationMilestone::kHeaderChunkStart,
                        NavigationMilestone::kHeaderChunkEnd,
                        NavigationMilestone::kBodyChunkStart,
                        NavigationMilestone::kBodyChunkEnd,
                    });
  return milestones;
}

GURL GWSAbandonedPageLoadMetricsObserverBrowserTest::url_srp() {
  GURL url(current_test_server()->GetURL(kSRPDomain, kSRPPath));
  EXPECT_TRUE(page_load_metrics::IsGoogleSearchResultUrl(url));
  return url;
}
GURL GWSAbandonedPageLoadMetricsObserverBrowserTest::url_srp_redirect() {
  GURL url(current_test_server()->GetURL(kSRPDomain, kSRPRedirectPath));
  EXPECT_TRUE(page_load_metrics::IsGoogleSearchResultUrl(url));
  return url;
}
GURL GWSAbandonedPageLoadMetricsObserverBrowserTest::url_non_srp() {
  GURL url(current_test_server()->GetURL("a.test", "/title1.html"));
  EXPECT_FALSE(page_load_metrics::IsGoogleSearchResultUrl(url));
  return url;
}
GURL GWSAbandonedPageLoadMetricsObserverBrowserTest::url_non_srp_2() {
  GURL url(current_test_server()->GetURL("b.test", "/title2.html"));
  EXPECT_FALSE(page_load_metrics::IsGoogleSearchResultUrl(url));
  return url;
}

GURL GWSAbandonedPageLoadMetricsObserverBrowserTest::
    url_non_srp_redirect_to_srp() {
  GURL url(current_test_server()->GetURL("a.test", "/redirect-to-srp"));
  EXPECT_FALSE(page_load_metrics::IsGoogleSearchResultUrl(url));
  return url;
}

GURL GWSAbandonedPageLoadMetricsObserverBrowserTest::
    url_srp_redirect_to_non_srp() {
  GURL url(current_test_server()->GetURL(kSRPDomain, "/webhp?q="));
  EXPECT_TRUE(page_load_metrics::IsGoogleSearchResultUrl(url));
  return url;
}

GURL GWSAbandonedPageLoadMetricsObserverBrowserTest::GetTargetURLForMilestone(
    NavigationMilestone milestone) {
  if (milestone == NavigationMilestone::kFirstRedirectResponseLoaderCallback) {
    return url_srp_redirect();
  }
  return url_srp();
}

std::unique_ptr<net::test_server::HttpResponse>
GWSAbandonedPageLoadMetricsObserverBrowserTest::NonSRPToSRPRedirectHandler(
    const net::test_server::HttpRequest& request) {
  auto http_response = std::make_unique<net::test_server::BasicHttpResponse>();
  http_response->set_code(net::HttpStatusCode::HTTP_MOVED_PERMANENTLY);
  http_response->AddCustomHeader("Location", url_srp().spec());
  return http_response;
}

std::unique_ptr<net::test_server::HttpResponse>
GWSAbandonedPageLoadMetricsObserverBrowserTest::SRPToNonSRPRedirectHandler(
    const net::test_server::HttpRequest& request) {
  auto http_response = std::make_unique<net::test_server::BasicHttpResponse>();
  http_response->set_code(net::HttpStatusCode::HTTP_MOVED_PERMANENTLY);
  http_response->AddCustomHeader("Location", url_non_srp().spec());
  return http_response;
}

std::unique_ptr<PageLoadMetricsTestWaiter>
GWSAbandonedPageLoadMetricsObserverBrowserTest::
    CreatePageLoadMetricsTestWaiter() {
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  return std::make_unique<PageLoadMetricsTestWaiter>(web_contents);
}

void GWSAbandonedPageLoadMetricsObserverBrowserTest::SetUpOnMainThread() {
  MetricIntegrationTest::SetUpOnMainThread();
  current_test_server()->RegisterDefaultHandler(
      base::BindRepeating(&net::test_server::HandlePrefixedRequest, "/search",
                          base::BindRepeating(SRPHandler)));
  current_test_server()->RegisterDefaultHandler(
      base::BindRepeating(&net::test_server::HandlePrefixedRequest, "/custom",
                          base::BindRepeating(SRPRedirectHandler)));
  current_test_server()->RegisterDefaultHandler(base::BindRepeating(
      &net::test_server::HandlePrefixedRequest, "/redirect-to-srp",
      base::BindRepeating(&GWSAbandonedPageLoadMetricsObserverBrowserTest::
                              NonSRPToSRPRedirectHandler,
                          base::Unretained(this))));
  current_test_server()->RegisterDefaultHandler(base::BindRepeating(
      &net::test_server::HandlePrefixedRequest, "/webhp",
      base::BindRepeating(&GWSAbandonedPageLoadMetricsObserverBrowserTest::
                              SRPToNonSRPRedirectHandler,
                          base::Unretained(this))));
  prerender_helper_.RegisterServerRequestMonitor(current_test_server());
  Start();
}

void GWSAbandonedPageLoadMetricsObserverBrowserTest::ShowWebContents(
    content::WebContents* contents) {
  ASSERT_TRUE(contents);
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  if (tab_strip->count() == 1) {
    // Open a background tab ahead of time so HideWebContents() can switch tabs
    // immediately without creating a new tab during an active navigation.
    chrome::AddTabAt(browser(), GURL(url::kAboutBlankURL), /*index=*/-1,
                     /*foreground=*/false);
  }
  const int index = tab_strip->GetIndexOfWebContents(contents);
  ASSERT_NE(index, TabStripModel::kNoTab);
  tab_strip->ActivateTabAt(index);
  // Explicitly call WasShown() in case overlapping test windows on bots leave
  // the browser window occluded.
  if (contents->GetVisibility() != content::Visibility::VISIBLE) {
    contents->WasShown();
  }
  AdvanceTimeTicks();
}

void GWSAbandonedPageLoadMetricsObserverBrowserTest::HideWebContents(
    content::WebContents* contents) {
  ASSERT_TRUE(contents);
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  const int index = tab_strip->GetIndexOfWebContents(contents);
  ASSERT_NE(index, TabStripModel::kNoTab);
  if (tab_strip->count() == 1) {
    chrome::AddTabAt(browser(), GURL(url::kAboutBlankURL), /*index=*/-1,
                     /*foreground=*/true);
  } else {
    tab_strip->ActivateTabAt(index == 0 ? 1 : 0);
  }
  EXPECT_EQ(contents->GetVisibility(), content::Visibility::HIDDEN);
  AdvanceTimeTicks();
}

std::string GWSAbandonedPageLoadMetricsObserverBrowserTest::
    GetMilestoneToAbandonHistogramName(
        NavigationMilestone milestone,
        std::optional<AbandonReason> abandon_reason,
        std::string suffix) {
  return internal::kGWSAbandonedPageLoadMetricsHistogramPrefix +
         GWSAbandonedPageLoadMetricsObserver::
             GetMilestoneToAbandonHistogramNameWithoutPrefixSuffix(
                 milestone, abandon_reason) +
         suffix;
}

std::string
GWSAbandonedPageLoadMetricsObserverBrowserTest::GetMilestoneHistogramName(
    NavigationMilestone milestone,
    std::string suffix) {
  return internal::kGWSAbandonedPageLoadMetricsHistogramPrefix +
         GWSAbandonedPageLoadMetricsObserver::
             GetMilestoneHistogramNameWithoutPrefixSuffix(milestone) +
         suffix;
}

std::string GWSAbandonedPageLoadMetricsObserverBrowserTest::
    GetAbandonReasonAtMilestoneHistogramName(NavigationMilestone milestone,
                                             std::string suffix) {
  return internal::kGWSAbandonedPageLoadMetricsHistogramPrefix +
         GWSAbandonedPageLoadMetricsObserver::
             GetAbandonReasonAtMilestoneHistogramNameWithoutPrefixSuffix(
                 milestone) +
         suffix;
}

std::string GWSAbandonedPageLoadMetricsObserverBrowserTest::
    GetLastMilestoneBeforeAbandonHistogramName(
        std::optional<AbandonReason> abandon_reason,
        std::string suffix) {
  return internal::kGWSAbandonedPageLoadMetricsHistogramPrefix +
         GWSAbandonedPageLoadMetricsObserver::
             GetLastMilestoneBeforeAbandonHistogramNameWithoutPrefixSuffix(
                 abandon_reason) +
         suffix;
}

std::string GWSAbandonedPageLoadMetricsObserverBrowserTest::
    GetNavigationTypeToAbandonHistogramName(
        std::string_view navigation_type,
        std::optional<AbandonReason> abandon_reason,
        std::string suffix) {
  return internal::kGWSAbandonedPageLoadMetricsHistogramPrefix +
         GWSAbandonedPageLoadMetricsObserver::
             GetNavigationTypeToAbandonWithoutPrefixSuffix(navigation_type,
                                                           abandon_reason) +
         suffix;
}

void GWSAbandonedPageLoadMetricsObserverBrowserTest::
    ExpectTotalCountForAllNavigationMilestones(bool include_redirect,
                                               int count,
                                               std::string histogram_suffix) {
  for (auto milestone : all_milestones_with_performance_mark()) {
    SCOPED_TRACE(testing::Message()
                 << " ExpectTotalCountForAllNavigationMilestones on milestone "
                 << static_cast<int>(milestone) << " with suffix "
                 << histogram_suffix);
    bool is_redirect =
        (milestone ==
             NavigationMilestone::kFirstRedirectResponseLoaderCallback ||
         milestone == NavigationMilestone::kFirstRedirectResponseStart ||
         milestone == NavigationMilestone::kFirstRedirectedRequestStart);
    histogram_tester().ExpectTotalCount(
        GetMilestoneHistogramName(milestone, histogram_suffix),
        (!is_redirect || include_redirect) ? count : 0);
  }
}

void GWSAbandonedPageLoadMetricsObserverBrowserTest::
    ExpectEmptyNavigationAbandonmentUntilCommit() {
  // Only check for navigations up unit kDidCommit. We don't check the loading
  // milestones because in most tests when we do multiple navigations one
  // after another, the previous page hasn't reached all its loading
  // milestones, and we would log that as an abandonment.
  for (auto milestone : all_milestones_with_performance_mark()) {
    if (milestone > NavigationMilestone::kDidCommit) {
      continue;
    }
    SCOPED_TRACE(testing::Message()
                 << " ExpectEmptyNavigationAbandonmentUntilCommit on milestone "
                 << static_cast<int>(milestone));
    EXPECT_TRUE(histogram_tester()
                    .GetTotalCountsForPrefix(
                        GetMilestoneToAbandonHistogramName(milestone))
                    .empty());
  }
}

// Creates 2 version of every histogram name in `histogram_names`: One without
// additional suffixes, and one with a RTT suffix, since both versions will be
// recorded for all logged histograms.
std::vector<std::pair<std::string, int>>
GWSAbandonedPageLoadMetricsObserverBrowserTest::ExpandHistograms(
    std::vector<std::string> histogram_names,
    bool is_incognito) {
  std::vector<std::string> with_incognito;
  for (std::string& histogram_name : histogram_names) {
    with_incognito.push_back(histogram_name);
    if (is_incognito) {
      with_incognito.push_back(histogram_name + ".Incognito");
    }
  }
  std::vector<std::pair<std::string, int>> histogram_names_expanded;
  for (std::string& histogram_name : with_incognito) {
    histogram_names_expanded.emplace_back(histogram_name, 1);
  }
  return histogram_names_expanded;
}

void GWSAbandonedPageLoadMetricsObserverBrowserTest::TestNavigationAbandonment(
    AbandonReason abandon_reason,
    NavigationMilestone abandon_milestone,
    GURL target_url,
    bool expect_milestone_successful,
    bool expect_committed,
    content::WebContents* web_contents,
    base::OnceCallback<void(content::NavigationHandle*)>
        after_nav_start_callback,
    std::optional<AbandonReason> abandon_after_hiding_reason,
    base::OnceCallback<void()> abandon_after_hiding_callback) {
  SCOPED_TRACE(testing::Message()
               << " Testing abandonment with reason "
               << static_cast<int>(abandon_reason) << " on milestone "
               << static_cast<int>(abandon_milestone));
  // Use a newly created HistogramTester, to prevent getting samples that are
  // recorded for previous navigations.
  base::HistogramTester histogram_tester;
  ukm::TestAutoSetUkmRecorder ukm_recorder;

  // Navigate to a non-SRP page, to ensure we have a previous page. This is
  // important for testing hiding the WebContents or crashing the process.
  EXPECT_TRUE(content::NavigateToURL(web_contents, url_non_srp()));
  // Navigate again to another SRP page, so that tests that need to do history
  // navigation before the SRP navigation commits can do so.
  EXPECT_TRUE(content::NavigateToURL(
      browser()->GetTabStripModel()->GetActiveWebContents(), url_non_srp_2()));

  // When a hidden SRP navigation is expected to commit, wait for its load
  // event to be observed before the flushing navigation below. Otherwise the
  // flushing navigation can reach ReadyToCommitNextNavigation() before the
  // hidden renderer delivers its load timing update, logging the flushing
  // abandonment at an earlier milestone (e.g., kCommitSent or kParseStart)
  // that is expected to have no abandonment histograms below.
  std::unique_ptr<PageLoadMetricsTestWaiter> load_waiter;
  if (expect_committed && abandon_reason == AbandonReason::kHidden &&
      (!abandon_after_hiding_reason.has_value() ||
       abandon_after_hiding_reason == AbandonReason::kHidden)) {
    load_waiter = std::make_unique<PageLoadMetricsTestWaiter>(web_contents);
    load_waiter->AddPageExpectation(
        PageLoadMetricsTestWaiter::TimingField::kLoadEvent);
  }

  // Navigate to SRP, but pause it just after we reach the desired milestone.
  content::TestNavigationManager navigation(web_contents, target_url);
  web_contents->GetController().LoadURL(
      target_url, content::Referrer(), ui::PAGE_TRANSITION_LINK, std::string());
  if (abandon_milestone == NavigationMilestone::kNavigationStart) {
    EXPECT_EQ(navigation.WaitForRequestStart(), expect_milestone_successful);
  } else if (abandon_milestone == NavigationMilestone::kLoaderStart) {
    EXPECT_EQ(navigation.WaitForLoaderStart(), expect_milestone_successful);
  } else if (abandon_milestone ==
             NavigationMilestone::kFirstRedirectResponseLoaderCallback) {
    EXPECT_EQ(navigation.WaitForRequestRedirected(),
              expect_milestone_successful);
  } else if (abandon_milestone ==
             NavigationMilestone::kNonRedirectResponseLoaderCallback) {
    EXPECT_EQ(navigation.WaitForResponse(), expect_milestone_successful);
  }
  // TODO(https://crbug.com/347706997): Test for abandonment after the commit
  // IPC is sent.

  base::WeakPtr<content::WebContents> weak_contents =
      web_contents->GetWeakPtr();
  std::move(after_nav_start_callback).Run(navigation.GetNavigationHandle());

  if (abandon_after_hiding_reason.has_value()) {
    EXPECT_EQ(abandon_reason, AbandonReason::kHidden);
    EXPECT_TRUE(navigation.WaitForResponse());
    std::move(abandon_after_hiding_callback).Run();
  }

  // Wait until the SRP navigation finishes.
  EXPECT_TRUE(navigation.WaitForNavigationFinished());
  EXPECT_EQ(expect_committed, navigation.was_committed());
  if (load_waiter) {
    load_waiter->Wait();
    load_waiter.reset();
  }

  // Navigate to a non-SRP page to flush metrics. Prefer `web_contents` when it
  // is still open (including when it was hidden by switching to another tab),
  // falling back to the active tab if `web_contents` was closed.
  content::WebContents* flush_contents =
      weak_contents ? weak_contents.get()
                    : browser()->GetTabStripModel()->GetActiveWebContents();
  EXPECT_TRUE(content::NavigateToURL(flush_contents, url_non_srp()));

  bool redirected_from_non_srp = (target_url == url_non_srp_redirect_to_srp());
  bool has_redirect =
      (target_url == url_srp_redirect() || redirected_from_non_srp);
  // Navigations that involve redirects from non-SRP URLs will have all the
  // milestones and abandonment logged with the "WasNonSRP" suffix, indicating
  // that a non-SRP redirect was involved.
  std::string histogram_suffix =
      redirected_from_non_srp ? std::string(internal::kSuffixWasNonSRP) : "";

  // There should be new entries for the navigation milestone metrics up until
  // the abandonment, but no entries for milestones after that.
  for (auto milestone : all_milestones_with_performance_mark()) {
    if (abandon_milestone < milestone ||
        (!has_redirect &&
         (milestone >= NavigationMilestone::kFirstRedirectedRequestStart &&
          milestone <=
              NavigationMilestone::kFirstRedirectResponseLoaderCallback))) {
      histogram_tester.ExpectTotalCount(
          GetMilestoneHistogramName(milestone, histogram_suffix), 0);
    } else {
      histogram_tester.ExpectTotalCount(
          GetMilestoneHistogramName(milestone, histogram_suffix), 1);
    }
  }

  // There should be a new entry for exactly one of the abandonment
  // histograms, indicating that the SRP navigation is abandoned just after
  // `abandon_milestone` because of `abandon_reason`. An exception is when the
  // navigation is first abandoned by hiding. This navigation will continue
  // and be abandoned again for a second time either by
  // `abandon_after_hiding_reason` (if it is not kHidden) or by the next
  // browser-initiated navigation we trigger to flush the metrics (which
  // happens in the middle of loading the previous page).

  // Check that the navigation type and last milestone before abandonment due
  // to `abandon_reason` and the second abandonment reason (if applicable) is
  // correctly recorded.
  if (abandon_reason != AbandonReason::kHidden) {
    EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                    GetLastMilestoneBeforeAbandonHistogramName()),
                testing::UnorderedElementsAreArray(ExpandHistograms(
                    {GetLastMilestoneBeforeAbandonHistogramName(
                         abandon_reason, histogram_suffix),
                     GetLastMilestoneBeforeAbandonHistogramName(
                         std::nullopt, histogram_suffix)})));
    EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                    GetNavigationTypeToAbandonHistogramName(
                        internal::kNavigationTypeBrowserNav)),
                testing::UnorderedElementsAreArray(
                    ExpandHistograms({GetNavigationTypeToAbandonHistogramName(
                        internal::kNavigationTypeBrowserNav, abandon_reason,
                        histogram_suffix)})));

  } else {
    // If the navigation was first abandoned by hiding, the navigation will
    // continue. If it is not abandoned explicitly after that (or the explicit
    // abandonment is also hiding), then the browser-initiated navigation done
    // to flush the metrics above will be logged as an abandonment reason
    // since the page with the last milestone being one of the post-commit
    // loading milestones (kParseStart etc).
    AbandonReason second_abandonment_reason =
        AbandonReason::kNewOtherNavigationBrowserInitiated;
    if (abandon_after_hiding_reason.has_value() &&
        abandon_after_hiding_reason != AbandonReason::kHidden) {
      second_abandonment_reason = abandon_after_hiding_reason.value();
    }
    // If we hide the page multiple times, the suffix will indicate that the
    // page was hidden and later shown (and then hidden again).
    std::string second_abandonment_suffix =
        (abandon_after_hiding_reason.has_value() &&
         abandon_after_hiding_reason == AbandonReason::kHidden)
            ? (internal::kSuffixTabWasHiddenLaterShown + histogram_suffix)
            : (internal::kSuffixTabWasHiddenStaysHidden + histogram_suffix);
    EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                    GetLastMilestoneBeforeAbandonHistogramName()),
                testing::UnorderedElementsAreArray(ExpandHistograms(
                    {GetLastMilestoneBeforeAbandonHistogramName(
                         abandon_reason, histogram_suffix),
                     GetLastMilestoneBeforeAbandonHistogramName(
                         second_abandonment_reason, second_abandonment_suffix),
                     GetLastMilestoneBeforeAbandonHistogramName(
                         std::nullopt, histogram_suffix),
                     GetLastMilestoneBeforeAbandonHistogramName(
                         std::nullopt, second_abandonment_suffix)})));
    EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                    GetNavigationTypeToAbandonHistogramName(
                        internal::kNavigationTypeBrowserNav)),
                testing::UnorderedElementsAreArray(ExpandHistograms({
                    GetNavigationTypeToAbandonHistogramName(
                        internal::kNavigationTypeBrowserNav, abandon_reason,
                        histogram_suffix),
                    GetNavigationTypeToAbandonHistogramName(
                        internal::kNavigationTypeBrowserNav,
                        second_abandonment_reason, second_abandonment_suffix),
                })));
  }

  for (auto milestone : all_milestones_with_performance_mark()) {
    if (abandon_milestone == milestone) {
      // Check that the milestone to abandonment time is recorded.
      EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                      GetMilestoneToAbandonHistogramName(milestone)),
                  testing::UnorderedElementsAreArray(ExpandHistograms(
                      {GetMilestoneToAbandonHistogramName(
                           milestone, abandon_reason, histogram_suffix),
                       GetMilestoneToAbandonHistogramName(
                           milestone, std::nullopt, histogram_suffix)})));
      // Check that the abandonment reason at the milestone is recorded.
      EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                      GetAbandonReasonAtMilestoneHistogramName(milestone)),
                  testing::UnorderedElementsAreArray(ExpandHistograms(
                      {GetAbandonReasonAtMilestoneHistogramName(
                          milestone, histogram_suffix)})));
      histogram_tester.ExpectUniqueSample(
          GetAbandonReasonAtMilestoneHistogramName(milestone, histogram_suffix),
          abandon_reason, 1);

    } else if (milestone ==
                   NavigationMilestone::kNonRedirectResponseLoaderCallback &&
               abandon_after_hiding_reason.has_value() &&
               abandon_after_hiding_reason != AbandonReason::kHidden) {
      // If a navigation was initially abandoned by hiding, but then got
      // abandoned again, it will also log the second abandonment, but with
      // a suffix indicating that it was previously hidden.
      EXPECT_THAT(
          histogram_tester.GetTotalCountsForPrefix(
              GetMilestoneToAbandonHistogramName(milestone)),
          testing::UnorderedElementsAreArray(ExpandHistograms(
              {GetMilestoneToAbandonHistogramName(
                   milestone, abandon_after_hiding_reason,
                   internal::kSuffixTabWasHiddenStaysHidden + histogram_suffix),
               GetMilestoneToAbandonHistogramName(
                   milestone, std::nullopt,
                   internal::kSuffixTabWasHiddenStaysHidden +
                       histogram_suffix)})));
      EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                      GetAbandonReasonAtMilestoneHistogramName(milestone)),
                  testing::UnorderedElementsAreArray(ExpandHistograms(
                      {GetAbandonReasonAtMilestoneHistogramName(
                          milestone, internal::kSuffixTabWasHiddenStaysHidden +
                                         histogram_suffix)})));

      histogram_tester.ExpectUniqueSample(
          GetAbandonReasonAtMilestoneHistogramName(
              milestone,
              internal::kSuffixTabWasHiddenStaysHidden + histogram_suffix),
          abandon_after_hiding_reason.value(), 1);
    } else {
      EXPECT_TRUE(histogram_tester
                      .GetTotalCountsForPrefix(
                          GetMilestoneToAbandonHistogramName(milestone))
                      .empty());
      EXPECT_TRUE(histogram_tester
                      .GetTotalCountsForPrefix(
                          GetAbandonReasonAtMilestoneHistogramName(milestone))
                      .empty());
    }
  }

  // For navigations that are abandoned due to hiding, we will continue
  // recording the milestones after the hiding abandonment, but will add
  // the "WasHidden" suffix.
  if (abandon_reason == AbandonReason::kHidden) {
    std::string histogram_suffix_after_hiding =
        internal::kSuffixTabWasHiddenStaysHidden + histogram_suffix;
    // Only expect entries for milestones after the hiding takes place.
    bool already_hidden =
        (abandon_milestone == NavigationMilestone::kNavigationStart);
    histogram_tester.ExpectTotalCount(
        GetMilestoneHistogramName(NavigationMilestone::kNavigationStart,
                                  histogram_suffix_after_hiding),
        0);
    histogram_tester.ExpectTotalCount(
        GetMilestoneHistogramName(NavigationMilestone::kLoaderStart,
                                  histogram_suffix_after_hiding),
        already_hidden ? 1 : 0);

    already_hidden |=
        (abandon_milestone <
         NavigationMilestone::kFirstRedirectResponseLoaderCallback);
    histogram_tester.ExpectTotalCount(
        GetMilestoneHistogramName(
            NavigationMilestone::kFirstRedirectedRequestStart,
            histogram_suffix_after_hiding),
        (has_redirect && already_hidden) ? 1 : 0);
    histogram_tester.ExpectTotalCount(
        GetMilestoneHistogramName(
            NavigationMilestone::kFirstRedirectResponseLoaderCallback,
            histogram_suffix_after_hiding),
        (has_redirect && already_hidden) ? 1 : 0);

    already_hidden |=
        (abandon_milestone <=
         NavigationMilestone::kFirstRedirectResponseLoaderCallback);
    histogram_tester.ExpectTotalCount(
        GetMilestoneHistogramName(
            NavigationMilestone::kNonRedirectedRequestStart,
            histogram_suffix_after_hiding),
        already_hidden ? 1 : 0);
    histogram_tester.ExpectTotalCount(
        GetMilestoneHistogramName(
            NavigationMilestone::kNonRedirectResponseLoaderCallback,
            histogram_suffix_after_hiding),
        already_hidden ? 1 : 0);
    // The navigation might be abandoned for a second time after hiding. In
    // that case, the milestones after the second abandonment won't be logged,
    // except if it was another hiding.
    if (abandon_after_hiding_reason.has_value() &&
        abandon_after_hiding_reason == AbandonReason::kHidden) {
      // If the second abandonment is also hiding, that means the tab was
      // shown after the first hiding (before getting hidden again).
      histogram_suffix_after_hiding =
          internal::kSuffixTabWasHiddenLaterShown + histogram_suffix;
    }
    histogram_tester.ExpectTotalCount(
        GetMilestoneHistogramName(NavigationMilestone::kCommitSent,
                                  histogram_suffix_after_hiding),
        (!abandon_after_hiding_reason.has_value() ||
         abandon_after_hiding_reason == AbandonReason::kHidden)
            ? 1
            : 0);
    histogram_tester.ExpectTotalCount(
        GetMilestoneHistogramName(NavigationMilestone::kDidCommit,
                                  histogram_suffix_after_hiding),
        (!abandon_after_hiding_reason.has_value() ||
         abandon_after_hiding_reason == AbandonReason::kHidden)
            ? 1
            : 0);
  }

  // There should be UKM entries corresponding to the navigation.
  auto ukm_entries = ukm_recorder.GetEntriesByName("AbandonedSRPNavigation");
  const ukm::mojom::UkmEntry* ukm_entry = ukm_entries[0].get();
  ukm_recorder.ExpectEntrySourceHasUrl(ukm_entry, url_srp());
  ukm_recorder.ExpectEntryMetric(ukm_entry, "AbandonReason",
                                 static_cast<int>(abandon_reason));
  ukm_recorder.ExpectEntryMetric(ukm_entry, "LastMilestoneBeforeAbandon",
                                 static_cast<int>(abandon_milestone));
  if (!abandon_after_hiding_reason.has_value() ||
      abandon_after_hiding_reason == AbandonReason::kHidden) {
    if (ukm_entries.size() == 2ul) {
      // If there is a second abandonment entry, it must be because the load
      // of the SRP page is interrupted by the flushing browser-initiated
      // navigation.
      const ukm::mojom::UkmEntry* ukm_entry2 = ukm_entries[1].get();
      ukm_recorder.ExpectEntrySourceHasUrl(ukm_entry, url_srp());
      ukm_recorder.ExpectEntryMetric(
          ukm_entry2, "AbandonReason",
          static_cast<int>(AbandonReason::kNewOtherNavigationBrowserInitiated));
      // The exact abandonment milestone might vary but it must be after the
      // navigation finished committing (kDidCommit and above).
      const int64_t* last_milestone =
          ukm_recorder.GetEntryMetric(ukm_entry2, "LastMilestoneBeforeAbandon");
      EXPECT_GE(*last_milestone, (int64_t)NavigationMilestone::kDidCommit);
    } else {
      EXPECT_EQ(ukm_entries.size(), 1ul);
    }
  } else {
    EXPECT_EQ(ukm_entries.size(), 2ul);
    const ukm::mojom::UkmEntry* ukm_entry2 = ukm_entries[1].get();
    ukm_recorder.ExpectEntrySourceHasUrl(ukm_entry, url_srp());
    ukm_recorder.ExpectEntryMetric(
        ukm_entry2, "AbandonReason",
        static_cast<int>(abandon_after_hiding_reason.value()));
    ukm_recorder.ExpectEntryMetric(
        ukm_entry2, "LastMilestoneBeforeAbandon",
        static_cast<int>(
            NavigationMilestone::kNonRedirectResponseLoaderCallback));
  }
  for (auto milestone : all_milestones_with_performance_mark()) {
    if (abandon_milestone < milestone ||
        (!has_redirect &&
         milestone >= NavigationMilestone::kFirstRedirectedRequestStart &&
         milestone <=
             NavigationMilestone::kFirstRedirectResponseLoaderCallback)) {
      EXPECT_FALSE(ukm_recorder.EntryHasMetric(
          ukm_entry,
          AbandonedPageLoadMetricsObserver::NavigationMilestoneToString(
              milestone) +
              "Time"));
    } else if (milestone == NavigationMilestone::kFirstRedirectResponseStart ||
               milestone ==
                   NavigationMilestone::kFirstRedirectResponseLoaderCallback) {
      EXPECT_TRUE(ukm_recorder.EntryHasMetric(ukm_entry,
                                              "FirstRedirectResponseReceived"));
    } else if (milestone == NavigationMilestone::kNonRedirectResponseStart ||
               milestone ==
                   NavigationMilestone::kNonRedirectResponseLoaderCallback) {
      EXPECT_TRUE(ukm_recorder.EntryHasMetric(ukm_entry,
                                              "NonRedirectResponseReceived"));
    } else {
      EXPECT_EQ(
          milestone != NavigationMilestone::kNavigationStart,
          ukm_recorder.EntryHasMetric(
              ukm_entry,
              AbandonedPageLoadMetricsObserver::NavigationMilestoneToString(
                  milestone) +
                  "Time"));
    }
  }
}

void GWSAbandonedPageLoadMetricsObserverBrowserTest::LogAFTBeacons() {
  EXPECT_EQ(true,
            content::EvalJs(web_contents()->GetPrimaryMainFrame(),
                            content::JsReplace(R"(
    performance.mark($1, {startTime: 100});
    new Promise(resolve => {
      setTimeout(() => {
        performance.mark($2, {startTime: 200});
        resolve(true);
      }, 100);
    });
  )",
                                               internal::kGwsAFTStartMarkName,
                                               internal::kGwsAFTEndMarkName)));
}

net::EmbeddedTestServer*
GWSAbandonedPageLoadMetricsObserverBrowserTest::current_test_server() {
  return embedded_test_server();
}

// Test that a successful navigation to SRP will log all the navigation
// milestones metrics and none of the abandonment metrics.
IN_PROC_BROWSER_TEST_F(GWSAbandonedPageLoadMetricsObserverBrowserTest, Search) {
  ExpectTotalCountForAllNavigationMilestones(/*include_redirect=*/false, 0);
  ExpectEmptyNavigationAbandonmentUntilCommit();

  // SRP Navigation #1: Navigate to SRP.
  EXPECT_TRUE(content::NavigateToURL(web_contents(), url_srp()));

  // Navigate to a non-SRP page to flush the metrics.
  EXPECT_TRUE(content::NavigateToURL(web_contents(), url_non_srp_2()));

  // There should be a new entry for all the navigation milestones metrics.
  ExpectTotalCountForAllNavigationMilestones(/*include_redirect=*/false, 1);

  // There should be no new entry for the navigation abandonment metrics.
  ExpectEmptyNavigationAbandonmentUntilCommit();
}

// Test that a successful navigation to a non-SRP page will not log any
// navigation milestones metrics nor any of the abandonment metrics.
IN_PROC_BROWSER_TEST_F(GWSAbandonedPageLoadMetricsObserverBrowserTest,
                       NonSearch) {
  // Navigate to a non-SRP page.
  EXPECT_TRUE(content::NavigateToURL(web_contents(), url_non_srp()));

  // Navigate to another non-SRP page.
  EXPECT_TRUE(content::NavigateToURL(web_contents(), url_non_srp_2()));

  // There should be no entry for the navigation milestones metrics.
  ExpectTotalCountForAllNavigationMilestones(/*include_redirect=*/false, 0);

  // There should be no entry for the navigation abandonment metrics.
  ExpectEmptyNavigationAbandonmentUntilCommit();
}

IN_PROC_BROWSER_TEST_F(GWSAbandonedPageLoadMetricsObserverBrowserTest,
                       NonSRPRedirectToSRP) {
  // Navigate to a non-SRP page that redirects to SRP.
  EXPECT_TRUE(content::NavigateToURL(web_contents(),
                                     url_non_srp_redirect_to_srp(), url_srp()));

  // Navigate to a non-SRP page.
  EXPECT_TRUE(content::NavigateToURL(web_contents(), url_non_srp()));

  ExpectTotalCountForAllNavigationMilestones(
      /*include_redirect=*/true, /*count=*/1,
      std::string(internal::kSuffixWasNonSRP));

  // There should be no entry for the navigation abandonment metrics.
  ExpectEmptyNavigationAbandonmentUntilCommit();
}

IN_PROC_BROWSER_TEST_F(GWSAbandonedPageLoadMetricsObserverBrowserTest,
                       SRPRedirectToNonSRP) {
  // Navigate to a non-SRP page that redirects to SRP.
  EXPECT_TRUE(content::NavigateToURL(
      web_contents(), url_srp_redirect_to_non_srp(), url_non_srp()));

  // Navigate to a non-SRP page.
  EXPECT_TRUE(content::NavigateToURL(web_contents(), url_non_srp()));

  ExpectTotalCountForAllNavigationMilestones(/*include_redirect=*/true, 0);
  ExpectTotalCountForAllNavigationMilestones(
      /*include_redirect=*/true, /*count=*/0,
      std::string(internal::kSuffixWasNonSRP));

  // There should be no entry for the navigation abandonment metrics.
  ExpectEmptyNavigationAbandonmentUntilCommit();
}

// Test that a successful history navigation to SRP will log all the navigation
// milestones metrics and none of the abandonment metrics, except if the history
// navigation is served from BFCache. In that case, no metric will be recorded.
IN_PROC_BROWSER_TEST_F(GWSAbandonedPageLoadMetricsObserverBrowserTest,
                       HistoryNavigationToSrp) {
  // SRP Navigation #1: Navigate to SRP.
  EXPECT_TRUE(content::NavigateToURL(web_contents(), url_srp()));
  content::RenderFrameHostWrapper rfh_srp_1(
      web_contents()->GetPrimaryMainFrame());

  // Navigate to a non-SRP page to flush the metrics.
  EXPECT_TRUE(content::NavigateToURL(web_contents(), url_non_srp_2()));

  // There should be a new entry for all the navigation milestones metrics.
  ExpectTotalCountForAllNavigationMilestones(/*include_redirect=*/false, 1);

  // There should be no new entry for the navigation abandonment metrics.
  ExpectEmptyNavigationAbandonmentUntilCommit();

  // Test non-BFCache-restore history navigation. Ensure that the history
  // navigation won't restore from BFCache, by flushing the BFCache.
  web_contents()->GetController().GetBackForwardCache().Flush();
  EXPECT_TRUE(rfh_srp_1.WaitUntilRenderFrameDeleted());

  // SRP Navigation #2: Go back to SRP without restoring from BFCache.
  web_contents()->GetController().GoBack();
  EXPECT_TRUE(WaitForLoadStop(web_contents()));

  content::RenderFrameHostWrapper rfh_srp_2(
      web_contents()->GetPrimaryMainFrame());

  // Navigate to non-SRP page to flush the metrics.
  web_contents()->GetController().GoForward();
  EXPECT_TRUE(WaitForLoadStop(web_contents()));

  ExpectTotalCountForAllNavigationMilestones(/*include_redirect=*/false, 2);
  // Since we made a backward navigation, we will have metrics with
  // `ResponseFromCache`.
  ExpectTotalCountForAllNavigationMilestones(
      /*include_redirect=*/false, 1,
      std::string(internal::kSuffixResponseFromCache));
  ExpectEmptyNavigationAbandonmentUntilCommit();

  // SRP Navigation #3: Go back to SRP, potentially restoring from BFCache.
  if (content::BackForwardCache::IsBackForwardCacheFeatureEnabled()) {
    rfh_srp_2->IsInLifecycleState(
        content::RenderFrameHost::LifecycleState::kInBackForwardCache);
  }
  web_contents()->GetController().GoBack();
  EXPECT_TRUE(WaitForLoadStop(web_contents()));

  // Navigate to non-SRP page to flush the metrics.
  web_contents()->GetController().GoForward();
  EXPECT_TRUE(WaitForLoadStop(web_contents()));

  // If the navigation is a BFCache restore, no new entry is added to the
  // navigation milestones histograms.
  ExpectTotalCountForAllNavigationMilestones(
      /*include_redirect=*/false,
      content::BackForwardCache::IsBackForwardCacheFeatureEnabled() ? 2 : 3);
  ExpectTotalCountForAllNavigationMilestones(
      /*include_redirect=*/false,
      content::BackForwardCache::IsBackForwardCacheFeatureEnabled() ? 1 : 2,
      std::string(internal::kSuffixResponseFromCache));

  ExpectEmptyNavigationAbandonmentUntilCommit();
}

// Test that no metric will be recorded for prerender navigation and activation
// to SRP.
IN_PROC_BROWSER_TEST_F(GWSAbandonedPageLoadMetricsObserverBrowserTest,
                       PrerenderToSrp) {
  GURL url_srp_prerender(current_test_server()->GetURL(
      kSRPDomain, std::string(kSRPPath) + "prerender"));

  // Navigate to an initial SRP page and wait until load event.]
  auto waiter = CreatePageLoadMetricsTestWaiter();
  waiter->AddPageExpectation(
      PageLoadMetricsTestWaiter::TimingField::kLoadEvent);
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_srp()));
  waiter->Wait();

  ExpectTotalCountForAllNavigationMilestones(/*include_redirect=*/false, 1);
  ExpectEmptyNavigationAbandonmentUntilCommit();

  // Start a prerender to SRP.
  prerender_helper().AddPrerender(url_srp_prerender);

  // There should be only 1 entry for all the navigation milestones metrics, for
  // the initial SRP navigation.
  ExpectTotalCountForAllNavigationMilestones(/*include_redirect=*/false, 1);
  ExpectEmptyNavigationAbandonmentUntilCommit();

  // Activate the prerendered SRP on the initial WebContents.
  content::TestActivationManager activation_manager(web_contents(),
                                                    url_srp_prerender);
  ASSERT_TRUE(
      content::ExecJs(web_contents()->GetPrimaryMainFrame(),
                      content::JsReplace("location = $1", url_srp_prerender)));
  activation_manager.WaitForNavigationFinished();
  EXPECT_TRUE(activation_manager.was_activated());

  // Navigate to a non-SRP page to flush the metrics.
  EXPECT_TRUE(content::NavigateToURL(web_contents(), url_non_srp_2()));

  // There should be no new entry for the navigation milestones and abandonment
  // metrics.
  ExpectTotalCountForAllNavigationMilestones(/*include_redirect=*/false, 1);
  ExpectEmptyNavigationAbandonmentUntilCommit();
}

// Test SRP navigations that are cancelled by a new navigation, at various
// points during the navigation.  Note we are only testing with throttleable
// milestones for this test since the new navigation might take a while to
// arrive on the browser side, and the oldnavigation might have advanced if
// it's not actually paused.
IN_PROC_BROWSER_TEST_F(GWSAbandonedPageLoadMetricsObserverBrowserTest,
                       SearchCancelledByNewNavigation) {
  for (NavigationMilestone milestone : all_throttleable_milestones()) {
    for (AbandonReason reason :
         {AbandonReason::kNewReloadNavigation,
          AbandonReason::kNewHistoryNavigation,
          AbandonReason::kNewOtherNavigationBrowserInitiated,
          AbandonReason::kNewOtherNavigationRendererInitiated}) {
      TestNavigationAbandonment(
          reason, milestone, GetTargetURLForMilestone(milestone),
          /*expect_milestone_successful=*/true,
          /*expect_committed=*/false, web_contents(),
          base::BindLambdaForTesting(
              [&](content::NavigationHandle* navigation_handle) {
                // Navigate to a non-SRP page, which will trigger the
                // cancellation of the SRP navigation. The type of navigation is
                // determined by the `reason` to be tested.
                if (reason == AbandonReason::kNewReloadNavigation) {
                  EXPECT_TRUE(ExecJs(web_contents()->GetPrimaryMainFrame(),
                                     "location.reload();"));
                } else if (reason == AbandonReason::kNewHistoryNavigation) {
                  web_contents()->GetController().GoBack();
                } else if (reason ==
                           AbandonReason::kNewOtherNavigationBrowserInitiated) {
                  web_contents()->GetController().LoadURL(
                      GURL("about:blank"), content::Referrer(),
                      ui::PAGE_TRANSITION_LINK, std::string());
                } else {
                  EXPECT_TRUE(ExecJs(web_contents()->GetPrimaryMainFrame(),
                                     "location.href = 'about:blank';"));
                }
                EXPECT_TRUE(WaitForLoadStop(web_contents()));
              }),
          std::nullopt, base::OnceCallback<void()>());
    }
  }
}

// Test SRP navigations that are cancelled by `content::WebContents::Stop()`
// (which can be triggered by e.g. the stop button), at various points during
// the navigation.
IN_PROC_BROWSER_TEST_F(GWSAbandonedPageLoadMetricsObserverBrowserTest,
                       SearchCancelledByWebContentsStop) {
  for (NavigationMilestone milestone : all_testable_milestones()) {
    TestNavigationAbandonment(
        AbandonReason::kExplicitCancellation, milestone,
        GetTargetURLForMilestone(milestone),
        /*expect_milestone_successful=*/true,
        /*expect_committed=*/false, web_contents(),
        base::BindOnce(
            [](content::WebContents* web_contents,
               content::NavigationHandle* navigation_handle) {
              // Stop the navigation to SRP.
              web_contents->Stop();
            },
            web_contents()),
        std::nullopt, base::OnceCallback<void()>());
  }
}

// Test SRP navigations that are abandoned because the WebContents is hidden
// at various points during the navigation. Note that the navigation itself
// might continue to commit, but we will count it as "abandoned" as soon as it's
// hidden and stop recording navigation milestones metrics after that.
// TODO(crbug.com/372878281): Flaky on Mac builds.
#if BUILDFLAG(IS_MAC)
#define MAYBE_SearchTabHidden DISABLED_SearchTabHidden
#else
#define MAYBE_SearchTabHidden SearchTabHidden
#endif
IN_PROC_BROWSER_TEST_F(GWSAbandonedPageLoadMetricsObserverBrowserTest,
                       MAYBE_SearchTabHidden) {
  content::WebContents* contents = web_contents();
  for (NavigationMilestone milestone : all_testable_milestones()) {
    // Make sure the WebContents is currently shown, before hiding it later.
    ShowWebContents(contents);

    TestNavigationAbandonment(AbandonReason::kHidden, milestone,
                              GetTargetURLForMilestone(milestone),
                              /*expect_milestone_successful=*/true,
                              /*expect_committed=*/true, contents,
                              base::BindLambdaForTesting(
                                  [this, contents](content::NavigationHandle*) {
                                    // Hide the tab during navigation to SRP.
                                    HideWebContents(contents);
                                  }),
                              std::nullopt, base::OnceCallback<void()>());
  }
}

// Similar to SearchTabHidden, but the navigation starts out with a non-SRP
// URL, that later redirects to SRP.
// TODO(crbug.com/372878281): Re-enable on Mac builds.
#if BUILDFLAG(IS_MAC)
#define MAYBE_NonSRPRedirectToSRP_Hidden DISABLED_NonSRPRedirectToSRP_Hidden
#else
#define MAYBE_NonSRPRedirectToSRP_Hidden NonSRPRedirectToSRP_Hidden
#endif
IN_PROC_BROWSER_TEST_F(GWSAbandonedPageLoadMetricsObserverBrowserTest,
                       MAYBE_NonSRPRedirectToSRP_Hidden) {
  content::WebContents* contents = web_contents();
  for (NavigationMilestone milestone : all_throttleable_milestones()) {
    // Make sure the WebContents is currently shown, before hiding it later.
    ShowWebContents(contents);

    TestNavigationAbandonment(AbandonReason::kHidden, milestone,
                              url_non_srp_redirect_to_srp(),
                              /*expect_milestone_successful=*/true,
                              /*expect_committed=*/true, contents,
                              base::BindLambdaForTesting(
                                  [this, contents](content::NavigationHandle*) {
                                    // Hide the tab during navigation to SRP.
                                    HideWebContents(contents);
                                  }),
                              std::nullopt, base::OnceCallback<void()>());
  }
}

// Similar to SearchTabHidden, but after the navigation is abandoned for the
// first time due to hiding, it gets abandoned again for the second time by
// explicit cancellation.
IN_PROC_BROWSER_TEST_F(GWSAbandonedPageLoadMetricsObserverBrowserTest,
                       SearchTabHiddenThenStopped) {
  content::WebContents* contents = web_contents();
  // Make sure the WebContents is currently shown, before hiding it later.
  ShowWebContents(contents);

  TestNavigationAbandonment(
      AbandonReason::kHidden,
      // Test hiding at kNavigationStart, then stop the navigation on
      // kNonRedirectResponseLoaderCallback.
      NavigationMilestone::kNavigationStart, url_srp(),
      /*expect_milestone_successful=*/true,
      /*expect_committed=*/false, contents,
      base::BindLambdaForTesting([this, contents](content::NavigationHandle*) {
        // Hide the tab during navigation to SRP.
        HideWebContents(contents);
      }),
      AbandonReason::kExplicitCancellation,
      base::BindOnce(
          [](content::WebContents* web_contents) {
            // Stop the navigation to SRP.
            web_contents->Stop();
          },
          contents));
}

// Similar to above, but the navigation starts out with a non-SRP URL, that
// later redirects to SRP.
IN_PROC_BROWSER_TEST_F(GWSAbandonedPageLoadMetricsObserverBrowserTest,
                       SearchTabHiddenThenStopped_NonSRPRedirectToSRP) {
  content::WebContents* contents = web_contents();
  for (NavigationMilestone milestone :
       {NavigationMilestone::kNavigationStart,
        NavigationMilestone::kFirstRedirectResponseLoaderCallback}) {
    // Make sure the WebContents is currently shown, before hiding it later.
    ShowWebContents(contents);

    TestNavigationAbandonment(
        // Test hiding at `milestone`, then stop the navigation on
        // NON_REDIRECT_RESPONSE.
        AbandonReason::kHidden, milestone, url_non_srp_redirect_to_srp(),
        /*expect_milestone_successful=*/true,
        /*expect_committed=*/false, contents,
        base::BindLambdaForTesting(
            [this, contents](content::NavigationHandle*) {
              // Hide the tab during navigation to SRP.
              HideWebContents(contents);
            }),
        AbandonReason::kExplicitCancellation,
        base::BindOnce(
            [](content::WebContents* web_contents) {
              // Stop the navigation to SRP.
              web_contents->Stop();
            },
            contents));
  }
}

// Test that if a navigation was abandoned by hiding multiple times, only the
// first hiding will be logged.
// TODO(crbug.com/372878281): Flaky on Mac builds.
#if BUILDFLAG(IS_MAC)
#define MAYBE_SearchTabHiddenMultipleTimes DISABLED_SearchTabHiddenMultipleTimes
#else
#define MAYBE_SearchTabHiddenMultipleTimes SearchTabHiddenMultipleTimes
#endif
IN_PROC_BROWSER_TEST_F(GWSAbandonedPageLoadMetricsObserverBrowserTest,
                       MAYBE_SearchTabHiddenMultipleTimes) {
  content::WebContents* contents = web_contents();
  // Make sure the WebContents is currently shown, before hiding it later.
  ShowWebContents(contents);

  TestNavigationAbandonment(
      AbandonReason::kHidden,
      // Test hiding at kNavigationStart, then stop the navigation on
      // kNonRedirectResponseLoaderCallback.
      NavigationMilestone::kNavigationStart, url_srp(),
      /*expect_milestone_successful=*/true,
      /*expect_committed=*/true, contents,
      base::BindLambdaForTesting([this, contents](content::NavigationHandle*) {
        // Hide the tab during navigation to SRP.
        HideWebContents(contents);
      }),
      AbandonReason::kHidden, base::BindLambdaForTesting([this, contents]() {
        // Briefly show and re-hide the tab during navigation to SRP.
        ShowWebContents(contents);
        HideWebContents(contents);
      }));
}

// Test SRP navigations that are cancelled by closing the WebContents at various
// points during the navigation. Note we are only testing with throttleable
// milestones for this teset since the close notification might take a while to
// arrive on the browser side, and the navigation might have advanced if it's
// not actually paused.
IN_PROC_BROWSER_TEST_F(GWSAbandonedPageLoadMetricsObserverBrowserTest,
                       SearchCancelledByTabClose) {
  for (NavigationMilestone milestone : all_throttleable_milestones()) {
    // Create a popup to do the navigation in, so that we can close the
    // WebContents without closing the whole browsr.
    content::TestNavigationObserver popup_observer(url_non_srp());
    popup_observer.StartWatchingNewWebContents();
    EXPECT_TRUE(ExecJs(web_contents()->GetPrimaryMainFrame(),
                       content::JsReplace("window.open($1)", url_non_srp())));
    popup_observer.Wait();
    content::WebContents* popup_contents =
        browser()->GetTabStripModel()->GetActiveWebContents();

    TestNavigationAbandonment(
        AbandonReason::kFrameRemoved, milestone,
        GetTargetURLForMilestone(milestone),
        /*expect_milestone_successful=*/true,
        /*expect_committed=*/false, popup_contents,
        base::BindOnce(
            [](content::WebContents* web_contents,
               content::NavigationHandle* navigation_handle) {
              content::WebContentsDestroyedWatcher destroyed_watcher(
                  web_contents);
              EXPECT_TRUE(ExecJs(web_contents, "window.close();"));
              destroyed_watcher.Wait();
            },
            popup_contents),
        std::nullopt, base::OnceCallback<void()>());
  }
}

// Test SRP navigations that are cancelled by a NavigationThrottle at various
// points during the navigation.
IN_PROC_BROWSER_TEST_F(GWSAbandonedPageLoadMetricsObserverBrowserTest,
                       SearchCancelledByNavigationThrottle) {
  for (content::NavigationThrottle::ThrottleAction action :
       {content::NavigationThrottle::CANCEL,
        content::NavigationThrottle::CANCEL_AND_IGNORE}) {
    for (content::TestNavigationThrottle::ResultSynchrony synchrony :
         {content::TestNavigationThrottle::SYNCHRONOUS,
          content::TestNavigationThrottle::ASYNCHRONOUS}) {
      for (NavigationMilestone milestone : all_throttleable_milestones()) {
        content::TestNavigationThrottleInserter throttle_inserter(
            web_contents(),
            base::BindLambdaForTesting([&](content::NavigationThrottleRegistry&
                                               registry) -> void {
              auto& handle = registry.GetNavigationHandle();
              if (handle.GetURL() != url_srp() &&
                  handle.GetURL() != url_srp_redirect()) {
                return;
              }
              content::TestNavigationThrottle::ThrottleMethod method =
                  content::TestNavigationThrottle::WILL_START_REQUEST;
              if (milestone ==
                  NavigationMilestone::kFirstRedirectResponseLoaderCallback) {
                method = content::TestNavigationThrottle::WILL_REDIRECT_REQUEST;
              } else if (milestone == NavigationMilestone::
                                          kNonRedirectResponseLoaderCallback) {
                method = content::TestNavigationThrottle::WILL_PROCESS_RESPONSE;
              }
              auto throttle =
                  std::make_unique<content::TestNavigationThrottle>(registry);
              throttle->SetResponse(method, synchrony, action);
              registry.AddThrottle(std::move(throttle));
            }));
        TestNavigationAbandonment(
            AbandonReason::kInternalCancellation, milestone,
            GetTargetURLForMilestone(milestone),
            /*expect_milestone_successful=*/false,
            /*expect_committed=*/false, web_contents(),
            base::BindOnce(base::BindOnce(
                [](content::WebContents* web_contents,
                   content::NavigationHandle* navigation_handle) {},
                web_contents())),
            std::nullopt, base::OnceCallback<void()>());
      }
    }
  }
}

// Test SRP navigations that are turned to commit an error page by
// a NavigationThrottle at various points during the navigation. Note that the
// navigation itself will commit, but since it's committing an error page
// instead of SRP, we will count it as "abandoned" as soon as it's turned into
// an error page, and stop recording navigation milestone metrics after that.
IN_PROC_BROWSER_TEST_F(GWSAbandonedPageLoadMetricsObserverBrowserTest,
                       SearchTurnedToErrorPageByNavigationThrottle) {
  for (NavigationMilestone milestone : all_throttleable_milestones()) {
    content::TestNavigationThrottleInserter throttle_inserter(
        web_contents(),
        base::BindLambdaForTesting([&](content::NavigationThrottleRegistry&
                                           registry) -> void {
          auto& handle = registry.GetNavigationHandle();
          if (handle.GetURL() != url_srp() &&
              handle.GetURL() != url_srp_redirect()) {
            return;
          }
          content::TestNavigationThrottle::ThrottleMethod method =
              content::TestNavigationThrottle::WILL_START_REQUEST;
          if (milestone ==
              NavigationMilestone::kFirstRedirectResponseLoaderCallback) {
            method = content::TestNavigationThrottle::WILL_REDIRECT_REQUEST;
          } else if (milestone ==
                     NavigationMilestone::kNonRedirectResponseLoaderCallback) {
            method = content::TestNavigationThrottle::WILL_PROCESS_RESPONSE;
          }
          auto throttle =
              std::make_unique<content::TestNavigationThrottle>(registry);
          throttle->SetResponse(
              method, content::TestNavigationThrottle::SYNCHRONOUS,
              milestone ==
                      NavigationMilestone::kNonRedirectResponseLoaderCallback
                  ? content::NavigationThrottle::BLOCK_RESPONSE
                  : content::NavigationThrottle::BLOCK_REQUEST);
          registry.AddThrottle(std::move(throttle));
        }));
    TestNavigationAbandonment(
        AbandonReason::kErrorPage, milestone,
        GetTargetURLForMilestone(milestone),
        /*expect_milestone_successful=*/false,
        /*expect_committed=*/true, web_contents(),
        base::BindOnce(
            base::BindOnce([](content::WebContents* web_contents,
                              content::NavigationHandle* navigation_handle) {},
                           web_contents())),
        std::nullopt, base::OnceCallback<void()>());
  }
}

// Test SRP navigations that are cancelled because the renderer process picked
// for it crashed. Note that this is only checking the case where the crash
// happens after we get the final response, since the final RenderFrameHost for
// the navigation only start being exposed at that point.
IN_PROC_BROWSER_TEST_F(GWSAbandonedPageLoadMetricsObserverBrowserTest,
                       SearchCancelledByRenderProcessGone) {
  TestNavigationAbandonment(
      AbandonReason::kRenderProcessGone,
      NavigationMilestone::kNonRedirectResponseLoaderCallback, url_srp(),

      /*expect_milestone_successful=*/true,
      /*expect_committed=*/false, web_contents(),
      base::BindOnce(
          [](content::WebContents* web_contents,
             content::NavigationHandle* navigation_handle) {
            content::RenderProcessHost* srp_rph =
                navigation_handle->GetRenderFrameHost()->GetProcess();
            content::RenderProcessHostWatcher crash_observer(
                srp_rph,
                content::RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
            srp_rph->Shutdown(0);
            crash_observer.Wait();
          },
          web_contents()),
      std::nullopt, base::OnceCallback<void()>());
}

// TODO(crbug.com/352578800): Flaky.
IN_PROC_BROWSER_TEST_F(GWSAbandonedPageLoadMetricsObserverBrowserTest,
                       DISABLED_TabHidden) {
  base::HistogramTester histogram_tester;

  auto waiter = CreatePageLoadMetricsTestWaiter();
  waiter->AddPageExpectation(
      PageLoadMetricsTestWaiter::TimingField::kFirstContentfulPaint);
  waiter->AddPageExpectation(
      PageLoadMetricsTestWaiter::TimingField::kLoadEvent);
  EXPECT_TRUE(content::NavigateToURL(web_contents(), url_srp()));
  waiter->Wait();

  // Log AFT beacons after receiving other loading milestones.
  LogAFTBeacons();

  // Hide the tab during page load.
  HideWebContents(web_contents());

  auto milesone_name =
      GetMilestoneToAbandonHistogramName(NavigationMilestone::kAFTEnd);
  auto abandoned_milesone_name = GetMilestoneToAbandonHistogramName(
      NavigationMilestone::kAFTEnd, AbandonReason::kHidden);
  EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(milesone_name),
              testing::ElementsAre(testing::Pair(abandoned_milesone_name, 1)));

  // There should be a new entry for all the navigation and loading milestones
  // metrics achieved before abandonment.
  ExpectTotalCountForAllNavigationMilestones(/*include_redirect=*/false, 1);
}

class GWSAbandonedPageLoadMetricsObserverWithIgnoreDuplicateFlagBrowserTest
    : public GWSAbandonedPageLoadMetricsObserverBrowserTest,
      public ::testing::WithParamInterface<bool> {
 public:
  GWSAbandonedPageLoadMetricsObserverWithIgnoreDuplicateFlagBrowserTest() =
      default;

  void SetUp() override {
    if (IsIgnoreDuplicateNavsEnabled()) {
      scoped_feature_list_.InitAndEnableFeature(features::kIgnoreDuplicateNavs);
    } else {
      scoped_feature_list_.InitAndDisableFeature(
          features::kIgnoreDuplicateNavs);
    }
    GWSAbandonedPageLoadMetricsObserverBrowserTest::SetUp();
  }

  void SetUpInProcessBrowserTestFixture() override {
    GWSAbandonedPageLoadMetricsObserverBrowserTest::
        SetUpInProcessBrowserTestFixture();
    // By default, IgnoreDuplicateNavs is disabled in tests to prevent
    // navigations from being unintentionally ignored. This test requires the
    // feature, so remove the switch.
    base::CommandLine::ForCurrentProcess()->RemoveSwitch(
        switches::kDisableIgnoreDuplicateNavsForTesting);
  }

 protected:
  bool IsIgnoreDuplicateNavsEnabled() { return GetParam(); }
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    All,
    GWSAbandonedPageLoadMetricsObserverWithIgnoreDuplicateFlagBrowserTest,
    ::testing::Bool());

// TODO(crbug.com/454577392): Re-enable after fixing.
IN_PROC_BROWSER_TEST_P(
    GWSAbandonedPageLoadMetricsObserverWithIgnoreDuplicateFlagBrowserTest,
    DISABLED_DuplicateNavigation_BrowserInitiated) {
  const bool ignore_duplicate_navs_enabled = IsIgnoreDuplicateNavsEnabled();
  EXPECT_TRUE(content::NavigateToURL(web_contents(), url_non_srp()));

  // 1. Start browser-initiated navigation to `url_srp()`
  content::TestNavigationManager nav_manager(web_contents(), url_srp());
  web_contents()->GetController().LoadURL(
      url_srp(), content::Referrer(), ui::PAGE_TRANSITION_LINK, std::string());
  // Pause the navigation at request start.
  EXPECT_TRUE(nav_manager.WaitForRequestStart());

  ukm::TestAutoSetUkmRecorder ukm_recorder;

  // 2. Navigate again, also to `url_srp()`.
  base::WeakPtr<content::NavigationHandle> nav_handle_for_url =
      web_contents()->GetController().LoadURL(url_srp(), content::Referrer(),
                                              ui::PAGE_TRANSITION_LINK,
                                              std::string());
  // Wait for the first navigation to finish.
  EXPECT_TRUE(nav_manager.WaitForNavigationFinished());
  // If duplicate navigations are ignored, the first navigation commits.
  // Otherwise, it's cancelled by the second.
  EXPECT_EQ(nav_manager.was_committed(), ignore_duplicate_navs_enabled);

  EXPECT_TRUE(content::WaitForLoadStop(web_contents()));
  EXPECT_EQ(url_srp(),
            web_contents()->GetPrimaryMainFrame()->GetLastCommittedURL());

  // If duplicate navigations are ignored, only the first navigation starts.
  // Otherwise, both do.
  histogram_tester().ExpectTotalCount(
      GetMilestoneHistogramName(NavigationMilestone::kNavigationStart),
      ignore_duplicate_navs_enabled ? 1 : 2);
  histogram_tester().ExpectTotalCount(
      GetMilestoneHistogramName(NavigationMilestone::kLoaderStart), 1);

  if (ignore_duplicate_navs_enabled) {
    ExpectTotalCountForAllNavigationMilestones(/*include_redirect=*/false, 1);
    // Check that no abandonment reason is set for the second navigation. Since
    // the first navigation was kept and committed, the second one was never
    // considered "abandoned", but rather ignored.
    for (auto milestone : all_milestones_with_performance_mark()) {
      EXPECT_TRUE(histogram_tester()
                      .GetTotalCountsForPrefix(
                          GetAbandonReasonAtMilestoneHistogramName(milestone))
                      .empty());
    }

    auto ukm_entries =
        ukm_recorder.GetEntriesByName("Navigation.DuplicateNavigationsIgnored");
    EXPECT_EQ(ukm_entries.size(), 1ul);
    ukm_recorder.ExpectEntryMetric(
        ukm_entries[0], "IgnoredDuplicateNavigationCount",
        ukm::GetExponentialBucketMinForCounts1000(1));
  } else {
    // Check that the abandonment reason is set correctly.
    EXPECT_THAT(histogram_tester().GetTotalCountsForPrefix(
                    GetAbandonReasonAtMilestoneHistogramName(
                        NavigationMilestone::kNavigationStart)),
                testing::UnorderedElementsAreArray(
                    ExpandHistograms({GetAbandonReasonAtMilestoneHistogramName(
                        NavigationMilestone::kNavigationStart)})));
    histogram_tester().ExpectUniqueSample(
        GetAbandonReasonAtMilestoneHistogramName(
            NavigationMilestone::kNavigationStart),
        AbandonReason::kNewDuplicateNavigation, 1);

    auto ukm_entries =
        ukm_recorder.GetEntriesByName("Navigation.DuplicateNavigationsIgnored");
    EXPECT_EQ(ukm_entries.size(), 0ul);
  }
}

IN_PROC_BROWSER_TEST_P(
    GWSAbandonedPageLoadMetricsObserverWithIgnoreDuplicateFlagBrowserTest,
    DuplicateNavigation_RendererInitiated) {
  const bool ignore_duplicate_navs_enabled = IsIgnoreDuplicateNavsEnabled();
  EXPECT_TRUE(content::NavigateToURL(web_contents(), url_non_srp()));

  auto waiter = CreatePageLoadMetricsTestWaiter();
  waiter->AddPageExpectation(
      PageLoadMetricsTestWaiter::TimingField::kLoadEvent);
  waiter->AddCustomUserTimingMarkExpectation("SearchBodyEnd");

  // 1. Start renderer-initiated navigation to `url_srp()`
  content::TestNavigationManager nav_manager(web_contents(), url_srp());
  EXPECT_TRUE(ExecJs(web_contents(),
                     content::JsReplace("location.href = $1;", url_srp())));
  // Pause the navigation at request start.
  EXPECT_TRUE(nav_manager.WaitForRequestStart());

  ukm::TestAutoSetUkmRecorder ukm_recorder;

  // 2. Navigate again, also to `url_srp()`.
  EXPECT_TRUE(ExecJs(web_contents(),
                     content::JsReplace("location.href = $1;", url_srp())));
  // Wait for the first navigation to finish.
  EXPECT_TRUE(nav_manager.WaitForNavigationFinished());
  // If duplicate navigations are ignored, the first navigation commits.
  // Otherwise, it's cancelled by the second.
  EXPECT_EQ(nav_manager.was_committed(), ignore_duplicate_navs_enabled);

  waiter->Wait();
  EXPECT_EQ(url_srp(),
            web_contents()->GetPrimaryMainFrame()->GetLastCommittedURL());

  // If duplicate navigations are ignored, only the first navigation starts.
  // Otherwise, both do.
  histogram_tester().ExpectTotalCount(
      GetMilestoneHistogramName(NavigationMilestone::kNavigationStart),
      ignore_duplicate_navs_enabled ? 1 : 2);
  histogram_tester().ExpectTotalCount(
      GetMilestoneHistogramName(NavigationMilestone::kLoaderStart), 1);

  if (ignore_duplicate_navs_enabled) {
    ExpectTotalCountForAllNavigationMilestones(/*include_redirect=*/false, 1);
    // Check that no abandonment reason is set for the second navigation. Since
    // the first navigation was kept and committed, the second one was never
    // considered "abandoned" in the traditional sense, but rather ignored.
    for (auto milestone : all_milestones_with_performance_mark()) {
      EXPECT_TRUE(histogram_tester()
                      .GetTotalCountsForPrefix(
                          GetAbandonReasonAtMilestoneHistogramName(milestone))
                      .empty());
    }

    auto ukm_entries =
        ukm_recorder.GetEntriesByName("Navigation.DuplicateNavigationsIgnored");
    EXPECT_EQ(ukm_entries.size(), 1ul);
    ukm_recorder.ExpectEntryMetric(
        ukm_entries[0], "IgnoredDuplicateNavigationCount",
        ukm::GetExponentialBucketMinForCounts1000(1));
  } else {
    // Check that the abandonment reason is set correctly.
    EXPECT_THAT(histogram_tester().GetTotalCountsForPrefix(
                    GetAbandonReasonAtMilestoneHistogramName(
                        NavigationMilestone::kNavigationStart)),
                testing::UnorderedElementsAreArray(
                    ExpandHistograms({GetAbandonReasonAtMilestoneHistogramName(
                        NavigationMilestone::kNavigationStart)})));
    histogram_tester().ExpectUniqueSample(
        GetAbandonReasonAtMilestoneHistogramName(
            NavigationMilestone::kNavigationStart),
        AbandonReason::kNewDuplicateNavigation, 1);

    auto ukm_entries =
        ukm_recorder.GetEntriesByName("Navigation.DuplicateNavigationsIgnored");
    EXPECT_EQ(ukm_entries.size(), 0ul);
  }
}

IN_PROC_BROWSER_TEST_F(GWSAbandonedPageLoadMetricsObserverBrowserTest,
                       MultipleDifferentRendererInitiatedNavigations) {
  EXPECT_TRUE(content::NavigateToURL(web_contents(), url_non_srp()));

  // 1. Start renderer-initiated navigation to `url_srp_redirect()`
  content::TestNavigationManager nav_manager(web_contents(),
                                             url_srp_redirect());
  EXPECT_TRUE(ExecJs(web_contents(), content::JsReplace("location.href = $1;",
                                                        url_srp_redirect())));
  // Pause the navigation at request start.
  EXPECT_TRUE(nav_manager.WaitForRequestStart());

  // 2. Navigate again but to `url_srp()`.
  EXPECT_TRUE(ExecJs(web_contents(),
                     content::JsReplace("location.href = $1;", url_srp())));
  // Run script to ensure that the second link click is already processed.
  EXPECT_TRUE(ExecJs(web_contents(), "console.log('Success');"));

  // Wait for the first navigation to finish.
  EXPECT_TRUE(nav_manager.WaitForNavigationFinished());
  // Ensure that the first_navigationdidn't commit.
  EXPECT_FALSE(nav_manager.was_committed());

  EXPECT_TRUE(content::WaitForLoadStop(web_contents()));
  EXPECT_EQ(url_srp(),
            web_contents()->GetPrimaryMainFrame()->GetLastCommittedURL());

  // Expect that the first navigation didn't get to LoaderStart.
  histogram_tester().ExpectTotalCount(
      GetMilestoneHistogramName(NavigationMilestone::kNavigationStart), 2);
  histogram_tester().ExpectTotalCount(
      GetMilestoneHistogramName(NavigationMilestone::kLoaderStart), 1);

  // Check that the abandonment reason is setcorrectly.
  EXPECT_THAT(histogram_tester().GetTotalCountsForPrefix(
                  GetAbandonReasonAtMilestoneHistogramName(
                      NavigationMilestone::kNavigationStart)),
              testing::UnorderedElementsAreArray(
                  ExpandHistograms({GetAbandonReasonAtMilestoneHistogramName(
                      NavigationMilestone::kNavigationStart)})));
  histogram_tester().ExpectUniqueSample(
      GetAbandonReasonAtMilestoneHistogramName(
          NavigationMilestone::kNavigationStart),
      AbandonReason::kNewOtherNavigationRendererInitiated, 1);
}

IN_PROC_BROWSER_TEST_F(GWSAbandonedPageLoadMetricsObserverBrowserTest,
                       SearchIncognitoMode) {
  // Explicitly allow http access for the incognito mode. Otherwise the
  // incognito mode cannot reach to the SRP domain.
  ScopedAllowHttpForHostnamesForTesting allow_http(
      {kSRPDomain}, browser()->GetProfile()->GetPrefs());

  // Navigate to SRP with incognito mode.
  BrowserWindowInterface* incognito = CreateIncognitoBrowser();
  content::WebContents* web_contents =
      incognito->GetTabStripModel()->GetActiveWebContents();
  EXPECT_TRUE(content::NavigateToURL(web_contents, url_srp()));

  // Navigate to a non-SRP page to flush the metrics.
  EXPECT_TRUE(content::NavigateToURL(web_contents, url_non_srp()));

  // There should be a new entry for all the navigation milestones metrics.
  ExpectTotalCountForAllNavigationMilestones(/*include_redirect=*/false, 1,
                                             ".Incognito");
}

class GWSAbandonedPageLoadMetricsObserverIsolatedModeBrowserTest
    : public GWSAbandonedPageLoadMetricsObserverBrowserTest {
 private:
  enterprise_isolated_mode::ScopedIsolatedModeOverrideForTesting
      scoped_isolated_mode_;
};

IN_PROC_BROWSER_TEST_F(
    GWSAbandonedPageLoadMetricsObserverIsolatedModeBrowserTest,
    SearchIsolatedMode) {
  // Explicitly allow http access for the isolated mode. Otherwise the
  // isolated mode cannot reach to the SRP domain.
  ScopedAllowHttpForHostnamesForTesting allow_http(
      {kSRPDomain}, browser()->GetProfile()->GetPrefs());

  // Navigate to SRP with isolated mode.
  BrowserWindowInterface* isolated = CreateIncognitoBrowser();
  ASSERT_TRUE(isolated->GetProfile()->IsEnterpriseIsolatedModeProfile());
  content::WebContents* web_contents =
      isolated->GetTabStripModel()->GetActiveWebContents();
  EXPECT_TRUE(content::NavigateToURL(web_contents, url_srp()));

  // Navigate to a non-SRP page to flush the metrics.
  EXPECT_TRUE(content::NavigateToURL(web_contents, url_non_srp()));

  // There should be a new entry for all the navigation milestones metrics.
  ExpectTotalCountForAllNavigationMilestones(/*include_redirect=*/false, 1,
                                             ".Isolated");
  ExpectTotalCountForAllNavigationMilestones(/*include_redirect=*/false, 0,
                                             ".Incognito");
  ExpectTotalCountForAllNavigationMilestones(/*include_redirect=*/false, 1);
}

// TODO(https://crbug.com/347706997): Test backgrounded case.
