// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_HOST_GLIC_NETWORK_WARMER_H_
#define CHROME_BROWSER_GLIC_HOST_GLIC_NETWORK_WARMER_H_

#include <cstddef>
#include <memory>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/glic/host/glic_warming_scheduler.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"

class GURL;
class Profile;

namespace glic {

class GlicNetworkWarmer;

// Outcome of a single GlicNetworkWarmer warmup attempt.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(GlicNetworkWarmupResult)
enum class GlicNetworkWarmupResult {
  kSuccess = 0,
  kEntryFetchFailed = 1,
  kEntryRedirectedCrossOrigin = 2,
  kNoSubresourcesFound = 3,
  kAllSubresourcesFailed = 4,
  kMaxValue = kAllSubresourcesFailed,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/glic/enums.xml:GlicNetworkWarmupResult)

// Coordinates startup, periodic, and signal-driven network-only resource
// warming for a profile under PrivilegedWebContents (GlicNoWebview), without
// creating a renderer process.
class GlicNetworkWarmupController {
 public:
  // Upper bound on the number of subresources warmed from a single entry
  // response's Link headers.
  static constexpr size_t kMaxSubresourcesToWarm = 32;

  // Maximum number of subresource requests kept in flight simultaneously.
  // Browser-initiated URLLoaderFactories bypass ResourceScheduler's renderer
  // delayable-request caps, so we throttle concurrency explicitly here.
  static constexpr size_t kMaxConcurrentSubresources = 4;

  // Lower bound on the configured warmup interval so misconfigured non-positive
  // feature parameters cannot spin the periodic timer.
  static constexpr base::TimeDelta kMinWarmupInterval = base::Minutes(5);

  struct WarmupMetrics {
    bool success = false;
    size_t subresources_warmed = 0;
    size_t dictionaries_warmed = 0;
    size_t total_bytes_fetched = 0;
  };

  explicit GlicNetworkWarmupController(Profile* profile);
  ~GlicNetworkWarmupController();

  GlicNetworkWarmupController(const GlicNetworkWarmupController&) = delete;
  GlicNetworkWarmupController& operator=(const GlicNetworkWarmupController&) =
      delete;

  // Schedules the initial startup warmup.
  void ScheduleStartupWarmup();

  // Attempts to start network warming now if eligible and due, or schedules a
  // future retry / network-change observer as appropriate.
  void MaybeStartWarmup();

  // Returns true if current network conditions permit warming.
  bool IsNetworkSuitableForWarming() const;

  // Returns true if the profile and current network conditions are eligible and
  // at least `params_.interval` has elapsed since the last successful warmup.
  bool ShouldWarm() const;

  // Returns the time remaining until the next scheduled warmup.
  base::TimeDelta GetDelayUntilNextWarmup() const;

  void WarmUrlForTesting(const GURL& entry_url,
                         base::OnceCallback<void(WarmupMetrics)> callback);

  bool HasConnectionObserverForTesting() const {
    return connection_observer_ != nullptr;
  }

 private:
  class ConnectionObserver;

  bool IsProfileEligible() const;

  raw_ptr<Profile> profile_;
  const GlicNetworkWarmupFeatureParams params_;
  GlicWarmingScheduler startup_scheduler_;
  base::OneShotTimer periodic_timer_;
  std::unique_ptr<ConnectionObserver> connection_observer_;
  std::unique_ptr<GlicNetworkWarmer> active_warmer_;
  base::TimeTicks last_failed_attempt_time_;

  base::WeakPtrFactory<GlicNetworkWarmupController> weak_ptr_factory_{this};
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_HOST_GLIC_NETWORK_WARMER_H_
