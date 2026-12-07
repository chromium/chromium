// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/spellcheck/renderer/document_custom_dictionary.h"

#include <unicode/uchar.h>
#include <unicode/unorm2.h>
#include <unicode/utf16.h>

#include <string>
#include <tuple>
#include <vector>

#include "base/containers/span.h"
#include "base/i18n/icubridge/icu_bridge.h"
#include "base/i18n/icubridge/normalizer.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "components/spellcheck/common/spellcheck_common.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::UnorderedElementsAre;

TEST(DocumentCustomDictionaryTest, StartsEmpty) {
  DocumentCustomDictionary dictionary;
  EXPECT_TRUE(dictionary.empty());
  EXPECT_EQ(0u, dictionary.size());
  EXPECT_FALSE(dictionary.Contains(u"Pikachu"));
  EXPECT_THAT(dictionary.GetWords(), IsEmpty());
}

TEST(DocumentCustomDictionaryTest, AddAndRemove) {
  DocumentCustomDictionary dictionary;
  EXPECT_THAT(dictionary.Update({"Pikachu", "destruynn"}, {}),
              UnorderedElementsAre(u"Pikachu", u"destruynn"));
  EXPECT_EQ(2u, dictionary.size());
  EXPECT_TRUE(dictionary.Contains(u"Pikachu"));
  EXPECT_TRUE(dictionary.Contains(u"destruynn"));

  EXPECT_THAT(dictionary.Update({}, {"destruynn"}), IsEmpty());
  EXPECT_EQ(1u, dictionary.size());
  EXPECT_TRUE(dictionary.Contains(u"Pikachu"));
  EXPECT_FALSE(dictionary.Contains(u"destruynn"));
}

TEST(DocumentCustomDictionaryTest, IsCaseSensitive) {
  DocumentCustomDictionary dictionary;
  std::ignore = dictionary.Update({"Pikachu"}, {});
  EXPECT_FALSE(dictionary.Contains(u"pikachu"));
  EXPECT_FALSE(dictionary.Contains(u"PIKACHU"));
  EXPECT_FALSE(dictionary.Contains(u"Pikach"));
  EXPECT_FALSE(dictionary.Contains(u"Pikachus"));
  EXPECT_FALSE(dictionary.Contains(u""));
}

TEST(DocumentCustomDictionaryTest, MatchesNonAsciiWords) {
  DocumentCustomDictionary dictionary;
  // "привет" in UTF-8.
  std::ignore = dictionary.Update(
      {"\xD0\xBF\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82"}, {});
  EXPECT_TRUE(dictionary.Contains(u"привет"));
}

TEST(DocumentCustomDictionaryTest, ReturnsOnlyNewWords) {
  DocumentCustomDictionary dictionary;
  std::ignore = dictionary.Update({"alpha"}, {});
  EXPECT_THAT(dictionary.Update({"alpha", "beta", "beta"}, {}),
              ElementsAre(u"beta"));
  EXPECT_EQ(2u, dictionary.size());
}

TEST(DocumentCustomDictionaryTest, AppliesRemovalsBeforeAdditions) {
  DocumentCustomDictionary dictionary;
  std::ignore = dictionary.Update({"alpha"}, {});
  // A word both removed and added in one update ends up in the dictionary,
  // and is reported as added.
  EXPECT_THAT(dictionary.Update({"alpha"}, {"alpha"}), ElementsAre(u"alpha"));
  EXPECT_TRUE(dictionary.Contains(u"alpha"));
}

TEST(DocumentCustomDictionaryTest, SkipsOverlongWords) {
  DocumentCustomDictionary dictionary;
  const std::string longest(spellcheck::kMaxDocumentCustomDictionaryWordBytes,
                            'a');
  const std::string overlong(
      spellcheck::kMaxDocumentCustomDictionaryWordBytes + 1, 'b');
  EXPECT_THAT(dictionary.Update({overlong, longest, "valid"}, {}),
              UnorderedElementsAre(base::UTF8ToUTF16(longest), u"valid"));
  EXPECT_EQ(2u, dictionary.size());
}

TEST(DocumentCustomDictionaryTest, EnforcesWordCountCap) {
  DocumentCustomDictionary dictionary;
  std::vector<std::string> words;
  words.reserve(spellcheck::kMaxDocumentCustomDictionaryWords + 1);
  for (size_t i = 0; i < spellcheck::kMaxDocumentCustomDictionaryWords + 1;
       ++i) {
    words.push_back("word" + base::NumberToString(i));
  }
  EXPECT_EQ(spellcheck::kMaxDocumentCustomDictionaryWords,
            dictionary.Update(words, {}).size());
  EXPECT_EQ(spellcheck::kMaxDocumentCustomDictionaryWords, dictionary.size());
  EXPECT_FALSE(dictionary.Contains(
      u"word" +
      base::NumberToString16(spellcheck::kMaxDocumentCustomDictionaryWords)));

  // The cap bounds the words held at once, so removing a word makes room.
  EXPECT_THAT(dictionary.Update({"extra"}, {"word0"}), ElementsAre(u"extra"));
  EXPECT_EQ(spellcheck::kMaxDocumentCustomDictionaryWords, dictionary.size());
}

TEST(DocumentCustomDictionaryTest, GetWordsIsSorted) {
  DocumentCustomDictionary dictionary;
  std::ignore = dictionary.Update({"zeta", "alpha", "Pikachu"}, {});
  EXPECT_THAT(dictionary.GetWords(),
              ElementsAre(u"Pikachu", u"alpha", u"zeta"));
}

TEST(DocumentCustomDictionaryTest, Clear) {
  DocumentCustomDictionary dictionary;
  std::ignore = dictionary.Update({"alpha", "beta"}, {});
  dictionary.Clear();
  EXPECT_TRUE(dictionary.empty());
  EXPECT_FALSE(dictionary.Contains(u"alpha"));
}

// Verifies Normalize() on both sides of its fast path: text made only of code
// points below U+0300 is returned unchanged without ICU, and anything else is
// normalized to NFC.
TEST(DocumentCustomDictionaryNormalizeTest, NormalizesToNfc) {
  // Fast path: ASCII, Latin-1 (U+00FA) and the last code point below the
  // threshold (U+02FF) are already in NFC.
  EXPECT_EQ(DocumentCustomDictionary::Normalize(u"Pikachu"), u"Pikachu");
  EXPECT_EQ(DocumentCustomDictionary::Normalize(u"Pikach\u00fa"),
            u"Pikach\u00fa");
  EXPECT_EQ(DocumentCustomDictionary::Normalize(u"a\u02ff"), u"a\u02ff");
  EXPECT_EQ(DocumentCustomDictionary::Normalize(u""), u"");

  // ICU path: U+0300, the first code point at the threshold, composes with the
  // preceding base letter.
  EXPECT_EQ(DocumentCustomDictionary::Normalize(u"a\u0300"), u"\u00e0");
  EXPECT_EQ(DocumentCustomDictionary::Normalize(u"Pikachu\u0301"),
            u"Pikach\u00fa");
  // Code points from U+0300 on must reach ICU even after a fast-path letter:
  // a mark that follows a precomposed letter with no further composition is
  // kept, marks are reordered by combining class before composing, and marks
  // compose in sequence (U+1EBF is e with circumflex and acute).
  EXPECT_EQ(DocumentCustomDictionary::Normalize(u"\u00e0\u0301"),
            u"\u00e0\u0301");
  EXPECT_EQ(DocumentCustomDictionary::Normalize(u"a\u0301\u0323"),
            u"\u1ea1\u0301");
  EXPECT_EQ(DocumentCustomDictionary::Normalize(u"e\u0302\u0301"), u"\u1ebf");
  // Hangul conjoining jamo compose into a syllable.
  EXPECT_EQ(DocumentCustomDictionary::Normalize(u"\u1112\u1161\u11ab"),
            u"\ud55c");
}

// Checks, against ICU's Unicode data, the assumptions behind the fast path for
// code points below U+0300, other than U+00AD SOFT HYPHEN, which Normalize()
// and WordsContain() treat as already normalized without looking up any Unicode
// property. Unicode gives no stability guarantee for
// Default_Ignorable_Code_Point, so this fails if an ICU update ever makes the
// fast path skip work that normalization would do.
TEST(DocumentCustomDictionaryNormalizeTest, FastPathMatchesUnicodeData) {
  for (UChar32 c = 0; c < 0x0300; ++c) {
    SCOPED_TRACE(base::StringPrintf("U+%04X", c));
    // Step 1: U+00AD is the only default ignorable code point below U+0300.
    EXPECT_EQ(u_hasBinaryProperty(c, UCHAR_DEFAULT_IGNORABLE_CODE_POINT),
              c == 0x00AD);
    // Step 2: the code point has NFC_Quick_Check=Yes, so it is in NFC on its
    // own and never composes with a preceding code point, and combining class
    // 0, so it never reorders with one. Then any string of such code points is
    // in NFC, since none of them decomposes, composes with the code point
    // before it, or is reordered.
    EXPECT_EQ(u_getIntPropertyValue(c, UCHAR_NFC_QUICK_CHECK), UNORM_YES);
    EXPECT_EQ(u_getCombiningClass(c), 0);

    // End to end: a leading U+00AD SOFT HYPHEN always sends the word down the
    // full normalization path, which removes it and must leave the rest as the
    // fast path would.
    const std::u16string code_point_string(1, static_cast<char16_t>(c));
    const std::u16string expected =
        c == 0x00AD ? u"a" : u"a" + code_point_string;
    EXPECT_EQ(DocumentCustomDictionary::Normalize(u"\u00ad" + expected),
              expected);
  }
}

// Verifies that Normalize() removes default ignorable code points, other than
// CGJ, ZWNJ and ZWJ, before composing.
TEST(DocumentCustomDictionaryNormalizeTest, RemovesDefaultIgnorables) {
  // U+00AD SOFT HYPHEN is the only ignorable below the fast-path threshold.
  EXPECT_EQ(DocumentCustomDictionary::Normalize(u"Wol\u00advic"), u"Wolvic");
  // Bidi marks, zero width space, word joiner and BOM.
  EXPECT_EQ(DocumentCustomDictionary::Normalize(
                u"\u200eWol\u200bv\u2060i\ufeffc\u200f"),
            u"Wolvic");
  // Variation selectors, including a supplementary one (U+E0100), and a tag
  // character (U+E0041).
  EXPECT_EQ(
      DocumentCustomDictionary::Normalize(u"\u845b\ufe00\U000e0100x\U000e0041"),
      u"\u845bx");
  // U+034F COMBINING GRAPHEME JOINER is kept, so it still blocks composition
  // and canonical reordering. With CGJ, Hebrew bet + patah (ccc 17) + hiriq
  // (ccc 14) keeps its order; without it, NFC puts hiriq first.
  EXPECT_EQ(DocumentCustomDictionary::Normalize(u"a\u034f\u0301"),
            u"a\u034f\u0301");
  EXPECT_EQ(DocumentCustomDictionary::Normalize(u"\u05d1\u05b7\u034f\u05b4"),
            u"\u05d1\u05b7\u034f\u05b4");
  EXPECT_EQ(DocumentCustomDictionary::Normalize(u"\u05d1\u05b7\u05b4"),
            u"\u05d1\u05b4\u05b7");
  // ZWNJ (Persian) and ZWJ are kept.
  EXPECT_EQ(DocumentCustomDictionary::Normalize(
                u"\u0645\u06cc\u200c\u062e\u0648\u0627\u0647\u0645"),
            u"\u0645\u06cc\u200c\u062e\u0648\u0627\u0647\u0645");
  EXPECT_EQ(DocumentCustomDictionary::Normalize(u"\u0915\u094d\u200d"),
            u"\u0915\u094d\u200d");
  // A word made only of ignorables normalizes to the empty string.
  EXPECT_EQ(DocumentCustomDictionary::Normalize(u"\u00ad\u200b\ufe0f"), u"");
}

// Verifies WordsContain() never matches against an empty set, whatever the
// word, so its early return for documents that never used the
// SpellCheckCustomDictionary API can't change a lookup result.
TEST(DocumentCustomDictionaryWordsContainTest, EmptySetMatchesNothing) {
  const DocumentCustomDictionary::Words empty_words;
  EXPECT_FALSE(DocumentCustomDictionary::WordsContain(empty_words, u""));
  // Fast-path (below U+0300) and ICU-path (decomposed U+0301) words.
  EXPECT_FALSE(DocumentCustomDictionary::WordsContain(empty_words, u"Pikachu"));
  EXPECT_FALSE(
      DocumentCustomDictionary::WordsContain(empty_words, u"Pikachu\u0301"));
}

// Counterpart of EmptySetMatchesNothing for a non-empty set: a word matches in
// any normalization form, and other words and the empty word don't.
TEST(DocumentCustomDictionaryWordsContainTest, NonEmptySetMatchesAcrossForms) {
  const DocumentCustomDictionary::Words words = {u"Pikach\u00fa"};
  EXPECT_TRUE(DocumentCustomDictionary::WordsContain(words, u"Pikach\u00fa"));
  EXPECT_TRUE(DocumentCustomDictionary::WordsContain(words, u"Pikachu\u0301"));
  EXPECT_FALSE(DocumentCustomDictionary::WordsContain(words, u"Pikachu"));
  EXPECT_FALSE(DocumentCustomDictionary::WordsContain(words, u""));
}

// Verifies that a word matches across invisible characters.
TEST(DocumentCustomDictionaryWordsContainTest, MatchesAcrossIgnorables) {
  const DocumentCustomDictionary::Words words = {u"Wolvic"};
  EXPECT_TRUE(DocumentCustomDictionary::WordsContain(words, u"Wol\u00advic"));
  // Case still has to match.
  EXPECT_FALSE(DocumentCustomDictionary::WordsContain(words, u"wol\u00advic"));
  // A text word made only of ignorables matches nothing.
  EXPECT_FALSE(DocumentCustomDictionary::WordsContain(words, u"\u200b"));
}

// Verifies the path in WordsContain() that looks a word up as it is, without
// normalizing it: it may only be taken for a word that normalization leaves
// unchanged. With the set holding just the word itself, the lookup matches
// exactly when normalizing leaves the word unchanged, whichever path it takes;
// taking the as-is path for any other word would match wrongly. Every code
// point that normalization could change, alone or after "a", is checked both
// ways, and a few sequences cover the canonical order of combining marks.
TEST(DocumentCustomDictionaryWordsContainTest, LooksUpAsIsOnlyWhenNormalized) {
  const base::i18n::IcuBridge::Normalizer& normalizer =
      base::i18n::IcuBridge::GetInstance().normalizer();
  // Step 1 of normalization always changes a word it applies to, so a word is
  // unchanged by normalization exactly when step 1 doesn't apply and NFC
  // leaves it unchanged.
  auto is_normalized = [&normalizer](const std::u16string& word) {
    const base::span<const char16_t> word_span(word);
    size_t i = 0;
    while (i < word_span.size()) {
      UChar32 c;
      U16_NEXT(word_span, i, word_span.size(), c);
      if (c != 0x034F && c != 0x200C && c != 0x200D &&
          u_hasBinaryProperty(c, UCHAR_DEFAULT_IGNORABLE_CODE_POINT)) {
        return false;
      }
    }
    return normalizer.Normalize(
               base::i18n::IcuBridge::Normalizer::NormalizationForm::NFC,
               word) == word;
  };
  auto check = [&is_normalized](const std::u16string& word) {
    EXPECT_EQ(DocumentCustomDictionary::WordsContain({word}, word),
              is_normalized(word))
        << base::UTF16ToUTF8(word);
  };

  for (UChar32 c = 0; c <= 0x10FFFF; ++c) {
    if (U_IS_SURROGATE(c)) {
      continue;
    }
    // Skip, to keep the test fast, the code points that can't make it fail:
    // one that is in NFC on its own and never composes with a preceding
    // character (NFC_Quick_Check=Yes), is never reordered (combining class 0)
    // and isn't removed by step 1 (not default ignorable) is unchanged by
    // normalization alone and after "a". That covers most assigned code points,
    // and all private-use and most unassigned ones. The skip trusts ICU's
    // Unicode data for those code points.
    if (u_getIntPropertyValue(c, UCHAR_NFC_QUICK_CHECK) == UNORM_YES &&
        u_getCombiningClass(c) == 0 &&
        !u_hasBinaryProperty(c, UCHAR_DEFAULT_IGNORABLE_CODE_POINT)) {
      continue;
    }
    std::u16string code_point;
    if (U_IS_BMP(c)) {
      code_point.push_back(static_cast<char16_t>(c));
    } else {
      code_point.push_back(U16_LEAD(c));
      code_point.push_back(U16_TRAIL(c));
    }
    check(code_point);
    check(u"a" + code_point);
  }
  // Combining marks that don't compose: hiriq (combining class 14) and patah
  // (17) are normalized in that order only.
  check(u"\u05d1\u05b4\u05b7");
  check(u"\u05d1\u05b7\u05b4");
  // Marks that compose, in either order.
  check(u"a\u0316\u0301");
  check(u"a\u0301\u0316");
}

// Verifies that a text word with an unpaired surrogate matches nothing, not
// even a word with U+FFFD in its place.
TEST(DocumentCustomDictionaryWordsContainTest, IllFormedWordMatchesNothing) {
  const DocumentCustomDictionary::Words words = {u"Wolvic", u"Wolvic\ufffd"};
  const char16_t kLoneLead[] = {u'W', u'o', u'l', u'v', u'i', u'c', 0xD800, 0};
  const char16_t kLoneTrail[] = {0xDC00, u'W', u'o', u'l', u'v', u'i', u'c', 0};
  EXPECT_FALSE(DocumentCustomDictionary::WordsContain(words, kLoneLead));
  EXPECT_FALSE(DocumentCustomDictionary::WordsContain(words, kLoneTrail));
  // A well-formed surrogate pair is fine.
  EXPECT_TRUE(DocumentCustomDictionary::WordsContain({u"Wolvic\U0001F600"},
                                                     u"Wolvic\U0001F600"));
}

}  // namespace
