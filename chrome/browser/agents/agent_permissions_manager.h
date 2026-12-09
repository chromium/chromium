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
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "chrome/browser/agents/agent.h"

namespace agents {

// Generic reason returned in `DeniedAcl::reason` for denied ACL requests so
// callers cannot distinguish between withheld, denied, or unavailable targets.
inline constexpr char kAccessDeniedReason[] = "Access denied.";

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

// Refused portion of a `RequestAcl()` request and the browser's optional
// reason. Mirrors the `denied` field of `goog_session.SetAclResult` in
// third_party/chromium-bidi/src/protocol/goog.cddl.
struct DeniedAcl {
  friend bool operator==(const DeniedAcl&, const DeniedAcl&) = default;

  Acl acl;
  std::optional<std::string> reason;
};

// Result of a `RequestAcl()` call. Mirrors `goog_session.SetAclResult` in
// third_party/chromium-bidi/src/protocol/goog.cddl.
struct RequestAclResult {
  friend bool operator==(const RequestAclResult&,
                         const RequestAclResult&) = default;

  // The full ACL now in effect for the session.
  Acl acl;
  // Present when the browser refused part or all of the requested ACL.
  std::optional<DeniedAcl> denied;
};

// Tracks the WebDriver BiDi sessions of a single agent and evaluates their ACL
// requests. Owned by `AgentService`, which creates one per agent.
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
  using RequestAclCallback = base::OnceCallback<void(RequestAclResult)>;

  explicit AgentPermissionsManager(ConversationLookup conversation_lookup);
  AgentPermissionsManager(const AgentPermissionsManager&) = delete;
  AgentPermissionsManager& operator=(const AgentPermissionsManager&) = delete;
  ~AgentPermissionsManager();

  // Registers `session_id` (a WebDriver BiDi session ID) with an initially
  // empty granted ACL and no attached conversation. An agent may hold multiple
  // concurrent sessions. Returns false without changing state if `session_id`
  // is empty or already registered.
  bool RegisterSession(std::string_view session_id);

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
  // `session_id` and replies asynchronously via `callback`. `reason` is
  // untrusted agent text. Pending callbacks are dropped on unregister or
  // destruction.
  //
  // TODO(b/592594343): Evaluate against the permissions of the active task in
  // the conversation the session is attached to; until then, denies all
  // non-empty entries with `kAccessDeniedReason`.
  void RequestAcl(std::string_view session_id,
                  Acl requested_acl,
                  std::optional<std::string> reason,
                  RequestAclCallback callback);

 private:
  // Heap-allocated so each session's address stays stable for `weak_factory`
  // when `sessions_` reallocates.
  struct SessionState {
    SessionState();
    SessionState(const SessionState&) = delete;
    SessionState& operator=(const SessionState&) = delete;
    ~SessionState();

    void DeliverAclResult(RequestAclCallback callback,
                          std::optional<DeniedAcl> denied) const;

    Acl granted_acl;
    std::optional<std::string> conversation_id;
    base::WeakPtrFactory<SessionState> weak_factory{this};
  };

  SEQUENCE_CHECKER(sequence_checker_);
  ConversationLookup conversation_lookup_;
  // Registered sessions, keyed by WebDriver BiDi session ID. Owned via
  // `std::unique_ptr` so pending `RequestAcl()` replies are tied to each
  // registration's lifetime rather than to its ID.
  base::flat_map<std::string, std::unique_ptr<SessionState>> sessions_;
};

}  // namespace agents

#endif  // CHROME_BROWSER_AGENTS_AGENT_PERMISSIONS_MANAGER_H_
