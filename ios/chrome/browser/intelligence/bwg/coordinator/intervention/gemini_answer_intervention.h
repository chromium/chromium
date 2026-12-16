// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_INTERVENTION_GEMINI_ANSWER_INTERVENTION_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_INTERVENTION_GEMINI_ANSWER_INTERVENTION_H_

#import "ios/chrome/browser/intelligence/bwg/coordinator/intervention/gemini_intervention.h"

// Intervention asking the user to answer a prompt with text: an "answer" action
// reveals a text input, whose reply resolves the intervention.
@interface GeminiAnswerIntervention : GeminiIntervention

// Designated initializer. `message` must be non-empty; it is requested as a
// help-needed prompt when started and kept in the worklog when stopped.
// `placeholder`, if non-empty, replaces the default input placeholder. The
// user's reply is appended to the worklog and sent to `callback`.
- (instancetype)initWithMessage:(NSString*)message
                    placeholder:(NSString*)placeholder
                       callback:(GeminiInterventionAnswerCallback)callback
    NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_INTERVENTION_GEMINI_ANSWER_INTERVENTION_H_
