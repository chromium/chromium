// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_IOS_BROWSER_AUTOFILL_SUGGESTION_CONTROLLER_OBSERVER_BRIDGE_H_
#define COMPONENTS_AUTOFILL_IOS_BROWSER_AUTOFILL_SUGGESTION_CONTROLLER_OBSERVER_BRIDGE_H_

#import <Foundation/Foundation.h>

#import "base/memory/weak_ptr.h"
#import "components/autofill/ios/browser/autofill_suggestion_controller_ios.h"

// Objective-C counterpart of `AutofillSuggestionControllerIOS::Observer`.
@protocol AutofillSuggestionControllerObserving <NSObject>

// Called when `controller`'s suggestion data is shown, updated, or hidden.
- (void)suggestionControllerDidChange:
    (autofill::AutofillSuggestionControllerIOS*)controller;

@end

namespace autofill {

// Forwards `AutofillSuggestionControllerIOS::Observer` notifications to an
// Objective-C `AutofillSuggestionControllerObserving`.
class AutofillSuggestionControllerObserverBridge
    : public AutofillSuggestionControllerIOS::Observer {
 public:
  // Starts observing `controller` on behalf of `observer`. Neither is retained.
  AutofillSuggestionControllerObserverBridge(
      id<AutofillSuggestionControllerObserving> observer,
      AutofillSuggestionControllerIOS* controller);
  AutofillSuggestionControllerObserverBridge(
      const AutofillSuggestionControllerObserverBridge&) = delete;
  AutofillSuggestionControllerObserverBridge& operator=(
      const AutofillSuggestionControllerObserverBridge&) = delete;
  ~AutofillSuggestionControllerObserverBridge() override;

  // AutofillSuggestionControllerIOS::Observer:
  void OnSuggestionsShown(AutofillSuggestionControllerIOS* controller) override;
  void OnSuggestionsUpdated(
      AutofillSuggestionControllerIOS* controller) override;
  void OnSuggestionsHidden(AutofillSuggestionControllerIOS* controller,
                           SuggestionHidingReason reason) override;

 private:
  __weak id<AutofillSuggestionControllerObserving> observer_ = nil;

  // Weak because the WebState-owned controller may be destroyed before this.
  base::WeakPtr<AutofillSuggestionControllerIOS> controller_;
};

}  // namespace autofill

#endif  // COMPONENTS_AUTOFILL_IOS_BROWSER_AUTOFILL_SUGGESTION_CONTROLLER_OBSERVER_BRIDGE_H_
