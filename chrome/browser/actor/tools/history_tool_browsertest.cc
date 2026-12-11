// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/history_tool.h"

#include <optional>

#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/threading/platform_thread.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/chrome_features.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "content/public/browser/back_forward_cache.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/navigation_handle_observer.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/base/net_errors.h"
#include "net/dns/mock_host_resolver.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/actor/ui/actor_task_unload_handler.h"
#include "chrome/browser/actor/ui/actor_ui_tab_controller_interface.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/window/dialog_delegate.h"
#endif

using base::test::TestFuture;
using content::ChildFrameAt;
using content::ExecJs;
using content::RenderFrameHost;
using content::TestNavigationManager;
using content::WaitForCopyableViewInWebContents;
using content::WaitForDOMContentLoaded;

namespace actor {

namespace {

// Use a non-localhost hostname to ensure tests use valid HTTPS URLs.
constexpr char kDomainA[] = "example.com";

class ActorHistoryToolBrowserTest : public ActorToolsTest {
 public:
  ActorHistoryToolBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{features::kGlicActor},
        /*disabled_features=*/{kGlicCrossOriginNavigationGating});
  }
  ~ActorHistoryToolBrowserTest() override = default;

  void SetUpOnMainThread() override {
    ActorToolsTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(embedded_https_test_server().Start());
    // Add the tab first so that history built by tests is shared.
    if (ShouldAddActiveTabToTaskOnSetUp()) {
      AddActiveTabToTask();
    }
  }

 protected:
  virtual bool ShouldAddActiveTabToTaskOnSetUp() const { return true; }
  // Adds the active tab to the task.
  void AddActiveTabToTask() {
    TestFuture<mojom::ActionResultPtr> add_tab_result;
    actor_task().AddActorSurface(
        ActorSurfaceHandle::From(active_tab()->GetHandle()),
        /*stop_task_on_detach=*/true, add_tab_result.GetCallback());
    ExpectOkResult(add_tab_result);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Builds history before adding the tab, so it isn't shared with the task.
class ActorHistoryToolTaskBoundaryBrowserTest
    : public ActorHistoryToolBrowserTest {
 protected:
  bool ShouldAddActiveTabToTaskOnSetUp() const override { return false; }
};

// TODO(crbug.com/415385900): Add a test for navigation API canceling a
// same-document navigation.

// Basic test of the HistoryTool going back.
IN_PROC_BROWSER_TEST_F(ActorHistoryToolBrowserTest, HistoryTool_Back) {
  const GURL url_first =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?start");
  const GURL url_second =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?target");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_first));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_second));

  ActResultFuture result_success;
  std::unique_ptr<ToolRequest> action = MakeHistoryBackRequest(*active_tab());
  actor_task().Act(ToRequestList(action), result_success.GetCallback());
  ExpectOkResult(result_success);

  EXPECT_EQ(web_contents()->GetURL(), url_first);
}

// Basic test of the HistoryTool going forward
IN_PROC_BROWSER_TEST_F(ActorHistoryToolBrowserTest, HistoryTool_Forward) {
  const GURL url_first =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?start");
  const GURL url_second =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?target");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_first));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_second));

  GoBack();
  ASSERT_EQ(web_contents()->GetURL(), url_first);

  ActResultFuture result_success;
  std::unique_ptr<ToolRequest> action =
      MakeHistoryForwardRequest(*active_tab());
  actor_task().Act(ToRequestList(action), result_success.GetCallback());
  ExpectOkResult(result_success);

  EXPECT_EQ(web_contents()->GetURL(), url_second);
}

#if !BUILDFLAG(IS_ANDROID)
// The leave confirmation must not block the tool's own Forward. BFCache is off,
// so ActorNavigationThrottle sees the navigation.
IN_PROC_BROWSER_TEST_F(ActorHistoryToolBrowserTest,
                       HistoryTool_ForwardNoBFCacheSkipsLeaveConfirmation) {
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::DisableForTestingReason::
                          TEST_REQUIRES_NO_CACHING);

  const GURL url_first =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?start");
  const GURL url_second =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?target");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_first));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_second));
  GoBack();
  ASSERT_EQ(web_contents()->GetURL(), url_first);

  // The fixture suppresses the confirmation for the navigations above.
  ActorTaskTabCloseConfirmDialog::SetSuppressForTesting(false);

  ActResultFuture result_success;
  std::unique_ptr<ToolRequest> action =
      MakeHistoryForwardRequest(*active_tab());
  actor_task().Act(ToRequestList(action), result_success.GetCallback());
  ExpectOkResult(result_success);

  EXPECT_EQ(web_contents()->GetURL(), url_second);
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Basic test will, under normal circumstances use BFCache. Ensure coverage
// without BFCache as well.
IN_PROC_BROWSER_TEST_F(ActorHistoryToolBrowserTest, HistoryTool_BackNoBFCache) {
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::DisableForTestingReason::
                          TEST_REQUIRES_NO_CACHING);

  const GURL url_first =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?start");
  const GURL url_second =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?target");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_first));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_second));

  ActResultFuture result_success;
  std::unique_ptr<ToolRequest> action = MakeHistoryBackRequest(*active_tab());
  actor_task().Act(ToRequestList(action), result_success.GetCallback());
  ExpectOkResult(result_success);

  EXPECT_EQ(web_contents()->GetURL(), url_first);
}

#if !BUILDFLAG(IS_ANDROID)
// The leave confirmation must not block the tool's own Back. BFCache is off,
// so ActorNavigationThrottle sees the navigation.
IN_PROC_BROWSER_TEST_F(ActorHistoryToolBrowserTest,
                       HistoryTool_BackNoBFCacheSkipsLeaveConfirmation) {
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::DisableForTestingReason::
                          TEST_REQUIRES_NO_CACHING);

  const GURL url_first =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?start");
  const GURL url_second =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?target");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_first));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_second));

  // The fixture suppresses the confirmation for the navigations above.
  ActorTaskTabCloseConfirmDialog::SetSuppressForTesting(false);

  ActResultFuture result_success;
  std::unique_ptr<ToolRequest> action = MakeHistoryBackRequest(*active_tab());
  actor_task().Act(ToRequestList(action), result_success.GetCallback());
  ExpectOkResult(result_success);

  EXPECT_EQ(web_contents()->GetURL(), url_first);
}

// Same with BFCache, where ActorCommitDeferringCondition sees the navigation.
IN_PROC_BROWSER_TEST_F(ActorHistoryToolBrowserTest,
                       HistoryTool_BackFromBFCacheSkipsLeaveConfirmation) {
  // This test relies on BFCache so don't run it if it's not available.
  if (!content::BackForwardCache::IsBackForwardCacheFeatureEnabled()) {
    GTEST_SKIP();
  }

  const GURL url_first =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?start");
  const GURL url_second =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?target");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_first));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_second));

  // The fixture suppresses the confirmation for the navigations above.
  ActorTaskTabCloseConfirmDialog::SetSuppressForTesting(false);

  bool served_from_bfcache = false;
  content::DidFinishNavigationObserver navigation_observer(
      web_contents(),
      base::BindLambdaForTesting([&](content::NavigationHandle* handle) {
        if (handle->IsInPrimaryMainFrame() && handle->HasCommitted()) {
          served_from_bfcache = handle->IsServedFromBackForwardCache();
        }
      }));

  ActResultFuture result_success;
  std::unique_ptr<ToolRequest> action = MakeHistoryBackRequest(*active_tab());
  actor_task().Act(ToRequestList(action), result_success.GetCallback());
  ExpectOkResult(result_success);

  EXPECT_EQ(web_contents()->GetURL(), url_first);
  EXPECT_TRUE(served_from_bfcache);
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Test that tool fails validation if there's no further session history in the
// direction of travel.
IN_PROC_BROWSER_TEST_F(ActorHistoryToolBrowserTest,
                       HistoryTool_FailNoSessionHistory) {
  const GURL url_first =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?first");
  const GURL url_second =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?second");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_first));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_second));

  // Attempting a forward history navigation should fail since we're at the
  // latest entry.
  {
    ActResultFuture result;
    std::unique_ptr<ToolRequest> action =
        MakeHistoryForwardRequest(*active_tab());
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectErrorResult(result,
                      mojom::ActionResultCode::kHistoryNoForwardEntries);
    EXPECT_EQ(web_contents()->GetURL(), url_second);
  }

  // Prune all earlier entries so we can't go back.
  web_contents()->GetController().PruneAllButLastCommitted();
  ASSERT_FALSE(web_contents()->GetController().CanGoBack());

  // Attempting a back history navigation should fail since we're at the first
  // entry.
  {
    ActResultFuture result;
    std::unique_ptr<ToolRequest> action = MakeHistoryBackRequest(*active_tab());
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectErrorResult(result, mojom::ActionResultCode::kHistoryNoBackEntries);
    EXPECT_EQ(web_contents()->GetURL(), url_second);
  }
}

// Test history tool across same document navigations
IN_PROC_BROWSER_TEST_F(ActorHistoryToolBrowserTest,
                       HistoryTool_BackSameDocument) {
  const GURL url_first =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html");
  const GURL url_second =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html#foo");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_first));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_second));

  {
    ActResultFuture result;
    std::unique_ptr<ToolRequest> action = MakeHistoryBackRequest(*active_tab());
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);
    EXPECT_EQ(web_contents()->GetURL(), url_first);
  }

  {
    ActResultFuture result;
    std::unique_ptr<ToolRequest> action =
        MakeHistoryForwardRequest(*active_tab());
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);
    EXPECT_EQ(web_contents()->GetURL(), url_second);
  }
}

// Test history tool across same document navigations
IN_PROC_BROWSER_TEST_F(ActorHistoryToolBrowserTest,
                       HistoryTool_BasicIframeBack) {
  const GURL main_frame_url = embedded_https_test_server().GetURL(
      kDomainA, "/actor/simple_iframe.html");
  const GURL child_frame_url_1 =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html");
  const GURL child_frame_url_2 =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?next");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), main_frame_url));
  EXPECT_TRUE(WaitForLoadStop(web_contents()));

  // Navigate the child frame to a new document.
  RenderFrameHost* child_frame =
      content::ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(child_frame);
  ASSERT_EQ(child_frame->GetLastCommittedURL(), child_frame_url_1);
  ASSERT_TRUE(
      content::NavigateToURLFromRenderer(child_frame, child_frame_url_2));
  child_frame = content::ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_EQ(child_frame->GetLastCommittedURL(), child_frame_url_2);

  // Invoke the history back tool. The iframe should be navigated back.
  ActResultFuture result;
  std::unique_ptr<ToolRequest> action = MakeHistoryBackRequest(*active_tab());
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);
  child_frame = content::ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0);
  EXPECT_EQ(child_frame->GetLastCommittedURL(), child_frame_url_1);
  EXPECT_EQ(web_contents()->GetURL(), main_frame_url);
}

// Ensure the history tool doesn't return until the navigation completes.
IN_PROC_BROWSER_TEST_F(ActorHistoryToolBrowserTest, HistoryTool_SlowBack) {
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::DisableForTestingReason::
                          TEST_REQUIRES_NO_CACHING);

  const GURL url_first =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?start");
  const GURL url_second =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?target");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_first));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_second));

  TestNavigationManager back_navigation(web_contents(), url_first);
  ActResultFuture result_success;
  std::unique_ptr<ToolRequest> action = MakeHistoryBackRequest(*active_tab());
  actor_task().Act(ToRequestList(action), result_success.GetCallback());
  ASSERT_TRUE(back_navigation.WaitForResponse());
  EXPECT_FALSE(result_success.IsReady());

  for (int i = 0; i < 3; ++i) {
    TinyWait();
    EXPECT_FALSE(result_success.IsReady());
  }

  ASSERT_TRUE(back_navigation.WaitForNavigationFinished());
  ExpectOkResult(result_success);
}

// Test a case where history back causes navigation in two frames.
IN_PROC_BROWSER_TEST_F(ActorHistoryToolBrowserTest,
                       HistoryTool_ConcurrentNavigations) {
  const GURL main_frame_url = embedded_https_test_server().GetURL(
      kDomainA, "/actor/concurrent_navigations.html");
  const GURL child_frame_1_start_url =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?A1");
  const GURL child_frame_1_target_url =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?A2");
  const GURL child_frame_2_start_url =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?B1");
  const GURL child_frame_2_target_url =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?B2");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), main_frame_url));
  EXPECT_TRUE(WaitForLoadStop(web_contents()));

  // Navigate the child frame to a new document.
  RenderFrameHost* child_frame_1 =
      content::ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0);
  RenderFrameHost* child_frame_2 =
      content::ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 1);
  ASSERT_TRUE(child_frame_1);
  ASSERT_TRUE(child_frame_2);
  ASSERT_EQ(child_frame_1->GetLastCommittedURL(), child_frame_1_start_url);
  ASSERT_EQ(child_frame_2->GetLastCommittedURL(), child_frame_2_start_url);

  ASSERT_TRUE(content::NavigateToURLFromRenderer(child_frame_1,
                                                 child_frame_1_target_url));
  child_frame_1 =
      content::ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_EQ(child_frame_1->GetLastCommittedURL(), child_frame_1_target_url);

  // The first frame navigated to A2 so the session history looks like:
  // [about:blank], [Main, A1, B1], [Main, A2, B1]

  // Now navigate the second iframe but with replacement so we get:
  // [about:blank], [Main, A1, B1], [Main, A2, B2]
  TestNavigationManager replace_navigation(web_contents(),
                                           child_frame_2_target_url);
  ASSERT_TRUE(ExecJs(
      child_frame_2,
      content::JsReplace("location.replace($1);", child_frame_2_target_url)));
  ASSERT_TRUE(replace_navigation.WaitForNavigationFinished());
  child_frame_2 = ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 1);
  ASSERT_EQ(child_frame_2->GetLastCommittedURL(), child_frame_2_target_url);

  // Invoke the history back tool. Both should be navigated back to their
  // starting URL.
  ActResultFuture result;
  std::unique_ptr<ToolRequest> action = MakeHistoryBackRequest(*active_tab());
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  child_frame_1 = ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0);
  child_frame_2 = ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 1);
  EXPECT_EQ(child_frame_1->GetLastCommittedURL(), child_frame_1_start_url);
  EXPECT_EQ(child_frame_2->GetLastCommittedURL(), child_frame_2_start_url);
  EXPECT_EQ(web_contents()->GetURL(), main_frame_url);
}

#if !BUILDFLAG(IS_ANDROID)
// A user Back that starts while the tool waits for its own iframe Back is not
// the tool's navigation. It stays untagged, so the leave confirmation shows,
// and Stay does not fail the tool.
IN_PROC_BROWSER_TEST_F(
    ActorHistoryToolBrowserTest,
    HistoryTool_UserBackDuringIframeBackShowsLeaveConfirmation) {
  // A BFCache restore would skip ActorNavigationThrottle.
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::DisableForTestingReason::
                          TEST_REQUIRES_NO_CACHING);

  const GURL url_first =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?start");
  const GURL main_frame_url = embedded_https_test_server().GetURL(
      kDomainA, "/actor/simple_iframe.html");
  const GURL child_frame_url_1 =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html");
  const GURL child_frame_url_2 =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?next");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_first));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), main_frame_url));
  ASSERT_TRUE(WaitForLoadStop(web_contents()));
  RenderFrameHost* child_frame =
      ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(child_frame);
  ASSERT_EQ(child_frame->GetLastCommittedURL(), child_frame_url_1);
  ASSERT_TRUE(
      content::NavigateToURLFromRenderer(child_frame, child_frame_url_2));

  // The fixture suppresses the confirmation for the navigations above.
  ActorTaskTabCloseConfirmDialog::SetSuppressForTesting(false);

  // Hold the tool's iframe Back so the tool keeps running.
  TestNavigationManager tool_back(web_contents(), child_frame_url_1);
  ActResultFuture result;
  std::unique_ptr<ToolRequest> action = MakeHistoryBackRequest(*active_tab());
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ASSERT_TRUE(tool_back.WaitForRequestStart());

  // Back from the pending iframe entry navigates the main frame to
  // `url_first`. The toolbar Back button makes the same call.
  content::DidStartNavigationObserver user_back(web_contents());
  web_contents()->GetController().GoBack();
  user_back.Wait();

  // The tool still waits for its iframe Back.
  ASSERT_TRUE(tool_back.GetNavigationHandle());
  ASSERT_FALSE(result.IsReady());

  content::NavigationHandle* user_handle = user_back.navigation_handle();
  ASSERT_TRUE(user_handle);
  EXPECT_TRUE(user_handle->IsInPrimaryMainFrame());
  EXPECT_EQ(user_handle->GetURL(), url_first);
  EXPECT_FALSE(HistoryToolNavigation::GetForNavigationHandle(*user_handle));

  ui::ActorUiTabControllerInterface* controller =
      ui::ActorUiTabControllerInterface::From(active_tab());
  ASSERT_TRUE(controller);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return controller->GetActiveNavigationConfirmDialogWidgetForTesting() !=
           nullptr;
  }));
  controller->GetActiveNavigationConfirmDialogWidgetForTesting()
      ->widget_delegate()
      ->AsDialogDelegate()
      ->CancelDialog();

  // Stay cancels only the user Back. The tool still finishes its own Back.
  ASSERT_TRUE(tool_back.WaitForNavigationFinished());
  ExpectOkResult(result);
  EXPECT_EQ(web_contents()->GetURL(), main_frame_url);
  EXPECT_EQ(ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0)
                ->GetLastCommittedURL(),
            child_frame_url_1);
}

// As HistoryTool_UserBackDuringIframeBackShowsLeaveConfirmation, but BFCache
// restores the user Back, so ActorCommitDeferringCondition confirms it.
class ActorHistoryToolUserBackFromBFCacheTest
    : public ActorHistoryToolBrowserTest {
 protected:
  struct State {
    GURL url_first;
    GURL main_frame_url;
    GURL child_frame_url_1;
    GURL child_frame_url_2;
    std::optional<TestNavigationManager> tool_back;
    ActResultFuture result;
    std::optional<content::DidStartNavigationObserver> user_back;
  };

  // Commits `url_first` and then `main_frame_url` with a second iframe entry,
  // holds the tool's iframe Back at request start, starts a user Back to
  // `url_first` and waits for its leave confirmation.
  void StartUserBackDuringIframeBack(State& state) {
    state.url_first = embedded_https_test_server().GetURL(
        kDomainA, "/actor/blank.html?start");
    state.main_frame_url = embedded_https_test_server().GetURL(
        kDomainA, "/actor/simple_iframe.html");
    state.child_frame_url_1 =
        embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html");
    state.child_frame_url_2 =
        embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?next");
    ASSERT_TRUE(content::NavigateToURL(web_contents(), state.url_first));
    ASSERT_TRUE(content::NavigateToURL(web_contents(), state.main_frame_url));
    ASSERT_TRUE(WaitForLoadStop(web_contents()));
    RenderFrameHost* child_frame =
        ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0);
    ASSERT_TRUE(child_frame);
    ASSERT_EQ(child_frame->GetLastCommittedURL(), state.child_frame_url_1);
    ASSERT_TRUE(content::NavigateToURLFromRenderer(child_frame,
                                                   state.child_frame_url_2));

    // The fixture suppresses the confirmation for the navigations above.
    ActorTaskTabCloseConfirmDialog::SetSuppressForTesting(false);

    state.tool_back.emplace(web_contents(), state.child_frame_url_1);
    std::unique_ptr<ToolRequest> action = MakeHistoryBackRequest(*active_tab());
    actor_task().Act(ToRequestList(action), state.result.GetCallback());
    ASSERT_TRUE(state.tool_back->WaitForRequestStart());

    state.user_back.emplace(web_contents());
    web_contents()->GetController().GoBack();
    state.user_back->Wait();

    // The tool still waits for its iframe Back.
    ASSERT_TRUE(state.tool_back->GetNavigationHandle());
    ASSERT_FALSE(state.result.IsReady());

    content::NavigationHandle* user_handle =
        state.user_back->navigation_handle();
    ASSERT_TRUE(user_handle);
    EXPECT_TRUE(user_handle->IsServedFromBackForwardCache());
    EXPECT_EQ(user_handle->GetURL(), state.url_first);
    EXPECT_FALSE(HistoryToolNavigation::GetForNavigationHandle(*user_handle));

    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return GetNavigationConfirmDialog() != nullptr; }));
  }

  views::Widget* GetNavigationConfirmDialog() {
    ui::ActorUiTabControllerInterface* controller =
        ui::ActorUiTabControllerInterface::From(active_tab());
    return controller
               ? controller->GetActiveNavigationConfirmDialogWidgetForTesting()
               : nullptr;
  }
};

// Leave restores the page and stops the task.
IN_PROC_BROWSER_TEST_F(ActorHistoryToolUserBackFromBFCacheTest,
                       LeaveDuringIframeBackStopsTask) {
  // This test relies on BFCache so don't run it if it's not available.
  if (!content::BackForwardCache::IsBackForwardCacheFeatureEnabled()) {
    GTEST_SKIP();
  }

  State state;
  ASSERT_NO_FATAL_FAILURE(StartUserBackDuringIframeBack(state));
  GetNavigationConfirmDialog()
      ->widget_delegate()
      ->AsDialogDelegate()
      ->AcceptDialog();

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return state.user_back->navigation_handle() == nullptr; }));
  EXPECT_EQ(web_contents()->GetLastCommittedURL(), state.url_first);
  EXPECT_FALSE(actor_keyed_service().GetTask(task_id_));
}

// Stay cancels the restore with WebContents::Stop(), which also aborts the
// tool's iframe Back. The tool fails before commit, and the task can act again.
IN_PROC_BROWSER_TEST_F(ActorHistoryToolUserBackFromBFCacheTest,
                       StayDuringIframeBackFailsTool) {
  // This test relies on BFCache so don't run it if it's not available.
  if (!content::BackForwardCache::IsBackForwardCacheFeatureEnabled()) {
    GTEST_SKIP();
  }

  State state;
  ASSERT_NO_FATAL_FAILURE(StartUserBackDuringIframeBack(state));
  GetNavigationConfirmDialog()
      ->widget_delegate()
      ->AsDialogDelegate()
      ->CancelDialog();

  // The held iframe Back is never resumed, so only Stop() can end it.
  ExpectErrorResult(state.result,
                    mojom::ActionResultCode::kHistoryFailedBeforeCommit);
  EXPECT_EQ(state.tool_back->GetNavigationHandle(), nullptr);
  EXPECT_FALSE(state.tool_back->was_committed());
  EXPECT_EQ(web_contents()->GetLastCommittedURL(), state.main_frame_url);
  EXPECT_EQ(ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0)
                ->GetLastCommittedURL(),
            state.child_frame_url_2);
  EXPECT_EQ(actor_task().GetState(), ActorTask::State::kReflecting);

  ActResultFuture retry_result;
  std::unique_ptr<ToolRequest> retry = MakeHistoryBackRequest(*active_tab());
  actor_task().Act(ToRequestList(retry), retry_result.GetCallback());
  ExpectOkResult(retry_result);
  EXPECT_EQ(ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0)
                ->GetLastCommittedURL(),
            state.child_frame_url_1);
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Ensure the history tool works correctly when a before unload handler is
// present (but doesn't cause a prompt to show).
IN_PROC_BROWSER_TEST_F(ActorHistoryToolBrowserTest,
                       HistoryTool_HasBeforeUnload) {
  const GURL url_first =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?start");
  const GURL url_second =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?target");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_first));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_second));

  // Add a no-op beforeunload handler. This won't show the prompt but may force
  // the browser to send an event to the renderer to confirm which can change
  // the async path taken by the navigation.
  ASSERT_TRUE(ExecJs(web_contents(),
                     R"JS(
                      addEventListener('beforeunload', () => {});
                      )JS"));

  ActResultFuture result_success;
  std::unique_ptr<ToolRequest> action = MakeHistoryBackRequest(*active_tab());
  actor_task().Act(ToRequestList(action), result_success.GetCallback());
  ExpectOkResult(result_success);
  EXPECT_EQ(web_contents()->GetURL(), url_first);
}

#if !BUILDFLAG(IS_ANDROID)
// With a beforeunload handler, the tool's Back starts only after the handler
// runs, so after GoBack() returns. HistoryTool claims it by navigation ID and
// must tag it before ActorNavigationThrottle runs. BFCache is off, so the
// throttle sees the navigation.
IN_PROC_BROWSER_TEST_F(ActorHistoryToolBrowserTest,
                       HistoryTool_HasBeforeUnloadSkipsLeaveConfirmation) {
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::DisableForTestingReason::
                          TEST_REQUIRES_NO_CACHING);

  const GURL url_first =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?start");
  const GURL url_second =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?target");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_first));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_second));

  ASSERT_TRUE(
      ExecJs(web_contents(), "addEventListener('beforeunload', () => {});"));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return web_contents()->NeedToFireBeforeUnload(); }));

  // The fixture suppresses the confirmation for the navigations above.
  ActorTaskTabCloseConfirmDialog::SetSuppressForTesting(false);

  auto before_unload_mode =
      content::NavigationHandle::BeforeUnloadExecutionMode::kNotBlocked;
  content::DidFinishNavigationObserver navigation_observer(
      web_contents(),
      base::BindLambdaForTesting([&](content::NavigationHandle* handle) {
        if (handle->IsInPrimaryMainFrame() && handle->HasCommitted()) {
          before_unload_mode = handle->GetBeforeUnloadExecutionMode();
        }
      }));

  ActResultFuture result_success;
  std::unique_ptr<ToolRequest> action = MakeHistoryBackRequest(*active_tab());
  actor_task().Act(ToRequestList(action), result_success.GetCallback());
  ExpectOkResult(result_success);

  EXPECT_EQ(web_contents()->GetURL(), url_first);
  // kSync: the navigation waited for the renderer to run beforeunload.
  EXPECT_EQ(before_unload_mode,
            content::NavigationHandle::BeforeUnloadExecutionMode::kSync);
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Test that back navigation from a POST request works as expected.
IN_PROC_BROWSER_TEST_F(ActorHistoryToolBrowserTest, HistoryTool_BackFromPOST) {
  // Ensure BFCache isn't used so the back navigation loads a new document.
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::DisableForTestingReason::
                          TEST_REQUIRES_NO_CACHING);
  const GURL url_a = embedded_https_test_server().GetURL(
      kDomainA, "/actor/history_post_form.html");
  const GURL url_b = embedded_https_test_server().GetURL(
      kDomainA, "/actor/history_post_page_b.html");
  const GURL url_c =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?page_c");

  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_a));
  ASSERT_EQ(web_contents()->GetURL(), url_a);

  // Submit form to go to page B.
  {
    content::TestNavigationObserver nav_observer(web_contents(), 1);
    ASSERT_TRUE(
        ExecJs(web_contents(), "document.getElementById('submit').click();"));
    nav_observer.Wait();
    ASSERT_EQ(web_contents()->GetURL(), url_b);
    ASSERT_TRUE(web_contents()
                    ->GetController()
                    .GetLastCommittedEntry()
                    ->GetHasPostData());
  }

  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_c));
  ASSERT_EQ(web_contents()->GetURL(), url_c);

  {
    // Go back to page B. This should show a POST resubmission page.
    content::TestNavigationObserver back_nav_observer(web_contents(), 1);
    ActResultFuture fut;
    std::unique_ptr<ToolRequest> action = MakeHistoryBackRequest(*active_tab());
    actor_task().Act(ToRequestList(action), fut.GetCallback());
    back_nav_observer.Wait();
    EXPECT_EQ(back_nav_observer.last_net_error_code(), net::ERR_CACHE_MISS);

    // The history tool should see the navigation to the error page as an
    // error.
    const auto& action_results = fut.Get();
    ASSERT_EQ(action_results.size(), 1u);
    const mojom::ActionResultPtr& result =
        action_results[0].tool_result.deprecated_action_result();
    EXPECT_EQ(result->code, mojom::ActionResultCode::kHistoryErrorPage);
    EXPECT_THAT(result->message, testing::HasSubstr("ERR_CACHE_MISS"));

    // We should be on the error page for B. The last committed entry is the
    // error page, which has the URL of B.
    EXPECT_EQ(web_contents()->GetController().GetLastCommittedEntry()->GetURL(),
              url_b);
    EXPECT_EQ(web_contents()->GetURL(), url_b);
    EXPECT_FALSE(web_contents()->GetController().GetPendingEntry());
  }

  // Go back again to page A.
  ActResultFuture fut;
  std::unique_ptr<ToolRequest> action = MakeHistoryBackRequest(*active_tab());
  actor_task().Act(ToRequestList(action), fut.GetCallback());

  // The second back navigation should complete successfully.
  ExpectOkResult(fut);

  EXPECT_EQ(web_contents()->GetURL(), url_a);
}

// Test that forward navigation from a POST request works as expected.
IN_PROC_BROWSER_TEST_F(ActorHistoryToolBrowserTest,
                       HistoryTool_ForwardFromPOST) {
  // Ensure BFCache isn't used so the back navigation loads a new document.
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::DisableForTestingReason::
                          TEST_REQUIRES_NO_CACHING);
  const GURL url_a = embedded_https_test_server().GetURL(
      kDomainA, "/actor/history_post_form.html");
  const GURL url_b = embedded_https_test_server().GetURL(
      kDomainA, "/actor/history_post_page_b.html");
  const GURL url_c =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?page_c");

  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_a));
  ASSERT_EQ(web_contents()->GetURL(), url_a);

  // Submit form to go to page B.
  {
    content::TestNavigationObserver nav_observer(web_contents(), 1);
    ASSERT_TRUE(
        ExecJs(web_contents(), "document.getElementById('submit').click();"));
    nav_observer.Wait();
    ASSERT_EQ(web_contents()->GetURL(), url_b);
    ASSERT_TRUE(web_contents()
                    ->GetController()
                    .GetLastCommittedEntry()
                    ->GetHasPostData());
  }

  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_c));
  ASSERT_EQ(web_contents()->GetURL(), url_c);

  {
    // Go back to page B. This should show a POST resubmission page.
    content::TestNavigationObserver back_nav_observer(web_contents(), 1);
    ActResultFuture fut;
    std::unique_ptr<ToolRequest> action = MakeHistoryBackRequest(*active_tab());
    actor_task().Act(ToRequestList(action), fut.GetCallback());
    back_nav_observer.Wait();
    EXPECT_EQ(back_nav_observer.last_net_error_code(), net::ERR_CACHE_MISS);

    // The history tool should see the navigation to the error page as an
    // error.
    const auto& action_results = fut.Get();
    ASSERT_EQ(action_results.size(), 1u);
    const mojom::ActionResultPtr& result =
        action_results[0].tool_result.deprecated_action_result();
    EXPECT_EQ(result->code, mojom::ActionResultCode::kHistoryErrorPage);
    EXPECT_THAT(result->message, testing::HasSubstr("ERR_CACHE_MISS"));

    // We should be on the error page for B. The last committed entry is the
    // error page, which has the URL of B.
    EXPECT_EQ(web_contents()->GetController().GetLastCommittedEntry()->GetURL(),
              url_b);
    EXPECT_EQ(web_contents()->GetURL(), url_b);
    EXPECT_FALSE(web_contents()->GetController().GetPendingEntry());
  }

  // Go forward to page C.
  ActResultFuture fut;
  std::unique_ptr<ToolRequest> action =
      MakeHistoryForwardRequest(*active_tab());
  actor_task().Act(ToRequestList(action), fut.GetCallback());

  // The forward navigation should complete successfully.
  ExpectOkResult(fut);

  EXPECT_EQ(web_contents()->GetURL(), url_c);
}

// Test that direct navigation from a POST request works as expected.
IN_PROC_BROWSER_TEST_F(ActorHistoryToolBrowserTest,
                       HistoryTool_NavigateFromPOST) {
  // Ensure BFCache isn't used so the back navigation loads a new document.
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::DisableForTestingReason::
                          TEST_REQUIRES_NO_CACHING);
  const GURL url_a = embedded_https_test_server().GetURL(
      kDomainA, "/actor/history_post_form.html");
  const GURL url_b = embedded_https_test_server().GetURL(
      kDomainA, "/actor/history_post_page_b.html");
  const GURL url_c =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?page_c");
  const GURL url_d =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?page_d");

  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_a));
  ASSERT_EQ(web_contents()->GetURL(), url_a);

  // Submit form to go to page B.
  {
    content::TestNavigationObserver nav_observer(web_contents(), 1);
    ASSERT_TRUE(
        ExecJs(web_contents(), "document.getElementById('submit').click();"));
    nav_observer.Wait();
    ASSERT_EQ(web_contents()->GetURL(), url_b);
    ASSERT_TRUE(web_contents()
                    ->GetController()
                    .GetLastCommittedEntry()
                    ->GetHasPostData());
  }

  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_c));
  ASSERT_EQ(web_contents()->GetURL(), url_c);

  {
    // Go back to page B. This should show a POST resubmission page.
    content::TestNavigationObserver back_nav_observer(web_contents(), 1);
    ActResultFuture fut;
    std::unique_ptr<ToolRequest> action = MakeHistoryBackRequest(*active_tab());
    actor_task().Act(ToRequestList(action), fut.GetCallback());
    back_nav_observer.Wait();
    EXPECT_EQ(back_nav_observer.last_net_error_code(), net::ERR_CACHE_MISS);

    // The history tool should see the navigation to the error page as an
    // error.
    const auto& action_results = fut.Get();
    ASSERT_EQ(action_results.size(), 1u);
    const mojom::ActionResultPtr& result =
        action_results[0].tool_result.deprecated_action_result();
    EXPECT_EQ(result->code, mojom::ActionResultCode::kHistoryErrorPage);
    EXPECT_THAT(result->message, testing::HasSubstr("ERR_CACHE_MISS"));

    // We should be on the error page for B. The last committed entry is the
    // error page, which has the URL of B.
    EXPECT_EQ(web_contents()->GetController().GetLastCommittedEntry()->GetURL(),
              url_b);
    EXPECT_EQ(web_contents()->GetURL(), url_b);
    EXPECT_FALSE(web_contents()->GetController().GetPendingEntry());
  }

  // Navigate directly to page D.
  ActResultFuture fut;
  std::unique_ptr<ToolRequest> action =
      MakeNavigateRequest(*active_tab(), url_d.spec());
  actor_task().Act(ToRequestList(action), fut.GetCallback());

  // The navigation should complete successfully.
  ExpectOkResult(fut);

  EXPECT_EQ(web_contents()->GetURL(), url_d);
}

// Ensure that when navigating to a new document, the history tool delays
// completion until the new page has fired the load event.
IN_PROC_BROWSER_TEST_F(ActorHistoryToolBrowserTest,
                       HistoryTool_DelaysUntilLoad) {
  // Ensure BFCache isn't used so the back navigation loads a new document.
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::DisableForTestingReason::
                          TEST_REQUIRES_NO_CACHING);

  const GURL url_first = embedded_https_test_server().GetURL(
      kDomainA, "/actor/simple_iframe.html?start");
  const GURL url_second = embedded_https_test_server().GetURL(
      kDomainA, "/actor/simple_iframe.html?target");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_first));
  const GURL url_subframe =
      ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0)
          ->GetLastCommittedURL();

  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_second));

  TestNavigationManager subframe_manager(web_contents(), url_subframe);
  TestNavigationManager main_manager(web_contents(), url_first);

  ActResultFuture result;
  std::unique_ptr<ToolRequest> action = MakeHistoryBackRequest(*active_tab());
  actor_task().Act(ToRequestList(action), result.GetCallback());

  // Wait for the main frame navigation to finish and for the main document to
  // reach DOMContentLoaded and for a frame to be presented.
  ASSERT_TRUE(main_manager.WaitForNavigationFinished());
  ASSERT_TRUE(WaitForDOMContentLoaded(main_frame()));
  WaitForCopyableViewInWebContents(web_contents());

  // Prevent the subframe response from being processed.
  ASSERT_TRUE(subframe_manager.WaitForResponse());

  EXPECT_FALSE(result.IsReady());
  TinyWait();
  EXPECT_FALSE(result.IsReady());
  ASSERT_FALSE(web_contents()->IsDocumentOnLoadCompletedInPrimaryMainFrame());

  // Unblocking the subframe response will allow the page to fire the load event
  // and complete the tool request.
  ASSERT_TRUE(subframe_manager.WaitForNavigationFinished());
  ExpectOkResult(result);
}

// Test that the history tool correctly adds the acted on tab to the task's set
// of tabs. Uses reload, since nothing is shared to go back to yet.
IN_PROC_BROWSER_TEST_F(ActorHistoryToolTaskBoundaryBrowserTest,
                       HistoryTool_RecordActingOnTask) {
  ASSERT_TRUE(actor_task().GetActorSurfaces().empty());

  const GURL url =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_TRUE(actor_task().GetActorSurfaces().empty());

  ActResultFuture result_success;
  std::unique_ptr<ToolRequest> action =
      MakeReloadPageRequest(*active_tab(), /*bypass_cache=*/false);
  actor_task().Act(ToRequestList(action), result_success.GetCallback());
  ExpectOkResult(result_success);
  EXPECT_EQ(actor_task().GetActorSurfaces().size(), 1ul);
  EXPECT_TRUE(actor_task().GetActorSurfaces().contains(
      ActorSurfaceHandle::From(active_tab()->GetHandle())));
}

// Test that the history tool fails validation if the destination URL is
// blocked.
IN_PROC_BROWSER_TEST_F(ActorHistoryToolBrowserTest,
                       HistoryTool_BackToBlockedUrlFailsValidation) {
  // Use a non-localhost hostname to ensure the site policy check is exercised.
  const GURL url_a =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?a");
  const GURL url_blocked = embedded_https_test_server().GetURL(
      "blocked.example.com", "/actor/blank.html?blocked");
  const GURL url_c =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?c");

  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_a));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_blocked));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_c));

  // Attempting a back navigation to the blocked URL should fail validation.
  ActResultFuture fut;
  std::unique_ptr<ToolRequest> action = MakeHistoryBackRequest(*active_tab());
  actor_task().Act(ToRequestList(action), fut.GetCallback());
  ExpectErrorResult(fut, mojom::ActionResultCode::kUrlBlocked);

  // The browser should remain on the current page.
  EXPECT_EQ(web_contents()->GetURL(), url_c);
}

// Test that the history tool fails validation when going back skips an
// unactivated entry and lands on a blocked URL.
IN_PROC_BROWSER_TEST_F(
    ActorHistoryToolBrowserTest,
    HistoryTool_BackSkipsUnactivatedEntryToBlockedUrlFailsValidation) {
  const GURL url_blocked = embedded_https_test_server().GetURL(
      "blocked.example.com", "/actor/blank.html?blocked");
  const GURL url_a =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?a");
  const GURL url_b =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?b");

  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_blocked));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_a));
  // Navigate from the renderer without a user gesture so that `url_a` is marked
  // to be skipped on back/forward UI.
  ASSERT_TRUE(content::NavigateToURLFromRendererWithoutUserGesture(
      web_contents(), url_b));

  content::NavigationController& controller = web_contents()->GetController();
  ASSERT_TRUE(controller.GetEntryAtOffset(-1));
  ASSERT_EQ(controller.GetEntryAtOffset(-1)->GetURL(), url_a);
  std::optional<int> back_index = controller.GetIndexForGoBack();
  ASSERT_TRUE(back_index.has_value());
  ASSERT_EQ(controller.GetEntryAtIndex(*back_index)->GetURL(), url_blocked);

  // Attempting a back navigation skips `url_a` and targets `url_blocked`, so
  // validation should fail.
  ActResultFuture fut;
  std::unique_ptr<ToolRequest> action = MakeHistoryBackRequest(*active_tab());
  actor_task().Act(ToRequestList(action), fut.GetCallback());
  ExpectErrorResult(fut, mojom::ActionResultCode::kUrlBlocked);

  EXPECT_EQ(web_contents()->GetURL(), url_b);
}

// Test that the history tool fails validation when going forward skips an
// unactivated entry and lands on a blocked URL.
IN_PROC_BROWSER_TEST_F(
    ActorHistoryToolTaskBoundaryBrowserTest,
    HistoryTool_ForwardSkipsUnactivatedEntryToBlockedUrlFailsValidation) {
  const GURL url_a =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?a");
  const GURL url_b =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?b");
  const GURL url_blocked = embedded_https_test_server().GetURL(
      "blocked.example.com", "/actor/blank.html?blocked");

  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_a));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_b));
  // Navigate from the renderer without a user gesture so that `url_b` is marked
  // to be skipped on back/forward UI. Do it before the tab joins the task, so
  // actor gating doesn't block it; joining there shares `url_blocked`.
  ASSERT_TRUE(content::NavigateToURLFromRendererWithoutUserGesture(
      web_contents(), url_blocked));
  AddActiveTabToTask();

  // Navigate back to `url_a` (skipping `url_b`).
  GoBack();
  ASSERT_EQ(web_contents()->GetURL(), url_a);

  content::NavigationController& controller = web_contents()->GetController();
  ASSERT_TRUE(controller.GetEntryAtOffset(1));
  ASSERT_EQ(controller.GetEntryAtOffset(1)->GetURL(), url_b);
  std::optional<int> forward_index = controller.GetIndexForGoForward();
  ASSERT_TRUE(forward_index.has_value());
  ASSERT_EQ(controller.GetEntryAtIndex(*forward_index)->GetURL(), url_blocked);

  // Attempting a forward navigation skips `url_b` and targets `url_blocked`, so
  // validation should fail.
  ActResultFuture fut;
  std::unique_ptr<ToolRequest> action =
      MakeHistoryForwardRequest(*active_tab());
  actor_task().Act(ToRequestList(action), fut.GetCallback());
  ExpectErrorResult(fut, mojom::ActionResultCode::kUrlBlocked);

  EXPECT_EQ(web_contents()->GetURL(), url_a);
}

// Test that the history tool succeeds when going back and forward skips an
// unactivated blocked entry and lands on an allowed URL.
IN_PROC_BROWSER_TEST_F(
    ActorHistoryToolBrowserTest,
    HistoryTool_BackAndForwardSkipsBlockedEntryToAllowedUrlSucceeds) {
  const GURL url_a =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?a");
  const GURL url_blocked = embedded_https_test_server().GetURL(
      "blocked.example.com", "/actor/blank.html?blocked");
  const GURL url_c =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?c");

  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_a));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_blocked));
  // Navigate from the renderer without a user gesture so that `url_blocked` is
  // marked to be skipped on back/forward UI.
  ASSERT_TRUE(content::NavigateToURLFromRendererWithoutUserGesture(
      web_contents(), url_c));

  content::NavigationController& controller = web_contents()->GetController();
  ASSERT_TRUE(controller.GetEntryAtOffset(-1));
  ASSERT_EQ(controller.GetEntryAtOffset(-1)->GetURL(), url_blocked);
  std::optional<int> back_index = controller.GetIndexForGoBack();
  ASSERT_TRUE(back_index.has_value());
  ASSERT_EQ(controller.GetEntryAtIndex(*back_index)->GetURL(), url_a);

  {
    ActResultFuture result_success;
    std::unique_ptr<ToolRequest> action = MakeHistoryBackRequest(*active_tab());
    actor_task().Act(ToRequestList(action), result_success.GetCallback());
    ExpectOkResult(result_success);
    EXPECT_EQ(web_contents()->GetURL(), url_a);
  }

  ASSERT_TRUE(controller.GetEntryAtOffset(1));
  ASSERT_EQ(controller.GetEntryAtOffset(1)->GetURL(), url_blocked);
  std::optional<int> forward_index = controller.GetIndexForGoForward();
  ASSERT_TRUE(forward_index.has_value());
  ASSERT_EQ(controller.GetEntryAtIndex(*forward_index)->GetURL(), url_c);

  {
    ActResultFuture result_success;
    std::unique_ptr<ToolRequest> action =
        MakeHistoryForwardRequest(*active_tab());
    actor_task().Act(ToRequestList(action), result_success.GetCallback());
    ExpectOkResult(result_success);
    EXPECT_EQ(web_contents()->GetURL(), url_c);
  }
}

// Test that going back fails with kHistoryNoBackEntries when all prior entries
// are skippable, rather than validating a skippable entry.
IN_PROC_BROWSER_TEST_F(ActorHistoryToolBrowserTest,
                       HistoryTool_BackAllEntriesSkippableFailsNoBackEntries) {
  const GURL url_blocked = embedded_https_test_server().GetURL(
      "blocked.example.com", "/actor/blank.html?blocked");
  const GURL url_b =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?b");

  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_blocked));
  web_contents()->GetController().PruneAllButLastCommitted();
  ASSERT_TRUE(content::NavigateToURLFromRendererWithoutUserGesture(
      web_contents(), url_b));

  content::NavigationController& controller = web_contents()->GetController();
  ASSERT_TRUE(controller.GetEntryAtOffset(-1));
  ASSERT_EQ(controller.GetEntryAtOffset(-1)->GetURL(), url_blocked);
  ASSERT_FALSE(controller.CanGoBack());
  ASSERT_FALSE(controller.GetIndexForGoBack().has_value());

  ActResultFuture fut;
  std::unique_ptr<ToolRequest> action = MakeHistoryBackRequest(*active_tab());
  actor_task().Act(ToRequestList(action), fut.GetCallback());
  ExpectErrorResult(fut, mojom::ActionResultCode::kHistoryNoBackEntries);

  EXPECT_EQ(web_contents()->GetURL(), url_b);
}

// Basic test of the HistoryTool reloading page.
IN_PROC_BROWSER_TEST_F(ActorHistoryToolBrowserTest, HistoryTool_Reload) {
  const GURL url = embedded_test_server()->GetURL("/actor/blank.html?reload");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  content::TestNavigationObserver observer(web_contents(), 1);
  content::NavigationHandleObserver handle_observer(web_contents(), url);
  ActResultFuture result_success;
  std::unique_ptr<ToolRequest> action =
      MakeReloadPageRequest(*active_tab(), /*bypass_cache=*/false);
  actor_task().Act(ToRequestList(action), result_success.GetCallback());
  ExpectOkResult(result_success);

  observer.Wait();
  EXPECT_EQ(web_contents()->GetURL(), url);
  EXPECT_EQ(handle_observer.reload_type(), content::ReloadType::NORMAL);
}

// Test of the HistoryTool reloading page bypassing cache.
IN_PROC_BROWSER_TEST_F(ActorHistoryToolBrowserTest,
                       HistoryTool_ReloadBypassingCache) {
  const GURL url = embedded_test_server()->GetURL("/actor/blank.html?nocache");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  content::TestNavigationObserver observer(web_contents(), 1);
  content::NavigationHandleObserver handle_observer(web_contents(), url);
  ActResultFuture result_success;
  std::unique_ptr<ToolRequest> action =
      MakeReloadPageRequest(*active_tab(), /*bypass_cache=*/true);
  actor_task().Act(ToRequestList(action), result_success.GetCallback());
  ExpectOkResult(result_success);

  observer.Wait();
  EXPECT_EQ(web_contents()->GetURL(), url);
  EXPECT_EQ(handle_observer.reload_type(),
            content::ReloadType::BYPASSING_CACHE);
}

// Ensure the history reload tool works correctly when a beforeunload handler is
// present on the page.
IN_PROC_BROWSER_TEST_F(ActorHistoryToolBrowserTest,
                       HistoryTool_ReloadBeforeUnload) {
  const GURL url =
      embedded_test_server()->GetURL("/actor/blank.html?beforeunload");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  // Add a no-op beforeunload handler.
  ASSERT_TRUE(ExecJs(web_contents(),
                     R"JS(
                      addEventListener('beforeunload', () => {});
                      )JS"));

  content::TestNavigationObserver observer(web_contents(), 1);
  ActResultFuture result_success;
  std::unique_ptr<ToolRequest> action =
      MakeReloadPageRequest(*active_tab(), /*bypass_cache=*/false);
  actor_task().Act(ToRequestList(action), result_success.GetCallback());
  ExpectOkResult(result_success);

  observer.Wait();
  EXPECT_EQ(web_contents()->GetURL(), url);
}

// Test that reloading an initial blank entry fails validation.
IN_PROC_BROWSER_TEST_F(ActorHistoryToolBrowserTest,
                       HistoryTool_ReloadInitialBlankPage) {
  // A newly created WebContents has an initial blank entry.
  std::unique_ptr<content::WebContents> new_contents_ptr =
      content::WebContents::Create(
          content::WebContents::CreateParams(browser()->GetProfile()));
  content::WebContents* new_contents = new_contents_ptr.get();
  browser()->GetTabStripModel()->AppendWebContents(std::move(new_contents_ptr),
                                                   /*foreground=*/true);
  tabs::TabInterface* new_tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_EQ(new_tab->GetContents(), new_contents);
  ASSERT_TRUE(new_contents->GetController().GetLastCommittedEntry());
  ASSERT_TRUE(
      new_contents->GetController().GetLastCommittedEntry()->IsInitialEntry());

  ActResultFuture fut;
  std::unique_ptr<ToolRequest> action =
      MakeReloadPageRequest(*new_tab, /*bypass_cache=*/false);
  actor_task().Act(ToRequestList(action), fut.GetCallback());
  ExpectErrorResult(fut, mojom::ActionResultCode::kHistoryNoNavigationsCreated);
}

// Test that reloading a page resets DOM modifications.
IN_PROC_BROWSER_TEST_F(ActorHistoryToolBrowserTest,
                       HistoryTool_ReloadDOMReset) {
  const GURL url = embedded_test_server()->GetURL("/actor/blank.html?domreset");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  // Modify the DOM content.
  ASSERT_TRUE(
      ExecJs(web_contents(), "document.body.innerText = 'modified_content';"));
  EXPECT_EQ(content::EvalJs(web_contents(), "document.body.innerText"),
            "modified_content");

  content::TestNavigationObserver observer(web_contents(), 1);
  ActResultFuture result_success;
  std::unique_ptr<ToolRequest> action =
      MakeReloadPageRequest(*active_tab(), /*bypass_cache=*/false);
  actor_task().Act(ToRequestList(action), result_success.GetCallback());
  ExpectOkResult(result_success);

  observer.Wait();
  EXPECT_NE(content::EvalJs(web_contents(), "document.body.innerText"),
            "modified_content");
}

// Test that the history reload tool fails validation if the destination URL is
// blocked.
IN_PROC_BROWSER_TEST_F(ActorHistoryToolBrowserTest,
                       HistoryTool_ReloadTargetUrlRestriction) {
  const GURL url_blocked = embedded_test_server()->GetURL(
      "blocked.example.com", "/actor/blank.html?blocked");

  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_blocked));

  // Attempting a reload on the blocked URL should fail validation.
  ActResultFuture fut;
  std::unique_ptr<ToolRequest> action =
      MakeReloadPageRequest(*active_tab(), /*bypass_cache=*/false);
  actor_task().Act(ToRequestList(action), fut.GetCallback());
  ExpectErrorResult(fut, mojom::ActionResultCode::kUrlBlocked);
}

// Task boundary tests: history built before the tab joins isn't shared.

// Back into history that predates the task fails without navigating.
IN_PROC_BROWSER_TEST_F(ActorHistoryToolTaskBoundaryBrowserTest,
                       BackIntoPreTaskHistoryBlocked) {
  const GURL url_secret = embedded_https_test_server().GetURL(
      kDomainA, "/actor/blank.html?code=secret");
  const GURL url_start =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?start");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_secret));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  AddActiveTabToTask();

  ActResultFuture result;
  std::unique_ptr<ToolRequest> action = MakeHistoryBackRequest(*active_tab());
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kHistoryEntryNotShared);
  EXPECT_EQ(web_contents()->GetURL(), url_start);
}

// Back works up to the task's start entry, but not past it.
IN_PROC_BROWSER_TEST_F(ActorHistoryToolTaskBoundaryBrowserTest,
                       BackWithinTaskAllowedUntilTaskStart) {
  const GURL url_secret = embedded_https_test_server().GetURL(
      kDomainA, "/actor/blank.html?code=secret");
  const GURL url_start =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?start");
  const GURL url_in_task =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?task");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_secret));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));

  {
    ActResultFuture result;
    std::unique_ptr<ToolRequest> action =
        MakeNavigateRequest(*active_tab(), url_in_task.spec());
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);
    ASSERT_EQ(web_contents()->GetURL(), url_in_task);
  }

  {
    ActResultFuture result;
    std::unique_ptr<ToolRequest> action = MakeHistoryBackRequest(*active_tab());
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);
    EXPECT_EQ(web_contents()->GetURL(), url_start);
  }

  {
    ActResultFuture result;
    std::unique_ptr<ToolRequest> action = MakeHistoryBackRequest(*active_tab());
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectErrorResult(result, mojom::ActionResultCode::kHistoryEntryNotShared);
    EXPECT_EQ(web_contents()->GetURL(), url_start);
  }

  // Forward to the entry reached in the task still works.
  {
    ActResultFuture result;
    std::unique_ptr<ToolRequest> action =
        MakeHistoryForwardRequest(*active_tab());
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);
    EXPECT_EQ(web_contents()->GetURL(), url_in_task);
  }
}

// Forward into history that predates the task fails without navigating.
IN_PROC_BROWSER_TEST_F(ActorHistoryToolTaskBoundaryBrowserTest,
                       ForwardIntoPreTaskHistoryBlocked) {
  const GURL url_start =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?start");
  const GURL url_secret = embedded_https_test_server().GetURL(
      kDomainA, "/actor/blank.html?code=secret");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_secret));
  GoBack();
  ASSERT_EQ(web_contents()->GetURL(), url_start);
  AddActiveTabToTask();

  ActResultFuture result;
  std::unique_ptr<ToolRequest> action =
      MakeHistoryForwardRequest(*active_tab());
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kHistoryEntryNotShared);
  EXPECT_EQ(web_contents()->GetURL(), url_start);
}

// A pre-task same-document entry (e.g. an OAuth token fragment) is blocked.
IN_PROC_BROWSER_TEST_F(ActorHistoryToolTaskBoundaryBrowserTest,
                       BackIntoPreTaskSameDocumentEntryBlocked) {
  const GURL url_secret = embedded_https_test_server().GetURL(
      kDomainA, "/actor/blank.html#access_token=secret");
  const GURL url_start =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html#home");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_secret));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  AddActiveTabToTask();

  ActResultFuture result;
  std::unique_ptr<ToolRequest> action = MakeHistoryBackRequest(*active_tab());
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kHistoryEntryNotShared);
  EXPECT_EQ(web_contents()->GetURL(), url_start);
}

// An entry the page goes back to by itself under actor control is shared.
IN_PROC_BROWSER_TEST_F(ActorHistoryToolTaskBoundaryBrowserTest,
                       PageInitiatedTraversalSharesEntry) {
  const GURL url_before =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?before");
  const GURL url_start =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?start");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_before));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  AddActiveTabToTask();

  // The page goes back by itself while the actor controls the tab.
  content::TestNavigationObserver page_back_observer(web_contents());
  ASSERT_TRUE(ExecJs(web_contents(), "history.back();"));
  page_back_observer.Wait();
  ASSERT_EQ(web_contents()->GetURL(), url_before);

  {
    ActResultFuture result;
    std::unique_ptr<ToolRequest> action =
        MakeHistoryForwardRequest(*active_tab());
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);
    ASSERT_EQ(web_contents()->GetURL(), url_start);
  }

  {
    ActResultFuture result;
    std::unique_ptr<ToolRequest> action = MakeHistoryBackRequest(*active_tab());
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);
    EXPECT_EQ(web_contents()->GetURL(), url_before);
  }
}

// Back that would skip past the task's start entry is blocked.
IN_PROC_BROWSER_TEST_F(ActorHistoryToolTaskBoundaryBrowserTest,
                       BackSkippingPastTaskStartBlocked) {
  const GURL url_secret = embedded_https_test_server().GetURL(
      kDomainA, "/actor/blank.html?code=secret");
  const GURL url_start =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?start");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_secret));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  AddActiveTabToTask();

  // Without a user gesture, this marks the start entry skippable.
  ASSERT_TRUE(ExecJs(web_contents(), "history.pushState({}, '', '?pushed');",
                     content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  const GURL url_pushed = web_contents()->GetURL();

  ActResultFuture result;
  std::unique_ptr<ToolRequest> action = MakeHistoryBackRequest(*active_tab());
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kHistoryEntryNotShared);
  EXPECT_EQ(web_contents()->GetURL(), url_pushed);
}

// Of the pages visited while paused, only the one current at resume is shared.
IN_PROC_BROWSER_TEST_F(ActorHistoryToolTaskBoundaryBrowserTest,
                       UserNavigationWhilePausedSharesOnlyEntryAtResume) {
  const GURL url_start =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?start");
  const GURL url_user_left = embedded_https_test_server().GetURL(
      kDomainA, "/actor/blank.html?code=secret");
  const GURL url_at_resume =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?resume");
  const GURL url_in_task =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?task");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  AddActiveTabToTask();

  actor_task().Pause(/*from_actor=*/false);
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_user_left));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_at_resume));
  actor_task().Resume();

  {
    ActResultFuture result;
    std::unique_ptr<ToolRequest> action =
        MakeNavigateRequest(*active_tab(), url_in_task.spec());
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);
    ASSERT_EQ(web_contents()->GetURL(), url_in_task);
  }

  // The page that was current at resume is shared...
  {
    ActResultFuture result;
    std::unique_ptr<ToolRequest> action = MakeHistoryBackRequest(*active_tab());
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);
    ASSERT_EQ(web_contents()->GetURL(), url_at_resume);
  }

  // ...but the page the user left while the task was paused isn't.
  {
    ActResultFuture result;
    std::unique_ptr<ToolRequest> action = MakeHistoryBackRequest(*active_tab());
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectErrorResult(result, mojom::ActionResultCode::kHistoryEntryNotShared);
    EXPECT_EQ(web_contents()->GetURL(), url_at_resume);
  }
}

// Reloading the entry the task started on is allowed.
IN_PROC_BROWSER_TEST_F(ActorHistoryToolTaskBoundaryBrowserTest,
                       ReloadTaskStartEntryAllowed) {
  const GURL url_secret = embedded_https_test_server().GetURL(
      kDomainA, "/actor/blank.html?code=secret");
  const GURL url_start =
      embedded_https_test_server().GetURL(kDomainA, "/actor/blank.html?start");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_secret));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  AddActiveTabToTask();

  ActResultFuture result;
  std::unique_ptr<ToolRequest> action =
      MakeReloadPageRequest(*active_tab(), /*bypass_cache=*/false);
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);
  EXPECT_EQ(web_contents()->GetURL(), url_start);
}

}  // namespace
}  // namespace actor
