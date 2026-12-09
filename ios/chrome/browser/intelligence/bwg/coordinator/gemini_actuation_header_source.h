// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_GEMINI_ACTUATION_HEADER_SOURCE_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_GEMINI_ACTUATION_HEADER_SOURCE_H_

#import <Foundation/Foundation.h>

#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_header_source.h"

@protocol ActorTaskActionHandler;
@protocol ActorTaskDataSource;
@protocol AssistantContainerCommands;

// Header source for the actuation mode of the Gemini container, backed by the
// active task's `ActorTaskDataSource` and `ActorTaskActionHandler`.
@interface GeminiActuationHeaderSource : NSObject <GeminiHeaderSource>

// Handler for Assistant container commands (e.g. expanding the sheet to reveal
// a pending intervention).
@property(nonatomic, weak) id<AssistantContainerCommands> containerHandler;

// Starts observing `dataSource` (must be non-nil) for header updates and
// routing header item actions to `actionHandler`, replacing any previously
// observed task. Both arguments are held weakly. Re-calling with the currently
// observed `dataSource` only updates `actionHandler` without notifying
// `delegate`.
- (void)startObservingDataSource:(id<ActorTaskDataSource>)dataSource
                   actionHandler:(id<ActorTaskActionHandler>)actionHandler;

// Stops observing the current task, reverts `headerConfigurations` to the
// fallback bundle, and notifies `delegate`. No-op if no task is currently
// observed.
- (void)stopObservingDataSource;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_GEMINI_ACTUATION_HEADER_SOURCE_H_
