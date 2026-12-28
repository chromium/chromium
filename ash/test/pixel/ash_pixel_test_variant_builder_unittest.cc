// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/test/pixel/ash_pixel_test_variant_builder.h"

#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "ash/public/cpp/shelf_types.h"
#include "ash/style/dark_light_mode_controller_impl.h"
#include "ash/test/ash_test_base.h"
#include "ash/test/pixel/ash_pixel_test_base.h"
#include "ash/test/pixel/ash_pixel_test_init_params.h"
#include "base/i18n/rtl.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/gtest_util.h"
#include "chromeos/constants/chromeos_features.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ash {
namespace {

using pixel_test::ColorMode;
using pixel_test::InitParams;
using pixel_test::ParamBuilder;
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

std::string FormatSizeToken(int size) {
  return base::StrCat({"Size", base::NumberToString(size)});
}

TEST(AshPixelTestParamNameTest, CombinedParamNameGenerator) {
  const auto fn_ptr_gen = ParamNameGenerator(FormatSizeToken);
  EXPECT_EQ("Blur_Size16",
            fn_ptr_gen(testing::TestParamInfo<std::tuple<InitParams, int>>(
                std::tuple{InitParams{.system_blur_enabled = true}, 16}, 0)));

  const auto format_bool = [](bool enabled) {
    return enabled ? "Enabled" : "Disabled";
  };
  const auto bool_gen = ParamNameGenerator(format_bool);
  EXPECT_EQ("Dark_Blur_Enabled",
            bool_gen(testing::TestParamInfo<std::tuple<InitParams, bool>>(
                std::tuple{InitParams{.color_mode = ColorMode::kDark,
                                      .system_blur_enabled = true},
                           true},
                0)));

  struct SampleParams {
    int size = 0;
    bool active = false;
  };
  const auto struct_gen = ParamNameGenerator([](const SampleParams& params) {
    return base::StrCat({"Size", base::NumberToString(params.size),
                         params.active ? "_Active" : "_Inactive"});
  });
  EXPECT_EQ(
      "NoBlur_Size32_Active",
      struct_gen(testing::TestParamInfo<std::tuple<InitParams, SampleParams>>(
          std::tuple{InitParams{.system_blur_enabled = false},
                     SampleParams{.size = 32, .active = true}},
          0)));

  const auto empty_gen = ParamNameGenerator([](bool) { return ""; });
  EXPECT_EQ(
      "Blur",
      empty_gen(testing::TestParamInfo<std::tuple<InitParams, bool>>(
          std::tuple{InitParams{.system_blur_enabled = true}, false}, 0)));

  const auto leading_underscore_gen =
      ParamNameGenerator([](bool) { return "_Custom"; });
  EXPECT_EQ(
      "Blur_Custom",
      leading_underscore_gen(
          testing::TestParamInfo<std::tuple<InitParams, bool>>(
              std::tuple{InitParams{.system_blur_enabled = true}, false}, 0)));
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

struct SampleFeatureParams {
  int size = 0;
  bool active = false;
  std::string_view label;

  friend bool operator==(const SampleFeatureParams&,
                         const SampleFeatureParams&) = default;
};

TEST(AshPixelTestParamBuilderTest, EmptyBuilderReturnsEmpty) {
  EXPECT_TRUE(ParamBuilder<SampleFeatureParams>().Build().empty());
}

TEST(AshPixelTestParamBuilderTest, CartesianExpansionAndBool) {
  const std::vector<SampleFeatureParams> params =
      ParamBuilder<SampleFeatureParams>()
          .With(&SampleFeatureParams::size, {16, 32})
          .WithBool(&SampleFeatureParams::active)
          .With(&SampleFeatureParams::label, {"Short", "Long"})
          .Build();
  EXPECT_THAT(
      params,
      ElementsAre(
          SampleFeatureParams{.size = 16, .active = false, .label = "Short"},
          SampleFeatureParams{.size = 16, .active = false, .label = "Long"},
          SampleFeatureParams{.size = 16, .active = true, .label = "Short"},
          SampleFeatureParams{.size = 16, .active = true, .label = "Long"},
          SampleFeatureParams{.size = 32, .active = false, .label = "Short"},
          SampleFeatureParams{.size = 32, .active = false, .label = "Long"},
          SampleFeatureParams{.size = 32, .active = true, .label = "Short"},
          SampleFeatureParams{.size = 32, .active = true, .label = "Long"}));
}

TEST(AshPixelTestParamBuilderTest, WithRangeAcceptsArraysAndContainers) {
  constexpr int kSizes[] = {16, 32};
  const std::vector<std::string_view> labels = {"A", "B"};
  const std::vector<SampleFeatureParams> params =
      ParamBuilder<SampleFeatureParams>()
          .With(&SampleFeatureParams::size, kSizes)
          .With(&SampleFeatureParams::label, labels)
          .Build();
  EXPECT_THAT(
      params,
      ElementsAre(
          SampleFeatureParams{.size = 16, .active = false, .label = "A"},
          SampleFeatureParams{.size = 16, .active = false, .label = "B"},
          SampleFeatureParams{.size = 32, .active = false, .label = "A"},
          SampleFeatureParams{.size = 32, .active = false, .label = "B"}));
}

TEST(AshPixelTestParamBuilderDeathTest, EmptyValuesCheckFails) {
  EXPECT_CHECK_DEATH({
    std::ignore = ParamBuilder<SampleFeatureParams>().With(
        &SampleFeatureParams::size, {});
  });
  const std::vector<int> empty_sizes;
  EXPECT_CHECK_DEATH({
    std::ignore = ParamBuilder<SampleFeatureParams>().With(
        &SampleFeatureParams::size, empty_sizes);
  });
}

using AshPixelTestBaseSmokeTest = AshPixelTestBase;

INSTANTIATE_ASH_PIXEL_TEST_SUITE_P(
    AshPixelTestBaseSmokeTest,
    VariantBuilder::DefaultUiVariants()
        .AddVariant({.color_mode = ColorMode::kDark,
                     .system_blur_enabled = true,
                     .under_rtl = true})
        .Build());

TEST_P(AshPixelTestBaseSmokeTest, AppliesConfiguredVariantAndGeneratesName) {
  const InitParams& params = GetParam();
  EXPECT_EQ(params, GetPixelTestInitParams());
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

class AshPixelTestWithParamsSmokeTest
    : public AshPixelTestWithParamsBase<bool> {
 public:
  void SetUp() override { AshPixelTestWithParamsBase::SetUp(); }
};

INSTANTIATE_ASH_PIXEL_TEST_SUITE_WITH_PARAMS_P(
    AshPixelTestWithParamsSmokeTest,
    pixel_test::CombineVariants(VariantBuilder().WithSystemBlur().Build(),
                                testing::Bool()),
    [](bool enabled) { return enabled ? "Enabled" : "Disabled"; });

TEST_P(AshPixelTestWithParamsSmokeTest,
       AppliesVariantAndGeneratesCombinedName) {
  const InitParams& params = GetPixelTestInitParams();
  const bool enabled = GetExtraParam();
  const testing::TestInfo* info =
      testing::UnitTest::GetInstance()->current_test_info();
  ASSERT_TRUE(info);
  EXPECT_THAT(info->name(),
              EndsWith(base::StrCat({"/", ToParamName(params),
                                     enabled ? "_Enabled" : "_Disabled"})));
  EXPECT_EQ(params.system_blur_enabled.value_or(true),
            chromeos::features::IsSystemBlurEnabled());
}

using AshPixelTestWithStructParamSmokeTest =
    AshPixelTestWithParamsBase<SampleFeatureParams>;

INSTANTIATE_ASH_PIXEL_TEST_SUITE_WITH_PARAMS_P(
    AshPixelTestWithStructParamSmokeTest,
    pixel_test::CombineVariants(VariantBuilder().WithSystemBlur({true}).Build(),
                                ParamBuilder<SampleFeatureParams>()
                                    .With(&SampleFeatureParams::size, {16, 32})
                                    .WithBool(&SampleFeatureParams::active)
                                    .Build()),
    [](const SampleFeatureParams& params) {
      return base::StrCat({"Size", base::NumberToString(params.size),
                           params.active ? "_Active" : "_Inactive"});
    });

TEST_P(AshPixelTestWithStructParamSmokeTest,
       AppliesStructParamAndGeneratesName) {
  const SampleFeatureParams& extra = GetExtraParam();
  EXPECT_TRUE(extra.size == 16 || extra.size == 32);
  EXPECT_EQ(std::get<0>(GetParam()), GetPixelTestInitParams());
  EXPECT_EQ(std::get<1>(GetParam()), extra);
  const testing::TestInfo* info =
      testing::UnitTest::GetInstance()->current_test_info();
  ASSERT_TRUE(info);
  EXPECT_THAT(
      info->name(),
      EndsWith(base::StrCat({"/Blur_Size", base::NumberToString(extra.size),
                             extra.active ? "_Active" : "_Inactive"})));
  EXPECT_TRUE(chromeos::features::IsSystemBlurEnabled());
}

class CustomAshTestBaseForPixelTest : public AshTestBase {
 public:
  CustomAshTestBaseForPixelTest() = default;
  explicit CustomAshTestBaseForPixelTest(int custom_value)
      : custom_value_(custom_value) {}

  int custom_value() const { return custom_value_; }

 private:
  const int custom_value_ = 0;
};

using AshPixelTestCustomBaseSmokeTest =
    AshPixelTestBaseT<CustomAshTestBaseForPixelTest>;

INSTANTIATE_ASH_PIXEL_TEST_SUITE_P(AshPixelTestCustomBaseSmokeTest,
                                   VariantBuilder().WithSystemBlur().Build());

TEST_P(AshPixelTestCustomBaseSmokeTest, SupportsCustomBaseWithoutExtraParams) {
  EXPECT_EQ(0, custom_value());
  EXPECT_EQ(GetParam(), GetPixelTestInitParams());
  EXPECT_EQ(GetPixelTestInitParams().system_blur_enabled.value_or(true),
            chromeos::features::IsSystemBlurEnabled());
}

class AshPixelTestCustomBaseWithParamsSmokeTest
    : public AshPixelTestBaseT<CustomAshTestBaseForPixelTest, int> {
 public:
  AshPixelTestCustomBaseWithParamsSmokeTest()
      : AshPixelTestBaseT(GetExtraParam()) {}
};

INSTANTIATE_ASH_PIXEL_TEST_SUITE_WITH_PARAMS_P(
    AshPixelTestCustomBaseWithParamsSmokeTest,
    pixel_test::CombineVariants(
        VariantBuilder().WithSystemBlur({false}).Build(),
        testing::Values(42, 99)),
    FormatSizeToken);

TEST_P(AshPixelTestCustomBaseWithParamsSmokeTest,
       ForwardsExtraParamToCustomBaseConstructor) {
  EXPECT_EQ(GetExtraParam(), custom_value());
  EXPECT_FALSE(chromeos::features::IsSystemBlurEnabled());
}

}  // namespace
}  // namespace ash
