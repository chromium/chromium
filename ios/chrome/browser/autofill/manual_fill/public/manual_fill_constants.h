// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AUTOFILL_MANUAL_FILL_PUBLIC_MANUAL_FILL_CONSTANTS_H_
#define IOS_CHROME_BROWSER_AUTOFILL_MANUAL_FILL_PUBLIC_MANUAL_FILL_CONSTANTS_H_

#import <UIKit/UIKit.h>

#import <string_view>

#import "components/autofill/core/browser/data_model/autofill_ai/entity_type_names.h"
#import "components/autofill/core/browser/filling/filling_product.h"

namespace manual_fill {

// Passwords

// Accessibility identifier of the password button.
extern NSString* const kAccessoryPasswordAccessibilityIdentifier;

// Accessibility identifier for the favicon shown in a password cell of the
// expanded manual fill view.
extern NSString* const kExpandedManualFillPasswordFaviconID;

// Accessibility Identifier for the done button in the select password sheet.
extern NSString* const kPasswordDoneButtonAccessibilityIdentifier;

// Accessibility Identifier for select password sheet and the password manual
// fill view.
extern NSString* const kPasswordTableViewAccessibilityIdentifier;

// Accessibility identifier for the manage password action.
extern NSString* const kManagePasswordsAccessibilityIdentifier;

// Accessibility identifier for the manage settings action in the password view.
extern NSString* const kManageSettingsAccessibilityIdentifier;

// Accessibility identifier for the other password action.
extern NSString* const kOtherPasswordsAccessibilityIdentifier;

// Accessibility identifier for the suggest password action.
extern NSString* const kSuggestPasswordAccessibilityIdentifier;

extern NSString* const kMaskedPasswordButtonText;

// Format string for the subtitle when both host and type are present.
extern NSString* const kSubtitleFormat;

// Payments

// Histogram recording the index of an accepted payment method suggestion in
// manual fallback.
inline constexpr std::string_view kAcceptedCardSuggestionHistogram =
    "Autofill.UserAcceptedSuggestionAtIndex.CreditCard.ManualFallback";

// Accessibility identifier for the GPay logo shown in the payment manual fill
// cells when the corresponding card is a server card.
extern NSString* const kPaymentManualFillGPayLogoID;

// Accessibility identifier for the card manual fill view.
extern NSString* const kCardTableViewAccessibilityIdentifier;

// Accessibility identifier for the manage card action.
extern NSString* const kManagePaymentMethodsAccessibilityIdentifier;

// Accessibility identifier for the add payment method action.
extern NSString* const kAddPaymentMethodAccessibilityIdentifier;

// Addresses

// Accessibility identifier for the address manual fill view.
extern NSString* const kAddressTableViewAccessibilityIdentifier;

// Accessibility identifier for the manage address action.
extern NSString* const kManageAddressAccessibilityIdentifier;

// Miscellaneous

// Accessibility identifier for the expanded manual fill view.
extern NSString* const kExpandedManualFillViewID;

// Accessibility identifier for the header view of the expanded manual fill
// view.
extern NSString* const kExpandedManualFillHeaderViewID;

// Accessibility identifier for the header top view of the expanded manual fill
// view.
extern NSString* const kExpandedManualFillHeaderTopViewID;

// Accessibility identifier for the Chrome logo of the expanded manual fill
// view.
extern NSString* const kExpandedManualFillChromeLogoID;

// Accessibility identifier for the "Autofill Form" button shown in the entity
// cells of the expanded manual fill view.
extern NSString* const kExpandedManualFillAutofillFormButtonID;

// Accessibility identifier of the keyboard button.
extern NSString* const kAccessoryKeyboardAccessibilityIdentifier;

// Accessibility identifier for a summary cell of the expanded manual fill view.
extern NSString* const kExpandedManualFillSummaryCellID;

// Possible data types when manually filling a form.
enum class ManualFillDataType {
  kCredential = 0,
  kPaymentMethod,
  kAddress,
  kIdentityDocs,
  kTravel,
  kShopping,
  kOther,
};

// Possible payment field types when manually filling a form.
enum class PaymentFieldType {
  kCardNumber = 0,
  kExpirationMonth,
  kExpirationYear,
  kCVC,
};

}  // namespace manual_fill

@interface ManualFillUtil : NSObject

// Returns whether to use the popover view for manual fill in
// `traitEnvironment`.
+ (BOOL)shouldUsePopover:(id<UITraitEnvironment>)traitEnvironment;

// Returns a ManualFillDataType based on the provided FillingProduct.
+ (manual_fill::ManualFillDataType)manualFillDataTypeFromFillingProduct:
    (autofill::FillingProduct)fillingProduct;

// Returns the `ManualFillDataType` category corresponding to `entityTypeName`.
+ (manual_fill::ManualFillDataType)manualFillDataTypeFromEntityTypeName:
    (autofill::EntityTypeName)entityTypeName;

// Accessibility identifier for the overflow menu shown in the entity cells of
// the expanded manual fill view.
+ (NSString*)expandedManualFillOverflowMenuID:(NSInteger)cellIndex;

@end

#endif  // IOS_CHROME_BROWSER_AUTOFILL_MANUAL_FILL_PUBLIC_MANUAL_FILL_CONSTANTS_H_
