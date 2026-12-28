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
#include <vector>

#include "base/check.h"
#include "base/containers/flat_map.h"
#include "base/containers/map_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/agents/agent.h"
#include "components/tabs/public/tab_interface.h"

namespace agents {

namespace {

constexpr char kNoActiveTaskReason[] = "The session has no active task.";
constexpr char kNotAllowedReason[] =
    "The active task does not allow the requested access.";
constexpr char kActuationPausedReason[] =
    "Tab actuation is paused by the user.";

// A single entry of a `RequestAccess()` call after resolving its navigable ID
// synchronously via `NavigableResolver`.
struct ResolvedNavigableRequest {
  std::string navigable_id;
  tabs::TabHandle tab;
  TabAccessLevel level = TabAccessLevel::kNone;
};

TabAccessLevel GetAllowedAccessLevel(const Agent::Conversation::Task& task,
                                     tabs::TabHandle tab,
                                     bool is_actuation_paused) {
  if (tab == tabs::TabHandle::Null()) {
    return TabAccessLevel::kNone;
  }
  TabAccessLevel level = TabAccessLevel::kNone;
  if (task.permissions.allowed_write_tabs.contains(tab)) {
    level = TabAccessLevel::kWrite;
  } else if (task.permissions.allowed_read_tabs.contains(tab)) {
    level = TabAccessLevel::kRead;
  }
  return is_actuation_paused ? std::min(level, TabAccessLevel::kRead) : level;
}

}  // namespace

// Heap-allocated so each session's address stays stable for `weak_factory` when
// `sessions_` reallocates.
struct AgentPermissionsManager::SessionState {
  SessionState(const AgentPermissionsManager& manager,
               NavigableResolver navigable_resolver)
      : manager(manager), navigable_resolver(std::move(navigable_resolver)) {}
  SessionState(const SessionState&) = delete;
  SessionState& operator=(const SessionState&) = delete;
  ~SessionState() = default;

  void DeliverRequestAccessResult(
      std::vector<ResolvedNavigableRequest> requests,
      RequestAccessCallback callback) {
    const Agent::Conversation::Task* task =
        conversation_id ? manager->GetActiveTask(*conversation_id) : nullptr;
    if (!task) {
      std::move(callback).Run(
          {.approved = false, .reason = kNoActiveTaskReason});
      return;
    }
    for (const ResolvedNavigableRequest& request : requests) {
      // A request asks for `kRead` or `kWrite`; `kNone` is malformed.
      if (request.level == TabAccessLevel::kNone) {
        std::move(callback).Run(
            {.approved = false, .reason = kNotAllowedReason});
        return;
      }
      const bool is_paused = manager->IsTabActuationPaused(request.tab);
      if (GetAllowedAccessLevel(*task, request.tab, is_paused) <
          request.level) {
        const bool blocked_by_pause =
            is_paused && GetAllowedAccessLevel(*task, request.tab,
                                               /*is_actuation_paused=*/false) >=
                             request.level;
        std::move(callback).Run({.approved = false,
                                 .reason = blocked_by_pause
                                               ? kActuationPausedReason
                                               : kNotAllowedReason});
        return;
      }
    }
    for (const ResolvedNavigableRequest& request : requests) {
      TabAccessLevel& granted = granted_access[request.navigable_id];
      granted = std::max(granted, request.level);
      granted_tabs[request.navigable_id] = request.tab;
    }
    std::move(callback).Run({.approved = true});
  }

  void DeliverAccessChanged(NavigableAccessLevels lowered,
                            std::optional<std::string> reason) {
    if (access_changed_listener) {
      access_changed_listener.Run(lowered, std::move(reason));
    }
  }

  // Safe because `AgentPermissionsManager` owns `SessionState`.
  const raw_ref<const AgentPermissionsManager> manager;
  NavigableResolver navigable_resolver;
  // The access that approved requests gave to the session. Navigables without
  // access are absent.
  NavigableAccessLevels granted_access;
  // Maps each navigable in `granted_access` to the tab handle it resolved to
  // when access was approved.
  base::flat_map<std::string, tabs::TabHandle> granted_tabs;
  AccessChangedCallback access_changed_listener;
  std::optional<std::string> conversation_id;
  bool detached = false;
  base::WeakPtrFactory<SessionState> weak_factory{this};
};

AgentPermissionsManager::AgentPermissionsManager(
    ConversationLookup conversation_lookup,
    TabPausedLookup tab_paused_lookup)
    : conversation_lookup_(std::move(conversation_lookup)),
      tab_paused_lookup_(std::move(tab_paused_lookup)) {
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
      std::make_unique<SessionState>(*this, std::move(navigable_resolver)));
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
  if (!session || session->conversation_id.has_value() || session->detached) {
    return false;
  }
  if (!conversation_lookup_.Run(conversation_id)) {
    return false;
  }
  session->conversation_id.emplace(conversation_id);
  return true;
}

std::optional<NavigableAccessLevels>
AgentPermissionsManager::GetGrantedAccessForTesting(
    std::string_view session_id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const SessionState* session = base::FindPtrOrNull(sessions_, session_id);
  return session ? std::optional<NavigableAccessLevels>(session->granted_access)
                 : std::nullopt;
}

void AgentPermissionsManager::RequestAccess(
    std::string_view session_id,
    const NavigableAccessLevels& navigables,
    RequestAccessCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(callback);

  SessionState* session = base::FindPtrOrNull(sessions_, session_id);
  CHECK(session);

  // Resolve navigable IDs synchronously per `NavigableResolver`'s contract,
  // and defer the task-permission check and `granted_access` update until the
  // reply runs so `granted_access` stays in sync with delivered approvals.
  std::vector<ResolvedNavigableRequest> resolved;
  resolved.reserve(navigables.size());
  for (const auto& [navigable_id, level] : navigables) {
    tabs::TabHandle tab;
    if (session->navigable_resolver) {
      if (std::optional<NavigableInfo> navigable =
              session->navigable_resolver.Run(navigable_id)) {
        tab = navigable->tab;
      }
    }
    resolved.push_back(
        {.navigable_id = navigable_id, .tab = tab, .level = level});
  }

  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&SessionState::DeliverRequestAccessResult,
                                session->weak_factory.GetWeakPtr(),
                                std::move(resolved), std::move(callback)));
}

void AgentPermissionsManager::SetOnAccessChanged(
    std::string_view session_id,
    AccessChangedCallback listener) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (SessionState* session = base::FindPtrOrNull(sessions_, session_id)) {
    session->access_changed_listener = std::move(listener);
  }
}

void AgentPermissionsManager::ReconcileSessions(
    std::optional<std::string_view> conversation_id,
    std::optional<std::string> reason) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  for (auto& [session_id, session] : sessions_) {
    if (conversation_id.has_value() &&
        session->conversation_id != *conversation_id) {
      continue;
    }
    const Agent::Conversation::Task* task =
        session->conversation_id ? GetActiveTask(*session->conversation_id)
                                 : nullptr;
    NavigableAccessLevels lowered;
    for (auto it = session->granted_access.begin();
         it != session->granted_access.end();) {
      TabAccessLevel allowed = TabAccessLevel::kNone;
      if (task && session->navigable_resolver) {
        if (std::optional<NavigableInfo> navigable =
                session->navigable_resolver.Run(it->first)) {
          allowed = GetAllowedAccessLevel(*task, navigable->tab,
                                          IsTabActuationPaused(navigable->tab));
        }
      }
      if (allowed < it->second) {
        lowered.emplace(it->first, allowed);
        if (allowed == TabAccessLevel::kNone) {
          session->granted_tabs.erase(it->first);
          it = session->granted_access.erase(it);
          continue;
        }
        it->second = allowed;
      }
      ++it;
    }
    if (!lowered.empty() && session->access_changed_listener) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(&SessionState::DeliverAccessChanged,
                                    session->weak_factory.GetWeakPtr(),
                                    std::move(lowered), reason));
    }
  }
}

void AgentPermissionsManager::DetachSessionsForConversation(
    std::string_view conversation_id,
    std::optional<std::string> reason) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  for (auto& [session_id, session] : sessions_) {
    if (session->conversation_id != conversation_id) {
      continue;
    }
    session->conversation_id.reset();
    session->detached = true;
    NavigableAccessLevels lowered;
    for (const auto& [navigable_id, level] : session->granted_access) {
      if (level != TabAccessLevel::kNone) {
        lowered.emplace(navigable_id, TabAccessLevel::kNone);
      }
    }
    session->granted_access.clear();
    session->granted_tabs.clear();
    if (!lowered.empty() && session->access_changed_listener) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(&SessionState::DeliverAccessChanged,
                                    session->weak_factory.GetWeakPtr(),
                                    std::move(lowered), reason));
    }
  }
}

void AgentPermissionsManager::OnTabActuationPaused(tabs::TabHandle tab) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (tab == tabs::TabHandle::Null()) {
    return;
  }

  // Update every session's grants first and collect notifications via WeakPtr
  // so re-entrant listener calls (for example, unregistering a session or
  // clearing a listener) cannot invalidate `sessions_` iteration or invoke a
  // stale listener.
  std::vector<std::pair<base::WeakPtr<SessionState>, NavigableAccessLevels>>
      notifications;
  for (auto& [session_id, session] : sessions_) {
    const Agent::Conversation::Task* task =
        session->conversation_id ? GetActiveTask(*session->conversation_id)
                                 : nullptr;
    const TabAccessLevel max_allowed =
        task ? GetAllowedAccessLevel(*task, tab, /*is_actuation_paused=*/true)
             : TabAccessLevel::kNone;

    NavigableAccessLevels lowered;
    for (auto it = session->granted_access.begin();
         it != session->granted_access.end();) {
      const tabs::TabHandle* granted_tab =
          base::FindOrNull(session->granted_tabs, it->first);
      if (!granted_tab || *granted_tab != tab || it->second <= max_allowed) {
        ++it;
        continue;
      }
      lowered.emplace(it->first, max_allowed);
      if (max_allowed == TabAccessLevel::kNone) {
        session->granted_tabs.erase(it->first);
        it = session->granted_access.erase(it);
      } else {
        it->second = max_allowed;
        ++it;
      }
    }
    if (!lowered.empty() && session->access_changed_listener) {
      notifications.emplace_back(session->weak_factory.GetWeakPtr(),
                                 std::move(lowered));
    }
  }

  for (const auto& [weak_session, lowered] : notifications) {
    if (!weak_session || !weak_session->access_changed_listener) {
      continue;
    }
    AccessChangedCallback listener = weak_session->access_changed_listener;
    listener.Run(lowered, std::string(kActuationPausedReason));
  }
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

bool AgentPermissionsManager::IsTabActuationPaused(tabs::TabHandle tab) const {
  return tab != tabs::TabHandle::Null() && tab_paused_lookup_ &&
         tab_paused_lookup_.Run(tab);
}

}  // namespace agents
