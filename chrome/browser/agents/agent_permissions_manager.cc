// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_permissions_manager.h"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/containers/flat_map.h"
#include "base/containers/map_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
#include "base/types/optional_util.h"

namespace agents {

namespace {

// Builds the `DeniedAcl` for a deny-all response. Prunes empty `per_navigable`
// entries and returns `std::nullopt` when nothing was requested; otherwise
// returns the remaining entries with `kAccessDeniedReason`.
std::optional<DeniedAcl> BuildDeniedAcl(Acl requested_acl) {
  base::EraseIf(requested_acl.per_navigable,
                [](const auto& entry) { return entry.second.IsEmpty(); });
  if (requested_acl.IsEmpty()) {
    return std::nullopt;
  }
  return DeniedAcl{.acl = std::move(requested_acl),
                   .reason = std::string(kAccessDeniedReason)};
}

}  // namespace

bool AclEntry::IsEmpty() const {
  return commands.empty() && events.empty();
}

bool Acl::IsEmpty() const {
  if (!default_entry.IsEmpty()) {
    return false;
  }
  return std::ranges::all_of(
      per_navigable, [](const auto& entry) { return entry.second.IsEmpty(); });
}

AgentPermissionsManager::AgentPermissionsManager() = default;

AgentPermissionsManager::~AgentPermissionsManager() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

AgentPermissionsManager::SessionId AgentPermissionsManager::RegisterSession() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  SessionId session_id = session_id_generator_.GenerateNextId();
  auto [it, inserted] = granted_acls_.emplace(session_id, Acl{});
  CHECK(inserted);
  return session_id;
}

void AgentPermissionsManager::UnregisterSession(SessionId session_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  granted_acls_.erase(session_id);
}

std::optional<Acl> AgentPermissionsManager::GetGrantedAclForTesting(
    SessionId session_id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return base::OptionalFromPtr(base::FindOrNull(granted_acls_, session_id));
}

void AgentPermissionsManager::RequestAcl(SessionId session_id,
                                         Acl requested_acl,
                                         std::optional<std::string> reason,
                                         RequestAclCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(callback);

  Acl* granted_acl = base::FindOrNull(granted_acls_, session_id);
  CHECK(granted_acl);

  // `reason` is untrusted agent-supplied text. It is unused, and must never be
  // echoed back in `denied->reason`.
  //
  // TODO(b/592594343): Evaluate `requested_acl` against the host permissions of
  // the agent's extension instead of denying everything.
  *granted_acl = Acl{};
  std::optional<DeniedAcl> denied = BuildDeniedAcl(std::move(requested_acl));

  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&AgentPermissionsManager::DeliverAclResult,
                                weak_factory_.GetWeakPtr(), session_id,
                                std::move(callback), std::move(denied)));
}

void AgentPermissionsManager::DeliverAclResult(
    SessionId session_id,
    RequestAclCallback callback,
    std::optional<DeniedAcl> denied) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const Acl* granted_acl = base::FindOrNull(granted_acls_, session_id);
  if (!granted_acl) {
    return;
  }
  std::move(callback).Run(
      RequestAclResult{.acl = *granted_acl, .denied = std::move(denied)});
}

}  // namespace agents
