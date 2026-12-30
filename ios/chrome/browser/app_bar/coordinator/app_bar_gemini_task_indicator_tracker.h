// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_APP_BAR_COORDINATOR_APP_BAR_GEMINI_TASK_INDICATOR_TRACKER_H_
#define IOS_CHROME_BROWSER_APP_BAR_COORDINATOR_APP_BAR_GEMINI_TASK_INDICATOR_TRACKER_H_

#import <Foundation/Foundation.h>

enum class AppBarGeminiTaskIndicatorState;
@class AppBarGeminiTaskIndicatorTracker;

namespace actor {
class ActorService;
}  // namespace actor

// Delegate notified when the task indicator state changes.
@protocol AppBarGeminiTaskIndicatorTrackerDelegate <NSObject>

// Called when `tracker.state` changes.
- (void)appBarGeminiTaskIndicatorTrackerDidChangeState:
    (AppBarGeminiTaskIndicatorTracker*)tracker;

@end

// Tracks only the latest Gemini task for the App Bar assistant button.
// Each window marks task results as seen independently.
@interface AppBarGeminiTaskIndicatorTracker : NSObject

// Delegate to be notified of state changes.
@property(nonatomic, weak) id<AppBarGeminiTaskIndicatorTrackerDelegate>
    delegate;

// The current state of the Gemini task indicator.
@property(nonatomic, readonly) AppBarGeminiTaskIndicatorState state;

// Whether Gemini is visible at any detent. Defaults to `NO`. Showing Gemini
// marks the latest task result as seen.
@property(nonatomic, assign, getter=isGeminiVisible) BOOL geminiVisible;

// Initializes the tracker to observe new tasks from `actorService`.
- (instancetype)initWithActorService:(actor::ActorService*)actorService
    NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

// Discards the previous account's tasks, results and queued notifications.
- (void)resetForAccountChange;

// Stops observing the actor service. Must be called before destruction.
- (void)disconnect;

@end

#endif  // IOS_CHROME_BROWSER_APP_BAR_COORDINATOR_APP_BAR_GEMINI_TASK_INDICATOR_TRACKER_H_
