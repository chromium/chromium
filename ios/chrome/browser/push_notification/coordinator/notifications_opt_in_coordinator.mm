// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/push_notification/coordinator/notifications_opt_in_coordinator.h"

#import "base/metrics/histogram_functions.h"
#import "base/metrics/user_metrics.h"
#import "base/metrics/user_metrics_action.h"
#import "components/segmentation_platform/embedder/home_modules/tips_manager/signal_constants.h"
#import "components/signin/public/base/signin_metrics.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_constants.h"
#import "ios/chrome/browser/content_notification/model/content_notification_util.h"
#import "ios/chrome/browser/push_notification/coordinator/notifications_opt_in_alert_coordinator.h"
#import "ios/chrome/browser/push_notification/coordinator/notifications_opt_in_mediator.h"
#import "ios/chrome/browser/push_notification/model/constants.h"
#import "ios/chrome/browser/push_notification/model/push_notification_client_id.h"
#import "ios/chrome/browser/push_notification/public/metrics.h"
#import "ios/chrome/browser/push_notification/ui/notifications_opt_in_item_identifier.h"
#import "ios/chrome/browser/push_notification/ui/notifications_opt_in_presenter.h"
#import "ios/chrome/browser/push_notification/ui/notifications_opt_in_view_controller.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/notifications_opt_in_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_sign_in_commands.h"
#import "ios/chrome/browser/shared/public/commands/show_signin_command.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/chrome_account_manager_service_factory.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/tips_manager/model/tips_manager_ios.h"
#import "ios/chrome/browser/tips_manager/model/tips_manager_ios_factory.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ui/base/l10n/l10n_util_mac.h"

@interface NotificationsOptInCoordinator () <
    NotificationsOptInAlertCoordinatorDelegate,
    NotificationsOptInPresenter,
    UIAdaptivePresentationControllerDelegate>

// Mediator for NotificationsOptInViewController.
@property(nonatomic, strong) NotificationsOptInMediator* mediator;

@end

@implementation NotificationsOptInCoordinator {
  // View controller for the Notifications Opt-In screen.
  NotificationsOptInViewController* _viewController;
  // Coordinator that presents the notifications opt-in alert.
  NotificationsOptInAlertCoordinator* _optInAlertCoordinator;
}

- (void)start {
  if (TipsManagerIOS* tipsManager =
          TipsManagerIOSFactory::GetForProfile(self.profile)) {
    tipsManager->NotifySignal(segmentation_platform::tips_manager::signals::
                                  kTipsNotificationOptInPromptReceived);
  }

  _viewController = [[NotificationsOptInViewController alloc] init];
  NotificationsOptInMediator* mediator = [[NotificationsOptInMediator alloc]
      initWithAuthenticationService:AuthenticationServiceFactory::GetForProfile(
                                        self.profile)];
  mediator.consumer = _viewController;
  mediator.presenter = self;
  mediator.accessPoint = self.accessPoint;
  _viewController.delegate = mediator;
  _viewController.notificationsDelegate = mediator;
  _viewController.presentationController.delegate = self;
  _viewController.isContentNotificationEnabled =
      IsContentNotificationEnabled(self.profile);
  [mediator configureConsumer];
  self.mediator = mediator;
  [self.baseViewController presentViewController:_viewController
                                        animated:YES
                                      completion:nil];
}

- (void)stop {
  [super stop];
  [_viewController.presentingViewController dismissViewControllerAnimated:NO
                                                               completion:nil];
  _viewController = nil;
  self.mediator = nil;
  [_optInAlertCoordinator stop];
  _optInAlertCoordinator = nil;
}

#pragma mark - NotificationsOptInPresenter

- (void)presentSignIn {
  __weak __typeof(self) weakSelf = self;
  SigninCoordinatorCompletionCallback completion =
      ^(SigninCoordinator* coordinator,
        SigninCoordinatorResultOrIdentity result) {
        if (!result.has_value()) {
          [weakSelf.mediator disableUserSelectionForItem:
                                 NotificationsOptInItemIdentifier::kContent];
        }
      };
  // If there are 0 identities, kInstantSignin requires less taps.
  AuthenticationOperation operation =
      [self hasIdentitiesOnDevice] ? AuthenticationOperation::kSigninOnly
                                   : AuthenticationOperation::kInstantSignin;
  ShowSigninCommand* command = [[ShowSigninCommand alloc]
      initWithOperation:operation
               identity:nil
            accessPoint:signin_metrics::AccessPoint::
                            kNotificationsOptInScreenContentToggle
            promoAction:signin_metrics::PromoAction::
                            PROMO_ACTION_NO_SIGNIN_PROMO
             completion:completion];
  [HandlerForProtocol(self.browser->GetCommandDispatcher(), SceneSignInCommands)
              showSignin:command
      baseViewController:_viewController];
}

- (void)presentNotificationsAlertForClientIds:
    (std::vector<PushNotificationClientId>)clientIds {
  [_optInAlertCoordinator stop];
  _optInAlertCoordinator = [[NotificationsOptInAlertCoordinator alloc]
      initWithBaseViewController:_viewController
                         browser:self.browser];
  _optInAlertCoordinator.accessPoint = self.accessPoint;
  _optInAlertCoordinator.delegate = self;
  _optInAlertCoordinator.clientIds = clientIds;
  [_optInAlertCoordinator start];
}

- (void)dismiss {
  [self dismissViewController];
}

#pragma mark - NotificationsOptInAlertCoordinatorDelegate

- (void)notificationsOptInAlertCoordinator:
            (NotificationsOptInAlertCoordinator*)alertCoordinator
                                    result:
                                        (NotificationsOptInAlertResult)result {
  CHECK_EQ(_optInAlertCoordinator, alertCoordinator);
  [_optInAlertCoordinator stop];
  _optInAlertCoordinator = nil;
  switch (result) {
    case NotificationsOptInAlertResult::kPermissionGranted:
      [self recordNotificationsEnabledForClients:alertCoordinator.clientIds
                                                     .value()];
      [self dismissViewController];
      break;
    case NotificationsOptInAlertResult::kPermissionDenied:
    case NotificationsOptInAlertResult::kCanceled:
      [self dismissViewController];
      break;
    case NotificationsOptInAlertResult::kOpenedSettings:
    case NotificationsOptInAlertResult::kError:
      break;
  }
}

#pragma mark - UIAdaptivePresentationControllerDelegate

- (void)presentationControllerDidDismiss:
    (UIPresentationController*)presentationController {
  base::UmaHistogramEnumeration(
      kNotificationsOptInPromptActionHistogram,
      NotificationsOptInPromptActionType::kSwipedToDismiss);
  [self hideNotificationsOptIn];
}

#pragma mark - Private

- (bool)hasIdentitiesOnDevice {
  return !IdentityManagerFactory::GetForProfile(self.profile)
              ->GetAccountsOnDevice()
              .empty();
}

// Dismisses the view controller and requests teardown of this coordinator.
- (void)dismissViewController {
  if (!_viewController.presentingViewController) {
    [self hideNotificationsOptIn];
    return;
  }
  __weak __typeof(self) weakSelf = self;
  [_viewController.presentingViewController
      dismissViewControllerAnimated:YES
                         completion:^{
                           [weakSelf hideNotificationsOptIn];
                         }];
}

// Dispatches the command to stop and release this coordinator.
- (void)hideNotificationsOptIn {
  // No-op if `-stop` already ran while dismissal was in flight.
  if (!_viewController) {
    return;
  }
  id<NotificationsOptInCommands> notificationsOptInHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), NotificationsOptInCommands);
  [notificationsOptInHandler hideNotificationsOptIn];
}

// Records notifications that are enabled through the prompt.
- (void)recordNotificationsEnabledForClients:
    (std::vector<PushNotificationClientId>)clientIds {
  for (PushNotificationClientId clientId : clientIds) {
    switch (clientId) {
      case PushNotificationClientId::kCommerce:
        base::RecordAction(base::UserMetricsAction(
            kNotificationsOptInPromptPriceTrackingEnabled));
        break;
      case PushNotificationClientId::kTips:
        base::RecordAction(
            base::UserMetricsAction(kNotificationsOptInPromptTipsEnabled));
        break;
      case PushNotificationClientId::kContent:
        base::RecordAction(
            base::UserMetricsAction(kNotificationsOptInPromptContentEnabled));
        break;
      case PushNotificationClientId::kSports:
        // Content and sports are enabled together.
        break;
      case PushNotificationClientId::kSafetyCheck:
        base::RecordAction(base::UserMetricsAction(
            kNotificationsOptInPromptSafetyCheckEnabled));
        break;
      case PushNotificationClientId::kSendTab:
        base::RecordAction(
            base::UserMetricsAction(kNotificationsOptInPromptSendTabEnabled));
        break;
      case PushNotificationClientId::kReminders:
        // Reminders are enabled with SendTab.
        NOTREACHED();
      case PushNotificationClientId::kCrossPlatformPromos:
        // TODO:(crbug.com/445662240): Add toggle for this feature.
        NOTREACHED();
    }
  }
}

@end
