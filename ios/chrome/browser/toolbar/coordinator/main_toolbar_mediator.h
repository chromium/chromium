// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TOOLBAR_COORDINATOR_MAIN_TOOLBAR_MEDIATOR_H_
#define IOS_CHROME_BROWSER_TOOLBAR_COORDINATOR_MAIN_TOOLBAR_MEDIATOR_H_

#import <Foundation/Foundation.h>

@class BrowserLayoutState;
class PrefService;
class ReaderModeBrowserAgent;
class WebStateList;

/// Delegate for events in `MainToolbarMediator`.
@protocol MainToolbarMediatorDelegate <NSObject>

/// Updates toolbar appearance.
- (void)updateToolbar;

@end

/// Mediator for the main toolbar, observing omnibox position and active web
/// state changes.
@interface MainToolbarMediator : NSObject

/// Delegate for events in `MainToolbarMediator`.
@property(nonatomic, weak) id<MainToolbarMediatorDelegate> delegate;

/// Initializes the mediator with the preference service, browser layout state,
/// web state list, and optional reader mode browser agent.
- (instancetype)initWithPrefService:(PrefService*)prefService
                 browserLayoutState:(BrowserLayoutState*)browserLayoutState
                       webStateList:(WebStateList*)webStateList
             readerModeBrowserAgent:
                 (ReaderModeBrowserAgent*)readerModeBrowserAgent
    NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

/// Disconnects any observations and cleans up objects.
- (void)disconnect;

@end

#endif  // IOS_CHROME_BROWSER_TOOLBAR_COORDINATOR_MAIN_TOOLBAR_MEDIATOR_H_
