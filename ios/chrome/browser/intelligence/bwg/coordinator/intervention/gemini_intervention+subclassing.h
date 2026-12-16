// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_INTERVENTION_GEMINI_INTERVENTION_SUBCLASSING_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_INTERVENTION_GEMINI_INTERVENTION_SUBCLASSING_H_

#import "ios/chrome/browser/intelligence/bwg/coordinator/intervention/gemini_intervention.h"

// Protected hooks and helpers for `GeminiIntervention` subclasses. Import only
// from subclass `.mm` files. Subclasses override `didStart` and `willStop`
// rather than `startWithDelegate:` and `stop`. Argument `CHECK`s run before
// forwarding; calls before start or after stop are no-ops (returning `nil`
// where typed).
@interface GeminiIntervention (Subclassing)

// Called once by `startWithDelegate:` so subclasses can request initial
// entries. Default is a no-op.
- (void)didStart;

// Called by `stop` when stopping a started intervention so subclasses can
// remove unanswered pending entries. Default is a no-op.
- (void)willStop;

// Requests appending an entry for `item` (must be non-nil, no tool chip).
// Returns the newly appended entry, or `nil` if deduplicated or inactive.
- (ActuationWorklogEntry*)appendEntryWithItem:(ActuationWorklogItem*)item;

// Requests appending a help-needed prompt for the non-empty `message`.
- (void)appendHelpNeededMessage:(NSString*)message;

// Requests removing `entry` (must be non-nil) by pointer identity.
- (void)removeEntry:(ActuationWorklogEntry*)entry;

// Requests replacing `entry` with a new entry for `item` (both non-nil) when
// `entry` is last. Returns the new entry, or `nil` if not last or inactive.
- (ActuationWorklogEntry*)replaceEntry:(ActuationWorklogEntry*)entry
                              withItem:(ActuationWorklogItem*)item;

// Notifies the delegate that this intervention changed while remaining pending.
- (void)notifyDidChange;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_INTERVENTION_GEMINI_INTERVENTION_SUBCLASSING_H_
