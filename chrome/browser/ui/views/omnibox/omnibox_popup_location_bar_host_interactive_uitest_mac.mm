// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/omnibox/omnibox_popup_location_bar_host_interactive_uitest_mac.h"

#import <Cocoa/Cocoa.h>
#include <dispatch/dispatch.h>

#include <memory>

#import "base/apple/foundation_util.h"
#include "ui/gfx/geometry/rect.h"
#import "ui/gfx/mac/coordinate_conversion.h"
#include "ui/gfx/native_ui_types.h"

namespace omnibox_test_mac {

struct ScopedNativeMenuObserver::ObjCStorage {
  id __strong token;
};

ScopedNativeMenuObserver::ScopedNativeMenuObserver()
    : storage_(std::make_unique<ObjCStorage>()) {
  storage_->token = [NSNotificationCenter.defaultCenter
      addObserverForName:NSMenuDidBeginTrackingNotification
                  object:nil
                   queue:nil
              usingBlock:^(NSNotification* notification) {
                NSMenu* menu =
                    base::apple::ObjCCast<NSMenu>(notification.object);
                if (!menu) {
                  return;
                }
                ++menu_show_count_;
                last_item_count_ = static_cast<int>([menu numberOfItems]);
                dispatch_async(dispatch_get_main_queue(), ^{
                  [menu cancelTrackingWithoutAnimation];
                });
              }];
}

ScopedNativeMenuObserver::~ScopedNativeMenuObserver() {
  [NSNotificationCenter.defaultCenter removeObserver:storage_->token];
}

gfx::NativeWindow GetUnboundedSurfaceWindow(gfx::NativeWindow parent_window) {
  NSWindow* parent = parent_window.GetNativeNSWindow();
  for (NSWindow* child in [parent childWindows]) {
    if ([NSStringFromClass([child class])
            isEqualToString:@"UnboundedNSWindow"]) {
      return gfx::NativeWindow(child);
    }
  }
  return gfx::NativeWindow();
}

gfx::Rect GetWindowBoundsInScreen(gfx::NativeWindow window) {
  NSWindow* ns_window = window.GetNativeNSWindow();
  return ns_window ? gfx::ScreenRectFromNSRect([ns_window frame]) : gfx::Rect();
}

}  // namespace omnibox_test_mac
