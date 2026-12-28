// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/signin/public/identity_manager/ios/fake_device_accounts_provider.h"

#include <cstddef>

#include "base/check.h"
#include "base/check_op.h"
#include "base/notreached.h"
#include "base/strings/stringprintf.h"
#include "base/time/time.h"
#include "google_apis/gaia/gaia_id.h"

struct FakeDeviceAccountsProvider::AccountEntry {
  DeviceAccountInfo account_info;
  bool in_profile = true;
};

FakeDeviceAccountsProvider::FakeDeviceAccountsProvider() = default;

FakeDeviceAccountsProvider::~FakeDeviceAccountsProvider() = default;

void FakeDeviceAccountsProvider::AddObserver(Observer* observer) {
  observer_list_.AddObserver(observer);
}

void FakeDeviceAccountsProvider::RemoveObserver(Observer* observer) {
  observer_list_.RemoveObserver(observer);
}

void FakeDeviceAccountsProvider::GetAccessToken(
    const GaiaId& account_id,
    const std::string& client_id,
    const std::set<std::string>& scopes,
    AccessTokenCallback callback) {
  requests_.push_back(AccessTokenRequest(account_id, std::move(callback)));
}

std::vector<DeviceAccountsProvider::DeviceAccountInfo>
FakeDeviceAccountsProvider::GetAccountsForProfile() const {
  std::vector<DeviceAccountInfo> profile_accounts;
  for (const AccountEntry& entry : accounts_) {
    if (entry.in_profile) {
      profile_accounts.push_back(entry.account_info);
    }
  }
  return profile_accounts;
}

std::vector<DeviceAccountsProvider::DeviceAccountInfo>
FakeDeviceAccountsProvider::GetAccountsOnDevice() const {
  std::vector<DeviceAccountInfo> device_accounts;
  device_accounts.reserve(accounts_.size());
  for (const AccountEntry& entry : accounts_) {
    device_accounts.push_back(entry.account_info);
  }
  return device_accounts;
}

DeviceAccountsProvider::DeviceAccountInfo
FakeDeviceAccountsProvider::AddAccount(const GaiaId& gaia,
                                       const std::string& email) {
  DeviceAccountsProvider::DeviceAccountInfo account(gaia, email, "");
  accounts_.push_back({account, /*in_profile=*/true});
  FireOnAccountsOnDeviceChanged();
  return account;
}

DeviceAccountsProvider::DeviceAccountInfo
FakeDeviceAccountsProvider::AddAccountOnDeviceOnly(const GaiaId& gaia,
                                                   const std::string& email) {
  DeviceAccountsProvider::DeviceAccountInfo account(gaia, email, "");
  accounts_.push_back({account, /*in_profile=*/false});
  FireOnAccountsOnDeviceChanged();
  return account;
}

DeviceAccountsProvider::DeviceAccountInfo
FakeDeviceAccountsProvider::UpdateAccount(const GaiaId& gaia,
                                          const std::string& email) {
  for (AccountEntry& entry : accounts_) {
    if (entry.account_info.GetGaiaId() != gaia) {
      continue;
    }
    entry.account_info =
        DeviceAccountInfo(gaia, email, entry.account_info.GetHostedDomain());
    FireAccountOnDeviceUpdated(entry.account_info);
    return entry.account_info;
  }
  NOTREACHED() << "Account with Gaia ID " << gaia << " not found";
}

void FakeDeviceAccountsProvider::RemoveAccount(const GaiaId& gaia) {
  size_t erased = std::erase_if(accounts_, [&gaia](const AccountEntry& entry) {
    return entry.account_info.GetGaiaId() == gaia;
  });
  CHECK_EQ(erased, 1u) << "Account with Gaia ID " << gaia << " not found";
  FireOnAccountsOnDeviceChanged();
}

void FakeDeviceAccountsProvider::SetAccountInProfile(const GaiaId& gaia,
                                                     bool in_profile) {
  for (AccountEntry& entry : accounts_) {
    if (entry.account_info.GetGaiaId() == gaia) {
      entry.in_profile = in_profile;
      return;
    }
  }
  NOTREACHED() << "Account with Gaia ID " << gaia << " not found";
}

void FakeDeviceAccountsProvider::ClearAccounts() {
  accounts_.clear();
  FireOnAccountsOnDeviceChanged();
}

void FakeDeviceAccountsProvider::FireAccountOnDeviceUpdatedForTesting(
    const DeviceAccountInfo& account) {
  FireAccountOnDeviceUpdated(account);
}

void FakeDeviceAccountsProvider::IssueAccessTokenForAllRequests() {
  for (auto& pair : requests_) {
    AccessTokenInfo info{base::StringPrintf("fake_access_token [account=%s]",
                                            pair.first.ToString().c_str()),
                         base::Time::Now() + base::Hours(1)};
    std::move(pair.second).Run(base::ok(std::move(info)));
  }
  requests_.clear();
}

void FakeDeviceAccountsProvider::IssueAccessTokenErrorForAllRequests() {
  for (auto& pair : requests_) {
    std::move(pair.second)
        .Run(base::unexpected(
            GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
                GoogleServiceAuthError::InvalidGaiaCredentialsReason::
                    CREDENTIALS_REJECTED_BY_SERVER)));
  }
  requests_.clear();
}

void FakeDeviceAccountsProvider::FireOnAccountsOnDeviceChanged() {
  for (auto& observer : observer_list_) {
    observer.OnAccountsOnDeviceChanged();
  }
}

void FakeDeviceAccountsProvider::FireAccountOnDeviceUpdated(
    const DeviceAccountInfo& account) {
  for (auto& observer : observer_list_) {
    observer.OnAccountOnDeviceUpdated(account);
  }
}
