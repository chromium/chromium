// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_REMOTE_COCOA_APP_SHIM_MENU_CONTROLLER_COCOA_DELEGATE_IMPL_H_
#define COMPONENTS_REMOTE_COCOA_APP_SHIM_MENU_CONTROLLER_COCOA_DELEGATE_IMPL_H_

#import <Foundation/Foundation.h>

#include "components/remote_cocoa/app_shim/remote_cocoa_app_shim_export.h"
#include "components/remote_cocoa/common/menu.mojom.h"
#include "third_party/skia/include/core/SkColor.h"
#import "ui/menus/cocoa/menu_controller.h"

REMOTE_COCOA_APP_SHIM_EXPORT
@interface MenuControllerCocoaDelegateImpl
    : NSObject <MenuControllerCocoaDelegate>
- (instancetype)initWithParams:
    (remote_cocoa::mojom::MenuControllerParamsPtr)params
    NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;
@end

#endif  // COMPONENTS_REMOTE_COCOA_APP_SHIM_MENU_CONTROLLER_COCOA_DELEGATE_IMPL_H_
