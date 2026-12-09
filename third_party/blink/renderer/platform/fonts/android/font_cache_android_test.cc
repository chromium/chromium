// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/fonts/font_cache.h"

#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/platform/fonts/simple_font_data.h"
#include "third_party/blink/renderer/platform/testing/font_test_base.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/scoped_default_locale.h"

namespace blink {

class FontCacheAndroidTest : public FontTestBase {
 protected:
  void SetUp() override {
    FontTestBase::SetUp();
    FontCache::Get().Invalidate();
  }

  void TearDown() override {
    FontCache::Get().Invalidate();
    FontTestBase::TearDown();
  }

  // Returns a locale-specific `serif` typeface, or `nullptr` if the system
  // does not have a locale-specific `serif`.
  sk_sp<SkTypeface> CreateSerifTypeface(const LayoutLocale* locale) {
    FontCache& font_cache = FontCache::Get();
    FontDescription font_description;
    font_description.SetLocale(locale);
    font_description.SetGenericFamily(FontDescription::kSerifFamily);
    return font_cache.CreateLocaleSpecificTypeface(font_description, "serif");
  }
};

TEST_F(FontCacheAndroidTest, FallbackFontForCharacter) {
  // Perform the test for the default font family (kStandardFamily) and the
  // -webkit-body font family (kWebkitBodyFamily) since they behave the same in
  // term of font/glyph selection.
  // TODO(crbug.com/1065468): Remove the test for kWebkitBodyFamily when
  // -webkit-body in unshipped.
  for (FontDescription::GenericFamilyType family_type :
       {FontDescription::kStandardFamily, FontDescription::kWebkitBodyFamily}) {
    // A Latin character in the common locale system font, but not in the
    // Chinese locale-preferred font.
    const UChar32 kTestChar = 228;

    FontDescription font_description;
    font_description.SetLocale(LayoutLocale::Get(AtomicString("zh")));
    ASSERT_EQ(USCRIPT_SIMPLIFIED_HAN, font_description.GetScript());
    font_description.SetGenericFamily(family_type);

    FontCache& font_cache = FontCache::Get();
    const SimpleFontData* font_data =
        font_cache.FallbackFontForCharacter(font_description, kTestChar, 0);
    EXPECT_TRUE(font_data);
  }
}

TEST_F(FontCacheAndroidTest, FallbackFontForCharacterSerif) {
  // Test is valid only if the system has a locale-specific `serif`.
  const LayoutLocale* ja = LayoutLocale::Get(AtomicString("ja"));
  sk_sp<SkTypeface> serif_ja_typeface = CreateSerifTypeface(ja);
  if (!serif_ja_typeface)
    return;

  // When |GenericFamily| set to |kSerifFamily|, it should find the
  // locale-specific serif font.
  FontDescription font_description;
  font_description.SetGenericFamily(FontDescription::kSerifFamily);
  font_description.SetLocale(ja);
  FontCache& font_cache = FontCache::Get();
  const UChar32 kTestChar = 0x4E00;  // U+4E00 CJK UNIFIED IDEOGRAPH-4E00
  const SimpleFontData* font_data =
      font_cache.FallbackFontForCharacter(font_description, kTestChar, nullptr);
  EXPECT_TRUE(font_data);
  EXPECT_EQ(serif_ja_typeface.get(), font_data->PlatformData().Typeface());
}

TEST_F(FontCacheAndroidTest, LocaleSpecificTypeface) {
  // Perform the test for the default font family (kStandardFamily) and the
  // -webkit-body font family (kWebkitBodyFamily) since they behave the same in
  // term of font/glyph selection.
  // TODO(crbug.com/1065468): Remove the test for kWebkitBodyFamily when
  // -webkit-body in unshipped.
  for (FontDescription::GenericFamilyType family_type :
       {FontDescription::kStandardFamily, FontDescription::kWebkitBodyFamily}) {
    // Test is valid only if the system has a locale-specific `serif`.
    const LayoutLocale* ja = LayoutLocale::Get(AtomicString("ja"));
    sk_sp<SkTypeface> serif_ja_typeface = CreateSerifTypeface(ja);
    if (!serif_ja_typeface)
      return;

    // If the system has one, it must be different from the default font.
    FontDescription standard_ja_description;
    standard_ja_description.SetLocale(ja);
    standard_ja_description.SetGenericFamily(family_type);
    std::string name;
    FontCache& font_cache = FontCache::Get();
    sk_sp<SkTypeface> standard_ja_typeface = font_cache.CreateTypeface(
        standard_ja_description, FontFaceCreationParams(), name);
    EXPECT_NE(serif_ja_typeface.get(), standard_ja_typeface.get());
  }
}

// Check non-CJK locales do not create locale-specific typeface.
// TODO(crbug.com/1233315 crbug.com/1237860): Locale-specific serif is supported
// only for CJK until these issues were fixed.
TEST_F(FontCacheAndroidTest, LocaleSpecificTypefaceOnlyForCjk) {
  EXPECT_EQ(CreateSerifTypeface(LayoutLocale::Get(AtomicString("en"))),
            nullptr);
  // We can't test CJK locales return non-nullptr because not all devices on all
  // versions of Android have CJK serif fonts.
}

TEST(FontCacheAndroid, GenericFamilyNameForScript) {
  FontDescription english;
  english.SetLocale(LayoutLocale::Get(AtomicString("en")));
  FontDescription chinese;
  chinese.SetLocale(LayoutLocale::Get(AtomicString("zh")));

  AtomicString fallback("MyGenericFamilyNameFallback");

  font_family_names::Init();
  // For non-CJK, getGenericFamilyNameForScript should return the given
  // generic_family_name_fallback except monospace.
  EXPECT_EQ(fallback,
            FontCache::GetGenericFamilyNameForScript(
                font_family_names::kWebkitStandard, fallback, english));
  EXPECT_EQ(font_family_names::kMonospace,
            FontCache::GetGenericFamilyNameForScript(
                font_family_names::kMonospace, fallback, english));

  // For CJK, getGenericFamilyNameForScript should return CJK fonts except
  // monospace.
  EXPECT_NE(fallback,
            FontCache::GetGenericFamilyNameForScript(
                font_family_names::kWebkitStandard, fallback, chinese));
  EXPECT_EQ(font_family_names::kMonospace,
            FontCache::GetGenericFamilyNameForScript(
                font_family_names::kMonospace, fallback, chinese));
}

TEST(FontCacheAndroid, GenericFamilyNameForScriptArabicNastaliq) {
  ScopedNastaliqScriptForTest scoped_feature(true);
  font_family_names::Init();
  AtomicString fallback("MyGenericFamilyNameFallback");

  for (const char* locale_str : {"ur", "ks", "ar-Aran", "und-Aran"}) {
    FontDescription description;
    scoped_refptr<LayoutLocale> locale =
        LayoutLocale::CreateForTesting(AtomicString(locale_str));
    description.SetLocale(locale.get());
    EXPECT_NE(fallback,
              FontCache::GetGenericFamilyNameForScript(
                  font_family_names::kWebkitStandard, fallback, description))
        << locale_str;
    EXPECT_EQ(font_family_names::kMonospace,
              FontCache::GetGenericFamilyNameForScript(
                  font_family_names::kMonospace, fallback, description))
        << locale_str;
  }

  for (const char* locale_str : {"ar", "ur-Arab"}) {
    FontDescription description;
    scoped_refptr<LayoutLocale> locale =
        LayoutLocale::CreateForTesting(AtomicString(locale_str));
    description.SetLocale(locale.get());
    EXPECT_EQ(fallback,
              FontCache::GetGenericFamilyNameForScript(
                  font_family_names::kWebkitStandard, fallback, description))
        << locale_str;
  }
}

TEST_F(FontCacheAndroidTest,
       FallbackFontForCharacterArabicNastaliqDefaultLocale) {
  ScopedNastaliqScriptForTest scoped_feature(true);
  FontCache& font_cache = FontCache::Get();
  constexpr UChar32 kTestChar = 0x0627;  // U+0627 ARABIC LETTER ALEF

  auto fallback_typeface =
      [&](const char* content_locale) -> sk_sp<SkTypeface> {
    FontDescription description;
    description.SetGenericFamily(FontDescription::kStandardFamily);
    if (content_locale) {
      description.SetLocale(LayoutLocale::Get(AtomicString(content_locale)));
    }
    const SimpleFontData* font_data =
        font_cache.FallbackFontForCharacter(description, kTestChar, nullptr);
    return font_data ? font_data->PlatformData().TypefaceSp() : nullptr;
  };

  sk_sp<SkTypeface> nastaliq_typeface;
  sk_sp<SkTypeface> naskh_typeface;
  {
    ScopedDefaultLocale default_locale("en-US");
    nastaliq_typeface = fallback_typeface("ur");
    naskh_typeface = fallback_typeface("ar");
    ASSERT_TRUE(nastaliq_typeface);
    ASSERT_TRUE(naskh_typeface);
    if (nastaliq_typeface == naskh_typeface) {
      GTEST_SKIP() << "Nastaliq fallback font is not available on this device.";
    }
  }

  ScopedDefaultLocale default_locale("ur-PK");
  EXPECT_EQ(nastaliq_typeface, fallback_typeface(nullptr));
  for (const char* locale_str : {"ur", "ks", "ar-Aran"}) {
    EXPECT_EQ(nastaliq_typeface, fallback_typeface(locale_str)) << locale_str;
  }
  for (const char* locale_str : {"ar", "ar-Arab", "ur-Arab", "fa"}) {
    EXPECT_EQ(naskh_typeface, fallback_typeface(locale_str)) << locale_str;
  }
}

}  // namespace blink
