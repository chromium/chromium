// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/i18n/transliterator.h"

#include <memory>
#include <string>
#include <string_view>

#include "base/i18n/icubridge/features.h"
#include "base/test/gtest_util.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace base::i18n {

class TransliteratorTest : public testing::TestWithParam<bool> {
 public:
  void SetUp() override {
    feature_list_.InitWithFeatureState(kUseIcu4xTransliterator, use_icu4x());
  }

  bool use_icu4x() const { return GetParam(); }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_P(TransliteratorTest, LowerCorrect) {
  std::unique_ptr<Transliterator> transliterator(CreateTransliterator("Lower"));
  ASSERT_TRUE(transliterator);
  std::u16string text(u"ÎÑŢÉRÑÅŢÎÖÑÅĻÎŽÅŢÎÖÑ");
  std::u16string result = transliterator->Transliterate(text);
  EXPECT_EQ(result, u"îñţérñåţîöñåļîžåţîöñ");
}

TEST_P(TransliteratorTest, LatinASCIICorrect) {
  std::unique_ptr<Transliterator> transliterator(
      CreateTransliterator("Latin-ASCII"));
  ASSERT_TRUE(transliterator);
  std::u16string text(u"ÎÑŢÉRÑÅŢÎÖÑÅĻÎŽÅŢÎÖÑ");
  std::u16string result = transliterator->Transliterate(text);
  EXPECT_EQ(result, u"INTERNATIONALIZATION");
}

TEST_P(TransliteratorTest, LowerLatinASCIICorrect) {
  std::unique_ptr<Transliterator> transliterator(
      CreateTransliterator("Lower;Latin-ASCII"));
  ASSERT_TRUE(transliterator);
  std::u16string text(u"ÎÑŢÉRÑÅŢÎÖÑÅĻÎŽÅŢÎÖÑ");
  std::u16string result = transliterator->Transliterate(text);
  EXPECT_EQ(result, u"internationalization");
}

// Used in components/autofill/core/browser/data_model/transliterator.cc
TEST_P(TransliteratorTest, KatakanaHiraganaCorrect) {
  for (std::string_view id : {"Katakana-Hiragana", "Kana-Hira"}) {
    std::unique_ptr<Transliterator> transliterator(CreateTransliterator(id));
    ASSERT_TRUE(transliterator) << id;
    std::u16string text(
        u"アメリカとウクライナの高官が来週、会談する見通しとなりました。");
    std::u16string result = transliterator->Transliterate(text);
    EXPECT_EQ(result,
              u"あめりかとうくらいなの高官が来週、会談する見通しとなりました。")
        << id;
  }
}

// Used in components/autofill/core/browser/data_model/transliterator.cc
TEST_P(TransliteratorTest, HiraganaKatakanaCorrect) {
  for (std::string_view id : {"Hiragana-Katakana", "Hira-Kana"}) {
    std::unique_ptr<Transliterator> transliterator(CreateTransliterator(id));
    ASSERT_TRUE(transliterator) << id;
    std::u16string text(
        u"アメリカとウクライナの高官が来週、会談する見通しとなりました。");
    std::u16string result = transliterator->Transliterate(text);
    EXPECT_EQ(result,
              u"アメリカトウクライナノ高官ガ来週、会談スル見通シトナリマシタ。")
        << id;
  }
}

// Used in components/autofill/core/browser/data_model/transliterator.cc
TEST_P(TransliteratorTest, NFCCorrect) {
  std::unique_ptr<Transliterator> transliterator(CreateTransliterator("NFC"));
  ASSERT_TRUE(transliterator);
  std::u16string text(u"Ää Öö Üü éàçñ Ẁẃ ff fi ffl Dj dz ṡ ᴯ");
  std::u16string result = transliterator->Transliterate(text);
  EXPECT_EQ(result, u"Ää Öö Üü éàçñ Ẁẃ ff fi ffl Dj dz ṡ ᴯ");
}

// Used in components/autofill/core/browser/data_model/transliterator.cc
TEST_P(TransliteratorTest, NFDCorrect) {
  std::unique_ptr<Transliterator> transliterator(CreateTransliterator("NFD"));
  ASSERT_TRUE(transliterator);
  std::u16string text(u"Ää Öö Üü éàçñ Ẁẃ ﬀ ﬁ ﬄ ǅǆ ẛ ᴯ");
  std::u16string result = transliterator->Transliterate(text);
  EXPECT_EQ(result, u"Ää Öö Üü éàçñ Ẁẃ ﬀ ﬁ ﬄ ǅǆ ẛ ᴯ");
}

TEST_P(TransliteratorTest, NonNullTerminatedStringViewSlices) {
  constexpr std::string_view kIdWithGarbage = "Katakana-Hiragana_TRAILING";
  std::unique_ptr<Transliterator> kana_translit =
      CreateTransliterator(kIdWithGarbage.substr(0, 17));
  ASSERT_TRUE(kana_translit);
  EXPECT_EQ(kana_translit->Transliterate(u"テスト"), u"てすと");

  constexpr std::string_view kCompoundWithGarbage =
      "Lower;Latin-ASCII;INVALID_ID";
  std::unique_ptr<Transliterator> compound_translit =
      CreateTransliterator(kCompoundWithGarbage.substr(0, 17));
  ASSERT_TRUE(compound_translit);
  EXPECT_EQ(compound_translit->Transliterate(u"ÜBER"), u"uber");

  constexpr std::string_view kCustomIdWithGarbage = "und-t-und-x0-afill_EXTRA";
  std::unique_ptr<Transliterator> custom_translit =
      CreateTransliterator(kCustomIdWithGarbage.substr(0, 18));
  ASSERT_TRUE(custom_translit);
  EXPECT_EQ(custom_translit->Transliterate(u"Straße"), u"strasse");
}

TEST_P(TransliteratorTest, CustomBcp47RuleSets) {
  std::unique_ptr<Transliterator> autofill_default =
      CreateTransliterator("und-t-und-x0-afill");
  ASSERT_TRUE(autofill_default);
  EXPECT_EQ(autofill_default->Transliterate(u"Ä_Ö_Ü_ß_Ł"), u"a_o_u_ss_l");

  std::unique_ptr<Transliterator> autofill_de =
      CreateTransliterator("und-t-und-x0-afillde");
  ASSERT_TRUE(autofill_de);
  EXPECT_EQ(autofill_de->Transliterate(u"ä_o\u0308_Ü_ß"), u"ae_oe_ue_ss");

  std::unique_ptr<Transliterator> drop_acc =
      CreateTransliterator("und-t-und-x0-dropacc");
  ASSERT_TRUE(drop_acc);
  EXPECT_EQ(drop_acc->Transliterate(u"łódź øresund đ"), u"lodz oresund d");
  EXPECT_EQ(drop_acc->Transliterate(u"các dấu đã được"), u"cac dau da duoc");

  std::unique_ptr<Transliterator> extra_conf =
      CreateTransliterator("und-t-und-x0-xconf");
  ASSERT_TRUE(extra_conf);
  EXPECT_EQ(extra_conf->Transliterate(u"ӕ七ßџθ—"), u"aetbu0-");

  std::unique_ptr<Transliterator> rm_hyphen =
      CreateTransliterator("und-t-und-x0-rmhyph");
  ASSERT_TRUE(rm_hyphen);
  EXPECT_EQ(rm_hyphen->Transliterate(u"wi\u2015fi--\u058A~"), u"wifi");

  std::unique_ptr<Transliterator> diacritic_stripper =
      CreateTransliterator("und-t-und-x0-diacstr");
  ASSERT_TRUE(diacritic_stripper);
  EXPECT_EQ(diacritic_stripper->Transliterate(u"Français École cœur København"),
            u"Francais Ecole coeur Kobenhavn");

  std::unique_ptr<Transliterator> width_folder =
      CreateTransliterator("und-t-und-x0-wfold");
  ASSERT_TRUE(width_folder);
  EXPECT_EQ(width_folder->Transliterate(u"\uFF28\uFF45\uFF4C\uFF4C\uFF4F"),
            u"Hello");
  EXPECT_EQ(width_folder->Transliterate(u"a\u3000b"), u"a b");
  EXPECT_EQ(width_folder->Transliterate(u"\uFF5F\uFF60"), u"\u2985\u2986");
  EXPECT_EQ(width_folder->Transliterate(u"\uFF76\uFF9E"), u"\u30AB\u3099");
  EXPECT_EQ(width_folder->Transliterate(u"\uFFE3"), u"\u00AF");
  EXPECT_EQ(width_folder->Transliterate(u"\uFFA1\uFFC2"), u"\u3131\u314F");
  EXPECT_EQ(width_folder->Transliterate(u"\u20A9"), u"\u20A9");
}

TEST_P(TransliteratorTest, EmptyAndAsciiInputs) {
  std::unique_ptr<Transliterator> transliterator(
      CreateTransliterator("Lower;Latin-ASCII"));
  ASSERT_TRUE(transliterator);

  EXPECT_EQ(transliterator->Transliterate(std::u16string_view()), u"");
  EXPECT_EQ(transliterator->Transliterate(u""), u"");

  const std::u16string long_ascii(100, u'A');
  EXPECT_EQ(transliterator->Transliterate(long_ascii),
            std::u16string(100, u'a'));

  const std::u16string long_ascii_with_non_ascii_tail =
      std::u16string(80, u'B') + u"ÄÖÜ";
  EXPECT_EQ(transliterator->Transliterate(long_ascii_with_non_ascii_tail),
            std::u16string(80, u'b') + u"aou");
}

TEST_P(TransliteratorTest, SupplementaryPlaneSurrogatePairs) {
  std::unique_ptr<Transliterator> transliterator(CreateTransliterator("Lower"));
  ASSERT_TRUE(transliterator);

  // Deseret Capital Letter Long I (U+10400) -> Small Letter Long I (U+10428).
  EXPECT_EQ(transliterator->Transliterate(u"\U00010400"), u"\U00010428");
  EXPECT_EQ(transliterator->Transliterate(u"ABC\U00010400XYZ\U00010401"),
            u"abc\U00010428xyz\U00010429");
}

TEST_P(TransliteratorTest, UnpairedSurrogatesHandledSafely) {
  std::unique_ptr<Transliterator> transliterator(
      CreateTransliterator("Lower;Latin-ASCII"));
  ASSERT_TRUE(transliterator);

  const char16_t kExpectedSurrogate = use_icu4x() ? u'\uFFFD' : 0xd800;
  const char16_t kExpectedTrail = use_icu4x() ? u'\uFFFD' : 0xdc00;

  EXPECT_EQ(transliterator->Transliterate(std::u16string{0xd800}),
            (std::u16string{kExpectedSurrogate}));
  EXPECT_EQ(transliterator->Transliterate(std::u16string{0xdc00}),
            (std::u16string{kExpectedTrail}));

  EXPECT_EQ(transliterator->Transliterate(std::u16string{0xd800, u'Ä'}),
            (std::u16string{kExpectedSurrogate, u'a'}));
  EXPECT_EQ(transliterator->Transliterate(std::u16string{0xdc00, u'Ä'}),
            (std::u16string{kExpectedTrail, u'a'}));

  EXPECT_EQ(transliterator->Transliterate(std::u16string{u'Ä', 0xd800, u'Ö'}),
            (std::u16string{u'a', kExpectedSurrogate, u'o'}));
  EXPECT_EQ(transliterator->Transliterate(std::u16string{u'Ä', 0xdc00, u'Ö'}),
            (std::u16string{u'a', kExpectedTrail, u'o'}));

  EXPECT_EQ(transliterator->Transliterate(std::u16string{u'Ä', 0xd800}),
            (std::u16string{u'a', kExpectedSurrogate}));
  EXPECT_EQ(transliterator->Transliterate(std::u16string{u'Ä', 0xdc00}),
            (std::u16string{u'a', kExpectedTrail}));

  EXPECT_EQ(transliterator->Transliterate(std::u16string{0xdc00, 0xd800}),
            (std::u16string{kExpectedTrail, kExpectedSurrogate}));

  // Unpaired lead surrogate followed by a valid Deseret surrogate pair
  // (U+10400 = 0xD801 0xDC00 -> U+10428 = 0xD801 0xDC28).
  EXPECT_EQ(
      transliterator->Transliterate(std::u16string{0xd800, 0xd801, 0xdc00}),
      (std::u16string{kExpectedSurrogate, 0xd801, 0xdc28}));
}

TEST_P(TransliteratorTest, InvalidIdDeath) {
  EXPECT_DCHECK_DEATH(CreateTransliterator(""));
  EXPECT_DCHECK_DEATH(CreateTransliterator("Unknown-Translit"));
  EXPECT_DCHECK_DEATH(CreateTransliterator("und-t-und-x0-unknown"));
  EXPECT_DCHECK_DEATH(CreateTransliterator("und_t_und_x0_afill"));
  EXPECT_DCHECK_DEATH(CreateTransliterator("de-t-de-d0-ascii"));
  if (use_icu4x()) {
    EXPECT_DCHECK_DEATH(CreateTransliterator(";;;"));
  }
}

INSTANTIATE_TEST_SUITE_P(All,
                         TransliteratorTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "ICU4X" : "ICU4C";
                         });

}  // namespace base::i18n
