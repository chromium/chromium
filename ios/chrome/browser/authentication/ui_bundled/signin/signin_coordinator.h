// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AUTHENTICATION_UI_BUNDLED_SIGNIN_SIGNIN_COORDINATOR_H_
#define IOS_CHROME_BROWSER_AUTHENTICATION_UI_BUNDLED_SIGNIN_SIGNIN_COORDINATOR_H_

#import <UIKit/UIKit.h>

#import "base/ios/block_types.h"
#import "components/signin/public/base/signin_deep_link_payload.h"
#import "components/signin/public/base/signin_metrics.h"
#import "ios/chrome/browser/authentication/ui_bundled/change_profile_continuation_provider.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/buggy_authentication_view_owner.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_constants.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_context_style.h"
#import "ios/chrome/browser/shared/coordinator/chrome_coordinator/animated_coordinator.h"

enum class AccountMenuAccessPoint;
class Browser;
@class ScreenProvider;
@class ShowSigninCommand;
@protocol SystemIdentity;
namespace syncer {
enum class TrustedVaultUserActionTriggerForUMA;
}  // namespace syncer
namespace trusted_vault {
enum class SecurityDomainId;
}  // namespace trusted_vault
namespace user_prefs {
class PrefRegistrySyncable;
}  // namespace user_prefs

// Main class for sign-in coordinator. This class should not be instantiated
// directly, this should be done using the class methods.
// Once started and up to iOS 18, the view displayed by
// `SystemIdentityInteractionManager` may be removed by UIKit without the
// signoutCompletion being called. Use `viewWillPersist` to
// check whether it currently is possible. See crbug.com/395959814.
// All `SystemIdentity` parameters and completion results in this class
// correspond to accounts on the device that match
// `prefs::kRestrictAccountsToPatterns`, whereas `prefilledEmail` and
// `selectedAccountEmail` do not need to correspond to an account on the device.
@interface SigninCoordinator
    : AnimatedCoordinator <BuggyAuthenticationViewOwner>

// Called when the sign-in dialog is interrupted, canceled or successful.
// This completion needs to be set before calling -[SigninCoordinator start].
@property(nonatomic, copy) SigninCoordinatorCompletionCallback signinCompletion;

// Customize content on sign-in and history sync screens.
@property(nonatomic, readonly) SigninContextStyle contextStyle;

// The access point which caused this coordinator to open.
// Used for histogram only.
@property(nonatomic, readonly) signin_metrics::AccessPoint accessPoint;

// TODO(crbug.com/40071586): Need to remove this property when the bug is
// closed.
// This property returns the time ticks when the instance was created.
@property(nonatomic, readonly, assign) base::TimeTicks creationTimeTicks;

- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser
                              contextStyle:(SigninContextStyle)contextStyle
                               accessPoint:
                                   (signin_metrics::AccessPoint)accessPoint
    NS_DESIGNATED_INITIALIZER;

- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser NS_UNAVAILABLE;

// Registers preferences related to sign-in coordinator.
+ (void)registerProfilePrefs:(user_prefs::PrefRegistrySyncable*)registry;

// Returns a coordinator according to the command
+ (SigninCoordinator*)signinCoordinatorWithCommand:(ShowSigninCommand*)command
                                           browser:(Browser*)browser
                                baseViewController:
                                    (UIViewController*)baseViewController;

// Returns a coordinator to sign-in the user without taps if the identity has
// been selected with `identity`. Otherwise, it will ask the user to select
// an identity, and starts the sign-in flow. If there is no identity on the
// device, the add account dialog will be displayed, and then the sign-in flow
// is started with the newly added identity.
// The owner must be aware that the authentication view may have disappeared
// silently if `viewWillPersist` is NO.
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
                                      continuationProvider;

// Returns a coordinator for fullscreen sign-in promo workflow.
// `viewController` presents the sign-in.
// `contextStyle` is used to customize content on screens.
+ (SigninCoordinator*)
    fullscreenSigninPromoCoordinatorWithBaseViewController:
        (UIViewController*)viewController
                                                   browser:(Browser*)browser
                                              contextStyle:(SigninContextStyle)
                                                               contextStyle
                         changeProfileContinuationProvider:
                             (const ChangeProfileContinuationProvider&)
                                 changeProfileContinuationProvider;

// Returns a coordinator for the account switching promo workflow with
// `preselectedIdentity`.
// `viewController` presents the sign-in.
// `browser` is the browser used to present the sign-in.
// `preselectedIdentity` is the identity preselected in the promo and must not
// be nil.
+ (SigninCoordinator*)
    accountSwitchingPromoCoordinatorWithBaseViewController:
        (UIViewController*)viewController
                                                   browser:(Browser*)browser
                                       preselectedIdentity:
                                           (id<SystemIdentity>)
                                               preselectedIdentity;

// Returns a coordinator to add an account.
// `viewController` presents the sign-in.
// `contextStyle` is used to customize content on screens.
// `accessPoint` access point from the sign-in where is started.
// The owner must be aware that the authentication view may have disappeared
// silently if `viewWillPersist` is NO.
+ (SigninCoordinator*)
    addAccountCoordinatorWithBaseViewController:
        (UIViewController*)viewController
                                        browser:(Browser*)browser
                                   contextStyle:(SigninContextStyle)contextStyle
                                    accessPoint:
                                        (signin_metrics::AccessPoint)accessPoint
                                 prefilledEmail:(NSString*)email
                           continuationProvider:
                               (const ChangeProfileContinuationProvider&)
                                   continuationProvider;

// Returns a coordinator for re-authentication workflow. This should only be
// called when the primary account is available.
// `viewController` presents the sign-in.
// `contextStyle` is used to customize content on screens.
// `accessPoint` access point from the sign-in where is started.
// `promoAction` is promo button used to trigger the sign-in.
// The owner must be aware that the authentication view may have disappeared
// silently if `viewWillPersist` is NO.
+ (SigninCoordinator*)
    primaryAccountReauthCoordinatorWithBaseViewController:
        (UIViewController*)viewController
                                                  browser:(Browser*)browser
                                             contextStyle:(SigninContextStyle)
                                                              contextStyle
                                              accessPoint:
                                                  (signin_metrics::AccessPoint)
                                                      accessPoint
                                              promoAction:
                                                  (signin_metrics::PromoAction)
                                                      promoAction
                                     continuationProvider:
                                         (const ChangeProfileContinuationProvider&)
                                             continuationProvider;

// Returns a coordinator for re-authentication workflow. This should only be
// called when there is no primary account.
// `viewController` presents the sign-in.
// `contextStyle` is used to customize content on screens.
// `accessPoint` access point from the sign-in where is started.
// `promoAction` is promo button used to trigger the sign-in.
// When `optionalHistorySync` is YES, the history sync opt-in can be skipped if
// the user previously declined it too often.
// The owner must be aware that the authentication view may have disappeared
// silently if `viewWillPersist` is NO.
+ (SigninCoordinator*)
    signinAndSyncReauthCoordinatorWithBaseViewController:
        (UIViewController*)viewController
                                                 browser:(Browser*)browser
                                            contextStyle:
                                                (SigninContextStyle)contextStyle
                                             accessPoint:
                                                 (signin_metrics::AccessPoint)
                                                     accessPoint
                                             promoAction:
                                                 (signin_metrics::PromoAction)
                                                     promoAction
                                     optionalHistorySync:
                                         (BOOL)optionalHistorySync
                                    continuationProvider:
                                        (const ChangeProfileContinuationProvider&)
                                            continuationProvider;

// Returns a coordinator to display the account consistency promo, which offers
// to sign in with an account available on the device, or to add an account if
// none are available.
// `viewController` presents the promo.
// `prefilledEmail` optionally specifies the email of the account to pre-select.
// The owner must be aware that the authentication view may have disappeared
// silently if `viewWillPersist` is NO.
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
                                               continuationProvider;

// Returns a coordinator to display the sign-in view then the history opt-in
// with  with its base `viewController`, the `browser`, from which `accessPoint`
// the sign in flow was initialized, using which `promoAction` (when relevant),
// when `optionalHistorySync` is YES, the history sync opt in will be presented
// if the user hasn't already approved it.
// `fullscreenPromo`: whether the promo should be displayed in a fullscreen
// modal.
// The owner must be aware that the authentication view may have disappeared
// silently if `viewWillPersist` is NO.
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
                                                  (signin_metrics::PromoAction)
                                                      promoAction
                                      optionalHistorySync:
                                          (BOOL)optionalHistorySync
                                          fullscreenPromo:(BOOL)fullscreenPromo
                                     continuationProvider:
                                         (const ChangeProfileContinuationProvider&)
                                             continuationProvider;

// Returns a coordinator to show the history sync.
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
                                    showSnackbar:(BOOL)showSnackbar;

// Returns a coordinator for signing users in using the `selectedAccountEmail`.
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
                                                        externalEntryPoint;

// ChromeCoordinator.
- (void)start NS_REQUIRES_SUPER;

@end

#endif  // IOS_CHROME_BROWSER_AUTHENTICATION_UI_BUNDLED_SIGNIN_SIGNIN_COORDINATOR_H_
