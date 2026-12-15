// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_COLOR_CHROME_COLOR_ID_H_
#define CHROME_BROWSER_UI_COLOR_CHROME_COLOR_ID_H_

#include "build/build_config.h"
#include "components/color/color_id.h"
#include "ui/color/color_id.h"

// TODO(pkasting): Add the rest of the colors.

// clang-format off
#define COMMON_CHROME_COLOR_IDS \
  /* App menu colors. */ \
  /* The kColorAppMenuHighlightSeverityLow color id is used in */ \
  /* color_provider_css_colors_test.ts. If changing the variable name, the */ \
  /* variable name in the test needs to be changed as well. */ \
  E_CPONLY(kColorAppMenuHighlightSeverityLow, kChromeColorsStart, \
           kChromeColorsStart) \
  E_CPONLY(kColorAppMenuHighlightSeverityHigh) \
  E_CPONLY(kColorAppMenuHighlightSeverityMedium) \
  E_CPONLY(kColorAppMenuHighlightDefault) \
  E_CPONLY(kColorAppMenuHighlightPrimary) \
  E_CPONLY(kColorAppMenuExpandedForegroundDefault) \
  E_CPONLY(kColorAppMenuExpandedForegroundPrimary) \
  E_CPONLY(kColorAppMenuChipBackground) \
  E_CPONLY(kColorAppMenuChipBackgroundHovered) \
  E_CPONLY(kColorAppMenuChipForeground) \
  E_CPONLY(kColorAppMenuChipInkDropHover) \
  E_CPONLY(kColorAppMenuChipInkDropRipple) \
  E_CPONLY(kColorAppMenuYourChromeBackground) \
  E_CPONLY(kColorAppMenuYourChromeForeground) \
  E_CPONLY(kColorAppMenuToolsAndActionsBackground) \
  E_CPONLY(kColorAppMenuToolsAndActionsForeground) \
  E_CPONLY(kColorAppMenuBlockButtonBackground) \
  E_CPONLY(kColorAppMenuBlockButtonBackgroundHovered) \
  E_CPONLY(kColorAppMenuBlockButtonBorder) \
  E_CPONLY(kColorAppMenuBlockButtonForeground) \
  E_CPONLY(kColorAppMenuFooterButtonForeground) \
  E_CPONLY(kColorAppMenuFooterButtonForegroundHovered) \
  E_CPONLY(kColorAppMenuFooterButtonBackgroundHovered) \
  E_CPONLY(kColorAppMenuZoomButtonBackground) \
  E_CPONLY(kColorAppMenuZoomButtonHover) \
  E_CPONLY(kColorAppMenuZoomSeparator) \
  E_CPONLY(kColorAppMenuSeparator) \
  /* Actor UI colors.*/ \
  E_CPONLY(kColorActorUiHandoffButtonBackground) \
  E_CPONLY(kColorActorUiHandoffButtonBorder) \
  E_CPONLY(kColorActorUiHandoffButtonForeground) \
  E_CPONLY(kColorActorUiOverlayBorder) \
  E_CPONLY(kColorActorUiOverlayBorderGlow) \
  E_CPONLY(kColorActorUiScrimStart) \
  E_CPONLY(kColorActorUiScrimMiddle) \
  E_CPONLY(kColorActorUiScrimEnd) \
  E_CPONLY(kColorActorUiMagicCursor) \
  E_CPONLY(kColorActorUiChipBackground) \
  E_CPONLY(kColorActorUiChipForeground) \
  /* Content settings activity indicators popup dialog colors */ \
  E_CPONLY(kColorActivityIndicatorForeground) \
  E_CPONLY(kColorActivityIndicatorSubtitleForeground) \
  /* Avatar colors. */ \
  /* TODO(crbug.com/40259490): Refactor the Avatar Button colors as Profile */ \
  /* Menu Button colors. */ \
  E_CPONLY(kColorAvatarButtonHighlightDefault) \
  E_CPONLY(kColorAvatarButtonHighlightGuest) \
  E_CPONLY(kColorAvatarButtonHighlightSyncError) \
  E_CPONLY(kColorAvatarButtonHighlightSyncPaused) \
  E_CPONLY(kColorAvatarButtonHighlightPasskeysLocked) \
  E_CPONLY(kColorAvatarButtonHighlightSigninPaused) \
  E_CPONLY(kColorAvatarButtonHighlightExplicitText) \
  E_CPONLY(kColorAvatarButtonHighlightIncognito) \
  E_CPONLY(kColorAvatarButtonHighlightManagement) \
  E_CPONLY(kColorAvatarButtonHighlightGuestForeground) \
  E_CPONLY(kColorAvatarButtonHighlightDefaultForeground) \
  E_CPONLY(kColorAvatarButtonHighlightSyncErrorForeground) \
  E_CPONLY(kColorAvatarButtonHighlightIncognitoForeground) \
  E_CPONLY(kColorAvatarButtonHighlightManagementForeground) \
  E_CPONLY(kColorAvatarButtonIncognitoHover) \
  E_CPONLY(kColorAvatarButtonNormalRipple) \
  E_CPONLY(kColorAvatarStroke) \
  E_CPONLY(kColorAvatarFillForContrast) \
  E_CPONLY(kColorAvatarRingGradientStart) \
  E_CPONLY(kColorAvatarRingGradientEnd) \
  E_CPONLY(kColorAvatarBadgeWaveBase0) \
  E_CPONLY(kColorAvatarBadgeWaveBase1) \
  E_CPONLY(kColorAvatarBadgeWaveBase2) \
  E_CPONLY(kColorAvatarBadgeWaveBase3) \
  E_CPONLY(kColorAvatarBadgeWaveOverlay0) \
  E_CPONLY(kColorAvatarBadgeWaveOverlay1) \
  E_CPONLY(kColorAvatarBadgeWaveOverlay2) \
  E_CPONLY(kColorAvatarBadgeWaveOverlay3) \
  E_CPONLY(kColorAvatarBadgeShadow) \
  E_CPONLY(kColorAvatarBadgeBackground) \
  /* Bookmark Manager page colors. */ \
  E_CPONLY(kColorBookmarkManagerItemBackgroundSelected) \
  E_CPONLY(kColorBookmarkManagerItemOutline) \
  E_CPONLY(kColorBookmarkManagerItemText) \
  E_CPONLY(kColorBookmarkManagerItemTitle) \
  /* Bookmark bar colors. */ \
  E_CPONLY(kColorBookmarkBarBackground) \
  E_CPONLY(kColorBookmarkBarForeground) \
  E_CPONLY(kColorBookmarkBarForegroundDisabled) \
  E_CPONLY(kColorBookmarkBarSeparator) \
  E_CPONLY(kColorBookmarkBarSeparatorChromeRefresh) \
  E_CPONLY(kColorBookmarkButtonIcon) \
  E_CPONLY(kColorBookmarkDialogTrackPriceIcon) \
  E_CPONLY(kColorBookmarkDialogProductImageBorder) \
  E_CPONLY(kColorBookmarkDragImageBackground) \
  E_CPONLY(kColorBookmarkDragImageCountBackground) \
  E_CPONLY(kColorBookmarkDragImageCountForeground) \
  E_CPONLY(kColorBookmarkDragImageForeground) \
  E_CPONLY(kColorBookmarkDragImageIconBackground) \
  E_CPONLY(kColorBookmarkFavicon) \
  E_CPONLY(kColorBookmarkFolderIcon) \
  /* Window caption colors. */ \
  E_CPONLY(kColorCaptionButtonBackground) \
  /* Captured tab colors. */ \
  E_CPONLY(kColorCapturedTabContentsBorder) \
  /* Cast dialog colors. */ \
  E_CPONLY(kColorCastDialogHelpIcon) \
  /* Signin bubble colors. */ \
  E_CPONLY(kColorChromeSigninBubbleBackground) \
  E_CPONLY(kColorChromeSigninBubbleInfoBackground) \
  /* Batch Upload colors. */ \
  E_CPONLY(kColorBatchUploadBackground) \
  E_CPONLY(kColorBatchUploadDataBackground) \
  E_CPONLY(kColorBatchUploadDataSeparator) \
  /* BNPL Issuer GPay colors */ \
  E_CPONLY(kColorBnplIssuerLabelForeground) \
  E_CPONLY(kColorBnplIssuerLabelForegroundDisabled) \
  E_CPONLY(kColorBnplIssuerLinkedIneligibleBackground) \
  E_CPONLY(kColorBnplIssuerLinkedPillBackground) \
  E_CPONLY(kColorBnplIssuerLinkedPillForeground) \
  E_CPONLY(kColorAutofillPopupDeactivatedBnplForeground) \
  /* Compose colors */ \
  E_CPONLY(kColorComposeDialogBackground) \
  E_CPONLY(kColorComposeDialogDivider) \
  E_CPONLY(kColorComposeDialogError) \
  E_CPONLY(kColorComposeDialogForegroundSubtle) \
  E_CPONLY(kColorComposeDialogLink) \
  E_CPONLY(kColorComposeDialogLogo) \
  E_CPONLY(kColorComposeDialogResultBackground) \
  E_CPONLY(kColorComposeDialogResultForeground) \
  E_CPONLY(kColorComposeDialogResultForegroundWhileLoading) \
  E_CPONLY(kColorComposeDialogResultIcon) \
  E_CPONLY(kColorComposeDialogResultContainerScrollbarThumb) \
  E_CPONLY(kColorComposeDialogScrollbarThumb) \
  E_CPONLY(kColorComposeDialogTitle) \
  E_CPONLY(kColorComposeDialogTextarea) \
  E_CPONLY(kColorComposeDialogTextareaOutline) \
  E_CPONLY(kColorComposeDialogTextareaPlaceholder) \
  E_CPONLY(kColorComposeDialogTextareaReadonlyBackground) \
  E_CPONLY(kColorComposeDialogTextareaReadonlyForeground) \
  E_CPONLY(kColorComposeDialogTextareaIcon) \
  E_CPONLY(kColorComposeDialogSelectOptionDisabled) \
  /* Contextual tasks colors. */ \
  E_CPONLY(kColorContextualTasksBannerPromoBackground) \
  E_CPONLY(kColorContextualTasksBannerPromoText) \
  E_CPONLY(kColorContextualTasksBannerPromoIconBackground) \
  /* Desktop media picker view. */ \
  E_CPONLY(kColorDesktopMediaPickerDescriptionLabel) \
  /* Desktop media tab list colors. */ \
  E_CPONLY(kColorDesktopMediaTabListBorder) \
  E_CPONLY(kColorDesktopMediaTabListPreviewBackground) \
  /* Desktop to iOS promo bubble. */ \
  E_CPONLY(kColorDesktopToIOSPromoFooterSubtitleLabel) \
  /* Download bubble and toolbar button colors. */ \
  E_CPONLY(kColorDownloadItemIconDangerous) \
  E_CPONLY(kColorDownloadItemTextDangerous) \
  E_CPONLY(kColorDownloadItemIconWarning) \
  E_CPONLY(kColorDownloadItemTextWarning) \
  E_CPONLY(kColorDownloadBubbleInfoBackground) \
  E_CPONLY(kColorDownloadBubbleInfoIcon) \
  E_CPONLY(kColorDownloadBubbleRowHover) \
  E_CPONLY(kColorDownloadBubbleShowAllDownloadsIcon) \
  E_CPONLY(kColorDownloadBubblePrimaryIcon) \
  E_CPONLY(kColorDownloadToolbarButtonActive) \
  E_CPONLY(kColorDownloadToolbarButtonAnimationBackground) \
  E_CPONLY(kColorDownloadToolbarButtonAnimationForeground) \
  E_CPONLY(kColorDownloadToolbarButtonInactive) \
  E_CPONLY(kColorDownloadToolbarButtonRingBackground) \
  /* Download History WebUI colors. */ \
  E_CPONLY(kColorDownloadManagerItemError) \
  E_CPONLY(kColorDownloadManagerItemBackground) \
  E_CPONLY(kColorDownloadManagerItemBackgroundInactive) \
  E_CPONLY(kColorDownloadManagerProgress) \
  /* Extension colors. */ \
  E_CPONLY(kColorExtensionDialogBackground) \
  E_CPONLY(kColorExtensionIconBadgeBackgroundDefault) \
  E_CPONLY(kColorExtensionIconDecorationAmbientShadow) \
  E_CPONLY(kColorExtensionIconDecorationBackground) \
  E_CPONLY(kColorExtensionIconDecorationKeyShadow) \
  E_CPONLY(kColorExtensionMenuIcon) \
  E_CPONLY(kColorExtensionMenuIconDisabled) \
  E_CPONLY(kColorExtensionMenuPinButtonIcon) \
  E_CPONLY(kColorExtensionMenuPinButtonIconDisabled) \
  E_CPONLY(kColorExtensionsMenuContainerBackground) \
  E_CPONLY(kColorExtensionsMenuText) \
  E_CPONLY(kColorExtensionsMenuSecondaryText) \
  /* Extension manager WebUI colors. */ \
  E_CPONLY(kColorExtensionManagerHighlightText) \
  /* Feature Promo bubble colors. */ \
  E_CPONLY(kColorFeaturePromoBubbleBackground) \
  E_CPONLY(kColorFeaturePromoBubbleButtonBorder) \
  E_CPONLY(kColorFeaturePromoBubbleCloseButtonInkDrop) \
  E_CPONLY(kColorFeaturePromoBubbleDefaultButtonBackground) \
  E_CPONLY(kColorFeaturePromoBubbleDefaultButtonForeground) \
  E_CPONLY(kColorFeaturePromoBubbleForeground) \
  /* Feature Showcase colors. */ \
  E_CPONLY(kColorFeatureShowcaseStepperCheck) \
  E_CPONLY(kColorFeatureShowcaseStepperDot) \
  E_CPONLY(kColorFeatureShowcaseThemePickerWrapperBackground) \
  E_CPONLY(kColorFeatureShowcaseThemePickerBackground) \
  E_CPONLY(kColorFeatureShowcaseThemeColorBorder) \
  E_CPONLY(kColorFeatureLensPromoBubbleBackground) \
  E_CPONLY(kColorFeatureLensPromoBubbleForeground) \
  /* Find bar colors. */ \
  E_CPONLY(kColorFindBarBackground) \
  E_CPONLY(kColorFindBarButtonIcon) \
  E_CPONLY(kColorFindBarButtonIconHovered) \
  E_CPONLY(kColorFindBarButtonIconDisabled) \
  E_CPONLY(kColorFindBarForeground) \
  E_CPONLY(kColorFindBarMatchCount) \
  /* Flying Indicator colors. */ \
  E_CPONLY(kColorFlyingIndicatorBackground) \
  E_CPONLY(kColorFlyingIndicatorForeground) \
  /* Default accessibility focus highlight. */ \
  E_CPONLY(kColorFocusHighlightDefault) \
  /* Frame caption colors. */ \
  E_CPONLY(kColorFrameCaptionActive) \
  E_CPONLY(kColorFrameCaptionInactive) \
  /* History colors. */ \
  E_CPONLY(kColorHistoryPageBookmarkStar) \
  E_CPONLY(kColorHistoryPageSeparator) \
  E_CPONLY(kColorHistoryPageText) \
  /* History embedding colors. */ \
  E_CPONLY(kColorHistoryEmbeddingsBackground) \
  E_CPONLY(kColorHistoryEmbeddingsDivider) \
  E_CPONLY(kColorHistoryEmbeddingsForeground) \
  E_CPONLY(kColorHistoryEmbeddingsForegroundSubtle) \
  E_CPONLY(kColorHistoryEmbeddingsImageBackground) \
  E_CPONLY(kColorHistoryEmbeddingsImageBackgroundGradientEnd) \
  E_CPONLY(kColorHistoryEmbeddingsImageBackgroundGradientStart) \
  /* InfoBar colors. */ \
  E_CPONLY(kColorInfoBarBackground) \
  E_CPONLY(kColorInfoBarButtonIcon) \
  E_CPONLY(kColorInfoBarButtonIconDisabled) \
  E_CPONLY(kColorInfoBarButtonIconHovered) \
  E_CPONLY(kColorInfoBarContentAreaSeparator) \
  E_CPONLY(kColorInfoBarForeground) \
  E_CPONLY(kColorInfoBarQueuedCountPillForeground) \
  /* There is also a kColorInfoBarIcon in /ui/color/color_id.h */ \
  /* Intent Picker colors. */ \
  E_CPONLY(kColorIntentPickerItemBackgroundHovered) \
  E_CPONLY(kColorIntentPickerItemBackgroundSelected) \
  /* Isolated Tab Page colors. */ \
  E_CPONLY(kColorIsolatedTabPageBackground) \
  E_CPONLY(kColorIsolatedTabPageCardBackground) \
  E_CPONLY(kColorIsolatedTabPageLink) \
  E_CPONLY(kColorIsolatedTabPageNoticeBorder) \
  E_CPONLY(kColorIsolatedTabPageNoticeIcon) \
  /* Glic colors */ \
  E_CPONLY(kColorGlicBackground) \
  E_CPONLY(kColorGlicModalBackground) \
  E_CPONLY(kColorGlicModalForeground) \
  E_CPONLY(kColorGlicPlaceholderElem) \
  E_CPONLY(kColorGlicActiveTabUnderlineGradient1) \
  E_CPONLY(kColorGlicActiveTabUnderlineGradient2) \
  E_CPONLY(kColorGlicActiveTabUnderlineGradient3) \
  E_CPONLY(kColorGlicInactiveTabUnderlineGradient1) \
  E_CPONLY(kColorGlicInactiveTabUnderlineGradient2) \
  E_CPONLY(kColorGlicInactiveTabUnderlineGradient3) \
  E_CPONLY(kColorGlicSelectionOverlayToast) \
  E_CPONLY(kColorGlicSelectionOverlayToastCancelButton) \
  /* Hover Button colors */ \
  E_CPONLY(kColorHoverButtonBackgroundHovered) \
  /* Lens overlay colors. */ \
  E_CPONLY(kColorLensOverlayToastBackground) \
  E_CPONLY(kColorLensOverlayToastButtonBorder) \
  E_CPONLY(kColorLensOverlayToastForeground) \
  /* Location bar colors. */ \
  E_CPONLY(kColorLocationBarBackground) \
  E_CPONLY(kColorLocationBarBackgroundHovered) \
  E_CPONLY(kColorLocationBarBorder) \
  E_CPONLY(kColorLocationBarBorderOnMismatch) \
  E_CPONLY(kColorLocationBarBorderOpaque) \
  E_CPONLY(kColorLocationBarClearAllButtonIcon) \
  E_CPONLY(kColorLocationBarClearAllButtonIconDisabled) \
  /* Media router colors. */ \
  E_CPONLY(kColorMediaRouterIconActive) \
  E_CPONLY(kColorMediaRouterIconWarning) \
  /* Multi contents view colors. */ \
  E_CPONLY(kColorMultiContentsViewActiveContentOutline) \
  E_CPONLY(kColorMultiContentsViewInactiveContentOutline) \
  E_CPONLY(kColorMultiContentsViewHighlightContentOutline) \
  E_CPONLY(kColorMultiContentsViewMiniToolbarForeground) \
  /* cr-nav-menu-item colors. */ \
  E_CPONLY(kColorNavMenuItem) \
  E_CPONLY(kColorNavMenuItemSelected) \
  E_CPONLY(kColorNavMenuItemBackgroundHover) \
  E_CPONLY(kColorNavMenuItemBackgroundSelected) \
  /* New tab button colors. */ \
  E_CPONLY(kColorNewTabButtonForegroundFrameActive) \
  E_CPONLY(kColorNewTabButtonForegroundFrameInactive) \
  E_CPONLY(kColorNewTabButtonBackgroundFrameActive) \
  E_CPONLY(kColorNewTabButtonBackgroundFrameInactive) \
  E_CPONLY(kColorNewTabButtonFocusRing) \
  E_CPONLY(kColorNewTabButtonInkDropFrameActive) \
  E_CPONLY(kColorNewTabButtonInkDropFrameInactive) \
  E_CPONLY(kColorTabStripComboButtonSeparator) \
  E_CPONLY(kColorTabStripControlButtonInkDrop) \
  E_CPONLY(kColorTabStripControlButtonInkDropFrameInactive) \
  E_CPONLY(kColorTabStripControlButtonInkDropRipple) \
  E_CPONLY(kColorTabStripControlButtonInkDropRippleFrameInactive) \
  /* New tab button colors for ChromeRefresh.*/ \
  /* TODO (crbug.com/40883407) remove when theming works */ \
  E_CPONLY(kColorNewTabButtonCRForegroundFrameActive) \
  E_CPONLY(kColorNewTabButtonCRForegroundFrameInactive) \
  E_CPONLY(kColorNewTabButtonCRBackgroundFrameActive) \
  E_CPONLY(kColorNewTabButtonCRBackgroundFrameInactive) \
  /* New Tab Page colors. */ \
  E_CPONLY(kColorNewTabPageActionButtonBackground) \
  E_CPONLY(kColorNewTabPageActionButtonBorder) \
  E_CPONLY(kColorNewTabPageActionButtonBorderHovered) \
  E_CPONLY(kColorNewTabPageActionButtonForeground) \
  E_CPONLY(kColorNewTabPageActiveBackground) \
  E_CPONLY(kColorNewTabPageAddShortcutBackground) \
  E_CPONLY(kColorNewTabPageAddShortcutForeground) \
  E_CPONLY(kColorNewTabPageAddShortcutBackgroundHovered) \
  E_CPONLY(kColorNewTabPageAttributionForeground) \
  E_CPONLY(kColorNewTabPageBackground) \
  E_CPONLY(kColorNewTabPageBackgroundOverride) \
  E_CPONLY(kColorNewTabPageBorder) \
  E_CPONLY(kColorNewTabPageButtonBackground) \
  E_CPONLY(kColorNewTabPageButtonBackgroundHovered) \
  E_CPONLY(kColorNewTabPageButtonForeground) \
  E_CPONLY(kColorNewTabPageCartModuleDiscountChipBackground) \
  E_CPONLY(kColorNewTabPageCartModuleDiscountChipForeground) \
  E_CPONLY(kColorNewTabPageActionChipTextBody) \
  E_CPONLY(kColorNewTabPageActionChipTextTitle) \
  E_CPONLY(kColorNewTabPageActionChipDeepSearchIcon) \
  E_CPONLY(kColorNewTabPageThreadsRailBackground) \
  E_CPONLY(kColorNewTabPageThreadsRailBrandPrimaryFont) \
  E_CPONLY(kColorNewTabPageThreadsRailBrandSecondaryFont) \
  E_CPONLY(kColorNewTabPageThreadsRailContainerBackground) \
  E_CPONLY(kColorNewTabPageThreadsRailDivider) \
  E_CPONLY(kColorNewTabPageThreadsRailFlyoutMenuBackground) \
  E_CPONLY(kColorNewTabPageThreadsRailHoverBackground) \
  E_CPONLY(kColorNewTabPageThreadsRailLoaderBase) \
  E_CPONLY(kColorNewTabPageThreadsRailLoaderHighlight) \
  E_CPONLY(kColorNewTabPageThreadsRailMenuOpenBackground) \
  E_CPONLY(kColorNewTabPageThreadsRailPrimary) \
  E_CPONLY(kColorNewTabPageThreadsRailPrimaryFont) \
  E_CPONLY(kColorNewTabPageThreadsRailScrim) \
  E_CPONLY(kColorNewTabPageThreadsRailScrollbarThumb) \
  E_CPONLY(kColorNewTabPageThreadsRailSecondaryFont) \
  E_CPONLY(kColorNewTabPageThreadsRailSelectedBackground) \
  E_CPONLY(kColorNewTabPageThreadsRailSurfaceContainer) \
  E_CPONLY(kColorNewTabPageThreadsRailSurfaceContainerHigh) \
  E_CPONLY(kColorNewTabPageThreadsRailSurfaceContainerHighest) \
  E_CPONLY(kColorNewTabPageThreadsRailTooltipContainer) \
  E_CPONLY(kColorNewTabPageThreadsRailUpdateDot) \
  E_CPONLY(kColorNewTabPageChipBackground) \
  E_CPONLY(kColorNewTabPageChipForeground) \
  E_CPONLY(kColorNewTabPageComposeboxSubmitButtonBackground) \
  E_CPONLY(kColorComposeboxBackground) \
  E_CPONLY(kColorComposeboxFileChipSpinner) \
  E_CPONLY(kColorComposeboxFont) \
  E_CPONLY(kColorComposeboxFontLight) \
  E_CPONLY(kColorComposeboxGhostCardBackground) \
  E_CPONLY(kColorComposeboxCancelButton) \
  E_CPONLY(kColorComposeboxCancelButtonLight) \
  E_CPONLY(kColorComposeboxErrorScrimBackground) \
  E_CPONLY(kColorComposeboxErrorScrimButtonBackground) \
  E_CPONLY(kColorComposeboxErrorScrimButtonBackgroundHover) \
  E_CPONLY(kColorComposeboxErrorScrimButtonText) \
  E_CPONLY(kColorComposeboxErrorScrimForeground) \
  E_CPONLY(kColorComposeboxHover) \
  E_CPONLY(kColorComposeboxInputIcon) \
  E_CPONLY(kColorComposeboxLensButton) \
  E_CPONLY(kColorComposeboxOutlineHcm) \
  E_CPONLY(kColorComposeboxRecentTabChipOutline) \
  E_CPONLY(kColorComposeboxScrimBackground) \
  E_CPONLY(kColorComposeboxSubmitButtonBackground) \
  E_CPONLY(kColorComposeboxSuggestionActivity) \
  E_CPONLY(kColorComposeboxTabSelectorButtonSelected) \
  E_CPONLY(kColorComposeboxTypeAhead) \
  E_CPONLY(kColorComposeboxTypeAheadChip) \
  E_CPONLY(kColorComposeboxUploadButton) \
  E_CPONLY(kColorComposeboxFileChipBackground) \
  E_CPONLY(kColorComposeboxFileChipFaviconBackground) \
  E_CPONLY(kColorComposeboxFileChipText) \
  E_CPONLY(kColorComposeboxPdfChipIcon) \
  E_CPONLY(kColorComposeboxFileImageOverlay) \
  E_CPONLY(kColorComposeboxFileCarouselDivider) \
  E_CPONLY(kColorComposeboxFileCarouselRemoveButton) \
  E_CPONLY(kColorComposeboxFileCarouselRemoveGradientStart) \
  E_CPONLY(kColorComposeboxFileCarouselRemoveGradientEnd) \
  E_CPONLY(kColorComposeboxFileCarouselUrl) \
  E_CPONLY(kColorComposeboxContextEntrypointTextDisabled) \
  E_CPONLY(kColorComposeboxContextEntrypointHoverBackground) \
  E_CPONLY(kColorComposeboxContextEntrypointBackground) \
  E_CPONLY(kColorComposeboxLensButtonHoverBackground) \
  E_CPONLY(kColorComposeboxLink) \
  E_CPONLY(kColorComposeboxToolChipBackground) \
  E_CPONLY(kColorComposeboxVoiceButtonHoverBackground) \
  E_CPONLY(kColorComposeboxAimChipHoverBackground) \
  E_CPONLY(kColorComposeboxAimChipHoverText) \
  E_CPONLY(kColorNewTabPageCommonInputPlaceholder) \
  E_CPONLY(kColorNewTabPageControlBackgroundHovered) \
  E_CPONLY(kColorNewTabPageControlBackgroundSelected) \
  E_CPONLY(kColorNewTabPageFirstRunBackground) \
  E_CPONLY(kColorNewTabPageFocusRing) \
  E_CPONLY(kColorNewTabPageHeader) \
  E_CPONLY(kColorNewTabPageHistoryClustersModuleItemBackground) \
  E_CPONLY(kColorNewTabPagePromoBackground) \
  E_CPONLY(kColorNewTabPagePromoImageBackground) \
  E_CPONLY(kColorNewTabPageIconButtonBackground) \
  E_CPONLY(kColorNewTabPageIconButtonBackgroundActive) \
  E_CPONLY(kColorNewTabPageLink) \
  E_CPONLY(kColorNewTabPageLogo) \
  E_CPONLY(kColorNewTabPageLogoUnthemedDark) \
  E_CPONLY(kColorNewTabPageLogoUnthemedLight) \
  E_CPONLY(kColorNewTabPageMenuInnerShadow) \
  E_CPONLY(kColorNewTabPageMenuOuterShadow) \
  E_CPONLY(kColorNewTabPageMicBorderColor) \
  E_CPONLY(kColorNewTabPageMicIconColor) \
  E_CPONLY(kColorNewTabPageModuleControlBorder) \
  E_CPONLY(kColorNewTabPageModuleContextMenuDivider) \
  E_CPONLY(kColorNewTabPageModuleBackground) \
  E_CPONLY(kColorNewTabPageModuleCalendarEventTimeStatusBackground) \
  E_CPONLY(kColorNewTabPageModuleCalendarAttachmentScrollbarThumb) \
  E_CPONLY(kColorNewTabPageModuleCalendarDividerColor) \
  E_CPONLY(kColorNewTabPageModuleDriveHeroDocBackground) \
  E_CPONLY(kColorNewTabPageModuleDriveHeroDocForeground) \
  E_CPONLY(kColorNewTabPageModuleDriveHeroOtherBackground) \
  E_CPONLY(kColorNewTabPageModuleDriveHeroOtherForeground) \
  E_CPONLY(kColorNewTabPageModuleDriveHeroPdfBackground) \
  E_CPONLY(kColorNewTabPageModuleDriveHeroPdfForeground) \
  E_CPONLY(kColorNewTabPageModuleDriveHeroSheetBackground) \
  E_CPONLY(kColorNewTabPageModuleDriveHeroSheetForeground) \
  E_CPONLY(kColorNewTabPageModuleDriveHeroSlideBackground) \
  E_CPONLY(kColorNewTabPageModuleDriveHeroSlideForeground) \
  E_CPONLY(kColorNewTabPageModuleIconBackground) \
  E_CPONLY(kColorNewTabPageModuleElementDivider) \
  E_CPONLY(kColorNewTabPageModuleIconContainerBackground) \
  E_CPONLY(kColorNewTabPageModuleItemBackground) \
  E_CPONLY(kColorNewTabPageModuleItemBackgroundHovered) \
  E_CPONLY(kColorNewTabPageModuleLaunchpadErrorForeground) \
  E_CPONLY(kColorNewTabPageModuleLaunchpadSuccessBackground) \
  E_CPONLY(kColorNewTabPageModuleLaunchpadSuccessForeground) \
  E_CPONLY(kColorNewTabPageModuleScrollButtonBackground) \
  E_CPONLY(kColorNewTabPageModuleScrollButtonBackgroundHovered) \
  E_CPONLY(kColorNewTabPageModuleTabGroupsGrey) \
  E_CPONLY(kColorNewTabPageModuleTabGroupsBlue) \
  E_CPONLY(kColorNewTabPageModuleTabGroupsRed) \
  E_CPONLY(kColorNewTabPageModuleTabGroupsYellow) \
  E_CPONLY(kColorNewTabPageModuleTabGroupsGreen) \
  E_CPONLY(kColorNewTabPageModuleTabGroupsPink) \
  E_CPONLY(kColorNewTabPageModuleTabGroupsPurple) \
  E_CPONLY(kColorNewTabPageModuleTabGroupsCyan) \
  E_CPONLY(kColorNewTabPageModuleTabGroupsOrange) \
  E_CPONLY(kColorNewTabPageModuleTabGroupsDotGrey) \
  E_CPONLY(kColorNewTabPageModuleTabGroupsDotBlue) \
  E_CPONLY(kColorNewTabPageModuleTabGroupsDotRed) \
  E_CPONLY(kColorNewTabPageModuleTabGroupsDotYellow) \
  E_CPONLY(kColorNewTabPageModuleTabGroupsDotGreen) \
  E_CPONLY(kColorNewTabPageModuleTabGroupsDotPink) \
  E_CPONLY(kColorNewTabPageModuleTabGroupsDotPurple) \
  E_CPONLY(kColorNewTabPageModuleTabGroupsDotCyan) \
  E_CPONLY(kColorNewTabPageModuleTabGroupsDotOrange) \
  E_CPONLY(kColorNewTabPageMostVisitedForeground) \
  E_CPONLY(kColorNewTabPageMostVisitedTileBackground) \
  E_CPONLY(kColorNewTabPageMostVisitedTileBackgroundThemed) \
  E_CPONLY(kColorNewTabPageMostVisitedTileBackgroundUnthemed) \
  E_CPONLY(kColorNewTabPageOnboardingBannerAccent) \
  E_CPONLY(kColorNewTabPageOnboardingBannerBackground) \
  E_CPONLY(kColorNewTabPageOnboardingBannerCardBackground) \
  E_CPONLY(kColorNewTabPageOnboardingBannerOutline) \
  E_CPONLY(kColorNewTabPageOnboardingBannerPrimaryButtonForeground) \
  E_CPONLY(kColorNewTabPageOnboardingBannerPrimaryButtonHoverBackground) \
  E_CPONLY(kColorNewTabPageOnboardingBannerPrimaryForeground) \
  E_CPONLY(kColorNewTabPageOnboardingBannerSecondaryForeground) \
  E_CPONLY(kColorNewTabPageOnThemeForeground) \
  E_CPONLY(kColorNewTabPageOverlayBackground) \
  E_CPONLY(kColorNewTabPageOverlayForeground) \
  E_CPONLY(kColorNewTabPageOverlaySecondaryForeground) \
  E_CPONLY(kColorNewTabPagePrimaryForeground) \
  E_CPONLY(kColorNewTabPageRealboxNextIconHover) \
  E_CPONLY(kColorNewTabPageSearchBoxBackground) \
  E_CPONLY(kColorNewTabPageSearchBoxBackgroundHovered) \
  E_CPONLY(kColorNewTabPageSearchBoxResultsTextDimmedSelected) \
  E_CPONLY(kColorNewTabPageSecondaryForeground) \
  E_CPONLY(kColorNewTabPageSectionBorder) \
  E_CPONLY(kColorNewTabPageTagBackground) \
  E_CPONLY(kColorNewTabPageText) \
  E_CPONLY(kColorNewTabPageTextUnthemed) \
  E_CPONLY(kColorNewTabPageTextLight) \
  E_CPONLY(kColorNewTabPageWallpaperSearchButtonBackground) \
  E_CPONLY(kColorNewTabPageWallpaperSearchButtonBackgroundHovered) \
  E_CPONLY(kColorNewTabPageWallpaperSearchButtonForeground) \
  /* New Tab Page Colors for Doodle Share Button. */ \
  E_CPONLY(kColorNewTabPageDoodleShareButtonBackground) \
  E_CPONLY(kColorNewTabPageDoodleShareButtonIcon) \
  /* New Tab Footer colors. */ \
  E_CPONLY(kColorNewTabFooterBackground) \
  E_CPONLY(kColorNewTabFooterText) \
  E_CPONLY(kColorNewTabFooterLogoBackground) \
  /* Omnibox colors. */ \
  E_CPONLY(kColorOmniboxActionIcon) \
  E_CPONLY(kColorOmniboxActionIconHover) \
  E_CPONLY(kColorOmniboxActionIconInactive) \
  E_CPONLY(kColorOmniboxAnswerIconGM3Background) \
  E_CPONLY(kColorOmniboxAnswerIconGM3Foreground) \
  E_CPONLY(kColorOmniboxBubbleOutline) \
  E_CPONLY(kColorOmniboxChipInUseActivityIndicatorBackground) \
  E_CPONLY(kColorOmniboxChipInUseActivityIndicatorForeground) \
  E_CPONLY(kColorOmniboxChipBackground) \
  E_CPONLY(kColorOmniboxChipBlockedActivityIndicatorBackground) \
  E_CPONLY(kColorOmniboxChipBlockedActivityIndicatorForeground) \
  E_CPONLY(kColorOmniboxChipForegroundLowVisibility) \
  E_CPONLY(kColorOmniboxChipForegroundNormalVisibility) \
  E_CPONLY(kColorOmniboxChipInkDropHover) \
  E_CPONLY(kColorOmniboxChipInkDropRipple) \
  E_CPONLY(kColorOmniboxChipOnSystemBlockedActivityIndicatorBackground) \
  E_CPONLY(kColorOmniboxChipOnSystemBlockedActivityIndicatorForeground) \
  E_CPONLY(kColorOmniboxComposeboxChipBackground) \
  E_CPONLY(kColorOmniboxComposeboxContextEntrypointBackground) \
  E_CPONLY(kColorOmniboxComposeboxDivider) \
  E_CPONLY(kColorOmniboxComposeboxFaviconBackground) \
  E_CPONLY(kColorOmniboxComposeboxFileThumbnailOverlay) \
  E_CPONLY(kColorOmniboxComposeboxFileThumbnailOverlayIcon) \
  E_CPONLY(kColorOmniboxComposeboxPrimaryAction) \
  E_CPONLY(kColorOmniboxComposeboxSubmitButtonBackground) \
  E_CPONLY(kColorOmniboxComposeboxSubmitButtonEnergy) \
  E_CPONLY(kColorOmniboxComposeboxSubmitButtonIcon) \
  E_CPONLY(kColorOmniboxContextEntrypointHoverBackground) \
  E_CPONLY(kColorOmniboxContextEntrypointText) \
  E_CPONLY(kColorOmniboxForegroundDisabled) \
  E_CPONLY(kColorOmniboxIconBackground) \
  E_CPONLY(kColorOmniboxIconBackgroundTonal) \
  E_CPONLY(kColorOmniboxIconForeground) \
  E_CPONLY(kColorOmniboxIconForegroundTonal) \
  E_CPONLY(kColorOmniboxIconForegroundTonalInactive) \
  E_CPONLY(kColorOmniboxIconHover) \
  E_CPONLY(kColorOmniboxIconPressed) \
  E_CPONLY(kColorOmniboxIntentChipBackground) \
  E_CPONLY(kColorOmniboxIntentChipIcon) \
  E_CPONLY(kColorOmniboxKeywordSelected) \
  E_CPONLY(kColorOmniboxKeywordSeparator) \
  E_CPONLY(kColorOmniboxResultsBackground) \
  E_CPONLY(kColorOmniboxResultsBackgroundHovered) \
  E_CPONLY(kColorOmniboxResultsBackgroundHoverOverlay) \
  E_CPONLY(kColorOmniboxResultsBackgroundSelected) \
  E_CPONLY(kColorOmniboxResultsBackgroundIph) \
  E_CPONLY(kColorOmniboxResultsButtonBorder) \
  E_CPONLY(kColorOmniboxResultsButtonIcon) \
  E_CPONLY(kColorOmniboxResultsButtonIconSelected) \
  E_CPONLY(kColorOmniboxResultsButtonInkDrop) \
  E_CPONLY(kColorOmniboxResultsButtonInkDropRowHovered) \
  E_CPONLY(kColorOmniboxResultsButtonInkDropRowSelected) \
  E_CPONLY(kColorOmniboxResultsButtonInkDropSelected) \
  E_CPONLY(kColorOmniboxResultsButtonInkDropSelectedRowHovered) \
  E_CPONLY(kColorOmniboxResultsButtonInkDropSelectedRowSelected) \
  E_CPONLY(kColorOmniboxResultsChipBackground) \
  E_CPONLY(kColorOmniboxResultsFocusIndicator) \
  E_CPONLY(kColorOmniboxResultsIcon) \
  E_CPONLY(kColorOmniboxResultsIconGM3Background) \
  E_CPONLY(kColorOmniboxResultsIconSelected) \
  E_CPONLY(kColorOmniboxResultsIconHovered) \
  E_CPONLY(kColorOmniboxResultsStarterPackIcon) \
  E_CPONLY(kColorOmniboxResultsTextAnswer) \
  E_CPONLY(kColorOmniboxResultsTextDimmed) \
  E_CPONLY(kColorOmniboxResultsTextDimmedSelected) \
  E_CPONLY(kColorOmniboxResultsTextNegative) \
  E_CPONLY(kColorOmniboxResultsTextNegativeSelected) \
  E_CPONLY(kColorOmniboxResultsTextPositive) \
  E_CPONLY(kColorOmniboxResultsTextPositiveSelected) \
  E_CPONLY(kColorOmniboxResultsTextSecondary) \
  E_CPONLY(kColorOmniboxResultsTextSecondarySelected) \
  E_CPONLY(kColorOmniboxResultsTextSelected) \
  E_CPONLY(kColorOmniboxResultsUrl) \
  E_CPONLY(kColorOmniboxResultsUrlSelected) \
  E_CPONLY(kColorOmniboxSecurityChipDangerous) \
  E_CPONLY(kColorOmniboxSecurityChipDangerousBackground) \
  E_CPONLY(kColorOmniboxSecurityChipDefault) \
  E_CPONLY(kColorOmniboxSecurityChipInkDropHover) \
  E_CPONLY(kColorOmniboxSecurityChipInkDropRipple) \
  E_CPONLY(kColorOmniboxSecurityChipSecure) \
  E_CPONLY(kColorOmniboxSecurityChipText) \
  E_CPONLY(kColorOmniboxSelectionBackground) \
  E_CPONLY(kColorOmniboxSelectionForeground) \
  E_CPONLY(kColorOmniboxSuperGIconBackground) \
  E_CPONLY(kColorOmniboxText) \
  E_CPONLY(kColorOmniboxTextDimmed) \
  /* Organizer Panel colors. */ \
  E_CPONLY(kColorOrganizerPanelBackground) \
  E_CPONLY(kColorOrganizerPanelDivider) \
  E_CPONLY(kColorOrganizerPanelForeground) \
  E_CPONLY(kColorOrganizerPanelForegroundSubtle) \
  /* Page Info colors */ \
  E_CPONLY(kColorPageInfoChosenObjectDeleteButtonIcon) \
  E_CPONLY(kColorPageInfoChosenObjectDeleteButtonIconDisabled) \
  E_CPONLY(kColorPageInfoForeground) \
  E_CPONLY(kColorPageInfoSubtitleForeground) \
  E_CPONLY(kColorPageInfoPermissionBlockedOnSystemLevelDisabled) \
  E_CPONLY(kColorPageInfoPermissionUsedIcon) \
  /* Parent access local web approval dialog colors */ \
  E_CPONLY(kColorParentAccessViewLocalWebApprovalBackground) \
  /* Payments colors. */ \
  E_CPONLY(kColorPaymentsFeedbackTipBackground) \
  E_CPONLY(kColorPaymentsFeedbackTipBorder) \
  E_CPONLY(kColorPaymentsFeedbackTipForeground) \
  E_CPONLY(kColorPaymentsFeedbackTipIcon) \
  E_CPONLY(kColorPaymentsGooglePayLogo) \
  E_CPONLY(kColorPaymentsPromoCodeBackground) \
  E_CPONLY(kColorPaymentsPromoCodeForeground) \
  E_CPONLY(kColorPaymentsPromoCodeForegroundHovered) \
  E_CPONLY(kColorPaymentsPromoCodeForegroundPressed) \
  E_CPONLY(kColorPaymentsPromoCodeInkDrop) \
  E_CPONLY(kColorPaymentsRequestBackArrowButtonIcon) \
  E_CPONLY(kColorPaymentsRequestBackArrowButtonIconDisabled) \
  E_CPONLY(kColorPaymentsRequestRowBackgroundHighlighted) \
  /* Permission Prompt colors. */ \
  E_CPONLY(kColorPermissionPromptRequestText) \
   /* Performance Intervention colors. */ \
  E_CPONLY(kColorPerformanceInterventionButtonIconActive) \
  E_CPONLY(kColorPerformanceInterventionButtonIconInactive) \
  /* Picture-in-Picture window colors. */ \
  E_CPONLY(kColorPipWindowBackToTabButtonBackground) \
  E_CPONLY(kColorPipWindowBackground) \
  E_CPONLY(kColorPipWindowTopBarBackground) \
  E_CPONLY(kColorPipWindowForeground) \
  E_CPONLY(kColorPipWindowForegroundInactive) \
  E_CPONLY(kColorPipWindowScrimFull) \
  E_CPONLY(kColorPipWindowScrimTopGradientStart) \
  E_CPONLY(kColorPipWindowScrimTopGradientEnd) \
  E_CPONLY(kColorPipWindowScrimBottomGradientStart) \
  E_CPONLY(kColorPipWindowScrimBottomGradientEnd) \
  E_CPONLY(kColorPipWindowSkipAdButtonBackground) \
  E_CPONLY(kColorPipWindowSkipAdButtonBorder) \
  /* Product Specifications colors */ \
  E_CPONLY(kColorProductSpecificationsButtonBackground) \
  E_CPONLY(kColorProductSpecificationsCitationBackground) \
  E_CPONLY(kColorProductSpecificationsCitationPopupBackground) \
  E_CPONLY(kColorProductSpecificationsCitationPopupText) \
  E_CPONLY(kColorProductSpecificationsCitationPopupTitle) \
  E_CPONLY(kColorProductSpecificationsComparisonTableListBackground) \
  E_CPONLY(kColorProductSpecificationsDetailChipBackground) \
  E_CPONLY(kColorProductSpecificationsDisclosureBackground) \
  E_CPONLY(kColorProductSpecificationsDisclosureForeground) \
  E_CPONLY(kColorProductSpecificationsDisclosureGradientEnd) \
  E_CPONLY(kColorProductSpecificationsDisclosureGradientStart) \
  E_CPONLY(kColorProductSpecificationsDisclosureSummaryBackground) \
  E_CPONLY(kColorProductSpecificationsDivider) \
  E_CPONLY(kColorProductSpecificationsGradientIcon) \
  E_CPONLY(kColorProductSpecificationsHorizontalCarouselScrollbarThumb) \
  E_CPONLY(kColorProductSpecificationsIcon) \
  E_CPONLY(kColorProductSpecificationsIconButtonBackground) \
  E_CPONLY(kColorProductSpecificationsIconButtonHoveredBackground) \
  E_CPONLY(kColorProductSpecificationsLink) \
  E_CPONLY(kColorProductSpecificationsPageBackground) \
  E_CPONLY(kColorProductSpecificationsSummaryBackground) \
  E_CPONLY(kColorProductSpecificationsSummaryBackgroundDragging) \
  E_CPONLY(kColorProductSpecificationsTonalButtonBackground) \
  E_CPONLY(kColorProductSpecificationsTonalButtonIcon) \
  /* Profile Menu colors. */ \
  E_CPONLY(kColorProfileMenuBackground) \
  E_CPONLY(kColorProfileMenuIdentityInfoBackground) \
  E_CPONLY(kColorProfileMenuIdentityInfoTitle) \
  E_CPONLY(kColorProfileMenuIdentityInfoSubtitle) \
  E_CPONLY(kColorProfileMenuPromoButtonsBackground) \
  /* Profiles colors. */ \
  E_CPONLY(kColorProfilesReauthDialogBorder) \
  /* PWA colors. */ \
  E_CPONLY(kColorPwaBackground) \
  E_CPONLY(kColorPwaMenuButtonIcon) \
  E_CPONLY(kColorPwaSecurityChipForeground) \
  E_CPONLY(kColorPwaSecurityChipForegroundDangerous) \
  E_CPONLY(kColorPwaSecurityChipForegroundSecure) \
  E_CPONLY(kColorPwaTabBarBottomSeparator) \
  E_CPONLY(kColorPwaTabBarTopSeparator) \
  E_CPONLY(kColorPwaTheme) \
  E_CPONLY(kColorPwaToolbarBackground) \
  E_CPONLY(kColorPwaToolbarButtonIcon) \
  E_CPONLY(kColorPwaToolbarButtonIconDisabled) \
  /* QR code colors. */ \
  E_CPONLY(kColorQrCodeBackground) \
  E_CPONLY(kColorQrCodeBorder) \
  /* Quick Answers colors. */ \
  E_CPONLY(kColorQuickAnswersReportQueryButtonBackground) \
  E_CPONLY(kColorQuickAnswersReportQueryButtonForeground) \
    /* Read Anything colors. */ \
  E_CPONLY(kColorReadAnythingBackground) \
  E_CPONLY(kColorReadAnythingBackgroundBlue) \
  E_CPONLY(kColorReadAnythingBackgroundDark) \
  E_CPONLY(kColorReadAnythingBackgroundLight) \
  E_CPONLY(kColorReadAnythingBackgroundYellow) \
  E_CPONLY(kColorReadAnythingBackgroundHighContrast) \
  E_CPONLY(kColorReadAnythingBackgroundLowContrastLight) \
  E_CPONLY(kColorReadAnythingBackgroundLowContrastDark) \
  E_CPONLY(kColorReadAnythingCurrentReadAloudHighlight) \
  E_CPONLY(kColorReadAnythingCurrentReadAloudHighlightBlue) \
  E_CPONLY(kColorReadAnythingCurrentReadAloudHighlightDark) \
  E_CPONLY(kColorReadAnythingCurrentReadAloudHighlightLight) \
  E_CPONLY(kColorReadAnythingCurrentReadAloudHighlightYellow) \
  E_CPONLY(kColorReadAnythingCurrentReadAloudHighlightHighContrast) \
  E_CPONLY(kColorReadAnythingCurrentReadAloudHighlightLowContrastLight) \
  E_CPONLY(kColorReadAnythingCurrentReadAloudHighlightLowContrastDark) \
  E_CPONLY(kColorReadAnythingFocusRingBackground) \
  E_CPONLY(kColorReadAnythingFocusRingBackgroundBlue) \
  E_CPONLY(kColorReadAnythingFocusRingBackgroundDark) \
  E_CPONLY(kColorReadAnythingFocusRingBackgroundLight) \
  E_CPONLY(kColorReadAnythingFocusRingBackgroundYellow) \
  E_CPONLY(kColorReadAnythingFocusRingBackgroundHighContrast) \
  E_CPONLY(kColorReadAnythingFocusRingBackgroundLowContrastLight) \
  E_CPONLY(kColorReadAnythingFocusRingBackgroundLowContrastDark) \
  E_CPONLY(kColorReadAnythingForeground) \
  E_CPONLY(kColorReadAnythingForegroundBlue) \
  E_CPONLY(kColorReadAnythingForegroundDark) \
  E_CPONLY(kColorReadAnythingForegroundLight) \
  E_CPONLY(kColorReadAnythingForegroundYellow) \
  E_CPONLY(kColorReadAnythingForegroundHighContrast) \
  E_CPONLY(kColorReadAnythingForegroundLowContrastLight) \
  E_CPONLY(kColorReadAnythingForegroundLowContrastDark) \
  E_CPONLY(kColorReadAnythingLineFocus) \
  E_CPONLY(kColorReadAnythingLineFocusBlue) \
  E_CPONLY(kColorReadAnythingLineFocusDark) \
  E_CPONLY(kColorReadAnythingLineFocusLight) \
  E_CPONLY(kColorReadAnythingLineFocusYellow) \
  E_CPONLY(kColorReadAnythingLineFocusHighContrast) \
  E_CPONLY(kColorReadAnythingLineFocusScrim) \
  E_CPONLY(kColorReadAnythingLineFocusLowContrastLight) \
  E_CPONLY(kColorReadAnythingLineFocusLowContrastDark) \
  E_CPONLY(kColorReadAnythingSeparator) \
  E_CPONLY(kColorReadAnythingSeparatorBlue) \
  E_CPONLY(kColorReadAnythingSeparatorDark) \
  E_CPONLY(kColorReadAnythingSeparatorLight) \
  E_CPONLY(kColorReadAnythingSeparatorYellow) \
  E_CPONLY(kColorReadAnythingSeparatorHighContrast) \
  E_CPONLY(kColorReadAnythingSeparatorLowContrastLight) \
  E_CPONLY(kColorReadAnythingSeparatorLowContrastDark) \
  E_CPONLY(kColorReadAnythingDropdownBackground) \
  E_CPONLY(kColorReadAnythingDropdownBackgroundBlue) \
  E_CPONLY(kColorReadAnythingDropdownBackgroundDark) \
  E_CPONLY(kColorReadAnythingDropdownBackgroundLight) \
  E_CPONLY(kColorReadAnythingDropdownBackgroundYellow) \
  E_CPONLY(kColorReadAnythingDropdownBackgroundHighContrast) \
  E_CPONLY(kColorReadAnythingDropdownBackgroundLowContrastLight) \
  E_CPONLY(kColorReadAnythingDropdownBackgroundLowContrastDark) \
  E_CPONLY(kColorReadAnythingDropdownSelected) \
  E_CPONLY(kColorReadAnythingDropdownSelectedBlue) \
  E_CPONLY(kColorReadAnythingDropdownSelectedDark) \
  E_CPONLY(kColorReadAnythingDropdownSelectedLight) \
  E_CPONLY(kColorReadAnythingDropdownSelectedYellow) \
  E_CPONLY(kColorReadAnythingDropdownSelectedHighContrast) \
  E_CPONLY(kColorReadAnythingDropdownSelectedLowContrastLight) \
  E_CPONLY(kColorReadAnythingDropdownSelectedLowContrastDark) \
  E_CPONLY(kColorReadAnythingTextSelection) \
  E_CPONLY(kColorReadAnythingTextSelectionBlue) \
  E_CPONLY(kColorReadAnythingTextSelectionDark) \
  E_CPONLY(kColorReadAnythingTextSelectionLight) \
  E_CPONLY(kColorReadAnythingTextSelectionYellow) \
  E_CPONLY(kColorReadAnythingTextSelectionHighContrast) \
  E_CPONLY(kColorReadAnythingTextSelectionLowContrastLight) \
  E_CPONLY(kColorReadAnythingTextSelectionLowContrastDark) \
  E_CPONLY(kColorReadAnythingLinkDefault) \
  E_CPONLY(kColorReadAnythingLinkDefaultBlue) \
  E_CPONLY(kColorReadAnythingLinkDefaultDark) \
  E_CPONLY(kColorReadAnythingLinkDefaultLight) \
  E_CPONLY(kColorReadAnythingLinkDefaultYellow) \
  E_CPONLY(kColorReadAnythingLinkDefaultHighContrast) \
  E_CPONLY(kColorReadAnythingLinkDefaultLowContrastLight) \
  E_CPONLY(kColorReadAnythingLinkDefaultLowContrastDark) \
  E_CPONLY(kColorReadAnythingLinkVisited) \
  E_CPONLY(kColorReadAnythingLinkVisitedBlue) \
  E_CPONLY(kColorReadAnythingLinkVisitedDark) \
  E_CPONLY(kColorReadAnythingLinkVisitedLight) \
  E_CPONLY(kColorReadAnythingLinkVisitedYellow) \
  E_CPONLY(kColorReadAnythingLinkVisitedHighContrast) \
  E_CPONLY(kColorReadAnythingLinkVisitedLowContrastLight) \
  E_CPONLY(kColorReadAnythingLinkVisitedLowContrastDark) \
  E_CPONLY(kColorReadAnythingPreviousReadAloudHighlight) \
  E_CPONLY(kColorReadAnythingPreviousReadAloudHighlightBlue) \
  E_CPONLY(kColorReadAnythingPreviousReadAloudHighlightDark) \
  E_CPONLY(kColorReadAnythingPreviousReadAloudHighlightLight) \
  E_CPONLY(kColorReadAnythingPreviousReadAloudHighlightYellow) \
  E_CPONLY(kColorReadAnythingPreviousReadAloudHighlightHighContrast) \
  E_CPONLY(kColorReadAnythingPreviousReadAloudHighlightLowContrastLight) \
  E_CPONLY(kColorReadAnythingPreviousReadAloudHighlightLowContrastDark) \
  E_CPONLY(kColorReadAnythingAiPlaybackBackground) \
  E_CPONLY(kColorReadAnythingAiPlaybackHoverBackground) \
  E_CPONLY(kColorReadAnythingAiPlaybackIcon) \
  E_CPONLY(kColorReadAnythingAiPlaybackActiveBackground) \
  E_CPONLY(kColorReadAnythingAiPlaybackActiveIcon) \
  E_CPONLY(kColorReadAnythingAudioPlayerBackground) \
  E_CPONLY(kColorReadAnythingAudioPlayerBackgroundBlue) \
  E_CPONLY(kColorReadAnythingAudioPlayerBackgroundDark) \
  E_CPONLY(kColorReadAnythingAudioPlayerBackgroundLight) \
  E_CPONLY(kColorReadAnythingAudioPlayerBackgroundYellow) \
  E_CPONLY(kColorReadAnythingAudioPlayerBackgroundHighContrast) \
  E_CPONLY(kColorReadAnythingAudioPlayerBackgroundLowContrastLight) \
  E_CPONLY(kColorReadAnythingAudioPlayerBackgroundLowContrastDark) \
  E_CPONLY(kColorReadAnythingAudioPlayerIcon) \
  E_CPONLY(kColorReadAnythingAudioPlayerIconBlue) \
  E_CPONLY(kColorReadAnythingAudioPlayerIconDark) \
  E_CPONLY(kColorReadAnythingAudioPlayerIconLight) \
  E_CPONLY(kColorReadAnythingAudioPlayerIconYellow) \
  E_CPONLY(kColorReadAnythingAudioPlayerIconHighContrast) \
  E_CPONLY(kColorReadAnythingAudioPlayerIconLowContrastLight) \
  E_CPONLY(kColorReadAnythingAudioPlayerIconLowContrastDark) \
  E_CPONLY(kColorReadAnythingToolbarIcon) \
  E_CPONLY(kColorReadAnythingToolbarIconBlue) \
  E_CPONLY(kColorReadAnythingToolbarIconDark) \
  E_CPONLY(kColorReadAnythingToolbarIconLight) \
  E_CPONLY(kColorReadAnythingToolbarIconYellow) \
  E_CPONLY(kColorReadAnythingToolbarIconHighContrast) \
  E_CPONLY(kColorReadAnythingToolbarIconLowContrast) \
  E_CPONLY(kColorReadAnythingToolbarIconLowContrastLight) \
  E_CPONLY(kColorReadAnythingToolbarIconLowContrastDark) \
  E_CPONLY(kColorReadAnythingToolbarIconHoverBackground) \
  E_CPONLY(kColorReadAnythingToolbarIconHoverBackgroundBlue) \
  E_CPONLY(kColorReadAnythingToolbarIconHoverBackgroundDark) \
  E_CPONLY(kColorReadAnythingToolbarIconHoverBackgroundLight) \
  E_CPONLY(kColorReadAnythingToolbarIconHoverBackgroundYellow) \
  E_CPONLY(kColorReadAnythingToolbarIconHoverBackgroundHighContrast) \
  E_CPONLY(kColorReadAnythingToolbarIconHoverBackgroundLowContrastLight) \
  E_CPONLY(kColorReadAnythingToolbarIconHoverBackgroundLowContrastDark) \
  E_CPONLY(kColorReadAnythingToolbarFocusOutline) \
  E_CPONLY(kColorReadAnythingToolbarFocusOutlineBlue) \
  E_CPONLY(kColorReadAnythingToolbarFocusOutlineDark) \
  E_CPONLY(kColorReadAnythingToolbarFocusOutlineLight) \
  E_CPONLY(kColorReadAnythingToolbarFocusOutlineYellow) \
  E_CPONLY(kColorReadAnythingToolbarFocusOutlineHighContrast) \
  E_CPONLY(kColorReadAnythingToolbarFocusOutlineLowContrastLight) \
  E_CPONLY(kColorReadAnythingToolbarFocusOutlineLowContrastDark) \
  E_CPONLY(kColorReadAnythingOnAudioPlayerFocusOutline) \
  E_CPONLY(kColorReadAnythingOnAudioPlayerFocusOutlineBlue) \
  E_CPONLY(kColorReadAnythingOnAudioPlayerFocusOutlineDark) \
  E_CPONLY(kColorReadAnythingOnAudioPlayerFocusOutlineLight) \
  E_CPONLY(kColorReadAnythingOnAudioPlayerFocusOutlineYellow) \
  E_CPONLY(kColorReadAnythingOnAudioPlayerFocusOutlineHighContrast) \
  E_CPONLY(kColorReadAnythingOnAudioPlayerFocusOutlineLowContrastLight) \
  E_CPONLY(kColorReadAnythingOnAudioPlayerFocusOutlineLowContrastDark) \
  E_CPONLY(kColorReadAnythingAudioControlsIcon) \
  E_CPONLY(kColorReadAnythingAudioControlsIconBlue) \
  E_CPONLY(kColorReadAnythingAudioControlsIconDark) \
  E_CPONLY(kColorReadAnythingAudioControlsIconLight) \
  E_CPONLY(kColorReadAnythingAudioControlsIconYellow) \
  E_CPONLY(kColorReadAnythingAudioControlsIconHighContrast) \
  E_CPONLY(kColorReadAnythingAudioControlsIconLowContrastLight) \
  E_CPONLY(kColorReadAnythingAudioControlsIconLowContrastDark) \
  E_CPONLY(kColorReadAnythingFullPageScrollbarBlue) \
  E_CPONLY(kColorReadAnythingFullPageScrollbarDark) \
  E_CPONLY(kColorReadAnythingFullPageScrollbarLight) \
  E_CPONLY(kColorReadAnythingFullPageScrollbarYellow) \
  E_CPONLY(kColorReadAnythingFullPageScrollbarHighContrast) \
  E_CPONLY(kColorReadAnythingFullPageScrollbarLowContrastLight) \
  E_CPONLY(kColorReadAnythingFullPageScrollbarLowContrastDark) \
  /* Realbox colors. */ \
  E_CPONLY(kColorSearchboxAnswerIconBackground) \
  E_CPONLY(kColorSearchboxAnswerIconForeground) \
  E_CPONLY(kColorSearchboxBackground) \
  E_CPONLY(kColorSearchboxBackgroundHovered) \
  E_CPONLY(kColorSearchboxBorder) \
  E_CPONLY(kColorSearchboxForeground) \
  E_CPONLY(kColorSearchboxLensVoiceIconBackground) \
  E_CPONLY(kColorSearchboxPlaceholder) \
  E_CPONLY(kColorSearchboxResultsActionChip) \
  E_CPONLY(kColorSearchboxResultsActionChipIcon) \
  E_CPONLY(kColorSearchboxResultsActionChipFocusOutline) \
  E_CPONLY(kColorSearchboxResultsBackground) \
  E_CPONLY(kColorSearchboxResultsBackgroundHovered) \
  E_CPONLY(kColorSearchboxResultsButtonHover) \
  E_CPONLY(kColorSearchboxResultsDimSelected) \
  E_CPONLY(kColorSearchboxResultsFocusIndicator) \
  E_CPONLY(kColorSearchboxResultsForeground) \
  E_CPONLY(kColorSearchboxResultsForegroundDimmed) \
  E_CPONLY(kColorSearchboxResultsIcon) \
  E_CPONLY(kColorSearchboxResultsIconFocusedOutline) \
  E_CPONLY(kColorSearchboxResultsIconSelected) \
  E_CPONLY(kColorSearchboxResultsUrl) \
  E_CPONLY(kColorSearchboxResultsUrlSelected) \
  E_CPONLY(kColorSearchboxSearchIconBackground) \
  E_CPONLY(kColorSearchboxSelectionBackground) \
  E_CPONLY(kColorSearchboxSelectionForeground) \
  E_CPONLY(kColorSearchboxShadow) \
  /* Action chips colors. */ \
  E_CPONLY(kColorNewTabPageActionChipBackground) \
  E_CPONLY(kColorNewTabPageActionChipBackgroundHover) \
  /* The colors used for saved tab group chips on the bookmark bar. */ \
  E_CPONLY(kColorSavedTabGroupForegroundGrey) \
  E_CPONLY(kColorSavedTabGroupForegroundBlue) \
  E_CPONLY(kColorSavedTabGroupForegroundRed) \
  E_CPONLY(kColorSavedTabGroupForegroundYellow) \
  E_CPONLY(kColorSavedTabGroupForegroundGreen) \
  E_CPONLY(kColorSavedTabGroupForegroundPink) \
  E_CPONLY(kColorSavedTabGroupForegroundPurple) \
  E_CPONLY(kColorSavedTabGroupForegroundCyan) \
  E_CPONLY(kColorSavedTabGroupForegroundOrange) \
  E_CPONLY(kColorSavedTabGroupOutlineGrey) \
  E_CPONLY(kColorSavedTabGroupOutlineBlue) \
  E_CPONLY(kColorSavedTabGroupOutlineRed) \
  E_CPONLY(kColorSavedTabGroupOutlineYellow) \
  E_CPONLY(kColorSavedTabGroupOutlineGreen) \
  E_CPONLY(kColorSavedTabGroupOutlinePink) \
  E_CPONLY(kColorSavedTabGroupOutlinePurple) \
  E_CPONLY(kColorSavedTabGroupOutlineCyan) \
  E_CPONLY(kColorSavedTabGroupOutlineOrange) \
  /* Settings columned section colors. */ \
  E_CPONLY(kColorSettingsColumnedSectionBackground) \
  E_CPONLY(kColorSettingsColumnedSectionDescriptionHeader) \
  /* Settings info card colors. */ \
  E_CPONLY(kColorSettingsInfoCardBackground) \
  /* Settings page colors. */ \
  E_CPONLY(kColorSettingsNavMenuItemBackground) \
  E_CPONLY(kColorSettingsNavMenuItemForeground) \
  E_CPONLY(kColorSettingsNavMenuItemForegroundSelected) \
  E_CPONLY(kColorSettingsNavMenuItemIcon) \
  E_CPONLY(kColorSettingsWebuiPageBackground) \
  E_CPONLY(kColorSettingsTitleText) \
  E_CPONLY(kColorSettingsSectionBackground) \
  E_CPONLY(kColorSettingsRowBackgroundHovered) \
  E_CPONLY(kColorSettingsRowBackgroundActive) \
  /* Related Settings button colors. */ \
  E_CPONLY(kColorSettingsRelatedButtonBackground) \
  E_CPONLY(kColorSettingsRelatedButtonBackgroundHovered) \
  E_CPONLY(kColorSettingsRelatedButtonForeground) \
  /* Share-this-tab dialog colors. */ \
  E_CPONLY(kColorShareThisTabAudioToggleBackground) \
  E_CPONLY(kColorShareThisTabSourceViewBorder) \
  /* The color used in the Tab Group Sharing Recent Activity dialog */ \
  E_CPONLY(kColorSharingRecentActivityDialogFaviconContainer) \
  E_CPONLY(kColorSharingRecentActivityDialogActivityContainer) \
  /* Side panel colors. */ \
  E_CPONLY(kColorSidePanelSearchFieldBackground) \
  E_CPONLY(kColorSidePanelBackground) \
  E_CPONLY(kColorSidePanelBadgeBackground) \
  E_CPONLY(kColorSidePanelBadgeBackgroundUpdated) \
  E_CPONLY(kColorSidePanelBadgeForeground) \
  E_CPONLY(kColorSidePanelBadgeForegroundUpdated) \
  E_CPONLY(kColorSidePanelBookmarksSelectedFolderBackground) \
  E_CPONLY(kColorSidePanelBookmarksSelectedFolderForeground) \
  E_CPONLY(kColorSidePanelBookmarksSelectedFolderIcon) \
  E_CPONLY(kColorSidePanelBookmarksActiveFolderForeground) \
  E_CPONLY(kColorSidePanelBookmarksActiveFolderBackground) \
  E_CPONLY(kColorSidePanelCardBackground) \
  E_CPONLY(kColorSidePanelCardPrimaryForeground) \
  E_CPONLY(kColorSidePanelCardSecondaryForeground) \
  E_CPONLY(kColorSidePanelCommerceGraphAxis) \
  E_CPONLY(kColorSidePanelCommerceGraphBubbleBackground) \
  E_CPONLY(kColorSidePanelCommerceGraphLine) \
  E_CPONLY(kColorSidePanelContentAreaSeparator) \
  E_CPONLY(kColorSidePanelContentBackground) \
  E_CPONLY(kColorSidePanelCustomizeChromeClassicChromeTileBorder) \
  E_CPONLY(kColorSidePanelCustomizeChromeCornerNtpBorder) \
  E_CPONLY(kColorSidePanelCustomizeChromeCustomOptionBackground) \
  E_CPONLY(kColorSidePanelCustomizeChromeCustomOptionForeground) \
  E_CPONLY(kColorSidePanelCustomizeChromeMiniNtpActiveTab) \
  E_CPONLY(kColorSidePanelCustomizeChromeMiniNtpArrowsAndRefreshButton) \
  E_CPONLY(kColorSidePanelCustomizeChromeMiniNtpBackground) \
  E_CPONLY(kColorSidePanelCustomizeChromeMiniNtpBorder) \
  E_CPONLY(kColorSidePanelCustomizeChromeMiniNtpCaron) \
  E_CPONLY(kColorSidePanelCustomizeChromeMiniNtpCaronContainer) \
  E_CPONLY(kColorSidePanelCustomizeChromeMiniNtpChromeLogo) \
  E_CPONLY(kColorSidePanelCustomizeChromeMiniNtpOmnibox) \
  E_CPONLY(kColorSidePanelCustomizeChromeMiniNtpTabStripBackground) \
  E_CPONLY(kColorSidePanelCustomizeChromeThemeBackground) \
  E_CPONLY(kColorSidePanelCustomizeChromeThemeCheckmarkBackground) \
  E_CPONLY(kColorSidePanelCustomizeChromeThemeCheckmarkForeground) \
  E_CPONLY(kColorSidePanelCustomizeChromeThemeSnapshotBackground) \
  E_CPONLY(kColorSidePanelCustomizeChromeWebStoreBorder) \
  E_CPONLY(kColorSidePanelDialogBackground) \
  E_CPONLY(kColorSidePanelDialogDivider) \
  E_CPONLY(kColorSidePanelDialogPrimaryForeground) \
  E_CPONLY(kColorSidePanelDialogSecondaryForeground) \
  E_CPONLY(kColorSidePanelDivider) \
  E_CPONLY(kColorSidePanelEditFooterBorder) \
  E_CPONLY(kColorSidePanelComboboxEntryIcon) \
  E_CPONLY(kColorSidePanelComboboxEntryTitle) \
  E_CPONLY(kColorSidePanelEntryIcon) \
  E_CPONLY(kColorSidePanelEntryDropdownIcon) \
  E_CPONLY(kColorSidePanelEntryTitle) \
  E_CPONLY(kColorSidePanelFilterChipBorder) \
  E_CPONLY(kColorSidePanelFilterChipForeground) \
  E_CPONLY(kColorSidePanelFilterChipForegroundSelected) \
  E_CPONLY(kColorSidePanelFilterChipIcon) \
  E_CPONLY(kColorSidePanelFilterChipIconSelected) \
  E_CPONLY(kColorSidePanelFilterChipBackgroundHover) \
  E_CPONLY(kColorSidePanelFilterChipBackgroundSelected) \
  E_CPONLY(kColorSidePanelHeaderButtonIcon) \
  E_CPONLY(kColorSidePanelHeaderButtonIconDisabled) \
  E_CPONLY(kColorSidePanelHoverResizeAreaHandle) \
  E_CPONLY(kColorSidePanelResizeAreaHandle) \
  E_CPONLY(kColorSidePanelScrollbarThumb) \
  E_CPONLY(kColorSidePanelTextfieldBorder) \
  E_CPONLY(kColorSidePanelWallpaperSearchTileBackground) \
  E_CPONLY(kColorSidePanelWallpaperSearchErrorButtonBackground) \
  E_CPONLY(kColorSidePanelWallpaperSearchErrorButtonText) \
  E_CPONLY(kColorSidePanelWallpaperSearchInspirationDescriptors) \
  /* Slider colors. */ \
  E_CPONLY(kColorSliderActive) \
  E_CPONLY(kColorSliderActiveContainer) \
  E_CPONLY(kColorSliderActiveRipple) \
  E_CPONLY(kColorSliderActiveText) \
  E_CPONLY(kColorSliderDisabled) \
  E_CPONLY(kColorSliderDisabledContainer) \
  /* Split view colors. */ \
  E_CPONLY(kColorSplitViewBackground) \
  /* Star rating view colors. */ \
  E_CPONLY(kColorStarRatingFullIcon) \
  E_CPONLY(kColorStarRatingEmptyIcon) \
  /* Status bubble colors. */ \
  E_CPONLY(kColorStatusBubbleBackgroundFrameActive) \
  E_CPONLY(kColorStatusBubbleBackgroundFrameInactive) \
  E_CPONLY(kColorStatusBubbleForegroundFrameActive) \
  E_CPONLY(kColorStatusBubbleForegroundFrameInactive) \
  E_CPONLY(kColorStatusBubbleShadow) \
  /* Tab alert colors in tab strip. */ \
  E_CPONLY(kColorTabAlertAudioPlayingActiveFrameActive) \
  E_CPONLY(kColorTabAlertAudioPlayingActiveFrameInactive) \
  E_CPONLY(kColorTabAlertAudioPlayingInactiveFrameActive) \
  E_CPONLY(kColorTabAlertAudioPlayingInactiveFrameInactive) \
  E_CPONLY(kColorTabAlertMediaRecordingActiveFrameActive) \
  E_CPONLY(kColorTabAlertMediaRecordingActiveFrameInactive) \
  E_CPONLY(kColorTabAlertMediaRecordingInactiveFrameActive) \
  E_CPONLY(kColorTabAlertMediaRecordingInactiveFrameInactive) \
  E_CPONLY(kColorTabAlertPipPlayingActiveFrameActive) \
  E_CPONLY(kColorTabAlertPipPlayingActiveFrameInactive) \
  E_CPONLY(kColorTabAlertPipPlayingInactiveFrameActive) \
  E_CPONLY(kColorTabAlertPipPlayingInactiveFrameInactive) \
  /* Tab alert colors in hover cards */ \
  E_CPONLY(kColorHoverCardTabAlertMediaRecordingIcon) \
  E_CPONLY(kColorHoverCardTabAlertPipPlayingIcon) \
  E_CPONLY(kColorHoverCardTabAlertAudioPlayingIcon) \
  /* Tab colors. */ \
  E_CPONLY(kColorTabBackgroundActiveFrameActive) \
  E_CPONLY(kColorDetachedTabBackgroundActiveFrameActive) \
  E_CPONLY(kColorTabBackgroundActiveFrameInactive) \
  E_CPONLY(kColorTabBackgroundInactiveFrameActive) \
  E_CPONLY(kColorTabBackgroundInactiveFrameInactive) \
  E_CPONLY(kColorTabBackgroundInactiveHoverFrameActive) \
  E_CPONLY(kColorTabBackgroundInactiveHoverFrameInactive) \
  E_CPONLY(kColorTabBackgroundSelectedFrameActive) \
  E_CPONLY(kColorTabBackgroundSelectedFrameInactive) \
  E_CPONLY(kColorTabBackgroundSelectedHoverFrameActive) \
  E_CPONLY(kColorTabBackgroundSelectedHoverFrameInactive) \
  E_CPONLY(kColorTabCloseButtonFocusRingActive) \
  E_CPONLY(kColorTabCloseButtonFocusRingInactive) \
  E_CPONLY(kColorTabDiscardRingFrameActive) \
  E_CPONLY(kColorTabDiscardRingFrameInactive) \
  E_CPONLY(kColorTabFocusRingActive) \
  E_CPONLY(kColorTabFocusRingInactive) \
  E_CPONLY(kColorTabForegroundActiveFrameActive) \
  E_CPONLY(kColorTabForegroundActiveFrameInactive) \
  E_CPONLY(kColorTabForegroundInactiveFrameActive) \
  E_CPONLY(kColorTabForegroundInactiveFrameInactive) \
  E_CPONLY(kColorTabForegroundInactiveHoverFrameActive) \
  E_CPONLY(kColorTabForegroundInactiveHoverFrameInactive) \
  E_CPONLY(kColorTabDividerFrameActive) \
  E_CPONLY(kColorTabDividerFrameInactive) \
  E_CPONLY(kColorTabHoverCardBackground) \
  E_CPONLY(kColorTabHoverCardForeground) \
  E_CPONLY(kColorTabHoverCardSecondaryText) \
  /* Tab group bookmark bar colors. */ \
  E_CPONLY(kColorTabGroupBookmarkBarGrey) \
  E_CPONLY(kColorTabGroupBookmarkBarBlue) \
  E_CPONLY(kColorTabGroupBookmarkBarRed) \
  E_CPONLY(kColorTabGroupBookmarkBarYellow) \
  E_CPONLY(kColorTabGroupBookmarkBarGreen) \
  E_CPONLY(kColorTabGroupBookmarkBarPink) \
  E_CPONLY(kColorTabGroupBookmarkBarPurple) \
  E_CPONLY(kColorTabGroupBookmarkBarCyan) \
  E_CPONLY(kColorTabGroupBookmarkBarOrange) \
  /* The colors used for tab groups in the context submenu. */ \
  E_CPONLY(kColorTabGroupContextMenuBlue) \
  E_CPONLY(kColorTabGroupContextMenuCyan) \
  E_CPONLY(kColorTabGroupContextMenuGreen) \
  E_CPONLY(kColorTabGroupContextMenuGrey) \
  E_CPONLY(kColorTabGroupContextMenuOrange) \
  E_CPONLY(kColorTabGroupContextMenuPink) \
  E_CPONLY(kColorTabGroupContextMenuPurple) \
  E_CPONLY(kColorTabGroupContextMenuRed) \
  E_CPONLY(kColorTabGroupContextMenuYellow) \
  /* The colors used for tab groups in the bubble dialog view. */ \
  E_CPONLY(kColorTabGroupDialogGrey) \
  E_CPONLY(kColorTabGroupDialogBlue) \
  E_CPONLY(kColorTabGroupDialogRed) \
  E_CPONLY(kColorTabGroupDialogYellow) \
  E_CPONLY(kColorTabGroupDialogGreen) \
  E_CPONLY(kColorTabGroupDialogPink) \
  E_CPONLY(kColorTabGroupDialogPurple) \
  E_CPONLY(kColorTabGroupDialogCyan) \
  E_CPONLY(kColorTabGroupDialogOrange) \
  E_CPONLY(kColorTabGroupDialogIconEnabled) \
  /* The colors used for tab groups in the tabstrip. */ \
  E_CPONLY(kColorTabGroupTabStripFrameActiveGrey) \
  E_CPONLY(kColorTabGroupTabStripFrameActiveBlue) \
  E_CPONLY(kColorTabGroupTabStripFrameActiveRed) \
  E_CPONLY(kColorTabGroupTabStripFrameActiveYellow) \
  E_CPONLY(kColorTabGroupTabStripFrameActiveGreen) \
  E_CPONLY(kColorTabGroupTabStripFrameActivePink) \
  E_CPONLY(kColorTabGroupTabStripFrameActivePurple) \
  E_CPONLY(kColorTabGroupTabStripFrameActiveCyan) \
  E_CPONLY(kColorTabGroupTabStripFrameActiveOrange) \
  E_CPONLY(kColorTabGroupTabStripFrameInactiveGrey) \
  E_CPONLY(kColorTabGroupTabStripFrameInactiveBlue) \
  E_CPONLY(kColorTabGroupTabStripFrameInactiveRed) \
  E_CPONLY(kColorTabGroupTabStripFrameInactiveYellow) \
  E_CPONLY(kColorTabGroupTabStripFrameInactiveGreen) \
  E_CPONLY(kColorTabGroupTabStripFrameInactivePink) \
  E_CPONLY(kColorTabGroupTabStripFrameInactivePurple) \
  E_CPONLY(kColorTabGroupTabStripFrameInactiveCyan) \
  E_CPONLY(kColorTabGroupTabStripFrameInactiveOrange) \
  E_CPONLY(kColorTabGroupEphemeralHeaderBackgroundFrameActive) \
  E_CPONLY(kColorTabGroupEphemeralHeaderBackgroundFrameInactive) \
  E_CPONLY(kColorTabGroupEphemeralHeaderForegroundFrameActive) \
  E_CPONLY(kColorTabGroupEphemeralHeaderForegroundFrameInactive) \
  E_CPONLY(kColorTabGroupAgentHeaderBackgroundGradientStart) \
  E_CPONLY(kColorTabGroupAgentHeaderBackgroundGradientEnd) \
  E_CPONLY(kColorTabGroupAgentHeaderForeground) \
  E_CPONLY(kColorTabStrokeFrameActive) \
  E_CPONLY(kColorTabStrokeFrameInactive) \
  E_CPONLY(kColorTabstripScrollContainerShadow) \
  E_CPONLY(kColorTabThrobber) \
  E_CPONLY(kColorTabThrobberPreconnect) \
  /* cr-tab colors. */ \
  E_CPONLY(kColorTabNavItemSelected) \
  /* Tab Search colors */ \
  E_CPONLY(kColorTabSearchButtonBackground) \
  E_CPONLY(kColorTabSearchButtonIcon) \
  E_CPONLY(kColorTabSearchButtonIconBackground) \
  E_CPONLY(kColorTabSearchBackground) \
  E_CPONLY(kColorTabSearchButtonCRForegroundFrameActive) \
  E_CPONLY(kColorTabSearchButtonCRForegroundFrameInactive) \
  E_CPONLY(kColorTabSearchCardBackground) \
  E_CPONLY(kColorTabSearchDisabled) \
  E_CPONLY(kColorTabSearchDisabledContainer) \
  E_CPONLY(kColorTabSearchDivider) \
  E_CPONLY(kColorTabSearchFooterBackground) \
  E_CPONLY(kColorTabSearchImageTabContentBottom) \
  E_CPONLY(kColorTabSearchImageTabContentTop) \
  E_CPONLY(kColorTabSearchImageTabText) \
  E_CPONLY(kColorTabSearchImageWindowFrame) \
  E_CPONLY(kColorTabSearchMediaIcon) \
  E_CPONLY(kColorTabSearchMediaRecordingIcon) \
  E_CPONLY(kColorTabSearchMediaGlicActiveIcon) \
  E_CPONLY(kColorTabSearchPrimaryForeground) \
  E_CPONLY(kColorTabSearchSecondaryForeground) \
  E_CPONLY(kColorTabSearchSelected) \
  E_CPONLY(kColorTabSearchScrollbarThumb) \
  /* Task Manager colors. */ \
  E_CPONLY(kColorTaskManagerBackground) \
  E_CPONLY(kColorTaskManagerTableBackground) \
  E_CPONLY(kColorTaskManagerTableBackgroundAlternate) \
  E_CPONLY(kColorTaskManagerTableBackgroundSelectedFocused) \
  E_CPONLY(kColorTaskManagerTableBackgroundSelectedUnfocused) \
  E_CPONLY(kColorTaskManagerTableHeaderBackground) \
  E_CPONLY(kColorTaskManagerSearchBarBackground) \
  E_CPONLY(kColorTaskManagerSearchBarTransparent) \
  E_CPONLY(kColorTaskManagerSearchBarPlaceholderText) \
  /* Thumbnail tab colors. */ \
  E_CPONLY(kColorThumbnailTabBackground) \
  E_CPONLY(kColorThumbnailTabForeground) \
  E_CPONLY(kColorThumbnailTabStripBackgroundActive) \
  E_CPONLY(kColorThumbnailTabStripBackgroundInactive) \
  E_CPONLY(kColorThumbnailTabStripTabGroupFrameActiveGrey) \
  E_CPONLY(kColorThumbnailTabStripTabGroupFrameActiveBlue) \
  E_CPONLY(kColorThumbnailTabStripTabGroupFrameActiveRed) \
  E_CPONLY(kColorThumbnailTabStripTabGroupFrameActiveYellow) \
  E_CPONLY(kColorThumbnailTabStripTabGroupFrameActiveGreen) \
  E_CPONLY(kColorThumbnailTabStripTabGroupFrameActivePink) \
  E_CPONLY(kColorThumbnailTabStripTabGroupFrameActivePurple) \
  E_CPONLY(kColorThumbnailTabStripTabGroupFrameActiveCyan) \
  E_CPONLY(kColorThumbnailTabStripTabGroupFrameActiveOrange) \
  E_CPONLY(kColorThumbnailTabStripTabGroupFrameInactiveGrey) \
  E_CPONLY(kColorThumbnailTabStripTabGroupFrameInactiveBlue) \
  E_CPONLY(kColorThumbnailTabStripTabGroupFrameInactiveRed) \
  E_CPONLY(kColorThumbnailTabStripTabGroupFrameInactiveYellow) \
  E_CPONLY(kColorThumbnailTabStripTabGroupFrameInactiveGreen) \
  E_CPONLY(kColorThumbnailTabStripTabGroupFrameInactivePink) \
  E_CPONLY(kColorThumbnailTabStripTabGroupFrameInactivePurple) \
  E_CPONLY(kColorThumbnailTabStripTabGroupFrameInactiveCyan) \
  E_CPONLY(kColorThumbnailTabStripTabGroupFrameInactiveOrange) \
  /* Toolbar colors. */ \
  E_CPONLY(kColorToolbar) \
  E_CPONLY(kColorToolbarBackgroundSubtleEmphasis) \
  E_CPONLY(kColorToolbarBackgroundSubtleEmphasisHovered) \
  E_CPONLY(kColorToolbarButtonBackgroundHighlightedDefault) \
  E_CPONLY(kColorToolbarButtonBorder) \
  E_CPONLY(kColorToolbarButtonIcon) \
  E_CPONLY(kColorToolbarButtonIconDefault) \
  E_CPONLY(kColorToolbarButtonIconDisabled) \
  E_CPONLY(kColorToolbarButtonIconHovered) \
  E_CPONLY(kColorToolbarButtonIconInactive) \
  E_CPONLY(kColorToolbarButtonIconPressed) \
  E_CPONLY(kColorToolbarButtonText) \
  E_CPONLY(kColorToolbarCloseButtonBackgroundDefault) \
  E_CPONLY(kColorToolbarContentAreaSeparator) \
  E_CPONLY(kColorToolbarExtensionSeparatorDisabled) \
  E_CPONLY(kColorToolbarExtensionSeparatorEnabled) \
  E_CPONLY(kColorToolbarFeaturePromoHighlight) \
  E_CPONLY(kColorToolbarFocusRing) \
  E_CPONLY(kColorToolbarGlicButtonBackgroundDefault) \
  E_CPONLY(kColorToolbarIconContainerBorder) \
  E_CPONLY(kColorToolbarInkDrop) \
  E_CPONLY(kColorToolbarInkDropHover) \
  E_CPONLY(kColorToolbarInkDropRipple) \
  E_CPONLY(kColorToolbarSeparator) \
  E_CPONLY(kColorToolbarActionItemEngaged) \
  E_CPONLY(kColorToolbarSeparatorDefault) \
  E_CPONLY(kColorToolbarSearchFieldTextColor) \
  E_CPONLY(kColorToolbarText) \
  E_CPONLY(kColorToolbarTextDefault) \
  E_CPONLY(kColorToolbarTextDisabled) \
  E_CPONLY(kColorToolbarTextDisabledDefault) \
  E_CPONLY(kColorToolbarTopSeparatorFrameActive) \
  E_CPONLY(kColorToolbarTopSeparatorFrameInactive) \
  /* Vertical tabstrip colors. */ \
  E_CPONLY(kColorVerticalTabStripShadow) \
  E_CPONLY(kColorVerticalTabPinnedOutline) \
  /* WebAuthn colors. */ \
  E_CPONLY(kColorWebAuthnHoverButtonForeground) \
  E_CPONLY(kColorWebAuthnHoverButtonForegroundDisabled) \
  E_CPONLY(kColorWebAuthnBackArrowButtonIcon) \
  E_CPONLY(kColorWebAuthnBackArrowButtonIconDisabled) \
  E_CPONLY(kColorWebAuthnIconColor) \
  E_CPONLY(kColorWebAuthnIconColorDisabled) \
  E_CPONLY(kColorWebAuthnPinTextfieldBottomBorder) \
  E_CPONLY(kColorWebAuthnProgressRingBackground) \
  E_CPONLY(kColorWebAuthnProgressRingForeground) \
  /* General WebUI page colors. */ \
  E_CPONLY(kColorWebuiCardBackground) \
  E_CPONLY(kColorWebuiDialogBackground) \
  E_CPONLY(kColorWebuiDialogContainerBackground) \
  E_CPONLY(kColorWebuiPageBackground) \
  /* Web contents colors. */ \
  E_CPONLY(kColorWebContentsBackground) \
  E_CPONLY(kColorWebContentsBackgroundLetterboxing) \
  /* Window control button background colors. */ \
  E_CPONLY(kColorWindowControlButtonBackgroundActive) \
  E_CPONLY(kColorWindowControlButtonBackgroundInactive) \

#if BUILDFLAG(IS_CHROMEOS)
#define CHROME_PLATFORM_SPECIFIC_COLOR_IDS \
    /* Borealis colors. */ \
    E_CPONLY(kColorBorealisSplashScreenBackground) \
    E_CPONLY(kColorBorealisSplashScreenForeground) \
    /* Caption colors. */ \
    E_CPONLY(kColorCaptionForeground) \
    E_CPONLY(kColorVerticalTabsCaptionButtonForegroundActive) \
    E_CPONLY(kColorVerticalTabsCaptionButtonForegroundInactive) \
    /* Sharesheet colors. */ \
    E_CPONLY(kColorSharesheetTargetButtonIconShadow)
#elif BUILDFLAG(IS_WIN)
#define CHROME_PLATFORM_SPECIFIC_COLOR_IDS \
    /* The colors of the 1px border around the window on Windows 10. */ \
    E_CPONLY(kColorAccentBorderActive) \
    E_CPONLY(kColorAccentBorderInactive) \
    /* Caption colors. */ \
    E_CPONLY(kColorCaptionButtonForegroundActive) \
    E_CPONLY(kColorCaptionButtonForegroundInactive) \
    E_CPONLY(kColorCaptionButtonOnToolbar) \
    E_CPONLY(kColorCaptionCloseButtonBackgroundHovered) \
    E_CPONLY(kColorCaptionCloseButtonForegroundHovered) \
    E_CPONLY(kColorCaptionForegroundActive) \
    E_CPONLY(kColorCaptionForegroundInactive) \
    /* Tab search caption button colors. */ \
    E_CPONLY(kColorTabSearchCaptionButtonFocusRing)
#elif BUILDFLAG(IS_ANDROID)
#define CHROME_PLATFORM_SPECIFIC_COLOR_IDS \
    /* History colors. */ \
    E_CPONLY(kColorHistoryPageCardBackground) \
    E_CPONLY(kColorHistoryPageMenuBackground) \
    E_CPONLY(kColorHistoryPageSearchFieldBackground) \
    E_CPONLY(kColorHistoryPageSelectionToolbarBackground)
#else
#define CHROME_PLATFORM_SPECIFIC_COLOR_IDS
#endif  // BUILDFLAG(IS_WIN)

#define CHROME_COLOR_IDS \
    COMMON_CHROME_COLOR_IDS CHROME_PLATFORM_SPECIFIC_COLOR_IDS

#include "ui/color/color_id_macros.inc"

enum ChromeColorIds : ui::ColorId {
  kChromeColorsStart = color::kComponentsColorsEnd,

  CHROME_COLOR_IDS

  kChromeColorsEnd,
};

// Note that this second include is not redundant. The second inclusion of the
// .inc file serves to undefine the macros the first inclusion defined.
#include "ui/color/color_id_macros.inc"

// clang-format on

#endif  // CHROME_BROWSER_UI_COLOR_CHROME_COLOR_ID_H_
