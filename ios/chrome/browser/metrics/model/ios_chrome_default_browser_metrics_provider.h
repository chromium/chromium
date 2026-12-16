// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_METRICS_MODEL_IOS_CHROME_DEFAULT_BROWSER_METRICS_PROVIDER_H_
#define IOS_CHROME_BROWSER_METRICS_MODEL_IOS_CHROME_DEFAULT_BROWSER_METRICS_PROVIDER_H_

#include <memory>

#include "components/metrics/metrics_log_uploader.h"
#include "components/metrics/metrics_provider.h"

// IOSChromeStabilityMetricsProvider records iOS default-browser related
// metrics.
class IOSChromeDefaultBrowserMetricsProvider : public metrics::MetricsProvider {
 public:
  explicit IOSChromeDefaultBrowserMetricsProvider(
      metrics::MetricsLogUploader::MetricServiceType metrics_service_type);

  IOSChromeDefaultBrowserMetricsProvider(
      const IOSChromeDefaultBrowserMetricsProvider&) = delete;
  IOSChromeDefaultBrowserMetricsProvider& operator=(
      const IOSChromeDefaultBrowserMetricsProvider&) = delete;

  ~IOSChromeDefaultBrowserMetricsProvider() override;

  // metrics::MetricsProvider:
  void OnDidCreateMetricsLog() override;
  void ProvideCurrentSessionData(
      metrics::ChromeUserMetricsExtension* uma_proto) override;

 private:
  class SwitcherInfoCache;

  // Records Default Browser UMA histograms for the current metrics log.
  void RecordUmaHistograms();

  // The type of the metrics service for which to emit the user demographics
  // status histogram (e.g., UMA).
  const metrics::MetricsLogUploader::MetricServiceType metrics_service_type_;

  // Session-scoped cache for `SwitcherInfo` signal lookups.
  std::unique_ptr<SwitcherInfoCache> switcher_info_cache_;
};

#endif  // IOS_CHROME_BROWSER_METRICS_MODEL_IOS_CHROME_DEFAULT_BROWSER_METRICS_PROVIDER_H_
