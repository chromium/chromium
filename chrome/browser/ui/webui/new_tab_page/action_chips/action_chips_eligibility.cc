// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/new_tab_page/action_chips/action_chips_eligibility.h"

#include "base/feature_list.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/new_tab_page/composebox/variations/composebox_fieldtrial.h"
#include "components/omnibox/browser/aim_eligibility_service.h"
#include "components/search/ntp_features.h"

namespace action_chips {

bool AreActionChipsEligible(Profile* profile) {
  if (!profile || !ntp_realbox::IsNtpRealboxNextEnabled(profile) ||
      !base::FeatureList::IsEnabled(ntp_features::kNtpNextFeatures)) {
    return false;
  }
  if (base::FeatureList::IsEnabled(ntp_features::kNtpScaledActionChips) ||
      base::FeatureList::IsEnabled(ntp_features::kNtpScaledActionChipsSmall)) {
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
