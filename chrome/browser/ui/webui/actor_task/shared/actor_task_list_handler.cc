// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/actor_task/shared/actor_task_list_handler.h"

#include <cstdint>
#include <optional>
#include <utility>

#include "base/check.h"
#include "base/containers/to_vector.h"
#include "base/logging.h"
#include "chrome/browser/actor/actor_user_request.h"
#include "chrome/browser/actor/task_ui/actor_task_ui_model.h"
#include "chrome/browser/ui/webui/actor_task/shared/actor_task.mojom.h"
#include "chrome/browser/ui/webui/actor_task/shared/task_mojom_conversion.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"

namespace actor_task {

namespace {

using TaskUiId = actor::ActorTaskUiModel::TaskUiId;

}  // namespace

ActorTaskListHandler::ActorTaskListHandler(
    actor::ActorTaskUiModel& model,
    mojo::PendingRemote<mojom::TaskListClient> client,
    mojo::PendingReceiver<mojom::TaskListHandler> receiver)
    : model_(model),
      client_(std::move(client)),
      receiver_(this, std::move(receiver)) {
  // Push the initial snapshot before observing so `OnTasksSnapshot()` is
  // guaranteed to precede any incremental `OnTaskUpdated()` / `OnTaskRemoved()`
  // calls on the same `client_` pipe.
  client_->OnTasksSnapshot(base::ToVector(model_->GetTasks(), &ToMojom));
  model_observation_.Observe(&*model_);
}

ActorTaskListHandler::~ActorTaskListHandler() = default;

// Each method passes the page's ID through as is. The model ignores IDs it
// doesn't list and controls the task doesn't allow, so the page can't act on a
// task it shouldn't.
void ActorTaskListHandler::Stop(int32_t id) {
  model_->Stop(TaskUiId::FromUnsafeValue(id));
}

void ActorTaskListHandler::Pause(int32_t id) {
  model_->Pause(TaskUiId::FromUnsafeValue(id));
}

void ActorTaskListHandler::TakeOver(int32_t id) {
  model_->TakeOver(TaskUiId::FromUnsafeValue(id));
}

void ActorTaskListHandler::Resume(int32_t id) {
  model_->Resume(TaskUiId::FromUnsafeValue(id));
}

void ActorTaskListHandler::FocusTab(int32_t id) {
  model_->FocusTab(TaskUiId::FromUnsafeValue(id));
}

void ActorTaskListHandler::AnswerUserRequest(int32_t id,
                                             mojom::UserResponsePtr response) {
  CHECK(response);
  CHECK(response->data);
  if (response->data->is_reply()) {
    const mojom::ReplyResponsePtr& reply = response->data->get_reply();
    CHECK(reply);
    if (reply->payload && reply->payload->is_reply_text() &&
        reply->payload->get_reply_text().size() >
            actor::kMaxUserReplyTextBytes) {
      receiver_.ReportBadMessage("ReplyPayload.reply_text exceeds byte limit");
      return;
    }
  }
  const TaskUiId task_ui_id = TaskUiId::FromUnsafeValue(id);
  const std::optional<actor::ActorTaskUiModel::TaskView> task =
      model_->GetTask(task_ui_id);
  if (!task || !task->user_request || task->user_request->id.is_null() ||
      task->user_request->id.value() != response->request_id) {
    DVLOG(1) << "Dropping AnswerUserRequest for task " << id
             << " (request_id=" << response->request_id
             << "): no matching active request";
    return;
  }
  using Kind = actor::UserRequest::Kind;
  const bool kind_matches =
      (task->user_request->kind == Kind::kConfirmation &&
       response->data->is_confirmation()) ||
      (task->user_request->kind == Kind::kSignIn &&
       response->data->is_sign_in()) ||
      (task->user_request->kind == Kind::kReply && response->data->is_reply());
  if (!kind_matches) {
    DLOG(ERROR) << "Dropping AnswerUserRequest for task " << id
                << " (request_id=" << response->request_id
                << "): response variant does not match active UserRequest kind";
    return;
  }
  model_->AnswerUserRequest(task_ui_id, FromMojom(*response));
}

void ActorTaskListHandler::OnTaskUpdated(
    const actor::ActorTaskUiModel::TaskView& task) {
  client_->OnTaskUpdated(ToMojom(task));
}

void ActorTaskListHandler::OnTaskRemoved(TaskUiId id) {
  client_->OnTaskRemoved(id.value());
}

}  // namespace actor_task
