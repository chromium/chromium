// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/layout/inline/inline_box_state.h"

#include <ranges>

#include "third_party/blink/renderer/core/layout/box_fragment_builder.h"
#include "third_party/blink/renderer/core/layout/geometry/logical_offset.h"
#include "third_party/blink/renderer/core/layout/geometry/logical_size.h"
#include "third_party/blink/renderer/core/layout/inline/inline_item_result.h"
#include "third_party/blink/renderer/core/layout/inline/line_box_fragment_builder.h"
#include "third_party/blink/renderer/core/layout/inline/line_info.h"
#include "third_party/blink/renderer/core/layout/inline/line_utils.h"
#include "third_party/blink/renderer/core/layout/inline/used_font.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/core/layout/layout_result.h"
#include "third_party/blink/renderer/core/layout/layout_text_combine.h"
#include "third_party/blink/renderer/core/layout/physical_box_fragment.h"
#include "third_party/blink/renderer/core/layout/relative_utils.h"
#include "third_party/blink/renderer/core/layout/svg/layout_svg_inline_text.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/core/style/text_fit.h"
#include "third_party/blink/renderer/core/svg/svg_length_functions.h"
#include "third_party/blink/renderer/platform/fonts/shaping/shape_result_view.h"
#include "third_party/blink/renderer/platform/heap/collection_support/clear_collection_scope.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"

namespace blink {

namespace {

// TODO(crbug.com/591950863): For performance, it is ideal to propagate the
// annotation (<rt>) LayoutObject directly from LineBreaker to LogicalRubyColumn
// so that ancestry checks are O(1) per column without scanning annotation_items
// or walking up deeper descendants in IsDescendantOf(). We scan here to keep
// the fix localized for mergeability.
const LayoutObject* FindAnnotationLayoutObject(LogicalRubyColumn& column) {
  if (column.annotation_items) {
    for (const LogicalLineItem& child : *column.annotation_items) {
      if (const LayoutObject* layout_object = child.GetLayoutObject()) {
        return layout_object;
      }
      if (child.out_of_flow_positioned_box) {
        return child.out_of_flow_positioned_box;
      }
      if (child.unpositioned_float) {
        return child.unpositioned_float;
      }
    }
  }
  for (const auto& sub_column : column.RubyColumnList()) {
    if (const LayoutObject* layout_object =
            FindAnnotationLayoutObject(*sub_column)) {
      return layout_object;
    }
  }
  return nullptr;
}

}  // namespace

void LogicalRubyColumn::Trace(Visitor* visitor) const {
  visitor->Trace(annotation_items);
  visitor->Trace(state_stack);
}

InlineBoxState::InlineBoxState(InlineBoxState&& state)
    : fragment_start(state.fragment_start),
      item(state.item),
      style(state.style),
      font(state.font),
      scaled_font(state.scaled_font),
      scaling_factor(state.scaling_factor),
      text_fit_scale(state.text_fit_scale),
      metrics(state.metrics),
      text_metrics(state.text_metrics),
      text_top(state.text_top),
      text_height(state.text_height),
      alignment_type(state.alignment_type),
      has_start_edge(state.has_start_edge),
      has_end_edge(state.has_end_edge),
      margins(state.margins),
      borders(state.borders),
      padding(state.padding),
      pending_descendants(std::move(state.pending_descendants)),
      include_used_fonts(state.include_used_fonts),
      has_box_placeholder(state.has_box_placeholder),
      needs_box_fragment(state.needs_box_fragment),
      is_svg_text(state.is_svg_text) {}

void InlineBoxState::ResetStyle(const ComputedStyle& style_ref,
                                bool is_svg,
                                const LayoutObject& layout_object) {
  style = &style_ref;
  is_svg_text = is_svg;
  text_fit_scale = 1.0f;
  if (!is_svg_text) {
    scaling_factor = 1.0f;
    scaled_font = nullptr;
    font = style->GetFont();
    return;
  }
  scaled_font = LayoutSVGInlineText::ComputeNewScaledFontForStyle(
      layout_object, scaling_factor);
  font = scaled_font;
  switch (style_ref.AlignmentBaseline()) {
    case EAlignmentBaseline::kAuto:
    case EAlignmentBaseline::kBaseline:
      alignment_type = style_ref.GetFontBaseline();
      break;
    case EAlignmentBaseline::kBeforeEdge:
    case EAlignmentBaseline::kTextBeforeEdge:
      alignment_type = FontBaseline::kTextOver;
      break;
    case EAlignmentBaseline::kMiddle:
      alignment_type = FontBaseline::kXMiddle;
      break;
    case EAlignmentBaseline::kCentral:
      alignment_type = FontBaseline::kCentral;
      break;
    case EAlignmentBaseline::kAfterEdge:
    case EAlignmentBaseline::kTextAfterEdge:
      alignment_type = FontBaseline::kTextUnder;
      break;
    case EAlignmentBaseline::kIdeographic:
      alignment_type = FontBaseline::kIdeographicUnder;
      break;
    case EAlignmentBaseline::kAlphabetic:
      alignment_type = FontBaseline::kAlphabetic;
      break;
    case EAlignmentBaseline::kHanging:
      alignment_type = FontBaseline::kHanging;
      break;
    case EAlignmentBaseline::kMathematical:
      alignment_type = FontBaseline::kMath;
      break;
  }
}

void InlineBoxState::ComputeTextMetrics(const ComputedStyle& styleref,
                                        const Font& fontref,
                                        FontBaseline ifc_baseline,
                                        const TextFitBlockScale* scale) {
  const auto baseline_type =
      styleref.CssDominantBaseline() == EDominantBaseline::kAuto
          ? ifc_baseline
          : styleref.GetFontBaseline();
  const Font& base_font =
      scale && scale->scaled_font ? *scale->scaled_font : fontref;
  float paint_scale = scale ? scale->paint_scale : 1.0f;
  if (const SimpleFontData* font_data = base_font.PrimaryFont()) {
    if (paint_scale != 1.0f) {
      text_metrics =
          font_data->GetFontMetrics().GetFloatFontHeight(baseline_type);
      text_metrics.ascent *= paint_scale;
      text_metrics.descent *= paint_scale;
    } else if (is_svg_text) {
      text_metrics =
          font_data->GetFontMetrics().GetFloatFontHeight(baseline_type);
    } else {
      text_metrics = font_data->GetFontMetrics().GetFontHeight(baseline_type);
    }
  } else {
    text_metrics = FontHeight();
  }
  text_top = -text_metrics.ascent;
  text_height = text_metrics.LineHeight();

  FontHeight emphasis_marks_outsets = FontHeight::Empty();
  LayoutUnit line_height = styleref.ComputedLineHeightAsFixed(base_font);
  if (!styleref.LineHeight().IsFixed() && paint_scale != 1.0f) {
    line_height *= paint_scale;
    // Note that styleref.LineHeight() for <percentage> is not kPerecnt type,
    // so <percentage> line-height is not scaled.
  }
  FontHeight leading_space = CalculateLeadingSpace(line_height, text_metrics);
  if (emphasis_marks_outsets.IsEmpty()) {
    text_metrics.AddLeading(leading_space);
  } else {
    FontHeight emphasis_marks_metrics = text_metrics;
    emphasis_marks_metrics += emphasis_marks_outsets;
    text_metrics.AddLeading(leading_space);
    text_metrics.Unite(emphasis_marks_metrics);
    // TODO: Is this correct to include into text_metrics? How do we use
    // text_metrics after this point?
  }

  metrics.Unite(text_metrics);

  include_used_fonts = styleref.LineHeight().IsAuto();
}

void InlineBoxState::AdjustEdges(const ComputedStyle& style,
                                 const Font& font,
                                 FontBaseline baseline_type,
                                 bool should_apply_over,
                                 bool should_apply_under,
                                 FontHeight& metrics) {
  DCHECK(should_apply_over || should_apply_under);
  const SimpleFontData* font_data = font.PrimaryFont();
  if (!font_data) [[unlikely]] {
    return;
  }
  const FontMetrics& font_metrics = font_data->GetFontMetrics();
  const TextBoxEdge text_box_edge = style.GetTextBoxEdge();
  if (should_apply_over) {
    switch (text_box_edge.Over()) {
      case TextBoxEdge::Type::kAuto:
        // `text-box-edge: auto` copies the value from `line-fit-edge`, which
        // isn't implemented yet. Behaves the same as `text` when
        // `line-fit-edge` has the initial value.
      case TextBoxEdge::Type::kText:
        metrics.ascent = font_metrics.FixedAscent(baseline_type);
        break;
      case TextBoxEdge::Type::kCap:
        metrics.ascent = font_metrics.FixedCapHeight(baseline_type);
        break;
      case TextBoxEdge::Type::kEx:
        metrics.ascent = font_metrics.FixedXHeight(baseline_type);
        break;
      case TextBoxEdge::Type::kAlphabetic:
        NOTREACHED();
    }
  }

  if (should_apply_under) {
    switch (text_box_edge.Under()) {
      case TextBoxEdge::Type::kAuto:
        // `text-box-edge: auto` copies the value from `line-fit-edge`, which
        // isn't implemented yet. Behaves the same as `text` when
        // `line-fit-edge` has the initial value.
      case TextBoxEdge::Type::kText:
        metrics.descent = font_metrics.FixedDescent(baseline_type);
        break;
      case TextBoxEdge::Type::kAlphabetic:
        // `FixedAlphabetic()` returns a value in the ascent coordinates. Negate
        // it when applying to descent.
        metrics.descent = -font_metrics.FixedAlphabetic(baseline_type);
        break;
      case TextBoxEdge::Type::kCap:
      case TextBoxEdge::Type::kEx:
        NOTREACHED();
    }
  }
}

FontHeight InlineBoxState::ComputeEmphasisMarkOutsets(
    const ComputedStyle& style,
    const UsedFont& used_font) {
  if (style.GetTextEmphasisMark() == TextEmphasisMark::kNone) {
    return FontHeight::Empty();
  }

  LayoutUnit emphasis_mark_height = LayoutUnit(
      used_font.GetFont().EmphasisMarkHeight(style.TextEmphasisMarkString()) *
      used_font.ScalingFactor());
  DCHECK_GE(emphasis_mark_height, LayoutUnit());
  return style.GetTextEmphasisLineLogicalSide() == LineLogicalSide::kOver
             ? FontHeight(emphasis_mark_height, LayoutUnit())
             : FontHeight(LayoutUnit(), emphasis_mark_height);
}

void InlineBoxState::ResetTextMetrics() {
  metrics = text_metrics = FontHeight::Empty();
  text_top = text_height = LayoutUnit();
}

void InlineBoxState::EnsureTextMetrics(const ComputedStyle& styleref,
                                       const Font& fontref,
                                       FontBaseline ifc_baseline,
                                       const TextFitBlockScale* scale) {
  if (text_metrics.IsEmpty())
    ComputeTextMetrics(styleref, fontref, ifc_baseline, scale);
}

void InlineBoxState::AccumulateUsedFonts(const ShapeResultView* shape_result,
                                         float scale) {
  const auto baseline_type = style->GetFontBaseline();
  HeapHashSet<Member<const SimpleFontData>> used_fonts =
      shape_result->UsedFonts();
  ClearCollectionScope clear_scope(&used_fonts);
  for (const auto& used_font : used_fonts) {
    FontHeight used_metrics =
        used_font->GetFontMetrics().GetFontHeight(baseline_type);
    FontHeight leading_space = CalculateLeadingSpace(
        used_font->GetFontMetrics().FixedLineSpacing(), used_metrics);
    used_metrics.AddLeading(leading_space);
    used_metrics.ascent *= scale;
    used_metrics.descent *= scale;
    metrics.Unite(used_metrics);
  }
}

LayoutUnit InlineBoxState::TextTop(FontBaseline baseline_type) const {
  if (!text_metrics.IsEmpty())
    return text_top;
  if (const SimpleFontData* font_data = font->PrimaryFont())
    return -font_data->GetFontMetrics().FixedAscent(baseline_type);
  NOTREACHED();
}

void InlineLayoutStateStack::Trace(Visitor* visitor) const {
  visitor->Trace(stack_);
  visitor->Trace(box_data_list_);
  visitor->Trace(ruby_column_list_);
}

InlineBoxState* InlineLayoutStateStack::OnBeginPlaceItems(
    const InlineNode& node,
    const LineInfo& line_info,
    FontBaseline baseline_type,
    LineHeightMode line_height_mode,
    bool should_scale_line_height,
    LogicalLineItems* line_box) {
  const ComputedStyle& line_style = line_info.LineStyle();
  has_block_in_inline_ = false;
  is_svg_text_ = node.IsSvgText();
  if (stack_.empty()) {
    // For the first line, push a box state for the line itself.
    stack_.resize(1);
    InlineBoxState* box = &stack_.back();
    box->fragment_start = 0;
  } else {
    // For the following lines, clear states that are not shared across lines.
    for (wtf_size_t i = 0; i < stack_.size(); ++i) {
      InlineBoxState& box = stack_[i];
      box.fragment_start = line_box->size();
      if (box.needs_box_fragment) {
        DCHECK_NE(&box, stack_.data());
        TextFitBlockScale text_block_scale{line_info.TextFitScale(), nullptr};
        AddBoxFragmentPlaceholder(&box, text_block_scale, line_box,
                                  baseline_type,
                                  /*has_non_empty_inline_box_start=*/false);
      }
      // For `kLineClampDisplacedEllipsis`, we reset all text metrics. The root
      // inline box does need a strut, but `box.text_metrics` could be empty in
      // quirks mode cases, so we fix this below.
      if (line_height_mode == LineHeightMode::kNormal) {
        box.metrics = box.text_metrics;
      } else {
        box.ResetTextMetrics();
      }
      if (box.has_start_edge) {
        // Existing box states are wrapped before they were closed, and hence
        // they do not have start edges, unless 'box-decoration-break: clone'.
        box.has_start_edge =
            box.needs_box_fragment &&
            box.style->BoxDecorationBreak() == EBoxDecorationBreak::kClone;
      }
      DCHECK(box.pending_descendants.empty());
    }
  }

  DCHECK(box_data_list_.empty());

  // Initialize the box state for the line box.
  InlineBoxState& line_box_state = LineBoxState();
  if (line_box_state.style != &line_style ||
      line_height_mode == LineHeightMode::kLineClampDisplacedEllipsis ||
      (line_style.GetTextFit().Type() != TextFitType::kNone &&
       line_style.GetTextFit().Target() != TextFitTarget::kConsistent)) {
    line_box_state.ResetStyle(line_style, node.IsSvgText(),
                              *node.GetLayoutBox());

    // Use a "strut" (a zero-width inline box with the element's font and
    // line height properties) as the initial metrics for the line box.
    // https://drafts.csswg.org/css2/visudet.html#strut
    TextFitBlockScale text_scale{line_info.TextFitScale(), nullptr};
    line_box_state.text_fit_scale = text_scale.TotalScale(*line_box_state.font);
    if (line_height_mode != LineHeightMode::kQuirk) {
      line_box_state.ComputeTextMetrics(line_style, *line_box_state.font,
                                        baseline_type, &text_scale);
      // If ::first-line has a smaller computed line-height than its containing
      // block, recompute text metrics using the containing block's style
      // instead. This satisfies the CSS specification that a ::first-line
      // pseudo-element must behave like an inline-level element.
      // https://drafts.csswg.org/selectors-3/#first-line
      if (RuntimeEnabledFeatures::FirstLineTextMetricsEnabled() &&
          line_style.StyleType() == kPseudoIdFirstLine &&
          node.Style().ComputedLineHeight() > line_style.ComputedLineHeight()) {
        InlineBoxState first_line_box_state;
        first_line_box_state.ResetStyle(node.Style(), node.IsSvgText(),
                                        *node.GetLayoutBox());
        first_line_box_state.ComputeTextMetrics(
            node.Style(), *node.Style().GetFont(), baseline_type, &text_scale);
        line_box_state.text_metrics = first_line_box_state.text_metrics;
        line_box_state.metrics = first_line_box_state.metrics;
      }
    }
  }

  return &stack_.back();
}

InlineBoxState* InlineLayoutStateStack::OnOpenTag(
    const ConstraintSpace& space,
    const InlineItem& item,
    const InlineItemResult& item_result,
    FontBaseline baseline_type,
    const TextFitBlockScale& text_scale,
    LogicalLineItems* line_box) {
  InlineBoxState* box =
      OnOpenTag(space, item, item_result, baseline_type, *line_box);
  box->text_fit_scale = text_scale.TotalScale(*box->font);
  box->needs_box_fragment = item.ShouldCreateBoxFragment();
  if (box->needs_box_fragment) {
    AddBoxFragmentPlaceholder(box, text_scale, line_box, baseline_type,
                              !item.IsEmptyItem());
  }
  return box;
}

InlineBoxState* InlineLayoutStateStack::OnOpenTag(
    const ConstraintSpace& space,
    const InlineItem& item,
    const InlineItemResult& item_result,
    FontBaseline baseline_type,
    const LogicalLineItems& line_box) {
  DCHECK(item.Style());
  const ComputedStyle& style = *item.Style();
  stack_.resize(stack_.size() + 1);
  InlineBoxState* box = &stack_.back();
  box->fragment_start = line_box.size();
  box->ResetStyle(style, is_svg_text_, *item.GetLayoutObject());
  if (stack_.size() > 1) {
    box->text_fit_scale = stack_[stack_.size() - 2].text_fit_scale;
  }
  box->item = &item;
  box->has_start_edge = true;
  box->margins = item_result.margins;
  box->borders = item_result.borders;
  box->padding = item_result.padding;
  if (space.IsInsideRepeatableContent()) {
    // Avoid culled inlines when inside repeatable content (fixed-positioned
    // elements when printing and fragmented tables with headers and footers).
    // We cannot represent them correctly as culled.
    if (auto* layout_inline = DynamicTo<LayoutInline>(item.GetLayoutObject()))
      layout_inline->SetShouldCreateBoxFragment();
  }
  return box;
}

InlineBoxState* InlineLayoutStateStack::OnCloseTag(const ConstraintSpace& space,
                                                   LogicalLineItems* line_box,
                                                   InlineBoxState* box,
                                                   FontBaseline baseline_type) {
  DCHECK_EQ(box, &stack_.back());
  box->has_end_edge = true;
  EndBoxState(space, stack_.size() - 1, line_box, baseline_type);
  // TODO(kojii): When the algorithm restarts from a break token, the stack may
  // underflow. We need either synthesize a missing box state, or push all
  // parents on initialize.
  stack_.pop_back();
  return &stack_.back();
}

void InlineLayoutStateStack::OnEndPlaceItems(const ConstraintSpace& space,
                                             LogicalLineItems* line_box,
                                             FontBaseline baseline_type) {
  wtf_size_t i = stack_.size();
  while (i > 0) {
    --i;
    InlineBoxState& box = stack_[i];
    if (!box.has_end_edge && box.needs_box_fragment &&
        box.style->BoxDecorationBreak() == EBoxDecorationBreak::kClone) {
      box.has_end_edge = true;
    }
    EndBoxState(space, i, line_box, baseline_type);
  }

  // Up to this point, the offset of inline boxes are stored in placeholder so
  // that |ApplyBaselineShift()| can compute offset for both children and boxes.
  // Copy the final offset to |box_data_list_|.
  for (BoxData& box_data : box_data_list_) {
    const LogicalLineItem& placeholder = (*line_box)[box_data.fragment_start];
    DCHECK(placeholder.IsPlaceholder());
    box_data.rect.offset = placeholder.rect.offset;
  }
}

void InlineLayoutStateStack::EndBoxState(const ConstraintSpace& space,
                                         wtf_size_t stack_index,
                                         LogicalLineItems* line_box,
                                         FontBaseline baseline_type) {
  const InlineBoxState* box = &stack_[stack_index];
  if (box->needs_box_fragment)
    AddBoxData(space, box, line_box);

  PositionPending position_pending =
      ApplyBaselineShift(stack_index, line_box, baseline_type);

  // We are done here if there is no parent box.
  if (stack_index == 0) {
    return;
  }
  InlineBoxState& parent_box = stack_[stack_index - 1];

  // Unite the metrics to the parent box.
  if (position_pending == kPositionNotPending)
    parent_box.metrics.Unite(box->metrics);
}

void InlineLayoutStateStack::OnBlockInInline(const FontHeight& metrics,
                                             LogicalLineItems* line_box) {
  DCHECK(!has_block_in_inline_);
  has_block_in_inline_ = true;

  for (InlineBoxState& box : stack_) {
    box.metrics = metrics;
  }

  // Update the metrics in placeholders.
  const LayoutUnit line_height = metrics.LineHeight();
  for (LogicalLineItem& item : *line_box) {
    DCHECK(item.IsPlaceholder());
    item.rect.offset.block_offset = LayoutUnit();
    item.rect.size.block_size = line_height;
  }
}

// Crete a placeholder for a box fragment.
// We keep a flat list of fragments because it is more suitable for operations
// such as ApplyBaselineShift. Later, CreateBoxFragments() creates box fragments
// from placeholders.
void InlineLayoutStateStack::AddBoxFragmentPlaceholder(
    InlineBoxState* box,
    const TextFitBlockScale& text_scale,
    LogicalLineItems* line_box,
    FontBaseline baseline_type,
    bool has_non_empty_inline_box_start) {
  DCHECK(box != stack_.data() &&
         box->item->Type() != InlineItem::kAtomicInline);
  box->has_box_placeholder = true;

  LayoutUnit block_offset;
  LayoutUnit block_size;
  if (!is_empty_line_) {
    // The inline box should have the height of the font metrics without the
    // line-height property. Compute from style because |box->metrics| includes
    // the line-height property.
    FontHeight metrics;
    const Font* font =
        text_scale.scaled_font ? text_scale.scaled_font : box->font.Get();
    if (const auto* font_data = font->PrimaryFont()) {
      const float scale = text_scale.paint_scale;
      if (is_svg_text_ || scale != 1.0f) [[unlikely]] {
        metrics = font_data->GetFontMetrics().GetFloatFontHeight(baseline_type);
      } else {
        metrics = font_data->GetFontMetrics().GetFontHeight(baseline_type);
      }
      if (!is_svg_text_ &&
          RuntimeEnabledFeatures::TextBoxTrimOnInlineBoxEnabled()) {
        const ComputedStyle& style = *box->style;
        const bool should_apply_start = style.ShouldTextBoxTrimStart();
        const bool should_apply_end = style.ShouldTextBoxTrimEnd();
        if (should_apply_start || should_apply_end) [[unlikely]] {
          bool should_apply_over = should_apply_start;
          bool should_apply_under = should_apply_end;
          if (style.IsFlippedLinesWritingMode()) [[unlikely]] {
            should_apply_over = should_apply_end;
            should_apply_under = should_apply_start;
          }
          InlineBoxState::AdjustEdges(style, *font, baseline_type,
                                      should_apply_over, should_apply_under,
                                      metrics);
        }
      }
      if (scale != 1.0f) [[unlikely]] {
        metrics.ascent *= scale;
        metrics.descent *= scale;
      }
    }

    // Extend the block direction of the box by borders and paddings. Inline
    // direction is already included into positions in LineBreaker.
    block_offset =
        -metrics.ascent - (box->borders.line_over + box->padding.line_over);
    block_size = metrics.LineHeight() + box->borders.BlockSum() +
                 box->padding.BlockSum();
  }
  LogicalLineItem placeholder(block_offset, block_size);
  placeholder.has_non_empty_inline_box_start = has_non_empty_inline_box_start;
  CHECK(placeholder.IsPlaceholder());
  line_box->AddChild(std::move(placeholder));
}

// Add a |BoxData|, for each close-tag that needs a box fragment.
void InlineLayoutStateStack::AddBoxData(const ConstraintSpace& space,
                                        const InlineBoxState* box,
                                        LogicalLineItems* line_box) {
  DCHECK(box->needs_box_fragment);
  DCHECK(box->style);
  const ComputedStyle& style = *box->style;
  LogicalLineItem& placeholder = (*line_box)[box->fragment_start];
  DCHECK(placeholder.IsPlaceholder());
  const wtf_size_t fragment_end = line_box->size();
  DCHECK(box->item);
  BoxData& box_data = box_data_list_.emplace_back(
      box->fragment_start, fragment_end, box->item, placeholder.Size());
  box_data.borders = box->borders;
  box_data.padding = box->padding;
  box_data.relative_insets = ComputeRelativeInsets(
      style, space.GetWritingDirection(), space.AvailableSize());
  box_data.margin_line_over = box->margins.line_over;
  box_data.margin_line_under = box->margins.line_under;
  if (box->has_start_edge) {
    box_data.has_line_left_edge = true;
    box_data.margin_line_left = box->margins.inline_start;
    box_data.margin_border_padding_line_left = box->margins.inline_start +
                                               box->borders.inline_start +
                                               box->padding.inline_start;
  } else {
    box_data.borders.inline_start = LayoutUnit();
    box_data.padding.inline_start = LayoutUnit();
  }
  if (box->has_end_edge) {
    box_data.has_line_right_edge = true;
    box_data.margin_line_right = box->margins.inline_end;
    box_data.margin_border_padding_line_right = box->margins.inline_end +
                                                box->borders.inline_end +
                                                box->padding.inline_end;
  } else {
    box_data.borders.inline_end = LayoutUnit();
    box_data.padding.inline_end = LayoutUnit();
  }
  if (IsRtl(style.Direction())) {
    std::swap(box_data.has_line_left_edge, box_data.has_line_right_edge);
    std::swap(box_data.margin_line_left, box_data.margin_line_right);
    std::swap(box_data.margin_border_padding_line_left,
              box_data.margin_border_padding_line_right);
  }

  for (const auto& logical_column : ruby_column_list_) {
    // Skip a LogicalRubyColumn for which PlaceRubyAnnotation() is not done yet.
    if (!logical_column->annotation_items) {
      continue;
    }
    if (box->fragment_start <= logical_column->start_index &&
        logical_column->EndIndex() <= fragment_end) {
      if (RuntimeEnabledFeatures::
              RubyAnnotationPropagationByAncestryEnabled()) {
        const LayoutObject* annotation_object =
            FindAnnotationLayoutObject(*logical_column);
        if (!annotation_object ||
            !annotation_object->IsDescendantOf(box->item->GetLayoutObject())) {
          continue;
        }
      }
      if (!box_data.ruby_column_list) {
        box_data.ruby_column_list =
            MakeGarbageCollected<GCedHeapVector<Member<LogicalRubyColumn>>>();
      }
      box_data.ruby_column_list->push_back(logical_column);
    }
  }

  DCHECK((*line_box)[box->fragment_start].IsPlaceholder());
  DCHECK_GT(fragment_end, box->fragment_start);
  if (fragment_end > box->fragment_start + 1 ||
      (RuntimeEnabledFeatures::RubyAnnotationPropagationByAncestryEnabled() &&
       box_data.ruby_column_list)) {
    return;
  }

  // Do not defer creating a box fragment if this is an empty inline box.
  // An empty box fragment is still flat that we do not have to defer.
  // Also, placeholders cannot be reordred if empty.
  placeholder.rect.offset.inline_offset += box_data.margin_line_left;
  placeholder.rect.offset += ComputeRelativeOffsetForInline(
      box_data.relative_insets, space.GetWritingDirection());
  LayoutUnit advance = box_data.margin_border_padding_line_left +
                       box_data.margin_border_padding_line_right;
  box_data.rect.size.inline_size =
      advance - box_data.margin_line_left - box_data.margin_line_right;
  // Since this is a placeholder, treat the `line_box_line_height` used for OOF
  // static position calculation as 0.
  placeholder.layout_result = box_data.CreateBoxFragment(
      space, line_box, /*line_box_line_height=*/LayoutUnit());
  placeholder.margins = box_data.Margins();
  placeholder.inline_size = advance;
  DCHECK(!placeholder.children_count);
  box_data_list_.pop_back();
}

std::optional<std::pair<LayoutUnit, LayoutUnit>>
InlineLayoutStateStack::AnnotationBoxBlockAxisMargins() const {
  if (!HasBoxFragments() || box_data_list_[0].fragment_start != 0) {
    return std::nullopt;
  }
  const BoxData& data = box_data_list_[0];
  if (data.padding.BlockSum() == LayoutUnit() &&
      data.borders.BlockSum() == LayoutUnit() &&
      data.margin_line_over == LayoutUnit() &&
      data.margin_line_under == LayoutUnit()) {
    return std::nullopt;
  }
  return std::make_pair(data.margin_line_over, data.margin_line_under);
}

void InlineLayoutStateStack::ChildInserted(wtf_size_t index) {
  for (InlineBoxState& state : stack_) {
    if (state.fragment_start >= index)
      ++state.fragment_start;
    DCHECK(state.pending_descendants.empty());
  }
  for (BoxData& box_data : box_data_list_) {
    if (box_data.fragment_start >= index)
      ++box_data.fragment_start;
    if (box_data.fragment_end >= index)
      ++box_data.fragment_end;
  }
}

void InlineLayoutStateStack::PrepareForReorder(LogicalLineItems* line_box) {
  // There's nothing to do if no boxes.
  if (box_data_list_.empty())
    return;

  // Set indexes of BoxData to the children of the line box.
  wtf_size_t box_data_index = 0;
  for (const BoxData& box_data : box_data_list_) {
    box_data_index++;
    DCHECK((*line_box)[box_data.fragment_start].IsPlaceholder());
    for (wtf_size_t i = box_data.fragment_start; i < box_data.fragment_end;
         ++i) {
      LogicalLineItem& child = (*line_box)[i];
      wtf_size_t child_box_data_index = child.box_data_index;
      if (!child_box_data_index) {
        child.box_data_index = box_data_index;
        continue;
      }

      // This |box_data| has child boxes. Set up |parent_box_data_index| to
      // represent the box nesting structure.
      while (child_box_data_index != box_data_index) {
        BoxData* child_box_data = &box_data_list_[child_box_data_index - 1];
        child_box_data_index = child_box_data->parent_box_data_index;
        if (!child_box_data_index) {
          child_box_data->parent_box_data_index = box_data_index;
          break;
        }
      }
    }
  }
}

void InlineLayoutStateStack::UpdateAfterReorder(LogicalLineItems* line_box) {
  // There's nothing to do if no boxes.
  if (box_data_list_.empty())
    return;

  // Compute start/end of boxes from the children of the line box.
  // Clear start/end first.
  for (BoxData& box_data : box_data_list_)
    box_data.fragment_start = box_data.fragment_end = 0;

  // Scan children and update start/end from their box_data_index.
  HeapVector<BoxData> fragmented_boxes;
  for (wtf_size_t index = 0; index < line_box->size();) {
    index = UpdateBoxDataFragmentRange(line_box, index, &fragmented_boxes);
  }

  // If any inline fragmentation occurred due to BiDi reorder, append them and
  // adjust box edges.
  if (!fragmented_boxes.empty()) [[unlikely]] {
    UpdateFragmentedBoxDataEdges(&fragmented_boxes);
  }

#if DCHECK_IS_ON()
  // Check all BoxData have ranges.
  for (const BoxData& box_data : box_data_list_) {
    DCHECK_NE(box_data.fragment_end, 0u);
    DCHECK_GT(box_data.fragment_end, box_data.fragment_start);
  }
  // Check all |box_data_index| were migrated to BoxData.
  for (const LogicalLineItem& child : *line_box) {
    DCHECK_EQ(child.box_data_index, 0u);
  }
#endif
}

wtf_size_t InlineLayoutStateStack::UpdateBoxDataFragmentRange(
    LogicalLineItems* line_box,
    wtf_size_t index,
    HeapVector<BoxData>* fragmented_boxes) {
  // Find the first line box item that should create a box fragment.
  for (; index < line_box->size(); index++) {
    LogicalLineItem* start = &(*line_box)[index];
    const wtf_size_t box_data_index = start->box_data_index;
    if (!box_data_index)
      continue;
    // |box_data_list_[box_data_index - 1]| is the box for |start| child.
    // Avoid keeping a pointer to the |BoxData| because it maybe invalidated as
    // we add to |box_data_list_|.

    // As |box_data_index| is converted to start/end of BoxData, update
    // |box_data_index| to the parent box, or to 0 if no parent boxes.
    // This allows including this box to the nested parent box.
    start->box_data_index =
        box_data_list_[box_data_index - 1].parent_box_data_index;

    // Find the end line box item.
    const wtf_size_t start_index = index;
    for (++index; index < line_box->size(); ++index) {
      LogicalLineItem* end = &(*line_box)[index];

      // If we found another box that maybe included in this box, update it
      // first. Updating will change |end->box_data_index| so that we can
      // determine if it should be included into this box or not.
      // It also changes other BoxData, but not the one we're dealing with here
      // because the update is limited only when its |box_data_index| is lower.
      while (end->box_data_index && end->box_data_index < box_data_index) {
        UpdateBoxDataFragmentRange(line_box, index, fragmented_boxes);
      }

      if (box_data_index != end->box_data_index)
        break;
      end->box_data_index =
          box_data_list_[box_data_index - 1].parent_box_data_index;
    }

    // If this is the first range for this BoxData, set it.
    if (!box_data_list_[box_data_index - 1].fragment_end) {
      box_data_list_[box_data_index - 1].SetFragmentRange(start_index, index);
    } else {
      // This box is fragmented by BiDi reordering. Add a new BoxData for the
      // fragmented range.
      BoxData& fragmented_box = fragmented_boxes->emplace_back(
          box_data_list_[box_data_index - 1], start_index, index);
      fragmented_box.fragmented_box_data_index = box_data_index;
    }
    // If this box has parent boxes, we need to process it again.
    if (box_data_list_[box_data_index - 1].parent_box_data_index)
      return start_index;
    return index;
  }
  return index;
}

void InlineLayoutStateStack::UpdateFragmentedBoxDataEdges(
    HeapVector<BoxData>* fragmented_boxes) {
  DCHECK(!fragmented_boxes->empty());
  // Append in the descending order of |fragmented_box_data_index| because the
  // indices will change as boxes are inserted into |box_data_list_|.
  std::sort(fragmented_boxes->begin(), fragmented_boxes->end(),
            [](const BoxData& a, const BoxData& b) {
              if (a.fragmented_box_data_index != b.fragmented_box_data_index) {
                return a.fragmented_box_data_index <
                       b.fragmented_box_data_index;
              }
              DCHECK_NE(a.fragment_start, b.fragment_start);
              return a.fragment_start < b.fragment_start;
            });
  for (BoxData& fragmented_box : std::views::reverse(*fragmented_boxes)) {
    // Insert the fragmented box to right after the box it was fragmented from.
    // The order in the |box_data_list_| is critical when propagating child
    // fragment data such as OOF to ancestors.
    const wtf_size_t insert_at = fragmented_box.fragmented_box_data_index;
    DCHECK_GT(insert_at, 0u);
    fragmented_box.fragmented_box_data_index = 0;
    box_data_list_.insert(insert_at, fragmented_box);

    // Adjust box data indices by the insertion.
    for (BoxData& box_data : box_data_list_) {
      if (box_data.fragmented_box_data_index >= insert_at)
        ++box_data.fragmented_box_data_index;
    }

    // Set the index of the last fragment to the original box. This is needed to
    // update fragment edges.
    const wtf_size_t fragmented_from = insert_at - 1;
    if (!box_data_list_[fragmented_from].fragmented_box_data_index)
      box_data_list_[fragmented_from].fragmented_box_data_index = insert_at;
  }

  // Move the line-right edge to the last fragment.
  for (BoxData& box_data : box_data_list_) {
    if (box_data.fragmented_box_data_index)
      box_data.UpdateFragmentEdges(box_data_list_);
  }
}

void InlineLayoutStateStack::BoxData::UpdateFragmentEdges(
    HeapVector<BoxData, 4>& list) {
  DCHECK(fragmented_box_data_index);

  // If this box has the right edge, move it to the last fragment.
  if (has_line_right_edge) {
    BoxData& last = list[fragmented_box_data_index];
    last.has_line_right_edge = true;
    last.margin_line_right = margin_line_right;
    last.margin_border_padding_line_right = margin_border_padding_line_right;
    last.padding.inline_end = padding.inline_end;

    has_line_right_edge = false;
    margin_line_right = margin_border_padding_line_right = padding.inline_end =
        LayoutUnit();
  }
}

LayoutUnit InlineLayoutStateStack::ComputeInlinePositions(
    LogicalLineItems* line_box,
    LayoutUnit position,
    bool ignore_box_margin_border_padding) {
  // At this point, children are in the visual order, and they have their
  // origins at (0, 0). Accumulate inline offset from left to right.
  for (LogicalLineItem& child : *line_box) {
    child.margin_line_left = child.rect.offset.inline_offset;
    child.rect.offset.inline_offset += position;
    // Box margins/boders/paddings will be processed later.
    // TODO(kojii): we could optimize this if the reordering did not occur.
    if (!child.HasFragment() && !child.IsRubyLinePlaceholder()) {
      continue;
    }
    position += child.inline_size;
  }

  if (box_data_list_.empty())
    return position;

  if (!ignore_box_margin_border_padding) {
    // Adjust child offsets for margin/border/padding of inline boxes.
    for (BoxData& box_data : box_data_list_) {
      wtf_size_t start = box_data.fragment_start;
      wtf_size_t end = box_data.fragment_end;
      DCHECK_GT(end, start);

      if (box_data.margin_border_padding_line_left) {
        line_box->MoveInInlineDirection(
            box_data.margin_border_padding_line_left, start, line_box->size());
        position += box_data.margin_border_padding_line_left;
      }

      if (box_data.margin_border_padding_line_right) {
        line_box->MoveInInlineDirection(
            box_data.margin_border_padding_line_right, end, line_box->size());
        position += box_data.margin_border_padding_line_right;
      }
    }
  }

  // Compute positions and sizes of inline boxes.
  //
  // Accumulate margin/border/padding of boxes for each child, to place nested
  // parent boxes relative to the leaf (text or atomic inline) child.
  struct LinePadding {
    LayoutUnit line_left;
    LayoutUnit line_right;
  };
  Vector<LinePadding, 32> accumulated_padding(line_box->size());
  for (BoxData& box_data : box_data_list_) {
    // Compute line-left and line-right edge of this box by accomodating
    // border/padding of this box and margin/border/padding of descendants
    // boxes, while accumulating its margin/border/padding.
    wtf_size_t start = box_data.fragment_start;
    LogicalLineItem& start_child = (*line_box)[start];
    LayoutUnit line_left_offset =
        start_child.rect.offset.inline_offset - start_child.margin_line_left;
    LinePadding& start_padding = accumulated_padding[start];

    DCHECK_GT(box_data.fragment_end, start);
    wtf_size_t last = box_data.fragment_end - 1;
    LogicalLineItem& last_child = (*line_box)[last];
    LayoutUnit line_right_offset = last_child.rect.offset.inline_offset -
                                   last_child.margin_line_left +
                                   last_child.inline_size;
    LinePadding& last_padding = accumulated_padding[last];

    if (!ignore_box_margin_border_padding) {
      start_padding.line_left += box_data.margin_border_padding_line_left;
      last_padding.line_right += box_data.margin_border_padding_line_right;
      line_left_offset += box_data.margin_line_left;
      line_right_offset -= box_data.margin_line_right;
    }

    line_left_offset -= start_padding.line_left;
    line_right_offset += last_padding.line_right;

    box_data.rect.offset.inline_offset = line_left_offset;
    box_data.rect.size.inline_size = line_right_offset - line_left_offset;
  }

  return position;
}

void InlineLayoutStateStack::MoveBoxDataInBlockDirection(LayoutUnit diff) {
  for (BoxData& box_data : box_data_list_) {
    box_data.rect.offset.block_offset += diff;
  }
}

void InlineLayoutStateStack::MoveBoxDataInInlineDirection(LayoutUnit diff) {
  for (BoxData& box_data : box_data_list_) {
    box_data.rect.offset.inline_offset += diff;
  }
}

void InlineLayoutStateStack::ApplyRelativePositioning(
    const ConstraintSpace& space,
    LogicalLineItems* line_box,
    const LogicalOffset* parent_offset) {
  if (box_data_list_.empty() && ruby_column_list_.empty() && !parent_offset) {
    return;
  }

  // The final position of any inline boxes, (<span>, etc) are stored on
  // |BoxData::rect|. As we don't have a mapping from |LogicalLineItem| to
  // |BoxData| we store the accumulated relative offsets, and then apply the
  // final adjustment at the end of this function.
  Vector<LogicalOffset, 32> accumulated_offsets(line_box->size());

  if (parent_offset) {
    for (wtf_size_t index = 0; index < line_box->size(); ++index) {
      (*line_box)[index].rect.offset += *parent_offset;
      accumulated_offsets[index] = *parent_offset;
    }
  }

  for (BoxData& box_data : box_data_list_) {
    wtf_size_t start = box_data.fragment_start;
    wtf_size_t end = box_data.fragment_end;
    const LogicalOffset relative_offset = ComputeRelativeOffsetForInline(
        box_data.relative_insets, space.GetWritingDirection());

    // Move all children for this box.
    for (wtf_size_t index = start; index < end; ++index) {
      auto& child = (*line_box)[index];
      child.rect.offset += relative_offset;
      accumulated_offsets[index] += relative_offset;
    }
  }

  // Apply the final accumulated relative position offset for each box.
  for (BoxData& box_data : box_data_list_)
    box_data.rect.offset += accumulated_offsets[box_data.fragment_start];

  for (auto& logical_column : ruby_column_list_) {
    logical_column->state_stack.ApplyRelativePositioning(
        space, logical_column->annotation_items,
        &accumulated_offsets[logical_column->start_index]);
  }
}

void InlineLayoutStateStack::CreateBoxFragments(const ConstraintSpace& space,
                                                LogicalLineItems* line_box,
                                                LayoutUnit line_box_line_height,
                                                bool is_opaque) {
  for (auto& logical_column : ruby_column_list_) {
    logical_column->state_stack.CreateBoxFragments(
        space, logical_column->annotation_items, line_box_line_height,
        /* is_opaque */ false);
  }

  if (!HasBoxFragments()) {
    return;
  }

  for (BoxData& box_data : box_data_list_) {
    wtf_size_t start = box_data.fragment_start;
    wtf_size_t end = box_data.fragment_end;
    DCHECK_GT(end, start);
    LogicalLineItem* child = &(*line_box)[start];
    DCHECK(box_data.item->ShouldCreateBoxFragment());
    const LayoutResult* box_fragment = box_data.CreateBoxFragment(
        space, line_box, line_box_line_height, is_opaque);
    const PhysicalBoxStrut margins =
        is_opaque ? PhysicalBoxStrut() : box_data.Margins();
    if (child->IsPlaceholder()) {
      child->layout_result = std::move(box_fragment);
      child->rect = box_data.rect;
      child->margins = margins;
      child->children_count = end - start;
      continue;
    }

    // |AddBoxFragmentPlaceholder| adds a placeholder at |fragment_start|, but
    // bidi reordering may move it. Insert in such case.
    line_box->InsertChild(start, std::move(box_fragment), box_data.rect,
                          margins, end - start + 1);
    ChildInserted(start + 1);
  }

  box_data_list_.clear();
}

const LayoutResult* InlineLayoutStateStack::BoxData::CreateBoxFragment(
    const ConstraintSpace& space,
    LogicalLineItems* line_box,
    LayoutUnit line_box_line_height,
    bool is_opaque) {
  DCHECK(item);
  DCHECK(item->Style());
  const ComputedStyle& style = *item->Style();

  FragmentGeometry fragment_geometry;
  fragment_geometry.border_box_size = {
      rect.size.inline_size.ClampNegativeToZero(), rect.size.block_size};
  fragment_geometry.border =
      BoxStrut(borders, IsFlippedLinesWritingMode(style.GetWritingMode()));
  fragment_geometry.padding =
      BoxStrut(padding, IsFlippedLinesWritingMode(style.GetWritingMode()));

  // Because children are already in the visual order, use LTR for the
  // fragment builder so that it should not transform the coordinates for RTL.
  BoxFragmentBuilder box(item->GetLayoutObject(), &style, space,
                         {style.GetWritingMode(), TextDirection::kLtr});
  box.SetInitialFragmentGeometry(fragment_geometry);
  box.SetBoxType(PhysicalFragment::kInlineBox);
  box.SetStyleVariant(item->GetStyleVariant());

  if (is_opaque) [[unlikely]] {
    box.SetIsOpaque();
    box.SetSidesToInclude(LineLogicalBoxSides(false, false, false, false));
  } else {
    // Inline boxes have block start/end borders, even when its containing block
    // was fragmented. Fragmenting a line box in block direction is not
    // supported today.
    box.SetSidesToInclude(LineLogicalBoxSides(true, has_line_right_edge, true,
                                              has_line_left_edge));
  }

  // A non-atomic inline box fragment belongs on a line, and a line is always
  // monolithic (cannot block-fragment inside it). However, there may be blocks
  // inside such inline fragments, and those may be block-fragmentable.
  box.SetIsMonolithic(!space.HasBlockFragmentation());

  auto handle_box_child = [&](LogicalLineItem& child) {
    if (child.out_of_flow_positioned_box) {
      DCHECK(item->GetLayoutObject()->IsLayoutInline());
      BlockNode oof_box(To<LayoutBox>(child.out_of_flow_positioned_box.Get()));

      // child.offset is the static position wrt. the linebox. As we are adding
      // this as a child of an inline level fragment, we adjust the static
      // position to be relative to this fragment.
      LogicalOffset static_offset = child.rect.offset - rect.offset;

      box.AddOutOfFlowInlineChildCandidate(oof_box, static_offset,
                                           child.container_writing_direction,
                                           line_box_line_height);
      child.out_of_flow_positioned_box = nullptr;
      return;
    }

    // Propagate any OOF-positioned descendants from any atomic-inlines, etc.
    if (child.layout_result) {
      const WritingDirectionMode writing_direction =
          space.GetWritingDirection();
      const PhysicalBoxStrut& child_relative_insets =
          To<PhysicalBoxFragment>(*child.GetPhysicalFragment())
              .UsedPositionInsets();
      box.PropagateFromLayoutResultAndFragment(
          *child.layout_result,
          child.rect.offset - rect.offset -
              ComputeRelativeOffsetForInline(child_relative_insets,
                                             writing_direction),
          ComputeRelativeOffsetForOOFInInline(child_relative_insets,
                                              writing_direction));
    }
  };

  for (wtf_size_t i = fragment_start; i < fragment_end; ++i) {
    LogicalLineItem& child = (*line_box)[i];

    // If |child| has a fragment created by previous |CreateBoxFragment|, skip
    // children that were already added to |child|.
    if (child.children_count) {
      i += child.children_count - 1;
    }

    handle_box_child(child);

    // |FragmentItems| has a flat list of all descendants, except
    // OOF-positioned descendants. We still create a |PhysicalBoxFragment|,
    // but don't add children to it and keep them in the flat list.
  }
  if (ruby_column_list) {
    if (RuntimeEnabledFeatures::RubyAnnotationPropagationByAncestryEnabled()) {
      auto propagate_ruby_column =
          [&](auto& self, LogicalRubyColumn& logical_column) -> void {
        if (!logical_column.annotation_items) {
          return;
        }
        auto& annotation_items = *logical_column.annotation_items;
        if (annotation_items.WasPropagated()) {
          return;
        }
        for (wtf_size_t i = 0; i < annotation_items.size(); ++i) {
          LogicalLineItem& child = annotation_items[i];
          if (child.children_count) {
            i += child.children_count - 1;
          }
          handle_box_child(child);
        }
        annotation_items.SetPropagated();
        for (auto& sub_column : logical_column.RubyColumnList()) {
          self(self, *sub_column);
        }
      };
      for (auto& logical_column : *ruby_column_list) {
        propagate_ruby_column(propagate_ruby_column, *logical_column);
      }
    } else {
      for (auto& logical_column : *ruby_column_list) {
        auto& annotation_items = *logical_column->annotation_items;
        if (annotation_items.WasPropagated()) {
          continue;
        }
        for (wtf_size_t i = 0; i < annotation_items.size(); ++i) {
          LogicalLineItem& child = annotation_items[i];
          if (child.children_count) {
            i += child.children_count - 1;
          }
          handle_box_child(child);
        }
        annotation_items.SetPropagated();
      }
    }
    ruby_column_list.Clear();
  }

  // Inline boxes that produce DisplayItemClient should do full paint
  // invalidations.
  item->GetLayoutObject()->SetShouldDoFullPaintInvalidation();

  box.MoveOutOfFlowDescendantCandidatesToDescendants();
  const LayoutResult* result = box.ToInlineBoxFragment();
  if (style.GetPosition() == EPosition::kRelative) {
    To<PhysicalBoxFragment>(result->GetPhysicalFragment())
        .GetMutableForPositioned()
        .SetUsedPositionInsets(relative_insets);
  }
  return result;
}

void InlineLayoutStateStack::BoxData::Trace(Visitor* visitor) const {
  visitor->Trace(ruby_column_list);
  visitor->Trace(item);
}

InlineLayoutStateStack::PositionPending
InlineLayoutStateStack::ApplyBaselineShift(wtf_size_t stack_index,
                                           LogicalLineItems* line_box,
                                           FontBaseline baseline_type) {
  InlineBoxState* box = &stack_[stack_index];

  // The `vertical-align` property should not apply to the line wrapper for
  // block-in-inline.
  if (has_block_in_inline_) [[unlikely]] {
    DCHECK(box->pending_descendants.empty());
    return kPositionNotPending;
  }

  // Some 'vertical-align' values require the size of their parents. Align all
  // such descendant boxes that require the size of this box; they are queued in
  // |pending_descendants|.
  LayoutUnit baseline_shift;
  if (!box->pending_descendants.empty()) {
    bool has_top_or_bottom = false;
    for (PendingPositions& child : box->pending_descendants) {
      // In quirks mode, metrics is empty if no content.
      if (child.metrics.IsEmpty())
        child.metrics = FontHeight();
      switch (child.vertical_align) {
        case EVerticalAlign::kTextTop:
          baseline_shift = child.metrics.ascent + box->TextTop(baseline_type);
          break;
        case EVerticalAlign::kTextBottom:
          if (const SimpleFontData* font_data = box->font->PrimaryFont()) {
            LayoutUnit text_bottom =
                font_data->GetFontMetrics().FixedDescent(baseline_type);
            baseline_shift = text_bottom - child.metrics.descent;
          }
          break;
        case EVerticalAlign::kTop:
        case EVerticalAlign::kBottom:
          has_top_or_bottom = true;
          continue;
        default:
          NOTREACHED();
      }
      child.metrics.Move(baseline_shift);
      box->metrics.Unite(child.metrics);
      line_box->MoveInBlockDirection(baseline_shift, child.fragment_start,
                                     child.fragment_end);
    }
    // `top` and `bottom` need to be applied after all other values are applied,
    // because they align to the maximum metrics, but the maximum metrics may
    // depend on other pending descendants for this box.
    if (has_top_or_bottom) {
      FontHeight max = MetricsForTopAndBottomAlign(*box, *line_box);
      for (PendingPositions& child : box->pending_descendants) {
        switch (child.vertical_align) {
          case EVerticalAlign::kTop:
            baseline_shift = child.metrics.ascent - max.ascent;
            break;
          case EVerticalAlign::kBottom:
            baseline_shift = max.descent - child.metrics.descent;
            break;
          case EVerticalAlign::kTextTop:
          case EVerticalAlign::kTextBottom:
            continue;
          default:
            NOTREACHED();
        }
        child.metrics.Move(baseline_shift);
        box->metrics.Unite(child.metrics);
        line_box->MoveInBlockDirection(baseline_shift, child.fragment_start,
                                       child.fragment_end);
      }
    }
    box->pending_descendants.clear();
  }

  const ComputedStyle& style = *box->style;
  EVerticalAlign vertical_align = style.VerticalAlign();
  if (!is_svg_text_ && vertical_align == EVerticalAlign::kBaseline)
    return kPositionNotPending;

  if (box->item && IsA<LayoutTextCombine>(box->item->GetLayoutObject()))
      [[unlikely]] {
    // Text content in text-combine-upright:all is layout in horizontally, so
    // we don't need to move text combine box.
    // See "text-combine-shrink-to-fit.html".
    return kPositionNotPending;
  }

  // Check if there are any fragments to move.
  wtf_size_t fragment_end = line_box->size();
  if (box->fragment_start == fragment_end)
    return kPositionNotPending;

  // SVG <text> supports not |vertical-align| but |baseline-shift|.
  // https://drafts.csswg.org/css-inline/#propdef-vertical-align says
  // |vertical-align| is a shorthand property of |baseline-shift| and
  // |alignment-baseline|. However major browsers have never supported
  // |vertical-align| in SVG <text>. Also, the shift amount computation
  // for |baseline-shift| is not same as one for |vertical-align|.
  // For now we follow the legacy behavior. If we'd like to follow the
  // standard, first we should add a UseCounter for non-zero
  // |baseline-shift|.
  if (is_svg_text_) {
    switch (style.BaselineShiftType()) {
      case EBaselineShiftType::kLength: {
        const Length& length = style.BaselineShift();
        // ValueForLength() should be called with unscaled values.
        const float computed_font_size =
            box->font->GetFontDescription().ComputedPixelSize() /
            box->scaling_factor;
        baseline_shift =
            LayoutUnit(-ValueForLength(length, style, computed_font_size) *
                       box->scaling_factor);
        break;
      }
      case EBaselineShiftType::kSub:
        if (const auto* font_data = box->font->PrimaryFont()) {
          baseline_shift =
              LayoutUnit(font_data->GetFontMetrics().FloatHeight() / 2);
        }
        break;
      case EBaselineShiftType::kSuper:
        if (const auto* font_data = box->font->PrimaryFont()) {
          baseline_shift =
              LayoutUnit(-font_data->GetFontMetrics().FloatHeight() / 2);
        }
        break;
    }
    baseline_shift += ComputeAlignmentBaselineShift(stack_index);
    if (!box->metrics.IsEmpty())
      box->metrics.Move(baseline_shift);
    line_box->MoveInBlockDirection(baseline_shift, box->fragment_start,
                                   fragment_end);
    return kPositionNotPending;
  }

  // 'vertical-align' aligns boxes relative to themselves, to their parent
  // boxes, or to the line box, depends on the value.
  // If this box doesn't have a parent; i.e., this box is a line box,
  // 'vertical-align' has no effect.
  if (stack_index == 0) {
    return kPositionNotPending;
  }
  InlineBoxState& parent_box = stack_[stack_index - 1];

  switch (vertical_align) {
    case EVerticalAlign::kSub: {
      LayoutUnit font_size = parent_box.style->ComputedFontSizeAsFixed();
      if (parent_box.text_fit_scale != 1.0f) {
        font_size = LayoutUnit(font_size.ToFloat() * parent_box.text_fit_scale);
      }
      baseline_shift = font_size / 5 + 1;
      break;
    }
    case EVerticalAlign::kSuper: {
      LayoutUnit font_size = parent_box.style->ComputedFontSizeAsFixed();
      if (parent_box.text_fit_scale != 1.0f) {
        font_size = LayoutUnit(font_size.ToFloat() * parent_box.text_fit_scale);
      }
      baseline_shift = -(font_size / 3 + 1);
      break;
    }
    case EVerticalAlign::kLength: {
      // 'Percentages: refer to the 'line-height' of the element itself'.
      // https://www.w3.org/TR/CSS22/visudet.html#propdef-vertical-align
      LayoutUnit line_height;
      const Length& length = style.GetVerticalAlignLength();
      if (length.HasPercent()) {
        line_height = style.ComputedLineHeightAsFixed();
        if (!style.LineHeight().IsFixed() && box->text_fit_scale != 1.0f) {
          line_height = LayoutUnit(line_height.ToFloat() * box->text_fit_scale);
        }
      } else {
        line_height = box->text_metrics.LineHeight();
      }
      baseline_shift = -ValueForLength(length, line_height);
      break;
    }
    case EVerticalAlign::kMiddle:
      baseline_shift = (box->metrics.ascent - box->metrics.descent) / 2;
      if (const SimpleFontData* parent_font_data =
              parent_box.style->GetFont()->PrimaryFont()) {
        baseline_shift -= LayoutUnit::FromFloatRound(
            parent_font_data->GetFontMetrics().XHeight() / 2);
      }
      break;
    case EVerticalAlign::kBaselineMiddle:
      baseline_shift = (box->metrics.ascent - box->metrics.descent) / 2;
      break;
    case EVerticalAlign::kTop:
    case EVerticalAlign::kBottom: {
      // 'top' and 'bottom' require the layout size of the nearest ancestor that
      // has 'top' or 'bottom', or the line box if none.
      wtf_size_t ancestor_index = stack_index - 1;
      for (; ancestor_index > 0; --ancestor_index) {
        InlineBoxState* ancestor = &stack_[ancestor_index];
        if (ancestor->style->VerticalAlign() == EVerticalAlign::kTop ||
            ancestor->style->VerticalAlign() == EVerticalAlign::kBottom)
          break;
      }
      stack_[ancestor_index].pending_descendants.push_back(PendingPositions{
          box->fragment_start, fragment_end, box->metrics, vertical_align});
      return kPositionPending;
    }
    default:
      // Other values require the layout size of the parent box.
      parent_box.pending_descendants.push_back(PendingPositions{
          box->fragment_start, fragment_end, box->metrics, vertical_align});
      return kPositionPending;
  }
  if (!box->metrics.IsEmpty())
    box->metrics.Move(baseline_shift);
  line_box->MoveInBlockDirection(baseline_shift, box->fragment_start,
                                 fragment_end);
  return kPositionNotPending;
}

LayoutUnit InlineLayoutStateStack::ComputeAlignmentBaselineShift(
    wtf_size_t stack_index) {
  const InlineBoxState* box = &stack_[stack_index];
  LayoutUnit result;
  if (const auto* font_data = box->font->PrimaryFont()) {
    const FontMetrics& metrics = font_data->GetFontMetrics();
    result = metrics.FixedAscent(box->style->GetFontBaseline()) -
             metrics.FixedAscent(box->alignment_type);
  }

  if (stack_index == 0) {
    return result;
  }
  const InlineBoxState& parent = stack_[stack_index - 1];
  if (const auto* font_data = parent.font->PrimaryFont()) {
    const FontMetrics& parent_metrics = font_data->GetFontMetrics();
    result -= parent_metrics.FixedAscent(parent.style->GetFontBaseline()) -
              parent_metrics.FixedAscent(parent.alignment_type);
  }

  return result;
}

FontHeight InlineLayoutStateStack::MetricsForTopAndBottomAlign(
    const InlineBoxState& box,
    const LogicalLineItems& line_box) const {
  DCHECK(!box.pending_descendants.empty());

  // |metrics| is the bounds of "aligned subtree", that is, bounds of
  // descendants that are not 'vertical-align: top' nor 'bottom'.
  // https://drafts.csswg.org/css2/visudet.html#propdef-vertical-align
  FontHeight metrics = box.metrics;

  // BoxData contains inline boxes to be created later. Take them into account.
  for (const BoxData& box_data : box_data_list_) {
    // Except when the box has `vertical-align: top` or `bottom`.
    DCHECK(box_data.item->Style());
    const ComputedStyle& style = *box_data.item->Style();
    EVerticalAlign vertical_align = style.VerticalAlign();
    if (vertical_align == EVerticalAlign::kTop ||
        vertical_align == EVerticalAlign::kBottom)
      continue;

    // |block_offset| is the top position when the baseline is at 0.
    const LogicalLineItem& placeholder = line_box[box_data.fragment_start];
    DCHECK(placeholder.IsPlaceholder());
    LayoutUnit box_ascent = -placeholder.rect.offset.block_offset;
    FontHeight box_metrics(box_ascent,
                           box_data.rect.size.block_size - box_ascent);
    // The top/bottom of inline boxes should not include their paddings.
    box_metrics.ascent -= box_data.padding.line_over;
    box_metrics.descent -= box_data.padding.line_under;
    // Include the line-height property. The inline box has the height of the
    // font metrics without the line-height included.
    FontHeight leading_space =
        CalculateLeadingSpace(style.ComputedLineHeightAsFixed(), box_metrics);
    box_metrics.AddLeading(leading_space);
    metrics.Unite(box_metrics);
  }

  // In quirks mode, metrics is empty if no content.
  if (metrics.IsEmpty())
    metrics = FontHeight();

  // If the height of a box that has 'vertical-align: top' or 'bottom' exceeds
  // the height of the "aligned subtree", align the edge to the "aligned
  // subtree" and extend the other edge.
  FontHeight max = metrics;
  for (const PendingPositions& child : box.pending_descendants) {
    if ((child.vertical_align == EVerticalAlign::kTop ||
         child.vertical_align == EVerticalAlign::kBottom) &&
        child.metrics.LineHeight() > max.LineHeight()) {
      if (child.vertical_align == EVerticalAlign::kTop) {
        max = FontHeight(metrics.ascent,
                         child.metrics.LineHeight() - metrics.ascent);
      } else if (child.vertical_align == EVerticalAlign::kBottom) {
        max = FontHeight(child.metrics.LineHeight() - metrics.descent,
                         metrics.descent);
      }
    }
  }
  return max;
}

LogicalRubyColumn& InlineLayoutStateStack::CreateRubyColumn() {
  ruby_column_list_.push_back(MakeGarbageCollected<LogicalRubyColumn>());
  return *ruby_column_list_.back();
}

#if DCHECK_IS_ON()
void InlineLayoutStateStack::CheckSame(
    const InlineLayoutStateStack& other) const {
  // At the beginning of each line, box_data_list_ should be empty.
  DCHECK_EQ(box_data_list_.size(), 0u);
  DCHECK_EQ(other.box_data_list_.size(), 0u);

  DCHECK_EQ(stack_.size(), other.stack_.size());
  for (wtf_size_t i = 0; i < stack_.size(); ++i) {
    stack_[i].CheckSame(other.stack_[i]);
  }
}

void InlineBoxState::CheckSame(const InlineBoxState& other) const {
  DCHECK_EQ(fragment_start, other.fragment_start);
  DCHECK_EQ(item, other.item);
  DCHECK_EQ(style, other.style);

  DCHECK_EQ(metrics, other.metrics);
  DCHECK_EQ(text_metrics, other.text_metrics);
  DCHECK_EQ(text_top, other.text_top);
  DCHECK_EQ(text_height, other.text_height);
  if (!text_metrics.IsEmpty()) {
    // |include_used_fonts| will be computed when computing |text_metrics|.
    DCHECK_EQ(include_used_fonts, other.include_used_fonts);
  }

  DCHECK_EQ(needs_box_fragment, other.needs_box_fragment);

  DCHECK_EQ(has_start_edge, other.has_start_edge);
  // |has_end_edge| may not match because it will be computed in |OnCloseTag|.

  DCHECK_EQ(margins, other.margins);
  DCHECK_EQ(borders, other.borders);
  DCHECK_EQ(padding, other.padding);

  // At the beginning of each line, box_data_list_pending_descendants should be
  // empty.
  DCHECK_EQ(pending_descendants.size(), 0u);
  DCHECK_EQ(other.pending_descendants.size(), 0u);
}
#endif

}  // namespace blink
