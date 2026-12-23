// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/contextual_tasks/public/account_utils.h"

#include "base/strings/string_number_conversions.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/accounts_in_cookie_jar_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "net/base/url_util.h"
#include "third_party/re2/src/re2/re2.h"

namespace contextual_tasks {

std::optional<size_t> GetUserIndex(const GURL& url) {
  const re2::RE2 kUserPathRegex{"/u/(\\d+)/"};

  int account_id = 0;
  if (re2::RE2::PartialMatch(url.path(), kUserPathRegex, &account_id)) {
    return account_id;
  }

  std::string account_id_str;
  if (net::GetValueForKeyInQuery(url, "authuser", &account_id_str) &&
      base::StringToInt(account_id_str, &account_id)) {
    return account_id;
  }

  return std::nullopt;
}

CoreAccountInfo GetPrimaryAccountInfoFromProfile(
    signin::IdentityManager* identity_manager) {
  if (!identity_manager) {
    return CoreAccountInfo();
  }
  return identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
}

std::optional<gaia::ListedAccount> GetAccountFromCookieJar(
    signin::IdentityManager* identity_manager,
    const GURL& url) {
  if (!identity_manager) {
    return std::nullopt;
  }

  auto accounts_in_cookie_jar = identity_manager->GetAccountsInCookieJar();
  const std::vector<gaia::ListedAccount>& accounts =
      accounts_in_cookie_jar.GetAllAccounts();

  if (accounts.empty()) {
    return std::nullopt;
  }

  std::optional<size_t> user_index = GetUserIndex(url);
  if (!user_index.has_value()) {
    return accounts[0];
  }

  if (*user_index >= accounts.size()) {
    return std::nullopt;
  }

  return accounts[*user_index];
}

bool IsUrlForPrimaryAccount(signin::IdentityManager* identity_manager,
                            const GURL& url) {
  CoreAccountInfo primary_account =
      GetPrimaryAccountInfoFromProfile(identity_manager);
  if (primary_account.IsEmpty()) {
    return false;
  }

  std::optional<gaia::ListedAccount> account_from_url =
      GetAccountFromCookieJar(identity_manager, url);
  if (!account_from_url.has_value()) {
    return false;
  }

  return primary_account.gaia == account_from_url->gaia_id;
}

bool IsUserSignedInToWeb(signin::IdentityManager* identity_manager,
                         const GURL& url) {
  std::optional<gaia::ListedAccount> account_from_url =
      GetAccountFromCookieJar(identity_manager, url);
  if (!account_from_url.has_value()) {
    return false;
  }
  return true;
}

bool CookieJarContainsPrimaryAccount(
    signin::IdentityManager* identity_manager) {
  // Identity manager can be null for guest browsers
  if (!identity_manager) {
    return false;
  }

  CoreAccountInfo primary_account =
      identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);

  auto accounts_in_cookie_jar = identity_manager->GetAccountsInCookieJar();
  const std::vector<gaia::ListedAccount>& accounts =
      accounts_in_cookie_jar.GetAllAccounts();
  if (accounts.empty()) {
    return false;
  }

  for (const gaia::ListedAccount& account : accounts) {
    if (account.gaia_id == primary_account.gaia) {
      return true;
    }
  }
  return false;
}

bool IsSignedInToBrowserWithValidCredentials(
    signin::IdentityManager* identity_manager) {
  if (!identity_manager) {
    return false;
  }

  if (!identity_manager->HasPrimaryAccountWithRefreshToken(
          signin::ConsentLevel::kSignin)) {
    return false;
  }

  const CoreAccountId primary_account =
      identity_manager->GetPrimaryAccountId(signin::ConsentLevel::kSignin);
  return !identity_manager->HasAccountWithRefreshTokenInPersistentErrorState(
      primary_account);
}

bool IsSignedInToBrowserAndWeb(signin::IdentityManager* identity_manager) {
  if (!IsSignedInToBrowserWithValidCredentials(identity_manager)) {
    return false;
  }

  const CoreAccountInfo primary_account =
      identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  const signin::AccountsInCookieJarInfo accounts_in_cookie_jar =
      identity_manager->GetAccountsInCookieJar();
  for (const gaia::ListedAccount& account :
       accounts_in_cookie_jar.GetValidSignedInAccounts()) {
    if (account.gaia_id == primary_account.gaia) {
      return true;
    }
  }
  return false;
}

}  // namespace contextual_tasks
