// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_CATALOGS_UI_DEFAULT_BROWSER_PROMO_CATALOG_VIEW_CONTROLLER_H_
#define IOS_CHROME_BROWSER_CATALOGS_UI_DEFAULT_BROWSER_PROMO_CATALOG_VIEW_CONTROLLER_H_

#import "ios/chrome/browser/catalogs/ui/promo_catalog_view_controller.h"

// Catalog previewing the Default Browser promo UIs across Chrome for iOS,
// grouped into fullscreen/sheet, alert, and banner/card sections. A preview
// shows the content of a promo, not the way it is presented to users: the
// presentation is owned by the coordinator of each feature and nothing would
// keep a copy made here in sync with it.
@interface DefaultBrowserPromoCatalogViewController : PromoCatalogViewController

@end

#endif  // IOS_CHROME_BROWSER_CATALOGS_UI_DEFAULT_BROWSER_PROMO_CATALOG_VIEW_CONTROLLER_H_
