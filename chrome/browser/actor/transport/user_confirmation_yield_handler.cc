// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/transport/user_confirmation_yield_handler.h"

#include <optional>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_task_delegate.h"
#include "chrome/common/actor_webui.mojom.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"

namespace actor {

namespace {

webui::mojom::UserConfirmationDialogResponsePtr MakeResponse(
    bool permission_granted) {
  return webui::mojom::UserConfirmationDialogResponse::New(
      webui::mojom::ConfirmationRequestResult::NewPermissionGranted(
          permission_granted));
}

void UninterruptTaskIfWaitingForUserConfirmationYield(
    base::WeakPtr<ActorTask> task) {
  if (task && task->GetState() == ActorTask::State::kWaitingOnUser &&
      task->GetInterruptReason() ==
          ActorTask::InterruptReason::kWaitingUserNavigationConfirmation) {
    task->Uninterrupt(std::nullopt);
  }
}

}  // namespace

// static
webui::mojom::UserConfirmationDialogResponsePtr
UserConfirmationYieldHandler::MakeDeclineResponse() {
  return MakeResponse(/*permission_granted=*/false);
}

UserConfirmationYieldHandler::UserConfirmationYieldHandler(
    base::WeakPtr<ActorTask> task,
    ActorTaskDelegate::UserConfirmationDialogCallback callback)
    : task_(std::move(task)), callback_(std::move(callback)) {
  CHECK(callback_);
}

UserConfirmationYieldHandler::~UserConfirmationYieldHandler() {
  if (!callback_) {
    return;
  }
  // Drop the callback first so `TrackPendingNavigation`'s drop guard cancels
  // the deferred navigation before uninterrupting the task.
  callback_.Reset();
  UninterruptTaskIfWaitingForUserConfirmationYield(std::move(task_));
}

base::OnceClosure UserConfirmationYieldHandler::Resolve(
    const proto::ResolveYieldRequest& request) {
  if (!callback_ || !request.has_user_confirmation()) {
    return base::OnceClosure();
  }

  const bool permission_granted =
      request.user_confirmation().permission_granted();
  return base::BindOnce(
      [](base::WeakPtr<ActorTask> task,
         ActorTaskDelegate::UserConfirmationDialogCallback callback,
         bool granted) {
        std::move(callback).Run(MakeResponse(granted));
        UninterruptTaskIfWaitingForUserConfirmationYield(std::move(task));
      },
      std::move(task_), std::move(callback_), permission_granted);
}

void UserConfirmationYieldHandler::Cancel() {
  if (!callback_) {
    return;
  }
  base::WeakPtr<ActorTask> task = std::move(task_);
  ActorTaskDelegate::UserConfirmationDialogCallback callback =
      std::move(callback_);
  std::move(callback).Run(MakeDeclineResponse());
  UninterruptTaskIfWaitingForUserConfirmationYield(std::move(task));
}

}  // namespace actor
