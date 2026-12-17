// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/permissions/model/permissions_tab_helper_observer_bridge.h"

#import "base/check.h"
#import "base/not_fatal_until.h"

PermissionsTabHelperObserverBridge::PermissionsTabHelperObserverBridge(
    id<PermissionsTabHelperObserving> observer)
    : observer_(observer) {
  CHECK(observer, base::NotFatalUntil::M166);
}

PermissionsTabHelperObserverBridge::~PermissionsTabHelperObserverBridge() =
    default;

void PermissionsTabHelperObserverBridge::DeniedPermissionsDidChange(
    PermissionsTabHelper* tab_helper) {
  id<PermissionsTabHelperObserving> observer = observer_;
  if ([observer
          respondsToSelector:
              @selector(permissionsTabHelperDidChangeDeniedPermissions:)]) {
    [observer permissionsTabHelperDidChangeDeniedPermissions:tab_helper];
  }
}

void PermissionsTabHelperObserverBridge::PermissionsTabHelperDestroyed(
    PermissionsTabHelper* tab_helper) {
  id<PermissionsTabHelperObserving> observer = observer_;
  if ([observer respondsToSelector:@selector(permissionsTabHelperDestroyed:)]) {
    [observer permissionsTabHelperDestroyed:tab_helper];
  }
}
