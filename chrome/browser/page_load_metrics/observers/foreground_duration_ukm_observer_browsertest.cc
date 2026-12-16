// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/page_load_metrics/observers/foreground_duration_ukm_observer.h"

#include <stdint.h>

#include <vector>

#include "base/test/scoped_feature_list.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/ukm/test_ukm_recorder.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/prerender_test_util.h"
#include "content/public/test/test_utils.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_source.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "url/gurl.h"

namespace {

using UkmEntry = ukm::builders::PageForegroundSession;

class ForegroundDurationUKMObserverBrowserTest : public InProcessBrowserTest {
 public:
  ForegroundDurationUKMObserverBrowserTest()
      : prerender_helper_(base::BindRepeating(
            &ForegroundDurationUKMObserverBrowserTest::web_contents,
            base::Unretained(this))) {}

  ForegroundDurationUKMObserverBrowserTest(
      const ForegroundDurationUKMObserverBrowserTest&) = delete;
  ForegroundDurationUKMObserverBrowserTest& operator=(
      const ForegroundDurationUKMObserverBrowserTest&) = delete;

  ~ForegroundDurationUKMObserverBrowserTest() override = default;

  content::test::PrerenderTestHelper& prerender_helper() {
    return prerender_helper_;
  }

  void SetUp() override {
    prerender_helper_.RegisterServerRequestMonitor(embedded_test_server());
    InProcessBrowserTest::SetUp();
  }

  void PreRunTestOnMainThread() override {
    InProcessBrowserTest::PreRunTestOnMainThread();
    test_ukm_recorder_ = std::make_unique<ukm::TestAutoSetUkmRecorder>();
  }

  content::WebContents* web_contents() {
    return browser()->GetTabStripModel()->GetActiveWebContents();
  }

 protected:
  void StartHttpsServer(net::EmbeddedTestServer::ServerCertificate cert) {
    https_test_server_ = std::make_unique<net::EmbeddedTestServer>(
        net::EmbeddedTestServer::TYPE_HTTPS);
    https_test_server_->SetSSLConfig(cert);
    https_test_server_->ServeFilesFromSourceDirectory(GetChromeTestDataDir());
    ASSERT_TRUE(https_test_server_->Start());
  }

  std::vector<int64_t> GetForegroundDurationsForUrl(const GURL& url) {
    std::vector<int64_t> durations;
    for (const ukm::mojom::UkmEntry* entry :
         test_ukm_recorder_->GetEntriesByName(UkmEntry::kEntryName)) {
      auto* source = test_ukm_recorder_->GetSourceForSourceId(entry->source_id);
      if (source && source->url() == url) {
        if (const int64_t* metric = test_ukm_recorder_->GetEntryMetric(
                entry, UkmEntry::kForegroundDurationName)) {
          durations.push_back(*metric);
        }
      }
    }
    return durations;
  }

  std::vector<ukm::SourceId> GetSourceIdsForUrl(const GURL& url) {
    std::vector<ukm::SourceId> source_ids;
    for (const ukm::mojom::UkmEntry* entry :
         test_ukm_recorder_->GetEntriesByName(UkmEntry::kEntryName)) {
      auto* source = test_ukm_recorder_->GetSourceForSourceId(entry->source_id);
      if (source && source->url() == url &&
          test_ukm_recorder_->EntryHasMetric(
              entry, UkmEntry::kForegroundDurationName)) {
        source_ids.push_back(entry->source_id);
      }
    }
    return source_ids;
  }

  void ExpectMetricCountForUrl(const GURL& url,
                               const char* metric_name,
                               const int expected_count) {
    int count = 0;
    for (const ukm::mojom::UkmEntry* entry :
         test_ukm_recorder_->GetEntriesByName(UkmEntry::kEntryName)) {
      auto* source = test_ukm_recorder_->GetSourceForSourceId(entry->source_id);
      if (source && source->url() == url &&
          test_ukm_recorder_->EntryHasMetric(entry, metric_name)) {
        count++;
      }
    }
    EXPECT_EQ(count, expected_count);
  }

  void CloseAllTabs() {
    TabStripModel* tab_strip_model = browser()->GetTabStripModel();
    content::WebContentsDestroyedWatcher destroyed_watcher(
        tab_strip_model->GetActiveWebContents());
    tab_strip_model->CloseAllTabs();
    destroyed_watcher.Wait();
  }

  net::EmbeddedTestServer* https_test_server() {
    return https_test_server_.get();
  }

 private:
  content::test::PrerenderTestHelper prerender_helper_;
  std::unique_ptr<ukm::TestAutoSetUkmRecorder> test_ukm_recorder_;
  std::unique_ptr<net::EmbeddedTestServer> https_test_server_;
};

IN_PROC_BROWSER_TEST_F(ForegroundDurationUKMObserverBrowserTest, RecordSimple) {
  StartHttpsServer(net::EmbeddedTestServer::CERT_OK);
  GURL url = https_test_server()->GetURL("/simple.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  CloseAllTabs();
  ExpectMetricCountForUrl(url, "ForegroundDuration", 1);
}

IN_PROC_BROWSER_TEST_F(ForegroundDurationUKMObserverBrowserTest,
                       PrerenderActivationInForeground) {
  StartHttpsServer(net::EmbeddedTestServer::CERT_OK);
  GURL empty = https_test_server()->GetURL("/empty.html");
  GURL simple = https_test_server()->GetURL("/simple.html");
  prerender_helper().NavigatePrimaryPage(empty);
  content::PrerenderHostId host_id = prerender_helper().AddPrerender(simple);
  prerender_helper().WaitForPrerenderLoadCompletion(host_id);

  ExpectMetricCountForUrl(simple, "ForegroundDuration", 0);
  prerender_helper().NavigatePrimaryPage(simple);
  CloseAllTabs();

  // The page was activated in foreground. The metrics should be recorded.
  ExpectMetricCountForUrl(simple, "ForegroundDuration", 1);
}

IN_PROC_BROWSER_TEST_F(ForegroundDurationUKMObserverBrowserTest,
                       PrerenderActivationInBackground) {
  StartHttpsServer(net::EmbeddedTestServer::CERT_OK);
  GURL empty = https_test_server()->GetURL("/empty.html");
  GURL simple = https_test_server()->GetURL("/simple.html");
  prerender_helper().NavigatePrimaryPage(empty);
  content::PrerenderHostId host_id = prerender_helper().AddPrerender(simple);
  prerender_helper().WaitForPrerenderLoadCompletion(host_id);

  // Make the initiator page occluded. This will be treated as a background
  // page. Note that we cannot make the initiator page hidden here as a hidden
  // page cannot activate a prerendered page.
  web_contents()->WasOccluded();

  ExpectMetricCountForUrl(simple, "ForegroundDuration", 0);
  prerender_helper().NavigatePrimaryPage(simple);
  CloseAllTabs();

  // The page was activated in background. The metrics should not be recorded.
  ExpectMetricCountForUrl(simple, "ForegroundDuration", 0);
}

IN_PROC_BROWSER_TEST_F(ForegroundDurationUKMObserverBrowserTest, TabSwitching) {
  StartHttpsServer(net::EmbeddedTestServer::CERT_OK);
  GURL url1 = https_test_server()->GetURL("/simple.html");
  GURL url2 = https_test_server()->GetURL("/form.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url1));
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), url2, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  EXPECT_EQ(2, tab_strip_model->count());
  EXPECT_EQ(url1, tab_strip_model->GetWebContentsAt(0)->GetLastCommittedURL());
  EXPECT_EQ(url2, tab_strip_model->GetWebContentsAt(1)->GetLastCommittedURL());

  tab_strip_model->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  tab_strip_model->ActivateTabAt(
      1, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  tab_strip_model->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  tab_strip_model->ActivateTabAt(
      1, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  tab_strip_model->CloseAllTabs();
  ExpectMetricCountForUrl(url1, "ForegroundDuration", 3);
  ExpectMetricCountForUrl(url2, "ForegroundDuration", 3);
}

// Regression test for crbug.com/40223827. A stop used to set the page end time
// while the page stayed open, so a session that started after the stop
// recorded a negative duration when the tab closed.
IN_PROC_BROWSER_TEST_F(ForegroundDurationUKMObserverBrowserTest,
                       NonNegativeAfterStopAndTabSwitch) {
  StartHttpsServer(net::EmbeddedTestServer::CERT_OK);
  GURL url1 = https_test_server()->GetURL("/simple.html");
  GURL url2 = https_test_server()->GetURL("/form.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url1));

  // Stop the load. The page stays open.
  web_contents()->Stop();

  // Open a second foreground tab, which hides tab 0, then switch back so that
  // a new session starts after the stop.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), url2, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_EQ(2, tab_strip_model->count());
  tab_strip_model->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  CloseAllTabs();

  EXPECT_THAT(GetForegroundDurationsForUrl(url1),
              testing::ElementsAre(testing::Ge(0), testing::Ge(0)));
}

class ForegroundDurationUKMObserverBackForwardCacheBrowserTest
    : public ForegroundDurationUKMObserverBrowserTest {
 public:
  ForegroundDurationUKMObserverBackForwardCacheBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        content::GetDefaultEnabledBackForwardCacheFeaturesForTesting(),
        content::GetDefaultDisabledBackForwardCacheFeaturesForTesting());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// A page that is restored from the back/forward cache records the time that it
// spends in the foreground after the restore, using the source of the
// navigation that restored it.
IN_PROC_BROWSER_TEST_F(ForegroundDurationUKMObserverBackForwardCacheBrowserTest,
                       RecordAfterRestore) {
  StartHttpsServer(net::EmbeddedTestServer::CERT_OK);
  GURL url1 = https_test_server()->GetURL("/simple.html");
  GURL url2 = https_test_server()->GetURL("/form.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url1));
  content::RenderFrameHostWrapper rfh1(web_contents()->GetPrimaryMainFrame());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url2));
  ASSERT_TRUE(rfh1->IsInLifecycleState(
      content::RenderFrameHost::LifecycleState::kInBackForwardCache));
  ExpectMetricCountForUrl(url1, "ForegroundDuration", 1);

  web_contents()->GetController().GoBack();
  ASSERT_TRUE(content::WaitForLoadStop(web_contents()));
  ASSERT_EQ(rfh1.get(), web_contents()->GetPrimaryMainFrame());

  CloseAllTabs();

  // One session before the page entered the cache, and one after the restore,
  // recorded under distinct UKM sources.
  ExpectMetricCountForUrl(url1, "ForegroundDuration", 2);
  ExpectMetricCountForUrl(url2, "ForegroundDuration", 1);
  std::vector<ukm::SourceId> url1_source_ids = GetSourceIdsForUrl(url1);
  ASSERT_EQ(2u, url1_source_ids.size());
  EXPECT_NE(url1_source_ids[0], url1_source_ids[1]);
}

// A page that is restored while its tab is hidden does not record a session
// while hidden.
IN_PROC_BROWSER_TEST_F(ForegroundDurationUKMObserverBackForwardCacheBrowserTest,
                       RestoredWhileHidden) {
  StartHttpsServer(net::EmbeddedTestServer::CERT_OK);
  GURL url1 = https_test_server()->GetURL("/simple.html");
  GURL url2 = https_test_server()->GetURL("/form.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url1));
  content::RenderFrameHostWrapper rfh1(web_contents()->GetPrimaryMainFrame());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url2));
  ASSERT_TRUE(rfh1->IsInLifecycleState(
      content::RenderFrameHost::LifecycleState::kInBackForwardCache));
  ExpectMetricCountForUrl(url1, "ForegroundDuration", 1);

  web_contents()->WasHidden();
  ExpectMetricCountForUrl(url2, "ForegroundDuration", 1);

  web_contents()->GetController().GoBack();
  ASSERT_TRUE(content::WaitForLoadStop(web_contents()));
  ASSERT_EQ(rfh1.get(), web_contents()->GetPrimaryMainFrame());

  CloseAllTabs();

  // The page was restored while hidden and closed before being shown again, so
  // no new session should be recorded.
  ExpectMetricCountForUrl(url1, "ForegroundDuration", 1);
  ExpectMetricCountForUrl(url2, "ForegroundDuration", 1);
}

}  // namespace
