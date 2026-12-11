// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/controls/theme_tracking_animated_image_view.h"

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/no_destructor.h"
#include "base/strings/strcat.h"
#include "ui/base/resource/data_pack.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/base/resource/resource_scale_factor.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider_key.h"
#include "ui/color/color_variant.h"
#include "ui/views/test/views_test_base.h"
#include "ui/views/widget/widget.h"

namespace views {

namespace {

// IDs that are not used by any other pak loaded into the shared bundle.
constexpr uint16_t kLightLottieId = 65000;
constexpr uint16_t kDarkLottieId = 65001;

// A string with the "LOTTIE" prefix that GRIT adds to Lottie assets.
constexpr char kLottiePrefix[] = "LOTTIE";

// Minimal valid Lottie JSON strings that differ only in the frame rate.
constexpr char kLightLottieRawData[] =
    R"({"v":"5.5.4","ip":0,"op":10,"fr":24,"w":100,"h":100,"layers":[]})";
constexpr char kDarkLottieRawData[] =
    R"({"v":"5.5.4","ip":0,"op":10,"fr":30,"w":100,"h":100,"layers":[]})";

std::vector<uint8_t> ToIntVector(const std::string_view& data) {
  return base::ToVector(data,
                        [](char c) { return static_cast<unsigned char>(c); });
}

// Adds a pack with the test Lottie assets to the shared ResourceBundle. Packs
// can't be removed from the bundle, so this only happens once per process.
void EnsureLottieDataPackAdded() {
  static const base::NoDestructor<std::string> pack([] {
    base::ScopedTempDir temp_dir;
    CHECK(temp_dir.CreateUniqueTempDir());
    const base::FilePath path = temp_dir.GetPath().AppendASCII("lottie.pak");
    const std::string light =
        base::StrCat({kLottiePrefix, kLightLottieRawData});
    const std::string dark = base::StrCat({kLottiePrefix, kDarkLottieRawData});
    CHECK(ui::DataPack::WritePack(
        path, {{kLightLottieId, light}, {kDarkLottieId, dark}},
        ui::DataPack::BINARY));
    std::string contents;
    CHECK(base::ReadFileToString(path, &contents));
    return contents;
  }());
  [[maybe_unused]] static const bool added = [] {
    ui::ResourceBundle& bundle = ui::ResourceBundle::GetSharedInstance();
    CHECK(!bundle.HasDataResource(kLightLottieId));
    CHECK(!bundle.HasDataResource(kDarkLottieId));
    bundle.AddDataPackFromBuffer(base::as_byte_span(*pack),
                                 ui::kScaleFactorNone);
    return true;
  }();
}

}  // namespace

class ThemeTrackingAnimatedImageViewTest : public ViewsTestBase {
 public:
  void SetUp() override {
    ViewsTestBase::SetUp();
    widget_ = CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
    SetIsDarkMode(false);
    EnsureLottieDataPackAdded();
  }

  void TearDown() override {
    widget_.reset();
    ViewsTestBase::TearDown();
  }

 protected:
  bool IsDarkMode() const { return is_dark_; }
  void SetIsDarkMode(bool is_dark) {
    is_dark_ = is_dark;
    widget_->SetColorModeOverride(
        is_dark ? ui::ColorProviderKey::ColorMode::kDark
                : ui::ColorProviderKey::ColorMode::kLight);
  }

  void SetView(std::unique_ptr<ThemeTrackingAnimatedImageView> view) {
    widget_->SetContentsView(std::move(view));
  }

  ThemeTrackingAnimatedImageView* view() {
    return static_cast<ThemeTrackingAnimatedImageView*>(
        widget_->GetContentsView());
  }

 private:
  std::unique_ptr<Widget> widget_;
  bool is_dark_ = false;
};

TEST_F(ThemeTrackingAnimatedImageViewTest, ShouldUpdateWithThemeChanges) {
  SetView(std::make_unique<ThemeTrackingAnimatedImageView>(
      kLightLottieId, kDarkLottieId, ui::kColorDialogBackground));

  ASSERT_FALSE(IsDarkMode());
  EXPECT_EQ(view()->GetAnimatedImageForTesting()->skottie()->raw_data(),
            ToIntVector(kLightLottieRawData));

  SetIsDarkMode(true);
  EXPECT_EQ(view()->GetAnimatedImageForTesting()->skottie()->raw_data(),
            ToIntVector(kDarkLottieRawData));

  SetIsDarkMode(false);
  EXPECT_EQ(view()->GetAnimatedImageForTesting()->skottie()->raw_data(),
            ToIntVector(kLightLottieRawData));
}

TEST_F(ThemeTrackingAnimatedImageViewTest, ShouldWorkWithPhysicalSkColor) {
  SetView(std::make_unique<ThemeTrackingAnimatedImageView>(
      kLightLottieId, kDarkLottieId, SK_ColorBLACK));

  EXPECT_EQ(view()->GetAnimatedImageForTesting()->skottie()->raw_data(),
            ToIntVector(kDarkLottieRawData));

  SetView(std::make_unique<ThemeTrackingAnimatedImageView>(
      kLightLottieId, kDarkLottieId, SK_ColorWHITE));

  EXPECT_EQ(view()->GetAnimatedImageForTesting()->skottie()->raw_data(),
            ToIntVector(kLightLottieRawData));
}

}  // namespace views
