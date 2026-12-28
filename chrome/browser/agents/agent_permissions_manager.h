// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AGENTS_AGENT_PERMISSIONS_MANAGER_H_
#define CHROME_BROWSER_AGENTS_AGENT_PERMISSIONS_MANAGER_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/containers/flat_map.h"
#include "base/functional/callback.h"
#include "base/sequence_checker.h"
#include "chrome/browser/agents/agent.h"
#include "components/tabs/public/tab_interface.h"

namespace agents {

// Access of a WebDriver BiDi session to a top-level navigable. Mirrors
// `TabAccessLevel` in
// third_party/chromium-bidi/src/bidiMapper/modules/session/AclManager.ts.
// Ordered from no access to full access: each level includes the levels
// before it.
enum class TabAccessLevel {
  kNone,
  // Commands and events that only read the state of the navigable.
  kRead,
  // `kRead`, and commands that change the navigable.
  kWrite,
};

// Access levels keyed by top-level browsing context (navigable) ID.
using NavigableAccessLevels = base::flat_map<std::string, TabAccessLevel>;

// Decision on an access request. `reason` optionally says why the request is
// refused. It is sent to the agent.
struct RequestAccessResult {
  friend bool operator==(const RequestAccessResult&,
                         const RequestAccessResult&) = default;

  bool approved = false;
  std::optional<std::string> reason;
};

// Information about a top-level navigable needed to evaluate access to it.
struct NavigableInfo {
  // The tab whose main frame is this navigable.
  tabs::TabHandle tab;
};

// Tracks the WebDriver BiDi sessions of a single agent and evaluates their
// access requests against the active task's permissions in each session's
// attached conversation. Owned by `AgentService`, which creates one per agent.
//
// The manager sees only navigables and access levels. The BiDi mapper owns the
// access grants and the table that maps each command and event to a level.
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
  // manager runs this callback only synchronously inside its own methods for
  // the session it was registered with.
  using NavigableResolver =
      base::RepeatingCallback<std::optional<NavigableInfo>(
          std::string_view navigable_id)>;
  // Returns whether agent actuation on `tab` is currently paused by the user.
  // May be null if no pause tracking is wired (all tabs treated as unpaused).
  // The manager runs it only synchronously inside its own methods, so the owner
  // can bind it with `base::Unretained()`.
  using TabPausedLookup = base::RepeatingCallback<bool(tabs::TabHandle)>;
  using RequestAccessCallback = base::OnceCallback<void(RequestAccessResult)>;
  // Receives the new level of each navigable whose access was lowered.
  // Navigables that are not listed keep their level. `reason` optionally says
  // why the access changed. It is sent to the agent.
  using AccessChangedCallback =
      base::RepeatingCallback<void(const NavigableAccessLevels& navigables,
                                   std::optional<std::string> reason)>;

  explicit AgentPermissionsManager(ConversationLookup conversation_lookup,
                                   TabPausedLookup tab_paused_lookup = {});
  AgentPermissionsManager(const AgentPermissionsManager&) = delete;
  AgentPermissionsManager& operator=(const AgentPermissionsManager&) = delete;
  ~AgentPermissionsManager();

  // Registers `session_id` (a WebDriver BiDi session ID) with no granted
  // access, no attached conversation, and `navigable_resolver` for
  // resolving the session's top-level navigables. A session without a resolver
  // is refused all access. An agent may hold multiple concurrent
  // sessions. Returns false without changing state if `session_id` is empty or
  // already registered.
  bool RegisterSession(std::string_view session_id,
                       NavigableResolver navigable_resolver = {});

  // Unregisters `session_id` if registered, dropping its conversation
  // attachment and any pending `RequestAccess()` replies for that session. Safe
  // to call for an unknown or already-unregistered session.
  void UnregisterSession(std::string_view session_id);

  // Attaches a registered `session_id` to the agent's conversation identified
  // by `conversation_id`. A session can be attached only once. Returns false
  // without changing state if `session_id` is not registered, is already
  // attached, or `conversation_id` does not match a conversation of this agent.
  bool AttachSession(std::string_view session_id,
                     std::string_view conversation_id);

  // Returns the access currently granted to `session_id`, or `std::nullopt` if
  // `session_id` is not registered. Navigables without access are absent.
  std::optional<NavigableAccessLevels> GetGrantedAccessForTesting(
      std::string_view session_id) const;

  // Evaluates an access request of `session_id` against the active task's
  // permissions in the session's attached conversation. `navigables` has the
  // level that the session requests in each navigable: `kRead` or `kWrite`.
  //
  // The request is approved or refused as a whole. It is approved only if the
  // session is attached to a conversation with an active task, and each
  // navigable is a tab that the task allows at the requested level. An
  // approved request raises the granted level of its navigables.
  //
  // Replies asynchronously via `callback` on the current `SequencedTaskRunner`.
  // `session_id` must be registered. Navigable IDs are resolved synchronously;
  // task permissions are evaluated and `granted_access` is updated when the
  // reply runs. Pending callbacks are dropped on unregister or destruction.
  void RequestAccess(std::string_view session_id,
                     const NavigableAccessLevels& navigables,
                     RequestAccessCallback callback);

  // Sets the listener for access that the manager lowers for `session_id`. A
  // null `listener` removes the current one. Does nothing if `session_id` is
  // not registered.
  void SetOnAccessChanged(std::string_view session_id,
                          AccessChangedCallback listener);

  // Re-evaluates granted access for sessions attached to `conversation_id` (or
  // all registered sessions when `conversation_id` is `std::nullopt`) against
  // current task permissions, lowering or clearing any grants that exceed what
  // is now allowed and posting asynchronous notifications with `reason` on the
  // current `SequencedTaskRunner` to affected sessions' access-changed
  // listeners. Pending notifications are dropped on unregister, listener
  // removal, or manager destruction.
  void ReconcileSessions(std::optional<std::string_view> conversation_id,
                         std::optional<std::string> reason);

  // Permanently detaches all sessions attached to `conversation_id`, revoking
  // all granted navigables and posting asynchronous access-changed
  // notifications with `reason`. Detached sessions cannot be re-attached and
  // will not regain access if `conversation_id` is later reused.
  void DetachSessionsForConversation(std::string_view conversation_id,
                                     std::optional<std::string> reason);

  // Enforces a user-initiated actuation pause on `tab` across all registered
  // sessions: lowers any granted navigable mapped to `tab` to the level allowed
  // while paused (capped at `kRead` since write implies read, or `kNone` if the
  // session no longer has an active task granting access), removes `kNone`
  // entries from granted access, and notifies each affected session's
  // `AccessChangedCallback` synchronously.
  void OnTabActuationPaused(tabs::TabHandle tab);

 private:
  struct SessionState;

  // Returns the active task of `conversation_id`, or nullptr if the
  // conversation does not exist or has no active task. Callers must not retain
  // the returned pointer.
  const Agent::Conversation::Task* GetActiveTask(
      std::string_view conversation_id) const;

  // Returns whether actuation on `tab` is currently paused by the user.
  bool IsTabActuationPaused(tabs::TabHandle tab) const;

  SEQUENCE_CHECKER(sequence_checker_);
  ConversationLookup conversation_lookup_;
  TabPausedLookup tab_paused_lookup_;
  // Registered sessions, keyed by WebDriver BiDi session ID. Owned via
  // `std::unique_ptr` so pending `RequestAccess()` replies are tied to each
  // registration's lifetime rather than to its ID.
  base::flat_map<std::string, std::unique_ptr<SessionState>> sessions_;
};

}  // namespace agents

#endif  // CHROME_BROWSER_AGENTS_AGENT_PERMISSIONS_MANAGER_H_
