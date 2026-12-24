// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "components/autofill/ios/browser/autofill_suggestion_controller_ios.h"

#import <algorithm>
#import <utility>

#import "base/check.h"
#import "base/metrics/histogram_functions.h"
#import "components/autofill/core/browser/metrics/autofill_metrics.h"
#import "components/autofill/core/browser/suggestions/suggestion_type.h"
#import "components/autofill/core/browser/ui/autofill_suggestion_delegate.h"
#import "components/autofill/core/browser/ui/popup_interaction.h"
#import "components/autofill/core/common/unique_ids.h"

namespace autofill {

AutofillClient::SuggestionUiSessionId GenerateSuggestionUiSessionId() {
  static AutofillClient::SuggestionUiSessionId::Generator generator;
  return generator.GenerateNextId();
}

AutofillSuggestionControllerIOS::AutofillSuggestionControllerIOS() = default;

AutofillSuggestionControllerIOS::~AutofillSuggestionControllerIOS() {
  if (is_showing_) {
    Hide(SuggestionHidingReason::kViewDestroyed);
  }
}

void AutofillSuggestionControllerIOS::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void AutofillSuggestionControllerIOS::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

AutofillSuggestionControllerIOS::UiSessionId
AutofillSuggestionControllerIOS::Show(
    std::vector<Suggestion> suggestions,
    AutofillSuggestionTriggerSource trigger_source,
    base::WeakPtr<AutofillSuggestionDelegate> delegate,
    FormGlobalId form_id,
    FieldGlobalId field_id,
    UiSessionId session_id) {
  if (suggestions.empty()) {
    Hide(SuggestionHidingReason::kNoSuggestions);
    return session_id;
  }

  const bool is_same_field =
      is_showing_ && form_id_ == form_id && field_id_ == field_id;
  const bool is_same_session_target =
      is_same_field && delegate_.get() == delegate.get();
  if (is_showing_ && !is_same_session_target) {
    AutofillMetrics::LogAutofillSuggestionHidingReason(
        suggestions_filling_product_, SuggestionHidingReason::kViewDestroyed);
    if (delegate_) {
      // Close the previous session on its delegate before it is replaced. The
      // UI isn't hidden as it immediately shows the new suggestions.
      delegate_->OnSuggestionsHidden(SuggestionHidingReason::kViewDestroyed);
    }
  }

  const std::vector<Suggestion> previous_suggestions = std::move(suggestions_);
  ui_session_id_ = session_id;
  delegate_ = delegate;
  form_id_ = form_id;
  field_id_ = field_id;
  is_showing_ = true;

  SetSuggestions(std::move(suggestions), trigger_source);

  // Reset `shown_timer_` until `NotifyShown()` when target or suggestions
  // change.
  if (!is_same_session_target || suggestions_ != previous_suggestions) {
    shown_timer_.reset();
  }

  if (delegate_) {
    delegate_->OnSuggestionsShown(
        suggestions_, AutofillSuggestionDelegate::SuggestionUiMetadata{});
  }
  if (!is_showing_) {
    return session_id;
  }

  AutofillMetrics::LogPopupInteraction(suggestions_filling_product_,
                                       /*popup_level=*/0,
                                       PopupInteraction::kPopupShown);

  for (Observer& observer : observers_) {
    observer.OnSuggestionsShown(this);
    if (!is_showing_) {
      return session_id;
    }
  }
  return session_id;
}

void AutofillSuggestionControllerIOS::NotifyShown(UiSessionId session_id) {
  if (!is_showing_ || session_id != ui_session_id_ ||
      shown_timer_.has_value()) {
    return;
  }
  shown_timer_.emplace();
}

void AutofillSuggestionControllerIOS::OnSurfaceHidden() {
  shown_timer_.reset();
}

void AutofillSuggestionControllerIOS::UpdateSuggestions(
    std::vector<Suggestion> suggestions,
    FillingProduct main_filling_product,
    AutofillSuggestionTriggerSource trigger_source) {
  if (!is_showing_ || !delegate_) {
    return;
  }
  // Dismiss the suggestions when an update arrives for a different filling
  // product than the one being shown, because the showing suggestions no
  // longer match the delegate's state.
  if (main_filling_product != suggestions_filling_product_) {
    Hide(SuggestionHidingReason::kStaleData);
    return;
  }
  if (suggestions.empty()) {
    Hide(SuggestionHidingReason::kNoSuggestions);
    return;
  }
  shown_timer_.reset();
  // Re-notify `delegate_` so `AutofillManager` observers see async updates.
  SetSuggestions(std::move(suggestions), trigger_source);
  if (delegate_) {
    delegate_->OnSuggestionsShown(
        suggestions_, AutofillSuggestionDelegate::SuggestionUiMetadata{});
  }
  if (!is_showing_) {
    return;
  }
  for (Observer& observer : observers_) {
    observer.OnSuggestionsUpdated(this);
    if (!is_showing_) {
      return;
    }
  }
}

void AutofillSuggestionControllerIOS::Hide(SuggestionHidingReason reason) {
  if (!is_showing_) {
    return;
  }

  if (delegate_) {
    delegate_->OnSuggestionsHidden(reason);
  }

  AutofillMetrics::LogAutofillSuggestionHidingReason(
      suggestions_filling_product_, reason);

  is_showing_ = false;
  shown_timer_.reset();
  ui_session_id_.reset();
  suggestions_.clear();
  suggestions_filling_product_ = FillingProduct::kNone;
  trigger_source_ = AutofillSuggestionTriggerSource::kUnspecified;
  form_id_ = FormGlobalId();
  field_id_ = FieldGlobalId();
  delegate_.reset();

  // Notified last so that observers read the already cleared state.
  for (Observer& observer : observers_) {
    observer.OnSuggestionsHidden(this, reason);
  }
}

bool AutofillSuggestionControllerIOS::CanAcceptSuggestion(int index) const {
  if (index < 0 || static_cast<size_t>(index) >= suggestions_.size()) {
    return false;
  }

  if (!shown_timer_.has_value()) {
    return false;
  }

  if (!disable_threshold_for_testing_ &&
      shown_timer_->Elapsed() < kIgnoreEarlyClicksOnSuggestionsDuration) {
    return false;
  }

  if (!suggestions_[index].IsAcceptable()) {
    return false;
  }

  if (!delegate_) {
    return false;
  }

  return true;
}

bool AutofillSuggestionControllerIOS::AcceptSuggestion(
    int index,
    AutofillMetrics::SuggestionAcceptedMethod accept_method) {
  if (!CanAcceptSuggestion(index)) {
    return false;
  }

  AutofillMetrics::LogPopupInteraction(suggestions_filling_product_,
                                       /*popup_level=*/0,
                                       PopupInteraction::kSuggestionAccepted);

  base::UmaHistogramEnumeration("Autofill.SuggestionAccepted.Method",
                                accept_method);

  const FormGlobalId form_id = form_id_;
  const FieldGlobalId target_field_id =
      field_id_ != FieldGlobalId() ? field_id_ : delegate_->GetQueriedFieldId();
  // Copy: `DidAcceptSuggestion()` can synchronously `UpdateSuggestions()` or
  // `Hide()`, invalidating `suggestions_`.
  const Suggestion suggestion = suggestions_[index];
  delegate_->DidAcceptSuggestion(
      suggestion,
      AutofillSuggestionDelegate::SuggestionMetadata{
          .multi_index = {static_cast<size_t>(index)},
          .from_search_result = false},
      form_id, target_field_id);
  return true;
}

bool AutofillSuggestionControllerIOS::IsShowingForFrame(
    LocalFrameToken frame_token) const {
  if (!is_showing_ || frame_token.is_empty()) {
    return false;
  }
  // Match both the field's frame and its owning form's frame so cross-frame
  // forms (where a child-frame field belongs to an ancestor frame's form) are
  // considered showing for either frame.
  return frame_token == field_id_.frame_token ||
         frame_token == form_id_.frame_token;
}

FillingProduct AutofillSuggestionControllerIOS::GetMainFillingProduct() const {
  return suggestions_filling_product_;
}

std::optional<AutofillSuggestionControllerIOS::UiSessionId>
AutofillSuggestionControllerIOS::GetUiSessionId() const {
  return is_showing_ ? ui_session_id_ : std::nullopt;
}

base::WeakPtr<AutofillSuggestionDelegate>
AutofillSuggestionControllerIOS::GetDelegate() const {
  return delegate_;
}

void AutofillSuggestionControllerIOS::SetDisableThresholdForTesting(
    bool disable) {
  disable_threshold_for_testing_ = disable;
}

base::WeakPtr<AutofillSuggestionControllerIOS>
AutofillSuggestionControllerIOS::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

void AutofillSuggestionControllerIOS::SetSuggestions(
    std::vector<Suggestion> suggestions,
    AutofillSuggestionTriggerSource trigger_source) {
  suggestions_ = std::move(suggestions);
  OrderSuggestions();
  trigger_source_ = trigger_source;
  UpdateFillingProduct();
}

void AutofillSuggestionControllerIOS::UpdateFillingProduct() {
  if (delegate_) {
    suggestions_filling_product_ = delegate_->GetMainFillingProduct();
  } else if (!suggestions_.empty()) {
    suggestions_filling_product_ =
        GetFillingProductFromSuggestionType(suggestions_[0].type);
  } else {
    suggestions_filling_product_ = FillingProduct::kNone;
  }
}

void AutofillSuggestionControllerIOS::OrderSuggestions() {
  // Moves the Undo suggestion, if any, to the front of `suggestions_` so it
  // appears first in the keyboard accessory.
  std::ranges::stable_partition(suggestions_, [](const Suggestion& suggestion) {
    return suggestion.type == SuggestionType::kUndo;
  });
}

}  // namespace autofill
