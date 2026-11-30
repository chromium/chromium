// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/policy/core/common/cloud/user_cloud_policy_store.h"

#include <memory>

#include "base/command_line.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/logging.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "components/account_id/account_id.h"
#include "components/policy/buildflags/buildflags.h"
#include "components/policy/core/common/cloud/cloud_policy_constants.h"
#include "components/policy/core/common/cloud/mock_cloud_external_data_manager.h"
#include "components/policy/core/common/cloud/mock_cloud_policy_store.h"
#include "components/policy/core/common/cloud/test/policy_builder.h"
#include "components/policy/core/common/features.h"
#include "components/policy/core/common/policy_switches.h"
#include "components/policy/policy_constants.h"
#include "components/policy/proto/cloud_policy.pb.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using base::test::TaskEnvironment;
using base::test::TestFuture;
using testing::AllOf;
using testing::Eq;
using testing::Mock;
using testing::Property;
using testing::Sequence;

namespace policy {

namespace {

const base::TimeDelta kShortDelay = base::Seconds(15);

bool WriteStringToFile(const base::FilePath path, const std::string& data) {
  if (!base::CreateDirectory(path.DirName())) {
    DLOG(WARNING) << "Failed to create directory " << path.DirName().value();
    return false;
  }

  if (!base::WriteFile(path, data)) {
    DLOG(WARNING) << "Failed to write " << path.value();
    return false;
  }

  return true;
}

// Writes a valid user policy cache whose URLBlocklist has an entry of
// `entry_size` bytes to `policy_path`, and its signing key to `key_path`.
// Returns the serialized policy.
std::string WriteLargePolicyCache(const base::FilePath& policy_path,
                                  const base::FilePath& key_path,
                                  size_t entry_size) {
  UserPolicyBuilder builder;
  builder.SetDefaultInitialSigningKey();
  builder.payload().mutable_urlblocklist()->mutable_value()->add_entries(
      std::string(entry_size, 'a'));
  builder.Build();

  std::string policy_data = builder.GetBlob();
  EXPECT_TRUE(WriteStringToFile(policy_path, policy_data));

  // Write the key to disk so that key validation succeeds.
  enterprise_management::PolicySigningKey key;
  key.set_signing_key(builder.policy().new_public_key());
  key.set_signing_key_signature(
      builder.policy().new_public_key_verification_signature_deprecated());
  key.set_new_public_key_verification_data(
      builder.policy().new_public_key_verification_data());
  key.set_new_public_key_verification_data_signature(
      builder.policy().new_public_key_verification_data_signature());
  key.set_verification_key(GetPolicyVerificationKey());
  std::string key_data;
  EXPECT_TRUE(key.SerializeToString(&key_data));
  EXPECT_TRUE(WriteStringToFile(key_path, key_data));

  return policy_data;
}

}  // namespace

class UserCloudPolicyStoreTest : public testing::Test {
 public:
  UserCloudPolicyStoreTest()
      : task_environment_(
            base::test::SingleThreadTaskEnvironment::MainThreadType::UI,
            TaskEnvironment::TimeSource::MOCK_TIME) {}
  UserCloudPolicyStoreTest(const UserCloudPolicyStoreTest&) = delete;
  UserCloudPolicyStoreTest& operator=(const UserCloudPolicyStoreTest&) = delete;

  void SetUp() override {
    ASSERT_TRUE(tmp_dir_.CreateUniqueTempDir());
    store_ = std::make_unique<UserCloudPolicyStore>(
        policy_file(), key_file(), dm_protocol::GetChromeUserPolicyType(),
        base::SingleThreadTaskRunner::GetCurrentDefault());
    external_data_manager_ = std::make_unique<MockCloudExternalDataManager>();
    external_data_manager_->SetPolicyStore(store_.get());
    store_->SetSigninAccountId(PolicyBuilder::GetFakeAccountIdForTesting());
    EXPECT_EQ(PolicyBuilder::GetFakeAccountIdForTesting(),
              store_->signin_account_id());
    store_->AddObserver(&observer_);

    // Install an initial public key, so that by default the validation of
    // the stored/loaded policy blob succeeds (it looks like a new key
    // provision).
    policy_.SetDefaultInitialSigningKey();

    // This will change the verification key to be used by the
    // CloudPolicyValidator. It will allow for the policy provided by the
    // PolicyBuilder to pass the signature validation.
    base::CommandLine* command_line = base::CommandLine::ForCurrentProcess();
    command_line->AppendSwitchASCII(
        switches::kPolicyVerificationKey,
        PolicyBuilder::GetEncodedPolicyVerificationKey());

    InitPolicyPayload(&policy_.payload());

    policy_.Build();
  }

  void TearDown() override {
    store_->RemoveObserver(&observer_);
    external_data_manager_.reset();
    store_.reset();
    const base::TimeDelta kLongDelay = base::Seconds(60);
    task_environment_.FastForwardBy(kLongDelay);
  }

  void InitPolicyPayload(enterprise_management::CloudPolicySettings* payload) {
    payload->mutable_searchsuggestenabled()->set_value(true);
    payload->mutable_urlblocklist()->mutable_value()->add_entries(
        "chromium.org");
  }

  base::FilePath policy_file() {
    return tmp_dir_.GetPath().AppendASCII("policy");
  }

  base::FilePath key_file() {
    return tmp_dir_.GetPath().AppendASCII("policy_key");
  }

  // Verifies that store_->policy_map() has the appropriate entries.
  void VerifyPolicyMap(CloudPolicyStore* store) {
    EXPECT_EQ(2U, store->policy_map().size());
    const PolicyMap::Entry* entry =
        store->policy_map().Get(key::kSearchSuggestEnabled);
    ASSERT_TRUE(entry);
    EXPECT_EQ(true, *entry->value(base::Value::Type::BOOLEAN));
    ASSERT_TRUE(store->policy_map().Get(key::kURLBlocklist));
  }

  enterprise_management::PolicyData GetExpectedPolicyData() const {
    enterprise_management::PolicyData expected = policy_.policy_data();
    expected.clear_policy_value();
    return expected;
  }

  // Install an expectation on |observer_| for an error code. Return a
  // TestFuture that can wait until the error arrives.
  [[nodiscard]] TestFuture<void> ExpectError(CloudPolicyStore* store,
                                             CloudPolicyStore::Status error) {
    base::test::TestFuture<void> error_observed;
    EXPECT_CALL(observer_,
                OnStoreError(AllOf(
                    Eq(store), Property(&CloudPolicyStore::status, Eq(error)))))
        .WillOnce(base::test::RunOnceClosure(error_observed.GetCallback()));
    return error_observed;
  }

  void StorePolicyAndEnsureLoaded(
      const enterprise_management::PolicyFetchResponse& policy) {
    base::test::TestFuture<void> future;
    Sequence s;
    EXPECT_CALL(*external_data_manager_, OnPolicyStoreLoaded()).InSequence(s);
    EXPECT_CALL(observer_, OnStoreLoaded(store_.get()))
        .InSequence(s)
        .WillOnce(base::test::RunOnceClosure(future.GetCallback()));
    store_->Store(policy);
    EXPECT_TRUE(future.Wait());
    Mock::VerifyAndClearExpectations(external_data_manager_.get());
    Mock::VerifyAndClearExpectations(&observer_);
    ASSERT_TRUE(store_->policy());
    // Wait for the policy to be written into a file.
    task_environment_.FastForwardBy(kShortDelay);
  }

  UserPolicyBuilder policy_;
  MockCloudPolicyStoreObserver observer_;
  std::unique_ptr<UserCloudPolicyStore> store_;
  std::unique_ptr<MockCloudExternalDataManager> external_data_manager_;

  base::test::SingleThreadTaskEnvironment task_environment_;

  base::ScopedTempDir tmp_dir_;
};

TEST_F(UserCloudPolicyStoreTest, LoadWithNoFile) {
  EXPECT_FALSE(store_->policy());
  EXPECT_TRUE(store_->policy_map().empty());

  base::test::TestFuture<void> future;
  Sequence s;
  EXPECT_CALL(*external_data_manager_, OnPolicyStoreLoaded()).InSequence(s);
  EXPECT_CALL(observer_, OnStoreLoaded(store_.get()))
      .InSequence(s)
      .WillOnce(base::test::RunOnceClosure(future.GetCallback()));
  store_->Load();

  EXPECT_TRUE(future.Wait());
  EXPECT_FALSE(store_->policy());
  EXPECT_TRUE(store_->policy_map().empty());
}

TEST_F(UserCloudPolicyStoreTest, LoadWithInvalidFile) {
  EXPECT_FALSE(store_->policy());
  EXPECT_TRUE(store_->policy_map().empty());

  // Create a bogus file.
  ASSERT_TRUE(base::CreateDirectory(policy_file().DirName()));
  std::string bogus_data = "bogus_data";
  ASSERT_TRUE(base::WriteFile(policy_file(), bogus_data));

  TestFuture<void> error_observed =
      ExpectError(store_.get(), CloudPolicyStore::STATUS_LOAD_ERROR);
  store_->Load();
  EXPECT_TRUE(error_observed.Wait());

  EXPECT_FALSE(store_->policy());
  EXPECT_TRUE(store_->policy_map().empty());
}

TEST_F(UserCloudPolicyStoreTest, LoadImmediatelyWithNoFile) {
  EXPECT_FALSE(store_->policy());
  EXPECT_TRUE(store_->policy_map().empty());

  Sequence s;
  EXPECT_CALL(*external_data_manager_, OnPolicyStoreLoaded()).InSequence(s);
  EXPECT_CALL(observer_, OnStoreLoaded(store_.get())).InSequence(s);
  store_->LoadImmediately();  // Should load without running the message loop.

  EXPECT_FALSE(store_->policy());
  EXPECT_TRUE(store_->policy_map().empty());
}

TEST_F(UserCloudPolicyStoreTest, LoadImmediatelyWithInvalidFile) {
  EXPECT_FALSE(store_->policy());
  EXPECT_TRUE(store_->policy_map().empty());

  // Create a bogus file.
  ASSERT_TRUE(base::CreateDirectory(policy_file().DirName()));
  std::string bogus_data = "bogus_data";
  ASSERT_TRUE(base::WriteFile(policy_file(), bogus_data));

  TestFuture<void> error_observed =
      ExpectError(store_.get(), CloudPolicyStore::STATUS_LOAD_ERROR);
  store_->LoadImmediately();  // Should load without running the message loop.

  EXPECT_FALSE(store_->policy());
  EXPECT_TRUE(store_->policy_map().empty());
}

// Load file from cache with no key data - should give us a validation error.
TEST_F(UserCloudPolicyStoreTest, ShouldFailToLoadUnsignedPolicy) {
  UserPolicyBuilder unsigned_builder;
  unsigned_builder.UnsetSigningKey();
  InitPolicyPayload(&unsigned_builder.payload());
  unsigned_builder.Build();
  // Policy should be unsigned.
  EXPECT_FALSE(unsigned_builder.policy().has_policy_data_signature());

  // Write policy to disk.
  std::string data;
  ASSERT_TRUE(unsigned_builder.policy().SerializeToString(&data));
  ASSERT_TRUE(base::CreateDirectory(policy_file().DirName()));
  ASSERT_TRUE(base::WriteFile(policy_file(), data));

  // Now make sure the data generates a validation error.
  TestFuture<void> error_observed =
      ExpectError(store_.get(), CloudPolicyStore::STATUS_VALIDATION_ERROR);
  store_->LoadImmediately();  // Should load without running the message loop.
  Mock::VerifyAndClearExpectations(&observer_);

  // Now mimic a new policy coming down - this should result in a new key
  // being installed.
  StorePolicyAndEnsureLoaded(policy_.policy());
  EXPECT_EQ(policy_.policy().new_public_key(),
            store_->policy_signature_public_key());
  EXPECT_TRUE(store_->policy()->has_public_key_version());
  EXPECT_TRUE(base::PathExists(key_file()));
}

TEST_F(UserCloudPolicyStoreTest, Store) {
  EXPECT_FALSE(store_->policy());
  EXPECT_TRUE(store_->policy_map().empty());

  // Store a simple policy and make sure it ends up as the currently active
  // policy.
  StorePolicyAndEnsureLoaded(policy_.policy());

  // Policy should be decoded and stored.
  EXPECT_EQ(GetExpectedPolicyData().SerializeAsString(),
            store_->policy()->SerializeAsString());
  EXPECT_FALSE(store_->policy()->has_policy_value());
  EXPECT_NE(0u, store_->policy_value_hash());
  VerifyPolicyMap(store_.get());
  EXPECT_EQ(CloudPolicyStore::STATUS_OK, store_->status());
}

TEST_F(UserCloudPolicyStoreTest, StoreThenClear) {
  EXPECT_FALSE(store_->policy());
  EXPECT_TRUE(store_->policy_map().empty());

  // Store a simple policy and make sure the file exists.
  // policy.
  StorePolicyAndEnsureLoaded(policy_.policy());
  EXPECT_FALSE(store_->policy_map().empty());

  // Policy file should exist.
  ASSERT_TRUE(base::PathExists(policy_file()));

  base::test::TestFuture<void> future;
  Sequence s;
  EXPECT_CALL(*external_data_manager_, OnPolicyStoreLoaded()).InSequence(s);
  EXPECT_CALL(observer_, OnStoreLoaded(store_.get()))
      .InSequence(s)
      .WillOnce(base::test::RunOnceClosure(future.GetCallback()));
  store_->Clear();
  EXPECT_TRUE(future.Wait());
  // Wait for the file to be cleared.
  task_environment_.FastForwardBy(kShortDelay);

  // Policy file should not exist.
  ASSERT_TRUE(!base::PathExists(policy_file()));

  // Policy should be gone.
  EXPECT_FALSE(store_->policy());
  EXPECT_TRUE(store_->policy_map().empty());
  EXPECT_EQ(CloudPolicyStore::STATUS_OK, store_->status());
}

TEST_F(UserCloudPolicyStoreTest, StoreRotatedKey) {
  EXPECT_FALSE(store_->policy());
  EXPECT_TRUE(store_->policy_map().empty());

  // Store a simple policy and make sure it ends up as the currently active
  // policy.
  StorePolicyAndEnsureLoaded(policy_.policy());
  EXPECT_FALSE(policy_.policy().has_new_public_key_signature());
  std::string original_policy_key = policy_.policy().new_public_key();
  EXPECT_EQ(original_policy_key, store_->policy_signature_public_key());

  // Now do key rotation.
  policy_.SetDefaultSigningKey();
  policy_.SetDefaultNewSigningKey();
  policy_.Build();
  EXPECT_TRUE(policy_.policy().has_new_public_key_signature());
  EXPECT_NE(original_policy_key, policy_.policy().new_public_key());
  StorePolicyAndEnsureLoaded(policy_.policy());
  EXPECT_EQ(policy_.policy().new_public_key(),
            store_->policy_signature_public_key());
}

TEST_F(UserCloudPolicyStoreTest, ProvisionKeyTwice) {
  EXPECT_FALSE(store_->policy());
  EXPECT_TRUE(store_->policy_map().empty());

  // Store a simple policy and make sure it ends up as the currently active
  // policy.
  StorePolicyAndEnsureLoaded(policy_.policy());

  // Now try sending down policy signed with a different key (i.e. do key
  // rotation with a key not signed with the original signing key).
  policy_.UnsetSigningKey();
  policy_.SetDefaultNewSigningKey();
  policy_.Build();
  EXPECT_FALSE(policy_.policy().has_new_public_key_signature());

  TestFuture<void> error_observed =
      ExpectError(store_.get(), CloudPolicyStore::STATUS_VALIDATION_ERROR);
  store_->Store(policy_.policy());
  EXPECT_TRUE(error_observed.Wait());
}

TEST_F(UserCloudPolicyStoreTest, StoreTwoTimes) {
  EXPECT_FALSE(store_->policy());
  EXPECT_TRUE(store_->policy_map().empty());

  // Store a simple policy then store a second policy before the first one
  // finishes validating, and make sure the second policy ends up as the active
  // policy.
  UserPolicyBuilder first_policy;
  first_policy.SetDefaultInitialSigningKey();
  first_policy.payload().mutable_searchsuggestenabled()->set_value(false);
  first_policy.Build();
  StorePolicyAndEnsureLoaded(first_policy.policy());

  // Rebuild policy with the same signing key as |first_policy| (no rotation).
  policy_.UnsetNewSigningKey();
  policy_.SetDefaultSigningKey();
  policy_.Build();
  ASSERT_FALSE(policy_.policy().has_new_public_key());
  StorePolicyAndEnsureLoaded(policy_.policy());

  // Policy should be decoded and stored.
  EXPECT_EQ(GetExpectedPolicyData().SerializeAsString(),
            store_->policy()->SerializeAsString());
  EXPECT_FALSE(store_->policy()->has_policy_value());
  EXPECT_NE(0u, store_->policy_value_hash());
  VerifyPolicyMap(store_.get());
  EXPECT_EQ(CloudPolicyStore::STATUS_OK, store_->status());
}

TEST_F(UserCloudPolicyStoreTest, StoreThenLoad) {
  // Store a simple policy and make sure it can be read back in.
  // policy.
  StorePolicyAndEnsureLoaded(policy_.policy());
  EXPECT_FALSE(store_->policy_signature_public_key().empty());

  // Now, make sure the policy can be read back in from a second store.
  std::unique_ptr<UserCloudPolicyStore> store2(new UserCloudPolicyStore(
      policy_file(), key_file(), dm_protocol::GetChromeUserPolicyType(),
      base::SingleThreadTaskRunner::GetCurrentDefault()));
  store2->SetSigninAccountId(PolicyBuilder::GetFakeAccountIdForTesting());
  store2->AddObserver(&observer_);
  base::test::TestFuture<void> error_observed;
  EXPECT_CALL(observer_, OnStoreLoaded(store2.get()))
      .WillOnce(base::test::RunOnceClosure(error_observed.GetCallback()));
  store2->Load();
  EXPECT_TRUE(error_observed.Wait());

  ASSERT_TRUE(store2->policy());
  EXPECT_EQ(GetExpectedPolicyData().SerializeAsString(),
            store2->policy()->SerializeAsString());
  EXPECT_FALSE(store2->policy()->has_policy_value());
  EXPECT_NE(0u, store2->policy_value_hash());
  EXPECT_EQ(store_->policy_value_hash(), store2->policy_value_hash());
  VerifyPolicyMap(store2.get());
  EXPECT_EQ(CloudPolicyStore::STATUS_OK, store2->status());
  store2->RemoveObserver(&observer_);
  // Make sure that we properly resurrected the keys.
  EXPECT_EQ(store2->policy_signature_public_key(),
            store_->policy_signature_public_key());
}

TEST_F(UserCloudPolicyStoreTest, StoreThenLoadImmediately) {
  // Store a simple policy and make sure it can be read back in.
  // policy.
  StorePolicyAndEnsureLoaded(policy_.policy());

  // Now, make sure the policy can be read back in from a second store.
  std::unique_ptr<UserCloudPolicyStore> store2(new UserCloudPolicyStore(
      policy_file(), key_file(), dm_protocol::GetChromeUserPolicyType(),
      base::SingleThreadTaskRunner::GetCurrentDefault()));
  store2->SetSigninAccountId(PolicyBuilder::GetFakeAccountIdForTesting());
  store2->AddObserver(&observer_);
  EXPECT_CALL(observer_, OnStoreLoaded(store2.get()));
  store2->LoadImmediately();  // Should load without running the message loop.

  ASSERT_TRUE(store2->policy());
  EXPECT_EQ(GetExpectedPolicyData().SerializeAsString(),
            store2->policy()->SerializeAsString());
  EXPECT_FALSE(store2->policy()->has_policy_value());
  VerifyPolicyMap(store2.get());
  EXPECT_EQ(CloudPolicyStore::STATUS_OK, store2->status());
  store2->RemoveObserver(&observer_);
}

TEST_F(UserCloudPolicyStoreTest, StoreValidationError) {
  // Create an invalid policy (no policy type).
  policy_.policy_data().clear_policy_type();
  policy_.Build();

  // Store policy.
  TestFuture<void> error_observed =
      ExpectError(store_.get(), CloudPolicyStore::STATUS_VALIDATION_ERROR);
  store_->Store(policy_.policy());
  EXPECT_TRUE(error_observed.Wait());
  ASSERT_FALSE(store_->policy());
}

TEST_F(UserCloudPolicyStoreTest, StoreUnsigned) {
  // Create unsigned policy, try to store it, should get a validation error.
  policy_.policy().mutable_policy_data_signature()->clear();

  // Store policy.
  TestFuture<void> error_observed =
      ExpectError(store_.get(), CloudPolicyStore::STATUS_VALIDATION_ERROR);
  store_->Store(policy_.policy());
  EXPECT_TRUE(error_observed.Wait());
  ASSERT_FALSE(store_->policy());
}

TEST_F(UserCloudPolicyStoreTest, LoadValidationError) {
  AccountId other_account_id = AccountId::FromUserEmailGaiaId(
      "foobar@foobar.com", GaiaId("another-gaia-id"));
  // Force a validation error by changing the account id after policy is stored.
  StorePolicyAndEnsureLoaded(policy_.policy());

  // Sign out, and sign back in as a different user, and try to load the profile
  // data (should fail due to mismatched account id).
  std::unique_ptr<UserCloudPolicyStore> store2(new UserCloudPolicyStore(
      policy_file(), key_file(), dm_protocol::GetChromeUserPolicyType(),
      base::SingleThreadTaskRunner::GetCurrentDefault()));
  store2->SetSigninAccountId(other_account_id);
  store2->AddObserver(&observer_);
  TestFuture<void> error2_observed =
      ExpectError(store2.get(), CloudPolicyStore::STATUS_VALIDATION_ERROR);
  store2->Load();
  EXPECT_TRUE(error2_observed.Wait());

  ASSERT_FALSE(store2->policy());
  store2->RemoveObserver(&observer_);

  // Sign out - we should be able to load the policy (don't check users
  // when signed out).
  std::unique_ptr<UserCloudPolicyStore> store3(new UserCloudPolicyStore(
      policy_file(), key_file(), dm_protocol::GetChromeUserPolicyType(),
      base::SingleThreadTaskRunner::GetCurrentDefault()));
  store3->AddObserver(&observer_);
  base::test::TestFuture<void> future;
  EXPECT_CALL(observer_, OnStoreLoaded(store3.get()))
      .WillOnce(base::test::RunOnceClosure(future.GetCallback()));
  store3->Load();
  EXPECT_TRUE(future.Wait());

  ASSERT_TRUE(store3->policy());
  store3->RemoveObserver(&observer_);

  // Now start a signin as a different user - this should fail validation.
  std::unique_ptr<UserCloudPolicyStore> store4(new UserCloudPolicyStore(
      policy_file(), key_file(), dm_protocol::GetChromeUserPolicyType(),
      base::SingleThreadTaskRunner::GetCurrentDefault()));
  store4->SetSigninAccountId(other_account_id);
  store4->AddObserver(&observer_);
  TestFuture<void> error4_observed =
      ExpectError(store4.get(), CloudPolicyStore::STATUS_VALIDATION_ERROR);
  store4->Load();
  EXPECT_TRUE(error4_observed.Wait());

  ASSERT_FALSE(store4->policy());
  store4->RemoveObserver(&observer_);
}

#if BUILDFLAG(ALLOW_FAKE_DMSERVER)
TEST_F(UserCloudPolicyStoreTest, UseFakeDmserverSkipsAccountValidation) {
  base::test::ScopedCommandLine scoped_command_line;
  base::CommandLine::ForCurrentProcess()->AppendSwitch(
      switches::kUseFakeDmserver);
  AccountId other_account_id = AccountId::FromUserEmailGaiaId(
      "foobar@foobar.com", GaiaId("another-gaia-id"));
  store_->SetSigninAccountId(other_account_id);

  StorePolicyAndEnsureLoaded(policy_.policy());
  VerifyPolicyMap(store_.get());
  EXPECT_EQ(CloudPolicyStore::STATUS_OK, store_->status());
}
#endif

TEST_F(UserCloudPolicyStoreTest, KeyRotation) {
  // Make sure when we load data from disk with a different key, that we trigger
  // a server-side key rotation.
  StorePolicyAndEnsureLoaded(policy_.policy());
  ASSERT_TRUE(store_->policy()->has_public_key_version());

  std::string key_data;
  enterprise_management::PolicySigningKey key;
  ASSERT_TRUE(base::ReadFileToString(key_file(), &key_data));
  ASSERT_TRUE(key.ParseFromString(key_data));
  key.set_verification_key("different_key");
  key.SerializeToString(&key_data);
  WriteStringToFile(key_file(), key_data);

  // Now load this in a new store - this should trigger key rotation. The keys
  // will still verify using the existing verification key.
  std::unique_ptr<UserCloudPolicyStore> store2(new UserCloudPolicyStore(
      policy_file(), key_file(), dm_protocol::GetChromeUserPolicyType(),
      base::SingleThreadTaskRunner::GetCurrentDefault()));
  store2->SetSigninAccountId(PolicyBuilder::GetFakeAccountIdForTesting());
  store2->AddObserver(&observer_);
  base::test::TestFuture<void> store2_loaded;
  EXPECT_CALL(observer_, OnStoreLoaded(store2.get()))
      .WillOnce(base::test::RunOnceClosure(store2_loaded.GetCallback()));
  store2->Load();
  EXPECT_TRUE(store2_loaded.Wait());
  ASSERT_TRUE(store2->policy());
  ASSERT_FALSE(store2->policy()->has_public_key_version());
  store2->RemoveObserver(&observer_);
}

TEST_F(UserCloudPolicyStoreTest, InvalidCachedVerificationSignature) {
  // Make sure that we reject code with an invalid key.
  StorePolicyAndEnsureLoaded(policy_.policy());

  std::string key_data;
  enterprise_management::PolicySigningKey key;
  ASSERT_TRUE(base::ReadFileToString(key_file(), &key_data));
  ASSERT_TRUE(key.ParseFromString(key_data));
  key.set_signing_key_signature("different_key");
  key.SerializeToString(&key_data);
  WriteStringToFile(key_file(), key_data);

  // Now load this in a new store - this should cause a validation error because
  // the key won't verify.
  std::unique_ptr<UserCloudPolicyStore> store2(new UserCloudPolicyStore(
      policy_file(), key_file(), dm_protocol::GetChromeUserPolicyType(),
      base::SingleThreadTaskRunner::GetCurrentDefault()));
  store2->SetSigninAccountId(PolicyBuilder::GetFakeAccountIdForTesting());
  store2->AddObserver(&observer_);
  TestFuture<void> error_observed =
      ExpectError(store2.get(), CloudPolicyStore::STATUS_VALIDATION_ERROR);
  store2->Load();
  EXPECT_TRUE(error_observed.Wait());
  store2->RemoveObserver(&observer_);
}

TEST_F(UserCloudPolicyStoreTest, LoadPolicyExceedingTwoMegabytes) {
  // A ~3 MiB cache is over the 2 MiB limit that applies when
  // kUserPolicyCacheSizeLimit is disabled.
  const std::string policy_data =
      WriteLargePolicyCache(policy_file(), key_file(), 3 * 1024 * 1024);
  ASSERT_GT(policy_data.size(), 2u * 1024u * 1024u);

  // With kUserPolicyCacheSizeLimit disabled, loading should fail with
  // STATUS_LOAD_ERROR.
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndDisableFeature(
        features::kUserPolicyCacheSizeLimit);

    std::unique_ptr<UserCloudPolicyStore> store_disabled =
        std::make_unique<UserCloudPolicyStore>(
            policy_file(), key_file(), dm_protocol::GetChromeUserPolicyType(),
            base::SingleThreadTaskRunner::GetCurrentDefault());
    store_disabled->SetSigninAccountId(
        PolicyBuilder::GetFakeAccountIdForTesting());
    MockCloudPolicyStoreObserver observer_disabled;
    store_disabled->AddObserver(&observer_disabled);

    base::test::TestFuture<void> error_future;
    EXPECT_CALL(
        observer_disabled,
        OnStoreError(AllOf(Eq(store_disabled.get()),
                           Property(&CloudPolicyStore::status,
                                    Eq(CloudPolicyStore::STATUS_LOAD_ERROR)))))
        .WillOnce(base::test::RunOnceClosure(error_future.GetCallback()));

    store_disabled->Load();
    EXPECT_TRUE(error_future.Wait());
    EXPECT_FALSE(store_disabled->policy());
    store_disabled->RemoveObserver(&observer_disabled);
  }

  // With default features (kUserPolicyCacheSizeLimit enabled by default, with a
  // 20 MiB limit), loading a ~3 MiB cache should succeed with STATUS_OK and
  // record the cache size in KB.
  base::HistogramTester histogram_tester;
  std::unique_ptr<UserCloudPolicyStore> store_default =
      std::make_unique<UserCloudPolicyStore>(
          policy_file(), key_file(), dm_protocol::GetChromeUserPolicyType(),
          base::SingleThreadTaskRunner::GetCurrentDefault());
  store_default->SetSigninAccountId(
      PolicyBuilder::GetFakeAccountIdForTesting());
  MockCloudPolicyStoreObserver observer_default;
  store_default->AddObserver(&observer_default);

  base::test::TestFuture<void> loaded_future;
  EXPECT_CALL(observer_default, OnStoreLoaded(store_default.get()))
      .WillOnce(base::test::RunOnceClosure(loaded_future.GetCallback()));

  store_default->Load();
  EXPECT_TRUE(loaded_future.Wait());
  EXPECT_EQ(CloudPolicyStore::STATUS_OK, store_default->status());
  ASSERT_TRUE(store_default->policy());
  histogram_tester.ExpectUniqueSample(
      "Enterprise.CloudPolicy.LocalCacheSize.User", policy_data.size() / 1024,
      1);

  store_default->RemoveObserver(&observer_default);
}

TEST_F(UserCloudPolicyStoreTest, LoadPolicyExceedingTwentyMegabytes) {
  // A ~21 MiB cache is over the 20 MiB limit, so loading should fail with
  // STATUS_LOAD_ERROR.
  const std::string policy_data =
      WriteLargePolicyCache(policy_file(), key_file(), 21 * 1024 * 1024);
  ASSERT_GT(policy_data.size(), 20u * 1024u * 1024u);

  std::unique_ptr<UserCloudPolicyStore> store =
      std::make_unique<UserCloudPolicyStore>(
          policy_file(), key_file(), dm_protocol::GetChromeUserPolicyType(),
          base::SingleThreadTaskRunner::GetCurrentDefault());
  store->SetSigninAccountId(PolicyBuilder::GetFakeAccountIdForTesting());
  MockCloudPolicyStoreObserver observer;
  store->AddObserver(&observer);

  base::test::TestFuture<void> error_future;
  EXPECT_CALL(observer, OnStoreError(AllOf(
                            Eq(store.get()),
                            Property(&CloudPolicyStore::status,
                                     Eq(CloudPolicyStore::STATUS_LOAD_ERROR)))))
      .WillOnce(base::test::RunOnceClosure(error_future.GetCallback()));

  store->Load();
  EXPECT_TRUE(error_future.Wait());
  EXPECT_FALSE(store->policy());
  store->RemoveObserver(&observer);
}

TEST_F(UserCloudPolicyStoreTest, LoadPolicyExceedingSizeLimitParameter) {
  // The kUserPolicyCacheSizeLimitMb parameter sets the user cache limit, so a
  // ~5 MiB cache fails to load with a 4 MiB limit.
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kUserPolicyCacheSizeLimit,
      {{features::kUserPolicyCacheSizeLimitMb.name, "4"}});

  const std::string policy_data =
      WriteLargePolicyCache(policy_file(), key_file(), 5 * 1024 * 1024);
  ASSERT_GT(policy_data.size(), 4u * 1024u * 1024u);

  std::unique_ptr<UserCloudPolicyStore> store =
      std::make_unique<UserCloudPolicyStore>(
          policy_file(), key_file(), dm_protocol::GetChromeUserPolicyType(),
          base::SingleThreadTaskRunner::GetCurrentDefault());
  store->SetSigninAccountId(PolicyBuilder::GetFakeAccountIdForTesting());
  MockCloudPolicyStoreObserver observer;
  store->AddObserver(&observer);

  base::test::TestFuture<void> error_future;
  EXPECT_CALL(observer, OnStoreError(AllOf(
                            Eq(store.get()),
                            Property(&CloudPolicyStore::status,
                                     Eq(CloudPolicyStore::STATUS_LOAD_ERROR)))))
      .WillOnce(base::test::RunOnceClosure(error_future.GetCallback()));

  store->Load();
  EXPECT_TRUE(error_future.Wait());
  EXPECT_FALSE(store->policy());
  store->RemoveObserver(&observer);
}

TEST_F(UserCloudPolicyStoreTest, LoadPolicyWithSizeLimitParameterBelowMinimum) {
  // The user cache limit is never below 2 MiB, so a ~1.5 MiB cache loads even
  // though the kUserPolicyCacheSizeLimitMb parameter is 1.
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kUserPolicyCacheSizeLimit,
      {{features::kUserPolicyCacheSizeLimitMb.name, "1"}});

  const std::string policy_data =
      WriteLargePolicyCache(policy_file(), key_file(), 1536 * 1024);
  ASSERT_GT(policy_data.size(), 1u * 1024u * 1024u);
  ASSERT_LT(policy_data.size(), 2u * 1024u * 1024u);

  std::unique_ptr<UserCloudPolicyStore> store =
      std::make_unique<UserCloudPolicyStore>(
          policy_file(), key_file(), dm_protocol::GetChromeUserPolicyType(),
          base::SingleThreadTaskRunner::GetCurrentDefault());
  store->SetSigninAccountId(PolicyBuilder::GetFakeAccountIdForTesting());
  MockCloudPolicyStoreObserver observer;
  store->AddObserver(&observer);

  base::test::TestFuture<void> loaded_future;
  EXPECT_CALL(observer, OnStoreLoaded(store.get()))
      .WillOnce(base::test::RunOnceClosure(loaded_future.GetCallback()));

  store->Load();
  EXPECT_TRUE(loaded_future.Wait());
  EXPECT_EQ(CloudPolicyStore::STATUS_OK, store->status());
  EXPECT_TRUE(store->policy());
  store->RemoveObserver(&observer);
}

}  // namespace policy
