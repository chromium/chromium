// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/webauthn/gpm_pin_service.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/bind.h"
#include "base/test/gtest_util.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/signin/test_signin_client_builder.h"
#include "chrome/browser/trusted_vault/trusted_vault_service_factory.h"
#include "chrome/browser/webauthn/gpm/gpm_pin.h"
#include "chrome/browser/webauthn/gpm_pin_service_factory.h"
#include "chrome/test/base/testing_profile.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/trusted_vault/features.h"
#include "components/trusted_vault/gpm_pin_state.h"
#include "components/trusted_vault/local_domains_storage.h"
#include "components/trusted_vault/proto/local_domains_data.pb.h"
#include "components/trusted_vault/standalone_trusted_vault_frontend.h"
#include "components/trusted_vault/test/fake_local_domains_storage_file_access.h"
#include "components/trusted_vault/test/fake_trusted_vault_gpm_pin_client.h"
#include "components/trusted_vault/trusted_vault_client.h"
#include "components/trusted_vault/trusted_vault_gpm_pin_client.h"
#include "components/trusted_vault/trusted_vault_key_and_version.h"
#include "components/trusted_vault/trusted_vault_server_constants.h"
#include "components/trusted_vault/trusted_vault_service.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/test/browser_task_environment.h"
#include "crypto/process_bound_string.h"
#include "device/fido/public/features.h"
#include "google_apis/gaia/core_account_id.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_MAC)
#include "crypto/apple/scoped_fake_keychain_v2.h"
#endif

namespace webauthn {
namespace {

using testing::ElementsAre;

#if BUILDFLAG(IS_MAC)
constexpr char kKeychainAccessGroupPrefix[] = "test-access-group-prefix";
constexpr char kKeychainAccessGroup[] =
    "test-access-group-prefix.com.google.common.folsom";
#endif

trusted_vault::GpmPinState MakePinState() {
  return trusted_vault::GpmPinState(trusted_vault::HashedGpmPin(
      crypto::ProcessBoundString(
          std::string(trusted_vault::HashedGpmPin::kScryptHashSize, 's')),
      /*hash_salt=*/{1, 2, 3, 4},
      /*hash_difficulty=*/16384, trusted_vault::GpmPinForm::kSixDigits));
}

class GpmPinServiceTest : public testing::Test {
 protected:
  GpmPinServiceTest()
      : GpmPinServiceTest(
            /*enabled_features=*/
            {device::kWebAuthnLocalGpmPasskeys,
             trusted_vault::kTrustedVaultSharedRecoveryFactorsAndEncryption},
            /*disabled_features=*/{}) {}

  GpmPinServiceTest(
      const std::vector<base::test::FeatureRef>& enabled_features,
      const std::vector<base::test::FeatureRef>& disabled_features)
      : feature_list_(enabled_features, disabled_features) {}

  // testing::Test:
  void TearDown() override {
    base::ThreadPoolInstance::Get()->FlushForTesting();
  }

  std::unique_ptr<TestingProfile> BuildProfileWithDefaultFactory(
      bool is_guest = false) {
    TestingProfile::Builder builder;
    if (is_guest) {
      builder.SetGuestSession();
    }
    builder.AddTestingFactory(TrustedVaultServiceFactory::GetInstance(),
                              TrustedVaultServiceFactory::GetDefaultFactory());
    return builder.Build();
  }

#if BUILDFLAG(IS_MAC)
  // Needed on macOS by
  // `FactorySharesFrontendWithTrustedVaultServiceAndWiresGpmPinClient`, which
  // constructs a real `StandaloneTrustedVaultFrontend` whose backend uses
  // `ICloudKeychainRecoveryFactor`. Declared before `task_environment_` so it
  // outlives background backend teardown.
  crypto::apple::ScopedFakeKeychainV2 fake_keychain_{kKeychainAccessGroup};
#endif
  // Declared before `task_environment_` so feature overrides are installed
  // before `BrowserTaskEnvironment` starts worker threads and torn down after
  // they stop.
  base::test::ScopedFeatureList feature_list_;
  content::BrowserTaskEnvironment task_environment_;
};

class GpmPinServiceLocalGpmPasskeysDisabledTest : public GpmPinServiceTest {
 protected:
  GpmPinServiceLocalGpmPasskeysDisabledTest()
      : GpmPinServiceTest(
            /*enabled_features=*/
            {trusted_vault::kTrustedVaultSharedRecoveryFactorsAndEncryption},
            /*disabled_features=*/{device::kWebAuthnLocalGpmPasskeys}) {}
};

class GpmPinServiceSharedStorageDisabledTest : public GpmPinServiceTest {
 protected:
  GpmPinServiceSharedStorageDisabledTest()
      : GpmPinServiceTest(
            /*enabled_features=*/{device::kWebAuthnLocalGpmPasskeys},
            /*disabled_features=*/
            {trusted_vault::kTrustedVaultSharedRecoveryFactorsAndEncryption}) {}
};

TEST_F(GpmPinServiceLocalGpmPasskeysDisabledTest,
       NullWhenLocalGpmPasskeysDisabled) {
  std::unique_ptr<TestingProfile> profile = BuildProfileWithDefaultFactory();
  EXPECT_FALSE(GpmPinServiceFactory::GetForProfile(profile.get()));
}

TEST_F(GpmPinServiceSharedStorageDisabledTest, NullWhenSharedStorageDisabled) {
  std::unique_ptr<TestingProfile> profile = BuildProfileWithDefaultFactory();
  EXPECT_FALSE(GpmPinServiceFactory::GetForProfile(profile.get()));
}

TEST_F(GpmPinServiceTest, NullWhenFrontendUnavailable) {
  TestingProfile profile;
  EXPECT_FALSE(GpmPinServiceFactory::GetForProfile(&profile));
}

TEST_F(GpmPinServiceTest, NullForOffTheRecordProfile) {
  std::unique_ptr<TestingProfile> profile = BuildProfileWithDefaultFactory();
  ASSERT_TRUE(GpmPinServiceFactory::GetForProfile(profile.get()));
  EXPECT_FALSE(GpmPinServiceFactory::GetForProfile(
      profile->GetPrimaryOTRProfile(/*create_if_needed=*/true)));
}

TEST_F(GpmPinServiceTest, NullForGuestProfile) {
  std::unique_ptr<TestingProfile> guest =
      BuildProfileWithDefaultFactory(/*is_guest=*/true);
  EXPECT_FALSE(GpmPinServiceFactory::GetForProfile(guest.get()));
}

TEST_F(GpmPinServiceTest, HasCachedPinReflectsCachedState) {
  signin::IdentityTestEnvironment identity_env;
  identity_env.MakePrimaryAccountAvailable("user@example.com",
                                           signin::ConsentLevel::kSignin);
  CoreAccountInfo account =
      identity_env.identity_manager()->GetPrimaryAccountInfo(
          signin::ConsentLevel::kSignin);
  auto client = std::make_unique<trusted_vault::FakeTrustedVaultGpmPinClient>();
  auto* raw_client = client.get();
  GpmPinService service(identity_env.identity_manager(), std::move(client));

  {
    base::test::TestFuture<std::optional<bool>> future;
    service.HasCachedPin(account, future.GetCallback());
    EXPECT_FALSE(future.IsReady());
    EXPECT_EQ(future.Take(), false);
    EXPECT_EQ(raw_client->get_cached_pin_state_call_count(), 1);
  }

  raw_client->SetCachedPinState(account.gaia, MakePinState());
  {
    base::test::TestFuture<std::optional<bool>> future;
    service.HasCachedPin(account, future.GetCallback());
    EXPECT_FALSE(future.IsReady());
    EXPECT_EQ(future.Take(), true);
    EXPECT_EQ(raw_client->get_cached_pin_state_call_count(), 2);
  }

  service.Shutdown();
}

TEST_F(GpmPinServiceTest, HasCachedPinReturnsNulloptForEmptyAccount) {
  signin::IdentityTestEnvironment identity_env;
  identity_env.MakePrimaryAccountAvailable("user@example.com",
                                           signin::ConsentLevel::kSignin);
  CoreAccountInfo primary =
      identity_env.identity_manager()->GetPrimaryAccountInfo(
          signin::ConsentLevel::kSignin);
  auto client = std::make_unique<trusted_vault::FakeTrustedVaultGpmPinClient>();
  auto* raw_client = client.get();
  raw_client->SetCachedPinState(primary.gaia, MakePinState());
  GpmPinService service(identity_env.identity_manager(), std::move(client));

  base::test::TestFuture<std::optional<bool>> future;
  service.HasCachedPin(CoreAccountInfo(), future.GetCallback());
  EXPECT_FALSE(future.IsReady());
  EXPECT_EQ(future.Take(), std::nullopt);
  EXPECT_EQ(raw_client->get_cached_pin_state_call_count(), 0);

  service.Shutdown();
}

TEST_F(GpmPinServiceTest, HasCachedPinReturnsNulloptForNonPrimaryAccount) {
  signin::IdentityTestEnvironment identity_env;
  identity_env.MakePrimaryAccountAvailable("user@example.com",
                                           signin::ConsentLevel::kSignin);
  CoreAccountInfo other =
      identity_env.identity_manager()->GetPrimaryAccountInfo(
          signin::ConsentLevel::kSignin);
  other.gaia = GaiaId("other-gaia");
  auto client = std::make_unique<trusted_vault::FakeTrustedVaultGpmPinClient>();
  auto* raw_client = client.get();
  raw_client->SetCachedPinState(other.gaia, MakePinState());
  GpmPinService service(identity_env.identity_manager(), std::move(client));

  base::test::TestFuture<std::optional<bool>> future;
  service.HasCachedPin(other, future.GetCallback());
  EXPECT_FALSE(future.IsReady());
  EXPECT_EQ(future.Take(), std::nullopt);
  EXPECT_EQ(raw_client->get_cached_pin_state_call_count(), 0);

  service.Shutdown();
}

TEST_F(GpmPinServiceTest, HasCachedPinReturnsNulloptWhenIdentityManagerIsNull) {
  signin::IdentityTestEnvironment identity_env;
  identity_env.MakePrimaryAccountAvailable("user@example.com",
                                           signin::ConsentLevel::kSignin);
  CoreAccountInfo primary =
      identity_env.identity_manager()->GetPrimaryAccountInfo(
          signin::ConsentLevel::kSignin);
  auto client = std::make_unique<trusted_vault::FakeTrustedVaultGpmPinClient>();
  auto* raw_client = client.get();
  raw_client->SetCachedPinState(primary.gaia, MakePinState());
  GpmPinService service(/*identity_manager=*/nullptr, std::move(client));

  base::test::TestFuture<std::optional<bool>> future;
  service.HasCachedPin(primary, future.GetCallback());
  EXPECT_FALSE(future.IsReady());
  EXPECT_EQ(future.Take(), std::nullopt);
  EXPECT_EQ(raw_client->get_cached_pin_state_call_count(), 0);

  service.Shutdown();
}

TEST_F(GpmPinServiceTest, HasCachedPinReturnsNulloptWhenNoPrimaryAccount) {
  signin::IdentityTestEnvironment other_env;
  other_env.MakePrimaryAccountAvailable("user@example.com",
                                        signin::ConsentLevel::kSignin);
  CoreAccountInfo account = other_env.identity_manager()->GetPrimaryAccountInfo(
      signin::ConsentLevel::kSignin);
  signin::IdentityTestEnvironment signed_out_env;
  auto client = std::make_unique<trusted_vault::FakeTrustedVaultGpmPinClient>();
  auto* raw_client = client.get();
  raw_client->SetCachedPinState(account.gaia, MakePinState());
  GpmPinService service(signed_out_env.identity_manager(), std::move(client));

  base::test::TestFuture<std::optional<bool>> future;
  service.HasCachedPin(account, future.GetCallback());
  EXPECT_FALSE(future.IsReady());
  EXPECT_EQ(future.Take(), std::nullopt);
  EXPECT_EQ(raw_client->get_cached_pin_state_call_count(), 0);

  service.Shutdown();
}

TEST_F(GpmPinServiceTest, HasCachedPinReturnsNulloptWhenClientIsNull) {
  signin::IdentityTestEnvironment identity_env;
  identity_env.MakePrimaryAccountAvailable("user@example.com",
                                           signin::ConsentLevel::kSignin);
  CoreAccountInfo primary =
      identity_env.identity_manager()->GetPrimaryAccountInfo(
          signin::ConsentLevel::kSignin);
  GpmPinService service(identity_env.identity_manager(),
                        /*trusted_vault_gpm_pin_client=*/nullptr);

  base::test::TestFuture<std::optional<bool>> future;
  service.HasCachedPin(primary, future.GetCallback());
  EXPECT_FALSE(future.IsReady());
  EXPECT_EQ(future.Take(), std::nullopt);

  service.Shutdown();
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(GpmPinServiceTest,
       HasCachedPinReturnsNulloptAfterPrimaryAccountCleared) {
  signin::IdentityTestEnvironment identity_env;
  identity_env.MakePrimaryAccountAvailable("user@example.com",
                                           signin::ConsentLevel::kSignin);
  CoreAccountInfo primary =
      identity_env.identity_manager()->GetPrimaryAccountInfo(
          signin::ConsentLevel::kSignin);
  auto client = std::make_unique<trusted_vault::FakeTrustedVaultGpmPinClient>();
  auto* raw_client = client.get();
  raw_client->SetCachedPinState(primary.gaia, MakePinState());
  GpmPinService service(identity_env.identity_manager(), std::move(client));

  identity_env.ClearPrimaryAccount();

  base::test::TestFuture<std::optional<bool>> future;
  service.HasCachedPin(primary, future.GetCallback());
  EXPECT_FALSE(future.IsReady());
  EXPECT_EQ(future.Take(), std::nullopt);
  EXPECT_EQ(raw_client->get_cached_pin_state_call_count(), 0);

  service.Shutdown();
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

TEST_F(GpmPinServiceTest, HasCachedPinReturnsNulloptAfterShutdown) {
  signin::IdentityTestEnvironment identity_env;
  identity_env.MakePrimaryAccountAvailable("user@example.com",
                                           signin::ConsentLevel::kSignin);
  CoreAccountInfo primary =
      identity_env.identity_manager()->GetPrimaryAccountInfo(
          signin::ConsentLevel::kSignin);
  auto client = std::make_unique<trusted_vault::FakeTrustedVaultGpmPinClient>();
  client->SetCachedPinState(primary.gaia, MakePinState());
  GpmPinService service(identity_env.identity_manager(), std::move(client));

  service.Shutdown();

  base::test::TestFuture<std::optional<bool>> future;
  service.HasCachedPin(primary, future.GetCallback());
  EXPECT_FALSE(future.IsReady());
  EXPECT_EQ(future.Take(), std::nullopt);
}

TEST_F(GpmPinServiceTest, HasCachedPinReturnsNulloptWhenClientReturnsError) {
  signin::IdentityTestEnvironment identity_env;
  identity_env.MakePrimaryAccountAvailable("user@example.com",
                                           signin::ConsentLevel::kSignin);
  CoreAccountInfo account =
      identity_env.identity_manager()->GetPrimaryAccountInfo(
          signin::ConsentLevel::kSignin);
  auto client = std::make_unique<trusted_vault::FakeTrustedVaultGpmPinClient>();
  auto* raw_client = client.get();
  GpmPinService service(identity_env.identity_manager(), std::move(client));

  using enum trusted_vault::TrustedVaultGpmPinClient::CachedPinStateError;
  for (auto error : {kNotPrimaryAccount, kStorageUnavailable}) {
    raw_client->SetCachedPinStateError(account.gaia, error);
    base::test::TestFuture<std::optional<bool>> future;
    service.HasCachedPin(account, future.GetCallback());
    EXPECT_FALSE(future.IsReady());
    EXPECT_EQ(future.Take(), std::nullopt);
  }

  service.Shutdown();
}

TEST_F(GpmPinServiceTest, HasCachedPinChecksNonNullCallback) {
  signin::IdentityTestEnvironment identity_env;
  identity_env.MakePrimaryAccountAvailable("user@example.com",
                                           signin::ConsentLevel::kSignin);
  CoreAccountInfo account =
      identity_env.identity_manager()->GetPrimaryAccountInfo(
          signin::ConsentLevel::kSignin);
  GpmPinService service(
      identity_env.identity_manager(),
      std::make_unique<trusted_vault::FakeTrustedVaultGpmPinClient>());

  EXPECT_CHECK_DEATH(
      service.HasCachedPin(account, GpmPinService::HasCachedPinCallback()));

  service.Shutdown();
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(GpmPinServiceTest,
       HasCachedPinReturnsNulloptIfPrimaryAccountClearedWhileInFlight) {
  signin::IdentityTestEnvironment identity_env;
  identity_env.MakePrimaryAccountAvailable("user@example.com",
                                           signin::ConsentLevel::kSignin);
  CoreAccountInfo account =
      identity_env.identity_manager()->GetPrimaryAccountInfo(
          signin::ConsentLevel::kSignin);
  auto client = std::make_unique<trusted_vault::FakeTrustedVaultGpmPinClient>();
  client->SetCachedPinState(account.gaia, MakePinState());
  GpmPinService service(identity_env.identity_manager(), std::move(client));

  base::test::TestFuture<std::optional<bool>> future;
  service.HasCachedPin(account, future.GetCallback());
  ASSERT_FALSE(future.IsReady());

  identity_env.ClearPrimaryAccount();

  EXPECT_EQ(future.Take(), std::nullopt);
  service.Shutdown();
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

TEST_F(GpmPinServiceTest, HasCachedPinDropsInFlightCallbackOnShutdown) {
  signin::IdentityTestEnvironment identity_env;
  identity_env.MakePrimaryAccountAvailable("user@example.com",
                                           signin::ConsentLevel::kSignin);
  CoreAccountInfo account =
      identity_env.identity_manager()->GetPrimaryAccountInfo(
          signin::ConsentLevel::kSignin);
  auto client = std::make_unique<trusted_vault::FakeTrustedVaultGpmPinClient>();
  client->SetCachedPinState(account.gaia, MakePinState());
  GpmPinService service(identity_env.identity_manager(), std::move(client));

  bool callback_invoked = false;
  service.HasCachedPin(
      account, base::BindLambdaForTesting(
                   [&](std::optional<bool>) { callback_invoked = true; }));

  service.Shutdown();
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();

  EXPECT_FALSE(callback_invoked);
}

TEST_F(GpmPinServiceTest,
       FactorySharesFrontendWithTrustedVaultServiceAndWiresGpmPinClient) {
  int factory_calls = 0;
  base::WeakPtr<trusted_vault::StandaloneTrustedVaultFrontend> shared_frontend;
  auto file_access =
      std::make_unique<trusted_vault::FakeLocalDomainsStorageFileAccess>();

  {
    std::unique_ptr<TestingProfile> profile =
        IdentityTestEnvironmentProfileAdaptor::
            CreateProfileForIdentityTestEnvironment(
                {TestingProfile::TestingFactory{
                    ChromeSigninClientFactory::GetInstance(),
                    base::BindRepeating(&signin::BuildTestSigninClient)}});
    IdentityTestEnvironmentProfileAdaptor identity_adaptor(profile.get());
    CoreAccountInfo account =
        identity_adaptor.identity_test_env()
            ->MakePrimaryAccountAvailable("user@example.com",
                                          signin::ConsentLevel::kSignin)
            .GetCoreAccountInfo();

    trusted_vault_pb::LocalDomainsData data;
    auto* user = data.add_user();
    user->set_gaia_id(account.gaia.ToString());
    auto* pin = user->mutable_gpm_pin_data();
    pin->set_scrypt_hash(
        std::string(trusted_vault::HashedGpmPin::kScryptHashSize, 'f'));
    pin->set_hash_salt("salt");
    pin->set_hash_difficulty(16384);
    pin->set_pin_form(trusted_vault_pb::GpmPinData::SIX_DIGITS);
    pin->set_failed_attempts(0);
    file_access->SetStoredLocalDomainsData(data);

    TrustedVaultServiceFactory::GetInstance()->SetTestingFactory(
        profile.get(),
        base::BindRepeating(
            [](int* out_calls,
               base::WeakPtr<trusted_vault::StandaloneTrustedVaultFrontend>*
                   out_frontend,
               std::unique_ptr<
                   trusted_vault::FakeLocalDomainsStorageFileAccess>*
                   in_file_access,
               content::BrowserContext* context)
                -> std::unique_ptr<KeyedService> {
              ++(*out_calls);
              Profile* prof = Profile::FromBrowserContext(context);
              auto frontend = trusted_vault::StandaloneTrustedVaultFrontend::
                  CreateForTesting(
#if BUILDFLAG(IS_MAC)
                      kKeychainAccessGroupPrefix,
#endif
                      IdentityManagerFactory::GetForProfile(prof),
                      prof->GetDefaultStoragePartition()
                          ->GetURLLoaderFactoryForBrowserProcess());
              frontend->InitializeBackendForTesting(
                  trusted_vault::LocalDomainsStorage::CreateForTesting(
                      std::move(*in_file_access)));
              *out_frontend = frontend->GetWeakPtr();
              return TrustedVaultServiceFactory::
                  BuildServiceWithFrontendForTesting(prof, std::move(frontend));
            },
            base::Unretained(&factory_calls),
            base::Unretained(&shared_frontend),
            base::Unretained(&file_access)));

    trusted_vault::TrustedVaultService* trusted_vault_service =
        TrustedVaultServiceFactory::GetForProfile(profile.get());
    ASSERT_TRUE(trusted_vault_service);
    trusted_vault::TrustedVaultClient* passkeys_client =
        trusted_vault_service->GetTrustedVaultClient(
            trusted_vault::SecurityDomainId::kPasskeys);
    ASSERT_TRUE(passkeys_client);

    GpmPinService* service = GpmPinServiceFactory::GetForProfile(profile.get());
    ASSERT_TRUE(service);
    ASSERT_TRUE(shared_frontend);
    EXPECT_EQ(factory_calls, 1);
    EXPECT_EQ(
        TrustedVaultServiceFactory::GetFrontendForProfile(profile.get()).get(),
        shared_frontend.get());

    // `GpmPinService` reads the cached PIN state from the shared frontend.
    {
      base::test::TestFuture<std::optional<bool>> future;
      service->HasCachedPin(account, future.GetCallback());
      EXPECT_FALSE(future.IsReady());
      EXPECT_EQ(future.Take(), true);
    }

    // `TrustedVaultService` writes keys into the same shared frontend/storage.
    const std::vector<uint8_t> kPasskeyDomainKey = {1, 2, 3, 4};
    passkeys_client->StoreKeys(account.gaia, {kPasskeyDomainKey},
                               /*last_key_version=*/1,
                               /*trigger=*/std::nullopt);
    {
      base::test::TestFuture<
          const std::vector<trusted_vault::TrustedVaultKeyAndVersion>&>
          keys_future;
      passkeys_client->FetchKeys(account, keys_future.GetCallback());
      EXPECT_THAT(keys_future.Get(),
                  ElementsAre(trusted_vault::TrustedVaultKeyAndVersion(
                      kPasskeyDomainKey, 1)));
    }
  }

  EXPECT_FALSE(shared_frontend);
}

TEST_F(GpmPinServiceTest, SetPinResolvesTrueForPrimaryAccount) {
  signin::IdentityTestEnvironment identity_env;
  identity_env.MakePrimaryAccountAvailable("user@example.com",
                                           signin::ConsentLevel::kSignin);
  CoreAccountInfo account =
      identity_env.identity_manager()->GetPrimaryAccountInfo(
          signin::ConsentLevel::kSignin);
  GpmPinService service(identity_env.identity_manager(),
                        /*trusted_vault_gpm_pin_client=*/nullptr);

  base::test::TestFuture<bool> future;
  service.SetPin(account, GpmPin(crypto::ProcessBoundString("123456")),
                 future.GetCallback());
  EXPECT_FALSE(future.IsReady());
  EXPECT_TRUE(future.Take());

  service.Shutdown();
}

TEST_F(GpmPinServiceTest,
       SetPinReturnsFalseForInvalidInputNonPrimarySignedOutAndShutdown) {
  signin::IdentityTestEnvironment identity_env;
  identity_env.MakePrimaryAccountAvailable("user@example.com",
                                           signin::ConsentLevel::kSignin);
  CoreAccountInfo primary =
      identity_env.identity_manager()->GetPrimaryAccountInfo(
          signin::ConsentLevel::kSignin);
  CoreAccountInfo other = primary;
  other.gaia = GaiaId("other-gaia");

  GpmPinService service(identity_env.identity_manager(),
                        /*trusted_vault_gpm_pin_client=*/nullptr);

  // Empty PIN asynchronously reports false.
  {
    base::test::TestFuture<bool> future;
    service.SetPin(primary, GpmPin(crypto::ProcessBoundString()),
                   future.GetCallback());
    EXPECT_FALSE(future.IsReady());
    EXPECT_FALSE(future.Take());
  }

  // Empty account asynchronously reports false.
  {
    base::test::TestFuture<bool> future;
    service.SetPin(CoreAccountInfo(),
                   GpmPin(crypto::ProcessBoundString("123456")),
                   future.GetCallback());
    EXPECT_FALSE(future.IsReady());
    EXPECT_FALSE(future.Take());
  }

  // Non-primary account asynchronously reports false.
  {
    base::test::TestFuture<bool> future;
    service.SetPin(other, GpmPin(crypto::ProcessBoundString("123456")),
                   future.GetCallback());
    EXPECT_FALSE(future.IsReady());
    EXPECT_FALSE(future.Take());
  }

  // Null IdentityManager asynchronously reports false.
  {
    GpmPinService null_identity_service(
        /*identity_manager=*/nullptr,
        /*trusted_vault_gpm_pin_client=*/nullptr);
    base::test::TestFuture<bool> future;
    null_identity_service.SetPin(primary,
                                 GpmPin(crypto::ProcessBoundString("123456")),
                                 future.GetCallback());
    EXPECT_FALSE(future.IsReady());
    EXPECT_FALSE(future.Take());
    null_identity_service.Shutdown();
  }

  // Signed-out IdentityManager (no primary account) asynchronously reports
  // false.
  {
    signin::IdentityTestEnvironment signed_out_env;
    GpmPinService signed_out_service(signed_out_env.identity_manager(),
                                     /*trusted_vault_gpm_pin_client=*/nullptr);
    base::test::TestFuture<bool> future;
    signed_out_service.SetPin(primary,
                              GpmPin(crypto::ProcessBoundString("123456")),
                              future.GetCallback());
    EXPECT_FALSE(future.IsReady());
    EXPECT_FALSE(future.Take());
    signed_out_service.Shutdown();
  }

#if !BUILDFLAG(IS_CHROMEOS)
  // Clearing the primary account asynchronously reports false.
  identity_env.ClearPrimaryAccount();
  {
    base::test::TestFuture<bool> future;
    service.SetPin(primary, GpmPin(crypto::ProcessBoundString("123456")),
                   future.GetCallback());
    EXPECT_FALSE(future.IsReady());
    EXPECT_FALSE(future.Take());
  }

  identity_env.MakePrimaryAccountAvailable("user@example.com",
                                           signin::ConsentLevel::kSignin);
  primary = identity_env.identity_manager()->GetPrimaryAccountInfo(
      signin::ConsentLevel::kSignin);
#endif  // !BUILDFLAG(IS_CHROMEOS)

  // Calling Shutdown() asynchronously reports false.
  service.Shutdown();
  {
    base::test::TestFuture<bool> future;
    service.SetPin(primary, GpmPin(crypto::ProcessBoundString("123456")),
                   future.GetCallback());
    EXPECT_FALSE(future.IsReady());
    EXPECT_FALSE(future.Take());
  }
}

TEST_F(GpmPinServiceTest, SetPinChecksNonNullCallback) {
  signin::IdentityTestEnvironment identity_env;
  identity_env.MakePrimaryAccountAvailable("user@example.com",
                                           signin::ConsentLevel::kSignin);
  CoreAccountInfo account =
      identity_env.identity_manager()->GetPrimaryAccountInfo(
          signin::ConsentLevel::kSignin);
  GpmPinService service(identity_env.identity_manager(),
                        /*trusted_vault_gpm_pin_client=*/nullptr);

  EXPECT_CHECK_DEATH(
      service.SetPin(account, GpmPin(crypto::ProcessBoundString("123456")),
                     GpmPinService::SetPinCallback()));

  service.Shutdown();
}

struct AccountCase {
  const char* label;
  CoreAccountInfo account;
};

// `IdentityManager` enforces non-empty `gaia` and `account_id` on desktop
// (`kGaiaAccountIdEnforcement` / `PrimaryAccountManager`), so these cases test
// caller-side incomplete `CoreAccountInfo` and mismatched `account_id`
// rejection, while the `empty()` guards in `IsCurrentPrimaryAccount()` provide
// defense-in-depth if `IdentityManager` ever returns an incomplete account.
std::vector<AccountCase> MakeInvalidOrMismatchedAccounts(
    const CoreAccountInfo& primary) {
  CoreAccountInfo missing_gaia;
  missing_gaia.account_id = primary.account_id;
  missing_gaia.email = primary.email;

  CoreAccountInfo missing_account_id;
  missing_account_id.gaia = primary.gaia;
  missing_account_id.email = primary.email;

  CoreAccountInfo mismatched_account_id = primary;
  mismatched_account_id.account_id =
      CoreAccountId::FromGaiaId(GaiaId("other-account-id"));

  return {
      {"MissingGaia", std::move(missing_gaia)},
      {"MissingAccountId", std::move(missing_account_id)},
      {"MismatchedAccountId", std::move(mismatched_account_id)},
  };
}

TEST_F(GpmPinServiceTest,
       HasCachedPinReturnsNulloptForIncompleteOrMismatchedAccount) {
  signin::IdentityTestEnvironment identity_env;
  identity_env.MakePrimaryAccountAvailable("user@example.com",
                                           signin::ConsentLevel::kSignin);
  CoreAccountInfo primary =
      identity_env.identity_manager()->GetPrimaryAccountInfo(
          signin::ConsentLevel::kSignin);
  auto client = std::make_unique<trusted_vault::FakeTrustedVaultGpmPinClient>();
  auto* raw_client = client.get();
  raw_client->SetCachedPinState(primary.gaia, MakePinState());
  GpmPinService service(identity_env.identity_manager(), std::move(client));

  for (const AccountCase& test_case :
       MakeInvalidOrMismatchedAccounts(primary)) {
    SCOPED_TRACE(test_case.label);
    base::test::TestFuture<std::optional<bool>> future;
    service.HasCachedPin(test_case.account, future.GetCallback());
    EXPECT_FALSE(future.IsReady());
    EXPECT_EQ(future.Take(), std::nullopt);
  }
  EXPECT_EQ(raw_client->get_cached_pin_state_call_count(), 0);

  service.Shutdown();
}

TEST_F(GpmPinServiceTest, SetPinReturnsFalseForIncompleteOrMismatchedAccount) {
  signin::IdentityTestEnvironment identity_env;
  identity_env.MakePrimaryAccountAvailable("user@example.com",
                                           signin::ConsentLevel::kSignin);
  CoreAccountInfo primary =
      identity_env.identity_manager()->GetPrimaryAccountInfo(
          signin::ConsentLevel::kSignin);
  GpmPinService service(identity_env.identity_manager(),
                        /*trusted_vault_gpm_pin_client=*/nullptr);

  for (const AccountCase& test_case :
       MakeInvalidOrMismatchedAccounts(primary)) {
    SCOPED_TRACE(test_case.label);
    base::test::TestFuture<bool> future;
    service.SetPin(test_case.account,
                   GpmPin(crypto::ProcessBoundString("123456")),
                   future.GetCallback());
    EXPECT_FALSE(future.IsReady());
    EXPECT_FALSE(future.Take());
  }

  service.Shutdown();
}

}  // namespace
}  // namespace webauthn
