// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_WHATS_NEW_COORDINATOR_WHATS_NEW_COORDINATOR_H_
#define IOS_CHROME_BROWSER_WHATS_NEW_COORDINATOR_WHATS_NEW_COORDINATOR_H_

#import "ios/chrome/browser/shared/coordinator/chrome_coordinator/chrome_coordinator.h"

@interface WhatsNewCoordinator : ChromeCoordinator

// Whether What's New is displayed as a promo by the Promos Manager. Must be set
// before `start`.
@property(nonatomic, assign, getter=isDisplayedAsPromo) BOOL displayedAsPromo;

@end

#endif  // IOS_CHROME_BROWSER_WHATS_NEW_COORDINATOR_WHATS_NEW_COORDINATOR_H_
