// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_HOST_GLIC_WEB_CONTENTS_WARMING_POOL_H_
#define CHROME_BROWSER_GLIC_HOST_GLIC_WEB_CONTENTS_WARMING_POOL_H_

#include <memory>

#include "base/feature.h"
#include "base/memory/post_delayed_memory_reduction_task.h"
#include "base/memory/raw_ptr.h"
#include "base/memory_coordinator/memory_consumer.h"
#include "base/memory_coordinator/memory_limit.h"
#include "base/memory_coordinator/utils.h"
#include "base/metrics/field_trial_params.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/glic/glic_warming_checks.h"
#include "chrome/browser/glic/host/glic_warming_scheduler.h"
#include "chrome/browser/profiles/profile_observer.h"
#include "components/performance_manager/public/decorators/page_live_state_decorator.h"
#include "components/prefs/pref_change_registrar.h"

class Profile;
namespace content {
class WebContents;
}

namespace glic {

BASE_DECLARE_FEATURE(kGlicReloadWebContentsAfterExpiry);
BASE_DECLARE_FEATURE(kGlicLimitMemoryPressureRecovery);
extern const base::FeatureParam<int> kGlicMaxMemoryPressureRecoveries;

class GlicEnabling;
class GlicWebContentsManager;

// A pool for pre-warming Glic WebContents.
// This is used to reduce the perceived latency when opening the Glic UI by
// creating a WebContents in the background before it's actually needed.
class GlicWebContentsWarmingPool : public ProfileObserver {
 public:
  // LINT.IfChange(GlicContainerCreationReason)
  enum class ContainerCreationReason {
    kInitialColdWarming = 0,      // Preloaded after cold start.
    kUserTriggeredColdStart = 1,  // Created immediately during TakeContainer()
                                  // because the pool was empty
    kRefill = 2,  // Created to refill the pool after TakeContainer()
    kReloadAfterExpiry =
        3,  // Created to reload the pool after the previous container expired
    kNudge = 4,                   // Preloaded when a contextual nudge is shown.
    kIph = 5,                     // Preloaded when Gemini IPH is shown.
    kMemoryPressureRecovery = 6,  // Preloaded when memory pressure subsides.
    kSelectionOverlay = 7,        // Preloaded when selection overlay is shown.
    kGeminiWeb = 8,               // Preloaded when Gemini Web is opened.
    kMaxValue = kGeminiWeb,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/glic/enums.xml:GlicContainerCreationReason)

  explicit GlicWebContentsWarmingPool(Profile* profile, GlicEnabling* enabling);
  ~GlicWebContentsWarmingPool() override;

  // Retrieves a warmed GlicWebContentsManager from the pool. If no warmed
  // container is available, one will be created and then returned. A new
  // container is then preloaded in the background to replace the taken one.
  std::unique_ptr<GlicWebContentsManager> TakeContainer();
  // Checks resource constraints (e.g., memory pressure) and initiates
  // pre-warming if allowed. Returns true if pre-warming proceeded, or false
  // otherwise.
  bool MaybeStartWarming(GlicWarmingTrigger trigger);

  // Shuts down the warming pool, destroying any warmed container instance and
  // stopping all timers.
  void Shutdown();

  // Handles memory limit updates and memory release requests by clearing or
  // suspending pre-warming while the system remains under critical pressure.
  void OnUpdateMemoryLimit(base::MemoryLimit memory_limit);
  void OnReleaseMemory();

  // LINT.IfChange(GlicWarmingPoolStatus)
  enum class WarmingPoolStatus {
    kHit = 0,
    kCold = 1,
    kExpired = 2,
    kCrashed = 3,
    kMemoryPressure = 4,
    kPendingBackfill = 5,
    kLoadError = 6,
    kMemoryPressureRecoveryLimitReached = 7,
    kMaxValue = kMemoryPressureRecoveryLimitReached,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/glic/enums.xml:GlicWarmingPoolStatus)

  // LINT.IfChange(GlicReloadAfterExpiryStatus)
  enum class ReloadAfterExpiryStatus {
    kReloaded = 0,
    kNotReloadedFeatureDisabled = 1,
    kNotReloadedLimitReached = 2,
    kMaxValue = kNotReloadedLimitReached,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/glic/enums.xml:GlicReloadAfterExpiryStatus)

  // LINT.IfChange(GlicMemoryPressureRecoveryStatus)
  enum class MemoryPressureRecoveryStatus {
    kRecovered = 0,
    kNotRecoveredLimitReached = 1,
    kMaxValue = kNotRecoveredLimitReached,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/glic/enums.xml:GlicMemoryPressureRecoveryStatus)

  // LINT.IfChange(GlicWarmedContainerFate)
  enum class WarmedContainerFate {
    kUsed = 0,
    kExpired = 1,
    kDeletedOnChromeClosed = 2,
    kCrashed = 3,
    kDeletedOnMemoryPressure = 4,
    kLoadError = 5,
    kMaxValue = kLoadError,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/glic/enums.xml:GlicWarmedContainerFate)

  bool HasWarmedContainerForTesting() const;
  base::OneShotTimer& GetDelayTimerForTesting() {
    return backfill_scheduler_.GetTimerForTesting();
  }
  GlicWarmingScheduler& GetBackfillSchedulerForTesting() {
    return backfill_scheduler_;
  }
  bool IsExpiryTimerRunningForTesting() const {
    return expiry_timer_.IsRunning();
  }
  GlicWebContentsManager* GetWarmedContainerForTesting() const;
  content::WebContents* GetWarmedWebContents() const;

 protected:
  // Provides derived classes access to the profile when overriding
  // CreateContainer().
  Profile* profile() const { return profile_; }

 private:
  class Metrics;

  enum class ClearReason {
    kShutdown,
    kMemoryPressure,
    kExpired,
    kCrashed,
    kLoadError,
  };

  // Clears the current warmed container instance and stops any pending or
  // expiry timers.
  void Clear(ClearReason reason);
  // Destroys `warmed_container_` before releasing `warmed_preloaded_token_` so
  // the PageNode tears down first without a spurious rank update.
  void ResetWarmedContainer();

  // Virtual for testing.
  virtual std::unique_ptr<GlicWebContentsManager> CreateContainer();

  void OnContainerExpired();
  // Discards the warmed container immediately if it fails to load or crashes.
  void OnWarmedContainerError();
  void DiscardFailedContainer();
  // Unconditionally ensures that a GlicWebContentsManager is preloaded. If the
  // existing one is crashed or failed, it will be replaced.
  void EnsurePreload(ContainerCreationReason reason);
  // Starts a timer or PM scenario observer to preload a WebContents after a
  // delay or when idle.
  void EnsurePreloadDelayed(ContainerCreationReason reason);

  // Returns true if currently under critical memory pressure.
  bool IsUnderMemoryPressure() const;

  // Returns true if the pool is allowed to preload a new container after
  // memory pressure subsides.
  bool CanRecoverFromMemoryPressure() const;

  // ProfileObserver:
  void OnProfileWillBeDestroyed(Profile* profile) override;

  void OnGuestUrlQueryParamsChanged();

  raw_ptr<Profile> profile_;
  raw_ptr<GlicEnabling> enabling_;
  base::ScopedObservation<Profile, ProfileObserver> profile_observation_{this};
  PrefChangeRegistrar pref_change_registrar_;
  // Declared before `warmed_container_` so natural reverse destruction tears
  // down the WebContents before releasing the token (avoiding a spurious
  // priority bump during destruction).
  std::unique_ptr<performance_manager::PageLiveStateDecorator::ScopedPreloaded>
      warmed_preloaded_token_;
  std::unique_ptr<GlicWebContentsManager> warmed_container_;

  // Scheduler for delayed backfill warming.
  GlicWarmingScheduler backfill_scheduler_;
  // Timer for resource cleanup.
  base::OneShotDelayedBackgroundTimer expiry_timer_;
  std::unique_ptr<Metrics> metrics_;
  // Number of times the standby container has been reloaded after expiring.
  int reload_count_ = 0;
  // Number of times the standby container has been recreated after critical
  // memory pressure.
  int memory_pressure_recovery_count_ = 0;
  base::MemoryLimit memory_limit_ = base::MemoryLimit::Default();
  base::TimeDelta expiry_delay_ = base::Hours(23);

  // Tracks whether warming is enabled for this session and the pool should
  // maintain a warmed container. Set to true when initial warming starts or
  // when a container is consumed. Set to false when the pool is shut down,
  // when a container expires without reloading, or if the memory pressure
  // recovery limit is reached. Note: the initial act of clearing the container
  // due to memory pressure does not set this to false; it only becomes false
  // if the recovery attempt is blocked by the limit.
  //
  // When memory pressure drops below CRITICAL, this flag ensures the pool only
  // refills if it was previously active.
  bool should_warm_when_memory_allows_ = false;

  base::WeakPtrFactory<GlicWebContentsWarmingPool> weak_ptr_factory_{this};
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_HOST_GLIC_WEB_CONTENTS_WARMING_POOL_H_
