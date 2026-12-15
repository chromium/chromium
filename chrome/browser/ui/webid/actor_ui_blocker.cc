// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webid/actor_ui_blocker.h"

#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/profiles/profile.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"

namespace webid {

ActorUiBlocker::ActorUiBlocker(content::WebContents* rp_web_contents,
                               CanShowUiChangedCallback on_can_show_ui_changed)
    : rp_web_contents_(rp_web_contents),
      on_can_show_ui_changed_(std::move(on_can_show_ui_changed)) {
  CHECK(rp_web_contents_);
  CHECK(on_can_show_ui_changed_);
  Profile* profile = Profile::FromBrowserContext(
      rp_web_contents_->GetPrimaryMainFrame()->GetBrowserContext());
  actor::ActorKeyedService* actor_service =
      actor::ActorKeyedService::Get(profile);
  if (!actor_service) {
    return;
  }
  actor_task_state_subscription_ =
      actor_service->AddTaskStateChangedCallback(base::BindRepeating(
          &ActorUiBlocker::OnActorTaskStateChanged, base::Unretained(this)));
  if (const actor::ActorTask* acting_task =
          actor_service->GetActingActorTaskForWebContents(rp_web_contents_)) {
    acting_task_id_ = acting_task->id();
  }
}

ActorUiBlocker::~ActorUiBlocker() = default;

void ActorUiBlocker::SetActingTaskIdForTesting(actor::TaskId task_id) {
  UpdateTaskId(task_id);
}

void ActorUiBlocker::OnActorTaskStateChanged(actor::ActorTask& task) {
  const actor::TaskId task_id = task.id();
  const actor::ActorTask::State state = task.GetState();

  actor::ActorKeyedService* actor_service =
      actor::ActorKeyedService::Get(rp_web_contents_->GetBrowserContext());
  CHECK(actor_service);
  // TODO(b:472336281): this can be simplified once the bug is fixed, but for
  // now a completed task does not know which tabs it was acting on.
  if (acting_task_id_ == task_id && actor::ActorTask::IsCompletedState(state)) {
    UpdateTaskId(actor::TaskId());
    return;
  }

  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(rp_web_contents_);
  if (!tab || !task.IsActingOnActorSurface(
                  actor::ActorSurfaceHandle::From(tab->GetHandle()))) {
    if (acting_task_id_ == task_id) {
      // The task we thought was acting on this tab is no longer active, so we
      // clear the task ID.
      UpdateTaskId(actor::TaskId());
    }
    return;
  }
  UpdateTaskId(task.IsUnderActorControl() ? task_id : actor::TaskId());
}

void ActorUiBlocker::UpdateTaskId(actor::TaskId task_id) {
  acting_task_id_ = task_id;
  on_can_show_ui_changed_.Run(ShouldShowUi());
  // Do not access member variables from this point onwards because
  // `on_can_show_ui_changed_` may have destroyed this object.
}

}  // namespace webid
