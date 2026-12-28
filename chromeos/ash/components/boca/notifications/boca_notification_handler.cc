// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/ash/components/boca/notifications/boca_notification_handler.h"

#include "ash/constants/ash_constants.h"
#include "ash/public/cpp/notification_utils.h"
#include "ash/resources/vector_icons/vector_icons.h"
#include "base/i18n/char_iterator.h"
#include "base/i18n/rtl.h"
#include "base/strings/utf_string_conversions.h"
#include "chromeos/ash/components/boca/boca_app_client.h"
#include "chromeos/ash/components/boca/boca_session_util.h"
#include "chromeos/resources/grit/chromeos_strings.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/message_center/public/cpp/notification.h"
#include "ui/message_center/public/cpp/notification_types.h"

namespace ash::boca {

namespace {
std::unique_ptr<message_center::Notification> CreateBaseNotificationForMessage(
    std::string notification_id,
    std::u16string message,
    bool has_button) {
  message_center::RichNotificationData optional_fields;
  optional_fields.pinned = true;
  if (has_button) {
    optional_fields.buttons.emplace_back(
        l10n_util::GetStringUTF16(IDS_BOCA_CONNECTED_TO_CLASS_BUTTON_TEXT));
  }
  return CreateSystemNotificationPtr(
      message_center::NotificationType::NOTIFICATION_TYPE_SIMPLE,
      notification_id,
      /*title=*/l10n_util::GetStringUTF16(IDS_BOCA_NOTIFICATION_TITLE), message,
      /*display_source=*/std::u16string(),
      message_center::NotifierId(
          message_center::NotifierType::SYSTEM_COMPONENT,
          BocaNotificationHandler::kSessionNotificationId,
          NotificationCatalogName::kPrivacyIndicators),
      optional_fields,
      base::MakeRefCounted<message_center::HandleNotificationClickDelegate>(
          base::BindRepeating([](std::optional<int> button_index) {
            if (!button_index) {
              return;
            }
            BocaAppClient::Get()->LaunchApp();
          })),
      kSecurityIcon, message_center::SystemNotificationWarningLevel::NORMAL);
}

// Returns `receiver_name` cut to at most
// `BocaNotificationHandler::kMaxNotificationReceiverNameLength` code points,
// ending in an ellipsis if it is longer.
std::u16string ShortenReceiverName(const std::u16string& receiver_name) {
  constexpr size_t kMaxLength =
      BocaNotificationHandler::kMaxNotificationReceiverNameLength;
  base::i18n::UTF16CharIterator iter(receiver_name);
  size_t cut_pos = 0;
  for (size_t code_points = 0; !iter.end(); ++code_points) {
    if (code_points == kMaxLength - 1) {
      cut_pos = iter.array_pos();
    } else if (code_points == kMaxLength) {
      return receiver_name.substr(0, cut_pos) + u"\u2026";
    }
    iter.Advance();
  }
  return receiver_name;
}
}  // namespace

void BocaNotificationHandler::HandleSessionStartedNotification(
    message_center::MessageCenter* message_center) {
  if (!message_center) {
    return;
  }
  if (message_center->FindNotificationById(kSessionNotificationId)) {
    return;
  }
  message_center->AddNotification(CreateBaseNotificationForMessage(
      kSessionNotificationId,
      l10n_util::GetStringUTF16(
          IDS_BOCA_CONNECTED_TO_CLASS_NOTIFICATION_MESSAGE),
      /*has_button=*/true));
}

void BocaNotificationHandler::HandleSessionEndedNotification(
    message_center::MessageCenter* message_center) {
  if (!message_center) {
    return;
  }
  message_center->RemoveNotification(kSessionNotificationId,
                                     /*by_user=*/false);
  // Remove session caption notification when session ended.
  if (!is_local_caption_enabled_) {
    message_center->RemoveNotification(kCaptionNotificationId,
                                       /*by_user=*/false);
  }
}

void BocaNotificationHandler::HandleCaptionNotification(
    message_center::MessageCenter* message_center,
    bool is_local_caption_enabled,
    bool is_session_caption_enabled) {
  is_local_caption_enabled_ = is_local_caption_enabled;
  if (!message_center) {
    return;
  }
  auto* notification =
      message_center->FindNotificationById(kCaptionNotificationId);

  if (is_local_caption_enabled || is_session_caption_enabled) {
    if (notification) {
      return;
    }
    message_center->AddNotification(CreateBaseNotificationForMessage(
        kCaptionNotificationId,
        l10n_util::GetStringUTF16(
            IDS_BOCA_MICROPHONE_IN_USE_NOTIFICATION_MESSAGE),
        /*has_button=*/true));
  } else {
    message_center->RemoveNotification(kCaptionNotificationId,
                                       /*by_user=*/false);
  }
}

void BocaNotificationHandler::HandleScreenShareStartedNotification(
    message_center::MessageCenter* message_center,
    std::string receiver_name) {
  if (!message_center) {
    return;
  }

  const std::string sanitized_receiver_name =
      SanitizeReceiverName(receiver_name);
  std::u16string receiver_name_utf16;
  if (sanitized_receiver_name.empty()) {
    receiver_name_utf16 = l10n_util::GetStringUTF16(IDS_BOCA_UNKNOWN_RECEIVER);
  } else {
    receiver_name_utf16 =
        ShortenReceiverName(base::UTF8ToUTF16(sanitized_receiver_name));
    base::i18n::AdjustStringForLocaleDirection(&receiver_name_utf16);
  }

  if (message_center->FindNotificationById(kScreenShareNotificationId)) {
    message_center->UpdateNotification(
        kScreenShareNotificationId,
        CreateBaseNotificationForMessage(
            kScreenShareNotificationId,
            l10n_util::GetStringFUTF16(
                IDS_BOCA_SHARE_SCREEN_NOTIFICATION_MESSAGE,
                receiver_name_utf16),
            /*has_button=*/false));
    return;
  }

  message_center->AddNotification(CreateBaseNotificationForMessage(
      kScreenShareNotificationId,
      l10n_util::GetStringFUTF16(IDS_BOCA_SHARE_SCREEN_NOTIFICATION_MESSAGE,
                                 receiver_name_utf16),
      /*has_button=*/false));
}

void BocaNotificationHandler::HandleScreenShareEndedNotification(
    message_center::MessageCenter* message_center) {
  if (!message_center) {
    return;
  }

  if (!message_center->FindNotificationById(kScreenShareNotificationId)) {
    return;
  }
  message_center->RemoveNotification(kScreenShareNotificationId,
                                     /*by_user=*/false);
}
}  // namespace ash::boca
