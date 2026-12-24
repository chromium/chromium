// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>

#include "ash/capture_mode/base_capture_mode_session.h"
#include "ash/capture_mode/capture_mode_controller.h"
#include "ash/capture_mode/capture_mode_session.h"
#include "ash/capture_mode/capture_mode_session_test_api.h"
#include "ash/capture_mode/capture_mode_settings_view.h"
#include "ash/capture_mode/capture_mode_test_util.h"
#include "ash/capture_mode/capture_mode_types.h"
#include "ash/test/ash_test_util.h"
#include "ash/test/pixel/ash_pixel_differ.h"
#include "ash/test/pixel/ash_pixel_test_base.h"
#include "ash/test/pixel/ash_pixel_test_variant_builder.h"
#include "chromeos/ui/base/app_types.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/aura/window.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/widget/widget.h"

namespace ash {
namespace {

// Pixel tests for the Capture Mode settings menu UI.
class CaptureModeSettingsViewPixelTest : public AshPixelTestBase {
 public:
  void OpenSettingsMenu() {
    CaptureModeController* controller = StartCaptureSession(
        CaptureModeSource::kFullscreen, CaptureModeType::kVideo);
    BaseCaptureModeSession* base_session = controller->capture_mode_session();
    ASSERT_TRUE(base_session);
    ASSERT_EQ(base_session->session_type(), SessionType::kReal);
    static_cast<CaptureModeSession*>(base_session)->SetSettingsMenuShown(true);
  }
};

INSTANTIATE_ASH_PIXEL_TEST_SUITE_P(CaptureModeSettingsViewPixelTest,
                                   pixel_test::DefaultUiVariants());

// Verifies the capture mode settings menu at its full preferred height above
// the capture bar, positioned over a contrasting window/wallpaper boundary so
// background color and backdrop blur differences are clearly visible.
TEST_P(CaptureModeSettingsViewPixelTest, FullHeight) {
  std::unique_ptr<aura::Window> background_window = CreateWindowWithAppType(
      chromeos::AppType::SYSTEM_APP, gfx::Rect(100, 50, 300, 450));
  DecorateWindow(background_window.get(), u"Window", SK_ColorBLUE);

  ASSERT_NO_FATAL_FAILURE(OpenSettingsMenu());

  CaptureModeController* controller = CaptureModeController::Get();
  CaptureModeSessionTestApi test_api(controller->capture_mode_session());
  views::Widget* settings_widget = test_api.GetCaptureModeSettingsWidget();
  CaptureModeSettingsView* settings_view =
      test_api.GetCaptureModeSettingsView();
  ASSERT_TRUE(settings_widget);
  ASSERT_TRUE(settings_view);
  EXPECT_EQ(settings_widget->GetWindowBoundsInScreen().height(),
            settings_view->GetPreferredSize().height());

  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      "capture_mode_settings_full_height", /*revision_number=*/0,
      settings_widget, test_api.GetCaptureModeBarWidget()));

  controller->Stop();
}

// Verifies the capture mode settings menu when display height constrains it
// below its preferred height, exercising the scroll view layout and clipping.
TEST_P(CaptureModeSettingsViewPixelTest, ConstrainedHeight) {
  UpdateDisplay("800x360");

  std::unique_ptr<aura::Window> background_window = CreateWindowWithAppType(
      chromeos::AppType::SYSTEM_APP, gfx::Rect(100, 20, 300, 280));
  DecorateWindow(background_window.get(), u"Window", SK_ColorBLUE);

  ASSERT_NO_FATAL_FAILURE(OpenSettingsMenu());

  CaptureModeController* controller = CaptureModeController::Get();
  CaptureModeSessionTestApi test_api(controller->capture_mode_session());
  views::Widget* settings_widget = test_api.GetCaptureModeSettingsWidget();
  CaptureModeSettingsView* settings_view =
      test_api.GetCaptureModeSettingsView();
  ASSERT_TRUE(settings_widget);
  ASSERT_TRUE(settings_view);
  EXPECT_LT(settings_widget->GetWindowBoundsInScreen().height(),
            settings_view->GetPreferredSize().height());

  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      "capture_mode_settings_constrained_height", /*revision_number=*/0,
      settings_widget, test_api.GetCaptureModeBarWidget()));

  controller->Stop();
}

}  // namespace
}  // namespace ash
