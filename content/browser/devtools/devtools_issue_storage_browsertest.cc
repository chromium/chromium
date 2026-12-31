// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/strings/stringprintf.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "content/browser/devtools/devtools_instrumentation.h"
#include "content/browser/devtools/protocol/audits.h"
#include "content/browser/devtools/protocol/devtools_protocol_test_support.h"
#include "content/browser/devtools/render_frame_devtools_agent_host.h"
#include "content/browser/renderer_host/frame_tree_node.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/public/browser/devtools_agent_host.h"
#include "content/public/browser/devtools_agent_host_client.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_base.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_browser_test.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/public/test/prerender_test_util.h"
#include "content/public/test/test_utils.h"
#include "content/shell/browser/shell.h"
#include "content/test/content_browser_test_utils_internal.h"
#include "net/dns/mock_host_resolver.h"
#include "third_party/blink/public/mojom/devtools/inspector_issue.mojom.h"
#include "third_party/inspector_protocol/crdtp/protocol_core.h"

namespace content {

class DevToolsIssueStorageBrowserTest : public DevToolsProtocolTest {
 public:
  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    SetupCrossSiteRedirector(embedded_test_server());
  }

 protected:
  WebContentsImpl* web_contents() {
    return static_cast<WebContentsImpl*>(shell()->web_contents());
  }

  RenderFrameHostImpl* main_frame_host() {
    return web_contents()->GetPrimaryFrameTree().GetMainFrame();
  }

  void WaitForDummyIssueNotification() {
    base::DictValue notification =
        WaitForNotification("Audits.issueAdded", true);
    EXPECT_EQ(*notification.FindStringByDottedPath("issue.code"),
              protocol::Audits::InspectorIssueCodeEnum::CookieIssue);
  }
};

namespace {

void ReportDummyIssue(RenderFrameHostImpl* rfh) {
  auto issueDetails = protocol::Audits::InspectorIssueDetails::Create();
  auto inspector_issue =
      protocol::Audits::InspectorIssue::Create()
          .SetCode(protocol::Audits::InspectorIssueCodeEnum::CookieIssue)
          .SetDetails(issueDetails.Build())
          .Build();
  devtools_instrumentation::ReportBrowserInitiatedIssue(
      rfh, std::move(inspector_issue));
}

void ReportWebInstallIssue(RenderFrameHostImpl* rfh,
                           const GURL& manifest_url,
                           blink::mojom::WebInstallIssueReason reason) {
  auto details = blink::mojom::InspectorIssueDetails::New();
  details->web_install_issue_details =
      blink::mojom::WebInstallIssueDetails::New(manifest_url, reason);
  auto issue_info = blink::mojom::InspectorIssueInfo::New(
      blink::mojom::InspectorIssueCode::kWebInstallIssue, std::move(details));
  rfh->ReportInspectorIssue(std::move(issue_info));
}

void ReportWebMCPToolRejectionIssue(
    RenderFrameHostImpl* rfh,
    blink::mojom::WebMCPToolRejectionReason reason,
    std::vector<std::string> tool_names) {
  auto details = blink::mojom::InspectorIssueDetails::New();
  details->web_mcp_tool_rejection_issue_details =
      blink::mojom::WebMCPToolRejectionIssueDetails::New(reason,
                                                         std::move(tool_names));
  auto issue_info = blink::mojom::InspectorIssueInfo::New(
      blink::mojom::InspectorIssueCode::kWebMCPToolRejectionIssue,
      std::move(details));
  rfh->ReportInspectorIssue(std::move(issue_info));
}

}  // namespace

IN_PROC_BROWSER_TEST_F(DevToolsIssueStorageBrowserTest,
                       DevToolsReceivesBrowserIssues) {
  EXPECT_TRUE(NavigateToURL(shell(), GURL("about:blank")));
  // Report an empty SameSite cookie issue.
  ReportDummyIssue(main_frame_host());
  Attach();
  SendCommandSync("Audits.enable");
  // Verify we have received the SameSite issue.
  WaitForDummyIssueNotification();
}

IN_PROC_BROWSER_TEST_F(DevToolsIssueStorageBrowserTest,
                       DevToolsReceivesBrowserIssuesWhileAttached) {
  EXPECT_TRUE(NavigateToURL(shell(), GURL("about:blank")));
  Attach();
  SendCommandSync("Audits.enable");
  // Report an empty SameSite cookie issue.
  ReportDummyIssue(main_frame_host());
  // Verify we have received the SameSite issue.
  WaitForDummyIssueNotification();
}

IN_PROC_BROWSER_TEST_F(DevToolsIssueStorageBrowserTest,
                       ReplaysNewestCookieIssuesInOrder) {
  ASSERT_TRUE(NavigateToURL(shell(), GURL("about:blank")));

  namespace audits = protocol::Audits;
  constexpr char kCookieUrl[] = "https://third-party.example/resource";
  auto warnings = std::make_unique<protocol::Array<protocol::String>>();
  warnings->push_back(audits::CookieWarningReasonEnum::WarnThirdPartyPhaseout);
  auto cookie_details =
      audits::CookieIssueDetails::Create()
          .SetCookieExclusionReasons(
              std::make_unique<protocol::Array<protocol::String>>())
          .SetCookieWarningReasons(std::move(warnings))
          .SetOperation(audits::CookieOperationEnum::ReadCookie)
          .SetCookieUrl(kCookieUrl)
          .SetSiteForCookies("https://example.com/")
          .SetRequest(audits::AffectedRequest::Create()
                          .SetRequestId("1234.1")
                          .SetUrl(kCookieUrl)
                          .Build())
          .SetCookie(audits::AffectedCookie::Create()
                         .SetName("session")
                         .SetDomain("third-party.example")
                         .SetPath("/")
                         .Build())
          .Build();
  auto issue =
      audits::InspectorIssue::Create()
          .SetCode(audits::InspectorIssueCodeEnum::CookieIssue)
          .SetDetails(audits::InspectorIssueDetails::Create()
                          .SetCookieIssueDetails(std::move(cookie_details))
                          .Build())
          .Build();
  base::DictValue expected;
  ASSERT_TRUE(crdtp::ConvertProtocolValue(*issue, &expected));

  constexpr int kRetainedIssueCount = 1000;
  for (int i = 0; i <= kRetainedIssueCount; ++i) {
    auto reported_issue = issue->Clone();
    reported_issue->SetIssueId(base::StringPrintf("%032d", i));
    devtools_instrumentation::ReportBrowserInitiatedIssue(
        main_frame_host(), std::move(reported_issue));
  }

  Attach();
  SendCommandSync("Audits.enable");
  for (int i = 1; i <= kRetainedIssueCount; ++i) {
    SCOPED_TRACE(i);
    ASSERT_TRUE(HasExistingNotification("Audits.issueAdded"));
    base::DictValue notification =
        WaitForNotification("Audits.issueAdded", true);
    const base::DictValue* replayed = notification.FindDict("issue");
    ASSERT_TRUE(replayed);
    expected.Set("issueId", base::StringPrintf("%032d", i));
    EXPECT_EQ(expected, *replayed);
  }
  EXPECT_FALSE(HasExistingNotification("Audits.issueAdded"));
}

IN_PROC_BROWSER_TEST_F(DevToolsIssueStorageBrowserTest,
                       DevToolsReceivesWebInstallIssueDetails) {
  EXPECT_TRUE(NavigateToURL(shell(), GURL("about:blank")));
  Attach();
  SendCommandSync("Audits.enable");

  const GURL manifest_url("https://example.com/manifest.json");
  ReportWebInstallIssue(
      main_frame_host(), manifest_url,
      blink::mojom::WebInstallIssueReason::kManifestMissingId);

  base::DictValue notification = WaitForNotification("Audits.issueAdded", true);
  EXPECT_EQ(*notification.FindStringByDottedPath("issue.code"),
            protocol::Audits::InspectorIssueCodeEnum::WebInstallIssue);
  EXPECT_EQ(*notification.FindStringByDottedPath(
                "issue.details.webInstallIssueDetails.manifestUrl"),
            manifest_url.spec());
  EXPECT_EQ(*notification.FindStringByDottedPath(
                "issue.details.webInstallIssueDetails.reason"),
            protocol::Audits::WebInstallIssueReasonEnum::ManifestMissingId);
}

class WebInstallIssueStorageBrowserTest
    : public DevToolsIssueStorageBrowserTest,
      public testing::WithParamInterface<bool> {};

IN_PROC_BROWSER_TEST_P(WebInstallIssueStorageBrowserTest,
                       ReceivesManifestFailureDetails) {
  ASSERT_TRUE(NavigateToURL(shell(), GURL("about:blank")));
  const bool report_before_attach = GetParam();
  if (!report_before_attach) {
    Attach();
    SendCommandSync("Audits.enable");
  }

  const struct {
    blink::mojom::WebInstallIssueReason reason;
    const char* protocol_reason;
  } cases[] = {
      {blink::mojom::WebInstallIssueReason::kManifestNetworkError,
       protocol::Audits::WebInstallIssueReasonEnum::ManifestNetworkError},
      {blink::mojom::WebInstallIssueReason::kManifestParsingError,
       protocol::Audits::WebInstallIssueReasonEnum::ManifestParsingError},
      {blink::mojom::WebInstallIssueReason::kManifestInvalidContentType,
       protocol::Audits::WebInstallIssueReasonEnum::ManifestInvalidContentType},
      {blink::mojom::WebInstallIssueReason::kManifestRedirectNotAllowed,
       protocol::Audits::WebInstallIssueReasonEnum::ManifestRedirectNotAllowed},
  };
  const GURL manifest_url("https://example.com/manifest.json");
  for (const auto& test_case : cases) {
    ReportWebInstallIssue(main_frame_host(), manifest_url, test_case.reason);
  }
  if (report_before_attach) {
    Attach();
    SendCommandSync("Audits.enable");
  }
  for (const auto& test_case : cases) {
    SCOPED_TRACE(test_case.protocol_reason);
    base::DictValue notification =
        WaitForNotification("Audits.issueAdded", true);
    EXPECT_EQ(notification.FindStrByDottedPath("issue.code"),
              protocol::Audits::InspectorIssueCodeEnum::WebInstallIssue);
    EXPECT_EQ(notification.FindStrByDottedPath(
                  "issue.details.webInstallIssueDetails.manifestUrl"),
              manifest_url.spec());
    EXPECT_EQ(notification.FindStrByDottedPath(
                  "issue.details.webInstallIssueDetails.reason"),
              test_case.protocol_reason);
  }
}

INSTANTIATE_TEST_SUITE_P(All,
                         WebInstallIssueStorageBrowserTest,
                         testing::Bool());

IN_PROC_BROWSER_TEST_F(DevToolsIssueStorageBrowserTest,
                       DevToolsReceivesWebMCPToolRejectionIssueDetails) {
  EXPECT_TRUE(NavigateToURL(shell(), GURL("about:blank")));
  Attach();
  SendCommandSync("Audits.enable");

  const struct {
    blink::mojom::WebMCPToolRejectionReason mojom_reason;
    const char* protocol_reason;
  } kTestCases[] = {
      {blink::mojom::WebMCPToolRejectionReason::kUnspecified,
       protocol::Audits::WebMCPToolRejectionReasonEnum::Unspecified},
      {blink::mojom::WebMCPToolRejectionReason::kSecurity,
       protocol::Audits::WebMCPToolRejectionReasonEnum::Security},
      {blink::mojom::WebMCPToolRejectionReason::kThrottling,
       protocol::Audits::WebMCPToolRejectionReasonEnum::Throttling},
      {blink::mojom::WebMCPToolRejectionReason::kQuality,
       protocol::Audits::WebMCPToolRejectionReasonEnum::Quality},
      {blink::mojom::WebMCPToolRejectionReason::kScanPending,
       protocol::Audits::WebMCPToolRejectionReasonEnum::ScanPending},
  };

  for (const auto& test_case : kTestCases) {
    ReportWebMCPToolRejectionIssue(main_frame_host(), test_case.mojom_reason,
                                   {"bookFlight", "cancelOrder"});

    base::DictValue notification =
        WaitForNotification("Audits.issueAdded", true);
    EXPECT_EQ(
        notification.FindStrByDottedPath("issue.code"),
        protocol::Audits::InspectorIssueCodeEnum::WebMCPToolRejectionIssue);
    EXPECT_EQ(notification.FindStrByDottedPath(
                  "issue.details.webMCPToolRejectionIssueDetails.reason"),
              test_case.protocol_reason);
    EXPECT_EQ(notification.FindStrByDottedPath(
                  "issue.details.webMCPToolRejectionIssueDetails.frameId"),
              main_frame_host()->devtools_frame_token().ToString());
    const base::ListValue* tool_names = notification.FindListByDottedPath(
        "issue.details.webMCPToolRejectionIssueDetails.toolNames");
    ASSERT_TRUE(tool_names);
    EXPECT_EQ(*tool_names,
              base::ListValue().Append("bookFlight").Append("cancelOrder"));
  }
}

IN_PROC_BROWSER_TEST_F(DevToolsIssueStorageBrowserTest,
                       DeleteSubframeWithIssue) {
  // 1) Navigate to a page with an OOP iframe.
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url =
      embedded_test_server()->GetURL("/devtools/page-with-oopif.html");
  EXPECT_TRUE(NavigateToURL(shell(), test_url));

  // 2) Report an empty SameSite cookie issue in the iframe.
  RenderFrameHostImpl* main_frame = main_frame_host();
  EXPECT_EQ(main_frame->child_count(), static_cast<unsigned>(1));
  RenderFrameHostImpl* iframe = main_frame->child_at(0)->current_frame_host();
  EXPECT_FALSE(iframe->is_main_frame());

  ReportDummyIssue(iframe);

  // 3) Delete the iframe from the page. This should cause the issue to be
  // re-assigned
  //    to the root frame.
  main_frame->RemoveChild(iframe->frame_tree_node());

  // 4) Open DevTools and enable Audits domain.
  Attach();
  SendCommandSync("Audits.enable");

  // 5) Verify we have received the SameSite issue on the main target.
  WaitForDummyIssueNotification();
}

IN_PROC_BROWSER_TEST_F(DevToolsIssueStorageBrowserTest,
                       MainFrameNavigationClearsIssues) {
  // 1) Navigate to about:blank.
  EXPECT_TRUE(NavigateToURL(shell(), GURL("about:blank")));

  // 2) Report an empty SameSite cookie issue.
  ReportDummyIssue(main_frame_host());

  // 3) Navigate to /devtools/navigation.html
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url = embedded_test_server()->GetURL("/devtools/navigation.html");
  EXPECT_TRUE(NavigateToURL(shell(), test_url));

  // 4) Open DevTools and enable Audits domain.
  Attach();
  SendCommandSync("Audits.enable");

  // 5) Verify that we haven't received any notifications.
  ASSERT_FALSE(HasExistingNotification());
}

IN_PROC_BROWSER_TEST_F(DevToolsIssueStorageBrowserTest,
                       IssueForSkippableNavigationEntry_MainFrame) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL non_skippable_url(
      embedded_test_server()->GetURL("a.com", "/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), non_skippable_url));

  GURL skippable_url(embedded_test_server()->GetURL("b.com", "/title2.html"));
  EXPECT_TRUE(NavigateToURL(shell(), skippable_url));

  // Navigate to a new document from the renderer without a user gesture.
  GURL redirected_url(embedded_test_server()->GetURL("c.com", "/title3.html"));
  EXPECT_TRUE(
      NavigateToURLFromRendererWithoutUserGesture(shell(), redirected_url));

  // Open DevTools and enable Audits domain.
  Attach();
  SendCommandSync("Audits.enable");

  // Verify that we have received the notification for issue.
  base::DictValue notification = WaitForNotification("Audits.issueAdded", true);

  EXPECT_EQ(*notification.FindStringByDottedPath("issue.code"),
            protocol::Audits::InspectorIssueCodeEnum::GenericIssue);

  EXPECT_EQ(*notification.FindStringByDottedPath(
                "issue.details.genericIssueDetails.errorType"),
            protocol::Audits::GenericIssueErrorTypeEnum::
                NavigationEntryMarkedSkippable);

  EXPECT_THAT(*notification.FindStringByDottedPath(
                  "issue.details.genericIssueDetails.request.url"),
              testing::HasSubstr("/title2.html"));
}

IN_PROC_BROWSER_TEST_F(DevToolsIssueStorageBrowserTest,
                       IssueForSkippableNavigationEntry_SubFrame) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL page_with_iframe_url =
      embedded_test_server()->GetURL("/devtools/page-with-oopif.html");
  EXPECT_TRUE(NavigateToURL(shell(), page_with_iframe_url));

  RenderFrameHostImpl* main_frame = main_frame_host();

  // This navigation is renderer-initiated, so the previous entry
  // ('/devtools/page-with-oopif.html' which has 'title1.html' in iframe) should
  // be marked skippable. An issue should be reported for this.
  GURL next_url(embedded_test_server()->GetURL("bar.com", "/title2.html"));

  EXPECT_TRUE(NavigateToURLFromRendererWithoutUserGesture(
      main_frame->child_at(0)->current_frame_host(), next_url));
  EXPECT_TRUE(WaitForLoadStop(shell()->web_contents()));

  RenderFrameHost* child_frame = main_frame->child_at(0)->current_frame_host();
  EXPECT_TRUE(child_frame);

  // Verify that both main and child frame point to their designated url
  EXPECT_EQ(child_frame->GetLastCommittedURL(), next_url);
  EXPECT_EQ(main_frame->GetLastCommittedURL(), page_with_iframe_url);

  // Open DevTools in the child frame and enable Audits domain.
  AttachToFrameTreeHost(child_frame);
  SendCommandSync("Audits.enable");

  // Verify that we have received the notification for the issue.
  // The issue should be about the navigation to 'title1.html' in the iframe
  // being skippable.
  base::DictValue notification = WaitForNotification("Audits.issueAdded", true);

  EXPECT_EQ(*notification.FindStringByDottedPath("issue.code"),
            protocol::Audits::InspectorIssueCodeEnum::GenericIssue);

  EXPECT_EQ(*notification.FindStringByDottedPath(
                "issue.details.genericIssueDetails.errorType"),
            protocol::Audits::GenericIssueErrorTypeEnum::
                NavigationEntryMarkedSkippable);

  EXPECT_THAT(*notification.FindStringByDottedPath(
                  "issue.details.genericIssueDetails.request.url"),
              testing::HasSubstr("/title1.html"));
}

class DevToolsIssueStorageWithBackForwardCacheBrowserTest
    : public DevToolsIssueStorageBrowserTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    // Enable BackForwardCache, omitting this feature results in a crash.
    feature_list_.InitWithFeaturesAndParameters(
        GetDefaultEnabledBackForwardCacheFeaturesForTesting(),
        GetDefaultDisabledBackForwardCacheFeaturesForTesting());
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(DevToolsIssueStorageWithBackForwardCacheBrowserTest,
                       BackForwardCacheGoBack) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url_a(embedded_test_server()->GetURL("a.com", "/title1.html"));
  GURL url_b(embedded_test_server()->GetURL("b.com", "/title1.html"));

  // 1) Navigate to A.
  EXPECT_TRUE(NavigateToURL(shell(), url_a));
  RenderFrameHostImpl* rfh_a = main_frame_host();
  RenderFrameDeletedObserver rfh_a_deleted(rfh_a);

  // 2) Report an empty SameSite cookie issue.
  ReportDummyIssue(rfh_a);

  // 3) Navigate to B.
  //    The previous test verifies that the issue storage is cleared at
  //    this point.
  EXPECT_TRUE(NavigateToURL(shell(), url_b));
  EXPECT_TRUE(rfh_a->IsInBackForwardCache());

  // 4) Go back to A and expect that it is restored from the back-forward cache.
  web_contents()->GetController().GoBack();
  EXPECT_TRUE(WaitForLoadStop(shell()->web_contents()));
  EXPECT_FALSE(rfh_a_deleted.deleted());
  EXPECT_EQ(main_frame_host(), rfh_a);

  // 5) Open DevTools and enable Audits domain.
  Attach();
  SendCommandSync("Audits.enable");

  // 6) Verify we have received the SameSite issue on the main target.
  WaitForDummyIssueNotification();
}

class DevToolsIssueStorageWithPrerenderBrowserTest
    : public DevToolsIssueStorageBrowserTest {
 public:
  DevToolsIssueStorageWithPrerenderBrowserTest()
      : prerender_test_helper_(base::BindRepeating(
            &DevToolsIssueStorageWithPrerenderBrowserTest::GetWebContents,
            base::Unretained(this))) {}

  void SetUp() override {
    prerender_test_helper().RegisterServerRequestMonitor(
        embedded_test_server());
    DevToolsIssueStorageBrowserTest::SetUp();
  }

  test::PrerenderTestHelper& prerender_test_helper() {
    return prerender_test_helper_;
  }

 private:
  WebContents* GetWebContents() { return web_contents(); }
  test::PrerenderTestHelper prerender_test_helper_;
};

IN_PROC_BROWSER_TEST_F(DevToolsIssueStorageWithPrerenderBrowserTest,
                       IssueWhilePrerendering) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL main_url(embedded_test_server()->GetURL("/empty.html"));
  GURL prerender_url(embedded_test_server()->GetURL("/title1.html"));

  // 1) Navigate to |main_url|.
  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  // 2) Prerender |prerender_url|.
  PrerenderHostId host_id = prerender_test_helper().AddPrerender(prerender_url);
  RenderFrameHostImpl* prerender_rfh = static_cast<RenderFrameHostImpl*>(
      prerender_test_helper().GetPrerenderedMainFrameHost(host_id));

  // 3) Report an empty SameSite cookie issue in prerendering page.
  ReportDummyIssue(prerender_rfh);

  // 4) Activate prerendering page.
  prerender_test_helper().NavigatePrimaryPage(prerender_url);

  // 5) Open DevTools and enable Audits domain.
  Attach();
  SendCommandSync("Audits.enable");

  // 6) Verify we have received the SameSite issue on the main target.
  WaitForDummyIssueNotification();
}

}  // namespace content
