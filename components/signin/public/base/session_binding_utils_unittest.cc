// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/signin/public/base/session_binding_utils.h"

#include <optional>
#include <string_view>

#include "base/base64url.h"
#include "base/containers/span.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/strings/string_split.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "base/types/optional_util.h"
#include "base/value_iterators.h"
#include "base/values.h"
#include "components/signin/public/base/hybrid_encryption_key.h"
#include "components/signin/public/base/hybrid_encryption_key_test_utils.h"
#include "components/signin/public/base/session_binding_test_utils.h"
#include "components/signin/public/base/signin_switches.h"
#include "crypto/sign.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

using testing::ElementsAre;

namespace signin {

namespace {

base::Value Base64UrlEncodedJsonToValue(std::string_view input) {
  std::string json;
  EXPECT_TRUE(base::Base64UrlDecode(
      input, base::Base64UrlDecodePolicy::DISALLOW_PADDING, &json));
  std::optional<base::Value> result =
      base::JSONReader::Read(json, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  EXPECT_TRUE(result.has_value());
  return std::move(*result);
}

}  // namespace

TEST(SessionBindingUtilsTest, ParseSignatureAlgorithm) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      switches::kEnableChromeRefreshTokenBindingEs384);
  using enum crypto::sign::SignatureKind;
  EXPECT_EQ(ParseSignatureAlgorithm("ES256"), ECDSA_SHA256);
  EXPECT_EQ(ParseSignatureAlgorithm("RS256"), RSA_PKCS1_SHA256);
  EXPECT_EQ(ParseSignatureAlgorithm("ES384"), std::nullopt);
  EXPECT_EQ(ParseSignatureAlgorithm("RS384"), std::nullopt);
  EXPECT_EQ(ParseSignatureAlgorithm("PS256"), std::nullopt);
  EXPECT_EQ(ParseSignatureAlgorithm("Ed25519"), std::nullopt);
  EXPECT_EQ(ParseSignatureAlgorithm("ML-DSA-65"), std::nullopt);
  EXPECT_EQ(ParseSignatureAlgorithm("es256"), std::nullopt);
  EXPECT_EQ(ParseSignatureAlgorithm("WAT1"), std::nullopt);
  EXPECT_EQ(ParseSignatureAlgorithm(""), std::nullopt);
}

TEST(SessionBindingUtilsTest, ParseSignatureAlgorithmList) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      switches::kEnableChromeRefreshTokenBindingEs384);
  using enum crypto::sign::SignatureKind;
  EXPECT_THAT(ParseSignatureAlgorithmList("ES256 RS256"),
              ElementsAre(ECDSA_SHA256, RSA_PKCS1_SHA256));
  // Extra whitespace is ignored.
  EXPECT_THAT(ParseSignatureAlgorithmList("   ES256      RS256   "),
              ElementsAre(ECDSA_SHA256, RSA_PKCS1_SHA256));
  // Order is preserved.
  EXPECT_THAT(ParseSignatureAlgorithmList("RS256 ES256"),
              ElementsAre(RSA_PKCS1_SHA256, ECDSA_SHA256));
  // Unknown and unsupported algorithms are skipped.
  EXPECT_THAT(ParseSignatureAlgorithmList("WAT1 ES256 ES384 WAT2 RS256 WAT3"),
              ElementsAre(ECDSA_SHA256, RSA_PKCS1_SHA256));
  EXPECT_THAT(ParseSignatureAlgorithmList("ES384"), ElementsAre());
  // Algorithm names are case-sensitive.
  EXPECT_THAT(ParseSignatureAlgorithmList("es256 rs256"), ElementsAre());
  EXPECT_THAT(ParseSignatureAlgorithmList(""), ElementsAre());
  // All unknown -- empty result.
  EXPECT_THAT(ParseSignatureAlgorithmList("WAT1 WAT2 WAT3"), ElementsAre());
}

TEST(SessionBindingUtilsTest, ParseSignatureAlgorithmEs384Enabled) {
  base::test::ScopedFeatureList feature_list{
      switches::kEnableChromeRefreshTokenBindingEs384};
  using enum crypto::sign::SignatureKind;
  EXPECT_EQ(ParseSignatureAlgorithm("ES256"), ECDSA_SHA256);
  EXPECT_EQ(ParseSignatureAlgorithm("ES384"), ECDSA_SHA384);
  EXPECT_EQ(ParseSignatureAlgorithm("RS256"), RSA_PKCS1_SHA256);
  EXPECT_EQ(ParseSignatureAlgorithm("es384"), std::nullopt);
}

TEST(SessionBindingUtilsTest, ParseSignatureAlgorithmListEs384Enabled) {
  base::test::ScopedFeatureList feature_list{
      switches::kEnableChromeRefreshTokenBindingEs384};
  using enum crypto::sign::SignatureKind;
  EXPECT_THAT(ParseSignatureAlgorithmList("WAT1 ES384 ES256 WAT2 RS256 WAT3"),
              ElementsAre(ECDSA_SHA384, ECDSA_SHA256, RSA_PKCS1_SHA256));
  EXPECT_THAT(ParseSignatureAlgorithmList("ES384"), ElementsAre(ECDSA_SHA384));
  EXPECT_THAT(ParseSignatureAlgorithmList("es384"), ElementsAre());
}

TEST(SessionBindingUtilsTest,
     CreateKeyRegistrationHeaderAndPayloadForTokenBinding) {
  std::optional<std::string> result =
      CreateKeyRegistrationHeaderAndPayloadForTokenBinding(
          "test_client_id", TokenBindingAuthCode("test_auth_code"),
          GURL("https://accounts.google.com/RegisterKey"),
          crypto::sign::ECDSA_SHA256, std::vector<uint8_t>({1, 2, 3}),
          base::Time::UnixEpoch() + base::Days(200) + base::Milliseconds(123));
  ASSERT_TRUE(result.has_value());

  std::vector<std::string_view> header_and_payload = base::SplitStringPiece(
      *result, ".", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
  ASSERT_EQ(header_and_payload.size(), 2U);
  base::Value actual_header =
      Base64UrlEncodedJsonToValue(header_and_payload[0]);
  base::Value actual_payload =
      Base64UrlEncodedJsonToValue(header_and_payload[1]);

  base::DictValue expected_header =
      base::DictValue().Set("alg", "ES256").Set("typ", "jwt");
  base::DictValue expected_payload =
      base::DictValue()
          .Set("sub", "test_client_id")
          .Set("aud", "https://accounts.google.com/RegisterKey")
          // Base64UrlEncode(SHA256("test_auth_code"));
          .Set("jti", "TQurqawiFBU95_obuobFjt-aOhaU14_YdtMTCEjyTkM")
          .Set("iat", 17280000)
          .Set("key", base::DictValue()
                          .Set("kty",
                               "accounts.google.com/.well-known/kty/"
                               "SubjectPublicKeyInfo")
                          .Set("SubjectPublicKeyInfo", "AQID"));

  EXPECT_EQ(actual_header, expected_header);
  EXPECT_EQ(actual_payload, expected_payload);
}

TEST(SessionBindingUtilsTest,
     CreateKeyRegistrationHeaderAndPayloadForTokenBindingWithChallenge) {
  std::optional<std::string> result =
      CreateKeyRegistrationHeaderAndPayloadForTokenBinding(
          "test_client_id", TokenBindingChallenge("test_challenge"),
          GURL("https://accounts.google.com/RegisterKey"),
          crypto::sign::ECDSA_SHA256, std::vector<uint8_t>({1, 2, 3}),
          base::Time::UnixEpoch() + base::Days(200) + base::Milliseconds(123));
  ASSERT_TRUE(result.has_value());

  std::vector<std::string_view> header_and_payload = base::SplitStringPiece(
      *result, ".", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
  ASSERT_EQ(header_and_payload.size(), 2U);
  base::Value actual_header =
      Base64UrlEncodedJsonToValue(header_and_payload[0]);
  base::Value actual_payload =
      Base64UrlEncodedJsonToValue(header_and_payload[1]);

  base::DictValue expected_header =
      base::DictValue().Set("alg", "ES256").Set("typ", "jwt");
  base::DictValue expected_payload =
      base::DictValue()
          .Set("sub", "test_client_id")
          .Set("aud", "https://accounts.google.com/RegisterKey")
          .Set("jti", "test_challenge")
          .Set("iat", 17280000)
          .Set("key", base::DictValue()
                          .Set("kty",
                               "accounts.google.com/.well-known/kty/"
                               "SubjectPublicKeyInfo")
                          .Set("SubjectPublicKeyInfo", "AQID"));

  EXPECT_EQ(actual_header, expected_header);
  EXPECT_EQ(actual_payload, expected_payload);
}

TEST(SessionBindingUtilsTest,
     CreateKeyRegistrationHeaderAndPayloadForTokenBindingStripsUrl) {
  std::optional<std::string> result =
      CreateKeyRegistrationHeaderAndPayloadForTokenBinding(
          "test_client_id", TokenBindingAuthCode("test_auth_code"),
          GURL("https://accounts.google.com/RegisterKey?a=b#c"),
          crypto::sign::ECDSA_SHA256, std::vector<uint8_t>({1, 2, 3}),
          base::Time::UnixEpoch() + base::Days(200) + base::Milliseconds(123));
  ASSERT_TRUE(result.has_value());

  std::vector<std::string_view> header_and_payload = base::SplitStringPiece(
      *result, ".", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
  ASSERT_EQ(header_and_payload.size(), 2U);
  base::Value actual_payload =
      Base64UrlEncodedJsonToValue(header_and_payload[1]);

  EXPECT_EQ(*actual_payload.GetDict().FindString("aud"),
            "https://accounts.google.com/RegisterKey");
}

TEST(SessionBindingUtilsTest,
     CreateKeyRegistrationHeaderAndPayloadForSessionBinding) {
  std::optional<std::string> result =
      CreateKeyRegistrationHeaderAndPayloadForSessionBinding(
          "test_challenge", GURL("https://accounts.google.com/RegisterKey"),
          crypto::sign::RSA_PKCS1_SHA256, std::vector<uint8_t>({1, 2, 3}),
          base::Time::UnixEpoch() + base::Days(200) + base::Milliseconds(123));
  ASSERT_TRUE(result.has_value());

  std::vector<std::string_view> header_and_payload = base::SplitStringPiece(
      *result, ".", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
  ASSERT_EQ(header_and_payload.size(), 2U);
  base::Value actual_header =
      Base64UrlEncodedJsonToValue(header_and_payload[0]);
  base::Value actual_payload =
      Base64UrlEncodedJsonToValue(header_and_payload[1]);

  base::DictValue expected_header =
      base::DictValue().Set("alg", "RS256").Set("typ", "jwt");
  base::DictValue expected_payload =
      base::DictValue()
          .Set("aud", "https://accounts.google.com/RegisterKey")
          .Set("jti", "test_challenge")
          .Set("iat", 17280000)
          .Set("key", base::DictValue()
                          .Set("kty",
                               "accounts.google.com/.well-known/kty/"
                               "SubjectPublicKeyInfo")
                          .Set("SubjectPublicKeyInfo", "AQID"));

  EXPECT_EQ(actual_header, expected_header);
  EXPECT_EQ(actual_payload, expected_payload);
}

TEST(SessionBindingUtilsTest,
     CreateKeyRegistrationHeaderAndPayloadForSessionBindingStripsUrl) {
  std::optional<std::string> result =
      CreateKeyRegistrationHeaderAndPayloadForSessionBinding(
          "test_challenge",
          GURL("https://accounts.google.com/RegisterKey?a=b#c"),
          crypto::sign::RSA_PKCS1_SHA256, std::vector<uint8_t>({1, 2, 3}),
          base::Time::UnixEpoch() + base::Days(200) + base::Milliseconds(123));
  ASSERT_TRUE(result.has_value());

  std::vector<std::string_view> header_and_payload = base::SplitStringPiece(
      *result, ".", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
  ASSERT_EQ(header_and_payload.size(), 2U);
  base::Value actual_payload =
      Base64UrlEncodedJsonToValue(header_and_payload[1]);

  EXPECT_EQ(*actual_payload.GetDict().FindString("aud"),
            "https://accounts.google.com/RegisterKey");
}

class SessionBindingUtilsEphemeralKeyParamTest
    : public testing::TestWithParam<bool> {
 public:
  bool UseEphemeralKey() { return GetParam(); }
};

TEST_P(SessionBindingUtilsEphemeralKeyParamTest,
       CreateKeyAssertionHeaderAndPayload) {
  std::optional<HybridEncryptionKey> ephemeral_key;
  if (UseEphemeralKey()) {
    ephemeral_key = CreateHybridEncryptionKeyForTesting();
  }
  std::optional<std::string> result = CreateKeyAssertionHeaderAndPayload(
      crypto::sign::ECDSA_SHA256, std::vector<uint8_t>({1, 2, 3}),
      "test_client_id", "test_challenge",
      GURL("https://accounts.google.com/VerifyKey"), "test_namespace",
      ephemeral_key.has_value() ? ephemeral_key->ExportPublicKey()
                                : std::string_view());
  ASSERT_TRUE(result.has_value());

  std::vector<std::string_view> header_and_payload = base::SplitStringPiece(
      *result, ".", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
  ASSERT_EQ(header_and_payload.size(), 2U);
  base::Value actual_header =
      Base64UrlEncodedJsonToValue(header_and_payload[0]);
  base::Value actual_payload =
      Base64UrlEncodedJsonToValue(header_and_payload[1]);

  base::DictValue expected_header =
      base::DictValue()
          .Set("alg", "ES256")
          .Set("typ", "jwt")
          .Set("schema", "DEVICE_BOUND_SESSION_CREDENTIALS_ASSERTION");
  base::DictValue expected_payload =
      base::DictValue()
          .Set("sub", "test_client_id")
          .Set("aud", "https://accounts.google.com/VerifyKey")
          .Set("jti", "test_challenge")
          // Base64UrlEncode(SHA256(public_key));
          .Set("iss", "A5BYxvLAy0ksUzsKTRTvd8wPeKvMztUofYShogEc-4E")
          .Set("namespace", "test_namespace");
  if (UseEphemeralKey()) {
    expected_payload.Set(
        "ephemeral_key",
        base::DictValue()
            .Set(
                "kty",
                "type.googleapis.com/google.crypto.tink.EciesAeadHkdfPublicKey")
            .Set("TinkKeysetPublicKeyInfo",
                 base::Base64UrlEncode(
                     ephemeral_key->ExportPublicKey(),
                     base::Base64UrlEncodePolicy::OMIT_PADDING)));
  }

  EXPECT_EQ(actual_header, expected_header);
  EXPECT_EQ(actual_payload, expected_payload);
}

TEST(SessionBindingUtilsTest, CreateKeyAssertionHeaderAndPayloadStripsUrl) {
  std::optional<std::string> result = CreateKeyAssertionHeaderAndPayload(
      crypto::sign::ECDSA_SHA256, std::vector<uint8_t>({1, 2, 3}),
      "test_client_id", "test_challenge",
      GURL("https://accounts.google.com/VerifyKey?a=b#c"), "test_namespace",
      /*ephemeral_public_key=*/std::string_view());
  ASSERT_TRUE(result.has_value());

  std::vector<std::string_view> header_and_payload = base::SplitStringPiece(
      *result, ".", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
  ASSERT_EQ(header_and_payload.size(), 2U);
  base::Value actual_payload =
      Base64UrlEncodedJsonToValue(header_and_payload[1]);

  EXPECT_EQ(*actual_payload.GetDict().FindString("aud"),
            "https://accounts.google.com/VerifyKey");
}

INSTANTIATE_TEST_SUITE_P(,
                         SessionBindingUtilsEphemeralKeyParamTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "WithEphemeralKey"
                                             : "WithoutEphemeralKey";
                         });

TEST(SessionBindingUtilsTest, DecryptValueWithEphemeralKey) {
  static constexpr std::string_view kValue = "test_value";
  HybridEncryptionKey key = CreateHybridEncryptionKeyForTesting();
  std::string encrypted_value = EncryptValueWithEphemeralKey(key, "test_value");
  EXPECT_EQ(DecryptValueWithEphemeralKey(key, encrypted_value), kValue);
}

TEST(SessionBindingUtilsTest, DecryptValueWithEphemeralKeyFailure) {
  static constexpr std::string_view kBogusEncryptedValue = "abcdef";
  HybridEncryptionKey key = CreateHybridEncryptionKeyForTesting();
  EXPECT_TRUE(DecryptValueWithEphemeralKey(key, kBogusEncryptedValue).empty());
}

}  // namespace signin
