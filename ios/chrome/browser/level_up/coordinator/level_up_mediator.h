// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_LEVEL_UP_COORDINATOR_LEVEL_UP_MEDIATOR_H_
#define IOS_CHROME_BROWSER_LEVEL_UP_COORDINATOR_LEVEL_UP_MEDIATOR_H_

#import <Foundation/Foundation.h>

class AuthenticationService;
@protocol LevelUpAllTasksConsumer;
@protocol LevelUpConsumer;
@class LevelUpMediator;
@protocol LevelUpProfileConsumer;
class LevelUpService;
class PrefService;
namespace signin {
class IdentityManager;
}

// Delegate for the Level Up mediator.
@protocol LevelUpMediatorDelegate <NSObject>

// Called when the mediator wants to dismiss the Level Up view.
- (void)levelUpMediatorWantsToBeDismissed:(LevelUpMediator*)mediator;

@end

// Mediator for the Level Up feature.
@interface LevelUpMediator : NSObject

// The delegate for this mediator.
@property(nonatomic, weak) id<LevelUpMediatorDelegate> delegate;
// The consumer for this mediator.
@property(nonatomic, weak) id<LevelUpConsumer> consumer;
// The consumer for user profile credentials updates.
@property(nonatomic, weak) id<LevelUpProfileConsumer> profileConsumer;
// The consumer for the "All tasks" page. Receives the category cards when set
// and whenever a task completion state changes.
@property(nonatomic, weak) id<LevelUpAllTasksConsumer> allTasksConsumer;

// Initializes this mediator with the authentication service, identity manager,
// level up service, and pref service.
- (instancetype)
    initWithAuthenticationService:(AuthenticationService*)authService
                  identityManager:(signin::IdentityManager*)identityManager
                   levelUpService:(LevelUpService*)levelUpService
                      prefService:(PrefService*)prefService
    NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;

// Toggles the progress updates enabled status and returns the new value.
- (BOOL)toggleProgressUpdates;

// Sets whether new tasks notifications are enabled.
- (void)setNewTasksNotificationEnabled:(BOOL)enabled;

// Resets task status and turns off Level Up.
- (void)turnOffLevelUp;

// Disconnects the mediator by releasing observed objects and pointers.
- (void)disconnect;

@end

#endif  // IOS_CHROME_BROWSER_LEVEL_UP_COORDINATOR_LEVEL_UP_MEDIATOR_H_
