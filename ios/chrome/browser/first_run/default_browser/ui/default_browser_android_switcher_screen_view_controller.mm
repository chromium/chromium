// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/first_run/default_browser/ui/default_browser_android_switcher_screen_view_controller.h"

#import "build/branding_buildflags.h"
#import "ios/chrome/browser/first_run/default_browser/ui/default_browser_screen_view_controller+subclassing.h"
#import "ios/chrome/browser/first_run/public/features.h"
#import "ios/chrome/browser/first_run/public/first_run_constants.h"
#import "ios/chrome/browser/shared/ui/image/image_names.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/shared/ui/table_view/content_configuration/colorful_symbol_content_configuration.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/common/ui/instruction_view/instruction_view.h"
#import "ios/chrome/common/ui/promo_style/promo_style_view_controller.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/device_form_factor.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

// Point size for the leading symbol icon in each feature row.
constexpr CGFloat kLeadingSymbolImagePointSize = 18.0;

// Vertical margins for the promo layout.
constexpr CGFloat kBannerTopMargin = 48.0;
constexpr CGFloat kBannerBottomMargin = 8.0;
constexpr CGFloat kSubtitleBottomMargin = 24.0;

// Returns the banner image name for the promo screen.
NSString* BannerImageName() {
#if BUILDFLAG(IOS_USE_BRANDED_ASSETS)
  return kChromeDefaultBrowser1pBannerImage;
#else
  return kChromiumDefaultBrowser1pBannerImage;
#endif
}

// Creates the leading icon view for a feature row with `symbol`.
UIView* CreateFeatureIconView(Symbol symbol) {
  ColorfulSymbolContentConfiguration* configuration =
      [[ColorfulSymbolContentConfiguration alloc] init];
  configuration.symbolImage =
      SymbolTemplateWithPointSize(symbol, kLeadingSymbolImagePointSize);
  configuration.symbolBackgroundColor =
      [UIColor colorNamed:kPrimaryBackgroundColor];
  configuration.symbolTintColor = [UIColor colorNamed:kBlueColor];
  return [configuration makeContentView];
}

}  // namespace

@implementation DefaultBrowserAndroidSwitcherScreenViewController {
  // Feature shown in the Lens slot of the promo.
  AndroidSwitcherLensSlotFeature _lensSlotFeature;
}

#pragma mark - UIViewController

- (void)viewDidLoad {
  // Keep any disclaimer top-aligned beneath the feature card and add fixed top
  // spacing above the banner.
  self.topAlignedLayout = YES;
  self.additionalSafeAreaInsets = UIEdgeInsetsMake(kBannerTopMargin, 0, 0, 0);
  self.subtitleBottomMargin = kSubtitleBottomMargin;
  [super viewDidLoad];
  // Fit within narrow viewports without cropping the illustration.
  self.bannerImageView.contentMode = UIViewContentModeScaleAspectFit;
  self.view.accessibilityIdentifier = first_run::
      kFirstRunDefaultBrowserAndroidSwitcherScreenAccessibilityIdentifier;
}

#pragma mark - Subclassing

- (void)configureBanner {
  self.bannerSize = BannerImageSizeType::kShort;
  self.bannerName = BannerImageName();
  self.titleTopMarginWhenNoHeaderImage = kBannerBottomMargin;
}

- (BOOL)shouldTopAlignContentView {
  return YES;
}

- (NSString*)defaultTitleText {
  switch (first_run::GetAndroidSwitcherDefaultBrowserPromoInFREArm()) {
    case first_run::AndroidSwitcherDefaultBrowserPromoInFREArm::
        kGoogleEcosystem: {
      BOOL usesTablet =
          ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_TABLET;
      return l10n_util::GetNSString(
          usesTablet
              ? IDS_IOS_FIRST_RUN_DEFAULT_BROWSER_SCREEN_SWITCHER_GOOGLE_ECOSYSTEM_TITLE_IPAD
              : IDS_IOS_FIRST_RUN_DEFAULT_BROWSER_SCREEN_SWITCHER_GOOGLE_ECOSYSTEM_TITLE);
    }
    case first_run::AndroidSwitcherDefaultBrowserPromoInFREArm::kHybrid:
      return l10n_util::GetNSString(
          IDS_IOS_FIRST_RUN_DEFAULT_BROWSER_SCREEN_SWITCHER_HYBRID_TITLE);
  }
}

- (NSString*)defaultSubtitleText {
  return l10n_util::GetNSString(
      IDS_IOS_FIRST_RUN_DEFAULT_BROWSER_SCREEN_SWITCHER_SUBTITLE);
}

- (UIView*)contentViewForPromo {
  int lensSlotRowMessageID;
  Symbol lensSlotRowSymbol;
  switch (_lensSlotFeature) {
    case AndroidSwitcherLensSlotFeature::kLens:
      lensSlotRowMessageID =
          IDS_IOS_FIRST_RUN_DEFAULT_BROWSER_SCREEN_SWITCHER_LENS_ROW;
      lensSlotRowSymbol = SymbolCameraLens;
      break;
    case AndroidSwitcherLensSlotFeature::kSafeBrowsing:
      lensSlotRowMessageID =
          IDS_IOS_FIRST_RUN_DEFAULT_BROWSER_SCREEN_SWITCHER_SAFE_BROWSING_ROW;
      lensSlotRowSymbol = SymbolShield;
      break;
  }
  NSArray<NSString*>* instructions = @[
    l10n_util::GetNSString(
        IDS_IOS_FIRST_RUN_DEFAULT_BROWSER_SCREEN_SWITCHER_YOUTUBE_MAPS_ROW),
    l10n_util::GetNSString(
        IDS_IOS_FIRST_RUN_DEFAULT_BROWSER_SCREEN_SWITCHER_DRIVE_PHOTOS_ROW),
    l10n_util::GetNSString(lensSlotRowMessageID),
  ];
  NSArray<UIView*>* iconViews = @[
    CreateFeatureIconView(SymbolExternalLink),
    CreateFeatureIconView(SymbolShare),
    CreateFeatureIconView(lensSlotRowSymbol),
  ];

  return [[InstructionView alloc] initWithList:instructions
                                         style:InstructionViewStyleDefault
                                     iconViews:iconViews];
}

#pragma mark - DefaultBrowserAndroidSwitcherScreenConsumer

- (void)setLensSlotFeature:(AndroidSwitcherLensSlotFeature)lensSlotFeature {
  _lensSlotFeature = lensSlotFeature;
}

@end
