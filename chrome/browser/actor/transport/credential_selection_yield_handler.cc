// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/transport/credential_selection_yield_handler.h"

#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "chrome/common/actor_webui.mojom.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"

namespace actor {

// static
webui::mojom::SelectCredentialDialogResponsePtr
CredentialSelectionYieldHandler::MakeDeclineResponse(TaskId task_id) {
  auto response = webui::mojom::SelectCredentialDialogResponse::New();
  response->task_id = task_id.value();
  return response;
}

CredentialSelectionYieldHandler::CredentialSelectionYieldHandler(
    TaskId task_id,
    base::flat_map<std::string, CredentialSelectionChoice> choice_map,
    ActorTaskDelegate::CredentialSelectedCallback callback)
    : task_id_(task_id),
      choice_map_(std::move(choice_map)),
      callback_(std::move(callback)) {
  CHECK(callback_);
}

CredentialSelectionYieldHandler::~CredentialSelectionYieldHandler() = default;

base::OnceClosure CredentialSelectionYieldHandler::Resolve(
    const proto::ResolveYieldRequest& request) {
  if (!callback_ || !request.has_credential_selection()) {
    return base::OnceClosure();
  }

  const proto::CredentialSelectionResolution& resolution =
      request.credential_selection();
  webui::mojom::SelectCredentialDialogResponsePtr response =
      MakeDeclineResponse(task_id_);

  if (!resolution.denied()) {
    if (resolution.opaque_choice_id().empty()) {
      return base::OnceClosure();
    }
    auto it = choice_map_.find(resolution.opaque_choice_id());
    if (it == choice_map_.end()) {
      return base::OnceClosure();
    }
    response->selected_credential_id = it->second.credential_id.value();
    response->permission_duration = it->second.permission_duration;
  }

  choice_map_.clear();
  return base::BindOnce(std::move(callback_), std::move(response));
}

void CredentialSelectionYieldHandler::Cancel() {
  if (!callback_) {
    return;
  }
  choice_map_.clear();
  ActorTaskDelegate::CredentialSelectedCallback callback = std::move(callback_);
  std::move(callback).Run(MakeDeclineResponse(task_id_));
}

}  // namespace actor
