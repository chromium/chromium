// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/mojo/utf8_string_mojom_traits.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>

#include "base/containers/span.h"
#include "base/test/gtest_util.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "mojo/public/mojom/base/utf8_string.mojom-blink.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_uchar.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "third_party/blink/renderer/platform/wtf/wtf_size_t.h"

namespace blink {
namespace {

using mojo_base::mojom::blink::Utf8String;

TEST(Utf8StringMojomTraitsTest, NullAndEmpty) {
  String null_in;
  String out = "non-null";
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<Utf8String>(null_in, out));
  EXPECT_TRUE(out.IsNull());

  ASSERT_TRUE(
      mojo::test::SerializeAndDeserialize<Utf8String>(g_empty_string, out));
  EXPECT_FALSE(out.IsNull());
  EXPECT_EQ(out, g_empty_string);
}

TEST(Utf8StringMojomTraitsTest, AcceptsValidUtf8) {
  auto cases = std::to_array<String>({
      "hello world",
      // 8-bit Latin-1 string with non-ASCII character (U+00E9).
      "caf\xE9",
      // 16-bit BMP and supplementary plane emoji (U+1F600).
      u"world \u4E16\u754C \U0001F600",
      // Embedded NUL byte.
      String::FromUtf8(std::string_view("a\0b", 3)),
      // Unicode noncharacters (U+FDD0, U+FFFF, U+10FFFF).
      u"\uFDD0\uFFFF\U0010FFFF",
  });
  EXPECT_TRUE(cases[1].Is8Bit());
  for (String& in : cases) {
    String out;
    ASSERT_TRUE(mojo::test::SerializeAndDeserialize<Utf8String>(in, out));
    EXPECT_EQ(out, in);
  }
}

TEST(Utf8StringMojomTraitsDeathTest, RejectsUnpairedSurrogatesOnSerialize) {
  for (const UChar surrogate : {UChar{0xD800}, UChar{0xDFFF}}) {
    String in(base::span_from_ref(surrogate));
    EXPECT_DCHECK_DEATH(Utf8String::Serialize(&in));
  }
}

TEST(Utf8StringMojomTraitsTest, RejectsInvalidUtf8Bytes) {
  // Patches a serialized sentinel payload to test raw wire deserialization
  // without including the non-Blink mojom header.
  static constexpr std::string_view kMarker = "MARK";
  String marker(kMarker);
  Vector<uint8_t> base_bytes = Utf8String::Serialize(&marker);
  auto marker_it =
      std::ranges::search(base_bytes, base::as_byte_span(kMarker)).begin();
  ASSERT_NE(marker_it, base_bytes.end());
  const wtf_size_t offset = CheckedDistance(base_bytes.begin(), marker_it);

  // Each entry is padded with ASCII bytes to match `kMarker`'s 4-byte length.
  static constexpr auto kInvalidPayloads = std::to_array<std::string_view>({
      // Invalid leading byte.
      "\xFF\x61\x62\x63",
      // Lone continuation byte.
      "\x80\x61\x62\x63",
      // Overlong 2-byte NUL.
      "\xC0\x80\x61\x62",
      // Truncated 3-byte sequence.
      "\xE2\x82\x61\x62",
      // UTF-8 encoded unpaired surrogates (U+D800, U+DFFF).
      "\xED\xA0\x80\x61",
      "\xED\xBF\xBF\x61",
      // Code point above U+10FFFF.
      "\xF4\x90\x80\x80",
  });
  for (std::string_view payload : kInvalidPayloads) {
    ASSERT_EQ(payload.size(), kMarker.size());
    Vector<uint8_t> corrupted = base_bytes;
    base::span(corrupted).subspan(offset).copy_prefix_from(
        base::as_byte_span(payload));
    String out = "unchanged";
    EXPECT_FALSE(Utf8String::Deserialize(corrupted, &out));
    EXPECT_EQ(out, "unchanged");
  }
}

}  // namespace
}  // namespace blink
