// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AGENTS_AGENT_SERVICE_H_
#define CHROME_BROWSER_AGENTS_AGENT_SERVICE_H_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/containers/lru_cache.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_navigation_review.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/tabs/public/tab_collection.h"
#include "components/tabs/public/tab_interface.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extension_registry_observer.h"
#include "extensions/browser/uninstall_reason.h"
#include "extensions/common/extension_id.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"

class GURL;

namespace content {
class BrowserContext;
}  // namespace content

namespace gfx {
class Image;
}  // namespace gfx

#if !BUILDFLAG(IS_ANDROID)
namespace views {
class Widget;
}  // namespace views
#endif  // !BUILDFLAG(IS_ANDROID)

namespace agents {

class AgentNotificationManager;
class AgentPermissionsManager;
#if !BUILDFLAG(IS_ANDROID)
class AgentHeadlessTabManager;
class AgentPaneManager;
#endif  // !BUILDFLAG(IS_ANDROID)

// Maximum number of entries permitted in a single per-agent allow or disallow
// origin list stored in `extensions::ExtensionPrefs`.
inline constexpr size_t kMaxPerAgentOriginListSize = 500;

// Per-agent always-allowed and always-disallowed HTTP(S) origin lists stored
// in `extensions::ExtensionPrefs` (automatically cleaned up on uninstall).
struct AgentOriginSettings {
  AgentOriginSettings();
  AgentOriginSettings(const AgentOriginSettings&);
  AgentOriginSettings& operator=(const AgentOriginSettings&);
  AgentOriginSettings(AgentOriginSettings&&) noexcept;
  AgentOriginSettings& operator=(AgentOriginSettings&&) noexcept;
  ~AgentOriginSettings();

  bool operator==(const AgentOriginSettings&) const = default;

  std::vector<url::Origin> always_allowed_origins;
  std::vector<url::Origin> always_disallowed_origins;
};

// Snapshot of an active task's effective granted tabs and origins. Only origins
// allowed by both the task and user/enterprise policy (and not disallowed) are
// included.
struct TaskPermissionsSnapshot {
  TaskPermissionsSnapshot();
  TaskPermissionsSnapshot(const TaskPermissionsSnapshot&);
  TaskPermissionsSnapshot& operator=(const TaskPermissionsSnapshot&);
  TaskPermissionsSnapshot(TaskPermissionsSnapshot&&) noexcept;
  TaskPermissionsSnapshot& operator=(TaskPermissionsSnapshot&&) noexcept;
  ~TaskPermissionsSnapshot();

  base::flat_set<tabs::TabHandle> allowed_read_tabs;
  base::flat_set<tabs::TabHandle> allowed_write_tabs;
  std::vector<url::Origin> allowed_origins;
};

// Snapshot of a currently active task owned by an agent.
struct ActiveTaskInfo {
  ActiveTaskInfo();
  ActiveTaskInfo(const ActiveTaskInfo&);
  ActiveTaskInfo& operator=(const ActiveTaskInfo&);
  ActiveTaskInfo(ActiveTaskInfo&&) noexcept;
  ActiveTaskInfo& operator=(ActiveTaskInfo&&) noexcept;
  ~ActiveTaskInfo();

  std::string task_id;
  std::u16string title;
  std::u16string description;
  TaskPermissionsSnapshot permissions;
};

// Reason an active task was stopped by user action or policy (rather than the
// owning extension calling `StopTask()`).
enum class TaskStopReason {
  kUserStopped,
  kPolicyRevoked,
};

// Reason a task's effective permissions or user-pause state changed.
enum class TaskPermissionsChangeReason {
  kUserPaused,
  kUserResumed,
  kUserRevoked,
  kPolicyChanged,
  kTabClosed,
};

// Payload for `AgentService::Observer::OnTaskPermissionsChanged()`.
struct TaskPermissionsChangeEvent {
  TaskPermissionsChangeEvent();
  TaskPermissionsChangeEvent(const TaskPermissionsChangeEvent&);
  TaskPermissionsChangeEvent& operator=(const TaskPermissionsChangeEvent&);
  TaskPermissionsChangeEvent(TaskPermissionsChangeEvent&&) noexcept;
  TaskPermissionsChangeEvent& operator=(TaskPermissionsChangeEvent&&) noexcept;
  ~TaskPermissionsChangeEvent();

  std::string task_id;
  TaskPermissionsChangeReason reason =
      TaskPermissionsChangeReason::kUserRevoked;
  TaskPermissionsSnapshot permissions;
  base::flat_set<tabs::TabHandle> paused_write_tabs;
};

// Per-tab strip activity state requested via
// `chrome.agent.tasks.setTabStates()`.
enum class AgentTabStateRequest {
  kIdle,
  kReading,
  kWorking,
  kPaused,
  kNeedsAttention,
  kDone,
};

// Profile-scoped service that tracks enabled extensions declaring the `agent`
// manifest key, exposing one `Agent` per extension and notifying observers when
// agents are added, removed, or updated. Disabled, blocked, and uninstalled
// extensions are omitted.
class AgentService : public KeyedService,
                     public extensions::ExtensionRegistryObserver {
 public:
  // Partial update to an existing conversation. Omitted fields are left
  // unchanged.
  struct ConversationUpdate {
    ConversationUpdate();
    ConversationUpdate(const ConversationUpdate&);
    ConversationUpdate& operator=(const ConversationUpdate&);
    ConversationUpdate(ConversationUpdate&&);
    ConversationUpdate& operator=(ConversationUpdate&&);
    ~ConversationUpdate();

    std::optional<std::u16string> title;
    std::optional<std::u16string> subtitle;
    std::optional<Agent::Conversation::Status> status;
    std::optional<base::Time> last_activity_time;
  };

  // An action the user took in an agent's flyout.
  struct FlyoutAction {
    enum class Type {
      kNewConversation,
      kChatAboutTab,
      kOpenConversation,
      kOpenShortcut,
    };

    Type type = Type::kNewConversation;
    // The agent-provided ID of the conversation or shortcut, for
    // kOpenConversation and kOpenShortcut. Must be empty for other types.
    std::string id;
    // The extension API ID of the tab to chat about, for kChatAboutTab. Unset
    // if there is no such tab. Must be unset for other types.
    std::optional<int> tab_id;
  };

  // An entry-point action the user took on an agent's toolbar/tabstrip icon,
  // dispatched to `chrome.agent.action.onEntryPointAction`.
  struct EntryPointAction {
    enum class Type {
      kClick,
      kNewConversation,
      kChatAboutTab,
    };

    friend bool operator==(const EntryPointAction&,
                           const EntryPointAction&) = default;

    Type type = Type::kClick;
    // Serialized `SessionID` of the browser window whose agent icon was
    // clicked.
    int window_id = -1;
    // The extension API ID of the active tab for `kChatAboutTab` (unset if
    // none or for other types).
    std::optional<int> tab_id;
  };

  class Observer : public base::CheckedObserver {
   public:
    // Called when an agent is added, removed, or updated.
    virtual void OnAgentsChanged() = 0;

    // Called when the user takes `action` in the flyout of the agent backed by
    // `extension_id`.
    virtual void OnFlyoutAction(const extensions::ExtensionId& extension_id,
                                const FlyoutAction& action) {}

    // Called when the user triggers `action` on the toolbar/tabstrip icon of
    // the agent backed by `extension_id`.
    virtual void OnEntryPointAction(const extensions::ExtensionId& extension_id,
                                    const EntryPointAction& action) {}

    // Called after OnAgentsChanged() when the conversation identified by
    // `conversation_id` for the agent backed by `extension_id` is added with or
    // changes to `status`. Not called for the first conversations an agent
    // sets after it is added.
    virtual void OnConversationStatusChanged(
        const extensions::ExtensionId& extension_id,
        const std::string& conversation_id,
        Agent::Conversation::Status status) {}

    // Called after `OnAgentsChanged()` when an active task belonging to
    // `extension_id` is stopped by user action or policy via
    // `StopTaskWithReason()` (not when the extension calls `StopTask()`).
    // Observers must not re-enter `AgentService`.
    virtual void OnTaskStopped(const extensions::ExtensionId& extension_id,
                               const std::string& task_id,
                               TaskStopReason reason) {}

    // Called when an active task's effective permissions or user-paused write
    // tabs change due to user pause/resume or revocation, settings/policy
    // update, or tab closure (not from extension calls to
    // `UpdateTaskPermissions()`, nor from user grants via
    // `<chrome-agent-permission>` or the navigation permission banner;
    // TODO(crbug.com/593046030): decide whether to add `user_granted` to the
    // spec/WebIDL and emit for those). Called after `OnAgentsChanged()` when
    // both fire (`kPolicyChanged` does not emit `OnAgentsChanged()`).
    // Observers must not re-enter `AgentService`.
    virtual void OnTaskPermissionsChanged(
        const extensions::ExtensionId& extension_id,
        const TaskPermissionsChangeEvent& event) {}
  };

  explicit AgentService(content::BrowserContext* context);
  AgentService(const AgentService&) = delete;
  AgentService& operator=(const AgentService&) = delete;
  ~AgentService() override;

  // Returns the agents, sorted by extension ID.
  const std::vector<Agent>& agents() const { return agents_; }

  // Returns the agent backed by `extension_id`, or nullptr if there is none.
  // The returned pointer is invalidated when an agent is added or removed, or
  // on `Shutdown()`.
  const Agent* GetAgent(const extensions::ExtensionId& extension_id) const;

  // Returns the agent associated with `group_handle`, or nullptr if
  // `group_handle` is null or not associated with any agent.
  // The returned pointer is invalidated when an agent is added or removed, or
  // on `Shutdown()`.
  const Agent* GetAgentForTabGroup(
      tabs::TabCollectionHandle group_handle) const;

  // Associates a live, newly created tab group (`group_handle`) with the agent
  // backed by `extension_id` (for example, when the agent creates a group via
  // `chrome.tabs.group()`), prunes handles for already-closed groups, and
  // notifies observers if the set changed. Returns false if `group_handle` is
  // null or no longer refers to a live collection, or if there is no such
  // agent.
  //
  // Registrations are in-memory only and are cleared on extension unload/update
  // and browser restart, leaving the underlying tab group unbranded.
  // TODO(crbug.com/593046030): Decide whether an existing group should be able
  // to regain agent branding after unload/restart (e.g., when the agent adds a
  // tab to it or via persistence).
  bool RegisterTabGroup(const extensions::ExtensionId& extension_id,
                        tabs::TabCollectionHandle group_handle);

  // Returns the permissions manager of the agent backed by `extension_id`, or
  // nullptr if there is none. The returned pointer is invalidated when the
  // agent is removed or on `Shutdown()`.
  AgentPermissionsManager* GetPermissionsManager(
      const extensions::ExtensionId& extension_id);

  // Returns the profile-scoped manager for `chrome.agent.notifications`, or
  // nullptr after `Shutdown()`.
  AgentNotificationManager* GetNotificationManager();
  const AgentNotificationManager* GetNotificationManager() const;

#if !BUILDFLAG(IS_ANDROID)
  // Returns the profile-scoped manager for agent-owned `WebContents` panes, or
  // nullptr after `Shutdown()`.
  AgentPaneManager* GetPaneManager();
  const AgentPaneManager* GetPaneManager() const;

  // Returns the profile-scoped manager for task-scoped background headless
  // tabs, or nullptr after `Shutdown()`.
  AgentHeadlessTabManager* GetHeadlessTabManager();
  const AgentHeadlessTabManager* GetHeadlessTabManager() const;
#endif  // !BUILDFLAG(IS_ANDROID)

  // Replaces the conversations for the agent backed by `extension_id`, and
  // notifies observers if they changed. For each incoming conversation,
  // preserves any existing `active_task` (and its `is_standalone_task` flag),
  // `last_task_allowed_origins`, and `done_tabs` from the previously stored
  // conversation with the same ID when left unset/empty. Active standalone
  // tasks omitted from `conversations` are also preserved. Completed
  // (`kFinished`) and failed (`kFailed`) conversations are marked unseen unless
  // an existing conversation with the same ID, status, and `last_activity_time`
  // was already seen. Calls OnConversationStatusChanged() for added
  // conversations and conversations whose status changed, except on the agent's
  // first call. Returns false if there is no such agent.
  bool SetConversations(const extensions::ExtensionId& extension_id,
                        std::vector<Agent::Conversation> conversations);

  // Updates fields present in `update` on the conversation identified by
  // `conversation_id` for the agent backed by `extension_id`, and notifies
  // observers if at least one field changed. Completed (`kFinished`) and failed
  // (`kFailed`) conversations become unseen when their status or
  // `last_activity_time` changes. Calls OnConversationStatusChanged() if the
  // status changed. Returns false if there is no such agent or conversation.
  bool UpdateConversation(const extensions::ExtensionId& extension_id,
                          std::string_view conversation_id,
                          ConversationUpdate update);

  // Marks all unseen completed and failed conversations for the agent backed by
  // `extension_id` as seen, and notifies observers if any changed. Returns
  // false if there is no such agent.
  bool MarkConversationsSeen(const extensions::ExtensionId& extension_id);

  // Sets the active task on the conversation identified by `conversation_id`
  // for the agent backed by `extension_id`, and notifies observers. Any
  // pre-populated `tab_states` on `task` are cleared. Returns false without
  // changing state if there is no such agent or conversation, or if the
  // conversation already has an active task.
  bool StartTask(const extensions::ExtensionId& extension_id,
                 std::string_view conversation_id,
                 Agent::Conversation::Task task);

  // Maximum number of concurrent standalone tasks per agent.
  static constexpr size_t kMaxStandaloneTasksPerAgent = 100;

  // Starts a task identified by `task_id` for `extension_id` without requiring
  // a prior `SetConversations()` call, creating an implicit conversation entry
  // keyed by `task_id` when none exists yet. Returns false without modifying
  // state if `extension_id` is unknown, `task_id` is empty, a task with
  // `task_id` is already active, or the agent has already reached
  // `kMaxStandaloneTasksPerAgent` concurrent standalone tasks.
  bool StartStandaloneTask(const extensions::ExtensionId& extension_id,
                           std::string_view task_id,
                           Agent::Conversation::Task task);

  // Returns the live effective granted capabilities for an active task, or
  // `std::nullopt` if no such active task exists.
  std::optional<TaskPermissionsSnapshot> GetTaskPermissionsSnapshot(
      const extensions::ExtensionId& extension_id,
      std::string_view task_id) const;

  // Returns snapshots of all currently active tasks owned by `extension_id`.
  std::vector<ActiveTaskInfo> GetActiveTasks(
      const extensions::ExtensionId& extension_id) const;

  // Returns whether `origin` is allowed by enterprise policy.
  bool IsOriginAllowedByEnterprisePolicy(const url::Origin& origin) const;

  // Returns whether `origin` is blocked for `extension_id` by enterprise
  // policy, global user `always_disallowed_origins`, or `extension_id`'s
  // per-agent `always_disallowed_origins` (false when auto-approve is on).
  bool IsOriginDisallowedForAgent(const extensions::ExtensionId& extension_id,
                                  const url::Origin& origin) const;

  // Replaces the permissions of the active task on the conversation identified
  // by `conversation_id` for the agent backed by `extension_id`, prunes any
  // `tab_states` entries no longer permitted by the new permissions, and
  // notifies observers if the permissions changed. The task's title and
  // description stay unchanged. Returns false if there is no such agent or
  // conversation, or if the conversation has no active task.
  bool UpdateTaskPermissions(const extensions::ExtensionId& extension_id,
                             std::string_view conversation_id,
                             Agent::Conversation::Permissions permissions);

  // Grants `origin` to the active task of `conversation_id` for `extension_id`
  // with provenance `granted_by` (upgrading provenance if `granted_by` has
  // higher precedence than an existing task-scoped grant). Rejects opaque,
  // non-HTTP(S), or profile always-disallowed origins. Returns false if there
  // is no such agent, conversation, or active task, or if `origin` is rejected.
  bool GrantTaskOriginPermission(const extensions::ExtensionId& extension_id,
                                 std::string_view conversation_id,
                                 const url::Origin& origin,
                                 OriginPermissionSource granted_by);

  // Returns the deduplicated list of origins the task in `conversation_id` for
  // `extension_id` is allowed to navigate to, combining enterprise policy,
  // profile-wide user always-allowed settings, task-scoped grants, and
  // per-agent always-allowed settings (minus disallowed origins when
  // auto-approve is off), sorted by serialized origin. Precedence on
  // duplicates is `kEnterprisePolicy` > `kUser` > `kChrome` > `kAgent`. When
  // the conversation has no active task, returns the snapshot captured when
  // its most recent task stopped via `StopTask()`. Returns `std::nullopt` if
  // there is no such agent or conversation, or if no task has run in the
  // conversation yet.
  std::optional<std::vector<AllowedOriginEntry>> GetTaskAllowedOrigins(
      const extensions::ExtensionId& extension_id,
      std::string_view conversation_id) const;

  // Maximum number of persisted per-tab and per-origin grants retained per
  // agent in the in-memory LRU cache before the least-recently-used entries
  // are evicted.
  static constexpr size_t kMaxPersistedTabsPerAgent = 100;
  static constexpr size_t kMaxPersistedOriginsPerAgent = 1000;
  // Sliding lifetime for persisted in-memory grants; rechecking a grant
  // refreshes its expiration.
  static constexpr base::TimeDelta kPersistedPermissionLifetime =
      base::Hours(16);

  // Records user-granted permissions for `extension_id` in the bounded
  // in-memory LRU cache with sliding lifetime `kPersistedPermissionLifetime`.
  // Grants are also cleared on `Shutdown()`, extension unload, or (for per-tab
  // grants) tab close.
  void RecordGrantedPermissions(
      const extensions::ExtensionId& extension_id,
      const Agent::Conversation::Permissions& permissions);

  // Returns whether `extension_id` has a live, non-expired persisted grant for
  // `tab` (write implies read). When `refresh_ttl` is true, refreshes LRU
  // recency and TTL on hit and lazily evicts expired or closed entries; when
  // false, performs a read-only lookup.
  bool HasPersistedTabPermission(const extensions::ExtensionId& extension_id,
                                 tabs::TabHandle tab,
                                 bool require_write,
                                 bool refresh_ttl = false);

  // Returns whether `extension_id` has a non-expired, non-disallowed persisted
  // grant for `origin`. When `refresh_ttl` is true, refreshes LRU recency and
  // TTL on hit and lazily evicts expired or disallowed entries; when false,
  // performs a read-only lookup.
  bool HasPersistedOriginPermission(const extensions::ExtensionId& extension_id,
                                    const url::Origin& origin,
                                    bool refresh_ttl = false);

  // Revokes any persisted grant for `tab` for `extension_id`.
  void RevokePersistedTabPermission(const extensions::ExtensionId& extension_id,
                                    tabs::TabHandle tab);

  // Snapshots the stopping task's effective allowed origins onto the
  // conversation, clears the active task and its permissions on the
  // conversation identified by `conversation_id` for the agent backed by
  // `extension_id`, marks any eligible `done_tabs` as done (skipping tabs that
  // are already active), and notifies observers. For standalone tasks, the
  // implicit conversation entry is removed, its attached sessions are
  // permanently detached, and `done_tabs` is validated and then dropped.
  // Returns false without changing state if there is no such agent,
  // conversation, or active task, or if any entry in `done_tabs` is null or
  // lacks read/write permission in the stopping task.
  bool StopTask(const extensions::ExtensionId& extension_id,
                std::string_view conversation_id,
                base::flat_set<tabs::TabHandle> done_tabs = {});

  // Stops the active task on `(extension_id, conversation_id)` due to a user
  // action or policy (rather than an extension-initiated stop) and notifies
  // observers via `OnTaskStopped()`.
  // Returns false without notifying if no such active task exists.
  // TODO(crbug.com/593046030): Wire production UI/policy callers once
  // implemented.
  bool StopTaskWithReason(const extensions::ExtensionId& extension_id,
                          std::string_view conversation_id,
                          TaskStopReason reason);

  // Revokes user read and write access to `tab` on the active task of
  // `(extension_id, conversation_id)`, clears `tab` from `done_tabs` across all
  // conversations of `extension_id` (and from `agent_done_tabs_` for parity),
  // and notifies observers via
  // `OnTaskPermissionsChanged(kUserRevoked)`. Does not revoke persisted or
  // agent-created tab grants (callers such as `RevokeSharedTab()` handle
  // those). Returns false without mutating state if the task is inactive or
  // does not hold access to `tab`.
  bool RevokeTabFromTask(const extensions::ExtensionId& extension_id,
                         std::string_view conversation_id,
                         tabs::TabHandle tab);

  // Applies a partial, atomic update of per-tab strip indicator states
  // requested by `extension_id`. Omitted tabs are unchanged, and an empty map
  // is a no-op. `kWorking` and `kPaused` require active write access on a task
  // of `extension_id`; `kReading` and `kNeedsAttention` require active read
  // access; `kDone` and `kIdle` apply to any non-null tab. `kIdle` clears
  // explicit overrides (active write tabs revert to `kWorking`) and any `kDone`
  // indicator. `kDone` is not suppressed or auto-cleared on tab/window focus
  // (the agent clears it via `kIdle`, and active states keep higher visual
  // priority). Returns false without mutating state if `extension_id` is
  // unknown or any entry is invalid or lacks permission.
  // TODO(crbug.com/593046030): Revisit whether `kDone` should require prior
  // task access before launching outside prototype flags.
  bool SetAgentTabStates(
      const extensions::ExtensionId& extension_id,
      const base::flat_map<tabs::TabHandle, AgentTabStateRequest>& tab_states);

  // Replaces the explicit per-tab activity overrides on the active task of the
  // conversation identified by `conversation_id` for the agent backed by
  // `extension_id`, and notifies observers if they changed. `kWorking` and
  // `kPaused` entries require `allowed_write_tabs`; `kReading` and
  // `kNeedsHumanInput` entries require `allowed_read_tabs` or
  // `allowed_write_tabs`. Omitted `allowed_write_tabs` default to
  // `TabActivityState::kWorking`; omitted `allowed_read_tabs` stay
  // `TabActivityState::kIdle`. Passing an empty map resets overrides to those
  // defaults. Returns false without changing state if there is no such agent,
  // conversation, or active task, or if any entry has a null handle or lacks
  // the required permission.
  bool SetTabStates(
      const extensions::ExtensionId& extension_id,
      std::string_view conversation_id,
      base::flat_map<tabs::TabHandle, Agent::Conversation::Task::TabState>
          tab_states);

  // Returns the current activity state for `tab` across all agents, ordered by
  // precedence: `kPausedByUser` > `kWorking` > `kNeedsHumanInput` >
  // `kPausedByAgent` > `kReading` > `kDone` > `kIdle`.
  TabActivityState GetTabActivityState(tabs::TabHandle tab) const;

  // Returns the highest-priority tab indicator state and owning agent metadata
  // for `tab`. Equal-priority ties are broken deterministically by sorted
  // extension ID.
  TabIndicatorInfo GetTabIndicatorInfo(tabs::TabHandle tab) const;

  // Clears any `kDone` indicator for `tab` across all conversations (for
  // example, when the user activates or closes `tab`), notifying observers if
  // anything changed.
  void ClearTabDoneIndicator(tabs::TabHandle tab);

  // Returns whether agent actuation on `tab` is currently paused by the user.
  bool IsTabActuationPaused(tabs::TabHandle tab) const;

  // Pauses agent actuation on `tab` while an active task has write access to
  // it, clears any per-task input-unlocked overrides so resuming defaults back
  // to locked, revokes write access across all agents'
  // `AgentPermissionsManager`s, and notifies observers. Pause state is
  // tab-scoped across all agents and persists across `SetTabStates()` updates
  // until `ResumeTabActuation()` is called or no active task retains write
  // access to `tab`. Returns false without changing state if `tab` is not
  // currently in `TabActivityState::kWorking`.
  bool PauseTabActuation(tabs::TabHandle tab);

  // Resumes agent actuation on a tab previously paused via
  // `PauseTabActuation()`, and notifies observers. Returns false without
  // changing state if `tab` is not currently in
  // `TabActivityState::kPausedByUser`.
  bool ResumeTabActuation(tabs::TabHandle tab);

  // Returns whether Chrome's user-input-blocking actuation scrim is currently
  // engaged for `tab`. Returns true when at least one active task holds write
  // permission on `tab`, `tab` is not user-paused, and at least one such task
  // has not unlocked input via `SetTabInputLocked()`.
  bool IsTabInputLocked(tabs::TabHandle tab) const;

  // Toggles Chrome's user-input-blocking actuation scrim for `tab` within the
  // active task of (`extension_id`, `conversation_id`) while retaining write
  // permission. Normal tabs start locked (`true`) whenever write access is
  // granted, and reset to locked if the user pauses actuation via
  // `PauseTabActuation()`. Returns false without mutating state if the task is
  // inactive, `tab` is not in the task's `allowed_write_tabs`, or `tab` is
  // currently user-paused.
  // TODO(crbug.com/593046030): Suppress BiDi `input.*` writes via
  // `AgentPermissionsManager` while unlocked, and finalize whether script
  // evaluation / screenshot reads should also be restricted while unlocked
  // before wiring up `chrome.agent.tasks.setTabInputLocked()`.
  bool SetTabInputLocked(const extensions::ExtensionId& extension_id,
                         std::string_view conversation_id,
                         tabs::TabHandle tab,
                         bool locked);

  // Replaces the shortcuts for the agent backed by `extension_id`, and notifies
  // observers if they changed. Returns false if there is no such agent.
  bool SetShortcuts(const extensions::ExtensionId& extension_id,
                    std::vector<Agent::Shortcut> shortcuts);

  // Sets the extension flyout URL for the agent backed by `extension_id`
  // (overrides `agent.default_flyout`), or clears it when `flyout_url` is
  // empty. Returns false without changing state if there is no such agent or if
  // a non-empty `flyout_url` is not a valid `chrome-extension://` URL belonging
  // to `extension_id`.
  bool SetFlyoutUrl(const extensions::ExtensionId& extension_id,
                    GURL flyout_url);

  // Sets the partner-controlled toolbar badge for the agent backed by
  // `extension_id`. Rejects non-positive `count`, clears `count` when
  // `badge.type` is `kWorking`, and notifies observers if changed. Returns
  // false without changing state if there is no such agent or `badge` is
  // invalid.
  bool SetBadge(const extensions::ExtensionId& extension_id,
                Agent::Badge badge);

  // Clears the partner-controlled toolbar badge for the agent backed by
  // `extension_id`, notifying observers if changed. Returns false if there is
  // no such agent.
  bool ClearBadge(const extensions::ExtensionId& extension_id);

  // Notifies observers that the user triggered `action` on the toolbar/tabstrip
  // icon of the agent backed by `extension_id`. Returns false without notifying
  // if there is no such agent, `action.window_id` is negative, or
  // `action.tab_id` is set for a type other than `kChatAboutTab`.
  bool NotifyEntryPointAction(const extensions::ExtensionId& extension_id,
                              const EntryPointAction& action);

  // Notifies observers that the user took `action` in the flyout of the agent
  // backed by `extension_id`. Returns false without notifying if there is no
  // such agent, if `action` names a conversation or shortcut the agent doesn't
  // have, or if `action` sets a field that its type doesn't use.
  bool NotifyFlyoutAction(const extensions::ExtensionId& extension_id,
                          const FlyoutAction& action);

  // Returns whether agent permission requests are auto-approved without
  // prompting the user.
  bool GetAutoApprovePermissions() const;

  // Updates the persisted auto-approve permissions preference.
  void SetAutoApprovePermissions(bool auto_approve);

  // Records that `tab` was opened by the agent backed by `extension_id` (e.g.
  // via WebDriver BiDi or `chrome.tabs`), automatically granting actuate
  // (`allowed_write_tabs`) access on `tab` for `conversation_id`'s active task
  // (when `conversation_id` is non-empty and has an active task) and marking
  // `tab` implicitly authorized for that agent. No-op if `extension_id` is not
  // an agent or `tab` is null.
  void RecordAgentCreatedTab(const extensions::ExtensionId& extension_id,
                             tabs::TabHandle tab,
                             std::string_view conversation_id = {});

  // Returns whether `tab` was opened by the agent backed by `extension_id`
  // and has not since been closed or navigated by the user.
  bool IsTabCreatedByAgent(const extensions::ExtensionId& extension_id,
                           tabs::TabHandle tab) const;

  // Revokes implicit agent-created authorization for `tab` on `extension_id`
  // (e.g. when the user explicitly stops sharing the tab with that agent).
  void ClearAgentCreatedTabForAgent(const extensions::ExtensionId& extension_id,
                                    tabs::TabHandle tab);

  // Returns whether `tab` is in `allowed_write_tabs` of any active task.
  bool IsTabInAnyActiveTaskWriteSet(tabs::TabHandle tab) const;

  // Returns a weak pointer to this service (e.g. for `AgentNavigationThrottle`
  // to cancel pending reviews on destruction without calling
  // `AgentServiceFactory` during profile teardown).
  base::WeakPtr<AgentService> GetWeakPtr();

  // Reviews a primary-main-frame API or renderer-initiated navigation in
  // writeable `tab` across the four origin-control layers (enterprise policy,
  // user settings, Chrome policy, and per-agent settings / self-critic):
  //   1. Active-task write ownership: if no active task has write access to
  //      `tab`, returns `!is_api_initiated` immediately (never blocking a
  //      plain user tab).
  //   2. Paused actuation: returns `!is_api_initiated` (blocks API navigations
  //      while allowing user renderer browsing).
  //   3. Scheme checks: allows `about:blank` and blocks non-HTTP(S) schemes on
  //      unpaused write tabs.
  //   4. Hard denials (overridden by auto-approve / YOLO mode for now):
  //      enterprise policy disallow, profile-wide user `always_disallowed`,
  //      and owning agent's per-agent `always_disallowed`.
  //   5. Higher-trust fast-path allows: same-origin, enterprise policy allow,
  //      profile-wide user `always_allowed`, non-agent task grants, or
  //      auto-approve (YOLO) mode.
  //   6. Chrome navigation policy stub (`kAllow` / `kDeny` / `kPrompt`).
  //   7. Agent layer (only after Chrome returns `kAllow`): existing `kAgent`
  //      task grants and owning agent's per-agent `always_allowed` permit
  //      immediately; otherwise forwards to the owning agent self-critic
  //      (`onNavigationReviewRequested` -> `RespondToNavigationReview()`),
  //      failing closed on dispatch failure. When no self-critic listener is
  //      registered, temporarily falls back for backwards compatibility to
  //      allowing renderer navigations and active co-browse side-panel/pane
  //      tabs.
  //
  // PROTOTYPE ONLY -- SECURITY REVIEW REQUIRED BEFORE ANY FEATURE FLAG FLIP:
  // This multi-layer review pipeline and the per-agent origin settings APIs
  // below exist strictly for prototyping and figuring out the trust boundary
  // across the four control layers behind disabled-by-default flags
  // (`features::kAgents` / `features::kAgentsOriginGating`). They require a
  // dedicated security review prior to any feature flag flip.
  //
  // Already-pending reviews fail closed (`false`) if the tab is paused, write
  // access is revoked, the task stops, or the agent unloads while waiting.
  // Always invokes `callback` asynchronously on the current sequence (never
  // synchronously/reentrantly) with whether the navigation may proceed.
  // Returns an opaque request ID if the review remains pending for an async
  // stage (so the caller can cancel it via `CancelPendingNavigationReview()`),
  // or an empty string if the decision was already queued.
  std::string ReviewWriteableTabNavigation(
      tabs::TabHandle tab,
      const GURL& source,
      const GURL& destination,
      bool is_redirect,
      bool is_api_initiated,
      base::OnceCallback<void(bool)> callback);

#if !BUILDFLAG(IS_ANDROID)
  // Reviews a primary-main-frame navigation in a background headless tab
  // identified by `headless_tab_id` against its owning task's origin-gating
  // layers (enterprise policy, user settings, Chrome policy, and agent
  // self-critic). Fails closed if the headless tab or its owning task is gone,
  // or if no self-critic listener is registered for an unlisted origin.
  std::string ReviewHeadlessTabNavigation(
      int headless_tab_id,
      const GURL& source,
      const GURL& destination,
      bool is_redirect,
      bool is_api_initiated,
      base::OnceCallback<void(bool)> callback);
#endif  // !BUILDFLAG(IS_ANDROID)

  // Returns the per-agent origin settings stored for `extension_id`, or
  // `std::nullopt` if `extension_id` is not a loaded agent. Scoped strictly to
  // `extension_id` (does not return global user settings).
  std::optional<AgentOriginSettings> GetAgentOriginSettings(
      const extensions::ExtensionId& extension_id) const;

  // Updates the per-agent origin settings stored for `extension_id` and
  // returns the resulting canonical settings, or `std::nullopt` if
  // `extension_id` is not a loaded agent or validation fails. Scoped strictly
  // to `extension_id` (cannot modify global user settings). Agent-initiated
  // (like `UpdateTaskPermissions()`), so it does not emit
  // `Observer::OnTaskPermissionsChanged()`.
  std::optional<AgentOriginSettings> SetAgentOriginSettings(
      const extensions::ExtensionId& extension_id,
      const std::optional<std::vector<url::Origin>>& always_allowed,
      const std::optional<std::vector<url::Origin>>& always_disallowed);

  // Delivers the agent self-critic's `decision` for pending review
  // `request_id`. Returns false if `request_id` is unknown, does not belong to
  // `extension_id`, or is not awaiting an agent self-critic response.
  bool RespondToNavigationReview(const extensions::ExtensionId& extension_id,
                                 std::string_view request_id,
                                 NavigationReviewDecision decision);

  // Cancels a pending navigation review (e.g. when the `NavigationThrottle` is
  // destroyed before a decision arrives) without invoking its callback.
  void CancelPendingNavigationReview(std::string_view request_id);

  // Registers the extension-layer dispatcher used to forward self-critic
  // reviews to `chrome.agent.tasks.onNavigationReviewRequested`. Pass a null
  // callback to unregister (e.g. during `AgentAPI::Shutdown()`).
  void SetNavigationReviewDispatchCallback(
      NavigationReviewDispatchCallback callback);

  // Registers the UI handler used to display Chrome's navigation permission
  // banner/prompt when Chrome's policy check or the agent self-critic requests
  // `NavigationReviewDecision::kPrompt`. Pass a null callback to unregister.
  void SetNavigationPermissionBannerCallback(
      NavigationPermissionBannerCallback callback);

  // Overrides Chrome's pre-critic navigation policy stub (permissions team
  // integration point). Pass a null callback to restore the default stub.
  void SetChromeNavigationPolicyCallbackForTesting(
      ChromeNavigationPolicyCallback callback);

  // Replaces the agents and notifies observers. Extensions loaded or unloaded
  // afterwards still add and remove agents.
  void SetAgentsForTesting(std::vector<Agent> agents);

  // Overrides enterprise-policy allowed origins for testing until replaced or
  // `Shutdown()`.
  void SetEnterprisePolicyAllowedOriginsForTesting(
      base::flat_set<url::Origin> origins);

  // Overrides enterprise-policy disallowed origins for testing until replaced
  // or `Shutdown()`.
  void SetEnterprisePolicyDisallowedOriginsForTesting(
      base::flat_set<url::Origin> origins);

  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

 private:
  // A conversation's new status to report to observers.
  struct ConversationStatusChange {
    std::string conversation_id;
    Agent::Conversation::Status status;
  };

  // Notifies observers of `status_changes` for conversations of the agent
  // backed by `extension_id`.
  void NotifyConversationStatusChanges(
      extensions::ExtensionId extension_id,
      const std::vector<ConversationStatusChange>& status_changes);

  // Adds an agent for `extension`, keeping `agents_` sorted, and starts loading
  // its icon.
  void AddAgent(const extensions::Extension& extension);
  // Updates the agent's icon and notifies observers if `image` is non-empty and
  // `extension` is still the enabled extension for its ID.
  void OnIconLoaded(scoped_refptr<const extensions::Extension> extension,
                    const gfx::Image& image);
  // Creates a permissions manager for the agent backed by `extension_id`.
  std::unique_ptr<AgentPermissionsManager> CreatePermissionsManager(
      const extensions::ExtensionId& extension_id);
  // Like GetAgent(), but mutable. Private so that agents can't be changed
  // without notifying observers.
  Agent* GetMutableAgent(const extensions::ExtensionId& extension_id);
  // Returns the conversation identified by `conversation_id` for the agent
  // backed by `extension_id`, or nullptr if there is no such agent or
  // conversation.
  const Agent::Conversation* GetConversation(
      const extensions::ExtensionId& extension_id,
      std::string_view conversation_id) const;
  // Like GetConversation(), but mutable.
  Agent::Conversation* GetMutableConversation(
      const extensions::ExtensionId& extension_id,
      std::string_view conversation_id);
  // Computes the sorted, deduplicated effective allowed origins for `task`
  // owned by `extension_id` across enterprise policy, global user settings,
  // task grants, and per-agent settings.
  std::vector<AllowedOriginEntry> ComputeTaskAllowedOrigins(
      const extensions::ExtensionId& extension_id,
      const Agent::Conversation::Task& task) const;
  // Builds a snapshot of `task`'s live effective granted tabs and origins for
  // `extension_id`.
  TaskPermissionsSnapshot BuildTaskPermissionsSnapshot(
      const extensions::ExtensionId& extension_id,
      const Agent::Conversation::Task& task) const;
  // Returns true if `(extension_id, conversation_id)` currently has an active
  // task granting write access to `tab`.
  bool HasActiveTaskWriteAccess(const extensions::ExtensionId& extension_id,
                                std::string_view conversation_id,
                                tabs::TabHandle tab) const;
  // Returns true if `(extension_id, conversation_id)` has an active task whose
  // `allowed_origins` includes `origin`.
  bool HasTaskOriginGrant(const extensions::ExtensionId& extension_id,
                          std::string_view conversation_id,
                          const url::Origin& origin) const;
  // Removes any tabs from `paused_actuation_tabs_` that are no longer in any
  // active task's `allowed_write_tabs`.
  void PrunePausedActuationTabs();
  // Keeps `done_tab_subscriptions_` synchronized with the union of live
  // `done_tabs` across all conversations so activation and close clear `kDone`
  // consistently across Desktop normal windows, non-normal windows, and
  // Desktop Android.
  void SyncDoneTabSubscriptions();
  void OnDoneTabActivated(tabs::TabHandle tab, tabs::TabInterface* tab_ptr);
  void OnDoneTabWillDetach(tabs::TabHandle tab,
                           tabs::TabInterface* tab_ptr,
                           tabs::TabInterface::DetachReason reason);
  bool EraseAgentDoneTab(const extensions::ExtensionId& extension_id,
                         tabs::TabHandle tab);
  // Keeps `agent_done_tab_subscriptions_` synchronized with live tabs in
  // `agent_done_tabs_` so closed tabs are pruned on `kDelete`.
  void SyncAgentDoneTabSubscriptions();
  void OnAgentDoneTabWillDetach(tabs::TabHandle tab,
                                tabs::TabInterface* tab_ptr,
                                tabs::TabInterface::DetachReason reason);
  // Keeps `persisted_tab_subscriptions_` synchronized with the union of live
  // tabs in `persisted_permissions_` so closed tabs are pruned immediately.
  void SyncPersistedTabSubscriptions();
  void OnPersistedTabWillDetach(tabs::TabHandle tab,
                                tabs::TabInterface* tab_ptr,
                                tabs::TabInterface::DetachReason reason);
  using TaskKey = std::pair<extensions::ExtensionId, std::string>;
  struct OriginPolicyState {
    OriginPolicyState();
    OriginPolicyState(const OriginPolicyState&);
    OriginPolicyState& operator=(const OriginPolicyState&);
    OriginPolicyState(OriginPolicyState&&) noexcept;
    OriginPolicyState& operator=(OriginPolicyState&&) noexcept;
    ~OriginPolicyState();

    bool operator==(const OriginPolicyState&) const = default;

    bool auto_approve = false;
    base::flat_set<url::Origin> always_allowed;
    base::flat_set<url::Origin> always_disallowed;
  };

  OriginPolicyState ReadPrefOriginPolicy() const;
  std::vector<AllowedOriginEntry> ComputeTaskAllowedOriginsForPolicy(
      const extensions::ExtensionId& extension_id,
      const Agent::Conversation::Task& task,
      const OriginPolicyState& pref_policy) const;
  std::vector<url::Origin> ComputeSnapshotAllowedOrigins(
      const extensions::ExtensionId& extension_id,
      const Agent::Conversation::Task& task,
      const OriginPolicyState& pref_policy) const;
  // Prunes any newly disallowed origins from `persisted_permissions_` when
  // `prefs::kAgentsAlwaysDisallowedOrigins` changes and notifies active tasks
  // whose effective allowed origins changed.
  void OnAlwaysDisallowedOriginsChanged();
  // Compares `cached_pref_origin_policy_` against the current origin prefs
  // (`kAgentsAlwaysAllowedOrigins`, `kAgentsAlwaysDisallowedOrigins`, and
  // `kAgentsAutoApprovePermissions`) and emits `kPolicyChanged` for active
  // tasks whose effective allowed origins changed.
  void OnOriginPolicyPrefsChanged();
  // Updates `target_set` (an enterprise-policy test origin set) and posts
  // `kPolicyChanged` for active tasks whose effective allowed origins changed.
  void UpdateEnterprisePolicyOriginsForTesting(
      base::flat_set<url::Origin>* target_set,
      base::flat_set<url::Origin> origins);
#if !BUILDFLAG(IS_ANDROID)
  // Returns whether `(extension_id, conversation_id)` currently has an active
  // task.
  bool HasActiveTask(const extensions::ExtensionId& extension_id,
                     std::string_view conversation_id) const;
  // Returns whether `(extension_id, conversation_id)` holds active, unpaused,
  // exclusive write permission on `tab` (no other active task holds read or
  // write access on `tab`).
  bool HasExclusiveActiveWriteAccess(
      const extensions::ExtensionId& extension_id,
      std::string_view conversation_id,
      tabs::TabHandle tab) const;
  // Unsubscribes `tab` from `active_task_tab_subscriptions_` right before
  // `AgentHeadlessTabManager::AdoptFromTab()` detaches it so `OnActiveTaskTab-
  // WillDetach()` does not emit a spurious `kTabClosed` event.
  void OnWillAdoptTabAsHeadless(tabs::TabHandle tab);
  // Updates task permissions after `tab` is adopted from a normal tab strip
  // into headless ownership under `(extension_id, conversation_id)`.
  void OnHeadlessTabAdoptedFromTab(const extensions::ExtensionId& extension_id,
                                   std::string_view conversation_id,
                                   tabs::TabHandle tab);
  // Updates task permissions after a headless tab is promoted into a normal
  // tab (`tab`) under `(extension_id, conversation_id)`, retaining write
  // permission in the active task.
  void OnHeadlessTabPromotedToTab(const extensions::ExtensionId& extension_id,
                                  std::string_view conversation_id,
                                  tabs::TabHandle tab);
#endif  // !BUILDFLAG(IS_ANDROID)
  void NotifyTaskPermissionsChanged(const extensions::ExtensionId& extension_id,
                                    std::string_view conversation_id,
                                    TaskPermissionsChangeReason reason);
  void NotifyWriteTabPauseChanged(tabs::TabHandle tab,
                                  TaskPermissionsChangeReason reason);
  // Keeps `active_task_tab_subscriptions_` synchronized with the union of live
  // tabs in any active task's `allowed_read_tabs` or `allowed_write_tabs`.
  void SyncActiveTaskTabSubscriptions();
  void OnActiveTaskTabWillDetach(tabs::TabHandle tab,
                                 tabs::TabInterface* tab_ptr,
                                 tabs::TabInterface::DetachReason reason);

#if !BUILDFLAG(IS_ANDROID)
  class HeadlessTabObserver;
  void CancelPendingNavigationReviewsForHeadlessTab(int headless_tab_id);
#endif  // !BUILDFLAG(IS_ANDROID)
  // Shared origin-policy evaluation pipeline used by
  // `ReviewWriteableTabNavigation()` and `ReviewHeadlessTabNavigation()` after
  // each resolves its owning task(s), `has_agent_disallow`, and
  // `has_trusted_task_allow`.
  std::string ReviewResolvedTaskNavigation(
      NavigationReviewRequest request,
      bool has_agent_disallow,
      bool has_trusted_task_allow,
      base::OnceCallback<void(bool)> callback);
  bool HasActiveReviewTarget(const NavigationReviewRequest& request) const;
  class AgentCreatedTabObserver;
  struct PendingNavigationReview;

  void OnChromeNavigationPolicyDecision(const std::string& request_id,
                                        NavigationReviewDecision decision);
  void RequestNavigationPermissionBanner(const std::string& request_id);
  void ShowDefaultNavigationPermissionBannerIfPending(
      const std::string& request_id);
  base::OnceClosure ShowDefaultNavigationPermissionBanner(
      const NavigationReviewRequest& request,
      base::OnceCallback<void(bool)> callback);
  void OnNavigationPermissionBannerDecision(const std::string& request_id,
                                            bool allowed);
  void DispatchNavigationReviewToAgent(const std::string& request_id);
  void OnNavigationReviewTimedOut(const std::string& request_id);
  void CompleteNavigationReview(std::string_view request_id, bool allowed);
  void ReconcilePendingNavigationReviewsForTab(tabs::TabHandle tab);
  void ReconcilePendingNavigationReviewsForTask(
      const extensions::ExtensionId& extension_id,
      std::string_view conversation_id);
  void CancelPendingNavigationReviewsForAgent(
      const extensions::ExtensionId& extension_id);
  void CancelPendingNavigationReviewsForTask(
      const extensions::ExtensionId& extension_id,
      std::string_view conversation_id);

  void ClearAgentCreatedTab(tabs::TabHandle tab);
  void PruneAgentCreatedTabObservers();

  // Removes IDs that are no longer installed from the unpinned list pref once
  // extensions are ready.
  void PruneUnpinnedExtensionIds();

  // KeyedService:
  void Shutdown() override;

  // extensions::ExtensionRegistryObserver:
  void OnExtensionLoaded(content::BrowserContext* browser_context,
                         const extensions::Extension* extension) override;
  void OnExtensionUnloaded(content::BrowserContext* browser_context,
                           const extensions::Extension* extension,
                           extensions::UnloadedExtensionReason reason) override;
  void OnExtensionUninstalled(content::BrowserContext* browser_context,
                              const extensions::Extension* extension,
                              extensions::UninstallReason reason) override;

  const raw_ptr<content::BrowserContext> context_;
  // Sorted by extension ID.
  std::vector<Agent> agents_;
  // One permissions manager per agent in `agents_`, keyed by extension ID.
  base::flat_map<extensions::ExtensionId,
                 std::unique_ptr<AgentPermissionsManager>>
      permissions_managers_;
  // Tabs opened by each agent extension, keyed by extension ID. Cleared when
  // the tab closes or the user navigates it.
  base::flat_map<extensions::ExtensionId, base::flat_set<tabs::TabHandle>>
      agent_created_tabs_;
  // Observers pruning closed or user-navigated tabs from `agent_created_tabs_`.
  base::flat_map<tabs::TabHandle, std::unique_ptr<AgentCreatedTabObserver>>
      agent_created_tab_observers_;
  struct DoneTabSubscriptions {
    base::CallbackListSubscription did_activate;
    base::CallbackListSubscription will_detach;
  };
  // Per-tab activation and detach subscriptions for live tabs currently present
  // in any conversation's `done_tabs`.
  base::flat_map<tabs::TabHandle, DoneTabSubscriptions> done_tab_subscriptions_;
  // Agent-level tabs marked `kDone` via `SetAgentTabStates()`. Stored
  // separately from the two legacy fields because:
  // - `Agent::Conversation::Task::tab_states` holds active per-task indicators,
  //   which are pruned on permission loss and destroyed on `StopTask()`.
  // - `Agent::Conversation::done_tabs` (legacy `chrome.agent.stopTask()`) is
  //   dropped when a standalone task's conversation is erased and auto-clears
  //   on tab activation.
  // In contrast, entries here have no owning task, outlive `StopTask()`, and
  // are not auto-cleared on focus; they are cleared by the agent via
  // `SetAgentTabStates()`, on tab close, on extension unload / `Shutdown()`,
  // or when `StartTask()` / `RevokeTabFromTask()` clears the tab for parity.
  // TODO(crbug.com/593046030): Collapse `Task::tab_states`, legacy
  // `Conversation::done_tabs`, and `agent_done_tabs_` into a single per-agent
  // tab-state map once the legacy `chrome.agent` API is removed.
  base::flat_map<extensions::ExtensionId, base::flat_set<tabs::TabHandle>>
      agent_done_tabs_;
  // Per-tab detach subscriptions pruning closed tabs from `agent_done_tabs_`.
  base::flat_map<tabs::TabHandle, base::CallbackListSubscription>
      agent_done_tab_subscriptions_;
  // Per-tab detach subscriptions pruning closed tabs from active tasks and
  // emitting `OnTaskPermissionsChanged(kTabClosed)`.
  base::flat_map<tabs::TabHandle, base::CallbackListSubscription>
      active_task_tab_subscriptions_;
  struct PersistedTabGrant {
    bool allow_write = false;
    base::Time expires_at;
  };
  struct PersistedAgentPermissions {
    PersistedAgentPermissions();
    PersistedAgentPermissions(const PersistedAgentPermissions&) = delete;
    PersistedAgentPermissions& operator=(const PersistedAgentPermissions&) =
        delete;
    PersistedAgentPermissions(PersistedAgentPermissions&&) noexcept;
    PersistedAgentPermissions& operator=(PersistedAgentPermissions&&) noexcept;
    ~PersistedAgentPermissions();

    base::LRUCache<tabs::TabHandle, PersistedTabGrant> tabs;
    base::LRUCache<url::Origin, base::Time> origins;
  };
  // User-granted permissions persisted in memory per agent in bounded LRU
  // caches with sliding TTL until expiration, eviction, `Shutdown()`,
  // extension unload, or (for per-tab grants) tab close.
  base::flat_map<extensions::ExtensionId, PersistedAgentPermissions>
      persisted_permissions_;
  // Per-tab detach subscriptions pruning closed tabs from
  // `persisted_permissions_`.
  base::flat_map<tabs::TabHandle, base::CallbackListSubscription>
      persisted_tab_subscriptions_;
  // Tabs in an active task's `allowed_write_tabs` that the user has
  // temporarily taken over. Tab-scoped across all agents and pruned only when
  // no active task holds write access to the tab.
  base::flat_set<tabs::TabHandle> paused_actuation_tabs_;
  // Enterprise-policy allowed and disallowed origins.
  // TODO(crbug.com/593046030): Populate from enterprise policy once defined.
  base::flat_set<url::Origin> enterprise_policy_allowed_origins_;
  base::flat_set<url::Origin> enterprise_policy_disallowed_origins_;
  // In-flight writeable-tab navigation reviews keyed by opaque `request_id`.
  base::flat_map<std::string, std::unique_ptr<PendingNavigationReview>>
      pending_navigation_reviews_;
  uint64_t next_navigation_review_id_ = 0;
  ChromeNavigationPolicyCallback chrome_navigation_policy_callback_;
  NavigationPermissionBannerCallback navigation_permission_banner_callback_;
  NavigationReviewDispatchCallback navigation_review_dispatch_callback_;
  // Profile-scoped in-memory store for `chrome.agent.notifications`. Cleared in
  // `Shutdown()` and destroyed in `~AgentService()` so UI observers whose
  // Phase-1 `Browser` teardown is unordered with `AgentService::Shutdown()` do
  // not hold a dangling `ScopedObservation`.
  std::unique_ptr<AgentNotificationManager> notification_manager_;
#if !BUILDFLAG(IS_ANDROID)
  // Tracks the default prototype permission modal so we never stack multiple
  // browser-modal dialogs concurrently or leave one stranded after teardown.
  base::WeakPtr<views::Widget> active_permission_banner_widget_;
  // Manages agent-owned `WebContents` panes across side panels and tab strips.
  std::unique_ptr<AgentPaneManager> pane_manager_;
  // Manages task-scoped, always-muted background headless tabs.
  std::unique_ptr<AgentHeadlessTabManager> headless_tab_manager_;
  std::unique_ptr<HeadlessTabObserver> headless_tab_observer_;
#endif  // !BUILDFLAG(IS_ANDROID)
  base::ObserverList<Observer> observers_;
  // Agents that set their conversations at least once since they were added.
  // An agent's first SetConversations() call restores its existing
  // conversations, so it reports no status changes.
  absl::flat_hash_set<extensions::ExtensionId>
      agents_with_initialized_conversations_;
  base::ScopedObservation<extensions::ExtensionRegistry,
                          extensions::ExtensionRegistryObserver>
      registry_observation_{this};
  // Last-observed global origin prefs, used to emit `kPolicyChanged` only when
  // a task's effective allowed origins actually change.
  OriginPolicyState cached_pref_origin_policy_;
  PrefChangeRegistrar pref_change_registrar_;
  base::WeakPtrFactory<AgentService> weak_ptr_factory_{this};
};

}  // namespace agents

#endif  // CHROME_BROWSER_AGENTS_AGENT_SERVICE_H_
