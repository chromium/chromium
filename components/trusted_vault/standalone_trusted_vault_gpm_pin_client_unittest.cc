// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/standalone_trusted_vault_gpm_pin_client.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/memory/scoped_refptr.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/trusted_vault/gpm_pin_state.h"
#include "components/trusted_vault/local_domains_storage.h"
#include "components/trusted_vault/proto/local_domains_data.pb.h"
#include "components/trusted_vault/standalone_trusted_vault_frontend.h"
#include "components/trusted_vault/test/fake_local_domains_storage_file_access.h"
#include "components/trusted_vault/trusted_vault_gpm_pin_client.h"
#include "google_apis/gaia/gaia_id.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_MAC)
#include "crypto/apple/scoped_fake_keychain_v2.h"
#endif

namespace trusted_vault {
namespace {

class StandaloneTrustedVaultGpmPinClientTest : public testing::Test {
 public:
  // testing::Test:
  void TearDown() override {
    base::ThreadPoolInstance::Get()->FlushForTesting();
  }

 protected:
  std::unique_ptr<TrustedVaultGpmPinClient> CreateClientWithStoredData(
      const trusted_vault_pb::LocalDomainsData& data) {
#if BUILDFLAG(IS_MAC)
    static constexpr char kKeychainAccessGroupPrefix[] =
        "test-access-group-prefix";
#endif
    scoped_refptr<StandaloneTrustedVaultFrontend> frontend =
        StandaloneTrustedVaultFrontend::CreateForTesting(
#if BUILDFLAG(IS_MAC)
            kKeychainAccessGroupPrefix,
#endif
            identity_test_env_.identity_manager(),
            test_url_loader_factory_.GetSafeWeakWrapper());
    auto file_access = std::make_unique<FakeLocalDomainsStorageFileAccess>();
    file_access->SetStoredLocalDomainsData(data);
    frontend->InitializeBackendForTesting(
        LocalDomainsStorage::CreateForTesting(std::move(file_access)));
    return std::make_unique<StandaloneTrustedVaultGpmPinClient>(
        std::move(frontend));
  }

#if BUILDFLAG(IS_MAC)
  static constexpr char kKeychainAccessGroup[] =
      "test-access-group-prefix.com.google.common.folsom";
  crypto::apple::ScopedFakeKeychainV2 fake_keychain_{kKeychainAccessGroup};
#endif
  base::test::TaskEnvironment task_environment_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  signin::IdentityTestEnvironment identity_test_env_;
};

TEST_F(StandaloneTrustedVaultGpmPinClientTest,
       ShouldReturnCachedPinStateAsynchronouslyForPrimaryAccount) {
  const std::string kScryptHash(HashedGpmPin::kScryptHashSize, 'c');
  const CoreAccountInfo primary_account =
      identity_test_env_
          .MakePrimaryAccountAvailable("test@gmail.com",
                                       signin::ConsentLevel::kSignin)
          .GetCoreAccountInfo();

  trusted_vault_pb::LocalDomainsData data;
  auto* user = data.add_user();
  user->set_gaia_id(primary_account.gaia.ToString());
  auto* pin = user->mutable_gpm_pin_data();
  pin->set_scrypt_hash(kScryptHash);
  pin->set_hash_salt("salt");
  pin->set_hash_difficulty(16384);
  pin->set_pin_form(trusted_vault_pb::GpmPinData::SIX_DIGITS);
  pin->set_failed_attempts(1);

  std::unique_ptr<TrustedVaultGpmPinClient> client =
      CreateClientWithStoredData(data);

  base::test::TestFuture<TrustedVaultGpmPinClient::GetCachedPinStateResult>
      future;
  client->GetCachedPinState(primary_account, future.GetCallback());
  EXPECT_FALSE(future.IsReady());
  TrustedVaultGpmPinClient::GetCachedPinStateResult result = future.Take();
  ASSERT_TRUE(result.has_value());
  ASSERT_TRUE(result->has_value());
  EXPECT_EQ(std::string_view((*result)->hashed_pin.scrypt_hash.secure_value()),
            kScryptHash);
  EXPECT_EQ((*result)->hashed_pin.pin_form, GpmPinForm::kSixDigits);
  EXPECT_EQ((*result)->failed_attempts, 1);
}

TEST_F(StandaloneTrustedVaultGpmPinClientTest,
       ShouldReturnNotPrimaryAccountAsynchronouslyForNonPrimaryAccount) {
  identity_test_env_.MakePrimaryAccountAvailable("test@gmail.com",
                                                 signin::ConsentLevel::kSignin);
  const CoreAccountInfo other_account =
      identity_test_env_.MakeAccountAvailable("other@gmail.com")
          .GetCoreAccountInfo();

  std::unique_ptr<TrustedVaultGpmPinClient> client =
      CreateClientWithStoredData(trusted_vault_pb::LocalDomainsData());

  base::test::TestFuture<TrustedVaultGpmPinClient::GetCachedPinStateResult>
      future;
  client->GetCachedPinState(other_account, future.GetCallback());
  EXPECT_FALSE(future.IsReady());
  EXPECT_EQ(
      future.Take(),
      base::unexpected(
          TrustedVaultGpmPinClient::CachedPinStateError::kNotPrimaryAccount));
}

}  // namespace
}  // namespace trusted_vault
