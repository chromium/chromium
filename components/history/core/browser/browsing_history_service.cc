// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/history/core/browser/browsing_history_service.h"

#include <stddef.h>

#include <algorithm>
#include <map>
#include <optional>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/containers/flat_map.h"
#include "base/containers/to_vector.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/default_clock.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "base/types/optional_ref.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/critical_actions/core/browser/critical_action_history_utils.h"
#include "components/critical_actions/core/browser/critical_action_provider.h"
#include "components/critical_actions/core/browser/features.h"
#include "components/history/core/browser/browsing_history_driver.h"
#include "components/history/core/browser/features.h"
#include "components/history/core/browser/history_backend.h"
#include "components/history/core/browser/history_types.h"
#include "components/keyed_service/core/service_access_type.h"
#include "components/strings/grit/components_strings.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/protocol/history_delete_directive_specifics.pb.h"
#include "components/sync/service/sync_user_settings.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_device_info/device_name_util.h"
#include "net/base/backoff_entry.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "ui/base/l10n/l10n_util.h"

namespace history {

namespace {

// The amount of time to wait for a response from the WebHistoryService.
constexpr int kWebHistoryTimeoutSeconds = 3;

QueryOptions OptionsWithEndTime(QueryOptions original_options,
                                base::Time end_time) {
  QueryOptions options(original_options);
  options.end_time = end_time;
  return options;
}

// The status of the result from a particular history source.
enum QuerySourceStatus {
  // Not a continuation and no response yet.
  UNINITIALIZED,
  // Could not query the particular source.
  NO_DEPENDENCY,
  // Only used for web, when we stop waiting for a response due to timeout.
  TIMED_OUT,
  // Only used for remote, response was error or empty.
  FAILURE,
  // Successfully retrieved results, but there are more left.
  MORE_RESULTS,
  // Successfully retrieved results and we reached the end of results.
  REACHED_BEGINNING,
};

bool CanRetry(QuerySourceStatus status) {
  // `FAILURE` and `TIMED_OUT` may have more results. With
  // `kBrowsingHistoryRetryWebHistory`, a page that makes no progress because of
  // them is retried by the service itself (see `ShouldRetryWebHistory()`).
  return status == UNINITIALIZED || status == MORE_RESULTS ||
         status == FAILURE || status == TIMED_OUT;
}

bool RemoteFailedOrTimedOut(QuerySourceStatus status) {
  return status == FAILURE || status == TIMED_OUT;
}

net::BackoffEntry::Policy CreateWebHistoryRetryPolicy() {
  return {
      .num_errors_to_ignore = 0,
      .initial_delay_ms =
          kBrowsingHistoryRetryWebHistoryInitialDelay.Get().InMilliseconds(),
      .multiply_factor = 2.0,
      // Shortens each delay by a random amount of up to 20%, so clients that
      // fail at the same time don't retry in sync.
      .jitter_factor = 0.2,
      .maximum_backoff_ms =
          kBrowsingHistoryRetryWebHistoryMaxDelay.Get().InMilliseconds(),
      .entry_lifetime_ms = -1,
      .always_use_initial_delay = false,
  };
}

// Returns whether remote (Web History) results can ever be part of a query
// with `options`. If not, the remote source must not keep the query from
// reaching the beginning.
bool CanIncludeRemoteResults(const QueryOptions& options) {
  // TODO(crbug.com/583357777): Support app_id filtering for remote history.
  if (options.app_id != kNoAppIdFilter) {
    return false;
  }
  // Actor visits are local-only, so actor-only queries never use remote.
  if (!options.include_user_visits) {
    return false;
  }
  return true;
}

base::Time OldestTime(
    const std::vector<BrowsingHistoryService::HistoryEntry>& entries) {
  // If the vector is empty, then there is no oldest, so we use the oldest
  // possible time instead.
  if (entries.empty()) {
    return base::Time();
  }

  base::Time best = base::Time::Max();
  for (const BrowsingHistoryService::HistoryEntry& entry : entries) {
    best = std::min(best, entry.time);
  }
  return best;
}

// The largest visit and typed counts reported for a URL.
struct UrlCounts {
  int visit_count = 0;
  int typed_count = 0;
};

// `visit_count` and `typed_count` are per-URL lifetime totals, so a group of
// similar visits must include each distinct URL's counts exactly once. Entries
// for the same URL may report different counts (remote entries always report
// 0), so the largest counts seen for each URL are tracked in
// `max_counts_per_url`. This keeps the result independent of the order in
// which entries are processed. Returns how much `entry` adds to the group's
// totals.
UrlCounts UpdateMaxCountsAndGetDelta(
    const BrowsingHistoryService::HistoryEntry& entry,
    absl::flat_hash_map<GURL, UrlCounts>& max_counts_per_url) {
  UrlCounts& max_counts = max_counts_per_url[entry.url];
  UrlCounts delta{
      .visit_count = std::max(0, entry.visit_count - max_counts.visit_count),
      .typed_count = std::max(0, entry.typed_count - max_counts.typed_count)};
  max_counts.visit_count = std::max(max_counts.visit_count, entry.visit_count);
  max_counts.typed_count = std::max(max_counts.typed_count, entry.typed_count);
  return delta;
}

}  // namespace

struct BrowsingHistoryService::QueryHistoryState
    : public base::RefCounted<BrowsingHistoryService::QueryHistoryState> {
  QueryHistoryState() = default;

  std::u16string search_text;
  QueryOptions original_options;
  base::TimeTicks query_start_time;
  // How long the current query pass spent fetching results, from
  // `query_start_time` until all history sources replied or timed out. Set
  // once fetching is done, and reset once the History.BrowsingHistory.*Duration
  // metrics are recorded.
  // TODO(crbug.com/593385543): `QueryHistoryInternal()` restarts
  //   `query_start_time` when it's called again after local history is used up
  //   (to query Web History, or to return right away), so for that pass this
  //   doesn't include the local query.
  std::optional<base::TimeDelta> fetch_duration;

  QuerySourceStatus local_status = UNINITIALIZED;
  // Should always be sorted in reverse chronological order.
  std::vector<HistoryEntry> local_results;
  base::Time local_end_time_for_continuation;

  QuerySourceStatus remote_status = UNINITIALIZED;
  // Should always be sorted in reverse chronological order.
  std::vector<HistoryEntry> remote_results;
  base::Time remote_end_time_for_continuation;

  // Whether the current page is a continuation (not the first page).
  bool is_continuation = false;
  // End times at the start of the current continuation. If neither moved by
  // the time the page completes, the continuation made no progress.
  base::Time local_end_time_at_page_start;
  base::Time remote_end_time_at_page_start;

 private:
  friend class base::RefCounted<BrowsingHistoryService::QueryHistoryState>;
  ~QueryHistoryState() = default;
};

BrowsingHistoryService::HistoryEntry::HistoryEntry(
    BrowsingHistoryService::HistoryEntry::EntryType entry_type,
    const GURL& url,
    const std::u16string& title,
    base::Time time,
    const std::string& client_id,
    bool is_search_result,
    const std::u16string& snippet,
    bool blocked_visit,
    const GURL& remote_icon_url_for_uma,
    int visit_count,
    int typed_count,
    bool is_actor_visit,
    std::optional<std::string> app_id,
    VisitID visit_id)
    : entry_type(entry_type),
      url(url),
      title(title),
      time(time),
      client_id(client_id),
      is_search_result(is_search_result),
      snippet(snippet),
      blocked_visit(blocked_visit),
      remote_icon_url_for_uma(remote_icon_url_for_uma),
      visit_count(visit_count),
      typed_count(typed_count),
      is_actor_visit(is_actor_visit),
      app_id(app_id) {
  all_timestamps[url].insert(time);
  if (visit_id != kInvalidVisitID) {
    all_visit_ids.push_back(visit_id);
    visit_times.emplace(visit_id, time);
  }
}

BrowsingHistoryService::HistoryEntry::HistoryEntry()
    : entry_type(EMPTY_ENTRY), is_search_result(false), blocked_visit(false) {}

BrowsingHistoryService::HistoryEntry::HistoryEntry(const HistoryEntry& other) =
    default;

BrowsingHistoryService::HistoryEntry::~HistoryEntry() = default;

bool BrowsingHistoryService::HistoryEntry::SortByTimeDescending(
    const BrowsingHistoryService::HistoryEntry& entry1,
    const BrowsingHistoryService::HistoryEntry& entry2) {
  return entry1.time > entry2.time;
}

BrowsingHistoryService::QueryResultsInfo::~QueryResultsInfo() = default;

BrowsingHistoryService::BrowsingHistoryService(
    BrowsingHistoryDriver* driver,
    HistoryService* local_history,
    WebHistoryService* web_history,
    syncer::SyncService* sync_service,
    syncer::DeviceInfoTracker* device_info_tracker,
    critical_actions::CriticalActionProvider* critical_action_provider)
    : BrowsingHistoryService(driver,
                             local_history,
                             web_history,
                             sync_service,
                             std::make_unique<base::OneShotTimer>(),
                             device_info_tracker,
                             critical_action_provider) {}

BrowsingHistoryService::BrowsingHistoryService(
    BrowsingHistoryDriver* driver,
    HistoryService* local_history,
    WebHistoryService* web_history,
    syncer::SyncService* sync_service,
    std::unique_ptr<base::OneShotTimer> web_history_timer,
    syncer::DeviceInfoTracker* device_info_tracker,
    critical_actions::CriticalActionProvider* critical_action_provider)
    : web_history_timer_(std::move(web_history_timer)),
      driver_(driver),
      local_history_(local_history),
      web_history_(web_history),
      sync_service_(sync_service),
      device_info_tracker_(device_info_tracker),
      critical_action_provider_(critical_action_provider
                                    ? critical_action_provider->GetWeakPtr()
                                    : nullptr),
      clock_(new base::DefaultClock()) {
  DCHECK(driver_);

  // Get notifications when history is cleared.
  if (local_history_) {
    history_service_observation_.Observe(local_history_.get());
  }

  // Get notifications when web history is deleted.
  if (web_history_) {
    web_history_service_observation_.Observe(web_history_.get());
  }

  // Get notifications when SyncService is destroyed.
  if (sync_service_) {
    sync_service_observation_.Observe(sync_service_.get());
  }
}

BrowsingHistoryService::BrowsingHistoryService() = default;

BrowsingHistoryService::~BrowsingHistoryService() {
  Shutdown();
}

void BrowsingHistoryService::WebHistoryTimeout(
    scoped_refptr<QueryHistoryState> state) {
  state->remote_status = TIMED_OUT;

  // Don't reset `web_history_request_` so we can still record histogram.
  // TODO(dubroy): Communicate the failure to the front end.
  if (!query_task_tracker_.HasTrackedTasks()) {
    AssembleAndReturnResults(std::move(state));
  }
}

void BrowsingHistoryService::QueryHistory(const std::u16string& search_text,
                                          const QueryOptions& options) {
  CancelWebHistoryRetry();

  scoped_refptr<QueryHistoryState> state =
      base::MakeRefCounted<QueryHistoryState>();
  state->search_text = search_text;
  state->original_options = options;
  state->local_end_time_for_continuation = options.end_time;
  state->remote_end_time_for_continuation = options.end_time;
  QueryHistoryInternal(std::move(state));
}

void BrowsingHistoryService::ContinueQuery(
    scoped_refptr<QueryHistoryState> state) {
  state->is_continuation = true;
  state->local_end_time_at_page_start = state->local_end_time_for_continuation;
  state->remote_end_time_at_page_start =
      state->remote_end_time_for_continuation;
  QueryHistoryInternal(std::move(state));
}

// static
bool BrowsingHistoryService::ShouldRetryWebHistory(
    const QueryHistoryState& state,
    const std::vector<HistoryEntry>& results) {
  if (!base::FeatureList::IsEnabled(kBrowsingHistoryRetryWebHistory)) {
    return false;
  }
  if (!results.empty() || !RemoteFailedOrTimedOut(state.remote_status)) {
    return false;
  }
  if (!state.is_continuation) {
    // First pages don't record `*_at_page_start`, and switching from local to
    // remote history can move `remote_end_time_for_continuation` even with no
    // results, so skip the end-time progress check below.
    return kBrowsingHistoryRetryWebHistoryEmptyFirstPage.Get();
  }
  // Look at the end times, not just whether the page is empty: an empty page
  // that still moved an end time is progress and is returned as before.
  return state.local_end_time_for_continuation ==
             state.local_end_time_at_page_start &&
         state.remote_end_time_for_continuation ==
             state.remote_end_time_at_page_start;
}

void BrowsingHistoryService::ScheduleWebHistoryRetry(
    scoped_refptr<QueryHistoryState> state) {
  if (!retry_backoff_) {
    retry_policy_ = CreateWebHistoryRetryPolicy();
    retry_backoff_ = std::make_unique<net::BackoffEntry>(&retry_policy_);
  }
  retry_backoff_->InformOfRequest(/*succeeded=*/false);
  // Local history is already used up for this query, so this only re-queries
  // Web History. Calls `QueryHistoryInternal()` (not `ContinueQuery()`) to keep
  // the end times recorded at the start of the page.
  retry_timer_.Start(
      FROM_HERE, retry_backoff_->GetTimeUntilRelease(),
      base::BindOnce(&BrowsingHistoryService::QueryHistoryInternal,
                     weak_factory_.GetWeakPtr(), std::move(state)));
}

void BrowsingHistoryService::CancelWebHistoryRetry() {
  retry_timer_.Stop();
  if (retry_backoff_) {
    retry_backoff_->Reset();
  }
}

void BrowsingHistoryService::RetryPendingWebHistoryNow() {
  // Nothing to do if no retry is waiting, e.g. because the last page made
  // progress or a request is already in flight.
  if (!retry_timer_.IsRunning()) {
    return;
  }
  CHECK(retry_backoff_);
  // Start over at the initial delay if this retry fails too.
  retry_backoff_->Reset();
  retry_timer_.FireNow();
}

void BrowsingHistoryService::QueryHistoryInternal(
    scoped_refptr<QueryHistoryState> state) {
  state->query_start_time = base::TimeTicks::Now();

  // Anything in-flight is invalid.
  query_task_tracker_.TryCancelAll();
  web_history_request_.reset();
  // Otherwise a pending timeout from a previous query would deliver its stale
  // results, and would keep this query's local results from being returned.
  if (web_history_timer_) {
    web_history_timer_->Stop();
  }
  critical_actions_weak_factory_.InvalidateWeakPtrs();

  bool should_return_results_immediately = true;
  const size_t desired_count =
      static_cast<size_t>(state->original_options.EffectiveMaxCount());

  if (local_history_) {
    if (state->local_results.size() < desired_count &&
        state->local_status != REACHED_BEGINNING) {
      CHECK_NE(state->local_status, NO_DEPENDENCY);
      should_return_results_immediately = false;
      local_history_->QueryHistory(
          state->search_text,
          OptionsWithEndTime(state->original_options,
                             state->local_end_time_for_continuation),
          base::BindOnce(&BrowsingHistoryService::QueryComplete,
                         weak_factory_.GetWeakPtr(), state),
          &query_task_tracker_);
    }
  } else {
    state->local_status = NO_DEPENDENCY;
  }

  if (web_history_ && web_history_->IsEnabled()) {
    // Test the existence of other forms of browsing history, to display the
    // privacy disclaimer in the UI. This needs to happen independently of
    // whether an actual remote history query is happening (yet).
    driver_->ShouldShowNoticeAboutOtherFormsOfBrowsingHistory(
        sync_service_, web_history_,
        base::BindOnce(
            &BrowsingHistoryService::OtherFormsOfBrowsingHistoryQueryComplete,
            weak_factory_.GetWeakPtr()));

    // If necessary, run a WebHistory query for remote history.
    if (ShouldQueryRemote(*state)) {
      // Start a timer with timeout before we make the actual query, otherwise
      // tests get confused when completion callback is run synchronously.
      web_history_timer_->Start(
          FROM_HERE, base::Seconds(kWebHistoryTimeoutSeconds),
          base::BindOnce(&BrowsingHistoryService::WebHistoryTimeout,
                         weak_factory_.GetWeakPtr(), state));

      net::PartialNetworkTrafficAnnotationTag partial_traffic_annotation =
          net::DefinePartialNetworkTrafficAnnotation("web_history_query",
                                                     "web_history_service",
                                                     R"(
            semantics {
              description:
                "If history sync is enabled, this downloads the synced "
                "history from history.google.com."
              trigger:
                "Synced history is downloaded when user opens the history "
                "page, searches on the history page, or scrolls down the "
                "history page to see more results. If a request fails or "
                "times out, it is retried with exponential backoff (up to "
                "every 4 hours) while the history page is open. This is only "
                "the case if the user is signed in and history sync is "
                "enabled."
              data:
                "The history query text (or empty strings if all results are "
                "to be fetched), the begin and end timestamps, and the maximum "
                "number of results to be fetched. The request also includes a "
                "version info token to resolve transaction conflicts, and an "
                "OAuth2 token authenticating the user."
            }
            policy {
              chrome_policy {
                SyncDisabled {
                  SyncDisabled: true
                }
              }
            })");
      should_return_results_immediately = false;
      QueryOptions options = OptionsWithEndTime(
          state->original_options, state->remote_end_time_for_continuation);
      options.max_count = desired_count - state->local_results.size();
      // If no remote results were needed, ShouldQueryRemote() should have
      // returned false and control flow wouldn't reach here.
      CHECK(options.max_count > 0);
      web_history_request_ = web_history_->QueryHistory(
          state->search_text, options,
          base::BindOnce(&BrowsingHistoryService::WebHistoryQueryComplete,
                         weak_factory_.GetWeakPtr(), state, clock_->Now()),
          partial_traffic_annotation);
    }
  } else {
    state->remote_status = NO_DEPENDENCY;
    // The notice could not have been shown, because there is no web history.
    has_synced_results_ = false;
    has_other_forms_of_browsing_history_ = false;
  }

  // If we avoid assuming delegated queries are returning asynchronous, then we
  // cannot check tracker/timer, and instead have to rely on local logic for
  // this choice. Note that in unit tests Web History returns synchronously.
  if (should_return_results_immediately) {
    AssembleAndReturnResults(std::move(state));
  }
}

void BrowsingHistoryService::GetAllAppIds() {
  if (local_history_) {
    local_history_->GetAllAppIds(
        base::BindOnce(&BrowsingHistoryService::OnGetAllAppIds,
                       weak_factory_.GetWeakPtr()),
        &query_task_tracker_);
  }
}

void BrowsingHistoryService::GetLastVisitToHostBeforeRecentNavigations(
    const std::string& host_name,
    base::OnceCallback<void(base::Time)> callback) {
  if (local_history_) {
    base::Time now = base::Time::Now();
    local_history_->GetLastVisitToHost(
        host_name, /*begin_time=*/base::Time(), /*end_time=*/now,
        VisitQuery404sPolicy::kExclude404s,
        base::BindOnce(
            &BrowsingHistoryService::OnLastVisitBeforeRecentNavigationsComplete,
            weak_factory_.GetWeakPtr(), host_name, now, std::move(callback)),
        &query_task_tracker_);
  }
}

void BrowsingHistoryService::OnLastVisitBeforeRecentNavigationsComplete(
    const std::string& host_name,
    base::Time query_start_time,
    base::OnceCallback<void(base::Time)> callback,
    HistoryLastVisitResult result) {
  if (!result.success || result.last_visit.is_null() || !local_history_) {
    std::move(callback).Run(base::Time());
    return;
  }

  base::Time end_time =
      result.last_visit < (query_start_time - base::Minutes(1))
          ? result.last_visit
          : query_start_time - base::Minutes(1);
  local_history_->GetLastVisitToHost(
      host_name, /*begin_time=*/base::Time(), end_time,
      VisitQuery404sPolicy::kExclude404s,
      base::BindOnce(
          &BrowsingHistoryService::OnLastVisitBeforeRecentNavigationsComplete2,
          weak_factory_.GetWeakPtr(), std::move(callback)),
      &query_task_tracker_);
}

void BrowsingHistoryService::OnLastVisitBeforeRecentNavigationsComplete2(
    base::OnceCallback<void(base::Time)> callback,
    HistoryLastVisitResult result) {
  std::move(callback).Run(result.last_visit);
}

void BrowsingHistoryService::RemoveVisits(
    const std::vector<BrowsingHistoryService::HistoryEntry>& items) {
  if (!driver_) {
    return;
  }

  if (delete_task_tracker_.HasTrackedTasks() || has_pending_delete_request_ ||
      !driver_->AllowHistoryDeletions()) {
    driver_->OnRemoveVisitsFailed();
    return;
  }

  base::Time now = clock_->Now();
  std::vector<ExpireHistoryArgs> expire_list;
  expire_list.reserve(items.size());

  for (const BrowsingHistoryService::HistoryEntry& entry : items) {
    // In order to ensure that visits will be deleted from the server and other
    // clients (even if they are offline), create a sync delete directive for
    // each visit to be deleted.
    sync_pb::HistoryDeleteDirectiveSpecifics delete_directive;
    sync_pb::GlobalIdDirective* global_id_directive =
        delete_directive.mutable_global_id_directive();

    ExpireHistoryArgs expire_args;
    for (const auto& [url, timestamps] : entry.all_timestamps) {
      expire_args.urls.insert(url);

      // Include every timestamp for every similar or duplicated visit.
      for (base::Time timestamp : timestamps) {
        if (expire_args.begin_time.is_null()) {
          expire_args.SetTimeRangeForOneDay(timestamp);
        }

        // The local visit time is treated as a global ID for the visit.
        global_id_directive->add_global_id(
            timestamp.ToDeltaSinceWindowsEpoch().InMicroseconds());
      }
    }

    // Set the start and end time in microseconds since the Unix epoch.
    global_id_directive->set_start_time_usec(
        (expire_args.begin_time - base::Time::UnixEpoch()).InMicroseconds());

    // Delete directives shouldn't have an end time in the future.
    base::Time end_time = std::min(expire_args.end_time, now);

    // -1 because end time in delete directives is inclusive.
    global_id_directive->set_end_time_usec(
        (end_time - base::Time::UnixEpoch()).InMicroseconds() - 1);

    expire_args.restrict_app_id = entry.app_id;

    // TODO(dubroy): Figure out the proper way to handle an error here.
    if (local_history_ && web_history_ && web_history_->IsEnabled()) {
      local_history_->ProcessLocalDeleteDirective(delete_directive);
    }

    expire_list.push_back(std::move(expire_args));
  }

  if (local_history_) {
    local_history_->ExpireHistory(
        expire_list,
        base::BindOnce(&BrowsingHistoryService::RemoveComplete,
                       weak_factory_.GetWeakPtr()),
        &delete_task_tracker_);
  }

  if (web_history_ && web_history_->IsEnabled()) {
    has_pending_delete_request_ = true;
    net::PartialNetworkTrafficAnnotationTag partial_traffic_annotation =
        net::DefinePartialNetworkTrafficAnnotation("web_history_expire",
                                                   "web_history_service",
                                                   R"(
          semantics {
            description:
              "If a user who syncs their browsing history deletes one or more "
              "history item(s), Chrome sends a request to history.google.com "
              "to execute the corresponding deletion serverside."
            trigger:
              "Deleting one or more history items form the history page."
            data:
              "The selected items represented by a URL and timestamp. The "
              "request also includes a version info token to resolve "
              "transaction conflicts, and an OAuth2 token authenticating the "
              "user."
          }
          policy {
            chrome_policy {
              AllowDeletingBrowserHistory {
                AllowDeletingBrowserHistory: false
              }
            }
          })");
    web_history_->ExpireHistory(
        expire_list,
        base::BindOnce(&BrowsingHistoryService::RemoveWebHistoryComplete,
                       weak_factory_.GetWeakPtr()),
        partial_traffic_annotation);

    base::UmaHistogramCounts1000(
        "History.RemoveVisitsFromWebHistory.EntryCount", expire_list.size());
  }

  driver_->OnRemoveVisits(expire_list);
}

// This method is called when the object is destroyed or when receiving a
// notification that the HistoryService or the SyncService are being shut
// down. Since those objects are KeyedService, it is sent before they are
// destroyed and is a strong hint that the pointer will become dangling.
// Clear all pending requests and pointers in order to reset all pointers
// and avoid keeping any dangling ones.
void BrowsingHistoryService::Shutdown() {
  delete_task_tracker_.TryCancelAll();
  web_history_request_.reset();
  web_history_timer_.reset();
  CancelWebHistoryRetry();
  critical_actions_weak_factory_.InvalidateWeakPtrs();

  history_service_observation_.Reset();
  sync_service_observation_.Reset();

  driver_ = nullptr;
  local_history_ = nullptr;
  sync_service_ = nullptr;
  device_info_tracker_ = nullptr;
  critical_action_provider_.reset();
}

// static
bool BrowsingHistoryService::ShouldQueryRemote(const QueryHistoryState& state) {
  if (state.remote_status == REACHED_BEGINNING) {
    // Finished with remote history, no point in querying any more.
    return false;
  }

  if (!CanIncludeRemoteResults(state.original_options)) {
    return false;
  }

  const size_t desired_count =
      static_cast<size_t>(state.original_options.EffectiveMaxCount());
  if (CanRetry(state.local_status)) {
    // There is more local history to query first, so don't query remote yet.
    return false;
  }
  if (state.local_results.size() + state.remote_results.size() >=
      desired_count) {
    // Already have sufficient results, no need to query more.
    return false;
  }

  return true;
}

// static
void BrowsingHistoryService::HoldbackAndPartitionResults(
    QueryHistoryState* state,
    const base::Time oldest_local,
    const base::Time oldest_remote,
    std::vector<HistoryEntry>* results) {
  // If the beginning of either source was not reached, that means there are
  // more results from that source, and the other source needs to have its data
  // held back until the former source catches up. This only sends the UI
  // history entries in the correct order. Subsequent continuation requests will
  // get the delayed entries.
  base::Time oldest_allowed = base::Time();
  // A source with more results can still return none (e.g. a local query with
  // `begin_time`). Keep its previous end time then, since a null end time would
  // restart the next query from the newest visit.
  if (state->local_status == MORE_RESULTS) {
    oldest_allowed = std::max(oldest_allowed, oldest_local);
    if (!oldest_local.is_null()) {
      state->local_end_time_for_continuation = oldest_local;
    }
  }
  if (state->remote_status == MORE_RESULTS) {
    oldest_allowed = std::max(oldest_allowed, oldest_remote);
    if (!oldest_remote.is_null()) {
      state->remote_end_time_for_continuation = oldest_remote;
    }
  } else if (CanRetry(state->remote_status) && oldest_local != base::Time()) {
    // TODO(skym): It is unclear if this is the best behavior. The UI is going
    // to behave incorrectly if out of order results are received. So to
    // guarantee that doesn't happen, use `oldest_local` for continuation
    // calls. This will result in missing history entries for the failed calls.
    // crbug.com/685866 is related to this problem.
    state->remote_end_time_for_continuation = oldest_local;
  }

  HistoryEntry search_entry;
  search_entry.time = oldest_allowed;
  auto threshold_iter =
      std::upper_bound(results->begin(), results->end(), search_entry,
                       HistoryEntry::SortByTimeDescending);

  // Everything from threshold_iter to results->end() should either be all local
  // or all remote, never a mix.
  if (threshold_iter != results->end()) {
    if (threshold_iter->entry_type == HistoryEntry::LOCAL_ENTRY) {
      state->local_results.assign(std::make_move_iterator(threshold_iter),
                                  std::make_move_iterator(results->end()));
    } else if (threshold_iter->entry_type == HistoryEntry::REMOTE_ENTRY) {
      state->remote_results.assign(std::make_move_iterator(threshold_iter),
                                   std::make_move_iterator(results->end()));
    } else {
      NOTREACHED();
    }
    results->erase(threshold_iter, results->end());
  }
}

// static
void BrowsingHistoryService::MergeDuplicateResults(
    QueryHistoryState* state,
    std::vector<HistoryEntry>* results) {
  DCHECK(state);
  DCHECK(results);
  DCHECK(results->empty());

  // Will be used later to decide if we need to hold back results. This iterates
  // through each entry and makes no assumptions about their ordering.
  base::Time oldest_local = OldestTime(state->local_results);
  base::Time oldest_remote = OldestTime(state->remote_results);

  std::vector<HistoryEntry> sorted;
  sorted.assign(std::make_move_iterator(state->local_results.begin()),
                std::make_move_iterator(state->local_results.end()));
  state->local_results.clear();
  sorted.insert(sorted.end(),
                std::make_move_iterator(state->remote_results.begin()),
                std::make_move_iterator(state->remote_results.end()));
  state->remote_results.clear();
  std::sort(sorted.begin(), sorted.end(), HistoryEntry::SortByTimeDescending);

  // Pre-reserve the size of the new vector. Since we're working with pointers
  // later on, not doing this could lead to the vector being resized and to
  // pointers to invalid locations.
  std::vector<HistoryEntry> deduped;
  deduped.reserve(sorted.size());

  // Maps a URL to the most recent entry on a particular day for
  // non-actor-initiated visits.
  std::map<GroupingKey, HistoryEntry*> non_actor_current_day_entries;
  // Same as above, but for actor-initiated visits.
  std::map<GroupingKey, HistoryEntry*> actor_current_day_entries;

  // Keeps track of the day that `*_current_day_entries` is holding
  // entries for in order to handle removing per-day duplicates.
  base::Time current_day_midnight;

  for (HistoryEntry& entry : sorted) {
    // Reset the list of found URLs when a visit from a new day is encountered.
    if (current_day_midnight != entry.time.LocalMidnight()) {
      non_actor_current_day_entries.clear();
      actor_current_day_entries.clear();
      current_day_midnight = entry.time.LocalMidnight();
    }

    auto& current_day_entries = entry.is_actor_visit
                                    ? actor_current_day_entries
                                    : non_actor_current_day_entries;
    GroupingKey key{.url = entry.url, .app_id = entry.app_id};

    // Keep this visit if it's the first visit to this URL on the current day.
    auto [it, inserted] = current_day_entries.try_emplace(key, nullptr);
    if (inserted) {
      deduped.push_back(std::move(entry));
      it->second = &deduped.back();
    } else {
      // Keep track of the timestamps of all visits to the URL on the same day.
      HistoryEntry* matching_entry = it->second;
      // Since this de-duplication logic will only be performed if the grouping
      // is disabled, the entries will only have timestamps for the same URL.
      CHECK_EQ(1u, entry.all_timestamps.size());
      CHECK(entry.all_timestamps.count(entry.url) != 0);
      matching_entry->all_timestamps[entry.url].insert(
          entry.all_timestamps[entry.url].begin(),
          entry.all_timestamps[entry.url].end());
      matching_entry->all_visit_ids.insert(matching_entry->all_visit_ids.end(),
                                           entry.all_visit_ids.begin(),
                                           entry.all_visit_ids.end());
      matching_entry->visit_times.insert(entry.visit_times.begin(),
                                         entry.visit_times.end());

      if (matching_entry->entry_type != entry.entry_type) {
        matching_entry->entry_type = HistoryEntry::COMBINED_ENTRY;
      }

      // Get first non-empty remote icon url.
      if (matching_entry->remote_icon_url_for_uma.is_empty() &&
          !entry.remote_icon_url_for_uma.is_empty()) {
        matching_entry->remote_icon_url_for_uma = entry.remote_icon_url_for_uma;
      }

      // `visit_count` and `typed_count` are per-URL lifetime totals, and every
      // entry merged here is for the same URL, so keep the larger value (remote
      // entries have 0) instead of adding them up.
      matching_entry->visit_count =
          std::max(matching_entry->visit_count, entry.visit_count);
      matching_entry->typed_count =
          std::max(matching_entry->typed_count, entry.typed_count);

      // TODO(crbug.com/481934455): Aggregate all relevant HistoryEntry fields
      // for combined entries.
    }
  }

  HoldbackAndPartitionResults(state, oldest_local, oldest_remote, &deduped);
  *results = std::move(deduped);
}

// static
std::vector<BrowsingHistoryService::HistoryEntry>
BrowsingHistoryService::GroupSimilarVisits(QueryHistoryState* state) {
  CHECK(state);

  // Will be used later to decide if we need to hold back results. This iterates
  // through each entry and makes no assumptions about their ordering.
  base::Time oldest_local = OldestTime(state->local_results);
  base::Time oldest_remote = OldestTime(state->remote_results);

  std::vector<HistoryEntry> sorted;
  sorted.assign(std::make_move_iterator(state->local_results.begin()),
                std::make_move_iterator(state->local_results.end()));
  state->local_results.clear();
  sorted.insert(sorted.end(),
                std::make_move_iterator(state->remote_results.begin()),
                std::make_move_iterator(state->remote_results.end()));
  state->remote_results.clear();
  std::sort(sorted.begin(), sorted.end(), HistoryEntry::SortByTimeDescending);

  // Pre-reserve the size of the new vector. Since we're working with pointers
  // later on, not doing this could lead to the vector being resized and to
  // pointers to invalid locations.
  std::vector<HistoryEntry> grouped;
  grouped.reserve(sorted.size());

  // A group of similar visits, along with the counts reported for each of its
  // URLs.
  struct GroupedEntry {
    raw_ptr<HistoryEntry> entry = nullptr;
    absl::flat_hash_map<GURL, UrlCounts> max_counts_per_url;
  };

  // Maps the GroupingKey to the most recent entry on a particular day for
  // non-actor-initiated visits.
  std::map<GroupingKey, GroupedEntry> non_actor_current_day_entries;
  // Same as above, but for actor-initiated visits.
  std::map<GroupingKey, GroupedEntry> actor_current_day_entries;

  // Keeps track of the day that `*_current_day_entries` is holding
  // entries for in order to handle per-day grouping.
  base::Time current_day_midnight;

  for (HistoryEntry& entry : sorted) {
    // Reset the list of found entries when a visit from a new day is
    // encountered.
    if (current_day_midnight != entry.time.LocalMidnight()) {
      non_actor_current_day_entries.clear();
      actor_current_day_entries.clear();
      current_day_midnight = entry.time.LocalMidnight();
    }

    auto& current_day_entries = entry.is_actor_visit
                                    ? actor_current_day_entries
                                    : non_actor_current_day_entries;

    // TODO(b/481272035): Use the domain name that matches the displayed domain
    // name in the UI.
    GroupingKey key{.host = entry.url.GetHost(),
                    .title = entry.title,
                    .app_id = entry.app_id};

    // Keep this visit if it's the first visit of it's kind on the current day.
    auto [it, inserted] = current_day_entries.try_emplace(key);
    GroupedEntry& group = it->second;

    // `entry` is always a single-URL entry: local and remote are queried
    // sequentially, so `HoldbackAndPartitionResults()` never holds back
    // grouped entries. If they're ever queried in parallel, hold back raw
    // entries before grouping instead (see b/579253898).
    const UrlCounts delta =
        UpdateMaxCountsAndGetDelta(entry, group.max_counts_per_url);

    if (inserted) {
      grouped.push_back(std::move(entry));
      group.entry = &grouped.back();
    } else {
      HistoryEntry* matching_entry = group.entry;

      // Merge all timestamps from the current entry into the matching entry.
      // This ensures all visits for similar URLs on the same day are tracked.
      for (const auto& [url, timestamps] : entry.all_timestamps) {
        matching_entry->all_timestamps[url].insert(timestamps.begin(),
                                                   timestamps.end());
      }
      matching_entry->all_visit_ids.insert(matching_entry->all_visit_ids.end(),
                                           entry.all_visit_ids.begin(),
                                           entry.all_visit_ids.end());
      matching_entry->visit_times.insert(entry.visit_times.begin(),
                                         entry.visit_times.end());

      if (matching_entry->entry_type != entry.entry_type) {
        matching_entry->entry_type = HistoryEntry::COMBINED_ENTRY;
      }

      // Get first non-empty remote icon url.
      if (matching_entry->remote_icon_url_for_uma.is_empty() &&
          !entry.remote_icon_url_for_uma.is_empty()) {
        matching_entry->remote_icon_url_for_uma = entry.remote_icon_url_for_uma;
      }

      matching_entry->visit_count += delta.visit_count;
      matching_entry->typed_count += delta.typed_count;

      // TODO(b/482947398): Aggregate all relevant HistoryEntry fields for
      // combined entries.
    }
  }

  HoldbackAndPartitionResults(state, oldest_local, oldest_remote, &grouped);
  return grouped;
}

void BrowsingHistoryService::QueryComplete(
    scoped_refptr<QueryHistoryState> state,
    QueryResults results) {
  std::vector<HistoryEntry>& output = state->local_results;
  output.reserve(output.size() + results.size());

  for (const auto& page : results) {
    output.emplace_back(
        HistoryEntry::LOCAL_ENTRY, page.url(), page.title(), page.visit_time(),
        std::string(), !state->search_text.empty(), page.snippet().text(),
        page.blocked_visit(), GURL(), page.visit_count(), page.typed_count(),
        page.has_actor_source(), page.app_id(), page.visit_id());
  }

  state->local_status =
      results.has_more_results() ? MORE_RESULTS : REACHED_BEGINNING;

  if (!results.has_more_results()) {
    // Exhausted the local results; continue querying to get remote results.
    // Start querying at the point where local history ends.
    base::Time expiry_treshold =
        clock_->Now() - base::Days(HistoryBackend::kExpireDaysThreshold);
    if (state->remote_end_time_for_continuation.is_null()) {
      state->remote_end_time_for_continuation = base::Time::Max();
    }
    state->remote_end_time_for_continuation =
        std::min(state->remote_end_time_for_continuation, expiry_treshold);

    // Local history isn't expired *immediately* once it goes past the expiry
    // threshold. To avoid duplicates at the switch-over point, make sure to
    // start querying only past the oldest local entry.
    if (!output.empty()) {
      state->remote_end_time_for_continuation =
          std::min(state->remote_end_time_for_continuation, OldestTime(output));
    }

    // Remote queries cover `[begin_time, remote_end_time_for_continuation)`.
    // If clamping above pushed `remote_end_time_for_continuation` to or before
    // `begin_time` (e.g. a recent time-period filter), no remote visits can
    // match, so mark remote done instead of querying an empty/inverted range.
    if (!state->original_options.begin_time.is_null() &&
        state->original_options.begin_time >=
            state->remote_end_time_for_continuation) {
      state->remote_status = REACHED_BEGINNING;
    }

    // Note: QueryHistoryInternal() checks whether a remote request is actually
    // possible and necessary, and returns immediately if not.
    QueryHistoryInternal(std::move(state));
    return;
  }

  if (!web_history_timer_->IsRunning()) {
    AssembleAndReturnResults(std::move(state));
  }
}

void BrowsingHistoryService::OnGetAllAppIds(GetAllAppIdsResult result) {
  if (driver_) {
    driver_->OnGetAllAppIds(result.app_ids);
  }
}

void BrowsingHistoryService::AssembleAndReturnResults(
    scoped_refptr<QueryHistoryState> state) {
  if (!driver_) {
    return;
  }

  // All history sources have replied or timed out, so fetching is done. Saved
  // for the History.BrowsingHistory.*Duration metrics, which are recorded once
  // the results are combined, after the critical actions lookup below.
  if (!state->query_start_time.is_null()) {
    state->fetch_duration = base::TimeTicks::Now() - state->query_start_time;
    state->query_start_time = base::TimeTicks();
  }

  if (critical_action_provider_ &&
      base::FeatureList::IsEnabled(
          critical_actions::features::kCriticalActionHistory)) {
    // Look up critical actions before combining visits, while each local
    // result still has its own visit ID, so that combining can depend on
    // which visits have critical actions. Remote (Web History) results have
    // no local visit IDs, so they have no critical actions. Local results that
    // combining holds back for the next page are looked up again with that
    // page, and only the actions of returned results are attached.
    std::vector<int64_t> visit_ids;
    for (const HistoryEntry& entry : state->local_results) {
      visit_ids.insert(visit_ids.end(), entry.all_visit_ids.begin(),
                       entry.all_visit_ids.end());
    }
    if (!visit_ids.empty()) {
      critical_actions::CriticalActionQueryOptions options;
      options.visit_ids = std::move(visit_ids);
      critical_action_provider_->GetCriticalActions(
          options,
          base::BindOnce(&BrowsingHistoryService::OnCriticalActionsComplete,
                         critical_actions_weak_factory_.GetWeakPtr(),
                         std::move(state), base::ElapsedTimer()));
      return;
    }
  }

  CombineAndReturnResults(std::move(state), /*actions_by_visit_id=*/{},
                          /*queried_critical_actions=*/false);
}

void BrowsingHistoryService::OnCriticalActionsComplete(
    scoped_refptr<QueryHistoryState> state,
    base::ElapsedTimer timer,
    std::vector<critical_actions::CriticalActionEntry> raw_actions) {
  if (!driver_) {
    return;
  }

  base::UmaHistogramTimes("HistoryPage.CriticalActionsQueryTime",
                          timer.Elapsed());

  CombineAndReturnResults(
      std::move(state),
      critical_actions::GroupCriticalActionsByVisitId(raw_actions),
      /*queried_critical_actions=*/true);
}

void BrowsingHistoryService::CombineAndReturnResults(
    scoped_refptr<QueryHistoryState> state,
    const critical_actions::CriticalActionsByVisitId& actions_by_visit_id,
    bool queried_critical_actions) {
  const base::ElapsedTimer combine_timer;
  std::vector<HistoryEntry> results;
  if (base::FeatureList::IsEnabled(kBrowsingHistorySimilarVisitsGrouping)) {
    results = GroupSimilarVisits(state.get());
  } else {
    // Always merge: Web History does not deduplicate, local results may
    // contain same-day duplicates (e.g. with `KEEP_ALL_DUPLICATES`), and
    // entries held back from the previous page may duplicate new results.
    MergeDuplicateResults(state.get(), &results);
  }
  const base::TimeDelta combine_duration = combine_timer.Elapsed();

  // A page that made no progress would only make the driver ask for the same
  // thing again. Hold it back and retry Web History with backoff. Checked
  // after grouping/merging, since those move the end times.
  if (ShouldRetryWebHistory(*state, results)) {
    ScheduleWebHistoryRetry(std::move(state));
    return;
  }
  if (retry_backoff_) {
    retry_backoff_->Reset();
  }

  RecordResultsMetrics(results, clock_->Now());

  // Fetching and combining are timed separately, and the query duration is
  // recorded as their sum, so that it never includes the critical actions
  // lookup that ran between them (recorded separately in
  // HistoryPage.CriticalActionsQueryTime). Like the results metrics above,
  // they're only recorded for pages returned to the driver, not for pages
  // superseded by a new query during the lookup.
  if (state->fetch_duration) {
    base::UmaHistogramTimes("History.BrowsingHistory.FetchDuration",
                            *state->fetch_duration);
    // Usually well under 1 ms, so recorded in microseconds.
    base::UmaHistogramMicrosecondsTimes(
        "History.BrowsingHistory.CombineDuration", combine_duration);
    base::UmaHistogramTimes("History.BrowsingHistory.QueryDuration",
                            *state->fetch_duration + combine_duration);
    state->fetch_duration.reset();
  }

  if (!actions_by_visit_id.empty()) {
    for (HistoryEntry& entry : results) {
      for (VisitID visit_id : entry.all_visit_ids) {
        auto it = actions_by_visit_id.find(visit_id);
        if (it != actions_by_visit_id.end()) {
          entry.critical_actions.insert(entry.critical_actions.end(),
                                        it->second.begin(), it->second.end());
        }
      }
      if (!entry.critical_actions.empty()) {
        base::UmaHistogramCounts100("HistoryPage.CriticalActionsPerVisitCount",
                                    entry.critical_actions.size());
      }
    }
  }

  ReturnResultsToDriver(std::move(state), results, queried_critical_actions);
}

void BrowsingHistoryService::ReturnResultsToDriver(
    scoped_refptr<QueryHistoryState> state,
    const std::vector<HistoryEntry>& results,
    bool queried_critical_actions) {
  if (!driver_) {
    return;
  }

  QueryResultsInfo info;
  info.search_text = state->search_text;
  info.reached_beginning = !CanRetry(state->local_status) &&
                           (!CanRetry(state->remote_status) ||
                            !CanIncludeRemoteResults(state->original_options));
  info.sync_timed_out = state->remote_status == TIMED_OUT;
  info.queried_critical_actions = queried_critical_actions;
  base::OnceClosure continuation =
      base::BindOnce(&BrowsingHistoryService::ContinueQuery,
                     weak_factory_.GetWeakPtr(), std::move(state));
  driver_->OnQueryComplete(results, info, std::move(continuation));
  driver_->HasOtherFormsOfBrowsingHistory(has_other_forms_of_browsing_history_,
                                          has_synced_results_);
}

// static
void BrowsingHistoryService::RecordResultsMetrics(
    const std::vector<HistoryEntry>& results,
    base::Time now) {
  // Count the number of local, remote, and combined entries, each split by
  // entries before vs after the local expiry threshold (90 days).
  const base::Time local_expiry_threshold =
      now - base::Days(HistoryBackend::kExpireDaysThreshold);
  base::flat_map<HistoryEntry::EntryType, size_t> pre_expiry_counts;
  base::flat_map<HistoryEntry::EntryType, size_t> post_expiry_counts;
  for (const HistoryEntry& entry : results) {
    if (entry.time < local_expiry_threshold) {
      ++pre_expiry_counts[entry.entry_type];
    } else {
      ++post_expiry_counts[entry.entry_type];
    }
  }

  // Note: The histogram max of 150 is chosen to match `RESULTS_PER_PAGE` from
  // chrome/browser/resources/history/constants.ts and `kMaxQueryCount` from
  // chrome/browser/android/history/browsing_history_bridge.cc.
  base::UmaHistogramCustomCounts(
      "History.BrowsingHistoryResult.LocalOnly.PreExpiryThreshold",
      pre_expiry_counts[HistoryEntry::LOCAL_ENTRY], 0, 150, 50);
  base::UmaHistogramCustomCounts(
      "History.BrowsingHistoryResult.LocalOnly.PostExpiryThreshold",
      post_expiry_counts[HistoryEntry::LOCAL_ENTRY], 0, 150, 50);
  base::UmaHistogramCustomCounts(
      "History.BrowsingHistoryResult.RemoteOnly.PreExpiryThreshold",
      pre_expiry_counts[HistoryEntry::REMOTE_ENTRY], 0, 150, 50);
  base::UmaHistogramCustomCounts(
      "History.BrowsingHistoryResult.RemoteOnly.PostExpiryThreshold",
      post_expiry_counts[HistoryEntry::REMOTE_ENTRY], 0, 150, 50);
  base::UmaHistogramCustomCounts(
      "History.BrowsingHistoryResult.Combined.PreExpiryThreshold",
      pre_expiry_counts[HistoryEntry::COMBINED_ENTRY], 0, 150, 50);
  base::UmaHistogramCustomCounts(
      "History.BrowsingHistoryResult.Combined.PostExpiryThreshold",
      post_expiry_counts[HistoryEntry::COMBINED_ENTRY], 0, 150, 50);

  RecordDuplicateVisitsCount(results);
}

// static
void BrowsingHistoryService::RecordDuplicateVisitsCount(
    const std::vector<HistoryEntry>& results) {
  int duplicate_visits_count = 0;
  for (const HistoryEntry& entry : results) {
    for (const auto& [url, timestamps] : entry.all_timestamps) {
      // Omit the timestamp for the entry itself from the duplicate count.
      url == entry.url ? duplicate_visits_count += timestamps.size() - 1
                        : duplicate_visits_count += timestamps.size();
    }
  }

  // Note: The histogram max of 150 is chosen to match `RESULTS_PER_PAGE` from
  // chrome/browser/resources/history/constants.ts and `kMaxQueryCount` from
  // chrome/browser/android/history/browsing_history_bridge.cc.
#if BUILDFLAG(IS_IOS)
  // TODO(crbug.com/581328417): iOS: switch to KEEP_ALL_DUPLICATES, record
  // DuplicateVisitsCount2 and remove DuplicateVisitsCount.
  base::UmaHistogramCustomCounts(
      "History.BrowsingHistoryResult.DuplicateVisitsCount",
      duplicate_visits_count, 0, 150, 50);
#else
  // Desktop (chrome://history) and Android use
  // `QueryOptions::KEEP_ALL_DUPLICATES`, so all duplicates are counted here
  // rather than some being removed by the DB.
  base::UmaHistogramCustomCounts(
      "History.BrowsingHistoryResult.DuplicateVisitsCount2",
      duplicate_visits_count, 0, 150, 50);
#endif
}

void BrowsingHistoryService::WebHistoryQueryComplete(
    scoped_refptr<QueryHistoryState> state,
    base::Time start_time,
    WebHistoryService::Request* request,
    base::optional_ref<const WebHistoryService::QueryHistoryResult>
        query_history_result) {
  // If the response came in too late, do nothing.
  // TODO(dubroy): Maybe show a banner, and prompt the user to reload?
  if (!web_history_timer_->IsRunning()) {
    return;
  }
  web_history_timer_->Stop();
  web_history_request_.reset();

  if (query_history_result.has_value()) {
    has_synced_results_ = true;

    state->remote_results.reserve(state->remote_results.size() +
                                  query_history_result->visits.size());
    const std::string hostname_suffix =
        base::ToLowerASCII(state->original_options.hostname_suffix);
    for (const WebHistoryService::QueryHistoryResult::Visit& visit :
         query_history_result->visits) {
      if (!hostname_suffix.empty()) {
        // Do post filtering to skip entries that do not have the correct
        // hostname.
        if (!visit.url.DomainIs(hostname_suffix)) {
          continue;
        }
      }

      // Ignore any URLs that should not be shown in the history page.
      if (driver_->ShouldHideWebHistoryUrl(visit.url)) {
        continue;
      }

      state->remote_results.emplace_back(
          HistoryEntry::REMOTE_ENTRY, visit.url, base::UTF8ToUTF16(visit.title),
          visit.timestamp, visit.client_id, !state->search_text.empty(),
          std::u16string(),
          /*blocked_visit=*/false, visit.favicon_url, 0, 0,
          /*is_actor_visit=*/false,
          /*app_id=*/std::nullopt,
          /*visit_id=*/kInvalidVisitID);
    }
    state->remote_status = query_history_result->has_more_results
                               ? MORE_RESULTS
                               : REACHED_BEGINNING;
  } else {
    has_synced_results_ = false;
    state->remote_status = FAILURE;
  }

  if (!query_task_tracker_.HasTrackedTasks()) {
    AssembleAndReturnResults(std::move(state));
  }
}

void BrowsingHistoryService::OtherFormsOfBrowsingHistoryQueryComplete(
    bool found_other_forms_of_browsing_history) {
  if (driver_) {
    has_other_forms_of_browsing_history_ =
        found_other_forms_of_browsing_history;
    driver_->HasOtherFormsOfBrowsingHistory(
        has_other_forms_of_browsing_history_, has_synced_results_);
  }
}

void BrowsingHistoryService::RemoveComplete() {
  // Notify the driver that the deletion request is complete, but only if
  // web history delete request is not still pending.
  if (!has_pending_delete_request_ && driver_) {
    driver_->OnRemoveVisitsComplete();
  }
}

void BrowsingHistoryService::RemoveWebHistoryComplete(bool success) {
  has_pending_delete_request_ = false;
  // TODO(dubroy): Should we handle failure somehow? Delete directives will
  // ensure that the visits are eventually deleted, so maybe it's not necessary.
  if (!delete_task_tracker_.HasTrackedTasks()) {
    RemoveComplete();
  }
}

void BrowsingHistoryService::OnSyncShutdown(syncer::SyncService* sync) {
  // BrowsingHistoryService is not a KeyedService but it stores pointer
  // to a few KeyedService. As OnSyncShutdown(...) is called when the
  // SyncService is shutdown, it is a good hint the other KeyedServices
  // will also be destroyed, so call Shutdown() now.
  Shutdown();
}

void BrowsingHistoryService::OnHistoryDeletions(
    HistoryService* history_service,
    const DeletionInfo& deletion_info) {
  // Old visits may expire automatically every few minutes. Automatic
  // expirations shouldn't reload the UI and reset the scroll position.
  if (deletion_info.is_from_expiration()) {
    return;
  }
  // TODO(calamity): Only ignore history deletions when they are actually
  // initiated by us, rather than ignoring them whenever we are deleting.
  if (!delete_task_tracker_.HasTrackedTasks() && driver_) {
    driver_->HistoryDeleted();
  }
}

void BrowsingHistoryService::HistoryServiceBeingDeleted(
    HistoryService* history_service) {
  // BrowsingHistoryService is not a KeyedService but it stores pointer
  // to a few KeyedService. As HistoryServiceBeingDeleted(...) is called
  // when the HistoryService is shutdown, it is a good hint the other
  // KeyedServices will also be destroyed, so call Shutdown() now.
  Shutdown();
}

void BrowsingHistoryService::OnWebHistoryDeleted() {
  // TODO(calamity): Only ignore web history deletions when they are actually
  // initiated by us, rather than ignoring them whenever we are deleting.
  if (!has_pending_delete_request_ && driver_) {
    driver_->HistoryDeleted();
  }
}

std::vector<BrowsingHistoryService::ClientGroup>
BrowsingHistoryService::GetSyncedDevicesForFiltering() const {
  if (!IsBrowsingHistoryFilterByDeviceEnabled()) {
    return {};
  }

  if (!device_info_tracker_) {
    return {};
  }

  if (!sync_service_ ||
      !(sync_service_->GetUserSettings()->GetSelectedTypes().Has(
          syncer::UserSelectableType::kHistory))) {
    return {};
  }

  std::vector<const syncer::DeviceInfo*> synced_devices =
      device_info_tracker_->GetAllChromeDeviceInfo();

  base::flat_map<std::pair<std::string, bool>, std::vector<std::string>>
      deduplicated_devices;

  std::vector<std::string> device_names =
      syncer::GetDeviceDisplayNames(synced_devices);

  for (size_t i = 0; i < synced_devices.size(); ++i) {
    const syncer::DeviceInfo* device_info = synced_devices[i];
    deduplicated_devices[{device_names[i],
                          device_info_tracker_->IsRecentLocalCacheGuid(
                              device_info->guid())}]
        .push_back(device_info->guid());
  }

  return base::ToVector(deduplicated_devices, [&deduplicated_devices](
                                                  auto& pair) {
    const auto& [device_name, is_local_device] = pair.first;
    bool has_duplicate_name =
        is_local_device && deduplicated_devices.contains({device_name, false});
    std::string name =
        has_duplicate_name
            ? l10n_util::GetStringFUTF8(IDS_HISTORY_DEVICE_FILTER_LOCAL_DEVICE,
                                        base::UTF8ToUTF16(device_name))
            : device_name;
    if (is_local_device) {
      // Local visits are stored with an empty `originator_cache_guid`.
      pair.second.push_back("");
    }
    return ClientGroup{.name = std::move(name),
                       .is_local_device = is_local_device,
                       .client_ids = std::move(pair.second)};
  });
}

}  // namespace history
