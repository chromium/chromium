// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/common/credential_provider/multi_store_credential_store.h"

#import "base/functional/callback_helpers.h"
#import "base/task/bind_post_task.h"
#import "base/task/sequenced_task_runner.h"
#import "base/test/task_environment.h"
#import "base/test/test_future.h"
#import "ios/chrome/common/credential_provider/archivable_credential.h"
#import "ios/chrome/common/credential_provider/archivable_credential_test_util.h"
#import "ios/chrome/common/credential_provider/memory_credential_store.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

namespace {

class MultiStoreCredentialStoreTest : public PlatformTest {
 protected:
  base::test::SingleThreadTaskEnvironment task_environment_;
};

ArchivableCredential* TestCredential(NSString* user,
                                     NSString* record_identifier) {
  return [[ArchivableCredential alloc] initWithFavicon:@"favicon"
                                                  gaia:nil
                                              password:@"qwerty123"
                                                  rank:5
                                      recordIdentifier:record_identifier
                                     serviceIdentifier:@"serviceIdentifier"
                                           serviceName:@"serviceName"
                              registryControlledDomain:@"example.com"
                                              username:user
                                                  note:@"note"
                                          lastUsedTime:0];
}

NSArray<id<CredentialStore>>* TestStoreArray() {
  MemoryCredentialStore* store1 = [[MemoryCredentialStore alloc] init];
  [store1 addOrUpdateCredential:TestCredential(@"store1user", @"record1")];
  MemoryCredentialStore* store2 = [[MemoryCredentialStore alloc] init];
  [store2 addOrUpdateCredential:TestCredential(@"store2user", @"record2")];
  return @[ store1, store2 ];
}

// Tests that an MultiStoreCredentialStore can be created.
TEST_F(MultiStoreCredentialStoreTest, Create) {
  MultiStoreCredentialStore* credentialStore =
      [[MultiStoreCredentialStore alloc] initWithStores:TestStoreArray()];
  EXPECT_TRUE(credentialStore);
  EXPECT_TRUE(credentialStore.credentials);
}

// Tests that MultiStoreCredentialStore combines distinct credentials from
// stores.
TEST_F(MultiStoreCredentialStoreTest, CombineData) {
  NSArray<id<CredentialStore>>* stores = TestStoreArray();
  MultiStoreCredentialStore* credential_store =
      [[MultiStoreCredentialStore alloc] initWithStores:stores];
  NSArray<id<Credential>>* credentials = credential_store.credentials;
  ASSERT_EQ(credentials.count, 2u);

  id<Credential> first_credential = stores[0].credentials.firstObject;
  id<Credential> second_credential = stores[1].credentials.firstObject;

  EXPECT_NSEQ(credentials[0], first_credential);
  EXPECT_NSEQ(credentials[0].username, @"store1user");
  EXPECT_NSEQ(credentials[1], second_credential);
  EXPECT_NSEQ(credentials[1].username, @"store2user");
}

// Tests that MultiStoreCredentialStore deduplicates credentials sharing a
// `recordIdentifier` in both sync and async reads, preferring earlier stores.
TEST_F(MultiStoreCredentialStoreTest,
       DeduplicatesByRecordIdentifierWithFirstStorePrecedence) {
  MemoryCredentialStore* store_1 = [[MemoryCredentialStore alloc] init];
  [store_1 addOrUpdateCredential:TestCredential(@"store1user", @"shared_id")];
  MemoryCredentialStore* store_2 = [[MemoryCredentialStore alloc] init];
  [store_2 addOrUpdateCredential:TestCredential(@"store2user", @"shared_id")];
  [store_2 addOrUpdateCredential:TestCredential(@"only2", @"store2_only")];

  MultiStoreCredentialStore* credential_store =
      [[MultiStoreCredentialStore alloc] initWithStores:@[ store_1, store_2 ]];

  NSArray<id<Credential>>* sync_credentials = credential_store.credentials;
  ASSERT_EQ(sync_credentials.count, 2u);
  EXPECT_NSEQ(sync_credentials[0].recordIdentifier, @"shared_id");
  EXPECT_NSEQ(sync_credentials[0].username, @"store1user");
  EXPECT_NSEQ(sync_credentials[1].recordIdentifier, @"store2_only");
  EXPECT_NSEQ(sync_credentials[1].username, @"only2");

  base::test::TestFuture<NSArray<id<Credential>>*> future;
  [credential_store getCredentialsWithCompletion:
                        base::CallbackToBlock(base::BindPostTask(
                            base::SequencedTaskRunner::GetCurrentDefault(),
                            future.GetCallback()))];

  NSArray<id<Credential>>* async_credentials = future.Take();
  ASSERT_EQ(async_credentials.count, 2u);
  EXPECT_NSEQ(async_credentials[0].recordIdentifier, @"shared_id");
  EXPECT_NSEQ(async_credentials[0].username, @"store1user");
  EXPECT_NSEQ(async_credentials[1].recordIdentifier, @"store2_only");
  EXPECT_NSEQ(async_credentials[1].username, @"only2");
}

// Tests that an updated or hidden passkey in an earlier store overrides a stale
// copy with the same `recordIdentifier` in a later store.
TEST_F(MultiStoreCredentialStoreTest,
       HiddenPasskeyInEarlierStoreOverridesStaleCopy) {
  MemoryCredentialStore* defaults_store = [[MemoryCredentialStore alloc] init];
  [defaults_store addOrUpdateCredential:TestPasskeyCredential(
                                            TestPasskeyCredentialOverrides{
                                                .record_identifier = @"pk1",
                                                .username = @"updated_user",
                                                .last_used_time = 999,
                                                .hidden = YES,
                                                .hidden_time = 12345,
                                            })];

  MemoryCredentialStore* archivable_store =
      [[MemoryCredentialStore alloc] init];
  [archivable_store addOrUpdateCredential:TestPasskeyCredential(
                                              TestPasskeyCredentialOverrides{
                                                  .record_identifier = @"pk1",
                                                  .username = @"stale_user",
                                                  .last_used_time = 100,
                                                  .hidden = NO,
                                                  .hidden_time = 0,
                                              })];

  MultiStoreCredentialStore* credential_store =
      [[MultiStoreCredentialStore alloc]
          initWithStores:@[ defaults_store, archivable_store ]];

  NSArray<id<Credential>>* credentials = credential_store.credentials;
  ASSERT_EQ(credentials.count, 1u);
  EXPECT_TRUE(credentials[0].hidden);
  EXPECT_EQ(credentials[0].hiddenTime, 12345);
  EXPECT_NSEQ(credentials[0].username, @"updated_user");
  EXPECT_EQ(credentials[0].lastUsedTime, 999);
}

// Tests that MultiStoreCredentialStore returns the earlier store's credential
// on `recordIdentifier` lookup.
TEST_F(MultiStoreCredentialStoreTest, RetrieveCredential) {
  MemoryCredentialStore* store_1 = [[MemoryCredentialStore alloc] init];
  ArchivableCredential* first_credential =
      TestCredential(@"store1user", @"shared_id");
  [store_1 addOrUpdateCredential:first_credential];
  MemoryCredentialStore* store_2 = [[MemoryCredentialStore alloc] init];
  [store_2 addOrUpdateCredential:TestCredential(@"store2user", @"shared_id")];

  MultiStoreCredentialStore* credential_store =
      [[MultiStoreCredentialStore alloc] initWithStores:@[ store_1, store_2 ]];
  id<Credential> retrieved_credential = [credential_store
      credentialWithRecordIdentifier:first_credential.recordIdentifier];
  EXPECT_NSEQ(retrieved_credential, first_credential);
  EXPECT_NSEQ(retrieved_credential.username, @"store1user");
}

}  // namespace
