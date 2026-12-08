/*
 * Copyright (c) 2012 Google Inc. All rights reserved.
 * Copyright (C) 2013 BlackBerry Limited. All rights reserved.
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

#include "third_party/blink/renderer/platform/fonts/shaping/shape_result.h"

#include <algorithm>
#include <limits>
#include <memory>
#include <ranges>
#include <utility>

#include "base/memory/ptr_util.h"
#include "base/numerics/safe_conversions.h"
#include "base/types/to_address.h"
#include "build/build_config.h"
#include "third_party/blink/renderer/platform/fonts/character_range.h"
#include "third_party/blink/renderer/platform/fonts/font.h"
#include "third_party/blink/renderer/platform/fonts/shaping/glyph_bounds_accumulator.h"
#include "third_party/blink/renderer/platform/fonts/shaping/hb_shim.h"
#include "third_party/blink/renderer/platform/fonts/shaping/shape_result_run.h"
#include "third_party/blink/renderer/platform/fonts/shaping/shape_result_spacing.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/text/text_break_iterator.h"
#include "third_party/blink/renderer/platform/wtf/size_assertions.h"
#include "third_party/blink/renderer/platform/wtf/text/format.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"
#include "ui/gfx/geometry/skia_conversions.h"

namespace blink {

namespace {

#if !BUILDFLAG(IS_APPLE)
void CopyGlyphIds(const ShapeResultRun::GlyphDataCollection& glyph_data,
                  base::span<Glyph> glyphs) {
  const wtf_size_t num_glyphs = glyph_data.size();
  CHECK_EQ(num_glyphs, glyphs.size());
  if (glyph_data.IsCompact()) [[unlikely]] {
    glyphs.copy_from(glyph_data.CompactGlyphs(0, num_glyphs));
    return;
  }
  std::ranges::transform(
      glyph_data.NonCompactGlyphs(), glyphs.begin(),
      [](const HarfBuzzRunGlyphData& glyph) { return glyph.glyph; });
}
#endif

}  // namespace

constexpr wtf_size_t HarfBuzzRunGlyphData::kMaxCharacterIndex;
constexpr wtf_size_t HarfBuzzRunGlyphData::kMaxGlyphs;

struct SameSizeAsHarfBuzzRunGlyphData {
  uint32_t glyph : 16;
  uint32_t char_index_and_bit_field : 16;
  float advance;
};

ASSERT_SIZE(HarfBuzzRunGlyphData, SameSizeAsHarfBuzzRunGlyphData);

struct SameSizeAsRunInfo {
  STACK_ALLOCATED();

 public:
  struct GlyphDataCollection {
    STACK_ALLOCATED();

   public:
    HeapVector<int> glyphs;
    Member<void*> rare_data;
    Member<void*> compact;
  } glyph_data;
  Member<void*> font_data;
  int integers[5];
};

ASSERT_SIZE(ShapeResultRun, SameSizeAsRunInfo);

struct SameSizeAsShapeResultCharacterData {
  LayoutUnit x_position;
  uint32_t bitfields : 32;
};

ASSERT_SIZE(ShapeResultCharacterData, SameSizeAsShapeResultCharacterData);

struct SameSizeAsShapeResult {
  STACK_ALLOCATED();

 public:
  HeapVector<int> character_position_;
  HeapVector<Member<ShapeResultRun>, 1> runs_;
  float width;
  wtf_size_t start_index_;
  uint32_t bitfields;
};

ASSERT_SIZE(ShapeResult, SameSizeAsShapeResult);

bool ShapeResultRun::CanUseMonospaceGlyphCompaction(
    wtf_size_t num_glyphs) const {
  // Compact storage requires a fixed-pitch horizontal 1:1 run.
  if (num_glyphs != num_characters_) {
    return false;
  }
  // Fixed-pitch metadata is only a prefilter. TryMakeCompactFrom() must still
  // validate every shaped glyph before using compact storage.
  const SimpleFontData* font_data = font_data_.Get();
  return IsHorizontal() && font_data && font_data->IsFixedPitch();
}

wtf_size_t ShapeResultRun::NextSafeToBreakOffset(wtf_size_t offset) const {
  DCHECK_LE(offset, num_characters_);
  if (glyph_data_.IsCompact()) [[unlikely]] {
    return offset < glyph_data_.size() ? offset : num_characters_;
  }
  const auto& glyphs = glyph_data_.NonCompactGlyphs();
  const HarfBuzzRunGlyphData* const begin = glyphs.data();
  const HarfBuzzRunGlyphData* const end = base::to_address(glyphs.end());
  const auto is_safe = [offset](const HarfBuzzRunGlyphData& glyph) {
    return glyph.IsSafeToBreakBefore() && glyph.character_index >= offset;
  };
  if (IsLtr()) {
    const auto* const glyph = std::find_if(begin, end, is_safe);
    if (glyph != end) {
      return glyph->character_index;
    }
  } else {
    const auto rbegin = std::make_reverse_iterator(end);
    const auto rend = std::make_reverse_iterator(begin);
    const auto glyph = std::find_if(rbegin, rend, is_safe);
    if (glyph != rend) {
      return glyph->character_index;
    }
  }

  // Next safe break is at the end of the run.
  return num_characters_;
}

wtf_size_t ShapeResultRun::PreviousSafeToBreakOffset(wtf_size_t offset) const {
  if (offset >= num_characters_) {
    return num_characters_;
  }
  if (glyph_data_.IsCompact()) [[unlikely]] {
    return offset < glyph_data_.size() ? offset : glyph_data_.size() - 1;
  }
  const auto& glyphs = glyph_data_.NonCompactGlyphs();
  const HarfBuzzRunGlyphData* const begin = glyphs.data();
  const HarfBuzzRunGlyphData* const end = base::to_address(glyphs.end());
  const auto is_safe = [offset](const HarfBuzzRunGlyphData& glyph) {
    return glyph.IsSafeToBreakBefore() && glyph.character_index <= offset;
  };
  if (IsLtr()) {
    const auto rbegin = std::make_reverse_iterator(end);
    const auto rend = std::make_reverse_iterator(begin);
    const auto glyph = std::find_if(rbegin, rend, is_safe);
    if (glyph != rend) {
      return glyph->character_index;
    }
  } else {
    const auto* const glyph = std::find_if(begin, end, is_safe);
    if (glyph != end) {
      return glyph->character_index;
    }
  }

  // Next safe break is at the start of the run.
  return 0;
}

float ShapeResultRun::XPositionForVisualOffset(
    wtf_size_t offset,
    AdjustMidCluster adjust_mid_cluster) const {
  DCHECK_LT(offset, num_characters_);
  if (IsRtl())
    offset = num_characters_ - offset - 1;
  return XPositionForOffset(offset, adjust_mid_cluster);
}

wtf_size_t ShapeResultRun::NumGraphemes(wtf_size_t start,
                                        wtf_size_t end) const {
  const auto* graphemes = glyph_data_.Graphemes();
  if (!graphemes || start >= num_characters_) {
    return 0;
  }
  CHECK_LT(start, end);
  CHECK_LE(end, num_characters_);
  CHECK_EQ(num_characters_, graphemes->size());
  return (*graphemes)[end - 1] - (*graphemes)[start] + 1;
}

void ShapeResult::EnsureGraphemes(const StringView& text) const {
  CHECK_EQ(NumCharacters(), text.length());

  // Hit-testing, canvas, etc. may still call this function for 0-length text,
  // or glyphs may be missing at all.
  if (runs_.empty())
    return;

  const bool is_computed = runs_.front()->glyph_data_.HasGraphemes();
#if EXPENSIVE_DCHECKS_ARE_ON()
  for (const auto& run : runs_) {
    DCHECK_EQ(is_computed, run->glyph_data_.HasGraphemes());
    if (const auto* graphemes = run->glyph_data_.Graphemes()) {
      DCHECK_EQ(run->num_characters_, graphemes->size());
    }
  }
#endif
  if (is_computed)
    return;

  wtf_size_t result_start_index = StartIndex();
  for (const Member<ShapeResultRun>& run : runs_) {
    if (!run)
      continue;
    DCHECK_GE(run->start_index_, result_start_index);
    run->glyph_data_.SetGraphemes(
        MakeGarbageCollected<GCedHeapVector<wtf_size_t>>(run->num_characters_));
    GraphemesClusterList(
        StringView(text, run->start_index_ - result_start_index,
                   run->num_characters_),
        *run->glyph_data_.Graphemes());
  }
}

// XPositionForOffset returns the X position (in layout space) from the
// beginning of the run to the beginning of the cluster of glyphs for X
// character.
// For RTL, beginning means the right most side of the cluster.
// Characters may spawn multiple glyphs.
// In the case that multiple characters form a Unicode grapheme cluster, we
// distribute the width of the grapheme cluster among the number of cursor
// positions returned by cursor-based TextBreakIterator.
float ShapeResultRun::XPositionForOffset(
    wtf_size_t offset,
    AdjustMidCluster adjust_mid_cluster) const {
  DCHECK_LE(offset, num_characters_);

  if (glyph_data_.IsCompact()) [[unlikely]] {
    const wtf_size_t num_glyphs = glyph_data_.size();
    CHECK_GT(num_glyphs, 0u);
    wtf_size_t whole = num_glyphs;
    if (glyph_data_.IsCompactRtl()) {
      CHECK_EQ(num_glyphs, num_characters_);
      if (offset < num_glyphs) {
        whole = num_glyphs - offset;
      } else if (adjust_mid_cluster == AdjustMidCluster::kToEnd) {
        --whole;
      }
    } else if (offset < num_glyphs) {
      whole = offset;
    } else if (adjust_mid_cluster == AdjustMidCluster::kToStart) {
      --whole;
    }
    return (glyph_data_.CompactAdvance().To<InlineLayoutUnit>() * whole)
        .ToFloat();
  }
  const auto& glyphs = glyph_data_.NonCompactGlyphs();
  const wtf_size_t num_glyphs = glyphs.size();

  // In this context, a glyph sequence is a sequence of glyphs that shares the
  // same character_index and therefore represent the same interval of source
  // characters. glyph_sequence_start marks the character index at the beginning
  // of the interval of characters for which this glyph sequence was formed as
  // the result of shaping; glyph_sequence_end marks the end of the interval of
  // characters for which this glyph sequence was formed. [glyph_sequence_start,
  // glyph_sequence_end) is inclusive on the start for the range of characters
  // of the current sequence we are visiting.
  wtf_size_t glyph_sequence_start = 0;
  wtf_size_t glyph_sequence_end = num_characters_;
  // the advance of the current glyph sequence.
  InlineLayoutUnit glyph_sequence_advance;
  // the accumulated advance up to the current glyph sequence.
  InlineLayoutUnit accumulated_position;

  if (IsLtr()) {
    for (wtf_size_t i = 0; i < num_glyphs; ++i) {
      wtf_size_t current_glyph_char_index = glyphs[i].character_index;
      // If this glyph is still part of the same glyph sequence for the grapheme
      // cluster at character index glyph_sequence_start, add its advance to the
      // glyph_sequence's advance.
      if (glyph_sequence_start == current_glyph_char_index) {
        glyph_sequence_advance += glyphs[i].advance;
        continue;
      }

      // We are about to move out of a glyph sequence that contains offset, so
      // the current glyph sequence is the one we are looking for.
      if (glyph_sequence_start <= offset && offset < current_glyph_char_index) {
        glyph_sequence_end = current_glyph_char_index;
        break;
      }

      glyph_sequence_start = current_glyph_char_index;
      // Since we always update glyph_sequence_end when we break, set this to
      // last_character in case this is the final iteration of the loop.
      glyph_sequence_end = num_characters_;
      accumulated_position += glyph_sequence_advance;
      glyph_sequence_advance = glyphs[i].advance;
    }

  } else {
    glyph_sequence_start = glyph_sequence_end = num_characters_;

    for (wtf_size_t i = 0; i < num_glyphs; ++i) {
      wtf_size_t current_glyph_char_index = glyphs[i].character_index;
      // If this glyph is still part of the same glyph sequence for the grapheme
      // cluster at character index glyph_sequence_start, add its advance to the
      // glyph_sequence's advance.
      if (glyph_sequence_start == current_glyph_char_index) {
        glyph_sequence_advance += glyphs[i].advance;
        continue;
      }

      // We are about to move out of a glyph sequence that contains offset, so
      // the current glyph sequence is the one we are looking for.
      if (glyph_sequence_start <= offset && offset < glyph_sequence_end) {
        break;
      }

      glyph_sequence_end = glyph_sequence_start;
      glyph_sequence_start = current_glyph_char_index;
      accumulated_position += glyph_sequence_advance;
      glyph_sequence_advance = glyphs[i].advance;
    }

    // If |offset| precedes every glyph in this run, the leading characters have
    // no glyph of their own. This happens when the run starts in the middle of
    // a cluster, e.g. a ShapeResultView that begins inside a ligature. Extend
    // the logically first glyph sequence down to the start of the run so that
    // [glyph_sequence_start, glyph_sequence_end) contains |offset|, matching
    // what the LTR branch achieves by initializing the start to 0.
    if (glyph_sequence_start > offset) {
      glyph_sequence_start = 0;
    }
  }

  // Determine if the offset is at the beginning of the current glyph sequence.
  bool is_offset_at_glyph_sequence_start = (offset == glyph_sequence_start);

  // We calculate the number of Unicode grapheme clusters (actually cursor
  // position stops) on the subset of characters. We use this to divide
  // glyph_sequence_advance by the number of unicode grapheme clusters this
  // glyph sequence was shaped for, and thus linearly interpolate the cursor
  // position based on accumulated position and a fraction of
  // glyph_sequence_advance.
  wtf_size_t graphemes = NumGraphemes(glyph_sequence_start, glyph_sequence_end);
  if (graphemes > 1) {
    DCHECK_GE(glyph_sequence_end, glyph_sequence_start);
    wtf_size_t next_offset = offset + (offset == num_characters_ ? 0 : 1);
    wtf_size_t num_graphemes_to_offset =
        NumGraphemes(glyph_sequence_start, next_offset) - 1;
    // |is_offset_at_glyph_sequence_start| bool variable above does not take
    // into account the case of broken glyphs (with multi graphemes) scenarios,
    // so make amend here. Check if the offset is at the beginning of the
    // specific grapheme cluster in the broken glyphs.
    if (offset > 0) {
      is_offset_at_glyph_sequence_start =
          (NumGraphemes(offset - 1, next_offset) != 1);
    }
    glyph_sequence_advance = glyph_sequence_advance / graphemes;
    const wtf_size_t num_graphemes_from_left =
        IsLtr() ? num_graphemes_to_offset
                : graphemes - num_graphemes_to_offset - 1;
    accumulated_position += glyph_sequence_advance * num_graphemes_from_left;
  }

  // Re-adapt based on adjust_mid_cluster. On LTR, if we want AdjustToEnd and
  // offset is not at the beginning, we need to jump to the right side of the
  // grapheme. On RTL, if we want AdjustToStart and offset is not at the end, we
  // need to jump to the left side of the grapheme.
  if (IsLtr() && adjust_mid_cluster == AdjustMidCluster::kToEnd &&
      !is_offset_at_glyph_sequence_start) {
    accumulated_position += glyph_sequence_advance;
  } else if (IsRtl() && adjust_mid_cluster == AdjustMidCluster::kToEnd &&
             !is_offset_at_glyph_sequence_start) {
    accumulated_position -= glyph_sequence_advance;
  }

  if (IsRtl()) {
    // For RTL, we return the right side.
    accumulated_position += glyph_sequence_advance;
  }

  return accumulated_position;
}

// In some ways, CharacterIndexForXPosition is the reverse of
// XPositionForOffset. Given a target pixel distance on screen space, returns a
// character index for the end of the interval that would be included within
// that space. @break_glyphs controls whether we use grapheme information
// to break glyphs into grapheme clusters and return character that are a part
// of a glyph.
void ShapeResultRun::CharacterIndexForXPositionCompact(
    float target_x,
    GlyphIndexResult* result) const {
  const wtf_size_t num_glyphs = glyph_data_.size();
  const TextRunLayoutUnit advance = glyph_data_.CompactAdvance();
  const float advance_float = advance.ToFloat();
  // Fixed-point products keep this path constant-time and match glyph
  // positions. The full-storage path instead sums floats, so materializing a
  // fractional-advance run can change hit-testing near boundaries, with larger
  // differences on long runs. We intentionally do not reproduce that drift.
  const auto position_for_glyph = [advance](wtf_size_t index) {
    return (advance.To<InlineLayoutUnit>() * index).ToFloat();
  };
  CHECK_GT(num_glyphs, 0u);
  wtf_size_t glyph_index = num_glyphs - 1;
  if (advance_float > 0) {
    glyph_index = std::min(static_cast<wtf_size_t>(target_x / advance_float),
                           num_glyphs - 1);
    // Correct the float estimate against exact fixed-point positions.
    if (glyph_index && position_for_glyph(glyph_index) > target_x) {
      --glyph_index;
    } else if (glyph_index + 1 < num_glyphs &&
               position_for_glyph(glyph_index + 1) <= target_x) {
      ++glyph_index;
    }
  }
  if (glyph_data_.IsCompactRtl()) {
    result->left_character_index = num_glyphs - glyph_index;
    result->right_character_index = num_glyphs - glyph_index - 1;
  } else {
    result->left_character_index = glyph_index;
    result->right_character_index = glyph_index + 1;
  }
  result->origin_x = position_for_glyph(glyph_index);
  result->advance = advance_float;
}

void ShapeResultRun::CharacterIndexForXPosition(
    float target_x,
    BreakGlyphsOption break_glyphs,
    GlyphIndexResult* result) const {
  DCHECK(target_x >= 0 && target_x <= width_);

  if (glyph_data_.IsCompact()) [[unlikely]] {
    CharacterIndexForXPositionCompact(target_x, result);
    return;
  }
  const auto& glyphs = glyph_data_.NonCompactGlyphs();

  result->origin_x = 0;
  wtf_size_t glyph_sequence_start = 0;
  wtf_size_t glyph_sequence_end = num_characters_;
  result->advance = 0.0;

  // on RTL, we start on the last index.
  if (IsRtl()) {
    glyph_sequence_start = glyph_sequence_end = num_characters_;
  }

  for (const HarfBuzzRunGlyphData& glyph_data : glyphs) {
    wtf_size_t current_glyph_char_index = glyph_data.character_index;
    // If the glyph is part of the same sequence, we just accumulate the
    // advance.
    if (glyph_sequence_start == current_glyph_char_index) {
      result->advance += glyph_data.advance.ToFloat();
      continue;
    }

    // Since we are about to move to the next sequence of glyphs, check if
    // the target falls inside it, if it does, we found our sequence.
    if (result->origin_x + result->advance > target_x) {
      if (IsLtr()) {
        glyph_sequence_end = current_glyph_char_index;
      }
      break;
    }

    // Move to the next sequence, update accumulated_x.
    if (IsRtl()) {
      // Notice that on RTL, as we move to our next sequence, we already know
      // both bounds. Nonetheless, we still need to move forward so we can
      // capture all glyphs of this sequence.
      glyph_sequence_end = glyph_sequence_start;
    }
    glyph_sequence_start = current_glyph_char_index;
    result->origin_x += result->advance;
    result->advance = glyph_data.advance;
  }

  // At this point, we have [glyph_sequence_start, glyph_sequence_end)
  // representing a sequence of glyphs, of size glyph_sequence_advance. We
  // linearly interpolate how much space each character takes, and reduce the
  // sequence to only match the character size.
  if (break_glyphs && glyph_sequence_end > glyph_sequence_start) {
    int graphemes = NumGraphemes(glyph_sequence_start, glyph_sequence_end);
    if (graphemes > 1) {
      float unit_size = result->advance / graphemes;
      wtf_size_t step = floor((target_x - result->origin_x) / unit_size);
      wtf_size_t glyph_length = glyph_sequence_end - glyph_sequence_start;
      wtf_size_t final_size = floor(glyph_length / graphemes);
      result->origin_x += unit_size * step;
      if (IsLtr()) {
        glyph_sequence_start += step;
        glyph_sequence_end = glyph_sequence_start + final_size;
      } else {
        glyph_sequence_end -= step;
        glyph_sequence_start = glyph_sequence_end - final_size;
      }
      result->advance = unit_size;
    }
  }

  if (IsLtr()) {
    result->left_character_index = glyph_sequence_start;
    result->right_character_index = glyph_sequence_end;
  } else {
    result->left_character_index = glyph_sequence_end;
    result->right_character_index = glyph_sequence_start;
  }
}

ShapeResult::ShapeResult(wtf_size_t start_index,
                         wtf_size_t num_characters,
                         TextDirection direction)
    : start_index_(start_index),
      num_characters_(num_characters),
      direction_(static_cast<uint32_t>(direction)) {}

ShapeResult::ShapeResult(const ShapeResult& other)
    : width_(other.width_),
      start_index_(other.start_index_),
      num_characters_(other.num_characters_),
      direction_(other.direction_),
      has_vertical_offsets_(other.has_vertical_offsets_),
      is_applied_spacing_(other.is_applied_spacing_) {
  runs_.ReserveInitialCapacity(other.runs_.size());
  for (const auto& run : other.runs_)
    runs_.push_back(MakeGarbageCollected<ShapeResultRun>(*run));
}

ShapeResult::~ShapeResult() = default;

void ShapeResult::Trace(Visitor* visitor) const {
  visitor->Trace(runs_);
  visitor->Trace(character_position_);
}

size_t ShapeResult::ByteSize() const {
  size_t self_byte_size = sizeof(*this);
  for (wtf_size_t i = 0; i < runs_.size(); ++i) {
    self_byte_size += runs_[i]->ByteSize();
  }
  return self_byte_size;
}

const ShapeResultCharacterData& ShapeResult::CharacterData(
    wtf_size_t offset) const {
  DCHECK_GE(offset, StartIndex());
  DCHECK_LT(offset, EndIndex());
  DCHECK(!character_position_.empty());
  return character_position_[offset - StartIndex()];
}

ShapeResultCharacterData& ShapeResult::CharacterData(wtf_size_t offset) {
  DCHECK_GE(offset, StartIndex());
  DCHECK_LT(offset, EndIndex());
  DCHECK(!character_position_.empty());
  return character_position_[offset - StartIndex()];
}

bool ShapeResult::IsStartSafeToBreak() const {
  // Empty is likely a |SubRange| at the middle of a cluster or a ligature.
  if (runs_.empty()) [[unlikely]] {
    return false;
  }
  if (IsLtr()) {
    const ShapeResultRun* const run = runs_.front().Get();
    if (run->glyph_data_.IsCompact()) [[unlikely]] {
      return StartIndex() == run->start_index_;
    }
    const HarfBuzzRunGlyphData& glyph_data =
        run->glyph_data_.NonCompactGlyphs().front();
    return glyph_data.IsSafeToBreakBefore() &&
           // If the glyph for the first character is missing, consider not
           // safe.
           StartIndex() == run->start_index_ + glyph_data.character_index;
  }

  const ShapeResultRun* const run = runs_.back().Get();
  if (run->glyph_data_.IsCompact()) [[unlikely]] {
    return StartIndex() == run->start_index_;
  }
  const HarfBuzzRunGlyphData& glyph_data =
      run->glyph_data_.NonCompactGlyphs().back();
  return glyph_data.IsSafeToBreakBefore() &&
         // If the glyph for the first character is missing, consider not safe.
         StartIndex() == run->start_index_ + glyph_data.character_index;
}

wtf_size_t ShapeResult::NextSafeToBreakOffset(wtf_size_t index) const {
  for (auto it = runs_.begin(); it != runs_.end(); UNSAFE_TODO(++it)) {
    const auto& run = *it;
    if (!run)
      continue;

    wtf_size_t run_start = run->start_index_;
    if (index >= run_start) {
      wtf_size_t offset = index - run_start;
      if (offset < run->num_characters_) {
        return run->NextSafeToBreakOffset(offset) + run_start;
      }
      if (IsRtl()) {
        if (it == runs_.begin())
          return run_start + run->num_characters_;
        const auto& previous_run = *UNSAFE_TODO(--it);
        return previous_run->start_index_;
      }
    } else if (IsLtr()) {
      return run_start;
    }
  }

  return EndIndex();
}

wtf_size_t ShapeResult::PreviousSafeToBreakOffset(wtf_size_t index) const {
  for (auto it = runs_.rbegin(); it != runs_.rend(); ++it) {
    const auto& run = *it;
    if (!run)
      continue;

    wtf_size_t run_start = run->start_index_;
    if (index >= run_start) {
      wtf_size_t offset = index - run_start;
      if (offset <= run->num_characters_) {
        return run->PreviousSafeToBreakOffset(offset) + run_start;
      }
      if (IsLtr()) {
        return run_start + run->num_characters_;
      }
    } else if (IsRtl()) {
      if (it == runs_.rbegin())
        return run->start_index_;
      const auto& previous_run = *--it;
      return previous_run->start_index_ + previous_run->num_characters_;
    }
  }

  return StartIndex();
}

template <typename Iterator>
void ShapeResult::AddUnsafeToBreak(Iterator offsets_iter,
                                   const Iterator offsets_end) {
  CHECK(offsets_iter != offsets_end);
#if EXPENSIVE_DCHECKS_ARE_ON()
  DCHECK(character_position_.empty());
  DCHECK(std::is_sorted(
      offsets_iter, offsets_end,
      IsLtr() ? [](wtf_size_t a, wtf_size_t b) { return a < b; }
              : [](wtf_size_t a, wtf_size_t b) { return a > b; }));
  DCHECK_GE(*offsets_iter, StartIndex());
#endif
  wtf_size_t offset = *offsets_iter;
  for (const auto& run : runs_) {
    wtf_size_t run_offset = offset - run->StartIndex();
    if (run_offset >= run->num_characters_) {
      continue;
    }
    for (HarfBuzzRunGlyphData& glyph_data : run->glyph_data_.MutableGlyphs()) {
      if (glyph_data.character_index == run_offset) {
        glyph_data.SetSafeToBreakBefore(SafeToBreak::kUnsafe);
        if (++offsets_iter == offsets_end) {
          return;
        }
        offset = *offsets_iter;
        run_offset = offset - run->StartIndex();
        if (run_offset >= run->num_characters_) {
          break;
        }
      }
    }
  }
}

void ShapeResult::AddUnsafeToBreak(base::span<const wtf_size_t> offsets) {
  if (IsLtr()) {
    AddUnsafeToBreak(offsets.begin(), offsets.end());
  } else {
    AddUnsafeToBreak(offsets.rbegin(), offsets.rend());
  }
}

// If the position is outside of the result, returns the start or the end offset
// depends on the position.
void ShapeResult::OffsetForPosition(float target_x,
                                    BreakGlyphsOption break_glyphs,
                                    GlyphIndexResult* result) const {
  if (target_x <= 0) {
    if (IsRtl()) {
      result->left_character_index = result->right_character_index =
          NumCharacters();
    }
    return;
  }

  wtf_size_t characters_so_far = IsRtl() ? NumCharacters() : 0;
  float current_x = 0;

  for (const Member<ShapeResultRun>& run : runs_) {
    if (!run)
      continue;
    if (IsRtl())
      characters_so_far -= run->num_characters_;
    float next_x = current_x + run->width_;
    float offset_for_run = target_x - current_x;
    if (offset_for_run >= 0 && offset_for_run < run->width_) {
      // The x value in question is within this script run.
      run->CharacterIndexForXPosition(offset_for_run, break_glyphs, result);
      if (IsRtl()) {
        result->left_character_index =
            characters_so_far + result->left_character_index;
        result->right_character_index =
            characters_so_far + result->right_character_index;
        DCHECK_LE(result->left_character_index, NumCharacters() + 1);
        DCHECK_LE(result->right_character_index, NumCharacters());
      } else {
        result->left_character_index += characters_so_far;
        result->right_character_index += characters_so_far;
        DCHECK_LE(result->left_character_index, NumCharacters());
        DCHECK_LE(result->right_character_index, NumCharacters() + 1);
      }
      result->origin_x += current_x;
      return;
    }
    if (IsLtr())
      characters_so_far += run->num_characters_;
    current_x = next_x;
  }

  if (IsRtl()) {
    result->left_character_index = 0;
    result->right_character_index = 0;
  } else {
    result->left_character_index += characters_so_far;
    result->right_character_index += characters_so_far;
  }

  DCHECK_LE(result->left_character_index, NumCharacters());
  DCHECK_LE(result->right_character_index, NumCharacters() + 1);
}

wtf_size_t ShapeResult::OffsetForPosition(float x) const {
  GlyphIndexResult result;
  OffsetForPosition(x, BreakGlyphsOption(true), &result);

  // For LTR, the offset is always the left one.
  if (IsLtr())
    return result.left_character_index;

  // For RTL the offset is the right one, except that the interval is open
  // on other side. So in case we are exactly at the boundary, we return the
  // left index.
  if (x == result.origin_x)
    return result.left_character_index;
  return result.right_character_index;
}

wtf_size_t ShapeResult::CaretOffsetForHitTest(float x,
                                              const StringView& text) const {
  EnsureGraphemes(text);

  GlyphIndexResult result;
  OffsetForPosition(x, BreakGlyphsOption(true), &result);

  if (x - result.origin_x <= result.advance / 2)
    return result.left_character_index;
  return result.right_character_index;
}

wtf_size_t ShapeResult::OffsetToFit(float x,
                                    TextDirection line_direction) const {
  GlyphIndexResult result;
  OffsetForPosition(x, BreakGlyphsOption(false), &result);

  if (blink::IsLtr(line_direction))
    return result.left_character_index;

  if (x == result.origin_x)
    return result.left_character_index;
  return result.right_character_index;
}

float ShapeResult::PositionForOffset(
    wtf_size_t absolute_offset,
    AdjustMidCluster adjust_mid_cluster) const {
  float x = 0;

  // The absolute_offset argument represents the offset for the entire
  // ShapeResult while offset counts down the remaining offset as runs are
  // processed.
  wtf_size_t offset = absolute_offset;

  if (IsRtl()) {
    // Convert logical offsets to visual offsets, because results are in
    // logical order while runs are in visual order.
    if (offset < NumCharacters())
      offset = NumCharacters() - offset - 1;
  }

  for (const auto& run : runs_) {
    if (!run) {
      continue;
    }
    DCHECK_EQ(IsRtl(), run->IsRtl());
    wtf_size_t num_characters = run->num_characters_;

    if (offset < num_characters) {
      return run->XPositionForVisualOffset(offset, adjust_mid_cluster) + x;
    }

    offset -= num_characters;
    x += run->width_;
  }

  // The position in question might be just after the text.
  if (absolute_offset == NumCharacters()) {
    return IsRtl() ? 0 : width_;
  }

  return 0;
}

float ShapeResult::CaretPositionForOffset(
    wtf_size_t offset,
    const StringView& text,
    AdjustMidCluster adjust_mid_cluster) const {
  EnsureGraphemes(text);
  return PositionForOffset(offset, adjust_mid_cluster);
}

bool ShapeResult::HasLigatures() const {
  for (const Member<ShapeResultRun>& run : runs_) {
    if (run->HasLigatures()) {
      return true;
    }
  }
  return false;
}

wtf_size_t ShapeResult::NumGlyphs() const {
  wtf_size_t num_glyphs = 0u;
  for (const Member<ShapeResultRun>& run : runs_) {
    num_glyphs += run->NumGlyphs();
  }
  return num_glyphs;
}

bool ShapeResult::HasFallbackFonts(const SimpleFontData* primary_font) const {
  for (const Member<ShapeResultRun>& run : runs_) {
    if (run->font_data_ != primary_font) {
      return true;
    }
  }
  return false;
}

bool ShapeResult::HasNotDefGlyph() const {
  for (const Member<ShapeResultRun>& run : runs_) {
    if (run->GetGlyphDataRange().HasNotDefGlyph()) [[unlikely]] {
      return true;
    }
  }
  return false;
}

void ShapeResult::GetRunFontData(HeapVector<RunFontData>* font_data) const {
  for (const auto& run : runs_) {
    font_data->push_back(
        RunFontData({run->font_data_.Get(), run->glyph_data_.size()}));
  }
}

template <bool kHasNonZeroGlyphOffsets>
float ShapeResult::ForEachGlyphImpl(float initial_advance,
                                    GlyphCallback glyph_callback,
                                    void* context,
                                    const ShapeResultRun& run) const {
  auto glyph_offsets = run.glyph_data_.GetOffsets<kHasNonZeroGlyphOffsets>();
  auto total_advance = InlineLayoutUnit::FromFloatRound(initial_advance);
  bool is_horizontal = run.IsHorizontal();
  for (const auto glyph_data : GlyphDataRange::Reader(run)) {
    glyph_callback(context, run.start_index_ + glyph_data.character_index,
                   glyph_data.glyph, *glyph_offsets, total_advance,
                   is_horizontal, run.canvas_rotation_, run.font_data_.Get());
    total_advance += glyph_data.advance;
    ++glyph_offsets;
  }
  return total_advance;
}

float ShapeResult::ForEachGlyph(float initial_advance,
                                GlyphCallback glyph_callback,
                                void* context) const {
  auto total_advance = initial_advance;
  for (const auto& run : runs_) {
    if (run->glyph_data_.HasNonZeroOffsets()) {
      total_advance =
          ForEachGlyphImpl<true>(total_advance, glyph_callback, context, *run);
    } else {
      total_advance =
          ForEachGlyphImpl<false>(total_advance, glyph_callback, context, *run);
    }
  }
  return total_advance;
}

template <bool kHasNonZeroGlyphOffsets>
float ShapeResult::ForEachGlyphImpl(float initial_advance,
                                    wtf_size_t from,
                                    wtf_size_t to,
                                    wtf_size_t index_offset,
                                    GlyphCallback glyph_callback,
                                    void* context,
                                    const ShapeResultRun& run) const {
  auto glyph_offsets = run.glyph_data_.GetOffsets<kHasNonZeroGlyphOffsets>();
  auto total_advance = InlineLayoutUnit::FromFloatRound(initial_advance);
  wtf_size_t run_start = run.start_index_ + index_offset;
  bool is_horizontal = run.IsHorizontal();
  const SimpleFontData* font_data = run.font_data_.Get();
  const GlyphDataRange::Reader reader(run);

  if (run.IsLtr()) {  // Left-to-right
    for (const auto glyph_data : reader) {
      const wtf_size_t character_index = run_start + glyph_data.character_index;
      if (character_index >= to)
        break;
      if (character_index >= from) {
        glyph_callback(context, character_index, glyph_data.glyph,
                       *glyph_offsets, total_advance, is_horizontal,
                       run.canvas_rotation_, font_data);
      }
      total_advance += glyph_data.advance;
      ++glyph_offsets;
    }
  } else {  // Right-to-left
    for (const auto glyph_data : reader) {
      const wtf_size_t character_index = run_start + glyph_data.character_index;
      if (character_index < from)
        break;
      if (character_index < to) {
        glyph_callback(context, character_index, glyph_data.glyph,
                       *glyph_offsets, total_advance, is_horizontal,
                       run.canvas_rotation_, font_data);
      }
      total_advance += glyph_data.advance;
      ++glyph_offsets;
    }
  }
  return total_advance;
}

float ShapeResult::ForEachGlyph(float initial_advance,
                                wtf_size_t from,
                                wtf_size_t to,
                                wtf_size_t index_offset,
                                GlyphCallback glyph_callback,
                                void* context) const {
  auto total_advance = initial_advance;
  for (const auto& run : runs_) {
    if (run->glyph_data_.HasNonZeroOffsets()) {
      total_advance = ForEachGlyphImpl<true>(
          total_advance, from, to, index_offset, glyph_callback, context, *run);
    } else {
      total_advance = ForEachGlyphImpl<false>(
          total_advance, from, to, index_offset, glyph_callback, context, *run);
    }
  }
  return total_advance;
}

float ShapeResult::ForEachGraphemeClusters(const StringView& text,
                                           float initial_advance,
                                           wtf_size_t from,
                                           wtf_size_t to,
                                           wtf_size_t index_offset,
                                           GraphemeClusterCallback callback,
                                           void* context) const {
  wtf_size_t run_offset = index_offset;
  InlineLayoutUnit advance_so_far =
      InlineLayoutUnit::FromFloatRound(initial_advance);
  for (const auto& run_ptr : runs_) {
    const ShapeResultRun& run = *run_ptr;
    wtf_size_t graphemes_in_cluster = 1;
    InlineLayoutUnit cluster_advance;

    // FIXME: should this be run->direction_?
    bool rtl = Direction() == TextDirection::kRtl;

    // A "cluster" in this context means a cluster as it is used by HarfBuzz:
    // The minimal group of characters and corresponding glyphs, that cannot be
    // broken down further from a text shaping point of view.  A cluster can
    // contain multiple glyphs and grapheme clusters, with mutually overlapping
    // boundaries.
    uint16_t cluster_start = static_cast<uint16_t>(
        rtl ? run.start_index_ + run.num_characters_ + run_offset
            : run.GlyphToCharacterIndex(0) + run_offset);

    const GlyphDataRange::Reader reader(run);
    const wtf_size_t num_glyphs = reader.size();
    for (wtf_size_t i = 0; i < num_glyphs; ++i) {
      const HarfBuzzRunGlyphData& glyph_data = reader[i];
      const uint16_t current_character_index =
          run.start_index_ + glyph_data.character_index + run_offset;
      const bool is_bounds_check_enabled =
          RuntimeEnabledFeatures::GraphemeClusterBoundsCheckEnabled();
      if (is_bounds_check_enabled && current_character_index >= text.length())
          [[unlikely]] {
        NOTREACHED();
      }
      if (is_bounds_check_enabled
              ? current_character_index < from || current_character_index >= to
              : (rtl && current_character_index >= to) ||
                    (!rtl && current_character_index < from)) {
        advance_so_far += glyph_data.advance;
        rtl ? --cluster_start : ++cluster_start;
        continue;
      }

      const bool is_run_end = (i + 1 == num_glyphs);
      const bool is_cluster_end =
          is_run_end || (run.GlyphToCharacterIndex(i + 1) + run_offset !=
                         current_character_index);
      cluster_advance += glyph_data.advance;

      if (text.Is8Bit()) {
        callback(context, current_character_index, advance_so_far, 1,
                 glyph_data.advance, run.canvas_rotation_);

        advance_so_far += glyph_data.advance;
      } else if (is_cluster_end) {
        uint16_t cluster_end;
        if (rtl) {
          cluster_end = current_character_index;
        } else {
          cluster_end = static_cast<uint16_t>(
              is_run_end ? run.start_index_ + run.num_characters_ + run_offset
                         : run.GlyphToCharacterIndex(i + 1) + run_offset);
        }
        graphemes_in_cluster = NumGraphemeClusters(
            cluster_end >= cluster_start
                ? StringView(text, cluster_start, cluster_end - cluster_start)
                : StringView(text, cluster_end, cluster_start - cluster_end));
        if (!graphemes_in_cluster || !cluster_advance)
          continue;

        callback(context, current_character_index, advance_so_far,
                 graphemes_in_cluster, cluster_advance, run.canvas_rotation_);
        advance_so_far += cluster_advance;

        cluster_start = cluster_end;
        cluster_advance = InlineLayoutUnit();
      }
    }
  }
  return advance_so_far;
}

GlyphData ShapeResult::EmphasisMarkGlyphData(
    const FontDescription& font_description) const {
  for (const auto& run : runs_) {
    DCHECK(run->font_data_);
    if (run->glyph_data_.IsEmpty()) {
      continue;
    }
    return GlyphData(run->glyph_data_.GlyphAt(0).glyph,
                     run->font_data_->EmphasisMarkFontData(font_description),
                     run->CanvasRotation());
  }
  return GlyphData();
}

namespace {

// Checks if the given script is a cursive script.
// Cursive scripts do not admit gaps between their letters for either
// justification or letter-spacing.
inline bool IsCursiveScript(hb_script_t script) {
  switch (script) {
    case HB_SCRIPT_ARABIC:
    case HB_SCRIPT_HANIFI_ROHINGYA:
    case HB_SCRIPT_MANDAIC:
    case HB_SCRIPT_MONGOLIAN:
    case HB_SCRIPT_NKO:
    case HB_SCRIPT_PHAGS_PA:
    case HB_SCRIPT_SYRIAC:
      return true;
    default:
      return false;
  }
}
}  // anonymous namespace

TextRunLayoutUnit ShapeResult::ApplySpacingOrExpansion(
    ShapeResultSpacing& spacing,
    std::optional<TextJustify> method,
    int text_start_offset) {
  float total_advance = 0;
  TextRunLayoutUnit spacing_after;
  for (auto& run : runs_) {
    if (!run)
      continue;
    wtf_size_t run_start_index = run->start_index_ + text_start_offset;
    InlineLayoutUnit total_advance_for_run;
    auto& glyphs = run->glyph_data_.MutableGlyphs();
    for (wtf_size_t i = 0; i < glyphs.size(); i++) {
      HarfBuzzRunGlyphData& glyph_data = glyphs[i];

      // Skip if it's not a grapheme cluster boundary.
      if (i + 1 < glyphs.size() &&
          glyph_data.character_index == glyphs[i + 1].character_index) {
        total_advance_for_run += glyph_data.advance;
        continue;
      }

      wtf_size_t index = run_start_index + glyph_data.character_index;
      TextRunLayoutUnit spacing_before;
      if (method) {
        auto result = spacing.ComputeExpansion(*method, index,
                                               IsCursiveScript(run->script_));
        spacing_before = result.first;
        spacing_after = result.second;
      } else {
        spacing_after =
            spacing.ComputeSpacing(index, IsCursiveScript(run->script_));
      }
      glyph_data.AddAdvance(spacing_before + spacing_after);
      total_advance_for_run += glyph_data.advance;

      // `spacing_before` is non-zero only when justifying CJK characters that
      // follow non-CJK characters.
      if (spacing_before) [[unlikely]] {
        float offset = spacing_before.ToFloat();
        if (run->IsHorizontal()) {
          run->glyph_data_.AddOffsetWidthAt(i, offset);
        } else {
          run->glyph_data_.AddOffsetHeightAt(i, offset);
          has_vertical_offsets_ = true;
        }
      }
    }
    run->width_ = total_advance_for_run;
    total_advance += run->width_;
  }
  width_ = total_advance;
  return spacing_after;
}

void ShapeResult::ApplySpacing(ShapeResultSpacing& spacing,
                               int text_start_offset) {
  // For simplicity, we apply spacing once only. If you want to do multiple
  // time, please get rid of below |DCHECK()|.
  DCHECK(!is_applied_spacing_) << this;
  is_applied_spacing_ = true;
  ApplySpacingOrExpansion(spacing, /* method */ std::nullopt,
                          text_start_offset);
}

TextRunLayoutUnit ShapeResult::ApplyExpansion(TextJustify method,
                                              ShapeResultSpacing& spacing,
                                              int text_start_offset) {
  // For simplicity, we apply spacing once only. If you want to do multiple
  // time, please get rid of below |DCHECK()|.
  DCHECK(!is_applied_spacing_) << this;
  is_applied_spacing_ = true;
  return ApplySpacingOrExpansion(spacing, method, text_start_offset);
}

void ShapeResult::ApplyLeadingExpansion(LayoutUnit expansion) {
  if (expansion <= LayoutUnit()) {
    return;
  }
  for (auto& run : runs_) {
    if (!run) {
      continue;
    }
    auto& glyphs = run->glyph_data_.MutableGlyphs();
    for (wtf_size_t i = 0; i < glyphs.size(); i++) {
      HarfBuzzRunGlyphData& glyph_data = glyphs[i];

      // Skip if it's not a grapheme cluster boundary.
      if (i + 1 < glyphs.size() &&
          glyph_data.character_index == glyphs[i + 1].character_index) {
        continue;
      }

      const TextRunLayoutUnit advance = expansion.To<TextRunLayoutUnit>();
      glyph_data.AddAdvance(advance);
      const float expansion_as_float = advance.ToFloat();
      run->width_ += expansion_as_float;
      width_ += expansion_as_float;

      if (run->IsHorizontal()) {
        run->glyph_data_.AddOffsetWidthAt(i, expansion_as_float);
      } else {
        run->glyph_data_.AddOffsetHeightAt(i, expansion_as_float);
        has_vertical_offsets_ = true;
      }
      return;
    }
  }
  // No glyphs.
  NOTREACHED();
}

void ShapeResult::ApplyTrailingExpansion(LayoutUnit expansion) {
  if (expansion <= LayoutUnit()) {
    return;
  }
  for (auto& run : std::views::reverse(runs_)) {
    if (!run) {
      continue;
    }
    if (run->glyph_data_.IsEmpty()) {
      continue;
    }
    HarfBuzzRunGlyphData& glyph_data = run->glyph_data_.MutableGlyphs().back();
    const TextRunLayoutUnit advance = expansion.To<TextRunLayoutUnit>();
    glyph_data.AddAdvance(advance);
    const float expansion_as_float = advance.ToFloat();
    run->width_ += expansion_as_float;
    width_ += expansion_as_float;
    return;
  }
  // No glyphs.
  NOTREACHED();
}

bool ShapeResult::HasAutoSpacingAfter(wtf_size_t offset) const {
  if (!character_position_.empty() && offset >= StartIndex() &&
      offset < EndIndex()) {
    if (IsPositionDataCompacted()) [[unlikely]] {
      return false;
    }
    return CharacterData(offset).has_auto_spacing_after;
  }
  return false;
}

bool ShapeResult::HasAutoSpacingBefore(wtf_size_t offset) const {
  return HasAutoSpacingAfter(offset - 1);
}

void ShapeResult::ApplyTextAutoSpacing(
    const Vector<OffsetWithSpacing, 16>& offsets_with_spacing) {
  // `offsets_with_spacing` must be non-empty, ascending list without the same
  // offsets.
  DCHECK(!offsets_with_spacing.empty());
#if EXPENSIVE_DCHECKS_ARE_ON()
  DCHECK(std::is_sorted(
      offsets_with_spacing.begin(), offsets_with_spacing.end(),
      [](const OffsetWithSpacing& lhs, const OffsetWithSpacing& rhs) {
        return lhs.offset <= rhs.offset;
      }));
  DCHECK_GE(offsets_with_spacing.front().offset, StartIndex());
  DCHECK_LE(offsets_with_spacing.back().offset, EndIndex());
#endif

  EnsurePositionData(/*allow_compaction=*/false);
  if (IsLtr()) [[likely]] {
    ApplyTextAutoSpacingCore<TextDirection::kLtr>(offsets_with_spacing.begin(),
                                                  offsets_with_spacing.end());
  } else {
    ApplyTextAutoSpacingCore<TextDirection::kRtl>(offsets_with_spacing.rbegin(),
                                                  offsets_with_spacing.rend());
  }
  RecalcCharacterPositions(/*allow_compaction=*/false);
}

template <TextDirection kDirection, class Iterator>
void ShapeResult::ApplyTextAutoSpacingCore(Iterator offset_begin,
                                           Iterator offset_end) {
  DCHECK(offset_begin != offset_end);
  Iterator current_offset = offset_begin;
  if (current_offset->offset == StartIndex()) [[unlikely]] {
    // Enter this branch if the previous item's direction is RTL and current
    // item's direction is LTR. In this case, spacing cannot be added to the
    // advance of the previous run, otherwise it might be a wrong position after
    // line break. Instead, the spacing is added to the offset of the first run.
    if (Direction() == TextDirection::kRtl) {
      // TODO(https://crbug.com/1463890): Here should be item's direction !=
      // base direction .
      UNSAFE_TODO(current_offset++);
    } else {
      for (auto& run : runs_) {
        if (!run) [[unlikely]] {
          continue;
        }
        DCHECK_EQ(run->start_index_, current_offset->offset);
        wtf_size_t last_glyph_of_first_char = 0;
        float uni_dim_offset = current_offset->spacing;
        // It is unfortunate to set glyph_data_'s offsets, but it should be
        // super rare to reach there, so it would not hurt memory usage.
        GlyphOffset glyph_offset = run->IsHorizontal()
                                       ? GlyphOffset(uni_dim_offset, 0)
                                       : GlyphOffset(0, uni_dim_offset);
        auto& glyphs = run->glyph_data_.MutableGlyphs();
        for (wtf_size_t i = 0; i < glyphs.size(); i++) {
          if (glyphs[i].character_index != 0) {
            break;
          }
          run->glyph_data_.SetOffsetAt(i, glyph_offset);
          last_glyph_of_first_char = i;
        }
        glyphs[last_glyph_of_first_char].AddAdvance(uni_dim_offset);
        has_vertical_offsets_ |= (glyph_offset.y() != 0);
        run->width_ += uni_dim_offset;
        UNSAFE_TODO(current_offset++);
        break;
      }
    }
  }

  for (auto& run : runs_) {
    if (!run) [[unlikely]] {
      continue;
    }
    if (current_offset == offset_end) {
      break;
    }
    wtf_size_t offset = current_offset->offset;
    DCHECK_GE(offset, run->start_index_);
    wtf_size_t offset_in_run = offset - run->start_index_;
    if (offset_in_run > run->num_characters_) {
      continue;
    }

    float total_space_for_run = 0;
    auto& glyphs = run->glyph_data_.MutableGlyphs();
    for (wtf_size_t i = 0; i < glyphs.size(); i++) {
      // `character_index` may repeat or skip. Add the spacing to the glyph
      // before the first one that is equal to or greater than `offset_in_run`.
      wtf_size_t next_character_index;
      if (i + 1 < glyphs.size()) {
        next_character_index = glyphs[i + 1].character_index;
      } else {
        next_character_index = run->num_characters_;
      }
      bool should_add_spacing;
      if (blink::IsLtr(kDirection)) {
        // In the following example, add the spacing to the glyph 2 if the
        // `offset_in_run` is 1, 2, or 3.
        //   Glyph|0|1|2|3|4|5|
        //   Char |0|0|0|3|3|4|
        should_add_spacing = next_character_index >= offset_in_run;
      } else {
        // TODO(crbug.com/1463890): RTL might need more considerations, both
        // the protocol and the logic.
        // In the following example, add the spacing to the glyph 2 if the
        // `offset_in_run` is 1, 2, or 3.
        //   Glyph|0|1|2|3|4|5|
        //   Char |4|3|3|0|0|0|
        if (offset_in_run == run->num_characters_) {
          // Except when adding to the end of the run. In that case, add to the
          // last glyph.
          should_add_spacing = i == run->NumGlyphs() - 1;
        } else {
          should_add_spacing = next_character_index < offset_in_run;
        }
      }
      if (should_add_spacing) {
        HarfBuzzRunGlyphData& glyph_data = glyphs[i];
        glyph_data.AddAdvance(current_offset->spacing);
        total_space_for_run += current_offset->spacing;

        ShapeResultCharacterData& data = CharacterData(offset - 1);
        DCHECK(!data.has_auto_spacing_after);
        data.has_auto_spacing_after = true;

        if (UNSAFE_TODO(++current_offset) == offset_end) {
          break;
        }
        offset = current_offset->offset;
        DCHECK_GE(offset, run->start_index_);
        offset_in_run = offset - run->start_index_;
      }
    }
    run->width_ += total_space_for_run;
  }
#if 0
  // TODO(crbug.com/333698368): Disable the DCHECK for now to unblock VS test.
  DCHECK(current_offset == offset_end);  // Check if all offsets are consumed.
#endif
  // `width_` will be updated in `RecalcCharacterPositions()`.
}

const ShapeResult* ShapeResult::UnapplyAutoSpacing(
    float spacing_width,
    wtf_size_t start_offset,
    wtf_size_t break_offset) const {
  DCHECK_GE(start_offset, StartIndex());
  DCHECK_GT(break_offset, start_offset);
  DCHECK_LE(break_offset, EndIndex());
  DCHECK(HasAutoSpacingBefore(break_offset));

  // Create a `ShapeResult` for the character before `break_offset`.
  ShapeResult* sub_range = SubRange(start_offset, break_offset);

  // Remove the auto-spacing from the last glyph.
  for (const Member<ShapeResultRun>& run :
       std::views::reverse(sub_range->runs_)) {
    if (!run->NumGlyphs()) [[unlikely]] {
      continue;
    }
    HarfBuzzRunGlyphData& last_glyph = run->glyph_data_.MutableGlyphs().back();
    DCHECK_GE(last_glyph.advance.ToFloat(), spacing_width);
    last_glyph.AddAdvance(-spacing_width);
    run->width_ -= spacing_width;
    sub_range->width_ -= spacing_width;
    break;
  }
  return sub_range;
}

wtf_size_t ShapeResult::AdjustOffsetForAutoSpacing(float spacing_width,
                                                   wtf_size_t offset,
                                                   float position) const {
  DCHECK(!character_position_.empty());
  DCHECK(HasAutoSpacingAfter(offset));
  DCHECK_GE(offset, StartIndex());
  offset -= StartIndex();
  DCHECK_LT(offset, NumCharacters());
  // If the next character fits in `position + spacing_width`, then advance
  // the break offset. The auto-spacing at line edges will be removed by
  // `UnapplyAutoSpacing`.
  if (IsLtr()) {
    position += spacing_width;
    if (offset + 1 < NumCharacters()) {
      const ShapeResultCharacterData& data = character_position_[offset + 1];
      if (data.x_position <= position) {
        ++offset;
      }
    } else {
      if (Width() <= position) {
        offset = NumCharacters();
      }
    }
  } else {
    position -= spacing_width;
    if (offset + 1 < NumCharacters()) {
      const ShapeResultCharacterData& data = character_position_[offset + 1];
      if (data.x_position >= position) {
        ++offset;
      }
    } else {
      if (Width() <= -position) {
        offset = NumCharacters();
      }
    }
  }
  return offset + StartIndex();
}

namespace {

float HarfBuzzPositionToFloat(hb_position_t value) {
  return static_cast<float>(value) / (1 << 16);
}

inline TextRunLayoutUnit HarfBuzzPositionToTextLayoutUnit(hb_position_t value) {
  return TextRunLayoutUnit::FromFixed<16>(value);
}

template <typename T, typename GetArray>
base::span<const T> HbBufferSpan(GetArray get_array, hb_shim::Buffer* buffer) {
  unsigned length = 0;
  T* data = get_array(buffer, &length);
  // Positions may be null during a shaping callback.
  if (!data) [[unlikely]] {
    return {};
  }
  // SAFETY: The HarfBuzz C API exposes this array only as a pointer and
  // element count. It guarantees that `data` points to `length` elements owned
  // by `buffer`.
  return UNSAFE_BUFFERS(base::span(base::unchecked, data, length));
}

// Checks whether it's safe to break without reshaping before the given glyph.
SafeToBreak SafeToBreakBefore(base::span<const hb_glyph_info_t> glyph_infos,
                              wtf_size_t i,
                              TextDirection direction) {
  CHECK(!glyph_infos.empty());
  // Compare with the preceding glyph in reading order.
  const size_t pair_start =
      direction == TextDirection::kLtr ? size_t{i} - 1u : size_t{i};
  if (pair_start >= glyph_infos.size() - 1u) {
    return SafeToBreak::kSafe;
  }
  const base::span<const hb_glyph_info_t, 2u> pair =
      glyph_infos.subspan(pair_start).first<2u>();

  if (pair[0].cluster == pair[1].cluster) {
    return SafeToBreak::kUnsafe;
  }

  // The HB_GLYPH_FLAG_UNSAFE_TO_BREAK flag is set for all glyphs in a
  // given cluster so we only need to check the last one.
  const hb_glyph_info_t& glyph =
      direction == TextDirection::kLtr ? pair[1] : pair[0];
  hb_glyph_flags_t flags = hb_glyph_info_get_glyph_flags(&glyph);
  return (flags & HB_GLYPH_FLAG_UNSAFE_TO_BREAK) ? SafeToBreak::kUnsafe
                                                 : SafeToBreak::kSafe;
}

}  // anonymous namespace

bool ShapeResultRun::TryComputeCompactGlyphPositions(
    base::span<const hb_glyph_info_t> glyph_infos,
    base::span<const hb_glyph_position_t> glyph_positions) {
  if (!CanUseMonospaceGlyphCompaction(
          base::checked_cast<wtf_size_t>(glyph_infos.size()))) {
    return false;
  }

  const auto GetCompactableGlyph = [glyph_infos, glyph_positions,
                                    start_index =
                                        start_index_](wtf_size_t glyph_index) {
    const hb_glyph_info_t& glyph = glyph_infos[glyph_index];
    const hb_glyph_position_t& position = glyph_positions[glyph_index];
    CHECK_GE(glyph.cluster, start_index);
    const wtf_size_t character_index = glyph.cluster - start_index;
    const bool has_offset = position.x_offset != 0 || position.y_offset != 0;

    // Forward or reverse identity clusters make every glyph a boundary; only
    // HarfBuzz's flag remains.
    const bool is_safe_to_break_before =
        character_index == 0 || !(hb_glyph_info_get_glyph_flags(&glyph) &
                                  HB_GLYPH_FLAG_UNSAFE_TO_BREAK);
    return GlyphDataCollection::CompactableGlyph{
        .glyph = static_cast<uint16_t>(glyph.codepoint),
        .advance = HarfBuzzPositionToTextLayoutUnit(position.x_advance),
        .character_index = character_index,
        .has_offset = has_offset,
        .is_safe_to_break_before = is_safe_to_break_before};
  };
  if (!glyph_data_.TryMakeCompactFrom(
          base::checked_cast<wtf_size_t>(glyph_infos.size()), IsRtl(),
          GetCompactableGlyph)) {
    return false;
  }

  // Compute the total advance in fixed point, as in the full storage path.
  const InlineLayoutUnit total_advance =
      glyph_data_.CompactAdvance().To<InlineLayoutUnit>() *
      base::checked_cast<wtf_size_t>(glyph_infos.size());
  width_ = total_advance.ClampNegativeToZero().ToFloat();
#if EXPENSIVE_DCHECKS_ARE_ON()
  CheckConsistency();
#endif
  return true;
}

// This function computes the number of glyphs and characters that can fit into
// this ShapeResultRun.
//
// HarfBuzzRunGlyphData has a limit kMaxCharacterIndex for the character index
// in order to packsave memory. Also, ShapeResultRun has kMaxGlyphs to make the
// number of glyphs predictable and to minimize the buffer reallocations.
void ShapeResultRun::LimitNumGlyphs(wtf_size_t start_glyph,
                                    wtf_size_t* num_glyphs_in_out,
                                    wtf_size_t* num_glyphs_removed_out,
                                    const bool is_ltr,
                                    const hb_glyph_info_t* glyph_infos) {
  wtf_size_t num_glyphs = *num_glyphs_in_out;
  CHECK_GT(num_glyphs, 0u);

  // If there were larger character indexes than kMaxCharacterIndex, reduce
  // num_glyphs so that all character indexes can fit to kMaxCharacterIndex.
  // Because code points and glyphs are not always 1:1, we need to check the
  // first and the last cluster.
  const hb_glyph_info_t* left_glyph_info =
      &UNSAFE_TODO(glyph_infos[start_glyph]);
  const hb_glyph_info_t* right_glyph_info =
      &UNSAFE_TODO(left_glyph_info[num_glyphs - 1]);
  wtf_size_t start_cluster;
  if (is_ltr) {
    start_cluster = left_glyph_info->cluster;
    wtf_size_t last_cluster = right_glyph_info->cluster;
    wtf_size_t max_cluster =
        start_cluster + HarfBuzzRunGlyphData::kMaxCharacterIndex;
    if (last_cluster > max_cluster) [[unlikely]] {
      // Limit at |max_cluster| in LTR. If |max_cluster| is 100:
      //   0 1 2 ... 98 99 99 101 101 103 ...
      //                     ^ limit here.
      // Find |glyph_info| where |cluster| <= |max_cluster|.
      const hb_glyph_info_t* limit_glyph_info = std::upper_bound(
          left_glyph_info, UNSAFE_TODO(right_glyph_info + 1), max_cluster,
          [](wtf_size_t cluster, const hb_glyph_info_t& glyph_info) {
            return cluster < glyph_info.cluster;
          });
      UNSAFE_TODO(--limit_glyph_info);
      CHECK_GT(limit_glyph_info, left_glyph_info);
      CHECK_LT(limit_glyph_info, right_glyph_info);
      DCHECK_LE(limit_glyph_info->cluster, max_cluster);
      // Adjust |right_glyph_info| and recompute dependent variables.
      right_glyph_info = limit_glyph_info;
      num_glyphs = base::checked_cast<wtf_size_t>(right_glyph_info -
                                                  left_glyph_info + 1);
      num_characters_ =
          UNSAFE_TODO(right_glyph_info[1].cluster) - start_cluster;
    }
  } else {
    start_cluster = right_glyph_info->cluster;
    wtf_size_t last_cluster = left_glyph_info->cluster;
    wtf_size_t max_cluster =
        start_cluster + HarfBuzzRunGlyphData::kMaxCharacterIndex;
    if (last_cluster > max_cluster) [[unlikely]] {
      // Limit the right edge, which is in the reverse order in RTL.
      // If |min_cluster| is 3:
      //   103 102 ... 4 4 2 2 ...
      //                  ^ limit here.
      // Find |glyph_info| where |cluster| >= |min_cluster|.
      wtf_size_t min_cluster =
          last_cluster - HarfBuzzRunGlyphData::kMaxCharacterIndex;
      DCHECK_LT(start_cluster, min_cluster);
      const hb_glyph_info_t* limit_glyph_info = std::upper_bound(
          left_glyph_info, UNSAFE_TODO(right_glyph_info + 1), min_cluster,
          [](wtf_size_t cluster, const hb_glyph_info_t& glyph_info) {
            return cluster > glyph_info.cluster;
          });
      UNSAFE_TODO(--limit_glyph_info);
      CHECK_GT(limit_glyph_info, left_glyph_info);
      CHECK_LT(limit_glyph_info, right_glyph_info);
      DCHECK_GE(limit_glyph_info->cluster, min_cluster);
      // Adjust |right_glyph_info| and recompute dependent variables.
      right_glyph_info = limit_glyph_info;
      start_cluster = right_glyph_info->cluster;
      num_glyphs = base::checked_cast<wtf_size_t>(right_glyph_info -
                                                  left_glyph_info + 1);
      start_index_ = start_cluster;
      num_characters_ = last_cluster - UNSAFE_TODO(right_glyph_info[1].cluster);
    }
  }

  // num_glyphs maybe still larger than kMaxGlyphs after it was reduced to fit
  // to kMaxCharacterIndex. Reduce to kMaxGlyphs if so.
  *num_glyphs_removed_out = 0;
  if (num_glyphs > HarfBuzzRunGlyphData::kMaxGlyphs) [[unlikely]] {
    const wtf_size_t old_num_glyphs = num_glyphs;
    num_glyphs = HarfBuzzRunGlyphData::kMaxGlyphs;

    // If kMaxGlyphs is not a cluster boundary, reduce further until the last
    // boundary.
    const wtf_size_t end_cluster =
        UNSAFE_TODO(glyph_infos[start_glyph + num_glyphs].cluster);
    for (; num_glyphs; num_glyphs--) {
      if (UNSAFE_TODO(glyph_infos[start_glyph + num_glyphs - 1].cluster) !=
          end_cluster) {
        break;
      }
    }

    if (!num_glyphs) {
      // Extreme edge case when kMaxGlyphs is one grapheme cluster. We don't
      // have much choices, just cut at kMaxGlyphs.
      num_glyphs = HarfBuzzRunGlyphData::kMaxGlyphs;
      *num_glyphs_removed_out = old_num_glyphs - num_glyphs;
    } else if (is_ltr) {
      num_characters_ = end_cluster - start_cluster;
      DCHECK(num_characters_);
    } else {
      num_characters_ =
          UNSAFE_TODO(glyph_infos[start_glyph].cluster) - end_cluster;
      // Cutting the right end glyphs means cutting the start characters.
      start_index_ =
          UNSAFE_TODO(glyph_infos[start_glyph + num_glyphs - 1].cluster);
      DCHECK(num_characters_);
    }
  }
  DCHECK_LE(num_glyphs, HarfBuzzRunGlyphData::kMaxGlyphs);

  if (num_glyphs == *num_glyphs_in_out)
    return;
  glyph_data_.Shrink(num_glyphs);
  *num_glyphs_in_out = num_glyphs;
}

// Computes glyph positions, sets advance and offset of each glyph to
// ShapeResultRun.
template <bool kIsHorizontalRun>
void ShapeResult::ComputeGlyphPositions(ShapeResultRun* run,
                                        wtf_size_t start_glyph,
                                        wtf_size_t num_glyphs,
                                        hb_shim::Buffer* harfbuzz_buffer) {
  DCHECK_EQ(kIsHorizontalRun, run->IsHorizontal());
  const wtf_size_t start_cluster = run->StartIndex();
  DCHECK_LE(num_glyphs, HarfBuzzRunGlyphData::kMaxGlyphs);

  const base::span<const hb_glyph_info_t> glyph_infos =
      HbBufferSpan<hb_glyph_info_t>(hb_shim::buffer_get_glyph_infos,
                                    harfbuzz_buffer)
          .subspan(start_glyph, num_glyphs);
  const base::span<const hb_glyph_position_t> glyph_positions =
      HbBufferSpan<hb_glyph_position_t>(hb_shim::buffer_get_glyph_positions,
                                        harfbuzz_buffer)
          .subspan(start_glyph, num_glyphs);

  if constexpr (kIsHorizontalRun) {
    if (RuntimeEnabledFeatures::MonospaceGlyphCompactionEnabled() &&
        run->TryComputeCompactGlyphPositions(glyph_infos, glyph_positions))
        [[unlikely]] {
      return;
    }
  }

  // Compute glyph_origin in physical, since offsets of glyphs are in physical.
  // It's the caller's responsibility to convert to logical.
  InlineLayoutUnit total_advance;
  bool has_vertical_offsets = !kIsHorizontalRun;
  auto& glyph_data = run->glyph_data_.MutableGlyphs();

  // HarfBuzz returns result in visual order, no need to flip for RTL.
  for (wtf_size_t i = 0; i < num_glyphs; ++i) {
    const hb_glyph_info_t glyph = glyph_infos[i];
    const hb_glyph_position_t& pos = glyph_positions[i];

    // One out of x_advance and y_advance is zero, depending on
    // whether the buffer direction is horizontal or vertical.
    // Convert to float and negate to avoid integer-overflow for ULONG_MAX.
    const TextRunLayoutUnit advance =
        kIsHorizontalRun ? HarfBuzzPositionToTextLayoutUnit(pos.x_advance)
                         : -HarfBuzzPositionToTextLayoutUnit(pos.y_advance);

    DCHECK_GE(glyph.cluster, start_cluster);
    const uint16_t character_index = glyph.cluster - start_cluster;
    DCHECK_LE(character_index, HarfBuzzRunGlyphData::kMaxCharacterIndex);
    DCHECK_LT(character_index, run->num_characters_);
    glyph_data[i] = {glyph.codepoint, character_index,
                     SafeToBreakBefore(glyph_infos, i, Direction()), advance};

    // Offset is primarily used when painting glyphs. Keep it in physical.
    if (pos.x_offset || pos.y_offset) [[unlikely]] {
      has_vertical_offsets |= (pos.y_offset != 0);
      const GlyphOffset offset(HarfBuzzPositionToFloat(pos.x_offset),
                               -HarfBuzzPositionToFloat(pos.y_offset));
      run->glyph_data_.SetOffsetAt(i, offset);
    }

    total_advance += advance;
  }

  run->width_ = total_advance.ClampNegativeToZero().ToFloat();
  has_vertical_offsets_ |= has_vertical_offsets;
#if EXPENSIVE_DCHECKS_ARE_ON()
  run->CheckConsistency();
#endif
}

void ShapeResult::InsertRun(ShapeResultRun* run,
                            wtf_size_t start_glyph,
                            wtf_size_t num_glyphs,
                            wtf_size_t* next_start_glyph,
                            hb_shim::Buffer* harfbuzz_buffer) {
  DCHECK_GT(num_glyphs, 0u);

  const hb_glyph_info_t* glyph_infos =
      hb_shim::buffer_get_glyph_infos(harfbuzz_buffer, nullptr);
  const bool is_ltr =
      HB_DIRECTION_IS_FORWARD(hb_shim::buffer_get_direction(harfbuzz_buffer));
  // num_glyphs_removed will be non-zero if the first grapheme cluster of |run|
  // is too big to fit in a single run, in which case it is truncated and the
  // truncated glyphs won't be inserted into any run.
  wtf_size_t num_glyphs_removed = 0;
  run->LimitNumGlyphs(start_glyph, &num_glyphs, &num_glyphs_removed, is_ltr,
                      glyph_infos);
  *next_start_glyph = start_glyph + run->NumGlyphs() + num_glyphs_removed;

  if (run->IsHorizontal()) {
    // Inserting a horizontal run into a horizontal or vertical result.
    ComputeGlyphPositions<true>(run, start_glyph, num_glyphs, harfbuzz_buffer);
  } else {
    // Inserting a vertical run to a vertical result.
    ComputeGlyphPositions<false>(run, start_glyph, num_glyphs, harfbuzz_buffer);
  }
  width_ += run->width_;

  InsertRun(run);
}

void ShapeResult::InsertRun(ShapeResultRun* run) {
  // The runs are stored in result->m_runs in visual order. For LTR, we place
  // the run to be inserted before the next run with a bigger character start
  // index.
  const auto ltr_comparer = [](const Member<ShapeResultRun>& run,
                               wtf_size_t start_index) {
    return run->start_index_ < start_index;
  };

  // For RTL, we place the run before the next run with a lower character
  // index. Otherwise, for both directions, at the end.
  const auto rtl_comparer = [](const Member<ShapeResultRun>& run,
                               wtf_size_t start_index) {
    return run->start_index_ > start_index;
  };

  auto it = std::lower_bound(runs_.begin(), runs_.end(), run->start_index_,
                             run->IsLtr() ? ltr_comparer : rtl_comparer);
  if (it != runs_.end()) {
    runs_.insert(CheckedDistance(runs_.begin(), it), run);
  } else {
    // If we didn't find an existing slot to place it, append.
    runs_.push_back(run);
  }
}

ShapeResultRun* ShapeResult::InsertRunForTesting(
    wtf_size_t start_index,
    wtf_size_t num_characters,
    TextDirection direction,
    Vector<uint16_t> safe_break_offsets) {
  auto* run = MakeGarbageCollected<ShapeResultRun>(
      nullptr, blink::IsLtr(direction) ? HB_DIRECTION_LTR : HB_DIRECTION_RTL,
      CanvasRotationInVertical::kRegular, HB_SCRIPT_COMMON, start_index,
      num_characters, num_characters);
  auto& glyphs = run->glyph_data_.MutableGlyphs();
  for (wtf_size_t i = 0; i < glyphs.size(); ++i) {
    glyphs[i] = {0, i, SafeToBreak::kUnsafe, TextRunLayoutUnit()};
  }
  for (uint16_t offset : safe_break_offsets) {
    glyphs[offset].SetSafeToBreakBefore(SafeToBreak::kSafe);
  }
  // RTL runs have glyphs in the descending order of character_index.
  if (IsRtl()) {
    run->glyph_data_.Reverse();
  }
  InsertRun(run);
  return run;
}

// Moves runs at (run_size_before, end) to the front of |runs_|.
//
// Runs in RTL result are in visual order, and that new runs should be
// prepended. This function adjusts the run order after runs were appended.
void ShapeResult::ReorderRtlRuns(wtf_size_t run_size_before) {
  DCHECK(IsRtl());
  DCHECK_GT(runs_.size(), run_size_before);
  if (runs_.size() == run_size_before + 1) {
    if (!run_size_before)
      return;
    ShapeResultRun* new_run = runs_.back();
    runs_.pop_back();
    runs_.push_front(new_run);
    return;
  }

  // |push_front| is O(n) that we should not call it multiple times.
  // Create a new list in the correct order and swap it.
  HeapVector<Member<ShapeResultRun>, 1> new_runs;
  new_runs.ReserveInitialCapacity(runs_.size());
  new_runs.append_range(base::span(runs_).subspan(run_size_before));

  // Then append existing runs.
  new_runs.append_range(base::span(runs_).first(run_size_before));
  runs_.swap(new_runs);
}

void ShapeResult::CopyRange(wtf_size_t start_offset,
                            wtf_size_t end_offset,
                            ShapeResult* target) const {
  wtf_size_t run_index = 0;
  CopyRangeInternal(run_index, start_offset, end_offset, target);
}

void ShapeResult::CopyRanges(const ShapeRange* ranges,
                             wtf_size_t num_ranges) const {
  DCHECK_GT(num_ranges, 0u);

  // Ranges are in logical order so for RTL the ranges are proccessed back to
  // front to ensure that they're in a sequential visual order with regards to
  // the runs.
  if (IsRtl()) {
    wtf_size_t run_index = 0;
    wtf_size_t last_range = num_ranges - 1;
    for (wtf_size_t i = 0; i < num_ranges; ++i) {
      const ShapeRange& range = UNSAFE_TODO(ranges[last_range - i]);
#if DCHECK_IS_ON()
      DCHECK_GE(range.end, range.start);
      if (i != last_range)
        DCHECK_GE(range.start, UNSAFE_TODO(ranges[last_range - (i + 1)].end));
#endif
      run_index =
          CopyRangeInternal(run_index, range.start, range.end, range.target);
    }
    return;
  }

  wtf_size_t run_index = 0;
  for (wtf_size_t i = 0; i < num_ranges; ++i) {
    const ShapeRange& range = UNSAFE_TODO(ranges[i]);
#if DCHECK_IS_ON()
    DCHECK_GE(range.end, range.start);
    if (i)
      DCHECK_GE(range.start, UNSAFE_TODO(ranges[i - 1].end));
#endif
    run_index =
        CopyRangeInternal(run_index, range.start, range.end, range.target);
  }
}

wtf_size_t ShapeResult::CopyRangeInternal(wtf_size_t run_index,
                                          wtf_size_t start_offset,
                                          wtf_size_t end_offset,
                                          ShapeResult* target) const {
#if DCHECK_IS_ON()
  wtf_size_t target_num_characters_before = target->num_characters_;
#endif

  target->is_applied_spacing_ |= is_applied_spacing_;

  // When |target| is empty, its character indexes are the specified sub range
  // of |this|. Otherwise the character indexes are renumbered to be continuous.
  //
  // Compute the diff of index and the number of characters from the source
  // ShapeResult and given offsets, because computing them from runs/parts can
  // be inaccurate when all characters in a run/part are missing.
  int index_diff;
  if (!target->num_characters_) {
    index_diff = 0;
    target->start_index_ = start_offset;
  } else {
    index_diff = target->EndIndex() - std::max(start_offset, StartIndex());
  }
  target->num_characters_ +=
      std::min(end_offset, EndIndex()) - std::max(start_offset, StartIndex());

  wtf_size_t target_run_size_before = target->runs_.size();
  bool should_merge = !target->runs_.empty();
  bool has_glyphs = false;
  for (; run_index < runs_.size(); run_index++) {
    const auto& run = runs_[run_index];
    wtf_size_t run_start = run->start_index_;
    wtf_size_t run_end = run_start + run->num_characters_;

    if (start_offset < run_end && end_offset > run_start) {
      wtf_size_t start =
          start_offset > run_start ? start_offset - run_start : 0;
      wtf_size_t end = std::min(end_offset, run_end) - run_start;
      DCHECK(end > start);

      if (ShapeResultRun* sub_run = run->CreateSubRun(start, end)) {
        sub_run->start_index_ += index_diff;
        target->width_ += sub_run->width_;
        has_glyphs |= sub_run->glyph_data_.size();
        if (auto* merged_run =
                should_merge ? target->runs_.back()->MergeIfPossible(*sub_run)
                             : nullptr) {
          target->runs_.back() = merged_run;
        } else {
          target->runs_.push_back(sub_run);
        }
        ShapeResultRun* const back = target->runs_.back().Get();
        if (RuntimeEnabledFeatures::MonospaceGlyphCompactionEnabled() &&
            back->CanUseMonospaceGlyphCompaction(back->glyph_data_.size()))
            [[unlikely]] {
          back->glyph_data_.TryMakeCompact(back->IsRtl());
        }
      }
      should_merge = false;

      // No need to process runs after the end of the range.
      if ((IsLtr() && end_offset <= run_end) ||
          (IsRtl() && start_offset >= run_start)) {
        break;
      }
    }
  }

  if (!has_glyphs) {
    return run_index;
  }

  // Runs in RTL result are in visual order, and that new runs should be
  // prepended. Reorder appended runs.
  DCHECK_EQ(IsRtl(), target->IsRtl());
  if (IsRtl() && target->runs_.size() != target_run_size_before) [[unlikely]] {
    target->ReorderRtlRuns(target_run_size_before);
  }

  target->has_vertical_offsets_ |= has_vertical_offsets_;

#if DCHECK_IS_ON()
  DCHECK_EQ(
      target->num_characters_ - target_num_characters_before,
      std::min(end_offset, EndIndex()) - std::max(start_offset, StartIndex()));
#endif
#if EXPENSIVE_DCHECKS_ARE_ON()
  target->CheckConsistency();
#endif

  return run_index;
}

ShapeResult* ShapeResult::SubRange(wtf_size_t start_offset,
                                   wtf_size_t end_offset) const {
  ShapeResult* sub_range = MakeGarbageCollected<ShapeResult>(0, 0, Direction());
  CopyRange(start_offset, end_offset, sub_range);
  return sub_range;
}

const ShapeResult* ShapeResult::CopyAdjustedOffset(
    wtf_size_t start_index) const {
  ShapeResult* result = MakeGarbageCollected<ShapeResult>(*this);

  if (start_index > result->StartIndex()) {
    wtf_size_t delta = start_index - result->StartIndex();
    for (auto& run : result->runs_)
      run->start_index_ += delta;
  } else {
    wtf_size_t delta = result->StartIndex() - start_index;
    for (auto& run : result->runs_) {
      DCHECK(run->start_index_ >= delta);
      run->start_index_ -= delta;
    }
  }

  result->start_index_ = start_index;
  return result;
}

#if DCHECK_IS_ON()
bool ShapeResult::operator==(const ShapeResult& other) const {
  if (runs_.size() != other.runs_.size()) {
    return false;
  }

  for (wtf_size_t i = 0u; i < runs_.size(); ++i) {
    if (!base::ValuesEquivalent(runs_[i], other.runs_[i])) {
      return false;
    }
  }

  // We don't check `character_position_` or `width_` which can differ
  // depending if `RecalcCharacterPositions` has been called.
  return start_index_ == other.start_index_ &&
         num_characters_ == other.num_characters_ &&
         direction_ == other.direction_ &&
         has_vertical_offsets_ == other.has_vertical_offsets_ &&
         is_applied_spacing_ == other.is_applied_spacing_;
}

void ShapeResult::CheckConsistency() const {
  if (runs_.empty()) {
    DCHECK_EQ(0u, num_characters_);
    return;
  }

  for (const auto& run : runs_)
    run->CheckConsistency();

  const wtf_size_t start_index = StartIndex();
  wtf_size_t index = start_index;
  if (IsLtr()) {
    for (const auto& run : runs_) {
      // Characters maybe missing, but must be in increasing order.
      DCHECK_GE(run->start_index_, index);
      index = run->start_index_ + run->num_characters_;
    }
  } else {
    // RTL on Mac may not have runs for the all characters. crbug.com/774034
    index = runs_.back()->start_index_;
    for (const auto& run : std::views::reverse(runs_)) {
      DCHECK_GE(run->start_index_, index);
      index = run->start_index_ + run->num_characters_;
    }
  }
  const wtf_size_t end_index = EndIndex();
  DCHECK_LE(index, end_index);
  DCHECK_EQ(end_index - start_index, num_characters_);
}
#endif

const ShapeResult* ShapeResult::CreateForTabulationCharacters(
    const Font* font,
    TextDirection direction,
    const TabSize& tab_size,
    float position,
    wtf_size_t start_index,
    wtf_size_t length) {
  DCHECK_GT(length, 0u);
  const SimpleFontData* font_data = font->PrimaryFontForTabSize();
  DCHECK(font_data);
  ShapeResult* result =
      MakeGarbageCollected<ShapeResult>(start_index, length, direction);
  result->has_vertical_offsets_ =
      font_data->PlatformData().IsVerticalAnyUpright();
  // Tab characters are always LTR or RTL, not TTB, even when
  // isVerticalAnyUpright().
  hb_direction_t hb_direction =
      blink::IsLtr(direction) ? HB_DIRECTION_LTR : HB_DIRECTION_RTL;
  // Only the advance of the first tab is affected by |position|.
  TextRunLayoutUnit advance = TextRunLayoutUnit::FromFloatRound(
      font->TabWidth(font_data, tab_size, position));
  do {
    wtf_size_t run_length = std::min(length, HarfBuzzRunGlyphData::kMaxGlyphs);
    ShapeResultRun* run = MakeGarbageCollected<ShapeResultRun>(
        font_data, hb_direction, CanvasRotationInVertical::kRegular,
        HB_SCRIPT_COMMON, start_index, run_length, run_length);
    auto& glyphs = run->glyph_data_.MutableGlyphs();
    InlineLayoutUnit run_width;
    for (wtf_size_t i = 0; i < run_length; ++i) {
      // 2nd and following tabs start at a tab stop.
      if (i == 1) {
        advance = TextRunLayoutUnit::FromFloatRound(
            RuntimeEnabledFeatures::TabStopThresholdChEnabled()
                ? font->TabWidth(font_data, tab_size, 0)
                : font->TabWidth(font_data, tab_size));
      }
      const wtf_size_t index = blink::IsLtr(direction) ? i : length - 1 - i;
      glyphs[i] = {font_data->SpaceGlyph(), index, SafeToBreak::kSafe, advance};
      run_width += advance;
    }
    run->width_ = run_width;
    result->width_ += run->width_;
    result->runs_.push_back(run);
    DCHECK_GE(length, run_length);
    length -= run_length;
    start_index += run_length;
  } while (length);
  return result;
}

const ShapeResult* ShapeResult::CreateForSpaces(const Font* font,
                                                TextDirection direction,
                                                wtf_size_t start_index,
                                                wtf_size_t length,
                                                float width) {
  DCHECK_GT(length, 0u);
  const SimpleFontData* font_data = font->PrimaryFont();
  DCHECK(font_data);
  ShapeResult* result =
      MakeGarbageCollected<ShapeResult>(start_index, length, direction);
  result->has_vertical_offsets_ =
      font_data->PlatformData().IsVerticalAnyUpright();
  hb_direction_t hb_direction =
      blink::IsLtr(direction) ? HB_DIRECTION_LTR : HB_DIRECTION_RTL;
  ShapeResultRun* run = MakeGarbageCollected<ShapeResultRun>(
      font_data, hb_direction, CanvasRotationInVertical::kRegular,
      HB_SCRIPT_COMMON, start_index, length, length);
  result->width_ = run->width_ = width;
  length = run->NumGlyphs();
  auto& glyphs = run->glyph_data_.MutableGlyphs();
  TextRunLayoutUnit glyph_width = TextRunLayoutUnit::FromFloatRound(width);
  for (wtf_size_t i = 0; i < length; ++i) {
    const wtf_size_t index = blink::IsLtr(direction) ? i : length - 1 - i;
    glyphs[i] = {font_data->SpaceGlyph(), index, SafeToBreak::kSafe,
                 glyph_width};
    glyph_width = TextRunLayoutUnit();
  }
  result->runs_.push_back(run);
  return result;
}

const ShapeResult* ShapeResult::CreateForStretchyMathOperator(
    const Font* font,
    TextDirection direction,
    Glyph glyph_variant,
    float stretch_size) {
  wtf_size_t start_index = 0;
  wtf_size_t num_characters = 1;
  ShapeResult* result =
      MakeGarbageCollected<ShapeResult>(start_index, num_characters, direction);

  hb_direction_t hb_direction = HB_DIRECTION_LTR;
  wtf_size_t glyph_index = 0;
  ShapeResultRun* run = MakeGarbageCollected<ShapeResultRun>(
      font->PrimaryFont(), hb_direction, CanvasRotationInVertical::kRegular,
      HB_SCRIPT_COMMON, start_index, 1 /* num_glyph */, num_characters);
  run->glyph_data_.MutableGlyphs()[glyph_index] = {
      glyph_variant, 0 /* character index */, SafeToBreak::kSafe,
      TextRunLayoutUnit::FromFloatRound(stretch_size)};
  run->width_ = std::max(0.0f, stretch_size);

  result->width_ = run->width_;
  result->runs_.push_back(run);

  return result;
}

const ShapeResult* ShapeResult::CreateForStretchyMathOperator(
    const Font* font,
    TextDirection direction,
    OpenTypeMathStretchData::StretchAxis stretch_axis,
    const OpenTypeMathStretchData::AssemblyParameters& assembly_parameters) {
  DCHECK(!assembly_parameters.parts.empty());
  DCHECK_LE(assembly_parameters.glyph_count, HarfBuzzRunGlyphData::kMaxGlyphs);

  bool is_horizontal_assembly =
      stretch_axis == OpenTypeMathStretchData::StretchAxis::Horizontal;
  wtf_size_t start_index = 0;
  wtf_size_t num_characters = 1;
  ShapeResult* result =
      MakeGarbageCollected<ShapeResult>(start_index, num_characters, direction);

  hb_direction_t hb_direction =
      is_horizontal_assembly ? HB_DIRECTION_LTR : HB_DIRECTION_TTB;
  ShapeResultRun* run = MakeGarbageCollected<ShapeResultRun>(
      font->PrimaryFont(), hb_direction, CanvasRotationInVertical::kRegular,
      HB_SCRIPT_COMMON, start_index, assembly_parameters.glyph_count,
      num_characters);
  auto& glyphs = run->glyph_data_.MutableGlyphs();

  float overlap = assembly_parameters.connector_overlap;
  wtf_size_t part_index = 0;
  for (const auto& part : assembly_parameters.parts) {
    wtf_size_t repetition_count =
        part.is_extender ? assembly_parameters.repetition_count : 1;
    if (!repetition_count)
      continue;
    DCHECK(part_index < assembly_parameters.glyph_count);
    float glyph_ink_ascent;
    if (!is_horizontal_assembly) {
      glyph_ink_ascent = -font->PrimaryFont()->BoundsForGlyph(part.glyph).y();
    }
    for (wtf_size_t repetition_index = 0; repetition_index < repetition_count;
         ++repetition_index) {
      wtf_size_t glyph_index =
          is_horizontal_assembly
              ? part_index
              : assembly_parameters.glyph_count - 1 - part_index;
      float full_advance = glyph_index == assembly_parameters.glyph_count - 1
                               ? part.full_advance
                               : part.full_advance - overlap;
      glyphs[glyph_index] = {
          part.glyph, 0 /* character index */,
          !glyph_index ? SafeToBreak::kSafe : SafeToBreak::kUnsafe,
          TextRunLayoutUnit::FromFloatRound(full_advance)};
      if (!is_horizontal_assembly) {
        GlyphOffset glyph_offset(
            0, -assembly_parameters.stretch_size + glyph_ink_ascent);
        run->glyph_data_.SetOffsetAt(glyph_index, glyph_offset);
        result->has_vertical_offsets_ |= (glyph_offset.y() != 0);
      }
      part_index++;
    }
  }
  run->width_ = std::max(0.0f, assembly_parameters.stretch_size);

  result->width_ = run->width_;
  result->runs_.push_back(run);
  return result;
}

void ShapeResult::ToString(StringBuilder* output) const {
  FormatTo(*output, "#chars={}, dir={}, runs[{}]{{", num_characters_,
           direction_, runs_.size());
  for (wtf_size_t run_index = 0; const auto& run : runs_) {
    FormatTo(*output,
             "{}:{{start={}, #chars={}, dir={}, script={}{}{}{}, glyphs[{}]{{",
             run_index++, run->start_index_, run->num_characters_,
             run->hb_direction_, HB_UNTAG(run->script_),
             run->glyph_data_.size());
    for (wtf_size_t glyph_index = 0; glyph_index < run->glyph_data_.size();
         ++glyph_index) {
      const auto& glyph_data = run->glyph_data_.GlyphAt(glyph_index);
      FormatTo(*output, "{}:{{char={}, glyph={}}}", glyph_index,
               glyph_data.character_index, glyph_data.glyph);
    }
    output->Append("}}");
  }
  output->Append("}");
}

String ShapeResult::ToString() const {
  StringBuilder output;
  ToString(&output);
  return output.ReleaseString();
}

std::ostream& operator<<(std::ostream& ostream,
                         const ShapeResult& shape_result) {
  return ostream << shape_result.ToString();
}

template <bool kIsRtl>
void ShapeResult::ComputePositionData(bool allow_compaction) const {
  wtf_size_t next_character_index = 0;
  InlineLayoutUnit total_advance;
  LayoutUnit last_x_position;
  enum class AdvanceType {
    kUnknown,
    kVariable,
    kMono
  } advance_type =
      allow_compaction ? AdvanceType::kUnknown : AdvanceType::kVariable;
  TextRunLayoutUnit mono_advance;
  wtf_size_t mono_glyph_count = 0;

  // Iterate runs/glyphs in the visual order; i.e., from the left edge
  // regardless of the directionality, so that |x_position| is always in
  // ascending order.
  // TODO(kojii): It does not work when large negative letter-/word-
  // spacing is applied.
  for (const auto& run_ptr : runs_) {
    if (!run_ptr) [[unlikely]] {
      continue;
    }
    const ShapeResultRun& run = *run_ptr;

    // Assumes all runs have the same directionality as the ShapeResult so that
    // |x_position| is in ascending order.
    DCHECK_EQ(IsRtl(), run.IsRtl());

    if (run.glyph_data_.IsCompact()) [[unlikely]] {
      CHECK_EQ(run.glyph_data_.IsCompactRtl(), kIsRtl);
      CHECK_GE(run.start_index_, start_index_);
      const wtf_size_t first_logical_index = run.start_index_ - start_index_;
      CHECK_LE(first_logical_index, num_characters_);
      CHECK_LE(run.glyph_data_.size(), num_characters_ - first_logical_index);
      wtf_size_t first_character_index = first_logical_index;
      LayoutUnit gap_position = last_x_position;
      if constexpr (kIsRtl) {
        first_character_index =
            num_characters_ - first_logical_index - run.glyph_data_.size();
        gap_position = total_advance.ToCeil<LayoutUnit>();
      }

      if (advance_type != AdvanceType::kVariable) {
        if (first_character_index != mono_glyph_count ||
            (advance_type == AdvanceType::kMono &&
             mono_advance != run.glyph_data_.CompactAdvance())) {
          advance_type = AdvanceType::kVariable;
        } else {
          mono_advance = run.glyph_data_.CompactAdvance();
          advance_type = AdvanceType::kMono;
          mono_glyph_count += run.glyph_data_.size();
        }
      }

      CHECK_GE(first_character_index, next_character_index);
      for (wtf_size_t i = next_character_index; i < first_character_index;
           ++i) {
        character_position_[i].SetCachedData(gap_position, false, false);
      }

      for (wtf_size_t glyph_i = 0; glyph_i < run.glyph_data_.size();
           ++glyph_i) {
        last_x_position = total_advance.ToCeil<LayoutUnit>();
        character_position_[first_character_index + glyph_i].SetCachedData(
            last_x_position, true, true);
        total_advance += run.glyph_data_.CompactAdvance();
      }
      next_character_index = first_character_index + run.glyph_data_.size();
      continue;
    }

    for (const HarfBuzzRunGlyphData& glyph_data :
         run.glyph_data_.NonCompactGlyphs()) {
      DCHECK_GE(run.start_index_, start_index_);
      const wtf_size_t logical_index =
          run.start_index_ + glyph_data.character_index - start_index_;

      // Make |character_index| to the visual offset.
      DCHECK_LT(logical_index, num_characters_);
      const wtf_size_t character_index =
          kIsRtl ? num_characters_ - logical_index - 1 : logical_index;

      // If this glyph is the first glyph of a new cluster, set the data.
      // Otherwise, |character_position_[character_index]| is already set.
      // Do not overwrite.
      if (character_index >= num_characters_) {
        // We are not sure why we reach here. See http://crbug.com/1286882
        NOTREACHED();
      }
      if (next_character_index <= character_index) {
        if (next_character_index < character_index) {
          // Multiple glyphs may have the same character index and not all
          // character indices may have glyphs. For character indices without
          // glyphs set the x-position to that of the nearest preceding glyph in
          // the logical order; i.e., the last position for LTR or this position
          // for RTL.
          const LayoutUnit x_position =
              (!kIsRtl ? last_x_position : total_advance.ToCeil<LayoutUnit>());
          for (wtf_size_t i = next_character_index; i < character_index; ++i) {
            DCHECK_LT(i, num_characters_);
            character_position_[i].SetCachedData(x_position, false, false);
          }
        }

        last_x_position = total_advance.ToCeil<LayoutUnit>();
        character_position_[character_index].SetCachedData(
            last_x_position, true, glyph_data.IsSafeToBreakBefore());
      }

      // Track whether this result is "monospace": every glyph maps 1:1 to a
      // character in visual order, all glyphs share a single advance, and every
      // glyph boundary is safe to break. Only then can positions be
      // reconstructed analytically as `advance * visual_offset`.
      // Ligatures, clusters, characters without glyphs, or unsafe boundaries
      // keep the full per-character table.
      switch (advance_type) {
        case AdvanceType::kUnknown:
          if (character_index == mono_glyph_count &&
              glyph_data.IsSafeToBreakBefore()) {
            mono_advance = glyph_data.advance;
            advance_type = AdvanceType::kMono;
            ++mono_glyph_count;
          } else {
            advance_type = AdvanceType::kVariable;
          }
          break;
        case AdvanceType::kMono:
          if (mono_advance != glyph_data.advance ||
              character_index != mono_glyph_count ||
              !glyph_data.IsSafeToBreakBefore()) {
            advance_type = AdvanceType::kVariable;
          } else {
            ++mono_glyph_count;
          }
          break;
        [[likely]] case AdvanceType::kVariable:
          break;
      }

      total_advance += glyph_data.advance;
      next_character_index = character_index + 1;
    }
  }

  // Fill |x_position| for the rest of characters, when they don't have
  // corresponding glyphs.
  if (next_character_index < num_characters_) {
    const LayoutUnit x_position =
        (!kIsRtl ? last_x_position : total_advance.ToCeil<LayoutUnit>());
    for (wtf_size_t i = next_character_index; i < num_characters_; ++i) {
      character_position_[i].SetCachedData(x_position, false, false);
    }
  }

  if (allow_compaction && advance_type == AdvanceType::kMono &&
      NumCharacters() > 1 && mono_glyph_count == num_characters_) {
    // Every glyph shares one advance, maps 1:1 to a character in visual
    // order, and is safe to break before, so positions are
    // `advance * visual_offset`.
    // Keep only that advance (in element 0's union slot) and drop the
    // per-character table; read paths reconstruct positions analytically when
    // `character_position_.size() == 1 && NumCharacters() > 1`.
    character_position_.front().advance = mono_advance;
    character_position_.Shrink(1);
    character_position_.shrink_to_fit();
  }

  width_ = total_advance;
}

bool ShapeResult::TryComputePositionDataFromCompactRuns() const {
  CHECK_GT(num_characters_, 1u);
  CHECK(character_position_.empty());

  wtf_size_t num_glyphs = 0;
  TextRunLayoutUnit shared_advance;
  for (const auto& run : runs_) {
    if (!run) [[unlikely]] {
      continue;
    }
    CHECK_EQ(IsRtl(), run->IsRtl());
    if (!run->glyph_data_.IsCompact() || run->start_index_ < start_index_) {
      return false;
    }

    if (run->glyph_data_.size() > num_characters_ - num_glyphs) {
      return false;
    }
    const wtf_size_t expected_start =
        IsRtl() ? num_characters_ - num_glyphs - run->glyph_data_.size()
                : num_glyphs;
    if (run->start_index_ - start_index_ != expected_start) {
      return false;
    }
    if (num_glyphs && shared_advance != run->glyph_data_.CompactAdvance()) {
      return false;
    }
    shared_advance = run->glyph_data_.CompactAdvance();
    num_glyphs += run->glyph_data_.size();
  }
  if (num_glyphs != num_characters_) {
    return false;
  }

  character_position_.reserve(1);
  character_position_.resize(1);
  ShapeResultCharacterData& first = character_position_.front();
  first.SetCachedData(LayoutUnit(), true, true);
  first.advance = shared_advance;
  width_ = (shared_advance.To<InlineLayoutUnit>() * num_glyphs).ToFloat();
  return true;
}

void ShapeResult::EnsurePositionData(bool allow_compaction) const {
  // `character_position_` holds either the full per-character table or, for a
  // constant-advance (monospace) result, a single compacted entry. Callers that
  // only read positions accept either form. Callers that read or write
  // per-character data (e.g. auto-spacing) pass `allow_compaction = false` and
  // need the full table rebuilt if only the compacted form is present.
  if (!character_position_.empty() &&
      (allow_compaction || character_position_.size() == num_characters_)) {
    return;
  }
  // LTR position-cache compaction predates the glyph compaction feature.
  if (IsRtl() && !RuntimeEnabledFeatures::MonospaceGlyphCompactionEnabled()) {
    allow_compaction = false;
  }
  if (allow_compaction && num_characters_ > 1 &&
      TryComputePositionDataFromCompactRuns()) {
    return;
  }

  character_position_ = HeapVector<ShapeResultCharacterData>(num_characters_);
  RecalcCharacterPositions(allow_compaction);
}

void ShapeResult::RecalcCharacterPositions(bool allow_compaction) const {
  DCHECK(!character_position_.empty());

  if (IsLtr()) {
    ComputePositionData<false>(allow_compaction);
  } else {
    ComputePositionData<true>(allow_compaction);
  }
}

// TODO(eae): Might be worth trying to set midpoint to ~50% more than the number
// of characters in the previous line for the first try. Would cut the number
// of tries in the majority of cases for long strings.
wtf_size_t ShapeResult::CachedOffsetForPosition(LayoutUnit x) const {
  DCHECK(!character_position_.empty());

  // At or before start, return offset *of* the first character.
  // At or beyond the end, return offset *after* the last character.
  const bool rtl = IsRtl();
  const wtf_size_t length = NumCharacters();
  if (x <= 0)
    return !rtl ? 0 : length;
  if (x >= width_) {
    return !rtl ? length : 0;
  }

  if (IsPositionDataCompacted()) [[unlikely]] {
    // Invert `position = advance * visual_offset`, matching the binary search's
    // largest visual offset whose position is <= x.
    const int64_t advance_raw = character_position_.front().advance.RawValue();
    if (advance_raw <= 0) [[unlikely]] {
      return 0;
    }
    static_assert(InlineLayoutUnit::kFractionalBits >=
                  LayoutUnit::kFractionalBits);
    const int64_t x_raw_16 =
        int64_t{x.RawValue()}
        << (InlineLayoutUnit::kFractionalBits - LayoutUnit::kFractionalBits);
    // At the positive saturation limit, all later positions also equal x.
    // Otherwise, ceiling to LayoutUnit preserves the quotient's <= x boundary.
    wtf_size_t visual_offset = length - 1;
    if (!x.MightBeSaturated()) {
      visual_offset =
          std::min(static_cast<wtf_size_t>(x_raw_16 / advance_raw), length - 1);
    }
    if (!rtl) {
      return visual_offset;
    }
    // The border belongs to the logical next character.
    return CachedPositionForOffset(length - visual_offset) == x
               ? length - visual_offset
               : length - visual_offset - 1;
  }
  DCHECK_EQ(character_position_.size(), length);

  // Do a binary search to find the largest x-position that is less than or
  // equal to the supplied x value.
  wtf_size_t low = 0;
  wtf_size_t high = length - 1;
  while (low <= high) {
    wtf_size_t midpoint = low + (high - low) / 2;
    const LayoutUnit x_position = character_position_[midpoint].x_position;
    if (x_position <= x && (midpoint + 1 == length ||
                            character_position_[midpoint + 1].x_position > x)) {
      if (!rtl)
        return midpoint;
      // The border belongs to the logical next character.
      return x_position == x ? length - midpoint : length - midpoint - 1;
    }
    if (x < x_position) {
      high = midpoint - 1;
    } else {
      low = midpoint + 1;
    }
  }

  return 0;
}

LayoutUnit ShapeResult::CachedPositionForOffset(wtf_size_t offset) const {
  DCHECK_GE(offset, 0u);
  DCHECK_LE(offset, num_characters_);
  DCHECK(!character_position_.empty());

  const bool rtl = IsRtl();
  const wtf_size_t length = NumCharacters();
  if (IsPositionDataCompacted()) [[unlikely]] {
    const wtf_size_t visual_offset = rtl ? length - offset : offset;
    if (visual_offset == length) {
      return LayoutUnit::FromFloatCeil(width_);
    }
    // Match the full table's fixed-point accumulation without intermediate
    // rounding. Only the outer edge above uses the float-rounded total width.
    const InlineLayoutUnit position =
        character_position_.front().advance.To<InlineLayoutUnit>() *
        visual_offset;
    return position.ToCeil<LayoutUnit>();
  }
  if (!rtl) {
    if (offset < length) {
      DCHECK_EQ(character_position_.size(), length);
      return character_position_[offset].x_position;
    }
  } else {
    if (offset >= length) {
      return LayoutUnit();
    }
    // Return the left edge of the next character because in RTL, the position
    // is the right edge of the character.
    for (wtf_size_t visual_offset = length - offset - 1; visual_offset < length;
         visual_offset++) {
      if (character_position_[visual_offset].is_cluster_base) {
        return visual_offset + 1 < length
                   ? character_position_[visual_offset + 1].x_position
                   : LayoutUnit::FromFloatCeil(width_);
      }
    }
  }
  return LayoutUnit::FromFloatCeil(width_);
}

LayoutUnit ShapeResult::CachedWidth(wtf_size_t start_offset,
                                    wtf_size_t end_offset) const {
  const wtf_size_t offset_adjust = StartIndex();
  const LayoutUnit start_position =
      CachedPositionForOffset(start_offset - offset_adjust);
  const LayoutUnit end_position =
      CachedPositionForOffset(end_offset - offset_adjust);
  return IsLtr() ? end_position - start_position
                 : start_position - end_position;
}

wtf_size_t ShapeResult::CachedNextSafeToBreakOffset(wtf_size_t offset) const {
  if (IsRtl()) {
    return NextSafeToBreakOffset(offset);
  }

  DCHECK(!character_position_.empty());
  DCHECK_LE(start_index_, offset);

  const wtf_size_t adjusted_offset = offset - start_index_;
  const wtf_size_t length = NumCharacters();
  DCHECK_LT(adjusted_offset, length);

  if (IsPositionDataCompacted()) [[unlikely]] {
    return start_index_ + adjusted_offset;
  }

  for (wtf_size_t i = adjusted_offset; i < length; ++i) {
    if (character_position_[i].safe_to_break_before) {
      return start_index_ + i;
    }
  }

  // Next safe break is at the end of the run.
  return start_index_ + length;
}

wtf_size_t ShapeResult::CachedPreviousSafeToBreakOffset(
    wtf_size_t offset) const {
  if (IsRtl()) {
    return PreviousSafeToBreakOffset(offset);
  }

  DCHECK(!character_position_.empty());
  DCHECK_LE(start_index_, offset);

  const wtf_size_t adjusted_offset = offset - start_index_;
  const wtf_size_t length = NumCharacters();
  DCHECK_LE(adjusted_offset, length);

  // Assume it is always safe to break at the end of the run.
  if (adjusted_offset >= length) {
    return start_index_ + length;
  }

  if (IsPositionDataCompacted()) [[unlikely]] {
    return start_index_ + adjusted_offset;
  }

  for (wtf_size_t i = adjusted_offset + 1; i > 0; --i) {
    if (character_position_[i - 1].safe_to_break_before) {
      return start_index_ + (i - 1);
    }
  }

  // Previous safe break is at the start of the run.
  return start_index_;
}

void ShapeResult::AddRunInfoRanges(const GlyphDataRange& range,
                                   wtf_size_t char_index_offset,
                                   wtf_size_t num_characters,
                                   float width,
                                   float offset,
                                   Vector<CharacterRange>* ranges) {
  Vector<float, 256> character_widths(num_characters);
  if (range.IsCompactSource()) [[unlikely]] {
    if (!range.IsEmpty()) {
      const float advance = range.CompactSourceAdvance().ToFloat();
      const wtf_size_t start =
          range.CompactStartCharacterIndex() - char_index_offset;
      CHECK_LE(start, num_characters);
      const wtf_size_t num_glyphs =
          std::min(range.size(), num_characters - start);
      std::ranges::fill(base::span(character_widths).subspan(start, num_glyphs),
                        advance);
    }
  } else {
    const auto glyphs = range.NonCompactGlyphs();
    std::for_each(
        glyphs.data(), base::to_address(glyphs.end()), [&](const auto& glyph) {
          const wtf_size_t character_index =
              glyph.character_index - char_index_offset;
          // TODO(crbug.com/40156449): This should not happen, but crash logs
          // indicate that this is happening.
          if (character_index >= character_widths.size()) [[unlikely]] {
            NOTREACHED();
          }
          character_widths[character_index] += glyph.advance.ToFloat();
        });
  }

  const bool is_rtl = range.GetRun()->IsRtl();
  if (is_rtl) {
    offset += width;
  }

  for (float character_width : character_widths) {
    float start = offset;
    offset += character_width * (is_rtl ? -1 : 1);
    float end = offset;

    // To match getCharacterRange we flip ranges to ensure start <= end.
    if (end < start)
      ranges->push_back(CharacterRange(end, start, 0, 0));
    else
      ranges->push_back(CharacterRange(start, end, 0, 0));
  }
}

Vector<CharacterRange> ShapeResult::IndividualCharacterRanges() const {
  Vector<CharacterRange> ranges;
  ranges.reserve(NumCharacters());
  float current_x = 0u;

  if (IsRtl()) {
    for (const auto& run : std::views::reverse(runs_)) {
      current_x -= run->width_;
      AddRunInfoRanges(GlyphDataRange(*run), /*char_index_offset=*/0,
                       run->num_characters_, run->width_, current_x, &ranges);
    }
  } else {
    for (const auto& run : runs_) {
      AddRunInfoRanges(GlyphDataRange(*run), /*char_index_offset=*/0,
                       run->num_characters_, run->width_, current_x, &ranges);
      current_x += run->width_;
    }
  }

  return ranges;
}

template <bool kIsHorizontalRun, bool kHasNonZeroGlyphOffsets>
void ShapeResult::ComputeRunInkBounds(const ShapeResultRun& part,
                                      float run_advance,
                                      gfx::RectF* ink_bounds) const {
#if defined(USE_SIMD_FOR_COMPUTING_GLYPH_BOUNDS)
  constexpr size_t kVectorizationThreshold = 16;
  if (part.NumGlyphs() >= kVectorizationThreshold) {
    return ComputeRunInkBoundsVectorized<kIsHorizontalRun,
                                         kHasNonZeroGlyphOffsets>(
        part, run_advance, ink_bounds);
  }
#endif
  return ComputeRunInkBoundsScalar<kIsHorizontalRun, kHasNonZeroGlyphOffsets>(
      part, run_advance, ink_bounds);
}

template <bool kIsHorizontalRun, bool kHasNonZeroGlyphOffsets>
void ShapeResult::ComputeRunInkBoundsScalar(const ShapeResultRun& run,
                                            float run_advance,
                                            gfx::RectF* ink_bounds) const {
  // Get glyph bounds from Skia. It's a lot faster if we give it list of glyph
  // IDs rather than calling it for each glyph.
  // TODO(kojii): MacOS does not benefit from batching the Skia request due to
  // https://bugs.chromium.org/p/skia/issues/detail?id=5328, and the cost to
  // prepare batching, which is normally much less than the benefit of
  // batching, is not ignorable unfortunately.
  auto glyph_offsets = run.glyph_data_.GetOffsets<kHasNonZeroGlyphOffsets>();
  const SimpleFontData& current_font_data = *run.font_data_;
  wtf_size_t num_glyphs = run.glyph_data_.size();
  const GlyphDataRange::Reader reader(run);
#if !BUILDFLAG(IS_APPLE)
  Vector<Glyph, 256> glyphs(num_glyphs);
  CopyGlyphIds(run.glyph_data_, glyphs);
  Vector<SkRect, 256> bounds_list(num_glyphs);
  current_font_data.BoundsForGlyphs(glyphs, &bounds_list);
#endif

  GlyphBoundsAccumulator<kIsHorizontalRun> bounds;
  InlineLayoutUnit origin = InlineLayoutUnit::FromFloatCeil(run_advance);
  for (wtf_size_t j = 0; j < num_glyphs; ++j) {
    const HarfBuzzRunGlyphData& glyph_data = reader[j];
#if BUILDFLAG(IS_APPLE)
    gfx::RectF glyph_bounds =
        current_font_data.BoundsForGlyph(glyph_data.glyph);
#else
    gfx::RectF glyph_bounds = gfx::SkRectToRectF(bounds_list[j]);
#endif
    bounds.Unite(glyph_bounds, origin, *glyph_offsets);
    ++glyph_offsets;
    origin += glyph_data.advance;
  }

  ink_bounds->Union(
      std::move(bounds).BuildBounds(current_font_data.GetFontMetrics()));
}

#if defined(USE_SIMD_FOR_COMPUTING_GLYPH_BOUNDS)
template <bool kIsHorizontalRun, bool kHasNonZeroGlyphOffsets>
void ShapeResult::ComputeRunInkBoundsVectorized(const ShapeResultRun& run,
                                                float run_advance,
                                                gfx::RectF* ink_bounds) const {
  using AccuType = VectorizedGlyphBoundsAccumulator<kIsHorizontalRun>;
  // Get glyph bounds from Skia. It's a lot faster if we give it list of glyph
  // IDs rather than calling it for each glyph.
  // TODO(kojii): MacOS does not benefit from batching the Skia request due to
  // https://bugs.chromium.org/p/skia/issues/detail?id=5328, and the cost to
  // prepare batching, which is normally much less than the benefit of
  // batching, is not ignorable unfortunately.
  auto glyph_offsets = run.glyph_data_.GetOffsets<kHasNonZeroGlyphOffsets>();
  const SimpleFontData& current_font_data = *run.font_data_;
  wtf_size_t num_glyphs = run.glyph_data_.size();
  DCHECK_GE(num_glyphs, 4u);
  const GlyphDataRange::Reader reader(run);
#if !BUILDFLAG(IS_APPLE)
  Vector<Glyph, 256> glyphs(num_glyphs);
  CopyGlyphIds(run.glyph_data_, glyphs);
  Vector<SkRect, 256> bounds_list(num_glyphs);
  current_font_data.BoundsForGlyphs(glyphs, &bounds_list);
#endif

  AccuType bounds_accu;
  InlineLayoutUnit origin1 = InlineLayoutUnit::FromFloatCeil(run_advance);
  wtf_size_t j = 0;
  for (; j < num_glyphs - (AccuType::kStride - 1); j += AccuType::kStride) {
    static_assert(AccuType::kStride == 4);
    const HarfBuzzRunGlyphData& glyph_data1 = reader[j];
    const HarfBuzzRunGlyphData& glyph_data2 = reader[j + 1];
    const HarfBuzzRunGlyphData& glyph_data3 = reader[j + 2];
    const HarfBuzzRunGlyphData& glyph_data4 = reader[j + 3];
#if BUILDFLAG(IS_APPLE)
    gfx::RectF glyph_bounds1 =
        current_font_data.BoundsForGlyph(glyph_data1.glyph);
    gfx::RectF glyph_bounds2 =
        current_font_data.BoundsForGlyph(glyph_data2.glyph);
    gfx::RectF glyph_bounds3 =
        current_font_data.BoundsForGlyph(glyph_data3.glyph);
    gfx::RectF glyph_bounds4 =
        current_font_data.BoundsForGlyph(glyph_data4.glyph);
#else
    gfx::RectF glyph_bounds1 = gfx::SkRectToRectF(bounds_list[j]);
    gfx::RectF glyph_bounds2 = gfx::SkRectToRectF(bounds_list[j + 1]);
    gfx::RectF glyph_bounds3 = gfx::SkRectToRectF(bounds_list[j + 2]);
    gfx::RectF glyph_bounds4 = gfx::SkRectToRectF(bounds_list[j + 3]);
#endif
    InlineLayoutUnit origin2 = origin1 + glyph_data1.advance;
    InlineLayoutUnit origin3 = origin2 + glyph_data2.advance;
    InlineLayoutUnit origin4 = origin3 + glyph_data3.advance;
    bounds_accu.Unite4(glyph_bounds1, glyph_bounds2, glyph_bounds3,
                       glyph_bounds4, origin1, origin2, origin3, origin4,
                       glyph_offsets[0], glyph_offsets[1], glyph_offsets[2],
                       glyph_offsets[3]);
    glyph_offsets += AccuType::kStride;
    origin1 = origin4 + glyph_data4.advance;
  }
  for (; j < num_glyphs; ++j) {
    const HarfBuzzRunGlyphData& glyph_data = reader[j];
#if BUILDFLAG(IS_APPLE)
    gfx::RectF glyph_bounds =
        current_font_data.BoundsForGlyph(glyph_data.glyph);
#else
    gfx::RectF glyph_bounds = gfx::SkRectToRectF(bounds_list[j]);
#endif
    bounds_accu.Unite1(glyph_bounds, origin1, *glyph_offsets);
    ++glyph_offsets;
    origin1 += glyph_data.advance;
  }

  ink_bounds->Union(
      std::move(bounds_accu).BuildBounds(current_font_data.GetFontMetrics()));
}
#endif  //  defined(USE_SIMD_FOR_COMPUTING_GLYPH_BOUNDS)

gfx::RectF ShapeResult::ComputeInkBounds() const {
  gfx::RectF ink_bounds;
  float run_advance = 0.0f;
  for (const auto& run : runs_) {
    if (run->glyph_data_.HasNonZeroOffsets()) {
      if (run->IsHorizontal())
        ComputeRunInkBounds<true, true>(*run, run_advance, &ink_bounds);
      else
        ComputeRunInkBounds<false, true>(*run, run_advance, &ink_bounds);
    } else {
      if (run->IsHorizontal())
        ComputeRunInkBounds<true, false>(*run, run_advance, &ink_bounds);
      else
        ComputeRunInkBounds<false, false>(*run, run_advance, &ink_bounds);
    }
    run_advance += run->width_;
  }

  return ink_bounds;
}

}  // namespace blink
