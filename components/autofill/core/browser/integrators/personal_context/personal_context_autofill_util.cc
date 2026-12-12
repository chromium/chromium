// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/integrators/personal_context/personal_context_autofill_util.h"

#include "base/metrics/histogram_functions.h"
#include "base/time/time.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/permissions/autofill_ai/autofill_ai_permission_util.h"
#include "components/personal_context/core/personal_context_eligibility_service.h"
#include "components/personal_context/core/personal_context_prefs.h"
#include "components/personal_context/core/personal_context_types.h"
#include "components/prefs/pref_service.h"

namespace autofill {

bool ShouldShowPersonalContextAmbientAutofillNotice(AutofillClient& client) {
  const PrefService* prefs = client.GetPrefs();
  personal_context::PersonalContextEligibilityService* eligibility_service =
      client.GetPersonalContextEligibilityService();
  if (!prefs || !eligibility_service) {
    return false;
  }

  if (eligibility_service->GetEligibilityState() !=
      personal_context::PersonalContextEligibilityState::kEligible) {
    // Account not eligible.
    return false;
  }

  return prefs->GetBoolean(
             personal_context::prefs::
                 kPersonalContextInAutofillSettingsToggleStatus) &&
         prefs->GetBoolean(
             personal_context::prefs::
                 kPersonalContextAmbientAutofillNoticeShouldBeShown);
}

void MarkPersonalContextAmbientAutofillNoticeAsAcknowledged(
    PrefService* prefs) {
  if (!prefs) {
    return;
  }

  const int count = prefs->GetInteger(
      personal_context::prefs::
          kPersonalContextAmbientAutofillNoticeImpressionCount);
  base::UmaHistogramCounts100(
      "PersonalContext.NoticeImpressionsBeforeAck.AmbientAutofill", count);
  prefs->ClearPref(personal_context::prefs::
                       kPersonalContextAmbientAutofillNoticeImpressionCount);

  prefs->SetBoolean(personal_context::prefs::
                        kPersonalContextAmbientAutofillNoticeShouldBeShown,
                    false);
  prefs->SetTime(
      personal_context::prefs::kAmbientAutofillNoticeAcknowledgedTimestamp,
      base::Time::Now());
}

bool ShouldShowPersonalContextAutofillSetting(
    const AutofillClient& client,
    personal_context::PersonalContextEligibilityService* eligibility_service) {
  return ShouldShowPersonalContextAutofillSetting(
#if !BUILDFLAG(IS_FUCHSIA)
      client.GetGoogleGroupsManager(),
#endif
      client.GetPrefs(), client.GetEntityDataManager(),
      client.GetIdentityManager(), client.GetSyncService(),
      client.IsWalletPublicPassStorageEnabled(), client.IsOffTheRecord(),
      client.GetVariationConfigCountryCode(), eligibility_service,
      client.GetSubscriptionEligibilityService());
}

bool ShouldShowPersonalContextAutofillSetting(
#if !BUILDFLAG(IS_FUCHSIA)
    const GoogleGroupsManager* google_groups_manager,
#endif
    const PrefService* prefs,
    const EntityDataManager* edm,
    const signin::IdentityManager* identity_manager,
    const syncer::SyncService* sync_service,
    bool is_wallet_public_pass_storage_enabled,
    bool is_off_the_record,
    const GeoIpCountryCode& country_code,
    personal_context::PersonalContextEligibilityService* eligibility_service,
    const subscription_eligibility::SubscriptionEligibilityService*
        subscription_service) {
  if (!eligibility_service) {
    return false;
  }

  return MayPerformAutofillAiAction(
#if !BUILDFLAG(IS_FUCHSIA)
      google_groups_manager,
#endif
      prefs, edm, identity_manager, sync_service,
      is_wallet_public_pass_storage_enabled, is_off_the_record, country_code,
      eligibility_service->GetEligibilityState(),
      AutofillAiAction::kShowAmbientAutofillInSettings);
}

}  // namespace autofill
