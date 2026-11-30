// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/zero_state_suggestions/ui/gemini_zero_state_constants.h"

NSString* const kGeminiZeroStateViewAccessibilityIdentifier =
    @"GeminiZeroStateViewAccessibilityIdentifier";

NSString* const kGeminiZeroStateGreetingAccessibilityIdentifier =
    @"GeminiZeroStateGreetingAccessibilityIdentifier";

NSString* const kGeminiZeroStateCloseButtonAccessibilityIdentifier =
    @"GeminiZeroStateCloseButtonAccessibilityIdentifier";

NSString* const kGeminiZeroStateSummarizeChipAccessibilityIdentifier =
    @"GeminiZeroStateSummarizeChipAccessibilityIdentifier";

NSString* const kGeminiZeroStateFAQChipAccessibilityIdentifier =
    @"GeminiZeroStateFAQChipAccessibilityIdentifier";

NSString* const kGeminiZeroStateWhatCanGeminiDoChipAccessibilityIdentifier =
    @"GeminiZeroStateWhatCanGeminiDoChipAccessibilityIdentifier";

NSString* GeminiZeroStateSuggestionChipAccessibilityIdentifier(
    NSUInteger index) {
  return
      [NSString stringWithFormat:
                    @"GeminiZeroStateSuggestionChipAccessibilityIdentifier-%lu",
                    static_cast<unsigned long>(index)];
}
