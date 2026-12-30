// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ANDROID_USAGE_STATS_USAGE_STATS_BRIDGE_H_
#define CHROME_BROWSER_ANDROID_USAGE_STATS_USAGE_STATS_BRIDGE_H_

#include <memory>
#include <string>
#include <vector>

#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/android/chrome_jni_headers/UsageStatsBridge_shared_jni.h"
#include "chrome/browser/android/usage_stats/usage_stats_database.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/browser/history_service_observer.h"
#include "third_party/jni_zero/jni_zero.h"

namespace history {
class HistoryService;
}

namespace user_prefs {
class PrefRegistrySyncable;
}

namespace usage_stats {

using jni_zero::JavaRef;
using jni_zero::ScopedJavaGlobalRef;

/* Native counterpart of UsageStatsBridge.java. Holds non-owning pointers to
 * native implementation to which operations are delegated. This bridge is
 * instantiated, owned, and destroyed from Java.
 */
class UsageStatsBridge : public history::HistoryServiceObserver {
 public:
  explicit UsageStatsBridge(
      std::unique_ptr<UsageStatsDatabase> usage_stats_database,
      Profile* profile,
      JavaRef<JUsageStatsBridge> j_this);

  UsageStatsBridge(const UsageStatsBridge&) = delete;
  UsageStatsBridge& operator=(const UsageStatsBridge&) = delete;

  ~UsageStatsBridge() override;

  void Destroy();

  void GetAllEvents(
      JavaRef<JCallback<JList<JWebsiteEventProtos_WebsiteEvent>>> j_callback);

  void QueryEventsInRange(
      const int64_t j_start,
      const int64_t j_end,
      JavaRef<JCallback<JList<JWebsiteEventProtos_WebsiteEvent>>> j_callback);

  void AddEvents(const std::vector<std::string>& serialized_events,
                 base::OnceCallback<void(bool)> callback);

  void DeleteAllEvents(base::OnceCallback<void(bool)> callback);

  void DeleteEventsInRange(const int64_t j_start,
                           const int64_t j_end,
                           base::OnceCallback<void(bool)> callback);

  void DeleteEventsWithMatchingDomains(std::vector<std::string>&& domains,
                                       base::OnceCallback<void(bool)> callback);

  void GetAllSuspensions(
      base::OnceCallback<void(const std::vector<std::string>&)> callback);

  void SetSuspensions(std::vector<std::string>&& domains,
                      base::OnceCallback<void(bool)> callback);

  void GetAllTokenMappings(
      base::OnceCallback<void(const UsageStatsDatabase::TokenMap&)> callback);

  void SetTokenMappings(UsageStatsDatabase::TokenMap&& mappings,
                        base::OnceCallback<void(bool)> callback);

  // Overridden from history::HistoryServiceObserver.
  void OnHistoryDeletions(history::HistoryService* history_service,
                          const history::DeletionInfo& deletion_info) override;
  void HistoryServiceBeingDeleted(
      history::HistoryService* history_service) override;

  static void RegisterProfilePrefs(user_prefs::PrefRegistrySyncable* registry);

 private:
  void OnGetEventsDone(
      ScopedJavaGlobalRef<JCallback<JList<JWebsiteEventProtos_WebsiteEvent>>>
          callback,
      UsageStatsDatabase::Error error,
      std::vector<WebsiteEvent> events);

  void OnGetAllSuspensionsDone(
      base::OnceCallback<void(const std::vector<std::string>&)> callback,
      UsageStatsDatabase::Error error,
      std::vector<std::string> suspensions);

  void OnGetAllTokenMappingsDone(
      base::OnceCallback<void(const UsageStatsDatabase::TokenMap&)> callback,
      UsageStatsDatabase::Error error,
      UsageStatsDatabase::TokenMap mappings);

  void OnUpdateDone(base::OnceCallback<void(bool)> callback,
                    UsageStatsDatabase::Error error);

  std::unique_ptr<UsageStatsDatabase> usage_stats_database_;

  raw_ptr<Profile> profile_;

  ScopedJavaGlobalRef<JUsageStatsBridge> j_this_;

  base::ScopedObservation<history::HistoryService,
                          history::HistoryServiceObserver>
      scoped_history_service_observer_{this};

  base::WeakPtrFactory<UsageStatsBridge> weak_ptr_factory_{this};
};

}  // namespace usage_stats

#endif  // CHROME_BROWSER_ANDROID_USAGE_STATS_USAGE_STATS_BRIDGE_H_
