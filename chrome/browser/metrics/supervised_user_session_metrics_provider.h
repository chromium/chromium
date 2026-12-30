// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_METRICS_SUPERVISED_USER_SESSION_METRICS_PROVIDER_H_
#define CHROME_BROWSER_METRICS_SUPERVISED_USER_SESSION_METRICS_PROVIDER_H_

#include "components/metrics/metrics_provider.h"

// Emits session-level account supervision histograms for active UMA logs in
// `ProvideHistograms()`, retrying on log close if no eligible profile could
// emit when the log opened.
class SupervisedUserSessionMetricsProvider : public metrics::MetricsProvider {
 public:
  SupervisedUserSessionMetricsProvider();
  SupervisedUserSessionMetricsProvider(
      const SupervisedUserSessionMetricsProvider&) = delete;
  SupervisedUserSessionMetricsProvider& operator=(
      const SupervisedUserSessionMetricsProvider&) = delete;
  ~SupervisedUserSessionMetricsProvider() override;

  // metrics::MetricsProvider:
  bool ProvideHistograms() override;
};

#endif  // CHROME_BROWSER_METRICS_SUPERVISED_USER_SESSION_METRICS_PROVIDER_H_
