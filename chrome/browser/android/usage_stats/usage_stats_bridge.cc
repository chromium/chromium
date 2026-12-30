// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/usage_stats/usage_stats_bridge.h"

#include <map>
#include <utility>

#include "base/android/callback_android.h"
#include "base/android/jni_string.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/time/time.h"
#include "chrome/browser/android/usage_stats/usage_stats_database.h"
#include "chrome/browser/android/usage_stats/website_event.pb.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/pref_names.h"
#include "components/history/core/browser/history_service.h"
#include "components/pref_registry/pref_registry_syncable.h"
#include "third_party/jni_zero/default_conversions.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/android/chrome_jni_headers/UsageStatsBridge_jni.h"

using jni_zero::AttachCurrentThread;
using jni_zero::JavaRef;

namespace usage_stats {

namespace {

bool isSuccess(UsageStatsDatabase::Error error) {
  return error == UsageStatsDatabase::Error::kNoError;
}

}  // namespace

static int64_t JNI_UsageStatsBridge_Init(JavaRef<JUsageStatsBridge> j_this,
                                         Profile* profile) {
  std::unique_ptr<UsageStatsDatabase> usage_stats_database =
      std::make_unique<UsageStatsDatabase>(profile);

  UsageStatsBridge* native_usage_stats_bridge =
      new UsageStatsBridge(std::move(usage_stats_database), profile, j_this);

  return reinterpret_cast<intptr_t>(native_usage_stats_bridge);
}

UsageStatsBridge::UsageStatsBridge(
    std::unique_ptr<UsageStatsDatabase> usage_stats_database,
    Profile* profile,
    JavaRef<JUsageStatsBridge> j_this)
    : usage_stats_database_(std::move(usage_stats_database)),
      profile_(profile),
      j_this_(j_this) {
  history::HistoryService* history_service =
      HistoryServiceFactory::GetForProfile(profile_,
                                           ServiceAccessType::IMPLICIT_ACCESS);
  if (history_service)
    scoped_history_service_observer_.Observe(history_service);
}

UsageStatsBridge::~UsageStatsBridge() = default;

void UsageStatsBridge::Destroy() {
  delete this;
}

void UsageStatsBridge::GetAllEvents(
    JavaRef<JCallback<JList<JWebsiteEventProtos_WebsiteEvent>>> j_callback) {
  ScopedJavaGlobalRef<JCallback<JList<JWebsiteEventProtos_WebsiteEvent>>>
      callback(j_callback);

  usage_stats_database_->GetAllEvents(
      base::BindOnce(&UsageStatsBridge::OnGetEventsDone,
                     weak_ptr_factory_.GetWeakPtr(), callback));
}

void UsageStatsBridge::QueryEventsInRange(
    const int64_t j_start,
    const int64_t j_end,
    JavaRef<JCallback<JList<JWebsiteEventProtos_WebsiteEvent>>> j_callback) {
  ScopedJavaGlobalRef<JCallback<JList<JWebsiteEventProtos_WebsiteEvent>>>
      callback(j_callback);

  usage_stats_database_->QueryEventsInRange(
      base::Time::FromMillisecondsSinceUnixEpoch(j_start),
      base::Time::FromMillisecondsSinceUnixEpoch(j_end),
      base::BindOnce(&UsageStatsBridge::OnGetEventsDone,
                     weak_ptr_factory_.GetWeakPtr(), callback));
}

void UsageStatsBridge::AddEvents(
    const std::vector<std::string>& serialized_events,
    base::OnceCallback<void(bool)> callback) {
  // Deserialize events from byte arrays to proto messages.
  std::vector<WebsiteEvent> events;
  events.reserve(serialized_events.size());

  for (const std::string& serialized : serialized_events) {
    WebsiteEvent event;
    event.ParseFromString(serialized);
    events.emplace_back(event);
  }

  usage_stats_database_->AddEvents(
      events,
      base::BindOnce(&UsageStatsBridge::OnUpdateDone,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

void UsageStatsBridge::DeleteAllEvents(
    base::OnceCallback<void(bool)> callback) {
  usage_stats_database_->DeleteAllEvents(
      base::BindOnce(&UsageStatsBridge::OnUpdateDone,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

void UsageStatsBridge::DeleteEventsInRange(
    const int64_t j_start,
    const int64_t j_end,
    base::OnceCallback<void(bool)> callback) {
  usage_stats_database_->DeleteEventsInRange(
      base::Time::FromMillisecondsSinceUnixEpoch(j_start),
      base::Time::FromMillisecondsSinceUnixEpoch(j_end),
      base::BindOnce(&UsageStatsBridge::OnUpdateDone,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

void UsageStatsBridge::DeleteEventsWithMatchingDomains(
    std::vector<std::string>&& domains,
    base::OnceCallback<void(bool)> callback) {
  usage_stats_database_->DeleteEventsWithMatchingDomains(
      base::flat_set<std::string>(std::move(domains)),
      base::BindOnce(&UsageStatsBridge::OnUpdateDone,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

void UsageStatsBridge::GetAllSuspensions(
    base::OnceCallback<void(const std::vector<std::string>&)> callback) {
  usage_stats_database_->GetAllSuspensions(
      base::BindOnce(&UsageStatsBridge::OnGetAllSuspensionsDone,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

void UsageStatsBridge::SetSuspensions(std::vector<std::string>&& domains,
                                      base::OnceCallback<void(bool)> callback) {
  usage_stats_database_->SetSuspensions(
      base::flat_set<std::string>(std::move(domains)),
      base::BindOnce(&UsageStatsBridge::OnUpdateDone,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

void UsageStatsBridge::GetAllTokenMappings(
    base::OnceCallback<void(const UsageStatsDatabase::TokenMap&)> callback) {
  usage_stats_database_->GetAllTokenMappings(
      base::BindOnce(&UsageStatsBridge::OnGetAllTokenMappingsDone,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

void UsageStatsBridge::SetTokenMappings(
    UsageStatsDatabase::TokenMap&& mappings,
    base::OnceCallback<void(bool)> callback) {
  usage_stats_database_->SetTokenMappings(
      std::move(mappings),
      base::BindOnce(&UsageStatsBridge::OnUpdateDone,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

void UsageStatsBridge::OnGetEventsDone(
    ScopedJavaGlobalRef<JCallback<JList<JWebsiteEventProtos_WebsiteEvent>>>
        callback,
    UsageStatsDatabase::Error error,
    std::vector<WebsiteEvent> events) {
  JNIEnv* env = AttachCurrentThread();

  if (!isSuccess(error)) {
    UsageStatsBridgeJni::createEventListAndRunCallback(
        env, std::vector<std::string>(), callback);
    return;
  }

  // Serialize WebsiteEvent proto messages for passing over JNI bridge as byte
  // arrays.
  std::vector<std::string> serialized_events;
  serialized_events.reserve(events.size());

  for (WebsiteEvent event : events) {
    std::string serialized;
    event.SerializeToString(&serialized);
    serialized_events.emplace_back(serialized);
  }

  // Over JNI, deserialize to list of WebsiteEvent messages, and run on given
  // callback.
  UsageStatsBridgeJni::createEventListAndRunCallback(env, serialized_events,
                                                     callback);
}

void UsageStatsBridge::OnGetAllSuspensionsDone(
    base::OnceCallback<void(const std::vector<std::string>&)> callback,
    UsageStatsDatabase::Error error,
    std::vector<std::string> suspensions) {
  if (!isSuccess(error)) {
    suspensions.clear();
  }
  std::move(callback).Run(suspensions);
}

void UsageStatsBridge::OnGetAllTokenMappingsDone(
    base::OnceCallback<void(const UsageStatsDatabase::TokenMap&)> callback,
    UsageStatsDatabase::Error error,
    UsageStatsDatabase::TokenMap mappings) {
  if (!isSuccess(error)) {
    mappings.clear();
  }
  std::move(callback).Run(mappings);
}

void UsageStatsBridge::OnUpdateDone(base::OnceCallback<void(bool)> callback,
                                    UsageStatsDatabase::Error error) {
  std::move(callback).Run(isSuccess(error));
}

// static
void UsageStatsBridge::RegisterProfilePrefs(
    user_prefs::PrefRegistrySyncable* registry) {
  registry->RegisterBooleanPref(prefs::kUsageStatsEnabled, false);
}

void UsageStatsBridge::OnHistoryDeletions(
    history::HistoryService* history_service,
    const history::DeletionInfo& deletion_info) {
  // We ignore expirations since they're not user-initiated.
  if (deletion_info.is_from_expiration()) {
    return;
  }

  JNIEnv* env = AttachCurrentThread();

  if (deletion_info.IsAllHistory()) {
    j_this_->onAllHistoryDeleted(env);
    return;
  }

  history::DeletionTimeRange time_range = deletion_info.time_range();
  if (time_range.IsValid()) {
    const std::optional<std::set<GURL>>& urls = deletion_info.restrict_urls();
    if (urls.has_value() && urls.value().size() > 0) {
      std::vector<std::string> domains;
      domains.reserve(urls.value().size());
      for (const auto& gurl : urls.value()) {
        domains.push_back(gurl.GetHost());
      }
      j_this_->onHistoryDeletedForDomains(env, domains);
    } else {
      int64_t startTimeMs = time_range.begin().InMillisecondsSinceUnixEpoch();
      int64_t endTimeMs = time_range.end().InMillisecondsSinceUnixEpoch();

      j_this_->onHistoryDeletedInRange(env, startTimeMs, endTimeMs);
    }

    return;
  }
}

void UsageStatsBridge::HistoryServiceBeingDeleted(
    history::HistoryService* history_service) {
  scoped_history_service_observer_.Reset();
}

}  // namespace usage_stats

DEFINE_JNI(UsageStatsBridge)
