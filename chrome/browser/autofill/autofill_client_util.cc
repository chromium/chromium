// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/autofill/autofill_client_util.h"

#include <string>

#include "base/check.h"
#include "base/strings/string_util.h"
#include "chrome/browser/account_settings/account_setting_service_factory.h"
#include "chrome/browser/autofill/autofill_entity_data_manager_factory.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/metrics/variations/google_groups_manager_factory.h"
#include "chrome/browser/personal_context/personal_context_eligibility_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "components/account_settings/account_setting_service.h"
#include "components/account_settings/account_settings.h"
#include "components/autofill/core/browser/country_type.h"
#include "components/autofill/core/browser/integrators/personal_context/personal_context_autofill_util.h"
#include "components/variations/service/variations_service.h"

namespace autofill {

GeoIpCountryCode GetCountryCodeFromVariations() {
  variations::VariationsService* variation_service =
      g_browser_process->variations_service();
  return GeoIpCountryCode(
      variation_service
          ? base::ToUpperASCII(variation_service->GetLatestCountry())
          : std::string());
}

bool IsWalletPublicPassStorageEnabled(Profile* profile) {
  CHECK(profile);
  account_settings::AccountSettingService* setting_service =
      AccountSettingServiceFactory::GetForProfile(profile);
  return setting_service &&
         setting_service
             ->GetBoolean(account_settings::kWalletPrivacyContextualSurfacing)
             .value_or(false);
}

bool ShouldShowPersonalContextAutofillSetting(Profile* profile) {
  CHECK(profile);
  return ShouldShowPersonalContextAutofillSetting(
      GoogleGroupsManagerFactory::GetForBrowserContext(
          profile->GetOriginalProfile()),
      profile->GetPrefs(),
      AutofillEntityDataManagerFactory::GetForProfile(profile),
      IdentityManagerFactory::GetForProfile(profile->GetOriginalProfile()),
      SyncServiceFactory::GetForProfile(profile),
      IsWalletPublicPassStorageEnabled(profile), profile->IsOffTheRecord(),
      GetCountryCodeFromVariations(),
      PersonalContextEligibilityServiceFactory::GetForProfile(profile));
}

}  // namespace autofill
