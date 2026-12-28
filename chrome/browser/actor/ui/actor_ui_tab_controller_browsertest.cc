// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/ui/actor_ui_tab_controller.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/execution_engine.h"
#include "chrome/browser/actor/ui/actor_task_unload_handler.h"
#include "chrome/browser/actor/ui/actor_ui_state_manager.h"
#include "chrome/browser/actor/ui/ui_event.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_view.h"
#include "chrome/browser/ui/tabs/alert/tab_alert_controller.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/unload_controller.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/tab_strip_region_view.h"
#include "chrome/browser/ui/views/tabs/tab.h"
#include "chrome/browser/ui/views/tabs/tab/alert_indicator_button.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/task_id.h"
#include "components/omnibox/browser/omnibox_popup_selection.h"
#include "components/tabs/public/tab_alert.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/back_forward_cache.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/views/controls/animated_image_view.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/dialog_delegate.h"
#include "url/gurl.h"

namespace actor::ui {
namespace {

using actor::mojom::ActionResultPtr;
using base::test::TestFuture;

class BaseActorUiTabControllerTest : public InProcessBrowserTest {
 public:
  BaseActorUiTabControllerTest() = default;
  ~BaseActorUiTabControllerTest() override = default;

 protected:
  views::AnimatedImageView* GetSpinner() {
    TabStripRegionView* tab_strip_view =
        BrowserView::GetBrowserViewForBrowser(browser())->tab_strip_view();
    tabs::TabInterface* active_tab =
        browser()->GetTabStripModel()->GetActiveTab();
    if (!active_tab) {
      return nullptr;
    }
    views::View* tab_specific =
        tab_strip_view->GetTabAnchorView(active_tab->GetHandle());
    if (!tab_specific) {
      return nullptr;
    }
    views::AnimatedImageView* spinner =
        views::AsViewClass<AlertIndicatorButton>(
            tab_specific->GetViewByElementId(kTabAlertIndicatorButtonElementId))
            ->GetActorIndicatorSpinnerForTesting();
    return spinner;
  }

  ActorKeyedService* actor_keyed_service() {
    return ActorKeyedService::Get(browser()->GetProfile());
  }

  base::test::ScopedFeatureList feature_list_;
};

class ActorUiTabControllerTest : public BaseActorUiTabControllerTest {
 public:
  ActorUiTabControllerTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{features::kGlicActorUi,
          {{features::kGlicActorUiTabIndicator.name, "true"}}}},
        {});
  }
  ~ActorUiTabControllerTest() override = default;
};

IN_PROC_BROWSER_TEST_F(ActorUiTabControllerTest,
                       TabIndicatorVisibleDuringActuation) {
  Profile* const profile = browser()->GetProfile();
  ActorUiStateManager* state_manager = ActorUiStateManager::Get(profile);
  ASSERT_NE(state_manager, nullptr);
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_NE(tab, nullptr);
  ActorUiTabControllerInterface* controller = ActorUiTabController::From(tab);
  ASSERT_NE(controller, nullptr);

  // Initially, the indicator should not be visible.
  tabs::TabAlertController* const tab_alert_controller =
      tabs::TabAlertController::From(tab);
  EXPECT_FALSE(
      tab_alert_controller->IsAlertActive(tabs::TabAlert::kActorAccessing));
  EXPECT_EQ(GetSpinner(), nullptr);

  // Start acting on the tab.
  TestFuture<ActionResultPtr> result;
  state_manager->OnUiEvent(
      StartingToActOnTab(tab->GetHandle(), actor::TaskId(1)),
      result.GetCallback());
  ASSERT_TRUE(result.Wait());
  actor::ExpectOkResult(result);

  // The indicator should now be visible.
  EXPECT_TRUE(
      tab_alert_controller->IsAlertActive(tabs::TabAlert::kActorAccessing));
  ASSERT_NE(GetSpinner(), nullptr);
  EXPECT_EQ(GetSpinner()->state(), views::AnimatedImageView::State::kPlaying);
  EXPECT_TRUE(GetSpinner()->GetVisible());
  EXPECT_FALSE(GetSpinner()->bounds().IsEmpty());

  // Stop acting on the tab.
  state_manager->OnUiEvent(StoppedActingOnTab(tab->GetHandle()));

  // The indicator should be hidden again.
  EXPECT_FALSE(
      tab_alert_controller->IsAlertActive(tabs::TabAlert::kActorAccessing));
  EXPECT_EQ(GetSpinner()->state(), views::AnimatedImageView::State::kStopped);
}

IN_PROC_BROWSER_TEST_F(ActorUiTabControllerTest,
                       TabSpinnerNotVisibleWhenWaitingOnUser) {
  // Start task on tab.
  auto* actor_service = actor::ActorKeyedService::Get(browser()->GetProfile());
  actor::TaskId task_id = actor_service->CreateTask(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  actor::ActorTask* task = actor_service->GetTask(task_id);
  actor::ui::StartTask start_task_event(task_id);
  ActorUiStateManager::Get(browser()->GetProfile())
      ->OnUiEvent(start_task_event);
  // Need to wait for the AUSM to notify the GlicActivityManager.
  base::PlatformThread::Sleep(actor::ui::kProfileScopedUiUpdateDebounceDelay);

  ASSERT_TRUE(AddTabAtIndexToBrowser(browser(), 0,
                                     chrome::ChromeUINewTabURLAsGURL(),
                                     ::ui::PAGE_TRANSITION_LINK));
  auto* tab_one = browser()->GetTabStripModel()->GetTabAtIndex(0);
  base::RunLoop loop;
  task->AddActorSurface(
      ActorSurfaceHandle::From(tab_one->GetHandle()),
      /*stop_task_on_detach=*/true,
      base::BindLambdaForTesting([&](actor::mojom::ActionResultPtr result) {
        EXPECT_TRUE(actor::IsOk(*result));
        loop.Quit();
      }));
  loop.Run();

  tabs::TabAlertController* const tab_alert_controller =
      tabs::TabAlertController::From(tab_one);

  // The indicator should be visible on the actuating tab.
  EXPECT_TRUE(
      tab_alert_controller->IsAlertActive(tabs::TabAlert::kActorAccessing));
  ASSERT_NE(GetSpinner(), nullptr);
  EXPECT_EQ(GetSpinner()->state(), views::AnimatedImageView::State::kPlaying);
  EXPECT_TRUE(GetSpinner()->GetVisible());
  EXPECT_FALSE(GetSpinner()->bounds().IsEmpty());

  // Wait for user event.
  ActorUiStateManager::Get(browser()->GetProfile())
      ->OnUiEvent(actor::ui::TaskStateChanged(
          task_id, actor::ActorTask::State::kWaitingOnUser));
  // Need to wait for the AUSM to notify the GlicActivityManager.
  base::PlatformThread::Sleep(actor::ui::kProfileScopedUiUpdateDebounceDelay);

  // The static icon should be visible, but not the spinner.
  EXPECT_TRUE(
      tab_alert_controller->IsAlertActive(tabs::TabAlert::kActorWaitingOnUser));
  EXPECT_FALSE(
      tab_alert_controller->IsAlertActive(tabs::TabAlert::kActorAccessing));
  EXPECT_EQ(GetSpinner()->state(), views::AnimatedImageView::State::kStopped);

  // Restart the task
  ActorUiStateManager::Get(browser()->GetProfile())
      ->OnUiEvent(actor::ui::TaskStateChanged(
          task_id, actor::ActorTask::State::kActing));
  // Need to wait for the AUSM to notify the GlicActivityManager.
  base::PlatformThread::Sleep(actor::ui::kProfileScopedUiUpdateDebounceDelay);

  // State should return to before WaitingOnUser
  EXPECT_TRUE(
      tab_alert_controller->IsAlertActive(tabs::TabAlert::kActorAccessing));
  ASSERT_NE(GetSpinner(), nullptr);
  EXPECT_EQ(GetSpinner()->state(), views::AnimatedImageView::State::kPlaying);
  EXPECT_TRUE(GetSpinner()->GetVisible());
}

IN_PROC_BROWSER_TEST_F(ActorUiTabControllerTest,
                       RecordsUserActionOnActiveStatusChange) {
  TaskId task_id = actor_keyed_service()->CreateTask(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker());

  ASSERT_TRUE(AddTabAtIndex(0, GURL("about:blank?1"),
                            ::ui::PageTransition::PAGE_TRANSITION_TYPED));
  tabs::TabInterface* actuating_tab =
      browser()->GetTabStripModel()->GetActiveTab();

  // Start acting on the tab.
  base::RunLoop loop;
  actor_keyed_service()->GetTask(task_id)->AddActorSurface(
      ActorSurfaceHandle::From(actuating_tab->GetHandle()),
      /*stop_task_on_detach=*/true,
      base::BindLambdaForTesting([&](ActionResultPtr result) {
        EXPECT_TRUE(IsOk(*result));
        loop.Quit();
      }));
  loop.Run();

  base::UserActionTester user_action_tester;
  // Add a new tab and make actuating tab active to trigger the active status
  // change.
  ASSERT_TRUE(AddTabAtIndex(0, GURL("about:blank?2"),
                            ::ui::PageTransition::PAGE_TRANSITION_TYPED));
  browser()->GetTabStripModel()->ActivateTabAt(
      browser()->GetTabStripModel()->GetIndexOfTab(actuating_tab));

  // The UserAction should record the active status change.
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "Actor.Ui.ActuatingTabWebContentsAttached"));

  // Stop acting on the tab.
  actor_keyed_service()->GetTask(task_id)->RemoveActorSurface(
      ActorSurfaceHandle::From(actuating_tab->GetHandle()));

  // The UserAction shouldn't record any further changes if we reactivate the
  // previously actuating tab.
  ASSERT_TRUE(AddTabAtIndex(0, GURL("about:blank?3"),
                            ::ui::PageTransition::PAGE_TRANSITION_TYPED));
  browser()->GetTabStripModel()->ActivateTabAt(
      browser()->GetTabStripModel()->GetIndexOfTab(actuating_tab));

  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "Actor.Ui.ActuatingTabWebContentsAttached"));
}

IN_PROC_BROWSER_TEST_F(ActorUiTabControllerTest,
                       TabAlertControllerNotifiedOnUpdate) {
  Profile* const profile = browser()->GetProfile();
  ActorUiStateManager* state_manager = ActorUiStateManager::Get(profile);
  ASSERT_NE(state_manager, nullptr);
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_NE(tab, nullptr);

  tabs::TabAlertController* const tab_alert_controller =
      tabs::TabAlertController::From(tab);
  base::test::TestFuture<std::optional<tabs::TabAlert>> alert_future;
  base::CallbackListSubscription subscription =
      tab_alert_controller->AddAlertToShowChangedCallback(
          alert_future.GetRepeatingCallback());

  // The alert controller should notify when the indicator is shown.
  TestFuture<ActionResultPtr> result;
  state_manager->OnUiEvent(
      StartingToActOnTab(tab->GetHandle(), actor::TaskId(1)),
      result.GetCallback());
  actor::ExpectOkResult(result);

  EXPECT_EQ(alert_future.Take(), tabs::TabAlert::kActorAccessing);

  // The alert controller should also notify when the indicator is hidden.
  state_manager->OnUiEvent(StoppedActingOnTab(tab->GetHandle()));
  EXPECT_EQ(alert_future.Take(), std::nullopt);
}

class ActorUiTabControllerDisabledTest : public BaseActorUiTabControllerTest {
 public:
  ActorUiTabControllerDisabledTest() {
    feature_list_.InitAndEnableFeatureWithParameters(
        features::kGlicActorUi,
        {{features::kGlicActorUiTabIndicator.name, "false"}});
  }
  ~ActorUiTabControllerDisabledTest() override = default;
};

IN_PROC_BROWSER_TEST_F(ActorUiTabControllerDisabledTest,
                       TabIndicatorNotVisibleWhenFeatureDisabled) {
  Profile* const profile = browser()->GetProfile();
  ActorUiStateManager* state_manager = ActorUiStateManager::Get(profile);
  ASSERT_NE(state_manager, nullptr);
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_NE(tab, nullptr);
  ActorUiTabControllerInterface* controller = ActorUiTabController::From(tab);
  ASSERT_NE(controller, nullptr);

  // Initially, the indicator should not be visible.
  tabs::TabAlertController* const tab_alert_controller =
      tabs::TabAlertController::From(tab);
  EXPECT_FALSE(
      tab_alert_controller->IsAlertActive(tabs::TabAlert::kActorAccessing));
  EXPECT_EQ(GetSpinner(), nullptr);
  // Start acting on the tab.
  TestFuture<ActionResultPtr> result;
  state_manager->OnUiEvent(
      StartingToActOnTab(tab->GetHandle(), actor::TaskId(1)),
      result.GetCallback());
  actor::ExpectOkResult(result);

  // The indicator should still not be visible.
  EXPECT_FALSE(
      tab_alert_controller->IsAlertActive(tabs::TabAlert::kActorAccessing));
  EXPECT_EQ(GetSpinner(), nullptr);
}

class ActorUiTabControllerNavigationConfirmTest
    : public BaseActorUiTabControllerTest {
 public:
  ActorUiTabControllerNavigationConfirmTest() {
    feature_list_.InitWithFeatures(
        {features::kGlicConfirmTabClose, features::kGlicActor,
         features::kGlicActorUi},
        {});
  }
  ~ActorUiTabControllerNavigationConfirmTest() override = default;

  void SetUpOnMainThread() override {
    BaseActorUiTabControllerTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
    // These tests exercise the confirmation dialog itself, so opt in
    // explicitly instead of inheriting the process global suppression state.
    previous_suppress_confirm_dialog_ =
        ActorTaskTabCloseConfirmDialog::ShouldSuppressForTesting();
    ActorTaskTabCloseConfirmDialog::SetSuppressForTesting(false);
  }

  void TearDownOnMainThread() override {
    ActorTaskTabCloseConfirmDialog::SetSuppressForTesting(
        previous_suppress_confirm_dialog_);
    BaseActorUiTabControllerTest::TearDownOnMainThread();
  }

 protected:
  // Creates a task and puts every tab in `tabs` under its control. Returns a
  // null TaskId if the task could not be created.
  actor::TaskId StartTaskOnTabs(std::vector<tabs::TabInterface*> tabs,
                                bool stop_task_on_detach = false) {
    actor::TaskId task_id = actor_keyed_service()->CreateTask(
        actor::TestTaskSourceInfo(), actor::NoEnterprisePolicyChecker());
    actor::ActorTask* task = actor_keyed_service()->GetTask(task_id);
    if (!task) {
      ADD_FAILURE() << "Failed to create the actor task.";
      return actor::TaskId();
    }
    for (tabs::TabInterface* tab : tabs) {
      TestFuture<ActionResultPtr> add_tab_future;
      task->AddActorSurface(ActorSurfaceHandle::From(tab->GetHandle()),
                            stop_task_on_detach, add_tab_future.GetCallback());
      EXPECT_TRUE(add_tab_future.Wait());
      actor::ExpectOkResult(add_tab_future);
    }
    return task_id;
  }

  // Loads `FirstUrl()` in the active tab and in a new second tab. Returns both
  // tabs and leaves the first one active.
  std::pair<tabs::TabInterface*, tabs::TabInterface*> OpenTwoTabs() {
    TabStripModel* tab_strip = browser()->GetTabStripModel();
    tabs::TabInterface* tab0 = tab_strip->GetActiveTab();
    EXPECT_TRUE(content::NavigateToURL(tab0->GetContents(), FirstUrl()));
    EXPECT_TRUE(AddTabAtIndex(1, FirstUrl(), ::ui::PAGE_TRANSITION_TYPED));
    tab_strip->ActivateTabAt(tab_strip->GetIndexOfTab(tab0));
    return {tab0, tab_strip->GetTabAtIndex(1)};
  }

  // Starts the kind of browser initiated navigation the omnibox (TYPED) or the
  // bookmark bar (AUTO_BOOKMARK) produces.
  void NavigateViaUserUi(tabs::TabInterface* tab,
                         const GURL& url,
                         ::ui::PageTransition transition) {
    content::NavigationController::LoadURLParams params(url);
    params.transition_type = transition;
    params.is_renderer_initiated = false;
    tab->GetContents()->GetController().LoadURLWithParams(params);
  }

  // Emulates paste, Esc, Return. Return with the popup closed opens a kNoMatch
  // selection, so AcceptInput() commits the pasted URL as
  // LINK | FROM_ADDRESS_BAR instead of TYPED.
  void PasteIntoOmniboxAndSubmitWithPopupClosed(const GURL& url) {
    LocationBar* location_bar =
        BrowserWindow::FromBrowser(browser())->GetLocationBar();
    OmniboxEditModel* model =
        location_bar->GetOmniboxController()->edit_model();
    model->OnSetFocus(/*control_down=*/false);
    location_bar->GetOmniboxView()->SetUserText(base::UTF8ToUTF16(url.spec()));
    // SetUserText() clears the paste state, so mark the paste afterwards.
    model->OnPaste();
    model->OpenSelection(OmniboxPopupSelection(OmniboxPopupSelection::kNoMatch),
                         base::TimeTicks(),
                         ::ui::mojom::WindowOpenDisposition::kCurrentTab,
                         /*via_keyboard=*/true);
  }

  views::Widget* WaitForConfirmDialog(
      ActorUiTabControllerInterface* controller) {
    EXPECT_TRUE(base::test::RunUntil([&]() {
      return controller->GetActiveNavigationConfirmDialogWidgetForTesting() !=
             nullptr;
    }));
    return controller->GetActiveNavigationConfirmDialogWidgetForTesting();
  }

  GURL FirstUrl() { return embedded_test_server()->GetURL("/title1.html"); }
  GURL SecondUrl() { return embedded_test_server()->GetURL("/title2.html"); }

  // Commits `FirstUrl()` and then `SecondUrl()` in `tab`.
  [[nodiscard]] bool CommitTwoPages(tabs::TabInterface* tab) {
    return content::NavigateToURL(tab->GetContents(), FirstUrl()) &&
           content::NavigateToURL(tab->GetContents(), SecondUrl());
  }

  // Runs `command` (IDC_BACK or IDC_FORWARD) and waits for the leave
  // confirmation. Returns null unless `observer` sees a BFCache restore.
  views::Widget* ExecuteAndWaitForConfirmDialog(
      int command,
      ActorUiTabControllerInterface* controller,
      content::DidStartNavigationObserver& observer) {
    chrome::ExecuteCommand(browser(), command);
    views::Widget* dialog = WaitForConfirmDialog(controller);
    content::NavigationHandle* handle = observer.navigation_handle();
    if (!handle || !handle->IsServedFromBackForwardCache()) {
      ADD_FAILURE() << "The navigation is not a BFCache restore.";
      return nullptr;
    }
    return dialog;
  }

  // Returns the Actor tab close confirmation shown by the browser's
  // UnloadController, or nullptr if none is showing.
  views::Widget* GetTabCloseConfirmDialog() {
    for (const auto& handler :
         UnloadController::From(browser())->tab_unload_handlers_for_testing()) {
      if (auto* widget = static_cast<ActorTaskUnloadHandler*>(handler.get())
                             ->GetActiveDialogWidgetForTesting()) {
        return widget;
      }
    }
    return nullptr;
  }

  views::Widget* WaitForTabCloseConfirmDialog() {
    EXPECT_TRUE(base::test::RunUntil(
        [&]() { return GetTabCloseConfirmDialog() != nullptr; }));
    return GetTabCloseConfirmDialog();
  }

  views::Widget* CloseTabAndWaitForConfirmDialog(tabs::TabInterface* tab) {
    TabStripModel* tab_strip = browser()->GetTabStripModel();
    tab_strip->CloseWebContentsAt(tab_strip->GetIndexOfTab(tab),
                                  TabCloseTypes::CLOSE_USER_GESTURE);
    return WaitForTabCloseConfirmDialog();
  }

  void WaitForTabCloseDialogDismissed(
      views::test::WidgetDestroyedWaiter& dialog_destroyed,
      tabs::TabInterface* tab,
      int expected_tab_count) {
    dialog_destroyed.Wait();
    FlushTaskQueue();
    EXPECT_EQ(GetTabCloseConfirmDialog(), nullptr);
    EXPECT_FALSE(tab->GetContents()->GetClosedByUserGesture());
    EXPECT_EQ(browser()->GetTabStripModel()->count(), expected_tab_count);
    EXPECT_TRUE(tab->CanShowModalUI());
  }

  void ExpectNavigationConfirmDialogDismissedOnStop(
      actor::ActorTask::StoppedReason reason) {
    tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
    ActorUiTabControllerInterface* controller =
        ActorUiTabControllerInterface::From(tab);
    ASSERT_NE(controller, nullptr);
    ASSERT_TRUE(content::NavigateToURL(tab->GetContents(), FirstUrl()));

    actor::TaskId task_id = StartTaskOnTabs({tab});

    NavigateViaUserUi(tab, SecondUrl(), ::ui::PAGE_TRANSITION_TYPED);
    views::Widget* dialog = WaitForConfirmDialog(controller);
    ASSERT_NE(dialog, nullptr);
    views::test::WidgetDestroyedWaiter dialog_destroyed(dialog);

    actor_keyed_service()->StopTask(task_id, reason);
    dialog_destroyed.Wait();
    FlushTaskQueue();
    EXPECT_EQ(controller->GetActiveNavigationConfirmDialogWidgetForTesting(),
              nullptr);
    EXPECT_TRUE(base::test::RunUntil([&]() {
      return tab->GetContents()->GetController().GetPendingEntry() == nullptr;
    }));
    EXPECT_EQ(tab->GetContents()->GetLastCommittedURL(), FirstUrl());
    EXPECT_TRUE(tab->CanShowModalUI());
  }

  void FlushTaskQueue() {
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  static ::ui::PageTransition OmniboxTransition() {
    return ::ui::PageTransitionFromInt(::ui::PAGE_TRANSITION_TYPED |
                                       ::ui::PAGE_TRANSITION_FROM_ADDRESS_BAR);
  }

 private:
  bool previous_suppress_confirm_dialog_ = false;
};

// Uses the omnibox submission path (SetUserText() plus OpenCurrentSelection())
// so this also checks that an omnibox commit raises the confirmation.
IN_PROC_BROWSER_TEST_F(ActorUiTabControllerNavigationConfirmTest,
                       UserUiNavigation_CancelKeepsTaskActive) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ActorUiTabControllerInterface* controller =
      ActorUiTabControllerInterface::From(tab);
  ASSERT_NE(controller, nullptr);

  const GURL initial_url = embedded_test_server()->GetURL("/title1.html");
  const GURL destination_url = embedded_test_server()->GetURL("/title2.html");
  ASSERT_TRUE(content::NavigateToURL(tab->GetContents(), initial_url));

  actor::TaskId task_id = StartTaskOnTabs({tab});

  ui_test_utils::SendToOmniboxAndSubmit(browser(), destination_url.spec());

  views::Widget* dialog = WaitForConfirmDialog(controller);
  ASSERT_NE(dialog, nullptr);
  dialog->widget_delegate()->AsDialogDelegate()->CancelDialog();

  EXPECT_EQ(tab->GetContents()->GetLastCommittedURL(), initial_url);
  EXPECT_NE(actor_keyed_service()->GetTask(task_id), nullptr);

  actor_keyed_service()->StopTask(
      task_id, actor::ActorTask::StoppedReason::kStoppedByUser);
}

// Submitting the current URL from the omnibox reloads the page instead of
// leaving it. Like Reload, it is not confirmed and the task keeps running.
IN_PROC_BROWSER_TEST_F(ActorUiTabControllerNavigationConfirmTest,
                       UserUiNavigation_SameUrlReloadsWithoutConfirm) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ActorUiTabControllerInterface* controller =
      ActorUiTabControllerInterface::From(tab);
  ASSERT_NE(controller, nullptr);

  const GURL url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(content::NavigateToURL(tab->GetContents(), url));

  actor::TaskId task_id = StartTaskOnTabs({tab});

  bool navigation_committed = false;
  content::DidFinishNavigationObserver navigation_observer(
      tab->GetContents(),
      base::BindLambdaForTesting([&](content::NavigationHandle* handle) {
        if (handle->IsInPrimaryMainFrame() && handle->HasCommitted()) {
          navigation_committed = true;
        }
      }));
  ui_test_utils::SendToOmniboxAndSubmit(browser(), url.spec());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return navigation_committed ||
           controller->GetActiveNavigationConfirmDialogWidgetForTesting();
  }));

  EXPECT_EQ(controller->GetActiveNavigationConfirmDialogWidgetForTesting(),
            nullptr);
  EXPECT_TRUE(navigation_committed);
  EXPECT_NE(actor_keyed_service()->GetTask(task_id), nullptr);

  actor_keyed_service()->StopTask(
      task_id, actor::ActorTask::StoppedReason::kStoppedByUser);
}

// Submitting the current URL while a confirmation is open supersedes the
// pending navigation. Its dialog closes, the page reloads without a new
// confirmation and the task keeps running.
IN_PROC_BROWSER_TEST_F(ActorUiTabControllerNavigationConfirmTest,
                       UserUiNavigation_SameUrlWhileDialogOpen) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ActorUiTabControllerInterface* controller =
      ActorUiTabControllerInterface::From(tab);
  ASSERT_NE(controller, nullptr);

  const GURL initial_url = embedded_test_server()->GetURL("/title1.html");
  const GURL destination_url = embedded_test_server()->GetURL("/title2.html");
  ASSERT_TRUE(content::NavigateToURL(tab->GetContents(), initial_url));

  actor::TaskId task_id = StartTaskOnTabs({tab});

  ui_test_utils::SendToOmniboxAndSubmit(browser(), destination_url.spec());
  ASSERT_NE(WaitForConfirmDialog(controller), nullptr);

  bool navigation_committed = false;
  content::DidFinishNavigationObserver navigation_observer(
      tab->GetContents(),
      base::BindLambdaForTesting([&](content::NavigationHandle* handle) {
        if (handle->IsInPrimaryMainFrame() && handle->HasCommitted()) {
          navigation_committed = true;
        }
      }));
  ui_test_utils::SendToOmniboxAndSubmit(browser(), initial_url.spec());
  ASSERT_TRUE(base::test::RunUntil([&]() { return navigation_committed; }));

  EXPECT_EQ(controller->GetActiveNavigationConfirmDialogWidgetForTesting(),
            nullptr);
  EXPECT_EQ(tab->GetContents()->GetLastCommittedURL(), initial_url);
  EXPECT_NE(actor_keyed_service()->GetTask(task_id), nullptr);

  actor_keyed_service()->StopTask(
      task_id, actor::ActorTask::StoppedReason::kStoppedByUser);
}

// A pasted URL submitted with the popup closed is committed as
// LINK | FROM_ADDRESS_BAR. It leaves the page, so it is confirmed like a typed
// URL.
IN_PROC_BROWSER_TEST_F(ActorUiTabControllerNavigationConfirmTest,
                       UserUiNavigation_PastedUrlWithPopupClosedConfirms) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ActorUiTabControllerInterface* controller =
      ActorUiTabControllerInterface::From(tab);
  ASSERT_NE(controller, nullptr);

  const GURL initial_url = embedded_test_server()->GetURL("/title1.html");
  const GURL destination_url = embedded_test_server()->GetURL("/title2.html");
  ASSERT_TRUE(content::NavigateToURL(tab->GetContents(), initial_url));

  actor::TaskId task_id = StartTaskOnTabs({tab});

  bool navigation_committed = false;
  content::DidFinishNavigationObserver navigation_observer(
      tab->GetContents(),
      base::BindLambdaForTesting([&](content::NavigationHandle* handle) {
        if (handle->IsInPrimaryMainFrame() && handle->HasCommitted()) {
          navigation_committed = true;
        }
      }));
  PasteIntoOmniboxAndSubmitWithPopupClosed(destination_url);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return navigation_committed ||
           controller->GetActiveNavigationConfirmDialogWidgetForTesting();
  }));

  views::Widget* dialog =
      controller->GetActiveNavigationConfirmDialogWidgetForTesting();
  ASSERT_NE(dialog, nullptr);
  EXPECT_FALSE(navigation_committed);
  dialog->widget_delegate()->AsDialogDelegate()->CancelDialog();

  EXPECT_EQ(tab->GetContents()->GetLastCommittedURL(), initial_url);
  EXPECT_NE(actor_keyed_service()->GetTask(task_id), nullptr);

  actor_keyed_service()->StopTask(
      task_id, actor::ActorTask::StoppedReason::kStoppedByUser);
}

IN_PROC_BROWSER_TEST_F(ActorUiTabControllerNavigationConfirmTest,
                       UserUiNavigation_AcceptStopsTaskAndNavigates) {
  base::HistogramTester histogram_tester;
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ActorUiTabControllerInterface* controller =
      ActorUiTabControllerInterface::From(tab);
  ASSERT_NE(controller, nullptr);

  const GURL initial_url = embedded_test_server()->GetURL("/title1.html");
  const GURL destination_url = embedded_test_server()->GetURL("/title2.html");
  ASSERT_TRUE(content::NavigateToURL(tab->GetContents(), initial_url));

  actor::TaskId task_id = StartTaskOnTabs({tab});

  // Simulate a bookmark click by the user.
  NavigateViaUserUi(tab, destination_url, ::ui::PAGE_TRANSITION_AUTO_BOOKMARK);

  views::Widget* dialog = WaitForConfirmDialog(controller);
  ASSERT_NE(dialog, nullptr);
  dialog->widget_delegate()->AsDialogDelegate()->AcceptDialog();

  ASSERT_TRUE(content::WaitForLoadStop(tab->GetContents()));
  EXPECT_EQ(tab->GetContents()->GetLastCommittedURL(), destination_url);
  EXPECT_EQ(actor_keyed_service()->GetTask(task_id), nullptr);
  histogram_tester.ExpectUniqueSample(
      "Actor.Task.StoppedReason",
      actor::ActorTask::StoppedReason::kUserNavigatedAway, 1);
}

// An untagged Back is treated as a user UI navigation, so the leave
// confirmation shows. BFCache restores skip NavigationThrottles, so BFCache is
// off.
IN_PROC_BROWSER_TEST_F(ActorUiTabControllerNavigationConfirmTest,
                       UserBack_CancelKeepsTaskActive) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ActorUiTabControllerInterface* controller =
      ActorUiTabControllerInterface::From(tab);
  ASSERT_NE(controller, nullptr);
  content::DisableBackForwardCacheForTesting(
      tab->GetContents(), content::BackForwardCache::DisableForTestingReason::
                              TEST_REQUIRES_NO_CACHING);

  const GURL first_url = embedded_test_server()->GetURL("/title1.html");
  const GURL second_url = embedded_test_server()->GetURL("/title2.html");
  ASSERT_TRUE(content::NavigateToURL(tab->GetContents(), first_url));
  ASSERT_TRUE(content::NavigateToURL(tab->GetContents(), second_url));

  actor::TaskId task_id = StartTaskOnTabs({tab});

  chrome::ExecuteCommand(browser(), IDC_BACK);

  views::Widget* dialog = WaitForConfirmDialog(controller);
  ASSERT_NE(dialog, nullptr);
  dialog->widget_delegate()->AsDialogDelegate()->CancelDialog();

  // Content finishes cancelling the deferred Back in a posted task.
  ASSERT_TRUE(content::WaitForLoadStop(tab->GetContents()));
  EXPECT_EQ(tab->GetContents()->GetController().GetPendingEntry(), nullptr);
  EXPECT_EQ(tab->GetContents()->GetLastCommittedURL(), second_url);
  EXPECT_NE(actor_keyed_service()->GetTask(task_id), nullptr);

  actor_keyed_service()->StopTask(
      task_id, actor::ActorTask::StoppedReason::kStoppedByUser);
}

IN_PROC_BROWSER_TEST_F(ActorUiTabControllerNavigationConfirmTest,
                       UserBack_AcceptStopsTaskAndGoesBack) {
  base::HistogramTester histogram_tester;
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ActorUiTabControllerInterface* controller =
      ActorUiTabControllerInterface::From(tab);
  ASSERT_NE(controller, nullptr);
  content::DisableBackForwardCacheForTesting(
      tab->GetContents(), content::BackForwardCache::DisableForTestingReason::
                              TEST_REQUIRES_NO_CACHING);

  const GURL first_url = embedded_test_server()->GetURL("/title1.html");
  const GURL second_url = embedded_test_server()->GetURL("/title2.html");
  ASSERT_TRUE(content::NavigateToURL(tab->GetContents(), first_url));
  ASSERT_TRUE(content::NavigateToURL(tab->GetContents(), second_url));

  actor::TaskId task_id = StartTaskOnTabs({tab});

  chrome::ExecuteCommand(browser(), IDC_BACK);

  views::Widget* dialog = WaitForConfirmDialog(controller);
  ASSERT_NE(dialog, nullptr);
  dialog->widget_delegate()->AsDialogDelegate()->AcceptDialog();

  ASSERT_TRUE(content::WaitForLoadStop(tab->GetContents()));
  EXPECT_EQ(tab->GetContents()->GetLastCommittedURL(), first_url);
  EXPECT_EQ(actor_keyed_service()->GetTask(task_id), nullptr);
  histogram_tester.ExpectUniqueSample(
      "Actor.Task.StoppedReason",
      actor::ActorTask::StoppedReason::kUserNavigatedAway, 1);
}

// A BFCache restore skips NavigationThrottles, so
// ActorCommitDeferringCondition confirms the user Back before it commits.
IN_PROC_BROWSER_TEST_F(ActorUiTabControllerNavigationConfirmTest,
                       UserBackFromBackForwardCache_CancelKeepsTaskActive) {
  // This test relies on BFCache so don't run it if it's not available.
  if (!content::BackForwardCache::IsBackForwardCacheFeatureEnabled()) {
    GTEST_SKIP();
  }

  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ActorUiTabControllerInterface* controller =
      ActorUiTabControllerInterface::From(tab);
  ASSERT_NE(controller, nullptr);
  ASSERT_TRUE(CommitTwoPages(tab));
  actor::TaskId task_id = StartTaskOnTabs({tab});

  content::DidStartNavigationObserver back_observer(tab->GetContents());
  views::Widget* dialog =
      ExecuteAndWaitForConfirmDialog(IDC_BACK, controller, back_observer);
  ASSERT_NE(dialog, nullptr);
  dialog->widget_delegate()->AsDialogDelegate()->CancelDialog();

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return back_observer.navigation_handle() == nullptr; }));
  EXPECT_EQ(tab->GetContents()->GetLastCommittedURL(), SecondUrl());
  EXPECT_NE(actor_keyed_service()->GetTask(task_id), nullptr);

  actor_keyed_service()->StopTask(
      task_id, actor::ActorTask::StoppedReason::kStoppedByUser);
}

IN_PROC_BROWSER_TEST_F(
    ActorUiTabControllerNavigationConfirmTest,
    UserBackFromBackForwardCache_AcceptStopsTaskAndGoesBack) {
  // This test relies on BFCache so don't run it if it's not available.
  if (!content::BackForwardCache::IsBackForwardCacheFeatureEnabled()) {
    GTEST_SKIP();
  }

  base::HistogramTester histogram_tester;
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ActorUiTabControllerInterface* controller =
      ActorUiTabControllerInterface::From(tab);
  ASSERT_NE(controller, nullptr);
  ASSERT_TRUE(CommitTwoPages(tab));
  actor::TaskId task_id = StartTaskOnTabs({tab});

  content::DidStartNavigationObserver back_observer(tab->GetContents());
  views::Widget* dialog =
      ExecuteAndWaitForConfirmDialog(IDC_BACK, controller, back_observer);
  ASSERT_NE(dialog, nullptr);
  dialog->widget_delegate()->AsDialogDelegate()->AcceptDialog();

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return back_observer.navigation_handle() == nullptr; }));
  EXPECT_EQ(tab->GetContents()->GetLastCommittedURL(), FirstUrl());
  EXPECT_EQ(actor_keyed_service()->GetTask(task_id), nullptr);
  histogram_tester.ExpectUniqueSample(
      "Actor.Task.StoppedReason",
      actor::ActorTask::StoppedReason::kUserNavigatedAway, 1);
}

// A user Forward restored from BFCache is confirmed like Back.
IN_PROC_BROWSER_TEST_F(ActorUiTabControllerNavigationConfirmTest,
                       UserForwardFromBackForwardCache_CancelKeepsTaskActive) {
  // This test relies on BFCache so don't run it if it's not available.
  if (!content::BackForwardCache::IsBackForwardCacheFeatureEnabled()) {
    GTEST_SKIP();
  }

  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ActorUiTabControllerInterface* controller =
      ActorUiTabControllerInterface::From(tab);
  ASSERT_NE(controller, nullptr);
  ASSERT_TRUE(CommitTwoPages(tab));
  ASSERT_TRUE(content::HistoryGoBack(tab->GetContents()));
  actor::TaskId task_id = StartTaskOnTabs({tab});

  content::DidStartNavigationObserver forward_observer(tab->GetContents());
  views::Widget* dialog =
      ExecuteAndWaitForConfirmDialog(IDC_FORWARD, controller, forward_observer);
  ASSERT_NE(dialog, nullptr);
  dialog->widget_delegate()->AsDialogDelegate()->CancelDialog();

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return forward_observer.navigation_handle() == nullptr; }));
  EXPECT_EQ(tab->GetContents()->GetLastCommittedURL(), FirstUrl());
  EXPECT_NE(actor_keyed_service()->GetTask(task_id), nullptr);

  actor_keyed_service()->StopTask(
      task_id, actor::ActorTask::StoppedReason::kStoppedByUser);
}

// Closing the tab while a BFCache Back confirmation is open closes that dialog,
// which cancels the restore, and shows the tab close confirmation instead.
// Cancelling it keeps the tab, the page and the task.
IN_PROC_BROWSER_TEST_F(ActorUiTabControllerNavigationConfirmTest,
                       UserBackFromBackForwardCache_CloseTabWhileDialogOpen) {
  // This test relies on BFCache so don't run it if it's not available.
  if (!content::BackForwardCache::IsBackForwardCacheFeatureEnabled()) {
    GTEST_SKIP();
  }

  TabStripModel* tab_strip = browser()->GetTabStripModel();
  tabs::TabInterface* tab = tab_strip->GetActiveTab();
  ASSERT_TRUE(CommitTwoPages(tab));
  // Keep a second tab so closing the acting tab does not close the browser.
  ASSERT_TRUE(AddTabAtIndex(1, FirstUrl(), ::ui::PAGE_TRANSITION_TYPED));
  tab_strip->ActivateTabAt(tab_strip->GetIndexOfTab(tab));

  ActorUiTabControllerInterface* controller =
      ActorUiTabControllerInterface::From(tab);
  ASSERT_NE(controller, nullptr);
  actor::TaskId task_id = StartTaskOnTabs({tab}, /*stop_task_on_detach=*/true);

  content::DidStartNavigationObserver back_observer(tab->GetContents());
  views::Widget* navigation_dialog =
      ExecuteAndWaitForConfirmDialog(IDC_BACK, controller, back_observer);
  ASSERT_NE(navigation_dialog, nullptr);

  views::test::WidgetDestroyedWaiter navigation_dialog_destroyed(
      navigation_dialog);
  tab_strip->CloseWebContentsAt(tab_strip->GetIndexOfTab(tab),
                                TabCloseTypes::CLOSE_USER_GESTURE);
  navigation_dialog_destroyed.Wait();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetTabCloseConfirmDialog() != nullptr; }));

  GetTabCloseConfirmDialog()
      ->widget_delegate()
      ->AsDialogDelegate()
      ->CancelDialog();

  EXPECT_EQ(tab_strip->count(), 2);
  EXPECT_EQ(back_observer.navigation_handle(), nullptr);
  EXPECT_FALSE(tab->GetContents()->IsLoading());
  EXPECT_EQ(tab->GetContents()->GetController().GetPendingEntry(), nullptr);
  EXPECT_EQ(tab->GetContents()->GetLastCommittedURL(), SecondUrl());
  EXPECT_EQ(controller->GetActiveNavigationConfirmDialogWidgetForTesting(),
            nullptr);
  EXPECT_NE(actor_keyed_service()->GetTask(task_id), nullptr);

  actor_keyed_service()->StopTask(
      task_id, actor::ActorTask::StoppedReason::kStoppedByUser);
}

// As above, but accepting the tab close confirmation closes the tab and stops
// the task as a user stop. The restore is already cancelled at that point.
IN_PROC_BROWSER_TEST_F(
    ActorUiTabControllerNavigationConfirmTest,
    UserBackFromBackForwardCache_CloseTabWhileDialogOpen_Accept) {
  // This test relies on BFCache so don't run it if it's not available.
  if (!content::BackForwardCache::IsBackForwardCacheFeatureEnabled()) {
    GTEST_SKIP();
  }

  base::HistogramTester histogram_tester;
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  tabs::TabInterface* tab = tab_strip->GetActiveTab();
  ASSERT_TRUE(CommitTwoPages(tab));
  // Keep a second tab so closing the acting tab does not close the browser.
  ASSERT_TRUE(AddTabAtIndex(1, FirstUrl(), ::ui::PAGE_TRANSITION_TYPED));
  tab_strip->ActivateTabAt(tab_strip->GetIndexOfTab(tab));

  ActorUiTabControllerInterface* controller =
      ActorUiTabControllerInterface::From(tab);
  ASSERT_NE(controller, nullptr);
  actor::TaskId task_id = StartTaskOnTabs({tab}, /*stop_task_on_detach=*/true);

  content::DidStartNavigationObserver back_observer(tab->GetContents());
  views::Widget* navigation_dialog =
      ExecuteAndWaitForConfirmDialog(IDC_BACK, controller, back_observer);
  ASSERT_NE(navigation_dialog, nullptr);

  views::test::WidgetDestroyedWaiter navigation_dialog_destroyed(
      navigation_dialog);
  tab_strip->CloseWebContentsAt(tab_strip->GetIndexOfTab(tab),
                                TabCloseTypes::CLOSE_USER_GESTURE);
  navigation_dialog_destroyed.Wait();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetTabCloseConfirmDialog() != nullptr; }));

  EXPECT_EQ(back_observer.navigation_handle(), nullptr);
  EXPECT_EQ(tab_strip->count(), 2);
  EXPECT_NE(actor_keyed_service()->GetTask(task_id), nullptr);

  content::WebContentsDestroyedWatcher tab_destroyed(tab->GetContents());
  GetTabCloseConfirmDialog()
      ->widget_delegate()
      ->AsDialogDelegate()
      ->AcceptDialog();
  tab_destroyed.Wait();

  EXPECT_EQ(tab_strip->count(), 1);
  EXPECT_EQ(actor_keyed_service()->GetTask(task_id), nullptr);
  histogram_tester.ExpectUniqueSample(
      "Actor.Task.StoppedReason",
      actor::ActorTask::StoppedReason::kStoppedByUser, 1);
}

// Stopping the task closes the BFCache Back dialog and cancels the restore.
// Closing the tab afterwards succeeds without a close dialog.
IN_PROC_BROWSER_TEST_F(ActorUiTabControllerNavigationConfirmTest,
                       UserBackFromBackForwardCache_CloseTabAfterTaskStops) {
  // This test relies on BFCache so don't run it if it's not available.
  if (!content::BackForwardCache::IsBackForwardCacheFeatureEnabled()) {
    GTEST_SKIP();
  }

  TabStripModel* tab_strip = browser()->GetTabStripModel();
  tabs::TabInterface* tab = tab_strip->GetActiveTab();
  ASSERT_TRUE(CommitTwoPages(tab));
  // Keep a second tab so closing the acting tab does not close the browser.
  ASSERT_TRUE(AddTabAtIndex(1, FirstUrl(), ::ui::PAGE_TRANSITION_TYPED));
  tab_strip->ActivateTabAt(tab_strip->GetIndexOfTab(tab));

  ActorUiTabControllerInterface* controller =
      ActorUiTabControllerInterface::From(tab);
  ASSERT_NE(controller, nullptr);
  actor::TaskId task_id = StartTaskOnTabs({tab});

  content::DidStartNavigationObserver back_observer(tab->GetContents());
  views::Widget* dialog =
      ExecuteAndWaitForConfirmDialog(IDC_BACK, controller, back_observer);
  ASSERT_NE(dialog, nullptr);
  views::test::WidgetDestroyedWaiter dialog_destroyed(dialog);

  actor_keyed_service()->StopTask(
      task_id, actor::ActorTask::StoppedReason::kStoppedByUser);
  dialog_destroyed.Wait();
  FlushTaskQueue();
  EXPECT_EQ(controller->GetActiveNavigationConfirmDialogWidgetForTesting(),
            nullptr);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return back_observer.navigation_handle() == nullptr; }));
  EXPECT_EQ(tab->GetContents()->GetLastCommittedURL(), SecondUrl());
  EXPECT_TRUE(tab->CanShowModalUI());

  content::WebContentsDestroyedWatcher tab_destroyed(tab->GetContents());
  tab_strip->CloseWebContentsAt(tab_strip->GetIndexOfTab(tab),
                                TabCloseTypes::CLOSE_USER_GESTURE);
  tab_destroyed.Wait();

  EXPECT_EQ(tab_strip->count(), 1);
  EXPECT_EQ(GetTabCloseConfirmDialog(), nullptr);
}

// A user navigation that starts while a BFCache Back confirmation is open
// replaces the restore. Closing the restore's dialog does not stop the new
// navigation, and accepting the new navigation's dialog commits it.
IN_PROC_BROWSER_TEST_F(
    ActorUiTabControllerNavigationConfirmTest,
    UserBackFromBackForwardCache_SupersededByUserNavigation) {
  // This test relies on BFCache so don't run it if it's not available.
  if (!content::BackForwardCache::IsBackForwardCacheFeatureEnabled()) {
    GTEST_SKIP();
  }

  base::HistogramTester histogram_tester;
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ActorUiTabControllerInterface* controller =
      ActorUiTabControllerInterface::From(tab);
  ASSERT_NE(controller, nullptr);
  ASSERT_TRUE(CommitTwoPages(tab));
  actor::TaskId task_id = StartTaskOnTabs({tab});

  content::DidStartNavigationObserver back_observer(tab->GetContents());
  views::Widget* back_dialog =
      ExecuteAndWaitForConfirmDialog(IDC_BACK, controller, back_observer);
  ASSERT_NE(back_dialog, nullptr);

  // The typed navigation takes over the frame, which destroys the deferred
  // restore. ActorUiTabController::MaybeDeferNavigation() then closes the
  // restore's dialog before it shows the dialog for the typed navigation.
  const GURL third_url = embedded_test_server()->GetURL("/title3.html");
  views::test::WidgetDestroyedWaiter back_dialog_destroyed(back_dialog);
  NavigateViaUserUi(tab, third_url, OmniboxTransition());
  back_dialog_destroyed.Wait();
  EXPECT_EQ(back_observer.navigation_handle(), nullptr);

  views::Widget* typed_dialog = WaitForConfirmDialog(controller);
  ASSERT_NE(typed_dialog, nullptr);
  typed_dialog->widget_delegate()->AsDialogDelegate()->AcceptDialog();

  ASSERT_TRUE(content::WaitForLoadStop(tab->GetContents()));
  EXPECT_EQ(tab->GetContents()->GetLastCommittedURL(), third_url);
  EXPECT_EQ(actor_keyed_service()->GetTask(task_id), nullptr);
  histogram_tester.ExpectUniqueSample(
      "Actor.Task.StoppedReason",
      actor::ActorTask::StoppedReason::kUserNavigatedAway, 1);
}

// A paused task is not active on its tab, so
// ActorUiStateManager::MaybeDeferNavigation() shows no confirmation for a user
// Back restored from BFCache. The restore commits and the task stays paused.
IN_PROC_BROWSER_TEST_F(ActorUiTabControllerNavigationConfirmTest,
                       UserBackFromBackForwardCache_PausedTaskShowsNoDialog) {
  // This test relies on BFCache so don't run it if it's not available.
  if (!content::BackForwardCache::IsBackForwardCacheFeatureEnabled()) {
    GTEST_SKIP();
  }

  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ActorUiTabControllerInterface* controller =
      ActorUiTabControllerInterface::From(tab);
  ASSERT_NE(controller, nullptr);
  ASSERT_TRUE(content::NavigateToURL(tab->GetContents(), FirstUrl()));
  content::RenderFrameHostWrapper first_page(
      tab->GetContents()->GetPrimaryMainFrame());
  ASSERT_TRUE(content::NavigateToURL(tab->GetContents(), SecondUrl()));
  actor::TaskId task_id = StartTaskOnTabs({tab});
  actor::ActorTask* task = actor_keyed_service()->GetTask(task_id);
  ASSERT_NE(task, nullptr);
  task->Pause(/*from_actor=*/false);
  ASSERT_EQ(task->GetState(), actor::ActorTask::State::kPausedByUser);

  content::TestNavigationObserver back_observer(tab->GetContents());
  chrome::ExecuteCommand(browser(), IDC_BACK);
  back_observer.Wait();

  // The first page's RenderFrameHost is back, so the page came from BFCache.
  EXPECT_EQ(tab->GetContents()->GetPrimaryMainFrame(), first_page.get());
  EXPECT_EQ(controller->GetActiveNavigationConfirmDialogWidgetForTesting(),
            nullptr);
  EXPECT_EQ(task->GetState(), actor::ActorTask::State::kPausedByUser);

  actor_keyed_service()->StopTask(
      task_id, actor::ActorTask::StoppedReason::kStoppedByUser);
}

IN_PROC_BROWSER_TEST_F(ActorUiTabControllerNavigationConfirmTest,
                       UserUiNavigation_DuplicateNavigationWhileDialogOpen) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ActorUiTabControllerInterface* controller =
      ActorUiTabControllerInterface::From(tab);
  ASSERT_NE(controller, nullptr);

  const GURL initial_url = embedded_test_server()->GetURL("/title1.html");
  const GURL first_destination_url =
      embedded_test_server()->GetURL("/title2.html");
  const GURL second_destination_url =
      embedded_test_server()->GetURL("/title3.html");
  ASSERT_TRUE(content::NavigateToURL(tab->GetContents(), initial_url));

  actor::TaskId task_id = StartTaskOnTabs({tab});

  NavigateViaUserUi(tab, first_destination_url, OmniboxTransition());
  views::Widget* first_dialog = WaitForConfirmDialog(controller);
  ASSERT_NE(first_dialog, nullptr);

  // A second navigation replaces the dialog: the first one is destroyed (which
  // cancels only the first navigation) and a new dialog is shown.
  views::test::WidgetDestroyedWaiter destroyed_waiter(first_dialog);
  NavigateViaUserUi(tab, second_destination_url,
                    ::ui::PAGE_TRANSITION_AUTO_BOOKMARK);
  destroyed_waiter.Wait();

  views::Widget* second_dialog = WaitForConfirmDialog(controller);
  ASSERT_NE(second_dialog, nullptr);
  second_dialog->widget_delegate()->AsDialogDelegate()->AcceptDialog();

  // Accepting resolves the second navigation, not the cancelled first one.
  ASSERT_TRUE(content::WaitForLoadStop(tab->GetContents()));
  EXPECT_EQ(tab->GetContents()->GetLastCommittedURL(), second_destination_url);
  EXPECT_EQ(actor_keyed_service()->GetTask(task_id), nullptr);
}

// A task controlling two tabs shows the confirmation on the tab that is
// navigating, and not on the other tab.
IN_PROC_BROWSER_TEST_F(ActorUiTabControllerNavigationConfirmTest,
                       UserUiNavigation_ConfirmsOnNavigatingTabOnly) {
  const GURL initial_url = embedded_test_server()->GetURL("/title1.html");
  const GURL destination_url = embedded_test_server()->GetURL("/title2.html");

  tabs::TabInterface* tab_a = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(content::NavigateToURL(tab_a->GetContents(), initial_url));
  ASSERT_TRUE(AddTabAtIndex(1, initial_url,
                            ::ui::PageTransition::PAGE_TRANSITION_TYPED));
  tabs::TabInterface* tab_b = browser()->GetTabStripModel()->GetTabAtIndex(1);
  ASSERT_NE(tab_a, tab_b);

  ActorUiTabControllerInterface* controller_a =
      ActorUiTabControllerInterface::From(tab_a);
  ActorUiTabControllerInterface* controller_b =
      ActorUiTabControllerInterface::From(tab_b);
  ASSERT_NE(controller_a, nullptr);
  ASSERT_NE(controller_b, nullptr);

  actor::TaskId task_id = StartTaskOnTabs({tab_a, tab_b});
  browser()->GetTabStripModel()->ActivateTabAt(
      browser()->GetTabStripModel()->GetIndexOfTab(tab_a));

  NavigateViaUserUi(tab_a, destination_url, OmniboxTransition());

  views::Widget* dialog = WaitForConfirmDialog(controller_a);
  ASSERT_NE(dialog, nullptr);
  EXPECT_EQ(controller_b->GetActiveNavigationConfirmDialogWidgetForTesting(),
            nullptr);
  EXPECT_EQ(browser()->GetTabStripModel()->GetActiveTab(), tab_a);

  dialog->widget_delegate()->AsDialogDelegate()->CancelDialog();
  EXPECT_EQ(tab_a->GetContents()->GetLastCommittedURL(), initial_url);
  EXPECT_NE(actor_keyed_service()->GetTask(task_id), nullptr);

  actor_keyed_service()->StopTask(
      task_id, actor::ActorTask::StoppedReason::kStoppedByUser);
}

// Closing the tab while the navigation confirmation is open supersedes the
// pending navigation: its dialog closes and the tab close confirmation is shown
// instead. Cancelling keeps the tab, the original page and the task, and the
// superseded navigation is not resumed.
IN_PROC_BROWSER_TEST_F(ActorUiTabControllerNavigationConfirmTest,
                       UserUiNavigation_CloseTabWhileDialogOpen_Cancel) {
  const GURL initial_url = embedded_test_server()->GetURL("/title1.html");
  const GURL destination_url = embedded_test_server()->GetURL("/title2.html");

  TabStripModel* tab_strip = browser()->GetTabStripModel();
  tabs::TabInterface* tab = tab_strip->GetActiveTab();
  ASSERT_TRUE(content::NavigateToURL(tab->GetContents(), initial_url));
  // Keep a second tab so closing the acting tab does not close the browser.
  ASSERT_TRUE(AddTabAtIndex(1, initial_url,
                            ::ui::PageTransition::PAGE_TRANSITION_TYPED));
  tab_strip->ActivateTabAt(tab_strip->GetIndexOfTab(tab));

  ActorUiTabControllerInterface* controller =
      ActorUiTabControllerInterface::From(tab);
  ASSERT_NE(controller, nullptr);

  actor::TaskId task_id = StartTaskOnTabs({tab}, /*stop_task_on_detach=*/true);

  NavigateViaUserUi(tab, destination_url, OmniboxTransition());
  views::Widget* navigation_dialog = WaitForConfirmDialog(controller);
  ASSERT_NE(navigation_dialog, nullptr);

  views::test::WidgetDestroyedWaiter navigation_dialog_destroyed(
      navigation_dialog);
  tab_strip->CloseWebContentsAt(tab_strip->GetIndexOfTab(tab),
                                TabCloseTypes::CLOSE_USER_GESTURE);
  navigation_dialog_destroyed.Wait();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetTabCloseConfirmDialog() != nullptr; }));

  // The tab stays open until the close confirmation is answered.
  EXPECT_EQ(tab_strip->count(), 2);
  EXPECT_NE(tab_strip->GetIndexOfTab(tab), TabStripModel::kNoTab);

  GetTabCloseConfirmDialog()
      ->widget_delegate()
      ->AsDialogDelegate()
      ->CancelDialog();

  EXPECT_EQ(tab_strip->count(), 2);
  EXPECT_FALSE(tab->GetContents()->IsLoading());
  EXPECT_EQ(tab->GetContents()->GetController().GetPendingEntry(), nullptr);
  EXPECT_EQ(tab->GetContents()->GetLastCommittedURL(), initial_url);
  EXPECT_EQ(controller->GetActiveNavigationConfirmDialogWidgetForTesting(),
            nullptr);
  EXPECT_NE(actor_keyed_service()->GetTask(task_id), nullptr);

  actor_keyed_service()->StopTask(
      task_id, actor::ActorTask::StoppedReason::kStoppedByUser);
}

// As above, but accepting the tab close confirmation closes the tab and stops
// the task as a user stop rather than as a navigation away.
IN_PROC_BROWSER_TEST_F(ActorUiTabControllerNavigationConfirmTest,
                       UserUiNavigation_CloseTabWhileDialogOpen_Accept) {
  base::HistogramTester histogram_tester;
  const GURL initial_url = embedded_test_server()->GetURL("/title1.html");
  const GURL destination_url = embedded_test_server()->GetURL("/title2.html");

  TabStripModel* tab_strip = browser()->GetTabStripModel();
  tabs::TabInterface* tab = tab_strip->GetActiveTab();
  ASSERT_TRUE(content::NavigateToURL(tab->GetContents(), initial_url));
  // Keep a second tab so closing the acting tab does not close the browser.
  ASSERT_TRUE(AddTabAtIndex(1, initial_url,
                            ::ui::PageTransition::PAGE_TRANSITION_TYPED));
  tab_strip->ActivateTabAt(tab_strip->GetIndexOfTab(tab));

  ActorUiTabControllerInterface* controller =
      ActorUiTabControllerInterface::From(tab);
  ASSERT_NE(controller, nullptr);

  actor::TaskId task_id = StartTaskOnTabs({tab}, /*stop_task_on_detach=*/true);

  NavigateViaUserUi(tab, destination_url, OmniboxTransition());
  views::Widget* navigation_dialog = WaitForConfirmDialog(controller);
  ASSERT_NE(navigation_dialog, nullptr);

  views::test::WidgetDestroyedWaiter navigation_dialog_destroyed(
      navigation_dialog);
  tab_strip->CloseWebContentsAt(tab_strip->GetIndexOfTab(tab),
                                TabCloseTypes::CLOSE_USER_GESTURE);
  navigation_dialog_destroyed.Wait();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetTabCloseConfirmDialog() != nullptr; }));

  // The tab stays open until the close confirmation is answered.
  EXPECT_EQ(tab_strip->count(), 2);
  EXPECT_NE(actor_keyed_service()->GetTask(task_id), nullptr);

  content::WebContentsDestroyedWatcher tab_destroyed(tab->GetContents());
  GetTabCloseConfirmDialog()
      ->widget_delegate()
      ->AsDialogDelegate()
      ->AcceptDialog();
  tab_destroyed.Wait();

  EXPECT_EQ(tab_strip->count(), 1);
  EXPECT_EQ(actor_keyed_service()->GetTask(task_id), nullptr);
  histogram_tester.ExpectUniqueSample(
      "Actor.Task.StoppedReason",
      actor::ActorTask::StoppedReason::kStoppedByUser, 1);
}

// Deleting the tab while its BFCache Back dialog is open closes the dialog and
// ends the task without a crash.
IN_PROC_BROWSER_TEST_F(ActorUiTabControllerNavigationConfirmTest,
                       UserBackFromBackForwardCache_DeleteTabWithDialogOpen) {
  // This test relies on BFCache so don't run it if it's not available.
  if (!content::BackForwardCache::IsBackForwardCacheFeatureEnabled()) {
    GTEST_SKIP();
  }

  TabStripModel* tab_strip = browser()->GetTabStripModel();
  tabs::TabInterface* tab = tab_strip->GetActiveTab();
  ASSERT_TRUE(CommitTwoPages(tab));
  // Keep a second tab so deleting the acting tab does not close the browser.
  ASSERT_TRUE(AddTabAtIndex(1, FirstUrl(), ::ui::PAGE_TRANSITION_TYPED));
  tab_strip->ActivateTabAt(tab_strip->GetIndexOfTab(tab));

  ActorUiTabControllerInterface* controller =
      ActorUiTabControllerInterface::From(tab);
  ASSERT_NE(controller, nullptr);
  actor::TaskId task_id = StartTaskOnTabs({tab}, /*stop_task_on_detach=*/true);

  content::DidStartNavigationObserver back_observer(tab->GetContents());
  views::Widget* dialog =
      ExecuteAndWaitForConfirmDialog(IDC_BACK, controller, back_observer);
  ASSERT_NE(dialog, nullptr);
  views::test::WidgetDestroyedWaiter dialog_destroyed(dialog);

  tab_strip->DetachAndDeleteWebContentsAt(tab_strip->GetIndexOfTab(tab));
  dialog_destroyed.Wait();
  FlushTaskQueue();

  EXPECT_EQ(tab_strip->count(), 1);
  EXPECT_EQ(actor_keyed_service()->GetTask(task_id), nullptr);
}

// Completing the task closes the tab-close dialog and keeps the tab open.
// Closing the tab again succeeds without a dialog.
IN_PROC_BROWSER_TEST_F(ActorUiTabControllerNavigationConfirmTest,
                       TabCloseDialogDismissedWhenTaskStops) {
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  tabs::TabInterface* tab0 = OpenTwoTabs().first;

  actor::TaskId task_id = StartTaskOnTabs({tab0}, /*stop_task_on_detach=*/true);

  views::Widget* dialog = CloseTabAndWaitForConfirmDialog(tab0);
  ASSERT_NE(dialog, nullptr);
  views::test::WidgetDestroyedWaiter dialog_destroyed(dialog);

  actor_keyed_service()->StopTask(
      task_id, actor::ActorTask::StoppedReason::kTaskComplete);
  WaitForTabCloseDialogDismissed(dialog_destroyed, tab0, 2);

  content::WebContentsDestroyedWatcher tab_destroyed(tab0->GetContents());
  tab_strip->CloseWebContentsAt(tab_strip->GetIndexOfTab(tab0),
                                TabCloseTypes::CLOSE_USER_GESTURE);
  tab_destroyed.Wait();

  EXPECT_EQ(tab_strip->count(), 1);
  EXPECT_EQ(GetTabCloseConfirmDialog(), nullptr);
}

// A failed task closes the tab-close dialog and keeps the tab open.
IN_PROC_BROWSER_TEST_F(ActorUiTabControllerNavigationConfirmTest,
                       TabCloseDialogDismissedWhenTaskFails) {
  tabs::TabInterface* tab0 = OpenTwoTabs().first;

  actor::TaskId task_id = StartTaskOnTabs({tab0}, /*stop_task_on_detach=*/true);

  views::Widget* dialog = CloseTabAndWaitForConfirmDialog(tab0);
  ASSERT_NE(dialog, nullptr);
  views::test::WidgetDestroyedWaiter dialog_destroyed(dialog);

  actor_keyed_service()->StopTask(task_id,
                                  actor::ActorTask::StoppedReason::kModelError);
  WaitForTabCloseDialogDismissed(dialog_destroyed, tab0, 2);
}

// Completing the task closes the dialog and cancels a pending window close.
IN_PROC_BROWSER_TEST_F(ActorUiTabControllerNavigationConfirmTest,
                       WindowCloseDialogDismissedWhenTaskStops) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(content::NavigateToURL(tab->GetContents(), FirstUrl()));

  actor::TaskId task_id = StartTaskOnTabs({tab}, /*stop_task_on_detach=*/true);

  UnloadController* unload_controller = UnloadController::From(browser());
  ASSERT_NE(unload_controller, nullptr);
  EXPECT_FALSE(unload_controller->HandleBeforeClose());
  views::Widget* dialog = WaitForTabCloseConfirmDialog();
  ASSERT_NE(dialog, nullptr);
  EXPECT_TRUE(unload_controller->is_attempting_to_close_browser());
  views::test::WidgetDestroyedWaiter dialog_destroyed(dialog);

  actor_keyed_service()->StopTask(
      task_id, actor::ActorTask::StoppedReason::kTaskComplete);
  WaitForTabCloseDialogDismissed(dialog_destroyed, tab, 1);
  EXPECT_FALSE(unload_controller->is_attempting_to_close_browser());
  EXPECT_FALSE(unload_controller->is_delete_scheduled());
}

// Closing a group closes tab1 at once, because another dialog is open on it.
// That stops the task while TabStripModel is still closing the group. The
// dialog on tab0 must close afterwards, and tab0 stays open.
IN_PROC_BROWSER_TEST_F(ActorUiTabControllerNavigationConfirmTest,
                       GroupCloseDialogDismissedWhenOtherTabCloses) {
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  auto [tab0, tab1] = OpenTwoTabs();
  // Keep a tab outside the group so the browser stays open.
  ASSERT_TRUE(AddTabAtIndex(2, FirstUrl(), ::ui::PAGE_TRANSITION_TYPED));
  tab_strip->ActivateTabAt(tab_strip->GetIndexOfTab(tab0));

  StartTaskOnTabs({tab0, tab1}, /*stop_task_on_detach=*/true);
  std::unique_ptr<tabs::ScopedTabModalUI> other_dialog = tab1->ShowModalUI();

  tab_strip->CloseAllTabsInGroup(tab_strip->AddToNewGroup({0, 1}));
  views::Widget* dialog = GetTabCloseConfirmDialog();
  ASSERT_NE(dialog, nullptr);
  views::test::WidgetDestroyedWaiter dialog_destroyed(dialog);

  WaitForTabCloseDialogDismissed(dialog_destroyed, tab0, 2);
}

// Detaching the tab from a multi-tab task closes its dialog and keeps the
// task running on the other tab.
IN_PROC_BROWSER_TEST_F(ActorUiTabControllerNavigationConfirmTest,
                       TabCloseDialogDismissedWhenTabRemovedFromTask) {
  auto [tab0, tab1] = OpenTwoTabs();

  actor::TaskId task_id = StartTaskOnTabs({tab0, tab1});

  views::Widget* dialog = CloseTabAndWaitForConfirmDialog(tab0);
  ASSERT_NE(dialog, nullptr);
  views::test::WidgetDestroyedWaiter dialog_destroyed(dialog);

  actor::ActorTask* task = actor_keyed_service()->GetTask(task_id);
  ASSERT_NE(task, nullptr);
  task->RemoveActorSurface(ActorSurfaceHandle::From(tab0->GetHandle()));

  WaitForTabCloseDialogDismissed(dialog_destroyed, tab0, 2);
  EXPECT_TRUE(actor_keyed_service()->IsActiveOnTab(*tab1));

  actor_keyed_service()->StopTask(
      task_id, actor::ActorTask::StoppedReason::kStoppedByUser);
}

// Pausing the task closes the tab-close dialog and keeps the tab open.
IN_PROC_BROWSER_TEST_F(ActorUiTabControllerNavigationConfirmTest,
                       TabCloseDialogDismissedWhenTaskPaused) {
  tabs::TabInterface* tab0 = OpenTwoTabs().first;

  actor::TaskId task_id = StartTaskOnTabs({tab0});

  views::Widget* dialog = CloseTabAndWaitForConfirmDialog(tab0);
  ASSERT_NE(dialog, nullptr);
  views::test::WidgetDestroyedWaiter dialog_destroyed(dialog);

  actor::ActorTask* task = actor_keyed_service()->GetTask(task_id);
  ASSERT_NE(task, nullptr);
  task->Pause(/*from_actor=*/false);

  WaitForTabCloseDialogDismissed(dialog_destroyed, tab0, 2);

  actor_keyed_service()->StopTask(
      task_id, actor::ActorTask::StoppedReason::kStoppedByUser);
}

// Waiting under actor control keeps the dialog open. Handing control to the
// user closes it.
IN_PROC_BROWSER_TEST_F(ActorUiTabControllerNavigationConfirmTest,
                       TabCloseDialogWaitingOnUserControl) {
  tabs::TabInterface* tab0 = OpenTwoTabs().first;

  actor::TaskId task_id = StartTaskOnTabs({tab0});

  views::Widget* dialog = CloseTabAndWaitForConfirmDialog(tab0);
  ASSERT_NE(dialog, nullptr);

  actor::ActorTask* task = actor_keyed_service()->GetTask(task_id);
  ASSERT_NE(task, nullptr);
  task->Interrupt(/*retain_user_control=*/false);
  FlushTaskQueue();
  ASSERT_EQ(GetTabCloseConfirmDialog(), dialog);
  EXPECT_FALSE(dialog->IsClosed());

  task->Uninterrupt(std::nullopt);
  views::test::WidgetDestroyedWaiter dialog_destroyed(dialog);
  task->Interrupt(/*retain_user_control=*/true);

  WaitForTabCloseDialogDismissed(dialog_destroyed, tab0, 2);

  actor_keyed_service()->StopTask(
      task_id, actor::ActorTask::StoppedReason::kStoppedByUser);
}

// Stopping a task on another tab does not close this tab's dialog.
IN_PROC_BROWSER_TEST_F(ActorUiTabControllerNavigationConfirmTest,
                       TabCloseDialogStaysOpenWhenUnrelatedTaskStops) {
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  auto [tab0, tab1] = OpenTwoTabs();

  actor::TaskId task0 = StartTaskOnTabs({tab0});
  actor::TaskId task1 = StartTaskOnTabs({tab1});

  views::Widget* dialog = CloseTabAndWaitForConfirmDialog(tab0);
  ASSERT_NE(dialog, nullptr);

  actor_keyed_service()->StopTask(
      task1, actor::ActorTask::StoppedReason::kTaskComplete);
  FlushTaskQueue();
  ASSERT_EQ(GetTabCloseConfirmDialog(), dialog);
  EXPECT_FALSE(dialog->IsClosed());

  dialog->widget_delegate()->AsDialogDelegate()->CancelDialog();
  FlushTaskQueue();
  EXPECT_EQ(tab_strip->count(), 2);

  actor_keyed_service()->StopTask(
      task0, actor::ActorTask::StoppedReason::kStoppedByUser);
}

// A dialog that just closed must not affect a newer dialog on another tab,
// and the first tab must still clear its closing state.
IN_PROC_BROWSER_TEST_F(ActorUiTabControllerNavigationConfirmTest,
                       TabCloseDialogStaysOpenAfterOtherTabDialogCloses) {
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  auto [tab0, tab1] = OpenTwoTabs();

  actor::TaskId task0 = StartTaskOnTabs({tab0});
  actor::TaskId task1 = StartTaskOnTabs({tab1});

  views::Widget* first_dialog = CloseTabAndWaitForConfirmDialog(tab0);
  ASSERT_NE(first_dialog, nullptr);
  EXPECT_TRUE(tab0->GetContents()->GetClosedByUserGesture());
  first_dialog->Close();
  EXPECT_EQ(GetTabCloseConfirmDialog(), nullptr);

  // Open the second dialog before any queued task can run.
  tab_strip->CloseWebContentsAt(tab_strip->GetIndexOfTab(tab1),
                                TabCloseTypes::CLOSE_USER_GESTURE);
  views::Widget* second_dialog = GetTabCloseConfirmDialog();
  ASSERT_NE(second_dialog, nullptr);

  FlushTaskQueue();
  ASSERT_EQ(GetTabCloseConfirmDialog(), second_dialog);
  EXPECT_FALSE(second_dialog->IsClosed());
  EXPECT_FALSE(tab0->GetContents()->GetClosedByUserGesture());
  EXPECT_EQ(tab_strip->count(), 2);

  second_dialog->widget_delegate()->AsDialogDelegate()->CancelDialog();
  FlushTaskQueue();
  actor_keyed_service()->StopTask(
      task0, actor::ActorTask::StoppedReason::kStoppedByUser);
  actor_keyed_service()->StopTask(
      task1, actor::ActorTask::StoppedReason::kStoppedByUser);
}

// Closing the same tab again right after Esc must ask again. The tab must not
// close without a dialog while its task is running.
IN_PROC_BROWSER_TEST_F(ActorUiTabControllerNavigationConfirmTest,
                       TabCloseDialogShownAgainAfterEsc) {
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  tabs::TabInterface* tab0 = OpenTwoTabs().first;

  actor::TaskId task_id = StartTaskOnTabs({tab0});

  views::Widget* first_dialog = CloseTabAndWaitForConfirmDialog(tab0);
  ASSERT_NE(first_dialog, nullptr);
  first_dialog->CloseWithReason(views::Widget::ClosedReason::kEscKeyPressed);
  EXPECT_EQ(GetTabCloseConfirmDialog(), nullptr);

  // Close the tab again before any queued task can run.
  tab_strip->CloseWebContentsAt(tab_strip->GetIndexOfTab(tab0),
                                TabCloseTypes::CLOSE_USER_GESTURE);
  views::Widget* second_dialog = GetTabCloseConfirmDialog();
  ASSERT_NE(second_dialog, nullptr);

  FlushTaskQueue();
  ASSERT_EQ(GetTabCloseConfirmDialog(), second_dialog);
  EXPECT_FALSE(second_dialog->IsClosed());
  EXPECT_TRUE(tab0->GetContents()->GetClosedByUserGesture());
  EXPECT_EQ(tab_strip->count(), 2);

  second_dialog->widget_delegate()->AsDialogDelegate()->CancelDialog();
  FlushTaskQueue();
  actor_keyed_service()->StopTask(
      task_id, actor::ActorTask::StoppedReason::kStoppedByUser);
}

// Accepting the first dialog during a two-tab window close opens the second
// tab's dialog synchronously before AcceptDialog() closes the first widget.
// The stale MakeCloseSynchronous callback must not clear the second dialog.
// Accepting both dialogs closes the window.
IN_PROC_BROWSER_TEST_F(ActorUiTabControllerNavigationConfirmTest,
                       WindowCloseAcceptKeepsNextTabDialogOpen) {
  auto [tab0, tab1] = OpenTwoTabs();

  StartTaskOnTabs({tab0});
  StartTaskOnTabs({tab1});

  ui_test_utils::BrowserDestroyedObserver browser_destroyed(browser());
  UnloadController* unload_controller = UnloadController::From(browser());
  ASSERT_NE(unload_controller, nullptr);
  EXPECT_FALSE(unload_controller->HandleBeforeClose());
  views::Widget* first_dialog = WaitForTabCloseConfirmDialog();
  ASSERT_NE(first_dialog, nullptr);
  views::test::WidgetDestroyedWaiter first_destroyed(first_dialog);

  first_dialog->widget_delegate()->AsDialogDelegate()->AcceptDialog();

  views::Widget* second_dialog = GetTabCloseConfirmDialog();
  ASSERT_NE(second_dialog, nullptr);
  ASSERT_NE(second_dialog, first_dialog);

  first_destroyed.Wait();
  FlushTaskQueue();

  ASSERT_EQ(GetTabCloseConfirmDialog(), second_dialog);
  EXPECT_FALSE(second_dialog->IsClosed());
  EXPECT_TRUE(unload_controller->is_attempting_to_close_browser());

  second_dialog->widget_delegate()->AsDialogDelegate()->AcceptDialog();
  browser_destroyed.Wait();
}

// The dialog closes when its page moves to another site. The tab stays open,
// and closing it again asks again.
IN_PROC_BROWSER_TEST_F(ActorUiTabControllerNavigationConfirmTest,
                       TabCloseDialogClosesOnCrossSiteNavigation) {
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  tabs::TabInterface* tab0 = OpenTwoTabs().first;

  actor::TaskId task_id = StartTaskOnTabs({tab0});

  ASSERT_NE(CloseTabAndWaitForConfirmDialog(tab0), nullptr);
  EXPECT_TRUE(tab0->GetContents()->GetClosedByUserGesture());

  // about:blank has no host, so it counts as another site.
  content::TestNavigationObserver observer(tab0->GetContents());
  ASSERT_TRUE(
      content::ExecJs(tab0->GetContents(),
                      "setTimeout(() => location.href = 'about:blank', 0)"));
  observer.Wait();
  EXPECT_EQ(GetTabCloseConfirmDialog(), nullptr);
  FlushTaskQueue();
  EXPECT_EQ(tab0->GetContents()->GetLastCommittedURL(), GURL("about:blank"));
  EXPECT_FALSE(tab0->GetContents()->GetClosedByUserGesture());
  EXPECT_EQ(tab_strip->count(), 2);

  views::Widget* second_dialog = CloseTabAndWaitForConfirmDialog(tab0);
  ASSERT_NE(second_dialog, nullptr);

  second_dialog->widget_delegate()->AsDialogDelegate()->CancelDialog();
  FlushTaskQueue();
  actor_keyed_service()->StopTask(
      task_id, actor::ActorTask::StoppedReason::kStoppedByUser);
}

// Deleting a tab while its task still controls it is not a cancel. The window
// must still close.
IN_PROC_BROWSER_TEST_F(ActorUiTabControllerNavigationConfirmTest,
                       WindowCloseContinuesWhenDialogTabIsDeleted) {
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  tabs::TabInterface* tab0 = OpenTwoTabs().first;

  StartTaskOnTabs({tab0}, /*stop_task_on_detach=*/true);

  ui_test_utils::BrowserDestroyedObserver browser_destroyed(browser());
  UnloadController* unload_controller = UnloadController::From(browser());
  ASSERT_NE(unload_controller, nullptr);
  EXPECT_FALSE(unload_controller->HandleBeforeClose());
  ASSERT_NE(WaitForTabCloseConfirmDialog(), nullptr);

  tab_strip->DetachAndDeleteWebContentsAt(tab_strip->GetIndexOfTab(tab0));
  ASSERT_TRUE(unload_controller->is_attempting_to_close_browser());
  browser_destroyed.Wait();
}

// Completing the task closes the navigation dialog and keeps the current page.
IN_PROC_BROWSER_TEST_F(ActorUiTabControllerNavigationConfirmTest,
                       NavigationConfirmDialogDismissedWhenTaskStops) {
  ExpectNavigationConfirmDialogDismissedOnStop(
      actor::ActorTask::StoppedReason::kTaskComplete);
}

// Cancelling the task closes the navigation dialog and keeps the current page.
IN_PROC_BROWSER_TEST_F(ActorUiTabControllerNavigationConfirmTest,
                       NavigationConfirmDialogDismissedWhenTaskCancelled) {
  ExpectNavigationConfirmDialogDismissedOnStop(
      actor::ActorTask::StoppedReason::kStoppedByUser);
}

}  // namespace
}  // namespace actor::ui
