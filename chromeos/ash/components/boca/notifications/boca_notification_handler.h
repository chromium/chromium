// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROMEOS_ASH_COMPONENTS_BOCA_NOTIFICATIONS_BOCA_NOTIFICATION_HANDLER_H_
#define CHROMEOS_ASH_COMPONENTS_BOCA_NOTIFICATIONS_BOCA_NOTIFICATION_HANDLER_H_

#include <cstddef>

#include "ui/message_center/message_center.h"

namespace ash::boca {
// Handles Class hub notifications.
class BocaNotificationHandler {
 public:
  inline static constexpr char kSessionNotificationId[] = "class-tools-session";
  inline static constexpr char kCaptionNotificationId[] = "class-tools-caption";
  inline static constexpr char kScreenShareNotificationId[] =
      "class-tools-screen-share";
  // Maximum number of code points of the receiver name shown in the screen
  // share notification. The notification shows two lines, and some locales put
  // the name before the text saying that the screen is being shared, so a
  // longer name could push that text out of view.
  inline static constexpr size_t kMaxNotificationReceiverNameLength = 24;

  // Handle session started notification.
  void HandleSessionStartedNotification(
      message_center::MessageCenter* message_center);
  // Handle session ended notification.
  void HandleSessionEndedNotification(
      message_center::MessageCenter* message_center);
  // Handle caption notification.
  void HandleCaptionNotification(message_center::MessageCenter* message_center,
                                 bool is_local_caption_enabled,
                                 bool is_session_caption_enabled);
  // Handle screen share started notification.
  void HandleScreenShareStartedNotification(
      message_center::MessageCenter* message_center,
      std::string receiver_name);
  // Handle screen share ended notification.
  void HandleScreenShareEndedNotification(
      message_center::MessageCenter* message_center);

 private:
  bool is_local_caption_enabled_ = false;
};
}  // namespace ash::boca

#endif  // CHROMEOS_ASH_COMPONENTS_BOCA_NOTIFICATIONS_BOCA_NOTIFICATION_HANDLER_H_
