// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SETTINGS_ABOUT_CHROME_COORDINATOR_ABOUT_CHROME_COORDINATOR_DELEGATE_H_
#define IOS_CHROME_BROWSER_SETTINGS_ABOUT_CHROME_COORDINATOR_ABOUT_CHROME_COORDINATOR_DELEGATE_H_

#import <Foundation/Foundation.h>

@class AboutChromeCoordinator;

// Delegate for `AboutChromeCoordinator`.
@protocol AboutChromeCoordinatorDelegate <NSObject>

// Called when the view controller is removed from its navigation controller
// and `coordinator` should be stopped.
- (void)aboutChromeCoordinatorViewControllerWasRemoved:
    (AboutChromeCoordinator*)coordinator;

@end

#endif  // IOS_CHROME_BROWSER_SETTINGS_ABOUT_CHROME_COORDINATOR_ABOUT_CHROME_COORDINATOR_DELEGATE_H_
