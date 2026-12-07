// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_LEVEL_UP_MODEL_LEVEL_UP_SCENE_AGENT_H_
#define IOS_CHROME_BROWSER_LEVEL_UP_MODEL_LEVEL_UP_SCENE_AGENT_H_

#import <Foundation/Foundation.h>

#import "ios/chrome/browser/shared/coordinator/scene/observing_scene_state_agent.h"

// Manager for the "Level Up" feature.
// Listens to user actions and marks tasks as completed, skipping stat
// increments and completion snackbars while Incognito is visible. When several
// windows are active, only the agent of the last focused or interacted window
// handles each action, so that stats are counted once, profiles stay isolated,
// and the completion snackbar shows in that window. When multiple agents are
// ambiguously active, the action is ignored.
@interface LevelUpSceneAgent : ObservingSceneAgent

// Starts listening to user actions.
- (void)startListening;

// Stops listening to user actions.
- (void)stopListening;

@end

#endif  // IOS_CHROME_BROWSER_LEVEL_UP_MODEL_LEVEL_UP_SCENE_AGENT_H_
