// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_ACTOR_FLOW_DELEGATE_H_
#define CHROME_BROWSER_ACTOR_ACTOR_FLOW_DELEGATE_H_

#include "base/memory/weak_ptr.h"
#include "components/actor/core/task_id.h"
#include "components/tabs/public/tab_interface.h"

namespace actor {

// Which browser UI an actor task shows. Shows browser UI by default.
struct ActorTaskUiOptions {
  // Whether browser UI tied to the task is shown.
  bool show_browser_ui = true;

  // Whether the task is listed in profile-wide task activity UI.
  bool show_in_task_activity_ui = false;

  // Whether the task shows UI that keeps it running while Chrome is in the
  // background, such as the Android foreground service with its notification
  // and picture-in-picture. When false, Android does not keep the task alive
  // while Chrome is in the background.
  bool show_background_ui = false;
};

// Handles flow-specific browser UI behavior for a task. Shows browser UI by
// default.
class ActorFlowDelegate {
 public:
  ActorFlowDelegate();
  ActorFlowDelegate(const ActorFlowDelegate&) = delete;
  ActorFlowDelegate& operator=(const ActorFlowDelegate&) = delete;
  virtual ~ActorFlowDelegate();

  // Returns which UI to show for a task. Read once when the task is created.
  virtual ActorTaskUiOptions GetUiOptions() const;

  // Called asynchronously after a tab is added to the task or a headless
  // surface is promoted to a tab.
  virtual void OnTabAddedToTask(TaskId task_id, tabs::TabHandle tab_handle);

  // Called synchronously from `ActorTask::TakeOver()` after state-change
  // observers have run when the user takes over control of `task_id` on
  // `tab_handle` (for example via the in-tab handoff button) so the flow can
  // show its takeover UI. Callers targeting tab-scoped takeover UI should
  // activate `tab_handle` beforehand. Does nothing by default.
  virtual void OnTaskTakenOver(TaskId task_id, tabs::TabHandle tab_handle);

  // Returns a weak pointer to this delegate. Implementations vend it from a
  // WeakPtrFactory declared as their last member.
  virtual base::WeakPtr<ActorFlowDelegate> GetWeakPtr() = 0;
};

// Disables all browser UI for a task.
class DisabledUiActorFlowDelegate final : public ActorFlowDelegate {
 public:
  DisabledUiActorFlowDelegate();
  ~DisabledUiActorFlowDelegate() override;

  // ActorFlowDelegate:
  ActorTaskUiOptions GetUiOptions() const override;
  base::WeakPtr<ActorFlowDelegate> GetWeakPtr() override;

 private:
  base::WeakPtrFactory<DisabledUiActorFlowDelegate> weak_ptr_factory_{this};
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_ACTOR_FLOW_DELEGATE_H_
