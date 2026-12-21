// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/content_suggestions/tips/ui/tips_module_config.h"

#import <optional>
#import <string>

#import "base/strings/sys_string_conversions.h"
#import "components/segmentation_platform/embedder/home_modules/tips_manager/constants.h"
#import "components/segmentation_platform/public/features.h"
#import "ios/chrome/browser/content_suggestions/public/content_suggestions_constants.h"
#import "ios/chrome/browser/content_suggestions/tips/ui/tips_module_audience.h"
#import "ios/chrome/browser/content_suggestions/ui/cells/icon_view_configuration.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/buildflags.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"

using base::SysNSStringToUTF8;
using base::SysUTF8ToNSString;
using l10n_util::GetNSString;
using segmentation_platform::NameForTipIdentifier;
using segmentation_platform::TipIdentifier;
using segmentation_platform::TipIdentifierForName;

namespace {

// `TipsModuleView` Accessibility ID.
NSString* const kTipsModuleViewID = @"kTipsModuleViewID";

// Accessibility ID for an unknown tip.
NSString* const kUnknownAccessibilityID = @"kUnknownAccessibilityID";

// Accessibility ID for the Lens Search tip.
NSString* const kLensSearchAccessibilityID = @"kLensSearchAccessibilityID";

// Accessibility ID for the Lens Shop tip.
NSString* const kLensShopAccessibilityID = @"kLensShopAccessibilityID";

// Accessibility ID for the Lens Translate tip.
NSString* const kLensTranslateAccessibilityID =
    @"kLensTranslateAccessibilityID";

// Accessibility ID for the Address Bar Position tip.
NSString* const kAddressBarPositionAccessibilityID =
    @"kAddressBarPositionAccessibilityID";

// Accessibility ID for the Save Passwords tip.
NSString* const kSavePasswordsAccessibilityID =
    @"kSavePasswordsAccessibilityID";

// Accessibility ID for the Autofill Passwords tip.
NSString* const kAutofillPasswordsAccessibilityID =
    @"kAutofillPasswordsAccessibilityID";

// Accessibility ID for the Enhanced Safe Browsing tip.
NSString* const kEnhancedSafeBrowsingAccessibilityID =
    @"kEnhancedSafeBrowsingAccessibilityID";

// Accessibility ID for the NTP theme tip.
NSString* const kNTPThemeAccessibilityID = @"kNTPThemeAccessibilityID";

// Accessibility ID for the tips notifications tip.
NSString* const kTipsNotificationsAccessibilityID =
    @"kTipsNotificationsAccessibilityID";

// Accessibility ID for the NTP customization tip.
NSString* const kNTPCustomizationAccessibilityID =
    @"kNTPCustomizationAccessibilityID";

// Accessibility ID for the Gemini tip.
NSString* const kGeminiTipAccessibilityID = @"kGeminiTipAccessibilityID";

// Constants for the default badge shape configuration (circle).
const CGFloat kDefaultBadgeSize = 20;

// Constants for the product image badge shape configuration (square).
const CGFloat kProductImageBadgeSize = 24;
const CGFloat kProductImageBadgeCornerRadius = 4;  // Single corner radius
const CGFloat kProductImageBadgeBottomRightRadius = 8;

// Constant for the symbol width.
const CGFloat kSymbolWidth = 22;

// Constant for the NTP theme tip icon width.
constexpr CGFloat kNTPThemeIconWidth = 46;

// Name of the image resource for the NTP theme tip icon.
NSString* const kNTPThemeTipIconImageName = @"ntp_theme_tip";

#if BUILDFLAG(IOS_USE_BRANDED_ASSETS)
// Constant for the Gemini tip icon width (matches 56x56 hero container).
constexpr CGFloat kGeminiTipIconWidth = 56;

// Name of the image resource for the Gemini tip icon.
NSString* const kGeminiTipIconImageName = @"gemini_tip";
#endif  // BUILDFLAG(IOS_USE_BRANDED_ASSETS)

// Returns the `Symbol` for the given `tip`.
Symbol SymbolForTip(TipIdentifier tip) {
  switch (tip) {
    case TipIdentifier::kUnknown:
      return SymbolListBulletClipboard;
    case TipIdentifier::kLensSearch:
    case TipIdentifier::kLensShop:
    case TipIdentifier::kLensTranslate:
      return SymbolCameraLens;
    case TipIdentifier::kAddressBarPosition:
      return SymbolGlobeAmericas;
    case TipIdentifier::kSavePasswords:
    case TipIdentifier::kAutofillPasswords:
#if BUILDFLAG(IS_IOS_MACCATALYST)
      return SymbolPassword;
#else
      return SymbolMulticolorPassword;
#endif  // BUILDFLAG(IS_IOS_MACCATALYST)
    case TipIdentifier::kEnhancedSafeBrowsing:
      return SymbolPrivacy;
    case TipIdentifier::kNTPTheme:
      return SymbolNone;
    case TipIdentifier::kTipsNotifications:
      return SymbolBellBadge;
    case TipIdentifier::kNTPCustomization:
      if (segmentation_platform::features::
              IsMagicStackNTPCustomizationTipIosActionableEnabled()) {
        return SymbolMoon;
      }
      return SymbolSwitch2;
    case TipIdentifier::kGemini:
#if BUILDFLAG(IOS_USE_BRANDED_ASSETS)
      return SymbolNone;
#else
      return SymbolGeminiNonBrandedLogo;
#endif  // BUILDFLAG(IOS_USE_BRANDED_ASSETS)
  }
}

// Returns the `Symbol` for the badge symbol of the given `tip`, or
// `std::nullopt` if the tip doesn't have a badge. `has_product_image` is used
// to determine the correct badge for the shopping tip.
std::optional<Symbol> GetBadgeSymbolConfigForTip(TipIdentifier tip,
                                                 bool has_product_image) {
  switch (tip) {
    case TipIdentifier::kLensShop: {
      if (has_product_image) {
        return SymbolCameraLens;
      }

      return SymbolCart;
    }
    case TipIdentifier::kLensTranslate: {
      return SymbolLanguage;
    }
    default:
      return std::nullopt;
  }
}

}  // namespace

@interface TipsModuleConfig ()

// Config for the shape and size of the SF Symbol used for the badge on this
// Tips module.
@property(nonatomic, readonly) std::optional<Symbol> badgeSymbolConfig;

@end

@implementation TipsModuleConfig

- (instancetype)initWithTipIdentifier:(TipIdentifier)identifier {
  if ((self = [super init])) {
    _identifier = identifier;
  }
  return self;
}

#pragma mark - Accessors

- (std::optional<Symbol>)badgeSymbolConfig {
  return GetBadgeSymbolConfigForTip(self.identifier, [self productImage]);
}

#pragma mark - NSCopying

- (instancetype)copyWithZone:(NSZone*)zone {
  TipsModuleConfig* config =
      [[super copyWithZone:zone] initWithTipIdentifier:self.identifier];
  // The updates to properties must be reflected in the copy method.
  // LINT.IfChange(Copy)
  config.productImageData = self.productImageData;
  config.audience = self.audience;
  config.consumer = self.consumer;
  config.isGeminiOptedIn = self.isGeminiOptedIn;
  // LINT.ThenChange(tips_module_config.h:Copy)
  return config;
}

#pragma mark - MagicStackModule

- (ContentSuggestionsModuleType)type {
  if (self.identifier == TipIdentifier::kLensShop &&
      self.productImageData.length > 0) {
    return ContentSuggestionsModuleType::kTipsWithProductImage;
  }
  return ContentSuggestionsModuleType::kTips;
}

#pragma mark - IconDetailViewConfig

- (NSString*)titleText {
  switch (self.identifier) {
    case TipIdentifier::kUnknown:
      // An unknown tip does not use a title.
      return @"";
    case TipIdentifier::kLensSearch:
      return GetNSString(IDS_IOS_MAGIC_STACK_TIP_LENS_DEFAULT_TITLE);
    case TipIdentifier::kLensShop:
      return GetNSString(IDS_IOS_MAGIC_STACK_TIP_LENS_SHOP_TITLE);
    case TipIdentifier::kLensTranslate:
      return GetNSString(IDS_IOS_MAGIC_STACK_TIP_LENS_TRANSLATE_TITLE);
    case TipIdentifier::kAddressBarPosition:
      return GetNSString(IDS_IOS_MAGIC_STACK_TIP_ADDRESS_BAR_TITLE);
    case TipIdentifier::kSavePasswords:
      return GetNSString(IDS_IOS_MAGIC_STACK_TIP_SAVE_PASSWORD_TITLE);
    case TipIdentifier::kAutofillPasswords:
      return GetNSString(IDS_IOS_MAGIC_STACK_TIP_AUTOFILL_PASSWORDS_TITLE);
    case TipIdentifier::kEnhancedSafeBrowsing:
      return GetNSString(IDS_IOS_MAGIC_STACK_TIP_SAFE_BROWSING_TITLE);
    case TipIdentifier::kNTPTheme:
      return GetNSString(IDS_IOS_MAGIC_STACK_TIP_NTP_THEME_TITLE);
    case TipIdentifier::kNTPCustomization:
      if (segmentation_platform::features::
              IsMagicStackNTPCustomizationTipIosActionableEnabled()) {
        return GetNSString(IDS_IOS_NTP_CUSTOMIZATION_PROMO_TITLE);
      }
      return GetNSString(IDS_IOS_MAGIC_STACK_TIP_NTP_THEME_TITLE);
    case TipIdentifier::kTipsNotifications:
      return GetNSString(IDS_IOS_MAGIC_STACK_TIP_TIPS_NOTIFICATION_TITLE);
    case TipIdentifier::kGemini:
      return GetNSString(IDS_IOS_MAGIC_STACK_TIP_GEMINI_TITLE);
  }
}

- (NSString*)descriptionText {
  switch (self.identifier) {
    case TipIdentifier::kUnknown:
      // An unknown tip does not use a description.
      return @"";
    case TipIdentifier::kLensSearch:
      return GetNSString(IDS_IOS_MAGIC_STACK_TIP_LENS_DEFAULT_DESCRIPTION);
    case TipIdentifier::kLensShop:
      return GetNSString(IDS_IOS_MAGIC_STACK_TIP_LENS_SHOP_DESCRIPTION);
    case TipIdentifier::kLensTranslate:
      return GetNSString(IDS_IOS_MAGIC_STACK_TIP_LENS_TRANSLATE_DESCRIPTION);
    case TipIdentifier::kAddressBarPosition:
      return GetNSString(IDS_IOS_MAGIC_STACK_TIP_ADDRESS_BAR_DESCRIPTION);
    case TipIdentifier::kSavePasswords:
      return GetNSString(IDS_IOS_MAGIC_STACK_TIP_SAVE_PASSWORD_DESCRIPTION);
    case TipIdentifier::kAutofillPasswords:
      return GetNSString(
          IDS_IOS_MAGIC_STACK_TIP_AUTOFILL_PASSWORDS_DESCRIPTION);
    case TipIdentifier::kEnhancedSafeBrowsing:
      return GetNSString(IDS_IOS_MAGIC_STACK_TIP_SAFE_BROWSING_DESCRIPTION);
    case TipIdentifier::kNTPTheme:
      return GetNSString(IDS_IOS_MAGIC_STACK_TIP_NTP_THEME_DESCRIPTION);
    case TipIdentifier::kTipsNotifications:
      return GetNSString(IDS_IOS_MAGIC_STACK_TIP_TIPS_NOTIFICATION_DESCIPTION);
    case TipIdentifier::kNTPCustomization:
      return GetNSString(IDS_IOS_MAGIC_STACK_TIP_NTP_CUSTOMIZATION_DESCRIPTION);
    case TipIdentifier::kGemini:
      if (self.isGeminiOptedIn) {
        return GetNSString(
            IDS_IOS_MAGIC_STACK_TIP_GEMINI_DESCRIPTION_TAB_SHARING);
      }
      switch (segmentation_platform::features::
                  GetMagicStackGeminiTipIosSubheaderVariant()) {
        case segmentation_platform::features::
            MagicStackGeminiTipSubheaderVariant::kValueInCUJs:
          return GetNSString(IDS_IOS_MAGIC_STACK_TIP_GEMINI_DESCRIPTION_CUJS);
        case segmentation_platform::features::
            MagicStackGeminiTipSubheaderVariant::kTabSharing:
          return GetNSString(
              IDS_IOS_MAGIC_STACK_TIP_GEMINI_DESCRIPTION_TAB_SHARING);
        case segmentation_platform::features::
            MagicStackGeminiTipSubheaderVariant::kMultiTab:
          return GetNSString(
              IDS_IOS_MAGIC_STACK_TIP_GEMINI_DESCRIPTION_MULTI_TAB);
      }
  }
}

- (IconDetailViewLayoutType)layoutType {
  return IconDetailViewLayoutType::kHero;
}

- (NSString*)accessibilityIdentifier {
  switch (self.identifier) {
    case TipIdentifier::kUnknown:
      return kUnknownAccessibilityID;
    case TipIdentifier::kLensSearch:
      return kLensSearchAccessibilityID;
    case TipIdentifier::kLensShop:
      return kLensShopAccessibilityID;
    case TipIdentifier::kLensTranslate:
      return kLensTranslateAccessibilityID;
    case TipIdentifier::kAddressBarPosition:
      return kAddressBarPositionAccessibilityID;
    case TipIdentifier::kSavePasswords:
      return kSavePasswordsAccessibilityID;
    case TipIdentifier::kAutofillPasswords:
      return kAutofillPasswordsAccessibilityID;
    case TipIdentifier::kEnhancedSafeBrowsing:
      return kEnhancedSafeBrowsingAccessibilityID;
    case TipIdentifier::kNTPTheme:
      return kNTPThemeAccessibilityID;
    case TipIdentifier::kTipsNotifications:
      return kTipsNotificationsAccessibilityID;
    case TipIdentifier::kNTPCustomization:
      return kNTPCustomizationAccessibilityID;
    case TipIdentifier::kGemini:
      return kGeminiTipAccessibilityID;
  }
}

- (UIImage*)backgroundImage {
  return [self productImage];
}

- (Symbol)symbol {
  return SymbolForTip(self.identifier);
}

- (NSString*)iconName {
  switch (self.identifier) {
    case TipIdentifier::kNTPTheme:
      return kNTPThemeTipIconImageName;
#if BUILDFLAG(IOS_USE_BRANDED_ASSETS)
    case TipIdentifier::kGemini:
      return kGeminiTipIconImageName;
#endif  // BUILDFLAG(IOS_USE_BRANDED_ASSETS)
    default:
      return nil;
  }
}

- (IconViewSourceType)iconSource {
  switch (self.identifier) {
    case TipIdentifier::kNTPTheme:
      return IconViewSourceType::kImage;
#if BUILDFLAG(IOS_USE_BRANDED_ASSETS)
    case TipIdentifier::kGemini:
      return IconViewSourceType::kImage;
#endif  // BUILDFLAG(IOS_USE_BRANDED_ASSETS)
    default:
      return IconViewSourceType::kSymbol;
  }
}

- (NSArray<UIColor*>*)symbolColorPalette {
  switch (self.identifier) {
    case TipIdentifier::kTipsNotifications:
      if (segmentation_platform::features::
              IsMagicStackTipsNotificationTipIosActionableEnabled()) {
        return @[ [UIColor colorNamed:kBlue600Color] ];
      }
      return @[ [UIColor whiteColor] ];
    case TipIdentifier::kAddressBarPosition:
    case TipIdentifier::kEnhancedSafeBrowsing:
    case TipIdentifier::kNTPCustomization:
      return @[ [UIColor whiteColor] ];
    case TipIdentifier::kSavePasswords:
    case TipIdentifier::kAutofillPasswords:
#if BUILDFLAG(IS_IOS_MACCATALYST)
      return @[ [UIColor whiteColor] ];
#else
      return nil;
#endif  // BUILDFLAG(IS_IOS_MACCATALYST)
    default:
      // `nil` indicates that the icon should be shown in its default color.
      return nil;
  }
}

- (UIColor*)symbolBackgroundColor {
  switch (self.identifier) {
    case TipIdentifier::kAddressBarPosition:
      return [UIColor colorNamed:kPurple500Color];
    case TipIdentifier::kSavePasswords:
    case TipIdentifier::kAutofillPasswords:
#if BUILDFLAG(IS_IOS_MACCATALYST)
      return [UIColor colorNamed:kYellow500Color];
#else
      return [UIColor colorNamed:kSolidWhiteColor];
#endif  // BUILDFLAG(IS_IOS_MACCATALYST)
    case TipIdentifier::kEnhancedSafeBrowsing:
      return [UIColor colorNamed:kBlue500Color];
    case TipIdentifier::kTipsNotifications:
      if (segmentation_platform::features::
              IsMagicStackTipsNotificationTipIosActionableEnabled()) {
        return nil;
      }
      return [UIColor colorNamed:kPink500Color];
    case TipIdentifier::kNTPCustomization:
      if (segmentation_platform::features::
              IsMagicStackNTPCustomizationTipIosActionableEnabled()) {
        return [UIColor colorNamed:kGrey600Color];
      }
      return [UIColor colorNamed:kPurple500Color];
    case TipIdentifier::kNTPTheme:
      return nil;
#if BUILDFLAG(IOS_USE_BRANDED_ASSETS)
    case TipIdentifier::kGemini:
      return nil;
#endif  // BUILDFLAG(IOS_USE_BRANDED_ASSETS)
    default:
      return [UIColor colorNamed:kBackgroundColor];
  }
}

- (CGFloat)iconWidth {
  switch (self.identifier) {
    case TipIdentifier::kNTPTheme:
      return kNTPThemeIconWidth;
#if BUILDFLAG(IOS_USE_BRANDED_ASSETS)
    case TipIdentifier::kGemini:
      return kGeminiTipIconWidth;
#endif  // BUILDFLAG(IOS_USE_BRANDED_ASSETS)
    default:
      return kSymbolWidth;
  }
}

- (Symbol)badgeSymbol {
  if (!self.badgeSymbolConfig.has_value()) {
    return SymbolNone;
  }
  return self.badgeSymbolConfig.value();
}

- (NSArray<UIColor*>*)badgeColorPalette {
  if (!self.badgeSymbolConfig.has_value()) {
    return nil;
  }
  return [self productImage] ? nil : @[ [UIColor whiteColor] ];
}

- (BadgeShapeConfig)badgeShapeConfig {
  if (!self.badgeSymbolConfig.has_value()) {
    return {};
  }

  if ([self productImage]) {
    return {
        IconDetailViewBadgeShape::kSquare, kProductImageBadgeSize,
        kProductImageBadgeCornerRadius,    kProductImageBadgeCornerRadius,
        kProductImageBadgeCornerRadius,    kProductImageBadgeBottomRightRadius};
  }

  return {IconDetailViewBadgeShape::kCircle, kDefaultBadgeSize};
}

- (UIColor*)badgeBackgroundColor {
  switch (self.identifier) {
    case TipIdentifier::kLensShop: {
      if ([self productImage]) {
        return [UIColor colorNamed:kBackgroundColor];
      }
      return [UIColor colorNamed:kPink500Color];
    }
    case TipIdentifier::kLensTranslate:
      return [UIColor colorNamed:kBlue500Color];
    default:
      return nil;
  }
}

- (BOOL)showSwitch {
  return self.identifier == TipIdentifier::kTipsNotifications &&
         segmentation_platform::features::
             IsMagicStackTipsNotificationTipIosActionableEnabled();
}

#pragma mark - IconDetailViewTapDelegate

- (void)didTapIconDetailView:(IconDetailView*)view {
  CHECK_NE(view.identifier, nil);

  TipIdentifier tip =
      TipIdentifierForName(base::SysNSStringToUTF8(view.identifier));

  CHECK_NE(tip, TipIdentifier::kUnknown);

  [self.audience didSelectTip:tip];
}

- (void)didToggleSwitchInIconDetailView:(IconDetailView*)view isOn:(BOOL)isOn {
  [self.audience didToggleTipsNotificationsSwitch:isOn];
}

#pragma mark - Private

- (UIImage*)productImage {
  return [UIImage imageWithData:self.productImageData];
}

@end
