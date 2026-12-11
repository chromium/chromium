// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_INTERVENTION_GEMINI_SUGGESTIONS_INTERVENTION_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_INTERVENTION_GEMINI_SUGGESTIONS_INTERVENTION_H_

#import "ios/chrome/browser/intelligence/actor/public/actor_task_intervention_delegate.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/intervention/gemini_intervention.h"

// Intervention asking the user to allow filling a form with a suggestion, shown
// as a card the user can switch to another suggestion, or to fill it manually.
@interface GeminiSuggestionsIntervention : GeminiIntervention

// Designated initializer. Shows the card of the first of the non-empty
// `suggestions`, appended to the entries when the intervention starts, and
// sends the user's choice to `callback`. Returns `nil` if that suggestion has
// no card.
- (instancetype)initWithSuggestions:(NSArray<ActorFormSuggestion*>*)suggestions
                           callback:(ActorSuggestionSelectionCallback)callback
    NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_INTERVENTION_GEMINI_SUGGESTIONS_INTERVENTION_H_
