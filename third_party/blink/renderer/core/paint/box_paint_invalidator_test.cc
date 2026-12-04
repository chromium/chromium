// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/paint/box_paint_invalidator.h"

#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/html/html_frame_owner_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/layout/layout_view.h"
#include "third_party/blink/renderer/core/layout/physical_box_fragment.h"
#include "third_party/blink/renderer/core/paint/paint_and_raster_invalidation_test.h"
#include "third_party/blink/renderer/core/paint/paint_controller_paint_test.h"
#include "third_party/blink/renderer/core/paint/paint_invalidator.h"
#include "third_party/blink/renderer/core/paint/paint_layer.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"
#include "third_party/blink/renderer/platform/graphics/paint/raster_invalidation_tracking.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/text/strcat.h"

namespace blink {

using ::testing::UnorderedElementsAre;

class BoxPaintInvalidatorTest : public PaintAndRasterInvalidationTest {
 public:
  BoxPaintInvalidatorTest() = default;

 protected:
  PaintInvalidationReason ComputePaintInvalidationReason(
      LayoutBox& box,
      const PhysicalOffset& old_paint_offset) {
    PaintInvalidatorContext context;
    context.old_paint_offset = old_paint_offset;
    fragment_data_->SetPaintOffset(box.FirstFragment().PaintOffset());
    context.fragment_data = fragment_data_;
    return BoxPaintInvalidator(box, context).ComputePaintInvalidationReason();
  }

  // This applies when the target is set to meet conditions that we should do
  // full paint invalidation instead of incremental invalidation on geometry
  // change.
  void ExpectFullPaintInvalidationOnGeometryChange(const char* test_title) {
    SCOPED_TRACE(test_title);

    UpdateAllLifecyclePhasesForTest();
    auto& target = *GetElementById("target");
    auto& box = *target.GetLayoutBox();
    auto paint_offset = box.FirstFragment().PaintOffset();
    box.SetShouldCheckForPaintInvalidation();

    // No geometry change.
    EXPECT_EQ(PaintInvalidationReason::kNone,
              ComputePaintInvalidationReason(box, paint_offset));

    target.setAttribute(
        html_names::kStyleAttr,
        AtomicString(StrCat(
            {target.getAttribute(html_names::kStyleAttr), "; width: 200px"})));
    GetDocument().View()->UpdateLifecycleToLayoutClean(
        DocumentUpdateReason::kTest);

    EXPECT_EQ(PaintInvalidationReason::kLayout,
              ComputePaintInvalidationReason(box, paint_offset));
  }

  void SetUpHTML() {
    SetBodyInnerHTML(R"HTML(
      <style>
        body {
          margin: 0;
          height: 0;
        }
        ::-webkit-scrollbar { display: none }
        #target {
          width: 50px;
          height: 100px;
          transform-origin: 0 0;
        }
        .background {
          background: blue;
        }
        .border {
          border-width: 20px 10px;
          border-style: solid;
          border-color: red;
        }
      </style>
      <div id='target' class='border'></div>
    )HTML");
  }

 private:
  Persistent<FragmentData> fragment_data_ =
      MakeGarbageCollected<FragmentData>();
};

INSTANTIATE_PAINT_TEST_SUITE_P(BoxPaintInvalidatorTest);

TEST_P(BoxPaintInvalidatorTest, SavePreviousGeometriesOnLastFragment) {
  SetBodyInnerHTML(R"HTML(
    <div style="columns:2; column-gap:0; width:200px; height:100px;
                column-fill:auto;">
      <div id="target" style="height:150px; outline:5px solid blue;"></div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  auto& target = *GetElementById("target");
  auto& box = *target.GetLayoutBox();
  ASSERT_EQ(2u, box.PhysicalFragmentCount());
  const PhysicalSize old_size = box.PreviousSize();
  const PhysicalRect old_visual_overflow = box.PreviousVisualOverflowRect();
  const auto* old_fragment = &*box.PreviousPhysicalFragments().begin();

  target.setAttribute(html_names::kStyleAttr,
                      AtomicString("height:180px; outline:10px solid blue;"));
  GetDocument().View()->UpdateLifecycleToLayoutClean(
      DocumentUpdateReason::kTest);
  ASSERT_NE(old_size, box.StitchedSize());
  ASSERT_TRUE(box.HavePhysicalFragmentsChanged());

  PaintInvalidatorContext context;
  context.painting_layer = box.PaintingLayer();
  context.fragment_data = &box.FirstFragment();
  context.old_paint_offset = box.FirstFragment().PaintOffset();
  context.is_last_for_node = false;
  BoxPaintInvalidator(box, context).InvalidatePaint();
  EXPECT_EQ(old_size, box.PreviousSize());
  EXPECT_EQ(old_visual_overflow, box.PreviousVisualOverflowRect());
  EXPECT_EQ(old_fragment, &*box.PreviousPhysicalFragments().begin());
  EXPECT_TRUE(box.HavePhysicalFragmentsChanged());

  context.is_last_for_node = true;
  BoxPaintInvalidator(box, context).InvalidatePaint();
  EXPECT_EQ(box.StitchedSize(), box.PreviousSize());
  EXPECT_EQ(box.VisualOverflowRect(), box.PreviousVisualOverflowRect());
  EXPECT_EQ(box.GetPhysicalFragment(0),
            &*box.PreviousPhysicalFragments().begin());
  EXPECT_FALSE(box.HavePhysicalFragmentsChanged());
}

// Paint invalidation for empty content is needed for updating composited layer
// bounds for correct composited hit testing. It won't cause raster invalidation
// (tested in paint_and_raster_invalidation_test.cc).
TEST_P(BoxPaintInvalidatorTest, ComputePaintInvalidationReasonEmptyContent) {
  SetUpHTML();
  auto& target = *GetElementById("target");
  auto& box = *target.GetLayoutBox();
  // Remove border.
  target.setAttribute(html_names::kClassAttr, g_empty_atom);
  UpdateAllLifecyclePhasesForTest();

  box.SetShouldCheckForPaintInvalidation();
  auto paint_offset = box.FirstFragment().PaintOffset();

  // No geometry change.
  EXPECT_EQ(PaintInvalidationReason::kNone,
            ComputePaintInvalidationReason(box, paint_offset));

  // Paint offset change.
  auto old_paint_offset = paint_offset + PhysicalOffset(10, 20);
  EXPECT_EQ(PaintInvalidationReason::kLayout,
            ComputePaintInvalidationReason(box, old_paint_offset));

  // Size change.
  target.setAttribute(html_names::kStyleAttr, AtomicString("width: 200px"));
  GetDocument().View()->UpdateLifecycleToLayoutClean(
      DocumentUpdateReason::kTest);
  EXPECT_EQ(PaintInvalidationReason::kIncremental,
            ComputePaintInvalidationReason(box, paint_offset));
}

TEST_P(BoxPaintInvalidatorTest, ComputePaintInvalidationReasonBasic) {
  SetUpHTML();
  auto& target = *GetElementById("target");
  auto& box = *target.GetLayoutBox();
  // Remove border.
  target.setAttribute(html_names::kClassAttr, g_empty_atom);
  target.setAttribute(html_names::kStyleAttr, AtomicString("background: blue"));
  UpdateAllLifecyclePhasesForTest();

  box.SetShouldCheckForPaintInvalidation();
  auto paint_offset = box.FirstFragment().PaintOffset();
  EXPECT_EQ(PhysicalOffset(), paint_offset);

  // No geometry change.
  EXPECT_EQ(PaintInvalidationReason::kNone,
            ComputePaintInvalidationReason(box, paint_offset));

  // Size change.
  target.setAttribute(html_names::kStyleAttr,
                      AtomicString("background: blue; width: 200px"));
  GetDocument().View()->UpdateLifecycleToLayoutClean(
      DocumentUpdateReason::kTest);
  EXPECT_EQ(PaintInvalidationReason::kIncremental,
            ComputePaintInvalidationReason(box, paint_offset));

  // Add visual overflow.
  target.setAttribute(
      html_names::kStyleAttr,
      AtomicString("background: blue; width: 200px; outline: 5px solid red"));
  UpdateAllLifecyclePhasesForTest();

  // Size change with visual overflow.
  target.setAttribute(
      html_names::kStyleAttr,
      AtomicString("background: blue; width: 100px; outline: 5px solid red"));
  GetDocument().View()->UpdateLifecycleToLayoutClean(
      DocumentUpdateReason::kTest);

  EXPECT_EQ(PaintInvalidationReason::kLayout,
            ComputePaintInvalidationReason(box, paint_offset));

  // Computed kLayout has higher priority than the non-geometry paint
  // invalidation reason on the LayoutBox.
  box.SetShouldDoFullPaintInvalidationWithoutLayoutChange(
      PaintInvalidationReason::kStyle);
  EXPECT_EQ(PaintInvalidationReason::kLayout,
            ComputePaintInvalidationReason(box, paint_offset));

  // If the LayoutBox has a geometry paint invalidation reason, the reason is
  // returned directly without checking geometry change.
  box.SetShouldDoFullPaintInvalidation(PaintInvalidationReason::kSVGResource);
  EXPECT_EQ(PaintInvalidationReason::kSVGResource,
            ComputePaintInvalidationReason(box, paint_offset));
}

TEST_P(BoxPaintInvalidatorTest,
       InvalidateLineBoxHitTestOnCompositingStyleChange) {
  ScopedPaintUnderInvalidationCheckingForTest under_invalidation_checking(true);
  SetBodyInnerHTML(R"HTML(
    <style>
      #target {
        width: 100px;
        height: 100px;
        touch-action: none;
      }
    </style>
    <div id="target" style="will-change: transform;">a<br>b</div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();
  auto& target = *GetElementById("target");
  target.setAttribute(html_names::kStyleAttr, g_empty_atom);
  UpdateAllLifecyclePhasesForTest();
  // This test passes if no underinvalidation occurs.
}

TEST_P(BoxPaintInvalidatorTest, ComputePaintInvalidationReasonOtherCases) {
  SetUpHTML();
  auto& target = *GetElementById("target");

  // The target initially has border.
  ExpectFullPaintInvalidationOnGeometryChange("With border");

  // Clear border, set background.
  target.setAttribute(html_names::kClassAttr, AtomicString("background"));
  target.setAttribute(html_names::kStyleAttr,
                      AtomicString("border-radius: 5px"));
  ExpectFullPaintInvalidationOnGeometryChange("With border-radius");

  target.setAttribute(html_names::kStyleAttr,
                      AtomicString("-webkit-mask: url(#)"));
  ExpectFullPaintInvalidationOnGeometryChange("With mask");

  target.setAttribute(html_names::kStyleAttr,
                      AtomicString("filter: blur(5px)"));
  ExpectFullPaintInvalidationOnGeometryChange("With filter");

  target.setAttribute(html_names::kStyleAttr,
                      AtomicString("box-shadow: inset 3px 2px"));
  ExpectFullPaintInvalidationOnGeometryChange("With box-shadow");

  target.setAttribute(html_names::kStyleAttr,
                      AtomicString("clip-path: circle(50% at 0 50%)"));
  ExpectFullPaintInvalidationOnGeometryChange("With clip-path");
}

TEST_P(BoxPaintInvalidatorTest, ComputePaintInvalidationReasonOutline) {
  SetUpHTML();
  auto& target = *GetElementById("target");
  auto* object = target.GetLayoutObject();

  GetDocument().View()->SetTracksRasterInvalidations(true);
  target.setAttribute(html_names::kStyleAttr,
                      AtomicString("outline: 2px solid blue;"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_THAT(GetRasterInvalidationTracking()->Invalidations(),
              UnorderedElementsAre(RasterInvalidationInfo{
                  object->Id(), object->DebugName(), gfx::Rect(0, 0, 72, 142),
                  PaintInvalidationReason::kLayout}));
  GetDocument().View()->SetTracksRasterInvalidations(false);

  GetDocument().View()->SetTracksRasterInvalidations(true);
  target.setAttribute(html_names::kStyleAttr,
                      AtomicString("outline: 2px solid blue; width: 100px;"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_THAT(GetRasterInvalidationTracking()->Invalidations(),
              UnorderedElementsAre(RasterInvalidationInfo{
                  object->Id(), object->DebugName(), gfx::Rect(0, 0, 122, 142),
                  PaintInvalidationReason::kLayout}));
  GetDocument().View()->SetTracksRasterInvalidations(false);
}

TEST_P(BoxPaintInvalidatorTest, InvalidateHitTestOnCompositingStyleChange) {
  ScopedPaintUnderInvalidationCheckingForTest under_invalidation_checking(true);
  SetBodyInnerHTML(R"HTML(
    <style>
      #target {
        width: 400px;
        height: 300px;
        overflow: hidden;
        touch-action: none;
      }
    </style>
    <div id="target" style="will-change: transform;"></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();
  auto& target = *GetElementById("target");
  target.setAttribute(html_names::kStyleAttr, g_empty_atom);
  UpdateAllLifecyclePhasesForTest();
  // This test passes if no under-invalidation occurs.
}

TEST_P(BoxPaintInvalidatorTest, GapDecorationGridChildSizeChange) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #grid {
        display: grid;
        grid-template-columns: 50px 50px;
        gap: 10px;
        column-rule: 2px solid black;
      }
      .item { height: 50px; }
    </style>
    <div id="grid">
      <div class="item" id="item1"></div>
      <div class="item"></div>
      <div class="item"></div>
      <div class="item"></div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* grid = GetElementById("grid");
  ASSERT_TRUE(grid);
  auto* grid_object = grid->GetLayoutObject();
  EXPECT_FALSE(grid_object->ShouldDoFullPaintInvalidation());

  GetDocument().View()->SetTracksRasterInvalidations(true);
  auto* item1 = GetElementById("item1");
  item1->setAttribute(html_names::kStyleAttr, AtomicString("height: 100px"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_THAT(GetRasterInvalidationTracking()->Invalidations(),
              testing::Contains(testing::Field(
                  &RasterInvalidationInfo::client_id, grid_object->Id())));
  GetDocument().View()->SetTracksRasterInvalidations(false);
}

TEST_P(BoxPaintInvalidatorTest, GapDecorationFlexChildRemoval) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #flex {
        display: flex;
        gap: 10px;
        column-rule: 2px solid green;
      }
      .item { width: 50px; height: 50px; }
    </style>
    <div id="flex">
      <div class="item"></div>
      <div class="item" id="removable"></div>
      <div class="item"></div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* flex = GetElementById("flex");
  ASSERT_TRUE(flex);
  auto* flex_object = flex->GetLayoutObject();
  EXPECT_FALSE(flex_object->ShouldDoFullPaintInvalidation());

  GetDocument().View()->SetTracksRasterInvalidations(true);
  auto* removable = GetElementById("removable");
  removable->remove();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_THAT(GetRasterInvalidationTracking()->Invalidations(),
              testing::Contains(testing::Field(
                  &RasterInvalidationInfo::client_id, flex_object->Id())));
  GetDocument().View()->SetTracksRasterInvalidations(false);
}

TEST_P(BoxPaintInvalidatorTest, GapDecorationNoChangeNoInvalidation) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #grid {
        display: grid;
        grid-template-columns: 50px 50px;
        gap: 10px;
        column-rule: 2px solid black;
      }
      .item { height: 50px; }
    </style>
    <div id="grid">
      <div class="item" id="item1"></div>
      <div class="item"></div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* grid = GetElementById("grid");
  ASSERT_TRUE(grid);
  auto* grid_object = grid->GetLayoutObject();

  // Add a small enough amount of text to trigger layout within the child
  // without affecting gap geometry.
  GetDocument().View()->SetTracksRasterInvalidations(true);
  auto* item1 = GetElementById("item1");
  item1->setTextContent(AtomicString("hello"));
  UpdateAllLifecyclePhasesForTest();
  for (const auto& inv : GetRasterInvalidationTracking()->Invalidations()) {
    EXPECT_NE(inv.client_id, grid_object->Id());
  }
  GetDocument().View()->SetTracksRasterInvalidations(false);
}

TEST_P(BoxPaintInvalidatorTest, GapDecorationAddedToExistingGrid) {
  ScopedPaintUnderInvalidationCheckingForTest under_invalidation_checking(true);
  SetBodyInnerHTML(R"HTML(
    <style>
      #grid {
        display: grid;
        grid-template-columns: 50px 50px;
        gap: 10px;
      }
      .item { height: 50px; }
    </style>
    <div id="grid">
      <div class="item"></div>
      <div class="item"></div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  // Adding a column-rule to a grid that previously had no gap decorations
  // should not cause under-invalidation.
  auto* grid = GetElementById("grid");
  ASSERT_TRUE(grid);
  grid->setAttribute(html_names::kStyleAttr,
                     AtomicString("column-rule: 2px solid red"));
  UpdateAllLifecyclePhasesForTest();
}

TEST_P(BoxPaintInvalidatorTest, GapDecorationRemovedFromGrid) {
  ScopedPaintUnderInvalidationCheckingForTest under_invalidation_checking(true);
  SetBodyInnerHTML(R"HTML(
    <style>
      #grid {
        display: grid;
        grid-template-columns: 50px 50px;
        gap: 10px;
        column-rule: 2px solid black;
      }
      .item { height: 50px; }
    </style>
    <div id="grid">
      <div class="item"></div>
      <div class="item"></div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  // Removing the column-rule should not cause under-invalidation.
  auto* grid = GetElementById("grid");
  ASSERT_TRUE(grid);
  grid->setAttribute(html_names::kStyleAttr, AtomicString("column-rule: none"));
  UpdateAllLifecyclePhasesForTest();
}

// Verify that BoxPaintInvalidator handles multicol column-rule invalidation
// through per-fragment gap geometry comparison.
TEST_P(BoxPaintInvalidatorTest, GapDecorationMulticolColumnRuleInvalidation) {
  ScopedPaintUnderInvalidationCheckingForTest under_invalidation_checking(true);
  SetBodyInnerHTML(R"HTML(
    <style>
      #multicol {
        columns: 2;
        column-fill: auto;
        width: 200px;
        height: 100px;
        column-rule: 2px solid black;
      }
    </style>
    <div id="multicol">
      <div style="height: 300px;"></div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  // Changing column-rule should not cause under-invalidation.
  auto* multicol = GetElementById("multicol");
  ASSERT_TRUE(multicol);
  multicol->setAttribute(html_names::kStyleAttr,
                         AtomicString("column-rule: 4px solid red"));

  UpdateAllLifecyclePhasesForTest();
}

TEST_P(BoxPaintInvalidatorTest, BorderShapeBoxShadowChange) {
  ScopedPaintUnderInvalidationCheckingForTest under_invalidation_checking(true);
  ScopedCSSBorderShapeForTest scoped_border_shape(true);
  // Test that changing box-shadow on an element with border-shape does not
  // cause under-invalidation (crbug.com/483350719).
  // For border-shape, the shadow is painted via OuterPathWithOffset(style,
  // outer_reference_rect, spread), so the full shadow extent from the outer
  // path is (spread + sigma_3), matching BoxDecorationOutsets().
  SetBodyInnerHTML(R"HTML(
    <style>
      #target {
        width: 100px;
        height: 100px;
        border-shape: circle(50px at 50% 50%);
        box-shadow: 0 0 10px 10px black;
      }
    </style>
    <div id="target"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  // Verify the ink overflow rect accounts for the full shadow extent:
  // spread=10, blur=10, sigma_3=ceil(3*5)=15 -> outset = 25px each side.
  EXPECT_EQ(GetLayoutBoxByElementId("target")
                ->GetPhysicalFragment(0)
                ->InkOverflowRect(),
            PhysicalRect(-25, -25, 150, 150));
  EXPECT_EQ(GetLayoutBoxByElementId("target")->SelfVisualOverflowRect(),
            PhysicalRect(-25, -25, 150, 150));

  // Changing box-shadow while border-shape is active should not cause
  // under-invalidation (crbug.com/483350719).
  auto* target = GetElementById("target");
  ASSERT_TRUE(target);
  target->setAttribute(html_names::kStyleAttr,
                       AtomicString("box-shadow: 0 0 20px 20px black;"));
  UpdateAllLifecyclePhasesForTest();

  // The shadow has grown: spread=20, blur=20, sigma_3=ceil(3*10)=30
  // (blur as sigma is 20*0.5=10), giving outset = 50px each side.
  // Verify the overflow rects update accordingly as well.
  EXPECT_EQ(GetLayoutBoxByElementId("target")
                ->GetPhysicalFragment(0)
                ->InkOverflowRect(),
            PhysicalRect(-50, -50, 200, 200));
  EXPECT_EQ(GetLayoutBoxByElementId("target")->SelfVisualOverflowRect(),
            PhysicalRect(-50, -50, 200, 200));
}

TEST_P(BoxPaintInvalidatorTest, BorderImageImageSetCurrentColorChange) {
  ScopedPaintUnderInvalidationCheckingForTest under_invalidation_checking(true);
  SetBodyInnerHTML(R"HTML(
    <style>
      #target {
        width: 100px;
        height: 100px;
        border: 10px solid black;
        border-image-source: image-set(linear-gradient(currentColor, black) 1x);
        border-image-slice: 1;
        color: red;
      }
    </style>
    <div id="target"></div>
    <div id="sibling" style="width: 10px; height: 10px; background: blue;"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  GetElementById("target")->setAttribute(html_names::kStyleAttr,
                                         AtomicString("color: green"));
  // Trigger a repaint of the layer so under-invalidation checking runs on
  // #target's cached display item.
  GetElementById("sibling")->setAttribute(
      html_names::kStyleAttr,
      AtomicString("width: 10px; height: 10px; background: yellow;"));
  UpdateAllLifecyclePhasesForTest();
}

TEST_P(BoxPaintInvalidatorTest, BorderImageCrossfadeCurrentColorChange) {
  ScopedPaintUnderInvalidationCheckingForTest under_invalidation_checking(true);
  SetBodyInnerHTML(R"HTML(
    <style>
      #target {
        width: 100px;
        height: 100px;
        border: 10px solid black;
        border-image-source:
            cross-fade(linear-gradient(currentColor, black),
                       linear-gradient(black, black));
        border-image-slice: 1;
        color: red;
      }
    </style>
    <div id="target"></div>
    <div id="sibling" style="width: 10px; height: 10px; background: blue;"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  GetElementById("target")->setAttribute(html_names::kStyleAttr,
                                         AtomicString("color: green"));
  // Trigger a repaint of the layer so under-invalidation checking runs on
  // #target's cached display item.
  GetElementById("sibling")->setAttribute(
      html_names::kStyleAttr,
      AtomicString("width: 10px; height: 10px; background: yellow;"));
  UpdateAllLifecyclePhasesForTest();
}

}  // namespace blink
