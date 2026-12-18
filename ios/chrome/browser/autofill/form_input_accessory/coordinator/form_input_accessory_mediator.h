// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AUTOFILL_FORM_INPUT_ACCESSORY_COORDINATOR_FORM_INPUT_ACCESSORY_MEDIATOR_H_
#define IOS_CHROME_BROWSER_AUTOFILL_FORM_INPUT_ACCESSORY_COORDINATOR_FORM_INPUT_ACCESSORY_MEDIATOR_H_

#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>

#import "components/password_manager/core/browser/password_store/password_store_interface.h"
#import "ios/chrome/browser/autofill/form_input_accessory/ui/form_input_accessory_mutator.h"
#import "ios/chrome/browser/autofill/manual_fill/coordinator/form_input_interaction_delegate.h"
#import "ios/chrome/browser/autofill/model/form_suggestion_client.h"

@protocol FormInputAccessoryConsumer;
@protocol FormInputAccessoryMediatorHandler;
@class FormInputAccessoryViewHandler;
@protocol FormInputSuggestionsProvider;
@protocol ReauthenticationProtocol;
@protocol SecurityAlertCommands;

namespace autofill {
class PersonalDataManager;

inline constexpr char kFormInputAccessoryActivityOutcomeHistogram[] =
    "Autofill.iOS.FormInputAccessory.FormActivityOutcome";

// Outcomes of evaluating a focus or typing form activity in
// `FormInputAccessoryMediator` when
// `kAutofillScopeFormActivityToFocusedFieldIos` is enabled.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(AutofillFormInputAccessoryActivityOutcome)
enum class FormInputAccessoryActivityOutcome {
  // Accepted: trusted `focus` event (`has_user_gesture == true`); updates the
  // focused field.
  kAcceptedFocus = 0,
  // Accepted: `input` or `keyup` event matching the currently focused frame
  // and field; keeps the focused field unchanged.
  kAcceptedTypingMatchedField = 1,
  // Accepted: trusted `keyup` or main-frame `input` claiming an empty focused
  // field, or trusted `input`/`keyup` targeting another field in the focused
  // frame; updates the focused field.
  kAcceptedTypingUpdatedFocus = 2,
  // Dropped: untrusted `focus` event (`has_user_gesture == false`).
  kUntrustedFocus = 3,
  // Dropped: `input` or `keyup` event with a null `field_renderer_id`.
  kTypingWithNullFieldId = 4,
  // Dropped: `input` or `keyup` event when no field is focused and it cannot
  // claim focus (untrusted, null frame, or subframe `input`).
  kTypingWithoutFocusedField = 5,
  // Dropped: untrusted `input` or `keyup` event targeting a different field in
  // the focused frame.
  kTypingForOtherFieldInFocusedFrame = 6,
  // Dropped: `input` or `keyup` event from a null frame or a frame other than
  // the focused frame.
  kTypingFromOtherFrame = 7,
  kMaxValue = kTypingFromOtherFrame,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/autofill/enums.xml:AutofillFormInputAccessoryActivityOutcome)
}  // namespace autofill

namespace feature_engagement {
class Tracker;
}

namespace web {
class WebState;
}

class WebStateList;

// This class contains all the logic to get and provide keyboard input accessory
// views to its consumer. As well as telling the consumer when the default
// accessory view should be restored to the system default.
@interface FormInputAccessoryMediator
    : NSObject <FormInputAccessoryMutator, FormSuggestionClient>

// Returns a mediator observing the passed `WebStateList` and associated with
// the passed consumer. `webSateList` can be nullptr and `consumer` can be nil.
- (instancetype)
          initWithConsumer:(id<FormInputAccessoryConsumer>)consumer
                   handler:(id<FormInputAccessoryMediatorHandler>)handler
              webStateList:(WebStateList*)webStateList
       personalDataManager:(autofill::PersonalDataManager*)personalDataManager
      profilePasswordStore:
          (scoped_refptr<password_manager::PasswordStoreInterface>)
              profilePasswordStore
      accountPasswordStore:
          (scoped_refptr<password_manager::PasswordStoreInterface>)
              accountPasswordStore
      securityAlertHandler:(id<SecurityAlertCommands>)securityAlertHandler
    reauthenticationModule:(id<ReauthenticationProtocol>)reauthenticationModule
         engagementTracker:(feature_engagement::Tracker*)engagementTracker;

// Unavailable, use initWithConsumer:webStateList: instead.
- (instancetype)init NS_UNAVAILABLE;

@property(nonatomic, readonly, getter=isInputAccessoryViewActive)
    BOOL inputAccessoryViewActive;

// Whether suggestions updates are enabled. The setter updates the consumer.
@property(nonatomic, assign) BOOL suggestionsEnabled;

// Informs via the delegate about form interactions by the user.
@property(nonatomic, weak) id<FormInputInteractionDelegate>
    formInputInteractionDelegate;

// Stops observing all objects.
- (void)disconnect;

// Returns YES if the last focused field is of type 'password'.
- (BOOL)lastFocusedFieldWasObfuscated;

// Returns the main filling product of the current FormInputSuggestionsProvider.
- (autofill::FillingProduct)currentProviderMainFillingProduct;

// Retrieves the first responder and reloads its input views if possible.
- (void)reloadFirstResponderInputViews;

// Clears suggestions and requests suggestions again for the same form.
- (void)resetSuggestions;

// Returns the username for the given passkey suggestion.
- (NSString*)usernameForSuggestion:(FormSuggestion*)suggestion;

// Returns YES if the suggestion label with the given RP ID should show its RP
// ID.
- (BOOL)shouldShowRPId:(NSString*)rpId;

// Handles editing the suggestion.
- (void)openEditForSuggestion:(FormSuggestion*)suggestion;

@end

// Methods to allow injection in tests.
@interface FormInputAccessoryMediator (Tests)

// The WebState this instance is observing. Can be null.
- (void)injectWebState:(web::WebState*)webState;

// Replaces the object in charge of providing suggestions.
- (void)injectProvider:(id<FormInputSuggestionsProvider>)provider;

// Replaces the current provider selected by the mediator.
- (void)injectCurrentProvider:(id<FormInputSuggestionsProvider>)provider;

// Replaces the object in charge of form navigation.
- (void)injectFormNavigationHandler:
    (FormInputAccessoryViewHandler*)formNavigationHandler;

// Replaces the poster invoked for `UIAccessibilityPostNotification` calls.
- (void)injectAccessibilityNotificationPoster:
    (void (^)(UIAccessibilityNotifications, id))poster;

@end

#endif  // IOS_CHROME_BROWSER_AUTOFILL_FORM_INPUT_ACCESSORY_COORDINATOR_FORM_INPUT_ACCESSORY_MEDIATOR_H_
