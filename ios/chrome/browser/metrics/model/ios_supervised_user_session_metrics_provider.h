// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_METRICS_MODEL_IOS_SUPERVISED_USER_SESSION_METRICS_PROVIDER_H_
#define IOS_CHROME_BROWSER_METRICS_MODEL_IOS_SUPERVISED_USER_SESSION_METRICS_PROVIDER_H_

#include "components/metrics/metrics_provider.h"

// Emits session-level account supervision histograms for active UMA logs on
// iOS in `ProvideHistograms()`, retrying on log close if no loaded profile
// could emit when the log opened.
class IOSSupervisedUserSessionMetricsProvider
    : public metrics::MetricsProvider {
 public:
  IOSSupervisedUserSessionMetricsProvider();
  IOSSupervisedUserSessionMetricsProvider(
      const IOSSupervisedUserSessionMetricsProvider&) = delete;
  IOSSupervisedUserSessionMetricsProvider& operator=(
      const IOSSupervisedUserSessionMetricsProvider&) = delete;
  ~IOSSupervisedUserSessionMetricsProvider() override;

  // metrics::MetricsProvider:
  bool ProvideHistograms() override;
};

#endif  // IOS_CHROME_BROWSER_METRICS_MODEL_IOS_SUPERVISED_USER_SESSION_METRICS_PROVIDER_H_
