// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/public/cpp/test/shell_test_api.h"
#include "ash/shelf/shelf.h"
#include "ash/system/eche/eche_tray.h"
#include "ash/system/media/media_tray.h"
#include "ash/system/model/fake_power_status.h"
#include "ash/system/model/scoped_fake_power_status.h"
#include "ash/system/notification_center/notification_center_test_api.h"
#include "ash/system/notification_center/notification_center_tray.h"
#include "ash/system/status_area_widget.h"
#include "ash/system/status_area_widget_test_helper.h"
#include "ash/system/tray/status_area_overflow_button_tray.h"
#include "ash/system/tray/tray_background_view.h"
#include "ash/system/unified/date_tray.h"
#include "ash/system/unified/unified_system_tray.h"
#include "ash/test/ash_test_base.h"
#include "ash/test/ash_test_helper.h"
#include "ash/test/ash_test_util.h"
#include "ash/test/pixel/ash_pixel_differ.h"
#include "ash/test/pixel/ash_pixel_test_base.h"
#include "ash/test/pixel/ash_pixel_test_variant_builder.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/wm/core/window_util.h"

namespace ash {

// Pixel tests for Chrome OS Status Area. This relates to all tray buttons in
// the bottom right corner.
class StatusAreaPixelTest : public AshTestBase {
 public:
  // AshTestBase:
  void SetUp() override {
    AshTestBase::SetUp();

    notification_test_api_ = std::make_unique<NotificationCenterTestApi>();
  }

  TrayBackgroundView* GetSystemTray() {
    return GetPrimaryShelf()->GetStatusAreaWidget()->unified_system_tray();
  }

  TrayBackgroundView* GetDateTray() {
    return GetPrimaryShelf()->GetStatusAreaWidget()->date_tray();
  }

  NotificationCenterTestApi* notification_test_api() {
    return notification_test_api_.get();
  }

 private:
  std::unique_ptr<NotificationCenterTestApi> notification_test_api_;
};

using StatusAreaParameterizedPixelTest =
    AshPixelTestBaseT<StatusAreaPixelTest, /*is_active=*/bool>;

INSTANTIATE_ASH_PIXEL_TEST_SUITE_WITH_PARAMS_P(
    StatusAreaParameterizedPixelTest,
    pixel_test::CombineVariants(pixel_test::VariantBuilder()
                                    .WithSystemBlur()
                                    .WithRtl()
                                    .WithTabletMode()
                                    .WithShelfAlignments()
                                    .Build(),
                                /*is_active=*/testing::Bool()),
    [](bool is_active) { return is_active ? "Active" : "Inactive"; });

// TODO(crbug.com/443463885): Enable this test once the flakiness is fixed.
TEST_P(StatusAreaParameterizedPixelTest, DISABLED_SystemTrayTest) {
  auto* system_tray = GetSystemTray();
  system_tray->SetIsActive(GetExtraParam());

  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      "system_tray", /*revision_number=*/0, system_tray));
}

// TODO(crbug.com/443463885): Enable this test once the flakiness is fixed.
TEST_P(StatusAreaParameterizedPixelTest, DISABLED_DateTrayTest) {
  auto* date_tray = GetDateTray();
  date_tray->SetIsActive(GetExtraParam());

  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      "date_tray", /*revision_number=*/0, date_tray));
}

// TODO(crbug.com/40934062): Disaled due to flakiness.
TEST_P(StatusAreaParameterizedPixelTest,
       DISABLED_NotificationTrayCounterWithSingleCount) {
  notification_test_api()->AddNotification();
  auto* notification_tray = notification_test_api()->GetTray();
  notification_tray->SetIsActive(GetExtraParam());
  EXPECT_TRUE(notification_tray->GetVisible());
  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      "notification_tray", /*revision_number=*/0, notification_tray));
}

using StatusAreaParamerterizedAlignmentPixelTest =
    AshPixelTestBaseT<StatusAreaPixelTest>;

INSTANTIATE_ASH_PIXEL_TEST_SUITE_P(StatusAreaParamerterizedAlignmentPixelTest,
                                   pixel_test::VariantBuilder()
                                       .WithSystemBlur()
                                       .WithShelfAlignments()
                                       .Build());

// TODO(crbug.com/40934073): Disabled due to excessive flakiness.
TEST_P(StatusAreaParamerterizedAlignmentPixelTest, DISABLED_OverflowTray) {
  UpdateDisplay("500x600");
  ShellTestApi().SetTabletModeEnabledForTest(true);
  std::unique_ptr<aura::Window> window =
      CreateWindowWithAppType(chromeos::AppType::NON_APP, {400, 400});
  wm::ActivateWindow(window.get());

  notification_test_api()->AddNotification();
  auto* status_area_widget = GetPrimaryShelf()->GetStatusAreaWidget();
  status_area_widget->media_tray()->SetVisiblePreferred(true);
  status_area_widget->eche_tray()->SetVisiblePreferred(true);

  auto* overflow_tray = status_area_widget->overflow_button_tray();

  ASSERT_TRUE(overflow_tray->GetVisible());

  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      "overflow_tray", /*revision_number=*/0, overflow_tray));
}

class StatusAreaPowerTrayPixelTest : public AshPixelTestBase {
 public:
  FakePowerStatus* GetFakePowerStatus() {
    return scoped_fake_power_status_->fake_power_status();
  }

  PowerTrayView* power_tray_view() {
    return GetPrimaryUnifiedSystemTray()->power_tray_view_;
  }

  // AshPixelTestBase:
  void SetUp() override {
    AshPixelTestBase::SetUp();
    scoped_fake_power_status_ = std::make_unique<ScopedFakePowerStatus>();
  }

  // AshPixelTestBase:
  void TearDown() override {
    scoped_fake_power_status_.reset();
    AshPixelTestBase::TearDown();
  }

 private:
  std::unique_ptr<ScopedFakePowerStatus> scoped_fake_power_status_;
};

INSTANTIATE_ASH_PIXEL_TEST_SUITE_P(
    StatusAreaPowerTrayPixelTest,
    pixel_test::VariantBuilder().WithSystemBlur().Build());

TEST_P(StatusAreaPowerTrayPixelTest, BoltIcon) {
  auto* fake_power_status = GetFakePowerStatus();
  fake_power_status->SetIsLinePowerConnected(true);
  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      "bolt_icon", /*revision_number=*/0, power_tray_view()));
}

TEST_P(StatusAreaPowerTrayPixelTest, UnreliableIcon) {
  auto* fake_power_status = GetFakePowerStatus();
  fake_power_status->SetIsUsbChargerConnected(true);
  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      "unreliable_icon", /*revision_number=*/0, power_tray_view()));
}

TEST_P(StatusAreaPowerTrayPixelTest, BatterySaverPlusIcon) {
  FakePowerStatus* fake_power_status = GetFakePowerStatus();
  fake_power_status->SetIsBatterySaverActive(true);
  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      "battery_saver_plus_icon", /*revision_number=*/0, power_tray_view()));
}

TEST_P(StatusAreaPowerTrayPixelTest, AlertIcon) {
  auto* fake_power_status = GetFakePowerStatus();
  fake_power_status->SetBatteryPercent(1);
  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      "alert_icon", /*revision_number=*/0, power_tray_view()));
}

}  // namespace ash
