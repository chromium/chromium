// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SIGNIN_PUBLIC_BROWSER_ACCOUNT_SWITCHING_PROMO_PREFS_H_
#define COMPONENTS_SIGNIN_PUBLIC_BROWSER_ACCOUNT_SWITCHING_PROMO_PREFS_H_

#include "base/containers/flat_set.h"
#include "google_apis/gaia/gaia_id.h"

class PrefRegistrySimple;
class PrefService;

namespace signin {

// Local state dictionary pref storing per-account-pair suppression and 24-hour
// retention state for the smart account switching startup promo. Global
// cooldowns and caps are enforced via Feature Engagement Tracker rules.
// Stored in Local State (rather than profile prefs) so that per-account-pair
// limits and retention state are preserved if the personal profile is converted
// into a managed profile (creating a new personal profile).
inline constexpr char kAccountSwitchingPromoStatePref[] =
    "signin.account_switching_promo.state";

// Registers local state preferences used by the account switching promo.
void RegisterAccountSwitchingPromoLocalStatePrefs(PrefRegistrySimple* registry);

// Returns whether the account switching promo may be shown for the
// (`primary_gaia_id`, `target_gaia_id`) pair. Applies the per-account-pair
// rules (reverse-switch suppression and a cap of 2 explicit dismissals). Global
// cooldowns and caps are enforced by Feature Engagement Tracker.
// `local_state` must be the Local State `PrefService`.
bool CanShowAccountSwitchingPromo(const PrefService& local_state,
                                  const GaiaId& primary_gaia_id,
                                  const GaiaId& target_gaia_id);

// Suppresses the reverse pair
// `(new_primary_gaia_id, previous_primary_gaia_id)` when the user switches from
// `previous_primary_gaia_id` to `new_primary_gaia_id` (until one of the
// accounts is removed from the device). `local_state` must be the Local State
// `PrefService`.
void SuppressAccountSwitchingReversePair(PrefService& local_state,
                                         const GaiaId& previous_primary_gaia_id,
                                         const GaiaId& new_primary_gaia_id);

// Deletes any stored per-pair or retention state referencing accounts absent
// from `active_gaia_ids`. `active_gaia_ids` is expected to be the complete set
// of accounts currently on the device. `local_state` must be the Local State
// `PrefService`.
void DeleteAccountSwitchingPromoStateForRemovedAccounts(
    PrefService& local_state,
    const base::flat_set<GaiaId>& active_gaia_ids);

// Increments the explicit dismissal ("Not now") count of the
// (`primary_gaia_id`, `target_gaia_id`) pair in `local_state`.
// `local_state` must be the Local State `PrefService`.
// `primary_gaia_id` and `target_gaia_id` must be non-empty and distinct.
void RecordAccountSwitchingPromoExplicitlyDismissed(
    PrefService& local_state,
    const GaiaId& primary_gaia_id,
    const GaiaId& target_gaia_id);

// Must be called after an account switch initiated from the account switching
// promo to `switched_target_gaia_id` has succeeded. Records the acceptance
// timestamp and target account to evaluate 24-hour retention later. Reverse
// pair suppression is recorded separately via
// `SuppressAccountSwitchingReversePair()` when the switch is performed.
// `local_state` must be the Local State `PrefService`.
void RecordAccountSwitchingPromoAccepted(PrefService& local_state,
                                         const GaiaId& switched_target_gaia_id);

// Evaluates 24-hour retention for an accepted switch, and records the
// `Signin.AccountSwitchingPromo.SwitchedAwayWithin24Hours` metric if a terminal
// state is reached. Should be called on app startup, foregrounding, and on
// primary account changes. If 24 hours have elapsed without a switch being
// recorded during the window, logs `false` (assuming the user remained on the
// target account for the full window prior to any subsequent switch).
// Otherwise, if the user switched away before 24 hours elapsed, logs `true`. If
// the system clock moved backwards before `last_accepted_switch_time`, drops
// the pending state without recording a metric. If the 24-hour window has not
// elapsed yet and the user is still on the target account, or if no switch is
// pending, does nothing. If a metric is recorded, clears the accepted switch
// state. `local_state` must be the Local State `PrefService`.
// `current_primary_gaia_id` is the currently authenticated primary `GaiaId` (or
// an empty `GaiaId` if signed out).
void MaybeRecordAccountSwitchingRetention(
    PrefService& local_state,
    const GaiaId& current_primary_gaia_id);

}  // namespace signin

#endif  // COMPONENTS_SIGNIN_PUBLIC_BROWSER_ACCOUNT_SWITCHING_PROMO_PREFS_H_
