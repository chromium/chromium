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
#include "base/containers/fixed_flat_set.h"
#include "base/containers/flat_map.h"
#include "base/containers/map_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/agents/agent.h"
#include "components/tabs/public/tab_interface.h"

namespace agents {

namespace {

// Supported WebDriver BiDi ACL commands and events, grouped by scope and
// required access level. Keep in sync with `SUPPORTED_ACL_COMMAND_RULES` and
// `SUPPORTED_ACL_EVENTS` in
// third_party/chromium-bidi/src/bidiMapper/modules/session/AclManager.ts.
constexpr auto kAlwaysAllowedDefaultCommands =
    base::MakeFixedFlatSet<std::string_view>({
        "browsingContext.getTree",
    });

constexpr auto kTaskDefaultCommands = base::MakeFixedFlatSet<std::string_view>({
    "browsingContext.create",
});

constexpr auto kReadCommands = base::MakeFixedFlatSet<std::string_view>({
    "browsingContext.captureScreenshot",
    "browsingContext.locateNodes",
    "goog:browsingContext.getAccessibilityTree",
});

constexpr auto kWriteCommands = base::MakeFixedFlatSet<std::string_view>({
    "browsingContext.close",
    "browsingContext.handleUserPrompt",
    "browsingContext.navigate",
    "browsingContext.reload",
    "browsingContext.traverseHistory",
    "input.performActions",
    "input.releaseActions",
    "script.callFunction",
    "script.evaluate",
});

constexpr auto kReadEvents = base::MakeFixedFlatSet<std::string_view>({
    "browsingContext.contextCreated",
    "browsingContext.contextDestroyed",
    "browsingContext.fragmentNavigated",
    "browsingContext.historyUpdated",
    "browsingContext.navigationCommitted",
    "browsingContext.userPromptClosed",
    "browsingContext.userPromptOpened",
    "log.entryAdded",
});

enum class TabAccessLevel {
  kRead,
  kWrite,
};

AclEntry FilterDefaultEntry(const AclEntry& requested, bool has_task) {
  AclEntry granted;
  for (const std::string& command : requested.commands) {
    if (kAlwaysAllowedDefaultCommands.contains(command) ||
        (has_task && kTaskDefaultCommands.contains(command))) {
      granted.commands.push_back(command);
    }
  }
  return granted;
}

AclEntry FilterNavigableEntry(const AclEntry& requested,
                              TabAccessLevel access_level) {
  AclEntry granted;
  for (const std::string& command : requested.commands) {
    if (kReadCommands.contains(command) ||
        (access_level == TabAccessLevel::kWrite &&
         kWriteCommands.contains(command))) {
      granted.commands.push_back(command);
    }
  }
  for (const std::string& event : requested.events) {
    if (kReadEvents.contains(event)) {
      granted.events.push_back(event);
    }
  }
  return granted;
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

// Heap-allocated so each session's address stays stable for `weak_factory` when
// `sessions_` reallocates.
struct AgentPermissionsManager::SessionState {
  explicit SessionState(NavigableResolver navigable_resolver)
      : navigable_resolver(std::move(navigable_resolver)) {}
  SessionState(const SessionState&) = delete;
  SessionState& operator=(const SessionState&) = delete;
  ~SessionState() = default;

  void DeliverAclResult(RequestAclCallback callback) const {
    std::move(callback).Run(granted_acl);
  }

  NavigableResolver navigable_resolver;
  Acl granted_acl;
  std::optional<std::string> conversation_id;
  base::WeakPtrFactory<SessionState> weak_factory{this};
};

AgentPermissionsManager::AgentPermissionsManager(
    ConversationLookup conversation_lookup)
    : conversation_lookup_(std::move(conversation_lookup)) {
  CHECK(conversation_lookup_);
}

AgentPermissionsManager::~AgentPermissionsManager() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

bool AgentPermissionsManager::RegisterSession(
    std::string_view session_id,
    NavigableResolver navigable_resolver) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (session_id.empty() || sessions_.contains(session_id)) {
    return false;
  }
  sessions_.emplace(
      std::string(session_id),
      std::make_unique<SessionState>(std::move(navigable_resolver)));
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
                                         const Acl& requested_acl,
                                         std::optional<std::string> reason,
                                         RequestAclCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(callback);

  SessionState* session = base::FindPtrOrNull(sessions_, session_id);
  CHECK(session);

  // `reason` is untrusted agent-supplied text and is unused.
  session->granted_acl = EvaluateAcl(*session, requested_acl);

  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&SessionState::DeliverAclResult,
                     session->weak_factory.GetWeakPtr(), std::move(callback)));
}

const Agent::Conversation::Task* AgentPermissionsManager::GetActiveTask(
    std::string_view conversation_id) const {
  const Agent::Conversation* conversation =
      conversation_lookup_.Run(conversation_id);
  if (!conversation || !conversation->active_task) {
    return nullptr;
  }
  return &*conversation->active_task;
}

Acl AgentPermissionsManager::EvaluateAcl(const SessionState& session,
                                         const Acl& requested_acl) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const Agent::Conversation::Task* task =
      session.conversation_id ? GetActiveTask(*session.conversation_id)
                              : nullptr;

  Acl granted;
  granted.default_entry =
      FilterDefaultEntry(requested_acl.default_entry, task != nullptr);
  if (!task || !session.navigable_resolver) {
    return granted;
  }

  for (const auto& [navigable_id, requested_entry] :
       requested_acl.per_navigable) {
    AclEntry granted_entry =
        EvaluateNavigableEntry(session, *task, navigable_id, requested_entry);
    if (!granted_entry.IsEmpty()) {
      granted.per_navigable.emplace(navigable_id, std::move(granted_entry));
    }
  }
  return granted;
}

AclEntry AgentPermissionsManager::EvaluateNavigableEntry(
    const SessionState& session,
    const Agent::Conversation::Task& task,
    std::string_view navigable_id,
    const AclEntry& requested_entry) const {
  if (requested_entry.IsEmpty()) {
    return {};
  }

  std::optional<NavigableInfo> navigable =
      session.navigable_resolver.Run(navigable_id);
  if (!navigable || navigable->tab == tabs::TabHandle::Null()) {
    return {};
  }

  TabAccessLevel access_level;
  if (task.permissions.allowed_write_tabs.contains(navigable->tab)) {
    access_level = TabAccessLevel::kWrite;
  } else if (task.permissions.allowed_read_tabs.contains(navigable->tab)) {
    access_level = TabAccessLevel::kRead;
  } else {
    return {};
  }

  return FilterNavigableEntry(requested_entry, access_level);
}

}  // namespace agents
