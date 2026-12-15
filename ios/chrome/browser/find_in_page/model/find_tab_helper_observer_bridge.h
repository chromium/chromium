// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_FIND_IN_PAGE_MODEL_FIND_TAB_HELPER_OBSERVER_BRIDGE_H_
#define IOS_CHROME_BROWSER_FIND_IN_PAGE_MODEL_FIND_TAB_HELPER_OBSERVER_BRIDGE_H_

#import <Foundation/Foundation.h>

#import "ios/chrome/browser/find_in_page/model/find_tab_helper.h"

// Objective-C protocol mirroring `FindTabHelper::Observer`.
@protocol FindTabHelperObserving <NSObject>
@optional
// Called when the Find UI active state in `helper` transitions to `active`.
- (void)findTabHelper:(FindTabHelper*)helper didChangeFindUIActive:(BOOL)active;
// Called when `helper` is about to be destroyed. Observers must unregister (or
// reset their `ScopedObservation`) before returning.
- (void)findTabHelperDestroyed:(FindTabHelper*)helper;
@end

// Observer bridge forwarding `FindTabHelper::Observer` events to an Objective-C
// observer.
class FindTabHelperObserverBridge final : public FindTabHelper::Observer {
 public:
  explicit FindTabHelperObserverBridge(id<FindTabHelperObserving> observer);

  FindTabHelperObserverBridge(const FindTabHelperObserverBridge&) = delete;
  FindTabHelperObserverBridge& operator=(const FindTabHelperObserverBridge&) =
      delete;

  ~FindTabHelperObserverBridge() final;

  // `FindTabHelper::Observer` implementation.
  void OnFindUIActiveChanged(FindTabHelper* helper, bool active) final;
  void OnFindTabHelperDestroyed(FindTabHelper* helper) final;

 private:
  // Weakly held Objective-C observer receiving forwarded `FindTabHelper`
  // events.
  __weak id<FindTabHelperObserving> observer_ = nil;
};

#endif  // IOS_CHROME_BROWSER_FIND_IN_PAGE_MODEL_FIND_TAB_HELPER_OBSERVER_BRIDGE_H_
