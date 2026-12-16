// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/device_bound_sessions/session_binding_utils.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base64url.h"
#include "base/containers/span.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/strings/strcat.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "base/value_iterators.h"
#include "base/values.h"
#include "crypto/ecdsa_utils.h"
#include "crypto/keypair.h"
#include "crypto/sign.h"
#include "crypto/subtle_passkey.h"
#include "crypto/test_support.h"
#include "net/base/features.h"
#include "net/device_bound_sessions/test_support.h"
#include "net/http/structured_headers.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/strings/str_format.h"
#include "third_party/boringssl/src/include/openssl/evp.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace net::device_bound_sessions {

namespace {

using ::testing::ElementsAre;
using ::testing::Eq;
using ::testing::Pointee;
using ::testing::SizeIs;

using enum crypto::AttestationStatement::Format;
using enum crypto::sign::SignatureKind;

constexpr auto kValidDerSignature = std::to_array<uint8_t>(
    {0x30, 0x45, 0x02, 0x20, 0x74, 0xa0, 0x6f, 0x6b, 0x2b, 0x0e, 0x82, 0x0e,
     0x03, 0x3b, 0x6e, 0x98, 0xfc, 0x89, 0x9c, 0xf3, 0x30, 0xb5, 0x56, 0xd3,
     0x29, 0x89, 0xb5, 0x82, 0x33, 0x5f, 0x9d, 0x97, 0xfb, 0x65, 0x64, 0x90,
     0x02, 0x21, 0x00, 0xbc, 0xb5, 0xee, 0x42, 0xe2, 0x5a, 0x87, 0xae, 0x21,
     0x18, 0xda, 0x7e, 0x68, 0x65, 0x30, 0xbe, 0xe5, 0x69, 0x3d, 0xc5, 0x5f,
     0xd5, 0x62, 0x45, 0x3e, 0x8d, 0x0b, 0x05, 0x1a, 0x33, 0x79, 0x8d});
constexpr auto kValidP256Spki = std::to_array<uint8_t>(
    {0x30, 0x59, 0x30, 0x13, 0x06, 0x07, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02,
     0x01, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x03, 0x01, 0x07, 0x03,
     0x42, 0x00, 0x04, 0xc3, 0xee, 0x3a, 0x2c, 0x33, 0x80, 0x07, 0x2b, 0x9b,
     0x2a, 0x59, 0xfe, 0xd2, 0xca, 0xda, 0x65, 0x12, 0x18, 0x06, 0xe2, 0x2c,
     0x4f, 0x4f, 0x8a, 0x25, 0xe7, 0x40, 0xfc, 0x3e, 0x54, 0xd7, 0x5d, 0x86,
     0xc2, 0x00, 0x29, 0x8e, 0x6d, 0xfc, 0x16, 0x11, 0xd1, 0x85, 0xee, 0xdb,
     0xdb, 0x3c, 0x26, 0x61, 0xb0, 0xeb, 0x04, 0x41, 0xf7, 0xfd, 0x57, 0xc9,
     0x0d, 0x08, 0x11, 0x2e, 0x9a, 0xe7, 0x1c});

base::Value Base64UrlEncodedJsonToValue(std::string_view input) {
  std::string json;
  EXPECT_TRUE(base::Base64UrlDecode(
      input, base::Base64UrlDecodePolicy::DISALLOW_PADDING, &json));
  std::optional<base::Value> result =
      base::JSONReader::Read(json, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  EXPECT_TRUE(result.has_value());
  return std::move(*result);
}

// Signs with `private_key` and expects `AppendSignatureToHeaderAndPayload()` to
// turn the DER signature into `r || s`, each `coordinate_size` bytes long.
void ExpectEcdsaSignatureIsAppendedAsRaw(
    crypto::sign::SignatureKind kind,
    const crypto::keypair::PrivateKey& private_key,
    size_t coordinate_size) {
  static constexpr std::string_view kHeaderAndPayload = "abc.efg";
  const crypto::keypair::PublicKey public_key =
      crypto::keypair::PublicKey::FromPrivateKey(private_key);
  const std::vector<uint8_t> der_signature = crypto::sign::Sign(
      kind, private_key, base::as_byte_span(kHeaderAndPayload));

  ASSERT_OK_AND_ASSIGN(std::string result,
                       AppendSignatureToHeaderAndPayload(
                           kHeaderAndPayload, kind,
                           public_key.ToSubjectPublicKeyInfo(), der_signature));
  ASSERT_OK_AND_ASSIGN(
      std::string_view encoded_signature,
      base::RemovePrefix(result, base::StrCat({kHeaderAndPayload, "."})));
  ASSERT_OK_AND_ASSIGN(
      std::vector<uint8_t> raw_signature,
      base::Base64UrlDecode(encoded_signature,
                            base::Base64UrlDecodePolicy::DISALLOW_PADDING));

  // The raw signature still verifies once converted back to DER.
  EXPECT_THAT(raw_signature, SizeIs(2 * coordinate_size));
  ASSERT_OK_AND_ASSIGN(
      std::vector<uint8_t> round_tripped_signature,
      crypto::ConvertEcdsaRawSignatureToDer(public_key, raw_signature));
  EXPECT_TRUE(crypto::sign::Verify(kind, public_key,
                                   base::as_byte_span(kHeaderAndPayload),
                                   round_tripped_signature));
}

}  // namespace

class SessionBindingUtilsTest : public testing::TestWithParam<bool> {
 public:
  SessionBindingUtilsTest() {
    scoped_feature_list_.InitWithFeatureState(
        features::kDeviceBoundSessionsIncludeAudienceClaim,
        IsAudienceClaimEnabled());
  }

  bool IsAudienceClaimEnabled() const { return GetParam(); }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All, SessionBindingUtilsTest, testing::Bool());

TEST_P(SessionBindingUtilsTest, CreateKeyRegistrationHeaderAndPayload) {
  auto [spki, jwk] = GetRS256SpkiAndJwkForTesting();

  std::optional<std::string> result = CreateKeyRegistrationHeaderAndPayload(
      "test_challenge", RSA_PKCS1_SHA256, spki,
      GURL("https://example.com/register"),
      /*authorization=*/"auth");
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
          .Set("alg", "RS256")
          .Set("typ", "dbsc+jwt")
          .Set("jwk",
               base::JSONReader::Read(jwk, base::JSON_PARSE_CHROMIUM_EXTENSIONS)
                   .value());
  base::DictValue expected_payload = base::DictValue()
                                         .Set("jti", "test_challenge")
                                         .Set("authorization", "auth");
  if (IsAudienceClaimEnabled()) {
    expected_payload.Set("aud", "https://example.com/register");
  }

  EXPECT_EQ(actual_header, expected_header);
  EXPECT_EQ(actual_payload, expected_payload);
}

TEST_P(SessionBindingUtilsTest,
       CreateKeyRegistrationHeaderAndPayloadWithNullAuth) {
  auto [spki, jwk] = GetRS256SpkiAndJwkForTesting();

  std::optional<std::string> result = CreateKeyRegistrationHeaderAndPayload(
      "test_challenge", RSA_PKCS1_SHA256, spki,
      GURL("https://example.com/register"),
      /*authorization=*/std::nullopt);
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
          .Set("alg", "RS256")
          .Set("typ", "dbsc+jwt")
          .Set("jwk",
               base::JSONReader::Read(jwk, base::JSON_PARSE_CHROMIUM_EXTENSIONS)
                   .value());
  base::DictValue expected_payload =
      base::DictValue().Set("jti", "test_challenge");
  if (IsAudienceClaimEnabled()) {
    expected_payload.Set("aud", "https://example.com/register");
  }

  EXPECT_EQ(actual_header, expected_header);
  EXPECT_EQ(actual_payload, expected_payload);
}

TEST_P(SessionBindingUtilsTest,
       CreateKeyRegistrationHeaderAndPayloadWithNullChallenge) {
  auto [spki, jwk] = GetRS256SpkiAndJwkForTesting();

  std::optional<std::string> result = CreateKeyRegistrationHeaderAndPayload(
      /*challenge=*/std::nullopt, RSA_PKCS1_SHA256, spki,
      GURL("https://example.com/register"), "authorization");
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
          .Set("alg", "RS256")
          .Set("typ", "dbsc+jwt")
          .Set("jwk",
               base::JSONReader::Read(jwk, base::JSON_PARSE_CHROMIUM_EXTENSIONS)
                   .value());
  base::DictValue expected_payload =
      base::DictValue().Set("authorization", "authorization");
  if (IsAudienceClaimEnabled()) {
    expected_payload.Set("aud", "https://example.com/register");
  }

  EXPECT_EQ(actual_header, expected_header);
  EXPECT_EQ(actual_payload, expected_payload);
}

TEST_P(SessionBindingUtilsTest,
       CreateKeyRegistrationHeaderAndPayloadWithInvalidUrl) {
  auto [spki, jwk] = GetRS256SpkiAndJwkForTesting();

  std::optional<std::string> result = CreateKeyRegistrationHeaderAndPayload(
      "test_challenge", RSA_PKCS1_SHA256, spki, GURL(), "authorization");
  ASSERT_TRUE(result.has_value());

  std::vector<std::string_view> header_and_payload = base::SplitStringPiece(
      *result, ".", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
  ASSERT_EQ(header_and_payload.size(), 2U);
  base::Value actual_payload =
      Base64UrlEncodedJsonToValue(header_and_payload[1]);

  base::DictValue expected_payload = base::DictValue()
                                         .Set("jti", "test_challenge")
                                         .Set("authorization", "authorization");

  EXPECT_EQ(actual_payload, expected_payload);
}

TEST_P(SessionBindingUtilsTest,
       CreateKeyRegistrationHeaderAndPayload_StripsQueryAndFragment) {
  auto [spki, jwk] = GetRS256SpkiAndJwkForTesting();

  std::optional<std::string> result = CreateKeyRegistrationHeaderAndPayload(
      "test_challenge", RSA_PKCS1_SHA256, spki,
      GURL("https://example.com/register?foo=bar#fragment"), "authorization");
  ASSERT_TRUE(result.has_value());

  std::vector<std::string_view> header_and_payload = base::SplitStringPiece(
      *result, ".", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
  ASSERT_EQ(header_and_payload.size(), 2U);
  base::Value actual_payload =
      Base64UrlEncodedJsonToValue(header_and_payload[1]);

  base::DictValue expected_payload = base::DictValue()
                                         .Set("jti", "test_challenge")
                                         .Set("authorization", "authorization");
  if (IsAudienceClaimEnabled()) {
    expected_payload.Set("aud", "https://example.com/register");
  }

  EXPECT_EQ(actual_payload, expected_payload);
}

TEST_P(SessionBindingUtilsTest,
       CreateKeyRegistrationHeaderAndPayload_InvalidSpki) {
  EXPECT_EQ(CreateKeyRegistrationHeaderAndPayload(
                "test_challenge", RSA_PKCS1_SHA256,
                /*pubkey_spki=*/std::vector<uint8_t>({1, 2, 3}),
                GURL("https://example.com/register"), "authorization"),
            std::nullopt);
}

TEST_P(SessionBindingUtilsTest,
       CreateKeyRegistrationHeaderAndPayload_AlgorithmMismatch) {
  auto [rsa_spki, jwk] = GetRS256SpkiAndJwkForTesting();

  EXPECT_EQ(CreateKeyRegistrationHeaderAndPayload(
                "test_challenge", ECDSA_SHA256, rsa_spki,
                GURL("https://example.com/register"), "authorization"),
            std::nullopt);
  EXPECT_EQ(CreateKeyRegistrationHeaderAndPayload(
                "test_challenge", RSA_PKCS1_SHA256, kValidP256Spki,
                GURL("https://example.com/register"), "authorization"),
            std::nullopt);

  // An EC key on the wrong curve for the algorithm is a mismatch too.
  EXPECT_EQ(CreateKeyRegistrationHeaderAndPayload(
                "test_challenge", ECDSA_SHA256,
                crypto::test::FixedEcP384PublicKeyForTesting()
                    .ToSubjectPublicKeyInfo(),
                GURL("https://example.com/register"), "authorization"),
            std::nullopt);
  EXPECT_EQ(CreateKeyRegistrationHeaderAndPayload(
                "test_challenge", ECDSA_SHA384, kValidP256Spki,
                GURL("https://example.com/register"), "authorization"),
            std::nullopt);
}

TEST_P(SessionBindingUtilsTest, CreateKeyRefreshHeaderAndPayload) {
  std::optional<std::string> result = CreateKeyRefreshHeaderAndPayload(
      "test_challenge", RSA_PKCS1_SHA256, GURL("https://example.com/refresh"));
  ASSERT_TRUE(result.has_value());

  std::vector<std::string_view> header_and_payload = base::SplitStringPiece(
      *result, ".", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
  ASSERT_EQ(header_and_payload.size(), 2U);
  base::Value actual_header =
      Base64UrlEncodedJsonToValue(header_and_payload[0]);
  base::Value actual_payload =
      Base64UrlEncodedJsonToValue(header_and_payload[1]);

  base::DictValue expected_header =
      base::DictValue().Set("alg", "RS256").Set("typ", "dbsc+jwt");
  base::DictValue expected_payload =
      base::DictValue().Set("jti", "test_challenge");
  if (IsAudienceClaimEnabled()) {
    expected_payload.Set("aud", "https://example.com/refresh");
  }

  EXPECT_EQ(actual_header, expected_header);
  EXPECT_EQ(actual_payload, expected_payload);
}

TEST_P(SessionBindingUtilsTest,
       CreateKeyRefreshHeaderAndPayloadWithInvalidUrl) {
  std::optional<std::string> result = CreateKeyRefreshHeaderAndPayload(
      "test_challenge", RSA_PKCS1_SHA256, GURL());
  ASSERT_TRUE(result.has_value());

  std::vector<std::string_view> header_and_payload = base::SplitStringPiece(
      *result, ".", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
  ASSERT_EQ(header_and_payload.size(), 2U);
  base::Value actual_payload =
      Base64UrlEncodedJsonToValue(header_and_payload[1]);

  base::DictValue expected_payload =
      base::DictValue().Set("jti", "test_challenge");

  EXPECT_EQ(actual_payload, expected_payload);
}

TEST_P(SessionBindingUtilsTest,
       CreateKeyRefreshHeaderAndPayload_StripsQueryAndFragment) {
  std::optional<std::string> result = CreateKeyRefreshHeaderAndPayload(
      "test_challenge", RSA_PKCS1_SHA256,
      GURL("https://example.com/refresh?query=1#frag"));
  ASSERT_TRUE(result.has_value());

  std::vector<std::string_view> header_and_payload = base::SplitStringPiece(
      *result, ".", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
  ASSERT_EQ(header_and_payload.size(), 2U);
  base::Value actual_payload =
      Base64UrlEncodedJsonToValue(header_and_payload[1]);

  base::DictValue expected_payload =
      base::DictValue().Set("jti", "test_challenge");
  if (IsAudienceClaimEnabled()) {
    expected_payload.Set("aud", "https://example.com/refresh");
  }

  EXPECT_EQ(actual_payload, expected_payload);
}

TEST_P(
    SessionBindingUtilsTest,
    CreateKeyRefreshHeaderAndPayload_DifferentAudienceProducesDifferentPayload) {
  std::optional<std::string> result_rp_a = CreateKeyRefreshHeaderAndPayload(
      "shared_challenge", RSA_PKCS1_SHA256,
      GURL("https://rp-a.example.com/refresh"));
  std::optional<std::string> result_rp_b = CreateKeyRefreshHeaderAndPayload(
      "shared_challenge", RSA_PKCS1_SHA256,
      GURL("https://rp-b.example.com/refresh"));

  ASSERT_TRUE(result_rp_a.has_value());
  ASSERT_TRUE(result_rp_b.has_value());
  if (IsAudienceClaimEnabled()) {
    EXPECT_NE(*result_rp_a, *result_rp_b);
  } else {
    EXPECT_EQ(*result_rp_a, *result_rp_b);
  }
}

TEST_P(SessionBindingUtilsTest, AppendSignatureToHeaderAndPayload) {
  // Only ECDSA signatures are re-encoded. All other kinds are appended as is.
  for (const crypto::sign::SignatureKind kind :
       {RSA_PKCS1_SHA256, RSA_PKCS1_SHA384, RSA_PKCS1_SHA512, RSA_PSS_SHA256,
        RSA_PSS_SHA384, RSA_PSS_SHA512, ED25519, MLDSA_44, MLDSA_65,
        MLDSA_87}) {
    SCOPED_TRACE(std::to_underlying(kind));
    EXPECT_EQ(AppendSignatureToHeaderAndPayload(
                  "abc.efg", kind,
                  /*pubkey_spki=*/{}, std::vector<uint8_t>({1, 2, 3})),
              "abc.efg.AQID");
  }
}

TEST_P(SessionBindingUtilsTest,
       AppendSignatureToHeaderAndPayloadNoJoseAlgorithm) {
  EXPECT_EQ(AppendSignatureToHeaderAndPayload("abc.efg", RSA_PKCS1_SHA1,
                                              /*pubkey_spki=*/{},
                                              std::vector<uint8_t>({1, 2, 3})),
            std::nullopt);
  EXPECT_EQ(AppendSignatureToHeaderAndPayload(
                "abc.efg", ECDSA_SHA1, kValidP256Spki, kValidDerSignature),
            std::nullopt);
}

TEST_P(SessionBindingUtilsTest,
       AppendSignatureToHeaderAndPayloadValidECDSASignature) {
  constexpr std::string_view kRawSignatureBase64UrlEncoded =
      "dKBvaysOgg4DO26Y_Imc8zC1VtMpibWCM1-dl_tlZJC8te5C4lqHriEY2n5oZTC-5Wk9xV_"
      "VYkU-jQsFGjN5jQ";

  std::optional<std::string> result = AppendSignatureToHeaderAndPayload(
      "abc.efg", ECDSA_SHA256, kValidP256Spki, kValidDerSignature);
  EXPECT_EQ(result, base::StrCat({"abc.efg.", kRawSignatureBase64UrlEncoded}));
}

TEST_P(SessionBindingUtilsTest,
       AppendSignatureToHeaderAndPayloadValidEs384Signature) {
  ExpectEcdsaSignatureIsAppendedAsRaw(
      ECDSA_SHA384, crypto::test::FixedEcP384PrivateKeyForTesting(),
      /*coordinate_size=*/48);
}

TEST_P(SessionBindingUtilsTest,
       AppendSignatureToHeaderAndPayloadValidEs512Signature) {
  // `crypto::keypair` has no P-521 key generation.
  bssl::UniquePtr<EVP_PKEY> pkey(
      EVP_PKEY_generate_from_alg(EVP_pkey_ec_p521()));
  ASSERT_TRUE(pkey);
  ExpectEcdsaSignatureIsAppendedAsRaw(
      ECDSA_SHA512,
      crypto::keypair::PrivateKey(std::move(pkey),
                                  crypto::SubtlePassKey::ForTesting()),
      /*coordinate_size=*/66);
}

TEST_P(SessionBindingUtilsTest,
       AppendSignatureToHeaderAndPayloadInvalidECDSASignature) {
  std::optional<std::string> result = AppendSignatureToHeaderAndPayload(
      "abc.efg", ECDSA_SHA256, kValidP256Spki,
      /*signature=*/std::vector<uint8_t>({1, 2, 3}));
  EXPECT_EQ(result, std::nullopt);
}

TEST_P(SessionBindingUtilsTest, AppendSignatureToHeaderAndPayloadInvalidSpki) {
  std::optional<std::string> result = AppendSignatureToHeaderAndPayload(
      "abc.efg", ECDSA_SHA256,
      /*pubkey_spki=*/std::vector<uint8_t>({1, 2, 3}), kValidDerSignature);
  EXPECT_EQ(result, std::nullopt);
}

TEST_P(SessionBindingUtilsTest, TestIsSecureUrl) {
  const std::vector<GURL> secure_connection_urls = {
      GURL("https://example.test/"), GURL("https://localhost:8080/"),
      GURL("http://localhost:8080/")};
  const std::vector<GURL> insecure_connection_urls = {
      GURL("http://example.test/"),
  };
  for (const auto& url : secure_connection_urls) {
    SCOPED_TRACE(base::StringPrintf("url: %s", url.spec()));
    EXPECT_TRUE(IsSecure(url));
  }
  for (const auto& url : insecure_connection_urls) {
    SCOPED_TRACE(base::StringPrintf("url: %s", url.spec()));
    EXPECT_FALSE(IsSecure(url));
  }
}

TEST_P(SessionBindingUtilsTest, TestMaybeIncreaseSessionUsage) {
  struct Request {
    const base::flat_map<SessionKey, SessionUsage>& device_bound_session_usage()
        const {
      return usage_map;
    }
    void set_device_bound_session_usage(const SessionKey& key,
                                        SessionUsage usage) {
      usage_map[key] = usage;
    }
    base::flat_map<SessionKey, SessionUsage> usage_map;
  };

  Request request;
  auto key1 = SessionKey{SchemefulSite(GURL("https://example.com")),
                         Session::Id("session1")};
  auto key2 = SessionKey{SchemefulSite(GURL("https://example.com")),
                         Session::Id("session2")};

  // Initialize map entry for key1.
  MaybeIncreaseSessionUsage(key1, request, SessionUsage::kSiteMatchNotInScope);
  EXPECT_EQ(request.usage_map[key1], SessionUsage::kSiteMatchNotInScope);
  // Increase to kDeferred.
  MaybeIncreaseSessionUsage(key1, request, SessionUsage::kDeferred);
  EXPECT_EQ(request.usage_map[key1], SessionUsage::kDeferred);
  // Fail to increase to kInScopeRefreshNotAllowed.
  MaybeIncreaseSessionUsage(key1, request,
                            SessionUsage::kInScopeRefreshNotAllowed);
  EXPECT_EQ(request.usage_map[key1], SessionUsage::kDeferred);

  // Initialize map entry for key2.
  MaybeIncreaseSessionUsage(key2, request,
                            SessionUsage::kInScopeRefreshNotYetNeeded);
  EXPECT_EQ(request.usage_map[key1], SessionUsage::kDeferred);
  EXPECT_EQ(request.usage_map[key2], SessionUsage::kInScopeRefreshNotYetNeeded);
  // Increase to kInScopeRefreshNotAllowed for key2.
  MaybeIncreaseSessionUsage(key2, request,
                            SessionUsage::kInScopeRefreshNotAllowed);
  EXPECT_EQ(request.usage_map[key1], SessionUsage::kDeferred);
  EXPECT_EQ(request.usage_map[key2], SessionUsage::kInScopeRefreshNotAllowed);
}

TEST_P(SessionBindingUtilsTest, CreateRegistrationStatement_Tpm) {
  base::DictValue result =
      CreateRegistrationStatement({.format = kTpm,
                                   .statement = {1, 2, 3},
                                   .signature = {4, 5, 6},
                                   .subject_key = {7, 8, 9}});

  EXPECT_THAT(result.FindString("fmt"), Pointee(Eq("TPM")));
  // base64url of {1, 2, 3}
  EXPECT_THAT(result.FindString("stmt"), Pointee(Eq("AQID")));
  // base64url of {4, 5, 6}
  EXPECT_THAT(result.FindString("sig"), Pointee(Eq("BAUG")));
  // base64url of {7, 8, 9}
  EXPECT_THAT(result.FindString("sub_key"), Pointee(Eq("BwgJ")));
}

TEST_P(SessionBindingUtilsTest, CreateRegistrationStatement_SecureEnclave) {
  base::DictValue result = CreateRegistrationStatement({
      .format = kSecureEnclave,
      .statement = {1, 2, 3},
      .signature = {4, 5, 6},
      .subject_key = {7, 8, 9},
  });

  EXPECT_THAT(result.FindString("fmt"), Pointee(Eq("SECURE_ENCLAVE")));
  EXPECT_THAT(result.FindString("stmt"), Pointee(Eq("AQID")));
  EXPECT_THAT(result.FindString("sig"), Pointee(Eq("BAUG")));
  EXPECT_THAT(result.FindString("sub_key"), Pointee(Eq("BwgJ")));
}

TEST_P(SessionBindingUtilsTest, SerializeBindingStatement) {
  const crypto::AttestationStatement statement = {
      .format = kTpm,
      .statement = {1, 2, 3},
      .signature = {4, 5, 6},
      .subject_key = {7, 8, 9},
  };
  ASSERT_OK_AND_ASSIGN(std::string result,
                       SerializeBindingStatement(statement));
  // Unlike the registration statement, the binding statement omits "fmt".
  const base::DictValue expected = base::DictValue()
                                       .Set("stmt", "AQID")
                                       .Set("sig", "BAUG")
                                       .Set("sub_key", "BwgJ");
  EXPECT_EQ(Base64UrlEncodedJsonToValue(result), expected);
}

TEST_P(SessionBindingUtilsTest,
       CreateOuterRegistrationHeaderAndPayload_Success) {
  auto [spki, jwk] = GetRS256SpkiAndJwkForTesting();

  ASSERT_OK_AND_ASSIGN(
      std::string result,
      CreateOuterRegistrationHeaderAndPayload(
          "inner_jws", RSA_PKCS1_SHA256, spki,
          GURL("https://example.com/register?query=param#fragment"),
          {.format = kTpm,
           .statement = {1, 2, 3},
           .signature = {4, 5, 6},
           .subject_key = {7, 8, 9}}));

  ASSERT_OK_AND_ASSIGN((auto [header, payload]),
                       base::SplitStringOnce(result, '.'));
  base::Value actual_header = Base64UrlEncodedJsonToValue(header);
  base::Value actual_payload = Base64UrlEncodedJsonToValue(payload);

  base::DictValue expected_header =
      base::DictValue()
          .Set("alg", "RS256")
          .Set("typ", "dbsc+aik")
          .Set("cty", "jwt")
          .Set("jwk",
               base::JSONReader::Read(jwk, base::JSON_PARSE_CHROMIUM_EXTENSIONS)
                   .value());
  base::DictValue expected_payload =
      base::DictValue()
          .Set("aud", "https://example.com/register")
          .Set("jti", "inner_jws")
          .Set("att", CreateRegistrationStatement({
                          .format = kTpm,
                          .statement = {1, 2, 3},
                          .signature = {4, 5, 6},
                          .subject_key = {7, 8, 9},
                      }));

  EXPECT_EQ(actual_header, expected_header);
  EXPECT_EQ(actual_payload, expected_payload);
}

TEST_P(SessionBindingUtilsTest,
       CreateOuterRegistrationHeaderAndPayload_InvalidSpki) {
  std::vector<uint8_t> invalid_spki = {1, 2, 3};
  EXPECT_EQ(CreateOuterRegistrationHeaderAndPayload(
                "inner_jws", RSA_PKCS1_SHA256, invalid_spki,
                GURL("https://example.com/register"),
                {.format = kTpm,
                 .statement = {1, 2, 3},
                 .signature = {4, 5, 6},
                 .subject_key = {7, 8, 9}}),
            std::nullopt);
}

TEST_P(SessionBindingUtilsTest,
       CreateOuterRegistrationHeaderAndPayload_AlgorithmMismatch) {
  auto [rsa_spki, jwk] = GetRS256SpkiAndJwkForTesting();
  const crypto::AttestationStatement statement = {.format = kTpm,
                                                  .statement = {1, 2, 3},
                                                  .signature = {4, 5, 6},
                                                  .subject_key = {7, 8, 9}};

  EXPECT_EQ(CreateOuterRegistrationHeaderAndPayload(
                "inner_jws", ECDSA_SHA256, rsa_spki,
                GURL("https://example.com/register"), statement),
            std::nullopt);
  EXPECT_EQ(CreateOuterRegistrationHeaderAndPayload(
                "inner_jws", RSA_PKCS1_SHA256, kValidP256Spki,
                GURL("https://example.com/register"), statement),
            std::nullopt);

  // An EC key on the wrong curve for the algorithm is a mismatch too.
  EXPECT_EQ(CreateOuterRegistrationHeaderAndPayload(
                "inner_jws", ECDSA_SHA256,
                crypto::test::FixedEcP384PublicKeyForTesting()
                    .ToSubjectPublicKeyInfo(),
                GURL("https://example.com/register"), statement),
            std::nullopt);
  EXPECT_EQ(CreateOuterRegistrationHeaderAndPayload(
                "inner_jws", ECDSA_SHA384, kValidP256Spki,
                GURL("https://example.com/register"), statement),
            std::nullopt);
}

TEST_P(SessionBindingUtilsTest, SecFetchSiteForReferringOrigin) {
  // Validate that W3C Sec-Fetch-Site string-literal translation correctly
  // resolves 'same-origin', 'same-site', and 'cross-site' origin relationships,
  // including strictness against unencrypted/HTTP protocol-mismatches.
  url::Origin referring_origin =
      url::Origin::Create(GURL("https://www.example.com"));

  // 1. Same-Origin: Matching cryptographic scheme, eTLD+1, and subdomain.
  EXPECT_EQ(
      SecFetchSiteForReferringOrigin(
          referring_origin, GURL("https://www.example.com/path/to/resource"),
          /*url_chain=*/{}),
      "same-origin");

  // 2. Same-Site: Matching cryptographic scheme and eTLD+1, but differing
  // subdomain boundaries.
  EXPECT_EQ(
      SecFetchSiteForReferringOrigin(
          referring_origin, GURL("https://subdomain.example.com/endpoint"),
          /*url_chain=*/{}),
      "same-site");

  // 3. Cross-Site: Disjoint registrable domain (eTLD+1).
  EXPECT_EQ(SecFetchSiteForReferringOrigin(
                referring_origin, GURL("https://www.other-origin.org/"),
                /*url_chain=*/{}),
            "cross-site");

  // 4. Cryptographic Protocol Mismatch: HTTPS referrer targeting an unencrypted
  // HTTP endpoint yields a cross-site classification due to SchemefulSite
  // isolation.
  EXPECT_EQ(SecFetchSiteForReferringOrigin(
                referring_origin, GURL("http://www.example.com/insecure"),
                /*url_chain=*/{}),
            "cross-site");

  // 5. Redirects: the loosest relation across the URL chain wins, so a chain
  // that stays within the referring origin is same-origin, and returning to the
  // referring origin doesn't undo a same-site or cross-site hop.
  EXPECT_EQ(SecFetchSiteForReferringOrigin(
                referring_origin, GURL("https://www.example.com/final"),
                {GURL("https://www.example.com/start"),
                 GURL("https://www.example.com/hop")}),
            "same-origin");
  EXPECT_EQ(SecFetchSiteForReferringOrigin(
                referring_origin, GURL("https://www.example.com/final"),
                {GURL("https://www.example.com/start"),
                 GURL("https://subdomain.example.com/hop")}),
            "same-site");
  EXPECT_EQ(SecFetchSiteForReferringOrigin(
                referring_origin, GURL("https://www.example.com/final"),
                {GURL("https://www.example.com/start"),
                 GURL("https://www.other-origin.org/hop")}),
            "cross-site");
}

TEST(SessionBindingUtilsTest, CreateWellKnownUrl) {
  // 1. Standard HTTPS origin without explicit port.
  EXPECT_EQ(
      CreateWellKnownUrl(url::Origin::Create(GURL("https://example.com"))),
      GURL("https://example.com/.well-known/device-bound-sessions"));

  // 2. HTTPS origin with custom port.
  EXPECT_EQ(
      CreateWellKnownUrl(url::Origin::Create(GURL("https://example.com:8443"))),
      GURL("https://example.com:8443/.well-known/device-bound-sessions"));

  // 3. Origin created from URL with path, query, fragment, and credentials.
  // Verify that path is replaced, and query, ref, and credentials are
  // completely stripped.
  GURL complex_url(
      "https://user:pass@example.com:9443/some/"
      "path?query=1&evil=true#fragment");
  EXPECT_EQ(CreateWellKnownUrl(url::Origin::Create(complex_url)),
            GURL("https://example.com:9443/.well-known/device-bound-sessions"));

  // 4. Opaque origin returns empty GURL.
  EXPECT_TRUE(CreateWellKnownUrl(url::Origin()).is_empty());
}

TEST(SessionBindingUtilsTest, GetAudienceUrl) {
  // The query and fragment are removed, and everything else is kept.
  EXPECT_EQ(GetAudienceUrl(GURL("https://example.com:8443/a/refresh?q=1#f")),
            GURL("https://example.com:8443/a/refresh"));
  EXPECT_EQ(GetAudienceUrl(GURL("https://example.com/refresh")),
            GURL("https://example.com/refresh"));
}

TEST(SessionBindingUtilsTest, ToAndFromJoseAlgorithm) {
  for (const auto [kind, jose] :
       std::to_array<std::pair<crypto::sign::SignatureKind, std::string_view>>({
           {ECDSA_SHA256, "ES256"},
           {ECDSA_SHA384, "ES384"},
           {ECDSA_SHA512, "ES512"},
           {RSA_PKCS1_SHA256, "RS256"},
           {RSA_PKCS1_SHA384, "RS384"},
           {RSA_PKCS1_SHA512, "RS512"},
           {RSA_PSS_SHA256, "PS256"},
           {RSA_PSS_SHA384, "PS384"},
           {RSA_PSS_SHA512, "PS512"},
           {ED25519, "Ed25519"},
           {MLDSA_44, "ML-DSA-44"},
           {MLDSA_65, "ML-DSA-65"},
           {MLDSA_87, "ML-DSA-87"},
       })) {
    SCOPED_TRACE(jose);
    EXPECT_EQ(ToJoseAlgorithm(kind), jose);
    EXPECT_EQ(FromJoseAlgorithm(jose), kind);
  }

  EXPECT_EQ(ToJoseAlgorithm(ECDSA_SHA1), std::nullopt);
  EXPECT_EQ(ToJoseAlgorithm(RSA_PKCS1_SHA1), std::nullopt);

  EXPECT_EQ(FromJoseAlgorithm("es256"), std::nullopt);
  EXPECT_EQ(FromJoseAlgorithm("RS1"), std::nullopt);
  EXPECT_EQ(FromJoseAlgorithm("EdDSA"), std::nullopt);
  EXPECT_EQ(FromJoseAlgorithm("HS256"), std::nullopt);
  EXPECT_EQ(FromJoseAlgorithm("UNSUPPORTED"), std::nullopt);
  EXPECT_EQ(FromJoseAlgorithm(""), std::nullopt);
}

// `CreateKeyRefreshHeaderAndPayload()` doesn't enforce DBSC's algorithm
// allowlist, which is `ParseSupportedAlgorithms()`'s job. It only needs a JOSE
// name for the "alg" header.
TEST(SessionBindingUtilsTest, CreateKeyRefreshRequiresJoseAlgorithm) {
  const GURL url("https://example.com/refresh");
  for (const crypto::sign::SignatureKind kind :
       {ECDSA_SHA256, ECDSA_SHA384, RSA_PKCS1_SHA256, RSA_PSS_SHA256, ED25519,
        MLDSA_65}) {
    SCOPED_TRACE(std::to_underlying(kind));
    EXPECT_OK(CreateKeyRefreshHeaderAndPayload("challenge", kind, url));
  }
  for (const crypto::sign::SignatureKind kind : {RSA_PKCS1_SHA1, ECDSA_SHA1}) {
    SCOPED_TRACE(std::to_underlying(kind));
    EXPECT_EQ(CreateKeyRefreshHeaderAndPayload("challenge", kind, url),
              std::nullopt);
  }
}

TEST(SessionBindingUtilsTest, ParseSupportedAlgorithms) {
  const auto expect_parsed = [](std::string_view list, const auto& matcher) {
    SCOPED_TRACE(list);
    ASSERT_OK_AND_ASSIGN(
        structured_headers::List parsed,
        structured_headers::ParseList(absl::StrFormat("(%s)", list)));
    ASSERT_THAT(parsed, SizeIs(1));
    const structured_headers::InnerList* inner_list =
        parsed.front().GetIfInnerList();
    ASSERT_TRUE(inner_list);
    EXPECT_THAT(ParseSupportedAlgorithms(inner_list->items), matcher);
  };

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(features::kDeviceBoundSessionsEs384);
    // Algorithms that `FromJoseAlgorithm()` knows but DBSC doesn't accept are
    // dropped.
    expect_parsed("PS256 RS256 ES512 ES384 Ed25519 ES256 ML-DSA-65 RS384 WAT",
                  ElementsAre(RSA_PKCS1_SHA256, ECDSA_SHA384, ECDSA_SHA256));
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(features::kDeviceBoundSessionsEs384);
    expect_parsed("RS256 ES384 ES256",
                  ElementsAre(RSA_PKCS1_SHA256, ECDSA_SHA256));
  }
}

}  // namespace net::device_bound_sessions
