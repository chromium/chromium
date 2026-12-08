// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SIGNIN_ACCOUNT_SWITCHING_METRICS_H_
#define CHROME_BROWSER_SIGNIN_ACCOUNT_SWITCHING_METRICS_H_

#include "base/time/time.h"

class GaiaId;
class PrefService;
class Profile;

// Smart Account Switching metrics, sliced by the
// `SigninPrefs::AccountSwitchingTag` carried by the primary account of a
// profile (see `SigninPrefs`). The profile-taking `MaybeRecord*()` functions
// are no-ops unless `profile` is a regular profile whose primary account
// carries a tag. All functions are no-ops when
// !BUILDFLAG(ENABLE_DICE_SUPPORT).
namespace signin {

// Records the number of days since the switch if `profile`'s primary account
// carries a tag. Called on browser activation.
void MaybeRecordAccountSwitchingProfileActive(Profile* profile);

// Records the duration of a browsing session of `profile` if its primary
// account carries a tag.
void MaybeRecordAccountSwitchingSessionDuration(Profile* profile,
                                                base::TimeDelta session_length);

// Tag writers for a successful promo-initiated switch from `original_gaia_id`
// to `target_gaia_id`. They clear the previous tags of the profiles they write
// to. Call them after `target_gaia_id` is set as the primary account so failed
// or aborted switches do not leave bogus tags and intermediate sign-out pruning
// cannot wipe them.
//
// In-profile switch (Arm 1): tags `target_gaia_id` as `kSwitchedTo` in `prefs`.
// TODO(crbug.com/585131182): Call from the in-profile switch.
void MarkInProfileAccountSwitch(PrefService& prefs,
                                const GaiaId& original_gaia_id,
                                const GaiaId& target_gaia_id,
                                base::Time switch_time);

// Switch to a new profile (Arm 2): tags `original_gaia_id` as `kSwitchedFrom`
// in `original_prefs` and `target_gaia_id` as `kSwitchedTo` in `new_prefs`.
// TODO(crbug.com/585132335): Call from the switch to a new profile.
void MarkNewProfileAccountSwitch(PrefService& original_prefs,
                                 PrefService& new_prefs,
                                 const GaiaId& original_gaia_id,
                                 const GaiaId& target_gaia_id,
                                 base::Time switch_time);

}  // namespace signin

#endif  // CHROME_BROWSER_SIGNIN_ACCOUNT_SWITCHING_METRICS_H_
