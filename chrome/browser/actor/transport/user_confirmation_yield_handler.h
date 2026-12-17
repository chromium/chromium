// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TRANSPORT_USER_CONFIRMATION_YIELD_HANDLER_H_
#define CHROME_BROWSER_ACTOR_TRANSPORT_USER_CONFIRMATION_YIELD_HANDLER_H_

#include "base/functional/callback_forward.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/actor/actor_task_delegate.h"
#include "chrome/browser/actor/transport/actuation_yield_coordinator.h"
#include "chrome/common/actor_webui.mojom-forward.h"

namespace actor {

class ActorTask;

// Pending yield handler that translates a `UserConfirmationResolution`
// transport response (or yield expiration cancellation) into a
// `UserConfirmationDialogResponse` for sensitive-site navigation confirmation.
//
// Owns the navigation confirmation callback, holds a
// `base::WeakPtr<ActorTask>`, invokes or drops the callback before
// uninterrupting `kWaitingUserNavigationConfirmation`, and cancels any deferred
// navigation before releasing the interruption on teardown.
class UserConfirmationYieldHandler final
    : public ActuationYieldCoordinator::PendingYieldHandler {
 public:
  UserConfirmationYieldHandler(
      base::WeakPtr<ActorTask> task,
      ActorTaskDelegate::UserConfirmationDialogCallback callback);
  UserConfirmationYieldHandler(const UserConfirmationYieldHandler&) = delete;
  UserConfirmationYieldHandler& operator=(const UserConfirmationYieldHandler&) =
      delete;
  ~UserConfirmationYieldHandler() override;

  // Builds a `UserConfirmationDialogResponse` declining confirmation.
  static webui::mojom::UserConfirmationDialogResponsePtr MakeDeclineResponse();

  // ActuationYieldCoordinator::PendingYieldHandler:
  base::OnceClosure Resolve(const proto::ResolveYieldRequest& request) override;
  void Cancel() override;

 private:
  base::WeakPtr<ActorTask> task_;
  ActorTaskDelegate::UserConfirmationDialogCallback callback_;
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TRANSPORT_USER_CONFIRMATION_YIELD_HANDLER_H_
