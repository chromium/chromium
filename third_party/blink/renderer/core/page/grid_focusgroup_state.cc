// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/page/grid_focusgroup_state.h"

#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/document_lifecycle.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/flat_tree_traversal.h"
#include "third_party/blink/renderer/core/dom/focusgroup_flags.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/page/focusgroup_controller_utils.h"
#include "third_party/blink/renderer/platform/heap/visitor.h"

namespace blink {

// static
GridFocusgroupState* GridFocusgroupState::MakeInvalid(
    GridFocusgroupInvalidReason reason) {
  DCHECK_NE(reason, GridFocusgroupInvalidReason::kValid);
  return MakeGarbageCollected<GridFocusgroupState>(reason);
}

// static
GridFocusgroupState* GridFocusgroupState::Build(
    GridFocusgroupTopologyProvider& provider) {
  Element* owner = provider.Owner();
  if (!owner) {
    return MakeInvalid(GridFocusgroupInvalidReason::kNotAGridOwner);
  }

  // 1. Topology-level validity is the provider's responsibility. This covers an
  // automatic owner without native table structure and manual row-marker
  // misuse; the shared state simply propagates the reason.
  GridFocusgroupInvalidReason topology_reason =
      provider.TopologyInvalidReason();
  if (topology_reason != GridFocusgroupInvalidReason::kValid) {
    return MakeInvalid(topology_reason);
  }

  // 2. A focusable owner has no coordinate and invalidates the grid.
  if (provider.IsOwnerFocusable()) {
    return MakeInvalid(GridFocusgroupInvalidReason::kFocusableOwner);
  }

  // 3. Collect rows and cells, validating the rectangular, spanless shape and
  // the exactly-one-target rule while assigning row-major coordinates.
  HeapVector<Member<Element>> rows = provider.RowsInOrder();
  if (rows.empty()) {
    return MakeInvalid(GridFocusgroupInvalidReason::kEmptyGrid);
  }

  HeapVector<Member<Element>> targets_row_major;
  HeapHashMap<Member<const Element>, wtf_size_t> cell_to_index;
  wtf_size_t column_count = 0;
  wtf_size_t linear_index = 0;
  for (wtf_size_t row_index = 0; row_index < rows.size(); ++row_index) {
    if (!rows[row_index]) {
      return MakeInvalid(GridFocusgroupInvalidReason::kUnsupportedTopology);
    }
    HeapVector<Member<Element>> cells =
        provider.CellsInRowInOrder(rows[row_index]);
    if (cells.empty()) {
      return MakeInvalid(GridFocusgroupInvalidReason::kEmptyGrid);
    }

    // Rectangularity: the first row fixes the column count, and any differing
    // count makes the grid non-rectangular.
    if (row_index == 0) {
      column_count = cells.size();
    } else if (cells.size() != column_count) {
      return MakeInvalid(GridFocusgroupInvalidReason::kNonRectangular);
    }

    for (Element* cell : cells) {
      if (!cell || cell_to_index.Contains(cell)) {
        return MakeInvalid(GridFocusgroupInvalidReason::kUnsupportedTopology);
      }
      HeapVector<Member<Element>> candidates =
          provider.TargetCandidatesForCell(cell);
      if (candidates.empty()) {
        return MakeInvalid(GridFocusgroupInvalidReason::kCellWithoutTarget);
      }
      for (Element* candidate : candidates) {
        if (!candidate) {
          return MakeInvalid(GridFocusgroupInvalidReason::kUnsupportedTopology);
        }
      }
      if (candidates.size() > 1) {
        return MakeInvalid(
            GridFocusgroupInvalidReason::kCellWithMultipleTargets);
      }

      targets_row_major.push_back(candidates[0]);
      cell_to_index.insert(cell, linear_index);
      ++linear_index;
    }
  }

  // 4. Any leftover focusable owned descendant that is neither a target nor
  // behind a boundary invalidates the grid.
  if (!provider.UnassignedFocusableDescendants().empty()) {
    return MakeInvalid(
        GridFocusgroupInvalidReason::kFocusableNonTargetDescendant);
  }

  return MakeGarbageCollected<GridFocusgroupState>(
      owner, provider.IsManual(), rows.size(), column_count,
      std::move(targets_row_major), std::move(cell_to_index));
}

// static
GridFocusgroupState* GridFocusgroupState::BuildForAX(
    const Document& document,
    GridFocusgroupTopologyProvider& provider) {
  // Fail closed: if rendering-dependent state cannot be computed from a clean
  // lifecycle, infer no V2 grid roles rather than forcing style or layout from
  // accessibility role inference. Dirty ancestor style or pending view layout
  // can require an update without rewinding this document's lifecycle.
  const DocumentLifecycle::LifecycleState state =
      document.Lifecycle().GetState();
  if (state < DocumentLifecycle::kLayoutClean ||
      state >= DocumentLifecycle::kStopping ||
      document.NeedsLayoutTreeUpdate() ||
      (document.View() && document.View()->NeedsLayout())) {
    return MakeInvalid(GridFocusgroupInvalidReason::kLifecycleNotClean);
  }
  return Build(provider);
}

GridFocusgroupState::GridFocusgroupState(
    GridFocusgroupInvalidReason invalid_reason)
    : invalid_reason_(invalid_reason) {
  CHECK_NE(invalid_reason, GridFocusgroupInvalidReason::kValid);
}

GridFocusgroupState::GridFocusgroupState(
    Element* owner,
    bool is_manual,
    wtf_size_t row_count,
    wtf_size_t column_count,
    HeapVector<Member<Element>> targets_row_major,
    HeapHashMap<Member<const Element>, wtf_size_t> cell_to_index)
    : invalid_reason_(GridFocusgroupInvalidReason::kValid),
      owner_(owner),
      is_manual_(is_manual),
      row_count_(row_count),
      column_count_(column_count),
      targets_row_major_(std::move(targets_row_major)),
      cell_to_index_(std::move(cell_to_index)) {
  CHECK(owner_);
  CHECK_EQ(targets_row_major_.size(), row_count_ * column_count_);
  CHECK_EQ(cell_to_index_.size(), targets_row_major_.size());
}

Element* GridFocusgroupState::TargetAt(
    const GridFocusgroupCoordinate& coordinate) const {
  return TargetAt(coordinate.row, coordinate.column);
}

Element* GridFocusgroupState::TargetAt(wtf_size_t row,
                                       wtf_size_t column) const {
  if (!IsValid() || row >= row_count_ || column >= column_count_) {
    return nullptr;
  }
  return targets_row_major_[row * column_count_ + column].Get();
}

std::optional<GridFocusgroupCoordinate>
GridFocusgroupState::CoordinateForSource(const Element* source) const {
  if (!IsValid() || !source) {
    return std::nullopt;
  }

  // Walk flat-tree ancestors up to and including the owner, returning the first
  // ancestor that is a mapped cell. Stop at the owner so a source outside any
  // cell (for example the owner itself) resolves to no coordinate.
  for (const Element* ancestor = source; ancestor;
       ancestor = FlatTreeTraversal::ParentElement(*ancestor)) {
    if (FocusgroupControllerUtils::IsExcludedSubtreeRoot(ancestor) ||
        ancestor->IsInTopLayer() ||
        focusgroup::IsActualFocusgroup(ancestor->GetFocusgroupData())) {
      return std::nullopt;
    }
    auto it = cell_to_index_.find(ancestor);
    if (it != cell_to_index_.end()) {
      return CoordinateForIndex(it->value);
    }
    if (ancestor == owner_.Get()) {
      break;
    }
  }
  return std::nullopt;
}

GridFocusgroupCoordinate GridFocusgroupState::CoordinateForIndex(
    wtf_size_t linear_index) const {
  DCHECK(IsValid());
  DCHECK_LT(linear_index, targets_row_major_.size());
  DCHECK_GT(column_count_, 0u);
  return GridFocusgroupCoordinate{linear_index / column_count_,
                                  linear_index % column_count_};
}

void GridFocusgroupState::Trace(Visitor* visitor) const {
  visitor->Trace(owner_);
  visitor->Trace(targets_row_major_);
  visitor->Trace(cell_to_index_);
}

}  // namespace blink
