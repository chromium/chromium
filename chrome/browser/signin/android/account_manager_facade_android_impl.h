// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SIGNIN_ANDROID_ACCOUNT_MANAGER_FACADE_ANDROID_IMPL_H_
#define CHROME_BROWSER_SIGNIN_ANDROID_ACCOUNT_MANAGER_FACADE_ANDROID_IMPL_H_

#include <vector>

#include "base/observer_list.h"
#include "base/sequence_checker.h"
#include "chrome/browser/signin/android/account_manager_facade_android.h"
#include "chrome/browser/signin/services/android/jni_headers/AccountManagerFacadeBridge_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

class AccountInfo;

// `AccountManagerFacadeAndroid` backed by Java's `AccountManagerFacade`,
// through a Java `AccountManagerFacadeBridge`.
class AccountManagerFacadeAndroidImpl : public AccountManagerFacadeAndroid {
 public:
  AccountManagerFacadeAndroidImpl();
  ~AccountManagerFacadeAndroidImpl() override;

  // AccountManagerFacadeAndroid:
  void AddObserver(Observer* observer) override;
  void RemoveObserver(Observer* observer) override;
  bool AreAccountsAvailable() const override;
  std::vector<AccountInfo> GetAccounts() const override;
  bool DidAccountFetchSucceed() const override;

  // Called by Java.
  jni_zero::JniRawPtr<AccountManagerFacadeAndroidImpl> GetRawPtr();
  void OnAccountsChanged(std::vector<AccountInfo> accounts,
                         bool did_account_fetch_succeed);

 private:
  SEQUENCE_CHECKER(sequence_checker_);

  bool accounts_available_ = false;
  std::vector<AccountInfo> accounts_;
  bool did_account_fetch_succeed_ = false;

  base::ObserverList<Observer> observers_;

  jni_zero::ScopedJavaGlobalRef<JAccountManagerFacadeBridge> java_bridge_;
};

#endif  // CHROME_BROWSER_SIGNIN_ANDROID_ACCOUNT_MANAGER_FACADE_ANDROID_IMPL_H_
