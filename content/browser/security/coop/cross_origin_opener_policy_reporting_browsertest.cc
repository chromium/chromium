// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <array>
#include <optional>
#include <vector>

#include "base/logging.h"
#include "base/run_loop.h"
#include "base/synchronization/lock.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/thread_annotations.h"
#include "content/browser/renderer_host/navigation_request.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/common/content_navigation_policy.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/public/test/content_cert_verifier_browser_test.h"
#include "content/public/test/content_mock_cert_verifier.h"
#include "content/shell/browser/shell.h"
#include "content/test/content_browser_test_utils_internal.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "net/base/features.h"
#include "net/dns/mock_host_resolver.h"
#include "net/reporting/reporting_report.h"
#include "net/test/embedded_test_server/default_handlers.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "net/test/embedded_test_server/request_handler_util.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/public/mojom/reporting_service.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "url/origin.h"

namespace content {
namespace {

using ::testing::Eq;

const char kReportingHost[] = "reporting.com";
const char kCrossOriginHost[] = "crossorigin.com";

// This browsertest focuses on testing that Reporting-Endpoints header can be
// parsed before navigation commits and there's no memory leak from the
// transient reporting endpoints created during navigation.
class CrossOriginOpenerPolicyReportingBrowserTest
    : public CertVerifierBrowserTest {
 public:
  CrossOriginOpenerPolicyReportingBrowserTest()
      : https_server_(net::EmbeddedTestServer::TYPE_HTTPS) {
    // Enable COOP:
    feature_list_.InitAndEnableFeature(
        network::features::kCrossOriginOpenerPolicy);
  }

  int32_t reports_uploaded() {
    base::AutoLock auto_lock(lock_);
    return reports_uploaded_;
  }
  net::EmbeddedTestServer* https_server() { return &https_server_; }
  WebContentsImpl* web_contents() const {
    return static_cast<WebContentsImpl*>(shell()->web_contents());
  }

 private:
  void SetUp() override { ContentBrowserTest::SetUp(); }

  void SetUpOnMainThread() override {
    mock_cert_verifier()->set_default_result(net::OK);

    {
      base::AutoLock auto_lock(lock_);
      reports_uploaded_ = 0;
    }

    host_resolver()->AddRule("*", "127.0.0.1");

    https_server()->ServeFilesFromSourceDirectory(GetTestDataFilePath());
    SetupCrossSiteRedirector(https_server());
    net::test_server::RegisterDefaultHandlers(&https_server_);
    https_server_.RegisterRequestHandler(base::BindRepeating(
        &net::test_server::HandlePrefixedRequest, "/upload",
        base::BindRepeating(
            &CrossOriginOpenerPolicyReportingBrowserTest::ReportsUploadHandler,
            base::Unretained(this))));
    https_server_.RegisterRequestHandler(base::BindRepeating(
        &net::test_server::HandlePrefixedRequest, "/redirect-coop-reporting",
        base::BindRepeating(&CrossOriginOpenerPolicyReportingBrowserTest::
                                COOPReportingRedirectHandler,
                            base::Unretained(this))));
    https_server_.RegisterRequestHandler(base::BindRepeating(
        &net::test_server::HandlePrefixedRequest, "/coop-reporting",
        base::BindRepeating(&CrossOriginOpenerPolicyReportingBrowserTest::
                                COOPReportingNavHandler,
                            base::Unretained(this),
                            "Cross-Origin-Opener-Policy", "text/plain", "OK",
                            /*opt_out_oac=*/false)));
    https_server_.RegisterRequestHandler(base::BindRepeating(
        &net::test_server::HandlePrefixedRequest, "/coop-report-only-reporting",
        base::BindRepeating(&CrossOriginOpenerPolicyReportingBrowserTest::
                                COOPReportingNavHandler,
                            base::Unretained(this),
                            "Cross-Origin-Opener-Policy-Report-Only",
                            "text/plain", "OK", /*opt_out_oac=*/false)));
    https_server_.RegisterRequestHandler(base::BindRepeating(
        &net::test_server::HandlePrefixedRequest, "/coop-report-only-html",
        base::BindRepeating(
            &CrossOriginOpenerPolicyReportingBrowserTest::
                COOPReportingNavHandler,
            base::Unretained(this), "Cross-Origin-Opener-Policy-Report-Only",
            "text/html", "<!doctype html><html><body>OK</body></html>",
            /*opt_out_oac=*/true)));
    https_server_.RegisterRequestHandler(base::BindRepeating(
        &net::test_server::HandlePrefixedRequest, "/coop-access-script",
        base::BindRepeating(&CrossOriginOpenerPolicyReportingBrowserTest::
                                COOPAccessScriptHandler,
                            base::Unretained(this))));
    ASSERT_TRUE(https_server_.Start());
  }

  void TearDownOnMainThread() override {
    ASSERT_TRUE(https_server_.ShutdownAndWaitUntilComplete());
  }

  GURL GetCollectorURL() const {
    return https_server_.GetURL(kReportingHost, "/upload");
  }

  // Send response with Reporting-Endpoints headers and optional COOP if `coop`
  // query parameter is present, redirecting to the URL specified in request
  // query `dest` parameter.
  std::unique_ptr<net::test_server::HttpResponse> COOPReportingRedirectHandler(
      const net::test_server::HttpRequest& request) {
    GURL request_url = request.GetURL();
    net::test_server::RequestQuery query =
        net::test_server::ParseQuery(request_url);

    auto http_response =
        std::make_unique<net::test_server::BasicHttpResponse>();
    http_response->set_code(net::HttpStatusCode::HTTP_FOUND);
    http_response->AddCustomHeader("Location", query["dest"].front());
    if (query.find("coop") != query.end()) {
      http_response->AddCustomHeader("Cross-Origin-Opener-Policy",
                                     "same-origin; report-to=\"default\"");
    }
    http_response->AddCustomHeader(
        "Reporting-Endpoints", "default=\"" + GetCollectorURL().spec() + "\"");
    return http_response;
  }

  // Send response with the given COOP header (`Cross-Origin-Opener-Policy` or
  // `Cross-Origin-Opener-Policy-Report-Only`) and Reporting-Endpoints headers.
  std::unique_ptr<net::test_server::HttpResponse> COOPReportingNavHandler(
      const std::string& header_name,
      const std::string& content_type,
      const std::string& content,
      bool opt_out_oac,
      const net::test_server::HttpRequest& request) {
    auto http_response =
        std::make_unique<net::test_server::BasicHttpResponse>();
    http_response->set_code(net::HttpStatusCode::HTTP_OK);
    http_response->AddCustomHeader(header_name,
                                   "same-origin; report-to=\"default\"");
    http_response->AddCustomHeader(
        "Reporting-Endpoints", "default=\"" + GetCollectorURL().spec() + "\"");
    if (opt_out_oac) {
      http_response->AddCustomHeader("Origin-Agent-Cluster", "?0");
    }
    http_response->set_content_type(content_type);
    http_response->set_content(content);
    return http_response;
  }

  // Serves a classic script that triggers a COOP-monitored cross-origin window
  // access, optionally with CORS headers and a response-body //# sourceURL.
  std::unique_ptr<net::test_server::HttpResponse> COOPAccessScriptHandler(
      const net::test_server::HttpRequest& request) {
    net::test_server::RequestQuery query =
        net::test_server::ParseQuery(request.GetURL());
    std::string mode;
    if (auto it = query.find("mode");
        it != query.end() && !it->second.empty()) {
      mode = it->second.front();
    }

    auto http_response =
        std::make_unique<net::test_server::BasicHttpResponse>();
    http_response->set_code(net::HttpStatusCode::HTTP_OK);
    http_response->set_content_type("application/javascript");

    std::string body = "window.targetPopup.blur();";
    if (mode == "no-cors-cross-origin-source-url") {
      body += "\n//# sourceURL=https://crossorigin.com/body-only/sample.js";
    } else if (mode == "cors") {
      http_response->AddCustomHeader("Access-Control-Allow-Origin", "*");
      body += "\n//# sourceURL=https://crossorigin.com/body-only/cors.js";
    }
    http_response->set_content(body);
    return http_response;
  }

  // Handles reports uploaded to the server and increment reports upload count.
  std::unique_ptr<net::test_server::HttpResponse> ReportsUploadHandler(
      const net::test_server::HttpRequest& request) {
    {
      base::AutoLock auto_lock(lock_);
      reports_uploaded_++;
    }
    auto http_response =
        std::make_unique<net::test_server::BasicHttpResponse>();
    http_response->set_code(net::HttpStatusCode::HTTP_NO_CONTENT);
    return http_response;
  }

  net::EmbeddedTestServer https_server_;
  base::test::ScopedFeatureList feature_list_;
  base::Lock lock_;
  int32_t GUARDED_BY(lock_) reports_uploaded_ = 0;
};

}  // namespace

// This observer manually queues reports (type doesn't matter) for each
// transient reporting source created during this navigation after this
// navigation has finished. Such reports must be dropped because transient
// reporting sources should be marked as expired at this point.
class SendTestReportsAtNavigationFinishObserver : public WebContentsObserver {
 public:
  SendTestReportsAtNavigationFinishObserver(WebContents* web_contents,
                                            const GURL& url)
      : WebContentsObserver(web_contents), url_(url) {}

  void DidFinishNavigation(NavigationHandle* navigation_handle) override {
    auto* request = NavigationRequest::From(navigation_handle);
    reporting_sources_ =
        request->coop_status().TransientReportingSourcesForTesting();
  }

  void DidFinishLoad(RenderFrameHost* render_frame_host,
                     const GURL& validated_url) override {
    net::SchemefulSite site = net::SchemefulSite(url_);
    auto* network_context =
        render_frame_host->GetStoragePartition()->GetNetworkContext();
    // Queue reports using transient reporting sources. These sources should be
    // marked as expired now so we expect no reports being sent out.
    for (const base::UnguessableToken& reporting_source : reporting_sources_) {
      network_context->QueueReport(
          "type", "default", url_, reporting_source,
          net::NetworkAnonymizationKey::CreateSameSite(site),
          base::DictValue());
    }
  }

 private:
  const GURL url_;
  std::vector<base::UnguessableToken> reporting_sources_;
};

IN_PROC_BROWSER_TEST_F(CrossOriginOpenerPolicyReportingBrowserTest,
                       BasicReportingEndpointsReportSucceedOnOpener) {
  EXPECT_TRUE(NavigateToURL(
      shell(), https_server()->GetURL(kReportingHost, "/coop-reporting")));
  GURL first_popup(https_server()->GetURL(kReportingHost, "/echo"));
  GURL second_popup(https_server()->GetURL("a.com", "/echo"));

  // Open a popup so we have more active top level documents in browsing context
  // group. This ensures second popup will generate a report.
  OpenPopup(shell(), first_popup, "first");

  // Create a second popup to trigger coop enforcement.
  OpenPopup(shell(), second_popup, "second");

  EXPECT_TRUE(ExecJs(web_contents(), R"(
    new Promise(r => setTimeout(r, 1000));
  )"));
  // Opening second popup should produce one navigation-from-response report
  // queued by opener's reporter.
  EXPECT_THAT(reports_uploaded(), Eq(1));
}

IN_PROC_BROWSER_TEST_F(CrossOriginOpenerPolicyReportingBrowserTest,
                       ParseReportingEndpointsDuringNavigation) {
  EXPECT_TRUE(NavigateToURL(shell(), https_server()->GetURL("a.com", "/echo")));

  GURL url(https_server()->GetURL(kReportingHost, "/coop-reporting"));

  // Create a new popup. Navigate it later after installing the navigation
  // observer inside.
  WebContentsAddedObserver popup_observer;
  ASSERT_TRUE(ExecJs(shell(), "popup = window.open()"));
  WebContents* popup = popup_observer.GetWebContents();
  SendTestReportsAtNavigationFinishObserver send_reports_observer(popup, url);
  ASSERT_TRUE(ExecJs(shell(), JsReplace("popup.location.href = $1;", url)));
  WaitForLoadStop(popup);

  EXPECT_TRUE(ExecJs(web_contents(), R"(
    new Promise(r => setTimeout(r, 1000));
  )"));
  // Opening /coop-reporting should produce one navigation-to-response report,
  // reports queued against transient reporting sources will be dropped after
  // navigation completes.
  EXPECT_THAT(reports_uploaded(), Eq(1));
}

IN_PROC_BROWSER_TEST_F(CrossOriginOpenerPolicyReportingBrowserTest,
                       ParseReportingEndpointsDuringRedirects) {
  // Opener COOP matches the redirect COOP.
  EXPECT_TRUE(NavigateToURL(
      shell(), https_server()->GetURL(
                   kReportingHost,
                   "/set-header?cross-origin-opener-policy: same-origin")));

  GURL redirect_final_page(https_server()->GetURL(kCrossOriginHost, "/echo"));
  // Redirect header contains Reporting-Endpoints and COOP.
  GURL redirect_initial_page(https_server()->GetURL(
      kReportingHost,
      "/redirect-coop-reporting?coop&dest=" + redirect_final_page.spec()));

  // Create a new popup. Navigate it later after installing the navigation
  // observer inside.
  WebContentsAddedObserver popup_observer;
  ASSERT_TRUE(ExecJs(shell(), "popup = window.open()"));
  WebContents* popup = popup_observer.GetWebContents();
  SendTestReportsAtNavigationFinishObserver send_reports_observer(
      popup, redirect_initial_page);
  ASSERT_TRUE(ExecJs(
      shell(), JsReplace("popup.location.href = $1;", redirect_initial_page)));
  WaitForLoadStop(popup);

  EXPECT_TRUE(ExecJs(web_contents(), R"(
    new Promise(r => setTimeout(r, 1000));
  )"));
  // Redirecting should produce one navigation-from-response as only the
  // redirect header contains coop and reporting, reports queued against
  // transient reporting sources will be dropped after navigation completes.
  EXPECT_THAT(reports_uploaded(), Eq(1));
}

IN_PROC_BROWSER_TEST_F(CrossOriginOpenerPolicyReportingBrowserTest,
                       RedirectHeadersRemovedAfterNavigationComplete) {
  EXPECT_TRUE(
      NavigateToURL(shell(), https_server()->GetURL(kReportingHost, "/echo")));

  GURL redirect_final_page(https_server()->GetURL(kReportingHost, "/echo"));
  // Redirect header only contains Reporting-Endpoints, no COOP configured.
  GURL redirect_initial_page(https_server()->GetURL(
      kReportingHost,
      "/redirect-coop-reporting?dest=" + redirect_final_page.spec()));

  // Create a new popup. Navigate it later after installing the navigation
  // observer inside.
  WebContentsAddedObserver popup_observer;
  ASSERT_TRUE(ExecJs(shell(), "popup = window.open()"));
  WebContents* popup = popup_observer.GetWebContents();
  SendTestReportsAtNavigationFinishObserver send_reports_observer(
      popup, redirect_initial_page);
  ASSERT_TRUE(ExecJs(
      shell(), JsReplace("popup.location.href = $1;", redirect_initial_page)));
  WaitForLoadStop(popup);

  EXPECT_TRUE(ExecJs(web_contents(), R"(
    new Promise(r => setTimeout(r, 1000));
  )"));
  // Redirecting should produce zero reports (no COOP configured), reports
  // queued against transient reporting sources will be dropped after navigation
  // completes.
  EXPECT_THAT(reports_uploaded(), Eq(0));
}

IN_PROC_BROWSER_TEST_F(CrossOriginOpenerPolicyReportingBrowserTest,
                       RedirectHeadersRemovedAfterNavigationFailed) {
  EXPECT_TRUE(
      NavigateToURL(shell(), https_server()->GetURL(kReportingHost, "/echo")));

  GURL redirect_final_page(https_server()->GetURL("a.com", "/fail"));
  // Redirect header only contains Reporting-Endpoints, no COOP configured.
  GURL redirect_initial_page(https_server()->GetURL(
      kReportingHost,
      "/redirect-coop-reporting?dest=" + redirect_final_page.spec()));

  // Create a new popup. Navigate it later after installing the navigation
  // observer inside.
  WebContentsAddedObserver popup_observer;
  ASSERT_TRUE(ExecJs(shell(), "popup = window.open()"));
  WebContents* popup = popup_observer.GetWebContents();
  SendTestReportsAtNavigationFinishObserver send_reports_observer(
      popup, redirect_initial_page);
  ASSERT_TRUE(ExecJs(
      shell(), JsReplace("popup.location.href = $1;", redirect_initial_page)));
  WaitForLoadStop(popup);

  EXPECT_TRUE(ExecJs(web_contents(), R"(
    new Promise(r => setTimeout(r, 1000));
  )"));
  // Redirecting should produce zero report, reports queued against transient
  // reporting sources will be dropped after navigation failed.
  EXPECT_THAT(reports_uploaded(), Eq(0));
}

class TestCoopReportingApiObserver
    : public network::mojom::ReportingApiObserver {
 public:
  explicit TestCoopReportingApiObserver(
      network::mojom::NetworkContext* network_context) {
    mojo::PendingRemote<network::mojom::ReportingApiObserver> remote;
    receiver_.Bind(remote.InitWithNewPipeAndPassReceiver());
    network_context->AddReportingApiObserver(std::move(remote));
  }

  void OnReportAdded(const net::ReportingReport& report) override {
    if (report.type == "coop") {
      reports_.push_back({report.url, report.body.Clone()});
    }
  }
  void OnReportUpdated(const net::ReportingReport& report) override {}
  void OnEndpointsUpdatedForOrigin(
      const std::vector<net::ReportingEndpoint>& endpoints) override {}

  std::string WaitForNextResponseURL() {
    const auto find_report = [&]() -> const base::DictValue* {
      for (const ObservedReport& entry : reports_) {
        if (entry.body.FindStr("type") == "navigation-from-response") {
          return &entry.body;
        }
      }
      return nullptr;
    };
    EXPECT_TRUE(
        base::test::RunUntil([&]() { return find_report() != nullptr; }));
    const base::DictValue* report = find_report();
    if (!report) {
      return "<missing>";
    }
    EXPECT_THAT(report->FindString("disposition"),
                ::testing::Pointee(std::string("reporting")));
    const std::string* next_url = report->FindString("nextResponseURL");
    std::string result = next_url ? *next_url : "<missing>";
    reports_.clear();
    return result;
  }

  base::DictValue WaitForAccessReport(const GURL& expected_url) {
    const auto find_report = [&]() -> const base::DictValue* {
      for (const ObservedReport& entry : reports_) {
        if (entry.url == expected_url &&
            entry.body.FindStr("type") == "access-from-coop-page-to-openee") {
          return &entry.body;
        }
      }
      return nullptr;
    };
    EXPECT_TRUE(
        base::test::RunUntil([&]() { return find_report() != nullptr; }));
    const base::DictValue* report = find_report();
    if (!report) {
      return base::DictValue();
    }
    base::DictValue result = report->Clone();
    reports_.clear();
    return result;
  }

 private:
  struct ObservedReport {
    GURL url;
    base::DictValue body;
  };

  std::vector<ObservedReport> reports_;
  mojo::Receiver<network::mojom::ReportingApiObserver> receiver_{this};
};

// Regression test for b/572310924: a history traversal away from a document
// with COOP-Report-Only must not treat that document as the navigation source,
// so `nextResponseURL` must not expose a cross-origin post-redirect URL.
IN_PROC_BROWSER_TEST_F(CrossOriginOpenerPolicyReportingBrowserTest,
                       HistoryNavigationDoesNotLeakNextResponseURL) {
  ASSERT_TRUE(
      NavigateToURL(shell(), https_server()->GetURL(kReportingHost, "/echo")));

  const GURL secret_url =
      https_server()->GetURL(kCrossOriginHost, "/echo?token=s3cr3t");
  const GURL redirect_url = https_server()->GetURL(
      kCrossOriginHost, "/redirect-coop-reporting?dest=" + secret_url.spec());
  const GURL coop_ro_url =
      https_server()->GetURL(kReportingHost, "/coop-report-only-reporting");

  WebContentsAddedObserver popup_observer;
  ASSERT_TRUE(ExecJs(shell(), "popup = window.open()"));
  WebContents* popup = popup_observer.GetWebContents();
  ASSERT_TRUE(
      ExecJs(shell(), JsReplace("popup.location.href = $1;", redirect_url)));
  WaitForLoadStop(popup);
  EXPECT_EQ(secret_url, popup->GetLastCommittedURL());

  ASSERT_TRUE(
      ExecJs(shell(), JsReplace("popup.location.href = $1;", coop_ro_url)));
  WaitForLoadStop(popup);

  TestCoopReportingApiObserver observer(
      popup->GetPrimaryMainFrame()->GetStoragePartition()->GetNetworkContext());
  popup->GetController().GetBackForwardCache().Flush();
  ASSERT_TRUE(ExecJs(popup, "history.back();"));
  WaitForLoadStop(popup);
  EXPECT_EQ(secret_url, popup->GetLastCommittedURL());
  EXPECT_EQ("", observer.WaitForNextResponseURL());

  // Non-history navigation initiated by the COOP-Report-Only page still keeps
  // `nextResponseURL`.
  ASSERT_TRUE(
      ExecJs(shell(), JsReplace("popup.location.href = $1;", coop_ro_url)));
  WaitForLoadStop(popup);
  const GURL normal_next_url =
      https_server()->GetURL(kCrossOriginHost, "/echo?public=1");
  ASSERT_TRUE(ExecJs(popup, JsReplace("location.href = $1;", normal_next_url)));
  WaitForLoadStop(popup);
  EXPECT_EQ(normal_next_url.spec(), observer.WaitForNextResponseURL());
}

// Verifies that browser-initiated navigations do not treat the current
// document as the navigation source even if `initiator_origin` matches it,
// matching COEP reporting.
IN_PROC_BROWSER_TEST_F(CrossOriginOpenerPolicyReportingBrowserTest,
                       BrowserInitiatedNavigationDoesNotLeakNextResponseURL) {
  ASSERT_TRUE(
      NavigateToURL(shell(), https_server()->GetURL(kReportingHost, "/echo")));

  const GURL coop_ro_url =
      https_server()->GetURL(kReportingHost, "/coop-report-only-reporting");
  WebContentsAddedObserver popup_observer;
  ASSERT_TRUE(ExecJs(shell(), "popup = window.open()"));
  WebContents* popup = popup_observer.GetWebContents();
  ASSERT_TRUE(
      ExecJs(shell(), JsReplace("popup.location.href = $1;", coop_ro_url)));
  WaitForLoadStop(popup);

  TestCoopReportingApiObserver observer(
      popup->GetPrimaryMainFrame()->GetStoragePartition()->GetNetworkContext());

  const GURL cross_origin_url =
      https_server()->GetURL(kCrossOriginHost, "/echo?secret=browser_nav");
  NavigationController::LoadURLParams params(cross_origin_url);
  params.is_renderer_initiated = false;
  params.initiator_origin = url::Origin::Create(coop_ro_url);
  popup->GetController().LoadURLWithParams(params);
  WaitForLoadStop(popup);
  EXPECT_EQ(cross_origin_url, popup->GetLastCommittedURL());
  EXPECT_EQ("", observer.WaitForNextResponseURL());
}

IN_PROC_BROWSER_TEST_F(CrossOriginOpenerPolicyReportingBrowserTest,
                       AccessReportOmitsOpaqueScriptSourceLocation) {
  const GURL cross_site_popup_url =
      https_server()->GetURL(kCrossOriginHost, "/echo");
  const GURL same_site_popup_url = https_server()->GetURL(
      "sub.reporting.com", "/set-header?Origin-Agent-Cluster: ?0");

  TestCoopReportingApiObserver network_observer(web_contents()
                                                    ->GetPrimaryMainFrame()
                                                    ->GetStoragePartition()
                                                    ->GetNetworkContext());

  struct Case {
    const char* name;
    GURL popup_url;
    bool expect_same_process;
    const char* script_host;
    const char* script_path;
    bool with_cors;
    std::optional<std::string> expected_source_file;
  };
  const std::array cases = {
      Case{
          .name = "no-cors-cross-origin",
          .popup_url = cross_site_popup_url,
          .expect_same_process = false,
          .script_host = kCrossOriginHost,
          .script_path =
              "/coop-access-script?mode=no-cors-cross-origin-source-url",
          .with_cors = false,
          .expected_source_file = std::nullopt,
      },
      Case{
          .name = "cors",
          .popup_url = cross_site_popup_url,
          .expect_same_process = false,
          .script_host = kCrossOriginHost,
          .script_path = "/coop-access-script?mode=cors",
          .with_cors = true,
          .expected_source_file = "https://crossorigin.com/body-only/cors.js",
      },
      Case{
          .name = "same-site-local-window",
          .popup_url = same_site_popup_url,
          .expect_same_process = true,
          .script_host = kReportingHost,
          .script_path = "/coop-access-script?mode=same-origin",
          .with_cors = false,
          .expected_source_file =
              https_server()
                  ->GetURL(kReportingHost,
                           "/coop-access-script?mode=same-origin")
                  .spec(),
      },
  };

  for (const Case& test_case : cases) {
    SCOPED_TRACE(test_case.name);
    const GURL coop_ro_url = https_server()->GetURL(
        kReportingHost,
        std::string("/coop-report-only-html?case=") + test_case.name);
    ASSERT_TRUE(NavigateToURL(shell(), coop_ro_url));

    WebContentsAddedObserver popup_observer;
    ASSERT_TRUE(
        ExecJs(shell(), JsReplace("window.targetPopup = window.open($1);",
                                  test_case.popup_url)));
    WebContents* popup = popup_observer.GetWebContents();
    ASSERT_TRUE(popup);
    ASSERT_TRUE(WaitForLoadStop(popup));
    ASSERT_EQ(test_case.popup_url, popup->GetLastCommittedURL());
    if (test_case.expect_same_process) {
      ASSERT_EQ(web_contents()->GetPrimaryMainFrame()->GetProcess(),
                popup->GetPrimaryMainFrame()->GetProcess());
    }

    ASSERT_TRUE(ExecJs(shell(), R"(
      window.__coopReportPromise = new Promise(resolve => {
        new ReportingObserver((reports) => {
          const r = reports[0];
          resolve({
            type: r.type,
            hasBody: Boolean(r.body),
            sourceFile: r.body ? r.body.sourceFile : null,
            lineNumber: r.body ? r.body.lineNumber : null,
            columnNumber: r.body ? r.body.columnNumber : null,
          });
        }).observe();
      });
      undefined;
    )"));

    const GURL script_url =
        https_server()->GetURL(test_case.script_host, test_case.script_path);
    ASSERT_TRUE(ExecJs(shell(), JsReplace(R"(
      new Promise((resolve, reject) => {
        const script = document.createElement('script');
        if ($2) {
          script.crossOrigin = 'anonymous';
        }
        script.src = $1;
        script.onload = () => resolve(true);
        script.onerror = () => reject(new Error('script load failed'));
        document.body.appendChild(script);
      });
    )",
                                          script_url, test_case.with_cors)));

    base::DictValue net_report =
        network_observer.WaitForAccessReport(coop_ro_url);
    EXPECT_EQ("blur", net_report.FindStr("property"));

    EvalJsResult obs_result = EvalJs(shell(), "window.__coopReportPromise;");
    ASSERT_TRUE(obs_result.is_ok()) << obs_result.ExtractError();
    ASSERT_TRUE(obs_result.is_dict());
    const base::DictValue& obs_report = obs_result.ExtractDict();
    EXPECT_EQ("coop-access-violation", obs_report.FindStr("type"));
    ASSERT_THAT(obs_report.FindBool("hasBody"), ::testing::Optional(true));

    if (test_case.expected_source_file) {
      EXPECT_EQ(*test_case.expected_source_file,
                net_report.FindStr("sourceFile"));
      EXPECT_EQ(1, net_report.FindInt("lineNumber"));
      EXPECT_GT(net_report.FindInt("columnNumber").value_or(0), 0);

      EXPECT_EQ(*test_case.expected_source_file,
                obs_report.FindStr("sourceFile"));
      EXPECT_EQ(1, obs_report.FindInt("lineNumber"));
      EXPECT_GT(obs_report.FindInt("columnNumber").value_or(0), 0);
    } else {
      EXPECT_FALSE(net_report.contains("sourceFile"));
      EXPECT_FALSE(net_report.contains("lineNumber"));
      EXPECT_FALSE(net_report.contains("columnNumber"));

      for (const char* key : {"sourceFile", "lineNumber", "columnNumber"}) {
        const base::Value* obs_field = obs_report.Find(key);
        ASSERT_TRUE(obs_field) << key;
        EXPECT_TRUE(obs_field->is_none()) << key;
      }
    }

    popup->Close();
  }
}

}  // namespace content
