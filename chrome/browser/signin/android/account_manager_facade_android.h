// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SIGNIN_ANDROID_ACCOUNT_MANAGER_FACADE_ANDROID_H_
#define CHROME_BROWSER_SIGNIN_ANDROID_ACCOUNT_MANAGER_FACADE_ANDROID_H_

#include <vector>

#include "base/observer_list_types.h"

class AccountInfo;

// C++ counterpart of Java's `AccountManagerFacade`. Must be used on the UI
// thread.
class AccountManagerFacadeAndroid {
 public:
  class Observer : public base::CheckedObserver {
   public:
    // Called every time `AccountManagerFacade` notifies its observers.
    virtual void OnAccountsChanged() = 0;
  };

  AccountManagerFacadeAndroid() = default;
  AccountManagerFacadeAndroid(const AccountManagerFacadeAndroid&) = delete;
  AccountManagerFacadeAndroid& operator=(const AccountManagerFacadeAndroid&) =
      delete;
  virtual ~AccountManagerFacadeAndroid() = default;

  virtual void AddObserver(Observer* observer) = 0;
  virtual void RemoveObserver(Observer* observer) = 0;

  // Whether the accounts were received from `AccountManagerFacade` at least
  // once.
  virtual bool AreAccountsAvailable() const = 0;

  // The accounts last received from `AccountManagerFacade`.
  virtual std::vector<AccountInfo> GetAccounts() const = 0;

  // See `AccountManagerFacade.didAccountFetchSucceed()`. Updated together with
  // `GetAccounts()`.
  virtual bool DidAccountFetchSucceed() const = 0;
};

#endif  // CHROME_BROWSER_SIGNIN_ANDROID_ACCOUNT_MANAGER_FACADE_ANDROID_H_
