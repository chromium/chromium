// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_CATALOGS_UI_PROMO_CATALOG_VIEW_CONTROLLER_SUBCLASSING_H_
#define IOS_CHROME_BROWSER_CATALOGS_UI_PROMO_CATALOG_VIEW_CONTROLLER_SUBCLASSING_H_

#import "ios/chrome/browser/catalogs/ui/promo_catalog_view_controller.h"
#import "ios/chrome/common/ui/button_stack/button_stack_action_delegate.h"
#import "ios/chrome/common/ui/confirmation_alert/confirmation_alert_action_handler.h"
#import "ios/chrome/common/ui/promo_style/promo_style_view_controller_delegate.h"

@protocol StandardPromoAlertProvider;
@protocol StandardPromoViewProvider;

// Interface for concrete subclasses of `PromoCatalogViewController`. The
// dismiss-only promo action delegate conformances are declared here, rather
// than in the public header, because only subclasses set `self` as the delegate
// of the promos they preview.
@interface PromoCatalogViewController (Subclassing) <
    ButtonStackActionDelegate,
    ConfirmationAlertActionHandler,
    PromoStyleViewControllerDelegate>

// Adds a section identified by `sectionIdentifier` with a text header of type
// `headerItemType` displaying `headerTitle`.
- (void)addSectionWithIdentifier:(NSInteger)sectionIdentifier
                     headerTitle:(NSString*)headerTitle
                  headerItemType:(NSInteger)headerItemType;

// Appends a disclosure row of `itemType` displaying `title` and `subtitle` to
// `sectionIdentifier`.
- (void)addPromoRowWithType:(NSInteger)itemType
                      title:(NSString*)title
                   subtitle:(NSString*)subtitle
                  toSection:(NSInteger)sectionIdentifier;

// Presents the view controller built by `provider` over `self`, retaining
// `provider` until the preview is dismissed so navigation-bar button targets
// remain alive.
- (void)presentViewProviderPromo:(id<StandardPromoViewProvider>)provider;

// Presents the alert built from `alertProvider` over `self` without action
// blocks so previewing does not invoke production promo side effects.
- (void)presentAlertProviderPromo:(id<StandardPromoAlertProvider>)alertProvider;

// Presents `DefaultBrowserInstructionsViewController` over `self` configured
// with `hasRemindMeLater` and `useDefaultAppsDestination`.
- (void)presentDefaultBrowserPromoWithRemindMeLater:(BOOL)hasRemindMeLater
                          useDefaultAppsDestination:
                              (BOOL)useDefaultAppsDestination;

// Dismisses the currently presented promo preview, if any.
- (void)dismissPresentedPromo;

@end

#endif  // IOS_CHROME_BROWSER_CATALOGS_UI_PROMO_CATALOG_VIEW_CONTROLLER_SUBCLASSING_H_
