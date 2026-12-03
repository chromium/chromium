// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "components/autofill/ios/browser/autofill_suggestion_controller_observer_bridge.h"

#import "base/check.h"

namespace autofill {

AutofillSuggestionControllerObserverBridge::
    AutofillSuggestionControllerObserverBridge(
        id<AutofillSuggestionControllerObserving> observer,
        AutofillSuggestionControllerIOS* controller)
    : observer_(observer) {
  CHECK(controller);
  controller_ = controller->GetWeakPtr();
  controller->AddObserver(this);
}

AutofillSuggestionControllerObserverBridge::
    ~AutofillSuggestionControllerObserverBridge() {
  if (controller_) {
    controller_->RemoveObserver(this);
  }
}

void AutofillSuggestionControllerObserverBridge::OnSuggestionsShown(
    AutofillSuggestionControllerIOS* controller) {
  [observer_ suggestionControllerDidChange:controller];
}

void AutofillSuggestionControllerObserverBridge::OnSuggestionsUpdated(
    AutofillSuggestionControllerIOS* controller) {
  [observer_ suggestionControllerDidChange:controller];
}

void AutofillSuggestionControllerObserverBridge::OnSuggestionsHidden(
    AutofillSuggestionControllerIOS* controller,
    SuggestionHidingReason reason) {
  [observer_ suggestionControllerDidChange:controller];
}

}  // namespace autofill
