// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/common/credential_provider/archivable_credential_store.h"

#import <atomic>

#import "base/apple/backup_util.h"
#import "base/apple/foundation_util.h"
#import "base/files/file_path.h"
#import "base/test/ios/wait_util.h"
#import "ios/chrome/common/credential_provider/archivable_credential.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

// Test subclass that can simulate transient `loadStorage` failures returning
// `nil` (such as file coordination or background file-protection errors).
@interface FailingLoadArchivableCredentialStore : ArchivableCredentialStore

// Whether `-loadStorage` should simulate a transient read failure returning
// `nil`.
@property(nonatomic, assign) BOOL shouldFailLoad;

@end

@implementation FailingLoadArchivableCredentialStore {
  std::atomic<bool> _shouldFailLoad;
}

- (BOOL)shouldFailLoad {
  return _shouldFailLoad.load();
}

- (void)setShouldFailLoad:(BOOL)shouldFailLoad {
  _shouldFailLoad.store(shouldFailLoad);
}

- (NSMutableDictionary<NSString*, ArchivableCredential*>*)loadStorage {
  if (self.shouldFailLoad) {
    return nil;
  }
  return [super loadStorage];
}

@end

namespace {

using base::test::ios::kWaitForFileOperationTimeout;
using base::test::ios::WaitUntilConditionOrTimeout;

NSURL* testStorageFileURL() {
  NSURL* temporaryDirectory = [NSURL fileURLWithPath:NSTemporaryDirectory()];
  NSURL* URL = [temporaryDirectory URLByAppendingPathComponent:@"credentials"];
  return URL;
}

class ArchivableCredentialStoreTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    [[NSFileManager defaultManager] removeItemAtURL:testStorageFileURL()
                                              error:nil];
  }
  void TearDown() override {
    PlatformTest::TearDown();
    [[NSFileManager defaultManager] removeItemAtURL:testStorageFileURL()
                                              error:nil];
  }
};

ArchivableCredential* TestCredentialWithIdentifier(NSString* record_identifier,
                                                   int64_t rank = 5) {
  return [[ArchivableCredential alloc] initWithFavicon:@"favicon"
                                                  gaia:nil
                                              password:@"qwerty123"
                                                  rank:rank
                                      recordIdentifier:record_identifier
                                     serviceIdentifier:@"serviceIdentifier"
                                           serviceName:@"serviceName"
                              registryControlledDomain:@"example.com"
                                              username:@"user"
                                                  note:@"note"
                                          lastUsedTime:0];
}

ArchivableCredential* TestCredential() {
  return TestCredentialWithIdentifier(@"recordIdentifier");
}

// Tests that an ArchivableCredentialStore can be created.
TEST_F(ArchivableCredentialStoreTest, create) {
  ArchivableCredentialStore* credentialStore =
      [[ArchivableCredentialStore alloc] initWithFileURL:testStorageFileURL()];
  EXPECT_TRUE(credentialStore);
  EXPECT_TRUE(credentialStore.credentials);
}

// Tests that an ArchivableCredentialStore can add a credential.
TEST_F(ArchivableCredentialStoreTest, add) {
  ArchivableCredentialStore* credentialStore =
      [[ArchivableCredentialStore alloc] initWithFileURL:testStorageFileURL()];
  EXPECT_TRUE(credentialStore);
  [credentialStore addOrUpdateCredential:TestCredential()];
  EXPECT_EQ(1u, credentialStore.credentials.count);
}

// Tests that an ArchivableCredentialStore can update a credential.
TEST_F(ArchivableCredentialStoreTest, update) {
  ArchivableCredentialStore* credentialStore =
      [[ArchivableCredentialStore alloc] initWithFileURL:testStorageFileURL()];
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
                           registryControlledDomain:@"otherexample.com"
                                           username:@"other_user"
                                               note:@"other_note"
                                       lastUsedTime:0];

  [credentialStore addOrUpdateCredential:updatedCredential];
  EXPECT_EQ(1u, credentialStore.credentials.count);
  EXPECT_EQ(updatedCredential.rank,
            credentialStore.credentials.firstObject.rank);
}

// Tests that an ArchivableCredentialStore can remove a credential.
TEST_F(ArchivableCredentialStoreTest, remove) {
  ArchivableCredentialStore* credentialStore =
      [[ArchivableCredentialStore alloc] initWithFileURL:testStorageFileURL()];
  EXPECT_TRUE(credentialStore);
  ArchivableCredential* credential = TestCredential();
  [credentialStore addOrUpdateCredential:credential];
  EXPECT_EQ(1u, credentialStore.credentials.count);

  [credentialStore
      removeCredentialWithRecordIdentifier:credential.recordIdentifier];
  EXPECT_EQ(0u, credentialStore.credentials.count);
}

// Tests that ArchivableCredentialStore can save and retrieve from URLs.
TEST_F(ArchivableCredentialStoreTest, persist) {
  ArchivableCredentialStore* credentialStore =
      [[ArchivableCredentialStore alloc] initWithFileURL:testStorageFileURL()];
  EXPECT_TRUE(credentialStore);

  ArchivableCredential* credential = TestCredential();
  [credentialStore addOrUpdateCredential:credential];
  EXPECT_EQ(1u, credentialStore.credentials.count);

  __block BOOL blockWaitCompleted = false;
  [credentialStore saveDataWithCompletion:^(NSError* error) {
    EXPECT_FALSE(error);
    blockWaitCompleted = true;
  }];
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForFileOperationTimeout, ^bool {
    return blockWaitCompleted;
  }));

  ArchivableCredentialStore* freshCredentialStore =
      [[ArchivableCredentialStore alloc] initWithFileURL:testStorageFileURL()];
  EXPECT_TRUE(freshCredentialStore);
  EXPECT_TRUE(freshCredentialStore.credentials);
  EXPECT_EQ(1u, freshCredentialStore.credentials.count);
  EXPECT_TRUE(
      [credential isEqual:freshCredentialStore.credentials.firstObject]);
}

// Tests that ArchivableCredentialStore can save in a folder that doesn't exist.
TEST_F(ArchivableCredentialStoreTest, createFolder) {
  NSURL* deepFolderURL = [testStorageFileURL()
      URLByAppendingPathComponent:@"a/deep/path/component"];
  ArchivableCredentialStore* credentialStore =
      [[ArchivableCredentialStore alloc] initWithFileURL:deepFolderURL];
  EXPECT_TRUE(credentialStore);

  ArchivableCredential* credential = TestCredential();
  [credentialStore addOrUpdateCredential:credential];
  EXPECT_EQ(1u, credentialStore.credentials.count);

  __block BOOL blockWaitCompleted = false;
  [credentialStore saveDataWithCompletion:^(NSError* error) {
    EXPECT_FALSE(error);
    blockWaitCompleted = true;
  }];
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForFileOperationTimeout, ^bool {
    return blockWaitCompleted;
  }));
  NSError* error = nil;
  [deepFolderURL checkResourceIsReachableAndReturnError:&error];
  EXPECT_FALSE(error);
  EXPECT_TRUE(base::apple::GetBackupExclusion(
      base::apple::NSURLToFilePath(deepFolderURL)));
  EXPECT_TRUE(base::apple::GetBackupExclusion(base::apple::NSURLToFilePath(
      deepFolderURL.URLByDeletingLastPathComponent)));
}

// Tests that saving when `loadStorage` transiently fails returns an error
// without overwriting an existing credential archive on disk, and recovers once
// the transient failure clears.
TEST_F(ArchivableCredentialStoreTest,
       TransientReadFailureDoesNotOverwriteExistingFileOnSave) {
  ArchivableCredential* credential = TestCredential();
  ArchivableCredentialStore* initial_store =
      [[ArchivableCredentialStore alloc] initWithFileURL:testStorageFileURL()];
  [initial_store addOrUpdateCredential:credential];

  __block bool initial_save_completed = false;
  [initial_store saveDataWithCompletion:^(NSError* error) {
    EXPECT_FALSE(error);
    initial_save_completed = true;
  }];
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForFileOperationTimeout, ^bool {
    return initial_save_completed;
  }));

  FailingLoadArchivableCredentialStore* failing_store =
      [[FailingLoadArchivableCredentialStore alloc]
          initWithFileURL:testStorageFileURL()];
  failing_store.shouldFailLoad = YES;
  EXPECT_TRUE(failing_store.credentials);
  EXPECT_EQ(0u, failing_store.credentials.count);

  __block bool failed_save_completed = false;
  __block NSError* save_error = nil;
  [failing_store saveDataWithCompletion:^(NSError* error) {
    EXPECT_TRUE(NSThread.isMainThread);
    save_error = error;
    failed_save_completed = true;
  }];
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForFileOperationTimeout, ^bool {
    return failed_save_completed;
  }));
  EXPECT_TRUE(save_error);

  // Verify the existing on-disk archive is still intact.
  ArchivableCredentialStore* verifier_store =
      [[ArchivableCredentialStore alloc] initWithFileURL:testStorageFileURL()];
  ASSERT_EQ(1u, verifier_store.credentials.count);
  EXPECT_NSEQ(credential, verifier_store.credentials.firstObject);

  // Once the transient failure clears, `failing_store` loads the disk contents.
  failing_store.shouldFailLoad = NO;
  ASSERT_EQ(1u, failing_store.credentials.count);
  EXPECT_NSEQ(credential, failing_store.credentials.firstObject);
}

// Tests that `ArchivableCredentialStore` recovers with an empty mutable
// dictionary when the on-disk file contains corrupted bytes.
TEST_F(ArchivableCredentialStoreTest, RecoversFromCorruptedFileData) {
  NSData* corrupted_data =
      [@"corrupted_file_bytes" dataUsingEncoding:NSUTF8StringEncoding];
  ASSERT_TRUE([corrupted_data writeToURL:testStorageFileURL() atomically:YES]);

  ArchivableCredentialStore* credential_store =
      [[ArchivableCredentialStore alloc] initWithFileURL:testStorageFileURL()];
  EXPECT_TRUE(credential_store.credentials);
  EXPECT_EQ(0u, credential_store.credentials.count);

  ArchivableCredential* credential = TestCredential();
  [credential_store addOrUpdateCredential:credential];
  EXPECT_EQ(1u, credential_store.credentials.count);

  __block bool save_completed = false;
  [credential_store saveDataWithCompletion:^(NSError* error) {
    EXPECT_FALSE(error);
    save_completed = true;
  }];
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForFileOperationTimeout, ^bool {
    return save_completed;
  }));

  ArchivableCredentialStore* reloaded_store =
      [[ArchivableCredentialStore alloc] initWithFileURL:testStorageFileURL()];
  ASSERT_EQ(1u, reloaded_store.credentials.count);
  EXPECT_NSEQ(credential, reloaded_store.credentials.firstObject);
}

// Tests that a short-lived `ArchivableCredentialStore` completes an in-flight
// save even after the store instance is deallocated right after calling
// `saveDataWithCompletion:`.
TEST_F(ArchivableCredentialStoreTest, ShortLivedStoreSavesAfterDeallocation) {
  ArchivableCredential* existing_credential =
      TestCredentialWithIdentifier(@"existing_id");
  ArchivableCredentialStore* initial_store =
      [[ArchivableCredentialStore alloc] initWithFileURL:testStorageFileURL()];
  [initial_store addOrUpdateCredential:existing_credential];
  __block bool initial_save_completed = false;
  [initial_store saveDataWithCompletion:^(NSError* error) {
    EXPECT_FALSE(error);
    initial_save_completed = true;
  }];
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForFileOperationTimeout, ^bool {
    return initial_save_completed;
  }));

  ArchivableCredential* added_credential =
      TestCredentialWithIdentifier(@"added_id");
  __block bool ephemeral_save_completed = false;
  __weak ArchivableCredentialStore* weak_store = nil;
  dispatch_queue_t working_queue = nil;
  @autoreleasepool {
    ArchivableCredentialStore* ephemeral_store =
        [[ArchivableCredentialStore alloc]
            initWithFileURL:testStorageFileURL()];
    weak_store = ephemeral_store;
    working_queue = ephemeral_store.workingQueue;
    // Suspend the queue until after `ephemeral_store` leaves scope to verify
    // deterministically that deallocation occurs before persistence blocks run.
    dispatch_suspend(working_queue);
    [ephemeral_store addOrUpdateCredential:added_credential];
    [ephemeral_store saveDataWithCompletion:^(NSError* error) {
      EXPECT_TRUE(NSThread.isMainThread);
      EXPECT_FALSE(error);
      ephemeral_save_completed = true;
    }];
  }
  EXPECT_FALSE(weak_store);
  dispatch_resume(working_queue);

  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForFileOperationTimeout, ^bool {
    return ephemeral_save_completed;
  }));

  ArchivableCredentialStore* verifier_store =
      [[ArchivableCredentialStore alloc] initWithFileURL:testStorageFileURL()];
  EXPECT_EQ(2u, verifier_store.credentials.count);
  EXPECT_NSEQ(existing_credential,
              [verifier_store credentialWithRecordIdentifier:@"existing_id"]);
  EXPECT_NSEQ(added_credential,
              [verifier_store credentialWithRecordIdentifier:@"added_id"]);
}

// Tests that mutations queued while `loadStorage` transiently returns `nil`
// are buffered across earlier failed saves and replayed onto the loaded
// dictionary when `loadStorage` recovers, without overwriting disk data.
TEST_F(ArchivableCredentialStoreTest,
       TransientReadFailureReplaysPendingMutationsOnRecovery) {
  ArchivableCredential* initial_credential =
      TestCredentialWithIdentifier(@"initial_id", /*rank=*/1);
  ArchivableCredential* removed_credential =
      TestCredentialWithIdentifier(@"removed_id", /*rank=*/2);

  ArchivableCredentialStore* initial_store =
      [[ArchivableCredentialStore alloc] initWithFileURL:testStorageFileURL()];
  [initial_store addOrUpdateCredential:initial_credential];
  [initial_store addOrUpdateCredential:removed_credential];
  __block bool initial_save_completed = false;
  [initial_store saveDataWithCompletion:^(NSError* error) {
    EXPECT_FALSE(error);
    initial_save_completed = true;
  }];
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForFileOperationTimeout, ^bool {
    return initial_save_completed;
  }));

  FailingLoadArchivableCredentialStore* failing_store =
      [[FailingLoadArchivableCredentialStore alloc]
          initWithFileURL:testStorageFileURL()];
  failing_store.shouldFailLoad = YES;

  ArchivableCredential* updated_initial_credential =
      TestCredentialWithIdentifier(@"initial_id", /*rank=*/42);
  ArchivableCredential* added_credential =
      TestCredentialWithIdentifier(@"added_id", /*rank=*/7);
  [failing_store addOrUpdateCredential:updated_initial_credential];
  [failing_store addOrUpdateCredential:added_credential];
  [failing_store removeCredentialWithRecordIdentifier:@"removed_id"];

  // Saving while `loadStorage` still fails reports an error and preserves the
  // existing on-disk archive and buffered mutations.
  __block bool failed_save_completed = false;
  __block NSError* save_error = nil;
  [failing_store saveDataWithCompletion:^(NSError* error) {
    EXPECT_TRUE(NSThread.isMainThread);
    save_error = error;
    failed_save_completed = true;
  }];
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForFileOperationTimeout, ^bool {
    return failed_save_completed;
  }));
  EXPECT_TRUE(save_error);

  ArchivableCredentialStore* untouched_store =
      [[ArchivableCredentialStore alloc] initWithFileURL:testStorageFileURL()];
  EXPECT_EQ(2u, untouched_store.credentials.count);
  EXPECT_NSEQ(initial_credential,
              [untouched_store credentialWithRecordIdentifier:@"initial_id"]);
  EXPECT_NSEQ(removed_credential,
              [untouched_store credentialWithRecordIdentifier:@"removed_id"]);

  // Once `loadStorage` recovers, buffered mutations are replayed and can be
  // persisted.
  failing_store.shouldFailLoad = NO;
  EXPECT_EQ(2u, failing_store.credentials.count);
  EXPECT_NSEQ(updated_initial_credential,
              [failing_store credentialWithRecordIdentifier:@"initial_id"]);
  EXPECT_NSEQ(added_credential,
              [failing_store credentialWithRecordIdentifier:@"added_id"]);
  EXPECT_FALSE([failing_store credentialWithRecordIdentifier:@"removed_id"]);

  __block bool recovery_save_completed = false;
  [failing_store saveDataWithCompletion:^(NSError* error) {
    EXPECT_FALSE(error);
    recovery_save_completed = true;
  }];
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForFileOperationTimeout, ^bool {
    return recovery_save_completed;
  }));

  ArchivableCredentialStore* verifier_store =
      [[ArchivableCredentialStore alloc] initWithFileURL:testStorageFileURL()];
  EXPECT_EQ(2u, verifier_store.credentials.count);
  EXPECT_NSEQ(updated_initial_credential,
              [verifier_store credentialWithRecordIdentifier:@"initial_id"]);
  EXPECT_NSEQ(added_credential,
              [verifier_store credentialWithRecordIdentifier:@"added_id"]);
  EXPECT_FALSE([verifier_store credentialWithRecordIdentifier:@"removed_id"]);
}

// Tests that `removeAllCredentials` queued during a transient read failure
// clears on-disk credentials loaded on recovery while preserving subsequent
// writes.
TEST_F(ArchivableCredentialStoreTest,
       TransientReadFailureReplaysRemoveAllOnRecovery) {
  ArchivableCredential* initial_credential =
      TestCredentialWithIdentifier(@"initial_id");
  ArchivableCredentialStore* initial_store =
      [[ArchivableCredentialStore alloc] initWithFileURL:testStorageFileURL()];
  [initial_store addOrUpdateCredential:initial_credential];
  __block bool initial_save_completed = false;
  [initial_store saveDataWithCompletion:^(NSError* error) {
    EXPECT_FALSE(error);
    initial_save_completed = true;
  }];
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForFileOperationTimeout, ^bool {
    return initial_save_completed;
  }));

  FailingLoadArchivableCredentialStore* failing_store =
      [[FailingLoadArchivableCredentialStore alloc]
          initWithFileURL:testStorageFileURL()];
  failing_store.shouldFailLoad = YES;

  [failing_store
      addOrUpdateCredential:TestCredentialWithIdentifier(@"stale_added_id")];
  [failing_store removeAllCredentials];
  ArchivableCredential* final_credential =
      TestCredentialWithIdentifier(@"final_id");
  [failing_store addOrUpdateCredential:final_credential];

  // Drain `workingQueue` while `shouldFailLoad` is still `YES` so the queued
  // mutations deterministically buffer in pending storage before recovery.
  EXPECT_EQ(0u, failing_store.credentials.count);

  failing_store.shouldFailLoad = NO;
  EXPECT_EQ(1u, failing_store.credentials.count);
  EXPECT_NSEQ(final_credential,
              [failing_store credentialWithRecordIdentifier:@"final_id"]);
}

}  // namespace
