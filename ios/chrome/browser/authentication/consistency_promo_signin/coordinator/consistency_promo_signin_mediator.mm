// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/authentication/consistency_promo_signin/coordinator/consistency_promo_signin_mediator.h"

#import "base/functional/bind.h"
#import "base/memory/raw_ptr.h"
#import "components/prefs/pref_service.h"
#import "components/signin/core/browser/account_reconcilor.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/signin/public/browser/web_signin_tracker.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/signin/public/identity_manager/objc/identity_manager_observer_bridge.h"
#import "google_apis/gaia/gaia_id.h"
#import "ios/chrome/browser/authentication/ui_bundled/authentication_flow/authentication_flow.h"
#import "ios/chrome/browser/authentication/ui_bundled/authentication_flow/authentication_flow_delegate.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_utils.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_observer_bridge.h"
#import "ios/chrome/browser/signin/model/chrome_account_manager_service.h"
#import "ios/chrome/browser/signin/model/system_identity.h"

namespace {

// Sign-in time out duration.
constexpr base::TimeDelta kSigninTimeout = base::Seconds(10);

}  // namespace

@interface ConsistencyPromoSigninMediator () <AuthenticationFlowDelegate,
                                              AuthenticationServiceObserving,
                                              IdentityManagerObserving> {
  raw_ptr<ChromeAccountManagerService> _accountManagerService;
  raw_ptr<AuthenticationService> _authenticationService;
  raw_ptr<signin::IdentityManager> _identityManager;
  raw_ptr<AccountReconcilor> _accountReconcilor;
  raw_ptr<PrefService> _prefService;

  signin_metrics::AccessPoint _accessPoint;

  // List of gaia IDs added by the user with the consistency view. Used for
  // metrics.
  base::flat_set<GaiaId> _addedGaiaIDs;

  // Identity for the sign-in in progress.
  id<SystemIdentity> _signingIdentity;

  // Observer for changes to the user's Google identities.
  std::unique_ptr<signin::IdentityManagerObserverBridge>
      _identityManagerObserverBridge;

  // Observes AccountReconcilor and account cookies and determines whether the
  // web sign-in flow finished successfully or with an error.
  std::unique_ptr<signin::WebSigninTracker> _webSigninTracker;
  AuthenticationFlow* _authenticationFlow;
  // True if the mediator was initialized with no existing account on device.
  // Kept for metrics reasons.
  BOOL _initializedWithDefaultAccount;

  // Observer for auth service status changes.
  std::unique_ptr<AuthenticationServiceObserverBridge>
      _authServiceObserverBridge;

  // Block to execute before a change in profile.
  ProceduralBlock _prepareChangeProfile;
  // Provides the continuation to run after a change in profile.
  ChangeProfileContinuationProvider _continuationProvider;
}

@end

@implementation ConsistencyPromoSigninMediator

// `continuationProvider` is passed by const ref because OCMock calls
// `NSGetSizeAndAlignment()` on mocked Objective-C arguments, which throws on
// by-value `base::RepeatingCallback` Objective-C type encodings.
- (instancetype)
    initWithAccountManagerService:
        (ChromeAccountManagerService*)accountManagerService
            authenticationService:(AuthenticationService*)authenticationService
                  identityManager:(signin::IdentityManager*)identityManager
                accountReconcilor:(AccountReconcilor*)accountReconcilor
                  userPrefService:(PrefService*)userPrefService
                      accessPoint:(signin_metrics::AccessPoint)accessPoint
             prepareChangeProfile:(ProceduralBlock)prepareChangeProfile
             continuationProvider:(const ChangeProfileContinuationProvider&)
                                      continuationProvider {
  self = [super init];
  if (self) {
    CHECK(identityManager);
    CHECK(accountManagerService);
    CHECK(authenticationService->SigninEnabled());
    CHECK(accountReconcilor);
    CHECK(userPrefService);
    CHECK(continuationProvider);
    _accountManagerService = accountManagerService;
    _authenticationService = authenticationService;
    _identityManager = identityManager;
    _accountReconcilor = accountReconcilor;
    _prefService = userPrefService;
    _accessPoint = accessPoint;
    _prepareChangeProfile = [prepareChangeProfile copy];
    _continuationProvider = continuationProvider;
    _authServiceObserverBridge =
        std::make_unique<AuthenticationServiceObserverBridge>(
            authenticationService, self);
    _identityManagerObserverBridge =
        std::make_unique<signin::IdentityManagerObserverBridge>(
            _identityManager, self);

    _initializedWithDefaultAccount =
        signin::GetDefaultIdentityOnDevice(_identityManager,
                                           _accountManagerService) != nil;

    if (_initializedWithDefaultAccount) {
      RecordConsistencyPromoUserAction(
          signin_metrics::AccountConsistencyPromoAction::SHOWN, _accessPoint);
    } else {
      RecordConsistencyPromoUserAction(
          signin_metrics::AccountConsistencyPromoAction::
              SHOWN_WITH_NO_DEVICE_ACCOUNT,
          _accessPoint);
    }
  }
  return self;
}

- (void)dealloc {
  CHECK(!_accountManagerService && !_authenticationService &&
        !_identityManager && !_accountReconcilor && !_prefService &&
        !_identityManagerObserverBridge.get() && !_authServiceObserverBridge)
      << "_accountManagerService: " << _accountManagerService
      << ", _authenticationService: " << _authenticationService
      << ", _identityManager: " << _identityManager
      << ", _accountReconcilor: " << _accountReconcilor
      << ", _prefService: " << _prefService
      << ", _identityManagerObserverBridge: "
      << _identityManagerObserverBridge.get();
}

#pragma mark - Properties

- (BOOL)isSigninInProgress {
  return _authenticationFlow != nil || _webSigninTracker != nullptr;
}

#pragma mark - Public

- (void)disconnectWithResult:
    (const SigninCoordinatorResultOrIdentity&)signinResult {
  if (signinResult.has_value()) {
    CHECK(_signingIdentity);
    id<SystemIdentity> signingIdentity = _signingIdentity;
    id<SystemIdentity> defaultIdentity = signin::GetDefaultIdentityOnDevice(
        _identityManager, _accountManagerService);
    DCHECK(defaultIdentity);
    if (!_initializedWithDefaultAccount) {
      // Added identity, from having no existing account.
      RecordConsistencyPromoUserAction(
          signin_metrics::AccountConsistencyPromoAction::
              SIGNED_IN_WITH_NO_DEVICE_ACCOUNT,
          _accessPoint);
    } else if (_addedGaiaIDs.contains(signingIdentity.gaiaId)) {
      // Added identity.
      RecordConsistencyPromoUserAction(
          signin_metrics::AccountConsistencyPromoAction::
              SIGNED_IN_WITH_ADDED_ACCOUNT,
          _accessPoint);
    } else if ([defaultIdentity isEqual:signingIdentity]) {
      // Default identity.
      RecordConsistencyPromoUserAction(
          signin_metrics::AccountConsistencyPromoAction::
              SIGNED_IN_WITH_DEFAULT_ACCOUNT,
          _accessPoint);
    } else {
      // Other identity.
      RecordConsistencyPromoUserAction(
          signin_metrics::AccountConsistencyPromoAction::
              SIGNED_IN_WITH_NON_DEFAULT_ACCOUNT,
          _accessPoint);
    }
  } else {
    switch (signinResult.error()) {
      case SigninCoordinatorResultCanceledByUser: {
        RecordConsistencyPromoUserAction(
            signin_metrics::AccountConsistencyPromoAction::DISMISSED_BUTTON,
            _accessPoint);
        break;
      }
      case SigninCoordinatorResultDisabled:
      case SigninCoordinatorResultInterrupted:
      case SigninCoordinatorProfileSwitch: {
        RecordConsistencyPromoUserAction(
            signin_metrics::AccountConsistencyPromoAction::DISMISSED_OTHER,
            _accessPoint);
        break;
      }
      case SigninCoordinatorUINotAvailable:
        NOTREACHED();
    }
  }
  [self disconnect];
}

- (void)disconnectWithSwipeDismissal {
  RecordConsistencyPromoUserAction(
      signin_metrics::AccountConsistencyPromoAction::DISMISSED_SWIPE_DOWN,
      _accessPoint);
  [self disconnect];
}

- (void)systemIdentityAdded:(id<SystemIdentity>)identity {
  _addedGaiaIDs.insert(identity.gaiaId);
}

- (void)signinWithAuthenticationFlow:(AuthenticationFlow*)authenticationFlow {
  _authenticationFlow = authenticationFlow;
  _signingIdentity = authenticationFlow.identity;
  if (_accessPoint == signin_metrics::AccessPoint::kWebSignin) {
    // Reset dismissal count if the user wants to sign-in.
    _prefService->SetInteger(prefs::kSigninWebSignDismissalCount, 0);
  }
  _authenticationFlow.delegate = self;
  [_authenticationFlow startSignIn];
  [self.delegate consistencyPromoSigninMediatorSigninStarted:self];
}

#pragma mark - AuthenticationFlowDelegate

- (void)authenticationFlowDidFetchHostedDomain:(NSString*)hostedDomain {
  if (hostedDomain.length > 0) {
    RecordConsistencyPromoUserAction(
        signin_metrics::AccountConsistencyPromoAction::
            SIGNIN_STARTED_WITH_MANAGED_ACCOUNT,
        _accessPoint);
  } else {
    RecordConsistencyPromoUserAction(
        signin_metrics::AccountConsistencyPromoAction::
            SIGNIN_STARTED_WITH_NON_MANAGED_ACCOUNT,
        _accessPoint);
  }
}

- (void)authenticationFlowDidSignInInSameProfileWithIdentity:
            (id<SystemIdentity>)identity
                                           cancelationReason:
                                               (signin_ui::CancelationReason)
                                                   cancelationReason
                                                  completion:(ProceduralBlock)
                                                                 completion {
  CHECK(completion);
  if (!_identityManager) {
    completion();
    // The mediator was already disconnected, nothing to do.
    return;
  }
  _authenticationFlow = nil;
  switch (cancelationReason) {
    case signin_ui::CancelationReason::kNotCanceled:
      break;
    case signin_ui::CancelationReason::kAgeMismatchCanceledStaySignedOut:
      RecordConsistencyPromoUserAction(
          signin_metrics::AccountConsistencyPromoAction::
              IOS_AUTH_FLOW_CANCELLED_OR_FAILED,
          _accessPoint);
      [self.delegate consistencyPromoSigninMediatorSignInCancelled:self];
      // User wants to skip signin from the Age Mismatch prompt. Dismiss the
      // consistency promo.
      [self.delegate
          consistencyPromoSigninMediatorDidCancelToStaySignedOut:self
                                                      completion:completion];
      return;
    case signin_ui::CancelationReason::kUserCanceled:
    case signin_ui::CancelationReason::kFailed:
    case signin_ui::CancelationReason::kAgeMismatchCanceled:
    case signin_ui::CancelationReason::kSignInNotAllowed:
      RecordConsistencyPromoUserAction(
          signin_metrics::AccountConsistencyPromoAction::
              IOS_AUTH_FLOW_CANCELLED_OR_FAILED,
          _accessPoint);
      [self.delegate consistencyPromoSigninMediatorSignInCancelled:self];
      completion();
      return;
  }
  if (_accessPoint != signin_metrics::AccessPoint::kWebSignin) {
    [self.delegate consistencyPromoSigninMediatorSignInDone:self
                                               withIdentity:_signingIdentity
                                                 completion:completion];
    return;
  }
  // For kWebSignin access point, wait for sign-in cookies before reporting
  // success.
  CoreAccountId accountId = CoreAccountId::FromGaiaId(_signingIdentity.gaiaId);
  __weak __typeof(self) weakSelf = self;
  base::RepeatingCallback<void(signin::WebSigninTracker::Result)> callback =
      base::BindRepeating(
          [](__typeof(self) strongSelf, ProceduralBlock completion,
             signin::WebSigninTracker::Result result) {
            [strongSelf webSigninFinishedWithResult:result
                                         completion:completion];
          },
          weakSelf, completion);
  _webSigninTracker =
      [self.delegate trackWebSigninWithIdentityManager:_identityManager
                                     accountReconcilor:_accountReconcilor
                                         signinAccount:accountId
                                          withCallback:callback
                                           withTimeout:kSigninTimeout];
  // TODO(crbug.com/570450501): Stub the tracker in tests and remove this check.
  if (_webSigninTracker) {
    _webSigninTracker->Start();
  }
}

- (void)authenticationFlowWillSwitchProfileWithReadyCompletion:
    (ReadyForProfileSwitchingCompletion)readyCompletion {
  _authenticationFlow.delegate = nil;
  _authenticationFlow = nil;
  if (_prepareChangeProfile) {
    _prepareChangeProfile();
  }
  std::move(readyCompletion).Run(_continuationProvider.Run());
}

#pragma mark - Private

// Releases all services, observers, and in-flight sign-in state.
- (void)disconnect {
  _authServiceObserverBridge.reset();
  _identityManagerObserverBridge.reset();
  _webSigninTracker.reset();
  _accountManagerService = nullptr;
  _authenticationService = nullptr;
  _identityManager = nullptr;
  _accountReconcilor = nullptr;
  _prefService = nullptr;
  _prepareChangeProfile = nil;
  _continuationProvider.Reset();
  // Interrupt `_authenticationFlow` after clearing `_identityManager` so its
  // synchronous completion callback recognizes the mediator is disconnecting.
  [_authenticationFlow interrupt];
  _authenticationFlow = nil;
}

// Called by _webSigninTracker when the result of the web sign-in flow is known.
- (void)webSigninFinishedWithResult:(signin::WebSigninTracker::Result)result
                         completion:(ProceduralBlock)completion {
  CHECK(completion);
  _webSigninTracker.reset();
  switch (result) {
    case signin::WebSigninTracker::Result::kSuccess:
      [self.delegate consistencyPromoSigninMediatorSignInDone:self
                                                 withIdentity:_signingIdentity
                                                   completion:completion];
      break;
    case signin::WebSigninTracker::Result::kOtherError:
      [self cancelSigninWithError:ConsistencyPromoSigninMediatorErrorGeneric];
      break;
    case signin::WebSigninTracker::Result::kAuthError:
      [self cancelSigninWithError:ConsistencyPromoSigninMediatorErrorAuth];
      break;
    case signin::WebSigninTracker::Result::kTimeout:
      [self cancelSigninWithError:ConsistencyPromoSigninMediatorErrorTimeout];
      break;
  }
  completion();
}

// Cancels sign-in and calls the delegate to display the error.
- (void)cancelSigninWithError:(ConsistencyPromoSigninMediatorError)error {
  if (!_authenticationService) {
    return;
  }
  id<SystemIdentity> signinIdentity = _signingIdentity;
  _signingIdentity = nil;
  _authenticationFlow = nil;
  switch (error) {
    case ConsistencyPromoSigninMediatorErrorTimeout:
      RecordConsistencyPromoUserAction(
          signin_metrics::AccountConsistencyPromoAction::TIMEOUT_ERROR_SHOWN,
          _accessPoint);
      break;
    case ConsistencyPromoSigninMediatorErrorGeneric:
      RecordConsistencyPromoUserAction(
          signin_metrics::AccountConsistencyPromoAction::GENERIC_ERROR_SHOWN,
          _accessPoint);
      break;
    case ConsistencyPromoSigninMediatorErrorAuth:
      RecordConsistencyPromoUserAction(
          signin_metrics::AccountConsistencyPromoAction::AUTH_ERROR_SHOWN,
          _accessPoint);
      break;
  }
  _authenticationService->SignOut(signin_metrics::ProfileSignout::kAbortSignin);
  [self.delegate consistencyPromoSigninMediator:self
                                 errorDidHappen:error
                                   withIdentity:signinIdentity];
}

#pragma mark - IdentityManagerObserving

- (void)primaryAccountDidChange:
    (const signin::PrimaryAccountChangeEvent&)event {
  if (_authenticationFlow) {
    // If the authentication is in progress, its callback will deal with
    // dismissing the view.
    return;
  }
  if (_identityManager->HasPrimaryAccount(signin::ConsentLevel::kSignin)) {
    // The user is signed-in, no more sign-in is needed.
    // This can occur if, in another scene, the user is in a managed profile,
    // and switch to a personal account P. Indeed, in this scenario, the other
    // scene switch to the personal profile, which is the one used in this
    // mediator, and sign-in the account P in this profile. Since the current
    // profile will be signed-in, the sign-in view should be dismissed.
    [self.delegate consistencyPromoSigninMediatorSignInIsImpossible:self];
  }
}

#pragma mark - AuthenticationServiceObserving

- (void)onServiceStatusChanged {
  if (!_authenticationService->SigninEnabled()) {
    // Signin is now disabled, so the consistency default account must be
    // stopped.
    [self.delegate consistencyPromoSigninMediatorSignInIsImpossible:self];
  }
}

@end
