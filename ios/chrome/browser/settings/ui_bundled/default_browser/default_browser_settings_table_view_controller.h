// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SETTINGS_UI_BUNDLED_DEFAULT_BROWSER_DEFAULT_BROWSER_SETTINGS_TABLE_VIEW_CONTROLLER_H_
#define IOS_CHROME_BROWSER_SETTINGS_UI_BUNDLED_DEFAULT_BROWSER_DEFAULT_BROWSER_SETTINGS_TABLE_VIEW_CONTROLLER_H_

@protocol PictureInPictureCommands;

#import "ios/chrome/browser/default_browser/model/promo_source.h"
#import "ios/chrome/browser/settings/ui_bundled/settings_controller_protocol.h"
#import "ios/chrome/browser/settings/ui_bundled/settings_root_table_view_controller.h"
#import "ios/chrome/common/ui/button_stack/button_stack_action_delegate.h"

// Values of the UMA IOS.DefaultBrowserSettingsPageUsage.{Source} histogram.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange
enum class DefaultBrowserSettingsPageUsage {
  kOpenIOSSettings = 0,
  kDismiss,
  kDisplay,
  kMaxValue = kDisplay,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/ios/enums.xml)

// Controller for the UI that shows the user how to set Chrome as the default
// browser and provides a button to take the user to the Settings app.
@interface DefaultBrowserSettingsTableViewController
    : SettingsRootTableViewController <ButtonStackActionDelegate,
                                       SettingsControllerProtocol>

// The feature that triggered this view controller.
@property(nonatomic, assign) DefaultBrowserSettingsPageSource source;

// The PictureInPictureCommands handler to use for Picture-in-Picture related
// functionality.
@property(nonatomic, weak) id<PictureInPictureCommands> PIPHandler;

- (instancetype)init NS_DESIGNATED_INITIALIZER;
- (instancetype)initWithStyle:(UITableViewStyle)style NS_UNAVAILABLE;

@end

#endif  // IOS_CHROME_BROWSER_SETTINGS_UI_BUNDLED_DEFAULT_BROWSER_DEFAULT_BROWSER_SETTINGS_TABLE_VIEW_CONTROLLER_H_
