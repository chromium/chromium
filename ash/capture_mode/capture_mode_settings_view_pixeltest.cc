// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <tuple>

#include "ash/capture_mode/base_capture_mode_session.h"
#include "ash/capture_mode/capture_mode_controller.h"
#include "ash/capture_mode/capture_mode_session.h"
#include "ash/capture_mode/capture_mode_session_test_api.h"
#include "ash/capture_mode/capture_mode_settings_view.h"
#include "ash/capture_mode/capture_mode_test_util.h"
#include "ash/capture_mode/capture_mode_types.h"
#include "ash/style/dark_light_mode_controller_impl.h"
#include "ash/test/ash_test_base.h"
#include "ash/test/ash_test_util.h"
#include "ash/test/pixel/ash_pixel_differ.h"
#include "ash/test/pixel/ash_pixel_test_helper.h"
#include "ash/test/pixel/ash_pixel_test_init_params.h"
#include "chromeos/ui/base/app_types.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/aura/window.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/widget/widget.h"

namespace ash {
namespace {

// Pixel tests for the Capture Mode settings menu UI.
class CaptureModeSettingsViewPixelTest
    : public AshTestBase,
      public testing::WithParamInterface<
          std::tuple</*enable_dark_mode=*/bool, /*enable_system_blur=*/bool>> {
 public:
  CaptureModeSettingsViewPixelTest() = default;
  CaptureModeSettingsViewPixelTest(const CaptureModeSettingsViewPixelTest&) =
      delete;
  CaptureModeSettingsViewPixelTest& operator=(
      const CaptureModeSettingsViewPixelTest&) = delete;
  ~CaptureModeSettingsViewPixelTest() override = default;

  // AshTestBase:
  std::optional<pixel_test::InitParams> CreatePixelTestInitParams()
      const override {
    pixel_test::InitParams init_params;
    init_params.system_blur_enabled = IsSystemBlurEnabled();
    return init_params;
  }

  void SetUp() override {
    AshTestBase::SetUp();

    DarkLightModeControllerImpl::Get()->SetDarkModeEnabledForTest(
        IsDarkModeEnabled());
  }

  std::string GenerateScreenshotName(const std::string& title) override {
    return pixel_test_helper()->GenerateScreenshotName(
        title + (IsDarkModeEnabled() ? "_dark_mode" : "_light_mode"));
  }

  bool IsDarkModeEnabled() const { return std::get<0>(GetParam()); }
  bool IsSystemBlurEnabled() const { return std::get<1>(GetParam()); }

  void OpenSettingsMenu() {
    CaptureModeController* controller = StartCaptureSession(
        CaptureModeSource::kFullscreen, CaptureModeType::kVideo);
    BaseCaptureModeSession* base_session = controller->capture_mode_session();
    ASSERT_TRUE(base_session);
    ASSERT_EQ(base_session->session_type(), SessionType::kReal);
    static_cast<CaptureModeSession*>(base_session)->SetSettingsMenuShown(true);
  }
};

INSTANTIATE_TEST_SUITE_P(
    All,
    CaptureModeSettingsViewPixelTest,
    testing::Combine(/*enable_dark_mode=*/testing::Bool(),
                     /*enable_system_blur=*/testing::Bool()));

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
      GenerateScreenshotName("capture_mode_settings_full_height"),
      /*revision_number=*/0, settings_widget,
      test_api.GetCaptureModeBarWidget()));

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
      GenerateScreenshotName("capture_mode_settings_constrained_height"),
      /*revision_number=*/0, settings_widget,
      test_api.GetCaptureModeBarWidget()));

  controller->Stop();
}

}  // namespace
}  // namespace ash
