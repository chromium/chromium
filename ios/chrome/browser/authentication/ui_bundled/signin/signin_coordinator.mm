// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_coordinator.h"

#import <utility>

#import "base/feature_list.h"
#import "base/notreached.h"
#import "components/pref_registry/pref_registry_syncable.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/signin/public/base/signin_switches.h"
#import "ios/chrome/browser/authentication/add_account_signin/coordinator/add_account_signin_coordinator.h"
#import "ios/chrome/browser/authentication/consistency_promo_signin/coordinator/consistency_promo_signin_coordinator.h"
#import "ios/chrome/browser/authentication/two_screens_signin/coordinator/two_screens_signin_coordinator.h"
#import "ios/chrome/browser/authentication/ui_bundled/not_reached_continuation.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/deeplink_signin/deeplink_signin_coordinator.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/history_sync/history_sync_signin_coordinator.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/instant_signin/instant_signin_coordinator.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_constants.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_history_sync/signin_and_history_sync_coordinator.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_in_progress.h"
#import "ios/chrome/browser/metrics/model/activity_reporter.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/public/commands/show_signin_command.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"

using signin_metrics::AccessPoint;
using signin_metrics::PromoAction;

@implementation SigninCoordinator {
  std::unique_ptr<SigninInProgress> _signinInProgress;
  ActivityReporter* _activityReporter;
}

- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser
                              contextStyle:(SigninContextStyle)contextStyle
                               accessPoint:
                                   (signin_metrics::AccessPoint)accessPoint {
  self = [super initWithBaseViewController:viewController browser:browser];
  if (self) {
    _activityReporter =
        [[ActivityReporter alloc] initWithDomain:ActivityReportDomainSignin];
    CHECK(browser);
    CHECK_EQ(browser->type(), Browser::Type::kRegular);
    auto* authService =
        AuthenticationServiceFactory::GetForProfile(self.profile);
    CHECK(authService->SigninEnabled());
    _contextStyle = contextStyle;
    _accessPoint = accessPoint;
    _creationTimeTicks = base::TimeTicks::Now();
    _signinInProgress = [self.sceneState createSigninInProgress];
    CHECK(_signinInProgress, base::NotFatalUntil::M156);
  }
  return self;
}

+ (void)registerProfilePrefs:(user_prefs::PrefRegistrySyncable*)registry {
  // ConsistencyPromoSigninCoordinator.
  registry->RegisterIntegerPref(prefs::kSigninWebSignDismissalCount, 0);
}

+ (SigninCoordinator*)signinCoordinatorWithCommand:(ShowSigninCommand*)command
                                           browser:(Browser*)browser
                                baseViewController:
                                    (UIViewController*)baseViewController {
  AuthenticationService* authenticationService =
      AuthenticationServiceFactory::GetForProfile(browser->GetProfile());
  CHECK(authenticationService->SigninEnabled());
  SigninCoordinator* signinCoordinator;
  switch (command.operation) {
    case AuthenticationOperation::kResignin: {
      signinCoordinator = [SigninCoordinator
          signinAndSyncReauthCoordinatorWithBaseViewController:
              baseViewController
                                                       browser:browser
                                                  contextStyle:command
                                                                   .contextStyle
                                                   accessPoint:command
                                                                   .accessPoint
                                                   promoAction:command
                                                                   .promoAction
                                           optionalHistorySync:
                                               command.optionalHistorySync
                                          continuationProvider:
                                              command
                                                  .changeProfileContinuationProvider];
      break;
    }
    case AuthenticationOperation::kSigninOnly: {
      auto& provider = command.changeProfileContinuationProvider;
      signinCoordinator = [SigninCoordinator
          consistencyPromoSigninCoordinatorWithBaseViewController:
              baseViewController
                                                          browser:browser
                                                     contextStyle:
                                                         command.contextStyle
                                                      accessPoint:
                                                          command.accessPoint
                                                   prefilledEmail:nil
                                             confirmChangeProfile:
                                                 command.confirmChangeProfile
                                             prepareChangeProfile:
                                                 command.prepareChangeProfile
                                             continuationProvider:provider];
      break;
    }
    case AuthenticationOperation::kInstantSignin: {
      signinCoordinator = [SigninCoordinator
          instantSigninCoordinatorWithBaseViewController:baseViewController
                                                 browser:browser
                                                identity:command.identity
                                            contextStyle:command.contextStyle
                                             accessPoint:command.accessPoint
                                             promoAction:command.promoAction
                                    continuationProvider:
                                        command
                                            .changeProfileContinuationProvider];
      break;
    }
    case AuthenticationOperation::kSheetSigninAndHistorySync: {
      auto& provider = command.changeProfileContinuationProvider;

      signinCoordinator = [SigninCoordinator
          signinAndHistorySyncCoordinatorWithBaseViewController:
              baseViewController
                                                        browser:browser
                                                   contextStyle:
                                                       command.contextStyle
                                                    accessPoint:command
                                                                    .accessPoint
                                                    promoAction:command
                                                                    .promoAction
                                            optionalHistorySync:
                                                command.optionalHistorySync
                                                fullscreenPromo:
                                                    command.fullScreenPromo
                                           continuationProvider:provider];
      break;
    }
    case AuthenticationOperation::kHistorySync: {
      signinCoordinator = [SigninCoordinator
          historySyncCoordinatorWithBaseViewController:baseViewController
                                               browser:browser
                                          contextStyle:command.contextStyle
                                           accessPoint:command.accessPoint
                                           promoAction:command.promoAction
                                          showSnackbar:command.showSnackbar];
      break;
    }
    case AuthenticationOperation::kDeepLinkSignin: {
      signinCoordinator = [SigninCoordinator
          deeplinkSigninCoordinatorWithBaseViewController:baseViewController
                                                  browser:browser
                                     selectedAccountEmail:
                                         command.targetAccountEmail
                        changeProfileContinuationProvider:
                            command.changeProfileContinuationProvider
                                       externalEntryPoint:
                                           command.externalEntryPoint];
      break;
    }
  }
  signinCoordinator.signinCompletion = command.completion;
  return signinCoordinator;
}

+ (SigninCoordinator*)
    instantSigninCoordinatorWithBaseViewController:
        (UIViewController*)viewController
                                           browser:(Browser*)browser
                                          identity:(id<SystemIdentity>)identity
                                      contextStyle:
                                          (SigninContextStyle)contextStyle
                                       accessPoint:(signin_metrics::AccessPoint)
                                                       accessPoint
                                       promoAction:(signin_metrics::PromoAction)
                                                       promoAction
                              continuationProvider:
                                  (const ChangeProfileContinuationProvider&)
                                      continuationProvider {
  CHECK(continuationProvider);
  return [[InstantSigninCoordinator alloc]
      initWithBaseViewController:viewController
                         browser:browser
                        identity:identity
                    contextStyle:contextStyle
                     accessPoint:accessPoint
                     promoAction:promoAction
            continuationProvider:continuationProvider];
}

+ (SigninCoordinator*)
    fullscreenSigninPromoCoordinatorWithBaseViewController:
        (UIViewController*)viewController
                                                   browser:(Browser*)browser
                                              contextStyle:(SigninContextStyle)
                                                               contextStyle
                         changeProfileContinuationProvider:
                             (const ChangeProfileContinuationProvider&)
                                 changeProfileContinuationProvider {
  CHECK(changeProfileContinuationProvider);
  AccessPoint accessPoint = AccessPoint::kFullscreenSigninPromo;
  PromoAction promoAction = PromoAction::PROMO_ACTION_NO_SIGNIN_PROMO;
  return [[TwoScreensSigninCoordinator alloc]
      initWithBaseViewController:viewController
                         browser:browser
                    contextStyle:contextStyle
                     accessPoint:accessPoint
                     promoAction:promoAction
            continuationProvider:changeProfileContinuationProvider];
}

+ (SigninCoordinator*)
    accountSwitchingPromoCoordinatorWithBaseViewController:
        (UIViewController*)viewController
                                                   browser:(Browser*)browser
                                       preselectedIdentity:
                                           (id<SystemIdentity>)
                                               preselectedIdentity {
  CHECK(preselectedIdentity);
  return [[SignInAndHistorySyncCoordinator alloc]
      initWithBaseViewController:viewController
                         browser:browser
                    contextStyle:SigninContextStyle::kAccountSwitchingPromo
                     accessPoint:AccessPoint::kAccountSwitchingPromo
                     promoAction:PromoAction::PROMO_ACTION_NO_SIGNIN_PROMO
             optionalHistorySync:YES
                 fullscreenPromo:YES
             preselectedIdentity:preselectedIdentity
            continuationProvider:NotReachedContinuationProvider()];
}

+ (SigninCoordinator*)
    addAccountCoordinatorWithBaseViewController:
        (UIViewController*)viewController
                                        browser:(Browser*)browser
                                   contextStyle:(SigninContextStyle)contextStyle
                                    accessPoint:(AccessPoint)accessPoint
                                 prefilledEmail:(NSString*)email
                           continuationProvider:
                               (const ChangeProfileContinuationProvider&)
                                   continuationProvider {
  CHECK(viewController);
  CHECK(browser);
  CHECK(continuationProvider);
  return [[AddAccountSigninCoordinator alloc]
      initWithBaseViewController:viewController
                         browser:browser
                    contextStyle:contextStyle
                     accessPoint:accessPoint
                     promoAction:PromoAction::PROMO_ACTION_NO_SIGNIN_PROMO
                    signinIntent:AddAccountSigninIntent::kAddAccount
                  prefilledEmail:email
             optionalHistorySync:YES
            continuationProvider:continuationProvider];
}

+ (SigninCoordinator*)
    primaryAccountReauthCoordinatorWithBaseViewController:
        (UIViewController*)viewController
                                                  browser:(Browser*)browser
                                             contextStyle:(SigninContextStyle)
                                                              contextStyle
                                              accessPoint:
                                                  (AccessPoint)accessPoint
                                              promoAction:
                                                  (PromoAction)promoAction
                                     continuationProvider:
                                         (const ChangeProfileContinuationProvider&)
                                             continuationProvider {
  CHECK(continuationProvider);
  CHECK(viewController);
  CHECK(browser);
  return [[AddAccountSigninCoordinator alloc]
      initWithBaseViewController:viewController
                         browser:browser
                    contextStyle:contextStyle
                     accessPoint:accessPoint
                     promoAction:promoAction
                    signinIntent:AddAccountSigninIntent::kPrimaryAccountReauth
                  prefilledEmail:nil
             optionalHistorySync:YES
            continuationProvider:continuationProvider];
}

+ (SigninCoordinator*)
    signinAndSyncReauthCoordinatorWithBaseViewController:
        (UIViewController*)viewController
                                                 browser:(Browser*)browser
                                            contextStyle:
                                                (SigninContextStyle)contextStyle
                                             accessPoint:
                                                 (AccessPoint)accessPoint
                                             promoAction:
                                                 (PromoAction)promoAction
                                     optionalHistorySync:
                                         (BOOL)optionalHistorySync
                                    continuationProvider:
                                        (const ChangeProfileContinuationProvider&)
                                            continuationProvider {
  CHECK(continuationProvider);
  CHECK(viewController);
  CHECK(browser);
  return [[AddAccountSigninCoordinator alloc]
      initWithBaseViewController:viewController
                         browser:browser
                    contextStyle:contextStyle
                     accessPoint:accessPoint
                     promoAction:promoAction
                    signinIntent:AddAccountSigninIntent::kResignin
                  prefilledEmail:nil
             optionalHistorySync:optionalHistorySync
            continuationProvider:continuationProvider];
}

+ (SigninCoordinator*)
    consistencyPromoSigninCoordinatorWithBaseViewController:
        (UIViewController*)viewController
                                                    browser:(Browser*)browser
                                               contextStyle:(SigninContextStyle)
                                                                contextStyle
                                                accessPoint:
                                                    (signin_metrics::
                                                         AccessPoint)accessPoint
                                             prefilledEmail:
                                                 (NSString*)prefilledEmail
                                       confirmChangeProfile:
                                           (SigninChangeProfileConfirmationBlock)
                                               confirmChangeProfile
                                       prepareChangeProfile:
                                           (ProceduralBlock)prepareChangeProfile
                                       continuationProvider:
                                           (const ChangeProfileContinuationProvider&)
                                               continuationProvider {
  return [[ConsistencyPromoSigninCoordinator alloc]
      initWithBaseViewController:viewController
                         browser:browser
                    contextStyle:contextStyle
                     accessPoint:accessPoint
                  prefilledEmail:prefilledEmail
            confirmChangeProfile:confirmChangeProfile
            prepareChangeProfile:prepareChangeProfile
            continuationProvider:continuationProvider];
}

+ (SigninCoordinator*)
    signinAndHistorySyncCoordinatorWithBaseViewController:
        (UIViewController*)viewController
                                                  browser:(Browser*)browser
                                             contextStyle:(SigninContextStyle)
                                                              contextStyle
                                              accessPoint:
                                                  (signin_metrics::AccessPoint)
                                                      accessPoint
                                              promoAction:
                                                  (PromoAction)promoAction
                                      optionalHistorySync:
                                          (BOOL)optionalHistorySync
                                          fullscreenPromo:(BOOL)fullscreenPromo
                                     continuationProvider:
                                         (const ChangeProfileContinuationProvider&)
                                             continuationProvider {
  CHECK(continuationProvider);
  return [[SignInAndHistorySyncCoordinator alloc]
      initWithBaseViewController:viewController
                         browser:browser
                    contextStyle:contextStyle
                     accessPoint:accessPoint
                     promoAction:promoAction
             optionalHistorySync:optionalHistorySync
                 fullscreenPromo:fullscreenPromo
             preselectedIdentity:nil
            continuationProvider:continuationProvider];
}

+ (SigninCoordinator*)
    historySyncCoordinatorWithBaseViewController:
        (UIViewController*)viewController
                                         browser:(Browser*)browser
                                    contextStyle:
                                        (SigninContextStyle)contextStyle
                                     accessPoint:(signin_metrics::AccessPoint)
                                                     accessPoint
                                     promoAction:(signin_metrics::PromoAction)
                                                     promoAction
                                    showSnackbar:(BOOL)showSnackbar {
  return [[HistorySyncSigninCoordinator alloc]
      initWithBaseViewController:viewController
                         browser:browser
                    contextStyle:contextStyle
                     accessPoint:accessPoint
                    showSnackbar:showSnackbar];
}

+ (SigninCoordinator*)
    deeplinkSigninCoordinatorWithBaseViewController:
        (UIViewController*)viewController
                                            browser:(Browser*)browser
                               selectedAccountEmail:
                                   (NSString*)selectedAccountEmail
                  changeProfileContinuationProvider:
                      (const ChangeProfileContinuationProvider&)
                          changeProfileContinuationProvider
                                 externalEntryPoint:(signin::ExternalEntryPoint)
                                                        externalEntryPoint {
  CHECK(base::FeatureList::IsEnabled(switches::kCrossDeviceSignin));
  return [[DeeplinkSigninCoordinator alloc]
             initWithBaseViewController:viewController
                                browser:browser
                   selectedAccountEmail:selectedAccountEmail
      changeProfileContinuationProvider:changeProfileContinuationProvider
                     externalEntryPoint:externalEntryPoint];
}

#pragma mark - SigninCoordinator

- (void)start {
  // `signinCompletion` needs to be set by the owner to know when the sign-in
  // is finished.
  CHECK(self.signinCompletion);
  [_activityReporter reportActive];
}

#pragma mark - AnimatedCoordinator

- (void)stopAnimated:(BOOL)animated {
  _signinInProgress.reset();
  [super stopAnimated:animated];
  [_activityReporter reportInactive];
}

#pragma mark - Protected

- (void)runCompletionWithSigninResult:
    (SigninCoordinatorResultOrIdentity)signinResult {
  if (signinResult.has_value()) {
    CHECK(signinResult.value());
  }
  // If `self.signinCompletion` is nil, this method has been probably called
  // twice.
  CHECK(self.signinCompletion);
  SigninCoordinatorCompletionCallback signinCompletion = self.signinCompletion;
  // The owner should call the stop method, during the callback.
  // `self.signinCompletion` needs to be set to nil before calling it.
  self.signinCompletion = nil;
  signinCompletion(self, std::move(signinResult));
}

#pragma mark - BuggyAuthenticationViewOwner

- (BOOL)viewWillPersist {
  // Subclasses must implement this property. See the description in the header
  // file for its implementation.
  NOTREACHED();
}

@end
