// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SIGNIN_ANDROID_TEST_FAKE_ACCOUNT_MANAGER_FACADE_ANDROID_H_
#define CHROME_BROWSER_SIGNIN_ANDROID_TEST_FAKE_ACCOUNT_MANAGER_FACADE_ANDROID_H_

#include <vector>

#include "base/observer_list.h"
#include "chrome/browser/signin/android/account_manager_facade_android.h"

class AccountInfo;

// Fake `AccountManagerFacadeAndroid` that doesn't use Java. The accounts are
// not available until `SetAccounts()` is called.
class FakeAccountManagerFacadeAndroid : public AccountManagerFacadeAndroid {
 public:
  FakeAccountManagerFacadeAndroid();
  ~FakeAccountManagerFacadeAndroid() override;

  // Sets the accounts and the fetch status, and notifies the observers.
  void SetAccounts(std::vector<AccountInfo> accounts,
                   bool did_account_fetch_succeed = true);

  // AccountManagerFacadeAndroid:
  void AddObserver(Observer* observer) override;
  void RemoveObserver(Observer* observer) override;
  bool AreAccountsAvailable() const override;
  std::vector<AccountInfo> GetAccounts() const override;
  bool DidAccountFetchSucceed() const override;

 private:
  bool accounts_available_ = false;
  std::vector<AccountInfo> accounts_;
  bool did_account_fetch_succeed_ = false;

  base::ObserverList<Observer> observers_;
};

#endif  // CHROME_BROWSER_SIGNIN_ANDROID_TEST_FAKE_ACCOUNT_MANAGER_FACADE_ANDROID_H_
