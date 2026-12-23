// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AUTOFILL_SCAN_SAVE_AND_FILL_COORDINATOR_PAYMENTS_SCAN_SAVE_AND_FILL_OFFER_BOTTOM_SHEET_MEDIATOR_H_
#define IOS_CHROME_BROWSER_AUTOFILL_SCAN_SAVE_AND_FILL_COORDINATOR_PAYMENTS_SCAN_SAVE_AND_FILL_OFFER_BOTTOM_SHEET_MEDIATOR_H_

#import <Foundation/Foundation.h>

#import "base/ios/block_types.h"
#import "ios/chrome/browser/autofill/model/form_input_suggestions_provider.h"

@class FormSuggestion;
@protocol PaymentsScanSaveAndFillOfferBottomSheetConsumer;
@class PaymentsScanSaveAndFillOfferBottomSheetMediator;

namespace autofill {
struct FormActivityParams;
}  // namespace autofill

// LINT.IfChange(ScanCardSuggestionBottomSheetExitReason)
enum class ScanCardSuggestionBottomSheetExitReason {
  kIgnore = 0,
  kAcceptSuggestion = 1,
  kRejectSuggestion = 2,
  // Could not present the view controller for the bottom sheet as a modal for
  // other reasons.
  kCouldNotPresent = 3,
  kMaxValue = kCouldNotPresent,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/ios/enums.xml:ScanCardSuggestionBottomSheetExitReason)

namespace web {
class WebState;
}  // namespace web

// Delegate for handling mediator lifecycle actions, such as requesting
// dismissal.
@protocol PaymentsScanSaveAndFillOfferBottomSheetMediatorDelegate <NSObject>

// Called when the originating frame, document, or `WebState` context is
// invalidated and the coordinator should dismiss the bottom sheet and tear
// down.
- (void)paymentsScanSaveAndFillOfferBottomSheetMediatorDidRequestDismissal:
    (PaymentsScanSaveAndFillOfferBottomSheetMediator*)mediator;

@end

@interface PaymentsScanSaveAndFillOfferBottomSheetMediator : NSObject

@property(nonatomic, weak) id<PaymentsScanSaveAndFillOfferBottomSheetConsumer>
    consumer;

// Delegate notified when the fill context is invalidated and the bottom sheet
// should be dismissed.
@property(nonatomic, weak)
    id<PaymentsScanSaveAndFillOfferBottomSheetMediatorDelegate>
        delegate;

// Designated initializer.
- (instancetype)initWithParams:(autofill::FormActivityParams)params
                      webState:(web::WebState*)webState
                    suggestion:(FormSuggestion*)suggestion
    NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;

// Performs tap-time operations when the scan card suggestion is accepted
// (such as recording selection latency). No-op if the fill context has been
// invalidated.
- (void)didAcceptScanCardSuggestion;

// Returns a block to be executed after the bottom sheet is dismissed. Returns
// nil if the fill context has been invalidated; the returned block also aborts
// without mutating importer state or dispatching if the originating `WebState`
// or frame is no longer available when invoked.
- (ProceduralBlock)postDismissBlock;

// Handles explicit cancellation of the scan card suggestion. No-op if the fill
// context has been invalidated.
- (void)didCancelScanCardSuggestion;

// Disconnects the mediator and clears all observations.
- (void)disconnect;

// Replaces the object in charge of providing suggestions. Ignored after the
// fill context has been invalidated.
- (void)setProvider:(id<FormInputSuggestionsProvider>)provider;

// Refocuses the field that was blurred to show the bottom sheet, if deemed
// needed. No-op if the fill context has been invalidated.
- (void)refocus;

// Called when the view appeared.
- (void)scanCardBottomSheetViewDidAppear;

// Logs the exit reason for the scan card bottom sheet.
- (void)logExitReason:(ScanCardSuggestionBottomSheetExitReason)exitReason;

@end

#endif  // IOS_CHROME_BROWSER_AUTOFILL_SCAN_SAVE_AND_FILL_COORDINATOR_PAYMENTS_SCAN_SAVE_AND_FILL_OFFER_BOTTOM_SHEET_MEDIATOR_H_
