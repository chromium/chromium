// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/common/credential_provider/memory_credential_store.h"

#import <utility>
#import <vector>

#import "base/apple/foundation_util.h"
#import "base/check.h"
#import "base/logging.h"
#import "base/strings/sys_string_conversions.h"
#import "ios/chrome/common/credential_provider/archivable_credential.h"

using CredentialStoreSaveCompletion = void (^)(NSError* error);

namespace {

// Represents a write queued while `loadStorage` transiently returned `nil` so
// it can be replayed once storage recovers.
struct PendingMutation {
  enum class Kind {
    kRemoveAll,
    kSet,
    kRemove,
  };

  Kind kind;
  NSString* record_identifier = nil;
  ArchivableCredential* credential = nil;
};

// Applies `mutation` to `storage`.
void ApplyMutation(
    NSMutableDictionary<NSString*, ArchivableCredential*>* storage,
    const PendingMutation& mutation) {
  switch (mutation.kind) {
    case PendingMutation::Kind::kRemoveAll:
      [storage removeAllObjects];
      return;
    case PendingMutation::Kind::kSet:
      storage[mutation.record_identifier] = mutation.credential;
      return;
    case PendingMutation::Kind::kRemove:
      storage[mutation.record_identifier] = nil;
      return;
  }
}

// Dispatches `completion` asynchronously to the main queue if non-nil. Runs
// asynchronously so `workingQueue` is not blocked (avoiding deadlocks if the
// main thread synchronously queries the store), and uses GCD instead of
// Chromium task runners because `ios/chrome/common/credential_provider` is
// shared with iOS app extensions where Chromium's task scheduler is
// unavailable.
void DispatchSaveCompletion(CredentialStoreSaveCompletion completion,
                            NSError* error) {
  if (!completion) {
    return;
  }
  dispatch_async(dispatch_get_main_queue(), ^{
    completion(error);
  });
}

// Returns an error indicating that credential storage could not be loaded.
NSError* StorageLoadFailedError() {
  return [[NSError alloc]
      initWithDomain:NSCocoaErrorDomain
                code:NSFileReadUnknownError
            userInfo:@{
              NSLocalizedDescriptionKey :
                  @"Unable to load credential storage before saving."
            }];
}

}  // namespace

// Owns the serial synchronization queue, in-memory storage dictionary, pending
// mutation journal, and persistence backend so async blocks operate on this
// worker without strongly capturing `MemoryCredentialStore`.
//
// Threading and synchronization invariants:
// - `workingQueue` (a `DISPATCH_QUEUE_SERIAL` queue) and `hasPersistence` are
//   immutable after initialization and may be read from any thread.
// - All storage, mutation, and persistence methods (`ensureStorage`,
//   `loadFromPersistence`, `allCredentials`,
//   `credentialWithRecordIdentifier:`, `removeAllCredentials`,
//   `setCredential:`, `removeCredentialWithRecordIdentifier:`, and
//   `saveWithCompletion:`) must be invoked on `workingQueue`, which strictly
//   serializes every read, lazy load, mutation, and save without locks.
// - Callers mutating the dictionary returned by `ensureStorage` must likewise
//   run on `workingQueue`.
// - Because `workingQueue` is serial, `loadStorage`, `saveArchivedData:`, and
//   `getCredentialsWithCompletion:` callbacks must not synchronously re-enter
//   the owning store.
@interface CredentialStorageWorker : NSObject

// Serial queue used to synchronize all storage reads, mutations, and saves.
@property(nonatomic, readonly) dispatch_queue_t workingQueue;

// Whether this worker is backed by a `CredentialStoragePersistence` instance.
@property(nonatomic, readonly) BOOL hasPersistence;

// Initializes a worker weakly referencing `owner` and retaining `persistence`.
- (instancetype)initWithOwner:(MemoryCredentialStore*)owner
                  persistence:(id<CredentialStoragePersistence>)persistence
    NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

// Ensures storage is initialized on `workingQueue`, returning `nil` if loading
// transiently fails.
- (NSMutableDictionary<NSString*, ArchivableCredential*>*)ensureStorage;

// Loads initial storage from `persistence`, or returns an empty mutable
// dictionary when no persistence backend is configured.
- (NSMutableDictionary<NSString*, ArchivableCredential*>*)loadFromPersistence;

// Returns all credentials currently stored (initializing lazily if needed).
- (NSArray<id<Credential>>*)allCredentials;

// Returns the credential matching `recordIdentifier`, if present.
- (id<Credential>)credentialWithRecordIdentifier:(NSString*)recordIdentifier;

// Clears stored credentials or buffers a remove-all mutation until load
// recovers.
- (void)removeAllCredentials;

// Adds or overwrites `credential`, or buffers the write until load recovers.
- (void)setCredential:(ArchivableCredential*)credential;

// Removes `recordIdentifier`, or buffers the removal until load recovers.
- (void)removeCredentialWithRecordIdentifier:(NSString*)recordIdentifier;

// Archives current storage, writes it via `persistence`, and dispatches
// `completion` asynchronously to the main queue.
- (void)saveWithCompletion:(CredentialStoreSaveCompletion)completion;

@end

@implementation CredentialStorageWorker {
  // Non-owning reference to the `MemoryCredentialStore` that created this
  // worker; becomes `nil` if the store deallocates before queued work runs.
  __weak MemoryCredentialStore* _owner;
  // Persistence backend used to load and save archives, or `nil` for pure
  // in-memory stores.
  id<CredentialStoragePersistence> _persistence;
  // Lazily loaded credential dictionary keyed by `recordIdentifier`, accessed
  // exclusively on `workingQueue`; `nil` until storage first loads.
  NSMutableDictionary<NSString*, ArchivableCredential*>* _storage;
  // Ordered writes buffered while `loadStorage` transiently returns `nil`,
  // accessed exclusively on `workingQueue` and cleared once replayed onto
  // `_storage`.
  std::vector<PendingMutation> _pendingMutations;
}

#pragma mark - Public

- (instancetype)initWithOwner:(MemoryCredentialStore*)owner
                  persistence:(id<CredentialStoragePersistence>)persistence {
  self = [super init];
  if (self) {
    _owner = owner;
    _persistence = persistence;
    // Use a serial GCD queue instead of a Chromium task runner because
    // `ios/chrome/common/credential_provider` is shared with iOS app extensions
    // where Chromium's task scheduler is unavailable, and
    // `MemoryCredentialStore` exposes `workingQueue` as a `dispatch_queue_t`.
    _workingQueue = dispatch_queue_create(nullptr, DISPATCH_QUEUE_SERIAL);
  }
  return self;
}

- (BOOL)hasPersistence {
  return _persistence != nil;
}

- (NSMutableDictionary<NSString*, ArchivableCredential*>*)ensureStorage {
  [self assertOnWorkingQueue];
  if (_storage) {
    return _storage;
  }
  NSMutableDictionary<NSString*, ArchivableCredential*>* loaded = nil;
  MemoryCredentialStore* owner = _owner;
  if (owner) {
    loaded = [owner loadStorage];
  } else if (_persistence) {
    loaded = [_persistence loadStorage];
  } else {
    // Pure in-memory store whose owner deallocated has no backing store to fail
    // against; start from an empty dictionary so queued operations still run.
    loaded = [[NSMutableDictionary alloc] init];
  }
  if (!loaded) {
    return nil;
  }
  for (const PendingMutation& mutation : _pendingMutations) {
    ApplyMutation(loaded, mutation);
  }
  _pendingMutations.clear();
  _storage = loaded;
  return _storage;
}

- (NSMutableDictionary<NSString*, ArchivableCredential*>*)loadFromPersistence {
  [self assertOnWorkingQueue];
  return _persistence ? [_persistence loadStorage]
                      : [[NSMutableDictionary alloc] init];
}

- (NSArray<id<Credential>>*)allCredentials {
  NSMutableDictionary<NSString*, ArchivableCredential*>* storage =
      [self ensureStorage];
  return storage ? storage.allValues : @[];
}

- (id<Credential>)credentialWithRecordIdentifier:(NSString*)recordIdentifier {
  NSMutableDictionary<NSString*, ArchivableCredential*>* storage =
      [self ensureStorage];
  return storage[recordIdentifier];
}

- (void)removeAllCredentials {
  [self applyMutation:{PendingMutation::Kind::kRemoveAll}];
}

- (void)setCredential:(ArchivableCredential*)credential {
  [self applyMutation:{PendingMutation::Kind::kSet,
                       [credential.recordIdentifier copy], credential}];
}

- (void)removeCredentialWithRecordIdentifier:(NSString*)recordIdentifier {
  [self applyMutation:{PendingMutation::Kind::kRemove, recordIdentifier, nil}];
}

- (void)saveWithCompletion:(CredentialStoreSaveCompletion)completion {
  CHECK(_persistence);
  NSMutableDictionary<NSString*, ArchivableCredential*>* storage =
      [self ensureStorage];
  if (!storage) {
    DispatchSaveCompletion(completion, StorageLoadFailedError());
    return;
  }

  NSError* error = nil;
  NSData* data = [NSKeyedArchiver archivedDataWithRootObject:storage
                                       requiringSecureCoding:YES
                                                       error:&error];
  if (error) {
    DLOG(WARNING) << base::SysNSStringToUTF8(error.description);
    DispatchSaveCompletion(completion, error);
    return;
  }

  NSError* saveError = [_persistence saveArchivedData:data];
  DispatchSaveCompletion(completion, saveError);
}

#pragma mark - Private

// Asserts in debug builds that execution is currently on `_workingQueue`.
// Restricted to debug builds to avoid runtime queue-assertion overhead and
// fatal crash-on-launch failures in production.
- (void)assertOnWorkingQueue {
#if !defined(NDEBUG)
  dispatch_assert_queue(_workingQueue);
#endif  // !defined(NDEBUG)
}

// Applies `mutation` to `_storage`, or buffers it if loading transiently
// failed so it can be replayed when loading next succeeds.
- (void)applyMutation:(PendingMutation)mutation {
  NSMutableDictionary<NSString*, ArchivableCredential*>* storage =
      [self ensureStorage];
  if (storage) {
    ApplyMutation(storage, mutation);
    return;
  }
  if (mutation.kind == PendingMutation::Kind::kRemoveAll) {
    _pendingMutations.clear();
  }
  _pendingMutations.push_back(std::move(mutation));
}

@end

@implementation MemoryCredentialStore {
  // Internal worker owning the serial `workingQueue`, storage state, and
  // optional persistence backend; always non-`nil` after initialization.
  CredentialStorageWorker* _worker;
}

#pragma mark - Public

+ (NSMutableDictionary<NSString*, ArchivableCredential*>*)
    unarchiveStorageFromData:(NSData*)data {
  if (!data.length) {
    return [[NSMutableDictionary alloc] init];
  }
  NSError* error = nil;
  NSSet* classes = [NSSet
      setWithObjects:[ArchivableCredential class], [NSMutableDictionary class],
                     [NSDictionary class], [NSString class], nil];
  id unarchived = [NSKeyedUnarchiver unarchivedObjectOfClasses:classes
                                                      fromData:data
                                                         error:&error];
  DLOG_IF(WARNING, error) << base::SysNSStringToUTF8(error.description);
  NSDictionary* rawDictionary = base::apple::ObjCCast<NSDictionary>(unarchived);
  if (!rawDictionary) {
    return [[NSMutableDictionary alloc] init];
  }
  NSMutableDictionary<NSString*, ArchivableCredential*>* storage =
      [[NSMutableDictionary alloc] initWithCapacity:rawDictionary.count];
  for (id key in rawDictionary) {
    NSString* stringKey = base::apple::ObjCCast<NSString>(key);
    ArchivableCredential* credential =
        base::apple::ObjCCast<ArchivableCredential>(rawDictionary[key]);
    if (stringKey.length && credential &&
        [stringKey isEqualToString:credential.recordIdentifier]) {
      storage[stringKey] = credential;
    }
  }
  return storage;
}

- (instancetype)initWithPersistence:
    (id<CredentialStoragePersistence>)persistence {
  self = [super init];
  if (self) {
    _worker = [[CredentialStorageWorker alloc] initWithOwner:self
                                                 persistence:persistence];
  }
  return self;
}

- (instancetype)init {
  return [self initWithPersistence:nil];
}

#pragma mark - CredentialStore

- (NSArray<id<Credential>>*)credentials {
  __block NSArray<id<Credential>>* credentials;
  CredentialStorageWorker* worker = _worker;
  dispatch_sync(worker.workingQueue, ^{
    credentials = [worker allCredentials];
  });
  return credentials;
}

- (void)getCredentialsWithCompletion:
    (void (^)(NSArray<id<Credential>>*))completion {
  CHECK(completion);
  CredentialStorageWorker* worker = _worker;
  // Dispatch asynchronously to offload storage loading from the caller; uses
  // the serial GCD `workingQueue` because
  // `ios/chrome/common/credential_provider` is shared with iOS app extensions
  // where Chromium task runners are unavailable.
  dispatch_async(worker.workingQueue, ^{
    completion([worker allCredentials]);
  });
}

- (void)saveDataWithCompletion:(CredentialStoreSaveCompletion)completion {
  if (!_worker.hasPersistence) {
    // Pure in-memory stores have no persistence backend.
    if (completion) {
      completion(nil);
    }
    return;
  }
  CredentialStorageWorker* worker = _worker;
  // Dispatch asynchronously to keep archiving and backing-store I/O off the
  // caller's thread; uses the serial GCD `workingQueue` because this target is
  // shared with iOS app extensions where Chromium task runners are unavailable.
  dispatch_async(worker.workingQueue, ^{
    [worker saveWithCompletion:completion];
  });
}

- (void)removeAllCredentials {
  CredentialStorageWorker* worker = _worker;
  // Dispatch asynchronously so callers can batch mutations without blocking on
  // storage loading; serialized on the GCD `workingQueue` because this target
  // is shared with iOS app extensions where Chromium task runners are
  // unavailable.
  dispatch_async(worker.workingQueue, ^{
    [worker removeAllCredentials];
  });
}

- (void)addOrUpdateCredential:(id<Credential>)credential {
  DCHECK(credential.recordIdentifier)
      << "credential must have a record identifier";
  ArchivableCredential* archivableCredential =
      base::apple::ObjCCastStrict<ArchivableCredential>(credential);
  CredentialStorageWorker* worker = _worker;
  // Dispatch asynchronously so callers can batch mutations without blocking on
  // storage loading; serialized on the GCD `workingQueue` because this target
  // is shared with iOS app extensions where Chromium task runners are
  // unavailable.
  dispatch_async(worker.workingQueue, ^{
    [worker setCredential:archivableCredential];
  });
}

- (void)removeCredentialWithRecordIdentifier:(NSString*)recordIdentifier {
  DCHECK(recordIdentifier.length) << "Invalid `recordIdentifier` was passed.";
  NSString* identifier = [recordIdentifier copy];
  CredentialStorageWorker* worker = _worker;
  // Dispatch asynchronously so callers can batch mutations without blocking on
  // storage loading; serialized on the GCD `workingQueue` because this target
  // is shared with iOS app extensions where Chromium task runners are
  // unavailable.
  dispatch_async(worker.workingQueue, ^{
    [worker removeCredentialWithRecordIdentifier:identifier];
  });
}

- (id<Credential>)credentialWithRecordIdentifier:(NSString*)recordIdentifier {
  DCHECK(recordIdentifier.length);
  __block id<Credential> credential;
  CredentialStorageWorker* worker = _worker;
  dispatch_sync(worker.workingQueue, ^{
    credential = [worker credentialWithRecordIdentifier:recordIdentifier];
  });
  return credential;
}

#pragma mark - Getters

- (NSMutableDictionary<NSString*, ArchivableCredential*>*)memoryStorage {
  return [_worker ensureStorage];
}

- (dispatch_queue_t)workingQueue {
  return _worker.workingQueue;
}

#pragma mark - Subclassing

- (NSMutableDictionary<NSString*, ArchivableCredential*>*)loadStorage {
  return [_worker loadFromPersistence];
}

@end
