// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AUTOFILL_UI_BUNDLED_BOTTOM_SHEET_SAVE_CARD_BOTTOM_SHEET_MEDIATOR_H_
#define IOS_CHROME_BROWSER_AUTOFILL_UI_BUNDLED_BOTTOM_SHEET_SAVE_CARD_BOTTOM_SHEET_MEDIATOR_H_

#import <Foundation/Foundation.h>

#import <memory>

#import "components/autofill/ios/browser/credit_card_save_metrics_ios.h"
#import "ios/chrome/browser/autofill/model/bottom_sheet/save_card_bottom_sheet_model.h"
#import "ios/chrome/browser/autofill/ui_bundled/bottom_sheet/save_card_bottom_sheet_consumer.h"
#import "ios/chrome/browser/autofill/ui_bundled/bottom_sheet/save_card_bottom_sheet_mutator.h"
#import "ios/chrome/browser/shared/public/commands/autofill_commands.h"

class AutofillBottomSheetTabHelper;

// Represents the different types of save card actions that the bottom sheet can
// handle.
enum class SaveCardActionType {
  kLocal,
  kUpload,
  kSaveScanAndFill,
};

// This mediator tracks SaveCardBottomSheetModel to update the view. It also
// receives user actions to be communicated to the model.
@interface SaveCardBottomSheetMediator
    : NSObject <SaveCardBottomSheetDataSource, SaveCardBottomSheetMutator>

// Consumer interface for updating the save card bottomsheet.
@property(nonatomic, weak) id<SaveCardBottomSheetConsumer> consumer;

// Whether saved Scan and Save edit state is available for reshow.
@property(nonatomic, readonly) BOOL hasSavedScanSaveAndFillEditState;

// Initialize this mediator with the save card bottomsheet model.
- (instancetype)initWithUIModel:
                    (std::unique_ptr<autofill::SaveCardBottomSheetModel>)model
        autofillCommandsHandler:(id<AutofillCommands>)autofillCommandsHandler;

// Initialize this mediator with the tab helper that holds the save card
// bottomsheet model.
- (instancetype)initWithTabHelper:(AutofillBottomSheetTabHelper*)tabHelper
          autofillCommandsHandler:(id<AutofillCommands>)autofillCommandsHandler;

- (void)disconnect;

// Based on the current SaveCardState of the model, logs dismissal due to
// bottomsheet being swiped away, tab changed or link clicked. When still in
// offer state, informs the delegate that UI was canceled, to ensure a
// strike is added against the card being offered. No-op when bottomsheet is
// already in the process of dismissing (due to `No thanks` cancel button
// pressed or on autodismissal in confirmation state).
- (void)onBottomSheetDismissedWithLinkClicked:(BOOL)linkClicked;

// Returns whether bottomsheet is already in the process of dismissing.
- (BOOL)isDismissingForTesting;

// Returns the specific type of save card action for this bottom sheet.
// This is used by the coordinator to determine which view controller flow to
// present.
- (SaveCardActionType)actionType;

#pragma mark - SaveCardBottomSheetModel Observer methods

- (void)onCreditCardUploadCompleted:(BOOL)cardSaved;

@end

#endif  // IOS_CHROME_BROWSER_AUTOFILL_UI_BUNDLED_BOTTOM_SHEET_SAVE_CARD_BOTTOM_SHEET_MEDIATOR_H_
