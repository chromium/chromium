// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/metrics/birth_year_offset_state.h"

#include "base/check_deref.h"
#include "base/rand_util.h"
#include "components/metrics/metrics_pref_names.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"

namespace metrics {

BirthYearOffsetState::BirthYearOffsetState(PrefService* local_state,
                                           bool enabled)
    : local_state_(CHECK_DEREF(local_state)), enabled_(enabled) {}

BirthYearOffsetState::~BirthYearOffsetState() = default;

// static
void BirthYearOffsetState::RegisterPrefs(PrefRegistrySimple* registry) {
  registry->RegisterIntegerPref(prefs::kMetricsUserDemographicsBirthYearOffset,
                                kUnsetValue);
}

bool BirthYearOffsetState::EnsureOffset() {
  if (!enabled_ ||
      local_state_->GetInteger(
          prefs::kMetricsUserDemographicsBirthYearOffset) != kUnsetValue) {
    return false;
  }
  local_state_->SetInteger(prefs::kMetricsUserDemographicsBirthYearOffset,
                           base::RandIntInclusive(-kRange, kRange));
  return true;
}

bool BirthYearOffsetState::OnClientIdBackupRecovered() {
  if (!enabled_) {
    return false;
  }
  local_state_->SetInteger(prefs::kMetricsUserDemographicsBirthYearOffset,
                           kUnavailableValue);
  return true;
}

bool BirthYearOffsetState::OnNewClientIdCreated(bool clear_suppression) {
  if (!enabled_) {
    return false;
  }
  if (clear_suppression &&
      local_state_->GetInteger(
          prefs::kMetricsUserDemographicsBirthYearOffset) ==
          kUnavailableValue) {
    local_state_->ClearPref(prefs::kMetricsUserDemographicsBirthYearOffset);
  }
  return EnsureOffset();
}

void BirthYearOffsetState::OnMetricsIdsReset(bool had_prior_client_id) {
  if (enabled_ && had_prior_client_id &&
      local_state_->GetInteger(
          prefs::kMetricsUserDemographicsBirthYearOffset) == kUnsetValue) {
    local_state_->SetInteger(prefs::kMetricsUserDemographicsBirthYearOffset,
                             kUnavailableValue);
  }
}

}  // namespace metrics
