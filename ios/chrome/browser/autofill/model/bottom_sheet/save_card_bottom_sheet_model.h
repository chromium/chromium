// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AUTOFILL_MODEL_BOTTOM_SHEET_SAVE_CARD_BOTTOM_SHEET_MODEL_H_
#define IOS_CHROME_BROWSER_AUTOFILL_MODEL_BOTTOM_SHEET_SAVE_CARD_BOTTOM_SHEET_MODEL_H_

#import <base/observer_list.h>
#import <base/observer_list_types.h>

#import <memory>
#import <optional>
#import <string>
#import <utility>

#import "base/memory/weak_ptr.h"
#import "components/autofill/core/browser/payments/autofill_save_card_delegate.h"
#import "components/autofill/core/browser/payments/autofill_save_card_ui_info.h"
#import "components/autofill/core/browser/payments/legal_message_line.h"
#import "components/autofill/core/browser/payments/payments_autofill_client.h"

namespace autofill {

// Model layer component for save card bottomsheet. This model is composed of
// AutofillSaveCardUiInfo (holds resources for save card bottomsheet) and
// AutofillSaveCardDelegate (provides callbacks to handle user interactions with
// the bottomsheet).
class SaveCardBottomSheetModel {
 public:
  // Save card flow states.
  enum class SaveCardState {
    // Save card is offered to the user.
    kOffered,
    // User accepted the bottomsheet and save card is in progress.
    kSaveInProgress,
    // Save card has succeeded.
    kSaved,
    // Save card has failed.
    kFailed,
    kMaxValue = kFailed,
  };

  // Holds in-progress Scan and Save edit form state across link-click dismissal
  // and tab-return reshow. Contains the card number and CVC, so it must never
  // be logged or persisted.
  struct ScanSaveAndFillEditState {
    // Current field values in the edit form.
    std::u16string card_number;
    std::u16string expiration_date;
    std::u16string cardholder_name;
    std::u16string cvc;
    std::u16string nickname;

    // Initial scanned values as shown, for `IOS.ScannedCard.*Edited` metrics.
    std::u16string scanned_card_number;
    std::u16string scanned_expiration_month;
    std::u16string scanned_expiration_year;
  };

  // Interface for observer of this model.
  class Observer : public base::CheckedObserver {
   public:
    ~Observer() override;
    // Called when card upload request is completed.
    virtual void OnCreditCardUploadCompleted(bool card_saved) = 0;
  };

  SaveCardBottomSheetModel(
      AutofillSaveCardUiInfo ui_info,
      std::unique_ptr<AutofillSaveCardDelegate> save_card_delegate);

  SaveCardBottomSheetModel(SaveCardBottomSheetModel&) = delete;
  SaveCardBottomSheetModel& operator=(SaveCardBottomSheetModel&) = delete;
  virtual ~SaveCardBottomSheetModel();

  // Calls `AutofillSaveCardDelegate` to handle the accept event.
  virtual void OnAccepted();

  // Calls `AutofillSaveCardDelegate` to handle the dismiss event.
  virtual void OnCanceled();

  // Calls `AutofillSaveCardDelegate` to handle the ignored event when the offer
  // concludes without an explicit user decision (e.g., when the user swipes
  // down to dismiss the bottom sheet, the tab navigates away via a committed
  // cross-document navigation, the tab is closed, or the offer is superseded
  // by another prompt on the same tab).
  virtual void OnIgnored();

  // Called when the user confirms the "Scan and Save" flow with edited details.
  // Forwards the user-provided details to the underlying
  // AutofillSaveCardDelegate.
  virtual void OnUpdatedAndAcceptedForSaveAndFill(
      payments::PaymentsAutofillClient::UserProvidedCardSaveAndFillDetails
          details);

  // Updates observer with save card result and sets the callback to be run
  // after bottomsheet is closed upon showing the success confirmation.
  virtual void CreditCardUploadCompleted(
      bool card_saved,
      payments::PaymentsAutofillClient::OnConfirmationClosedCallback
          on_confirmation_closed_callback);

  void AddObserver(Observer* observer) { observer_list_.AddObserver(observer); }

  void RemoveObserver(Observer* observer) {
    observer_list_.RemoveObserver(observer);
  }

  // Logo to be displayed above the title in the bottomsheet.
  inline int logo_icon_id() const { return ui_info_.logo_icon_id; }

  // Accessibility description for the logo.
  inline const std::u16string& logo_icon_description() const {
    return ui_info_.logo_icon_description;
  }

  // Title displayed in the bottomsheet.
  inline const std::u16string& title() const { return ui_info_.title_text; }

  // Explanatory text displayed below the title in the bottomsheet.
  inline const std::u16string& subtitle() const {
    return ui_info_.description_text;
  }

  // Text for the button to accept saving the card in the bottomsheet.
  inline const std::u16string& accept_button_text() const {
    return ui_info_.confirm_text;
  }

  // Text for the button to dismiss the bottomsheet.
  inline const std::u16string& cancel_button_text() const {
    return ui_info_.cancel_text;
  }

  // Card name and its last four digits displayed in the bottomsheet for the
  // card to be saved.
  inline const std::u16string& card_name_last_four_digits() const {
    return ui_info_.card_label;
  }

  // Expiry date displayed in the bottomsheet for the card to be saved.
  inline const std::u16string& card_expiry_date() const {
    return ui_info_.card_sub_label;
  }

  // Card's accessibility description with the card's nick name (if present),
  // card issuer name, last four digits and expiry date.
  inline const std::u16string& card_accessibility_description() const {
    return ui_info_.card_description;
  }

  // Accessibility description announced when loading is shown to indicate card
  // upload is in progress.
  inline const std::u16string& loading_accessibility_description() const {
    return ui_info_.loading_description;
  }

  // Card's issuer icon displayed in the bottomsheet for the card to be saved.
  inline int issuer_icon_id() const { return ui_info_.issuer_icon_id; }

  // The legal message with links displayed in the bottomsheet.
  inline const LegalMessageLines& legal_messages() const {
    return ui_info_.legal_message_lines;
  }

  inline SaveCardState save_card_state() const { return save_card_state_; }

  // Returns whether the card save is an upload save.
  inline bool is_for_upload() const { return ui_info_.is_for_upload; }

  base::WeakPtr<SaveCardBottomSheetModel> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

  AutofillSaveCardDelegate* save_card_delegate() {
    return save_card_delegate_.get();
  }
  const AutofillSaveCardDelegate* save_card_delegate() const {
    return save_card_delegate_.get();
  }

  // Returns whether this prompt has already been shown to the user on screen.
  bool has_been_shown() const { return has_been_shown_; }
  void set_has_been_shown(bool has_been_shown) {
    has_been_shown_ = has_been_shown;
  }

  // Returns the saved Scan and Save edit form state if the edit sheet was
  // dismissed for a legal link click.
  const std::optional<ScanSaveAndFillEditState>& scan_save_and_fill_edit_state()
      const {
    return scan_save_and_fill_edit_state_;
  }
  void set_scan_save_and_fill_edit_state(ScanSaveAndFillEditState state) {
    scan_save_and_fill_edit_state_ = std::move(state);
  }

  // Returns whether `IOS.ScanCardOfferToSave` awaits a result because the Scan
  // and Save sheet closed for a legal link click. If so, `OnIgnored()` logs it.
  bool scan_card_offer_result_pending() const {
    return scan_card_offer_result_pending_;
  }
  void set_scan_card_offer_result_pending(bool pending) {
    scan_card_offer_result_pending_ = pending;
  }

  void SetSaveCardStateForTesting(SaveCardState state) {
    save_card_state_ = state;
  }

 private:
  // Holds resources for the save card UI.
  const AutofillSaveCardUiInfo ui_info_;

  // Provides callbacks to handle user interactions with the UI.
  std::unique_ptr<AutofillSaveCardDelegate> save_card_delegate_;

  // Callback to be called after credit card upload is complete and bottomsheet
  // has been closed.
  payments::PaymentsAutofillClient::OnConfirmationClosedCallback
      on_confirmation_closed_callback_;

  SaveCardState save_card_state_{SaveCardState::kOffered};

  // Tracks whether the prompt has already been presented on screen, to prevent
  // duplicate kShown impression logging when re-showing the prompt on tab
  // return.
  bool has_been_shown_ = false;

  // Saved Scan and Save edit form state across link-click dismissal.
  std::optional<ScanSaveAndFillEditState> scan_save_and_fill_edit_state_;

  // Whether `IOS.ScanCardOfferToSave` awaits a result after a link-click
  // dismissal.
  bool scan_card_offer_result_pending_ = false;

  base::ObserverList<Observer> observer_list_;

  base::WeakPtrFactory<SaveCardBottomSheetModel> weak_ptr_factory_{this};
};

}  // namespace autofill

#endif  // IOS_CHROME_BROWSER_AUTOFILL_MODEL_BOTTOM_SHEET_SAVE_CARD_BOTTOM_SHEET_MODEL_H_
