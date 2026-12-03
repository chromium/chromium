// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/smb_client/smb_persisted_share_registry.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "ash/constants/ash_pref_names.h"
#include "base/base64.h"
#include "base/check.h"
#include "base/logging.h"
#include "base/types/expected_macros.h"
#include "base/values.h"
#include "components/pref_registry/pref_registry_syncable.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"

namespace ash::smb_client {
namespace {

constexpr char kShareUrlKey[] = "share_url";
constexpr char kDisplayNameKey[] = "display_name";
constexpr char kUsernameKey[] = "username";
constexpr char kWorkgroupKey[] = "workgroup";
constexpr char kUseKerberosKey[] = "use_kerberos";
constexpr char kPasswordSaltKey[] = "password_salt";

base::Value ShareToDict(const SmbShareInfo& share) {
  base::DictValue dict = base::DictValue()
                             .Set(kShareUrlKey, share.share_url().ToString())
                             .Set(kDisplayNameKey, share.display_name())
                             .Set(kUseKerberosKey, share.use_kerberos());
  if (!share.username().empty()) {
    dict.Set(kUsernameKey, share.username());
  }
  if (!share.workgroup().empty()) {
    dict.Set(kWorkgroupKey, share.workgroup());
  }
  if (!share.password_salt().empty()) {
    // Blob base::Values can't be stored in prefs, so store as a base64 encoded
    // string.
    dict.Set(kPasswordSaltKey, base::Base64Encode(share.password_salt()));
  }
  return base::Value(std::move(dict));
}

std::string GetStringValue(const base::DictValue& dict,
                           const std::string& key) {
  return std::string(dict.FindStr(key).value_or(""));
}

std::vector<uint8_t> GetEncodedBinaryValue(const base::DictValue& dict,
                                           const std::string& key) {
  ASSIGN_OR_RETURN(std::string_view encoded_value, dict.FindStr(key),
                   std::vector<uint8_t>());
  std::string decoded_value;
  if (!base::Base64Decode(encoded_value, &decoded_value)) {
    LOG(ERROR) << "Unable to decode base64-encoded binary pref from key: "
               << key;
    return {};
  }
  return {decoded_value.begin(), decoded_value.end()};
}

std::optional<SmbShareInfo> DictToShare(const base::DictValue& dict) {
  std::string share_url = GetStringValue(dict, kShareUrlKey);
  if (share_url.empty()) {
    return {};
  }

  SmbUrl url(share_url);
  CHECK(url.IsValid(), base::NotFatalUntil::M160);
  SmbShareInfo info(url, GetStringValue(dict, kDisplayNameKey),
                    GetStringValue(dict, kUsernameKey),
                    GetStringValue(dict, kWorkgroupKey),
                    dict.FindBool(kUseKerberosKey).value_or(false),
                    GetEncodedBinaryValue(dict, kPasswordSaltKey));
  return std::make_optional(std::move(info));
}

}  // namespace

// static
void SmbPersistedShareRegistry::RegisterProfilePrefs(
    user_prefs::PrefRegistrySyncable* registry) {
  registry->RegisterListPref(ash::prefs::kNetworkFileSharesSavedShares);
}

SmbPersistedShareRegistry::SmbPersistedShareRegistry(PrefService& prefs)
    : prefs_(prefs) {}

void SmbPersistedShareRegistry::Save(const SmbShareInfo& share) {
  ScopedListPrefUpdate pref(&prefs_.get(),
                            ash::prefs::kNetworkFileSharesSavedShares);

  base::ListValue& share_list = pref.Get();
  for (base::Value& item : share_list) {
    if (GetStringValue(item.GetDict(), kShareUrlKey) ==
        share.share_url().ToString()) {
      item = ShareToDict(share);
      return;
    }
  }

  pref->Append(ShareToDict(share));
  return;
}

void SmbPersistedShareRegistry::Delete(const SmbUrl& share_url) {
  ScopedListPrefUpdate pref(&prefs_.get(),
                            ash::prefs::kNetworkFileSharesSavedShares);

  base::ListValue& list_update = pref.Get();
  for (auto it = list_update.begin(); it != list_update.end(); ++it) {
    if (GetStringValue(it->GetDict(), kShareUrlKey) == share_url.ToString()) {
      list_update.erase(it);
      return;
    }
  }
}

std::optional<SmbShareInfo> SmbPersistedShareRegistry::Get(
    const SmbUrl& share_url) const {
  const base::Value& pref =
      prefs_->GetValue(ash::prefs::kNetworkFileSharesSavedShares);

  for (const base::Value& entry : pref.GetList()) {
    if (GetStringValue(entry.GetDict(), kShareUrlKey) == share_url.ToString()) {
      return DictToShare(entry.GetDict());
    }
  }
  return {};
}

std::vector<SmbShareInfo> SmbPersistedShareRegistry::GetAll() const {
  const base::Value& pref =
      prefs_->GetValue(ash::prefs::kNetworkFileSharesSavedShares);

  std::vector<SmbShareInfo> shares;
  for (const auto& entry : pref.GetList()) {
    std::optional<SmbShareInfo> info = DictToShare(entry.GetDict());
    if (info) {
      shares.push_back(std::move(*info));
    }
  }
  return shares;
}

}  // namespace ash::smb_client
