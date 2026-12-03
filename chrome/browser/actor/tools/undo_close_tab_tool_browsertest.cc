// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/undo_close_tab_tool.h"

#include <memory>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/tools/tab_management_tool_request.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/browser/actor/tools/undo_close_tab_tool_request.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/common/actor.mojom.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/core/task_id.h"
#include "components/history/core/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/base_window.h"
#include "url/gurl.h"

namespace actor {
namespace {

using ::base::test::TestFuture;
using ::testing::NiceMock;
using ::testing::ReturnRef;

class ActorUndoCloseTabToolBrowserTest : public ActorToolsTest {
 public:
  ActorUndoCloseTabToolBrowserTest() = default;
  ~ActorUndoCloseTabToolBrowserTest() override = default;

  void SetUpOnMainThread() override {
    ActorToolsTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

#if !BUILDFLAG(IS_ANDROID)
  BrowserWindowInterface* CreateIncognitoBrowserWindow(
      Profile& incognito_profile) {
    TestFuture<BrowserWindowInterface*> future;
    CreateBrowserWindow(BrowserWindowCreateParams(incognito_profile,
                                                  /*from_user_gesture=*/true),
                        future.GetCallback());
    BrowserWindowInterface* incognito_browser = future.Get();
    CHECK(incognito_browser);
    TabListInterface* incognito_tab_list =
        TabListInterface::From(incognito_browser);
    if (incognito_tab_list->GetTabCount() == 0) {
      incognito_tab_list->OpenTab(GURL("about:blank"), /*index=*/-1);
    }
    return incognito_browser;
  }
#endif
};

IN_PROC_BROWSER_TEST_F(ActorUndoCloseTabToolBrowserTest,
                       CloseTabThenUndoCloseTabRestoresClosedUrl) {
  const GURL start_url =
      embedded_https_test_server().GetURL("example.com", "/title1.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));

  const GURL closed_url =
      embedded_https_test_server().GetURL("example.com", "/title2.html");
  ASSERT_NO_FATAL_FAILURE(OpenForegroundTab(closed_url));

  std::unique_ptr<ToolRequest> close_action =
      MakeCloseTabRequest(active_tab()->GetHandle());
  ActResultFuture close_result;
  actor_task().Act(ToRequestList(close_action), close_result.GetCallback());
  ASSERT_EQ(close_result.Get().size(), 1u);
  ASSERT_TRUE(close_result.Get()[0].tool_result.Ok());

  std::unique_ptr<ToolRequest> undo_action =
      std::make_unique<UndoCloseTabToolRequest>();
  ActResultFuture undo_result;
  actor_task().Act(ToRequestList(undo_action), undo_result.GetCallback());
  ASSERT_EQ(undo_result.Get().size(), 1u);
  ASSERT_TRUE(undo_result.Get()[0].tool_result.Ok());
  ASSERT_TRUE(
      content::WaitForLoadStop(tab_list()->GetActiveTab()->GetContents()));

  EXPECT_EQ(tab_list()->GetActiveTab()->GetContents()->GetLastCommittedURL(),
            closed_url);
}

IN_PROC_BROWSER_TEST_F(ActorUndoCloseTabToolBrowserTest,
                       UndoCloseTabTwiceReopensClosedTabsInLifoOrder) {
  const GURL start_url =
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));

  const GURL url_a =
      embedded_https_test_server().GetURL("example.com", "/title1.html");
  ASSERT_NO_FATAL_FAILURE(OpenForegroundTab(url_a));
  const tabs::TabHandle tab_a_handle = active_tab()->GetHandle();

  const GURL url_b =
      embedded_https_test_server().GetURL("example.com", "/title2.html");
  ASSERT_NO_FATAL_FAILURE(OpenForegroundTab(url_b));
  const tabs::TabHandle tab_b_handle = active_tab()->GetHandle();

  {
    std::unique_ptr<ToolRequest> close_a = MakeCloseTabRequest(tab_a_handle);
    ActResultFuture close_a_result;
    actor_task().Act(ToRequestList(close_a), close_a_result.GetCallback());
    ASSERT_EQ(close_a_result.Get().size(), 1u);
    ASSERT_TRUE(close_a_result.Get()[0].tool_result.Ok());
  }
  {
    std::unique_ptr<ToolRequest> close_b = MakeCloseTabRequest(tab_b_handle);
    ActResultFuture close_b_result;
    actor_task().Act(ToRequestList(close_b), close_b_result.GetCallback());
    ASSERT_EQ(close_b_result.Get().size(), 1u);
    ASSERT_TRUE(close_b_result.Get()[0].tool_result.Ok());
  }

  std::vector<GURL> restored_urls;
  {
    std::unique_ptr<ToolRequest> undo_1 =
        std::make_unique<UndoCloseTabToolRequest>();
    ActResultFuture undo_1_result;
    actor_task().Act(ToRequestList(undo_1), undo_1_result.GetCallback());
    ASSERT_EQ(undo_1_result.Get().size(), 1u);
    ASSERT_TRUE(undo_1_result.Get()[0].tool_result.Ok());
    ASSERT_TRUE(
        content::WaitForLoadStop(tab_list()->GetActiveTab()->GetContents()));
    restored_urls.push_back(
        tab_list()->GetActiveTab()->GetContents()->GetLastCommittedURL());
  }
  {
    std::unique_ptr<ToolRequest> undo_2 =
        std::make_unique<UndoCloseTabToolRequest>();
    ActResultFuture undo_2_result;
    actor_task().Act(ToRequestList(undo_2), undo_2_result.GetCallback());
    ASSERT_EQ(undo_2_result.Get().size(), 1u);
    ASSERT_TRUE(undo_2_result.Get()[0].tool_result.Ok());
    ASSERT_TRUE(
        content::WaitForLoadStop(tab_list()->GetActiveTab()->GetContents()));
    restored_urls.push_back(
        tab_list()->GetActiveTab()->GetContents()->GetLastCommittedURL());
  }

  EXPECT_THAT(restored_urls, testing::ElementsAre(url_b, url_a));
}

IN_PROC_BROWSER_TEST_F(ActorUndoCloseTabToolBrowserTest,
                       UndoCloseTabWithNoClosedTabReturnsNoClosedEntries) {
  const GURL start_url =
      embedded_https_test_server().GetURL("example.com", "/title1.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));

  std::unique_ptr<ToolRequest> undo_action =
      std::make_unique<UndoCloseTabToolRequest>();
  ActResultFuture undo_result;
  actor_task().Act(ToRequestList(undo_action), undo_result.GetCallback());

  ExpectErrorResult(undo_result,
                    mojom::ActionResultCode::kUndoCloseTabNoClosedEntries);
}

IN_PROC_BROWSER_TEST_F(
    ActorUndoCloseTabToolBrowserTest,
    UndoCloseTabWithHistorySavingDisabledReturnsNoClosedEntries) {
  GetProfile()->GetPrefs()->SetBoolean(prefs::kSavingBrowserHistoryDisabled,
                                       true);

  const GURL start_url =
      embedded_https_test_server().GetURL("example.com", "/title1.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));

  const GURL closed_url =
      embedded_https_test_server().GetURL("example.com", "/title2.html");
  ASSERT_NO_FATAL_FAILURE(OpenForegroundTab(closed_url));

  std::unique_ptr<ToolRequest> close_action =
      MakeCloseTabRequest(active_tab()->GetHandle());
  ActResultFuture close_result;
  actor_task().Act(ToRequestList(close_action), close_result.GetCallback());
  ASSERT_EQ(close_result.Get().size(), 1u);
  ASSERT_TRUE(close_result.Get()[0].tool_result.Ok());

  std::unique_ptr<ToolRequest> undo_action =
      std::make_unique<UndoCloseTabToolRequest>();
  ActResultFuture undo_result;
  actor_task().Act(ToRequestList(undo_action), undo_result.GetCallback());

  ExpectErrorResult(undo_result,
                    mojom::ActionResultCode::kUndoCloseTabNoClosedEntries);
}

IN_PROC_BROWSER_TEST_F(ActorUndoCloseTabToolBrowserTest,
                       UndoCloseTabInIncognitoReturnsServiceUnavailable) {
  Profile* incognito_profile =
      GetProfile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_TRUE(incognito_profile);
#if !BUILDFLAG(IS_ANDROID)
  BrowserWindowInterface* incognito_browser =
      CreateIncognitoBrowserWindow(*incognito_profile);
  ASSERT_TRUE(incognito_browser);
  base::ScopedClosureRunner close_incognito(base::BindOnce(
      [](BrowserWindowInterface* browser) { browser->GetWindow()->Close(); },
      incognito_browser));
#endif

  AggregatedJournal journal;
  NiceMock<MockToolDelegate> incognito_delegate;
  ON_CALL(incognito_delegate, GetProfile())
      .WillByDefault(ReturnRef(*incognito_profile));
  ON_CALL(incognito_delegate, GetJournal()).WillByDefault(ReturnRef(journal));
  UndoCloseTabToolRequest request;
  ToolRequest::CreateToolResult created =
      request.CreateTool(TaskId(1), incognito_delegate);
  ASSERT_TRUE(created.tool);

  TestFuture<mojom::ActionResultPtr> validate_future;
  created.tool->Validate(validate_future.GetCallback());
  mojom::ActionResultPtr result = validate_future.Take();
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code,
            mojom::ActionResultCode::kUndoCloseTabServiceUnavailable);
}

}  // namespace
}  // namespace actor
