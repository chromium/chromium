// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/fonts/shaping/harfbuzz_shaper.h"

#include <unicode/uscript.h>

#include <array>

#include "base/check.h"
#include "base/containers/span.h"
#include "base/test/bind.h"
#include "build/build_config.h"
#include "build/buildflag.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/platform/fonts/buildflags.h"
#include "third_party/blink/renderer/platform/fonts/custom_font_data.h"
#include "third_party/blink/renderer/platform/fonts/font.h"
#include "third_party/blink/renderer/platform/fonts/font_cache.h"
#include "third_party/blink/renderer/platform/fonts/font_custom_platform_data.h"
#include "third_party/blink/renderer/platform/fonts/font_fallback_priority.h"
#include "third_party/blink/renderer/platform/fonts/font_selector.h"
#include "third_party/blink/renderer/platform/fonts/font_test_utilities.h"
#include "third_party/blink/renderer/platform/fonts/font_variant_emoji.h"
#include "third_party/blink/renderer/platform/fonts/opentype/font_settings.h"
#include "third_party/blink/renderer/platform/fonts/resolved_font_features.h"
#include "third_party/blink/renderer/platform/fonts/shaping/font_features.h"
#include "third_party/blink/renderer/platform/fonts/shaping/shape_result_run.h"
#include "third_party/blink/renderer/platform/fonts/shaping/shape_result_spacing.h"
#include "third_party/blink/renderer/platform/fonts/shaping/shape_result_test_info.h"
#include "third_party/blink/renderer/platform/fonts/shaping/shape_result_view.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_map.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/testing/font_test_base.h"
#include "third_party/blink/renderer/platform/testing/font_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/text/text_break_iterator.h"
#include "third_party/blink/renderer/platform/text/text_run.h"
#include "third_party/blink/renderer/platform/web_test_support.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/android_info.h"
#include "base/test/scoped_feature_list.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/renderer/platform/fonts/opentype/color_table_lookup.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "base/mac/mac_util.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "base/win/windows_version.h"
#endif

using testing::ElementsAre;
using testing::IsEmpty;

namespace blink {

namespace {

const ShapeResultTestInfo* TestInfo(const ShapeResult* result) {
  return static_cast<const ShapeResultTestInfo*>(result);
}

// Test helper to compare all RunInfo with the expected array.
struct ShapeResultRunData {
  wtf_size_t start_index;
  wtf_size_t num_characters;
  wtf_size_t num_glyphs;
  hb_script_t script;

  static Vector<ShapeResultRunData> Get(const ShapeResult* result) {
    const ShapeResultTestInfo* test_info = TestInfo(result);
    const wtf_size_t num_runs = test_info->NumberOfRunsForTesting();
    Vector<ShapeResultRunData> runs(num_runs);
    for (wtf_size_t i = 0; i < num_runs; ++i) {
      ShapeResultRunData& run = runs[i];
      test_info->RunInfoForTesting(i, run.start_index, run.num_characters,
                                   run.num_glyphs, run.script);
    }
    return runs;
  }
};

bool operator==(const ShapeResultRunData& x, const ShapeResultRunData& y) {
  return x.start_index == y.start_index &&
         x.num_characters == y.num_characters && x.num_glyphs == y.num_glyphs &&
         x.script == y.script;
}

void operator<<(std::ostream& output, const ShapeResultRunData& x) {
  output << "{ start_index=" << x.start_index
         << ", num_characters=" << x.num_characters
         << ", num_glyphs=" << x.num_glyphs << ", script=" << x.script << " }";
}

// Create a string of the specified length, filled with |ch|.
String CreateStringOf(UChar ch, wtf_size_t length) {
  base::span<UChar> data;
  String string = String::CreateUninitialized(length, data);
  string.Fill(ch);
  return string;
}

}  // namespace

class HarfBuzzShaperTest : public FontTestBase {
 protected:
  void SetUp() override {
    FontTestBase::SetUp();
    font_description.SetComputedSize(12.0);
  }

  void TearDown() override {}

  void SelectDevanagariFont() {
    // Mac
    scoped_refptr<SharedFontFamily> itf = SharedFontFamily::Create(
        AtomicString("ITF Devanagari"), FontFamily::Type::kFamilyName);
    // Linux
    scoped_refptr<SharedFontFamily> lohit =
        SharedFontFamily::Create(AtomicString("Lohit Devanagari"),
                                 FontFamily::Type::kFamilyName, std::move(itf));
    // Windows 7
    scoped_refptr<SharedFontFamily> mangal = SharedFontFamily::Create(
        AtomicString("Mangal"), FontFamily::Type::kFamilyName,
        std::move(lohit));
    // Windows 10
    font_description.SetFamily(FontFamily(AtomicString("Nirmala UI"),
                                          FontFamily::Type::kFamilyName,
                                          std::move(mangal)));
  }

  Font* CreateAhem(float size) {
    FontDescription::VariantLigatures ligatures;
    return blink::test::CreateTestFont(
        AtomicString("Ahem"), blink::test::PlatformTestDataPath("Ahem.woff"),
        size, &ligatures);
  }

  Font* CreateNotoColorEmoji(
      FontVariantEmoji variant_emoji = FontVariantEmoji::kNormal) {
    return blink::test::CreateTestFont(
        AtomicString("NotoColorEmoji"),
        blink::test::BlinkWebTestsDir() +
            "/third_party/NotoColorEmoji/NotoColorEmoji.ttf",
        12, nullptr, variant_emoji);
  }

  Font* CreateNotoEmoji(
      FontVariantEmoji variant_emoji = FontVariantEmoji::kNormal) {
    return blink::test::CreateTestFont(
        AtomicString("NotoEmoji"),
        blink::test::BlinkWebTestsDir() +
            "/third_party/NotoEmoji/NotoEmoji-Regular.subset.ttf",
        12, nullptr, variant_emoji);
  }

  // Hardcoded font names created with `CreateNotoEmoji` and
  // `CreateNotoColorEmoji`.
  const char* kNotoEmojiFontName = "Noto Emoji";
  const char* kNotoColorEmojiFontName = "Noto Color Emoji";

#if BUILDFLAG(IS_MAC)
  const char* kSystemColorEmojiFont = "Apple Color Emoji";
#elif BUILDFLAG(IS_ANDROID)
  const char* kSystemColorEmojiFont = "Noto Color Emoji";
#elif BUILDFLAG(IS_WIN)
  const char* kSystemColorEmojiFont = "Segoe UI Emoji";
#endif

#if BUILDFLAG(IS_MAC)
  const char* kSystemMonoEmojiFont = "Apple Symbols";
  const char* kSystemMonoTextDefaultEmojiFont = "Hiragino Mincho ProN";
#elif BUILDFLAG(IS_ANDROID)
  const char* kSystemMonoEmojiFont = "Noto Sans Symbols";
#elif BUILDFLAG(IS_WIN)
  const char* kSystemMonoEmojiFont = "Segoe UI Symbol";
#endif

  String GetShapedFontFamilyNameForEmojiVs(Font& font, String text) {
    DCHECK(text.length() == 1 ||
           (text.length() == 2 &&
            (text.ends_with(u"\ufe0e") || text.ends_with(u"\ufe0f"))));
    HeapVector<ShapeResult::RunFontData> run_font_data;
    HarfBuzzShaper shaper(text);
    const ShapeResult* result = shaper.Shape(&font, TextDirection::kLtr);
    result->GetRunFontData(&run_font_data);
    EXPECT_EQ(run_font_data.size(), 1u);
    return run_font_data[0].font_data_->PlatformData().FontFamilyName();
  }

  const ShapeResult* SplitRun(ShapeResult* shape_result, wtf_size_t offset) {
    wtf_size_t length = shape_result->NumCharacters();
    const ShapeResult* run2 = shape_result->SubRange(offset, length);
    shape_result = shape_result->SubRange(0, offset);
    run2->CopyRange(offset, length, shape_result);
    return shape_result;
  }

  const ShapeResult* CreateMissingRunResult(TextDirection direction) {
    ShapeResult* result = MakeGarbageCollected<ShapeResult>(2, 8, direction);
    result->InsertRunForTesting(2, 1, direction, {0});
    result->InsertRunForTesting(3, 3, direction, {0, 1});
    // The character index 6 and 7 is missing.
    result->InsertRunForTesting(8, 2, direction, {0});
    return result;
  }

  FontDescription font_description;
  wtf_size_t start_index_ = 0;
  wtf_size_t num_characters_ = 0;
  wtf_size_t num_glyphs_ = 0;
  hb_script_t script_ = HB_SCRIPT_INVALID;
};

class ScopedSubpixelOverride {
 public:
  explicit ScopedSubpixelOverride(bool b) {
    prev_subpixel_allowed_ =
        WebTestSupport::IsTextSubpixelPositioningAllowedForTest();
    prev_antialias_ = WebTestSupport::IsFontAntialiasingEnabledForTest();
    prev_fd_subpixel_ = FontDescription::SubpixelPositioning();

    if (b) {
      // Allow subpixel positioning.
      WebTestSupport::SetTextSubpixelPositioningAllowedForTest(true);

      // Now, enable subpixel positioning in platform-specific ways.

      // Mac always enables subpixel positioning.

      // On Windows, subpixel positioning also requires antialiasing.
      WebTestSupport::SetFontAntialiasingEnabledForTest(true);

      // On platforms other than Windows and Mac this needs to be set as
      // well.
      FontDescription::SetSubpixelPositioning(true);
    } else {
      // Explicitly disallow all subpixel positioning.
      WebTestSupport::SetTextSubpixelPositioningAllowedForTest(false);
    }
  }
  ~ScopedSubpixelOverride() {
    FontDescription::SetSubpixelPositioning(prev_fd_subpixel_);
    WebTestSupport::SetFontAntialiasingEnabledForTest(prev_antialias_);
    WebTestSupport::SetTextSubpixelPositioningAllowedForTest(
        prev_subpixel_allowed_);

    // Fonts cached with a different subpixel positioning state are not
    // automatically invalidated and need to be cleared between test
    // runs.
    FontCache::Get().Invalidate();
  }

 private:
  bool prev_subpixel_allowed_;
  bool prev_antialias_;
  bool prev_fd_subpixel_;
  // Web test mode (which is enabled by default for unit tests) is required
  // for all WebTestSupport settings to have effects.
  ScopedWebTestMode web_test_mode_{true};
};

class ShapeParameterTest : public HarfBuzzShaperTest,
                           public testing::WithParamInterface<TextDirection> {
 protected:
  const ShapeResult* ShapeWithParameter(HarfBuzzShaper* shaper) {
    Font* font = MakeGarbageCollected<Font>(font_description);
    TextDirection direction = GetParam();
    return shaper->Shape(font, direction);
  }
};

INSTANTIATE_TEST_SUITE_P(HarfBuzzShaperTest,
                         ShapeParameterTest,
                         testing::Values(TextDirection::kLtr,
                                         TextDirection::kRtl));

TEST_F(HarfBuzzShaperTest, ResolveCandidateRunsLatin) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  String latin_common = To16Bit("ABC DEF.");
  HarfBuzzShaper shaper(latin_common);
  const ShapeResult* result = shaper.Shape(font, TextDirection::kLtr);

  EXPECT_EQ(1u, TestInfo(result)->NumberOfRunsForTesting());
  ASSERT_TRUE(TestInfo(result)->RunInfoForTesting(0, start_index_, num_glyphs_,
                                                  script_));
  EXPECT_EQ(0u, start_index_);
  EXPECT_EQ(8u, num_glyphs_);
  EXPECT_EQ(HB_SCRIPT_LATIN, script_);
}

TEST_F(HarfBuzzShaperTest, ResolveCandidateRunsLeadingCommon) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  String leading_common = To16Bit("... test");
  HarfBuzzShaper shaper(leading_common);
  const ShapeResult* result = shaper.Shape(font, TextDirection::kLtr);

  EXPECT_EQ(1u, TestInfo(result)->NumberOfRunsForTesting());
  ASSERT_TRUE(TestInfo(result)->RunInfoForTesting(0, start_index_, num_glyphs_,
                                                  script_));
  EXPECT_EQ(0u, start_index_);
  EXPECT_EQ(8u, num_glyphs_);
  EXPECT_EQ(HB_SCRIPT_LATIN, script_);
}

TEST_F(HarfBuzzShaperTest, ResolveCandidateRunsUnicodeVariants) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  struct {
    const char* name;
    UChar string[4];
    wtf_size_t length;
    hb_script_t script;
  } testlist[] = {
      {"Standard Variants text style", {0x30, 0xFE0E}, 2, HB_SCRIPT_COMMON},
      {"Standard Variants emoji style", {0x203C, 0xFE0F}, 2, HB_SCRIPT_COMMON},
      {"Standard Variants of Ideograph", {0x4FAE, 0xFE00}, 2, HB_SCRIPT_HAN},
      {"Ideographic Variants", {0x3402, 0xDB40, 0xDD00}, 3, HB_SCRIPT_HAN},
      {"Not-defined Variants", {0x41, 0xDB40, 0xDDEF}, 3, HB_SCRIPT_LATIN},
  };
  for (auto& test : testlist) {
    HarfBuzzShaper shaper(test.string);
    const ShapeResult* result = shaper.Shape(font, TextDirection::kLtr);

    EXPECT_EQ(1u, TestInfo(result)->NumberOfRunsForTesting()) << test.name;
    ASSERT_TRUE(TestInfo(result)->RunInfoForTesting(0, start_index_,
                                                    num_glyphs_, script_))
        << test.name;
    EXPECT_EQ(0u, start_index_) << test.name;
    if (num_glyphs_ == 2) {
      // If the specified VS is not in the font, it's mapped to .notdef.
      // then hb_ot_hide_default_ignorables() swaps it to a space with
      // zero-advance.
      // http://lists.freedesktop.org/archives/harfbuzz/2015-May/004888.html
      EXPECT_EQ(TestInfo(result)->FontDataForTesting(0)->SpaceGlyph(),
                TestInfo(result)->GlyphForTesting(0, 1))
          << test.name;
      EXPECT_EQ(0.f, TestInfo(result)->AdvanceForTesting(0, 1)) << test.name;
    } else {
      EXPECT_EQ(1u, num_glyphs_) << test.name;
    }
    EXPECT_EQ(test.script, script_) << test.name;
  }
}

TEST_F(HarfBuzzShaperTest, ResolveCandidateRunsDevanagariCommon) {
  SelectDevanagariFont();
  Font* font = MakeGarbageCollected<Font>(font_description);

  UChar devanagari_common_string[] = {0x915, 0x94d, 0x930, 0x28, 0x20, 0x29};
  String devanagari_common_latin{base::span(devanagari_common_string)};
  HarfBuzzShaper shaper(devanagari_common_latin);
  const ShapeResult* result = shaper.Shape(font, TextDirection::kLtr);

  // Depending on font coverage we cannot assume that all text is in one
  // run, the parenthesis U+0029 may be in a separate font.
  EXPECT_GT(TestInfo(result)->NumberOfRunsForTesting(), 0u);
  EXPECT_LE(TestInfo(result)->NumberOfRunsForTesting(), 2u);

  // Common part of the run must be resolved as Devanagari.
  for (wtf_size_t i = 0; i < TestInfo(result)->NumberOfRunsForTesting(); ++i) {
    ASSERT_TRUE(TestInfo(result)->RunInfoForTesting(i, start_index_,
                                                    num_glyphs_, script_));
    EXPECT_EQ(HB_SCRIPT_DEVANAGARI, script_);
  }
}

TEST_F(HarfBuzzShaperTest, ResolveCandidateRunsDevanagariCommonLatinCommon) {
  SelectDevanagariFont();
  Font* font = MakeGarbageCollected<Font>(font_description);

  UChar devanagari_common_latin_string[] = {0x915, 0x94d, 0x930, 0x20,
                                            0x61,  0x62,  0x2E};
  HarfBuzzShaper shaper{String(base::span(devanagari_common_latin_string))};
  const ShapeResult* result = shaper.Shape(font, TextDirection::kLtr);

  // Ensure that there are only two scripts, Devanagari first, then Latin.
  EXPECT_GT(TestInfo(result)->NumberOfRunsForTesting(), 0u);
  EXPECT_LE(TestInfo(result)->NumberOfRunsForTesting(), 3u);

  bool finished_devanagari = false;
  for (wtf_size_t i = 0; i < TestInfo(result)->NumberOfRunsForTesting(); ++i) {
    ASSERT_TRUE(TestInfo(result)->RunInfoForTesting(i, start_index_,
                                                    num_glyphs_, script_));
    finished_devanagari = finished_devanagari | (script_ == HB_SCRIPT_LATIN);
    EXPECT_EQ(script_,
              finished_devanagari ? HB_SCRIPT_LATIN : HB_SCRIPT_DEVANAGARI);
  }
}

TEST_F(HarfBuzzShaperTest, ResolveCandidateRunsArabicThaiHanLatin) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  UChar mixed_string[] = {0x628, 0x64A, 0x629, 0xE20, 0x65E5, 0x62};
  HarfBuzzShaper shaper{String(base::span(mixed_string))};
  const ShapeResult* result = shaper.Shape(font, TextDirection::kLtr);

  EXPECT_EQ(4u, TestInfo(result)->NumberOfRunsForTesting());
  ASSERT_TRUE(TestInfo(result)->RunInfoForTesting(0, start_index_, num_glyphs_,
                                                  script_));
  EXPECT_EQ(0u, start_index_);
  EXPECT_EQ(3u, num_glyphs_);
  EXPECT_EQ(HB_SCRIPT_ARABIC, script_);

  ASSERT_TRUE(TestInfo(result)->RunInfoForTesting(1, start_index_, num_glyphs_,
                                                  script_));
  EXPECT_EQ(3u, start_index_);
  EXPECT_EQ(1u, num_glyphs_);
  EXPECT_EQ(HB_SCRIPT_THAI, script_);

  ASSERT_TRUE(TestInfo(result)->RunInfoForTesting(2, start_index_, num_glyphs_,
                                                  script_));
  EXPECT_EQ(4u, start_index_);
  EXPECT_EQ(1u, num_glyphs_);
  EXPECT_EQ(HB_SCRIPT_HAN, script_);

  ASSERT_TRUE(TestInfo(result)->RunInfoForTesting(3, start_index_, num_glyphs_,
                                                  script_));
  EXPECT_EQ(5u, start_index_);
  EXPECT_EQ(1u, num_glyphs_);
  EXPECT_EQ(HB_SCRIPT_LATIN, script_);
}

TEST_F(HarfBuzzShaperTest, ResolveCandidateRunsArabicThaiHanLatinTwice) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  UChar mixed_string[] = {0x628, 0x64A, 0x629, 0xE20, 0x65E5, 0x62};
  HarfBuzzShaper shaper{String(base::span(mixed_string))};
  const ShapeResult* result = shaper.Shape(font, TextDirection::kLtr);
  EXPECT_EQ(4u, TestInfo(result)->NumberOfRunsForTesting());

  // Shape again on the same shape object and check the number of runs.
  // Should be equal if no state was retained between shape calls.
  const ShapeResult* result2 = shaper.Shape(font, TextDirection::kLtr);
  EXPECT_EQ(4u, TestInfo(result2)->NumberOfRunsForTesting());
}

TEST_F(HarfBuzzShaperTest, ResolveCandidateRunsArabic) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  UChar arabic_string[] = {0x628, 0x64A, 0x629};
  HarfBuzzShaper shaper{String(base::span(arabic_string))};
  const ShapeResult* result = shaper.Shape(font, TextDirection::kRtl);

  EXPECT_EQ(1u, TestInfo(result)->NumberOfRunsForTesting());
  ASSERT_TRUE(TestInfo(result)->RunInfoForTesting(0, start_index_, num_glyphs_,
                                                  script_));
  EXPECT_EQ(0u, start_index_);
  EXPECT_EQ(3u, num_glyphs_);
  EXPECT_EQ(HB_SCRIPT_ARABIC, script_);
}

// This is a simplified test and doesn't accuratly reflect how the shape range
// is to be used. If you instead of the string you imagine the following HTML:
// <div>Hello <span>World</span>!</div>
// It better reflects the intended use where the range given to each shape call
// corresponds to the text content of a TextNode.
TEST_F(HarfBuzzShaperTest, ShapeLatinSegment) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  String string(base::span_from_cstring("Hello World!"));
  TextDirection direction = TextDirection::kLtr;

  HarfBuzzShaper shaper(string);
  const ShapeResult* combined = shaper.Shape(font, direction);
  const ShapeResult* first = shaper.Shape(font, direction, 0, 6);
  const ShapeResult* second = shaper.Shape(font, direction, 6, 11);
  const ShapeResult* third = shaper.Shape(font, direction, 11, 12);

  ASSERT_TRUE(TestInfo(first)->RunInfoForTesting(
      0, start_index_, num_characters_, num_glyphs_, script_));
  EXPECT_EQ(0u, start_index_);
  EXPECT_EQ(6u, num_characters_);
  ASSERT_TRUE(TestInfo(second)->RunInfoForTesting(
      0, start_index_, num_characters_, num_glyphs_, script_));
  EXPECT_EQ(6u, start_index_);
  EXPECT_EQ(5u, num_characters_);
  ASSERT_TRUE(TestInfo(third)->RunInfoForTesting(
      0, start_index_, num_characters_, num_glyphs_, script_));
  EXPECT_EQ(11u, start_index_);
  EXPECT_EQ(1u, num_characters_);

  HarfBuzzShaper shaper2(string.substr(0, 6));
  const ShapeResult* first_reference = shaper2.Shape(font, direction);

  HarfBuzzShaper shaper3(string.substr(6, 5));
  const ShapeResult* second_reference = shaper3.Shape(font, direction);

  HarfBuzzShaper shaper4(string.substr(11, 1));
  const ShapeResult* third_reference = shaper4.Shape(font, direction);

  // Width of each segment should be the same when shaped using start and end
  // offset as it is when shaping the three segments using separate shaper
  // instances.
  // A full pixel is needed for tolerance to account for kerning on some
  // platforms.
  ASSERT_NEAR(first_reference->Width(), first->Width(), 1);
  ASSERT_NEAR(second_reference->Width(), second->Width(), 1);
  ASSERT_NEAR(third_reference->Width(), third->Width(), 1);

  // Width of shape results for the entire string should match the combined
  // shape results from the three segments.
  float total_width = first->Width() + second->Width() + third->Width();
  ASSERT_NEAR(combined->Width(), total_width, 1);
}

// Represents the case where a part of a cluster has a different color.
// <div>0x647<span style="color: red;">0x64A</span></
// Cannot be enabled on Apple yet, compare
// https:// https://github.com/harfbuzz/harfbuzz/issues/1415
#if BUILDFLAG(IS_APPLE)
#define MAYBE_ShapeArabicWithContext DISABLED_ShapeArabicWithContext
#else
#define MAYBE_ShapeArabicWithContext ShapeArabicWithContext
#endif
TEST_F(HarfBuzzShaperTest, MAYBE_ShapeArabicWithContext) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  UChar arabic_string[] = {0x647, 0x64A};
  HarfBuzzShaper shaper{String(base::span(arabic_string))};

  const ShapeResult* combined = shaper.Shape(font, TextDirection::kRtl);

  const ShapeResult* first = shaper.Shape(font, TextDirection::kRtl, 0, 1);
  const ShapeResult* second = shaper.Shape(font, TextDirection::kRtl, 1, 2);

  // Combined width should be the same when shaping the two characters
  // separately as when shaping them combined.
  ASSERT_NEAR(combined->Width(), first->Width() + second->Width(), 0.1);
}

TEST_F(HarfBuzzShaperTest, ShapeTabulationCharacters) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  const wtf_size_t length = HarfBuzzRunGlyphData::kMaxCharacters * 2 + 1;
  const ShapeResult* result = ShapeResult::CreateForTabulationCharacters(
      font, TextDirection::kLtr, TabSize(8), 0.f, 0, length);
  EXPECT_EQ(result->NumCharacters(), length);
  EXPECT_EQ(result->NumGlyphs(), length);
}

TEST_F(HarfBuzzShaperTest, ShapeVerticalUpright) {
  font_description.SetOrientation(FontOrientation::kVerticalUpright);
  Font* font = MakeGarbageCollected<Font>(font_description);

  // This string should create 2 runs, ideographic and Latin, both in upright.
  String string(u"\u65E5\u65E5\u65E5lllll");
  TextDirection direction = TextDirection::kLtr;
  HarfBuzzShaper shaper(string);
  const ShapeResult* result = shaper.Shape(font, direction);

  // Shape each run and merge them using CopyRange. Width() should match.
  const ShapeResult* result1 = shaper.Shape(font, direction, 0, 3);
  const ShapeResult* result2 =
      shaper.Shape(font, direction, 3, string.length());

  ShapeResult* composite_result =
      MakeGarbageCollected<ShapeResult>(0, 0, direction);
  result1->CopyRange(0, 3, composite_result);
  result2->CopyRange(3, string.length(), composite_result);

  EXPECT_EQ(result->Width(), composite_result->Width());
}

TEST_F(HarfBuzzShaperTest, ShapeVerticalUprightIdeograph) {
  font_description.SetOrientation(FontOrientation::kVerticalUpright);
  Font* font = MakeGarbageCollected<Font>(font_description);

  // This string should create one ideograph run.
  String string(u"\u65E5\u65E6\u65E0\u65D3\u65D0");
  TextDirection direction = TextDirection::kLtr;
  HarfBuzzShaper shaper(string);
  const ShapeResult* result = shaper.Shape(font, direction);

  // Shape each run and merge them using CopyRange. Width() should match.
  const ShapeResult* result1 = shaper.Shape(font, direction, 0, 3);
  const ShapeResult* result2 =
      shaper.Shape(font, direction, 3, string.length());

  ShapeResult* composite_result =
      MakeGarbageCollected<ShapeResult>(0, 0, direction);
  result1->CopyRange(0, 3, composite_result);
  result2->CopyRange(3, string.length(), composite_result);

  // Rounding of x and width may be off by ~0.1 on Mac.
  float tolerance = 0.1f;
  EXPECT_NEAR(result->Width(), composite_result->Width(), tolerance);
}

TEST_F(HarfBuzzShaperTest, RangeShapeSmallCaps) {
  // Test passes if no assertion is hit of the ones below, but also the newly
  // introduced one in HarfBuzzShaper::ShapeSegment: DCHECK_GT(shape_end,
  // shape_start) is not hit.
  font_description.SetVariantCaps(FontDescription::kSmallCaps);
  font_description.SetComputedSize(12.0);
  Font* font = MakeGarbageCollected<Font>(font_description);

  // Shaping index 2 to 3 means that case splitting for small caps splits before
  // character index 2 since the initial 'a' needs to be uppercased, but the
  // space character does not need to be uppercased. This triggered
  // crbug.com/817271.
  String string(u"a aa");
  HarfBuzzShaper shaper(string);
  const ShapeResult* result = shaper.Shape(font, TextDirection::kLtr, 2, 3);
  EXPECT_EQ(1u, result->NumCharacters());

  string = u"aa a";
  HarfBuzzShaper shaper_two(string);
  result = shaper_two.Shape(font, TextDirection::kLtr, 3, 4);
  EXPECT_EQ(1u, result->NumCharacters());

  string = u"a aa";
  HarfBuzzShaper shaper_three(string);
  result = shaper_three.Shape(font, TextDirection::kLtr, 1, 2);
  EXPECT_EQ(1u, result->NumCharacters());

  string = u"aa aa aa aa aa aa aa aa aa aa";
  HarfBuzzShaper shaper_four(string);
  result = shaper_four.Shape(font, TextDirection::kLtr, 21, 23);
  EXPECT_EQ(2u, result->NumCharacters());

  string = u"aa aa aa aa aa aa aa aa aa aa";
  HarfBuzzShaper shaper_five(string);
  result = shaper_five.Shape(font, TextDirection::kLtr, 27, 29);
  EXPECT_EQ(2u, result->NumCharacters());
}

TEST_F(HarfBuzzShaperTest, ShapeVerticalMixed) {
  font_description.SetOrientation(FontOrientation::kVerticalMixed);
  Font* font = MakeGarbageCollected<Font>(font_description);

  // This string should create 2 runs, ideographic in upright and Latin in
  // rotated horizontal.
  String string(u"\u65E5\u65E5\u65E5lllll");
  TextDirection direction = TextDirection::kLtr;
  HarfBuzzShaper shaper(string);
  const ShapeResult* result = shaper.Shape(font, direction);

  // Shape each run and merge them using CopyRange. Width() should match.
  const ShapeResult* result1 = shaper.Shape(font, direction, 0, 3);
  const ShapeResult* result2 =
      shaper.Shape(font, direction, 3, string.length());

  ShapeResult* composite_result =
      MakeGarbageCollected<ShapeResult>(0, 0, direction);
  result1->CopyRange(0, 3, composite_result);
  result2->CopyRange(3, string.length(), composite_result);

  EXPECT_EQ(result->Width(), composite_result->Width());
}

class ShapeStringTest : public HarfBuzzShaperTest,
                        public testing::WithParamInterface<const char16_t*> {};

INSTANTIATE_TEST_SUITE_P(HarfBuzzShaperTest,
                         ShapeStringTest,
                         testing::Values(
                             // U+FFF0 is not assigned as of Unicode 10.0.
                             u"\uFFF0",
                             u"\uFFF0Hello",
                             // U+00AD SOFT HYPHEN often does not have glyphs.
                             u"\u00AD"));

TEST_P(ShapeStringTest, MissingGlyph) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  String string(GetParam());
  HarfBuzzShaper shaper(string);
  const ShapeResult* result = shaper.Shape(font, TextDirection::kLtr);
  EXPECT_EQ(0u, result->StartIndex());
  EXPECT_EQ(string.length(), result->EndIndex());
}

// Test splitting runs by kMaxCharacterIndex using a simple string that has code
// point:glyph:cluster are all 1:1.
TEST_P(ShapeParameterTest, MaxGlyphsSimple) {
  const wtf_size_t length = HarfBuzzRunGlyphData::kMaxCharacters + 1;
  String string = CreateStringOf('X', length);
  HarfBuzzShaper shaper(string);
  const ShapeResult* result = ShapeWithParameter(&shaper);
  EXPECT_EQ(length, result->NumCharacters());
  EXPECT_EQ(length, result->NumGlyphs());
  Vector<ShapeResultRunData> runs = ShapeResultRunData::Get(result);
  EXPECT_THAT(
      runs,
      IsLtr(GetParam())
          ? testing::ElementsAre(
                ShapeResultRunData{0, length - 1, length - 1, HB_SCRIPT_LATIN},
                ShapeResultRunData{length - 1, 1, 1, HB_SCRIPT_LATIN})
          : testing::ElementsAre(
                ShapeResultRunData{1, length - 1, length - 1, HB_SCRIPT_LATIN},
                ShapeResultRunData{0, 1, 1, HB_SCRIPT_LATIN}));
}

// 'X' + U+0300 COMBINING GRAVE ACCENT is a cluster, but most fonts do not have
// a pre-composed glyph for it, so code points and glyphs are 1:1. Because the
// length is "+1" and the last character is combining, this string does not hit
// kMaxCharacterIndex but hits kMaxCharacters.
TEST_P(ShapeParameterTest, MaxGlyphsClusterLatin) {
  const wtf_size_t length = HarfBuzzRunGlyphData::kMaxCharacters + 1;
  String string = CreateStringOf('X', length);
  string.replace(1, 1, u"\u0300");  // U+0300 COMBINING GRAVE ACCENT
  string.replace(length - 2, 2, u"Z\u0300");
  HarfBuzzShaper shaper(string);
  const ShapeResult* result = ShapeWithParameter(&shaper);
  EXPECT_EQ(length, result->NumCharacters());
  EXPECT_EQ(length, result->NumGlyphs());
  Vector<ShapeResultRunData> runs = ShapeResultRunData::Get(result);
  EXPECT_THAT(
      runs,
      IsLtr(GetParam())
          ? testing::ElementsAre(
                ShapeResultRunData{0, length - 2, length - 2, HB_SCRIPT_LATIN},
                ShapeResultRunData{length - 2, 2u, 2u, HB_SCRIPT_LATIN})
          : testing::ElementsAre(
                ShapeResultRunData{2, length - 2, length - 2, HB_SCRIPT_LATIN},
                ShapeResultRunData{0, 2, 2, HB_SCRIPT_LATIN}));
}

// Same as MaxGlyphsClusterLatin, but by making the length "+2", this string
// hits kMaxCharacterIndex.
TEST_P(ShapeParameterTest, MaxGlyphsClusterLatin2) {
  const wtf_size_t length = HarfBuzzRunGlyphData::kMaxCharacters + 2;
  String string = CreateStringOf('X', length);
  string.replace(1, 1, u"\u0300");  // U+0300 COMBINING GRAVE ACCENT
  string.replace(length - 2, 2, u"Z\u0300");
  HarfBuzzShaper shaper(string);
  const ShapeResult* result = ShapeWithParameter(&shaper);
  EXPECT_EQ(length, result->NumCharacters());
  EXPECT_EQ(length, result->NumGlyphs());
  Vector<ShapeResultRunData> runs = ShapeResultRunData::Get(result);
  EXPECT_THAT(
      runs,
      IsLtr(GetParam())
          ? testing::ElementsAre(
                ShapeResultRunData{0, length - 2, length - 2, HB_SCRIPT_LATIN},
                ShapeResultRunData{length - 2, 2u, 2u, HB_SCRIPT_LATIN})
          : testing::ElementsAre(
                ShapeResultRunData{2, length - 2, length - 2, HB_SCRIPT_LATIN},
                ShapeResultRunData{0, 2u, 2u, HB_SCRIPT_LATIN}));
}

TEST_P(ShapeParameterTest, MaxGlyphsClusterDevanagari) {
  const wtf_size_t length = HarfBuzzRunGlyphData::kMaxCharacters + 1;
  String string = CreateStringOf(0x930, length);
  string.replace(0, 3, u"\u0930\u093F\u0902");
  string.replace(length - 3, 3, u"\u0930\u093F\u0902");
  HarfBuzzShaper shaper(string);
  const ShapeResult* result = ShapeWithParameter(&shaper);
  EXPECT_EQ(length, result->NumCharacters());
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_FUCHSIA)
  // Linux and Fuchsia use Lohit Devanagari. When using that font the shaper
  // returns 32767 glyphs instead of 32769.
  // TODO(crbug.com/933551): Add Noto Sans Devanagari to
  // //third_party/test_fonts and use it here.
  if (result->NumGlyphs() != length)
    return;
#endif
  EXPECT_EQ(length, result->NumGlyphs());
  Vector<ShapeResultRunData> runs = ShapeResultRunData::Get(result);
  EXPECT_THAT(
      runs,
      IsLtr(GetParam())
          ? testing::ElementsAre(
                ShapeResultRunData{0, length - 3, length - 3,
                                   HB_SCRIPT_DEVANAGARI},
                ShapeResultRunData{length - 3, 3u, 3u, HB_SCRIPT_DEVANAGARI})
          : testing::ElementsAre(
                ShapeResultRunData{3, length - 3, length - 3,
                                   HB_SCRIPT_DEVANAGARI},
                ShapeResultRunData{0, 3u, 3u, HB_SCRIPT_DEVANAGARI}));
}

TEST_P(ShapeParameterTest, ZeroWidthSpace) {
  UChar string[] = {uchar::kZeroWidthSpace,
                    uchar::kZeroWidthSpace,
                    0x0627,
                    0x0631,
                    0x062F,
                    0x0648,
                    uchar::kZeroWidthSpace,
                    uchar::kZeroWidthSpace};
  HarfBuzzShaper shaper{String(base::span(string))};
  const ShapeResult* result = ShapeWithParameter(&shaper);
  EXPECT_EQ(0u, result->StartIndex());
  EXPECT_EQ(std::size(string), result->EndIndex());
#if DCHECK_IS_ON()
  result->CheckConsistency();
#endif
}

TEST_F(HarfBuzzShaperTest, IdeographicSpace) {
  // Noto Sans Mongolian through version 3.002 has U+3001 but not U+3000.
  // Attempt to avoid this font by falling back to a Japanese font instead.
  font_description.SetLocale(LayoutLocale::Get(AtomicString("ja")));
  Font* font = MakeGarbageCollected<Font>(font_description);

  String string(
      u"\u3001"    // IDEOGRAPHIC COMMA
      u"\u3000");  // IDEOGRAPHIC SPACE
  HarfBuzzShaper shaper(string);
  const ShapeResult* result = shaper.Shape(font, TextDirection::kLtr);
  HeapVector<ShapeResult::RunFontData> run_font_data;
  result->GetRunFontData(&run_font_data);
  EXPECT_EQ(run_font_data.size(), 1u);
}

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_WIN)
TEST_F(HarfBuzzShaperTest, SystemEmojiVs15) {
  Font* mono_font = CreateNotoEmoji();
  Font* color_font = CreateNotoColorEmoji();

  String text_default(
      u"\u2603"
      u"\ufe0e");
  String emoji_default(
      u"\u2614"
      u"\ufe0e");
  for (String text : {text_default, emoji_default}) {
    EXPECT_EQ(GetShapedFontFamilyNameForEmojiVs(*mono_font, text),
              StringView(kNotoEmojiFontName))
        << text;
    const char* system_mono_font_name = kSystemMonoEmojiFont;
#if BUILDFLAG(IS_MAC)
    if (text == text_default) {
      system_mono_font_name = kSystemMonoTextDefaultEmojiFont;
    }
#endif
    EXPECT_EQ(GetShapedFontFamilyNameForEmojiVs(*color_font, text),
              StringView(system_mono_font_name))
        << text;
  }
}

TEST_F(HarfBuzzShaperTest, SystemEmojiVs16) {
  Font* mono_font = CreateNotoEmoji();
  Font* color_font = CreateNotoColorEmoji();

  String text_default(
      u"\u2603"
      u"\ufe0f");
  String emoji_default(
      u"\u2614"
      u"\ufe0f");
  for (String text : {text_default, emoji_default}) {
    EXPECT_EQ(GetShapedFontFamilyNameForEmojiVs(*mono_font, text),
              StringView(kSystemColorEmojiFont))
        << text;
    EXPECT_EQ(GetShapedFontFamilyNameForEmojiVs(*color_font, text),
              StringView(kNotoColorEmojiFontName))
        << text;
  }
}

const FontVariantEmoji kVariantEmojiValues[] = {FontVariantEmoji::kEmoji,
                                                FontVariantEmoji::kText,
                                                FontVariantEmoji::kUnicode};

class FontVariantEmojiTest
    : public HarfBuzzShaperTest,
      public testing::WithParamInterface<FontVariantEmoji> {};

INSTANTIATE_TEST_SUITE_P(HarfBuzzShaperTest,
                         FontVariantEmojiTest,
                         testing::ValuesIn(kVariantEmojiValues));

TEST_P(FontVariantEmojiTest, FontVariantEmojiSystemFallback) {

  const FontVariantEmoji variant_emoji = GetParam();

  String text_default(u"\u2603");
  String emoji_default(u"\u2614");

  Font* mono_font = CreateNotoEmoji(variant_emoji);
  Font* color_font = CreateNotoColorEmoji(variant_emoji);

  for (String text : {text_default, emoji_default}) {
    bool is_text_presentation =
        (variant_emoji == FontVariantEmoji::kText) ||
        (variant_emoji == FontVariantEmoji::kUnicode && text == text_default);
    bool is_emoji_presentation =
        (variant_emoji == FontVariantEmoji::kEmoji) ||
        (variant_emoji == FontVariantEmoji::kUnicode && text == emoji_default);

    const char* expected_name_for_mono_requested_font =
        is_text_presentation ? kNotoEmojiFontName : kSystemColorEmojiFont;
    const char* expected_name_for_color_requested_font =
        is_emoji_presentation ? kNotoColorEmojiFontName : kSystemMonoEmojiFont;

#if BUILDFLAG(IS_MAC)
    if (text == text_default && !is_emoji_presentation) {
      expected_name_for_color_requested_font = kSystemMonoTextDefaultEmojiFont;
    }
#endif

    EXPECT_EQ(GetShapedFontFamilyNameForEmojiVs(*mono_font, text),
              StringView(expected_name_for_mono_requested_font));
    EXPECT_EQ(GetShapedFontFamilyNameForEmojiVs(*color_font, text),
              StringView(expected_name_for_color_requested_font));
  }
}

TEST_F(HarfBuzzShaperTest, VsOverrideFontVariantEmoji) {
  String text(u"\u2603\u2614\ufe0e\u2603\ufe0f");
  Font* font = blink::test::CreateTestFont(
      AtomicString("Ahem"), blink::test::PlatformTestDataPath("Ahem.woff"), 12,
      nullptr, FontVariantEmoji::kEmoji);

  HeapVector<ShapeResult::RunFontData> run_font_data;
  HarfBuzzShaper shaper(text);
  const ShapeResult* result = shaper.Shape(font, TextDirection::kLtr);
  result->GetRunFontData(&run_font_data);
  EXPECT_EQ(run_font_data.size(), 3u);
  EXPECT_EQ(run_font_data[0].font_data_->PlatformData().FontFamilyName(),
            StringView(kSystemColorEmojiFont));
  EXPECT_EQ(run_font_data[1].font_data_->PlatformData().FontFamilyName(),
            StringView(kSystemMonoEmojiFont));
  EXPECT_EQ(run_font_data[2].font_data_->PlatformData().FontFamilyName(),
            StringView(kSystemColorEmojiFont));
}

TEST_F(HarfBuzzShaperTest, FontVariantEmojiTextSystemFallback) {
#if BUILDFLAG(IS_MAC)
  if (base::mac::MacOSVersion() < 13'00'00) {
    GTEST_SKIP();
  }
  const char* mono_font_name = "STIX Two Math";
#elif BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_WIN)
  const char* mono_font_name = kSystemMonoEmojiFont;
#endif
  String text(u"\u26CE");
  Font* color_font = CreateNotoColorEmoji(FontVariantEmoji::kText);
  EXPECT_EQ(GetShapedFontFamilyNameForEmojiVs(*color_font, text),
            StringView(mono_font_name));
}

#endif

TEST_F(HarfBuzzShaperTest, NegativeLetterSpacing) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  String string(u"Hello");
  HarfBuzzShaper shaper(string);
  ShapeResult* result = shaper.Shape(font, TextDirection::kLtr);
  float width = result->Width();

  ShapeResultSpacing spacing(string);
  FontDescription font_description;
  font_description.SetLetterSpacing(Length::Fixed(-5));
  spacing.SetSpacing(font_description);
  result->ApplySpacing(spacing);

  EXPECT_EQ(5 * 5, width - result->Width());
}

TEST_F(HarfBuzzShaperTest, NegativeLetterSpacingTo0) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  String string(u"00000");
  HarfBuzzShaper shaper(string);
  ShapeResult* result = shaper.Shape(font, TextDirection::kLtr);
  float char_width = result->Width() / string.length();

  ShapeResultSpacing spacing(string);
  FontDescription font_description;
  font_description.SetLetterSpacing(Length::Fixed(-char_width));
  spacing.SetSpacing(font_description);
  result->ApplySpacing(spacing);

  // EXPECT_EQ(0.0f, result->Width());
}

TEST_F(HarfBuzzShaperTest, NegativeLetterSpacingToNegative) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  String string(u"00000");
  HarfBuzzShaper shaper(string);
  ShapeResult* result = shaper.Shape(font, TextDirection::kLtr);
  float char_width = result->Width() / string.length();

  ShapeResultSpacing spacing(string);
  FontDescription font_description;
  font_description.SetLetterSpacing(Length::Fixed(-2 * char_width));
  spacing.SetSpacing(font_description);
  result->ApplySpacing(spacing);

  // CSS does not allow negative width, it should be clampled to 0.
  // EXPECT_EQ(0.0f, result->Width());
}

static struct GlyphDataRangeTestData {
  const char16_t* text;
  TextDirection direction;
  wtf_size_t run_index;
  wtf_size_t start_offset;
  wtf_size_t end_offset;
  wtf_size_t start_glyph;
  wtf_size_t end_glyph;
} glyph_data_range_test_data[] = {
    // Hebrew, taken from fast/text/selection/hebrew-selection.html
    // The two code points form a grapheme cluster, which produces two glyphs.
    // Character index array should be [0, 0].
    {u"\u05E9\u05B0", TextDirection::kRtl, 0, 0, 1, 0, 2},
    // ZWJ tests taken from fast/text/international/zerowidthjoiner.html
    // Character index array should be [6, 3, 3, 3, 0, 0, 0].
    {u"\u0639\u200D\u200D\u0639\u200D\u200D\u0639", TextDirection::kRtl, 0, 0,
     1, 4, 7},
    {u"\u0639\u200D\u200D\u0639\u200D\u200D\u0639", TextDirection::kRtl, 0, 2,
     5, 1, 4},
    {u"\u0639\u200D\u200D\u0639\u200D\u200D\u0639", TextDirection::kRtl, 0, 4,
     7, 0, 1},
};

std::ostream& operator<<(std::ostream& ostream,
                         const GlyphDataRangeTestData& data) {
  return ostream << data.text;
}

class GlyphDataRangeTest
    : public HarfBuzzShaperTest,
      public testing::WithParamInterface<GlyphDataRangeTestData> {};

INSTANTIATE_TEST_SUITE_P(HarfBuzzShaperTest,
                         GlyphDataRangeTest,
                         testing::ValuesIn(glyph_data_range_test_data));

TEST_P(GlyphDataRangeTest, Data) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  auto data = GetParam();
  String string(data.text);
  HarfBuzzShaper shaper(string);
  const ShapeResult* result = shaper.Shape(font, data.direction);

  const auto& run = TestInfo(result)->RunInfoForTesting(data.run_index);
  auto glyphs = run.FindGlyphDataRange(data.start_offset, data.end_offset);
  const GlyphDataRange::Reader reader(glyphs);
  ASSERT_EQ(glyphs.size(), reader.size());
  const auto& run_glyphs = run.glyph_data_.NonCompactGlyphs();
  const base::span<const HarfBuzzRunGlyphData> range_glyphs =
      glyphs.NonCompactGlyphs();
  wtf_size_t start_glyph =
      CheckedDistance(run_glyphs.data(), range_glyphs.data());
  EXPECT_EQ(data.start_glyph, start_glyph);
  const auto end_glyph = start_glyph + range_glyphs.size();
  EXPECT_EQ(data.end_glyph, end_glyph);
  for (wtf_size_t i = 0; i < reader.size(); ++i) {
    const HarfBuzzRunGlyphData glyph_data = reader[i];
    EXPECT_EQ(run.glyph_data_[start_glyph + i].glyph, glyph_data.glyph);
    EXPECT_EQ(run.glyph_data_[start_glyph + i].character_index,
              glyph_data.character_index);
  }
}

TEST_F(HarfBuzzShaperTest, FindGlyphDataRangeEmptyKeepsRun) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  // LTR: a character range past the last glyph exercises the forward path.
  {
    HarfBuzzShaper shaper(String("abc"));
    const ShapeResult* result = shaper.Shape(font, TextDirection::kLtr);
    const auto& run = TestInfo(result)->RunInfoForTesting(0);
    GlyphDataRange empty = run.FindGlyphDataRange(100, 101);
    EXPECT_EQ(empty.size(), 0u);
    EXPECT_EQ(empty.GetRun(), &run);
  }

  // RTL: the two code points form one cluster (both glyphs at character index
  // 0), so a range starting at character index 1 matches no glyph and exercises
  // the reverse path.
  {
    HarfBuzzShaper shaper(String(u"\u05E9\u05B0"));
    const ShapeResult* result = shaper.Shape(font, TextDirection::kRtl);
    const auto& run = TestInfo(result)->RunInfoForTesting(0);
    GlyphDataRange empty = run.FindGlyphDataRange(1, 2);
    EXPECT_EQ(empty.size(), 0u);
    EXPECT_EQ(empty.GetRun(), &run);
  }
}

static struct OffsetForPositionTestData {
  float position;
  wtf_size_t offset_ltr;
  wtf_size_t offset_rtl;
  wtf_size_t hit_test_ltr;
  wtf_size_t hit_test_rtl;
  wtf_size_t fit_ltr_ltr;
  wtf_size_t fit_ltr_rtl;
  wtf_size_t fit_rtl_ltr;
  wtf_size_t fit_rtl_rtl;
} offset_for_position_fixed_pitch_test_data[] = {
    // The left edge.
    {-1, 0, 5, 0, 5, 0, 0, 5, 5},
    {0, 0, 5, 0, 5, 0, 0, 5, 5},
    // Hit test should round to the nearest glyph at the middle of a glyph.
    {4, 0, 4, 0, 5, 0, 1, 5, 4},
    {6, 0, 4, 1, 4, 0, 1, 5, 4},
    // Glyph boundary between the 1st and the 2nd glyph.
    // Avoid testing "10.0" to avoid rounding differences on Windows.
    {9.9, 0, 4, 1, 4, 0, 1, 5, 4},
    {10.1, 1, 3, 1, 4, 1, 2, 4, 3},
    // Run boundary is at position 20. The 1st run has 2 characters.
    {14, 1, 3, 1, 4, 1, 2, 4, 3},
    {16, 1, 3, 2, 3, 1, 2, 4, 3},
    {20.1, 2, 2, 2, 3, 2, 3, 3, 2},
    {24, 2, 2, 2, 3, 2, 3, 3, 2},
    {26, 2, 2, 3, 2, 2, 3, 3, 2},
    // The end of the ShapeResult. The result has 5 characters.
    {44, 4, 0, 4, 1, 4, 5, 1, 0},
    {46, 4, 0, 5, 0, 4, 5, 1, 0},
    {50, 5, 0, 5, 0, 5, 5, 0, 0},
    // Beyond the right edge of the ShapeResult.
    {51, 5, 0, 5, 0, 5, 5, 0, 0},
};

std::ostream& operator<<(std::ostream& ostream,
                         const OffsetForPositionTestData& data) {
  return ostream << data.position;
}

class OffsetForPositionTest
    : public HarfBuzzShaperTest,
      public testing::WithParamInterface<OffsetForPositionTestData> {};

INSTANTIATE_TEST_SUITE_P(
    HarfBuzzShaperTest,
    OffsetForPositionTest,
    testing::ValuesIn(offset_for_position_fixed_pitch_test_data));

TEST_P(OffsetForPositionTest, Data) {
  auto data = GetParam();
  String string(u"01234");
  HarfBuzzShaper shaper(string);
  Font* ahem = CreateAhem(10);
  const ShapeResult* result =
      SplitRun(shaper.Shape(ahem, TextDirection::kLtr), 2);
  EXPECT_EQ(data.offset_ltr, result->OffsetForPosition(data.position));
  EXPECT_EQ(data.hit_test_ltr,
            result->CaretOffsetForHitTest(data.position, string));
  EXPECT_EQ(data.fit_ltr_ltr,
            result->OffsetToFit(data.position, TextDirection::kLtr));
  EXPECT_EQ(data.fit_ltr_rtl,
            result->OffsetToFit(data.position, TextDirection::kRtl));

  result = SplitRun(shaper.Shape(ahem, TextDirection::kRtl), 3);
  EXPECT_EQ(data.offset_rtl, result->OffsetForPosition(data.position));
  EXPECT_EQ(data.hit_test_rtl,
            result->CaretOffsetForHitTest(data.position, string));
  EXPECT_EQ(data.fit_rtl_ltr,
            result->OffsetToFit(data.position, TextDirection::kLtr));
  EXPECT_EQ(data.fit_rtl_rtl,
            result->OffsetToFit(data.position, TextDirection::kRtl));
}

TEST_F(HarfBuzzShaperTest, PositionForOffsetLatin) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  String string = To16Bit("Hello World!");
  TextDirection direction = TextDirection::kLtr;

  HarfBuzzShaper shaper(string);
  const ShapeResult* result = shaper.Shape(font, direction);
  const ShapeResult* first = shaper.Shape(font, direction, 0, 5);    // Hello
  const ShapeResult* second = shaper.Shape(font, direction, 6, 11);  // World

  EXPECT_EQ(0.0f, result->PositionForOffset(0));
  ASSERT_NEAR(first->Width(), result->PositionForOffset(5), 1);
  ASSERT_NEAR(second->Width(),
              result->PositionForOffset(11) - result->PositionForOffset(6), 1);
  ASSERT_NEAR(result->Width(), result->PositionForOffset(12), 0.1);
}

TEST_F(HarfBuzzShaperTest, PositionForOffsetMonospaceCompaction) {
  String string = To16Bit("Thequickbrownfoxjumpsoverthelazydog");
  FontDescription::VariantLigatures ligatures;
  Font* font = blink::test::CreateTestFont(
      AtomicString("Noto Mono"),
      test::BlinkWebTestsDir() +
          "/third_party/NotoMono-hintedLocalizedFamilyName/"
          "NotoMono-Regular.subset.ttf",
      16, &ligatures);
  ASSERT_TRUE(font->PrimaryFont()->IsFixedPitch());
  for (TextDirection direction : {TextDirection::kLtr, TextDirection::kRtl}) {
    SCOPED_TRACE(direction);
    HarfBuzzShaper shaper(string);
    const ShapeResult* full_result;
    {
      ScopedMonospaceGlyphCompactionForTest scoped_feature(false);
      full_result = shaper.Shape(font, direction);
    }
    ScopedMonospaceGlyphCompactionForTest scoped_feature(true);
    const ShapeResult* compact_result = shaper.Shape(font, direction);
    const ShapeResultTestInfo* const test_info = TestInfo(compact_result);
    ASSERT_EQ(1u, test_info->NumberOfRunsForTesting());
    const ShapeResultRun& run = test_info->RunInfoForTesting(0);
    EXPECT_TRUE(run.GetGlyphDataRange().IsCompactSource());
    EXPECT_TRUE(compact_result->IsStartSafeToBreak());
    EXPECT_FALSE(compact_result->ComputeInkBounds().IsEmpty());
    EXPECT_TRUE(run.GetGlyphDataRange().IsCompactSource());

    for (wtf_size_t offset = 0; offset <= string.length(); ++offset) {
      SCOPED_TRACE(offset);
      EXPECT_EQ(
          full_result->PositionForOffset(offset, AdjustMidCluster::kToEnd),
          compact_result->PositionForOffset(offset, AdjustMidCluster::kToEnd));
      EXPECT_EQ(
          full_result->PositionForOffset(offset, AdjustMidCluster::kToStart),
          compact_result->PositionForOffset(offset,
                                            AdjustMidCluster::kToStart));
      EXPECT_EQ(full_result->CaretPositionForOffset(offset, string,
                                                    AdjustMidCluster::kToEnd),
                compact_result->CaretPositionForOffset(
                    offset, string, AdjustMidCluster::kToEnd));
    }
  }
}

TEST_F(HarfBuzzShaperTest, MonospaceGlyphCompactionRequiresHorizontalRun) {
  FontDescription::VariantLigatures ligatures;
  Font* font = blink::test::CreateTestFont(
      AtomicString("Noto Mono"),
      test::BlinkWebTestsDir() +
          "/third_party/NotoMono-hintedLocalizedFamilyName/"
          "NotoMono-Regular.subset.ttf",
      16, &ligatures);
  const SimpleFontData* const font_data = font->PrimaryFont();
  ASSERT_TRUE(font_data->IsFixedPitch());

  const auto CanCompact = [&](hb_direction_t direction) {
    return MakeGarbageCollected<ShapeResultRun>(
               font_data, direction, CanvasRotationInVertical::kRegular,
               HB_SCRIPT_LATIN, 0, 8, 8)
        ->CanUseMonospaceGlyphCompaction(/*num_glyphs*/ 8);
  };
  EXPECT_TRUE(CanCompact(HB_DIRECTION_LTR));
  EXPECT_TRUE(CanCompact(HB_DIRECTION_RTL));
  EXPECT_FALSE(CanCompact(HB_DIRECTION_TTB));
  EXPECT_FALSE(CanCompact(HB_DIRECTION_BTT));
}

TEST_F(HarfBuzzShaperTest, PositionForOffsetArabic) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  UChar arabic_string[] = {0x628, 0x64A, 0x629};
  TextDirection direction = TextDirection::kRtl;

  HarfBuzzShaper shaper{String(base::span(arabic_string))};
  const ShapeResult* result = shaper.Shape(font, direction);

  EXPECT_EQ(0.0f, result->PositionForOffset(3));
  ASSERT_NEAR(result->Width(), result->PositionForOffset(0), 0.1);
}

TEST_F(HarfBuzzShaperTest, EmojiZwjSequence) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  UChar emoji_zwj_sequence[] = {0x270C, 0x200D, 0xD83C, 0xDFFF,
                                0x270C, 0x200D, 0xD83C, 0xDFFC};
  TextDirection direction = TextDirection::kLtr;

  HarfBuzzShaper shaper{String(base::span(emoji_zwj_sequence))};
  shaper.Shape(font, direction);
}

#if BUILDFLAG(IS_ANDROID)
// Regression test for https://crbug.com/579721442: Android splits system color
// emojis across NotoColorEmoji.ttf and NotoColorEmojiFlags.ttf (`und-Zsye`).
// When GMSCore's monolithic emoji font is unavailable, an emoji or ZWJ sequence
// immediately followed by a Regional Indicator flag must still shape the flag
// as a color ligature rather than falling back to NotoSansSymbols (`und-Zsym`).
TEST_F(HarfBuzzShaperTest, EmojiFollowedByFlagSequence) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kGMSCoreEmoji);
  ScopedFontFallbackMultiplePriorityFontsForTest scoped_feature(true);

  Font* font = MakeGarbageCollected<Font>(font_description);

  // Verify the test environment supports color flag ligatures standalone first.
  HarfBuzzShaper flag_shaper(u"\U0001F1E7\U0001F1F7");
  const ShapeResult* flag_result = flag_shaper.Shape(font, TextDirection::kLtr);
  if (flag_result->NumGlyphs() != 1u) {
    GTEST_SKIP() << "System fonts do not form flag ligatures on this image.";
  }

  Vector<const char16_t*> test_cases = {
      // 😀🇧🇷
      u"\U0001F600\U0001F1E7\U0001F1F7",
      // 👩‍⚕️🇧🇷 (Emoji 4.0 ZWJ + VS16, Android 10+)
      u"\U0001F469\u200D\u2695\uFE0F\U0001F1E7\U0001F1F7",
  };
  if (base::android::android_info::sdk_int() >=
      base::android::android_info::SDK_VERSION_R) {
    // 🏳️‍⚧️🇧🇷 (Emoji 13.0, Android 11+)
    test_cases.push_back(
        u"\U0001F3F3\uFE0F\u200D\u26A7\uFE0F\U0001F1E7\U0001F1F7");
  }

  for (const char16_t* text : test_cases) {
    String input(text);
    HarfBuzzShaper shaper(input);
    const ShapeResult* result = shaper.Shape(font, TextDirection::kLtr);

    // Each leading emoji/ZWJ sequence + 🇧🇷 should produce 2 ligature/emoji
    // glyphs total (1 for the leading emoji/ZWJ sequence and 1 for 🇧🇷), never 3
    // glyphs ([B][R]).
    EXPECT_EQ(2u, result->NumGlyphs()) << input;

    HeapVector<ShapeResult::RunFontData> run_font_data;
    result->GetRunFontData(&run_font_data);
    for (const auto& run : run_font_data) {
      EXPECT_TRUE(ColorTableLookup::TypefaceHasAnySupportedColorTable(
          run.font_data_->PlatformData().Typeface()))
          << input;
    }
  }
}
#endif  // BUILDFLAG(IS_ANDROID)

TEST_F(HarfBuzzShaperTest, CaretOffsetForHitTestMatchesPositionForOffsetLatin) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  String string = To16Bit("Hello World!");
  TextDirection direction = TextDirection::kLtr;

  HarfBuzzShaper shaper(string);
  const ShapeResult* result = shaper.Shape(font, direction);

  EXPECT_EQ(
      0u, result->CaretOffsetForHitTest(result->PositionForOffset(0), string));
  EXPECT_EQ(
      1u, result->CaretOffsetForHitTest(result->PositionForOffset(1), string));
  EXPECT_EQ(
      2u, result->CaretOffsetForHitTest(result->PositionForOffset(2), string));
  EXPECT_EQ(
      3u, result->CaretOffsetForHitTest(result->PositionForOffset(3), string));
  EXPECT_EQ(
      4u, result->CaretOffsetForHitTest(result->PositionForOffset(4), string));
  EXPECT_EQ(
      5u, result->CaretOffsetForHitTest(result->PositionForOffset(5), string));
  EXPECT_EQ(
      6u, result->CaretOffsetForHitTest(result->PositionForOffset(6), string));
  EXPECT_EQ(
      7u, result->CaretOffsetForHitTest(result->PositionForOffset(7), string));
  EXPECT_EQ(
      8u, result->CaretOffsetForHitTest(result->PositionForOffset(8), string));
  EXPECT_EQ(
      9u, result->CaretOffsetForHitTest(result->PositionForOffset(9), string));
  EXPECT_EQ(10u, result->CaretOffsetForHitTest(result->PositionForOffset(10),
                                               string));
  EXPECT_EQ(11u, result->CaretOffsetForHitTest(result->PositionForOffset(11),
                                               string));
  EXPECT_EQ(12u, result->CaretOffsetForHitTest(result->PositionForOffset(12),
                                               string));
}

TEST_F(HarfBuzzShaperTest,
       CaretOffsetForHitTestMatchesPositionForOffsetArabic) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  UChar arabic_string[] = {0x628, 0x64A, 0x629};
  String string{base::span(arabic_string)};
  TextDirection direction = TextDirection::kRtl;

  HarfBuzzShaper shaper(string);
  const ShapeResult* result = shaper.Shape(font, direction);

  EXPECT_EQ(
      0u, result->CaretOffsetForHitTest(result->PositionForOffset(0), string));
  EXPECT_EQ(
      1u, result->CaretOffsetForHitTest(result->PositionForOffset(1), string));
  EXPECT_EQ(
      2u, result->CaretOffsetForHitTest(result->PositionForOffset(2), string));
  EXPECT_EQ(
      3u, result->CaretOffsetForHitTest(result->PositionForOffset(3), string));
}

TEST_F(HarfBuzzShaperTest, CaretOffsetForHitTestMatchesPositionForOffsetMixed) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  UChar mixed_string[] = {0x628, 0x64A, 0x629, 0xE20, 0x65E5, 0x62};
  String string{base::span(mixed_string)};
  HarfBuzzShaper shaper(string);
  const ShapeResult* result = shaper.Shape(font, TextDirection::kLtr);

  EXPECT_EQ(
      0u, result->CaretOffsetForHitTest(result->PositionForOffset(0), string));
  EXPECT_EQ(
      1u, result->CaretOffsetForHitTest(result->PositionForOffset(1), string));
  EXPECT_EQ(
      2u, result->CaretOffsetForHitTest(result->PositionForOffset(2), string));
  EXPECT_EQ(
      3u, result->CaretOffsetForHitTest(result->PositionForOffset(3), string));
  EXPECT_EQ(
      4u, result->CaretOffsetForHitTest(result->PositionForOffset(4), string));
  EXPECT_EQ(
      5u, result->CaretOffsetForHitTest(result->PositionForOffset(5), string));
  EXPECT_EQ(
      6u, result->CaretOffsetForHitTest(result->PositionForOffset(6), string));
}

TEST_F(HarfBuzzShaperTest, CachedOffsetPositionMappingForOffsetLatin) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  String string = To16Bit("Hello World!");
  TextDirection direction = TextDirection::kLtr;

  HarfBuzzShaper shaper(string);
  const ShapeResult* sr = shaper.Shape(font, direction);
  sr->EnsurePositionData();

  EXPECT_EQ(0u, sr->CachedOffsetForPosition(sr->CachedPositionForOffset(0)));
  EXPECT_EQ(1u, sr->CachedOffsetForPosition(sr->CachedPositionForOffset(1)));
  EXPECT_EQ(2u, sr->CachedOffsetForPosition(sr->CachedPositionForOffset(2)));
  EXPECT_EQ(3u, sr->CachedOffsetForPosition(sr->CachedPositionForOffset(3)));
  EXPECT_EQ(4u, sr->CachedOffsetForPosition(sr->CachedPositionForOffset(4)));
  EXPECT_EQ(5u, sr->CachedOffsetForPosition(sr->CachedPositionForOffset(5)));
  EXPECT_EQ(6u, sr->CachedOffsetForPosition(sr->CachedPositionForOffset(6)));
  EXPECT_EQ(7u, sr->CachedOffsetForPosition(sr->CachedPositionForOffset(7)));
  EXPECT_EQ(8u, sr->CachedOffsetForPosition(sr->CachedPositionForOffset(8)));
  EXPECT_EQ(9u, sr->CachedOffsetForPosition(sr->CachedPositionForOffset(9)));
  EXPECT_EQ(10u, sr->CachedOffsetForPosition(sr->CachedPositionForOffset(10)));
  EXPECT_EQ(11u, sr->CachedOffsetForPosition(sr->CachedPositionForOffset(11)));
  EXPECT_EQ(12u, sr->CachedOffsetForPosition(sr->CachedPositionForOffset(12)));
}

TEST_F(HarfBuzzShaperTest, CachedOffsetPositionMappingConstantAdvance) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  String string = To16Bit("XXXXXXXXXXXX");  // 12 identical glyphs.
  const wtf_size_t length = string.length();
  TextDirection direction = TextDirection::kLtr;

  HarfBuzzShaper shaper(string);
  const ShapeResult* sr = shaper.Shape(font, direction);
  sr->EnsurePositionData();

  // offset -> position -> offset must round-trip for every offset.
  for (wtf_size_t i = 0; i <= length; ++i) {
    EXPECT_EQ(i, sr->CachedOffsetForPosition(sr->CachedPositionForOffset(i)))
        << "offset " << i;
  }

  // Positions form a strictly increasing ladder starting at 0.
  EXPECT_EQ(LayoutUnit(), sr->CachedPositionForOffset(0));
  LayoutUnit previous = sr->CachedPositionForOffset(0);
  for (wtf_size_t i = 1; i <= length; ++i) {
    const LayoutUnit position = sr->CachedPositionForOffset(i);
    EXPECT_GT(position, previous) << "offset " << i;
    previous = position;
  }

  // Every character boundary in a constant-advance run is safe to break.
  for (wtf_size_t i = 0; i < length; ++i) {
    EXPECT_EQ(i, sr->CachedNextSafeToBreakOffset(i)) << "next " << i;
    EXPECT_EQ(i, sr->CachedPreviousSafeToBreakOffset(i)) << "previous " << i;
  }
}

TEST_F(HarfBuzzShaperTest, CachedPositionForOffsetLigatureNotMonospace) {
  FontDescription::VariantLigatures ligatures;
  ligatures.common = FontDescription::kEnabledLigaturesState;

  // MEgalopolis Extra forms an "ffi" ligature (3 characters -> 1 glyph).
  Font* font = blink::test::CreateTestFont(
      AtomicString("MEgalopolis"),
      blink::test::PlatformTestDataPath(
          "third_party/MEgalopolis/MEgalopolisExtra.woff"),
      16, &ligatures);

  String string = To16Bit("ffi");
  HarfBuzzShaper shaper(string);
  const ShapeResult* sr = shaper.Shape(font, TextDirection::kLtr);
  ASSERT_EQ(3u, sr->NumCharacters());
  sr->EnsurePositionData();

  // Offsets 1 and 2 are inside the ligature, so they share the cluster's start
  // position (0), not `advance * 1` / `advance * 2`.
  EXPECT_EQ(LayoutUnit(), sr->CachedPositionForOffset(0));
  EXPECT_EQ(LayoutUnit(), sr->CachedPositionForOffset(1));
  EXPECT_EQ(LayoutUnit(), sr->CachedPositionForOffset(2));
  EXPECT_GT(sr->CachedPositionForOffset(3), LayoutUnit());

  // The interior offsets are not safe to break; the next safe break is the end
  // of the ligature (offset 3).
  EXPECT_EQ(3u, sr->CachedNextSafeToBreakOffset(1));
  EXPECT_EQ(3u, sr->CachedNextSafeToBreakOffset(2));
}

TEST_F(HarfBuzzShaperTest, CachedOffsetPositionMappingArabic) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  UChar arabic_string[] = {0x628, 0x64A, 0x629};
  TextDirection direction = TextDirection::kRtl;

  HarfBuzzShaper shaper{String(base::span(arabic_string))};
  const ShapeResult* sr = shaper.Shape(font, direction);
  sr->EnsurePositionData();

  EXPECT_EQ(0u, sr->CachedOffsetForPosition(sr->CachedPositionForOffset(0)));
  EXPECT_EQ(1u, sr->CachedOffsetForPosition(sr->CachedPositionForOffset(1)));
  EXPECT_EQ(2u, sr->CachedOffsetForPosition(sr->CachedPositionForOffset(2)));
  EXPECT_EQ(3u, sr->CachedOffsetForPosition(sr->CachedPositionForOffset(3)));
}

TEST_F(HarfBuzzShaperTest, CachedOffsetPositionMappingMixed) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  UChar mixed_string[] = {0x628, 0x64A, 0x629, 0xE20, 0x65E5, 0x62};
  HarfBuzzShaper shaper{String(base::span(mixed_string))};
  const ShapeResult* sr = shaper.Shape(font, TextDirection::kLtr);
  sr->EnsurePositionData();

  EXPECT_EQ(0u, sr->CachedOffsetForPosition(sr->CachedPositionForOffset(0)));
  EXPECT_EQ(1u, sr->CachedOffsetForPosition(sr->CachedPositionForOffset(1)));
  EXPECT_EQ(2u, sr->CachedOffsetForPosition(sr->CachedPositionForOffset(2)));
  EXPECT_EQ(3u, sr->CachedOffsetForPosition(sr->CachedPositionForOffset(3)));
  EXPECT_EQ(4u, sr->CachedOffsetForPosition(sr->CachedPositionForOffset(4)));
  EXPECT_EQ(5u, sr->CachedOffsetForPosition(sr->CachedPositionForOffset(5)));
  EXPECT_EQ(6u, sr->CachedOffsetForPosition(sr->CachedPositionForOffset(6)));
}

TEST_F(HarfBuzzShaperTest, PositionForOffsetMultiGlyphClusterLtr) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  // In this Hindi text, each code unit produces a glyph, and the first 3 glyphs
  // form a grapheme cluster, and the last 2 glyphs form another.
  String string(u"\u0930\u093F\u0902\u0926\u0940");
  TextDirection direction = TextDirection::kLtr;
  HarfBuzzShaper shaper(string);
  const ShapeResult* sr = shaper.Shape(font, direction);
  sr->EnsurePositionData();

  // The first 3 code units should be at position 0.
  EXPECT_EQ(0, sr->CachedPositionForOffset(0));
  EXPECT_EQ(0, sr->CachedPositionForOffset(1));
  EXPECT_EQ(0, sr->CachedPositionForOffset(2));
  // The last 2 code units should be > 0, and the same position.
  EXPECT_GT(sr->CachedPositionForOffset(3), 0);
  EXPECT_EQ(sr->CachedPositionForOffset(3), sr->CachedPositionForOffset(4));
}

TEST_F(HarfBuzzShaperTest, PositionForOffsetMultiGlyphClusterRtl) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  // In this Hindi text, each code unit produces a glyph, and the first 3 glyphs
  // form a grapheme cluster, and the last 2 glyphs form another.
  String string(u"\u0930\u093F\u0902\u0926\u0940");
  TextDirection direction = TextDirection::kRtl;
  HarfBuzzShaper shaper(string);
  const ShapeResult* sr = shaper.Shape(font, direction);
  sr->EnsurePositionData();

  // The first 3 code units should be at position 0, but since this is RTL, the
  // position is the right edgef of the character, and thus > 0.
  LayoutUnit pos0 = sr->CachedPositionForOffset(0);
  EXPECT_GT(pos0, 0);
  EXPECT_EQ(pos0, sr->CachedPositionForOffset(1));
  EXPECT_EQ(pos0, sr->CachedPositionForOffset(2));
  // The last 2 code units should be > 0, and the same position.
  LayoutUnit pos3 = sr->CachedPositionForOffset(3);
  EXPECT_GT(pos3, 0);
  EXPECT_LT(pos3, pos0);
  EXPECT_EQ(pos3, sr->CachedPositionForOffset(4));
}

TEST_F(HarfBuzzShaperTest, PositionForOffsetMissingGlyph) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  String string(u"\u0633\u0644\u0627\u0645");
  HarfBuzzShaper shaper(string);
  const ShapeResult* result = shaper.Shape(font, TextDirection::kRtl);
  // Because the offset 1 and 2 should form a ligature, SubRange(2, 4) creates a
  // ShapeResult that does not have its first glyph.
  result = result->SubRange(2, 4);
  result->PositionForOffset(0);
  // Pass if |PositionForOffset| does not crash.
}

static struct ShapeResultCopyRangeTestData {
  const char16_t* string;
  TextDirection direction;
  wtf_size_t break_point;
} shape_result_copy_range_test_data[] = {
    {u"ABC", TextDirection::kLtr, 1},
    {u"\u0648\u0644\u064A", TextDirection::kRtl, 1},
    // These strings creates 3 runs. Split it in the middle of 2nd run.
    {u"\u65E5Hello\u65E5\u65E5", TextDirection::kLtr, 3},
    {u"\u0648\u0644\u064A AB \u0628\u062A", TextDirection::kRtl, 5}};

std::ostream& operator<<(std::ostream& ostream,
                         const ShapeResultCopyRangeTestData& data) {
  return ostream << String(data.string) << " @ " << data.break_point << ", "
                 << data.direction;
}

class ShapeResultCopyRangeTest
    : public HarfBuzzShaperTest,
      public testing::WithParamInterface<ShapeResultCopyRangeTestData> {};

INSTANTIATE_TEST_SUITE_P(HarfBuzzShaperTest,
                         ShapeResultCopyRangeTest,
                         testing::ValuesIn(shape_result_copy_range_test_data));

// Split a ShapeResult and combine them should match to the original result.
TEST_P(ShapeResultCopyRangeTest, Split) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  const auto& test_data = GetParam();
  String string(test_data.string);
  TextDirection direction = test_data.direction;

  HarfBuzzShaper shaper(string);
  const ShapeResult* result = shaper.Shape(font, direction);

  // Split the result.
  ShapeResult* result1 = MakeGarbageCollected<ShapeResult>(0, 0, direction);
  result->CopyRange(0, test_data.break_point, result1);
  EXPECT_EQ(test_data.break_point, result1->NumCharacters());
  EXPECT_EQ(0u, result1->StartIndex());
  EXPECT_EQ(test_data.break_point, result1->EndIndex());

  ShapeResult* result2 = MakeGarbageCollected<ShapeResult>(0, 0, direction);
  result->CopyRange(test_data.break_point, string.length(), result2);
  EXPECT_EQ(string.length() - test_data.break_point, result2->NumCharacters());
  EXPECT_EQ(test_data.break_point, result2->StartIndex());
  EXPECT_EQ(string.length(), result2->EndIndex());

  // Combine them.
  ShapeResult* composite_result =
      MakeGarbageCollected<ShapeResult>(0, 0, direction);
  result1->CopyRange(0, test_data.break_point, composite_result);
  result2->CopyRange(0, string.length(), composite_result);
  EXPECT_EQ(string.length(), composite_result->NumCharacters());

  // Test character indexes match.
  Vector<wtf_size_t> expected_character_indexes =
      TestInfo(result)->CharacterIndexesForTesting();
  Vector<wtf_size_t> composite_character_indexes =
      TestInfo(result)->CharacterIndexesForTesting();
  EXPECT_EQ(expected_character_indexes, composite_character_indexes);
}

// Shape ranges and combine them shold match to the result of shaping the whole
// string.
TEST_P(ShapeResultCopyRangeTest, ShapeRange) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  const auto& test_data = GetParam();
  String string(test_data.string);
  TextDirection direction = test_data.direction;

  HarfBuzzShaper shaper(string);
  const ShapeResult* result = shaper.Shape(font, direction);

  // Shape each range.
  const ShapeResult* result1 =
      shaper.Shape(font, direction, 0, test_data.break_point);
  EXPECT_EQ(test_data.break_point, result1->NumCharacters());
  const ShapeResult* result2 =
      shaper.Shape(font, direction, test_data.break_point, string.length());
  EXPECT_EQ(string.length() - test_data.break_point, result2->NumCharacters());

  // Combine them.
  ShapeResult* composite_result =
      MakeGarbageCollected<ShapeResult>(0, 0, direction);
  result1->CopyRange(0, test_data.break_point, composite_result);
  result2->CopyRange(0, string.length(), composite_result);
  EXPECT_EQ(string.length(), composite_result->NumCharacters());

  // Test character indexes match.
  Vector<wtf_size_t> expected_character_indexes =
      TestInfo(result)->CharacterIndexesForTesting();
  Vector<wtf_size_t> composite_character_indexes =
      TestInfo(result)->CharacterIndexesForTesting();
  EXPECT_EQ(expected_character_indexes, composite_character_indexes);
}

TEST_F(HarfBuzzShaperTest, ShapeResultCopyRangeIntoLatin) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  String string = To16Bit("Testing ShapeResult::createSubRun");
  TextDirection direction = TextDirection::kLtr;

  HarfBuzzShaper shaper(string);
  const ShapeResult* result = shaper.Shape(font, direction);

  ShapeResult* composite_result =
      MakeGarbageCollected<ShapeResult>(0, 0, direction);
  result->CopyRange(0, 10, composite_result);
  result->CopyRange(10, 20, composite_result);
  result->CopyRange(20, 30, composite_result);
  result->CopyRange(30, 33, composite_result);

  EXPECT_EQ(result->NumCharacters(), composite_result->NumCharacters());
  EXPECT_EQ(result->SnappedWidth(), composite_result->SnappedWidth());

  // Rounding of width may be off by ~0.1 on Mac.
  float tolerance = 0.1f;
  EXPECT_NEAR(result->Width(), composite_result->Width(), tolerance);

  EXPECT_EQ(result->SnappedStartPositionForOffset(0),
            composite_result->SnappedStartPositionForOffset(0));
  EXPECT_EQ(result->SnappedStartPositionForOffset(15),
            composite_result->SnappedStartPositionForOffset(15));
  EXPECT_EQ(result->SnappedStartPositionForOffset(30),
            composite_result->SnappedStartPositionForOffset(30));
  EXPECT_EQ(result->SnappedStartPositionForOffset(33),
            composite_result->SnappedStartPositionForOffset(33));
}

TEST_F(HarfBuzzShaperTest, ShapeResultCopyRangeIntoArabicThaiHanLatin) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  UChar mixed_string[] = {0x628, 0x20, 0x64A, 0x629, 0x20, 0xE20, 0x65E5, 0x62};
  TextDirection direction = TextDirection::kLtr;

  HarfBuzzShaper shaper{String(base::span(mixed_string))};
  const ShapeResult* result = shaper.Shape(font, direction);

  ShapeResult* composite_result =
      MakeGarbageCollected<ShapeResult>(0, 0, direction);
  result->CopyRange(0, 4, composite_result);
  result->CopyRange(4, 6, composite_result);
  result->CopyRange(6, 8, composite_result);

  EXPECT_EQ(result->NumCharacters(), composite_result->NumCharacters());
  EXPECT_EQ(result->SnappedWidth(), composite_result->SnappedWidth());
  EXPECT_EQ(result->SnappedStartPositionForOffset(0),
            composite_result->SnappedStartPositionForOffset(0));
  EXPECT_EQ(result->SnappedStartPositionForOffset(1),
            composite_result->SnappedStartPositionForOffset(1));
  EXPECT_EQ(result->SnappedStartPositionForOffset(2),
            composite_result->SnappedStartPositionForOffset(2));
  EXPECT_EQ(result->SnappedStartPositionForOffset(3),
            composite_result->SnappedStartPositionForOffset(3));
  EXPECT_EQ(result->SnappedStartPositionForOffset(4),
            composite_result->SnappedStartPositionForOffset(4));
  EXPECT_EQ(result->SnappedStartPositionForOffset(5),
            composite_result->SnappedStartPositionForOffset(5));
  EXPECT_EQ(result->SnappedStartPositionForOffset(6),
            composite_result->SnappedStartPositionForOffset(6));
  EXPECT_EQ(result->SnappedStartPositionForOffset(7),
            composite_result->SnappedStartPositionForOffset(7));
  EXPECT_EQ(result->SnappedStartPositionForOffset(8),
            composite_result->SnappedStartPositionForOffset(8));
}

TEST_P(ShapeParameterTest, ShapeResultCopyRangeAcrossRuns) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  // Create 3 runs:
  // [0]: 1 character.
  // [1]: 5 characters.
  // [2]: 2 character.
  String mixed_string(u"\u65E5Hello\u65E5\u65E5");
  TextDirection direction = GetParam();
  HarfBuzzShaper shaper(mixed_string);
  const ShapeResult* result = shaper.Shape(font, direction);

  // CopyRange(5, 7) should copy 1 character from [1] and 1 from [2].
  ShapeResult* target = MakeGarbageCollected<ShapeResult>(0, 0, direction);
  result->CopyRange(5, 7, target);
  EXPECT_EQ(2u, target->NumCharacters());
}

TEST_P(ShapeParameterTest, ShapeResultCopyRangeContextMultiRuns) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  // Create 2 runs:
  // [0]: 5 characters.
  // [1]: 4 character.
  String mixed_string(u"Hello\u65E5\u65E5\u65E5\u65E5");
  TextDirection direction = GetParam();
  HarfBuzzShaper shaper(mixed_string);
  const ShapeResult* result = shaper.Shape(font, direction);

  const ShapeResult* sub2to4 = result->SubRange(2, 4);
  EXPECT_EQ(2u, sub2to4->NumCharacters());
  const ShapeResult* sub5to9 = result->SubRange(5, 9);
  EXPECT_EQ(4u, sub5to9->NumCharacters());
}

TEST_F(HarfBuzzShaperTest, ShapeResultCopyRangeSegmentGlyphBoundingBox) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  String string(u"THello worldL");
  TextDirection direction = TextDirection::kLtr;

  HarfBuzzShaper shaper(string);
  const ShapeResult* result1 = shaper.Shape(font, direction, 0, 6);
  const ShapeResult* result2 =
      shaper.Shape(font, direction, 6, string.length());

  ShapeResult* composite_result =
      MakeGarbageCollected<ShapeResult>(0, 0, direction);
  result1->CopyRange(0, 6, composite_result);
  result2->CopyRange(6, string.length(), composite_result);

  const ShapeResult* result = shaper.Shape(font, direction);
  EXPECT_EQ(result->Width(), composite_result->Width());
}

TEST_F(HarfBuzzShaperTest, SubRange) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  String string(u"Hello world");
  TextDirection direction = TextDirection::kRtl;
  HarfBuzzShaper shaper(string);
  const ShapeResult* result = shaper.Shape(font, direction);

  const ShapeResult* sub_range = result->SubRange(4, 7);
  DCHECK_EQ(4u, sub_range->StartIndex());
  DCHECK_EQ(7u, sub_range->EndIndex());
  DCHECK_EQ(3u, sub_range->NumCharacters());
  DCHECK_EQ(result->Direction(), sub_range->Direction());
}

TEST_F(HarfBuzzShaperTest, SafeToBreakLatinCommonLigatures) {
  FontDescription::VariantLigatures ligatures;
  ligatures.common = FontDescription::kEnabledLigaturesState;

  // MEgalopolis Extra has a lot of ligatures which this test relies on.
  Font* font = blink::test::CreateTestFont(
      AtomicString("MEgalopolis"),
      blink::test::PlatformTestDataPath(
          "third_party/MEgalopolis/MEgalopolisExtra.woff"),
      16, &ligatures);

  String string = To16Bit("ffi ff");
  HarfBuzzShaper shaper(string);
  const ShapeResult* result = shaper.Shape(font, TextDirection::kLtr);

  EXPECT_EQ(0u, result->NextSafeToBreakOffset(0));  // At start of string.
  EXPECT_EQ(3u, result->NextSafeToBreakOffset(1));  // At end of "ffi" ligature.
  EXPECT_EQ(3u, result->NextSafeToBreakOffset(2));  // At end of "ffi" ligature.
  EXPECT_EQ(3u, result->NextSafeToBreakOffset(3));  // At end of "ffi" ligature.
  EXPECT_EQ(4u, result->NextSafeToBreakOffset(4));  // After space.
  EXPECT_EQ(6u, result->NextSafeToBreakOffset(5));  // At end of "ff" ligature.
  EXPECT_EQ(6u, result->NextSafeToBreakOffset(6));  // At end of "ff" ligature.

  // Verify safe to break information in copied results to ensure that both
  // copying and multi-run break information works.
  ShapeResult* copied_result =
      MakeGarbageCollected<ShapeResult>(0, 0, TextDirection::kLtr);
  result->CopyRange(0, 3, copied_result);
  result->CopyRange(3, string.length(), copied_result);

  EXPECT_EQ(0u, copied_result->NextSafeToBreakOffset(0));
  EXPECT_EQ(3u, copied_result->NextSafeToBreakOffset(1));
  EXPECT_EQ(3u, copied_result->NextSafeToBreakOffset(2));
  EXPECT_EQ(3u, copied_result->NextSafeToBreakOffset(3));
  EXPECT_EQ(4u, copied_result->NextSafeToBreakOffset(4));
  EXPECT_EQ(6u, copied_result->NextSafeToBreakOffset(5));
  EXPECT_EQ(6u, copied_result->NextSafeToBreakOffset(6));
}

TEST_F(HarfBuzzShaperTest, SafeToBreakPreviousLatinCommonLigatures) {
  FontDescription::VariantLigatures ligatures;
  ligatures.common = FontDescription::kEnabledLigaturesState;

  // MEgalopolis Extra has a lot of ligatures which this test relies on.
  Font* font = blink::test::CreateTestFont(
      AtomicString("MEgalopolis"),
      blink::test::PlatformTestDataPath(
          "third_party/MEgalopolis/MEgalopolisExtra.woff"),
      16, &ligatures);

  String string = To16Bit("ffi ff");
  HarfBuzzShaper shaper(string);
  const ShapeResult* result = shaper.Shape(font, TextDirection::kLtr);

  EXPECT_EQ(6u, result->PreviousSafeToBreakOffset(6));  // At end of "ff" liga.
  EXPECT_EQ(4u, result->PreviousSafeToBreakOffset(5));  // At end of "ff" liga.
  EXPECT_EQ(4u, result->PreviousSafeToBreakOffset(4));  // After space.
  EXPECT_EQ(3u, result->PreviousSafeToBreakOffset(3));  // At end of "ffi" liga.
  EXPECT_EQ(0u, result->PreviousSafeToBreakOffset(2));  // At start of string.
  EXPECT_EQ(0u, result->PreviousSafeToBreakOffset(1));  // At start of string.
  EXPECT_EQ(0u, result->PreviousSafeToBreakOffset(0));  // At start of string.

  // Verify safe to break information in copied results to ensure that both
  // copying and multi-run break information works.
  ShapeResult* copied_result =
      MakeGarbageCollected<ShapeResult>(0, 0, TextDirection::kLtr);
  result->CopyRange(0, 3, copied_result);
  result->CopyRange(3, string.length(), copied_result);

  EXPECT_EQ(6u, copied_result->PreviousSafeToBreakOffset(6));
  EXPECT_EQ(4u, copied_result->PreviousSafeToBreakOffset(5));
  EXPECT_EQ(4u, copied_result->PreviousSafeToBreakOffset(4));
  EXPECT_EQ(3u, copied_result->PreviousSafeToBreakOffset(3));
  EXPECT_EQ(0u, copied_result->PreviousSafeToBreakOffset(2));
  EXPECT_EQ(0u, copied_result->PreviousSafeToBreakOffset(1));
  EXPECT_EQ(0u, copied_result->PreviousSafeToBreakOffset(0));
}

TEST_F(HarfBuzzShaperTest, SafeToBreakLatinDiscretionaryLigatures) {
  FontDescription::VariantLigatures ligatures;
  ligatures.common = FontDescription::kEnabledLigaturesState;
  ligatures.discretionary = FontDescription::kEnabledLigaturesState;

  // MEgalopolis Extra has a lot of ligatures which this test relies on.
  Font* font = blink::test::CreateTestFont(
      AtomicString("MEgalopolis"),
      blink::test::PlatformTestDataPath(
          "third_party/MEgalopolis/MEgalopolisExtra.woff"),
      16, &ligatures);

  // $ ./hb-shape   --shaper=ot --features="dlig=1,kern" --show-flags
  // MEgalopolisExtra.ttf  "RADDAYoVaDD"
  // [R_A=0+1150|D=2+729|D=3+699|A=4+608#1|Y=5+608#1|o=6+696#1|V=7+652#1|a=8+657#1|D=9+729|D=10+729]
  // RA Ligature, unkerned D D, D A kerns, A Y kerns, Y o kerns, o V kerns, V a
  // kerns, no kerning with D.
  String test_word(u"RADDAYoVaDD");
  auto safe_to_break_positions = std::to_array<wtf_size_t>({2, 3, 9, 10});
  HarfBuzzShaper shaper(test_word);
  const ShapeResult* result = shaper.Shape(font, TextDirection::kLtr);

  wtf_size_t compare_safe_to_break_position = 0;
  for (wtf_size_t i = 1; i < test_word.length() - 1; ++i) {
    EXPECT_EQ(safe_to_break_positions[compare_safe_to_break_position],
              result->NextSafeToBreakOffset(i));
    if (i == safe_to_break_positions[compare_safe_to_break_position])
      compare_safe_to_break_position++;
  }

  // Add zero-width spaces at some of the safe to break offsets.
  String inserted_zero_width_spaces(u"RA\u200BD\u200BDAYoVa\u200BD\u200BD");
  HarfBuzzShaper ref_shaper(inserted_zero_width_spaces);
  const ShapeResult* reference_result =
      ref_shaper.Shape(font, TextDirection::kLtr);

  // Results should be identical if it truly is safe to break at the designated
  // safe-to-break offsets because otherwise, the zero-width spaces would have
  // altered the text spacing, for example by breaking apart ligatures or
  // kerning pairs.
  EXPECT_EQ(result->SnappedWidth(), reference_result->SnappedWidth());

  // Zero-width spaces were inserted, so we need to account for that by
  // offseting the index that we compare against.
  wtf_size_t inserts_offset = 0;
  for (wtf_size_t i = 0; i < test_word.length(); ++i) {
    if (i == safe_to_break_positions[inserts_offset])
      inserts_offset++;
    EXPECT_EQ(
        result->SnappedStartPositionForOffset(i),
        reference_result->SnappedStartPositionForOffset(i + inserts_offset));
  }
}

// TODO(crbug.com/870712): This test fails due to font fallback differences on
// Android and Fuchsia.
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_FUCHSIA)
#define MAYBE_SafeToBreakArabicCommonLigatures \
  DISABLED_SafeToBreakArabicCommonLigatures
#else
#define MAYBE_SafeToBreakArabicCommonLigatures SafeToBreakArabicCommonLigatures
#endif
TEST_F(HarfBuzzShaperTest, MAYBE_SafeToBreakArabicCommonLigatures) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  FontDescription::VariantLigatures ligatures;
  ligatures.common = FontDescription::kEnabledLigaturesState;

  // كسر الاختبار
  String string(
      u"\u0643\u0633\u0631\u0020\u0627\u0644\u0627\u062E\u062A\u0628\u0627"
      u"\u0631");
  HarfBuzzShaper shaper(string);
  const ShapeResult* result = shaper.Shape(font, TextDirection::kRtl);

  EXPECT_EQ(0u, result->NextSafeToBreakOffset(0));
  EXPECT_EQ(3u, result->NextSafeToBreakOffset(1));
  EXPECT_EQ(3u, result->NextSafeToBreakOffset(2));
  EXPECT_EQ(3u, result->NextSafeToBreakOffset(3));
  EXPECT_EQ(4u, result->NextSafeToBreakOffset(4));
#if BUILDFLAG(IS_APPLE)
  EXPECT_EQ(5u, result->NextSafeToBreakOffset(5));
  EXPECT_EQ(11u, result->NextSafeToBreakOffset(6));
  EXPECT_EQ(11u, result->NextSafeToBreakOffset(7));
  EXPECT_EQ(11u, result->NextSafeToBreakOffset(8));
  EXPECT_EQ(11u, result->NextSafeToBreakOffset(9));
  EXPECT_EQ(11u, result->NextSafeToBreakOffset(10));
  EXPECT_EQ(11u, result->NextSafeToBreakOffset(11));
#else
  EXPECT_EQ(5u, result->NextSafeToBreakOffset(5));
  EXPECT_EQ(7u, result->NextSafeToBreakOffset(6));
  EXPECT_EQ(7u, result->NextSafeToBreakOffset(7));
  EXPECT_EQ(11u, result->NextSafeToBreakOffset(8));
  EXPECT_EQ(11u, result->NextSafeToBreakOffset(9));
  EXPECT_EQ(11u, result->NextSafeToBreakOffset(10));
  EXPECT_EQ(11u, result->NextSafeToBreakOffset(11));
#endif
  EXPECT_EQ(12u, result->NextSafeToBreakOffset(12));

  EXPECT_EQ(0u, result->PreviousSafeToBreakOffset(0));
  EXPECT_EQ(0u, result->PreviousSafeToBreakOffset(1));
  EXPECT_EQ(0u, result->PreviousSafeToBreakOffset(2));
  EXPECT_EQ(3u, result->PreviousSafeToBreakOffset(3));
  EXPECT_EQ(4u, result->PreviousSafeToBreakOffset(4));
#if BUILDFLAG(IS_APPLE)
  EXPECT_EQ(5u, result->PreviousSafeToBreakOffset(5));
  EXPECT_EQ(5u, result->PreviousSafeToBreakOffset(6));
  EXPECT_EQ(5u, result->PreviousSafeToBreakOffset(7));
  EXPECT_EQ(5u, result->PreviousSafeToBreakOffset(8));
  EXPECT_EQ(5u, result->PreviousSafeToBreakOffset(9));
  EXPECT_EQ(5u, result->PreviousSafeToBreakOffset(10));
  EXPECT_EQ(11u, result->PreviousSafeToBreakOffset(11));
#else
  EXPECT_EQ(5u, result->PreviousSafeToBreakOffset(5));
  EXPECT_EQ(5u, result->PreviousSafeToBreakOffset(6));
  EXPECT_EQ(7u, result->PreviousSafeToBreakOffset(7));
  EXPECT_EQ(7u, result->PreviousSafeToBreakOffset(8));
  EXPECT_EQ(7u, result->PreviousSafeToBreakOffset(9));
  EXPECT_EQ(7u, result->PreviousSafeToBreakOffset(10));
  EXPECT_EQ(11u, result->PreviousSafeToBreakOffset(11));
#endif
  EXPECT_EQ(12u, result->PreviousSafeToBreakOffset(12));
}

// http://crbug.com/1170334
TEST_F(HarfBuzzShaperTest, SafeToBreakU0635) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  FontDescription::VariantLigatures ligatures;
  ligatures.common = FontDescription::kEnabledLigaturesState;

  // Five U+0635. This sequence should be rendered once.
  String string(u"\u0635\u0635\u0635\u0635\u0635");
  HarfBuzzShaper shaper(string);
  const ShapeResult* result = shaper.Shape(font, TextDirection::kRtl);

  EXPECT_EQ(0u, result->NextSafeToBreakOffset(0));
  EXPECT_EQ(5u, result->NextSafeToBreakOffset(1));
  EXPECT_EQ(5u, result->NextSafeToBreakOffset(2));
  EXPECT_EQ(5u, result->NextSafeToBreakOffset(3));
  EXPECT_EQ(5u, result->NextSafeToBreakOffset(4));
  EXPECT_EQ(5u, result->NextSafeToBreakOffset(5));

  EXPECT_EQ(0u, result->PreviousSafeToBreakOffset(0));
  EXPECT_EQ(0u, result->PreviousSafeToBreakOffset(1));
  EXPECT_EQ(0u, result->PreviousSafeToBreakOffset(2));
  EXPECT_EQ(0u, result->PreviousSafeToBreakOffset(3));
  EXPECT_EQ(0u, result->PreviousSafeToBreakOffset(4));
  EXPECT_EQ(5u, result->PreviousSafeToBreakOffset(5));
}

// TODO(layout-dev): Expand RTL test coverage and add tests for mixed
// directionality strings.

// Test when some characters are missing in |runs_|.
TEST_P(ShapeParameterTest, SafeToBreakMissingRun) {
  TextDirection direction = GetParam();
  const ShapeResult* result = CreateMissingRunResult(direction);
#if DCHECK_IS_ON()
  result->CheckConsistency();
#endif

  EXPECT_EQ(2u, result->StartIndex());
  EXPECT_EQ(10u, result->EndIndex());

  EXPECT_EQ(2u, result->NextSafeToBreakOffset(2));
  EXPECT_EQ(3u, result->NextSafeToBreakOffset(3));
  EXPECT_EQ(4u, result->NextSafeToBreakOffset(4));
  EXPECT_EQ(6u, result->NextSafeToBreakOffset(5));
  EXPECT_EQ(8u, result->NextSafeToBreakOffset(6));
  EXPECT_EQ(8u, result->NextSafeToBreakOffset(7));
  EXPECT_EQ(8u, result->NextSafeToBreakOffset(8));
  EXPECT_EQ(10u, result->NextSafeToBreakOffset(9));

  EXPECT_EQ(2u, result->PreviousSafeToBreakOffset(2));
  EXPECT_EQ(3u, result->PreviousSafeToBreakOffset(3));
  EXPECT_EQ(4u, result->PreviousSafeToBreakOffset(4));
  EXPECT_EQ(4u, result->PreviousSafeToBreakOffset(5));
  EXPECT_EQ(6u, result->PreviousSafeToBreakOffset(6));
  EXPECT_EQ(6u, result->PreviousSafeToBreakOffset(7));
  EXPECT_EQ(8u, result->PreviousSafeToBreakOffset(8));
  EXPECT_EQ(8u, result->PreviousSafeToBreakOffset(9));
}

TEST_P(ShapeParameterTest, CopyRangeMissingRun) {
  TextDirection direction = GetParam();
  const ShapeResult* result = CreateMissingRunResult(direction);

  // 6 and 7 are missing but NumCharacters() should be 4.
  const ShapeResult* sub = result->SubRange(5, 9);
  EXPECT_EQ(sub->StartIndex(), 5u);
  EXPECT_EQ(sub->EndIndex(), 9u);
  EXPECT_EQ(sub->NumCharacters(), 4u);

  // The end is missing.
  sub = result->SubRange(5, 7);
  EXPECT_EQ(sub->StartIndex(), 5u);
  EXPECT_EQ(sub->EndIndex(), 7u);
  EXPECT_EQ(sub->NumCharacters(), 2u);

  // The start is missing.
  sub = result->SubRange(7, 9);
  EXPECT_EQ(sub->StartIndex(), 7u);
  EXPECT_EQ(sub->EndIndex(), 9u);
  EXPECT_EQ(sub->NumCharacters(), 2u);
}

TEST_P(ShapeParameterTest, CopyRangeNoRuns) {
  TextDirection direction = GetParam();
  const ShapeResult* result =
      MakeGarbageCollected<ShapeResult>(0, 2, direction);

  const ShapeResult* sub0 = result->SubRange(0, 1);
  EXPECT_EQ(sub0->StartIndex(), 0u);
  EXPECT_EQ(sub0->EndIndex(), 1u);
  EXPECT_EQ(sub0->NumCharacters(), 1u);

  const ShapeResult* sub1 = result->SubRange(1, 2);
  EXPECT_EQ(sub1->StartIndex(), 1u);
  EXPECT_EQ(sub1->EndIndex(), 2u);
  EXPECT_EQ(sub1->NumCharacters(), 1u);

  HeapVector<Member<ShapeResult>> range_results;
  HeapVector<ShapeResult::ShapeRange> ranges;
  range_results.push_back(ShapeResult::CreateEmpty(*result));
  ranges.push_back(ShapeResult::ShapeRange{0, 1, range_results[0].Get()});
  result->CopyRanges(ranges.data(), ranges.size());
  for (wtf_size_t i = 0; i < ranges.size(); ++i) {
    const ShapeResult::ShapeRange& range = ranges[i];
    const ShapeResult& range_result = *range_results[i];
    EXPECT_EQ(range_result.StartIndex(), range.start);
    EXPECT_EQ(range_result.EndIndex(), range.end);
    EXPECT_EQ(range_result.NumCharacters(), range.end - range.start);
  }
}

TEST_P(ShapeParameterTest, ShapeResultViewMissingRun) {
  TextDirection direction = GetParam();
  const ShapeResult* result = CreateMissingRunResult(direction);

  // 6 and 7 are missing but NumCharacters() should be 4.
  ShapeResultView* view = ShapeResultView::Create(result, 5, 9);
  EXPECT_EQ(view->StartIndex(), 5u);
  EXPECT_EQ(view->EndIndex(), 9u);
  EXPECT_EQ(view->NumCharacters(), 4u);

  // The end is missing.
  view = ShapeResultView::Create(result, 5, 7);
  EXPECT_EQ(view->StartIndex(), 5u);
  EXPECT_EQ(view->EndIndex(), 7u);
  EXPECT_EQ(view->NumCharacters(), 2u);

  // The start is missing.
  view = ShapeResultView::Create(result, 7, 9);
  EXPECT_EQ(view->StartIndex(), 7u);
  EXPECT_EQ(view->EndIndex(), 9u);
  EXPECT_EQ(view->NumCharacters(), 2u);
}

// Call this to ensure your test string has some kerning going on.
static bool KerningIsHappening(const FontDescription& font_description,
                               TextDirection direction,
                               const String& str) {
  FontDescription no_kern = font_description;
  no_kern.SetKerning(FontDescription::kNoneKerning);

  FontDescription kern = font_description;
  kern.SetKerning(FontDescription::kAutoKerning);

  Font* font_no_kern = MakeGarbageCollected<Font>(no_kern);
  Font* font_kern = MakeGarbageCollected<Font>(kern);

  HarfBuzzShaper shaper(str);

  const ShapeResult* result_no_kern = shaper.Shape(font_no_kern, direction);
  const ShapeResult* result_kern = shaper.Shape(font_kern, direction);

  for (wtf_size_t i = 0; i < str.length(); ++i) {
    if (result_no_kern->PositionForOffset(i) !=
        result_kern->PositionForOffset(i))
      return true;
  }
  return false;
}

TEST_F(HarfBuzzShaperTest, KerningIsHappeningWorks) {
  EXPECT_TRUE(
      KerningIsHappening(font_description, TextDirection::kLtr, u"AVOID"));
  EXPECT_FALSE(
      KerningIsHappening(font_description, TextDirection::kLtr, u"NOID"));

  // We won't kern vertically with the default font.
  font_description.SetOrientation(FontOrientation::kVerticalUpright);

  EXPECT_FALSE(
      KerningIsHappening(font_description, TextDirection::kLtr, u"AVOID"));
  EXPECT_FALSE(
      KerningIsHappening(font_description, TextDirection::kLtr, u"NOID"));
}

TEST_F(HarfBuzzShaperTest,
       ShapeHorizontalWithoutSubpixelPositionWithoutKerningIsRounded) {
  Font* font = MakeGarbageCollected<Font>(font_description);
  ScopedSubpixelOverride subpixel_override(false);

  String string(u"NOID");
  TextDirection direction = TextDirection::kLtr;
  ASSERT_FALSE(KerningIsHappening(font_description, direction, string));

  HarfBuzzShaper shaper(string);
  const ShapeResult* result = shaper.Shape(font, direction);

  for (wtf_size_t i = 0; i < string.length(); ++i) {
    float position = result->PositionForOffset(i);
    EXPECT_EQ(round(position), position)
        << "Position not rounded at offset " << i;
  }
}

#if BUILDFLAG(IS_ANDROID)
#define MAYBE_ShapeHorizontalWithSubpixelPositionWithoutKerningIsNotRounded \
  DISABLED_ShapeHorizontalWithSubpixelPositionWithoutKerningIsNotRounded
#else
#define MAYBE_ShapeHorizontalWithSubpixelPositionWithoutKerningIsNotRounded \
  ShapeHorizontalWithSubpixelPositionWithoutKerningIsNotRounded
#endif
TEST_F(HarfBuzzShaperTest,
       MAYBE_ShapeHorizontalWithSubpixelPositionWithoutKerningIsNotRounded) {
  Font* font = MakeGarbageCollected<Font>(font_description);
  ScopedSubpixelOverride subpixel_override(true);

  String string(u"NOID");
  TextDirection direction = TextDirection::kLtr;
  ASSERT_FALSE(KerningIsHappening(font_description, direction, string));

  HarfBuzzShaper shaper(string);
  const ShapeResult* result = shaper.Shape(font, direction);

  for (wtf_size_t i = 0; i < string.length(); ++i) {
    float position = result->PositionForOffset(i);
    if (round(position) != position)
      return;
  }

  EXPECT_TRUE(false) << "No unrounded positions found";
}

TEST_F(HarfBuzzShaperTest,
       ShapeHorizontalWithoutSubpixelPositionWithKerningIsRounded) {
  ScopedSubpixelOverride subpixel_override(false);

  // The verification whether a particular shaping routine is performing
  // kerning can be flaky when subpixel if OFF - see KerningIsHappening().
  // For instance, if the position of a character is say `7.55` with subpixel
  // ON, it gets rounded to `8` with subpixel position OFF, and the comparison
  // in KerningIsHappening() fails, although kerning is effectively happening.
  //
  // Hence, this test leverages the uses of a particular font (Arial) where the
  // result is reliable cross platform (linux, mac, ios, etc).
  //
  // [1] RoundHarfBuzzPosition() @harfbuzz_shaper.cc
  FontDescription font_description_copy(font_description);
  font_description_copy.SetFamily(
      FontFamily(font_family_names::kArial, FontFamily::Type::kFamilyName));
  Font* font = MakeGarbageCollected<Font>(font_description_copy);

  String string(u"AVOID");
  TextDirection direction = TextDirection::kLtr;
  ASSERT_TRUE(KerningIsHappening(font_description_copy, direction, string));

  HarfBuzzShaper shaper(string);
  const ShapeResult* result = shaper.Shape(font, direction);

  for (wtf_size_t i = 0; i < string.length(); ++i) {
    float position = result->PositionForOffset(i);
    EXPECT_EQ(round(position), position)
        << "Position not rounded at offset " << i;
  }
}

#if BUILDFLAG(IS_ANDROID)
#define MAYBE_ShapeHorizontalWithSubpixelPositionWithKerningIsNotRounded \
  DISABLED_ShapeHorizontalWithSubpixelPositionWithKerningIsNotRounded
#else
#define MAYBE_ShapeHorizontalWithSubpixelPositionWithKerningIsNotRounded \
  ShapeHorizontalWithSubpixelPositionWithKerningIsNotRounded
#endif
TEST_F(HarfBuzzShaperTest,
       MAYBE_ShapeHorizontalWithSubpixelPositionWithKerningIsNotRounded) {
  Font* font = MakeGarbageCollected<Font>(font_description);
  ScopedSubpixelOverride subpixel_override(true);

  String string(u"AVOID");
  TextDirection direction = TextDirection::kLtr;
  ASSERT_TRUE(KerningIsHappening(font_description, direction, string));

  HarfBuzzShaper shaper(string);
  const ShapeResult* result = shaper.Shape(font, direction);

  for (wtf_size_t i = 0; i < string.length(); ++i) {
    float position = result->PositionForOffset(i);
    if (round(position) != position)
      return;
  }

  EXPECT_TRUE(false) << "No unrounded positions found";
}

TEST_F(HarfBuzzShaperTest, ShapeVerticalWithoutSubpixelPositionIsRounded) {
  ScopedSubpixelOverride subpixel_override(false);

  font_description.SetOrientation(FontOrientation::kVerticalUpright);
  Font* font = MakeGarbageCollected<Font>(font_description);

  String string(u"\u65E5\u65E5\u65E5");
  TextDirection direction = TextDirection::kLtr;

  HarfBuzzShaper shaper(string);
  const ShapeResult* result = shaper.Shape(font, direction);

  for (wtf_size_t i = 0; i < string.length(); ++i) {
    float position = result->PositionForOffset(i);
    EXPECT_EQ(round(position), position)
        << "Position not rounded at offset " << i;
  }
}

TEST_F(HarfBuzzShaperTest, ShapeVerticalWithSubpixelPositionIsRounded) {
  ScopedSubpixelOverride subpixel_override(true);

  font_description.SetOrientation(FontOrientation::kVerticalUpright);
  Font* font = MakeGarbageCollected<Font>(font_description);

  String string(u"\u65E5\u65E5\u65E5");
  TextDirection direction = TextDirection::kLtr;

  HarfBuzzShaper shaper(string);
  const ShapeResult* result = shaper.Shape(font, direction);

  // Vertical text is never subpixel positioned.
  for (wtf_size_t i = 0; i < string.length(); ++i) {
    float position = result->PositionForOffset(i);
    EXPECT_EQ(round(position), position)
        << "Position not rounded at offset " << i;
  }
}

// https://crbug.com/1255482
TEST_F(HarfBuzzShaperTest, OverlyLongGraphemeCluster) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  // Letter 'e' with 35000 diacritics, followed by letter 'X'
  StringBuilder builder;
  builder.Append('e');
  for (wtf_size_t i = 0; i < 35000; ++i) {
    builder.Append(uchar::kCombiningAcuteAccent);
  }
  builder.Append('X');
  String string = builder.ReleaseString();

  HarfBuzzShaper shaper(string);
  const ShapeResult* result = shaper.Shape(font, TextDirection::kLtr);
  Vector<ShapeResultRunData> runs = ShapeResultRunData::Get(result);

  ASSERT_EQ(2u, runs.size());

  // The first run contains a glyph 'é' with 32767 diacritic glyphs, reaching
  // the maximum allowed number of glyphs per run. The remaining 2232
  // diacritics are abandoned.
  EXPECT_EQ(0u, runs[0].start_index);
  EXPECT_EQ(35001u, runs[0].num_characters);
  EXPECT_EQ(32768u, runs[0].num_glyphs);

  // The second run consists of a single glyph 'X'.
  EXPECT_EQ(35001u, runs[1].start_index);
  EXPECT_EQ(1u, runs[1].num_characters);
  EXPECT_EQ(1u, runs[1].num_glyphs);
}

// HarfBuzz should not swap the ordering for some fonts.
//
// In general, for cluster levels 0 and 1, if clusters are not in ascending
// order (either LTR or RTL based on buffer direction), then it is a bug that
// needs to be fixed.
// https://github.com/harfbuzz/harfbuzz/issues/3553 crbug.com/1319078
TEST_F(HarfBuzzShaperTest, UnorderedClusterIndex) {
  // The first two characters may be swapped, producing [1, 0].
  // U+1DDE COMBINING LATIN LETTER SMALL CAPITAL L
  // U+A74A LATIN CAPITAL LETTER O WITH LONG STROKE OVERLAY
  String string(u"\u1DDE\uA74A");

  // The symptom was found on Mac, but it may occur on other platforms.
  // Setting the font family is not strictly necessary as fonts automatically
  // fallback, but it helps keeping the whole string in a run (i.e., shapes
  // surrounding characters with the same font.)
  font_description.SetFamily(
      FontFamily(AtomicString("Geneva"), FontFamily::Type::kFamilyName));
  Font* font = MakeGarbageCollected<Font>(font_description);

  HarfBuzzShaper shaper(string);
  const ShapeResult* result = shaper.Shape(font, TextDirection::kLtr);
#if DCHECK_IS_ON()
  result->CheckConsistency();
#endif
  Vector<ShapeResultRunData> runs = ShapeResultRunData::Get(result);
  EXPECT_GE(runs.size(), 1u);
}

TEST_F(HarfBuzzShaperTest, ShapeNullAndEmptyStrings) {
  Font* font = MakeGarbageCollected<Font>(font_description);

  // Null String (e.g. constructed from a nullptr base::span).
  {
    HarfBuzzShaper shaper{String()};
    const ShapeResult* result = shaper.Shape(font, TextDirection::kLtr);
    EXPECT_EQ(0u, result->StartIndex());
    EXPECT_EQ(0u, result->NumCharacters());
    EXPECT_EQ(0u, TestInfo(result)->NumberOfRunsForTesting());

    RunSegmenter::RunSegmenterRange empty_range = {
        0, 0, USCRIPT_LATIN, OrientationIterator::RenderOrientation::kKeep,
        FontFallbackPriority::kText};
    result = shaper.Shape(font, TextDirection::kLtr, 0, 0, empty_range);
    EXPECT_EQ(0u, result->NumCharacters());
    EXPECT_EQ(0u, TestInfo(result)->NumberOfRunsForTesting());

    Vector<RunSegmenter::RunSegmenterRange> ranges{empty_range};
    result = shaper.Shape(font, TextDirection::kLtr, 0, 0, ranges);
    EXPECT_EQ(0u, result->NumCharacters());
    EXPECT_EQ(0u, TestInfo(result)->NumberOfRunsForTesting());

    const SimpleFontData* primary_font = font->PrimaryFont();
    ASSERT_TRUE(primary_font);
    HarfBuzzShaper::GlyphDataList glyphs;
    shaper.GetGlyphData(*primary_font, font_description.LocaleOrDefault(),
                        USCRIPT_LATIN, /*is_horizontal=*/true,
                        TextDirection::kLtr, glyphs);
    EXPECT_TRUE(glyphs.empty());
  }

  // Empty 8-bit and 16-bit strings.
  for (String empty_string : {String(""), To16Bit("")}) {
    HarfBuzzShaper shaper(empty_string);
    const ShapeResult* result = shaper.Shape(font, TextDirection::kLtr);
    EXPECT_EQ(0u, result->StartIndex());
    EXPECT_EQ(0u, result->NumCharacters());
    EXPECT_EQ(0u, TestInfo(result)->NumberOfRunsForTesting());
  }

  // Zero-length subrange inside a non-empty 16-bit string.
  {
    HarfBuzzShaper shaper(To16Bit("hello"));
    const ShapeResult* result = shaper.Shape(font, TextDirection::kLtr, 2, 2);
    EXPECT_EQ(2u, result->StartIndex());
    EXPECT_EQ(0u, result->NumCharacters());
    EXPECT_EQ(0u, TestInfo(result)->NumberOfRunsForTesting());
  }
}

namespace {

class FakeIftFont final : public CustomFontData {
 public:
  explicit FakeIftFont(bool extension_succeeds)
      : extension_succeeds_(extension_succeeds) {}

  // The text of each subset extension the shaper requested, in request order.
  const Vector<String>& ExtensionRequests() const {
    return extension_requests_;
  }

  // The feature tags of each subset extension the shaper requested, in request
  // order.
  const Vector<Vector<FontFeatureTag>>& FeatureTagRequests() const {
    return feature_tag_requests_;
  }

  // The font data the shaper reports for runs shaped with this font. Set by
  // `HarfBuzzShaperIftTest::AddFont`.
  const SimpleFontData* FontData() const { return font_data_.Get(); }
  void SetFontData(const SimpleFontData* font_data) { font_data_ = font_data; }

  // CustomFontData:
  bool IsIftFont() const override { return true; }
  bool IftRequireSubset(
      const StringView& text,
      base::span<const FontFeatureTag> feature_tags) const override {
    extension_requests_.push_back(text.ToString());
    feature_tag_requests_.emplace_back(feature_tags);
    return extension_succeeds_;
  }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(font_data_);
    CustomFontData::Trace(visitor);
  }

 private:
  const bool extension_succeeds_;
  // `IftRequireSubset` is const, but recording what it was asked for is the
  // whole point of this fake.
  mutable Vector<String> extension_requests_;
  mutable Vector<Vector<FontFeatureTag>> feature_tag_requests_;
  Member<const SimpleFontData> font_data_;
};

class IftTestFontSelector final : public FontSelector {
 public:
  SimpleFontData* AddFont(const FontDescription& font_description,
                          const AtomicString& family_name,
                          const String& font_path,
                          CustomFontData* custom_font_data,
                          const ResolvedFontFeatures& resolved_features = {}) {
    std::optional<Vector<char>> data = test::ReadFromFile(font_path);
    CHECK(data);
    String ots_parse_message;
    FontCustomPlatformData* custom_platform_data =
        FontCustomPlatformData::Create(base::as_byte_span(*data),
                                       ots_parse_message);
    CHECK(custom_platform_data) << ots_parse_message;
    FontSelectionCapabilities normal_capabilities(
        {kNormalWidthValue, kNormalWidthValue},
        {kNormalSlopeValue, kNormalSlopeValue},
        {kNormalWeightValue, kNormalWeightValue});
    const FontPlatformData* platform_data =
        custom_platform_data->GetFontPlatformData(
            font_description.EffectiveFontSize(),
            font_description.AdjustedSpecifiedSize(), false, false, false,
            font_description.GetFontSelectionRequest(), normal_capabilities,
            font_description.FontOpticalSizing(),
            font_description.TextRendering(), resolved_features,
            font_description.Orientation());
    auto* font_data =
        MakeGarbageCollected<SimpleFontData>(platform_data, custom_font_data);
    fonts_.Set(family_name, font_data);
    return font_data;
  }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(fonts_);
    FontSelector::Trace(visitor);
  }

  FontData* GetFontData(const FontDescription&,
                        const FontFamily& font_family) override {
    auto it = fonts_.find(font_family.FamilyName());
    return it != fonts_.end() ? it->value.Get() : nullptr;
  }

  void WillUseFontData(const FontDescription&,
                       const FontFamily&,
                       const String&) override {}
  void WillUseRange(const FontDescription&,
                    const AtomicString&,
                    const FontDataForRangeSet&) override {}
  void FontCacheInvalidated() override {}
  void ReportNotDefGlyph() const override {}
  ExecutionContext* GetExecutionContext() const override { return nullptr; }
  FontFaceCache* GetFontFaceCache() override { return nullptr; }
  void RegisterForInvalidationCallbacks(FontSelectorClient*) override {}
  void UnregisterForInvalidationCallbacks(FontSelectorClient*) override {}
  bool IsPlatformFamilyMatchAvailable(const FontDescription&,
                                      const FontFamily&) override {
    return false;
  }

 private:
  HeapHashMap<AtomicString, Member<SimpleFontData>> fonts_;
};

HeapVector<Member<const SimpleFontData>> GetRunFonts(
    const ShapeResult* result) {
  HeapVector<ShapeResult::RunFontData> run_font_data;
  result->GetRunFontData(&run_font_data);
  HeapVector<Member<const SimpleFontData>> fonts;
  for (const auto& run : run_font_data) {
    fonts.push_back(run.font_data_);
  }
  return fonts;
}

class HarfBuzzShaperIftTest : public HarfBuzzShaperTest {
 protected:
  // Test data fonts, named for the character coverage the tests rely on.
  static constexpr char kFontCoveringA[] = "roboto-ift.ttf";
  static constexpr char kFontCoveringAB[] = "Ahem.woff";

  // U+FDD0 is a noncharacter, so FontCache skips platform font fallback for it.
  // Neither the test font nor the last-resort fallback font has a glyph for it.
  const String unmappable_text_{u"\uFDD0"};

  // Appends a font family backed by `font_path` to the font-family list.
  // Returns the font, whose subset extension requests succeed or fail
  // according to `extension_succeeds`.
  FakeIftFont& AddFont(const char* family_name,
                       const char* font_path,
                       bool extension_succeeds,
                       const ResolvedFontFeatures& resolved_features = {}) {
    auto* font = MakeGarbageCollected<FakeIftFont>(extension_succeeds);
    font->SetFontData(selector_->AddFont(
        font_description, AtomicString(family_name),
        test::PlatformTestDataPath(font_path), font, resolved_features));
    family_names_.push_back(AtomicString(family_name));
    return *font;
  }

  // Creates a font whose fallback chain is the fonts added by `AddFont`, in
  // the order they were added, followed by the system fallback fonts.
  Font* CreateFont() {
    CHECK(!family_names_.empty());
    scoped_refptr<SharedFontFamily> tail;
    for (wtf_size_t i = family_names_.size(); i-- > 1u;) {
      tail = SharedFontFamily::Create(
          family_names_[i], FontFamily::Type::kFamilyName, std::move(tail));
    }
    font_description.SetFamily(FontFamily(
        family_names_.front(), FontFamily::Type::kFamilyName, std::move(tail)));
    return MakeGarbageCollected<Font>(font_description, selector_);
  }

 private:
  Persistent<IftTestFontSelector> selector_ =
      MakeGarbageCollected<IftTestFontSelector>();
  Vector<AtomicString> family_names_;
};

}  // namespace

TEST_F(HarfBuzzShaperIftTest, ShapesWithPrimaryFontWhenExtensionSucceeds) {
  ScopedIncrementalFontTransferForTest scoped_ift(true);
  FakeIftFont& primary =
      AddFont("PrimaryFont", kFontCoveringA, /*extension_succeeds=*/true);
  FakeIftFont& fallback =
      AddFont("FallbackFont", kFontCoveringAB, /*extension_succeeds=*/true);

  Font* font = CreateFont();
  HarfBuzzShaper shaper("a");
  const ShapeResult* result = shaper.Shape(font, TextDirection::kLtr);

  // The primary font covers 'a' and extends successfully, so it shapes the
  // text and the rest of the chain is never reached.
  EXPECT_THAT(primary.ExtensionRequests(), ElementsAre("a"));
  EXPECT_THAT(fallback.ExtensionRequests(), IsEmpty());
  EXPECT_THAT(GetRunFonts(result), ElementsAre(primary.FontData()));
}

TEST_F(HarfBuzzShaperIftTest, SkipsFontWhoseExtensionFails) {
  ScopedIncrementalFontTransferForTest scoped_ift(true);
  FakeIftFont& primary =
      AddFont("PrimaryFont", kFontCoveringA, /*extension_succeeds=*/false);
  FakeIftFont& fallback =
      AddFont("FallbackFont", kFontCoveringAB, /*extension_succeeds=*/true);

  // Without this, shaping could move to the fallback font because the primary
  // font has no glyph, which is not the behavior under test.
  ASSERT_TRUE(primary.FontData()->GlyphForCharacter('a'));

  Font* font = CreateFont();
  HarfBuzzShaper shaper("a");
  const ShapeResult* result = shaper.Shape(font, TextDirection::kLtr);

  // The primary font covers 'a', but it cannot be extended to serve it yet, so
  // shaping moves on to the fallback font.
  EXPECT_THAT(primary.ExtensionRequests(), ElementsAre("a"));
  EXPECT_THAT(fallback.ExtensionRequests(), ElementsAre("a"));
  EXPECT_THAT(GetRunFonts(result), ElementsAre(fallback.FontData()));
}

TEST_F(HarfBuzzShaperIftTest, RequestsExtensionOnlyForTheTextEachFontShapes) {
  ScopedIncrementalFontTransferForTest scoped_ift(true);
  FakeIftFont& primary =
      AddFont("PrimaryFont", kFontCoveringA, /*extension_succeeds=*/true);
  FakeIftFont& fallback =
      AddFont("FallbackFont", kFontCoveringAB, /*extension_succeeds=*/true);

  Font* font = CreateFont();
  HarfBuzzShaper shaper("ab");
  const ShapeResult* result = shaper.Shape(font, TextDirection::kLtr);

  // The primary font is asked for the whole run before shaping reveals that it
  // has no glyph for 'b'. The fallback font is then asked only for 'b', the
  // part it is actually going to shape.
  EXPECT_THAT(primary.ExtensionRequests(), ElementsAre("ab"));
  EXPECT_THAT(fallback.ExtensionRequests(), ElementsAre("b"));
  EXPECT_THAT(GetRunFonts(result),
              ElementsAre(primary.FontData(), fallback.FontData()));
}

TEST_F(HarfBuzzShaperIftTest, RequestsNoExtensionWhenFeatureIsDisabled) {
  ScopedIncrementalFontTransferForTest scoped_ift(false);
  // Same setup as `SkipsFontWhoseExtensionFails`, which shapes with the
  // fallback font.
  FakeIftFont& primary =
      AddFont("PrimaryFont", kFontCoveringA, /*extension_succeeds=*/false);
  FakeIftFont& fallback =
      AddFont("FallbackFont", kFontCoveringAB, /*extension_succeeds=*/true);

  Font* font = CreateFont();
  HarfBuzzShaper shaper("a");
  const ShapeResult* result = shaper.Shape(font, TextDirection::kLtr);

  // With the feature disabled the shaper never asks, so the failing extension
  // does not move shaping off the primary font.
  EXPECT_THAT(primary.ExtensionRequests(), IsEmpty());
  EXPECT_THAT(fallback.ExtensionRequests(), IsEmpty());
  EXPECT_THAT(GetRunFonts(result), ElementsAre(primary.FontData()));
}

TEST_F(HarfBuzzShaperIftTest, ShapesWithLastFontEvenWhenExtensionFails) {
  ScopedIncrementalFontTransferForTest scoped_ift(true);
  FakeIftFont& primary =
      AddFont("PrimaryFont", kFontCoveringA, /*extension_succeeds=*/false);

  Font* font = CreateFont();
  HarfBuzzShaper shaper(unmappable_text_);
  const ShapeResult* result = shaper.Shape(font, TextDirection::kLtr);

  // The noncharacter bypasses system fallback. The shaper exhausts the font
  // list and the last-resort fallback, then returns to the primary font to
  // render .notdef with. Extension fails there a second time, but as the last
  // font to shape it is used anyway: dropping the text is not an option.
  EXPECT_THAT(primary.ExtensionRequests(),
              ElementsAre(unmappable_text_, unmappable_text_));
  EXPECT_THAT(GetRunFonts(result), ElementsAre(primary.FontData()));
}

TEST_F(HarfBuzzShaperIftTest, FeatureSettingsEnableDisableAndLastWins) {
  ScopedIncrementalFontTransferForTest scoped_ift(true);
  font_description.SetKerning(FontDescription::kNoneKerning);
  scoped_refptr<FontFeatureSettings> settings = FontFeatureSettings::Create();
  // Enable `ss01`, disable `smcp` via last-wins, re-enable `kern` via
  // last-wins, and enable `salt` with non-boolean value 2.
  settings->Append(FontFeature(AtomicString("ss01"), 1));
  settings->Append(FontFeature(AtomicString("smcp"), 1));
  settings->Append(FontFeature(AtomicString("smcp"), 0));
  settings->Append(FontFeature(AtomicString("kern"), 1));
  settings->Append(FontFeature(AtomicString("salt"), 2));
  font_description.SetFeatureSettings(settings);

  FakeIftFont& primary =
      AddFont("PrimaryFont", kFontCoveringA, /*extension_succeeds=*/true);

  Font* font = CreateFont();
  HarfBuzzShaper shaper("a");
  shaper.Shape(font, TextDirection::kLtr);

  ASSERT_EQ(primary.FeatureTagRequests().size(), 1u);
  const Vector<FontFeatureTag>& tags = primary.FeatureTagRequests()[0];
  EXPECT_THAT(tags, testing::IsSupersetOf({
                        FontFeatureTag('s', 's', '0', '1'),
                        FontFeatureTag('k', 'e', 'r', 'n'),
                        FontFeatureTag('s', 'a', 'l', 't'),
                    }));
  EXPECT_THAT(tags, testing::Not(
                        testing::Contains(FontFeatureTag('s', 'm', 'c', 'p'))));
}

TEST_F(HarfBuzzShaperIftTest, RequestsHighLevelCssFontVariantFeatures) {
  ScopedIncrementalFontTransferForTest scoped_ift(true);
  FontDescription::VariantLigatures ligatures;
  ligatures.discretionary = FontDescription::kEnabledLigaturesState;
  ligatures.historical = FontDescription::kEnabledLigaturesState;
  font_description.SetVariantLigatures(ligatures);
  FontVariantNumeric numeric;
  numeric.SetNumericFigure(FontVariantNumeric::kOldstyleNums);
  numeric.SetNumericSpacing(FontVariantNumeric::kTabularNums);
  numeric.SetNumericFraction(FontVariantNumeric::kDiagonalFractions);
  numeric.SetOrdinal(FontVariantNumeric::kOrdinalOn);
  numeric.SetSlashedZero(FontVariantNumeric::kSlashedZeroOn);
  font_description.SetVariantNumeric(numeric);
  FontVariantEastAsian east_asian;
  east_asian.SetForm(FontVariantEastAsian::kJis04);
  east_asian.SetWidth(FontVariantEastAsian::kFullWidth);
  east_asian.SetRuby(true);
  font_description.SetVariantEastAsian(east_asian);
  font_description.SetVariantPosition(FontDescription::kSuperVariantPosition);
  font_description.SetWidthVariant(FontWidthVariant::kHalf);

  FakeIftFont& primary =
      AddFont("PrimaryFont", kFontCoveringA, /*extension_succeeds=*/true);

  Font* font = CreateFont();
  HarfBuzzShaper shaper("a");
  shaper.Shape(font, TextDirection::kLtr);

  ASSERT_EQ(primary.FeatureTagRequests().size(), 1u);
  EXPECT_THAT(primary.FeatureTagRequests()[0],
              testing::IsSupersetOf({
                  FontFeatureTag('d', 'l', 'i', 'g'),
                  FontFeatureTag('h', 'l', 'i', 'g'),
                  FontFeatureTag('o', 'n', 'u', 'm'),
                  FontFeatureTag('t', 'n', 'u', 'm'),
                  FontFeatureTag('f', 'r', 'a', 'c'),
                  FontFeatureTag('o', 'r', 'd', 'n'),
                  FontFeatureTag('z', 'e', 'r', 'o'),
                  FontFeatureTag('j', 'p', '0', '4'),
                  FontFeatureTag('f', 'w', 'i', 'd'),
                  FontFeatureTag('r', 'u', 'b', 'y'),
                  FontFeatureTag('s', 'u', 'p', 's'),
                  FontFeatureTag('h', 'w', 'i', 'd'),
              }));
}

TEST_F(HarfBuzzShaperIftTest, ResolvedFeaturesAndPrecedence) {
  ScopedIncrementalFontTransferForTest scoped_ift(true);
  // `ResolvedFeatures` has lower precedence than CSS `font-feature-settings`.
  scoped_refptr<FontFeatureSettings> settings = FontFeatureSettings::Create();
  settings->Append(FontFeature(AtomicString("ss02"), 0));
  settings->Append(FontFeature(AtomicString("ss03"), 1));
  font_description.SetFeatureSettings(settings);

  ResolvedFontFeatures resolved = {
      FontFeatureValue{{'s', 's', '0', '1'}, 1},
      FontFeatureValue{{'s', 's', '0', '2'}, 1},
      FontFeatureValue{{'s', 's', '0', '3'}, 0},
  };
  FakeIftFont& primary = AddFont("PrimaryFont", kFontCoveringA,
                                 /*extension_succeeds=*/true, resolved);

  Font* font = CreateFont();
  HarfBuzzShaper shaper("a");
  shaper.Shape(font, TextDirection::kLtr);

  ASSERT_EQ(primary.FeatureTagRequests().size(), 1u);
  const Vector<FontFeatureTag>& tags = primary.FeatureTagRequests()[0];
  EXPECT_THAT(tags, testing::IsSupersetOf({
                        FontFeatureTag('s', 's', '0', '1'),
                        FontFeatureTag('s', 's', '0', '3'),
                    }));
  EXPECT_THAT(tags, testing::Not(
                        testing::Contains(FontFeatureTag('s', 's', '0', '2'))));
}

#if BUILDFLAG(ENABLE_HARFRUST)
TEST_F(HarfBuzzShaperTest, RuntimeSwitchBetweenHarfBuzzAndHarfRust) {
  FontDescription::VariantLigatures ligatures;
  ligatures.common = FontDescription::kEnabledLigaturesState;
  ligatures.discretionary = FontDescription::kEnabledLigaturesState;

  // Exercise HarfBuzzFace/HarfBuzzFontCache, PooledHarfBuzzBuffer, and
  // LayoutLocale language handles across runtime toggles.
  Persistent<Font> megalopolis = blink::test::CreateTestFont(
      AtomicString("MEgalopolis"),
      blink::test::PlatformTestDataPath(
          "third_party/MEgalopolis/MEgalopolisExtra.woff"),
      16, &ligatures, FontVariantEmoji::kNormal, [](FontDescription* desc) {
        desc->SetLocale(LayoutLocale::Get(AtomicString("en-US")));
      });

  FontDescription ja_desc = font_description;
  ja_desc.SetLocale(LayoutLocale::Get(AtomicString("ja")));
  Persistent<Font> locale_font = MakeGarbageCollected<Font>(ja_desc);

  String text(u"ffi RADDAYoVaDD");
  HarfBuzzShaper shaper(text);

  Vector<ShapeResultTestGlyphInfo> hb_glyphs;
  float hb_width = 0;
  Vector<wtf_size_t> hb_safe_breaks;
  {
    ScopedHarfRustShapingForTest scoped_off(false);
    const ShapeResult* hb_result =
        shaper.Shape(megalopolis.Get(), TextDirection::kLtr);
    hb_width = hb_result->Width();
    ComputeGlyphResults(*hb_result, &hb_glyphs);
    for (wtf_size_t i = 0; i <= text.length(); ++i) {
      hb_safe_breaks.push_back(hb_result->NextSafeToBreakOffset(i));
    }
    // Also exercise locale language lookup under HarfBuzz.
    EXPECT_TRUE(shaper.Shape(locale_font.Get(), TextDirection::kLtr));
  }

  {
    ScopedHarfRustShapingForTest scoped_on(true);
    const ShapeResult* hr_result =
        shaper.Shape(megalopolis.Get(), TextDirection::kLtr);
    EXPECT_FLOAT_EQ(hb_width, hr_result->Width());

    Vector<ShapeResultTestGlyphInfo> hr_glyphs;
    ComputeGlyphResults(*hr_result, &hr_glyphs);
    ASSERT_EQ(hb_glyphs.size(), hr_glyphs.size());
    EXPECT_TRUE(
        CompareResultGlyphs(hr_glyphs, hb_glyphs, 0u, hb_glyphs.size()));

    for (wtf_size_t i = 0; i <= text.length(); ++i) {
      EXPECT_EQ(hb_safe_breaks[i], hr_result->NextSafeToBreakOffset(i)) << i;
    }
    // Exercise the same LayoutLocale instance under HarfRust.
    EXPECT_TRUE(shaper.Shape(locale_font.Get(), TextDirection::kLtr));
  }

  // Toggle back to HarfBuzz and force Oilpan GC while HarfRustShaping is false
  // to verify HarfRust handles cached during the inner scope are destroyed
  // with the matching backend destructor.
  {
    ScopedHarfRustShapingForTest scoped_off(false);
    megalopolis.Clear();
    ThreadState::Current()->CollectAllGarbageForTesting();
    EXPECT_TRUE(shaper.Shape(locale_font.Get(), TextDirection::kLtr));
  }
}
#endif  // BUILDFLAG(ENABLE_HARFRUST)

}  // namespace blink
