// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/metrics/install_date_provider.h"

#include <cstdint>

#include "base/time/time.h"
#include "components/metrics/metrics_pref_names.h"
#include "components/prefs/pref_service.h"

namespace metrics {

namespace {

int64_t ReadInstallDate(PrefService* local_state) {
  return local_state->GetInt64(prefs::kInstallDate);
}

// Rounds a timestamp measured in seconds since epoch down to the given
// granularity in seconds.
int64_t RoundSecondsToGranularity(int64_t time_in_seconds,
                                  int64_t granularity_seconds) {
  return time_in_seconds - (time_in_seconds % granularity_seconds);
}

}  // namespace

InstallDateProvider::InstallDateProvider(PrefService* local_state,
                                         Granularity granularity)
    : local_state_(local_state), granularity_(granularity) {}

void InstallDateProvider::ProvideSystemProfileMetrics(
    SystemProfileProto* system_profile_proto) {
  const int64_t install_date = ReadInstallDate(local_state_);
  // Negative timestamps are invalid (pre-1970) and C++ `%` truncates toward
  // zero instead of flooring, so omit them rather than recording bogus values.
  if (install_date < 0) {
    return;
  }

  int64_t granularity_seconds = 0;
  switch (granularity_) {
    case Granularity::kHour:
      granularity_seconds = base::Hours(1).InSeconds();
      break;
    case Granularity::kDay:
      granularity_seconds = base::Days(1).InSeconds();
      break;
  }
  system_profile_proto->set_install_date(
      RoundSecondsToGranularity(install_date, granularity_seconds));
}

}  // namespace metrics
