// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AUTOFILL_UI_BUNDLED_BOTTOM_SHEET_SAVE_CARD_BOTTOM_SHEET_MUTATOR_H_
#define IOS_CHROME_BROWSER_AUTOFILL_UI_BUNDLED_BOTTOM_SHEET_SAVE_CARD_BOTTOM_SHEET_MUTATOR_H_

#import <Foundation/Foundation.h>

#import "components/autofill/core/browser/payments/payments_autofill_client.h"
#import "ios/chrome/browser/autofill/ui_bundled/autofill_credit_card_ui_type.h"

// Delegate to handle user actions from the save card bottomsheet view
// controller.
@protocol SaveCardBottomSheetMutator <NSObject>

// Handles user accepting the save card bottomsheet through the accept button.
- (void)didAccept;

// Handles user dismissing the save card bottomsheet through the cancel button.
- (void)didCancel;

// Notifies the mutator that the value for a field has changed.
- (void)didUpdateValue:(NSString*)value forField:(AutofillCreditCardUIType)type;

// Handles user tapping the save button in the editable flow.
- (void)didTapSave;

// Notifies the mutator of the card details returned by the scanner, as
// displayed, so they can be restored with the form on tab return.
- (void)didScanCardNumber:(NSString*)cardNumber
          expirationMonth:(NSString*)expirationMonth
           expirationYear:(NSString*)expirationYear;

@end

#endif  // IOS_CHROME_BROWSER_AUTOFILL_UI_BUNDLED_BOTTOM_SHEET_SAVE_CARD_BOTTOM_SHEET_MUTATOR_H_
