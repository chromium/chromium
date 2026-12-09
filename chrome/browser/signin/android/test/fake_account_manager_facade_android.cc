// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/signin/android/test/fake_account_manager_facade_android.h"

#include <utility>
#include <vector>

#include "components/signin/public/identity_manager/account_info.h"

FakeAccountManagerFacadeAndroid::FakeAccountManagerFacadeAndroid() = default;

FakeAccountManagerFacadeAndroid::~FakeAccountManagerFacadeAndroid() = default;

void FakeAccountManagerFacadeAndroid::SetAccounts(
    std::vector<AccountInfo> accounts,
    bool did_account_fetch_succeed) {
  accounts_available_ = true;
  accounts_ = std::move(accounts);
  did_account_fetch_succeed_ = did_account_fetch_succeed;
  for (Observer& observer : observers_) {
    observer.OnAccountsChanged();
  }
}

void FakeAccountManagerFacadeAndroid::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void FakeAccountManagerFacadeAndroid::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

bool FakeAccountManagerFacadeAndroid::AreAccountsAvailable() const {
  return accounts_available_;
}

std::vector<AccountInfo> FakeAccountManagerFacadeAndroid::GetAccounts() const {
  return accounts_;
}

bool FakeAccountManagerFacadeAndroid::DidAccountFetchSucceed() const {
  return did_account_fetch_succeed_;
}
