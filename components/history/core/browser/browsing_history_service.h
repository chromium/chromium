// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_HISTORY_CORE_BROWSER_BROWSING_HISTORY_SERVICE_H_
#define COMPONENTS_HISTORY_CORE_BROWSER_BROWSING_HISTORY_SERVICE_H_

#include <stdint.h>

#include <memory>
#include <set>
#include <string>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/functional/callback_forward.h"
#include "base/gtest_prod_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/task/cancelable_task_tracker.h"
#include "base/time/clock.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "base/timer/timer.h"
#include "base/values.h"
#include "components/critical_actions/core/browser/critical_action_history_utils.h"
#include "components/critical_actions/core/browser/critical_action_types.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/browser/history_service_observer.h"
#include "components/history/core/browser/url_row.h"
#include "components/history/core/browser/web_history_service.h"
#include "components/history/core/browser/web_history_service_observer.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_service_observer.h"
#include "components/sync_device_info/device_info_tracker.h"
#include "net/base/backoff_entry.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "url/gurl.h"

FORWARD_DECLARE_TEST(BrowsingHistoryHandlerTest, ObservingWebHistoryDeletions);

namespace critical_actions {
class CriticalActionProvider;
}  // namespace critical_actions

namespace history {

class BrowsingHistoryDriver;
class QueryResults;
struct QueryOptions;

// Interacts with HistoryService, WebHistoryService, and SyncService to query
// history and provide results to the associated BrowsingHistoryDriver.
class BrowsingHistoryService : public HistoryServiceObserver,
                               public WebHistoryServiceObserver,
                               public syncer::SyncServiceObserver {
 public:
  // Represents a history entry to be shown to the user, representing either
  // a local or remote visit. A single entry can represent multiple visits,
  // since only the most recent visit on a particular day is shown.
  struct HistoryEntry {
    // Values indicating whether an entry represents only local visits, only
    // remote visits, or a mixture of both.
    enum EntryType {
      EMPTY_ENTRY = 0,
      LOCAL_ENTRY,
      REMOTE_ENTRY,
      COMBINED_ENTRY
    };

    HistoryEntry(EntryType type,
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
                 history::VisitID visit_id);
    HistoryEntry();
    HistoryEntry(const HistoryEntry& other);
    virtual ~HistoryEntry();

    // Comparison function for sorting HistoryEntries from newest to oldest.
    static bool SortByTimeDescending(const HistoryEntry& entry1,
                                     const HistoryEntry& entry2);

    // The type of visits this entry represents: local, remote, or both.
    EntryType entry_type;

    GURL url;

    std::u16string title;  // Title of the entry. May be empty.

    // The time of the entry. Usually this will be the time of the most recent
    // visit to `url` on a particular day as defined in the local timezone.
    base::Time time;

    // The sync ID of the client on which the most recent visit occurred.
    std::string client_id;

    // Timestamps of all local or remote visits to this or similar URLs on the
    // same day. Similar URLs are ones with matching title and host.
    absl::flat_hash_map<GURL, std::set<base::Time>> all_timestamps;

    // If true, this entry is a search result.
    bool is_search_result;

    // The entry's search snippet, if this entry is a search result.
    std::u16string snippet;

    // Whether this entry was blocked when it was attempted.
    bool blocked_visit;

    // Optional parameter used to plumb footprints associated icon url.
    GURL remote_icon_url_for_uma;

    // Total number of times this URL has been visited.
    int visit_count = 0;

    // Number of times this URL has been manually entered in the URL bar.
    int typed_count = 0;

    // Whether the visit is actor-initiated.
    bool is_actor_visit = false;

    // ID of the app this entry was generated for. Set to a non-null value
    // on Android only.
    std::optional<std::string> app_id;

    // All visit IDs in the local database represented by this entry (including
    // synced visits).
    std::vector<history::VisitID> all_visit_ids;

    // Time of each visit in `all_visit_ids`, keyed by visit ID. Lets
    // chrome://history list each visit's critical actions under that visit's
    // own time when several same-day visits are merged into one entry.
    // TODO(crbug.com/595528329): Remove once separate visits are no longer
    // merged into one entry.
    base::flat_map<history::VisitID, base::Time> visit_times;

    // Critical actions performed during any of the visits represented by this
    // entry, deduplicated and ordered by visit and timestamp (latest first).
    // Populated only when `critical_actions::features::kCriticalActionHistory`
    // is enabled.
    std::vector<critical_actions::CriticalActionEntry> critical_actions;
  };

  // Contains information about a completed history query.
  struct QueryResultsInfo {
    ~QueryResultsInfo();

    // The query search text.
    std::u16string search_text;

    // Whether this query reached the end of all results, or if there are more
    // history entries that can be fetched through paging.
    bool reached_beginning = false;

    // Whether the last call to Web History timed out.
    bool sync_timed_out = false;

    // Whether critical actions were queried from the database for these
    // results. Used by drivers (e.g. `BrowsingHistoryHandler`) to record
    // query-latency metrics split by whether a critical action lookup ran.
    bool queried_critical_actions = false;
  };

  // Represents a physical device by grouping sync IDs of clients that share a
  // name and is_local status.
  struct ClientGroup {
    std::string name;
    bool is_local_device = false;
    std::vector<std::string> client_ids;
  };

  // `critical_action_provider` may be null if critical actions are not needed.
  BrowsingHistoryService(
      BrowsingHistoryDriver* driver,
      HistoryService* local_history,
      WebHistoryService* web_history,
      syncer::SyncService* sync_service,
      syncer::DeviceInfoTracker* device_info_tracker,
      critical_actions::CriticalActionProvider* critical_action_provider);

  BrowsingHistoryService(const BrowsingHistoryService&) = delete;
  BrowsingHistoryService& operator=(const BrowsingHistoryService&) = delete;

  ~BrowsingHistoryService() override;

  // Starts a new query with the given parameters. When
  // `kBrowsingHistoryRetryWebHistory` is enabled, a page that made no progress
  // because Web History failed or timed out (including an empty first page) may
  // be held back and retried with exponential backoff until Web History
  // succeeds, a new query starts, or `Shutdown()` runs.
  virtual void QueryHistory(const std::u16string& search_text,
                            const QueryOptions& options);

  // If a retry of a failed Web History request is waiting for the current
  // query, resets the backoff and runs the retry right away. Otherwise does
  // nothing. Results arrive through the driver's pending request. Call this
  // only in response to a user action (e.g. scrolling), never from automatic
  // loading, so that automatic requests still wait out the backoff delay.
  virtual void RetryPendingWebHistoryNow();

  // Fetch all the app IDs used in the database.
  void GetAllAppIds();

  // Callback invoked when the app ID fetching task is completed.
  void OnGetAllAppIds(GetAllAppIdsResult result);

  // Gets a version of the last time any webpage on the given host was visited,
  // by using the min("last navigation time", x minutes ago) as the upper bound
  // of the GetLastVisitToHost query. This is done in order to provide the user
  // with a more useful sneak peak into their navigation history, by excluding
  // the site(s) they were just on.
  void GetLastVisitToHostBeforeRecentNavigations(
      const std::string& host_name,
      base::OnceCallback<void(base::Time)> callback);

  // Removes `items` from history.
  // TODO(tommycli): Update this API to take only URLs and timestamps, because
  // callers only have that information, and only that information is used by
  // the actual implementation.
  void RemoveVisits(const std::vector<HistoryEntry>& items);

  // Returns synced clients deduplicated by a combination of the name and
  // is_local status.
  virtual std::vector<ClientGroup> GetSyncedDevicesForFiltering() const;

 protected:
  // Constructor that allows specifying more dependencies for unit tests.
  BrowsingHistoryService(
      BrowsingHistoryDriver* driver,
      HistoryService* local_history,
      WebHistoryService* web_history,
      syncer::SyncService* sync_service,
      std::unique_ptr<base::OneShotTimer> web_history_timer,
      syncer::DeviceInfoTracker* device_info_tracker,
      critical_actions::CriticalActionProvider* critical_action_provider);
  // Should be used only for tests when mocking the service.
  BrowsingHistoryService();

 private:
  FRIEND_TEST_ALL_PREFIXES(::BrowsingHistoryHandlerTest,
                           ObservingWebHistoryDeletions);

  // Used to hold and track query state between asynchronous calls.
  struct QueryHistoryState;

  // Used for grouping/merging similar history entries.
  // Depending on the algorithm, some fields might be unused and left empty.
  struct GroupingKey {
    GURL url;
    std::string host;
    std::u16string title;
    std::optional<std::string> app_id;

    auto operator<=>(const GroupingKey& other) const = default;
  };

  // Prepare the object for shutdown, clearing all pending requests, and
  // resetting member variables pointing to other objects that may soon
  // be destroyed.
  void Shutdown();

  static bool ShouldQueryRemote(const QueryHistoryState& state);

  // Moves results from `state` into `results`, merging both remote and local
  // results together and maintaining reverse chronological order. Any results
  // with the same URL will be merged together for each day. Often holds back
  // some results in `state` from one of the two sources to ensure that they're
  // always returned to the driver in correct order. This function also updates
  // the end times in `state` for both sources that the next query should be
  // made against.
  static void MergeDuplicateResults(QueryHistoryState* state,
                                    std::vector<HistoryEntry>* results);

  // Merges both remote and local results together from `state` while
  // maintaining reverse chronological order and returns the final results. Any
  // results with the same host and title will be merged together for each day.
  // Often holds back some results in `state` from one of the two sources to
  // ensure that they're always returned to the driver in correct order. This
  // function also updates the end times in `state` for both sources that the
  // next query should be made against.
  static std::vector<HistoryEntry> GroupSimilarVisits(QueryHistoryState* state);

  // Holds back some results in `state` from one of the two sources to ensure
  // that they're always returned to the driver in correct order. This function
  // also updates the end times in `state` for both sources that the next query
  // should be made against.
  static void HoldbackAndPartitionResults(QueryHistoryState* state,
                                          const base::Time oldest_local,
                                          const base::Time oldest_remote,
                                          std::vector<HistoryEntry>* results);

  // Core implementation of history querying.
  void QueryHistoryInternal(scoped_refptr<QueryHistoryState> state);

  // Entry point for a continuation requested by the driver. Records the end
  // times at the start of the page, so that a continuation that made no
  // progress can be detected, then calls `QueryHistoryInternal()`.
  void ContinueQuery(scoped_refptr<QueryHistoryState> state);

  // Returns whether the page in `state` should be held back and Web History
  // retried instead of returning `results` to the driver.
  static bool ShouldRetryWebHistory(const QueryHistoryState& state,
                                    const std::vector<HistoryEntry>& results);

  // Schedules a retry of the Web History request for `state` with backoff.
  void ScheduleWebHistoryRetry(scoped_refptr<QueryHistoryState> state);

  // Cancels a pending Web History retry, if any, and resets the backoff.
  void CancelWebHistoryRetry();

  // Callback from the history system when a history query has completed.
  void QueryComplete(scoped_refptr<QueryHistoryState> state,
                     QueryResults results);

  // Callback from the history system when the last visit query has completed.
  // May need to do a second query based on the results.
  void OnLastVisitBeforeRecentNavigationsComplete(
      const std::string& host_name,
      base::Time query_start_time,
      base::OnceCallback<void(base::Time)> callback,
      HistoryLastVisitResult result);

  // Callback from the history system when the last visit query has completed
  // the second time.
  void OnLastVisitBeforeRecentNavigationsComplete2(
      base::OnceCallback<void(base::Time)> callback,
      HistoryLastVisitResult result);

  // Fetches critical actions for the local results in `state` if applicable,
  // then combines the results and returns them to the `BrowsingHistoryDriver`
  // (see `CombineAndReturnResults()`).
  void AssembleAndReturnResults(scoped_refptr<QueryHistoryState> state);

  // Callback invoked when critical actions for the local results in `state`
  // have been fetched. `timer` was started right before the fetch.
  void OnCriticalActionsComplete(
      scoped_refptr<QueryHistoryState> state,
      base::ElapsedTimer timer,
      std::vector<critical_actions::CriticalActionEntry> raw_actions);

  // Merges/groups the query results from the local history database and the
  // history server (see `GroupSimilarVisits()` and `MergeDuplicateResults()`),
  // attaches `actions_by_visit_id` to them, and returns them to the
  // `BrowsingHistoryDriver`, unless Web History should be retried.
  void CombineAndReturnResults(
      scoped_refptr<QueryHistoryState> state,
      const critical_actions::CriticalActionsByVisitId& actions_by_visit_id,
      bool queried_critical_actions);

  // Sends the assembled `results` (with any critical actions attached) to
  // `driver_`.
  void ReturnResultsToDriver(scoped_refptr<QueryHistoryState> state,
                             const std::vector<HistoryEntry>& results,
                             bool queried_critical_actions);

  // Records the metrics for results.
  static void RecordResultsMetrics(const std::vector<HistoryEntry>& results,
                                   base::Time now);

  // Records the number of duplicate visits removed from a history query.
  static void RecordDuplicateVisitsCount(
      const std::vector<HistoryEntry>& results);

  // Callback from `web_history_timer_` when a response from web history has
  // not been received in time.
  void WebHistoryTimeout(scoped_refptr<QueryHistoryState> state);

  // Callback from the WebHistoryService when a query has completed.
  void WebHistoryQueryComplete(
      scoped_refptr<QueryHistoryState> state,
      base::Time start_time,
      WebHistoryService::Request* request,
      base::optional_ref<const WebHistoryService::QueryHistoryResult> results);

  // Callback telling us whether other forms of browsing history were found
  // on the history server.
  void OtherFormsOfBrowsingHistoryQueryComplete(
      bool found_other_forms_of_browsing_history);

  // Callback from the history system when visits were deleted.
  void RemoveComplete();

  // Callback from history server when visits were deleted.
  void RemoveWebHistoryComplete(bool success);

  // SyncServiceObserver implementation.
  void OnSyncShutdown(syncer::SyncService* sync) override;

  // HistoryServiceObserver implementation.
  void OnHistoryDeletions(HistoryService* history_service,
                          const DeletionInfo& deletion_info) override;
  void HistoryServiceBeingDeleted(HistoryService* history_service) override;

  // WebHistoryServiceObserver implementation.
  void OnWebHistoryDeleted() override;

  // Tracker for search requests to the history service.
  base::CancelableTaskTracker query_task_tracker_;

  // The currently-executing request for synced history results.
  // Deleting the request will cancel it.
  std::unique_ptr<WebHistoryService::Request> web_history_request_;

  // True if there is a pending delete requests to the web service.
  bool has_pending_delete_request_ = false;

  // Tracker for delete requests to the history service.
  base::CancelableTaskTracker delete_task_tracker_;

  // Timer used to implement a timeout on a Web History response.
  std::unique_ptr<base::OneShotTimer> web_history_timer_;

  // Backoff policy and state for retrying failed Web History requests.
  // Created on first use. `retry_policy_` must outlive `retry_backoff_`.
  net::BackoffEntry::Policy retry_policy_;
  std::unique_ptr<net::BackoffEntry> retry_backoff_;

  // Runs the pending Web History retry, if any. Owns the bound query state.
  base::OneShotTimer retry_timer_;

  // HistoryService (local history) observer.
  base::ScopedObservation<HistoryService, HistoryServiceObserver>
      history_service_observation_{this};

  // WebHistoryService (synced history) observer.
  base::ScopedObservation<WebHistoryService, WebHistoryServiceObserver>
      web_history_service_observation_{this};

  // SyncService observer listens to destruction of the SyncService.
  base::ScopedObservation<syncer::SyncService, syncer::SyncServiceObserver>
      sync_service_observation_{this};

  // Whether the last call to Web History returned synced results.
  bool has_synced_results_ = false;

  // Whether there are other forms of browsing history on the history server.
  bool has_other_forms_of_browsing_history_ = false;

  raw_ptr<BrowsingHistoryDriver, DanglingUntriaged> driver_;

  raw_ptr<HistoryService> local_history_;

  raw_ptr<WebHistoryService> web_history_;

  raw_ptr<syncer::SyncService> sync_service_;

  raw_ptr<syncer::DeviceInfoTracker> device_info_tracker_ = nullptr;

  base::WeakPtr<critical_actions::CriticalActionProvider>
      critical_action_provider_;

  // The clock used to vend times.
  std::unique_ptr<base::Clock> clock_;

  base::WeakPtrFactory<BrowsingHistoryService> weak_factory_{this};

  // Separate factory for in-flight critical action queries so starting a new
  // history query cancels stale critical action callbacks without cancelling
  // unrelated callbacks (e.g. RemoveVisits or GetAllAppIds).
  base::WeakPtrFactory<BrowsingHistoryService> critical_actions_weak_factory_{
      this};
};

}  // namespace history

#endif  // COMPONENTS_HISTORY_CORE_BROWSER_BROWSING_HISTORY_SERVICE_H_
