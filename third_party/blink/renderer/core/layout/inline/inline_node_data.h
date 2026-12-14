// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_LAYOUT_INLINE_INLINE_NODE_DATA_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_LAYOUT_INLINE_INLINE_NODE_DATA_H_

#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/layout/inline/inline_items_data.h"
#include "third_party/blink/renderer/core/layout/svg/svg_inline_node_data.h"

namespace blink {

template <typename OffsetMappingBuilder>
class InlineItemsBuilderTemplate;

// Data which is required for inline nodes.
struct CORE_EXPORT InlineNodeData final : InlineItemsData {
 public:
  InlineNodeData() : InlineItemsData(DataType::kNodeData) {}
  // Returns true if `text_content` contains 16-bit characters that may need
  // script, emoji or bidi segmentation. See IsNonOrc16BitCharacter().
  // TODO(crbug.com/340606789): Rename this. It is not only for ORC now.
  bool HasNonOrc16BitCharacters() const { return has_non_orc_16bit_; }
  bool IsBidiEnabled() const { return is_bidi_enabled_; }
  TextDirection BaseDirection() const {
    return static_cast<TextDirection>(base_direction_);
  }
  void DisableBidi();

  bool HasFloats() const { return has_floats_; }
  bool HasOutOfFlowPositioned() const { return has_out_of_flow_positioned_; }
  bool HasFloatingOrOutOfFlowPositioned() const {
    return HasFloats() || HasOutOfFlowPositioned();
  }
  bool HasInitialLetterBox() const { return has_initial_letter_box_; }
  bool HasRuby() const { return has_ruby_; }
  bool HasTextEmphasis() const { return has_text_emphasis_; }

  bool IsBlockLevel() const { return is_block_level_; }
  bool HasBlockLevelText() const {
    return !text_content.IsNull() && has_block_level_text_;
  }

  // True if this node can't use the bisection in `ParagraphLineBreaker`.
  bool IsBisectLineBreakDisabled() const {
    return is_bisect_line_break_disabled_;
  }
  // True if this node can't use the `ScoreLineBreaker`, that can be
  // determined by `CollectInlines`. Conditions that can change without
  // `CollectInlines` are in `LineBreaker::ShouldDisableScoreLineBreak()`.
  bool IsScoreLineBreakDisabled() const {
    return is_score_line_break_disabled_;
  }

  bool HasFirstLineItems() const { return first_line_items_; }

  const InlineItemsData& ItemsData(bool is_first_line) const {
    return !is_first_line || !first_line_items_ ? (const InlineItemsData&)*this
                                                : *first_line_items_;
  }

  void TraceAfterDispatch(Visitor* visitor) const;

 private:
  void SetBaseDirection(TextDirection direction) {
    base_direction_ = std::to_underlying(direction);
  }

  friend class InlineItemsBuilderTest;
  friend class InlineNode;
  friend class InlineNodeForTest;
  friend class OffsetMappingTest;

  template <typename OffsetMappingBuilder>
  friend class InlineItemsBuilderTemplate;

  // Flags placed first for packing with InlineItemsData::data_type_.
  bool has_non_orc_16bit_ : 1;
  bool is_bidi_enabled_ : 1;
  bool base_direction_ : 1;  // TextDirection

  bool has_floats_ : 1;
  bool has_out_of_flow_positioned_ : 1;

  // True if this node contains initial letter box. This value is used for
  // clearing. To control whether subsequent blocks overlap with initial
  // letter[1].
  //   ****** his node ends here.
  //     *    This text from subsequent block one.
  //     *    This text from subsequent block two.
  //     *    This text from subsequent block three.
  // [1] https://drafts.csswg.org/css-inline/#initial-letter-paragraphs
  bool has_initial_letter_box_ : 1;

  // The node contains <ruby>.
  bool has_ruby_ : 1;

  // The node contains elements with text-emphasis.
  bool has_text_emphasis_ : 1;

  // We use this flag to determine if we have *only* floats, and OOF-positioned
  // children. If so we consider them block-level, and run the
  // |BlockLayoutAlgorithm| instead of the |InlineLayoutAlgorithm|. This is
  // done to pick up block-level static-position behaviour.
  bool is_block_level_ : 1;

  // True if `is_block_level_` is true and at least one collapsed LayoutText
  // child was collected.
  bool has_block_level_text_ : 1;

  // True if changes to an item may affect different layout of earlier lines.
  // May not be able to use line caches even when the line or earlier lines are
  // not dirty.
  bool changes_may_affect_earlier_lines_ : 1;

  bool is_bisect_line_break_disabled_ : 1;
  bool is_score_line_break_disabled_ : 1;

  // End of flags placed first for packing with InlineItemsData::is_node_data_.

  // Items to use for the first line, when the node has :first-line rules.
  //
  // Items have different ComputedStyle, and may also have different
  // text_content and ShapeResult if 'text-transform' is applied or fonts are
  // different.
  Member<InlineItemsData> first_line_items_;

  Member<SvgInlineNodeData> svg_node_data_;
};

template <>
struct DowncastTraits<InlineNodeData> {
  static bool AllowFrom(const InlineItemsData& value) {
    return value.IsNodeData();
  }
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_LAYOUT_INLINE_INLINE_NODE_DATA_H_
