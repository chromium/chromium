// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/layout/block_node.h"

#include "third_party/blink/renderer/core/dom/text.h"
#include "third_party/blink/renderer/core/layout/constraint_space_builder.h"
#include "third_party/blink/renderer/core/layout/length_utils.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"

namespace blink {
namespace {

using BlockNodeForTest = RenderingTest;

TEST_F(BlockNodeForTest, IsFloatingForOutOfFlowFloating) {
  SetBodyInnerHTML(R"HTML(
    <!DOCTYPE html>
    <style>
    #container {
      float: left;
      position: absolute;
    }
    </style>
    <div id=container></div>
  )HTML");
  BlockNode container(GetLayoutBoxByElementId("container"));
  EXPECT_FALSE(container.IsFloating());
}

TEST_F(BlockNodeForTest, ChildInlineAndBlock) {
  SetBodyInnerHTML(R"HTML(
    <!DOCTYPE html>
    <div id=container>Hello!<div></div></div>
  )HTML");
  BlockNode container(GetLayoutBoxByElementId("container"));
  LayoutInputNode child1 = container.FirstChild();
  EXPECT_TRUE(child1 && child1.IsBlock());
  LayoutInputNode child2 = child1.NextSibling();
  EXPECT_TRUE(child2 && child2.IsBlock());
  LayoutInputNode child3 = child2.NextSibling();
  EXPECT_EQ(child3, nullptr);
}

TEST_F(BlockNodeForTest, ChildBlockAndInline) {
  SetBodyInnerHTML(R"HTML(
    <!DOCTYPE html>
    <div id=container><div></div>Hello!</div>
  )HTML");
  BlockNode container(GetLayoutBoxByElementId("container"));
  LayoutInputNode child1 = container.FirstChild();
  EXPECT_TRUE(child1 && child1.IsBlock());
  LayoutInputNode child2 = child1.NextSibling();
  EXPECT_TRUE(child2 && child2.IsBlock());
  LayoutInputNode child3 = child2.NextSibling();
  EXPECT_EQ(child3, nullptr);
}

TEST_F(BlockNodeForTest, ChildFloatBeforeBlock) {
  SetBodyInnerHTML(R"HTML(
    <!DOCTYPE html>
    <style>
      float { float: left; }
    </style>
    <div id=container><float></float><div></div></div>
  )HTML");
  BlockNode container(GetLayoutBoxByElementId("container"));
  LayoutInputNode child1 = container.FirstChild();
  EXPECT_TRUE(child1 && child1.IsBlock());
  LayoutInputNode child2 = child1.NextSibling();
  EXPECT_TRUE(child2 && child2.IsBlock());
  LayoutInputNode child3 = child2.NextSibling();
  EXPECT_EQ(child3, nullptr);
}

TEST_F(BlockNodeForTest, ChildFloatBeforeInline) {
  SetBodyInnerHTML(R"HTML(
    <!DOCTYPE html>
    <style>
      float { float: left; }
    </style>
    <div id=container><float></float>Hello!</div>
  )HTML");
  BlockNode container(GetLayoutBoxByElementId("container"));
  LayoutInputNode child1 = container.FirstChild();
  EXPECT_TRUE(child1 && child1.IsInline());
  LayoutInputNode child2 = child1.NextSibling();
  EXPECT_EQ(child2, nullptr);
}

TEST_F(BlockNodeForTest, ChildFloatAfterInline) {
  SetBodyInnerHTML(R"HTML(
    <!DOCTYPE html>
    <style>
      float { float: left; }
    </style>
    <div id=container>Hello<float></float></div>
  )HTML");
  BlockNode container(GetLayoutBoxByElementId("container"));
  LayoutInputNode child1 = container.FirstChild();
  EXPECT_TRUE(child1 && child1.IsInline());
  LayoutInputNode child2 = child1.NextSibling();
  EXPECT_EQ(child2, nullptr);
}

TEST_F(BlockNodeForTest, ChildFloatOnly) {
  SetBodyInnerHTML(R"HTML(
    <!DOCTYPE html>
    <style>
      float { float: left; }
    </style>
    <div id=container><float></float></div>
  )HTML");
  BlockNode container(GetLayoutBoxByElementId("container"));
  LayoutInputNode child1 = container.FirstChild();
  EXPECT_TRUE(child1 && child1.IsBlock());
  LayoutInputNode child2 = child1.NextSibling();
  EXPECT_EQ(child2, nullptr);
}

TEST_F(BlockNodeForTest, ChildFloatWithSpaces) {
  SetBodyInnerHTML(R"HTML(
    <!DOCTYPE html>
    <style>
      float { float: left; }
    </style>
    <div id=container>
      <float></float>
    </div>
  )HTML");
  BlockNode container(GetLayoutBoxByElementId("container"));
  LayoutInputNode child1 = container.FirstChild();
  EXPECT_TRUE(child1 && child1.IsBlock());
  LayoutInputNode child2 = child1.NextSibling();
  EXPECT_EQ(child2, nullptr);
}

TEST_F(BlockNodeForTest, ChildOofBeforeInline) {
  SetBodyInnerHTML(R"HTML(
    <!DOCTYPE html>
    <style>
      oof { position: absolute; }
    </style>
    <div id=container><oof></oof>Hello!</div>
  )HTML");
  BlockNode container(GetLayoutBoxByElementId("container"));
  LayoutInputNode child1 = container.FirstChild();
  EXPECT_TRUE(child1 && child1.IsInline());
  LayoutInputNode child2 = child1.NextSibling();
  EXPECT_EQ(child2, nullptr);
}

TEST_F(BlockNodeForTest, ChildOofAfterInline) {
  SetBodyInnerHTML(R"HTML(
    <!DOCTYPE html>
    <style>
      oof { position: absolute; }
    </style>
    <div id=container>Hello!<oof></oof></div>
  )HTML");
  BlockNode container(GetLayoutBoxByElementId("container"));
  LayoutInputNode child1 = container.FirstChild();
  EXPECT_TRUE(child1 && child1.IsInline());
  LayoutInputNode child2 = child1.NextSibling();
  EXPECT_EQ(child2, nullptr);
}

// crbug.com/1107291
TEST_F(BlockNodeForTest, MinContentForControls) {
  SetBodyInnerHTML(R"HTML(
    <div style="display: flex;">
      <select id="box1" style="border: solid 2px blue; flex: 0; width: 10%;">
      </select>
      <input id="box2" type=file
          style="border: solid 2px blue; flex: 0; width: 10%;">
      <marquee id="box3" style="border: solid 2px blue; flex: 0;">foo</marquee>
    </div>)HTML");
  const char* ids[] = {"box1", "box2", "box3"};
  constexpr int kExpectedMinWidth = 4;

  // The space doesn't matter for this test.
  const auto space =
      ConstraintSpaceBuilder(WritingMode::kHorizontalTb,
                             {WritingMode::kHorizontalTb, TextDirection::kLtr},
                             /* is_new_fc */ true)
          .ToConstraintSpace();

  for (const auto* id : ids) {
    BlockNode box(GetLayoutBoxByElementId(id));
    MinMaxSizes sizes =
        box.ComputeMinMaxSizes(WritingMode::kHorizontalTb, SizeType::kContent,
                               space, MinMaxSizesInput::Unconstrained())
            .sizes;
    EXPECT_EQ(LayoutUnit(kExpectedMinWidth), sizes.min_size);
  }
}

// crbug.com/592003422
TEST_F(BlockNodeForTest, CollapsedTextNeedsLayoutPreservedUntilFinishLayout) {
  SetBodyInnerHTML(R"HTML(
    <!DOCTYPE html>
    <style>
      #container { white-space: pre-line; }
      #oof { position: absolute; }
      #flt { float: left; width: 10px; height: 10px; }
    </style>
    <div id="container">a<div id="oof"></div>b<div id="flt"></div>c</div>
  )HTML");

  Element* container_el = GetElementById("container");
  auto* leading_text = To<Text>(container_el->firstChild());
  auto* oof_el = GetElementById("oof");
  auto* middle_text = To<Text>(oof_el->nextSibling());
  auto* flt_el = GetElementById("flt");
  auto* trailing_text = To<Text>(flt_el->nextSibling());

  LayoutBox* container_box = GetLayoutBoxByElementId("container");

  // Collapse all text nodes so the container switches from inline formatting
  // context to block-level children (floats / out-of-flow).
  leading_text->setData(" ");
  middle_text->setData(" ");
  trailing_text->setData(" ");
  GetDocument().UpdateStyleAndLayoutTree();

  LayoutObject* leading_layout = leading_text->GetLayoutObject();
  LayoutObject* middle_layout = middle_text->GetLayoutObject();
  LayoutObject* trailing_layout = trailing_text->GetLayoutObject();
  ASSERT_TRUE(leading_layout && leading_layout->IsText());
  ASSERT_TRUE(middle_layout && middle_layout->IsText());
  ASSERT_TRUE(trailing_layout && trailing_layout->IsText());
  EXPECT_TRUE(leading_layout->NeedsLayout());
  EXPECT_TRUE(middle_layout->NeedsLayout());
  EXPECT_TRUE(trailing_layout->NeedsLayout());

  BlockNode container(container_box);
  LayoutInputNode child1 = container.FirstChild();
  ASSERT_TRUE(child1 && child1.IsBlock());
  EXPECT_EQ(child1.GetLayoutBox(), oof_el->GetLayoutObject());
  EXPECT_TRUE(leading_layout->NeedsLayout());
  EXPECT_TRUE(middle_layout->NeedsLayout());
  EXPECT_TRUE(trailing_layout->NeedsLayout());

  LayoutInputNode child2 = child1.NextSibling();
  ASSERT_TRUE(child2 && child2.IsBlock());
  EXPECT_EQ(child2.GetLayoutBox(), flt_el->GetLayoutObject());
  EXPECT_TRUE(leading_layout->NeedsLayout());
  EXPECT_TRUE(middle_layout->NeedsLayout());
  EXPECT_TRUE(trailing_layout->NeedsLayout());

  EXPECT_EQ(child2.NextSibling(), nullptr);
  EXPECT_TRUE(leading_layout->NeedsLayout());
  EXPECT_TRUE(middle_layout->NeedsLayout());
  EXPECT_TRUE(trailing_layout->NeedsLayout());

  const auto space =
      ConstraintSpaceBuilder(WritingMode::kHorizontalTb,
                             {WritingMode::kHorizontalTb, TextDirection::kLtr},
                             /*is_new_fc=*/true)
          .ToConstraintSpace();
  container.ComputeMinMaxSizes(WritingMode::kHorizontalTb, SizeType::kContent,
                               space, MinMaxSizesInput::Unconstrained());
  EXPECT_TRUE(leading_layout->NeedsLayout());
  EXPECT_TRUE(middle_layout->NeedsLayout());
  EXPECT_TRUE(trailing_layout->NeedsLayout());

  // Actual layout commits the new fragment and clears NeedsLayout on the
  // skipped collapsed text nodes.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(container_box->NeedsLayout());
  EXPECT_FALSE(leading_layout->NeedsLayout());
  EXPECT_FALSE(middle_layout->NeedsLayout());
  EXPECT_FALSE(trailing_layout->NeedsLayout());
}

// crbug.com/592003422
TEST_F(BlockNodeForTest, CollapsedTextOnlyAndContentEditableClearsNeedsLayout) {
  SetBodyInnerHTML(R"HTML(
    <!DOCTYPE html>
    <style>
      div { white-space: pre-line; }
    </style>
    <div id="only-space">x</div>
    <div id="editable" contenteditable>y</div>
  )HTML");

  auto* space_text = To<Text>(GetElementById("only-space")->firstChild());
  auto* editable_text = To<Text>(GetElementById("editable")->firstChild());
  space_text->setData(" ");
  editable_text->setData(" ");
  GetDocument().UpdateStyleAndLayoutTree();

  LayoutObject* space_layout = space_text->GetLayoutObject();
  LayoutObject* editable_layout = editable_text->GetLayoutObject();
  ASSERT_TRUE(space_layout && space_layout->IsText());
  ASSERT_TRUE(editable_layout && editable_layout->IsText());
  EXPECT_TRUE(space_layout->NeedsLayout());
  EXPECT_TRUE(editable_layout->NeedsLayout());

  BlockNode space_node(GetLayoutBoxByElementId("only-space"));
  BlockNode editable_node(GetLayoutBoxByElementId("editable"));
  EXPECT_EQ(space_node.FirstChild(), nullptr);
  EXPECT_EQ(editable_node.FirstChild(), nullptr);
  EXPECT_TRUE(space_layout->NeedsLayout());
  EXPECT_TRUE(editable_layout->NeedsLayout());

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(space_layout->NeedsLayout());
  EXPECT_FALSE(editable_layout->NeedsLayout());
}

}  // namespace
}  // namespace blink
