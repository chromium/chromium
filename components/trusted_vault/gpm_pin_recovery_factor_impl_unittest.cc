// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/gpm_pin_recovery_factor_impl.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/types/expected.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/trusted_vault/gpm_pin_state.h"
#include "components/trusted_vault/local_domains_storage.h"
#include "components/trusted_vault/standalone_trusted_vault_storage.h"
#include "components/trusted_vault/test/fake_local_domains_storage_file_access.h"
#include "crypto/process_bound_string.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace trusted_vault {
namespace {

using testing::ContainerEq;

class ErrorGpmPinStorage : public GpmPinStorage {
 public:
  explicit ErrorGpmPinStorage(Error error) : error_(error) {}
  ~ErrorGpmPinStorage() override = default;

  // GpmPinStorage:
  ReadResult GetGpmPinState(const GaiaId& gaia_id) const override {
    return base::unexpected(error_);
  }

  void SetGpmPinState(const GaiaId& gaia_id,
                      const GpmPinState& state) override {}

  void ClearGpmPinState(const GaiaId& gaia_id) override {}

 private:
  const Error error_;
};

void ExpectCachedPinState(const GpmPinState& pin_state,
                          std::string_view expected_scrypt_hash,
                          const std::vector<uint8_t>& expected_salt,
                          int expected_difficulty,
                          GpmPinForm expected_pin_form,
                          int expected_failed_attempts) {
  EXPECT_EQ(std::string_view(pin_state.hashed_pin.scrypt_hash.secure_value()),
            expected_scrypt_hash);
  EXPECT_THAT(pin_state.hashed_pin.hash_salt, ContainerEq(expected_salt));
  EXPECT_EQ(pin_state.hashed_pin.hash_difficulty, expected_difficulty);
  EXPECT_EQ(pin_state.hashed_pin.pin_form, expected_pin_form);
  EXPECT_EQ(pin_state.failed_attempts, expected_failed_attempts);
}

class GpmPinRecoveryFactorImplTest : public testing::Test {
 protected:
  GpmPinRecoveryFactorImplTest() {
    account_.gaia = GaiaId("user1");
    storage_ = LocalDomainsStorage::CreateForTesting(
        std::make_unique<FakeLocalDomainsStorageFileAccess>());
    storage_->ReadDataFromDisk();
    factor_ = std::make_unique<GpmPinRecoveryFactorImpl>(
        account_, /*pin_storage=*/storage_.get(),
        /*key_storage=*/storage_.get(), /*connection=*/nullptr,
        /*recovery_key_store_connection=*/nullptr);
  }

  void StoreCachedPin(std::string_view scrypt_hash,
                      std::vector<uint8_t> hash_salt,
                      int hash_difficulty,
                      GpmPinForm pin_form,
                      int failed_attempts) {
    storage_->SetGpmPinState(
        account_.gaia,
        GpmPinState(
            HashedGpmPin(crypto::ProcessBoundString(std::string(scrypt_hash)),
                         std::move(hash_salt), hash_difficulty, pin_form),
            failed_attempts));
  }

  CoreAccountInfo account_;
  std::unique_ptr<LocalDomainsStorage> storage_;
  std::unique_ptr<GpmPinRecoveryFactorImpl> factor_;
};

TEST_F(GpmPinRecoveryFactorImplTest, PropagatesStorageError) {
  ErrorGpmPinStorage error_storage(GpmPinStorage::Error::kStorageUnavailable);
  GpmPinRecoveryFactorImpl factor(
      account_, /*pin_storage=*/&error_storage, /*key_storage=*/storage_.get(),
      /*connection=*/nullptr, /*recovery_key_store_connection=*/nullptr);

  GpmPinStorage::ReadResult result = factor.GetCachedPinState();

  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), GpmPinStorage::Error::kStorageUnavailable);
}

TEST_F(GpmPinRecoveryFactorImplTest, ReturnsNulloptWhenNoPinCached) {
  GpmPinStorage::ReadResult result = factor_->GetCachedPinState();

  ASSERT_TRUE(result.has_value());
  EXPECT_FALSE(result->has_value());
}

TEST_F(GpmPinRecoveryFactorImplTest, ReturnsCachedPinStateForPrimaryAccount) {
  const std::string kScryptHash(HashedGpmPin::kScryptHashSize, 'p');
  StoreCachedPin(kScryptHash, /*hash_salt=*/{0x01, 0x02},
                 /*hash_difficulty=*/16384, GpmPinForm::kSixDigits,
                 /*failed_attempts=*/2);

  GpmPinStorage::ReadResult result = factor_->GetCachedPinState();

  ASSERT_TRUE(result.has_value());
  ASSERT_TRUE(result->has_value());
  ExpectCachedPinState(**result, kScryptHash, /*expected_salt=*/{0x01, 0x02},
                       /*expected_difficulty=*/16384, GpmPinForm::kSixDigits,
                       /*expected_failed_attempts=*/2);
}

}  // namespace
}  // namespace trusted_vault
