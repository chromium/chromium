// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SHARED_PUBLIC_COMMANDS_ACTUATION_FORM_SUGGESTIONS_COMMANDS_H_
#define IOS_CHROME_BROWSER_SHARED_PUBLIC_COMMANDS_ACTUATION_FORM_SUGGESTIONS_COMMANDS_H_

#import <Foundation/Foundation.h>

#import <optional>

@class FormSuggestion;

// Callback invoked once when a form suggestion picker finishes: with the
// selected suggestion index if the user chose one, or `std::nullopt` if the
// picker was dismissed, cancelled, or not presented.
using ActuationSuggestionSelectionCompletion =
    void (^)(std::optional<NSInteger> selectedIndex);

// Commands to present and dismiss form suggestion pickers for actuation.
@protocol ActuationFormSuggestionsCommands <NSObject>

// Presents the credential suggestion bottom sheet with preset non-empty
// `suggestions`, initially selecting `activeIndex`, and invoking `completion`
// once with the selected index or `std::nullopt` when dismissed without a
// selection. `completion` should be non-nil.
- (void)
    presentCredentialBottomSheetWithSuggestions:
        (NSArray<FormSuggestion*>*)suggestions
                                    activeIndex:(NSInteger)activeIndex
                                     completion:
                                         (ActuationSuggestionSelectionCompletion)
                                             completion;

// Dismisses any currently presented actuation form suggestion picker.
- (void)dismissActuationFormSuggestions;

@end

#endif  // IOS_CHROME_BROWSER_SHARED_PUBLIC_COMMANDS_ACTUATION_FORM_SUGGESTIONS_COMMANDS_H_
