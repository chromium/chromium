// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PROFILE_METRICS_PROFILE_COUNTS_TIMER_H_
#define COMPONENTS_PROFILE_METRICS_PROFILE_COUNTS_TIMER_H_

#include <memory>

#include "base/functional/callback_forward.h"

class PrefRegistrySimple;
class PrefService;

namespace signin {
class PersistentRepeatingTimer;
}  // namespace signin

namespace profile_metrics {

// Local state pref storing the last time the profile counts metrics were
// recorded.
inline constexpr char kProfileCountLastUpdatePref[] =
    "profile.profile_counts_reported";

// Registers the local state pref used by `CreateProfileCountsTimer()`.
// `registry` must be non-null.
void RegisterProfileCountsTimerPrefs(PrefRegistrySimple* registry);

// Returns a timer that runs `record_profile_counts` at most once every 24
// hours, across restarts. Once started, it runs it immediately if it last ran
// at least 24 hours ago (according to `local_state`), and otherwise 24 hours
// after it last ran. Then, it runs it again 24 hours after each run.
// `local_state` must be non-null and outlive the returned timer.
std::unique_ptr<signin::PersistentRepeatingTimer> CreateProfileCountsTimer(
    PrefService* local_state,
    base::RepeatingClosure record_profile_counts);

}  // namespace profile_metrics

#endif  // COMPONENTS_PROFILE_METRICS_PROFILE_COUNTS_TIMER_H_
