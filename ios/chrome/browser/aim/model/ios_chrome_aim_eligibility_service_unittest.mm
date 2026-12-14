// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/aim/model/ios_chrome_aim_eligibility_service.h"

#import "base/i18n/language_tag.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace {

using IOSChromeAimEligibilityServiceTest = PlatformTest;

TEST_F(IOSChromeAimEligibilityServiceTest, ParseLocaleIdentifier) {
  EXPECT_EQ(IOSChromeAimEligibilityService::ParseLocaleIdentifier("en_GB")
                .tag_string(),
            "en-GB");

  const base::i18n::LanguageTag preeuro =
      IOSChromeAimEligibilityService::ParseLocaleIdentifier("es_ES_PREEURO");
  EXPECT_FALSE(preeuro.IsUndefined());
  EXPECT_EQ(preeuro.language_subtag(), "es");
  EXPECT_EQ(preeuro.region_subtag(), "ES");

  const base::i18n::LanguageTag posix_with_keywords =
      IOSChromeAimEligibilityService::ParseLocaleIdentifier(
          "zh-Hant_HK_POSIX@collation=pinyin;currency=CNY");
  EXPECT_FALSE(posix_with_keywords.IsUndefined());
  EXPECT_EQ(posix_with_keywords.language_subtag(), "zh");
  EXPECT_EQ(posix_with_keywords.script_subtag(), "Hant");
  EXPECT_EQ(posix_with_keywords.region_subtag(), "HK");

  // Mixed language/region iOS identifiers preserve the primary language/region.
  EXPECT_EQ(IOSChromeAimEligibilityService::ParseLocaleIdentifier("en-GB_US"),
            base::i18n::GetKnownLanguageTag("en-GB"));
  EXPECT_EQ(
      IOSChromeAimEligibilityService::ParseLocaleIdentifier("zh-Hant-HK_US")
          .tag_string(),
      "zh-Hant-HK");
  EXPECT_EQ(IOSChromeAimEligibilityService::ParseLocaleIdentifier("es-419_US"),
            base::i18n::GetKnownLanguageTag("es-419"));
  EXPECT_EQ(IOSChromeAimEligibilityService::ParseLocaleIdentifier(
                "en-GB_US@calendar=gregorian")
                .tag_string(),
            "en-GB-u-ca-gregory");

  // Unparseable or empty identifiers fall back to "und".
  EXPECT_EQ(IOSChromeAimEligibilityService::ParseLocaleIdentifier(""),
            base::i18n::GetKnownLanguageTag("und"));
  EXPECT_EQ(IOSChromeAimEligibilityService::ParseLocaleIdentifier("invalid"),
            base::i18n::GetKnownLanguageTag("und"));
}

}  // namespace
