// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>

#include "ash/style/combobox.h"
#include "ash/test/ash_test_util.h"
#include "ash/test/pixel/ash_pixel_differ.h"
#include "ash/test/pixel/ash_pixel_test_base.h"
#include "ash/test/pixel/ash_pixel_test_variant_builder.h"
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

class ComboboxPixelTest : public AshPixelTestBase {};

INSTANTIATE_ASH_PIXEL_TEST_SUITE_P(ComboboxPixelTest,
                                   pixel_test::DefaultUiVariants());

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
      "combobox_dropdown_menu", /*revision_number=*/0, background_window.get(),
      widget.get(), menu_widget));
}

}  // namespace
}  // namespace ash
