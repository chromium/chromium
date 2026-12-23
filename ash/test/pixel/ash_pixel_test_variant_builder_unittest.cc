// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/test/pixel/ash_pixel_test_variant_builder.h"

#include <string>
#include <tuple>
#include <vector>

#include "ash/public/cpp/shelf_types.h"
#include "ash/style/dark_light_mode_controller_impl.h"
#include "ash/test/pixel/ash_pixel_test_base.h"
#include "ash/test/pixel/ash_pixel_test_init_params.h"
#include "base/i18n/rtl.h"
#include "base/test/gtest_util.h"
#include "chromeos/constants/chromeos_features.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ash {
namespace {

using pixel_test::ColorMode;
using pixel_test::InitParams;
using pixel_test::ParamNameGenerator;
using pixel_test::ToParamName;
using pixel_test::VariantBuilder;
using pixel_test::WallpaperInitType;
using ::testing::ElementsAre;
using ::testing::EndsWith;

TEST(AshPixelTestParamNameTest, DefaultReturnsDefault) {
  EXPECT_EQ("Default", ToParamName({}));
}

TEST(AshPixelTestParamNameTest, CanonicalAxisOrder) {
  const InitParams params{
      .wallpaper_init_type = WallpaperInitType::kPolicy,
      .color_mode = ColorMode::kLight,
      .system_blur_enabled = false,
      .under_rtl = true,
      .tablet_mode_enabled = false,
      .display_spec = "1200x800*2",
      .shelf_alignment = ShelfAlignment::kLeft,
  };
  EXPECT_EQ("Light_NoBlur_RTL_Clamshell_1200x800_2x_LeftShelf_PolicyWallpaper",
            ToParamName(params));
}

TEST(AshPixelTestParamNameTest, SanitizesDisplaySpecs) {
  EXPECT_EQ("800x600", ToParamName({.display_spec = "800x600"}));
  EXPECT_EQ("1200x800_2x", ToParamName({.display_spec = "1200x800*2"}));
  EXPECT_EQ("1200x800_1p25x", ToParamName({.display_spec = "1200x800*1.25"}));
  EXPECT_EQ("800x600_1x__800x600_2x",
            ToParamName({.display_spec = "800x600*1,800x600*2"}));
  EXPECT_EQ("800x600_1x__1000x700_2x",
            ToParamName({.display_spec = "800x600*1, 1000x700*2"}));
  EXPECT_EQ("1000x800_2x_r", ToParamName({.display_spec = "1000x800*2/r"}));
}

TEST(AshPixelTestParamNameTest, SelectiveSlicesPreserveExistingBaselineNames) {
  const std::vector<InitParams> base = pixel_test::DefaultUiVariants();
  const std::vector<InitParams> expanded =
      VariantBuilder::DefaultUiVariants()
          .AddVariant({.color_mode = ColorMode::kDark,
                       .system_blur_enabled = true,
                       .under_rtl = true})
          .AddVariant({.color_mode = ColorMode::kDark,
                       .system_blur_enabled = true,
                       .display_spec = "800x600*2"})
          .AddVariant({.color_mode = ColorMode::kDark,
                       .system_blur_enabled = true,
                       .tablet_mode_enabled = true})
          .AddVariant({.color_mode = ColorMode::kDark,
                       .system_blur_enabled = true,
                       .shelf_alignment = ShelfAlignment::kLeft})
          .Build();

  ASSERT_EQ(4u, base.size());
  ASSERT_EQ(8u, expanded.size());

  std::vector<std::string> base_names;
  for (const InitParams& p : base) {
    base_names.push_back(ToParamName(p));
  }
  EXPECT_THAT(base_names, ElementsAre("Dark_Blur", "Dark_NoBlur", "Light_Blur",
                                      "Light_NoBlur"));

  std::vector<std::string> expanded_names;
  for (const InitParams& p : expanded) {
    expanded_names.push_back(ToParamName(p));
  }
  EXPECT_THAT(
      expanded_names,
      ElementsAre("Dark_Blur", "Dark_NoBlur", "Light_Blur", "Light_NoBlur",
                  "Dark_Blur_RTL", "Dark_Blur_800x600_2x", "Dark_Blur_Tablet",
                  "Dark_Blur_LeftShelf"));
}

TEST(AshPixelTestVariantBuilderTest, EmptyBuilderReturnsEmpty) {
  EXPECT_TRUE(VariantBuilder().Build().empty());
}

TEST(AshPixelTestVariantBuilderTest, CartesianExpansion) {
  const std::vector<InitParams> variants =
      VariantBuilder().WithColorModes().WithSystemBlur().WithRtl().Build();
  EXPECT_EQ(8u, variants.size());

  std::vector<std::string> names;
  for (const InitParams& p : variants) {
    names.push_back(ToParamName(p));
  }
  EXPECT_THAT(names,
              ElementsAre("Dark_Blur_LTR", "Dark_Blur_RTL", "Dark_NoBlur_LTR",
                          "Dark_NoBlur_RTL", "Light_Blur_LTR", "Light_Blur_RTL",
                          "Light_NoBlur_LTR", "Light_NoBlur_RTL"));
}

TEST(AshPixelTestVariantBuilderTest, DeduplicatesPreservingOrder) {
  const InitParams dark_blur{
      .color_mode = ColorMode::kDark,
      .system_blur_enabled = true,
  };
  const InitParams light_blur{
      .color_mode = ColorMode::kLight,
      .system_blur_enabled = true,
  };
  const std::vector<InitParams> variants =
      VariantBuilder()
          .AddVariant(dark_blur)
          .AddVariant(light_blur)
          .AddVariant(dark_blur)
          .AddVariants({light_blur, dark_blur})
          .Build();
  EXPECT_THAT(variants, ElementsAre(dark_blur, light_blur));
}

TEST(AshPixelTestVariantBuilderTest, DisplaySpecsAndShelfAlignments) {
  const std::vector<InitParams> variants =
      VariantBuilder()
          .WithDisplaySpecs({"800x600", "1200x800*2"})
          .WithShelfAlignments({ShelfAlignment::kBottom, ShelfAlignment::kLeft})
          .Build();
  ASSERT_EQ(4u, variants.size());

  std::vector<std::string> names;
  for (const InitParams& p : variants) {
    names.push_back(ToParamName(p));
  }
  EXPECT_THAT(names,
              ElementsAre("800x600_BottomShelf", "800x600_LeftShelf",
                          "1200x800_2x_BottomShelf", "1200x800_2x_LeftShelf"));
}

TEST(AshPixelTestVariantBuilderTest,
     CartesianExpansionSkipsInvalidCrossAxisCombos) {
  {
    const std::vector<InitParams> variants =
        VariantBuilder().WithTabletMode().WithShelfAlignments().Build();
    std::vector<std::string> names;
    for (const InitParams& p : variants) {
      names.push_back(ToParamName(p));
    }
    EXPECT_THAT(names,
                ElementsAre("Clamshell_BottomShelf", "Clamshell_LeftShelf",
                            "Clamshell_RightShelf", "Tablet_BottomShelf"));
  }

  {
    const std::vector<InitParams> variants =
        VariantBuilder().WithShelfAlignments().WithTabletMode().Build();
    std::vector<std::string> names;
    for (const InitParams& p : variants) {
      names.push_back(ToParamName(p));
    }
    EXPECT_THAT(names,
                ElementsAre("Clamshell_BottomShelf", "Tablet_BottomShelf",
                            "Clamshell_LeftShelf", "Clamshell_RightShelf"));
  }
}

TEST(AshPixelTestVariantBuilderDeathTest, InvalidParamsCheckFails) {
  EXPECT_CHECK_DEATH_WITH(
      {
        std::ignore =
            VariantBuilder()
                .AddVariant({.tablet_mode_enabled = true,
                             .shelf_alignment = ShelfAlignment::kLeft})
                .Build();
      },
      "Invalid pixel_test::InitParams.*ash_pixel_test_variant_builder_"
      "unittest\\.cc.*Tablet_LeftShelf");

  EXPECT_CHECK_DEATH_WITH(
      {
        std::ignore = VariantBuilder().AddVariant({.display_spec = ""}).Build();
      },
      "Invalid pixel_test::InitParams.*ash_pixel_test_variant_builder_"
      "unittest\\.cc");
}

TEST(AshPixelTestVariantBuilderDeathTest, DuplicateParamNameCheckFails) {
  EXPECT_CHECK_DEATH_WITH(
      {
        std::ignore = VariantBuilder()
                          .AddVariant({.display_spec = "800x600*2"})
                          .AddVariant({.display_spec = "800x600_2x"})
                          .Build();
      },
      "Duplicate GTest param name.*ash_pixel_test_variant_builder_"
      "unittest\\.cc.*800x600_2x");
}

TEST(AshPixelTestVariantBuilderDeathTest,
     CartesianExpansionNoValidVariantsCheckFails) {
  EXPECT_CHECK_DEATH_WITH(
      {
        std::ignore = VariantBuilder()
                          .WithTabletMode({true})
                          .WithShelfAlignments({ShelfAlignment::kLeft})
                          .Build();
      },
      "produced no valid pixel_test::InitParams");

  EXPECT_CHECK_DEATH_WITH(
      { std::ignore = VariantBuilder().WithDisplaySpecs({"800x600", ""}); },
      "Empty display_spec");
}

using AshPixelTestBaseSmokeTest = AshPixelTestBase;

INSTANTIATE_TEST_SUITE_P(
    All,
    AshPixelTestBaseSmokeTest,
    testing::ValuesIn(VariantBuilder::DefaultUiVariants()
                          .AddVariant({.color_mode = ColorMode::kDark,
                                       .system_blur_enabled = true,
                                       .under_rtl = true})
                          .Build()),
    ParamNameGenerator());

TEST_P(AshPixelTestBaseSmokeTest, AppliesConfiguredVariantAndGeneratesName) {
  const InitParams& params = GetParam();
  const testing::TestInfo* info =
      testing::UnitTest::GetInstance()->current_test_info();
  ASSERT_TRUE(info);
  EXPECT_THAT(info->name(), EndsWith("/" + ToParamName(params)));

  const bool expected_dark =
      params.color_mode.value_or(ColorMode::kDark) == ColorMode::kDark;
  EXPECT_EQ(expected_dark,
            DarkLightModeControllerImpl::Get()->IsDarkModeEnabled());
  EXPECT_EQ(params.system_blur_enabled.value_or(true),
            chromeos::features::IsSystemBlurEnabled());
  EXPECT_EQ(params.under_rtl.value_or(false), base::i18n::IsRTL());
}

}  // namespace
}  // namespace ash
