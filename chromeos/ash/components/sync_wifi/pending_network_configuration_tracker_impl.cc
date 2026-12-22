// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/ash/components/sync_wifi/pending_network_configuration_tracker_impl.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/base64url.h"
#include "base/uuid.h"
#include "base/values.h"
#include "chromeos/ash/components/sync_wifi/network_identifier.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"

namespace ash::sync_wifi {

namespace {

const char kPendingNetworkConfigurationsPref[] =
    "sync_wifi.pending_network_configuration_updates";
const char kChangeGuidKey[] = "ChangeGuid";
const char kCompletedAttemptsKey[] = "CompletedAttempts";
const char kSpecificsKey[] = "Specifics";

const base::DictValue* FindMatchingPendingUpdateDict(
    const base::DictValue& dict,
    std::string_view serialized_id,
    std::string_view change_guid) {
  const base::DictValue* pending_update = dict.FindDict(serialized_id);
  if (!pending_update) {
    return nullptr;
  }
  std::optional<std::string_view> found_id =
      pending_update->FindStr(kChangeGuidKey);
  if (!found_id || *found_id != change_guid) {
    return nullptr;
  }
  return pending_update;
}

PendingNetworkConfigurationUpdate ConvertToPendingUpdate(
    const base::DictValue& dict,
    const NetworkIdentifier& id) {
  std::optional<std::string_view> change_guid = dict.FindStr(kChangeGuidKey);
  std::optional<sync_pb::WifiConfigurationSpecifics> specifics;
  std::optional<std::string_view> encoded_specifics_string =
      dict.FindStr(kSpecificsKey);
  std::string specifics_string;
  if (encoded_specifics_string &&
      base::Base64UrlDecode(*encoded_specifics_string,
                            base::Base64UrlDecodePolicy::REQUIRE_PADDING,
                            &specifics_string) &&
      !specifics_string.empty()) {
    sync_pb::WifiConfigurationSpecifics data;
    data.ParseFromString(specifics_string);
    specifics = data;
  }
  std::optional<int> completed_attempts = dict.FindInt(kCompletedAttemptsKey);

  DCHECK(change_guid);
  DCHECK(completed_attempts);

  return PendingNetworkConfigurationUpdate(
      id, std::string(*change_guid), specifics, completed_attempts.value());
}

}  // namespace

// static
void PendingNetworkConfigurationTrackerImpl::RegisterProfilePrefs(
    PrefRegistrySimple* registry) {
  registry->RegisterDictionaryPref(kPendingNetworkConfigurationsPref);
}

PendingNetworkConfigurationTrackerImpl::PendingNetworkConfigurationTrackerImpl(
    PrefService* pref_service)
    : pref_service_(pref_service) {}

PendingNetworkConfigurationTrackerImpl::
    ~PendingNetworkConfigurationTrackerImpl() = default;

std::string PendingNetworkConfigurationTrackerImpl::TrackPendingUpdate(
    const NetworkIdentifier& id,
    const std::optional<sync_pb::WifiConfigurationSpecifics>& specifics) {
  std::string serialized_specifics;
  if (specifics) {
    CHECK(specifics->SerializeToString(&serialized_specifics));
  }

  std::string change_guid = base::Uuid::GenerateRandomV4().AsLowercaseString();

  base::DictValue pending_update;
  pending_update.Set(kChangeGuidKey, change_guid);
  // base::Value only allows UTF8 encoded strings.
  pending_update.Set(
      kSpecificsKey,
      base::Base64UrlEncode(serialized_specifics,
                            base::Base64UrlEncodePolicy::INCLUDE_PADDING));
  pending_update.Set(kCompletedAttemptsKey, 0);

  ScopedDictPrefUpdate update(pref_service_, kPendingNetworkConfigurationsPref);
  update->Set(id.SerializeToString(), std::move(pending_update));

  return change_guid;
}

void PendingNetworkConfigurationTrackerImpl::MarkComplete(
    const std::string& change_guid,
    const NetworkIdentifier& id) {
  const std::string serialized_id = id.SerializeToString();
  if (!FindMatchingPendingUpdateDict(
          pref_service_->GetDict(kPendingNetworkConfigurationsPref),
          serialized_id, change_guid)) {
    return;
  }

  ScopedDictPrefUpdate update(pref_service_, kPendingNetworkConfigurationsPref);
  update->Remove(serialized_id);
}

void PendingNetworkConfigurationTrackerImpl::IncrementCompletedAttempts(
    const std::string& change_guid,
    const NetworkIdentifier& id) {
  const std::string serialized_id = id.SerializeToString();
  if (!FindMatchingPendingUpdateDict(
          pref_service_->GetDict(kPendingNetworkConfigurationsPref),
          serialized_id, change_guid)) {
    return;
  }

  ScopedDictPrefUpdate update(pref_service_, kPendingNetworkConfigurationsPref);
  base::DictValue* pending_update = update->FindDict(serialized_id);
  if (!pending_update) {
    return;
  }
  int completed_attempts =
      pending_update->FindInt(kCompletedAttemptsKey).value_or(0);
  pending_update->Set(kCompletedAttemptsKey, completed_attempts + 1);
}

std::vector<PendingNetworkConfigurationUpdate>
PendingNetworkConfigurationTrackerImpl::GetPendingUpdates() {
  const base::DictValue& dict =
      pref_service_->GetDict(kPendingNetworkConfigurationsPref);
  std::vector<PendingNetworkConfigurationUpdate> list;
  list.reserve(dict.size());
  for (const auto [key, value] : dict) {
    list.push_back(ConvertToPendingUpdate(
        value.GetDict(), NetworkIdentifier::DeserializeFromString(key)));
  }
  return list;
}

std::optional<PendingNetworkConfigurationUpdate>
PendingNetworkConfigurationTrackerImpl::GetPendingUpdate(
    const std::string& change_guid,
    const NetworkIdentifier& id) {
  const base::DictValue* pending_update = FindMatchingPendingUpdateDict(
      pref_service_->GetDict(kPendingNetworkConfigurationsPref),
      id.SerializeToString(), change_guid);
  if (!pending_update) {
    return std::nullopt;
  }

  return ConvertToPendingUpdate(*pending_update, id);
}

}  // namespace ash::sync_wifi
