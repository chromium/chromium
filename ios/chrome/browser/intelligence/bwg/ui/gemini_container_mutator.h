// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_UI_GEMINI_CONTAINER_MUTATOR_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_UI_GEMINI_CONTAINER_MUTATOR_H_

#import <UIKit/UIKit.h>

// Mutator protocol for communicating actions/events from the Gemini container
// view controller to its mediator.
@protocol GeminiContainerMutator <NSObject>

// Called when the keyboard is shown.
- (void)containerKeyboardDidShowWithDuration:(NSTimeInterval)duration
                                       curve:(UIViewAnimationCurve)curve;

// Called after any keyboard dismissal, regardless of which view had focus.
- (void)keyboardDidHide;

// Called when the dynamic actuation height changes.
- (void)containerDidChangeActuationHeight:(CGFloat)height;

// Called when the user asks to see the pending actuation intervention.
- (void)containerDidRequestActuationIntervention;

// Called when the user taps an accessory item in the container header.
// `identifier` is the tapped `IntelligenceHeaderItem`'s `identifier`.
- (void)containerDidTriggerHeaderItemWithIdentifier:(NSString*)identifier;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_UI_GEMINI_CONTAINER_MUTATOR_H_
