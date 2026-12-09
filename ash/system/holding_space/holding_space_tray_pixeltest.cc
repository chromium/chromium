// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>

#include "ash/public/cpp/holding_space/holding_space_file.h"
#include "ash/public/cpp/holding_space/holding_space_image.h"
#include "ash/public/cpp/holding_space/holding_space_item.h"
#include "ash/public/cpp/holding_space/holding_space_model.h"
#include "ash/public/cpp/holding_space/holding_space_test_api.h"
#include "ash/public/cpp/holding_space/holding_space_util.h"
#include "ash/shelf/shelf.h"
#include "ash/style/dark_light_mode_controller_impl.h"
#include "ash/system/holding_space/holding_space_ash_test_base.h"
#include "ash/system/holding_space/holding_space_tray.h"
#include "ash/system/status_area_widget.h"
#include "ash/system/tray/tray_bubble_view.h"
#include "ash/test/ash_test_util.h"
#include "ash/test/pixel/ash_pixel_differ.h"
#include "ash/test/pixel/ash_pixel_test_helper.h"
#include "ash/test/pixel/ash_pixel_test_init_params.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/strings/strcat.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image_skia.h"
#include "url/gurl.h"

namespace ash {
namespace {

// Pixel tests for the Holding Space tray and bubble UI.
class HoldingSpaceTrayPixelTest
    : public HoldingSpaceAshTestBase,
      public testing::WithParamInterface<
          std::tuple</*enable_dark_mode=*/bool, /*enable_system_blur=*/bool>> {
 public:
  HoldingSpaceTrayPixelTest() = default;
  HoldingSpaceTrayPixelTest(const HoldingSpaceTrayPixelTest&) = delete;
  HoldingSpaceTrayPixelTest& operator=(const HoldingSpaceTrayPixelTest&) =
      delete;
  ~HoldingSpaceTrayPixelTest() override = default;

  // HoldingSpaceAshTestBase:
  std::optional<pixel_test::InitParams> CreatePixelTestInitParams()
      const override {
    pixel_test::InitParams init_params;
    init_params.system_blur_enabled = IsSystemBlurEnabled();
    return init_params;
  }

  void SetUp() override {
    HoldingSpaceAshTestBase::SetUp();

    DarkLightModeControllerImpl::Get()->SetDarkModeEnabledForTest(
        IsDarkModeEnabled());
    MarkTimeOfFirstAdd();
    test_api_ = std::make_unique<HoldingSpaceTestApi>();
  }

  void TearDown() override {
    test_api_.reset();
    HoldingSpaceAshTestBase::TearDown();
  }

  std::string GenerateScreenshotName(const std::string& title) override {
    const std::string suffix =
        IsDarkModeEnabled() ? "_dark_mode" : "_light_mode";
    return pixel_test_helper()->GenerateScreenshotName(title + suffix);
  }

  bool IsDarkModeEnabled() const { return std::get<0>(GetParam()); }
  bool IsSystemBlurEnabled() const { return std::get<1>(GetParam()); }

  HoldingSpaceTestApi* test_api() { return test_api_.get(); }

  HoldingSpaceTray* GetHoldingSpaceTray() {
    return GetPrimaryShelf()->GetStatusAreaWidget()->holding_space_tray();
  }

  void AddItemWithSolidColorImage(HoldingSpaceItem::Type type,
                                  const base::FilePath& file_path,
                                  SkColor color) {
    auto image_resolver = base::BindOnce(
        [](SkColor color, HoldingSpaceItem::Type type,
           const base::FilePath& file_path) {
          return std::make_unique<HoldingSpaceImage>(
              holding_space_util::GetMaxImageSizeForType(type), file_path,
              /*async_bitmap_resolver=*/base::DoNothing(),
              base::BindRepeating(
                  [](SkColor color, const base::FilePath& /*file_path*/,
                     const gfx::Size& size,
                     const std::optional<bool>& /*dark_background*/,
                     const std::optional<bool>& /*is_folder*/) {
                    return CreateSolidColorTestImage(size, color);
                  },
                  color));
        },
        color);

    std::unique_ptr<HoldingSpaceItem> item =
        HoldingSpaceItem::CreateFileBackedItem(
            type,
            HoldingSpaceFile(
                file_path, HoldingSpaceFile::FileSystemType::kTest,
                GURL(base::StrCat(
                    {"filesystem:", file_path.BaseName().value()}))),
            std::move(image_resolver));
    model()->AddItem(std::move(item));
  }

 private:
  std::unique_ptr<HoldingSpaceTestApi> test_api_;
};

INSTANTIATE_TEST_SUITE_P(
    All,
    HoldingSpaceTrayPixelTest,
    testing::Combine(/*enable_dark_mode=*/testing::Bool(),
                     /*enable_system_blur=*/testing::Bool()));

// Verifies the holding space tray and both child bubbles (pinned files with
// suggestions, and recent files with screen captures and downloads).
TEST_P(HoldingSpaceTrayPixelTest, PopulatedBubble) {
  AddItem(HoldingSpaceItem::Type::kPinnedFile, base::FilePath("pinned_1.pdf"));
  AddItem(HoldingSpaceItem::Type::kPinnedFile, base::FilePath("pinned_2.txt"));
  AddItem(HoldingSpaceItem::Type::kLocalSuggestion,
          base::FilePath("suggested_1.pdf"));
  AddItem(HoldingSpaceItem::Type::kLocalSuggestion,
          base::FilePath("suggested_2.txt"));
  AddItemWithSolidColorImage(HoldingSpaceItem::Type::kScreenshot,
                             base::FilePath("screenshot.png"), SK_ColorBLUE);
  AddItemWithSolidColorImage(HoldingSpaceItem::Type::kScreenRecording,
                             base::FilePath("recording.webm"), SK_ColorGREEN);
  AddItem(HoldingSpaceItem::Type::kDownload, base::FilePath("download_1.pdf"));
  AddItem(HoldingSpaceItem::Type::kDownload, base::FilePath("download_2.txt"));

  HoldingSpaceTray* tray = GetHoldingSpaceTray();
  tray->FirePreviewsUpdateTimerIfRunningForTesting();
  ASSERT_TRUE(test_api()->IsShowingInShelf());

  tray->ShowBubble();
  ASSERT_TRUE(test_api()->IsShowing());
  ASSERT_TRUE(test_api()->PinnedFilesBubbleShown());
  ASSERT_TRUE(test_api()->RecentFilesBubbleShown());

  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      GenerateScreenshotName("holding_space_populated_bubble"),
      /*revision_number=*/0, tray, tray->GetBubbleView()));
}

// Verifies the holding space tray when only the pinned files child bubble is
// shown (no recent screen captures or downloads).
TEST_P(HoldingSpaceTrayPixelTest, PinnedFilesOnly) {
  AddItem(HoldingSpaceItem::Type::kPinnedFile, base::FilePath("pinned_1.pdf"));
  AddItem(HoldingSpaceItem::Type::kPinnedFile, base::FilePath("pinned_2.txt"));

  HoldingSpaceTray* tray = GetHoldingSpaceTray();
  tray->FirePreviewsUpdateTimerIfRunningForTesting();
  ASSERT_TRUE(test_api()->IsShowingInShelf());

  tray->ShowBubble();
  ASSERT_TRUE(test_api()->IsShowing());
  ASSERT_TRUE(test_api()->PinnedFilesBubbleShown());
  ASSERT_FALSE(test_api()->RecentFilesBubbleShown());

  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      GenerateScreenshotName("holding_space_pinned_files_only"),
      /*revision_number=*/0, tray, tray->GetBubbleView()));
}

}  // namespace
}  // namespace ash
