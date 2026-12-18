// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Tests of which sites TTC tools may act on or navigate to, e.g. per the actor
// safety lists, enterprise policy, navigation gating and sensitive sites.

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/check_deref.h"
#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/enterprise_policy_checker.h"
#include "chrome/browser/actor/tools/click_tool_request.h"
#include "chrome/browser/actor/tools/get_screenshot_tool_request.h"
#include "chrome/browser/actor/tools/open_url_tool_request.h"
#include "chrome/browser/actor/tools/wait_tool_request.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ttc/core/features.h"
#include "chrome/browser/ttc/core/session_controller.h"
#include "chrome/browser/ttc/core/session_controller_impl.h"
#include "chrome/browser/ttc/core/test_utils.h"
#include "chrome/browser/ttc/core/ttc_actor_task_delegate.h"
#include "chrome/browser/ttc/core/ttc_core_browser_test_base.h"
#include "chrome/browser/ttc/core/ttc_keyed_service.h"
#include "chrome/common/actor/action_result.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/actor_switches.h"
#include "components/actor/core/safety_list_manager.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/ttc/app/public/tool_types.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/dns/mock_host_resolver.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"
#include "url/origin.h"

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
    embedded_https_test_server().RegisterRequestHandler(base::BindRepeating(
        [](net::EmbeddedTestServer* server,
           const net::test_server::HttpRequest& request)
            -> std::unique_ptr<net::test_server::HttpResponse> {
          if (request.relative_url != "/redirect-to-foo") {
            return nullptr;
          }
          auto response =
              std::make_unique<net::test_server::BasicHttpResponse>();
          response->set_code(net::HTTP_FOUND);
          response->AddCustomHeader(
              "Location",
              server->GetURL("foo.com", "/actor/blank.html").spec());
          return response;
        },
        base::Unretained(&embedded_https_test_server())));
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

  void TearDownOnMainThread() override {
    actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(),
                                    "{}");
    TtcCoreBrowserTestBase::TearDownOnMainThread();
  }
};

class TtcSitePolicyGetScreenshotBrowserTest : public TtcSitePolicyBrowserTest {
 public:
  TtcSitePolicyGetScreenshotBrowserTest() {
    scoped_feature_list_.InitAndEnableFeature(kTtcGetScreenshot);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(TtcSitePolicyGetScreenshotBrowserTest,
                       GetScreenshotDisallowedUrl) {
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

IN_PROC_BROWSER_TEST_F(TtcSitePolicyGetScreenshotBrowserTest,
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

IN_PROC_BROWSER_TEST_F(TtcSitePolicyGetScreenshotBrowserTest,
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
                       ClickNavigatesToNewOrigin) {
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
  tool_request.name = std::string(actor::ClickToolRequest::kModelFacingName);
  tool_request.arguments.Set(actor::ClickToolRequest::kDomNodeIdParam,
                             base::DictValue()
                                 .Set("document_id", document_id)
                                 .Set("dom_node_id", *link_id));
  tool_request.arguments.Set("new_tab", false);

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

  const GURL redirect_url =
      embedded_https_test_server().GetURL("bar.com", "/redirect-to-foo");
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

// Returns an `open_url` tool request for `url`, in the current tab.
ToolRequest MakeOpenUrlRequest(const GURL& url) {
  ToolRequest tool_request;
  tool_request.name = std::string(actor::OpenUrlToolRequest::kModelFacingName);
  tool_request.arguments.Set(actor::OpenUrlToolRequest::kUrlParam, url.spec());
  tool_request.arguments.Set(actor::OpenUrlToolRequest::kNewTabParam, false);
  return tool_request;
}

// A `TtcActorTaskDelegate` that records user confirmation dialog requests, and
// answers them as `TtcActorTaskDelegate` does.
class MockTtcActorTaskDelegate : public TtcActorTaskDelegate {
 public:
  explicit MockTtcActorTaskDelegate(SessionControllerImpl& session_controller)
      : TtcActorTaskDelegate(session_controller) {
    ON_CALL(*this, RequestToShowUserConfirmationDialog)
        .WillByDefault([this](actor::TaskId task_id,
                              const url::Origin& navigation_origin,
                              bool for_blocklisted_origin,
                              UserConfirmationDialogCallback callback) {
          TtcActorTaskDelegate::RequestToShowUserConfirmationDialog(
              task_id, navigation_origin, for_blocklisted_origin,
              std::move(callback));
        });
  }

  MOCK_METHOD(void,
              RequestToShowUserConfirmationDialog,
              (actor::TaskId task_id,
               const url::Origin& navigation_origin,
               bool for_blocklisted_origin,
               UserConfirmationDialogCallback callback),
              (override));
};

// Marks foo.com as a sensitive site, for which the actor framework asks the
// task's delegate for the user's confirmation before acting on it.
class TtcSitePolicySensitiveSiteBrowserTest
    : public TtcSitePolicyNavigationGatingBrowserTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    TtcSitePolicyNavigationGatingBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitchASCII(actor::switches::kActorSensitiveSites,
                                    "https://foo.com");
  }

  void TearDownOnMainThread() override {
    mock_delegate_.reset();
    TtcSitePolicyNavigationGatingBrowserTest::TearDownOnMainThread();
  }

 protected:
  // Starts a session whose actor task uses `mock_delegate_` as its delegate.
  SessionController& StartSessionWithMockDelegate() {
    ttc_service().StartSession();
    auto& session_controller = static_cast<SessionControllerImpl&>(
        CHECK_DEREF(ttc_service().session_controller()));
    mock_delegate_.emplace(session_controller);
    actor::ActorTask& actor_task =
        CHECK_DEREF(CHECK_DEREF(actor::ActorKeyedService::Get(profile()))
                        .GetTask(session_controller.GetActorTaskId()));
    actor_task.SetDelegateForTesting(mock_delegate_->GetWeakPtr());
    return session_controller;
  }

  std::optional<testing::StrictMock<MockTtcActorTaskDelegate>> mock_delegate_;
};

// Ensures that `open_url` navigates to a sensitive site, granting the user
// confirmation without asking the user.
IN_PROC_BROWSER_TEST_F(TtcSitePolicySensitiveSiteBrowserTest,
                       OpenUrlNavigatesToSensitiveSite) {
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(),
      embedded_https_test_server().GetURL("example.com", "/title1.html")));
  SessionController& session_controller = StartSessionWithMockDelegate();

  const GURL sensitive_url =
      embedded_https_test_server().GetURL("foo.com", "/title1.html");
  EXPECT_CALL(*mock_delegate_,
              RequestToShowUserConfirmationDialog(
                  testing::_, url::Origin::Create(sensitive_url),
                  /*for_blocklisted_origin=*/true, testing::_));

  base::test::TestFuture<ToolResponse> future;
  ProcessToolCall(&session_controller, MakeOpenUrlRequest(sensitive_url),
                  future.GetCallback());

  EXPECT_TRUE(future.Take().Ok());
  EXPECT_EQ(web_contents()->GetLastCommittedURL(), sensitive_url);
}

// Ensures that a page action on a sensitive site, which the session started on,
// runs, granting the user confirmation without asking the user.
IN_PROC_BROWSER_TEST_F(TtcSitePolicySensitiveSiteBrowserTest,
                       ClickOnSensitiveSite) {
  const GURL sensitive_url = embedded_https_test_server().GetURL(
      "foo.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), sensitive_url));
  ASSERT_EQ(false, content::EvalJs(web_contents(), "button_clicked"));
  SessionController& session_controller = StartSessionWithMockDelegate();

  std::optional<int> button_id = content::GetDOMNodeId(
      *web_contents()->GetPrimaryMainFrame(), "button#clickable");
  ASSERT_TRUE(button_id);
  std::string document_id =
      optimization_guide::DocumentIdentifierUserData::
          GetOrCreateForCurrentDocument(web_contents()->GetPrimaryMainFrame())
              ->serialized_token();
  EXPECT_CALL(*mock_delegate_,
              RequestToShowUserConfirmationDialog(
                  testing::_, url::Origin::Create(sensitive_url),
                  /*for_blocklisted_origin=*/true, testing::_));

  base::test::TestFuture<ToolResponse> future;
  ToolRequest tool_request;
  tool_request.name = std::string(actor::ClickToolRequest::kModelFacingName);
  tool_request.arguments.Set(actor::ClickToolRequest::kDomNodeIdParam,
                             base::DictValue()
                                 .Set("document_id", document_id)
                                 .Set("dom_node_id", *button_id));
  tool_request.arguments.Set("new_tab", false);
  ProcessToolCall(&session_controller, std::move(tool_request),
                  future.GetCallback());

  EXPECT_TRUE(future.Take().Ok());
  EXPECT_EQ(true, content::EvalJs(web_contents(), "button_clicked"));
}

// Verifies that after a TTC tool completes, human Omnibox navigation to a
// safety-blocklisted URL succeeds without aborting the navigation or ending
// the TTC session.
IN_PROC_BROWSER_TEST_F(TtcSitePolicyNavigationGatingBrowserTest,
                       HumanOmniboxNavigationSucceedsAfterTtcAction) {
  actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(), R"({
    "navigation_blocked": [
      { "from": "*", "to": "[*.]blocked.example.com" }
    ]
  })");

  const GURL start_url =
      embedded_https_test_server().GetURL("example.com", "/title1.html");
  const GURL next_url =
      embedded_https_test_server().GetURL("example.com", "/title2.html");
  const GURL blocked_url = embedded_https_test_server().GetURL(
      "blocked.example.com", "/title1.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));

  ttc_service().StartSession();
  auto* session_controller = ttc_service().session_controller();
  ASSERT_TRUE(session_controller);

  base::test::TestFuture<ToolResponse> future;
  ProcessToolCall(session_controller, MakeOpenUrlRequest(next_url),
                  future.GetCallback());
  ASSERT_TRUE(future.Take().Ok());

  EXPECT_TRUE(content::NavigateToURL(web_contents(), blocked_url));
  EXPECT_EQ(web_contents()->GetLastCommittedURL(), blocked_url);
  EXPECT_TRUE(ttc_service().is_session_active());
}

// Verifies that while a TTC tool call is still in flight on the tab, a human
// Omnibox navigation to a safety-blocklisted URL is not aborted by actor
// origin gating and leaves the TTC session active.
IN_PROC_BROWSER_TEST_F(TtcSitePolicyNavigationGatingBrowserTest,
                       HumanOmniboxNavigationSucceedsDuringInFlightTtcAction) {
  actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(), R"({
    "navigation_blocked": [
      { "from": "*", "to": "[*.]blocked.example.com" }
    ]
  })");

  const GURL start_url =
      embedded_https_test_server().GetURL("example.com", "/title1.html");
  const GURL in_flight_url =
      embedded_https_test_server().GetURL("example.com", "/title2.html");
  const GURL blocked_url = embedded_https_test_server().GetURL(
      "blocked.example.com", "/title1.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));

  ttc_service().StartSession();
  auto* session_controller = ttc_service().session_controller();
  ASSERT_TRUE(session_controller);

  content::TestNavigationManager in_flight_nav(web_contents(), in_flight_url);
  base::test::TestFuture<ToolResponse> tool_future;
  ProcessToolCall(session_controller, MakeOpenUrlRequest(in_flight_url),
                  tool_future.GetCallback());
  ASSERT_TRUE(in_flight_nav.WaitForRequestStart());

  content::TestNavigationManager human_nav(web_contents(), blocked_url);
  content::NavigationController::LoadURLParams params(blocked_url);
  params.transition_type = ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_TYPED | ui::PAGE_TRANSITION_FROM_ADDRESS_BAR);
  params.is_renderer_initiated = false;
  web_contents()->GetController().LoadURLWithParams(params);
  ASSERT_TRUE(human_nav.WaitForNavigationFinished());

  EXPECT_TRUE(human_nav.was_committed());
  EXPECT_TRUE(human_nav.was_successful());
  EXPECT_EQ(web_contents()->GetLastCommittedURL(), blocked_url);
  ToolResponse response = tool_future.Take();
  EXPECT_TOOL_ERROR(response,
                    actor::mojom::ActionResultCode::kUserNavigatedAway);
  EXPECT_TRUE(ttc_service().is_session_active());
}

// Verifies that while a TTC tool call is in flight, a human Back navigation
// (including a BackForwardCache restore) to a safety-blocklisted page succeeds,
// cancels the in-flight tool with kUserNavigatedAway, and keeps the TTC session
// active.
IN_PROC_BROWSER_TEST_F(TtcSitePolicyNavigationGatingBrowserTest,
                       HumanBackBfCacheRestoreSucceedsDuringInFlightTtcAction) {
  actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(), R"({
    "navigation_blocked": [
      { "from": "*", "to": "[*.]blocked.example.com" }
    ]
  })");

  const GURL blocked_url = embedded_https_test_server().GetURL(
      "blocked.example.com", "/title1.html");
  const GURL start_url =
      embedded_https_test_server().GetURL("example.com", "/title1.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), blocked_url));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));

  ttc_service().StartSession();
  auto* session_controller =
      static_cast<SessionControllerImpl*>(ttc_service().session_controller());
  ASSERT_TRUE(session_controller);

  actor::ActorTask* task = actor::ActorKeyedService::Get(profile())->GetTask(
      session_controller->GetActorTaskId());
  ASSERT_TRUE(task);

  const actor::ActorSurfaceHandle surface_handle =
      actor::ActorSurfaceHandle::From(web_contents());
  base::test::TestFuture<actor::mojom::ActionResultPtr> add_tab_future;
  task->AddActorSurface(surface_handle, /*stop_task_on_detach=*/true,
                        add_tab_future.GetCallback());
  ASSERT_TRUE(actor::IsOk(*add_tab_future.Get()));

  // Start an in-flight non-navigating action on the TTC task so `GoBack()`
  // reaches `ActorCommitDeferringCondition` instead of aborting a pending
  // `open_url` navigation first.
  std::unique_ptr<actor::ToolRequest> wait_request =
      std::make_unique<actor::WaitToolRequest>(
          base::Seconds(30), actor::ActorSurfaceHandle::Null());
  actor::ActResultFuture act_future;
  task->Act(actor::ToRequestList(std::move(wait_request)),
            act_future.GetCallback());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return task->GetState() == actor::ActorTask::State::kActing; }));

  content::TestNavigationObserver back_nav(web_contents());
  web_contents()->GetController().GoBack();
  back_nav.Wait();

  EXPECT_TRUE(back_nav.last_navigation_succeeded());
  EXPECT_EQ(web_contents()->GetLastCommittedURL(), blocked_url);
  actor::ExpectErrorResult(act_future,
                           actor::mojom::ActionResultCode::kUserNavigatedAway);
  EXPECT_FALSE(task->HasActorSurface(surface_handle));
  EXPECT_TRUE(ttc_service().is_session_active());
}

}  // namespace

}  // namespace ttc
