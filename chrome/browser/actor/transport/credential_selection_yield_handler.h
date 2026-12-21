// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TRANSPORT_CREDENTIAL_SELECTION_YIELD_HANDLER_H_
#define CHROME_BROWSER_ACTOR_TRANSPORT_CREDENTIAL_SELECTION_YIELD_HANDLER_H_

#include <string>

#include "base/containers/flat_map.h"
#include "base/functional/callback_forward.h"
#include "chrome/browser/actor/actor_task_delegate.h"
#include "chrome/browser/actor/transport/actuation_yield_coordinator.h"
#include "chrome/browser/actor/transport/credential_selection_payload.h"
#include "chrome/common/actor_webui.mojom-forward.h"
#include "components/actor/core/task_id.h"

namespace actor {

// Pending yield handler that translates a `CredentialSelectionResolution`
// transport response (or yield expiration cancellation) into a
// `SelectCredentialDialogResponse` for `AttemptLoginTool`.
//
// Owns the RAM-only mapping from opaque choice IDs to local credential IDs and
// permission durations. Destroying the handler without resolving or cancelling
// drops the callback without invoking it.
class CredentialSelectionYieldHandler final
    : public ActuationYieldCoordinator::PendingYieldHandler {
 public:
  CredentialSelectionYieldHandler(
      TaskId task_id,
      base::flat_map<std::string, CredentialSelectionChoice> choice_map,
      ActorTaskDelegate::CredentialSelectedCallback callback);
  CredentialSelectionYieldHandler(const CredentialSelectionYieldHandler&) =
      delete;
  CredentialSelectionYieldHandler& operator=(
      const CredentialSelectionYieldHandler&) = delete;
  ~CredentialSelectionYieldHandler() override;

  // Builds a `SelectCredentialDialogResponse` declining credential selection
  // for `task_id` (no credential selected, no error reason).
  static webui::mojom::SelectCredentialDialogResponsePtr MakeDeclineResponse(
      TaskId task_id);

  // ActuationYieldCoordinator::PendingYieldHandler:
  base::OnceClosure Resolve(const proto::ResolveYieldRequest& request) override;
  void Cancel() override;

 private:
  const TaskId task_id_;
  base::flat_map<std::string, CredentialSelectionChoice> choice_map_;
  ActorTaskDelegate::CredentialSelectedCallback callback_;
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TRANSPORT_CREDENTIAL_SELECTION_YIELD_HANDLER_H_
