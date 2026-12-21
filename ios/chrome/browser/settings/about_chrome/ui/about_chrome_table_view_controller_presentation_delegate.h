// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SETTINGS_ABOUT_CHROME_UI_ABOUT_CHROME_TABLE_VIEW_CONTROLLER_PRESENTATION_DELEGATE_H_
#define IOS_CHROME_BROWSER_SETTINGS_ABOUT_CHROME_UI_ABOUT_CHROME_TABLE_VIEW_CONTROLLER_PRESENTATION_DELEGATE_H_

#import <Foundation/Foundation.h>

@class AboutChromeTableViewController;

// Presentation delegate for `AboutChromeTableViewController`.
@protocol AboutChromeTableViewControllerPresentationDelegate <NSObject>

// Called when the view controller is removed from its parent.
- (void)aboutChromeTableViewControllerWasRemoved:
    (AboutChromeTableViewController*)controller;

@end

#endif  // IOS_CHROME_BROWSER_SETTINGS_ABOUT_CHROME_UI_ABOUT_CHROME_TABLE_VIEW_CONTROLLER_PRESENTATION_DELEGATE_H_
