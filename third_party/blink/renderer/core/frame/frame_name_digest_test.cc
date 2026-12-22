// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/frame/frame_name_digest.h"

#include <optional>

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/frame/frame_name_digest.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"

namespace blink {

TEST(FrameNameDigestTest, EmptyNameHasNoDigest) {
  EXPECT_FALSE(ComputeFrameNameDigest(String()));
  EXPECT_FALSE(ComputeFrameNameDigest(g_empty_string));
  EXPECT_FALSE(ComputeFrameNameDigest(String("")));
}

TEST(FrameNameDigestTest, KnownDigest) {
  // SHA-256 of "a", as the browser computes it.
  constexpr FrameNameDigest kDigestOfA = {
      0xca, 0x97, 0x81, 0x12, 0xca, 0x1b, 0xbd, 0xca, 0xfa, 0xc2, 0x31,
      0xb3, 0x9a, 0x23, 0xdc, 0x4d, 0xa7, 0x86, 0xef, 0xf8, 0x14, 0x7c,
      0x4e, 0x72, 0xb9, 0x80, 0x77, 0x85, 0xaf, 0xee, 0x48, 0xbb};
  EXPECT_EQ(kDigestOfA, ComputeFrameNameDigest("a"));
}

TEST(FrameNameDigestTest, DeterministicAndDistinguishesNames) {
  std::optional<FrameNameDigest> a = ComputeFrameNameDigest("a");
  std::optional<FrameNameDigest> b = ComputeFrameNameDigest("b");
  ASSERT_TRUE(a);
  ASSERT_TRUE(b);
  EXPECT_EQ(a, ComputeFrameNameDigest("a"));
  EXPECT_NE(a, b);
  // Case matters, as it does for browsing context name matching.
  EXPECT_NE(a, ComputeFrameNameDigest("A"));
  // A prefix does not collide with the full name.
  EXPECT_NE(ComputeFrameNameDigest("ab"), a);
  // Every character contributes, including the last one.
  EXPECT_NE(ComputeFrameNameDigest("ab"), ComputeFrameNameDigest("ac"));
}

TEST(FrameNameDigestTest, StringRepresentationDoesNotMatter) {
  // U+00E9 stored as 8-bit Latin-1 and as 16-bit UTF-16 must hash the same,
  // since both are encoded as the same UTF-8 bytes.
  String latin1("\xE9");
  String utf16(u"\u00E9");
  ASSERT_TRUE(latin1.Is8Bit());
  ASSERT_FALSE(utf16.Is8Bit());
  ASSERT_EQ(latin1.length(), utf16.length());
  EXPECT_TRUE(ComputeFrameNameDigest(latin1));
  EXPECT_EQ(ComputeFrameNameDigest(latin1), ComputeFrameNameDigest(utf16));
}

TEST(FrameNameDigestTest, LoneSurrogateIsNotReplacementCharacter) {
  // A lone surrogate is encoded as itself, not as U+FFFD, so the names differ
  // as they do when compared by code unit.
  StringBuilder lone_surrogate;
  lone_surrogate.Append('a');
  lone_surrogate.Append(static_cast<UChar>(0xD800));
  StringBuilder replacement;
  replacement.Append('a');
  replacement.Append(static_cast<UChar>(0xFFFD));
  std::optional<FrameNameDigest> lone_surrogate_digest =
      ComputeFrameNameDigest(lone_surrogate.ToString());
  ASSERT_TRUE(lone_surrogate_digest);
  EXPECT_NE(lone_surrogate_digest,
            ComputeFrameNameDigest(replacement.ToString()));
  // Distinct lone surrogates also stay distinct.
  StringBuilder other_surrogate;
  other_surrogate.Append('a');
  other_surrogate.Append(static_cast<UChar>(0xDC00));
  EXPECT_NE(lone_surrogate_digest,
            ComputeFrameNameDigest(other_surrogate.ToString()));
}

TEST(FrameNameDigestTest, ValidSurrogatePairMatchesUtf8) {
  // U+1F600 as a surrogate pair is hashed as its 4 byte UTF-8 form.
  StringBuilder pair;
  pair.Append(static_cast<UChar>(0xD83D));
  pair.Append(static_cast<UChar>(0xDE00));
  EXPECT_EQ(ComputeFrameNameDigest(pair.ToString()),
            ComputeFrameNameDigest(String::FromUtf8("\xF0\x9F\x98\x80")));
}

TEST(FrameNameDigestTest, LargeName) {
  // Names have no length limit, and the digest is a fixed size.
  StringBuilder large;
  for (int i = 0; i < 600 * 1024; ++i) {
    large.Append(static_cast<char>('a' + i % 26));
  }
  std::optional<FrameNameDigest> digest =
      ComputeFrameNameDigest(large.ToString());
  ASSERT_TRUE(digest);
  large.Append('x');
  EXPECT_NE(digest, ComputeFrameNameDigest(large.ToString()));
}

}  // namespace blink
