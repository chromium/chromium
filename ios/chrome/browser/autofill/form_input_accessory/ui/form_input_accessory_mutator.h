// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AUTOFILL_FORM_INPUT_ACCESSORY_UI_FORM_INPUT_ACCESSORY_MUTATOR_H_
#define IOS_CHROME_BROWSER_AUTOFILL_FORM_INPUT_ACCESSORY_UI_FORM_INPUT_ACCESSORY_MUTATOR_H_

#import <Foundation/Foundation.h>

// Mutator for reporting keyboard accessory suggestion visibility and tap
// lifecycle events to the mediator.
@protocol FormInputAccessoryMutator <NSObject>

// Called when whether non-empty suggestions are visible on screen changes.
- (void)suggestionsVisibilityDidChange:(BOOL)visible;

// Called synchronously from UIKit touch-down (`touchesBegan:`) on the
// suggestion at `index`. Records the touch-down timestamp for completion
// re-evaluation and metrics, and returns YES if the tap should be ignored.
- (BOOL)shouldIgnoreTapOnSuggestionAtIndex:(NSInteger)index;

// Called synchronously from UIKit touch-up (`touchesEnded:`) inside the
// suggestion at `index`. `wasIgnoredAtTouchDown` is YES if the touch was
// already rejected at touch-down. Records completion metrics and returns YES
// if the tap should be ignored before acceptance metrics or selection run.
- (BOOL)shouldIgnoreCompletedTapOnSuggestionAtIndex:(NSInteger)index
                              wasIgnoredAtTouchDown:(BOOL)wasIgnoredAtTouchDown;

@end

#endif  // IOS_CHROME_BROWSER_AUTOFILL_FORM_INPUT_ACCESSORY_UI_FORM_INPUT_ACCESSORY_MUTATOR_H_
