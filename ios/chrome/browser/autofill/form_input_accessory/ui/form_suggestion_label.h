// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AUTOFILL_FORM_INPUT_ACCESSORY_UI_FORM_SUGGESTION_LABEL_H_
#define IOS_CHROME_BROWSER_AUTOFILL_FORM_INPUT_ACCESSORY_UI_FORM_SUGGESTION_LABEL_H_

// TODO(crbug.com/40144558): Move Autofill ui code to i/c/b/ui/autofill.

#import <UIKit/UIKit.h>

#import "ios/chrome/browser/autofill/form_input_accessory/public/autofill_suggestion_context_menu_handler.h"

@class FormSuggestion;
@class FormSuggestionLabel;

// Delegate for actions happening in FormSuggestionLabel.
@protocol FormSuggestionLabelDelegate <AutofillSuggestionContextMenuHandler>

// Called when the user completes a tap on `formSuggestionLabel`.
- (void)didTapFormSuggestionLabel:(FormSuggestionLabel*)formSuggestionLabel;

// Called when a touch begins on `formSuggestionLabel`. Returns YES if the tap
// should be ignored.
- (BOOL)shouldIgnoreTapOnFormSuggestionLabel:
    (FormSuggestionLabel*)formSuggestionLabel;

// Called when the user completes a tap on `formSuggestionLabel` that was
// ignored at touch-down.
- (void)didIgnoreTapOnFormSuggestionLabel:
    (FormSuggestionLabel*)formSuggestionLabel;

// Returns the display description for a suggestion.
- (NSString*)displayDescriptionForSuggestion:(FormSuggestion*)suggestion;

@end

// Class for Autofill suggestion in the customized keyboard.
@interface FormSuggestionLabel : UIView

// Designated initializer. Initializes with `delegate` for `suggestion`.
- (instancetype)initWithSuggestion:(FormSuggestion*)suggestion
                             index:(NSUInteger)index
               numberOfSuggestions:(NSUInteger)numberOfSuggestions
             accessoryTrailingView:(UIView*)accessoryTrailingView
              isContextMenuEnabled:(BOOL)isContextMenuEnabled
                         isCompact:(BOOL)isCompact
                          delegate:(id<FormSuggestionLabelDelegate>)delegate
    NS_DESIGNATED_INITIALIZER;

- (instancetype)initWithFrame:(CGRect)frame NS_UNAVAILABLE;

- (instancetype)initWithCoder:(NSCoder*)aDecoder NS_UNAVAILABLE;

// Returns the label's associated suggestion.
- (FormSuggestion*)suggestion;

// Returns the label's associated suggestion's index.
- (NSUInteger)suggestionIndex;

// Updates the layout of the suggestion label depending on whether the UI is in
// compact mode.
- (void)setIsCompact:(BOOL)isCompact;

@end

#endif  // IOS_CHROME_BROWSER_AUTOFILL_FORM_INPUT_ACCESSORY_UI_FORM_SUGGESTION_LABEL_H_
