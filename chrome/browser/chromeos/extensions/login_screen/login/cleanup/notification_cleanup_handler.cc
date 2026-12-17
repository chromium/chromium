// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/chromeos/extensions/login_screen/login/cleanup/notification_cleanup_handler.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "components/account_id/account_id.h"
#include "ui/message_center/message_center.h"
#include "ui/message_center/public/cpp/notification.h"
#include "ui/message_center/public/cpp/notifier_id.h"

namespace chromeos {

NotificationCleanupHandler::NotificationCleanupHandler() = default;

NotificationCleanupHandler::~NotificationCleanupHandler() = default;

void NotificationCleanupHandler::Cleanup(const AccountId& account_id,
                                         CleanupHandlerCallback callback) {
  auto* message_center = message_center::MessageCenter::Get();
  if (!message_center) {
    std::move(callback).Run("MessageCenter is not initialized");
    return;
  }

  const std::string& profile_id = account_id.GetUserEmail();
  if (profile_id.empty()) {
    std::move(callback).Run(std::nullopt);
    return;
  }

  // Collect matching notification IDs before removing any notification because
  // `RemoveNotification()` destroys notifications and may trigger observers
  // (e.g., grouped notifications) that remove other notifications reentrantly.
  // Use `GetNotifications()` rather than `GetVisibleNotifications()` because
  // cleanup typically runs while the screen is locked and
  // `SessionStateNotificationBlocker` hides session notifications.
  std::vector<std::string> notification_ids_to_remove;
  for (const message_center::Notification* notification :
       message_center->GetNotifications()) {
    if (notification->notifier_id().profile_id == profile_id) {
      notification_ids_to_remove.push_back(notification->id());
    }
  }

  for (const std::string& id : notification_ids_to_remove) {
    message_center->RemoveNotification(id, /*by_user=*/false);
  }

  std::move(callback).Run(std::nullopt);
}

}  // namespace chromeos
