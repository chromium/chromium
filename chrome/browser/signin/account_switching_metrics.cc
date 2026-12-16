// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/signin/account_switching_metrics.h"

#include "components/signin/public/base/signin_buildflags.h"

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/time/time.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_metrics.h"
#include "chrome/browser/signin/account_switching_manager.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "components/profile_metrics/counts.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/gaia_id_hash.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "google_apis/gaia/gaia_id.h"
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

namespace signin {

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
namespace {

struct SwitchState {
  SigninPrefs::AccountSwitchingTag tag =
      SigninPrefs::AccountSwitchingTag::kNone;
  std::optional<base::Time> switch_time;
};

// Returns the tag and switch time of the primary account of `profile`. The tag
// is `kNone` for non-regular and signed-out profiles.
SwitchState GetSwitchState(Profile* profile) {
  if (!profile || !profile->IsRegularProfile()) {
    return {};
  }
  IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfileIfExists(profile);
  if (!identity_manager) {
    return {};
  }
  const GaiaId gaia_id =
      identity_manager->GetPrimaryAccountInfo(ConsentLevel::kSignin).gaia;
  if (gaia_id.empty()) {
    return {};
  }
  SigninPrefs signin_prefs(*profile->GetPrefs());
  return {signin_prefs.GetAccountSwitchingTag(gaia_id),
          signin_prefs.GetAccountSwitchingTime(gaia_id)};
}

// LINT.IfChange(AccountSwitchingTag)
std::string_view GetTagSuffix(SigninPrefs::AccountSwitchingTag tag) {
  switch (tag) {
    case SigninPrefs::AccountSwitchingTag::kNone:
      NOTREACHED();
    case SigninPrefs::AccountSwitchingTag::kSwitchedFrom:
      return ".SwitchedFrom";
    case SigninPrefs::AccountSwitchingTag::kSwitchedTo:
      return ".SwitchedTo";
    case SigninPrefs::AccountSwitchingTag::kSwitchedBack:
      return ".SwitchedBack";
  }
}
// LINT.ThenChange(//tools/metrics/histograms/variants.xml:AccountSwitchingTag)

enum class SwitchBackSource {
  kManual,
  kProfileMenu,
};

SwitchBackSource GetSwitchBackSource(
    std::optional<signin_metrics::AccessPoint> access_point) {
  return access_point == signin_metrics::AccessPoint::kProfileMenuSwitchAccount
             ? SwitchBackSource::kProfileMenu
             : SwitchBackSource::kManual;
}

// LINT.IfChange(AccountSwitchingSwitchBackSource)
std::string_view GetSwitchBackSourceSuffix(SwitchBackSource source) {
  switch (source) {
    case SwitchBackSource::kManual:
      return ".Manual";
    case SwitchBackSource::kProfileMenu:
      return ".ProfileMenu";
  }
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/signin/histograms.xml:AccountSwitchingSwitchBackSource)

int GetSwitchBackSourceExclusiveMax(SwitchBackSource source) {
  switch (source) {
    case SwitchBackSource::kManual:
      // 0..28 days + overflow bucket at 29+.
      return 29;
    case SwitchBackSource::kProfileMenu:
      // 0..8 days + overflow bucket at 9+.
      return 9;
  }
}

bool IsValidSwitch(const GaiaId& original_gaia_id,
                   const GaiaId& target_gaia_id,
                   base::Time switch_time) {
  return !original_gaia_id.empty() && !target_gaia_id.empty() &&
         original_gaia_id != target_gaia_id && !switch_time.is_null();
}

// Records the tag of `profile` as a sample of `histogram`, if tagged.
void MaybeRecordTagEnumeration(std::string_view histogram, Profile* profile) {
  SigninPrefs::AccountSwitchingTag tag = GetSwitchState(profile).tag;
  if (tag != SigninPrefs::AccountSwitchingTag::kNone) {
    base::UmaHistogramEnumeration(histogram, tag);
  }
}

// 1..20 impressions + overflow bucket at 21+.
constexpr int kPromoShownCountExclusiveMax = 21;

// 1..20 switch-backs + overflow bucket at 21+.
constexpr int kSwitchBackCountExclusiveMax = 21;

// LINT.IfChange(AccountSwitchingPromoAction)
std::string_view GetPromoActionName(AccountSwitchingPromoResult result) {
  switch (result) {
    case AccountSwitchingPromoResult::kAccepted:
      return "Accepted";
    case AccountSwitchingPromoResult::kDeclined:
      return "Declined";
    case AccountSwitchingPromoResult::kDismissed:
      return "Dismissed";
    case AccountSwitchingPromoResult::kIgnored:
    case AccountSwitchingPromoResult::kNotDisplayedOther:
    case AccountSwitchingPromoResult::kNotDisplayedNoAvatarButton:
    case AccountSwitchingPromoResult::kNotDisplayedNoBrowserWindow:
    case AccountSwitchingPromoResult::kNotDisplayedCompetingUi:
    case AccountSwitchingPromoResult::kNotDisplayedPreviewDataFetchFailed:
    case AccountSwitchingPromoResult::kNotDisplayedPreviewDataFetchTimeout:
    case AccountSwitchingPromoResult::kNotDisplayedEligibilityChanged:
    case AccountSwitchingPromoResult::kNotDisplayedShutdown:
      NOTREACHED();
  }
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/signin/histograms.xml:AccountSwitchingPromoAction)

}  // namespace

void RecordAccountSwitchingPromoShouldShowResult(
    AccountSwitchingPromoShouldShowResult result) {
  base::UmaHistogramEnumeration("Signin.AccountSwitchingPromo.ShouldShowResult",
                                result);
}

void RecordAccountSwitchingPromoResult(AccountSwitchingPromoResult result) {
  base::UmaHistogramEnumeration("Signin.AccountSwitchingPromo.Result", result);
}

void RecordAccountSwitchingPromoBubbleDismissReason(
    AccountSwitchingPromoBubbleDismissReason reason) {
  base::UmaHistogramEnumeration(
      "Signin.AccountSwitchingPromo.BubbleDismissReason", reason);
}

void RecordAccountSwitchingPromoShownCount(int shown_count) {
  base::UmaHistogramExactLinear("Signin.AccountSwitchingPromo.ShownCount",
                                shown_count, kPromoShownCountExclusiveMax);
}

void RecordAccountSwitchingPromoActionAtShownCount(
    AccountSwitchingPromoResult result,
    int shown_count) {
  base::UmaHistogramExactLinear(
      base::StrCat({"Signin.AccountSwitchingPromo.", GetPromoActionName(result),
                    "AtShownCount"}),
      shown_count, kPromoShownCountExclusiveMax);
}

void RecordAccountSwitchingPromoSwitchSucceeded(bool success) {
  base::UmaHistogramBoolean("Signin.AccountSwitchingPromo.SwitchSucceeded",
                            success);
}

void RecordAccountSwitchingConfirmationBubbleEvent(
    AccountSwitchingConfirmationBubbleEvent event) {
  base::UmaHistogramEnumeration(
      "Signin.AccountSwitchingPromo.ConfirmationBubble.Event", event);
}

void RecordAccountSwitchingSwitchBackConfirmationDialogEvent(
    AccountSwitchingSwitchBackConfirmationDialogEvent event) {
  base::UmaHistogramEnumeration(
      "Signin.AccountSwitching.SwitchBack.ConfirmationDialog.Event", event);
}

void RecordAccountSwitchingSwitchBackEvent(
    AccountSwitchingSwitchBackEvent event) {
  base::UmaHistogramEnumeration("Signin.AccountSwitching.SwitchBack.Event",
                                event);
}

void RecordAccountSwitchingSwitchBackCount(int switch_back_count) {
  base::UmaHistogramExactLinear("Signin.AccountSwitching.SwitchBack.Count",
                                switch_back_count,
                                kSwitchBackCountExclusiveMax);
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

void MaybeRecordAccountSwitchingActiveProfiles(
    base::span<ProfileAttributesEntry* const> entries,
    profile_metrics::ProfileActivityThreshold activity_threshold) {
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  std::vector<SigninPrefs::AccountSwitchingTag> active_tags;
  for (const ProfileAttributesEntry* entry : entries) {
    if (!entry) {
      continue;
    }
    const SigninPrefs::AccountSwitchingTag tag =
        entry->GetAccountSwitchingTag();
    if (tag != SigninPrefs::AccountSwitchingTag::kNone &&
        ProfileMetrics::IsProfileActive(entry, activity_threshold)) {
      active_tags.push_back(tag);
    }
  }
  if (active_tags.empty()) {
    return;
  }
  const std::string histogram_name = base::StrCat(
      {"Profile.ActiveProfiles.AccountSwitching",
       profile_metrics::GetProfileActivityThresholdSuffix(activity_threshold)});
  for (SigninPrefs::AccountSwitchingTag tag : active_tags) {
    base::UmaHistogramEnumeration(histogram_name, tag);
  }
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
}

void MaybeRecordAccountSwitchingProfileActive(Profile* profile) {
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  SwitchState state = GetSwitchState(profile);
  if (state.tag == SigninPrefs::AccountSwitchingTag::kNone ||
      !state.switch_time || state.switch_time->is_null()) {
    return;
  }
  const base::TimeDelta elapsed = base::Time::Now() - *state.switch_time;
  if (elapsed.is_negative()) {
    return;  // The clock moved backwards.
  }
  base::UmaHistogramExactLinear(
      base::StrCat(
          {"Signin.AccountSwitching.DaysSinceSwitch", GetTagSuffix(state.tag)}),
      elapsed.InDays(), 31);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
}

void MaybeRecordAccountSwitchingSessionDuration(
    Profile* profile,
    base::TimeDelta session_length) {
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  SigninPrefs::AccountSwitchingTag tag = GetSwitchState(profile).tag;
  if (tag == SigninPrefs::AccountSwitchingTag::kNone) {
    return;
  }
  base::UmaHistogramCustomTimes(
      base::StrCat(
          {"Profile.SessionDuration.AccountSwitching", GetTagSuffix(tag)}),
      session_length, base::Milliseconds(1), base::Hours(24), 50);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
}

void MaybeRecordAccountSwitchingProfilePicked(Profile* profile) {
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  MaybeRecordTagEnumeration("Signin.AccountSwitching.ProfilePickerSelection",
                            profile);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
}

void MaybeRecordAccountSwitchingProfileDeleted(Profile* profile) {
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  MaybeRecordTagEnumeration("Signin.AccountSwitching.ProfileDeleted", profile);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
}

void MarkInProfileAccountSwitch(PrefService& prefs,
                                const GaiaId& original_gaia_id,
                                const GaiaId& target_gaia_id,
                                base::Time switch_time) {
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  if (!IsValidSwitch(original_gaia_id, target_gaia_id, switch_time)) {
    return;
  }
  SigninPrefs signin_prefs(prefs);
  signin_prefs.ClearAllAccountSwitchingTags();
  signin_prefs.SetAccountSwitchingTag(
      target_gaia_id, SigninPrefs::AccountSwitchingTag::kSwitchedTo,
      switch_time);
  // Store a `GaiaIdHash` rather than the raw `original_gaia_id` because this
  // pref lives under `target_gaia_id` and is not cleaned up when
  // `original_gaia_id` signs out.
  signin_prefs.SetAccountSwitchingSourceAccountHash(
      target_gaia_id, GaiaIdHash::FromGaiaId(original_gaia_id));
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
}

void MarkNewProfileAccountSwitch(PrefService& original_prefs,
                                 PrefService& new_prefs,
                                 const GaiaId& original_gaia_id,
                                 const GaiaId& target_gaia_id,
                                 base::Time switch_time) {
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  if (!IsValidSwitch(original_gaia_id, target_gaia_id, switch_time) ||
      &original_prefs == &new_prefs) {
    return;
  }
  SigninPrefs original_signin_prefs(original_prefs);
  original_signin_prefs.ClearAllAccountSwitchingTags();
  original_signin_prefs.SetAccountSwitchingTag(
      original_gaia_id, SigninPrefs::AccountSwitchingTag::kSwitchedFrom,
      switch_time);

  SigninPrefs new_signin_prefs(new_prefs);
  new_signin_prefs.ClearAllAccountSwitchingTags();
  new_signin_prefs.SetAccountSwitchingTag(
      target_gaia_id, SigninPrefs::AccountSwitchingTag::kSwitchedTo,
      switch_time);
  // Store a `GaiaIdHash` rather than the raw `original_gaia_id` because this
  // pref lives under `target_gaia_id` and is not cleaned up when
  // `original_gaia_id` signs out.
  new_signin_prefs.SetAccountSwitchingSourceAccountHash(
      target_gaia_id, GaiaIdHash::FromGaiaId(original_gaia_id));
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
}

void OnAccountSwitchingPrimaryAccountSet(
    PrefService& prefs,
    const GaiaId& primary_gaia_id,
    std::optional<signin_metrics::AccessPoint> access_point) {
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  if (primary_gaia_id.empty()) {
    return;
  }
  SigninPrefs signin_prefs(prefs);
  if (signin_prefs.GetAccountSwitchingTag(primary_gaia_id) !=
      SigninPrefs::AccountSwitchingTag::kNone) {
    return;
  }
  if (std::optional<GaiaId> switched_to_gaia_id =
          signin_prefs.FindAccountSwitchedFrom(
              GaiaIdHash::FromGaiaId(primary_gaia_id))) {
    std::optional<base::Time> switch_time =
        signin_prefs.GetAccountSwitchingTime(*switched_to_gaia_id);
    if (!switch_time || switch_time->is_null()) {
      return;
    }
    // Preserve the initial switch time so `DaysSinceSwitch.SwitchedBack`
    // shares the same Day-0 origin with `SwitchedFrom`/`SwitchedTo`. Because
    // `primary_gaia_id` now carries `kSwitchedBack`, subsequently signing back
    // into `kSwitchedTo` and returning to `primary_gaia_id` again hits the
    // early `tag != kNone` return above and does not re-emit
    // `DaysBeforeSwitchBack`.
    signin_prefs.SetAccountSwitchingTag(
        primary_gaia_id, SigninPrefs::AccountSwitchingTag::kSwitchedBack,
        *switch_time);
    const base::TimeDelta elapsed = base::Time::Now() - *switch_time;
    if (!elapsed.is_negative()) {
      const SwitchBackSource source = GetSwitchBackSource(access_point);
      base::UmaHistogramExactLinear(
          base::StrCat({"Signin.AccountSwitching.DaysBeforeSwitchBack",
                        GetSwitchBackSourceSuffix(source)}),
          elapsed.InDays(), GetSwitchBackSourceExclusiveMax(source));
    }
    return;
  }
  signin_prefs.ClearAllAccountSwitchingTags();
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
}

}  // namespace signin
