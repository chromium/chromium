// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SETTINGS_UI_BUNDLED_ABOUT_CHROME_TABLE_VIEW_CONTROLLER_H_
#define IOS_CHROME_BROWSER_SETTINGS_UI_BUNDLED_ABOUT_CHROME_TABLE_VIEW_CONTROLLER_H_

#import "ios/chrome/browser/settings/ui_bundled/settings_controller_protocol.h"
#import "ios/chrome/browser/settings/ui_bundled/settings_root_table_view_controller.h"

@protocol AboutChromeTableViewControllerDelegate;
@protocol SceneCommands;
@protocol SnackbarCommands;

// Controller for the About Google Chrome Table View, which allows users to
// view open source licenses, terms of service, etc.
@interface AboutChromeTableViewController
    : SettingsRootTableViewController <SettingsControllerProtocol>

// Delegate handling pasteboard copy actions.
@property(nonatomic, weak) id<AboutChromeTableViewControllerDelegate> delegate;

- (instancetype)init NS_DESIGNATED_INITIALIZER;

- (instancetype)initWithStyle:(UITableViewStyle)style NS_UNAVAILABLE;

@end

#endif  // IOS_CHROME_BROWSER_SETTINGS_UI_BUNDLED_ABOUT_CHROME_TABLE_VIEW_CONTROLLER_H_
