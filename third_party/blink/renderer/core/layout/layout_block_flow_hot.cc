// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/layout/layout_block_flow.h"

#include "third_party/blink/renderer/core/layout/layout_object_inlines.h"
#include "third_party/blink/renderer/core/layout/layout_view.h"

namespace blink {

void LayoutBlockFlow::Trace(Visitor* visitor) const {
  visitor->Trace(inline_node_data_);
  LayoutBlock::Trace(visitor);
}

DISABLE_CFI_PERF
bool LayoutBlockFlow::CreatesNewFormattingContext() const {
  NOT_DESTROYED();
  if (IsInline() || IsFloatingOrOutOfFlowPositioned() || IsScrollContainer() ||
      IsFlexItem() || IsCustomItem() || IsDocumentElement() || IsGridItem() ||
      IsGridLanesItem() || IsWritingModeRoot() || IsMathItem() ||
      Style().Display() == EDisplay::kFlowRoot ||
      Style().Display() == EDisplay::kFlowRootListItem ||
      ShouldApplyPaintContainment() || ShouldApplyLayoutContainment() ||
      Style().IsContainerForSizeContainerQueries() || Style().HasLineClamp() ||
      Style().SpecifiesColumns() ||
      Style().GetColumnSpan() == EColumnSpan::kAll) {
    // The specs require this object to establish a new formatting context.
    return true;
  }

  if (RuntimeEnabledFeatures::CanvasDrawElementEnabled(
          GetDocument().GetExecutionContext()) &&
      Parent()->IsCanvas()) {
    return true;
  }

  // https://drafts.csswg.org/css-align/#distribution-block
  // All values other than normal force the block container to establish an
  // independent formatting context.
  if (Style().AlignContent().GetComputedPosition() !=
          ContentPosition::kNormal ||
      Style().AlignContent().Distribution() !=
          ContentDistributionType::kDefault) {
    return true;
  }

  if (IsRenderedLegend())
    return true;

  if (IsSemiReplaced()) {
    return true;
  }

  return false;
}

DISABLE_CFI_PERF
void LayoutBlockFlow::StyleDidChange(
    StyleDifference diff,
    const ComputedStyle* old_style,
    const ComputedStyle& new_style,
    const StyleChangeContext& style_change_context) {
  NOT_DESTROYED();
  LayoutBlock::StyleDidChange(diff, old_style, new_style, style_change_context);

  if (diff.NeedsFullLayout() || !old_style) {
    UpdateForMulticol();
  }
  if (old_style) {
    // We either gained or lost ::column style, trigger relayout to determine,
    // if column pseudo-elements are needed.
    if (old_style->CanGeneratePseudoElement(kPseudoIdColumn) !=
        new_style.CanGeneratePseudoElement(kPseudoIdColumn)) {
      SetNeedsLayout(layout_invalidation_reason::kStyleChange);
    }
  }

  if (diff.needs_reshape) {
    SetNeedsCollectInlines();

    // The `initial-letter` creates a special `InlineItem`. When it's turned
    // on/off, its parent IFC should run `CollectInlines()`.
    if (old_style->InitialLetter().IsNormal() !=
        new_style.InitialLetter().IsNormal()) [[unlikely]] {
      if (LayoutObject* parent = Parent()) {
        if (RuntimeEnabledFeatures::InitialLetterChildCollectInlinesEnabled()) {
          parent->SetChildNeedsCollectInlines();
        } else {
          parent->SetNeedsCollectInlines();
        }
      }
    }
  }
}

}  // namespace blink
