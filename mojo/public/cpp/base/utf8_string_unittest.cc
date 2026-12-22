// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <array>
#include <string>
#include <string_view>

#include "base/test/gtest_util.h"
#include "mojo/public/cpp/base/utf8_string_mojom_traits.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "mojo/public/mojom/base/utf8_string.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace mojo_base {
namespace {

TEST(Utf8StringTest, AcceptsValidUtf8) {
  static constexpr auto kCases = std::to_array<std::string_view>({
      "",
      "hello world",
      // Multibyte BMP and supplementary plane characters.
      "h\xC3\xA9llo \xE4\xB8\x96\xE7\x95\x8C \xF0\x9F\x98\x80",
      // Embedded NUL byte.
      std::string_view("a\0b", 3),
      // Unicode noncharacters (U+FDD0, U+FFFF, U+10FFFF) are valid UTF-8.
      "\xEF\xB7\x90",
      "\xEF\xBF\xBF",
      "\xF4\x8F\xBF\xBF",
  });
  for (std::string_view input_view : kCases) {
    std::string in(input_view);
    std::string out;
    ASSERT_TRUE(mojo::test::SerializeAndDeserialize<mojom::Utf8String>(in, out))
        << "input size=" << in.size();
    EXPECT_EQ(out, in);
  }
}

TEST(Utf8StringTest, RejectsInvalidUtf8) {
  static constexpr auto kInvalidCases = std::to_array<std::string_view>({
      // Invalid leading byte.
      "\xFF",
      // Lone continuation byte.
      "\x80",
      // Unpaired high and low UTF-16 surrogates (U+D800, U+DFFF).
      "a\xED\xA0\x80",
      "a\xED\xBF\xBF",
      // Overlong 2-byte NUL.
      "\xC0\x80",
      // Truncated multibyte sequence.
      "\xE2\x82",
      // Code point above U+10FFFF.
      "\xF4\x90\x80\x80",
  });
  for (std::string_view invalid : kInvalidCases) {
    mojom::Utf8StringPtr in = mojom::Utf8String::New(std::string(invalid));
    std::string out = "unchanged";
    EXPECT_FALSE(
        mojo::test::SerializeAndDeserialize<mojom::Utf8String>(in, out));
    EXPECT_EQ(out, "unchanged");
  }
}

TEST(Utf8StringDeathTest, RejectsInvalidUtf8OnSerialize) {
  // Invalid leading byte.
  std::string invalid = "\xFF";
  std::string out;
  EXPECT_DCHECK_DEATH(
      mojo::test::SerializeAndDeserialize<mojom::Utf8String>(invalid, out));
}

}  // namespace
}  // namespace mojo_base
