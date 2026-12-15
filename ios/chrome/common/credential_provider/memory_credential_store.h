// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_COMMON_CREDENTIAL_PROVIDER_MEMORY_CREDENTIAL_STORE_H_
#define IOS_CHROME_COMMON_CREDENTIAL_PROVIDER_MEMORY_CREDENTIAL_STORE_H_

#import <Foundation/Foundation.h>

#import "ios/chrome/common/credential_provider/credential_store.h"

@class ArchivableCredential;

// Persistence backend used by `MemoryCredentialStore` subclasses to load and
// save archived credential storage independently of the store instance
// lifetime. Methods are invoked serially on the store's internal background
// queue and must not re-enter the owning store.
@protocol CredentialStoragePersistence <NSObject>

// Loads the credential dictionary from persistent storage, returning `nil` if
// loading failed so later operations can retry.
- (NSMutableDictionary<NSString*, ArchivableCredential*>*)loadStorage;

// Persists `archivedData` to backing storage and returns any error.
- (NSError*)saveArchivedData:(NSData*)archivedData;

@end

// Base credential store supporting pure in-memory storage or a configurable
// `CredentialStoragePersistence` backend. All operations are serialized on
// `workingQueue`; `getCredentialsWithCompletion:` callbacks run on
// `workingQueue` and must not synchronously re-enter `CredentialStore`
// accessors on the same store.
//
// Only supports `Credentials` of class `ArchivableCredential`.
@interface MemoryCredentialStore : NSObject <MutableCredentialStore>

// The in-memory storage. Must only be accessed on `workingQueue`.
@property(nonatomic, readonly)
    NSMutableDictionary<NSString*, ArchivableCredential*>* memoryStorage;

// Serial working queue used to synchronize storage access and offload
// expensive get and persistence operations. Meant for use when subclassing.
@property(nonatomic, readonly) dispatch_queue_t workingQueue;

// Unarchives a credential dictionary from `data`, returning an empty mutable
// dictionary if `data` cannot be decoded into a valid dictionary.
+ (NSMutableDictionary<NSString*, ArchivableCredential*>*)
    unarchiveStorageFromData:(NSData*)data;

// Initializes a credential store backed by `persistence`. When `persistence` is
// `nil`, falls back to pure in-memory storage. Subclasses with backing storage
// should pass a persistence object so in-flight saves outlive short-lived
// store callers.
- (instancetype)initWithPersistence:
    (id<CredentialStoragePersistence>)persistence NS_DESIGNATED_INITIALIZER;

// Initializes a pure in-memory credential store with no persistence backend.
- (instancetype)init;

// The first time the storage is used (and on subsequent accesses if a previous
// call returned `nil`), this method will be called serially on `workingQueue`
// to populate `memoryStorage`. The default implementation delegates to the
// configured `persistence` backend when present, or returns an empty mutable
// dictionary otherwise. Subclass overrides must not re-enter
// `self.memoryStorage` or `CredentialStore` accessors. Meant for subclassing.
- (NSMutableDictionary<NSString*, ArchivableCredential*>*)loadStorage;

@end

#endif  // IOS_CHROME_COMMON_CREDENTIAL_PROVIDER_MEMORY_CREDENTIAL_STORE_H_
