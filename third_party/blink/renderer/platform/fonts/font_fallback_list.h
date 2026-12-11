/*
 * Copyright (C) 2006, 2010 Apple Inc. All rights reserved.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 *
 */

#ifndef THIRD_PARTY_BLINK_RENDERER_PLATFORM_FONTS_FONT_FALLBACK_LIST_H_
#define THIRD_PARTY_BLINK_RENDERER_PLATFORM_FONTS_FONT_FALLBACK_LIST_H_

#include "third_party/blink/renderer/platform/fonts/font_cache.h"
#include "third_party/blink/renderer/platform/fonts/font_selector.h"
#include "third_party/blink/renderer/platform/fonts/shaping/font_features.h"
#include "third_party/blink/renderer/platform/fonts/simple_font_data.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"
#include "third_party/blink/renderer/platform/wtf/forward.h"
#include "third_party/blink/renderer/platform/wtf/ref_counted.h"
#include "third_party/blink/renderer/platform/wtf/text/character_names.h"

namespace blink {

class Font;
class FontDescription;
class FontFallbackMap;

const int kCAllFamiliesScanned = -1;

// FontFallbackList caches FontData from FontSelector and FontCache. If font
// updates occur (e.g., @font-face rule changes, web font is loaded, etc.),
// the cached data becomes stale and hence, invalid.
class PLATFORM_EXPORT FontFallbackList
    : public GarbageCollected<FontFallbackList> {
 public:
  struct FontDataEntry {
    DISALLOW_NEW();

    void Trace(Visitor* visitor) const { visitor->Trace(font_data); }

    Member<const FontData> font_data;
    bool is_generic_family_or_last_resort = false;
  };

  struct PrimaryFontData {
    DISALLOW_NEW();

    explicit operator bool() const { return simple_font_data; }

    void Trace(Visitor* visitor) const { visitor->Trace(simple_font_data); }

    Member<const SimpleFontData> simple_font_data;
    bool is_generic_family_or_last_resort = false;
  };

  explicit FontFallbackList(FontSelector* font_selector);

  FontFallbackList(const FontFallbackList&) = delete;
  FontFallbackList& operator=(const FontFallbackList&) = delete;

  void Trace(Visitor*) const;

  // Returns whether the cached data is valid. We can use a FontFallbackList
  // only when it's valid.
  bool IsValid() const { return !is_invalid_; }

  // Called when font updates (see class comment) have made the cached data
  // invalid. Once marked, a Font object cannot reuse |this|, but have to work
  // on a new instance obtained from FontFallbackMap.
  void MarkInvalid() {
    is_invalid_ = true;
  }

  bool ShouldSkipDrawing() const;

  FontSelector* GetFontSelector() const { return font_selector_.Get(); }

  const ShapeResult& GetOrCreateEmphasisMarkShape(const Font&,
                                                  const AtomicString& mark);

  const PrimaryFontData* PrimaryFontDataWithSpace(
      const FontDescription& font_description) {
    if (!PrimarySimpleFontDataWithSpace(font_description)) {
      return nullptr;
    }
    return &cached_primary_simple_font_data_with_space_;
  }

  // Returns the cached primary font for space without triggering a FontCache
  // lookup or font load, or nullptr if not yet cached.
  const SimpleFontData* CachedPrimarySimpleFontDataWithSpace() const {
    return cached_primary_simple_font_data_with_space_.simple_font_data;
  }
  const SimpleFontData* PrimarySimpleFontDataWithSpace(
      const FontDescription& font_description) {
    if (!cached_primary_simple_font_data_with_space_) {
      cached_primary_simple_font_data_with_space_ =
          DeterminePrimarySimpleFontData(font_description, uchar::kSpace);
      DCHECK(cached_primary_simple_font_data_with_space_ ||
             missing_last_resort_font_for_test_);
    }
    return cached_primary_simple_font_data_with_space_.simple_font_data.Get();
  }
  const SimpleFontData* PrimarySimpleFontDataWithDigitZero(
      const FontDescription& font_description) {
    if (!cached_primary_simple_font_data_with_digit_zero_) {
      cached_primary_simple_font_data_with_digit_zero_ =
          DeterminePrimarySimpleFontData(font_description, uchar::kDigitZero)
              .simple_font_data;
      DCHECK(cached_primary_simple_font_data_with_digit_zero_ ||
             missing_last_resort_font_for_test_);
    }
    return cached_primary_simple_font_data_with_digit_zero_;
  }

  const SimpleFontData* PrimarySimpleFontDataWithCjkWater(
      const FontDescription& font_description) {
    if (!cached_primary_simple_font_data_with_cjk_water_) {
      cached_primary_simple_font_data_with_cjk_water_ =
          DeterminePrimarySimpleFontData(font_description, uchar::kCjkWater)
              .simple_font_data;
    }
    return cached_primary_simple_font_data_with_cjk_water_;
  }

  const SimpleFontData* PrimarySimpleFontDataForTabSize(
      const FontDescription& font_description) {
    if (!cached_primary_simple_font_data_for_tab_size_) {
      cached_primary_simple_font_data_for_tab_size_ =
          DeterminePrimarySimpleFontData(font_description, uchar::kSpace,
                                         /*should_contain_glyph=*/true)
              .simple_font_data;
      DCHECK(cached_primary_simple_font_data_for_tab_size_ ||
             missing_last_resort_font_for_test_);
    }
    return cached_primary_simple_font_data_for_tab_size_;
  }

  FontDataEntry FontDataAt(const FontDescription&, wtf_size_t index);

  base::span<const FontFeatureRange> GetFontFeatures(const FontDescription&);
  bool HasSimpleFontFeatures(const FontDescription&);

  bool CanShapeWordByWord(const FontDescription&);

  void SetCanShapeWordByWordForTesting(bool b) {
    can_shape_word_by_word_ = b;
    can_shape_word_by_word_computed_ = true;
  }

  // See Font::SimulateMissingLastResortFontForTesting.
  void SimulateMissingLastResortFontForTesting() {
    missing_last_resort_font_for_test_ = true;
    cached_primary_simple_font_data_with_space_ = PrimaryFontData();
    cached_primary_simple_font_data_with_digit_zero_ = nullptr;
    cached_primary_simple_font_data_with_cjk_water_ = nullptr;
    cached_primary_simple_font_data_for_tab_size_ = nullptr;
  }

  bool HasLoadingFallback() const { return has_loading_fallback_; }
  bool HasCustomFont() const { return has_custom_font_; }

 private:
  FontDataEntry GetFontData(const FontDescription&);

  PrimaryFontData DeterminePrimarySimpleFontData(
      const FontDescription&,
      UChar32 lookup_character = uchar::kSpace,
      bool should_contain_glyph = false);
  PrimaryFontData DeterminePrimarySimpleFontDataCore(
      const FontDescription&,
      UChar32 lookup_character = uchar::kSpace,
      bool should_contain_glyph = false);

  void ComputeFontFeatures(const FontDescription&);
  bool ComputeCanShapeWordByWord(const FontDescription&);

  HeapVector<FontDataEntry, 1> font_list_;
  PrimaryFontData cached_primary_simple_font_data_with_space_;
  Member<const SimpleFontData> cached_primary_simple_font_data_with_digit_zero_;
  Member<const SimpleFontData> cached_primary_simple_font_data_with_cjk_water_;
  Member<const SimpleFontData> cached_primary_simple_font_data_for_tab_size_;
  const Member<FontSelector> font_selector_;
  int family_index_ = 0;
  Vector<FontFeatureRange, FontFeatureRange::kInitialSize> font_features_;

  bool has_loading_fallback_ : 1 = false;
  bool has_custom_font_ : 1 = false;
  bool can_shape_word_by_word_ : 1 = false;
  bool can_shape_word_by_word_computed_ : 1 = false;
  bool is_invalid_ : 1 = false;
  bool missing_last_resort_font_for_test_ : 1 = false;
  bool is_font_features_computed_ : 1 = false;
  bool has_simple_font_features_ : 1 = false;

  // `emphasis_mark_shape_` and `emphasis_mark_text_` makes a simple cache of a
  // ShapeResult for an emphasis mark.
  // It doesn't use NGShapeCache, which stores only ShapeResults for the
  // primary font.
  Member<const ShapeResult> emphasis_mark_shape_;
  AtomicString emphasis_mark_text_;
};

}  // namespace blink

WTF_ALLOW_CLEAR_UNUSED_SLOTS_WITH_MEM_FUNCTIONS(
    blink::FontFallbackList::FontDataEntry)

#endif  // THIRD_PARTY_BLINK_RENDERER_PLATFORM_FONTS_FONT_FALLBACK_LIST_H_
