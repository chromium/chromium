// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_PERMISSIONS_MODEL_PERMISSIONS_TAB_HELPER_OBSERVER_BRIDGE_H_
#define IOS_CHROME_BROWSER_PERMISSIONS_MODEL_PERMISSIONS_TAB_HELPER_OBSERVER_BRIDGE_H_

#import <Foundation/Foundation.h>

#import "ios/chrome/browser/permissions/model/permissions_tab_helper.h"

// Objective-C protocol mirroring `PermissionsTabHelper::Observer`.
@protocol PermissionsTabHelperObserving <NSObject>
@optional
// Called when the set of denied permissions for `tabHelper` changes.
- (void)permissionsTabHelperDidChangeDeniedPermissions:
    (PermissionsTabHelper*)tabHelper;
// Called when `tabHelper` is being destroyed. Observers must remove their
// bridge or reset their observation in response to this callback.
- (void)permissionsTabHelperDestroyed:(PermissionsTabHelper*)tabHelper;
@end

// Observer bridge forwarding C++ `PermissionsTabHelper::Observer` events to an
// Objective-C observer.
class PermissionsTabHelperObserverBridge
    : public PermissionsTabHelper::Observer {
 public:
  // `observer` must be non-nil and is held weakly.
  explicit PermissionsTabHelperObserverBridge(
      id<PermissionsTabHelperObserving> observer);
  ~PermissionsTabHelperObserverBridge() override;

  // PermissionsTabHelper::Observer implementation.
  void DeniedPermissionsDidChange(PermissionsTabHelper* tab_helper) override;
  void PermissionsTabHelperDestroyed(PermissionsTabHelper* tab_helper) override;

 private:
  // Weak reference to the Objective-C observer receiving forwarded callbacks.
  __weak id<PermissionsTabHelperObserving> observer_ = nil;
};

#endif  // IOS_CHROME_BROWSER_PERMISSIONS_MODEL_PERMISSIONS_TAB_HELPER_OBSERVER_BRIDGE_H_
