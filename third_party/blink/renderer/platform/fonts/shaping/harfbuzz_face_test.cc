// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/fonts/shaping/harfbuzz_face.h"

#include <hb.h>

#include <tuple>

#include "build/buildflag.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/platform/fonts/buildflags.h"
#include "third_party/blink/renderer/platform/fonts/font.h"
#include "third_party/blink/renderer/platform/fonts/font_platform_data.h"
#include "third_party/blink/renderer/platform/fonts/glyph.h"
#include "third_party/blink/renderer/platform/fonts/shaping/variation_selector_mode.h"
#include "third_party/blink/renderer/platform/testing/font_test_base.h"
#include "third_party/blink/renderer/platform/testing/font_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/googletest/src/googletest/include/gtest/gtest.h"

namespace blink {

namespace {

String WptFontPath(const String& font_name) {
  return test::BlinkWebTestsDir() +
         "/external/wpt/css/css-fonts/resources/vs/" + font_name;
}

hb_codepoint_t GetGlyphForVariationSequenceFromFont(
    Font* font,
    UChar32 character,
    UChar32 variation_selector,
    VariationSelectorMode variation_selector_mode) {
  const FontPlatformData& font_without_char_platform_data =
      font->PrimaryFont()->PlatformData();
  HarfBuzzFace* face_without_char =
      font_without_char_platform_data.GetHarfBuzzFace();
  EXPECT_TRUE(face_without_char);
  face_without_char->SetVariationSelectorMode(variation_selector_mode);
  return face_without_char->HarfBuzzGetGlyphForTesting(character,
                                                       variation_selector);
}

hb_codepoint_t GetGlyphForEmojiVsFromFontWithVs15(
    UChar32 character,
    UChar32 variation_selector,
    VariationSelectorMode variation_selector_mode) {
  Font* font =
      test::CreateTestFont(AtomicString("Noto Emoji"),
                           WptFontPath("NotoEmoji-Regular_subset.ttf"), 11);
  return GetGlyphForVariationSequenceFromFont(
      font, character, variation_selector, variation_selector_mode);
}

hb_codepoint_t GetGlyphForEmojiVsFromFontWithVs16(
    UChar32 character,
    UChar32 variation_selector,
    VariationSelectorMode variation_selector_mode) {
  Font* font = test::CreateTestFont(
      AtomicString("Noto Color Emoji"),
      WptFontPath("NotoColorEmoji-Regular_subset.ttf"), 11);
  return GetGlyphForVariationSequenceFromFont(
      font, character, variation_selector, variation_selector_mode);
}

hb_codepoint_t GetGlyphForStandardizedVsFromFontWithBaseCharOnly(
    VariationSelectorMode variation_selector_mode) {
  UChar32 character = uchar::kMongolianLetterA;
  UChar32 variation_selector = uchar::kMongolianFreeVariationSelectorTwo;

  Font* font = test::CreateTestFont(AtomicString("Noto Sans Mongolian"),
                                    blink::test::BlinkWebTestsFontsTestDataPath(
                                        "noto/NotoSansMongolian-regular.woff2"),
                                    11);
  return GetGlyphForVariationSequenceFromFont(
      font, character, variation_selector, variation_selector_mode);
}

hb_codepoint_t GetGlyphForCjkVsFromFontWithVs(
    VariationSelectorMode variation_selector_mode) {
  UChar32 character = uchar::kFullwidthExclamationMark;
  UChar32 variation_selector = uchar::kVariationSelector2;

  Font* font = test::CreateTestFont(
      AtomicString("Noto Sans CJK JP"),
      blink::test::BlinkWebTestsFontsTestDataPath(
          "noto/cjk/NotoSansCJKjp-Regular-subset-chws.otf"),
      11);
  return GetGlyphForVariationSequenceFromFont(
      font, character, variation_selector, variation_selector_mode);
}

}  // namespace

// The parameters are whether HarfRust does the shaping, and whether the shaper
// shares a typeface's font tables or gets a copy of each of them. Sharing only
// makes a difference for a face that has no access to its font's data as one
// block of memory, which is every face on Apple platforms.
class HarfBuzzFaceTest
    : public FontTestBase,
      public testing::WithParamInterface<std::tuple<bool, bool>> {
 protected:
  ScopedHarfRustShapingForTest scoped_harfrust_{std::get<0>(GetParam())};
  ScopedHarfBuzzSharedFontTablesForTest scoped_shared_tables_{
      std::get<1>(GetParam())};
};

INSTANTIATE_TEST_SUITE_P(All,
                         HarfBuzzFaceTest,
                         testing::Combine(testing::Bool(), testing::Bool()));

TEST_P(HarfBuzzFaceTest, HarfBuzzGetNominalGlyph_TestFontWithVs) {
  hb_codepoint_t glyph =
      GetGlyphForCjkVsFromFontWithVs(VariationSelectorMode::kUseSpecified);
  EXPECT_TRUE(glyph);
  EXPECT_NE(glyph, kUnmatchedVsGlyphId);
}

TEST_P(HarfBuzzFaceTest, HarfBuzzGetNominalGlyph_TestFontWithVs_IgnoreVs) {
  hb_codepoint_t glyph =
      GetGlyphForCjkVsFromFontWithVs(VariationSelectorMode::kIgnore);
  EXPECT_TRUE(glyph);
  EXPECT_NE(glyph, kUnmatchedVsGlyphId);
}

TEST_P(HarfBuzzFaceTest, HarfBuzzGetNominalGlyph_TestFontWithBaseCharOnly) {
  EXPECT_EQ(GetGlyphForStandardizedVsFromFontWithBaseCharOnly(
                VariationSelectorMode::kUseSpecified),
            kUnmatchedVsGlyphId);
}

TEST_P(HarfBuzzFaceTest,
       HarfBuzzGetNominalGlyph_TestFontWithBaseCharOnly_IgnoreVs) {
  hb_codepoint_t glyph = GetGlyphForStandardizedVsFromFontWithBaseCharOnly(
      VariationSelectorMode::kIgnore);
  EXPECT_FALSE(glyph);
}

TEST_P(HarfBuzzFaceTest, HarfBuzzGetNominalGlyph_TestFontWithoutBaseChar) {
  UChar32 character = uchar::kFullwidthExclamationMark;
  UChar32 variation_selector = uchar::kVariationSelector2;

  Font* font = test::CreateAhemFont(11);
  EXPECT_FALSE(GetGlyphForVariationSequenceFromFont(
      font, character, variation_selector,
      VariationSelectorMode::kUseSpecified));
}

TEST_P(HarfBuzzFaceTest, HarfBuzzGetNominalGlyph_TestVariantEmojiEmoji) {
  UChar32 character = uchar::kShakingFaceEmoji;
  UChar32 variation_selector = 0;

  hb_codepoint_t glyph_from_font_with_vs15 = GetGlyphForEmojiVsFromFontWithVs15(
      character, variation_selector, VariationSelectorMode::kForce16);
  EXPECT_EQ(glyph_from_font_with_vs15, kUnmatchedVsGlyphId);

  hb_codepoint_t glyph_from_font_with_vs16 = GetGlyphForEmojiVsFromFontWithVs16(
      character, variation_selector, VariationSelectorMode::kForce16);
  EXPECT_TRUE(glyph_from_font_with_vs16);
  EXPECT_NE(glyph_from_font_with_vs16, kUnmatchedVsGlyphId);
}

TEST_P(HarfBuzzFaceTest, HarfBuzzGetNominalGlyph_TestVariantEmojiText) {
  UChar32 character = uchar::kShakingFaceEmoji;
  UChar32 variation_selector = 0;

  hb_codepoint_t glyph_from_font_with_vs15 = GetGlyphForEmojiVsFromFontWithVs15(
      character, variation_selector, VariationSelectorMode::kForce15);
  EXPECT_TRUE(glyph_from_font_with_vs15);
  EXPECT_NE(glyph_from_font_with_vs15, kUnmatchedVsGlyphId);

  hb_codepoint_t glyph_from_font_with_vs16 = GetGlyphForEmojiVsFromFontWithVs16(
      character, variation_selector, VariationSelectorMode::kForce15);
  EXPECT_EQ(glyph_from_font_with_vs16, kUnmatchedVsGlyphId);
}

TEST_P(HarfBuzzFaceTest, HarfBuzzGetNominalGlyph_TestVariantEmojiUnicode) {
  UChar32 character = uchar::kShakingFaceEmoji;
  UChar32 variation_selector = 0;

  hb_codepoint_t glyph_from_font_with_vs15 = GetGlyphForEmojiVsFromFontWithVs15(
      character, variation_selector,
      VariationSelectorMode::kUseUnicodeDefaultPresentation);
  EXPECT_EQ(glyph_from_font_with_vs15, kUnmatchedVsGlyphId);

  hb_codepoint_t glyph_from_font_with_vs16 = GetGlyphForEmojiVsFromFontWithVs16(
      character, variation_selector,
      VariationSelectorMode::kUseUnicodeDefaultPresentation);
  EXPECT_TRUE(glyph_from_font_with_vs16);
  EXPECT_NE(glyph_from_font_with_vs16, kUnmatchedVsGlyphId);
}

TEST_P(HarfBuzzFaceTest, HarfBuzzGetNominalGlyph_TestVsOverrideVariantEmoji) {
  UChar32 character = uchar::kShakingFaceEmoji;
  UChar32 variation_selector = uchar::kVariationSelector15;

  hb_codepoint_t glyph_from_font_with_vs15 = GetGlyphForEmojiVsFromFontWithVs15(
      character, variation_selector, VariationSelectorMode::kForce16);
  EXPECT_TRUE(glyph_from_font_with_vs15);
  EXPECT_NE(glyph_from_font_with_vs15, kUnmatchedVsGlyphId);

  hb_codepoint_t glyph_from_font_with_vs16 = GetGlyphForEmojiVsFromFontWithVs16(
      character, variation_selector, VariationSelectorMode::kForce16);
  EXPECT_EQ(glyph_from_font_with_vs16, kUnmatchedVsGlyphId);
}

// Test emoji variation selectors support in system fallback. We are only
// enabling this feature on Windows, Android and Mac platforms.
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_WIN)
TEST_P(HarfBuzzFaceTest, HarfBuzzGetNominalGlyph_TestSystemFallbackEmojiVs) {
  UChar32 character = uchar::kShakingFaceEmoji;

  hb_codepoint_t glyph_from_font_with_vs15 =
      GetGlyphForEmojiVsFromFontWithVs15(character, uchar::kVariationSelector15,
                                         VariationSelectorMode::kUseSpecified);
  EXPECT_TRUE(glyph_from_font_with_vs15);
  EXPECT_NE(glyph_from_font_with_vs15, kUnmatchedVsGlyphId);

  hb_codepoint_t glyph_from_font_with_vs16 =
      GetGlyphForEmojiVsFromFontWithVs16(character, uchar::kVariationSelector16,
                                         VariationSelectorMode::kUseSpecified);
  EXPECT_TRUE(glyph_from_font_with_vs16);
  EXPECT_NE(glyph_from_font_with_vs16, kUnmatchedVsGlyphId);
}
#endif

#if BUILDFLAG(ENABLE_HARFRUST)
TEST(HarfBuzzFaceRuntimeSwitchTest, RecreatesFaceWhenTogglingHarfRustShaping) {
  ScopedHarfRustShapingForTest scoped_off(false);
  Font* font = test::CreateAhemFont(12);
  const FontPlatformData& platform_data = font->PrimaryFont()->PlatformData();

  HarfBuzzFace* hb_face = platform_data.GetHarfBuzzFace();
  ASSERT_TRUE(hb_face);
  EXPECT_FALSE(hb_face->IsHarfRust());
  EXPECT_EQ(1000u, hb_face->UnitsPerEmFromHeadTable());

  {
    ScopedHarfRustShapingForTest scoped_on(true);
    HarfBuzzFace* hr_face = platform_data.GetHarfBuzzFace();
    ASSERT_TRUE(hr_face);
    EXPECT_TRUE(hr_face->IsHarfRust());
    EXPECT_NE(hb_face, hr_face);
    EXPECT_EQ(1000u, hr_face->UnitsPerEmFromHeadTable());
  }

  HarfBuzzFace* hb_face_again = platform_data.GetHarfBuzzFace();
  ASSERT_TRUE(hb_face_again);
  EXPECT_FALSE(hb_face_again->IsHarfRust());
  EXPECT_EQ(1000u, hb_face_again->UnitsPerEmFromHeadTable());
}
#endif

}  // namespace blink
