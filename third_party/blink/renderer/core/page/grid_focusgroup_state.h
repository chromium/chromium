// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_PAGE_GRID_FOCUSGROUP_STATE_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_PAGE_GRID_FOCUSGROUP_STATE_H_

#include <optional>

#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_map.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"

namespace blink {

class Document;
class Element;

// Typed diagnostic reason describing why a grid focusgroup snapshot is invalid,
// or `kValid` when the snapshot is well-formed. This enum is the single source
// of truth for grid-state diagnostics, so directional navigation, sequential
// entry, memory, accessibility, and developer-facing messages share one
// vocabulary. Keep the ordering stable and only append new reasons at the end.
//
// Explainer: https://open-ui.org/components/focusgroup-v2.explainer/
// (see "Grid state and invalid structures").
enum class GridFocusgroupInvalidReason {
  // The snapshot is well-formed. Not an error.
  kValid,

  // The owner element does not parse as a grid focusgroup owner.
  kNotAGridOwner,

  // Rendering-dependent state could not be computed from a clean lifecycle, so
  // the snapshot fails closed rather than forcing style or layout. Used by the
  // accessibility entry point to infer no V2 grid roles.
  kLifecycleNotClean,

  // The grid owner is focusable, including with a negative tabindex, but has no
  // grid coordinate.
  kFocusableOwner,

  // The topology source could not produce a well-formed structure: an automatic
  // owner without native table structure, or a manual owner whose row markers
  // are malformed. The concrete topology providers (later CLs) determine this;
  // the shared state simply propagates it.
  kUnsupportedTopology,

  // A `focusgrouprow` marker appears somewhere within a manual grid's owned
  // scope where it is not a direct child row.
  kMisplacedRowMarker,

  // A marked manual row has a malformed cell structure.
  kMalformedRow,

  // The grid has no participating rows, or a row has no participating cells.
  kEmptyGrid,

  // Rows do not all share the same participating cell count, or a cell spans
  // rows/columns. A supported grid is rectangular and spanless.
  kNonRectangular,

  // A cell has zero eligible directional target candidates.
  kCellWithoutTarget,

  // A cell has more than one eligible directional target candidate. The user
  // agent does not silently choose the first candidate.
  kCellWithMultipleTargets,

  // A focusable descendant owned by the grid is neither a selected target nor
  // excluded by a `focusgroup="none"`, nested-focusgroup, or top-layer
  // boundary.
  kFocusableNonTargetDescendant,
};

// A grid coordinate: `row` and `column` are zero-based indices into the ordered
// row and cell sequences. Row-major order defines spatial coordinates and grid
// start/end operations, not HTML sequential focus order.
struct GridFocusgroupCoordinate {
  wtf_size_t row = 0;
  wtf_size_t column = 0;

  bool operator==(const GridFocusgroupCoordinate& other) const = default;
  bool operator!=(const GridFocusgroupCoordinate& other) const = default;
};

// The topology-source abstraction shared by automatic (native table) and manual
// (`focusgrouprow`) grid focusgroups. A single interface lets `GridFocusgroup
// State` build one snapshot without knowing which topology produced the rows
// and cells. Concrete automatic and manual implementations supply this
// contract.
//
// Implementations are expected to be short-lived, created per observable
// operation, and used entirely on the stack while a snapshot is built. They may
// read rendering-dependent state (layout, style); callers are responsible for a
// clean lifecycle, and the accessibility path uses `GridFocusgroupState::
// BuildForAX` to fail closed rather than force one.
class CORE_EXPORT GridFocusgroupTopologyProvider {
  STACK_ALLOCATED();

 public:
  // The parsed grid focusgroup owner element.
  virtual Element* Owner() const = 0;

  // Whether rows are discovered from explicit `focusgrouprow` enrollment
  // (manual) rather than native table structure (automatic). Exposed so
  // consumers and diagnostics can describe the topology source without
  // downcasting.
  virtual bool IsManual() const = 0;

  // Whether the grid owner is focusable, including with a negative tabindex.
  virtual bool IsOwnerFocusable() const = 0;

  // A topology-level invalid reason detected while discovering raw structure,
  // or `kValid` when the raw topology is well-formed. The shared state applies
  // the remaining shape, target, and descendant checks on top of this.
  virtual GridFocusgroupInvalidReason TopologyInvalidReason() const = 0;

  // Participating rows in coordinate (traversal) order.
  virtual HeapVector<Member<Element>> RowsInOrder() const = 0;

  // Participating cells of `row` in coordinate (traversal) order.
  virtual HeapVector<Member<Element>> CellsInRowInOrder(Element* row) const = 0;

  // The sequentially focusable, destination-eligible target candidates owned by
  // `cell`. The shared state applies the exactly-one-target rule; the provider
  // is responsible for eligibility (rendering, inertness, boundary crossing).
  virtual HeapVector<Member<Element>> TargetCandidatesForCell(
      Element* cell) const = 0;

  // Focusable descendants owned by the grid that are neither a selected target
  // nor excluded by a boundary. A non-empty result invalidates the grid.
  virtual HeapVector<Member<Element>> UnassignedFocusableDescendants()
      const = 0;
};

// The single operation-scoped source of truth for a grid focusgroup. A snapshot
// records validity (with a typed reason), the ordered directional targets in
// row-major order, the grid dimensions, and a source-to-coordinate mapping.
//
// A snapshot is rebuilt per observable operation without mutation caching.
// Consumers share the same validity and target rules; sequential consumers must
// apply HTML sequential focus order separately from coordinate order.
class CORE_EXPORT GridFocusgroupState final
    : public GarbageCollected<GridFocusgroupState> {
 public:
  // Builds a fresh snapshot from `provider`. Never triggers a style or layout
  // update; when the provider reads rendering-dependent state the caller must
  // ensure a clean lifecycle first. Always returns non-null: an ill-formed
  // structure yields an invalid snapshot carrying a diagnostic reason.
  static GridFocusgroupState* Build(GridFocusgroupTopologyProvider& provider);

  // Accessibility-safe entry point. If `document` is not at least layout-clean
  // or has pending style, layout-tree, or view layout work, returns a
  // fail-closed invalid snapshot (`kLifecycleNotClean`) WITHOUT forcing style
  // or layout, so role inference infers no V2 grid roles rather than dirtying
  // the lifecycle. Otherwise identical to `Build`.
  static GridFocusgroupState* BuildForAX(
      const Document& document,
      GridFocusgroupTopologyProvider& provider);

  // Constructs an invalid snapshot carrying `invalid_reason`.
  explicit GridFocusgroupState(GridFocusgroupInvalidReason invalid_reason);

  // Constructs a valid snapshot. `targets_row_major` holds one target per cell
  // in row-major order; `cell_to_index` maps each cell element to its linear
  // (row-major) index.
  GridFocusgroupState(
      Element* owner,
      bool is_manual,
      wtf_size_t row_count,
      wtf_size_t column_count,
      HeapVector<Member<Element>> targets_row_major,
      HeapHashMap<Member<const Element>, wtf_size_t> cell_to_index);

  GridFocusgroupState(const GridFocusgroupState&) = delete;
  GridFocusgroupState& operator=(const GridFocusgroupState&) = delete;

  bool IsValid() const {
    return invalid_reason_ == GridFocusgroupInvalidReason::kValid;
  }
  GridFocusgroupInvalidReason InvalidReason() const { return invalid_reason_; }

  Element* Owner() const { return owner_.Get(); }
  bool IsManual() const { return is_manual_; }

  wtf_size_t RowCount() const { return row_count_; }
  wtf_size_t ColumnCount() const { return column_count_; }

  // The directional target at `coordinate` / (`row`, `column`), or null when
  // the snapshot is invalid or the coordinate is out of range.
  Element* TargetAt(const GridFocusgroupCoordinate& coordinate) const;
  Element* TargetAt(wtf_size_t row, wtf_size_t column) const;

  // All directional targets in row-major (grid start to grid end) order. Empty
  // when the snapshot is invalid. This is coordinate order, not HTML sequential
  // focus order.
  const HeapVector<Member<Element>>& TargetsInRowMajorOrder() const {
    return targets_row_major_;
  }

  // Resolves the source coordinate for `source` by walking flat-tree ancestors
  // to its nearest owned cell, stopping at the grid owner. Returns nullopt when
  // the snapshot is invalid or `source` is not owned by a cell. Backs source
  // coordinate resolution for a focused element, including negative-`tabindex`
  // source-only elements.
  std::optional<GridFocusgroupCoordinate> CoordinateForSource(
      const Element* source) const;

  void Trace(Visitor*) const;

 private:
  static GridFocusgroupState* MakeInvalid(GridFocusgroupInvalidReason reason);
  GridFocusgroupCoordinate CoordinateForIndex(wtf_size_t linear_index) const;

  GridFocusgroupInvalidReason invalid_reason_;
  Member<Element> owner_;
  bool is_manual_ = false;
  wtf_size_t row_count_ = 0;
  wtf_size_t column_count_ = 0;
  HeapVector<Member<Element>> targets_row_major_;
  HeapHashMap<Member<const Element>, wtf_size_t> cell_to_index_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_PAGE_GRID_FOCUSGROUP_STATE_H_
