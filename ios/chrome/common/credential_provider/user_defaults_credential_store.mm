// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/common/credential_provider/user_defaults_credential_store.h"

// Persistence backend for `UserDefaultsCredentialStore` that reads and writes
// archived credential data independently of the store instance lifetime.
@interface UserDefaultsCredentialStoragePersistence
    : NSObject <CredentialStoragePersistence>

// Initializes the persistence backend storing archived data at `key` inside
// `userDefaults`.
- (instancetype)initWithUserDefaults:(NSUserDefaults*)userDefaults
                                 key:(NSString*)key NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

@end

@implementation UserDefaultsCredentialStoragePersistence {
  // `NSUserDefaults` suite storing the archived credential blob.
  NSUserDefaults* _userDefaults;
  // Copied `NSUserDefaults` key under which the archived credential data is
  // stored.
  NSString* _key;
}

#pragma mark - Public

- (instancetype)initWithUserDefaults:(NSUserDefaults*)userDefaults
                                 key:(NSString*)key {
  self = [super init];
  if (self) {
    _userDefaults = userDefaults;
    _key = [key copy];
  }
  return self;
}

#pragma mark - CredentialStoragePersistence

- (NSMutableDictionary<NSString*, ArchivableCredential*>*)loadStorage {
  NSData* data = [_userDefaults dataForKey:_key];
  return [MemoryCredentialStore unarchiveStorageFromData:data];
}

- (NSError*)saveArchivedData:(NSData*)archivedData {
  [_userDefaults setObject:archivedData forKey:_key];
  return nil;
}

@end

@implementation UserDefaultsCredentialStore

#pragma mark - Public

- (instancetype)initWithUserDefaults:(NSUserDefaults*)userDefaults
                                 key:(NSString*)key {
  UserDefaultsCredentialStoragePersistence* persistence =
      [[UserDefaultsCredentialStoragePersistence alloc]
          initWithUserDefaults:userDefaults
                           key:key];
  return [super initWithPersistence:persistence];
}

@end
