// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SETTINGS_UI_BUNDLED_ABOUT_CHROME_TABLE_VIEW_CONTROLLER_DELEGATE_H_
#define IOS_CHROME_BROWSER_SETTINGS_UI_BUNDLED_ABOUT_CHROME_TABLE_VIEW_CONTROLLER_DELEGATE_H_

#import <Foundation/Foundation.h>

@class AboutChromeTableViewController;

// Delegate handling actions from `AboutChromeTableViewController`.
@protocol AboutChromeTableViewControllerDelegate <NSObject>

// Called when the user requests to copy `text` to the pasteboard. Returns
// `YES` when copied or `NO` if ignored.
- (BOOL)aboutChromeTableViewController:
            (AboutChromeTableViewController*)controller
                    didRequestCopyText:(NSString*)text;

@end

#endif  // IOS_CHROME_BROWSER_SETTINGS_UI_BUNDLED_ABOUT_CHROME_TABLE_VIEW_CONTROLLER_DELEGATE_H_
