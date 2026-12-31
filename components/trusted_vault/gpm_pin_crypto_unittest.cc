// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/gpm_pin_crypto.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "components/trusted_vault/standalone_trusted_vault_server_constants.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace trusted_vault {
namespace {

using testing::ContainerEq;

TEST(GpmPinCryptoTest, EncryptsAndDecryptsPayloadRoundTrip) {
  const std::vector<uint8_t> kDomainKey(32, 0x11);
  const std::vector<uint8_t> kPlaintext = {0x01, 0x02, 0x03, 0x04};

  const std::vector<uint8_t> wrapped =
      EncryptGpmPinPayload(kDomainKey, kPlaintext);

  std::optional<std::vector<uint8_t>> decrypted = DecryptGpmPinPayload(
      std::vector<std::vector<uint8_t>>{kDomainKey}, wrapped);
  ASSERT_TRUE(decrypted.has_value());
  EXPECT_THAT(*decrypted, ContainerEq(kPlaintext));
}

TEST(GpmPinCryptoTest, DecryptMatchesFixedWireFormatVector) {
  // Precomputed via RFC 5869 HKDF-SHA256(key=0x11*32, salt="",
  // info="KeychainApplicationKey:chrome:GPM PIN data wrapping key") and
  // AES-256-GCM(nonce=01..0c, plaintext={0x01, 0x02, 0x03, 0x04}, aad="").
  const std::vector<uint8_t> kDomainKey(32, 0x11);
  static constexpr std::array<uint8_t, 32> kFixedWrappedPayload = {
      0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b,
      0x0c, 0x0e, 0x4e, 0x44, 0x29, 0x13, 0x40, 0xc4, 0xc8, 0xe0, 0x24,
      0xc4, 0x0d, 0x64, 0xe1, 0x32, 0xba, 0x29, 0x27, 0xcc, 0x56};
  const std::vector<uint8_t> kExpectedPlaintext = {0x01, 0x02, 0x03, 0x04};

  std::optional<std::vector<uint8_t>> decrypted = DecryptGpmPinPayload(
      std::vector<std::vector<uint8_t>>{kDomainKey}, kFixedWrappedPayload);
  ASSERT_TRUE(decrypted.has_value());
  EXPECT_THAT(*decrypted, ContainerEq(kExpectedPlaintext));
}

TEST(GpmPinCryptoTest, EncryptUsesFreshRandomNonce) {
  const std::vector<uint8_t> kDomainKey(32, 0x12);
  const std::vector<uint8_t> kPlaintext = {0x0a, 0x0b, 0x0c};

  const std::vector<uint8_t> wrapped1 =
      EncryptGpmPinPayload(kDomainKey, kPlaintext);
  const std::vector<uint8_t> wrapped2 =
      EncryptGpmPinPayload(kDomainKey, kPlaintext);

  EXPECT_NE(wrapped1, wrapped2);
}

TEST(GpmPinCryptoTest, DecryptUsesNewestKeyWhenMultipleKeysProvided) {
  const std::vector<uint8_t> kOldKey(32, 0x11);
  const std::vector<uint8_t> kNewKey(32, 0x22);
  const std::vector<uint8_t> kPlaintext = {0xde, 0xad, 0xbe, 0xef};

  const std::vector<uint8_t> wrapped =
      EncryptGpmPinPayload(kNewKey, kPlaintext);

  std::optional<std::vector<uint8_t>> decrypted = DecryptGpmPinPayload(
      std::vector<std::vector<uint8_t>>{kOldKey, kNewKey}, wrapped);
  ASSERT_TRUE(decrypted.has_value());
  EXPECT_THAT(*decrypted, ContainerEq(kPlaintext));
}

TEST(GpmPinCryptoTest, DecryptFallsBackFromNewerKeyToOlderKey) {
  const std::vector<uint8_t> kOldKey(32, 0x11);
  const std::vector<uint8_t> kNewKey(32, 0x22);
  const std::vector<uint8_t> kPlaintext = {0xde, 0xad, 0xbe, 0xef};

  const std::vector<uint8_t> wrapped =
      EncryptGpmPinPayload(kOldKey, kPlaintext);

  std::optional<std::vector<uint8_t>> decrypted = DecryptGpmPinPayload(
      std::vector<std::vector<uint8_t>>{kOldKey, kNewKey}, wrapped);
  ASSERT_TRUE(decrypted.has_value());
  EXPECT_THAT(*decrypted, ContainerEq(kPlaintext));
}

TEST(GpmPinCryptoTest, DecryptSkipsEmptyAndConstantKeysToFindValidKey) {
  const std::vector<uint8_t> kValidKey(32, 0x11);
  const std::vector<uint8_t> kConstantKey = GetConstantTrustedVaultKey();
  const std::vector<uint8_t> kEmptyKey;
  const std::vector<uint8_t> kPlaintext = {0xde, 0xad, 0xbe, 0xef};
  const std::vector<uint8_t> wrapped =
      EncryptGpmPinPayload(kValidKey, kPlaintext);

  std::optional<std::vector<uint8_t>> decrypted = DecryptGpmPinPayload(
      std::vector<std::vector<uint8_t>>{kValidKey, kConstantKey, kEmptyKey},
      wrapped);
  ASSERT_TRUE(decrypted.has_value());
  EXPECT_THAT(*decrypted, ContainerEq(kPlaintext));
}

TEST(GpmPinCryptoTest, DecryptReturnsNulloptWhenKeyListIsEmpty) {
  const std::vector<uint8_t> kDomainKey(32, 0x11);
  const std::vector<uint8_t> wrapped =
      EncryptGpmPinPayload(kDomainKey, std::vector<uint8_t>{1, 2, 3});

  EXPECT_FALSE(
      DecryptGpmPinPayload(std::vector<std::vector<uint8_t>>{}, wrapped)
          .has_value());
}

TEST(GpmPinCryptoTest, DecryptReturnsNulloptWhenNoKeyMatches) {
  const std::vector<uint8_t> kKey1(32, 0x11);
  const std::vector<uint8_t> kKey2(32, 0x22);
  const std::vector<uint8_t> wrapped =
      EncryptGpmPinPayload(kKey1, std::vector<uint8_t>{1, 2, 3});

  EXPECT_FALSE(
      DecryptGpmPinPayload(std::vector<std::vector<uint8_t>>{kKey2}, wrapped)
          .has_value());
}

TEST(GpmPinCryptoTest, DecryptReturnsNulloptForConstantDomainKey) {
  const std::vector<uint8_t> kConstantKey = GetConstantTrustedVaultKey();
  const std::vector<uint8_t> wrapped =
      EncryptGpmPinPayload(kConstantKey, std::vector<uint8_t>{1, 2, 3});

  EXPECT_FALSE(DecryptGpmPinPayload(
                   std::vector<std::vector<uint8_t>>{kConstantKey}, wrapped)
                   .has_value());
}

TEST(GpmPinCryptoTest, DecryptReturnsNulloptForEmptyDomainKey) {
  const std::vector<uint8_t> kEmptyKey;
  const std::vector<uint8_t> wrapped =
      EncryptGpmPinPayload(kEmptyKey, std::vector<uint8_t>{1, 2, 3});

  EXPECT_FALSE(DecryptGpmPinPayload(
                   std::vector<std::vector<uint8_t>>{kEmptyKey}, wrapped)
                   .has_value());
}

TEST(GpmPinCryptoTest, DecryptReturnsNulloptForTruncatedInputs) {
  const std::vector<std::vector<uint8_t>> kKeys = {
      std::vector<uint8_t>(32, 0x33)};

  for (size_t length : {0u, 11u, 12u}) {
    SCOPED_TRACE(length);
    EXPECT_FALSE(DecryptGpmPinPayload(kKeys, std::vector<uint8_t>(length, 0xaa))
                     .has_value());
  }
}

TEST(GpmPinCryptoTest, DecryptReturnsNulloptForValidlyEncryptedEmptyPayload) {
  const std::vector<uint8_t> kDomainKey(32, 0x33);
  const std::vector<uint8_t> wrapped_empty =
      EncryptGpmPinPayload(kDomainKey, /*plaintext=*/{});
  ASSERT_EQ(wrapped_empty.size(), 28u);

  EXPECT_FALSE(DecryptGpmPinPayload(
                   std::vector<std::vector<uint8_t>>{kDomainKey}, wrapped_empty)
                   .has_value());
}

TEST(GpmPinCryptoTest, DecryptAcceptsMinimumValidPayloadLength) {
  const std::vector<uint8_t> kDomainKey(32, 0x33);
  const std::vector<uint8_t> kSingleBytePlaintext = {0x42};
  const std::vector<uint8_t> wrapped =
      EncryptGpmPinPayload(kDomainKey, kSingleBytePlaintext);
  ASSERT_EQ(wrapped.size(), 29u);

  std::optional<std::vector<uint8_t>> decrypted = DecryptGpmPinPayload(
      std::vector<std::vector<uint8_t>>{kDomainKey}, wrapped);
  ASSERT_TRUE(decrypted.has_value());
  EXPECT_THAT(*decrypted, ContainerEq(kSingleBytePlaintext));
}

TEST(GpmPinCryptoTest, DecryptReturnsNulloptForTamperedNonce) {
  const std::vector<uint8_t> kDomainKey(32, 0x44);
  std::vector<uint8_t> wrapped =
      EncryptGpmPinPayload(kDomainKey, std::vector<uint8_t>{1, 2, 3, 4});
  wrapped[0] ^= 0xff;

  EXPECT_FALSE(DecryptGpmPinPayload(
                   std::vector<std::vector<uint8_t>>{kDomainKey}, wrapped)
                   .has_value());
}

TEST(GpmPinCryptoTest, DecryptReturnsNulloptForTamperedCiphertext) {
  const std::vector<uint8_t> kDomainKey(32, 0x44);
  std::vector<uint8_t> wrapped =
      EncryptGpmPinPayload(kDomainKey, std::vector<uint8_t>{1, 2, 3, 4});
  // Byte 12 is the first ciphertext byte immediately after the 12-byte nonce.
  wrapped[12] ^= 0xff;

  EXPECT_FALSE(DecryptGpmPinPayload(
                   std::vector<std::vector<uint8_t>>{kDomainKey}, wrapped)
                   .has_value());
}

TEST(GpmPinCryptoTest, DecryptReturnsNulloptForTamperedAuthTag) {
  const std::vector<uint8_t> kDomainKey(32, 0x44);
  std::vector<uint8_t> wrapped =
      EncryptGpmPinPayload(kDomainKey, std::vector<uint8_t>{1, 2, 3, 4});
  wrapped.back() ^= 0xff;

  EXPECT_FALSE(DecryptGpmPinPayload(
                   std::vector<std::vector<uint8_t>>{kDomainKey}, wrapped)
                   .has_value());
}

}  // namespace
}  // namespace trusted_vault
