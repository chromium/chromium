// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/i18n/string_search.h"

#include <stddef.h>

#include <array>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/i18n/language_tag.h"
#include "base/i18n/rtl.h"
#include "base/i18n/test/scoped_icu_locale.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/icu/source/i18n/unicode/usearch.h"

namespace base::i18n {

#define EXPECT_MATCH_IGNORE_CASE(find_this, in_this, ex_start, ex_len)         \
  {                                                                            \
    size_t index = 0;                                                          \
    size_t length = 0;                                                         \
    EXPECT_TRUE(StringSearchIgnoringCaseAndAccents(find_this, in_this, &index, \
                                                   &length));                  \
    EXPECT_EQ(ex_start, index);                                                \
    EXPECT_EQ(ex_len, length);                                                 \
    index = 0;                                                                 \
    length = 0;                                                                \
    EXPECT_TRUE(                                                               \
        StringSearch(find_this, in_this, &index, &length, false, true));       \
    EXPECT_EQ(ex_start, index);                                                \
    EXPECT_EQ(ex_len, length);                                                 \
  }

#define EXPECT_MATCH_SENSITIVE(find_this, in_this, ex_start, ex_len)    \
  {                                                                     \
    size_t index = 0;                                                   \
    size_t length = 0;                                                  \
    EXPECT_TRUE(                                                        \
        StringSearch(find_this, in_this, &index, &length, true, true)); \
    EXPECT_EQ(ex_start, index);                                         \
    EXPECT_EQ(ex_len, length);                                          \
  }

#define EXPECT_MATCH_IGNORE_CASE_BACKWARDS(find_this, in_this, ex_start,  \
                                           ex_len)                        \
  {                                                                       \
    size_t index = 0;                                                     \
    size_t length = 0;                                                    \
    EXPECT_TRUE(                                                          \
        StringSearch(find_this, in_this, &index, &length, false, false)); \
    EXPECT_EQ(ex_start, index);                                           \
    EXPECT_EQ(ex_len, length);                                            \
  }

#define EXPECT_MATCH_SENSITIVE_BACKWARDS(find_this, in_this, ex_start, ex_len) \
  {                                                                            \
    size_t index = 0;                                                          \
    size_t length = 0;                                                         \
    EXPECT_TRUE(                                                               \
        StringSearch(find_this, in_this, &index, &length, true, false));       \
    EXPECT_EQ(ex_start, index);                                                \
    EXPECT_EQ(ex_len, length);                                                 \
  }

#define EXPECT_MISS_IGNORE_CASE(find_this, in_this)                      \
  {                                                                      \
    size_t index = 0;                                                    \
    size_t length = 0;                                                   \
    EXPECT_FALSE(StringSearchIgnoringCaseAndAccents(find_this, in_this,  \
                                                    &index, &length));   \
    index = 0;                                                           \
    length = 0;                                                          \
    EXPECT_FALSE(                                                        \
        StringSearch(find_this, in_this, &index, &length, false, true)); \
  }

#define EXPECT_MISS_SENSITIVE(find_this, in_this)                       \
  {                                                                     \
    size_t index = 0;                                                   \
    size_t length = 0;                                                  \
    EXPECT_FALSE(                                                       \
        StringSearch(find_this, in_this, &index, &length, true, true)); \
  }

#define EXPECT_MISS_IGNORE_CASE_BACKWARDS(find_this, in_this)             \
  {                                                                       \
    size_t index = 0;                                                     \
    size_t length = 0;                                                    \
    EXPECT_FALSE(                                                         \
        StringSearch(find_this, in_this, &index, &length, false, false)); \
  }

#define EXPECT_MISS_SENSITIVE_BACKWARDS(find_this, in_this)              \
  {                                                                      \
    size_t index = 0;                                                    \
    size_t length = 0;                                                   \
    EXPECT_FALSE(                                                        \
        StringSearch(find_this, in_this, &index, &length, true, false)); \
  }

// Note on setting default locale for testing: The current default locale on
// the Mac trybot is en_US_POSIX, with which primary-level collation strength
// string search is case-sensitive, when normally it should be
// case-insensitive. In other locales (including en_US which English speakers
// in the U.S. use), this search would be case-insensitive as expected.
TEST(StringSearchTest, ASCII) {
  std::optional<ScopedDefaultIcuLocale> locale_override;
  if (std::string(uloc_getDefault()) == "en_US_POSIX") {
    locale_override.emplace(GetKnownLanguageTag("en-US"));
  }

  EXPECT_MATCH_IGNORE_CASE(u"hello", u"hello world", 0U, 5U);

  EXPECT_MISS_IGNORE_CASE(u"h    e l l o", u"h   e l l o");

  EXPECT_MATCH_IGNORE_CASE(u"aabaaa", u"aaabaabaaa", 4U, 6U);

  EXPECT_MISS_IGNORE_CASE(u"searching within empty string", std::u16string());

  EXPECT_MATCH_IGNORE_CASE(std::u16string(), u"searching for empty string", 0U,
                           0U);

  EXPECT_MATCH_IGNORE_CASE(u"case insensitivity", u"CaSe InSeNsItIvItY", 0U,
                           18U);

  EXPECT_MATCH_SENSITIVE(u"aabaaa", u"aaabaabaaa", 4U, 6U);

  EXPECT_MISS_SENSITIVE(u"searching within empty string", std::u16string());

  EXPECT_MATCH_SENSITIVE(std::u16string(), u"searching for empty string", 0U,
                         0U);

  EXPECT_MISS_SENSITIVE(u"case insensitivity", u"CaSe InSeNsItIvItY");
}

TEST(StringSearchTest, UnicodeLocaleIndependent) {
  // Base characters
  const std::u16string e_base = u"e";
  const std::u16string E_base = u"E";

  // Composed characters
  const std::u16string e_with_acute_accent = u"\u00e9";
  const std::u16string E_with_acute_accent = u"\u00c9";
  const std::u16string e_with_grave_accent = u"\u00e8";
  const std::u16string E_with_grave_accent = u"\u00c8";
  const std::u16string a_with_acute_accent = u"\u00e1";

  // Decomposed characters
  const std::u16string e_with_acute_combining_mark = u"e\u0301";
  const std::u16string E_with_acute_combining_mark = u"E\u0301";
  const std::u16string e_with_grave_combining_mark = u"e\u0300";
  const std::u16string E_with_grave_combining_mark = u"E\u0300";
  const std::u16string a_with_acute_combining_mark = u"a\u0301";

  std::string default_locale(uloc_getDefault());
  bool locale_is_posix = (default_locale == "en_US_POSIX");
  std::optional<ScopedDefaultIcuLocale> locale_override;
  if (locale_is_posix) {
    locale_override.emplace(GetKnownLanguageTag("en-US"));
  }

  EXPECT_MATCH_IGNORE_CASE(e_base, e_with_acute_accent, 0U,
                           e_with_acute_accent.size());

  EXPECT_MATCH_IGNORE_CASE(e_with_acute_accent, e_base, 0U, e_base.size());

  EXPECT_MATCH_IGNORE_CASE(e_base, e_with_acute_combining_mark, 0U,
                           e_with_acute_combining_mark.size());

  EXPECT_MATCH_IGNORE_CASE(e_with_acute_combining_mark, e_base, 0U,
                           e_base.size());

  EXPECT_MATCH_IGNORE_CASE(e_with_acute_combining_mark, e_with_acute_accent, 0U,
                           e_with_acute_accent.size());

  EXPECT_MATCH_IGNORE_CASE(e_with_acute_accent, e_with_acute_combining_mark, 0U,
                           e_with_acute_combining_mark.size());

  EXPECT_MATCH_IGNORE_CASE(e_with_acute_combining_mark,
                           e_with_grave_combining_mark, 0U,
                           e_with_grave_combining_mark.size());

  EXPECT_MATCH_IGNORE_CASE(e_with_grave_combining_mark,
                           e_with_acute_combining_mark, 0U,
                           e_with_acute_combining_mark.size());

  EXPECT_MATCH_IGNORE_CASE(e_with_acute_combining_mark, e_with_grave_accent, 0U,
                           e_with_grave_accent.size());

  EXPECT_MATCH_IGNORE_CASE(e_with_grave_accent, e_with_acute_combining_mark, 0U,
                           e_with_acute_combining_mark.size());

  EXPECT_MATCH_IGNORE_CASE(E_with_acute_accent, e_with_acute_accent, 0U,
                           e_with_acute_accent.size());

  EXPECT_MATCH_IGNORE_CASE(E_with_grave_accent, e_with_acute_accent, 0U,
                           e_with_acute_accent.size());

  EXPECT_MATCH_IGNORE_CASE(E_with_acute_combining_mark, e_with_grave_accent, 0U,
                           e_with_grave_accent.size());

  EXPECT_MATCH_IGNORE_CASE(E_with_grave_combining_mark, e_with_acute_accent, 0U,
                           e_with_acute_accent.size());

  EXPECT_MATCH_IGNORE_CASE(E_base, e_with_grave_accent, 0U,
                           e_with_grave_accent.size());

  EXPECT_MISS_IGNORE_CASE(a_with_acute_accent, e_with_acute_accent);

  EXPECT_MISS_IGNORE_CASE(a_with_acute_combining_mark,
                          e_with_acute_combining_mark);

  EXPECT_MISS_SENSITIVE(e_base, e_with_acute_accent);

  EXPECT_MISS_SENSITIVE(e_with_acute_accent, e_base);

  EXPECT_MISS_SENSITIVE(e_base, e_with_acute_combining_mark);

  EXPECT_MISS_SENSITIVE(e_with_acute_combining_mark, e_base);

  EXPECT_MATCH_SENSITIVE(e_with_acute_combining_mark, e_with_acute_accent, 0U,
                         1U);

  EXPECT_MATCH_SENSITIVE(e_with_acute_accent, e_with_acute_combining_mark, 0U,
                         2U);

  EXPECT_MISS_SENSITIVE(e_with_acute_combining_mark,
                        e_with_grave_combining_mark);

  EXPECT_MISS_SENSITIVE(e_with_grave_combining_mark,
                        e_with_acute_combining_mark);

  EXPECT_MISS_SENSITIVE(e_with_acute_combining_mark, e_with_grave_accent);

  EXPECT_MISS_SENSITIVE(e_with_grave_accent, e_with_acute_combining_mark);

  EXPECT_MISS_SENSITIVE(E_with_acute_accent, e_with_acute_accent);

  EXPECT_MISS_SENSITIVE(E_with_grave_accent, e_with_acute_accent);

  EXPECT_MISS_SENSITIVE(E_with_acute_combining_mark, e_with_grave_accent);

  EXPECT_MISS_SENSITIVE(E_with_grave_combining_mark, e_with_acute_accent);

  EXPECT_MISS_SENSITIVE(E_base, e_with_grave_accent);

  EXPECT_MISS_SENSITIVE(a_with_acute_accent, e_with_acute_accent);

  EXPECT_MISS_SENSITIVE(a_with_acute_combining_mark,
                        e_with_acute_combining_mark);

  EXPECT_MATCH_SENSITIVE(a_with_acute_combining_mark,
                         a_with_acute_combining_mark, 0U, 2U);
}

TEST(StringSearchTest, UnicodeLocaleDependent) {
  // Base characters
  const std::u16string a_base = u"a";

  // Composed characters
  const std::u16string a_with_ring = u"\u00e5";

  EXPECT_TRUE(StringSearchIgnoringCaseAndAccents(a_base, a_with_ring, nullptr,
                                                 nullptr));
  EXPECT_TRUE(StringSearch(a_base, a_with_ring, nullptr, nullptr, false, true));

  {
    ScopedDefaultIcuLocale scoped_locale(GetKnownLanguageTag("da"));

    EXPECT_FALSE(StringSearchIgnoringCaseAndAccents(a_base, a_with_ring,
                                                    nullptr, nullptr));
    EXPECT_FALSE(
        StringSearch(a_base, a_with_ring, nullptr, nullptr, false, true));
  }
}

TEST(StringSearchTest, SearchBackwards) {
  std::string default_locale(uloc_getDefault());
  bool locale_is_posix = (default_locale == "en_US_POSIX");
  std::optional<ScopedDefaultIcuLocale> locale_override;
  if (locale_is_posix) {
    locale_override.emplace(GetKnownLanguageTag("en-US"));
  }

  EXPECT_MATCH_IGNORE_CASE_BACKWARDS(u"ab", u"ABAB", 2U, 2U);
  EXPECT_MATCH_SENSITIVE_BACKWARDS(u"ab", u"abab", 2U, 2U);
  EXPECT_MISS_SENSITIVE_BACKWARDS(u"ab", u"ABAB");
}

TEST(StringSearchTest, FixedPatternMultipleSearch) {
  std::string default_locale(uloc_getDefault());
  bool locale_is_posix = (default_locale == "en_US_POSIX");
  std::optional<ScopedDefaultIcuLocale> locale_override;
  if (locale_is_posix) {
    locale_override.emplace(GetKnownLanguageTag("en-US"));
  }

  size_t index = 0;
  size_t length = 0;

  // Search "foo" over multiple texts.
  FixedPatternStringSearch query1(u"foo", true);
  EXPECT_TRUE(query1.Search(u"12foo34", &index, &length, true));
  EXPECT_EQ(2U, index);
  EXPECT_EQ(3U, length);
  EXPECT_FALSE(query1.Search(u"bye", &index, &length, true));
  EXPECT_FALSE(query1.Search(u"FOO", &index, &length, true));
  EXPECT_TRUE(query1.Search(u"foobarfoo", &index, &length, true));
  EXPECT_EQ(0U, index);
  EXPECT_EQ(3U, length);
  EXPECT_TRUE(query1.Search(u"foobarfoo", &index, &length, false));
  EXPECT_EQ(6U, index);
  EXPECT_EQ(3U, length);

  // Search "hello" over multiple texts.
  FixedPatternStringSearchIgnoringCaseAndAccents query2(u"hello");
  EXPECT_TRUE(query2.Search(u"12hello34", &index, &length));
  EXPECT_EQ(2U, index);
  EXPECT_EQ(5U, length);
  EXPECT_FALSE(query2.Search(u"bye", &index, &length));
  EXPECT_TRUE(query2.Search(u"hELLo", &index, &length));
  EXPECT_EQ(0U, index);
  EXPECT_EQ(5U, length);
}

TEST(StringSearchTest, RepeatingStringSearch) {
  struct MatchResult {
    int match_index;
    int match_length;
  };

  std::string default_locale(uloc_getDefault());
  bool locale_is_posix = (default_locale == "en_US_POSIX");
  std::optional<ScopedDefaultIcuLocale> locale_override;
  if (locale_is_posix) {
    locale_override.emplace(GetKnownLanguageTag("en-US"));
  }

  const char16_t kPattern[] = u"fox";
  const char16_t kTarget[] = u"The quick brown fox jumped over the lazy Fox";

  // Case sensitive.
  {
    const auto kExpectation = std::to_array<MatchResult>({{16, 3}});

    RepeatingStringSearch searcher(kPattern, kTarget, /*case_sensitive=*/true);
    std::vector<MatchResult> results;
    int match_index;
    int match_length;
    while (searcher.NextMatchResult(match_index, match_length)) {
      results.push_back(
          {.match_index = match_index, .match_length = match_length});
    }

    ASSERT_EQ(std::size(kExpectation), results.size());
    for (size_t i = 0; i < results.size(); ++i) {
      EXPECT_EQ(results[i].match_index, kExpectation[i].match_index);
      EXPECT_EQ(results[i].match_length, kExpectation[i].match_length);
    }
  }

  // Case insensitive.
  {
    const auto kExpectation = std::to_array<MatchResult>({{16, 3}, {41, 3}});

    RepeatingStringSearch searcher(kPattern, kTarget, /*case_sensitive=*/false);
    std::vector<MatchResult> results;
    int match_index;
    int match_length;
    while (searcher.NextMatchResult(match_index, match_length)) {
      results.push_back(
          {.match_index = match_index, .match_length = match_length});
    }

    ASSERT_EQ(std::size(kExpectation), results.size());
    for (size_t i = 0; i < results.size(); ++i) {
      EXPECT_EQ(results[i].match_index, kExpectation[i].match_index);
      EXPECT_EQ(results[i].match_length, kExpectation[i].match_length);
    }
  }
}

namespace {

void ExpectAsymmetricMatch(std::u16string_view find_this,
                           std::u16string_view in_this,
                           size_t expected_start,
                           size_t expected_len) {
  SCOPED_TRACE(testing::Message() << "find=" << base::UTF16ToUTF8(find_this)
                                  << " in=" << base::UTF16ToUTF8(in_this));
  const StringSearchResult expected{.match_index = expected_start,
                                    .match_length = expected_len};
  EXPECT_EQ(
      expected,
      StringSearch(std::u16string(find_this), in_this,
                   StringSearchSensitivity::kCaseInsensitiveAsymmetricAccents));

  FixedPatternStringSearch searcher(
      std::u16string(find_this),
      StringSearchSensitivity::kCaseInsensitiveAsymmetricAccents);
  EXPECT_EQ(expected, searcher.Search(in_this));

  size_t index = 0;
  size_t length = 0;
  EXPECT_TRUE(searcher.Search(in_this, &index, &length));
  EXPECT_EQ(expected_start, index);
  EXPECT_EQ(expected_len, length);
}

void ExpectAsymmetricMiss(std::u16string_view find_this,
                          std::u16string_view in_this) {
  SCOPED_TRACE(testing::Message() << "find=" << base::UTF16ToUTF8(find_this)
                                  << " in=" << base::UTF16ToUTF8(in_this));
  EXPECT_EQ(
      std::nullopt,
      StringSearch(std::u16string(find_this), in_this,
                   StringSearchSensitivity::kCaseInsensitiveAsymmetricAccents));

  FixedPatternStringSearch searcher(
      std::u16string(find_this),
      StringSearchSensitivity::kCaseInsensitiveAsymmetricAccents);
  EXPECT_EQ(std::nullopt, searcher.Search(in_this));
  EXPECT_FALSE(searcher.Search(in_this, nullptr, nullptr));
}

}  // namespace

TEST(StringSearchTest, AsymmetricDiacritics) {
  base::test::ScopedFeatureList scoped_feature_list(
      kAsymmetricDiacriticStringSearch);
  // Some trybots (e.g. Mac en_US_POSIX) use POSIX collation where ASCII case
  // differences are primary weights; pin to en-US so expectations are stable.
  ScopedDefaultIcuLocale scoped_locale(GetKnownLanguageTag("en-US"));

  // Base query matches accented and case variants.
  ExpectAsymmetricMatch(u"cafe", u"cafe", 0u, 4u);
  ExpectAsymmetricMatch(u"cafe", u"CAFE", 0u, 4u);
  ExpectAsymmetricMatch(u"cafe", u"caf\u00e9", 0u, 4u);
  ExpectAsymmetricMatch(u"cafe", u"CAF\u00c9", 0u, 4u);
  ExpectAsymmetricMatch(u"cafe", u"cafe\u0301", 0u, 5u);
  ExpectAsymmetricMatch(u"cafe", u"caf\u00e8", 0u, 4u);

  // Accented query matches the same diacritic case-insensitively (NFC/NFD),
  // but does not match unmarked base or differently accented variants.
  ExpectAsymmetricMatch(u"caf\u00e9", u"caf\u00e9", 0u, 4u);
  ExpectAsymmetricMatch(u"caf\u00e9", u"CAF\u00c9", 0u, 4u);
  ExpectAsymmetricMatch(u"caf\u00e9", u"cafe\u0301", 0u, 5u);
  ExpectAsymmetricMatch(u"caf\u00e9", u"CAFE\u0301", 0u, 5u);
  ExpectAsymmetricMiss(u"caf\u00e9", u"cafe");
  ExpectAsymmetricMiss(u"caf\u00e9", u"CAFE");
  ExpectAsymmetricMiss(u"caf\u00e9", u"caf\u00e8");

  // Decomposed accented query matches composed accented text.
  ExpectAsymmetricMatch(u"cafe\u0301", u"caf\u00e9", 0u, 4u);
  ExpectAsymmetricMatch(u"cafe\u0301", u"CAF\u00c9", 0u, 4u);
  ExpectAsymmetricMiss(u"cafe\u0301", u"cafe");
  ExpectAsymmetricMiss(u"cafe\u0301", u"caf\u00e8");

  // German sharp-s and Russian е/ё.
  ExpectAsymmetricMatch(u"strasse", u"Stra\u00dfe", 0u, 6u);
  ExpectAsymmetricMiss(u"Stra\u00dfe", u"Strasse");
  ExpectAsymmetricMatch(u"\u043c\u0443\u043c\u0438\u0435",
                        u"\u043c\u0443\u043c\u0438\u0451", 0u, 5u);
  ExpectAsymmetricMiss(u"\u043c\u0443\u043c\u0438\u0451",
                       u"\u043c\u0443\u043c\u0438\u0435");

  // Stacked diacritics (Vietnamese-style): base matches stacked marks, single
  // mark does not match stacked marks, full stacked marks match themselves.
  ExpectAsymmetricMatch(u"e", u"e\u0301\u0323", 0u, 3u);
  ExpectAsymmetricMatch(u"e\u0301\u0323", u"e\u0301\u0323", 0u, 3u);
  ExpectAsymmetricMiss(u"e\u0301", u"e\u0301\u0323");

  // RepeatingStringSearch finds all asymmetric matches across mixed variants.
  {
    RepeatingStringSearch searcher(
        u"caf\u00e9", u"cafe caf\u00e9 CAF\u00c9 caf\u00e8 cafe\u0301",
        StringSearchSensitivity::kCaseInsensitiveAsymmetricAccents);
    std::vector<std::pair<int, int>> results;
    int match_index = 0;
    int match_length = 0;
    while (searcher.NextMatchResult(match_index, match_length)) {
      results.emplace_back(match_index, match_length);
    }
    EXPECT_THAT(results, testing::ElementsAre(std::pair{5, 4}, std::pair{10, 4},
                                              std::pair{20, 5}));
  }

  // Locale-tailored primary distinctions remain respected (e.g. Danish a vs å).
  {
    ScopedDefaultIcuLocale da_locale(GetKnownLanguageTag("da"));
    ExpectAsymmetricMiss(u"a", u"\u00e5");
  }
}

TEST(StringSearchTest, AsymmetricDiacriticsDisabledFallback) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kAsymmetricDiacriticStringSearch);

  // Pin to en-US so expectations are independent of POSIX host locale rules.
  ScopedDefaultIcuLocale scoped_locale(GetKnownLanguageTag("en-US"));

  const StringSearchResult expected{.match_index = 0u, .match_length = 4u};
  for (const auto* target : {u"cafe", u"CAFE", u"caf\u00e9", u"caf\u00e8"}) {
    EXPECT_EQ(expected,
              StringSearch(
                  u"caf\u00e9", target,
                  StringSearchSensitivity::kCaseInsensitiveAsymmetricAccents))
        << "target=" << base::UTF16ToUTF8(target);

    FixedPatternStringSearch searcher(
        u"caf\u00e9",
        StringSearchSensitivity::kCaseInsensitiveAsymmetricAccents);
    EXPECT_EQ(expected, searcher.Search(target));
  }

  RepeatingStringSearch repeating(
      u"caf\u00e9", u"cafe caf\u00e9 CAF\u00c9 caf\u00e8",
      StringSearchSensitivity::kCaseInsensitiveAsymmetricAccents);
  std::vector<std::pair<int, int>> results;
  int match_index = 0;
  int match_length = 0;
  while (repeating.NextMatchResult(match_index, match_length)) {
    results.emplace_back(match_index, match_length);
  }
  EXPECT_THAT(results,
              testing::ElementsAre(std::pair{0, 4}, std::pair{5, 4},
                                   std::pair{10, 4}, std::pair{15, 4}));
}

}  // namespace base::i18n
