// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/trusted_vault_crypto.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "base/containers/span.h"
#include "base/strings/string_number_conversions.h"
#include "components/trusted_vault/securebox.h"
#include "components/trusted_vault/standalone_trusted_vault_server_constants.h"
#include "crypto/aead.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace trusted_vault {

namespace {

using testing::Eq;
using testing::Ne;

const char kEncodedPrivateKey[] =
    "49e052293c29b5a50b0013eec9d030ac2ad70a42fe093be084264647cb04e16f";

std::unique_ptr<SecureBoxKeyPair> MakeTestKeyPair() {
  std::vector<uint8_t> private_key_bytes;
  bool success = base::HexStringToBytes(kEncodedPrivateKey, &private_key_bytes);
  DCHECK(success);
  return SecureBoxKeyPair::CreateByPrivateKeyImport(private_key_bytes);
}

TEST(TrustedVaultCrypto, ShouldHandleDecryptionFailure) {
  EXPECT_THAT(DecryptTrustedVaultWrappedKey(
                  MakeTestKeyPair()->private_key(),
                  /*wrapped_key=*/std::vector<uint8_t>{1, 2, 3, 4}),
              Eq(std::nullopt));
}

TEST(TrustedVaultCrypto, ShouldEncryptAndDecryptWrappedKey) {
  const std::vector<uint8_t> trusted_vault_key = {1, 2, 3, 4};
  const std::unique_ptr<SecureBoxKeyPair> key_pair = MakeTestKeyPair();
  std::optional<std::vector<uint8_t>> decrypted_trusted_vault_key =
      DecryptTrustedVaultWrappedKey(
          key_pair->private_key(),
          /*wrapped_key=*/ComputeTrustedVaultWrappedKey(key_pair->public_key(),
                                                        trusted_vault_key));
  ASSERT_THAT(decrypted_trusted_vault_key, Ne(std::nullopt));
  EXPECT_THAT(*decrypted_trusted_vault_key, Eq(trusted_vault_key));
}

TEST(TrustedVaultCrypto, ShouldComputeAndVerifyMemberProof) {
  std::unique_ptr<SecureBoxKeyPair> key_pair = MakeTestKeyPair();
  const std::vector<uint8_t> trusted_vault_key = {1, 2, 3, 4};
  EXPECT_TRUE(VerifyMemberProof(
      key_pair->public_key(), trusted_vault_key, /*member_proof=*/
      ComputeMemberProof(key_pair->public_key(), trusted_vault_key)));
}

TEST(TrustedVaultCrypto, ShouldDetectIncorrectMemberProof) {
  std::unique_ptr<SecureBoxKeyPair> key_pair = MakeTestKeyPair();
  const std::vector<uint8_t> correct_trusted_vault_key = {1, 2, 3, 4};
  const std::vector<uint8_t> incorrect_trusted_vault_key = {1, 2, 3, 5};
  EXPECT_FALSE(VerifyMemberProof(
      key_pair->public_key(), correct_trusted_vault_key, /*member_proof=*/
      ComputeMemberProof(key_pair->public_key(), incorrect_trusted_vault_key)));
}

TEST(TrustedVaultCrypto, ShouldComputeAndVerifyRotationProof) {
  const std::vector<uint8_t> trusted_vault_key = {1, 2, 3, 4};
  const std::vector<uint8_t> prev_trusted_vault_key = {1, 2, 3, 5};
  EXPECT_TRUE(VerifyRotationProof(
      trusted_vault_key, prev_trusted_vault_key, /*rotation_proof=*/
      ComputeRotationProof(trusted_vault_key, prev_trusted_vault_key)));
}

TEST(TrustedVaultCrypto, ShouldDetectIncorrectRotationProof) {
  const std::vector<uint8_t> trusted_vault_key = {1, 2, 3, 4};
  const std::vector<uint8_t> prev_trusted_vault_key = {1, 2, 3, 5};
  const std::vector<uint8_t> incorrect_trusted_vault_key = {1, 2, 3, 6};
  EXPECT_FALSE(VerifyRotationProof(
      trusted_vault_key, prev_trusted_vault_key, /*rotation_proof=*/
      ComputeRotationProof(trusted_vault_key, incorrect_trusted_vault_key)));
}

TEST(TrustedVaultCrypto, ShouldWrapAndUnwrapProductKeyWithAes256Gcm) {
  std::vector<uint8_t> domain_key(32, 0x42);
  std::vector<uint8_t> product_key(32, 0x7a);

  std::optional<std::vector<uint8_t>> wrapped_1 =
      WrapProductKey(domain_key, product_key);
  std::optional<std::vector<uint8_t>> wrapped_2 =
      WrapProductKey(domain_key, product_key);
  ASSERT_TRUE(wrapped_1.has_value());
  ASSERT_TRUE(wrapped_2.has_value());
  // 12-byte IV + 32-byte ciphertext + 16-byte GCM tag.
  EXPECT_EQ(wrapped_1->size(), 12u + 32u + 16u);
  // Random IV must yield distinct ciphertexts.
  EXPECT_NE(*wrapped_1, *wrapped_2);

  EXPECT_EQ(UnwrapProductKey(domain_key, *wrapped_1), product_key);
  EXPECT_EQ(UnwrapProductKey(domain_key, *wrapped_2), product_key);
}

TEST(TrustedVaultCrypto, ShouldWrapAndUnwrapProductKeyWithAes128Gcm) {
  std::vector<uint8_t> domain_key(16, 0x11);
  std::vector<uint8_t> product_key(32, 0x99);

  std::optional<std::vector<uint8_t>> wrapped =
      WrapProductKey(domain_key, product_key);
  ASSERT_TRUE(wrapped.has_value());
  EXPECT_EQ(wrapped->size(), 12u + 32u + 16u);
  EXPECT_EQ(UnwrapProductKey(domain_key, *wrapped), product_key);
}

TEST(TrustedVaultCrypto, ShouldUnwrapKnownWireFormatProductKey) {
  // Known-answer vectors for `[12-byte IV || ciphertext || 16-byte tag]` with
  // empty AAD, matching cross-platform AES-GCM product key wrapping.
  {
    std::vector<uint8_t> domain_key;
    std::vector<uint8_t> expected_product_key;
    std::vector<uint8_t> wire_bytes;
    ASSERT_TRUE(base::HexStringToBytes(
        "0102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f20",
        &domain_key));
    ASSERT_TRUE(base::HexStringToBytes(
        "101112131415161718191a1b1c1d1e1f202122232425262728292a2b2c2d2e2f",
        &expected_product_key));
    ASSERT_TRUE(base::HexStringToBytes(
        "a0a1a2a3a4a5a6a7a8a9aaaba9c02f75e9a04c136717b870ed983e9b77f6923a"
        "7c4d46a30f72ffd67e63f61ac4708e9156dcc10ee43ee8564430a140",
        &wire_bytes));
    EXPECT_EQ(UnwrapProductKey(domain_key, wire_bytes), expected_product_key);
  }
  {
    std::vector<uint8_t> domain_key;
    std::vector<uint8_t> expected_product_key;
    std::vector<uint8_t> wire_bytes;
    ASSERT_TRUE(base::HexStringToBytes("2122232425262728292a2b2c2d2e2f30",
                                       &domain_key));
    ASSERT_TRUE(base::HexStringToBytes(
        "303132333435363738393a3b3c3d3e3f404142434445464748494a4b4c4d4e4f",
        &expected_product_key));
    ASSERT_TRUE(base::HexStringToBytes(
        "b0b1b2b3b4b5b6b7b8b9babbdefcb27e206cd02b015c1c8a6d063df1050f0a9f"
        "32398beb288088f788e224b6a10f46702f1c135b3cabaaa1254b13e8",
        &wire_bytes));
    EXPECT_EQ(UnwrapProductKey(domain_key, wire_bytes), expected_product_key);
  }
}

TEST(TrustedVaultCrypto, ShouldWrapProductKeyInKnownWireFormat) {
  const std::vector<uint8_t> product_key(32, 0xCD);

  {
    const std::vector<uint8_t> domain_key(32, 0xAB);
    std::optional<std::vector<uint8_t>> wrapped =
        WrapProductKey(domain_key, product_key);
    ASSERT_TRUE(wrapped.has_value());
    ASSERT_EQ(wrapped->size(), 12u + product_key.size() + 16u);
    base::span<const uint8_t> wire_span(*wrapped);
    EXPECT_EQ(crypto::aead::Open(crypto::aead::AES_256_GCM, domain_key,
                                 wire_span.subspan<12>(), wire_span.first<12>(),
                                 /*associated_data=*/{}),
              product_key);
  }
  {
    const std::vector<uint8_t> domain_key(16, 0xEF);
    std::optional<std::vector<uint8_t>> wrapped =
        WrapProductKey(domain_key, product_key);
    ASSERT_TRUE(wrapped.has_value());
    ASSERT_EQ(wrapped->size(), 12u + product_key.size() + 16u);
    base::span<const uint8_t> wire_span(*wrapped);
    EXPECT_EQ(crypto::aead::Open(crypto::aead::AES_128_GCM, domain_key,
                                 wire_span.subspan<12>(), wire_span.first<12>(),
                                 /*associated_data=*/{}),
              product_key);
  }
}

TEST(TrustedVaultCrypto, ShouldRejectInvalidProductKeyWrapInputs) {
  const std::vector<uint8_t> valid_domain_key(32, 0x42);
  const std::vector<uint8_t> valid_product_key(32, 0x7a);

  // Empty product key.
  EXPECT_EQ(WrapProductKey(valid_domain_key, {}), std::nullopt);
  // Constant (16-byte all-zero) and 32-byte all-zero domain keys.
  EXPECT_EQ(WrapProductKey(GetConstantTrustedVaultKey(), valid_product_key),
            std::nullopt);
  EXPECT_EQ(WrapProductKey(std::vector<uint8_t>(32, 0x00), valid_product_key),
            std::nullopt);
  // Unsupported domain key sizes (empty, 15, 24, 33 bytes).
  EXPECT_EQ(WrapProductKey({}, valid_product_key), std::nullopt);
  EXPECT_EQ(WrapProductKey(std::vector<uint8_t>(15, 0x01), valid_product_key),
            std::nullopt);
  EXPECT_EQ(WrapProductKey(std::vector<uint8_t>(24, 0x01), valid_product_key),
            std::nullopt);
  EXPECT_EQ(WrapProductKey(std::vector<uint8_t>(33, 0x01), valid_product_key),
            std::nullopt);
}

TEST(TrustedVaultCrypto, ShouldRejectInvalidProductKeyUnwrapInputs) {
  const std::vector<uint8_t> domain_key(32, 0x42);
  const std::vector<uint8_t> other_domain_key(32, 0x43);
  const std::vector<uint8_t> product_key(32, 0x7a);

  std::optional<std::vector<uint8_t>> wrapped =
      WrapProductKey(domain_key, product_key);
  ASSERT_TRUE(wrapped.has_value());

  // Wrong domain key.
  EXPECT_EQ(UnwrapProductKey(other_domain_key, *wrapped), std::nullopt);
  // Constant / all-zero / wrong-size domain key.
  EXPECT_EQ(UnwrapProductKey(GetConstantTrustedVaultKey(), *wrapped),
            std::nullopt);
  EXPECT_EQ(UnwrapProductKey(std::vector<uint8_t>(32, 0x00), *wrapped),
            std::nullopt);
  EXPECT_EQ(UnwrapProductKey(std::vector<uint8_t>(24, 0x01), *wrapped),
            std::nullopt);
  // Too short (IV only or shorter).
  EXPECT_EQ(UnwrapProductKey(domain_key, {}), std::nullopt);
  EXPECT_EQ(UnwrapProductKey(domain_key, std::vector<uint8_t>(12, 0x01)),
            std::nullopt);
  EXPECT_EQ(UnwrapProductKey(domain_key, std::vector<uint8_t>(28, 0x01)),
            std::nullopt);
  // Tampered IV, ciphertext, and tag.
  for (size_t idx : {size_t{0}, size_t{15}, wrapped->size() - 1}) {
    std::vector<uint8_t> tampered = *wrapped;
    tampered[idx] ^= 0x01;
    EXPECT_EQ(UnwrapProductKey(domain_key, tampered), std::nullopt);
  }
  // Valid AES-GCM wrapping of empty plaintext must be rejected.
  constexpr std::array<uint8_t, 12> iv = {1, 2, 3, 4,  5,  6,
                                          7, 8, 9, 10, 11, 12};
  std::vector<uint8_t> empty_ct =
      crypto::aead::Seal(crypto::aead::AES_256_GCM, domain_key, {}, iv, {});
  std::vector<uint8_t> wrapped_empty(iv.begin(), iv.end());
  wrapped_empty.insert(wrapped_empty.end(), empty_ct.begin(), empty_ct.end());
  EXPECT_EQ(UnwrapProductKey(domain_key, wrapped_empty), std::nullopt);
}

}  // namespace

}  // namespace trusted_vault
