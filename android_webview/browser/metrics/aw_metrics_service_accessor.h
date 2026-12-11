// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef ANDROID_WEBVIEW_BROWSER_METRICS_AW_METRICS_SERVICE_ACCESSOR_H_
#define ANDROID_WEBVIEW_BROWSER_METRICS_AW_METRICS_SERVICE_ACCESSOR_H_

#include <optional>
#include <vector>

#include "components/metrics/metrics_service.h"
#include "components/metrics/metrics_service_accessor.h"
#include "components/variations/synthetic_trial_registry.h"

namespace android_webview {

// This class limits and documents access to metrics service helper methods.
// Since these methods are private, each user has to be explicitly declared
// as a 'friend' below.
class AwMetricsServiceAccessor : public metrics::MetricsServiceAccessor {
 private:
  friend class AwBrowserMainParts;
  friend class AwMetricsServiceClient;
  friend class AwSettings;
  friend class AwPrefetchManager;
  friend class AwMetricsTestBase;
  friend class AwMetricsServiceAccessorTest;

  // Registers or clears the Prefetch-controlled external experiment ID using
  // `kNextLog` annotation mode. Avoids overwriting shared studies via
  // `kDoNotOverrideExistingIds` and explicitly avoids unregistering any
  // pre-startup Synthetic Trials API ID. Must be called from the UI thread
  // because `AwMetricsServiceClient::GetInstance()` is bound to the UI thread.
  static void RegisterPrefetchExternalExperiment(
      std::optional<int> experiment_id);

  // Registers externally controlled pre-startup experiment IDs additively for
  // the rest of the session using `kCurrentLog` annotation mode, gated by
  // `kWebViewSyntheticTrialsApi` and its `apply_at_startup` param. Tracks
  // registered IDs so Prefetch updates never unregister them. Must be called
  // from the UI thread.
  static void RegisterPreStartupExternalExperiments(
      const std::vector<int>& experiment_ids);

  static void ClearAllExternalExperimentsForTesting();
};
}  // namespace android_webview

#endif  // ANDROID_WEBVIEW_BROWSER_METRICS_AW_METRICS_SERVICE_ACCESSOR_H_
