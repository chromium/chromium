// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ASH_CHILD_ACCOUNTS_EDU_COEXISTENCE_TOS_STORE_UTILS_H_
#define CHROME_BROWSER_ASH_CHILD_ACCOUNTS_EDU_COEXISTENCE_TOS_STORE_UTILS_H_

#include <string>
#include <string_view>
#include <vector>

#include "google_apis/gaia/gaia_id.h"

class PrefService;

namespace ash {
namespace edu_coexistence {

// The first google3 cl number that is sent through a policy which is mapped
// to `prefs::kEduCoexistenceToSVersion`. All version numbers sent
// will be greater than or equal to `kMinTOSVersionNumber`.
extern const char kMinTOSVersionNumber[];

// Used to store the gaia id and corresponding accepted terms of
// service version number. The user is the child account but the parent is the
// one who accepts the terms of service.
struct UserConsentInfo {
  UserConsentInfo(const GaiaId& gaia_id, std::string_view version);
  GaiaId edu_account_gaia_id;
  std::string edu_coexistence_tos_version;
};

// Returns true if `lhs_version` as a version int is less than
// the version int of `rhs_version`.
// If any of the version strings is invalid, returns false.
bool IsConsentVersionLessThan(const std::string& lhs_version,
                              const std::string& rhs_version);

// Used by EduCoexistenceLoginHandler to insert/update the stored
// UserConsentInfo when the user completes adding their secondary edu account.
// If the account already exists in user's pref, then its accepted tos will be
// updated. Otherwise, a new entry will be created.
// The pref that is used to store the UserConsentInfo is defined in:
// `prefs::kEduCoexistenceToSAcceptedVersion`
// Unlike `SetUserConsentInfoList` this doesn't overwrite the entire
// stored UserConsentInfo list; it instead updates it.
void UpdateAcceptedToSVersionPref(PrefService& prefs,
                                  const UserConsentInfo& user_consent_info);

// Overwrites the stored UserConsentInfo to be |user_consent_info_list|.
void SetUserConsentInfoList(
    PrefService& prefs,
    const std::vector<UserConsentInfo>& user_consent_info_list);

// Returns the list of UserConsentInfo stored in
// `prefs::kEduCoexistenceToSAcceptedVersion`.
std::vector<UserConsentInfo> GetUserConsentInfoList(const PrefService& prefs);

// `prefs` are the prefs of the Primary user, who is the family link user.
std::string GetAcceptedToSVersion(const PrefService& prefs,
                                  const GaiaId& secondary_edu_gaia_id);

}  // namespace edu_coexistence
}  // namespace ash

#endif  // CHROME_BROWSER_ASH_CHILD_ACCOUNTS_EDU_COEXISTENCE_TOS_STORE_UTILS_H_
