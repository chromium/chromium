// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_CATALOGS_UI_PROMOS_MANAGER_CATALOG_VIEW_CONTROLLER_H_
#define IOS_CHROME_BROWSER_CATALOGS_UI_PROMOS_MANAGER_CATALOG_VIEW_CONTROLLER_H_

#import "ios/chrome/browser/catalogs/ui/promo_catalog_view_controller.h"

// Catalog previewing the app-wide promos managed by `PromosManagerCoordinator`,
// grouped into fullscreen and alert promo sections. A preview shows the content
// of a promo, not the way it is presented to users: the presentation is owned
// by the coordinator of each feature and nothing would keep a copy made here
// in sync with it.
@interface PromosManagerCatalogViewController : PromoCatalogViewController

@end

#endif  // IOS_CHROME_BROWSER_CATALOGS_UI_PROMOS_MANAGER_CATALOG_VIEW_CONTROLLER_H_
