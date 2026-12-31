// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_METRICS_MODEL_IOS_SUPERVISED_USER_SESSION_METRICS_PROVIDER_H_
#define IOS_CHROME_BROWSER_METRICS_MODEL_IOS_SUPERVISED_USER_SESSION_METRICS_PROVIDER_H_

#include "base/containers/flat_set.h"
#include "base/files/file_path.h"
#include "components/metrics/metrics_provider.h"

namespace metrics {
class ChromeUserMetricsExtension;
}  // namespace metrics

// Emits session-level account and device supervision histograms for active UMA
// logs on iOS. Account supervision emits on log open and retries remaining
// loaded profiles (newly loaded or late-resolving) on log close without double
// emitting; device supervision emits once on log close.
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
  void OnDidCreateMetricsLog() override;
  void ProvideCurrentSessionData(
      metrics::ChromeUserMetricsExtension* uma_proto) override;

 private:
  void EmitAccountSupervisionHistograms();

  base::flat_set<base::FilePath> emitted_profile_paths_;
};

#endif  // IOS_CHROME_BROWSER_METRICS_MODEL_IOS_SUPERVISED_USER_SESSION_METRICS_PROVIDER_H_
