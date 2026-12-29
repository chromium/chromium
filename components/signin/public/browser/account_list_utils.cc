// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/signin/public/browser/account_list_utils.h"

#include <algorithm>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_deref.h"
#include "build/build_config.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/browser/account_preview_data_service.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/accounts_in_cookie_jar_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_utils.h"
#include "google_apis/gaia/gaia_auth_util.h"

namespace signin {

namespace {

bool IsAccountEligible(const PrefService* local_state, std::string_view email) {
  return GetPrimaryAccountEligibility(local_state, email) ==
         PrimaryAccountEligibility::kEligible;
}

}  // namespace

std::vector<AccountInfo> GetOrderedAccountsForDisplay(
    const IdentityManager* identity_manager,
    const PrefService* local_state) {
  CHECK(identity_manager);

  std::vector<AccountInfo> accounts;
  CoreAccountId primary_account_id =
      identity_manager->GetPrimaryAccountId(ConsentLevel::kSignin);

  // 1. Primary account (if any) is always first, even if it is not in the
  // cookie jar.
  if (!primary_account_id.empty()) {
    AccountInfo primary_account = identity_manager->FindExtendedAccountInfo(
        identity_manager->GetPrimaryAccountInfo(ConsentLevel::kSignin));
    if (!primary_account.GetEmail().empty() &&
        IsAccountEligible(local_state, primary_account.GetEmail())) {
      accounts.push_back(std::move(primary_account));
    }
  }

#if BUILDFLAG(IS_IOS)
  // 2. On iOS: Device accounts are returned in system keychain order.
  for (const AccountInfo& account : identity_manager->GetAccountsOnDevice()) {
    if (account.GetAccountId() == primary_account_id) {
      continue;
    }
    AccountInfo extended_info =
        identity_manager->FindExtendedAccountInfo(account.GetCoreAccountInfo());
    // Some device accounts may not be in Chrome.
    const AccountInfo& account_to_use =
        extended_info.IsEmpty() ? account : extended_info;
    if (IsAccountEligible(local_state, account_to_use.GetEmail())) {
      accounts.push_back(account_to_use);
    }
  }
#elif BUILDFLAG(IS_ANDROID)
  // 3. On Android: ProfileOAuth2TokenServiceDelegateAndroid stores accounts in
  // a std::vector<CoreAccountId> directly populated from
  // AccountManagerFacade.getAccounts(). Because insertion order is preserved
  // (unlike Desktop/iOS token service delegates which use a map or set),
  // GetExtendedAccountInfoForAccountsWithRefreshToken() safely and
  // deterministically returns device accounts in the OS AccountManager order
  // (with the device's primary/default Google account at index 0).
  for (const AccountInfo& account :
       identity_manager->GetExtendedAccountInfoForAccountsWithRefreshToken()) {
    if (account.GetAccountId() == primary_account_id) {
      continue;
    }
    if (IsAccountEligible(local_state, account.GetEmail())) {
      accounts.push_back(account);
    }
  }
#else
  // 4. On Desktop: Token service stores accounts in an unordered std::map, so
  // the default account ordering is determined by the Gaia cookie jar.
  std::vector<AccountInfo> accounts_with_tokens =
      identity_manager->GetExtendedAccountInfoForAccountsWithRefreshToken();
  AccountsInCookieJarInfo accounts_in_jar =
      identity_manager->GetAccountsInCookieJar();

  for (const gaia::ListedAccount& listed_account :
       accounts_in_jar.GetPotentiallyInvalidSignedInAccounts()) {
    if (listed_account.id == primary_account_id) {
      continue;
    }
    if (!IsAccountEligible(local_state, listed_account.email)) {
      continue;
    }
    auto it = std::ranges::find(accounts_with_tokens, listed_account.id,
                                &AccountInfo::GetAccountId);
    if (it != accounts_with_tokens.end()) {
      accounts.push_back(*it);
    }
  }
#endif

  return accounts;
}

std::vector<AccountInfo> GetOrderedAccountsForDisplay(
    const IdentityManager& identity_manager,
    const AccountPreviewDataService* account_preview_data_service,
    const PrefService* local_state) {
  std::vector<AccountInfo> accounts =
      GetOrderedAccountsForDisplay(&identity_manager, local_state);
  if (!account_preview_data_service ||
      identity_manager.HasPrimaryAccount(ConsentLevel::kSignin)) {
    return accounts;
  }

  std::optional<AccountPreviewDataService::AccountPreviewPreference>
      preferred_preference =
          account_preview_data_service->GetPreferredAccountForSignin();
  if (!preferred_preference.has_value()) {
    return accounts;
  }

  auto it = std::ranges::find(accounts, preferred_preference->gaia_id,
                              &AccountInfo::GetGaiaId);
  if (it != accounts.end()) {
    // Rotate the subrange [begin, it + 1) so the preferred account at `it`
    // moves to the front while preserving the relative order of all other
    // accounts.
    std::rotate(accounts.begin(), it, it + 1);
  }

  return accounts;
}

AccountInfo GetSingleAccountForPromos(
    const IdentityManager* identity_manager,
    const AccountPreviewDataService* account_preview_data_service,
    const PrefService* local_state) {
  std::vector<AccountInfo> accounts = GetOrderedAccountsForDisplay(
      CHECK_DEREF(identity_manager), account_preview_data_service, local_state);
  return accounts.empty() ? AccountInfo() : accounts[0];
}

}  // namespace signin
