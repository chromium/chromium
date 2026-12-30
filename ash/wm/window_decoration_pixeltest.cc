// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "ash/public/cpp/resize_shadow_type.h"
#include "ash/public/cpp/shell_window_ids.h"
#include "ash/shell.h"
#include "ash/test/ash_test_base.h"
#include "ash/test/pixel/ash_pixel_differ.h"
#include "ash/test/pixel/ash_pixel_test_base.h"
#include "ash/test/pixel/ash_pixel_test_init_params.h"
#include "ash/test/pixel/ash_pixel_test_variant_builder.h"
#include "ash/wm/resize_shadow.h"
#include "ash/wm/resize_shadow_controller.h"
#include "base/check.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/test/scoped_feature_list.h"
#include "chromeos/constants/chromeos_features.h"
#include "chromeos/ui/base/app_types.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/aura/client/aura_constants.h"
#include "ui/aura/window.h"
#include "ui/aura/window_tree_host.h"
#include "ui/base/hit_test.h"
#include "ui/chromeos/styles/cros_tokens_color_mappings.h"
#include "ui/events/test/event_generator.h"
#include "ui/gfx/geometry/outsets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/views/background.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/wm/core/shadow_types.h"
#include "ui/wm/core/window_util.h"

namespace ash {
namespace {

// Uniform outset around window bounds large enough to capture full window
// decorations (including the active drop shadow's 48dip bottom margin) while
// keeping the shelf outside the captured region.
constexpr gfx::Outsets kCaptureOutsets(64);

constexpr gfx::Rect kWindowBounds(250, 140, 300, 200);

std::string_view CornerRadiusName(bool use_large_rounded_corners) {
  return use_large_rounded_corners ? "Radius12" : "Radius2";
}

std::string_view HighlightBorderTypeName(wm::HighlightBorderType type) {
  switch (type) {
    case wm::HighlightBorderType::kInside:
      return "Inside";
    case wm::HighlightBorderType::kCentered:
      return "Centered";
    case wm::HighlightBorderType::kOutside:
      return "Outside";
    case wm::HighlightBorderType::kNone:
      NOTREACHED();
  }
}

gfx::Rect GetCaptureRect(aura::Window* window) {
  gfx::Rect rect = window->GetBoundsInScreen();
  rect.Outset(kCaptureOutsets);
  rect.Intersect(Shell::GetPrimaryRootWindow()->GetBoundsInScreen());
  return rect;
}

// Shared base for top-level window decoration pixel tests.
class WindowDecorationPixelTestBase : public AshTestBase {
 public:
  // Returns the common pixel-test variants shared by all window decoration
  // suites. `DisplayManagerTestApi::UpdateDisplay()` interprets `WxH*DSF` in
  // physical pixels (e.g. `800x600*2` yields a 400x300 DIP screen), so the
  // pixel dimensions are scaled proportionally with the DSF to preserve the
  // same 800x600 DIP workspace across scale factors.
  static std::vector<pixel_test::InitParams> CreateBaseVariants() {
    return pixel_test::VariantBuilder()
        .WithColorModes()
        .WithDisplaySpecs({"800x600", "1064x798*1.33", "1600x1200*2"})
        .Build();
  }

  // When `use_large_rounded_corners` is true, top-level windows use 12dip
  // corners on all four sides; otherwise 2dip top corners and square bottom
  // corners.
  explicit WindowDecorationPixelTestBase(bool use_large_rounded_corners) {
    scoped_feature_list_.InitWithFeatureState(
        chromeos::features::kFeatureManagementRoundedWindows,
        use_large_rounded_corners);
  }

  WindowDecorationPixelTestBase(const WindowDecorationPixelTestBase&) = delete;
  WindowDecorationPixelTestBase& operator=(
      const WindowDecorationPixelTestBase&) = delete;
  ~WindowDecorationPixelTestBase() override = default;

 protected:
  std::unique_ptr<aura::Window> CreateTopLevelWindow(
      const gfx::Rect& bounds,
      const std::u16string& title,
      bool show_active = true) {
    auto window = CreateWindowWithAppType(chromeos::AppType::SYSTEM_APP, bounds,
                                          kShellWindowId_Invalid,
                                          /*delegate=*/nullptr, /*show=*/false);
    auto* widget = views::Widget::GetWidgetForNativeWindow(window.get());
    widget->widget_delegate()->SetTitle(title);
    widget->UpdateWindowTitle();

    const gfx::RoundedCornersF* radii =
        window->GetProperty(aura::client::kWindowRoundedCornersKey);
    CHECK(radii);
    const gfx::RoundedCornersF bottom_radii(0, 0, radii->lower_right(),
                                            radii->lower_left());
    widget->GetClientContentsView()->SetBackground(
        views::CreateRoundedRectBackground(cros_tokens::kCrosSysBaseElevated,
                                           bottom_radii));
    if (show_active) {
      widget->Show();
    } else {
      widget->ShowInactive();
    }
    return window;
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Drop shadow pixel tests -----------------------------------------------------

struct DropShadowParams {
  bool use_large_rounded_corners = false;
  bool focused = false;
};

class WindowDecorationDropShadowPixelTest
    : public AshPixelTestBaseT<WindowDecorationPixelTestBase,
                               DropShadowParams> {
 public:
  WindowDecorationDropShadowPixelTest()
      : AshPixelTestBaseT(GetExtraParam().use_large_rounded_corners) {}
};

INSTANTIATE_ASH_PIXEL_TEST_SUITE_WITH_PARAMS_P(
    WindowDecorationDropShadowPixelTest,
    pixel_test::CombineVariants(
        WindowDecorationPixelTestBase::CreateBaseVariants(),
        pixel_test::ParamBuilder<DropShadowParams>()
            .WithBool(&DropShadowParams::use_large_rounded_corners)
            .WithBool(&DropShadowParams::focused)
            .Build()),
    [](const DropShadowParams& params) {
      return base::StrCat({CornerRadiusName(params.use_large_rounded_corners),
                           params.focused ? "_Focused" : "_Unfocused"});
    });

// Verifies drop shadows at active (focused, elevation 24) and inactive
// (unfocused, elevation 12) states for 2dip and 12dip rounded corners.
TEST_P(WindowDecorationDropShadowPixelTest, DropShadow) {
  const bool focused = GetExtraParam().focused;
  auto window = CreateTopLevelWindow(
      kWindowBounds, focused ? u"Focused" : u"Unfocused", focused);
  ASSERT_EQ(focused, wm::IsActiveWindow(window.get()));

  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      "drop_shadow", /*revision_number=*/0, GetCaptureRect(window.get())));
}

// Highlight border pixel tests ------------------------------------------------

struct HighlightBorderParams {
  bool use_large_rounded_corners = false;
  wm::HighlightBorderType border_type = wm::HighlightBorderType::kInside;
};

class WindowDecorationHighlightBorderPixelTest
    : public AshPixelTestBaseT<WindowDecorationPixelTestBase,
                               HighlightBorderParams> {
 public:
  WindowDecorationHighlightBorderPixelTest()
      : AshPixelTestBaseT(GetExtraParam().use_large_rounded_corners) {}

 protected:
  void VerifyHighlightBorder(int shadow_elevation,
                             const std::string& screenshot_name) {
    const wm::HighlightBorderType border_type = GetExtraParam().border_type;
    auto window = CreateTopLevelWindow(kWindowBounds, u"Highlight Border",
                                       /*show_active=*/false);
    wm::SetShadowElevation(window.get(), shadow_elevation);
    window->SetProperty(wm::kWindowHighlightBorderKey, border_type);

    EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
        screenshot_name, /*revision_number=*/0, GetCaptureRect(window.get())));
  }
};

INSTANTIATE_ASH_PIXEL_TEST_SUITE_WITH_PARAMS_P(
    WindowDecorationHighlightBorderPixelTest,
    pixel_test::CombineVariants(
        WindowDecorationPixelTestBase::CreateBaseVariants(),
        pixel_test::ParamBuilder<HighlightBorderParams>()
            .WithBool(&HighlightBorderParams::use_large_rounded_corners)
            .With(&HighlightBorderParams::border_type,
                  {wm::HighlightBorderType::kInside,
                   wm::HighlightBorderType::kCentered,
                   wm::HighlightBorderType::kOutside})
            .Build()),
    [](const HighlightBorderParams& params) {
      return base::StrCat({CornerRadiusName(params.use_large_rounded_corners),
                           "_", HighlightBorderTypeName(params.border_type)});
    });

// Verifies highlight borders with an inactive drop shadow (`kInside`,
// `kCentered`, `kOutside`).
TEST_P(WindowDecorationHighlightBorderPixelTest, WithShadow) {
  VerifyHighlightBorder(wm::kShadowElevationInactiveWindow,
                        "highlight_border_with_shadow");
}

// Verifies highlight borders without a drop shadow, exercising the
// shadow-dependent border color token.
TEST_P(WindowDecorationHighlightBorderPixelTest, WithoutShadow) {
  VerifyHighlightBorder(wm::kShadowElevationNone,
                        "highlight_border_without_shadow");
}

// Resize shadow pixel tests ---------------------------------------------------

class WindowDecorationResizeShadowPixelTest
    : public AshPixelTestBaseT<WindowDecorationPixelTestBase,
                               /*use_large_rounded_corners=*/bool> {
 public:
  WindowDecorationResizeShadowPixelTest()
      : AshPixelTestBaseT(GetExtraParam()) {}

 protected:
  void VerifyResizeShadowHover(aura::Window* window,
                               const gfx::Point& point,
                               int expected_hit_test,
                               const std::string& screenshot_name) {
    // `EventGenerator::MoveMouseTo` dispatches coordinates directly into
    // `WindowTreeHost` without scaling for `device_scale_factor`, so convert
    // DIP to host pixels explicitly for HiDPI variants.
    gfx::Point point_in_host = point;
    Shell::GetPrimaryRootWindow()->GetHost()->ConvertDIPToPixels(
        &point_in_host);
    GetEventGenerator()->MoveMouseToInHost(point_in_host);

    ResizeShadow* resize_shadow =
        Shell::Get()->resize_shadow_controller()->GetShadowForWindowForTest(
            window);
    ASSERT_TRUE(resize_shadow);
    EXPECT_EQ(ResizeShadowType::kUnlock, resize_shadow->type());
    EXPECT_TRUE(resize_shadow->visible());
    EXPECT_EQ(expected_hit_test, resize_shadow->GetLastHitTestForTest());
    EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
        screenshot_name, /*revision_number=*/0, GetCaptureRect(window)));
  }
};

INSTANTIATE_ASH_PIXEL_TEST_SUITE_WITH_PARAMS_P(
    WindowDecorationResizeShadowPixelTest,
    pixel_test::CombineVariants(
        WindowDecorationPixelTestBase::CreateBaseVariants(),
        testing::Bool()),
    [](bool use_large_rounded_corners) {
      return CornerRadiusName(use_large_rounded_corners);
    });

// Verifies unlock (hover) resize shadows along a window edge and around
// top-left and bottom-right corners for 2dip and 12dip rounded windows.
TEST_P(WindowDecorationResizeShadowPixelTest, Hover) {
  auto window = CreateTopLevelWindow(kWindowBounds, u"Resize Shadow");
  wm::ActivateWindow(window.get());

  const gfx::Rect bounds = window->GetBoundsInScreen();
  VerifyResizeShadowHover(window.get(), bounds.right_center(), HTRIGHT,
                          "resize_shadow_right_edge");
  VerifyResizeShadowHover(window.get(), bounds.origin(), HTTOPLEFT,
                          "resize_shadow_top_left_corner");
  VerifyResizeShadowHover(window.get(), bounds.bottom_right(), HTBOTTOMRIGHT,
                          "resize_shadow_bottom_right_corner");
}

}  // namespace
}  // namespace ash
