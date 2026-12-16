// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_INTERVENTION_GEMINI_TAKEOVER_INTERVENTION_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_INTERVENTION_GEMINI_TAKEOVER_INTERVENTION_H_

#import "ios/chrome/browser/intelligence/actor/public/actor_task_intervention_delegate.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/intervention/gemini_intervention.h"

// Intervention asking the user to take over the task: a "take over" action
// starts the takeover, then a "give back" action resolves the intervention.
@interface GeminiTakeoverIntervention : GeminiIntervention

// Designated initializer. `message` must be non-empty; it is requested as a
// help-needed prompt when started and kept in the worklog when stopped.
// `startCallback` is called when the user takes over, and `completionCallback`
// when the user gives control back.
- (instancetype)initWithMessage:(NSString*)message
                  startCallback:(ProceduralBlock)startCallback
             completionCallback:(ActorTakeoverCallback)completionCallback
    NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_INTERVENTION_GEMINI_TAKEOVER_INTERVENTION_H_
