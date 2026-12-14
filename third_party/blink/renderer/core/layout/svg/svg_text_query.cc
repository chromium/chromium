// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/layout/svg/svg_text_query.h"

#include <unicode/utf16.h>

#include <algorithm>

#include "third_party/blink/renderer/core/layout/geometry/writing_mode_converter.h"
#include "third_party/blink/renderer/core/layout/inline/fragment_item.h"
#include "third_party/blink/renderer/core/layout/inline/inline_cursor.h"
#include "third_party/blink/renderer/core/layout/layout_box.h"
#include "third_party/blink/renderer/core/layout/physical_box_fragment.h"
#include "third_party/blink/renderer/core/layout/svg/layout_svg_inline_text.h"
#include "third_party/blink/renderer/core/layout/svg/layout_svg_text.h"
#include "third_party/blink/renderer/platform/fonts/shaping/shape_result_view.h"

namespace blink {

namespace {

// Returns true if `offset` points into the middle of a surrogate pair, i.e.
// between a leading and a trailing surrogate. Surrogate pairs only exist in
// 16-bit strings, so 8-bit text is never split.
bool IsInsideSurrogatePair(StringView string, wtf_size_t offset) {
  if (string.Is8Bit() || offset == 0 || offset >= string.length()) {
    return false;
  }
  auto code_units = string.Span16();
  return U16_IS_TRAIL(code_units[offset]) && U16_IS_LEAD(code_units[offset - 1]);
}

wtf_size_t AdjustCodeUnitStartOffset(StringView string, wtf_size_t offset) {
  return IsInsideSurrogatePair(string, offset) ? offset - 1 : offset;
}

wtf_size_t AdjustCodeUnitEndOffset(StringView string, wtf_size_t offset) {
  return IsInsideSurrogatePair(string, offset) ? offset + 1 : offset;
}

std::tuple<Vector<const FragmentItem*>, const FragmentItems*>
FragmentItemsInVisualOrder(const LayoutObject& query_root) {
  Vector<const FragmentItem*> item_list;
  const FragmentItems* items = nullptr;
  if (query_root.IsSVGText()) {
    DCHECK_LE(To<LayoutBox>(query_root).PhysicalFragmentCount(), 1u);
    for (const auto& fragment : To<LayoutBox>(query_root).PhysicalFragments()) {
      if (!fragment.Items()) {
        continue;
      }
      items = fragment.Items();
      for (const auto& item : fragment.Items()->Items()) {
        if (item.IsSvgText()) {
          item_list.push_back(&item);
        }
      }
    }
  } else {
    DCHECK(query_root.IsInLayoutNGInlineFormattingContext());
    InlineCursor cursor;
    cursor.MoveToIncludingCulledInline(query_root);
    items = &cursor.Items();
    for (; cursor; cursor.MoveToNextForSameLayoutObject()) {
      const FragmentItem& item = *cursor.CurrentItem();
      if (item.IsSvgText()) {
        item_list.push_back(&item);
      } else if (InlineCursor descendants = cursor.CursorForDescendants()) {
        for (; descendants; descendants.MoveToNext()) {
          if (descendants.CurrentItem()->IsSvgText()) {
            item_list.push_back(descendants.CurrentItem());
          }
        }
      }
    }
  }
  return {std::move(item_list), items};
}

std::tuple<Vector<const FragmentItem*>, const FragmentItems*>
FragmentItemsInLogicalOrder(const LayoutObject& query_root) {
  auto items_tuple = FragmentItemsInVisualOrder(query_root);
  auto& item_list = std::get<0>(items_tuple);
  // Sort |item_list| in the logical order.
  std::ranges::sort(item_list,
                    [](const FragmentItem* a, const FragmentItem* b) {
                      return a->StartOffset() < b->StartOffset();
                    });
  return items_tuple;
}

// Returns a tuple of FragmentItem, Item text, IFC text offset for |index|,
// and the next IFC text offset.
std::tuple<const FragmentItem*, StringView, wtf_size_t, wtf_size_t>
FindFragmentItemForAddressableCodeUnitIndex(const LayoutObject& query_root,
                                            wtf_size_t index) {
  auto [item_list, items] = FragmentItemsInLogicalOrder(query_root);

  wtf_size_t character_index = 0;
  for (const auto* item : item_list) {
    const StringView item_text = item->Text(*items);
    if (character_index + item_text.length() <= index) {
      character_index += item_text.length();
      continue;
    }
    DCHECK_GE(index, character_index);
    DCHECK_LT(index, character_index + item_text.length());
    wtf_size_t i =
        AdjustCodeUnitStartOffset(item_text, index - character_index);
    return {item, item_text, item->StartOffset() + i,
            item->StartOffset() + item_text.NextCodePointOffset(i)};
  }
  return {nullptr, StringView(), kNotFound, kNotFound};
}

void GetCanvasRotation(void* context,
                       wtf_size_t,
                       Glyph,
                       gfx::Vector2dF,
                       float,
                       bool,
                       CanvasRotationInVertical rotation,
                       const SimpleFontData*) {
  auto* canvas_rotation = static_cast<CanvasRotationInVertical*>(context);
  *canvas_rotation = rotation;
}

float InlineSize(const FragmentItem& item,
                 StringView item_text,
                 wtf_size_t start_code_unit_offset,
                 wtf_size_t end_code_unit_offset) {
  wtf_size_t start_ifc_offset =
      item.StartOffset() +
      AdjustCodeUnitStartOffset(item_text, start_code_unit_offset);
  wtf_size_t end_ifc_offset =
      item.StartOffset() +
      AdjustCodeUnitEndOffset(item_text, end_code_unit_offset);
  PhysicalRect r = item.LocalRect(item_text, start_ifc_offset, end_ifc_offset);
  return (item.IsHorizontal() ? r.Width() : r.Height()) *
         item.GetSvgFragmentData()->length_adjust_scale /
         item.SvgScalingFactor();
}

std::tuple<const FragmentItem*, gfx::RectF> ScaledCharacterRectInContainer(
    const LayoutObject& query_root,
    wtf_size_t code_unit_index) {
  auto [item, item_text, start_ifc_offset, end_ifc_offset] =
      FindFragmentItemForAddressableCodeUnitIndex(query_root, code_unit_index);
  DCHECK(item);
  DCHECK(item->IsSvgText());
  if (item->IsHiddenDueToLayout()) {
    return {item, gfx::RectF()};
  }
  auto char_rect =
      gfx::RectF(item->LocalRect(item_text, start_ifc_offset, end_ifc_offset));
  char_rect.Offset(item->GetSvgFragmentData()->rect.OffsetFromOrigin());
  return {item, char_rect};
}

enum class QueryPosition { kStart, kEnd };
gfx::PointF StartOrEndPosition(const LayoutObject& query_root,
                               wtf_size_t index,
                               QueryPosition pos) {
  auto [item, char_rect] = ScaledCharacterRectInContainer(query_root, index);
  DCHECK(item->IsSvgText());
  if (item->IsHiddenDueToLayout()) {
    return gfx::PointF();
  }
  const auto& inline_text = *To<LayoutSVGInlineText>(item->GetLayoutObject());
  const SimpleFontData* font = inline_text.ScaledFont().PrimaryFont();
  const float ascent =
      font ? font->GetFontMetrics().FixedAscent(item->Style().GetFontBaseline())
           : 0.0f;
  const bool is_reversed =
      IsLtr(item->ResolvedDirection()) != (pos == QueryPosition::kStart);
  gfx::PointF point;
  switch (item->GetWritingMode()) {
    case WritingMode::kHorizontalTb:
      point = is_reversed ? char_rect.top_right() : char_rect.origin();
      point.Offset(0.0f, ascent);
      break;
    case WritingMode::kVerticalLr:
    case WritingMode::kVerticalRl:
    case WritingMode::kSidewaysRl:
      point = is_reversed ? char_rect.bottom_right() : char_rect.top_right();
      point.Offset(-ascent, 0.0f);
      break;
    case WritingMode::kSidewaysLr:
      point = is_reversed ? char_rect.origin() : char_rect.bottom_left();
      point.Offset(ascent, 0.0f);
      break;
  }
  if (item->HasSvgTransformForPaint()) {
    point = item->BuildSvgTransformForPaint().MapPoint(point);
  }
  const float scaling_factor = inline_text.ScalingFactor();
  point.Scale(1 / scaling_factor, 1 / scaling_factor);
  return point;
}

}  // namespace

wtf_size_t SvgTextQuery::NumberOfCharacters() const {
  auto [item_list, items] = FragmentItemsInLogicalOrder(query_root_);

  wtf_size_t addressable_code_unit_count = 0;
  for (const auto* item : item_list) {
    addressable_code_unit_count += item->Text(*items).length();
  }
  return addressable_code_unit_count;
}

float SvgTextQuery::SubStringLength(wtf_size_t start_index,
                                    wtf_size_t length) const {
  if (length <= 0) {
    return 0.0f;
  }
  auto [item_list, items] = FragmentItemsInLogicalOrder(query_root_);

  float total_length = 0.0f;
  // Starting addressable code unit index for the current FragmentItem.
  wtf_size_t character_index = 0;
  const wtf_size_t end_index = start_index + length;
  for (const auto* item : item_list) {
    if (end_index <= character_index) {
      break;
    }
    StringView item_text = item->Text(*items);
    wtf_size_t next_character_index = character_index + item_text.length();
    if ((character_index <= start_index &&
         start_index < next_character_index) ||
        (character_index < end_index && end_index <= next_character_index) ||
        (start_index < character_index && next_character_index < end_index)) {
      total_length += InlineSize(
          *item, item_text,
          start_index < character_index ? 0 : start_index - character_index,
          std::min(end_index, next_character_index) - character_index);
    }
    character_index = next_character_index;
  }
  return total_length;
}

gfx::PointF SvgTextQuery::StartPositionOfCharacter(wtf_size_t index) const {
  return StartOrEndPosition(query_root_, index, QueryPosition::kStart);
}

gfx::PointF SvgTextQuery::EndPositionOfCharacter(wtf_size_t index) const {
  return StartOrEndPosition(query_root_, index, QueryPosition::kEnd);
}

gfx::RectF SvgTextQuery::ExtentOfCharacter(wtf_size_t index) const {
  auto [item, char_rect] = ScaledCharacterRectInContainer(query_root_, index);
  DCHECK(item->IsSvgText());
  if (item->IsHiddenDueToLayout()) {
    return gfx::RectF();
  }
  if (item->HasSvgTransformForPaint()) {
    char_rect = item->BuildSvgTransformForPaint().MapRect(char_rect);
  }
  char_rect.Scale(1 / item->SvgScalingFactor());
  return char_rect;
}

float SvgTextQuery::RotationOfCharacter(wtf_size_t index) const {
  auto [item, item_text, start_ifc_offset, end_ifc_offset] =
      FindFragmentItemForAddressableCodeUnitIndex(query_root_, index);
  DCHECK(item);
  DCHECK(item->IsSvgText());
  if (item->IsHiddenDueToLayout()) {
    return 0.0f;
  }
  float rotation = item->GetSvgFragmentData()->angle;
  switch (item->Style().GetWritingMode()) {
    case WritingMode::kHorizontalTb:
      return rotation;
    case WritingMode::kSidewaysRl:
      return rotation + 90.0f;
    case WritingMode::kSidewaysLr:
      return rotation - 90.0f;
    case WritingMode::kVerticalRl:
    case WritingMode::kVerticalLr:
      break;
  }
  ETextOrientation orientation = item->Style().GetTextOrientation();
  if (orientation == ETextOrientation::kUpright) {
    return rotation;
  }
  if (orientation == ETextOrientation::kSideways) {
    return rotation + 90.0f;
  }
  DCHECK_EQ(orientation, ETextOrientation::kMixed);
  CanvasRotationInVertical canvas_rotation;
  // GetCanvasRotation() is called only once because a pair of
  // start_ifc_offset and end_ifc_offset represents a single glyph.
  item->TextShapeResult()->ForEachGlyph(0, start_ifc_offset, end_ifc_offset, 0,
                                        GetCanvasRotation, &canvas_rotation);
  if (IsCanvasRotationInVerticalUpright(canvas_rotation)) {
    return rotation;
  }
  return rotation + 90.0f;
}

// https://svgwg.org/svg2-draft/text.html#__svg__SVGTextContentElement__getCharNumAtPosition
int SvgTextQuery::CharacterNumberAtPosition(const gfx::PointF& position) const {
  // The specification says we should do hit-testing in logical order.
  // However, this does it in visual order in order to match to the legacy SVG
  // <text> behavior.
  auto [item_list, items] = FragmentItemsInVisualOrder(query_root_);

  const FragmentItem* hit_item = nullptr;
  for (const auto* item : item_list) {
    if (!item->IsHiddenDueToLayout() && item->InclusiveContains(position)) {
      hit_item = item;
      break;
    }
  }
  if (!hit_item) {
    return -1;
  }

  // Count code units before |hit_item|.
  std::ranges::sort(item_list,
                    [](const FragmentItem* a, const FragmentItem* b) {
                      return a->StartOffset() < b->StartOffset();
                    });
  wtf_size_t addressable_code_unit_count = 0;
  for (const auto* item : item_list) {
    if (item == hit_item) {
      break;
    }
    addressable_code_unit_count += item->Text(*items).length();
  }

  PhysicalOffset transformed_point =
      hit_item->MapPointInContainer(PhysicalOffset::FromPointFRound(position)) -
      hit_item->OffsetInContainerFragment();
  // FragmentItem::TextOffsetForPoint() is not suitable here because it
  // returns an offset for the nearest glyph edge.
  LayoutUnit inline_offset =
      WritingModeConverter({hit_item->GetWritingMode(), TextDirection::kLtr},
                           hit_item->Size())
          .ToLogical(transformed_point, {})
          .inline_offset;
  wtf_size_t offset_in_item =
      hit_item->TextShapeResult()->CreateShapeResult()->OffsetForPosition(
          hit_item->ScaleInlineOffset(inline_offset));
  return addressable_code_unit_count + offset_in_item;
}

}  // namespace blink
