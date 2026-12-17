// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/credential_provider_extension/ui/credential_list_coordinator.h"

#import <AuthenticationServices/AuthenticationServices.h>
#import <UIKit/UIKit.h>

#import "ios/chrome/common/app_group/app_group_constants.h"
#import "ios/chrome/common/credential_provider/constants.h"
#import "ios/chrome/common/ui/confirmation_alert/confirmation_alert_action_handler.h"
#import "ios/chrome/credential_provider_extension/passkey_request_details.h"
#import "ios/chrome/credential_provider_extension/passkey_util.h"
#import "ios/chrome/credential_provider_extension/password_util.h"
#import "ios/chrome/credential_provider_extension/reauthentication_handler.h"
#import "ios/chrome/credential_provider_extension/ui/credential_details_consumer.h"
#import "ios/chrome/credential_provider_extension/ui/credential_details_view_controller.h"
#import "ios/chrome/credential_provider_extension/ui/credential_list_mediator.h"
#import "ios/chrome/credential_provider_extension/ui/credential_list_ui_handler.h"
#import "ios/chrome/credential_provider_extension/ui/credential_list_view_controller.h"
#import "ios/chrome/credential_provider_extension/ui/credential_response_handler.h"
#import "ios/chrome/credential_provider_extension/ui/empty_credentials_view_controller.h"
#import "ios/chrome/credential_provider_extension/ui/feature_flags.h"
#import "ios/chrome/credential_provider_extension/ui/new_password_coordinator.h"

@interface CredentialListCoordinator () <CredentialDetailsConsumerDelegate,
                                         CredentialListUIHandler,
                                         NewPasswordCoordinatorDelegate>

// Base view controller from where `viewController` is presented.
@property(nonatomic, weak) UIViewController* baseViewController;

// The view controller of this coordinator.
@property(nonatomic, strong) UINavigationController* viewController;

// The mediator of this coordinator.
@property(nonatomic, strong) CredentialListMediator* mediator;

// Interface for the persistent credential store.
@property(nonatomic, weak) id<CredentialStore> credentialStore;

// The service identifiers to prioritize in a match is found.
@property(nonatomic, strong)
    NSArray<ASCredentialServiceIdentifier*>* serviceIdentifiers;

// Information about a passkey credential request.
@property(nonatomic, strong) PasskeyRequestDetails* passkeyRequestDetails;

// Coordinator that shows a view for the user to create a new password.
@property(nonatomic, strong) NewPasswordCoordinator* createPasswordCoordinator;

// Interface for `reauthenticationModule`, handling mostly the case when no
// hardware for authentication is available.
@property(nonatomic, weak) ReauthenticationHandler* reauthenticationHandler;

// The handler to use when a credential is selected.
@property(nonatomic, weak) id<CredentialResponseHandler>
    credentialResponseHandler;

@end

@implementation CredentialListCoordinator {
  // Weak reference to the most recently pushed details controller, used to
  // verify the user did not navigate away while reauthenticating.
  __weak CredentialDetailsViewController* _activeDetailsViewController;

  // `YES` while a password text-to-insert reauthentication is in flight.
  BOOL _isReauthenticatingForTextToInsert;
}

- (instancetype)
    initWithBaseViewController:(UIViewController*)baseViewController
               credentialStore:(id<CredentialStore>)credentialStore
            serviceIdentifiers:
                (NSArray<ASCredentialServiceIdentifier*>*)serviceIdentifiers
       reauthenticationHandler:(ReauthenticationHandler*)reauthenticationHandler
     credentialResponseHandler:
         (id<CredentialResponseHandler>)credentialResponseHandler {
  self = [super init];
  if (self) {
    _baseViewController = baseViewController;
    _serviceIdentifiers = serviceIdentifiers;
    _credentialStore = credentialStore;
    _reauthenticationHandler = reauthenticationHandler;
    _credentialResponseHandler = credentialResponseHandler;
  }
  return self;
}

- (void)start {
  BOOL forTextToInsert = self.forTextToInsert;
  CredentialListViewController* credentialListViewController =
      [[CredentialListViewController alloc]
          initForTextToInsert:forTextToInsert];
  CredentialListMediator* mediator = [[CredentialListMediator alloc]
               initWithConsumer:credentialListViewController
                      UIHandler:self
                credentialStore:self.credentialStore
             serviceIdentifiers:self.serviceIdentifiers
      credentialResponseHandler:self.credentialResponseHandler
                forTextToInsert:forTextToInsert];
  self.mediator = mediator;

  UINavigationController* viewController = [[UINavigationController alloc]
      initWithRootViewController:credentialListViewController];
  viewController.modalPresentationStyle = UIModalPresentationCurrentContext;
  self.viewController = viewController;
  [self.baseViewController presentViewController:viewController
                                        animated:NO
                                      completion:nil];
  [mediator fetchCredentials];
}

- (void)stop {
  if (self.createPasswordCoordinator) {
    [self.createPasswordCoordinator stop];
    self.createPasswordCoordinator = nil;
  }
  [self.viewController.presentingViewController
      dismissViewControllerAnimated:NO
                         completion:nil];
  self.viewController = nil;
  self.mediator = nil;
  self.credentialResponseHandler = nil;
  _activeDetailsViewController = nil;
  _isReauthenticatingForTextToInsert = NO;
}

#pragma mark - CredentialListUIHandler

- (void)showEmptyCredentials {
  UINavigationController* viewController = self.viewController;
  // Ignore async `fetchCredentials` callbacks arriving after `-stop`.
  if (!viewController) {
    return;
  }
  EmptyCredentialsViewController* emptyCredentialsViewController =
      [[EmptyCredentialsViewController alloc] init];
  UINavigationController* navigationController = [[UINavigationController alloc]
      initWithRootViewController:emptyCredentialsViewController];
  navigationController.modalPresentationStyle =
      UIModalPresentationOverCurrentContext;
  emptyCredentialsViewController.navigationItem.rightBarButtonItem =
      [[UIBarButtonItem alloc]
          initWithBarButtonSystemItem:UIBarButtonSystemItemClose
                               target:self
                               action:@selector(dismissEmptyState)];
  [viewController presentViewController:navigationController
                               animated:YES
                             completion:nil];
}

- (void)userSelectedCredential:(id<Credential>)credential {
  if (self.forTextToInsert) {
    [self showDetailsForCredential:credential];
    return;
  }

  if (credential.isPasskey) {
    // Skip reauthentication if the credential is a passkey as it will be
    // performed later on if needed.
    [self.credentialResponseHandler
          userSelectedPasskey:credential
        passkeyRequestDetails:self.passkeyRequestDetails];
    return;
  }

  __weak __typeof__(self) weakSelf = self;
  [self
      reauthenticateIfNeededToAccessPasskeys:NO
                       withCompletionHandler:^(ReauthenticationResult result) {
                         [weakSelf
                             handlePasswordReauthenticationResult:result
                                                    forCredential:credential];
                       }];
}

- (void)showDetailsForCredential:(id<Credential>)credential {
  UINavigationController* viewController = self.viewController;
  if (!viewController ||
      [viewController.topViewController
          isKindOfClass:[CredentialDetailsViewController class]]) {
    return;
  }
  CredentialDetailsViewController* detailsViewController =
      [[CredentialDetailsViewController alloc]
          initForTextToInsert:self.forTextToInsert];
  detailsViewController.delegate = self;
  [detailsViewController presentCredential:credential];
  _activeDetailsViewController = detailsViewController;

  [viewController pushViewController:detailsViewController animated:YES];
}

- (void)showCreateNewPasswordUI {
  self.createPasswordCoordinator = [[NewPasswordCoordinator alloc]
      initWithBaseViewController:self.viewController
              serviceIdentifiers:self.serviceIdentifiers
             existingCredentials:self.credentialStore
       credentialResponseHandler:self.credentialResponseHandler];
  self.createPasswordCoordinator.delegate = self;
  [self.createPasswordCoordinator start];
}

- (NSArray<NSData*>*)allowedCredentials {
  return self.passkeyRequestDetails.allowedCredentials;
}

- (NSString*)relyingPartyIdentifier {
  return self.passkeyRequestDetails.relyingPartyIdentifier;
}

#pragma mark - CredentialDetailsConsumerDelegate

- (void)navigationCancelButtonWasPressed:(UIButton*)button {
  [self.credentialResponseHandler
      userCancelledRequestWithErrorCode:ASExtensionErrorCodeUserCanceled];
}

- (void)unlockPasswordForCredential:(id<Credential>)credential
                  completionHandler:(void (^)(NSString*))completionHandler {
  [self
      reauthenticateIfNeededToAccessPasskeys:NO
                       withCompletionHandler:^(ReauthenticationResult result) {
                         if (result != ReauthenticationResult::kFailure) {
                           completionHandler(credential.password);
                         }
                       }];
}

- (void)userSelectedTextToInsert:(NSString*)text {
  [self.credentialResponseHandler userSelectedTextToInsert:text];
}

- (void)userSelectedPasswordToInsertForCredential:(id<Credential>)credential {
  if (!credential.password.length || _isReauthenticatingForTextToInsert ||
      !self.reauthenticationHandler) {
    return;
  }
  __weak CredentialDetailsViewController* weakExpectedDetailsVC =
      _activeDetailsViewController;
  _isReauthenticatingForTextToInsert = YES;
  __weak __typeof__(self) weakSelf = self;
  [self
      reauthenticateIfNeededToAccessPasskeys:NO
                       withCompletionHandler:^(ReauthenticationResult result) {
                         [weakSelf
                             handlePasswordTextToInsertReauthResult:result
                                                      forCredential:credential
                                                  expectedDetailsVC:
                                                      weakExpectedDetailsVC];
                       }];
}

#pragma mark - NewPasswordCoordinatorDelegate

- (void)dismissNewPasswordCoordinator:
    (NewPasswordCoordinator*)newPasswordCoordinator {
  [self.createPasswordCoordinator stop];
  self.createPasswordCoordinator = nil;
}

#pragma mark - Private

// Completes password selection when reauthentication succeeds.
- (void)handlePasswordReauthenticationResult:(ReauthenticationResult)result
                               forCredential:(id<Credential>)credential {
  switch (result) {
    case ReauthenticationResult::kSuccess:
    case ReauthenticationResult::kSkipped: {
      ASPasswordCredential* passwordCredential =
          [ASPasswordCredential credentialWithUser:credential.username
                                          password:credential.password];
      [self.credentialResponseHandler userSelectedPassword:passwordCredential];
      break;
    }
    case ReauthenticationResult::kFailure:
      break;
  }
}

// Completes password text insertion if reauthentication succeeded and the user
// has not navigated away from `expectedDetailsVC`.
- (void)handlePasswordTextToInsertReauthResult:(ReauthenticationResult)result
                                 forCredential:(id<Credential>)credential
                             expectedDetailsVC:
                                 (CredentialDetailsViewController*)
                                     expectedDetailsVC {
  _isReauthenticatingForTextToInsert = NO;
  switch (result) {
    case ReauthenticationResult::kSuccess:
    case ReauthenticationResult::kSkipped:
      if (!expectedDetailsVC ||
          self.viewController.topViewController != expectedDetailsVC) {
        return;
      }
      [self.credentialResponseHandler
          userSelectedTextToInsert:credential.password];
      break;
    case ReauthenticationResult::kFailure:
      break;
  }
}

// Finish the extension. There is no recovery from the empty credentials
// state.
- (void)dismissEmptyState {
  [self.credentialResponseHandler
      userCancelledRequestWithErrorCode:ASExtensionErrorCodeUserCanceled];
}

// Asks user for hardware reauthentication if needed. `forPasskeys` indicates
// whether the reauthentication is guarding an access to passkeys (when `YES`)
// or an access to passwords (when `NO`).
- (void)reauthenticateIfNeededToAccessPasskeys:(BOOL)forPasskeys
                         withCompletionHandler:
                             (ReauthenticationResultBlock)completionHandler {
  [self.reauthenticationHandler verifyUserToAccessPasskeys:forPasskeys
                                     withCompletionHandler:completionHandler
                           presentReminderOnViewController:self.viewController];
}

@end
