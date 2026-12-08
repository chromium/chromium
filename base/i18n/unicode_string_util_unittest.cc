// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/i18n/unicode_string_util.h"

#include <stdint.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/i18n/icubridge/features.h"
#include "base/i18n/unicodestring.h"
#include "base/strings/string_view_util.h"
#include "base/strings/stringprintf.h"
#include "base/third_party/icu/icu_utf.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/icu/source/common/unicode/normalizer2.h"
#include "third_party/icu/source/common/unicode/uchar.h"
#include "third_party/icu/source/common/unicode/unistr.h"
#include "third_party/icu/source/common/unicode/utf.h"
#include "third_party/icu/source/common/unicode/utf16.h"

namespace base::i18n {

namespace {

// 4 UTF-16 code units: 'a', 2-unit emoji U+1F600 (0xD83D 0xDE00), and 'b'.
constexpr std::u16string_view kAsciiAndEmoji = u"a\U0001F600b";
constexpr char16_t kLeadSurrogate = 0xD83D;
constexpr char16_t kTrailSurrogate = 0xDE00;

std::u16string CodePointToUtf16(UChar32 c) {
  if (U_IS_BMP(c)) {
    return std::u16string(1, static_cast<char16_t>(c));
  }
  return {U16_LEAD(c), U16_TRAIL(c)};
}

std::optional<std::u16string> ExpectedWideOrNarrowFolding(
    const icu::Normalizer2* nfkc,
    UChar32 c) {
  const int32_t type = u_getIntPropertyValue(c, UCHAR_DECOMPOSITION_TYPE);
  if (type != U_DT_WIDE && type != U_DT_NARROW) {
    return std::nullopt;
  }
  icu::UnicodeString decomposition;
  if (!nfkc->getRawDecomposition(c, decomposition)) {
    ADD_FAILURE() << base::StringPrintf("Missing raw decomposition for U+%04X",
                                        c);
    return std::nullopt;
  }
  return UnicodeStringToString16(decomposition);
}

}  // namespace

TEST(UnicodeStringUtilTest, ContainsUnicodeControlOrFormat_UTF8) {
  // Empty and normal UTF-8 strings (including multibyte UTF-8 whose
  // continuation bytes fall in 0x80..0x9F, such as U+20AC '€' = E2 82 AC).
  EXPECT_FALSE(ContainsUnicodeControlOrFormat(""));
  EXPECT_FALSE(ContainsUnicodeControlOrFormat("hello 1"));
  EXPECT_FALSE(ContainsUnicodeControlOrFormat("\u3042"));        // Hiragana A
  EXPECT_FALSE(ContainsUnicodeControlOrFormat("\u20AC"));        // Euro sign
  EXPECT_FALSE(ContainsUnicodeControlOrFormat("a\U0002070Eb"));  // Han char
  EXPECT_FALSE(ContainsUnicodeControlOrFormat("\U000E0100"));    // Mn, not Cf

  // Control characters (Cc)
  EXPECT_TRUE(ContainsUnicodeControlOrFormat(
      base::MakeStringViewWithNulChars("hello\0world")));
  EXPECT_TRUE(ContainsUnicodeControlOrFormat("a\x{1F}b"));  // US
  EXPECT_TRUE(ContainsUnicodeControlOrFormat("a\x{7F}b"));  // DEL
  EXPECT_TRUE(ContainsUnicodeControlOrFormat("a\u0085b"));  // NEL (C2 85)
  EXPECT_TRUE(ContainsUnicodeControlOrFormat("a\u009Fb"));  // APC (C2 9F)

  // Format characters (Cf) - BMP and Supplementary
  EXPECT_TRUE(ContainsUnicodeControlOrFormat("a\u00ADb"));      // Soft Hyphen
  EXPECT_TRUE(ContainsUnicodeControlOrFormat("a\u200Bb"));      // ZWSP
  EXPECT_TRUE(ContainsUnicodeControlOrFormat("a\u200Db"));      // ZWJ
  EXPECT_TRUE(ContainsUnicodeControlOrFormat("a\u200Eb"));      // LRM
  EXPECT_TRUE(ContainsUnicodeControlOrFormat("a\u202Db"));      // LRO
  EXPECT_TRUE(ContainsUnicodeControlOrFormat("a\uFEFFb"));      // BOM
  EXPECT_TRUE(ContainsUnicodeControlOrFormat("a\U000E0001b"));  // Language Tag
  EXPECT_TRUE(ContainsUnicodeControlOrFormat("a\U000E0020b"));  // Tag Space
  EXPECT_TRUE(ContainsUnicodeControlOrFormat("a\U000E007Fb"));  // Cancel Tag

  // Ill-formed UTF-8 byte sequences (including raw Latin-1 0x85 / 0xAD bytes)
  // are ignored rather than misinterpreted as code points.
  EXPECT_FALSE(ContainsUnicodeControlOrFormat("a\x{85}b"));
  EXPECT_FALSE(ContainsUnicodeControlOrFormat("a\x{AD}b"));
  EXPECT_FALSE(ContainsUnicodeControlOrFormat("a\x{FF}b"));
  EXPECT_FALSE(ContainsUnicodeControlOrFormat("a\x{ED}\x{A0}\x{80}b"));
}

TEST(UnicodeStringUtilTest, ContainsUnicodeControlOrFormat_UTF16) {
  // Empty and normal UTF-16 strings
  EXPECT_FALSE(ContainsUnicodeControlOrFormat(u""));
  EXPECT_FALSE(ContainsUnicodeControlOrFormat(u"hello 1 \u3042"));
  EXPECT_FALSE(ContainsUnicodeControlOrFormat(u"a\U0002070Eb"));
  EXPECT_FALSE(ContainsUnicodeControlOrFormat(u"\U000E0100"));  // Mn, not Cf

  // Unpaired surrogates are Cs, not Cc or Cf.
  const std::u16string unpaired_lead = {u'a', 0xD800, u'b'};
  const std::u16string unpaired_trail = {u'a', 0xDC00, u'b'};
  EXPECT_FALSE(ContainsUnicodeControlOrFormat(unpaired_lead));
  EXPECT_FALSE(ContainsUnicodeControlOrFormat(unpaired_trail));

  // Control characters (Cc)
  EXPECT_TRUE(ContainsUnicodeControlOrFormat(
      base::MakeStringViewWithNulChars(u"hello\0world")));
  EXPECT_TRUE(ContainsUnicodeControlOrFormat(u"a\u001Fb"));
  EXPECT_TRUE(ContainsUnicodeControlOrFormat(u"a\u007Fb"));
  EXPECT_TRUE(ContainsUnicodeControlOrFormat(u"a\u0085b"));
  EXPECT_TRUE(ContainsUnicodeControlOrFormat(u"a\u009Fb"));

  // Format characters (Cf) - BMP and Supplementary
  EXPECT_TRUE(ContainsUnicodeControlOrFormat(u"a\u00ADb"));
  EXPECT_TRUE(ContainsUnicodeControlOrFormat(u"a\u200Bb"));
  EXPECT_TRUE(ContainsUnicodeControlOrFormat(u"a\u200Db"));
  EXPECT_TRUE(ContainsUnicodeControlOrFormat(u"hello\u200Eworld"));
  EXPECT_TRUE(ContainsUnicodeControlOrFormat(u"a\u202Db"));
  EXPECT_TRUE(ContainsUnicodeControlOrFormat(u"a\uFEFFb"));
  EXPECT_TRUE(ContainsUnicodeControlOrFormat(u"a\U000E0001b"));
  EXPECT_TRUE(ContainsUnicodeControlOrFormat(u"a\U000E0020b"));
  EXPECT_TRUE(ContainsUnicodeControlOrFormat(u"a\U000E007Fb"));
}

TEST(UnicodeStringUtilTest, ContainsUnicodeControlOrFormatLatin1) {
  EXPECT_FALSE(ContainsUnicodeControlOrFormatLatin1({}));

  const uint8_t kNormalLatin1[] = {'h', 'i', '1', 0xA0, 0xA9, 0xFF};
  EXPECT_FALSE(ContainsUnicodeControlOrFormatLatin1(kNormalLatin1));

  // Control characters (Cc)
  const uint8_t kWithNul[] = {'a', 0x00, 'b'};  // NUL
  const uint8_t kWithUs[] = {'a', 0x1F, 'b'};   // US
  const uint8_t kWithDel[] = {'a', 0x7F, 'b'};  // DEL
  const uint8_t kWithNel[] = {'a', 0x85, 'b'};  // NEL
  const uint8_t kWithApc[] = {'a', 0x9F, 'b'};  // APC
  EXPECT_TRUE(ContainsUnicodeControlOrFormatLatin1(kWithNul));
  EXPECT_TRUE(ContainsUnicodeControlOrFormatLatin1(kWithUs));
  EXPECT_TRUE(ContainsUnicodeControlOrFormatLatin1(kWithDel));
  EXPECT_TRUE(ContainsUnicodeControlOrFormatLatin1(kWithNel));
  EXPECT_TRUE(ContainsUnicodeControlOrFormatLatin1(kWithApc));

  // Format characters (Cf)
  const uint8_t kWithSoftHyphen[] = {'a', 0xAD, 'b'};  // Soft Hyphen
  EXPECT_TRUE(ContainsUnicodeControlOrFormatLatin1(kWithSoftHyphen));
}

TEST(UnicodeStringUtilTest, RemoveUnicodeControlAndFormat_U16) {
  // Empty string
  std::u16string str;
  EXPECT_FALSE(RemoveUnicodeControlAndFormat(str));
  EXPECT_TRUE(str.empty());

  // No change
  str = u"hello";
  EXPECT_FALSE(RemoveUnicodeControlAndFormat(str));
  EXPECT_EQ(str, u"hello");

  // Only control
  str = base::MakeStringViewWithNulChars(u"\0\x1F\x7F");
  EXPECT_TRUE(RemoveUnicodeControlAndFormat(str));
  EXPECT_TRUE(str.empty());

  // Only format
  str = u"\u00AD\u200B\u200D\u200E";
  EXPECT_TRUE(RemoveUnicodeControlAndFormat(str));
  EXPECT_TRUE(str.empty());

  // Mixed (use MakeStringViewWithNulChars to preserve NUL)
  str = base::MakeStringViewWithNulChars(u"a\0b\u200Ec");
  EXPECT_TRUE(RemoveUnicodeControlAndFormat(str));
  EXPECT_EQ(str, u"abc");

  // Supplementary format (U+E0001 Language Tag: H 0xDB40, L 0xDC01)
  str = u"a\U000E0001b";
  ASSERT_EQ(str.length(), 4u);
  EXPECT_TRUE(RemoveUnicodeControlAndFormat(str));
  EXPECT_EQ(str, u"ab");

  // Supplementary normal character (U+2070E Han character) is preserved.
  str = u"a\U0002070Eb";
  std::u16string expected = str;
  EXPECT_FALSE(RemoveUnicodeControlAndFormat(str));
  EXPECT_EQ(str, expected);

  // Unpaired surrogate without any control/format characters: early return
  // leaves the string untouched.
  str = {u'a', 0xD841, u'b'};
  expected = str;
  EXPECT_FALSE(RemoveUnicodeControlAndFormat(str));
  EXPECT_EQ(str, expected);

  // Case 1: Split surrogates that would coalesce into a supplementary Format
  // character (U+E0001: 0xDB40, 0xDC01) when an intervening control/format
  // character is removed are each replaced with U+FFFD.
  str = {u'a', 0xDB40, 0x200B, 0xDC01, u'b'};
  EXPECT_TRUE(RemoveUnicodeControlAndFormat(str));
  EXPECT_EQ(str, u"a\uFFFD\uFFFDb");
  EXPECT_FALSE(ContainsUnicodeControlOrFormat(str));

  // Case 2: Single unpaired lead or trail surrogate alongside a removed
  // control/format character is replaced with U+FFFD.
  str = {u'a', 0xD841, 0x200B, u'b'};
  EXPECT_TRUE(RemoveUnicodeControlAndFormat(str));
  EXPECT_EQ(str, u"a\uFFFDb");

  str = {u'a', 0x200B, 0xDF0E, u'b'};
  EXPECT_TRUE(RemoveUnicodeControlAndFormat(str));
  EXPECT_EQ(str, u"a\uFFFDb");

  // Case 3: Split surrogates that would coalesce into a normal supplementary
  // character (U+2070E: 0xD841, 0xDF0E) when an intervening control/format
  // character is removed are replaced with U+FFFD rather than forming U+2070E.
  str = {u'a', 0xD841, 0x200B, 0xDF0E, u'b'};
  EXPECT_TRUE(RemoveUnicodeControlAndFormat(str));
  EXPECT_EQ(str, u"a\uFFFD\uFFFDb");
}

TEST(FoldToOrdinaryWidthTest, FullWidthAscii) {
  EXPECT_EQ(FoldToOrdinaryWidth(u"\uFF01"), u"!");
  EXPECT_EQ(FoldToOrdinaryWidth(u"\uFF21"), u"A");
  EXPECT_EQ(FoldToOrdinaryWidth(u"\uFF41"), u"a");
  EXPECT_EQ(FoldToOrdinaryWidth(u"\uFF10"), u"0");
  EXPECT_EQ(FoldToOrdinaryWidth(u"\uFF5E"), u"~");
}

TEST(FoldToOrdinaryWidthTest, IdeographicSpace) {
  EXPECT_EQ(FoldToOrdinaryWidth(u"\u3000"), u" ");
}

TEST(FoldToOrdinaryWidthTest, HalfWidthForms) {
  // HALFWIDTH KATAKANA LETTER KA -> KATAKANA LETTER KA.
  EXPECT_EQ(FoldToOrdinaryWidth(u"\uFF76"), u"\u30AB");
  // HALFWIDTH KATAKANA VOICED SOUND MARK -> COMBINING KATAKANA-HIRAGANA VOICED
  // SOUND MARK.
  EXPECT_EQ(FoldToOrdinaryWidth(u"\uFF9E"), u"\u3099");
  // HALFWIDTH IDEOGRAPHIC FULL STOP -> IDEOGRAPHIC FULL STOP.
  EXPECT_EQ(FoldToOrdinaryWidth(u"\uFF61"), u"\u3002");
  // FULLWIDTH LEFT/RIGHT WHITE PARENTHESIS (omitted from CLDR
  // Fullwidth-Halfwidth).
  EXPECT_EQ(FoldToOrdinaryWidth(u"\uFF5F\uFF60"), u"\u2985\u2986");
  // FULLWIDTH WON SIGN -> WON SIGN.
  EXPECT_EQ(FoldToOrdinaryWidth(u"\uFFE6"), u"\u20A9");
}

// Only one mapping step is applied, unlike NFKC/NFKD.
TEST(FoldToOrdinaryWidthTest, SingleStep) {
  // HALFWIDTH HANGUL LETTER KIYEOK -> HANGUL LETTER KIYEOK, not U+1100.
  EXPECT_EQ(FoldToOrdinaryWidth(u"\uFFA1"), u"\u3131");
  // FULLWIDTH MACRON -> MACRON, not U+0020 U+0304.
  EXPECT_EQ(FoldToOrdinaryWidth(u"\uFFE3"), u"\u00AF");
}

TEST(FoldToOrdinaryWidthTest, NoMapping) {
  EXPECT_EQ(FoldToOrdinaryWidth(u"A"), std::nullopt);
  EXPECT_EQ(FoldToOrdinaryWidth(u"\u30AB"), std::nullopt);
  // U+20A9 WON SIGN has East_Asian_Width=Halfwidth, but no decomposition.
  EXPECT_EQ(FoldToOrdinaryWidth(u"\u20A9"), std::nullopt);
  // Hangul Compatibility Jamo (targets of half-width Hangul) stay unchanged.
  EXPECT_EQ(FoldToOrdinaryWidth(u"\u3131\u3164"), std::nullopt);
  // Unassigned inside U+FF00..U+FFFF.
  EXPECT_EQ(FoldToOrdinaryWidth(u"\uFFBF"), std::nullopt);
  // Compatibility mappings other than <wide>/<narrow>: <compat> LATIN SMALL
  // LIGATURE FI, <noBreak> NO-BREAK SPACE and <font> MATHEMATICAL BOLD
  // CAPITAL A.
  EXPECT_EQ(FoldToOrdinaryWidth(u"\uFB01"), std::nullopt);
  EXPECT_EQ(FoldToOrdinaryWidth(u"\u00A0"), std::nullopt);
  EXPECT_EQ(FoldToOrdinaryWidth(u"\U0001D400"), std::nullopt);
}

// Checks every Unicode scalar value against ICU's <wide>/<narrow> decomposition
// data. Consecutive code points outside key ranges that have neither <wide>
// nor <narrow> decompositions are batched for speed and individually checked if
// a batch unexpectedly changes.
TEST(FoldToOrdinaryWidthTest, MatchesIcu) {
  UErrorCode status = U_ZERO_ERROR;
  const icu::Normalizer2* nfkc = icu::Normalizer2::getNFKCInstance(status);
  ASSERT_TRUE(U_SUCCESS(status));

  constexpr int kMaxFailures = 10;
  constexpr size_t kBatchSize = 512;
  int failures = 0;

  auto check_single = [&](UChar32 c) {
    if (failures >= kMaxFailures) {
      return;
    }
    const std::optional<std::u16string> expected =
        ExpectedWideOrNarrowFolding(nfkc, c);
    const std::optional<std::u16string> folded =
        FoldToOrdinaryWidth(CodePointToUtf16(c));
    if (folded != expected) {
      auto format = [](const std::optional<std::u16string>& s) {
        if (!s) {
          return std::string("nullopt");
        }
        std::string out;
        for (char16_t u : *s) {
          if (!out.empty()) {
            out += ' ';
          }
          out += base::StringPrintf("U+%04X", u);
        }
        return out;
      };
      ADD_FAILURE() << base::StringPrintf("U+%04X", c) << ": folded to "
                    << format(folded) << ", expected " << format(expected);
      ++failures;
    }
  };

  std::u16string unchanged_batch;
  std::vector<UChar32> batch_cps;
  unchanged_batch.reserve(kBatchSize * 2);
  batch_cps.reserve(kBatchSize);

  auto flush_batch = [&]() {
    if (batch_cps.empty()) {
      return;
    }
    if (FoldToOrdinaryWidth(unchanged_batch).has_value()) {
      for (UChar32 c : batch_cps) {
        check_single(c);
      }
    }
    unchanged_batch.clear();
    batch_cps.clear();
  };

  for (UChar32 c = 0; c <= 0x10FFFF && failures < kMaxFailures; ++c) {
    if (U_IS_SURROGATE(c)) {
      continue;
    }
    const int32_t type = u_getIntPropertyValue(c, UCHAR_DECOMPOSITION_TYPE);
    const bool test_individually = type == U_DT_WIDE || type == U_DT_NARROW ||
                                   c == 0x20A9 || c == 0x3000 ||
                                   (c >= 0xFF00 && c <= 0xFFFF);
    if (test_individually) {
      flush_batch();
      check_single(c);
    } else {
      unchanged_batch.append(CodePointToUtf16(c));
      batch_cps.push_back(c);
      if (batch_cps.size() >= kBatchSize) {
        flush_batch();
      }
    }
  }
  flush_batch();

  EXPECT_LT(failures, kMaxFailures)
      << "Stopped after " << kMaxFailures << " mismatches";
}

TEST(FoldToOrdinaryWidthTest, String) {
  // Nothing to fold.
  EXPECT_EQ(FoldToOrdinaryWidth(u""), std::nullopt);
  EXPECT_EQ(FoldToOrdinaryWidth(u"hello"), std::nullopt);
  EXPECT_EQ(FoldToOrdinaryWidth(u"\u30AB\u30BF\u30AB\u30CA"), std::nullopt);
  EXPECT_EQ(FoldToOrdinaryWidth(u"a\U0002070Eb"), std::nullopt);

  // Full-width Latin, alone and mixed with other text, at the start, middle
  // and end.
  EXPECT_EQ(FoldToOrdinaryWidth(u"\uFF28\uFF45\uFF4C\uFF4C\uFF4F"), u"Hello");
  EXPECT_EQ(FoldToOrdinaryWidth(u"\uFF21bc"), u"Abc");
  EXPECT_EQ(FoldToOrdinaryWidth(u"a\uFF22c"), u"aBc");
  EXPECT_EQ(FoldToOrdinaryWidth(u"ab\uFF23"), u"abC");
  EXPECT_EQ(FoldToOrdinaryWidth(u"a\u3000b"), u"a b");

  // Half-width katakana; the voiced sound mark folds to a combining mark and
  // is not composed or reordered with adjacent combining marks.
  EXPECT_EQ(FoldToOrdinaryWidth(u"\uFF76\uFF9E"), u"\u30AB\u3099");
  EXPECT_EQ(FoldToOrdinaryWidth(u"\uFF9E\u0300"), u"\u3099\u0300");

  // Embedded NUL code units are preserved.
  EXPECT_EQ(FoldToOrdinaryWidth(base::MakeStringViewWithNulChars(u"a\0\uFF21")),
            base::MakeStringViewWithNulChars(u"a\0A"));

  // Supplementary characters are copied whole.
  EXPECT_EQ(FoldToOrdinaryWidth(u"\U0002070E\uFF21"), u"\U0002070EA");
  EXPECT_EQ(FoldToOrdinaryWidth(u"\uFF21\U0002070E"), u"A\U0002070E");

  // Unpaired surrogates are preserved on ICU4C and replaced with U+FFFD on
  // ICU4X (matching Transliterator::Transliterate).
  const std::u16string lone_lead = {0xD800};
  const std::u16string lone_trail = {0xDFFF};
  const std::u16string lead_then_fullwidth = {0xD841, 0xFF21};
  const std::u16string fullwidth_then_trail = {0xFF21, 0xDF0E};
  const std::u16string unpaired_unchanged = {0xD841, u'a', 0xDF0E};
  const std::u16string between_unpaired = {0xD841, 0xFF21, 0xDF0E};
  if (base::FeatureList::IsEnabled(kUseIcu4xTransliterator)) {
    EXPECT_EQ(FoldToOrdinaryWidth(lone_lead), u"\uFFFD");
    EXPECT_EQ(FoldToOrdinaryWidth(lone_trail), u"\uFFFD");
    EXPECT_EQ(FoldToOrdinaryWidth(lead_then_fullwidth), u"\uFFFDA");
    EXPECT_EQ(FoldToOrdinaryWidth(fullwidth_then_trail), u"A\uFFFD");
    EXPECT_EQ(FoldToOrdinaryWidth(unpaired_unchanged), u"\uFFFDa\uFFFD");
    EXPECT_EQ(FoldToOrdinaryWidth(between_unpaired), u"\uFFFDA\uFFFD");
  } else {
    EXPECT_EQ(FoldToOrdinaryWidth(lone_lead), std::nullopt);
    EXPECT_EQ(FoldToOrdinaryWidth(lone_trail), std::nullopt);
    EXPECT_EQ(FoldToOrdinaryWidth(lead_then_fullwidth),
              (std::u16string{0xD841, u'A'}));
    EXPECT_EQ(FoldToOrdinaryWidth(fullwidth_then_trail),
              (std::u16string{u'A', 0xDF0E}));
    EXPECT_EQ(FoldToOrdinaryWidth(unpaired_unchanged), std::nullopt);
    EXPECT_EQ(FoldToOrdinaryWidth(between_unpaired),
              (std::u16string{0xD841, u'A', 0xDF0E}));
  }
}

// Tests basic length-limiting behavior for `TruncateUTF16ToCodeUnitSize`.
TEST(UnicodeStringUtilTest, TruncateUTF16ToCodeUnitSize_BasicLimits) {
  EXPECT_EQ(TruncateUTF16ToCodeUnitSize(u"", 0), u"");
  EXPECT_EQ(TruncateUTF16ToCodeUnitSize(u"abc", 0), u"");
  EXPECT_EQ(TruncateUTF16ToCodeUnitSize(u"abc", 3), u"abc");
  EXPECT_EQ(TruncateUTF16ToCodeUnitSize(u"abc", 10), u"abc");
  EXPECT_EQ(
      TruncateUTF16ToCodeUnitSize(kAsciiAndEmoji, std::u16string_view::npos),
      kAsciiAndEmoji);
  EXPECT_EQ(TruncateUTF16ToCodeUnitSize(u"abcdef", 3), u"abc");
}

// Tests that `TruncateUTF16ToCodeUnitSize` avoids splitting valid surrogate
// pairs and does not read past a non-null-terminated view boundary.
TEST(UnicodeStringUtilTest, TruncateUTF16ToCodeUnitSize_SurrogatePairs) {
  // Splitting a surrogate pair stops before the lead surrogate.
  EXPECT_EQ(TruncateUTF16ToCodeUnitSize(kAsciiAndEmoji, 2), u"a");
  // Cutting a leading surrogate pair to 1 code unit yields an empty view.
  EXPECT_EQ(TruncateUTF16ToCodeUnitSize(u"\U0001F600", 1), u"");
  // Cutting right after a surrogate pair preserves the complete pair.
  EXPECT_EQ(TruncateUTF16ToCodeUnitSize(kAsciiAndEmoji, 3), u"a\U0001F600");
  // A non-null-terminated view ending at a lead surrogate does not inspect the
  // trailing surrogate sitting past the view's end in the backing buffer.
  EXPECT_EQ(TruncateUTF16ToCodeUnitSize(kAsciiAndEmoji.substr(0, 2), 2),
            kAsciiAndEmoji.substr(0, 2));
}

// Tests that pre-existing unpaired and reversed surrogates are left untouched.
TEST(UnicodeStringUtilTest, TruncateUTF16ToCodeUnitSize_UnpairedSurrogates) {
  // Leading trail surrogate with limit 0 exercises the `i > 0` boundary guard.
  const std::u16string leading_trail = {kTrailSurrogate, u'a'};
  EXPECT_EQ(TruncateUTF16ToCodeUnitSize(leading_trail, 0), u"");

  const std::u16string unpaired_lead = {u'a', kLeadSurrogate, u'b'};
  EXPECT_EQ(TruncateUTF16ToCodeUnitSize(unpaired_lead, 3), unpaired_lead);
  EXPECT_EQ(TruncateUTF16ToCodeUnitSize(unpaired_lead, 2),
            (std::u16string{u'a', kLeadSurrogate}));

  const std::u16string unpaired_trail = {u'a', kTrailSurrogate, u'b'};
  EXPECT_EQ(TruncateUTF16ToCodeUnitSize(unpaired_trail, 2),
            (std::u16string{u'a', kTrailSurrogate}));
  EXPECT_EQ(TruncateUTF16ToCodeUnitSize(unpaired_trail, 1), u"a");

  const std::u16string reversed_surrogates = {kTrailSurrogate, kLeadSurrogate};
  EXPECT_EQ(TruncateUTF16ToCodeUnitSize(reversed_surrogates, 1),
            std::u16string{kTrailSurrogate});
}

// Tests that adjacent unpaired and paired surrogates only back up across valid
// pairs.
TEST(UnicodeStringUtilTest, TruncateUTF16ToCodeUnitSize_AdjacentSurrogates) {
  const std::u16string lead_before_pair = {kLeadSurrogate, kLeadSurrogate,
                                           kTrailSurrogate};
  EXPECT_EQ(TruncateUTF16ToCodeUnitSize(lead_before_pair, 2),
            std::u16string{kLeadSurrogate});

  const std::u16string pair_before_trail = {kLeadSurrogate, kTrailSurrogate,
                                            kTrailSurrogate};
  EXPECT_EQ(TruncateUTF16ToCodeUnitSize(pair_before_trail, 2),
            (std::u16string{kLeadSurrogate, kTrailSurrogate}));
}

// Tests that embedded NUL code units are preserved across truncation.
TEST(UnicodeStringUtilTest, TruncateUTF16ToCodeUnitSize_EmbeddedNul) {
  constexpr std::u16string_view kWithNul =
      base::MakeStringViewWithNulChars(u"a\0\U0001F600b");
  EXPECT_EQ(TruncateUTF16ToCodeUnitSize(kWithNul, 3),
            base::MakeStringViewWithNulChars(u"a\0"));
  EXPECT_EQ(TruncateUTF16ToCodeUnitSize(kWithNul, 4),
            base::MakeStringViewWithNulChars(u"a\0\U0001F600"));
}

TEST(UnicodeStringUtilTest, IsUnicodeDefaultIgnorableCodePoint) {
  // Default ignorable code points, in the BMP and above it.
  EXPECT_TRUE(IsUnicodeDefaultIgnorableCodePoint(0x00AD));  // SOFT HYPHEN
  EXPECT_TRUE(IsUnicodeDefaultIgnorableCodePoint(0x034F));  // CGJ
  // HANGUL CHOSEONG FILLER
  EXPECT_TRUE(IsUnicodeDefaultIgnorableCodePoint(0x115F));
  EXPECT_TRUE(IsUnicodeDefaultIgnorableCodePoint(0x180B));  // MONGOLIAN FVS1
  EXPECT_TRUE(IsUnicodeDefaultIgnorableCodePoint(0x200B));  // ZERO WIDTH SPACE
  EXPECT_TRUE(IsUnicodeDefaultIgnorableCodePoint(0x200C));  // ZWNJ
  EXPECT_TRUE(IsUnicodeDefaultIgnorableCodePoint(0x200D));  // ZWJ
  // LEFT-TO-RIGHT MARK
  EXPECT_TRUE(IsUnicodeDefaultIgnorableCodePoint(0x200E));
  EXPECT_TRUE(IsUnicodeDefaultIgnorableCodePoint(0x2060));  // WORD JOINER
  // Unassigned, reserved
  EXPECT_TRUE(IsUnicodeDefaultIgnorableCodePoint(0x2065));
  EXPECT_TRUE(IsUnicodeDefaultIgnorableCodePoint(0x3164));  // HANGUL FILLER
  // VARIATION SELECTOR-16
  EXPECT_TRUE(IsUnicodeDefaultIgnorableCodePoint(0xFE0F));
  EXPECT_TRUE(IsUnicodeDefaultIgnorableCodePoint(0xFEFF));  // ZWNBSP (BOM)
  // HALFWIDTH HANGUL FILLER
  EXPECT_TRUE(IsUnicodeDefaultIgnorableCodePoint(0xFFA0));
  // SHORTHAND FORMAT LETTER OVERLAP and MUSICAL SYMBOL BEGIN BEAM.
  EXPECT_TRUE(IsUnicodeDefaultIgnorableCodePoint(0x1BCA0));
  EXPECT_TRUE(IsUnicodeDefaultIgnorableCodePoint(0x1D173));
  EXPECT_TRUE(IsUnicodeDefaultIgnorableCodePoint(0xE0001));  // LANGUAGE TAG
  // VARIATION SELECTOR-17
  EXPECT_TRUE(IsUnicodeDefaultIgnorableCodePoint(0xE0100));
  // Unassigned, reserved
  EXPECT_TRUE(IsUnicodeDefaultIgnorableCodePoint(0xE0FFF));

  // Code points that are not default ignorable, including format characters
  // (Cf) that are visible, such as U+0600 and U+FFF9.
  EXPECT_FALSE(IsUnicodeDefaultIgnorableCodePoint(U'a'));
  EXPECT_FALSE(IsUnicodeDefaultIgnorableCodePoint(U' '));
  EXPECT_FALSE(IsUnicodeDefaultIgnorableCodePoint(0x00A0));  // NO-BREAK SPACE
  // COMBINING GRAVE ACCENT
  EXPECT_FALSE(IsUnicodeDefaultIgnorableCodePoint(0x0300));
  // ARABIC NUMBER SIGN
  EXPECT_FALSE(IsUnicodeDefaultIgnorableCodePoint(0x0600));
  // IDEOGRAPHIC SPACE
  EXPECT_FALSE(IsUnicodeDefaultIgnorableCodePoint(0x3000));
  // INTERLINEAR ANNOTATION ANCHOR.
  EXPECT_FALSE(IsUnicodeDefaultIgnorableCodePoint(0xFFF9));
  EXPECT_FALSE(IsUnicodeDefaultIgnorableCodePoint(0x10FFFF));  // Noncharacter

  // Surrogates and values that are not code points.
  EXPECT_FALSE(IsUnicodeDefaultIgnorableCodePoint(0xD800));
  EXPECT_FALSE(IsUnicodeDefaultIgnorableCodePoint(0xDFFF));
  EXPECT_FALSE(IsUnicodeDefaultIgnorableCodePoint(0x110000));
  EXPECT_FALSE(IsUnicodeDefaultIgnorableCodePoint(0xFFFFFFFF));

  // Any type wider than eight bits that converts to char32_t is accepted.
  EXPECT_TRUE(IsUnicodeDefaultIgnorableCodePoint(u'\u200B'));
  EXPECT_FALSE(IsUnicodeDefaultIgnorableCodePoint(u'a'));
  EXPECT_FALSE(IsUnicodeDefaultIgnorableCodePoint(u' '));
  // NO-BREAK SPACE
  EXPECT_FALSE(IsUnicodeDefaultIgnorableCodePoint(u'\u00A0'));
  EXPECT_TRUE(IsUnicodeDefaultIgnorableCodePoint(U'\U000E0001'));
  EXPECT_TRUE(IsUnicodeDefaultIgnorableCodePoint(base_icu::UChar32{0xE0001}));
  EXPECT_FALSE(IsUnicodeDefaultIgnorableCodePoint(base_icu::UChar32{-1}));
}

template <typename T>
concept CanCheckUnicodeDefaultIgnorable =
    requires(T c) { IsUnicodeDefaultIgnorableCodePoint(c); };
static_assert(CanCheckUnicodeDefaultIgnorable<char16_t>);
static_assert(CanCheckUnicodeDefaultIgnorable<char32_t>);
static_assert(CanCheckUnicodeDefaultIgnorable<base_icu::UChar32>);
static_assert(!CanCheckUnicodeDefaultIgnorable<char>);
static_assert(!CanCheckUnicodeDefaultIgnorable<unsigned char>);
static_assert(!CanCheckUnicodeDefaultIgnorable<std::u16string_view>);

TEST(UnicodeStringUtilTest, IsUnicodeWidthVariant) {
  // <wide>: IDEOGRAPHIC SPACE and full-width ASCII and signs.
  EXPECT_TRUE(IsUnicodeWidthVariant(0x3000));
  EXPECT_TRUE(IsUnicodeWidthVariant(0xFF01));  // FULLWIDTH EXCLAMATION MARK
  EXPECT_TRUE(IsUnicodeWidthVariant(0xFF21));  // FULLWIDTH LATIN CAPITAL A
  EXPECT_TRUE(IsUnicodeWidthVariant(0xFF5E));  // FULLWIDTH TILDE
  // FULLWIDTH LEFT WHITE PARENTHESIS
  EXPECT_TRUE(IsUnicodeWidthVariant(0xFF5F));
  EXPECT_TRUE(IsUnicodeWidthVariant(0xFFE6));  // FULLWIDTH WON SIGN
  // <narrow>: half-width katakana, Hangul and signs.
  // HALFWIDTH IDEOGRAPHIC FULL STOP
  EXPECT_TRUE(IsUnicodeWidthVariant(0xFF61));
  EXPECT_TRUE(IsUnicodeWidthVariant(0xFF76));  // HALFWIDTH KATAKANA LETTER KA
  // HALFWIDTH KATAKANA VOICED SOUND MARK
  EXPECT_TRUE(IsUnicodeWidthVariant(0xFF9E));
  // HALFWIDTH HANGUL FILLER, which is also default ignorable.
  EXPECT_TRUE(IsUnicodeWidthVariant(0xFFA0));
  // HALFWIDTH HANGUL LETTER KIYEOK
  EXPECT_TRUE(IsUnicodeWidthVariant(0xFFA1));
  EXPECT_TRUE(IsUnicodeWidthVariant(0xFFEE));  // HALFWIDTH WHITE CIRCLE

  // Not width variants: ordinary forms, including the targets of folding,
  // and other compatibility characters.
  EXPECT_FALSE(IsUnicodeWidthVariant(U'A'));
  EXPECT_FALSE(IsUnicodeWidthVariant(U' '));
  EXPECT_FALSE(IsUnicodeWidthVariant(0x30AB));  // KATAKANA LETTER KA
  EXPECT_FALSE(IsUnicodeWidthVariant(0x3131));  // HANGUL LETTER KIYEOK
  // WON SIGN has East_Asian_Width=Halfwidth, but no decomposition.
  EXPECT_FALSE(IsUnicodeWidthVariant(0x20A9));
  // <noBreak> NO-BREAK SPACE, <compat> LATIN SMALL LIGATURE FI and <font>
  // MATHEMATICAL BOLD CAPITAL A.
  EXPECT_FALSE(IsUnicodeWidthVariant(0x00A0));
  EXPECT_FALSE(IsUnicodeWidthVariant(0xFB01));
  EXPECT_FALSE(IsUnicodeWidthVariant(0x1D400));
  // Unassigned inside the Halfwidth and Fullwidth Forms block.
  EXPECT_FALSE(IsUnicodeWidthVariant(0xFFBF));

  // Surrogates and values that are not code points.
  EXPECT_FALSE(IsUnicodeWidthVariant(0xD800));
  EXPECT_FALSE(IsUnicodeWidthVariant(0xDFFF));
  EXPECT_FALSE(IsUnicodeWidthVariant(0x110000));
  EXPECT_FALSE(IsUnicodeWidthVariant(0xFFFFFFFF));

  // Any type wider than eight bits that converts to char32_t is accepted.
  EXPECT_TRUE(IsUnicodeWidthVariant(u'\uFF21'));
  EXPECT_FALSE(IsUnicodeWidthVariant(u'A'));
  EXPECT_TRUE(IsUnicodeWidthVariant(U'\u3000'));
  EXPECT_TRUE(IsUnicodeWidthVariant(base_icu::UChar32{0xFF76}));
  EXPECT_FALSE(IsUnicodeWidthVariant(base_icu::UChar32{-1}));
}

// Checks that IsUnicodeWidthVariant() returns true for exactly the code points
// FoldToOrdinaryWidth() changes. All of them are U+3000 or in U+FF01..U+FFEE,
// so FoldToOrdinaryWidth() is compared over those ranges only, and the rest of
// the code space is checked to have no width variant. FoldToOrdinaryWidthTest.
// MatchesIcu checks the folding itself for every code point.
TEST(UnicodeStringUtilTest, IsUnicodeWidthVariantMatchesFoldToOrdinaryWidth) {
  auto in_width_variant_ranges = [](UChar32 c) {
    return c == 0x3000 || (c >= 0xFF01 && c <= 0xFFEE);
  };
  size_t count = 0;
  for (UChar32 c = 0; c <= 0x10FFFF; ++c) {
    if (!in_width_variant_ranges(c)) {
      EXPECT_FALSE(IsUnicodeWidthVariant(c)) << base::StringPrintf("U+%04X", c);
      continue;
    }
    EXPECT_EQ(IsUnicodeWidthVariant(c),
              FoldToOrdinaryWidth(CodePointToUtf16(c)).has_value())
        << base::StringPrintf("U+%04X", c);
    if (IsUnicodeWidthVariant(c)) {
      ++count;
    }
  }
  // U+3000, the 94 full-width forms of ASCII U+FF01..U+FF5E, and 131 more in
  // U+FF5F..U+FFEE. This and the ranges above are as of ICU's current Unicode
  // version. If an ICU update adds a width variant, update them, and check that
  // FoldToOrdinaryWidth() folds the new code point.
  EXPECT_EQ(count, 226u);
}

template <typename T>
concept CanCheckUnicodeWidthVariant =
    requires(T c) { IsUnicodeWidthVariant(c); };
static_assert(CanCheckUnicodeWidthVariant<char16_t>);
static_assert(CanCheckUnicodeWidthVariant<char32_t>);
static_assert(CanCheckUnicodeWidthVariant<base_icu::UChar32>);
static_assert(!CanCheckUnicodeWidthVariant<char>);
static_assert(!CanCheckUnicodeWidthVariant<unsigned char>);
static_assert(!CanCheckUnicodeWidthVariant<std::u16string_view>);

}  // namespace base::i18n
