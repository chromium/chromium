// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AGENTS_AGENT_PERMISSIONS_MANAGER_H_
#define CHROME_BROWSER_AGENTS_AGENT_PERMISSIONS_MANAGER_H_

#include <optional>
#include <string>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/functional/callback_forward.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/types/id_type.h"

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
// requests.
//
// TODO(b/592594343): Nothing creates this in production yet. Create one per
// agent, and register a session for each `chrome.driver` connection
// (crrev.com/c/8886354).
class AgentPermissionsManager {
 public:
  using SessionId = base::IdTypeU64<class SessionIdTag>;
  using RequestAclCallback = base::OnceCallback<void(RequestAclResult)>;

  AgentPermissionsManager();
  AgentPermissionsManager(const AgentPermissionsManager&) = delete;
  AgentPermissionsManager& operator=(const AgentPermissionsManager&) = delete;
  ~AgentPermissionsManager();

  // Registers a new session with an initially empty granted ACL. An agent may
  // hold multiple concurrent sessions; each gets a distinct non-null
  // `SessionId`.
  SessionId RegisterSession();

  // Unregisters `session_id` if registered and drops any pending `RequestAcl()`
  // replies for that session. Safe to call for an unknown or
  // already-unregistered session.
  void UnregisterSession(SessionId session_id);

  // Returns the currently granted ACL for `session_id`, or `std::nullopt` if
  // `session_id` is not registered.
  std::optional<Acl> GetGrantedAclForTesting(SessionId session_id) const;

  // Evaluates `requested_acl` (full desired ACL, not a diff) for a registered
  // `session_id` and replies asynchronously via `callback`. `reason` is
  // untrusted agent text. Pending callbacks are dropped on unregister or
  // destruction.
  //
  // TODO(b/592594343): Evaluate against the extension's host permissions;
  // until then, denies all non-empty entries with `kAccessDeniedReason`.
  void RequestAcl(SessionId session_id,
                  Acl requested_acl,
                  std::optional<std::string> reason,
                  RequestAclCallback callback);

 private:
  void DeliverAclResult(SessionId session_id,
                        RequestAclCallback callback,
                        std::optional<DeniedAcl> denied);

  SEQUENCE_CHECKER(sequence_checker_);
  SessionId::Generator session_id_generator_;
  // Granted ACL of each registered session.
  base::flat_map<SessionId, Acl> granted_acls_;
  base::WeakPtrFactory<AgentPermissionsManager> weak_factory_{this};
};

}  // namespace agents

#endif  // CHROME_BROWSER_AGENTS_AGENT_PERMISSIONS_MANAGER_H_
