// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SIGNIN_PUBLIC_IDENTITY_MANAGER_IOS_FAKE_DEVICE_ACCOUNTS_PROVIDER_H_
#define COMPONENTS_SIGNIN_PUBLIC_IDENTITY_MANAGER_IOS_FAKE_DEVICE_ACCOUNTS_PROVIDER_H_

#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/observer_list.h"
#include "components/signin/public/identity_manager/ios/device_accounts_provider.h"
#include "google_apis/gaia/gaia_id.h"

// Mock class of DeviceAccountsProvider for testing.
class FakeDeviceAccountsProvider : public DeviceAccountsProvider {
 public:
  FakeDeviceAccountsProvider();

  FakeDeviceAccountsProvider(const FakeDeviceAccountsProvider&) = delete;
  FakeDeviceAccountsProvider& operator=(const FakeDeviceAccountsProvider&) =
      delete;

  ~FakeDeviceAccountsProvider() override;

  void AddObserver(Observer* observer) override;
  void RemoveObserver(Observer* observer) override;

  // DeviceAccountsProvider
  void GetAccessToken(const GaiaId& account_id,
                      const std::string& client_id,
                      const std::set<std::string>& scopes,
                      AccessTokenCallback callback) override;
  std::vector<DeviceAccountInfo> GetAccountsForProfile() const override;
  std::vector<DeviceAccountInfo> GetAccountsOnDevice() const override;

  // Methods to configure this fake provider.
  DeviceAccountInfo AddAccount(const GaiaId& gaia, const std::string& email);
  // Adds an account that exists on the device (returned by
  // `GetAccountsOnDevice()`), but is not assigned to the current profile
  // (omitted from `GetAccountsForProfile()`).
  DeviceAccountInfo AddAccountOnDeviceOnly(const GaiaId& gaia,
                                           const std::string& email);
  // An account with this `gaia` must have previously been added via
  // `AddAccount` or `AddAccountOnDeviceOnly`.
  DeviceAccountInfo UpdateAccount(const GaiaId& gaia, const std::string& email);
  // Removes the account with `gaia` from the device and notifies observers.
  void RemoveAccount(const GaiaId& gaia);
  // Updates whether the account with `gaia` is assigned to the current profile
  // without firing `OnAccountsOnDeviceChanged()`.
  void SetAccountInProfile(const GaiaId& gaia, bool in_profile);
  void ClearAccounts();
  // Fires `OnAccountOnDeviceUpdated()` directly for testing edge cases such as
  // updates for accounts not currently returned by `GetAccountsOnDevice()`.
  void FireAccountOnDeviceUpdatedForTesting(const DeviceAccountInfo& account);

  // Issues access token responses.
  void IssueAccessTokenForAllRequests();
  void IssueAccessTokenErrorForAllRequests();

 private:
  struct AccountEntry;
  using AccessTokenRequest = std::pair<GaiaId, AccessTokenCallback>;

  void FireOnAccountsOnDeviceChanged();
  void FireAccountOnDeviceUpdated(const DeviceAccountInfo& account);

  // TODO(crbug.com/484371187): Investigate if reentrancy can be removed.
  base::ObserverList<
      Observer,
      true,
      base::ObserverListReentrancyPolicy::kAllowReentrancyUntriaged>
      observer_list_;
  std::vector<AccountEntry> accounts_;
  std::vector<AccessTokenRequest> requests_;
};

#endif  // COMPONENTS_SIGNIN_PUBLIC_IDENTITY_MANAGER_IOS_FAKE_DEVICE_ACCOUNTS_PROVIDER_H_
