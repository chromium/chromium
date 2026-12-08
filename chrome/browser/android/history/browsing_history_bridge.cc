// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/history/browsing_history_bridge.h"

#include <utility>

#include "base/android/callback_android.h"
#include "base/android/jni_android.h"
#include "base/android/jni_string.h"
#include "base/check.h"
#include "base/functional/bind.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/cancelable_task_tracker.h"
#include "base/time/time.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/critical_actions/critical_action_factory.h"
#include "chrome/browser/critical_actions/critical_action_ui_utils.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/history/web_history_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sync/device_info_sync_service_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "components/critical_actions/core/browser/critical_action_service.h"
#include "components/critical_actions/core/browser/critical_action_types.h"
#include "components/history/core/browser/browsing_history_service.h"
#include "components/history/core/browser/features.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/browser/history_types.h"
#include "components/history/core/browser/time_period_filter_utils.h"
#include "components/keyed_service/core/service_access_type.h"
#include "components/sync_device_info/device_info_sync_service.h"
#include "components/sync_device_info/device_info_tracker.h"
#include "components/url_formatter/url_formatter.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/android/gurl_android.h"

using history::BrowsingHistoryService;
using history::TimePeriodOption;
using ClientGroup = history::BrowsingHistoryService::ClientGroup;

namespace {

// Converts a Java-side timestamp in milliseconds since the Unix epoch to a
// `base::Time`, mapping 0 (the Java-side "unbounded" sentinel) to a null time.
base::Time TimeFromJavaMs(int64_t time_ms) {
  return time_ms == 0 ? base::Time()
                      : base::Time::FromMillisecondsSinceUnixEpoch(time_ms);
}

// Converts a `base::Time` to a Java-side timestamp in milliseconds since the
// Unix epoch, mapping a null time to 0 (the Java-side "unbounded" sentinel).
int64_t TimeToJavaMs(base::Time time) {
  return time.is_null() ? 0 : time.InMillisecondsSinceUnixEpoch();
}

}  // namespace

namespace jni_zero {
template <>
inline std::vector<int64_t> FromJniType<std::vector<int64_t>>(
    JNIEnv* env,
    const JavaRef<jobject>& j_object) {
  return FromJniArray<std::vector<int64_t>>(env, j_object);
}

template <>
inline ScopedJavaLocalRef<jobject> ToJniType<std::vector<int64_t>>(
    JNIEnv* env,
    const std::vector<int64_t>& vec) {
  return ScopedJavaLocalRef<jobject>(ToJniArray(env, vec));
}

// Declared before `BrowsingHistoryBridge_jni.h`, which instantiates them, and
// defined after it because the implementations call
// `Java_BrowsingHistoryBridge_createClientGroup`,
// `Java_BrowsingHistoryBridge_createTimePeriodOption` and
// `Java_BrowsingHistoryBridge_createCriticalAction` from that header.
template <>
ScopedJavaLocalRef<jobject> ToJniType<ClientGroup>(JNIEnv* env,
                                                   const ClientGroup& client);
template <>
ScopedJavaLocalRef<jobject> ToJniType<TimePeriodOption>(
    JNIEnv* env,
    const TimePeriodOption& option);
template <>
ScopedJavaLocalRef<jobject> ToJniType<critical_actions::CriticalActionEntry>(
    JNIEnv* env,
    const critical_actions::CriticalActionEntry& action);
}  // namespace jni_zero

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/history/jni_headers/BrowsingHistoryBridge_jni.h"

namespace jni_zero {
template <>
ScopedJavaLocalRef<jobject> ToJniType<ClientGroup>(JNIEnv* env,
                                                   const ClientGroup& client) {
  return Java_BrowsingHistoryBridge_createClientGroup(env, client.client_ids,
                                                      client.name);
}

template <>
ScopedJavaLocalRef<jobject> ToJniType<TimePeriodOption>(
    JNIEnv* env,
    const TimePeriodOption& option) {
  return Java_BrowsingHistoryBridge_createTimePeriodOption(
      env, static_cast<int>(option.id), option.label,
      TimeToJavaMs(option.begin_time), TimeToJavaMs(option.end_time));
}

template <>
ScopedJavaLocalRef<jobject> ToJniType<critical_actions::CriticalActionEntry>(
    JNIEnv* env,
    const critical_actions::CriticalActionEntry& action) {
  return Java_BrowsingHistoryBridge_createCriticalAction(
      env, action.critical_action_id, static_cast<int>(action.action_type),
      action.GetLabel(), action.GetTooltip());
}
}  // namespace jni_zero

const int kMaxQueryCount = 150;

BrowsingHistoryBridge::BrowsingHistoryBridge(JNIEnv* env,
                                             const JavaRef<jobject>& obj,
                                             Profile* profile) {
  CHECK(profile);
  CHECK(!profile->IsOffTheRecord());
  profile_ = profile;

  history::HistoryService* local_history = HistoryServiceFactory::GetForProfile(
      profile_, ServiceAccessType::EXPLICIT_ACCESS);
  history::WebHistoryService* web_history =
      WebHistoryServiceFactory::GetForProfile(profile_);
  syncer::SyncService* sync_service =
      SyncServiceFactory::GetForProfile(profile_);
  auto* device_info_service =
      DeviceInfoSyncServiceFactory::GetForProfile(profile_);
  browsing_history_service_ = std::make_unique<history::BrowsingHistoryService>(
      this, local_history, web_history, sync_service,
      device_info_service ? device_info_service->GetDeviceInfoTracker()
                          : nullptr,
      critical_actions::CriticalActionFactory::GetForProfile(profile_));

  j_history_service_obj_.Reset(env, obj);
}

BrowsingHistoryBridge::~BrowsingHistoryBridge() = default;

void BrowsingHistoryBridge::QueryHistory(
    JNIEnv* env,
    const JavaRef<jobject>& j_result_obj,
    const std::u16string& query,
    const std::optional<std::string>& app_id,
    const std::optional<std::string>& hostname_suffix,
    const std::vector<std::string>& client_ids,
    bool include_user_visits,
    bool include_actor_visits,
    int64_t begin_time_ms,
    int64_t end_time_ms) {
  j_query_result_obj_.Reset(env, j_result_obj);
  query_history_continuation_.Reset();

  history::QueryOptions options;
  options.max_count = kMaxQueryCount;
  options.policy_for_404_visits = history::VisitQuery404sPolicy::kExclude404s;
  // `BrowsingHistoryService` merges same-day visits and keeps each app's visits
  // separate. Deduplicating in the database would ignore app_id and drop the
  // visit IDs of the merged visits.
  // TODO(crbug.com/594396315): Removing the Chrome entry (no app_id) of a
  // URL-day also deletes other apps' visits to that URL on that day.
  options.duplicate_policy = history::QueryOptions::KEEP_ALL_DUPLICATES;
  options.include_user_visits = include_user_visits;
  options.include_actor_visits = include_actor_visits;
  options.app_id = app_id;
  if (hostname_suffix.has_value()) {
    options.hostname_suffix = *hostname_suffix;
  }
  options.client_ids = client_ids;
  options.begin_time = TimeFromJavaMs(begin_time_ms);
  options.end_time = TimeFromJavaMs(end_time_ms);
  browsing_history_service_->QueryHistory(query, options);
}

void BrowsingHistoryBridge::QueryHistoryContinuation(
    JNIEnv* env,
    const JavaRef<jobject>& j_result_obj) {
  // The Java side *should* only call this if there is actually a continuation,
  // but if its state got out of sync for some reason, better to do nothing than
  // to crash.
  if (!query_history_continuation_) {
    return;
  }
  j_query_result_obj_.Reset(env, j_result_obj);
  std::move(query_history_continuation_).Run();
}

void BrowsingHistoryBridge::RetryPendingWebHistoryNow() {
  browsing_history_service_->RetryPendingWebHistoryNow();
}

void BrowsingHistoryBridge::GetAllAppIds() {
  browsing_history_service_->GetAllAppIds();
}

std::vector<ClientGroup> BrowsingHistoryBridge::GetAllClients() {
  return browsing_history_service_->GetSyncedDevicesForFiltering();
}

void BrowsingHistoryBridge::OnGetAllAppIds(
    const std::vector<std::string>& app_ids) {
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_BrowsingHistoryBridge_onQueryAppsComplete(env, j_history_service_obj_,
                                                 app_ids);
}

void BrowsingHistoryBridge::GetLastVisitToHostBeforeRecentNavigations(
    const std::string& host_name,
    const JavaRef<jobject>& jcallback) {
  browsing_history_service_->GetLastVisitToHostBeforeRecentNavigations(
      host_name,
      base::BindOnce(&base::android::RunTimeCallbackAndroid,
                     base::android::ScopedJavaGlobalRef<jobject>(jcallback)));
}

void BrowsingHistoryBridge::OnQueryComplete(
    const std::vector<BrowsingHistoryService::HistoryEntry>& results,
    const BrowsingHistoryService::QueryResultsInfo& query_results_info,
    base::OnceClosure continuation_closure) {
  JNIEnv* env = base::android::AttachCurrentThread();
  query_history_continuation_ = std::move(continuation_closure);

  for (const BrowsingHistoryService::HistoryEntry& entry : results) {
    // TODO(twellington): Move the domain logic to BrowsingHistoryServce so it
    // can be shared with ContentBrowsingHistoryDriver.
    std::u16string domain = url_formatter::IDNToUnicode(entry.url.GetHost());
    // When the domain is empty, use the scheme instead. This allows for a
    // sensible treatment of e.g. file: URLs when group by domain is on.
    if (domain.empty()) {
      domain = base::UTF8ToUTF16(entry.url.GetScheme() + ":");
    }

    if (base::FeatureList::IsEnabled(
            history::kBrowsingHistorySimilarVisitsGrouping)) {
      std::vector<GURL> urls;
      std::vector<std::vector<int64_t>> native_timestamps_list;
      int64_t most_recent_java_timestamp = 0;

      for (const auto& [url, timestamps] : entry.all_timestamps) {
        urls.push_back(url);
        std::vector<int64_t> native_timestamps;
        for (const base::Time& val : timestamps) {
          native_timestamps.push_back(
              val.ToDeltaSinceWindowsEpoch().InMicroseconds());
          most_recent_java_timestamp = std::max(
              most_recent_java_timestamp, val.InMillisecondsSinceUnixEpoch());
        }
        native_timestamps_list.push_back(std::move(native_timestamps));
      }

      Java_BrowsingHistoryBridge_createHistoryItemAndAddToList(
          env, j_query_result_obj_, entry.url, domain, entry.title,
          entry.app_id, most_recent_java_timestamp, urls,
          native_timestamps_list, entry.blocked_visit, entry.is_actor_visit,
          entry.critical_actions);
    } else {
      // This relies on the list of timestamps per url in |all_timestamps| being
      // a sorted data structure. When similar visits grouping is disabled,
      // `all_timestamps` will only carry timestamps for the same url.
      auto url_and_timestamps = entry.all_timestamps.find(entry.url);
      CHECK(url_and_timestamps != entry.all_timestamps.end());
      const std::set<base::Time>& timestamps = url_and_timestamps->second;
      int64_t most_recent_java_timestamp =
          timestamps.rbegin()->InMillisecondsSinceUnixEpoch();
      std::vector<int64_t> native_timestamps;
      for (const base::Time& val : timestamps) {
        native_timestamps.push_back(
            val.ToDeltaSinceWindowsEpoch().InMicroseconds());
      }
      Java_BrowsingHistoryBridge_createHistoryItemAndAddToList(
          env, j_query_result_obj_, entry.url, domain, entry.title,
          entry.app_id, most_recent_java_timestamp, {entry.url},
          {native_timestamps}, entry.blocked_visit, entry.is_actor_visit,
          entry.critical_actions);
    }
  }

  Java_BrowsingHistoryBridge_onQueryHistoryComplete(
      env, j_history_service_obj_, j_query_result_obj_,
      !(query_results_info.reached_beginning));
}

void BrowsingHistoryBridge::MarkItemForRemoval(
    const GURL& url,
    const std::optional<std::string>& app_id,
    const std::map<GURL, std::vector<int64_t>>& native_timestamps_map) {
  BrowsingHistoryService::HistoryEntry entry;
  entry.url = url;
  entry.app_id = app_id;
  if (base::FeatureList::IsEnabled(
          history::kBrowsingHistorySimilarVisitsGrouping)) {
    for (const auto& [item_url, timestamps] : native_timestamps_map) {
      for (int64_t val : timestamps) {
        entry.all_timestamps[item_url].insert(
            base::Time::FromDeltaSinceWindowsEpoch(base::Microseconds(val)));
      }
    }
  } else {
    auto url_and_timestamps = native_timestamps_map.find(entry.url);
    if (url_and_timestamps != native_timestamps_map.end()) {
      for (int64_t val : url_and_timestamps->second) {
        entry.all_timestamps[entry.url].insert(
            base::Time::FromDeltaSinceWindowsEpoch(base::Microseconds(val)));
      }
    }
  }
  items_to_remove_.push_back(entry);
}

void BrowsingHistoryBridge::RemoveItems() {
  browsing_history_service_->RemoveVisits(items_to_remove_);
  items_to_remove_.clear();
}

void BrowsingHistoryBridge::OpenCriticalActionConversation(
    const std::string& critical_action_id,
    TabAndroid* tab,
    const JavaRef<jobject>& j_callback) {
  // The "Gemini actions" header button is the visit-level linkout, so it opens
  // the conversation at its default position, like "Go to Gemini chat" in the
  // Desktop history entry menu.
  critical_actions::OpenCriticalActionConversationForTab(
      profile_, tab, critical_action_id,
      critical_actions::OpenConversationSource::kEntryMenu,
      base::BindOnce(
          [](base::android::ScopedJavaGlobalRef<jobject> j_cb,
             critical_actions::OpenConversationResult result) {
            base::android::RunIntCallbackAndroid(j_cb,
                                                 static_cast<int>(result));
          },
          base::android::ScopedJavaGlobalRef<jobject>(j_callback)));
}

void BrowsingHistoryBridge::OnRemoveVisitsComplete() {
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_BrowsingHistoryBridge_onRemoveComplete(env, j_history_service_obj_);
}

void BrowsingHistoryBridge::OnRemoveVisitsFailed() {
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_BrowsingHistoryBridge_onRemoveFailed(env, j_history_service_obj_);
}

void BrowsingHistoryBridge::HistoryDeleted() {
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_BrowsingHistoryBridge_onHistoryDeleted(env, j_history_service_obj_);
}

void BrowsingHistoryBridge::HasOtherFormsOfBrowsingHistory(
    bool has_other_forms,
    bool has_synced_results) {
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_BrowsingHistoryBridge_hasOtherFormsOfBrowsingData(
      env, j_history_service_obj_, has_other_forms);
}

Profile* BrowsingHistoryBridge::GetProfile() {
  return profile_;
}

// static
void BrowsingHistoryBridge::GetPageTitleForUrl(
    Profile* profile,
    const GURL& url,
    base::OnceCallback<void(const std::string&)> callback) {
  if (!profile || !url.is_valid()) {
    std::move(callback).Run(std::string());
    return;
  }
  history::HistoryService* history_service =
      HistoryServiceFactory::GetForProfile(profile,
                                           ServiceAccessType::EXPLICIT_ACCESS);
  if (!history_service) {
    std::move(callback).Run(std::string());
    return;
  }
  auto tracker = std::make_unique<base::CancelableTaskTracker>();
  auto* tracker_ptr = tracker.get();
  history_service->QueryURL(
      url,
      base::BindOnce(
          [](std::unique_ptr<base::CancelableTaskTracker> /*tracker*/,
             base::OnceCallback<void(const std::string&)> callback,
             history::QueryURLResult result) {
            std::move(callback).Run(result.success
                                        ? base::UTF16ToUTF8(result.row.title())
                                        : std::string());
          },
          std::move(tracker), std::move(callback)),
      tracker_ptr);
}

static jni_zero::JniUniquePtr<BrowsingHistoryBridge>
JNI_BrowsingHistoryBridge_Init(JNIEnv* env,
                               const JavaRef<jobject>& obj,
                               Profile* profile) {
  return jni_zero::MakeUnique<BrowsingHistoryBridge>(env, obj, profile);
}

static void JNI_BrowsingHistoryBridge_GetPageTitleForUrl(
    JNIEnv* env,
    Profile* profile,
    const GURL& url,
    const JavaRef<jobject>& j_callback) {
  BrowsingHistoryBridge::GetPageTitleForUrl(
      profile, url,
      base::BindOnce(&base::android::RunStringCallbackAndroid,
                     base::android::ScopedJavaGlobalRef<jobject>(j_callback)));
}

static bool JNI_BrowsingHistoryBridge_IsBrowsingHistoryFilterByDeviceEnabled(
    JNIEnv* env) {
  return history::IsBrowsingHistoryFilterByDeviceEnabled();
}

// Returns the predefined time period options for the time period filter,
// computed relative to now. Empty if the time period filter is disabled.
static std::vector<TimePeriodOption>
JNI_BrowsingHistoryBridge_GetTimePeriodOptions(JNIEnv* env) {
  return history::ComputeTimePeriodOptions(base::Time::Now());
}

static void JNI_BrowsingHistoryBridge_AddPageToHistoryForTesting(
    JNIEnv* env,
    Profile* profile,
    const GURL& url,
    const std::u16string& title,
    int64_t visit_time_ms) {
  history::HistoryService* history_service =
      HistoryServiceFactory::GetForProfile(profile,
                                           ServiceAccessType::EXPLICIT_ACCESS);
  CHECK(history_service);
  history::HistoryAddPageArgs args;
  args.url = url;
  args.time = base::Time::FromMillisecondsSinceUnixEpoch(visit_time_ms);
  args.title = title;
  history_service->AddPage(std::move(args));
}

DEFINE_JNI(BrowsingHistoryBridge)
