// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/system/privacy/screen_security_controller.h"

#include "ash/constants/ash_constants.h"
#include "ash/constants/ash_features.h"
#include "ash/constants/notifier_catalogs.h"
#include "ash/public/cpp/notification_utils.h"
#include "ash/resources/vector_icons/vector_icons.h"
#include "ash/root_window_controller.h"
#include "ash/shelf/shelf.h"
#include "ash/shell.h"
#include "ash/strings/grit/ash_strings.h"
#include "ash/system/privacy/privacy_indicators_controller.h"
#include "ash/system/tray/system_tray_notifier.h"
#include "base/functional/bind.h"
#include "base/metrics/user_metrics.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/color/color_id.h"
#include "ui/message_center/message_center.h"
#include "ui/message_center/public/cpp/notification.h"
#include "ui/message_center/public/cpp/notification_delegate.h"
#include "ui/message_center/public/cpp/notification_types.h"

using message_center::MessageCenter;
using message_center::Notification;

namespace ash {

namespace {

bool IsAnyDisplayInFullscreen() {
  for (RootWindowController* controller :
       Shell::Get()->GetAllRootWindowControllers()) {
    if (!controller->is_shutting_down() && controller->IsInFullscreenMode()) {
      return true;
    }
  }
  return false;
}

void UpdateShelfVisibility() {
  for (RootWindowController* controller :
       Shell::Get()->GetAllRootWindowControllers()) {
    if (!controller->is_shutting_down() && controller->shelf()) {
      controller->shelf()->UpdateVisibilityState();
    }
  }
}

void ResetPopupForNotification(const std::string& id) {
  auto* message_center = MessageCenter::Get();
  Notification* notification = message_center->FindNotificationById(id);
  if (!notification) {
    return;
  }
  if (notification->group_child()) {
    if (Notification* parent =
            message_center->FindParentNotification(notification)) {
      message_center->ResetSinglePopup(parent->id());
      return;
    }
  }
  message_center->ResetSinglePopup(id);
}

}  // namespace

// It is possible that we are capturing and sharing screen at the same time, so
// we cannot share the notification IDs for capturing and sharing.
const char kScreenAccessNotificationId[] = "chrome://screen/access";
const char kRemotingScreenShareNotificationId[] =
    "chrome://screen/remoting-share";

ScreenSecurityController::ScreenSecurityController() {
  Shell::Get()->AddShellObserver(this);
  Shell::Get()->system_tray_notifier()->AddScreenSecurityObserver(this);
}

ScreenSecurityController::~ScreenSecurityController() {
  Shell::Get()->system_tray_notifier()->RemoveScreenSecurityObserver(this);
  Shell::Get()->RemoveShellObserver(this);
}

void ScreenSecurityController::StopAllSessions(bool is_screen_access) {
  message_center::MessageCenter::Get()->RemoveNotification(
      is_screen_access ? kScreenAccessNotificationId
                       : kRemotingScreenShareNotificationId,
      /*by_user=*/false);

  std::vector<base::OnceClosure> callbacks;
  std::swap(callbacks, is_screen_access ? screen_access_stop_callbacks_
                                        : remoting_share_stop_callbacks_);
  for (base::OnceClosure& callback : callbacks) {
    if (callback) {
      std::move(callback).Run();
    }
  }

  if (is_screen_access) {
    change_source_callback_.Reset();
    screen_access_app_name_.clear();
  }
  UpdateShelfVisibility();
}

bool ScreenSecurityController::IsScreenSharingActive() const {
  return !screen_access_stop_callbacks_.empty() ||
         !remoting_share_stop_callbacks_.empty();
}

void ScreenSecurityController::CreateNotification(
    const std::u16string& message,
    bool is_screen_access_notification) {
  message_center::RichNotificationData data;
  data.fullscreen_visibility = message_center::FullscreenVisibility::OVER_USER;
  data.buttons.emplace_back(
      l10n_util::GetStringUTF16(IDS_ASH_STATUS_TRAY_SCREEN_ACCESS_STOP));
  // Only add "Change source" button when there is one session, since there
  // isn't a good UI to distinguish between the different sessions.
  if (is_screen_access_notification && change_source_callback_ &&
      screen_access_stop_callbacks_.size() == 1) {
    data.buttons.emplace_back(l10n_util::GetStringUTF16(
        IDS_ASH_STATUS_TRAY_SCREEN_CAPTURE_CHANGE_SOURCE));
  }

  auto delegate =
      base::MakeRefCounted<message_center::HandleNotificationClickDelegate>(
          base::BindRepeating(
              [](base::WeakPtr<ScreenSecurityController> controller,
                 bool is_screen_access_notification,
                 std::optional<int> button_index) {
                if (!controller || !button_index) {
                  return;
                }

                if (*button_index == 0) {
                  controller->StopAllSessions(
                      /*is_screen_access=*/is_screen_access_notification);
                } else if (*button_index == 1) {
                  controller->ChangeSource();
                  if (is_screen_access_notification) {
                    base::RecordAction(base::UserMetricsAction(
                        "StatusArea_ScreenCapture_Change_Source"));
                  }
                } else {
                  NOTREACHED();
                }
              },
              weak_ptr_factory_.GetWeakPtr(), is_screen_access_notification));

  std::unique_ptr<Notification> notification = CreateSystemNotificationPtr(
      message_center::NOTIFICATION_TYPE_SIMPLE,
      is_screen_access_notification ? kScreenAccessNotificationId
                                    : kRemotingScreenShareNotificationId,
      l10n_util::GetStringUTF16(IDS_ASH_STATUS_TRAY_SCREEN_SHARE_TITLE),
      message, std::u16string() /* display_source */,
      message_center::NotifierId(message_center::NotifierType::SYSTEM_COMPONENT,
                                 kPrivacyIndicatorsNotifierId,
                                 NotificationCatalogName::kPrivacyIndicators),
      data, std::move(delegate),
      /*small_image=*/kPrivacyIndicatorsScreenShareIcon,
      message_center::SystemNotificationWarningLevel::NORMAL);

  notification->set_pinned(true);
  notification->set_accent_color_id(ui::kColorAshPrivacyIndicatorsBackground);
  notification->set_parent_vector_small_image(kPrivacyIndicatorsIcon);

  message_center::MessageCenter::Get()->AddNotification(
      std::move(notification));
}

void ScreenSecurityController::ChangeSource() {
  if (change_source_callback_ && screen_access_stop_callbacks_.size() == 1) {
    change_source_callback_.Run();
  }
}

void ScreenSecurityController::OnScreenAccessStart(
    base::OnceClosure stop_callback,
    const base::RepeatingClosure& source_callback,
    const std::u16string& access_app_name) {
  screen_access_stop_callbacks_.emplace_back(std::move(stop_callback));
  change_source_callback_ = source_callback;
  screen_access_app_name_ = access_app_name;
  UpdateShelfVisibility();

  // We do not want to show the screen capture notification and the chromecast
  // casting tray notification at the same time.
  //
  // This suppression technique is currently dependent on the order
  // that OnScreenCaptureStart and OnCastingSessionStartedOrStopped
  // get invoked. OnCastingSessionStartedOrStopped currently gets
  // called first.
  if (is_casting_) {
    return;
  }

  // Outside fullscreen, `VideoConferenceTray` serves as the notifier when
  // video conference controls are enabled. In fullscreen the shelf is
  // auto-hidden, so show the notification over fullscreen.
  if (features::IsVideoConferenceEnabled()) {
    if (IsAnyDisplayInFullscreen()) {
      CreateNotification(access_app_name,
                         /*is_screen_access_notification=*/true);
    }
    return;
  }

  CreateNotification(access_app_name, /*is_screen_access_notification=*/true);
  UpdatePrivacyIndicatorsScreenShareStatus(
      /*is_screen_sharing=*/true,
      /*is_remote_screen_sharing_notification=*/false);
}

void ScreenSecurityController::OnScreenAccessStop() {
  StopAllSessions(/*is_screen_access=*/true);

  // Keep the indicator visible while a remoting session is still active.
  if (features::IsVideoConferenceEnabled() ||
      !remoting_share_stop_callbacks_.empty()) {
    return;
  }

  UpdatePrivacyIndicatorsScreenShareStatus(
      /*is_screen_sharing=*/false,
      /*is_remote_screen_sharing_notification=*/false);
}

void ScreenSecurityController::OnRemotingScreenShareStart(
    base::OnceClosure stop_callback) {
  remoting_share_stop_callbacks_.emplace_back(std::move(stop_callback));
  UpdateShelfVisibility();

  CreateNotification(
      l10n_util::GetStringUTF16(IDS_ASH_STATUS_TRAY_SCREEN_SHARE_BEING_HELPED),
      /*is_screen_access_notification=*/false);
  UpdatePrivacyIndicatorsScreenShareStatus(
      /*is_screen_sharing=*/true,
      /*is_remote_screen_sharing_notification=*/true);
}

void ScreenSecurityController::OnRemotingScreenShareStop() {
  StopAllSessions(/*is_screen_access=*/false);

  // Local screen access only drives the privacy indicator when VideoConference
  // is disabled and not casting (see `OnScreenAccessStart()`).
  if (!features::IsVideoConferenceEnabled() &&
      !screen_access_stop_callbacks_.empty() && !is_casting_) {
    return;
  }

  UpdatePrivacyIndicatorsScreenShareStatus(
      /*is_screen_sharing=*/false,
      /*is_remote_screen_sharing_notification=*/true);
}

void ScreenSecurityController::OnCastingSessionStartedOrStopped(bool started) {
  is_casting_ = started;
}

void ScreenSecurityController::OnFullscreenStateChanged(
    bool is_fullscreen,
    aura::Window* container) {
  if (!screen_access_stop_callbacks_.empty() && !is_casting_) {
    if (features::IsVideoConferenceEnabled()) {
      if (IsAnyDisplayInFullscreen()) {
        if (MessageCenter::Get()->FindNotificationById(
                kScreenAccessNotificationId)) {
          ResetPopupForNotification(kScreenAccessNotificationId);
        } else {
          CreateNotification(screen_access_app_name_,
                             /*is_screen_access_notification=*/true);
        }
      } else {
        MessageCenter::Get()->RemoveNotification(kScreenAccessNotificationId,
                                                 /*by_user=*/false);
      }
    } else if (is_fullscreen) {
      ResetPopupForNotification(kScreenAccessNotificationId);
    }
  }

  if (is_fullscreen && !remoting_share_stop_callbacks_.empty()) {
    ResetPopupForNotification(kRemotingScreenShareNotificationId);
  }
}

}  // namespace ash
