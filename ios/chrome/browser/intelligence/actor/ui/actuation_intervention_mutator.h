// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_UI_ACTUATION_INTERVENTION_MUTATOR_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_UI_ACTUATION_INTERVENTION_MUTATOR_H_

#import <Foundation/Foundation.h>

@class ActuationInterventionAction;
@class ActuationInterventionData;

// Mutator protocol for user actions triggered on the actuation intervention.
@protocol ActuationInterventionMutator <NSObject>

// Called when the user triggers `action` on the active intervention UI.
- (void)didTriggerInterventionAction:(ActuationInterventionAction*)action;

// Called when the user submits non-empty `text` in the input of
// `intervention`.
- (void)didSubmitText:(NSString*)text
      forIntervention:(ActuationInterventionData*)intervention;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_UI_ACTUATION_INTERVENTION_MUTATOR_H_
