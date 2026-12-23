// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/component_updater/component_updater_service.h"

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/flat_map.h"
#include "base/containers/span.h"
#include "base/feature.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/field_trial_params.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_macros.h"
#include "base/notreached.h"
#include "base/sequence_checker.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/trace_event/trace_event.h"
#include "base/version.h"
#include "build/branding_buildflags.h"
#include "components/component_updater/component_installer.h"
#include "components/component_updater/component_updater_service_internal.h"
#include "components/component_updater/component_updater_utils.h"
#include "components/component_updater/pref_names.h"
#include "components/component_updater/required_components_controller.h"
#include "components/component_updater/update_scheduler.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/update_client/cancellation.h"
#include "components/update_client/configurator.h"
#include "components/update_client/crx_cache.h"
#include "components/update_client/crx_update_item.h"
#include "components/update_client/task_traits.h"
#include "components/update_client/update_client.h"
#include "components/update_client/update_client_errors.h"
#include "components/update_client/utils.h"
#include "net/base/network_change_notifier.h"
#include "url/gurl.h"

namespace {

using CrxInstaller = ::update_client::CrxInstaller;
using UpdateClient = ::update_client::UpdateClient;

enum UpdateType {
  UPDATE_TYPE_MANUAL = 0,
  UPDATE_TYPE_AUTOMATIC,
  UPDATE_TYPE_COUNT,
};

// Delay before resuming deferred updates once the connection is no longer
// metered, so that a connection that turns metered again right away does not
// restart the downloads.
constexpr base::TimeDelta kResumeDeferredUpdatesDelay = base::Seconds(5);

// Returns true if the update client refused the update in `item` only
// because the connection is metered.
bool IsRefusedOnMeteredConnection(
    const component_updater::CrxUpdateItem& item) {
  return item.state == update_client::ComponentState::kUpdateError &&
         item.error_category == update_client::ErrorCategory::kService &&
         item.error_code ==
             std::to_underlying(update_client::ServiceError::UPDATE_DISABLED) &&
         item.component && item.component->updates_enabled &&
         !item.component->allow_updates_on_metered_connection;
}

void RecordMeteredUpdateDeferralReason(
    component_updater::MeteredUpdateDeferralReason reason) {
  base::UmaHistogramEnumeration("ComponentUpdater.MeteredUpdate.DeferralReason",
                                reason);
}

void RecordMeteredUpdateResolution(
    component_updater::MeteredUpdateResolution resolution) {
  base::UmaHistogramEnumeration("ComponentUpdater.MeteredUpdate.Resolution",
                                resolution);
}

}  // namespace

namespace component_updater {

BASE_FEATURE(kDeferComponentUpdatesDuringPageLoad,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(base::TimeDelta,
                   kDeferComponentUpdatesRetryInterval,
                   &kDeferComponentUpdatesDuringPageLoad,
                   base::Seconds(5));

BASE_FEATURE_PARAM(base::TimeDelta,
                   kDeferComponentUpdatesMaxDuration,
                   &kDeferComponentUpdatesDuringPageLoad,
                   base::Seconds(60));

CrxUpdateService::CrxUpdateService(scoped_refptr<Configurator> config,
                                   std::unique_ptr<UpdateScheduler> scheduler,
                                   scoped_refptr<UpdateClient> update_client,
                                   const std::string& brand,
                                   bool update_checks_disabled)
    : config_(config),
      scheduler_(std::move(scheduler)),
      update_client_(update_client),
      brand_(brand),
      update_checks_disabled_(update_checks_disabled) {
  update_client->CleanupStaleDownloads(
      base::Time::Now(),
      base::BindOnce([] { VLOG(2) << "CleanupStaleDownloads done"; }));

#if BUILDFLAG(CHROME_FOR_TESTING)
  if (auto components = config_->GetRequiredComponents(); !components.empty()) {
    required_components_controller_ =
        std::make_unique<RequiredComponentsController>(std::move(components));
  }
#endif

  AddObserver(this);
  net::NetworkChangeNotifier::AddConnectionCostObserver(this);
  net::NetworkChangeNotifier::AddNetworkChangeObserver(this);
}

CrxUpdateService::~CrxUpdateService() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  for (auto& item : ready_callbacks_) {
    std::move(item.second).Run();
  }

  RemoveObserver(this);

  Stop();
}

void CrxUpdateService::AddObserver(Observer* observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  update_client_->AddObserver(observer);
}

void CrxUpdateService::RemoveObserver(Observer* observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  update_client_->RemoveObserver(observer);
}

base::Version CrxUpdateService::GetRegisteredVersion(
    const std::string& app_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  base::Version registered_version =
      config_->GetPersistedData()->GetProductVersion(app_id);
  return registered_version.IsValid() ? registered_version
                                      : base::Version(kNullVersion);
}

base::Version CrxUpdateService::GetMaxPreviousProductVersion(
    const std::string& app_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  base::Version max_previous_product_version =
      config_->GetPersistedData()->GetMaxPreviousProductVersion(app_id);
  return max_previous_product_version.IsValid() ? max_previous_product_version
                                                : base::Version(kNullVersion);
}

void CrxUpdateService::Start() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (update_checks_disabled_) {
    VLOG(1) << "CrxUpdateService update checks are disabled";
    return;
  }
  VLOG(1) << "CrxUpdateService starting up. "
          << "First update attempt will take place in "
          << config_->InitialDelay() << " seconds. "
          << "Next update attempt will take place in "
          << config_->NextCheckDelay() << " seconds. ";

  if (!is_stopped_ && !first_check_recorded_ &&
      first_check_start_time_.is_null()) {
    first_check_start_time_ = base::TimeTicks::Now();
  }

  scheduler_->Schedule(config_->InitialDelay(), config_->NextCheckDelay(),
                       base::BindRepeating(&CrxUpdateService::CheckForUpdates,
                                           weak_ptr_factory_.GetWeakPtr()));
}

// Stops the update loop. In flight operations will be completed.
void CrxUpdateService::Stop() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  VLOG(1) << "CrxUpdateService stopping";
  is_stopped_ = true;
  net::NetworkChangeNotifier::RemoveNetworkChangeObserver(this);
  net::NetworkChangeNotifier::RemoveConnectionCostObserver(this);
  resume_deferred_updates_timer_.Stop();
  for (size_t i = 0;
       i < deferred_updates_.size() + resumed_deferred_updates_.size(); ++i) {
    RecordMeteredUpdateResolution(MeteredUpdateResolution::kStoppedAtShutdown);
  }
  deferred_updates_.clear();
  resumed_deferred_updates_.clear();
  first_check_start_time_ = base::TimeTicks();
  FinishCheckDeferral(PageLoadDeferralOutcome::kCancelled);
  scheduler_->Stop();
  update_client_->Stop();
}

// Adds a component to be checked for upgrades. If the component exists it
// it will be replaced.
bool CrxUpdateService::RegisterComponent(
    const ComponentRegistration& component) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (component.app_id.empty() || !component.version.IsValid() ||
      !component.installer) {
    return false;
  }

  // Cancel any pending unregistration for this component.
  std::erase(components_pending_unregistration_, component.app_id);

  // Update the registration data if the component has been registered before.
  auto it = components_.find(component.app_id);
  if (it != components_.end()) {
    it->second = component;
    return true;
  }

  components_.insert(std::make_pair(component.app_id, component));
  components_order_.push_back(component.app_id);

  // Create an initial state for this component. The state is mutated in
  // response to events from the UpdateClient instance.
  const auto [_, inserted] = component_states_.insert(std::make_pair(
      component.app_id, CrxUpdateItem{.id = component.app_id,
                                      .component = ToCrxComponent(component)}));
  CHECK(inserted);

#if BUILDFLAG(CHROME_FOR_TESTING)
  if (required_components_controller_ &&
      required_components_controller_->RequestComponentUpdate(component)) {
    OnDemandUpdateInternal(component.app_id,
                           OnDemandUpdater::Priority::FOREGROUND,
                           base::DoNothing());
  }
#endif

  // Start the timer if this is the first component registered. The first timer
  // event occurs after an interval defined by the component update
  // configurator. The subsequent timer events are repeated with a period
  // defined by the same configurator.
  if (components_.size() == 1) {
    Start();
  }

  return true;
}

bool CrxUpdateService::UnregisterComponent(const std::string& id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = components_.find(id);
  if (it == components_.end()) {
    return false;
  }

  ClearDeferredUpdate(id, MeteredUpdateResolution::kCancelledByUnregister);

  // Delay the uninstall of the component if the component is being updated.
  if (update_client_->IsUpdating(id)) {
    components_pending_unregistration_.push_back(id);
    return true;
  }

  return DoUnregisterComponent(id);
}

bool CrxUpdateService::DoUnregisterComponent(const std::string& id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  const bool result = components_.find(id)->second.installer->Uninstall();
  if (std::optional<base::FilePath> cache_dir =
          config_->GetDownloadCacheRoot()) {
    EnsurePartialCacheTaskRunner();
    ++pending_partial_purges_[id];
    partial_cache_task_runner_->PostTaskAndReply(
        FROM_HERE,
        base::BindOnce(&update_client::PurgePartialDownloads, *cache_dir, id),
        base::BindOnce(&CrxUpdateService::OnPartialPurgeComplete,
                       weak_ptr_factory_.GetWeakPtr(), id));
  }

  const auto pos = std::ranges::find(components_order_, id);
  if (pos != components_order_.end()) {
    components_order_.erase(pos);
  }
  if (components_order_.empty()) {
    FinishCheckDeferral(PageLoadDeferralOutcome::kCancelled);
  }

  components_.erase(id);
  component_states_.erase(id);
  ClearDeferredUpdate(id, MeteredUpdateResolution::kCancelledByUnregister);

  return result;
}

std::vector<std::string> CrxUpdateService::GetComponentIDs() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::vector<std::string> ids;
  for (const auto& [app_id, _] : components_) {
    ids.push_back(app_id);
  }
  return ids;
}

std::vector<ComponentInfo> CrxUpdateService::GetComponents() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::vector<ComponentInfo> result;
  for (const auto& [app_id, registration] : components_) {
    result.push_back({.id = app_id,
                      .fingerprint = registration.fingerprint,
                      .name = base::UTF8ToUTF16(registration.name),
                      .version = registration.version,
                      .cohort_id = config_->GetPersistedData()->GetCohort(
                          registration.app_id)});
  }
  return result;
}

OnDemandUpdater& CrxUpdateService::GetOnDemandUpdater() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return *this;
}

#if BUILDFLAG(CHROME_FOR_TESTING)
void CrxUpdateService::EnsureRequiredComponentsReady(base::TimeDelta timeout) {
  if (required_components_controller_) {
    required_components_controller_->EnsureRequiredComponentsReady(timeout);
  }
}
#endif

update_client::CrxComponent CrxUpdateService::ToCrxComponent(
    const ComponentRegistration& component) const {
  bool component_updates_enabled =
      config_->GetPrefService()->GetBoolean(prefs::kComponentUpdatesEnabled);
  // Some components should update even when enterprise policy disables
  // updates.
  bool override_component_updates_enabled =
      !component.supports_group_policy_enable_component_updates;
  bool should_update =
      override_component_updates_enabled || component_updates_enabled;

  update_client::CrxComponent crx = {
      .pk_hash = component.public_key_hash,
      .installer = component.installer,
      .action_handler = component.action_handler,
      .app_id = component.app_id,
      .version = component.version,
      .brand = brand_,
      .fingerprint = component.fingerprint,
      .name = component.name,
      .installer_attributes = component.installer_attributes,
      .requires_network_encryption = component.requires_network_encryption,
      .crx_format_requirement =
          crx_file::VerifierFormat::CRX3_WITH_PUBLISHER_PROOF,
      .updates_enabled = component.allow_updates && should_update,
      .allow_cached_copies = component.allow_cached_copies,
      .allow_updates_on_metered_connection =
          component.allow_updates_on_metered_connection};

#if BUILDFLAG(CHROME_FOR_TESTING)
  if (required_components_controller_) {
    required_components_controller_->ToCrxComponent(component, crx);
  }
#endif
  return crx;
}

std::optional<ComponentRegistration> CrxUpdateService::GetComponent(
    const std::string& id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return component_updater::GetComponent(components_, id);
}

const CrxUpdateItem* CrxUpdateService::GetComponentState(
    const std::string& id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const auto it(component_states_.find(id));
  return it != component_states_.end() ? &it->second : nullptr;
}

void CrxUpdateService::MaybeThrottle(const std::string& id,
                                     base::OnceClosure callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const auto it = components_.find(id);
  if (it != components_.end()) {
    if (OnDemandUpdateWithCooldown(id)) {
      ready_callbacks_.insert(std::make_pair(id, std::move(callback)));
      return;
    }
  }

  // Unblock the request if the request can't be throttled.
  std::move(callback).Run();
}

void CrxUpdateService::OnDemandUpdate(const std::string& id,
                                      Priority priority,
                                      Callback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // Checked before the registration, so that callers get the same answer for
  // components that are not registered when update checks are disabled.
  if (update_checks_disabled_) {
    if (!callback.is_null()) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(std::move(callback),
                                    update_client::Error::UPDATE_DISABLED));
    }
    return;
  }

  if (!GetComponent(id)) {
    if (!callback.is_null()) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(std::move(callback),
                                    update_client::Error::INVALID_ARGUMENT));
    }
    return;
  }

  OnDemandUpdateInternal(id, priority, std::move(callback));
}

bool CrxUpdateService::OnDemandUpdateWithCooldown(const std::string& id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (update_checks_disabled_ || is_stopped_) {
    return false;
  }

  // Check if the request is too soon.
  const auto* component_state(GetComponentState(id));
  if (component_state && !component_state->last_check.is_null()) {
    base::TimeDelta delta =
        base::TimeTicks::Now() - component_state->last_check;
    if (delta < config_->OnDemandDelay()) {
      return false;
    }
  }

  OnDemandUpdateInternal(id, Priority::FOREGROUND, Callback());
  return true;
}

void CrxUpdateService::OnDemandUpdateInternal(const std::string& id,
                                              Priority priority,
                                              Callback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  std::optional<uint64_t> resume_token;
  if (!config_->IsConnectionMetered() &&
      !net::NetworkChangeNotifier::IsOffline()) {
    if (const auto it = deferred_updates_.find(id);
        it != deferred_updates_.end() &&
        (priority == Priority::FOREGROUND || !it->second)) {
      deferred_updates_.erase(it);
      resume_token = ++next_resumed_update_token_;
      resumed_deferred_updates_.insert_or_assign(id, *resume_token);
      if (deferred_updates_.empty()) {
        resume_deferred_updates_timer_.Stop();
      }
    }
  }

  UMA_HISTOGRAM_ENUMERATION("ComponentUpdater.Calls", UPDATE_TYPE_MANUAL,
                            UPDATE_TYPE_COUNT);
  StartOnDemandUpdate(id, priority, std::move(callback), resume_token);
}

void CrxUpdateService::StartOnDemandUpdate(
    const std::string& id,
    Priority priority,
    Callback callback,
    std::optional<uint64_t> resume_token) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  RunAfterPartialPurges(
      std::vector<std::string>{id},
      base::BindOnce(&CrxUpdateService::StartOnDemandUpdateAfterPurge,
                     weak_ptr_factory_.GetWeakPtr(), id, priority,
                     std::move(callback), resume_token,
                     base::TimeTicks::Now()));
}

void CrxUpdateService::StartOnDemandUpdateAfterPurge(
    const std::string& id,
    Priority priority,
    Callback callback,
    std::optional<uint64_t> resume_token,
    base::TimeTicks start_time) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (is_stopped_ || !GetComponent(id)) {
    const auto error = is_stopped_ ? update_client::Error::UPDATE_CANCELED
                                   : update_client::Error::INVALID_ARGUMENT;
    if (!callback.is_null()) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(std::move(callback), error));
    }
    RunReadyCallbacks(id);
    return;
  }
  const bool is_foreground = priority == Priority::FOREGROUND;
  if (is_foreground) {
    ++foreground_update_counts_[id];
  }
  auto state_change_callback =
      resume_token
          ? base::BindRepeating(&CrxUpdateService::OnResumedUpdateEvent,
                                weak_ptr_factory_.GetWeakPtr(), *resume_token)
          : UpdateClient::CrxStateChangeCallback();
  update_client_->Update(
      {id},
      base::BindOnce(&CrxUpdateService::GetCrxComponents,
                     weak_ptr_factory_.GetWeakPtr()),
      std::move(state_change_callback), is_foreground,
      base::BindOnce(&CrxUpdateService::OnDemandUpdateComplete,
                     weak_ptr_factory_.GetWeakPtr(), id, priority,
                     std::move(callback), resume_token, start_time));
}

bool CrxUpdateService::Cancel(const std::string& id,
                              update_client::CancelMode mode) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return update_client_->Cancel(id, mode);
}

void CrxUpdateService::CheckForUpdates() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (!components_order_.empty() && MaybeDeferCheckForUpdates()) {
    return;
  }

  UMA_HISTOGRAM_ENUMERATION("ComponentUpdater.Calls", UPDATE_TYPE_AUTOMATIC,
                            UPDATE_TYPE_COUNT);

  if (components_order_.empty()) {
    return;
  }

  if (!is_stopped_ && !first_check_recorded_ &&
      !first_check_start_time_.is_null()) {
    first_check_recorded_ = true;
    base::UmaHistogramLongTimes100(
        "ComponentUpdater.TimeToFirstCheck",
        base::TimeTicks::Now() - first_check_start_time_);
    first_check_start_time_ = base::TimeTicks();
  }

  config_->GetCrxCache()->RemoveIfNot(
      components_order_,
      base::BindOnce(&CrxUpdateService::OnCrxCachePrunedForUpdateCheck,
                     weak_ptr_factory_.GetWeakPtr(), base::TimeTicks::Now()));
}

void CrxUpdateService::OnCrxCachePrunedForUpdateCheck(
    base::TimeTicks start_time) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (components_order_.empty()) {
    return;
  }
  base::OnceClosure start_update = base::BindOnce(
      &CrxUpdateService::UpdateInBackground, weak_ptr_factory_.GetWeakPtr(),
      /*ids=*/std::nullopt, start_time, /*resume_token=*/std::nullopt);
  // Scheduled checks intentionally still reach `Update()` after `Stop()`
  // (matching pre-existing behavior), while skipping new stale partial download
  // sweeps once stopped.
  if (std::optional<base::FilePath> cache_dir = config_->GetDownloadCacheRoot();
      cache_dir && !is_stopped_ && !partial_cleanup_in_progress_) {
    const bool any_updating =
        std::ranges::any_of(components_order_, [this](const std::string& id) {
          return update_client_->IsUpdating(id);
        });
    if (!any_updating) {
      partial_cleanup_in_progress_ = true;
      EnsurePartialCacheTaskRunner();
      partial_cache_task_runner_->PostTaskAndReply(
          FROM_HERE,
          base::BindOnce(
              &update_client::CleanupStalePartialDownloads, *cache_dir,
              base::Time::Now() - update_client::kPartialDownloadTtl),
          base::BindOnce(
              &CrxUpdateService::OnPartialCleanupComplete,
              weak_ptr_factory_.GetWeakPtr(),
              base::BindOnce(&CrxUpdateService::RunAfterPartialPurges,
                             weak_ptr_factory_.GetWeakPtr(),
                             /*ids=*/std::nullopt, std::move(start_update))));
      return;
    }
  }
  RunAfterPartialPurges(/*ids=*/std::nullopt, std::move(start_update));
}

void CrxUpdateService::UpdateInBackground(
    std::optional<std::vector<std::string>> ids,
    base::TimeTicks start_time,
    std::optional<uint64_t> resume_token) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::vector<std::string> update_ids;
  std::vector<std::string> resumed_ids;
  if (ids) {
    update_ids = std::move(*ids);
    std::erase_if(update_ids, [this](const std::string& id) {
      return !GetComponent(id).has_value();
    });
    resumed_ids = update_ids;
  } else {
    update_ids = components_order_;
  }
  if (update_ids.empty()) {
    return;
  }
  auto state_change_callback =
      resume_token
          ? base::BindRepeating(&CrxUpdateService::OnResumedUpdateEvent,
                                weak_ptr_factory_.GetWeakPtr(), *resume_token)
          : UpdateClient::CrxStateChangeCallback();
  update_client_->Update(
      update_ids,
      base::BindOnce(&CrxUpdateService::GetCrxComponents,
                     weak_ptr_factory_.GetWeakPtr()),
      std::move(state_change_callback), /*is_foreground=*/false,
      base::BindOnce(&CrxUpdateService::OnBackgroundUpdateComplete,
                     weak_ptr_factory_.GetWeakPtr(), std::move(resumed_ids),
                     resume_token, start_time));
}

void CrxUpdateService::EnsurePartialCacheTaskRunner() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!partial_cache_task_runner_) {
    partial_cache_task_runner_ =
        base::ThreadPool::CreateSequencedTaskRunner(update_client::kTaskTraits);
  }
}

bool CrxUpdateService::HasPendingPartialCacheOps(
    base::span<const std::string> ids) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (partial_cleanup_in_progress_) {
    return true;
  }
  return std::ranges::any_of(ids, [this](const std::string& id) {
    return pending_partial_purges_.contains(id);
  });
}

void CrxUpdateService::OnPartialPurgeComplete(const std::string& id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const auto it = pending_partial_purges_.find(id);
  CHECK(it != pending_partial_purges_.end());
  if (--it->second == 0) {
    pending_partial_purges_.erase(it);
  }
}

void CrxUpdateService::OnPartialCleanupComplete(base::OnceClosure callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(partial_cleanup_in_progress_);
  partial_cleanup_in_progress_ = false;
  std::move(callback).Run();
}

void CrxUpdateService::RunAfterPartialPurges(
    std::optional<std::vector<std::string>> ids,
    base::OnceClosure callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!HasPendingPartialCacheOps(ids ? *ids : components_order_)) {
    std::move(callback).Run();
    return;
  }
  EnsurePartialCacheTaskRunner();
  // The runner is sequenced, so the reply runs after any purges or cleanups
  // posted before this barrier. Re-check then in case more were queued while
  // waiting.
  partial_cache_task_runner_->PostTaskAndReply(
      FROM_HERE, base::DoNothing(),
      base::BindOnce(&CrxUpdateService::RunAfterPartialPurges,
                     weak_ptr_factory_.GetWeakPtr(), std::move(ids),
                     std::move(callback)));
}

bool CrxUpdateService::MaybeDeferCheckForUpdates() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (is_stopped_) {
    return false;
  }
  if (!config_->IsVisiblePageLoading()) {
    FinishCheckDeferral(PageLoadDeferralOutcome::kResumed);
    return false;
  }
  // Query the feature only when a visible or focused page is loading so
  // control and treatment arms enroll identically on actual collisions.
  if (!base::FeatureList::IsEnabled(kDeferComponentUpdatesDuringPageLoad)) {
    return false;
  }
  const base::TimeDelta max_duration = kDeferComponentUpdatesMaxDuration.Get();
  if (max_duration <= base::TimeDelta()) {
    FinishCheckDeferral(PageLoadDeferralOutcome::kCapReached);
    return false;
  }
  const base::TimeTicks now = base::TimeTicks::Now();
  if (deferred_check_start_time_.is_null()) {
    deferred_check_start_time_ = now;
  } else if (now - deferred_check_start_time_ >= max_duration) {
    FinishCheckDeferral(PageLoadDeferralOutcome::kCapReached);
    return false;
  }
  if (!defer_update_check_timer_.IsRunning()) {
    static constexpr base::TimeDelta kMinDeferralRetryInterval =
        base::Milliseconds(100);
    const base::TimeDelta retry_interval = std::max(
        kDeferComponentUpdatesRetryInterval.Get(), kMinDeferralRetryInterval);
    const base::TimeDelta remaining =
        max_duration - (now - deferred_check_start_time_);
    TRACE_EVENT_INSTANT("update_client",
                        "CrxUpdateService::DeferCheckForUpdates");
    defer_update_check_timer_.Start(FROM_HERE,
                                    std::min(retry_interval, remaining), this,
                                    &CrxUpdateService::CheckForUpdates);
  }
  return true;
}

void CrxUpdateService::FinishCheckDeferral(PageLoadDeferralOutcome outcome) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (deferred_check_start_time_.is_null()) {
    return;
  }
  defer_update_check_timer_.Stop();
  const base::TimeDelta duration =
      base::TimeTicks::Now() - deferred_check_start_time_;
  deferred_check_start_time_ = base::TimeTicks();
  base::UmaHistogramEnumeration("ComponentUpdater.PageLoadDeferral.Outcome",
                                outcome);
  base::UmaHistogramMediumTimes("ComponentUpdater.PageLoadDeferral.Duration",
                                duration);
}

bool CrxUpdateService::GetComponentDetails(const std::string& id,
                                           CrxUpdateItem* item) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // First, if this component is currently being updated, return its state from
  // the update client.
  if (update_client_->GetCrxUpdateState(id, item)) {
    return true;
  }

  // Otherwise, return the last seen state of the component, if such a
  // state exists.
  const auto component_states_it = component_states_.find(id);
  if (component_states_it != component_states_.end()) {
    *item = component_states_it->second;
    return true;
  }

  return false;
}

void CrxUpdateService::GetCrxComponents(
    const std::vector<std::string>& ids,
    base::OnceCallback<void(const std::vector<std::optional<CrxComponent>>&)>
        callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::vector<std::optional<CrxComponent>> crxs;
  for (std::optional<ComponentRegistration> item :
       component_updater::GetCrxComponents(components_, ids)) {
    crxs.push_back(item ? std::optional<CrxComponent>{ToCrxComponent(*item)}
                        : std::nullopt);
  }
  std::move(callback).Run(crxs);
}

void CrxUpdateService::OnUpdateComplete(Callback callback,
                                        const base::TimeTicks& start_time,
                                        update_client::Error error) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  VLOG(1) << "Update completed with error " << std::to_underlying(error);

  UMA_HISTOGRAM_BOOLEAN("ComponentUpdater.UpdateCompleteResult",
                        error != update_client::Error::NONE);
  UMA_HISTOGRAM_ENUMERATION("ComponentUpdater.UpdateCompleteError", error);
  UMA_HISTOGRAM_LONG_TIMES_100("ComponentUpdater.UpdateCompleteTime",
                               base::TimeTicks::Now() - start_time);

  // Drain first: DoUnregisterComponent() may re-enter this service.
  for (const std::string& id :
       std::exchange(components_pending_unregistration_, {})) {
    if (update_client_->IsUpdating(id)) {
      components_pending_unregistration_.push_back(id);
      continue;
    }
    if (GetComponent(id)) {
      DoUnregisterComponent(id);
    }
  }

  if (!callback.is_null()) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), error));
  }
}

void CrxUpdateService::OnBackgroundUpdateComplete(
    std::vector<std::string> ids,
    std::optional<uint64_t> resume_token,
    base::TimeTicks start_time,
    update_client::Error error) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  RecordResumedUpdateFailure(ids, resume_token, error);
  OnUpdateComplete(Callback(), start_time, error);
}

void CrxUpdateService::OnDemandUpdateComplete(
    const std::string& id,
    Priority priority,
    Callback callback,
    std::optional<uint64_t> resume_token,
    base::TimeTicks start_time,
    update_client::Error error) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (priority == Priority::FOREGROUND) {
    const auto it = foreground_update_counts_.find(id);
    CHECK(it != foreground_update_counts_.end());
    if (--it->second == 0) {
      foreground_update_counts_.erase(it);
    }
  }
  RecordResumedUpdateFailure(base::span_from_ref(id), resume_token, error);
  OnUpdateComplete(std::move(callback), start_time, error);
}

void CrxUpdateService::OnResumedUpdateEvent(uint64_t resume_token,
                                            const CrxUpdateItem& update_item) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (update_item.state != update_client::ComponentState::kUpdateError ||
      (IsRefusedOnMeteredConnection(update_item) &&
       components_.contains(update_item.id))) {
    return;
  }
  if (const auto it = resumed_deferred_updates_.find(update_item.id);
      it != resumed_deferred_updates_.end() && it->second == resume_token) {
    resumed_deferred_updates_.erase(it);
    RecordMeteredUpdateResolution(MeteredUpdateResolution::kResumedAndFailed);
  }
}

void CrxUpdateService::RunReadyCallbacks(const std::string& id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::vector<base::OnceClosure> callbacks;
  auto [first, last] = ready_callbacks_.equal_range(id);
  for (auto& [_, callback] : std::ranges::subrange(first, last)) {
    callbacks.push_back(std::move(callback));
  }
  ready_callbacks_.erase(first, last);
  for (base::OnceClosure& callback : callbacks) {
    std::move(callback).Run();
  }
}

void CrxUpdateService::OnEvent(const CrxUpdateItem& update_item) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // Unblock all throttles for the component.
  if (update_item.state == update_client::ComponentState::kUpdated ||
      update_item.state == update_client::ComponentState::kUpToDate ||
      update_item.state == update_client::ComponentState::kUpdateError) {
    RunReadyCallbacks(update_item.id);
  }

  // Update the state of the item.
  const auto state_it = component_states_.find(update_item.id);
  if (state_it != component_states_.end()) {
    state_it->second = update_item;
  }

  // Update the component registration with the new version.
  if (update_item.state == update_client::ComponentState::kUpdated) {
    const auto component_it = components_.find(update_item.id);
    if (component_it != components_.end()) {
      component_it->second.version = update_item.next_version;
      component_it->second.fingerprint = update_item.next_fp;
    }
  }

  if (update_item.state == update_client::ComponentState::kUpdated ||
      update_item.state == update_client::ComponentState::kUpToDate) {
    ClearDeferredUpdate(update_item.id,
                        MeteredUpdateResolution::kResumedAndSucceeded);
  }

  // An update refused because the connection is metered is attempted again
  // once the connection is no longer metered, instead of waiting for the next
  // scheduled update check.
  if (IsRefusedOnMeteredConnection(update_item) &&
      components_.contains(update_item.id)) {
    VLOG(1) << "Deferring the update of " << update_item.id
            << " until the connection is no longer metered.";
    const auto reason =
        update_item.previous_state == update_client::ComponentState::kUpdating
            ? MeteredUpdateDeferralReason::kRefusedAtDownloadGate
            : MeteredUpdateDeferralReason::kRefusedAtStart;
    DeferUpdate(update_item.id, GetOnDemandPriority(update_item.id), reason);
  }

#if BUILDFLAG(CHROME_FOR_TESTING)
  if (required_components_controller_) {
    required_components_controller_->OnEvent(update_item);
  }
#endif
}

void CrxUpdateService::OnConnectionCostChanged(
    net::NetworkChangeNotifier::ConnectionCost /*cost*/) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (is_stopped_) {
    return;
  }
  if (config_->IsConnectionMetered()) {
    resume_deferred_updates_timer_.Stop();
    CancelMeteredDownloads();
    return;
  }
  if (net::NetworkChangeNotifier::IsOffline()) {
    resume_deferred_updates_timer_.Stop();
    return;
  }
  if (!deferred_updates_.empty() &&
      !resume_deferred_updates_timer_.IsRunning()) {
    resume_deferred_updates_timer_.Start(
        FROM_HERE, kResumeDeferredUpdatesDelay, this,
        &CrxUpdateService::ResumeDeferredUpdates);
  }
}

void CrxUpdateService::OnNetworkChanged(
    net::NetworkChangeNotifier::ConnectionType /*type*/) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  OnConnectionCostChanged(net::NetworkChangeNotifier::CONNECTION_COST_UNKNOWN);
}

void CrxUpdateService::CancelMeteredDownloads() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  for (const auto& [id, component] : components_) {
    if (component.allow_updates_on_metered_connection) {
      continue;
    }
    const bool will_defer =
        !is_stopped_ &&
        !std::ranges::contains(components_pending_unregistration_, id);
    const auto cancel_mode =
        will_defer ? update_client::CancelMode::kKeepPartialDownload
                   : update_client::CancelMode::kDeletePartialDownload;
    CrxUpdateItem item;
    if (update_client_->GetCrxUpdateState(id, &item) &&
        item.state == update_client::ComponentState::kDownloading) {
      std::optional<uint64_t> erased_token;
      if (will_defer) {
        if (const auto it = resumed_deferred_updates_.find(id);
            it != resumed_deferred_updates_.end()) {
          erased_token = it->second;
          resumed_deferred_updates_.erase(it);
        }
      }
      if (Cancel(id, cancel_mode)) {
        VLOG(1) << "Cancelled the download of " << id
                << ": the connection is metered.";
        if (will_defer) {
          DeferUpdate(id, GetOnDemandPriority(id),
                      MeteredUpdateDeferralReason::kCancelledMidDownload);
        }
      } else if (erased_token) {
        resumed_deferred_updates_.insert_or_assign(id, *erased_token);
      }
    }
  }
}

OnDemandUpdater::Priority CrxUpdateService::GetOnDemandPriority(
    const std::string& id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return foreground_update_counts_.contains(id) ? Priority::FOREGROUND
                                                : Priority::BACKGROUND;
}

void CrxUpdateService::DeferUpdate(const std::string& id,
                                   Priority priority,
                                   MeteredUpdateDeferralReason reason) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (is_stopped_ ||
      std::ranges::contains(components_pending_unregistration_, id)) {
    return;
  }
  resumed_deferred_updates_.erase(id);
  const auto [it, inserted] =
      deferred_updates_.try_emplace(id, priority == Priority::FOREGROUND);
  if (inserted) {
    RecordMeteredUpdateDeferralReason(reason);
  } else if (priority == Priority::FOREGROUND) {
    it->second = true;
  }
  if (!config_->IsConnectionMetered() &&
      !net::NetworkChangeNotifier::IsOffline() &&
      !resume_deferred_updates_timer_.IsRunning()) {
    resume_deferred_updates_timer_.Start(
        FROM_HERE, kResumeDeferredUpdatesDelay, this,
        &CrxUpdateService::ResumeDeferredUpdates);
  }
}

void CrxUpdateService::ClearDeferredUpdate(const std::string& id,
                                           MeteredUpdateResolution resolution) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const bool erased_deferred = deferred_updates_.erase(id) > 0;
  if (erased_deferred && deferred_updates_.empty()) {
    resume_deferred_updates_timer_.Stop();
  }
  const bool erased_resumed = resumed_deferred_updates_.erase(id) > 0;
  if (erased_deferred || erased_resumed) {
    RecordMeteredUpdateResolution(resolution);
  }
}

void CrxUpdateService::RecordResumedUpdateFailure(
    base::span<const std::string> ids,
    std::optional<uint64_t> resume_token,
    update_client::Error error) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!resume_token || error == update_client::Error::NONE ||
      error == update_client::Error::UPDATE_IN_PROGRESS) {
    return;
  }
  for (const std::string& id : ids) {
    if (const auto it = resumed_deferred_updates_.find(id);
        it != resumed_deferred_updates_.end() && it->second == *resume_token) {
      resumed_deferred_updates_.erase(it);
      RecordMeteredUpdateResolution(MeteredUpdateResolution::kResumedAndFailed);
    }
  }
}

void CrxUpdateService::ResumeDeferredUpdates() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (is_stopped_ || config_->IsConnectionMetered() ||
      net::NetworkChangeNotifier::IsOffline()) {
    // The connection became metered or went offline; the updates stay
    // deferred.
    return;
  }
  // Cancelling a single component completes its original UpdateClient task with
  // `Error::NONE`, so the original `OnDemandUpdate()` callback has already run
  // and retries below use an empty `Callback()`.
  const base::flat_map<std::string, bool> deferred_updates =
      std::exchange(deferred_updates_, {});
  const uint64_t background_token = ++next_resumed_update_token_;
  std::vector<std::string> background_ids;
  for (const auto& [id, is_foreground] : deferred_updates) {
    VLOG(1) << "Resuming the update of " << id
            << ": the connection is no longer metered.";
    if (is_foreground) {
      const uint64_t token = ++next_resumed_update_token_;
      resumed_deferred_updates_.insert_or_assign(id, token);
      StartOnDemandUpdate(id, Priority::FOREGROUND, Callback(), token);
    } else {
      resumed_deferred_updates_.insert_or_assign(id, background_token);
      background_ids.push_back(id);
    }
  }
  if (!background_ids.empty()) {
    RunAfterPartialPurges(
        background_ids,
        base::BindOnce(&CrxUpdateService::ResumeDeferredBackgroundUpdates,
                       weak_ptr_factory_.GetWeakPtr(), background_ids,
                       background_token, base::TimeTicks::Now()));
  }
}

void CrxUpdateService::ResumeDeferredBackgroundUpdates(
    std::vector<std::string> ids,
    uint64_t resume_token,
    base::TimeTicks start_time) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (is_stopped_) {
    return;
  }
  UpdateInBackground(std::move(ids), start_time, resume_token);
}

///////////////////////////////////////////////////////////////////////////////

// The component update factory. Using the component updater as a singleton
// is the job of the browser process.
std::unique_ptr<ComponentUpdateService> ComponentUpdateServiceFactory(
    scoped_refptr<Configurator> config,
    std::unique_ptr<UpdateScheduler> scheduler,
    const std::string& brand,
    bool update_checks_disabled) {
  CHECK(config);
  CHECK(scheduler);
  auto update_client = update_client::UpdateClientFactory(config);
  return std::make_unique<CrxUpdateService>(config, std::move(scheduler),
                                            std::move(update_client), brand,
                                            update_checks_disabled);
}

// Register prefs required by the component update service.
void RegisterComponentUpdateServicePrefs(PrefRegistrySimple* registry) {
  // If the preference is not set the component updates are enabled by default
  // unless in Chrome for Testing where we never want components to be updated
  // automatically.
  static constexpr bool kComponentUpdatesEnabledByDefault =
      !BUILDFLAG(CHROME_FOR_TESTING);

  registry->RegisterBooleanPref(prefs::kComponentUpdatesEnabled,
                                kComponentUpdatesEnabledByDefault);
}

}  // namespace component_updater
