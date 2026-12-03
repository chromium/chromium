// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/layout/inline/score_line_breaker.h"

#include "third_party/blink/renderer/core/layout/box_fragment_builder.h"
#include "third_party/blink/renderer/core/layout/constraint_space_builder.h"
#include "third_party/blink/renderer/core/layout/exclusions/exclusion_area.h"
#include "third_party/blink/renderer/core/layout/inline/fragment_item.h"
#include "third_party/blink/renderer/core/layout/inline/fragment_items.h"
#include "third_party/blink/renderer/core/layout/inline/inline_child_layout_context.h"
#include "third_party/blink/renderer/core/layout/inline/inline_cursor.h"
#include "third_party/blink/renderer/core/layout/inline/inline_layout_algorithm.h"
#include "third_party/blink/renderer/core/layout/inline/inline_node.h"
#include "third_party/blink/renderer/core/layout/inline/leading_floats.h"
#include "third_party/blink/renderer/core/layout/inline/line_break_point.h"
#include "third_party/blink/renderer/core/layout/inline/line_breaker.h"
#include "third_party/blink/renderer/core/layout/inline/line_info_list.h"
#include "third_party/blink/renderer/core/layout/inline/line_widths.h"
#include "third_party/blink/renderer/core/layout/inline/physical_line_box_fragment.h"
#include "third_party/blink/renderer/core/layout/layout_result.h"
#include "third_party/blink/renderer/core/layout/physical_box_fragment.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"

namespace blink {

namespace {

LayoutUnit FragmentWidth(const InlineNode& node) {
  const PhysicalBoxFragment* fragment =
      node.GetLayoutBox()->GetPhysicalFragment(0);
  return fragment->Size().width;
}

void TestLinesAreContiguous(const LineInfoList& line_info_list) {
  for (wtf_size_t i = 1; i < line_info_list.Size(); ++i) {
    EXPECT_EQ(line_info_list[i].Start(),
              line_info_list[i - 1].GetBreakToken()->Start());
  }
}

void ExpectAllFragmentsReferenceLiveLayoutObjects(
    const PhysicalBoxFragment& fragment) {
  EXPECT_FALSE(fragment.IsLayoutObjectDestroyedOrMoved());
  if (!fragment.IsLayoutObjectDestroyedOrMoved()) {
    if (Node* node = fragment.GetNode()) {
      EXPECT_EQ(node->GetLayoutObject(), fragment.GetLayoutObject());
    }
  }
  for (const PhysicalFragmentLink& child : fragment.Children()) {
    EXPECT_FALSE(child->IsLayoutObjectDestroyedOrMoved());
    if (const auto* child_box = DynamicTo<PhysicalBoxFragment>(child.get())) {
      ExpectAllFragmentsReferenceLiveLayoutObjects(*child_box);
    }
  }
  if (const FragmentItems* items = fragment.Items()) {
    for (const FragmentItem& item : items->Items()) {
      EXPECT_FALSE(item.IsLayoutObjectDestroyedOrMoved());
      if (const PhysicalBoxFragment* item_box = item.BoxFragment()) {
        ExpectAllFragmentsReferenceLiveLayoutObjects(*item_box);
      }
    }
  }
}

}  // namespace

class ScoreLineBreakerTest : public RenderingTest {
 public:
  void RunUntilSuspended(ScoreLineBreaker& breaker,
                         ScoreLineBreakContext& context) {
    LineInfoList& line_info_list = context.GetLineInfoList();
    line_info_list.Clear();
    LineBreakPoints& break_points = context.GetLineBreakPoints();
    break_points.clear();
    context.DidCreateLine(/*is_end_paragraph*/ true);
    LeadingFloats empty_leading_floats;
    for (;;) {
      breaker.OptimalBreakPoints(empty_leading_floats, context);
      if (!context.IsActive() || !breaker.BreakToken() ||
          line_info_list.IsEmpty()) {
        break;
      }

      // Consume the first line in `line_info_list`.
      const LineInfo& line_info = line_info_list.Front();
      const bool is_end_paragraph = line_info.IsEndParagraph();
      line_info_list.RemoveFront();
      context.DidCreateLine(is_end_paragraph);
    }
  }

  Vector<float> ComputeScores(const InlineNode& node) {
    const LayoutUnit width = FragmentWidth(node);
    ConstraintSpace space = ConstraintSpaceForAvailableSize(width);
    LineWidths line_widths(width);
    const InlineBreakToken* break_token = nullptr;
    ExclusionSpace exclusion_space;
    ScoreLineBreaker optimizer(node, space, line_widths, break_token,
                               &exclusion_space);
    Vector<float> scores;
    optimizer.SetScoresOutForTesting(&scores);
    LeadingFloats empty_leading_floats;
    ScoreLineBreakContextOf<kMaxLinesForOptimal> context;
    optimizer.OptimalBreakPoints(empty_leading_floats, context);
    return scores;
  }

  void PositionLeadingFloatsForTest(const InlineNode& node,
                                    const ConstraintSpace& space,
                                    ExclusionSpace& exclusion_space,
                                    LeadingFloats& leading_floats) {
    const ComputedStyle& style = node.Style();
    BoxFragmentBuilder container_builder(node, &style, space,
                                         style.GetWritingDirection(),
                                         /*previous_break_token=*/nullptr);
    SimpleInlineChildLayoutContext context(node, &container_builder);
    InlineLayoutAlgorithm algorithm(node, space, /*break_token=*/nullptr,
                                    /*column_spanner_path=*/nullptr, &context);
    algorithm.PositionLeadingFloats(exclusion_space, leading_floats);
  }

  void RunScoreLineBreakerWithLeadingFloats(const InlineNode& node,
                                            wtf_size_t expected_leading_floats,
                                            bool balance,
                                            ScoreLineBreakContext& context) {
    const LayoutUnit width = FragmentWidth(node);
    ConstraintSpace space = ConstraintSpaceForAvailableSize(width);
    ExclusionSpace exclusion_space(space.GetExclusionSpace());
    LeadingFloats leading_floats;
    PositionLeadingFloatsForTest(node, space, exclusion_space, leading_floats);
    ASSERT_EQ(leading_floats.Count(), expected_leading_floats);

    const LayoutOpportunityVector opportunities =
        exclusion_space.AllLayoutOpportunities(
            {space.GetBfcOffset().line_offset, LayoutUnit()},
            space.AvailableSize().inline_size, space.Direction());
    LineWidths line_widths;
    ASSERT_TRUE(line_widths.Set(node, opportunities));

    ScoreLineBreaker optimizer(node, space, line_widths,
                               /*break_token=*/nullptr, &exclusion_space);
    if (balance) {
      optimizer.BalanceBreakPoints(leading_floats, context);
    } else {
      optimizer.OptimalBreakPoints(leading_floats, context);
    }
  }
};

TEST_F(ScoreLineBreakerTest, LastLines) {
  LoadAhem();
  SetBodyInnerHTML(R"HTML(
    <!DOCTYPE html>
    <style>
    #target {
      font-family: Ahem;
      font-size: 10px;
      width: 10ch;
    }
    </style>
    <div id="target">
      1234 67 90
      234 67 901
      34 678 012
      456 89 123
      567 901 34
      678 012 45
    </div>
  )HTML");
  const InlineNode node = GetInlineNodeByElementId("target");
  const LayoutUnit width = FragmentWidth(node);
  ConstraintSpace space = ConstraintSpaceForAvailableSize(width);
  LineWidths line_widths(width);
  ScoreLineBreakContextOf<kMaxLinesForOptimal> context;
  LineInfoList& line_info_list = context.GetLineInfoList();
  const InlineBreakToken* break_token = nullptr;
  ExclusionSpace exclusion_space;
  ScoreLineBreaker optimizer(node, space, line_widths, break_token,
                             &exclusion_space);

  // Run the optimizer from the beginning of the `target`. This should cache
  // `optimizer.MaxLines()` lines.
  LeadingFloats empty_leading_floats;
  optimizer.OptimalBreakPoints(empty_leading_floats, context);
  EXPECT_EQ(line_info_list.Size(), optimizer.MaxLines());
  TestLinesAreContiguous(line_info_list);

  // Then continue until `ScoreLineBreaker` consumes all lines in the block.
  wtf_size_t count = 0;
  for (; context.IsActive(); ++count) {
    // Consume the first line in `line_info_list`.
    bool is_cached = false;
    const LineInfo& line_info0 = line_info_list.Get(break_token, is_cached);
    EXPECT_TRUE(is_cached);
    EXPECT_EQ(line_info_list.Size(), optimizer.MaxLines() - 1);
    break_token = line_info0.GetBreakToken();
    // Running again should cache one more line.
    optimizer.OptimalBreakPoints(empty_leading_floats, context);
    EXPECT_EQ(line_info_list.Size(), optimizer.MaxLines());
    TestLinesAreContiguous(line_info_list);
  }
  // All is done. The `BreakToken` should be null, and there should be 6 lines.
  EXPECT_FALSE(line_info_list.Back().GetBreakToken());
  constexpr wtf_size_t target_num_lines = 6;
  EXPECT_EQ(count, target_num_lines - optimizer.MaxLines());
}

TEST_F(ScoreLineBreakerTest, BalanceMaxLinesExceeded) {
  LoadAhem();
  SetBodyInnerHTML(R"HTML(
    <!DOCTYPE html>
    <style>
    #target {
      font-family: Ahem;
      font-size: 10px;
      width: 10ch;
      text-wrap: balance;
    }
    </style>
    <div id="target">
      123 56 89 123 56 89
      123 56 89 123 56 89
      123 56 89 123 56 89
      123 56 89 123 56 89
      123 56 89 123 56 89
      X
    </div>
  )HTML");
  const LayoutBlockFlow* target = GetLayoutBlockFlowByElementId("target");
  InlineCursor cursor(*target);
  cursor.MoveToLastLine();
  cursor.MoveToNext();
  // Neitehr `balance` nor `pretty` should be applied.
  EXPECT_EQ(cursor.Current()->Type(), FragmentItem::kText);
  EXPECT_EQ(cursor.Current()->TextLength(), 1u);
}

class BlockInInlineTest : public ScoreLineBreakerTest,
                          public testing::WithParamInterface<int> {};
INSTANTIATE_TEST_SUITE_P(ScoreLineBreakerTest,
                         BlockInInlineTest,
                         testing::Range(0, 4));

TEST_P(BlockInInlineTest, BeforeAfter) {
  LoadAhem();
  const int test_index = GetParam();
  const bool has_before = test_index & 1;
  const bool has_after = test_index & 2;
  SetBodyInnerHTML(StrCat({
      R"HTML(
    <!DOCTYPE html>
    <style>
    #target {
      font-family: Ahem;
      font-size: 10px;
      width: 10ch;
    }
    </style>
    <div id="target">
      <span>)HTML",
      has_before ? "Before 89 1234 6789 1234 6789 1234 6789 12" : "",
      R"HTML(<div>
        Inside 89 1234 6789 1234 6789 1234 6789 12
      </div>)HTML",
      has_after ? "After 789 1234 6789 1234 6789 1234 6789 12" : "",
      R"HTML(</span>
    </div>
  )HTML"}));
  const InlineNode node = GetInlineNodeByElementId("target");
  const LayoutUnit width = FragmentWidth(node);
  ConstraintSpace space = ConstraintSpaceForAvailableSize(width);
  LineWidths line_widths(width);
  ScoreLineBreakContextOf<kMaxLinesForOptimal> context;
  LineInfoList& line_info_list = context.GetLineInfoList();
  LineBreakPoints& break_points = context.GetLineBreakPoints();
  ExclusionSpace exclusion_space;
  ScoreLineBreaker optimizer(node, space, line_widths,
                             /*break_token*/ nullptr, &exclusion_space);
  // The `ScoreLineBreaker` should suspend at before the block-in-inline.
  RunUntilSuspended(optimizer, context);
  if (has_before) {
    // The content before the block-in-inline should be optimized.
    EXPECT_NE(break_points.size(), 0u);
  } else {
    // The content before the block-in-inline is just a `<span>`.
    EXPECT_EQ(break_points.size(), 0u);
    EXPECT_EQ(line_info_list.Size(), 1u);
    EXPECT_TRUE(line_info_list[0].HasForcedBreak());
  }

  // Then the block-in-inline comes. Since it's like an atomic inline, it's not
  // optimized.
  RunUntilSuspended(optimizer, context);
  EXPECT_EQ(break_points.size(), 0u);
  EXPECT_EQ(line_info_list.Size(), 1u);
  EXPECT_TRUE(line_info_list[0].IsBlockInInline());
  EXPECT_TRUE(line_info_list[0].HasForcedBreak());

  // Then the content after the block-in-inline.
  RunUntilSuspended(optimizer, context);
  if (has_after) {
    EXPECT_NE(break_points.size(), 0u);
  } else {
    EXPECT_EQ(break_points.size(), 0u);
    EXPECT_EQ(line_info_list.Size(), 1u);
  }
}

TEST_F(ScoreLineBreakerTest, ForcedBreak) {
  LoadAhem();
  SetBodyInnerHTML(R"HTML(
    <!DOCTYPE html>
    <style>
    #target {
      font-family: Ahem;
      font-size: 10px;
      width: 10em;
    }
    </style>
    <div id="target">
      1234 6789 12<br>
      1234 6789
      1234 6789
      12
    </div>
  )HTML");
  const InlineNode node = GetInlineNodeByElementId("target");
  const LayoutUnit width = FragmentWidth(node);
  ConstraintSpace space = ConstraintSpaceForAvailableSize(width);
  LineWidths line_widths(width);
  ScoreLineBreakContextOf<kMaxLinesForOptimal> context;
  LineInfoList& line_info_list = context.GetLineInfoList();
  LineBreakPoints& break_points = context.GetLineBreakPoints();
  const InlineBreakToken* break_token = nullptr;
  ExclusionSpace exclusion_space;
  ScoreLineBreaker optimizer(node, space, line_widths, break_token,
                             &exclusion_space);

  // Run the optimizer from the beginning of the `target`. This should stop at
  // `<br>` so that paragraphs separated by forced breaks are optimized
  // separately.
  //
  // Since the paragraphs has only 2 break candidates, it should return two
  // `LineInfo` without the optimization.
  LeadingFloats empty_leading_floats;
  optimizer.OptimalBreakPoints(empty_leading_floats, context);
  EXPECT_EQ(break_points.size(), 0u);
  EXPECT_EQ(line_info_list.Size(), 2u);

  // Pretend all the lines are consumed.
  EXPECT_TRUE(optimizer.BreakToken());
  line_info_list.Clear();
  context.DidCreateLine(/*is_end_paragraph*/ true);

  // Run the optimizer again to continue. This should run up to the end of
  // `target`. It has 4 break candidates so the optimization should apply.
  optimizer.OptimalBreakPoints(empty_leading_floats, context);
  EXPECT_EQ(break_points.size(), 3u);
  // `line_info_list` should be partially cleared, only after break points were
  // different.
  EXPECT_NE(line_info_list.Size(), 3u);
}

struct DisabledByLineBreakerData {
  bool disabled;
  const char* html;
} disabled_by_line_breaker_data[] = {
    // Normal, should not be disabled.
    {false, R"HTML(
      <div id="target">
        0123 5678
        1234 6789
        234 67890
        45
      </div>
    )HTML"},
    // Overflowing lines should disable.
    {true, R"HTML(
      <div id="target">
        0123 5678
        123456789012
        23 567 90
        45
      </div>
    )HTML"},
    // `overflow-wrap` should be ok, except...
    {false, R"HTML(
      <div id="target" style="overflow-wrap: anywhere">
        0123 5678
        1234 6789
        23 567 90
        45
      </div>
    )HTML"},
    {false, R"HTML(
      <div id="target" style="overflow-wrap: break-word">
        0123 5678
        1234 6789
        23 567 90
        45
      </div>
    )HTML"},
    // ...when there're overflows.
    {true, R"HTML(
      <div id="target" style="overflow-wrap: anywhere">
        0123 5678
        123456789012
        23 567 90
        45
      </div>
    )HTML"},
    {true, R"HTML(
      <div id="target" style="overflow-wrap: break-word">
        0123 5678
        123456789012
        23 567 90
        45
      </div>
    )HTML"},
    // `break-sapces` is not supported.
    {true, R"HTML(
      <div id="target" style="white-space: break-spaces; text-wrap: pretty">0123 5678 1234 6789 23 567 90 45</div>
    )HTML"},
    // `box-decoration-break: clone` is not supported.
    {true, R"HTML(
      <div id="target">
        0123 5678
        1234 6789
        23 <span style="-webkit-box-decoration-break: clone">567</span> 90
        45
      </div>
    )HTML"}};

class DisabledByLineBreakerTest
    : public ScoreLineBreakerTest,
      public testing::WithParamInterface<DisabledByLineBreakerData> {};

INSTANTIATE_TEST_SUITE_P(ScoreLineBreakerTest,
                         DisabledByLineBreakerTest,
                         testing::ValuesIn(disabled_by_line_breaker_data));

TEST_P(DisabledByLineBreakerTest, Data) {
  const auto& data = GetParam();
  LoadAhem();
  SetBodyInnerHTML(String(R"HTML(
    <!DOCTYPE html>
    <style>
    #target {
      font-family: Ahem;
      font-size: 10px;
      width: 10ch;
      text-wrap: pretty;
    }
    </style>
  )HTML") + data.html);
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kTextWrapBalance));
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kTextWrapPretty));

  const InlineNode node = GetInlineNodeByElementId("target");
  const LayoutUnit width = FragmentWidth(node);
  ConstraintSpace space = ConstraintSpaceForAvailableSize(width);
  LineWidths line_widths(width);
  ScoreLineBreakContextOf<kMaxLinesForOptimal> context;
  const InlineBreakToken* break_token = nullptr;
  ExclusionSpace exclusion_space;
  ScoreLineBreaker optimizer(node, space, line_widths, break_token,
                             &exclusion_space);
  LeadingFloats empty_leading_floats;
  optimizer.OptimalBreakPoints(empty_leading_floats, context);
  EXPECT_FALSE(context.IsActive());
  if (data.disabled) {
    EXPECT_EQ(context.GetLineBreakPoints().size(), 0u);
  } else {
    EXPECT_NE(context.GetLineBreakPoints().size(), 0u);
  }
}

// Test when `InlineLayoutAlgorithm::Layout` runs `LineBreaker` twice for
// the same line, to retry line breaking due to float placements.
TEST_F(ScoreLineBreakerTest, FloatRetry) {
  SetBodyInnerHTML(R"HTML(
    <!DOCTYPE html>
    <style>
    .container {
      font-size: 16px;
      text-wrap: pretty;
      width: 110px;
    }
    .float {
      float: right;
      width: 50px;
      height: 50px;
    }
    </style>
    <div class="container">
      <div class="float"></div>
      Blah.
      <div class="float"></div>
      Blah blah blah.
    </div>
  )HTML");
  // Test pass if it doesn't crash.
}

TEST_F(ScoreLineBreakerTest, Ruby) {
  SetBodyInnerHTML(R"HTML(
    <!DOCTYPE html>
    <style>
    #container {
      font-size: 16px;
      text-wrap: balance;
      width: 110px;
    }
    </style>
    <div id="container">
      <ruby>ruby<ruby>
    </div>
  )HTML");
  const LayoutBlockFlow* container = GetLayoutBlockFlowByElementId("container");
  const InlineNodeData* inline_node_data = container->GetInlineNodeData();
  ASSERT_TRUE(inline_node_data);
  EXPECT_TRUE(inline_node_data->IsScoreLineBreakDisabled());
}

TEST_F(ScoreLineBreakerTest, Zoom) {
  LoadAhem();
  SetBodyInnerHTML(R"HTML(
    <!DOCTYPE html>
    <style>
    #target {
      font-family: Ahem;
      font-size: 10px;
      width: 10ch;
    }
    </style>
    <div id="target">
      012 45 789
      012 45 789
      012 45 789
      012
    </div>
  )HTML");
  const InlineNode target = GetInlineNodeByElementId("target");
  Vector<float> scores = ComputeScores(target);

  constexpr float zoom = 2;
  GetFrame().SetLayoutZoomFactor(zoom);
  UpdateAllLifecyclePhasesForTest();
  const Vector<float> scores2 = ComputeScores(target);

  // The scores should be the same even when `EffectiveZoom()` are different.
  EXPECT_EQ(scores.size(), scores2.size());
  for (wtf_size_t i = 0; i < scores.size(); ++i) {
    const float zoomed_score = scores[i] * zoom;
    if (fabs(zoomed_score - scores2[i]) < 3) {
      continue;  // Ignore floating point errors.
    }
    EXPECT_EQ(zoomed_score, scores2[i]) << i;
  }
}

TEST_F(ScoreLineBreakerTest, UseCountNotCountedForWrap) {
  SetBodyInnerHTML(R"HTML(
    <div>012</div>
  )HTML");
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kTextWrapBalance));
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kTextWrapPretty));
}

TEST_F(ScoreLineBreakerTest, UseCountNotCountedForBalance) {
  SetBodyInnerHTML(R"HTML(
    <div style="text-wrap: balance">012</div>
  )HTML");
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kTextWrapBalance));
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kTextWrapPretty));
}

TEST_F(ScoreLineBreakerTest, LineCountMismatchFallback) {
  LoadAhem();
  // Construct a case where the optimal layout might prefer a different line
  // count than the greedy layout.
  SetBodyInnerHTML(R"HTML(
    <!DOCTYPE html>
    <style>
    #target {
      font-family: Ahem;
      font-size: 10px;
      width: 10ch;
      text-align: justify;
      text-wrap: pretty;
    }
    </style>
    <div id="target">
      123 567&shy;90 123 567 90 123&shy;56 890 12 45 7890
    </div>
  )HTML");

  const InlineNode node = GetInlineNodeByElementId("target");
  const LayoutUnit width = FragmentWidth(node);
  ConstraintSpace space = ConstraintSpaceForAvailableSize(width);
  LineWidths line_widths(width);
  ScoreLineBreakContextOf<kMaxLinesForOptimal> context;
  const InlineBreakToken* break_token = nullptr;
  ExclusionSpace exclusion_space;
  ScoreLineBreaker optimizer(node, space, line_widths, break_token,
                             &exclusion_space);
  LeadingFloats empty_leading_floats;
  optimizer.OptimalBreakPoints(empty_leading_floats, context);

  // If a mismatch was detected, it should have safely fallen back to greedy,
  // leaving the break points empty. If it succeeded, the sizes must match.
  if (!context.GetLineBreakPoints().empty()) {
    EXPECT_EQ(context.GetLineInfoList().Size(),
              context.GetLineBreakPoints().size());
  }
}

struct UnconsumedLeadingFloatMulticolData {
  const char* text_wrap;
  const char* extra_p_style;
  const char* nowrap_text;
} unconsumed_leading_float_multicol_data[] = {
    {"pretty", "", "wwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwww"},
    {"balance", "", "wwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwww"},
    {"pretty", "text-indent: 200px;", "wwwwwwww"},
    {"balance", "text-indent: 200px;", "wwwwwwww"},
};

class UnconsumedLeadingFloatMulticolTest
    : public ScoreLineBreakerTest,
      public testing::WithParamInterface<UnconsumedLeadingFloatMulticolData> {};

INSTANTIATE_TEST_SUITE_P(
    ScoreLineBreakerTest,
    UnconsumedLeadingFloatMulticolTest,
    testing::ValuesIn(unconsumed_leading_float_multicol_data));

TEST_P(UnconsumedLeadingFloatMulticolTest, ContainerQueryRelayout) {
  const auto& data = GetParam();
  LoadAhem();
  SetBodyInnerHTML(StrCat({
      R"HTML(
    <!DOCTYPE html>
    <style>
    body { margin: 0; font: 16px/20px Ahem; }
    #m { columns: 3; column-fill: auto; height: 150px; width: 750px; gap: 0; }
    #w { float: right; width: 20px; height: 200px; }
    #v { float: right; clear: right; }
    #p { text-wrap: )HTML",
      data.text_wrap, "; ", data.extra_p_style,
      R"HTML( }
    #h { float: left; width: 0; height: 0; }
    #g { text-wrap-mode: nowrap; }
    #f { float: left; clear: left; width: 78%; margin-right: -78%; }
    #a { float: left; width: 100px; height: 60px; contain: size; }
    #d { container: d / inline-size; }
    #cut { height: 300px; }
    @container d (max-width: 149px) { #cut { display: contents; } }
    #e { container: e / inline-size; height: 70px; contain: size; }
    </style>
    <div id="m">
      <div id="w"></div>
      <div id="v">wwww</div>
      <div style="display: flow-root">
        <div style="height: 50px"></div>
        <div id="p"><div id="h"></div><span id="g"><div id="f"><div id="a"></div><div id="d"><div style="height: 40px"></div><div id="cut"><div id="e"></div></div></div></div>)HTML",
      data.nowrap_text,
      R"HTML(</span></div>
      </div>
    </div>
  )HTML"}));

  const LayoutBox* multicol = GetLayoutBoxByElementId("m");
  ASSERT_TRUE(multicol);
  ASSERT_GT(multicol->PhysicalFragmentCount(), 0u);
  ExpectAllFragmentsReferenceLiveLayoutObjects(
      *multicol->GetPhysicalFragment(0));

  Element* cut = GetElementById("cut");
  ASSERT_TRUE(cut);
  EXPECT_FALSE(cut->GetLayoutObject());

  Element* e = GetElementById("e");
  ASSERT_TRUE(e);
  ASSERT_TRUE(e->GetLayoutBox());
  EXPECT_FALSE(e->GetLayoutBox()->NeedsLayout());
  ASSERT_GT(e->GetLayoutBox()->PhysicalFragmentCount(), 0u);
  EXPECT_EQ(e->GetLayoutBox()->GetPhysicalFragment(0)->Size().height,
            LayoutUnit(70));

  // Removing #e and shrinking #v triggers relayout of column 2 without reusing
  // a stale break token.
  e->remove();
  Element* v = GetElementById("v");
  ASSERT_TRUE(v);
  v->setTextContent("ww");
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(cut->GetLayoutObject());
  EXPECT_FALSE(cut->GetLayoutObject()->NeedsLayout());
  ASSERT_GT(multicol->PhysicalFragmentCount(), 0u);
  ExpectAllFragmentsReferenceLiveLayoutObjects(
      *multicol->GetPhysicalFragment(0));
}

TEST_F(ScoreLineBreakerTest, UnconsumedLeadingFloat) {
  LoadAhem();
  struct Case {
    const char* text_wrap;
    const char* extra_style;
    const char* text;
    bool editable;
  } cases[] = {
      {"pretty", "", "12345678901234", false},
      {"balance", "", "12345678901234", false},
      {"pretty", "text-indent: 8ch;", "12345", false},
      {"balance", "text-indent: 8ch;", "12345", false},
      {"pretty", "", "12345678901234", true},
      {"balance", "", "12345678901234", true},
  };

  for (const Case& data : cases) {
    SetBodyInnerHTML(StrCat({
        R"HTML(
      <!DOCTYPE html>
      <style>
      #target {
        font-family: Ahem;
        font-size: 10px;
        width: 10ch;
        text-wrap: )HTML",
        data.text_wrap, "; ", data.extra_style,
        R"HTML(
      }
      .f1 { float: left; width: 0; height: 0; }
      .f2 { float: left; width: 0; height: 0; }
      </style>
      <div id="target")HTML",
        data.editable ? " contenteditable" : "",
        R"HTML(><div class="f1"></div><span style="text-wrap-mode: nowrap"><div class="f2"></div>)HTML",
        data.text, R"HTML(</span></div>
    )HTML"}));

    const InlineNode node = GetInlineNodeByElementId("target");
    ScoreLineBreakContextOf<kMaxLinesForBalance> context;
    ASSERT_NO_FATAL_FAILURE(RunScoreLineBreakerWithLeadingFloats(
        node, /*expected_leading_floats=*/2u,
        /*balance=*/StringView(data.text_wrap) == "balance", context));

    EXPECT_TRUE(context.IsActive()) << data.text_wrap << " " << data.extra_style
                                    << " editable=" << data.editable;
    EXPECT_TRUE(context.GetLineInfoList().IsEmpty())
        << data.text_wrap << " " << data.extra_style
        << " editable=" << data.editable;
    EXPECT_TRUE(context.GetLineBreakPoints().empty())
        << data.text_wrap << " " << data.extra_style
        << " editable=" << data.editable;
  }
}

TEST_F(ScoreLineBreakerTest, RewindLeadingFloatWithPrecedingExclusion) {
  LoadAhem();
  SetBodyInnerHTML(R"HTML(
    <!DOCTYPE html>
    <style>
    body { margin: 0; font: 16px/20px Ahem; }
    #container { width: 250px; }
    #above_left { float: left; width: 260px; height: 40px; }
    #above_right { float: right; width: 20px; height: 20px; }
    #spacer { height: 70px; }
    #p { text-wrap: pretty; }
    #h { float: left; width: 0; height: 0; }
    #g { text-wrap-mode: nowrap; }
    #f { float: left; width: 20px; height: 20px; }
    </style>
    <div id="container">
      <div id="above_left"></div>
      <div id="above_right"></div>
      <div id="spacer"></div>
      <div id="p"><div id="h"></div><span id="g"><div id="f"></div>wwwwwwwwwwwwwwwwwwwwwwwwwwwwww</span></div>
    </div>
  )HTML");

  const LayoutBox* container = GetLayoutBoxByElementId("container");
  ASSERT_TRUE(container);
  ASSERT_GT(container->PhysicalFragmentCount(), 0u);
  ExpectAllFragmentsReferenceLiveLayoutObjects(
      *container->GetPhysicalFragment(0));

  // Also verify directly that rewinding a leading float without modifying
  // `exclusion_space` preserves the synthetic `LineLayoutOpportunity` width
  // and offset used by `ScoreLineBreaker` even when a preceding exclusion
  // sits at offset 0.
  const InlineNode node = GetInlineNodeByElementId("p");
  const LayoutUnit width(250);
  ConstraintSpace space = ConstraintSpaceForAvailableSize(width);
  ExclusionSpace exclusion_space;
  LeadingFloats leading_floats;
  PositionLeadingFloatsForTest(node, space, exclusion_space, leading_floats);
  ASSERT_EQ(leading_floats.Count(), 2u);
  exclusion_space.Add(ExclusionArea::Create(
      BfcRect({LayoutUnit(), LayoutUnit()}, {LayoutUnit(100), LayoutUnit(40)}),
      EFloat::kLeft));

  LineBreaker line_breaker(node, LineBreakerMode::kContent, space,
                           LineLayoutOpportunity(width), leading_floats,
                           /*break_token=*/nullptr,
                           /*column_spanner_path=*/nullptr,
                           /*fragmented_oof_container=*/nullptr,
                           &exclusion_space);
  LineInfo line_info;
  line_breaker.NextLine(&line_info);
  EXPECT_TRUE(line_breaker.HasUnconsumedLeadingFloats());
  EXPECT_EQ(line_info.AvailableWidth(), width);
  EXPECT_EQ(line_info.GetBfcOffset().line_offset, LayoutUnit());

  // Conversely, when rewinding past a non-leading float that actually mutated
  // `exclusion_space`, RewindFloats() must still restore `exclusion_space` and
  // recompute the line opportunity.
  SetBodyInnerHTML(R"HTML(
    <!DOCTYPE html>
    <style>
    #non_leading {
      font-family: Ahem;
      font-size: 10px;
      width: 100px;
    }
    .nf { float: left; width: 40px; height: 20px; }
    </style>
    <div id="non_leading">aa <span style="text-wrap-mode: nowrap"><div class="nf"></div>1234567890</span></div>
  )HTML");
  const InlineNode non_leading_node = GetInlineNodeByElementId("non_leading");
  const LayoutUnit nl_width(100);
  ConstraintSpace nl_space = ConstraintSpaceForAvailableSize(nl_width);
  ExclusionSpace nl_exclusion_space;
  LeadingFloats empty_leading_floats;
  LineBreaker nl_breaker(non_leading_node, LineBreakerMode::kContent, nl_space,
                         LineLayoutOpportunity(nl_width), empty_leading_floats,
                         /*break_token=*/nullptr,
                         /*column_spanner_path=*/nullptr,
                         /*fragmented_oof_container=*/nullptr,
                         &nl_exclusion_space);
  LineInfo nl_line_info;
  nl_breaker.NextLine(&nl_line_info);
  EXPECT_TRUE(nl_exclusion_space.IsEmpty());
  EXPECT_EQ(nl_line_info.AvailableWidth(), nl_width);
}

TEST_F(ScoreLineBreakerTest, OptimizeDoesNotSplitOrEmptyLeadingFloats) {
  LoadAhem();
  struct Case {
    const char* name;
    const char* extra_style;
    const char* body_html;
    wtf_size_t expected_leading_floats;
  } cases[] = {
      // Optimize() would otherwise prefer breaking between `#f1` and `#f2`.
      {"split_leading_floats", "",
       R"HTML(<div id="f1"></div><span id="g"><div id="f2"></div>a</span> bbbb cccccc)HTML",
       2u},
      // Single float: Optimize() would otherwise break immediately after `#f2`,
      // turning line 1 into an empty float-only line.
      {"empty_after_single_float", "",
       R"HTML(<div id="f2"></div>a bbbb cccccc)HTML", 1u},
      // Ignorable control (`\f`) + bidi control after a leading float must not
      // bypass the empty first-line check.
      {"empty_after_control_and_bidi", "white-space: pre-wrap;",
       R"HTML(<span dir="rtl"><div id="f2"></div>&#12;</span>a bbbb cccccc)HTML",
       1u},
  };

  for (const Case& data : cases) {
    SetBodyInnerHTML(StrCat({
        R"HTML(
      <!DOCTYPE html>
      <style>
      #target {
        font-family: Ahem;
        font-size: 10px;
        line-height: 10px;
        width: 10ch;
        text-wrap: balance;
        )HTML",
        data.extra_style,
        R"HTML(
      }
      #f1 { float: left; width: 0; height: 0; }
      #g { text-wrap-mode: nowrap; }
      #f2 { float: left; width: 80px; height: 10px; }
      </style>
      <div id="target">)HTML",
        data.body_html, R"HTML(</div>
    )HTML"}));

    const InlineNode node = GetInlineNodeByElementId("target");
    ScoreLineBreakContextOf<kMaxLinesForBalance> context;
    ASSERT_NO_FATAL_FAILURE(RunScoreLineBreakerWithLeadingFloats(
        node, data.expected_leading_floats, /*balance=*/true, context));
    EXPECT_FALSE(context.IsActive()) << data.name;
    EXPECT_TRUE(context.GetLineBreakPoints().empty()) << data.name;
    EXPECT_EQ(context.GetLineInfoList().Size(), 3u) << data.name;
  }
}

TEST_F(ScoreLineBreakerTest, EmptyFirstLineWithLeadingFloatNotCached) {
  LoadAhem();
  SetBodyInnerHTML(R"HTML(
    <!DOCTYPE html>
    <style>
    body { margin: 0; }
    #target {
      font-family: Ahem;
      font-size: 10px;
      line-height: 20px;
      width: 100px;
      text-wrap: pretty;
    }
    #f { float: left; width: 90px; height: 20px; }
    </style>
    <div id="target"><div id="f"></div>aaaa bbbb cccc d</div>
  )HTML");

  // Direct check: line 1 consumes `#f` as an empty line, so ScoreLineBreaker
  // must not cache line 2 computed against line_widths_[1] (100px).
  const InlineNode node = GetInlineNodeByElementId("target");
  ScoreLineBreakContextOf<kMaxLinesForOptimal> context;
  ASSERT_NO_FATAL_FAILURE(RunScoreLineBreakerWithLeadingFloats(
      node, /*expected_leading_floats=*/1u, /*balance=*/false, context));
  EXPECT_TRUE(context.IsActive());
  EXPECT_TRUE(context.GetLineInfoList().IsEmpty());
  EXPECT_TRUE(context.GetLineBreakPoints().empty());

  // End-to-end check: the first text line must be placed below `#f` at
  // (0, 20), not beside `#f` at (90, 0).
  const LayoutBlockFlow* target = GetLayoutBlockFlowByElementId("target");
  ASSERT_TRUE(target);
  InlineCursor cursor(*target);
  cursor.MoveToFirstLine();
  ASSERT_TRUE(cursor);
  while (cursor && cursor.Current().IsEmptyLineBox()) {
    cursor.MoveToNextLine();
  }
  ASSERT_TRUE(cursor);
  EXPECT_EQ(cursor.Current().OffsetInContainerFragment().left, LayoutUnit());
  EXPECT_EQ(cursor.Current().OffsetInContainerFragment().top, LayoutUnit(20));
}

TEST_F(ScoreLineBreakerTest, ShortFloatOpportunityRetry) {
  LoadAhem();
  // Part 1: Direct opportunity block-size retry (`total_block_size >
  // opportunity.rect.BlockSize()`). An exclusion spanning y=[10, 30] across the
  // full width yields opportunities[0] with BlockSize=10px (< line-height 20px)
  // and opportunities[1] below y=30px. `Prepare()` populates
  // `line_break_points_` on opportunities[0], then retries opportunities[1].
  // Prepared `ScoreLineBreakContext` state must be rolled back cleanly without
  // hitting DCHECKs or reusing stale break points.
  for (const char* text_wrap : {"pretty", "balance"}) {
    SetBodyInnerHTML(StrCat({
        R"HTML(
      <!DOCTYPE html>
      <style>
      #p {
        font: 10px/20px Ahem;
        width: 200px;
        text-wrap: )HTML",
        text_wrap, R"HTML(;
      }
      </style>
      <div id="p">aaaa bbbb cccc dddd eeee gggg hhhh iiii f</div>
    )HTML"}));

    const InlineNode node = GetInlineNodeByElementId("p");
    const LayoutUnit width(200);
    ExclusionSpace exclusion_space;
    exclusion_space.Add(ExclusionArea::Create(
        BfcRect({LayoutUnit(), LayoutUnit(10)}, {width, LayoutUnit(30)}),
        EFloat::kLeft));

    ConstraintSpaceBuilder builder(node.Style().GetWritingMode(),
                                   node.Style().GetWritingDirection(),
                                   /*is_new_fc=*/false);
    builder.SetAvailableSize({width, kIndefiniteSize});
    builder.SetExclusionSpace(exclusion_space);
    ConstraintSpace space = builder.ToConstraintSpace();

    const ComputedStyle& style = node.Style();
    BoxFragmentBuilder container_builder(node, &style, space,
                                         style.GetWritingDirection(),
                                         /*previous_break_token=*/nullptr);
    OptimalInlineChildLayoutContext<kMaxLinesForBalance> context(
        node, &container_builder);
    InlineLayoutAlgorithm algorithm(node, space, /*break_token=*/nullptr,
                                    /*column_spanner_path=*/nullptr, &context);
    const LayoutResult* result = algorithm.Layout();
    ASSERT_TRUE(result) << text_wrap;
    EXPECT_EQ(result->LineBoxBfcBlockOffset(), LayoutUnit(30)) << text_wrap;
  }

  // Part 2: End-to-end overflow opportunity retry (`line_info.HasOverflow()`).
  // Line 1 overflows the 80px opportunity beside `#f` (suspending the context
  // on opportunities[0]), then retries the full 200px opportunity below `#f`.
  // Rolling back prepared state allows `text-wrap: pretty` to optimize at 200px
  // rather than leaving the single-character orphan "f".
  SetBodyInnerHTML(R"HTML(
    <!DOCTYPE html>
    <style>
    body { margin: 0; }
    #c { width: 200px; font: 10px/20px Ahem; }
    #f { float: left; width: 120px; height: 20px; }
    #p { text-wrap: pretty; }
    </style>
    <div id="c"><div id="f"></div><div id="p">aaaaaaaaa bbbb cccc dddd eeee gggg hhhh f</div></div>
  )HTML");
  const LayoutBlockFlow* p = GetLayoutBlockFlowByElementId("p");
  ASSERT_TRUE(p);
  InlineCursor cursor(*p);
  cursor.MoveToLastLine();
  ASSERT_TRUE(cursor);
  cursor.MoveToNext();
  ASSERT_TRUE(cursor);
  ASSERT_EQ(cursor.Current()->Type(), FragmentItem::kText);
  EXPECT_GT(cursor.Current()->TextLength(), 1u);
}

TEST_F(ScoreLineBreakerTest, PositionLeadingFloatsClearsStaleCachedLineInfo) {
  LoadAhem();
  SetBodyInnerHTML(R"HTML(
    <!DOCTYPE html>
    <style>
    #target {
      font-family: Ahem;
      font-size: 10px;
      width: 10ch;
      text-wrap: pretty;
    }
    #f1 { float: left; width: 0; height: 0; }
    #g { text-wrap-mode: nowrap; }
    #f2 { float: left; width: 20px; height: 10px; }
    </style>
    <div id="target"><div id="f1"></div><span id="g"><div id="f2"></div>123456789012345</span></div>
  )HTML");

  const InlineNode node = GetInlineNodeByElementId("target");
  const LayoutUnit width = FragmentWidth(node);
  ConstraintSpace space = ConstraintSpaceForAvailableSize(width);
  const ComputedStyle& style = node.Style();
  BoxFragmentBuilder container_builder(node, &style, space,
                                       style.GetWritingDirection(),
                                       /*previous_break_token=*/nullptr);
  OptimalInlineChildLayoutContext<kMaxLinesForOptimal> context(
      node, &container_builder);

  InlineLayoutAlgorithm line1_algorithm(node, space, /*break_token=*/nullptr,
                                        /*column_spanner_path=*/nullptr,
                                        &context);
  const LayoutResult* line1_result = line1_algorithm.Layout();
  ASSERT_TRUE(line1_result);
  const auto* line1_break_token =
      To<InlineBreakToken>(line1_result->GetPhysicalFragment().GetBreakToken());
  ASSERT_TRUE(line1_break_token);

  // Inject a stale cached LineInfo entry matching line 2's start token.
  ScoreLineBreakContext* score_context = context.GetScoreLineBreakContext();
  ASSERT_TRUE(score_context);
  LineInfoList& line_info_list = score_context->GetLineInfoList();
  line_info_list.Clear();
  LineInfo& stale_line = line_info_list.Append();
  stale_line.Reset();
  stale_line.SetStart(line1_break_token->Start());
  stale_line.SetLineStyle(node, node.ItemsData(/*is_first_line=*/false),
                          /*use_first_line_style=*/false);
  stale_line.SetIsEmptyLine();
  ASSERT_EQ(line_info_list.Size(), 1u);

  // Laying out line 2 positions `#f2` as a leading float and must discard the
  // stale cached LineInfo rather than reusing it.
  InlineLayoutAlgorithm line2_algorithm(node, space, line1_break_token,
                                        /*column_spanner_path=*/nullptr,
                                        &context);
  const LayoutResult* line2_result = line2_algorithm.Layout();
  ASSERT_TRUE(line2_result);
  EXPECT_FALSE(To<PhysicalLineBoxFragment>(line2_result->GetPhysicalFragment())
                   .IsEmptyLineBox());
  EXPECT_TRUE(line_info_list.IsEmpty());
}

TEST_F(ScoreLineBreakerTest, ConsumedLeadingFloatsStillOptimize) {
  LoadAhem();
  struct Case {
    const char* name;
    const char* extra_style;
    const char* body_html;
    wtf_size_t expected_leading_floats;
  } cases[] = {
      {"multiple_leading_floats", "",
       R"HTML(<div class="float"></div><div class="float"></div>12 456 1234 6789 12)HTML",
       2u},
      {"inline_padding_close_tag", "",
       R"HTML(<span style="padding-right: 10px"><div class="wide"></div></span>aaaa bbbb cccc dddd ee)HTML",
       1u},
      {"pre_wrap_leading_spaces", "white-space: pre-wrap;",
       R"HTML(<div class="mid"></div>  123456 789 0123 56789 12)HTML", 1u},
      {"wbr_after_float", "",
       R"HTML(<div class="wide"></div><wbr>aaaa bbbb cccc dddd ee)HTML", 1u},
  };

  for (const Case& data : cases) {
    SetBodyInnerHTML(StrCat({
        R"HTML(
      <!DOCTYPE html>
      <style>
      #target {
        font-family: Ahem;
        font-size: 10px;
        line-height: 10px;
        width: 10ch;
        text-wrap: pretty;
        )HTML",
        data.extra_style,
        R"HTML(
      }
      .float { float: left; width: 15px; height: 10px; }
      .mid { float: left; width: 60px; height: 10px; }
      .wide { float: left; width: 80px; height: 10px; }
      </style>
      <div id="target">)HTML",
        data.body_html, R"HTML(</div>
    )HTML"}));

    // Verify end-to-end layout still applies `text-wrap: pretty` optimization
    // (avoiding leaving a 2-character orphan word alone on the last line).
    const LayoutBlockFlow* target = GetLayoutBlockFlowByElementId("target");
    ASSERT_TRUE(target) << data.name;
    InlineCursor cursor(*target);
    cursor.MoveToLastLine();
    ASSERT_TRUE(cursor) << data.name;
    cursor.MoveToNext();
    ASSERT_TRUE(cursor) << data.name;
    ASSERT_EQ(cursor.Current()->Type(), FragmentItem::kText) << data.name;
    EXPECT_GT(cursor.Current()->TextLength(), 2u) << data.name;

    const InlineNode node = GetInlineNodeByElementId("target");
    ScoreLineBreakContextOf<kMaxLinesForOptimal> context;
    ASSERT_NO_FATAL_FAILURE(RunScoreLineBreakerWithLeadingFloats(
        node, data.expected_leading_floats, /*balance=*/false, context));
    EXPECT_FALSE(context.IsActive()) << data.name;
    EXPECT_FALSE(context.GetLineBreakPoints().empty()) << data.name;
  }

  // Verify `text-wrap: pretty` also remains active and optimizes trailing lines
  // after an unconsumed leading float on line 1.
  SetBodyInnerHTML(R"HTML(
    <!DOCTYPE html>
    <style>
    #target {
      font-family: Ahem;
      font-size: 10px;
      line-height: 10px;
      width: 10ch;
      text-wrap: pretty;
    }
    #f1 { float: left; width: 0; height: 0; }
    #f2 { float: left; width: 0; height: 0; }
    </style>
    <div id="target"><div id="f1"></div><span style="text-wrap-mode: nowrap"><div id="f2"></div>123456789012</span> 123 5678 1234 6789 12</div>
  )HTML");
  const LayoutBlockFlow* target = GetLayoutBlockFlowByElementId("target");
  ASSERT_TRUE(target);
  InlineCursor cursor(*target);
  cursor.MoveToLastLine();
  ASSERT_TRUE(cursor);
  cursor.MoveToNext();
  ASSERT_TRUE(cursor);
  ASSERT_EQ(cursor.Current()->Type(), FragmentItem::kText);
  EXPECT_GT(cursor.Current()->TextLength(), 2u);
}

}  // namespace blink
