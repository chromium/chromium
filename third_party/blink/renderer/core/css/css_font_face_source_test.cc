// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/css/css_font_face_source.h"

#include <utility>

#include "base/functional/callback.h"
#include "base/test/bind.h"
#include "base/test/gtest_util.h"
#include "skia/ext/font_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/platform/fonts/font_cache_key.h"
#include "third_party/blink/renderer/platform/fonts/font_description.h"
#include "third_party/blink/renderer/platform/fonts/font_platform_data.h"
#include "third_party/blink/renderer/platform/fonts/simple_font_data.h"
#include "third_party/blink/renderer/platform/graphics/skia/skia_utils.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"

namespace blink {

class DummyFontFaceSource : public CSSFontFaceSource {
 public:
  const SimpleFontData* CreateFontData(
      const FontDescription&,
      const FontSelectionCapabilities&) override {
    return MakeGarbageCollected<SimpleFontData>(
        MakeGarbageCollected<FontPlatformData>(
            skia::DefaultTypeface(), /* name */ std::string(),
            /* text_size */ 0, /* synthetic_bold */ false,
            /* synthetic_italic */ false, TextRenderingMode::kAuto,
            ResolvedFontFeatures{}));
  }

  DummyFontFaceSource() = default;

  const SimpleFontData* GetFontDataForSize(float size) {
    FontDescription font_description;
    font_description.SetComputedSize(size);
    FontSelectionCapabilities normal_capabilities(
        {kNormalWidthValue, kNormalWidthValue},
        {kNormalSlopeValue, kNormalSlopeValue},
        {kNormalWeightValue, kNormalWeightValue});
    return GetFontData(font_description, normal_capabilities);
  }
};

namespace {

unsigned SimulateHashCalculation(float size) {
  FontDescription font_description;
  font_description.SetComputedSize(size);
  bool is_unique_match = false;
  return font_description.CacheKey(FontFaceCreationParams(), is_unique_match)
      .GetHash();
}

class CSSFontFaceSourceTest : public testing::Test {
 public:
  CSSFontFaceSourceTest() = default;

 private:
  // To destroy garbage-collected objects, we need TaskEnvironment. It prepares
  // `v8::isolate` and runs garbege collector at its destructor.
  test::TaskEnvironment task_environment_;
};

using CSSFontFaceSourceDeathTest = CSSFontFaceSourceTest;

class ReentrantFontFaceSource final : public DummyFontFaceSource {
 public:
  void SetOnCreateFontData(base::RepeatingClosure callback) {
    on_create_font_data_ = std::move(callback);
  }

  void ClearTableForTesting() { ClearTable(); }

 private:
  const SimpleFontData* CreateFontData(
      const FontDescription& font_description,
      const FontSelectionCapabilities& capabilities) override {
    if (on_create_font_data_) {
      on_create_font_data_.Run();
    }
    return DummyFontFaceSource::CreateFontData(font_description, capabilities);
  }

  base::RepeatingClosure on_create_font_data_;
};

}  // namespace

TEST_F(CSSFontFaceSourceTest, HashCollision) {
  DummyFontFaceSource* font_face_source =
      MakeGarbageCollected<DummyFontFaceSource>();

  // Even if the hash values collide, fontface cache should return different
  // value for different fonts, values determined experimentally.
  constexpr float kEqualHashesFirst = 46317;
  constexpr float kEqualHashesSecond = 67002;
  EXPECT_EQ(SimulateHashCalculation(kEqualHashesFirst),
            SimulateHashCalculation(kEqualHashesSecond));
  EXPECT_NE(font_face_source->GetFontDataForSize(kEqualHashesFirst),
            font_face_source->GetFontDataForSize(kEqualHashesSecond));
}

// Exercises the size font_data_table_ assertions in CSSFontFaceSource.
TEST_F(CSSFontFaceSourceTest, UnboundedGrowth) {
  DummyFontFaceSource* font_face_source =
      MakeGarbageCollected<DummyFontFaceSource>();
  FontDescription font_description_variable;
  FontSelectionCapabilities normal_capabilities(
      {kNormalWidthValue, kNormalWidthValue},
      {kNormalSlopeValue, kNormalSlopeValue},
      {kNormalWeightValue, kNormalWeightValue});

  // Roughly 3000 font variants.
  for (float wght = 700; wght < 705; wght += 1 / 6.f) {
    for (float wdth = 100; wdth < 125; wdth += 1 / 4.f) {
      scoped_refptr<FontVariationSettings> variation_settings =
          FontVariationSettings::Create();
      variation_settings->Append(FontVariationAxis(AtomicString("wght"), wght));
      variation_settings->Append(FontVariationAxis(AtomicString("wdth"), wdth));
      font_description_variable.SetVariationSettings(variation_settings);
      font_face_source->GetFontData(font_description_variable,
                                    normal_capabilities);
    }
  }
}

// Verifies that re-entrantly mutating `font_data_table_` during
// `CreateFontData()` hits a CHECK failure, and that disabling the kill switch
// still avoids stale bucket writes.
TEST_F(CSSFontFaceSourceDeathTest, ReentrantFontDataTableMutationCrashes) {
  auto* source = MakeGarbageCollected<ReentrantFontFaceSource>();

  source->SetOnCreateFontData(
      base::BindLambdaForTesting([&]() { source->ClearTableForTesting(); }));
  EXPECT_CHECK_DEATH_WITH(source->GetFontDataForSize(12),
                          "is_font_data_table_mutation_forbidden_");

  source->SetOnCreateFontData(
      base::BindLambdaForTesting([&]() { source->GetFontDataForSize(24); }));
  EXPECT_CHECK_DEATH_WITH(source->GetFontDataForSize(12),
                          "is_font_data_table_mutation_forbidden_");

  // With the CHECK kill switch disabled, re-entrant table clearing and
  // insertions during `CreateFontData()` still avoid dangling bucket pointers.
  ScopedFontFaceContainerMutationChecksForTest disable_checks(false);
  bool did_reenter = false;
  source->SetOnCreateFontData(base::BindLambdaForTesting([&]() {
    if (did_reenter) {
      return;
    }
    did_reenter = true;
    source->ClearTableForTesting();
    for (int i = 0; i < 32; ++i) {
      source->GetFontDataForSize(100 + i);
    }
  }));
  EXPECT_NE(source->GetFontDataForSize(12), nullptr);
}

}  // namespace blink
