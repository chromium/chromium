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

// static
webui::mojom::UserConfirmationDialogResponsePtr
UserConfirmationYieldHandler::MakeNoSubscriberResponse() {
  return webui::mojom::UserConfirmationDialogResponse::New(
      webui::mojom::ConfirmationRequestResult::NewErrorReason(
          webui::mojom::ConfirmationRequestErrorReason::
              kRequestPromiseNoSubscriber));
}

UserConfirmationYieldHandler::PendingConfirmation::PendingConfirmation(
    base::WeakPtr<ActorTask> task,
    ActorTaskDelegate::UserConfirmationDialogCallback callback)
    : task_(std::move(task)), callback_(std::move(callback)) {}

UserConfirmationYieldHandler::PendingConfirmation::PendingConfirmation(
    PendingConfirmation&& other) noexcept
    : task_(std::exchange(other.task_, nullptr)),
      callback_(std::move(other.callback_)) {}

UserConfirmationYieldHandler::PendingConfirmation::~PendingConfirmation() {
  ResetAndUninterrupt();
}

void UserConfirmationYieldHandler::PendingConfirmation::Complete(
    webui::mojom::UserConfirmationDialogResponsePtr response) {
  if (!callback_) {
    return;
  }
  base::WeakPtr<ActorTask> task = std::exchange(task_, nullptr);
  ActorTaskDelegate::UserConfirmationDialogCallback callback =
      std::move(callback_);
  std::move(callback).Run(std::move(response));
  UninterruptTaskIfWaitingForUserConfirmationYield(std::move(task));
}

void UserConfirmationYieldHandler::PendingConfirmation::ResetAndUninterrupt() {
  if (!callback_) {
    return;
  }
  base::WeakPtr<ActorTask> task = std::exchange(task_, nullptr);
  ActorTaskDelegate::UserConfirmationDialogCallback callback =
      std::move(callback_);
  // Drop the callback first so `TrackPendingNavigation`'s drop guard cancels
  // the deferred navigation before uninterrupting the task.
  callback.Reset();
  UninterruptTaskIfWaitingForUserConfirmationYield(std::move(task));
}

UserConfirmationYieldHandler::UserConfirmationYieldHandler(
    base::WeakPtr<ActorTask> task,
    ActorTaskDelegate::UserConfirmationDialogCallback callback)
    : pending_(std::move(task), std::move(callback)) {
  CHECK(pending_);
}

UserConfirmationYieldHandler::~UserConfirmationYieldHandler() = default;

base::OnceClosure UserConfirmationYieldHandler::Resolve(
    const proto::ResolveYieldRequest& request) {
  if (!pending_ || !request.has_user_confirmation()) {
    return base::OnceClosure();
  }

  const bool permission_granted =
      request.user_confirmation().permission_granted();
  return base::BindOnce(
      [](PendingConfirmation pending, bool granted) {
        pending.Complete(MakeResponse(granted));
      },
      std::move(pending_), permission_granted);
}

void UserConfirmationYieldHandler::Cancel() {
  pending_.Complete(MakeDeclineResponse());
}

void UserConfirmationYieldHandler::FailWithNoSubscriber() {
  pending_.Complete(MakeNoSubscriberResponse());
}

}  // namespace actor
