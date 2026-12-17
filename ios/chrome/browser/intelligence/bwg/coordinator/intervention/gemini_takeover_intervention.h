// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_INTERVENTION_GEMINI_TAKEOVER_INTERVENTION_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_INTERVENTION_GEMINI_TAKEOVER_INTERVENTION_H_

#import <optional>

#import "ios/chrome/browser/intelligence/actor/public/actor_task_intervention_delegate.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/intervention/gemini_intervention.h"

// Two-step user takeover intervention: an optional confirmation prompt ("take
// over" action) followed by active takeover ("give back" action) that resolves
// the intervention. Without a prompt, starts directly in active takeover.
@interface GeminiTakeoverIntervention : GeminiIntervention

// Designated initializer. When `prompt` is set, its non-empty message is
// requested as a help-needed entry when started (kept in the worklog when
// stopped) and its `start_callback()` runs when the user takes over; when
// unset, starts directly at the give-back action. `completionCallback` runs
// when the user gives control back.
- (instancetype)initWithPrompt:(std::optional<actor::TakeoverPrompt>)prompt
            completionCallback:(ActorTakeoverCallback)completionCallback
    NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_INTERVENTION_GEMINI_TAKEOVER_INTERVENTION_H_
