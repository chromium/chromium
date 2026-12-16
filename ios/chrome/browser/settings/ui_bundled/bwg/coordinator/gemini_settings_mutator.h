// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SETTINGS_UI_BUNDLED_BWG_COORDINATOR_GEMINI_SETTINGS_MUTATOR_H_
#define IOS_CHROME_BROWSER_SETTINGS_UI_BUNDLED_BWG_COORDINATOR_GEMINI_SETTINGS_MUTATOR_H_

class GURL;

// Mutator protocol for the view controller to communicate with the
// `GeminiSettingsMediator`.
@protocol GeminiSettingsMutator

// Handles tap on learn about your choices.
- (void)openNewTabWithURL:(const GURL&)URL;

// Handles opening sync settings.
- (void)openSyncSettings;

// Returns whether the Image Remix feature is available for the current account.
- (BOOL)isImageRemixAvailable;

// Sets the Precise Location pref value.
- (void)setPreciseLocationPref:(BOOL)value;

// Sets the Camera Permission pref value.
- (void)setCameraPermissionPref:(BOOL)value;

// Sets the Gemini Suggestions pref value.
- (void)setGeminiSuggestionsPref:(BOOL)value;

// Sets the Auto Browse pref value.
- (void)setAutoBrowsePref:(BOOL)value;

// Sets the Closed Captioning pref value.
- (void)setClosedCaptioningPref:(BOOL)value;

// Sets the Microphone Permission pref value.
- (void)setMicrophonePref:(BOOL)value;

// Sets the Page Content Sharing pref value.
- (void)setPageContentSharingPref:(BOOL)value;

// Loads Gemini dynamic settings.
- (void)loadDynamicSettings;

@end

#endif  // IOS_CHROME_BROWSER_SETTINGS_UI_BUNDLED_BWG_COORDINATOR_GEMINI_SETTINGS_MUTATOR_H_
