// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/shelf/hotseat_widget.h"
#include "ash/shelf/shelf.h"
#include "ash/shelf/test/shelf_layout_manager_test_base.h"
#include "ash/test/pixel/ash_pixel_differ.h"
#include "ash/test/pixel/ash_pixel_test_base.h"
#include "ash/test/pixel/ash_pixel_test_variant_builder.h"
#include "base/test/scoped_feature_list.h"
#include "chromeos/constants/chromeos_features.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ash {

class ShelfLayoutManagerPixelRTLTest
    : public AshPixelTestBaseT<ShelfLayoutManagerTestBase> {
 public:
  ShelfLayoutManagerPixelRTLTest() {
    // Disable kHideShelfControlsInTabletMode to disable contextual nudges.
    scoped_feature_list_.InitWithFeatureStates(
        {{features::kHideShelfControlsInTabletMode, false}});
  }

  // AshPixelTestBaseT:
  void SetUp() override {
    AshPixelTestBaseT::SetUp();
    PopulateAppShortcut(5);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_ASH_PIXEL_TEST_SUITE_P(
    ShelfLayoutManagerPixelRTLTest,
    pixel_test::VariantBuilder().WithSystemBlur().WithTabletMode().Build());

TEST_P(ShelfLayoutManagerPixelRTLTest, AutohideShelfVisibility) {
  // Open a fullscreen test widget so that the shelf will auto-hide.
  views::Widget* widget = CreateTestWidget();
  widget->Maximize();

  Shelf* shelf = GetPrimaryShelf();
  shelf->SetAutoHideBehavior(ShelfAutoHideBehavior::kNever);
  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      "shelf_no_auto_hide", /*revision_number=*/0, shelf->GetWindow(),
      shelf->hotseat_widget()));

  // When the auto-hide is set and a window is shown fullscreen, the shelf
  // should not be showing on the screen.
  shelf->SetAutoHideBehavior(ShelfAutoHideBehavior::kAlways);
  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      "shelf_auto_hide", /*revision_number=*/0, shelf->GetWindow(),
      shelf->hotseat_widget()));

  // Show the shelf in auto-hide mode.
  if (GetPixelTestInitParams().tablet_mode_enabled.value_or(false)) {
    SwipeUpOnShelf();
  } else {
    MoveMouseToShowAutoHiddenShelf();
  }

  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      "shelf_show_with_auto_hide", /*revision_number=*/0, shelf->GetWindow(),
      shelf->hotseat_widget()));
}

}  // namespace ash
