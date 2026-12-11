// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SHARING_UI_BUNDLED_SHARING_COORDINATOR_DELEGATE_H_
#define IOS_CHROME_BROWSER_SHARING_UI_BUNDLED_SHARING_COORDINATOR_DELEGATE_H_

#import <Foundation/Foundation.h>

@class SharingCoordinator;

// Delegate protocol for `SharingCoordinator`.
@protocol SharingCoordinatorDelegate <NSObject>

// Called when sharing is canceled or invalidated, which may occur synchronously
// during `-start`. The delegate must stop and release `coordinator`.
- (void)sharingCoordinatorShouldStop:(SharingCoordinator*)coordinator;

@end

#endif  // IOS_CHROME_BROWSER_SHARING_UI_BUNDLED_SHARING_COORDINATOR_DELEGATE_H_
