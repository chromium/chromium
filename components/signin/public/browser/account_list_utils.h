// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SIGNIN_PUBLIC_BROWSER_ACCOUNT_LIST_UTILS_H_
#define COMPONENTS_SIGNIN_PUBLIC_BROWSER_ACCOUNT_LIST_UTILS_H_

#include <vector>

class AccountInfo;
class PrefService;

namespace signin {

class AccountPreviewDataService;
class IdentityManager;

// Returns candidate accounts in the platform's unmodified default order,
// without preferred-account reordering:
// - If signed in to Chrome, the primary account is always returned first.
// - On iOS: device accounts in system keychain order.
// - On Android: accounts with refresh tokens in device order.
// - On Desktop: accounts with refresh tokens in Gaia cookie jar order.
//
// If `local_state` is provided, accounts that are not eligible to become the
// primary account (see `GetPrimaryAccountEligibility()`) are filtered out.
//
// Use `GetOrderedAccountsForDisplay()` instead to promote the preferred
// account for sign-in.
std::vector<AccountInfo> GetAccountsInDefaultOrder(
    const IdentityManager* identity_manager,
    const PrefService* local_state = nullptr);

// Returns candidate accounts ordered for display in sign-in promos or UI.
// Starts from `GetAccountsInDefaultOrder(&identity_manager, local_state)` and
// promotes `account_preview_data_service->GetPreferredAccountForSignin()` to
// the front when `identity_manager` has no primary account and
// `account_preview_data_service` is non-null.
// `account_preview_data_service` and `local_state` may be null.
std::vector<AccountInfo> GetOrderedAccountsForDisplay(
    const IdentityManager& identity_manager,
    const AccountPreviewDataService* account_preview_data_service,
    const PrefService* local_state);

// Returns single account to use in promos. If `account_preview_data_service` is
// non-null and has a preferred account for signin, that account is returned.
// Otherwise, returns the default account for promo.
// `account_preview_data_service` and `local_state` may be null.
AccountInfo GetSingleAccountForPromos(
    const IdentityManager* identity_manager,
    const AccountPreviewDataService* account_preview_data_service,
    const PrefService* local_state);

}  // namespace signin

#endif  // COMPONENTS_SIGNIN_PUBLIC_BROWSER_ACCOUNT_LIST_UTILS_H_
