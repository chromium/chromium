// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SETTINGS_UI_BUNDLED_VOICE_SEARCH_TABLE_VIEW_CONTROLLER_H_
#define IOS_CHROME_BROWSER_SETTINGS_UI_BUNDLED_VOICE_SEARCH_TABLE_VIEW_CONTROLLER_H_

#import "ios/chrome/browser/settings/ui_bundled/settings_controller_protocol.h"
#import "ios/chrome/browser/settings/ui_bundled/settings_root_table_view_controller.h"

class PrefService;

// The surface that presented the Voice Search Settings screen. Used to
// attribute Auto-Search toggle metrics.
enum class VoiceSearchSettingsSource {
  // Presented from Chrome Settings.
  kChromeSettings,
  // Presented from the Voice Plate.
  kVoicePlate,
};

// Table view controller for the voice search language selection.
@interface VoiceSearchTableViewController
    : SettingsRootTableViewController <SettingsControllerProtocol>

// Initializes the controller for a screen presented from `source`. Auto-Search
// toggles in this screen are recorded for `source`.
- (instancetype)initWithPrefs:(PrefService*)prefs
                       source:(VoiceSearchSettingsSource)source;

// Initializes the controller without a known source. Auto-Search toggles are
// not recorded since they can't be attributed to a surface.
// TODO(crbug.com/571185104): Remove once ios_internal migrates to
// `-initWithPrefs:source:`.
- (instancetype)initWithPrefs:(PrefService*)prefs NS_DESIGNATED_INITIALIZER;

- (instancetype)initWithStyle:(UITableViewStyle)style NS_UNAVAILABLE;

@end

#endif  // IOS_CHROME_BROWSER_SETTINGS_UI_BUNDLED_VOICE_SEARCH_TABLE_VIEW_CONTROLLER_H_
