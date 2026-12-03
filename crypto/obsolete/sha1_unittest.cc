// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "crypto/obsolete/sha1.h"

#include <array>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/strings/string_number_conversions.h"
#include "testing/gtest/include/gtest/gtest.h"

using Sha1Test = ::testing::Test;

namespace crypto::obsolete {

TEST_F(Sha1Test, KnownAnswer) {
  const std::string input = "The quick brown fox jumps over the lazy dog";
  // clang-format off
 constexpr auto expected = std::to_array<uint8_t>({
   0x2f, 0xd4, 0xe1, 0xc6, 0x7a, 0x2d, 0x28, 0xfc,
   0xed, 0x84, 0x9e, 0xe1, 0xbb, 0x76, 0xe7, 0x39,
   0x1b, 0x93, 0xeb, 0x12,
 });
 // clang-format on

  EXPECT_EQ(expected, crypto::obsolete::Sha1::Hash(base::as_byte_span(input)));
}

TEST_F(Sha1Test, HmacKnownAnswer) {
  {
    const std::vector<uint8_t> key(20, 0x0b);
    const std::string_view data = "Hi There";
    std::vector<uint8_t> expected;
    ASSERT_TRUE(base::HexStringToBytes(
        "b617318655057264e28bc0b6fb378c8ef146be00", &expected));

    const auto result = Sha1::SignHmac(key, base::as_byte_span(data));
    EXPECT_EQ(base::span(result), base::span(expected));
    EXPECT_TRUE(Sha1::VerifyHmac(key, base::as_byte_span(data), result));
  }

  {
    const std::string_view key = "Jefe";
    const std::string_view data = "what do ya want for nothing?";
    std::vector<uint8_t> expected;
    ASSERT_TRUE(base::HexStringToBytes(
        "effcdf6ae5eb2fa2d27416d5f184df9c259a7c79", &expected));

    const auto result =
        Sha1::SignHmac(base::as_byte_span(key), base::as_byte_span(data));
    EXPECT_EQ(base::span(result), base::span(expected));
    EXPECT_TRUE(Sha1::VerifyHmac(base::as_byte_span(key),
                                 base::as_byte_span(data), result));
  }

  {
    const std::vector<uint8_t> key(20, 0xaa);
    const std::vector<uint8_t> data(50, 0xdd);
    std::vector<uint8_t> expected;
    ASSERT_TRUE(base::HexStringToBytes(
        "125d7342b9ac11cd91a39af48aa17b4f63f175d3", &expected));

    const auto result = Sha1::SignHmac(key, data);
    EXPECT_EQ(base::span(result), base::span(expected));
    EXPECT_TRUE(Sha1::VerifyHmac(key, data, result));
  }

  {
    const std::vector<uint8_t> key(80, 0xaa);
    const std::string_view data =
        "Test Using Larger Than Block-Size Key - Hash Key First";
    std::vector<uint8_t> expected;
    ASSERT_TRUE(base::HexStringToBytes(
        "aa4ae5e15272d00e95705637ce8a3b55ed402112", &expected));

    const auto result = Sha1::SignHmac(key, base::as_byte_span(data));
    EXPECT_EQ(base::span(result), base::span(expected));
    EXPECT_TRUE(Sha1::VerifyHmac(key, base::as_byte_span(data), result));
  }
}

TEST_F(Sha1Test, HmacVerifyFailures) {
  const std::vector<uint8_t> key(20, 0xaa);
  const std::vector<uint8_t> data(50, 0xdd);
  const auto tag = Sha1::SignHmac(key, data);

  auto bad_first_byte = tag;
  bad_first_byte[0] ^= 0x01;
  EXPECT_FALSE(Sha1::VerifyHmac(key, data, bad_first_byte));

  auto bad_last_byte = tag;
  bad_last_byte.back() ^= 0x80;
  EXPECT_FALSE(Sha1::VerifyHmac(key, data, bad_last_byte));

  auto wrong_key = key;
  wrong_key[0] ^= 0x01;
  EXPECT_FALSE(Sha1::VerifyHmac(wrong_key, data, tag));

  auto wrong_data = data;
  wrong_data[0] ^= 0x01;
  EXPECT_FALSE(Sha1::VerifyHmac(key, wrong_data, tag));
}

TEST_F(Sha1Test, HmacEmptyInputs) {
  const auto empty_tag = Sha1::SignHmac({}, {});
  std::vector<uint8_t> expected;
  ASSERT_TRUE(base::HexStringToBytes("fbdb1d1b18aa6c08324b7d64b71fb76370690e1d",
                                     &expected));
  EXPECT_EQ(base::span(empty_tag), base::span(expected));
  EXPECT_TRUE(Sha1::VerifyHmac({}, {}, empty_tag));

  const std::string_view non_empty = "data";
  const auto empty_key_tag = Sha1::SignHmac({}, base::as_byte_span(non_empty));
  EXPECT_TRUE(
      Sha1::VerifyHmac({}, base::as_byte_span(non_empty), empty_key_tag));
  EXPECT_NE(empty_key_tag, empty_tag);

  const auto empty_data_tag = Sha1::SignHmac(base::as_byte_span(non_empty), {});
  EXPECT_TRUE(
      Sha1::VerifyHmac(base::as_byte_span(non_empty), {}, empty_data_tag));
  EXPECT_NE(empty_data_tag, empty_tag);
}

TEST_F(Sha1Test, HmacForTesting) {
  const std::vector<uint8_t> key(20, 0xaa);
  const std::vector<uint8_t> data(50, 0xdd);
  auto tag = Sha1::SignHmacForTesting(key, data);
  EXPECT_TRUE(Sha1::VerifyHmacForTesting(key, data, tag));
  tag[0] ^= 0x01;
  EXPECT_FALSE(Sha1::VerifyHmacForTesting(key, data, tag));
}

}  // namespace crypto::obsolete
