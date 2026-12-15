// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/common/credential_provider/credential_store_util.h"

#import "base/memory/weak_ptr.h"
#import "base/task/bind_post_task.h"
#import "base/task/sequenced_task_runner.h"
#import "base/test/ios/wait_util.h"
#import "base/test/task_environment.h"
#import "base/test/test_future.h"
#import "ios/chrome/common/credential_provider/archivable_credential.h"
#import "ios/chrome/common/credential_provider/memory_credential_store.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

// Test `CredentialStore` that defers async completion so tests can finish
// store reads in a deterministic order.
@interface FakeDelayedCredentialStore : NSObject <CredentialStore>
- (instancetype)initWithCredentials:(NSArray<id<Credential>>*)credentials
    NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;
- (void)completePendingFetch;
@end

@implementation FakeDelayedCredentialStore {
  CredentialFetchCompletion _pendingCompletion;
}

@synthesize credentials = _credentials;

#pragma mark - Public

- (instancetype)initWithCredentials:(NSArray<id<Credential>>*)credentials {
  self = [super init];
  if (self) {
    _credentials = [credentials copy];
  }
  return self;
}

- (void)completePendingFetch {
  CredentialFetchCompletion completion = _pendingCompletion;
  _pendingCompletion = nil;
  if (completion) {
    completion(self.credentials);
  }
}

#pragma mark - CredentialStore

- (void)getCredentialsWithCompletion:(CredentialFetchCompletion)completion {
  _pendingCompletion = [completion copy];
}

- (id<Credential>)credentialWithRecordIdentifier:(NSString*)recordIdentifier {
  return nil;
}

@end

namespace {

class CredentialStoreUtilTest : public PlatformTest {
 public:
  base::test::SingleThreadTaskEnvironment env_;
};

// Returns a new credential with custom `record_identifier`, `username`, `gaia`,
// and `password`.
ArchivableCredential* MakeTestCredential(NSString* record_identifier,
                                         NSString* username,
                                         NSString* gaia,
                                         NSString* password = @"password") {
  return [[ArchivableCredential alloc] initWithFavicon:@"favicon"
                                                  gaia:gaia
                                              password:password
                                                  rank:5
                                      recordIdentifier:record_identifier
                                     serviceIdentifier:@"serviceIdentifier"
                                           serviceName:@"serviceName"
                              registryControlledDomain:@"example.com"
                                              username:username
                                                  note:@"note"
                                          lastUsedTime:0];
}

// Returns a new credential with dummy values. Specifically, username is set to
// @"userN" and password is set to @"passwordN", where "N" is the contents of
// `index`.
ArchivableCredential* GetTestCredential(NSString* index) {
  return MakeTestCredential([@"recordIdentifier" stringByAppendingString:index],
                            [@"user" stringByAppendingString:index],
                            /*gaia=*/nil,
                            [@"password" stringByAppendingString:index]);
}

// Returns true iff `container` contains a credential with username @"userN"
// where "N" is the contents of `index`.
bool ContainsTestCredential(NSArray<id<Credential>>* container,
                            NSString* index) {
  return [container indexOfObjectPassingTest:^(id<Credential> cred,
                                               NSUInteger unused, BOOL* stop) {
           return [cred.username
               isEqualToString:[@"user" stringByAppendingString:index]];
         }] != NSNotFound;
}

}  // namespace

TEST_F(CredentialStoreUtilTest, ReadFromMultipleCredentialStoresAsync) {
  // Use real MemoryCredentialStore rather than Mock so that we actually
  // dispatch tasks to queues.
  MemoryCredentialStore* credential_store_1 =
      [[MemoryCredentialStore alloc] init];
  [credential_store_1 addOrUpdateCredential:GetTestCredential(@"1")];
  [credential_store_1 addOrUpdateCredential:GetTestCredential(@"2")];

  MemoryCredentialStore* credential_store_2 =
      [[MemoryCredentialStore alloc] init];
  [credential_store_2 addOrUpdateCredential:GetTestCredential(@"3")];
  [credential_store_2 addOrUpdateCredential:GetTestCredential(@"4")];

  // Wrap Obj-C pointer in a struct to allow a C++ callback to write to it
  // without taking ownership.
  struct CredentialArrayHolder {
    NSArray<id<Credential>>* array = nil;
    base::WeakPtrFactory<CredentialArrayHolder> weak_factory{this};
  } all_credentials;

  auto cb = base::BindOnce(
      [](base::WeakPtr<CredentialArrayHolder> holder,
         NSArray<id<Credential>>* result) {
        // If a task goes rogue and outlives the holder, fail and halt rather
        // than writing to invalid memory and potentially corrupting subsequent
        // tests.
        ASSERT_TRUE(holder);
        holder->array = result;
      },
      all_credentials.weak_factory.GetWeakPtr());

  credential_store_util::ReadFromMultipleCredentialStoresAsync(
      @[ credential_store_1, credential_store_2 ],
      // Post to a runner on this thread to make the WeakPtr usage safe.
      base::BindPostTask(base::SequencedTaskRunner::GetCurrentDefault(),
                         std::move(cb)));

  base::WeakPtr<CredentialArrayHolder> weak_holder =
      all_credentials.weak_factory.GetWeakPtr();
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForActionTimeout,
      /* run_message_loop = */ true, ^BOOL {
        // We have to CHECK rather than ASSERT because ASSERT adds an implicit
        // return with type void. Crashing is still better than writing to
        // deallocated memory, and in any case it should never happen.
        CHECK(weak_holder);
        return weak_holder->array.count == 4;
      }));

  for (NSString* index in @[ @"1", @"2", @"3", @"4" ]) {
    EXPECT_TRUE(ContainsTestCredential(all_credentials.array, index))
        << @"Could not find credential with index `" << index
        << @"` in container.";
  }
}

// Tests that `ReadFromMultipleCredentialStoresAsync` deduplicates by
// `recordIdentifier` and preserves earlier-store precedence even when a later
// store finishes reading first.
TEST_F(CredentialStoreUtilTest,
       ReadFromMultipleCredentialStoresAsync_DeduplicatesOutOfOrder) {
  FakeDelayedCredentialStore* store_1 =
      [[FakeDelayedCredentialStore alloc] initWithCredentials:@[
        MakeTestCredential(@"shared_id", @"account_user", @"gaia_1"),
        MakeTestCredential(@"id_1", @"user1", @"gaia_1"),
      ]];
  FakeDelayedCredentialStore* store_2 =
      [[FakeDelayedCredentialStore alloc] initWithCredentials:@[
        MakeTestCredential(@"shared_id", @"profile_user", nil),
        MakeTestCredential(@"id_2", @"user2", nil),
      ]];

  base::test::TestFuture<NSArray<id<Credential>>*> future;
  credential_store_util::ReadFromMultipleCredentialStoresAsync(
      @[ store_1, store_2 ], future.GetCallback());

  // Complete the lower-precedence store first.
  [store_2 completePendingFetch];
  EXPECT_FALSE(future.IsReady());
  [store_1 completePendingFetch];

  NSArray<id<Credential>>* result = future.Take();
  ASSERT_EQ(result.count, 3u);
  EXPECT_NSEQ(result[0].recordIdentifier, @"shared_id");
  EXPECT_NSEQ(result[0].username, @"account_user");
  EXPECT_NSEQ(result[0].gaia, @"gaia_1");
  EXPECT_NSEQ(result[1].recordIdentifier, @"id_1");
  EXPECT_NSEQ(result[2].recordIdentifier, @"id_2");
}

// Tests that `ReadFromMultipleCredentialStoresAsync` handles empty store lists
// and stores returning `nil` credentials safely.
TEST_F(CredentialStoreUtilTest,
       ReadFromMultipleCredentialStoresAsync_EmptyAndNilResults) {
  base::test::TestFuture<NSArray<id<Credential>>*> empty_future;
  credential_store_util::ReadFromMultipleCredentialStoresAsync(
      @[], empty_future.GetCallback());
  EXPECT_EQ(empty_future.Take().count, 0u);

  FakeDelayedCredentialStore* nil_store =
      [[FakeDelayedCredentialStore alloc] initWithCredentials:nil];
  FakeDelayedCredentialStore* valid_store = [[FakeDelayedCredentialStore alloc]
      initWithCredentials:@[ MakeTestCredential(@"id_1", @"user1", nil) ]];

  base::test::TestFuture<NSArray<id<Credential>>*> future;
  credential_store_util::ReadFromMultipleCredentialStoresAsync(
      @[ nil_store, valid_store ], future.GetCallback());
  [valid_store completePendingFetch];
  [nil_store completePendingFetch];

  NSArray<id<Credential>>* result = future.Take();
  ASSERT_EQ(result.count, 1u);
  EXPECT_NSEQ(result[0].recordIdentifier, @"id_1");
}

// Tests that `MergeCredentials` omits credentials with `nil` or empty
// `recordIdentifier` and keeps the first occurrence within and across lists.
TEST_F(CredentialStoreUtilTest,
       MergeCredentials_SkipsInvalidIdentifiersAndDeduplicates) {
  NSArray<id<Credential>>* list_1 = @[
    MakeTestCredential(nil, @"nil_id_user", nil),
    MakeTestCredential(@"", @"empty_id_user", nil),
    MakeTestCredential(@"id_a", @"first", @"gaia_1"),
    MakeTestCredential(@"id_a", @"same_list_dup", nil),
  ];
  NSArray<id<Credential>>* list_2 = @[
    MakeTestCredential(@"id_a", @"other_list_dup", nil),
    MakeTestCredential(@"id_b", @"second", nil),
  ];

  NSArray<id<Credential>>* result =
      credential_store_util::MergeCredentials(@[ list_1, list_2 ]);
  ASSERT_EQ(result.count, 2u);
  EXPECT_NSEQ(result[0].recordIdentifier, @"id_a");
  EXPECT_NSEQ(result[0].username, @"first");
  EXPECT_NSEQ(result[0].gaia, @"gaia_1");
  EXPECT_NSEQ(result[1].recordIdentifier, @"id_b");
  EXPECT_NSEQ(result[1].username, @"second");
}
