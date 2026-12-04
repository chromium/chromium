// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sync_device_info/device_info_prefs.h"

#include <algorithm>
#include <utility>

#include "base/feature_list.h"
#include "base/time/clock.h"
#include "base/time/default_clock.h"
#include "base/time/time.h"
#include "base/trace_event/trace_event.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/sync/base/features.h"

namespace syncer {
namespace {

// Preference name for storing recently used cache GUIDs and their timestamps
// in days since Windows epoch. Most recent first.
const char kDeviceInfoRecentGUIDsWithTimestamps[] =
    "sync.local_device_guids_with_timestamp";

// Keys used in the dictionaries stored in prefs.
const char kCacheGuidKey[] = "cache_guid";
const char kTimestampKey[] = "timestamp";

// Returns the max time a local device's cached GUIDs will be stored.
base::TimeDelta GetMaxTimeDeltaLocalCacheGuidsStored() {
  return base::FeatureList::IsEnabled(kSyncCrossDevice14DayExpiry)
             ? base::Days(14)
             : base::Days(10);
}

// The max number of local device most recent cached GUIDs that will be stored
// in preferences.
constexpr int kMaxLocalCacheGuidsStored = 30;

// Returns true iff |dict| is a dictionary with a cache GUID that is equal to
// |cache_guid|.
bool MatchesGuidInDictionary(const base::Value& dict,
                             const std::string& cache_guid) {
  if (!dict.is_dict()) {
    return false;
  }
  const std::string* v_cache_guid = dict.GetDict().FindString(kCacheGuidKey);
  return v_cache_guid && *v_cache_guid == cache_guid;
}

}  // namespace

// static
void DeviceInfoPrefs::RegisterProfilePrefs(PrefRegistrySimple* registry) {
  registry->RegisterListPref(kDeviceInfoRecentGUIDsWithTimestamps);
}

DeviceInfoPrefs::DeviceInfoPrefs(PrefService* pref_service,
                                 const base::Clock* clock)
    : pref_service_(pref_service), clock_(clock) {
  DCHECK(pref_service_);
  DCHECK(clock_);
}

DeviceInfoPrefs::~DeviceInfoPrefs() = default;

bool DeviceInfoPrefs::IsRecentLocalCacheGuid(
    const std::string& cache_guid) const {
  TRACE_EVENT0("sync", "DeviceInfoPrefs::IsRecentLocalCacheGuid");
  const base::ListValue& recent_local_cache_guids =
      pref_service_->GetList(kDeviceInfoRecentGUIDsWithTimestamps);

  return std::any_of(recent_local_cache_guids.begin(),
                     recent_local_cache_guids.end(),
                     [&cache_guid](const base::Value& entry) {
                       return MatchesGuidInDictionary(entry, cache_guid);
                     });
}

void DeviceInfoPrefs::AddLocalCacheGuid(const std::string& cache_guid) {
  TRACE_EVENT0("sync", "DeviceInfoPrefs::AddLocalCacheGuid");
  ScopedListPrefUpdate update_cache_guids(pref_service_,
                                          kDeviceInfoRecentGUIDsWithTimestamps);
  base::ListValue& update_list = update_cache_guids.Get();

  // Remove any existing entries for this `cache_guid`, to be reinserted below,
  // in the first position.
  update_list.EraseIf([&cache_guid](const base::Value& entry) {
    return MatchesGuidInDictionary(entry, cache_guid);
  });

  base::DictValue new_entry;
  new_entry.Set(kCacheGuidKey, cache_guid);
  new_entry.Set(kTimestampKey,
                clock_->Now().ToDeltaSinceWindowsEpoch().InDays());

  update_list.Insert(update_list.begin(), base::Value(std::move(new_entry)));

  if (update_list.size() > kMaxLocalCacheGuidsStored) {
    update_list.erase(update_list.begin() + kMaxLocalCacheGuidsStored,
                      update_list.end());
  }
}

void DeviceInfoPrefs::GarbageCollectExpiredCacheGuids() {
  const base::Time min_creation_time =
      clock_->Now() - GetMaxTimeDeltaLocalCacheGuidsStored();
  ScopedListPrefUpdate update_cache_guids(pref_service_,
                                          kDeviceInfoRecentGUIDsWithTimestamps);
  update_cache_guids->EraseIf([min_creation_time](const auto& dict) {
    // Avoid crashes if the preference contains corrupt entries that are not
    // dictionaries, and meanwhile clean up these corrupt entries.
    if (!dict.is_dict()) {
      return true;
    }

    std::optional<int> days_since_epoch = dict.GetDict().FindInt(kTimestampKey);

    // Avoid crashes if the dictionary contains no timestamp and meanwhile clean
    // up these corrupt entries.
    if (!days_since_epoch.has_value()) {
      return true;
    }

    const base::Time creation_time =
        base::Time::FromDeltaSinceWindowsEpoch(base::Days(*days_since_epoch));
    return creation_time < min_creation_time;
  });
}

}  // namespace syncer
