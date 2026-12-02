// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/catalogs/ui/promo_catalog_view_controller.h"

#import "ios/chrome/browser/catalogs/ui/promo_catalog_view_controller+subclassing.h"
#import "ios/chrome/browser/default_browser/promo/ui/default_browser_instructions_view_controller.h"
#import "ios/chrome/browser/promos_manager/coordinator/standard_promo_alert_provider.h"
#import "ios/chrome/browser/promos_manager/coordinator/standard_promo_alert_util.h"
#import "ios/chrome/browser/promos_manager/coordinator/standard_promo_view_provider.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_detail_text_item.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_text_header_footer_item.h"
#import "ios/chrome/browser/shared/ui/table_view/table_view_model.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"

@implementation PromoCatalogViewController {
  // Retains the active `StandardPromoViewProvider` while its view controller
  // is presented so toolbar button targets remain alive.
  id<StandardPromoViewProvider> _activeViewProvider;
}

#pragma mark - Initialization

- (instancetype)init {
  return [super initWithStyle:UITableViewStyleInsetGrouped];
}

#pragma mark - UIViewController

- (void)didMoveToParentViewController:(UIViewController*)parent {
  [super didMoveToParentViewController:parent];
  if (!parent) {
    _activeViewProvider = nil;
  }
}

#pragma mark - Subclassing

- (void)addSectionWithIdentifier:(NSInteger)sectionIdentifier
                     headerTitle:(NSString*)headerTitle
                  headerItemType:(NSInteger)headerItemType {
  TableViewTextHeaderFooterItem* header =
      [[TableViewTextHeaderFooterItem alloc] initWithType:headerItemType];
  header.text = headerTitle;

  [self.tableViewModel addSectionWithIdentifier:sectionIdentifier];
  [self.tableViewModel setHeader:header
        forSectionWithIdentifier:sectionIdentifier];
}

- (void)addPromoRowWithType:(NSInteger)itemType
                      title:(NSString*)title
                   subtitle:(NSString*)subtitle
                  toSection:(NSInteger)sectionIdentifier {
  TableViewDetailTextItem* item =
      [[TableViewDetailTextItem alloc] initWithType:itemType];
  item.text = title;
  item.detailText = subtitle;
  item.allowMultilineDetailText = YES;
  item.textColor = [UIColor colorNamed:kTextPrimaryColor];
  item.accessoryType = UITableViewCellAccessoryDisclosureIndicator;
  item.accessibilityTraits |= UIAccessibilityTraitButton;

  [self.tableViewModel addItem:item toSectionWithIdentifier:sectionIdentifier];
}

- (void)presentViewProviderPromo:(id<StandardPromoViewProvider>)provider {
  _activeViewProvider = provider;
  UIViewController* viewController =
      [provider viewControllerWithActionHandler:self];
  viewController.presentationController.delegate = self;
  [self presentViewController:viewController animated:YES completion:nil];
}

- (void)presentAlertProviderPromo:
    (id<StandardPromoAlertProvider>)alertProvider {
  UIAlertController* alert =
      CreateStandardPromoAlert(alertProvider, /*default_action_block=*/nil,
                               /*cancel_action_block=*/nil);
  [self presentViewController:alert animated:YES completion:nil];
}

- (void)presentDefaultBrowserPromoWithRemindMeLater:(BOOL)hasRemindMeLater
                          useDefaultAppsDestination:
                              (BOOL)useDefaultAppsDestination {
  DefaultBrowserInstructionsViewController* viewController =
      [[DefaultBrowserInstructionsViewController alloc]
              initWithDismissButton:YES
                   hasRemindMeLater:hasRemindMeLater
          useDefaultAppsDestination:useDefaultAppsDestination
                           hasSteps:NO
                          titleText:nil];
  viewController.actionDelegate = self;
  [self presentViewController:viewController animated:YES completion:nil];
}

- (void)dismissPresentedPromo {
  _activeViewProvider = nil;
  if (self.presentedViewController &&
      !self.presentedViewController.isBeingDismissed) {
    [self dismissViewControllerAnimated:YES completion:nil];
  }
}

#pragma mark - ButtonStackActionDelegate

- (void)didTapPrimaryActionButton {
  [self dismissPresentedPromo];
}

- (void)didTapSecondaryActionButton {
  [self dismissPresentedPromo];
}

- (void)didTapTertiaryActionButton {
  [self dismissPresentedPromo];
}

- (void)didDismissButtonStackViewController {
  _activeViewProvider = nil;
}

#pragma mark - PromoStyleViewControllerDelegate

- (void)didTapDismissButton {
  [self dismissPresentedPromo];
}

#pragma mark - ConfirmationAlertActionHandler

- (void)confirmationAlertPrimaryAction {
  [self dismissPresentedPromo];
}

- (void)confirmationAlertSecondaryAction {
  [self dismissPresentedPromo];
}

- (void)confirmationAlertTertiaryAction {
  [self dismissPresentedPromo];
}

- (void)confirmationAlertDismissed {
  _activeViewProvider = nil;
}

#pragma mark - UIAdaptivePresentationControllerDelegate

- (void)presentationControllerDidDismiss:
    (UIPresentationController*)presentationController {
  _activeViewProvider = nil;
}

@end
