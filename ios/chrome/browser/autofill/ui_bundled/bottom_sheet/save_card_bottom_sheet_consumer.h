// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AUTOFILL_UI_BUNDLED_BOTTOM_SHEET_SAVE_CARD_BOTTOM_SHEET_CONSUMER_H_
#define IOS_CHROME_BROWSER_AUTOFILL_UI_BUNDLED_BOTTOM_SHEET_SAVE_CARD_BOTTOM_SHEET_CONSUMER_H_

#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>

#import "ios/chrome/browser/autofill/model/message/autofill_legal_message_line.h"
#import "ios/chrome/browser/autofill/ui_bundled/autofill_credit_card_ui_type.h"

// Enum specifying the logo to be used for the image above the title of the
// bottomsheet.
typedef NS_ENUM(NSInteger, AboveTitleImageLogoType) {
  // Represents no logo. This should not be used.
  kNoLogo = 0,

  // Used for local save.
  kChromeLogo,

  // Used for upload save.
  kGoogleWalletLogo
};

// Consumer interface for updating the save card bottomsheet UI.
@protocol SaveCardBottomSheetConsumer <NSObject>

// Sets the image to be displayed above the title of the bottomsheet.
- (void)setAboveTitleImage:(UIImage*)logoImage;

// Sets the accessibility description of the image above the title of the
// bottomsheet.
- (void)setAboveTitleImageDescription:(NSString*)description;

// Sets the main title of the bottomsheet.
- (void)setTitle:(NSString*)title;

// Sets the explanatory text below the main title of the bottomsheet.
- (void)setSubtitle:(NSString*)subtitle;

// Sets text for the button to accept saving the card in the bottomsheet.
- (void)setAcceptActionText:(NSString*)acceptActionText;

// Sets text for the button to dismiss the bottomsheet.
- (void)setCancelActionText:(NSString*)cancelActionText;

// Sets legal message to be displayed in the under title view of the
// bottomsheet.
- (void)setLegalMessages:(NSArray<AutofillLegalMessageLine*>*)legalMessages;

// Sets card information to be displayed in the under
// title view of the bottomsheet.
- (void)setCardNameAndLastFourDigits:(NSString*)label
                  withCardExpiryDate:(NSString*)subLabel
                         andCardIcon:(UIImage*)issuerIcon
           andCardAccessibilityLabel:(NSString*)accessibilityLabel;

// Updates bottomsheet to show card upload is in progress and sets accessibility
// label for the accept button to indicate loading.
- (void)showLoadingStateWithAccessibilityLabel:(NSString*)accessibilityLabel;

// Updates bottomsheet to show card upload is successful.
- (void)showConfirmationState;

@optional
// Sets the validity state and error message for a specific field.
- (void)setField:(AutofillCreditCardUIType)type
         isValid:(BOOL)isValid
    errorMessage:(NSString*)errorMessage;

// Sets whether the save button should be enabled.
- (void)setSaveButtonEnabled:(BOOL)enabled;

// Restores previously entered card details and scan baselines on tab return.
// Must be called before the view loads.
- (void)restoreCardNumber:(NSString*)cardNumber
            expirationDate:(NSString*)expirationDate
            cardholderName:(NSString*)cardholderName
                       CVC:(NSString*)CVC
                  nickname:(NSString*)nickname
         scannedCardNumber:(NSString*)scannedCardNumber
    scannedExpirationMonth:(NSString*)scannedExpirationMonth
     scannedExpirationYear:(NSString*)scannedExpirationYear;

// Stops the sheet from logging its offer result, which is logged after the
// prompt is reshown or expires instead.
- (void)skipOfferResultLogging;

@end

// Data source protocol to provide data on demand.
@protocol SaveCardBottomSheetDataSource <NSObject>

// Provides logo type based on which the image to be displayed above the title
// of the bottomsheet can be set.
@property(nonatomic, readonly) AboveTitleImageLogoType logoType;

// Provides accessibility label for the logoType.
@property(nonatomic, readonly) NSString* logoAccessibilityLabel;

@end

#endif  // IOS_CHROME_BROWSER_AUTOFILL_UI_BUNDLED_BOTTOM_SHEET_SAVE_CARD_BOTTOM_SHEET_CONSUMER_H_
