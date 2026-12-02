// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_CATALOGS_UI_PROMO_CATALOG_VIEW_CONTROLLER_H_
#define IOS_CHROME_BROWSER_CATALOGS_UI_PROMO_CATALOG_VIEW_CONTROLLER_H_

#import "ios/chrome/browser/settings/ui_bundled/settings_root_table_view_controller.h"

// Base table view controller shared by debug promo catalog screens. Provides
// section and row builders, dismiss-only promo action delegate conformances,
// and standalone preview presentation helpers so individual catalogs do not
// duplicate presentation or provider-retention plumbing. Subclasses access
// these helpers through `promo_catalog_view_controller+subclassing.h`.
@interface PromoCatalogViewController : SettingsRootTableViewController

// Initializes the catalog using an inset grouped table view style.
- (instancetype)init NS_DESIGNATED_INITIALIZER;
- (instancetype)initWithStyle:(UITableViewStyle)style NS_UNAVAILABLE;

@end

#endif  // IOS_CHROME_BROWSER_CATALOGS_UI_PROMO_CATALOG_VIEW_CONTROLLER_H_
