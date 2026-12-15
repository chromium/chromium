// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/common/credential_provider/multi_store_credential_store.h"

#import "base/check.h"
#import "base/notreached.h"
#import "ios/chrome/common/credential_provider/credential.h"
#import "ios/chrome/common/credential_provider/credential_store_util.h"

@interface MultiStoreCredentialStore ()

@property(nonatomic, strong) NSArray<id<CredentialStore>>* stores;

@end

@implementation MultiStoreCredentialStore

- (instancetype)initWithStores:(NSArray<id<CredentialStore>>*)stores {
  DCHECK(stores);
  self = [super init];
  if (self) {
    _stores = stores;
  }
  return self;
}

#pragma mark - CredentialStore

- (NSArray<id<Credential>>*)credentials {
  NSArray<id<CredentialStore>>* stores = self.stores;
  NSMutableArray<NSArray<id<Credential>>*>* credentialLists =
      [NSMutableArray arrayWithCapacity:stores.count];
  for (id<CredentialStore> store in stores) {
    NSArray<id<Credential>>* storeCredentials = store.credentials;
    if (storeCredentials) {
      [credentialLists addObject:storeCredentials];
    }
  }
  return credential_store_util::MergeCredentials(credentialLists);
}

- (void)getCredentialsWithCompletion:(CredentialFetchCompletion)completion {
  credential_store_util::ReadFromMultipleCredentialStoresAsync(
      self.stores,
      base::BindOnce(
          [](CredentialFetchCompletion completion,
             NSArray<id<Credential>>* credentials) { completion(credentials); },
          std::move(completion)));
}

- (id<Credential>)credentialWithRecordIdentifier:(NSString*)recordIdentifier {
  DCHECK(recordIdentifier.length);
  for (id<CredentialStore> store in self.stores) {
    id<Credential> credential =
        [store credentialWithRecordIdentifier:recordIdentifier];
    if (credential) {
      return credential;
    }
  }
  return nil;
}

@end
