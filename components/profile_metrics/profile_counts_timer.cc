// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/profile_metrics/profile_counts_timer.h"

#include <memory>
#include <utility>

#include "base/functional/callback.h"
#include "base/time/time.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/signin/public/base/persistent_repeating_timer.h"

namespace profile_metrics {

void RegisterProfileCountsTimerPrefs(PrefRegistrySimple* registry) {
  registry->RegisterTimePref(kProfileCountLastUpdatePref, base::Time());
}

std::unique_ptr<signin::PersistentRepeatingTimer> CreateProfileCountsTimer(
    PrefService* local_state,
    base::RepeatingClosure record_profile_counts) {
  // Minimal delay between two records of the profile counts metrics.
  static constexpr base::TimeDelta kProfileCountsRecordDelay = base::Hours(24);
  return std::make_unique<signin::PersistentRepeatingTimer>(
      local_state, kProfileCountLastUpdatePref, kProfileCountsRecordDelay,
      std::move(record_profile_counts));
}

}  // namespace profile_metrics
