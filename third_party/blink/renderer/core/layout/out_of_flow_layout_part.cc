// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/layout/out_of_flow_layout_part.h"

#include <math.h>

#include <algorithm>
#include <optional>

#include "base/memory/values_equivalent.h"
#include "third_party/blink/renderer/core/accessibility/ax_object_cache.h"
#include "third_party/blink/renderer/core/css/css_property_value_set.h"
#include "third_party/blink/renderer/core/css/out_of_flow_data.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/display_lock/display_lock_document_state.h"
#include "third_party/blink/renderer/core/dom/flat_tree_traversal.h"
#include "third_party/blink/renderer/core/frame/web_feature.h"
#include "third_party/blink/renderer/core/layout/absolute_utils.h"
#include "third_party/blink/renderer/core/layout/anchor_evaluator_impl.h"
#include "third_party/blink/renderer/core/layout/anchor_position_scroll_data.h"
#include "third_party/blink/renderer/core/layout/anchor_position_visibility_observer.h"
#include "third_party/blink/renderer/core/layout/column_layout_algorithm.h"
#include "third_party/blink/renderer/core/layout/constraint_space_builder.h"
#include "third_party/blink/renderer/core/layout/disable_layout_side_effects_scope.h"
#include "third_party/blink/renderer/core/layout/fragmentation_utils.h"
#include "third_party/blink/renderer/core/layout/fragmented_oof_container.h"
#include "third_party/blink/renderer/core/layout/geometry/box_sides.h"
#include "third_party/blink/renderer/core/layout/geometry/writing_mode_converter.h"
#include "third_party/blink/renderer/core/layout/grid/grid_layout_algorithm.h"
#include "third_party/blink/renderer/core/layout/grid/grid_placement.h"
#include "third_party/blink/renderer/core/layout/grid_lanes/grid_lanes_layout_algorithm.h"
#include "third_party/blink/renderer/core/layout/inline/physical_line_box_fragment.h"
#include "third_party/blink/renderer/core/layout/layout_block.h"
#include "third_party/blink/renderer/core/layout/layout_box.h"
#include "third_party/blink/renderer/core/layout/layout_box_utils.h"
#include "third_party/blink/renderer/core/layout/layout_inline.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/core/layout/layout_object_inlines.h"
#include "third_party/blink/renderer/core/layout/layout_result.h"
#include "third_party/blink/renderer/core/layout/layout_view.h"
#include "third_party/blink/renderer/core/layout/logical_fragment.h"
#include "third_party/blink/renderer/core/layout/oof_positioned_node.h"
#include "third_party/blink/renderer/core/layout/paginated_root_layout_algorithm.h"
#include "third_party/blink/renderer/core/layout/pagination_utils.h"
#include "third_party/blink/renderer/core/layout/physical_box_fragment.h"
#include "third_party/blink/renderer/core/layout/physical_fragment.h"
#include "third_party/blink/renderer/core/layout/simplified_layout_algorithm.h"
#include "third_party/blink/renderer/core/layout/simplified_oof_layout_algorithm.h"
#include "third_party/blink/renderer/core/paint/paint_layer.h"
#include "third_party/blink/renderer/core/paint/paint_layer_scrollable_area.h"
#include "third_party/blink/renderer/core/probe/core_probes.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/core/view_transition/view_transition.h"
#include "third_party/blink/renderer/core/view_transition/view_transition_utils.h"
#include "third_party/blink/renderer/platform/heap/collection_support/clear_collection_scope.h"
#include "third_party/blink/renderer/platform/heap/collection_support/stable_sort.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"

namespace blink {

namespace {

LogicalSize CalculateContainingBlockSize(const BoxFragmentBuilder& builder,
                                         const BoxStrut& border_scrollbar) {
  LogicalSize container_size;
  if (!builder.HasBlockSize()) {
    return container_size;
  }

  container_size = builder.Size();
  if (InvolvedInBlockFragmentation(builder) &&
      RuntimeEnabledFeatures::FragmentedOofInCbEnabled()) {
    if (builder.IsFragmentainerBoxType()) {
      // The containing block size of a page area does not depend on content in
      // the document, and is already calculated correctly.
      //
      // A column box does not act as containing block for OOFs, but still runs
      // the OOF step to propagate OOFs to ancestors.
      return container_size;
    }
    if (const FragmentedOofContainer* oof_container =
            builder.GetFragmentedOofContainer()) {
      // Use the previously stored containing block stitched padding-box
      // block-size. If it ends up changing (again), all OOF descendants that
      // depend on it need to be laid out again after this pass.
      container_size.block_size = oof_container->BlockSize();
      if (container_size.inline_size != kIndefiniteSize) {
        container_size.inline_size -= border_scrollbar.InlineSum();
      }
      DCHECK_GE(container_size.block_size, LayoutUnit());
      DCHECK_GE(container_size.inline_size, LayoutUnit());
      return container_size;
    }
    // If the containing block (this node) is fragmented, or will fragment, the
    // containing block size may not be known at this point. We'll make a guess,
    // but if it turns out to be wrong, we're going to need another layout pass
    // accompanied by a FragmentedOofContainer structure, with the correct
    // containing block sizes.
    if (IsBreakInside(builder.PreviousBreakToken())) {
      // We depend on side-effects here. Out-of-flow layout shouldn't run if
      // side-effects are disabled.
      DCHECK(!DisableLayoutSideEffectsScope::IsDisabled());

      // Use the same containing block size for all fragments if there's no
      // FragmentedOofContainer yet (see above). The containing block size used
      // is stored (in OofPositionedNode) when laying out the first fragment. If
      // this initial guess turns out to be correct, no second layout pass is
      // guaranteed, so we better use that size consistently across all
      // fragments.
      PhysicalSize first_fragment_size =
          builder.Node().GetLayoutBox()->GetPhysicalFragment(0)->Size();
      WritingMode writing_mode = builder.GetConstraintSpace().GetWritingMode();
      container_size.block_size =
          ToLogicalSize(first_fragment_size, writing_mode).block_size;
    }
  }
  return ShrinkLogicalSize(container_size, border_scrollbar);
}

// `margin_box_start`/`margin_box_end` and `imcb_inset_start`/`imcb_inset_end`
// are relative to the IMCB.
//
// Returns true if the margin-box exceeds the IMCB.
bool CalculateNonOverflowingRangeInOneAxis(
    LayoutUnit margin_box_start,
    LayoutUnit margin_box_end,
    LayoutUnit imcb_inset_start,
    LayoutUnit imcb_inset_end,
    bool has_non_auto_inset_start,
    bool has_non_auto_inset_end,
    std::optional<LayoutUnit>* out_scroll_min,
    std::optional<LayoutUnit>* out_scroll_max) {
  const LayoutUnit start_available_space = margin_box_start - imcb_inset_start;
  const LayoutUnit end_available_space = imcb_inset_end - margin_box_end;

  // Determine how far we can scroll in each direction until the margin-box
  // hits the edge of the container.
  //
  // TODO(crbug.com/438515315): We shouldn't be doing this for all elements,
  // instead just fixed position at the ICB. We currently do this for all see:
  // https://github.com/w3c/csswg-drafts/issues/12607
  //
  // TODO(crbug.com/438515315): This isn't in the specification yet, we have:
  // https://drafts.csswg.org/css-anchor-position-1/#fallback-apply
  //   "When a positioned box (shifted by its default scroll shift) overflows
  //    its inset-modified containing block"
  if (!has_non_auto_inset_start) {
    *out_scroll_max = start_available_space;
  }
  if (!has_non_auto_inset_end) {
    *out_scroll_min = -end_available_space;
  }

  // Check if our margin-box overflows the IMCB.
  if (start_available_space < LayoutUnit()) {
    return true;
  }
  if (end_available_space < LayoutUnit()) {
    return true;
  }

  return false;
}

// Helper class to enumerate all the candidate styles to be passed to
// `TryCalculateOffset()`. The class should iterate through:
// - The base style, if no `position-try-fallbacks` is specified
// - The `@position-try` rule styles and try tactics if `position-try-fallbacks`
//   is specified
class OOFCandidateStyleIterator {
  STACK_ALLOCATED();

 public:
  explicit OOFCandidateStyleIterator(
      const LayoutObject& object,
      AnchorEvaluatorImpl& anchor_evaluator,
      WritingDirectionMode container_writing_direction,
      const OutOfFlowData::RememberedScrollOffsets* remembered_scroll_offsets)
      : element_(DynamicTo<Element>(object.GetNode())),
        original_style_(object.Style()),
        anchor_evaluator_(anchor_evaluator),
        container_writing_direction_(container_writing_direction) {
    anchor_evaluator_.SetRememberedScrollOffsets(remembered_scroll_offsets);
    Initialize();
  }

  bool HasPositionTryFallbacks() const {
    return position_try_fallbacks_ != nullptr;
  }

  // The current index into the position-try-fallbacks list. If nullopt, then
  // we're currently at the regular style, i.e. the one without any try fallback
  // included.
  std::optional<wtf_size_t> TryFallbackIndex() const {
    return try_fallback_index_;
  }

  const ComputedStyle& GetStyle() const { return *style_; }

  const ComputedStyle& GetBaseStyle() const {
    if (HasPositionTryFallbacks()) {
      return *GetStyle().GetBaseComputedStyleOrThis();
    }
    return GetStyle();
  }

  const ComputedStyle& ActivateBaseStyleForTryAttempt() {
    if (!HasPositionTryFallbacks()) {
      return GetStyle();
    }
    const ComputedStyle& base_style = GetBaseStyle();
    ActivateStyle(base_style);
    return base_style;
  }

  // Restores the non-base style on the LayoutObject after a @position-try
  // attempt, so subsequent style updates (UpdateStyleAndLayoutTreeForOutOfFlow)
  // don't observe the temporary base style on the LayoutObject.
  void DeactivateBaseStyleForTryAttempt() {
    if (!HasPositionTryFallbacks()) {
      return;
    }
    ActivateStyle(GetStyle());
  }

  bool MoveToNextStyle() {
    CHECK(position_try_fallbacks_);
    CHECK(element_);
    std::optional<wtf_size_t> new_index = try_fallback_index_;
    if (!new_index.has_value()) {
      new_index = 0;
    } else {
      ++*new_index;
    }
    // Need to loop in case a @position-try fallback does not exist.
    for (; *new_index < position_try_fallbacks_->GetFallbacks().size();
         ++*new_index) {
      UpdateStyle(*new_index);
      if (style_) {
        return true;
      }
      // @position-try fallback does not exist.
    }
    return false;
  }

  void MoveToLastSuccessfulOrStyleWithoutFallbacks() {
    CHECK(element_);
    anchor_evaluator_.ClearRememberedScrollOffsets();
    std::optional<wtf_size_t> index;
    if (OutOfFlowData* out_of_flow_data = element_->GetOutOfFlowData()) {
      // No successful fallbacks for this pass. Clear out the new successful
      // fallback candidate.
      out_of_flow_data->ClearPendingSuccessfulPositionFallback();
      if (out_of_flow_data->HasLastSuccessfulPositionFallback()) {
        index = out_of_flow_data->GetLastSuccessfulIndex();
      }
    }
    UpdateStyle(index);

    if (!style_) {
      // The last successful fallback no longer exists. The rule may have been
      // deleted. Performing ResizeObserver steps invalidates such last
      // successful options (and then this won't be an issue), but we may
      // perform layout before that has happened. Update to base style.
      UpdateStyle(std::nullopt);
    }
  }

  void MoveToChosenTryFallbackIndex(std::optional<wtf_size_t> index) {
    CHECK(element_);
    bool may_invalidate_last_successful = false;
    if (index.has_value()) {
      CHECK(position_try_fallbacks_);
      CHECK_LE(index.value(), position_try_fallbacks_->GetFallbacks().size());
      const CSSPropertyValueSet* try_set = nullptr;
      const PositionTryFallback& fallback =
          position_try_fallbacks_->GetFallbacks()[*index];
      TryTacticList try_tactics = fallback.GetTryTactic();
      std::optional<const CSSPropertyValueSet*> opt_try_set =
          element_->GetDocument().GetStyleEngine().TrySetFromFallback(fallback);
      CHECK(opt_try_set.has_value());
      try_set = opt_try_set.value();
      may_invalidate_last_successful =
          element_->EnsureOutOfFlowData().SetPendingSuccessfulPositionFallback(
              position_try_fallbacks_, try_set, try_tactics, index);
    } else if (OutOfFlowData* out_of_flow_data = element_->GetOutOfFlowData()) {
      may_invalidate_last_successful =
          out_of_flow_data->SetPendingSuccessfulPositionFallback(
              position_try_fallbacks_,
              /* try_set */ nullptr, kNoTryTactics, /* index */ std::nullopt);
    }
    if (may_invalidate_last_successful) {
      element_->GetDocument()
          .GetStyleEngine()
          .MarkLastSuccessfulPositionFallbackDirtyForElement(*element_);
    }
    UpdateStyle(index);
  }

  void Reset() {
    anchor_evaluator_.ClearRememberedScrollOffsets();
    try_fallback_index_.reset();
    Initialize();
  }

  const OutOfFlowData::RememberedScrollOffsets* GetCurrentUsedScrollOffsets()
      const {
    return anchor_evaluator_.LastUsedScrollOffsets();
  }

 private:
  void Initialize() {
    style_ = &original_style_;

    // Not all OOFs have an element. LayoutViewTransitionRoot is one example.
    if (element_) {
      position_try_fallbacks_ = style_->GetPositionTryFallbacks();

      // If the base styles contain anchor*() queries, or depend on other
      // information produced by the AnchorEvaluator, then the ComputedStyle
      // produced by the main style recalc pass (which has no AnchorEvaluator)
      // is incorrect. For example, all anchor() queries would have evaluated
      // to their fallback value. Now that we have an AnchorEvaluator, we can
      // fix this by updating the style.
      //
      // Note that it's important to avoid the expensive call to UpdateStyle
      // here if we *don't* depend on anchor*(), since every out-of-flow will
      // reach this function, regardless of whether or not anchor positioning
      // is actually used. We need to check for position_try_fallbacks_ since
      // the style_ may be the result of a fallback that does not use anchor
      // positioning at all.
      if (position_try_fallbacks_ ||
          ElementStyleDependsOnAnchor(*element_, *style_)) {
        UpdateStyle(std::nullopt, /*initial_update=*/true);
      }
    }
  }

  bool ElementStyleDependsOnAnchor(const Element& element,
                                   const ComputedStyle& style) {
    if (style.HasAnchorFunctions()) {
      return true;
    }

    // anchor-center offsets may need to be updated since the layout of the
    // anchor may have changed. anchor-center offsets are computed when a
    // default anchor is present.
    const DefaultAnchorData default_anchor_data = style.GetDefaultAnchorData();
    using Type = StylePositionAnchor::Type;
    switch (default_anchor_data.GetType()) {
      case Type::kNone:
        return false;
      case Type::kAuto:
        return static_cast<bool>(element.ImplicitAnchorElement());
      case Type::kName:
        return true;
      case Type::kNormal:
        NOTREACHED();
    }
  }

  // Update the style using the specified index into `position_try_fallbacks_`
  // (which must exist), and return that updated style. Returns nullptr if
  // the fallback references a @position-try rule which doesn't exist.
  void UpdateStyle(std::optional<wtf_size_t> try_fallback_index,
                   bool initial_update = false) {
    if (!initial_update && try_fallback_index_ == try_fallback_index) {
      // We're already at this position.
      return;
    }

    try_fallback_index_ = try_fallback_index;
    style_ = nullptr;

    // Previously evaluated anchor is not relevant if another position fallback
    // is applied.
    anchor_evaluator_.ClearAccessibilityAnchor();

    // Clear last used scroll offsets since we're going to compute new ones.
    anchor_evaluator_.ClearLastUsedScrollOffsets();

    const PositionTryFallback* fallback = nullptr;

    if (try_fallback_index) {
      CHECK(position_try_fallbacks_);
      CHECK_LE(*try_fallback_index,
               position_try_fallbacks_->GetFallbacks().size());
      fallback = &position_try_fallbacks_->GetFallbacks()[*try_fallback_index];
    }

    CHECK(element_);

    if (element_->GetDocument()
            .GetStyleEngine()
            .UpdateStyleAndLayoutTreeForOutOfFlow(
                *element_, fallback, &anchor_evaluator_,
                container_writing_direction_)) {
      LayoutObject* layout_object = element_->GetLayoutObject();
      CHECK(layout_object);
      // Returns LayoutObject ComputedStyle instead of element style for layout
      // purposes. The style may be different, in particular for body -> html
      // propagation of writing modes.
      style_ = &layout_object->Style();
      layout_object->SetNeedsLayout(
          layout_invalidation_reason::kAnchorPositioning, kMarkOnlyThis);
    }
  }

  void ActivateStyle(const ComputedStyle& new_style) {
    LayoutObject* layout_object = element_->GetLayoutObject();
    if (new_style != layout_object->Style()) {
      layout_object->SetStyle(new_style, LayoutObject::ApplyStyleChanges::kNo);
      // We need to invalidate layout in order to avoid invalid cache hits, as
      // our style isn't part of the LayoutResult cache key.
      layout_object->SetNeedsLayout(
          layout_invalidation_reason::kAnchorPositioning, kMarkOnlyThis);
    }
  }

  Element* element_ = nullptr;

  // The ComputedStyle stored on LayoutObject at construction time.
  const ComputedStyle& original_style_;

  // The current candidate style if no auto anchor fallback is triggered.
  // Otherwise, the base style for generating auto anchor fallbacks.
  const ComputedStyle* style_ = nullptr;

  // This evaluator is passed to
  // StyleEngine::UpdateStyleAndLayoutTreeForOutOfFlow to evaluate anchor
  // queries on the computed style.
  AnchorEvaluatorImpl& anchor_evaluator_;

  // If the current style is applying a `position-try-fallbacks` fallback, this
  // holds the list of fallbacks. Otherwise nullptr.
  const PositionTryFallbacks* position_try_fallbacks_ = nullptr;

  // If the current style is created using `position-try-fallbacks`, an index
  // into the list of fallbacks; otherwise nullopt.
  std::optional<wtf_size_t> try_fallback_index_;

  // The abspos container for the anchored element. Needs to be passed in to
  // UpdateStyleAndLayoutTreeForOutOfFlow() in order to resolve logical values
  // for anchored(fallback) container queries.
  WritingDirectionMode container_writing_direction_;
};

const Element* GetPositionAnchorElement(const BlockNode& node,
                                        const ComputedStyle& style,
                                        const AnchorMap* anchor_map) {
  if (!anchor_map) {
    return nullptr;
  }

  const LayoutBox& anchored_box = *node.GetLayoutBox();
  const DefaultAnchorData default_anchor_data = style.GetDefaultAnchorData();
  AnchorKey key;
  using Type = StylePositionAnchor::Type;
  switch (default_anchor_data.GetType()) {
    case Type::kNone:
      return nullptr;
    case Type::kAuto: {
      const auto* element = DynamicTo<Element>(node.GetDOMNode());
      const Element* implicit_anchor =
          element ? element->ImplicitAnchorElement() : nullptr;
      if (!implicit_anchor) {
        return nullptr;
      }
      key = implicit_anchor;
      break;
    }
    case Type::kName:
      key = ToAnchorScopedName(default_anchor_data.GetName(), anchored_box);
      break;
    case Type::kNormal:
      NOTREACHED();
  }

  // OOFs in fragmentation do not follow the actual containing block
  // structure (instead they become direct children of a fragmentainer). We
  // need to pass the actual (CSS) containing block in such cases, in order
  // to determine which anchors in the list are acceptable.
  const LayoutObject* actual_containing_block = nullptr;
  if (anchored_box.MightBeInsideFragmentationContext()) {
    actual_containing_block = anchored_box.Container();
  }

  if (const PhysicalAnchorReference* reference = anchor_map->AnchorReference(
          anchored_box, actual_containing_block, key)) {
    DCHECK(reference->GetLayoutObject());
    return &reference->GetElement();
  }
  return nullptr;
}

// Updates `node`'s associated `PaintLayer` for `position-visibility`. See:
// https://drafts.csswg.org/css-anchor-position-1/#position-visibility. The
// values of `no-overflow` and `anchors-valid` are computed and directly update
// the `PaintLayer` in this function. The remaining value of `anchors-visible`
// is computed via an intersection observer set up in this function, and the
// `PaintLayer` is updated later during the post-layout intersection observer
// step.
void UpdatePositionVisibilityAfterLayout(
    const OutOfFlowLayoutPart::OffsetInfo& offset_info,
    const BlockNode& node,
    const AnchorMap* anchor_map) {
  PaintLayer* layer = node.GetLayoutBox()->Layer();
  CHECK(layer);
  bool has_no_overflow_visibility =
      node.Style().HasPositionVisibility(PositionVisibility::kNoOverflow);
  layer->SetInvisibleForPositionVisibility(
      LayerPositionVisibility::kNoOverflow,
      has_no_overflow_visibility && offset_info.overflows_containing_block);

  bool has_anchor_valid_visibility =
      RuntimeEnabledFeatures::CSSPositionVisibilityAnchorValidEnabled() &&
      node.Style().HasPositionVisibility(PositionVisibility::kAnchorValid);
  bool is_invisible_for_anchor_valid =
      node.Style().ReferencesDefaultAnchor() && !offset_info.has_default_anchor;
  layer->SetInvisibleForPositionVisibility(
      LayerPositionVisibility::kAnchorValid,
      has_anchor_valid_visibility && is_invisible_for_anchor_valid);

  if (!anchor_map) {
    return;
  }

  // TODO(wangxianzhu): We may be anchored in cases where we do not need scroll
  // adjustment, such as when the anchor and anchored have the same containing
  // block. For now though, these flags are true in this case.
  bool is_anchor_positioned = offset_info.needs_scroll_adjustment_in_x ||
                              offset_info.needs_scroll_adjustment_in_y;
  bool has_anchors_visible_visibility =
      node.Style().HasPositionVisibility(PositionVisibility::kAnchorVisible);
  Element* anchored = DynamicTo<Element>(node.GetDOMNode());
  // https://drafts.csswg.org/css-anchor-position-1/#valdef-position-visibility-anchors-visible
  // We only need to track the default anchor for anchors-visible.
  const Element* anchor =
      anchored ? GetPositionAnchorElement(node, node.Style(), anchor_map)
               : nullptr;
  if (is_anchor_positioned && has_anchors_visible_visibility && anchor) {
    anchored->EnsureAnchorPositionScrollData()
        .EnsureAnchorPositionVisibilityObserver()
        .MonitorAnchor(anchor);
  } else if (anchored) {
    if (auto* scroll_data = anchored->GetAnchorPositionScrollData()) {
      if (auto* observer = scroll_data->GetAnchorPositionVisibilityObserver()) {
        observer->MonitorAnchor(nullptr);
      }
    }
  }

  if (AXObjectCache* cache = node.GetDocument().ExistingAXObjectCache()) {
    cache->CSSAnchorChanged(node.GetLayoutBox());
  }
}

LogicalBoxSides CalculateScrollDirection(
    const BlockNode& node,
    WritingDirectionMode writing_direction) {
  const bool has_top_overflow = node.HasTopOverflow();
  const bool has_left_overflow = node.HasLeftOverflow();
  return PhysicalBoxSides(has_top_overflow, !has_left_overflow,
                          !has_top_overflow, has_left_overflow)
      .ToLogical(writing_direction);
}

LogicalRect CalculateScrollRect(LogicalBoxSides scroll_direction,
                                const LogicalRect& container_rect,
                                const BoxStrut& padding,
                                const LogicalRect& inflow_bounds) {
  // The `inflow_bounds` is roughly the size of the content-rect within a
  // scrollable container. We want to *expand* the default rectange - so take
  // the direction of the scrollable area, and try and expand it in that
  // direction if possible.
  LogicalRect rect = container_rect;

  if (scroll_direction.inline_start) {
    const LayoutUnit offset =
        inflow_bounds.InlineStartOffset() - padding.inline_start;
    rect.ShiftInlineStartEdgeTo(std::min(offset, rect.InlineStartOffset()));
  } else {
    const LayoutUnit offset =
        inflow_bounds.InlineEndOffset() + padding.inline_end;
    rect.ShiftInlineEndEdgeTo(std::max(offset, rect.InlineEndOffset()));
  }

  if (scroll_direction.block_start) {
    const LayoutUnit offset =
        inflow_bounds.BlockStartOffset() - padding.block_start;
    rect.ShiftBlockStartEdgeTo(std::min(offset, rect.BlockStartOffset()));
  } else {
    const LayoutUnit offset =
        inflow_bounds.BlockEndOffset() + padding.block_end;
    rect.ShiftBlockEndEdgeTo(std::max(offset, rect.BlockEndOffset()));
  }

  return rect;
}

}  // namespace

// static
std::optional<LogicalSize> OutOfFlowLayoutPart::InitialContainingBlockFixedSize(
    BlockNode container) {
  if (!container.GetLayoutBox()->IsLayoutView() ||
      container.GetDocument().Printing())
    return std::nullopt;
  const auto* frame_view = container.GetDocument().View();
  DCHECK(frame_view);
  return ToLogicalSize(PhysicalSize(frame_view->Size()),
                       container.Style().GetWritingMode());
}

OutOfFlowLayoutPart::OutOfFlowLayoutPart(BoxFragmentBuilder* container_builder)
    : container_builder_(*container_builder),
      is_absolute_container_(Node().IsAbsoluteContainer()),
      is_fixed_container_(Node().IsFixedContainer()),
      should_add_outer_fragmentainer_children_(
          !RuntimeEnabledFeatures::FragmentedOofInCbEnabled() &&
          InvolvedInBlockFragmentation(container_builder_)) {
  const BlockNode& node = Node();
  const ConstraintSpace& space = GetConstraintSpace();
  const WritingDirectionMode writing_direction = space.GetWritingDirection();
  const bool is_scroll_container = node.IsScrollContainer();
  const bool is_hidden_due_to_layout = space.IsHiddenDueToLayout();

  const BoxStrut border_scrollbar =
      container_builder_.Borders() + container_builder_.Scrollbar();
  const BoxStrut& padding = container_builder_.Padding();

  const LogicalSize container_size =
      CalculateContainingBlockSize(container_builder_, border_scrollbar);
  const LogicalRect container_rect(border_scrollbar.StartOffset(),
                                   container_size);
  const LogicalBoxSides scroll_direction =
      is_scroll_container ? CalculateScrollDirection(node, writing_direction)
                          : LogicalBoxSides(false);

  // Compute the scrollable containing-block. See:
  // https://drafts.csswg.org/css-position-4/#scrollable-containing-block
  std::optional<LogicalRect> scroll_rect;
  const std::optional<LogicalRect>& inflow_bounds =
      container_builder_.InflowBounds();
  if (is_scroll_container && container_builder_.HasBlockSize() &&
      inflow_bounds) {
    scroll_rect = CalculateScrollRect(scroll_direction, container_rect, padding,
                                      *inflow_bounds);
  }

  default_containing_block_ = {
      .writing_direction = writing_direction,
      .is_scroll_container = is_scroll_container,
      .is_hidden_due_to_layout = is_hidden_due_to_layout,
      .rect = container_rect,
      .scroll_rect = scroll_rect,
      .scroll_direction = scroll_direction};

  if (std::optional<LogicalSize> viewport_size =
          InitialContainingBlockFixedSize(node)) {
    // "position: fixed" at the viewport doesn't ever use the `scroll_rect`.
    // Additionally we consider all directions to be unscrollable as the
    // fixed-pos won't contribute to the scrollable overflow.
    viewport_containing_block_ = {
        .writing_direction = writing_direction,
        .is_scroll_container = is_scroll_container,
        .is_hidden_due_to_layout = is_hidden_due_to_layout,
        .rect = {container_rect.offset,
                 ShrinkLogicalSize(*viewport_size, border_scrollbar)},
        .scroll_rect = std::nullopt,
        .scroll_limit_rect = scroll_rect,
        .scroll_direction = LogicalBoxSides(false)};
  }
}

LayoutResult::EStatus OutOfFlowLayoutPart::Run() {
  if (DisableLayoutSideEffectsScope::IsDisabled() &&
      RuntimeEnabledFeatures::OofLayoutRequiresSideEffectsEnabled()) {
    // OOF fragmentation depends on LayoutBox data being up-to-date, which isn't
    // the case if side-effects are disabled. Given that layout with
    // side-effects disabled is only used for size measurements, and not actual
    // layout, out-of-flow positioned elements shouldn't affect the result. So
    // don't waste time on something that cannot affect the result.
    return LayoutResult::kSuccess;
  }

  if (!RuntimeEnabledFeatures::FragmentedOofInCbEnabled()) {
    if (container_builder_.IsPaginatedRoot()) {
      PropagateOOFsFromPageAreas();
    }
    HandleFragmentation();
  }

  // If the container is display-locked, then we skip the layout of descendants,
  // so we can early out immediately.
  const BlockNode& node = Node();
  if (node.ChildLayoutBlockedByDisplayLock()) {
    return LayoutResult::kSuccess;
  }

  HeapVector<LogicalOofPositionedNode> candidates;
  ClearCollectionScope<HeapVector<LogicalOofPositionedNode>> clear_scope(
      &candidates);
  container_builder_.SwapOutOfFlowPositionedCandidates(&candidates);

  if (!candidates.empty()) {
    LayoutCandidates(candidates);
  } else if (!RuntimeEnabledFeatures::FragmentedOofInCbEnabled()) {
    container_builder_
        .AdjustFixedposContainingBlockForFragmentainerDescendants();
    container_builder_.AdjustFixedposContainingBlockForInnerMulticols();
  }

  // If this is for the root fragment, now process top-layer elements.
  // We do this last as:
  //  - Additions/removals may occur while processing normal out-of-flow
  //    positioned elements (e.g. via a container-query).
  //  - They correctly reference any anchor()s from preceding elements.
  if (container_builder_.IsRoot()) {
    for (LayoutInputNode child = node.FirstChild(); child;
         child = child.NextSibling()) {
      if (!child.IsBlock()) {
        continue;
      }
      BlockNode block_child = To<BlockNode>(child);
      if (!block_child.IsInTopOrViewTransitionLayer() ||
          !block_child.IsOutOfFlowPositioned()) {
        continue;
      }

      // https://drafts.csswg.org/css-position-4/#top-styling
      // The static position for top-layer elements is just 0x0.
      container_builder_.AddOutOfFlowChildCandidate(
          block_child, LogicalStaticPosition(),
          /*BlockBreakToken=*/nullptr, /*allow_top_layer_nodes=*/true);

      // With one top-layer node added, run through the machinery again. Note
      // that we need to do this separately for each node, as laying out a node
      // may cause top-layer nodes to be added or removed.
      if (!RuntimeEnabledFeatures::FragmentedOofInCbEnabled()) {
        HandleFragmentation();
      }
      candidates.Shrink(0);
      container_builder_.SwapOutOfFlowPositionedCandidates(&candidates);
      LayoutCandidates(candidates);
    }
  }

  if (!repeated_fixed_pos_boxes_.empty() &&
      !container_builder_.HasInsertedChildBreak()) {
    DCHECK(RuntimeEnabledFeatures::FragmentedOofInCbEnabled());
    // This is the last page. Terminate any repeated fixed-pos boxes. The final
    // fragments shouldn't have outgoing break tokens.
    for (const Member<LayoutBox>& box : repeated_fixed_pos_boxes_) {
      BlockNode(box).FinishRepeatableRoot();
    }
  }

  // OOF breaks may have caused the containing block to break.
  if (container_builder_.ShouldBreakInsideForContent() &&
      !container_builder_.FoundColumnSpanner() &&
      RuntimeEnabledFeatures::FragmentedOofInCbEnabled()) {
    if (container_builder_.IsAtBlockEnd() &&
        node.HasNonVisibleBlockOverflow()) {
      // We have reached the end of a breakable node that clips overflow in the
      // block direction.
      return LayoutResult::kDisableFragmentation;
    }
    container_builder_.UpdateConsumedBlockSizeToFragmentainerEnd();
  }

  return LayoutResult::kSuccess;
}

void OutOfFlowLayoutPart::PropagateOOFsFromPageAreas() {
  DCHECK(!RuntimeEnabledFeatures::FragmentedOofInCbEnabled());
  DCHECK(container_builder_.IsPaginatedRoot());
  LogicalOffset offset_adjustment;
  for (wtf_size_t i = 0; i < ChildCount(); i++) {
    // Propagation from children stopped at the fragmentainers (the page area
    // fragments). Now collect any pending OOFs, and lay them out.
    const PhysicalBoxFragment& fragmentainer = GetChildFragment(i);
    if (fragmentainer.NeedsOOFPositionedInfoPropagation()) {
      container_builder_.PropagateOOFPositionedInfo(
          fragmentainer, LogicalOffset(), LogicalOffset(), offset_adjustment);
    }
    if (const auto* break_token = fragmentainer.GetBreakToken()) {
      offset_adjustment.block_offset = break_token->ConsumedBlockSize();
    }
  }
}

void OutOfFlowLayoutPart::HandleFragmentation() {
  DCHECK(!RuntimeEnabledFeatures::FragmentedOofInCbEnabled());

  // OOF fragmentation depends on LayoutBox data being up-to-date, which isn't
  // the case if side-effects are disabled. So we cannot safely do anything
  // here.
  if (DisableLayoutSideEffectsScope::IsDisabled()) {
    return;
  }

  if (!column_balancing_info_ &&
      (!container_builder_.IsBlockFragmentationContextRoot() ||
       should_add_outer_fragmentainer_children_)) {
    return;
  }

  if (Node().IsPaginatedRoot()) {
    HeapVector<LogicalOofPositionedNode> candidates;
    ClearCollectionScope<HeapVector<LogicalOofPositionedNode>> scope(
        &candidates);
    container_builder_.SwapOutOfFlowPositionedCandidates(&candidates);
    // Catch everything for paged layout. We want to fragment everything. If the
    // containing block is the initial containing block, it should be fragmented
    // now, and not bubble further to the viewport (where we'd end up with
    // non-fragmented layout). Note that we're not setting a containing block
    // fragment for the candidates, as that would confuse
    // GetContainingBlockInfo(), which expects a containing block fragment to
    // also have a LayoutObject, which fragmentainers don't. Fixing that is
    // possible, but requires special-code there. This approach seems easier.
    for (LogicalOofPositionedNode candidate : candidates) {
      container_builder_.AddOutOfFlowFragmentainerDescendant(candidate);
    }
  }

  DCHECK(!child_fragment_storage_ || !child_fragment_storage_->empty());
  DCHECK(
      !column_balancing_info_ ||
      !column_balancing_info_->out_of_flow_fragmentainer_descendants.empty());

  auto ShouldContinue = [&]() -> bool {
    if (column_balancing_info_)
      return column_balancing_info_->HasOutOfFlowFragmentainerDescendants();
    return container_builder_.HasOutOfFlowFragmentainerDescendants() ||
           container_builder_.HasMulticolsWithPendingOOFs();
  };

  while (ShouldContinue()) {
    HeapVector<LogicalOofNodeForFragmentation> fragmentainer_descendants;
    ClearCollectionScope<HeapVector<LogicalOofNodeForFragmentation>> scope(
        &fragmentainer_descendants);
    if (column_balancing_info_) {
      column_balancing_info_->SwapOutOfFlowFragmentainerDescendants(
          &fragmentainer_descendants);
      DCHECK(!fragmentainer_descendants.empty());
    } else {
      HandleMulticolsWithPendingOOFs(&container_builder_);
      if (container_builder_.HasOutOfFlowFragmentainerDescendants()) {
        container_builder_.SwapOutOfFlowFragmentainerDescendants(
            &fragmentainer_descendants);
        DCHECK(!fragmentainer_descendants.empty());
      }
    }
    if (!fragmentainer_descendants.empty()) {
      LogicalOffset fragmentainer_progression = GetFragmentainerProgression(
          container_builder_, GetFragmentainerType());
      LayoutFragmentainerDescendants(&fragmentainer_descendants,
                                     fragmentainer_progression);
    }
  }
  if (!column_balancing_info_) {
    for (auto& descendant : delayed_descendants_)
      container_builder_.AddOutOfFlowFragmentainerDescendant(descendant);
  }
}

// Retrieve the stored ContainingBlockInfo needed for placing positioned nodes.
// When fragmenting, the ContainingBlockInfo is not stored ahead of time and
// must be generated on demand. The reason being that during fragmentation, we
// wait to place positioned nodes until they've reached the fragmentation
// context root. In such cases, we cannot use default |ContainingBlockInfo|
// since the fragmentation root is not the containing block of the positioned
// nodes. Rather, we must generate their ContainingBlockInfo based on the
// |candidate.containing_block.fragment|.
const OutOfFlowLayoutPart::ContainingBlockInfo
OutOfFlowLayoutPart::GetContainingBlockInfo(
    const LogicalOofPositionedNode& candidate) {
  auto with_new_post_layout_offset_if_resuming = [&](ContainingBlockInfo info) {
    if (const BlockBreakToken* break_token = candidate.GetBreakToken()) {
      // The post-layout offset is first and foremost about offsets caused by
      // relative positioning (which should not affect layout / fragmentation),
      // but when resuming after a break, like here, any static inline-offset is
      // also included, as well as the block-offset if the element is a repeated
      // fixedpos. These values cannot be recomputed when resuming after a
      // break, which is why they are part of the break token.
      info.post_layout_offset = break_token->OofPostLayoutOffset();
    }
    return info;
  };

  if (const LayoutInline* container = candidate.InlineContainer()) {
    const auto it = containing_blocks_map_.find(container);
    CHECK(it != containing_blocks_map_.end());
    return with_new_post_layout_offset_if_resuming(it->value);
  }

  if (candidate.IsForFragmentation()) {
    DCHECK(!RuntimeEnabledFeatures::FragmentedOofInCbEnabled());
    LogicalOofNodeForFragmentation fragmentainer_descendant =
        To<LogicalOofNodeForFragmentation>(candidate);
    if (fragmentainer_descendant.containing_block.Fragment()) {
      DCHECK(container_builder_.IsBlockFragmentationContextRoot());

      const PhysicalFragment* containing_block_fragment =
          fragmentainer_descendant.containing_block.Fragment();
      const LayoutObject* containing_block =
          containing_block_fragment->GetLayoutObject();
      DCHECK(containing_block);

      auto it = containing_blocks_map_.find(containing_block);
      if (it != containing_blocks_map_.end()) {
        return it->value;
      }

      const auto writing_direction =
          containing_block->Style().GetWritingDirection();
      LogicalRect padding_box_rect;
      padding_box_rect.size = ToLogicalSize(containing_block_fragment->Size(),
                                            writing_direction.GetWritingMode());
      padding_box_rect.size.block_size =
          BoxTotalBlockSize(*To<LayoutBox>(containing_block));

      // TODO(1079031): This should eventually include scrollbar and border.
      padding_box_rect.Contract(
          To<PhysicalBoxFragment>(containing_block_fragment)
              ->Borders()
              .ConvertToLogical(writing_direction));

      padding_box_rect.offset +=
          fragmentainer_descendant.containing_block.Offset();

      ContainingBlockInfo containing_block_info{
          writing_direction,
          containing_block_fragment->IsScrollContainer(),
          containing_block_fragment->IsHiddenDueToLayout(),
          padding_box_rect,
          std::nullopt,
          std::nullopt,
          LogicalBoxSides(false),
          fragmentainer_descendant.containing_block.RelativeOffset()};

      return containing_blocks_map_
          .insert(containing_block, containing_block_info)
          .stored_value->value;
    }
  }

  if (candidate.Node().Style().GetPosition() == EPosition::kFixed &&
      viewport_containing_block_) {
    if (candidate.Node().Style().IsUnboundedElementActive()) {
      return GetUnboundedViewportContainingBlockInfo(candidate);
    }
    return *viewport_containing_block_;
  }

  return with_new_post_layout_offset_if_resuming(default_containing_block_);
}

OutOfFlowLayoutPart::ContainingBlockInfo
OutOfFlowLayoutPart::GetUnboundedViewportContainingBlockInfo(
    const LogicalOofPositionedNode& candidate) const {
  DCHECK(viewport_containing_block_);
  ContainingBlockInfo info = *viewport_containing_block_;
  const LayoutBox* layout_box = candidate.Node().GetLayoutBox();
  CHECK(layout_box);
  std::optional<gfx::Rect> constraining_bounds =
      layout_box->UnboundedAnchorConstrainingBounds();
  if (!constraining_bounds) {
    return info;
  }
  const WritingModeConverter converter(
      info.writing_direction, container_builder_.SizeForAnchorQueries());
  // Keep `info.rect` as the local frame viewport (`(0, 0)` origin in viewport
  // space) so non-anchored insets like `left: 0; top: 0` resolve against the
  // local viewport. Placing `constraining_bounds` in `scroll_rect` lets
  // `TryCalculateOffset` and `AdjustedContainingBlockRect` switch to the
  // unbounded constraining bounds only when a default anchor actually resolves
  // (matching CSS Position 4's scrollable containing block).
  info.scroll_rect = converter.ToLogical(PhysicalRect(*constraining_bounds));
  info.scroll_limit_rect = std::nullopt;
  return info;
}

void OutOfFlowLayoutPart::ComputeInlineContainingBlocks(
    const HeapVector<LogicalOofPositionedNode>& candidates) {
  if (const FragmentedOofContainer* container =
          container_builder_.GetFragmentedOofContainer()) {
    // The containing block sizes are pre-computed and stored in
    // FragmentedOofContainer. If a non-atomic inline containing block is
    // block-fragmented, it's not possible to calculate the correct containing
    // block size at this point, in the middle of fragmented layout.
    const InlineContainingBlockMap& containing_block_map =
        container->GetInlineContainingBlockMap();
    if (containing_block_map.empty()) {
      return;
    }
    LogicalSize logical_size(container_builder_.Size().inline_size,
                             container->BlockSize());
    PhysicalSize physical_size =
        ToPhysicalSize(logical_size, GetConstraintSpace().GetWritingMode());
    AddInlineContainingBlockInfo(containing_block_map,
                                 default_containing_block_.writing_direction,
                                 physical_size);
    return;
  }

  InlineContainingBlockMap inline_container_fragments;

  for (auto& candidate : candidates) {
    if (candidate.HasEscapedContainingBlock()) {
      continue;
    }
    const LayoutInline* inline_container = candidate.InlineContainer();
    if (inline_container) {
      InlineContainingBlockGeometry inline_geometry = {};
      inline_geometry.relative_offset =
          candidate.InlineContainerInfo().RelativeOffset();
      inline_container_fragments.insert(inline_container, inline_geometry);
    }
  }

  if (inline_container_fragments.empty()) {
    return;
  }

  DCHECK(container_builder_.ItemsBuilder());

  LogicalSize container_builder_size = container_builder_.Size();
  PhysicalSize container_builder_physical_size = ToPhysicalSize(
      container_builder_size, GetConstraintSpace().GetWritingMode());
  container_builder_.ItemsBuilder()->ConvertToPhysical(
      container_builder_physical_size);

  // Fetch the inline start/end fragment geometry.
  ComputeInlineContainerGeometry(container_builder_,
                                 &inline_container_fragments);

  AddInlineContainingBlockInfo(inline_container_fragments,
                               default_containing_block_.writing_direction,
                               container_builder_physical_size);
}

void OutOfFlowLayoutPart::ComputeInlineContainingBlocksForFragmentainer(
    const HeapVector<LogicalOofNodeForFragmentation>& descendants) {
  DCHECK(!RuntimeEnabledFeatures::FragmentedOofInCbEnabled());
  struct InlineContainingBlockInfo {
    DISALLOW_NEW();

   public:
    InlineContainingBlockMap map;
    // The relative offset of the inline's containing block to the
    // fragmentation context root.
    LogicalOffset relative_offset;
    // The offset of the containing block relative to the fragmentation context
    // root (not including any relative offset).
    LogicalOffset offset_to_fragmentation_context;

    void Trace(Visitor* visitor) const { visitor->Trace(map); }
  };

  HeapHashMap<Member<const LayoutBox>, InlineContainingBlockInfo>
      inline_containing_blocks;

  // Collect the inline containers by shared containing block.
  for (auto& descendant : descendants) {
    if (const LayoutInline* inline_container = descendant.InlineContainer()) {
      DCHECK(descendant.containing_block.Fragment());
      const LayoutBox* containing_block = To<LayoutBox>(
          descendant.containing_block.Fragment()->GetLayoutObject());

      InlineContainingBlockGeometry inline_geometry = {};
      inline_geometry.relative_offset =
          descendant.InlineContainerInfo().RelativeOffset();
      auto it = inline_containing_blocks.find(containing_block);
      if (it != inline_containing_blocks.end()) {
        // insert() leaves any existing entry untouched, so the prior
        // Contains() guard was a redundant second lookup.
        it->value.map.insert(inline_container, inline_geometry);
        continue;
      }
      InlineContainingBlockMap inline_container_map;
      inline_container_map.insert(inline_container, inline_geometry);
      InlineContainingBlockInfo inline_info{
          std::move(inline_container_map),
          descendant.containing_block.RelativeOffset(),
          descendant.containing_block.Offset()};
      inline_containing_blocks.insert(containing_block, inline_info);
    }
  }

  for (auto& inline_containing_block : inline_containing_blocks) {
    const LayoutBox* containing_block = inline_containing_block.key;
    InlineContainingBlockInfo& inline_info = inline_containing_block.value;

    LogicalSize size(BoxInlineSize(*containing_block),
                     BoxTotalBlockSize(*containing_block));
    PhysicalSize container_builder_physical_size =
        ToPhysicalSize(size, containing_block->Style().GetWritingMode());

    // Fetch the inline start/end fragment geometry.
    ComputeInlineContainerGeometryForFragmentainer(
        containing_block, container_builder_physical_size, &inline_info.map);

    AddInlineContainingBlockInfo(
        inline_info.map, containing_block->Style().GetWritingDirection(),
        container_builder_physical_size, inline_info.relative_offset,
        inline_info.offset_to_fragmentation_context,
        /* adjust_for_fragmentation */ true);
  }
}

void OutOfFlowLayoutPart::AddInlineContainingBlockInfo(
    const InlineContainingBlockMap& inline_container_fragments,
    const WritingDirectionMode container_writing_direction,
    PhysicalSize container_builder_size,
    LogicalOffset containing_block_relative_offset,
    LogicalOffset containing_block_offset,
    bool adjust_for_fragmentation) {
  DCHECK(containing_block_relative_offset == LogicalOffset() ||
         !RuntimeEnabledFeatures::FragmentedOofInCbEnabled());
  DCHECK(containing_block_offset == LogicalOffset() ||
         !RuntimeEnabledFeatures::FragmentedOofInCbEnabled());
  DCHECK(!adjust_for_fragmentation ||
         !RuntimeEnabledFeatures::FragmentedOofInCbEnabled());

  // Transform the start/end fragments into a ContainingBlockInfo.
  for (const auto& block_info : inline_container_fragments) {
    DCHECK(block_info.value.has_value());
    const InlineContainingBlockGeometry& geometry = *block_info.value;

    // The calculation below determines the size of the inline containing block
    // rect.
    //
    // To perform this calculation we:
    // 1. Determine the start_offset "^", this is at the logical-start (wrt.
    //    default containing block), of the start fragment rect.
    // 2. Determine the end_offset "$", this is at the logical-end (wrt.
    //    default containing block), of the end  fragment rect.
    // 3. Determine the logical rectangle defined by these two offsets.
    //
    // Case 1a: Same direction, overlapping fragments.
    //      +---------------
    // ---> |^*****-------->
    //      +*----*---------
    //       *    *
    // ------*----*+
    // ----> *****$| --->
    // ------------+
    //
    // Case 1b: Different direction, overlapping fragments.
    //      +---------------
    // ---> ^******* <-----|
    //      *------*--------
    //      *      *
    // -----*------*
    // |<-- *******$ --->
    // ------------+
    //
    // Case 2a: Same direction, non-overlapping fragments.
    //             +--------
    // --------->  |^ ----->
    //             +*-------
    //              *
    // --------+    *
    // ------->|    $ --->
    // --------+
    //
    // Case 2b: Different direction, non-overlapping fragments.
    //             +--------
    // --------->  ^ <-----|
    //             *--------
    //             *
    // --------+   *
    // | <------   $  --->
    // --------+
    //
    // Note in cases [1a, 2a] we need to account for the inline borders of the
    // rectangles, where-as in [1b, 2b] we do not. This is handled by the
    // is_same_direction check(s).
    //
    // Note in cases [2a, 2b] we don't allow a "negative" containing block size,
    // we clamp negative sizes to zero.
    const ComputedStyle& inline_cb_style = block_info.key->Style();
    const WritingDirectionMode inline_writing_direction =
        inline_cb_style.GetWritingDirection();
    DCHECK_EQ(container_writing_direction.GetWritingMode(),
              inline_writing_direction.GetWritingMode());

    BoxStrut borders = ComputeBordersForInline(inline_cb_style);
    if (container_writing_direction.Direction() !=
        inline_writing_direction.Direction()) {
      // Ignore inline borders if the blocks are in opposite directions.
      borders.inline_start = borders.inline_end = LayoutUnit();
    }

    const WritingModeConverter converter(container_writing_direction,
                                         container_builder_size);

    // Step 1 - determine the start_offset.
    const PhysicalRect& start_rect = geometry.start_fragment_union_rect;
    LogicalOffset start_offset =
        converter.ToLogical(start_rect).offset + borders.StartOffset();

    // Step 2 - determine the end_offset.
    const PhysicalRect& end_rect = geometry.end_fragment_union_rect;
    LogicalOffset end_offset =
        converter.ToLogical(end_rect).EndOffset() - borders.EndOffset();

    // Step 3 - determine the logical rectangle.
    LogicalSize inline_cb_size =
        LogicalDelta(end_offset - start_offset).ClampNegativeToZero();

    if (adjust_for_fragmentation) {
      // When fragmenting, the containing block will not be associated with the
      // current builder. Thus, we need to adjust the start offset to take the
      // writing mode of the builder into account.
      PhysicalSize physical_size =
          ToPhysicalSize(inline_cb_size, GetConstraintSpace().GetWritingMode());
      const PhysicalOffset start_physical_offset =
          start_offset.ConvertToPhysical(container_writing_direction,
                                         container_builder_size, physical_size);
      start_offset =
          WritingModeConverter(GetConstraintSpace().GetWritingDirection(),
                               container_builder_size)
              .ToLogical(start_physical_offset, physical_size);
    }

    // Subtract out the inline relative offset, if set, so that it can be
    // applied after fragmentation is performed on the fragmentainer
    // descendants.
    DCHECK((containing_block_relative_offset == LogicalOffset() &&
            containing_block_offset == LogicalOffset()) ||
           container_builder_.IsBlockFragmentationContextRoot());
    LogicalOffset container_offset = start_offset - geometry.relative_offset;
    LogicalOffset post_layout_offset =
        containing_block_relative_offset + geometry.relative_offset;

    // The offset of the container is currently relative to the containing
    // block. Add the offset of the containng block to the fragmentation context
    // root so that it is relative to the fragmentation context root, instead.
    container_offset += containing_block_offset;

    containing_blocks_map_.insert(
        block_info.key.Get(),
        ContainingBlockInfo{
            inline_writing_direction,
            /* is_scroll_container */ false, geometry.is_hidden_due_to_layout,
            LogicalRect(container_offset, inline_cb_size),
            /* scroll_rect */ std::nullopt,
            /* scroll_limit_rect */ std::nullopt,
            /* scroll_direction */ LogicalBoxSides(false), post_layout_offset});
  }
}

void OutOfFlowLayoutPart::LayoutCandidates(
    const HeapVector<LogicalOofPositionedNode>& candidates) {
  if (!should_add_outer_fragmentainer_children_ ||
      GetConstraintSpace().IsInitialColumnBalancingPass()) {
    ComputeInlineContainingBlocks(candidates);
  }
  for (const LogicalOofPositionedNode& candidate : candidates) {
    LayoutBox* layout_box = candidate.Node().GetLayoutBox();
    if (!container_builder_.IsBlockFragmentationContextRoot()) {
      SaveStaticPositionOnPaintLayer(layout_box, candidate.StaticPosition());
    }
    const FragmentedOofPath* path = candidate.GetFragmentedOofPath();
    if (path || !IsContainingBlockForCandidate(candidate)) {
      // We either haven't bubbled to the containing block of the OOF yet, or we
      // are bubbling past it and are building a path down to it (which is
      // needed if the OOF participates in a fragmentation context).
      if (path) {
        // Add one more step to the path, on the way up to the outermost
        // fragmentation context root.
        bool is_outermost_fragmentation_context_root =
            container_builder_.IsBlockFragmentationContextRoot() &&
            !GetConstraintSpace().HasBlockFragmentation();
        if (!is_outermost_fragmentation_context_root) {
          path = MakeGarbageCollected<FragmentedOofPath>(Node(), *path);
          const_cast<LogicalOofPositionedNode&>(candidate).SetPath(path);
        }
      }
      container_builder_.AddOutOfFlowDescendant(candidate);
      continue;
    }
    if (should_add_outer_fragmentainer_children_) {
      DCHECK(!RuntimeEnabledFeatures::FragmentedOofInCbEnabled());
      container_builder_.SetHasOutOfFlowInFragmentainerSubtree(true);
      if (!GetConstraintSpace().IsInitialColumnBalancingPass()) {
        LogicalOofNodeForFragmentation fragmentainer_descendant(candidate);
        container_builder_.AdjustFragmentainerDescendant(
            fragmentainer_descendant);
        container_builder_.AdjustFixedposContainingBlockForInnerMulticols();
        container_builder_.AddOutOfFlowFragmentainerDescendant(
            fragmentainer_descendant);
        continue;
      }
    }

    bool is_inside_fragmentation_context =
        InvolvedInBlockFragmentation(container_builder_) &&
        RuntimeEnabledFeatures::FragmentedOofInCbEnabled();

    NodeInfo node_info = SetupNodeInfo(candidate);
    const OffsetInfo offset_info =
        CalculateOffset(node_info, is_inside_fragmentation_context);
    NodeToLayout node_to_layout(node_info, offset_info);

    const BlockBreakToken* break_token = node_info.break_token;
    if (GetConstraintSpace().HasKnownFragmentainerBlockSize() &&
        !IsBreakInside(break_token) &&
        RuntimeEnabledFeatures::FragmentedOofInCbEnabled()) {
      if (!break_token) {
        EstablishFragmentedOofPath(candidate, offset_info);
      }
      LayoutUnit space_left =
          FragmentainerSpaceLeft(container_builder_, /*is_for_children=*/true);
      LayoutUnit block_overflow = offset_info.offset.block_offset - space_left;
      if (block_overflow > LayoutUnit()) {
        // The block offset is past the end of this fragmentainer, so the OOF
        // needs to be pushed to a subsequent one. Supply the start
        // block-offset, so that the node keeps on breaking without creating any
        // fragments until we've reached the right start fragmentainer. Also
        // store any post-layout offset, such as relative positioning, but also
        // any hypothetically static inline-offset, which cannot be recomputed
        // in a subsequent fragmentainer, so we need to carry it with us.
        container_builder_.AddBreakBeforeOofChild(
            node_info.node, block_overflow,
            PostLayoutOffsetForBreakToken(node_to_layout));
        continue;
      }
    }

    const LayoutResult* result = LayoutOOFNode(node_to_layout);
    PhysicalBoxStrut physical_margins =
        offset_info.node_dimensions.margins.ConvertToPhysical(
            node_info.node.Style().GetWritingDirection());
    BoxStrut margins = physical_margins.ConvertToLogical(
        container_builder_.GetWritingDirection());
    LogicalOffset child_offset =
        offset_info.offset + node_info.base_container_info.post_layout_offset;
    container_builder_.AddResult(*result, child_offset, margins,
                                 /*relative_insets=*/std::nullopt,
                                 &candidate.InlineContainerInfo());
    container_builder_.SetHasOutOfFlowFragmentChild(true);
    if (GetConstraintSpace().IsInitialColumnBalancingPass()) {
      container_builder_.PropagateTallestUnbreakableBlockSize(
          result->TallestUnbreakableBlockSize());
    }

    if (container_builder_.RequiresContentBeforeBreaking() &&
        RuntimeEnabledFeatures::FragmentedOofInCbEnabled()) {
      LayoutUnit space_left =
          FragmentainerSpaceLeft(container_builder_, /*is_for_children=*/true);
      LayoutUnit block_size = BlockSizeForFragmentation(
          *result, container_builder_.GetWritingDirection());
      if (block_size > space_left) {
        // The OOF fragment overflows the fragmentainer, but this container has
        // a non-auto block-size which fits in the fragmentainer, which means
        // that the OOF fragment needs to stay here as well.
        container_builder_.SetIsBlockSizeForFragmentationClamped();
      }
    }

    const auto& fragment =
        To<PhysicalBoxFragment>(result->GetPhysicalFragment());
    if (const BlockBreakToken* outgoing_break_token =
            fragment.GetBreakToken()) {
      if (outgoing_break_token->IsRepeated() &&
          RuntimeEnabledFeatures::FragmentedOofInCbEnabled()) {
        DCHECK_EQ(container_builder_.GetBoxType(), PhysicalFragment::kPageArea);
        DCHECK(fragment.IsFixedPositioned());
        // Keep track of all repeated fixed-positioned boxes (pagination). When
        // we're done with all OOF descendants, and can tell whether this is
        // going to be the last page or not, we'll terminate them if it's the
        // last page. If we already know that there'll be more pages, though,
        // there's no need for this.
        if (!container_builder_.HasInsertedChildBreak()) {
          repeated_fixed_pos_boxes_.push_back(fragment.MutableOwnerLayoutBox());
        }
      }
    }

    // Sweep and lay out any candidates that might have been added as part of
    // laying out this child. This happens when achild has descendants that it
    // doesn't contain (typically fixed-positioned descendants).
    //
    // This needs to be done before handling layout siblings of this child, to
    // keep things in tree order, which is important for anchor positioning.
    HeapVector<LogicalOofPositionedNode> child_candidates;
    container_builder_.SwapOutOfFlowPositionedCandidates(&child_candidates);
    if (!child_candidates.empty()) {
      LayoutCandidates(child_candidates);
    }
  }

  DCHECK(!container_builder_.HasOutOfFlowPositionedCandidates());
}

void OutOfFlowLayoutPart::EstablishFragmentedOofPath(
    const LogicalOofPositionedNode& candidate,
    const OffsetInfo& offset_info) {
  // An OOF that participates in block fragmentation may have a fragmented
  // containing block, which means that its correct size may not yet be known.
  // Establish a FragmentedOofPath for every OOF in the fragmentation
  // context. If we need to re-layout because of incorrect containing block size
  // estimates, we'll do that, this time accompanied by a FragmentedOofContainer
  // structure, which, when present, will override OOF discovery in the tree, so
  // that they get placed at the correct start fragmentainer (they may be
  // discovered too late during in-flow layout), and use the correct containing
  // block size.
  DCHECK(RuntimeEnabledFeatures::FragmentedOofInCbEnabled());
  DCHECK(InvolvedInBlockFragmentation(container_builder_));
  DCHECK(!candidate.GetBreakToken());
  LayoutUnit previously_consumed_block_size;
  bool was_discovered_too_late = false;
  if (const BlockBreakToken* container_break_token =
          container_builder_.PreviousBreakToken()) {
    previously_consumed_block_size = container_break_token->ConsumedBlockSize();

    if (IsBreakInside(container_break_token)) {
      LayoutUnit offset_in_fragmentainer =
          GetConstraintSpace().FragmentainerOffset() +
          offset_info.offset.block_offset;
      // If the offset is negative beyond the start of the current
      // fragmentainer, and the containing block is fragmented, it means that
      // this OOF belongs in an earlier fragmentainer.
      was_discovered_too_late = offset_in_fragmentainer < LayoutUnit();
    }
  }

  LayoutUnit offset_in_containing_block;
  if (was_discovered_too_late) {
    offset_in_containing_block =
        previously_consumed_block_size + offset_info.offset.block_offset;
  } else {
    // Never start later than the fragmentainer where the OOF occurs
    // naturally. FIXME: Do we still need this?
    //
    // This would fail (freeze) when printing:
    // <div style="position:absolute; top:100vh;">
    //   <div style="position:absolute; top:100vh;"></div>
    // </div>
    offset_in_containing_block = previously_consumed_block_size;
  }

  LogicalOofPositionedNode descendant_with_path(candidate);
  const auto* info = MakeGarbageCollected<FragmentedOofInfo>(
      offset_in_containing_block,
      default_containing_block_.rect.size.block_size, was_discovered_too_late);
  const auto* path = MakeGarbageCollected<FragmentedOofPath>(Node(), *info);
  descendant_with_path.IncreaseStaticPositionOffset(
      LogicalOffset(LayoutUnit(), previously_consumed_block_size));
  descendant_with_path.SetPath(path);
  container_builder_.AddOutOfFlowDescendant(descendant_with_path);
}

void OutOfFlowLayoutPart::HandleMulticolsWithPendingOOFs(
    BoxFragmentBuilder* container_builder) {
  DCHECK(!RuntimeEnabledFeatures::FragmentedOofInCbEnabled());
  if (!container_builder->HasMulticolsWithPendingOOFs())
    return;

  FragmentBuilder::MulticolCollection multicols_handled;
  FragmentBuilder::MulticolCollection multicols_with_pending_oofs;
  container_builder->SwapMulticolsWithPendingOOFs(&multicols_with_pending_oofs);
  DCHECK(!multicols_with_pending_oofs.empty());

  while (!multicols_with_pending_oofs.empty()) {
    for (auto& multicol : multicols_with_pending_oofs) {
      DCHECK(!multicols_handled.Contains(multicol.key));
      LayoutOOFsInMulticol(BlockNode(multicol.key), multicol.value);
      multicols_handled.insert(multicol.key, multicol.value);
    }
    multicols_with_pending_oofs.clear();

    // Additional inner multicols may have been added while handling outer
    // ones. Add those that we haven't seen yet, and handle them.
    FragmentBuilder::MulticolCollection new_multicols;
    container_builder->SwapMulticolsWithPendingOOFs(&new_multicols);
    for (auto& multicol : new_multicols) {
      if (!multicols_handled.Contains(multicol.key)) {
        multicols_with_pending_oofs.insert(multicol.key, multicol.value);
      }
    }
  }
}

void OutOfFlowLayoutPart::LayoutOOFsInMulticol(
    const BlockNode& multicol,
    const MulticolWithPendingOofs<LogicalOffset>* multicol_info) {
  DCHECK(!RuntimeEnabledFeatures::FragmentedOofInCbEnabled());
  HeapVector<LogicalOofNodeForFragmentation> oof_nodes_to_layout;
  ClearCollectionScope<HeapVector<LogicalOofNodeForFragmentation>>
      oof_nodes_scope(&oof_nodes_to_layout);
  HeapVector<MulticolChildInfo> multicol_children;
  ClearCollectionScope<HeapVector<MulticolChildInfo>> multicol_scope(
      &multicol_children);

  const BlockBreakToken* current_column_break_token = nullptr;
  const BlockBreakToken* previous_multicol_break_token = nullptr;

  LayoutUnit column_inline_progression = kIndefiniteSize;
  LogicalOffset multicol_offset = multicol_info->multicol_offset;

  // Create a simplified container builder for multicol children. It cannot be
  // used to generate a fragment (since no size has been set, for one), but is
  // suitable for holding child fragmentainers while we're cloning them.
  ConstraintSpace limited_multicol_constraint_space =
      CreateConstraintSpaceForMulticol(multicol);
  FragmentGeometry limited_fragment_geometry = CalculateInitialFragmentGeometry(
      limited_multicol_constraint_space, multicol, /* break_token */ nullptr);
  BoxFragmentBuilder limited_multicol_container_builder =
      CreateContainerBuilderForMulticol(multicol,
                                        limited_multicol_constraint_space,
                                        limited_fragment_geometry);
  // The block size that we set on the multicol builder doesn't matter since
  // we only care about the size of the fragmentainer children when laying out
  // the remaining OOFs.
  limited_multicol_container_builder.SetFragmentsTotalBlockSize(LayoutUnit());

  WritingDirectionMode writing_direction =
      multicol.Style().GetWritingDirection();
  const PhysicalBoxFragment* last_fragment_with_fragmentainer = nullptr;

  // Accumulate all of the pending OOF positioned nodes that are stored inside
  // |multicol|.
  for (auto& multicol_fragment : multicol.GetLayoutBox()->PhysicalFragments()) {
    const auto* multicol_box_fragment =
        To<PhysicalBoxFragment>(&multicol_fragment);

    const ComputedStyle& style = multicol_box_fragment->Style();
    const WritingModeConverter converter(writing_direction,
                                         multicol_box_fragment->Size());
    wtf_size_t current_column_index = kNotFound;

    if (column_inline_progression == kIndefiniteSize) {
      // TODO(almaher): This should eventually include scrollbar, as well.
      BoxStrut border_padding =
          multicol_box_fragment->Borders().ConvertToLogical(writing_direction) +
          multicol_box_fragment->Padding().ConvertToLogical(writing_direction);
      LayoutUnit available_inline_size =
          ToLogicalSize(multicol_box_fragment->Size(),
                        writing_direction.GetWritingMode())
              .inline_size -
          border_padding.InlineSum();
      column_inline_progression =
          ColumnInlineProgression(style, available_inline_size);
    }

    // Collect the children of the multicol fragments.
    for (auto& child :
         multicol_box_fragment->GetMutableChildrenForOutOfFlow().Children()) {
      const auto* fragment = child.get();
      LogicalOffset offset =
          converter.ToLogical(child.Offset(), fragment->Size());
      BoxStrut margins;
      if (fragment->IsFragmentainerBox()) {
        current_column_break_token =
            To<BlockBreakToken>(fragment->GetBreakToken());
        current_column_index = multicol_children.size();
        last_fragment_with_fragmentainer = multicol_box_fragment;
      } else {
        DCHECK(fragment->IsCSSBox());
        margins = To<PhysicalBoxFragment>(fragment)->Margins().ConvertToLogical(
            writing_direction);
      }

      limited_multicol_container_builder.AddChild(*fragment, offset, margins);
      multicol_children.emplace_back(MulticolChildInfo());
    }

    // If a column fragment is updated with OOF children, we may need to update
    // the reference to its break token in its parent's break token. There
    // should be at most one column break token per parent break token
    // (representing the last column laid out in that fragment). Thus, search
    // for |current_column_break_token| in |multicol_box_fragment|'s list of
    // child break tokens and update the stored MulticolChildInfo if found.
    const BlockBreakToken* break_token = multicol_box_fragment->GetBreakToken();
    if (current_column_index != kNotFound && break_token &&
        break_token->ChildBreakTokens().size()) {
      // If there is a column break token, it will be the last item in its
      // parent's list of break tokens.
      const auto children = break_token->ChildBreakTokens();
      const BlockBreakToken* child_token =
          To<BlockBreakToken>(children[children.size() - 1].Get());
      if (child_token == current_column_break_token) {
        MulticolChildInfo& child_info = multicol_children[current_column_index];
        child_info.parent_break_token = break_token;
      }
    }

    // Convert the OOF fragmentainer descendants to the logical coordinate space
    // and store the resulting nodes inside |oof_nodes_to_layout|.
    HeapVector<LogicalOofNodeForFragmentation> oof_fragmentainer_descendants;
    limited_multicol_container_builder.SwapOutOfFlowFragmentainerDescendants(
        &oof_fragmentainer_descendants);
    for (const auto& descendant : oof_fragmentainer_descendants) {
      if (oof_nodes_to_layout.empty() &&
          multicol_info->fixedpos_containing_block.Fragment() &&
          previous_multicol_break_token) {
        // At this point, the multicol offset is the offset from the fixedpos
        // containing block to the first multicol fragment holding OOF
        // fragmentainer descendants. Update this offset such that it is the
        // offset from the fixedpos containing block to the top of the first
        // multicol fragment.
        multicol_offset.block_offset -=
            previous_multicol_break_token->ConsumedBlockSize();
      }

      // If the containing block is not set, that means that the inner multicol
      // was its containing block, and the OOF will be laid out elsewhere. Also
      // skip descendants whose containing block is a column spanner, because
      // those need to be laid out further up in the tree.
      if (!descendant.containing_block.Fragment() ||
          descendant.containing_block.IsInsideColumnSpanner()) {
        continue;
      }
      oof_nodes_to_layout.push_back(descendant);
    }
    previous_multicol_break_token = break_token;
  }
  // When an OOF's CB is a spanner (or a descendant of a spanner), we will lay
  // out the OOF at the next fragmentation context root ancestor. As such, we
  // remove any such OOF nodes from the nearest multicol's list of OOF
  // descendants during OOF node propagation, which may cause
  // |oof_nodes_to_layout| to be empty. Return early if this is the case.
  if (oof_nodes_to_layout.empty())
    return;

  DCHECK(!limited_multicol_container_builder
              .HasOutOfFlowFragmentainerDescendants());

  // Any candidates in the children of the inner multicol have already been
  // propagated properly when the inner multicol was laid out.
  //
  // During layout of the OOF positioned descendants, which is about to take
  // place, new candidates may be discovered (when there's a fixedpos inside an
  // abspos, for instance), that will be transferred to the actual fragment
  // builder further below.
  limited_multicol_container_builder.ClearOutOfFlowPositionedCandidates();

  wtf_size_t old_fragment_count =
      limited_multicol_container_builder.Children().size();

  LogicalOffset fragmentainer_progression(column_inline_progression,
                                          LayoutUnit());

  // Layout the OOF positioned elements inside the inner multicol.
  OutOfFlowLayoutPart inner_part(&limited_multicol_container_builder);
  inner_part.LayoutFragmentainerDescendants(
      &oof_nodes_to_layout, fragmentainer_progression,
      multicol_info->fixedpos_containing_block.Fragment(), &multicol_children);

  wtf_size_t new_fragment_count =
      limited_multicol_container_builder.Children().size();

  if (old_fragment_count != new_fragment_count) {
    DCHECK_GT(new_fragment_count, old_fragment_count);
    // We created additional fragmentainers to hold OOFs, and this is in a
    // nested fragmentation context. This means that the multicol fragment has
    // already been created, and we will therefore need to replace one of those
    // fragments. Locate the last multicol container fragment that already has
    // fragmentainers, and append all new fragmentainers there. Note that this
    // means that we may end up with more inner fragmentainers than what we
    // actually have room for (so that they'll overflow in the inline
    // direction), because we don't attempt to put fragmentainers into
    // additional multicol fragments in outer fragmentainers. This is an
    // implementation limitation which we can hopefully live with.
    DCHECK(last_fragment_with_fragmentainer);
    LayoutBox& box = *last_fragment_with_fragmentainer->MutableOwnerLayoutBox();
    wtf_size_t fragment_count = box.PhysicalFragmentCount();
    DCHECK_GE(fragment_count, 1u);
    const LayoutResult* old_result = nullptr;
    wtf_size_t fragment_idx = fragment_count - 1;
    do {
      old_result = box.GetLayoutResult(fragment_idx);
      if (&old_result->GetPhysicalFragment() ==
          last_fragment_with_fragmentainer) {
        break;
      }
      DCHECK_GT(fragment_idx, 0u);
      fragment_idx--;
    } while (true);

    // We have located the right multicol container fragment to update.
    const auto& existing_fragment =
        To<PhysicalBoxFragment>(old_result->GetPhysicalFragment());
    WritingModeConverter converter(
        existing_fragment.Style().GetWritingDirection(),
        existing_fragment.Size());
    LayoutUnit additional_column_block_size;

    // Append the new fragmentainers to the multicol container fragment.
    auto fragment_mutator = existing_fragment.GetMutableForOofFragmentation();
    for (wtf_size_t i = old_fragment_count; i < new_fragment_count; i++) {
      const LogicalFragmentLink& child =
          limited_multicol_container_builder.Children()[i];
      fragment_mutator.AddChildFragmentainer(
          *To<PhysicalBoxFragment>(child.get()), child.offset);
      additional_column_block_size +=
          converter.ToLogical(child.fragment->Size()).block_size;
    }
    fragment_mutator.UpdateOverflow();
  }

  // Any descendants should have been handled in
  // LayoutFragmentainerDescendants(). However, if there were any candidates
  // found, pass them back to |container_builder_| so they can continue
  // propagating up the tree.
  DCHECK(
      !limited_multicol_container_builder.HasOutOfFlowPositionedDescendants());
  DCHECK(!limited_multicol_container_builder
              .HasOutOfFlowFragmentainerDescendants());
  limited_multicol_container_builder.TransferOutOfFlowCandidates(
      &container_builder_, multicol_offset, multicol_info);

  // Add any inner multicols with OOF descendants that may have propagated up
  // while laying out the direct OOF descendants of the current multicol.
  FragmentBuilder::MulticolCollection multicols_with_pending_oofs;
  limited_multicol_container_builder.SwapMulticolsWithPendingOOFs(
      &multicols_with_pending_oofs);
  for (auto& descendant : multicols_with_pending_oofs) {
    container_builder_.AddMulticolWithPendingOOFs(BlockNode(descendant.key),
                                                  descendant.value);
  }
}

void OutOfFlowLayoutPart::LayoutFragmentainerDescendants(
    HeapVector<LogicalOofNodeForFragmentation>* descendants,
    LogicalOffset fragmentainer_progression,
    bool outer_context_has_fixedpos_container,
    HeapVector<MulticolChildInfo>* multicol_children) {
  DCHECK(!RuntimeEnabledFeatures::FragmentedOofInCbEnabled());
  multicol_children_ = multicol_children;
  outer_context_has_fixedpos_container_ = outer_context_has_fixedpos_container;
  DCHECK(multicol_children_ || !outer_context_has_fixedpos_container_);

  HeapVector<HeapVector<NodeToLayout>> descendants_to_layout;
  ClearCollectionScope<HeapVector<HeapVector<NodeToLayout>>>
      descendants_to_layout_scope(&descendants_to_layout);

  // List of repeated fixed-positioned elements. Elements will be added as they
  // are discovered (which might not happen in the first iteration, if they are
  // nested inside another OOFs).
  HeapVector<NodeToLayout> repeated_fixedpos_descendants;
  ClearCollectionScope<HeapVector<NodeToLayout>>
      repeated_fixedpos_descendants_scope(&repeated_fixedpos_descendants);

  // The fragmentainer index at which we have to resume repetition of
  // fixed-positioned elements, if additional fragmentainers are added. We'll
  // add repeated elements to every fragmentainer that exists, but if there's a
  // nested OOF that triggers creation of additional fragmentainers, we'll need
  // to add the fixed-positioned elements to those as well.
  wtf_size_t previous_repeaded_fixedpos_resume_idx = kNotFound;

  while (!descendants->empty()) {
    ComputeInlineContainingBlocksForFragmentainer(*descendants);

    // If there are anchors, the objects containing them need to be laid out
    // before proceeding to successors (since they may have references to such
    // anchors). This loop chunks `descendants` if there are OOFs containing
    // anchors. Each time we encounter an OOF that is an anchor and/or has
    // anchors inside, we need to lay out all the OOFs we have gathered so far,
    // before resuming with any remaining OOFs following it.
    base::span<LogicalOofNodeForFragmentation> descendants_span =
        base::span(*descendants);
    for (;;) {
      bool has_new_descendants_span = false;

      // Sort the descendants by fragmentainer index in |descendants_to_layout|.
      // This will ensure that the descendants are laid out in the correct
      // order.
      DCHECK(!descendants_span.empty());
      for (size_t i = 0;
           i < descendants_span.size() && !has_new_descendants_span; ++i) {
        auto& descendant = descendants_span[i];
        if (GetFragmentainerType() == kFragmentColumn) {
          auto* containing_block = To<LayoutBox>(
              descendant.containing_block.Fragment()->GetLayoutObject());
          DCHECK(containing_block);

          // We may try to lay out an OOF once we reach a column spanner or when
          // column balancing. However, if the containing block has not finished
          // layout, we should wait to lay out the OOF in case its position is
          // dependent on its containing block's final size.
          if (containing_block->PhysicalFragments().back().GetBreakToken()) {
            delayed_descendants_.push_back(descendant);
            continue;
          }
        }

        // An OOF that is or contains anchors needs to be laid out right away,
        // so that these anchors are visible to successors.
        //
        // Do this only when needed, to avoid rebuilding fragmentainers more
        // times than necessary.
        if (descendant.Node().MayContainAnchor()) {
          // This OOF is an achor and/or has anchors inside. Lay out the OOFs
          // that we've collected so far, then resume collecting OOFs
          // afterwards, if there are any left.
          descendants_span = descendants_span.subspan(i + 1);
          has_new_descendants_span = !descendants_span.empty();
        }

        NodeInfo node_info = SetupNodeInfo(descendant);
        NodeToLayout node_to_layout(
            node_info,
            CalculateOffset(node_info,
                            /*is_inside_fragmentation_context=*/true),
            descendant.containing_block.Fragment());
        node_to_layout.offset_info.original_offset =
            node_to_layout.offset_info.offset;

        // Determine in which fragmentainer this OOF element will start its
        // layout and adjust the offset to be relative to that fragmentainer.
        wtf_size_t start_index = 0;
        ComputeStartFragmentIndexAndRelativeOffset(
            node_info.default_writing_direction.GetWritingMode(),
            node_to_layout.offset_info.node_dimensions.size.block_size,
            node_info.containing_block.ClippedContainerBlockOffset(),
            &start_index, &node_to_layout.offset_info.offset);
        if (start_index >= descendants_to_layout.size())
          descendants_to_layout.resize(start_index + 1);
        descendants_to_layout[start_index].emplace_back(node_to_layout);
      }

      HeapVector<NodeToLayout> fragmented_descendants;
      ClearCollectionScope<HeapVector<NodeToLayout>>
          fragmented_descendants_scope(&fragmented_descendants);
      fragmentainer_consumed_block_size_ = LayoutUnit();

      // Even if all OOFs are done creating fragments, we need to create enough
      // fragmentainers to encompass all monolithic overflow when printing.
      LayoutUnit monolithic_overflow;

      // Set to true if an OOF inside a fragmentainer breaks. This does not
      // include repeated fixed-positioned elements.
      bool last_fragmentainer_has_break_inside = false;

      // Layout the OOF descendants in order of fragmentainer index.
      for (wtf_size_t index = 0; index < descendants_to_layout.size();
           index++) {
        const PhysicalBoxFragment* fragment = nullptr;
        if (index < ChildCount()) {
          fragment = &GetChildFragment(index);
        } else if (column_balancing_info_) {
          column_balancing_info_->num_new_columns++;
        }

        // Skip over any column spanners.
        if (!fragment || fragment->IsFragmentainerBox()) {
          HeapVector<NodeToLayout>& pending_descendants =
              descendants_to_layout[index];

          if (!repeated_fixedpos_descendants.empty() &&
              index == previous_repeaded_fixedpos_resume_idx) {
            // This is a new fragmentainer, and we had previously added repeated
            // fixed-positioned elements to all preceding fragmentainers (in a
            // previous iteration; this may happen when there are nested OOFs).
            // We now need to make sure that we add the repeated
            // fixed-positioned elements to all new fragmentainers as well.
            fragmented_descendants.PrependVector(repeated_fixedpos_descendants);
            // We need to clear the vector, since we'll find and re-add all the
            // repeated elements (both these, and any new ones discovered) in
            // fragmented_descendants when we're done with the current loop.
            repeated_fixedpos_descendants.clear();
          }

          bool has_oofs_in_later_fragmentainer =
              index + 1 < descendants_to_layout.size();
          last_fragmentainer_has_break_inside = false;
          LayoutOOFsInFragmentainer(
              pending_descendants, index, fragmentainer_progression,
              has_oofs_in_later_fragmentainer, &monolithic_overflow,
              &last_fragmentainer_has_break_inside, &fragmented_descendants);

          // Retrieve the updated or newly added fragmentainer, and add its
          // block contribution to the consumed block size. Skip this if we are
          // column balancing, though, since this is only needed when adding
          // OOFs to the builder in the true layout pass.
          if (!column_balancing_info_) {
            fragment = &GetChildFragment(index);
            fragmentainer_consumed_block_size_ +=
                ToLogicalSize(fragment->Size(),
                              container_builder_.Style().GetWritingMode())
                    .block_size;
          }
        }

        // Extend |descendants_to_layout| if an OOF element fragments into a
        // fragmentainer at an index that does not yet exist in
        // |descendants_to_layout|. We also need to do this if there's
        // monolithic overflow (when printing), so that there are enough
        // fragmentainers to paint the overflow. At the same time we need to
        // make sure that repeated fixed-positioned elements don't trigger
        // creation of additional fragmentainers on their own (since they'd just
        // repeat forever).
        if (index == descendants_to_layout.size() - 1 &&
            (last_fragmentainer_has_break_inside ||
             monolithic_overflow > LayoutUnit() ||
             (!fragmented_descendants.empty() && index + 1 < ChildCount()))) {
          descendants_to_layout.resize(index + 2);
        }
      }

      if (!fragmented_descendants.empty()) {
        // We have repeated fixed-positioned elements. If we add more
        // fragmentainers in the next iteration (because of nested OOFs), we
        // need to resume those when a new fragmentainer is added.
        DCHECK(Node().IsPaginatedRoot());
        DCHECK(previous_repeaded_fixedpos_resume_idx == kNotFound ||
               previous_repeaded_fixedpos_resume_idx <=
                   descendants_to_layout.size());
        previous_repeaded_fixedpos_resume_idx = descendants_to_layout.size();

        // Add all repeated fixed-positioned elements to a list that we'll
        // consume if we add more fragmentainers in a subsequent iteration
        // (because of nested OOFs), so that we keep on generating fragments for
        // the repeated fixed-positioned elements in the new fragmentainers as
        // well.
        repeated_fixedpos_descendants.append_range(fragmented_descendants);
      }
      descendants_to_layout.Shrink(0);

      if (!has_new_descendants_span)
        break;
    }

    // Sweep any descendants that might have been bubbled up from the fragment
    // to the |container_builder_|. This happens when we have nested absolute
    // position elements.
    //
    // Don't do this if we are in a column balancing pass, though, since we
    // won't propagate OOF info of nested OOFs in this case. Any OOFs already
    // added to the builder should remain there so that they can be handled
    // later.
    descendants->Shrink(0);
    if (!column_balancing_info_)
      container_builder_.SwapOutOfFlowFragmentainerDescendants(descendants);
  }

  if (Node().IsPaginatedRoot()) {
    // Finish repeated fixed-positioned elements.
    for (const NodeToLayout& node_to_layout : repeated_fixedpos_descendants) {
      const BlockNode& node = node_to_layout.node_info.node;
      DCHECK_EQ(node.Style().GetPosition(), EPosition::kFixed);
      node.FinishRepeatableRoot();
    }
  } else {
    DCHECK(repeated_fixedpos_descendants.empty());
  }
}

AnchorEvaluatorImpl OutOfFlowLayoutPart::CreateAnchorEvaluator(
    const ContainingBlockInfo& container_info,
    const BlockNode& candidate,
    bool is_inside_fragmentation_context) const {
  const LayoutObject* implicit_anchor = nullptr;
  const LayoutBox& candidate_layout_box = *candidate.GetLayoutBox();
  if (const Element* element =
          DynamicTo<Element>(candidate_layout_box.GetNode())) {
    if (const Element* implicit_anchor_element =
            element->ImplicitAnchorElement()) {
      implicit_anchor = implicit_anchor_element->GetLayoutObject();
    }
  }

  LogicalSize container_size = container_builder_.SizeForAnchorQueries();
  LogicalRect container_rect = container_info.rect;
  std::optional<LogicalRect> scroll_rect = container_info.scroll_rect;

  const AnchorMap* anchor_map = nullptr;
  const LayoutObject* containing_block = nullptr;
  const LayoutObject* actual_containing_block = nullptr;
  const GridLayoutData* grid_layout_data = nullptr;
  if (is_inside_fragmentation_context &&
      !RuntimeEnabledFeatures::FragmentedOofInCbEnabled()) {
    // The containing block of the OOF is part of the fragmentation context
    // established by this container. Imagine that fragmentainers are stitched
    // together, for the purpose of calculating the bounding box of anchors.
    // This is similar to how OOF insets are treated, and this is why we have to
    // do the same here, in order to resolve `anchor()` correctly.
    DCHECK(container_builder_.IsBlockFragmentationContextRoot());
    wtf_size_t child_count = ChildCount();

    // First calculate the size of all the fragmentainers stitched together.
    // This is needed in order to convert between physical and logical values.
    // Note that we only need the block-size. Let's not calculate a bogus
    // inline-size (the inline-size may not be uniform across all
    // fragmentainers).
    LogicalSize stitched_container_size;
    for (wtf_size_t idx = 0; idx < child_count; idx++) {
      const PhysicalBoxFragment& fragment = GetChildFragment(idx);
      if (!fragment.IsFragmentainerBox()) {
        continue;
      }
      LogicalFragment logical_fragment(container_info.writing_direction,
                                       fragment);
      stitched_container_size.block_size += logical_fragment.BlockSize();
    }

    // Update our container-size now that we know it.
    container_size = stitched_container_size;

    // Scrollable containers are monolithic, so don't have a `scroll_rect`.
    scroll_rect = std::nullopt;

    // Then propagate all descendant anchors to a temporary AnchorMap,
    // that will be used in place of the AnchorMap of the builder
    // (which is in the visual coordinate space, which would be wrong here,
    // since this OOF is containined within the fragmentation context).
    AnchorMap* stitched_anchor_map = nullptr;
    LogicalOffset stitched_offset;
    for (wtf_size_t idx = 0; idx < child_count; idx++) {
      const PhysicalBoxFragment& fragment = GetChildFragment(idx);
      if (!fragment.IsFragmentainerBox()) {
        // Non-fragmentainers, such as column spanners, are not part of the
        // fragmentation context, and must therefore be ignored here.
        continue;
      }

      AnchorMap::SetOptions options =
          container_builder_.AnchorOptionsForChild(fragment);

      const LayoutObject* container_object =
          container_builder_.GetLayoutObject();
      CHECK(container_object);
      WritingDirectionMode writing_direction =
          container_object->Style().GetWritingDirection();

      FragmentBuilder::PropagateChildAnchors(
          fragment, stitched_offset, *container_object, writing_direction,
          stitched_container_size, options, &stitched_anchor_map);
      if (const auto* break_token =
              To<BlockBreakToken>(fragment.GetBreakToken())) {
        stitched_offset.block_offset = break_token->ConsumedBlockSize();
      }
    }
    anchor_map = stitched_anchor_map;
    actual_containing_block = candidate_layout_box.Container();
    containing_block = candidate_layout_box.Container();
  } else {
    anchor_map = container_builder_.GetAnchorMap();
    containing_block = Node().GetLayoutBox();
    grid_layout_data = container_builder_.GetGridLayoutData();
  }

  return AnchorEvaluatorImpl(candidate_layout_box, anchor_map, implicit_anchor,
                             containing_block, actual_containing_block,
                             grid_layout_data, container_info.writing_direction,
                             container_size, container_rect, scroll_rect);
}

OutOfFlowLayoutPart::NodeInfo OutOfFlowLayoutPart::SetupNodeInfo(
    const LogicalOofPositionedNode& oof_node) {
  BlockNode node = oof_node.Node();
  const PhysicalFragment* containing_block_fragment =
      oof_node.IsForFragmentation()
          ? To<LogicalOofNodeForFragmentation>(oof_node)
                .containing_block.Fragment()
          : nullptr;

#if DCHECK_IS_ON()
  const LayoutObject* container =
      containing_block_fragment ? containing_block_fragment->GetLayoutObject()
                                : container_builder_.GetLayoutObject();

  if (container) {
    DCHECK_EQ(container, node.GetLayoutBox()->ContainingBox());
  } else {
    // If there's no layout object associated, the containing fragment should be
    // a page, and the containing block of the node should be the LayoutView.
    DCHECK_EQ(containing_block_fragment->GetBoxType(),
              PhysicalFragment::kPageArea);
    DCHECK_EQ(node.GetLayoutBox()->ContainingBox(),
              node.GetLayoutBox()->View());
  }
#endif

  const ContainingBlockInfo base_container_info =
      GetContainingBlockInfo(oof_node);

  OofContainingBlock<LogicalOffset> containing_block;
  OofContainingBlock<LogicalOffset> fixedpos_containing_block;
  OofInlineContainer<LogicalOffset> fixedpos_inline_container;
  if (containing_block_fragment) {
    containing_block =
        To<LogicalOofNodeForFragmentation>(oof_node).containing_block;
    fixedpos_containing_block =
        To<LogicalOofNodeForFragmentation>(oof_node).fixedpos_containing_block;
    fixedpos_inline_container =
        To<LogicalOofNodeForFragmentation>(oof_node).fixedpos_inline_container;
  }

  return NodeInfo(node, oof_node.StaticPosition(), base_container_info,
                  GetConstraintSpace().GetWritingDirection(),
                  /* is_fragmentainer_descendant */ containing_block_fragment,
                  containing_block, fixedpos_containing_block,
                  fixedpos_inline_container, oof_node.GetBreakToken(),
                  oof_node.RequiresContentBeforeBreaking());
}

const LayoutResult* OutOfFlowLayoutPart::LayoutOOFNode(
    NodeToLayout& oof_node_to_layout,
    const ConstraintSpace* fragmentainer_constraint_space,
    bool is_last_fragmentainer_so_far) {
  const GCedHeapHashSet<Member<Element>>* past_display_lock_elements = nullptr;
  if (auto* box = oof_node_to_layout.node_info.node.GetLayoutBox()) {
    past_display_lock_elements = box->DisplayLocksAffectedByAnchors();
  }

  const NodeInfo& node_info = oof_node_to_layout.node_info;
  OffsetInfo& offset_info = oof_node_to_layout.offset_info;

  BoxStrut scrollbars_before = ComputeScrollbarsForNonAnonymous(node_info.node);
  const LayoutResult* layout_result =
      Layout(oof_node_to_layout, fragmentainer_constraint_space,
             is_last_fragmentainer_so_far);

  // Since out-of-flow positioning sets up a constraint space with fixed
  // inline-size, the regular layout code (|BlockNode::Layout()|) cannot
  // re-layout if it discovers that a scrollbar was added or removed. Handle
  // that situation here. E.g. when scrollbars appear on descendants, or this
  // is the first layout because block-sizes were computed without layout. The
  // assumption is that if intrinsic logical widths are dirty after layout, AND
  // its inline-size depends on the intrinsic logical widths, it means that
  // scrollbars appeared or disappeared.
  if (node_info.node.GetLayoutBox()->IntrinsicLogicalWidthsDirty() &&
      offset_info.inline_size_depends_on_min_max_sizes) {
    WritingDirectionMode writing_mode_direction =
        node_info.node.Style().GetWritingDirection();
    bool freeze_horizontal = false, freeze_vertical = false;
    BoxStrut scrollbars_after =
        ComputeScrollbarsForNonAnonymous(node_info.node);
    bool ignore_first_inline_freeze =
        scrollbars_after.InlineSum() && scrollbars_after.BlockSum();
    // If we're in a measure pass, freeze both scrollbars right away, to avoid
    // quadratic time complexity for deeply nested flexboxes.
    if (GetConstraintSpace().CacheSlot() == LayoutResultCacheSlot::kMeasure) {
      freeze_horizontal = freeze_vertical = true;
      ignore_first_inline_freeze = false;
    }
    do {
      // Freeze any scrollbars that appeared, and relayout. Repeat until both
      // have appeared, or until the scrollbar situation doesn't change,
      // whichever comes first.
      AddScrollbarFreeze(scrollbars_before, scrollbars_after,
                         writing_mode_direction, &freeze_horizontal,
                         &freeze_vertical);
      if (ignore_first_inline_freeze) {
        ignore_first_inline_freeze = false;
        // We allow to remove the inline-direction scrollbar only once
        // because the box might have unnecessary scrollbar due to
        // SetIsFixedInlineSize(true).
        if (writing_mode_direction.IsHorizontal())
          freeze_horizontal = false;
        else
          freeze_vertical = false;
      }
      scrollbars_before = scrollbars_after;
      PaintLayerScrollableArea::FreezeScrollbarsRootScope freezer(
          *node_info.node.GetLayoutBox(), freeze_horizontal, freeze_vertical);

      if (!IsBreakInside(node_info.break_token)) {
        // The offset itself does not need to be recalculated. However, the
        // |node_dimensions| and |initial_layout_result| may need to be updated,
        // so recompute the OffsetInfo.
        //
        // Only do this if we're currently building the first fragment of the
        // OOF. If we're resuming after a fragmentainer break, we can't update
        // our intrinsic inline-size. First of all, the intrinsic inline-size
        // should be the same across all fragments [1], and besides, this
        // operation would lead to performing a non-fragmented layout pass (to
        // measure intrinsic block-size; see IntrinsicBlockSizeFunc in
        // ComputeOutOfFlowBlockDimensions()), which in turn would overwrite the
        // result of the first fragment entry in LayoutBox without a break
        // token, causing major confusion everywhere.
        //
        // [1] https://drafts.csswg.org/css-break/#varying-size-boxes
        bool is_inside_fragmentation_context =
            (RuntimeEnabledFeatures::FragmentedOofInCbEnabled() &&
             GetConstraintSpace().HasBlockFragmentation()) ||
            fragmentainer_constraint_space;
        offset_info =
            CalculateOffset(node_info, is_inside_fragmentation_context);
      }

      layout_result = Layout(oof_node_to_layout, fragmentainer_constraint_space,
                             is_last_fragmentainer_so_far);

      scrollbars_after = ComputeScrollbarsForNonAnonymous(node_info.node);
      DCHECK(!freeze_horizontal || !freeze_vertical ||
             scrollbars_after == scrollbars_before);
    } while (scrollbars_after != scrollbars_before);
  }

  auto& state = oof_node_to_layout.node_info.node.GetLayoutBox()
                    ->GetDocument()
                    .GetDisplayLockDocumentState();

  if (state.DisplayLockCount() >
      state.DisplayLockBlockingAllActivationCount()) {
    if (auto* box = oof_node_to_layout.node_info.node.GetLayoutBox()) {
      box->NotifyContainingDisplayLocksForAnchorPositioning(
          past_display_lock_elements,
          offset_info.display_locks_affected_by_anchors);
    }
  }

  return layout_result;
}

namespace {

// The spec says:
// "Implementations may choose to impose an implementation-defined limit on the
// length of position fallbacks lists, to limit the amount of excess layout work
// that may be required. This limit must be at least five."
// The "+1" is because the first attempt is without anything from the position
// fallbacks list applied.
constexpr unsigned kMaxTryAttempts = 5 + 1;

// When considering multiple candidate styles (i.e. position-try-fallbacks),
// we keep track of each successful placement as a NonOverflowingCandidate.
// These candidates are then sorted according to the specified
// position-try-order.
//
// https://drafts.csswg.org/css-anchor-position-1/#position-try-order-property
struct NonOverflowingCandidate {
  DISALLOW_NEW();

 public:
  // The index into the position-try-fallbacks list that generated this
  // NonOverflowingCandidate. A value of nullopt means the regular styles
  // (without any position-try-fallback applied) generated the object.
  std::optional<wtf_size_t> try_fallback_index;
  // The result of TryCalculateOffset.
  OutOfFlowLayoutPart::OffsetInfo offset_info;
  NonOverflowingScrollRange non_overflowing_range;

  void Trace(Visitor* visitor) const {
    visitor->Trace(offset_info);
    visitor->Trace(non_overflowing_range);
  }
};

EPositionTryOrder ToPhysicalPositionTryOrder(
    EPositionTryOrder position_try_order,
    WritingDirectionMode writing_direction) {
  switch (position_try_order) {
    case EPositionTryOrder::kNormal:
    case EPositionTryOrder::kMostWidth:
    case EPositionTryOrder::kMostHeight:
      return position_try_order;
    case EPositionTryOrder::kMostBlockSize:
      return writing_direction.IsHorizontal() ? EPositionTryOrder::kMostHeight
                                              : EPositionTryOrder::kMostWidth;
    case EPositionTryOrder::kMostInlineSize:
      return writing_direction.IsHorizontal() ? EPositionTryOrder::kMostWidth
                                              : EPositionTryOrder::kMostHeight;
  }
}

// Sorts `candidates` according to `position_try_order`, such that the correct
// candidate is at candidates.front().
void SortNonOverflowingCandidates(
    EPositionTryOrder position_try_order,
    WritingDirectionMode writing_direction,
    HeapVector<NonOverflowingCandidate, kMaxTryAttempts>& candidates) {
  const EPositionTryOrder physical_position_try_order =
      ToPhysicalPositionTryOrder(position_try_order, writing_direction);

  if (physical_position_try_order == EPositionTryOrder::kNormal) {
    // §5.2, normal: "Try the position fallbacks in the order specified by
    // position-try-fallbacks".
    return;
  }

  // §5.2, most-block-size (etc): "Stably sort the position fallbacks list
  // according to this size, with the largest coming first".
  StableSort(
      candidates,
      [physical_position_try_order](const NonOverflowingCandidate& a,
                                    const NonOverflowingCandidate& b) {
        switch (physical_position_try_order) {
          case EPositionTryOrder::kMostWidth:
            return a.offset_info.imcb_size_for_try_order->width >
                   b.offset_info.imcb_size_for_try_order->width;
          case EPositionTryOrder::kMostHeight:
            return a.offset_info.imcb_size_for_try_order->height >
                   b.offset_info.imcb_size_for_try_order->height;
          case EPositionTryOrder::kNormal:
            // Should have exited early.
          case EPositionTryOrder::kMostBlockSize:
          case EPositionTryOrder::kMostInlineSize:
            // We should have already converted to physical.
            NOTREACHED();
        }
      });
}

}  // namespace

OutOfFlowLayoutPart::OffsetInfo OutOfFlowLayoutPart::CalculateOffset(
    const NodeInfo& node_info,
    bool is_inside_fragmentation_context) {
  // See non_overflowing_scroll_range.h for documentation.
  HeapVector<NonOverflowingScrollRange> non_overflowing_scroll_ranges;

  // Note: This assumes @position-try rounds can't affect
  // writing-mode/position-anchor.
  AnchorEvaluatorImpl anchor_evaluator =
      CreateAnchorEvaluator(node_info.base_container_info, node_info.node,
                            is_inside_fragmentation_context);

  Element* element = To<Element>(node_info.node.GetDOMNode());
  // DevTools can force a specific position-try option:
  // - std::nullopt: no option is forced.
  // - 0: force the base position (without any position-try fallback).
  // - 1..N: force the 1-based index into `position-try-fallbacks`.
  std::optional<wtf_size_t> forced_index;
  probe::ForcePositionTryOption(element, &forced_index);
  const ComputedStyle& current_style = node_info.node.Style();
  bool has_try_fallbacks = !!current_style.GetPositionTryFallbacks();
  EPositionTryOrder position_try_order = current_style.PositionTryOrder();
  bool has_no_overflow_visibility =
      current_style.HasPositionVisibility(PositionVisibility::kNoOverflow);
  // If `position-try-fallbacks` or `position-visibility: no-overflow` exists,
  // let |TryCalculateOffset| check if the result fits the available space.
  bool try_fit_available_space =
      (has_try_fallbacks || has_no_overflow_visibility) &&
      !forced_index.has_value();
  // Non-overflowing candidates (i.e. successfully placed candidates) are
  // collected into a vector. If position-try-order is non-normal, then we
  // collect *all* such candidates into the vector, and sort them according
  // to position-try-order.
  HeapVector<NonOverflowingCandidate, kMaxTryAttempts>
      non_overflowing_candidates;

  const OutOfFlowData* oof_data =
      element ? element->GetOutOfFlowData() : nullptr;
  std::optional<wtf_size_t> last_successful_index;
  bool find_last_successful_option = false;
  if (oof_data && !forced_index.has_value()) {
    // Unless `position-try-fallbacks` has changed, prefer the last successful
    // option.
    if (oof_data->HasLastSuccessfulPositionFallback() &&
        !oof_data->HasStaleFallbackData(*node_info.node.GetLayoutBox())) {
      last_successful_index = oof_data->GetLastSuccessfulIndex();
      find_last_successful_option = true;
    }
  }

  // In the first iteration below, collect any overflowing options (at the last
  // remembered scroll offset), so that if we are going to look for a new
  // option, we won't consider them at the current scroll offset.
  //
  // This is important, because using the current scroll offset would trigger an
  // anchor recalculation point, which means that the inset-modified containing
  // block sizes established by `position-area` would be recalculated with the
  // current scroll offset in mind, which means that if there's another option
  // that has the same constraints (along the relevant scroll direction axes) as
  // the current option, and the scrollport is scrolled so that the current
  // option overflows, we'd switch to the other option, even though it doesn't
  // fit any better. Then we'd update the last remembered scroll offset, and
  // when scrolling again, so that this new option no longer fits, we'd just as
  // easily switch back to the previous (initial) option. And so on, causing
  // flickering between options at each scroll step.
  HeapVector<std::optional<wtf_size_t>, kMaxTryAttempts> overflowing_options;
  OOFCandidateStyleIterator iter(
      *node_info.node.GetLayoutBox(), anchor_evaluator,
      node_info.base_container_info.writing_direction,
      oof_data ? oof_data->GetRememberedScrollOffsets() : nullptr);

  do {
    if (forced_index.has_value()) {
      break;
    }
    unsigned attempts_left = kMaxTryAttempts;
    do {
      NonOverflowingScrollRange non_overflowing_range;
      // Do @position-try placement decisions on the *base style* to avoid
      // interference from animations and transitions. The base style
      // is temporarily set on the LayoutObject during the call
      // to TryCalculateOffset.
      const ComputedStyle& style = iter.ActivateBaseStyleForTryAttempt();
      // However, without @position-try, the style is the current style.
      CHECK(has_try_fallbacks || &style == &iter.GetStyle());
      std::optional<OffsetInfo> offset_info = TryCalculateOffset(
          node_info, style, anchor_evaluator, iter.TryFallbackIndex(),
          try_fit_available_space, &non_overflowing_range);
      // Restore the previous (non-base) style on the LayoutObject.
      iter.DeactivateBaseStyleForTryAttempt();

      // The scroll-range is currently just a delta from the current scroll
      // offset, adjust it so we can directly compare to total offset later.
      if (const auto* offsets = iter.GetCurrentUsedScrollOffsets()) {
        non_overflowing_range.containing_block_range.Move(
            offsets
                ->GetOffset(non_overflowing_range.anchor_element.Get(),
                            RememberedScrollOffsetType::kRangeAdjustment,
                            anchor_evaluator.NeedsScrollAdjustmentInX(),
                            anchor_evaluator.NeedsScrollAdjustmentInY())
                .value_or(PhysicalOffset()));
      }

      // Also check if it fits the containing block after applying scroll offset
      // (i.e. the scroll-adjusted inset-modified containing block).
      if (try_fit_available_space && !is_inside_fragmentation_context) {
        non_overflowing_scroll_ranges.push_back(non_overflowing_range);
      }

      if (offset_info) {
        NonOverflowingCandidate candidate{iter.TryFallbackIndex(), *offset_info,
                                          non_overflowing_range};
        if (find_last_successful_option &&
            iter.TryFallbackIndex() == last_successful_index) {
          // The last successful option still fits.
          non_overflowing_candidates.clear();
          non_overflowing_candidates.push_back(candidate);
          find_last_successful_option = false;
          break;
        }
        non_overflowing_candidates.push_back(candidate);
      }
    } while (
        (non_overflowing_candidates.empty() || find_last_successful_option ||
         position_try_order != EPositionTryOrder::kNormal) &&
        --attempts_left != 0 && has_try_fallbacks && iter.MoveToNextStyle());

    if (!find_last_successful_option) {
      break;
    }

    // We were trying to fit the last successful option, but it would no longer
    // fit. Go through the options over again, but this time using the current
    // scroll offset (not the last remembered scroll offset), and ignore any
    // options that didn't fit at the last remembered scroll offset (that
    // includes the last successful option, and potentially other options as
    // well, and picking those now would cause unwanted flickering between those
    // and the last successful option).
    find_last_successful_option = false;
    DCHECK(oof_data);
    non_overflowing_scroll_ranges.clear();
    non_overflowing_candidates.clear();
    iter.Reset();
  } while (true);

  // https://drafts.csswg.org/css-anchor-position-1/#position-try-order-property
  SortNonOverflowingCandidates(position_try_order,
                               node_info.base_container_info.writing_direction,
                               non_overflowing_candidates);

  std::optional<OffsetInfo> offset_info =
      non_overflowing_candidates.empty()
          ? std::optional<OffsetInfo>()
          : non_overflowing_candidates.front().offset_info;

  if (try_fit_available_space || forced_index.has_value()) {
    bool overflows_containing_block = false;
    if (forced_index.has_value()) {
      iter.MoveToChosenTryFallbackIndex(
          *forced_index == 0 ? std::nullopt
                             : std::optional<wtf_size_t>(*forced_index - 1));
    } else if (non_overflowing_candidates.empty()) {
      // None of the fallbacks worked out.
      // Fall back to style without any fallbacks applied.
      iter.MoveToLastSuccessfulOrStyleWithoutFallbacks();
      // We may have tried to fit using the potential next scroll shift, but
      // that obviously didn't work out. So don't make this an anchor
      // recalculation point.
      overflows_containing_block = true;
    } else {
      // Move the iterator to the chosen candidate.
      iter.MoveToChosenTryFallbackIndex(
          non_overflowing_candidates.front().try_fallback_index);
      // If we have a successful non-overflowing candidate, we only want to
      // invalidate when this candidate becomes invalid. Note that scrolling
      // cannot affect anchor positioning for elements inside a fragmentation
      // context, since scrollable containers are monolithic.
      if (!is_inside_fragmentation_context) {
        non_overflowing_scroll_ranges = {
            non_overflowing_candidates.front().non_overflowing_range};
      }
    }
    // Once the position-try-fallbacks placement has been decided, calculate the
    // offset again, using the non-base style.
    const ComputedStyle& style = iter.GetStyle();
    NonOverflowingScrollRange non_overflowing_range_unused;
    offset_info = TryCalculateOffset(
        node_info, style, anchor_evaluator, iter.TryFallbackIndex(),
        /*try_fit_available_space*/ false, &non_overflowing_range_unused);
    offset_info->overflows_containing_block = overflows_containing_block;
  }
  if (element && element->SetPendingRememberedScrollOffsets(
                     iter.GetCurrentUsedScrollOffsets())) {
    element->GetDocument().GetStyleEngine().MarkAnchorRememberedOffsetsChanged(
        *element);
  }
  CHECK(offset_info);

  if (try_fit_available_space) {
    // We don't collect scroll ranges inside a fragmentation context, since
    // scrolling cannot affect fallback positioning, because a scrollable
    // container is always monolithic.
    DCHECK(non_overflowing_scroll_ranges.empty() ||
           !is_inside_fragmentation_context);
    offset_info->non_overflowing_scroll_ranges =
        std::move(non_overflowing_scroll_ranges);
  } else {
    DCHECK(offset_info->non_overflowing_scroll_ranges.empty());
  }

  offset_info->accessibility_anchor = anchor_evaluator.AccessibilityAnchor();
  offset_info->display_locks_affected_by_anchors =
      anchor_evaluator.GetDisplayLocksAffectedByAnchors();

  if (anchor_evaluator.DidResolveAnchorWithRunningTransformAnimation()) {
    container_builder_.SetHasRunningAnchorTransformAnimation();
  }

  return *offset_info;
}

std::optional<OutOfFlowLayoutPart::OffsetInfo>
OutOfFlowLayoutPart::TryCalculateOffset(
    const NodeInfo& node_info,
    const ComputedStyle& candidate_style,
    AnchorEvaluatorImpl& anchor_evaluator,
    std::optional<wtf_size_t> option_index,
    bool try_fit_available_space,
    NonOverflowingScrollRange* out_non_overflowing_range) {
  // TryCalculateOffset may be called multiple times if we have multiple @try
  // candidates. However, the AnchorEvaluatorImpl instance remains the same
  // across TryCalculateOffset calls, and was created with the "original"
  // writing-mode/position-anchor values.
  //
  // Those properties are not allowed within @try, so it should not be possible
  // to end up with a candidate style with different values.
  DCHECK_EQ(node_info.node.Style().GetWritingDirection(),
            candidate_style.GetWritingDirection());
  DCHECK(node_info.node.Style().PositionAnchor() ==
         candidate_style.PositionAnchor());

  // If we have a valid default anchor, we use the scrollable containing-block:
  // https://drafts.csswg.org/css-position-4/#scrollable-containing-block
  const bool has_default_anchor =
      anchor_evaluator.DefaultAnchor(candidate_style.GetDefaultAnchorData());

  const ContainingBlockInfo& container_info = node_info.base_container_info;
  const LogicalRect base_rect = has_default_anchor && container_info.scroll_rect
                                    ? *container_info.scroll_rect
                                    : container_info.rect;

  const WritingDirectionMode candidate_writing_direction =
      candidate_style.GetWritingDirection();
  const auto container_writing_direction = container_info.writing_direction;

  const LogicalRect container_rect =
      anchor_evaluator.AdjustedContainingBlockRect(
          candidate_style.PositionAreaOffsets(), has_default_anchor);

  const PhysicalSize container_physical_content_size =
      ToPhysicalSize(container_rect.size,
                     node_info.default_writing_direction.GetWritingMode());

  // Create a constraint space to resolve border/padding/insets.
  const ConstraintSpace space = ([&]() -> ConstraintSpace {
    ConstraintSpaceBuilder builder(GetConstraintSpace(),
                                   candidate_writing_direction,
                                   /* is_new_fc */ true);
    builder.SetAvailableSize(container_rect.size);
    builder.SetPercentageResolutionSize(container_rect.size);
    builder.SetIsHiddenDueToLayout(container_info.is_hidden_due_to_layout);

    if (GetConstraintSpace().IsInitialColumnBalancingPass()) {
      // The |fragmentainer_offset_delta| will not make a difference in the
      // initial column balancing pass.
      SetupSpaceBuilderForFragmentation(
          GetConstraintSpace(), node_info.node,
          /*fragmentainer_offset_delta=*/LayoutUnit(),
          GetConstraintSpace().FragmentainerBlockSize(),
          /*is_resuming_past_block_end_edge=*/false, &builder);
    }
    return builder.ToConstraintSpace();
  })();

  const LogicalAlignment alignment =
      ComputeAlignment(candidate_style, container_writing_direction,
                       candidate_writing_direction);

  const LogicalOofInsets insets =
      ComputeOutOfFlowInsets(candidate_style, space.AvailableSize(), alignment);

  // Adjust the |static_position| (which is currently relative to the default
  // container's border-box) to be relative to the padding-box.
  // Since |container_rect.offset| is relative to its fragmentainer in this
  // case, we also need to adjust the offset to account for this.
  LogicalStaticPosition static_position = node_info.static_position;
  static_position.offset +=
      node_info.containing_block.Offset() - container_rect.offset;

  LayoutUnit previously_consumed_block_size;
  const BlockBreakToken* container_break_token =
      container_builder_.PreviousBreakToken();
  if (container_break_token &&
      RuntimeEnabledFeatures::FragmentedOofInCbEnabled()) {
    previously_consumed_block_size = container_break_token->ConsumedBlockSize();
  }

  // Make the block-offset relative to the first fragment, in the stitched
  // coordinate space. That's also the coordinate space in which insets are
  // specified.
  static_position.offset.block_offset += previously_consumed_block_size;

  // Convert to the candidate's writing-direction.
  static_position = static_position
                        .ConvertToPhysical({node_info.default_writing_direction,
                                            container_physical_content_size})
                        .ConvertToLogical({candidate_writing_direction,
                                           container_physical_content_size});

  const InsetModifiedContainingBlock imcb = ComputeInsetModifiedContainingBlock(
      node_info.node, space.AvailableSize(), alignment, insets, static_position,
      container_writing_direction, candidate_writing_direction);

  const BoxStrut border_padding = ComputeBorders(space, node_info.node) +
                                  ComputePadding(space, candidate_style);

  auto auto_size_behavior = [&](ItemPosition position,
                                bool has_auto_inset) -> AutoSizeBehavior {
    // Any auto inset will trigger shrink-to-fit.
    if (has_auto_inset) {
      return AutoSizeBehavior::kFitContent;
    }

    // An explicit stretch will always win.
    if (position == ItemPosition::kStretch) {
      return AutoSizeBehavior::kStretchExplicit;
    }

    // Replaced/tables don't stretch in abspos.
    if (node_info.node.IsTable() || node_info.node.IsReplaced()) {
      return AutoSizeBehavior::kFitContent;
    }

    return position == ItemPosition::kNormal
               ? AutoSizeBehavior::kStretchImplicit
               : AutoSizeBehavior::kFitContent;
  };
  const AutoSizeBehavior inline_auto_size_behavior =
      auto_size_behavior(alignment.inline_alignment.GetComputedPosition(),
                         imcb.has_auto_inline_inset);
  const AutoSizeBehavior block_auto_size_behavior =
      auto_size_behavior(alignment.block_alignment.GetComputedPosition(),
                         imcb.has_auto_block_inset);

  std::optional<LogicalSize> replaced_size;
  if (node_info.node.IsReplaced()) {
    // Create a new space with the IMCB size, and stretch constraints.
    ConstraintSpaceBuilder builder(candidate_style.GetWritingMode(),
                                   candidate_style.GetWritingDirection(),
                                   /* is_new_fc */ true);
    builder.SetAvailableSize(imcb.Size());
    builder.SetPercentageResolutionSize(space.PercentageResolutionSize());
    builder.SetInlineAutoBehavior(inline_auto_size_behavior);
    builder.SetBlockAutoBehavior(block_auto_size_behavior);
    replaced_size =
        ComputeReplacedSize(node_info.node, builder.ToConstraintSpace(),
                            border_padding, ReplacedSizeMode::kNormal);
  }

  const LogicalAnchorCenterPosition anchor_center_position =
      ComputeAnchorCenterPosition(candidate_style, alignment,
                                  space.AvailableSize());

  // Determine how much we are allowed to overflow the original
  // containing-block (if applicable).
  // See: https://drafts.csswg.org/css-align-3/#auto-safety-position
  const BoxStrut overflow_limit_insets = ([&]() -> BoxStrut {
    // If we are fixed-pos, and have a default anchor - use the scroll-rect
    // instead of the original-rect as we can overflow *up to* that rectangle.
    // NOTE: We can't exceed as fixed-pos don't contribute to the overflow.
    // See: https://github.com/w3c/csswg-drafts/issues/14008
    const LogicalRect overflow_limit_rect =
        has_default_anchor && container_info.scroll_limit_rect
            ? *container_info.scroll_limit_rect
            : base_rect;

    BoxStrut insets(container_rect, overflow_limit_rect);

    // If we can scroll in the given direction, set the inset to "infinity".
    if (container_info.scroll_direction.inline_start) {
      insets.inline_start = LayoutUnit::Min();
    }
    if (container_info.scroll_direction.inline_end) {
      insets.inline_end = LayoutUnit::Min();
    }
    if (container_info.scroll_direction.block_start) {
      insets.block_start = LayoutUnit::Min();
    }
    if (container_info.scroll_direction.block_end) {
      insets.block_end = LayoutUnit::Min();
    }

    // Convert into the candidate writing-direction.
    return insets.ConvertToPhysical(node_info.default_writing_direction)
        .ConvertToLogical(candidate_writing_direction);
  })();

  OffsetInfo offset_info;
  offset_info.has_default_anchor = has_default_anchor;
  LogicalOofDimensions& node_dimensions = offset_info.node_dimensions;
  auto compute_dimensions = [&]() {
    offset_info.inline_size_depends_on_min_max_sizes =
        ComputeOofInlineDimensions(
            node_info.node, node_info.break_token, candidate_style, space, imcb,
            anchor_center_position, alignment, border_padding, replaced_size,
            overflow_limit_insets, inline_auto_size_behavior,
            block_auto_size_behavior, container_writing_direction,
            &node_dimensions);
    offset_info.initial_layout_result = ComputeOofBlockDimensions(
        node_info.node, node_info.break_token, candidate_style, space, imcb,
        anchor_center_position, alignment, border_padding, replaced_size,
        overflow_limit_insets, block_auto_size_behavior,
        container_writing_direction, &node_dimensions);
  };

  BoxStrut scrollbars_before = ComputeScrollbarsForNonAnonymous(node_info.node);
  compute_dimensions();

  // Computing the block-size may perform a layout. That may add or remove
  // scrollbars, including ones left behind by a previous position-try
  // candidate, which would change the size of the node. Freeze any scrollbars
  // that have changed and recompute until they are stable. This is a similar
  // pattern to |LayoutOOFNode()|.
  if (RuntimeEnabledFeatures::PositionTryFreezeScrollbarsEnabled() &&
      !IsBreakInside(node_info.break_token)) {
    // If we're in a measure pass, freeze both scrollbars right away, to avoid
    // quadratic time complexity for deeply nested flexboxes.
    bool freeze_horizontal =
        GetConstraintSpace().CacheSlot() == LayoutResultCacheSlot::kMeasure;
    bool freeze_vertical = freeze_horizontal;
    BoxStrut scrollbars_after =
        ComputeScrollbarsForNonAnonymous(node_info.node);
    while (scrollbars_after != scrollbars_before) {
      AddScrollbarFreeze(scrollbars_before, scrollbars_after,
                         candidate_writing_direction, &freeze_horizontal,
                         &freeze_vertical);
      scrollbars_before = scrollbars_after;
      PaintLayerScrollableArea::FreezeScrollbarsRootScope freezer(
          *node_info.node.GetLayoutBox(), freeze_horizontal, freeze_vertical);
      compute_dimensions();
      scrollbars_after = ComputeScrollbarsForNonAnonymous(node_info.node);
      DCHECK(!freeze_horizontal || !freeze_vertical ||
             scrollbars_after == scrollbars_before);
    }
  }

  if (try_fit_available_space) {
    const PhysicalToLogicalGetter has_non_auto_inset(
        candidate_writing_direction, candidate_style,
        &ComputedStyle::IsTopInsetNonAuto, &ComputedStyle::IsRightInsetNonAuto,
        &ComputedStyle::IsBottomInsetNonAuto,
        &ComputedStyle::IsLeftInsetNonAuto);

    const InsetModifiedContainingBlock imcb_for_position_fallback =
        ComputeIMCBForPositionFallback(space.AvailableSize(), alignment, insets,
                                       static_position, candidate_style,
                                       container_writing_direction,
                                       candidate_writing_direction);
    offset_info.imcb_size_for_try_order =
        ToPhysicalSize(imcb_for_position_fallback.Size(),
                       candidate_writing_direction.GetWritingMode());

    // Determine if the element overflows the IMCB, and calculate the
    // scroll-range for which it is valid.
    LogicalScrollRange scroll_range;
    bool overflows_imcb = CalculateNonOverflowingRangeInOneAxis(
        node_dimensions.MarginBoxInlineStart(),
        node_dimensions.MarginBoxInlineEnd(),
        imcb_for_position_fallback.inline_start,
        imcb_for_position_fallback.InlineEndOffset(),
        has_non_auto_inset.InlineStart(), has_non_auto_inset.InlineEnd(),
        &scroll_range.inline_min, &scroll_range.inline_max);

    overflows_imcb |= CalculateNonOverflowingRangeInOneAxis(
        node_dimensions.MarginBoxBlockStart(),
        node_dimensions.MarginBoxBlockEnd(),
        imcb_for_position_fallback.block_start,
        imcb_for_position_fallback.BlockEndOffset(),
        has_non_auto_inset.BlockStart(), has_non_auto_inset.BlockEnd(),
        &scroll_range.block_min, &scroll_range.block_max);

    // Even if we fail to fit in within the IMCB, we need to provide the
    // scroll-range for which we might need to re-calculate the geometry of the
    // element as it may fit again at that point.
    out_non_overflowing_range->containing_block_range =
        scroll_range.ToPhysical(candidate_writing_direction);
    out_non_overflowing_range->anchor_element = GetPositionAnchorElement(
        node_info.node, candidate_style, anchor_evaluator.GetAnchorMap());

    if (overflows_imcb) {
      return std::nullopt;
    }
  }

  offset_info.container_content_size =
      ToLogicalSize(container_physical_content_size,
                    candidate_writing_direction.GetWritingMode());
  offset_info.imcb_block_size = imcb.BlockSize();
  offset_info.block_auto_size_behavior = block_auto_size_behavior;

  if (const BlockBreakToken* break_token = node_info.break_token) {
    DCHECK(RuntimeEnabledFeatures::FragmentedOofInCbEnabled());
    // The inline-offset to use is stored in the break token, and will be
    // applied post-layout in its entirety. Note that it doesn't matter when we
    // apply it, since inline offsets don't affect fragmentation.
    offset_info.offset.inline_offset = LayoutUnit();
    if (break_token->IsRepeated()) {
      // The block-offset of a repeated fixedpos is stored in the break token,
      // and will be applied post-layout. Note that it doesn't matter when we
      // apply it, since repeated elements don't participate in regular
      // fragmentation.
      offset_info.offset.block_offset = LayoutUnit();
    } else {
      // We store the block offset for OOFs in the break token since they may
      // not start in the fragmentainer where they are initially discovered by
      // in-flow layout. Additionally, if there is any monolitic overflow from
      // previous fragmentainers, and an OOF is to be resumed in this
      // fragmentainer, we need to adjust the offset to account for such
      // overflow as well.
      LayoutUnit monolithic_overflow;
      if (container_break_token) {
        monolithic_overflow = container_break_token->MonolithicOverflow();
      }
      offset_info.offset.block_offset =
          std::max(monolithic_overflow, break_token->OofBlockStartOffset());
    }
  } else {
    // Calculate the offsets for the first fragment.
    const BoxStrut inset =
        node_dimensions.inset.ConvertToPhysical(candidate_writing_direction)
            .ConvertToLogical(node_info.default_writing_direction);

    // |inset| is relative to the container's padding-box. Convert this to being
    // relative to the default container's border-box.
    offset_info.offset = container_rect.offset;
    offset_info.offset.inline_offset += inset.inline_start;
    offset_info.offset.block_offset += inset.block_start;

    // Make it relative to the current containing block fragment.
    offset_info.offset.block_offset -= previously_consumed_block_size;

    // Convert the IMCB to physical coordinates relative to the default
    // container's border-box.
    const WritingModeConverter converter(
        node_info.default_writing_direction,
        container_builder_.SizeForAnchorQueries());
    offset_info.imcb_rect = converter.ToPhysical(container_rect);
    offset_info.imcb_rect.Contract(
        BoxStrut(imcb.inline_start, imcb.inline_end, imcb.block_start,
                 imcb.block_end)
            .ConvertToPhysical(candidate_writing_direction));

    // Calculate the absolutized insets to be stored on |PhysicalBoxFragment|.
    // |node_dimensions.inset| doesn't include margins, but |insets| do. We add
    // margins into |used_insets| for the calculation, and then remove them at
    // the end.
    const BoxStrut used_insets =
        node_dimensions.inset - node_dimensions.margins;
    BoxStrut insets_to_store;
    insets_to_store.inline_start =
        insets.inline_start.value_or(used_insets.inline_start);
    insets_to_store.inline_end =
        insets.inline_end.value_or(used_insets.inline_end);
    insets_to_store.block_start =
        insets.block_start.value_or(used_insets.block_start);
    insets_to_store.block_end =
        insets.block_end.value_or(used_insets.block_end);
    offset_info.insets_for_get_computed_style =
        insets_to_store.ConvertToPhysical(candidate_writing_direction);
  }

  bool anchor_center_x = anchor_center_position.inline_offset.has_value();
  bool anchor_center_y = anchor_center_position.block_offset.has_value();
  if (!candidate_writing_direction.IsHorizontal()) {
    std::swap(anchor_center_x, anchor_center_y);
  }
  offset_info.needs_scroll_adjustment_in_x =
      anchor_center_x || anchor_evaluator.NeedsScrollAdjustmentInX();
  offset_info.needs_scroll_adjustment_in_y =
      anchor_center_y || anchor_evaluator.NeedsScrollAdjustmentInY();

  return offset_info;
}

const LayoutResult* OutOfFlowLayoutPart::Layout(
    const NodeToLayout& oof_node_to_layout,
    const ConstraintSpace* fragmentainer_constraint_space,
    bool is_last_fragmentainer_so_far) {
  const OffsetInfo& offset_info = oof_node_to_layout.offset_info;

  const LayoutResult* layout_result = offset_info.initial_layout_result;
  // Reset the layout result computed earlier to allow fragmentation in the next
  // layout pass, if needed. Also do this if we're inside repeatable content, as
  // the pre-computed layout result is unusable then.
  if (fragmentainer_constraint_space ||
      (RuntimeEnabledFeatures::FragmentedOofInCbEnabled() &&
       InvolvedInBlockFragmentation(container_builder_)) ||
      GetConstraintSpace().IsInsideRepeatableContent()) {
    layout_result = nullptr;
  }

  // Skip this step if we produced a fragment that can be reused when
  // estimating the block-size.
  if (!layout_result) {
    layout_result =
        GenerateFragment(oof_node_to_layout, fragmentainer_constraint_space,
                         is_last_fragmentainer_so_far);
  }

  DCHECK_EQ(layout_result->Status(), LayoutResult::kSuccess);

  const auto& fragment =
      To<PhysicalBoxFragment>(layout_result->GetPhysicalFragment());
  fragment.GetMutableForPositioned().SetUsedPositionInsets(
      offset_info.insets_for_get_computed_style);

  if (fragment.IsFirstForNode()) {
    layout_result->GetMutableForOutOfFlow().SetNeedsScrollAdjustment(
        offset_info.needs_scroll_adjustment_in_x,
        offset_info.needs_scroll_adjustment_in_y);
  }

  layout_result->GetMutableForOutOfFlow().SetNonOverflowingScrollRanges(
      offset_info.non_overflowing_scroll_ranges);

  layout_result->GetMutableForOutOfFlow().SetAccessibilityAnchor(
      offset_info.accessibility_anchor);

  layout_result->GetMutableForOutOfFlow().SetDisplayLocksAffectedByAnchors(
      offset_info.display_locks_affected_by_anchors);

  if (oof_node_to_layout.node_info.node.GetLayoutBox()->NeedsDevtoolsInfo()) {
    layout_result->GetMutableForOutOfFlow().SetInsetModifiedContainingBlock(
        offset_info.imcb_rect);
  }

  const BlockBreakToken* break_token = fragment.GetBreakToken();
  if (break_token && RuntimeEnabledFeatures::FragmentedOofInCbEnabled()) {
    // If the node is to generate more fragments, store the inline offset on the
    // outgoing break token. In case the offset is based on the static position,
    // it cannot be recomputed in the next fragmentainer.
    LogicalOffset offset = PostLayoutOffsetForBreakToken(oof_node_to_layout);
    if (break_token->IsRepeated()) {
      // When the node is repeated, the block-offset also needs to be the same
      // on every page. Move this into the post-layout offset, and use zero as
      // layout offset in the next fragmentainers.
      offset.block_offset += offset_info.offset.block_offset;
    }
    break_token->GetMutableForOofFragmentation().SetPostLayoutOffset(offset);
  }

  const BlockNode& node = oof_node_to_layout.node_info.node;

  UpdatePositionVisibilityAfterLayout(offset_info, node,
                                      container_builder_.GetAnchorMap());

  return layout_result;
}

bool OutOfFlowLayoutPart::IsContainingBlockForCandidate(
    const LogicalOofPositionedNode& candidate) {
  if (container_builder_.GetBoxType() == PhysicalFragment::kPageArea &&
      RuntimeEnabledFeatures::FragmentedOofInCbEnabled()) {
    // Page areas are fragmentainers into which the very document root is
    // fragmented. Nothing document-specific exists on the outside of those. So
    // they need to contain all OOFs that are not contained by something further
    // down the tree.
    return true;
  }

  // Other types of fragmentainers are not allowed to be containing blocks.
  if (container_builder_.IsFragmentainerBoxType()) {
    return false;
  }

  if (candidate.GetBreakToken() &&
      !candidate.GetBreakToken()->IsForcedBreak()) {
    // This OOF node was discovered in an earlier fragmentainer and is now
    // resumed. Its break token is a direct child of the break token of its
    // containing block. We are at the containing block now. No need to check
    // any further. Besides, the inline container check below would always fail,
    // since we don't bother to set up `inline_container` stuff when
    // resuming. Forced breaks are excluded here, as those may not have bubbled
    // up to their containing block.
    DCHECK(RuntimeEnabledFeatures::FragmentedOofInCbEnabled());
    return true;
  }

  EPosition position = candidate.Node().Style().GetPosition();

  // Candidates whose containing block is inline are always positioned inside
  // closest parent block flow.
  if (candidate.InlineContainer()) {
    DCHECK(candidate.InlineContainer()->CanContainOutOfFlowPositionedElement(
        position));
    return container_builder_.GetLayoutObject() ==
           candidate.Node().GetLayoutBox()->ContainingBox();
  }
  return (is_absolute_container_ && position == EPosition::kAbsolute) ||
         (is_fixed_container_ && position == EPosition::kFixed);
}

// The fragment is generated in one of these two scenarios:
// 1. To estimate candidate's block size, in this case block_size is
//    container's available size.
// 2. To compute final fragment, when block size is known from the absolute
//    position calculation.
const LayoutResult* OutOfFlowLayoutPart::GenerateFragment(
    const NodeToLayout& oof_node_to_layout,
    const ConstraintSpace* fragmentainer_constraint_space,
    bool is_last_fragmentainer_so_far) {
  const NodeInfo& node_info = oof_node_to_layout.node_info;
  const OffsetInfo& offset_info = oof_node_to_layout.offset_info;
  const BlockBreakToken* break_token = node_info.break_token;
  const BlockNode& node = node_info.node;
  const auto& style = node.Style();
  const bool is_replaced = node.IsReplaced();
  const LayoutUnit block_offset = offset_info.offset.block_offset;
  const bool force_orthogonal_writing_mode_root = !IsParallelWritingMode(
      GetConstraintSpace().GetWritingMode(), style.GetWritingMode());

  // Build the constraint space in the writing-direction of the candidate.
  ConstraintSpaceBuilder builder(GetConstraintSpace(), style.GetWritingMode(),
                                 style.GetWritingDirection(),
                                 /* is_new_fc */ true,
                                 /* adjust_inline_size_if_needed */ true,
                                 force_orthogonal_writing_mode_root);
  builder.SetAvailableSize({offset_info.node_dimensions.size.inline_size,
                            is_replaced
                                ? offset_info.node_dimensions.size.block_size
                                : offset_info.imcb_block_size});
  builder.SetPercentageResolutionSize(offset_info.container_content_size);
  builder.SetIsFixedInlineSize(true);
  builder.SetIsHiddenDueToLayout(
      node_info.base_container_info.is_hidden_due_to_layout);

  if (is_replaced) {
    builder.SetIsFixedBlockSize(true);
  } else {
    builder.SetBlockAutoBehavior(offset_info.block_auto_size_behavior);
  }

  const bool is_in_block_fragmentation =
      (RuntimeEnabledFeatures::FragmentedOofInCbEnabled() &&
       GetConstraintSpace().HasBlockFragmentation()) ||
      fragmentainer_constraint_space;

  bool is_repeatable = false;
  if (is_in_block_fragmentation) {
    if (Node().IsPaginatedRoot() && style.GetPosition() == EPosition::kFixed &&
        !oof_node_to_layout.ContainingBlockFragment()) {
      // Paginated fixed-positioned elements are repeated on every page, if
      // contained by the initial containing block (i.e. when not contained by a
      // transformed element or similar) and may therefore not fragment.
      builder.SetShouldRepeat(true);
      builder.SetIsInsideRepeatableContent(true);
      builder.DisableMonolithicOverflowPropagation();
      is_repeatable = true;
    } else {
      DCHECK(!!RuntimeEnabledFeatures::FragmentedOofInCbEnabled() !=
             !!fragmentainer_constraint_space);
      const ConstraintSpace& space =
          RuntimeEnabledFeatures::FragmentedOofInCbEnabled()
              ? GetConstraintSpace()
              : *fragmentainer_constraint_space;

      // Note that we pass the pristine size of the fragmentainer here, which
      // means that we're not going to make room for any cloned borders that
      // might exist in the containing block chain of the OOF. This is
      // reasonable in a way, since they are out of flow after all, but, then
      // again, it's not really defined how out of flow positioned descendants
      // should behave when contained by something with cloned box decorations.
      //
      // See https://github.com/w3c/csswg-drafts/issues/10553
      SetupSpaceBuilderForFragmentation(
          space, node, space.FragmentainerOffset() + block_offset,
          space.FragmentainerBlockSize(),
          node_info.requires_content_before_breaking, &builder);

      // Out-of-flow positioned elements whose containing block is inside
      // clipped overflow shouldn't generate any additional fragmentainers. Just
      // place everything in the last fragmentainer. This is similar to what
      // LayoutAlgorithm::RelayoutWithoutFragmentation() does for in-flow
      // content overflowing a clipped ancestor, except that in this case we
      // know up front that we should disable fragmentation.
      //
      // Note that this approach isn't perfect. We don't know where (in which
      // fragmentainer) the clipped container ends. It may have ended in some
      // fragmentainer earlier than the last one, in which case we should have
      // finished this OOF there. But we have no (easy) way of telling where
      // that might be. But as long as the OOF doesn't contribute to any
      // additional fragmentainers, we should be (pretty) good.
      if (node_info.containing_block.IsFragmentedInsideClippedContainer()) {
        if (is_last_fragmentainer_so_far) {
          builder.DisableFurtherFragmentation();
        }
        builder.DisableMonolithicOverflowPropagation();
      }
    }
  } else if (GetConstraintSpace().IsInitialColumnBalancingPass()) {
    DCHECK(!RuntimeEnabledFeatures::FragmentedOofInCbEnabled());
    SetupSpaceBuilderForFragmentation(
        GetConstraintSpace(), node,
        GetConstraintSpace().FragmentainerOffset() + block_offset,
        GetConstraintSpace().FragmentainerBlockSize(),
        /*requires_content_before_breaking=*/false, &builder);
  }

  ConstraintSpace child_space = builder.ToConstraintSpace();
  if (is_repeatable) {
    return node.LayoutRepeatableRoot(child_space, break_token);
  }
  FragmentationLayoutInput fragmentation(break_token);
  fragmentation.fragmented_oof_container =
      container_builder_.FragmentedOofContainerForChildNode(node);
  return node.Layout(child_space, fragmentation);
}

void OutOfFlowLayoutPart::LayoutOOFsInFragmentainer(
    HeapVector<NodeToLayout>& pending_descendants,
    wtf_size_t index,
    LogicalOffset fragmentainer_progression,
    bool has_oofs_in_later_fragmentainer,
    LayoutUnit* monolithic_overflow,
    bool* has_actual_break_inside,
    HeapVector<NodeToLayout>* fragmented_descendants) {
  DCHECK(!RuntimeEnabledFeatures::FragmentedOofInCbEnabled());
  wtf_size_t num_children = ChildCount();
  bool is_new_fragment = index >= num_children;
  bool is_last_fragmentainer_so_far = index + 1 >= num_children;

  DCHECK(fragmented_descendants);
  HeapVector<NodeToLayout> descendants_continued;
  ClearCollectionScope<HeapVector<NodeToLayout>> descendants_continued_scope(
      &descendants_continued);
  std::swap(*fragmented_descendants, descendants_continued);

  // If |index| is greater than the number of current children, and there are no
  // OOF children to be added, we will still need to add an empty fragmentainer
  // in its place. We also need to update the fragmentainer in case of
  // overflowed monolithic content (may happen in pagination for printing), or
  // if this is the hitherto last fragmentainer (it needs to be updated with an
  // outgoing break token, if nothing else).
  //
  // Otherwise, return early since there is no work to do.
  if (pending_descendants.empty() && descendants_continued.empty() &&
      *monolithic_overflow <= LayoutUnit() && !is_new_fragment &&
      !is_last_fragmentainer_so_far) {
    return;
  }

  // If we are a new fragment, find a non-spanner fragmentainer as a basis.
  wtf_size_t last_fragmentainer_index = index;
  while (last_fragmentainer_index >= num_children ||
         !GetChildFragment(last_fragmentainer_index).IsFragmentainerBox()) {
    DCHECK_GT(num_children, 0u);
    last_fragmentainer_index--;
  }

  const LogicalFragmentLink& container_link =
      FragmentationContextChildren()[last_fragmentainer_index];
  const BlockNode& node = Node();
  LogicalOffset fragmentainer_offset = container_link.offset;
  if (is_new_fragment) {
    // The fragmentainer being requested doesn't exist yet. This just means that
    // there are OOFs past the last fragmentainer that hold in-flow content.
    // Create and append an empty fragmentainer. Creating a fragmentainer is
    // algorithm-specific and not necessarily a trivial job, so leave it to the
    // fragmentation context algorithms.
    //
    // Afterwards we'll run SimplifiedOofLayoutAlgorithm and merge the results
    // from that algorithm into the new empty fragmentainer.
    const PhysicalBoxFragment& previous_fragmentainer =
        GetChildFragment(last_fragmentainer_index);
    const PhysicalBoxFragment* new_fragmentainer;
    if (node.IsPaginatedRoot()) {
      bool needs_total_page_count;
      new_fragmentainer = &PaginatedRootLayoutAlgorithm::CreateEmptyPage(
          node, GetConstraintSpace(), index, previous_fragmentainer,
          &needs_total_page_count);
      needs_total_page_count_ |= needs_total_page_count;
      additional_pages_were_added_ = true;
    } else {
      new_fragmentainer = &ColumnLayoutAlgorithm::CreateEmptyColumn(
          node, GetConstraintSpace(), previous_fragmentainer);
    }
    fragmentainer_offset += fragmentainer_progression;
    AddFragmentainer(*new_fragmentainer, fragmentainer_offset);
    DCHECK_EQ(index + 1, ChildCount());
  }

  const ConstraintSpace& space = GetFragmentainerConstraintSpace(index);
  const PhysicalBoxFragment* fragmentainer = &GetChildFragment(index);
  FragmentGeometry fragment_geometry =
      CalculateInitialFragmentGeometry(space, node, /* break_token */ nullptr);
  LayoutAlgorithmParams params(node, fragment_geometry, space);
  params.fragmentation.break_token = PreviousFragmentainerBreakToken(index);
  // This algorithm will be used to add new OOFs. The existing fragment passed
  // is the last fragmentainer created so far.
  SimplifiedOofLayoutAlgorithm algorithm(params, *fragmentainer);

  if (has_oofs_in_later_fragmentainer) {
    algorithm.SetHasSubsequentChildren();
  }

  // Layout any OOF elements that are a continuation of layout first.
  for (auto& descendant : descendants_continued) {
    AddOOFToFragmentainer(descendant, &space, fragmentainer_offset, index,
                          is_last_fragmentainer_so_far, has_actual_break_inside,
                          &algorithm, fragmented_descendants);
  }
  // Once we've laid out the OOF elements that are a continuation of layout,
  // we can layout the OOF elements that start layout in the current
  // fragmentainer.
  for (auto& descendant : pending_descendants) {
    AddOOFToFragmentainer(descendant, &space, fragmentainer_offset, index,
                          is_last_fragmentainer_so_far, has_actual_break_inside,
                          &algorithm, fragmented_descendants);
  }

  // Don't update the builder when performing column balancing.
  if (column_balancing_info_) {
    return;
  }

  const LayoutResult* fragmentainer_result = algorithm.Layout();
  const auto& new_fragmentainer =
      To<PhysicalBoxFragment>(fragmentainer_result->GetPhysicalFragment());

  // The new fragmentainer was just prepared by the algorithm as a temporary
  // placeholder fragmentainer which will be "poured" into the existing one, and
  // then forgotten. This will add new OOFs (and whatever relevant info they
  // propagated).
  fragmentainer->GetMutableForOofFragmentation().Merge(new_fragmentainer);

  if (const BlockBreakToken* break_token = fragmentainer->GetBreakToken()) {
    *monolithic_overflow = break_token->MonolithicOverflow();
  } else {
    *monolithic_overflow = LayoutUnit();
  }
}

void OutOfFlowLayoutPart::AddOOFToFragmentainer(
    NodeToLayout& descendant,
    const ConstraintSpace* fragmentainer_space,
    LogicalOffset fragmentainer_offset,
    wtf_size_t index,
    bool is_last_fragmentainer_so_far,
    bool* has_actual_break_inside,
    SimplifiedOofLayoutAlgorithm* algorithm,
    HeapVector<NodeToLayout>* fragmented_descendants) {
  DCHECK(!RuntimeEnabledFeatures::FragmentedOofInCbEnabled());
  const LayoutResult* result = LayoutOOFNode(descendant, fragmentainer_space,
                                             is_last_fragmentainer_so_far);
  DCHECK_EQ(result->Status(), LayoutResult::kSuccess);

  // Apply the relative positioned offset now that fragmentation is complete.
  LogicalOffset oof_offset = descendant.offset_info.offset;
  LogicalOffset post_layout_offset =
      descendant.node_info.base_container_info.post_layout_offset;
  LogicalOffset adjusted_offset = oof_offset + post_layout_offset;

  // In the case where an OOF descendant of |descendant| has its containing
  // block outside the current fragmentation context, we will want to apply an
  // additional offset to |oof_offset| in PropagateOOFPositionedInfo() such that
  // it's the offset relative to the current builder rather than the offset such
  // that all fragmentainers are stacked on top of each other.
  LogicalOffset offset_adjustment = fragmentainer_offset;

  LogicalOffset additional_fixedpos_offset;
  if (descendant.node_info.fixedpos_containing_block.Fragment()) {
    additional_fixedpos_offset =
        descendant.offset_info.original_offset -
        descendant.node_info.fixedpos_containing_block.Offset();
    // Currently, |additional_fixedpos_offset| is the offset from the top of
    // |descendant| to the fixedpos containing block. Adjust this so that it
    // includes the block contribution of |descendant| from previous
    // fragmentainers. This ensures that any fixedpos descendants in the current
    // fragmentainer have the correct static position.
    if (const BlockBreakToken* token = descendant.node_info.break_token) {
      additional_fixedpos_offset.block_offset += token->ConsumedBlockSize();
    }
  } else if (outer_context_has_fixedpos_container_) {
    // If the fixedpos containing block is in an outer fragmentation context,
    // we should adjust any fixedpos static positions such that they are
    // relative to the top of the inner multicol. These will eventually be
    // updated again with the offset from the multicol to the fixedpos
    // containing block such that the static positions are relative to the
    // containing block.
    DCHECK(multicol_children_);
    for (wtf_size_t i = std::min(index, multicol_children_->size()); i > 0u;
         i--) {
      MulticolChildInfo& column_info = (*multicol_children_)[i - 1];
      if (column_info.parent_break_token) {
        additional_fixedpos_offset.block_offset +=
            column_info.parent_break_token->ConsumedBlockSize();
        break;
      }
    }
  }

  const auto& physical_fragment =
      To<PhysicalBoxFragment>(result->GetPhysicalFragment());
  const BlockBreakToken* break_token = physical_fragment.GetBreakToken();
  if (break_token) {
    // We must continue layout in the next fragmentainer. Update any information
    // in NodeToLayout, and add the node to |fragmented_descendants|.
    NodeToLayout fragmented_descendant = descendant;
    fragmented_descendant.node_info.break_token = break_token;
    if (!break_token->IsRepeated()) {
      // Fragmented nodes usually resume at the block-start of the next
      // fragmentainer. One exception is if there's fragmentainer overflow
      // caused by monolithic content in paged media. Then we need to move past
      // that.
      fragmented_descendant.offset_info.offset.block_offset =
          break_token->MonolithicOverflow();
      *has_actual_break_inside = true;
    }
    fragmented_descendants->emplace_back(fragmented_descendant);
  }

  // Figure out if the current OOF affects column balancing. Then return since
  // we don't want to add the OOFs to the builder until the current columns have
  // completed layout.
  if (column_balancing_info_) {
    LayoutUnit space_shortage = CalculateSpaceShortage(
        *fragmentainer_space, result, oof_offset.block_offset,
        fragmentainer_space->FragmentainerBlockSize());
    column_balancing_info_->PropagateSpaceShortage(space_shortage);
    // We don't check the break appeal of the layout result to determine if
    // there is a violating break because OOFs aren't affected by the various
    // break rules. However, OOFs aren't pushed to the next fragmentainer if
    // they don't fit (when they are monolithic). Use |has_violating_break| to
    // tell the column algorithm when this happens so that it knows to attempt
    // to expand the columns in such cases.
    if (!column_balancing_info_->has_violating_break) {
      if (space_shortage > LayoutUnit() && !physical_fragment.GetBreakToken()) {
        column_balancing_info_->has_violating_break = true;
      }
    }
    return;
  }

  // Propagate new data to the |container_builder_| manually. Unlike when in
  // regular layout, MutableForOofFragmentation / SimplifiedOofLayoutAlgorithm
  // won't do this for us.
  container_builder_.PropagateChildAnchors(
      physical_fragment, oof_offset + post_layout_offset + offset_adjustment);
  container_builder_.PropagateStickyDescendants(physical_fragment);
  LayoutUnit containing_block_adjustment =
      container_builder_.BlockOffsetAdjustmentForFragmentainer(
          fragmentainer_consumed_block_size_);
  if (result->GetPhysicalFragment().NeedsOOFPositionedInfoPropagation()) {
    container_builder_.PropagateOOFPositionedInfo(
        result->GetPhysicalFragment(), oof_offset, post_layout_offset,
        offset_adjustment,
        /* inline_container */ nullptr, containing_block_adjustment,
        &descendant.node_info.containing_block,
        &descendant.node_info.fixedpos_containing_block,
        &descendant.node_info.fixedpos_inline_container,
        additional_fixedpos_offset);
  }
  const BoxStrut margins =
      descendant.offset_info.node_dimensions.margins
          .ConvertToPhysical(
              descendant.node_info.node.Style().GetWritingDirection())
          .ConvertToLogical(container_builder_.GetWritingDirection());
  algorithm->AppendOutOfFlowResult(result, adjusted_offset, margins);
}

ConstraintSpace OutOfFlowLayoutPart::GetFragmentainerConstraintSpace(
    wtf_size_t index) {
  DCHECK(!RuntimeEnabledFeatures::FragmentedOofInCbEnabled());
  DCHECK_LT(index, ChildCount());
  const PhysicalBoxFragment& fragment = GetChildFragment(index);
  DCHECK(fragment.IsFragmentainerBox());
  const WritingMode container_writing_mode =
      container_builder_.Style().GetWritingMode();
  LogicalSize fragmentainer_size =
      ToLogicalSize(fragment.Size(), container_writing_mode);
  LogicalSize percentage_resolution_size =
      LogicalSize(fragmentainer_size.inline_size,
                  container_builder_.ChildAvailableSize().block_size);

  // In the current implementation it doesn't make sense to restrict imperfect
  // breaks inside OOFs, since we never break and resume OOFs in a subsequent
  // outer fragmentainer anyway (we'll always stay in the current outer
  // fragmentainer and just create overflowing columns in the current row,
  // rather than moving to the next one).
  BreakAppeal min_break_appeal = kBreakAppealLastResort;

  return CreateConstraintSpaceForFragmentainer(
      GetConstraintSpace(), GetFragmentainerType(), fragmentainer_size,
      percentage_resolution_size, /* balance_columns */ false, min_break_appeal,
      /* block_start_annotation_space */ LayoutUnit());
}

// Compute in which fragmentainer the OOF element will start its layout and
// position the offset relative to that fragmentainer.
void OutOfFlowLayoutPart::ComputeStartFragmentIndexAndRelativeOffset(
    WritingMode default_writing_mode,
    LayoutUnit block_estimate,
    std::optional<LayoutUnit> clipped_container_block_offset,
    wtf_size_t* start_index,
    LogicalOffset* offset) const {
  DCHECK(!RuntimeEnabledFeatures::FragmentedOofInCbEnabled());
  // The sum of all previous fragmentainers' block size.
  LayoutUnit used_block_size;
  // The sum of all previous fragmentainers' block size + the current one.
  LayoutUnit current_max_block_size;
  // The block size for the last fragmentainer we encountered.
  LayoutUnit fragmentainer_block_size;

  LayoutUnit target_block_offset = offset->block_offset;
  if (clipped_container_block_offset && Node().IsPaginatedRoot()) {
    // If we're printing, and we have an OOF inside a clipped container, prevent
    // the start fragmentainer from preceding that of the clipped container.
    // This way we increase the likelihood of luring the OOF into the same
    // fragmentainer as the clipped container, so that we get the correct clip
    // rectangle during pre-paint.
    //
    // TODO(crbug.com/1371426): We might be able to get rid of this, if we
    // either get pre-paint to handle missing ancestor fragments better, or if
    // we rewrite OOF layout to always generate the necessary ancestor
    // fragments.
    target_block_offset =
        std::max(target_block_offset, *clipped_container_block_offset);
  }
  // TODO(bebeaudr): There is a possible performance improvement here as we'll
  // repeat this for each abspos in a same fragmentainer.
  wtf_size_t child_index = 0;
  for (; child_index < ChildCount(); child_index++) {
    const PhysicalBoxFragment& child_fragment = GetChildFragment(child_index);
    if (child_fragment.IsFragmentainerBox()) {
      fragmentainer_block_size =
          ToLogicalSize(child_fragment.Size(), default_writing_mode).block_size;
      fragmentainer_block_size =
          ClampedToValidFragmentainerCapacity(fragmentainer_block_size);
      current_max_block_size += fragmentainer_block_size;

      // Edge case: an abspos with an height of 0 positioned exactly at the
      // |current_max_block_size| won't be fragmented, so no break token will be
      // produced - as we'd expect. However, the break token is used to compute
      // the |fragmentainer_consumed_block_size_| stored on the
      // |container_builder_| when we have a nested abspos. Because we use that
      // value to position the nested abspos, its start offset would be off by
      // exactly one fragmentainer block size.
      if (target_block_offset < current_max_block_size ||
          (target_block_offset == current_max_block_size &&
           block_estimate == 0)) {
        *start_index = child_index;
        offset->block_offset -= used_block_size;
        return;
      }
      used_block_size = current_max_block_size;
    }
  }
  // If the right fragmentainer hasn't been found yet, the OOF element will
  // start its layout in a proxy fragment.
  LayoutUnit remaining_block_offset = offset->block_offset - used_block_size;
  wtf_size_t additional_fragment_count =
      int(floorf(remaining_block_offset / fragmentainer_block_size));
  *start_index = child_index + additional_fragment_count;
  offset->block_offset = remaining_block_offset -
                         additional_fragment_count * fragmentainer_block_size;
}

void OutOfFlowLayoutPart::SaveStaticPositionOnPaintLayer(
    LayoutBox* layout_box,
    LogicalStaticPosition position) const {
  const LayoutObject* parent = layout_box->Parent();
  const LayoutObject* container = container_builder_.GetLayoutObject();
  if (parent == container ||
      (parent->IsLayoutInline() && parent->ContainingBox() == container)) {
    DCHECK(layout_box->Layer());
    if (const auto* break_token = container_builder_.PreviousBreakToken()) {
      // Include the block contribution from previous columns.
      position.offset.block_offset += break_token->ConsumedBlockSize();
    }
    layout_box->Layer()->SetStaticPositionFromNG(position);
  }
}

const PhysicalBoxFragment& OutOfFlowLayoutPart::GetChildFragment(
    wtf_size_t index) const {
  DCHECK(!RuntimeEnabledFeatures::FragmentedOofInCbEnabled());
  const LogicalFragmentLink& link = FragmentationContextChildren()[index];
  if (!Node().IsPaginatedRoot()) {
    return To<PhysicalBoxFragment>(*link.get());
  }
  DCHECK_EQ(link->GetBoxType(), PhysicalFragment::kPageContainer);
  return GetPageArea(GetPageBorderBox(To<PhysicalBoxFragment>(*link.get())));
}

const BlockBreakToken* OutOfFlowLayoutPart::PreviousFragmentainerBreakToken(
    wtf_size_t index) const {
  DCHECK(!RuntimeEnabledFeatures::FragmentedOofInCbEnabled());
  for (wtf_size_t i = index; i > 0; --i) {
    const PhysicalBoxFragment& previous_fragment = GetChildFragment(i - 1);
    if (previous_fragment.IsFragmentainerBox()) {
      return previous_fragment.GetBreakToken();
    }
  }
  return nullptr;
}

void OutOfFlowLayoutPart::ColumnBalancingInfo::PropagateSpaceShortage(
    LayoutUnit space_shortage) {
  UpdateMinimalSpaceShortage(space_shortage, &minimal_space_shortage);
}

void OutOfFlowLayoutPart::MulticolChildInfo::Trace(Visitor* visitor) const {
  visitor->Trace(parent_break_token);
}

void OutOfFlowLayoutPart::NodeInfo::Trace(Visitor* visitor) const {
  visitor->Trace(node);
  visitor->Trace(containing_block);
  visitor->Trace(fixedpos_containing_block);
  visitor->Trace(fixedpos_inline_container);
  visitor->Trace(break_token);
}

void OutOfFlowLayoutPart::OffsetInfo::Trace(Visitor* visitor) const {
  visitor->Trace(initial_layout_result);
  visitor->Trace(non_overflowing_scroll_ranges);
  visitor->Trace(accessibility_anchor);
  visitor->Trace(display_locks_affected_by_anchors);
}

void OutOfFlowLayoutPart::NodeToLayout::Trace(Visitor* visitor) const {
  visitor->Trace(node_info);
  visitor->Trace(offset_info);
  visitor->Trace(containing_block_fragment);
}

}  // namespace blink

WTF_ALLOW_CLEAR_UNUSED_SLOTS_WITH_MEM_FUNCTIONS(blink::NonOverflowingCandidate)
