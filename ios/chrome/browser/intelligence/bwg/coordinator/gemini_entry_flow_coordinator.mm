// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_entry_flow_coordinator.h"

#import <utility>

#import "base/notreached.h"
#import "base/task/sequenced_task_runner.h"
#import "base/time/time.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "ios/chrome/browser/authentication/account_menu/coordinator/account_menu_coordinator.h"
#import "ios/chrome/browser/authentication/account_menu/public/account_menu_constants.h"
#import "ios/chrome/browser/authentication/ui_bundled/do_nothing_continuation.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_coordinator.h"
#import "ios/chrome/browser/intelligence/bwg/first_run/coordinator/gemini_first_run_coordinator.h"
#import "ios/chrome/browser/intelligence/bwg/metrics/gemini_metrics.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service_factory.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service_observer_bridge.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_tab_helper.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_availability.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_prefs.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/web/public/web_state.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/gurl.h"

// The type of ineligibility snackbar to show.
typedef NS_ENUM(NSInteger, IneligibilitySnackbarType) {
  kIneligibilitySnackbarTypeAccount,
  kIneligibilitySnackbarTypePage,
};

namespace {

// Returns the sign-in access point for a given Gemini entry point.
signin_metrics::AccessPoint AccessPointFromGeminiEntryPoint(
    gemini::EntryPoint entryPoint) {
  switch (entryPoint) {
    case gemini::EntryPoint::AppBar:
      return signin_metrics::AccessPoint::kIosAppBar;
    case gemini::EntryPoint::Toolbar:
      return signin_metrics::AccessPoint::kIosGeminiButtonToolbar;
    case gemini::EntryPoint::AIHub:
    case gemini::EntryPoint::AIHubSignInSheet:
    case gemini::EntryPoint::OmniboxChip:
    case gemini::EntryPoint::DirectOmniboxBadge:
    case gemini::EntryPoint::ContextualCueChip:
    case gemini::EntryPoint::ContextualCueInfobar:
    case gemini::EntryPoint::ContextualCueEditPrompt:
      return signin_metrics::AccessPoint::kIosPageActionMenu;
    case gemini::EntryPoint::ExternalAppStoreEvent:
      return signin_metrics::AccessPoint::kGeminiExternalAppStoreEvent;
    case gemini::EntryPoint::AppSwitcherAISummarization:
      return signin_metrics::AccessPoint::kAppSwitcherAISummarization;
    case gemini::EntryPoint::AppSwitcherAISummarizationV2:
      return signin_metrics::AccessPoint::kAppSwitcherAISummarizationV2;
    case gemini::EntryPoint::MagicStackTip:
      return signin_metrics::AccessPoint::kGeminiMagicStackTip;
    default:
      NOTREACHED();
  }
}

// Maps profile ineligibility reasons to the corresponding entry flow result.
GeminiEntryFlowResult EntryFlowResultForIneligibilityReasons(
    const gemini::IneligibilityReasons& reasons) {
  if (reasons.chrome_enterprise) {
    return kGeminiEntryFlowResultAccountIneligibleByEnterprise;
  }
  if (reasons.workspace) {
    return kGeminiEntryFlowResultAccountIneligibleByGemini;
  }
  if (reasons.account_capability) {
    return kGeminiEntryFlowResultAccountCapabilityRestricted;
  }
  return kGeminiEntryFlowResultUnknown;
}

}  // namespace

@interface GeminiEntryFlowCoordinator () <GeminiServiceObserving>
@end

@implementation GeminiEntryFlowCoordinator {
  // The sign-in coordinator presented when the user is signed out.
  SigninCoordinator* _signinCoordinator;
  // The startup state for the Gemini session.
  GeminiStartupState* _startupState;
  // Whether to show a snackbar on ineligible completion.
  BOOL _showSnackbarOnCompletion;
  // Called with the final result of the flow.
  GeminiEntryFlowCompletion _completion;
  // The account menu coordinator for switching accounts when the current
  // account is ineligible due to Gemini policy or capability restriction.
  AccountMenuCoordinator* _accountMenuCoordinator;
  // Fallback completion result if the account menu is dismissed while the user
  // remains ineligible.
  GeminiEntryFlowResult _accountMenuIneligibilityResult;
  // Bridge to observe GeminiService for enterprise policy updates.
  std::unique_ptr<GeminiServiceObserverBridge> _geminiServiceObserverBridge;
  // Whether the pending policy check timed out.
  BOOL _policyCheckTimedOut;
  // The First Run Experience coordinator presented when the user hasn't
  // consented.
  GeminiFirstRunCoordinator* _firstRunCoordinator;
}

#pragma mark - ChromeCoordinator

- (instancetype)initWithBaseViewController:(UIViewController*)baseViewController
                                   browser:(Browser*)browser
                              startupState:(GeminiStartupState*)startupState
                  showSnackbarOnCompletion:(BOOL)showSnackbarOnCompletion
                                completion:
                                    (GeminiEntryFlowCompletion)completion {
  self = [super initWithBaseViewController:baseViewController browser:browser];
  if (self) {
    _startupState = startupState;
    _showSnackbarOnCompletion = showSnackbarOnCompletion;
    _completion = [completion copy];
  }
  return self;
}

- (void)start {
  [super start];

  AuthenticationService* authService =
      AuthenticationServiceFactory::GetForProfile(self.browser->GetProfile());

  if (!authService) {
    [self finishWithResult:kGeminiEntryFlowResultUnknown];
    return;
  }

  signin::IdentityManager* identityManager =
      IdentityManagerFactory::GetForProfile(self.browser->GetProfile());

  BOOL isUnverified = NO;
  if (authService && authService->HasPrimaryIdentity() && identityManager) {
    CoreAccountId accountId =
        identityManager->GetPrimaryAccountId(signin::ConsentLevel::kSignin);
    if (!accountId.empty() &&
        identityManager->HasAccountWithRefreshTokenInPersistentErrorState(
            accountId)) {
      isUnverified = YES;
    }
  }

  // If the user is signed in and verified, proceed to the next step.
  if (authService->HasPrimaryIdentity() && !isUnverified) {
    [self evaluateEligibilityAndRoute];
    return;
  }

  // If sign-in is disabled, finish the flow.
  if (!authService->SigninEnabled()) {
    if (authService->GetServiceStatus() ==
        AuthenticationService::ServiceStatus::SigninDisabledByPolicy) {
      [self showSnackbarForIneligibilityType:kIneligibilitySnackbarTypeAccount];
      [self
          finishWithResult:kGeminiEntryFlowResultAccountIneligibleByEnterprise];
    } else {
      [self finishWithResult:kGeminiEntryFlowResultCancelled];
    }
    return;
  }

  // User is signed out or unverified, present sign-in.
  [self presentSignIn];
}

- (void)stop {
  [self stopWithCompletion:nil];
}

#pragma mark - Public

- (void)stopWithCompletion:(ProceduralBlock)completion {
  _geminiServiceObserverBridge.reset();
  [_signinCoordinator stop];
  _signinCoordinator = nil;
  [self stopAccountMenu];
  const BOOL firstRunPresented = _firstRunCoordinator != nil;
  if (firstRunPresented) {
    [self stopFirstRunWithCompletion:completion];
  }
  // The children are stopped first, so the flow can't show anything once the
  // caller is told it ended.
  [self finishWithResult:kGeminiEntryFlowResultCancelled];
  if (!firstRunPresented && completion) {
    completion();
  }
  [super stop];
}

#pragma mark - AccountMenuCoordinatorDelegate

- (void)accountMenuCoordinatorWantsToBeStopped:
    (AccountMenuCoordinator*)coordinator {
  GeminiEntryFlowResult fallbackResult = _accountMenuIneligibilityResult;
  [self stopAccountMenu];

  // Re-check eligibility after the account switch.
  web::WebState* activeWebState =
      self.browser->GetWebStateList()->GetActiveWebState();
  gemini::GeminiAvailabilityResult availability = gemini::IsGeminiAvailable(
      _startupState.entryPoint, self.browser->GetProfile(), activeWebState);
  if (!availability.ineligibility_reasons.has_value()) {
    [self startGeminiFREIfPageEligible];
    return;
  }

  GeminiEntryFlowResult result = EntryFlowResultForIneligibilityReasons(
      *availability.ineligibility_reasons);
  if (result == kGeminiEntryFlowResultUnknown &&
      fallbackResult != kGeminiEntryFlowResultUnknown) {
    result = fallbackResult;
  }
  [self finishWithResult:result];
}

#pragma mark - GeminiServiceObserving

- (void)geminiEligibilityDidChange {
  GeminiService* geminiService =
      GeminiServiceFactory::GetForProfile(self.browser->GetProfile());
  if (!geminiService || geminiService->IsWorkspacePolicyCheckPending()) {
    return;
  }
  _geminiServiceObserverBridge.reset();
  [self evaluateEligibilityAndRoute];
}

- (void)policyCheckDidTimeout {
  if (!_geminiServiceObserverBridge) {
    return;
  }
  _policyCheckTimedOut = YES;
  _geminiServiceObserverBridge.reset();
  [self evaluateEligibilityAndRoute];
}

#pragma mark - Private

// Creates the appropriate `SigninCoordinator` for the current auth state and
// entry point.
- (SigninCoordinator*)createSigninCoordinatorWithAccessPoint:
    (signin_metrics::AccessPoint)accessPoint {
  AuthenticationService* authService =
      AuthenticationServiceFactory::GetForProfile(self.browser->GetProfile());
  signin_metrics::PromoAction promoAction =
      signin_metrics::PromoAction::PROMO_ACTION_NO_SIGNIN_PROMO;

  if (authService && authService->HasPrimaryIdentity()) {
    return [SigninCoordinator
        primaryAccountReauthCoordinatorWithBaseViewController:
            self.baseViewController
                                                      browser:self.browser
                                                 contextStyle:
                                                     SigninContextStyle::
                                                         kDefault
                                                  accessPoint:accessPoint
                                                  promoAction:promoAction
                                         continuationProvider:
                                             DoNothingContinuationProvider()];
  }

  if (_startupState.entryPoint == gemini::EntryPoint::MagicStackTip) {
    // Use a streamlined sign-in flow without an intermediate History Sync
    // screen for the Magic Stack tip.
    signin::IdentityManager* identityManager =
        IdentityManagerFactory::GetForProfile(self.browser->GetProfile());
    if (identityManager && !identityManager->GetAccountsOnDevice().empty()) {
      return [SigninCoordinator
          consistencyPromoSigninCoordinatorWithBaseViewController:
              self.baseViewController
                                                          browser:self.browser
                                                     contextStyle:
                                                         SigninContextStyle::
                                                             kDefault
                                                      accessPoint:accessPoint
                                                   prefilledEmail:nil
                                             confirmChangeProfile:nil
                                             prepareChangeProfile:nil
                                             continuationProvider:
                                                 DoNothingContinuationProvider()];
    }
    return [SigninCoordinator
        instantSigninCoordinatorWithBaseViewController:self.baseViewController
                                               browser:self.browser
                                              identity:nil
                                          contextStyle:SigninContextStyle::
                                                           kDefault
                                           accessPoint:accessPoint
                                           promoAction:promoAction
                                  continuationProvider:
                                      DoNothingContinuationProvider()];
  }

  return [SigninCoordinator
      signinAndHistorySyncCoordinatorWithBaseViewController:
          self.baseViewController
                                                    browser:self.browser
                                               contextStyle:SigninContextStyle::
                                                                kDefault
                                                accessPoint:accessPoint
                                                promoAction:promoAction
                                        optionalHistorySync:YES
                                            fullscreenPromo:NO
                                       continuationProvider:
                                           DoNothingContinuationProvider()];
}

// Presents the sign-in sheet.
- (void)presentSignIn {
  signin_metrics::AccessPoint accessPoint =
      AccessPointFromGeminiEntryPoint(_startupState.entryPoint);
  _signinCoordinator =
      [self createSigninCoordinatorWithAccessPoint:accessPoint];
  __weak __typeof(self) weakSelf = self;
  _signinCoordinator.signinCompletion =
      ^(SigninCoordinator* coordinator,
        SigninCoordinatorResultOrIdentity result) {
        [weakSelf signinDidFinishWithResult:std::move(result)];
      };
  [_signinCoordinator start];
}

// Called when sign-in completes or is cancelled.
- (void)signinDidFinishWithResult:(SigninCoordinatorResultOrIdentity)result {
  [_signinCoordinator stop];
  _signinCoordinator = nil;

  if (!result.has_value()) {
    [self finishWithResult:kGeminiEntryFlowResultCancelled];
    return;
  }

  // Sign-in succeeded, check eligibility.
  [self evaluateEligibilityAndRoute];
}

// Completes the flow and calls the completion block.
- (void)finishWithResult:(GeminiEntryFlowResult)result {
  if (_completion) {
    GeminiEntryFlowCompletion completion = _completion;
    _completion = nil;
    completion(result);
  }
}

// Evaluates profile eligibility and routes to the appropriate outcome.
// If the workspace policy check is pending (e.g. during cold start),
// observes the GeminiService until the check finishes before evaluating
// eligibility, falling back to conservative defaults if the check times out.
- (void)evaluateEligibilityAndRoute {
  GeminiService* geminiService =
      GeminiServiceFactory::GetForProfile(self.browser->GetProfile());

  if (!geminiService) {
    [self finishWithResult:kGeminiEntryFlowResultUnknown];
    return;
  }

  // Trigger the workspace policy check if it hasn't started yet.
  geminiService->CheckGeminiEnterpriseEligibilityIfNeeded();

  // If the workspace policy check is still pending, wait for it to complete
  // before evaluating eligibility. This prevents showing a false ineligibility
  // snackbar for eligible managed accounts during cold start.
  if (!_policyCheckTimedOut && geminiService->IsWorkspacePolicyCheckPending()) {
    if (!_geminiServiceObserverBridge) {
      _geminiServiceObserverBridge =
          std::make_unique<GeminiServiceObserverBridge>(self, geminiService);
      __weak __typeof(self) weakSelf = self;
      base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
          FROM_HERE, base::BindOnce(^{
            [weakSelf policyCheckDidTimeout];
          }),
          base::Seconds(3));
    }
    return;
  }

  _geminiServiceObserverBridge.reset();

  web::WebState* activeWebState =
      self.browser->GetWebStateList()->GetActiveWebState();
  gemini::GeminiAvailabilityResult availability = gemini::IsGeminiAvailable(
      _startupState.entryPoint, self.browser->GetProfile(), activeWebState);

  // Eligible — check page availability.
  if (!availability.ineligibility_reasons.has_value()) {
    [self startGeminiFREIfPageEligible];
    return;
  }

  // Ineligible — show snackbar if enabled.
  [self showSnackbarForIneligibilityType:kIneligibilitySnackbarTypeAccount];

  const gemini::IneligibilityReasons& reasons =
      *availability.ineligibility_reasons;

  // Enterprise policy restriction.
  if (reasons.chrome_enterprise) {
    [self finishWithResult:kGeminiEntryFlowResultAccountIneligibleByEnterprise];
    return;
  }

  // Gemini policy restriction (workspace), or account capability restriction
  // for `MagicStackTip` — present account menu for switching accounts.
  const bool shouldPresentAccountMenu =
      reasons.workspace ||
      (_startupState.entryPoint == gemini::EntryPoint::MagicStackTip &&
       reasons.account_capability);
  if (shouldPresentAccountMenu) {
    // Policy checks are performed asynchronously, so sign-in state could have
    // changed since the flow was triggered.
    AuthenticationService* authService =
        AuthenticationServiceFactory::GetForProfile(self.browser->GetProfile());
    if (authService && authService->SigninEnabled() &&
        authService->HasPrimaryIdentity()) {
      _accountMenuIneligibilityResult =
          EntryFlowResultForIneligibilityReasons(reasons);
      [self presentAccountMenu];
      return;
    }
    [self finishWithResult:kGeminiEntryFlowResultCancelled];
    return;
  }

  // Remaining ineligibility (account capability or other).
  [self finishWithResult:EntryFlowResultForIneligibilityReasons(reasons)];
}

// Presents the account menu for switching to a different account. Assumes
// sign-in is enabled and there is a primary account.
- (void)presentAccountMenu {
  _accountMenuCoordinator = [[AccountMenuCoordinator alloc]
      initWithBaseViewController:self.baseViewController
                         browser:self.browser
                      anchorView:self.baseViewController.view
                     accessPoint:AccountMenuAccessPoint::kGeminiEntryFlow
                             URL:GURL()];
  _accountMenuCoordinator.delegate = self;
  [_accountMenuCoordinator start];
}

// Stops and releases the account menu coordinator.
- (void)stopAccountMenu {
  [_accountMenuCoordinator stop];
  _accountMenuCoordinator = nil;
  _accountMenuIneligibilityResult = kGeminiEntryFlowResultUnknown;
}

// Evaluates page eligibility and proceeds to the consent check if eligible.
- (void)startGeminiFREIfPageEligible {
  web::WebState* activeWebState =
      self.browser->GetWebStateList()->GetActiveWebState();

  // TODO(crbug.com/503013746): Support invoking from the tab grid where
  // there is no active web state.
  if (!activeWebState) {
    [self showSnackbarForIneligibilityType:kIneligibilitySnackbarTypePage];
    [self finishWithResult:kGeminiEntryFlowResultPageIneligible];
    return;
  }

  if (!gemini::IsGeminiAvailable(_startupState.entryPoint,
                                 self.browser->GetProfile(), activeWebState)
           .enabled) {
    [self showSnackbarForIneligibilityType:kIneligibilitySnackbarTypePage];
    [self finishWithResult:kGeminiEntryFlowResultPageIneligible];
    return;
  }

  [self startGeminiIfHasConsent];
}

// Starts Gemini if the user has consented, or presents the First Run Experience
// if needed.
- (void)startGeminiIfHasConsent {
  bool shouldShowFirstRun = ![self hasCompletedFirstRun];
  RecordGeminiEntryPointClick(_startupState.entryPoint, shouldShowFirstRun);
  [self recordInvocationPageType];

  bool skipConsent = BWGPromoConsentVariationsParam() ==
                     BWGPromoConsentVariations::kSkipConsent;
  _startupState.isFirstSession = shouldShowFirstRun && !skipConsent;

  if (!_startupState.isFirstSession) {
    [self finishWithResult:kGeminiEntryFlowResultSuccess];
    return;
  }

  [self startGeminiFirstRun];
}

// Records the current page type when Gemini is invoked.
- (void)recordInvocationPageType {
  web::WebState* activeWebState =
      self.browser->GetWebStateList()->GetActiveWebState();
  IOSGeminiInvocationPageType pageType =
      IOSGeminiInvocationPageType::kNoWebState;
  GeminiTabHelper* tabHelper =
      activeWebState ? GeminiTabHelper::FromWebState(activeWebState) : nullptr;
  if (tabHelper) {
    pageType = tabHelper->GetCurrentPageType();
  }
  // TODO(crbug.com/565740993): Make sure the enum types are complete and
  // uptodate.
  RecordGeminiInvocationPageType(pageType);
}

// Returns whether the user has completed the First Run Experience.
- (BOOL)hasCompletedFirstRun {
  PrefService* prefService = self.browser->GetProfile()->GetPrefs();

  // If we are forcing the FRE, reset the consent pref and return false.
  // TODO(crbug.com/563445673): Don't clear the pref.
  if (BWGPromoConsentVariationsParam() ==
      BWGPromoConsentVariations::kForceFRE) {
    gemini::ResetGeminiConsent(prefService);
    return NO;
  }

  return gemini::DidUserConsentToGemini(prefService);
}

// Starts the First Run Experience coordinator.
- (void)startGeminiFirstRun {
  __weak __typeof(self) weakSelf = self;
  _firstRunCoordinator = [[GeminiFirstRunCoordinator alloc]
      initWithBaseViewController:self.baseViewController
                         browser:self.browser
                  fromEntryPoint:_startupState.entryPoint
                    firstRunType:GeminiFirstRunType::kNewUser
               completionHandler:^(BOOL success) {
                 [weakSelf handleFirstRunCompletion:success];
               }];
  [_firstRunCoordinator start];
}

// Handles completion of the First Run Experience.
- (void)handleFirstRunCompletion:(BOOL)success {
  if (!_firstRunCoordinator) {
    return;
  }
  __weak __typeof(self) weakSelf = self;
  GeminiEntryFlowResult result =
      success ? kGeminiEntryFlowResultSuccess : kGeminiEntryFlowResultNoConsent;
  [self stopFirstRunWithCompletion:^{
    [weakSelf finishWithResult:result];
  }];
}

// Stops and releases the First Run coordinator.
- (void)stopFirstRunWithCompletion:(ProceduralBlock)completion {
  GeminiFirstRunCoordinator* firstRunCoordinator = _firstRunCoordinator;
  _firstRunCoordinator = nil;
  [firstRunCoordinator stopWithCompletion:completion];
}

// Shows an ineligibility snackbar if showSnackbarOnCompletion is set.
- (void)showSnackbarForIneligibilityType:(IneligibilitySnackbarType)type {
  if (!_showSnackbarOnCompletion) {
    return;
  }
  int messageID;
  switch (type) {
    case kIneligibilitySnackbarTypeAccount:
      messageID = IDS_IOS_AI_HUB_INELIGIBLE_ACCOUNT_SNACKBAR;
      break;
    case kIneligibilitySnackbarTypePage:
      messageID = IDS_IOS_AI_HUB_PAGE_INELIGIBLE_SNACKBAR;
      break;
  }
  id<SnackbarCommands> snackbarHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), SnackbarCommands);
  SnackbarMessage* message =
      [[SnackbarMessage alloc] initWithTitle:l10n_util::GetNSString(messageID)];
  [snackbarHandler showSnackbarMessage:message];
}

@end
