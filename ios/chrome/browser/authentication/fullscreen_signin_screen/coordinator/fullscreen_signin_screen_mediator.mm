// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/authentication/fullscreen_signin_screen/coordinator/fullscreen_signin_screen_mediator.h"

#import <UIKit/UIKit.h>

#import <algorithm>
#import <memory>
#import <optional>
#import <utility>

#import "base/cancelable_callback.h"
#import "base/check.h"
#import "base/check_op.h"
#import "base/containers/flat_set.h"
#import "base/feature_list.h"
#import "base/functional/bind.h"
#import "base/memory/raw_ptr.h"
#import "base/metrics/histogram_functions.h"
#import "base/metrics/user_metrics.h"
#import "base/metrics/user_metrics_action.h"
#import "base/not_fatal_until.h"
#import "base/strings/sys_string_conversions.h"
#import "base/time/time.h"
#import "components/metrics/metrics_pref_names.h"
#import "components/metrics/metrics_reporting_choice_service.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/signin/public/base/signin_switches.h"
#import "components/signin/public/browser/account_preview_data_service.h"
#import "components/signin/public/browser/account_switching_promo_logger.h"
#import "components/signin/public/identity_manager/account_info.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/signin/public/identity_manager/objc/identity_manager_observer_bridge.h"
#import "components/sync/protocol/sync_enums.pb.h"
#import "components/sync/service/sync_service.h"
#import "components/web_resource/web_resource_pref_names.h"
#import "google_apis/gaia/core_account_id.h"
#import "google_apis/gaia/gaia_id.h"
#import "ios/chrome/browser/authentication/fullscreen_signin_screen/coordinator/fullscreen_signin_screen_mediator_delegate.h"
#import "ios/chrome/browser/authentication/fullscreen_signin_screen/ui/fullscreen_signin_screen_consumer.h"
#import "ios/chrome/browser/authentication/ui_bundled/authentication_flow/authentication_flow.h"
#import "ios/chrome/browser/authentication/ui_bundled/authentication_flow/authentication_flow_delegate.h"
#import "ios/chrome/browser/authentication/ui_bundled/change_profile_continuation_provider.h"
#import "ios/chrome/browser/authentication/ui_bundled/enterprise/enterprise_utils.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/account_preview_preference_string_utils.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/logging/first_run_signin_logger.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/logging/user_signin_logger.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_utils.h"
#import "ios/chrome/browser/first_run/model/first_run_metrics.h"
#import "ios/chrome/browser/first_run/public/first_run_util.h"
#import "ios/chrome/browser/policy/model/policy_util.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_observer_bridge.h"
#import "ios/chrome/browser/signin/model/avatar/avatar_provider.h"
#import "ios/chrome/browser/signin/model/chrome_account_manager_service.h"
#import "ios/chrome/browser/signin/model/constants.h"
#import "ios/chrome/browser/signin/model/system_identity.h"
#import "ios/chrome/browser/sync/model/enterprise_utils.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util_mac.h"

namespace {
// Represents the state of the screen relevant to the First Run.
enum class SigninScreenState {
  // The screen is the first screen in the FRE sequence.
  kFirstRunAsFirstScreen,
  // The screen is in the FRE sequence, but is not the first screen.
  kFirstRunAsOtherScreen,
  // The screen is shown as the fullscreen sign-in promo.
  // TODO(crbug.com/581201648): Refactor `FullscreenSigninScreen` to reduce the
  // number of overlapping enums and avoid branching on access points in
  // `SigninScreenState`.
  kFullscreenSigninPromo,
  // The screen is shown as the account switching promo.
  kAccountSwitchingPromo,
  // The screen is part of deeplink flow.
  kDeeplink,
  // The screen is not part of any of the previous flow.
  kOther,
};
}  // namespace

@interface FullscreenSigninScreenMediator () <AuthenticationFlowDelegate,
                                              AuthenticationServiceObserving,
                                              IdentityManagerObserving> {
}

// Application local pref.
@property(nonatomic, assign) PrefService* localPrefService;
// User pref.
@property(nonatomic, assign) PrefService* prefService;
// Sync service.
@property(nonatomic, assign) syncer::SyncService* syncService;
// Logger used to record sign in metrics.
@property(nonatomic, strong) UserSigninLogger* logger;
// Whether the user attempted to sign in (the attempt can be successful, failed
// or canceled).
@property(nonatomic, assign, readwrite)
    first_run::SignInAttemptStatus attemptStatus;
// Whether there was existing accounts when the screen was presented.
@property(nonatomic, assign) BOOL hadIdentitiesAtStartup;
// Override this property in readwrite.
@property(nonatomic, assign, readwrite) BOOL signinInProgress;

@end

@implementation FullscreenSigninScreenMediator {
  // Account manager service to retrieve Chrome identities.
  raw_ptr<ChromeAccountManagerService> _accountManagerService;
  // Authentication service for sign in.
  raw_ptr<AuthenticationService> _authenticationService;
  // Identity manager to retrieve Chrome identities.
  raw_ptr<signin::IdentityManager> _identityManager;
  // Account preview data service to retrieve account preference.
  raw_ptr<signin::AccountPreviewDataService> _accountPreviewDataService;
  // Logger for the account switching promo events. Only set when
  // `_screenState` is `SigninScreenState::kAccountSwitchingPromo`.
  std::unique_ptr<signin::AccountSwitchingPromoLogger>
      _accountSwitchingPromoLogger;
  // Active authentication flow while sign-in is in progress.
  AuthenticationFlow* _authenticationFlow;
  std::unique_ptr<signin::IdentityManagerObserverBridge>
      _identityManagerObserver;
  // State of the sign-in screen.
  SigninScreenState _screenState;
  // Access point from which the sign-in screen was triggered.
  signin_metrics::AccessPoint _accessPoint;
  // The identity pre-selected by the screen (preferred account if selected,
  // otherwise first device account).
  id<SystemIdentity> _defaultIdentity;
  // List of Gaia IDs added by the user during the sign-in flow. Used for
  // metrics.
  base::flat_set<GaiaId> _addedGaiaIDs;
  ChangeProfileContinuationProvider _changeProfileContinuationProvider;

  // Initial primary and target Gaia IDs when presenting the account switching
  // promo.
  GaiaId _initialPrimaryGaiaId;
  GaiaId _initialTargetGaiaId;

  // Observer for auth service status changes.
  std::unique_ptr<AuthenticationServiceObserverBridge>
      _authServiceObserverBridge;

  // Cancelable callback for the FRE preferred account request.
  base::CancelableOnceCallback<void(
      std::optional<
          signin::AccountPreviewDataService::AccountPreviewPreference>)>
      _preferredAccountCallback;
}

- (instancetype)
        initWithAccountManagerService:
            (ChromeAccountManagerService*)accountManagerService
                authenticationService:
                    (AuthenticationService*)authenticationService
                      identityManager:(signin::IdentityManager*)identityManager
            accountPreviewDataService:
                (signin::AccountPreviewDataService*)accountPreviewDataService
                     localPrefService:(PrefService*)localPrefService
                          prefService:(PrefService*)prefService
                          syncService:(syncer::SyncService*)syncService
          accountSwitchingPromoLogger:
              (std::unique_ptr<signin::AccountSwitchingPromoLogger>)
                  accountSwitchingPromoLogger
                     selectedIdentity:(id<SystemIdentity>)selectedIdentity
                          accessPoint:(signin_metrics::AccessPoint)accessPoint
                          promoAction:(signin_metrics::PromoAction)promoAction
                profileMetricsService:
                    (metrics::ProfileMetricsService*)profileMetricsService
    changeProfileContinuationProvider:(const ChangeProfileContinuationProvider&)
                                          changeProfileContinuationProvider {
  self = [super init];
  if (self) {
    CHECK(changeProfileContinuationProvider);
    _changeProfileContinuationProvider = changeProfileContinuationProvider;
    CHECK(accountManagerService);
    CHECK(authenticationService);
    CHECK(identityManager);
    CHECK(localPrefService);
    CHECK(prefService);
    CHECK(syncService);

    _UMAReportingUserChoice = kDefaultMetricsReportingCheckboxValue;
    _accountManagerService = accountManagerService;
    _authenticationService = authenticationService;
    _identityManager = identityManager;
    _accountPreviewDataService = accountPreviewDataService;
    _authServiceObserverBridge =
        std::make_unique<AuthenticationServiceObserverBridge>(
            authenticationService, self);
    _identityManagerObserver =
        std::make_unique<signin::IdentityManagerObserverBridge>(
            _identityManager, self);
    _localPrefService = localPrefService;
    _prefService = prefService;
    _syncService = syncService;
    _selectedIdentity = selectedIdentity;
    _defaultIdentity = selectedIdentity;
    _accessPoint = accessPoint;

    _hadIdentitiesAtStartup = !_identityManager->GetAccountsOnDevice().empty();

    if (accessPoint == signin_metrics::AccessPoint::kStartPage) {
      if (!_localPrefService->GetBoolean(prefs::kEulaAccepted)) {
        _screenState = SigninScreenState::kFirstRunAsFirstScreen;
      } else {
        _screenState = SigninScreenState::kFirstRunAsOtherScreen;
      }
    } else if (accessPoint == signin_metrics::AccessPoint::kDeepLinkDefault) {
      _screenState = SigninScreenState::kDeeplink;
    } else if (accessPoint ==
               signin_metrics::AccessPoint::kFullscreenSigninPromo) {
      _screenState = SigninScreenState::kFullscreenSigninPromo;
    } else if (accessPoint ==
               signin_metrics::AccessPoint::kAccountSwitchingPromo) {
      _screenState = SigninScreenState::kAccountSwitchingPromo;
    } else {
      _screenState = SigninScreenState::kOther;
    }

    if (_screenState == SigninScreenState::kAccountSwitchingPromo) {
      CHECK(base::FeatureList::IsEnabled(
          switches::kEnableAccountPreviewSwitchingAccount));
      CHECK(accountSwitchingPromoLogger);
      CHECK(selectedIdentity);
      id<SystemIdentity> primaryIdentity =
          authenticationService->GetPrimaryIdentity();
      CHECK(primaryIdentity);
      _accountSwitchingPromoLogger = std::move(accountSwitchingPromoLogger);
      _initialPrimaryGaiaId = primaryIdentity.gaiaId;
      _initialTargetGaiaId = selectedIdentity.gaiaId;
      CHECK(!_initialPrimaryGaiaId.empty());
      CHECK(!_initialTargetGaiaId.empty());
      CHECK_NE(_initialPrimaryGaiaId, _initialTargetGaiaId);
      _accountSwitchingPromoLogger->LogPromoTriggered();
    } else {
      CHECK(!accountSwitchingPromoLogger);
    }

    switch (_screenState) {
      case SigninScreenState::kDeeplink:
      case SigninScreenState::kFullscreenSigninPromo:
      case SigninScreenState::kAccountSwitchingPromo:
      case SigninScreenState::kOther:
        _logger = [[UserSigninLogger alloc]
              initWithAccessPoint:accessPoint
                      promoAction:promoAction
            profileMetricsService:profileMetricsService];
        break;
      case SigninScreenState::kFirstRunAsFirstScreen:
      case SigninScreenState::kFirstRunAsOtherScreen:
        _logger = [[FirstRunSigninLogger alloc]
              initWithAccessPoint:accessPoint
                      promoAction:promoAction
            profileMetricsService:profileMetricsService];
        break;
    }

    _ignoreDismissGesture =
        accessPoint == signin_metrics::AccessPoint::kStartPage ||
        accessPoint == signin_metrics::AccessPoint::kForcedSignin;

    [_logger logSigninStarted];
  }
  return self;
}

- (void)dealloc {
  CHECK(!_accountManagerService);
  CHECK(!_authenticationService);
  CHECK(!_identityManager);
  CHECK(!_accountPreviewDataService);
  CHECK(!_accountSwitchingPromoLogger, base::NotFatalUntil::M170);
  CHECK(!_authenticationFlow);
  CHECK(_preferredAccountCallback.IsCancelled());
  CHECK(!self.localPrefService);
  CHECK(!self.prefService);
  CHECK(!self.syncService);
}

- (void)disconnect {
  // `-disconnect` is called for all outcomes when the coordinator stops.
  // Accepted and explicitly dismissed outcomes have already been recorded. Any
  // other dismissal (including when the promo is dismissed due to the scene
  // being closed or opening a URL from another app) is counted as ignored.
  _accountSwitchingPromoLogger.reset();
  if (!_preferredAccountCallback.IsCancelled()) {
    [self stopWaitingForPreferredAccount];
  }
  _consumer = nil;
  _delegate = nil;
  _defaultIdentity = nil;
  _authServiceObserverBridge.reset();
  _accountManagerService = nullptr;
  _authenticationService = nullptr;
  _identityManager = nullptr;
  _accountPreviewDataService = nullptr;
  self.localPrefService = nullptr;
  self.prefService = nullptr;
  self.syncService = nullptr;
  _identityManagerObserver.reset();
  self.signinInProgress = NO;
  [_authenticationFlow interrupt];
  _authenticationFlow = nil;
}

- (void)startSignInWithAuthenticationFlow:
    (AuthenticationFlow*)authenticationFlow {
  CHECK(!self.signinInProgress);
  CHECK(!_authenticationFlow);
  // The UI is disabled while waiting for the preferred account.
  CHECK(_preferredAccountCallback.IsCancelled());
  self.signinInProgress = YES;
  _authenticationFlow = authenticationFlow;
  [self userAttemptedToSignin];
  RecordMetricsReportingDefaultState();

  // The sign-in screen should not be displayed if the user is already
  // signed-in, unless the flow explicitly allows an already signed-in user.
  CHECK([self allowsAlreadySignedIn] ||
        !_authenticationService->HasPrimaryIdentity());
  [self.consumer setUIEnabled:NO];
  _authenticationFlow.delegate = self;
  [_authenticationFlow startSignIn];
}

- (void)cancelSignInScreenWithCompletion:(ProceduralBlock)completion {
  // The sign-in screen should not be displayed if the user is already
  // signed-in, unless the flow explicitly allows an already signed-in user.
  CHECK([self allowsAlreadySignedIn] ||
        !_authenticationService->HasPrimaryIdentity());
  // TODO(crbug.com/583675466): Use a more appropriate histogram instead of
  // `AccountConsistencyPromoAction`.
  signin_metrics::RecordConsistencyPromoUserAction(
      signin_metrics::AccountConsistencyPromoAction::DISMISSED_BUTTON,
      _accessPoint);
  if (_accountSwitchingPromoLogger) {
    _accountSwitchingPromoLogger->LogExplicitlyDismissed();
  }
  if (completion) {
    completion();
  }
}

- (void)userAttemptedToSignin {
  DCHECK_NE(self.attemptStatus,
            first_run::SignInAttemptStatus::SKIPPED_BY_POLICY);
  DCHECK_NE(self.attemptStatus, first_run::SignInAttemptStatus::NOT_SUPPORTED);
  self.attemptStatus = first_run::SignInAttemptStatus::ATTEMPTED;
}

- (void)systemIdentityAdded:(id<SystemIdentity>)identity {
  CHECK(identity);
  _addedGaiaIDs.insert(identity.gaiaId);
}

- (void)finishPresentingWithSignIn:(BOOL)signIn {
  if (self.TOSLinkWasTapped) {
    base::RecordAction(base::UserMetricsAction("MobileFreTOSLinkTapped"));
  }
  if (self.UMALinkWasTapped) {
    base::RecordAction(base::UserMetricsAction("MobileFreUMALinkTapped"));
  }
  if ([self isFirstRun]) {
    first_run::FirstRunStage firstRunStage =
        signIn ? first_run::kWelcomeAndSigninScreenCompletionWithSignIn
               : first_run::kWelcomeAndSigninScreenCompletionWithoutSignIn;
    base::UmaHistogramEnumeration(first_run::kFirstRunStageHistogram,
                                  firstRunStage);
    RecordFirstRunSignInMetrics(_identityManager, self.attemptStatus,
                                self.hadIdentitiesAtStartup);
  }
  if (_screenState == SigninScreenState::kFirstRunAsFirstScreen) {
    self.localPrefService->SetBoolean(prefs::kEulaAccepted, true);
    self.localPrefService->SetBoolean(metrics::prefs::kMetricsReportingEnabled,
                                      self.UMAReportingUserChoice);
    self.localPrefService->CommitPendingWrite();
  }
}

#pragma mark - Properties

- (void)setConsumer:(id<FullscreenSigninScreenConsumer>)consumer {
  DCHECK(consumer);
  DCHECK(!_consumer);
  _consumer = consumer;
  BOOL signinForcedOrAvailable = NO;
  switch (_authenticationService->GetServiceStatus()) {
    case AuthenticationService::ServiceStatus::SigninForcedByPolicy:
      self.attemptStatus = first_run::SignInAttemptStatus::NOT_ATTEMPTED;
      signinForcedOrAvailable = YES;
      // The user is already signed in during the account switching promo and
      // switching accounts is optional, so the promo must not be displayed as
      // a forced sign-in.
      _consumer.signinStatus =
          _screenState == SigninScreenState::kAccountSwitchingPromo
              ? SigninScreenConsumerSigninStatusAvailable
              : SigninScreenConsumerSigninStatusForced;
      break;
    case AuthenticationService::ServiceStatus::SigninAllowed:
      self.attemptStatus = first_run::SignInAttemptStatus::NOT_ATTEMPTED;
      signinForcedOrAvailable = YES;
      _consumer.signinStatus = SigninScreenConsumerSigninStatusAvailable;
      break;
    case AuthenticationService::ServiceStatus::SigninDisabledByUser:
      // This is possible only if FirstRun is triggered by the preferences to
      // test FRE.
      self.attemptStatus = first_run::SignInAttemptStatus::NOT_ATTEMPTED;
      _consumer.signinStatus = SigninScreenConsumerSigninStatusDisabled;
      break;
    case AuthenticationService::ServiceStatus::SigninDisabledByPolicy:
      self.attemptStatus = first_run::SignInAttemptStatus::SKIPPED_BY_POLICY;
      _consumer.signinStatus = SigninScreenConsumerSigninStatusDisabled;
      break;
    case AuthenticationService::ServiceStatus::SigninDisabledByInternal:
      self.attemptStatus = first_run::SignInAttemptStatus::NOT_SUPPORTED;
      _consumer.signinStatus = SigninScreenConsumerSigninStatusDisabled;
      break;
  }
  _consumer.syncEnabled = [self isSyncEnabled];
  self.consumer.hasPlatformPolicies = HasPlatformPolicies();

  switch (_screenState) {
    case SigninScreenState::kDeeplink:
    case SigninScreenState::kFullscreenSigninPromo:
    case SigninScreenState::kAccountSwitchingPromo:
    case SigninScreenState::kOther:
    case SigninScreenState::kFirstRunAsOtherScreen:
      self.consumer.screenIntent = SigninScreenConsumerScreenIntentSigninOnly;
      break;
    case SigninScreenState::kFirstRunAsFirstScreen:
      BOOL metricReportingDisabled = metrics::MetricsReportingChoiceService::
          IsMetricsReportingDisabledByPolicy(self.localPrefService);
      self.consumer.screenIntent =
          metricReportingDisabled
              ? SigninScreenConsumerScreenIntentWelcomeWithoutUMAAndSignin
              : SigninScreenConsumerScreenIntentWelcomeAndSignin;
      break;
  }

  if (_screenState == SigninScreenState::kAccountSwitchingPromo) {
    CHECK(_selectedIdentity);
    CHECK(_selectedIdentity.userEmail.length, base::NotFatalUntil::M170);
    std::optional<signin::AccountPreviewDataService::AccountPreviewPreference>
        preference =
            _accountPreviewDataService
                ? _accountPreviewDataService->GetPreferredAccountForSwitching()
                : std::nullopt;
    bool isOnComputer =
        preference.has_value() &&
        preference->other_device_info.form_factor ==
            sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP;
    _consumer.titleOverride =
        isOnComputer
            ? l10n_util::GetNSString(
                  IDS_IOS_ACCOUNT_SWITCHING_PROMO_TITLE_FOR_DEVICE_TYPE)
            : nil;
    _consumer.subtitleOverride = l10n_util::GetNSStringF(
        IDS_IOS_ACCOUNT_SWITCHING_PROMO_SUBTITLE,
        base::SysNSStringToUTF16(_selectedIdentity.userEmail));
    [self updateConsumerIdentity];
    return;
  }
  if (_screenState == SigninScreenState::kDeeplink) {
    DCHECK(_selectedIdentity);
    _consumer.targetIdentityEmail = _selectedIdentity.userEmail;
    id<SystemIdentity> signedInIdentity =
        _authenticationService->GetPrimaryIdentity();
    _consumer.currentPrimaryIdentityEmail = signedInIdentity.userEmail;
    [self updateConsumerIdentity];
  } else if (signinForcedOrAvailable) {
    if ([self isFirstRun]) {
      [self setUpSelectedIdentityForFRE];
    } else {
      std::optional<signin::AccountPreviewDataService::AccountPreviewPreference>
          preference = [self selectDefaultOrPreferredAccount];
      if (preference.has_value()) {
        [self updateSubtitleWithPreferenceIfNeeded:*preference];
      }
    }
  }
}

- (void)setSelectedIdentity:(id<SystemIdentity>)selectedIdentity {
  // The account switching promo displays the offered target account and does
  // not allow changing the selected identity.
  CHECK_NE(_screenState, SigninScreenState::kAccountSwitchingPromo);
  if ([_selectedIdentity isEqual:selectedIdentity]) {
    return;
  }
  // nil is allowed only if there is no other identity.
  DCHECK(selectedIdentity || _identityManager->GetAccountsOnDevice().empty());
  _selectedIdentity = selectedIdentity;

  [self updateConsumerIdentity];
}

#pragma mark - AuthenticationFlowDelegate

- (void)authenticationFlowDidSignInInSameProfileWithIdentity:
            (id<SystemIdentity>)identity
                                           cancelationReason:
                                               (signin_ui::CancelationReason)
                                                   cancelationReason

                                                  completion:(ProceduralBlock)
                                                                 completion {
  CHECK(completion);
  _authenticationFlow = nil;
  if (!_identityManager) {
    // The mediator was already disconnected.
    completion();
    return;
  }
  if (_screenState == SigninScreenState::kAccountSwitchingPromo &&
      cancelationReason == signin_ui::CancelationReason::kNotCanceled) {
    CHECK(identity);
    CHECK_EQ(identity.gaiaId, _initialTargetGaiaId);
    _accountSwitchingPromoLogger->LogAccepted();
  }
  self.signinInProgress = NO;
  [self.consumer setUIEnabled:YES];
  switch (cancelationReason) {
    case signin_ui::CancelationReason::kAgeMismatchCanceledStaySignedOut:
      [self.delegate fullscreenSigninScreenMediatorWantsToBeDismissed:self];
      break;
    case signin_ui::CancelationReason::kNotCanceled: {
      BOOL addedAccount = _addedGaiaIDs.contains(identity.gaiaId);
      [self.logger logSigninCompletedWithResult:identity
                                   addedAccount:addedAccount];
      // TODO(crbug.com/583675466): Use a more appropriate histogram instead of
      // `AccountConsistencyPromoAction`.
      signin_metrics::AccountConsistencyPromoAction promoAction;
      if (!self.hadIdentitiesAtStartup) {
        promoAction = signin_metrics::AccountConsistencyPromoAction::
            SIGNED_IN_WITH_NO_DEVICE_ACCOUNT;
      } else if (addedAccount) {
        promoAction = signin_metrics::AccountConsistencyPromoAction::
            SIGNED_IN_WITH_ADDED_ACCOUNT;
      } else if ([_defaultIdentity isEqual:identity]) {
        promoAction = signin_metrics::AccountConsistencyPromoAction::
            SIGNED_IN_WITH_DEFAULT_ACCOUNT;
      } else {
        promoAction = signin_metrics::AccountConsistencyPromoAction::
            SIGNED_IN_WITH_NON_DEFAULT_ACCOUNT;
      }
      signin_metrics::RecordConsistencyPromoUserAction(promoAction,
                                                       _accessPoint);
      [self.delegate fullscreenSigninScreenMediatorDidFinishSignin:self];
      break;
    }
    case signin_ui::CancelationReason::kUserCanceled:
    case signin_ui::CancelationReason::kFailed:
    case signin_ui::CancelationReason::kAgeMismatchCanceled:
    case signin_ui::CancelationReason::kSignInNotAllowed:
      break;
  }
  completion();
  // If the account switch failed or was canceled after the primary or target
  // identity became invalid (e.g. removed mid-flow or sign-in disabled),
  // dismiss the promo instead of leaving it interactive in an inconsistent
  // state. Also dismiss it when the user chose "Use another account" on the
  // age mismatch prompt, since the target identity cannot be changed in this
  // promo.
  if (_screenState == SigninScreenState::kAccountSwitchingPromo &&
      _authenticationService &&
      cancelationReason != signin_ui::CancelationReason::kNotCanceled) {
    id<SystemIdentity> primaryIdentity =
        _authenticationService->GetPrimaryIdentity();
    if (cancelationReason ==
            signin_ui::CancelationReason::kAgeMismatchCanceled ||
        !_authenticationService->SigninEnabled() || !primaryIdentity ||
        primaryIdentity.gaiaId != _initialPrimaryGaiaId ||
        ![self selectedIdentityIsValid]) {
      [self.consumer setUIEnabled:NO];
      [self.delegate fullscreenSigninScreenMediatorWantsToBeDismissed:self];
    }
  }
}

- (void)authenticationFlowWillSwitchProfileWithReadyCompletion:
    (ReadyForProfileSwitchingCompletion)readyCompletion {
  _authenticationFlow = nil;
  // `Signin.AccountConsistencyPromoAction` is intentionally not recorded here:
  // switching to an existing managed profile is not necessarily a sign-in, and
  // `AccountConsistencyPromoAction` has no profile-switch bucket (the switch
  // itself is recorded in `Signin.IOSChangeProfileReason` by
  // `AuthenticationFlow`).
  // The account switching promo only switches between personal accounts in the
  // personal profile, so a profile switch must never occur.
  CHECK_NE(_screenState, SigninScreenState::kAccountSwitchingPromo);
  std::move(readyCompletion).Run(_changeProfileContinuationProvider.Run());
}

#pragma mark - Private

// Returns `YES` if the current flow is allowed when the user is already signed
// in.
- (BOOL)allowsAlreadySignedIn {
  return _screenState == SigninScreenState::kDeeplink ||
         _screenState == SigninScreenState::kAccountSwitchingPromo;
}

// Synchronously selects the preferred account if one exists and is enabled for
// the current screen, or the default identity on the device. Returns the
// preference if a preferred account was selected.
- (std::optional<signin::AccountPreviewDataService::AccountPreviewPreference>)
    selectDefaultOrPreferredAccount {
  id<SystemIdentity> defaultIdentity = signin::GetDefaultIdentityOnDevice(
      _identityManager, _accountManagerService);
  // The feature is checked only when there is an account on the device.
  if (defaultIdentity && _accountPreviewDataService &&
      (((_screenState == SigninScreenState::kFullscreenSigninPromo ||
         _screenState == SigninScreenState::kOther) &&
        base::FeatureList::IsEnabled(
            switches::kEnableAccountPreviewPreferredAccount)) ||
       ([self isFirstRun] &&
        base::FeatureList::IsEnabled(
            switches::kEnableAccountPreviewPreferredAccountFRE)))) {
    std::optional<signin::AccountPreviewDataService::AccountPreviewPreference>
        preference = _accountPreviewDataService->GetPreferredAccountForSignin();
    if (id<SystemIdentity> identity = [self identityForPreference:preference]) {
      _defaultIdentity = identity;
      self.selectedIdentity = identity;
      return preference;
    }
  }
  _defaultIdentity = defaultIdentity;
  self.selectedIdentity = defaultIdentity;
  return std::nullopt;
}

// Sets up `selectedIdentity` in the FRE, starting with the default identity on
// the device and requesting the preferred account if enabled.
- (void)setUpSelectedIdentityForFRE {
  CHECK([self isFirstRun]);
  CHECK(_preferredAccountCallback.IsCancelled());
  _defaultIdentity = signin::GetDefaultIdentityOnDevice(_identityManager,
                                                        _accountManagerService);
  self.selectedIdentity = _defaultIdentity;
  // The feature is checked only when there is an account on the device.
  if (!self.selectedIdentity || !_accountPreviewDataService ||
      !base::FeatureList::IsEnabled(
          switches::kEnableAccountPreviewPreferredAccountFRE)) {
    return;
  }
  __weak __typeof(self) weakSelf = self;
  _preferredAccountCallback.Reset(base::BindOnce(^(
      std::optional<signin::AccountPreviewDataService::AccountPreviewPreference>
          preference) {
    [weakSelf onPreferredAccountForFRERetrieved:preference];
  }));
  [self.consumer setContentLoading:YES];
  _accountPreviewDataService->GetPreferredAccountForSigninAsync(
      _preferredAccountCallback.callback(),
      switches::kAccountPreviewPreferredAccountFREFetchTimeout.Get());
}

// Handles the result of the FRE preferred account request, selecting the
// identity of `preference` if it is on the device and stopping the wait state.
- (void)onPreferredAccountForFRERetrieved:
    (const std::optional<
        signin::AccountPreviewDataService::AccountPreviewPreference>&)
        preference {
  if (id<SystemIdentity> identity = [self identityForPreference:preference]) {
    _defaultIdentity = identity;
    self.selectedIdentity = identity;
    [self updateSubtitleWithPreferenceIfNeeded:*preference];
  }
  [self stopWaitingForPreferredAccount];
}

// Returns YES if sync is not disabled or managed by enterprise policy.
- (BOOL)isSyncEnabled {
  return !_syncService->HasDisableReason(
             syncer::SyncService::DISABLE_REASON_ENTERPRISE_POLICY) &&
         !HasManagedSyncDataType(_syncService);
}

// Updates `self.consumer.subtitleOverride` based on `preference` if the
// customized subtitle feature is enabled for the screen. Once set for the
// preferred account, the subtitle override is not updated even if the selected
// account changes later.
- (void)updateSubtitleWithPreferenceIfNeeded:
    (const signin::AccountPreviewDataService::AccountPreviewPreference&)
        preference {
  // `AccountPreviewDataService` still returns a preference when sign-in is
  // forced by policy (`prefs::kSigninAllowed` is true) or when sync is disabled
  // by enterprise policy on the current device. Do not override the subtitle in
  // those cases, as the screen must display the mandatory forced sign-in
  // subtitle or avoid promising to sync data types prevented by policy.
  // Note: `kEnableAccountPreviewPreferredAccountFRE` intentionally gates the
  // customized subtitle for both FRE and `kFullscreenSigninPromo`, as
  // `kEnableAccountPreviewPreferredAccount` is already in experiment without
  // the customized subtitle.
  if (([self isFirstRun] ||
       _screenState == SigninScreenState::kFullscreenSigninPromo) &&
      _authenticationService->GetServiceStatus() ==
          AuthenticationService::ServiceStatus::SigninAllowed &&
      [self isSyncEnabled] &&
      base::FeatureList::IsEnabled(
          switches::kEnableAccountPreviewPreferredAccountFRE)) {
    self.consumer.subtitleOverride =
        signin::GetPromoLabelStringForDefaultFlow(preference);
  }
}

// Returns the identity matching `preference` if present on the device.
- (id<SystemIdentity>)identityForPreference:
    (const std::optional<
        signin::AccountPreviewDataService::AccountPreviewPreference>&)
        preference {
  CHECK(_accountManagerService);
  if (!preference) {
    return nil;
  }
  return _accountManagerService->GetIdentityOnDeviceWithGaiaID(
      preference->gaia_id);
}

// Cancels any pending preferred account callback and hides the loading state.
- (void)stopWaitingForPreferredAccount {
  _preferredAccountCallback.Cancel();
  [self.consumer setContentLoading:NO];
}

- (bool)selectedIdentityIsValid {
  if (self.selectedIdentity) {
    GaiaId gaia(self.selectedIdentity.gaiaId);
    if (_screenState == SigninScreenState::kAccountSwitchingPromo &&
        !_identityManager->HasAccountWithRefreshToken(
            CoreAccountId::FromGaiaId(gaia))) {
      return false;
    }
    return std::ranges::contains(
        _identityManager->GetAccountsOnDevice(), gaia,
        [](const AccountInfo& info) { return info.GetGaiaId(); });
  }
  return false;
}

- (void)updateConsumerIdentity {
  if (!_authenticationService->SigninEnabled()) {
    return;
  }
  id<SystemIdentity> selectedIdentity = self.selectedIdentity;
  if (!selectedIdentity) {
    [self.consumer noIdentityAvailable];
  } else {
    UIImage* avatar =
        GetApplicationContext()->GetIdentityAvatarProvider()->GetIdentityAvatar(
            selectedIdentity, IdentityAvatarSize::Regular);
    UIImage* headerAvatar =
        _screenState == SigninScreenState::kAccountSwitchingPromo
            ? GetApplicationContext()
                  ->GetIdentityAvatarProvider()
                  ->GetIdentityAvatar(selectedIdentity,
                                      IdentityAvatarSize::Large)
            : nil;

    [self.consumer setSelectedIdentityUserName:selectedIdentity.userFullName
                                         email:selectedIdentity.userEmail
                                     givenName:selectedIdentity.userGivenName
                                        avatar:avatar
                                  headerAvatar:headerAvatar
                                       managed:[self isIdentityKnownToBeManaged:
                                                         selectedIdentity]];
  }
}

- (void)handleIdentityUpdated:(id<SystemIdentity>)identity {
  if ([self.selectedIdentity isEqual:identity]) {
    [self updateConsumerIdentity];
  }
}

// Returns true if `identity` is known to be managed.
// Returns false if the identity is known not to be managed or if the management
// status is unknown. If the management status is unknown, it is fetched by
// calling `FetchManagedStatusForIdentity`. `identityUpdated:` will be called
// asynchronously when the management status if retrieved and the identity is
// managed.
- (BOOL)isIdentityKnownToBeManaged:(id<SystemIdentity>)identity {
  CHECK(identity);
  if (std::optional<BOOL> managed = IsIdentityManaged(identity);
      managed.has_value()) {
    return managed.value();
  }

  __weak __typeof(self) weakSelf = self;
  FetchManagedStatusForIdentity(identity, base::BindOnce(^(bool managed) {
                                  if (managed) {
                                    [weakSelf handleIdentityUpdated:identity];
                                  }
                                }));
  return NO;
}

// Returns YES if the screen is shown in the First Run Experience.
- (BOOL)isFirstRun {
  return _screenState == SigninScreenState::kFirstRunAsFirstScreen ||
         _screenState == SigninScreenState::kFirstRunAsOtherScreen;
}

#pragma mark -  IdentityManagerObserving

- (void)batchOfRefreshTokenStateChangesDidEnd {
  if (_screenState != SigninScreenState::kAccountSwitchingPromo ||
      self.signinInProgress) {
    return;
  }
  CoreAccountInfo primaryAccount =
      _identityManager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  if (primaryAccount.gaia != _initialPrimaryGaiaId) {
    // Handled by `primaryAccountDidChange:`.
    return;
  }
  if (![self selectedIdentityIsValid]) {
    [self.delegate fullscreenSigninScreenMediatorWantsToBeDismissed:self];
  }
}

- (void)accountsOnDeviceDidChange {
  if (_screenState == SigninScreenState::kAccountSwitchingPromo) {
    // Handled by `batchOfRefreshTokenStateChangesDidEnd`.
    return;
  }
  if (![self selectedIdentityIsValid]) {
    [self selectDefaultOrPreferredAccount];
    if (!self.selectedIdentity && !_preferredAccountCallback.IsCancelled()) {
      [self stopWaitingForPreferredAccount];
    }
  }
}

- (void)extendedAccountInfoDidUpdate:(const AccountInfo&)info {
  id<SystemIdentity> identity =
      _accountManagerService->GetIdentityOnDeviceWithGaiaID(info.GetGaiaId());
  [self handleIdentityUpdated:identity];
}

- (void)primaryAccountDidChange:
    (const signin::PrimaryAccountChangeEvent&)event {
  if (self.signinInProgress) {
    return;
  }
  CoreAccountInfo primaryAccount =
      _identityManager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  if (_screenState == SigninScreenState::kAccountSwitchingPromo) {
    if (primaryAccount.gaia != _initialPrimaryGaiaId) {
      [self.delegate fullscreenSigninScreenMediatorWantsToBeDismissed:self];
    }
    return;
  }
  if (!primaryAccount.IsEmpty()) {
    // Signed in from a different surface, dismiss the current dialog.
    [self.delegate fullscreenSigninScreenMediatorWantsToBeDismissed:self];
  }
}

#pragma mark - AuthenticationServiceObserving

- (void)onServiceStatusChanged {
  if (_authenticationService->GetServiceStatus() !=
      AuthenticationService::ServiceStatus::SigninForcedByPolicy) {
    // Signin is now disabled, so the consistency default account must be
    // stopped.
    [self.delegate fullscreenSigninScreenMediatorWantsToBeDismissed:self];
  }
}

@end
