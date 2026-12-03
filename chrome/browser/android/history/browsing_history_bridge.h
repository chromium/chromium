// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ANDROID_HISTORY_BROWSING_HISTORY_BRIDGE_H_
#define CHROME_BROWSER_ANDROID_HISTORY_BROWSING_HISTORY_BRIDGE_H_

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/android/scoped_java_ref.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "chrome/browser/history/profile_based_browsing_history_driver.h"

using base::android::JavaRef;

class TabAndroid;

// The bridge for fetching browsing history information for the Android
// history UI. This queries the history::BrowsingHistoryService and listens
// for callbacks.
class BrowsingHistoryBridge : public ProfileBasedBrowsingHistoryDriver {
 public:
  explicit BrowsingHistoryBridge(JNIEnv* env,
                                 const JavaRef<jobject>& obj,
                                 Profile* profile);

  BrowsingHistoryBridge(const BrowsingHistoryBridge&) = delete;
  BrowsingHistoryBridge& operator=(const BrowsingHistoryBridge&) = delete;

  ~BrowsingHistoryBridge() override;

  // Queries history matching `query` and the given filters. `begin_time_ms`
  // (inclusive) and `end_time_ms` (exclusive) restrict the visit time in
  // milliseconds since the Unix epoch; 0 means unbounded.
  void QueryHistory(JNIEnv* env,
                    const JavaRef<jobject>& j_result_obj,
                    const std::u16string& query,
                    const std::optional<std::string>& app_id,
                    const std::optional<std::string>& hostname_suffix,
                    const std::vector<std::string>& client_ids,
                    bool include_user_visits,
                    bool include_actor_visits,
                    int64_t begin_time_ms,
                    int64_t end_time_ms);

  void QueryHistoryContinuation(JNIEnv* env,
                                const JavaRef<jobject>& j_result_obj);

  void RetryPendingWebHistoryNow();

  void GetAllAppIds();

  std::vector<history::BrowsingHistoryService::ClientGroup> GetAllClients();

  void GetLastVisitToHostBeforeRecentNavigations(
      const std::string& host_name,
      const JavaRef<jobject>& jcallback_);

  // Adds a HistoryEntry with the primary `url`, `app_id`, and
  // `native_timestamps_map` (mapping URLs, including any grouped similar visit
  // URLs, to their visit timestamps) to the list of items being removed. The
  // removal will not be committed until `RemoveItems()` is called.
  void MarkItemForRemoval(
      const GURL& url,
      const std::optional<std::string>& app_id,
      const std::map<GURL, std::vector<int64_t>>& native_timestamps_map);

  // Removes all items that have been marked for removal through
  // ::markItemForRemoval().
  void RemoveItems();

  // Opens the Gemini conversation associated with `critical_action_id` in Glic
  // and passes the resulting `critical_actions::OpenConversationResult` int
  // value to `j_callback`.
  void OpenCriticalActionConversation(const std::string& critical_action_id,
                                      TabAndroid* tab,
                                      const JavaRef<jobject>& j_callback);

  // Queries `HistoryService` for the cached page title associated with `url` in
  // `profile`, invoking `callback` with the UTF-8 page title (or an empty
  // string if unavailable).
  static void GetPageTitleForUrl(
      Profile* profile,
      const GURL& url,
      base::OnceCallback<void(const std::string&)> callback);

  // BrowsingHistoryDriver implementation.
  void OnQueryComplete(
      const std::vector<history::BrowsingHistoryService::HistoryEntry>& results,
      const history::BrowsingHistoryService::QueryResultsInfo&
          query_results_info,
      base::OnceClosure continuation_closure) override;
  void OnRemoveVisitsComplete() override;
  void OnRemoveVisitsFailed() override;
  void HistoryDeleted() override;
  void HasOtherFormsOfBrowsingHistory(
      bool has_other_forms, bool has_synced_results) override;
  void OnGetAllAppIds(const std::vector<std::string>& app_ids) override;

  // ProfileBasedBrowsingHistoryDriver implementation.
  Profile* GetProfile() override;

 private:
  std::unique_ptr<history::BrowsingHistoryService> browsing_history_service_;
  base::android::ScopedJavaGlobalRef<jobject> j_history_service_obj_;
  base::android::ScopedJavaGlobalRef<jobject> j_query_result_obj_;

  std::vector<history::BrowsingHistoryService::HistoryEntry> items_to_remove_;

  raw_ptr<Profile> profile_;

  base::OnceClosure query_history_continuation_;
};

#endif  // CHROME_BROWSER_ANDROID_HISTORY_BROWSING_HISTORY_BRIDGE_H_
