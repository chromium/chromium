// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/find_in_page/model/find_tab_helper_observer_bridge.h"

FindTabHelperObserverBridge::FindTabHelperObserverBridge(
    id<FindTabHelperObserving> observer)
    : observer_(observer) {}

FindTabHelperObserverBridge::~FindTabHelperObserverBridge() = default;

void FindTabHelperObserverBridge::OnFindUIActiveChanged(FindTabHelper* helper,
                                                        bool active) {
  if ([observer_
          respondsToSelector:@selector(findTabHelper:didChangeFindUIActive:)]) {
    [observer_ findTabHelper:helper didChangeFindUIActive:active];
  }
}

void FindTabHelperObserverBridge::OnFindTabHelperDestroyed(
    FindTabHelper* helper) {
  if ([observer_ respondsToSelector:@selector(findTabHelperDestroyed:)]) {
    [observer_ findTabHelperDestroyed:helper];
  }
}
