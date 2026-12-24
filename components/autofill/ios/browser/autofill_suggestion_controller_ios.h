// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_IOS_BROWSER_AUTOFILL_SUGGESTION_CONTROLLER_IOS_H_
#define COMPONENTS_AUTOFILL_IOS_BROWSER_AUTOFILL_SUGGESTION_CONTROLLER_IOS_H_

#import <optional>
#import <vector>

#import "base/memory/weak_ptr.h"
#import "base/observer_list.h"
#import "base/observer_list_types.h"
#import "base/time/time.h"
#import "base/timer/elapsed_timer.h"
#import "components/autofill/core/browser/filling/filling_product.h"
#import "components/autofill/core/browser/foundations/autofill_client.h"
#import "components/autofill/core/browser/metrics/autofill_metrics.h"
#import "components/autofill/core/browser/suggestions/suggestion.h"
#import "components/autofill/core/browser/suggestions/suggestion_hiding_reason.h"
#import "components/autofill/core/common/aliases.h"
#import "components/autofill/core/common/unique_ids.h"

namespace autofill {

class AutofillSuggestionDelegate;

// Generates a new unique session id for suggestion UI.
AutofillClient::SuggestionUiSessionId GenerateSuggestionUiSessionId();

// Controls the lifecycle, session tokens, tapjacking protection, and delegate
// interactions for Autofill suggestions on iOS.
class AutofillSuggestionControllerIOS {
 public:
  using UiSessionId = AutofillClient::SuggestionUiSessionId;

  // Observes pushed suggestion data.
  class Observer : public base::CheckedObserver {
   public:
    // Called after `controller` started showing a new set of suggestions.
    virtual void OnSuggestionsShown(
        AutofillSuggestionControllerIOS* controller) {}

    // Called after `controller`'s suggestions changed in the active session.
    virtual void OnSuggestionsUpdated(
        AutofillSuggestionControllerIOS* controller) {}

    // Called on hide (`reason`); `controller` state is already cleared.
    virtual void OnSuggestionsHidden(
        AutofillSuggestionControllerIOS* controller,
        SuggestionHidingReason reason) {}
  };

  // Tapjacking lockout duration for early taps (crbug.com/40058217).
  static constexpr base::TimeDelta kIgnoreEarlyClicksOnSuggestionsDuration =
      base::Milliseconds(500);

  AutofillSuggestionControllerIOS();
  AutofillSuggestionControllerIOS(const AutofillSuggestionControllerIOS&) =
      delete;
  AutofillSuggestionControllerIOS& operator=(
      const AutofillSuggestionControllerIOS&) = delete;
  ~AutofillSuggestionControllerIOS();

  // Registers `observer` to be notified of suggestion data changes.
  void AddObserver(Observer* observer);

  // Unregisters `observer`.
  void RemoveObserver(Observer* observer);

  // Shows `suggestions` (Undo first; hides if empty) and returns `session_id`.
  // Resets the tapjacking timer (waiting for `NotifyShown()`) unless field,
  // `delegate`, and suggestions are unchanged.
  UiSessionId Show(std::vector<Suggestion> suggestions,
                   AutofillSuggestionTriggerSource trigger_source,
                   base::WeakPtr<AutofillSuggestionDelegate> delegate,
                   FormGlobalId form_id,
                   FieldGlobalId field_id,
                   UiSessionId session_id = GenerateSuggestionUiSessionId());

  // Starts the tapjacking timer once per rendered surface (`session_id` matches
  // `ui_session_id_` and not already started).
  void NotifyShown(UiSessionId session_id);

  // Resets the tapjacking timer so acceptance is blocked until `NotifyShown()`
  // runs again.
  void OnSurfaceHidden();

  // Updates `suggestions` (Undo first) and resets the tapjacking timer until
  // `NotifyShown()` runs after redraw; hides on product mismatch or empty.
  void UpdateSuggestions(std::vector<Suggestion> suggestions,
                         FillingProduct main_filling_product,
                         AutofillSuggestionTriggerSource trigger_source);

  // Hides the suggestion UI, cleans up session state, and notifies delegate.
  void Hide(SuggestionHidingReason reason);

  // Returns the form identifier associated with the current suggestion session.
  FormGlobalId form_id() const { return form_id_; }

  // Returns the field identifier associated with the current suggestion
  // session.
  FieldGlobalId field_id() const { return field_id_; }

  // Returns true if the suggestion at `index` can currently be accepted.
  bool CanAcceptSuggestion(int index) const;

  // Accepts the suggestion at `index` if the surface has rendered
  // (`NotifyShown()`) and the tapjacking threshold has elapsed. Returns true
  // if accepted.
  bool AcceptSuggestion(
      int index,
      AutofillMetrics::SuggestionAcceptedMethod accept_method);

  // Returns true if suggestions are currently showing.
  bool is_showing() const { return is_showing_; }

  // Returns true if the currently showing suggestions belong to any field (or
  // its owning form, for cross-frame forms) in `frame_token`.
  bool IsShowingForFrame(LocalFrameToken frame_token) const;

  // Returns the currently showing suggestions.
  const std::vector<Suggestion>& suggestions() const { return suggestions_; }

  // Returns the main filling product of the current suggestions.
  FillingProduct GetMainFillingProduct() const;

  // Returns the session id if suggestions are showing, or `std::nullopt`
  // otherwise.
  std::optional<UiSessionId> GetUiSessionId() const;

  // Returns the active suggestion delegate.
  base::WeakPtr<AutofillSuggestionDelegate> GetDelegate() const;

  // Disables the tapjacking threshold in tests when `disable` is true.
  void SetDisableThresholdForTesting(bool disable);

  // Returns a weak pointer to this controller.
  base::WeakPtr<AutofillSuggestionControllerIOS> GetWeakPtr();

 private:
  // Stores `suggestions`, orders them, and updates `trigger_source_` and the
  // filling product.
  void SetSuggestions(std::vector<Suggestion> suggestions,
                      AutofillSuggestionTriggerSource trigger_source);

  // Updates the filling product based on `delegate_` or `suggestions_`.
  void UpdateFillingProduct();

  // Moves the Undo suggestion to the front of `suggestions_`.
  void OrderSuggestions();

  // Observers notified of suggestion data changes; `kAllowReentrancy` allows
  // observers to synchronously `Hide()` stale or late suggestions.
  base::ObserverList<Observer,
                     /*check_empty=*/false,
                     base::ObserverListReentrancyPolicy::kAllowReentrancy>
      observers_;

  // Currently showing suggestions.
  std::vector<Suggestion> suggestions_;

  // Current session id.
  std::optional<UiSessionId> ui_session_id_;

  // Weak reference to the suggestion delegate.
  base::WeakPtr<AutofillSuggestionDelegate> delegate_;

  // Form and field associated with the current suggestion session.
  FormGlobalId form_id_;
  FieldGlobalId field_id_;

  // Trigger source for current suggestions.
  AutofillSuggestionTriggerSource trigger_source_ =
      AutofillSuggestionTriggerSource::kUnspecified;

  // Main filling product for the suggestions.
  FillingProduct suggestions_filling_product_ = FillingProduct::kNone;

  // Elapsed timer started by `NotifyShown()`; `std::nullopt` until rendered.
  std::optional<base::ElapsedTimer> shown_timer_;

  // True if suggestions UI is currently showing.
  bool is_showing_ = false;

  // True if the tapjacking acceptance threshold is disabled for testing.
  bool disable_threshold_for_testing_ = false;

  // Must be the last member variable.
  base::WeakPtrFactory<AutofillSuggestionControllerIOS> weak_ptr_factory_{this};
};

}  // namespace autofill

#endif  // COMPONENTS_AUTOFILL_IOS_BROWSER_AUTOFILL_SUGGESTION_CONTROLLER_IOS_H_
