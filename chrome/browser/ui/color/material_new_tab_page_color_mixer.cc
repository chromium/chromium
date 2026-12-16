// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/color/material_new_tab_page_color_mixer.h"

#include "base/logging.h"
#include "base/metrics/field_trial_params.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/color/chrome_color_provider_utils.h"
#include "components/search/ntp_features.h"
#include "ui/color/color_id.h"
#include "ui/color/color_mixer.h"
#include "ui/color/color_provider.h"
#include "ui/color/color_recipe.h"
#include "ui/color/color_transform.h"
#include "ui/gfx/color_palette.h"
#include "ui/gfx/color_utils.h"

namespace {

constexpr SkColor kColorSysSurface_Light = SkColorSetRGB(0xFF, 0xFF, 0xFF);
constexpr SkColor kColorSysSurface1_Light = SkColorSetRGB(0xF8, 0xFA, 0xFD);
constexpr SkColor kColorSysSurface3_Light = SkColorSetRGB(0xEF, 0xF3, 0xFA);
constexpr SkColor kColorSysStateHoverOnSubtle_Light =
    SkColorSetARGB(0x0F, 0x1F, 0x1F, 0x1F);
constexpr SkColor kColorSysStateRippleNeutralOnSubtle_Light =
    SkColorSetARGB(0x14, 0x1F, 0x1F, 0x1F);
constexpr SkColor kColorGemSysColorPrimary_Light =
    SkColorSetRGB(0x0B, 0x57, 0xD0);
constexpr SkColor kColorSysTonalOutline_Light = SkColorSetRGB(0xA8, 0xC7, 0xFA);
constexpr SkColor kColorSysPrimary_Light = SkColorSetRGB(0x0B, 0x57, 0xD0);

constexpr SkColor kColorSysOnSurface_Light = SkColorSetRGB(0x1F, 0x1F, 0x1F);
constexpr SkColor kColorSysOnSurfaceSubtle_Light =
    SkColorSetRGB(0x5E, 0x5E, 0x5E);
}  // namespace

void AddMaterialNewTabPageColorMixer(ui::ColorProvider* provider,
                                     const ui::ColorProviderKey& key) {
  if (!ShouldApplyChromeMaterialOverrides(key)) {
    return;
  }
  const bool dark_mode =
      key.color_mode == ui::ColorProviderKey::ColorMode::kDark;

  ui::ColorMixer& mixer = provider->AddMixer();
  // When adding a new color ID to this mixer, ensure it is ALSO added
  // to the GM2 color mixer.
  // LINT.IfChange
  mixer[kColorNewTabPageActiveBackground] = {
      ui::kColorSysStateRippleNeutralOnSubtle};
  mixer[kColorNewTabPageAddShortcutBackground] = {ui::kColorSysTonalContainer};
  mixer[kColorNewTabPageAddShortcutForeground] = {
      ui::kColorSysOnTonalContainer};
  mixer[kColorNewTabPageAddShortcutBackgroundHovered] = {
      ui::SetAlpha({ui::kColorSysOnSurface}, 0x14)};
  mixer[kColorNewTabPageBackground] = {ui::kColorSysBase};
  mixer[kColorNewTabPageBorder] = {ui::kColorSysBaseContainer};
  mixer[kColorNewTabPageButtonBackground] = {ui::kColorSysTonalContainer};
  mixer[kColorNewTabPageButtonBackgroundHovered] = {
      ui::kColorSysStateHoverOnSubtle};
  mixer[kColorNewTabPageButtonForeground] = {ui::kColorSysOnTonalContainer};

  mixer[kColorNewTabPageControlBackgroundHovered] = {
      ui::kColorSysStateHoverOnSubtle};
  mixer[kColorNewTabPageFocusRing] = {ui::kColorSysStateFocusRing};
  mixer[kColorNewTabPageLink] = {ui::kColorSysPrimary};
  mixer[kColorNewTabPageLogo] = {ui::kColorSysPrimary};

  if (base::FeatureList::IsEnabled(ntp_features::kNtpNextFeatures)) {
    mixer[kColorNewTabPageMostVisitedTileBackground] = {
        ui::kColorSysBaseContainer};
  } else {
    mixer[kColorNewTabPageMostVisitedTileBackground] = {
        ui::kColorSysSurfaceVariant};
  }
  mixer[kColorNewTabPageMostVisitedForeground] = {ui::kColorSysOnSurfaceSubtle};

  mixer[kColorNewTabPageHistoryClustersModuleItemBackground] = {
      ui::kColorSysBaseContainerElevated};

  // Action chips colors.
  mixer[kColorNewTabPageActionChipBackground] = {ui::kColorSysBaseContainer};
  mixer[kColorNewTabPageActionChipBackgroundHover] = {
      ui::kColorSysStateRippleNeutralOnSubtle};

  mixer[kColorNewTabPageActionChipTextTitle] = {ui::kColorSysOnSurface};
  mixer[kColorNewTabPageActionChipTextBody] = {ui::kColorSysOnSurfaceSubtle};
  mixer[kColorNewTabPageActionChipDeepSearchIcon] = {
      ui::kColorSysOnSurfaceSubtle};

  // Isolated Tab colors.
  // The Isolated Tab Page is designed to always remain in light mode.
  mixer[kColorIsolatedTabPageBackground] = {kColorSysSurface_Light};
  mixer[kColorIsolatedTabPageCardBackground] = {kColorSysSurface1_Light};
  mixer[kColorIsolatedTabPageLink] = {kColorSysPrimary_Light};
  mixer[kColorIsolatedTabPageNoticeBorder] = {kColorSysTonalOutline_Light};
  mixer[kColorIsolatedTabPageNoticeIcon] = {SK_ColorBLACK};

  // Threads rail colors.
  mixer[kColorNewTabPageThreadsRailPrimaryFont] = {ui::kColorSysOnSurface};
  mixer[kColorNewTabPageThreadsRailSecondaryFont] = {
      ui::kColorSysOnSurfaceSubtle};
  mixer[kColorNewTabPageThreadsRailBrandPrimaryFont] = {
      kColorNewTabPageThreadsRailPrimaryFont};
  mixer[kColorNewTabPageThreadsRailBrandSecondaryFont] = {
      kColorNewTabPageThreadsRailSecondaryFont};
  mixer[kColorNewTabPageThreadsRailBackground] = {ui::kColorSysBaseContainer};
  mixer[kColorNewTabPageThreadsRailFlyoutMenuBackground] = {
      ui::kColorMenuBackground};
  mixer[kColorNewTabPageThreadsRailContainerBackground] = {
      kColorNewTabPageThreadsRailSurfaceContainer};
  mixer[kColorNewTabPageThreadsRailSurfaceContainer] = {
      ui::kColorSysBaseContainerElevated};
  mixer[kColorNewTabPageThreadsRailSurfaceContainerHigh] = {
      ui::kColorSysSurface2};
  mixer[kColorNewTabPageThreadsRailSurfaceContainerHighest] = {
      ui::kColorSysStateHoverBrightBlendProtection};
  mixer[kColorNewTabPageThreadsRailPrimary] = {
      ui::kColorButtonBackgroundProminent};
  // Use `kColorPrimaryBackground` (`kColorSysSurface` in GM3) rather than
  // `kColorTooltipBackground` because Ash/GTK invert `kColorTooltipBackground`
  // while rail and Search tooltips pair this surface with `PrimaryFont`.
  mixer[kColorNewTabPageThreadsRailTooltipContainer] = {
      ui::kColorPrimaryBackground};
  mixer[kColorNewTabPageThreadsRailHoverBackground] = {
      ui::kColorSysStateHoverOnSubtle};
  mixer[kColorNewTabPageThreadsRailMenuOpenBackground] = {
      kColorNewTabPageThreadsRailHoverBackground};
  mixer[kColorNewTabPageThreadsRailSelectedBackground] = {
      kColorNewTabPageThreadsRailHoverBackground};
  mixer[kColorNewTabPageThreadsRailDivider] = {ui::kColorSysNeutralOutline};
  mixer[kColorNewTabPageThreadsRailScrim] = {ui::kColorSysStateScrim};
  // The loader stacks these colors in several layers. Blend the translucent
  // state colors with the rail background so that the layers do not compound.
  mixer[kColorNewTabPageThreadsRailLoaderBase] =
      ui::GetResultingPaintColor(ui::kColorSysStateHoverBrightBlendProtection,
                                 kColorNewTabPageThreadsRailBackground);
  mixer[kColorNewTabPageThreadsRailLoaderHighlight] =
      ui::GetResultingPaintColor(ui::kColorSysStateRippleNeutralOnProminent,
                                 kColorNewTabPageThreadsRailBackground);
  mixer[kColorNewTabPageThreadsRailScrollbarThumb] = {
      ui::kColorOverlayScrollbarFill};
  mixer[kColorNewTabPageThreadsRailUpdateDot] = {ui::kColorSysPrimary};

  mixer[kColorNewTabPageModuleBackground] = {ui::kColorSysBaseContainer};
  mixer[kColorNewTabPageModuleIconBackground] = {ui::kColorSysNeutralContainer};
  // Styling for Doodle Share Button.
  mixer[kColorNewTabPageDoodleShareButtonBackground] = {
      ui::kColorSysBaseContainer};
  mixer[kColorNewTabPageDoodleShareButtonIcon] = {ui::kColorSysOnSurface};

  mixer[kColorNewTabPageModuleItemBackground] = {
      ui::kColorSysBaseContainerElevated};
  mixer[kColorNewTabPageModuleItemBackgroundHovered] = {
      ui::kColorSysStateHoverBrightBlendProtection};

  mixer[kColorNewTabPageModuleElementDivider] = {ui::kColorSysDivider};
  mixer[kColorNewTabPageModuleContextMenuDivider] = {ui::kColorSysDivider};

  mixer[kColorNewTabPageModuleCalendarEventTimeStatusBackground] = {
      ui::kColorSysNeutralContainer};
  mixer[kColorNewTabPageModuleCalendarAttachmentScrollbarThumb] = {
      ui::kColorSysTonalOutline};
  mixer[kColorNewTabPageModuleCalendarDividerColor] = {ui::kColorSysDivider};

  // Drive module hero card colors.
  mixer[kColorNewTabPageModuleDriveHeroSheetBackground] =
      ui::SelectBasedOnDarkInput(kColorNewTabPageModuleItemBackground,
                                 SkColorSetRGB(0x18, 0x4A, 0x27),
                                 SkColorSetRGB(0xC4, 0xEE, 0xD0));
  mixer[kColorNewTabPageModuleDriveHeroSheetForeground] =
      ui::SelectBasedOnDarkInput(kColorNewTabPageModuleDriveHeroSheetBackground,
                                 ui::kColorSysOnSurface,
                                 SkColorSetRGB(0x07, 0x27, 0x11));
  mixer[kColorNewTabPageModuleDriveHeroDocBackground] =
      ui::SelectBasedOnDarkInput(kColorNewTabPageModuleItemBackground,
                                 SkColorSetRGB(0x1B, 0x3A, 0x6B),
                                 SkColorSetRGB(0xD3, 0xE3, 0xFD));
  mixer[kColorNewTabPageModuleDriveHeroDocForeground] =
      ui::SelectBasedOnDarkInput(kColorNewTabPageModuleDriveHeroDocBackground,
                                 ui::kColorSysOnSurface,
                                 SkColorSetRGB(0x04, 0x1E, 0x49));
  mixer[kColorNewTabPageModuleDriveHeroSlideBackground] =
      ui::SelectBasedOnDarkInput(kColorNewTabPageModuleItemBackground,
                                 SkColorSetRGB(0x4A, 0x38, 0x00),
                                 gfx::kGoogleYellow100);
  mixer[kColorNewTabPageModuleDriveHeroSlideForeground] =
      ui::SelectBasedOnDarkInput(kColorNewTabPageModuleDriveHeroSlideBackground,
                                 ui::kColorSysOnSurface,
                                 SkColorSetRGB(0x2D, 0x1F, 0x00));
  mixer[kColorNewTabPageModuleDriveHeroPdfBackground] =
      ui::SelectBasedOnDarkInput(kColorNewTabPageModuleItemBackground,
                                 SkColorSetRGB(0x5C, 0x1B, 0x18),
                                 SkColorSetRGB(0xF9, 0xDE, 0xDC));
  mixer[kColorNewTabPageModuleDriveHeroPdfForeground] =
      ui::SelectBasedOnDarkInput(kColorNewTabPageModuleDriveHeroPdfBackground,
                                 ui::kColorSysOnSurface,
                                 SkColorSetRGB(0x41, 0x0E, 0x0B));
  mixer[kColorNewTabPageModuleDriveHeroOtherBackground] = {
      ui::kColorSysTonalContainer};
  mixer[kColorNewTabPageModuleDriveHeroOtherForeground] = {
      ui::kColorSysOnTonalContainer};

  mixer[kColorNewTabPageModuleLaunchpadErrorForeground] = {ui::kColorSysError};
  mixer[kColorNewTabPageModuleLaunchpadSuccessBackground] =
      ui::SelectBasedOnDarkInput(
          kColorNewTabPageModuleItemBackground,
          ui::AlphaBlend(gfx::kGoogleGreen300,
                         kColorNewTabPageModuleItemBackground,
                         /* 16% opacity */ 0.16f * SK_AlphaOPAQUE),
          gfx::kGoogleGreen050);
  mixer[kColorNewTabPageModuleLaunchpadSuccessForeground] =
      ui::PickGoogleColorTwoBackgrounds(
          gfx::kGoogleGreen700, kColorNewTabPageModuleBackground,
          kColorNewTabPageModuleLaunchpadSuccessBackground,
          color_utils::kMinimumReadableContrastRatio);

  // Onboarding banner colors.
  mixer[kColorNewTabPageOnboardingBannerBackground] = {
      ui::kColorSysBaseContainer};
  mixer[kColorNewTabPageOnboardingBannerCardBackground] = {
      ui::kColorSysSurface};
  mixer[kColorNewTabPageOnboardingBannerPrimaryForeground] = {
      ui::kColorSysOnSurface};
  mixer[kColorNewTabPageOnboardingBannerSecondaryForeground] = {
      ui::kColorSysOnSurfaceSubtle};
  mixer[kColorNewTabPageOnboardingBannerAccent] = {ui::kColorSysPrimary};
  mixer[kColorNewTabPageOnboardingBannerOutline] = {ui::kColorSysTonalOutline};
  mixer[kColorNewTabPageOnboardingBannerPrimaryButtonForeground] = {
      ui::kColorSysOnPrimary};
  mixer[kColorNewTabPageOnboardingBannerPrimaryButtonHoverBackground] = {
      ui::kColorSysStateHoverOnProminent};

  // Tab group colors.
  mixer[kColorNewTabPageModuleTabGroupsGrey] = {kColorTabGroupBookmarkBarGrey};
  mixer[kColorNewTabPageModuleTabGroupsBlue] = {kColorTabGroupBookmarkBarBlue};
  mixer[kColorNewTabPageModuleTabGroupsRed] = {kColorTabGroupBookmarkBarRed};
  mixer[kColorNewTabPageModuleTabGroupsYellow] = {
      kColorTabGroupBookmarkBarYellow};
  mixer[kColorNewTabPageModuleTabGroupsGreen] = {
      kColorTabGroupBookmarkBarGreen};
  mixer[kColorNewTabPageModuleTabGroupsPink] = {kColorTabGroupBookmarkBarPink};
  mixer[kColorNewTabPageModuleTabGroupsPurple] = {
      kColorTabGroupBookmarkBarPurple};
  mixer[kColorNewTabPageModuleTabGroupsCyan] = {kColorTabGroupBookmarkBarCyan};
  mixer[kColorNewTabPageModuleTabGroupsOrange] = {
      kColorTabGroupBookmarkBarOrange};

  mixer[kColorNewTabPageModuleTabGroupsDotGrey] = {
      kColorTabGroupTabStripFrameActiveGrey};
  mixer[kColorNewTabPageModuleTabGroupsDotBlue] = {
      kColorTabGroupTabStripFrameActiveBlue};
  mixer[kColorNewTabPageModuleTabGroupsDotRed] = {
      kColorTabGroupTabStripFrameActiveRed};
  mixer[kColorNewTabPageModuleTabGroupsDotYellow] = {
      kColorTabGroupTabStripFrameActiveYellow};
  mixer[kColorNewTabPageModuleTabGroupsDotGreen] = {
      kColorTabGroupTabStripFrameActiveGreen};
  mixer[kColorNewTabPageModuleTabGroupsDotPink] = {
      kColorTabGroupTabStripFrameActivePink};
  mixer[kColorNewTabPageModuleTabGroupsDotPurple] = {
      kColorTabGroupTabStripFrameActivePurple};
  mixer[kColorNewTabPageModuleTabGroupsDotOrange] = {
      kColorTabGroupTabStripFrameActiveOrange};

  mixer[kColorNewTabPagePromoBackground] = {ui::kColorSysBase};
  mixer[kColorNewTabPagePrimaryForeground] = {ui::kColorSysOnSurface};
  mixer[kColorNewTabPageSecondaryForeground] = {ui::kColorSysOnSurfaceSubtle};

  // Realbox is at this time always themed light, so we use custom color values
  // defined instead of using GM3 color variables.
  mixer[kColorNewTabPageCommonInputPlaceholder] = {
      SkColorSetARGB(0x60, 0x1F, 0x1F, 0x1F)};
  mixer[kColorNewTabPageRealboxNextIconHover] = {
      kColorSysStateHoverOnSubtle_Light};
#if BUILDFLAG(IS_ANDROID)
  mixer[kColorNewTabPageComposeboxSubmitButtonBackground] = {
      SkColorSetRGB(0x0B, 0x57, 0xD0)};
#else
  if (base::FeatureList::IsEnabled(ntp_features::kEnergyEffect)) {
    mixer[kColorNewTabPageComposeboxSubmitButtonBackground] = {
        SkColorSetRGB(0x33, 0x6E, 0xF3)};
  } else {
    mixer[kColorNewTabPageComposeboxSubmitButtonBackground] = {
        SkColorSetRGB(0x34, 0x6B, 0xF1)};
  }
#endif
  mixer[kColorComposeboxBackground] = {SK_ColorWHITE};
  mixer[kColorComposeboxFileChipSpinner] = {kColorSysPrimary_Light};
  mixer[kColorComposeboxFont] = {dark_mode ? SkColorSetRGB(0xE6, 0xE8, 0xF0)
                                           : SkColorSetRGB(0x0A, 0x0A, 0x0A)};
  mixer[kColorComposeboxFontLight] = {SkColorSetRGB(0x1F, 0x1F, 0x1F)};
  mixer[kColorComposeboxGhostCardBackground] = {
      kColorSysStateRippleNeutralOnSubtle_Light};
  mixer[kColorComposeboxCancelButton] = {dark_mode
                                             ? SkColorSetRGB(0xAD, 0xAF, 0xB8)
                                             : SkColorSetRGB(0x0A, 0x0A, 0x0A)};
  mixer[kColorComposeboxCancelButtonLight] = {ui::kColorRefNeutral30};
  mixer[kColorComposeboxErrorScrimBackground] = {
      dark_mode ? ui::SetAlpha({ui::kColorRefNeutral0}, 0xE6)
                : ui::SetAlpha({SkColorSetRGB(0xFF, 0xFF, 0xFF)}, 0xE6)};
  mixer[kColorComposeboxErrorScrimButtonBackground] = {ui::kColorSysPrimary};
  mixer[kColorComposeboxErrorScrimButtonBackgroundHover] = {
      ui::kColorSysStateHoverOnProminent};
  mixer[kColorComposeboxErrorScrimButtonText] = {ui::kColorSysOnPrimary};
  mixer[kColorComposeboxErrorScrimForeground] = {ui::kColorSysInverseSurface};
  mixer[kColorComposeboxHover] = {dark_mode ? SkColorSetRGB(0x25, 0x26, 0x2E)
                                            : SkColorSetRGB(0xE9, 0xEB, 0xF0)};
  mixer[kColorComposeboxInputIcon] = {ui::kColorRefNeutral30};
  mixer[kColorComposeboxLensButton] = {dark_mode
                                           ? SkColorSetRGB(0xAD, 0xAF, 0xB8)
                                           : SkColorSetRGB(0x0A, 0x0A, 0x0A)};
  mixer[kColorComposeboxOutlineHcm] = {dark_mode
                                           ? SkColorSetRGB(0xFF, 0xFF, 0xFF)
                                           : SkColorSetRGB(0x00, 0x00, 0x00)};
  mixer[kColorComposeboxRecentTabChipOutline] = {kColorSysTonalOutline_Light};
  mixer[kColorComposeboxScrimBackground] = {ui::kColorSysBase};
  mixer[kColorComposeboxSubmitButtonBackground] = {
      SkColorSetRGB(0x0B, 0x50, 0xD0)};
  mixer[kColorComposeboxSuggestionActivity] = {ui::kColorSysOnSurfaceSubtle};
  mixer[kColorComposeboxTabSelectorButtonSelected] = {
      kColorGemSysColorPrimary_Light};
  mixer[kColorComposeboxTypeAhead] = {dark_mode
                                          ? SkColorSetRGB(0xA0, 0xA2, 0xAB)
                                          : SkColorSetRGB(0x56, 0x59, 0x5E)};
  mixer[kColorComposeboxTypeAheadChip] = {
      dark_mode ? SkColorSetRGB(0x4E, 0x50, 0x59)
                : SkColorSetRGB(0xF0, 0xF2, 0xF5)};
  mixer[kColorComposeboxUploadButton] = {ui::kColorRefNeutral10};
  mixer[kColorComposeboxFileChipBackground] = {kColorSysSurface3_Light};
  mixer[kColorComposeboxFileChipFaviconBackground] = {kColorSysSurface_Light};
  mixer[kColorComposeboxFileChipText] = {SkColorSetRGB(0x1F, 0x1F, 0x1F)};
  mixer[kColorComposeboxPdfChipIcon] = {dark_mode
                                            ? SkColorSetRGB(0xAD, 0xAF, 0xB8)
                                            : SkColorSetRGB(0x56, 0x59, 0x5E)};
  mixer[kColorComposeboxFileImageOverlay] = {
      SkColorSetARGB(0x99, 0x00, 0x00, 0x00)};
  mixer[kColorComposeboxFileCarouselDivider] = {
      SkColorSetRGB(0xD3, 0xE3, 0xFD)};
  mixer[kColorComposeboxFileCarouselRemoveButton] = {kColorSysSurface_Light};
  mixer[kColorComposeboxFileCarouselUrl] = {kColorSysOnSurfaceSubtle_Light};
  mixer[kColorComposeboxFileCarouselRemoveGradientStart] = {
      SkColorSetRGB(0xF0, 0xF4, 0xF9)};
  mixer[kColorComposeboxFileCarouselRemoveGradientEnd] = {
      SkColorSetARGB(0x00, 0xF0, 0xF4, 0xF9)};
  mixer[kColorComposeboxContextEntrypointTextDisabled] = {
      SkColorSetARGB(0x60, 0x1F, 0x1F, 0x1F)};
  mixer[kColorComposeboxContextEntrypointHoverBackground] = {
      SkColorSetARGB(0x0F, 0x1F, 0x1F, 0x1F)};
  mixer[kColorComposeboxContextEntrypointBackground] = {
      SkColorSetARGB(0x0F, 0x1F, 0x1F, 0x1F)};
  mixer[kColorComposeboxToolChipBackground] = {
      SkColorSetARGB(0x0F, 0x1F, 0x1F, 0x1F)};
  mixer[kColorComposeboxVoiceButtonHoverBackground] = {
      SkColorSetARGB(0x0F, 0x1F, 0x1F, 0x1F)};
  mixer[kColorComposeboxLensButtonHoverBackground] = {
      SkColorSetARGB(0x0F, 0x1F, 0x1F, 0x1F)};
  mixer[kColorComposeboxLink] = {gfx::kGoogleBlue700};
  mixer[kColorComposeboxAimChipHoverBackground] = {
      kColorSysStateHoverOnSubtle_Light};
  mixer[kColorComposeboxAimChipHoverText] = {kColorSysOnSurface_Light};

  mixer[kColorNewTabPageWallpaperSearchButtonBackground] = {
      ui::kColorSysPrimary};
  mixer[kColorNewTabPageWallpaperSearchButtonBackgroundHovered] = {
      kColorNewTabPageButtonBackgroundHovered};
  mixer[kColorNewTabPageWallpaperSearchButtonForeground] = {
      ui::kColorSysOnPrimary};
  if (base::FeatureList::IsEnabled(ntp_features::kRealboxCr23Theming)) {
    // Steady state theme colors.
    mixer[kColorSearchboxBackground] = {kColorToolbarBackgroundSubtleEmphasis};
    mixer[kColorSearchboxBackgroundHovered] = {
        kColorToolbarBackgroundSubtleEmphasisHovered};
    mixer[kColorSearchboxPlaceholder] = {kColorOmniboxTextDimmed};
    mixer[kColorSearchboxSearchIconBackground] = {kColorOmniboxResultsIcon};
    mixer[kColorSearchboxLensVoiceIconBackground] = {ui::kColorSysPrimary};
    mixer[kColorSearchboxSelectionBackground] = {
        kColorOmniboxSelectionBackground};
    mixer[kColorSearchboxSelectionForeground] = {
        kColorOmniboxSelectionForeground};

    // Expanded state theme colors.
    mixer[kColorSearchboxAnswerIconBackground] = {
        kColorOmniboxAnswerIconGM3Background};
    mixer[kColorSearchboxAnswerIconForeground] = {
        kColorOmniboxAnswerIconGM3Foreground};
    mixer[kColorSearchboxBorder] = {SkColorSetRGB(0xDA, 0xDC, 0xE0)};
    mixer[kColorSearchboxForeground] = {kColorOmniboxText};
    mixer[kColorSearchboxResultsActionChip] = {ui::kColorSysTonalOutline};
    mixer[kColorSearchboxResultsActionChipIcon] = {ui::kColorSysPrimary};
    mixer[kColorSearchboxResultsActionChipFocusOutline] = {
        ui::kColorSysStateFocusRing};
    mixer[kColorSearchboxResultsBackgroundHovered] = {
        kColorOmniboxResultsBackgroundHovered};
    mixer[kColorSearchboxResultsButtonHover] = {
        kColorOmniboxResultsButtonInkDropRowHovered};
    mixer[kColorSearchboxResultsDimSelected] = {
        kColorOmniboxResultsTextDimmedSelected};
    mixer[kColorSearchboxResultsFocusIndicator] = {
        kColorOmniboxResultsFocusIndicator};
    mixer[kColorSearchboxResultsForeground] = {kColorOmniboxText};
    mixer[kColorSearchboxResultsForegroundDimmed] = {kColorOmniboxTextDimmed};
    mixer[kColorSearchboxResultsIcon] = {kColorOmniboxResultsIcon};
    mixer[kColorSearchboxResultsIconSelected] = {kColorOmniboxResultsIcon};
    mixer[kColorSearchboxResultsIconFocusedOutline] = {
        kColorOmniboxResultsButtonIconSelected};
    mixer[kColorSearchboxResultsUrl] = {kColorOmniboxResultsUrl};
    mixer[kColorSearchboxResultsUrlSelected] = {
        kColorOmniboxResultsUrlSelected};
    mixer[kColorSearchboxShadow] =
        ui::SetAlpha(gfx::kGoogleGrey900,
                     (dark_mode ? /* % opacity */ 0.32 : 0.1) * SK_AlphaOPAQUE);

    // This determines weather the realbox expanded state background in dark
    // mode will match the omnibox or not.
    if (dark_mode &&
        !ntp_features::kNtpRealboxCr23ExpandedStateBgMatchesOmnibox.Get()) {
      mixer[kColorSearchboxResultsBackground] = {
          kColorToolbarBackgroundSubtleEmphasis};
    } else {
      mixer[kColorSearchboxResultsBackground] = {
          kColorOmniboxResultsBackground};
    }
  }

  /* NewTabFooter */
  mixer[kColorNewTabFooterBackground] = {ui::kColorSysSurface2};
  mixer[kColorNewTabFooterText] = {ui::kColorSysOnSurface};
  mixer[kColorNewTabFooterLogoBackground] = {ui::kColorSysSurface};
  // LINT.ThenChange(//chrome/browser/ui/color/new_tab_page_color_mixer.cc)
}
