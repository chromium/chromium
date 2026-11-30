// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Tests of which sites TTC tools may act on or navigate to, e.g. per the actor
// safety lists, enterprise policy or navigation gating.

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/enterprise_policy_checker.h"
#include "chrome/browser/actor/tools/get_screenshot_tool_request.h"
#include "chrome/browser/actor/tools/open_url_tool_request.h"
#include "chrome/browser/ttc/core/session_controller.h"
#include "chrome/browser/ttc/core/test_utils.h"
#include "chrome/browser/ttc/core/ttc_core_browser_test_base.h"
#include "chrome/browser/ttc/core/ttc_keyed_service.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/safety_list_manager.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/ttc/app/public/tool_types.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace ttc {

namespace {

class TtcSitePolicyBrowserTest : public TtcCoreBrowserTestBase {
 public:
  TtcSitePolicyBrowserTest() = default;
  ~TtcSitePolicyBrowserTest() override = default;

  // TtcCoreBrowserTestBase:
  void SetUpOnMainThread() override {
    TtcCoreBrowserTestBase::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    // For actor test pages such as /actor/blank.html.
    embedded_https_test_server().ServeFilesFromSourceDirectory(
        "components/test/data");
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

  void TearDownOnMainThread() override {
    actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(),
                                    "{}");
    TtcCoreBrowserTestBase::TearDownOnMainThread();
  }
};

IN_PROC_BROWSER_TEST_F(TtcSitePolicyBrowserTest, GetScreenshotDisallowedUrl) {
  ttc_service().StartSession();
  auto* session_controller = ttc_service().session_controller();
  ASSERT_TRUE(session_controller);

  ASSERT_TRUE(content::NavigateToURL(web_contents(), GURL("chrome://version")));

  base::test::TestFuture<ToolResponse> future;
  ToolRequest tool_request;
  tool_request.name =
      std::string(actor::GetScreenshotToolRequest::kModelFacingName);
  ProcessToolCall(session_controller, std::move(tool_request),
                  future.GetCallback());

  ToolResponse response = future.Take();
  EXPECT_TOOL_ERROR(response,
                    actor::mojom::ActionResultCode::kActionsBlockedForScheme);
}

IN_PROC_BROWSER_TEST_F(TtcSitePolicyBrowserTest,
                       GetScreenshotBlockedBySafetyList) {
  actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(), R"({
    "navigation_blocked": [
      { "from": "*", "to": "[*.]blocked.example.com" }
    ]
  })");

  ttc_service().StartSession();
  auto* session_controller = ttc_service().session_controller();
  ASSERT_TRUE(session_controller);

  ASSERT_TRUE(content::NavigateToURL(
      web_contents(), embedded_https_test_server().GetURL("blocked.example.com",
                                                          "/title1.html")));

  base::test::TestFuture<ToolResponse> future;
  ToolRequest tool_request;
  tool_request.name =
      std::string(actor::GetScreenshotToolRequest::kModelFacingName);
  ProcessToolCall(session_controller, std::move(tool_request),
                  future.GetCallback());

  ToolResponse response = future.Take();
  EXPECT_TOOL_ERROR(response,
                    actor::mojom::ActionResultCode::kActionsBlockedForSiteRisk);
}

IN_PROC_BROWSER_TEST_F(TtcSitePolicyBrowserTest,
                       GetScreenshotBlockedByEnterprisePolicy) {
  ttc_service().SetEnterprisePolicyCheckerForTesting(
      std::make_unique<actor::MockPolicyChecker>(
          actor::EnterprisePolicyChecker::UrlBlockReason::kExplicitlyBlocked));
  const GURL blocked_url = embedded_https_test_server().GetURL(
      "blocked.example.com", "/title1.html");

  ttc_service().StartSession();
  auto* session_controller = ttc_service().session_controller();
  ASSERT_TRUE(session_controller);

  ASSERT_TRUE(content::NavigateToURL(web_contents(), blocked_url));

  base::test::TestFuture<ToolResponse> future;
  ToolRequest tool_request;
  tool_request.name =
      std::string(actor::GetScreenshotToolRequest::kModelFacingName);
  ProcessToolCall(session_controller, std::move(tool_request),
                  future.GetCallback());

  ToolResponse response = future.Take();
  EXPECT_TOOL_ERROR(
      response,
      actor::mojom::ActionResultCode::kActionsBlockedByEnterprisePolicy);
}

IN_PROC_BROWSER_TEST_F(TtcSitePolicyBrowserTest,
                       OpenUrlBlockedByEnterprisePolicy) {
  const GURL start_url =
      embedded_https_test_server().GetURL("example.com", "/title1.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));

  ttc_service().SetEnterprisePolicyCheckerForTesting(
      std::make_unique<actor::MockPolicyChecker>(
          actor::EnterprisePolicyChecker::UrlBlockReason::kExplicitlyBlocked));
  const GURL blocked_url = embedded_https_test_server().GetURL(
      "blocked.example.com", "/title2.html");

  ttc_service().StartSession();
  auto* session_controller = ttc_service().session_controller();
  ASSERT_TRUE(session_controller);

  base::test::TestFuture<ToolResponse> future;
  ToolRequest tool_request;
  tool_request.name = std::string(actor::OpenUrlToolRequest::kModelFacingName);
  tool_request.arguments.Set(actor::OpenUrlToolRequest::kUrlParam,
                             blocked_url.spec());
  tool_request.arguments.Set(actor::OpenUrlToolRequest::kNewTabParam, false);
  ProcessToolCall(session_controller, std::move(tool_request),
                  future.GetCallback());

  ToolResponse response = future.Take();
  EXPECT_TOOL_ERROR(
      response,
      actor::mojom::ActionResultCode::kActionsBlockedByEnterprisePolicy);
  EXPECT_EQ(web_contents()->GetLastCommittedURL(), start_url);
}

// Runs with navigation gating confirming navigations to new origins, which is
// the default.
class TtcSitePolicyNavigationGatingBrowserTest
    : public TtcSitePolicyBrowserTest {
 public:
  TtcSitePolicyNavigationGatingBrowserTest() {
    scoped_feature_list_.InitAndEnableFeatureWithParameters(
        actor::kGlicCrossOriginNavigationGating,
        {{"confirm_navigation_to_new_origins", "true"}});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Ensures that clicking a link to an origin the task hasn't visited, such as a
// search result, navigates to it rather than being blocked by navigation
// gating.
IN_PROC_BROWSER_TEST_F(TtcSitePolicyNavigationGatingBrowserTest,
                       ClickElementNavigatesToNewOrigin) {
  ttc_service().StartSession();
  auto* session_controller = ttc_service().session_controller();
  ASSERT_TRUE(session_controller);

  const GURL start_url =
      embedded_https_test_server().GetURL("example.com", "/actor/link.html");
  const GURL new_origin_url =
      embedded_https_test_server().GetURL("foo.com", "/actor/blank.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));
  ASSERT_TRUE(content::ExecJs(
      web_contents(), content::JsReplace("setLink($1);", new_origin_url)));

  std::optional<int> link_id =
      content::GetDOMNodeId(*web_contents()->GetPrimaryMainFrame(), "#link");
  ASSERT_TRUE(link_id);
  std::string document_id =
      optimization_guide::DocumentIdentifierUserData::
          GetOrCreateForCurrentDocument(web_contents()->GetPrimaryMainFrame())
              ->serialized_token();

  base::test::TestFuture<ToolResponse> future;
  ToolRequest tool_request;
  tool_request.name = "click_element";
  tool_request.arguments.Set("node_id", base::DictValue()
                                            .Set("document_id", document_id)
                                            .Set("dom_node_id", *link_id));

  content::TestNavigationObserver navigation_observer(new_origin_url);
  navigation_observer.WatchExistingWebContents();

  ProcessToolCall(session_controller, std::move(tool_request),
                  future.GetCallback());
  ASSERT_TRUE(future.Take().Ok());

  // Wait for the navigation to finish (the click tool doesn't for TTC).
  navigation_observer.Wait();
  EXPECT_TRUE(navigation_observer.last_navigation_succeeded());
  EXPECT_EQ(web_contents()->GetLastCommittedURL(), new_origin_url);
}

// Ensures that `open_url` follows a redirect to an origin other than the one
// it was asked to open (e.g. https://google.com -> https://www.google.com).
// `open_url` implicitly grants the origin of its URL, but not the origin it
// redirects to.
IN_PROC_BROWSER_TEST_F(TtcSitePolicyNavigationGatingBrowserTest,
                       OpenUrlFollowsRedirectToNewOrigin) {
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(),
      embedded_https_test_server().GetURL("example.com", "/title1.html")));

  ttc_service().StartSession();
  auto* session_controller = ttc_service().session_controller();
  ASSERT_TRUE(session_controller);

  const GURL redirect_url = embedded_https_test_server().GetURL(
      "bar.com", "/cross-site/foo.com/actor/blank.html");
  const GURL new_origin_url =
      embedded_https_test_server().GetURL("foo.com", "/actor/blank.html");

  base::test::TestFuture<ToolResponse> future;
  ToolRequest tool_request;
  tool_request.name = std::string(actor::OpenUrlToolRequest::kModelFacingName);
  tool_request.arguments.Set(actor::OpenUrlToolRequest::kUrlParam,
                             redirect_url.spec());
  tool_request.arguments.Set(actor::OpenUrlToolRequest::kNewTabParam, false);
  ProcessToolCall(session_controller, std::move(tool_request),
                  future.GetCallback());

  // Without a navigation confirmation, this fails with
  // kTriggeredNavigationBlocked.
  EXPECT_TRUE(future.Take().Ok());
  EXPECT_EQ(web_contents()->GetLastCommittedURL(), new_origin_url);
}

}  // namespace

}  // namespace ttc
