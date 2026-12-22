// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SIGNIN_INTERNAL_IDENTITY_MANAGER_ACCOUNT_CAPABILITIES_FETCHER_ANDROID_H_
#define COMPONENTS_SIGNIN_INTERNAL_IDENTITY_MANAGER_ACCOUNT_CAPABILITIES_FETCHER_ANDROID_H_

#include "base/memory/weak_ptr.h"
#include "components/signin/internal/identity_manager/account_capabilities_fetcher.h"
#include "components/signin/public/android/jni_headers/AccountCapabilitiesFetcher_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

// Android implementation of `AccountCapabilitiesFetcher`. It has a Java
// counterpart located in AccountCapabilitiesFetcher.java.
class AccountCapabilitiesFetcherAndroid : public AccountCapabilitiesFetcher {
 public:
  AccountCapabilitiesFetcherAndroid(
      const CoreAccountInfo& account_info,
      AccountCapabilitiesFetcher::FetchPriority fetch_priority,
      AccountCapabilitiesFetcher::OnSomeCapabilitiesFetchedCallback
          on_some_capabilities_fetched_callback,
      AccountCapabilitiesFetcher::OnAllFetchesCompleteCallback
          on_all_fetches_complete_callback);
  ~AccountCapabilitiesFetcherAndroid() override;

  AccountCapabilitiesFetcherAndroid(const AccountCapabilitiesFetcherAndroid&) =
      delete;
  AccountCapabilitiesFetcherAndroid& operator=(
      const AccountCapabilitiesFetcherAndroid&) = delete;

 protected:
  // AccountCapabilitiesFetcher:
  void StartImpl() override;

 private:
  void OnCapabilitiesFetchComplete(
      jni_zero::JavaRef<JAccountCapabilities> account_capabilities);

  // A reference to the Java counterpart of this object.
  jni_zero::ScopedJavaGlobalRef<JAccountCapabilitiesFetcher> java_ref_;

  base::WeakPtrFactory<AccountCapabilitiesFetcherAndroid> weak_ptr_factory_{
      this};
};

#endif  // COMPONENTS_SIGNIN_INTERNAL_IDENTITY_MANAGER_ACCOUNT_CAPABILITIES_FETCHER_ANDROID_H_
