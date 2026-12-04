// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/first_run/model/deferred_first_run_util.h"

#import <optional>
#import <utility>

#import "base/notreached.h"
#import "base/time/time.h"
#import "base/values.h"
#import "components/feature_engagement/public/event_constants.h"
#import "components/feature_engagement/public/tracker.h"
#import "components/prefs/pref_service.h"
#import "components/prefs/scoped_user_pref_update.h"
#import "ios/chrome/browser/authentication/history_sync/model/history_sync_utils.h"
#import "ios/chrome/browser/default_browser/model/utils.h"
#import "ios/chrome/browser/first_run/public/features.h"
#import "ios/chrome/browser/screen/ui_bundled/screen_type.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/public/features/features.h"

namespace {

// Converts `value`, an entry of `prefs::kFirstRunDeferredScreens`, into its
// corresponding deferrable `ScreenType`, or `std::nullopt` if invalid.
std::optional<ScreenType> DeferredScreenTypeFromValue(
    const base::Value& value) {
  const std::optional<int> raw_value = value.GetIfInt();
  if (!raw_value.has_value()) {
    return std::nullopt;
  }
  switch (*raw_value) {
    case static_cast<int>(ScreenType::kHistorySync):
      return ScreenType::kHistorySync;
    case static_cast<int>(ScreenType::kDefaultBrowserPromo):
      return ScreenType::kDefaultBrowserPromo;
    case static_cast<int>(ScreenType::kBestFeatures):
      return ScreenType::kBestFeatures;
    case static_cast<int>(ScreenType::kLensInteractivePromo):
      return ScreenType::kLensInteractivePromo;
    case static_cast<int>(ScreenType::kLensAnimatedPromo):
      return ScreenType::kLensAnimatedPromo;
    default:
      return std::nullopt;
  }
}

// Returns true if Lens or Lens Overlay has ever been opened on this install
// (both `prefs::kLensLastOpened` and `prefs::kLensOverlayLastPresented` are
// unsynced Local State prefs that cannot be recorded before First Run when
// Lens promos are deferred).
bool HasOpenedLensSinceFirstRun(const PrefService& local_state) {
  return !local_state.GetTime(prefs::kLensLastOpened).is_null() ||
         !local_state.GetTime(prefs::kLensOverlayLastPresented).is_null();
}

// Returns true if `type` is still eligible to be presented in the deferred
// First Run sequence.
bool IsDeferredScreenEligible(ScreenType type,
                              const PrefService& local_state,
                              PrefService& profile_prefs,
                              syncer::SyncService& sync_service,
                              AuthenticationService& authentication_service) {
  using enum ScreenType;
  switch (type) {
    case kHistorySync:
      return history_sync::GetSkipReason(&sync_service, &authentication_service,
                                         &profile_prefs,
                                         /*isOptional=*/true) ==
             history_sync::HistorySyncSkipReason::kNone;
    case kDefaultBrowserPromo:
      return !IsChromeLikelyDefaultBrowser();
    case kLensInteractivePromo:
      return IsBestOfAppLensInteractivePromoEnabled() &&
             !HasOpenedLensSinceFirstRun(local_state);
    case kLensAnimatedPromo:
      return IsBestOfAppLensAnimatedPromoEnabled() &&
             !HasOpenedLensSinceFirstRun(local_state);
    case kBestFeatures:
      return true;
    case kSignIn:
    case kChoice:
    case kSyncedSetUp:
    case kGuidedTour:
    case kSafariImport:
    case kStepsCompleted:
      NOTREACHED();
  }
}

}  // namespace

bool HasDeferredFirstRunScreens(const PrefService* local_state) {
  return local_state &&
         !local_state->GetList(prefs::kFirstRunDeferredScreens).empty();
}

bool ShouldSkipPostFirstRunActionsForFREAblation(
    const PrefService* local_state) {
  // Check `HasDeferredFirstRunScreens` before `IsFREAblationEnabled()` so
  // ineligible users without deferred screens do not activate the
  // `kFREAblation` trial.
  return HasDeferredFirstRunScreens(local_state) &&
         first_run::IsFREAblationEnabled() &&
         first_run::GetFREAblationVariationType() ==
             first_run::FREAblationVariationType::kSkipAllExceptSignInAndChoice;
}

ScreenType PopNextDeferredFirstRunScreen(PrefService& local_state,
                                         feature_engagement::Tracker& tracker) {
  if (!HasDeferredFirstRunScreens(&local_state)) {
    return ScreenType::kStepsCompleted;
  }
  std::optional<ScreenType> type;
  {
    // Scoped so that the pref is updated before `tracker` is notified.
    ScopedListPrefUpdate update(local_state, prefs::kFirstRunDeferredScreens);
    base::ListValue& list = update.Get();
    // Invalid entries are removed first so that the pref is empty exactly when
    // no valid screen remains, and completion is notified along with the last
    // valid screen.
    list.EraseIf([](const base::Value& entry) {
      return !DeferredScreenTypeFromValue(entry).has_value();
    });
    if (!list.empty()) {
      type = DeferredScreenTypeFromValue(list.front());
      list.erase(list.begin());
    }
  }
  if (!HasDeferredFirstRunScreens(&local_state)) {
    tracker.NotifyEvent(
        feature_engagement::events::kIOSDeferredFirstRunComplete);
  }
  return type.value_or(ScreenType::kStepsCompleted);
}

void RemoveIneligibleDeferredFirstRunScreens(
    PrefService& local_state,
    PrefService& profile_prefs,
    syncer::SyncService& sync_service,
    AuthenticationService& authentication_service,
    feature_engagement::Tracker& tracker) {
  if (!HasDeferredFirstRunScreens(&local_state)) {
    return;
  }
  const base::ListValue& current_list =
      local_state.GetList(prefs::kFirstRunDeferredScreens);

  base::ListValue eligible_screens;
  for (const base::Value& entry : current_list) {
    const std::optional<ScreenType> type = DeferredScreenTypeFromValue(entry);
    if (type.has_value() &&
        IsDeferredScreenEligible(*type, local_state, profile_prefs,
                                 sync_service, authentication_service)) {
      eligible_screens.Append(static_cast<int>(*type));
    }
  }

  if (eligible_screens.size() == current_list.size()) {
    return;
  }
  if (eligible_screens.empty()) {
    local_state.ClearPref(prefs::kFirstRunDeferredScreens);
    tracker.NotifyEvent(
        feature_engagement::events::kIOSDeferredFirstRunComplete);
  } else {
    local_state.SetList(prefs::kFirstRunDeferredScreens,
                        std::move(eligible_screens));
  }
}
