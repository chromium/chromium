// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/signin/android/account_manager_facade_android_impl.h"

#include <jni.h>

#include <utility>
#include <vector>

#include "base/android/jni_android.h"
#include "base/sequence_checker.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize `FromJniType()` / `ToJniType()`.
#include "chrome/browser/signin/services/android/jni_headers/AccountManagerFacadeBridge_jni.h"

AccountManagerFacadeAndroidImpl::AccountManagerFacadeAndroidImpl() {
  // The Java object may synchronously call `OnAccountsChanged()` if the
  // accounts are already available.
  java_bridge_ = Java_AccountManagerFacadeBridge_create(
      base::android::AttachCurrentThread(), this);
}

AccountManagerFacadeAndroidImpl::~AccountManagerFacadeAndroidImpl() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  Java_AccountManagerFacadeBridge_destroy(base::android::AttachCurrentThread(),
                                          java_bridge_);
}

void AccountManagerFacadeAndroidImpl::AddObserver(Observer* observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  observers_.AddObserver(observer);
}

void AccountManagerFacadeAndroidImpl::RemoveObserver(Observer* observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  observers_.RemoveObserver(observer);
}

bool AccountManagerFacadeAndroidImpl::AreAccountsAvailable() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return accounts_available_;
}

std::vector<AccountInfo> AccountManagerFacadeAndroidImpl::GetAccounts() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return accounts_;
}

bool AccountManagerFacadeAndroidImpl::DidAccountFetchSucceed() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return did_account_fetch_succeed_;
}

jni_zero::JniRawPtr<AccountManagerFacadeAndroidImpl>
AccountManagerFacadeAndroidImpl::GetRawPtr(JNIEnv* env) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return jni_zero::MakeRaw(this);
}

void AccountManagerFacadeAndroidImpl::OnAccountsChanged(
    JNIEnv* env,
    std::vector<AccountInfo> accounts,
    bool did_account_fetch_succeed) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  accounts_available_ = true;
  accounts_ = std::move(accounts);
  did_account_fetch_succeed_ = did_account_fetch_succeed;
  for (Observer& observer : observers_) {
    observer.OnAccountsChanged();
  }
}

DEFINE_JNI(AccountManagerFacadeBridge)
