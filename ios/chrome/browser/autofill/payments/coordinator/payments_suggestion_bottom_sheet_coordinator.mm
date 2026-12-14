// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/payments/coordinator/payments_suggestion_bottom_sheet_coordinator.h"

#import "base/functional/callback_helpers.h"
#import "base/memory/raw_ptr.h"
#import "components/autofill/ios/form_util/form_activity_params.h"
#import "ios/chrome/browser/autofill/model/personal_data_manager_factory.h"
#import "ios/chrome/browser/autofill/payments/coordinator/credit_card_suggestion_bottom_sheet_mediator.h"
#import "ios/chrome/browser/autofill/payments/coordinator/payments_suggestion_bottom_sheet_exit_reason.h"
#import "ios/chrome/browser/autofill/payments/ui/credit_card_suggestion_bottom_sheet_view_controller.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/utils/web_state_keyboard_util.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/autofill_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/web/public/web_state.h"

using PaymentsSuggestionBottomSheetExitReason::kCouldNotPresent;
using PaymentsSuggestionBottomSheetExitReason::kDismissal;
using PaymentsSuggestionBottomSheetExitReason::kNavigationOrTabChange;
using PaymentsSuggestionBottomSheetExitReason::kShowPaymentDetails;
using PaymentsSuggestionBottomSheetExitReason::kShowPaymentMethods;
using PaymentsSuggestionBottomSheetExitReason::kUsePaymentsSuggestion;

@interface PaymentsSuggestionBottomSheetCoordinator () <
    CreditCardSuggestionBottomSheetMediatorDelegate> {
  // Information regarding the triggering form for this bottom sheet.
  autofill::FormActivityParams _params;

  // Currently in the process of dismissing the bottom sheet.
  bool _dismissing;
}

// This mediator is used to fetch data related to the bottom sheet.
@property(nonatomic, strong) CreditCardSuggestionBottomSheetMediator* mediator;

// This view controller is used to display the bottom sheet.
@property(nonatomic, strong)
    CreditCardSuggestionBottomSheetViewController* viewController;

// Handler for Autofill Commands.
@property(nonatomic, readonly) id<AutofillCommands> autofillHandler;

@end

@implementation PaymentsSuggestionBottomSheetCoordinator {
  // Used to find the CreditCard object and use it to open the credit card
  // details view.
  raw_ptr<autofill::PersonalDataManager> _personalDataManager;
}

- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser
                                    params:(const autofill::FormActivityParams&)
                                               params {
  self = [super initWithBaseViewController:viewController browser:browser];
  if (self) {
    _params = params;
    _dismissing = NO;

    _personalDataManager = autofill::PersonalDataManagerFactory::GetForProfile(
        browser->GetProfile());
  }
  return self;
}

#pragma mark - ChromeCoordinator

- (void)start {
  WebStateList* webStateList = self.browser->GetWebStateList();
  self.mediator = [[CreditCardSuggestionBottomSheetMediator alloc]
      initWithWebStateList:webStateList
                    params:_params
       personalDataManager:_personalDataManager];
  const GURL& URL = webStateList->GetActiveWebState()->GetLastCommittedURL();
  self.viewController = [[CreditCardSuggestionBottomSheetViewController alloc]
      initWithHandler:self
                  URL:URL];
  self.mediator.consumer = self.viewController;
  self.mediator.delegate = self;
  self.viewController.delegate = self.mediator;

  // This is a fallback since the code enabling the bottom sheet happens earlier
  // than the code which retrieves credit card suggestions for the bottom sheet
  // and other operations which may modify the list of available credit cards
  // can happen between these two operations.
  if (!self.mediator.hasCreditCards) {
    [self.mediator refocus];
    [self.mediator disconnect];
    return;
  }

  self.viewController.parentViewControllerHeight =
      self.baseViewController.view.frame.size.height;
  __weak __typeof(self) weakSelf = self;
  [self.baseViewController presentViewController:self.viewController
                                        animated:YES
                                      completion:^{
                                        [weakSelf setInitialVoiceOverFocus];
                                      }];

  // Dismiss right away if the presentation failed to avoid having a zombie
  // coordinator. This is the best proxy we have to know whether the view
  // controller for the bottom sheet could really be presented as the completion
  // block is only called when presentation really happens, and we can't get any
  // error message or signal. Based on what we could test, we know that
  // presentingViewController is only set if the view controller can be
  // presented, where it is left to nil if the presentation is rejected for
  // various reasons (having another view controller already presented is one of
  // them). One should not think they can know all the reasons why the
  // presentation fails.
  //
  // Keep this line at the end of -start because the
  // delegate will likely -stop the coordinator when closing suggestions, so the
  // coordinator should be in the most up to date state where it can be safely
  // stopped.
  if (!self.viewController.presentingViewController) {
    [self.mediator logExitReason:kCouldNotPresent];
    [self.autofillHandler dismissPaymentsBottomSheet];
  }
}

- (void)stop {
  [super stop];
  [self.viewController dismissViewControllerAnimated:NO completion:nil];
  self.viewController = nil;
  [self.mediator disconnect];
  self.mediator = nil;
  _personalDataManager = nullptr;
}

#pragma mark - CreditCardSuggestionBottomSheetMediatorDelegate

- (void)creditCardSuggestionBottomSheetMediatorDidRequestDismissal:
    (CreditCardSuggestionBottomSheetMediator*)mediator {
  // This dismissal is only requested when the observed WebState undergoes
  // cross-document navigation, tab switching, or destruction, so
  // `kNavigationOrTabChange` is the only applicable exit reason.
  [self tearDownWithExitReason:kNavigationOrTabChange];
}

#pragma mark - CreditCardSuggestionBottomSheetHandler

- (void)displayPaymentMethods {
  _dismissing = YES;
  [self.mediator logExitReason:kShowPaymentMethods];
  __weak __typeof(self) weakSelf = self;
  [self.baseViewController.presentedViewController
      dismissViewControllerAnimated:NO
                         completion:^{
                           [weakSelf.settingsHandler showCreditCardSettings];
                           [weakSelf
                                   .autofillHandler dismissPaymentsBottomSheet];
                         }];
}

- (void)displayPaymentDetailsForCreditCardIdentifier:
    (NSString*)creditCardIdentifier {
  _dismissing = YES;
  std::optional<autofill::CreditCard> creditCard =
      [self.mediator creditCardForIdentifier:creditCardIdentifier];
  if (creditCard) {
    [self.mediator logExitReason:kShowPaymentDetails];

    __weak __typeof(self) weakSelf = self;
    auto callback = base::BindOnce(
        [](__weak __typeof(self) weak_self, autofill::CreditCard credit_card) {
          [weak_self.settingsHandler showCreditCardDetails:credit_card
                                                inEditMode:NO];
          [weak_self.autofillHandler dismissPaymentsBottomSheet];
        },
        weakSelf, std::move(*creditCard));
    [self.baseViewController.presentedViewController
        dismissViewControllerAnimated:NO
                           completion:base::CallbackToBlock(
                                          std::move(callback))];
  }
}

- (void)primaryButtonTappedForCard:(CreditCardData*)creditCardData
                           atIndex:(NSInteger)index {
  if (_dismissing) {
    // Do not handle an action if the view controller is already being
    // dismissed. Only one action is allowed on the sheet.
    return;
  }
  // Disable user interactions on the root view of the view controller so any
  // further user action isn't allowed. Only one action is allowed on the sheet.
  self.viewController.view.userInteractionEnabled = NO;

  _dismissing = YES;
  [self.mediator logExitReason:kUsePaymentsSuggestion];
  __weak __typeof(self) weakSelf = self;
  [self.viewController
      dismissViewControllerAnimated:YES
                         completion:^{
                           // Dismiss the soft keyboard when done with the
                           // animation so it doesn't flicker.
                           [weakSelf dismissSoftKeyboard];
                           [weakSelf didSelectCreditCard:creditCardData
                                                 atIndex:index];
                           [weakSelf
                                   .autofillHandler dismissPaymentsBottomSheet];
                         }];
}

- (void)secondaryButtonTapped {
  // "Use Keyboard" button, which dismisses the bottom sheet.
  [self.viewController dismissViewControllerAnimated:YES completion:NULL];
}

- (void)viewDidDisappear {
  [self tearDownWithExitReason:kDismissal];
}

#pragma mark - Private

// Records `exitReason`, tears down the mediator and dismisses the bottom sheet.
// Guarded by `_dismissing` so that a sheet that is already on its way out (for
// example because a navigation commits while the dismissal animation is still
// running) doesn't record a second exit reason.
- (void)tearDownWithExitReason:
    (PaymentsSuggestionBottomSheetExitReason)exitReason {
  if (_dismissing || !self.mediator) {
    return;
  }

  _dismissing = YES;
  [self.mediator logExitReason:exitReason];
  [self.mediator disconnect];
  [self.autofillHandler dismissPaymentsBottomSheet];
}

- (void)didSelectCreditCard:(CreditCardData*)creditCardData
                    atIndex:(NSInteger)index {
  // Send a notification to fill the credit card related fields.
  [self.mediator didSelectCreditCard:creditCardData atIndex:index];
  [self.mediator disconnect];
}

- (void)setInitialVoiceOverFocus {
  UIAccessibilityPostNotification(UIAccessibilityScreenChangedNotification,
                                  self.viewController.image);
}

// Dismisses the soft keyboard. Make sure to only call this when there is an
// active webstate.
- (void)dismissSoftKeyboard {
  web::WebState* activeWebState =
      self.browser->GetWebStateList()->GetActiveWebState();
  CHECK(activeWebState);
  DismissKeyboardForWebState(activeWebState);
}

// Returns the AutofillCommands handler.
- (id<AutofillCommands>)autofillHandler {
  return HandlerForProtocol(self.browser->GetCommandDispatcher(),
                            AutofillCommands);
}

@end
