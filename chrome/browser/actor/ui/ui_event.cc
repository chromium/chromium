// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/ui/ui_event.h"

#include <utility>

#include "chrome/common/actor.mojom-shared.h"

namespace actor::ui {

StartTask::StartTask(actor::TaskId id) : task_id(id) {}
StartTask::~StartTask() = default;
StartTask::StartTask(const StartTask&) = default;

StopTask::StopTask(actor::TaskId id,
                   ActorTask::State final_state,
                   const std::string& title,
                   tabs::TabInterface::Handle last_acted_on_tab_handle,
                   ActorTask::TaskDuration duration,
                   glic::mojom::FeatureMode feature_mode,
                   std::optional<TaskSourceInfo> source_info)
    : task_id(id),
      final_state(final_state),
      title(title),
      last_acted_on_tab_handle(last_acted_on_tab_handle),
      duration(duration),
      feature_mode(feature_mode),
      source_info(std::move(source_info)) {
  CHECK(ActorTask::IsCompletedState(final_state), base::NotFatalUntil::M161);
}
StopTask::~StopTask() = default;
StopTask::StopTask(const StopTask&) = default;

TaskStateChanged::TaskStateChanged(actor::TaskId id, ActorTask::State state)
    : task_id(id), state(state) {}
TaskStateChanged::TaskStateChanged(const TaskStateChanged&) = default;
TaskStateChanged::~TaskStateChanged() = default;

TaskStepProgressUpdated::TaskStepProgressUpdated(actor::TaskId id,
                                                 std::string step_progress)
    : task_id(id), step_progress(std::move(step_progress)) {}
TaskStepProgressUpdated::TaskStepProgressUpdated(
    const TaskStepProgressUpdated&) = default;
TaskStepProgressUpdated::TaskStepProgressUpdated(TaskStepProgressUpdated&&) =
    default;
TaskStepProgressUpdated::~TaskStepProgressUpdated() = default;

TaskActRequested::TaskActRequested(actor::TaskId id) : task_id(id) {}
TaskActRequested::~TaskActRequested() = default;
TaskActRequested::TaskActRequested(const TaskActRequested&) = default;

StartingToActOnTab::StartingToActOnTab(tabs::TabInterface::Handle th,
                                       actor::TaskId id)
    : tab_handle(th), task_id(id) {}
StartingToActOnTab::~StartingToActOnTab() = default;
StartingToActOnTab::StartingToActOnTab(const StartingToActOnTab&) = default;

StoppedActingOnTab::StoppedActingOnTab(tabs::TabInterface::Handle th)
    : tab_handle(th) {}
StoppedActingOnTab::~StoppedActingOnTab() = default;
StoppedActingOnTab::StoppedActingOnTab(const StoppedActingOnTab&) = default;

MouseClick::MouseClick(tabs::TabInterface::Handle th,
                       actor::mojom::ClickType ct,
                       actor::mojom::ClickCount cc)
    : tab_handle(th), click_type(ct), click_count(cc) {}
MouseClick::~MouseClick() = default;
MouseClick::MouseClick(const MouseClick&) = default;

MouseMove::MouseMove(tabs::TabInterface::Handle th,
                     std::optional<gfx::Point> t,
                     TargetSource s)
    : tab_handle(th), target(t), target_source(s) {}
MouseMove::~MouseMove() = default;
MouseMove::MouseMove(const MouseMove&) = default;

}  // namespace actor::ui
