// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_METRICS_INSTALL_DATE_PROVIDER_H_
#define COMPONENTS_METRICS_INSTALL_DATE_PROVIDER_H_

#include "base/memory/raw_ptr.h"
#include "components/metrics/early_safe_metrics_provider.h"
#include "third_party/metrics_proto/system_profile.pb.h"

class PrefService;

// NOTE: This Provider is unfortunately entwined with the MetricsStateManager.
// The MetricsStateManager actually controls the state of the pref which keeps
// track of the install state, and also will set it.
// Since the MetricsStateManager does quite a bit of other work, and it is
// complex to disentangle, this provider is available if we just want the
// install_date to be set (currently for UKM and early UMA startup profiles).
// This means this Provider is *NOT* used by the regular UMA `MetricsService`.
// In the longer term, we should refactor MetricsStateManager such that
// the parts that are eligible for UKM can be reused.
namespace metrics {

// Provides the install date.
class InstallDateProvider : public EarlySafeMetricsProvider {
 public:
  // Granularity to round the install date down to before recording it in
  // `SystemProfileProto`.
  enum class Granularity {
    // Round down to the start of the UTC hour.
    kHour,
    // Round down to the start of the UTC day.
    kDay,
  };

  InstallDateProvider(PrefService* local_state, Granularity granularity);

  InstallDateProvider(const InstallDateProvider&) = delete;
  InstallDateProvider& operator=(const InstallDateProvider&) = delete;

  ~InstallDateProvider() override = default;

  // MetricsProvider:
  void ProvideSystemProfileMetrics(
      SystemProfileProto* system_profile_proto) override;

 private:
  raw_ptr<PrefService> local_state_;
  Granularity granularity_;
};

}  // namespace metrics

#endif  // COMPONENTS_METRICS_INSTALL_DATE_PROVIDER_H_
