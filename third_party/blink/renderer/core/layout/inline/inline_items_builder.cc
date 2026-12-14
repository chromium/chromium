// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/layout/inline/inline_items_builder.h"

#include <algorithm>
#include <ranges>
#include <type_traits>

#include "base/compiler_specific.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/layout/inline/inline_item_span.h"
#include "third_party/blink/renderer/core/layout/inline/inline_node.h"
#include "third_party/blink/renderer/core/layout/inline/inline_node_data.h"
#include "third_party/blink/renderer/core/layout/inline/offset_mapping_builder.h"
#include "third_party/blink/renderer/core/layout/inline/transformed_string.h"
#include "third_party/blink/renderer/core/layout/layout_inline.h"
#include "third_party/blink/renderer/core/layout/layout_text.h"
#include "third_party/blink/renderer/core/layout/layout_view.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/platform/fonts/shaping/shape_result_view.h"
#include "third_party/blink/renderer/platform/wtf/text/text_offset_map.h"

namespace blink {

template <typename MappingBuilder>
InlineItemsBuilderTemplate<MappingBuilder>::InlineItemsBuilderTemplate(
    LayoutBlockFlow* block_flow,
    InlineItems* items,
    const String& previous_text_content,
    const SvgTextChunkOffsets* chunk_offsets)
    : block_flow_(block_flow),
      items_(items),
      text_chunk_offsets_(chunk_offsets),
      is_text_combine_(block_flow_->IsLayoutTextCombine()) {}

// Returns true if items builder is used for other than offset mapping.
template <typename MappingBuilder>
bool InlineItemsBuilderTemplate<MappingBuilder>::NeedsBoxInfo() {
  return !std::is_same<OffsetMappingBuilder, MappingBuilder>::value;
}

template <typename MappingBuilder>
InlineItemsBuilderTemplate<MappingBuilder>::~InlineItemsBuilderTemplate() {
  DCHECK_EQ(0u, bidi_context_.size());
  DCHECK_EQ(text_.length(), items_->empty() ? 0 : items_->back()->EndOffset());
}

template <typename MappingBuilder>
String InlineItemsBuilderTemplate<MappingBuilder>::ToString() {
  return text_.ToString();
}

namespace {

// TODO(crbug.com/324111880): We can't support forced-breaks in ruby-base boxes
// until ruby-columns become actually line-breakable. So we replace
// forced-breaks in ruby-base boxes with spaces for now. This flag should be
// removed before shipping RubyLineBreakable.
constexpr bool kDisableForcedBreakInRubyColumn = true;

// The spec turned into a discussion that may change. Put this logic on hold
// until CSSWG resolves the issue.
// https://github.com/w3c/csswg-drafts/issues/337
#define SEGMENT_BREAK_TRANSFORMATION_FOR_EAST_ASIAN_WIDTH 0

#if SEGMENT_BREAK_TRANSFORMATION_FOR_EAST_ASIAN_WIDTH
// Determine "Ambiguous" East Asian Width is Wide or Narrow.
// Unicode East Asian Width
// http://unicode.org/reports/tr11/
bool IsAmbiguosEastAsianWidthWide(const ComputedStyle* style) {
  UScriptCode script = style->GetFontDescription().GetScript();
  return script == USCRIPT_KATAKANA_OR_HIRAGANA ||
         script == USCRIPT_SIMPLIFIED_HAN || script == USCRIPT_TRADITIONAL_HAN;
}

// Determine if a character has "Wide" East Asian Width.
bool IsEastAsianWidthWide(UChar32 c, const ComputedStyle* style) {
  UEastAsianWidth eaw = static_cast<UEastAsianWidth>(
      u_getIntPropertyValue(c, UCHAR_EAST_ASIAN_WIDTH));
  return eaw == U_EA_WIDE || eaw == U_EA_FULLWIDTH || eaw == U_EA_HALFWIDTH ||
         (eaw == U_EA_AMBIGUOUS && style &&
          IsAmbiguosEastAsianWidthWide(style));
}
#endif

// Determine whether a newline should be removed or not.
// CSS Text, Segment Break Transformation Rules
// https://drafts.csswg.org/css-text-3/#line-break-transform
bool ShouldRemoveNewlineSlow(const StringBuilder& before,
                             wtf_size_t space_index,
                             const ComputedStyle* before_style,
                             const StringView& after,
                             const ComputedStyle* after_style) {
  // Remove if either before/after the newline is zeroWidthSpaceCharacter.
  UChar32 last = 0;
  DCHECK(space_index == before.length() ||
         (space_index < before.length() && before[space_index] == ' '));
  if (space_index) {
    last = before[space_index - 1];
    if (last == uchar::kZeroWidthSpace) {
      return true;
    }
  }
  UChar32 next = 0;
  if (!after.empty()) {
    next = UNSAFE_BUFFERS(after[0]);
    if (next == uchar::kZeroWidthSpace) {
      return true;
    }
  }

#if SEGMENT_BREAK_TRANSFORMATION_FOR_EAST_ASIAN_WIDTH
  // Logic below this point requires both before and after be 16 bits.
  if (before.Is8Bit() || after.Is8Bit())
    return false;

  // Remove if East Asian Widths of both before/after the newline are Wide, and
  // neither side is Hangul.
  // TODO(layout-dev): Don't remove if any side is Emoji.
  if (U16_IS_TRAIL(last) && space_index >= 2) {
    UChar last_last = before[space_index - 2];
    if (U16_IS_LEAD(last_last))
      last = U16_GET_SUPPLEMENTARY(last_last, last);
  }
  if (!unicode::IsHangul(last) && IsEastAsianWidthWide(last, before_style)) {
    if (U16_IS_LEAD(next) && after.length() > 1) {
      UChar next_next = after[1];
      if (U16_IS_TRAIL(next_next))
        next = U16_GET_SUPPLEMENTARY(next, next_next);
    }
    if (!unicode::IsHangul(next) && IsEastAsianWidthWide(next, after_style)) {
      return true;
    }
  }
#endif

  return false;
}

bool ShouldRemoveNewline(const StringBuilder& before,
                         wtf_size_t space_index,
                         const ComputedStyle* before_style,
                         const StringView& after,
                         const ComputedStyle* after_style) {
  // All characters before/after removable newline are 16 bits.
  return (!before.Is8Bit() || !after.Is8Bit()) &&
         ShouldRemoveNewlineSlow(before, space_index, before_style, after,
                                 after_style);
}

inline InlineItem& AppendItem(InlineItems* items,
                              InlineItem::InlineItemType type,
                              wtf_size_t start,
                              wtf_size_t end,
                              LayoutObject* layout_object) {
  InlineItem* item =
      MakeGarbageCollected<InlineItem>(type, start, end, layout_object);
  items->push_back(item);
  return *item;
}

inline bool ShouldIgnore(UChar c) {
  // Ignore carriage return and form feed.
  // https://drafts.csswg.org/css-text-3/#white-space-processing
  // https://github.com/w3c/csswg-drafts/issues/855
  //
  // Unicode Default_Ignorable is not included because we need some of them
  // in the line breaker (e.g., SOFT HYPHEN.) HarfBuzz ignores them while
  // shaping.
  return c == uchar::kCarriageReturn || c == uchar::kFormFeed;
}

// Characters needing a separate control item than other text items.
// It makes the line breaker easier to handle.
inline bool IsControlItemCharacter(UChar c) {
  return c == uchar::kLineFeed || c == uchar::kTab ||
         // Make ZWNJ a control character so that it can prevent kerning.
         c == uchar::kZeroWidthNonJoiner ||
         // Include ignorable character here to avoids shaping/rendering
         // these glyphs, and to help the line breaker to ignore them.
         ShouldIgnore(c);
}

// Find the end of the collapsible spaces.
// Returns whether this space run contains a newline or not, because it changes
// the collapsing behavior.
inline bool MoveToEndOfCollapsibleSpaces(const StringView& string,
                                         wtf_size_t* offset,
                                         UChar* c) {
  DCHECK_EQ(*c, UNSAFE_TODO(string[*offset]));
  DCHECK(unicode::IsCollapsibleSpace(*c));
  bool space_run_has_newline = *c == uchar::kLineFeed;
  for ((*offset)++; *offset < string.length(); (*offset)++) {
    *c = UNSAFE_TODO(string[*offset]);
    space_run_has_newline |= *c == uchar::kLineFeed;
    if (!unicode::IsCollapsibleSpace(*c)) {
      break;
    }
  }
  return space_run_has_newline;
}

// Find the last item to compute collapsing with. Opaque items such as
// open/close or bidi controls are ignored.
// Returns nullptr if there were no previous items.
InlineItem* LastItemToCollapseWith(InlineItems* items) {
  for (auto& item : std::views::reverse(*items)) {
    if (item->EndCollapseType() != InlineItem::kOpaqueToCollapsing) {
      return item;
    }
  }
  return nullptr;
}

// TODO(crbug.com/340606789): Rename this. It is not only for ORC now.
inline bool IsNonOrc16BitCharacter(UChar ch) {
  // Latin Extended-A/B letters and General Punctuation such as dashes, quotes
  // and ellipsis segment the same way as Latin-1 characters.
  if (ch < 0x250 || (ch >= 0x2010 && ch <= 0x2027)) {
    return false;
  }
  return ch != uchar::kObjectReplacementCharacter;
}

// text-transform: full-width collapses spaces into ideographic space (U+3000).
inline UChar GetCollapsedSpaceChar(const ComputedStyle* style) {
  return style && EnumHasFlags(style->TextTransform(),
                               ETextTransform::kFullWidth)
             ? uchar::kIdeographicSpace
             : uchar::kSpace;
}

}  // anonymous namespace

template <typename MappingBuilder>
InlineItemsBuilderTemplate<MappingBuilder>::BoxInfo::BoxInfo(
    wtf_size_t item_index,
    const InlineItem& item)
    : style(*item.Style()),
      item_index(item_index),
      should_create_box_fragment(item.ShouldCreateBoxFragment()),
      text_metrics(style->GetFontHeight()) {
  DCHECK(style);
}

// True if this inline box should create a box fragment when it has |child|.
template <typename MappingBuilder>
bool InlineItemsBuilderTemplate<MappingBuilder>::BoxInfo::
    ShouldCreateBoxFragmentForChild(const BoxInfo& child) const {
  // When a child inline box has margins, the parent has different width/height
  // from the union of children.
  const ComputedStyle& child_style = *child.style;
  if (child_style.MayHaveMargin())
    return true;

  // Because a culled inline box computes its position from its first child,
  // when the first child is shifted vertically, its position will shift too.
  // Note, this is needed only when it's the first child, but checking it need
  // to take collapsed spaces into account. Uncull even when it's not the first
  // child.
  if (child_style.VerticalAlign() != EVerticalAlign::kBaseline)
    return true;

  // Returns true when parent and child boxes have different font metrics, since
  // they may have different heights and/or locations in block direction.
  if (text_metrics != child.text_metrics)
    return true;

  // `BoxInfo::text_metrics` is computed before `text-box-trim` is applied. When
  // `child` has `text-box-trim`, its height and/or location in the block
  // direction may differ from this box, and a culled parent would otherwise use
  // the child's trimmed fragment.
  if (child_style.TextBoxTrim() != ETextBoxTrim::kNone &&
      RuntimeEnabledFeatures::TextBoxTrimOnInlineBoxTextDecorationEnabled())
      [[unlikely]] {
    return true;
  }

  return false;
}

template <typename MappingBuilder>
void InlineItemsBuilderTemplate<
    MappingBuilder>::BoxInfo::SetShouldCreateBoxFragment(InlineItems* items) {
  DCHECK(!should_create_box_fragment);
  should_create_box_fragment = true;
  (*items)[item_index]->SetShouldCreateBoxFragment();
}

// Append a string as a text item.
template <typename MappingBuilder>
void InlineItemsBuilderTemplate<MappingBuilder>::AppendTextItem(
    const TransformedString& transformed,
    LayoutText* layout_object) {
  DCHECK(layout_object);
  AppendTextItem(InlineItem::kText, transformed, layout_object);
}

template <typename MappingBuilder>
InlineItem& InlineItemsBuilderTemplate<MappingBuilder>::AppendTextItem(
    InlineItem::InlineItemType type,
    const TransformedString& transformed,
    LayoutText* layout_object) {
  DCHECK(layout_object);
  wtf_size_t start_offset = text_.length();
  AppendTransformedString(transformed, *layout_object);
  InlineItem& item =
      AppendItem(items_, type, start_offset, text_.length(), layout_object);
  DCHECK(!item.IsEmptyItem());
  is_block_level_ = false;
  return item;
}

// Empty text items are not needed for the layout purposes, but all LayoutObject
// must be captured in InlineItemsData to maintain states of LayoutObject in
// this inline formatting context.
template <typename MappingBuilder>
void InlineItemsBuilderTemplate<MappingBuilder>::AppendEmptyTextItem(
    LayoutText* layout_object) {
  DCHECK(layout_object);
  wtf_size_t offset = text_.length();
  InlineItem& item =
      AppendItem(items_, InlineItem::kText, offset, offset, layout_object);
  item.SetEndCollapseType(InlineItem::kOpaqueToCollapsing);
  item.SetIsEmptyItem(true);
  item.SetIsBlockLevel(true);
  has_text_ = true;
}

// Same as AppendBreakOpportunity, but mark the item as IsGenerated().
template <typename MappingBuilder>
void InlineItemsBuilderTemplate<MappingBuilder>::
    AppendGeneratedBreakOpportunity(LayoutObject* layout_object) {
  if (block_flow_->IsSVGText()) {
    return;
  }
  DCHECK(layout_object);
  typename MappingBuilder::SourceNodeScope scope(&mapping_builder_, nullptr);
  InlineItem& item = AppendBreakOpportunity(layout_object);
  item.SetIsGeneratedForLineBreak();
  item.SetEndCollapseType(InlineItem::kOpaqueToCollapsing);
}

template <typename MappingBuilder>
inline void InlineItemsBuilderTemplate<MappingBuilder>::DidAppendForcedBreak() {
  // Bisecting available widths can't handle multiple logical paragraphs, so
  // forced break should disable it. See `ParagraphLineBreaker`.
  is_bisect_line_break_disabled_ = true;
}

template <typename MappingBuilder>
inline void InlineItemsBuilderTemplate<MappingBuilder>::DidAppendTextReusing(
    const InlineItem& item) {
  is_block_level_ &= item.IsBlockLevel();
  if (item.IsForcedLineBreak()) {
    DidAppendForcedBreak();
  }
}

template <typename MappingBuilder>
bool InlineItemsBuilderTemplate<MappingBuilder>::AppendTextReusing(
    const InlineNodeData& original_data,
    LayoutText* layout_text) {
  DCHECK(layout_text);
  const auto& items = layout_text->InlineItems();
  const InlineItem& old_item0 = items.front();
  if (!old_item0.Length())
    return false;

  // Abort reuse if the item was previously preceded by a block-in-inline.
  // Removing a block-in-inline alters the whitespace collapsing context.
  if (old_item0.Index() < original_data.items.size()) {
    for (wtf_size_t i = old_item0.Index(); i > 0; --i) {
      const InlineItem& prev_item = *original_data.items[i - 1];
      if (prev_item.Length() > 0 || prev_item.Type() == InlineItem::kControl) {
        break;
      }
      if (prev_item.Type() == InlineItem::kBlockInInline) [[unlikely]] {
        return false;
      }
    }
  }

  const String& original_string = original_data.text_content;

  // Don't reuse existing items if they might be affected by whitespace
  // collapsing.
  // TODO(layout-dev): This could likely be optimized further.
  // TODO(layout-dev): Handle cases where the old items are not consecutive.
  const ComputedStyle& new_style = layout_text->Style();
  const bool collapse_spaces = new_style.ShouldCollapseWhiteSpaces();
  bool preserve_newlines = new_style.ShouldPreserveBreaks();
  if (preserve_newlines && is_text_combine_) [[unlikely]] {
    preserve_newlines = false;
  }
  if (InlineItem* last_item = LastItemToCollapseWith(items_)) {
    if (collapse_spaces) {
      switch (last_item->EndCollapseType()) {
        case InlineItem::kCollapsible: {
          switch (original_string[old_item0.StartOffset()]) {
            case uchar::kSpace:
              // If the original string starts with a collapsible space, it may
              // be collapsed.
              return false;
            case uchar::kIdeographicSpace:
              // Under `text-transform: full-width`, the collapsed space is
              // U+3000. Bail out only when this layout would also emit
              // U+3000 as the collapsed space.
              if (RuntimeEnabledFeatures::
                      OffsetMappingReuseFullWidthSpaceFixEnabled() &&
                  GetCollapsedSpaceChar(&new_style) ==
                      uchar::kIdeographicSpace) {
                return false;
              }
              break;
            case uchar::kLineFeed:
              // Collapsible spaces immediately before a preserved newline
              // should be removed to be consistent with
              // AppendForcedBreakCollapseWhitespace.
              if (preserve_newlines) {
                return false;
              }
              break;
            case uchar::kZeroWidthSpace:
              // `AppendBreakOpportunity` appends a zero width space to the
              // `text_`. If the `original_string` starts with a zero width
              // space, it should be collapsed. See
              // https://issues.chromium.org/issues/389738294 for more details.
              if (old_item0.TextType() == TextItemType::kFlowControl) {
                return false;
              }
              break;
          }
          // If the last item ended with a collapsible space run with segment
          // breaks, we need to run the full algorithm to apply segment break
          // rules. This may result in removal of the space in the last item.
          if (last_item->IsEndCollapsibleNewline()) {
            const StringView old_item0_view(
                original_string, old_item0.StartOffset(), old_item0.Length());
            if (ShouldRemoveNewline(text_, last_item->EndOffset() - 1,
                                    last_item->Style(), old_item0_view,
                                    &new_style)) {
              return false;
            }
          }
          break;
        }
        case InlineItem::kNotCollapsible: {
          const String& source_text = layout_text->TransformedText();
          if (source_text.length() &&
              unicode::IsCollapsibleSpace(source_text[0])) {
            // If the start of the original string was collapsed, it may be
            // restored.
            if (original_string[old_item0.StartOffset()] != uchar::kSpace) {
              return false;
            }
            // If the start of the original string was not collapsed, and the
            // collapsible space run contains newline, the newline may be
            // removed.
            wtf_size_t offset = 0;
            UChar c = source_text[0];
            bool contains_newline =
                MoveToEndOfCollapsibleSpaces(source_text, &offset, &c);
            if (contains_newline &&
                ShouldRemoveNewline(text_, text_.length(), last_item->Style(),
                                    StringView(source_text, offset),
                                    &new_style)) {
              return false;
            }
          }
          break;
        }
        case InlineItem::kCollapsed:
          RestoreTrailingCollapsibleSpace(last_item);
          return false;
        case InlineItem::kOpaqueToCollapsing:
          NOTREACHED();
      }
    } else if (last_item->EndCollapseType() == InlineItem::kCollapsed) {
      RestoreTrailingCollapsibleSpace(last_item);
      return false;
    }

    // On nowrap -> wrap boundary, a break opporunity may be inserted.
    DCHECK(last_item->Style());
    if (!last_item->Style()->ShouldWrapLine() && new_style.ShouldWrapLine()) {
      return false;
    }

  } else if (collapse_spaces) {
    // A leading collapsible space may be collapsed. Under
    // `text-transform: full-width` that space is U+3000, so treat U+3000
    // the same as U+0020 only when this layout emits U+3000.
    const UChar leading_char = original_string[old_item0.StartOffset()];
    const bool full_width_fix_applies =
        RuntimeEnabledFeatures::OffsetMappingReuseFullWidthSpaceFixEnabled() &&
        GetCollapsedSpaceChar(&new_style) == uchar::kIdeographicSpace;
    if (leading_char == uchar::kSpace ||
        (leading_char == uchar::kIdeographicSpace && full_width_fix_applies)) {
      return false;
    }
  }

  if (preserve_newlines) {
    // We exit and then re-enter all bidi contexts around a forced break. So, We
    // must go through the full pipeline to ensure that we exit and enter the
    // correct bidi contexts the re-layout.
    if (bidi_context_.size() || layout_text->HasBidiControlInlineItems()) {
      if (layout_text->TransformedText().contains(uchar::kLineFeed)) {
        return false;
      }
    }
  }

  if (old_item0.StartOffset() > 0 &&
      ShouldInsertBreakOpportunityAfterLeadingPreservedSpaces(
          layout_text->TransformedText(), new_style)) [[unlikely]] {
    // e.g. <p>abc xyz</p> => <p> xyz</p> where "abc" and " xyz" are different
    // Text node. |text_| is " \u200Bxyz".
    return false;
  }

  for (const Member<InlineItem>& item_ptr : items) {
    const InlineItem& item = *item_ptr;
    // Collapsed space item at the start will not be restored, and that not
    // needed to add.
    if (!text_.length() && !item.Length() && collapse_spaces)
      continue;

    // We are reusing items that included 'generated line breaks', inserted to
    // deal with leading preserved space sequences. If we are performing a
    // relayout after removing a <br> (eg. <div>abc<br><span> dfg</span></div>)
    // it may imply that the preserved spaces are not a leading sequence
    // anymore.
    if (item.IsGeneratedForLineBreak()) {
      // We wont restore 'generated line breaks' at the start
      // TODO(jfernandez): How it's possible that we have a generated break at
      // position 0 ?
      if (!text_.length())
        continue;
      int index = text_.length() - 1;
      while (index >= 0 && text_[index] == uchar::kSpace) {
        --index;
      }
      if (index >= 0 && text_[index] != uchar::kLineFeed) {
        continue;
      }
    }

    wtf_size_t start = text_.length();
    has_non_orc_16bit_ =
        has_non_orc_16bit_ || original_data.HasNonOrc16BitCharacters();
    text_.Append(original_string, item.StartOffset(), item.Length());

    // If the item's position within the container remains unchanged the item
    // itself may be reused.
    if (item.StartOffset() == start) {
      items_->push_back(MakeGarbageCollected<InlineItem>(item));
      DidAppendTextReusing(item);
      continue;
    }

    // If the position has shifted the item and the shape result needs to be
    // adjusted to reflect the new start and end offsets.
    wtf_size_t end = start + item.Length();
    const ShapeResult* adjusted_shape_result = nullptr;
    if (item.TextShapeResult()) {
      DCHECK_EQ(item.Type(), InlineItem::kText);
      adjusted_shape_result = item.TextShapeResult()->CopyAdjustedOffset(start);
      DCHECK(adjusted_shape_result);
    } else {
      // The following should be true, but some unit tests fail.
      // DCHECK_EQ(item->Type(), InlineItem::kControl);
    }

    InlineItem& adjusted_item = *MakeGarbageCollected<InlineItem>(
        item, start, end, adjusted_shape_result);
    items_->push_back(&adjusted_item);
#if DCHECK_IS_ON()
    DCHECK_EQ(start, adjusted_item.StartOffset());
    DCHECK_EQ(end, adjusted_item.EndOffset());
    if (adjusted_item.TextShapeResult()) {
      DCHECK_EQ(start, adjusted_item.TextShapeResult()->StartIndex());
      DCHECK_EQ(end, adjusted_item.TextShapeResult()->EndIndex());
    }
    DCHECK_EQ(item.IsEmptyItem(), adjusted_item.IsEmptyItem());
#endif
    DidAppendTextReusing(adjusted_item);
  }
  return true;
}

template <>
bool InlineItemsBuilderTemplate<OffsetMappingBuilder>::AppendTextReusing(
    const InlineNodeData&,
    LayoutText*) {
  NOTREACHED();
}

template <typename MappingBuilder>
void InlineItemsBuilderTemplate<MappingBuilder>::AppendText(
    LayoutText* layout_text,
    const InlineNodeData* previous_data) {
  // If the LayoutText element hasn't changed, reuse the existing items.
  if (previous_data && layout_text->HasValidInlineItems()) {
    if (AppendTextReusing(*previous_data, layout_text)) {
      return;
    }
  }

  // If not create a new item as needed.
  if (layout_text->IsWordBreak()) [[unlikely]] {
    typename MappingBuilder::SourceNodeScope scope(&mapping_builder_,
                                                   layout_text);
    if (is_text_combine_) [[unlikely]] {
      // We don't break text runs in text-combine-upright:all.
      // Note: Even if we have overflow-wrap:normal and word-break:keep-all,
      // <wbr> causes line break.
      Append(InlineItem::kText, uchar::kZeroWidthSpace, layout_text);
      return;
    }
    AppendBreakOpportunity(layout_text);
    return;
  }

  if (!layout_text->HasVariableLengthTransform()) {
    AppendText(TransformedString(layout_text->TransformedText()), *layout_text);
    return;
  }
  // Do not use LayoutText::OriginalText() here.  This code is used when
  // OriginalText() was updated but TransformedText() is not updated yet, and we
  // need to use TransformedText() in that case.  It is required to make
  // InlineNode::SetTextWithOffset() workable.
  auto [original_length, offset_map] =
      layout_text->GetVariableLengthTransformResult();
  String transformed = layout_text->TransformedText();
  const Vector<TextOffsetMap::Length> length_map =
      offset_map.CreateLengthMap(original_length, transformed.length());
  CHECK(transformed.length() == length_map.size() || length_map.size() == 0);
  AppendText(TransformedString(transformed, length_map), *layout_text);
}

template <typename MappingBuilder>
void InlineItemsBuilderTemplate<MappingBuilder>::AppendText(
    const String& string,
    LayoutText* layout_object) {
  AppendText(TransformedString(string), *layout_object);
}

template <typename MappingBuilder>
void InlineItemsBuilderTemplate<MappingBuilder>::AppendText(
    const TransformedString& transformed,
    LayoutText& layout_object) {
  StringView string = transformed.View();
  if (string.empty()) {
    AppendEmptyTextItem(&layout_object);
    return;
  }

  const wtf_size_t estimated_length = text_.length() + string.length();
  // Only grow an already-materialized buffer to preserve string sharing.
  if (text_.Capacity() && estimated_length > text_.Capacity()) {
    const wtf_size_t new_capacity =
        std::max(estimated_length, text_.Capacity() * 2);
    if (string.Is8Bit())
      text_.ReserveCapacity(new_capacity);
    else
      text_.Reserve16BitCapacity(new_capacity);
  }

  typename MappingBuilder::SourceNodeScope scope(&mapping_builder_,
                                                 &layout_object);

  const ComputedStyle& style = layout_object.Style();
  bool should_not_preserve_newline;
  if (layout_object.IsSVGInlineText() || is_text_combine_ ||
      ruby_text_nesting_level_ > 0) [[unlikely]] {
    should_not_preserve_newline = true;
  } else {
    should_not_preserve_newline = false;
  }

  RestoreTrailingCollapsibleSpaceIfRemoved();

  if (text_chunk_offsets_ && AppendTextChunks(transformed, layout_object)) {
    return;
  }
  if (style.ShouldPreserveWhiteSpaces()) {
    AppendPreserveWhitespace(transformed, &style, &layout_object);
  } else if (style.ShouldPreserveBreaks() && !should_not_preserve_newline) {
    AppendPreserveNewline(transformed, &style, &layout_object);
  } else {
    AppendCollapseWhitespace(transformed, &style, &layout_object);
  }
}

template <typename MappingBuilder>
bool InlineItemsBuilderTemplate<MappingBuilder>::AppendTextChunks(
    const TransformedString& transformed,
    LayoutText& layout_text) {
  auto iter = text_chunk_offsets_->find(&layout_text);
  if (iter == text_chunk_offsets_->end())
    return false;
  const ComputedStyle& style = layout_text.Style();
  const bool should_collapse_space = style.ShouldCollapseWhiteSpaces();
  wtf_size_t length = transformed.View().length();
  wtf_size_t start = 0;
  for (wtf_size_t offset : iter->value) {
    DCHECK_LE(offset, length);
    if (start < offset) {
      if (!should_collapse_space) {
        AppendPreserveWhitespace(transformed.Substring(start, offset - start),
                                 &style, &layout_text);
      } else {
        AppendCollapseWhitespace(transformed.Substring(start, offset - start),
                                 &style, &layout_text);
      }
    }
    ExitAndEnterSvgTextChunk(layout_text);
    start = offset;
  }
  if (start >= length) {
    return true;
  }
  if (!should_collapse_space) {
    AppendPreserveWhitespace(transformed.Substring(start), &style,
                             &layout_text);
  } else {
    AppendCollapseWhitespace(transformed.Substring(start), &style,
                             &layout_text);
  }
  return true;
}

template <typename MappingBuilder>
void InlineItemsBuilderTemplate<MappingBuilder>::AppendTransformedString(
    const TransformedString& transformed,
    const LayoutText& layout_text) {
  if (!has_non_orc_16bit_ && !transformed.View().Is8Bit()) {
    has_non_orc_16bit_ =
        !RuntimeEnabledFeatures::
            LayoutSegmentationFastPathForLatinAndPunctuationEnabled() ||
        std::ranges::any_of(transformed.View().Span16(),
                            IsNonOrc16BitCharacter);
  }
  text_.Append(transformed.View());
  if (!transformed.HasLengthMap()) {
    mapping_builder_.AppendIdentityMapping(transformed.View().length());
    return;
  }

  // 1 followed by 0+     => expanded
  // 2 or larger          => shrink
  // 1+ not followed by 0 => identity
  wtf_size_t identity_start = kNotFound;
  wtf_size_t size = transformed.View().length();
  for (wtf_size_t i = 0; i < size; ++i) {
    TextOffsetMap::Length len = transformed.LengthMap()[i];
    if (len > 1u) {
      if (identity_start != kNotFound) {
        mapping_builder_.AppendIdentityMapping(i - identity_start);
        identity_start = kNotFound;
      }
      wtf_size_t zero_length = 0;
      for (++i; i < size; ++i) {
        if (transformed.LengthMap()[i] != 0) {
          --i;
          break;
        }
        ++zero_length;
      }
      mapping_builder_.AppendVariableMapping(len, 1u + zero_length);
    } else if (len == 0u) {
      // LengthMap should not start with 0.
      CHECK_NE(i, 0u);
      // 2+ followed by zeros should be handled in the above block. So we
      // handle only 1, 0, ... here.
      CHECK_NE(identity_start, kNotFound);
      if (i - identity_start > 1) {
        mapping_builder_.AppendIdentityMapping(i - identity_start - 1);
      }
      identity_start = kNotFound;
      wtf_size_t zero_length = 1;
      for (++i; i < size; ++i) {
        if (transformed.LengthMap()[i] != 0) {
          --i;
          break;
        }
        ++zero_length;
      }
      mapping_builder_.AppendVariableMapping(1u, 1u + zero_length);
    } else {
      DCHECK_EQ(1u, len);
      if (identity_start == kNotFound) {
        identity_start = i;
      }
    }
  }
  if (identity_start != kNotFound) {
    mapping_builder_.AppendIdentityMapping(size - identity_start);
  }
}

template <typename MappingBuilder>
void InlineItemsBuilderTemplate<MappingBuilder>::AppendCollapseWhitespace(
    const TransformedString& transformed,
    const ComputedStyle* style,
    LayoutText* layout_object) {
  StringView string = transformed.View();
  DCHECK(!string.empty());

  // This algorithm segments the input string at the collapsible space, and
  // process collapsible space run and non-space run alternately.

  // The first run, regardless it is a collapsible space run or not, is special
  // that it can interact with the last item. Depends on the end of the last
  // item, it may either change collapsing behavior to collapse the leading
  // spaces of this item entirely, or remove the trailing spaces of the last
  // item.

  // Due to this difference, this algorithm process the first run first, then
  // loop through the rest of runs.

  wtf_size_t start_offset;
  InlineItem::CollapseType end_collapse = InlineItem::kNotCollapsible;
  wtf_size_t i = 0;
  UChar c = UNSAFE_TODO(string[i]);
  bool space_run_has_newline = false;
  if (unicode::IsCollapsibleSpace(c)) {
    // Find the end of the collapsible space run.
    space_run_has_newline = MoveToEndOfCollapsibleSpaces(string, &i, &c);

    // LayoutBR does not set preserve_newline, but should be preserved.
    if (space_run_has_newline && string.length() == 1 && layout_object &&
        layout_object->IsBR()) [[unlikely]] {
      // https://drafts.csswg.org/css-ruby/#anon-gen-unbreak
      if (is_text_combine_ || ruby_text_nesting_level_ > 0) [[unlikely]] {
        AppendTextItem(TransformedString(" "), layout_object);
      } else {
        AppendForcedBreakCollapseWhitespace(layout_object);
      }
      return;
    }

    // Check the last item this space run may be collapsed with.
    bool insert_space;
    if (InlineItem* item = LastItemToCollapseWith(items_)) {
      if (item->EndCollapseType() == InlineItem::kNotCollapsible) {
        // The last item does not end with a collapsible space.
        // Insert a space to represent this space run.
        insert_space = true;
      } else {
        // The last item ends with a collapsible space this run should collapse
        // to. Collapse the entire space run in this item.
        DCHECK(item->EndCollapseType() == InlineItem::kCollapsible);
        insert_space = false;

        // If the space run either in this item or in the last item contains a
        // newline, apply segment break rules. This may result in removal of
        // the space in the last item.
        if ((space_run_has_newline || item->IsEndCollapsibleNewline()) &&
            item->Type() == InlineItem::kText &&
            ShouldRemoveNewline(text_, item->EndOffset() - 1, item->Style(),
                                StringView(string, i), style)) {
          RemoveTrailingCollapsibleSpace(item);
          space_run_has_newline = false;
        } else if (!item->Style()->ShouldWrapLine() &&
                   style->ShouldWrapLine()) {
          // Otherwise, remove the space run entirely, collapsing to the space
          // in the last item.

          // There is a special case to generate a break opportunity though.
          // Spec-wise, collapsed spaces are "zero advance width, invisible,
          // but retains its soft wrap opportunity".
          // https://drafts.csswg.org/css-text-3/#collapse
          // In most cases, this is not needed and that collapsed spaces are
          // removed entirely. However, when the first collapsible space is
          // 'nowrap', and the following collapsed space is 'wrap', the
          // collapsed space needs to create a break opportunity.
          // Note that we don't need to generate a break opportunity right
          // after a forced break.
          if (item->Type() != InlineItem::kControl ||
              text_[item->StartOffset()] != uchar::kLineFeed) {
            AppendGeneratedBreakOpportunity(layout_object);
          }
        }
      }
    } else {
      // This space is at the beginning of the paragraph. Remove leading spaces
      // as CSS requires.
      insert_space = false;
    }

    // If this space run contains a newline, apply segment break rules.
    if (space_run_has_newline &&
        ShouldRemoveNewline(text_, text_.length(), style, StringView(string, i),
                            style)) {
      insert_space = space_run_has_newline = false;
    }

    // Done computing the interaction with the last item. Start appending.
    start_offset = text_.length();

    DCHECK(i);
    wtf_size_t collapsed_length = i;
    if (insert_space) {
      text_.Append(GetCollapsedSpaceChar(style));
      mapping_builder_.AppendIdentityMapping(1);
      collapsed_length--;
    }
    if (collapsed_length)
      mapping_builder_.AppendCollapsedMapping(collapsed_length);

    // If this space run is at the end of this item, keep whether the
    // collapsible space run has a newline or not in the item.
    if (i == string.length()) {
      end_collapse = InlineItem::kCollapsible;
    }
  } else {
    // If the last item ended with a collapsible space run with segment breaks,
    // apply segment break rules. This may result in removal of the space in the
    // last item.
    if (InlineItem* item = LastItemToCollapseWith(items_)) {
      if (item->EndCollapseType() == InlineItem::kCollapsible &&
          item->IsEndCollapsibleNewline() &&
          ShouldRemoveNewline(text_, item->EndOffset() - 1, item->Style(),
                              string, style)) {
        RemoveTrailingCollapsibleSpace(item);
      }
    }

    start_offset = text_.length();
  }

  // The first run is done. Loop through the rest of runs.
  if (i < string.length()) {
    while (true) {
      // Append the non-space text until we find a collapsible space.
      // |string[i]| is guaranteed not to be a space.
      DCHECK(!unicode::IsCollapsibleSpace(UNSAFE_TODO(string[i])));
      wtf_size_t start_of_non_space = i;
      for (i++; i < string.length(); i++) {
        // SAFETY: index checked against length in for-statement.
        c = UNSAFE_BUFFERS(string[i]);
        if (unicode::IsCollapsibleSpace(c)) {
          break;
        }
      }
      AppendTransformedString(
          transformed.Substring(start_of_non_space, i - start_of_non_space),
          *layout_object);

      if (i == string.length()) {
        end_collapse = InlineItem::kNotCollapsible;
        break;
      }

      // Process a collapsible space run. First, find the end of the run.
      DCHECK_EQ(c, UNSAFE_TODO(string[i]));
      DCHECK(unicode::IsCollapsibleSpace(c));
      wtf_size_t start_of_spaces = i;
      space_run_has_newline = MoveToEndOfCollapsibleSpaces(string, &i, &c);

      // Because leading spaces are handled before this loop, no need to check
      // cross-item collapsing.
      DCHECK(start_of_spaces);

      // If this space run contains a newline, apply segment break rules.
      bool remove_newline = space_run_has_newline &&
                            ShouldRemoveNewline(text_, text_.length(), style,
                                                StringView(string, i), style);
      if (remove_newline) [[unlikely]] {
        // |kNotCollapsible| because the newline is removed, not collapsed.
        end_collapse = InlineItem::kNotCollapsible;
        space_run_has_newline = false;
      } else {
        // If the segment break rules did not remove the run, append a space.
        text_.Append(GetCollapsedSpaceChar(style));
        mapping_builder_.AppendIdentityMapping(1);
        start_of_spaces++;
        end_collapse = InlineItem::kCollapsible;
      }

      if (i != start_of_spaces)
        mapping_builder_.AppendCollapsedMapping(i - start_of_spaces);

      // If this space run is at the end of this item, keep whether the
      // collapsible space run has a newline or not in the item.
      if (i == string.length()) {
        break;
      }
    }
  }

  DCHECK_GE(text_.length(), start_offset);
  if (text_.length() == start_offset) [[unlikely]] {
    AppendEmptyTextItem(layout_object);
    return;
  }

  InlineItem& item = AppendItem(items_, InlineItem::kText, start_offset,
                                text_.length(), layout_object);
  item.SetEndCollapseType(end_collapse, space_run_has_newline);
  DCHECK(!item.IsEmptyItem());
  is_block_level_ = false;
}

template <typename MappingBuilder>
bool InlineItemsBuilderTemplate<MappingBuilder>::
    ShouldInsertBreakOpportunityAfterLeadingPreservedSpaces(
        StringView string,
        const ComputedStyle& style,
        wtf_size_t index) const {
  DCHECK_LE(index, string.length());
  if (is_text_combine_) [[unlikely]] {
    return false;
  }
  // Check if we are at a preserved space character and auto-wrap is enabled.
  // SAFETY: index checked before use in ||-expression.
  if (style.ShouldCollapseWhiteSpaces() || !style.ShouldWrapLine() ||
      !string.length() || index >= string.length() ||
      UNSAFE_BUFFERS(string[index]) != uchar::kSpace) {
    return false;
  }

  // Preserved leading spaces must be at the beginning of the first line or just
  // after a forced break.
  if (index) {
    // SAFETY: zero-length string or out-of-range index returned false above.
    return UNSAFE_BUFFERS(string[index - 1]) == uchar::kLineFeed;
  }
  return text_.empty() || text_[text_.length() - 1] == uchar::kLineFeed;
}

template <typename MappingBuilder>
void InlineItemsBuilderTemplate<MappingBuilder>::
    InsertBreakOpportunityAfterLeadingPreservedSpaces(
        const TransformedString& transformed,
        const ComputedStyle& style,
        LayoutText* layout_object,
        wtf_size_t* start) {
  DCHECK(start);
  StringView string = transformed.View();
  if (ShouldInsertBreakOpportunityAfterLeadingPreservedSpaces(
          string, style, *start)) [[unlikely]] {
    wtf_size_t end = *start;
    do {
      ++end;
    } while (end < string.length() &&
             UNSAFE_BUFFERS(string[end]) == uchar::kSpace);
    AppendTextItem(transformed.Substring(*start, end - *start), layout_object);
    AppendGeneratedBreakOpportunity(layout_object);
    *start = end;
  }
}

// TODO(yosin): We should remove |style| and |string| parameter because of
// except for testing, we can get them from |LayoutText|.
// Even when without whitespace collapsing, control characters (newlines and
// tabs) are in their own control items to make the line breaker not special.
template <typename MappingBuilder>
void InlineItemsBuilderTemplate<MappingBuilder>::AppendPreserveWhitespace(
    const TransformedString& transformed,
    const ComputedStyle* style,
    LayoutText* layout_object) {
  DCHECK(style);

  // A soft wrap opportunity exists at the end of the sequence of preserved
  // spaces. https://drafts.csswg.org/css-text-3/#white-space-phase-1
  // Due to our optimization to give opportunities before spaces, the
  // opportunity after leading preserved spaces needs a special code in the line
  // breaker. Generate an opportunity to make it easy.
  wtf_size_t start = 0;
  InsertBreakOpportunityAfterLeadingPreservedSpaces(transformed, *style,
                                                    layout_object, &start);
  const StringView transformed_view = transformed.View();
  const wtf_size_t length = transformed_view.length();
  if (start >= length) [[unlikely]] {
    return;
  }
  if (layout_object->HasNoControlItems()) {
    AppendTextItem(transformed.Substring(start), layout_object);
    return;
  }
  wtf_size_t control = transformed_view.Find(IsControlItemCharacter, start);
  if (control == kNotFound) {
    layout_object->SetHasNoControlItems();
    AppendTextItem(transformed.Substring(start), layout_object);
    return;
  }

  // Split the transformed string by control items.
  while (start < length) {
    if (control != start) {
      AppendTextItem(transformed.Substring(start, control - start),
                     layout_object);
      if (control >= length) {
        break;
      }
      start = control;
    }

    const UChar c = UNSAFE_TODO(transformed_view[start]);
    switch (c) {
      case uchar::kLineFeed:
        if (is_text_combine_ || ruby_text_nesting_level_ > 0) [[unlikely]] {
          start++;
          AppendTextItem(TransformedString(" "), layout_object);
          break;
        }
        AppendForcedBreak(layout_object);
        start++;
        // A forced break is not a collapsible space, but following collapsible
        // spaces are leading spaces and they need a special code in the line
        // breaker. Generate an opportunity to make it easy.
        InsertBreakOpportunityAfterLeadingPreservedSpaces(
            transformed, *style, layout_object, &start);
        break;
      case uchar::kTab: {
        wtf_size_t tab_end = transformed_view.Find(
            [](UChar c) { return c != uchar::kTab; }, start + 1);
        if (tab_end == kNotFound) {
          tab_end = length;
        }
        InlineItem& item = AppendTextItem(
            InlineItem::kControl, transformed.Substring(start, tab_end - start),
            layout_object);
        item.SetTextType(TextItemType::kFlowControl);
        start = tab_end;
        is_score_line_break_disabled_ = true;
        break;
      }
      case uchar::kZeroWidthNonJoiner:
        // ZWNJ splits item, but it should be text.
        control = transformed_view.Find(IsControlItemCharacter, start + 1);
        if (control == kNotFound) {
          control = length;
        }
        continue;
      default: {
        DCHECK(IsControlItemCharacter(c));
        InlineItem& item = Append(InlineItem::kControl, c, layout_object);
        item.SetTextType(TextItemType::kFlowControl);
        start++;
        break;
      }
    }
    if (start >= length) {
      break;
    }

    control = transformed_view.Find(IsControlItemCharacter, start);
    if (control == kNotFound) {
      control = length;
    }
  }
}

template <typename MappingBuilder>
void InlineItemsBuilderTemplate<MappingBuilder>::AppendPreserveNewline(
    const TransformedString& transformed,
    const ComputedStyle* style,
    LayoutText* layout_object) {
  StringView string = transformed.View();
  for (wtf_size_t start = 0; start < string.length();) {
    // SAFETY: index checked against length in for-statement.
    if (UNSAFE_BUFFERS(string[start]) == uchar::kLineFeed) {
      AppendForcedBreakCollapseWhitespace(layout_object);
      start++;
      continue;
    }

    wtf_size_t end = string.find(uchar::kLineFeed, start + 1);
    if (end == kNotFound)
      end = string.length();
    DCHECK_GE(end, start);
    AppendCollapseWhitespace(transformed.Substring(start, end - start), style,
                             layout_object);
    start = end;
  }
}

template <typename MappingBuilder>
void InlineItemsBuilderTemplate<MappingBuilder>::AppendForcedBreak(
    LayoutObject* layout_object) {
  DCHECK(layout_object);
  // Combined text should ignore force line break[1].
  // [1] https://drafts.csswg.org/css-writing-modes-3/#text-combine-layout
  DCHECK(!is_text_combine_);
  // At the forced break, add bidi controls to pop all contexts.
  // https://drafts.csswg.org/css-writing-modes-3/#bidi-embedding-breaks
  if (!bidi_context_.empty()) {
    typename MappingBuilder::SourceNodeScope scope(&mapping_builder_, nullptr);
    // These bidi controls need to be associated with the |layout_object| so
    // that items from a LayoutObject are consecutive.
    for (const auto& bidi : std::views::reverse(bidi_context_)) {
      AppendOpaque(InlineItem::kBidiControl, bidi.exit, layout_object);
    }
  }

  InlineItem& item =
      Append(InlineItem::kControl, uchar::kLineFeed, layout_object);
  item.SetTextType(TextItemType::kForcedLineBreak);

  // A forced break is not a collapsible space, but following collapsible spaces
  // are leading spaces and that they should be collapsed.
  // Pretend that this item ends with a collapsible space, so that following
  // collapsible spaces can be collapsed.
  item.SetEndCollapseType(InlineItem::kCollapsible, false);

  // Then re-add bidi controls to restore the bidi context.
  if (!bidi_context_.empty()) {
    typename MappingBuilder::SourceNodeScope scope(&mapping_builder_, nullptr);
    for (const auto& bidi : bidi_context_) {
      AppendOpaque(InlineItem::kBidiControl, bidi.enter, layout_object);
    }
  }

  DidAppendForcedBreak();
}

template <typename MappingBuilder>
void InlineItemsBuilderTemplate<MappingBuilder>::
    AppendForcedBreakCollapseWhitespace(LayoutObject* layout_object) {
  // Remove collapsible spaces immediately before a preserved newline.
  RemoveTrailingCollapsibleSpaceIfExists();

  AppendForcedBreak(layout_object);
}

template <typename MappingBuilder>
InlineItem& InlineItemsBuilderTemplate<MappingBuilder>::AppendBreakOpportunity(
    LayoutObject* layout_object) {
  DCHECK(layout_object);
  InlineItem& item =
      AppendOpaque(InlineItem::kControl, uchar::kZeroWidthSpace, layout_object);
  item.SetTextType(TextItemType::kFlowControl);
  return item;
}

// The logic is similar to AppendForcedBreak().
template <typename MappingBuilder>
void InlineItemsBuilderTemplate<MappingBuilder>::ExitAndEnterSvgTextChunk(
    LayoutText& layout_text) {
  DCHECK(block_flow_->IsSVGText());
  DCHECK(text_chunk_offsets_);

  if (bidi_context_.empty())
    return;
  typename MappingBuilder::SourceNodeScope scope(&mapping_builder_, nullptr);
  // These bidi controls need to be associated with the |layout_text| so
  // that items from a LayoutObject are consecutive.
  for (const auto& bidi : std::views::reverse(bidi_context_)) {
    AppendOpaque(InlineItem::kBidiControl, bidi.exit, &layout_text);
  }

  // Then re-add bidi controls to restore the bidi context.
  for (const auto& bidi : bidi_context_)
    AppendOpaque(InlineItem::kBidiControl, bidi.enter, &layout_text);
}

template <typename MappingBuilder>
void InlineItemsBuilderTemplate<MappingBuilder>::EnterSvgTextChunk(
    const ComputedStyle* style) {
  if (!block_flow_->IsSVGText() || !text_chunk_offsets_) [[likely]] {
    return;
  }
  EnterBidiContext(nullptr, style, uchar::kLeftToRightIsolate,
                   uchar::kRightToLeftIsolate, uchar::kPopDirectionalIsolate);
  // This context is automatically popped by Exit(nullptr) in ExitBlock().
}

template <typename MappingBuilder>
InlineItem& InlineItemsBuilderTemplate<MappingBuilder>::Append(
    InlineItem::InlineItemType type,
    UChar character,
    LayoutObject* layout_object) {
  DCHECK_NE(character, uchar::kSpace);

  has_non_orc_16bit_ = has_non_orc_16bit_ || IsNonOrc16BitCharacter(character);
  text_.Append(character);
  mapping_builder_.AppendIdentityMapping(1);
  wtf_size_t end_offset = text_.length();
  InlineItem& item =
      AppendItem(items_, type, end_offset - 1, end_offset, layout_object);
  is_block_level_ &= item.IsBlockLevel();
  return item;
}

template <typename MappingBuilder>
void InlineItemsBuilderTemplate<MappingBuilder>::AppendAtomicInline(
    LayoutObject* layout_object) {
  DCHECK(layout_object);
  typename MappingBuilder::SourceNodeScope scope(&mapping_builder_,
                                                 layout_object);
  RestoreTrailingCollapsibleSpaceIfRemoved();
  Append(InlineItem::kAtomicInline, uchar::kObjectReplacementCharacter,
         layout_object);

  // When this atomic inline is inside of an inline box, the height of the
  // inline box can be different from the height of the atomic inline. Ensure
  // the inline box creates a box fragment so that its height is available in
  // the fragment tree.
  if (!boxes_.empty()) {
    BoxInfo* current_box = &boxes_.back();
    if (!current_box->should_create_box_fragment)
      current_box->SetShouldCreateBoxFragment(items_);
  }
}

template <typename MappingBuilder>
void InlineItemsBuilderTemplate<MappingBuilder>::AppendBlockInInline(
    LayoutObject* layout_object) {
  DCHECK(layout_object);
  // Before a block-in-inline is like after a forced break.
  RemoveTrailingCollapsibleSpaceIfExists();
  InlineItem& item = Append(InlineItem::kBlockInInline,
                            uchar::kObjectReplacementCharacter, layout_object);
  // After a block-in-inline is like after a forced break. See
  // |AppendForcedBreak|.
  item.SetEndCollapseType(InlineItem::kCollapsible, false);

  if (ShouldUpdateLayoutObject()) {
    // Prevent the inline box from culling to avoid the need of the special
    // logic when traversing.
    DCHECK(!layout_object->Parent() ||
           IsA<LayoutInline>(layout_object->Parent()));
    if (auto* parent = To<LayoutInline>(layout_object->Parent()))
      parent->SetShouldCreateBoxFragment();
  }

  // Block-in-inline produces 3 logical paragraphs. It requires to bisect
  // block-in-inline, before it and after it separately. See
  // `ParagraphLineBreaker`.
  is_bisect_line_break_disabled_ = true;
}

template <typename MappingBuilder>
void InlineItemsBuilderTemplate<MappingBuilder>::AppendFloating(
    LayoutObject* layout_object) {
  // Out-of-flow elements should be ignored for text processing.
  // https://drafts.csswg.org/css-text-3/#text-encoding
  AppendOpaque(InlineItem::kFloating, layout_object);
  has_floats_ = true;
  // Floats/exclusions require computing line heights, which is currently
  // skipped during the bisect. See `ParagraphLineBreaker`.
  is_bisect_line_break_disabled_ = true;
  // `ScoreLineBreaker` supports "simple" floats. See`LineWidths`.
}

template <typename MappingBuilder>
void InlineItemsBuilderTemplate<MappingBuilder>::AppendOutOfFlowPositioned(
    LayoutObject* layout_object) {
  // Out-of-flow elements should be ignored for text processing.
  // https://drafts.csswg.org/css-text-3/#text-encoding
  AppendOpaque(InlineItem::kOutOfFlowPositioned, layout_object);
  has_out_of_flow_positioned_ = true;
}

template <typename MappingBuilder>
InlineItem& InlineItemsBuilderTemplate<MappingBuilder>::AppendOpaque(
    InlineItem::InlineItemType type,
    UChar character,
    LayoutObject* layout_object) {
  has_non_orc_16bit_ = has_non_orc_16bit_ || IsNonOrc16BitCharacter(character);
  text_.Append(character);
  mapping_builder_.AppendIdentityMapping(1);
  wtf_size_t end_offset = text_.length();
  InlineItem& item =
      AppendItem(items_, type, end_offset - 1, end_offset, layout_object);
  item.SetEndCollapseType(InlineItem::kOpaqueToCollapsing);
  is_block_level_ &= item.IsBlockLevel();
  return item;
}

template <typename MappingBuilder>
void InlineItemsBuilderTemplate<MappingBuilder>::AppendOpaque(
    InlineItem::InlineItemType type,
    LayoutObject* layout_object) {
  wtf_size_t end_offset = text_.length();
  InlineItem& item =
      AppendItem(items_, type, end_offset, end_offset, layout_object);
  item.SetEndCollapseType(InlineItem::kOpaqueToCollapsing);
  is_block_level_ &= item.IsBlockLevel();
}

// Removes the collapsible space at the end of |text_| if exists.
template <typename MappingBuilder>
void InlineItemsBuilderTemplate<
    MappingBuilder>::RemoveTrailingCollapsibleSpaceIfExists() {
  if (InlineItem* item = LastItemToCollapseWith(items_)) {
    if (item->EndCollapseType() == InlineItem::kCollapsible) {
      RemoveTrailingCollapsibleSpace(item);
    }
  }
}

// Removes the collapsible space at the end of the specified item.
template <typename MappingBuilder>
void InlineItemsBuilderTemplate<MappingBuilder>::RemoveTrailingCollapsibleSpace(
    InlineItem* item) {
  DCHECK(item);
  DCHECK_EQ(item->EndCollapseType(), InlineItem::kCollapsible);
  DCHECK_GT(item->Length(), 0u);

  // A forced break pretends that it's a collapsible space, see
  // |AppendForcedBreak()|. It should not be removed.
  if (item->Type() != InlineItem::kText) {
    DCHECK(item->Type() == InlineItem::kControl ||
           item->Type() == InlineItem::kBlockInInline);
    return;
  }

  DCHECK_GT(item->EndOffset(), item->StartOffset());
  wtf_size_t space_offset = item->EndOffset() - 1;
  DCHECK(text_[space_offset] == uchar::kSpace ||
         text_[space_offset] == uchar::kIdeographicSpace);
  text_.erase(space_offset);
  mapping_builder_.CollapseTrailingSpace(space_offset);

  // Keep the item even if the length became zero. This is not needed for
  // the layout purposes, but needed to maintain LayoutObject states. See
  // |AppendEmptyTextItem()|.
  item->SetEndOffset(item->EndOffset() - 1);
  item->SetEndCollapseType(InlineItem::kCollapsed);

  // Trailing spaces can be removed across non-character items.
  // Adjust their offsets if after the removed index.
  for (auto& i : base::span(*items_).subspan(item->Index(*items_) + 1)) {
    i->SetOffset(i->StartOffset() - 1, i->EndOffset() - 1);
  }
}

// Restore removed collapsible space at the end of items.
template <typename MappingBuilder>
void InlineItemsBuilderTemplate<
    MappingBuilder>::RestoreTrailingCollapsibleSpaceIfRemoved() {
  if (InlineItem* last_item = LastItemToCollapseWith(items_)) {
    if (last_item->EndCollapseType() == InlineItem::kCollapsed) {
      RestoreTrailingCollapsibleSpace(last_item);
    }
  }
}

// Restore removed collapsible space at the end of the specified item.
template <typename MappingBuilder>
void InlineItemsBuilderTemplate<
    MappingBuilder>::RestoreTrailingCollapsibleSpace(InlineItem* item) {
  DCHECK(item);
  DCHECK(item->EndCollapseType() == InlineItem::kCollapsed);

  mapping_builder_.RestoreTrailingCollapsibleSpace(
      To<LayoutText>(*item->GetLayoutObject()), item->EndOffset());

  text_.Insert(item->EndOffset(), GetCollapsedSpaceChar(item->Style()));

  item->SetEndOffset(item->EndOffset() + 1);
  item->SetEndCollapseType(InlineItem::kCollapsible);

  for (auto& i : base::span(*items_).subspan(item->Index(*items_) + 1)) {
    i->SetOffset(i->StartOffset() + 1, i->EndOffset() + 1);
  }
}

template <typename MappingBuilder>
void InlineItemsBuilderTemplate<MappingBuilder>::EnterBidiContext(
    LayoutObject* node,
    UChar enter,
    UChar exit) {
  AppendOpaque(InlineItem::kBidiControl, enter);
  bidi_context_.push_back(BidiContext{node, enter, exit});
  has_bidi_controls_ = true;
}

template <typename MappingBuilder>
void InlineItemsBuilderTemplate<MappingBuilder>::EnterBidiContext(
    LayoutObject* node,
    const ComputedStyle* style,
    UChar ltr_enter,
    UChar rtl_enter,
    UChar exit) {
  EnterBidiContext(node, IsLtr(style->Direction()) ? ltr_enter : rtl_enter,
                   exit);
}

template <typename MappingBuilder>
void InlineItemsBuilderTemplate<MappingBuilder>::EnterBlock(
    const ComputedStyle* style) {
  // The ScoreLineBreaker doesn't support non-legacy line clamp.
  if (RuntimeEnabledFeatures::CSSLineClampEnabled() && style->HasLineClamp())
      [[unlikely]] {
    is_score_line_break_disabled_ = true;
  }

  // Handle bidi-override on the block itself.
  if (style->RtlOrdering() == EOrder::kLogical) {
    EnterSvgTextChunk(style);
    switch (style->GetUnicodeBidi()) {
      case UnicodeBidi::kNormal:
      case UnicodeBidi::kEmbed:
      case UnicodeBidi::kIsolate:
        // Isolate and embed values are enforced by default and redundant on the
        // block elements.
        // Direction is handled as the paragraph level by
        // BidiParagraph::SetParagraph().
        if (style->Direction() == TextDirection::kRtl)
          has_bidi_controls_ = true;
        break;
      case UnicodeBidi::kBidiOverride:
      case UnicodeBidi::kIsolateOverride:
        EnterBidiContext(nullptr, style, uchar::kLeftToRightOverride,
                         uchar::kRightToLeftOverride,
                         uchar::kPopDirectionalFormatting);
        break;
      case UnicodeBidi::kPlaintext:
        // Plaintext is handled as the paragraph level by
        // BidiParagraph::SetParagraph().
        has_bidi_controls_ = true;
        // It's not easy to compute which lines will change with `unicode-bidi:
        // plaintext`. Since it is quite uncommon that just disable line cache.
        has_unicode_bidi_plain_text_ = true;
        break;
    }
  } else {
    DCHECK_EQ(style->RtlOrdering(), EOrder::kVisual);
    EnterBidiContext(nullptr, style, uchar::kLeftToRightOverride,
                     uchar::kRightToLeftOverride,
                     uchar::kPopDirectionalFormatting);
  }

  if (style->GetTextEmphasisMark() != TextEmphasisMark::kNone) {
    has_text_emphasis_ = true;
  }

  if (style->IsDisplayListItem() && style->ListStyleType()) {
    is_block_level_ = false;
  }
}

template <typename MappingBuilder>
void InlineItemsBuilderTemplate<MappingBuilder>::EnterInline(
    LayoutInline* node) {
  DCHECK(node);

  // https://drafts.csswg.org/css-writing-modes-3/#bidi-control-codes-injection-table
  const ComputedStyle& style = node->Style();
  if (style.RtlOrdering() == EOrder::kLogical) {
    switch (style.GetUnicodeBidi()) {
      case UnicodeBidi::kNormal:
        break;
      case UnicodeBidi::kEmbed:
        EnterBidiContext(node, &style, uchar::kLeftToRightEmbedding,
                         uchar::kRightToLeftEmbedding,
                         uchar::kPopDirectionalFormatting);
        break;
      case UnicodeBidi::kBidiOverride:
        EnterBidiContext(node, &style, uchar::kLeftToRightOverride,
                         uchar::kRightToLeftOverride,
                         uchar::kPopDirectionalFormatting);
        break;
      case UnicodeBidi::kIsolate:
        EnterBidiContext(node, &style, uchar::kLeftToRightIsolate,
                         uchar::kRightToLeftIsolate,
                         uchar::kPopDirectionalIsolate);
        break;
      case UnicodeBidi::kPlaintext:
        has_unicode_bidi_plain_text_ = true;
        EnterBidiContext(node, uchar::kFirstStrongIsolate,
                         uchar::kPopDirectionalIsolate);
        break;
      case UnicodeBidi::kIsolateOverride:
        EnterBidiContext(node, uchar::kFirstStrongIsolate,
                         uchar::kPopDirectionalIsolate);
        EnterBidiContext(node, &style, uchar::kLeftToRightOverride,
                         uchar::kRightToLeftOverride,
                         uchar::kPopDirectionalFormatting);
        break;
    }
  }

  if (style.GetTextEmphasisMark() != TextEmphasisMark::kNone) {
    has_text_emphasis_ = true;
  }

  has_ruby_ = has_ruby_ || node->IsInlineRubyText();
  if (node->IsInlineRubyText()) {
    ++ruby_text_nesting_level_;
    typename MappingBuilder::SourceNodeScope scope(&mapping_builder_, nullptr);
    if (!node->Parent()->IsInlineRuby()) {
      // This creates a ruby column with a placeholder-only ruby-base.
      AppendOpaque(InlineItem::kOpenRubyColumn,
                   IsLtr(style.Direction()) ? uchar::kLeftToRightIsolate
                                            : uchar::kRightToLeftIsolate,
                   nullptr);
      AppendOpaque(InlineItem::kRubyLinePlaceholder, nullptr);
      is_score_line_break_disabled_ = true;
    } else {
      AppendOpaque(InlineItem::kRubyLinePlaceholder, node->Parent());
    }
  }
  AppendOpaque(InlineItem::kOpenTag, node);

  if (NeedsBoxInfo()) {
    // Set |ShouldCreateBoxFragment| of the parent box if needed.
    BoxInfo* current_box =
        &boxes_.emplace_back(items_->size() - 1, *items_->back());
    if (boxes_.size() > 1) {
      BoxInfo* parent_box = std::prev(current_box);
      if (!parent_box->should_create_box_fragment &&
          parent_box->ShouldCreateBoxFragmentForChild(*current_box)) {
        parent_box->SetShouldCreateBoxFragment(items_);
      }
    }
  }

  typename MappingBuilder::SourceNodeScope scope(&mapping_builder_, nullptr);
  if (node->IsInlineRuby()) {
    AppendOpaque(InlineItem::kOpenRubyColumn,
                 IsLtr(style.Direction()) ? uchar::kLeftToRightIsolate
                                          : uchar::kRightToLeftIsolate,
                 node);
    if (kDisableForcedBreakInRubyColumn) {
      ++ruby_text_nesting_level_;
    }
    AppendOpaque(InlineItem::kRubyLinePlaceholder, node);
    is_score_line_break_disabled_ = true;
  } else if (node->IsInlineRubyText()) {
    AppendOpaque(InlineItem::kRubyLinePlaceholder, node);
  }
}

template <typename MappingBuilder>
void InlineItemsBuilderTemplate<MappingBuilder>::ExitBlock() {
  Exit(nullptr);

  // Segment Break Transformation Rules[1] defines to keep trailing new lines,
  // but it will be removed in Phase II[2]. We prefer not to add trailing new
  // lines and collapsible spaces in Phase I.
  RemoveTrailingCollapsibleSpaceIfExists();
}

template <typename MappingBuilder>
void InlineItemsBuilderTemplate<MappingBuilder>::ExitInline(
    LayoutObject* node) {
  DCHECK(node);

  if (node->IsInlineRuby()) {
    if (kDisableForcedBreakInRubyColumn) {
      --ruby_text_nesting_level_;
    }
    typename MappingBuilder::SourceNodeScope scope(&mapping_builder_, nullptr);
    wtf_size_t size = items_->size();
    if (size >= 3 &&
        items_->at(size - 3)->Type() == InlineItem::kCloseRubyColumn &&
        items_->at(size - 2)->Type() == InlineItem::kOpenRubyColumn &&
        items_->at(size - 1)->Type() == InlineItem::kRubyLinePlaceholder) {
      // Remove the last kOpenRubyColumn and kRubyLinePlaceholder.
      text_.Resize(items_->at(size - 2)->StartOffset());
      items_->Shrink(size - 2);
      // kOpenRubyColumn called AppendIdentityMapping(1).
      mapping_builder_.RevertIdentityMapping1();
    } else {
      AppendOpaque(InlineItem::kCloseRubyColumn, uchar::kPopDirectionalIsolate,
                   node);
    }
  } else if (node->IsInlineRubyText()) {
    typename MappingBuilder::SourceNodeScope scope(&mapping_builder_, nullptr);
    AppendOpaque(InlineItem::kRubyLinePlaceholder, node);
  }

  if (NeedsBoxInfo()) {
    BoxInfo* current_box = &boxes_.back();
    if (!current_box->should_create_box_fragment) {
      // Set ShouldCreateBoxFragment if this inline box is empty so that we can
      // compute its position/size correctly. Check this by looking for any
      // non-empty items after the last |kOpenTag|.
      const wtf_size_t open_item_index = current_box->item_index;
      DCHECK_GE(items_->size(), open_item_index + 1);
      DCHECK_EQ((*items_)[open_item_index]->Type(), InlineItem::kOpenTag);
      for (wtf_size_t i = items_->size() - 1;; --i) {
        InlineItem& item = *(*items_)[i];
        if (i == open_item_index) {
          DCHECK_EQ(i, current_box->item_index);
          item.SetShouldCreateBoxFragment();
          break;
        }
        DCHECK_GT(i, current_box->item_index);
        if (item.IsEmptyItem()) {
          // float, abspos, collapsed space(<div>ab <span> </span>).
          // See editing/caret/empty_inlines.html
          // See also [1] for empty line box.
          // [1] https://drafts.csswg.org/css2/visuren.html#phantom-line-box
          continue;
        }
        if (item.IsCollapsibleSpaceOnly()) {
          // Because we can't collapse trailing spaces until next node, we
          // create box fragment for it: <div>ab<span> </span></div>
          // See editing/selection/mixed-editability-10.html
          continue;
        }
        break;
      }
    }

    boxes_.pop_back();
  }

  AppendOpaque(InlineItem::kCloseTag, node);

  if (node->IsInlineRubyText()) {
    --ruby_text_nesting_level_;
    typename MappingBuilder::SourceNodeScope scope(&mapping_builder_, nullptr);
    if (node->Parent()->IsInlineRuby()) {
      LayoutObject* ruby_container = node->Parent();
      AppendOpaque(InlineItem::kCloseRubyColumn, uchar::kPopDirectionalIsolate,
                   ruby_container);
      // This produces almost-empty ruby-columns if </ruby> follows.
      // The beginning part of this function removes such ruby-columns.
      AppendOpaque(InlineItem::kOpenRubyColumn,
                   IsLtr(node->Parent()->Style().Direction())
                       ? uchar::kLeftToRightIsolate
                       : uchar::kRightToLeftIsolate,
                   ruby_container);
      AppendOpaque(InlineItem::kRubyLinePlaceholder, node);
      is_score_line_break_disabled_ = true;
    } else {
      AppendOpaque(InlineItem::kCloseRubyColumn, uchar::kPopDirectionalIsolate,
                   nullptr);
    }
  }

  Exit(node);
}

template <typename MappingBuilder>
void InlineItemsBuilderTemplate<MappingBuilder>::Exit(LayoutObject* node) {
  while (!bidi_context_.empty() && bidi_context_.back().node == node) {
    AppendOpaque(InlineItem::kBidiControl, bidi_context_.back().exit);
    bidi_context_.pop_back();
  }
}

template <typename MappingBuilder>
void InlineItemsBuilderTemplate<MappingBuilder>::DidFinishCollectInlines(
    InlineNodeData* data) {
  data->text_content = ToString();
  data->has_non_orc_16bit_ = has_non_orc_16bit_;

  // Set |is_bidi_enabled_| for all UTF-16 strings for now, because at this
  // point the string may or may not contain RTL characters.
  // |SegmentText()| will analyze the text and reset |is_bidi_enabled_| if it
  // doesn't contain any RTL characters.
  data->is_bidi_enabled_ =
      HasBidiControls() ||
      (has_non_orc_16bit_ && unicode::MaybeBidiRtl(data->text_content));
  data->has_floats_ = has_floats_;
  data->has_out_of_flow_positioned_ = has_out_of_flow_positioned_;
  data->has_initial_letter_box_ = has_initial_letter_box_;
  data->has_ruby_ = has_ruby_;
  data->has_text_emphasis_ = has_text_emphasis_;
  data->is_block_level_ = IsBlockLevel();
  data->has_block_level_text_ = IsBlockLevel() && has_text_;
  data->changes_may_affect_earlier_lines_ = HasUnicodeBidiPlainText();
  data->is_bisect_line_break_disabled_ = is_bisect_line_break_disabled_;
  data->is_score_line_break_disabled_ = is_score_line_break_disabled_;

#if DCHECK_IS_ON()
  data->CheckConsistency();
#endif
}

template <typename MappingBuilder>
void InlineItemsBuilderTemplate<MappingBuilder>::SetHasInititialLetterBox() {
  DCHECK(!items_->empty());
  DCHECK(!has_initial_letter_box_);
  has_initial_letter_box_ = true;
  // Floats/exclusions require computing line heights, which is currently
  // skipped during the bisect. See `ParagraphLineBreaker`.
  is_bisect_line_break_disabled_ = true;
  is_score_line_break_disabled_ = true;
}

template <typename MappingBuilder>
void InlineItemsBuilderTemplate<MappingBuilder>::SetIsSymbolMarker() {
  DCHECK(!items_->empty());
  items_->back()->SetIsSymbolMarker();
}

template <typename MappingBuilder>
bool InlineItemsBuilderTemplate<MappingBuilder>::ShouldUpdateLayoutObject()
    const {
  return true;
}

// Ensure this LayoutObject IsInLayoutNGInlineFormattingContext and does not
// have associated NGPaintFragment.
template <typename MappingBuilder>
void InlineItemsBuilderTemplate<MappingBuilder>::ClearInlineFragment(
    LayoutObject* object) {
  object->SetIsInLayoutNGInlineFormattingContext(true);
}

template <typename MappingBuilder>
void InlineItemsBuilderTemplate<MappingBuilder>::ClearNeedsLayout(
    LayoutObject* object) {
  // |CollectInlines()| for the pre-layout does not |ClearNeedsLayout|. It is
  // done during the actual layout because re-layout may not require
  // |CollectInlines()|.
  object->ClearNeedsCollectInlines();
  ClearInlineFragment(object);

  // Reset previous items if they cannot be reused to prevent stale items
  // for subsequent layouts. Items that can be reused have already been
  // added to the builder.
  if (object->IsText()) {
    To<LayoutText>(object)->ClearInlineItems();
    has_text_ = true;
  }
}

template <typename MappingBuilder>
void InlineItemsBuilderTemplate<MappingBuilder>::UpdateShouldCreateBoxFragment(
    LayoutInline* object) {
  object->UpdateShouldCreateBoxFragment();
}

// |OffsetMappingBuilder| doesn't change states of |LayoutObject|
template <>
bool InlineItemsBuilderTemplate<
    OffsetMappingBuilder>::ShouldUpdateLayoutObject() const {
  return false;
}

// |OffsetMappingBuilder| doesn't change states of |LayoutObject|
template <>
void InlineItemsBuilderTemplate<OffsetMappingBuilder>::ClearNeedsLayout(
    LayoutObject* object) {}

// |OffsetMappingBuilder| doesn't change states of |LayoutObject|
template <>
void InlineItemsBuilderTemplate<OffsetMappingBuilder>::ClearInlineFragment(
    LayoutObject*) {}

// |OffsetMappingBuilder| doesn't change states of |LayoutInline|
template <>
void InlineItemsBuilderTemplate<
    OffsetMappingBuilder>::UpdateShouldCreateBoxFragment(LayoutInline*) {}

template <typename MappingBuilder>
void InlineItemsBuilderTemplate<MappingBuilder>::BidiContext::Trace(
    Visitor* visitor) const {
  visitor->Trace(node);
}

template class CORE_TEMPLATE_EXPORT
    InlineItemsBuilderTemplate<EmptyOffsetMappingBuilder>;
template class CORE_TEMPLATE_EXPORT
    InlineItemsBuilderTemplate<OffsetMappingBuilder>;

}  // namespace blink
