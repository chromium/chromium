// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_UI_EVENT_DISPATCHER_H_
#define CHROME_BROWSER_ACTOR_UI_EVENT_DISPATCHER_H_

#include <optional>
#include <string>

#include "base/functional/callback.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/common/actor.mojom-forward.h"
#include "components/actor/core/task_id.h"
#include "components/actor/core/task_source_info.h"
#include "components/tabs/public/tab_interface.h"

namespace actor {

class ToolRequest;

namespace ui {

class ActorUiStateManagerInterface;

// This object is not thread safe; it expects to be called from a single
// sequence.
class UiEventDispatcher {
 public:
  using UiCompleteCallback =
      base::OnceCallback<void(::actor::mojom::ActionResultPtr)>;
  struct AddTab {
    TaskId task_id;
    tabs::TabInterface::Handle handle;
  };
  using ActorTaskAsyncChange = std::variant<AddTab>;

  struct ChangeTaskState {
    TaskId task_id;
    ActorTask::State old_state;
    ActorTask::State new_state;
  };

  /* The only valid values for final_state are terminal states
   * that include: {kFinished, kFailed, kCancelled}
   */
  struct StopTask {
    TaskId task_id;
    ActorTask::State final_state;
    std::string title;
    tabs::TabInterface::Handle last_acted_on_tab_handle;
    ActorTask::TaskDuration duration;
    glic::mojom::FeatureMode feature_mode;
    std::optional<TaskSourceInfo> source_info;
  };

  struct RemoveTab {
    TaskId task_id;
    tabs::TabInterface::Handle handle;
  };

  // Sent on every step progress update, including a repeated one.
  struct UpdateTaskStepProgress {
    TaskId task_id;
    std::string step_progress;
  };

  // ActorTask::OnActRequested() sends ActRequested when a client requests an
  // act, before the request is validated. The request can still fail before
  // the task reaches kActing.
  struct ActRequested {
    TaskId task_id;
  };
  // TODO(crbug.com/425784083): Add tab changes from ActorTask.
  using ActorTaskSyncChange = std::variant<ChangeTaskState,
                                           StopTask,
                                           RemoveTab,
                                           UpdateTaskStepProgress,
                                           ActRequested>;

  virtual ~UiEventDispatcher() = default;

  // Should be called before the ToolRequest is actuated.  Callback will be made
  // once the UI has completed its pre-tool.
  virtual void OnPreTool(const ToolRequest& tool_request,
                         UiCompleteCallback callback) = 0;

  // Should be called after the ToolRequest is actuated.  Callback will be made
  // once the UI has completed its post-tool.
  virtual void OnPostTool(const ToolRequest& tool_request,
                          UiCompleteCallback callback) = 0;

  // Should be called when a Tool changes the ActorTask.
  virtual void OnActorTaskAsyncChange(const ActorTaskAsyncChange& change,
                                      UiCompleteCallback callback) = 0;

  // Should be called when properties of an ActorTask change.
  virtual void OnActorTaskSyncChange(const ActorTaskSyncChange& change) = 0;
};

std::unique_ptr<UiEventDispatcher> NewUiEventDispatcher(
    ActorUiStateManagerInterface* ui_state_manager);

}  // namespace ui

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_UI_EVENT_DISPATCHER_H_
