// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/personal_context/first_run/personal_context_first_run_service_impl.h"

#include <utility>

#include "base/functional/bind.h"
#include "components/personal_context/core/personal_context_features.h"
#include "components/personal_context/core/personal_context_prefs.h"
#include "components/prefs/pref_service.h"

namespace personal_context {

namespace {

void ResetNoticePrefs(PrefService* pref_service) {
  if (!pref_service) {
    return;
  }
  pref_service->ClearPref(
      prefs::kPersonalContextAmbientAutofillNoticeShouldBeShown);
  pref_service->ClearPref(
      prefs::kPersonalContextAmbientAutofillNoticeImpressionCount);
  pref_service->ClearPref(
      prefs::kPersonalContextInAutofillSettingsToggleStatus);
}

}  // namespace

PersonalContextFirstRunServiceImpl::PersonalContextFirstRunServiceImpl(
    PersonalContextEligibilityService* eligibility_service,
    PrefService* pref_service,
    signin::IdentityManager* identity_manager)
    : eligibility_service_(eligibility_service),
      pref_service_(pref_service),
      identity_manager_(identity_manager) {
  if (identity_manager_) {
    identity_manager_observation_.Observe(identity_manager_);
  }
}

PersonalContextFirstRunServiceImpl::~PersonalContextFirstRunServiceImpl() =
    default;

void PersonalContextFirstRunServiceImpl::OnPrimaryAccountChanged(
    const signin::PrimaryAccountChangeEvent& event_details) {
  if (event_details.GetEventTypeFor(signin::ConsentLevel::kSignin) ==
      signin::PrimaryAccountChangeEvent::Type::kCleared) {
    ResetNoticePrefs(pref_service_);
  }
}

}  // namespace personal_context
