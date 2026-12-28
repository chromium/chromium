// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SIGNIN_ACCOUNT_SWITCHING_METRICS_H_
#define CHROME_BROWSER_SIGNIN_ACCOUNT_SWITCHING_METRICS_H_

#include <optional>

#include "base/containers/span.h"
#include "base/time/time.h"
#include "components/signin/public/base/signin_buildflags.h"

class GaiaId;
class PrefService;
class Profile;
class ProfileAttributesEntry;

namespace profile_metrics {
enum class ProfileActivityThreshold;
}  // namespace profile_metrics

namespace signin_metrics {
enum class AccessPoint;
}  // namespace signin_metrics

// Smart Account Switching metrics: profile metrics sliced by the
// `SigninPrefs::AccountSwitchingTag` carried by the primary account of a
// profile (see `SigninPrefs`), and Desktop promo/UI interaction metrics. The
// profile-taking `MaybeRecord*()` functions are no-ops unless `profile` is a
// regular profile whose primary account carries a tag. All cross-platform
// functions are no-ops when !BUILDFLAG(ENABLE_DICE_SUPPORT).
namespace signin {

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
enum class AccountSwitchingPromoResult;

// Result of the once-per-cold-startup eligibility evaluation for the Desktop
// Smart Account Switching promo.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(AccountSwitchingPromoShouldShowResult)
enum class AccountSwitchingPromoShouldShowResult {
  kEligible = 0,
  kSigninDisallowed = 1,
  kSigninCookiesDisallowed = 2,
  kSignoutDisallowed = 3,
  kForceSigninEnabled = 4,
  kProfileCreationDisallowed = 5,
  kSwitchBackWindowActive = 6,
  // Returned by the shared eligibility evaluator when a promo fetch, promo
  // bubble, or switch is already active; not expected on normal cold startup.
  kPromoOrSwitchInProgress = 7,
  kNoPrimaryAccount = 8,
  kPrimaryAccountHasSyncConsent = 9,
  kPrimaryAccountAuthError = 10,
  kPrimaryAccountIneligible = 11,
  kPrimaryAccountSyncError = 12,
  kPrimaryAccountSigninGracePeriod = 13,
  // Deprecated: kGlobalIgnoreCapReached = 14,
  kGlobalIgnoreCooldown = 15,
  kGlobalExplicitDismissalCooldown = 16,
  kPostSwitchCooldown = 17,
  kNoSwitchingCandidate = 18,
  kCandidateAccountAuthError = 19,
  kCandidateAccountIneligible = 20,
  kCandidateSignedInOnOtherProfile = 21,
  kProfileSeparationRequired = 22,
  kPairSuppressedBySwitch = 23,
  kPairExplicitDismissalCapReached = 24,
  kPairIgnoreCapReached = 25,
  kMaxValue = kPairIgnoreCapReached,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/signin/enums.xml:AccountSwitchingPromoShouldShowResult)

// Reason a displayed Desktop Smart Account Switching prompt bubble closed
// without the user clicking the accept or decline button.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(AccountSwitchingPromoBubbleDismissReason)
enum class AccountSwitchingPromoBubbleDismissReason {
  kOther = 0,
  kCloseButton = 1,
  kEscapeKey = 2,
  kAvatarPill = 3,
  kAccountInvalidated = 4,
  kMaxValue = kAccountInvalidated,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/signin/enums.xml:AccountSwitchingPromoBubbleDismissReason)

// Lifecycle and outcome events for the Desktop Smart Account Switching
// post-switch confirmation bubble.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(AccountSwitchingConfirmationBubbleEvent)
enum class AccountSwitchingConfirmationBubbleEvent {
  kShown = 0,
  kAcknowledged = 1,
  kDismissedCloseButton = 2,
  kDismissedEscapeKey = 3,
  kDismissedAvatarPill = 4,
  kClosedAccountInvalidated = 5,
  kIgnored = 6,
  kNotDisplayed = 7,
  kMaxValue = kNotDisplayed,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/signin/enums.xml:AccountSwitchingConfirmationBubbleEvent)

// Lifecycle and outcome events for the Desktop Smart Account Switching
// browser-modal switch-back confirmation dialog (in-profile switch arm).
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(AccountSwitchingSwitchBackConfirmationDialogEvent)
enum class AccountSwitchingSwitchBackConfirmationDialogEvent {
  kShown = 0,
  kConfirmed = 1,
  kCancelled = 2,
  kDismissedEscapeKey = 3,
  kClosedAccountInvalidated = 4,
  kIgnored = 5,
  kNotDisplayed = 6,
  kMaxValue = kNotDisplayed,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/signin/enums.xml:AccountSwitchingSwitchBackConfirmationDialogEvent)

// Events for the Desktop Smart Account Switching 7-day Profile Menu switch-back
// row (in-profile switch arm). Row clicks are recorded separately in
// `Profile.Menu.ClickedActionableItem` as `kSwitchAccountButton`.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(AccountSwitchingSwitchBackEvent)
enum class AccountSwitchingSwitchBackEvent {
  kRowShown = 0,
  kSwitchSucceeded = 1,
  kSwitchFailed = 2,
  kMaxValue = kSwitchFailed,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/signin/enums.xml:AccountSwitchingSwitchBackEvent)

// Records the result of the once-per-cold-startup eligibility evaluation for
// the Desktop Smart Account Switching promo.
void RecordAccountSwitchingPromoShouldShowResult(
    AccountSwitchingPromoShouldShowResult result);

// Records the outcome of attempting to present the Desktop Smart Account
// Switching prompt bubble.
void RecordAccountSwitchingPromoResult(AccountSwitchingPromoResult result);

// Records why a displayed Desktop Smart Account Switching prompt bubble closed
// without an accept or decline action.
void RecordAccountSwitchingPromoBubbleDismissReason(
    AccountSwitchingPromoBubbleDismissReason reason);

// Records the 1-based cumulative number of times the Desktop Smart Account
// Switching prompt bubble has been shown for the unordered account pair,
// including the current impression.
void RecordAccountSwitchingPromoShownCount(int shown_count);

// Records the 1-based per-account-pair `shown_count` (including the current
// impression) when the user acts on the prompt bubble. `result` must be
// `kAccepted`, `kDeclined`, or `kDismissed`.
void RecordAccountSwitchingPromoActionAtShownCount(
    AccountSwitchingPromoResult result,
    int shown_count);

// Records whether a switch started by accepting the Desktop Smart Account
// Switching prompt bubble succeeded.
void RecordAccountSwitchingPromoSwitchSucceeded(bool success);

// Records a lifecycle or outcome event for the Desktop Smart Account Switching
// post-switch confirmation bubble.
void RecordAccountSwitchingConfirmationBubbleEvent(
    AccountSwitchingConfirmationBubbleEvent event);

// Records a lifecycle or outcome event for the Desktop Smart Account Switching
// switch-back confirmation modal dialog.
void RecordAccountSwitchingSwitchBackConfirmationDialogEvent(
    AccountSwitchingSwitchBackConfirmationDialogEvent event);

// Records an impression or switch outcome for the Desktop Smart Account
// Switching Profile Menu switch-back row.
void RecordAccountSwitchingSwitchBackEvent(
    AccountSwitchingSwitchBackEvent event);

// Records the 1-based cumulative number of completed switch-backs within the
// active 7-day switch-back window, including the switch-back just completed.
void RecordAccountSwitchingSwitchBackCount(int switch_back_count);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

// Records the `SigninPrefs::AccountSwitchingTag` (`kSwitchedFrom`,
// `kSwitchedTo`, `kSwitchedBack`) for each active tagged profile in `entries`
// for `activity_threshold`.
void MaybeRecordAccountSwitchingActiveProfiles(
    base::span<ProfileAttributesEntry* const> entries,
    profile_metrics::ProfileActivityThreshold activity_threshold);

// Records the number of days since the switch if `profile`'s primary account
// carries a tag. Called on browser activation.
void MaybeRecordAccountSwitchingProfileActive(Profile* profile);

// Records the duration of a browsing session of `profile` if its primary
// account carries a tag.
void MaybeRecordAccountSwitchingSessionDuration(Profile* profile,
                                                base::TimeDelta session_length);

// Records that `profile` was opened from the Profile Picker if its primary
// account carries a tag.
void MaybeRecordAccountSwitchingProfilePicked(Profile* profile);

// Records that `profile` is being deleted if its primary account carries a tag.
// Must be called while the primary account of `profile` is still set.
void MaybeRecordAccountSwitchingProfileDeleted(Profile* profile);

// Tag writers for a successful promo-initiated switch from `original_gaia_id`
// to `target_gaia_id`. They clear the previous tags of the profiles they write
// to. Call them after `target_gaia_id` is set as the primary account so failed
// or aborted switches do not leave bogus tags and intermediate sign-out pruning
// cannot wipe them.
//
// In-profile switch (Arm 1): tags `target_gaia_id` as `kSwitchedTo` in `prefs`
// and stores `original_gaia_id`'s `GaiaIdHash` on `target_gaia_id` so
// `original_gaia_id` is tagged `kSwitchedBack` (preserving `switch_time`) only
// if the user later switches back to it.
void MarkInProfileAccountSwitch(PrefService& prefs,
                                const GaiaId& original_gaia_id,
                                const GaiaId& target_gaia_id,
                                base::Time switch_time);

// Switch to a new profile (Arm 2): tags `original_gaia_id` as `kSwitchedFrom`
// in `original_prefs` and `target_gaia_id` as `kSwitchedTo` in `new_prefs`,
// storing `original_gaia_id`'s `GaiaIdHash` on `target_gaia_id` so
// `original_gaia_id` is tagged `kSwitchedBack` (preserving `switch_time`) only
// if the user later switches back to it in the new profile.
void MarkNewProfileAccountSwitch(PrefService& original_prefs,
                                 PrefService& new_prefs,
                                 const GaiaId& original_gaia_id,
                                 const GaiaId& target_gaia_id,
                                 base::Time switch_time);

// Updates the tags in `prefs` when `primary_gaia_id` becomes the primary
// account of a regular profile: tagged accounts keep their tag, returning to
// the original account of an in-profile or new-profile switch tags it
// `kSwitchedBack` (preserving `switch_time`) and records
// days-before-switch-back for the source implied by `access_point`, and any
// other untagged account clears all tags in `prefs`, leaving an untagged
// profile.
void OnAccountSwitchingPrimaryAccountSet(
    PrefService& prefs,
    const GaiaId& primary_gaia_id,
    std::optional<signin_metrics::AccessPoint> access_point);

}  // namespace signin

#endif  // CHROME_BROWSER_SIGNIN_ACCOUNT_SWITCHING_METRICS_H_
