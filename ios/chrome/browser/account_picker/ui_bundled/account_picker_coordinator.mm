// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/account_picker/ui_bundled/account_picker_coordinator.h"

#import "base/apple/foundation_util.h"
#import "base/feature_list.h"
#import "base/metrics/user_metrics.h"
#import "base/strings/sys_string_conversions.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/signin/public/base/signin_switches.h"
#import "google_apis/gaia/gaia_id.h"
#import "ios/chrome/browser/account_picker/ui_bundled/account_picker_configuration.h"
#import "ios/chrome/browser/account_picker/ui_bundled/account_picker_confirmation/account_picker_confirmation_screen_coordinator.h"
#import "ios/chrome/browser/account_picker/ui_bundled/account_picker_confirmation/account_picker_confirmation_screen_coordinator_delegate.h"
#import "ios/chrome/browser/account_picker/ui_bundled/account_picker_coordinator_delegate.h"
#import "ios/chrome/browser/account_picker/ui_bundled/account_picker_layout_delegate.h"
#import "ios/chrome/browser/account_picker/ui_bundled/account_picker_logger.h"
#import "ios/chrome/browser/account_picker/ui_bundled/account_picker_mediator.h"
#import "ios/chrome/browser/account_picker/ui_bundled/account_picker_mediator_delegate.h"
#import "ios/chrome/browser/account_picker/ui_bundled/account_picker_screen/account_picker_screen_constants.h"
#import "ios/chrome/browser/account_picker/ui_bundled/account_picker_screen/account_picker_screen_navigation_controller.h"
#import "ios/chrome/browser/account_picker/ui_bundled/account_picker_screen/account_picker_screen_presentation_controller.h"
#import "ios/chrome/browser/account_picker/ui_bundled/account_picker_screen/account_picker_screen_slide_transition_animator.h"
#import "ios/chrome/browser/account_picker/ui_bundled/account_picker_selection/account_picker_selection_screen_coordinator.h"
#import "ios/chrome/browser/authentication/signin/reauth/coordinator/signin_reauth_coordinator.h"
#import "ios/chrome/browser/authentication/ui_bundled/continuation.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_coordinator.h"
#import "ios/chrome/browser/shared/coordinator/alert/alert_coordinator.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/elements/self_sizing_form_sheet_navigation_controller.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/chrome_account_manager_service.h"
#import "ios/chrome/browser/signin/model/chrome_account_manager_service_factory.h"
#import "ios/chrome/browser/signin/model/constants.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/system_identity.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"

@interface AccountPickerCoordinator () <
    AccountPickerConfirmationScreenCoordinatorDelegate,
    AccountPickerLayoutDelegate,
    AccountPickerMediatorDelegate,
    AccountPickerScreenPresentationControllerDelegate,
    AccountPickerSelectionScreenCoordinatorDelegate,
    SigninReauthCoordinatorDelegate,
    UIAdaptivePresentationControllerDelegate,
    UINavigationControllerDelegate,
    UIViewControllerTransitioningDelegate>

// YES if the an add account operation is in progress.
@property(nonatomic, assign) BOOL openAddAccountOperationInProgress;

@end

@implementation AccountPickerCoordinator {
  SigninCoordinator* _addAccountSigninCoordinator;
  // Coordinator to show a reauth screen.
  SigninReauthCoordinator* _reauthCoordinator;
  signin_metrics::AccessPoint _accessPoint;

  // Navigation controller for the account picker.
  UINavigationController* _navigationController;

  // Coordinator for the first screen.
  AccountPickerConfirmationScreenCoordinator*
      _accountPickerConfirmationScreenCoordinator;
  // Coordinator to select another identity.
  AccountPickerSelectionScreenCoordinator*
      _accountPickerSelectionScreenCoordinator;

  // The configuration for the account picker.
  AccountPickerConfiguration* _configuration;

  // The mediator of this coordinator.
  AccountPickerMediator* _mediator;

  // Whether the identity button has been hidden.
  BOOL _identityButtonHidden;

  // Whether the sheet was dismissed interactively by the user.
  BOOL _dismissedByUser;
}

#pragma mark - Public

- (instancetype)
    initWithBaseViewController:(UIViewController*)baseViewController
                       browser:(Browser*)browser
                 configuration:(AccountPickerConfiguration*)configuration
                   accessPoint:(signin_metrics::AccessPoint)accessPoint {
  self = [super initWithBaseViewController:baseViewController browser:browser];
  if (self) {
    CHECK_EQ(browser->type(), Browser::Type::kRegular);
    _accessPoint = accessPoint;
    _configuration = configuration;
    _mediator = [[AccountPickerMediator alloc]
        initWithAuthenticationService:AuthenticationServiceFactory::
                                          GetForProfile(self.profile)];
    _mediator.delegate = self;
  }
  return self;
}

- (void)dealloc {
  CHECK(!_mediator);
}

- (void)stopAnimated:(BOOL)animated {
  const BOOL dismissedByUser = _dismissedByUser;
  UINavigationController* navigationController = _navigationController;
  UIViewController* presentingViewController =
      navigationController.presentingViewController;
  if (presentingViewController) {
    __weak __typeof(self) weakSelf = self;
    [presentingViewController
        dismissViewControllerAnimated:animated
                           completion:^{
                             [weakSelf.delegate
                                 accountPickerCoordinatorDidStop:weakSelf];
                           }];
  }
  navigationController.delegate = nil;
  if (IsConsistencySigninFormSheetSwipeToDismissAllowed()) {
    navigationController.presentationController.delegate = nil;
  } else if (!IsConsistencySigninFormSheetEnabled()) {
    navigationController.transitioningDelegate = nil;
  }
  _navigationController = nil;
  _dismissedByUser = NO;
  _mediator.delegate = nil;
  [_mediator disconnect];
  _mediator = nil;
  [self stopChildrenCoordinators];
  [super stop];
  // Notify the delegate only after teardown completes and `_dismissedByUser`
  // has been reset, because the delegate may synchronously re-enter
  // `-stopAnimated:` or deallocate `self` (which asserts `CHECK(!_mediator)`
  // in `-dealloc`).
  if (!presentingViewController && dismissedByUser) {
    [self.delegate accountPickerCoordinatorDidStop:self];
  }
}

#pragma mark - AccountPickerConsumer

- (void)startValidationSpinner {
  [_accountPickerConfirmationScreenCoordinator startValidationSpinner];
}

- (void)stopValidationSpinner {
  [_accountPickerConfirmationScreenCoordinator stopValidationSpinner];
}

- (void)setIdentityButtonHidden:(BOOL)hidden animated:(BOOL)animated {
  [_accountPickerConfirmationScreenCoordinator
      setIdentityButtonHidden:hidden
                     animated:animated];
  _identityButtonHidden = hidden;
}

#pragma mark - ChromeCoordinator

- (void)start {
  const BOOL isFormSheetEnabled = IsConsistencySigninFormSheetEnabled();
  // Create AccountPickerConfirmationScreenCoordinator.
  _accountPickerConfirmationScreenCoordinator =
      [[AccountPickerConfirmationScreenCoordinator alloc]
          initWithBaseViewController:_navigationController
                             browser:self.browser
                       configuration:_configuration];
  _accountPickerConfirmationScreenCoordinator.delegate = self;
  if (!isFormSheetEnabled) {
    _accountPickerConfirmationScreenCoordinator.layoutDelegate = self;
  }
  _accountPickerConfirmationScreenCoordinator.childViewController =
      self.accountConfirmationChildViewController;
  [_accountPickerConfirmationScreenCoordinator start];

  UIViewController* rootViewController =
      _accountPickerConfirmationScreenCoordinator.viewController;
  UINavigationController* navigationController = nil;
  if (isFormSheetEnabled) {
    SelfSizingFormSheetNavigationController* formSheetNavigationController =
        [[SelfSizingFormSheetNavigationController alloc]
            initWithRootViewController:rootViewController];
    const BOOL allowSwipeToDismiss =
        IsConsistencySigninFormSheetSwipeToDismissAllowed();
    formSheetNavigationController.modalInPresentation = !allowSwipeToDismiss;
    if (allowSwipeToDismiss) {
      formSheetNavigationController.presentationController.delegate = self;
    }
    formSheetNavigationController.view.accessibilityIdentifier =
        kAccountPickerScreenNavigationControllerAccessibilityIdentifier;
    navigationController = formSheetNavigationController;
  } else {
    AccountPickerScreenNavigationController* screenNavigationController =
        [[AccountPickerScreenNavigationController alloc]
            initWithRootViewController:rootViewController];
    screenNavigationController.modalPresentationStyle =
        UIModalPresentationCustom;
    screenNavigationController.transitioningDelegate = self;
    navigationController = screenNavigationController;
  }
  navigationController.delegate = self;
  _navigationController = navigationController;
  // Present the view.
  [self.baseViewController presentViewController:navigationController
                                        animated:YES
                                      completion:nil];
}

- (void)stop {
  [self stopAnimated:NO];
}

#pragma mark - Properties

- (id<SystemIdentity>)selectedIdentity {
  if (_identityButtonHidden) {
    return nil;
  }
  return _accountPickerConfirmationScreenCoordinator.selectedIdentity;
}

- (void)setSelectedIdentity:(id<SystemIdentity>)selectedIdentity {
  _accountPickerConfirmationScreenCoordinator.selectedIdentity =
      selectedIdentity;
}

- (UIViewController*)viewController {
  return _navigationController;
}

#pragma mark - Private

- (void)stopAccountPickerSelectionScreenCoordinator {
  _accountPickerSelectionScreenCoordinator.delegate = nil;
  _accountPickerSelectionScreenCoordinator.layoutDelegate = nil;
  [_accountPickerSelectionScreenCoordinator stop];
  _accountPickerSelectionScreenCoordinator = nil;
}

- (void)stopAccountPickerConfirmationScreenCoordinator {
  _accountPickerConfirmationScreenCoordinator.delegate = nil;
  _accountPickerConfirmationScreenCoordinator.layoutDelegate = nil;
  [_accountPickerConfirmationScreenCoordinator stop];
  _accountPickerConfirmationScreenCoordinator = nil;
}

- (void)stopChildrenCoordinators {
  [self stopAccountPickerSelectionScreenCoordinator];
  [self stopAccountPickerConfirmationScreenCoordinator];
  [self stopAddAccountSigninCoordinator];
  [self stopReauthCoordinator];
}

- (void)stopAddAccountSigninCoordinator {
  [_addAccountSigninCoordinator stop];
  _addAccountSigninCoordinator = nil;
}

// Called on completion of the AddAccountSigninCoordinator view.
- (void)addAccountCompletionWithCoordinator:(SigninCoordinator*)coordinator
                                   identity:(id<SystemIdentity>)identity {
  CHECK_EQ(_addAccountSigninCoordinator, coordinator);
  self.openAddAccountOperationInProgress = NO;
  if (!identity) {
    return;
  }
  _accountPickerConfirmationScreenCoordinator.selectedIdentity = identity;
  [self.logger logAccountPickerAddAccountCompleted];
}

// Starts the validation flow.
- (void)startValidation {
  if (self.selectedIdentity && !self.selectedIdentity.hasValidAuth) {
    [self startReauthFlowWithIdentity:self.selectedIdentity];
    return;
  }
  [self.delegate
      accountPickerCoordinator:self
             didSelectIdentity:self.selectedIdentity
                  askEveryTime:_accountPickerConfirmationScreenCoordinator
                                   .askEveryTime];
}

- (void)startReauthFlowWithIdentity:(id<SystemIdentity>)identity {
  CoreAccountInfo account;
  account.gaia = identity.gaiaId;
  account.email = base::SysNSStringToUTF8(identity.userEmail);
  if (_reauthCoordinator.viewWillPersist) {
    // In case of double tap, let the first reauth proceed.
    return;
  }
  [self stopReauthCoordinator];
  _reauthCoordinator = [[SigninReauthCoordinator alloc]
      initWithBaseViewController:_navigationController
                         browser:self.browser
                         account:account
               signinAccessPoint:_accessPoint];
  _reauthCoordinator.delegate = self;
  [_reauthCoordinator start];
}

- (void)stopReauthCoordinator {
  _reauthCoordinator.delegate = nil;
  [_reauthCoordinator stop];
  _reauthCoordinator = nil;
}

#pragma mark - SigninReauthCoordinatorDelegate

- (void)reauthFinishedWithResult:(ReauthResult)result
                          gaiaID:(const GaiaId*)gaiaID {
  [self stopReauthCoordinator];
  if (result == ReauthResult::kSuccess) {
    ChromeAccountManagerService* accountManagerService =
        ChromeAccountManagerServiceFactory::GetForProfile(self.profile);
    BOOL identityValid =
        accountManagerService->IsValidIdentity(self.selectedIdentity.gaiaId);
    BOOL identityEqual = self.selectedIdentity.gaiaId == *gaiaID;
    if (identityValid && identityEqual) {
      [self.delegate
          accountPickerCoordinator:self
                 didSelectIdentity:self.selectedIdentity
                      askEveryTime:_accountPickerConfirmationScreenCoordinator
                                       .askEveryTime];
    }
  } else {
    [self stopValidationSpinner];
  }
}

#pragma mark - AccountPickerLayoutDelegate

- (AccountPickerSheetDisplayStyle)displayStyle {
  CHECK(!IsConsistencySigninFormSheetEnabled());
  return base::apple::ObjCCastStrict<AccountPickerScreenNavigationController>(
             _navigationController)
      .displayStyle;
}

#pragma mark - UIAdaptivePresentationControllerDelegate

- (void)presentationControllerDidDismiss:
    (UIPresentationController*)presentationController {
  CHECK(IsConsistencySigninFormSheetSwipeToDismissAllowed());
  UINavigationController* navigationController = _navigationController;
  navigationController.delegate = nil;
  navigationController.presentationController.delegate = nil;
  _navigationController = nil;
  _dismissedByUser = YES;
  [self.delegate accountPickerCoordinatorWantsToBeStopped:self];
}

#pragma mark - UINavigationControllerDelegate

- (id<UIViewControllerAnimatedTransitioning>)
               navigationController:
                   (UINavigationController*)navigationController
    animationControllerForOperation:(UINavigationControllerOperation)operation
                 fromViewController:(UIViewController*)fromVC
                   toViewController:(UIViewController*)toVC {
  if (IsConsistencySigninFormSheetEnabled()) {
    return nil;
  }
  AccountPickerScreenNavigationController* screenNavigationController =
      base::apple::ObjCCastStrict<AccountPickerScreenNavigationController>(
          _navigationController);
  switch (operation) {
    case UINavigationControllerOperationNone:
      return nil;
    case UINavigationControllerOperationPush:
      return [[AccountPickerScreenSlideTransitionAnimator alloc]
             initWithAnimation:kAccountPickerScreenSlideAnimationPushing
          navigationController:screenNavigationController];
    case UINavigationControllerOperationPop:
      return [[AccountPickerScreenSlideTransitionAnimator alloc]
             initWithAnimation:kAccountPickerScreenSlideAnimationPopping
          navigationController:screenNavigationController];
  }
}

- (id<UIViewControllerInteractiveTransitioning>)
                           navigationController:
                               (UINavigationController*)navigationController
    interactionControllerForAnimationController:
        (id<UIViewControllerAnimatedTransitioning>)animationController {
  if (IsConsistencySigninFormSheetEnabled()) {
    return nil;
  }
  return base::apple::ObjCCastStrict<AccountPickerScreenNavigationController>(
             _navigationController)
      .interactionTransition;
}

- (void)navigationController:(UINavigationController*)navigationController
      willShowViewController:(UIViewController*)viewController
                    animated:(BOOL)animated {
  CHECK_EQ(navigationController, _navigationController);
  if (!IsConsistencySigninFormSheetEnabled()) {
    return;
  }
  [base::apple::ObjCCastStrict<SelfSizingFormSheetNavigationController>(
      navigationController) willShowViewControllerAnimated:animated];
}

- (void)navigationController:(UINavigationController*)navigationController
       didShowViewController:(UIViewController*)viewController
                    animated:(BOOL)animated {
  CHECK_EQ(navigationController, _navigationController)
      << base::SysNSStringToUTF8([self description]);
  CHECK_GT(navigationController.viewControllers.count, 0U)
      << base::SysNSStringToUTF8([self description]);
  CHECK_EQ(navigationController.viewControllers[0],
           _accountPickerConfirmationScreenCoordinator.viewController)
      << base::SysNSStringToUTF8([self description]);
  if (_navigationController.viewControllers.count == 1 &&
      _accountPickerSelectionScreenCoordinator) {
    // AccountChooserCoordinator has been removed by "Back" button.
    [self stopAccountPickerSelectionScreenCoordinator];
    [self.logger logAccountPickerSelectionScreenClosed];
  }
}

#pragma mark - AccountPickerSelectionScreenCoordinatorDelegate

- (void)accountPickerSelectionScreenCoordinatorIdentitySelected:
    (AccountPickerSelectionScreenCoordinator*)coordinator {
  if (_accountPickerSelectionScreenCoordinator.selectedIdentity !=
      _accountPickerConfirmationScreenCoordinator.selectedIdentity) {
    [self.logger logAccountPickerNewIdentitySelected];
  }
  _accountPickerConfirmationScreenCoordinator.selectedIdentity =
      _accountPickerSelectionScreenCoordinator.selectedIdentity;
  [self stopAccountPickerSelectionScreenCoordinator];
  [_navigationController popViewControllerAnimated:YES];
}

- (void)accountPickerSelectionScreenCoordinatorWantsToBeStopped:
    (AccountPickerSelectionScreenCoordinator*)coordinator {
  CHECK_EQ(coordinator, _accountPickerSelectionScreenCoordinator);
  [self.delegate accountPickerCoordinatorWantsToBeStopped:self];
}

#pragma mark - AccountPickerConfirmationScreenCoordinatorDelegate

- (void)accountPickerConfirmationScreenCoordinatorWantsToBeStopped:
    (AccountPickerConfirmationScreenCoordinator*)coordinator {
  CHECK_EQ(coordinator, _accountPickerConfirmationScreenCoordinator);
  [self.delegate accountPickerCoordinatorWantsToBeStopped:self];
}

- (void)
    accountPickerConfirmationScreenCoordinatorOpenAccountPickerSelectionScreen:
        (AccountPickerConfirmationScreenCoordinator*)coordinator {
  if (_accountPickerSelectionScreenCoordinator) {
    // If the user taps the identity button several times in the confirmation
    // screen before the transition to the selection screen, this method might
    // be invoked more than once. Hence an early return if the selection screen
    // coordinator has already been created.
    return;
  }

  _accountPickerSelectionScreenCoordinator =
      [[AccountPickerSelectionScreenCoordinator alloc]
          initWithBaseViewController:_navigationController
                             browser:self.browser
                    selectedIdentity:_accountPickerConfirmationScreenCoordinator
                                         .selectedIdentity
                         accessPoint:_accessPoint];
  _accountPickerSelectionScreenCoordinator.delegate = self;
  if (!IsConsistencySigninFormSheetEnabled()) {
    _accountPickerSelectionScreenCoordinator.layoutDelegate = self;
  }
  [_accountPickerSelectionScreenCoordinator start];
  [_navigationController
      pushViewController:_accountPickerSelectionScreenCoordinator.viewController
                animated:YES];
  [self.logger logAccountPickerSelectionScreenOpened];
}

- (void)accountPickerConfirmationScreenCoordinatorSubmit:
    (AccountPickerConfirmationScreenCoordinator*)coordinator {
  [self startValidation];
}

#pragma mark - UIViewControllerTransitioningDelegate

- (UIPresentationController*)
    presentationControllerForPresentedViewController:
        (UIViewController*)presentedViewController
                            presentingViewController:
                                (UIViewController*)presentingViewController
                                sourceViewController:(UIViewController*)source {
  CHECK(!IsConsistencySigninFormSheetEnabled());
  CHECK_EQ(_navigationController, presentedViewController)
      << base::SysNSStringToUTF8([self description]);
  AccountPickerScreenNavigationController* screenNavigationController =
      base::apple::ObjCCastStrict<AccountPickerScreenNavigationController>(
          _navigationController);
  AccountPickerScreenPresentationController* controller =
      [[AccountPickerScreenPresentationController alloc]
          initWithAccountPickerScreenNavigationController:
              screenNavigationController
                                 presentingViewController:
                                     presentingViewController];
  controller.actionDelegate = self;
  return controller;
}

#pragma mark - AccountPickerScreenPresentationControllerDelegate

- (void)accountPickerScreenPresentationControllerBackgroundTapped:
    (AccountPickerScreenPresentationController*)controller {
  if (_configuration.dismissOnBackgroundTap) {
    [self.delegate accountPickerCoordinatorWantsToBeStopped:self];
  }
}

#pragma mark - AccountPickerMediatorDelegate

- (void)accountPickerMediatorWantsToBeStopped:(AccountPickerMediator*)mediator {
  CHECK_EQ(mediator, _mediator);
  [self.delegate accountPickerCoordinatorWantsToBeStopped:self];
}

#pragma mark - NSObject

- (NSString*)description {
  return [NSString
      stringWithFormat:@"<%@: %p, accountPickerConfirmationScreenCoordinator: "
                       @"%p, accountPickerSelectionScreenCoordinator %p>",
                       self.class.description, self,
                       _accountPickerConfirmationScreenCoordinator,
                       _accountPickerSelectionScreenCoordinator];
}

@end
