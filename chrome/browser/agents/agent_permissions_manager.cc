// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_permissions_manager.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/containers/flat_map.h"
#include "base/containers/map_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"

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

AgentPermissionsManager::SessionState::SessionState() = default;

AgentPermissionsManager::SessionState::~SessionState() = default;

void AgentPermissionsManager::SessionState::DeliverAclResult(
    RequestAclCallback callback,
    std::optional<DeniedAcl> denied) const {
  std::move(callback).Run(
      RequestAclResult{.acl = granted_acl, .denied = std::move(denied)});
}

AgentPermissionsManager::AgentPermissionsManager(
    ConversationLookup conversation_lookup)
    : conversation_lookup_(std::move(conversation_lookup)) {
  CHECK(conversation_lookup_);
}

AgentPermissionsManager::~AgentPermissionsManager() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

bool AgentPermissionsManager::RegisterSession(std::string_view session_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (session_id.empty() || sessions_.contains(session_id)) {
    return false;
  }
  sessions_.emplace(std::string(session_id), std::make_unique<SessionState>());
  return true;
}

void AgentPermissionsManager::UnregisterSession(std::string_view session_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  sessions_.erase(session_id);
}

bool AgentPermissionsManager::AttachSession(std::string_view session_id,
                                            std::string_view conversation_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  SessionState* session = base::FindPtrOrNull(sessions_, session_id);
  if (!session || session->conversation_id.has_value()) {
    return false;
  }
  if (!conversation_lookup_.Run(conversation_id)) {
    return false;
  }
  session->conversation_id.emplace(conversation_id);
  return true;
}

std::optional<Acl> AgentPermissionsManager::GetGrantedAclForTesting(
    std::string_view session_id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const SessionState* session = base::FindPtrOrNull(sessions_, session_id);
  return session ? std::optional<Acl>(session->granted_acl) : std::nullopt;
}

void AgentPermissionsManager::RequestAcl(std::string_view session_id,
                                         Acl requested_acl,
                                         std::optional<std::string> reason,
                                         RequestAclCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(callback);

  SessionState* session = base::FindPtrOrNull(sessions_, session_id);
  CHECK(session);

  // `reason` is untrusted agent-supplied text. It is unused, and must never be
  // echoed back in `denied->reason`.
  //
  // TODO(b/592594343): Evaluate `requested_acl` against the permissions of the
  // active task in the conversation the session is attached to instead of
  // denying everything.
  session->granted_acl = Acl{};
  std::optional<DeniedAcl> denied = BuildDeniedAcl(std::move(requested_acl));

  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&SessionState::DeliverAclResult,
                                session->weak_factory.GetWeakPtr(),
                                std::move(callback), std::move(denied)));
}

}  // namespace agents
