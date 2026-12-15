// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_COMMON_CREDENTIAL_PROVIDER_CREDENTIAL_STORE_UTIL_H_
#define IOS_CHROME_COMMON_CREDENTIAL_PROVIDER_CREDENTIAL_STORE_UTIL_H_

#import <Foundation/Foundation.h>

#import "base/functional/callback.h"
#import "ios/chrome/common/credential_provider/credential.h"
#import "ios/chrome/common/credential_provider/credential_store.h"

namespace credential_store_util {

// Merges `credential_lists` and deduplicates credentials by `recordIdentifier`.
// When multiple credentials share a `recordIdentifier`, the first occurrence in
// `credential_lists` takes precedence. Credentials with a `nil` or empty
// `recordIdentifier` are omitted.
NSArray<id<Credential>>* MergeCredentials(
    NSArray<NSArray<id<Credential>>*>* credential_lists);

// Triggers asynchronous reads of each store in `stores`, merges and
// deduplicates the results by `recordIdentifier`, and finally invokes
// `completion`. When multiple credentials share a `recordIdentifier`, the
// earlier store in `stores` takes precedence. Credentials with a `nil` or empty
// `recordIdentifier` are omitted. Note that `completion` is not guaranteed to
// run on the same thread where this method was invoked.
void ReadFromMultipleCredentialStoresAsync(
    NSArray<id<CredentialStore>>* stores,
    base::OnceCallback<void(NSArray<id<Credential>>*)> completion);

}  // namespace credential_store_util

#endif  // IOS_CHROME_COMMON_CREDENTIAL_PROVIDER_CREDENTIAL_STORE_UTIL_H_
