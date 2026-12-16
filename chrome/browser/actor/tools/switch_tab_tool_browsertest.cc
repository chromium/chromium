// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>

#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/tools/switch_tab_tool_request.h"
#include "chrome/browser/actor/tools/tool.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/common/chrome_features.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "url/gurl.h"

namespace actor {

namespace {

class ActorSwitchTabToolBrowserTest : public ActorToolsTest {
 public:
  ActorSwitchTabToolBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{},
        /*disabled_features=*/{kGlicCrossOriginNavigationGating});
  }
  ~ActorSwitchTabToolBrowserTest() override = default;

  void SetUpOnMainThread() override {
    ActorToolsTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

 protected:
  int active_index() { return tab_list()->GetActiveIndex(); }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(ActorSwitchTabToolBrowserTest,
                       SwitchTabTool_MatchesByTitle) {
  // Tab 0 (background): title is "Title Of Awesomeness".
  const GURL target_url =
      embedded_https_test_server().GetURL("example.com", "/title2.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), target_url));

  // Tab 1 (foreground/active): has no <title> (defaults to URL
  // "example.com/title1.html").
  const GURL active_url =
      embedded_https_test_server().GetURL("example.com", "/title1.html");
  ASSERT_NO_FATAL_FAILURE(OpenForegroundTab(active_url));
  ASSERT_EQ(active_index(), 1);

  std::unique_ptr<ToolRequest> action =
      std::make_unique<SwitchTabToolRequest>("Awesomeness");
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(active_index(), 0);
  EXPECT_EQ(tab_list()->GetActiveTab()->GetContents()->GetURL(), target_url);
}

IN_PROC_BROWSER_TEST_F(ActorSwitchTabToolBrowserTest,
                       SwitchTabTool_MatchesByUrl) {
  const GURL target_url = embedded_https_test_server().GetURL(
      "example.com", "/title1.html?target_page");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), target_url));

  const GURL active_url = embedded_https_test_server().GetURL(
      "example.com", "/title1.html?active_page");
  ASSERT_NO_FATAL_FAILURE(OpenForegroundTab(active_url));
  ASSERT_EQ(active_index(), 1);

  std::unique_ptr<ToolRequest> action =
      std::make_unique<SwitchTabToolRequest>("target_page");
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(active_index(), 0);
}

// When both the currently active tab and a single background tab match `query`,
// the active tab is ignored so the tool switches to the background tab rather
// than failing with `kPageSearchAlreadyOnMatchingTab`.
IN_PROC_BROWSER_TEST_F(ActorSwitchTabToolBrowserTest,
                       SwitchTabTool_IgnoresActiveTabWhenBackgroundTabMatches) {
  const GURL background_url =
      embedded_https_test_server().GetURL("example.com", "/title2.html?bg");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), background_url));

  // Active tab also has title "Title Of Awesomeness" (/title2.html).
  const GURL active_url =
      embedded_https_test_server().GetURL("example.com", "/title2.html?fg");
  ASSERT_NO_FATAL_FAILURE(OpenForegroundTab(active_url));
  ASSERT_EQ(active_index(), 1);

  std::unique_ptr<ToolRequest> action =
      std::make_unique<SwitchTabToolRequest>("Awesomeness");
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(active_index(), 0);
}

// When only the currently active tab matches `query`, ignoring the active tab
// leaves zero background candidates and returns
// `kPageSearchAlreadyOnMatchingTab`.
IN_PROC_BROWSER_TEST_F(
    ActorSwitchTabToolBrowserTest,
    SwitchTabTool_OnlyActiveTabMatchesReturnsAlreadyOnMatchingTab) {
  const GURL background_url =
      embedded_https_test_server().GetURL("example.com", "/title1.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), background_url));

  const GURL active_url =
      embedded_https_test_server().GetURL("example.com", "/title2.html");
  ASSERT_NO_FATAL_FAILURE(OpenForegroundTab(active_url));
  ASSERT_EQ(active_index(), 1);

  std::unique_ptr<ToolRequest> action =
      std::make_unique<SwitchTabToolRequest>("Awesomeness");
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result,
                    mojom::ActionResultCode::kPageSearchAlreadyOnMatchingTab);

  EXPECT_EQ(active_index(), 1);
}

// When multiple background tabs match `query`, SwitchTabTool activates the most
// recently active matching background tab regardless of tab-strip index.
IN_PROC_BROWSER_TEST_F(
    ActorSwitchTabToolBrowserTest,
    SwitchTabTool_MultipleBackgroundMatchesSelectsMostRecentlyActiveTab) {
  auto activate_after = [&](int index, base::TimeTicks min_ticks) {
    tabs::TabInterface* tab = tab_list()->GetTab(index);
    ASSERT_TRUE(tab);
    ASSERT_TRUE(base::test::RunUntil(
        [min_ticks]() { return base::TimeTicks::Now() > min_ticks; }));
    tab_list()->ActivateTab(tab->GetHandle());
    ASSERT_TRUE(base::test::RunUntil([tab, min_ticks]() {
      return tab->IsActivated() &&
             tab->GetContents()->GetLastActiveTimeTicks() > min_ticks;
    }));
  };

  // Tab 0 and Tab 1 both have title "Title Of Awesomeness".
  const GURL background_url1 =
      embedded_https_test_server().GetURL("example.com", "/title2.html?bg1");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), background_url1));

  const GURL background_url2 =
      embedded_https_test_server().GetURL("example.com", "/title2.html?bg2");
  ASSERT_NO_FATAL_FAILURE(OpenForegroundTab(background_url2));

  // Tab 2 (unrelated active page).
  const GURL active_url =
      embedded_https_test_server().GetURL("example.com", "/title1.html");
  ASSERT_NO_FATAL_FAILURE(OpenForegroundTab(active_url));
  ASSERT_EQ(active_index(), 2);

  // Case 1: Make Tab 0 more recently active than Tab 1, then return to Tab 2.
  // Tab 0 (lower tab-strip index) must be chosen over Tab 1.
  ASSERT_NO_FATAL_FAILURE(activate_after(
      0, tab_list()->GetTab(1)->GetContents()->GetLastActiveTimeTicks()));
  ASSERT_NO_FATAL_FAILURE(activate_after(
      2, tab_list()->GetTab(0)->GetContents()->GetLastActiveTimeTicks()));

  {
    std::unique_ptr<ToolRequest> action =
        std::make_unique<SwitchTabToolRequest>("Awesomeness");
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);
    EXPECT_EQ(active_index(), 0);
  }

  // Case 2: Make Tab 1 more recently active than Tab 0, then return to Tab 2.
  // Tab 1 must now be chosen over Tab 0.
  ASSERT_NO_FATAL_FAILURE(activate_after(
      1, tab_list()->GetTab(0)->GetContents()->GetLastActiveTimeTicks()));
  ASSERT_NO_FATAL_FAILURE(activate_after(
      2, tab_list()->GetTab(1)->GetContents()->GetLastActiveTimeTicks()));

  {
    std::unique_ptr<ToolRequest> action =
        std::make_unique<SwitchTabToolRequest>("Awesomeness");
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);
    EXPECT_EQ(active_index(), 1);
  }
}

IN_PROC_BROWSER_TEST_F(ActorSwitchTabToolBrowserTest, SwitchTabTool_NoMatch) {
  const GURL start_url =
      embedded_https_test_server().GetURL("example.com", "/title1.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));

  std::unique_ptr<ToolRequest> action =
      std::make_unique<SwitchTabToolRequest>("nonexistent_keyword");
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kPageSearchNoMatch);
}

IN_PROC_BROWSER_TEST_F(ActorSwitchTabToolBrowserTest,
                       SwitchTabTool_MatchesMultiTokenAcrossTitleAndUrl) {
  // Tab 0 (background): URL has "example.com" and title is
  // "Title Of Awesomeness".
  const GURL target_url =
      embedded_https_test_server().GetURL("example.com", "/title2.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), target_url));

  // Tab 1 (foreground/active): has no <title> (defaults to URL
  // "example.com/title1.html").
  const GURL active_url =
      embedded_https_test_server().GetURL("example.com", "/title1.html");
  ASSERT_NO_FATAL_FAILURE(OpenForegroundTab(active_url));
  ASSERT_EQ(active_index(), 1);

  std::unique_ptr<ToolRequest> action =
      std::make_unique<SwitchTabToolRequest>("example awesomeness");
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(active_index(), 0);
  EXPECT_EQ(tab_list()->GetActiveTab()->GetContents()->GetURL(), target_url);
}

IN_PROC_BROWSER_TEST_F(ActorSwitchTabToolBrowserTest,
                       SwitchTabTool_EmptyQuery) {
  const GURL start_url =
      embedded_https_test_server().GetURL("example.com", "/title1.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));

  std::unique_ptr<ToolRequest> action =
      std::make_unique<SwitchTabToolRequest>("");
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kArgumentsInvalid);
}

IN_PROC_BROWSER_TEST_F(ActorSwitchTabToolBrowserTest,
                       SwitchTabTool_WhitespaceQuery) {
  const GURL start_url =
      embedded_https_test_server().GetURL("example.com", "/title1.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));

  std::unique_ptr<ToolRequest> action =
      std::make_unique<SwitchTabToolRequest>("   ");
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kArgumentsInvalid);
}

IN_PROC_BROWSER_TEST_F(ActorSwitchTabToolBrowserTest,
                       SwitchTabTool_BlockedDestinationUrl) {
  const GURL blocked_url = embedded_https_test_server().GetURL(
      "blocked.example.com", "/title2.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), blocked_url));

  const GURL active_url =
      embedded_https_test_server().GetURL("example.com", "/title1.html");
  ASSERT_NO_FATAL_FAILURE(OpenForegroundTab(active_url));
  ASSERT_EQ(active_index(), 1);

  std::unique_ptr<ToolRequest> action =
      std::make_unique<SwitchTabToolRequest>("Awesomeness");
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kUrlBlocked);

  EXPECT_EQ(active_index(), 1);
}

IN_PROC_BROWSER_TEST_F(ActorSwitchTabToolBrowserTest,
                       SwitchTabTool_NewTabPageAllowed) {
  // Create a task configured with kRequireHttpsOrHttpOrNtp so that NTP
  // navigation is permitted by origin gating.
  task_id_ =
      ActorKeyedService::Get(GetProfile())
          ->CreateTask(
              TaskSourceInfo(TaskSourceInfo::Client::kTtc),
              NoEnterprisePolicyChecker(),
              ActorKeyedService::AllowedSchemes::kRequireHttpsOrHttpOrNtp);

  const GURL ntp_url("chrome://newtab/");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), ntp_url));

  const GURL active_url =
      embedded_https_test_server().GetURL("example.com", "/title1.html");
  ASSERT_NO_FATAL_FAILURE(OpenForegroundTab(active_url));
  ASSERT_EQ(active_index(), 1);

  std::unique_ptr<ToolRequest> action =
      std::make_unique<SwitchTabToolRequest>("newtab");
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(active_index(), 0);
  EXPECT_EQ(tab_list()->GetActiveTab()->GetContents()->GetURL(), ntp_url);
}

IN_PROC_BROWSER_TEST_F(ActorSwitchTabToolBrowserTest,
                       SwitchTabTool_MatchedTabClosedBeforeInvoke) {
  const GURL target_url =
      embedded_https_test_server().GetURL("example.com", "/title2.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), target_url));

  const GURL active_url =
      embedded_https_test_server().GetURL("example.com", "/title1.html");
  ASSERT_NO_FATAL_FAILURE(OpenForegroundTab(active_url));
  ASSERT_EQ(active_index(), 1);

  SwitchTabToolRequest request("Awesomeness");
  ToolRequest::CreateToolResult create_result =
      request.CreateTool(actor_task().id(), execution_engine());
  ASSERT_TRUE(IsOk(*create_result.result));
  ASSERT_NE(create_result.tool, nullptr);

  base::test::TestFuture<mojom::ActionResultPtr> validate_future;
  create_result.tool->Validate(validate_future.GetCallback());
  ASSERT_TRUE(IsOk(*validate_future.Get()));

  tab_list()->CloseTab(tab_list()->GetTab(0)->GetHandle());

  base::test::TestFuture<ToolResult> invoke_future;
  create_result.tool->Invoke(invoke_future.GetCallback());
  ToolResult result = invoke_future.Take();
  EXPECT_FALSE(result.Ok());
  ASSERT_TRUE(result.error().has_value());
  EXPECT_EQ(result.error()->code, mojom::ActionResultCode::kPageSearchNoMatch);
  EXPECT_EQ(result.error()->message,
            "The matched tab is no longer open in this window.");
}

}  // namespace

}  // namespace actor
