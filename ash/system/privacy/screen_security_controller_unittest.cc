// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/system/privacy/screen_security_controller.h"

#include <string>

#include "ash/constants/ash_constants.h"
#include "ash/constants/ash_features.h"
#include "ash/constants/notifier_catalogs.h"
#include "ash/public/cpp/notification_utils.h"
#include "ash/public/cpp/shelf_types.h"
#include "ash/resources/vector_icons/vector_icons.h"
#include "ash/root_window_controller.h"
#include "ash/shelf/shelf.h"
#include "ash/shell.h"
#include "ash/system/notification_center/notification_center_tray.h"
#include "ash/system/privacy/privacy_indicators_tray_item_view.h"
#include "ash/system/status_area_widget.h"
#include "ash/system/system_notification_controller.h"
#include "ash/system/tray/system_tray_notifier.h"
#include "ash/system/unified/unified_system_tray.h"
#include "ash/test/ash_test_base.h"
#include "ash/wm/window_state.h"
#include "ash/wm/wm_event.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/test/scoped_feature_list.h"
#include "ui/aura/window.h"
#include "ui/color/color_id.h"
#include "ui/message_center/message_center.h"
#include "ui/message_center/public/cpp/notification.h"
#include "ui/message_center/public/cpp/notification_types.h"
#include "ui/message_center/public/cpp/notifier_id.h"

namespace ash {

namespace {

message_center::Notification* FindNotification(const std::string& id) {
  return message_center::MessageCenter::Get()->FindVisibleNotificationById(id);
}

// Check the visibility of privacy indicators in all displays.
void ExpectPrivacyIndicatorsVisible(bool visible) {
  for (ash::RootWindowController* root_window_controller :
       ash::Shell::Get()->GetAllRootWindowControllers()) {
    auto* privacy_indicators_view =
        root_window_controller->GetStatusAreaWidget()
            ->notification_center_tray()
            ->privacy_indicators_view();

    EXPECT_EQ(privacy_indicators_view->GetVisible(), visible);
  }
}

}  // namespace

class ScreenSecurityControllerTest : public AshTestBase {
 public:
  ScreenSecurityControllerTest() = default;
  ScreenSecurityControllerTest(const ScreenSecurityControllerTest&) = delete;
  ScreenSecurityControllerTest& operator=(const ScreenSecurityControllerTest&) =
      delete;
  ~ScreenSecurityControllerTest() override = default;

  // AppAccessNotifierBaseTest:
  void SetUp() override {
    // This class is used only when video conference feature is not available.
    scoped_feature_list_.InitAndDisableFeature(
        features::kFeatureManagementVideoConference);
    AshTestBase::SetUp();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Tests that `StopAllSessions()` is working properly with both params.
TEST_F(ScreenSecurityControllerTest, StopAllSessions) {
  bool stop_callback_called = false;

  auto stop_callback = base::BindRepeating(
      [](bool* stop_callback_called) { *stop_callback_called = true; },
      base::Unretained(&stop_callback_called));
  Shell::Get()->system_tray_notifier()->NotifyScreenAccessStart(
      stop_callback, base::RepeatingClosure(), std::u16string());

  Shell::Get()
      ->system_notification_controller()
      ->screen_security_controller()
      ->StopAllSessions(/*is_screen_access=*/true);
  EXPECT_TRUE(stop_callback_called);

  stop_callback_called = false;
  Shell::Get()->system_tray_notifier()->NotifyRemotingScreenShareStart(
      stop_callback);

  Shell::Get()
      ->system_notification_controller()
      ->screen_security_controller()
      ->StopAllSessions(/*is_screen_access=*/false);
  EXPECT_TRUE(stop_callback_called);
}

// Tests that `StopAllSessions()` still runs the stop callbacks when
// VideoConference is enabled, even though the notification is suppressed.
TEST_F(ScreenSecurityControllerTest,
       StopAllSessionsWithVideoConferenceEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kFeatureManagementVideoConference);

  bool stop_callback_called = false;
  auto stop_callback = base::BindRepeating(
      [](bool* stop_callback_called) { *stop_callback_called = true; },
      base::Unretained(&stop_callback_called));

  Shell::Get()->system_tray_notifier()->NotifyScreenAccessStart(
      stop_callback, base::RepeatingClosure(), std::u16string());

  // Notification should be suppressed.
  EXPECT_FALSE(FindNotification(kScreenAccessNotificationId));

  // The stop callback should still be called.
  Shell::Get()->system_tray_notifier()->NotifyScreenAccessStop();
  EXPECT_TRUE(stop_callback_called);
}

TEST_F(ScreenSecurityControllerTest, ShowScreenCaptureNotification) {
  Shell::Get()->system_tray_notifier()->NotifyScreenAccessStart(
      base::DoNothing(), base::RepeatingClosure(), std::u16string());
  EXPECT_TRUE(FindNotification(kScreenAccessNotificationId));

  Shell::Get()->system_tray_notifier()->NotifyScreenAccessStop();

  EXPECT_FALSE(FindNotification(kScreenAccessNotificationId));
}

TEST_F(ScreenSecurityControllerTest, ShowScreenShareNotification) {
  Shell::Get()->system_tray_notifier()->NotifyRemotingScreenShareStart(
      base::DoNothing());

  EXPECT_TRUE(FindNotification(kRemotingScreenShareNotificationId));

  Shell::Get()->system_tray_notifier()->NotifyRemotingScreenShareStop();

  EXPECT_FALSE(FindNotification(kRemotingScreenShareNotificationId));
}

// Tests that `NotifyRemotingScreenShareStop()` does not crash if called with no
// notification with VideoConference enabled and disabled.
TEST_F(ScreenSecurityControllerTest, NotifyScreenShareStopNoNotification) {
  Shell::Get()->system_tray_notifier()->NotifyRemotingScreenShareStop();

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kFeatureManagementVideoConference);
  Shell::Get()->system_tray_notifier()->NotifyRemotingScreenShareStop();
}

// Tests that remoting screen share notification is shown even if video
// conference feature is enabled. This notification is not handled by the video
// conference widget. For more info: (b:406034639).
TEST_F(
    ScreenSecurityControllerTest,
    RemotingScreenShareNotificationIsShownEvenIfVideoConferenceFeatureIsEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kFeatureManagementVideoConference);

  Shell::Get()->system_tray_notifier()->NotifyRemotingScreenShareStart(
      base::DoNothing());

  EXPECT_TRUE(FindNotification(kRemotingScreenShareNotificationId));
}

// Tests that calling `NotifyScreenAccessStop()` does not crash if called with
// no notification with VideoConference enabled and disabled.
TEST_F(ScreenSecurityControllerTest, NotifyScreenCaptureStopNoNotification) {
  Shell::Get()->system_tray_notifier()->NotifyScreenAccessStop();

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kFeatureManagementVideoConference);
  Shell::Get()->system_tray_notifier()->NotifyScreenAccessStop();
}

// Tests that screen capture notifications do not show with video conference
// enabled.
TEST_F(ScreenSecurityControllerTest,
       ScreenCaptureShowsNotificationWithVideoConference) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kFeatureManagementVideoConference);

  Shell::Get()->system_tray_notifier()->NotifyScreenAccessStart(
      base::DoNothing(), base::RepeatingClosure(), std::u16string());

  EXPECT_FALSE(FindNotification(kScreenAccessNotificationId));
}

TEST_F(ScreenSecurityControllerTest,
       DoNotShowScreenCaptureNotificationWhenCasting) {
  Shell::Get()->OnCastingSessionStartedOrStopped(true /* started */);
  Shell::Get()->system_tray_notifier()->NotifyScreenAccessStart(
      base::DoNothing(), base::RepeatingClosure(), std::u16string());
  EXPECT_FALSE(FindNotification(kScreenAccessNotificationId));

  Shell::Get()->system_tray_notifier()->NotifyScreenAccessStop();
  Shell::Get()->OnCastingSessionStartedOrStopped(false /* started */);
  EXPECT_FALSE(FindNotification(kScreenAccessNotificationId));
}

// Tests that the screen share notification is created with proper metadata when
// the `SystemTrayNotifier` notifies observers of screen share start.
TEST_F(ScreenSecurityControllerTest, ScreenShareNotification) {
  Shell::Get()->system_tray_notifier()->NotifyRemotingScreenShareStart(
      base::DoNothing());

  auto* notification = FindNotification(kRemotingScreenShareNotificationId);
  EXPECT_TRUE(notification);

  // Notification should have the correct notifier id so that it will be grouped
  // with other privacy indicators notification.
  EXPECT_EQ(kPrivacyIndicatorsNotifierId, notification->notifier_id().id);

  EXPECT_EQ(ui::kColorAshPrivacyIndicatorsBackground,
            notification->accent_color_id());
}

TEST_F(ScreenSecurityControllerTest, ScreenShareTrayItemIndicator) {
  // Make sure the indicator shows up on multiple displays.
  UpdateDisplay("400x300,400x300,400x300,400x300");

  ExpectPrivacyIndicatorsVisible(/*visible=*/false);

  Shell::Get()->system_tray_notifier()->NotifyScreenAccessStart(
      base::DoNothing(), base::DoNothing(), std::u16string());
  ExpectPrivacyIndicatorsVisible(/*visible=*/true);

  Shell::Get()->system_tray_notifier()->NotifyScreenAccessStop();
  ExpectPrivacyIndicatorsVisible(/*visible=*/false);
}

// Tests that the privacy indicator shows up on multiple displays, if they
// displays exist before screen share starts.
TEST_F(ScreenSecurityControllerTest, RemotingScreenShareTrayItemIndicator) {
  // Make sure the indicator shows up on multiple displays.
  UpdateDisplay("400x300,400x300,400x300,400x300");

  ExpectPrivacyIndicatorsVisible(/*visible=*/false);

  Shell::Get()->system_tray_notifier()->NotifyRemotingScreenShareStart(
      base::DoNothing());
  ExpectPrivacyIndicatorsVisible(/*visible=*/true);

  Shell::Get()->system_tray_notifier()->NotifyRemotingScreenShareStop();
  ExpectPrivacyIndicatorsVisible(/*visible=*/false);
}

TEST_F(ScreenSecurityControllerTest,
       OverlappingSessionsKeepPrivacyIndicatorVisible) {
  UpdateDisplay("400x300,400x300");
  auto* notifier = Shell::Get()->system_tray_notifier();

  // Stopping local screen access must not hide the indicator while remoting is
  // still active.
  notifier->NotifyRemotingScreenShareStart(base::DoNothing());
  notifier->NotifyScreenAccessStart(base::DoNothing(), base::DoNothing(),
                                    std::u16string());
  ExpectPrivacyIndicatorsVisible(/*visible=*/true);

  notifier->NotifyScreenAccessStop();
  ExpectPrivacyIndicatorsVisible(/*visible=*/true);

  notifier->NotifyRemotingScreenShareStop();
  ExpectPrivacyIndicatorsVisible(/*visible=*/false);

  // Stopping remoting must not hide the indicator while local screen access is
  // still active.
  notifier->NotifyScreenAccessStart(base::DoNothing(), base::DoNothing(),
                                    std::u16string());
  notifier->NotifyRemotingScreenShareStart(base::DoNothing());
  ExpectPrivacyIndicatorsVisible(/*visible=*/true);

  notifier->NotifyRemotingScreenShareStop();
  ExpectPrivacyIndicatorsVisible(/*visible=*/true);

  notifier->NotifyScreenAccessStop();
  ExpectPrivacyIndicatorsVisible(/*visible=*/false);
}

TEST_F(ScreenSecurityControllerTest,
       RemotingStopClearsIndicatorWhenVideoConferenceEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kFeatureManagementVideoConference);

  auto* notifier = Shell::Get()->system_tray_notifier();
  notifier->NotifyScreenAccessStart(base::DoNothing(), base::DoNothing(),
                                    std::u16string());
  notifier->NotifyRemotingScreenShareStart(base::DoNothing());
  ExpectPrivacyIndicatorsVisible(/*visible=*/true);

  // When VideoConference is enabled, local screen access uses
  // `VideoConferenceTray` rather than `PrivacyIndicatorsTrayItemView`, so
  // stopping remoting clears the privacy indicator.
  notifier->NotifyRemotingScreenShareStop();
  ExpectPrivacyIndicatorsVisible(/*visible=*/false);

  notifier->NotifyScreenAccessStop();
}

TEST_F(ScreenSecurityControllerTest, RemotingStopClearsIndicatorWhenCasting) {
  auto* shell = Shell::Get();
  auto* notifier = shell->system_tray_notifier();
  shell->OnCastingSessionStartedOrStopped(/*started=*/true);
  notifier->NotifyScreenAccessStart(base::DoNothing(), base::DoNothing(),
                                    std::u16string());
  notifier->NotifyRemotingScreenShareStart(base::DoNothing());
  ExpectPrivacyIndicatorsVisible(/*visible=*/true);

  // Casting sessions do not drive `PrivacyIndicatorsTrayItemView`, so stopping
  // remoting clears the privacy indicator.
  notifier->NotifyRemotingScreenShareStop();
  ExpectPrivacyIndicatorsVisible(/*visible=*/false);

  notifier->NotifyScreenAccessStop();
  shell->OnCastingSessionStartedOrStopped(/*started=*/false);
}

TEST_F(ScreenSecurityControllerTest,
       ScreenCaptureNotificationAndShelfInFullscreen) {
  std::unique_ptr<aura::Window> window = CreateToplevelTestWindow();
  const WMEvent toggle_fullscreen(WM_EVENT_TOGGLE_FULLSCREEN);
  WindowState::Get(window.get())->OnWMEvent(&toggle_fullscreen);
  ASSERT_TRUE(WindowState::Get(window.get())->IsFullscreen());
  EXPECT_EQ(SHELF_HIDDEN, GetPrimaryShelf()->GetVisibilityState());

  Shell::Get()->system_tray_notifier()->NotifyScreenAccessStart(
      base::DoNothing(), base::RepeatingClosure(), u"Test App");
  auto* message_center = message_center::MessageCenter::Get();
  message_center::Notification* notification =
      FindNotification(kScreenAccessNotificationId);
  ASSERT_TRUE(notification);
  EXPECT_EQ(message_center::FullscreenVisibility::OVER_USER,
            notification->fullscreen_visibility());
  EXPECT_TRUE(
      message_center->FindPopupNotificationById(kScreenAccessNotificationId));
  EXPECT_EQ(SHELF_AUTO_HIDE, GetPrimaryShelf()->GetVisibilityState());

  // Re-entering fullscreen after the initial popup has been dismissed re-shows
  // the screen access notification popup.
  message_center->MarkSinglePopupAsShown(kScreenAccessNotificationId,
                                         /*mark_notification_as_read=*/false);
  EXPECT_FALSE(
      message_center->FindPopupNotificationById(kScreenAccessNotificationId));
  WindowState::Get(window.get())->OnWMEvent(&toggle_fullscreen);
  ASSERT_FALSE(WindowState::Get(window.get())->IsFullscreen());
  WindowState::Get(window.get())->OnWMEvent(&toggle_fullscreen);
  ASSERT_TRUE(WindowState::Get(window.get())->IsFullscreen());
  EXPECT_TRUE(
      message_center->FindPopupNotificationById(kScreenAccessNotificationId));

  // Stopping screen access removes the notification and hides the shelf again
  // while the window remains fullscreen.
  Shell::Get()->system_tray_notifier()->NotifyScreenAccessStop();
  EXPECT_FALSE(FindNotification(kScreenAccessNotificationId));
  EXPECT_EQ(SHELF_HIDDEN, GetPrimaryShelf()->GetVisibilityState());
}

TEST_F(ScreenSecurityControllerTest,
       ScreenCaptureNotificationInFullscreenWithVideoConferenceEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kFeatureManagementVideoConference);

  std::unique_ptr<aura::Window> window = CreateToplevelTestWindow();
  const WMEvent toggle_fullscreen(WM_EVENT_TOGGLE_FULLSCREEN);

  Shell::Get()->system_tray_notifier()->NotifyScreenAccessStart(
      base::DoNothing(), base::RepeatingClosure(), u"Test App");
  EXPECT_FALSE(FindNotification(kScreenAccessNotificationId));

  // Entering fullscreen creates the notification over fullscreen and keeps the
  // shelf auto-hidden instead of hidden.
  WindowState::Get(window.get())->OnWMEvent(&toggle_fullscreen);
  ASSERT_TRUE(WindowState::Get(window.get())->IsFullscreen());
  auto* message_center = message_center::MessageCenter::Get();
  message_center::Notification* notification =
      FindNotification(kScreenAccessNotificationId);
  ASSERT_TRUE(notification);
  EXPECT_EQ(message_center::FullscreenVisibility::OVER_USER,
            notification->fullscreen_visibility());
  EXPECT_TRUE(
      message_center->FindPopupNotificationById(kScreenAccessNotificationId));
  EXPECT_EQ(SHELF_AUTO_HIDE, GetPrimaryShelf()->GetVisibilityState());

  // Exiting fullscreen removes the notification because `VideoConferenceTray`
  // is visible on the shelf again.
  WindowState::Get(window.get())->OnWMEvent(&toggle_fullscreen);
  ASSERT_FALSE(WindowState::Get(window.get())->IsFullscreen());
  EXPECT_FALSE(FindNotification(kScreenAccessNotificationId));

  // Re-entering fullscreen restores the notification, and stopping screen
  // access removes it and returns the shelf to `SHELF_HIDDEN`.
  WindowState::Get(window.get())->OnWMEvent(&toggle_fullscreen);
  ASSERT_TRUE(WindowState::Get(window.get())->IsFullscreen());
  EXPECT_TRUE(FindNotification(kScreenAccessNotificationId));

  Shell::Get()->system_tray_notifier()->NotifyScreenAccessStop();
  EXPECT_FALSE(FindNotification(kScreenAccessNotificationId));
  EXPECT_EQ(SHELF_HIDDEN, GetPrimaryShelf()->GetVisibilityState());
}

TEST_F(ScreenSecurityControllerTest,
       RemotingScreenShareNotificationAndShelfInFullscreen) {
  std::unique_ptr<aura::Window> window = CreateToplevelTestWindow();
  const WMEvent toggle_fullscreen(WM_EVENT_TOGGLE_FULLSCREEN);
  WindowState::Get(window.get())->OnWMEvent(&toggle_fullscreen);
  ASSERT_TRUE(WindowState::Get(window.get())->IsFullscreen());
  EXPECT_EQ(SHELF_HIDDEN, GetPrimaryShelf()->GetVisibilityState());

  Shell::Get()->system_tray_notifier()->NotifyRemotingScreenShareStart(
      base::DoNothing());
  auto* message_center = message_center::MessageCenter::Get();
  message_center::Notification* notification =
      FindNotification(kRemotingScreenShareNotificationId);
  ASSERT_TRUE(notification);
  EXPECT_EQ(message_center::FullscreenVisibility::OVER_USER,
            notification->fullscreen_visibility());
  EXPECT_TRUE(message_center->FindPopupNotificationById(
      kRemotingScreenShareNotificationId));
  EXPECT_EQ(SHELF_AUTO_HIDE, GetPrimaryShelf()->GetVisibilityState());

  Shell::Get()->system_tray_notifier()->NotifyRemotingScreenShareStop();
  EXPECT_FALSE(FindNotification(kRemotingScreenShareNotificationId));
  EXPECT_EQ(SHELF_HIDDEN, GetPrimaryShelf()->GetVisibilityState());
}

TEST_F(ScreenSecurityControllerTest,
       ScreenCaptureNotificationGroupedWithPrivacyIndicatorInFullscreen) {
  auto* message_center = message_center::MessageCenter::Get();
  // Add an existing privacy indicator notification with default fullscreen
  // visibility (`NONE`) so the screen capture notification groups under it.
  message_center->AddNotification(CreateSystemNotificationPtr(
      message_center::NOTIFICATION_TYPE_SIMPLE, "privacy-indicator-cam",
      u"Camera", u"Camera in use", std::u16string(),
      message_center::NotifierId(message_center::NotifierType::SYSTEM_COMPONENT,
                                 kPrivacyIndicatorsNotifierId,
                                 NotificationCatalogName::kPrivacyIndicators),
      message_center::RichNotificationData(), /*delegate=*/nullptr,
      kPrivacyIndicatorsIcon,
      message_center::SystemNotificationWarningLevel::NORMAL));

  Shell::Get()->system_tray_notifier()->NotifyScreenAccessStart(
      base::DoNothing(), base::RepeatingClosure(), u"Test App");

  message_center::Notification* screen_notification =
      message_center->FindNotificationById(kScreenAccessNotificationId);
  ASSERT_TRUE(screen_notification);
  message_center::Notification* parent_notification =
      message_center->FindParentNotification(screen_notification);
  ASSERT_TRUE(parent_notification);
  EXPECT_EQ(message_center::FullscreenVisibility::OVER_USER,
            parent_notification->fullscreen_visibility());

  // Entering fullscreen re-shows the grouped parent notification popup.
  message_center->MarkSinglePopupAsShown(parent_notification->id(),
                                         /*mark_notification_as_read=*/false);
  std::unique_ptr<aura::Window> window = CreateToplevelTestWindow();
  const WMEvent toggle_fullscreen(WM_EVENT_TOGGLE_FULLSCREEN);
  WindowState::Get(window.get())->OnWMEvent(&toggle_fullscreen);
  ASSERT_TRUE(WindowState::Get(window.get())->IsFullscreen());
  EXPECT_TRUE(
      message_center->FindPopupNotificationById(parent_notification->id()));

  Shell::Get()->system_tray_notifier()->NotifyScreenAccessStop();
}

}  // namespace ash
