// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/default_browser/model/utils.h"

#import <UIKit/UIKit.h>

#import <cmath>

#import "base/apple/foundation_util.h"
#import "base/check.h"
#import "base/command_line.h"
#import "base/containers/flat_map.h"
#import "base/ios/ios_util.h"
#import "base/metrics/field_trial_params.h"
#import "base/metrics/histogram_functions.h"
#import "base/metrics/user_metrics.h"
#import "base/notreached.h"
#import "base/numerics/clamped_math.h"
#import "base/strings/strcat.h"
#import "base/strings/string_number_conversions.h"
#import "base/time/time.h"
#import "components/feature_engagement/public/event_constants.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "components/feature_engagement/public/tracker.h"
#import "components/prefs/pref_service.h"
#import "components/segmentation_platform/public/features.h"
#import "ios/chrome/browser/default_browser/model/features.h"
#import "ios/chrome/browser/default_browser/promo/contextual/public/contextual_default_browser_promo_constants.h"
#import "ios/chrome/browser/picture_in_picture/public/picture_in_picture_configuration.h"
#import "ios/chrome/browser/picture_in_picture/public/picture_in_picture_constants.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/public/commands/contextual_default_browser_promo_commands.h"
#import "ios/chrome/browser/shared/public/commands/picture_in_picture_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/signin_util.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"

// Key in NSUserDefaults containing an NSDictionary used to store all the
// information.
extern NSString* const kDefaultBrowserUtilsKey;

namespace {

// The video file to use for the picture-in-picture default browser video
// instructions for the default apps destination.
NSString* kDefaultAppsSettingsInstructionsVideo =
    @"default_apps_settings_instructions_video";

// Histogram names for fullscreen default browser video promo opportunity
// telemetry.
constexpr char kFullscreenPromoOpportunityFirstTimeHistogram[] =
    "IOS.DefaultBrowserVideoPromo.Fullscreen.Opportunity2.FirstTime";
constexpr char kFullscreenPromoOpportunityRegularHistogram[] =
    "IOS.DefaultBrowserVideoPromo.Fullscreen.Opportunity2.Regular";
constexpr char kFullscreenPromoOpportunityScoreFirstTimeHistogram[] =
    "IOS.DefaultBrowserVideoPromo.Fullscreen.OpportunityScore2.FirstTime";
constexpr char kFullscreenPromoOpportunityScoreRegularHistogram[] =
    "IOS.DefaultBrowserVideoPromo.Fullscreen.OpportunityScore2.Regular";

// Time threshold for the last URL open before no URL opens likely indicates
// Chrome is no longer the default browser.
constexpr base::TimeDelta kLatestURLOpenForDefaultBrowser = base::Days(21);

// Creates storage object from legacy keys.
NSMutableDictionary<NSString*, NSObject*>* CreateStorageObjectFromLegacyKeys() {
  NSMutableDictionary<NSString*, NSObject*>* dictionary =
      [[NSMutableDictionary alloc] init];

  NSUserDefaults* defaults = [NSUserDefaults standardUserDefaults];
  for (NSString* key in DefaultBrowserUtilsLegacyKeysForTesting()) {
    NSObject* object = [defaults objectForKey:key];
    if (object) {
      dictionary[key] = object;
      [defaults removeObjectForKey:key];
    }
  }

  return dictionary;
}

// Helper function to get the data for `key` from the storage object.
template <typename T>
T* GetObjectFromStorageForKey(NSString* key) {
  NSUserDefaults* defaults = [NSUserDefaults standardUserDefaults];
  NSDictionary<NSString*, NSObject*>* storage =
      [defaults objectForKey:kDefaultBrowserUtilsKey];

  // If the storage is missing, create it, possibly from the legacy keys.
  // This is used to support loading data written by version 109 or ealier.
  // Remove once migrating data from such old version is no longer supported.
  if (!storage) {
    storage = CreateStorageObjectFromLegacyKeys();
    [defaults setObject:storage forKey:kDefaultBrowserUtilsKey];
  }

  DCHECK(storage);
  return base::apple::ObjCCast<T>(storage[key]);
}

// Helper function to update storage with `dict`. If a key in `dict` maps
// to `NSNull` instance, it will be removed from storage.
void UpdateStorageWithDictionary(NSDictionary<NSString*, NSObject*>* dict) {
  NSUserDefaults* defaults = [NSUserDefaults standardUserDefaults];
  NSMutableDictionary<NSString*, NSObject*>* storage =
      [[defaults objectForKey:kDefaultBrowserUtilsKey] mutableCopy];

  // If the storage is missing, create it, possibly from the legacy keys.
  // This is used to support loading data written by version 109 or ealier.
  // Remove once migrating data from such old version is no longer supported.
  if (!storage) {
    storage = CreateStorageObjectFromLegacyKeys();
  }
  DCHECK(storage);

  for (NSString* key in dict) {
    NSObject* object = dict[key];
    if (object == [NSNull null]) {
      [storage removeObjectForKey:key];
    } else {
      storage[key] = object;
    }
  }

  [defaults setObject:storage forKey:kDefaultBrowserUtilsKey];
}

// Returns whether an event was logged for key occuring less than `delay`
// in the past.
bool HasRecordedEventForKeyLessThanDelay(NSString* key, base::TimeDelta delay) {
  NSDate* date = GetObjectFromStorageForKey<NSDate>(key);
  if (!date) {
    return false;
  }

  const base::Time time = base::Time::FromNSDate(date);
  return base::Time::Now() - time < delay;
}

// Shows the default browser Picture-in-Picture.
void showDefaultBrowserPictureInPictureInstructions(
    id<PictureInPictureCommands> handler) {
  PictureInPictureConfiguration* config =
      [[PictureInPictureConfiguration alloc] init];
  config.videoURL = [[NSBundle mainBundle]
      URLForResource:kDefaultAppsSettingsInstructionsVideo
       withExtension:@"mp4"];
  config.title = l10n_util::GetNSString(
      IDS_IOS_DEFAULT_BROWSER_PICTURE_IN_PICTURE_TITLE_TEXT);
  config.primaryButtonTitle =
      l10n_util::GetNSString(IDS_IOS_DEFAULT_BROWSER_PROMO_PRIMARY_BUTTON_TEXT);
  config.feature = PictureInPictureFeature::kDefaultBrowser;
  [handler showPictureInPictureWithConfig:config];
}

}  // namespace

NSString* const kLastHTTPURLOpenTime = @"lastHTTPURLOpenTime";
NSString* const kLastTimeUserInteractedWithNonModalPromo =
    @"lastTimeUserInteractedWithNonModalPromo";
NSString* const kUserInteractedWithNonModalPromoCount =
    @"userInteractedWithNonModalPromoCount";

constexpr base::TimeDelta kBlueDotPromoDuration = base::Days(15);
constexpr base::TimeDelta kBlueDotPromoReoccurrancePeriod = base::Days(360);
constexpr base::TimeDelta kDefaultBrowserFREPromoWindow = base::Days(30);

// Migration to FET keys.
NSString* const kNonModalPromoMigrationDone = @"kNonModalPromoMigrationDone";

void SetObjectIntoStorageForKey(NSString* key, NSObject* data) {
  UpdateStorageWithDictionary(@{key : data});
}

void LogOpenHTTPURLFromExternalURL() {
  if (!IsChromeLikelyDefaultBrowser()) {
    IOSDefaultBrowserPromoSurface last_surface =
        DefaultBrowserPromoLastActionSurface();
    if (last_surface != IOSDefaultBrowserPromoSurface::kNone) {
      base::UmaHistogramEnumeration(
          "IOS.DefaultBrowser.Conversion.PromoSurface", last_surface);
      GetApplicationContext()->GetLocalState()->ClearPref(
          prefs::kIosDefaultBrowserPromoLastActionSurface);
    }
  }

  base::UmaHistogramBoolean("IOS.DefaultBrowser.Conversion7",
                            !IsChromeLikelyDefaultBrowserXDays(7));
  base::UmaHistogramBoolean("IOS.DefaultBrowser.Conversion14",
                            !IsChromeLikelyDefaultBrowserXDays(14));
  base::UmaHistogramBoolean("IOS.DefaultBrowser.Conversion28",
                            !IsChromeLikelyDefaultBrowserXDays(28));
  base::UmaHistogramBoolean("IOS.DefaultBrowser.Conversion90",
                            !IsChromeLikelyDefaultBrowserXDays(90));
  base::UmaHistogramBoolean("IOS.DefaultBrowser.Conversion180",
                            !IsChromeLikelyDefaultBrowserXDays(180));

  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime, [NSDate date]);
}

void LogToFETDefaultBrowserPromoShown(feature_engagement::Tracker* tracker) {
  // OTR browsers can sometimes pass a null tracker, check for that here.
  if (!tracker) {
    return;
  }
  tracker->NotifyEvent(feature_engagement::events::kDefaultBrowserPromoShown);
}

void LogDefaultBrowserPromoOpportunityForGemini(
    feature_engagement::Tracker* tracker) {
  if (!tracker) {
    return;
  }
  tracker->NotifyEvent(feature_engagement::events::kGeminiSessionTerminated);
  bool would_trigger = tracker->WouldTriggerHelpUI(
      feature_engagement::kIPHiOSPromoContextualDefaultBrowserGeminiFeature);
  base::UmaHistogramBoolean(
      "IOS.DefaultBrowserContextualPromo.Gemini.Opportunity", would_trigger);
}

bool HasDefaultBrowserBlueDotDisplayTimestamp() {
  return !GetApplicationContext()
              ->GetLocalState()
              ->FindPreference(
                  prefs::kIosDefaultBrowserBlueDotPromoFirstDisplay)
              ->IsDefaultValue();
}

void ResetDefaultBrowserBlueDotDisplayTimestampIfNeeded() {
  BOOL has_timestamp = HasDefaultBrowserBlueDotDisplayTimestamp();

  if (!has_timestamp) {
    return;
  }

  base::Time timestamp = GetApplicationContext()->GetLocalState()->GetTime(
      prefs::kIosDefaultBrowserBlueDotPromoFirstDisplay);

  // If more than `kBlueDotPromoReoccurrancePeriod` past since previous blue
  // dot display, user should again become eligible for blue dot promo.
  if (base::Time::Now() - timestamp >= kBlueDotPromoReoccurrancePeriod) {
    GetApplicationContext()->GetLocalState()->ClearPref(
        prefs::kIosDefaultBrowserBlueDotPromoFirstDisplay);
  }
}

void RecordDefaultBrowserBlueDotFirstDisplay() {
  if (!HasDefaultBrowserBlueDotDisplayTimestamp()) {
    GetApplicationContext()->GetLocalState()->SetTime(
        prefs::kIosDefaultBrowserBlueDotPromoFirstDisplay, base::Time::Now());
  }
}

bool ShouldTriggerDefaultBrowserHighlightFeature(
    feature_engagement::Tracker* tracker) {
  if (IsChromeLikelyDefaultBrowser()) {
    return false;
  }

  ResetDefaultBrowserBlueDotDisplayTimestampIfNeeded();

  if (HasDefaultBrowserBlueDotDisplayTimestamp()) {
    base::Time timestamp = GetApplicationContext()->GetLocalState()->GetTime(
        prefs::kIosDefaultBrowserBlueDotPromoFirstDisplay);
    if (base::Time::Now() - timestamp >= kBlueDotPromoDuration) {
      return false;
    }
  }

  // We ask the appropriate FET feature if it should trigger, i.e. if we
  // should show the blue dot promo badge.
  if (tracker->ShouldTriggerHelpUI(
          feature_engagement::kIPHiOSDefaultBrowserOverflowMenuBadgeFeature)) {
    tracker->Dismissed(
        feature_engagement::kIPHiOSDefaultBrowserOverflowMenuBadgeFeature);
    return true;
  }

  return false;
}

namespace {

// Returns the FET feature associated with an overflow menu default browser
// promo placement.
const base::Feature& FeatureForDefaultBrowserPromoOverflowMenuPlacement(
    DefaultBrowserPromoOverflowMenuType type) {
  switch (type) {
    case DefaultBrowserPromoOverflowMenuType::kDestination:
      return feature_engagement::
          kIPHiOSPromoOverflowMenuDestinationDefaultBrowserFeature;
    case DefaultBrowserPromoOverflowMenuType::kShortcuts:
      return feature_engagement::
          kIPHiOSPromoOverflowMenuShortcutsDefaultBrowserFeature;
  }
}

// Returns whether `type` is enabled under the configured feature `state`.
bool IsDefaultBrowserPromoTypeEnabledForState(
    DefaultBrowserPromoOverflowMenuType type,
    DefaultBrowserPromoOverflowMenuState state) {
  switch (state) {
    case DefaultBrowserPromoOverflowMenuState::kDestination:
      return type == DefaultBrowserPromoOverflowMenuType::kDestination;
    case DefaultBrowserPromoOverflowMenuState::kShortcuts:
      return type == DefaultBrowserPromoOverflowMenuType::kShortcuts;
    case DefaultBrowserPromoOverflowMenuState::kBoth:
      return true;
  }
}

}  // namespace

// Struct used to count active overflow menu default browser promos per
// placement across windows (as the FET does not support showing multiple promos
// for the same FET feature at the same time in a multi-window setup).
struct DefaultBrowserPromoOverflowMenuActiveData
    : public base::SupportsUserData::Data {
  // The number of active menus per placement across all windows.
  base::flat_map<DefaultBrowserPromoOverflowMenuType, int> active_menus;

  // Key to use for this type in SupportsUserData.
  static constexpr char key[] = "DefaultBrowserPromoOverflowMenuActiveData";
};

bool ShouldShowDefaultBrowserPromoOverflowMenu(
    DefaultBrowserPromoOverflowMenuType type,
    feature_engagement::Tracker* tracker) {
  if (!tracker || IsChromeLikelyDefaultBrowser() ||
      !IsDefaultBrowserPromoOverflowMenuEnabled() ||
      !IsDefaultBrowserPromoTypeEnabledForState(
          type, CurrentDefaultBrowserPromoOverflowMenuState())) {
    return false;
  }

  DefaultBrowserPromoOverflowMenuActiveData* data =
      static_cast<DefaultBrowserPromoOverflowMenuActiveData*>(
          tracker->GetUserData(DefaultBrowserPromoOverflowMenuActiveData::key));

  // If this placement is already active in another window, increment its
  // refcount without re-querying the FET.
  if (data) {
    auto it = data->active_menus.find(type);
    if (it != data->active_menus.end() && it->second > 0) {
      it->second++;
      return true;
    }
  }

  const base::Feature& feature =
      FeatureForDefaultBrowserPromoOverflowMenuPlacement(type);
  if (!tracker->ShouldTriggerHelpUI(feature)) {
    return false;
  }

  // Create user data struct on first trigger.
  if (!data) {
    auto new_data =
        std::make_unique<DefaultBrowserPromoOverflowMenuActiveData>();
    data = new_data.get();
    tracker->SetUserData(DefaultBrowserPromoOverflowMenuActiveData::key,
                         std::move(new_data));
  }

  data->active_menus[type]++;
  return true;
}

void DismissDefaultBrowserPromoOverflowMenu(
    DefaultBrowserPromoOverflowMenuType type,
    feature_engagement::Tracker* tracker) {
  if (!tracker) {
    return;
  }

  CHECK(IsDefaultBrowserPromoOverflowMenuEnabled());
  const base::Feature& feature =
      FeatureForDefaultBrowserPromoOverflowMenuPlacement(type);
  DefaultBrowserPromoOverflowMenuActiveData* data =
      static_cast<DefaultBrowserPromoOverflowMenuActiveData*>(
          tracker->GetUserData(DefaultBrowserPromoOverflowMenuActiveData::key));

  if (!data) {
    tracker->Dismissed(feature);
    return;
  }

  auto it = data->active_menus.find(type);
  const bool should_dismiss =
      it == data->active_menus.end() || --it->second <= 0;
  if (should_dismiss && it != data->active_menus.end()) {
    data->active_menus.erase(it);
  }
  if (data->active_menus.empty()) {
    tracker->RemoveUserData(DefaultBrowserPromoOverflowMenuActiveData::key);
  }
  if (should_dismiss) {
    tracker->Dismissed(feature);
  }
}

NSInteger UserInteractionWithNonModalPromoCount() {
  NSNumber* number = GetObjectFromStorageForKey<NSNumber>(
      kUserInteractedWithNonModalPromoCount);
  return number.integerValue;
}

void LogUserInteractionWithNonModalPromo(
    NSInteger currentNonModalPromoInteractionsCount) {
  UpdateStorageWithDictionary(@{
    kLastTimeUserInteractedWithNonModalPromo : [NSDate date],
    kUserInteractedWithNonModalPromoCount :
        @(currentNonModalPromoInteractionsCount + 1),
  });
}

bool IsChromeLikelyDefaultBrowserXDays(int days) {
  return HasRecordedEventForKeyLessThanDelay(kLastHTTPURLOpenTime,
                                             base::Days(days));
}

bool IsChromeLikelyDefaultBrowser() {
  return HasRecordedEventForKeyLessThanDelay(kLastHTTPURLOpenTime,
                                             kLatestURLOpenForDefaultBrowser);
}

bool IsChromeLikelyDefaultBrowser7Days() {
  return HasRecordedEventForKeyLessThanDelay(kLastHTTPURLOpenTime,
                                             base::Days(7));
}

bool IsChromePotentiallyNoLongerDefaultBrowser(int likelyDefaultInterval,
                                               int likelyNotDefaultInterval) {
  bool wasLikelyDefaultBrowser =
      IsChromeLikelyDefaultBrowserXDays(likelyDefaultInterval);
  bool isStillLikelyDefaultBrowser =
      IsChromeLikelyDefaultBrowserXDays(likelyNotDefaultInterval);
  return wasLikelyDefaultBrowser && !isStillLikelyDefaultBrowser;
}

// Visible for testing.
NSString* const kDefaultBrowserUtilsKey = @"DefaultBrowserUtils";

// Visible for testing.
const NSArray<NSString*>* DefaultBrowserUtilsLegacyKeysForTesting() {
  NSArray<NSString*>* const keysForTesting = @[
    // clang-format off
    kLastHTTPURLOpenTime,
    kLastTimeUserInteractedWithNonModalPromo,
    kUserInteractedWithNonModalPromoCount,
    // clang-format on
  ];

  return keysForTesting;
}

bool IsPostRestoreDefaultBrowserEligibleUser() {
  return IsFirstSessionAfterDeviceRestore() == signin::Tribool::kTrue &&
         IsChromeLikelyDefaultBrowser();
}

void LogDefaultBrowserPromoHistogramForAction(
    IOSDefaultBrowserPromoType type,
    IOSDefaultBrowserPromoAction action) {
  switch (type) {
    case IOSDefaultBrowserPromoType::kAllTabs:
      base::UmaHistogramEnumeration(
          "IOS.DefaultBrowserFullscreenTailoredPromoAllTabs", action);
      break;
    case IOSDefaultBrowserPromoType::kMadeForIOS:
      base::UmaHistogramEnumeration(
          "IOS.DefaultBrowserFullscreenTailoredPromoMadeForIOS", action);
      break;
    case IOSDefaultBrowserPromoType::kStaySafe:
      base::UmaHistogramEnumeration(
          "IOS.DefaultBrowserFullscreenTailoredPromoStaySafe", action);
      break;
    case IOSDefaultBrowserPromoType::kGeneral:
      NOTREACHED();
  }
}

void LogDefaultBrowserFullscreenPromoOpportunity(std::optional<float> score) {
  if (!score.has_value() || !std::isfinite(*score)) {
    // Record model unavailability or execution failures separately without
    // polluting `OpportunityScore2.*` or locking the `FirstTime` cohort.
    base::UmaHistogramEnumeration(
        kFullscreenPromoOpportunityRegularHistogram,
        IOSDefaultBrowserVideoPromoOpportunity::kModelExecutionFailed);
    return;
  }

  const float score_value = *score;
  const int opportunity_score = base::ClampRound(score_value * 100.0f);
  IOSDefaultBrowserVideoPromoOpportunity opportunity_bucket;
  if (score_value < 0.1f) {
    opportunity_bucket = IOSDefaultBrowserVideoPromoOpportunity::kScoreUnder0_1;
  } else if (score_value < 0.2f) {
    opportunity_bucket = IOSDefaultBrowserVideoPromoOpportunity::kScore0_1To0_2;
  } else if (score_value < 0.4f) {
    opportunity_bucket = IOSDefaultBrowserVideoPromoOpportunity::kScore0_2To0_4;
  } else if (score_value < 0.6f) {
    opportunity_bucket = IOSDefaultBrowserVideoPromoOpportunity::kScore0_4To0_6;
  } else {
    opportunity_bucket =
        IOSDefaultBrowserVideoPromoOpportunity::kScore0_6AndAbove;
  }

  PrefService* local_state = GetApplicationContext()->GetLocalState();
  if (local_state) {
    const int current_cohort =
        segmentation_platform::features::
            kDefaultBrowserPromoPropensityModelExperimentCohort.Get();
    const int logged_cohort = local_state->GetInteger(
        prefs::kIosDefaultBrowserPromoOpportunityFirstTimeCohort);
    // Log first-time opportunity metrics once per client per experiment cohort.
    if (logged_cohort != current_cohort) {
      base::UmaHistogramEnumeration(
          kFullscreenPromoOpportunityFirstTimeHistogram, opportunity_bucket);
      base::UmaHistogramPercentage(
          kFullscreenPromoOpportunityScoreFirstTimeHistogram,
          opportunity_score);
      local_state->SetInteger(
          prefs::kIosDefaultBrowserPromoOpportunityFirstTimeCohort,
          current_cohort);
    }
  }

  base::UmaHistogramEnumeration(kFullscreenPromoOpportunityRegularHistogram,
                                opportunity_bucket);
  base::UmaHistogramPercentage(kFullscreenPromoOpportunityScoreRegularHistogram,
                               opportunity_score);
}

const base::Feature& GetFeatureForPromoReason(
    NonModalDefaultBrowserPromoReason promo_reason) {
  switch (promo_reason) {
    case NonModalDefaultBrowserPromoReason::PromoReasonOmniboxPaste:
      return feature_engagement::
          kIPHiOSPromoNonModalUrlPasteDefaultBrowserFeature;
    case NonModalDefaultBrowserPromoReason::PromoReasonAppSwitcher:
      return feature_engagement::
          kIPHiOSPromoNonModalAppSwitcherDefaultBrowserFeature;
    case NonModalDefaultBrowserPromoReason::PromoReasonShare:
      return feature_engagement::kIPHiOSPromoNonModalShareDefaultBrowserFeature;
    case NonModalDefaultBrowserPromoReason::PromoReasonNone:
      NOTREACHED();
  }
}

const std::string GetFeatureEventNameForPromoReason(
    NonModalDefaultBrowserPromoReason promo_reason) {
  switch (promo_reason) {
    case NonModalDefaultBrowserPromoReason::PromoReasonOmniboxPaste:
      return feature_engagement::events::
          kNonModalDefaultBrowserPromoUrlPasteTrigger;
    case NonModalDefaultBrowserPromoReason::PromoReasonAppSwitcher:
      return feature_engagement::events::
          kNonModalDefaultBrowserPromoAppSwitcherTrigger;
    case NonModalDefaultBrowserPromoReason::PromoReasonShare:
      return feature_engagement::events::
          kNonModalDefaultBrowserPromoShareTrigger;
    case NonModalDefaultBrowserPromoReason::PromoReasonNone:
      NOTREACHED();
  }
}

// Migration to FET

void LogNonModalPromoMigrationDone() {
  NSDictionary<NSString*, NSObject*>* update =
      @{kNonModalPromoMigrationDone : @YES};
  UpdateStorageWithDictionary(update);
}

bool IsNonModalPromoMigrationDone() {
  NSNumber* number =
      GetObjectFromStorageForKey<NSNumber>(kNonModalPromoMigrationDone);
  return number.boolValue;
}

void RecordDefaultBrowserPromoLastAction(
    IOSDefaultBrowserPromoAction action,
    IOSDefaultBrowserPromoSurface surface) {
  PrefService* local_state = GetApplicationContext()->GetLocalState();
  local_state->SetInteger(prefs::kIosDefaultBrowserPromoLastAction,
                          static_cast<int>(action));
  if (action == IOSDefaultBrowserPromoAction::kActionButton &&
      local_state->FindPreference(
          prefs::kIosDefaultBrowserPromoLastActionSurface)) {
    local_state->SetInteger(prefs::kIosDefaultBrowserPromoLastActionSurface,
                            static_cast<int>(surface));
  }
}

std::optional<IOSDefaultBrowserPromoAction> DefaultBrowserPromoLastAction() {
  if (!GetApplicationContext() || !GetApplicationContext()->GetLocalState()) {
    return std::nullopt;
  }
  const PrefService::Preference* last_action =
      GetApplicationContext()->GetLocalState()->FindPreference(
          prefs::kIosDefaultBrowserPromoLastAction);
  if (!last_action || last_action->IsDefaultValue()) {
    return std::nullopt;
  }
  int last_action_int = last_action->GetValue()->GetInt();
  return static_cast<IOSDefaultBrowserPromoAction>(last_action_int);
}

IOSDefaultBrowserPromoSurface DefaultBrowserPromoLastActionSurface() {
  if (!GetApplicationContext() || !GetApplicationContext()->GetLocalState()) {
    return IOSDefaultBrowserPromoSurface::kNone;
  }
  const PrefService::Preference* last_surface =
      GetApplicationContext()->GetLocalState()->FindPreference(
          prefs::kIosDefaultBrowserPromoLastActionSurface);
  if (!last_surface || last_surface->IsDefaultValue()) {
    return IOSDefaultBrowserPromoSurface::kNone;
  }
  return static_cast<IOSDefaultBrowserPromoSurface>(
      last_surface->GetValue()->GetInt());
}

void RecordDefaultBrowserFREPromoShown() {
  ApplicationContext* application_context = GetApplicationContext();
  if (!application_context) {
    return;
  }
  PrefService* local_state = application_context->GetLocalState();
  if (!local_state || !local_state->FindPreference(
                          prefs::kIosDefaultBrowserFREPromoShownTime)) {
    return;
  }
  local_state->SetTime(prefs::kIosDefaultBrowserFREPromoShownTime,
                       base::Time::Now());
}

bool WasDefaultBrowserFREPromoShownRecently(base::TimeDelta window) {
  ApplicationContext* application_context = GetApplicationContext();
  if (!application_context) {
    return false;
  }
  PrefService* local_state = application_context->GetLocalState();
  if (!local_state) {
    return false;
  }
  const PrefService::Preference* pref =
      local_state->FindPreference(prefs::kIosDefaultBrowserFREPromoShownTime);
  if (!pref || pref->IsDefaultValue()) {
    return false;
  }
  const base::Time shown_time =
      local_state->GetTime(prefs::kIosDefaultBrowserFREPromoShownTime);
  if (shown_time.is_null()) {
    return false;
  }
  const base::TimeDelta elapsed = base::Time::Now() - shown_time;
  return !elapsed.is_negative() && elapsed <= window;
}

NSDate* LastTimeUserInteractedWithNonModalPromo() {
  return GetObjectFromStorageForKey<NSDate>(
      kLastTimeUserInteractedWithNonModalPromo);
}

void OpenIOSDefaultBrowserSettingsPage(
    bool force_default_apps_if_available,
    UIApplication* ui_application_to_use,
    id<PictureInPictureCommands> pip_handler) {
  if (pip_handler && IsDefaultAppsDestinationAvailable()) {
    showDefaultBrowserPictureInPictureInstructions(pip_handler);
    return;
  }

  NSURL* url = [NSURL URLWithString:UIApplicationOpenSettingsURLString];
  if (@available(iOS 18.3, *)) {
    if (IsDefaultAppsDestinationAvailable() &&
        (force_default_apps_if_available ||
         IsUseDefaultAppsDestinationForPromosEnabled())) {
      url = [NSURL
          URLWithString:UIApplicationOpenDefaultApplicationsSettingsURLString];
    }
  }
  if (!ui_application_to_use) {
    ui_application_to_use = [UIApplication sharedApplication];
  }
  [ui_application_to_use openURL:url options:{} completionHandler:nil];
}

void MaybeShowContextualDefaultBrowserPromo(
    feature_engagement::Tracker* tracker,
    id<ContextualDefaultBrowserPromoCommands> promo_handler) {
  if (!tracker || !promo_handler) {
    return;
  }

  if (IsChromeLikelyDefaultBrowser()) {
    return;
  }

  if (!IsIOSDefaultBrowserContextualPromoEnabled()) {
    return;
  }

  if (tracker->ShouldTriggerHelpUI(
          feature_engagement::
              kIPHiOSPromoContextualDefaultBrowserGeminiFeature)) {
    [promo_handler showContextualDefaultBrowserPromoWithType:
                       ContextualDefaultBrowserPromoType::kGemini];
  }
}
