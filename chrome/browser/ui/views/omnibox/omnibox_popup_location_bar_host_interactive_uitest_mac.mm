// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/omnibox/omnibox_popup_location_bar_host_interactive_uitest_mac.h"

#import <Cocoa/Cocoa.h>
#include <dispatch/dispatch.h>

#include <memory>

#import "base/apple/foundation_util.h"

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

}  // namespace omnibox_test_mac
