// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/functional/bind.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/tools/tab_management_tool_request.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/browser/page_content_annotations/multi_source_page_context_fetcher.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/common/actor.mojom.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/sessions/core/session_id.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/sessions/core/tab_restore_types.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "ui/base/base_window.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/actor/tools/open_url_tool_request.h"
#include "components/actor/core/aggregated_journal.h"
#else
#include "base/functional/callback_helpers.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "components/actor/core/actor_features.h"
#include "components/javascript_dialogs/app_modal_dialog_controller.h"
#include "components/javascript_dialogs/app_modal_dialog_queue.h"
#include "components/javascript_dialogs/app_modal_dialog_view.h"
#endif

using base::test::TestFuture;

namespace actor {

namespace {

class ActorTabManagementToolBrowserTest : public ActorToolsTest {
 public:
  ActorTabManagementToolBrowserTest() = default;
  ~ActorTabManagementToolBrowserTest() override = default;

  void SetUpOnMainThread() override {
    ActorToolsTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

  BrowserWindowInterface* browser_window() {
    return active_tab()->GetBrowserWindowInterface();
  }

#if !BUILDFLAG(IS_ANDROID)
  BrowserWindowInterface* CreateIncognitoBrowserWindow() {
    Profile* incognito_profile =
        GetProfile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
    TestFuture<BrowserWindowInterface*> future;
    CreateBrowserWindowForTesting(
        BrowserWindowCreateParams(*incognito_profile,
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

IN_PROC_BROWSER_TEST_F(ActorTabManagementToolBrowserTest,
                       TabManagementTool_CreateForegroundTab) {
  // Navigate the starting tab so it can be differentiated from the new tab.
  const GURL start_tab_url =
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_tab_url));

  const int initial_tab_count = tab_list()->GetTabCount();

  std::unique_ptr<ToolRequest> action = MakeCreateTabRequest(
      browser_window()->GetSessionID(), /*foreground=*/true);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(initial_tab_count + 1, tab_list()->GetTabCount());
  EXPECT_EQ(GURL("about:blank"),
            tab_list()->GetActiveTab()->GetContents()->GetURL());
}

IN_PROC_BROWSER_TEST_F(ActorTabManagementToolBrowserTest,
                       TabManagementTool_CreateBackgroundTab) {
  // Navigate the starting tab so it can be differentiated from the new tab.
  const GURL start_tab_url =
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_tab_url));

  const int initial_tab_count = tab_list()->GetTabCount();

  std::unique_ptr<ToolRequest> action = MakeCreateTabRequest(
      browser_window()->GetSessionID(), /*foreground=*/false);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(initial_tab_count + 1, tab_list()->GetTabCount());
  EXPECT_EQ(start_tab_url, tab_list()->GetActiveTab()->GetContents()->GetURL());
}

IN_PROC_BROWSER_TEST_F(ActorTabManagementToolBrowserTest,
                       TabManagementTool_CreateTabReturnsResultData) {
  const tabs::TabHandle initial_tab_handle =
      tab_list()->GetActiveTab()->GetHandle();

  std::unique_ptr<ToolRequest> action = MakeCreateTabRequest(
      browser_window()->GetSessionID(), /*foreground=*/true);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  ASSERT_EQ(result.Get().size(), 1u);
  const ToolResult& tool_result = result.Get()[0].tool_result;
  ASSERT_NE(tool_result.data(), nullptr);

  const CreateTabToolResult* create_tab_result =
      tool_result.data()->As<CreateTabToolResult>();
  ASSERT_NE(create_tab_result, nullptr);
  const tabs::TabHandle expected_handle =
      tab_list()->GetActiveTab()->GetHandle();
  ASSERT_NE(expected_handle, initial_tab_handle);
  EXPECT_EQ(create_tab_result->tab_handle, expected_handle);
  EXPECT_EQ(create_tab_result->ToDict().FindInt("tab_id"),
            expected_handle.raw_value());
}

#if !BUILDFLAG(IS_ANDROID)
// Ensure CreateTab fails when targeting a window that belongs to a different
// profile and that no tab is added to the task.
IN_PROC_BROWSER_TEST_F(ActorTabManagementToolBrowserTest,
                       CreateTabRejectsOtherProfileWindow) {
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowserWindow();
  TabListInterface* incognito_tab_list =
      TabListInterface::From(incognito_browser);
  const int incognito_tab_count = incognito_tab_list->GetTabCount();

  std::unique_ptr<ToolRequest> action = MakeCreateTabRequest(
      incognito_browser->GetSessionID(), /*foreground=*/true);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kActionTargetCrossProfile);

  EXPECT_EQ(incognito_tab_count, incognito_tab_list->GetTabCount());
  EXPECT_TRUE(actor_task().GetActorSurfaces().empty());

  incognito_browser->GetWindow()->Close();
}

// Ensure a tab in another profile can't be closed. Requests target actor
// surfaces, and the tab has none, so it can't be targeted at all; a request for
// an actor surface that doesn't exist fails without closing anything.
IN_PROC_BROWSER_TEST_F(ActorTabManagementToolBrowserTest,
                       CloseTabRejectsOtherProfileTab) {
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowserWindow();
  TabListInterface* incognito_tab_list =
      TabListInterface::From(incognito_browser);
  tabs::TabInterface* incognito_tab = incognito_tab_list->GetActiveTab();
  const int incognito_tab_count = incognito_tab_list->GetTabCount();

  // The incognito profile has no ActorKeyedService, so its tab has no actor
  // surface to target.
  EXPECT_TRUE(ActorSurfaceHandle::From(incognito_tab->GetHandle()).is_null());

  std::unique_ptr<ToolRequest> action = std::make_unique<CloseTabToolRequest>(
      ActorSurfaceHandle::CreateForTesting());
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kTabWentAway);

  EXPECT_EQ(incognito_tab_count, incognito_tab_list->GetTabCount());

  incognito_browser->GetWindow()->Close();
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Test that the history tool correctly adds the acted on tab to the task's set
// of tabs.
IN_PROC_BROWSER_TEST_F(ActorTabManagementToolBrowserTest,
                       TabManagementTool_RecordActingOnTask) {
  ASSERT_TRUE(actor_task().GetActorSurfaces().empty());

  // Create a new tab, ensure it's added to the set of acted on tabs.
  {
    std::unique_ptr<ToolRequest> action = MakeCreateTabRequest(
        browser_window()->GetSessionID(), /*foreground=*/false);
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);

    EXPECT_EQ(actor_task().GetActorSurfaces().size(), 1ul);

    // Since the tab was added in the background, the current tab should not
    // have been added.
    EXPECT_FALSE(actor_task().GetActorSurfaces().contains(
        ActorSurfaceHandle::From(active_tab()->GetHandle())));
  }

  // Create a second tab, ensure it too is added to the set of acted on tabs.
  {
    std::unique_ptr<ToolRequest> action = MakeCreateTabRequest(
        browser_window()->GetSessionID(), /*foreground=*/true);
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);

    EXPECT_EQ(actor_task().GetActorSurfaces().size(), 2ul);

    // This time the tab was created in the foreground so the active tab must be
    // in the set.
    EXPECT_TRUE(actor_task().GetActorSurfaces().contains(
        ActorSurfaceHandle::From(active_tab()->GetHandle())));
  }
}

// This test ensures that the CreateTab action waits long enough after acting
// for a screenshot to be successfully taken.
IN_PROC_BROWSER_TEST_F(
    ActorTabManagementToolBrowserTest,
    TabManagementTool_CreateForegroundTabAndEnsureScreenshotIsTaken) {
  const GURL start_tab_url =
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_tab_url));

  std::unique_ptr<ToolRequest> action = MakeCreateTabRequest(
      browser_window()->GetSessionID(), /*foreground=*/true);
  ActResultFuture act_result;
  actor_task().Act(ToRequestList(action), act_result.GetCallback());
  ExpectOkResult(act_result);

  ActorKeyedService* actor_keyed_service = ActorKeyedService::Get(GetProfile());

  TestFuture<ActorKeyedService::TabObservationResult> future;
  actor_keyed_service->RequestActorSurfaceObservation(
      ActorSurfaceHandle::From(active_tab()->GetHandle()), actor_task().id(),
      std::nullopt, future.GetCallback());

  const ActorKeyedService::TabObservationResult& observation_result =
      future.Get();
  ASSERT_TRUE(observation_result.has_value());
  ASSERT_TRUE(observation_result.value()->screenshot_result.has_value());
}

IN_PROC_BROWSER_TEST_F(ActorTabManagementToolBrowserTest, ActivateTab) {
  // Navigate the first tab.
  const GURL start_tab_url =
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_tab_url));

  // Create a second tab in the foreground.
  ASSERT_NO_FATAL_FAILURE(OpenForegroundTab(start_tab_url));
  ASSERT_EQ(tab_list()->GetTabCount(), 2);
  ASSERT_EQ(tab_list()->GetTab(1), tab_list()->GetActiveTab());

  // Use a TabManagementTool to activate the first tab again, which should
  // bring it to the foreground.
  std::unique_ptr<ToolRequest> action =
      MakeActivateTabRequest(tab_list()->GetTab(0)->GetHandle());
  ActResultFuture act_result;
  actor_task().Act(ToRequestList(action), act_result.GetCallback());
  ExpectOkResult(act_result);

  ASSERT_EQ(tab_list()->GetTabCount(), 2);
  ASSERT_EQ(tab_list()->GetTab(0), tab_list()->GetActiveTab());
}

IN_PROC_BROWSER_TEST_F(ActorTabManagementToolBrowserTest, CloseTab) {
  // Navigate the first tab.
  const GURL start_tab_url =
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_tab_url));

  // Create a second tab in the foreground.
  ASSERT_NO_FATAL_FAILURE(OpenForegroundTab(start_tab_url));
  ASSERT_EQ(tab_list()->GetTabCount(), 2);
  ASSERT_EQ(tab_list()->GetTab(1), tab_list()->GetActiveTab());

  // Use a TabManagementTool to close the inactive tab.
  std::unique_ptr<ToolRequest> action =
      MakeCloseTabRequest(tab_list()->GetTab(0)->GetHandle());
  ActResultFuture act_result;
  actor_task().Act(ToRequestList(action), act_result.GetCallback());
  ExpectOkResult(act_result);

  ASSERT_EQ(tab_list()->GetTabCount(), 1);
  ASSERT_EQ(tab_list()->GetTab(0), tab_list()->GetActiveTab());
}

// Ensures that if a tab is closed, it's properly removed from the list of tabs
// managed by the ActorTask.
IN_PROC_BROWSER_TEST_F(ActorTabManagementToolBrowserTest,
                       CloseTabRemovesFromActorTask) {
  // Create a new tab, ensure it's added to the set of acted on tabs.
  {
    std::unique_ptr<ToolRequest> action = MakeCreateTabRequest(
        browser_window()->GetSessionID(), /*foreground=*/false);
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);

    EXPECT_EQ(actor_task().GetActorSurfaces().size(), 1ul);

    // Since the tab was added in the background, the current tab should not
    // have been added.
    EXPECT_FALSE(actor_task().GetActorSurfaces().contains(
        ActorSurfaceHandle::From(active_tab()->GetHandle())));
  }

  // Create a second tab, ensure it too is added to the set of acted on tabs.
  {
    std::unique_ptr<ToolRequest> action = MakeCreateTabRequest(
        browser_window()->GetSessionID(), /*foreground=*/true);
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);

    EXPECT_EQ(actor_task().GetActorSurfaces().size(), 2ul);

    // This time the tab was created in the foreground so the active tab must be
    // in the set.
    EXPECT_TRUE(actor_task().GetActorSurfaces().contains(
        ActorSurfaceHandle::From(active_tab()->GetHandle())));
  }

  {
    tabs::TabHandle closed_tab_handle = active_tab()->GetHandle();
    // Use a TabManagementTool to close the active tab.
    std::unique_ptr<ToolRequest> action =
        MakeCloseTabRequest(closed_tab_handle);
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);

    // The closed tab should no longer be managed by the actor.
    EXPECT_EQ(actor_task().GetActorSurfaces().size(), 1ul);

    // Because the active tab was closed, the new active tab should be
    // different.
    EXPECT_NE(closed_tab_handle, active_tab()->GetHandle());
  }
}

IN_PROC_BROWSER_TEST_F(ActorTabManagementToolBrowserTest,
                       CloseTabRecordsHistoricalTabInTabRestoreService) {
  const GURL start_url =
      embedded_https_test_server().GetURL("example.com", "/title1.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));

  const GURL closed_url =
      embedded_https_test_server().GetURL("example.com", "/title2.html");
  ASSERT_NO_FATAL_FAILURE(OpenForegroundTab(closed_url));
  ASSERT_EQ(tab_list()->GetTabCount(), 2);

  std::unique_ptr<ToolRequest> action =
      MakeCloseTabRequest(active_tab()->GetHandle());
  ActResultFuture act_result;
  actor_task().Act(ToRequestList(action), act_result.GetCallback());
  ASSERT_EQ(act_result.Get().size(), 1u);
  ASSERT_TRUE(act_result.Get()[0].tool_result.Ok());

  sessions::TabRestoreService* tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(GetProfile());
  ASSERT_TRUE(tab_restore_service);
  ASSERT_FALSE(tab_restore_service->entries().empty());

  const sessions::tab_restore::Entry& front_entry =
      *tab_restore_service->entries().front();
  ASSERT_EQ(front_entry.type, sessions::tab_restore::Type::TAB);
  const auto& tab_entry =
      static_cast<const sessions::tab_restore::Tab&>(front_entry);
  ASSERT_FALSE(tab_entry.navigations.empty());
  EXPECT_EQ(tab_entry.navigations[tab_entry.normalized_navigation_index()]
                .virtual_url(),
            closed_url);
}

#if BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(
    ActorTabManagementToolBrowserTest,
    TabManagementTool_CreateTabInBackgroundProvisionsOffscreenTab) {
  if (base::android::device_info::is_desktop()) {
    GTEST_SKIP() << "Offscreen background tab provisioning is not used on "
                    "Desktop Android.";
  }
  const GURL start_tab_url =
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_tab_url));
  const int initial_tab_count = tab_list()->GetTabCount();

  tabs::TabHandle created_tab_handle;
  {
    ScopedAndroidBackgroundStateForTesting background_state;

    std::unique_ptr<ToolRequest> action = MakeCreateTabRequest(
        browser_window()->GetSessionID(), /*foreground=*/true);
    ActResultFuture act_result;
    actor_task().Act(ToRequestList(action), act_result.GetCallback());
    ExpectOkResult(act_result);

    EXPECT_EQ(tab_list()->GetTabCount(), initial_tab_count);
    ASSERT_EQ(actor_task().GetActorSurfaces().size(), 1u);
    created_tab_handle =
        actor_task().GetActorSurfaces().begin()->GetTabHandle();
    tabs::TabInterface* offscreen_tab = created_tab_handle.Get();
    ASSERT_TRUE(offscreen_tab);
    EXPECT_TRUE(IsAndroidOffscreenTab(offscreen_tab));
    EXPECT_EQ(offscreen_tab->GetBrowserWindowInterface(), nullptr);

    TestFuture<ActorKeyedService::TabObservationResult> future;
    actor_keyed_service().RequestActorSurfaceObservation(
        ActorSurfaceHandle::From(offscreen_tab->GetHandle()), actor_task().id(),
        std::nullopt, future.GetCallback());
    const ActorKeyedService::TabObservationResult& observation_result =
        future.Get();
    ASSERT_TRUE(observation_result.has_value());
    EXPECT_TRUE(observation_result.value()->screenshot_result.has_value());
  }

  EXPECT_EQ(tab_list()->GetTabCount(), initial_tab_count + 1);
  EXPECT_FALSE(IsAndroidOffscreenTab(created_tab_handle.Get()));
}

IN_PROC_BROWSER_TEST_F(
    ActorTabManagementToolBrowserTest,
    TabManagementTool_CreateTabInBackgroundWithoutBrowserWindow) {
  if (base::android::device_info::is_desktop()) {
    GTEST_SKIP() << "Offscreen background tab provisioning is not used on "
                    "Desktop Android.";
  }
  const int initial_tab_count = tab_list()->GetTabCount();

  {
    ScopedAndroidBackgroundStateForTesting background_state;

    std::unique_ptr<ToolRequest> action =
        MakeCreateTabRequest(SessionID::InvalidValue(), /*foreground=*/true);
    ActResultFuture act_result;
    actor_task().Act(ToRequestList(action), act_result.GetCallback());
    ExpectOkResult(act_result);

    EXPECT_EQ(tab_list()->GetTabCount(), initial_tab_count);
    ASSERT_EQ(actor_task().GetActorSurfaces().size(), 1u);
    tabs::TabInterface* offscreen_tab =
        actor_task().GetActorSurfaces().begin()->GetTabHandle().Get();
    ASSERT_TRUE(offscreen_tab);
    EXPECT_TRUE(IsAndroidOffscreenTab(offscreen_tab));
  }
}

IN_PROC_BROWSER_TEST_F(
    ActorTabManagementToolBrowserTest,
    OpenUrlTool_NullSurface_BackgroundProvisionsOffscreenTab) {
  if (base::android::device_info::is_desktop()) {
    GTEST_SKIP() << "Offscreen background tab provisioning is not used on "
                    "Desktop Android.";
  }
  StubNavigationConfirmationRequest(/*permission_granted=*/true);
  const GURL url_target = embedded_https_test_server().GetURL(
      "example.com", "/actor/blank.html?cold");

  {
    ScopedAndroidBackgroundStateForTesting background_state;

    std::unique_ptr<ToolRequest> action = std::make_unique<OpenUrlToolRequest>(
        ActorSurfaceHandle::Null(), url_target,
        OpenUrlToolRequest::TargetTab::kNewBackgroundTab);
    ActResultFuture result_success;
    actor_task().Act(ToRequestList(action), result_success.GetCallback());
    ExpectOkResult(result_success);

    ASSERT_EQ(actor_task().GetActorSurfaces().size(), 1u);
    tabs::TabInterface* new_tab =
        actor_task().GetActorSurfaces().begin()->GetTabHandle().Get();
    ASSERT_TRUE(new_tab);
    EXPECT_TRUE(IsAndroidOffscreenTab(new_tab));
    EXPECT_EQ(new_tab->GetBrowserWindowInterface(), nullptr);
    EXPECT_EQ(new_tab->GetContents()->GetLastCommittedURL(), url_target);

    TestFuture<ActorKeyedService::TabObservationResult> future;
    actor_keyed_service().RequestActorSurfaceObservation(
        ActorSurfaceHandle::From(new_tab->GetHandle()), actor_task().id(),
        std::nullopt, future.GetCallback());
    const ActorKeyedService::TabObservationResult& observation_result =
        future.Get();
    ASSERT_TRUE(observation_result.has_value());
    EXPECT_TRUE(observation_result.value()->screenshot_result.has_value());
  }
}

class CancelOnJournalEventObserver : public AggregatedJournal::Observer {
 public:
  CancelOnJournalEventObserver(AggregatedJournal& journal,
                               ActorTask& task,
                               std::string event_name)
      : task_(task), event_name_(std::move(event_name)) {
    observation_.Observe(&journal);
  }

  bool triggered() const { return triggered_; }

  void WillAddJournalEntry(const AggregatedJournal::Entry& entry) override {
    if (triggered_ || !entry.data || entry.data->event != event_name_) {
      return;
    }
    triggered_ = true;
    // Post cancellation so `TabManagementTool::OnOffscreenTabCreated` finishes
    // its current frame before `ToolController::Cancel` destroys the tool.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(
                       [](base::WeakPtr<ActorTask> task) {
                         if (task) {
                           task->CancelOngoingActions(
                               mojom::ActionResultCode::kActionsCancelled);
                         }
                       },
                       task_->GetWeakPtr()));
  }

 private:
  const raw_ref<ActorTask> task_;
  std::string event_name_;
  bool triggered_ = false;
  base::ScopedObservation<AggregatedJournal, AggregatedJournal::Observer>
      observation_{this};
};

IN_PROC_BROWSER_TEST_F(
    ActorTabManagementToolBrowserTest,
    TabManagementTool_CancelCreateTabInBackgroundDiscardsOffscreenTab) {
  if (base::android::device_info::is_desktop()) {
    GTEST_SKIP() << "Offscreen background tab provisioning is not used on "
                    "Desktop Android.";
  }
  const int initial_tab_count = tab_list()->GetTabCount();

  {
    ScopedAndroidBackgroundStateForTesting background_state;
    CancelOnJournalEventObserver canceller(actor_keyed_service().GetJournal(),
                                           actor_task(),
                                           "CreateBackgroundTabForTask");

    std::unique_ptr<ToolRequest> action = MakeCreateTabRequest(
        browser_window()->GetSessionID(), /*foreground=*/true);
    ActResultFuture act_result;
    actor_task().Act(ToRequestList(action), act_result.GetCallback());
    ExpectErrorResult(act_result, mojom::ActionResultCode::kActionsCancelled);

    EXPECT_TRUE(canceller.triggered());
    EXPECT_TRUE(actor_task().IsUnderActorControl());
    EXPECT_TRUE(actor_task().GetActorSurfaces().empty());

    // Flush the posted offscreen-tab discard before returning to foreground.
    base::RunLoop().RunUntilIdle();
  }

  EXPECT_EQ(tab_list()->GetTabCount(), initial_tab_count);
}
#endif  // BUILDFLAG(IS_ANDROID)

#if !BUILDFLAG(IS_ANDROID)
class ActorTabManagementToolBeforeUnloadBrowserTest
    : public ActorTabManagementToolBrowserTest {
 public:
  ActorTabManagementToolBeforeUnloadBrowserTest() {
    scoped_feature_list_.InitAndDisableFeature(
        kGlicSkipBeforeUnloadDialogAndNavigate);
  }
  ~ActorTabManagementToolBeforeUnloadBrowserTest() override = default;

 protected:
  void OpenBeforeUnloadForegroundTab() {
    const GURL start_tab_url =
        embedded_https_test_server().GetURL("example.com", "/actor/blank.html");
    ASSERT_TRUE(content::NavigateToURL(web_contents(), start_tab_url));

    const GURL beforeunload_url = embedded_https_test_server().GetURL(
        "example.com", "/actor/beforeunload.html");
    ASSERT_NO_FATAL_FAILURE(OpenForegroundTab(beforeunload_url));
    content::PrepContentsForBeforeUnloadTest(web_contents());
    ASSERT_TRUE(web_contents()->NeedToFireBeforeUnloadOrUnloadEvents());
  }

  void HandleBeforeUnloadDialog(bool accept) {
    auto* dialog_queue = javascript_dialogs::AppModalDialogQueue::GetInstance();
    ASSERT_TRUE(base::test::RunUntil(
        [dialog_queue]() { return dialog_queue->HasActiveDialog(); }));
    javascript_dialogs::AppModalDialogController* dialog =
        dialog_queue->active_dialog();
    ASSERT_TRUE(dialog);
    ASSERT_TRUE(dialog->is_before_unload_dialog());
    if (accept) {
      dialog->view()->AcceptAppModalDialog();
    } else {
      dialog->view()->CancelAppModalDialog();
    }
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(ActorTabManagementToolBeforeUnloadBrowserTest,
                       CloseTabCancelledByBeforeUnloadReturnsInvokeCanceled) {
  ASSERT_NO_FATAL_FAILURE(OpenBeforeUnloadForegroundTab());
  const tabs::TabHandle target_tab = active_tab()->GetHandle();
  base::ScopedClosureRunner clear_beforeunload(base::BindOnce(
      [](tabs::TabHandle handle) {
        if (tabs::TabInterface* tab = handle.Get()) {
          EXPECT_TRUE(content::ExecJs(tab->GetContents(),
                                      "window.onbeforeunload = null;"));
        }
      },
      target_tab));

  std::unique_ptr<ToolRequest> action = MakeCloseTabRequest(target_tab);
  ActResultFuture act_result;
  actor_task().Act(ToRequestList(action), act_result.GetCallback());

  ASSERT_NO_FATAL_FAILURE(HandleBeforeUnloadDialog(/*accept=*/false));

  ExpectErrorResult(act_result, mojom::ActionResultCode::kInvokeCanceled);
  // Closing removes the tab from the task before invoking so a successful close
  // does not stop the task; a cancelled close intentionally leaves it removed.
  EXPECT_TRUE(actor_task().GetActorSurfaces().empty());
}

IN_PROC_BROWSER_TEST_F(
    ActorTabManagementToolBeforeUnloadBrowserTest,
    SubsequentTabManagementToolSucceedsAfterBeforeUnloadCancel) {
  ASSERT_NO_FATAL_FAILURE(OpenBeforeUnloadForegroundTab());
  const tabs::TabHandle target_tab = active_tab()->GetHandle();
  base::ScopedClosureRunner clear_beforeunload(base::BindOnce(
      [](tabs::TabHandle handle) {
        if (tabs::TabInterface* tab = handle.Get()) {
          EXPECT_TRUE(content::ExecJs(tab->GetContents(),
                                      "window.onbeforeunload = null;"));
        }
      },
      target_tab));

  std::unique_ptr<ToolRequest> close_action = MakeCloseTabRequest(target_tab);
  ActResultFuture close_result;
  actor_task().Act(ToRequestList(close_action), close_result.GetCallback());

  ASSERT_NO_FATAL_FAILURE(HandleBeforeUnloadDialog(/*accept=*/false));
  ExpectErrorResult(close_result, mojom::ActionResultCode::kInvokeCanceled);

  std::unique_ptr<ToolRequest> create_action = MakeCreateTabRequest(
      browser_window()->GetSessionID(), /*foreground=*/true);
  ActResultFuture create_result;
  actor_task().Act(ToRequestList(create_action), create_result.GetCallback());

  ExpectOkResult(create_result);
}

IN_PROC_BROWSER_TEST_F(ActorTabManagementToolBeforeUnloadBrowserTest,
                       CloseTabAcceptedByBeforeUnloadReturnsOk) {
  ASSERT_NO_FATAL_FAILURE(OpenBeforeUnloadForegroundTab());
  const tabs::TabHandle target_tab = active_tab()->GetHandle();
  base::ScopedClosureRunner clear_beforeunload(base::BindOnce(
      [](tabs::TabHandle handle) {
        if (tabs::TabInterface* tab = handle.Get()) {
          EXPECT_TRUE(content::ExecJs(tab->GetContents(),
                                      "window.onbeforeunload = null;"));
        }
      },
      target_tab));

  std::unique_ptr<ToolRequest> action = MakeCloseTabRequest(target_tab);
  ActResultFuture act_result;
  actor_task().Act(ToRequestList(action), act_result.GetCallback());

  ASSERT_NO_FATAL_FAILURE(HandleBeforeUnloadDialog(/*accept=*/true));

  ExpectOkResult(act_result);
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace
}  // namespace actor
