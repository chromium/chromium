// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_HOST_GLIC_NETWORK_WARMER_H_
#define CHROME_BROWSER_GLIC_HOST_GLIC_NETWORK_WARMER_H_

#include <cstddef>
#include <memory>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "chrome/browser/glic/host/glic_network_warmup_scheduler.h"
#include "chrome/browser/glic/host/glic_warming_scheduler.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"

class GURL;
class Profile;

namespace network {
class SharedURLLoaderFactory;
}  // namespace network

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

  using SchedulerFactory =
      base::RepeatingCallback<std::unique_ptr<GlicNetworkWarmupScheduler>(
          bool allow_cellular,
          base::RepeatingCallback<void(base::OnceClosure)> on_run,
          base::RepeatingClosure on_cancel)>;

  explicit GlicNetworkWarmupController(Profile* profile);
  GlicNetworkWarmupController(Profile* profile,
                              SchedulerFactory scheduler_factory);
  ~GlicNetworkWarmupController();

  GlicNetworkWarmupController(const GlicNetworkWarmupController&) = delete;
  GlicNetworkWarmupController& operator=(const GlicNetworkWarmupController&) =
      delete;

  // Schedules the initial startup warmup when enabled.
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

  // Returns the underlying delayed warmup scheduler.
  GlicNetworkWarmupScheduler* scheduler() { return scheduler_.get(); }

  void WarmUrlForTesting(const GURL& entry_url,
                         base::OnceCallback<void(WarmupMetrics)> callback);

  void SetURLLoaderFactoryForTesting(
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory);

  bool HasConnectionObserverForTesting() const {
    return connection_observer_ != nullptr;
  }

  bool HasActiveWarmerForTesting() const { return active_warmer_ != nullptr; }

 private:
  class ConnectionObserver;

  bool IsProfileEligible() const;
  void RunScheduledWarmup(base::OnceClosure on_finished);
  void CancelActiveWarmup();

  raw_ptr<Profile> profile_;
  const GlicNetworkWarmupFeatureParams params_;
  GlicWarmingScheduler startup_scheduler_;
  std::unique_ptr<GlicNetworkWarmupScheduler> scheduler_;
  std::unique_ptr<ConnectionObserver> connection_observer_;
  std::unique_ptr<GlicNetworkWarmer> active_warmer_;
  base::TimeTicks last_failed_attempt_time_;
  base::OnceClosure warmup_finished_callback_;
  scoped_refptr<network::SharedURLLoaderFactory>
      url_loader_factory_for_testing_;

  base::WeakPtrFactory<GlicNetworkWarmupController> weak_ptr_factory_{this};
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_HOST_GLIC_NETWORK_WARMER_H_
