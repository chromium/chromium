// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/actor_task/side_panel/actor_task_side_panel_task_selector.h"

#include <optional>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "chrome/browser/actor/task_ui/actor_task_ui_model.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"

namespace {

bool IsTerminalLifecycle(actor::ActorTaskUiModel::Lifecycle lifecycle) {
  using Lifecycle = actor::ActorTaskUiModel::Lifecycle;
  switch (lifecycle) {
    case Lifecycle::kStarting:
    case Lifecycle::kRunning:
    case Lifecycle::kPaused:
    case Lifecycle::kNeedsUser:
    case Lifecycle::kUserInControl:
      return false;
    case Lifecycle::kSucceeded:
    case Lifecycle::kFailed:
    case Lifecycle::kCancelled:
      return true;
  }
}

}  // namespace

ActorTaskSidePanelTaskSelector::ActorTaskSidePanelTaskSelector(
    content::WebContents* web_contents,
    actor::ActorTaskUiModel* model,
    OnSelectedTaskChangedCallback on_selected_task_changed)
    : web_contents_(web_contents),
      model_(model),
      on_selected_task_changed_(std::move(on_selected_task_changed)) {
  if (!model_) {
    MaybeNotifySelectedTaskChanged();
    return;
  }
  model_observation_.Observe(model_);
  if (web_contents_) {
    browser_window_subscription_ = webui::RegisterBrowserWindowInterfaceChanged(
        web_contents_,
        base::BindRepeating(
            &ActorTaskSidePanelTaskSelector::UpdateTabListObservation,
            base::Unretained(this)));
  }
  UpdateTabListObservation();
}

ActorTaskSidePanelTaskSelector::~ActorTaskSidePanelTaskSelector() = default;

void ActorTaskSidePanelTaskSelector::OnActiveTabChanged(
    TabListInterface& tab_list,
    tabs::TabInterface* tab) {
  MaybeNotifySelectedTaskChanged();
}

void ActorTaskSidePanelTaskSelector::OnTabListDestroyed(
    TabListInterface& tab_list) {
  tab_list_observation_.Reset();
  MaybeNotifySelectedTaskChanged();
}

void ActorTaskSidePanelTaskSelector::OnTaskUpdated(
    const actor::ActorTaskUiModel::TaskView& task) {
  MaybeNotifySelectedTaskChanged();
}

void ActorTaskSidePanelTaskSelector::OnTaskRemoved(
    actor::ActorTaskUiModel::TaskUiId id) {
  MaybeNotifySelectedTaskChanged();
}

void ActorTaskSidePanelTaskSelector::UpdateTabListObservation() {
  tab_list_observation_.Reset();
  if (web_contents_) {
    if (BrowserWindowInterface* browser =
            webui::GetBrowserWindowInterface(web_contents_)) {
      if (TabListInterface* tab_list = TabListInterface::From(browser)) {
        tab_list_observation_.Observe(tab_list);
      }
    }
  }
  MaybeNotifySelectedTaskChanged();
}

std::optional<actor::ActorTaskUiModel::TaskUiId>
ActorTaskSidePanelTaskSelector::ComputeSelectedTaskId() {
  if (!model_) {
    return std::nullopt;
  }
  const std::vector<actor::ActorTaskUiModel::TaskView> tasks =
      model_->GetTasks();
  if (tasks.empty()) {
    return std::nullopt;
  }

  tabs::TabHandle active_tab_handle = tabs::TabHandle::Null();
  if (tab_list_observation_.IsObserving()) {
    if (tabs::TabInterface* active_tab =
            tab_list_observation_.GetSource()->GetActiveTab()) {
      active_tab_handle = active_tab->GetHandle();
    }
  }

  // Prefer the task acting on this window's active tab (`kNeedsUser` before
  // other non-terminal tasks, before terminal tasks). `tasks` is ordered most
  // recently started first.
  if (active_tab_handle != tabs::TabHandle::Null()) {
    std::optional<actor::ActorTaskUiModel::TaskUiId> active_match;
    std::optional<actor::ActorTaskUiModel::TaskUiId> finished_match;
    for (const auto& task : tasks) {
      if (!task.actor_surface_handle.Get() ||
          task.actor_surface_handle.GetTabHandle() != active_tab_handle) {
        continue;
      }
      if (task.lifecycle == actor::ActorTaskUiModel::Lifecycle::kNeedsUser) {
        return task.id;
      }
      if (!active_match && !IsTerminalLifecycle(task.lifecycle)) {
        active_match = task.id;
      } else if (!finished_match) {
        finished_match = task.id;
      }
    }
    if (active_match) {
      return active_match;
    }
    if (finished_match) {
      return finished_match;
    }
  }

  // Fallback when the active tab has no controlling task: prefer the most
  // recent needs-user task, then the most recent non-terminal task, then the
  // most recent finished task.
  std::optional<actor::ActorTaskUiModel::TaskUiId> active_fallback;
  for (const auto& task : tasks) {
    if (task.lifecycle == actor::ActorTaskUiModel::Lifecycle::kNeedsUser) {
      return task.id;
    }
    if (!active_fallback && !IsTerminalLifecycle(task.lifecycle)) {
      active_fallback = task.id;
    }
  }
  if (active_fallback) {
    return active_fallback;
  }
  return tasks.front().id;
}

void ActorTaskSidePanelTaskSelector::MaybeNotifySelectedTaskChanged() {
  const std::optional<actor::ActorTaskUiModel::TaskUiId> next =
      ComputeSelectedTaskId();
  if (has_sent_selection_ && next == selected_task_id_) {
    return;
  }
  has_sent_selection_ = true;
  selected_task_id_ = next;
  on_selected_task_changed_.Run(selected_task_id_);
}
