// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/catalogs/ui/default_browser_promo_catalog_view_controller.h"

#import "base/apple/foundation_util.h"
#import "base/notreached.h"
#import "ios/chrome/browser/catalogs/ui/details_view_controllers/default_browser_passive_promo_catalog_view_controller.h"
#import "ios/chrome/browser/catalogs/ui/promo_catalog_view_controller+subclassing.h"
#import "ios/chrome/browser/content_suggestions/default_browser/ui/default_browser_config.h"
#import "ios/chrome/browser/content_suggestions/magic_stack/ui/magic_stack_module_container.h"
#import "ios/chrome/browser/default_browser/promo/contextual/coordinator/contextual_default_browser_promo_mediator.h"
#import "ios/chrome/browser/default_browser/promo/contextual/public/contextual_default_browser_promo_constants.h"
#import "ios/chrome/browser/default_browser/promo/contextual/ui/contextual_default_browser_promo_view_controller.h"
#import "ios/chrome/browser/default_browser/promo/post_default_abandonment/ui/post_default_abandonment_promo_provider.h"
#import "ios/chrome/browser/default_browser/promo/post_restore/coordinator/post_restore_default_browser_promo_provider.h"
#import "ios/chrome/browser/default_browser/promo/tailored/ui/all_tabs_default_browser_promo_view_provider.h"
#import "ios/chrome/browser/default_browser/promo/tailored/ui/made_for_ios_default_browser_promo_view_provider.h"
#import "ios/chrome/browser/default_browser/promo/tailored/ui/stay_safe_default_browser_promo_view_provider.h"
#import "ios/chrome/browser/first_run/default_browser/ui/default_browser_android_switcher_screen_view_controller.h"
#import "ios/chrome/browser/first_run/default_browser/ui/default_browser_animated_screen_view_controller.h"
#import "ios/chrome/browser/first_run/default_browser/ui/default_browser_screen_view_controller.h"
#import "ios/chrome/browser/infobars/model/infobar_type.h"
#import "ios/chrome/browser/infobars/ui_bundled/banners/infobar_banner_delegate.h"
#import "ios/chrome/browser/infobars/ui_bundled/banners/infobar_banner_view_controller.h"
#import "ios/chrome/browser/settings/ui_bundled/settings_navigation_controller.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/table_view/table_view_model.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/banner_promo_view.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/common/ui/promo_style/promo_style_view_controller.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/public/provider/chrome/browser/branded_images/branded_images_api.h"
#import "ui/base/l10n/l10n_util_mac.h"

namespace {

// Sections used in the Default Browser Promo Catalog page.
enum SectionIdentifier {
  kSectionIdentifierFullscreen = kSectionIdentifierEnumZero,
  kSectionIdentifierAlert,
  kSectionIdentifierBannerAndCard,
};

// Item types used in the Default Browser Promo Catalog page.
enum ItemType {
  kItemTypeHeader = kItemTypeEnumZero,
  // Fullscreen & Sheet promos.
  kItemTypeContextualGemini,
  kItemTypeFirstRunAndroidSwitcher,
  kItemTypeFirstRunAnimated,
  kItemTypeFirstRunStaticSteps,
  kItemTypeGenericVideo,
  kItemTypeTailoredAllTabs,
  kItemTypeTailoredMadeForIOS,
  kItemTypeTailoredStaySafe,
  // Alert promos.
  kItemTypePostDefaultAbandonmentAlert,
  kItemTypePostRestoreAlert,
  // Banner & Card promos.
  kItemTypeMagicStackCard,
  kItemTypeNonModalInfobarBanner,
  kItemTypeSettingsPassiveCard,
  kItemTypeToolbarTopBanner,
};

// Title of the catalog page.
NSString* const kCatalogTitle = @"Default Browser Promo Catalog";

// Section header titles.
NSString* const kFullscreenHeaderTitle = @"Fullscreen & Sheet Promos";
NSString* const kAlertHeaderTitle = @"Alert Promos";
NSString* const kBannerAndCardHeaderTitle = @"Banner & Card Promos";

// Layout constants for inline banner and card preview screens. The banner and
// card views do not style their own container, so these values approximate the
// production containers. Nothing keeps them in sync with production.
constexpr CGFloat kPreviewTopMargin = 20.0;
constexpr CGFloat kPreviewHorizontalMargin = 16.0;
constexpr CGFloat kInfobarHorizontalMargin = 8.0;
constexpr CGFloat kInfobarMaxWidth = 398.0;
constexpr CGFloat kMagicStackCornerRadius = 24.0;

}  // namespace

@interface DefaultBrowserPromoCatalogViewController () <BannerPromoViewDelegate,
                                                        InfobarBannerDelegate>
@end

@implementation DefaultBrowserPromoCatalogViewController

#pragma mark - UIViewController

- (void)viewDidLoad {
  [super viewDidLoad];
  self.title = kCatalogTitle;
  [self loadModel];
}

#pragma mark - LegacyChromeTableViewController

- (void)loadModel {
  [super loadModel];

  [self addSectionWithIdentifier:kSectionIdentifierFullscreen
                     headerTitle:kFullscreenHeaderTitle
                  headerItemType:kItemTypeHeader];

  [self addPromoRowWithType:kItemTypeContextualGemini
                      title:@"Contextual Promo: Gemini"
                   subtitle:@"Half-sheet promo with Gemini Lottie animation"
                  toSection:kSectionIdentifierFullscreen];

  [self addPromoRowWithType:kItemTypeFirstRunAndroidSwitcher
                      title:@"First Run: Android Switcher"
                   subtitle:
                       @"First Run promo highlighting Google apps integration"
                  toSection:kSectionIdentifierFullscreen];

  [self addPromoRowWithType:kItemTypeFirstRunAnimated
                      title:@"First Run: Animated"
                   subtitle:@"First Run promo with Lottie instructions "
                            @"animation"
                  toSection:kSectionIdentifierFullscreen];

  [self addPromoRowWithType:kItemTypeFirstRunStaticSteps
                      title:@"First Run / Set Up List: Static Steps"
                   subtitle:@"Promo with banner and numbered steps (shared by "
                            @"FRE and Set Up List)"
                  toSection:kSectionIdentifierFullscreen];

  [self addPromoRowWithType:kItemTypeGenericVideo
                      title:@"Generic Video Promo"
                   subtitle:@"Fullscreen animated instructions promo (shared "
                            @"by Standard, Off-Cycle, and Remind Me Later)"
                  toSection:kSectionIdentifierFullscreen];

  [self addPromoRowWithType:kItemTypeTailoredAllTabs
                      title:@"Tailored: All Tabs"
                   subtitle:
                       @"Tailored promo highlighting open tabs across devices"
                  toSection:kSectionIdentifierFullscreen];

  [self addPromoRowWithType:kItemTypeTailoredMadeForIOS
                      title:@"Tailored: Made for iOS"
                   subtitle:@"Tailored promo highlighting iOS integration"
                  toSection:kSectionIdentifierFullscreen];

  [self addPromoRowWithType:kItemTypeTailoredStaySafe
                      title:@"Tailored: Stay Safe"
                   subtitle:
                       @"Tailored promo highlighting Safe Browsing protection"
                  toSection:kSectionIdentifierFullscreen];

  [self addSectionWithIdentifier:kSectionIdentifierAlert
                     headerTitle:kAlertHeaderTitle
                  headerItemType:kItemTypeHeader];

  [self addPromoRowWithType:kItemTypePostDefaultAbandonmentAlert
                      title:@"Post-Default Browser Abandonment Alert"
                   subtitle:@"System alert shown after switching away from "
                            @"Chrome as default browser"
                  toSection:kSectionIdentifierAlert];

  [self addPromoRowWithType:kItemTypePostRestoreAlert
                      title:@"Post-Restore Default Browser Alert"
                   subtitle:@"System alert shown after restoring the device"
                  toSection:kSectionIdentifierAlert];

  [self addSectionWithIdentifier:kSectionIdentifierBannerAndCard
                     headerTitle:kBannerAndCardHeaderTitle
                  headerItemType:kItemTypeHeader];

  [self addPromoRowWithType:kItemTypeMagicStackCard
                      title:@"Magic Stack Card"
                   subtitle:@"Default Browser module displayed in the NTP "
                            @"Magic Stack"
                  toSection:kSectionIdentifierBannerAndCard];

  [self addPromoRowWithType:kItemTypeNonModalInfobarBanner
                      title:@"Non-Modal Infobar Banner"
                   subtitle:@"Top infobar banner (shared by Omnibox Paste, App "
                            @"Switcher, and Share triggers)"
                  toSection:kSectionIdentifierBannerAndCard];

  [self addPromoRowWithType:kItemTypeSettingsPassiveCard
                      title:@"Settings Passive Promo Card"
                   subtitle:@"Inline passive promo card displayed at the top "
                            @"of Settings"
                  toSection:kSectionIdentifierBannerAndCard];

  [self addPromoRowWithType:kItemTypeToolbarTopBanner
                      title:@"Toolbar Top Banner"
                   subtitle:@"Persistent banner displayed above the primary "
                            @"toolbar"
                  toSection:kSectionIdentifierBannerAndCard];
}

#pragma mark - UITableViewDelegate

- (void)tableView:(UITableView*)tableView
    didSelectRowAtIndexPath:(NSIndexPath*)indexPath {
  [tableView deselectRowAtIndexPath:indexPath animated:YES];
  if (self.presentedViewController) {
    return;
  }

  ItemType itemType = static_cast<ItemType>(
      [self.tableViewModel itemTypeForIndexPath:indexPath]);
  [self presentPreviewForItemType:itemType];
}

#pragma mark - BannerPromoViewDelegate

- (void)bannerPromoWasTapped:(BannerPromoView*)bannerPromoView {
  [self popDetailPreviewIfNeeded];
}

- (void)bannerPromoCloseButtonWasTapped:(BannerPromoView*)bannerPromoView {
  [self popDetailPreviewIfNeeded];
}

#pragma mark - InfobarBannerDelegate

- (void)bannerInfobarButtonWasPressed:(UIButton*)sender {
  [self popDetailPreviewIfNeeded];
}

- (void)dismissInfobarBannerForUserInteraction:(BOOL)userInitiated {
  [self popDetailPreviewIfNeeded];
}

- (void)presentInfobarModalFromBanner {
  // Non-modal Default Browser banners do not present a modal.
  NOTREACHED();
}

- (void)infobarBannerWasDismissed {
  // No-op in catalog preview.
}

#pragma mark - Private

// Routes `itemType` to its corresponding standalone preview.
- (void)presentPreviewForItemType:(ItemType)itemType {
  switch (itemType) {
    case kItemTypeHeader:
      NOTREACHED();
    case kItemTypeContextualGemini:
      [self presentContextualGeminiPromo];
      return;
    case kItemTypeFirstRunAndroidSwitcher:
      [self
          presentFirstRunPromo:
              [[DefaultBrowserAndroidSwitcherScreenViewController alloc] init]];
      return;
    case kItemTypeFirstRunAnimated: {
      DefaultBrowserAnimatedScreenViewController* viewController =
          [[DefaultBrowserAnimatedScreenViewController alloc] init];
      viewController.shouldHideBanner = YES;
      [self presentFirstRunPromo:viewController];
      return;
    }
    case kItemTypeFirstRunStaticSteps:
      [self presentFirstRunPromo:[[DefaultBrowserScreenViewController alloc]
                                     init]];
      return;
    case kItemTypeGenericVideo:
      [self presentDefaultBrowserPromoWithRemindMeLater:YES
                              useDefaultAppsDestination:
                                  IsDefaultAppsDestinationAvailable()];
      return;
    case kItemTypeTailoredAllTabs:
      [self presentViewProviderPromo:[[AllTabsDefaultBrowserPromoViewProvider
                                         alloc] init]];
      return;
    case kItemTypeTailoredMadeForIOS:
      [self presentViewProviderPromo:[[MadeForIOSDefaultBrowserPromoViewProvider
                                         alloc] init]];
      return;
    case kItemTypeTailoredStaySafe:
      [self presentViewProviderPromo:[[StaySafeDefaultBrowserPromoViewProvider
                                         alloc] init]];
      return;
    case kItemTypePostDefaultAbandonmentAlert:
      [self
          presentAlertProviderPromo:[[PostDefaultBrowserAbandonmentPromoProvider
                                        alloc] init]];
      return;
    case kItemTypePostRestoreAlert:
      [self presentAlertProviderPromo:[[PostRestoreDefaultBrowserPromoProvider
                                          alloc] init]];
      return;
    case kItemTypeMagicStackCard:
      [self pushMagicStackCardPreview];
      return;
    case kItemTypeNonModalInfobarBanner:
      [self pushNonModalInfobarBannerPreview];
      return;
    case kItemTypeSettingsPassiveCard:
      [self.navigationController
          pushViewController:[[DefaultBrowserPassivePromoCatalogViewController
                                 alloc] init]
                    animated:YES];
      return;
    case kItemTypeToolbarTopBanner:
      [self pushToolbarTopBannerPreview];
      return;
  }
}

// Presents the Gemini contextual Default Browser promo.
- (void)presentContextualGeminiPromo {
  ContextualDefaultBrowserPromoViewController* viewController =
      [[ContextualDefaultBrowserPromoViewController alloc] init];
  ContextualDefaultBrowserPromoMediator* mediator =
      [[ContextualDefaultBrowserPromoMediator alloc]
          initWithPromoType:ContextualDefaultBrowserPromoType::kGemini];
  // Setting the consumer pushes the content of the promo to `viewController`.
  // The mediator is not needed after that.
  mediator.consumer = viewController;
  [mediator disconnect];
  viewController.actionHandler = self;
  [self presentViewController:viewController animated:YES completion:nil];
}

// Presents a First Run `PromoStyleViewController` Default Browser variant.
- (void)presentFirstRunPromo:(PromoStyleViewController*)viewController {
  viewController.delegate = self;
  viewController.modalPresentationStyle = UIModalPresentationFormSheet;
  [self presentViewController:viewController animated:YES completion:nil];
}

// Pushes a detail screen showcasing the Magic Stack Default Browser card.
- (void)pushMagicStackCardPreview {
  UIViewController* previewController =
      [self createDetailPreviewControllerWithTitle:@"Magic Stack Card"];

  MagicStackModuleContainer* cardContainer =
      [[MagicStackModuleContainer alloc] initWithFrame:CGRectZero noInset:NO];
  cardContainer.translatesAutoresizingMaskIntoConstraints = NO;
  cardContainer.backgroundColor = [UIColor colorNamed:kBackgroundColor];
  cardContainer.layer.cornerRadius = kMagicStackCornerRadius;
  cardContainer.clipsToBounds = YES;
  [cardContainer configureWithConfig:[[DefaultBrowserConfig alloc] init]];

  [previewController.view addSubview:cardContainer];
  UILayoutGuide* safeArea = previewController.view.safeAreaLayoutGuide;
  AddSameConstraintsToSidesWithInsets(
      cardContainer, safeArea,
      LayoutSides::kTop | LayoutSides::kLeading | LayoutSides::kTrailing,
      NSDirectionalEdgeInsetsMake(kPreviewTopMargin, kPreviewHorizontalMargin,
                                  0, kPreviewHorizontalMargin));

  [self.navigationController pushViewController:previewController animated:YES];
}

// Pushes a detail screen showcasing the non-modal Default Browser infobar
// banner.
- (void)pushNonModalInfobarBannerPreview {
  UIViewController* previewController =
      [self createDetailPreviewControllerWithTitle:@"Non-Modal Infobar Banner"];

  InfobarBannerViewController* bannerViewController =
      [[InfobarBannerViewController alloc]
          initWithDelegate:self
             presentsModal:NO
                      type:InfobarType::kInfobarTypeConfirm];
  [bannerViewController
      setTitleText:
          l10n_util::GetNSString(
              IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_TITLE)];
  [bannerViewController
      setSubtitleText:
          l10n_util::GetNSString(
              IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_DESCRIPTION)];
  [bannerViewController
      setButtonText:l10n_util::GetNSString(
                        IDS_IOS_DEFAULT_NON_MODAL_PRIMARY_BUTTON_TEXT)];
  UIImage* icon = ios::provider::GetBrandedImage(
      ios::provider::BrandedImage::kNonModalDefaultBrowserPromo);
  [bannerViewController setIconImage:icon];
  [bannerViewController setUseIconBackgroundTint:NO];

  // Wrap `bannerViewController.view` in an intermediate container because
  // `InfobarBannerViewController` applies touch-scale transforms to its
  // `superview`.
  UIView* bannerWrapper = [[UIView alloc] init];
  bannerWrapper.translatesAutoresizingMaskIntoConstraints = NO;
  [previewController.view addSubview:bannerWrapper];

  [previewController addChildViewController:bannerViewController];
  bannerViewController.view.translatesAutoresizingMaskIntoConstraints = NO;
  [bannerWrapper addSubview:bannerViewController.view];
  AddSameConstraints(bannerViewController.view, bannerWrapper);
  [bannerViewController didMoveToParentViewController:previewController];

  UILayoutGuide* safeArea = previewController.view.safeAreaLayoutGuide;
  NSLayoutConstraint* fillWidthConstraint = [bannerWrapper.widthAnchor
      constraintEqualToAnchor:safeArea.widthAnchor
                     constant:-2 * kInfobarHorizontalMargin];
  fillWidthConstraint.priority = UILayoutPriorityDefaultHigh;

  [NSLayoutConstraint activateConstraints:@[
    [bannerWrapper.topAnchor constraintEqualToAnchor:safeArea.topAnchor
                                            constant:kPreviewTopMargin],
    [bannerWrapper.centerXAnchor
        constraintEqualToAnchor:safeArea.centerXAnchor],
    [bannerWrapper.leadingAnchor
        constraintGreaterThanOrEqualToAnchor:safeArea.leadingAnchor
                                    constant:kInfobarHorizontalMargin],
    [bannerWrapper.trailingAnchor
        constraintLessThanOrEqualToAnchor:safeArea.trailingAnchor
                                 constant:-kInfobarHorizontalMargin],
    [bannerWrapper.widthAnchor
        constraintLessThanOrEqualToConstant:kInfobarMaxWidth],
    fillWidthConstraint,
  ]];

  [self.navigationController pushViewController:previewController animated:YES];
}

// Pushes a detail screen showcasing the toolbar Default Browser top banner.
- (void)pushToolbarTopBannerPreview {
  UIViewController* previewController =
      [self createDetailPreviewControllerWithTitle:@"Toolbar Top Banner"];

  BannerPromoView* bannerView = [[BannerPromoView alloc] init];
  bannerView.translatesAutoresizingMaskIntoConstraints = NO;
  bannerView.backgroundColor = [UIColor colorNamed:kBannerPromoBackgroundColor];
  bannerView.delegate = self;
  [previewController.view addSubview:bannerView];

  UILayoutGuide* safeArea = previewController.view.safeAreaLayoutGuide;
  AddSameConstraintsToSides(bannerView, previewController.view,
                            LayoutSides::kLeading | LayoutSides::kTrailing);
  [bannerView.topAnchor constraintEqualToAnchor:safeArea.topAnchor].active =
      YES;

  [self.navigationController pushViewController:previewController animated:YES];
}

// Creates a grouped-background detail view controller with a "Done" button.
- (UIViewController*)createDetailPreviewControllerWithTitle:(NSString*)title {
  UIViewController* previewController = [[UIViewController alloc] init];
  previewController.title = title;
  previewController.view.backgroundColor =
      [UIColor colorNamed:kGroupedPrimaryBackgroundColor];
  SettingsNavigationController* settingsNavigationController =
      base::apple::ObjCCast<SettingsNavigationController>(
          self.navigationController);
  if (settingsNavigationController) {
    previewController.navigationItem.rightBarButtonItem =
        [settingsNavigationController doneButton];
  }
  return previewController;
}

// Pops the currently pushed inline preview screen back to `self`, if active.
- (void)popDetailPreviewIfNeeded {
  if (self.navigationController.topViewController != self) {
    [self.navigationController popToViewController:self animated:YES];
  }
}

@end
