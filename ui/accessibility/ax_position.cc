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

template class EXPORT_TEMPLATE_DEFINE(AX_EXPORT)
    AXPosition<AXNodePosition, AXNode>;

}  // namespace ui
