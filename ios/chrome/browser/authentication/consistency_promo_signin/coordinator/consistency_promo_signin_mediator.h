// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AUTHENTICATION_CONSISTENCY_PROMO_SIGNIN_COORDINATOR_CONSISTENCY_PROMO_SIGNIN_MEDIATOR_H_
#define IOS_CHROME_BROWSER_AUTHENTICATION_CONSISTENCY_PROMO_SIGNIN_COORDINATOR_CONSISTENCY_PROMO_SIGNIN_MEDIATOR_H_

#import <Foundation/Foundation.h>

#import <memory>
#import <optional>

#import "base/functional/callback_forward.h"
#import "base/ios/block_types.h"
#import "components/signin/public/browser/web_signin_tracker.h"
#import "ios/chrome/browser/authentication/ui_bundled/change_profile_continuation_provider.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_constants.h"

class AccountReconcilor;
@class AuthenticationFlow;
class AuthenticationService;
class ChromeAccountManagerService;
@class ConsistencyPromoSigninMediator;
class PrefService;
@protocol SystemIdentity;

namespace signin {
class IdentityManager;
}  // namespace signin

namespace signin_metrics {
enum class AccessPoint : int;
}

// Sign-in error.
typedef NS_ENUM(NSInteger, ConsistencyPromoSigninMediatorError) {
  // Time out error.
  ConsistencyPromoSigninMediatorErrorTimeout,
  // Generic error.
  ConsistencyPromoSigninMediatorErrorGeneric,
  // Auth error.
  ConsistencyPromoSigninMediatorErrorAuth,
};

// Delegate for ConsistencyPromoSigninMediator.
@protocol ConsistencyPromoSigninMediatorDelegate <NSObject>

// Called when the sign-in flow is started. One of the following will be called
// to finish the sign-in flow (once the cookies are available or not, or when
// the flow is cancelled):
// -[id<ConsistencyPromoSigninMediatorDelegate>
// consistencyPromoSigninMediatorSignInDone:withIdentity:]
// -[id<ConsistencyPromoSigninMediatorDelegate>
// consistencyPromoSigninMediatorGenericErrorDidHappen:]
// -[id<ConsistencyPromoSigninMediatorDelegate>
// consistencyPromoSigninMediatorSignInCancelled:]
- (void)consistencyPromoSigninMediatorSigninStarted:
    (ConsistencyPromoSigninMediator*)mediator;

// Called if the sign-in is successful.
// Requests to stop the coordinator asynchrously, then execute `completion`.
- (void)consistencyPromoSigninMediatorSignInDone:
            (ConsistencyPromoSigninMediator*)mediator
                                    withIdentity:(id<SystemIdentity>)identity
                                      completion:(ProceduralBlock)completion;

// Called if it became impossible to sign-in through the consistency promo.
// Either sign-in is disabled or the user is already signed-in.
// This can occur because, during a sign-in, only the scenes of the current
// profile are blocked. Other profiles can still be used to either switch to a
// personal account or disable sign-in.
- (void)consistencyPromoSigninMediatorSignInIsImpossible:
    (ConsistencyPromoSigninMediator*)mediator;

// Called if the sign-in is cancelled.
- (void)consistencyPromoSigninMediatorSignInCancelled:
    (ConsistencyPromoSigninMediator*)mediator;

// Called if the sign-in is cancelled and the user wants to stay signed out.
// Asynchronously stops the coordinator, then execute completion.
- (void)consistencyPromoSigninMediatorDidCancelToStaySignedOut:
            (ConsistencyPromoSigninMediator*)mediator
                                                    completion:(ProceduralBlock)
                                                                   completion;

// Called if there is sign-in error.
- (void)consistencyPromoSigninMediator:(ConsistencyPromoSigninMediator*)mediator
                        errorDidHappen:
                            (ConsistencyPromoSigninMediatorError)error
                          withIdentity:(id<SystemIdentity>)identity;

// Called to create a WebSigninTracker object during the web sign-in flow.
- (std::unique_ptr<signin::WebSigninTracker>)
    trackWebSigninWithIdentityManager:(signin::IdentityManager*)identityManager
                    accountReconcilor:(AccountReconcilor*)accountReconcilor
                        signinAccount:(const CoreAccountId&)signin_account
                         withCallback:
                             (const base::RepeatingCallback<void(
                                  signin::WebSigninTracker::Result)>&)callback
                          withTimeout:
                              (const std::optional<base::TimeDelta>&)timeout;

@end

// Mediator for ConsistencyPromoSigninCoordinator.
@interface ConsistencyPromoSigninMediator : NSObject

@property(nonatomic, weak) id<ConsistencyPromoSigninMediatorDelegate> delegate;

// YES while sign-in is in progress, including while waiting for web sign-in
// completion.
@property(nonatomic, readonly, getter=isSigninInProgress) BOOL signinInProgress;

- (instancetype)init NS_UNAVAILABLE;

// Initializes the mediator.
// `prepareChangeProfile` is a block to execute before a profile switch (can be
// nil).
// `continuationProvider` provides the continuation to execute after a profile
// switch.
- (instancetype)
    initWithAccountManagerService:
        (ChromeAccountManagerService*)accountManagerService
            authenticationService:(AuthenticationService*)authenticationService
                  identityManager:(signin::IdentityManager*)identityManager
                accountReconcilor:(AccountReconcilor*)accountReconcilor
                  userPrefService:(PrefService*)userPrefService
                      accessPoint:(signin_metrics::AccessPoint)accessPoint
             prepareChangeProfile:(ProceduralBlock)prepareChangeProfile
             continuationProvider:
                 (const ChangeProfileContinuationProvider&)continuationProvider
    NS_DESIGNATED_INITIALIZER;

// Disconnects the mediator. Passed by const ref because OCMock calls
// `NSGetSizeAndAlignment()` on mocked Objective-C arguments, which throws on
// by-value `base::expected` Objective-C type encodings.
- (void)disconnectWithResult:
    (const SigninCoordinatorResultOrIdentity&)signinResult;

// Disconnects the mediator after an interactive swipe-down or outside-tap
// dismissal, recording `DISMISSED_SWIPE_DOWN`.
- (void)disconnectWithSwipeDismissal;

// Records when an identity is added by a subscreen of the web sign-in dialogs.
- (void)systemIdentityAdded:(id<SystemIdentity>)identity;

// Starts the sign-in flow.
- (void)signinWithAuthenticationFlow:(AuthenticationFlow*)authenticationFlow;

@end

#endif  // IOS_CHROME_BROWSER_AUTHENTICATION_CONSISTENCY_PROMO_SIGNIN_COORDINATOR_CONSISTENCY_PROMO_SIGNIN_MEDIATOR_H_
