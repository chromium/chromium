// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/new_tab_page/action_chips/action_chips_eligibility.h"

#include <optional>

#include "base/feature_list.h"
#include "base/i18n/language_tag.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/new_tab_page/composebox/variations/composebox_fieldtrial.h"
#include "components/application_locale_storage/application_locale_storage.h"
#include "components/omnibox/browser/aim_eligibility_service.h"
#include "components/search/ntp_features.h"

namespace action_chips {
namespace {

bool IsScaledActionChipsDefaultLocale() {
  if (!g_browser_process) {
    return false;
  }
  GlobalFeatures* features = g_browser_process->GetFeatures();
  if (!features || !features->application_locale_storage()) {
    return false;
  }
  const base::i18n::LanguageTag locale =
      features->application_locale_storage()->GetTag();
  return locale == base::i18n::GetKnownLanguageTag("en-US") ||
         locale == base::i18n::GetKnownLanguageTag("en-GB");
}

bool IsScaledActionChipsFeatureEnabled(const base::Feature& feature) {
  // Allow explicit Finch, command-line, or chrome://flags overrides (enable or
  // disable) to take precedence over the default locale gate so rest-of-world
  // experiments and killswitches work as expected.
  if (std::optional<bool> overridden =
          base::FeatureList::GetStateIfOverridden(feature);
      overridden.has_value()) {
    return *overridden;
  }
  return IsScaledActionChipsDefaultLocale() &&
         base::FeatureList::IsEnabled(feature);
}

}  // namespace

bool IsScaledActionChipsEnabled() {
  return IsScaledActionChipsFeatureEnabled(ntp_features::kNtpScaledActionChips);
}

bool IsScaledActionChipsSmallEnabled() {
  return IsScaledActionChipsFeatureEnabled(
      ntp_features::kNtpScaledActionChipsSmall);
}

bool AreActionChipsEligible(Profile* profile) {
  if (!profile || !ntp_realbox::IsNtpRealboxNextEnabled(profile) ||
      !base::FeatureList::IsEnabled(ntp_features::kNtpNextFeatures)) {
    return false;
  }
  if (IsScaledActionChipsEnabled() || IsScaledActionChipsSmallEnabled()) {
    return true;
  }

  const auto* aim_eligibility_service =
      AimEligibilityServiceFactory::GetForProfile(profile);
  if (!aim_eligibility_service || !aim_eligibility_service->IsAimEligible()) {
    return false;
  }

  int num_tools_eligible = 0;
  if (aim_eligibility_service->IsDeepSearchEligible()) {
    num_tools_eligible++;
  }
  if (aim_eligibility_service->IsCreateImagesEligible()) {
    num_tools_eligible++;
    if (base::FeatureList::IsEnabled(ntp_features::kNtpStarterChip)) {
      num_tools_eligible++;
    }
  }
  if (base::FeatureList::IsEnabled(ntp_features::kNtpNextCanvasChip) &&
      aim_eligibility_service->IsCanvasEligible()) {
    num_tools_eligible++;
  }
  return num_tools_eligible >= 2;
}

}  // namespace action_chips
