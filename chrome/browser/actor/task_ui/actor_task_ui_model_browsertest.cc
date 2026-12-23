// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/task_ui/actor_task_ui_model.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/scoped_observation.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_task_options.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/actor_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/side_panel/actor_task/actor_task_side_panel_coordinator.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/task_id.h"
#include "components/actor/core/task_source_info.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "url/gurl.h"

namespace actor {

namespace {

using Control = ActorTaskUiModel::Control;
using Controls = ActorTaskUiModel::Controls;
using Lifecycle = ActorTaskUiModel::Lifecycle;
using TaskUiId = ActorTaskUiModel::TaskUiId;
using TaskView = ActorTaskUiModel::TaskView;

class RecordingObserver : public ActorTaskUiModel::Observer {
 public:
  explicit RecordingObserver(ActorTaskUiModel& model) {
    observation_.Observe(&model);
  }
  ~RecordingObserver() override = default;

  void OnTaskUpdated(const TaskView& task) override {
    updates_.push_back(task);
  }

  const std::vector<TaskView>& updates() const { return updates_; }
  void Clear() { updates_.clear(); }

 private:
  std::vector<TaskView> updates_;
  base::ScopedObservation<ActorTaskUiModel, ActorTaskUiModel::Observer>
      observation_{this};
};

class ActorTaskUiModelBrowserTest : public InProcessBrowserTest {
 public:
  ActorTaskUiModelBrowserTest() {
    // Enable the actor task side panel. Disable the tab-close confirm dialog,
    // which currently prompts for all active ActorTasks regardless of
    // `stop_task_on_detach` (tracked per-caller in b/594876556).
    features_.InitWithFeatures(
        /*enabled_features=*/{features::kActorTaskUi},
        /*disabled_features=*/{features::kGlicConfirmTabClose});
  }
  ~ActorTaskUiModelBrowserTest() override = default;

 protected:
  ActorKeyedService& GetActorService() {
    ActorKeyedService* service =
        ActorKeyedService::Get(browser()->GetProfile());
    CHECK(service);
    return *service;
  }

  ActorTaskUiModel& GetUiModel() {
    ActorTaskUiModel* model = GetActorService().GetActorTaskUiModel();
    CHECK(model);
    return *model;
  }

  // Opens a new foreground tab so closing it leaves the browser window open.
  tabs::TabInterface& OpenSecondTab() {
    ui_test_utils::NavigateToURLWithDisposition(
        browser(), GURL("about:blank"),
        ::ui::mojom::WindowOpenDisposition::kNewForegroundTab,
        ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
    tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
    CHECK(tab);
    return *tab;
  }

  // Creates a browser-actuator task running on `tab` with
  // `stop_task_on_detach=false` and returns its actor task ID and UI model ID.
  // The task starts from a Gemini conversation, so its client allows every
  // control.
  std::pair<TaskId, TaskUiId> StartRunningTaskOnTab(tabs::TabInterface& tab) {
    const TaskId task_id = GetActorService().CreateTask(
        TaskSourceInfo(
            TaskSourceInfo::Client::kBrowserActuator,
            TaskSourceInfo::Conversation{
                .provider = TaskSourceInfo::Conversation::Provider::kGemini,
                .id = "conversation"}),
        NoEnterprisePolicyChecker());
    ActorTask* task = GetActorService().GetTask(task_id);
    CHECK(task);

    base::test::TestFuture<mojom::ActionResultPtr> add_tab_future;
    task->AddActorSurface(ActorSurfaceHandle::From(tab.GetHandle()),
                          /*stop_task_on_detach=*/false,
                          add_tab_future.GetCallback());
    ExpectOkResult(add_tab_future);

    task->SetState(ActorTask::State::kActing);

    std::vector<TaskView> views = GetUiModel().GetTasks();
    CHECK_EQ(views.size(), 1u);
    CHECK(views[0].actor_task_id == task_id);
    return {task_id, views[0].id};
  }

  // Creates a browser-actuator task running on a task-owned headless surface
  // and returns its actor task ID and UI model ID.
  std::pair<TaskId, TaskUiId> StartRunningHeadlessTask() {
    ActorTaskOptions options;
    options.execution_mode = proto::TargetSurface::HEADLESS;
    const TaskId task_id = GetActorService().CreateTaskWithOptionsForTesting(
        TaskSourceInfo(
            TaskSourceInfo::Client::kBrowserActuator,
            TaskSourceInfo::Conversation{
                .provider = TaskSourceInfo::Conversation::Provider::kGemini,
                .id = "conversation"}),
        NoEnterprisePolicyChecker(), std::move(options));
    ActorTask* task = GetActorService().GetTask(task_id);
    CHECK(task);
    task->SetState(ActorTask::State::kActing);

    std::vector<TaskView> views = GetUiModel().GetTasks();
    CHECK_EQ(views.size(), 1u);
    CHECK(views[0].actor_task_id == task_id);
    return {task_id, views[0].id};
  }

 private:
  base::test::ScopedFeatureList features_;
};

IN_PROC_BROWSER_TEST_F(ActorTaskUiModelBrowserTest,
                       ClosingActingTabKeepsTaskRunningAndDropsTakeOver) {
  tabs::TabInterface& acting_tab = OpenSecondTab();
  const ActorSurfaceHandle acting_surface =
      ActorSurfaceHandle::From(acting_tab.GetHandle());
  const auto [task_id, ui_id] = StartRunningTaskOnTab(acting_tab);

  std::optional<TaskView> before = GetUiModel().GetTask(ui_id);
  ASSERT_TRUE(before.has_value());
  EXPECT_EQ(before->lifecycle, Lifecycle::kRunning);
  EXPECT_EQ(before->actor_surface_handle, acting_surface);
  EXPECT_EQ(before->allowed_controls,
            (Controls{Control::kStop, Control::kPause, Control::kTakeOver}));

  RecordingObserver observer(GetUiModel());

  const int tab_index =
      browser()->GetTabStripModel()->GetIndexOfTab(&acting_tab);
  ASSERT_NE(tab_index, TabStripModel::kNoTab);
  browser()->GetTabStripModel()->CloseWebContentsAt(
      tab_index, TabCloseTypes::CLOSE_USER_GESTURE);

  // The task stays active, detaches the closed surface, and notifies the model
  // so `Control::kTakeOver` is removed immediately.
  ActorTask* task = GetActorService().GetTask(task_id);
  ASSERT_NE(task, nullptr);
  EXPECT_FALSE(task->IsCompleted());
  EXPECT_EQ(task->GetState(), ActorTask::State::kActing);
  EXPECT_FALSE(task->HasActorSurface(acting_surface));

  ASSERT_FALSE(observer.updates().empty());
  EXPECT_EQ(observer.updates().back().id, ui_id);
  EXPECT_EQ(observer.updates().back().lifecycle, Lifecycle::kRunning);
  EXPECT_EQ(observer.updates().back().allowed_controls,
            (Controls{Control::kStop, Control::kPause}));

  std::optional<TaskView> after = GetUiModel().GetTask(ui_id);
  ASSERT_TRUE(after.has_value());
  EXPECT_EQ(after->lifecycle, Lifecycle::kRunning);
  EXPECT_EQ(after->actor_surface_handle, acting_surface);
  EXPECT_EQ(after->allowed_controls,
            (Controls{Control::kStop, Control::kPause}));

  // Further task progress still flows to the model after the tab closes.
  observer.Clear();
  task->SetStepProgress("Continuing in background");
  ASSERT_EQ(observer.updates().size(), 1u);
  ASSERT_EQ(observer.updates()[0].worklog.size(), 1u);
  EXPECT_EQ(observer.updates()[0].worklog[0].text, "Continuing in background");

  // Controls on the model still reach the task after the tab closes.
  GetUiModel().Stop(ui_id);
  EXPECT_TRUE(base::test::RunUntil([&]() {
    std::optional<TaskView> current = GetUiModel().GetTask(ui_id);
    return current.has_value() && current->lifecycle == Lifecycle::kCancelled;
  }));
}

IN_PROC_BROWSER_TEST_F(ActorTaskUiModelBrowserTest,
                       ClosingSidePanelKeepsTaskRunningAndListed) {
  tabs::TabInterface& acting_tab = OpenSecondTab();
  const auto [task_id, ui_id] = StartRunningTaskOnTab(acting_tab);

  ActorTaskSidePanelCoordinator* coordinator =
      ActorTaskSidePanelCoordinator::From(browser());
  ASSERT_NE(coordinator, nullptr);
  SidePanelUI* side_panel_ui = SidePanelUI::From(browser());
  ASSERT_NE(side_panel_ui, nullptr);
  const SidePanelEntryKey actor_task_key(SidePanelEntryId::kActorTask);

  coordinator->Show();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(actor_task_key);
  }));

  coordinator->Close();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !side_panel_ui->IsSidePanelEntryShowing(actor_task_key);
  }));

  ActorTask* task = GetActorService().GetTask(task_id);
  ASSERT_NE(task, nullptr);
  EXPECT_FALSE(task->IsCompleted());
  EXPECT_EQ(task->GetState(), ActorTask::State::kActing);

  std::optional<TaskView> task_view = GetUiModel().GetTask(ui_id);
  ASSERT_TRUE(task_view.has_value());
  EXPECT_EQ(task_view->actor_task_id, task_id);
  EXPECT_EQ(task_view->lifecycle, Lifecycle::kRunning);
  EXPECT_EQ(task_view->allowed_controls,
            (Controls{Control::kStop, Control::kPause, Control::kTakeOver}));

  // Updates that arrive while the side panel is closed are preserved.
  task->SetStepProgress("Updated while panel closed");
  task_view = GetUiModel().GetTask(ui_id);
  ASSERT_TRUE(task_view.has_value());
  ASSERT_EQ(task_view->worklog.size(), 1u);
  EXPECT_EQ(task_view->worklog[0].text, "Updated while panel closed");
}

IN_PROC_BROWSER_TEST_F(ActorTaskUiModelBrowserTest,
                       FocusTabFocusesBackgroundActingTabWithoutTakingOver) {
  tabs::TabInterface& acting_tab = OpenSecondTab();
  const auto [task_id, ui_id] = StartRunningTaskOnTab(acting_tab);

  TabStripModel* tab_strip = browser()->GetTabStripModel();
  ASSERT_EQ(tab_strip->GetActiveTab(), &acting_tab);

  // Switch away so the acting tab is in the background.
  tab_strip->ActivateTabAt(0);
  ASSERT_NE(tab_strip->GetActiveTab(), &acting_tab);

  GetUiModel().FocusTab(ui_id);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return tab_strip->GetActiveTab() == &acting_tab; }));

  ActorTask* task = GetActorService().GetTask(task_id);
  ASSERT_NE(task, nullptr);
  EXPECT_EQ(task->GetState(), ActorTask::State::kActing);
  EXPECT_FALSE(task->IsTakenOver());

  // Focusing the tab still works after the task completes.
  GetActorService().StopTask(task_id, ActorTask::StoppedReason::kTaskComplete);
  ASSERT_EQ(GetUiModel().GetTask(ui_id)->lifecycle, Lifecycle::kSucceeded);

  tab_strip->ActivateTabAt(0);
  ASSERT_NE(tab_strip->GetActiveTab(), &acting_tab);

  GetUiModel().FocusTab(ui_id);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return tab_strip->GetActiveTab() == &acting_tab; }));
}

IN_PROC_BROWSER_TEST_F(ActorTaskUiModelBrowserTest,
                       TakeOverPromotesHeadlessTaskAndTakesOver) {
  auto allow_headless = SetSupportsHeadlessSurfaceCreationForTesting(true);
  const auto [task_id, ui_id] = StartRunningHeadlessTask();

  std::optional<TaskView> before = GetUiModel().GetTask(ui_id);
  ASSERT_TRUE(before.has_value());
  const ActorSurfaceHandle handle = before->actor_surface_handle;
  ASSERT_TRUE(handle.Get());
  ASSERT_FALSE(handle.Get()->IsTab());
  EXPECT_TRUE(before->allowed_controls.Has(Control::kTakeOver));

  TabStripModel* tab_strip = browser()->GetTabStripModel();
  const int initial_tab_count = tab_strip->count();

  GetUiModel().TakeOver(ui_id);
  EXPECT_TRUE(base::test::RunUntil([&]() {
    ActorTask* task = GetActorService().GetTask(task_id);
    return task && task->IsTakenOver();
  }));

  EXPECT_EQ(tab_strip->count(), initial_tab_count + 1);
  ASSERT_TRUE(handle.Get());
  EXPECT_TRUE(handle.Get()->IsTab());
  tabs::TabInterface* promoted_tab = handle.GetTabHandle().Get();
  ASSERT_TRUE(promoted_tab);
  EXPECT_EQ(tab_strip->GetActiveTab(), promoted_tab);
  EXPECT_EQ(GetUiModel().GetTask(ui_id)->lifecycle, Lifecycle::kUserInControl);
}

IN_PROC_BROWSER_TEST_F(ActorTaskUiModelBrowserTest,
                       FocusTabPromotesHeadlessTaskWithoutTakingOver) {
  auto allow_headless = SetSupportsHeadlessSurfaceCreationForTesting(true);
  const auto [task_id, ui_id] = StartRunningHeadlessTask();

  std::optional<TaskView> before = GetUiModel().GetTask(ui_id);
  ASSERT_TRUE(before.has_value());
  const ActorSurfaceHandle handle = before->actor_surface_handle;
  ASSERT_TRUE(handle.Get());
  ASSERT_FALSE(handle.Get()->IsTab());

  TabStripModel* tab_strip = browser()->GetTabStripModel();
  const int initial_tab_count = tab_strip->count();

  GetUiModel().FocusTab(ui_id);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return handle.Get() && handle.Get()->IsTab(); }));

  EXPECT_EQ(tab_strip->count(), initial_tab_count + 1);
  tabs::TabInterface* promoted_tab = handle.GetTabHandle().Get();
  ASSERT_TRUE(promoted_tab);
  EXPECT_EQ(tab_strip->GetActiveTab(), promoted_tab);

  ActorTask* task = GetActorService().GetTask(task_id);
  ASSERT_NE(task, nullptr);
  EXPECT_EQ(task->GetState(), ActorTask::State::kActing);
  EXPECT_FALSE(task->IsTakenOver());
  EXPECT_EQ(GetUiModel().GetTask(ui_id)->lifecycle, Lifecycle::kRunning);
}

}  // namespace

}  // namespace actor
