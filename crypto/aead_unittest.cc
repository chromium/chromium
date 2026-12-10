// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "crypto/aead.h"

#include <string>

#include "base/compiler_specific.h"
#include "base/not_fatal_until.h"
#include "base/strings/string_view_util.h"
#include "base/test/gtest_util.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

const crypto::aead::Algorithm kAllAlgorithms[]{
    crypto::aead::AES_128_CTR_HMAC_SHA256,
    crypto::aead::AES_128_GCM,
    crypto::aead::AES_256_GCM,
    crypto::aead::AES_256_GCM_SIV,
    crypto::aead::CHACHA20_POLY1305,
};

std::vector<uint8_t> FixedKeyFor(crypto::aead::Algorithm algo, uint8_t fill) {
  return std::vector<uint8_t>(crypto::aead::KeySizeFor(algo), fill);
}

std::vector<uint8_t> FixedNonceFor(crypto::aead::Algorithm algo, uint8_t fill) {
  return std::vector<uint8_t>(crypto::aead::NonceSizeFor(algo), fill);
}

class AeadTest : public testing::TestWithParam<crypto::aead::Algorithm> {};

INSTANTIATE_TEST_SUITE_P(All, AeadTest, testing::ValuesIn(kAllAlgorithms));

TEST_P(AeadTest, SealOpenString) {
  const crypto::aead::Algorithm alg = GetParam();
  crypto::Aead aead(alg, FixedKeyFor(alg, 0));
  const auto nonce = FixedNonceFor(alg, 0);
  const std::string_view plaintext = "this is the plaintext";
  const std::string_view ad = "this is the additional data";
  std::string ciphertext;
  EXPECT_TRUE(
      aead.Seal(plaintext, base::as_string_view(nonce), ad, &ciphertext));
  EXPECT_GT(ciphertext.size(), plaintext.size());

  std::string decrypted;
  EXPECT_TRUE(
      aead.Open(ciphertext, base::as_string_view(nonce), ad, &decrypted));

  EXPECT_EQ(plaintext, decrypted);
}

TEST_P(AeadTest, SealOpenSpan) {
  const crypto::aead::Algorithm alg = GetParam();
  crypto::Aead aead(alg, FixedKeyFor(alg, 0));
  EXPECT_EQ(aead.KeyLength(), crypto::aead::KeySizeFor(alg));
  EXPECT_EQ(aead.NonceLength(), crypto::aead::NonceSizeFor(alg));
  const auto nonce = FixedNonceFor(alg, 0);
  constexpr auto plaintext = std::to_array<uint8_t>({0x01, 0x23, 0x45, 0x67});
  constexpr auto ad = std::to_array<uint8_t>({0x89, 0xab, 0xcd, 0xef});
  std::vector<uint8_t> ciphertext = aead.Seal(plaintext, nonce, ad);
  EXPECT_GT(ciphertext.size(), plaintext.size());

  std::optional<std::vector<uint8_t>> decrypted =
      aead.Open(ciphertext, nonce, ad);
  ASSERT_TRUE(decrypted);
  ASSERT_EQ(base::span(*decrypted), base::span(plaintext));
}

TEST_P(AeadTest, SealOpenWrongKey) {
  const crypto::aead::Algorithm alg = GetParam();
  crypto::Aead aead(alg, FixedKeyFor(alg, 0));
  crypto::Aead aead_wrong_key(alg, FixedKeyFor(alg, 1));

  const auto nonce = FixedNonceFor(alg, 0);
  constexpr auto plaintext = std::to_array<uint8_t>({0x01, 0x23, 0x45, 0x67});
  constexpr auto ad = std::to_array<uint8_t>({0x89, 0xab, 0xcd, 0xef});
  const auto ciphertext = aead.Seal(plaintext, nonce, ad);
  EXPECT_GT(ciphertext.size(), plaintext.size());

  EXPECT_FALSE(aead_wrong_key.Open(ciphertext, nonce, ad));
}

TEST_P(AeadTest, WrongKeySizeDies) {
  const crypto::aead::Algorithm alg = GetParam();
  const size_t key_size = crypto::aead::KeySizeFor(alg);
  const std::vector<uint8_t> short_key(key_size - 1, 0);
  const std::vector<uint8_t> long_key(key_size + 1, 0);
  const auto nonce = FixedNonceFor(alg, 0);

  EXPECT_CHECK_DEATH(
      (crypto::Aead(alg, {})), base::NotFatalUntil::M164, UNTIL_THEN({
        crypto::Aead aead(alg, {});
        EXPECT_EQ(aead.KeyLength(), key_size);
        EXPECT_EQ(aead.NonceLength(), nonce.size());
        EXPECT_TRUE(aead.Seal({}, nonce, {}).empty());
        EXPECT_FALSE(aead.Open({}, nonce, {}).has_value());
        std::string out = "preexisting";
        EXPECT_FALSE(aead.Seal("", base::as_string_view(nonce), "", &out));
        EXPECT_TRUE(out.empty());
        out = "preexisting";
        EXPECT_FALSE(aead.Open("", base::as_string_view(nonce), "", &out));
        EXPECT_TRUE(out.empty());
      }));
  EXPECT_CHECK_DEATH((crypto::Aead(alg, short_key)), base::NotFatalUntil::M164);
  EXPECT_CHECK_DEATH((crypto::Aead(alg, long_key)), base::NotFatalUntil::M164);
  EXPECT_CHECK_DEATH(
      crypto::aead::Seal(alg, {}, {}, nonce, {}), base::NotFatalUntil::M164,
      UNTIL_THEN({
        EXPECT_TRUE(crypto::aead::Seal(alg, {}, {}, nonce, {}).empty());
      }));
  EXPECT_CHECK_DEATH(crypto::aead::Seal(alg, short_key, {}, nonce, {}),
                     base::NotFatalUntil::M164);
  EXPECT_CHECK_DEATH(crypto::aead::Seal(alg, long_key, {}, nonce, {}),
                     base::NotFatalUntil::M164);
  EXPECT_CHECK_DEATH(
      crypto::aead::Open(alg, {}, {}, nonce, {}), base::NotFatalUntil::M164,
      UNTIL_THEN({
        EXPECT_FALSE(crypto::aead::Open(alg, {}, {}, nonce, {}).has_value());
      }));
  EXPECT_CHECK_DEATH(crypto::aead::Open(alg, short_key, {}, nonce, {}),
                     base::NotFatalUntil::M164);
  EXPECT_CHECK_DEATH(crypto::aead::Open(alg, long_key, {}, nonce, {}),
                     base::NotFatalUntil::M164);
}

TEST_P(AeadTest, WrongNonceSizeDies) {
  const crypto::aead::Algorithm alg = GetParam();
  const auto key = FixedKeyFor(alg, 0);
  const crypto::Aead aead(alg, key);
  const size_t nonce_size = crypto::aead::NonceSizeFor(alg);
  const std::vector<uint8_t> short_nonce(nonce_size - 1, 0);
  const std::vector<uint8_t> long_nonce(nonce_size + 1, 0);
  const bool gcm_allows_nonempty_wrong_nonce =
      alg == crypto::aead::AES_128_GCM || alg == crypto::aead::AES_256_GCM;

  EXPECT_CHECK_DEATH(aead.Seal({}, {}, {}), base::NotFatalUntil::M164);
  EXPECT_CHECK_DEATH(aead.Seal({}, short_nonce, {}), base::NotFatalUntil::M164);
  EXPECT_CHECK_DEATH(aead.Seal({}, long_nonce, {}), base::NotFatalUntil::M164);
  EXPECT_CHECK_DEATH(
      aead.Open({}, {}, {}), base::NotFatalUntil::M164,
      UNTIL_THEN({ EXPECT_FALSE(aead.Open({}, {}, {}).has_value()); }));
  EXPECT_CHECK_DEATH(aead.Open({}, short_nonce, {}), base::NotFatalUntil::M164,
                     UNTIL_THEN({
                       EXPECT_FALSE(aead.Open({}, short_nonce, {}).has_value());
                     }));
  EXPECT_CHECK_DEATH(
      aead.Open({}, long_nonce, {}), base::NotFatalUntil::M164,
      UNTIL_THEN({ EXPECT_FALSE(aead.Open({}, long_nonce, {}).has_value()); }));

  std::string out;
  EXPECT_CHECK_DEATH(aead.Seal("", "", "", &out), base::NotFatalUntil::M164,
                     UNTIL_THEN({
                       out = "preexisting";
                       EXPECT_FALSE(aead.Seal("", "", "", &out));
                       EXPECT_TRUE(out.empty());
                     }));
  EXPECT_CHECK_DEATH(
      aead.Seal("", base::as_string_view(short_nonce), "", &out),
      base::NotFatalUntil::M164, UNTIL_THEN({
        out = "preexisting";
        EXPECT_EQ(aead.Seal("", base::as_string_view(short_nonce), "", &out),
                  gcm_allows_nonempty_wrong_nonce);
        EXPECT_EQ(out.empty(), !gcm_allows_nonempty_wrong_nonce);
      }));
  EXPECT_CHECK_DEATH(
      aead.Seal("", base::as_string_view(long_nonce), "", &out),
      base::NotFatalUntil::M164, UNTIL_THEN({
        out = "preexisting";
        EXPECT_EQ(aead.Seal("", base::as_string_view(long_nonce), "", &out),
                  gcm_allows_nonempty_wrong_nonce);
        EXPECT_EQ(out.empty(), !gcm_allows_nonempty_wrong_nonce);
      }));
  EXPECT_CHECK_DEATH(aead.Open("", "", "", &out), base::NotFatalUntil::M164,
                     UNTIL_THEN({
                       out = "preexisting";
                       EXPECT_FALSE(aead.Open("", "", "", &out));
                       EXPECT_TRUE(out.empty());
                     }));
  EXPECT_CHECK_DEATH(aead.Open("", base::as_string_view(short_nonce), "", &out),
                     base::NotFatalUntil::M164, UNTIL_THEN({
                       out = "preexisting";
                       EXPECT_FALSE(aead.Open(
                           "", base::as_string_view(short_nonce), "", &out));
                       EXPECT_TRUE(out.empty());
                     }));
  EXPECT_CHECK_DEATH(
      aead.Open("", base::as_string_view(long_nonce), "", &out),
      base::NotFatalUntil::M164, UNTIL_THEN({
        out = "preexisting";
        EXPECT_FALSE(aead.Open("", base::as_string_view(long_nonce), "", &out));
        EXPECT_TRUE(out.empty());
      }));

  EXPECT_CHECK_DEATH(crypto::aead::Seal(alg, key, {}, {}, {}),
                     base::NotFatalUntil::M164);
  EXPECT_CHECK_DEATH(crypto::aead::Seal(alg, key, {}, short_nonce, {}),
                     base::NotFatalUntil::M164);
  EXPECT_CHECK_DEATH(crypto::aead::Seal(alg, key, {}, long_nonce, {}),
                     base::NotFatalUntil::M164);
  EXPECT_CHECK_DEATH(
      crypto::aead::Open(alg, key, {}, {}, {}), base::NotFatalUntil::M164,
      UNTIL_THEN({
        EXPECT_FALSE(crypto::aead::Open(alg, key, {}, {}, {}).has_value());
      }));
  EXPECT_CHECK_DEATH(
      crypto::aead::Open(alg, key, {}, short_nonce, {}),
      base::NotFatalUntil::M164, UNTIL_THEN({
        EXPECT_FALSE(
            crypto::aead::Open(alg, key, {}, short_nonce, {}).has_value());
      }));
  EXPECT_CHECK_DEATH(
      crypto::aead::Open(alg, key, {}, long_nonce, {}),
      base::NotFatalUntil::M164, UNTIL_THEN({
        EXPECT_FALSE(
            crypto::aead::Open(alg, key, {}, long_nonce, {}).has_value());
      }));
}

TEST_P(AeadTest, OneShotRoundTrips) {
  crypto::aead::Algorithm alg = GetParam();

  constexpr auto plaintext = std::to_array<uint8_t>({0x01, 0x23, 0x45, 0x67});
  constexpr auto ad = std::to_array<uint8_t>({0x89, 0xab, 0xcd, 0xef});
  std::vector<uint8_t> key(crypto::aead::KeySizeFor(alg));
  std::vector<uint8_t> nonce(crypto::aead::NonceSizeFor(alg));

  const auto ciphertext = crypto::aead::Seal(alg, key, plaintext, nonce, ad);
  const auto recovered = crypto::aead::Open(alg, key, ciphertext, nonce, ad);

  ASSERT_TRUE(recovered);
  EXPECT_EQ(base::as_byte_span(*recovered), base::as_byte_span(plaintext));
}

}  // namespace
