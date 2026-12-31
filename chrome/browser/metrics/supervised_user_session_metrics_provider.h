// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_METRICS_SUPERVISED_USER_SESSION_METRICS_PROVIDER_H_
#define CHROME_BROWSER_METRICS_SUPERVISED_USER_SESSION_METRICS_PROVIDER_H_

#include "base/containers/flat_set.h"
#include "base/files/file_path.h"
#include "components/metrics/metrics_provider.h"

namespace metrics {
class ChromeUserMetricsExtension;
}  // namespace metrics

// Emits session-level account and device supervision histograms for active UMA
// logs. Account supervision emits on log open and retries remaining eligible
// profiles (newly opened or late-resolving) on log close without double
// emitting; device supervision emits once on log close.
class SupervisedUserSessionMetricsProvider : public metrics::MetricsProvider {
 public:
  SupervisedUserSessionMetricsProvider();
  SupervisedUserSessionMetricsProvider(
      const SupervisedUserSessionMetricsProvider&) = delete;
  SupervisedUserSessionMetricsProvider& operator=(
      const SupervisedUserSessionMetricsProvider&) = delete;
  ~SupervisedUserSessionMetricsProvider() override;

  // metrics::MetricsProvider:
  void OnDidCreateMetricsLog() override;
  void ProvideCurrentSessionData(
      metrics::ChromeUserMetricsExtension* uma_proto) override;

 private:
  void EmitAccountSupervisionHistograms();

  base::flat_set<base::FilePath> emitted_profile_paths_;
};

#endif  // CHROME_BROWSER_METRICS_SUPERVISED_USER_SESSION_METRICS_PROVIDER_H_
