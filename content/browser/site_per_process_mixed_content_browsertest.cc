// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/metrics/user_metrics.h"
#include "base/run_loop.h"
#include "base/strings/utf_string_conversions.h"
#include "base/synchronization/lock.h"
#include "base/test/metrics/user_action_tester.h"
#include "build/build_config.h"
#include "content/browser/site_per_process_browsertest.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/public/test/content_mock_cert_verifier.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/test/render_document_feature.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "third_party/blink/public/common/web_preferences/web_preferences.h"
#include "url/origin.h"

namespace content {

// A subclass of SitePerProcessIgnoreCertErrorsBrowsertest that disables mixed
// content autoupgrades.
// TODO(carlosil): Since the flag will be cleaned up eventually, this should be
// changed to proper plumbing that adds the relevant urls to the allowlist.
class SitePerProcessIgnoreCertErrorsAllowMixedContentBrowserTest
    : public SitePerProcessIgnoreCertErrorsBrowserTest {
 public:
  SitePerProcessIgnoreCertErrorsAllowMixedContentBrowserTest() {
    feature_list.InitAndDisableFeature(
        blink::features::kMixedContentAutoupgrade);
  }

 private:
  base::test::ScopedFeatureList feature_list;
};

// Tests that, when a parent frame is set to strictly block mixed
// content via Content Security Policy, child OOPIFs cannot display
// mixed content.
IN_PROC_BROWSER_TEST_P(SitePerProcessIgnoreCertErrorsBrowserTest,
                       PassiveMixedContentInIframeWithStrictBlocking) {
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  https_server.ServeFilesFromSourceDirectory(GetTestDataFilePath());
  SetupCrossSiteRedirector(&https_server);
  ASSERT_TRUE(https_server.Start());

  WebContentsImpl* web_contents =
      static_cast<WebContentsImpl*>(shell()->web_contents());

  GURL iframe_url_with_strict_blocking(https_server.GetURL(
      "/mixed-content/basic-passive-in-iframe-with-strict-blocking.html"));
  EXPECT_TRUE(NavigateToURL(shell(), iframe_url_with_strict_blocking));
  NavigationEntry* entry = web_contents->GetController().GetVisibleEntry();
  EXPECT_FALSE(!!(entry->GetSSL().content_status &
                  SSLStatus::DISPLAYED_INSECURE_CONTENT));

  FrameTreeNode* root = web_contents->GetPrimaryFrameTree().root();
  EXPECT_EQ(blink::mojom::InsecureRequestPolicy::kBlockAllMixedContent,
            root->current_replication_state().insecure_request_policy);
  EXPECT_EQ(
      blink::mojom::InsecureRequestPolicy::kBlockAllMixedContent,
      root->child_at(0)->current_replication_state().insecure_request_policy);

  // When the subframe navigates, it should still be marked as enforcing
  // strict mixed content.
  GURL navigate_url(https_server.GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURLFromRenderer(root->child_at(0), navigate_url));
  EXPECT_EQ(blink::mojom::InsecureRequestPolicy::kBlockAllMixedContent,
            root->current_replication_state().insecure_request_policy);
  EXPECT_EQ(
      blink::mojom::InsecureRequestPolicy::kBlockAllMixedContent,
      root->child_at(0)->current_replication_state().insecure_request_policy);

  // When the main frame navigates, it should no longer be marked as
  // enforcing strict mixed content.
  EXPECT_TRUE(
      NavigateToURL(shell(), https_server.GetURL("b.com", "/title1.html")));
  EXPECT_EQ(blink::mojom::InsecureRequestPolicy::kLeaveInsecureRequestsAlone,
            root->current_replication_state().insecure_request_policy);
}

// Tests that, when a parent frame is set to upgrade insecure requests
// via Content Security Policy, child OOPIFs will upgrade as well.
IN_PROC_BROWSER_TEST_P(SitePerProcessIgnoreCertErrorsBrowserTest,
                       PassiveMixedContentInIframeWithUpgrade) {
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  https_server.ServeFilesFromSourceDirectory(GetTestDataFilePath());
  SetupCrossSiteRedirector(&https_server);
  ASSERT_TRUE(https_server.Start());

  WebContentsImpl* web_contents =
      static_cast<WebContentsImpl*>(shell()->web_contents());

  GURL iframe_url_with_upgrade(https_server.GetURL(
      "/mixed-content/basic-passive-in-iframe-with-upgrade.html"));
  EXPECT_TRUE(NavigateToURL(shell(), iframe_url_with_upgrade));
  NavigationEntry* entry = web_contents->GetController().GetVisibleEntry();
  EXPECT_FALSE(!!(entry->GetSSL().content_status &
                  SSLStatus::DISPLAYED_INSECURE_CONTENT));

  FrameTreeNode* root = web_contents->GetPrimaryFrameTree().root();
  EXPECT_EQ(blink::mojom::InsecureRequestPolicy::kUpgradeInsecureRequests,
            root->current_replication_state().insecure_request_policy);
  EXPECT_EQ(
      blink::mojom::InsecureRequestPolicy::kUpgradeInsecureRequests,
      root->child_at(0)->current_replication_state().insecure_request_policy);

  // When the subframe navigates, it should still be marked as upgrading
  // insecure requests.
  GURL navigate_url(https_server.GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURLFromRenderer(root->child_at(0), navigate_url));
  EXPECT_EQ(blink::mojom::InsecureRequestPolicy::kUpgradeInsecureRequests,
            root->current_replication_state().insecure_request_policy);
  EXPECT_EQ(
      blink::mojom::InsecureRequestPolicy::kUpgradeInsecureRequests,
      root->child_at(0)->current_replication_state().insecure_request_policy);

  // When the main frame navigates, it should no longer be marked as
  // upgrading insecure requests.
  EXPECT_TRUE(
      NavigateToURL(shell(), https_server.GetURL("b.com", "/title1.html")));
  EXPECT_EQ(blink::mojom::InsecureRequestPolicy::kLeaveInsecureRequestsAlone,
            root->current_replication_state().insecure_request_policy);
}

// Tests that active mixed content is blocked in an OOPIF. The test
// ignores cert errors so that an HTTPS iframe can be loaded from a site
// other than localhost (the EmbeddedTestServer serves a certificate
// that is valid for localhost).
IN_PROC_BROWSER_TEST_P(SitePerProcessIgnoreCertErrorsBrowserTest,
                       ActiveMixedContentInIframe) {
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  https_server.ServeFilesFromSourceDirectory(GetTestDataFilePath());
  SetupCrossSiteRedirector(&https_server);
  ASSERT_TRUE(https_server.Start());

  GURL iframe_url(
      https_server.GetURL("/mixed-content/basic-active-in-iframe.html"));
  EXPECT_TRUE(NavigateToURL(shell(), iframe_url));
  FrameTreeNode* root = web_contents()->GetPrimaryFrameTree().root();
  ASSERT_EQ(1U, root->child_count());
  FrameTreeNode* mixed_child = root->child_at(0)->child_at(0);
  ASSERT_TRUE(mixed_child);
  // The child iframe attempted to create a mixed iframe; this should
  // have been blocked, so the mixed iframe should still be on the initial empty
  // document.
  EXPECT_TRUE(mixed_child->is_on_initial_empty_document());
}

// Tests the console message logged in a cross-site OOPIF when a document
// navigates the OOPIF to insecure content. The message is reported on the
// iframe's current document, which is cross-origin with the initiating
// document, so its source location should not be reported.
IN_PROC_BROWSER_TEST_P(SitePerProcessIgnoreCertErrorsBrowserTest,
                       ActiveMixedContentInCrossSiteIframeConsoleMessage) {
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  https_server.ServeFilesFromSourceDirectory(GetTestDataFilePath());
  SetupCrossSiteRedirector(&https_server);
  ASSERT_TRUE(https_server.Start());

  GURL main_url(https_server.GetURL(
      "a.com", "/mixed-content/navigate-iframe-to-insecure.html?token=value"));
  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  FrameTreeNode* root = web_contents()->GetPrimaryFrameTree().root();
  ASSERT_EQ(1U, root->child_count());
  FrameTreeNode* child = root->child_at(0);
  ASSERT_NE(child->current_frame_host()->GetProcess(),
            root->current_frame_host()->GetProcess());

  WebContentsConsoleObserver console_observer(web_contents());
  console_observer.SetPattern("Mixed Content:*");
  EXPECT_TRUE(
      ExecJs(root, "navigateIframeTo('http://insecure.test/title1.html');"));
  ASSERT_TRUE(console_observer.Wait());

  ASSERT_EQ(1u, console_observer.messages().size());
  const WebContentsConsoleObserver::Message& message =
      console_observer.messages()[0];
  EXPECT_EQ(child->current_frame_host(), message.source_frame);
  EXPECT_EQ(base::ASCIIToUTF16(
                child->current_frame_host()->GetLastCommittedURL().spec()),
            message.source_id);
  EXPECT_EQ(0, message.line_no);
}

// Tests that the WebContents is notified when passive mixed content is
// displayed in an OOPIF. The test ignores cert errors so that an HTTPS
// iframe can be loaded from a site other than localhost (the
// EmbeddedTestServer serves a certificate that is valid for localhost).
// This test crashes on Windows under Dr. Memory, see https://crbug.com/600942.
#if BUILDFLAG(IS_WIN)
#define MAYBE_PassiveMixedContentInIframe DISABLED_PassiveMixedContentInIframe
#else
#define MAYBE_PassiveMixedContentInIframe PassiveMixedContentInIframe
#endif
IN_PROC_BROWSER_TEST_P(
    SitePerProcessIgnoreCertErrorsAllowMixedContentBrowserTest,
    MAYBE_PassiveMixedContentInIframe) {
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  https_server.ServeFilesFromSourceDirectory(GetTestDataFilePath());
  SetupCrossSiteRedirector(&https_server);
  ASSERT_TRUE(https_server.Start());

  WebContentsImpl* web_contents =
      static_cast<WebContentsImpl*>(shell()->web_contents());

  GURL iframe_url(
      https_server.GetURL("/mixed-content/basic-passive-in-iframe.html"));
  EXPECT_TRUE(NavigateToURL(shell(), iframe_url));
  NavigationEntry* entry = web_contents->GetController().GetVisibleEntry();
  EXPECT_TRUE(!!(entry->GetSSL().content_status &
                 SSLStatus::DISPLAYED_INSECURE_CONTENT));

  // When the subframe navigates, the WebContents should still be marked
  // as having displayed insecure content.
  GURL navigate_url(https_server.GetURL("/title1.html"));
  FrameTreeNode* root = web_contents->GetPrimaryFrameTree().root();
  EXPECT_TRUE(NavigateToURLFromRenderer(root->child_at(0), navigate_url));
  entry = web_contents->GetController().GetVisibleEntry();
  EXPECT_TRUE(!!(entry->GetSSL().content_status &
                 SSLStatus::DISPLAYED_INSECURE_CONTENT));

  // When the main frame navigates, it should no longer be marked as
  // displaying insecure content.
  EXPECT_TRUE(
      NavigateToURL(shell(), https_server.GetURL("b.com", "/title1.html")));
  entry = web_contents->GetController().GetVisibleEntry();
  EXPECT_FALSE(!!(entry->GetSSL().content_status &
                  SSLStatus::DISPLAYED_INSECURE_CONTENT));
}

INSTANTIATE_TEST_SUITE_P(
    All,
    SitePerProcessIgnoreCertErrorsAllowMixedContentBrowserTest,
    testing::ValuesIn(RenderDocumentFeatureLevelValues()));

class SitePerProcessSandboxedMixedContentBrowserTest
    : public SitePerProcessIgnoreCertErrorsBrowserTest {
 public:
  void SetUpOnMainThread() override {
    embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
        [](base::Lock* lock, std::vector<std::string>* insecure_requests,
           const net::test_server::HttpRequest& request)
            -> std::unique_ptr<net::test_server::HttpResponse> {
          if (request.relative_url.starts_with("/cors_module.js")) {
            {
              base::AutoLock auto_lock(*lock);
              insecure_requests->push_back(request.relative_url);
            }
            auto response =
                std::make_unique<net::test_server::BasicHttpResponse>();
            response->set_code(net::HTTP_OK);
            response->set_content_type("text/javascript");
            response->AddCustomHeader("Access-Control-Allow-Origin", "*");
            response->set_content("export const loaded = true;\n");
            return response;
          }
          return nullptr;
        },
        &lock_, &insecure_requests_));
    embedded_test_server()->ServeFilesFromSourceDirectory(
        GetTestDataFilePath());

    // Register HTTP handlers before SitePerProcessIgnoreCertErrorsBrowserTest
    // starts `embedded_test_server()`.
    SitePerProcessIgnoreCertErrorsBrowserTest::SetUpOnMainThread();

    embedded_https_test_server().RegisterRequestHandler(base::BindRepeating(
        [](const net::test_server::HttpRequest& request)
            -> std::unique_ptr<net::test_server::HttpResponse> {
          if (request.relative_url.starts_with("/cors_module.js")) {
            auto response =
                std::make_unique<net::test_server::BasicHttpResponse>();
            response->set_code(net::HTTP_OK);
            response->set_content_type("text/javascript");
            response->AddCustomHeader("Access-Control-Allow-Origin", "*");
            response->set_content("export const loaded = true;\n");
            return response;
          }
          if (request.relative_url == "/csp_sandbox.html") {
            auto response =
                std::make_unique<net::test_server::BasicHttpResponse>();
            response->set_code(net::HTTP_OK);
            response->set_content_type("text/html");
            response->AddCustomHeader("Content-Security-Policy",
                                      "sandbox allow-scripts");
            response->set_content("<!doctype html><body>csp sandbox</body>");
            return response;
          }
          return nullptr;
        }));
    embedded_https_test_server().ServeFilesFromSourceDirectory(
        GetTestDataFilePath());
    SetupCrossSiteRedirector(&embedded_https_test_server());
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

 protected:
  void ExpectSandboxedHttpsWorkletAndWorkerBlocked(RenderFrameHostImpl* rfh) {
    constexpr char kVerifyWorkletAndWorkerScript[] = R"(
      (async (httpUrl, httpsUrl) => {
        const sameOriginBlob = URL.createObjectURL(
            new Blob(['export const v = 1;'], {type: 'text/javascript'}));
        const mixedImportBlob = URL.createObjectURL(
            new Blob(['import "' + httpUrl + '?import";'],
                     {type: 'text/javascript'}));

        const httpsPaint = await CSS.paintWorklet.addModule(httpsUrl + '?paint')
            .then(() => 'RESOLVED', e => e.name);
        const blobPaint = await CSS.paintWorklet.addModule(sameOriginBlob)
            .then(() => 'RESOLVED', e => e.name);
        const httpPaint = await CSS.paintWorklet.addModule(httpUrl + '?paint')
            .then(() => 'RESOLVED', e => e.name);
        const importPaint = await CSS.paintWorklet.addModule(mixedImportBlob)
            .then(() => 'RESOLVED', e => e.name);

        const audioCtx = new OfflineAudioContext(1, 128, 44100);
        const httpsAudio = await audioCtx.audioWorklet
            .addModule(httpsUrl + '?audio')
            .then(() => 'RESOLVED', e => e.name);
        const blobAudio = await audioCtx.audioWorklet.addModule(sameOriginBlob)
            .then(() => 'RESOLVED', e => e.name);
        const httpAudio = await audioCtx.audioWorklet
            .addModule(httpUrl + '?audio')
            .then(() => 'RESOLVED', e => e.name);

        const workerCode = `
          self.onmessage = async (e) => {
            const httpsFetch = await fetch(e.data.httpsUrl + '?worker')
                .then(() => 'RESOLVED', () => 'BLOCKED');
            const blobFetch = await fetch(e.data.sameOriginBlob)
                .then(() => 'RESOLVED', () => 'BLOCKED');
            const httpFetch = await fetch(e.data.httpUrl + '?worker')
                .then(() => 'RESOLVED', () => 'BLOCKED');
            postMessage({httpsFetch, blobFetch, httpFetch});
          };
        `;
        const workerUrl = URL.createObjectURL(
            new Blob([workerCode], {type: 'text/javascript'}));
        const worker = new Worker(workerUrl);
        const workerRes = await new Promise(resolve => {
          worker.onmessage = ev => resolve(ev.data);
          worker.postMessage({httpUrl, httpsUrl, sameOriginBlob});
        });

        return JSON.stringify({
          origin: self.origin,
          isSecureContext: self.isSecureContext,
          httpsPaint,
          blobPaint,
          httpPaint,
          importPaint,
          httpsAudio,
          blobAudio,
          httpAudio,
          workerHttps: workerRes.httpsFetch,
          workerBlob: workerRes.blobFetch,
          workerHttp: workerRes.httpFetch,
        });
      })($1, $2);
    )";

    constexpr char kExpectedSandboxedHttpsResult[] =
        R"({"origin":"null","isSecureContext":true,)"
        R"("httpsPaint":"RESOLVED","blobPaint":"RESOLVED",)"
        R"("httpPaint":"AbortError","importPaint":"AbortError",)"
        R"("httpsAudio":"RESOLVED","blobAudio":"RESOLVED",)"
        R"("httpAudio":"AbortError",)"
        R"("workerHttps":"RESOLVED","workerBlob":"RESOLVED",)"
        R"("workerHttp":"BLOCKED"})";

    EXPECT_EQ(kExpectedSandboxedHttpsResult,
              EvalJs(rfh, JsReplace(kVerifyWorkletAndWorkerScript,
                                    HttpModuleUrl(), HttpsModuleUrl())));
  }

  void AppendSandboxedChildIframe(FrameTreeNode* root,
                                  const GURL& child_url,
                                  RenderFrameHostImpl** out_rfh) {
    ASSERT_TRUE(ExecJs(root, JsReplace(R"(
      new Promise(resolve => {
        const f = document.createElement('iframe');
        f.sandbox = 'allow-scripts';
        f.src = $1;
        f.onload = resolve;
        document.body.appendChild(f);
      });
    )",
                                       child_url)));
    ASSERT_EQ(1u, root->child_count());
    RenderFrameHostImpl* child_rfh = root->child_at(0)->current_frame_host();
    ASSERT_TRUE(child_rfh->GetLastCommittedOrigin().opaque());
    *out_rfh = child_rfh;
  }

  GURL HttpModuleUrl() const {
    return embedded_test_server()->GetURL("c.com", "/cors_module.js");
  }
  GURL HttpsModuleUrl() const {
    return embedded_https_test_server().GetURL("c.com", "/cors_module.js");
  }

  void ExpectNoInsecureRequestsSent() {
    base::AutoLock auto_lock(lock_);
    EXPECT_TRUE(insecure_requests_.empty());
  }

  base::Lock lock_;
  std::vector<std::string> insecure_requests_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         SitePerProcessSandboxedMixedContentBrowserTest,
                         testing::ValuesIn(RenderDocumentFeatureLevelValues()));

IN_PROC_BROWSER_TEST_P(SitePerProcessSandboxedMixedContentBrowserTest,
                       WorkletAndWorkerMixedContentInSandboxedHttpsIframe) {
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_https_test_server().GetURL("a.com", "/title1.html")));
  RenderFrameHostImpl* sandboxed_rfh = nullptr;
  ASSERT_NO_FATAL_FAILURE(AppendSandboxedChildIframe(
      web_contents()->GetPrimaryFrameTree().root(),
      embedded_https_test_server().GetURL("b.com", "/title1.html"),
      &sandboxed_rfh));

  ExpectSandboxedHttpsWorkletAndWorkerBlocked(sandboxed_rfh);
  ExpectNoInsecureRequestsSent();
}

IN_PROC_BROWSER_TEST_P(
    SitePerProcessSandboxedMixedContentBrowserTest,
    WorkletAndWorkerMixedContentInCspSandboxedHttpsDocument) {
  ASSERT_TRUE(NavigateToURL(shell(), embedded_https_test_server().GetURL(
                                         "a.com", "/csp_sandbox.html")));
  RenderFrameHostImpl* main_rfh = web_contents()->GetPrimaryMainFrame();
  ASSERT_TRUE(main_rfh->GetLastCommittedOrigin().opaque());

  ExpectSandboxedHttpsWorkletAndWorkerBlocked(main_rfh);
  ExpectNoInsecureRequestsSent();
}

IN_PROC_BROWSER_TEST_P(
    SitePerProcessSandboxedMixedContentBrowserTest,
    WorkletAndWorkerMixedContentWithAllowRunningInsecureContent) {
  ASSERT_TRUE(NavigateToURL(shell(), embedded_https_test_server().GetURL(
                                         "a.com", "/csp_sandbox.html")));
  RenderFrameHostImpl* main_rfh = web_contents()->GetPrimaryMainFrame();
  ASSERT_TRUE(main_rfh->GetLastCommittedOrigin().opaque());

  base::UserActionTester action_tester;
  blink::web_pref::WebPreferences prefs =
      web_contents()->GetOrCreateWebPreferences();
  prefs.allow_running_insecure_content = true;
  web_contents()->SetWebPreferences(prefs);

  // Worklets still block mixed content unconditionally.
  EXPECT_EQ(
      "AbortError",
      EvalJs(
          main_rfh,
          JsReplace("CSS.paintWorklet.addModule($1).then(() => 'RESOLVED', "
                    "e => e.name)",
                    HttpModuleUrl().Resolve("/cors_module.js?paint_allow"))));
  EXPECT_EQ(0, action_tester.GetActionCount("SSL.RanInsecureContent"));

  // Dedicated workers notify the browser process via OnDidRunInsecureContent
  // without triggering a bad IPC message.
  base::RunLoop ran_insecure_loop;
  base::ActionCallback action_callback = base::BindRepeating(
      [](base::RunLoop* loop, const std::string& action, base::TimeTicks) {
        if (action == "SSL.RanInsecureContent") {
          loop->Quit();
        }
      },
      &ran_insecure_loop);
  base::AddActionCallback(action_callback);
  EXPECT_EQ("RESOLVED",
            EvalJs(main_rfh, JsReplace(R"(
               (async (httpUrl) => {
                 const workerUrl = URL.createObjectURL(new Blob([
                   'fetch("' + httpUrl + '").then(' +
                   '() => postMessage("RESOLVED"), ' +
                   '() => postMessage("BLOCKED"));'
                 ], {type: 'text/javascript'}));
                 const w = new Worker(workerUrl);
                 return await new Promise(r => w.onmessage = e => r(e.data));
               })($1);
             )",
                                       HttpModuleUrl().Resolve(
                                           "/cors_module.js?worker_allow"))));
  ran_insecure_loop.Run();
  base::RemoveActionCallback(action_callback);
  EXPECT_EQ(1, action_tester.GetActionCount("SSL.RanInsecureContent"));
}

IN_PROC_BROWSER_TEST_P(SitePerProcessSandboxedMixedContentBrowserTest,
                       WorkerHttpFetchInSandboxedHttpIframe) {
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("a.com", "/title1.html")));
  RenderFrameHostImpl* sandboxed_http_rfh = nullptr;
  ASSERT_NO_FATAL_FAILURE(AppendSandboxedChildIframe(
      web_contents()->GetPrimaryFrameTree().root(),
      embedded_test_server()->GetURL("b.com", "/title1.html"),
      &sandboxed_http_rfh));

  EXPECT_EQ(
      "RESOLVED",
      EvalJs(sandboxed_http_rfh,
             JsReplace(R"(
               (async (httpUrl) => {
                 const workerUrl = URL.createObjectURL(new Blob([
                   'fetch("' + httpUrl + '").then(' +
                   '() => postMessage("RESOLVED"), ' +
                   '() => postMessage("BLOCKED"));'
                 ], {type: 'text/javascript'}));
                 const w = new Worker(workerUrl);
                 return await new Promise(r => w.onmessage = e => r(e.data));
               })($1);
             )",
                       HttpModuleUrl().Resolve("/cors_module.js?http_frame"))));
}

}  // namespace content
