// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/color/material_new_tab_page_color_mixer.h"

#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/color/chrome_color_mixers.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/color/color_id.h"
#include "ui/color/color_mixers.h"
#include "ui/color/color_provider.h"
#include "ui/color/color_provider_key.h"
#include "ui/gfx/color_palette.h"
#include "ui/gfx/color_utils.h"

namespace {

class MaterialNewTabPageColorMixerTest : public testing::Test {
 public:
  MaterialNewTabPageColorMixerTest() = default;

  ui::ColorProvider& color_provider() { return color_provider_; }

  void AddMaterialColorMixers() {
    AddColorMixers(&color_provider_, color_provider_key_);
    AddChromeColorMixers(&color_provider_, color_provider_key_);
  }

 private:
  ui::ColorProvider color_provider_;
  ui::ColorProviderKey color_provider_key_;
};

TEST_F(MaterialNewTabPageColorMixerTest, NtpModulesRedesignedEnabled) {
  AddMaterialColorMixers();

  EXPECT_EQ(color_provider().GetColor(kColorNewTabPageModuleBackground),
            color_provider().GetColor(ui::kColorSysBaseContainer));
  EXPECT_EQ(color_provider().GetColor(kColorNewTabPageModuleItemBackground),
            color_provider().GetColor(ui::kColorSysSurface));
}

TEST_F(MaterialNewTabPageColorMixerTest, ThreadsRailColors) {
  for (bool dark_mode : {false, true}) {
    ui::ColorProvider provider;
    ui::ColorProviderKey key;
    if (dark_mode) {
      key.color_mode = ui::ColorProviderKey::ColorMode::kDark;
    }
    AddColorMixers(&provider, key);
    AddChromeColorMixers(&provider, key);

    EXPECT_EQ(provider.GetColor(kColorNewTabPageThreadsRailPrimaryFont),
              provider.GetColor(ui::kColorSysOnSurface));
    EXPECT_EQ(provider.GetColor(kColorNewTabPageThreadsRailSecondaryFont),
              provider.GetColor(ui::kColorSysOnSurfaceSubtle));
    EXPECT_EQ(provider.GetColor(kColorNewTabPageThreadsRailBrandPrimaryFont),
              provider.GetColor(ui::kColorSysOnSurface));
    EXPECT_EQ(provider.GetColor(kColorNewTabPageThreadsRailBrandSecondaryFont),
              provider.GetColor(ui::kColorSysOnSurfaceSubtle));
    EXPECT_EQ(provider.GetColor(kColorNewTabPageThreadsRailBackground),
              provider.GetColor(ui::kColorSysBaseContainer));
    EXPECT_EQ(
        provider.GetColor(kColorNewTabPageThreadsRailFlyoutMenuBackground),
        provider.GetColor(ui::kColorMenuBackground));
    EXPECT_EQ(provider.GetColor(kColorNewTabPageThreadsRailContainerBackground),
              provider.GetColor(ui::kColorSysBaseContainerElevated));
    EXPECT_EQ(provider.GetColor(kColorNewTabPageThreadsRailSurfaceContainer),
              provider.GetColor(ui::kColorSysBaseContainerElevated));
    EXPECT_EQ(
        provider.GetColor(kColorNewTabPageThreadsRailSurfaceContainerHigh),
        provider.GetColor(ui::kColorSysSurface2));
    EXPECT_EQ(
        provider.GetColor(kColorNewTabPageThreadsRailSurfaceContainerHighest),
        provider.GetColor(ui::kColorSysStateHoverBrightBlendProtection));
    EXPECT_EQ(provider.GetColor(kColorNewTabPageThreadsRailPrimary),
              provider.GetColor(ui::kColorButtonBackgroundProminent));
    EXPECT_EQ(provider.GetColor(kColorNewTabPageThreadsRailTooltipContainer),
              provider.GetColor(ui::kColorPrimaryBackground));
    const SkColor hover_on_subtle =
        provider.GetColor(ui::kColorSysStateHoverOnSubtle);
    EXPECT_EQ(provider.GetColor(kColorNewTabPageThreadsRailHoverBackground),
              hover_on_subtle);
    EXPECT_EQ(provider.GetColor(kColorNewTabPageThreadsRailMenuOpenBackground),
              hover_on_subtle);
    EXPECT_EQ(provider.GetColor(kColorNewTabPageThreadsRailSelectedBackground),
              hover_on_subtle);
    EXPECT_EQ(provider.GetColor(kColorNewTabPageThreadsRailDivider),
              provider.GetColor(ui::kColorSysNeutralOutline));
    EXPECT_EQ(provider.GetColor(kColorNewTabPageThreadsRailScrim),
              provider.GetColor(ui::kColorSysStateScrim));
    const SkColor rail_background =
        provider.GetColor(kColorNewTabPageThreadsRailBackground);
    EXPECT_EQ(
        provider.GetColor(kColorNewTabPageThreadsRailLoaderBase),
        color_utils::GetResultingPaintColor(
            provider.GetColor(ui::kColorSysStateHoverBrightBlendProtection),
            rail_background));
    EXPECT_EQ(provider.GetColor(kColorNewTabPageThreadsRailLoaderHighlight),
              color_utils::GetResultingPaintColor(
                  provider.GetColor(ui::kColorSysStateRippleNeutralOnProminent),
                  rail_background));
    EXPECT_EQ(provider.GetColor(kColorNewTabPageThreadsRailScrollbarThumb),
              provider.GetColor(ui::kColorOverlayScrollbarFill));
    EXPECT_EQ(provider.GetColor(kColorNewTabPageThreadsRailUpdateDot),
              provider.GetColor(ui::kColorSysPrimary));
  }
}

TEST_F(MaterialNewTabPageColorMixerTest, IsolatedTabPageColors) {
  for (bool dark_mode : {false, true}) {
    ui::ColorProvider provider;
    ui::ColorProviderKey key;
    if (dark_mode) {
      key.color_mode = ui::ColorProviderKey::ColorMode::kDark;
    }
    AddColorMixers(&provider, key);
    AddChromeColorMixers(&provider, key);

    EXPECT_EQ(provider.GetColor(kColorIsolatedTabPageBackground),
              SK_ColorWHITE);
    EXPECT_EQ(provider.GetColor(kColorIsolatedTabPageCardBackground),
              SkColorSetRGB(0xF8, 0xFA, 0xFD));
    EXPECT_EQ(provider.GetColor(kColorIsolatedTabPageLink),
              SkColorSetRGB(0x0B, 0x57, 0xD0));
    EXPECT_EQ(provider.GetColor(kColorIsolatedTabPageNoticeBorder),
              SkColorSetRGB(0xA8, 0xC7, 0xFA));
    EXPECT_EQ(provider.GetColor(kColorIsolatedTabPageNoticeIcon),
              SK_ColorBLACK);
  }
}

TEST_F(MaterialNewTabPageColorMixerTest, LaunchpadSuccessColors) {
  for (bool dark_mode : {false, true}) {
    ui::ColorProvider provider;
    ui::ColorProviderKey key;
    if (dark_mode) {
      key.color_mode = ui::ColorProviderKey::ColorMode::kDark;
    }
    AddColorMixers(&provider, key);
    AddChromeColorMixers(&provider, key);

    const SkColor module_bg =
        provider.GetColor(kColorNewTabPageModuleBackground);
    const SkColor item_bg =
        provider.GetColor(kColorNewTabPageModuleItemBackground);
    const SkColor success_bg =
        provider.GetColor(kColorNewTabPageModuleLaunchpadSuccessBackground);
    const SkColor success_fg =
        provider.GetColor(kColorNewTabPageModuleLaunchpadSuccessForeground);

    if (dark_mode) {
      EXPECT_EQ(success_bg,
                color_utils::AlphaBlend(gfx::kGoogleGreen300, item_bg,
                                        static_cast<SkAlpha>(0.16f * 255)));
    } else {
      EXPECT_EQ(success_bg, gfx::kGoogleGreen050);
    }
    EXPECT_GE(color_utils::GetContrastRatio(success_fg, module_bg),
              color_utils::kMinimumReadableContrastRatio);
    EXPECT_GE(color_utils::GetContrastRatio(success_fg, success_bg),
              color_utils::kMinimumReadableContrastRatio);
  }
}

TEST_F(MaterialNewTabPageColorMixerTest, OnboardingBannerColors) {
  for (bool dark_mode : {false, true}) {
    ui::ColorProvider provider;
    ui::ColorProviderKey key;
    if (dark_mode) {
      key.color_mode = ui::ColorProviderKey::ColorMode::kDark;
    }
    AddColorMixers(&provider, key);
    AddChromeColorMixers(&provider, key);

    EXPECT_EQ(provider.GetColor(kColorNewTabPageOnboardingBannerBackground),
              provider.GetColor(ui::kColorSysBaseContainer));
    EXPECT_EQ(provider.GetColor(kColorNewTabPageOnboardingBannerCardBackground),
              provider.GetColor(ui::kColorSysSurface));
    EXPECT_EQ(
        provider.GetColor(kColorNewTabPageOnboardingBannerPrimaryForeground),
        provider.GetColor(ui::kColorSysOnSurface));
    EXPECT_EQ(
        provider.GetColor(kColorNewTabPageOnboardingBannerSecondaryForeground),
        provider.GetColor(ui::kColorSysOnSurfaceSubtle));
    EXPECT_EQ(provider.GetColor(kColorNewTabPageOnboardingBannerAccent),
              provider.GetColor(ui::kColorSysPrimary));
    EXPECT_EQ(provider.GetColor(kColorNewTabPageOnboardingBannerOutline),
              provider.GetColor(ui::kColorSysTonalOutline));
    EXPECT_EQ(provider.GetColor(
                  kColorNewTabPageOnboardingBannerPrimaryButtonForeground),
              provider.GetColor(ui::kColorSysOnPrimary));
    EXPECT_EQ(provider.GetColor(
                  kColorNewTabPageOnboardingBannerPrimaryButtonHoverBackground),
              provider.GetColor(ui::kColorSysStateHoverOnProminent));
  }
}

TEST_F(MaterialNewTabPageColorMixerTest, LaunchpadErrorColors) {
  for (bool dark_mode : {false, true}) {
    ui::ColorProvider provider;
    ui::ColorProviderKey key;
    if (dark_mode) {
      key.color_mode = ui::ColorProviderKey::ColorMode::kDark;
    }
    AddColorMixers(&provider, key);
    AddChromeColorMixers(&provider, key);

    const SkColor module_bg =
        provider.GetColor(kColorNewTabPageModuleBackground);
    const SkColor error_fg =
        provider.GetColor(kColorNewTabPageModuleLaunchpadErrorForeground);
    EXPECT_EQ(error_fg, provider.GetColor(ui::kColorSysError));
    EXPECT_GE(color_utils::GetContrastRatio(error_fg, module_bg),
              color_utils::kMinimumReadableContrastRatio);
  }
}

TEST_F(MaterialNewTabPageColorMixerTest, DriveHeroColors) {
  for (bool dark_mode : {false, true}) {
    ui::ColorProvider provider;
    ui::ColorProviderKey key;
    if (dark_mode) {
      key.color_mode = ui::ColorProviderKey::ColorMode::kDark;
    }
    AddColorMixers(&provider, key);
    AddChromeColorMixers(&provider, key);

    EXPECT_EQ(provider.GetColor(kColorNewTabPageModuleDriveHeroSheetBackground),
              dark_mode ? SkColorSetRGB(0x18, 0x4A, 0x27)
                        : SkColorSetRGB(0xC4, 0xEE, 0xD0));
    EXPECT_EQ(provider.GetColor(kColorNewTabPageModuleDriveHeroSheetForeground),
              dark_mode ? provider.GetColor(ui::kColorSysOnSurface)
                        : SkColorSetRGB(0x07, 0x27, 0x11));
    EXPECT_EQ(provider.GetColor(kColorNewTabPageModuleDriveHeroOtherBackground),
              provider.GetColor(ui::kColorSysTonalContainer));
    EXPECT_EQ(provider.GetColor(kColorNewTabPageModuleDriveHeroOtherForeground),
              provider.GetColor(ui::kColorSysOnTonalContainer));

    constexpr struct {
      ui::ColorId bg;
      ui::ColorId fg;
    } kPairs[] = {
        {kColorNewTabPageModuleDriveHeroSheetBackground,
         kColorNewTabPageModuleDriveHeroSheetForeground},
        {kColorNewTabPageModuleDriveHeroDocBackground,
         kColorNewTabPageModuleDriveHeroDocForeground},
        {kColorNewTabPageModuleDriveHeroSlideBackground,
         kColorNewTabPageModuleDriveHeroSlideForeground},
        {kColorNewTabPageModuleDriveHeroPdfBackground,
         kColorNewTabPageModuleDriveHeroPdfForeground},
        {kColorNewTabPageModuleDriveHeroOtherBackground,
         kColorNewTabPageModuleDriveHeroOtherForeground},
    };
    for (const auto& pair : kPairs) {
      EXPECT_GE(color_utils::GetContrastRatio(provider.GetColor(pair.fg),
                                              provider.GetColor(pair.bg)),
                color_utils::kMinimumReadableContrastRatio);
    }
  }
}

}  // namespace
