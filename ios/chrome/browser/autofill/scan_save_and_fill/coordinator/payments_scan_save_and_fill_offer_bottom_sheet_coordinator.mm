// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/scan_save_and_fill/coordinator/payments_scan_save_and_fill_offer_bottom_sheet_coordinator.h"

#import "base/check.h"
#import "base/ios/block_types.h"
#import "components/autofill/core/browser/form_import/form_data_importer.h"
#import "components/autofill/core/browser/form_import/payments/payments_form_data_importer.h"
#import "components/autofill/ios/browser/autofill_client_ios.h"
#import "components/autofill/ios/browser/autofill_util.h"
#import "ios/chrome/browser/autofill/model/form_suggestion_tab_helper.h"
#import "ios/chrome/browser/autofill/scan_save_and_fill/coordinator/payments_scan_save_and_fill_offer_bottom_sheet_mediator.h"
#import "ios/chrome/browser/autofill/scan_save_and_fill/ui/payments_scan_save_and_fill_offer_bottom_sheet_consumer.h"
#import "ios/chrome/browser/autofill/scan_save_and_fill/ui/payments_scan_save_and_fill_offer_bottom_sheet_delegate.h"
#import "ios/chrome/browser/autofill/scan_save_and_fill/ui/payments_scan_save_and_fill_offer_bottom_sheet_view_controller.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list_observer_bridge.h"
#import "ios/chrome/browser/shared/public/commands/autofill_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/web/public/web_state.h"

namespace {

// Lifecycle state of `PaymentsScanSaveAndFillOfferBottomSheetCoordinator`.
enum class State {
  // The bottom sheet is active (or has not yet begun dismissal).
  kActive,
  // Dismissal or invalidation teardown has started, while in-flight
  // dismissal completion handlers may still run.
  kDismissing,
  // `-stop` has run; all deferred completion handlers must bail out.
  kStopped,
};

// Dismisses `viewController` without animation if it is still presented and not
// already being dismissed.
void DismissViewControllerIfNeeded(UIViewController* viewController) {
  if (viewController && !viewController.beingDismissed) {
    [viewController.presentingViewController dismissViewControllerAnimated:NO
                                                                completion:nil];
  }
}

// Dismisses `viewController` without animation once any active UIKit
// transitions on its presenting view controller complete, preventing dropped
// dismissals during teardown.
void DismissViewControllerWhenTransitionsComplete(
    UIViewController* viewController) {
  UIViewController* presentingViewController =
      viewController.presentingViewController;
  if (!presentingViewController) {
    return;
  }
  __weak UIViewController* weakViewController = viewController;
  ExecuteWhenTransitionsComplete(
      ^{
        DismissViewControllerIfNeeded(weakViewController);
      },
      presentingViewController);
}

}  // namespace

@interface PaymentsScanSaveAndFillOfferBottomSheetCoordinator () <
    PaymentsScanSaveAndFillOfferBottomSheetDelegate,
    PaymentsScanSaveAndFillOfferBottomSheetMediatorDelegate,
    WebStateListObserving>

// Handler for Autofill Commands.
@property(nonatomic, readonly) id<AutofillCommands> autofillHandler;

@end

@implementation PaymentsScanSaveAndFillOfferBottomSheetCoordinator {
  // The view controller for the bottom sheet.
  PaymentsScanSaveAndFillOfferBottomSheetViewController* _viewController;

  // The mediator for the bottom sheet.
  PaymentsScanSaveAndFillOfferBottomSheetMediator* _mediator;

  // The parameters of the form that triggered the bottom sheet.
  std::optional<autofill::FormActivityParams> _params;

  // The bound save-and-fill suggestion retrieved for `_params`.
  FormSuggestion* _suggestion;

  // Bridge to observe the WebStateList.
  std::optional<WebStateListObserverBridge> _webStateListObserverBridge;
  std::optional<base::ScopedObservation<WebStateList, WebStateListObserver>>
      _observation;

  // Whether the exit reason has been logged.
  BOOL _exitReasonLogged;

  // Current lifecycle state of this coordinator.
  State _state;
}

- (instancetype)initWithBaseViewController:(UIViewController*)baseViewController
                                   browser:(Browser*)browser
                                    params:(autofill::FormActivityParams)params
                                suggestion:(FormSuggestion*)suggestion {
  self = [super initWithBaseViewController:baseViewController browser:browser];
  if (self) {
    _params = std::move(params);
    _suggestion = suggestion;
    _state = State::kActive;
  }
  return self;
}

- (void)start {
  [super start];

  web::WebState* webState =
      self.browser->GetWebStateList()->GetActiveWebState();
  if (!_suggestion || !_params.has_value() ||
      !autofill::GetWebFramesManagerForAutofillFrame(webState,
                                                     _params->frame_id)) {
    [self tearDownForContextInvalidation];
    return;
  }

  _webStateListObserverBridge.emplace(self);
  _observation.emplace(&_webStateListObserverBridge.value());
  _observation->Observe(self.browser->GetWebStateList());

  _viewController =
      [[PaymentsScanSaveAndFillOfferBottomSheetViewController alloc] init];
  _viewController.delegate = self;
  _mediator = [[PaymentsScanSaveAndFillOfferBottomSheetMediator alloc]
      initWithParams:std::move(*_params)
            webState:webState
          suggestion:_suggestion];
  _mediator.delegate = self;

  FormSuggestionTabHelper* tabHelper =
      FormSuggestionTabHelper::FromWebState(webState);
  if (tabHelper) {
    id<FormInputSuggestionsProvider> provider =
        tabHelper->GetAccessoryViewProvider();
    CHECK(provider);
    [_mediator setProvider:provider];
  }
  _params.reset();
  _suggestion = nil;

  _mediator.consumer = _viewController;

  [self.baseViewController presentViewController:_viewController
                                        animated:YES
                                      completion:nil];

  // Dismiss right away if the presentation failed to avoid having a zombie
  // coordinator.
  if (!_viewController.presentingViewController) {
    [self logExitReasonIfNeeded:ScanCardSuggestionBottomSheetExitReason::
                                    kCouldNotPresent];
    [self tearDownForContextInvalidation];
  }
}

- (void)stop {
  _state = State::kStopped;
  _params.reset();
  _suggestion = nil;
  [self disconnectMediatorAndObservations];
  UIViewController* viewController = _viewController;
  _viewController.viewIfLoaded.userInteractionEnabled = NO;
  _viewController.delegate = nil;
  _viewController = nil;
  [super stop];
  DismissViewControllerWhenTransitionsComplete(viewController);
}

#pragma mark - WebStateListObserving

- (void)didChangeWebStateList:(WebStateList*)webStateList
                       change:(const WebStateListChange&)change
                       status:(const WebStateListStatus&)status {
  // If the active `WebState` changes, the bottom sheet is no longer relevant.
  // Invalidate the mediator and dismiss the bottom sheet.
  if (status.active_web_state_change()) {
    [self tearDownForContextInvalidation];
  }
}

- (void)webStateListDestroyed:(WebStateList*)webStateList {
  [self stop];
}

#pragma mark - PaymentsScanSaveAndFillOfferBottomSheetMediatorDelegate

- (void)paymentsScanSaveAndFillOfferBottomSheetMediatorDidRequestDismissal:
    (PaymentsScanSaveAndFillOfferBottomSheetMediator*)mediator {
  [self tearDownForContextInvalidation];
}

#pragma mark - PaymentsScanSaveAndFillOfferBottomSheetDelegate

- (void)paymentsBottomSheetViewDidAppear {
  [_mediator scanCardBottomSheetViewDidAppear];
}

- (void)paymentsBottomSheetDidDisappear {
  if (_state != State::kActive || (_viewController.presentedViewController &&
                                   !_viewController.beingDismissed)) {
    return;
  }
  _state = State::kDismissing;
  [self logExitReasonIfNeeded:ScanCardSuggestionBottomSheetExitReason::kIgnore];
  [_mediator refocus];
  [self disconnectMediatorAndObservations];
  [self.autofillHandler dismissScanCardSaveAndFillBottomSheet];
}

- (void)didTapScanCardButton {
  if (_state != State::kActive) {
    return;
  }
  _state = State::kDismissing;
  [self logExitReasonIfNeeded:ScanCardSuggestionBottomSheetExitReason::
                                  kAcceptSuggestion];
  // Disable user interactions on the root view of the view controller so any
  // further user action isn't allowed. Only one action is allowed on the sheet.
  _viewController.view.userInteractionEnabled = NO;

  _viewController.delegate = nil;

  [_mediator didAcceptScanCardSuggestion];

  __weak __typeof(self) weakSelf = self;
  [self dismissViewControllerWithCompletion:^{
    [weakSelf didDismissAfterAcceptingScanCard];
  }];
}

- (void)didTapOnCancelButton {
  if (_state != State::kActive) {
    return;
  }
  _state = State::kDismissing;
  [self logExitReasonIfNeeded:ScanCardSuggestionBottomSheetExitReason::
                                  kRejectSuggestion];
  _viewController.view.userInteractionEnabled = NO;
  _viewController.delegate = nil;
  [_mediator didCancelScanCardSuggestion];
  [self disconnectMediatorAndObservations];

  __weak __typeof(self) weakSelf = self;
  [self dismissViewControllerWithCompletion:^{
    [weakSelf didDismissAfterCancelingScanCard];
  }];
}

#pragma mark - Private

// Dismisses `_viewController` animated and invokes `completion`, waiting for
// any active UIKit transition (such as presentation) to finish first.
- (void)dismissViewControllerWithCompletion:(ProceduralBlock)completion {
  UIViewController* viewController = _viewController;
  UIViewController* presentingViewController =
      viewController.presentingViewController;
  if (!presentingViewController) {
    if (completion) {
      completion();
    }
    return;
  }
  __weak __typeof(self) weakSelf = self;
  __weak UIViewController* weakViewController = viewController;
  ExecuteWhenTransitionsComplete(
      ^{
        [weakSelf dismissPresentedViewController:weakViewController
                                      completion:completion];
      },
      presentingViewController);
}

// Dismisses `viewController` animated and invokes `completion` unless `-stop`
// already tore down the coordinator.
- (void)dismissPresentedViewController:(UIViewController*)viewController
                            completion:(ProceduralBlock)completion {
  if (_state == State::kStopped) {
    return;
  }
  if (viewController.presentingViewController) {
    [viewController.presentingViewController
        dismissViewControllerAnimated:YES
                           completion:completion];
  } else if (completion) {
    completion();
  }
}

// Executes the post-dismiss suggestion selection if the mediator context
// remained valid throughout the dismissal transition, then cleans up.
- (void)didDismissAfterAcceptingScanCard {
  if (_state == State::kStopped) {
    return;
  }
  ProceduralBlock postDismissBlock = [_mediator postDismissBlock];
  [self disconnectMediatorAndObservations];
  if (postDismissBlock) {
    postDismissBlock();
  }
  if (_state != State::kStopped) {
    [self.autofillHandler dismissScanCardSaveAndFillBottomSheet];
  }
}

// Cleans up after the cancel dismissal transition finishes.
- (void)didDismissAfterCancelingScanCard {
  if (_state == State::kStopped) {
    return;
  }
  [self.autofillHandler dismissScanCardSaveAndFillBottomSheet];
}

// Disconnects the mediator and detaches the `WebStateList` observation before
// destroying its bridge.
- (void)disconnectMediatorAndObservations {
  _observation.reset();
  _webStateListObserverBridge.reset();
  [_mediator disconnect];
  _mediator = nil;
}

// Clears pending start parameters, disconnects the mediator and `WebStateList`
// observation, and requests coordinator dismissal when the originating frame,
// document, or active `WebState` changes.
- (void)tearDownForContextInvalidation {
  _params.reset();
  _suggestion = nil;
  [self disconnectMediatorAndObservations];
  if (_state != State::kActive) {
    return;
  }
  _state = State::kDismissing;
  _viewController.delegate = nil;
  [self.autofillHandler dismissScanCardSaveAndFillBottomSheet];
}

// Logs the exit reason for the bottom sheet if it hasn't been logged already.
- (void)logExitReasonIfNeeded:
    (ScanCardSuggestionBottomSheetExitReason)exitReason {
  if (!_exitReasonLogged) {
    [_mediator logExitReason:exitReason];
    _exitReasonLogged = YES;
  }
}

// Returns the AutofillCommands handler.
- (id<AutofillCommands>)autofillHandler {
  return HandlerForProtocol(self.browser->GetCommandDispatcher(),
                            AutofillCommands);
}

@end
