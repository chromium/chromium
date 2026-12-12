// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

#include "ash/constants/ash_features.h"
#include "ash/public/cpp/desk_template.h"
#include "ash/shell.h"
#include "ash/style/dark_light_mode_controller_impl.h"
#include "ash/test/ash_test_base.h"
#include "ash/test/ash_test_helper.h"
#include "ash/test/pixel/ash_pixel_differ.h"
#include "ash/test/pixel/ash_pixel_test_helper.h"
#include "ash/test/pixel/ash_pixel_test_init_params.h"
#include "ash/wm/desks/templates/saved_desk_item_view.h"
#include "ash/wm/desks/templates/saved_desk_library_view.h"
#include "ash/wm/desks/templates/saved_desk_test_helper.h"
#include "ash/wm/desks/templates/saved_desk_test_util.h"
#include "ash/wm/overview/overview_grid.h"
#include "ash/wm/overview/overview_test_util.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "base/uuid.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/events/test/event_generator.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/widget/widget.h"

namespace ash {
namespace {

class SavedDeskPixelTest
    : public AshTestBase,
      public testing::WithParamInterface<
          std::tuple</*enable_dark_mode=*/bool, /*enable_system_blur=*/bool>> {
 public:
  SavedDeskPixelTest() {
    scoped_feature_list_.InitAndEnableFeature(features::kDesksTemplates);
  }
  SavedDeskPixelTest(const SavedDeskPixelTest&) = delete;
  SavedDeskPixelTest& operator=(const SavedDeskPixelTest&) = delete;
  ~SavedDeskPixelTest() override = default;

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
    ash_test_helper()->saved_desk_test_helper()->WaitForDeskModels();
  }

  std::string GenerateScreenshotName(const std::string& title) override {
    return pixel_test_helper()->GenerateScreenshotName(
        title + (IsDarkModeEnabled() ? "_dark_mode" : "_light_mode"));
  }

  bool IsDarkModeEnabled() const { return std::get<0>(GetParam()); }
  bool IsSystemBlurEnabled() const { return std::get<1>(GetParam()); }

  views::Widget* OpenSavedDeskLibrary() {
    base::Time created_time;
    EXPECT_TRUE(base::Time::FromString("1 Jan 2022 10:30 GMT", &created_time));

    desks_storage::DeskModel* model =
        ash_test_helper()->saved_desk_test_helper()->desk_model();
    AddSavedDeskEntry(model, base::Uuid::GenerateRandomV4(), "Template 1",
                      created_time, DeskTemplateType::kTemplate);
    AddSavedDeskEntry(model, base::Uuid::GenerateRandomV4(), "Saved Desk 1",
                      created_time, DeskTemplateType::kSaveAndRecall);

    EnterOverview();
    const views::Button* library_button = GetLibraryButton();
    EXPECT_TRUE(library_button);
    LeftClickOn(library_button);

    OverviewGrid* grid = GetOverviewGridForRoot(Shell::GetPrimaryRootWindow());
    EXPECT_TRUE(grid);
    if (!grid) {
      return nullptr;
    }
    SavedDeskLibraryView* library_view = grid->GetSavedDeskLibraryView();
    EXPECT_TRUE(library_view);
    if (library_view) {
      SavedDeskLibraryViewTestApi(library_view).WaitForAnimationDone();
    }
    return grid->saved_desk_library_widget();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    All,
    SavedDeskPixelTest,
    testing::Combine(/*enable_dark_mode=*/testing::Bool(),
                     /*enable_system_blur=*/testing::Bool()));

// Verifies SavedDeskItemView cards in the saved desk library grid (rounded
// background, drop shadow, title, timestamp, and icons) across light/dark mode
// and system blur on/off.
TEST_P(SavedDeskPixelTest, LibraryGrid) {
  UpdateDisplay("1200x800");

  views::Widget* library_widget = OpenSavedDeskLibrary();
  ASSERT_TRUE(library_widget);
  ASSERT_EQ(2u, GetItemViewsFromDeskLibrary(
                    GetOverviewGridForRoot(Shell::GetPrimaryRootWindow()))
                    .size());

  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      GenerateScreenshotName("saved_desk_library_grid"),
      /*revision_number=*/0, library_widget));
}

// Verifies SavedDeskItemView in its hovered state (launch and delete buttons).
TEST_P(SavedDeskPixelTest, ItemHovered) {
  UpdateDisplay("1200x800");

  views::Widget* library_widget = OpenSavedDeskLibrary();
  ASSERT_TRUE(library_widget);

  std::vector<SavedDeskItemView*> items = GetItemViewsFromDeskLibrary(
      GetOverviewGridForRoot(Shell::GetPrimaryRootWindow()));
  ASSERT_FALSE(items.empty());
  GetEventGenerator()->MoveMouseTo(items[0]->GetBoundsInScreen().CenterPoint());

  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      GenerateScreenshotName("saved_desk_item_hovered"),
      /*revision_number=*/0, library_widget));
}

}  // namespace
}  // namespace ash
