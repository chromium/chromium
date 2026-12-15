// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/paint/paint_layer_scrollable_area.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "cc/input/scroll_snap_data.h"
#include "cc/input/snap_selection_strategy.h"
#include "cc/layers/picture_layer.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/platform/web_runtime_features.h"
#include "third_party/blink/renderer/core/animation/scroll_timeline.h"
#include "third_party/blink/renderer/core/css/css_numeric_literal_value.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/frame/visual_viewport.h"
#include "third_party/blink/renderer/core/layout/geometry/axis.h"
#include "third_party/blink/renderer/core/layout/hit_test_location.h"
#include "third_party/blink/renderer/core/layout/layout_box_model_object.h"
#include "third_party/blink/renderer/core/layout/layout_object_inlines.h"
#include "third_party/blink/renderer/core/layout/physical_box_fragment.h"
#include "third_party/blink/renderer/core/page/scrolling/snap_coordinator.h"
#include "third_party/blink/renderer/core/paint/paint_controller_paint_test.h"
#include "third_party/blink/renderer/core/paint/paint_layer.h"
#include "third_party/blink/renderer/core/scroll/scroll_types.h"
#include "third_party/blink/renderer/core/scroll/scrollbar_theme.h"
#include "third_party/blink/renderer/core/testing/color_scheme_helper.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/graphics/compositing/paint_artifact_compositor.h"
#include "third_party/blink/renderer/platform/graphics/compositor_element_id.h"
#include "third_party/blink/renderer/platform/heap/process_heap.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "ui/display/screen_info.h"
#include "ui/native_theme/features/native_theme_features.h"

using testing::_;

namespace blink {
namespace {

class ScrollableAreaMockChromeClient : public RenderingTestChromeClient {
 public:
  ScrollableAreaMockChromeClient() { screen_info_.device_scale_factor = 1.0f; }

  MOCK_METHOD3(MockUpdateTooltipUnderCursor,
               void(LocalFrame*, const String&, TextDirection));
  void UpdateTooltipUnderCursor(LocalFrame& frame,
                                const String& tooltip_text,
                                TextDirection dir) override {
    MockUpdateTooltipUnderCursor(&frame, tooltip_text, dir);
  }

  void SetDeviceScaleFactor(float device_scale_factor) {
    screen_info_.device_scale_factor = device_scale_factor;
  }

  const display::ScreenInfo& GetScreenInfo(LocalFrame&) const override {
    return screen_info_;
  }

  float WindowToViewportScalar(LocalFrame*, const float value) const override {
    return value * screen_info_.device_scale_factor;
  }

 private:
  display::ScreenInfo screen_info_;
};

}  // namespace

class PaintLayerScrollableAreaTest : public PaintControllerPaintTest {
 public:
  PaintLayerScrollableAreaTest()
      : PaintControllerPaintTest(MakeGarbageCollected<EmptyLocalFrameClient>()),
        chrome_client_(MakeGarbageCollected<ScrollableAreaMockChromeClient>()) {
  }

  ~PaintLayerScrollableAreaTest() override {
    testing::Mock::VerifyAndClearExpectations(&GetChromeClient());
  }

  ScrollableAreaMockChromeClient& GetChromeClient() const override {
    return *chrome_client_;
  }

  bool HasDirectCompositingReasons(const LayoutObject* scroller) {
    const auto* paint_properties = scroller->FirstFragment().PaintProperties();
    return paint_properties && paint_properties->Transform() &&
           paint_properties->Transform()->HasDirectCompositingReasons();
  }

  bool UsesCompositedScrolling(const LayoutBox* scroller) {
    // TODO(crbug.com/1414885): The tests no longer test
    // PaintLayerScrollableArea. We should probably move them into
    // scrolling_test.cc.
    if (auto* scrollable_area = scroller->GetScrollableArea()) {
      const auto* property_trees =
          GetFrame().View()->RootCcLayer()->layer_tree_host()->property_trees();
      if (const auto* scroll_node =
              property_trees->scroll_tree().FindNodeFromElementId(
                  scrollable_area->GetScrollElementId())) {
        return scroll_node->is_composited;
      }
    }
    return false;
  }

  // Default browser preferred color scheme is light. The method sets both
  // browser-based and the OS-based preferred color schemes to dark.
  void SetPreferredColorSchemesToDark(ColorSchemeHelper& color_scheme_helper) {
    color_scheme_helper.SetPreferredRootScrollbarColorScheme(
        mojom::blink::PreferredColorScheme::kDark);
    color_scheme_helper.SetPreferredColorScheme(
        mojom::blink::PreferredColorScheme::kDark);
  }

  void AssertDefaultPreferredColorSchemes() const {
    ASSERT_EQ(GetDocument().GetPreferredColorScheme(),
              mojom::blink::PreferredColorScheme::kLight);
    ASSERT_EQ(
        GetDocument().GetSettings()->GetPreferredRootScrollbarColorScheme(),
        mojom::blink::PreferredColorScheme::kLight);
  }

  void ExpectEqAllScrollControlsNeedPaintInvalidation(
      const PaintLayerScrollableArea* area,
      bool expectation) const {
    EXPECT_EQ(area->VerticalScrollbarNeedsPaintInvalidation(), expectation);
    EXPECT_EQ(area->HorizontalScrollbarNeedsPaintInvalidation(), expectation);
    EXPECT_EQ(area->ScrollCornerNeedsPaintInvalidation(), expectation);
  }

  Node* GetSnapEventTargetAlongAxis(const PaintLayerScrollableArea& area,
                                    const AtomicString& event_type,
                                    cc::SnapAxis axis) const {
    return area.GetSnapEventTargetAlongAxis(event_type, axis);
  }

 private:
  void SetUp() override {
    EnableCompositing();
    RenderingTest::SetUp();
  }

  Persistent<ScrollableAreaMockChromeClient> chrome_client_;
};

INSTANTIATE_PAINT_TEST_SUITE_P(PaintLayerScrollableAreaTest);

TEST_P(PaintLayerScrollableAreaTest, OpaqueContainedLayersPromoted) {
  SetBodyInnerHTML(R"HTML(
    <style>
    #scroller { overflow: scroll; height: 200px; width: 200px;
    contain: paint; background: white local content-box;
    border: 10px solid rgba(0, 255, 0, 0.5); }
    #scrolled { height: 300px; }
    </style>
    <div id="scroller"><div id="scrolled"></div></div>
  )HTML");

  EXPECT_TRUE(UsesCompositedScrolling(GetLayoutBoxByElementId("scroller")));
}

TEST_P(PaintLayerScrollableAreaTest, NonStackingContextScrollerPromoted) {
  SetBodyInnerHTML(R"HTML(
    <style>
    #scroller { overflow: scroll; height: 200px; width: 200px;
    background: white local content-box;
    border: 10px solid rgba(0, 255, 0, 0.5); }
    #scrolled { height: 300px; }
    #positioned { position: relative; }
    </style>
    <div id="scroller">
      <div id="positioned">Not contained by scroller.</div>
      <div id="scrolled"></div>
    </div>
  )HTML");

  EXPECT_TRUE(UsesCompositedScrolling(GetLayoutBoxByElementId("scroller")));
}

TEST_P(PaintLayerScrollableAreaTest, TransparentLayersNotPromoted) {
  SetBodyInnerHTML(R"HTML(
    <style>
    #scroller { overflow: scroll; height: 200px; width: 200px; background:
    rgba(0, 255, 0, 0.5) local content-box; border: 10px solid rgba(0, 255,
    0, 0.5); contain: paint; }
    #scrolled { height: 300px; }
    </style>
    <div id="scroller"><div id="scrolled"></div></div>
  )HTML");

  EXPECT_FALSE(UsesCompositedScrolling(GetLayoutBoxByElementId("scroller")));
}

TEST_P(PaintLayerScrollableAreaTest, OpaqueLayersDepromotedOnStyleChange) {
  SetBodyInnerHTML(R"HTML(
    <style>
    #scroller { overflow: scroll; height: 200px; width: 200px; background:
    white local content-box; contain: paint; }
    #scrolled { height: 300px; }
    </style>
    <div id="scroller"><div id="scrolled"></div></div>
  )HTML");

  Element* scroller = GetElementById("scroller");
  EXPECT_TRUE(UsesCompositedScrolling(scroller->GetLayoutBox()));

  // Change the background to transparent
  scroller->setAttribute(
      html_names::kStyleAttr,
      AtomicString("background: rgba(255,255,255,0.5) local content-box;"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(UsesCompositedScrolling(scroller->GetLayoutBox()));
}

TEST_P(PaintLayerScrollableAreaTest, OpaqueLayersPromotedOnStyleChange) {
  SetBodyInnerHTML(R"HTML(
    <style>
    #scroller { overflow: scroll; height: 200px; width: 200px; background:
    rgba(255,255,255,0.5) local content-box; contain: paint; }
    #scrolled { height: 300px; }
    </style>
    <div id="scroller"><div id="scrolled"></div></div>
  )HTML");

  Element* scroller = GetElementById("scroller");
  EXPECT_FALSE(UsesCompositedScrolling(scroller->GetLayoutBox()));

  // Change the background to opaque
  scroller->setAttribute(html_names::kStyleAttr,
                         AtomicString("background: white local content-box;"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(UsesCompositedScrolling(scroller->GetLayoutBox()));
}

// Tests that a transform on the scroller or an ancestor doesn't prevent
// promotion.
TEST_P(PaintLayerScrollableAreaTest,
       TransformDoesNotPreventCompositedScrolling) {
  SetBodyInnerHTML(R"HTML(
    <style>
    #scroller { overflow: scroll; height: 200px; width: 200px; background:
    white local content-box; contain: paint; }
    #scrolled { height: 300px; }
    </style>
    <div id="parent">
      <div id="scroller"><div id="scrolled"></div></div>
    </div>
  )HTML");

  Element* parent = GetElementById("parent");
  Element* scroller = GetElementById("scroller");
  EXPECT_TRUE(UsesCompositedScrolling(scroller->GetLayoutBox()));

  // Change the parent to have a transform.
  parent->setAttribute(html_names::kStyleAttr,
                       AtomicString("transform: translate(1px, 0);"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(UsesCompositedScrolling(scroller->GetLayoutBox()));

  // Change the parent to have no transform again.
  parent->removeAttribute(html_names::kStyleAttr);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(UsesCompositedScrolling(scroller->GetLayoutBox()));

  // Apply a transform to the scroller directly.
  scroller->setAttribute(html_names::kStyleAttr,
                         AtomicString("transform: translate(1px, 0);"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(UsesCompositedScrolling(scroller->GetLayoutBox()));
}

TEST_P(PaintLayerScrollableAreaTest,
       PromoteLayerRegardlessOfSelfAndAncestorOpacity) {
  SetBodyInnerHTML(R"HTML(
    <style>
    #scroller { overflow: scroll; height: 200px; width: 200px; background:
    white local content-box; contain: paint; }
    #scrolled { height: 300px; }
    </style>
    <div id="parent">
      <div id="scroller"><div id="scrolled"></div></div>
    </div>
  )HTML");

  Element* parent = GetElementById("parent");
  Element* scroller = GetElementById("scroller");
  EXPECT_TRUE(UsesCompositedScrolling(scroller->GetLayoutBox()));

  // Change the parent to be partially translucent.
  parent->setAttribute(html_names::kStyleAttr, AtomicString("opacity: 0.5;"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(UsesCompositedScrolling(scroller->GetLayoutBox()));

  // Change the parent to be opaque again.
  parent->setAttribute(html_names::kStyleAttr, AtomicString("opacity: 1;"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(UsesCompositedScrolling(scroller->GetLayoutBox()));

  // Make the scroller translucent.
  scroller->setAttribute(html_names::kStyleAttr, AtomicString("opacity: 0.5"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(UsesCompositedScrolling(scroller->GetLayoutBox()));
}

// Test that will-change: transform applied to the scroller will cause the
// scrolling contents layer to be promoted.
TEST_P(PaintLayerScrollableAreaTest, CompositedScrollOnWillChangeTransform) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #scroller { overflow: scroll; height: 100px; width: 100px; }
      #scrolled { height: 300px; }
    </style>
    <div id="scroller"><div id="scrolled"></div></div>
  )HTML");

  Element* scroller = GetElementById("scroller");
  EXPECT_FALSE(UsesCompositedScrolling(scroller->GetLayoutBox()));

  scroller->setAttribute(html_names::kStyleAttr,
                         AtomicString("will-change: transform"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(UsesCompositedScrolling(scroller->GetLayoutBox()));

  scroller->setAttribute(html_names::kStyleAttr, g_empty_atom);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(UsesCompositedScrolling(scroller->GetLayoutBox()));
}

// Test that will-change: transform applied to the scroller will cause the
// scrolling contents layer to be promoted.
TEST_P(PaintLayerScrollableAreaTest, ScrollLayerOnPointerEvents) {
  SetPreferCompositingToLCDText(true);
  SetBodyInnerHTML(R"HTML(
    <style>
      #scroller { overflow: scroll; height: 100px; width: 100px; }
      #scrolled { height: 300px; }
    </style>
    <div id="scroller"><div id="scrolled"></div></div>
  )HTML");

  Element* scroller = GetElementById("scroller");
  EXPECT_TRUE(UsesCompositedScrolling(scroller->GetLayoutBox()));

  // pointer-events: none does not affect whether composited scrolling is
  // present.
  scroller->setAttribute(html_names::kStyleAttr,
                         AtomicString("pointer-events: none"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(UsesCompositedScrolling(scroller->GetLayoutBox()));

  // visibility: hidden causes the scroller to be invisible for hit testing,
  // so ScrollsOverflow becomes false on the PaintLayerScrollableArea, and hence
  // composited scrolling is not present.
  scroller->setAttribute(html_names::kStyleAttr,
                         AtomicString("visibility: hidden"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(UsesCompositedScrolling(scroller->GetLayoutBox()));

  scroller->setAttribute(html_names::kStyleAttr, g_empty_atom);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(UsesCompositedScrolling(scroller->GetLayoutBox()));
}

// Test that <input> elements don't use composited scrolling even with
// "will-change:transform".
TEST_P(PaintLayerScrollableAreaTest, InputElementPromotionTest) {
  SetBodyInnerHTML(R"HTML(
    <!DOCTYPE html>
    <style>
     .composited { will-change: transform; }
    </style>
    <input id='input' width=10 style='font-size:40pt;'/>
  )HTML");

  Element* element = GetElementById("input");
  EXPECT_FALSE(HasDirectCompositingReasons(element->GetLayoutObject()));
  EXPECT_FALSE(UsesCompositedScrolling(element->GetLayoutBox()));

  element->setAttribute(html_names::kClassAttr, AtomicString("composited"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(HasDirectCompositingReasons(element->GetLayoutObject()));
  EXPECT_FALSE(UsesCompositedScrolling(element->GetLayoutBox()));
}

// Test that <select> elements use composited scrolling with
// "will-change:transform".
TEST_P(PaintLayerScrollableAreaTest, SelectElementPromotionTest) {
  SetBodyInnerHTML(R"HTML(
    <!DOCTYPE html>
    <style>
     .composited { will-change: transform; }
    </style>
    <select id='select' size='2'>
      <option> value 1</option>
      <option> value 2</option>
      <option> value 3</option>
      <option> value 4</option>
    </select>
  )HTML");

  Element* element = GetElementById("select");
  EXPECT_FALSE(HasDirectCompositingReasons(element->GetLayoutObject()));
  EXPECT_FALSE(UsesCompositedScrolling(element->GetLayoutBox()));

  element->setAttribute(html_names::kClassAttr, AtomicString("composited"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(HasDirectCompositingReasons(element->GetLayoutBox()));
  EXPECT_TRUE(UsesCompositedScrolling(element->GetLayoutBox()));
}

// Ensure OverlayScrollbarColorTheme get updated when page load
TEST_P(PaintLayerScrollableAreaTest, OverlayScrollbarColorThemeUpdated) {
  SetBodyInnerHTML(R"HTML(
    <style>
    div { overflow: scroll; }
    #white { background-color: white; }
    #black { background-color: black; }
    </style>
    <div id="none">a</div>
    <div id="white">b</div>
    <div id="black">c</div>
  )HTML");

  PaintLayer* none_layer = GetPaintLayerByElementId("none");
  PaintLayer* white_layer = GetPaintLayerByElementId("white");
  PaintLayer* black_layer = GetPaintLayerByElementId("black");

  ASSERT_TRUE(none_layer);
  ASSERT_TRUE(white_layer);
  ASSERT_TRUE(black_layer);

  ASSERT_EQ(mojom::blink::ColorScheme::kLight,
            none_layer->GetScrollableArea()->GetOverlayScrollbarColorScheme());
  ASSERT_EQ(mojom::blink::ColorScheme::kLight,
            white_layer->GetScrollableArea()->GetOverlayScrollbarColorScheme());
  ASSERT_EQ(mojom::blink::ColorScheme::kDark,
            black_layer->GetScrollableArea()->GetOverlayScrollbarColorScheme());
}

TEST_P(PaintLayerScrollableAreaTest,
       RecalculatesScrollbarOverlayIfBackgroundChanges) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #scroller {
        width: 10px;
        height: 10px;
        overflow: scroll;
      }
      .forcescroll { height: 1000px; }
    </style>
    <div id="scroller">
      <div class="forcescroll"></div>
    </div>
  )HTML");
  PaintLayer* scroll_paint_layer = GetPaintLayerByElementId("scroller");
  EXPECT_EQ(mojom::blink::ColorScheme::kLight,
            scroll_paint_layer->GetScrollableArea()
                ->GetOverlayScrollbarColorScheme());

  GetElementById("scroller")
      ->setAttribute(html_names::kStyleAttr,
                     AtomicString("background: rgb(34, 85, 51);"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(mojom::blink::ColorScheme::kDark,
            scroll_paint_layer->GetScrollableArea()
                ->GetOverlayScrollbarColorScheme());

  GetElementById("scroller")
      ->setAttribute(html_names::kStyleAttr,
                     AtomicString("background: rgb(236, 143, 185);"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(mojom::blink::ColorScheme::kLight,
            scroll_paint_layer->GetScrollableArea()
                ->GetOverlayScrollbarColorScheme());
}

// The scrollbar overlay color theme should follow the used color scheme when a
// background color is not available on the scroller itself.
TEST_P(PaintLayerScrollableAreaTest, PreferredOverlayScrollbarColorTheme) {
  ColorSchemeHelper color_scheme_helper(GetDocument());
  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kDark);
  SetBodyInnerHTML(R"HTML(
    <meta name="color-scheme" content="light dark">
    <style>
      .scroller {
        width: 10px;
        height: 10px;
        overflow: scroll;
      }
      #white { background-color: white; }
      #black { background-color: black; }
      .forcescroll { height: 1000px; }
    </style>
    <div class="scroller" id="none">
      <div class="forcescroll"></div>
    </div>
    <div class="scroller" id="white">
      <div class="forcescroll"></div>
    </div>
    <div class="scroller" id="black">
      <div class="forcescroll"></div>
    </div>
  )HTML");

  PaintLayer* none_layer = GetPaintLayerByElementId("none");
  PaintLayer* white_layer = GetPaintLayerByElementId("white");
  PaintLayer* black_layer = GetPaintLayerByElementId("black");
  EXPECT_EQ(mojom::blink::ColorScheme::kDark,
            none_layer->GetScrollableArea()->GetOverlayScrollbarColorScheme());
  EXPECT_EQ(mojom::blink::ColorScheme::kLight,
            white_layer->GetScrollableArea()->GetOverlayScrollbarColorScheme());
  EXPECT_EQ(mojom::blink::ColorScheme::kDark,
            black_layer->GetScrollableArea()->GetOverlayScrollbarColorScheme());

  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kLight);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(mojom::blink::ColorScheme::kLight,
            none_layer->GetScrollableArea()->GetOverlayScrollbarColorScheme());
  EXPECT_EQ(mojom::blink::ColorScheme::kLight,
            white_layer->GetScrollableArea()->GetOverlayScrollbarColorScheme());
  EXPECT_EQ(mojom::blink::ColorScheme::kDark,
            black_layer->GetScrollableArea()->GetOverlayScrollbarColorScheme());
}

TEST_P(PaintLayerScrollableAreaTest, HideTooltipWhenScrollPositionChanges) {
  SetBodyInnerHTML(R"HTML(
    <style>
    #scroller { width: 100px; height: 100px; overflow: scroll; }
    #scrolled { height: 300px; }
    </style>
    <div id="scroller"><div id="scrolled"></div></div>
  )HTML");

  Element* scroller = GetElementById("scroller");
  PaintLayerScrollableArea* scrollable_area =
      scroller->GetLayoutBox()->GetScrollableArea();
  ASSERT_TRUE(scrollable_area);

  EXPECT_CALL(GetChromeClient(), MockUpdateTooltipUnderCursor(
                                     GetDocument().GetFrame(), String(), _))
      .Times(1);
  scrollable_area->SetScrollOffset(ScrollOffset(1, 1),
                                   mojom::blink::ScrollType::kUser,
                                   cc::ScrollSourceType::kNone);

  // Programmatic scrolling should not dismiss the tooltip, so
  // UpdateTooltipUnderCursor should not be called for this invocation.
  EXPECT_CALL(GetChromeClient(), MockUpdateTooltipUnderCursor(
                                     GetDocument().GetFrame(), String(), _))
      .Times(0);
  scrollable_area->SetScrollOffset(ScrollOffset(2, 2),
                                   mojom::blink::ScrollType::kProgrammatic,
                                   cc::ScrollSourceType::kNone);
}

TEST_P(PaintLayerScrollableAreaTest, IncludeOverlayScrollbarsInVisibleWidth) {
  USE_NON_OVERLAY_SCROLLBARS_OR_QUIT();

  SetBodyInnerHTML(R"HTML(
    <style>
    #scroller { overflow: overlay; height: 100px; width: 100px; }
    #scrolled { width: 100px; height: 200px; }
    </style>
    <div id="scroller"><div id="scrolled"></div></div>
  )HTML");

  Element* scroller = GetElementById("scroller");
  ASSERT_TRUE(scroller);
  PaintLayerScrollableArea* scrollable_area =
      scroller->GetLayoutBox()->GetScrollableArea();
  ASSERT_TRUE(scrollable_area);
  scrollable_area->SetScrollOffset(ScrollOffset(100, 0),
                                   mojom::blink::ScrollType::kClamping,
                                   cc::ScrollSourceType::kStationaryScroll);
  EXPECT_EQ(scrollable_area->GetScrollOffset().x(), 15);
}

TEST_P(PaintLayerScrollableAreaTest, ShowAutoScrollbarsForVisibleContent) {
  USE_NON_OVERLAY_SCROLLBARS_OR_QUIT();

  SetBodyInnerHTML(R"HTML(
    <style>
    #outerDiv {
      width: 15px;
      height: 100px;
      overflow-y: auto;
      overflow-x: hidden;
    }
    #innerDiv {
      height:300px;
      width: 1px;
    }
    </style>
    <div id='outerDiv'>
      <div id='innerDiv'></div>
    </div>
  )HTML");

  Element* outer_div = GetElementById("outerDiv");
  ASSERT_TRUE(outer_div);
  outer_div->GetLayoutBox()->SetNeedsLayout("test");
  UpdateAllLifecyclePhasesForTest();
  PaintLayerScrollableArea* scrollable_area =
      outer_div->GetLayoutBox()->GetScrollableArea();
  ASSERT_TRUE(scrollable_area);
  EXPECT_TRUE(scrollable_area->HasVerticalScrollbar());
}

TEST_P(PaintLayerScrollableAreaTest, FloatOverflowInRtlContainer) {
  USE_NON_OVERLAY_SCROLLBARS_OR_QUIT();

  SetBodyInnerHTML(R"HTML(
    <!DOCTYPE html>
    <style>
    #container {
      width: 200px;
      overflow-x: auto;
      overflow-y: scroll;
      direction: rtl;
    }
    </style>
    <div id='container'>
      <div style='float:left'>
    lorem ipsum
      </div>
    </div>
  )HTML");

  Element* container = GetElementById("container");
  ASSERT_TRUE(container);
  PaintLayerScrollableArea* scrollable_area =
      container->GetLayoutBox()->GetScrollableArea();
  ASSERT_TRUE(scrollable_area);
  EXPECT_FALSE(scrollable_area->HasHorizontalScrollbar());
}

TEST_P(PaintLayerScrollableAreaTest, ScrollOriginInRtlContainer) {
  SetBodyInnerHTML(R"HTML(
    <!DOCTYPE html>
    <style>
    #container {
      width: 200px;
      overflow: auto;
      direction: rtl;
    }
    #content {
      width: 300px;
    }
    </style>
    <div id='container'>
      <div id='content'>
    lorem ipsum
      <div>
    </div>
  )HTML");

  Element* container = GetElementById("container");
  ASSERT_TRUE(container);
  PaintLayerScrollableArea* scrollable_area =
      container->GetLayoutBox()->GetScrollableArea();
  ASSERT_TRUE(scrollable_area);
  EXPECT_EQ(scrollable_area->ScrollOrigin().x(), 100);
}

TEST_P(PaintLayerScrollableAreaTest, OverflowHiddenScrollOffsetInvalidation) {
  SetBodyInnerHTML(R"HTML(
    <style>
    #scroller {
      overflow: hidden;
      height: 200px;
      width: 200px;
    }
    </style>
    <div id='scroller'>
      <div id='forceScroll' style='height: 2000px;'></div>
    </div>
  )HTML");

  auto* scroller = GetLayoutBoxByElementId("scroller");
  auto* scrollable_area = scroller->GetScrollableArea();

  const auto* properties = scroller->FirstFragment().PaintProperties();

  // No scroll offset translation is needed when scroll offset is zero.
  EXPECT_EQ(nullptr, properties->ScrollTranslation());
  EXPECT_EQ(ScrollOffset(0, 0), scrollable_area->GetScrollOffset());

  // A property update is needed when scroll offset changes.
  scrollable_area->SetScrollOffset(ScrollOffset(0, 1),
                                   mojom::blink::ScrollType::kProgrammatic,
                                   cc::ScrollSourceType::kNone);
  EXPECT_TRUE(scroller->NeedsPaintPropertyUpdate());
  UpdateAllLifecyclePhasesExceptPaint();
  EXPECT_TRUE(scroller->PaintingLayer()->SelfNeedsRepaint());

  // A scroll offset translation is needed when scroll offset is non-zero.
  EXPECT_EQ(ScrollOffset(0, 1), scrollable_area->GetScrollOffset());
  EXPECT_NE(nullptr, properties->ScrollTranslation());

  UpdateAllLifecyclePhasesForTest();

  scrollable_area->SetScrollOffset(ScrollOffset(0, 2),
                                   mojom::blink::ScrollType::kProgrammatic,
                                   cc::ScrollSourceType::kNone);
  EXPECT_TRUE(scroller->NeedsPaintPropertyUpdate());
  UpdateAllLifecyclePhasesExceptPaint();
  EXPECT_TRUE(scroller->PaintingLayer()->SelfNeedsRepaint());

  // A scroll offset translation is still needed when scroll offset is non-zero.
  EXPECT_EQ(ScrollOffset(0, 2), scrollable_area->GetScrollOffset());
  EXPECT_NE(nullptr, properties->ScrollTranslation());

  UpdateAllLifecyclePhasesForTest();

  scrollable_area->SetScrollOffset(ScrollOffset(0, 0),
                                   mojom::blink::ScrollType::kProgrammatic,
                                   cc::ScrollSourceType::kNone);
  EXPECT_TRUE(scroller->NeedsPaintPropertyUpdate());
  UpdateAllLifecyclePhasesExceptPaint();
  EXPECT_TRUE(scroller->PaintingLayer()->SelfNeedsRepaint());

  // No scroll offset translation is needed when scroll offset is zero.
  EXPECT_EQ(nullptr, properties->ScrollTranslation());
  EXPECT_EQ(ScrollOffset(0, 0), scrollable_area->GetScrollOffset());
}

TEST_P(PaintLayerScrollableAreaTest, ScrollDoesNotInvalidate) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #scroller {
        overflow: scroll;
        height: 200px;
        width: 200px;
        background: linear-gradient(black, white);
      }
    </style>
    <div id='scroller'>
      <div id='forceScroll' style='height: 2000px;'></div>
    </div>
  )HTML");

  auto* scroller = GetLayoutBoxByElementId("scroller");
  auto* scrollable_area = scroller->GetScrollableArea();

  const auto* properties = scroller->FirstFragment().PaintProperties();
  // Scroll offset translation is needed even when scroll offset is zero.
  EXPECT_NE(nullptr, properties->ScrollTranslation());
  EXPECT_EQ(ScrollOffset(0, 0), scrollable_area->GetScrollOffset());

  // Changing the scroll offset should not require paint invalidation.
  scrollable_area->SetScrollOffset(ScrollOffset(0, 1),
                                   mojom::blink::ScrollType::kProgrammatic,
                                   cc::ScrollSourceType::kNone);
  EXPECT_FALSE(scroller->ShouldDoFullPaintInvalidation());
  EXPECT_TRUE(scroller->NeedsPaintPropertyUpdate());
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(ScrollOffset(0, 1), scrollable_area->GetScrollOffset());
  EXPECT_NE(nullptr, properties->ScrollTranslation());
}

TEST_P(PaintLayerScrollableAreaTest, ScrollWithStickyNeedsCompositingUpdate) {
  SetBodyInnerHTML(R"HTML(
    <style>
      * {
        margin: 0;
      }
      body {
        height: 610px;
        width: 820px;
      }
      #sticky {
        height: 10px;
        left: 50px;
        position: sticky;
        top: 50px;
        width: 10px;
      }
    </style>
    <div id=sticky></div>
  )HTML");

  auto* scrollable_area = GetLayoutView().GetScrollableArea();
  EXPECT_EQ(ScrollOffset(0, 0), scrollable_area->GetScrollOffset());

  // Changing the scroll offset requires a compositing update to rerun overlap
  // testing.
  scrollable_area->SetScrollOffset(ScrollOffset(0, 1),
                                   mojom::blink::ScrollType::kProgrammatic,
                                   cc::ScrollSourceType::kNone);
  UpdateAllLifecyclePhasesExceptPaint();
  EXPECT_EQ(GetDocument().View()->GetPaintArtifactCompositor()->NeedsUpdate(),
            PaintArtifactCompositor::UpdateType::kNone);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(ScrollOffset(0, 1), scrollable_area->GetScrollOffset());
}

TEST_P(PaintLayerScrollableAreaTest,
       ScrollWithFixedDoesNotNeedCompositingUpdate) {
  SetBodyInnerHTML(R"HTML(
    <style>
      * {
        margin: 0;
      }
      body {
        height: 610px;
        width: 820px;
      }
      #fixed {
        height: 10px;
        left: 50px;
        position: fixed;
        top: 50px;
        width: 10px;
      }
    </style>
    <div id=fixed></div>
  )HTML");

  auto* scrollable_area = GetLayoutView().GetScrollableArea();
  EXPECT_EQ(ScrollOffset(0, 0), scrollable_area->GetScrollOffset());

  // Changing the scroll offset should not require a compositing update even
  // though fixed-pos content is present as fixed bounds is already expanded to
  // include all possible scroll offsets.
  scrollable_area->SetScrollOffset(ScrollOffset(0, 1),
                                   mojom::blink::ScrollType::kProgrammatic,
                                   cc::ScrollSourceType::kNone);
  UpdateAllLifecyclePhasesExceptPaint();
  EXPECT_EQ(GetDocument().View()->GetPaintArtifactCompositor()->NeedsUpdate(),
            PaintArtifactCompositor::UpdateType::kNone);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(ScrollOffset(0, 1), scrollable_area->GetScrollOffset());
}

TEST_P(PaintLayerScrollableAreaTest,
       ScrollWithLocalAttachmentBackgroundInScrollingContents) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #scroller {
        overflow: scroll;
        height: 200px;
        width: 200px;
        background: linear-gradient(black, white);
        background-attachment: local;
      }
    </style>
    <div id='scroller'>
      <div id='forceScroll' style='height: 2000px;'></div>
    </div>
  )HTML");

  auto* scroller = GetLayoutBoxByElementId("scroller");
  auto* scrollable_area = scroller->GetScrollableArea();
  EXPECT_EQ(kBackgroundPaintInContentsSpace,
            scroller->GetBackgroundPaintLocation());
  EXPECT_FALSE(scrollable_area->BackgroundNeedsRepaintOnScroll());
  EXPECT_TRUE(UsesCompositedScrolling(scroller));

  // Programmatically changing the scroll offset.
  scrollable_area->SetScrollOffset(ScrollOffset(0, 1),
                                   mojom::blink::ScrollType::kProgrammatic,
                                   cc::ScrollSourceType::kNone);
  // No paint invalidation because it uses composited scrolling.
  EXPECT_FALSE(scroller->ShouldDoFullPaintInvalidation());
  EXPECT_FALSE(scroller->BackgroundNeedsFullPaintInvalidation());

  EXPECT_TRUE(scroller->NeedsPaintPropertyUpdate());
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(ScrollOffset(0, 1), scrollable_area->GetScrollOffset());
  const auto* properties = scroller->FirstFragment().PaintProperties();
  EXPECT_NE(nullptr, properties->ScrollTranslation());
}

TEST_P(PaintLayerScrollableAreaTest, ScrollWith3DPreserveParent) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #scroller {
        overflow-y: scroll;
        height: 200px;
        width: 200px;
        background: white;
        /* TODO(crbug.com/1256990): This is to work around the issue of
           unexpected effect node on a non-self-painting PaintLayer. */
        position: relative;
      }
    </style>
    <div style='transform-style: preserve-3d;'>
      <div id='scroller'>
        <div style='height: 2000px;'></div>
      </div>
    </div>
  )HTML");

  auto* scroller = GetLayoutBoxByElementId("scroller");
  EXPECT_EQ(kBackgroundPaintInBorderBoxSpace,
            scroller->GetBackgroundPaintLocation());
}

TEST_P(PaintLayerScrollableAreaTest,
       ScrollWithLocalAttachmentBackgroundInMainLayer) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #scroller {
        overflow: scroll;
        height: 200px;
        width: 200px;
        border: 10px dashed black;
        background: linear-gradient(black, white) local, yellow;
      }
    </style>
    <div id='scroller'>
      <div id='forceScroll' style='height: 2000px;'></div>
    </div>
  )HTML");

  auto* scroller = GetLayoutBoxByElementId("scroller");
  auto* scrollable_area = scroller->GetScrollableArea();
  EXPECT_EQ(kBackgroundPaintInBothSpaces,
            scroller->GetBackgroundPaintLocation());
  EXPECT_TRUE(scrollable_area->BackgroundNeedsRepaintOnScroll());

  // Programmatically changing the scroll offset.
  scrollable_area->SetScrollOffset(ScrollOffset(0, 1),
                                   mojom::blink::ScrollType::kProgrammatic,
                                   cc::ScrollSourceType::kNone);
  // No invalidation because the background paints into the main layer.
  EXPECT_TRUE(scroller->ShouldDoFullPaintInvalidation());
  EXPECT_TRUE(scroller->BackgroundNeedsFullPaintInvalidation());
  EXPECT_TRUE(scroller->NeedsPaintPropertyUpdate());
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(ScrollOffset(0, 1), scrollable_area->GetScrollOffset());
  const auto* properties = scroller->FirstFragment().PaintProperties();
  EXPECT_NE(nullptr, properties->ScrollTranslation());
}

TEST_P(PaintLayerScrollableAreaTest, ViewScrollWithFixedAttachmentBackground) {
  SetBodyInnerHTML(R"HTML(
    <style>
      html, #fixed-background {
        background: linear-gradient(black, white) fixed;
      }
      #fixed-background {
        width: 200px;
        height: 200px;
        overflow: scroll;
      }
    </style>
    <div id="fixed-background">
      <div style="height: 3000px"></div>
    </div>
    <div style="height: 3000px"></div>
  )HTML");

  EXPECT_EQ(kBackgroundPaintInContentsSpace,
            GetLayoutView().GetBackgroundPaintLocation());
  auto* fixed_background_div = GetLayoutBoxByElementId("fixed-background");
  EXPECT_EQ(kBackgroundPaintInBorderBoxSpace,
            fixed_background_div->GetBackgroundPaintLocation());
  auto* div_scrollable_area = fixed_background_div->GetScrollableArea();
  auto* view_scrollable_area = GetLayoutView().GetScrollableArea();

  // Programmatically changing the view's scroll offset. Should invalidate all
  // objects with fixed attachment background.
  view_scrollable_area->SetScrollOffset(ScrollOffset(0, 1),
                                        mojom::blink::ScrollType::kProgrammatic,
                                        cc::ScrollSourceType::kNone);
  EXPECT_TRUE(fixed_background_div->ShouldDoFullPaintInvalidation());
  EXPECT_TRUE(fixed_background_div->BackgroundNeedsFullPaintInvalidation());
  EXPECT_FALSE(fixed_background_div->NeedsPaintPropertyUpdate());
  EXPECT_TRUE(GetLayoutView().ShouldDoFullPaintInvalidation());
  EXPECT_TRUE(GetLayoutView().BackgroundNeedsFullPaintInvalidation());
  EXPECT_TRUE(GetLayoutView().NeedsPaintPropertyUpdate());
  UpdateAllLifecyclePhasesForTest();

  // Programmatically changing the div's scroll offset. Should invalidate the
  // scrolled div with fixed attachment background.
  div_scrollable_area->SetScrollOffset(ScrollOffset(0, 1),
                                       mojom::blink::ScrollType::kProgrammatic,
                                       cc::ScrollSourceType::kNone);
  EXPECT_TRUE(fixed_background_div->ShouldDoFullPaintInvalidation());
  EXPECT_TRUE(fixed_background_div->BackgroundNeedsFullPaintInvalidation());
  EXPECT_TRUE(fixed_background_div->NeedsPaintPropertyUpdate());
  EXPECT_FALSE(GetLayoutView().ShouldDoFullPaintInvalidation());
  EXPECT_FALSE(GetLayoutView().BackgroundNeedsFullPaintInvalidation());
  EXPECT_FALSE(GetLayoutView().NeedsPaintPropertyUpdate());
}

TEST_P(PaintLayerScrollableAreaTest,
       ViewScrollWithSolidColorFixedAttachmentBackground) {
  SetBodyInnerHTML(R"HTML(
    <style>
      html, #fixed-background {
        background: green fixed;
      }
      #fixed-background {
        width: 200px;
        height: 200px;
        overflow: scroll;
      }
    </style>
    <div id="fixed-background">
      <div style="height: 3000px"></div>
    </div>
    <div style="height: 3000px"></div>
  )HTML");

  // Fixed-attachment solid-color background should be treated as default
  // attachment.
  EXPECT_EQ(kBackgroundPaintInContentsSpace,
            GetLayoutView().GetBackgroundPaintLocation());
  auto* fixed_background_div = GetLayoutBoxByElementId("fixed-background");
  EXPECT_EQ(kBackgroundPaintInContentsSpace,
            fixed_background_div->GetBackgroundPaintLocation());
  auto* div_scrollable_area = fixed_background_div->GetScrollableArea();
  auto* view_scrollable_area = GetLayoutView().GetScrollableArea();

  // Programmatically changing the view's scroll offset. Should invalidate all
  // objects with fixed attachment background.
  view_scrollable_area->SetScrollOffset(ScrollOffset(0, 1),
                                        mojom::blink::ScrollType::kProgrammatic,
                                        cc::ScrollSourceType::kNone);
  EXPECT_FALSE(fixed_background_div->ShouldDoFullPaintInvalidation());
  EXPECT_FALSE(fixed_background_div->BackgroundNeedsFullPaintInvalidation());
  EXPECT_FALSE(fixed_background_div->NeedsPaintPropertyUpdate());
  EXPECT_FALSE(GetLayoutView().ShouldDoFullPaintInvalidation());
  EXPECT_FALSE(GetLayoutView().BackgroundNeedsFullPaintInvalidation());
  EXPECT_TRUE(GetLayoutView().NeedsPaintPropertyUpdate());
  UpdateAllLifecyclePhasesForTest();

  // Programmatically changing the div's scroll offset. Should invalidate the
  // scrolled div with fixed attachment background.
  div_scrollable_area->SetScrollOffset(ScrollOffset(0, 1),
                                       mojom::blink::ScrollType::kProgrammatic,
                                       cc::ScrollSourceType::kNone);
  EXPECT_FALSE(fixed_background_div->ShouldDoFullPaintInvalidation());
  EXPECT_FALSE(fixed_background_div->BackgroundNeedsFullPaintInvalidation());
  EXPECT_TRUE(fixed_background_div->NeedsPaintPropertyUpdate());
  EXPECT_FALSE(GetLayoutView().ShouldDoFullPaintInvalidation());
  EXPECT_FALSE(GetLayoutView().BackgroundNeedsFullPaintInvalidation());
  EXPECT_FALSE(GetLayoutView().NeedsPaintPropertyUpdate());
}

TEST_P(PaintLayerScrollableAreaTest,
       ViewScrollWithFixedAttachmentBackgroundPreferCompositingToLCDText) {
  SetPreferCompositingToLCDText(true);
  SetBodyInnerHTML(R"HTML(
    <style>
      html {
        background: linear-gradient(black, white) fixed;
      }
      #fixed-background {
        background: linear-gradient(black, white) fixed,
                    linear-gradient(blue, yellow) local;
        width: 200px;
        height: 200px;
        overflow: scroll;
      }
    </style>
    <div id="fixed-background">
      <div style="height: 3000px"></div>
    </div>
    <div style="height: 3000px"></div>
  )HTML");

  EXPECT_EQ(kBackgroundPaintInBorderBoxSpace,
            GetLayoutView().GetBackgroundPaintLocation());
  auto* fixed_background_div = GetLayoutBoxByElementId("fixed-background");
  EXPECT_EQ(kBackgroundPaintInBorderBoxSpace,
            fixed_background_div->GetBackgroundPaintLocation());
  auto* div_scrollable_area = fixed_background_div->GetScrollableArea();
  auto* view_scrollable_area = GetLayoutView().GetScrollableArea();

  // Programmatically changing the view's scroll offset. Should invalidate all
  // objects with fixed attachment background except the layout view.
  view_scrollable_area->SetScrollOffset(ScrollOffset(0, 1),
                                        mojom::blink::ScrollType::kProgrammatic,
                                        cc::ScrollSourceType::kNone);
  EXPECT_TRUE(fixed_background_div->ShouldDoFullPaintInvalidation());
  EXPECT_TRUE(fixed_background_div->BackgroundNeedsFullPaintInvalidation());
  EXPECT_FALSE(fixed_background_div->NeedsPaintPropertyUpdate());
  EXPECT_FALSE(GetLayoutView().ShouldDoFullPaintInvalidation());
  EXPECT_FALSE(GetLayoutView().BackgroundNeedsFullPaintInvalidation());
  EXPECT_TRUE(GetLayoutView().NeedsPaintPropertyUpdate());
  UpdateAllLifecyclePhasesForTest();

  // Programmatically changing the div's scroll offset. Should invalidate the
  // scrolled div with fixed attachment background.
  div_scrollable_area->SetScrollOffset(ScrollOffset(0, 1),
                                       mojom::blink::ScrollType::kProgrammatic,
                                       cc::ScrollSourceType::kNone);
  EXPECT_TRUE(fixed_background_div->ShouldDoFullPaintInvalidation());
  EXPECT_TRUE(fixed_background_div->BackgroundNeedsFullPaintInvalidation());
  EXPECT_TRUE(fixed_background_div->NeedsPaintPropertyUpdate());
  EXPECT_FALSE(GetLayoutView().ShouldDoFullPaintInvalidation());
  EXPECT_FALSE(GetLayoutView().BackgroundNeedsFullPaintInvalidation());
  EXPECT_FALSE(GetLayoutView().NeedsPaintPropertyUpdate());
}

TEST_P(PaintLayerScrollableAreaTest, ViewScrollWithScrollAttachmentBackground) {
  SetPreferCompositingToLCDText(true);
  SetBodyInnerHTML(R"HTML(
    <style>html { background: linear-gradient(black, white) scroll; }</style>
    <div style="height: 3000px"></div>
  )HTML");

  // background-attachment: scroll on the view is equivalent to local.
  EXPECT_EQ(kBackgroundPaintInContentsSpace,
            GetLayoutView().GetBackgroundPaintLocation());
  auto* view_scrollable_area = GetLayoutView().GetScrollableArea();
  EXPECT_FALSE(view_scrollable_area->BackgroundNeedsRepaintOnScroll());
  view_scrollable_area->SetScrollOffset(ScrollOffset(0, 1),
                                        mojom::blink::ScrollType::kProgrammatic,
                                        cc::ScrollSourceType::kNone);
  EXPECT_FALSE(GetLayoutView().ShouldDoFullPaintInvalidation());
  EXPECT_FALSE(GetLayoutView().BackgroundNeedsFullPaintInvalidation());
  EXPECT_TRUE(GetLayoutView().NeedsPaintPropertyUpdate());
  UpdateAllLifecyclePhasesForTest();
}

TEST_P(PaintLayerScrollableAreaTest, ViewScrollWithLocalAttachmentBackground) {
  SetPreferCompositingToLCDText(true);
  SetBodyInnerHTML(R"HTML(
    <style>html { background: linear-gradient(black, white) local; }</style>
    <div style="height: 3000px"></div>
  )HTML");

  EXPECT_EQ(kBackgroundPaintInContentsSpace,
            GetLayoutView().GetBackgroundPaintLocation());
  auto* view_scrollable_area = GetLayoutView().GetScrollableArea();
  EXPECT_FALSE(view_scrollable_area->BackgroundNeedsRepaintOnScroll());
  view_scrollable_area->SetScrollOffset(ScrollOffset(0, 1),
                                        mojom::blink::ScrollType::kProgrammatic,
                                        cc::ScrollSourceType::kNone);
  EXPECT_FALSE(GetLayoutView().ShouldDoFullPaintInvalidation());
  EXPECT_FALSE(GetLayoutView().BackgroundNeedsFullPaintInvalidation());
  EXPECT_TRUE(GetLayoutView().NeedsPaintPropertyUpdate());
  UpdateAllLifecyclePhasesForTest();
}

TEST_P(PaintLayerScrollableAreaTest, HitTestOverlayScrollbars) {
  SetBodyInnerHTML(R"HTML(
    <style>
    html, body {
      margin: 0;
    }
    #scroller {
      overflow: scroll;
      height: 100px;
      width: 100px;
    }
    #scrolled {
      width: 1000px;
      height: 1000px;
    }
    </style>
    <div id='scroller'><div id='scrolled'></div></div>
  )HTML");

  auto* scroller = GetLayoutBoxByElementId("scroller");
  auto* scrollable_area = scroller->GetScrollableArea();

  scrollable_area->SetScrollbarsHiddenIfOverlay(true);

  HitTestRequest hit_request(HitTestRequest::kMove | HitTestRequest::kReadOnly);
  HitTestLocation location(PhysicalOffset(95, 5));
  HitTestResult hit_result(hit_request, location);
  GetDocument().GetLayoutView()->HitTest(location, hit_result);
  EXPECT_EQ(hit_result.GetScrollbar(), nullptr);
  location = HitTestLocation(PhysicalOffset(5, 95));
  hit_result = HitTestResult(hit_request, location);
  GetDocument().GetLayoutView()->HitTest(location, hit_result);
  EXPECT_EQ(hit_result.GetScrollbar(), nullptr);

  scrollable_area->SetScrollbarsHiddenIfOverlay(false);

  location = HitTestLocation(PhysicalOffset(95, 5));
  hit_result = HitTestResult(hit_request, location);
  GetDocument().GetLayoutView()->HitTest(location, hit_result);
  EXPECT_EQ(hit_result.GetScrollbar(), scrollable_area->VerticalScrollbar());
  location = HitTestLocation(PhysicalOffset(5, 95));
  hit_result = HitTestResult(hit_request, location);
  GetDocument().GetLayoutView()->HitTest(location, hit_result);
  EXPECT_EQ(hit_result.GetScrollbar(), scrollable_area->HorizontalScrollbar());
}

TEST_P(PaintLayerScrollableAreaTest,
       ShowNonCompositedScrollbarOnCompositorScroll) {
  // Scrollbars are always composited in RasterInducingScroll.
  if (RuntimeEnabledFeatures::RasterInducingScrollEnabled()) {
    return;
  }

  SetBodyInnerHTML(R"HTML(
    <style>
    html, body {
      margin: 0;
    }
    #scroller {
      overflow: scroll;
      height: 100px;
      width: 100px;
    }
    #scrolled {
      width: 1000px;
      height: 1000px;
    }
    </style>
    <div id='scroller'><div id='scrolled'></div></div>
  )HTML");

  auto* scroller = GetLayoutBoxByElementId("scroller");
  auto* scrollable_area = scroller->GetScrollableArea();

  scrollable_area->SetScrollbarsHiddenIfOverlay(true);

  EXPECT_TRUE(scrollable_area->ScrollbarsHiddenIfOverlay());

  // This is false because we prefer LCD-text by default and the scroller
  // doesn't have an opaque background to preserve LCD-text if composited.
  EXPECT_FALSE(scrollable_area->UsesCompositedScrolling());

  scrollable_area->SetScrollOffset(ScrollOffset(0, 20),
                                   mojom::blink::ScrollType::kCompositor,
                                   cc::ScrollSourceType::kNone);

  EXPECT_FALSE(scrollable_area->ScrollbarsHiddenIfOverlay());
}

TEST_P(PaintLayerScrollableAreaTest, CompositedStickyDescendant) {
  SetBodyInnerHTML(R"HTML(
    <div id=scroller style="overflow: scroll; width: 500px; height: 300px;
        will-change: transform">
      <div id=sticky style="top: 0px; position: sticky; background: green">
      </div>
      <div style="width: 10px; height: 700px; background: lightblue"></div>
    </div>
  )HTML");
  auto* scroller = GetLayoutBoxByElementId("scroller");
  auto* scrollable_area = scroller->GetScrollableArea();
  auto* sticky = GetLayoutBoxByElementId("sticky");

  EXPECT_EQ(&sticky->FirstFragment().LocalBorderBoxProperties().Transform(),
            sticky->FirstFragment().PaintProperties()->StickyTranslation());
  EXPECT_TRUE(sticky->FirstFragment()
                  .PaintProperties()
                  ->StickyTranslation()
                  ->IsIdentity());

  scrollable_area->SetScrollOffset(ScrollOffset(0, 50),
                                   mojom::blink::ScrollType::kUser,
                                   cc::ScrollSourceType::kNone);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(gfx::Vector2dF(0, 50), sticky->FirstFragment()
                                       .PaintProperties()
                                       ->StickyTranslation()
                                       ->Get2dTranslation());
}

TEST_P(PaintLayerScrollableAreaTest, StickyPositionUseCounter) {
  SetBodyInnerHTML(R"HTML(
    <div style="overflow: scroll; width: 500px; height: 300px;">
      <div id=test></div>
      <div id=forcescroll style="width: 10px; height: 700px;"></div>
    </div>
  )HTML");
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kPositionSticky));

  auto* test = GetElementById("test");
  test->setAttribute(html_names::kStyleAttr, AtomicString("position: sticky;"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kPositionSticky));

  test->setAttribute(html_names::kStyleAttr,
                     AtomicString("top: 0; position: sticky;"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kPositionSticky));
}

// Test when the observed behavior will change as a result of enabling
// OverscrollBehaviorRespectedOnAllScrollContainers.
TEST_P(PaintLayerScrollableAreaTest,
       OverscrollBehaviorOnNonScrollableScrollContainerUseCounter) {
  SetBodyInnerHTML(R"HTML(
    <div id=scroller style="overflow: auto; width: 300px; height: 300px;">
      <div id=content style="width: 200px; height: 200px;"></div>
    </div>
  )HTML");

  mojom::WebFeature feature =
      WebFeature::kOverscrollBehaviorOnNonScrollableScrollContainer;
  EXPECT_FALSE(GetDocument().IsUseCounted(feature));

  auto* scroller = GetElementById("scroller");
  scroller->SetInlineStyleProperty(CSSPropertyID::kOverscrollBehaviorY,
                                   CSSValueID::kNone);
  UpdateAllLifecyclePhasesForTest();
  // If we have non-auto overscroll behavior on a non-scrollable scroll
  // container, the behavior will be respected with the feature enabled.
  EXPECT_TRUE(GetDocument().IsUseCounted(feature));
  EXPECT_EQ(scroller->ComputedStyleRef().OverscrollBehaviorX(),
            EOverscrollBehavior::kAuto);
  EXPECT_EQ(scroller->ComputedStyleRef().OverscrollBehaviorY(),
            EOverscrollBehavior::kNone);

  GetDocument().ClearUseCounterForTesting(feature);
  EXPECT_FALSE(GetDocument().IsUseCounted(feature));

  scroller->SetInlineStyleProperty(CSSPropertyID::kOverflow,
                                   CSSValueID::kHidden);
  UpdateAllLifecyclePhasesForTest();
  // If we have non-auto overscroll behavior on a overflow: hidden scroll
  // container, the behavior will be respected with the feature enabled.
  EXPECT_TRUE(GetDocument().IsUseCounted(feature));
  EXPECT_EQ(scroller->ComputedStyleRef().OverflowX(), EOverflow::kHidden);
  EXPECT_EQ(scroller->ComputedStyleRef().OverflowY(), EOverflow::kHidden);

  GetDocument().ClearUseCounterForTesting(feature);
  EXPECT_FALSE(GetDocument().IsUseCounted(feature));

  auto* content = GetElementById("content");
  content->SetInlineStyleProperty(CSSPropertyID::kWidth, "400px");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(GetDocument().IsUseCounted(feature));

  GetDocument().ClearUseCounterForTesting(feature);
  EXPECT_FALSE(GetDocument().IsUseCounted(feature));

  scroller->SetInlineStyleProperty(CSSPropertyID::kOverscrollBehaviorY,
                                   CSSValueID::kAuto);
  UpdateAllLifecyclePhasesForTest();
  // If we have auto overscroll behavior on a scroll container, the behavior
  // will not be affected with the feature enabled.
  EXPECT_FALSE(GetDocument().IsUseCounted(feature));
  EXPECT_EQ(scroller->ComputedStyleRef().OverscrollBehaviorY(),
            EOverscrollBehavior::kAuto);
}

// Delayed scroll offset clamping should not crash. https://crbug.com/842495
TEST_P(PaintLayerScrollableAreaTest, IgnoreDelayedScrollOnDestroyedLayer) {
  SetBodyInnerHTML(R"HTML(
    <div id=scroller style="overflow: scroll; width: 200px; height: 200px;">
      <div style="height: 1000px;"></div>
    </div>
  )HTML");
  Element* scroller = GetElementById("scroller");
  {
    PaintLayerScrollableArea::DelayScrollOffsetClampScope scope(
        *GetDocument().View());
    PaintLayerScrollableArea::DelayScrollOffsetClampScope::SetNeedsClamp(
        scroller->GetLayoutBox()->GetScrollableArea());
    scroller->SetInlineStyleProperty(CSSPropertyID::kDisplay,
                                     CSSValueID::kNone);
    UpdateAllLifecyclePhasesForTest();
  }
}

// Clamping #target lays out an SVG image, whose nested
// DelayScrollOffsetClampScope used to walk and clear NeedsClampList() while
// the outer walk was still iterating it. With HeapVectorPromptlyFree, clear()
// freed the backing store under the outer loop (crbug.com/589094220). This
// test can be removed when prompt freeing of HeapVector backings is removed.
TEST_P(PaintLayerScrollableAreaTest,
       NestedDelayScrollOffsetClampScopeDuringScrollbarFetch) {
  const bool was_enabled = ProcessHeap::IsHeapVectorPromptlyFreeEnabled();
  ProcessHeap::SetHeapVectorPromptlyFreeEnabledForTesting(true);
  base::ScopedClosureRunner restore_promptly_free(base::BindOnce(
      &ProcessHeap::SetHeapVectorPromptlyFreeEnabledForTesting, was_enabled));

  GetDocument().GetSettings()->SetLoadsImagesAutomatically(true);
  SetBodyInnerHTML(R"HTML(
    <style>
      #flex { display: flex; }
      #container { container-type: size; width: 100px; }
      #tall {
        height: 100px;
      }
      .scroller { height: 50px; overflow: auto; }
      .content { height: 300px; }
      #target { height: 50px; overflow: auto; scrollbar-gutter: stable; }
      #target::-webkit-scrollbar { width: 10px; }
      @container (height > 200px) {
        #target::-webkit-scrollbar {
          width: 15px;
          background:
              url("data:image/svg+xml,<svg xmlns='http://www.w3.org/2000/svg'><style>@import 'data:text/css,';@font-face{font-family:a;src:url(data:text/css,)}%3C/style><foreignObject width='20' height='20'><div xmlns='http://www.w3.org/1999/xhtml' style='height:10px;overflow:auto'><div style='height:40px'></div></div></foreignObject></svg>");
        }
      }
    </style>
    <div id="flex">
      <div id="container">
        <div id="first" class="scroller"><div id="first_content" class="content"></div></div>
        <div id="target"></div>
        <div id="second" class="scroller"><div id="second_content" class="content"></div></div>
      </div>
      <div id="tall"></div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* first_area = GetLayoutBoxByElementId("first")->GetScrollableArea();
  auto* target_area = GetLayoutBoxByElementId("target")->GetScrollableArea();
  auto* second_area = GetLayoutBoxByElementId("second")->GetScrollableArea();
  ASSERT_TRUE(first_area);
  ASSERT_TRUE(target_area);
  ASSERT_TRUE(second_area);
  EXPECT_EQ(target_area->HypotheticalScrollbarThickness(kVerticalScrollbar),
            10);

  first_area->SetScrollOffset(ScrollOffset(0, 200),
                              mojom::blink::ScrollType::kProgrammatic,
                              cc::ScrollSourceType::kAbsoluteScroll);
  second_area->SetScrollOffset(ScrollOffset(0, 200),
                               mojom::blink::ScrollType::kProgrammatic,
                               cc::ScrollSourceType::kAbsoluteScroll);
  ASSERT_EQ(first_area->GetScrollOffset().y(), 200);
  ASSERT_EQ(second_area->GetScrollOffset().y(), 200);

  // Shrink scrollable content while stretching #container > 200px so that
  // clamping #target resolves the @container custom scrollbar rule and
  // synchronously lays out the SVG image inside ~DelayScrollOffsetClampScope().
  GetElementById("first_content")
      ->SetInlineStyleProperty(CSSPropertyID::kHeight, "80px");
  GetElementById("second_content")
      ->SetInlineStyleProperty(CSSPropertyID::kHeight, "90px");
  GetElementById("target")->SetInlineStyleProperty(CSSPropertyID::kHeight,
                                                   "60px");
  GetElementById("tall")->SetInlineStyleProperty(CSSPropertyID::kHeight,
                                                 "400px");
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(
      PaintLayerScrollableArea::DelayScrollOffsetClampScope::ClampingIsDelayed(
          *target_area));
  EXPECT_FALSE(first_area->NeedsScrollOffsetClamp());
  EXPECT_FALSE(target_area->NeedsScrollOffsetClamp());
  EXPECT_FALSE(second_area->NeedsScrollOffsetClamp());
  EXPECT_EQ(target_area->HypotheticalScrollbarThickness(kVerticalScrollbar),
            15);
  EXPECT_EQ(first_area->GetScrollOffset().y(), 30);
  EXPECT_EQ(second_area->GetScrollOffset().y(), 40);
}

class DelayScrollOffsetClampScopeTest : public RenderingTest {
 public:
  DelayScrollOffsetClampScopeTest()
      : RenderingTest(MakeGarbageCollected<SingleChildLocalFrameClient>()) {}
};

// A DelayScrollOffsetClampScope only delays clamping for its own frame view.
// Another frame's lifecycle (e.g. an SVGImage's) can run inside this frame's
// scope, and its scrollable areas must still be clamped when its own scope
// ends. crbug.com/589094220
TEST_F(DelayScrollOffsetClampScopeTest, ScopeIsPerFrameView) {
  SetBodyInnerHTML("<iframe></iframe>");
  SetChildFrameHTML(R"HTML(
    <div id="scroller" style="overflow: auto; height: 50px">
      <div style="height: 200px"></div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  using ClampScope = PaintLayerScrollableArea::DelayScrollOffsetClampScope;
  LocalFrameView& main_view = *GetDocument().View();
  LocalFrameView& child_view = *ChildDocument().View();
  PaintLayerScrollableArea* child_area =
      ChildDocument()
          .getElementById(AtomicString("scroller"))
          ->GetLayoutBox()
          ->GetScrollableArea();
  ASSERT_TRUE(child_area);
  PaintLayerScrollableArea* main_area =
      GetDocument().GetLayoutView()->GetScrollableArea();
  ASSERT_TRUE(main_area);

  ClampScope main_scope(main_view);
  EXPECT_TRUE(ClampScope::ClampingIsDelayed(*main_area));
  EXPECT_FALSE(ClampScope::ClampingIsDelayed(*child_area));
  {
    ClampScope child_scope(child_view);
    EXPECT_TRUE(ClampScope::ClampingIsDelayed(*child_area));
    ClampScope::SetNeedsClamp(child_area);
    EXPECT_TRUE(child_area->NeedsScrollOffsetClamp());
  }
  // The child frame's scope has ended, so its area is clamped even though
  // the main frame's scope is still alive.
  EXPECT_FALSE(child_area->NeedsScrollOffsetClamp());
  EXPECT_TRUE(ClampScope::ClampingIsDelayed(*main_area));
}

TEST_P(PaintLayerScrollableAreaTest, ScrollbarMaximum) {
  SetBodyInnerHTML(R"HTML(
    <style>
    #spacer {
      height: 17.984375px;
    }
    #scroller {
      border-top: 0.328125px solid gray;
      border-bottom: 0.328125px solid gray;
      height:149.34375px;
      width: 100px;
      overflow-y:auto;
    }
    #content {
      height: 156.578125px;
    }
    </style>
    <div id='spacer'></div>
    <div id='scroller'>
      <div id='content'></div>
    </div>
  )HTML");

  LayoutBox* scroller = GetLayoutBoxByElementId("scroller");
  PaintLayerScrollableArea* scrollable_area = scroller->GetScrollableArea();
  Scrollbar* scrollbar = scrollable_area->VerticalScrollbar();

  scrollable_area->ScrollBy(ScrollOffset(0, 1000),
                            mojom::blink::ScrollType::kProgrammatic);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(scrollbar->CurrentPos(), scrollbar->Maximum());
}

TEST_P(PaintLayerScrollableAreaTest, ScrollingBackgroundVisualRect) {
  SetBodyInnerHTML(R"HTML(
    <style>
      ::-webkit-scrollbar { display: none; }
      #scroller {
        width: 100.7px;
        height: 100.4px;
        overflow: scroll;
        border-top: 2.6px solid blue;
        border-left: 2.4px solid blue;
        will-change: transform;
      }
      #content {
        width: 50.7px;
        height: 200.4px;
      }
    </style>
    <div id="scroller">
      <div id="content"></div>
    </div>
  )HTML");

  EXPECT_EQ(gfx::Rect(2, 2, 101, 200),
            GetLayoutBoxByElementId("scroller")
                ->GetScrollableArea()
                ->ScrollingBackgroundVisualRect(PhysicalOffset()));
}

TEST_P(PaintLayerScrollableAreaTest, GetSnapPositionDoesNotChangeSelection) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #scroller {
        overflow: auto;
        width: 100px;
        height: 100px;
        scroll-snap-type: y mandatory;
      }
      .snap { height: 50px; scroll-snap-align: start; }
      #second { margin-top: 150px; }
    </style>
    <div id="scroller">
      <div id="first" class="snap"></div>
      <div id="second" class="snap"></div>
      <div style="height: 750px;"></div>
    </div>
  )HTML");
  auto* scroller = GetLayoutBoxByElementId("scroller");
  auto* scrollable_area = scroller->GetScrollableArea();
  const cc::TargetSnapAreaElementIds initial_ids(
      cc::ElementId(), CompositorElementIdFromDOMNodeId(
                           GetElementById("first")->GetDomNodeId()));
  const cc::TargetSnapAreaElementIds expected_ids(
      cc::ElementId(), CompositorElementIdFromDOMNodeId(
                           GetElementById("second")->GetDomNodeId()));
  ASSERT_TRUE(scrollable_area->GetSnapContainerData());
  ASSERT_EQ(
      initial_ids,
      scrollable_area->GetSnapContainerData()->GetTargetSnapAreaElementIds());
  ASSERT_EQ(ScrollOffset(), scrollable_area->GetScrollOffset());
  ASSERT_FALSE(scroller->NeedsPaintPropertyUpdate());

  const auto strategy = cc::SnapSelectionStrategy::CreateForEndPosition(
      gfx::PointF(0, 200), false, true);
  const auto snap = scrollable_area->GetSnapPosition(*strategy);
  ASSERT_TRUE(snap);
  EXPECT_EQ(cc::SnapPositionData::Type::kAligned, snap->type);
  EXPECT_EQ(gfx::PointF(0, 200), snap->position);
  EXPECT_EQ(expected_ids, snap->target_element_ids);
  EXPECT_EQ(
      initial_ids,
      scrollable_area->GetSnapContainerData()->GetTargetSnapAreaElementIds());
  EXPECT_EQ(ScrollOffset(), scrollable_area->GetScrollOffset());
  EXPECT_FALSE(scroller->NeedsPaintPropertyUpdate());

  EXPECT_TRUE(
      scrollable_area->SetTargetSnapAreaElementIds(snap->target_element_ids));
  EXPECT_EQ(
      expected_ids,
      scrollable_area->GetSnapContainerData()->GetTargetSnapAreaElementIds());
  EXPECT_EQ(ScrollOffset(), scrollable_area->GetScrollOffset());
  EXPECT_TRUE(scroller->NeedsPaintPropertyUpdate());
}

TEST_P(PaintLayerScrollableAreaTest,
       GetSnapPositionAndSetTargetAtCurrentOffset) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #scroller {
        overflow: auto;
        width: 100px;
        height: 100px;
        scroll-snap-type: y mandatory;
      }
      .snap { height: 50px; scroll-snap-align: start; }
      #second { margin-top: 150px; }
    </style>
    <div id="scroller">
      <div id="first" class="snap"></div>
      <div id="second" class="snap"></div>
      <div style="height: 750px;"></div>
    </div>
  )HTML");
  auto* scroller = GetLayoutBoxByElementId("scroller");
  auto* scrollable_area = scroller->GetScrollableArea();
  const cc::TargetSnapAreaElementIds initial_ids(
      cc::ElementId(), CompositorElementIdFromDOMNodeId(
                           GetElementById("first")->GetDomNodeId()));
  const cc::TargetSnapAreaElementIds expected_ids(
      cc::ElementId(), CompositorElementIdFromDOMNodeId(
                           GetElementById("second")->GetDomNodeId()));
  ASSERT_TRUE(scrollable_area->GetSnapContainerData());
  ASSERT_EQ(
      initial_ids,
      scrollable_area->GetSnapContainerData()->GetTargetSnapAreaElementIds());

  // A user scroll can reach the next snap area before snap selection is
  // updated. Finish painting the movement to isolate selection invalidation.
  scrollable_area->ScrollBy(ScrollOffset(0, 200),
                            mojom::blink::ScrollType::kUser,
                            mojom::blink::ScrollBehavior::kInstant);
  UpdateAllLifecyclePhasesForTest();
  ASSERT_EQ(ScrollOffset(0, 200), scrollable_area->GetScrollOffset());
  ASSERT_EQ(
      initial_ids,
      scrollable_area->GetSnapContainerData()->GetTargetSnapAreaElementIds());
  ASSERT_FALSE(scroller->NeedsPaintPropertyUpdate());

  const auto strategy = cc::SnapSelectionStrategy::CreateForEndPosition(
      scrollable_area->ScrollPosition(), false, true);
  const auto position = scrollable_area->GetSnapPositionAndSetTarget(*strategy);
  ASSERT_TRUE(position);
  EXPECT_EQ(gfx::PointF(0, 200), *position);
  EXPECT_EQ(
      expected_ids,
      scrollable_area->GetSnapContainerData()->GetTargetSnapAreaElementIds());
  EXPECT_EQ(ScrollOffset(0, 200), scrollable_area->GetScrollOffset());
  EXPECT_TRUE(scroller->NeedsPaintPropertyUpdate());

  UpdateAllLifecyclePhasesForTest();
  ASSERT_FALSE(scroller->NeedsPaintPropertyUpdate());
  EXPECT_FALSE(scrollable_area->SetTargetSnapAreaElementIds(expected_ids));
  EXPECT_FALSE(scroller->NeedsPaintPropertyUpdate());
  EXPECT_EQ(position, scrollable_area->GetSnapPositionAndSetTarget(*strategy));
  EXPECT_EQ(
      expected_ids,
      scrollable_area->GetSnapContainerData()->GetTargetSnapAreaElementIds());
  EXPECT_EQ(ScrollOffset(0, 200), scrollable_area->GetScrollOffset());
  EXPECT_FALSE(scroller->NeedsPaintPropertyUpdate());
}

TEST_P(PaintLayerScrollableAreaTest, GetSnapPositionWithMissingOrEmptyData) {
  SetBodyInnerHTML(R"HTML(
    <style>
      .scroller { overflow: auto; width: 100px; height: 100px; }
      #empty { scroll-snap-type: y mandatory; }
    </style>
    <div id="plain" class="scroller">
      <div style="height: 1000px;"></div>
    </div>
    <div id="empty" class="scroller">
      <div id="last-target" style="height: 50px; scroll-snap-align: start;"></div>
      <div style="height: 950px;"></div>
    </div>
  )HTML");
  ASSERT_FALSE(GetLayoutBoxByElementId("plain")
                   ->GetScrollableArea()
                   ->GetSnapContainerData());
  auto* empty_scroller = GetLayoutBoxByElementId("empty")->GetScrollableArea();
  const cc::TargetSnapAreaElementIds original_ids(
      cc::ElementId(), CompositorElementIdFromDOMNodeId(
                           GetElementById("last-target")->GetDomNodeId()));
  cc::SnapContainerData empty_data;
  empty_data.SetTargetSnapAreaElementIds(original_ids);
  empty_scroller->SetSnapContainerData(std::move(empty_data));
  ASSERT_EQ(0u, empty_scroller->GetSnapContainerData()->size());

  const auto strategy = cc::SnapSelectionStrategy::CreateForEndPosition(
      gfx::PointF(0, 200), false, true);
  for (const char* id : {"plain", "empty"}) {
    SCOPED_TRACE(id);
    auto* scroller = GetLayoutBoxByElementId(id);
    auto* scrollable_area = scroller->GetScrollableArea();
    ASSERT_FALSE(scroller->NeedsPaintPropertyUpdate());
    EXPECT_FALSE(scrollable_area->GetSnapPosition(*strategy));
    EXPECT_EQ(ScrollOffset(), scrollable_area->GetScrollOffset());
    EXPECT_FALSE(scroller->NeedsPaintPropertyUpdate());
    if (scrollable_area == empty_scroller) {
      const auto* data = scrollable_area->GetSnapContainerData();
      ASSERT_TRUE(data);
      EXPECT_EQ(original_ids, data->GetTargetSnapAreaElementIds());
    } else {
      EXPECT_FALSE(scrollable_area->GetSnapContainerData());
    }

    EXPECT_FALSE(scrollable_area->GetSnapPositionAndSetTarget(*strategy));
    EXPECT_EQ(ScrollOffset(), scrollable_area->GetScrollOffset());
    EXPECT_FALSE(scroller->NeedsPaintPropertyUpdate());
    if (scrollable_area == empty_scroller) {
      const auto* data = scrollable_area->GetSnapContainerData();
      ASSERT_TRUE(data);
      EXPECT_EQ(original_ids, data->GetTargetSnapAreaElementIds());
    } else {
      EXPECT_FALSE(scrollable_area->GetSnapContainerData());
    }
  }
}

TEST_P(PaintLayerScrollableAreaTest, GetSnapPositionNoneClearsTargets) {
  SetBodyInnerHTML(R"HTML(
    <div id="scroller" style="overflow: auto; width: 100px; height: 100px;
                              scroll-snap-type: y proximity;">
      <div id="target" style="height: 50px; scroll-snap-align: start;"></div>
      <div style="height: 950px;"></div>
    </div>
  )HTML");
  auto* scroller = GetLayoutBoxByElementId("scroller");
  auto* scrollable_area = scroller->GetScrollableArea();
  const cc::TargetSnapAreaElementIds initial_ids(
      cc::ElementId(), CompositorElementIdFromDOMNodeId(
                           GetElementById("target")->GetDomNodeId()));
  ASSERT_TRUE(scrollable_area->GetSnapContainerData());
  ASSERT_EQ(
      initial_ids,
      scrollable_area->GetSnapContainerData()->GetTargetSnapAreaElementIds());

  // Scroll outside the proximity range before selecting the final snap target.
  scrollable_area->ScrollBy(ScrollOffset(0, 200),
                            mojom::blink::ScrollType::kUser,
                            mojom::blink::ScrollBehavior::kInstant);
  UpdateAllLifecyclePhasesForTest();
  ASSERT_EQ(ScrollOffset(0, 200), scrollable_area->GetScrollOffset());
  ASSERT_EQ(
      initial_ids,
      scrollable_area->GetSnapContainerData()->GetTargetSnapAreaElementIds());
  ASSERT_FALSE(scroller->NeedsPaintPropertyUpdate());

  const auto strategy = cc::SnapSelectionStrategy::CreateForEndPosition(
      scrollable_area->ScrollPosition(), false, true);
  const auto snap = scrollable_area->GetSnapPosition(*strategy);
  ASSERT_TRUE(snap);
  EXPECT_EQ(cc::SnapPositionData::Type::kNone, snap->type);
  EXPECT_EQ(cc::TargetSnapAreaElementIds(), snap->target_element_ids);
  EXPECT_EQ(
      initial_ids,
      scrollable_area->GetSnapContainerData()->GetTargetSnapAreaElementIds());
  EXPECT_EQ(ScrollOffset(0, 200), scrollable_area->GetScrollOffset());
  EXPECT_FALSE(scroller->NeedsPaintPropertyUpdate());

  EXPECT_FALSE(scrollable_area->GetSnapPositionAndSetTarget(*strategy));
  EXPECT_EQ(
      cc::TargetSnapAreaElementIds(),
      scrollable_area->GetSnapContainerData()->GetTargetSnapAreaElementIds());
  EXPECT_EQ(ScrollOffset(0, 200), scrollable_area->GetScrollOffset());
  EXPECT_TRUE(scroller->NeedsPaintPropertyUpdate());
}

TEST_P(PaintLayerScrollableAreaTest,
       GetSnapPositionNoneRetainsOtherAxisTarget) {
  SetBodyInnerHTML(R"HTML(
    <div id="scroller" style="overflow: auto; width: 100px; height: 100px;
                              scroll-snap-type: y mandatory;">
      <div style="width: 1000px; height: 1000px;">
        <div id="target" style="width: 50px; height: 50px;
                                scroll-snap-align: start;"></div>
      </div>
    </div>
  )HTML");
  auto* scroller = GetLayoutBoxByElementId("scroller");
  auto* scrollable_area = scroller->GetScrollableArea();
  const cc::TargetSnapAreaElementIds expected_ids(
      cc::ElementId(), CompositorElementIdFromDOMNodeId(
                           GetElementById("target")->GetDomNodeId()));
  ASSERT_TRUE(scrollable_area->GetSnapContainerData());
  ASSERT_EQ(
      expected_ids,
      scrollable_area->GetSnapContainerData()->GetTargetSnapAreaElementIds());
  ASSERT_EQ(ScrollOffset(), scrollable_area->GetScrollOffset());
  ASSERT_FALSE(scroller->NeedsPaintPropertyUpdate());

  // An x-only query must retain the current y target.
  const auto strategy = cc::SnapSelectionStrategy::CreateForEndPosition(
      gfx::PointF(20, 0), true, false);
  const auto snap = scrollable_area->GetSnapPosition(*strategy);
  ASSERT_TRUE(snap);
  EXPECT_EQ(cc::SnapPositionData::Type::kNone, snap->type);
  EXPECT_EQ(expected_ids, snap->target_element_ids);
  EXPECT_EQ(
      expected_ids,
      scrollable_area->GetSnapContainerData()->GetTargetSnapAreaElementIds());
  EXPECT_EQ(ScrollOffset(), scrollable_area->GetScrollOffset());
  EXPECT_FALSE(scroller->NeedsPaintPropertyUpdate());

  EXPECT_FALSE(scrollable_area->GetSnapPositionAndSetTarget(*strategy));
  EXPECT_EQ(
      expected_ids,
      scrollable_area->GetSnapContainerData()->GetTargetSnapAreaElementIds());
  EXPECT_EQ(ScrollOffset(), scrollable_area->GetScrollOffset());
  EXPECT_FALSE(scroller->NeedsPaintPropertyUpdate());
}

TEST_P(PaintLayerScrollableAreaTest,
       SnapEventTargetRequiresSameDocumentElement) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #scroller {
        overflow: auto;
        width: 100px;
        height: 100px;
        scroll-snap-type: y mandatory;
      }
      #target {
        height: 50px;
        scroll-snap-align: start;
      }
      #spacer {
        height: 200px;
      }
    </style>
    <div id="scroller">
      <div id="target"></div>
      <div id="spacer"></div>
    </div>
  )HTML");
  auto* area = GetLayoutBoxByElementId("scroller")->GetScrollableArea();
  Element* target = GetElementById("target");
  ASSERT_TRUE(area && target);
  ASSERT_TRUE(area->GetSnapContainerData());
  const cc::ElementId target_id =
      CompositorElementIdFromDOMNodeId(target->GetDomNodeId());
  EXPECT_EQ(target_id,
            area->GetSnapContainerData()->GetTargetSnapAreaElementIds().y);
  EXPECT_EQ(target, GetSnapEventTargetAlongAxis(
                        *area, event_type_names::kScrollsnapchange,
                        cc::SnapAxis::kBlock));

  DummyPageHolder other_page;
  Document& other_doc = other_page.GetDocument();
  other_doc.adoptNode(target, ASSERT_NO_EXCEPTION);
  other_doc.body()->AppendChild(target);
  EXPECT_TRUE(target->isConnected());
  EXPECT_EQ(&other_doc, &target->GetDocument());
  EXPECT_EQ(target_id,
            area->GetSnapContainerData()->GetTargetSnapAreaElementIds().y);
  EXPECT_EQ(nullptr, GetSnapEventTargetAlongAxis(
                         *area, event_type_names::kScrollsnapchange,
                         cc::SnapAxis::kBlock));
}

TEST_P(PaintLayerScrollableAreaTest,
       SnapEventTargetRetargetsClosedShadowElement) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #scroller {
        overflow: auto;
        width: 100px;
        height: 100px;
        scroll-snap-type: y mandatory;
      }
      #spacer {
        height: 300px;
      }
    </style>
    <div id="scroller">
      <div id="shadow-host"></div>
      <div id="spacer"></div>
    </div>
  )HTML");

  Element* shadow_host = GetElementById("shadow-host");
  ShadowRoot& closed_root =
      shadow_host->AttachShadowRootForTesting(ShadowRootMode::kClosed);
  closed_root.SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #inner {
        height: 50px;
        scroll-snap-align: start;
      }
    </style>
    <div id="inner"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* area = GetLayoutBoxByElementId("scroller")->GetScrollableArea();
  Element* inner = closed_root.getElementById(AtomicString("inner"));
  ASSERT_TRUE(area && inner);
  ASSERT_TRUE(area->GetSnapContainerData());
  EXPECT_EQ(CompositorElementIdFromDOMNodeId(inner->GetDomNodeId()),
            area->GetSnapContainerData()->GetTargetSnapAreaElementIds().y);
  EXPECT_EQ(shadow_host, GetSnapEventTargetAlongAxis(
                             *area, event_type_names::kScrollsnapchange,
                             cc::SnapAxis::kBlock));
}

TEST_P(PaintLayerScrollableAreaTest,
       SnapEventTargetDoesNotRetargetSlottedLightDomElement) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #slotted {
        height: 50px;
        scroll-snap-align: start;
      }
    </style>
    <div id="slot-host">
      <div id="slotted"></div>
    </div>
  )HTML");

  Element* slot_host = GetElementById("slot-host");
  ShadowRoot& slot_root =
      slot_host->AttachShadowRootForTesting(ShadowRootMode::kClosed);
  slot_root.SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #shadow-scroller {
        overflow: auto;
        width: 100px;
        height: 100px;
        scroll-snap-type: y mandatory;
      }
      #spacer {
        height: 300px;
      }
    </style>
    <div id="shadow-scroller">
      <slot></slot>
      <div id="spacer"></div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* shadow_area = slot_root.getElementById(AtomicString("shadow-scroller"))
                          ->GetLayoutBox()
                          ->GetScrollableArea();
  Element* slotted = GetElementById("slotted");
  ASSERT_TRUE(shadow_area && slotted);
  ASSERT_TRUE(shadow_area->GetSnapContainerData());
  EXPECT_EQ(
      CompositorElementIdFromDOMNodeId(slotted->GetDomNodeId()),
      shadow_area->GetSnapContainerData()->GetTargetSnapAreaElementIds().y);
  EXPECT_EQ(slotted, GetSnapEventTargetAlongAxis(
                         *shadow_area, event_type_names::kScrollsnapchange,
                         cc::SnapAxis::kBlock));
}

TEST_P(PaintLayerScrollableAreaTest, RtlScrollOriginSnapping) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #container {
        direction: rtl;
        display: flex;
      }
      #scroller {
        width: 100%;
        height: 100px;
        overflow: hidden;
      }
      #scroller-content {
        width: 200%;
        height: 200px;
      }
    </style>
    <div id="container">
      <div id="first-child" style="flex:1; display:none"></div>
      <div style="flex:2.2">
        <div id="scroller">
          <div id ="scroller-content"></div>
        </div>
      </div>
    </div>
  )HTML");

  // Test that scroll origin is snapped such that maximum scroll offset is
  // always zero for an rtl block.

  GetFrame().View()->Resize(795, 600);
  UpdateAllLifecyclePhasesForTest();
  LayoutBox* scroller = GetLayoutBoxByElementId("scroller");
  PaintLayerScrollableArea* scrollable_area = scroller->GetScrollableArea();
  EXPECT_EQ(scrollable_area->MaximumScrollOffsetInt(), gfx::Vector2d(0, 100));

  Element* first_child = GetElementById("first-child");
  first_child->RemoveInlineStyleProperty(CSSPropertyID::kDisplay);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(scrollable_area->MaximumScrollOffsetInt(), gfx::Vector2d(0, 100));
}

TEST_P(PaintLayerScrollableAreaTest, ShowCustomResizerInTextarea) {
  GetPage().GetSettings().SetTextAreasAreResizable(true);
  SetBodyInnerHTML(R"HTML(
    <!doctype HTML>
    <style>
      textarea {
        width: 200px;
        height: 100px;
      }
      ::-webkit-resizer {
        background-color: red;
      }
    </style>
    <textarea id="target"></textarea>
  )HTML");

  const auto* paint_layer = GetPaintLayerByElementId("target");
  ASSERT_TRUE(paint_layer);

  EXPECT_NE(paint_layer->GetScrollableArea()->Resizer(), nullptr);
}

TEST_P(PaintLayerScrollableAreaTest,
       ApplyPendingHistoryRestoreScrollOffsetTwice) {
  GetPage().GetSettings().SetTextAreasAreResizable(true);
  SetBodyInnerHTML(R"HTML(
    <!doctype HTML>
    <div id="target" style="overflow: scroll; width: 50px; height: 50px">
      <div style="width: 50px; height: 500px">
      </div>
    </div>
  )HTML");

  const auto* paint_layer = GetPaintLayerByElementId("target");
  auto* scrollable_area = paint_layer->GetScrollableArea();

  HistoryItem::ViewState view_state;
  view_state.scroll_offset_ = ScrollOffset(0, 100);
  scrollable_area->SetPendingHistoryRestoreScrollOffset(
      view_state, true, mojom::blink::ScrollBehavior::kAuto);
  scrollable_area->ApplyPendingHistoryRestoreScrollOffset();
  EXPECT_EQ(ScrollOffset(0, 100), scrollable_area->GetScrollOffset());

  scrollable_area->SetScrollOffset(ScrollOffset(0, 50),
                                   mojom::blink::ScrollType::kUser,
                                   cc::ScrollSourceType::kNone);

  // The second call to ApplyPendingHistoryRestoreScrollOffset should
  // do nothing, since the history was already restored.
  scrollable_area->ApplyPendingHistoryRestoreScrollOffset();
  EXPECT_EQ(ScrollOffset(0, 50), scrollable_area->GetScrollOffset());
}

// Test that a trivial 3D transform results in composited scrolling.
TEST_P(PaintLayerScrollableAreaTest, CompositeWithTrivial3D) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #scroller {
        width: 100px;
        height: 100px;
        overflow: scroll;
        transform: translateZ(0);
      }
      #scrolled {
        width: 200px;
        height: 200px;
      }
    </style>
    <div id="scroller">
      <div id="scrolled"></div>
    </div>
  )HTML");

  EXPECT_TRUE(UsesCompositedScrolling(GetLayoutBoxByElementId("scroller")));
}

TEST_P(PaintLayerScrollableAreaTest, OverscrollContainerRtlScrollProperties) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #target {
        direction: rtl;
        width: 100px;
        height: 100px;
      }
      #child {
        width: 300px;
        height: 100px;
      }
    </style>
    <div id="target" overscrollcontainer>
      <div id="child"></div>
    </div>
  )HTML");

  auto* target_box = GetLayoutBoxByElementId("target");
  ASSERT_TRUE(target_box);
  EXPECT_FALSE(target_box->IsScrollContainer());
  EXPECT_TRUE(target_box->IsOverscrollContainer());

  auto* scrollable_area = target_box->GetScrollableArea();
  ASSERT_TRUE(scrollable_area);

  EXPECT_EQ(200, scrollable_area->ScrollOrigin().x());
  EXPECT_EQ(0, scrollable_area->MinimumScrollOffsetInt().x());
  EXPECT_EQ(0, scrollable_area->MaximumScrollOffsetInt().x());
}

class PaintLayerScrollableAreaTestLowEndPlatform
    : public TestingPlatformSupport {
 public:
  bool IsLowEndDevice() override { return true; }
};

// Test that a trivial 3D transform results in composited scrolling even on
// low-end devices that may not composite trivial 3D transforms.
TEST_P(PaintLayerScrollableAreaTest, LowEndCompositeWithTrivial3D) {
  ScopedTestingPlatformSupport<PaintLayerScrollableAreaTestLowEndPlatform>
      platform;
  SetBodyInnerHTML(R"HTML(
    <style>
      #scroller {
        width: 100px;
        height: 100px;
        overflow: scroll;
        transform: translateZ(0);
      }
      #scrolled {
        width: 200px;
        height: 200px;
      }
    </style>
    <div id="scroller">
      <div id="scrolled"></div>
    </div>
  )HTML");

  EXPECT_TRUE(UsesCompositedScrolling(GetLayoutBoxByElementId("scroller")));
}

TEST_P(PaintLayerScrollableAreaTest,
       RootScrollbarShouldUseParentOfOverscrollNodeAsTransformNode) {
  SetPreferCompositingToLCDText(true);
  SetBodyInnerHTML(R"HTML(
    <style>
    ::-webkit-scrollbar {
      width: 12px;
      background: darkblue;
    }
    ::-webkit-scrollbar-thumb {
      background: white;
    }
    #scroller {
      height: 100px;
      overflow-y: scroll;
    }
    .big {
      height: 1000px;
    }
    </style>

    <div class='big'></div>
    <div id='scroller'>
      <div class='big'></div>
    </div>
  )HTML");

  {
    const auto* root_scrollable = GetDocument().View()->LayoutViewport();
    const auto& visual_viewport = GetPage().GetVisualViewport();

    const auto& paint_chunks = ContentPaintChunks();
    bool found_root_scrollbar = false;
    const auto* parent_transform =
        visual_viewport.GetOverscrollElasticityTransformNode()
            ? visual_viewport.GetOverscrollElasticityTransformNode()->Parent()
            : visual_viewport.GetPageScaleNode()->Parent();
    for (const auto& chunk : paint_chunks) {
      if (chunk.id == PaintChunk::Id(root_scrollable->VerticalScrollbar()->Id(),
                                     DisplayItem::kScrollbarHitTest)) {
        EXPECT_EQ(parent_transform, &chunk.properties.Transform());
        found_root_scrollbar = true;
      }
    }
    EXPECT_TRUE(found_root_scrollbar);
  }

  // Non root scrollbar should use scroller's transform node.
  {
    PaintLayer* scroller_layer = GetPaintLayerByElementId("scroller");
    PaintLayerScrollableArea* scrollable_area =
        scroller_layer->GetScrollableArea();
    ASSERT_TRUE(scrollable_area);

    auto paint_properties = scroller_layer->GetLayoutObject()
                                .FirstFragment()
                                .LocalBorderBoxProperties();

    const auto& paint_chunks = ContentPaintChunks();
    bool found_subscroller_scrollbar = false;
    for (const auto& chunk : paint_chunks) {
      if (chunk.id == PaintChunk::Id(scrollable_area->VerticalScrollbar()->Id(),
                                     DisplayItem::kScrollbarHitTest)) {
        EXPECT_EQ(&chunk.properties.Transform(), &paint_properties.Transform());

        found_subscroller_scrollbar = true;
      }
    }
    EXPECT_TRUE(found_subscroller_scrollbar);
  }
}

TEST_P(PaintLayerScrollableAreaTest,
       ShowRootScrollbarsForVisualViewportIfOverlay) {
  ScopedMockOverlayScrollbars scoped_mock_overlay_scrollbars;

  SetBodyInnerHTML(R"HTML(
    <div>foo</div>
  )HTML");

  const auto* root_scrollable = GetDocument().View()->LayoutViewport();
  EXPECT_FALSE(root_scrollable->HasScrollbar());

  // Simulate pinch-zoom.
  GetPage().GetVisualViewport().SetScale(2);

  // Overlay scrollbars are shown because the visual viewport is scrollable
  // after pinch-zooming.
  EXPECT_TRUE(root_scrollable->HasScrollbar());
}

TEST_P(PaintLayerScrollableAreaTest,
       DoNotShowRootScrollbarsForVisualViewportIfNotOverlay) {
  USE_NON_OVERLAY_SCROLLBARS_OR_QUIT();

  SetBodyInnerHTML(R"HTML(
    <div>foo</div>
  )HTML");

  const auto* root_scrollable = GetDocument().View()->LayoutViewport();
  EXPECT_FALSE(root_scrollable->HasScrollbar());

  // Simulate pinch-zoom.
  GetPage().GetVisualViewport().SetScale(2);

  // Scrollbars are not shown even though the visual viewport is scrolalble
  // because showing scrollbars would cause layout changes.
  EXPECT_FALSE(root_scrollable->HasScrollbar());
}

TEST_P(PaintLayerScrollableAreaTest,
       ResizeSmallerToBeScrollableWithResizerAndStackedChild) {
  USE_NON_OVERLAY_SCROLLBARS_OR_QUIT();

  SetBodyInnerHTML(R"HTML(
    <div id="scroller"
         style="overflow: auto; width: 150px; height: 100px; resize: both">
      <div style="width: 149px; height: 98px; position: relative"></div>
    </div>
  )HTML");

  auto* scroller = GetElementById("scroller");
  auto* scrollable_area = scroller->GetLayoutBox()->GetScrollableArea();
  ASSERT_TRUE(scrollable_area);
  EXPECT_FALSE(scrollable_area->HasScrollbar());
  // The resizer needs to be painted above the stacked child.
  EXPECT_TRUE(scrollable_area->HasOverlayOverflowControls());
  EXPECT_TRUE(
      scroller->GetLayoutBox()->Layer()->NeedsReorderOverlayOverflowControls());

  // Shrink the scroller, and it becomes scrollable.
  scroller->SetInlineStyleProperty(CSSPropertyID::kWidth, "140px");
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(scrollable_area->HasScrollbar());
  ASSERT_FALSE(scrollable_area->HorizontalScrollbar()->IsOverlayScrollbar());
  // Because there is non-overlay scrollbar, the resizer on longer overlaps
  // with the contents, so no need to overlay.
  EXPECT_FALSE(scrollable_area->HasOverlayOverflowControls());
  EXPECT_FALSE(
      scroller->GetLayoutBox()->Layer()->NeedsReorderOverlayOverflowControls());
}

TEST_P(PaintLayerScrollableAreaTest, RemoveAddResizerWithoutScrollbars) {
  SetBodyInnerHTML(R"HTML(
    <div id="target"
         style="width: 100px; height: 100px; resize: both; overflow: hidden">
      <div style="position: relative; height: 50px"></div>
    </div>
  )HTML");

  auto* target = GetElementById("target");
  auto* scrollable_area = target->GetLayoutBox()->GetScrollableArea();
  ASSERT_TRUE(scrollable_area);
  EXPECT_FALSE(scrollable_area->HasScrollbar());
  EXPECT_TRUE(scrollable_area->HasOverlayOverflowControls());
  EXPECT_TRUE(scrollable_area->Layer()->NeedsReorderOverlayOverflowControls());

  target->RemoveInlineStyleProperty(CSSPropertyID::kResize);
  UpdateAllLifecyclePhasesForTest();
  ASSERT_EQ(scrollable_area, target->GetLayoutBox()->GetScrollableArea());
  ASSERT_FALSE(scrollable_area->HasScrollbar());
  EXPECT_FALSE(scrollable_area->HasOverlayOverflowControls());
  EXPECT_FALSE(scrollable_area->Layer()->NeedsReorderOverlayOverflowControls());

  target->SetInlineStyleProperty(CSSPropertyID::kResize, "both");
  UpdateAllLifecyclePhasesForTest();
  ASSERT_EQ(scrollable_area, target->GetLayoutBox()->GetScrollableArea());
  ASSERT_FALSE(scrollable_area->HasScrollbar());
  EXPECT_TRUE(scrollable_area->HasOverlayOverflowControls());
  EXPECT_TRUE(scrollable_area->Layer()->NeedsReorderOverlayOverflowControls());
}

TEST_P(PaintLayerScrollableAreaTest, UsedColorSchemeRootScrollbarsDark) {
  USE_NON_OVERLAY_SCROLLBARS_OR_QUIT();

  SetHtmlInnerHTML(R"HTML(
    <style>
      body { height: 1000px; }
      .container { overflow-y: scroll; width: 100px; height: 100px; }
      .scrollable { height: 400px; }
      #dark { color-scheme: light dark; }
    </style>

    <div id="dark" class="container">
      <div class="scrollable"></div>
    </div>
    <div id="normal" class="container">
      <div class="scrollable"></div>
    </div>
  )HTML");

  AssertDefaultPreferredColorSchemes();

  const auto* root_scrollable_area = GetLayoutView().GetScrollableArea();
  ASSERT_TRUE(root_scrollable_area);
  const auto* non_root_scrollable_area_dark =
      GetPaintLayerByElementId("dark")->GetScrollableArea();
  ASSERT_TRUE(non_root_scrollable_area_dark);
  const auto* non_root_scrollable_area_normal =
      GetPaintLayerByElementId("normal")->GetScrollableArea();
  ASSERT_TRUE(non_root_scrollable_area_normal);

  EXPECT_EQ(root_scrollable_area->UsedColorSchemeScrollbars(),
            mojom::blink::ColorScheme::kLight);
  EXPECT_EQ(non_root_scrollable_area_dark->UsedColorSchemeScrollbars(),
            mojom::blink::ColorScheme::kLight);
  EXPECT_EQ(non_root_scrollable_area_normal->UsedColorSchemeScrollbars(),
            mojom::blink::ColorScheme::kLight);

  // Change color scheme to dark.
  ColorSchemeHelper color_scheme_helper(GetDocument());
  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kDark);
  UpdateAllLifecyclePhasesForTest();

  // Root scrollable area hasn't changed its value because the browser color
  // scheme is light.
  EXPECT_EQ(root_scrollable_area->UsedColorSchemeScrollbars(),
            mojom::blink::ColorScheme::kLight);
  EXPECT_EQ(non_root_scrollable_area_dark->UsedColorSchemeScrollbars(),
            mojom::blink::ColorScheme::kDark);
  EXPECT_EQ(non_root_scrollable_area_normal->UsedColorSchemeScrollbars(),
            mojom::blink::ColorScheme::kLight);

  // Change browser preferred color scheme to dark.
  color_scheme_helper.SetPreferredRootScrollbarColorScheme(
      mojom::blink::PreferredColorScheme::kDark);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(root_scrollable_area->UsedColorSchemeScrollbars(),
            mojom::blink::ColorScheme::kDark);
  EXPECT_EQ(non_root_scrollable_area_dark->UsedColorSchemeScrollbars(),
            mojom::blink::ColorScheme::kDark);
  EXPECT_EQ(non_root_scrollable_area_normal->UsedColorSchemeScrollbars(),
            mojom::blink::ColorScheme::kLight);
}

TEST_P(PaintLayerScrollableAreaTest,
       UsedColorSchemeRootScrollbarsMetaLightDark) {
  USE_NON_OVERLAY_SCROLLBARS_OR_QUIT();

  SetHtmlInnerHTML(R"HTML(
    <meta name="color-scheme" content="light dark">
    <style>
      html { height: 1000px; }
    </style>
  )HTML");

  AssertDefaultPreferredColorSchemes();

  const auto* root_scrollable_area = GetLayoutView().GetScrollableArea();
  ASSERT_TRUE(root_scrollable_area);

  EXPECT_EQ(root_scrollable_area->UsedColorSchemeScrollbars(),
            mojom::blink::ColorScheme::kLight);

  ColorSchemeHelper color_scheme_helper(GetDocument());
  SetPreferredColorSchemesToDark(color_scheme_helper);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(root_scrollable_area->UsedColorSchemeScrollbars(),
            mojom::blink::ColorScheme::kDark);
}

TEST_P(PaintLayerScrollableAreaTest, UsedColorSchemeRootScrollbarsHtmlLight) {
  USE_NON_OVERLAY_SCROLLBARS_OR_QUIT();

  SetHtmlInnerHTML(R"HTML(
    <meta name="color-scheme" content="dark">
    <style>
      html { height: 1000px; color-scheme: light; }
    </style>
  )HTML");

  AssertDefaultPreferredColorSchemes();

  const auto* root_scrollable_area = GetLayoutView().GetScrollableArea();
  ASSERT_TRUE(root_scrollable_area);

  EXPECT_EQ(root_scrollable_area->UsedColorSchemeScrollbars(),
            mojom::blink::ColorScheme::kLight);

  ColorSchemeHelper color_scheme_helper(GetDocument());
  SetPreferredColorSchemesToDark(color_scheme_helper);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(root_scrollable_area->UsedColorSchemeScrollbars(),
            mojom::blink::ColorScheme::kLight);
}

TEST_P(PaintLayerScrollableAreaTest, UsedColorSchemeRootScrollbarsBodyLight) {
  USE_NON_OVERLAY_SCROLLBARS_OR_QUIT();

  SetHtmlInnerHTML(R"HTML(
    <meta name="color-scheme" content="dark">
    <style>
      body { height: 1000px; color-scheme: light; }
    </style>
  )HTML");

  AssertDefaultPreferredColorSchemes();

  const auto* root_scrollable_area = GetLayoutView().GetScrollableArea();
  ASSERT_TRUE(root_scrollable_area);

  EXPECT_EQ(root_scrollable_area->UsedColorSchemeScrollbars(),
            mojom::blink::ColorScheme::kDark);
}

TEST_P(PaintLayerScrollableAreaTest,
       UsedColorSchemeRootScrollbarsInvalidateOnPreferredColorSchemeChange) {
  USE_NON_OVERLAY_SCROLLBARS_OR_QUIT();

  SetHtmlInnerHTML(R"HTML(
    <style>
      html { height: 1000px; width: 1000px; }
      .container { overflow: scroll; width: 100px; height: 100px; }
      .scrollable { height: 400px; width: 400px; }
    </style>
    <div id="normal" class="container">
      <div class="scrollable"></div>
    </div>
  )HTML");

  AssertDefaultPreferredColorSchemes();

  const auto* non_root_scroller = GetLayoutBoxByElementId("normal");
  ASSERT_TRUE(non_root_scroller);

  // Change preferred color scheme to dark.
  ColorSchemeHelper color_scheme_helper(GetDocument());
  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kDark);

  // Root scrollbars should be set for invalidation after the preferred color
  // scheme change.
  EXPECT_TRUE(GetLayoutView().ShouldDoFullPaintInvalidation());

  // Non root scrollbars should not change.
  EXPECT_FALSE(non_root_scroller->ShouldDoFullPaintInvalidation());
}

TEST_P(PaintLayerScrollableAreaTest,
       UsedColorSchemeRootScrollbarsInvalidateOnNormalToLightChange) {
  USE_NON_OVERLAY_SCROLLBARS_OR_QUIT();

  SetHtmlInnerHTML(R"HTML(
    <style>
      html { height: 1000px; width: 1000px; }
      .container { overflow: scroll; width: 100px; height: 100px; }
      .scrollable { height: 400px; width: 400px; }
    </style>
    <div id="normal" class="container">
      <div class="scrollable"></div>
    </div>
  )HTML");

  AssertDefaultPreferredColorSchemes();

  const auto* root_scrollable_area = GetLayoutView().GetScrollableArea();
  ASSERT_TRUE(root_scrollable_area);
  const auto* non_root_scrollable_area =
      GetPaintLayerByElementId("normal")->GetScrollableArea();
  ASSERT_TRUE(non_root_scrollable_area);

  ColorSchemeHelper color_scheme_helper(GetDocument());
  SetPreferredColorSchemesToDark(color_scheme_helper);
  UpdateAllLifecyclePhasesForTest();

  // Set root element's color scheme to light.
  GetDocument().documentElement()->SetInlineStyleProperty(
      CSSPropertyID::kColorScheme, AtomicString("light"));

  // Update lifecycle up until the pre-paint before the scrollbars paint is
  // invalidated.
  GetDocument().View()->UpdateLifecycleToCompositingInputsClean(
      DocumentUpdateReason::kTest);

  // Root scrollbars should be set for invalidation after the color scheme
  // change.
  ExpectEqAllScrollControlsNeedPaintInvalidation(root_scrollable_area, true);

  // Non root scrollbars should not change.
  ExpectEqAllScrollControlsNeedPaintInvalidation(non_root_scrollable_area,
                                                 false);

  EXPECT_EQ(root_scrollable_area->UsedColorSchemeScrollbars(),
            mojom::blink::ColorScheme::kLight);
}

TEST_P(PaintLayerScrollableAreaTest,
       UsedColorSchemeRootScrollbarsInvalidateOnLightToNormalChange) {
  USE_NON_OVERLAY_SCROLLBARS_OR_QUIT();

  SetHtmlInnerHTML(R"HTML(
    <style>
      html { height: 1000px; width: 1000px; color-scheme: light; }
      .container { overflow: scroll; width: 100px; height: 100px; }
      .scrollable { height: 400px; width: 400px; }
    </style>
    <div id="normal" class="container">
      <div class="scrollable"></div>
    </div>
  )HTML");

  AssertDefaultPreferredColorSchemes();

  const auto* root_scrollable_area = GetLayoutView().GetScrollableArea();
  ASSERT_TRUE(root_scrollable_area);
  const auto* non_root_scrollable_area =
      GetPaintLayerByElementId("normal")->GetScrollableArea();
  ASSERT_TRUE(non_root_scrollable_area);

  ColorSchemeHelper color_scheme_helper(GetDocument());
  SetPreferredColorSchemesToDark(color_scheme_helper);
  UpdateAllLifecyclePhasesForTest();

  // Set root element's color scheme to normal.
  GetDocument().documentElement()->SetInlineStyleProperty(
      CSSPropertyID::kColorScheme, AtomicString("normal"));

  // Update lifecycle up until the pre-paint before the scrollbars paint is
  // invalidated.
  GetDocument().View()->UpdateLifecycleToCompositingInputsClean(
      DocumentUpdateReason::kTest);

  // Root scrollbars should be set for invalidation after the color scheme
  // change.
  ExpectEqAllScrollControlsNeedPaintInvalidation(root_scrollable_area, true);

  // Non root scrollbars should not change.
  ExpectEqAllScrollControlsNeedPaintInvalidation(non_root_scrollable_area,
                                                 false);

  EXPECT_EQ(root_scrollable_area->UsedColorSchemeScrollbars(),
            mojom::blink::ColorScheme::kDark);
}

TEST_P(PaintLayerScrollableAreaTest,
       UsedColorSchemeRootScrollbarsUseCounterUpdated) {
  USE_NON_OVERLAY_SCROLLBARS_OR_QUIT();

  SetHtmlInnerHTML(R"HTML(
    <style>
      :root { height: 1000px; }
    </style>
  )HTML");

  AssertDefaultPreferredColorSchemes();

  const auto* root_scrollable_area = GetLayoutView().GetScrollableArea();
  ASSERT_TRUE(root_scrollable_area);

  ColorSchemeHelper color_scheme_helper(GetDocument());
  SetPreferredColorSchemesToDark(color_scheme_helper);
  UpdateAllLifecyclePhasesForTest();

  root_scrollable_area->UsedColorSchemeScrollbars();
  EXPECT_TRUE(GetDocument().IsUseCounted(
      WebFeature::kUsedColorSchemeRootScrollbarsDark));
}

// TODO(crbug.com/1020913): Actually this tests a situation that should not
// exist but it does exist due to different or incorrect rounding methods for
// scroll geometries. This test can be converted to test the correct behavior
// when we fix the bug. For now it just ensures we won't crash.
TEST_P(PaintLayerScrollableAreaTest,
       NotScrollsOverflowWithScrollableScrollbar) {
  USE_NON_OVERLAY_SCROLLBARS_OR_QUIT();

  SetBodyInnerHTML(R"HTML(
    <div id="scroller"
         style="box-sizing: border-box; width: 54.6px; height: 99.9px;
                padding: 20.1px; overflow: scroll; direction: rtl;
                will-change: scroll-position">
      <div style="width: 0; height: 20px"></div>
    </div>
  )HTML");

  auto* scroller = GetLayoutBoxByElementId("scroller");
  auto* scrollable_area = scroller->GetScrollableArea();
  EXPECT_FALSE(scrollable_area->ScrollsOverflow());
  ASSERT_TRUE(scrollable_area->HorizontalScrollbar());
  EXPECT_TRUE(scrollable_area->HorizontalScrollbar()->Maximum());
}

// TODO(crbug.com/340578714): The expectations match the current actual outputs
// which may not be fully correct.
TEST_P(PaintLayerScrollableAreaTest,
       ScrollbarGutterBothEdgesWithHorizontalScrollbar) {
  USE_NON_OVERLAY_SCROLLBARS_OR_QUIT();
  SetBodyInnerHTML(R"HTML(
    <div id="scroll" style="width: 100px; height: 100px; overflow: auto;
                            border: 20px solid blue; padding: 10px;
                            scrollbar-gutter: stable both-edges">
      <div style="width: 300px"></div>
    </div>
  )HTML");

  auto* scroll = GetLayoutBoxByElementId("scroll")->GetScrollableArea();
  EXPECT_EQ(PhysicalRect(0, 0, 90, 105),
            scroll->LayoutContentRect(kExcludeScrollbars));
  EXPECT_EQ(PhysicalRect(0, 0, 120, 120),
            scroll->LayoutContentRect(kIncludeScrollbars));
  EXPECT_EQ(gfx::Size(320, 105), scroll->ContentsSize());
  EXPECT_EQ(PhysicalRect(35, 20, 320, 105),
            scroll->GetLayoutBox()->ScrollableOverflowRect());
  EXPECT_EQ(PhysicalRect(20, 20, 120, 105),
            scroll->GetLayoutBox()->OverflowClipRect());
  EXPECT_EQ(gfx::Point(), scroll->ScrollOrigin());
}

// TODO(crbug.com/340578714): The expectations match the current actual outputs
// which may not be fully correct.
TEST_P(PaintLayerScrollableAreaTest,
       ScrollbarGutterBothEdgesWithVerticalScrollbars) {
  USE_NON_OVERLAY_SCROLLBARS_OR_QUIT();
  SetBodyInnerHTML(R"HTML(
    <div id="scroll" style="width: 100px; height: 100px; overflow: auto;
                            border: 20px solid blue; padding: 10px;
                            scrollbar-gutter: stable both-edges">
      <div style="height: 300px"></div>
    </div>
  )HTML");

  auto* scroll = GetLayoutBoxByElementId("scroll")->GetScrollableArea();
  EXPECT_EQ(PhysicalRect(0, 0, 90, 120),
            scroll->LayoutContentRect(kExcludeScrollbars));
  EXPECT_EQ(PhysicalRect(0, 0, 120, 120),
            scroll->LayoutContentRect(kIncludeScrollbars));
  EXPECT_EQ(gfx::Size(90, 320), scroll->ContentsSize());
  EXPECT_EQ(PhysicalRect(35, 20, 90, 320),
            scroll->GetLayoutBox()->ScrollableOverflowRect());
  EXPECT_EQ(PhysicalRect(20, 20, 105, 120),
            scroll->GetLayoutBox()->OverflowClipRect());
  EXPECT_EQ(gfx::Point(), scroll->ScrollOrigin());
}

// TODO(crbug.com/340578714): The expectations match the current actual outputs
// which may not be fully correct.
TEST_P(PaintLayerScrollableAreaTest,
       ScrollbarGutterBothEdgesWithBothScrollbars) {
  USE_NON_OVERLAY_SCROLLBARS_OR_QUIT();
  SetBodyInnerHTML(R"HTML(
    <div id="scroll" style="width: 100px; height: 100px; overflow: auto;
                            border: 20px solid blue; padding: 10px;
                            scrollbar-gutter: stable both-edges">
      <div style="width: 300px; height: 300px"></div>
    </div>
  )HTML");

  auto* scroll = GetLayoutBoxByElementId("scroll")->GetScrollableArea();
  EXPECT_EQ(PhysicalRect(0, 0, 90, 105),
            scroll->LayoutContentRect(kExcludeScrollbars));
  EXPECT_EQ(PhysicalRect(0, 0, 120, 120),
            scroll->LayoutContentRect(kIncludeScrollbars));
  EXPECT_EQ(gfx::Size(320, 320), scroll->ContentsSize());
  EXPECT_EQ(PhysicalRect(35, 20, 320, 320),
            scroll->GetLayoutBox()->ScrollableOverflowRect());
  EXPECT_EQ(PhysicalRect(20, 20, 105, 105),
            scroll->GetLayoutBox()->OverflowClipRect());
  EXPECT_EQ(gfx::Point(), scroll->ScrollOrigin());
}

// TODO(crbug.com/340578714): The expectations match the current actual outputs
// which may not be fully correct.
TEST_P(PaintLayerScrollableAreaTest,
       ScrollbarGutterBothEdgesOverflowIntoGutter) {
  USE_NON_OVERLAY_SCROLLBARS_OR_QUIT();
  SetBodyInnerHTML(R"HTML(
    <div id="scroll" style="width: 100px; height: 100px; overflow: auto;
                            border: 20px solid blue; padding: 10px;
                            scrollbar-gutter: stable both-edges">
      <div style="position: relative; left: -15px; width: 100px"></div>
    </div>
  )HTML");

  auto* scroll = GetLayoutBoxByElementId("scroll")->GetScrollableArea();
  EXPECT_EQ(PhysicalRect(0, 0, 90, 120),
            scroll->LayoutContentRect(kExcludeScrollbars));
  EXPECT_EQ(PhysicalRect(0, 0, 120, 120),
            scroll->LayoutContentRect(kIncludeScrollbars));
  EXPECT_EQ(gfx::Size(120, 120), scroll->ContentsSize());
  EXPECT_EQ(PhysicalRect(35, 20, 120, 120),
            scroll->GetLayoutBox()->ScrollableOverflowRect());
  EXPECT_EQ(PhysicalRect(20, 20, 120, 120),
            scroll->GetLayoutBox()->OverflowClipRect());
  EXPECT_EQ(gfx::Point(), scroll->ScrollOrigin());
}

// TODO(crbug.com/340578714): The expectations match the current actual outputs
// which may not be fully correct.
TEST_P(PaintLayerScrollableAreaTest,
       ScrollbarGutterBothEdgesRtlWithHorizontalScrollbar) {
  USE_NON_OVERLAY_SCROLLBARS_OR_QUIT();
  SetBodyInnerHTML(R"HTML(
    <div id="scroll" style="width: 100px; height: 100px; overflow: auto;
                            border: 20px solid blue; padding: 10px;
                            scrollbar-gutter: stable both-edges;
                            direction: rtl">
      <div style="width: 300px"></div>
    </div>
  )HTML");

  auto* scroll = GetLayoutBoxByElementId("scroll")->GetScrollableArea();
  EXPECT_EQ(PhysicalRect(200, 0, 90, 105),
            scroll->LayoutContentRect(kExcludeScrollbars));
  EXPECT_EQ(PhysicalRect(200, 0, 120, 120),
            scroll->LayoutContentRect(kIncludeScrollbars));
  EXPECT_EQ(gfx::Size(320, 105), scroll->ContentsSize());
  EXPECT_EQ(PhysicalRect(-195, 20, 320, 105),
            scroll->GetLayoutBox()->ScrollableOverflowRect());
  EXPECT_EQ(PhysicalRect(20, 20, 120, 105),
            scroll->GetLayoutBox()->OverflowClipRect());
  EXPECT_EQ(gfx::Point(230, 0), scroll->ScrollOrigin());
}

// TODO(crbug.com/340578714): The expectations match the current actual outputs
// which may not be fully correct.
TEST_P(PaintLayerScrollableAreaTest,
       ScrollbarGutterBothEdgesRtlWithVerticalScrollbar) {
  USE_NON_OVERLAY_SCROLLBARS_OR_QUIT();
  SetBodyInnerHTML(R"HTML(
    <div id="scroll" style="width: 100px; height: 100px; overflow: auto;
                            border: 20px solid blue; padding: 10px;
                            scrollbar-gutter: stable both-edges;
                            direction: rtl">
      <div style="height: 300px"></div>
    </div>
  )HTML");

  auto* scroll = GetLayoutBoxByElementId("scroll")->GetScrollableArea();
  EXPECT_EQ(PhysicalRect(0, 0, 90, 120),
            scroll->LayoutContentRect(kExcludeScrollbars));
  EXPECT_EQ(PhysicalRect(0, 0, 120, 120),
            scroll->LayoutContentRect(kIncludeScrollbars));
  EXPECT_EQ(gfx::Size(90, 320), scroll->ContentsSize());
  EXPECT_EQ(PhysicalRect(35, 20, 90, 320),
            scroll->GetLayoutBox()->ScrollableOverflowRect());
  EXPECT_EQ(PhysicalRect(35, 20, 105, 120),
            scroll->GetLayoutBox()->OverflowClipRect());
  EXPECT_EQ(gfx::Point(0, 0), scroll->ScrollOrigin());
}

// TODO(crbug.com/340578714): The expectations match the current actual outputs
// which may not be fully correct.
TEST_P(PaintLayerScrollableAreaTest,
       ScrollbarGutterBothEdgesRtlWithBothScrollbars) {
  USE_NON_OVERLAY_SCROLLBARS_OR_QUIT();
  SetBodyInnerHTML(R"HTML(
    <div id="scroll" style="width: 100px; height: 100px; overflow: auto;
                            border: 20px solid blue; padding: 10px;
                            scrollbar-gutter: stable both-edges;
                            direction: rtl">
      <div style="width: 300px; height: 300px"></div>
    </div>
  )HTML");

  auto* scroll = GetLayoutBoxByElementId("scroll")->GetScrollableArea();
  EXPECT_EQ(PhysicalRect(215, 0, 90, 105),
            scroll->LayoutContentRect(kExcludeScrollbars));
  EXPECT_EQ(PhysicalRect(215, 0, 120, 120),
            scroll->LayoutContentRect(kIncludeScrollbars));
  EXPECT_EQ(gfx::Size(320, 320), scroll->ContentsSize());
  EXPECT_EQ(PhysicalRect(-195, 20, 320, 320),
            scroll->GetLayoutBox()->ScrollableOverflowRect());
  EXPECT_EQ(PhysicalRect(35, 20, 105, 105),
            scroll->GetLayoutBox()->OverflowClipRect());
  EXPECT_EQ(gfx::Point(230, 0), scroll->ScrollOrigin());
}

TEST_P(PaintLayerScrollableAreaTest,
       OverscrollBehaviorWithOverflowHiddenUseCounter) {
  SetBodyInnerHTML(R"HTML(
    <div id=scroller style="overflow: hidden; width: 300px; height: 300px; overscroll-behavior: contain;">
      <div id=content style="width: 200px; height: 200px;"></div>
    </div>
  )HTML");

  mojom::WebFeature feature =
      WebFeature::kOverscrollBehaviorOnNonScrollableScrollContainer;
  mojom::WebFeature feature_with_hidden =
      WebFeature::kOverscrollBehaviorWithOverflowHidden;
  EXPECT_TRUE(GetDocument().IsUseCounted(feature));
  EXPECT_TRUE(GetDocument().IsUseCounted(feature_with_hidden));

  GetDocument().ClearUseCounterForTesting(feature);
  GetDocument().ClearUseCounterForTesting(feature_with_hidden);
  EXPECT_FALSE(GetDocument().IsUseCounted(feature));
  EXPECT_FALSE(GetDocument().IsUseCounted(feature_with_hidden));

  auto* scroller = GetElementById("scroller");
  scroller->SetInlineStyleProperty(CSSPropertyID::kOverscrollBehavior,
                                   CSSValueID::kAuto);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(GetDocument().IsUseCounted(feature));
  EXPECT_FALSE(GetDocument().IsUseCounted(feature_with_hidden));

  scroller->SetInlineStyleProperty(CSSPropertyID::kOverscrollBehavior,
                                   CSSValueID::kContain);
  scroller->SetInlineStyleProperty(CSSPropertyID::kOverflowX,
                                   CSSValueID::kHidden);
  scroller->SetInlineStyleProperty(CSSPropertyID::kOverflowY,
                                   CSSValueID::kAuto);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(GetDocument().IsUseCounted(feature));
  EXPECT_FALSE(GetDocument().IsUseCounted(feature_with_hidden));
}

class PaintLayerScrollableAreaWithWebFrameTest : public ::testing::Test {
 public:
  void SetUp() override { web_view_helper_.Initialize(); }
  void TearDown() override { web_view_helper_.Reset(); }

  Document& GetDocument() {
    return *web_view_helper_.LocalMainFrame()->GetFrame()->GetDocument();
  }

 private:
  test::TaskEnvironment task_environment;
  frame_test_helpers::WebViewHelper web_view_helper_;
};

// This test needs a WebLocalFrame for accurate main thread scrolling reasons.
// Otherwise we'll force main-thread scrolling for reason kPopupNoThreadedInput
// because threaded scrolling is not possible without a WebLocalFrame.
TEST_F(PaintLayerScrollableAreaWithWebFrameTest,
       UpdateShouldAnimateScrollOnMainThread) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id="scroller"
         style="width: 100px; height: 100px; background: red; overflow: hidden">
      <div style="height: 2000px"></div>
    </div>
  )HTML");
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  auto* scroller = GetDocument().getElementById(AtomicString("scroller"));
  auto* box = scroller->GetLayoutBox();
  auto* scrollable_area = box->GetScrollableArea();
  ASSERT_TRUE(scrollable_area);
  EXPECT_TRUE(scrollable_area->ShouldScrollOnMainThread());
  EXPECT_FALSE(box->FirstFragment().PaintProperties()->Scroll());

  scroller->SetInlineStyleProperty(CSSPropertyID::kOverflow, CSSValueID::kAuto);
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(scrollable_area->ShouldScrollOnMainThread());
  EXPECT_TRUE(box->FirstFragment().PaintProperties()->Scroll());

  scroller->SetInlineStyleProperty(CSSPropertyID::kOverflow,
                                   CSSValueID::kHidden);
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(scrollable_area->ShouldScrollOnMainThread());
  EXPECT_FALSE(box->FirstFragment().PaintProperties()->Scroll());

  scroller->scrollToForTesting(0, 200);
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(scrollable_area->ShouldScrollOnMainThread());
  EXPECT_TRUE(box->FirstFragment().PaintProperties()->Scroll());
}

TEST_P(PaintLayerScrollableAreaTest, SingleAxisOverflowClipScrollbar) {
  USE_NON_OVERLAY_SCROLLBARS_OR_QUIT();
  ScopedSingleAxisScrollContainersForTest scoped_feature(true);

  SetBodyInnerHTML(R"HTML(
    <style>
      #scroller-y { overflow-y: scroll; overflow-x: clip; width: 100px; height: 100px; }
      #scroller-x { overflow-x: scroll; overflow-y: clip; width: 100px; height: 100px; }
      .content { height: 200px; width: 200px; }
    </style>
    <div id="scroller-y"><div class="content"></div></div>
    <div id="scroller-x"><div class="content"></div></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  auto* scroller_y =
      To<LayoutBoxModelObject>(GetLayoutObjectByElementId("scroller-y"))
          ->GetScrollableArea();
  EXPECT_FALSE(scroller_y->HasHorizontalScrollbar());
  EXPECT_TRUE(scroller_y->HasVerticalScrollbar());

  auto* scroller_x =
      To<LayoutBoxModelObject>(GetLayoutObjectByElementId("scroller-x"))
          ->GetScrollableArea();
  EXPECT_TRUE(scroller_x->HasHorizontalScrollbar());
  EXPECT_FALSE(scroller_x->HasVerticalScrollbar());
}

TEST_P(PaintLayerScrollableAreaTest, SingleAxisScrollableAxes) {
  ScopedSingleAxisScrollContainersForTest scoped_feature(true);
  SetBodyInnerHTML(R"HTML(
    <style>
      #scroll-both { overflow: scroll; width: 10px; height: 10px; }
      #hidden-both { overflow: hidden; width: 10px; height: 10px; }
      #clip-both { overflow: clip; width: 10px; height: 10px; }
      #mixed { overflow-x: scroll; overflow-y: clip; width: 10px; height: 10px; }
      #sticky { position: sticky; top: 0; }
    </style>
    <div id="scroll-both"></div>
    <div id="hidden-both"></div>
    <div id="clip-both"></div>
    <div id="mixed"></div>
    <div id="sticky"></div>
  )HTML");

  // --- Screen Layout ---

  auto* scroll_both =
      GetLayoutBoxByElementId("scroll-both")->GetScrollableArea();
  ASSERT_TRUE(scroll_both);
  EXPECT_EQ(kPhysicalAxesBoth, scroll_both->ScrollableAxes());

  // 'hidden' is scrollable programmatically.
  auto* hidden_both =
      GetLayoutBoxByElementId("hidden-both")->GetScrollableArea();
  ASSERT_TRUE(hidden_both);
  EXPECT_EQ(kPhysicalAxesBoth, hidden_both->ScrollableAxes());

  auto* clip_both = GetLayoutBoxByElementId("clip-both");
  // 'clip' is strictly not scrollable and does not generate a
  // PaintLayerScrollableArea.
  EXPECT_FALSE(clip_both->GetScrollableArea());

  auto* mixed = GetLayoutBoxByElementId("mixed")->GetScrollableArea();
  ASSERT_TRUE(mixed);
  EXPECT_EQ(kPhysicalAxesHorizontal, mixed->ScrollableAxes());

  // The viewport should scroll both axes and capture the sticky descendant.
  auto* layout_view = GetDocument().GetLayoutView();
  ASSERT_TRUE(layout_view->IsScrollContainer());

  auto* view_scrollable = layout_view->GetScrollableArea();
  ASSERT_TRUE(view_scrollable);
  EXPECT_EQ(kPhysicalAxesBoth, view_scrollable->ScrollableAxes());

  const auto* view_fragment = layout_view->GetPhysicalFragment(0);
  EXPECT_EQ(1u, view_fragment->StickyDescendants().size());

  // --- Print (Paginated) Layout ---

  // Start printing with a defined physical page size. This forces layout
  // to paginate and create `kPageBorderBox` fragments.
  GetDocument().GetFrame()->StartPrinting(WebPrintParams(gfx::SizeF(800, 600)));
  UpdateAllLifecyclePhasesForTest();

  // Re-fetch pointers as the layout tree may have been rebuilt during the print
  // transition.
  layout_view = GetDocument().GetLayoutView();

  // Ensure printing does not strip scrollable axes from the viewport.
  EXPECT_TRUE(layout_view->IsScrollContainer());
  auto* printed_view_scrollable = layout_view->GetScrollableArea();
  ASSERT_TRUE(printed_view_scrollable);
  EXPECT_EQ(kPhysicalAxesBoth, printed_view_scrollable->ScrollableAxes());

  // Nested subscrollers retain their axes during printing (crucial for
  // preserving offsets).
  auto* printed_mixed = GetLayoutBoxByElementId("mixed")->GetScrollableArea();
  ASSERT_TRUE(printed_mixed);
  EXPECT_EQ(kPhysicalAxesHorizontal, printed_mixed->ScrollableAxes());

  // The sticky descendant is trapped inside the
  // PhysicalFragment::kPageBorderBox boundary during paginated layout, so it
  // does not propagate up to the root.
  const auto* printed_view_fragment = layout_view->GetPhysicalFragment(0);
  EXPECT_EQ(0u, printed_view_fragment->StickyDescendants().size());

  // --- Teardown ---

  GetDocument().GetFrame()->EndPrinting();
  UpdateAllLifecyclePhasesForTest();
}

TEST_P(PaintLayerScrollableAreaTest,
       CanvasContentDrawableOverlayScrollbarShowHide) {
  ScopedCanvasDrawElementForTest forced_canvas_draw_element_feature(true);
  SetBodyInnerHTML(R"HTML(
    <canvas id="canvas" style="width: 200px; height: 200px" content=drawable>
      <div id="scroller" drawable style="width: 100px; height: 100px; overflow: scroll">
        <div style="width: 200px; height: 200px; background: white"></div>
      </div>
    </canvas>
  )HTML");

  auto* scroller = GetLayoutBoxByElementId("scroller")->GetScrollableArea();
  ASSERT_TRUE(scroller);
  ASSERT_TRUE(scroller->GetPageScrollbarTheme().UsesOverlayScrollbars());
  if (!scroller->GetPageScrollbarTheme().BlinkControlsOverlayVisibility()) {
    GTEST_SKIP();
  }
  scroller->SetScrollbarsHiddenForTesting(true);
  EXPECT_TRUE(scroller->ScrollbarsHiddenIfOverlay());
  scroller->SetScrollOffset(ScrollOffset(10, 10),
                            mojom::blink::ScrollType::kProgrammatic,
                            cc::ScrollSourceType::kNone);
  // A programmatic scroll should show the non-composited overlay scrollbars
  // in the canvas layout subtree.
  EXPECT_FALSE(scroller->ScrollbarsHiddenIfOverlay());
}

class ScopedFluentOverlayScrollbars {
  STACK_ALLOCATED();

 public:
  explicit ScopedFluentOverlayScrollbars(const Page& page)
      : non_mock_overlay_scrollbars_(/*use_mock_overlay_scrollbars=*/false),
        previous_fluent_(page.GetScrollbarTheme().UsesFluentScrollbars()) {
    // Enable the native feature before instantiating the process-global
    // ScrollbarThemeFluent overlay singleton so it caches Fluent timings.
    feature_list_.InitAndEnableFeature(::features::kOverlayScrollbar);
    WebRuntimeFeatures::EnableOverlayScrollbars(true);
    WebRuntimeFeatures::EnableFluentScrollbars(true);
    Page::UsesOverlayScrollbarsChanged();
  }

  ~ScopedFluentOverlayScrollbars() {
    // Detach Fluent scrollbars while the Fluent overlay theme is still active
    // before restoring global settings and mock overlay scrollbars.
    Page::UsesOverlayScrollbarsChanged();
    WebRuntimeFeatures::EnableFluentScrollbars(previous_fluent_);
    WebRuntimeFeatures::EnableOverlayScrollbars(false);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  ScopedMockOverlayScrollbars non_mock_overlay_scrollbars_;
  const bool previous_fluent_;
};

TEST_P(PaintLayerScrollableAreaTest,
       NonCompositedFluentOverlayScrollbarHiddenOnResize) {
  if (!ui::IsFluentScrollbarEnabled()) {
    GTEST_SKIP();
  }
  ScopedFluentOverlayScrollbars scoped_fluent_overlay(GetPage());
  ScopedCanvasDrawElementForTest forced_canvas_draw_element_feature(true);
  SetBodyInnerHTML(R"HTML(
    <canvas id="canvas" style="width: 200px; height: 200px" content=drawable>
      <div id="scroller" drawable style="width: 100px; height: 100px; overflow: scroll">
        <div style="width: 200px; height: 200px; background: white"></div>
      </div>
    </canvas>
  )HTML");

  auto* scroller = GetLayoutBoxByElementId("scroller")->GetScrollableArea();
  ASSERT_TRUE(scroller);
  ASSERT_TRUE(scroller->GetPageScrollbarTheme().UsesFluentOverlayScrollbars());

  // Initial layout and container resize must not flash Fluent overlay
  // scrollbars.
  EXPECT_TRUE(scroller->ScrollbarsHiddenIfOverlay());

  GetDocument()
      .getElementById(AtomicString("scroller"))
      ->setAttribute(
          html_names::kStyleAttr,
          AtomicString("width: 120px; height: 120px; overflow: scroll"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(scroller->ScrollbarsHiddenIfOverlay());

  // Explicit scrolling still reveals the overlay scrollbars.
  scroller->SetScrollOffset(ScrollOffset(10, 10),
                            mojom::blink::ScrollType::kProgrammatic,
                            cc::ScrollSourceType::kNone);
  EXPECT_FALSE(scroller->ScrollbarsHiddenIfOverlay());
}

TEST_P(PaintLayerScrollableAreaTest, TextareaResizerFixedSize) {
  GetPage().GetSettings().SetTextAreasAreResizable(true);
  SetBodyInnerHTML(R"HTML(
    <!doctype HTML>
    <style>
      textarea {
        width: 200px;
        height: 100px;
      }
    </style>
    <textarea id="target"></textarea>
  )HTML");

  // Test with feature enabled (default)
  {
    ScopedTextAreaResizerFixedSizeForTest scoped_feature(true);
    const auto* paint_layer = GetPaintLayerByElementId("target");
    ASSERT_TRUE(paint_layer);
    auto* scrollable_area = paint_layer->GetScrollableArea();
    ASSERT_TRUE(scrollable_area);

    // By default, textareas have overlay scrollbars (or no scrollbars if no
    // overflow). So they should use the fixed resizer corner size. 15 DIP is
    // the default fixed size.
    float scale = scrollable_area->ScaleFromDIP();
    EXPECT_EQ(scale, 1.0f);
    int expected_size = std::round(15.0f * scale);

    gfx::Rect pointer_resizer_rect =
        scrollable_area->ResizerCornerRect(kResizerForPointer);
    EXPECT_EQ(pointer_resizer_rect.width(), expected_size);
    EXPECT_EQ(pointer_resizer_rect.height(), expected_size);

    gfx::Rect touch_resizer_rect =
        scrollable_area->ResizerCornerRect(kResizerForTouch);
    EXPECT_EQ(touch_resizer_rect.width(), expected_size * 2);
    EXPECT_EQ(touch_resizer_rect.height(), expected_size * 2);
  }

  // Test with feature disabled
  {
    ScopedTextAreaResizerFixedSizeForTest scoped_feature(false);
    const auto* paint_layer = GetPaintLayerByElementId("target");
    auto* scrollable_area = paint_layer->GetScrollableArea();

    // When disabled, it should use the default scrollbar thickness.
    // On Linux desktop, this is also 15px by default, so the values might be
    // the same, but we verify it runs without issues.
    float scale = scrollable_area->ScaleFromDIP();
    int expected_size =
        scrollable_area->GetPageScrollbarTheme().ScrollbarThickness(
            scale, EScrollbarWidth::kAuto);

    gfx::Rect pointer_resizer_rect =
        scrollable_area->ResizerCornerRect(kResizerForPointer);
    EXPECT_EQ(pointer_resizer_rect.width(), expected_size);
    EXPECT_EQ(pointer_resizer_rect.height(), expected_size);

    gfx::Rect touch_resizer_rect =
        scrollable_area->ResizerCornerRect(kResizerForTouch);
    EXPECT_EQ(touch_resizer_rect.width(), expected_size * 2);
    EXPECT_EQ(touch_resizer_rect.height(), expected_size * 2);
  }

  // Test with device scale factor 2.0 and feature enabled
  {
    ScopedTextAreaResizerFixedSizeForTest scoped_feature(true);
    GetChromeClient().SetDeviceScaleFactor(2.0f);
    // Re-layout to apply scale factor changes
    UpdateAllLifecyclePhasesForTest();

    const auto* paint_layer = GetPaintLayerByElementId("target");
    auto* scrollable_area = paint_layer->GetScrollableArea();
    float scale = scrollable_area->ScaleFromDIP();
    EXPECT_EQ(scale, 2.0f);
    int expected_size = std::round(15.0f * scale);

    gfx::Rect pointer_resizer_rect =
        scrollable_area->ResizerCornerRect(kResizerForPointer);
    EXPECT_EQ(pointer_resizer_rect.width(), expected_size);
    EXPECT_EQ(pointer_resizer_rect.height(), expected_size);

    gfx::Rect touch_resizer_rect =
        scrollable_area->ResizerCornerRect(kResizerForTouch);
    EXPECT_EQ(touch_resizer_rect.width(), expected_size * 2);
    EXPECT_EQ(touch_resizer_rect.height(), expected_size * 2);

    // Reset scale factor
    GetChromeClient().SetDeviceScaleFactor(1.0f);
    UpdateAllLifecyclePhasesForTest();
  }
}

}  // namespace blink
