// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_OVERLAYS_UI_BUNDLED_WEB_CONTENT_AREA_PERMISSIONS_PERMISSIONS_DIALOG_OVERLAY_COORDINATOR_H_
#define IOS_CHROME_BROWSER_OVERLAYS_UI_BUNDLED_WEB_CONTENT_AREA_PERMISSIONS_PERMISSIONS_DIALOG_OVERLAY_COORDINATOR_H_

#import "ios/chrome/browser/overlays/ui_bundled/overlay_request_coordinator.h"

// An overlay coordinator that presents a native action sheet popover anchored
// to the active location bar steady view for domain-level site permissions
// requests.
@interface PermissionsDialogOverlayCoordinator : OverlayRequestCoordinator
@end

#endif  // IOS_CHROME_BROWSER_OVERLAYS_UI_BUNDLED_WEB_CONTENT_AREA_PERMISSIONS_PERMISSIONS_DIALOG_OVERLAY_COORDINATOR_H_
