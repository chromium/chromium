// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/i18n/icubridge/normalizer.h"

#include <string>
#include <string_view>

#include "base/i18n/icu_util.h"
#include "base/i18n/icubridge/features.h"
#include "base/i18n/icubridge/icu_bridge.h"
#include "base/test/scoped_feature_list.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace base::i18n {

class NormalizerParameterizedTest : public testing::TestWithParam<bool> {
 public:
  void SetUp() override {
    base::i18n::InitializeICU();
    bool use_icu4x = GetParam();
    if (use_icu4x) {
      feature_list_.InitAndEnableFeature(kUseIcu4xNormalizer);
    } else {
      feature_list_.InitAndDisableFeature(kUseIcu4xNormalizer);
    }
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
};

TEST_P(NormalizerParameterizedTest, NormalizationTests) {
  const IcuBridge::Normalizer& normalizer =
      IcuBridge::GetInstance().normalizer();

  // 1. NFC / NFD Test (e.g. 'á')
  std::u16string precomposed = u"\u00e1";
  std::u16string decomposed = u"a\u0301";

  EXPECT_EQ(precomposed,
            normalizer.Normalize(IcuBridge::Normalizer::NormalizationForm::NFC,
                                 decomposed));
  EXPECT_EQ(decomposed,
            normalizer.Normalize(IcuBridge::Normalizer::NormalizationForm::NFD,
                                 precomposed));

  // 2. NFKC Test (e.g. 'ﬁ' ligature)
  std::u16string ligature = u"\ufb01";
  std::u16string expanded = u"fi";

  EXPECT_EQ(expanded,
            normalizer.Normalize(IcuBridge::Normalizer::NormalizationForm::NFKC,
                                 ligature));
}

TEST_P(NormalizerParameterizedTest, IcuBridgeNormalizerDefaultInstance) {
  const IcuBridge::Normalizer& normalizer =
      IcuBridge::GetInstance().normalizer();

  // Test the registered normalizer in IcuBridge.
  std::u16string precomposed = u"\u00e1";
  std::u16string decomposed = u"a\u0301";

  EXPECT_EQ(precomposed,
            normalizer.Normalize(IcuBridge::Normalizer::NormalizationForm::NFC,
                                 decomposed));
}

TEST_P(NormalizerParameterizedTest, IsNormalized) {
  using NormalizationForm = IcuBridge::Normalizer::NormalizationForm;
  const IcuBridge::Normalizer& normalizer =
      IcuBridge::GetInstance().normalizer();

  // Empty and ASCII input is in every form.
  for (const auto form : {NormalizationForm::NFC, NormalizationForm::NFD,
                          NormalizationForm::NFKC}) {
    EXPECT_TRUE(normalizer.IsNormalized(form, u""));
    EXPECT_TRUE(normalizer.IsNormalized(form, u"Pikachu"));
  }

  // Precomposed 'á' is NFC and NFKC but not NFD; decomposed is the reverse.
  EXPECT_TRUE(normalizer.IsNormalized(NormalizationForm::NFC, u"\u00E1"));
  EXPECT_TRUE(normalizer.IsNormalized(NormalizationForm::NFKC, u"\u00E1"));
  EXPECT_FALSE(normalizer.IsNormalized(NormalizationForm::NFD, u"\u00E1"));
  EXPECT_FALSE(normalizer.IsNormalized(NormalizationForm::NFC, u"a\u0301"));
  EXPECT_FALSE(normalizer.IsNormalized(NormalizationForm::NFKC, u"a\u0301"));
  EXPECT_TRUE(normalizer.IsNormalized(NormalizationForm::NFD, u"a\u0301"));

  // Combining marks out of canonical order (dot below, ccc 220, should come
  // before acute, ccc 230) are in no form.
  for (const auto form : {NormalizationForm::NFC, NormalizationForm::NFD,
                          NormalizationForm::NFKC}) {
    EXPECT_FALSE(normalizer.IsNormalized(form, u"a\u0301\u0323"));
  }

  // A combining mark that NFC_Quick_Check reports as Maybe, but that does not
  // compose with the preceding character, is still NFC.
  EXPECT_TRUE(normalizer.IsNormalized(NormalizationForm::NFC, u"x\u0301"));

  // The 'ﬁ' ligature is NFC but not NFKC.
  EXPECT_TRUE(normalizer.IsNormalized(NormalizationForm::NFC, u"\uFB01"));
  EXPECT_FALSE(normalizer.IsNormalized(NormalizationForm::NFKC, u"\uFB01"));

  // Agrees with Normalize().
  for (const auto form : {NormalizationForm::NFC, NormalizationForm::NFD,
                          NormalizationForm::NFKC}) {
    for (const std::u16string_view input :
         {u"Pikach\u00FA", u"Pikachu\u0301", u"\u1100\u1161", u"\uAC00\u11A8",
          u"\uFF21\u3000"}) {
      EXPECT_EQ(normalizer.IsNormalized(form, input),
                normalizer.Normalize(form, input) == input)
          << static_cast<int>(form);
    }
  }
}

// IsNormalized() agrees with Normalize() for an unpaired surrogate too, though
// the backends handle one differently.
TEST_P(NormalizerParameterizedTest, IsNormalizedUnpairedSurrogate) {
  using NormalizationForm = IcuBridge::Normalizer::NormalizationForm;
  const IcuBridge::Normalizer& normalizer =
      IcuBridge::GetInstance().normalizer();
  const bool use_icu4x = GetParam();

  // Built from arrays, since a string literal can't hold an unpaired
  // surrogate.
  const char16_t lead[] = {u'a', 0xD800};
  const char16_t trail[] = {u'x', 0xDC00};
  for (const std::u16string_view input :
       {std::u16string_view(lead, 2), std::u16string_view(trail, 2)}) {
    for (const auto form : {NormalizationForm::NFC, NormalizationForm::NFD,
                            NormalizationForm::NFKC}) {
      const std::u16string normalized = normalizer.Normalize(form, input);
      // ICU4C keeps the surrogate; ICU4X replaces it with U+FFFD.
      EXPECT_EQ(normalized == input, !use_icu4x) << static_cast<int>(form);
      EXPECT_EQ(normalizer.IsNormalized(form, input), normalized == input)
          << static_cast<int>(form);
    }
  }
}

INSTANTIATE_TEST_SUITE_P(All, NormalizerParameterizedTest, testing::Bool());

}  // namespace base::i18n
