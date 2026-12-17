// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "pdf/pdf_utils/text_util.h"

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <string_view>
#include <vector>

#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/range/range.h"

namespace chrome_pdf {

namespace {

// Returns the characters of `text`, which must not have surrogate pairs, the
// way PDFium has the characters of a page.
std::vector<uint32_t> ToChars(std::u16string_view text) {
  return std::vector<uint32_t>(text.begin(), text.end());
}

// Returns the text of the segment that the character at `index` of `text` is
// in, in square brackets if the segment is not a word. `text` must not have
// surrogate pairs.
std::u16string SegmentAt(std::u16string_view text, size_t index) {
  const TextSegment segment = GetWordSegmentAt(ToChars(text), index);
  const std::u16string result(
      text.substr(segment.range.start(), segment.range.length()));
  return segment.is_word ? result : u"[" + result + u"]";
}

}  // namespace

TEST(TextUtilTest, GetWordSegmentAt) {
  EXPECT_EQ(u"jam", SegmentAt(u"jam kite", 0));
  EXPECT_EQ(u"jam", SegmentAt(u"jam kite", 2));
  EXPECT_EQ(u"[ ]", SegmentAt(u"jam kite", 3));
  EXPECT_EQ(u"kite", SegmentAt(u"jam kite", 4));
  EXPECT_EQ(u"kite", SegmentAt(u"jam kite", 7));
  EXPECT_EQ(u"jam", SegmentAt(u"jam", 1));

  EXPECT_EQ((TextSegment{.range = gfx::Range(4, 8), .is_word = true}),
            GetWordSegmentAt(ToChars(u"jam kite tin"), 6));
  EXPECT_EQ((TextSegment{.range = gfx::Range(3, 4), .is_word = false}),
            GetWordSegmentAt(ToChars(u"jam kite tin"), 3));
}

// These are the same with IsWordBoundary().
TEST(TextUtilTest, GetWordSegmentAtAsciiPunctuation) {
  EXPECT_EQ(u"jam", SegmentAt(u"(jam, kite)", 1));
  EXPECT_EQ(u"[(]", SegmentAt(u"(jam, kite)", 0));
  EXPECT_EQ(u"[,]", SegmentAt(u"(jam, kite)", 4));
  EXPECT_EQ(u"well", SegmentAt(u"well-known", 0));
  EXPECT_EQ(u"[-]", SegmentAt(u"well-known", 4));
  EXPECT_EQ(u"known", SegmentAt(u"well-known", 5));
  EXPECT_EQ(u"jam_kite", SegmentAt(u"jam_kite", 5));
  EXPECT_EQ(u"jam", SegmentAt(u"jam\u200Bkite", 0));
}

// Characters that are part of a word only between letters or digits.
TEST(TextUtilTest, GetWordSegmentAtInsideWords) {
  EXPECT_EQ(u"don't", SegmentAt(u"don't go", 0));
  EXPECT_EQ(u"don't", SegmentAt(u"don't go", 4));
  EXPECT_EQ(u"don\u2019t", SegmentAt(u"don\u2019t go", 1));
  EXPECT_EQ(u"jam", SegmentAt(u"'jam' kite", 2));
  EXPECT_EQ(u"3.14", SegmentAt(u"pi is 3.14.", 6));
  EXPECT_EQ(u"[.]", SegmentAt(u"pi is 3.14.", 10));
  EXPECT_EQ(u"1,000", SegmentAt(u"1,000 kites", 3));
  EXPECT_EQ(u"kite", SegmentAt(u"jam. kite", 5));
  EXPECT_EQ(u"jam", SegmentAt(u"jam. kite", 1));
}

// Punctuation and spaces that are not ASCII.
TEST(TextUtilTest, GetWordSegmentAtNonAsciiPunctuation) {
  EXPECT_EQ(u"jam", SegmentAt(u"\u201Cjam\u201D\u2014kite", 2));
  EXPECT_EQ(u"[\u201C]", SegmentAt(u"\u201Cjam\u201D\u2014kite", 0));
  EXPECT_EQ(u"[\u2014]", SegmentAt(u"\u201Cjam\u201D\u2014kite", 5));
  EXPECT_EQ(u"kite", SegmentAt(u"\u201Cjam\u201D\u2014kite", 6));
  EXPECT_EQ(u"jam", SegmentAt(u"jam\u00A0kite", 0));
  EXPECT_EQ(u"jam", SegmentAt(u"jam\u2026", 1));
  EXPECT_EQ(u"jam", SegmentAt(u"\u00ABjam\u00BB", 1));
  EXPECT_EQ(u"jam", SegmentAt(u"jam\u3002kite", 1));
}

// Letters that are not ASCII are part of words, as with IsWordBoundary().
TEST(TextUtilTest, GetWordSegmentAtNonAsciiLetters) {
  EXPECT_EQ(u"naïve", SegmentAt(u"a naïve kite", 4));
  EXPECT_EQ(u"život", SegmentAt(u"život je", 0));
  EXPECT_EQ(u"\uFB01sh", SegmentAt(u"a \uFB01sh", 2));
  EXPECT_EQ(u"κόσμος", SegmentAt(u"κόσμος kite", 3));
}

// PDFium can have a character outside the Basic Multilingual Plane as one
// character, or as two surrogates.
TEST(TextUtilTest, GetWordSegmentAtNonBmp) {
  // U+1D4BF MATHEMATICAL SCRIPT SMALL J is a letter.
  const std::vector<uint32_t> code_points = {0x1D4BF, 'a', 'm', ' ', 'k'};
  EXPECT_EQ((TextSegment{.range = gfx::Range(0, 3), .is_word = true}),
            GetWordSegmentAt(code_points, 0));
  EXPECT_EQ((TextSegment{.range = gfx::Range(0, 3), .is_word = true}),
            GetWordSegmentAt(code_points, 2));
  EXPECT_EQ((TextSegment{.range = gfx::Range(4, 5), .is_word = true}),
            GetWordSegmentAt(code_points, 4));

  const std::vector<uint32_t> surrogates = {0xD835, 0xDCBF, 'a', 'm', ' ', 'k'};
  EXPECT_EQ((TextSegment{.range = gfx::Range(0, 4), .is_word = true}),
            GetWordSegmentAt(surrogates, 1));
  EXPECT_EQ((TextSegment{.range = gfx::Range(0, 4), .is_word = true}),
            GetWordSegmentAt(surrogates, 3));
  EXPECT_EQ((TextSegment{.range = gfx::Range(5, 6), .is_word = true}),
            GetWordSegmentAt(surrogates, 5));

  // Not a code point.
  const std::vector<uint32_t> invalid = {'j', 'a', 0x110000, 'm'};
  EXPECT_EQ((TextSegment{.range = gfx::Range(0, 2), .is_word = true}),
            GetWordSegmentAt(invalid, 0));
  EXPECT_EQ((TextSegment{.range = gfx::Range(3, 4), .is_word = true}),
            GetWordSegmentAt(invalid, 3));
}

// Thai has no spaces between words. ICU finds them with a dictionary.
TEST(TextUtilTest, GetWordSegmentAtThai) {
  const std::u16string text = u"พิมพ์น้อยลง";
  EXPECT_EQ(u"พิมพ์", SegmentAt(text, 0));
  EXPECT_EQ(u"น้อย", SegmentAt(text, 6));
  EXPECT_EQ(u"ลง", SegmentAt(text, 10));
}

// The dictionary for Chinese and Japanese is not shipped on mobile.
#if !(BUILDFLAG(IS_IOS) || BUILDFLAG(IS_ANDROID))
TEST(TextUtilTest, GetWordSegmentAtChinese) {
  const std::u16string text = u"瀏覽速度飛快";
  EXPECT_EQ(u"瀏覽", SegmentAt(text, 0));
  EXPECT_EQ(u"瀏覽", SegmentAt(text, 1));
  EXPECT_EQ(u"速度", SegmentAt(text, 2));
  EXPECT_EQ(u"飛快", SegmentAt(text, 5));
}

TEST(TextUtilTest, GetWordSegmentAtJapanese) {
  const std::u16string text = u"モバイルでも";
  EXPECT_EQ(u"モバイル", SegmentAt(text, 0));
  EXPECT_EQ(u"モバイル", SegmentAt(text, 3));
  EXPECT_EQ(u"でも", SegmentAt(text, 4));
}
#endif  // !(BUILDFLAG(IS_IOS) || BUILDFLAG(IS_ANDROID))

TEST(TextUtilTest, GetGraphemeClusterAt) {
  // Characters that are clusters of their own.
  EXPECT_EQ(gfx::Range(0, 1), GetGraphemeClusterAt(ToChars(u"jam"), 0));
  EXPECT_EQ(gfx::Range(2, 3), GetGraphemeClusterAt(ToChars(u"jam"), 2));
  EXPECT_EQ(gfx::Range(2, 3), GetGraphemeClusterAt(ToChars(u"naïve"), 2));

  // A letter with one and with two combining marks.
  const std::vector<uint32_t> latin = ToChars(u"ae\u0301o\u0302\u0301u");
  EXPECT_EQ(gfx::Range(0, 1), GetGraphemeClusterAt(latin, 0));
  EXPECT_EQ(gfx::Range(1, 3), GetGraphemeClusterAt(latin, 1));
  EXPECT_EQ(gfx::Range(1, 3), GetGraphemeClusterAt(latin, 2));
  EXPECT_EQ(gfx::Range(3, 6), GetGraphemeClusterAt(latin, 3));
  EXPECT_EQ(gfx::Range(3, 6), GetGraphemeClusterAt(latin, 4));
  EXPECT_EQ(gfx::Range(3, 6), GetGraphemeClusterAt(latin, 5));
  EXPECT_EQ(gfx::Range(6, 7), GetGraphemeClusterAt(latin, 6));

  // A Thai word whose first letter has a vowel sign.
  const std::vector<uint32_t> thai = ToChars(u"\u0E09\u0E31\u0E19");
  EXPECT_EQ(gfx::Range(0, 2), GetGraphemeClusterAt(thai, 0));
  EXPECT_EQ(gfx::Range(0, 2), GetGraphemeClusterAt(thai, 1));
  EXPECT_EQ(gfx::Range(2, 3), GetGraphemeClusterAt(thai, 2));
}

TEST(TextUtilTest, GetGraphemeClusterAtNonBmp) {
  // A thumbs up with a skin tone, as code points.
  const std::vector<uint32_t> code_points = {'a', 0x1F44D, 0x1F3FD, 'b'};
  EXPECT_EQ(gfx::Range(0, 1), GetGraphemeClusterAt(code_points, 0));
  EXPECT_EQ(gfx::Range(1, 3), GetGraphemeClusterAt(code_points, 1));
  EXPECT_EQ(gfx::Range(1, 3), GetGraphemeClusterAt(code_points, 2));
  EXPECT_EQ(gfx::Range(3, 4), GetGraphemeClusterAt(code_points, 3));

  // The thumbs up as two surrogates that are characters of their own.
  const std::vector<uint32_t> surrogates = {'a', 0xD83D, 0xDC4D, 'b'};
  EXPECT_EQ(gfx::Range(1, 3), GetGraphemeClusterAt(surrogates, 1));
  EXPECT_EQ(gfx::Range(1, 3), GetGraphemeClusterAt(surrogates, 2));
  EXPECT_EQ(gfx::Range(3, 4), GetGraphemeClusterAt(surrogates, 3));
}

}  // namespace chrome_pdf
