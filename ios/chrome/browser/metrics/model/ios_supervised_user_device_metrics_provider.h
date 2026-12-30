// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_METRICS_MODEL_IOS_SUPERVISED_USER_DEVICE_METRICS_PROVIDER_H_
#define IOS_CHROME_BROWSER_METRICS_MODEL_IOS_SUPERVISED_USER_DEVICE_METRICS_PROVIDER_H_

#import "components/metrics/metrics_provider.h"

namespace metrics {
class ChromeUserMetricsExtension;
}  // namespace metrics

// Emits client-global device supervision state on each current-session UMA log
// close on iOS in `ProvideCurrentSessionData()`.
class IOSSupervisedUserDeviceMetricsProvider : public metrics::MetricsProvider {
 public:
  IOSSupervisedUserDeviceMetricsProvider();
  IOSSupervisedUserDeviceMetricsProvider(
      const IOSSupervisedUserDeviceMetricsProvider&) = delete;
  IOSSupervisedUserDeviceMetricsProvider& operator=(
      const IOSSupervisedUserDeviceMetricsProvider&) = delete;
  ~IOSSupervisedUserDeviceMetricsProvider() override;

  // metrics::MetricsProvider:
  void ProvideCurrentSessionData(
      metrics::ChromeUserMetricsExtension* uma_proto) override;
};

#endif  // IOS_CHROME_BROWSER_METRICS_MODEL_IOS_SUPERVISED_USER_DEVICE_METRICS_PROVIDER_H_
