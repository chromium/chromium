// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/fonts/font_cache.h"

#include <unicode/uscript.h>

#include <array>
#include <cstddef>
#include <memory>
#include <string>
#include <utility>

#include "base/feature_list.h"
#include "base/memory/raw_ptr.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/renderer/platform/fonts/font_cache_client.h"
#include "third_party/blink/renderer/platform/fonts/font_description.h"
#include "third_party/blink/renderer/platform/fonts/font_fallback_priority.h"
#include "third_party/blink/renderer/platform/fonts/font_global_context.h"
#include "third_party/blink/renderer/platform/fonts/font_platform_data.h"
#include "third_party/blink/renderer/platform/fonts/font_selection_types.h"
#include "third_party/blink/renderer/platform/fonts/font_unique_name_lookup.h"
#include "third_party/blink/renderer/platform/fonts/simple_font_data.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/testing/font_test_base.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/scoped_default_locale.h"
#include "third_party/blink/renderer/platform/text/layout_locale.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "third_party/blink/renderer/platform/wtf/wtf_size_t.h"
#include "third_party/skia/include/core/SkRefCnt.h"
#include "third_party/skia/include/core/SkString.h"
#include "third_party/skia/include/core/SkTypeface.h"

namespace blink {

namespace {

constexpr char kMatchFamilyStyleCharacterHistogram[] =
    "Blink.Fonts.MatchFamilyStyleCharacter.Duration";

class CountingFontCacheClient final : public FontCacheClient {
 public:
  void FontCacheInvalidated() override { ++invalidations_; }
  int Invalidations() const { return invalidations_; }

 private:
  int invalidations_ = 0;
};

class FakeGMSCoreEmojiLookup final : public FontUniqueNameLookup {
 public:
  void SetEmojiTypeface(sk_sp<SkTypeface> typeface) {
    emoji_typeface_ = std::move(typeface);
  }

  sk_sp<SkTypeface> MatchUniqueName(const String& font_unique_name) override {
    if (font_unique_name == kNotoColorEmojiCompat) {
      return emoji_typeface_;
    }
    return nullptr;
  }

 private:
  sk_sp<SkTypeface> emoji_typeface_;
};

class ScopedFakeGMSCoreEmojiLookup {
 public:
  ScopedFakeGMSCoreEmojiLookup() {
    auto lookup = std::make_unique<FakeGMSCoreEmojiLookup>();
    lookup_ = lookup.get();
    FontGlobalContext::SetFontUniqueNameLookupForTesting(std::move(lookup));
    FontCache::Get().Invalidate();
  }

  ~ScopedFakeGMSCoreEmojiLookup() {
    lookup_ = nullptr;
    FontGlobalContext::SetFontUniqueNameLookupForTesting(nullptr);
    FontCache::Get().Invalidate();
  }

  FakeGMSCoreEmojiLookup* Lookup() { return lookup_; }

 private:
  raw_ptr<FakeGMSCoreEmojiLookup> lookup_;
};

}  // namespace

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

  wtf_size_t CharacterFallbackCacheSize() const {
    return FontCache::Get().AndroidCharacterFallbackCacheSizeForTesting();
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

TEST_F(FontCacheAndroidTest, CharacterFallbackCacheDisabled) {
  base::test::ScopedFeatureList features;
  features.InitAndDisableFeature(features::kAndroidCharacterFallbackCache);
  FontDescription description;

  const SimpleFontData* font_data =
      FontCache::Get().FallbackFontForCharacter(description, 0x0627, nullptr);

  EXPECT_EQ(features::kAndroidCharacterFallbackCache.GetDefaultState(),
            base::FEATURE_DISABLED_BY_DEFAULT);
  EXPECT_TRUE(font_data);
  EXPECT_EQ(CharacterFallbackCacheSize(), 0u);
}

TEST_F(FontCacheAndroidTest,
       CharacterFallbackCacheReusesExactCodepointAcrossSizes) {
  base::test::ScopedFeatureList features(
      features::kAndroidCharacterFallbackCache);
  FontCache& font_cache = FontCache::Get();
  FontDescription size_16;
  size_16.SetComputedSize(16.0f);
  FontDescription size_24;
  size_24.SetComputedSize(24.0f);
  const SimpleFontData* first =
      font_cache.FallbackFontForCharacter(size_16, 0x2605, nullptr);
  ASSERT_TRUE(first);
  base::HistogramTester histograms;

  const SimpleFontData* second =
      font_cache.FallbackFontForCharacter(size_24, 0x2605, nullptr);

  ASSERT_TRUE(second);
  EXPECT_EQ(second->PlatformData().TypefaceSp(),
            first->PlatformData().TypefaceSp());
  EXPECT_FLOAT_EQ(second->PlatformData().size(), 24.0f);
  EXPECT_EQ(CharacterFallbackCacheSize(), 1u);
  histograms.ExpectTotalCount(kMatchFamilyStyleCharacterHistogram, 0);
}

TEST_F(FontCacheAndroidTest, CharacterFallbackCacheCachesLastResortFallback) {
  base::test::ScopedFeatureList features(
      features::kAndroidCharacterFallbackCache);
  FontCache& font_cache = FontCache::Get();
  FontDescription description;
  // U+0378 is permanently unassigned in Unicode and falls back to last resort.
  constexpr UChar32 kUnassignedCodepoint = 0x0378;

  const SimpleFontData* first = font_cache.FallbackFontForCharacter(
      description, kUnassignedCodepoint, nullptr);
  base::HistogramTester histograms;
  const SimpleFontData* second = font_cache.FallbackFontForCharacter(
      description, kUnassignedCodepoint, nullptr);

  ASSERT_TRUE(first);
  ASSERT_TRUE(second);
  EXPECT_EQ(second->PlatformData().Typeface(),
            first->PlatformData().Typeface());
  EXPECT_EQ(CharacterFallbackCacheSize(), 1u);
  histograms.ExpectTotalCount(kMatchFamilyStyleCharacterHistogram, 0);
}

TEST_F(FontCacheAndroidTest, CharacterFallbackCacheEvictsAtCapacity) {
  base::test::ScopedFeatureList features(
      features::kAndroidCharacterFallbackCache);
  FontCache& font_cache = FontCache::Get();
  FontDescription description;
  // U+2500..U+25FF (Box Drawing, Block Elements, and Geometric Shapes) are
  // USCRIPT_COMMON, so each codepoint occupies a distinct entry.
  for (UChar32 c = 0x2500; c < 0x2600; ++c) {
    EXPECT_TRUE(font_cache.FallbackFontForCharacter(description, c, nullptr));
  }
  ASSERT_EQ(CharacterFallbackCacheSize(), 256u);

  const SimpleFontData* overflow_font =
      font_cache.FallbackFontForCharacter(description, 0x2605, nullptr);

  EXPECT_TRUE(overflow_font);
  EXPECT_EQ(CharacterFallbackCacheSize(), 1u);
}

TEST_F(FontCacheAndroidTest, CharacterFallbackCacheRespectsMaxEntriesParam) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeatureWithParameters(
      features::kAndroidCharacterFallbackCache,
      {{features::kAndroidCharacterFallbackCacheMaxEntries.name, "2"}});
  FontCache& font_cache = FontCache::Get();
  FontDescription description;
  EXPECT_TRUE(
      font_cache.FallbackFontForCharacter(description, 0x2500, nullptr));
  EXPECT_TRUE(
      font_cache.FallbackFontForCharacter(description, 0x2501, nullptr));
  ASSERT_EQ(CharacterFallbackCacheSize(), 2u);

  const SimpleFontData* overflow_font =
      font_cache.FallbackFontForCharacter(description, 0x2502, nullptr);

  EXPECT_TRUE(overflow_font);
  EXPECT_EQ(CharacterFallbackCacheSize(), 1u);
}

TEST_F(FontCacheAndroidTest, EmojiFallbackCachePreservesPresentationAndSize) {
  FontCache& font_cache = FontCache::Get();
  FontDescription size_16;
  size_16.SetComputedSize(16.0f);
  FontDescription size_32;
  size_32.SetComputedSize(32.0f);
  sk_sp<SkTypeface> expected_text_sun;
  sk_sp<SkTypeface> expected_color_sun;
  {
    base::test::ScopedFeatureList disable_cache;
    disable_cache.InitAndDisableFeature(
        features::kAndroidCharacterFallbackCache);
    // U+2600 (BLACK SUN WITH RAYS) supports both monochrome text and color
    // emoji presentations.
    const SimpleFontData* uncached_text_sun =
        font_cache.FallbackFontForCharacter(size_16, 0x2600, nullptr,
                                            FontFallbackPriority::kText);
    const SimpleFontData* uncached_color_sun =
        font_cache.FallbackFontForCharacter(size_16, 0x2600, nullptr,
                                            FontFallbackPriority::kEmojiEmoji);
    ASSERT_TRUE(uncached_text_sun);
    ASSERT_TRUE(uncached_color_sun);
    expected_text_sun = uncached_text_sun->PlatformData().TypefaceSp();
    expected_color_sun = uncached_color_sun->PlatformData().TypefaceSp();
  }
  font_cache.Invalidate();
  base::test::ScopedFeatureList features(
      features::kAndroidCharacterFallbackCache);
  const SimpleFontData* cached_text_sun = font_cache.FallbackFontForCharacter(
      size_16, 0x2600, nullptr, FontFallbackPriority::kText);
  const SimpleFontData* cached_color_sun = font_cache.FallbackFontForCharacter(
      size_16, 0x2600, nullptr, FontFallbackPriority::kEmojiEmoji);
  const SimpleFontData* emoji_16 = font_cache.FallbackFontForCharacter(
      size_16, 0x1F600, nullptr, FontFallbackPriority::kEmojiEmoji);
  base::HistogramTester histograms;

  const SimpleFontData* text_sun_32 = font_cache.FallbackFontForCharacter(
      size_32, 0x2600, nullptr, FontFallbackPriority::kText);
  const SimpleFontData* color_sun_32 = font_cache.FallbackFontForCharacter(
      size_32, 0x2600, nullptr, FontFallbackPriority::kEmojiEmoji);
  const SimpleFontData* emoji_32 = font_cache.FallbackFontForCharacter(
      size_32, 0x1F600, nullptr, FontFallbackPriority::kEmojiEmoji);

  ASSERT_TRUE(cached_text_sun);
  ASSERT_TRUE(cached_color_sun);
  ASSERT_TRUE(text_sun_32);
  ASSERT_TRUE(color_sun_32);
  ASSERT_TRUE(emoji_16);
  ASSERT_TRUE(emoji_32);
  EXPECT_EQ(cached_text_sun->PlatformData().TypefaceSp(), expected_text_sun);
  EXPECT_EQ(cached_color_sun->PlatformData().TypefaceSp(), expected_color_sun);
  EXPECT_EQ(text_sun_32->PlatformData().TypefaceSp(), expected_text_sun);
  EXPECT_FLOAT_EQ(text_sun_32->PlatformData().size(), 32.0f);
  EXPECT_EQ(color_sun_32->PlatformData().TypefaceSp(), expected_color_sun);
  EXPECT_FLOAT_EQ(color_sun_32->PlatformData().size(), 32.0f);
  EXPECT_EQ(emoji_32->PlatformData().TypefaceSp(),
            emoji_16->PlatformData().TypefaceSp());
  EXPECT_FLOAT_EQ(emoji_32->PlatformData().size(), 32.0f);
  histograms.ExpectTotalCount(kMatchFamilyStyleCharacterHistogram, 0);
}

TEST_F(FontCacheAndroidTest,
       CharacterFallbackCacheIsolatesLocaleSerifAndStyle) {
  ScopedNastaliqScriptForTest scoped_nastaliq(true);
  ScopedDefaultLocale default_locale("en-US");
  base::test::ScopedFeatureList features(
      features::kAndroidCharacterFallbackCache);
  FontCache& font_cache = FontCache::Get();
  FontDescription ar_desc;
  ar_desc.SetLocale(LayoutLocale::Get(AtomicString("ar")));
  ar_desc.SetComputedSize(16.0f);
  FontDescription ur_desc = ar_desc;
  ur_desc.SetLocale(LayoutLocale::Get(AtomicString("ur")));
  FontDescription ar_serif_desc = ar_desc;
  ar_serif_desc.SetGenericFamily(FontDescription::kSerifFamily);
  FontDescription ar_bold_desc = ar_desc;
  ar_bold_desc.SetWeight(kBoldWeightValue);
  FontDescription ar_italic_desc = ar_desc;
  ar_italic_desc.SetStyle(kItalicSlopeValue);
  FontDescription ar_expanded_desc = ar_desc;
  ar_expanded_desc.SetStretch(kExpandedWidthValue);
  const auto descriptions = std::to_array<FontDescription>({
      ar_desc,
      ur_desc,
      ar_serif_desc,
      ar_bold_desc,
      ar_italic_desc,
      ar_expanded_desc,
  });
  // U+2605 (BLACK STAR) is USCRIPT_COMMON so it uses exact-codepoint keying
  // even when script-shared caching is enabled.
  constexpr UChar32 kExactKeyChar = 0x2605;
  const auto description_count = static_cast<wtf_size_t>(descriptions.size());
  Vector<sk_sp<SkTypeface>> initial_typefaces;
  initial_typefaces.reserve(description_count);
  for (size_t i = 0; i < descriptions.size(); ++i) {
    const SimpleFontData* font_data = font_cache.FallbackFontForCharacter(
        descriptions[i], kExactKeyChar, nullptr);
    ASSERT_TRUE(font_data) << i;
    initial_typefaces.push_back(font_data->PlatformData().TypefaceSp());
  }
  ASSERT_EQ(CharacterFallbackCacheSize(), description_count);
  base::HistogramTester histograms;

  HeapVector<Member<const SimpleFontData>> hit_fonts;
  hit_fonts.reserve(description_count);
  for (const FontDescription& desc : descriptions) {
    FontDescription resized_desc = desc;
    resized_desc.SetComputedSize(24.0f);
    hit_fonts.push_back(font_cache.FallbackFontForCharacter(
        resized_desc, kExactKeyChar, nullptr));
  }

  histograms.ExpectTotalCount(kMatchFamilyStyleCharacterHistogram, 0);
  EXPECT_EQ(CharacterFallbackCacheSize(), description_count);
  for (wtf_size_t i = 0; i < hit_fonts.size(); ++i) {
    ASSERT_TRUE(hit_fonts[i]) << i;
    EXPECT_EQ(hit_fonts[i]->PlatformData().TypefaceSp(), initial_typefaces[i])
        << i;
    EXPECT_FLOAT_EQ(hit_fonts[i]->PlatformData().size(), 24.0f) << i;
  }
}

TEST_F(FontCacheAndroidTest,
       EmojiFallbackCacheUpgradesWhenGMSCoreBecomesReady) {
  FontCache& font_cache = FontCache::Get();
  FontDescription description;
  description.SetComputedSize(16.0f);
  constexpr UChar32 kEmojiChar = 0x2600;
  sk_sp<SkTypeface> alternate_typeface;
  {
    base::test::ScopedFeatureList disable_cache;
    disable_cache.InitAndDisableFeature(
        features::kAndroidCharacterFallbackCache);
    const SimpleFontData* text_sun = font_cache.FallbackFontForCharacter(
        description, kEmojiChar, nullptr, FontFallbackPriority::kText);
    ASSERT_TRUE(text_sun);
    alternate_typeface = text_sun->PlatformData().TypefaceSp();
  }
  ScopedFakeGMSCoreEmojiLookup fake_gmscore;
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      {features::kAndroidCharacterFallbackCache, features::kGMSCoreEmoji}, {});
  const SimpleFontData* initial_emoji = font_cache.FallbackFontForCharacter(
      description, kEmojiChar, nullptr, FontFallbackPriority::kEmojiEmoji);
  ASSERT_TRUE(initial_emoji);
  ASSERT_TRUE(alternate_typeface);
  SkTypeface* initial_typeface = initial_emoji->PlatformData().Typeface();
  ASSERT_TRUE(initial_typeface);
  SkString postscript_name;
  initial_typeface->getPostScriptName(&postscript_name);
  if (!postscript_name.equals("NotoColorEmoji")) {
    GTEST_SKIP() << "Device firmware emoji font is not NotoColorEmoji.";
  }
  if (initial_typeface == alternate_typeface.get() ||
      alternate_typeface->unicharToGlyph(kEmojiChar) == 0) {
    GTEST_SKIP() << "Device lacks a distinct text glyph font for U+2600.";
  }
  fake_gmscore.Lookup()->SetEmojiTypeface(alternate_typeface);
  base::HistogramTester histograms;

  const SimpleFontData* upgraded_emoji = font_cache.FallbackFontForCharacter(
      description, kEmojiChar, nullptr, FontFallbackPriority::kEmojiEmoji);

  ASSERT_TRUE(upgraded_emoji);
  EXPECT_EQ(upgraded_emoji->PlatformData().Typeface(),
            alternate_typeface.get());
  histograms.ExpectTotalCount(kMatchFamilyStyleCharacterHistogram, 0);
}

TEST_F(FontCacheAndroidTest, CharacterFallbackCacheClearsOnReleaseMemory) {
  base::test::ScopedFeatureList features(
      features::kAndroidCharacterFallbackCache);
  FontCache& font_cache = FontCache::Get();
  Persistent<CountingFontCacheClient> client =
      MakeGarbageCollected<CountingFontCacheClient>();
  font_cache.AddClient(client);
  FontDescription description;
  EXPECT_TRUE(
      font_cache.FallbackFontForCharacter(description, 0x0627, nullptr));
  ASSERT_EQ(CharacterFallbackCacheSize(), 1u);

  font_cache.ReleaseMemory();

  EXPECT_EQ(client->Invalidations(), 0);
  EXPECT_EQ(CharacterFallbackCacheSize(), 0u);
}

TEST_F(FontCacheAndroidTest, CharacterFallbackCacheClearsOnInvalidate) {
  base::test::ScopedFeatureList features(
      features::kAndroidCharacterFallbackCache);
  FontCache& font_cache = FontCache::Get();
  Persistent<CountingFontCacheClient> client =
      MakeGarbageCollected<CountingFontCacheClient>();
  font_cache.AddClient(client);
  FontDescription description;
  EXPECT_TRUE(
      font_cache.FallbackFontForCharacter(description, 0x0627, nullptr));
  ASSERT_EQ(CharacterFallbackCacheSize(), 1u);

  font_cache.Invalidate();

  EXPECT_EQ(client->Invalidations(), 1);
  EXPECT_EQ(CharacterFallbackCacheSize(), 0u);
}

TEST_F(FontCacheAndroidTest,
       ScriptSharedFallbackCacheAcrossNonLatinScriptsAndSizes) {
  base::test::ScopedFeatureList features(
      features::kAndroidCharacterFallbackCache);
  ScopedDefaultLocale default_locale("en-US");
  FontCache& font_cache = FontCache::Get();
  FontDescription size_16;
  size_16.SetComputedSize(16.0f);
  FontDescription size_24;
  size_24.SetComputedSize(24.0f);
  constexpr auto kScriptPairs = std::to_array<std::pair<UChar32, UChar32>>({
      {0x0628, 0x0629},  // Arabic (non-exemplar seeds slot via 0x0627)
      {0x0E01, 0x0E02},  // Thai
      {0x0915, 0x0916},  // Devanagari
      {0xAC00, 0xAC01},  // Hangul
      {0x4E00, 0x4E01},  // Han
  });
  Vector<sk_sp<SkTypeface>> first_typefaces;
  first_typefaces.reserve(kScriptPairs.size());
  for (const auto& [first, second] : kScriptPairs) {
    const SimpleFontData* font_data =
        font_cache.FallbackFontForCharacter(size_16, first, nullptr);
    ASSERT_TRUE(font_data);
    first_typefaces.push_back(font_data->PlatformData().TypefaceSp());
  }
  ASSERT_EQ(CharacterFallbackCacheSize(), kScriptPairs.size());
  base::HistogramTester histograms;

  HeapVector<Member<const SimpleFontData>> second_fonts;
  second_fonts.reserve(kScriptPairs.size());
  for (const auto& [first, second] : kScriptPairs) {
    second_fonts.push_back(
        font_cache.FallbackFontForCharacter(size_24, second, nullptr));
  }

  histograms.ExpectTotalCount(kMatchFamilyStyleCharacterHistogram, 0);
  EXPECT_EQ(CharacterFallbackCacheSize(), kScriptPairs.size());
  for (wtf_size_t i = 0; i < second_fonts.size(); ++i) {
    ASSERT_TRUE(second_fonts[i]);
    EXPECT_EQ(second_fonts[i]->PlatformData().TypefaceSp(), first_typefaces[i]);
    EXPECT_FLOAT_EQ(second_fonts[i]->PlatformData().size(), 24.0f);
  }
}

TEST_F(FontCacheAndroidTest, ScriptSharedFallbackCacheGuardrails) {
  FontCache& font_cache = FontCache::Get();
  ScopedDefaultLocale default_locale("en-US");
  FontDescription description;
  description.SetComputedSize(16.0f);
  sk_sp<SkTypeface> expected_bmp_han;
  {
    base::test::ScopedFeatureList disable_cache;
    disable_cache.InitAndDisableFeature(
        features::kAndroidCharacterFallbackCache);
    const SimpleFontData* uncached_bmp_han =
        font_cache.FallbackFontForCharacter(description, 0x4E00, nullptr);
    ASSERT_TRUE(uncached_bmp_han);
    expected_bmp_han = uncached_bmp_han->PlatformData().TypefaceSp();
  }
  font_cache.Invalidate();
  base::test::ScopedFeatureList features(
      features::kAndroidCharacterFallbackCache);
  // Plane 2 CJK Extension B (0x20000) and USCRIPT_COMMON characters (Devanagari
  // danda 0x0964, ideographic comma 0x3001, black star 0x2605) must each occupy
  // an exact-codepoint slot instead of sharing a script slot.
  constexpr UChar32 kPlane2Han = 0x20000;
  constexpr auto kCommonChars =
      std::to_array<UChar32>({0x0964, 0x3001, 0x2605});

  const SimpleFontData* plane2_font =
      font_cache.FallbackFontForCharacter(description, kPlane2Han, nullptr);
  const SimpleFontData* cached_bmp_han =
      font_cache.FallbackFontForCharacter(description, 0x4E00, nullptr);
  const wtf_size_t size_after_han = CharacterFallbackCacheSize();
  for (UChar32 c : kCommonChars) {
    EXPECT_TRUE(font_cache.FallbackFontForCharacter(description, c, nullptr));
  }
  const wtf_size_t size_after_common = CharacterFallbackCacheSize();
  // Explicit non-Nastaliq `und-<Script>` tags must also bypass the shared
  // slot and use exact-codepoint entries.
  FontDescription und_deva_desc;
  scoped_refptr<LayoutLocale> und_deva_locale =
      LayoutLocale::CreateForTesting(AtomicString("und-Deva"));
  und_deva_desc.SetLocale(und_deva_locale.get());
  EXPECT_TRUE(
      font_cache.FallbackFontForCharacter(und_deva_desc, 0x0915, nullptr));
  EXPECT_TRUE(
      font_cache.FallbackFontForCharacter(und_deva_desc, 0x0916, nullptr));
  const wtf_size_t size_after_und_deva = CharacterFallbackCacheSize();
  // Non-text priorities and negative codepoints must bypass script sharing.
  EXPECT_TRUE(font_cache.FallbackFontForCharacter(
      description, 0x4E00, nullptr, FontFallbackPriority::kEmojiEmoji));
  EXPECT_TRUE(font_cache.FallbackFontForCharacter(
      description, 0x4E01, nullptr, FontFallbackPriority::kEmojiEmoji));
  const wtf_size_t size_after_emoji_han = CharacterFallbackCacheSize();
  EXPECT_TRUE(font_cache.FallbackFontForCharacter(description, -3, nullptr));
  const wtf_size_t size_after_negative = CharacterFallbackCacheSize();
  const SimpleFontData* ar_alef =
      font_cache.FallbackFontForCharacter(description, 0x0627, nullptr);
  const wtf_size_t size_after_arabic = CharacterFallbackCacheSize();
  base::HistogramTester histograms;
  for (UChar32 c : kCommonChars) {
    EXPECT_TRUE(font_cache.FallbackFontForCharacter(description, c, nullptr));
  }
  EXPECT_TRUE(
      font_cache.FallbackFontForCharacter(und_deva_desc, 0x0915, nullptr));
  EXPECT_TRUE(
      font_cache.FallbackFontForCharacter(und_deva_desc, 0x0916, nullptr));
  EXPECT_TRUE(font_cache.FallbackFontForCharacter(
      description, 0x4E00, nullptr, FontFallbackPriority::kEmojiEmoji));
  EXPECT_TRUE(font_cache.FallbackFontForCharacter(
      description, 0x4E01, nullptr, FontFallbackPriority::kEmojiEmoji));
  const SimpleFontData* ar_beh =
      font_cache.FallbackFontForCharacter(description, 0x0628, nullptr);

  EXPECT_TRUE(plane2_font);
  ASSERT_TRUE(cached_bmp_han);
  ASSERT_TRUE(ar_alef);
  ASSERT_TRUE(ar_beh);
  EXPECT_EQ(cached_bmp_han->PlatformData().TypefaceSp(), expected_bmp_han);
  EXPECT_EQ(ar_beh->PlatformData().Typeface(),
            ar_alef->PlatformData().Typeface());
  // 1 exact slot for Plane 2 + 1 shared slot for BMP Han.
  EXPECT_EQ(size_after_han, 2u);
  // Plus 3 distinct exact slots for the USCRIPT_COMMON characters.
  EXPECT_EQ(size_after_common, 5u);
  // Plus 2 distinct exact slots for the explicit `und-Deva` request.
  EXPECT_EQ(size_after_und_deva, 7u);
  // Plus 2 distinct exact slots for non-text priority Han lookups.
  EXPECT_EQ(size_after_emoji_han, 9u);
  // Negative codepoints do not allocate entries or collide with shared slots.
  EXPECT_EQ(size_after_negative, 9u);
  EXPECT_EQ(size_after_arabic, 10u);
  histograms.ExpectTotalCount(kMatchFamilyStyleCharacterHistogram, 0);
}

TEST_F(FontCacheAndroidTest,
       ScriptSharedFallbackCacheIsolatesLocaleSerifAndStyle) {
  ScopedNastaliqScriptForTest scoped_nastaliq(true);
  ScopedDefaultLocale default_locale("en-US");
  base::test::ScopedFeatureList features(
      features::kAndroidCharacterFallbackCache);
  FontCache& font_cache = FontCache::Get();
  FontDescription ar_desc;
  ar_desc.SetLocale(LayoutLocale::Get(AtomicString("ar")));
  FontDescription ur_desc;
  ur_desc.SetLocale(LayoutLocale::Get(AtomicString("ur")));
  FontDescription ar_serif_desc = ar_desc;
  ar_serif_desc.SetGenericFamily(FontDescription::kSerifFamily);
  FontDescription ar_bold_desc = ar_desc;
  ar_bold_desc.SetWeight(kBoldWeightValue);
  FontDescription ar_italic_desc = ar_desc;
  ar_italic_desc.SetStyle(kItalicSlopeValue);
  const SimpleFontData* ar_alef =
      font_cache.FallbackFontForCharacter(ar_desc, 0x0627, nullptr);
  const SimpleFontData* ur_alef =
      font_cache.FallbackFontForCharacter(ur_desc, 0x0627, nullptr);
  const SimpleFontData* ar_serif_alef =
      font_cache.FallbackFontForCharacter(ar_serif_desc, 0x0627, nullptr);
  const SimpleFontData* ar_bold_alef =
      font_cache.FallbackFontForCharacter(ar_bold_desc, 0x0627, nullptr);
  const SimpleFontData* ar_italic_alef =
      font_cache.FallbackFontForCharacter(ar_italic_desc, 0x0627, nullptr);
  const SimpleFontData* ur_deva_ka =
      font_cache.FallbackFontForCharacter(ur_desc, 0x0915, nullptr);
  const LayoutLocale* ja = LayoutLocale::Get(AtomicString("ja"));
  sk_sp<SkTypeface> serif_ja_typeface = CreateSerifTypeface(ja);
  FontDescription ja_desc;
  ja_desc.SetLocale(ja);
  FontDescription ja_serif_desc = ja_desc;
  ja_serif_desc.SetGenericFamily(FontDescription::kSerifFamily);
  const SimpleFontData* ja_sans_han_1 = nullptr;
  const SimpleFontData* ja_serif_han_1 = nullptr;
  if (serif_ja_typeface) {
    ja_sans_han_1 =
        font_cache.FallbackFontForCharacter(ja_desc, 0x4E00, nullptr);
    ja_serif_han_1 =
        font_cache.FallbackFontForCharacter(ja_serif_desc, 0x4E00, nullptr);
  }
  base::HistogramTester histograms;

  const SimpleFontData* ar_beh =
      font_cache.FallbackFontForCharacter(ar_desc, 0x0628, nullptr);
  const SimpleFontData* ur_beh =
      font_cache.FallbackFontForCharacter(ur_desc, 0x0628, nullptr);
  const SimpleFontData* ar_serif_beh =
      font_cache.FallbackFontForCharacter(ar_serif_desc, 0x0628, nullptr);
  const SimpleFontData* ar_bold_beh =
      font_cache.FallbackFontForCharacter(ar_bold_desc, 0x0628, nullptr);
  const SimpleFontData* ar_italic_beh =
      font_cache.FallbackFontForCharacter(ar_italic_desc, 0x0628, nullptr);
  const SimpleFontData* ur_deva_kha =
      font_cache.FallbackFontForCharacter(ur_desc, 0x0916, nullptr);
  const SimpleFontData* ja_sans_han_2 = nullptr;
  const SimpleFontData* ja_serif_han_2 = nullptr;
  if (serif_ja_typeface) {
    ja_sans_han_2 =
        font_cache.FallbackFontForCharacter(ja_desc, 0x4E01, nullptr);
    ja_serif_han_2 =
        font_cache.FallbackFontForCharacter(ja_serif_desc, 0x4E01, nullptr);
  }

  ASSERT_TRUE(ar_alef);
  ASSERT_TRUE(ur_alef);
  ASSERT_TRUE(ar_serif_alef);
  ASSERT_TRUE(ar_bold_alef);
  ASSERT_TRUE(ar_italic_alef);
  ASSERT_TRUE(ur_deva_ka);
  ASSERT_TRUE(ar_beh);
  ASSERT_TRUE(ur_beh);
  ASSERT_TRUE(ar_serif_beh);
  ASSERT_TRUE(ar_bold_beh);
  ASSERT_TRUE(ar_italic_beh);
  ASSERT_TRUE(ur_deva_kha);
  // 5 shared Arabic slots + 1 shared Devanagari slot under `und-Aran`, plus
  // sans and serif Han slots when `ja` has a distinct serif typeface.
  EXPECT_EQ(CharacterFallbackCacheSize(), serif_ja_typeface ? 8u : 6u);
  EXPECT_EQ(ar_beh->PlatformData().Typeface(),
            ar_alef->PlatformData().Typeface());
  EXPECT_EQ(ur_beh->PlatformData().Typeface(),
            ur_alef->PlatformData().Typeface());
  EXPECT_EQ(ar_serif_beh->PlatformData().Typeface(),
            ar_serif_alef->PlatformData().Typeface());
  EXPECT_EQ(ar_bold_beh->PlatformData().Typeface(),
            ar_bold_alef->PlatformData().Typeface());
  EXPECT_EQ(ar_italic_beh->PlatformData().Typeface(),
            ar_italic_alef->PlatformData().Typeface());
  EXPECT_EQ(ur_deva_kha->PlatformData().Typeface(),
            ur_deva_ka->PlatformData().Typeface());
  if (serif_ja_typeface) {
    ASSERT_TRUE(ja_sans_han_1);
    ASSERT_TRUE(ja_serif_han_1);
    ASSERT_TRUE(ja_sans_han_2);
    ASSERT_TRUE(ja_serif_han_2);
    EXPECT_EQ(ja_serif_han_1->PlatformData().Typeface(),
              serif_ja_typeface.get());
    EXPECT_EQ(ja_serif_han_2->PlatformData().Typeface(),
              serif_ja_typeface.get());
    EXPECT_NE(ja_serif_han_1->PlatformData().Typeface(),
              ja_sans_han_1->PlatformData().Typeface());
    EXPECT_EQ(ja_sans_han_2->PlatformData().Typeface(),
              ja_sans_han_1->PlatformData().Typeface());
  }
  histograms.ExpectTotalCount(kMatchFamilyStyleCharacterHistogram, 0);
}

TEST_F(FontCacheAndroidTest,
       ScriptSharedFallbackCacheFallsThroughOnExemplarMiss) {
  base::test::ScopedFeatureList features(
      features::kAndroidCharacterFallbackCache);
  ScopedDefaultLocale default_locale("en-US");
  FontCache& font_cache = FontCache::Get();
  FontDescription description;
  const SimpleFontData* exemplar_font =
      font_cache.FallbackFontForCharacter(description, 0x0627, nullptr);
  ASSERT_TRUE(exemplar_font);
  sk_sp<SkTypeface> primary_typeface =
      exemplar_font->PlatformData().TypefaceSp();
  ASSERT_TRUE(primary_typeface);
  UChar32 missing_arabic_char = 0;
  // Probe assigned BMP Arabic Extended-B/A codepoints that are absent from the
  // primary Arabic font on Android.
  for (UChar32 candidate : {0x0870, 0x0871, 0x088E, 0x0897, 0x0898, 0x08D3}) {
    UErrorCode err = U_ZERO_ERROR;
    if (uscript_getScript(candidate, &err) == USCRIPT_ARABIC &&
        U_SUCCESS(err) && primary_typeface->unicharToGlyph(candidate) == 0) {
      missing_arabic_char = candidate;
      break;
    }
  }
  if (missing_arabic_char == 0) {
    GTEST_SKIP() << "Primary Arabic font covers all probed extended chars.";
  }
  font_cache.Invalidate();
  ASSERT_EQ(CharacterFallbackCacheSize(), 0u);
  const SimpleFontData* first_miss = font_cache.FallbackFontForCharacter(
      description, missing_arabic_char, nullptr);
  base::HistogramTester histograms;

  const SimpleFontData* second_miss = font_cache.FallbackFontForCharacter(
      description, missing_arabic_char, nullptr);
  const SimpleFontData* cached_beh =
      font_cache.FallbackFontForCharacter(description, 0x0628, nullptr);

  ASSERT_TRUE(first_miss);
  ASSERT_TRUE(second_miss);
  ASSERT_TRUE(cached_beh);
  EXPECT_EQ(second_miss->PlatformData().Typeface(),
            first_miss->PlatformData().Typeface());
  EXPECT_EQ(cached_beh->PlatformData().TypefaceSp(), primary_typeface);
  // 1 shared Arabic script slot + 1 exact fallback slot for the uncovered char.
  EXPECT_EQ(CharacterFallbackCacheSize(), 2u);
  histograms.ExpectTotalCount(kMatchFamilyStyleCharacterHistogram, 0);
}

}  // namespace blink
