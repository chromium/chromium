// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_METRICS_SUPERVISED_USER_DEVICE_METRICS_PROVIDER_H_
#define CHROME_BROWSER_METRICS_SUPERVISED_USER_DEVICE_METRICS_PROVIDER_H_

#include "components/metrics/metrics_provider.h"

namespace metrics {
class ChromeUserMetricsExtension;
}  // namespace metrics

// Emits client-global device supervision state on each current-session UMA log
// close in `ProvideCurrentSessionData()`.
class SupervisedUserDeviceMetricsProvider : public metrics::MetricsProvider {
 public:
  SupervisedUserDeviceMetricsProvider();
  SupervisedUserDeviceMetricsProvider(
      const SupervisedUserDeviceMetricsProvider&) = delete;
  SupervisedUserDeviceMetricsProvider& operator=(
      const SupervisedUserDeviceMetricsProvider&) = delete;
  ~SupervisedUserDeviceMetricsProvider() override;

  // metrics::MetricsProvider:
  void ProvideCurrentSessionData(
      metrics::ChromeUserMetricsExtension* uma_proto) override;
};

#endif  // CHROME_BROWSER_METRICS_SUPERVISED_USER_DEVICE_METRICS_PROVIDER_H_
