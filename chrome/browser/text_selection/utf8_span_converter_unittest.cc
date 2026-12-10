// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/text_selection/utf8_span_converter.h"

#include <stddef.h>

#include <string>
#include <vector>

#include "base/strings/utf_string_conversions.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/range/range.h"

namespace text_selection {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;

TEST(Utf8SpanConverterTest, HandlesMultibyteAndEmoji) {
  EXPECT_THAT(ConvertUtf8SpansToUtf16Ranges(u"180°C", "180°C", {}), IsEmpty());

  // Contains 3-byte CJK chars, 4-byte emoji (2 UTF-16 code units), and 2-byte
  // degree symbol before, inside, and after candidate spans.
  const std::u16string utf16_text = u"🔥 東京 180°C and 3:00 PM CET!";
  const std::string utf8_text = base::UTF16ToUTF8(utf16_text);

  const std::string emoji_utf8 = "🔥";
  const std::string temp_utf8 = "180°C";
  const std::string time_utf8 = "3:00 PM CET";
  const size_t temp_start = utf8_text.find(temp_utf8);
  const size_t time_start = utf8_text.find(time_utf8);
  ASSERT_NE(temp_start, std::string::npos);
  ASSERT_NE(time_start, std::string::npos);

  const std::vector<Utf8ByteSpan> spans = {
      {0, emoji_utf8.size()},
      {temp_start, temp_start + temp_utf8.size()},
      {time_start, time_start + time_utf8.size()},
  };

  const std::vector<gfx::Range> ranges =
      ConvertUtf8SpansToUtf16Ranges(utf16_text, utf8_text, spans);
  ASSERT_EQ(ranges.size(), 3u);
  ASSERT_EQ(ranges[0], gfx::Range(0, 2));
  EXPECT_EQ(utf16_text.substr(ranges[0].start(), ranges[0].length()), u"🔥");
  ASSERT_TRUE(ranges[1].IsValid());
  EXPECT_EQ(utf16_text.substr(ranges[1].start(), ranges[1].length()), u"180°C");
  ASSERT_TRUE(ranges[2].IsValid());
  EXPECT_EQ(utf16_text.substr(ranges[2].start(), ranges[2].length()),
            u"3:00 PM CET");
}

TEST(Utf8SpanConverterTest, RejectsInvalidInputsAndMidCodepointSpans) {
  // Unpaired UTF-16 high surrogate round-trips to U+FFFD with the same length;
  // code-point validation must mark all entries `gfx::Range::InvalidRange()`
  // while preserving output size.
  const std::u16string unpaired_utf16 = {u'a', 0xD800, u'b'};
  const std::string unpaired_utf8 = base::UTF16ToUTF8(unpaired_utf16);
  EXPECT_THAT(
      ConvertUtf8SpansToUtf16Ranges(unpaired_utf16, unpaired_utf8,
                                    std::vector<Utf8ByteSpan>{{0, 1}, {1, 2}}),
      ElementsAre(gfx::Range::InvalidRange(), gfx::Range::InvalidRange()));
  const std::u16string lone_low_utf16 = {u'a', 0xDC00, u'b'};
  EXPECT_THAT(ConvertUtf8SpansToUtf16Ranges(lone_low_utf16,
                                            base::UTF16ToUTF8(lone_low_utf16),
                                            std::vector<Utf8ByteSpan>{{0, 1}}),
              ElementsAre(gfx::Range::InvalidRange()));

  // Invalid UTF-8 bytes decode to U+FFFD, so matching against a UTF-16 string
  // that literally contains U+FFFD must still be rejected by UTF-8 validation.
  const std::u16string replacement_utf16 = {u'a', 0xFFFD, u'b'};
  const std::string invalid_utf8 =
      "a\x80"
      "b";
  EXPECT_THAT(ConvertUtf8SpansToUtf16Ranges(replacement_utf16, invalid_utf8,
                                            std::vector<Utf8ByteSpan>{{0, 1}}),
              ElementsAre(gfx::Range::InvalidRange()));

  // Mismatched or length-differing UTF-8 text returns
  // `gfx::Range::InvalidRange()` entries matching input size.
  EXPECT_THAT(ConvertUtf8SpansToUtf16Ranges(u"180°C", "999°C",
                                            std::vector<Utf8ByteSpan>{{0, 3}}),
              ElementsAre(gfx::Range::InvalidRange()));
  EXPECT_THAT(ConvertUtf8SpansToUtf16Ranges(u"180°C", "180°",
                                            std::vector<Utf8ByteSpan>{{0, 3}}),
              ElementsAre(gfx::Range::InvalidRange()));
  EXPECT_THAT(ConvertUtf8SpansToUtf16Ranges(u"180°", "180°C",
                                            std::vector<Utf8ByteSpan>{{0, 3}}),
              ElementsAre(gfx::Range::InvalidRange()));

  // Individual invalid, reversed, out-of-bounds, or mid-codepoint spans become
  // `gfx::Range::InvalidRange()` while valid siblings still convert.
  const std::u16string utf16_text = u"🔥180°C";
  const std::string utf8_text = base::UTF16ToUTF8(utf16_text);
  const size_t temp_start = utf8_text.find("180°C");
  ASSERT_EQ(temp_start, 4u);  // 🔥 is 4 UTF-8 bytes.

  const std::vector<Utf8ByteSpan> mixed_spans = {
      {1, temp_start},                     // Starts mid-emoji.
      {0, 2},                              // Ends mid-emoji.
      {temp_start, temp_start},            // Empty.
      {temp_start + 2, temp_start},        // Reversed.
      {temp_start, utf8_text.size() + 1},  // Out of bounds.
      {temp_start, utf8_text.size()},      // Valid ("180°C").
  };
  const std::vector<gfx::Range> ranges =
      ConvertUtf8SpansToUtf16Ranges(utf16_text, utf8_text, mixed_spans);
  EXPECT_THAT(
      ranges,
      ElementsAre(gfx::Range::InvalidRange(), gfx::Range::InvalidRange(),
                  gfx::Range::InvalidRange(), gfx::Range::InvalidRange(),
                  gfx::Range::InvalidRange(), gfx::Range(2, 7)));
}

}  // namespace
}  // namespace text_selection
