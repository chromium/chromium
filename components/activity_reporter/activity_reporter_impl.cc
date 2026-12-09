// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/activity_reporter/activity_reporter_impl.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/flat_map.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/sequence_checker.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/time/clock.h"
#include "base/time/default_clock.h"
#include "base/time/time.h"
#include "base/version.h"
#include "base/version_info/channel.h"
#include "base/version_info/version_info.h"
#include "build/build_config.h"
#include "components/activity_reporter/activity_reporter.h"
#include "components/activity_reporter/activity_reporter_for_testing.h"
#include "components/activity_reporter/buildflags.h"
#include "components/activity_reporter/configurator.h"
#include "components/activity_reporter/constants.h"
#include "components/activity_reporter/features.h"
#include "components/prefs/pref_service.h"
#include "components/update_client/activity_data_service.h"
#include "components/update_client/network.h"
#include "components/update_client/persisted_data.h"
#include "components/update_client/update_client.h"
#include "components/update_client/update_client_errors.h"

#if BUILDFLAG(IS_WIN)
#include "components/activity_reporter/virtual_machine_win.h"
#endif

namespace activity_reporter {

namespace {

// The exclusive maximum of the `ActivityReporter.IncompleteReports` histogram:
// buckets 0 through 10, with an overflow bucket for larger counts.
constexpr int kIncompleteReportsExclusiveMax = 11;

// The minimum time between two reports of the same app id.
constexpr base::TimeDelta kMinReportInterval = base::Hours(5);

// The exclusive maximum of the `ActivityReporter.PingFreshnessAge` histogram.
constexpr base::TimeDelta kPingFreshnessAgeExclusiveMax = base::Days(28);

// The bucket count of the `ActivityReporter.PingFreshnessAge` histogram, which
// makes its buckets 1 to 3 hours wide up to 3 days, and starts a bucket at 53
// hours.
constexpr int kPingFreshnessAgeBucketCount = 100;

InitialDateLastActiveState ToState(int dla) {
  if (dla == update_client::kDateUnknown) {
    return InitialDateLastActiveState::kUnknown;
  }
  if (dla == update_client::kDateFirstTime) {
    return InitialDateLastActiveState::kFirstTimeUnpersisted;
  }
  if (dla >= 0) {
    return InitialDateLastActiveState::kPersisted;
  }
  return InitialDateLastActiveState::kInvalid;
}

// Returns whether a ping freshness in `state` is due for replacement.
bool IsRotationDue(update_client::PingFreshnessState state) {
  switch (state) {
    case update_client::PingFreshnessState::kNone:
    case update_client::PingFreshnessState::kFresh:
      return false;
    case update_client::PingFreshnessState::kExpired:
    case update_client::PingFreshnessState::kUnknownWriteTime:
    case update_client::PingFreshnessState::kFutureWriteTime:
      return true;
  }
  NOTREACHED();
}

class ActivityReporterImpl final : public ActivityReporter {
 public:
  ActivityReporterImpl(
      base::RepeatingCallback<PrefService*()> pref_service_provider,
      scoped_refptr<update_client::NetworkFetcherFactory>
          network_fetcher_factory,
      base::RepeatingCallback<version_info::Channel()> channel_provider,
      base::RepeatingCallback<std::string()> brand_provider,
      base::RepeatingCallback<bool()> custom_tab_in_foreground_provider,
      base::RepeatingClosure updater_active_callback,
      bool per_user_install)
      : configurator_(base::MakeRefCounted<ActivityReporterConfigurator>(
            std::move(pref_service_provider),
            std::move(network_fetcher_factory),
            channel_provider,
            per_user_install)),
        update_client_(update_client::UpdateClientFactory(configurator_)),
        updater_active_callback_(std::move(updater_active_callback)),
        channel_provider_(std::move(channel_provider)),
        brand_provider_(std::move(brand_provider)),
        custom_tab_in_foreground_provider_(
            std::move(custom_tab_in_foreground_provider)),
        clock_(base::DefaultClock::GetInstance()) {}

  ActivityReporterImpl(
      base::RepeatingCallback<PrefService*()> pref_service_provider,
      scoped_refptr<update_client::UpdateClient> update_client,
      base::RepeatingCallback<version_info::Channel()> channel_provider,
      base::RepeatingCallback<std::string()> brand_provider,
      base::RepeatingCallback<bool()> custom_tab_in_foreground_provider,
      base::RepeatingClosure updater_active_callback,
      const base::Clock* clock)
      :  // Provides the persisted data and the pref service that this reporter
         // uses. The injected `update_client` doesn't use this configurator.
        configurator_(base::MakeRefCounted<ActivityReporterConfigurator>(
            std::move(pref_service_provider),
            /*network_fetcher_factory=*/nullptr,
            channel_provider,
            /*per_user_install=*/false)),
        update_client_(std::move(update_client)),
        updater_active_callback_(std::move(updater_active_callback)),
        channel_provider_(std::move(channel_provider)),
        brand_provider_(std::move(brand_provider)),
        custom_tab_in_foreground_provider_(
            std::move(custom_tab_in_foreground_provider)),
        clock_(clock) {
    CHECK(clock_);
  }

  ~ActivityReporterImpl() override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    base::UmaHistogramExactLinear("ActivityReporter.IncompleteReports",
                                  incomplete_reports_,
                                  kIncompleteReportsExclusiveMax);
  }

  void ReportActive() override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
#if !BUILDFLAG(USE_LEGACY_ACTIVE_DEFINITION)
    // If updater-reported actives use the non-legacy active definition (this
    // one) report activity to the updater here.
    base::ThreadPool::PostTask(
        FROM_HERE,
        {base::MayBlock(), base::TaskPriority::BEST_EFFORT,
         base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN},
        updater_active_callback_);
#endif
    const base::Time now = clock_->Now();
    const std::vector<std::string> due_app_ids = PrepareDueReports(now);
    if (due_app_ids.empty()) {
      return;
    }
    if (std::ranges::contains(due_app_ids, kChromeActivityId)) {
#if BUILDFLAG(IS_WIN)
      // Recorded once per Chrome active ping sent, so that the samples are
      // weighted by active use.
      RecordVirtualMachineHistogramsAsync();
#endif
      // Record the metrics before `RotatePingFreshness()` replaces the value.
      RecordPingFreshnessMetrics(now);
    }
    RotatePingFreshness(due_app_ids, now);
    ++incomplete_reports_;
    // Unlike `CheckForUpdate()`, `Update()` takes several app ids. It installs
    // nothing, since every component has updates disabled.
    update_client_->Update(
        due_app_ids,
        base::BindOnce(
            [](version_info::Channel channel, const std::string& brand,
               const std::vector<std::string>& ids,
               base::OnceCallback<void(const std::vector<std::optional<
                                           update_client::CrxComponent>>&)>
                   callback) {
              std::vector<std::optional<update_client::CrxComponent>>
                  components;
              for (const std::string& id : ids) {
                components.emplace_back(update_client::CrxComponent{
                    .app_id = id,
                    .version = version_info::GetVersion(),
                    .brand = brand,
                    // Must stay false, or `Update()` would try to install an
                    // update that the server offers.
                    .updates_enabled = false,
                    .channel =
                        std::string(version_info::GetChannelString(channel)),
                });
              }
              std::move(callback).Run(components);
            },
            channel_provider_.Run(), brand_provider_.Run()),
        base::DoNothing(), /*is_foreground=*/false,
        base::BindOnce(&ActivityReporterImpl::OnUpdateComplete,
                       weak_factory_.GetWeakPtr()));
  }

 private:
  // Returns the app ids to report active use under: `kChromeActivityId`, and
  // if `custom_tab_in_foreground_provider_` is not null and
  // `features::kActivityReporterCustomTabAppId` is enabled, also
  // `kCustomTabActivityId` or `kBrowserActivityId`.
  std::vector<std::string_view> GetAppIdsToReport() const {
    if (!custom_tab_in_foreground_provider_ ||
        !base::FeatureList::IsEnabled(
            features::kActivityReporterCustomTabAppId)) {
      return {kChromeActivityId};
    }
    return {kChromeActivityId, custom_tab_in_foreground_provider_.Run()
                                   ? kCustomTabActivityId
                                   : kBrowserActivityId};
  }

  // Returns the app ids that are due for a report at `now`, and records `now`
  // as their last report time. Prepares the first report of each id that this
  // session hasn't reported yet.
  std::vector<std::string> PrepareDueReports(base::Time now) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    std::vector<std::string> due_app_ids;
    for (const std::string_view app_id : GetAppIdsToReport()) {
      const auto it = last_reported_.find(app_id);
      // A last report time in the future means the clock moved back, so it
      // can't throttle this report.
      if (it != last_reported_.end() && it->second <= now &&
          now - it->second < kMinReportInterval) {
        // The last report of `app_id` was too recent; don't send another.
        continue;
      }
      if (it == last_reported_.end()) {
        PrepareFirstReport(app_id);
      }
      last_reported_.insert_or_assign(std::string(app_id), now);
      due_app_ids.emplace_back(app_id);
    }
    return due_app_ids;
  }

  // Marks the first report of `app_id` in this session as its first-ever active
  // report if `app_id` has no persisted DateLastActive. Also records
  // `ActivityReporter.InitialDateLastActiveState` if `app_id` is
  // `kChromeActivityId`.
  void PrepareFirstReport(std::string_view app_id) {
    update_client::PersistedData* data = configurator_->GetPersistedData();
    const std::string id(app_id);
    const int date_last_active = data->GetDateLastActive(id);
    if (app_id == kChromeActivityId) {
      base::UmaHistogramEnumeration(
          "ActivityReporter.InitialDateLastActiveState",
          ToState(date_last_active));
    }
    if (date_last_active == update_client::kDateUnknown) {
      // The pref store's scheduled write, or `OnUpdateComplete()` if it runs
      // first, commits this write. If the write is lost before then, the next
      // launch finds the date unknown and sends the same first-time ping.
      data->SetDateLastActive(id, update_client::kDateFirstTime);
    }
  }

  // Records the state of the ping freshness of `kChromeActivityId` at `now`
  // and, if it has a value whose write time is neither unknown nor in the
  // future, its age.
  void RecordPingFreshnessMetrics(base::Time now) const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    const update_client::PersistedData& data =
        *configurator_->GetPersistedData();
    const std::string id(kChromeActivityId);
    const update_client::PingFreshnessState state =
        update_client::GetPingFreshnessState(
            data, id, now, features::GetPingFreshnessRotationMaxAge());
    base::UmaHistogramEnumeration("ActivityReporter.PingFreshnessState", state);
    switch (state) {
      case update_client::PingFreshnessState::kNone:
      case update_client::PingFreshnessState::kUnknownWriteTime:
      case update_client::PingFreshnessState::kFutureWriteTime:
        return;
      case update_client::PingFreshnessState::kFresh:
      case update_client::PingFreshnessState::kExpired:
        break;
    }
    const base::TimeDelta age = now - data.GetPingFreshnessWriteTime(id);
    base::UmaHistogramCustomCounts(
        "ActivityReporter.PingFreshnessAge", age.InHours(), 1,
        kPingFreshnessAgeExclusiveMax.InHours(), kPingFreshnessAgeBucketCount);
  }

  // If any id in `app_ids` is due for rotation (see `IsRotationDue()`),
  // replaces the ping freshness of every activity app id that has one and
  // commits the prefs. Does nothing if
  // `features::kActivityReporterPingFreshnessRotation` is disabled.
  void RotatePingFreshness(const std::vector<std::string>& app_ids,
                           base::Time now) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    if (!base::FeatureList::IsEnabled(
            features::kActivityReporterPingFreshnessRotation)) {
      return;
    }
    update_client::PersistedData& data = *configurator_->GetPersistedData();
    const base::TimeDelta max_age = features::GetPingFreshnessRotationMaxAge();
    const bool any_due = std::ranges::any_of(
        app_ids, [&data, now, max_age](const std::string& id) {
          return IsRotationDue(
              update_client::GetPingFreshnessState(data, id, now, max_age));
        });
    if (!any_due) {
      return;
    }
    // Rotate every activity app id together so an unrotated value cannot link
    // pre-rotation and post-rotation requests. `RotatePingFreshness()` is a
    // no-op for ids that have no value yet.
    for (const std::string_view id :
         {kChromeActivityId, kBrowserActivityId, kCustomTabActivityId}) {
      data.RotatePingFreshness(std::string(id));
    }

    // Commit the new values now, so that the next session reuses them instead
    // of replacing them again if the browser exits before the update check
    // completes.
    if (PrefService* pref_service = configurator_->GetPrefService()) {
      pref_service->CommitPendingWrite();
    }
  }

  // Flushes the prefs written by the update check (even on error) so they
  // survive an early browser termination.
  void OnUpdateComplete(update_client::Error) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    CHECK_GT(incomplete_reports_, 0);
    --incomplete_reports_;
    if (PrefService* pref_service = configurator_->GetPrefService()) {
      pref_service->CommitPendingWrite();
    }
  }

  SEQUENCE_CHECKER(sequence_checker_);
  // The time of the last report of each app id reported in this session.
  base::flat_map<std::string, base::Time> last_reported_;
  int incomplete_reports_ = 0;
  const scoped_refptr<ActivityReporterConfigurator> configurator_;
  scoped_refptr<update_client::UpdateClient> update_client_;
  base::RepeatingClosure updater_active_callback_;
  base::RepeatingCallback<version_info::Channel()> channel_provider_;
  base::RepeatingCallback<std::string()> brand_provider_;
  // If null, reports go only under `kChromeActivityId`.
  base::RepeatingCallback<bool()> custom_tab_in_foreground_provider_;
  const raw_ptr<const base::Clock> clock_;
  base::WeakPtrFactory<ActivityReporterImpl> weak_factory_{this};
};

}  // namespace

std::unique_ptr<ActivityReporter> CreateActivityReporterImpl(
    base::RepeatingCallback<PrefService*()> pref_service_provider,
    scoped_refptr<update_client::NetworkFetcherFactory> network_fetcher_factory,
    base::RepeatingCallback<version_info::Channel()> channel_provider,
    base::RepeatingCallback<std::string()> brand_provider,
    base::RepeatingCallback<bool()> custom_tab_in_foreground_provider,
    base::RepeatingClosure updater_active_callback,
    bool per_user_install) {
  return std::make_unique<ActivityReporterImpl>(
      std::move(pref_service_provider), std::move(network_fetcher_factory),
      std::move(channel_provider), std::move(brand_provider),
      std::move(custom_tab_in_foreground_provider),
      std::move(updater_active_callback), per_user_install);
}

std::unique_ptr<ActivityReporter> CreateActivityReporterForTesting(
    base::RepeatingCallback<PrefService*()> pref_service_provider,
    scoped_refptr<update_client::UpdateClient> update_client,
    base::RepeatingCallback<version_info::Channel()> channel_provider,
    base::RepeatingCallback<std::string()> brand_provider,
    base::RepeatingCallback<bool()> custom_tab_in_foreground_provider,
    base::RepeatingClosure updater_active_callback,
    const base::Clock* clock) {
  return std::make_unique<ActivityReporterImpl>(
      std::move(pref_service_provider), std::move(update_client),
      std::move(channel_provider), std::move(brand_provider),
      std::move(custom_tab_in_foreground_provider),
      std::move(updater_active_callback), clock);
}

}  // namespace activity_reporter
