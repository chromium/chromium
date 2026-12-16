// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/accessibility/ax_position.h"

#include "ui/accessibility/ax_node.h"
#include "ui/accessibility/ax_node_position.h"
#include "ui/accessibility/ax_range.h"

namespace ui {

std::optional<ax::mojom::OffsetType> ToOffsetType(AXPositionKind kind) {
  switch (kind) {
    case AXPositionKind::NULL_POSITION:
      return std::nullopt;
    case AXPositionKind::TREE_POSITION:
      return ax::mojom::OffsetType::kChild;
    case AXPositionKind::TEXT_POSITION:
      return ax::mojom::OffsetType::kText;
  }
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXRangeType
AXPosition<AXPositionType, AXNodeType>::ExpandToEnclosingTextBoundary(
    ax::mojom::TextBoundary boundary,
    AXRangeExpandBehavior expand_behavior) const {
  AXMovementOptions left_options{AXBoundaryBehavior::kStopAtAnchorBoundary,
                                 AXBoundaryDetection::kCheckInitialPosition};
  AXMovementOptions right_options{
      AXBoundaryBehavior::kStopAtAnchorBoundary,
      AXBoundaryDetection::kDontCheckInitialPosition};
  if (boundary == ax::mojom::TextBoundary::kWebPage) {
    left_options =
        right_options = {AXBoundaryBehavior::kCrossBoundary,
                         AXBoundaryDetection::kDontCheckInitialPosition};
  }

  switch (expand_behavior) {
    case AXRangeExpandBehavior::kLeftFirst: {
      AXPositionInstance left_position = CreatePositionAtTextBoundary(
          boundary, ax::mojom::MoveDirection::kBackward, left_options);
      AXPositionInstance right_position =
          left_position->CreatePositionAtTextBoundary(
              boundary, ax::mojom::MoveDirection::kForward, right_options);
      return AXRangeType(std::move(left_position), std::move(right_position));
    }
    case AXRangeExpandBehavior::kRightFirst: {
      AXPositionInstance right_position = CreatePositionAtTextBoundary(
          boundary, ax::mojom::MoveDirection::kForward, left_options);
      AXPositionInstance left_position =
          right_position->CreatePositionAtTextBoundary(
              boundary, ax::mojom::MoveDirection::kBackward, right_options);
      return AXRangeType(std::move(left_position), std::move(right_position));
    }
  }
}

template class EXPORT_TEMPLATE_DEFINE(AX_EXPORT)
    AXPosition<AXNodePosition, AXNode>;

}  // namespace ui
