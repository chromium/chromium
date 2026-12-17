// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/manual_fill/coordinator/expanded_manual_fill_coordinator.h"

#import <string>
#import <utility>

#import "base/feature_list.h"
#import "base/metrics/user_metrics.h"
#import "base/notreached.h"
#import "ios/chrome/browser/autofill/manual_fill/coordinator/address_coordinator.h"
#import "ios/chrome/browser/autofill/manual_fill/coordinator/card_coordinator.h"
#import "ios/chrome/browser/autofill/manual_fill/coordinator/fallback_coordinator.h"
#import "ios/chrome/browser/autofill/manual_fill/coordinator/manual_fill_password_coordinator.h"
#import "ios/chrome/browser/autofill/manual_fill/model/manual_fill_injection_handler.h"
#import "ios/chrome/browser/autofill/manual_fill/public/manual_fill_constants.h"
#import "ios/chrome/browser/autofill/manual_fill/ui/expanded_manual_fill_view_controller.h"
#import "ios/chrome/browser/favicon/model/favicon_loader.h"
#import "ios/chrome/browser/favicon/model/ios_chrome_favicon_loader_factory.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/public/provider/chrome/browser/keyboard/keyboard_api.h"
#import "ios/web/public/web_state.h"
#import "url/origin.h"

using manual_fill::ManualFillDataType;

@interface ExpandedManualFillCoordinator () <
    ExpandedManualFillViewControllerDelegate,
    ManualFillPasswordCoordinatorConsumer>

// Main view controller for this coordinator.
@property(nonatomic, strong)
    ExpandedManualFillViewController* expandedManualFillViewController;

@end

@implementation ExpandedManualFillCoordinator {
  // Focused field data type to present in the expanded manual fill view.
  ManualFillDataType _focusedFieldDataType;

  // Stores the selected segment's data type.
  ManualFillDataType _selectedSegmentDataType;

  // Used to show the manual fill passwords menu.
  ManualFillPasswordCoordinator* _manualFillPasswordCoordinator;

  // The coordinator whose view is currently shown as the expanded view
  // controller's child, if any.
  FallbackCoordinator* _displayedCoordinator;

  // Button used to anchor the popover presentation.
  __weak UIButton* _sourceButton;
}

- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser
                               forDataType:(ManualFillDataType)dataType
                      focusedFieldDataType:
                          (ManualFillDataType)focusedFieldDataType {
  self = [super initWithBaseViewController:viewController browser:browser];
  if (self) {
    _selectedSegmentDataType = dataType;
    _focusedFieldDataType = focusedFieldDataType;
  }
  return self;
}

- (void)start {
  self.expandedManualFillViewController =
      [[ExpandedManualFillViewController alloc]
          initWithDelegate:self
               forDataType:_selectedSegmentDataType];

  [self showManualFillingOptionsForDataType:_selectedSegmentDataType];
}

- (void)stop {
  [super stop];

  // Dismiss the popover if it was presented.
  if (self.viewController.presentingViewController) {
    [self.viewController dismissViewControllerAnimated:YES completion:nil];
  }

  [self stopChildCoordinators];
  self.expandedManualFillViewController = nil;
}

- (void)presentFromButton:(UIButton*)button {
  self.expandedManualFillViewController.modalPresentationStyle =
      UIModalPresentationPopover;

  // `topFrontWindow` is used in order to present above the keyboard. This way,
  // the popover will be dismissed on keyboard interaction and it won't be
  // covered when the keyboard is near the top of the screen.
  UIWindow* topFrontWindow = ios::provider::GetKeyboardWindow();
  [topFrontWindow.rootViewController presentViewController:self.viewController
                                                  animated:YES
                                                completion:nil];

  _sourceButton = button;
  UIPopoverPresentationController* popoverPresentationController =
      self.viewController.popoverPresentationController;
  if (topFrontWindow && button.window &&
      CGRectIsNull([button convertRect:button.bounds
                     toCoordinateSpace:topFrontWindow])) {
    // When `topFrontWindow` belongs to a separate screen coordinate space from
    // `button.window` (e.g., `_UIKeyboardInputScene` vs the application's
    // `UIWindowScene`), UIKit cannot convert `button.bounds` across windows.
    // Anchor in `topFrontWindow` using `button`'s window coordinates instead.
    popoverPresentationController.sourceView = topFrontWindow;
    popoverPresentationController.sourceRect = [button convertRect:button.bounds
                                                            toView:nil];
  } else {
    popoverPresentationController.sourceView = button;
    popoverPresentationController.sourceRect = button.bounds;
  }
  popoverPresentationController.permittedArrowDirections =
      UIPopoverArrowDirectionUp | UIPopoverArrowDirectionDown;
  popoverPresentationController.delegate = self;
  popoverPresentationController.backgroundColor =
      [UIColor colorNamed:kGroupedPrimaryBackgroundColor];
}

- (UIViewController*)viewController {
  return self.expandedManualFillViewController;
}

#pragma mark - ExpandedManualFillViewControllerDelegate

- (void)expandedManualFillViewController:
            (ExpandedManualFillViewController*)expandedManualFillViewController
                     didPressCloseButton:(UIButton*)closeButton {
  [self.delegate stopExpandedManualFillCoordinator:self];
}

- (void)expandedManualFillViewController:
            (ExpandedManualFillViewController*)expandedManualFillViewController
                  didSelectSegmentOfType:(ManualFillDataType)dataType {
  _selectedSegmentDataType = dataType;
  [self showManualFillingOptionsForDataType:_selectedSegmentDataType];
}

#pragma mark - FallbackCoordinatorDelegate

- (void)fallbackCoordinatorDidDismissPopover:
    (FallbackCoordinator*)fallbackCoordinator {
  // No-op. When presented as an input view, there's no popover view to dismiss.
  // When presented as a popoover, fallback coordinators are subviews of the
  // expanded manual fill view controller and can't dismiss this popup.
}

#pragma mark - FormInputInteractionDelegate

- (void)focusDidChangeWithFillingProduct:
    (autofill::FillingProduct)fillingProduct {
  ManualFillDataType previousFocusedFieldDataType = _focusedFieldDataType;
  _focusedFieldDataType =
      [ManualFillUtil manualFillDataTypeFromFillingProduct:fillingProduct];
  if (previousFocusedFieldDataType == _focusedFieldDataType) {
    return;
  }

  BOOL autofillFormButtonCurrentlyVisible =
      previousFocusedFieldDataType == _selectedSegmentDataType;
  BOOL shouldAutofillFormButtonBeVisible =
      _focusedFieldDataType == _selectedSegmentDataType;
  if (autofillFormButtonCurrentlyVisible != shouldAutofillFormButtonBeVisible) {
    [self showManualFillingOptionsForDataType:_selectedSegmentDataType];
  }
}

#pragma mark - ManualFillPasswordCoordinatorConsumer

- (void)passwordsFetched {
  // If a user has already switched to another menu while the passwords were
  // being fetched, resulting in a different coordinator being displayed here,
  // no need to display the manual fill password coordinator anymore.
  if (_displayedCoordinator) {
    return;
  }

  self.expandedManualFillViewController.childViewController =
      _manualFillPasswordCoordinator.viewController;

  _displayedCoordinator = _manualFillPasswordCoordinator;
}

#pragma mark - UIPopoverPresentationControllerDelegate

- (void)popoverPresentationController:
            (UIPopoverPresentationController*)popoverPresentationController
          willRepositionPopoverToRect:(inout CGRect*)rect
                               inView:(inout UIView**)view {
  if (_sourceButton.window && *view != _sourceButton) {
    *rect = [_sourceButton convertRect:_sourceButton.bounds toView:nil];
  }
}

- (void)popoverPresentationControllerDidDismissPopover:
    (UIPopoverPresentationController*)popoverPresentationController {
  base::RecordAction(base::UserMetricsAction("ManualFallback_ClosePopover"));
  [self.delegate expandedManualFillCoordinatorDidDismissPopover:self];
}

#pragma mark - Private

// Stops and deletes the displayed coordinator and the password coordinator.
- (void)stopChildCoordinators {
  // Explicitly stop and nil out _manualFillPasswordCoordinator so it is cleaned
  // up even if passwordsFetched has not completed yet.
  [_manualFillPasswordCoordinator stop];
  _manualFillPasswordCoordinator = nil;

  // `_displayedCoordinator` may be the password coordinator stopped above;
  // stopping it twice is harmless.
  [_displayedCoordinator stop];
  _displayedCoordinator = nil;
}

// Shows the right manual filling options depending on `dataType`.
- (void)showManualFillingOptionsForDataType:(ManualFillDataType)dataType {
  switch (dataType) {
    case ManualFillDataType::kCredential:
      [self showPasswordManualFillingOptions];
      break;
    case ManualFillDataType::kPaymentMethod:
      [self showPaymentMethodManualFillingOptions];
      break;
    case ManualFillDataType::kAddress:
      [self showAddressManualFillingOptions];
      break;
    case ManualFillDataType::kIdentityDocs:
    case ManualFillDataType::kTravel:
    case ManualFillDataType::kShopping:
      // TODO(crbug.com/583942083): Support Autofill AI categories.
      NOTREACHED();
    case ManualFillDataType::kOther:
      NOTREACHED();
  }
}

// Shows the password manual filling options.
- (void)showPasswordManualFillingOptions {
  [self stopChildCoordinators];

  WebStateList* webStateList = self.browser->GetWebStateList();
  CHECK(webStateList->GetActiveWebState());
  ManualFillInjectionHandler* injectionHandler = self.injectionHandler;
  url::Origin origin = injectionHandler
                           ? [injectionHandler activeWebFrameOrigin]
                           : url::Origin();
  std::string frameID =
      injectionHandler ? [injectionHandler activeWebFrameID] : std::string();

  _manualFillPasswordCoordinator = [[ManualFillPasswordCoordinator alloc]
      initWithBaseViewController:self.baseViewController
                         browser:self.browser
                          origin:std::move(origin)
                         frameID:std::move(frameID)
                injectionHandler:injectionHandler
        invokedOnObfuscatedField:self.invokedOnObfuscatedField
          showAutofillFormButton:(_focusedFieldDataType ==
                                  ManualFillDataType::kCredential)];
  _manualFillPasswordCoordinator.delegate = self.delegate;
  _manualFillPasswordCoordinator.consumer = self;

  // Note: The ManualFillPasswordCoordinator object will become the displayed
  // coordinator in the `passwordsFetched` function,
  // which will be called only once passwords are fetched, to avoid showing a
  // visible flicker where an empty passwords list appears briefly between the
  // previous menu and the final passwords menu, where all available passwords
  // are shown.
}

// Shows the payment method manual filling options.
- (void)showPaymentMethodManualFillingOptions {
  [self stopChildCoordinators];

  CardCoordinator* cardCoordinator = [[CardCoordinator alloc]
      initWithBaseViewController:self.baseViewController
                         browser:self.browser
                injectionHandler:self.injectionHandler
          showAutofillFormButton:(_focusedFieldDataType ==
                                  ManualFillDataType::kPaymentMethod)];
  cardCoordinator.delegate = self.delegate;

  self.expandedManualFillViewController.childViewController =
      cardCoordinator.viewController;

  _displayedCoordinator = cardCoordinator;
}

// Shows the address manual filling options.
- (void)showAddressManualFillingOptions {
  [self stopChildCoordinators];

  AddressCoordinator* addressCoordinator = [[AddressCoordinator alloc]
      initWithBaseViewController:self.baseViewController
                         browser:self.browser
                injectionHandler:self.injectionHandler
          showAutofillFormButton:(_focusedFieldDataType ==
                                  ManualFillDataType::kAddress)];
  addressCoordinator.delegate = self.delegate;

  self.expandedManualFillViewController.childViewController =
      addressCoordinator.viewController;

  _displayedCoordinator = addressCoordinator;
}

@end
