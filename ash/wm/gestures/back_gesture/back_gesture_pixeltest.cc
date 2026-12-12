// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <tuple>

#include "ash/style/dark_light_mode_controller_impl.h"
#include "ash/test/ash_test_base.h"
#include "ash/test/ash_test_util.h"
#include "ash/test/pixel/ash_pixel_differ.h"
#include "ash/test/pixel/ash_pixel_test_helper.h"
#include "ash/test/pixel/ash_pixel_test_init_params.h"
#include "ash/wm/gestures/back_gesture/back_gesture_affordance.h"
#include "ash/wm/gestures/back_gesture/back_gesture_contextual_nudge.h"
#include "ash/wm/tablet_mode/tablet_mode_controller_test_api.h"
#include "base/functional/callback_helpers.h"
#include "chromeos/ui/base/app_types.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/aura/window.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/transform.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

namespace ash {
namespace {

class BackGesturePixelTest
    : public AshTestBase,
      public testing::WithParamInterface<
          std::tuple</*enable_dark_mode=*/bool, /*enable_system_blur=*/bool>> {
 public:
  BackGesturePixelTest() = default;
  BackGesturePixelTest(const BackGesturePixelTest&) = delete;
  BackGesturePixelTest& operator=(const BackGesturePixelTest&) = delete;
  ~BackGesturePixelTest() override = default;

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
    TabletModeControllerTestApi().EnterTabletMode();
  }

  std::string GenerateScreenshotName(const std::string& title) override {
    return pixel_test_helper()->GenerateScreenshotName(
        title + (IsDarkModeEnabled() ? "_dark_mode" : "_light_mode"));
  }

  bool IsDarkModeEnabled() const { return std::get<0>(GetParam()); }
  bool IsSystemBlurEnabled() const { return std::get<1>(GetParam()); }

  std::unique_ptr<aura::Window> CreateBackgroundWindow() {
    std::unique_ptr<aura::Window> window = CreateWindowWithAppType(
        chromeos::AppType::SYSTEM_APP, gfx::Rect(0, 0, 800, 600));
    DecorateWindow(window.get(), u"Window", SK_ColorBLUE);
    return window;
  }
};

INSTANTIATE_TEST_SUITE_P(
    All,
    BackGesturePixelTest,
    testing::Combine(/*enable_dark_mode=*/testing::Bool(),
                     /*enable_system_blur=*/testing::Bool()));

// Verifies BackGestureAffordance rendered in its activated drag state over a
// contrasting window.
TEST_P(BackGesturePixelTest, AffordanceActivated) {
  std::unique_ptr<aura::Window> background_window = CreateBackgroundWindow();

  BackGestureAffordance affordance(gfx::Point(0, 300));
  affordance.Update(/*x_drag_amount=*/120, /*y_drag_amount=*/0,
                    /*during_reverse_dragging=*/false);
  ASSERT_TRUE(affordance.IsActivated());

  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      GenerateScreenshotName("back_gesture_affordance_activated"),
      /*revision_number=*/0, background_window.get()));
}

// Verifies BackGestureContextualNudge positioned at its visible on-screen
// start location over a contrasting window.
TEST_P(BackGesturePixelTest, ContextualNudge) {
  std::unique_ptr<aura::Window> background_window = CreateBackgroundWindow();

  BackGestureContextualNudge nudge(base::DoNothing());
  ASSERT_TRUE(nudge.widget());
  views::View* contents_view = nudge.widget()->GetContentsView();
  ASSERT_TRUE(contents_view);
  ASSERT_TRUE(contents_view->layer());
  // Translate from the initial off-screen x = -kBackgroundWidth (-320) to the
  // start-of-show position (kBackgroundWidth - kCircleRadius = 300) without
  // waiting on or running the repeating bounce animation.
  contents_view->layer()->SetTransform(gfx::Transform::MakeTranslation(300, 0));

  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      GenerateScreenshotName("back_gesture_contextual_nudge"),
      /*revision_number=*/0, background_window.get()));

  nudge.CancelAnimationOrFadeOutToHide();
}

}  // namespace
}  // namespace ash
