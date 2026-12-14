// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/device_bound_sessions/jwk_utils.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string_view>
#include <vector>

#include "base/containers/to_vector.h"
#include "base/json/json_reader.h"
#include "base/test/gmock_expected_support.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "components/unexportable_keys/mock_unexportable_key_service.h"
#include "components/unexportable_keys/service_error.h"
#include "components/unexportable_keys/unexportable_key_id.h"
#include "crypto/keypair.h"
#include "crypto/test_support.h"
#include "net/device_bound_sessions/test_support.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace net::device_bound_sessions {

namespace {

using ::testing::Optional;
using ::testing::Return;

constexpr uint8_t kES256Spki[] = {
    0x30, 0x59, 0x30, 0x13, 0x06, 0x07, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x02,
    0x01, 0x06, 0x08, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x03, 0x01, 0x07, 0x03,
    0x42, 0x00, 0x04, 0x85, 0xE5, 0x22, 0x74, 0x8C, 0x74, 0x18, 0x2D, 0x65,
    0x25, 0x6C, 0x44, 0x19, 0x29, 0x62, 0x03, 0x62, 0x7A, 0x35, 0x8E, 0x2E,
    0x52, 0xE6, 0x58, 0xE5, 0x06, 0x15, 0xBC, 0x1E, 0x41, 0x42, 0x15, 0x00,
    0x77, 0x6D, 0x34, 0x5A, 0x31, 0x7A, 0x6A, 0x14, 0x33, 0x6D, 0x25, 0x75,
    0x31, 0x3B, 0xB9, 0xA4, 0x69, 0x82, 0xC8, 0x04, 0x24, 0x32, 0xE3, 0x82,
    0x46, 0x7F, 0x2F, 0xB4, 0x3B, 0x46, 0x7E};

TEST(JWKUtilsTest, CreateJwkRS256) {
  auto [spki, jwk] = GetRS256SpkiAndJwkForTesting();
  ASSERT_OK_AND_ASSIGN(
      crypto::keypair::PublicKey key,
      crypto::keypair::PublicKey::FromSubjectPublicKeyInfo(spki));
  ASSERT_OK_AND_ASSIGN(
      base::DictValue expected,
      base::JSONReader::ReadDict(jwk, base::JSON_PARSE_CHROMIUM_EXTENSIONS));
  EXPECT_THAT(CreateJwk(key), Optional(std::ref(expected)));
}

TEST(JWKUtilsTest, CreateJwkES256) {
  static constexpr std::string_view kJwk = R"json({
    "kty": "EC",
    "crv": "P-256",
    "x": "heUidIx0GC1lJWxEGSliA2J6NY4uUuZY5QYVvB5BQhU",
    "y": "AHdtNFoxemoUM20ldTE7uaRpgsgEJDLjgkZ_L7Q7Rn4"})json";

  ASSERT_OK_AND_ASSIGN(
      crypto::keypair::PublicKey key,
      crypto::keypair::PublicKey::FromSubjectPublicKeyInfo(kES256Spki));
  ASSERT_OK_AND_ASSIGN(
      base::DictValue expected,
      base::JSONReader::ReadDict(kJwk, base::JSON_PARSE_CHROMIUM_EXTENSIONS));
  EXPECT_THAT(CreateJwk(key), Optional(std::ref(expected)));
}

TEST(JWKUtilsTest, CreateJwkES384) {
  static constexpr char kJwk[] = R"json({
    "kty": "EC",
    "crv": "P-384",
    "x": "sgwVNZB01JGh6ZKJftQJwbAA_jUB7qLNUZiIeicv2FODefpsvTmPn-FypKlzgvrZ",
    "y": "JFuAJQ6ccr6JPhelaFtEA7DMCcu65EFBgdpkfsGVasMO_voY1vtpnbpjwUimTiHM"})json";

  ASSERT_OK_AND_ASSIGN(
      base::DictValue expected,
      base::JSONReader::ReadDict(kJwk, base::JSON_PARSE_CHROMIUM_EXTENSIONS));
  EXPECT_THAT(CreateJwk(crypto::test::FixedEcP384PublicKeyForTesting()),
              Optional(std::ref(expected)));
}

TEST(JWKUtilsTest, CreateJwkUnsupportedKey) {
  crypto::keypair::PublicKey ed25519_key =
      crypto::keypair::PublicKey::FromPrivateKey(
          crypto::keypair::PrivateKey::GenerateEd25519());
  EXPECT_EQ(CreateJwk(ed25519_key), std::nullopt);
}

TEST(JWKUtilsTest, CreateJwkThumbprintRS256) {
  // This is the RSA example from RFC 7638.
  static constexpr uint8_t kSpki[] = {
      0x30, 0x82, 0x01, 0x22, 0x30, 0x0d, 0x06, 0x09, 0x2a, 0x86, 0x48, 0x86,
      0xf7, 0x0d, 0x01, 0x01, 0x01, 0x05, 0x00, 0x03, 0x82, 0x01, 0x0f, 0x00,
      0x30, 0x82, 0x01, 0x0a, 0x02, 0x82, 0x01, 0x01, 0x00, 0xd2, 0xfc, 0x7b,
      0x6a, 0x0a, 0x1e, 0x6c, 0x67, 0x10, 0x4a, 0xeb, 0x8f, 0x88, 0xb2, 0x57,
      0x66, 0x9b, 0x4d, 0xf6, 0x79, 0xdd, 0xad, 0x09, 0x9b, 0x5c, 0x4a, 0x6c,
      0xd9, 0xa8, 0x80, 0x15, 0xb5, 0xa1, 0x33, 0xbf, 0x0b, 0x85, 0x6c, 0x78,
      0x71, 0xb6, 0xdf, 0x00, 0x0b, 0x55, 0x4f, 0xce, 0xb3, 0xc2, 0xed, 0x51,
      0x2b, 0xb6, 0x8f, 0x14, 0x5c, 0x6e, 0x84, 0x34, 0x75, 0x2f, 0xab, 0x52,
      0xa1, 0xcf, 0xc1, 0x24, 0x40, 0x8f, 0x79, 0xb5, 0x8a, 0x45, 0x78, 0xc1,
      0x64, 0x28, 0x85, 0x57, 0x89, 0xf7, 0xa2, 0x49, 0xe3, 0x84, 0xcb, 0x2d,
      0x9f, 0xae, 0x2d, 0x67, 0xfd, 0x96, 0xfb, 0x92, 0x6c, 0x19, 0x8e, 0x07,
      0x73, 0x99, 0xfd, 0xc8, 0x15, 0xc0, 0xaf, 0x09, 0x7d, 0xde, 0x5a, 0xad,
      0xef, 0xf4, 0x4d, 0xe7, 0x0e, 0x82, 0x7f, 0x48, 0x78, 0x43, 0x24, 0x39,
      0xbf, 0xee, 0xb9, 0x60, 0x68, 0xd0, 0x47, 0x4f, 0xc5, 0x0d, 0x6d, 0x90,
      0xbf, 0x3a, 0x98, 0xdf, 0xaf, 0x10, 0x40, 0xc8, 0x9c, 0x02, 0xd6, 0x92,
      0xab, 0x3b, 0x3c, 0x28, 0x96, 0x60, 0x9d, 0x86, 0xfd, 0x73, 0xb7, 0x74,
      0xce, 0x07, 0x40, 0x64, 0x7c, 0xee, 0xea, 0xa3, 0x10, 0xbd, 0x12, 0xf9,
      0x85, 0xa8, 0xeb, 0x9f, 0x59, 0xfd, 0xd4, 0x26, 0xce, 0xa5, 0xb2, 0x12,
      0x0f, 0x4f, 0x2a, 0x34, 0xbc, 0xab, 0x76, 0x4b, 0x7e, 0x6c, 0x54, 0xd6,
      0x84, 0x02, 0x38, 0xbc, 0xc4, 0x05, 0x87, 0xa5, 0x9e, 0x66, 0xed, 0x1f,
      0x33, 0x89, 0x45, 0x77, 0x63, 0x5c, 0x47, 0x0a, 0xf7, 0x5c, 0xf9, 0x2c,
      0x20, 0xd1, 0xda, 0x43, 0xe1, 0xbf, 0xc4, 0x19, 0xe2, 0x22, 0xa6, 0xf0,
      0xd0, 0xbb, 0x35, 0x8c, 0x5e, 0x38, 0xf9, 0xcb, 0x05, 0x0a, 0xea, 0xfe,
      0x90, 0x48, 0x14, 0xf1, 0xac, 0x1a, 0xa4, 0x9c, 0xca, 0x9e, 0xa0, 0xca,
      0x83, 0x02, 0x03, 0x01, 0x00, 0x01};
  static constexpr std::string_view kJwk = R"json({
      "kty": "RSA",
      "n": "0vx7agoebGcQSuuPiLJXZptN9nndrQmbXEps2aiAFbWhM78LhWx4cbbfAAtVT86zwu1RK7aPFFxuhDR1L6tSoc_BJECPebWKRXjBZCiFV4n3oknjhMstn64tZ_2W-5JsGY4Hc5n9yBXArwl93lqt7_RN5w6Cf0h4QyQ5v-65YGjQR0_FDW2QvzqY368QQMicAtaSqzs8KJZgnYb9c7d0zgdAZHzu6qMQvRL5hajrn1n91CbOpbISD08qNLyrdkt-bFTWhAI4vMQFh6WeZu0fM4lFd2NcRwr3XPksINHaQ-G_xBniIqbw0Ls1jF44-csFCur-kEgU8awapJzKnqDKgw",
      "e": "AQAB"
  })json";
  ASSERT_OK_AND_ASSIGN(
      crypto::keypair::PublicKey key,
      crypto::keypair::PublicKey::FromSubjectPublicKeyInfo(kSpki));
  ASSERT_OK_AND_ASSIGN(
      base::DictValue expected_jwk,
      base::JSONReader::ReadDict(kJwk, base::JSON_PARSE_CHROMIUM_EXTENSIONS));
  ASSERT_THAT(CreateJwk(key), Optional(std::ref(expected_jwk)));

  static constexpr std::string_view kExpectedThumbprint =
      "NzbLsXh8uDCcd-6MNwXF4W_7noWXFZAfHkxZsRGC9Xs";
  EXPECT_THAT(CreateJwkThumbprint(key), Optional(kExpectedThumbprint));
}

TEST(JWKUtilsTest, CreateJwkThumbprintES256) {
  ASSERT_OK_AND_ASSIGN(
      crypto::keypair::PublicKey key,
      crypto::keypair::PublicKey::FromSubjectPublicKeyInfo(kES256Spki));

  static constexpr std::string_view kExpectedThumbprint =
      "_ECzPdFweUQepHljFjcCo0Oy5mhyMgyP5_DqdNhevXk";
  EXPECT_THAT(CreateJwkThumbprint(key), Optional(kExpectedThumbprint));
}

TEST(JWKUtilsTest, CreateJwkThumbprintES384) {
  static constexpr char kExpectedThumbprint[] =
      "j2ZcywBglI2VzPUv9VfUNVnREQecLKD1SzDHkc9VV3U";
  EXPECT_EQ(CreateJwkThumbprint(crypto::test::FixedEcP384PublicKeyForTesting()),
            kExpectedThumbprint);
}

TEST(JWKUtilsTest, CreateJwkThumbprintUnsupportedKey) {
  crypto::keypair::PublicKey ed25519_key =
      crypto::keypair::PublicKey::FromPrivateKey(
          crypto::keypair::PrivateKey::GenerateEd25519());
  EXPECT_EQ(CreateJwkThumbprint(ed25519_key), std::nullopt);
}

TEST(JWKUtilsTest, GetJwkThumbprintES256) {
  unexportable_keys::MockUnexportableKeyService key_service;
  unexportable_keys::UnexportableSigningKeyId key_id;
  EXPECT_CALL(key_service, GetSubjectPublicKeyInfo(key_id))
      .WillOnce(Return(base::ToVector(kES256Spki)));

  static constexpr std::string_view kExpectedThumbprint =
      "_ECzPdFweUQepHljFjcCo0Oy5mhyMgyP5_DqdNhevXk";
  EXPECT_THAT(GetJwkThumbprint(key_service, key_id),
              Optional(kExpectedThumbprint));
}

TEST(JWKUtilsTest, GetJwkThumbprintKeyNotFound) {
  unexportable_keys::MockUnexportableKeyService key_service;
  unexportable_keys::UnexportableSigningKeyId key_id;
  EXPECT_CALL(key_service, GetSubjectPublicKeyInfo(key_id))
      .WillOnce(Return(
          base::unexpected(unexportable_keys::ServiceError::kKeyNotFound)));

  EXPECT_EQ(GetJwkThumbprint(key_service, key_id), std::nullopt);
}

TEST(JWKUtilsTest, GetJwkThumbprintInvalidSpki) {
  unexportable_keys::MockUnexportableKeyService key_service;
  unexportable_keys::UnexportableSigningKeyId key_id;
  EXPECT_CALL(key_service, GetSubjectPublicKeyInfo(key_id))
      .WillOnce(Return(std::vector<uint8_t>{0x30, 0x00}));

  EXPECT_EQ(GetJwkThumbprint(key_service, key_id), std::nullopt);
}

}  // namespace

}  // namespace net::device_bound_sessions
