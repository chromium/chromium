// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ZERO_STATE_SUGGESTIONS_UI_GEMINI_ZERO_STATE_CONSTANTS_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ZERO_STATE_SUGGESTIONS_UI_GEMINI_ZERO_STATE_CONSTANTS_H_

#import <Foundation/Foundation.h>

// Accessibility identifier for the Gemini zero-state root view.
extern NSString* const kGeminiZeroStateViewAccessibilityIdentifier;

// Accessibility identifier for the Gemini zero-state greeting label.
extern NSString* const kGeminiZeroStateGreetingAccessibilityIdentifier;

// Accessibility identifier for the Gemini zero-state close button.
extern NSString* const kGeminiZeroStateCloseButtonAccessibilityIdentifier;

// Accessibility identifier for the static "Summarize" zero-state suggestion
// chip.
extern NSString* const kGeminiZeroStateSummarizeChipAccessibilityIdentifier;

// Accessibility identifier for the static "Create FAQ" zero-state suggestion
// chip.
extern NSString* const kGeminiZeroStateFAQChipAccessibilityIdentifier;

// Accessibility identifier for the static "What can Gemini do" zero-state
// suggestion chip.
extern NSString* const
    kGeminiZeroStateWhatCanGeminiDoChipAccessibilityIdentifier;

// Returns the accessibility identifier for a dynamic zero-state suggestion chip
// at `index`.
NSString* GeminiZeroStateSuggestionChipAccessibilityIdentifier(
    NSUInteger index);

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ZERO_STATE_SUGGESTIONS_UI_GEMINI_ZERO_STATE_CONSTANTS_H_
