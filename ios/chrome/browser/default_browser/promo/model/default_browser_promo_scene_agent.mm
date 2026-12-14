// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/default_browser/promo/model/default_browser_promo_scene_agent.h"

#import "base/memory/raw_ptr.h"
#import "base/metrics/histogram_functions.h"
#import "components/feature_engagement/public/event_constants.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "components/feature_engagement/public/tracker.h"
#import "components/segmentation_platform/embedder/default_model/device_switcher_model.h"
#import "components/segmentation_platform/embedder/default_model/device_switcher_result_dispatcher.h"
#import "components/segmentation_platform/public/constants.h"
#import "components/segmentation_platform/public/result.h"
#import "components/segmentation_platform/public/segmentation_platform_service.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "ios/chrome/app/profile/profile_init_stage.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/app/profile/profile_state_observer.h"
#import "ios/chrome/browser/default_browser/model/features.h"
#import "ios/chrome/browser/default_browser/model/utils.h"
#import "ios/chrome/browser/default_browser/promo/post_default_abandonment/public/features.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/promos_manager/model/constants.h"
#import "ios/chrome/browser/segmentation_platform/model/segmentation_platform_service_factory.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/utils/first_run_util.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/common/app_group/app_group_constants.h"
#import "ui/base/device_form_factor.h"

@interface DefaultBrowserPromoSceneAgent () <ProfileStateObserver>

// YES if the main profile for this scene is signed in.
@property(nonatomic, readonly, getter=isSignedIn) BOOL signedIn;

// The feature engagement tracker for self, if it exists.
@property(nonatomic, readonly)
    feature_engagement::Tracker* featureEngagementTracker;

@end

@implementation DefaultBrowserPromoSceneAgent {
  // Indicates whether the user has already seen the post restore default
  // browser promo in the current app session.
  BOOL _postRestorePromoSeenInCurrentSession;
  // Prevents multiple calls to promo registration logic in the same session
  // when the scene transitions to the foreground active state.
  BOOL _foregroundPromoHandled;
  raw_ptr<PromosManager> _promosManager;
}

- (PromosManager*)promosManager {
  return _promosManager.get();
}

- (void)setPromosManager:(PromosManager*)promosManager {
  _promosManager = promosManager;
}

#pragma mark - Private

// Registers the post restore default browser promo if the user is eligible.
// Otherwise, deregisters. To be eligible, they must be in the first session
// after an iOS restore and have previously set Chrome as their default browser.
- (void)updatePostRestorePromoRegistration {
  if (!_postRestorePromoSeenInCurrentSession &&
      IsPostRestoreDefaultBrowserEligibleUser()) {
    self.promosManager->RegisterPromoForSingleDisplay(
        promos_manager::Promo::PostRestoreDefaultBrowserAlert);
    _postRestorePromoSeenInCurrentSession = YES;
  } else {
    self.promosManager->DeregisterPromo(
        promos_manager::Promo::PostRestoreDefaultBrowserAlert);
  }
}

- (void)updatePostDefaultAbandonmentPromoRegistration {
  if (IsEligibleForPostDefaultAbandonmentPromo()) {
    self.promosManager->RegisterPromoForSingleDisplay(
        promos_manager::Promo::PostDefaultAbandonment);
  } else {
    self.promosManager->DeregisterPromo(
        promos_manager::Promo::PostDefaultAbandonment);
  }
}

// Register All Tabs Default Browser promo if eligible and otherwise,
// deregister.
- (void)updateAllTabsPromoRegistration {
  if (!IsChromeLikelyDefaultBrowser() && self.isSignedIn) {
    self.promosManager->RegisterPromoForSingleDisplay(
        promos_manager::Promo::AllTabsDefaultBrowser);
  } else {
    self.promosManager->DeregisterPromo(
        promos_manager::Promo::AllTabsDefaultBrowser);
  }
}

// Deregisters the Remind Me Later promo if Chrome is likely the default
// browser, since the reminder no longer applies. The promo is only registered
// when the user taps "Remind Me Later".
- (void)updateRemindMeLaterPromoRegistration {
  if (IsChromeLikelyDefaultBrowser()) {
    self.promosManager->DeregisterPromo(
        promos_manager::Promo::DefaultBrowserRemindMeLater);
  }
}

// Register Made for iOS Default Browser promo and otherwise, deregister.
- (void)updateMadeForIOSPromoRegistration {
  if (!IsChromeLikelyDefaultBrowser()) {
    self.promosManager->RegisterPromoForSingleDisplay(
        promos_manager::Promo::MadeForIOSDefaultBrowser);
  } else {
    self.promosManager->DeregisterPromo(
        promos_manager::Promo::MadeForIOSDefaultBrowser);
  }
}

// Register Stay Safe Default Browser promo and otherwise, deregister.
- (void)updateStaySafePromoRegistration {
  if (!IsChromeLikelyDefaultBrowser()) {
    self.promosManager->RegisterPromoForSingleDisplay(
        promos_manager::Promo::StaySafeDefaultBrowser);
  } else {
    self.promosManager->DeregisterPromo(
        promos_manager::Promo::StaySafeDefaultBrowser);
  }
}

// Register Generic Default Browser promo and otherwise, deregister.
- (void)updateGenericPromoRegistration {
  if (!IsChromeLikelyDefaultBrowser()) {
    self.promosManager->RegisterPromoForSingleDisplay(
        promos_manager::Promo::DefaultBrowser);
  } else {
    self.promosManager->DeregisterPromo(promos_manager::Promo::DefaultBrowser);
  }
}

// Register or deregister Default Browser off-cycle promo.
- (void)updateOffCyclePromoRegistration {
  if (IsDefaultBrowserOffCyclePromoEnabled() &&
      !IsChromeLikelyDefaultBrowser()) {
    // The off-cycle promo replaces the generic one.
    self.promosManager->DeregisterPromo(promos_manager::Promo::DefaultBrowser);
    self.promosManager->RegisterPromoForSingleDisplay(
        promos_manager::Promo::DefaultBrowserOffCycle);
  } else {
    self.promosManager->DeregisterPromo(
        promos_manager::Promo::DefaultBrowserOffCycle);
  }
}

// Signed in users are eligible for generic default browser promo. Notify FET if
// user is currently signed in.
- (void)notifyFETSigninStatus {
  if (!self.isSignedIn) {
    return;
  }

  if (feature_engagement::Tracker* tracker = self.featureEngagementTracker) {
    tracker->NotifyEvent(
        feature_engagement::events::kGenericDefaultBrowserPromoConditionsMet);
  }
}

// Returns whether the current user is eligible for the default browser promo
// based on default browser status, off-cycle promo state, and FET criteria.
- (BOOL)isUserEligibleForPromo {
  if (IsChromeLikelyDefaultBrowser() ||
      IsDefaultBrowserOffCyclePromoEnabled()) {
    return NO;
  }
  feature_engagement::Tracker* tracker = self.featureEngagementTracker;
  return tracker &&
         tracker->WouldTriggerHelpUI(
             feature_engagement::kIPHiOSPromoGenericDefaultBrowserFeature);
}

// Defers the propensity model evaluation until the Feature Engagement Tracker
// is initialized, since the eligibility checks query it.
- (void)checkSegmentationBeforeUpdatingGenericPromoRegistration {
  if (IsChromeLikelyDefaultBrowser()) {
    self.promosManager->DeregisterPromo(promos_manager::Promo::DefaultBrowser);
    return;
  }

  // If off-cycle promo is enabled, `updateOffCyclePromoRegistration` is
  // scheduled immediately after and handles deregistration of the generic
  // promo.
  if (IsDefaultBrowserOffCyclePromoEnabled()) {
    return;
  }

  // The tracker is null when the scene has no profile.
  feature_engagement::Tracker* tracker = self.featureEngagementTracker;
  if (!tracker) {
    self.promosManager->DeregisterPromo(promos_manager::Promo::DefaultBrowser);
    return;
  }

  // On cold start, the tracker initializes asynchronously and
  // `WouldTriggerHelpUI` returns false until it is initialized.
  __weak DefaultBrowserPromoSceneAgent* weakSelf = self;
  tracker->AddOnInitializedCallback(base::BindOnce(^(bool initialized) {
    [weakSelf didInitializeFeatureEngagementTracker:initialized];
  }));
}

// Continues the propensity model evaluation once the Feature Engagement
// Tracker has finished initializing.
- (void)didInitializeFeatureEngagementTracker:(BOOL)initialized {
  // `promosManager` is cleared if the scene UI was torn down while waiting.
  if (!self.promosManager) {
    return;
  }
  if (!initialized) {
    self.promosManager->DeregisterPromo(promos_manager::Promo::DefaultBrowser);
    return;
  }
  [self evaluateSegmentationForGenericPromo];
}

// Queries the propensity model and updates the generic promo registration.
- (void)evaluateSegmentationForGenericPromo {
  // Only evaluate the propensity model for clients who pass non-model promo
  // eligibility and read-only FET cooldown checks.
  if (![self isUserEligibleForPromo]) {
    self.promosManager->DeregisterPromo(promos_manager::Promo::DefaultBrowser);
    return;
  }

  segmentation_platform::PredictionOptions options;
  options.on_demand_execution = true;

  // Add input context values.
  auto inputContext =
      base::MakeRefCounted<segmentation_platform::InputContext>();
  int clientAgeWeeks = ClientAge().InDays() / 7;
  inputContext->metadata_args.emplace(
      segmentation_platform::kClientAgeWeeks,
      segmentation_platform::processing::ProcessedValue::FromFloat(
          clientAgeWeeks));
  inputContext->metadata_args.emplace(
      segmentation_platform::kIsPhone,
      segmentation_platform::processing::ProcessedValue::FromFloat(
          ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_PHONE));
  BOOL isBRIIM = [@[ @"BR", @"RU", @"IN", @"ID", @"MX" ]
      containsObject:NSLocale.currentLocale.countryCode];
  inputContext->metadata_args.emplace(
      segmentation_platform::kCountryBRIIM,
      segmentation_platform::processing::ProcessedValue::FromFloat(isBRIIM));
  segmentation_platform::DeviceSwitcherResultDispatcher* dispatcher =
      segmentation_platform::SegmentationPlatformServiceFactory::
          GetDispatcherForProfile(self.sceneState.profileState.profile);
  segmentation_platform::ClassificationResult deviceSwitcherResult =
      dispatcher ? dispatcher->GetCachedClassificationResult()
                 : segmentation_platform::ClassificationResult(
                       segmentation_platform::PredictionStatus::kNotReady);
  BOOL isAndroidPhone = NO;
  BOOL isIOSPhoneChrome = NO;
  BOOL isSyncedAndFirstDevice = NO;
  if (deviceSwitcherResult.status ==
          segmentation_platform::PredictionStatus::kSucceeded &&
      !deviceSwitcherResult.ordered_labels.empty()) {
    isAndroidPhone =
        deviceSwitcherResult.ordered_labels[0] ==
        segmentation_platform::DeviceSwitcherModel::kAndroidPhoneLabel;
    isIOSPhoneChrome =
        deviceSwitcherResult.ordered_labels[0] ==
        segmentation_platform::DeviceSwitcherModel::kIosPhoneChromeLabel;
    isSyncedAndFirstDevice =
        deviceSwitcherResult.ordered_labels[0] ==
        segmentation_platform::DeviceSwitcherModel::kSyncedAndFirstDeviceLabel;
  }
  inputContext->metadata_args.emplace(
      segmentation_platform::kSegmentationAndroidPhone,
      segmentation_platform::processing::ProcessedValue::FromFloat(
          isAndroidPhone));
  inputContext->metadata_args.emplace(
      segmentation_platform::kSegmentationIOSPhoneChrome,
      segmentation_platform::processing::ProcessedValue::FromFloat(
          isIOSPhoneChrome));
  inputContext->metadata_args.emplace(
      segmentation_platform::kSegmentationSyncedAndFirstDevice,
      segmentation_platform::processing::ProcessedValue::FromFloat(
          isSyncedAndFirstDevice));

  segmentation_platform::SegmentationPlatformService* segmentationService =
      segmentation_platform::SegmentationPlatformServiceFactory::GetForProfile(
          self.sceneState.profileState.profile);
  if (!segmentationService) {
    self.promosManager->DeregisterPromo(promos_manager::Promo::DefaultBrowser);
    return;
  }
  __weak DefaultBrowserPromoSceneAgent* weakSelf = self;
  segmentationService->GetAnnotatedNumericResult(
      segmentation_platform::kIosDefaultBrowserPromoKey, options, inputContext,
      base::BindOnce(
          ^(const segmentation_platform::AnnotatedNumericResult& result) {
            [weakSelf didReceiveSegmentationNumericResult:result];
          }));
}

// Handle the segmentation numeric result to log multi-threshold and continuous
// counterfactual opportunity telemetry and determine promo registration.
- (void)didReceiveSegmentationNumericResult:
    (const segmentation_platform::AnnotatedNumericResult&)result {
  // Scene UI may have been torn down while waiting for async prediction.
  if (!self.promosManager) {
    return;
  }
  // Verify eligibility in case conditions changed while waiting for async ML.
  if (![self isUserEligibleForPromo]) {
    self.promosManager->DeregisterPromo(promos_manager::Promo::DefaultBrowser);
    return;
  }

  std::optional<float> score = result.GetResultForLabel(
      segmentation_platform::kIosDefaultBrowserPromoShowLabel);
  bool modelSucceeded =
      result.status == segmentation_platform::PredictionStatus::kSucceeded &&
      score.has_value();

  LogDefaultBrowserFullscreenPromoOpportunity(modelSucceeded ? score
                                                             : std::nullopt);

  bool shouldShow =
      IsLogDefaultBrowserPromoPropensityModelResultAndShowPromoEnabled() ||
      !modelSucceeded ||
      (score.has_value() &&
       score.value() >= GetDefaultBrowserPromoPropensityScoreCutoff());

  if (shouldShow) {
    [self updateGenericPromoRegistration];
  } else {
    self.promosManager->DeregisterPromo(promos_manager::Promo::DefaultBrowser);
  }
}

#pragma mark - ObservingSceneAgent

- (void)setSceneState:(SceneState*)sceneState {
  [super setSceneState:sceneState];

  [self.sceneState.profileState addObserver:self];
}

#pragma mark - ProfileStateObserver

- (void)profileState:(ProfileState*)profileState
    didTransitionToInitStage:(ProfileInitStage)nextInitStage
               fromInitStage:(ProfileInitStage)fromInitStage {
  // Monitor the profile initialization stages to consider showing a promo at a
  // point in the initialization of the app that allows it.
  [self updatePromoRegistrationIfUIReady];
}

#pragma mark - SceneStateObserver

- (void)sceneState:(SceneState*)sceneState
    transitionedToActivationLevel:(SceneActivationLevel)level {
  [self updatePromoRegistrationIfUIReady];
  [self shareLikelyDefaultBrowserStatus];
}

- (void)sceneStateDidDisableUI:(SceneState*)sceneState {
  [self.sceneState.profileState removeObserver:self];
  [self.sceneState removeObserver:self];
  self.promosManager = nullptr;
}

#pragma mark - Private properties

// Shares the status of whether Chrome is likely the default browser
// with 1P apps.
- (void)shareLikelyDefaultBrowserStatus {
  if (!IsShareDefaultBrowserStatusEnabled()) {
    return;
  }

  if (self.sceneState.activationLevel != SceneActivationLevelBackground) {
    return;
  }

  NSUserDefaults* sharedDefaults = app_group::GetCommonGroupUserDefaults();

  [sharedDefaults setBool:IsChromeLikelyDefaultBrowser()
                   forKey:app_group::kChromeLikelyDefaultBrowser];
  NSDate* now = base::Time::Now().ToNSDate();
  [sharedDefaults
      setObject:now
         forKey:app_group::kChromeLikelyDefaultBrowserUpdateTimestamp];
}

- (BOOL)isSignedIn {
  ProfileIOS* profile = self.sceneState.profileState.profile;
  if (!profile) {
    return NO;
  }

  signin::IdentityManager* identityManager =
      IdentityManagerFactory::GetForProfile(profile);
  DCHECK(identityManager);
  return identityManager->HasPrimaryAccount(signin::ConsentLevel::kSignin);
}

- (feature_engagement::Tracker*)featureEngagementTracker {
  ProfileIOS* profile = self.sceneState.profileState.profile;
  if (!profile) {
    return nullptr;
  }

  return feature_engagement::TrackerFactory::GetForProfile(profile);
}

// Registers/deregisters default browser promos if UI is ready.
- (void)updatePromoRegistrationIfUIReady {
  // Check that the profile initialization is over (the stage
  // ProfileInitStage::kFinal is reached).
  if (self.sceneState.profileState.initStage < ProfileInitStage::kFinal) {
    return;
  }

  //  Check that the scene is in the foreground.
  if (self.sceneState.activationLevel < SceneActivationLevelForegroundActive) {
    return;
  }

  // Ensures promo registration runs only once per session.
  if (_foregroundPromoHandled) {
    return;
  }
  _foregroundPromoHandled = YES;

  DCHECK(self.promosManager);

  // The generic promo's FET eligibility depends on the signed-in event, so it
  // must be recorded before the propensity model checks eligibility.
  [self notifyFETSigninStatus];
  [self updatePostRestorePromoRegistration];
  [self updatePostDefaultAbandonmentPromoRegistration];
  [self updateAllTabsPromoRegistration];
  [self updateMadeForIOSPromoRegistration];
  [self updateStaySafePromoRegistration];
  [self updateRemindMeLaterPromoRegistration];
  if (IsDefaultBrowserPromoPropensityModelEnabled()) {
    [self checkSegmentationBeforeUpdatingGenericPromoRegistration];
  } else {
    [self updateGenericPromoRegistration];
  }
  // The off-cycle promo registration must be checked after the generic promo
  // because the off-cycle promo can deregister the generic one.
  [self updateOffCyclePromoRegistration];
}

@end
