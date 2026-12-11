// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <tuple>

#include "ash/style/combobox.h"
#include "ash/style/dark_light_mode_controller_impl.h"
#include "ash/test/ash_test_base.h"
#include "ash/test/ash_test_util.h"
#include "ash/test/pixel/ash_pixel_differ.h"
#include "ash/test/pixel/ash_pixel_test_helper.h"
#include "ash/test/pixel/ash_pixel_test_init_params.h"
#include "base/strings/string_number_conversions.h"
#include "chromeos/ui/base/app_types.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/aura/window.h"
#include "ui/base/models/combobox_model.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

namespace ash {
namespace {

class TestComboboxModel : public ui::ComboboxModel {
 public:
  TestComboboxModel() = default;
  TestComboboxModel(const TestComboboxModel&) = delete;
  TestComboboxModel& operator=(const TestComboboxModel&) = delete;
  ~TestComboboxModel() override = default;

  // ui::ComboboxModel:
  size_t GetItemCount() const override { return 6; }
  std::u16string GetItemAt(size_t index) const override {
    return u"Item " + base::NumberToString16(index);
  }
};

class ComboboxPixelTest
    : public AshTestBase,
      public testing::WithParamInterface<
          std::tuple</*enable_dark_mode=*/bool, /*enable_system_blur=*/bool>> {
 public:
  ComboboxPixelTest() = default;
  ComboboxPixelTest(const ComboboxPixelTest&) = delete;
  ComboboxPixelTest& operator=(const ComboboxPixelTest&) = delete;
  ~ComboboxPixelTest() override = default;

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
};

INSTANTIATE_TEST_SUITE_P(
    All,
    ComboboxPixelTest,
    testing::Combine(/*enable_dark_mode=*/testing::Bool(),
                     /*enable_system_blur=*/testing::Bool()));

// Verifies Combobox and its open dropdown menu widget (blurred background,
// rounded corners, highlight border, drop shadow, and selected option) over a
// contrasting window/wallpaper boundary.
TEST_P(ComboboxPixelTest, DropDownMenu) {
  std::unique_ptr<aura::Window> background_window = CreateWindowWithAppType(
      chromeos::AppType::SYSTEM_APP, gfx::Rect(120, 60, 260, 320));
  DecorateWindow(background_window.get(), u"Window", SK_ColorBLUE);

  std::unique_ptr<views::Widget> widget = CreateFramelessTestWidget();
  widget->SetBounds(gfx::Rect(280, 100, 168, 36));
  Combobox* combobox = widget->SetContentsView(
      std::make_unique<Combobox>(std::make_unique<TestComboboxModel>()));
  combobox->GetViewAccessibility().SetName(u"Test Combobox");
  combobox->SetSelectedIndex(1);
  widget->Show();

  LeftClickOn(combobox);
  ASSERT_TRUE(combobox->IsMenuRunning());
  views::View* menu_view = combobox->MenuView();
  ASSERT_TRUE(menu_view);
  views::Widget* menu_widget = menu_view->GetWidget();
  ASSERT_TRUE(menu_widget);

  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      GenerateScreenshotName("combobox_dropdown_menu"), /*revision_number=*/0,
      background_window.get(), widget.get(), menu_widget));
}

}  // namespace
}  // namespace ash
