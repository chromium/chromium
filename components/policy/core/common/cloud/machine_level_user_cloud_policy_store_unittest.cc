// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/policy/core/common/cloud/machine_level_user_cloud_policy_store.h"

#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/logging.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "build/build_config.h"
#include "components/policy/core/common/cloud/cloud_policy_constants.h"
#include "components/policy/core/common/cloud/cloud_policy_util.h"
#include "components/policy/core/common/cloud/mock_cloud_policy_store.h"
#include "components/policy/core/common/cloud/test/policy_builder.h"
#include "components/policy/core/common/features.h"
#include "components/policy/core/common/policy_switches.h"
#include "components/policy/proto/cloud_policy.pb.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using ::testing::_;

namespace policy {
namespace {
constexpr int kPublicKeyVersion = 0;
}

// The unit test for MachineLevelUserCloudPolicyStore. Note that most of test
// cases are covered by UserCloudPolicyStoreTest so that the cases here are
// focus on testing the unique part of MachineLevelUserCloudPolicyStore.
class MachineLevelUserCloudPolicyStoreTest : public ::testing::Test {
 public:
  MachineLevelUserCloudPolicyStoreTest()
      : task_environment_(base::test::TaskEnvironment::MainThreadType::UI) {
    policy_.SetDefaultInitialSigningKey();
    policy_.policy_data().set_policy_type(
        dm_protocol::kChromeMachineLevelUserCloudPolicyType);
    policy_.payload().mutable_searchsuggestenabled()->set_value(false);
    policy_.Build();
  }
  MachineLevelUserCloudPolicyStoreTest(
      const MachineLevelUserCloudPolicyStoreTest&) = delete;
  MachineLevelUserCloudPolicyStoreTest& operator=(
      const MachineLevelUserCloudPolicyStoreTest&) = delete;

  ~MachineLevelUserCloudPolicyStoreTest() override = default;

  void SetUp() override {
    ASSERT_TRUE(tmp_policy_dir_.CreateUniqueTempDir());
    updater_policy_dir_ =
        tmp_policy_dir_.GetPath().AppendASCII("updater_policies");
    store_ = CreateStore();
    base::CommandLine* command_line = base::CommandLine::ForCurrentProcess();
    command_line->AppendSwitchASCII(
        switches::kPolicyVerificationKey,
        PolicyBuilder::GetEncodedPolicyVerificationKey());
  }

  void SetExpectedPolicyMap(PolicySource source) {
    expected_policy_map_.Clear();
    expected_policy_map_.Set("SearchSuggestEnabled", POLICY_LEVEL_MANDATORY,
                             POLICY_SCOPE_MACHINE, source, base::Value(false),
                             nullptr);
  }

  std::unique_ptr<MachineLevelUserCloudPolicyStore> CreateStore() {
    std::unique_ptr<MachineLevelUserCloudPolicyStore> store =
        MachineLevelUserCloudPolicyStore::Create(
            DMToken::CreateValidToken(PolicyBuilder::kFakeToken),
            PolicyBuilder::kFakeDeviceId, updater_policy_dir_,
            tmp_policy_dir_.GetPath(),
            base::SingleThreadTaskRunner::GetCurrentDefault());
    store->AddObserver(&observer_);
    return store;
  }

  void TearDown() override {
    store_->RemoveObserver(&observer_);
    store_.reset();
    base::RunLoop().RunUntilIdle();
  }

  const base::FilePath updater_policy_cache_path() const {
    return updater_policy_dir_
        .AppendASCII(
            policy::dm_protocol::kChromeMachineLevelUserCloudPolicyTypeBase64)
        .AppendASCII("PolicyFetchResponse");
  }

  const base::FilePath updater_policy_info_path() const {
    return updater_policy_dir_.AppendASCII("CachedPolicyInfo");
  }

  void StorePolicyInUpdaterPath(
      const enterprise_management::PolicyFetchResponse& policy) {
    ASSERT_TRUE(base::CreateDirectory(updater_policy_cache_path().DirName()));
    EXPECT_CALL(observer_, OnStoreLoaded(store_.get()));
    store_->Store(policy);
    base::RunLoop().RunUntilIdle();
    ::testing::Mock::VerifyAndClearExpectations(&observer_);
    base::FilePath policy_path = tmp_policy_dir_.GetPath().AppendASCII(
        "Machine Level User Cloud Policy");
    ASSERT_TRUE(base::CopyFile(policy_path, updater_policy_info_path()));
    ASSERT_TRUE(base::Move(policy_path, updater_policy_cache_path()));
  }

  void WritePolicyToUpdaterPath(
      const enterprise_management::PolicyFetchResponse& policy) {
    ASSERT_TRUE(base::CreateDirectory(updater_policy_cache_path().DirName()));
    std::string data;
    ASSERT_TRUE(policy.SerializeToString(&data));
    ASSERT_TRUE(base::WriteFile(updater_policy_cache_path(), data));
    ASSERT_TRUE(base::WriteFile(updater_policy_info_path(), data));
  }

  void StoreDefaultPolicy(
      const enterprise_management::PolicyFetchResponse& policy) {
    std::unique_ptr<MachineLevelUserCloudPolicyStore> store = CreateStore();
    base::RunLoop run_loop;
    EXPECT_CALL(observer_, OnStoreLoaded(store.get()))
        .WillOnce(base::test::RunOnceClosure(run_loop.QuitClosure()));
    store->Store(policy);
    run_loop.Run();
    const base::FilePath signing_key_path = tmp_policy_dir_.GetPath().Append(
        FILE_PATH_LITERAL("Machine Level User Cloud Policy Signing Key"));
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return base::PathExists(signing_key_path); }));
    store->RemoveObserver(&observer_);
    ::testing::Mock::VerifyAndClearExpectations(&observer_);
  }

  std::unique_ptr<MachineLevelUserCloudPolicyStore> store_;

  base::ScopedTempDir tmp_policy_dir_;
  base::FilePath updater_policy_dir_;
  UserPolicyBuilder policy_;
  UserPolicyBuilder updater_policy_;
  MockCloudPolicyStoreObserver observer_;
  PolicyMap expected_policy_map_;

 private:
  base::test::TaskEnvironment task_environment_;
};

TEST_F(MachineLevelUserCloudPolicyStoreTest, LoadWithoutDMToken) {
  store_->SetupRegistration(DMToken::CreateEmptyToken(), std::string());
  EXPECT_FALSE(store_->policy());
  EXPECT_TRUE(store_->policy_map().empty());

  EXPECT_CALL(observer_, OnStoreLoaded(_)).Times(0);
  EXPECT_CALL(observer_, OnStoreError(_)).Times(0);

  store_->Load();
  base::RunLoop().RunUntilIdle();

  EXPECT_FALSE(store_->policy());
  EXPECT_TRUE(store_->policy_map().empty());

  ::testing::Mock::VerifyAndClearExpectations(&observer_);
}

TEST_F(MachineLevelUserCloudPolicyStoreTest, LoadImmediatelyWithoutDMToken) {
  store_->SetupRegistration(DMToken::CreateEmptyToken(), std::string());
  EXPECT_FALSE(store_->policy());
  EXPECT_TRUE(store_->policy_map().empty());

#if BUILDFLAG(IS_ANDROID)
  EXPECT_CALL(observer_, OnStoreLoaded(_)).Times(1);
#else
  EXPECT_CALL(observer_, OnStoreLoaded(_)).Times(0);
#endif
  EXPECT_CALL(observer_, OnStoreError(_)).Times(0);

  store_->LoadImmediately();

  EXPECT_FALSE(store_->policy());
  EXPECT_TRUE(store_->policy_map().empty());

  ::testing::Mock::VerifyAndClearExpectations(&observer_);
}

TEST_F(MachineLevelUserCloudPolicyStoreTest, LoadWithNoFile) {
  EXPECT_FALSE(store_->policy());
  EXPECT_TRUE(store_->policy_map().empty());

  EXPECT_CALL(observer_, OnStoreLoaded(store_.get()));
  store_->Load();
  base::RunLoop().RunUntilIdle();

  EXPECT_FALSE(store_->policy());
  EXPECT_TRUE(store_->policy_map().empty());

  ::testing::Mock::VerifyAndClearExpectations(&observer_);
}

TEST_F(MachineLevelUserCloudPolicyStoreTest, StorePolicy) {
  EXPECT_FALSE(store_->policy());
  EXPECT_TRUE(store_->policy_map().empty());
  const base::FilePath policy_path = tmp_policy_dir_.GetPath().Append(
      FILE_PATH_LITERAL("Machine Level User Cloud Policy"));
  const base::FilePath signing_key_path = tmp_policy_dir_.GetPath().Append(
      FILE_PATH_LITERAL("Machine Level User Cloud Policy Signing Key"));
  EXPECT_FALSE(base::PathExists(policy_path));
  EXPECT_FALSE(base::PathExists(signing_key_path));

  EXPECT_CALL(observer_, OnStoreLoaded(store_.get()));

  store_->Store(policy_.policy());
  base::RunLoop().RunUntilIdle();

  ASSERT_TRUE(store_->policy());
  enterprise_management::PolicyData expected_policy_data =
      policy_.policy_data();
  expected_policy_data.clear_policy_value();
  EXPECT_EQ(expected_policy_data.SerializeAsString(),
            store_->policy()->SerializeAsString());
  EXPECT_FALSE(store_->policy()->has_policy_value());
  EXPECT_EQ(CloudPolicyStore::STATUS_OK, store_->status());
  EXPECT_TRUE(base::PathExists(policy_path));
  EXPECT_TRUE(base::PathExists(signing_key_path));

  ::testing::Mock::VerifyAndClearExpectations(&observer_);
}

TEST_F(MachineLevelUserCloudPolicyStoreTest, StoreThenLoadPolicy) {
  base::HistogramTester histogram_tester;
  EXPECT_CALL(observer_, OnStoreLoaded(store_.get()));
  store_->Store(policy_.policy());
  base::RunLoop().RunUntilIdle();

  ::testing::Mock::VerifyAndClearExpectations(&observer_);

  std::unique_ptr<MachineLevelUserCloudPolicyStore> loader = CreateStore();
  EXPECT_CALL(observer_, OnStoreLoaded(loader.get()));
  loader->Load();
  base::RunLoop().RunUntilIdle();

  SetExpectedPolicyMap(POLICY_SOURCE_CLOUD);
  ASSERT_TRUE(loader->policy());
  enterprise_management::PolicyData expected_policy_data =
      policy_.policy_data();
  expected_policy_data.clear_policy_value();
  EXPECT_EQ(expected_policy_data.SerializeAsString(),
            loader->policy()->SerializeAsString());
  EXPECT_FALSE(loader->policy()->has_policy_value());
  EXPECT_TRUE(expected_policy_map_.Equals(loader->policy_map()));
  EXPECT_EQ(CloudPolicyStore::STATUS_OK, loader->status());
  loader->RemoveObserver(&observer_);

  histogram_tester.ExpectTotalCount(
      "Enterprise.CloudPolicy.LocalCacheSize.Machine", 1);
  histogram_tester.ExpectTotalCount(
      "Enterprise.CloudPolicy.LocalCacheSize.User", 0);

  ::testing::Mock::VerifyAndClearExpectations(&observer_);
}

TEST_F(MachineLevelUserCloudPolicyStoreTest, LoadPolicyExceedingTwoMegabytes) {
  // Machine level caches use the 20 MiB limit even when
  // kUserPolicyCacheSizeLimit, which only applies to user caches, is disabled.
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kUserPolicyCacheSizeLimit);

  policy_.payload().mutable_urlblocklist()->mutable_value()->add_entries(
      std::string(3 * 1024 * 1024, 'a'));
  policy_.Build();
  ASSERT_GT(policy_.GetBlob().size(), 2u * 1024u * 1024u);
  StoreDefaultPolicy(policy_.policy());

  std::unique_ptr<MachineLevelUserCloudPolicyStore> loader = CreateStore();
  EXPECT_CALL(observer_, OnStoreLoaded(loader.get()));
  loader->LoadImmediately();

  EXPECT_EQ(CloudPolicyStore::STATUS_OK, loader->status());
  EXPECT_TRUE(loader->policy());
  loader->RemoveObserver(&observer_);

  ::testing::Mock::VerifyAndClearExpectations(&observer_);
}

TEST_F(MachineLevelUserCloudPolicyStoreTest,
       LoadPolicyExceedingTwentyMegabytes) {
  policy_.payload().mutable_urlblocklist()->mutable_value()->add_entries(
      std::string(21 * 1024 * 1024, 'a'));
  policy_.Build();
  ASSERT_GT(policy_.GetBlob().size(), 20u * 1024u * 1024u);
  StoreDefaultPolicy(policy_.policy());

  std::unique_ptr<MachineLevelUserCloudPolicyStore> loader = CreateStore();
  EXPECT_CALL(observer_, OnStoreError(loader.get()));
  loader->LoadImmediately();

  EXPECT_EQ(CloudPolicyStore::STATUS_LOAD_ERROR, loader->status());
  EXPECT_FALSE(loader->policy());
  loader->RemoveObserver(&observer_);

  ::testing::Mock::VerifyAndClearExpectations(&observer_);
}

TEST_F(MachineLevelUserCloudPolicyStoreTest,
       LoadExternalCachedPoliciesMetrics) {
  base::HistogramTester histogram_tester;
  policy_.policy_data().set_timestamp(2000);
  policy_.Build();
  WritePolicyToUpdaterPath(policy_.policy());

  MachineLevelUserCloudPolicyStore::LoadExternalCachedPolicies(
      updater_policy_cache_path(), updater_policy_info_path());

  histogram_tester.ExpectTotalCount(
      "Enterprise.CloudPolicy.LocalCacheSize.Machine", 1);
  histogram_tester.ExpectTotalCount(
      "Enterprise.CloudPolicy.LocalCacheSize.User", 0);
}

TEST_F(MachineLevelUserCloudPolicyStoreTest, LoadOlderExternalPolicies) {
  // Create a fake updater policy file.
  policy_.policy_data().set_timestamp(1000);
  policy_.payload().mutable_searchsuggestenabled()->set_value(true);
  policy_.Build();
  StorePolicyInUpdaterPath(policy_.policy());

  // Create a policy file made by the browser.
  std::unique_ptr<MachineLevelUserCloudPolicyStore> store = CreateStore();
  EXPECT_CALL(observer_, OnStoreLoaded(store.get()));
  policy_.policy_data().set_timestamp(2000);
  policy_.policy_data().set_public_key_version(kPublicKeyVersion);
  policy_.payload().mutable_searchsuggestenabled()->set_value(false);
  policy_.Build();
  store->Store(policy_.policy());
  base::RunLoop().RunUntilIdle();
  store->RemoveObserver(&observer_);
  ::testing::Mock::VerifyAndClearExpectations(&observer_);

  // Load the policies and expect to have the updater ones.
  std::unique_ptr<MachineLevelUserCloudPolicyStore> loader = CreateStore();
  EXPECT_CALL(observer_, OnStoreLoaded(loader.get()));
  loader->Load();
  base::RunLoop().RunUntilIdle();

  SetExpectedPolicyMap(POLICY_SOURCE_CLOUD);
  ASSERT_TRUE(loader->policy());
  EXPECT_TRUE(expected_policy_map_.Equals(loader->policy_map()));
  EXPECT_EQ(CloudPolicyStore::STATUS_OK, loader->status());
  loader->RemoveObserver(&observer_);

  // Always keep the key when using the browser policy cache.
  EXPECT_TRUE(loader->policy()->has_public_key_version());
  EXPECT_EQ(kPublicKeyVersion, loader->policy()->public_key_version());

  ::testing::Mock::VerifyAndClearExpectations(&observer_);
}

TEST_F(MachineLevelUserCloudPolicyStoreTest, LoadRecentExternalPolicies) {
  // Create a fake updater policy file.
  policy_.policy_data().set_timestamp(2000);
  policy_.payload().mutable_searchsuggestenabled()->set_value(true);
  policy_.policy_data().set_public_key_version(kPublicKeyVersion);
  policy_.Build();
  StorePolicyInUpdaterPath(policy_.policy());

  // Create a policy file made by the browser.
  std::unique_ptr<MachineLevelUserCloudPolicyStore> store = CreateStore();
  EXPECT_CALL(observer_, OnStoreLoaded(store.get()));
  policy_.policy_data().set_timestamp(1000);
  policy_.payload().mutable_searchsuggestenabled()->set_value(false);
  policy_.policy_data().set_public_key_version(kPublicKeyVersion);
  policy_.Build();
  store->Store(policy_.policy());
  base::RunLoop().RunUntilIdle();
  store->RemoveObserver(&observer_);
  ::testing::Mock::VerifyAndClearExpectations(&observer_);

  // Load the policies and expect to have the updater ones.
  std::unique_ptr<MachineLevelUserCloudPolicyStore> loader = CreateStore();
  EXPECT_CALL(observer_, OnStoreLoaded(loader.get()));
  loader->Load();
  base::RunLoop().RunUntilIdle();

  PolicyMap expected_updater_policy_map;
  expected_updater_policy_map.Set(
      "SearchSuggestEnabled", POLICY_LEVEL_MANDATORY, POLICY_SCOPE_MACHINE,
      POLICY_SOURCE_CLOUD, base::Value(true), nullptr);

  ASSERT_TRUE(loader->policy());
  EXPECT_TRUE(expected_updater_policy_map.Equals(loader->policy_map()));
  EXPECT_EQ(CloudPolicyStore::STATUS_OK, loader->status());
  loader->RemoveObserver(&observer_);

  // Using updater's key with policy data. However, we won't refresh the
  // key as they are same.
  EXPECT_TRUE(loader->policy()->has_public_key_version());
  EXPECT_EQ(kPublicKeyVersion, loader->policy()->public_key_version());

  ::testing::Mock::VerifyAndClearExpectations(&observer_);
}

TEST_F(MachineLevelUserCloudPolicyStoreTest,
       LoadExternalPoliciesAndRefreshKey) {
  // Create a fake updater policy file.
  policy_.policy_data().set_timestamp(2000);
  policy_.payload().mutable_searchsuggestenabled()->set_value(true);
  policy_.policy_data().set_public_key_version(kPublicKeyVersion);
  policy_.SetDefaultNewSigningKey();
  policy_.Build();
  StorePolicyInUpdaterPath(policy_.policy());

  // Create a policy file made by the browser.
  std::unique_ptr<MachineLevelUserCloudPolicyStore> store = CreateStore();
  EXPECT_CALL(observer_, OnStoreLoaded(store.get()));
  policy_.policy_data().set_timestamp(1000);
  policy_.payload().mutable_searchsuggestenabled()->set_value(false);
  policy_.policy_data().set_public_key_version(kPublicKeyVersion);
  policy_.SetDefaultInitialSigningKey();
  policy_.Build();
  store->Store(policy_.policy());
  base::RunLoop().RunUntilIdle();
  store->RemoveObserver(&observer_);
  ::testing::Mock::VerifyAndClearExpectations(&observer_);

  // Load the policies and expect to have the updater ones.
  std::unique_ptr<MachineLevelUserCloudPolicyStore> loader = CreateStore();
  EXPECT_CALL(observer_, OnStoreLoaded(loader.get()));
  loader->Load();
  base::RunLoop().RunUntilIdle();

  PolicyMap expected_updater_policy_map;
  expected_updater_policy_map.Set(
      "SearchSuggestEnabled", POLICY_LEVEL_MANDATORY, POLICY_SCOPE_MACHINE,
      POLICY_SOURCE_CLOUD, base::Value(true), nullptr);

  ASSERT_TRUE(loader->policy());
  EXPECT_TRUE(expected_updater_policy_map.Equals(loader->policy_map()));
  EXPECT_EQ(CloudPolicyStore::STATUS_OK, loader->status());
  loader->RemoveObserver(&observer_);

  // Using updater's key with policy data and requires a refresh.
  EXPECT_FALSE(loader->policy()->has_public_key_version());

  ::testing::Mock::VerifyAndClearExpectations(&observer_);
}

TEST_F(MachineLevelUserCloudPolicyStoreTest, LoadOnlyExternalPolicies) {
  // Create a fake updater policy file.
  policy_.policy_data().set_timestamp(2000);
  policy_.policy_data().set_public_key_version(kPublicKeyVersion);
  policy_.payload().mutable_searchsuggestenabled()->set_value(true);
  policy_.Build();
  StorePolicyInUpdaterPath(policy_.policy());

  // Load the policies and expect to have the updater ones.
  std::unique_ptr<MachineLevelUserCloudPolicyStore> loader = CreateStore();
  EXPECT_CALL(observer_, OnStoreLoaded(loader.get()));
  loader->Load();
  base::RunLoop().RunUntilIdle();

  PolicyMap expected_updater_policy_map;
  expected_updater_policy_map.Set(
      "SearchSuggestEnabled", POLICY_LEVEL_MANDATORY, POLICY_SCOPE_MACHINE,
      POLICY_SOURCE_CLOUD, base::Value(true), nullptr);

  ASSERT_TRUE(loader->policy());
  EXPECT_TRUE(expected_updater_policy_map.Equals(loader->policy_map()));
  EXPECT_EQ(CloudPolicyStore::STATUS_OK, loader->status());

  // Always requires the key refresh when browser policy cache is not available.
  EXPECT_FALSE(loader->policy()->has_public_key_version());

  ::testing::Mock::VerifyAndClearExpectations(&observer_);
  loader->RemoveObserver(&observer_);
}

TEST_F(MachineLevelUserCloudPolicyStoreTest,
       StoreAndLoadWithInvalidTokenPolicy) {
  EXPECT_CALL(observer_, OnStoreLoaded(store_.get()));
  store_->Store(policy_.policy());
  base::RunLoop().RunUntilIdle();

  ::testing::Mock::VerifyAndClearExpectations(&observer_);

  std::unique_ptr<MachineLevelUserCloudPolicyStore> loader = CreateStore();
  loader->SetupRegistration(DMToken::CreateValidToken("bad_token"),
                            "invalid_client_id");
  EXPECT_CALL(observer_, OnStoreError(loader.get()));
  loader->Load();
  base::RunLoop().RunUntilIdle();

  EXPECT_FALSE(loader->policy());
  EXPECT_TRUE(loader->policy_map().empty());
  EXPECT_EQ(CloudPolicyStore::STATUS_VALIDATION_ERROR, loader->status());
  loader->RemoveObserver(&observer_);

  ::testing::Mock::VerifyAndClearExpectations(&observer_);
}

TEST_F(MachineLevelUserCloudPolicyStoreTest, KeyRotation) {
  EXPECT_FALSE(policy_.policy().has_new_public_key_signature());
  std::string original_policy_key = policy_.policy().new_public_key();

  // Store the original key
  EXPECT_CALL(observer_, OnStoreLoaded(store_.get()));

  store_->Store(policy_.policy());
  base::RunLoop().RunUntilIdle();

  ASSERT_TRUE(store_->policy());
  EXPECT_EQ(original_policy_key, store_->policy_signature_public_key());

  ::testing::Mock::VerifyAndClearExpectations(&observer_);

  // Store the new key.
  policy_.SetDefaultSigningKey();
  policy_.SetDefaultNewSigningKey();
  policy_.Build();
  EXPECT_TRUE(policy_.policy().has_new_public_key_signature());
  EXPECT_NE(original_policy_key, policy_.policy().new_public_key());

  EXPECT_CALL(observer_, OnStoreLoaded(store_.get()));

  store_->Store(policy_.policy());
  base::RunLoop().RunUntilIdle();

  EXPECT_EQ(policy_.policy().new_public_key(),
            store_->policy_signature_public_key());

  ::testing::Mock::VerifyAndClearExpectations(&observer_);
}

TEST_F(MachineLevelUserCloudPolicyStoreTest,
       FallbackToDefaultWhenRecentExternalPolicyHasInvalidSignature) {
  // Store a valid older policy in the default browser cache path.
  policy_.policy_data().set_timestamp(1000);
  policy_.payload().mutable_searchsuggestenabled()->set_value(false);
  policy_.policy_data().set_public_key_version(kPublicKeyVersion);
  policy_.Build();
  StoreDefaultPolicy(policy_.policy());

  // Write a newer external policy with a corrupted signature.
  policy_.policy_data().set_timestamp(2000);
  policy_.payload().mutable_searchsuggestenabled()->set_value(true);
  policy_.Build();
  policy_.policy().set_policy_data_signature("corrupted_signature");
  WritePolicyToUpdaterPath(policy_.policy());

  // Load policies and expect the store to fall back to the valid default cache.
  std::unique_ptr<MachineLevelUserCloudPolicyStore> loader = CreateStore();
  base::RunLoop run_loop;
  EXPECT_CALL(observer_, OnStoreLoaded(loader.get()))
      .WillOnce(base::test::RunOnceClosure(run_loop.QuitClosure()));
  EXPECT_CALL(observer_, OnStoreError(_)).Times(0);
  loader->Load();
  run_loop.Run();

  SetExpectedPolicyMap(POLICY_SOURCE_CLOUD);
  ASSERT_TRUE(loader->policy());
  EXPECT_TRUE(expected_policy_map_.Equals(loader->policy_map()));
  EXPECT_EQ(1000, loader->policy()->timestamp());
  EXPECT_EQ(CloudPolicyStore::STATUS_OK, loader->status());
  EXPECT_TRUE(loader->policy()->has_public_key_version());
  EXPECT_EQ(kPublicKeyVersion, loader->policy()->public_key_version());
  loader->RemoveObserver(&observer_);

  ::testing::Mock::VerifyAndClearExpectations(&observer_);
}

TEST_F(MachineLevelUserCloudPolicyStoreTest,
       FallbackToDefaultWhenRecentExternalPolicyHasMismatchedDMToken) {
  // Store a valid older policy in the default browser cache path.
  policy_.policy_data().set_timestamp(1000);
  policy_.payload().mutable_searchsuggestenabled()->set_value(false);
  policy_.policy_data().set_public_key_version(kPublicKeyVersion);
  policy_.Build();
  StoreDefaultPolicy(policy_.policy());

  // Write a newer external policy signed for a different DM token.
  policy_.policy_data().set_timestamp(2000);
  policy_.policy_data().set_request_token("stale_external_dm_token");
  policy_.payload().mutable_searchsuggestenabled()->set_value(true);
  policy_.Build();
  WritePolicyToUpdaterPath(policy_.policy());

  // Verify immediate load also falls back to the valid default cache.
  std::unique_ptr<MachineLevelUserCloudPolicyStore> loader = CreateStore();
  EXPECT_CALL(observer_, OnStoreLoaded(loader.get()));
  EXPECT_CALL(observer_, OnStoreError(_)).Times(0);
  loader->LoadImmediately();

  SetExpectedPolicyMap(POLICY_SOURCE_CLOUD);
  ASSERT_TRUE(loader->policy());
  EXPECT_TRUE(expected_policy_map_.Equals(loader->policy_map()));
  EXPECT_EQ(1000, loader->policy()->timestamp());
  EXPECT_EQ(CloudPolicyStore::STATUS_OK, loader->status());
  loader->RemoveObserver(&observer_);

  ::testing::Mock::VerifyAndClearExpectations(&observer_);
}

TEST_F(MachineLevelUserCloudPolicyStoreTest,
       FallbackToExternalWhenRecentDefaultPolicyHasMismatchedDMToken) {
  // Write a valid older external policy for the renewed DM token.
  policy_.policy_data().set_timestamp(1000);
  policy_.policy_data().set_request_token("renewed_dm_token");
  policy_.payload().mutable_searchsuggestenabled()->set_value(true);
  policy_.policy_data().set_public_key_version(kPublicKeyVersion);
  policy_.Build();
  WritePolicyToUpdaterPath(policy_.policy());

  // Store a newer default policy in the browser cache for the old DM token.
  policy_.policy_data().set_timestamp(2000);
  policy_.policy_data().set_request_token(PolicyBuilder::kFakeToken);
  policy_.payload().mutable_searchsuggestenabled()->set_value(false);
  policy_.policy_data().set_public_key_version(kPublicKeyVersion);
  policy_.Build();
  StoreDefaultPolicy(policy_.policy());

  // Configure loader with the renewed DM token so the newer default policy
  // fails validation and falls back to the older valid external policy.
  std::unique_ptr<MachineLevelUserCloudPolicyStore> loader = CreateStore();
  loader->SetupRegistration(DMToken::CreateValidToken("renewed_dm_token"),
                            PolicyBuilder::kFakeDeviceId);
  base::RunLoop run_loop;
  EXPECT_CALL(observer_, OnStoreLoaded(loader.get()))
      .WillOnce(base::test::RunOnceClosure(run_loop.QuitClosure()));
  EXPECT_CALL(observer_, OnStoreError(_)).Times(0);
  loader->Load();
  run_loop.Run();

  PolicyMap expected_updater_policy_map;
  expected_updater_policy_map.Set(
      "SearchSuggestEnabled", POLICY_LEVEL_MANDATORY, POLICY_SCOPE_MACHINE,
      POLICY_SOURCE_CLOUD, base::Value(true), nullptr);

  ASSERT_TRUE(loader->policy());
  EXPECT_TRUE(expected_updater_policy_map.Equals(loader->policy_map()));
  EXPECT_EQ(1000, loader->policy()->timestamp());
  EXPECT_EQ(CloudPolicyStore::STATUS_OK, loader->status());
  loader->RemoveObserver(&observer_);

  ::testing::Mock::VerifyAndClearExpectations(&observer_);
}

TEST_F(MachineLevelUserCloudPolicyStoreTest,
       LoadFailsWhenBothExternalAndDefaultPoliciesFailValidation) {
  // Write a newer external policy.
  policy_.policy_data().set_timestamp(2000);
  policy_.payload().mutable_searchsuggestenabled()->set_value(true);
  policy_.Build();
  WritePolicyToUpdaterPath(policy_.policy());

  // Store an older default policy.
  policy_.policy_data().set_timestamp(1000);
  policy_.payload().mutable_searchsuggestenabled()->set_value(false);
  policy_.Build();
  StoreDefaultPolicy(policy_.policy());

  // Configure loader with a DM token that invalidates both caches.
  std::unique_ptr<MachineLevelUserCloudPolicyStore> loader = CreateStore();
  loader->SetupRegistration(DMToken::CreateValidToken("bad_token"),
                            "invalid_client_id");
  base::RunLoop run_loop;
  EXPECT_CALL(observer_, OnStoreError(loader.get()))
      .WillOnce(base::test::RunOnceClosure(run_loop.QuitClosure()));
  EXPECT_CALL(observer_, OnStoreLoaded(_)).Times(0);
  loader->Load();
  run_loop.Run();

  EXPECT_FALSE(loader->policy());
  EXPECT_TRUE(loader->policy_map().empty());
  EXPECT_EQ(CloudPolicyStore::STATUS_VALIDATION_ERROR, loader->status());
  loader->RemoveObserver(&observer_);

  ::testing::Mock::VerifyAndClearExpectations(&observer_);
}

}  // namespace policy
