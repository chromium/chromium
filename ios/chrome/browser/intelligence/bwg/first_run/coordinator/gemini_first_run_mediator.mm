// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/first_run/coordinator/gemini_first_run_mediator.h"

#import <memory>

#import "base/check.h"
#import "base/metrics/histogram_functions.h"
#import "base/not_fatal_until.h"
#import "base/strings/sys_string_conversions.h"
#import "base/strings/utf_string_conversions.h"
#import "base/time/time.h"
#import "components/feature_engagement/public/tracker.h"
#import "components/prefs/pref_service.h"
#import "components/variations/service/variations_service.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/intelligence/bwg/first_run/coordinator/gemini_first_run_mediator_delegate.h"
#import "ios/chrome/browser/intelligence/bwg/first_run/ui/gemini_consent_configuration.h"
#import "ios/chrome/browser/intelligence/bwg/first_run/ui/gemini_consent_configuration_factory.h"
#import "ios/chrome/browser/intelligence/bwg/metrics/gemini_metrics.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_prefs.h"
#import "ios/chrome/browser/shared/public/commands/open_new_tab_command.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/public/provider/chrome/browser/bwg/gemini_api.h"
#import "url/gurl.h"

@interface GeminiFirstRunMediator ()

// The base view controller to present UI.
@property(nonatomic, weak) UIViewController* baseViewController;

@end

@implementation GeminiFirstRunMediator {
  // Pref service to check if user flows were previously triggered.
  raw_ptr<PrefService> _prefService;

  // The profile-scoped Gemini service.
  raw_ptr<GeminiService> _geminiService;

  // Start time for the preparation of the presentation of BWG overlay.
  base::TimeTicks _geminiOverlayPreparationStartTime;

  // The feature engagement tracker.
  raw_ptr<feature_engagement::Tracker> _tracker;

  // The variations service.
  raw_ptr<variations::VariationsService> _variationsService;

  // Completion block for the FRE flow.
  void (^_FRECompletion)(BOOL success);

  // The authentication service.
  raw_ptr<AuthenticationService> _authService;

  // The entry point the mediator was initialized from.
  gemini::EntryPoint _entryPoint;

  // The type of First Run flow.
  GeminiFirstRunType _firstRunType;
}

- (instancetype)initWithPrefService:(PrefService*)prefService
                 baseViewController:(UIViewController*)baseViewController
                      geminiService:(GeminiService*)geminiService
              authenticationService:(AuthenticationService*)authService
                            tracker:(feature_engagement::Tracker*)tracker
                  variationsService:
                      (variations::VariationsService*)variationsService
                         entryPoint:(gemini::EntryPoint)entryPoint
                       firstRunType:(GeminiFirstRunType)firstRunType
                  completionHandler:(void (^)(BOOL success))completion {
  self = [super init];
  if (self) {
    _prefService = prefService;
    _geminiService = geminiService;
    _authService = authService;
    _tracker = tracker;
    _variationsService = variationsService;
    _entryPoint = entryPoint;
    _firstRunType = firstRunType;
    _FRECompletion = completion;
    _geminiOverlayPreparationStartTime = base::TimeTicks::Now();
  }
  return self;
}

- (void)dealloc {
  // Make sure the completion handler has already been executed.
  // TODO(crbug.com/595801365): Uncomment the next line once Live FRE teardown
  // properly disconnects the mediator.
  // CHECK(!_FRECompletion, base::NotFatalUntil::M166);
}

- (void)disconnect {
  if (_FRECompletion) {
    void (^completion)(BOOL) = _FRECompletion;
    _FRECompletion = nil;
    completion(NO);
  }
  _prefService = nullptr;
  _geminiService = nullptr;
  _tracker = nullptr;
  _variationsService = nullptr;
  _authService = nullptr;
}

- (GeminiConsentConfiguration*)consentConfigurationForFirstRunType:
    (GeminiFirstRunType)firstRunType {
  BOOL isManagedAccount =
      _authService && _authService->HasPrimaryIdentityManaged();
  switch (firstRunType) {
    case GeminiFirstRunType::kActor:
      return [GeminiConsentConfigurationFactory actorConfiguration];
    case GeminiFirstRunType::kLive:
      return [GeminiConsentConfigurationFactory
          liveConfigurationForManaged:isManagedAccount];
    case GeminiFirstRunType::kNewUser: {
      std::string country =
          _variationsService
              ? base::ToLowerASCII(
                    _variationsService->GetStoredPermanentCountry())
              : "";
      NSString* nsCountry = base::SysUTF8ToNSString(country);
      return [GeminiConsentConfigurationFactory
          newUserConfigurationForManaged:isManagedAccount
                                  strict:[self useStrictLegalConsent]
                                 country:nsCountry];
    }
  }
}

- (BOOL)shouldShowBrandingHeaderForFirstRunType:
    (GeminiFirstRunType)firstRunType {
  return firstRunType == GeminiFirstRunType::kNewUser;
}

- (std::vector<GeminiFirstRunStepIdentifier>)stepsForFirstRunType:
    (GeminiFirstRunType)firstRunType {
  switch (firstRunType) {
    case GeminiFirstRunType::kNewUser:
      // Lightweight first run is a single-step onboarding flow that is only
      // used for new users.
      return {GeminiFirstRunStepIdentifier::kLightweight};
    case GeminiFirstRunType::kLive:
    case GeminiFirstRunType::kActor:
      return {GeminiFirstRunStepIdentifier::kConsent};
  }
}

#pragma mark - Private

// Returns whether to show AI Hub IPH.
- (BOOL)shouldShowAIHubIPH {
  if (IsChromeNextIaEnabled()) {
    return NO;
  }

  return _entryPoint != gemini::EntryPoint::AIHub &&
         _tracker->WouldTriggerHelpUI(
             feature_engagement::kIPHIOSPageActionMenu);
}

// Returns whether the UI must enforce strict legal consent requirements.
- (BOOL)useStrictLegalConsent {
  return !_geminiService->HasModelExecutionCapability();
}

#pragma mark - GeminiFirstRunMutator

- (void)didAcceptConsent {
  switch (_firstRunType) {
    case GeminiFirstRunType::kNewUser:
      RecordFirstRunConsentAction(IOSGeminiFirstRunAction::kAccept,
                                  _entryPoint);
      gemini::UpdateUserConsentPrefs(YES, _prefService);
      [self handleFRECompletion:YES];
      break;
    case GeminiFirstRunType::kLive: {
      gemini::UpdateUserConsentToLivePrefs(YES, _prefService);
      __weak __typeof(self) weakSelf = self;
      [_delegate dismissGeminiConsentUIWithCompletion:^{
        [weakSelf handleFRECompletion:YES];
      }];
      break;
    }
    case GeminiFirstRunType::kActor: {
      gemini::UpdateUserConsentToActorPrefs(YES, _prefService);
      // TODO(crbug.com/532195928): Prompt for OS notification permission
      // if not yet enabled, without blocking task creation on denial. Also,
      // show the one-time "You can keep browsing other tabs" message notice
      // when the first task starts.
      __weak __typeof(self) weakSelf = self;
      [_delegate dismissGeminiConsentUIWithCompletion:^{
        [weakSelf handleFRECompletion:YES];
      }];
      break;
    }
  }
}

- (void)didDeclineConsent {
  switch (_firstRunType) {
    case GeminiFirstRunType::kNewUser:
      RecordFirstRunConsentAction(IOSGeminiFirstRunAction::kDismiss,
                                  _entryPoint);
      gemini::UpdateUserConsentPrefs(NO, _prefService);
      [self handleFRECompletion:NO];
      break;
    case GeminiFirstRunType::kLive:
    case GeminiFirstRunType::kActor: {
      __weak __typeof(self) weakSelf = self;
      [_delegate dismissGeminiConsentUIWithCompletion:^{
        [weakSelf handleFRECompletion:NO];
      }];
      break;
    }
  }
}

- (void)handleFRECompletion:(BOOL)success {
  if (_FRECompletion) {
    void (^completion)(BOOL) = _FRECompletion;
    _FRECompletion = nil;
    completion(success);
  }
}

// Handles tap on a consent link action.
- (void)didTapConsentLinkWithAction:(NSString*)actionString {
  switch (_firstRunType) {
    case GeminiFirstRunType::kLive:
      RecordLiveFREConsentLinkClick();
      break;
    case GeminiFirstRunType::kActor:
      // TODO(crbug.com/532195928): Record.
      break;
    case GeminiFirstRunType::kNewUser:
      RecordFirstRunConsentAction(IOSGeminiFirstRunAction::kLinkClick,
                                  _entryPoint);
      break;
  }

  if ([actionString isEqualToString:kGeminiFirstFootnoteLinkAction]) {
    [self openNewTabWithURL:GURL(kFirstFootnoteLinkURL)];
  } else if ([actionString isEqualToString:kGeminiSecondFootnoteLinkAction]) {
    [self openNewTabWithURL:GURL(kSecondFootnoteLinkURL)];
  } else if ([actionString
                 isEqualToString:kGeminiLivePrivacyNoticeLinkAction]) {
    [self openNewTabWithURL:GURL(kLivePrivacyNoticeLinkURL)];
  } else if ([actionString isEqualToString:kGeminiLiveLearnMoreLinkAction]) {
    [self openNewTabWithURL:GURL(kLiveLearnMoreLinkURL)];
  } else if ([actionString
                 isEqualToString:kGeminiLivePrivacyPolicyLinkAction]) {
    [self openNewTabWithURL:GURL(kLivePrivacyPolicyLinkURL)];
  } else if ([actionString
                 isEqualToString:kGeminiLivePrivacyHubManagedLinkAction]) {
    [self openNewTabWithURL:GURL(kLivePrivacyHubManagedLinkURL)];
  } else if ([actionString isEqualToString:kGeminiKoreanTermsLinkAction]) {
    [self openNewTabWithURL:GURL(kKoreanTermsFootnoteLinkURL)];
  } else if ([actionString isEqualToString:kGeminiWatchLinkAction]) {
    [self openNewTabWithURL:GURL(kWatchLinkURL)];
  } else if ([actionString
                 isEqualToString:kGeminiDataGovernanceManagedLinkAction]) {
    [self openNewTabWithURL:GURL(kDataGovernanceManagedLinkURL)];
  } else if ([actionString isEqualToString:kGeminiActivityLinkAction]) {
    [self openNewTabWithURL:GURL(kActivityLinkURL)];
  } else if ([actionString isEqualToString:kGeminiLocationInfoLinkAction]) {
    [self openNewTabWithURL:GURL(kLocationInfoLinkURL)];
  } else if ([actionString isEqualToString:kGeminiChoicesLinkAction]) {
    [self openNewTabWithURL:GURL(kChoicesLinkURL)];
  } else if ([actionString
                 isEqualToString:kGeminiConnectedServicesLinkAction]) {
    [self openNewTabWithURL:GURL(kConnectedServicesLinkURL)];
  } else if ([actionString isEqualToString:kGeminiUploadsLinkAction]) {
    [self openNewTabWithURL:GURL(kUploadsLinkURL)];
  } else if ([actionString isEqualToString:kGeminiScreensLinkAction]) {
    [self openNewTabWithURL:GURL(kScreensLinkURL)];
  } else if ([actionString isEqualToString:kGeminiPauseActivityLinkAction]) {
    [self openNewTabWithURL:GURL(kPauseActivityLinkURL)];
  } else if ([actionString isEqualToString:kGeminiImproveSettingLinkAction]) {
    [self openNewTabWithURL:GURL(kImproveSettingLinkURL)];
  } else if ([actionString isEqualToString:kGeminiTrainingSettingLinkAction]) {
    [self openNewTabWithURL:GURL(kTrainingSettingLinkURL)];
  } else if ([actionString isEqualToString:kGeminiActorSafelyLinkAction]) {
    [self openNewTabWithURL:GURL(kActorSafelyLinkURL)];
  } else if ([actionString
                 isEqualToString:kGeminiActorUnexpectedResultsLinkAction]) {
    [self openNewTabWithURL:GURL(kActorUnexpectedResultsLinkURL)];
  }
}

// Opens a new tab page given a URL.
- (void)openNewTabWithURL:(const GURL&)URL {
  [_delegate dismissGeminiFlowForLinkClick];
  OpenNewTabCommand* command = [OpenNewTabCommand commandWithURLFromChrome:URL];
  [self.sceneHandler openURLInNewTab:command];
}

@end
