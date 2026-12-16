// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SETTINGS_UI_BUNDLED_BWG_COORDINATOR_GEMINI_SETTINGS_MEDIATOR_H_
#define IOS_CHROME_BROWSER_SETTINGS_UI_BUNDLED_BWG_COORDINATOR_GEMINI_SETTINGS_MEDIATOR_H_

#import <UIKit/UIKit.h>

#import "ios/chrome/browser/settings/ui_bundled/bwg/coordinator/gemini_settings_mutator.h"

class AuthenticationService;
@protocol GeminiAutoBrowseConsumer;
@protocol GeminiSettingsConsumer;
@protocol GeminiSuggestionsConsumer;
class PrefService;
@protocol SceneCommands;

namespace signin {
class IdentityManager;
}  // namespace signin

// Delegate for mediator to handle navigation or coordination actions.
@protocol GeminiSettingsMediatorDelegate <NSObject>
// Requests opening the Sync settings.
- (void)openSyncSettings;
@end

// Gemini Mediator.
@interface GeminiSettingsMediator : NSObject <GeminiSettingsMutator>

// The scene commands handler for this mediator.
@property(nonatomic, weak) id<SceneCommands> sceneHandler;

// Delegate to handle coordination and navigation actions.
@property(nonatomic, weak) id<GeminiSettingsMediatorDelegate> delegate;

// Usually the view controller.
@property(nonatomic, weak) id<GeminiSettingsConsumer> consumer;

// Consumer for the Gemini suggestions settings view controller.
@property(nonatomic, weak) id<GeminiSuggestionsConsumer> suggestionsConsumer;

// Consumer for the Gemini Auto Browse settings view controller.
@property(nonatomic, weak) id<GeminiAutoBrowseConsumer> autoBrowseConsumer;

// Designated initializer. `prefService` must not be null; `authService` and
// `identityManager` may be null when only preference-backed settings are used.
- (instancetype)initWithAuthService:(AuthenticationService*)authService
                        prefService:(PrefService*)prefService
                    identityManager:(signin::IdentityManager*)identityManager
    NS_DESIGNATED_INITIALIZER;

// Convenience initializer for subpages that only read/write preferences via
// `prefService`.
- (instancetype)initWithPrefService:(PrefService*)prefService;

- (instancetype)init NS_UNAVAILABLE;

// Stops observing objects.
- (void)disconnect;

@end

#endif  // IOS_CHROME_BROWSER_SETTINGS_UI_BUNDLED_BWG_COORDINATOR_GEMINI_SETTINGS_MEDIATOR_H_
