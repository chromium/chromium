// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/scan_save_and_fill/coordinator/payments_scan_save_and_fill_offer_bottom_sheet_mediator.h"

#import <memory>
#import <optional>
#import <string>

#import "base/check.h"
#import "base/check_op.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/metrics/histogram_functions.h"
#import "base/scoped_observation.h"
#import "base/strings/string_util.h"
#import "base/strings/sys_string_conversions.h"
#import "base/time/time.h"
#import "base/timer/elapsed_timer.h"
#import "components/autofill/core/browser/form_import/form_data_importer.h"
#import "components/autofill/core/browser/form_import/payments/payments_form_data_importer.h"
#import "components/autofill/ios/browser/autofill_client_ios.h"
#import "components/autofill/ios/browser/autofill_util.h"
#import "components/autofill/ios/form_util/form_activity_params.h"
#import "ios/chrome/browser/autofill/model/bottom_sheet/autofill_bottom_sheet_tab_helper.h"
#import "ios/chrome/browser/autofill/scan_save_and_fill/ui/payments_scan_save_and_fill_offer_bottom_sheet_consumer.h"
#import "ios/web/public/js_messaging/web_frames_manager.h"
#import "ios/web/public/js_messaging/web_frames_manager_observer_bridge.h"
#import "ios/web/public/navigation/navigation_context.h"
#import "ios/web/public/web_state.h"
#import "ios/web/public/web_state_observer_bridge.h"

namespace {

// Records that the user accepted or dismissed the Scan/Save/Fill offer so a
// subsequent form submission does not re-offer the save card prompt.
void SetCardSubmittedThroughScanSaveAndFill(web::WebState* web_state) {
  if (!web_state) {
    return;
  }
  autofill::AutofillClientIOS* client =
      autofill::AutofillClientIOS::FromWebState(web_state);
  if (!client) {
    return;
  }
  autofill::FormDataImporter* importer = client->GetFormDataImporter();
  if (!importer) {
    return;
  }
  importer->GetPaymentsFormDataImporter()
      .fetched_payments_data_context()
      .card_submitted_through_save_and_fill = true;
}

// Dispatches the Scan/Save/Fill suggestion to `provider` if the originating
// `WebState` and frame are still valid.
void DispatchScanCardSuggestion(id<FormInputSuggestionsProvider> provider,
                                web::WebState* web_state,
                                const autofill::FormActivityParams& params) {
  if (!provider) {
    return;
  }

  if (!autofill::GetWebFramesManagerForAutofillFrame(web_state,
                                                     params.frame_id)) {
    return;
  }

  // Upload saves and resyncs could take a while on a slow connection, and we
  // do not want to offer save card again after the user accepts the scan card
  // offer due to slow sync. Set this only once acceptance actually dispatches
  // so an aborted mid-dismissal accept does not poison subsequent forms.
  SetCardSubmittedThroughScanSaveAndFill(web_state);

  // Create a form suggestion and set the suggestion type to
  // `kSaveAndFillCreditCardEntry` so that the provider can identify it.
  FormSuggestion* suggestion = [FormSuggestion
              suggestionWithValue:nil
                       minorValue:nil
               displayDescription:nil
                             icon:nil
                             type:autofill::SuggestionType::
                                      kSaveAndFillCreditCardEntry
                          payload:autofill::Suggestion::AutofillProfilePayload(
                                      autofill::Suggestion::Guid(""))
      fieldByFieldFillingTypeUsed:autofill::EMPTY_TYPE
                   requiresReauth:NO
       acceptanceA11yAnnouncement:nil];

  [provider didSelectSuggestion:suggestion
                        atIndex:0
                         params:params
                     completion:nil];
}

}  // namespace

@interface PaymentsScanSaveAndFillOfferBottomSheetMediator () <
    CRWWebFramesManagerObserver,
    CRWWebStateObserver>
@end

@implementation PaymentsScanSaveAndFillOfferBottomSheetMediator {
  // Information regarding the triggering form for this bottom sheet.
  autofill::FormActivityParams _params;

  // The object that provides suggestions while filling forms.
  __weak id<FormInputSuggestionsProvider> _provider;

  // The timer started when the view appeared.
  std::optional<base::ElapsedTimer> _viewDidAppearTimer;

  // The WebState this mediator is associated with.
  raw_ptr<web::WebState> _webState;

  // Bridges and scoped observations for `WebState` and `WebFramesManager`
  // lifecycle events. Bridges are declared before observations so
  // reverse-order destruction tears down observations first.
  std::unique_ptr<web::WebStateObserverBridge> _webStateObserver;
  std::unique_ptr<base::ScopedObservation<web::WebState, web::WebStateObserver>>
      _webStateObservation;
  std::unique_ptr<web::WebFramesManagerObserverBridge>
      _webFramesManagerObserver;
  std::unique_ptr<base::ScopedObservation<web::WebFramesManager,
                                          web::WebFramesManager::Observer>>
      _webFramesManagerObservation;

  // One-way latch set once the originating document, frame, or `WebState` has
  // changed, preventing subsequent fill or refocus actions.
  BOOL _contextInvalidated;
}

- (instancetype)initWithParams:(autofill::FormActivityParams)params
                      webState:(web::WebState*)webState {
  self = [super init];
  if (self) {
    _params = std::move(params);
    if (web::WebFramesManager* framesManager =
            autofill::GetWebFramesManagerForAutofillFrame(webState,
                                                          _params.frame_id)) {
      _webState = webState;
      _webStateObserver = std::make_unique<web::WebStateObserverBridge>(self);
      _webStateObservation = std::make_unique<
          base::ScopedObservation<web::WebState, web::WebStateObserver>>(
          _webStateObserver.get());
      _webStateObservation->Observe(_webState);

      _webFramesManagerObserver =
          std::make_unique<web::WebFramesManagerObserverBridge>(self);
      _webFramesManagerObservation = std::make_unique<base::ScopedObservation<
          web::WebFramesManager, web::WebFramesManager::Observer>>(
          _webFramesManagerObserver.get());
      _webFramesManagerObservation->Observe(framesManager);
    } else {
      _contextInvalidated = YES;
    }
  }
  return self;
}

- (void)setConsumer:
    (id<PaymentsScanSaveAndFillOfferBottomSheetConsumer>)consumer {
  _consumer = consumer;
}

#pragma mark - Public

- (void)didAcceptScanCardSuggestion {
  if (_contextInvalidated) {
    return;
  }

  if (_viewDidAppearTimer) {
    base::UmaHistogramTimes("IOS.ScanCardBottomSheet.TimeToSelection",
                            _viewDidAppearTimer->Elapsed());
  }
}

- (ProceduralBlock)postDismissBlock {
  if (_contextInvalidated) {
    return nil;
  }

  __weak id<FormInputSuggestionsProvider> weakProvider = _provider;
  base::WeakPtr<web::WebState> weakWebState =
      _webState ? _webState->GetWeakPtr() : nullptr;
  autofill::FormActivityParams params = _params;
  return ^{
    DispatchScanCardSuggestion(weakProvider, weakWebState.get(), params);
  };
}

- (void)didCancelScanCardSuggestion {
  if (_contextInvalidated) {
    return;
  }

  // If the user explicitly cancel the scan card bottom sheet offer, we should
  // not offer save card promo after the user submit the same form.
  SetCardSubmittedThroughScanSaveAndFill(_webState);
  [self refocus];
}

- (void)refocus {
  if (_contextInvalidated || !_webState) {
    return;
  }
  AutofillBottomSheetTabHelper* tabHelper =
      AutofillBottomSheetTabHelper::FromWebState(_webState);
  if (tabHelper) {
    tabHelper->RefocusElementIfNeeded(_params.frame_id);
  }
}

- (void)disconnect {
  _contextInvalidated = YES;
  self.consumer = nil;
  self.delegate = nil;
  _provider = nil;
  [self resetObservations];
}

- (void)setProvider:(id<FormInputSuggestionsProvider>)provider {
  if (_contextInvalidated) {
    return;
  }
  _provider = provider;
}

- (void)scanCardBottomSheetViewDidAppear {
  _viewDidAppearTimer = base::ElapsedTimer();
}

- (void)logExitReason:(ScanCardSuggestionBottomSheetExitReason)exitReason {
  base::UmaHistogramEnumeration("IOS.ScanCardBottomSheet.ExitReason",
                                exitReason);
}

#pragma mark - CRWWebStateObserver

- (void)webState:(web::WebState*)webState
    didStartNavigation:(web::NavigationContext*)navigationContext {
  CHECK(navigationContext);
  if (navigationContext->IsSameDocument()) {
    return;
  }

  [self invalidateContextAndRequestDismissal];
}

- (void)webState:(web::WebState*)webState
    didFinishNavigation:(web::NavigationContext*)navigationContext {
  CHECK(navigationContext);
  if (navigationContext->IsSameDocument() ||
      !navigationContext->HasCommitted()) {
    return;
  }

  [self invalidateContextAndRequestDismissal];
}

- (void)renderProcessGoneForWebState:(web::WebState*)webState {
  [self invalidateContextAndRequestDismissal];
}

- (void)webStateDestroyed:(web::WebState*)webState {
  CHECK_EQ(_webState, webState);
  [self resetObservations];
  [self invalidateContextAndRequestDismissal];
}

#pragma mark - CRWWebFramesManagerObserver

- (void)webFramesManager:(web::WebFramesManager*)webFramesManager
    frameBecameUnavailable:(const std::string&)frameId {
  if (_params.frame_id.empty() ||
      !base::EqualsCaseInsensitiveASCII(frameId, _params.frame_id)) {
    return;
  }

  [self invalidateContextAndRequestDismissal];
}

#pragma mark - Private

// Detaches `WebFramesManager` and `WebState` observations before destroying the
// bridges.
- (void)resetObservations {
  _webFramesManagerObservation.reset();
  _webFramesManagerObserver.reset();
  _webStateObservation.reset();
  _webStateObserver.reset();
  _webState = nullptr;
}

// Marks `_contextInvalidated`, clears `_provider`, detaches observations, and
// notifies `self.delegate` to dismiss the bottom sheet. No-op if already
// invalidated.
- (void)invalidateContextAndRequestDismissal {
  if (_contextInvalidated) {
    return;
  }
  _contextInvalidated = YES;
  _provider = nil;
  [self resetObservations];
  [self.delegate
      paymentsScanSaveAndFillOfferBottomSheetMediatorDidRequestDismissal:self];
}

@end
