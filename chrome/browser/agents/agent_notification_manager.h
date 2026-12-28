// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AGENTS_AGENT_NOTIFICATION_MANAGER_H_
#define CHROME_BROWSER_AGENTS_AGENT_NOTIFICATION_MANAGER_H_

#include <optional>
#include <string>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "extensions/common/extension_id.h"

namespace agents {

// Semantic indicator type for agent notifications, matching
// `chrome.agent.action.IndicatorType`.
enum class AgentNotificationIndicatorType {
  kWorking,
  kNeedsAttention,
  kDone,
  kError,
};

// Payload delivered by an agent via `chrome.agent.notifications.deliver()`.
struct AgentNotificationContent {
  AgentNotificationContent();
  AgentNotificationContent(const AgentNotificationContent&);
  AgentNotificationContent& operator=(const AgentNotificationContent&);
  AgentNotificationContent(AgentNotificationContent&&) noexcept;
  AgentNotificationContent& operator=(AgentNotificationContent&&) noexcept;
  ~AgentNotificationContent();

  // Optional caller-chosen ID used to upsert an existing notification in place.
  // When `std::nullopt`, Chrome mints a unique ID; an explicit empty string is
  // rejected by `Deliver()`.
  std::optional<std::string> id;
  std::u16string title;
  std::u16string body;
  std::optional<AgentNotificationIndicatorType> type;
};

// In-memory record of an active delivered notification for an agent.
struct AgentDeliveredNotification {
  AgentDeliveredNotification();
  AgentDeliveredNotification(const AgentDeliveredNotification&);
  AgentDeliveredNotification& operator=(const AgentDeliveredNotification&);
  AgentDeliveredNotification(AgentDeliveredNotification&&) noexcept;
  AgentDeliveredNotification& operator=(AgentDeliveredNotification&&) noexcept;
  ~AgentDeliveredNotification();

  std::string id;
  base::Time timestamp;
  AgentNotificationContent content;
};

// Profile-scoped in-memory store for `chrome.agent.notifications`.
//
// Notifications are keyed by owning agent extension ID, do not persist across
// browser restarts, and are cleared when the owning agent unloads.
class AgentNotificationManager {
 public:
  // Pure observation interface for delivered notification mutations.
  // Notifications are posted asynchronously on the caller's sequence so
  // observers can safely re-enter `AgentNotificationManager`, and pending
  // notifications are cancelled by `ClearAll()` or destruction.
  class Observer : public base::CheckedObserver {
   public:
    // Called whenever the set or contents of delivered notifications changes
    // for `extension_id`.
    virtual void OnNotificationsChanged(
        const extensions::ExtensionId& extension_id) {}

    // Called when a notification is clicked by the user.
    virtual void OnNotificationClicked(
        const extensions::ExtensionId& extension_id,
        const std::string& notification_id) {}

    // Called when a notification is dismissed by the user.
    virtual void OnNotificationDismissed(
        const extensions::ExtensionId& extension_id,
        const std::string& notification_id) {}
  };

  // Callback returning whether `extension_id` is currently a registered agent.
  using AgentLookup =
      base::RepeatingCallback<bool(const extensions::ExtensionId&)>;

  explicit AgentNotificationManager(AgentLookup agent_lookup);
  AgentNotificationManager(const AgentNotificationManager&) = delete;
  AgentNotificationManager& operator=(const AgentNotificationManager&) = delete;
  ~AgentNotificationManager();

  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

  // Delivers or replaces a notification for `extension_id`. Returns the
  // assigned notification ID on success, or an error message if `extension_id`
  // is empty or unregistered, `content` fails structural validation (empty
  // title or explicit empty `id`), or inserting a new notification would exceed
  // the per-agent active limit.
  //
  // Caller precondition (enforced in the extension API layer, matching
  // `AgentService`): `content.title` and `content.body` are already sanitized
  // (256-character cap, control-character stripping, and bidi termination via
  // `EnsureTerminatedDirectionalFormatting()`, which may expand UTF-16 code
  // unit length beyond 256).
  base::expected<std::string, std::string> Deliver(
      const extensions::ExtensionId& extension_id,
      AgentNotificationContent content);

  // Returns all currently delivered notifications for `extension_id` in
  // delivery order.
  std::vector<AgentDeliveredNotification> GetDelivered(
      const extensions::ExtensionId& extension_id) const;

  // Removes the specified notification IDs for `extension_id` (matching
  // `chrome.agent.notifications.removeDelivered(ids)`). Returns true if any
  // notification was removed.
  bool RemoveDelivered(const extensions::ExtensionId& extension_id,
                       const std::vector<std::string>& ids);

  // Removes all delivered notifications for `extension_id` (matching
  // `chrome.agent.notifications.removeDelivered()` with omitted `ids`),
  // without invalidating queued click/dismiss callbacks for a live extension.
  // Returns true if any notification was removed.
  bool RemoveAllDelivered(const extensions::ExtensionId& extension_id);

  // Records that the user clicked `notification_id` for `extension_id`,
  // asynchronously notifying `OnNotificationClicked` without removing the
  // notification. Returns true if the notification existed.
  bool ClickNotification(const extensions::ExtensionId& extension_id,
                         const std::string& notification_id);

  // Dismisses a single notification for `extension_id`, asynchronously
  // notifying `OnNotificationDismissed` and `OnNotificationsChanged`. Returns
  // true if the notification existed.
  bool DismissNotification(const extensions::ExtensionId& extension_id,
                           const std::string& notification_id);

  // Clears all delivered notifications across all agents and cancels any
  // pending asynchronous observer callbacks (for shutdown).
  void ClearAll();

 private:
  void PostNotificationsChanged(extensions::ExtensionId extension_id);
  void PostNotificationClicked(extensions::ExtensionId extension_id,
                               std::string notification_id);
  void PostNotificationDismissed(extensions::ExtensionId extension_id,
                                 std::string notification_id);
  void NotifyNotificationsChanged(const extensions::ExtensionId& extension_id);
  void NotifyNotificationClicked(const extensions::ExtensionId& extension_id,
                                 const std::string& notification_id);
  void NotifyNotificationDismissed(const extensions::ExtensionId& extension_id,
                                   const std::string& notification_id);

  AgentLookup agent_lookup_;
  base::flat_map<extensions::ExtensionId,
                 std::vector<AgentDeliveredNotification>>
      notifications_;
  base::ObserverList<Observer> observers_;
  base::WeakPtrFactory<AgentNotificationManager> weak_ptr_factory_{this};
};

}  // namespace agents

#endif  // CHROME_BROWSER_AGENTS_AGENT_NOTIFICATION_MANAGER_H_
