// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <vector>

#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/run_loop.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/chrome_content_browser_client.h"
#include "chrome/browser/metrics/metrics_memory_details.h"
#include "chrome/browser/preloading/scoped_prewarm_feature_list.h"
#include "chrome/browser/subresource_filter/subresource_filter_browser_test_harness.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/page_load_metrics/browser/page_load_metrics_test_waiter.h"
#include "components/subresource_filter/content/browser/child_frame_navigation_filtering_throttle.h"
#include "components/subresource_filter/core/browser/subresource_filter_features.h"
#include "components/subresource_filter/core/common/common_features.h"
#include "components/subresource_filter/core/common/test_ruleset_utils.h"
#include "components/variations/active_field_trials.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/process_selection_deferring_condition.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/site_isolation_policy.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "services/network/public/cpp/features.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

using base::Bucket;

namespace {

class TestMemoryDetails : public MetricsMemoryDetails {
 public:
  TestMemoryDetails() : MetricsMemoryDetails(base::DoNothing()) {}

  TestMemoryDetails(const TestMemoryDetails&) = delete;
  TestMemoryDetails& operator=(const TestMemoryDetails&) = delete;

  void StartFetchAndWait() {
    uma_ = std::make_unique<base::HistogramTester>();
    StartFetch();
    run_loop_.Run();
  }

  // Returns a HistogramTester which observed the most recent call to
  // StartFetchAndWait().
  base::HistogramTester* uma() { return uma_.get(); }

  int GetTotalRelevantProcessCount() {
    std::vector<Bucket> buckets = uma_->GetAllSamples(
        "Memory.RenderProcessHost.Count2.InitializedAndNotDead");
    DCHECK(buckets.size() == 1U);
    size_t excluded_processes = 0;
    // Exclude `chrome://` origin renderer processes.
    // This test only navigates to standard web pages and does not deal with any
    // `chrome://` urls. Any RENDERER_CHROME process is infra that should not
    // count towards the test metrics.
    ProcessData* const chrome_browser = ChromeBrowser();
    for (ProcessMemoryInformation& process : chrome_browser->processes) {
      if (process.renderer_type == ProcessMemoryInformation::RENDERER_CHROME) {
        excluded_processes++;
      }
    }

    return buckets[0].min - excluded_processes;
  }

  int GetOacProcessCount() {
    std::vector<Bucket> buckets = uma_->GetAllSamples(
        "Memory.RenderProcessHost.Count2.OriginAgentClusterOverhead");
    // The bucket size will be zero when testing with OriginAgentCluster
    // disabled.
    CHECK(buckets.size() == 1U || buckets.size() == 0U);
    return buckets.size() == 1U ? buckets[0].min : 0;
  }

  int GetOacProcessCountPercent() {
    std::vector<Bucket> buckets = uma_->GetAllSamples(
        "Memory.RenderProcessHost.Percent.OriginAgentClusterOverhead");
    // The bucket size will be zero when testing with OriginAgentCluster
    // disabled.
    CHECK(buckets.size() == 1U || buckets.size() == 0U);
    int total = GetTotalRelevantProcessCount();
    if (total == 0) {
      return 0;
    }
    return (GetOacProcessCount() * 100) / total;
  }

 private:
  ~TestMemoryDetails() override = default;

  void OnDetailsAvailable() override {
    MetricsMemoryDetails::OnDetailsAvailable();
    // Exit the loop initiated by StartFetchAndWait().
    run_loop_.QuitWhenIdle();
  }

  std::unique_ptr<base::HistogramTester> uma_;
  base::RunLoop run_loop_;
};

// Matches a container of histogram samples, for the common case where the
// histogram received just one sample.
#define HasOneSample(x) ElementsAre(Sample(x, 1))

}  // namespace

// General browsertests for the Origin-Agent-Cluster header can be found in
// content/browser/isolated_origin_browsertest.cc. However testing metrics
// related behavior is best done from chrome/; thus, this file exists.

class OriginAgentClusterBrowserTest : public InProcessBrowserTest {
 public:
  OriginAgentClusterBrowserTest()
      : OriginAgentClusterBrowserTest(
            true /* enable_origin_agent_cluster_*/,
            false /* enable_origin_keyed_processes */) {}

  OriginAgentClusterBrowserTest(const OriginAgentClusterBrowserTest&) = delete;
  OriginAgentClusterBrowserTest& operator=(
      const OriginAgentClusterBrowserTest&) = delete;

  ~OriginAgentClusterBrowserTest() override = default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    ASSERT_TRUE(embedded_test_server()->InitializeAndListen());

    // Start the HTTPS server here so we can properly get the URL for the
    // command-line isolated origin.
    https_server()->AddDefaultHandlers(GetChromeTestDataDir());
    https_server()->RegisterRequestHandler(
        base::BindRepeating(&OriginAgentClusterBrowserTest::HandleResponse,
                            base::Unretained(this)));
    ASSERT_TRUE(https_server()->Start());

    std::string origin_list =
        https_server()->GetURL("isolated.foo.com", "/").spec();
    command_line->AppendSwitchASCII(switches::kIsolateOrigins, origin_list);
  }

  void SetUpOnMainThread() override {
    host_resolver()->AddIPLiteralRuleWithDnsAliases(
        "alias.bar.com", "127.0.0.1", {"ad.bar.com"});
    host_resolver()->AddRule("*", "127.0.0.1");
    embedded_test_server()->StartAcceptingConnections();
  }

  void TearDownOnMainThread() override {
    ASSERT_TRUE(https_server()->ShutdownAndWaitUntilComplete());
  }

  net::EmbeddedTestServer* https_server() {
    return &embedded_https_test_server();
  }

 protected:
  explicit OriginAgentClusterBrowserTest(bool enable_oac,
                                         bool enable_origin_keyed_processes)
      : enable_origin_agent_cluster_(enable_oac) {
    // Origin-keyed processes can only be enabled if OAC is also enabled. This
    // is checked here to avoid impossible test configurations.
    CHECK(!enable_origin_keyed_processes || enable_oac);
    // To keep the tests easier to reason about, turn off both the spare
    // renderer process and process reuse for subframes in different
    // BrowsingInstances.
    std::vector<base::test::FeatureRef> enabled_features = {
        features::kDisableProcessReuse};
    std::vector<base::test::FeatureRef> disabled_features = {
        features::kSpareRendererForSitePerProcess};

    // Origin isolation ads exclusion is enabled whenever logical OAC is enabled
    // (regardless of whether origin-keyed processes are enabled). We do this to
    // test that enabling the ads exclusion feature works correctly and does not
    // cause crashes when origin-keyed processes are disabled by default.
    if (enable_oac) {
      enabled_features.push_back(features::kOriginIsolationHeader);
      enabled_features.push_back(features::kExcludeAdsFromOriginIsolation);
      enabled_features.push_back(
          subresource_filter::kSafeBrowsingSubresourceFilter);
      enabled_features.push_back(subresource_filter::kAdTagging);
      enabled_features.push_back(
          features::kSendCnameAliasesToSubresourceFilterFromBrowser);
    } else {
      disabled_features.push_back(features::kOriginIsolationHeader);
      disabled_features.push_back(features::kExcludeAdsFromOriginIsolation);
    }

    if (enable_origin_keyed_processes) {
      enabled_features.push_back(features::kOriginKeyedProcessesByDefault);
    } else {
      disabled_features.push_back(features::kOriginKeyedProcessesByDefault);
    }

    feature_list_.InitWithFeatures(enabled_features, disabled_features);
  }

 protected:
  std::unique_ptr<net::test_server::HttpResponse> HandleResponse(
      const net::test_server::HttpRequest& request) {
    if (request.relative_url == "/origin_key_me") {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html");
      response->AddCustomHeader("Origin-Agent-Cluster", "?1");
      response->set_content("I like origin keys!");
      return std::move(response);
    } else if (request.relative_url == "/origin_key_me_iframe") {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html");
      response->AddCustomHeader("Origin-Agent-Cluster", "?1");
      response->set_content("<body><iframe id='test'></iframe></body>");
      return std::move(response);
    } else if (request.relative_url == "/site_key_me") {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html");
      response->AddCustomHeader("Origin-Agent-Cluster", "?0");
      response->set_content("I like site keys!");
      return std::move(response);
    } else if (request.relative_url == "/site_key_me_iframe") {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html");
      response->AddCustomHeader("Origin-Agent-Cluster", "?0");
      response->set_content("<body><iframe id='test'></iframe></body>");
      return std::move(response);
    } else if (request.relative_url == "/xfo_deny") {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html");
      response->AddCustomHeader("X-Frame-Options", "DENY");
      response->set_content("<body>No frames allowed.</body>");
      return std::move(response);
    }

    return nullptr;
  }

  // TODO(https://crbug.com/423465927): Explore a better approach to make the
  // existing tests run with the prewarm feature enabled.
  test::ScopedPrewarmFeatureList scoped_prewarm_feature_list_{
      test::ScopedPrewarmFeatureList::PrewarmState::kDisabled};
  base::test::ScopedFeatureList feature_list_;
  bool enable_origin_agent_cluster_;
};

class OriginAgentClusterDisabledBrowserTest
    : public OriginAgentClusterBrowserTest {
 public:
  OriginAgentClusterDisabledBrowserTest()
      : OriginAgentClusterBrowserTest(
            false /* enable_origin_agent_cluster_*/,
            false /* enable_origin_keyed_processes */) {}
  OriginAgentClusterDisabledBrowserTest(
      const OriginAgentClusterDisabledBrowserTest&) = delete;
  OriginAgentClusterDisabledBrowserTest& operator=(
      const OriginAgentClusterDisabledBrowserTest&) = delete;

  ~OriginAgentClusterDisabledBrowserTest() override = default;
};  // class OriginAgentClusterDisabledBrowserTest

class OriginAgentClusterAdBrowserTest : public OriginAgentClusterBrowserTest {
 public:
  OriginAgentClusterAdBrowserTest(bool enable_oac,
                                  bool enable_origin_keyed_processes)
      : OriginAgentClusterBrowserTest(enable_oac,
                                      enable_origin_keyed_processes) {}

  void SetUpOnMainThread() override {
    // For subdocument resources, allowlist rules are always checked.
    auto rule = subresource_filter::testing::CreateSubstringRule("ad.bar.com");
    rule.set_anchor_left(url_pattern_index::proto::ANCHOR_TYPE_SUBDOMAIN);
    SetRulesetWithRules({rule});

    OriginAgentClusterBrowserTest::SetUpOnMainThread();
  }

  void SetRulesetWithRules(const std::vector<proto::UrlRule>& rules) {
    TestRulesetPair test_ruleset_pair;
    ruleset_creator_.CreateRulesetWithRules(rules, &test_ruleset_pair);

    TestRulesetPublisher test_ruleset_publisher(
        g_browser_process->subresource_filter_ruleset_service());
    ASSERT_NO_FATAL_FAILURE(
        test_ruleset_publisher.SetRuleset(test_ruleset_pair.unindexed));
  }

 private:
  TestRulesetCreator ruleset_creator_;
};

class OriginKeyedProcessByDefaultBrowserTest
    : public OriginAgentClusterAdBrowserTest {
 public:
  OriginKeyedProcessByDefaultBrowserTest()
      : OriginAgentClusterAdBrowserTest(
            true /* enable_origin_agent_cluster_*/,
            true /* enable_origin_keyed_processes */) {}
};  // class OriginKeyedProcessByDefaultBrowserTest

IN_PROC_BROWSER_TEST_F(OriginAgentClusterBrowserTest, Navigations) {
  GURL start_url(https_server()->GetURL("foo.com", "/iframe.html"));
  GURL origin_keyed_url(
      https_server()->GetURL("origin-keyed.foo.com", "/origin_key_me"));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  auto web_feature_waiter =
      std::make_unique<page_load_metrics::PageLoadMetricsTestWaiter>(
          web_contents);
  web_feature_waiter->AddWebFeatureExpectation(
      blink::mojom::WebFeature::kOriginAgentClusterHeader);

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), start_url));

  EXPECT_FALSE(web_feature_waiter->DidObserveWebFeature(
      blink::mojom::WebFeature::kOriginAgentClusterHeader));

  EXPECT_TRUE(NavigateIframeToURL(web_contents, "test", origin_keyed_url));

  web_feature_waiter->Wait();
}

IN_PROC_BROWSER_TEST_F(OriginAgentClusterBrowserTest,
                       ProcessCountMetricsSimple) {
  GURL start_url(https_server()->GetURL("foo.com", "/iframe.html"));
  GURL origin_keyed_url(
      https_server()->GetURL("origin-keyed.foo.com", "/origin_key_me"));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), start_url));
  EXPECT_TRUE(NavigateIframeToURL(web_contents, "test", origin_keyed_url));

  // Get the metrics.
  scoped_refptr<TestMemoryDetails> details = new TestMemoryDetails();
  details->StartFetchAndWait();

  EXPECT_EQ(2, details->GetTotalRelevantProcessCount());
  EXPECT_EQ(1, details->GetOacProcessCount());
  EXPECT_EQ(50, details->GetOacProcessCountPercent());
}

// Same as OriginAgentClusterBrowserTest.ProcessCountMetricsSimple, but with
// OriginAgentCluster disabled, so no metrics should be recorded.
IN_PROC_BROWSER_TEST_F(OriginAgentClusterDisabledBrowserTest,
                       ProcessCountMetricsSimple) {
  GURL start_url(https_server()->GetURL("foo.com", "/iframe.html"));
  GURL origin_keyed_url(
      https_server()->GetURL("origin-keyed.foo.com", "/origin_key_me"));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), start_url));
  EXPECT_TRUE(NavigateIframeToURL(web_contents, "test", origin_keyed_url));

  // Get the metrics.
  scoped_refptr<TestMemoryDetails> details = new TestMemoryDetails();
  details->StartFetchAndWait();

  EXPECT_EQ(1, details->GetTotalRelevantProcessCount());
  EXPECT_EQ(0, details->GetOacProcessCount());
  EXPECT_EQ(0, details->GetOacProcessCountPercent());
}

// In the case where we load an OAC origin with no base-origin, we expect zero
// overhead since the isolated origin only creates a single process, and no
// process is created for the base-origin.
IN_PROC_BROWSER_TEST_F(OriginAgentClusterBrowserTest,
                       ProcessCountMetricsNoBaseOrigin) {
  GURL origin_keyed_url(
      https_server()->GetURL("origin-keyed.foo.com", "/origin_key_me"));

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), origin_keyed_url));

  // Get the metrics.
  scoped_refptr<TestMemoryDetails> details = new TestMemoryDetails();
  details->StartFetchAndWait();

  EXPECT_EQ(1, details->GetTotalRelevantProcessCount());
  EXPECT_EQ(0, details->GetOacProcessCount());
  EXPECT_EQ(0, details->GetOacProcessCountPercent());
}

// We expect the OAC overhead to be zero when no OAC origins are present.
IN_PROC_BROWSER_TEST_F(OriginAgentClusterBrowserTest,
                       ProcessCountMetricsNoOACs) {
  GURL start_url(https_server()->GetURL("foo.com", "/iframe.html"));
  GURL sub_origin_url(https_server()->GetURL("sub.foo.com", "/title1.html"));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  bool origin_keyed_processes_by_default =
      content::SiteIsolationPolicy::AreOriginKeyedProcessesEnabledByDefault(
          web_contents->GetBrowserContext());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), start_url));
  EXPECT_TRUE(NavigateIframeToURL(web_contents, "test", sub_origin_url));

  // Get the metrics.
  scoped_refptr<TestMemoryDetails> details = new TestMemoryDetails();
  details->StartFetchAndWait();

  if (origin_keyed_processes_by_default) {
    // Even though sub.foo.com doesn't have an OAC opt-in header, it will still
    // be isolated in this case due to the Origin Isolation mode, and thus it
    // should still count as overhead.
    EXPECT_EQ(2, details->GetTotalRelevantProcessCount());
    EXPECT_EQ(1, details->GetOacProcessCount());
    EXPECT_EQ(50, details->GetOacProcessCountPercent());
  } else {
    EXPECT_EQ(1, details->GetTotalRelevantProcessCount());
    EXPECT_EQ(0, details->GetOacProcessCount());
    EXPECT_EQ(0, details->GetOacProcessCountPercent());
  }
}

// Two distinct OAC sub-origins with a base-origin should have an overhead of
// two processes.
IN_PROC_BROWSER_TEST_F(OriginAgentClusterBrowserTest,
                       ProcessCountMetricsTwoSubOrigins) {
  GURL start_url(https_server()->GetURL("foo.com", "/two_iframes_blank.html"));
  GURL origin_keyed_url1(
      https_server()->GetURL("sub1.foo.com", "/origin_key_me"));
  GURL origin_keyed_url2(
      https_server()->GetURL("sub2.foo.com", "/origin_key_me"));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), start_url));
  EXPECT_TRUE(NavigateIframeToURL(web_contents, "iframe1", origin_keyed_url1));
  EXPECT_TRUE(NavigateIframeToURL(web_contents, "iframe2", origin_keyed_url2));

  // Get the metrics.
  scoped_refptr<TestMemoryDetails> details = new TestMemoryDetails();
  details->StartFetchAndWait();

  EXPECT_EQ(3, details->GetTotalRelevantProcessCount());
  EXPECT_EQ(2, details->GetOacProcessCount());
  EXPECT_EQ(66, details->GetOacProcessCountPercent());
}

// This test loads the same base-origin with an isolated sub-origin in each of
// two tabs. Each tab represents a separate BrowsingInstance, so we expect the
// OAC overhead of 1 to be counted twice.
IN_PROC_BROWSER_TEST_F(OriginAgentClusterBrowserTest,
                       ProcessCountMetricsTwoTabs) {
  GURL start_url(https_server()->GetURL("foo.com", "/iframe.html"));
  GURL origin_keyed_url(
      https_server()->GetURL("sub.foo.com", "/origin_key_me"));

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), start_url));
  content::WebContents* tab1 =
      browser()->tab_strip_model()->GetWebContentsAt(0);
  EXPECT_TRUE(NavigateIframeToURL(tab1, "test", origin_keyed_url));
  // Open two a.com tabs (with cross site http iframes). IsolateExtensions mode
  // should have no effect so far, since there are no frames straddling the
  // extension/web boundary.
  ASSERT_TRUE(AddTabAtIndex(1, start_url, ui::PAGE_TRANSITION_TYPED));
  content::WebContents* tab2 =
      browser()->tab_strip_model()->GetWebContentsAt(1);
  EXPECT_TRUE(NavigateIframeToURL(tab2, "test", origin_keyed_url));

  EXPECT_NE(tab1, tab2);

  // Get the metrics.
  scoped_refptr<TestMemoryDetails> details = new TestMemoryDetails();
  details->StartFetchAndWait();

  EXPECT_EQ(4, details->GetTotalRelevantProcessCount());
  EXPECT_EQ(2, details->GetOacProcessCount());
  EXPECT_EQ(50, details->GetOacProcessCountPercent());
}

// Make sure command-line isolated origins don't trigger the OAC metrics.
IN_PROC_BROWSER_TEST_F(OriginAgentClusterBrowserTest,
                       ProcessCountMetricsNoCmdLineIsolation) {
  GURL main_frame_url(https_server()->GetURL("foo.com", "/iframe.html"));
  GURL cmd_line_isolated_url(
      https_server()->GetURL("isolated.foo.com", "/title1.html"));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_frame_url));
  EXPECT_TRUE(NavigateIframeToURL(web_contents, "test", cmd_line_isolated_url));

  // Make sure we got two SiteInstances.
  auto* main_frame = web_contents->GetPrimaryMainFrame();
  auto* child_frame = ChildFrameAt(main_frame, 0);
  EXPECT_NE(main_frame->GetSiteInstance(), child_frame->GetSiteInstance());

  // Get the metrics.
  scoped_refptr<TestMemoryDetails> details = new TestMemoryDetails();
  details->StartFetchAndWait();

  EXPECT_EQ(0, details->GetOacProcessCount());
  EXPECT_EQ(0, details->GetOacProcessCountPercent());
}

// Make sure command-line isolated origins don't trigger the OAC metrics.
// Same as ProcessCountMetricsNoCmdLineIsolation but isolated child has OAC.
// We don't consider this as overhead because the extra process would still
// exist for this user even without OAC.
IN_PROC_BROWSER_TEST_F(OriginAgentClusterBrowserTest,
                       ProcessCountMetricsNoCmdLineIsolationWithOAC1) {
  GURL main_frame_url(https_server()->GetURL("foo.com", "/iframe.html"));
  GURL cmd_line_isolated_url(
      https_server()->GetURL("isolated.foo.com", "/origin_key_me"));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_frame_url));
  EXPECT_TRUE(NavigateIframeToURL(web_contents, "test", cmd_line_isolated_url));

  // Make sure we got two SiteInstances.
  auto* main_frame = web_contents->GetPrimaryMainFrame();
  auto* child_frame = ChildFrameAt(main_frame, 0);
  EXPECT_NE(main_frame->GetSiteInstance(), child_frame->GetSiteInstance());

  // Get the metrics.
  scoped_refptr<TestMemoryDetails> details = new TestMemoryDetails();
  details->StartFetchAndWait();

  EXPECT_EQ(0, details->GetOacProcessCount());
  EXPECT_EQ(0, details->GetOacProcessCountPercent());
}

// Make sure command-line isolated origins don't trigger the OAC metrics.
// Same as ProcessCountMetricsNoCmdLineIsolation but both mainframe and child
// have OAC.
IN_PROC_BROWSER_TEST_F(OriginAgentClusterBrowserTest,
                       ProcessCountMetricsNoCmdLineIsolationWithOAC2) {
  GURL main_frame_url(
      https_server()->GetURL("foo.com", "/origin_key_me_iframe"));
  GURL cmd_line_isolated_url(
      https_server()->GetURL("isolated.foo.com", "/origin_key_me"));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_frame_url));
  EXPECT_TRUE(NavigateIframeToURL(web_contents, "test", cmd_line_isolated_url));

  // Make sure we got two SiteInstances.
  auto* main_frame = web_contents->GetPrimaryMainFrame();
  auto* child_frame = ChildFrameAt(main_frame, 0);
  EXPECT_NE(main_frame->GetSiteInstance(), child_frame->GetSiteInstance());

  // Get the metrics.
  scoped_refptr<TestMemoryDetails> details = new TestMemoryDetails();
  details->StartFetchAndWait();

  EXPECT_EQ(0, details->GetOacProcessCount());
  EXPECT_EQ(0, details->GetOacProcessCountPercent());
}

// Make sure command-line isolated origins don't trigger the OAC metrics.
// Same as ProcessCountMetricsNoCmdLineIsolation but mainframe has OAC.
IN_PROC_BROWSER_TEST_F(OriginAgentClusterBrowserTest,
                       ProcessCountMetricsNoCmdLineIsolationWithOAC3) {
  GURL main_frame_url(
      https_server()->GetURL("foo.com", "/origin_key_me_iframe"));
  GURL cmd_line_isolated_url(
      https_server()->GetURL("isolated.foo.com", "/title1.html"));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_frame_url));
  EXPECT_TRUE(NavigateIframeToURL(web_contents, "test", cmd_line_isolated_url));

  // Make sure we got two SiteInstances.
  auto* main_frame = web_contents->GetPrimaryMainFrame();
  auto* child_frame = ChildFrameAt(main_frame, 0);
  EXPECT_NE(main_frame->GetSiteInstance(), child_frame->GetSiteInstance());

  // Get the metrics.
  scoped_refptr<TestMemoryDetails> details = new TestMemoryDetails();
  details->StartFetchAndWait();

  EXPECT_EQ(0, details->GetOacProcessCount());
  EXPECT_EQ(0, details->GetOacProcessCountPercent());
}

// Ad frames should not be origin-keyed by default.
IN_PROC_BROWSER_TEST_F(OriginKeyedProcessByDefaultBrowserTest,
                       AdFramesDoNotOriginKey) {
  GURL main_frame_url(https_server()->GetURL("foo.com", "/iframe_blank.html"));
  GURL ad_url(https_server()->GetURL("ad.bar.com", "/title1.html"));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_frame_url));

  content::TestNavigationManager nav_manager(web_contents, ad_url);

  EXPECT_TRUE(content::BeginNavigateIframeToURL(web_contents, "test", ad_url));

  ASSERT_TRUE(nav_manager.WaitForNavigationFinished());

  content::RenderFrameHost* child =
      ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  EXPECT_FALSE(content::HasOriginKeyedProcess(child));
  EXPECT_TRUE(
      content::HasOriginKeyedProcess(web_contents->GetPrimaryMainFrame()));
}

// An ad frame should not get origin isolation even if it is same-site to a
// non-ad frame that has been origin-keyed.
IN_PROC_BROWSER_TEST_F(OriginKeyedProcessByDefaultBrowserTest,
                       AdFrameSameSiteToOriginKeyedFrameIsSiteKeyed) {
  GURL main_frame_url(
      https_server()->GetURL("foo.com", "/two_iframes_blank.html"));
  GURL ad_url(https_server()->GetURL("ad.bar.com", "/title1.html"));
  GURL non_ad_url(https_server()->GetURL("other.bar.com", "/title1.html"));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_frame_url));

  // Create an iframe that will be same-site but cross-origin to the ad frame.
  // This will not be tagged as an ad and will get origin isolation.
  EXPECT_TRUE(
      content::NavigateIframeToURL(web_contents, "iframe1", non_ad_url));

  // Sanity check that the non-ad iframe got origin isolation.
  content::RenderFrameHost* non_ad_child =
      ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  EXPECT_TRUE(content::HasOriginKeyedProcess(non_ad_child));

  content::TestNavigationManager nav_manager(web_contents, ad_url);

  EXPECT_TRUE(
      content::BeginNavigateIframeToURL(web_contents, "iframe2", ad_url));

  ASSERT_TRUE(nav_manager.WaitForNavigationFinished());

  // The ad frame should not get origin isolation, even though it's same-site
  // to an existing origin-isolated non-ad frame, because it is tagged as an ad
  // and has no OAC header.
  content::RenderFrameHost* child =
      ChildFrameAt(web_contents->GetPrimaryMainFrame(), 1);
  EXPECT_FALSE(content::HasOriginKeyedProcess(child));
}

// An ad frame should get origin isolation anyway if it has an OAC header.
IN_PROC_BROWSER_TEST_F(OriginKeyedProcessByDefaultBrowserTest,
                       AdFrameWithExplicitOriginAgentClusterHeader) {
  GURL main_frame_url(https_server()->GetURL("foo.com", "/iframe_blank.html"));
  GURL ad_url(https_server()->GetURL("ad.bar.com", "/origin_key_me"));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_frame_url));

  content::TestNavigationManager nav_manager(web_contents, ad_url);

  EXPECT_TRUE(content::BeginNavigateIframeToURL(web_contents, "test", ad_url));

  ASSERT_TRUE(nav_manager.WaitForNavigationFinished());

  content::RenderFrameHost* child =
      ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  EXPECT_TRUE(content::HasOriginKeyedProcess(child));
}

// Verify that metrics for Ad Tag Readiness and Speculative RFH swaps due to
// ad origin isolation exclusion are correctly recorded.
IN_PROC_BROWSER_TEST_F(OriginKeyedProcessByDefaultBrowserTest,
                       MetricsAdTagReadinessAndExcludedAdsSpeculativeRFHSwap) {
  base::HistogramTester histogram_tester;

  GURL main_frame_url(https_server()->GetURL("foo.com", "/iframe_blank.html"));
  GURL ad_url(https_server()->GetURL("ad.bar.com", "/title1.html"));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_frame_url));

  content::TestNavigationManager nav_manager(web_contents, ad_url);

  EXPECT_TRUE(content::BeginNavigateIframeToURL(web_contents, "test", ad_url));

  ASSERT_TRUE(nav_manager.WaitForNavigationFinished());

  content::RenderFrameHost* child =
      ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  EXPECT_FALSE(content::HasOriginKeyedProcess(child));

  // The ad tag calculation finished by process selection time.
  histogram_tester.ExpectUniqueSample(
      "Navigation.OriginAgentCluster.AdTagReadyAtProcessSelection", true, 1);

  // The speculative RFH was wasted and discarded because the ad frame was
  // excluded from origin isolation (switched from origin-keyed to site-keyed).
  histogram_tester.ExpectBucketCount(
      "Navigation.All.WastedSpeculativeRFH.ExcludedAdsFromOriginIsolation",
      true, 1);
}

// Verify that non-ad navigations opting out via Origin-Agent-Cluster: ?0 do
// NOT record true for ExcludedAdsFromOriginIsolation.
IN_PROC_BROWSER_TEST_F(OriginKeyedProcessByDefaultBrowserTest,
                       NonAdOptOutDoesNotRecordExcludedAdsMetric) {
  base::HistogramTester histogram_tester;

  GURL main_frame_url(https_server()->GetURL("foo.com", "/iframe_blank.html"));
  GURL opt_out_url(https_server()->GetURL("bar.com", "/site_key_me"));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_frame_url));

  content::TestNavigationManager nav_manager(web_contents, opt_out_url);

  EXPECT_TRUE(
      content::BeginNavigateIframeToURL(web_contents, "test", opt_out_url));

  ASSERT_TRUE(nav_manager.WaitForNavigationFinished());

  content::RenderFrameHost* child =
      ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  EXPECT_FALSE(content::HasOriginKeyedProcess(child));

  // Since this is not an ad, ExcludedAdsFromOriginIsolation must never record
  // true.
  histogram_tester.ExpectBucketCount(
      "Navigation.All.WastedSpeculativeRFH.ExcludedAdsFromOriginIsolation",
      true, 0);
}

// Verify that if ad tagging calculation is not ready at process selection time,
// the frame falls back to default origin-keyed isolation and records the ad tag
// as not ready.
IN_PROC_BROWSER_TEST_F(OriginKeyedProcessByDefaultBrowserTest,
                       AdTagNotReadyAtProcessSelectionRemainsOriginKeyed) {
  base::HistogramTester histogram_tester;

  GURL main_frame_url(https_server()->GetURL("foo.com", "/iframe_blank.html"));

  // CNAME alias evaluation happens in WillProcessResponse, after process
  // selection has occurred. This causes the ad tag to be discovered late, so it
  // doesn't influence process selection.
  GURL alias_url(https_server()->GetURL("alias.bar.com", "/title1.html"));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_frame_url));

  content::TestNavigationManager nav_manager(web_contents, alias_url);

  EXPECT_TRUE(
      content::BeginNavigateIframeToURL(web_contents, "test", alias_url));

  ASSERT_TRUE(nav_manager.WaitForNavigationFinished());

  content::RenderFrameHost* child =
      ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  // Because ad tagging wasn't ready at process selection time, it fell back to
  // default origin isolation and stayed origin-keyed.
  EXPECT_TRUE(content::HasOriginKeyedProcess(child));

  // The ad tag calculation was not finished by process selection time.
  histogram_tester.ExpectUniqueSample(
      "Navigation.OriginAgentCluster.AdTagReadyAtProcessSelection", false, 1);

  // Since it was origin-keyed from the start and stayed origin-keyed, the
  // speculative RFH was not wasted due to ad exclusion.
  histogram_tester.ExpectBucketCount(
      "Navigation.All.WastedSpeculativeRFH.ExcludedAdsFromOriginIsolation",
      true, 0);
}

// Verify that cross-site redirects to an ad frame do NOT record true for
// ExcludedAdsFromOriginIsolation, as the speculative RFH was wasted due to the
// cross-site redirect rather than the ad origin isolation exclusion.
IN_PROC_BROWSER_TEST_F(OriginKeyedProcessByDefaultBrowserTest,
                       CrossSiteRedirectToAdDoesNotRecordExcludedAdsMetric) {
  base::HistogramTester histogram_tester;

  GURL main_frame_url(https_server()->GetURL("foo.com", "/iframe_blank.html"));
  GURL ad_url(https_server()->GetURL("ad.bar.com", "/title1.html"));
  GURL redirect_url(
      https_server()->GetURL("a.com", "/server-redirect?" + ad_url.spec()));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_frame_url));

  content::TestNavigationManager nav_manager(web_contents, redirect_url);

  EXPECT_TRUE(
      content::BeginNavigateIframeToURL(web_contents, "test", redirect_url));

  ASSERT_TRUE(nav_manager.WaitForNavigationFinished());

  content::RenderFrameHost* child =
      ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  EXPECT_FALSE(content::HasOriginKeyedProcess(child));

  // The speculative RFH was wasted due to the cross-site redirect from a.com
  // to ad.bar.com, not because of the ad origin isolation exclusion.
  histogram_tester.ExpectUniqueSample(
      "Navigation.All.WastedSpeculativeRFH.ExcludedAdsFromOriginIsolation",
      false, 1);
  histogram_tester.ExpectUniqueSample(
      "Navigation.All.WastedSpeculativeRFH.ReplacementRFHCreatedNewProcess",
      true, 1);
}

// A same-site, cross-origin child frame inside an ad frame should remain
// site-keyed. This is done to reduce the process count in a common case without
// adding too much attack surface.
IN_PROC_BROWSER_TEST_F(OriginKeyedProcessByDefaultBrowserTest,
                       NestedSameSiteSubframeInsideAdFrameIsSiteKeyed) {
  GURL main_frame_url(https_server()->GetURL("foo.com", "/iframe_blank.html"));
  GURL ad_url(https_server()->GetURL("ad.bar.com", "/iframe_blank.html"));
  GURL nested_url(https_server()->GetURL("other.bar.com", "/title1.html"));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_frame_url));

  // Navigate the outer iframe to an ad frame.
  content::TestNavigationManager ad_nav_manager(web_contents, ad_url);
  EXPECT_TRUE(content::BeginNavigateIframeToURL(web_contents, "test", ad_url));
  ASSERT_TRUE(ad_nav_manager.WaitForNavigationFinished());
  EXPECT_TRUE(content::WaitForLoadStop(web_contents));

  content::RenderFrameHost* child =
      ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  EXPECT_FALSE(content::HasOriginKeyedProcess(child));

  // Navigate the nested iframe inside the ad frame.
  base::HistogramTester histogram_tester;
  content::TestNavigationManager nav_manager(web_contents, nested_url);
  EXPECT_TRUE(content::ExecJs(
      child, content::JsReplace("document.getElementById('test').src = $1;",
                                nested_url)));
  ASSERT_TRUE(nav_manager.WaitForNavigationFinished());
  EXPECT_TRUE(nav_manager.was_committed());

  content::RenderFrameHost* grandchild = ChildFrameAt(child, 0);

  // The cross-origin same-site subframe should end up site-keyed as well.
  EXPECT_FALSE(content::HasOriginKeyedProcess(grandchild));
  EXPECT_EQ(child->GetSiteInstance(), grandchild->GetSiteInstance());

  // Before the response, the navigation is not excluded, so it picks an
  // origin-keyed speculative RenderFrameHost. At response time, it swaps to
  // the site-keyed SiteInstance of the ad frame, and the security checks pass.
  histogram_tester.ExpectUniqueSample(
      "Navigation.All.WastedSpeculativeRFH.ExcludedAdsFromOriginIsolation",
      true, 1);
}

// A nested child frame inside an ad frame that starts navigation to a
// cross-site URL but redirects to a same-site URL should end up site-keyed.
IN_PROC_BROWSER_TEST_F(
    OriginKeyedProcessByDefaultBrowserTest,
    NestedSubframeRedirectsToSameSiteSubframeInsideAdFrameIsSiteKeyed) {
  GURL main_frame_url(https_server()->GetURL("foo.com", "/iframe_blank.html"));
  GURL ad_url(https_server()->GetURL("ad.bar.com", "/iframe_blank.html"));
  GURL final_same_site_url(
      https_server()->GetURL("other.bar.com", "/title1.html"));
  GURL initial_cross_site_url(https_server()->GetURL(
      "c.com", "/server-redirect?" + final_same_site_url.spec()));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_frame_url));

  // Navigate the outer iframe to an ad frame.
  content::TestNavigationManager ad_nav_manager(web_contents, ad_url);
  EXPECT_TRUE(content::BeginNavigateIframeToURL(web_contents, "test", ad_url));
  ASSERT_TRUE(ad_nav_manager.WaitForNavigationFinished());
  EXPECT_TRUE(content::WaitForLoadStop(web_contents));

  content::RenderFrameHost* child =
      ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  EXPECT_FALSE(content::HasOriginKeyedProcess(child));

  // Navigate the nested iframe inside the ad frame to a cross-site URL that
  // redirects to a same-site URL.
  content::TestNavigationManager nav_manager(web_contents,
                                             initial_cross_site_url);
  EXPECT_TRUE(content::ExecJs(
      child, content::JsReplace("document.getElementById('test').src = $1;",
                                initial_cross_site_url)));
  ASSERT_TRUE(nav_manager.WaitForNavigationFinished());

  content::RenderFrameHost* grandchild = ChildFrameAt(child, 0);

  // The redirected same-site subframe should end up site-keyed.
  EXPECT_FALSE(content::HasOriginKeyedProcess(grandchild));
}

// A nested child frame inside an ad frame that starts navigation to a same-site
// URL but redirects to a cross-site URL should end up origin-keyed.
IN_PROC_BROWSER_TEST_F(
    OriginKeyedProcessByDefaultBrowserTest,
    NestedSubframeRedirectsToCrossSiteSubframeInsideAdFrameIsOriginKeyed) {
  GURL main_frame_url(https_server()->GetURL("foo.com", "/iframe_blank.html"));
  GURL ad_url(https_server()->GetURL("ad.bar.com", "/iframe_blank.html"));
  GURL final_cross_site_url(https_server()->GetURL("c.com", "/title1.html"));
  GURL initial_same_site_url(https_server()->GetURL(
      "other.bar.com", "/server-redirect?" + final_cross_site_url.spec()));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_frame_url));

  // Navigate the outer iframe to an ad frame.
  content::TestNavigationManager ad_nav_manager(web_contents, ad_url);
  EXPECT_TRUE(content::BeginNavigateIframeToURL(web_contents, "test", ad_url));
  ASSERT_TRUE(ad_nav_manager.WaitForNavigationFinished());
  EXPECT_TRUE(content::WaitForLoadStop(web_contents));

  content::RenderFrameHost* child =
      ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  EXPECT_FALSE(content::HasOriginKeyedProcess(child));

  // Navigate the nested iframe inside the ad frame to a same-site URL that
  // redirects to a cross-site URL.
  content::TestNavigationManager nav_manager(web_contents,
                                             initial_same_site_url);
  EXPECT_TRUE(content::ExecJs(
      child, content::JsReplace("document.getElementById('test').src = $1;",
                                initial_same_site_url)));
  ASSERT_TRUE(nav_manager.WaitForNavigationFinished());

  content::RenderFrameHost* grandchild = ChildFrameAt(child, 0);

  // The redirected cross-site subframe should be origin-keyed.
  EXPECT_TRUE(content::HasOriginKeyedProcess(grandchild));
}

// A frame whose navigation starts at an ad URL and redirects to a non-ad URL
// must be origin-keyed. The host filter ad bit is calculated again for each
// redirect, so an attacker cannot use a redirect through an ad URL to force a
// victim document into a site-keyed process.
IN_PROC_BROWSER_TEST_F(OriginKeyedProcessByDefaultBrowserTest,
                       AdUrlRedirectsToNonAdUrlIsOriginKeyed) {
  GURL main_frame_url(https_server()->GetURL("foo.com", "/iframe_blank.html"));
  GURL victim_url(https_server()->GetURL("other.bar.com", "/title1.html"));
  GURL ad_redirect_url(https_server()->GetURL(
      "ad.bar.com", "/server-redirect?" + victim_url.spec()));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_frame_url));

  content::TestNavigationManager nav_manager(web_contents, ad_redirect_url);
  EXPECT_TRUE(
      content::BeginNavigateIframeToURL(web_contents, "test", ad_redirect_url));
  ASSERT_TRUE(nav_manager.WaitForNavigationFinished());

  content::RenderFrameHost* child =
      ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(child);
  EXPECT_EQ(victim_url, child->GetLastCommittedURL());

  // The final URL does not match the ad host filter, so the frame must get the
  // default origin-keyed process.
  EXPECT_TRUE(content::HasOriginKeyedProcess(child));
}

// This test is a regression test for a browser CHECK in
// NavigationRequest::GetOriginForURLLoaderFactoryAfterResponse(). A non-ad
// navigation to other.bar.com selects an origin-keyed process. Before this
// navigation commits, a navigation in a site-keyed ad frame goes to the same
// origin. The origin has an origin-keyed use in the BrowsingInstance, thus the
// ad navigation must not record a site-keyed state for the origin. The browser
// must not crash, and the two frames must use one origin-keyed SiteInstance.
// Each frame must have script access to the other frame.
IN_PROC_BROWSER_TEST_F(OriginKeyedProcessByDefaultBrowserTest,
                       AdStateDuringCommitOfOriginKeyedFrame) {
  base::HistogramTester histograms;
  GURL main_frame_url(
      https_server()->GetURL("foo.com", "/two_iframes_blank.html"));
  GURL ad_url(https_server()->GetURL("ad.bar.com", "/iframe_blank.html"));
  // The two other.bar.com URLs have different paths. Thus, each
  // TestNavigationManager monitors only one navigation.
  GURL non_ad_url(https_server()->GetURL("other.bar.com", "/title1.html"));
  GURL nested_url(https_server()->GetURL("other.bar.com", "/title2.html"));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_frame_url));
  content::RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();

  content::TestNavigationManager ad_nav_manager(web_contents, ad_url);
  EXPECT_TRUE(
      content::BeginNavigateIframeToURL(web_contents, "iframe2", ad_url));
  ASSERT_TRUE(ad_nav_manager.WaitForNavigationFinished());
  EXPECT_TRUE(content::WaitForLoadStop(web_contents));
  content::RenderFrameHost* ad_child = ChildFrameAt(main_frame, 1);
  ASSERT_FALSE(content::HasOriginKeyedProcess(ad_child));

  // This frame is not an ad. Thus, it gets the default origin-keyed process.
  // When WaitForResponse() returns, the browser selected the final
  // RenderFrameHost and locked its process.
  content::TestNavigationManager non_ad_nav_manager(web_contents, non_ad_url);
  EXPECT_TRUE(
      content::BeginNavigateIframeToURL(web_contents, "iframe1", non_ad_url));
  ASSERT_TRUE(non_ad_nav_manager.WaitForResponse());

  // nested_child is an ad because of its same-site ad parent. It must find the
  // uncommitted origin-keyed non_ad_url navigation and also be origin-keyed. If
  // it records a site-keyed state for other.bar.com, the non_ad_child commit
  // below fails the CanCommitNewOrigin() CHECK, because its process is already
  // origin-keyed.
  content::TestNavigationManager nested_nav_manager(web_contents, nested_url);
  EXPECT_TRUE(content::ExecJs(
      ad_child, content::JsReplace("document.getElementById('test').src = $1;",
                                   nested_url)));
  ASSERT_TRUE(nested_nav_manager.WaitForNavigationFinished());
  content::RenderFrameHost* nested_child = ChildFrameAt(ad_child, 0);
  ASSERT_TRUE(nested_child);
  EXPECT_TRUE(content::HasOriginKeyedProcess(nested_child));

  ASSERT_TRUE(non_ad_nav_manager.WaitForNavigationFinished());
  EXPECT_TRUE(non_ad_nav_manager.was_committed());

  content::RenderFrameHost* non_ad_child = ChildFrameAt(main_frame, 0);
  EXPECT_EQ(non_ad_url, non_ad_child->GetLastCommittedURL());
  EXPECT_TRUE(content::HasOriginKeyedProcess(non_ad_child));
  EXPECT_EQ(non_ad_child->GetSiteInstance(), nested_child->GetSiteInstance());
  EXPECT_EQ(true, content::EvalJs(nested_child,
                                  "try { top.frames[0].document.title; true; } "
                                  "catch (e) { false; }"));

  // The values are from NavigationRequest::AdExclusionResult. The ad frame is
  // site-keyed (0). The nested frame is an ad, but it is origin-keyed because
  // of the existing state (1). The non-ad frame is not an excluded ad (4).
  histograms.ExpectBucketCount(
      "Navigation.OriginAgentCluster.AdExclusionResult", 0, 1);
  histograms.ExpectBucketCount(
      "Navigation.OriginAgentCluster.AdExclusionResult", 1, 1);
  histograms.ExpectBucketCount(
      "Navigation.OriginAgentCluster.AdExclusionResult", 4, 1);
  histograms.ExpectTotalCount("Navigation.OriginAgentCluster.AdExclusionResult",
                              3);
}

namespace {

// This condition sets the ad host filter tag on a navigation just before the
// final process selection. This has the same effect as a subresource filter
// result that occurs after
// NavigationRequest::FreezeExcludeAdFromOriginKeyedProcess() and before the
// final process selection.
class AdTagDuringProcessSelectionCondition
    : public content::ProcessSelectionDeferringCondition {
 public:
  explicit AdTagDuringProcessSelectionCondition(
      content::NavigationHandle& navigation_handle)
      : content::ProcessSelectionDeferringCondition(navigation_handle) {}
  ~AdTagDuringProcessSelectionCondition() override = default;

  Result OnWillSelectFinalProcess(base::OnceClosure resume) override {
    navigation_handle().SetIsAdTaggedByHostFilter();
    return Result::kProceed;
  }
};

// Adds AdTagDuringProcessSelectionCondition to the navigation to `url`.
class AdTagDuringProcessSelectionBrowserClient
    : public ChromeContentBrowserClient {
 public:
  explicit AdTagDuringProcessSelectionBrowserClient(const GURL& url)
      : url_(url) {}
  ~AdTagDuringProcessSelectionBrowserClient() override = default;

  std::vector<std::unique_ptr<content::ProcessSelectionDeferringCondition>>
  CreateProcessSelectionDeferringConditionsForNavigation(
      content::NavigationHandle& navigation_handle) override {
    std::vector<std::unique_ptr<content::ProcessSelectionDeferringCondition>>
        conditions = ChromeContentBrowserClient::
            CreateProcessSelectionDeferringConditionsForNavigation(
                navigation_handle);
    if (navigation_handle.GetURL() == url_) {
      conditions.push_back(
          std::make_unique<AdTagDuringProcessSelectionCondition>(
              navigation_handle));
    }
    return conditions;
  }

 private:
  const GURL url_;
};

}  // namespace

// This test is a regression test for a browser CHECK in
// NavigationRequest::GetOriginForURLLoaderFactoryAfterResponse(). A non-ad
// navigation to other.bar.com selects an origin-keyed process. A second
// navigation to the same origin is not an ad when
// NavigationRequest::FreezeExcludeAdFromOriginKeyedProcess() runs, thus it
// does no global walk. Then, before the final process selection, the second
// navigation gets the ad host filter tag. The second navigation must not record
// a site-keyed state for the origin without a global walk. The browser must not
// crash, and the two frames must use one origin-keyed SiteInstance.
IN_PROC_BROWSER_TEST_F(OriginKeyedProcessByDefaultBrowserTest,
                       AdTagDuringProcessSelection) {
  base::HistogramTester histograms;
  GURL main_frame_url(
      https_server()->GetURL("foo.com", "/two_iframes_blank.html"));
  // The two other.bar.com URLs have different paths. Only the navigation to
  // `late_ad_url` gets AdTagDuringProcessSelectionCondition.
  GURL non_ad_url(https_server()->GetURL("other.bar.com", "/title1.html"));
  GURL late_ad_url(https_server()->GetURL("other.bar.com", "/title2.html"));
  AdTagDuringProcessSelectionBrowserClient browser_client(late_ad_url);
  content::ScopedContentBrowserClientSetting browser_client_setting(
      &browser_client);

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_frame_url));
  content::RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();

  // This frame is not an ad. Thus, it gets the default origin-keyed process.
  // When WaitForResponse() returns, the browser selected the final
  // RenderFrameHost and locked its process.
  content::TestNavigationManager non_ad_nav_manager(web_contents, non_ad_url);
  EXPECT_TRUE(
      content::BeginNavigateIframeToURL(web_contents, "iframe1", non_ad_url));
  ASSERT_TRUE(non_ad_nav_manager.WaitForResponse());

  // The URL does not match the ad host filter, and the frame has no ad
  // ancestor. The navigation gets the ad tag only before the final process
  // selection.
  content::TestNavigationManager late_ad_nav_manager(web_contents, late_ad_url);
  EXPECT_TRUE(
      content::BeginNavigateIframeToURL(web_contents, "iframe2", late_ad_url));
  ASSERT_TRUE(late_ad_nav_manager.WaitForNavigationFinished());
  EXPECT_TRUE(late_ad_nav_manager.was_committed());

  ASSERT_TRUE(non_ad_nav_manager.WaitForNavigationFinished());
  EXPECT_TRUE(non_ad_nav_manager.was_committed());

  content::RenderFrameHost* non_ad_child = ChildFrameAt(main_frame, 0);
  content::RenderFrameHost* late_ad_child = ChildFrameAt(main_frame, 1);
  EXPECT_EQ(non_ad_url, non_ad_child->GetLastCommittedURL());
  EXPECT_EQ(late_ad_url, late_ad_child->GetLastCommittedURL());
  EXPECT_TRUE(content::HasOriginKeyedProcess(non_ad_child));
  EXPECT_TRUE(content::HasOriginKeyedProcess(late_ad_child));
  EXPECT_EQ(non_ad_child->GetSiteInstance(), late_ad_child->GetSiteInstance());

  // The values are from NavigationRequest::AdExclusionResult. The ad tag
  // arrived after the ad decision, and the frame got an origin-keyed process
  // (2). The non-ad frame is not an excluded ad (4).
  histograms.ExpectBucketCount(
      "Navigation.OriginAgentCluster.AdExclusionResult", 2, 1);
  histograms.ExpectBucketCount(
      "Navigation.OriginAgentCluster.AdExclusionResult", 4, 1);
  histograms.ExpectTotalCount("Navigation.OriginAgentCluster.AdExclusionResult",
                              2);
}

// This test is a regression test for a browser CHECK at commit. Navigation A to
// other.bar.com is not an ad when its ad decision is frozen, thus it selects an
// origin-keyed process. Then, while A is paused in WillProcessResponse(), it
// gets the ad host filter tag. In production, this occurs when the subresource
// filter throttle defers WillProcessResponse() for a slow ruleset check.
// While A is paused, navigation B to the same origin is an ad from the start,
// thus it does the global walk. The walk must find the paused navigation A, and
// B must join A's origin-keyed SiteInstance. If B records a site-keyed state
// for the origin, A's commit fails the CanCommitNewOrigin() CHECK.
IN_PROC_BROWSER_TEST_F(OriginKeyedProcessByDefaultBrowserTest,
                       AdTagDuringWillProcessResponse) {
  base::HistogramTester histograms;
  GURL main_frame_url(
      https_server()->GetURL("foo.com", "/two_iframes_blank.html"));
  // The two other.bar.com URLs have different paths. Thus, each
  // TestNavigationManager monitors only one navigation.
  GURL late_ad_url(https_server()->GetURL("other.bar.com", "/title1.html"));
  GURL early_ad_url(https_server()->GetURL("other.bar.com", "/title2.html"));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_frame_url));
  content::RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();

  // A is not an ad when its ad decision is frozen. Thus, it gets the default
  // origin-keyed process. When WaitForResponse() returns, the browser selected
  // the final RenderFrameHost, and A is paused in WillProcessResponse().
  content::TestNavigationManager late_ad_nav_manager(web_contents, late_ad_url);
  EXPECT_TRUE(
      content::BeginNavigateIframeToURL(web_contents, "iframe1", late_ad_url));
  ASSERT_TRUE(late_ad_nav_manager.WaitForResponse());
  late_ad_nav_manager.GetNavigationHandle()->SetIsAdTaggedByHostFilter();

  // B gets the ad tag before its response, so it is an excluded ad and does
  // the global walk.
  content::TestNavigationManager early_ad_nav_manager(web_contents,
                                                      early_ad_url);
  EXPECT_TRUE(
      content::BeginNavigateIframeToURL(web_contents, "iframe2", early_ad_url));
  ASSERT_TRUE(early_ad_nav_manager.WaitForRequestStart());
  early_ad_nav_manager.GetNavigationHandle()->SetIsAdTaggedByHostFilter();
  ASSERT_TRUE(early_ad_nav_manager.WaitForNavigationFinished());
  EXPECT_TRUE(early_ad_nav_manager.was_committed());

  // A commits after B. B's global walk recorded that other.bar.com stays
  // origin-keyed in this BrowsingInstance, so A's commit to its origin-keyed
  // process passes the CanCommitNewOrigin() CHECK.
  ASSERT_TRUE(late_ad_nav_manager.WaitForNavigationFinished());
  EXPECT_TRUE(late_ad_nav_manager.was_committed());

  content::RenderFrameHost* late_ad_child = ChildFrameAt(main_frame, 0);
  content::RenderFrameHost* early_ad_child = ChildFrameAt(main_frame, 1);
  EXPECT_EQ(late_ad_url, late_ad_child->GetLastCommittedURL());
  EXPECT_EQ(early_ad_url, early_ad_child->GetLastCommittedURL());
  EXPECT_TRUE(content::HasOriginKeyedProcess(late_ad_child));
  EXPECT_TRUE(content::HasOriginKeyedProcess(early_ad_child));
  EXPECT_EQ(late_ad_child->GetSiteInstance(),
            early_ad_child->GetSiteInstance());

  // The values are from NavigationRequest::AdExclusionResult. B is an ad, but
  // it is origin-keyed because of the existing state (1). A got the ad tag
  // after the ad decision, and it got an origin-keyed process (2). Both child
  // frames are ads, and main frames are not recorded, so there is no
  // kNotAdExcluded (4) sample.
  histograms.ExpectBucketCount(
      "Navigation.OriginAgentCluster.AdExclusionResult", 1, 1);
  histograms.ExpectBucketCount(
      "Navigation.OriginAgentCluster.AdExclusionResult", 2, 1);
  histograms.ExpectTotalCount("Navigation.OriginAgentCluster.AdExclusionResult",
                              2);
}

// Frame tree: foo.com(ad.bar.com) ->
// foo.com(attacker.bar.com(victim.bar.com)).
// A non-ad document with Origin-Agent-Cluster: ?0 commits in a previous ad
// frame. That document is not an ad ancestor, so victim.bar.com must get an
// origin-keyed process. This test is a regression test for
// https://crbug.com/586169668.
IN_PROC_BROWSER_TEST_F(OriginKeyedProcessByDefaultBrowserTest,
                       NonAdDocumentInFormerAdFrameDoesNotExcludeChild) {
  GURL main_frame_url(https_server()->GetURL("foo.com", "/iframe_blank.html"));
  GURL ad_url(https_server()->GetURL("ad.bar.com", "/title1.html"));
  GURL opt_out_url(
      https_server()->GetURL("attacker.bar.com", "/site_key_me_iframe"));
  GURL victim_url(https_server()->GetURL("victim.bar.com", "/title1.html"));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_frame_url));
  content::RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();

  // Navigate the iframe to an ad URL first.
  EXPECT_TRUE(content::NavigateIframeToURL(web_contents, "test", ad_url));
  content::RenderFrameHost* ad_child = ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(ad_child);
  EXPECT_FALSE(content::HasOriginKeyedProcess(ad_child));
  scoped_refptr<content::SiteInstance> ad_site_instance =
      ad_child->GetSiteInstance();

  // Navigate the same iframe to a non-ad URL with Origin-Agent-Cluster: ?0.
  EXPECT_TRUE(content::NavigateIframeToURL(web_contents, "test", opt_out_url));
  content::RenderFrameHost* attacker_child = ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(attacker_child);
  EXPECT_EQ(opt_out_url, attacker_child->GetLastCommittedURL());
  EXPECT_FALSE(content::HasOriginKeyedProcess(attacker_child));

  // Preconditions for https://crbug.com/586169668. The frame keeps its ad tag
  // after the navigation, and the opt-out document uses the ad SiteInstance
  // again. Before the fix, these two facts made attacker_child look like an
  // excluded ad ancestor.
  ASSERT_TRUE(attacker_child->IsAdFrame());
  ASSERT_EQ(ad_site_instance, attacker_child->GetSiteInstance());

  // Navigate the inner iframe to a same-site victim URL.
  ASSERT_TRUE(content::NavigateToURLFromRenderer(
      ChildFrameAt(attacker_child, 0), victim_url));
  content::RenderFrameHost* victim_grandchild = ChildFrameAt(attacker_child, 0);
  ASSERT_TRUE(victim_grandchild);

  // The parent document is not an ad, so the victim frame must get an
  // origin-keyed process.
  EXPECT_TRUE(content::HasOriginKeyedProcess(victim_grandchild));
  EXPECT_NE(attacker_child->GetSiteInstance(),
            victim_grandchild->GetSiteInstance());
  EXPECT_NE(attacker_child->GetProcess(), victim_grandchild->GetProcess());
}

// Frame tree:
// foo.com(ad.bar.com(victim.bar.com), evil.bar.com(victim.bar.com)).
// The ad branch commits first, then the non-ad branch commits second. Both
// victim.bar.com frames must share one site-keyed process.
IN_PROC_BROWSER_TEST_F(OriginKeyedProcessByDefaultBrowserTest,
                       SameOriginUnderAdAndNonAdAncestorsAdFirst) {
  GURL main_frame_url(
      https_server()->GetURL("foo.com", "/two_iframes_blank.html"));
  GURL ad_url(https_server()->GetURL("ad.bar.com", "/iframe_blank.html"));
  GURL non_ad_url(https_server()->GetURL("evil.bar.com", "/iframe_blank.html"));
  GURL victim_url_1(https_server()->GetURL("victim.bar.com", "/title1.html"));
  GURL victim_url_2(https_server()->GetURL("victim.bar.com", "/title2.html"));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_frame_url));
  content::RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();

  // Commit the victim origin under the ad ancestor first.
  EXPECT_TRUE(content::NavigateIframeToURL(web_contents, "iframe1", ad_url));
  content::RenderFrameHost* ad_child = ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(ad_child);
  EXPECT_FALSE(content::HasOriginKeyedProcess(ad_child));

  ASSERT_TRUE(content::NavigateToURLFromRenderer(ChildFrameAt(ad_child, 0),
                                                 victim_url_1));
  content::RenderFrameHost* victim_under_ad = ChildFrameAt(ad_child, 0);
  ASSERT_TRUE(victim_under_ad);
  EXPECT_FALSE(content::HasOriginKeyedProcess(victim_under_ad));

  // Commit the same victim origin under a non-ad same-site frame second.
  EXPECT_TRUE(
      content::NavigateIframeToURL(web_contents, "iframe2", non_ad_url));
  content::RenderFrameHost* non_ad_child = ChildFrameAt(main_frame, 1);
  ASSERT_TRUE(non_ad_child);
  EXPECT_TRUE(content::HasOriginKeyedProcess(non_ad_child));

  ASSERT_TRUE(content::NavigateToURLFromRenderer(ChildFrameAt(non_ad_child, 0),
                                                 victim_url_2));
  content::RenderFrameHost* victim_under_non_ad = ChildFrameAt(non_ad_child, 0);
  ASSERT_TRUE(victim_under_non_ad);

  // Both victim frames must share one site-keyed SiteInstance and have script
  // access to each other.
  EXPECT_FALSE(content::HasOriginKeyedProcess(victim_under_non_ad));
  EXPECT_EQ(victim_under_ad->GetSiteInstance(),
            victim_under_non_ad->GetSiteInstance());
  EXPECT_EQ(victim_under_ad->GetProcess(), victim_under_non_ad->GetProcess());
  EXPECT_EQ(true, content::EvalJs(
                      victim_under_non_ad,
                      "try { top.frames[0].frames[0].document.title; true; } "
                      "catch (e) { false; }"));
}

// Frame tree: foo.com(ad.bar.com) ->
// foo.com(attacker.bar.com(victim.bar.com [X-Frame-Options: DENY])), then a
// popup to victim.bar.com.
// A non-ad document with Origin-Agent-Cluster: ?0 commits in a previous ad
// frame. It navigates its child frame to victim.bar.com, where
// X-Frame-Options: DENY blocks the response. A later popup to victim.bar.com in
// the same BrowsingInstance must get an origin-keyed process. This test is a
// regression test for https://crbug.com/586169668.
IN_PROC_BROWSER_TEST_F(
    OriginKeyedProcessByDefaultBrowserTest,
    NonAdDocumentInFormerAdFrameBlockedChildDoesNotExcludePopup) {
  GURL main_frame_url(https_server()->GetURL("foo.com", "/iframe_blank.html"));
  GURL ad_url(https_server()->GetURL("ad.bar.com", "/title1.html"));
  GURL opt_out_url(
      https_server()->GetURL("attacker.bar.com", "/site_key_me_iframe"));
  GURL victim_url(https_server()->GetURL("victim.bar.com", "/xfo_deny"));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_frame_url));
  content::RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();

  // Navigate the iframe to an ad URL first.
  EXPECT_TRUE(content::NavigateIframeToURL(web_contents, "test", ad_url));
  content::RenderFrameHost* ad_child = ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(ad_child);
  EXPECT_FALSE(content::HasOriginKeyedProcess(ad_child));
  scoped_refptr<content::SiteInstance> ad_site_instance =
      ad_child->GetSiteInstance();

  // Navigate the same iframe to a non-ad URL with Origin-Agent-Cluster: ?0.
  EXPECT_TRUE(content::NavigateIframeToURL(web_contents, "test", opt_out_url));
  content::RenderFrameHost* attacker_child = ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(attacker_child);
  EXPECT_EQ(opt_out_url, attacker_child->GetLastCommittedURL());
  EXPECT_FALSE(content::HasOriginKeyedProcess(attacker_child));

  // Preconditions for https://crbug.com/586169668. See
  // NonAdDocumentInFormerAdFrameDoesNotExcludeChild.
  ASSERT_TRUE(attacker_child->IsAdFrame());
  ASSERT_EQ(ad_site_instance, attacker_child->GetSiteInstance());

  // Navigate the inner iframe to the victim URL. X-Frame-Options: DENY blocks
  // the response, so an error document commits.
  EXPECT_FALSE(content::NavigateToURLFromRenderer(
      ChildFrameAt(attacker_child, 0), victim_url));
  content::RenderFrameHost* grandchild = ChildFrameAt(attacker_child, 0);
  ASSERT_TRUE(grandchild);
  EXPECT_TRUE(grandchild->IsErrorDocument());

  // Open a top-level popup to the victim URL in the same BrowsingInstance.
  content::TestNavigationObserver popup_observer(victim_url);
  popup_observer.StartWatchingNewWebContents();
  EXPECT_TRUE(content::ExecJs(
      main_frame, content::JsReplace("window.open($1);", victim_url)));
  popup_observer.Wait();
  ASSERT_EQ(2, browser()->tab_strip_model()->count());

  content::WebContents* popup_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_NE(web_contents, popup_contents);
  content::RenderFrameHost* popup_main_frame =
      popup_contents->GetPrimaryMainFrame();
  EXPECT_EQ(victim_url, popup_main_frame->GetLastCommittedURL());
  EXPECT_FALSE(popup_main_frame->IsErrorDocument());
  EXPECT_EQ(true,
            content::EvalJs(popup_main_frame, "window.originAgentCluster"));

  // The popup must get its own origin-keyed process, separate from the
  // site-keyed process of attacker_child.
  EXPECT_TRUE(content::HasOriginKeyedProcess(popup_main_frame));
  EXPECT_NE(attacker_child->GetSiteInstance(),
            popup_main_frame->GetSiteInstance());
  EXPECT_NE(attacker_child->GetProcess(), popup_main_frame->GetProcess());
}

// Frame tree: foo.com(oac0.bar.com, ad.bar.com(victim.bar.com)).
// oac0.bar.com commits first with Origin-Agent-Cluster: ?0 and creates the
// site-keyed SiteInstance with kSiteKeyedByHeader. ad.bar.com reuses that
// SiteInstance, and its same-site child victim.bar.com must still get a
// site-keyed process without a ProcessLock mismatch.
IN_PROC_BROWSER_TEST_F(OriginKeyedProcessByDefaultBrowserTest,
                       AdFrameReusingOptOutSiteInstanceStillExcludesChild) {
  GURL main_frame_url(
      https_server()->GetURL("foo.com", "/two_iframes_blank.html"));
  GURL opt_out_url(https_server()->GetURL("oac0.bar.com", "/site_key_me"));
  GURL ad_url(https_server()->GetURL("ad.bar.com", "/iframe_blank.html"));
  GURL victim_url(https_server()->GetURL("victim.bar.com", "/title1.html"));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_frame_url));
  content::RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();

  // Commit oac0.bar.com first so the site-keyed SiteInstance has
  // kSiteKeyedByHeader.
  EXPECT_TRUE(
      content::NavigateIframeToURL(web_contents, "iframe1", opt_out_url));
  content::RenderFrameHost* opt_out_child = ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(opt_out_child);
  EXPECT_FALSE(content::HasOriginKeyedProcess(opt_out_child));

  // Commit ad.bar.com in the second iframe, which reuses that SiteInstance.
  EXPECT_TRUE(content::NavigateIframeToURL(web_contents, "iframe2", ad_url));
  content::RenderFrameHost* ad_child = ChildFrameAt(main_frame, 1);
  ASSERT_TRUE(ad_child);
  EXPECT_FALSE(content::HasOriginKeyedProcess(ad_child));
  EXPECT_EQ(opt_out_child->GetSiteInstance(), ad_child->GetSiteInstance());

  // Navigate the nested iframe inside ad.bar.com to victim.bar.com.
  ASSERT_TRUE(content::NavigateToURLFromRenderer(ChildFrameAt(ad_child, 0),
                                                 victim_url));
  content::RenderFrameHost* victim_grandchild = ChildFrameAt(ad_child, 0);
  ASSERT_TRUE(victim_grandchild);
  EXPECT_FALSE(content::HasOriginKeyedProcess(victim_grandchild));
  EXPECT_EQ(ad_child->GetSiteInstance(), victim_grandchild->GetSiteInstance());
}

// Frame tree: foo.com(query.bar.com(victim.bar.com)).
// A rule that matches only the query string tags query.bar.com as an ad, so
// IsAdFrame() is true. The rule does not match the whole host, so
// query.bar.com keeps its origin-keyed process and is not an excluded ad.
// victim.bar.com must also get an origin-keyed process.
IN_PROC_BROWSER_TEST_F(OriginKeyedProcessByDefaultBrowserTest,
                       NonHostRuleAdAncestorDoesNotExcludeChild) {
  // Keep the host rule from the fixture, and add a rule that matches only the
  // query string.
  auto host_rule =
      subresource_filter::testing::CreateSubstringRule("ad.bar.com");
  host_rule.set_anchor_left(url_pattern_index::proto::ANCHOR_TYPE_SUBDOMAIN);
  auto query_rule =
      subresource_filter::testing::CreateSubstringRule("ad_param=1");
  SetRulesetWithRules({host_rule, query_rule});

  GURL main_frame_url(https_server()->GetURL("foo.com", "/iframe_blank.html"));
  GURL ad_url(
      https_server()->GetURL("query.bar.com", "/iframe_blank.html?ad_param=1"));
  GURL victim_url(https_server()->GetURL("victim.bar.com", "/title1.html"));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_frame_url));
  content::RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();

  EXPECT_TRUE(content::NavigateIframeToURL(web_contents, "test", ad_url));
  content::RenderFrameHost* ad_child = ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(ad_child);
  ASSERT_TRUE(ad_child->IsAdFrame());
  EXPECT_TRUE(content::HasOriginKeyedProcess(ad_child));

  ASSERT_TRUE(content::NavigateToURLFromRenderer(ChildFrameAt(ad_child, 0),
                                                 victim_url));
  content::RenderFrameHost* victim_grandchild = ChildFrameAt(ad_child, 0);
  ASSERT_TRUE(victim_grandchild);
  EXPECT_TRUE(content::HasOriginKeyedProcess(victim_grandchild));
  EXPECT_NE(ad_child->GetSiteInstance(), victim_grandchild->GetSiteInstance());
}

// Frame tree: foo.com(other.bar.com, other.bar.com(child.bar.com)).
// The first other.bar.com document is not an ad and gets an origin-keyed
// process. The second other.bar.com navigation gets the ad host filter tag
// before its response, so it decides to skip origin isolation. The
// BrowsingInstance already has an origin-keyed state for other.bar.com, so the
// second document commits origin-keyed and is not an excluded ad ancestor.
// child.bar.com must get an origin-keyed process.
IN_PROC_BROWSER_TEST_F(OriginKeyedProcessByDefaultBrowserTest,
                       OriginKeyedAdDocumentDoesNotExcludeChild) {
  base::HistogramTester histograms;
  GURL main_frame_url(
      https_server()->GetURL("foo.com", "/two_iframes_blank.html"));
  GURL non_ad_url(https_server()->GetURL("other.bar.com", "/title1.html"));
  GURL ad_url(https_server()->GetURL("other.bar.com", "/iframe_blank.html"));
  GURL child_url(https_server()->GetURL("child.bar.com", "/title1.html"));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_frame_url));
  content::RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();

  EXPECT_TRUE(
      content::NavigateIframeToURL(web_contents, "iframe1", non_ad_url));
  content::RenderFrameHost* non_ad_child = ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(non_ad_child);
  EXPECT_TRUE(content::HasOriginKeyedProcess(non_ad_child));

  // Tag the second navigation as a host filter ad before its response, so the
  // frozen decision is to skip origin isolation.
  content::TestNavigationManager ad_nav_manager(web_contents, ad_url);
  EXPECT_TRUE(
      content::BeginNavigateIframeToURL(web_contents, "iframe2", ad_url));
  ASSERT_TRUE(ad_nav_manager.WaitForRequestStart());
  ad_nav_manager.GetNavigationHandle()->SetIsAdTaggedByHostFilter();
  ASSERT_TRUE(ad_nav_manager.WaitForNavigationFinished());
  EXPECT_TRUE(ad_nav_manager.was_committed());
  EXPECT_TRUE(content::WaitForLoadStop(web_contents));
  content::RenderFrameHost* ad_child = ChildFrameAt(main_frame, 1);
  ASSERT_TRUE(ad_child);
  EXPECT_TRUE(content::HasOriginKeyedProcess(ad_child));
  EXPECT_EQ(non_ad_child->GetSiteInstance(), ad_child->GetSiteInstance());

  // The value is from NavigationRequest::AdExclusionResult. The navigation
  // decided to skip origin isolation, but it is origin-keyed because of the
  // existing state (1).
  histograms.ExpectBucketCount(
      "Navigation.OriginAgentCluster.AdExclusionResult", 1, 1);

  ASSERT_TRUE(
      content::NavigateToURLFromRenderer(ChildFrameAt(ad_child, 0), child_url));
  content::RenderFrameHost* grandchild = ChildFrameAt(ad_child, 0);
  ASSERT_TRUE(grandchild);
  EXPECT_TRUE(content::HasOriginKeyedProcess(grandchild));
  EXPECT_NE(ad_child->GetSiteInstance(), grandchild->GetSiteInstance());
}

class OriginAgentClusterOacOnlyBrowserTest
    : public OriginAgentClusterAdBrowserTest {
 public:
  OriginAgentClusterOacOnlyBrowserTest()
      : OriginAgentClusterAdBrowserTest(
            true /* enable_origin_agent_cluster_*/,
            false /* enable_origin_keyed_processes */) {}
};

// When origin-keyed processes are disabled by default (but logical OAC is
// enabled), ad frames should not cause any crashes and should remain
// site-keyed.
IN_PROC_BROWSER_TEST_F(OriginAgentClusterOacOnlyBrowserTest,
                       AdFrameWithOriginKeyedProcessesDisabled) {
  GURL main_frame_url(https_server()->GetURL("foo.com", "/iframe_blank.html"));
  GURL ad_url(https_server()->GetURL("ad.bar.com", "/title1.html"));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_frame_url));

  content::TestNavigationManager nav_manager(web_contents, ad_url);

  EXPECT_TRUE(content::BeginNavigateIframeToURL(web_contents, "test", ad_url));

  ASSERT_TRUE(nav_manager.WaitForNavigationFinished());

  content::RenderFrameHost* child =
      ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  EXPECT_FALSE(content::HasOriginKeyedProcess(child));
}
