// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/page/grid_focusgroup_state.h"

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/document_lifecycle.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_map.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"

namespace blink {

namespace {

// A fully scriptable topology provider used to exercise the shared grid-state
// logic in isolation from the (deferred) automatic and manual topology
// implementations. Tests register rows, per-row cells, and optional per-cell
// target-candidate overrides; by default each cell is its own single target.
class FakeGridTopologyProvider final : public GridFocusgroupTopologyProvider {
 public:
  explicit FakeGridTopologyProvider(Element* owner) : owner_(owner) {}

  // Registers a row with its ordered cells.
  void AddRow(Element* row, HeapVector<Member<Element>> cells) {
    rows_.push_back(row);
    cells_per_row_.push_back(std::move(cells));
  }

  // Overrides the target candidates for a specific cell (default is `{cell}`).
  void SetCellCandidates(Element* cell,
                         HeapVector<Member<Element>> candidates) {
    candidate_index_.insert(cell, candidate_store_.size());
    candidate_store_.push_back(std::move(candidates));
  }

  void SetOwner(Element* owner) { owner_ = owner; }
  void SetManual(bool manual) { is_manual_ = manual; }
  void SetOwnerFocusable(bool focusable) { owner_focusable_ = focusable; }
  void SetTopologyInvalidReason(GridFocusgroupInvalidReason reason) {
    topology_reason_ = reason;
  }
  void AddUnassignedFocusableDescendant(Element* element) {
    unassigned_.push_back(element);
  }

  unsigned QueryCount() const { return query_count_; }

  // GridFocusgroupTopologyProvider:
  Element* Owner() const override {
    ++query_count_;
    return owner_;
  }
  bool IsManual() const override {
    ++query_count_;
    return is_manual_;
  }
  bool IsOwnerFocusable() const override {
    ++query_count_;
    return owner_focusable_;
  }
  GridFocusgroupInvalidReason TopologyInvalidReason() const override {
    ++query_count_;
    return topology_reason_;
  }
  HeapVector<Member<Element>> RowsInOrder() const override {
    ++query_count_;
    return rows_;
  }
  HeapVector<Member<Element>> CellsInRowInOrder(Element* row) const override {
    ++query_count_;
    for (wtf_size_t i = 0; i < rows_.size(); ++i) {
      if (rows_[i] == row) {
        return cells_per_row_[i];
      }
    }
    return {};
  }
  HeapVector<Member<Element>> TargetCandidatesForCell(
      Element* cell) const override {
    ++query_count_;
    auto it = candidate_index_.find(cell);
    if (it != candidate_index_.end()) {
      return candidate_store_[it->value];
    }
    HeapVector<Member<Element>> self_candidate;
    self_candidate.push_back(cell);
    return self_candidate;
  }
  HeapVector<Member<Element>> UnassignedFocusableDescendants() const override {
    ++query_count_;
    return unassigned_;
  }

 private:
  mutable unsigned query_count_ = 0;
  Element* owner_;
  bool is_manual_ = false;
  bool owner_focusable_ = false;
  GridFocusgroupInvalidReason topology_reason_ =
      GridFocusgroupInvalidReason::kValid;
  HeapVector<Member<Element>> rows_;
  HeapVector<HeapVector<Member<Element>>> cells_per_row_;
  HeapHashMap<Member<const Element>, wtf_size_t> candidate_index_;
  HeapVector<HeapVector<Member<Element>>> candidate_store_;
  HeapVector<Member<Element>> unassigned_;
};

}  // namespace

class GridFocusgroupStateTest : public PageTestBase {
 protected:
  Element* GetElementById(const char* id) {
    return GetDocument().getElementById(AtomicString(id));
  }
};

// A rectangular 2x3 grid produces a valid snapshot with row-major targets, a
// working coordinate lookup, and a source-to-coordinate mapping that resolves
// descendants of a cell to that cell.
TEST_F(GridFocusgroupStateTest, ValidRectangularGrid) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id=grid>
      <div id=row0>
        <div id=c00><span id=inner00></span></div>
        <div id=c01></div>
        <div id=c02></div>
      </div>
      <div id=row1>
        <div id=c10></div>
        <div id=c11></div>
        <div id=c12></div>
      </div>
    </div>
    <div id=outside></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* grid = GetElementById("grid");
  auto* row0 = GetElementById("row0");
  auto* row1 = GetElementById("row1");
  auto* c00 = GetElementById("c00");
  auto* c01 = GetElementById("c01");
  auto* c02 = GetElementById("c02");
  auto* c10 = GetElementById("c10");
  auto* c11 = GetElementById("c11");
  auto* c12 = GetElementById("c12");
  auto* inner00 = GetElementById("inner00");
  auto* outside = GetElementById("outside");

  FakeGridTopologyProvider provider(grid);
  provider.AddRow(row0, {c00, c01, c02});
  provider.AddRow(row1, {c10, c11, c12});

  auto* state = GridFocusgroupState::Build(provider);
  ASSERT_TRUE(state->IsValid());
  EXPECT_EQ(state->InvalidReason(), GridFocusgroupInvalidReason::kValid);
  EXPECT_EQ(state->Owner(), grid);
  EXPECT_FALSE(state->IsManual());
  EXPECT_EQ(state->RowCount(), 2u);
  EXPECT_EQ(state->ColumnCount(), 3u);

  // Row-major target order.
  const HeapVector<Member<Element>>& targets = state->TargetsInRowMajorOrder();
  ASSERT_EQ(targets.size(), 6u);
  EXPECT_EQ(targets[0], c00);
  EXPECT_EQ(targets[1], c01);
  EXPECT_EQ(targets[2], c02);
  EXPECT_EQ(targets[3], c10);
  EXPECT_EQ(targets[4], c11);
  EXPECT_EQ(targets[5], c12);

  // Coordinate lookup.
  EXPECT_EQ(state->TargetAt(0, 0), c00);
  EXPECT_EQ(state->TargetAt(0, 1), c01);
  EXPECT_EQ(state->TargetAt(0, 2), c02);
  EXPECT_EQ(state->TargetAt(1, 0), c10);
  EXPECT_EQ(state->TargetAt(1, 1), c11);
  EXPECT_EQ(state->TargetAt(1, 2), c12);
  EXPECT_EQ(state->TargetAt(GridFocusgroupCoordinate{1, 1}), c11);
  EXPECT_EQ(state->TargetAt(2, 0), nullptr);
  EXPECT_EQ(state->TargetAt(0, 3), nullptr);

  // Source-to-coordinate mapping: a cell resolves to itself, a descendant
  // resolves to its owning cell, and the owner/outside resolve to nothing.
  EXPECT_EQ(state->CoordinateForSource(c00), (GridFocusgroupCoordinate{0, 0}));
  EXPECT_EQ(state->CoordinateForSource(c01), (GridFocusgroupCoordinate{0, 1}));
  EXPECT_EQ(state->CoordinateForSource(c02), (GridFocusgroupCoordinate{0, 2}));
  EXPECT_EQ(state->CoordinateForSource(c10), (GridFocusgroupCoordinate{1, 0}));
  EXPECT_EQ(state->CoordinateForSource(c11), (GridFocusgroupCoordinate{1, 1}));
  EXPECT_EQ(state->CoordinateForSource(c12), (GridFocusgroupCoordinate{1, 2}));
  EXPECT_EQ(state->CoordinateForSource(inner00),
            (GridFocusgroupCoordinate{0, 0}));
  EXPECT_FALSE(state->CoordinateForSource(grid).has_value());
  EXPECT_FALSE(state->CoordinateForSource(outside).has_value());
  EXPECT_FALSE(state->CoordinateForSource(nullptr).has_value());
}

// A null owner yields the `kNotAGridOwner` reason.
TEST_F(GridFocusgroupStateTest, NullOwnerIsInvalid) {
  FakeGridTopologyProvider provider(nullptr);
  auto* state = GridFocusgroupState::Build(provider);
  EXPECT_FALSE(state->IsValid());
  EXPECT_EQ(state->InvalidReason(),
            GridFocusgroupInvalidReason::kNotAGridOwner);
  EXPECT_TRUE(state->TargetsInRowMajorOrder().empty());
  EXPECT_FALSE(state->CoordinateForSource(GetDocument().body()).has_value());
}

// A focusable owner invalidates the grid.
TEST_F(GridFocusgroupStateTest, FocusableOwnerIsInvalid) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id=grid>
      <div id=row0><div id=c00></div></div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  FakeGridTopologyProvider provider(GetElementById("grid"));
  provider.AddRow(GetElementById("row0"), {GetElementById("c00")});
  provider.SetOwnerFocusable(true);

  auto* state = GridFocusgroupState::Build(provider);
  EXPECT_FALSE(state->IsValid());
  EXPECT_EQ(state->InvalidReason(),
            GridFocusgroupInvalidReason::kFocusableOwner);
}

// A grid with no rows is empty and therefore invalid.
TEST_F(GridFocusgroupStateTest, NoRowsIsEmptyGrid) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes("<div id=grid></div>");
  UpdateAllLifecyclePhasesForTest();

  FakeGridTopologyProvider provider(GetElementById("grid"));
  auto* state = GridFocusgroupState::Build(provider);
  EXPECT_FALSE(state->IsValid());
  EXPECT_EQ(state->InvalidReason(), GridFocusgroupInvalidReason::kEmptyGrid);
}

// A first row with no cells is empty and therefore invalid.
TEST_F(GridFocusgroupStateTest, FirstRowWithNoCellsIsEmptyGrid) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id=grid><div id=row0></div></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  FakeGridTopologyProvider provider(GetElementById("grid"));
  provider.AddRow(GetElementById("row0"), {});
  auto* state = GridFocusgroupState::Build(provider);
  EXPECT_FALSE(state->IsValid());
  EXPECT_EQ(state->InvalidReason(), GridFocusgroupInvalidReason::kEmptyGrid);
}

TEST_F(GridFocusgroupStateTest, LaterRowWithNoCellsIsEmptyGrid) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id=grid>
      <div id=row0><div id=c00></div></div>
      <div id=row1></div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  FakeGridTopologyProvider provider(GetElementById("grid"));
  provider.AddRow(GetElementById("row0"), {GetElementById("c00")});
  provider.AddRow(GetElementById("row1"), {});

  auto* state = GridFocusgroupState::Build(provider);
  EXPECT_FALSE(state->IsValid());
  EXPECT_EQ(state->InvalidReason(), GridFocusgroupInvalidReason::kEmptyGrid);
}

// Rows with differing cell counts are non-rectangular.
TEST_F(GridFocusgroupStateTest, DifferingCellCountsAreNonRectangular) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id=grid>
      <div id=row0><div id=c00></div><div id=c01></div></div>
      <div id=row1><div id=c10></div></div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  FakeGridTopologyProvider provider(GetElementById("grid"));
  provider.AddRow(GetElementById("row0"),
                  {GetElementById("c00"), GetElementById("c01")});
  provider.AddRow(GetElementById("row1"), {GetElementById("c10")});

  auto* state = GridFocusgroupState::Build(provider);
  EXPECT_FALSE(state->IsValid());
  EXPECT_EQ(state->InvalidReason(),
            GridFocusgroupInvalidReason::kNonRectangular);
}

TEST_F(GridFocusgroupStateTest, DuplicateCellIsUnsupportedTopology) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id=grid>
      <div id=row0><div id=c00></div></div>
      <div id=row1></div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  FakeGridTopologyProvider provider(GetElementById("grid"));
  provider.AddRow(GetElementById("row0"), {GetElementById("c00")});
  provider.AddRow(GetElementById("row1"), {GetElementById("c00")});

  auto* state = GridFocusgroupState::Build(provider);
  EXPECT_FALSE(state->IsValid());
  EXPECT_EQ(state->InvalidReason(),
            GridFocusgroupInvalidReason::kUnsupportedTopology);
}

TEST_F(GridFocusgroupStateTest, NullRowOrCellIsUnsupportedTopology) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id=grid><div id=row0></div></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  FakeGridTopologyProvider null_row_provider(GetElementById("grid"));
  null_row_provider.AddRow(nullptr, {});
  auto* null_row_state = GridFocusgroupState::Build(null_row_provider);
  EXPECT_EQ(null_row_state->InvalidReason(),
            GridFocusgroupInvalidReason::kUnsupportedTopology);

  FakeGridTopologyProvider null_cell_provider(GetElementById("grid"));
  null_cell_provider.AddRow(GetElementById("row0"), {nullptr});
  auto* null_cell_state = GridFocusgroupState::Build(null_cell_provider);
  EXPECT_EQ(null_cell_state->InvalidReason(),
            GridFocusgroupInvalidReason::kUnsupportedTopology);
}

TEST_F(GridFocusgroupStateTest, FreshBuildUsesProviderCoordinateOrder) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id=grid>
      <div id=row0><div id=a></div><div id=b></div></div>
      <div id=row1><div id=c></div><div id=d></div></div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  FakeGridTopologyProvider provider(GetElementById("grid"));
  provider.AddRow(GetElementById("row0"),
                  {GetElementById("a"), GetElementById("b")});
  provider.AddRow(GetElementById("row1"),
                  {GetElementById("c"), GetElementById("d")});
  auto* state = GridFocusgroupState::Build(provider);
  ASSERT_TRUE(state->IsValid());
  EXPECT_EQ(state->TargetAt(0, 0), GetElementById("a"));

  FakeGridTopologyProvider reordered_provider(GetElementById("grid"));
  reordered_provider.AddRow(GetElementById("row1"),
                            {GetElementById("d"), GetElementById("c")});
  reordered_provider.AddRow(GetElementById("row0"),
                            {GetElementById("b"), GetElementById("a")});
  auto* reordered_state = GridFocusgroupState::Build(reordered_provider);
  ASSERT_TRUE(reordered_state->IsValid());
  EXPECT_EQ(reordered_state->TargetAt(0, 0), GetElementById("d"));
  EXPECT_EQ(reordered_state->TargetAt(0, 1), GetElementById("c"));
  EXPECT_EQ(reordered_state->TargetAt(1, 0), GetElementById("b"));
  EXPECT_EQ(reordered_state->TargetAt(1, 1), GetElementById("a"));
  EXPECT_EQ(reordered_state->CoordinateForSource(GetElementById("a")),
            (GridFocusgroupCoordinate{1, 1}));
}

// A cell with no eligible target candidate is invalid.
TEST_F(GridFocusgroupStateTest, CellWithoutTargetIsInvalid) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id=grid>
      <div id=row0><div id=c00></div><div id=c01></div></div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  FakeGridTopologyProvider provider(GetElementById("grid"));
  provider.AddRow(GetElementById("row0"),
                  {GetElementById("c00"), GetElementById("c01")});
  provider.SetCellCandidates(GetElementById("c01"), {});

  auto* state = GridFocusgroupState::Build(provider);
  EXPECT_FALSE(state->IsValid());
  EXPECT_EQ(state->InvalidReason(),
            GridFocusgroupInvalidReason::kCellWithoutTarget);
  EXPECT_EQ(state->RowCount(), 0u);
  EXPECT_EQ(state->ColumnCount(), 0u);
  EXPECT_TRUE(state->TargetsInRowMajorOrder().empty());
  EXPECT_EQ(state->TargetAt(0, 0), nullptr);
  EXPECT_FALSE(state->CoordinateForSource(GetElementById("c00")).has_value());
}

// A cell with more than one eligible target candidate is invalid; the user
// agent does not silently choose the first candidate.
TEST_F(GridFocusgroupStateTest, CellWithMultipleTargetsIsInvalid) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id=grid>
      <div id=row0>
        <div id=c00><span id=a></span><span id=b></span></div>
      </div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  FakeGridTopologyProvider provider(GetElementById("grid"));
  provider.AddRow(GetElementById("row0"), {GetElementById("c00")});
  provider.SetCellCandidates(GetElementById("c00"),
                             {GetElementById("a"), GetElementById("b")});

  auto* state = GridFocusgroupState::Build(provider);
  EXPECT_FALSE(state->IsValid());
  EXPECT_EQ(state->InvalidReason(),
            GridFocusgroupInvalidReason::kCellWithMultipleTargets);
}

TEST_F(GridFocusgroupStateTest, NullTargetCandidateIsUnsupportedTopology) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id=grid><div id=row0><div id=c00></div></div></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  FakeGridTopologyProvider provider(GetElementById("grid"));
  provider.AddRow(GetElementById("row0"), {GetElementById("c00")});
  provider.SetCellCandidates(GetElementById("c00"), {nullptr});

  auto* state = GridFocusgroupState::Build(provider);
  EXPECT_FALSE(state->IsValid());
  EXPECT_EQ(state->InvalidReason(),
            GridFocusgroupInvalidReason::kUnsupportedTopology);
}

// A selected descendant target is used when a cell delegates to a single
// eligible descendant candidate, and the descendant resolves back to the cell
// coordinate.
TEST_F(GridFocusgroupStateTest, DescendantTargetIsSelected) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id=grid>
      <div id=row0><div id=c00><button id=target></button></div></div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* c00 = GetElementById("c00");
  auto* target = GetElementById("target");
  FakeGridTopologyProvider provider(GetElementById("grid"));
  provider.AddRow(GetElementById("row0"), {c00});
  provider.SetCellCandidates(c00, {target});

  auto* state = GridFocusgroupState::Build(provider);
  ASSERT_TRUE(state->IsValid());
  EXPECT_EQ(state->TargetAt(0, 0), target);
  EXPECT_EQ(state->CoordinateForSource(target),
            (GridFocusgroupCoordinate{0, 0}));
  EXPECT_EQ(state->CoordinateForSource(c00), (GridFocusgroupCoordinate{0, 0}));
}

TEST_F(GridFocusgroupStateTest, SourceLookupStopsAtScopeBoundaries) {
  ScopedFocusgroupForTest focusgroup_enabled{true};
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id=grid>
      <div id=row0>
        <div id=c00>
          <div><span id=ordinary></span></div>
          <div focusgroup=none><span id=opted_out></span></div>
          <div focusgroup=toolbar><span id=nested></span></div>
          <div id=top_layer popover=manual>
            <span id=top_layer_source></span>
          </div>
        </div>
      </div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* top_layer = To<HTMLElement>(GetElementById("top_layer"));
  top_layer->showPopover(ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(top_layer->IsInTopLayer());

  FakeGridTopologyProvider provider(GetElementById("grid"));
  provider.AddRow(GetElementById("row0"), {GetElementById("c00")});
  auto* state = GridFocusgroupState::Build(provider);
  ASSERT_TRUE(state->IsValid());

  EXPECT_EQ(state->CoordinateForSource(GetElementById("ordinary")),
            (GridFocusgroupCoordinate{0, 0}));
  EXPECT_FALSE(
      state->CoordinateForSource(GetElementById("opted_out")).has_value());
  EXPECT_FALSE(
      state->CoordinateForSource(GetElementById("nested")).has_value());
  EXPECT_FALSE(state->CoordinateForSource(GetElementById("top_layer_source"))
                   .has_value());
}

// A focusable descendant that is neither a target nor excluded invalidates the
// grid.
TEST_F(GridFocusgroupStateTest, FocusableNonTargetDescendantIsInvalid) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id=grid>
      <div id=row0><div id=c00></div></div>
      <button id=stray></button>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  FakeGridTopologyProvider provider(GetElementById("grid"));
  provider.AddRow(GetElementById("row0"), {GetElementById("c00")});
  provider.AddUnassignedFocusableDescendant(GetElementById("stray"));

  auto* state = GridFocusgroupState::Build(provider);
  EXPECT_FALSE(state->IsValid());
  EXPECT_EQ(state->InvalidReason(),
            GridFocusgroupInvalidReason::kFocusableNonTargetDescendant);
}

// A topology-level invalid reason from the provider is propagated unchanged and
// takes precedence over the shared shape checks.
TEST_F(GridFocusgroupStateTest, TopologyInvalidReasonIsPropagated) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id=grid><div id=row0><div id=c00></div></div></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  FakeGridTopologyProvider provider(GetElementById("grid"));
  provider.AddRow(GetElementById("row0"), {GetElementById("c00")});
  provider.SetTopologyInvalidReason(
      GridFocusgroupInvalidReason::kMisplacedRowMarker);

  auto* state = GridFocusgroupState::Build(provider);
  EXPECT_FALSE(state->IsValid());
  EXPECT_EQ(state->InvalidReason(),
            GridFocusgroupInvalidReason::kMisplacedRowMarker);
}

// The `IsManual` flag from the provider is recorded on the snapshot.
TEST_F(GridFocusgroupStateTest, ManualFlagIsRecorded) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id=grid><div id=row0><div id=c00></div></div></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  FakeGridTopologyProvider provider(GetElementById("grid"));
  provider.AddRow(GetElementById("row0"), {GetElementById("c00")});
  provider.SetManual(true);

  auto* state = GridFocusgroupState::Build(provider);
  ASSERT_TRUE(state->IsValid());
  EXPECT_TRUE(state->IsManual());
}

// BuildForAX matches Build when the lifecycle is clean.
TEST_F(GridFocusgroupStateTest, BuildForAXMatchesBuildWhenLifecycleClean) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id=grid><div id=row0><div id=c00></div></div></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  ASSERT_GE(GetDocument().Lifecycle().GetState(),
            DocumentLifecycle::kLayoutClean);

  FakeGridTopologyProvider provider(GetElementById("grid"));
  provider.AddRow(GetElementById("row0"), {GetElementById("c00")});

  auto* state = GridFocusgroupState::BuildForAX(GetDocument(), provider);
  EXPECT_TRUE(state->IsValid());
  EXPECT_EQ(state->TargetAt(0, 0), GetElementById("c00"));
  EXPECT_GT(provider.QueryCount(), 0u);
}

// BuildForAX fails closed without forcing layout when the lifecycle is not
// clean, inferring no V2 grid roles.
TEST_F(GridFocusgroupStateTest, BuildForAXFailsClosedWhenLifecycleNotClean) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id=grid><div id=row0><div id=c00></div></div></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  FakeGridTopologyProvider provider(GetElementById("grid"));
  provider.AddRow(GetElementById("row0"), {GetElementById("c00")});

  // Dirty the lifecycle so it drops below layout-clean, then confirm the AX
  // entry point fails closed rather than forcing a lifecycle update.
  GetDocument().body()->setAttribute(html_names::kStyleAttr,
                                     AtomicString("color: red"));
  ASSERT_LT(GetDocument().Lifecycle().GetState(),
            DocumentLifecycle::kLayoutClean);

  auto* state = GridFocusgroupState::BuildForAX(GetDocument(), provider);
  EXPECT_FALSE(state->IsValid());
  EXPECT_EQ(state->InvalidReason(),
            GridFocusgroupInvalidReason::kLifecycleNotClean);
  EXPECT_EQ(provider.QueryCount(), 0u);

  // The AX query must not have forced style or layout.
  EXPECT_LT(GetDocument().Lifecycle().GetState(),
            DocumentLifecycle::kLayoutClean);
}

TEST_F(GridFocusgroupStateTest, BuildForAXFailsClosedWhenViewNeedsLayout) {
  SetBodyInnerHTML(R"HTML(
    <div id=grid><div id=row0><div id=c00></div></div></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  FakeGridTopologyProvider provider(GetElementById("grid"));
  provider.AddRow(GetElementById("row0"), {GetElementById("c00")});

  GetFrameView().SetNeedsLayout();
  ASSERT_GE(GetDocument().Lifecycle().GetState(),
            DocumentLifecycle::kLayoutClean);
  ASSERT_FALSE(GetDocument().NeedsLayoutTreeUpdate());
  ASSERT_TRUE(GetFrameView().NeedsLayout());

  auto* state = GridFocusgroupState::BuildForAX(GetDocument(), provider);
  EXPECT_FALSE(state->IsValid());
  EXPECT_EQ(state->InvalidReason(),
            GridFocusgroupInvalidReason::kLifecycleNotClean);
  EXPECT_EQ(provider.QueryCount(), 0u);
  EXPECT_TRUE(GetFrameView().NeedsLayout());
}

class GridFocusgroupStateFrameTest : public RenderingTest {
 public:
  GridFocusgroupStateFrameTest()
      : RenderingTest(MakeGarbageCollected<SingleChildLocalFrameClient>()) {}
};

TEST_F(GridFocusgroupStateFrameTest,
       BuildForAXFailsClosedWhenParentStyleDirty) {
  SetBodyInnerHTML("<iframe></iframe>");
  SetChildFrameHTML(R"HTML(
    <div id=grid><div id=row0><div id=c00></div></div></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Document& child_document = ChildDocument();
  FakeGridTopologyProvider provider(
      child_document.getElementById(AtomicString("grid")));
  provider.AddRow(child_document.getElementById(AtomicString("row0")),
                  {child_document.getElementById(AtomicString("c00"))});

  GetDocument().body()->setAttribute(html_names::kStyleAttr,
                                     AtomicString("color: red"));
  ASSERT_GE(child_document.Lifecycle().GetState(),
            DocumentLifecycle::kLayoutClean);
  ASSERT_TRUE(child_document.NeedsLayoutTreeUpdate());
  ASSERT_FALSE(child_document.View()->NeedsLayout());

  auto* state = GridFocusgroupState::BuildForAX(child_document, provider);
  EXPECT_FALSE(state->IsValid());
  EXPECT_EQ(state->InvalidReason(),
            GridFocusgroupInvalidReason::kLifecycleNotClean);
  EXPECT_EQ(provider.QueryCount(), 0u);
  EXPECT_TRUE(child_document.NeedsLayoutTreeUpdate());
  EXPECT_TRUE(GetDocument().NeedsLayoutTreeUpdate());
}

}  // namespace blink
