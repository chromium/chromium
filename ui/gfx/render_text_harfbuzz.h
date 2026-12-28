// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_GFX_RENDER_TEXT_HARFBUZZ_H_
#define UI_GFX_RENDER_TEXT_HARFBUZZ_H_

#include <stddef.h>
#include <stdint.h>

#include <limits>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check_op.h"
#include "third_party/icu/source/common/unicode/ubidi.h"
#include "third_party/icu/source/common/unicode/uscript.h"
#include "ui/gfx/render_text.h"

namespace gfx {

class Range;
class RangeF;

namespace internal {

// Font fallback mechanism used to Shape runs (see ShapeRuns(...)).
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class ShapeRunFallback {
  FAILED = 0,
  NO_FALLBACK = 1,
  FALLBACK = 2,
  FALLBACKS = 3,
  kMaxValue = FALLBACKS
};

// Font parameters that may be common to multiple text runs within a text run
// list.
struct COMPONENT_EXPORT(GFX) TextRunFontParams {
  // The default constructor for Font is expensive, so always require that a
  // Font be provided.
  explicit TextRunFontParams(const Font& template_font);
  ~TextRunFontParams();
  TextRunFontParams(const TextRunFontParams& other);
  TextRunFontParams& operator=(const TextRunFontParams& other);
  bool operator==(const TextRunFontParams& other) const;

  // Populates |render_params|, |font_size| and |baseline_offset| based on
  // |font|.
  void ComputeRenderParamsFontSizeAndBaselineOffset();

  // Populates |font|, |skia_face|, and |render_params|. Returns false if
  // |skia_face| is nullptr. Takes |font|'s family name and rematches this
  // family and the run's weight and style properties to find a new font.
  bool SetRenderParamsRematchFont(const Font& font,
                                  const FontRenderParams& render_params);

  // Populates |font|, |skia_face|, and |render_params|. Returns false if
  // |skia_face| is nullptr. Does not perform rematching but extracts an
  // SkTypeface from the underlying PlatformFont of font. Use this method when
  // configuring the |TextRunHarfBuzz| for shaping with fallback fonts, where
  // it is important to keep the underlying font handle of platform font and
  // not perform rematching as in |SetRenderParamsRematchFont|.
  bool SetRenderParamsOverrideSkiaFaceFromFont(
      const Font& font,
      const FontRenderParams& render_params);

  struct Hash {
    size_t operator()(const TextRunFontParams& key) const;
  };

  Font font;
  sk_sp<SkTypeface> skia_face;
  FontRenderParams render_params;
  Font::Weight weight = Font::Weight::NORMAL;
  cc::PaintFlags::Style fill_style = cc::PaintFlags::kFill_Style;
  SkScalar stroke_width = 0.0f;
  int font_size = 0;
  int baseline_offset = 0;
  BaselineStyle baseline_type = BaselineStyle::kNormalBaseline;
  bool italic = false;
  bool strike = false;
  bool underline = false;
  bool heavy_underline = false;
  bool is_rtl = false;
  UBiDiLevel level = 0;
  UScriptCode script = USCRIPT_INVALID_CODE;
};

struct COMPONENT_EXPORT(GFX) TextRunHarfBuzz {
  using FontParams = TextRunFontParams;

  // Construct the run with |template_font| since determining the details of a
  // default-constructed gfx::Font is expensive, but it will always be replaced.
  explicit TextRunHarfBuzz(const Font& template_font);

  TextRunHarfBuzz(const TextRunHarfBuzz&) = delete;
  TextRunHarfBuzz& operator=(const TextRunHarfBuzz&) = delete;

  ~TextRunHarfBuzz();

  // Returns the corresponding glyph range of the given character range.
  // |range| is in text-space (0 corresponds to |GetDisplayText()[0]|). Returned
  // value is in run-space (0 corresponds to the first glyph in the run).
  Range CharRangeToGlyphRange(const Range& range) const;

  // Returns the number of missing glyphs in the shaped text run.
  size_t CountMissingGlyphs() const;

  // Writes the character and glyph ranges of the cluster containing |pos|.
  void GetClusterAt(size_t pos, Range* chars, Range* glyphs) const;

  // Returns the grapheme bounds at |text_index|. Handles multi-grapheme glyphs.
  // Returned value is the horizontal pixel span in text-space (assumes all runs
  // are on the same line). The returned range is never reversed.
  RangeF GetGraphemeBounds(RenderText* render_text, size_t text_index) const;

  // Returns the horizontal span of the given |char_range| handling grapheme
  // boundaries within glyphs. This is a wrapper around one or more calls to
  // GetGraphemeBounds(), returning a range in the same coordinate space.
  RangeF GetGraphemeSpanForCharRange(RenderText* render_text,
                                     const Range& char_range) const;

  // Returns the glyph width for the given character range. |char_range| is in
  // text-space (0 corresponds to |GetDisplayText()[0]|).
  SkScalar GetGlyphWidthForCharRange(const Range& char_range) const;

  // Parameters that are set by ShapeRunWithFont.
  struct COMPONENT_EXPORT(GFX) ShapeOutput {
    ShapeOutput();
    ~ShapeOutput();
    ShapeOutput(const ShapeOutput& other);
    ShapeOutput& operator=(const ShapeOutput& other);
    ShapeOutput(ShapeOutput&& other);
    ShapeOutput& operator=(ShapeOutput&& other);

    float width = 0.0;
    std::vector<uint16_t> glyphs;
    std::vector<SkPoint> positions;
    // Note that in the context of TextRunHarfBuzz, |glyph_to_char| is indexed
    // based off of the full string (so it is in the same domain as
    // TextRunHarfBuzz::range).
    std::vector<uint32_t> glyph_to_char;
    size_t glyph_count = 0;
    size_t missing_glyph_count = std::numeric_limits<size_t>::max();
  };

  // If |new_shape.missing_glyph_count| is less than that of |shape|, set
  // |font_params| and |shape| to the specified values.
  void UpdateFontParamsAndShape(const FontParams& new_font_params,
                                const ShapeOutput& new_shape);

  Range range;
  FontParams font_params;
  ShapeOutput shape;
  float preceding_run_widths = 0.0;
};

// Manages the list of TextRunHarfBuzz and its logical <-> visual index mapping.
class TextRunList {
 public:
  TextRunList();

  TextRunList(const TextRunList&) = delete;
  TextRunList& operator=(const TextRunList&) = delete;

  ~TextRunList();

  size_t size() const { return runs_.size(); }

  // Converts the index between logical and visual index.
  size_t visual_to_logical(size_t index) const {
    return visual_to_logical_[index];
  }
  size_t logical_to_visual(size_t index) const {
    return logical_to_visual_[index];
  }

  const std::vector<std::unique_ptr<TextRunHarfBuzz>>& runs() const {
    return runs_;
  }

  // Adds the new |run| to the run list.
  void Add(std::unique_ptr<TextRunHarfBuzz> run) {
    runs_.push_back(std::move(run));
  }

  // Reset the run list.
  void Reset();

  // Initialize the index mapping.
  void InitIndexMap();

  // Precomputes the offsets for all runs.
  void ComputePrecedingRunWidths();

  // Get the total width of runs, as if they were shown on one line.
  // Do not use this when multiline is enabled.
  float width() const { return width_; }

  // Get the run index applicable to |position| (at or preceeding |position|).
  size_t GetRunIndexAt(size_t position) const;

  // Returns true if any of the runs in the list have a missing glyph.
  bool HasMissingGlyphs() const { return MissingGlyphCount() > 0; }

  // Returns the count of all missing glyphs across all runs.
  size_t MissingGlyphCount() const {
    size_t count = 0;
    for (auto& run : runs_) {
      count += run->shape.missing_glyph_count;
    }
    return count;
  }

 private:
  // Text runs in logical order.
  std::vector<std::unique_ptr<TextRunHarfBuzz>> runs_;

  // Maps visual run indices to logical run indices and vice versa.
  std::vector<int32_t> visual_to_logical_;
  std::vector<int32_t> logical_to_visual_;

  float width_;
};

// Returns whether `text` is a single newline sequence (`\n`, `\r`, or `\r\n`).
constexpr bool IsNewline(std::u16string_view text) {
  return text == u"\n" || text == u"\r" || text == u"\r\n";
}

// Returns whether `segment` corresponds to a newline sequence in `text`.
inline bool IsNewlineSegment(std::u16string_view text,
                             const LineSegment& segment) {
  DCHECK(!segment.char_range.is_reversed());
  DCHECK_LE(segment.char_range.end(), text.length());
  return IsNewline(
      text.substr(segment.char_range.start(), segment.char_range.length()));
}

}  // namespace internal

}  // namespace gfx

#endif  // UI_GFX_RENDER_TEXT_HARFBUZZ_H_
