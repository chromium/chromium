// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/default_browser/promo/ui/default_browser_instructions_view_controller.h"

#import "base/i18n/rtl.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/animated_promo/animated_promo_configuration.h"
#import "ios/chrome/browser/shared/ui/animated_promo/animated_promo_utils.h"
#import "ios/chrome/browser/shared/ui/brick_configurations/animation_brick_configuration.h"
#import "ios/chrome/browser/shared/ui/brick_configurations/title_brick_configuration.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/common/ui/button_stack/button_stack_configuration.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/common/ui/instruction_view/instruction_view.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/device_form_factor.h"
#import "ui/base/l10n/l10n_util.h"

namespace {
// Video animation asset names.
NSString* const kDefaultBrowserAnimation = @"default_browser_animation";
NSString* const kDefaultBrowserAnimationRtl = @"default_browser_animation_rtl";
NSString* const kDefaultBrowserAnimationRtlDarkmode =
    @"default_browser_animation_rtl_darkmode";
NSString* const kDefaultBrowserDefaultAppsAnimation =
    @"default_browser_default_apps_animation";
NSString* const kDefaultBrowserDefaultAppsAnimationIpad =
    @"default_browser_default_apps_animation_ipad";
NSString* const kDefaultBrowserDefaultAppsAnimationRtl =
    @"default_browser_default_apps_animation_rtl";
NSString* const kDefaultBrowserDefaultAppsAnimationRtlIpad =
    @"default_browser_default_apps_animation_rtl_ipad";
NSString* const kDefaultBrowserAnimationIpad =
    @"default_browser_animation_ipad";
NSString* const kDefaultBrowserAnimationRtlIpad =
    @"default_browser_animation_rtl_ipad";

// Keys in the lottie assets.
NSString* const kBrowserAppKeypath = @"IDS_BROWSER_APP";
NSString* const kDefaultBrowserAppKeypath = @"IDS_DEFAULT_BROWSER_APP";
NSString* const kChromeKeypath = @"IDS_CHROME";
NSString* const kChromeSecondaryKeypath = @"IDS_CHROME_SECONDARY";
NSString* const kSettingsKeypath = @"IDS_IOS_SETTINGS";

// Returns the animation name.
NSString* AnimationAssetName(BOOL useDefaultAppsDestination) {
  BOOL isTablet = ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_TABLET;
  BOOL isRTL = base::i18n::IsRTL();
  if (useDefaultAppsDestination) {
    if (isTablet) {
      return isRTL ? kDefaultBrowserDefaultAppsAnimationRtlIpad
                   : kDefaultBrowserDefaultAppsAnimationIpad;
    }
    return isRTL ? kDefaultBrowserDefaultAppsAnimationRtl
                 : kDefaultBrowserDefaultAppsAnimation;
  }

  if (isTablet) {
    return isRTL ? kDefaultBrowserAnimationRtlIpad
                 : kDefaultBrowserAnimationIpad;
  }

  return isRTL ? kDefaultBrowserAnimationRtl : kDefaultBrowserAnimation;
}

// Returns the animation name in dark mode, or nil if the animation uses dynamic
// colors instead of a separate dark mode asset.
NSString* AnimationAssetNameDarkmode(BOOL useDefaultAppsDestination) {
  if (useDefaultAppsDestination ||
      ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_TABLET ||
      !base::i18n::IsRTL()) {
    return nil;
  }

  return kDefaultBrowserAnimationRtlDarkmode;
}

// Returns the color provider for the animations using dynamic colors.
NSDictionary<NSString*, UIColor*>* ColorProvider(
    BOOL useDefaultAppsDestination) {
  NSString* chromeSecondaryColor =
      (useDefaultAppsDestination &&
       ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_TABLET)
          ? kTextTertiaryColor
          : kTextSecondaryColor;
  return @{
    kSeparatorColor : [UIColor colorNamed:kSeparatorColor],
    kBlueColor : [UIColor colorNamed:kBlueColor],
    kGrey100Color : [UIColor colorNamed:kGrey100Color],
    kGrey200Color : [UIColor colorNamed:kGrey200Color],
    kBackgroundColor : [UIColor colorNamed:kBackgroundColor],
    kGroupedPrimaryBackgroundColor :
        [UIColor colorNamed:kGroupedPrimaryBackgroundColor],
    kGroupedSecondaryBackgroundColor :
        [UIColor colorNamed:kGroupedSecondaryBackgroundColor],
    kSecondaryBackgroundColor : [UIColor colorNamed:kSecondaryBackgroundColor],
    kTextfieldBackgroundColor : [UIColor colorNamed:kTextfieldBackgroundColor],
    kBlue600Color : [UIColor colorNamed:kBlue600Color],
    kBlue700Color : [UIColor colorNamed:kBlue700Color],
    kGrey300Color : [UIColor colorNamed:kGrey300Color],
    kPrimaryBackgroundColor : [UIColor colorNamed:kPrimaryBackgroundColor],
    kDarkerScrimBackgroundColor :
        [UIColor colorNamed:kDarkerScrimBackgroundColor],
    kTextPrimaryColor : [UIColor colorNamed:kTextPrimaryColor],
    // The chevron fill already has ~30% opacity in the Lottie JSON (for What's
    // New), so strip the color's alpha to avoid multiplying it twice.
    kLensOverlayConsentDialogAnimationPlayerButtonColor : [[UIColor
        colorNamed:kLensOverlayConsentDialogAnimationPlayerButtonColor]
        colorWithAlphaComponent:1.0],
    kBrowserAppKeypath : [UIColor colorNamed:kTextPrimaryColor],
    kChromeKeypath : [UIColor colorNamed:kTextPrimaryColor],
    kChromeSecondaryKeypath : [UIColor colorNamed:chromeSecondaryColor],
    kDefaultBrowserAppKeypath : [UIColor colorNamed:kTextPrimaryColor],
    kSettingsKeypath : [UIColor colorNamed:kTextPrimaryColor],
  };
}

}  // namespace

NSString* const kDefaultBrowserInstructionsViewAnimationViewId =
    @"DefaultBrowserInstructionsViewAnimationViewId";

NSString* const kDefaultBrowserInstructionsViewDarkAnimationViewId =
    @"DefaultBrowserInstructionsViewDarkAnimationViewId";

@implementation DefaultBrowserInstructionsViewController

- (instancetype)initWithDismissButton:(BOOL)hasDismissButton
                     hasRemindMeLater:(BOOL)hasRemindMeLater
            useDefaultAppsDestination:(BOOL)useDefaultAppsDestination
                             hasSteps:(BOOL)hasSteps
                            titleText:(NSString*)titleText {
  useDefaultAppsDestination |= IsDefaultAppsDestinationAvailable() &&
                               IsUseDefaultAppsDestinationForPromosEnabled();

  ButtonStackConfiguration* buttonStackConfiguration =
      [[ButtonStackConfiguration alloc] init];
  buttonStackConfiguration.primaryActionString =
      l10n_util::GetNSString(IDS_IOS_DEFAULT_BROWSER_PROMO_PRIMARY_BUTTON_TEXT);
  if (hasDismissButton) {
    buttonStackConfiguration.secondaryActionString = l10n_util::GetNSString(
        IDS_IOS_DEFAULT_BROWSER_PROMO_SECONDARY_BUTTON_TEXT);
  }
  if (hasRemindMeLater) {
    buttonStackConfiguration.tertiaryActionString = l10n_util::GetNSString(
        IDS_IOS_DEFAULT_BROWSER_PROMO_TERTIARY_BUTTON_TEXT);
  }

  AnimationBrickConfiguration* animationConfiguration =
      [[AnimationBrickConfiguration alloc] init];
  animationConfiguration.animationName =
      AnimationAssetName(useDefaultAppsDestination);
  animationConfiguration.accessibilityID =
      kDefaultBrowserInstructionsViewAnimationViewId;
  animationConfiguration.darkAccessibilityID =
      kDefaultBrowserInstructionsViewDarkAnimationViewId;
  NSString* darkAnimationName =
      AnimationAssetNameDarkmode(useDefaultAppsDestination);
  if (darkAnimationName) {
    animationConfiguration.darkAnimationName = darkAnimationName;
  } else {
    animationConfiguration.useLegacyDarkMode = NO;
    NSDictionary<NSString*, UIColor*>* colorProvider =
        ColorProvider(useDefaultAppsDestination);
    animationConfiguration.lightModeColorProvider = colorProvider;
    animationConfiguration.darkModeColorProvider = colorProvider;
  }
  animationConfiguration.animationBackgroundColor =
      [UIColor colorNamed:kGrey100Color];
  animationConfiguration.animationTextProvider = @{
    kBrowserAppKeypath :
        l10n_util::GetNSString(IDS_IOS_DEFAULT_BROWSER_VIDEO_PROMO_BROWSER_APP),
    kDefaultBrowserAppKeypath : l10n_util::GetNSString(
        IDS_IOS_DEFAULT_BROWSER_VIDEO_PROMO_DEFAULT_BROWSER_APP),
    kChromeKeypath : l10n_util::GetNSString(IDS_IOS_SHORT_PRODUCT_NAME),
    kChromeSecondaryKeypath :
        l10n_util::GetNSString(IDS_IOS_SHORT_PRODUCT_NAME),
    kSettingsKeypath : l10n_util::GetNSString(IDS_IOS_SETTINGS_TITLE)
  };

  TitleBrickConfiguration* titleConfiguration =
      [[TitleBrickConfiguration alloc] init];
  titleConfiguration.title =
      titleText ? titleText
                : l10n_util::GetNSString(
                      IDS_IOS_DEFAULT_BROWSER_VIDEO_PROMO_TITLE_TEXT);
  titleConfiguration.titleStyle = UIFontTextStyleTitle2;

  UIView* instructionView;

  if (hasSteps) {
    NSMutableArray* defaultBrowserSteps = [[NSMutableArray alloc] init];
    if (useDefaultAppsDestination) {
      [defaultBrowserSteps
          addObject:
              l10n_util::GetNSString(
                  IDS_IOS_FIRST_RUN_DEFAULT_BROWSER_SCREEN_DEFAULT_APPS_FIRST_STEP)];
      [defaultBrowserSteps
          addObject:
              l10n_util::GetNSString(
                  IDS_IOS_FIRST_RUN_DEFAULT_BROWSER_SCREEN_DEFAULT_APPS_SECOND_STEP)];
    } else {
      [defaultBrowserSteps
          addObject:l10n_util::GetNSString(
                        IDS_IOS_FIRST_RUN_DEFAULT_BROWSER_SCREEN_FIRST_STEP)];
      [defaultBrowserSteps
          addObject:l10n_util::GetNSString(
                        IDS_IOS_FIRST_RUN_DEFAULT_BROWSER_SCREEN_SECOND_STEP)];
    }
    [defaultBrowserSteps
        addObject:l10n_util::GetNSString(
                      IDS_IOS_FIRST_RUN_DEFAULT_BROWSER_SCREEN_THIRD_STEP)];

    instructionView =
        [[InstructionView alloc] initWithList:defaultBrowserSteps];
    instructionView.translatesAutoresizingMaskIntoConstraints = NO;
  } else {
    titleConfiguration.subtitle =
        useDefaultAppsDestination
            ? l10n_util::GetNSString(
                  IDS_IOS_DEFAULT_BROWSER_VIDEO_PROMO_DEFAULT_APPS_SUBTITLE_TEXT)
            : l10n_util::GetNSString(
                  IDS_IOS_DEFAULT_BROWSER_VIDEO_PROMO_SUBTITLE_TEXT);
  }

  AnimatedPromoConfiguration* config = [[AnimatedPromoConfiguration alloc]
      initWithAnimationBrickConfiguration:animationConfiguration
                 buttonStackConfiguration:buttonStackConfiguration
                  titleBrickConfiguration:titleConfiguration
                           underTitleView:instructionView];

  return [super initWithConfiguration:config];
}

@end
