// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/functional/callback_helpers.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/browser/actor/tools/window_management_tool_request.h"
#include "chrome/browser/prefs/incognito_mode_prefs.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_collection_observer.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/common/actor.mojom.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/javascript_dialogs/app_modal_dialog_controller.h"
#include "components/javascript_dialogs/app_modal_dialog_queue.h"
#include "components/javascript_dialogs/app_modal_dialog_view.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/sessions/core/session_id.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/base/base_window.h"
#include "ui/base/ozone_buildflags.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/command_line.h"
#include "chrome/common/chrome_features.h"
#include "ui/display/display_switches.h"
#else
#include "chrome/test/base/ui_test_utils.h"
#endif

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

using base::test::TestFuture;

namespace actor {

namespace {

class ActorWindowManagementToolBrowserTest : public ActorToolsTest {
 public:
  ActorWindowManagementToolBrowserTest() {
#if BUILDFLAG(IS_ANDROID)
    // With this feature, a tab that goes fullscreen also asks the OS to make
    // its window fullscreen, which on Android desktop takes the window out of
    // the desktop. If the tab leaves fullscreen right away, as it does in
    // these tests, the window can be left there (crbug.com/585678116), and a
    // test that ends that way leaves the device's desktop deactivated: windows
    // that later tests open then never become active (crbug.com/585643190).
    // These tests are about the tool, not the OS, so keep fullscreen inside
    // the window.
    in_window_fullscreen_.InitAndDisableFeature(
        features::kDisplayEdgeToEdgeFullscreen);
#endif
  }
  ~ActorWindowManagementToolBrowserTest() override = default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    ActorToolsTest::SetUpCommandLine(command_line);
#if BUILDFLAG(IS_ANDROID)
    // Opening a second window launches ChromeTabbedActivity, which would show
    // the first-run experience instead of a browser window.
    command_line->AppendSwitch("disable-fre");
    // ActorToolsTest forces a device scale factor of 1 for coordinate-based
    // tools. On Android that makes Chrome measure the smallest screen width in
    // raw pixels, so a phone looks like a tablet, and the configuration change
    // from entering or leaving split-screen (which a second window causes)
    // flips tablet mode and recreates the test Activity, which the browser
    // test harness forbids. Window tests don't need the forced scale.
    command_line->RemoveSwitch(switches::kForceDeviceScaleFactor);
#endif
  }

  void SetUpOnMainThread() override {
    ActorToolsTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(embedded_https_test_server().Start());
    // Navigate to an actual web page so that on Android the tab and view
    // hierarchy are attached and interactable before exercising fullscreen.
    const GURL url =
        embedded_https_test_server().GetURL("example.com", "/actor/blank.html");
    ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  }

  std::unique_ptr<ToolRequest> MakeCreateWindowRequest() {
    return std::make_unique<CreateWindowToolRequest>();
  }

  std::unique_ptr<ToolRequest> MakeCloseWindowRequest(int32_t window_id) {
    return std::make_unique<CloseWindowToolRequest>(window_id);
  }

  std::unique_ptr<ToolRequest> MakeActivateWindowRequest(int32_t window_id) {
    return std::make_unique<ActivateWindowToolRequest>(window_id);
  }

  std::unique_ptr<ToolRequest> MakeEnterFullscreenRequest(int32_t window_id) {
    return std::make_unique<EnterFullscreenToolRequest>(window_id);
  }

  std::unique_ptr<ToolRequest> MakeExitFullscreenRequest(int32_t window_id) {
    return std::make_unique<ExitFullscreenToolRequest>(window_id);
  }

  // Whether `browser_window` is fullscreen. On desktop this is browser
  // fullscreen; on Android it is the active tab's immersive fullscreen, which
  // is what the tool drives there.
  bool IsFullscreen(BrowserWindowInterface* browser_window) {
#if BUILDFLAG(IS_ANDROID)
    return web_contents()->IsFullscreen();
#else
    return browser_window->GetWindow()->IsFullscreen();
#endif
  }

  // Fullscreen transitions can complete asynchronously, so poll.
  void WaitForFullscreen(BrowserWindowInterface* browser_window,
                         bool fullscreen) {
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return IsFullscreen(browser_window) == fullscreen; }));
  }

  // Waits until `browser_window` is the most recently activated window.
  void WaitForWindowActive(BrowserWindowInterface* browser_window) {
#if BUILDFLAG(IS_ANDROID)
    // Bringing a task to the front is asynchronous in the OS; the window's
    // activation time is recorded when its Activity becomes top-resumed.
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return GetLastActiveBrowserWindowInterfaceWithAnyProfile() ==
             browser_window;
    }));
#else
    ui_test_utils::WaitForBrowserSetLastActive(browser_window);
#endif
  }

  // Opens a second window with one tab and waits for it to become active.
  BrowserWindowInterface* OpenSecondWindow();

 private:
  base::test::ScopedFeatureList in_window_fullscreen_;
};

class NewWindowObserver : public BrowserCollectionObserver {
 public:
  explicit NewWindowObserver(Profile* profile) {
    profile_browser_collection_observation_.Observe(
        ProfileBrowserCollection::GetForProfile(profile));
  }
  ~NewWindowObserver() override = default;

  void OnBrowserCreated(BrowserWindowInterface* browser) override {
    created_browser_ = browser;
  }

  BrowserWindowInterface* created_browser() const { return created_browser_; }

 private:
  raw_ptr<BrowserWindowInterface> created_browser_ = nullptr;
  base::ScopedObservation<ProfileBrowserCollection, BrowserCollectionObserver>
      profile_browser_collection_observation_{this};
};

BrowserWindowInterface*
ActorWindowManagementToolBrowserTest::OpenSecondWindow() {
  NewWindowObserver new_window_observer(GetProfile());
  std::unique_ptr<ToolRequest> action = MakeCreateWindowRequest();
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);
  BrowserWindowInterface* new_window = new_window_observer.created_browser();
  EXPECT_TRUE(new_window);
  if (new_window) {
    WaitForWindowActive(new_window);
  }
  return new_window;
}

// Ensure CreateWindow creates a new window and makes it the active window.
IN_PROC_BROWSER_TEST_F(ActorWindowManagementToolBrowserTest, CreateWindow) {
  const size_t initial_browser_count = GetAllBrowserWindowInterfaces().size();

  NewWindowObserver new_window_observer(GetProfile());

  std::unique_ptr<ToolRequest> action = MakeCreateWindowRequest();
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  BrowserWindowInterface* new_window = new_window_observer.created_browser();
  EXPECT_TRUE(new_window);

  EXPECT_EQ(initial_browser_count + 1, GetAllBrowserWindowInterfaces().size());
  WaitForWindowActive(new_window);
  EXPECT_EQ(new_window, GetLastActiveBrowserWindowInterfaceWithAnyProfile());
}

IN_PROC_BROWSER_TEST_F(ActorWindowManagementToolBrowserTest,
                       CreateWindowRejectedByPolicy) {
  IncognitoModePrefs::SetAvailability(
      GetProfile()->GetPrefs(), policy::IncognitoModeAvailability::kForced);
  const size_t initial_browser_count = GetAllBrowserWindowInterfaces().size();
  NewWindowObserver new_window_observer(GetProfile());

  std::unique_ptr<ToolRequest> action = MakeCreateWindowRequest();
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());

  ExpectErrorResult(result, mojom::ActionResultCode::kNewTabCreationFailed);
  EXPECT_FALSE(new_window_observer.created_browser());
  EXPECT_EQ(initial_browser_count, GetAllBrowserWindowInterfaces().size());
  EXPECT_TRUE(actor_task().GetActorSurfaces().empty());
}

// Ensure a created window includes a new tab and that tab is added to the
// acting tab set.
IN_PROC_BROWSER_TEST_F(ActorWindowManagementToolBrowserTest,
                       CreateWindowAddsTab) {
  NewWindowObserver new_window_observer(GetProfile());

  std::unique_ptr<ToolRequest> action = MakeCreateWindowRequest();
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(TabListInterface::From(new_window_observer.created_browser())
                ->GetTabCount(),
            1);
  EXPECT_EQ(actor_task().GetActorSurfaces().size(), 1ul);
}

// Ensure a created window only adds the new window's tab to the acting set if
// the acting set is empty.
// TODO(crbug.com/420669167): This can be updated to add multiple tabs once
// multi-tab is supported.
IN_PROC_BROWSER_TEST_F(ActorWindowManagementToolBrowserTest,
                       CreateWindowAddsOnlyOneActingTab) {
  tabs::TabInterface* first_new_window_tab = nullptr;

  // Create a new window and so its tab is added to the acting set.
  {
    NewWindowObserver new_window_observer(GetProfile());

    std::unique_ptr<ToolRequest> action = MakeCreateWindowRequest();
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);

    first_new_window_tab =
        TabListInterface::From(new_window_observer.created_browser())
            ->GetActiveTab();
  }

  // Create another new window; its tab should not be added to the acting set
  // since the acting set is not empty.
  {
    std::unique_ptr<ToolRequest> action = MakeCreateWindowRequest();
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);
  }

  EXPECT_EQ(actor_task().GetActorSurfaces().size(), 1ul);
  EXPECT_EQ(*actor_task().GetActorSurfaces().begin(),
            ActorSurfaceHandle::From(first_new_window_tab->GetHandle()));
}

#if !BUILDFLAG(IS_ANDROID)
// Ensure a created window's tab is not added to the acting set if the task is
// already acting on a headless surface.
// TODO(crbug.com/420669167): This can be updated to add the tab once acting on
// multiple surfaces is supported.
IN_PROC_BROWSER_TEST_F(ActorWindowManagementToolBrowserTest,
                       CreateWindowDoesNotAddTabWhenHeadlessSurfaceActing) {
  ScopedHeadlessActorSurface headless =
      actor_keyed_service().CreateHeadlessActorSurface();
  ActorSurface* headless_surface = headless.actor_surface_handle().Get();
  ASSERT_TRUE(headless_surface);
  const ActorSurfaceHandle headless_handle = headless_surface->GetHandle();

  {
    TestFuture<mojom::ActionResultPtr> add_result;
    actor_task().AddActorSurface(headless_handle,
                                 /*stop_task_on_detach=*/false,
                                 add_result.GetCallback());
    ExpectOkResult(add_result);
  }
  ASSERT_THAT(actor_task().GetActorSurfaces(),
              testing::ElementsAre(headless_handle));

  std::unique_ptr<ToolRequest> action = MakeCreateWindowRequest();
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_THAT(actor_task().GetActorSurfaces(),
              testing::ElementsAre(headless_handle));
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Ensure CloseWindow closes the window with the given ID.
IN_PROC_BROWSER_TEST_F(ActorWindowManagementToolBrowserTest, CloseWindow) {
  const size_t initial_browser_count = GetAllBrowserWindowInterfaces().size();
  BrowserWindowInterface* initial_active_browser =
      GetLastActiveBrowserWindowInterfaceWithAnyProfile();

  // Open a new window to close.
  BrowserWindowInterface* new_window = OpenSecondWindow();
  ASSERT_TRUE(new_window);
  ASSERT_EQ(initial_browser_count + 1, GetAllBrowserWindowInterfaces().size());

  // Close the new window.
  const int32_t window_id_to_close =
      GetLastActiveBrowserWindowInterfaceWithAnyProfile()->GetSessionID().id();
  std::unique_ptr<ToolRequest> close_action =
      MakeCloseWindowRequest(window_id_to_close);
  ActResultFuture close_result;
  actor_task().Act(ToRequestList(close_action), close_result.GetCallback());
  ExpectOkResult(close_result);

  EXPECT_EQ(initial_browser_count, GetAllBrowserWindowInterfaces().size());
  WaitForWindowActive(initial_active_browser);
  EXPECT_EQ(initial_active_browser,
            GetLastActiveBrowserWindowInterfaceWithAnyProfile());
}

// Ensure CloseWindow removes the window's tab from the acting set.
IN_PROC_BROWSER_TEST_F(ActorWindowManagementToolBrowserTest,
                       CloseWindowRemovesTabFromActingSet) {
  BrowserWindowInterface* new_window = OpenSecondWindow();
  ASSERT_TRUE(new_window);

  ASSERT_EQ(actor_task().GetActorSurfaces().size(), 1ul);

  // Close the new window.
  {
    std::unique_ptr<ToolRequest> close_action =
        MakeCloseWindowRequest(new_window->GetSessionID().id());
    ActResultFuture close_result;
    actor_task().Act(ToRequestList(close_action), close_result.GetCallback());
    ExpectOkResult(close_result);
  }

  EXPECT_TRUE(actor_task().GetActorSurfaces().empty());
}

// Ensure ActivateWindow activates the window with the given ID.
IN_PROC_BROWSER_TEST_F(ActorWindowManagementToolBrowserTest, ActivateWindow) {
#if BUILDFLAG(IS_OZONE)
  if (::ui::OzonePlatform::RunningOnWaylandForTest()) {
    GTEST_SKIP() << "Wayland doesn't support programmatic window activation";
  }
#endif
  BrowserWindowInterface* initial_window =
      GetLastActiveBrowserWindowInterfaceWithAnyProfile();

  // Open a new window, which becomes active.
  BrowserWindowInterface* new_window = OpenSecondWindow();
  ASSERT_TRUE(new_window);
  ASSERT_NE(new_window, initial_window);

  // Activate the original window.
  std::unique_ptr<ToolRequest> activate_action =
      MakeActivateWindowRequest(initial_window->GetSessionID().id());
  ActResultFuture activate_result;
  actor_task().Act(ToRequestList(activate_action),
                   activate_result.GetCallback());
  ExpectOkResult(activate_result);

  WaitForWindowActive(initial_window);
  EXPECT_EQ(initial_window,
            GetLastActiveBrowserWindowInterfaceWithAnyProfile());
}

// Ensure ActivateWindow succeeds for a window that is already active.
IN_PROC_BROWSER_TEST_F(ActorWindowManagementToolBrowserTest,
                       ActivateWindow_AlreadyActive) {
#if BUILDFLAG(IS_OZONE)
  if (::ui::OzonePlatform::RunningOnWaylandForTest()) {
    GTEST_SKIP() << "Wayland doesn't support programmatic window activation";
  }
#endif
  BrowserWindowInterface* window =
      GetLastActiveBrowserWindowInterfaceWithAnyProfile();
  ASSERT_TRUE(window);

  std::unique_ptr<ToolRequest> action =
      MakeActivateWindowRequest(window->GetSessionID().id());
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(window, GetLastActiveBrowserWindowInterfaceWithAnyProfile());
}

// Ensure EnterFullscreen enters fullscreen for a specific window ID and is a
// no-op if already in fullscreen.
IN_PROC_BROWSER_TEST_F(ActorWindowManagementToolBrowserTest, EnterFullscreen) {
  BrowserWindowInterface* browser_window =
      GetLastActiveBrowserWindowInterfaceWithAnyProfile();
  ASSERT_TRUE(browser_window);
  const int32_t window_id = browser_window->GetSessionID().id();
  ASSERT_FALSE(IsFullscreen(browser_window));

  // Enter fullscreen.
  {
    std::unique_ptr<ToolRequest> action = MakeEnterFullscreenRequest(window_id);
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);
    WaitForFullscreen(browser_window, true);
  }

  // Already in fullscreen. Should be no-op.
  {
    std::unique_ptr<ToolRequest> action = MakeEnterFullscreenRequest(window_id);
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);
    EXPECT_TRUE(IsFullscreen(browser_window));
  }
}

// Ensure ExitFullscreen exits fullscreen for a specific window ID and is a
// no-op if already out of fullscreen.
IN_PROC_BROWSER_TEST_F(ActorWindowManagementToolBrowserTest, ExitFullscreen) {
  BrowserWindowInterface* browser_window =
      GetLastActiveBrowserWindowInterfaceWithAnyProfile();
  ASSERT_TRUE(browser_window);
  const int32_t window_id = browser_window->GetSessionID().id();

  // Enter fullscreen first.
  {
    std::unique_ptr<ToolRequest> action = MakeEnterFullscreenRequest(window_id);
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);
    WaitForFullscreen(browser_window, true);
  }

  // Exit fullscreen.
  {
    std::unique_ptr<ToolRequest> action = MakeExitFullscreenRequest(window_id);
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);
    WaitForFullscreen(browser_window, false);
  }

  // Already out of fullscreen. Should be no-op.
  {
    std::unique_ptr<ToolRequest> action = MakeExitFullscreenRequest(window_id);
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);
    EXPECT_FALSE(IsFullscreen(browser_window));
  }
}

// Ensure EnterFullscreen fails with kWindowWentAway for an invalid window ID.
IN_PROC_BROWSER_TEST_F(ActorWindowManagementToolBrowserTest,
                       EnterFullscreen_FailsWithInvalidWindowId) {
  std::unique_ptr<ToolRequest> action =
      MakeEnterFullscreenRequest(/*window_id=*/999999);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kWindowWentAway);
}

// Ensure ExitFullscreen fails with kWindowWentAway for an invalid window ID.
IN_PROC_BROWSER_TEST_F(ActorWindowManagementToolBrowserTest,
                       ExitFullscreen_FailsWithInvalidWindowId) {
  std::unique_ptr<ToolRequest> action =
      MakeExitFullscreenRequest(/*window_id=*/999999);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kWindowWentAway);
}

#if !BUILDFLAG(IS_ANDROID)
class ActorWindowManagementToolBeforeUnloadBrowserTest
    : public ActorWindowManagementToolBrowserTest {
 public:
  ActorWindowManagementToolBeforeUnloadBrowserTest() {
    scoped_feature_list_.InitAndDisableFeature(
        kGlicSkipBeforeUnloadDialogAndNavigate);
  }
  ~ActorWindowManagementToolBeforeUnloadBrowserTest() override = default;

 protected:
  void PrepareWindowWithBeforeUnload(BrowserWindowInterface* window,
                                     tabs::TabHandle* out_tab) {
    TabListInterface* window_tab_list = TabListInterface::From(window);
    ASSERT_TRUE(window_tab_list);
    const GURL beforeunload_url = embedded_https_test_server().GetURL(
        "example.com", "/actor/beforeunload.html");
    tabs::TabInterface* tab = window_tab_list->OpenTab(
        beforeunload_url, /*index=*/-1, /*foreground=*/true);
    ASSERT_TRUE(tab);
    content::WebContents* contents = tab->GetContents();
    ASSERT_TRUE(contents);
    ASSERT_TRUE(content::WaitForLoadStop(contents));
    ASSERT_EQ(contents->GetLastCommittedURL(), beforeunload_url);
    content::PrepContentsForBeforeUnloadTest(contents);
    ASSERT_TRUE(contents->NeedToFireBeforeUnloadOrUnloadEvents());
    *out_tab = tab->GetHandle();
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

IN_PROC_BROWSER_TEST_F(
    ActorWindowManagementToolBeforeUnloadBrowserTest,
    CloseWindowCancelledByBeforeUnloadReturnsInvokeCanceled) {
  BrowserWindowInterface* new_window = OpenSecondWindow();
  ASSERT_TRUE(new_window);
  tabs::TabHandle beforeunload_tab;
  ASSERT_NO_FATAL_FAILURE(
      PrepareWindowWithBeforeUnload(new_window, &beforeunload_tab));
  base::ScopedClosureRunner clear_beforeunload(base::BindOnce(
      [](tabs::TabHandle handle) {
        if (tabs::TabInterface* tab = handle.Get()) {
          EXPECT_TRUE(content::ExecJs(tab->GetContents(),
                                      "window.onbeforeunload = null;"));
        }
      },
      beforeunload_tab));

  std::unique_ptr<ToolRequest> close_action =
      MakeCloseWindowRequest(new_window->GetSessionID().id());
  ActResultFuture close_result;
  actor_task().Act(ToRequestList(close_action), close_result.GetCallback());

  ASSERT_NO_FATAL_FAILURE(HandleBeforeUnloadDialog(/*accept=*/false));

  ExpectErrorResult(close_result, mojom::ActionResultCode::kInvokeCanceled);
  // Closing removes the window's tabs from the task before invoking so a
  // successful close does not stop the task; a cancelled close intentionally
  // leaves them removed.
  EXPECT_TRUE(actor_task().GetActorSurfaces().empty());
}

IN_PROC_BROWSER_TEST_F(
    ActorWindowManagementToolBeforeUnloadBrowserTest,
    SubsequentWindowManagementToolSucceedsAfterBeforeUnloadCancel) {
  BrowserWindowInterface* new_window = OpenSecondWindow();
  ASSERT_TRUE(new_window);
  tabs::TabHandle beforeunload_tab;
  ASSERT_NO_FATAL_FAILURE(
      PrepareWindowWithBeforeUnload(new_window, &beforeunload_tab));
  base::ScopedClosureRunner clear_beforeunload(base::BindOnce(
      [](tabs::TabHandle handle) {
        if (tabs::TabInterface* tab = handle.Get()) {
          EXPECT_TRUE(content::ExecJs(tab->GetContents(),
                                      "window.onbeforeunload = null;"));
        }
      },
      beforeunload_tab));

  std::unique_ptr<ToolRequest> close_action =
      MakeCloseWindowRequest(new_window->GetSessionID().id());
  ActResultFuture close_result;
  actor_task().Act(ToRequestList(close_action), close_result.GetCallback());

  ASSERT_NO_FATAL_FAILURE(HandleBeforeUnloadDialog(/*accept=*/false));
  ExpectErrorResult(close_result, mojom::ActionResultCode::kInvokeCanceled);

  std::unique_ptr<ToolRequest> create_action = MakeCreateWindowRequest();
  ActResultFuture create_result;
  actor_task().Act(ToRequestList(create_action), create_result.GetCallback());

  ExpectOkResult(create_result);
}

IN_PROC_BROWSER_TEST_F(ActorWindowManagementToolBeforeUnloadBrowserTest,
                       CloseWindowAcceptedByBeforeUnloadReturnsOk) {
  BrowserWindowInterface* new_window = OpenSecondWindow();
  ASSERT_TRUE(new_window);
  tabs::TabHandle beforeunload_tab;
  ASSERT_NO_FATAL_FAILURE(
      PrepareWindowWithBeforeUnload(new_window, &beforeunload_tab));
  base::ScopedClosureRunner clear_beforeunload(base::BindOnce(
      [](tabs::TabHandle handle) {
        if (tabs::TabInterface* tab = handle.Get()) {
          EXPECT_TRUE(content::ExecJs(tab->GetContents(),
                                      "window.onbeforeunload = null;"));
        }
      },
      beforeunload_tab));

  std::unique_ptr<ToolRequest> close_action =
      MakeCloseWindowRequest(new_window->GetSessionID().id());
  ActResultFuture close_result;
  actor_task().Act(ToRequestList(close_action), close_result.GetCallback());

  ASSERT_NO_FATAL_FAILURE(HandleBeforeUnloadDialog(/*accept=*/true));

  ExpectOkResult(close_result);
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace
}  // namespace actor
