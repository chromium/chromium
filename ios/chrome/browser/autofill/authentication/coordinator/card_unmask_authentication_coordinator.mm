// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/authentication/coordinator/card_unmask_authentication_coordinator.h"

#import "components/autofill/core/browser/ui/payments/card_unmask_prompt_controller.h"
#import "ios/chrome/browser/autofill/authentication/coordinator/card_unmask_authentication_selection_coordinator.h"
#import "ios/chrome/browser/autofill/authentication/coordinator/otp_input_dialog_coordinator.h"
#import "ios/chrome/browser/autofill/ui_bundled/card_unmask_prompt_view_bridge.h"
#import "ios/chrome/browser/autofill/ui_bundled/chrome_autofill_client_ios.h"
#import "ios/chrome/browser/autofill/ui_bundled/ios_chrome_payments_autofill_client.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/autofill_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/web/public/web_state.h"

@interface CardUnmaskAuthenticationCoordinator () <
    UIAdaptivePresentationControllerDelegate>
@end

@implementation CardUnmaskAuthenticationCoordinator {
  // This coordinator will present sub-coordinators in a UINavigationController.
  UINavigationController* _navigationController;

  // This sub-coordinator is used to prompt the user to select a particular
  // authentication method.
  CardUnmaskAuthenticationSelectionCoordinator* _selectionCoordinator;

  // This sub-coordinator is used to prompt the user to type in the OTP value
  // received via text message for the card verification purposes.
  OtpInputDialogCoordinator* _otpInputCoordinator;

  // This view bridge is used to prompt the user to type in the CVC value for
  // the card verification purpose.
  std::unique_ptr<autofill::CardUnmaskPromptViewBridge> _cvcInputViewBridge;

  __weak id<AutofillCommands> _autofillHandler;

  std::unique_ptr<web::WebState::ScopedWebContentCoverer> _webContentCoverer;
}

- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser {
  self = [super initWithBaseViewController:viewController browser:browser];
  if (self) {
    _autofillHandler =
        HandlerForProtocol(browser->GetCommandDispatcher(), AutofillCommands);
  }
  return self;
}

- (void)continueWithOtpAuth {
  _otpInputCoordinator = [[OtpInputDialogCoordinator alloc]
      initWithBaseNavigationController:_navigationController
                               browser:self.browser];
  [_otpInputCoordinator start];
}

// TODO(crbug.com/333925306): Create a CVC input coordinator/mediator out of the
// legacy CardUnmaskPromptViewBridge and move this function there.
- (void)continueWithCvcAuth {
  auto* client = autofill::AutofillClientIOS::FromWebState(
      self.browser->GetWebStateList()->GetActiveWebState());
  CHECK(client);
  auto* paymentsClient = client->GetPaymentsAutofillClient();
  CHECK(paymentsClient);

  autofill::CardUnmaskPromptController* cvcInputModelController =
      paymentsClient->GetCardUnmaskPromptModel();
  _cvcInputViewBridge = std::make_unique<autofill::CardUnmaskPromptViewBridge>(
      cvcInputModelController, _navigationController,
      &client->GetPersonalDataManager(), _autofillHandler);

  __weak __typeof__(self) weakSelf = self;
  cvcInputModelController->ShowPrompt(
      base::BindOnce(^autofill::CardUnmaskPromptView*() {
        return [weakSelf cardUnmaskPromptView];
      }));
}

#pragma mark - ChromeCoordinator

- (void)start {
  _navigationController = [[UINavigationController alloc] init];
  _navigationController.modalPresentationStyle = UIModalPresentationPageSheet;
  if (self.shouldStartWithCvcAuth) {
    [self continueWithCvcAuth];
  } else {
    _selectionCoordinator =
        [[CardUnmaskAuthenticationSelectionCoordinator alloc]
            initWithBaseNavigationController:_navigationController
                                     browser:self.browser];
    [_selectionCoordinator start];
  }
  // This will call DidCoverWebContent(), and automatically call
  // DidRevealWebContent() when the coordinator is deallocated.
  _webContentCoverer = std::make_unique<web::WebState::ScopedWebContentCoverer>(
      self.browser->GetWebStateList()->GetActiveWebState());

  // Wait for any in-flight transition (such as the Autofill progress dialog
  // dismissing) before presenting, while keeping mediator/bridge setup
  // synchronous so `-stop` before presentation still notifies the model.
  __weak __typeof(self) weakSelf = self;
  ExecuteWhenTransitionsComplete(
      ^{
        [weakSelf presentNavigationController];
      },
      self.baseViewController);
}

- (void)stop {
  UINavigationController* navigationController = _navigationController;
  _navigationController = nil;
  if (navigationController.presentingViewController) {
    ExecuteWhenTransitionsComplete(
        ^{
          [navigationController.presentingViewController
              dismissViewControllerAnimated:YES
                                 completion:nil];
        },
        self.baseViewController);
  }

  // Explicitly reset the coverer to reveal the web content immediately.
  _webContentCoverer.reset();

  [_selectionCoordinator stop];
  _selectionCoordinator = nil;
  [_otpInputCoordinator stop];
  _otpInputCoordinator = nil;
  _cvcInputViewBridge.reset();
}

#pragma mark - UIAdaptivePresentationControllerDelegate

- (void)presentationControllerDidDismiss:
    (UIPresentationController*)presentationController {
  // Explicitly reset the coverer to reveal the web content immediately.
  _webContentCoverer.reset();

  [_autofillHandler dismissCardUnmaskAuthentication];
}

#pragma mark - Private

- (void)presentNavigationController {
  if (!_navigationController) {
    return;
  }
  [self.baseViewController presentViewController:_navigationController
                                        animated:YES
                                      completion:nil];
  _navigationController.presentationController.delegate = self;
}

// TODO(crbug.com/334652807): Change this to have the model controller take a
// WeakPtr.
- (autofill::CardUnmaskPromptView*)cardUnmaskPromptView {
  return _cvcInputViewBridge.get();
}

@end
