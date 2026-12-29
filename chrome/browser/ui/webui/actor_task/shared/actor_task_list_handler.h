// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_ACTOR_TASK_SHARED_ACTOR_TASK_LIST_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_ACTOR_TASK_SHARED_ACTOR_TASK_LIST_HANDLER_H_

#include <cstdint>

#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "chrome/browser/actor/task_ui/actor_task_ui_model.h"
#include "chrome/browser/ui/webui/actor_task/shared/actor_task.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"

namespace actor_task {

// Serves the actor task list to one WebUI page. Pushes an initial snapshot on
// bind, forwards every subsequent model change to the page's client on the
// same pipe, and passes user actions to the model.
class ActorTaskListHandler : public mojom::TaskListHandler,
                             public actor::ActorTaskUiModel::Observer {
 public:
  // `model` must outlive this handler.
  ActorTaskListHandler(actor::ActorTaskUiModel& model,
                       mojo::PendingRemote<mojom::TaskListClient> client,
                       mojo::PendingReceiver<mojom::TaskListHandler> receiver);
  ActorTaskListHandler(const ActorTaskListHandler&) = delete;
  ActorTaskListHandler& operator=(const ActorTaskListHandler&) = delete;
  ~ActorTaskListHandler() override;

  // mojom::TaskListHandler:
  void Stop(int32_t id) override;
  void Pause(int32_t id) override;
  void TakeOver(int32_t id) override;
  void Resume(int32_t id) override;
  void FocusTab(int32_t id) override;
  void AnswerUserRequest(int32_t id, mojom::UserResponsePtr response) override;

  // actor::ActorTaskUiModel::Observer:
  void OnTaskUpdated(const actor::ActorTaskUiModel::TaskView& task) override;
  void OnTaskRemoved(actor::ActorTaskUiModel::TaskUiId id) override;

 private:
  const raw_ref<actor::ActorTaskUiModel> model_;
  mojo::Remote<mojom::TaskListClient> client_;
  mojo::Receiver<mojom::TaskListHandler> receiver_;
  base::ScopedObservation<actor::ActorTaskUiModel,
                          actor::ActorTaskUiModel::Observer>
      model_observation_{this};
};

}  // namespace actor_task

#endif  // CHROME_BROWSER_UI_WEBUI_ACTOR_TASK_SHARED_ACTOR_TASK_LIST_HANDLER_H_
