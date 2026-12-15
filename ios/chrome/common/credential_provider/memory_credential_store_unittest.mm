// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/common/credential_provider/memory_credential_store.h"

#import <atomic>
#import <memory>

#import "base/test/ios/wait_util.h"
#import "ios/chrome/common/credential_provider/archivable_credential.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

// Fake persistence backend used to verify `initWithPersistence:` delegation
// without subclassing `MemoryCredentialStore`.
@interface FakeCredentialPersistence : NSObject <CredentialStoragePersistence>

// Number of times `loadStorage` has been invoked on this backend.
@property(nonatomic, readonly) int loadCount;

// Most recently saved archived payload.
@property(nonatomic, copy, readonly) NSData* savedData;

// Initializes the fake persistence with optional initial `archivedData`.
- (instancetype)initWithArchivedData:(NSData*)archivedData
    NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

@end

@implementation FakeCredentialPersistence {
  std::atomic<int> _loadCount;
  NSData* _archivedData;
}

#pragma mark - Public

- (instancetype)initWithArchivedData:(NSData*)archivedData {
  self = [super init];
  if (self) {
    _archivedData = [archivedData copy];
  }
  return self;
}

- (int)loadCount {
  return _loadCount.load();
}

#pragma mark - CredentialStoragePersistence

- (NSMutableDictionary<NSString*, ArchivableCredential*>*)loadStorage {
  _loadCount.fetch_add(1);
  return [MemoryCredentialStore unarchiveStorageFromData:_archivedData];
}

- (NSError*)saveArchivedData:(NSData*)archivedData {
  _archivedData = [archivedData copy];
  _savedData = [archivedData copy];
  return nil;
}

@end

// Test subclass that counts `loadStorage` invocations and returns a populated
// storage dictionary.
@interface CountingMemoryCredentialStore : MemoryCredentialStore

// Number of times `loadStorage` was invoked on this store.
@property(nonatomic, readonly) int loadStorageCallCount;

// Optional initial credential returned by `-loadStorage`.
@property(nonatomic, strong) ArchivableCredential* initialCredential;

@end

@implementation CountingMemoryCredentialStore {
  std::atomic<int> _loadStorageCallCount;
}

- (int)loadStorageCallCount {
  return _loadStorageCallCount.load();
}

- (NSMutableDictionary<NSString*, ArchivableCredential*>*)loadStorage {
  _loadStorageCallCount.fetch_add(1);
  NSMutableDictionary<NSString*, ArchivableCredential*>* storage =
      [[NSMutableDictionary alloc] init];
  if (self.initialCredential) {
    storage[self.initialCredential.recordIdentifier] = self.initialCredential;
  }
  return storage;
}

@end

namespace {

using MemoryCredentialStoreTest = PlatformTest;

ArchivableCredential* TestCredential() {
  return [[ArchivableCredential alloc] initWithFavicon:@"favicon"
                                                  gaia:nil
                                              password:@"qwerty!"
                                                  rank:5
                                      recordIdentifier:@"recordIdentifier"
                                     serviceIdentifier:@"serviceIdentifier"
                                           serviceName:@"serviceName"
                              registryControlledDomain:@"example.com"
                                              username:@"user"
                                                  note:@"note"
                                          lastUsedTime:0];
}

// Tests that an MemoryCredentialStore can be created.
TEST_F(MemoryCredentialStoreTest, create) {
  MemoryCredentialStore* credentialStore = [[MemoryCredentialStore alloc] init];
  EXPECT_TRUE(credentialStore);
  EXPECT_TRUE(credentialStore.credentials);
}

// Tests that an MemoryCredentialStore can add a credential.
TEST_F(MemoryCredentialStoreTest, add) {
  MemoryCredentialStore* credentialStore = [[MemoryCredentialStore alloc] init];
  EXPECT_TRUE(credentialStore);
  [credentialStore addOrUpdateCredential:TestCredential()];
  EXPECT_EQ(1u, credentialStore.credentials.count);
}

// Tests that an MemoryCredentialStore can update a credential.
TEST_F(MemoryCredentialStoreTest, update) {
  MemoryCredentialStore* credentialStore = [[MemoryCredentialStore alloc] init];
  EXPECT_TRUE(credentialStore);
  ArchivableCredential* credential = TestCredential();
  [credentialStore addOrUpdateCredential:credential];
  EXPECT_EQ(1u, credentialStore.credentials.count);

  ArchivableCredential* updatedCredential =
      [[ArchivableCredential alloc] initWithFavicon:@"other_favicon"
                                               gaia:nil
                                           password:@"Qwerty123!"
                                               rank:credential.rank + 10
                                   recordIdentifier:@"recordIdentifier"
                                  serviceIdentifier:@"other_serviceIdentifier"
                                        serviceName:@"other_serviceName"
                           registryControlledDomain:@"example.com"
                                           username:@"other_user"
                                               note:@"other_note"
                                       lastUsedTime:0];

  [credentialStore addOrUpdateCredential:updatedCredential];
  EXPECT_EQ(1u, credentialStore.credentials.count);
  EXPECT_EQ(updatedCredential.rank,
            credentialStore.credentials.firstObject.rank);
}

// Tests that an MemoryCredentialStore can remove a credential.
TEST_F(MemoryCredentialStoreTest, remove) {
  MemoryCredentialStore* credentialStore = [[MemoryCredentialStore alloc] init];
  EXPECT_TRUE(credentialStore);
  ArchivableCredential* credential = TestCredential();
  [credentialStore addOrUpdateCredential:credential];
  EXPECT_EQ(1u, credentialStore.credentials.count);

  [credentialStore
      removeCredentialWithRecordIdentifier:credential.recordIdentifier];
  EXPECT_EQ(0u, credentialStore.credentials.count);
}

// Tests that concurrent readers synchronize lazy `memoryStorage` initialization
// and only invoke `loadStorage` once.
TEST_F(MemoryCredentialStoreTest, ConcurrentLazyInitialization) {
  CountingMemoryCredentialStore* credential_store =
      [[CountingMemoryCredentialStore alloc] init];
  ArchivableCredential* expected = TestCredential();
  credential_store.initialCredential = expected;

  constexpr int kReaderCount = 16;
  auto matching_readers = std::make_shared<std::atomic<int>>(0);
  dispatch_group_t group = dispatch_group_create();
  dispatch_queue_t reader_queue =
      dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0);

  for (int i = 0; i < kReaderCount; ++i) {
    dispatch_group_async(group, reader_queue, ^{
      NSArray<id<Credential>>* credentials = credential_store.credentials;
      if (credentials.count == 1u &&
          [expected isEqual:credentials.firstObject]) {
        matching_readers->fetch_add(1);
      }
    });
  }

  ASSERT_EQ(0, dispatch_group_wait(
                   group, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC)));
  EXPECT_EQ(kReaderCount, matching_readers->load());
  EXPECT_EQ(1, credential_store.loadStorageCallCount);
}

// Tests that `unarchiveStorageFromData:` handles empty data and drops entries
// with invalid keys, non-credential values, or mismatched `recordIdentifier`s.
TEST_F(MemoryCredentialStoreTest, UnarchiveStorageSanitizesInvalidEntries) {
  NSMutableDictionary<NSString*, ArchivableCredential*>* empty_result =
      [MemoryCredentialStore unarchiveStorageFromData:[NSData data]];
  ASSERT_TRUE(empty_result);
  EXPECT_EQ(0u, empty_result.count);

  ArchivableCredential* valid_credential = TestCredential();
  ArchivableCredential* empty_id_credential =
      [[ArchivableCredential alloc] initWithFavicon:@"favicon"
                                               gaia:nil
                                           password:@"pw"
                                               rank:1
                                   recordIdentifier:@""
                                  serviceIdentifier:@"https://example.com"
                                        serviceName:@"example.com"
                           registryControlledDomain:@"example.com"
                                           username:@"user2"
                                               note:nil
                                       lastUsedTime:0];
  NSDictionary* mixed_dictionary = @{
    valid_credential.recordIdentifier : valid_credential,
    @"" : empty_id_credential,
    @"mismatched_key" : valid_credential,
    @"non_credential_value" : @"not_a_credential",
  };
  NSData* archived =
      [NSKeyedArchiver archivedDataWithRootObject:mixed_dictionary
                            requiringSecureCoding:YES
                                            error:nil];
  ASSERT_TRUE(archived.length > 0u);

  NSMutableDictionary<NSString*, ArchivableCredential*>* sanitized =
      [MemoryCredentialStore unarchiveStorageFromData:archived];
  ASSERT_TRUE(sanitized);
  EXPECT_EQ(1u, sanitized.count);
  EXPECT_NSEQ(valid_credential, sanitized[valid_credential.recordIdentifier]);
}

// Tests that `initWithPersistence:` delegates `loadStorage` and saving to the
// provided backend even when no subclass overrides `-loadStorage`.
TEST_F(MemoryCredentialStoreTest, InitWithPersistenceDelegatesLoadAndSave) {
  ArchivableCredential* existing_credential = TestCredential();
  NSData* initial_data = [NSKeyedArchiver archivedDataWithRootObject:@{
    existing_credential.recordIdentifier : existing_credential,
  }
                                               requiringSecureCoding:YES
                                                               error:nil];
  ASSERT_TRUE(initial_data.length > 0u);

  FakeCredentialPersistence* persistence =
      [[FakeCredentialPersistence alloc] initWithArchivedData:initial_data];
  MemoryCredentialStore* store =
      [[MemoryCredentialStore alloc] initWithPersistence:persistence];

  EXPECT_EQ(1u, store.credentials.count);
  EXPECT_NSEQ(existing_credential, store.credentials.firstObject);
  EXPECT_EQ(1, persistence.loadCount);

  ArchivableCredential* added_credential =
      [[ArchivableCredential alloc] initWithFavicon:@"other_favicon"
                                               gaia:nil
                                           password:@"pw2"
                                               rank:10
                                   recordIdentifier:@"second_record_id"
                                  serviceIdentifier:@"https://example.org"
                                        serviceName:@"example.org"
                           registryControlledDomain:@"example.org"
                                           username:@"second_user"
                                               note:nil
                                       lastUsedTime:0];
  [store addOrUpdateCredential:added_credential];

  __block bool save_completed = false;
  [store saveDataWithCompletion:^(NSError* error) {
    EXPECT_TRUE(NSThread.isMainThread);
    EXPECT_FALSE(error);
    save_completed = true;
  }];
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForFileOperationTimeout, ^bool {
        return save_completed;
      }));

  NSMutableDictionary<NSString*, ArchivableCredential*>* saved =
      [MemoryCredentialStore unarchiveStorageFromData:persistence.savedData];
  EXPECT_EQ(2u, saved.count);
  EXPECT_NSEQ(existing_credential, saved[existing_credential.recordIdentifier]);
  EXPECT_NSEQ(added_credential, saved[added_credential.recordIdentifier]);
}

// Tests that queued reads and writes on a pure in-memory store still resolve
// after the store instance deallocates before execution.
TEST_F(MemoryCredentialStoreTest,
       PureInMemoryDeallocatedStoreResolvesQueuedOperations) {
  ArchivableCredential* credential = TestCredential();
  dispatch_group_t group = dispatch_group_create();
  dispatch_group_enter(group);
  __block NSArray<id<Credential>>* fetched_credentials = nil;
  __weak MemoryCredentialStore* weak_store = nil;
  dispatch_queue_t working_queue = nil;

  @autoreleasepool {
    MemoryCredentialStore* ephemeral_store =
        [[MemoryCredentialStore alloc] init];
    weak_store = ephemeral_store;
    working_queue = ephemeral_store.workingQueue;
    dispatch_suspend(working_queue);
    [ephemeral_store addOrUpdateCredential:credential];
    [ephemeral_store
        getCredentialsWithCompletion:^(NSArray<id<Credential>>* credentials) {
          fetched_credentials = credentials;
          dispatch_group_leave(group);
        }];
  }
  EXPECT_FALSE(weak_store);
  dispatch_resume(working_queue);

  ASSERT_EQ(0, dispatch_group_wait(
                   group, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC)));
  ASSERT_EQ(1u, fetched_credentials.count);
  EXPECT_NSEQ(credential, fetched_credentials.firstObject);
}

}  // namespace
