// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/on_device_translation/translation_manager_util.h"

#include <optional>
#include <string>
#include <string_view>

#include "base/i18n/language_tag.h"
#include "base/i18n/tag_converters.h"
#include "base/logging.h"
#include "base/test/gtest_util.h"
#include "components/on_device_translation/public/language_pack.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace on_device_translation {

namespace {

std::optional<base::i18n::LanguageTag> LookupMatchingLocaleByBestFit(
    std::string_view requested_language) {
  std::optional<base::i18n::LanguageTag> tag =
      base::i18n::GetLanguageTagFromString(requested_language);
  CHECK(tag.has_value()) << requested_language;
  return on_device_translation::LookupMatchingLocaleByBestFit(*tag);
}

}  // namespace

class TranslationManagerUtilTest : public testing::Test {
 public:
  TranslationManagerUtilTest() = default;
  ~TranslationManagerUtilTest() override = default;
};

TEST_F(TranslationManagerUtilTest,
       LookupMatchingLocaleByBestFitFindsSupportedLanguageTag) {
  std::vector<std::string> en_variations{
      "en",
      "en-Latn",
      "en-Latn-GB",
      "en-GB",
      "en-fonipa-scouse",
      "en-Latn-fonipa-scouse",
      "en-Latn-GB-fonipa-scouse",
      "en-Latn-x-this-is-a-private-use-extensio-n",
  };
  for (const auto& variant : en_variations) {
    EXPECT_EQ(LookupMatchingLocaleByBestFit(variant),
              base::i18n::GetKnownLanguageTag("en"));
  }

  std::vector<std::string> es_variations{
      "es",
      "es-419",
      "es-ES",
      "es-ES-1979",
  };
  for (const auto& variant : es_variations) {
    EXPECT_EQ(LookupMatchingLocaleByBestFit(variant),
              base::i18n::GetKnownLanguageTag("es"));
  }
}

TEST_F(TranslationManagerUtilTest,
       LookupMatchingLocaleByBestFitReturnsNulloptForUnsupportedLanguageTags) {
  std::vector<std::string> language_tags{
      "xx",
      "xx-Latn",
      "xx-Latn-GB",
      "xx-GB",
      "xx-fonipa-scouse",
      "xx-Latn-fonipa-scouse",
      "xx-Latn-GB-fonipa-scouse",
      "xx-Latn-x-this-is-a-private-use-extensio-n",
      "xx-419",
      "xx-ES",
      "xx-ES-1979",
  };
  for (const auto& language_tag : language_tags) {
    EXPECT_EQ(LookupMatchingLocaleByBestFit(language_tag), std::nullopt);
  }
}

TEST_F(TranslationManagerUtilTest,
       LookupMatchingLocaleByBestFitReturnsMostSpecificLanguageTag) {
  std::vector<std::string> zh_variations{
      "zh",
      "zh-Latn",
      "zh-Latn-GB",
      "zh-GB",
      "zh-Hans",
      "zh-Hans-CN",
      "zh-CN",
      "cmn",
      "cmn-Hans-CN",
      "zh-fonipa-scouse",
      "zh-Latn-fonipa-scouse",
      "zh-Latn-GB-fonipa-scouse",
      "zh-Latn-x-this-is-a-private-use-extensio-n",
      "zh-419",
      "zh-ES",
      "zh-ES-1979",
  };
  for (const auto& variant : zh_variations) {
    EXPECT_EQ(LookupMatchingLocaleByBestFit(variant),
              base::i18n::GetKnownLanguageTag("zh"));
  }
  std::vector<std::string> zh_hant_variations{
      "zh-Hant",
      "zh-Hant-GB",
      "zh-Hant-TW",
      "cmn-Hant",
      "cmn-Hant-TW",
      "zh-Hant-fonipa-scouse",
      "zh-Hant-GB-fonipa-scouse",
      "zh-Hant-x-this-is-a-private-use-extensio-n",
  };
  for (const auto& variant : zh_hant_variations) {
    EXPECT_EQ(LookupMatchingLocaleByBestFit(variant),
              base::i18n::GetKnownLanguageTag("zh-Hant"));
  }
}

TEST_F(TranslationManagerUtilTest, GetBestFitLanguageCodeMapsRegionsAndHebrew) {
  EXPECT_EQ(GetBestFitLanguageCode("zh"), "zh");
  EXPECT_EQ(GetBestFitLanguageCode("zh-CN"), "zh");
  EXPECT_EQ(GetBestFitLanguageCode("zh-Hans-CN"), "zh");
  EXPECT_EQ(GetBestFitLanguageCode("zh-Hant"), "zh-Hant");
  EXPECT_EQ(GetBestFitLanguageCode("zh-TW"), "zh-Hant");
  EXPECT_EQ(GetBestFitLanguageCode("zh-HK"), "zh-Hant");
  EXPECT_EQ(GetBestFitLanguageCode("zh-Hant-TW"), "zh-Hant");
  EXPECT_EQ(GetBestFitLanguageCode("cmn"), "zh");
  EXPECT_EQ(GetBestFitLanguageCode("cmn-Hans-CN"), "zh");
  EXPECT_EQ(GetBestFitLanguageCode("cmn-Hant-TW"), "zh-Hant");
  EXPECT_EQ(GetBestFitLanguageCode("cmn-Hant-HK"), "zh-Hant");
  EXPECT_EQ(GetBestFitLanguageCode("he"), "iw");
  EXPECT_EQ(GetBestFitLanguageCode("he-IL"), "iw");
  EXPECT_EQ(GetBestFitLanguageCode("iw"), "iw");
  EXPECT_EQ(GetBestFitLanguageCode("iw-IL"), "iw");
  EXPECT_EQ(GetBestFitLanguageCode("zh-TW-u-ca-chinese"), "zh-Hant");
  EXPECT_EQ(GetBestFitLanguageCode("hi-Latn"), "hi");
  EXPECT_EQ(GetBestFitLanguageCode("zh-Latn"), "zh");
  EXPECT_EQ(GetBestFitLanguageCode("ja-Latn"), "ja");
  EXPECT_EQ(GetBestFitLanguageCode("zh-u-sd-usca"), "zh");
  EXPECT_EQ(GetBestFitLanguageCode("zh-HK-t-en-x-foo"), "zh-Hant");
  EXPECT_EQ(GetBestFitLanguageCode("en-US-u-ca-gregory-x-foo"), "en");
  EXPECT_EQ(GetBestFitLanguageCode("xx"), std::nullopt);
  EXPECT_EQ(GetBestFitLanguageCode(""), std::nullopt);
}

}  // namespace on_device_translation
