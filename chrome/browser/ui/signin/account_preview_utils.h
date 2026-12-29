// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_SIGNIN_ACCOUNT_PREVIEW_UTILS_H_
#define CHROME_BROWSER_UI_SIGNIN_ACCOUNT_PREVIEW_UTILS_H_

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

#include "components/signin/public/browser/account_preview_data_service.h"
#include "components/sync/base/data_type.h"
#include "components/sync_device_info/device_info.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"

namespace signin {

// Returns a formatted subtitle string for a signin promo based on the account
// preview preference, or std::nullopt if preference contains no preferred
// data types.
std::optional<std::string> GetAccountPreviewPromoSubtitle(
    const AccountPreviewDataService::AccountPreviewPreference& preference);

// Returns a formatted subtitle string for the profile menu signin promo based
// on the account preview preference and user email, or std::nullopt if
// preference contains no preferred data types.
std::optional<std::string> GetAccountPreviewProfileMenuSubtitle(
    std::string_view email,
    const AccountPreviewDataService::AccountPreviewPreference& preference);

// Returns a formatted subtitle string for the Settings signin promo based on
// the account preview preference, or std::nullopt if preference contains no
// preferred data types.
std::optional<std::string> GetAccountPreviewSettingsPromoSubtitle(
    const AccountPreviewDataService::AccountPreviewPreference& preference);

// Returns a formatted subtitle string for the history page signin promo when
// the user is signed in without history sync, based on the account preview
// preference.
std::string GetAccountPreviewHistorySignedInPromoSubtitle(
    const AccountPreviewDataService::AccountPreviewPreference& preference);

// Returns a formatted subtitle string for the history page signin promo based
// on the account preview preference and user email, or std::nullopt if
// preference contains no preferred data types.
std::optional<std::string> GetAccountPreviewHistoryPromoSubtitle(
    std::string_view email,
    const AccountPreviewDataService::AccountPreviewPreference& preference);

// Returns a formatted subtitle string for the recent tabs signin promo when
// the user is signed in without history sync, based on the account preview
// preference and user email.
std::string GetAccountPreviewRecentTabsSignedInPromoSubtitle(
    std::string_view email,
    const AccountPreviewDataService::AccountPreviewPreference& preference);

// Returns a formatted subtitle string for the recent tabs signin promo based
// on the account preview preference, or std::nullopt if preference contains no
// preferred data types.
std::optional<std::string> GetAccountPreviewRecentTabsPromoSubtitle(
    const AccountPreviewDataService::AccountPreviewPreference& preference);

// Returns a formatted subtitle string for the profile separation (multi-user)
// intercept bubble with account preview, or std::nullopt if preference contains
// no preferred data types.
std::optional<std::string> GetAccountPreviewProfileSeparationSubtitle(
    std::string_view existing_account_given_name,
    std::string_view new_account_email,
    const AccountPreviewDataService::AccountPreviewPreference& preference);

// Returns a formatted title string for the bookmark manager signin promo based
// on the account preview preference.
std::u16string GetAccountPreviewBookmarkManagerPromoTitle(
    const AccountPreviewDataService::AccountPreviewPreference& preference);

// Returns a formatted title string for the password manager signin promo card
// based on the account preview preference.
std::u16string GetAccountPreviewPasswordManagerPromoTitle(
    const AccountPreviewDataService::AccountPreviewPreference& preference);

// Returns the formatted title string for the Smart Account Switching startup
// prompt bubble based on the remote device form factor and experiment arm.
std::u16string GetAccountPreviewAccountSwitchingBubbleTitle(
    const AccountPreviewDataService::AccountPreviewPreference& preference);

// Returns the formatted body string for the Smart Account Switching startup
// prompt bubble based on the remote device form factor and experiment arm.
std::u16string GetAccountPreviewAccountSwitchingBubbleBody(
    const AccountPreviewDataService::AccountPreviewPreference& preference);

// Returns a formatted summary of up to two non-zero saved-data counts for the
// target account in the Smart Account Switching startup prompt bubble (e.g.
// "36 passwords · 124 bookmarks"), ordered by `preference.preferred_data_types`
// priority (falling back to the default heuristic priority order for any
// remaining slots), or std::nullopt if no supported type has a non-zero count.
std::optional<std::u16string> GetAccountPreviewAccountSwitchingCountsSummary(
    const AccountPreviewDataService::AccountPreviewPreference& preference,
    const absl::flat_hash_map<syncer::DataType, size_t>& counts);

// Returns a formatted label for the Profile Menu "Change back to [Account]"
// row.
std::u16string GetAccountSwitchingProfileMenuButtonLabel(
    std::string_view email);

// Returns the formatted primary body string for the Smart Account Switching
// switch-back confirmation dialog for `current_account_email`, tailored to
// `remote_device_form_factor` (the most recently updated other signed-in Chrome
// device, or `std::nullopt` when no other Chrome device is available).
std::u16string GetAccountSwitchingSwitchBackConfirmationDialogBody(
    std::string_view current_account_email,
    std::optional<syncer::DeviceInfo::FormFactor> remote_device_form_factor);

}  // namespace signin

#endif  // CHROME_BROWSER_UI_SIGNIN_ACCOUNT_PREVIEW_UTILS_H_
