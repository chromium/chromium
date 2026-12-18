// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/manual_fill/model/manual_fill_full_card_requester.h"

#import <memory>
#import <optional>
#import <utility>
#import <vector>

#import "base/check.h"
#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/memory/weak_ptr.h"
#import "components/autofill/core/browser/data_model/payments/credit_card.h"
#import "components/autofill/core/browser/foundations/browser_autofill_manager.h"
#import "components/autofill/core/browser/payments/credit_card_access_manager.h"
#import "components/autofill/core/browser/payments/payments_autofill_client.h"
#import "components/autofill/ios/browser/autofill_client_ios.h"
#import "components/autofill/ios/browser/autofill_driver_ios.h"
#import "components/autofill/ios/browser/autofill_java_script_feature.h"
#import "components/autofill/ios/browser/autofill_util.h"
#import "ios/chrome/browser/autofill/manual_fill/model/full_card_request_result_delegate_bridge.h"
#import "ios/chrome/browser/autofill/manual_fill/model/manual_fill_injection_handler.h"
#import "ios/chrome/browser/autofill/manual_fill/public/manual_fill_constants.h"
#import "ios/chrome/browser/autofill/model/manual_fill_virtual_card_cache.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/web/public/js_messaging/web_frame.h"
#import "ios/web/public/js_messaging/web_frames_manager.h"
#import "ios/web/public/web_state.h"
#import "url/origin.h"

using autofill::CreditCard::RecordType::kVirtualCard;

namespace {

// Dismisses any open Autofill progress dialog associated with `web_state`.
void CloseAutofillProgressDialog(web::WebState* web_state) {
  if (!web_state || web_state->IsBeingDestroyed()) {
    return;
  }
  autofill::AutofillClientIOS* client =
      autofill::AutofillClientIOS::FromWebState(web_state);
  if (!client) {
    return;
  }
  autofill::payments::PaymentsAutofillClient* payments_client =
      client->GetPaymentsAutofillClient();
  if (!payments_client) {
    return;
  }
  payments_client->CloseAutofillProgressDialog(
      /*show_confirmation_before_closing=*/false,
      /*no_interactive_authentication_callback=*/base::DoNothing());
}

}  // namespace

@implementation ManualFillFullCardRequester {
  // The WebStateList for this instance.
  base::WeakPtr<WebStateList> _webStateList;

  // Injection handler used to verify the focused frame, origin, and field
  // haven't changed while an asynchronous card fetch is in flight.
  __weak ManualFillInjectionHandler* _injectionHandler;

  // Obj-C delegate to receive the success or failure result, when
  // asking credit card unlocking.
  __weak id<FullCardRequestResultDelegateObserving> _delegate;
}

- (instancetype)
    initWithWebStateList:(WebStateList*)webStateList
        injectionHandler:(ManualFillInjectionHandler*)injectionHandler
          resultDelegate:(id<FullCardRequestResultDelegateObserving>)delegate {
  CHECK(webStateList);
  self = [super init];
  if (self) {
    _webStateList = webStateList->AsWeakPtr();
    _injectionHandler = injectionHandler;
    _delegate = delegate;
  }
  return self;
}

- (void)disconnect {
  _webStateList = nullptr;
  _injectionHandler = nil;
  _delegate = nil;
}

- (void)requestFullCreditCard:(const autofill::CreditCard)card
       withBaseViewController:(UIViewController*)viewController
                   recordType:(autofill::CreditCard::RecordType)recordType
                    fieldType:(manual_fill::PaymentFieldType)fieldType {
  // Payment Request is only enabled in main frame.
  web::WebState* webState =
      _webStateList ? _webStateList->GetActiveWebState() : nullptr;
  ManualFillInjectionHandler* injectionHandler = _injectionHandler;
  std::optional<AutofillTargetContext> targetContext =
      injectionHandler ? injectionHandler.currentTargetContext : std::nullopt;
  url::Origin origin = injectionHandler
                           ? [injectionHandler activeWebFrameOrigin]
                           : url::Origin();
  if (!targetContext || !IsWebStateAndOriginSecure(webState, origin)) {
    return;
  }

  web::WebFramesManager* frames_manager =
      autofill::AutofillJavaScriptFeature::GetInstance()->GetWebFramesManager(
          webState);
  web::WebFrame* mainFrame = frames_manager->GetMainWebFrame();
  if (!mainFrame) {
    return;
  }
  autofill::AutofillDriverIOS* driver =
      autofill::AutofillDriverIOS::FromWebStateAndWebFrame(webState, mainFrame);
  if (!driver) {
    return;
  }
  autofill::BrowserAutofillManager& autofillManager =
      driver->GetAutofillManager();

  autofill::CreditCard virtualCard;
  if (recordType == kVirtualCard) {
    virtualCard = autofill::CreditCard::CreateVirtualCard(card);
  }
  autofill::CreditCardAccessManager* creditCardAccessManager =
      autofillManager.GetCreditCardAccessManager();
  __weak __typeof(self) weakSelf = self;

  BOOL isVirtualCard = (recordType == kVirtualCard);
  creditCardAccessManager->FetchCreditCard(
      (isVirtualCard ? &virtualCard : &card),
      /*require_user_confirmation=*/false,
      base::BindOnce(
          [](ManualFillFullCardRequester* strong_self,
             manual_fill::PaymentFieldType field_type, BOOL is_virtual_card,
             url::Origin origin, base::WeakPtr<web::WebState> web_state,
             AutofillTargetContext target_context,
             const autofill::CreditCard& fetched_card) {
            if (!strong_self) {
              CloseAutofillProgressDialog(web_state.get());
              return;
            }
            autofill::CreditCard result_card = fetched_card;
            // The `CreditCardAccessManager` returns a card with record type
            // `kFullServerCard` for unmasked cards. We need to force it back to
            // `kVirtualCard` so that the iOS manual fill flow can recognize it
            // correctly.
            if (is_virtual_card) {
              result_card.set_record_type(
                  autofill::CreditCard::RecordType::kVirtualCard);
            }
            [strong_self onCreditCardFetched:result_card
                                   fieldType:field_type
                                      origin:std::move(origin)
                                    webState:web_state.get()
                               targetContext:target_context];
          },
          weakSelf, fieldType, isVirtualCard, std::move(origin),
          webState->GetWeakPtr(), std::move(*targetContext)));

  // TODO(crbug.com/40577448): closing CVC requester doesn't restore icon bar
  // above keyboard.
}

#pragma mark - Private methods

// Callback invoked when the card retrieval is finished. It notifies the
// delegate the result of the card retrieval process and provides the card if
// the process succeeded.
- (void)onCreditCardFetched:(const autofill::CreditCard&)fetchedCard
                  fieldType:(manual_fill::PaymentFieldType)fieldType
                     origin:(url::Origin)origin
                   webState:(web::WebState*)webState
              targetContext:(const AutofillTargetContext&)targetContext {
  if (!webState || webState->IsBeingDestroyed()) {
    return;
  }
  ManualFillInjectionHandler* injectionHandler = _injectionHandler;
  id<FullCardRequestResultDelegateObserving> delegate = _delegate;
  if (!_webStateList || webState != _webStateList->GetActiveWebState() ||
      !injectionHandler || !delegate ||
      !autofill::IsContextSecureForWebState(webState) ||
      injectionHandler.currentTargetContext != targetContext ||
      !origin.IsSameOriginWith([injectionHandler activeWebFrameOrigin])) {
    CloseAutofillProgressDialog(webState);
    return;
  }
  if (fetchedCard.record_type() == kVirtualCard) {
    ManualFillVirtualCardCache::CreateForWebState(webState);
    ManualFillVirtualCardCache::FromWebState(webState)->CacheUnmaskedCard(
        fetchedCard, std::move(origin));
  }
  [delegate onFullCardRequestSucceeded:fetchedCard
                             fieldType:fieldType
                           forWebState:webState];
}

@end
