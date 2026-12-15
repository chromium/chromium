// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/common/credential_provider/credential_store_util.h"

#import <algorithm>
#import <vector>

#import "base/barrier_callback.h"
#import "ios/chrome/common/credential_provider/credential_store.h"

namespace credential_store_util {

namespace {

// Wrapper around an NSArray of Credential and its originating store index, so
// results can be stored in a C++ collection and merged in original store order.
struct CredentialFetchResult {
  NSUInteger store_index;
  NSArray<id<Credential>>* credentials;
};

// Merges `results` in their original store order and deduplicates by
// `recordIdentifier`, preferring earlier stores.
NSArray<id<Credential>>* Merge(std::vector<CredentialFetchResult> results) {
  std::ranges::sort(results, {}, &CredentialFetchResult::store_index);

  NSMutableArray<NSArray<id<Credential>>*>* credential_lists =
      [NSMutableArray arrayWithCapacity:results.size()];
  for (const CredentialFetchResult& result : results) {
    if (result.credentials) {
      [credential_lists addObject:result.credentials];
    }
  }
  return MergeCredentials(credential_lists);
}

}  // namespace

NSArray<id<Credential>>* MergeCredentials(
    NSArray<NSArray<id<Credential>>*>* credential_lists) {
  NSUInteger total_count = 0;
  for (NSArray<id<Credential>>* credentials in credential_lists) {
    total_count += credentials.count;
  }

  NSMutableArray<id<Credential>>* merged_result =
      [[NSMutableArray alloc] initWithCapacity:total_count];
  NSMutableSet<NSString*>* seen_record_identifiers =
      [[NSMutableSet alloc] initWithCapacity:total_count];

  for (NSArray<id<Credential>>* credentials in credential_lists) {
    for (id<Credential> credential in credentials) {
      NSString* record_identifier = credential.recordIdentifier;
      if (!record_identifier.length ||
          [seen_record_identifiers containsObject:record_identifier]) {
        continue;
      }
      [seen_record_identifiers addObject:record_identifier];
      [merged_result addObject:credential];
    }
  }
  return merged_result;
}

void ReadFromMultipleCredentialStoresAsync(
    NSArray<id<CredentialStore>>* stores,
    base::OnceCallback<void(NSArray<id<Credential>>*)> completion) {
  // BarrierCallback collects the output of each individual read, and only
  // once all results are accumulated will it merge the results and finally
  // invoke `completion`. It is thread-safe, but `completion` will be run
  // synchronously on the thread where the last read occurred.
  const NSUInteger store_count = stores.count;
  auto accumulator = base::BarrierCallback<CredentialFetchResult>(
      store_count, base::BindOnce(&Merge).Then(std::move(completion)));

  for (NSUInteger i = 0; i < store_count; ++i) {
    // Create one single-use instance (copy) of `accumulator` per store/block.
    // These instances share state. Use __block to prevent a needless second
    // copy (once on this line, once when the block is created).
    __block base::OnceCallback<void(CredentialFetchResult)>
        accumulator_instance = accumulator;
    [stores[i]
        getCredentialsWithCompletion:^(NSArray<id<Credential>>* credentials) {
          std::move(accumulator_instance)
              .Run({.store_index = i, .credentials = credentials});
        }];
  }
}

}  // namespace credential_store_util
