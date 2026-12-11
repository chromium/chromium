// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/history_clusters/history_clusters_handler.h"

#include "base/memory/raw_ptr.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/test_future.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/history_clusters/history_clusters_metrics_logger.h"
#include "chrome/browser/prefs/incognito_mode_prefs.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/webui/history/browsing_history_handler.h"
#include "chrome/browser/ui/webui/history/history_ui.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/history_clusters/core/history_clusters_prefs.h"
#include "components/history_clusters/core/url_constants.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/webui/resources/cr_components/history_clusters/history_clusters.mojom.h"

namespace history_clusters {

namespace {

history::ClusterVisit CreateVisit(
    std::string url,
    float score,
    std::vector<std::string> related_searches = {}) {
  history::ClusterVisit visit;
  visit.annotated_visit = {
      {GURL{url}, 0}, {}, {}, {}, 0, 0, history::VisitSource::SOURCE_BROWSED};
  visit.annotated_visit.content_annotations.related_searches = related_searches;
  visit.score = score;
  visit.normalized_url = GURL{url};
  return visit;
}

bool IsOpenInIncognitoEnabled(ui::MenuModel* menu) {
  size_t index = 0;
  return ui::MenuModel::GetModelAndIndexForCommandId(
             IDC_CONTENT_CONTEXT_OPENLINKOFFTHERECORD, &menu, &index) &&
         menu->IsEnabledAt(index);
}

}  // namespace

class HistoryClustersHandlerBrowserTest : public InProcessBrowserTest {
 public:
  HistoryClustersHandlerBrowserTest() = default;
  ~HistoryClustersHandlerBrowserTest() override = default;

  void SetUpOnMainThread() override {
    browser()->GetProfile()->GetPrefs()->SetInteger(
        history_clusters::prefs::kLastSelectedTab,
        history_clusters::prefs::TabbedPage::GROUP);
    EXPECT_TRUE(ui_test_utils::NavigateToURL(
        browser(), GURL(GetChromeUIHistoryClustersURL())));
    EXPECT_TRUE(content::WaitForLoadStop(
        browser()->GetTabStripModel()->GetActiveWebContents()));
    handler_ = browser()
                   ->GetTabStripModel()
                   ->GetActiveWebContents()
                   ->GetWebUI()
                   ->GetController()
                   ->template GetAs<HistoryUI>()
                   ->GetHistoryClustersHandlerForTesting();
  }

 protected:
  raw_ptr<HistoryClustersHandler, AcrossTasksDanglingUntriaged> handler_;
};

// Tests whether the handler opens all the given URLs in the same tab group and
// and in the expected order.
IN_PROC_BROWSER_TEST_F(HistoryClustersHandlerBrowserTest,
                       OpenVisitUrlsInTabGroup) {
  auto* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_EQ(1, tab_strip_model->count());

  std::vector<mojom::URLVisitPtr> visits;
  auto visit1 = mojom::URLVisit::New();
  visit1->normalized_url = GURL("https://foo");
  visits.push_back(std::move(visit1));
  auto visit2 = mojom::URLVisit::New();
  visit2->normalized_url = GURL("https://bar");
  visits.push_back(std::move(visit2));

  handler_->OpenVisitUrlsInTabGroup(std::move(visits), std::nullopt);
  ASSERT_EQ(3, tab_strip_model->count());

  ASSERT_EQ(tab_strip_model->GetTabGroupForTab(1).value(),
            tab_strip_model->GetTabGroupForTab(2).value());

  ASSERT_EQ(GURL("https://foo"),
            tab_strip_model->GetWebContentsAt(1)->GetVisibleURL());
  ASSERT_EQ(GURL("https://bar"),
            tab_strip_model->GetWebContentsAt(2)->GetVisibleURL());
}

// TODO(crbug.com/40847129): Flaky.
IN_PROC_BROWSER_TEST_F(HistoryClustersHandlerBrowserTest,
                       DISABLED_OpenVisitUrlsInTabGroupHardCap) {
  auto* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_EQ(1, tab_strip_model->count());

  std::vector<mojom::URLVisitPtr> visits;
  for (size_t i = 0; i < 50; ++i) {
    auto visit = mojom::URLVisit::New();
    visit->normalized_url = GURL("https://foo");
    visits.push_back(std::move(visit));
  }

  // Verify that we open 32 at maximum. Including the NTP, that's 33 total.
  handler_->OpenVisitUrlsInTabGroup(std::move(visits), std::nullopt);
  ASSERT_EQ(33, tab_strip_model->count());
}

IN_PROC_BROWSER_TEST_F(HistoryClustersHandlerBrowserTest,
                       RecordUIVisitActions) {
  auto* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_EQ(1, tab_strip_model->count());

  base::HistogramTester histogram_tester;

  handler_->RecordVisitAction(mojom::VisitAction::kClicked, 0,
                              mojom::VisitType::kNonSRP);
  histogram_tester.ExpectBucketCount("History.Clusters.UIActions.Visit.Clicked",
                                     0, 1);
  histogram_tester.ExpectBucketCount(
      "History.Clusters.UIActions.nonSRPVisit.Clicked", 0, 1);

  handler_->RecordVisitAction(mojom::VisitAction::kDeleted, 0,
                              mojom::VisitType::kSRP);
  histogram_tester.ExpectBucketCount("History.Clusters.UIActions.Visit.Deleted",
                                     0, 1);
  histogram_tester.ExpectBucketCount(
      "History.Clusters.UIActions.SRPVisit.Deleted", 0, 1);

  content::WebContentsDestroyedWatcher destroyed_watcher(
      tab_strip_model->GetWebContentsAt(0));
  tab_strip_model->CloseWebContentsAt(0, TabCloseTypes::CLOSE_USER_GESTURE);
  destroyed_watcher.Wait();

  histogram_tester.ExpectUniqueSample(
      "History.Clusters.Actions.FinalState.NumberLinksOpened", 1, 1);
  histogram_tester.ExpectUniqueSample(
      "History.Clusters.Actions.FinalState.NumberIndividualVisitsDeleted", 1,
      1);
}

IN_PROC_BROWSER_TEST_F(HistoryClustersHandlerBrowserTest,
                       RecordUIClusterActions) {
  auto* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_EQ(1, tab_strip_model->count());

  base::HistogramTester histogram_tester;

  handler_->RecordClusterAction(mojom::ClusterAction::kVisitClicked, 0);
  histogram_tester.ExpectUniqueSample(
      "History.Clusters.UIActions.Cluster.VisitClicked", 0, 1);
  handler_->RecordClusterAction(mojom::ClusterAction::kDeleted, 0);
  histogram_tester.ExpectUniqueSample(
      "History.Clusters.UIActions.Cluster.Deleted", 0, 1);

  content::WebContentsDestroyedWatcher destroyed_watcher(
      tab_strip_model->GetWebContentsAt(0));
  tab_strip_model->CloseWebContentsAt(0, TabCloseTypes::CLOSE_USER_GESTURE);
  destroyed_watcher.Wait();

  histogram_tester.ExpectUniqueSample(
      "History.Clusters.Actions.FinalState.NumberClustersDeleted", 1, 1);
}

IN_PROC_BROWSER_TEST_F(HistoryClustersHandlerBrowserTest,
                       RecordUIRelatedSearchActions) {
  auto* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_EQ(1, tab_strip_model->count());

  base::HistogramTester histogram_tester;

  handler_->RecordRelatedSearchAction(mojom::RelatedSearchAction::kClicked, 0);
  histogram_tester.ExpectUniqueSample(
      "History.Clusters.UIActions.RelatedSearch.Clicked", 0, 1);

  content::WebContentsDestroyedWatcher destroyed_watcher(
      tab_strip_model->GetWebContentsAt(0));
  tab_strip_model->CloseWebContentsAt(0, TabCloseTypes::CLOSE_USER_GESTURE);
  destroyed_watcher.Wait();

  histogram_tester.ExpectUniqueSample(
      "History.Clusters.Actions.FinalState.NumberRelatedSearchesClicked", 1, 1);
}

IN_PROC_BROWSER_TEST_F(HistoryClustersHandlerBrowserTest,
                       RecordUnsuccessfulOutcome) {
  auto* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_EQ(1, tab_strip_model->count());

  base::HistogramTester histogram_tester;

  handler_->RecordToggledVisibility(false);

  content::WebContentsDestroyedWatcher destroyed_watcher(
      tab_strip_model->GetWebContentsAt(0));
  tab_strip_model->CloseWebContentsAt(0, TabCloseTypes::CLOSE_USER_GESTURE);
  destroyed_watcher.Wait();

  histogram_tester.ExpectUniqueSample(
      "History.Clusters.Actions.FinalState.NumberVisibilityToggles", 1, 1);
}

// Just a basic test that we transform the data to mojom. A lot of the meat of
// the visit hiding logic is within QueryClustersState and HistoryClustersUtil.
IN_PROC_BROWSER_TEST_F(HistoryClustersHandlerBrowserTest,
                       QueryClustersResultToMojom_Integration) {
  std::vector<history::Cluster> clusters;

  history::Cluster cluster;
  cluster.cluster_id = history::ClusterId(4);
  cluster.related_searches = {"one", "two", "three", "four", "five"};
  cluster.visits.push_back(CreateVisit("https://low-score-1", .4));
  cluster.visits.push_back(CreateVisit("https://low-score-1", .4));

  clusters.push_back(cluster);

  mojom::QueryResultPtr mojom_result = QueryClustersResultToMojom(
      browser()->GetProfile(), "query", clusters, true, false);

  EXPECT_EQ(mojom_result->query, "query");
  EXPECT_EQ(mojom_result->can_load_more, true);
  EXPECT_EQ(mojom_result->is_continuation, false);

  ASSERT_EQ(mojom_result->clusters.size(), 1u);
  const auto& cluster_mojom = mojom_result->clusters[0];

  EXPECT_EQ(cluster_mojom->id, 4);
  const auto& visits = cluster_mojom->visits;
  ASSERT_EQ(visits.size(), 2u);
  // Test that the hidden attribute is passed through to mojom.
  ASSERT_EQ(cluster_mojom->related_searches.size(), 5u);
  EXPECT_EQ(cluster_mojom->related_searches[0]->query, "one");
  EXPECT_EQ(cluster_mojom->related_searches[1]->query, "two");
  EXPECT_EQ(cluster_mojom->related_searches[2]->query, "three");
  EXPECT_EQ(cluster_mojom->related_searches[3]->query, "four");
  EXPECT_EQ(cluster_mojom->related_searches[4]->query, "five");
}

// TODO(crbug.com/401535901): Test is flaky.
IN_PROC_BROWSER_TEST_F(HistoryClustersHandlerBrowserTest,
                       DISABLED_RemoveVisitByUrlAndTime) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url = embedded_test_server()->GetURL("/simple.html");
  // Open in a new tab to keep the history clusters UI open.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  history::QueryResults history_query_results;
  base::RunLoop run_loop;
  base::CancelableTaskTracker tracker;
  HistoryServiceFactory::GetForProfile(browser()->GetProfile(),
                                       ServiceAccessType::EXPLICIT_ACCESS)
      ->QueryHistory(
          std::u16string(), history::QueryOptions(),
          base::BindLambdaForTesting([&](history::QueryResults results) {
            history_query_results = std::move(results);
            run_loop.Quit();
          }),
          &tracker);
  run_loop.Run();
  EXPECT_EQ(history_query_results.size(), 1u);

  base::test::TestFuture<bool> future;
  handler_->RemoveVisitByUrlAndTime(
      url,
      history_query_results[0].visit_time().InMillisecondsFSinceUnixEpoch(),
      future.GetCallback());
  bool success = future.Take();
  ASSERT_TRUE(success);

  // Verify the history entry is no longer there.
  ui_test_utils::HistoryEnumerator enumerator(browser()->GetProfile());
  EXPECT_EQ(0u, enumerator.urls().size());
}

IN_PROC_BROWSER_TEST_F(HistoryClustersHandlerBrowserTest,
                       OpenInIncognitoRespectsIncognitoModePolicy) {
  // Disable incognito mode, the menu option should not appear.
  const GURL test_url("https://www.foo.com/");
  IncognitoModePrefs::SetAvailability(
      browser()->GetProfile()->GetPrefs(),
      policy::IncognitoModeAvailability::kDisabled);
  auto menu_model =
      handler_->CreateHistoryClustersSidePanelContextMenuForTesting(browser(),
                                                                    test_url);
  EXPECT_FALSE(IsOpenInIncognitoEnabled(menu_model.get()));

  // Enable incognito mode, the menu option should appear as expected.
  IncognitoModePrefs::SetAvailability(
      browser()->GetProfile()->GetPrefs(),
      policy::IncognitoModeAvailability::kEnabled);
  menu_model = handler_->CreateHistoryClustersSidePanelContextMenuForTesting(
      browser(), test_url);
  EXPECT_TRUE(IsOpenInIncognitoEnabled(menu_model.get()));
}

IN_PROC_BROWSER_TEST_F(HistoryClustersHandlerBrowserTest,
                       OpenInIncognitoRespectsDisabledForIncognitoBrowsers) {
  // Assert the option is enabled for regular browsers.
  const GURL test_url("https://www.foo.com/");
  auto menu_model =
      handler_->CreateHistoryClustersSidePanelContextMenuForTesting(browser(),
                                                                    test_url);
  EXPECT_TRUE(IsOpenInIncognitoEnabled(menu_model.get()));

  // Assert the option is disabled for incognito browsers.
  menu_model = handler_->CreateHistoryClustersSidePanelContextMenuForTesting(
      CreateIncognitoBrowser(), test_url);
  EXPECT_FALSE(IsOpenInIncognitoEnabled(menu_model.get()));
}

IN_PROC_BROWSER_TEST_F(HistoryClustersHandlerBrowserTest,
                       OpenHistoryUrl_RejectsDisallowedUrls) {
  auto* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_EQ(1, tab_strip_model->count());
  const GURL initial_url =
      tab_strip_model->GetActiveWebContents()->GetVisibleURL();

  auto click_modifiers = ui::mojom::ClickModifiers::New();

  // Test javascript: URL is rejected.
  handler_->OpenHistoryUrl(GURL("javascript:alert(1)"),
                           click_modifiers.Clone());
  EXPECT_EQ(1, tab_strip_model->count());
  EXPECT_EQ(initial_url,
            tab_strip_model->GetActiveWebContents()->GetVisibleURL());

  // Test chrome:// URL is rejected.
  handler_->OpenHistoryUrl(GURL("chrome://version"), click_modifiers.Clone());
  EXPECT_EQ(1, tab_strip_model->count());
  EXPECT_EQ(initial_url,
            tab_strip_model->GetActiveWebContents()->GetVisibleURL());

  // Test about:blank URL is rejected.
  handler_->OpenHistoryUrl(GURL("about:blank"), click_modifiers.Clone());
  EXPECT_EQ(1, tab_strip_model->count());
  EXPECT_EQ(initial_url,
            tab_strip_model->GetActiveWebContents()->GetVisibleURL());

  // Test invalid URL is rejected.
  handler_->OpenHistoryUrl(GURL("not a valid url"), click_modifiers.Clone());
  EXPECT_EQ(1, tab_strip_model->count());
  EXPECT_EQ(initial_url,
            tab_strip_model->GetActiveWebContents()->GetVisibleURL());
}

IN_PROC_BROWSER_TEST_F(HistoryClustersHandlerBrowserTest,
                       OpenHistoryUrl_OpensValidUrls) {
  auto* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_EQ(1, tab_strip_model->count());

  auto click_modifiers = ui::mojom::ClickModifiers::New();
  handler_->OpenHistoryUrl(GURL("https://example.com/"),
                           std::move(click_modifiers));

  // In History UI, the default disposition opens a new foreground tab.
  EXPECT_EQ(2, tab_strip_model->count());
  EXPECT_EQ(GURL("https://example.com/"),
            tab_strip_model->GetWebContentsAt(1)->GetVisibleURL());
}

IN_PROC_BROWSER_TEST_F(HistoryClustersHandlerBrowserTest,
                       OpenVisitUrlsInTabGroup_FiltersDisallowedUrls) {
  auto* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_EQ(1, tab_strip_model->count());

  std::vector<mojom::URLVisitPtr> visits;
  auto visit1 = mojom::URLVisit::New();
  visit1->normalized_url = GURL("javascript:alert(1)");
  visits.push_back(std::move(visit1));

  auto visit2 = mojom::URLVisit::New();
  visit2->normalized_url = GURL("chrome://settings");
  visits.push_back(std::move(visit2));

  auto visit3 = mojom::URLVisit::New();
  visit3->normalized_url = GURL("https://valid.com");
  visits.push_back(std::move(visit3));

  handler_->OpenVisitUrlsInTabGroup(std::move(visits), std::nullopt);

  // Only the valid https URL should open as a new tab (total count becomes 2).
  ASSERT_EQ(2, tab_strip_model->count());
  EXPECT_EQ(GURL("https://valid.com"),
            tab_strip_model->GetWebContentsAt(1)->GetVisibleURL());
}

IN_PROC_BROWSER_TEST_F(HistoryClustersHandlerBrowserTest, PickUpCujEvents) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url = embedded_test_server()->GetURL("/title1.html");

  int enter_count = 0;
  auto enter_sub = ui::ElementTracker::GetElementTracker()
                       ->AddCustomEventInAnyContextCallback(
                           kPickUpEnteredViaHistoryEventId,
                           base::BindLambdaForTesting(
                               [&](ui::TrackedElement*) { ++enter_count; }));

  // Journeys: related-search chips are excluded; real visits emit kHistory.
  handler_->OpenHistoryUrl(GURL("https://www.google.com/search?q=example"),
                           ui::mojom::ClickModifiers::New());
  EXPECT_EQ(enter_count, 0);
  browser()->GetTabStripModel()->ActivateTabAt(0);
  handler_->OpenHistoryUrl(url, ui::mojom::ClickModifiers::New());
  EXPECT_EQ(enter_count, 1);

  // chrome://history "By date": NavigateToUrl (footer/settings) and auxclick
  // are excluded; plain left-click on a rendered entry emits kHistory.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  browser()->GetProfile()->GetPrefs()->SetInteger(
      history_clusters::prefs::kLastSelectedTab,
      history_clusters::prefs::TabbedPage::DATE);
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL("chrome://history/")));
  content::WebContents* contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  auto* history_handler = contents->GetWebUI()
                              ->GetController()
                              ->template GetAs<HistoryUI>()
                              ->GetBrowsingHistoryHandlerForTesting();
  ASSERT_NE(history_handler, nullptr);
  history_handler->NavigateToUrl(embedded_test_server()->GetURL("/title2.html"),
                                 /*open_in_new_tab=*/true,
                                 ui::mojom::ClickModifiers::New());
  EXPECT_EQ(enter_count, 1);
  browser()->GetTabStripModel()->ActivateTabAt(
      browser()->GetTabStripModel()->GetIndexOfWebContents(contents));

  ASSERT_EQ(url.spec(), content::EvalJs(contents, content::JsReplace(
                                                      R"((async () => {
    for (let i = 0; i < 300; ++i) {
      for (const item of document.querySelector('history-app')?.shadowRoot
          ?.querySelector('#history')?.shadowRoot
          ?.querySelectorAll('history-item') ?? []) {
        const link = item.shadowRoot?.querySelector('#link');
        if (link?.href === $1) { window.testLink = link; return link.href; }
      }
      await new Promise(r => setTimeout(r, 50));
    }
    return '';
  })())",
                                                      url.spec())));

  // Middle-click opens a background tab (no entry); Shift+click opens a new
  // foreground window and plain left-click navigates current tab (both emit).
  ui_test_utils::TabAddedWaiter bg_tab_added(browser());
  ASSERT_TRUE(content::ExecJs(
      contents,
      "window.testLink.dispatchEvent(new MouseEvent('auxclick', "
      "{button: 1, bubbles: true, composed: true, cancelable: true}));"));
  bg_tab_added.Wait();
  EXPECT_EQ(enter_count, 1);

  ui_test_utils::BrowserCreatedObserver shift_browser_created;
  ASSERT_TRUE(content::ExecJs(
      contents,
      "window.testLink.dispatchEvent(new MouseEvent('click', "
      "{button: 0, shiftKey: true, bubbles: true, composed: true, "
      "cancelable: true}));"));
  ASSERT_NE(shift_browser_created.Wait(), nullptr);
  EXPECT_EQ(enter_count, 2);

  content::TestNavigationObserver nav_observer(contents);
  content::ExecuteScriptAsync(contents, "window.testLink.click();");
  nav_observer.Wait();
  EXPECT_EQ(enter_count, 3);
}

}  // namespace history_clusters
