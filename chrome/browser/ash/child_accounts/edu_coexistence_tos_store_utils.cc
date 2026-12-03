// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/child_accounts/edu_coexistence_tos_store_utils.h"

#include <optional>
#include <string>
#include <string_view>

#include "ash/constants/ash_pref_names.h"
#include "base/logging.h"
#include "base/strings/string_number_conversions.h"
#include "base/values.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "google_apis/gaia/gaia_id.h"

namespace ash {

namespace edu_coexistence {

const char kMinTOSVersionNumber[] = "337351677";

UserConsentInfo::UserConsentInfo(const GaiaId& gaia_id,
                                 std::string_view version)
    : edu_account_gaia_id(gaia_id), edu_coexistence_tos_version(version) {}

bool IsConsentVersionLessThan(const std::string& lhs_version,
                              const std::string& rhs_version) {
  uint64_t lhs_version_int;
  if (!base::StringToUint64(lhs_version, &lhs_version_int)) {
    LOG(ERROR) << " TermsOfService |lhs_version| string is not a number"
               << lhs_version;
    return false;
  }

  uint64_t rhs_version_int;
  if (!base::StringToUint64(rhs_version, &rhs_version_int)) {
    LOG(ERROR) << " TermsOfService |rhs_version| string is not a number"
               << rhs_version;
    return false;
  }

  return lhs_version_int < rhs_version_int;
}

void UpdateAcceptedToSVersionPref(PrefService& prefs,
                                  const UserConsentInfo& user_consent_info) {
  ScopedDictPrefUpdate update(&prefs, prefs::kEduCoexistenceToSAcceptedVersion);

  update->SetByDottedPath(user_consent_info.edu_account_gaia_id.ToString(),
                          user_consent_info.edu_coexistence_tos_version);
}

void SetUserConsentInfoList(
    PrefService& prefs,
    const std::vector<UserConsentInfo>& user_consent_info_list) {
  base::DictValue user_consent_info_list_value;
  for (const auto& info : user_consent_info_list) {
    user_consent_info_list_value.SetByDottedPath(
        info.edu_account_gaia_id.ToString(), info.edu_coexistence_tos_version);
  }

  prefs.SetDict(prefs::kEduCoexistenceToSAcceptedVersion,
                std::move(user_consent_info_list_value));
}

std::vector<UserConsentInfo> GetUserConsentInfoList(const PrefService& prefs) {
  const base::DictValue& user_consent_info_dict =
      prefs.GetDict(prefs::kEduCoexistenceToSAcceptedVersion);

  std::vector<UserConsentInfo> info_list;

  for (const auto entry : user_consent_info_dict) {
    const GaiaId gaia_id(entry.first);
    info_list.emplace_back(gaia_id, entry.second.GetStr());
  }

  return info_list;
}

std::string GetAcceptedToSVersion(const PrefService& prefs,
                                  const GaiaId& secondary_edu_gaia_id) {
  const base::DictValue& accepted_dict =
      prefs.GetDict(prefs::kEduCoexistenceToSAcceptedVersion);
  return std::string(
      accepted_dict.FindStr(secondary_edu_gaia_id.ToString()).value_or(""));
}

}  // namespace edu_coexistence
}  // namespace ash
