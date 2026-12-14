// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_UI_ACTUATION_WORKLOG_MUTATOR_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_UI_ACTUATION_WORKLOG_MUTATOR_H_

#import <Foundation/Foundation.h>

@class ActuationInterventionAction;

// Mutator protocol for user actions triggered within the actuation worklog.
@protocol ActuationWorklogMutator <NSObject>

// Requests stopping the active actuation task.
- (void)stopActuation;

// Requests pausing the active actuation task.
- (void)pauseActuation;

// Called when the user triggers `action` of the pending intervention from the
// header. Same selector as in `ActuationInterventionMutator`, so that both are
// handled alike.
// TODO(crbug.com/583897274): Remove once the host owns the header.
- (void)didTriggerInterventionAction:(ActuationInterventionAction*)action;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_UI_ACTUATION_WORKLOG_MUTATOR_H_
