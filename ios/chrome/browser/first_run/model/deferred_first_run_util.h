// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_FIRST_RUN_MODEL_DEFERRED_FIRST_RUN_UTIL_H_
#define IOS_CHROME_BROWSER_FIRST_RUN_MODEL_DEFERRED_FIRST_RUN_UTIL_H_

class AuthenticationService;
class PrefService;
enum class ScreenType;

namespace feature_engagement {
class Tracker;
}  // namespace feature_engagement

namespace syncer {
class SyncService;
}  // namespace syncer

// Returns true if `local_state` is non-null and its
// `prefs::kFirstRunDeferredScreens` is non-empty.
bool HasDeferredFirstRunScreens(const PrefService* local_state);

// Returns true if post-First Run actions and follow-up IPH bubbles should be
// suppressed because `kFREAblation` is in the `kSkipAllExceptSignInAndChoice`
// arm and deferred screens are pending in `local_state`, which may be null.
bool ShouldSkipPostFirstRunActionsForFREAblation(
    const PrefService* local_state);

// Pops and returns the next valid deferrable `ScreenType` from
// `prefs::kFirstRunDeferredScreens` in `local_state`, or returns
// `ScreenType::kStepsCompleted` when none remain. Invalid entries are removed
// from the pref, so it is empty exactly when no valid screen remains. Notifies
// `tracker` of `kIOSDeferredFirstRunComplete` when this empties the pref.
ScreenType PopNextDeferredFirstRunScreen(PrefService& local_state,
                                         feature_engagement::Tracker& tracker);

// Removes entries from `prefs::kFirstRunDeferredScreens` in `local_state` that
// are malformed, non-deferrable, or no longer eligible to be presented (e.g.,
// `ScreenType::kHistorySync` when signed out or already opted in,
// `ScreenType::kDefaultBrowserPromo` when Chrome is likely already the default
// browser, or Lens promos when disabled or after Lens has been opened since
// First Run). Records why each ineligible screen was removed to
// `IOS.DeferredFirstRun.ScreenRemoved`. Notifies `tracker` of
// `kIOSDeferredFirstRunComplete` when this empties the pref.
void RemoveIneligibleDeferredFirstRunScreens(
    PrefService& local_state,
    PrefService& profile_prefs,
    syncer::SyncService& sync_service,
    AuthenticationService& authentication_service,
    feature_engagement::Tracker& tracker);

#endif  // IOS_CHROME_BROWSER_FIRST_RUN_MODEL_DEFERRED_FIRST_RUN_UTIL_H_
