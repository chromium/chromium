// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browsing_data/chrome_browsing_data_model_delegate.h"

#include <variant>
#include <vector>

#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback_helpers.h"
#include "base/scoped_observation.h"
#include "base/test/bind.h"
#include "base/test/test_future.h"
#include "base/threading/thread_restrictions.h"
#include "chrome/browser/browsing_data/chrome_browsing_data_remover_constants.h"
#include "chrome/browser/media/webrtc/media_device_salt_service_factory.h"
#include "chrome/browser/private_verification_tokens/private_verification_tokens_service.h"
#include "chrome/browser/private_verification_tokens/private_verification_tokens_service_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/webid/federated_identity_permission_context.h"
#include "chrome/browser/webid/federated_identity_permission_context_factory.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/media_device_salt/media_device_salt_service.h"
#include "components/prefs/pref_service.h"
#include "components/private_verification_tokens/common/private_verification_tokens_database.h"
#include "components/private_verification_tokens/common/private_verification_tokens_token.h"
#include "components/supervised_user/core/browser/supervised_user_test_environment.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "content/public/browser/browsing_data_remover.h"
#include "content/public/test/browser_task_environment.h"
#include "net/base/features.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/web_applications/web_app_command_manager.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#else
#include "base/json/values_util.h"
#include "base/time/time.h"
#include "base/unguessable_token.h"
#include "base/values.h"
#include "components/cdm/browser/media_drm_storage_impl.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "content/public/browser/storage_partition_config.h"
#include "net/base/schemeful_site.h"
#endif

using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::UnorderedElementsAre;

namespace {

blink::StorageKey StorageKey1() {
  return blink::StorageKey::CreateFromStringForTesting("https://example.com");
}

blink::StorageKey StorageKey2() {
  return blink::StorageKey::CreateFromStringForTesting("https://example2.com");
}

}  // namespace

class ChromeBrowsingDataModelDelegateTest : public testing::Test {
 public:
  ChromeBrowsingDataModelDelegateTest() {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/
        {net::features::kEnablePrivateVerificationTokens},
        /*disabled_features=*/{});
  }

  ChromeBrowsingDataModelDelegateTest(
      const ChromeBrowsingDataModelDelegateTest&) = delete;
  ChromeBrowsingDataModelDelegateTest& operator=(
      const ChromeBrowsingDataModelDelegateTest&) = delete;

  ~ChromeBrowsingDataModelDelegateTest() override = default;

  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    profile_manager_ = std::make_unique<TestingProfileManager>(
        TestingBrowserProcess::GetGlobal());
    ASSERT_TRUE(profile_manager_->SetUp(temp_dir_.GetPath()));
    profile_ = profile_manager_->CreateTestingProfile(
        "test_profile", IdentityTestEnvironmentProfileAdaptor::
                            GetIdentityTestEnvironmentFactories());

    delegate_ = ChromeBrowsingDataModelDelegate::CreateForProfile(profile_);

#if !BUILDFLAG(IS_ANDROID)
    if (auto* web_app_provider =
            web_app::WebAppProvider::GetForWebApps(profile_.get())) {
      web_app_provider->command_manager().Start();
    }
#endif

    media_device_salt_service_ =
        MediaDeviceSaltServiceFactory::GetInstance()->GetForBrowserContext(
            profile_.get());
    // Get salts for test keys, so that they are stored in the service.
    base::test::TestFuture<const std::string&> future;
    media_device_salt_service()->GetSalt(StorageKey1(), future.GetCallback());
    ASSERT_TRUE(future.Wait());
    future.Clear();
    media_device_salt_service()->GetSalt(StorageKey2(), future.GetCallback());
    ASSERT_TRUE(future.Wait());

    base::test::TestFuture<std::vector<blink::StorageKey>> all_keys_future;
    media_device_salt_service()->GetAllStorageKeys(
        all_keys_future.GetCallback());
    ASSERT_THAT(all_keys_future.Get(),
                UnorderedElementsAre(StorageKey1(), StorageKey2()));

    federated_identity_permission_context_ =
        FederatedIdentityPermissionContextFactory::GetForProfile(
            profile_.get());
  }

  TestingProfile* profile() { return profile_.get(); }

  ChromeBrowsingDataModelDelegate* delegate() { return delegate_.get(); }

  media_device_salt::MediaDeviceSaltService* media_device_salt_service() {
    return media_device_salt_service_;
  }

  FederatedIdentityPermissionContext* federated_identity_permission_context() {
    return federated_identity_permission_context_;
  }

 protected:
  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::test::ScopedFeatureList feature_list_;
  base::ScopedTempDir temp_dir_;
  std::unique_ptr<TestingProfileManager> profile_manager_;
  raw_ptr<TestingProfile> profile_;  // Owned by `profile_manager_`.
  std::unique_ptr<ChromeBrowsingDataModelDelegate> delegate_;
  raw_ptr<media_device_salt::MediaDeviceSaltService> media_device_salt_service_;
  raw_ptr<FederatedIdentityPermissionContext>
      federated_identity_permission_context_;

  void PrepopulatePVTDatabase(
      const std::vector<
          private_verification_tokens::PrivateVerificationTokensToken>&
          tokens) {
    base::FilePath db_path = profile()->GetPath().Append(
        FILE_PATH_LITERAL("PrivateVerificationTokens"));
    base::ScopedAllowBlockingForTesting allow_blocking;
    std::unique_ptr<
        private_verification_tokens::PrivateVerificationTokensDatabase>
        database = private_verification_tokens::
            PrivateVerificationTokensDatabase::Create(db_path);
    ASSERT_TRUE(database);
    database->StoreTokens(tokens);
  }
};

TEST_F(ChromeBrowsingDataModelDelegateTest, RemoveDataKeyForMediaDeviceSalts) {
  base::test::TestFuture<void> done_future;
  delegate()->RemoveDataKey(
      StorageKey1(),
      {static_cast<BrowsingDataModel::StorageType>(
          ChromeBrowsingDataModelDelegate::StorageType::kMediaDeviceSalt)},
      done_future.GetCallback());
  ASSERT_TRUE(done_future.Wait());

  base::test::TestFuture<std::vector<blink::StorageKey>> all_keys_future;
  media_device_salt_service()->GetAllStorageKeys(all_keys_future.GetCallback());
  EXPECT_THAT(all_keys_future.Get(), ElementsAre(StorageKey2()));
}

TEST_F(ChromeBrowsingDataModelDelegateTest, GetAllDataKeysAndGetDataOwner) {
  base::test::TestFuture<
      std::vector<ChromeBrowsingDataModelDelegate::DelegateEntry>>
      future;
  delegate()->GetAllDataKeys(future.GetCallback());
  auto delegate_entries = future.Get();

  std::vector<blink::StorageKey> expected_keys = {StorageKey1(), StorageKey2()};
  for (const auto& entry : delegate_entries) {
    const blink::StorageKey* storage_key =
        std::get_if<blink::StorageKey>(&entry.data_key);
    ASSERT_TRUE(storage_key);
    EXPECT_THAT(expected_keys, Contains(*storage_key));
    std::erase(expected_keys, *storage_key);

    EXPECT_GT(entry.storage_size, 0u);

    EXPECT_EQ(static_cast<ChromeBrowsingDataModelDelegate::StorageType>(
                  entry.storage_type),
              ChromeBrowsingDataModelDelegate::StorageType::kMediaDeviceSalt);

    std::optional<BrowsingDataModel::DataOwner> owner =
        delegate()->GetDataOwner(
            entry.data_key, static_cast<BrowsingDataModel::StorageType>(
                                ChromeBrowsingDataModelDelegate::StorageType::
                                    kMediaDeviceSalt));
    ASSERT_TRUE(owner.has_value());

    const std::string* str_owner = std::get_if<std::string>(&*owner);
    ASSERT_TRUE(str_owner);
    EXPECT_EQ(*str_owner, storage_key->origin().host());
  }
  EXPECT_TRUE(expected_keys.empty());
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ChromeBrowsingDataModelDelegateTest, RemoveIsolatedWebAppData) {
  auto testOrigin = url::Origin::Create(
      GURL("isolated-app://"
           "aerugqztij5biqquuk3mfwpsaibuegaqcitgfchwuosuofdjabzqaaic/"));
  std::unique_ptr<ChromeBrowsingDataModelDelegate> delegate =
      ChromeBrowsingDataModelDelegate::CreateForProfile(profile());
  ASSERT_TRUE(delegate);

  content::BrowsingDataRemover* remover = profile()->GetBrowsingDataRemover();
  ASSERT_EQ(~0ULL, remover->GetLastUsedRemovalMaskForTesting());

  base::RunLoop run_loop;
  delegate->RemoveDataKey(
      testOrigin,
      {static_cast<BrowsingDataModel::StorageType>(
          ChromeBrowsingDataModelDelegate::StorageType::kIsolatedWebApp)},
      run_loop.QuitClosure());
  run_loop.Run();

  EXPECT_EQ((chrome_browsing_data_remover::DATA_TYPE_SITE_DATA |
             content::BrowsingDataRemover::DATA_TYPE_CACHE) &
                ~content::BrowsingDataRemover::DATA_TYPE_COOKIES,
            remover->GetLastUsedRemovalMaskForTesting());
}
#else
namespace {

// Stores a MediaDrm origin ID for `key` in the format used by
// `cdm::MediaDrmStorageImpl`.
void AddMediaDrmOriginId(PrefService* prefs, const blink::StorageKey& key) {
  ScopedDictPrefUpdate update(prefs, cdm::prefs::kMediaDrmStorage);
  update->Set(
      key.origin().Serialize(),
      base::DictValue()
          .Set("origin_id",
               base::UnguessableTokenToValue(base::UnguessableToken::Create()))
          .Set("creation_time", base::Time::Now().InSecondsFSinceUnixEpoch())
          .Set("sessions", base::DictValue()));
}

bool HasMediaDrmOriginId(PrefService* prefs, const blink::StorageKey& key) {
  return prefs->GetDict(cdm::prefs::kMediaDrmStorage)
      .contains(key.origin().Serialize());
}

std::vector<BrowsingDataModel::DataKey> GetCdmStorageKeys(
    ChromeBrowsingDataModelDelegate* delegate) {
  base::test::TestFuture<
      std::vector<ChromeBrowsingDataModelDelegate::DelegateEntry>>
      future;
  delegate->GetAllDataKeys(future.GetCallback());
  std::vector<BrowsingDataModel::DataKey> keys;
  for (const auto& entry : future.Get()) {
    if (entry.storage_type == BrowsingDataModel::StorageType::kCdmStorage) {
      EXPECT_GT(entry.storage_size, 0u);
      keys.push_back(entry.data_key);
    }
  }
  return keys;
}

void RemoveCdmStorageKey(ChromeBrowsingDataModelDelegate* delegate,
                         const blink::StorageKey& key) {
  base::test::TestFuture<void> done;
  delegate->RemoveDataKey(key, {BrowsingDataModel::StorageType::kCdmStorage},
                          done.GetCallback());
  EXPECT_TRUE(done.Wait());
}

}  // namespace

TEST_F(ChromeBrowsingDataModelDelegateTest, GetAllDataKeysForMediaDrm) {
  AddMediaDrmOriginId(profile()->GetPrefs(), StorageKey1());
  EXPECT_THAT(GetCdmStorageKeys(delegate()),
              ElementsAre(BrowsingDataModel::DataKey(StorageKey1())));
}

TEST_F(ChromeBrowsingDataModelDelegateTest, RemoveDataKeyForMediaDrm) {
  PrefService* prefs = profile()->GetPrefs();
  AddMediaDrmOriginId(prefs, StorageKey1());
  AddMediaDrmOriginId(prefs, StorageKey2());

  // Third-party storage keys must not clear first-party MediaDrm origin IDs.
  blink::StorageKey third_party_key = blink::StorageKey::Create(
      StorageKey1().origin(), net::SchemefulSite(StorageKey2().origin()),
      blink::mojom::AncestorChainBit::kCrossSite);
  RemoveCdmStorageKey(delegate(), third_party_key);
  EXPECT_TRUE(HasMediaDrmOriginId(prefs, StorageKey1()));

  RemoveCdmStorageKey(delegate(), StorageKey1());
  EXPECT_FALSE(HasMediaDrmOriginId(prefs, StorageKey1()));
  EXPECT_TRUE(HasMediaDrmOriginId(prefs, StorageKey2()));
}

TEST_F(ChromeBrowsingDataModelDelegateTest, OffTheRecordIgnoresMediaDrm) {
  PrefService* regular_prefs = profile()->GetPrefs();
  AddMediaDrmOriginId(regular_prefs, StorageKey1());

  Profile* otr_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  auto otr_delegate =
      ChromeBrowsingDataModelDelegate::CreateForProfile(otr_profile);
  EXPECT_TRUE(GetCdmStorageKeys(otr_delegate.get()).empty());
  RemoveCdmStorageKey(otr_delegate.get(), StorageKey1());
  EXPECT_TRUE(HasMediaDrmOriginId(regular_prefs, StorageKey1()));
}

TEST_F(ChromeBrowsingDataModelDelegateTest,
       NonDefaultStoragePartitionIgnoresMediaDrm) {
  PrefService* prefs = profile()->GetPrefs();
  AddMediaDrmOriginId(prefs, StorageKey1());

  content::StoragePartition* non_default_partition =
      profile()->GetStoragePartition(content::StoragePartitionConfig::Create(
          profile(), "test_domain", "test_name", /*in_memory=*/false));
  auto non_default_delegate =
      ChromeBrowsingDataModelDelegate::CreateForStoragePartition(
          profile(), non_default_partition);
  EXPECT_TRUE(GetCdmStorageKeys(non_default_delegate.get()).empty());
  RemoveCdmStorageKey(non_default_delegate.get(), StorageKey1());
  EXPECT_TRUE(HasMediaDrmOriginId(prefs, StorageKey1()));
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(ChromeBrowsingDataModelDelegateTest, CookieDeletionFilterChildUser) {
  supervised_user::SupervisedUserTestEnvironment::EnableSupervisedAccount(
      IdentityManagerFactory::GetForProfile(profile_.get()));

  EXPECT_FALSE(
      delegate()->IsCookieDeletionDisabled(GURL("https://google.com")));
  EXPECT_FALSE(
      delegate()->IsCookieDeletionDisabled(GURL("https://example.com")));
  EXPECT_TRUE(delegate()->IsCookieDeletionDisabled(GURL("http://youtube.com")));
  EXPECT_TRUE(
      delegate()->IsCookieDeletionDisabled(GURL("https://youtube.com")));
}

TEST_F(ChromeBrowsingDataModelDelegateTest, CookieDeletionFilterNormalUser) {
  supervised_user::SupervisedUserTestEnvironment::EnableRegularAccount(
      IdentityManagerFactory::GetForProfile(profile_.get()));

  EXPECT_FALSE(
      delegate()->IsCookieDeletionDisabled(GURL("https://google.com")));
  EXPECT_FALSE(
      delegate()->IsCookieDeletionDisabled(GURL("https://example.com")));
  EXPECT_FALSE(
      delegate()->IsCookieDeletionDisabled(GURL("http://youtube.com")));
  EXPECT_FALSE(
      delegate()->IsCookieDeletionDisabled(GURL("https://youtube.com")));
}

TEST_F(ChromeBrowsingDataModelDelegateTest, CookieDeletionFilterIncognitoUser) {
  // Replace the delegate with an incognito profile delegate.
  delegate_ = ChromeBrowsingDataModelDelegate::CreateForProfile(
      profile_->GetOffTheRecordProfile(Profile::OTRProfileID::PrimaryID(),
                                       /*create_if_needed=*/true));
  EXPECT_FALSE(
      delegate()->IsCookieDeletionDisabled(GURL("https://google.com")));
  EXPECT_FALSE(
      delegate()->IsCookieDeletionDisabled(GURL("https://example.com")));
  EXPECT_FALSE(
      delegate()->IsCookieDeletionDisabled(GURL("http://youtube.com")));
  EXPECT_FALSE(
      delegate()->IsCookieDeletionDisabled(GURL("https://youtube.com")));
}

TEST_F(ChromeBrowsingDataModelDelegateTest, CookieDeletionFilterPolicyEnabled) {
  profile_->GetTestingPrefService()->SetManagedPref(
      prefs::kRestrictYouTubeCookiesDeletion, base::Value(true));

  EXPECT_FALSE(
      delegate()->IsCookieDeletionDisabled(GURL("https://google.com")));
  EXPECT_FALSE(
      delegate()->IsCookieDeletionDisabled(GURL("https://example.com")));
  EXPECT_TRUE(delegate()->IsCookieDeletionDisabled(GURL("http://youtube.com")));
  EXPECT_TRUE(
      delegate()->IsCookieDeletionDisabled(GURL("https://youtube.com")));
}

TEST_F(ChromeBrowsingDataModelDelegateTest,
       CookieDeletionFilterPolicyDisabledForChildUser) {
  supervised_user::SupervisedUserTestEnvironment::EnableSupervisedAccount(
      IdentityManagerFactory::GetForProfile(profile_.get()));
  profile_->GetTestingPrefService()->SetManagedPref(
      prefs::kRestrictYouTubeCookiesDeletion, base::Value(false));

  EXPECT_FALSE(
      delegate()->IsCookieDeletionDisabled(GURL("https://google.com")));
  EXPECT_FALSE(
      delegate()->IsCookieDeletionDisabled(GURL("https://example.com")));
  // For a child user, deletion is always disabled, even if the policy is false.
  EXPECT_TRUE(delegate()->IsCookieDeletionDisabled(GURL("http://youtube.com")));
  EXPECT_TRUE(
      delegate()->IsCookieDeletionDisabled(GURL("https://youtube.com")));
}

TEST_F(ChromeBrowsingDataModelDelegateTest, RemoveFederatedIdentityData) {
  const url::Origin kRequester =
      url::Origin::Create(GURL("https://requester.com"));
  const url::Origin kEmbedder =
      url::Origin::Create(GURL("https://embedder.com"));
  const url::Origin kIdentityProvider =
      url::Origin::Create(GURL("https://idp.com"));
  constexpr std::string kAccountId = "accountId";

  FederatedIdentityPermissionContext* context =
      federated_identity_permission_context();
  context->GrantSharingPermission(kRequester, kEmbedder, kIdentityProvider,
                                  kAccountId);
  EXPECT_TRUE(context->GetLastUsedTimestamp(kRequester, kEmbedder,
                                            kIdentityProvider, kAccountId));
  EXPECT_TRUE(context->HasSharingPermission(kRequester));
  EXPECT_FALSE(context->HasSharingPermission(kEmbedder));

  base::RunLoop run_loop;
  delegate_->RemoveDataKey(
      webid::FederatedIdentityDataModel::DataKey(kRequester, kEmbedder,
                                                 kIdentityProvider, kAccountId),
      {static_cast<BrowsingDataModel::StorageType>(
          ChromeBrowsingDataModelDelegate::StorageType::kFederatedIdentity)},
      run_loop.QuitClosure());
  run_loop.Run();

  EXPECT_FALSE(context->GetLastUsedTimestamp(kRequester, kEmbedder,
                                             kIdentityProvider, kAccountId));
  EXPECT_FALSE(context->HasSharingPermission(kRequester));
}

TEST_F(ChromeBrowsingDataModelDelegateTest,
       RemoveDataKeyForPrivateVerificationTokens) {
  const auto expiration = base::Time::Now() + base::Hours(2);
  PrepopulatePVTDatabase({
      private_verification_tokens::PrivateVerificationTokensToken(
          url::Origin::Create(GURL("https://example.com")), {1, 2, 3}, 1,
          expiration, 1),
  });

  // Verify that the service gets initialized and has the token.
  auto* service =
      PrivateVerificationTokensServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(service);

  // Wait for service initialization.
  if (!service->is_initialized()) {
    base::test::TestFuture<void> init_future;
    class InitWaiter : public PrivateVerificationTokensService::Observer {
     public:
      explicit InitWaiter(base::OnceClosure callback)
          : callback_(std::move(callback)) {}
      void OnInitializationComplete() override { std::move(callback_).Run(); }

     private:
      base::OnceClosure callback_;
    };
    InitWaiter waiter(init_future.GetCallback());
    base::ScopedObservation<PrivateVerificationTokensService,
                            PrivateVerificationTokensService::Observer>
        observation(&waiter);
    observation.Observe(service);
    ASSERT_TRUE(init_future.Wait());
  }

  // Now remove the token using the delegate
  base::test::TestFuture<void> done_future;
  delegate()->RemoveDataKey(url::Origin::Create(GURL("https://example.com")),
                            {static_cast<BrowsingDataModel::StorageType>(
                                ChromeBrowsingDataModelDelegate::StorageType::
                                    kPrivateVerificationTokens)},
                            done_future.GetCallback());
  ASSERT_TRUE(done_future.Wait());

  // Verify that the token is gone from the service.
  base::test::TestFuture<std::vector<url::Origin>> keys_future;
  service->GetTokenIssuers(keys_future.GetCallback());
  EXPECT_TRUE(keys_future.Get().empty());
}

TEST_F(ChromeBrowsingDataModelDelegateTest,
       GetAllDataKeysForPrivateVerificationTokens) {
  const auto expiration = base::Time::Now() + base::Hours(2);
  PrepopulatePVTDatabase({
      private_verification_tokens::PrivateVerificationTokensToken(
          url::Origin::Create(GURL("https://example.com")), {1, 2, 3}, 1,
          expiration, 1),
  });

  base::test::TestFuture<
      std::vector<ChromeBrowsingDataModelDelegate::DelegateEntry>>
      future;
  delegate()->GetAllDataKeys(future.GetCallback());
  auto delegate_entries = future.Get();

  bool found_pvt = false;
  for (const auto& entry : delegate_entries) {
    if (static_cast<ChromeBrowsingDataModelDelegate::StorageType>(
            entry.storage_type) ==
        ChromeBrowsingDataModelDelegate::StorageType::
            kPrivateVerificationTokens) {
      found_pvt = true;
      const url::Origin* origin = std::get_if<url::Origin>(&entry.data_key);
      ASSERT_TRUE(origin);
      EXPECT_EQ(origin->host(), "example.com");
      EXPECT_EQ(entry.storage_size, 0u);

      std::optional<BrowsingDataModel::DataOwner> owner =
          delegate()->GetDataOwner(
              entry.data_key, static_cast<BrowsingDataModel::StorageType>(
                                  ChromeBrowsingDataModelDelegate::StorageType::
                                      kPrivateVerificationTokens));
      ASSERT_TRUE(owner.has_value());
      const std::string* str_owner = std::get_if<std::string>(&*owner);
      ASSERT_TRUE(str_owner);
      EXPECT_EQ(*str_owner, "example.com");
    }
  }
  EXPECT_TRUE(found_pvt);
}

TEST_F(ChromeBrowsingDataModelDelegateTest,
       GetAllDataKeysForPrivateVerificationTokensDisabled) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndDisableFeature(
      net::features::kEnablePrivateVerificationTokens);

  const auto expiration = base::Time::Now() + base::Hours(2);
  PrepopulatePVTDatabase({
      private_verification_tokens::PrivateVerificationTokensToken(
          url::Origin::Create(GURL("https://example.com")), {1, 2, 3}, 1,
          expiration, 1),
  });

  base::test::TestFuture<
      std::vector<ChromeBrowsingDataModelDelegate::DelegateEntry>>
      future;
  delegate()->GetAllDataKeys(future.GetCallback());
  auto delegate_entries = future.Get();

  for (const auto& entry : delegate_entries) {
    EXPECT_NE(static_cast<ChromeBrowsingDataModelDelegate::StorageType>(
                  entry.storage_type),
              ChromeBrowsingDataModelDelegate::StorageType::
                  kPrivateVerificationTokens);
  }
}

TEST_F(ChromeBrowsingDataModelDelegateTest,
       RemoveDataKeyForPrivateVerificationTokensDisabled) {
  const auto expiration = base::Time::Now() + base::Hours(2);
  PrepopulatePVTDatabase({
      private_verification_tokens::PrivateVerificationTokensToken(
          url::Origin::Create(GURL("https://example.com")), {1, 2, 3}, 1,
          expiration, 1),
  });

  // Now disable the feature.
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndDisableFeature(
      net::features::kEnablePrivateVerificationTokens);

  // Now try to remove the token using the delegate.
  base::test::TestFuture<void> done_future;
  delegate()->RemoveDataKey(url::Origin::Create(GURL("https://example.com")),
                            {static_cast<BrowsingDataModel::StorageType>(
                                ChromeBrowsingDataModelDelegate::StorageType::
                                    kPrivateVerificationTokens)},
                            done_future.GetCallback());
  ASSERT_TRUE(done_future.Wait());

  // Re-enable the feature to check if the token was deleted or not.
  local_feature_list.Reset();

  // Get the service now that the feature is enabled.
  auto* service =
      PrivateVerificationTokensServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(service);

  // Wait for service initialization.
  if (!service->is_initialized()) {
    base::test::TestFuture<void> init_future;
    class InitWaiter : public PrivateVerificationTokensService::Observer {
     public:
      explicit InitWaiter(base::OnceClosure callback)
          : callback_(std::move(callback)) {}
      void OnInitializationComplete() override { std::move(callback_).Run(); }

     private:
      base::OnceClosure callback_;
    };
    InitWaiter waiter(init_future.GetCallback());
    base::ScopedObservation<PrivateVerificationTokensService,
                            PrivateVerificationTokensService::Observer>
        observation(&waiter);
    observation.Observe(service);
    ASSERT_TRUE(init_future.Wait());
  }

  // Verify that the token is STILL in the service (not deleted).
  base::test::TestFuture<std::vector<url::Origin>> keys_future;
  service->GetTokenIssuers(keys_future.GetCallback());
  EXPECT_FALSE(keys_future.Get().empty());
}
