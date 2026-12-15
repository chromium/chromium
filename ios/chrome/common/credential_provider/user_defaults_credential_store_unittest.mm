// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/common/credential_provider/user_defaults_credential_store.h"

#import "base/test/ios/wait_util.h"
#import "ios/chrome/common/credential_provider/archivable_credential.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

namespace {

using base::test::ios::kWaitForFileOperationTimeout;
using base::test::ios::WaitUntilConditionOrTimeout;

NSUserDefaults* TestUserDefaults() {
  return [NSUserDefaults standardUserDefaults];
}

static NSString* kTestUserDefaultsKey = @"UserDefaultsCredentialStoreTestKey";

class UserDefaultsCredentialStoreTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    [TestUserDefaults() removeObjectForKey:kTestUserDefaultsKey];
  }
  void TearDown() override {
    PlatformTest::TearDown();
    [TestUserDefaults() removeObjectForKey:kTestUserDefaultsKey];
  }
};

ArchivableCredential* TestCredential() {
  return [[ArchivableCredential alloc] initWithFavicon:@"favicon"
                                                  gaia:nil
                                              password:@"qwerty123"
                                                  rank:5
                                      recordIdentifier:@"recordIdentifier"
                                     serviceIdentifier:@"serviceIdentifier"
                                           serviceName:@"serviceName"
                              registryControlledDomain:@"example.com"
                                              username:@"user"
                                                  note:@"note"
                                          lastUsedTime:0];
}

// Tests that an UserDefaultsCredentialStore can be created.
TEST_F(UserDefaultsCredentialStoreTest, create) {
  UserDefaultsCredentialStore* credentialStore =
      [[UserDefaultsCredentialStore alloc]
          initWithUserDefaults:TestUserDefaults()
                           key:kTestUserDefaultsKey];
  EXPECT_TRUE(credentialStore);
  EXPECT_TRUE(credentialStore.credentials);
}

// Tests that an UserDefaultsCredentialStore can add a credential.
TEST_F(UserDefaultsCredentialStoreTest, add) {
  UserDefaultsCredentialStore* credentialStore =
      [[UserDefaultsCredentialStore alloc]
          initWithUserDefaults:TestUserDefaults()
                           key:kTestUserDefaultsKey];
  EXPECT_TRUE(credentialStore);
  [credentialStore addOrUpdateCredential:TestCredential()];
  EXPECT_EQ(1u, credentialStore.credentials.count);
}

// Tests that an UserDefaultsCredentialStore can update a credential.
TEST_F(UserDefaultsCredentialStoreTest, update) {
  UserDefaultsCredentialStore* credentialStore =
      [[UserDefaultsCredentialStore alloc]
          initWithUserDefaults:TestUserDefaults()
                           key:kTestUserDefaultsKey];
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

// Tests that an UserDefaultsCredentialStore can remove a credential.
TEST_F(UserDefaultsCredentialStoreTest, remove) {
  UserDefaultsCredentialStore* credentialStore =
      [[UserDefaultsCredentialStore alloc]
          initWithUserDefaults:TestUserDefaults()
                           key:kTestUserDefaultsKey];
  EXPECT_TRUE(credentialStore);
  ArchivableCredential* credential = TestCredential();
  [credentialStore addOrUpdateCredential:credential];
  EXPECT_EQ(1u, credentialStore.credentials.count);

  [credentialStore
      removeCredentialWithRecordIdentifier:credential.recordIdentifier];
  EXPECT_EQ(0u, credentialStore.credentials.count);
}

// Tests that UserDefaultsCredentialStore can save and retrieve data.
TEST_F(UserDefaultsCredentialStoreTest, persist) {
  UserDefaultsCredentialStore* credentialStore =
      [[UserDefaultsCredentialStore alloc]
          initWithUserDefaults:TestUserDefaults()
                           key:kTestUserDefaultsKey];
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

  UserDefaultsCredentialStore* freshCredentialStore =
      [[UserDefaultsCredentialStore alloc]
          initWithUserDefaults:TestUserDefaults()
                           key:kTestUserDefaultsKey];
  EXPECT_TRUE(freshCredentialStore);
  EXPECT_TRUE(freshCredentialStore.credentials);
  EXPECT_EQ(1u, freshCredentialStore.credentials.count);
  EXPECT_TRUE(
      [credential isEqual:freshCredentialStore.credentials.firstObject]);
}

// Tests that `UserDefaultsCredentialStore` recovers with an empty mutable
// dictionary when `NSUserDefaults` contains corrupted bytes, an archived `nil`
// root, or a non-dictionary root object.
TEST_F(UserDefaultsCredentialStoreTest, RecoversFromInvalidArchivedData) {
  NSKeyedArchiver* empty_archiver =
      [[NSKeyedArchiver alloc] initRequiringSecureCoding:YES];
  [empty_archiver encodeObject:nil forKey:NSKeyedArchiveRootObjectKey];
  [empty_archiver finishEncoding];
  NSData* nil_root_archive = empty_archiver.encodedData;
  ASSERT_GT(nil_root_archive.length, 0u);
  NSData* string_root_archive =
      [NSKeyedArchiver archivedDataWithRootObject:@"unexpected_root"
                            requiringSecureCoding:YES
                                            error:nil];
  ASSERT_GT(string_root_archive.length, 0u);
  NSArray<NSData*>* invalid_payloads = @[
    [@"corrupted_archive_bytes" dataUsingEncoding:NSUTF8StringEncoding],
    nil_root_archive,
    string_root_archive,
  ];

  for (NSData* payload in invalid_payloads) {
    [TestUserDefaults() setObject:payload forKey:kTestUserDefaultsKey];

    UserDefaultsCredentialStore* credential_store =
        [[UserDefaultsCredentialStore alloc]
            initWithUserDefaults:TestUserDefaults()
                             key:kTestUserDefaultsKey];
    ASSERT_TRUE(credential_store);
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
    ASSERT_TRUE(
        WaitUntilConditionOrTimeout(kWaitForFileOperationTimeout, ^bool {
          return save_completed;
        }));

    UserDefaultsCredentialStore* reloaded_store =
        [[UserDefaultsCredentialStore alloc]
            initWithUserDefaults:TestUserDefaults()
                             key:kTestUserDefaultsKey];
    ASSERT_EQ(1u, reloaded_store.credentials.count);
    EXPECT_NSEQ(credential, reloaded_store.credentials.firstObject);
  }
}

// Tests that a short-lived `UserDefaultsCredentialStore` completes an in-flight
// save even after the store instance is deallocated right after calling
// `saveDataWithCompletion:`.
TEST_F(UserDefaultsCredentialStoreTest, ShortLivedStoreSavesAfterDeallocation) {
  ArchivableCredential* credential = TestCredential();
  __block bool save_completed = false;
  __weak UserDefaultsCredentialStore* weak_store = nil;
  dispatch_queue_t working_queue = nil;
  @autoreleasepool {
    UserDefaultsCredentialStore* ephemeral_store =
        [[UserDefaultsCredentialStore alloc]
            initWithUserDefaults:TestUserDefaults()
                             key:kTestUserDefaultsKey];
    weak_store = ephemeral_store;
    working_queue = ephemeral_store.workingQueue;
    // Suspend the queue until after `ephemeral_store` leaves scope to verify
    // deterministically that deallocation occurs before persistence blocks run.
    dispatch_suspend(working_queue);
    [ephemeral_store addOrUpdateCredential:credential];
    [ephemeral_store saveDataWithCompletion:^(NSError* error) {
      EXPECT_TRUE(NSThread.isMainThread);
      EXPECT_FALSE(error);
      save_completed = true;
    }];
  }
  EXPECT_FALSE(weak_store);
  dispatch_resume(working_queue);

  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForFileOperationTimeout, ^bool {
    return save_completed;
  }));

  UserDefaultsCredentialStore* verifier_store =
      [[UserDefaultsCredentialStore alloc]
          initWithUserDefaults:TestUserDefaults()
                           key:kTestUserDefaultsKey];
  ASSERT_EQ(1u, verifier_store.credentials.count);
  EXPECT_NSEQ(credential, verifier_store.credentials.firstObject);
}

}  // namespace
