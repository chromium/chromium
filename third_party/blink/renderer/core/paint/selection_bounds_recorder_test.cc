// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>

#include "base/test/scoped_feature_list.h"
#include "cc/base/features.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/core/editing/selection_template.h"
#include "third_party/blink/renderer/core/editing/testing/selection_sample.h"
#include "third_party/blink/renderer/core/page/focus_controller.h"
#include "third_party/blink/renderer/core/paint/paint_controller_paint_test.h"
#include "third_party/blink/renderer/core/paint/paint_info.h"

using testing::ElementsAre;

namespace blink {

class SelectionBoundsRecorderTest : public PaintControllerPaintTestBase {};

TEST_F(SelectionBoundsRecorderTest, SelectAll) {
  SetBodyInnerHTML("<span>A<br>B<br>C</span>");

  LocalFrame* local_frame = GetDocument().GetFrame();
  local_frame->Selection().SetHandleVisibleForTesting();
  local_frame->GetPage()->GetFocusController().SetFocusedFrame(local_frame);
  local_frame->Selection().SelectAll();
  UpdateAllLifecyclePhasesForTest();

  auto chunks = ContentPaintChunks();
  ASSERT_EQ(chunks.size(), 1u);
  EXPECT_TRUE(chunks[0].layer_selection_data->start.has_value());
  EXPECT_TRUE(chunks[0].layer_selection_data->end.has_value());
  PaintedSelectionBound start = chunks[0].layer_selection_data->start.value();
  EXPECT_EQ(start.type, gfx::SelectionBound::LEFT);
  EXPECT_EQ(start.edge_start, gfx::Point(8, 8));
  EXPECT_EQ(start.edge_end, gfx::Point(8, 9));

  PaintedSelectionBound end = chunks[0].layer_selection_data->end.value();
  EXPECT_EQ(end.type, gfx::SelectionBound::RIGHT);
  EXPECT_EQ(end.edge_start, gfx::Point(9, 10));
  EXPECT_EQ(end.edge_end, gfx::Point(9, 11));
}

TEST_F(SelectionBoundsRecorderTest, SelectAllInVerticalRl) {
  LocalFrame* local_frame = GetDocument().GetFrame();
  LoadAhem(*local_frame);
  SetBodyInnerHTML(R"HTML(
      <style>body {
        writing-mode: vertical-rl;
        font: 20px Ahem;
      }</style><span>AB<br>C</span>)HTML");

  local_frame->Selection().SetHandleVisibleForTesting();
  local_frame->GetPage()->GetFocusController().SetFocusedFrame(local_frame);
  local_frame->Selection().SelectAll();
  UpdateAllLifecyclePhasesForTest();

  auto chunks = ContentPaintChunks();
  ASSERT_EQ(chunks.size(), 1u);
  EXPECT_TRUE(chunks[0].layer_selection_data->start.has_value());
  EXPECT_TRUE(chunks[0].layer_selection_data->end.has_value());
  PaintedSelectionBound start = chunks[0].layer_selection_data->start.value();
  EXPECT_EQ(start.type, gfx::SelectionBound::LEFT);
  EXPECT_EQ(start.edge_start, gfx::Point(772, 8));
  EXPECT_EQ(start.edge_end, gfx::Point(792, 8));

  PaintedSelectionBound end = chunks[0].layer_selection_data->end.value();
  EXPECT_EQ(end.type, gfx::SelectionBound::RIGHT);
  EXPECT_EQ(end.edge_start, gfx::Point(772, 28));
  EXPECT_EQ(end.edge_end, gfx::Point(752, 28));
}

TEST_F(SelectionBoundsRecorderTest, SelectAllInVerticalLr) {
  LocalFrame* local_frame = GetDocument().GetFrame();
  LoadAhem(*local_frame);
  SetBodyInnerHTML(R"HTML(
      <style>body {
        writing-mode: vertical-lr;
        font: 20px Ahem;
      }</style><span>AB<br>C</span>)HTML");

  local_frame->Selection().SetHandleVisibleForTesting();
  local_frame->GetPage()->GetFocusController().SetFocusedFrame(local_frame);
  local_frame->Selection().SelectAll();
  UpdateAllLifecyclePhasesForTest();

  auto chunks = ContentPaintChunks();
  ASSERT_EQ(chunks.size(), 1u);
  EXPECT_TRUE(chunks[0].layer_selection_data->start.has_value());
  EXPECT_TRUE(chunks[0].layer_selection_data->end.has_value());
  PaintedSelectionBound start = chunks[0].layer_selection_data->start.value();
  EXPECT_EQ(start.type, gfx::SelectionBound::LEFT);
  EXPECT_EQ(start.edge_start, gfx::Point(28, 8));
  EXPECT_EQ(start.edge_end, gfx::Point(8, 8));

  PaintedSelectionBound end = chunks[0].layer_selection_data->end.value();
  EXPECT_EQ(end.type, gfx::SelectionBound::RIGHT);
  EXPECT_EQ(end.edge_start, gfx::Point(28, 28));
  EXPECT_EQ(end.edge_end, gfx::Point(48, 28));
}

TEST_F(SelectionBoundsRecorderTest, SelectAllInSidewaysRl) {
  LocalFrame* local_frame = GetDocument().GetFrame();
  LoadAhem(*local_frame);
  SetBodyInnerHTML(R"HTML(
      <style>body {
        writing-mode: sideways-rl;
        font: 20px Ahem;
      }</style><span>AB<br>C</span>)HTML");

  local_frame->Selection().SetHandleVisibleForTesting();
  local_frame->GetPage()->GetFocusController().SetFocusedFrame(local_frame);
  local_frame->Selection().SelectAll();
  UpdateAllLifecyclePhasesForTest();

  auto chunks = ContentPaintChunks();
  ASSERT_EQ(chunks.size(), 1u);
  EXPECT_TRUE(chunks[0].layer_selection_data->start.has_value());
  EXPECT_TRUE(chunks[0].layer_selection_data->end.has_value());
  PaintedSelectionBound start = chunks[0].layer_selection_data->start.value();
  EXPECT_EQ(start.type, gfx::SelectionBound::LEFT);
  EXPECT_EQ(start.edge_start, gfx::Point(772, 8));
  EXPECT_EQ(start.edge_end, gfx::Point(792, 8));

  PaintedSelectionBound end = chunks[0].layer_selection_data->end.value();
  EXPECT_EQ(end.type, gfx::SelectionBound::RIGHT);
  EXPECT_EQ(end.edge_start, gfx::Point(772, 28));
  EXPECT_EQ(end.edge_end, gfx::Point(752, 28));
}

TEST_F(SelectionBoundsRecorderTest, SelectAllInSidewaysLr) {
  LocalFrame* local_frame = GetDocument().GetFrame();
  LoadAhem(*local_frame);
  SetBodyInnerHTML(R"HTML(
      <style>body {
        writing-mode: sideways-lr;
        font: 20px Ahem;
      }</style><span>AB<br>C</span>)HTML");

  local_frame->Selection().SetHandleVisibleForTesting();
  local_frame->GetPage()->GetFocusController().SetFocusedFrame(local_frame);
  local_frame->Selection().SelectAll();
  UpdateAllLifecyclePhasesForTest();

  auto chunks = ContentPaintChunks();
  ASSERT_EQ(chunks.size(), 1u);
  EXPECT_TRUE(chunks[0].layer_selection_data->start.has_value());
  EXPECT_TRUE(chunks[0].layer_selection_data->end.has_value());
  PaintedSelectionBound start = chunks[0].layer_selection_data->start.value();
  EXPECT_EQ(start.type, gfx::SelectionBound::LEFT);
  EXPECT_EQ(start.edge_start, gfx::Point(8, 592));
  EXPECT_EQ(start.edge_end, gfx::Point(28, 592));

  PaintedSelectionBound end = chunks[0].layer_selection_data->end.value();
  EXPECT_EQ(end.type, gfx::SelectionBound::RIGHT);
  EXPECT_EQ(end.edge_start, gfx::Point(28, 572));
  EXPECT_EQ(end.edge_end, gfx::Point(48, 572));
}

TEST_F(SelectionBoundsRecorderTest, SelectMultiline) {
  LocalFrame* local_frame = GetDocument().GetFrame();
  LoadAhem(*local_frame);

  local_frame->Selection().SetSelection(
      SelectionSample::SetSelectionText(GetDocument().body(),
                                        R"HTML(
          <style>
            div { white-space:pre; font-family: Ahem; }
          </style>
          <div>f^oo\nbar\nb|az</div>
      )HTML"),
      SetSelectionOptions());

  local_frame->Selection().SetHandleVisibleForTesting();
  local_frame->GetPage()->GetFocusController().SetFocusedFrame(local_frame);
  UpdateAllLifecyclePhasesForTest();

  auto chunks = ContentPaintChunks();
  ASSERT_EQ(chunks.size(), 1u);
  EXPECT_TRUE(chunks[0].layer_selection_data->start.has_value());
  EXPECT_TRUE(chunks[0].layer_selection_data->end.has_value());
  PaintedSelectionBound start = chunks[0].layer_selection_data->start.value();
  EXPECT_EQ(start.type, gfx::SelectionBound::LEFT);
  EXPECT_EQ(start.edge_start, gfx::Point(9, 8));
  EXPECT_EQ(start.edge_end, gfx::Point(9, 9));

  PaintedSelectionBound end = chunks[0].layer_selection_data->end.value();
  EXPECT_EQ(end.type, gfx::SelectionBound::RIGHT);
  EXPECT_EQ(end.edge_start, gfx::Point(19, 8));
  EXPECT_EQ(end.edge_end, gfx::Point(19, 9));
}

TEST_F(SelectionBoundsRecorderTest, SelectMultilineEmptyStartEnd) {
  LocalFrame* local_frame = GetDocument().GetFrame();
  LoadAhem(*local_frame);
  local_frame->Selection().SetSelection(
      SelectionSample::SetSelectionText(GetDocument().body(),
                                        R"HTML(
          <style>
            body { margin: 0; }
            * { font: 10px/1 Ahem; }
          </style>
          <div>foo^<br>bar<br>|baz</div>
      )HTML"),
      SetSelectionOptions());
  local_frame->Selection().SetHandleVisibleForTesting();
  local_frame->GetPage()->GetFocusController().SetFocusedFrame(local_frame);
  UpdateAllLifecyclePhasesForTest();

  auto chunks = ContentPaintChunks();
  ASSERT_EQ(chunks.size(), 1u);
  EXPECT_TRUE(chunks[0].layer_selection_data->start.has_value());
  EXPECT_TRUE(chunks[0].layer_selection_data->end.has_value());
  PaintedSelectionBound start = chunks[0].layer_selection_data->start.value();
  EXPECT_EQ(start.type, gfx::SelectionBound::LEFT);
  EXPECT_EQ(start.edge_start, gfx::Point(30, 0));
  EXPECT_EQ(start.edge_end, gfx::Point(30, 10));

  PaintedSelectionBound end = chunks[0].layer_selection_data->end.value();
  EXPECT_EQ(end.type, gfx::SelectionBound::RIGHT);
  EXPECT_EQ(end.edge_start, gfx::Point(0, 20));
  EXPECT_EQ(end.edge_end, gfx::Point(0, 30));
}

// An endpoint on the boundary between two text items of the same node should
// be recorded only once, on the item containing selected text at that boundary.
TEST_F(SelectionBoundsRecorderTest, StartEndBetweenTextItems) {
  LocalFrame* local_frame = GetDocument().GetFrame();
  LoadAhem(*local_frame);
  local_frame->GetPage()->GetFocusController().SetFocusedFrame(local_frame);

  const struct {
    const char* html;
    gfx::Point start;
    gfx::Point end;
  } kTests[] = {
      // Soft line breaks.
      {"<div style='width: 30px'>foo^b|ar</div>", {0, 30}, {10, 30}},
      {"<div style='width: 30px'>f^oo|bar</div>", {10, 0}, {30, 0}},
      // Preserved newlines (separate text items).
      {"<div style='white-space: pre'>foo^\nb|ar</div>", {30, 0}, {10, 30}},
      {"<div style='white-space: pre'>f^oo|\nbar</div>", {10, 0}, {30, 0}},
      // ::first-letter.
      {"<div class='first-letter'>f^oo b|ar</div>", {10, 0}, {50, 0}},
      {"<div class='first-letter'>^f|oo bar</div>", {0, 0}, {10, 0}},
  };
  for (const auto& test : kTests) {
    SCOPED_TRACE(test.html);
    local_frame->Selection().SetSelection(
        SelectionSample::SetSelectionText(
            GetDocument().body(),
            std::string("<style>body { margin: 0; word-break: break-all; }"
                        ".first-letter::first-letter { color: green; }"
                        "* { font: 10px/30px Ahem; }</style>") +
                test.html),
        SetSelectionOptions());
    local_frame->Selection().SetHandleVisibleForTesting();
    UpdateAllLifecyclePhasesForTest();

    auto chunks = ContentPaintChunks();
    ASSERT_EQ(chunks.size(), 1u);
    ASSERT_TRUE(chunks[0].layer_selection_data);
    ASSERT_TRUE(chunks[0].layer_selection_data->start.has_value());
    ASSERT_TRUE(chunks[0].layer_selection_data->end.has_value());
    PaintedSelectionBound start = chunks[0].layer_selection_data->start.value();
    EXPECT_EQ(start.edge_start, test.start);
    EXPECT_EQ(start.edge_end, test.start + gfx::Vector2d(0, 30));

    PaintedSelectionBound end = chunks[0].layer_selection_data->end.value();
    EXPECT_EQ(end.edge_start, test.end);
    EXPECT_EQ(end.edge_end, test.end + gfx::Vector2d(0, 30));
  }
}

// A generated hyphen's offsets are relative to its own text, so it should not
// be mistaken for the item containing an endpoint near the start of the block.
TEST_F(SelectionBoundsRecorderTest, StartEndBeforeGeneratedHyphen) {
  LocalFrame* local_frame = GetDocument().GetFrame();
  LoadAhem(*local_frame);
  local_frame->Selection().SetSelection(
      SelectionSample::SetSelectionText(GetDocument().body(),
                                        R"HTML(
          <style>
            body { margin: 0; }
            * { font: 10px/30px Ahem; }
          </style>
          <div style='width: 40px'>^a|bc foo&shy;bar</div>
      )HTML"),
      SetSelectionOptions());
  local_frame->Selection().SetHandleVisibleForTesting();
  local_frame->GetPage()->GetFocusController().SetFocusedFrame(local_frame);
  UpdateAllLifecyclePhasesForTest();

  auto chunks = ContentPaintChunks();
  ASSERT_EQ(chunks.size(), 1u);
  ASSERT_TRUE(chunks[0].layer_selection_data);
  ASSERT_TRUE(chunks[0].layer_selection_data->start.has_value());
  ASSERT_TRUE(chunks[0].layer_selection_data->end.has_value());
  PaintedSelectionBound start = chunks[0].layer_selection_data->start.value();
  EXPECT_EQ(start.edge_start, gfx::Point(0, 0));
  EXPECT_EQ(start.edge_end, gfx::Point(0, 30));

  PaintedSelectionBound end = chunks[0].layer_selection_data->end.value();
  EXPECT_EQ(end.edge_start, gfx::Point(10, 0));
  EXPECT_EQ(end.edge_end, gfx::Point(10, 30));
}

TEST_F(SelectionBoundsRecorderTest, InvalidationForEmptyBounds) {
  LocalFrame* local_frame = GetDocument().GetFrame();
  LoadAhem(*local_frame);

  // Set a selection that has empty start and end in separate paint chunks.
  // We'll move these empty endpoints into the middle div and make sure
  // everything is invalidated/re-painted/recorded correctly.
  local_frame->Selection().SetSelection(
      SelectionSample::SetSelectionText(GetDocument().body(),
                                        R"HTML(
          <style>
            body { margin: 0; }
            div { will-change: transform; }
            * { font: 10px/1 Ahem; }
          </style>
          <div>foo^</div><div id=target>bar</div><div>|baz</div>
      )HTML"),
      SetSelectionOptions());
  local_frame->Selection().SetHandleVisibleForTesting();
  local_frame->GetPage()->GetFocusController().SetFocusedFrame(local_frame);
  UpdateAllLifecyclePhasesForTest();

  auto chunks = ContentPaintChunks();
  ASSERT_EQ(chunks.size(), 4u);

  // Skip the root chunk to get to the first div.
  EXPECT_TRUE(chunks[1].layer_selection_data->start.has_value());
  PaintedSelectionBound start = chunks[1].layer_selection_data->start.value();
  EXPECT_EQ(start.type, gfx::SelectionBound::LEFT);
  EXPECT_EQ(start.edge_start, gfx::Point(30, 0));
  EXPECT_EQ(start.edge_end, gfx::Point(30, 10));

  // Skip the middle div as well to get to the third div where the end of the
  // selection is.
  EXPECT_TRUE(chunks[3].layer_selection_data->end.has_value());
  PaintedSelectionBound end = chunks[3].layer_selection_data->end.value();
  EXPECT_EQ(end.type, gfx::SelectionBound::RIGHT);
  // Coordinates are chunk-relative, so they should start at 0 y coordinate.
  EXPECT_EQ(end.edge_start, gfx::Point(0, 0));
  EXPECT_EQ(end.edge_end, gfx::Point(0, 10));

  // Move the selection around the start and end of the second div.
  local_frame->Selection().SetSelection(
      SelectionInDomTree::Builder()
          .Collapse(Position(GetElementById("target")->firstChild(), 0))
          .Extend(Position(GetElementById("target")->firstChild(), 3))
          .Build(),
      SetSelectionOptions());

  // Ensure the handle will be visible for the next paint (previous call to
  // SetSelection will clear the bit).
  local_frame->Selection().SetHandleVisibleForTesting();

  UpdateAllLifecyclePhasesForTest();

  chunks = ContentPaintChunks();
  ASSERT_EQ(chunks.size(), 4u);

  // Skip the root chunk to get to the first div, which should no longer have
  // a recorded value.
  EXPECT_FALSE(chunks[1].layer_selection_data);

  // Validate start/end in second div.
  EXPECT_TRUE(chunks[2].layer_selection_data->start.has_value());
  EXPECT_TRUE(chunks[2].layer_selection_data->end.has_value());
  start = chunks[2].layer_selection_data->start.value();
  EXPECT_EQ(start.type, gfx::SelectionBound::LEFT);
  EXPECT_EQ(start.edge_start, gfx::Point(0, 0));
  EXPECT_EQ(start.edge_end, gfx::Point(0, 10));

  end = chunks[2].layer_selection_data->end.value();
  EXPECT_EQ(end.type, gfx::SelectionBound::RIGHT);
  EXPECT_EQ(end.edge_start, gfx::Point(30, 0));
  EXPECT_EQ(end.edge_end, gfx::Point(30, 10));

  // Third div's chunk should no longer have an end value.
  EXPECT_FALSE(chunks[3].layer_selection_data);
}

TEST_F(SelectionBoundsRecorderTest, BoundsHidden) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      ::features::kSelectionEdgeVisibilityUsesFullEdge);

  LocalFrame* local_frame = GetDocument().GetFrame();
  LoadAhem(*local_frame);
  SetBodyInnerHTML(R"HTML(
    <style>body { margin: 0; font: 80px Ahem; }</style>
    <div id="container" style="width: 100px; height: 100px; overflow: hidden">
      X<br>X
    </div>
  )HTML");

  local_frame->Selection().SetHandleVisibleForTesting();
  local_frame->GetPage()->GetFocusController().SetFocusedFrame(local_frame);
  local_frame->Selection().SelectAll();
  UpdateAllLifecyclePhasesForTest();

  auto* host = local_frame->View()->RootCcLayer()->layer_tree_host();
  EXPECT_FALSE(host->selection().start.hidden);
  EXPECT_EQ(gfx::SelectionBound::LEFT, host->selection().start.type);
  EXPECT_EQ(gfx::Point(), host->selection().start.edge_start);
  EXPECT_EQ(gfx::Point(0, 80), host->selection().start.edge_end);
  // End bound's edge_start is at y=80 (inside the 100px clip), so the handle
  // is visible even though edge_end at y=160 is outside the clip.
  EXPECT_FALSE(host->selection().end.hidden);
  EXPECT_EQ(gfx::SelectionBound::RIGHT, host->selection().end.type);
  EXPECT_EQ(gfx::Point(80, 80), host->selection().end.edge_start);
  EXPECT_EQ(gfx::Point(80, 160), host->selection().end.edge_end);

  auto* container = GetElementById("container");
  container->scrollToForTesting(0, 59);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(host->selection().start.hidden);
  EXPECT_EQ(gfx::SelectionBound::LEFT, host->selection().start.type);
  EXPECT_EQ(gfx::Point(0, -59), host->selection().start.edge_start);
  EXPECT_EQ(gfx::Point(0, 21), host->selection().start.edge_end);
  // The end bound's edge_end is at y=101 (1px below the 100px clip), but
  // edge_start is at y=21 (inside the clip). The full edge is used for
  // visibility testing, so the handle should be visible.
  EXPECT_FALSE(host->selection().end.hidden);
  EXPECT_EQ(gfx::SelectionBound::RIGHT, host->selection().end.type);
  EXPECT_EQ(gfx::Point(80, 21), host->selection().end.edge_start);
  EXPECT_EQ(gfx::Point(80, 101), host->selection().end.edge_end);

  container->scrollToForTesting(0, 60);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(host->selection().start.hidden);
  EXPECT_EQ(gfx::SelectionBound::LEFT, host->selection().start.type);
  EXPECT_EQ(gfx::Point(0, -60), host->selection().start.edge_start);
  EXPECT_EQ(gfx::Point(0, 20), host->selection().start.edge_end);
  EXPECT_FALSE(host->selection().end.hidden);
  EXPECT_EQ(gfx::SelectionBound::RIGHT, host->selection().end.type);
  EXPECT_EQ(gfx::Point(80, 20), host->selection().end.edge_start);
  EXPECT_EQ(gfx::Point(80, 100), host->selection().end.edge_end);
}

// Regression test for crbug.com/451833352. When line-height > height on an
// input, the selection edge_end overflows the clip by several pixels. The
// selection handles should still be visible because part of the edge is within
// the clip.
TEST_F(SelectionBoundsRecorderTest, BoundsVisibleWithLineHeightOverflow) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      ::features::kSelectionEdgeVisibilityUsesFullEdge);

  LocalFrame* local_frame = GetDocument().GetFrame();
  LoadAhem(*local_frame);
  SetBodyInnerHTML(R"HTML(
    <style>
      body { margin: 0; }
      input {
        font: 10px/50px Ahem;
        height: 40px;
        padding: 0;
        border: 0;
        box-sizing: border-box;
      }
    </style>
    <input id="input" type="text" value="XXXX">
  )HTML");

  auto* input = GetElementById("input");
  input->Focus();
  local_frame->Selection().SetHandleVisibleForTesting();
  local_frame->GetPage()->GetFocusController().SetFocusedFrame(local_frame);
  local_frame->Selection().SelectAll();
  UpdateAllLifecyclePhasesForTest();

  auto* host = local_frame->View()->RootCcLayer()->layer_tree_host();
  // Both start and end handles should be visible even though the edge_end
  // extends below the input's clip due to line-height > height.
  EXPECT_FALSE(host->selection().start.hidden);
  EXPECT_FALSE(host->selection().end.hidden);
}

TEST_F(SelectionBoundsRecorderTest, ReplacedElementInResourceSubtree) {
  SetBodyInnerHTML(R"HTML(
    <svg width="200" height="200">
      <filter id="f"><feImage href="#g"/></filter>
      <g id="g">
        <foreignObject width="100" height="100">
          <img id="target_img" width="50" height="50">
        </foreignObject>
      </g>
    </svg>
    <div style="width: 100px; height: 100px; filter: url(#f)"></div>
  )HTML");

  LocalFrame* local_frame = GetDocument().GetFrame();
  local_frame->Selection().SetHandleVisibleForTesting();
  local_frame->GetPage()->GetFocusController().SetFocusedFrame(local_frame);
  local_frame->Selection().SelectAll();
  UpdateAllLifecyclePhasesForTest();

  LayoutObject* target_img = GetLayoutObjectByElementId("target_img");
  ASSERT_TRUE(target_img);
  EXPECT_TRUE(target_img->IsSelected());
  EXPECT_THAT(ContentDisplayItems(),
              testing::Contains(
                  IsSameId(target_img->Id(), DisplayItem::kSelectionTint)));
  auto* host = local_frame->View()->RootCcLayer()->layer_tree_host();
  EXPECT_NE(gfx::SelectionBound::EMPTY, host->selection().start.type);
  EXPECT_NE(gfx::SelectionBound::EMPTY, host->selection().end.type);

  LayoutObject* resource_g = GetLayoutObjectByElementId("g");
  ASSERT_TRUE(resource_g);

  PaintController paint_controller;
  {
    GraphicsContext context(paint_controller);
    paint_controller.UpdateCurrentPaintChunkProperties(
        PaintChunk::Id(resource_g->Id(), DisplayItem::kDrawingFirst),
        *resource_g, PropertyTreeState::Root());
    PaintInfo info(
        context, CullRect::Infinite(), PaintPhase::kForeground,
        /*descendant_painting_blocked=*/false,
        PaintFlag::kOmitCompositingInfo | PaintFlag::kPaintingResourceSubtree);
    resource_g->Paint(info);
  }
  const PaintArtifact& artifact = paint_controller.CommitNewDisplayItems();
  EXPECT_FALSE(artifact.GetDisplayItemList().IsEmpty());
  EXPECT_THAT(artifact.GetDisplayItemList(),
              testing::Not(testing::Contains(
                  IsSameId(target_img->Id(), DisplayItem::kSelectionTint))));
  for (const auto& chunk : artifact.GetPaintChunks()) {
    EXPECT_FALSE(chunk.layer_selection_data);
  }
}

}  // namespace blink
