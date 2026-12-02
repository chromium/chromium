/*
 * Copyright (c) 2012 Google Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "third_party/blink/renderer/platform/fonts/shaping/harfbuzz_face.h"

#include <memory>

#include "base/containers/span.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/no_destructor.h"
#include "build/build_config.h"
#include "build/buildflag.h"
#include "third_party/blink/renderer/platform/fonts/buildflags.h"
#include "third_party/blink/renderer/platform/fonts/font_cache.h"
#include "third_party/blink/renderer/platform/fonts/font_global_context.h"
#include "third_party/blink/renderer/platform/fonts/font_platform_data.h"
#include "third_party/blink/renderer/platform/fonts/opentype/color_table_lookup.h"
#include "third_party/blink/renderer/platform/fonts/shaping/harfbuzz_face_from_typeface.h"
#include "third_party/blink/renderer/platform/fonts/shaping/harfbuzz_font_cache.h"
#include "third_party/blink/renderer/platform/fonts/shaping/harfbuzz_font_data.h"
#include "third_party/blink/renderer/platform/fonts/shaping/harfbuzz_shaper.h"
#include "third_party/blink/renderer/platform/fonts/shaping/hb_shim.h"
#include "third_party/blink/renderer/platform/fonts/shaping/variation_selector_mode.h"
#include "third_party/blink/renderer/platform/fonts/simple_font_data.h"
#include "third_party/blink/renderer/platform/fonts/skia/skia_text_metrics.h"
#include "third_party/blink/renderer/platform/fonts/unicode_range_set.h"
#include "third_party/blink/renderer/platform/resolution_units.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/text/character.h"
#include "third_party/blink/renderer/platform/wtf/hash_map.h"
#include "third_party/blink/renderer/platform/wtf/math_extras.h"
#include "third_party/blink/renderer/platform/wtf/text/character_names.h"
#include "third_party/blink/renderer/platform/wtf/thread_specific.h"
#include "third_party/blink/renderer/platform/wtf/wtf.h"
#include "third_party/skia/include/core/SkData.h"
#include "third_party/skia/include/core/SkPaint.h"
#include "third_party/skia/include/core/SkPath.h"
#include "third_party/skia/include/core/SkPoint.h"
#include "third_party/skia/include/core/SkRect.h"
#include "third_party/skia/include/core/SkTypeface.h"

namespace blink {

HarfBuzzFace::HarfBuzzFace(const FontPlatformData* platform_data,
                           uint64_t unique_id)
    : platform_data_(platform_data),
      harfbuzz_font_data_(FontGlobalContext::GetHarfBuzzFontCache().GetOrCreate(
          unique_id,
          platform_data)) {}

void HarfBuzzFace::Trace(Visitor* visitor) const {
  visitor->Trace(platform_data_);
  visitor->Trace(harfbuzz_font_data_);
}

bool HarfBuzzFace::IsHarfRust() const {
  return harfbuzz_font_data_->is_harfrust_;
}

void HarfBuzzFace::SetVariationSelectorMode(VariationSelectorMode value) {
  harfbuzz_font_data_->SetVariationSelectorMode(value);
}

namespace {

template <bool kUseHarfRust>
struct BackendTraits;

template <>
struct BackendTraits<false> {
  using Font = hb_font_t;
  using Face = hb_face_t;
  using Blob = hb_blob_t;
  using FontFuncs = hb_font_funcs_t;
  using GlyphExtents = hb_glyph_extents_t;

  ALWAYS_INLINE static Font* font_get_parent(Font* font) {
    return hb_font_get_parent(font);
  }
  ALWAYS_INLINE static hb_bool_t font_get_variation_glyph(
      Font* font,
      hb_codepoint_t unicode,
      hb_codepoint_t variation_selector,
      hb_codepoint_t* glyph) {
    return hb_font_get_variation_glyph(font, unicode, variation_selector,
                                       glyph);
  }
  ALWAYS_INLINE static hb_bool_t font_get_nominal_glyph(Font* font,
                                                        hb_codepoint_t unicode,
                                                        hb_codepoint_t* glyph) {
    return hb_font_get_nominal_glyph(font, unicode, glyph);
  }
  ALWAYS_INLINE static unsigned int font_get_nominal_glyphs(
      Font* font,
      unsigned int count,
      const hb_codepoint_t* first_unicode,
      unsigned int unicode_stride,
      hb_codepoint_t* first_glyph,
      unsigned int glyph_stride) {
    return hb_font_get_nominal_glyphs(
        font, count, first_unicode, unicode_stride, first_glyph, glyph_stride);
  }
  static FontFuncs* font_funcs_create() { return hb_font_funcs_create(); }
  static void font_funcs_destroy(FontFuncs* ffuncs) {
    hb_font_funcs_destroy(ffuncs);
  }
  static void font_funcs_make_immutable(FontFuncs* ffuncs) {
    hb_font_funcs_make_immutable(ffuncs);
  }
  static void font_funcs_set_glyph_h_advance_func(
      FontFuncs* ffuncs,
      hb_font_get_glyph_h_advance_func_t func) {
    hb_font_funcs_set_glyph_h_advance_func(ffuncs, func, nullptr, nullptr);
  }
  static void font_funcs_set_glyph_h_advances_func(
      FontFuncs* ffuncs,
      hb_font_get_glyph_h_advances_func_t func) {
    hb_font_funcs_set_glyph_h_advances_func(ffuncs, func, nullptr, nullptr);
  }
  static void font_funcs_set_variation_glyph_func(
      FontFuncs* ffuncs,
      hb_font_get_variation_glyph_func_t func) {
    hb_font_funcs_set_variation_glyph_func(ffuncs, func, nullptr, nullptr);
  }
  static void font_funcs_set_nominal_glyph_func(
      FontFuncs* ffuncs,
      hb_font_get_nominal_glyph_func_t func) {
    hb_font_funcs_set_nominal_glyph_func(ffuncs, func, nullptr, nullptr);
  }
  static void font_funcs_set_nominal_glyphs_func(
      FontFuncs* ffuncs,
      hb_font_get_nominal_glyphs_func_t func) {
    hb_font_funcs_set_nominal_glyphs_func(ffuncs, func, nullptr, nullptr);
  }
  static void font_funcs_set_glyph_v_advance_func(
      FontFuncs* ffuncs,
      hb_font_get_glyph_v_advance_func_t func) {
    hb_font_funcs_set_glyph_v_advance_func(ffuncs, func, nullptr, nullptr);
  }
  static void font_funcs_set_glyph_v_origin_func(
      FontFuncs* ffuncs,
      hb_font_get_glyph_v_origin_func_t func) {
    hb_font_funcs_set_glyph_v_origin_func(ffuncs, func, nullptr, nullptr);
  }
  static void font_funcs_set_glyph_extents_func(
      FontFuncs* ffuncs,
      hb_font_get_glyph_extents_func_t func) {
    hb_font_funcs_set_glyph_extents_func(ffuncs, func, nullptr, nullptr);
  }
  static Blob* blob_create_readonly(const char* data,
                                    unsigned int length,
                                    void* user_data,
                                    hb_destroy_func_t destroy) {
    return hb_blob_create(data, length, HB_MEMORY_MODE_READONLY, user_data,
                          destroy);
  }
  static Blob* blob_create_writable(char* data,
                                    unsigned int length,
                                    void* user_data,
                                    hb_destroy_func_t destroy) {
    return hb_blob_create(data, length, HB_MEMORY_MODE_WRITABLE, user_data,
                          destroy);
  }
};

template <>
struct BackendTraits<true> {
  using Font = hr_font_t;
  using Face = hr_face_t;
  using Blob = hr_blob_t;
  using FontFuncs = hr_font_funcs_t;
  using GlyphExtents = hr_glyph_extents_t;

  ALWAYS_INLINE static Font* font_get_parent(Font* font) {
    return hr_font_get_parent(font);
  }
  ALWAYS_INLINE static hb_bool_t font_get_variation_glyph(
      Font* font,
      hb_codepoint_t unicode,
      hb_codepoint_t variation_selector,
      hb_codepoint_t* glyph) {
    return hr_font_get_variation_glyph(font, unicode, variation_selector,
                                       glyph);
  }
  ALWAYS_INLINE static hb_bool_t font_get_nominal_glyph(Font* font,
                                                        hb_codepoint_t unicode,
                                                        hb_codepoint_t* glyph) {
    return hr_font_get_nominal_glyph(font, unicode, glyph);
  }
  ALWAYS_INLINE static unsigned int font_get_nominal_glyphs(
      Font* font,
      unsigned int count,
      const hb_codepoint_t* first_unicode,
      unsigned int unicode_stride,
      hb_codepoint_t* first_glyph,
      unsigned int glyph_stride) {
    return hr_font_get_nominal_glyphs(
        font, count, first_unicode, unicode_stride, first_glyph, glyph_stride);
  }
  static FontFuncs* font_funcs_create() { return hr_font_funcs_create(); }
  static void font_funcs_destroy(FontFuncs* ffuncs) {
    hr_font_funcs_destroy(ffuncs);
  }
  static void font_funcs_make_immutable(FontFuncs* ffuncs) {
    hr_font_funcs_make_immutable(ffuncs);
  }
  static void font_funcs_set_glyph_h_advance_func(
      FontFuncs* ffuncs,
      hr_font_get_glyph_advance_func_t func) {
    hr_font_funcs_set_glyph_h_advance_func(ffuncs, func, nullptr, nullptr);
  }
  static void font_funcs_set_glyph_h_advances_func(
      FontFuncs* ffuncs,
      hr_font_get_glyph_h_advances_func_t func) {
    hr_font_funcs_set_glyph_h_advances_func(ffuncs, func, nullptr, nullptr);
  }
  static void font_funcs_set_variation_glyph_func(
      FontFuncs* ffuncs,
      hr_font_get_variation_glyph_func_t func) {
    hr_font_funcs_set_variation_glyph_func(ffuncs, func, nullptr, nullptr);
  }
  static void font_funcs_set_nominal_glyph_func(
      FontFuncs* ffuncs,
      hr_font_get_nominal_glyph_func_t func) {
    hr_font_funcs_set_nominal_glyph_func(ffuncs, func, nullptr, nullptr);
  }
  static void font_funcs_set_nominal_glyphs_func(
      FontFuncs* ffuncs,
      hr_font_get_nominal_glyphs_func_t func) {
    hr_font_funcs_set_nominal_glyphs_func(ffuncs, func, nullptr, nullptr);
  }
  static void font_funcs_set_glyph_v_advance_func(
      FontFuncs* ffuncs,
      hr_font_get_glyph_advance_func_t func) {
    hr_font_funcs_set_glyph_v_advance_func(ffuncs, func, nullptr, nullptr);
  }
  static void font_funcs_set_glyph_v_origin_func(
      FontFuncs* ffuncs,
      hr_font_get_glyph_origin_func_t func) {
    hr_font_funcs_set_glyph_v_origin_func(ffuncs, func, nullptr, nullptr);
  }
  static void font_funcs_set_glyph_extents_func(
      FontFuncs* ffuncs,
      hr_font_get_glyph_extents_func_t func) {
    hr_font_funcs_set_glyph_extents_func(ffuncs, func, nullptr, nullptr);
  }
  static Blob* blob_create_readonly(const char* data,
                                    unsigned int length,
                                    void* user_data,
                                    hr_destroy_func_t destroy) {
    return hr_blob_create(data, length, HR_MEMORY_MODE_READONLY, user_data,
                          destroy);
  }
  static Blob* blob_create_writable(char* data,
                                    unsigned int length,
                                    void* user_data,
                                    hr_destroy_func_t destroy) {
    return hr_blob_create(data, length, HR_MEMORY_MODE_WRITABLE, user_data,
                          destroy);
  }
};

template <bool kUseHarfRust>
struct FontCallbacks {
  using Traits = BackendTraits<kUseHarfRust>;
  using Font = typename Traits::Font;
  using GlyphExtents = typename Traits::GlyphExtents;

  static hb_bool_t GetGlyph(Font* hb_font,
                            void* font_data,
                            hb_codepoint_t unicode,
                            hb_codepoint_t variation_selector,
                            hb_codepoint_t* glyph,
                            void* user_data) {
    HarfBuzzFontData* hb_font_data =
        reinterpret_cast<HarfBuzzFontData*>(font_data);

    CHECK(hb_font_data);
    if (hb_font_data->range_set_ &&
        !hb_font_data->range_set_->Contains(unicode)) {
      return false;
    }

    // If the system fonts do not have a glyph coverage for line separator
    // (0x2028) or paragraph separator (0x2029), missing glyph would be
    // displayed in Chrome instead. If the system font has l-sep and p-sep
    // symbols for the 0x2028 and 0x2029 codepoints, they will be displayed, see
    // https://crbug.com/550275. To prevent that, we are replacing line and
    // paragraph separators with space, as it is said in unicode specification,
    // compare: https://www.unicode.org/faq/unsup_char.html#2.
    if (unicode == uchar::kLineSeparator ||
        unicode == uchar::kParagraphSeparator) {
      unicode = uchar::kSpace;
    }

    bool consider_variation_selector = false;
    bool is_variation_sequence = false;

    // TODO(https://crbug.com/396607232): The special casing for system fonts
    // below can be removed if we ship our own emoji fonts.
    // Emoji System Fonts on Mac, Win and Android either do not have cmap 14
    // subtable or it does not include all emojis from their cmap table. We use
    // cmap 14 subtable to identify whether there is a colored (emoji
    // presentation) or a monochromatic (text presentation) glyph in the
    // font. This may lead to the cases when we will not be able to get the
    // glyph ID for the requested variation sequence using fallback system font
    // and will continue the second shaping fallback list pass ignoring
    // variation selectors and may end up using web font with wrong emoji
    // presentation instead of using system font with the correct presentation.
    // To prevent that once we reached system fallback fonts, we can ignore
    // emoji variation selectors since we will get the font with the correct
    // presentation relying on FontFallbackPriority in
    // `FontCache::PlatformFallbackFontForCharacter`.
    VariationSelectorMode variation_selector_mode =
        hb_font_data->GetVariationSelectorMode();
    if (!ShouldIgnoreVariationSelector(variation_selector_mode) &&
        unicode::IsUnicodeVariationSelector(variation_selector) &&
        unicode::IsVariationSequence(unicode, variation_selector)) {
      is_variation_sequence = true;
      consider_variation_selector = true;
    } else if (UseFontVariantEmojiVariationSelector(variation_selector_mode) &&
               unicode::IsEmoji(unicode)) {
      consider_variation_selector = true;
    }

    bool text_presentation_requested = false;
    bool emoji_presentation_requested = false;

    // Variation sequences are a special case because we want to distinguish
    // between the cases when we found a glyph for the whole variation sequence
    // in cmap format 14 subtable and when we found only a base character of the
    // variation sequence. In the latter case we set the glyph value to
    // `kUnmatchedVsGlyphId`.
    if (consider_variation_selector) {
      if (!is_variation_sequence) {
        if (variation_selector_mode == VariationSelectorMode::kForce15 ||
            (variation_selector_mode ==
                 VariationSelectorMode::kUseUnicodeDefaultPresentation &&
             unicode::IsEmojiTextDefault(unicode))) {
          variation_selector = uchar::kVariationSelector15;
        } else if (variation_selector_mode == VariationSelectorMode::kForce16 ||
                   (variation_selector_mode ==
                        VariationSelectorMode::kUseUnicodeDefaultPresentation &&
                    unicode::IsEmojiEmojiDefault(unicode))) {
          variation_selector = uchar::kVariationSelector16;
        }
      }

      text_presentation_requested =
          (variation_selector == uchar::kVariationSelector15);
      emoji_presentation_requested =
          (variation_selector == uchar::kVariationSelector16);

      hb_bool_t hb_has_vs_glyph = Traits::font_get_variation_glyph(
          Traits::font_get_parent(hb_font), unicode, variation_selector, glyph);
      if (hb_has_vs_glyph) {
        // Found a glyph for variation sequence, no need to look for a base
        // character, can just return.
        return true;
      }
      // Unable to find a glyph for variation sequence, now we need to look
      // for a glyph for the base character from variation sequence.
      variation_selector = 0;
    }

    // Unlike HarfBuzz's `hb_font_get_glyph()`, `harfrust_capi`'s
    // `hr_font_get_glyph()` falls back to `hr_font_get_nominal_glyph()` when
    // `variation_selector` is non-zero and has no cmap format 14 entry.
    // Dispatch explicitly to preserve HarfBuzz's `hb_font_get_glyph()` behavior
    // so non-cmap-14 variation sequences (such as Mongolian FVS handled by
    // GSUB) are not collapsed to the base glyph.
    //
    // See https://github.com/harfbuzz/harfrust/issues/672 .
    hb_bool_t hb_has_base_glyph =
        variation_selector
            ? Traits::font_get_variation_glyph(Traits::font_get_parent(hb_font),
                                               unicode, variation_selector,
                                               glyph)
            : Traits::font_get_nominal_glyph(Traits::font_get_parent(hb_font),
                                             unicode, glyph);

    if (consider_variation_selector && hb_has_base_glyph) {
      // Unable to find a glyph for variation sequence, but found a glyph for
      // the base character from variation sequence ignoring variation selector.
      // We use `TypefaceHasAnySupportedColorTable` to check whether a typeface
      // has colored table and based on that we make an assumption whether a
      // font has a colored or monochromatic glyph for base character from
      // variation sequence. We set `glyph` to `kUnmatchedVsGlyphId` only when
      // font has a wrong presentation for base character.
      if (text_presentation_requested || emoji_presentation_requested) {
        SkTypeface* typeface = hb_font_data->font_.getTypeface();
        // TODO(https://bugs.skia.org/374078818): Ideally we also want to check
        // weather the base codepoint is present in the found color table,
        // requested API from Skia.
        bool has_color_table =
            ColorTableLookup::TypefaceHasAnySupportedColorTable(typeface);
        if ((has_color_table && text_presentation_requested) ||
            (!has_color_table && emoji_presentation_requested)) {
          *glyph = kUnmatchedVsGlyphId;
        }
      } else {
        *glyph = kUnmatchedVsGlyphId;
      }
    }

// MacOS CoreText API synthesizes GlyphID for several unicode codepoints,
// for example, hyphens and separators for some fonts. HarfBuzz does not
// synthesize such glyphs, and as it's not found from the last resort font, we
// end up with displaying tofu, see https://crbug.com/1267606 for details.
// Chrome uses Times as last resort fallback font and in Times the only visible
// synthesizing characters are hyphen (0x2010) and non-breaking hyphen (0x2011).
// For performance reasons, we limit this fallback lookup to the specific
// missing glyphs for hyphens and only to Mac OS, where we're facing this issue.
#if BUILDFLAG(IS_APPLE)
    if (!hb_has_base_glyph) {
      SkTypeface* typeface = hb_font_data->font_.getTypeface();
      if (!typeface) {
        return false;
      }
      if (unicode == uchar::kHyphen || unicode == uchar::kNonBreakingHyphen) {
        SkGlyphID sk_glyph_id = typeface->unicharToGlyph(unicode);
        *glyph = sk_glyph_id;
        return sk_glyph_id;
      }
    }
#endif
    return hb_has_base_glyph;
  }

  static hb_bool_t GetNominalGlyph(Font* hb_font,
                                   void* font_data,
                                   hb_codepoint_t unicode,
                                   hb_codepoint_t* glyph,
                                   void* user_data) {
    return GetGlyph(hb_font, font_data, unicode, 0, glyph, user_data);
  }

  static unsigned int GetNominalGlyphs(Font* hb_font,
                                       void* font_data,
                                       unsigned int count,
                                       const hb_codepoint_t* first_unicode,
                                       unsigned int unicode_stride,
                                       hb_codepoint_t* first_glyph,
                                       unsigned int glyph_stride,
                                       void* user_data) {
    HarfBuzzFontData* hb_font_data =
        reinterpret_cast<HarfBuzzFontData*>(font_data);
    CHECK(hb_font_data);

    auto resolve_nominal_glyphs =
        [&](wtf_size_t start, const UnicodeRangeSet* range_set = nullptr)
            __attribute__((always_inline)) {
              UNSAFE_BUFFERS({
                for (wtf_size_t i = start; i < count; ++i) {
                  hb_codepoint_t u = *reinterpret_cast<const hb_codepoint_t*>(
                      reinterpret_cast<const char*>(first_unicode) +
                      i * unicode_stride);
                  if (range_set && !range_set->Contains(u)) {
                    return i;
                  }
                  hb_codepoint_t* g = reinterpret_cast<hb_codepoint_t*>(
                      reinterpret_cast<char*>(first_glyph) + i * glyph_stride);
                  if (!GetGlyph(hb_font, font_data, u, 0, g, user_data)) {
                    return i;
                  }
                }
              });
              return count;
            };

    if (hb_font_data->range_set_) {
      return resolve_nominal_glyphs(0, hb_font_data->range_set_);
    }

    VariationSelectorMode variation_selector_mode =
        hb_font_data->GetVariationSelectorMode();
    if (UseFontVariantEmojiVariationSelector(variation_selector_mode)) {
      return resolve_nominal_glyphs(0);
    }

    wtf_size_t done = Traits::font_get_nominal_glyphs(
        Traits::font_get_parent(hb_font), count, first_unicode, unicode_stride,
        first_glyph, glyph_stride);

#if BUILDFLAG(IS_APPLE)
    if (done < count) {
      UNSAFE_BUFFERS({
        const hb_codepoint_t u = *reinterpret_cast<const hb_codepoint_t*>(
            reinterpret_cast<const char*>(first_unicode) +
            done * unicode_stride);
        if (u == uchar::kHyphen || u == uchar::kNonBreakingHyphen ||
            u == uchar::kLineSeparator || u == uchar::kParagraphSeparator) {
          return resolve_nominal_glyphs(done);
        }
      });
    }
#endif

    return done;
  }

  static hb_position_t GetGlyphHorizontalAdvance(Font* hb_font,
                                                 void* font_data,
                                                 hb_codepoint_t glyph,
                                                 void* user_data) {
    HarfBuzzFontData* hb_font_data =
        reinterpret_cast<HarfBuzzFontData*>(font_data);
    hb_position_t advance = 0;
    SkFontGetGlyphWidthForHarfBuzz(hb_font_data->EnsureStrikeRef(),
                                   hb_font_data->font_.isSubpixel(), glyph,
                                   &advance);
    return advance;
  }

  static void GetGlyphHorizontalAdvances(Font* font,
                                         void* font_data,
                                         unsigned count,
                                         const hb_codepoint_t* first_glyph,
                                         unsigned int glyph_stride,
                                         hb_position_t* first_advance,
                                         unsigned int advance_stride,
                                         void* user_data) {
    HarfBuzzFontData* hb_font_data =
        reinterpret_cast<HarfBuzzFontData*>(font_data);
    CHECK_EQ(glyph_stride % 4, 0u);
    CHECK_EQ(advance_stride % 4, 0u);
    SkFontGetGlyphWidthForHarfBuzz(hb_font_data->EnsureStrikeRef(),
                                   hb_font_data->font_.isSubpixel(), count,
                                   first_glyph, glyph_stride / 4, first_advance,
                                   advance_stride / 4);
  }

  static hb_bool_t GetGlyphVerticalOrigin(Font* hb_font,
                                          void* font_data,
                                          hb_codepoint_t glyph,
                                          hb_position_t* x,
                                          hb_position_t* y,
                                          void* user_data) {
    HarfBuzzFontData* hb_font_data =
        reinterpret_cast<HarfBuzzFontData*>(font_data);
    OpenTypeVerticalData* vertical_data = hb_font_data->VerticalData();
    if (!vertical_data) {
      return false;
    }

    float result[] = {0, 0};
    Glyph the_glyph = glyph;
    vertical_data->GetVerticalTranslationsForGlyphs(
        hb_font_data->font_, base::span_from_ref(the_glyph), result);
    *x = SkiaScalarToHarfBuzzPosition(-result[0]);
    *y = SkiaScalarToHarfBuzzPosition(-result[1]);
    return true;
  }

  static hb_position_t GetGlyphVerticalAdvance(Font* hb_font,
                                               void* font_data,
                                               hb_codepoint_t glyph,
                                               void* user_data) {
    HarfBuzzFontData* hb_font_data =
        reinterpret_cast<HarfBuzzFontData*>(font_data);
    OpenTypeVerticalData* vertical_data = hb_font_data->VerticalData();
    if (!vertical_data) {
      return SkiaScalarToHarfBuzzPosition(hb_font_data->height_fallback_);
    }

    Glyph the_glyph = glyph;
    float advance_height = -vertical_data->AdvanceHeight(the_glyph);
    return SkiaScalarToHarfBuzzPosition(SkFloatToScalar(advance_height));
  }

  static hb_bool_t GetGlyphExtents(Font* hb_font,
                                   void* font_data,
                                   hb_codepoint_t glyph,
                                   GlyphExtents* extents,
                                   void* user_data) {
    HarfBuzzFontData* hb_font_data =
        reinterpret_cast<HarfBuzzFontData*>(font_data);

    SkFontGetGlyphExtentsForHarfBuzz(
        hb_font_data->font_, glyph,
        reinterpret_cast<hb_glyph_extents_t*>(extents));
    return true;
  }
};

}  // namespace

static inline bool TableHasSpace(hb_shim::Face* face,
                                 hb_shim::Set* glyphs,
                                 hb_tag_t tag,
                                 hb_codepoint_t space) {
  wtf_size_t count = hb_shim::ot_layout_table_get_lookup_count(face, tag);
  for (wtf_size_t i = 0; i < count; ++i) {
    hb_shim::ot_layout_lookup_collect_glyphs(face, tag, i, glyphs, glyphs,
                                             glyphs, nullptr);
    if (hb_shim::set_has(glyphs, space)) {
      return true;
    }
  }
  return false;
}

static bool GetSpaceGlyph(hb_shim::Font* font, hb_codepoint_t& space) {
  return hb_shim::font_get_nominal_glyph(font, uchar::kSpace, &space);
}

bool HarfBuzzFace::HasSpaceInLigaturesOrKerning(TypesettingFeatures features) {
  DCHECK_EQ(harfbuzz_font_data_->is_harfrust_, hb_shim::IsHarfRustEnabled());
  const hb_codepoint_t kInvalidCodepoint = static_cast<hb_codepoint_t>(-1);
  hb_codepoint_t space = kInvalidCodepoint;

  hb_shim::unique_ptr<hb_shim::Set> glyphs(hb_shim::set_create());

  hb_shim::Font* unscaled_font = harfbuzz_font_data_->unscaled_font_.get();

  // Check whether computing is needed and compute for gpos/gsub.
  if (features.Has(TypesettingFeature::kKerning) &&
      harfbuzz_font_data_->space_in_gpos_ ==
          HarfBuzzFontData::SpaceGlyphInOpenTypeTables::kUnknown) {
    if (space == kInvalidCodepoint && !GetSpaceGlyph(unscaled_font, space)) {
      return false;
    }
    // Compute for gpos.
    hb_shim::Face* face = hb_shim::font_get_face(unscaled_font);
    DCHECK(face);
    harfbuzz_font_data_->space_in_gpos_ =
        hb_shim::ot_layout_has_positioning(face) &&
                TableHasSpace(face, glyphs.get(), HB_OT_TAG_GPOS, space)
            ? HarfBuzzFontData::SpaceGlyphInOpenTypeTables::kPresent
            : HarfBuzzFontData::SpaceGlyphInOpenTypeTables::kNotPresent;
  }

  hb_shim::set_clear(glyphs.get());

  if (features.Has(TypesettingFeature::kLigatures) &&
      harfbuzz_font_data_->space_in_gsub_ ==
          HarfBuzzFontData::SpaceGlyphInOpenTypeTables::kUnknown) {
    if (space == kInvalidCodepoint && !GetSpaceGlyph(unscaled_font, space)) {
      return false;
    }
    // Compute for gpos.
    hb_shim::Face* face = hb_shim::font_get_face(unscaled_font);
    DCHECK(face);
    harfbuzz_font_data_->space_in_gsub_ =
        hb_shim::ot_layout_has_substitution(face) &&
                TableHasSpace(face, glyphs.get(), HB_OT_TAG_GSUB, space)
            ? HarfBuzzFontData::SpaceGlyphInOpenTypeTables::kPresent
            : HarfBuzzFontData::SpaceGlyphInOpenTypeTables::kNotPresent;
  }

  return (features.Has(TypesettingFeature::kKerning) &&
          harfbuzz_font_data_->space_in_gpos_ ==
              HarfBuzzFontData::SpaceGlyphInOpenTypeTables::kPresent) ||
         (features.Has(TypesettingFeature::kLigatures) &&
          harfbuzz_font_data_->space_in_gsub_ ==
              HarfBuzzFontData::SpaceGlyphInOpenTypeTables::kPresent);
}

wtf_size_t HarfBuzzFace::UnitsPerEmFromHeadTable() {
  DCHECK_EQ(harfbuzz_font_data_->is_harfrust_, hb_shim::IsHarfRustEnabled());
  hb_shim::Face* face =
      hb_shim::font_get_face(harfbuzz_font_data_->unscaled_font_.get());
  return hb_shim::face_get_upem(face);
}

Glyph HarfBuzzFace::HbGlyphForCharacter(UChar32 character) {
  hb_codepoint_t glyph = 0;
  if constexpr (BUILDFLAG(ENABLE_HARFRUST)) {
    if (harfbuzz_font_data_->is_harfrust_) {
      FontCallbacks<true>::GetNominalGlyph(
          hb_shim::HandleTraits<hb_shim::Font>::ToHr(
              harfbuzz_font_data_->unscaled_font_.get()),
          harfbuzz_font_data_, character, &glyph, nullptr);
      return glyph;
    }
  }
  FontCallbacks<false>::GetNominalGlyph(
      hb_shim::HandleTraits<hb_shim::Font>::ToHb(
          harfbuzz_font_data_->unscaled_font_.get()),
      harfbuzz_font_data_, character, &glyph, nullptr);
  return glyph;
}

hb_codepoint_t HarfBuzzFace::HarfBuzzGetGlyphForTesting(
    UChar32 character,
    UChar32 variation_selector) {
  hb_codepoint_t glyph = 0;
  if constexpr (BUILDFLAG(ENABLE_HARFRUST)) {
    if (harfbuzz_font_data_->is_harfrust_) {
      FontCallbacks<true>::GetGlyph(
          hb_shim::HandleTraits<hb_shim::Font>::ToHr(
              harfbuzz_font_data_->unscaled_font_.get()),
          harfbuzz_font_data_, character, variation_selector, &glyph, nullptr);
      return glyph;
    }
  }
  FontCallbacks<false>::GetGlyph(hb_shim::HandleTraits<hb_shim::Font>::ToHb(
                                     harfbuzz_font_data_->unscaled_font_.get()),
                                 harfbuzz_font_data_, character,
                                 variation_selector, &glyph, nullptr);
  return glyph;
}

bool HarfBuzzFace::ShouldSubpixelPosition() {
  return harfbuzz_font_data_->font_.isSubpixel();
}

namespace {

// `HarfBuzzSkiaFontFuncs` is shared `hb_font_funcs_t`/`hr_font_funcs_t`s among
// threads for calculating horizontal advances functions.
template <bool kUseHarfRust>
class HarfBuzzSkiaFontFuncs final {
 public:
  using Traits = BackendTraits<kUseHarfRust>;
  using Callbacks = FontCallbacks<kUseHarfRust>;
  using FontFuncs = typename Traits::FontFuncs;

  static HarfBuzzSkiaFontFuncs& Get() {
    static base::NoDestructor<HarfBuzzSkiaFontFuncs> shared_hb_funcs;
    return *shared_hb_funcs;
  }

  HarfBuzzSkiaFontFuncs() = default;

#if BUILDFLAG(IS_APPLE)
  ~HarfBuzzSkiaFontFuncs() {
    Traits::font_funcs_destroy(hb_font_funcs_skia_advances_);
    Traits::font_funcs_destroy(hb_font_funcs_harfbuzz_advances_);
  }

  FontFuncs* GetFunctions(SkTypeface* typeface) {
    bool has_trak = false;
    bool has_sbix = false;

    const int num_tags = typeface->countTables();

    Vector<SkFontTableTag> tags(num_tags);

    const int returned_tags = typeface->readTableTags(tags);
    DCHECK_EQ(num_tags, returned_tags);

    for (auto& tag : tags) {
      if (tag == SkSetFourByteTag('t', 'r', 'a', 'k')) {
        has_trak = true;
      }
      if (tag == SkSetFourByteTag('s', 'b', 'i', 'x')) {
        has_sbix = true;
      }
    }

    return has_trak && !has_sbix ? hb_font_funcs_harfbuzz_advances_
                                 : hb_font_funcs_skia_advances_;
  }
#else
  ~HarfBuzzSkiaFontFuncs() {
    Traits::font_funcs_destroy(hb_font_funcs_skia_advances_);
  }

  FontFuncs* GetFunctions(SkTypeface*) { return hb_font_funcs_skia_advances_; }
#endif

  HarfBuzzSkiaFontFuncs(const HarfBuzzSkiaFontFuncs&) = delete;
  HarfBuzzSkiaFontFuncs(HarfBuzzSkiaFontFuncs&&) = delete;

  HarfBuzzSkiaFontFuncs& operator=(const HarfBuzzSkiaFontFuncs&) = delete;
  HarfBuzzSkiaFontFuncs& operator=(HarfBuzzSkiaFontFuncs&&) = delete;

 private:
  enum HorizontalAdvanceSource {
    kSkiaHorizontalAdvances,
#if BUILDFLAG(IS_APPLE)
    kHarfBuzzHorizontalAdvances,
#endif
  };

  static FontFuncs* CreateFontFunctions(
      HorizontalAdvanceSource advance_source) {
    FontFuncs* funcs = Traits::font_funcs_create();

    if (advance_source == kSkiaHorizontalAdvances) {
      Traits::font_funcs_set_glyph_h_advance_func(
          funcs, Callbacks::GetGlyphHorizontalAdvance);
      Traits::font_funcs_set_glyph_h_advances_func(
          funcs, Callbacks::GetGlyphHorizontalAdvances);
    }
    Traits::font_funcs_set_variation_glyph_func(funcs, Callbacks::GetGlyph);
    Traits::font_funcs_set_nominal_glyph_func(funcs,
                                              Callbacks::GetNominalGlyph);
    Traits::font_funcs_set_nominal_glyphs_func(funcs,
                                               Callbacks::GetNominalGlyphs);
    // TODO(crbug.com/899718): Replace vertical metrics callbacks with
    // HarfBuzz VORG/VMTX internal implementation by deregistering those.
    Traits::font_funcs_set_glyph_v_advance_func(
        funcs, Callbacks::GetGlyphVerticalAdvance);
    Traits::font_funcs_set_glyph_v_origin_func(
        funcs, Callbacks::GetGlyphVerticalOrigin);
    Traits::font_funcs_set_glyph_extents_func(funcs,
                                              Callbacks::GetGlyphExtents);

    Traits::font_funcs_make_immutable(funcs);
    return funcs;
  }

  // UnprotectedInReleaseForPerformance: Based on analysis of Speedometer 3
  // (font shaping).
  const raw_ptr<FontFuncs,
                UnprotectedInReleaseForPerformance | DanglingUntriaged>
      hb_font_funcs_skia_advances_ =
          CreateFontFunctions(kSkiaHorizontalAdvances);
#if BUILDFLAG(IS_APPLE)
  const raw_ptr<FontFuncs,
                UnprotectedInReleaseForPerformance | DanglingUntriaged>
      hb_font_funcs_harfbuzz_advances_ =
          CreateFontFunctions(kHarfBuzzHorizontalAdvances);
#endif
};

template <bool kUseHarfRust>
typename BackendTraits<kUseHarfRust>::Blob* HarfBuzzSkiaGetTable(
    typename BackendTraits<kUseHarfRust>::Face* face,
    hb_tag_t tag,
    void* user_data) {
  SkTypeface* typeface = reinterpret_cast<SkTypeface*>(user_data);

  if (RuntimeEnabledFeatures::HarfBuzzSharedFontTablesEnabled()) {
    // Ask for the table as an SkData rather than for a copy of its bytes: a
    // typeface that can hand out its tables without copying them (CoreText and
    // DirectWrite typefaces do) then shares them with HarfBuzz, and the table
    // of a system font costs this process no memory of its own. HarfBuzz only
    // reads tables, so the blob is read-only.
    sk_sp<SkData> table = typeface->copyTableData(tag);
    if (!table || table->empty()) {
      return nullptr;
    }
    const char* data = reinterpret_cast<const char*>(table->data());
    const unsigned size = base::checked_cast<unsigned>(table->size());
    return BackendTraits<kUseHarfRust>::blob_create_readonly(
        data, size, table.release(),
        [](void* sk_data) { static_cast<SkData*>(sk_data)->unref(); });
  }

  const wtf_size_t table_size =
      base::checked_cast<wtf_size_t>(typeface->getTableSize(tag));
  if (!table_size) {
    return nullptr;
  }

  char* buffer = reinterpret_cast<char*>(Partitions::FastMalloc(
      table_size, WTF_HEAP_PROFILER_TYPE_NAME(HarfBuzzFontData)));
  if (!buffer) {
    return nullptr;
  }
  size_t actual_size = typeface->getTableData(tag, 0, table_size, buffer);
  if (table_size != actual_size) {
    Partitions::FastFree(buffer);
    return nullptr;
  }
  return BackendTraits<kUseHarfRust>::blob_create_writable(
      const_cast<char*>(buffer), table_size, buffer, Partitions::FastFree);
}

// TODO(yosin): We should move |CreateFace()| to "harfbuzz_font_cache.cc".
hb_shim::unique_ptr<hb_shim::Face> CreateFace(
    const FontPlatformData* platform_data,
    bool is_harfrust) {
  hb_shim::unique_ptr<hb_shim::Face> face;

  sk_sp<SkTypeface> typeface = sk_ref_sp(platform_data->Typeface());
  CHECK(typeface);
#if !BUILDFLAG(IS_APPLE)
  face = HbFaceFromSkTypeface(typeface);
#endif

  // Fallback to table copies if there is no in-memory access.
  if (!face) {
    if constexpr (BUILDFLAG(ENABLE_HARFRUST)) {
      if (is_harfrust) {
        face = hb_shim::unique_ptr<hb_shim::Face>(
            hb_shim::HandleTraits<hb_shim::Face>::FromHr(
                hr_face_create_for_tables(HarfBuzzSkiaGetTable<true>,
                                          typeface.get(), nullptr)),
            /*is_harfrust=*/true);
        DCHECK(face);
        return face;
      }
    }
    face = hb_shim::unique_ptr<hb_shim::Face>(
        hb_shim::HandleTraits<hb_shim::Face>::FromHb(hb_face_create_for_tables(
            HarfBuzzSkiaGetTable<false>, typeface.get(), nullptr)),
        /*is_harfrust=*/false);
  }

  DCHECK(face);
  return face;
}

HarfBuzzFontData* CreateHarfBuzzFontData(hb_shim::Face* face,
                                         SkTypeface* typeface,
                                         bool is_harfrust) {
  hb_shim::unique_ptr<hb_shim::Font> ot_font(hb_shim::font_create(face),
                                             is_harfrust);
  hb_shim::ot_font_set_funcs(ot_font.get());

  int axis_count = typeface->getVariationDesignPosition({});
  if (axis_count > 0) {
    Vector<SkFontArguments::VariationPosition::Coordinate> axis_values;
    axis_values.resize(axis_count);
    if (typeface->getVariationDesignPosition(axis_values) > 0) {
      hb_shim::font_set_variations(
          ot_font.get(), reinterpret_cast<hb_variation_t*>(axis_values.data()),
          axis_values.size());
    }
  }

  // Creating a sub font means that non-available functions
  // are found from the parent.
  hb_shim::Font* const unscaled_font =
      hb_shim::font_create_sub_font(ot_font.get());
  HarfBuzzFontData* data =
      MakeGarbageCollected<HarfBuzzFontData>(unscaled_font, is_harfrust);
  if constexpr (BUILDFLAG(ENABLE_HARFRUST)) {
    if (is_harfrust) {
      hr_font_set_funcs(
          hb_shim::HandleTraits<hb_shim::Font>::ToHr(unscaled_font),
          HarfBuzzSkiaFontFuncs<true>::Get().GetFunctions(typeface), data,
          nullptr);
      return data;
    }
  }
  hb_font_set_funcs(hb_shim::HandleTraits<hb_shim::Font>::ToHb(unscaled_font),
                    HarfBuzzSkiaFontFuncs<false>::Get().GetFunctions(typeface),
                    data, nullptr);
  return data;
}

}  // namespace

HarfBuzzFontData* HarfBuzzFontCache::GetOrCreate(
    uint64_t unique_id,
    const FontPlatformData* platform_data) {
  const bool is_harfrust = hb_shim::IsHarfRustEnabled();
  const auto& result = font_maps_[is_harfrust].insert(unique_id, nullptr);
  if (result.is_new_entry) {
    hb_shim::unique_ptr<hb_shim::Face> face =
        CreateFace(platform_data, is_harfrust);
    result.stored_value->value = CreateHarfBuzzFontData(
        face.get(), platform_data->Typeface(), is_harfrust);
  }
  return result.stored_value->value.Get();
}

static_assert(
    std::is_same<decltype(SkFontArguments::VariationPosition::Coordinate::axis),
                 decltype(hb_variation_t::tag)>::value &&
        std::is_same<
            decltype(SkFontArguments::VariationPosition::Coordinate::value),
            decltype(hb_variation_t::value)>::value &&
        sizeof(SkFontArguments::VariationPosition::Coordinate) ==
            sizeof(hb_variation_t),
    "Skia and HarfBuzz Variation parameter types must match in structure and "
    "size.");

const OpenTypeVerticalData& HarfBuzzFace::VerticalData() const {
  // Ensure `HarfBuzzFontData` and its `OpenTypeVerticalData` is up-to-date,
  // with `kPrepareForVerticalLayout`, even when this font isn't used for
  // vertical flow. See `GetScaledFont()`.
  harfbuzz_font_data_->UpdateFallbackMetricsAndScale(
      *platform_data_, HarfBuzzFace::kPrepareForVerticalLayout);
  return *harfbuzz_font_data_->VerticalData();
}

hb_shim::Font* HarfBuzzFace::GetScaledFont(
    const UnicodeRangeSet* range_set,
    VerticalLayoutCallbacks vertical_layout,
    float specified_size) const {
  DCHECK_EQ(harfbuzz_font_data_->is_harfrust_, hb_shim::IsHarfRustEnabled());
  harfbuzz_font_data_->range_set_ = range_set;
  harfbuzz_font_data_->UpdateFallbackMetricsAndScale(*platform_data_,
                                                     vertical_layout);

  int scale = SkiaScalarToHarfBuzzPosition(platform_data_->size());
  hb_shim::Font* unscaled_font = harfbuzz_font_data_->unscaled_font_.get();
  hb_shim::font_set_scale(unscaled_font, scale, scale);
  // See contended discussion in https://github.com/harfbuzz/harfbuzz/pull/1484
  // Setting ptem here is critical for HarfBuzz to know where to lookup spacing
  // offset in the AAT trak table, the unit pt in ptem here means "CoreText"
  // points. After discussion on the pull request and with Apple developers, the
  // meaning of HarfBuzz' hb_font_set_ptem API was changed to expect the
  // equivalent of CSS pixels here.
  hb_shim::font_set_ptem(unscaled_font, specified_size > 0
                                            ? specified_size
                                            : platform_data_->size());

  return unscaled_font;
}

hb_shim::Font* HarfBuzzFace::GetScaledFont() const {
  return GetScaledFont(nullptr, HarfBuzzFace::kNoVerticalLayout,
                       platform_data_->size());
}

void HarfBuzzFace::Init() {
  DCHECK(IsMainThread());
  HarfBuzzSkiaFontFuncs<false>::Get();
#if BUILDFLAG(ENABLE_HARFRUST)
  HarfBuzzSkiaFontFuncs<true>::Get();
#endif
}

}  // namespace blink
