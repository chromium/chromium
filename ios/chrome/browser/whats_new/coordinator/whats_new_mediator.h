// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_WHATS_NEW_COORDINATOR_WHATS_NEW_MEDIATOR_H_
#define IOS_CHROME_BROWSER_WHATS_NEW_COORDINATOR_WHATS_NEW_MEDIATOR_H_

#import "ios/chrome/browser/whats_new/ui/whats_new_detail_view_action_handler.h"
#import "ios/chrome/browser/whats_new/ui/whats_new_table_view_action_handler.h"

@protocol LensCommands;
class PromosManager;
@protocol SceneCommands;
@protocol SettingsCommands;
class UrlLoadingBrowserAgent;
@protocol WhatsNewCommands;
@protocol WhatsNewMediatorConsumer;

// Mediator between the Model and the UI.
// What's New mediator between `WhatsNewModel` and the view layers
// `WhatsNewTableViewController`.
@interface WhatsNewMediator
    : NSObject <WhatsNewDetailViewActionHandler, WhatsNewTableViewActionHandler>

// The delegate object that manages interactions with What's New table view.
@property(nonatomic, weak) id<WhatsNewMediatorConsumer> consumer;

// Url loading agent.
@property(nonatomic, assign) UrlLoadingBrowserAgent* urlLoadingAgent;

// The Promos Manager to report the dismissal of What's New to. Only set when
// What's New is displayed as a promo by the Promos Manager.
@property(nonatomic, assign) PromosManager* promosManager;

// Scene commands handler.
@property(nonatomic, weak) id<SceneCommands> sceneHandler;

// Dispatcher for handling Lens promo actions.
@property(nonatomic, weak) id<LensCommands> lensHandler;

// What's New command handler.
@property(nonatomic, weak) id<WhatsNewCommands> whatsNewHandler;

// Settings command handler.
@property(nonatomic, weak) id<SettingsCommands> settingsHandler;

// Disconnects the mediator. Reports the dismissal of What's New to
// `promosManager`, if set.
- (void)disconnect;

@end

#endif  // IOS_CHROME_BROWSER_WHATS_NEW_COORDINATOR_WHATS_NEW_MEDIATOR_H_
