// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AGENTS_AGENT_H_
#define CHROME_BROWSER_AGENTS_AGENT_H_

#include <optional>
#include <string>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/time/time.h"
#include "components/tabs/public/tab_collection.h"
#include "components/tabs/public/tab_interface.h"
#include "extensions/common/extension_id.h"
#include "ui/base/models/image_model.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace agents {

// Identifies who granted permission for an agent to navigate to an origin.
enum class OriginPermissionSource {
  // Explicitly granted by the user (for example, via a permission prompt or
  // browser settings).
  kUser,
  // Granted automatically by Chrome (for example, via auto-approve settings).
  kChrome,
  // Granted by the agent's own self-critic review.
  kAgent,
  // Granted by an enterprise policy.
  kEnterprisePolicy,
};

// An origin an agent task is allowed to navigate to together with who granted
// permission.
struct AllowedOriginEntry {
  url::Origin origin;
  OriginPermissionSource granted_by = OriginPermissionSource::kUser;

  friend bool operator==(const AllowedOriginEntry&,
                         const AllowedOriginEntry&) = default;
};

// Computed profile-wide UI state for a tab aggregated across all agents
// (returned by `AgentService::GetTabActivityState()` and
// `AgentService::GetTabIndicatorInfo()`).
enum class TabActivityState {
  // No active agent activity on the tab.
  kIdle,
  // An active agent task is reading or viewing the tab.
  kReading,
  // An active agent task is actively actuating the tab.
  kWorking,
  // An active agent task has write access to the tab, and the user has
  // temporarily taken over control.
  kPausedByUser,
  // An active agent task has write access to the tab, and the agent paused
  // actuation on it.
  kPausedByAgent,
  // An agent needs human input or attention on the tab.
  kNeedsHumanInput,
  // An agent finished working on the tab (unseen by the user).
  kDone,
};

// Resolved per-tab indicator state and owning agent metadata returned by
// `AgentService::GetTabIndicatorInfo()`.
struct TabIndicatorInfo {
  TabIndicatorInfo();
  TabIndicatorInfo(const TabIndicatorInfo&);
  TabIndicatorInfo& operator=(const TabIndicatorInfo&);
  TabIndicatorInfo(TabIndicatorInfo&&);
  TabIndicatorInfo& operator=(TabIndicatorInfo&&);
  ~TabIndicatorInfo();

  friend bool operator==(const TabIndicatorInfo&,
                         const TabIndicatorInfo&) = default;

  TabActivityState state = TabActivityState::kIdle;
  extensions::ExtensionId extension_id;
  std::u16string agent_name;
  ui::ImageModel agent_icon;
};

// Represents a single agent, backed by an extension.
struct Agent {
  // A conversation between the user and the agent.
  struct Conversation {
    enum class Status {
      // The agent is actively working.
      kOngoing,
      // The agent is blocked until the user responds.
      kNeedsHumanInput,
      // The agent completed the conversation.
      kFinished,
      // The agent stopped because of an error.
      kFailed,
    };

    // High-level browser/UI-facing permissions scoped to a conversation's
    // active task and exposed via `AgentService`. Distinct from
    // `AgentPermissionsManager`, which tracks low-level per-session WebDriver
    // BiDi ACLs keyed by navigable ID.
    struct Permissions {
      Permissions();
      Permissions(const Permissions&);
      Permissions& operator=(const Permissions&);
      Permissions(Permissions&&);
      Permissions& operator=(Permissions&&);
      ~Permissions();

      friend bool operator==(const Permissions&, const Permissions&) = default;

      bool IsEmpty() const;

      // Tabs the agent may capture screenshots from.
      base::flat_set<tabs::TabHandle> allowed_read_tabs;
      // Tabs the agent may actuate.
      base::flat_set<tabs::TabHandle> allowed_write_tabs;
      // Origins to which the agent may navigate.
      base::flat_set<url::Origin> allowed_origins;
      // Optional provenance for origins in `allowed_origins`. Entries omitted
      // here default to `OriginPermissionSource::kUser`.
      base::flat_map<url::Origin, OriginPermissionSource>
          allowed_origin_sources;
    };

    // An active task within a conversation, representing the high-level
    // browser/UI-facing task state exposed via `AgentService`. Each
    // conversation can have at most one active task; stopping it clears its
    // task-scoped permissions.
    struct Task {
      // Agent-reported per-tab activity override set via
      // `AgentService::SetTabStates()`.
      enum class TabState {
        kReading,
        kWorking,
        kPaused,
        kNeedsHumanInput,
      };

      Task();
      Task(const Task&);
      Task& operator=(const Task&);
      Task(Task&&);
      Task& operator=(Task&&);
      ~Task();

      friend bool operator==(const Task&, const Task&) = default;

      std::u16string title;
      std::u16string description;
      Permissions permissions;
      // Per-tab activity overrides set via `AgentService::SetTabStates()`.
      base::flat_map<tabs::TabHandle, TabState> tab_states;
      // Subset of `permissions.allowed_write_tabs` for which the agent has
      // temporarily unlocked Chrome's input-blocking scrim via
      // `AgentService::SetTabInputLocked()`.
      base::flat_set<tabs::TabHandle> input_unlocked_tabs;
    };

    Conversation();
    Conversation(const Conversation&);
    Conversation& operator=(const Conversation&);
    Conversation(Conversation&&);
    Conversation& operator=(Conversation&&);
    ~Conversation();

    friend bool operator==(const Conversation&, const Conversation&) = default;

    // Identifies the conversation among its agent's conversations. Chosen by
    // the agent.
    std::string id;
    // When the conversation last had activity, such as a new message.
    base::Time last_activity_time;
    std::u16string title;
    std::u16string subtitle;
    Status status = Status::kOngoing;
    // The currently active task in this conversation, if any.
    std::optional<Task> active_task;
    // Whether this completed (`kFinished`) or failed (`kFailed`) conversation
    // has not yet been seen by the user. Managed by `AgentService`.
    bool unseen = false;
    // Tabs marked as done when this conversation's task stopped, cleared when
    // the user activates or closes the tab or when a new task starts. Managed
    // by `AgentService`.
    base::flat_set<tabs::TabHandle> done_tabs;
    // Snapshot of the effective allowed origins (and their grant sources)
    // captured when this conversation's most recent task stopped via
    // `StopTask()`, cleared when a new task starts. Managed by `AgentService`.
    std::optional<std::vector<AllowedOriginEntry>> last_task_allowed_origins;
    // True for implicit task-only entries created by
    // `AgentService::StartStandaloneTask()`. Removed by `StopTask()` so
    // standalone tasks do not leave permanent `kOngoing` entries behind.
    bool is_standalone_task = false;
  };

  // An additional item shown in the agent's flyout menu.
  struct Shortcut {
    Shortcut();
    Shortcut(const Shortcut&);
    Shortcut& operator=(const Shortcut&);
    Shortcut(Shortcut&&);
    Shortcut& operator=(Shortcut&&);
    ~Shortcut();

    friend bool operator==(const Shortcut&, const Shortcut&) = default;

    // Identifies the shortcut among its agent's shortcuts. Chosen by the agent.
    std::string id;
    ui::ImageModel icon;
    std::u16string title;
  };

  // Optional toolbar/tabstrip icon badge set via
  // `chrome.agent.action.setBadge`.
  struct Badge {
    enum class Type {
      kWorking,
      kNeedsAttention,
      kDone,
      kError,
    };

    Badge();
    Badge(const Badge&);
    Badge& operator=(const Badge&);
    Badge(Badge&&) noexcept;
    Badge& operator=(Badge&&) noexcept;
    ~Badge();

    friend bool operator==(const Badge&, const Badge&) = default;

    Type type = Type::kWorking;
    // Optional positive count (>= 1; unset for `kWorking`).
    // TODO(crbug.com/593046030): Render numeric badge counts in
    // `AgentButtonBase`.
    std::optional<int> count;
    // Optional sanitized tooltip suffix (max 256 chars).
    std::u16string tooltip;
  };

  // Highest-priority status across an agent's conversations, used to drive
  // toolbar iconography and notifications.
  enum class Status {
    // No unseen failed conversations, active work, pending user input, or
    // unseen completed requests.
    kIdle,
    // At least one completed conversation has not yet been seen by the user.
    kUnseenCompleted,
    // At least one conversation is actively working.
    kOngoing,
    // At least one conversation is blocked waiting for user input.
    kNeedsHumanInput,
    // At least one failed conversation has not yet been seen by the user.
    kFailed,
  };

  // Returns the placeholder icon used while an agent's extension icon is
  // loading, or when the extension declares none.
  static ui::ImageModel GetPlaceholderIcon();

  explicit Agent(extensions::ExtensionId extension_id);
  Agent(const Agent&);
  Agent& operator=(const Agent&);
  Agent(Agent&&);
  Agent& operator=(Agent&&);
  ~Agent();

  // Returns the highest-priority status across `conversations` and `badge`:
  // Chrome's active-actuation indicator and non-idle conversation states take
  // precedence over `badge`.
  Status GetStatus() const;

  // Returns `badge->tooltip` only when `badge` is driving the button's status
  // (i.e. Chrome's active-actuation indicator and conversations are idle).
  // Returns an empty string otherwise so partner tooltips cannot override
  // Chrome-owned working/attention labels.
  std::u16string GetEffectiveBadgeTooltip() const;

  extensions::ExtensionId extension_id;
  ui::ImageModel icon = GetPlaceholderIcon();
  std::u16string title;
  // The agent's homepage URL derived from its manifest (if any). Panes can show
  // any page on its origin.
  GURL website_url;
  // Effective extension flyout URL initialized from `agent.default_flyout` and
  // overridable at runtime via `chrome.agent.action.setFlyout()`. Empty when
  // no partner flyout page is configured.
  GURL flyout_url;
  // True when the agent explicitly disabled its flyout via
  // `chrome.agent.action.setFlyout("")` so toolbar clicks fire
  // `chrome.agent.action.onEntryPointAction({type: "click"})` instead of
  // opening a flyout.
  bool flyout_disabled = false;
  // Optional partner-controlled badge set via `chrome.agent.action.setBadge()`.
  std::optional<Badge> badge;
  std::vector<Conversation> conversations;
  std::vector<Shortcut> shortcuts;
  // Tab groups created by this agent via `chrome.tabs.group()`. Managed by
  // `AgentService` so tab-strip UI can render the agent's icon and styling.
  base::flat_set<tabs::TabCollectionHandle> tab_group_handles;
};

}  // namespace agents

#endif  // CHROME_BROWSER_AGENTS_AGENT_H_
