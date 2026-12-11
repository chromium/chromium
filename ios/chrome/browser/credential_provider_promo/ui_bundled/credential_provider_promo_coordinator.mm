// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/credential_provider_promo/ui_bundled/credential_provider_promo_coordinator.h"

#import <AuthenticationServices/AuthenticationServices.h>

#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/credential_provider_promo/ui_bundled/credential_provider_promo_constants.h"
#import "ios/chrome/browser/credential_provider_promo/ui_bundled/credential_provider_promo_mediator.h"
#import "ios/chrome/browser/credential_provider_promo/ui_bundled/credential_provider_promo_metrics.h"
#import "ios/chrome/browser/credential_provider_promo/ui_bundled/credential_provider_promo_view_controller.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager_factory.h"
#import "ios/chrome/browser/shared/coordinator/utils/credential_provider_settings_utils.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/credential_provider_promo_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/util/top_view_controller.h"
#import "ios/chrome/common/ui/confirmation_alert/confirmation_alert_action_handler.h"

@interface CredentialProviderPromoCoordinator () <
    ConfirmationAlertActionHandler,
    UIAdaptivePresentationControllerDelegate>

// Main mediator for this coordinator.
@property(nonatomic, strong) CredentialProviderPromoMediator* mediator;

// Main view controller for this coordinator.
@property(nonatomic, strong)
    CredentialProviderPromoViewController* viewController;

// Represents how the feature was triggered.
@property(nonatomic, assign) CredentialProviderPromoTrigger trigger;

// Indicates whether the 'first step' or 'learn more' version of the promo is
// being presented.
@property(nonatomic, assign) CredentialProviderPromoContext promoContext;

// Indicates whether the user has already seen the promo in the current
// app session.
@property(nonatomic, assign) BOOL promoSeenInCurrentSession;

@end

using credential_provider_promo::IOSCredentialProviderPromoAction;

@implementation CredentialProviderPromoCoordinator

- (void)start {
  [self.browser->GetCommandDispatcher()
      startDispatchingToTarget:self
                   forProtocol:@protocol(CredentialProviderPromoCommands)];
  PromosManager* promosManager =
      PromosManagerFactory::GetForProfile(self.profile);
  self.mediator = [[CredentialProviderPromoMediator alloc]
      initWithPromosManager:promosManager];
}

- (void)stop {
  [super stop];
  [self.browser->GetCommandDispatcher()
      stopDispatchingForProtocol:@protocol(CredentialProviderPromoCommands)];
  [self.viewController.presentingViewController
      dismissViewControllerAnimated:YES
                         completion:nil];
  [self.mediator disconnect];
  self.mediator = nil;
  self.viewController = nil;
}

#pragma mark - Public

- (void)clearPresentedState {
  UIViewController* viewController = self.viewController;
  if (!viewController) {
    return;
  }
  [viewController.presentingViewController dismissViewControllerAnimated:NO
                                                              completion:nil];
  self.viewController = nil;
  [self promoWasDismissed];
}

#pragma mark - CredentialProviderPromoCommands

- (void)showCredentialProviderPromoWithTrigger:
    (CredentialProviderPromoTrigger)trigger {
  CredentialProviderPromoMediator* mediator = self.mediator;
  // If the view controller is already being presented, return early.
  if ([self.viewController isBeingPresented]) {
    // The promo being presented was not displayed for this `RemindMeLater`
    // trigger, so release the promo recorded by the Promos Manager.
    if (trigger == CredentialProviderPromoTrigger::RemindMeLater &&
        self.trigger != CredentialProviderPromoTrigger::RemindMeLater) {
      [mediator reportRemindMeLaterPromoNotDisplayed];
    }
    return;
  }
  // If the user is not eligible to be shown the promo, release any
  // `RemindMeLater` promo so it does not stay active across windows.
  if (![mediator
          canShowCredentialProviderPromoWithTrigger:trigger
                                          promoSeen:
                                              self.promoSeenInCurrentSession]) {
    if (trigger == CredentialProviderPromoTrigger::RemindMeLater) {
      [mediator reportRemindMeLaterPromoNotDisplayed];
    }
    return;
  }
  self.viewController = [[CredentialProviderPromoViewController alloc] init];
  mediator.consumer = self.viewController;
  mediator.tracker =
      feature_engagement::TrackerFactory::GetForProfile(self.profile);
  self.viewController.actionHandler = self;

  UIViewController* viewControllerToPresent = self.viewController;

  // Add the "Done" button to the navigation item if the promo was triggered by
  // a Tips Notification.
  if (trigger == CredentialProviderPromoTrigger::TipsNotification) {
    UIBarButtonItem* dismissButton = [[UIBarButtonItem alloc]
        initWithBarButtonSystemItem:UIBarButtonSystemItemDone
                             target:self
                             action:@selector
                             (confirmationAlertSecondaryAction)];
    self.viewController.navigationItem.rightBarButtonItem = dismissButton;

    UINavigationController* navigationController =
        [[UINavigationController alloc]
            initWithRootViewController:self.viewController];
    navigationController.modalPresentationStyle = UIModalPresentationFormSheet;
    viewControllerToPresent = navigationController;
  }
  // Observe the dismissal of the promo for every trigger, so that swiping away
  // a promo displayed by the Promos Manager reports its dismissal.
  viewControllerToPresent.presentationController.delegate = self;

  self.promoContext = [self promoContextFromTrigger:trigger];
  [mediator configureConsumerWithTrigger:trigger context:self.promoContext];
  self.trigger = trigger;
  UIViewController* topViewController =
      top_view_controller::TopPresentedViewControllerFrom(
          self.baseViewController);
  [topViewController presentViewController:viewControllerToPresent
                                  animated:YES
                                completion:nil];
  self.promoSeenInCurrentSession = YES;

  GetApplicationContext()->GetLocalState()->SetTime(
      prefs::kIosCredentialProviderPromoDisplayTime, base::Time::Now());
  credential_provider_promo::RecordImpression(
      [mediator promoOriginalSource],
      self.trigger == CredentialProviderPromoTrigger::RemindMeLater);
}

#pragma mark - ConfirmationAlertActionHandler

- (void)confirmationAlertPrimaryAction {
  [self hidePromo];
  if (self.promoContext == CredentialProviderPromoContext::kFirstStep) {
    // Show the prompt to allow the app to be turned on as a credential
    // provider.
    __weak __typeof(self) weakSelf = self;
    [ASSettingsHelper
        requestToTurnOnCredentialProviderExtensionWithCompletionHandler:^(
            BOOL appWasEnabledForAutoFill) {
          [weakSelf recordTurnOnCredentialProviderExtensionPromptOutcome:
                        appWasEnabledForAutoFill];
        }];
    [self recordAction:IOSCredentialProviderPromoAction::kTurnOnAutofill];
  } else {
    [self openIOSCredentialProviderSettings];
    [self recordAction:IOSCredentialProviderPromoAction::kGoToSettings];
  }
  [self promoWasDismissed];
}

- (void)confirmationAlertSecondaryAction {
  [self hidePromo];

  GetApplicationContext()->GetLocalState()->SetBoolean(
      prefs::kIosCredentialProviderPromoStopPromo, true);

  [self recordAction:IOSCredentialProviderPromoAction::kNo];
  [self promoWasDismissed];
}

- (void)confirmationAlertTertiaryAction {
  [self hidePromo];
  [self.mediator registerPromoWithPromosManager];
  [self recordAction:IOSCredentialProviderPromoAction::kRemindMeLater];
  [self promoWasDismissed];
}

#pragma mark - UIAdaptivePresentationControllerDelegate

- (void)presentationControllerDidDismiss:
    (UIPresentationController*)presentationController {
  [self promoWasDismissed];
}

#pragma mark - Private

// Dismisses the feature.
- (void)hidePromo {
  [self.viewController.presentingViewController
      dismissViewControllerAnimated:YES
                         completion:nil];
}

// Does any clean up for when the promo is fully dismissed.
- (void)promoWasDismissed {
  [self.mediator promoWasDismissed];
}

// Help function for metrics.
- (void)recordAction:(IOSCredentialProviderPromoAction)action {
  credential_provider_promo::RecordAction(
      [self.mediator promoOriginalSource],
      self.trigger == CredentialProviderPromoTrigger::RemindMeLater, action);
  GetApplicationContext()->GetLocalState()->SetInteger(
      prefs::kIosCredentialProviderPromoLastActionTaken,
      static_cast<int>(action));
}

// Records whether the user has accepted the in-app prompt to set the app as a
// credential provider.
- (void)recordTurnOnCredentialProviderExtensionPromptOutcome:(BOOL)outcome {
  RecordTurnOnCredentialProviderExtensionPromptOutcome(
      TurnOnCredentialProviderExtensionPromptSource::
          kCredentialProviderExtensionPromo,
      outcome);
}

// Opens the iOS credential provider settings. Delegates this task to
// `settingsOpenerDelegate` when valid.
- (void)openIOSCredentialProviderSettings {
  if (self.settingsOpenerDelegate) {
    [self.settingsOpenerDelegate
        credentialProviderPromoCoordinatorOpenIOSCredentialProviderSettings:
            self];
    return;
  }
  OpenIOSCredentialProviderSettings();
}

// Returns the promo context for the given trigger. For SetUpList, the first
// step is preferred only if expanded tips are enabled to allow direct in-app
// CPE activation. Otherwise, it skips to the settings instructions.
- (CredentialProviderPromoContext)promoContextFromTrigger:
    (CredentialProviderPromoTrigger)trigger {
  if (trigger == CredentialProviderPromoTrigger::SetUpList &&
      !IsIOSExpandedTipsEnabled()) {
    return CredentialProviderPromoContext::kLearnMore;
  }
  return CredentialProviderPromoContext::kFirstStep;
}

@end
