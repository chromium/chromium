// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>

#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/enterprise_policy_checker.h"
#include "chrome/browser/actor/tab_observation_strategy.h"
#include "chrome/browser/actor/tools/open_url_tool_request.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/common/actor.mojom.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/url_loader_interceptor.h"
#include "net/base/net_errors.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
#else
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "components/sessions/core/tab_restore_service.h"
#endif

namespace actor {

namespace {

// Parameterized on `open_in_new_tab`, so behavior shared by both modes is
// tested in each.
class ActorOpenUrlToolBrowserTest : public ActorToolsTest,
                                    public testing::WithParamInterface<bool> {
 public:
  ActorOpenUrlToolBrowserTest() {
    scoped_feature_list_.InitAndEnableFeatureWithParameters(
        kGlicCrossOriginNavigationGating,
        {{kGlicConfirmNavigationToNewOrigins.name, "true"}});
  }
  ~ActorOpenUrlToolBrowserTest() override = default;

  void SetUpOnMainThread() override {
    ActorToolsTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(embedded_https_test_server().Start());

    // Navigation confirmation request handler is stubbed and always returns
    // `true`. This reflects the behavior of TtcActorTaskDelegate now that
    // OpenUrl does not implicitly grant the agent the ability to navigate to a
    // new origin.
    StubNavigationConfirmationRequest(/*permission_granted=*/true);
  }

  bool OpenInNewTab() const { return GetParam(); }

  std::unique_ptr<ToolRequest> MakeOpenUrlRequest(tabs::TabInterface& tab,
                                                  const GURL& url) {
    return std::make_unique<OpenUrlToolRequest>(
        ActorSurfaceHandle::From(tab.GetHandle()), url,
        OpenInNewTab() ? OpenUrlToolRequest::TargetTab::kNewForegroundTab
                       : OpenUrlToolRequest::TargetTab::kExistingTab);
  }

  // Returns the tab that the tool navigated: `source_tab` in current-tab mode,
  // or the new tab otherwise. In new-tab mode, also checks that exactly one
  // foreground tab was created in `source_tab`'s window, that it was added to
  // the task, and that `source_tab` still shows `source_url`.
  tabs::TabInterface* GetNavigatedTab(tabs::TabInterface* source_tab,
                                      const GURL& source_url,
                                      int initial_tab_count) {
    if (!OpenInNewTab()) {
      EXPECT_EQ(tab_list()->GetTabCount(), initial_tab_count);
      return source_tab;
    }
    EXPECT_EQ(tab_list()->GetTabCount(), initial_tab_count + 1);
    tabs::TabInterface* new_tab = tab_list()->GetActiveTab();
    if (!new_tab) {
      ADD_FAILURE() << "No active tab";
      return nullptr;
    }
    EXPECT_NE(new_tab, source_tab);
    EXPECT_EQ(new_tab->GetBrowserWindowInterface(),
              source_tab->GetBrowserWindowInterface());
    EXPECT_TRUE(actor_task().HasActorSurface(
        ActorSurfaceHandle::From(new_tab->GetHandle())));
    EXPECT_EQ(source_tab->GetContents()->GetLastCommittedURL(), source_url);
    return new_tab;
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

std::string OpenUrlModeName(const testing::TestParamInfo<bool>& info) {
  return info.param ? "NewTab" : "CurrentTab";
}

INSTANTIATE_TEST_SUITE_P(All,
                         ActorOpenUrlToolBrowserTest,
                         testing::Bool(),
                         &OpenUrlModeName);

// The URL is opened in the given tab, or in a new foreground tab in the given
// tab's window that is added to the task.
IN_PROC_BROWSER_TEST_P(ActorOpenUrlToolBrowserTest, OpenUrl) {
  const GURL url_start = embedded_https_test_server().GetURL(
      "example.com", "/actor/blank.html?start");
  const GURL url_target = embedded_https_test_server().GetURL(
      "example.com", "/actor/blank.html?target");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  const int initial_tab_count = tab_list()->GetTabCount();
  tabs::TabInterface* source_tab = active_tab();

  base::HistogramTester histograms;
  std::unique_ptr<ToolRequest> action =
      MakeOpenUrlRequest(*source_tab, url_target);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  histograms.ExpectTotalCount("Actor.Tools.ExecutionDuration.OpenUrlValidate",
                              0);
  const ActorSurfaceHandle source_surface =
      ActorSurfaceHandle::From(source_tab->GetHandle());
  EXPECT_EQ(result.GetStrategy().GetScreenshotPolicy(source_surface),
            ScreenshotPolicy::kRequested);
  EXPECT_EQ(result.GetStrategy().GetPageContentExtractionPolicy(source_surface),
            PageContentExtractionPolicy::kRequested);

  tabs::TabInterface* navigated_tab =
      GetNavigatedTab(source_tab, url_start, initial_tab_count);
  ASSERT_TRUE(navigated_tab);
  EXPECT_EQ(navigated_tab->GetContents()->GetLastCommittedURL(), url_target);
}

// A cross-origin destination is still allowed under navigation gating because
// the `NavigationConfirmationRequest` handler is stubbed to fail-open without
// GLIC.
IN_PROC_BROWSER_TEST_P(ActorOpenUrlToolBrowserTest, CrossOrigin) {
  const GURL url_start =
      embedded_https_test_server().GetURL("/actor/blank.html?start");
  const GURL url_target = embedded_https_test_server().GetURL(
      "example.com", "/actor/blank.html?target");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  const int initial_tab_count = tab_list()->GetTabCount();
  tabs::TabInterface* source_tab = active_tab();

  std::unique_ptr<ToolRequest> action =
      MakeOpenUrlRequest(*source_tab, url_target);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  tabs::TabInterface* navigated_tab =
      GetNavigatedTab(source_tab, url_start, initial_tab_count);
  ASSERT_TRUE(navigated_tab);
  EXPECT_EQ(navigated_tab->GetContents()->GetLastCommittedURL(), url_target);
}

// If the navigation fails, the error is reported. In new-tab mode, the new tab
// is left open and stays in the task.
IN_PROC_BROWSER_TEST_P(ActorOpenUrlToolBrowserTest, NavigationFails) {
  const GURL url_start = embedded_https_test_server().GetURL(
      "example.com", "/actor/blank.html?start");
  const GURL url_target =
      embedded_https_test_server().GetURL("example.com", "/actor/link.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  const int initial_tab_count = tab_list()->GetTabCount();
  tabs::TabInterface* source_tab = active_tab();

  std::unique_ptr<content::URLLoaderInterceptor> interceptor =
      content::URLLoaderInterceptor::SetupRequestFailForURL(url_target,
                                                            net::ERR_FAILED);

  std::unique_ptr<ToolRequest> action =
      MakeOpenUrlRequest(*source_tab, url_target);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result,
                    mojom::ActionResultCode::kNavigateCommittedErrorPage);

  tabs::TabInterface* navigated_tab =
      GetNavigatedTab(source_tab, url_start, initial_tab_count);
  ASSERT_TRUE(navigated_tab);
  EXPECT_TRUE(
      navigated_tab->GetContents()->GetPrimaryMainFrame()->IsErrorDocument());
}

// An invalid URL is rejected without navigating or creating a tab.
IN_PROC_BROWSER_TEST_P(ActorOpenUrlToolBrowserTest, InvalidUrl) {
  const GURL url_start = embedded_https_test_server().GetURL(
      "example.com", "/actor/blank.html?start");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  const int initial_tab_count = tab_list()->GetTabCount();

  std::unique_ptr<ToolRequest> action =
      MakeOpenUrlRequest(*active_tab(), GURL("not a url"));
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kNavigateInvalidUrl);

  EXPECT_EQ(tab_list()->GetTabCount(), initial_tab_count);
  EXPECT_EQ(web_contents()->GetLastCommittedURL(), url_start);
}

class ActorOpenUrlToolNoGatingBrowserTest : public ActorOpenUrlToolBrowserTest {
 public:
  ActorOpenUrlToolNoGatingBrowserTest() {
    scoped_feature_list_.InitAndDisableFeature(
        kGlicCrossOriginNavigationGating);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         ActorOpenUrlToolNoGatingBrowserTest,
                         testing::Bool(),
                         &OpenUrlModeName);

// Without navigation gating, a blocked destination fails validation without
// navigating or creating a tab.
IN_PROC_BROWSER_TEST_P(ActorOpenUrlToolNoGatingBrowserTest, BlockedUrl) {
  const GURL url_start =
      embedded_https_test_server().GetURL("/actor/blank.html?start");
  const GURL url_target = embedded_https_test_server().GetURL(
      "blocked.example.com", "/actor/blank.html?target");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  const int initial_tab_count = tab_list()->GetTabCount();

  std::unique_ptr<ToolRequest> action =
      MakeOpenUrlRequest(*active_tab(), url_target);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kUrlBlocked);

  EXPECT_EQ(tab_list()->GetTabCount(), initial_tab_count);
  EXPECT_EQ(web_contents()->GetLastCommittedURL(), url_start);
}

class ActorOpenUrlToolExplicitGrantRequiredBrowserTest
    : public ActorOpenUrlToolBrowserTest {
 public:
  void SetUpOnMainThread() override {
    ActorOpenUrlToolBrowserTest::SetUpOnMainThread();

    // Tests that some navigations are blocked when the navigation confirmation
    // handler always returns `false`.
    StubNavigationConfirmationRequest(/*permission_granted=*/false);
  }
};

// Tests a same-origin navigation is ok as long as it is in the same tab.
IN_PROC_BROWSER_TEST_P(ActorOpenUrlToolExplicitGrantRequiredBrowserTest,
                       OpenUrlBlockedInNewTab) {
  const GURL url_start = embedded_https_test_server().GetURL(
      "example.com", "/actor/blank.html?start");
  const GURL url_target = embedded_https_test_server().GetURL(
      "example.com", "/actor/blank.html?target");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  tabs::TabInterface* source_tab = active_tab();

  std::unique_ptr<ToolRequest> action =
      MakeOpenUrlRequest(*source_tab, url_target);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  if (OpenInNewTab()) {
    ExpectErrorResult(result,
                      mojom::ActionResultCode::kTriggeredNavigationBlocked);
  } else {
    ExpectOkResult(result);
  }
}

// Tests a cross-origin navigation is blocked.
IN_PROC_BROWSER_TEST_P(ActorOpenUrlToolExplicitGrantRequiredBrowserTest,
                       CrossSiteOpenUrlBlocked) {
  const GURL url_start =
      embedded_https_test_server().GetURL("foo.com", "/actor/blank.html?start");
  const GURL url_target = embedded_https_test_server().GetURL(
      "bar.com", "/actor/blank.html?target");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  tabs::TabInterface* source_tab = active_tab();

  std::unique_ptr<ToolRequest> action =
      MakeOpenUrlRequest(*source_tab, url_target);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result,
                    mojom::ActionResultCode::kTriggeredNavigationBlocked);
}

INSTANTIATE_TEST_SUITE_P(All,
                         ActorOpenUrlToolExplicitGrantRequiredBrowserTest,
                         testing::Bool(),
                         &OpenUrlModeName);

class ActorOpenUrlToolImplicitGrantBrowserTest
    : public ActorOpenUrlToolExplicitGrantRequiredBrowserTest {
 public:
  ActorOpenUrlToolImplicitGrantBrowserTest() {
    scoped_feature_list_.InitAndEnableFeatureWithParameters(
        kGlicCrossOriginNavigationGating,
        {{kGlicConfirmNavigationToNewOrigins.name, "true"},
         {kGlicAllowImplicitToolOriginGrants.name, "true"}});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_P(ActorOpenUrlToolImplicitGrantBrowserTest,
                       CrossSiteOpenUrlAllowedByImplicitGrant) {
  const GURL url_start =
      embedded_https_test_server().GetURL("foo.com", "/actor/blank.html?start");
  const GURL url_target = embedded_https_test_server().GetURL(
      "bar.com", "/actor/blank.html?target");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  const int initial_tab_count = tab_list()->GetTabCount();
  tabs::TabInterface* source_tab = active_tab();

  std::unique_ptr<ToolRequest> action =
      MakeOpenUrlRequest(*source_tab, url_target);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  tabs::TabInterface* navigated_tab =
      GetNavigatedTab(source_tab, url_start, initial_tab_count);
  ASSERT_TRUE(navigated_tab);
  EXPECT_EQ(navigated_tab->GetContents()->GetLastCommittedURL(), url_target);
}

INSTANTIATE_TEST_SUITE_P(All,
                         ActorOpenUrlToolImplicitGrantBrowserTest,
                         testing::Bool(),
                         &OpenUrlModeName);

class ActorOpenUrlToolNewTabRollbackBrowserTest : public ActorToolsTest {
 public:
  ActorOpenUrlToolNewTabRollbackBrowserTest() {
    scoped_feature_list_.InitAndEnableFeatureWithParameters(
        kGlicCrossOriginNavigationGating,
        {{kGlicConfirmNavigationToNewOrigins.name, "true"}});
  }
  ~ActorOpenUrlToolNewTabRollbackBrowserTest() override = default;

  void SetUpOnMainThread() override {
    ActorToolsTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(embedded_https_test_server().Start());
    StubNavigationConfirmationRequest(/*permission_granted=*/false);
  }

  std::unique_ptr<ToolRequest> MakeOpenUrlNewTabRequest(tabs::TabInterface& tab,
                                                        const GURL& url) {
    return std::make_unique<OpenUrlToolRequest>(
        ActorSurfaceHandle::From(tab.GetHandle()), url,
        OpenUrlToolRequest::TargetTab::kNewForegroundTab);
  }

 protected:
  MockPolicyChecker policy_checker_{
      EnterprisePolicyChecker::UrlBlockReason::kExplicitlyBlocked};

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// When new-tab navigation is blocked by navigation gating, the temporary
// `about:blank` tab is closed so no orphaned tab remains.
IN_PROC_BROWSER_TEST_F(ActorOpenUrlToolNewTabRollbackBrowserTest,
                       BlockedByGatingClosesTemporaryTab) {
  const GURL url_start =
      embedded_https_test_server().GetURL("foo.com", "/actor/blank.html?start");
  const GURL url_target = embedded_https_test_server().GetURL(
      "bar.com", "/actor/blank.html?target");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  const int initial_tab_count = tab_list()->GetTabCount();
  tabs::TabInterface* source_tab = active_tab();

  std::unique_ptr<ToolRequest> action =
      MakeOpenUrlNewTabRequest(*source_tab, url_target);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ASSERT_TRUE(result.Wait());

  EXPECT_EQ(tab_list()->GetTabCount(), initial_tab_count);
}

// Rolling back the temporary tab still returns the original navigation gating
// failure code.
IN_PROC_BROWSER_TEST_F(ActorOpenUrlToolNewTabRollbackBrowserTest,
                       BlockedByGatingReturnsOriginalError) {
  const GURL url_start =
      embedded_https_test_server().GetURL("foo.com", "/actor/blank.html?start");
  const GURL url_target = embedded_https_test_server().GetURL(
      "bar.com", "/actor/blank.html?target");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  tabs::TabInterface* source_tab = active_tab();

  std::unique_ptr<ToolRequest> action =
      MakeOpenUrlNewTabRequest(*source_tab, url_target);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());

  ExpectErrorResult(result,
                    mojom::ActionResultCode::kTriggeredNavigationBlocked);
}

// When new-tab navigation is blocked by enterprise policy, the temporary
// `about:blank` tab is closed so no orphaned tab remains.
IN_PROC_BROWSER_TEST_F(ActorOpenUrlToolNewTabRollbackBrowserTest,
                       BlockedByEnterprisePolicyClosesTemporaryTab) {
  const GURL url_start = embedded_https_test_server().GetURL(
      "example.com", "/actor/blank.html?start");
  const GURL url_target = embedded_https_test_server().GetURL(
      "policy-blocked.example.com", "/actor/blank.html?target");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  const int initial_tab_count = tab_list()->GetTabCount();
  tabs::TabInterface* source_tab = active_tab();

  TaskId policy_task_id =
      actor_keyed_service().CreateTask(TestTaskSourceInfo(), &policy_checker_);
  ActorTask* policy_task = actor_keyed_service().GetTask(policy_task_id);
  ASSERT_TRUE(policy_task);

  std::unique_ptr<ToolRequest> action =
      MakeOpenUrlNewTabRequest(*source_tab, url_target);
  ActResultFuture result;
  policy_task->Act(ToRequestList(action), result.GetCallback());
  ASSERT_EQ(result.Get().size(), 1u);
  ASSERT_EQ(result.Get()[0].tool_result.deprecated_action_result()->code,
            mojom::ActionResultCode::kActionsBlockedByEnterprisePolicy);

  EXPECT_EQ(tab_list()->GetTabCount(), initial_tab_count);
}

// When new-tab navigation is invoked from a non-rightmost active tab and
// blocked by navigation gating, focus returns to the originating active tab.
IN_PROC_BROWSER_TEST_F(ActorOpenUrlToolNewTabRollbackBrowserTest,
                       BlockedByGatingRestoresOriginatingTabFocus) {
  const GURL url_start =
      embedded_https_test_server().GetURL("foo.com", "/actor/blank.html?start");
  const GURL url_other =
      embedded_https_test_server().GetURL("foo.com", "/actor/blank.html?other");
  const GURL url_target = embedded_https_test_server().GetURL(
      "bar.com", "/actor/blank.html?target");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  tabs::TabInterface* source_tab = active_tab();

  ASSERT_NO_FATAL_FAILURE(OpenForegroundTab(url_other));
  ASSERT_EQ(tab_list()->GetTabCount(), 2);
  tab_list()->ActivateTab(source_tab->GetHandle());
  ASSERT_EQ(tab_list()->GetActiveTab(), source_tab);

  std::unique_ptr<ToolRequest> action =
      MakeOpenUrlNewTabRequest(*source_tab, url_target);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ASSERT_TRUE(result.Wait());

  EXPECT_EQ(tab_list()->GetActiveTab(), source_tab);
}

#if !BUILDFLAG(IS_ANDROID)
// Rolling back the temporary `about:blank` tab does not add an entry to
// `TabRestoreService`.
IN_PROC_BROWSER_TEST_F(ActorOpenUrlToolNewTabRollbackBrowserTest,
                       BlockedByGatingDoesNotAddTabRestoreEntry) {
  const GURL url_start =
      embedded_https_test_server().GetURL("foo.com", "/actor/blank.html?start");
  const GURL url_target = embedded_https_test_server().GetURL(
      "bar.com", "/actor/blank.html?target");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  tabs::TabInterface* source_tab = active_tab();

  sessions::TabRestoreService* tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(GetProfile());
  ASSERT_TRUE(tab_restore_service);
  const size_t initial_entry_count = tab_restore_service->entries().size();

  std::unique_ptr<ToolRequest> action =
      MakeOpenUrlNewTabRequest(*source_tab, url_target);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ASSERT_TRUE(result.Wait());

  EXPECT_EQ(tab_restore_service->entries().size(), initial_entry_count);
}
#endif  // !BUILDFLAG(IS_ANDROID)

// When new-tab navigation is blocked by navigation gating, the rolled-back tab
// is removed from `actor_task()` so no dangling or extra surface remains.
IN_PROC_BROWSER_TEST_F(ActorOpenUrlToolNewTabRollbackBrowserTest,
                       BlockedByGatingRemovesTemporaryTabFromActorTask) {
  const GURL url_start =
      embedded_https_test_server().GetURL("foo.com", "/actor/blank.html?start");
  const GURL url_target = embedded_https_test_server().GetURL(
      "bar.com", "/actor/blank.html?target");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  tabs::TabInterface* source_tab = active_tab();
  const ActorSurfaceHandle source_surface =
      ActorSurfaceHandle::From(source_tab->GetHandle());

  std::unique_ptr<ToolRequest> action =
      MakeOpenUrlNewTabRequest(*source_tab, url_target);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ASSERT_TRUE(result.Wait());

  EXPECT_EQ(actor_task().GetActorSurfaces(),
            ActorTask::ActorSurfaceHandleSet{source_surface});
}

#if BUILDFLAG(IS_ANDROID)
class ActorOpenUrlToolAndroidBackgroundBrowserTest : public ActorToolsTest {
 public:
  ActorOpenUrlToolAndroidBackgroundBrowserTest() {
    scoped_feature_list_.InitAndEnableFeatureWithParameters(
        kGlicCrossOriginNavigationGating,
        {{kGlicConfirmNavigationToNewOrigins.name, "true"}});
  }
  ~ActorOpenUrlToolAndroidBackgroundBrowserTest() override = default;

  void SetUpOnMainThread() override {
    ActorToolsTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(embedded_https_test_server().Start());
    StubNavigationConfirmationRequest(/*permission_granted=*/true);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Verifies that `OpenUrlToolRequest` (`open_in_new_tab=true`) provisions
// offscreen tabs on Android when Chrome has no visible activities, both when
// starting from a tab in a stopped browser window and when starting from an
// offscreen tab that has no `BrowserWindowInterface`.
IN_PROC_BROWSER_TEST_F(ActorOpenUrlToolAndroidBackgroundBrowserTest,
                       OpenUrlInNewTab_InBackgroundAndFromOffscreenSourceTab) {
  if (base::android::device_info::is_desktop()) {
    GTEST_SKIP() << "Offscreen background tab provisioning is not used on "
                    "Desktop Android.";
  }
  const GURL url_start = embedded_https_test_server().GetURL(
      "example.com", "/actor/blank.html?start");
  const GURL url_first = embedded_https_test_server().GetURL(
      "example.com", "/actor/blank.html?first");
  const GURL url_second = embedded_https_test_server().GetURL(
      "example.com", "/actor/blank.html?second");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  const int initial_tab_count = tab_list()->GetTabCount();
  tabs::TabInterface* source_tab = active_tab();

  {
    ScopedAndroidBackgroundStateForTesting background_state;

    std::unique_ptr<ToolRequest> first_action =
        std::make_unique<OpenUrlToolRequest>(
            ActorSurfaceHandle::From(source_tab->GetHandle()), url_first,
            OpenUrlToolRequest::TargetTab::kNewForegroundTab);
    ActResultFuture first_result;
    actor_task().Act(ToRequestList(first_action), first_result.GetCallback());
    ExpectOkResult(first_result);

    EXPECT_EQ(tab_list()->GetTabCount(), initial_tab_count);
    ASSERT_EQ(actor_task().GetActorSurfaces().size(), 2u);
    EXPECT_TRUE(actor_task().HasActorSurface(
        ActorSurfaceHandle::From(source_tab->GetHandle())));
    tabs::TabHandle first_handle;
    for (const ActorSurfaceHandle& actor_surface_handle :
         actor_task().GetActorSurfaces()) {
      const tabs::TabHandle handle = actor_surface_handle.GetTabHandle();
      if (handle != source_tab->GetHandle()) {
        first_handle = handle;
      }
    }
    tabs::TabInterface* first_offscreen_tab = first_handle.Get();
    ASSERT_TRUE(first_offscreen_tab);
    EXPECT_TRUE(IsAndroidOffscreenTab(first_offscreen_tab));
    EXPECT_EQ(first_offscreen_tab->GetBrowserWindowInterface(), nullptr);
    EXPECT_EQ(first_offscreen_tab->GetContents()->GetLastCommittedURL(),
              url_first);

    // Open a second new tab starting from `first_offscreen_tab`, whose
    // `GetBrowserWindowInterface()` is null.
    std::unique_ptr<ToolRequest> second_action =
        std::make_unique<OpenUrlToolRequest>(
            ActorSurfaceHandle::From(first_handle), url_second,
            OpenUrlToolRequest::TargetTab::kNewForegroundTab);
    ActResultFuture second_result;
    actor_task().Act(ToRequestList(second_action), second_result.GetCallback());
    ExpectOkResult(second_result);

    ASSERT_EQ(actor_task().GetActorSurfaces().size(), 3u);
    tabs::TabInterface* second_offscreen_tab = nullptr;
    for (const ActorSurfaceHandle& actor_surface_handle :
         actor_task().GetActorSurfaces()) {
      const tabs::TabHandle handle = actor_surface_handle.GetTabHandle();
      if (handle != source_tab->GetHandle() && handle != first_handle) {
        second_offscreen_tab = handle.Get();
      }
    }
    ASSERT_TRUE(second_offscreen_tab);
    EXPECT_TRUE(IsAndroidOffscreenTab(second_offscreen_tab));
    EXPECT_EQ(second_offscreen_tab->GetBrowserWindowInterface(), nullptr);
    EXPECT_EQ(second_offscreen_tab->GetContents()->GetLastCommittedURL(),
              url_second);
  }
}
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace

}  // namespace actor
