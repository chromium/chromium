// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AGENTS_AGENT_PERMISSIONS_MANAGER_H_
#define CHROME_BROWSER_AGENTS_AGENT_PERMISSIONS_MANAGER_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/functional/callback.h"
#include "base/sequence_checker.h"
#include "chrome/browser/agents/agent.h"
#include "components/tabs/public/tab_interface.h"

namespace agents {

// Commands allowed and events delivered for a single navigable or for the
// whole session. Mirrors `goog_session.AclEntry` in
// third_party/chromium-bidi/src/protocol/goog.cddl.
struct AclEntry {
  bool IsEmpty() const;

  friend bool operator==(const AclEntry&, const AclEntry&) = default;

  std::vector<std::string> commands;
  std::vector<std::string> events;
};

// Session-wide default entry and entries per top-level navigable. Mirrors
// `goog_session.Acl` in third_party/chromium-bidi/src/protocol/goog.cddl.
struct Acl {
  // Returns true if neither `default_entry` nor any entry in `per_navigable`
  // contains commands or events.
  bool IsEmpty() const;

  friend bool operator==(const Acl&, const Acl&) = default;

  // Session-wide default entry (`default` in `goog_session.Acl`).
  AclEntry default_entry;
  // Entries keyed by top-level browsing context (navigable) ID
  // (`perNavigable` in `goog_session.Acl`).
  base::flat_map<std::string, AclEntry> per_navigable;
};

// Information about a top-level navigable needed to evaluate access to it.
struct NavigableInfo {
  // The tab whose main frame is this navigable.
  tabs::TabHandle tab;
};

// Tracks the WebDriver BiDi sessions of a single agent and evaluates their ACL
// requests against the active task's permissions in each session's attached
// conversation. Owned by `AgentService`, which creates one per agent.
//
// TODO(b/592594343): Nothing registers sessions in production yet; each
// `chrome.driver` connection should register its session.
class AgentPermissionsManager {
 public:
  // Returns the conversation with the given ID of the agent this manager
  // belongs to, or nullptr if the agent has no such conversation. Callers
  // must not retain the returned pointer.
  //
  // Must not be null. The manager runs it only synchronously, inside its own
  // methods, so the owner of the manager can bind it with `base::Unretained()`.
  using ConversationLookup =
      base::RepeatingCallback<const Agent::Conversation*(std::string_view)>;
  // Resolves the ID of a top-level navigable. Returns `std::nullopt` unless
  // the navigable is the main frame of a tab in the agent's profile. The
  // manager runs this callback only synchronously inside `RequestAcl()` for the
  // session it was registered with.
  using NavigableResolver =
      base::RepeatingCallback<std::optional<NavigableInfo>(
          std::string_view navigable_id)>;
  using RequestAclCallback = base::OnceCallback<void(Acl)>;

  explicit AgentPermissionsManager(ConversationLookup conversation_lookup);
  AgentPermissionsManager(const AgentPermissionsManager&) = delete;
  AgentPermissionsManager& operator=(const AgentPermissionsManager&) = delete;
  ~AgentPermissionsManager();

  // Registers `session_id` (a WebDriver BiDi session ID) with an initially
  // empty granted ACL, no attached conversation, and `navigable_resolver` for
  // resolving the session's top-level navigables. A session without a resolver
  // is denied every per-navigable entry. An agent may hold multiple concurrent
  // sessions. Returns false without changing state if `session_id` is empty or
  // already registered.
  bool RegisterSession(std::string_view session_id,
                       NavigableResolver navigable_resolver = {});

  // Unregisters `session_id` if registered, dropping its conversation
  // attachment and any pending `RequestAcl()` replies for that session. Safe to
  // call for an unknown or already-unregistered session.
  void UnregisterSession(std::string_view session_id);

  // Attaches a registered `session_id` to the agent's conversation identified
  // by `conversation_id`. A session can be attached only once. Returns false
  // without changing state if `session_id` is not registered, is already
  // attached, or `conversation_id` does not match a conversation of this agent.
  bool AttachSession(std::string_view session_id,
                     std::string_view conversation_id);

  // Returns the currently granted ACL for `session_id`, or `std::nullopt` if
  // `session_id` is not registered.
  std::optional<Acl> GetGrantedAclForTesting(std::string_view session_id) const;

  // Evaluates `requested_acl` (full desired ACL, not a diff) for a registered
  // `session_id` against the active task's permissions in the session's
  // attached conversation, and replaces the session's granted ACL with the
  // allowed portion. Replies asynchronously via `callback` with the ACL in
  // effect for the session when the reply runs. `browsingContext.getTree` in
  // `default_entry` is always allowed; all other grants require an active
  // task. `reason` is untrusted agent text and is unused. Pending callbacks
  // are dropped on unregister or destruction.
  void RequestAcl(std::string_view session_id,
                  const Acl& requested_acl,
                  std::optional<std::string> reason,
                  RequestAclCallback callback);

 private:
  struct SessionState;

  // Returns the active task of `conversation_id`, or nullptr if the
  // conversation does not exist or has no active task. Callers must not retain
  // the returned pointer.
  const Agent::Conversation::Task* GetActiveTask(
      std::string_view conversation_id) const;

  // Returns the portion of `requested_acl` allowed for `session` from current
  // task state, without side effects.
  Acl EvaluateAcl(const SessionState& session, const Acl& requested_acl) const;

  // Returns the portion of `requested_entry` allowed for `navigable_id` under
  // `task`, without side effects.
  AclEntry EvaluateNavigableEntry(const SessionState& session,
                                  const Agent::Conversation::Task& task,
                                  std::string_view navigable_id,
                                  const AclEntry& requested_entry) const;

  SEQUENCE_CHECKER(sequence_checker_);
  ConversationLookup conversation_lookup_;
  // Registered sessions, keyed by WebDriver BiDi session ID. Owned via
  // `std::unique_ptr` so pending `RequestAcl()` replies are tied to each
  // registration's lifetime rather than to its ID.
  base::flat_map<std::string, std::unique_ptr<SessionState>> sessions_;
};

}  // namespace agents

#endif  // CHROME_BROWSER_AGENTS_AGENT_PERMISSIONS_MANAGER_H_
