// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AUTOFILL_MANUAL_FILL_MODEL_MANUAL_FILL_INJECTION_HANDLER_H_
#define IOS_CHROME_BROWSER_AUTOFILL_MANUAL_FILL_MODEL_MANUAL_FILL_INJECTION_HANDLER_H_

#import <UIKit/UIKit.h>

#import <optional>
#import <string>

#import "base/functional/callback_forward.h"
#import "components/autofill/core/common/unique_ids.h"
#import "ios/chrome/browser/autofill/manual_fill/public/manual_fill_content_injector.h"
#import "ios/web/public/web_state.h"

@protocol FormSuggestionClient;
@protocol FormSuggestionProvider;
@protocol ReauthenticationProtocol;
@protocol SecurityAlertCommands;
class WebStateList;

// Autofill context object used to track the targeted field for asynchronous
// actions.
struct AutofillTargetContext {
  std::string frame_id;
  autofill::FieldRendererId field_id;
  autofill::FormRendererId form_id;

  friend bool operator==(const AutofillTargetContext&,
                         const AutofillTargetContext&) = default;
};

// Returns true if `web_state` is live and top-level secure and `origin` is a
// non-opaque cryptographic origin.
bool IsWebStateAndOriginSecure(const web::WebState* web_state,
                               const url::Origin& origin);

using AutofillProviderGetter =
    base::RepeatingCallback<id<FormSuggestionProvider>(
        web::WebState* webState)>;

// Handler with the common logic for injecting data from manual fill.
// TODO(crbug.com/40144948): Convert ManualFillInjectionHandler to browser
// agent.
@interface ManualFillInjectionHandler : NSObject <ManualFillContentInjector>

// The target context of the last user-focused field, or `std::nullopt` if no
// field has been focused yet. Not cleared on blur, navigation, frame removal,
// or tab switch.
@property(nonatomic, readonly) std::optional<AutofillTargetContext>
    currentTargetContext;

// Used to entirely fill the current form with a suggestion.
@property(nonatomic, weak) id<FormSuggestionClient> formSuggestionClient;

// TODO(crbug.com/380293917): Remove the `autofillProviderGetter` once we solve
// the model <-> ui_bundled dependency cycle for this.
//
// Returns a handler using the `WebStateList` to inject JS to the active web
// state and `securityAlertPresenter` to present alerts.
- (instancetype)
      initWithWebStateList:(WebStateList*)webStateList
      securityAlertHandler:(id<SecurityAlertCommands>)securityAlertHandler
    reauthenticationModule:(id<ReauthenticationProtocol>)reauthenticationModule
      formSuggestionClient:(id<FormSuggestionClient>)formSuggestionClient
    autofillProviderGetter:(AutofillProviderGetter)autofillProviderGetter;

// Records the focused frame when the user opens manual fill. Fills are dropped
// if focus has moved to another frame since.
- (void)recordFocusedFrame;

// Returns YES if focus is still in the frame recorded when manual fill opened.
- (BOOL)isFocusInRecordedFrame;
@end

#endif  // IOS_CHROME_BROWSER_AUTOFILL_MANUAL_FILL_MODEL_MANUAL_FILL_INJECTION_HANDLER_H_
