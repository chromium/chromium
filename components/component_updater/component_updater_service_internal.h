// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_COMPONENT_UPDATER_COMPONENT_UPDATER_SERVICE_INTERNAL_H_
#define COMPONENTS_COMPONENT_UPDATER_COMPONENT_UPDATER_SERVICE_INTERNAL_H_

#include <stddef.h>
#include <stdint.h>

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/containers/span.h"
#include "base/feature.h"
#include "base/functional/callback_forward.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/field_trial_params.h"
#include "base/sequence_checker.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "build/branding_buildflags.h"
#include "components/component_updater/component_updater_service.h"
#include "components/component_updater/update_scheduler.h"
#include "components/update_client/persisted_data.h"
#include "net/base/network_change_notifier.h"

namespace base {
class SequencedTaskRunner;
}  // namespace base

namespace update_client {
enum class CancelMode;
enum class Error;
}

namespace component_updater {

// Defers scheduled component update checks while a visible or focused page is
// loading.
BASE_DECLARE_FEATURE(kDeferComponentUpdatesDuringPageLoad);

// Interval between checks for page-load completion while a scheduled update
// check is deferred. Values below 100 ms are clamped up to 100 ms.
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta,
                           kDeferComponentUpdatesRetryInterval);

// Maximum duration each scheduled update check may be deferred while a visible
// or focused page stays loading. A value <= 0 disables deferral.
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kDeferComponentUpdatesMaxDuration);

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(MeteredUpdateDeferralReason)
enum class MeteredUpdateDeferralReason {
  kRefusedAtStart = 0,
  kCancelledMidDownload = 1,
  kRefusedAtDownloadGate = 2,
  kMaxValue = kRefusedAtDownloadGate,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/others/enums.xml:ComponentUpdaterMeteredUpdateDeferralReason)

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(MeteredUpdateResolution)
enum class MeteredUpdateResolution {
  kResumedAndSucceeded = 0,
  kResumedAndFailed = 1,
  kCancelledByUnregister = 2,
  kStoppedAtShutdown = 3,
  kMaxValue = kStoppedAtShutdown,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/others/enums.xml:ComponentUpdaterMeteredUpdateResolution)

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(PageLoadDeferralOutcome)
enum class PageLoadDeferralOutcome {
  kResumed = 0,
  kCapReached = 1,
  kCancelled = 2,
  kMaxValue = kCancelled,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/others/enums.xml:ComponentUpdaterPageLoadDeferralOutcome)

class OnDemandUpdater;
class RequiredComponentsController;

class CrxUpdateService
    : public ComponentUpdateService,
      public ComponentUpdateService::Observer,
      public OnDemandUpdater,
      public net::NetworkChangeNotifier::ConnectionCostObserver,
      public net::NetworkChangeNotifier::NetworkChangeObserver {
  using Observer = ComponentUpdateService::Observer;

 public:
  CrxUpdateService(scoped_refptr<Configurator> config,
                   std::unique_ptr<UpdateScheduler> scheduler,
                   scoped_refptr<update_client::UpdateClient> update_client,
                   const std::string& brand,
                   bool update_checks_disabled);

  CrxUpdateService(const CrxUpdateService&) = delete;
  CrxUpdateService& operator=(const CrxUpdateService&) = delete;

  ~CrxUpdateService() override;

  // Overrides for ComponentUpdateService.
  void AddObserver(Observer* observer) override;
  void RemoveObserver(Observer* observer) override;
  bool RegisterComponent(const ComponentRegistration& component) override;
  bool UnregisterComponent(const std::string& id) override;
  std::vector<std::string> GetComponentIDs() const override;
  std::vector<ComponentInfo> GetComponents() const override;
  OnDemandUpdater& GetOnDemandUpdater() override;
  void MaybeThrottle(const std::string& id,
                     base::OnceClosure callback) override;
  bool GetComponentDetails(const std::string& id,
                           CrxUpdateItem* item) const override;
  bool Cancel(const std::string& id, update_client::CancelMode mode) override;
  base::Version GetRegisteredVersion(const std::string& app_id) override;
  base::Version GetMaxPreviousProductVersion(
      const std::string& app_id) override;
#if BUILDFLAG(CHROME_FOR_TESTING)
  void EnsureRequiredComponentsReady(base::TimeDelta timeout) override;
#endif
  void Stop() override;

  // Overrides for Observer.
  void OnEvent(const CrxUpdateItem& item) override;

  // Overrides for OnDemandUpdater.
  void OnDemandUpdate(const std::string& id,
                      Priority priority,
                      Callback callback) override;

  // Overrides for net::NetworkChangeNotifier::ConnectionCostObserver.
  void OnConnectionCostChanged(
      net::NetworkChangeNotifier::ConnectionCost cost) override;

  // Overrides for net::NetworkChangeNotifier::NetworkChangeObserver.
  void OnNetworkChanged(
      net::NetworkChangeNotifier::ConnectionType type) override;

 private:
  void Start();

  void CheckForUpdates();

  // Deletes stale partial downloads when the service is running and no
  // component is updating, then starts a background update of all registered
  // components using `start_time` for completion timing.
  void OnCrxCachePrunedForUpdateCheck(base::TimeTicks start_time);

  // Defers a scheduled `CheckForUpdates()` call while a visible or focused
  // page is loading and `kDeferComponentUpdatesDuringPageLoad` is enabled.
  // Starts the retry timer and returns true when deferred; finishes any active
  // deferral (recording UMA) and returns false when the check should proceed.
  bool MaybeDeferCheckForUpdates();

  // Ends an active scheduled-check deferral, stops its retry timer, and records
  // `outcome` and elapsed wait time. Does nothing when no deferral is active.
  void FinishCheckDeferral(PageLoadDeferralOutcome outcome);

  void OnDemandUpdateInternal(const std::string& id,
                              Priority priority,
                              Callback callback);
  void StartOnDemandUpdate(const std::string& id,
                           Priority priority,
                           Callback callback,
                           std::optional<uint64_t> resume_token = std::nullopt);
  // Starts the on-demand update of `id` using `start_time` for completion
  // timing. If the service is stopped or `id` is no longer registered, posts
  // `Error::UPDATE_CANCELED` or `Error::INVALID_ARGUMENT` to `callback` and
  // unblocks any `MaybeThrottle()` callbacks waiting on `id`.
  void StartOnDemandUpdateAfterPurge(const std::string& id,
                                     Priority priority,
                                     Callback callback,
                                     std::optional<uint64_t> resume_token,
                                     base::TimeTicks start_time);

  // Starts a background update of the still-registered components in `ids`, or
  // all registered components when `ids` is `std::nullopt`, using `start_time`
  // for completion timing.
  void UpdateInBackground(std::optional<std::vector<std::string>> ids,
                          base::TimeTicks start_time,
                          std::optional<uint64_t> resume_token = std::nullopt);
  bool OnDemandUpdateWithCooldown(const std::string& id);

  // Runs and removes all `MaybeThrottle()` callbacks waiting on `id`.
  void RunReadyCallbacks(const std::string& id);

  bool DoUnregisterComponent(const std::string& id);

  // Lazily creates `partial_cache_task_runner_`.
  void EnsurePartialCacheTaskRunner();

  // Returns true if a whole-cache stale cleanup is in progress or any
  // component in `ids` has a pending partial download purge.
  bool HasPendingPartialCacheOps(base::span<const std::string> ids) const;

  // Decrements the pending partial download purge count for `id`.
  void OnPartialPurgeComplete(const std::string& id);

  // Clears `partial_cleanup_in_progress_` and invokes `callback`.
  void OnPartialCleanupComplete(base::OnceClosure callback);

  // Runs `callback` once no whole-cache cleanup and no partial download purges
  // for `ids` (or `components_order_` when `ids` is `std::nullopt`) are
  // pending, or synchronously if none are pending now. Re-checks on barrier
  // completion in case new purges or cleanups were queued while waiting.
  void RunAfterPartialPurges(std::optional<std::vector<std::string>> ids,
                             base::OnceClosure callback);

  CrxComponent ToCrxComponent(const ComponentRegistration& component) const;

  std::optional<ComponentRegistration> GetComponent(
      const std::string& id) const;

  const CrxUpdateItem* GetComponentState(const std::string& id) const;

  void GetCrxComponents(
      const std::vector<std::string>& ids,
      base::OnceCallback<void(const std::vector<std::optional<CrxComponent>>&)>
          callback);
  void OnUpdateComplete(Callback callback,
                        const base::TimeTicks& start_time,
                        update_client::Error error);
  // Completes a background update; `ids` is the subset of resumed deferred
  // component IDs (empty for scheduled checks).
  void OnBackgroundUpdateComplete(std::vector<std::string> ids,
                                  std::optional<uint64_t> resume_token,
                                  base::TimeTicks start_time,
                                  update_client::Error error);
  void OnDemandUpdateComplete(const std::string& id,
                              Priority priority,
                              Callback callback,
                              std::optional<uint64_t> resume_token,
                              base::TimeTicks start_time,
                              update_client::Error error);

  // Handles per-task events for the resumed attempt identified by
  // `resume_token`.
  void OnResumedUpdateEvent(uint64_t resume_token,
                            const CrxUpdateItem& update_item);

  // Cancels the downloads of components that disallow metered updates and
  // defers their updates.
  void CancelMeteredDownloads();

  // Returns the priority of the on-demand update in progress for `id`, or
  // `Priority::BACKGROUND` if there is none.
  Priority GetOnDemandPriority(const std::string& id) const;

  // Defers the update of `id` until the connection is no longer metered. A
  // deferred foreground update stays foreground.
  void DeferUpdate(const std::string& id,
                   Priority priority,
                   MeteredUpdateDeferralReason reason);

  // Removes `id` from `deferred_updates_` or `resumed_deferred_updates_` and
  // records `resolution` if it was tracked in either set.
  void ClearDeferredUpdate(const std::string& id,
                           MeteredUpdateResolution resolution);

  // Removes matching `id`s (with matching `resume_token`) from
  // `resumed_deferred_updates_` and records `kResumedAndFailed` unless `error`
  // is `NONE` or `UPDATE_IN_PROGRESS`.
  void RecordResumedUpdateFailure(base::span<const std::string> ids,
                                  std::optional<uint64_t> resume_token,
                                  update_client::Error error);

  // Resumes the updates recorded in `deferred_updates_`, unless the
  // connection is metered again.
  void ResumeDeferredUpdates();

  // Resumes deferred background updates for `ids` unless the service has
  // stopped while waiting for pending partial download purges.
  void ResumeDeferredBackgroundUpdates(std::vector<std::string> ids,
                                       uint64_t resume_token,
                                       base::TimeTicks start_time);

  SEQUENCE_CHECKER(sequence_checker_);

  scoped_refptr<Configurator> config_;
  std::unique_ptr<UpdateScheduler> scheduler_;
  scoped_refptr<update_client::UpdateClient> update_client_;

  std::string brand_;

  // If true, components are registered but never checked for updates.
  const bool update_checks_disabled_;

  // A collection of every registered component.
  using Components = base::flat_map<std::string, ComponentRegistration>;
  Components components_;

  // Maintains the order in which components have been registered. The position
  // of a component id in this sequence indicates the priority of the component.
  // The sooner the component gets registered, the higher its priority, and
  // the closer this component is to the beginning of the vector.
  std::vector<std::string> components_order_;

  // Contains the components pending unregistration. If a component is not
  // busy installing or updating, it can be unregistered right away. Otherwise,
  // the component will be lazily unregistered after its operations have
  // completed.
  std::vector<std::string> components_pending_unregistration_;

  // Contains the active resource throttles associated with a given component.
  using ResourceThrottleCallbacks =
      std::multimap<std::string, base::OnceClosure>;
  ResourceThrottleCallbacks ready_callbacks_;

  // Contains the state of the component.
  using ComponentStates = std::map<std::string, CrxUpdateItem>;
  ComponentStates component_states_;

  // Contains a map of media types to the component that implements a handler
  // for that media type. Only the most recently-registered component is
  // tracked. May include the IDs of un-registered components.
  std::map<std::string, std::string> component_ids_by_mime_type_;

  // Number of in-flight foreground on-demand updates for each component, used
  // to resume an update deferred by a metered connection at the priority it
  // was requested with.
  base::flat_map<std::string, size_t> foreground_update_counts_;

  // The components whose update was cancelled or refused because the
  // connection is metered, mapped to whether the update should be resumed at
  // foreground priority once the connection is no longer metered.
  base::flat_map<std::string, bool> deferred_updates_;

  // Deferred components whose update resumed and is awaiting a terminal
  // outcome, mapped to the monotonic token of the active resumed attempt;
  // disjoint from `deferred_updates_`.
  base::flat_map<std::string, uint64_t> resumed_deferred_updates_;
  uint64_t next_resumed_update_token_ = 0;

  // Runs `ResumeDeferredUpdates()` after the connection stops being metered.
  base::OneShotTimer resume_deferred_updates_timer_;

  // Start time of the first `Start()` call, used to emit
  // `ComponentUpdater.TimeToFirstCheck` once per session. Null before `Start()`
  // or after the histogram has been recorded.
  base::TimeTicks first_check_start_time_;
  bool first_check_recorded_ = false;

  // Start time of the active page-load deferral for a scheduled
  // `CheckForUpdates()` call. Null when no deferral is active.
  base::TimeTicks deferred_check_start_time_;

  // Retries `CheckForUpdates()` while a visible or focused page is loading.
  base::OneShotTimer defer_update_check_timer_;

  bool is_stopped_ = false;

  // Runs partial download purges and cleanups in order. Null until first use.
  scoped_refptr<base::SequencedTaskRunner> partial_cache_task_runner_;

  // Per-component counts of partial download purges posted to
  // `partial_cache_task_runner_` whose replies haven't run yet.
  base::flat_map<std::string, size_t> pending_partial_purges_;

  // True while a whole-cache stale partial download cleanup is posted to
  // `partial_cache_task_runner_` and its reply hasn't run yet.
  bool partial_cleanup_in_progress_ = false;

#if BUILDFLAG(CHROME_FOR_TESTING)
  std::unique_ptr<RequiredComponentsController> required_components_controller_;
#endif

  base::WeakPtrFactory<CrxUpdateService> weak_ptr_factory_{this};
};

}  // namespace component_updater

#endif  // COMPONENTS_COMPONENT_UPDATER_COMPONENT_UPDATER_SERVICE_INTERNAL_H_
