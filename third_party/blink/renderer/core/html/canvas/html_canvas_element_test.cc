// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/canvas/html_canvas_element.h"

#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "build/buildflag.h"
#include "cc/paint/paint_op.h"
#include "cc/test/paint_op_matchers.h"
#include "components/viz/test/test_context_provider.h"
#include "components/viz/test/test_raster_interface.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/abseil-cpp/absl/status/status.h"
#include "third_party/blink/renderer/bindings/core/v8/script_evaluation_result.h"
#include "third_party/blink/renderer/bindings/core/v8/script_function.h"
#include "third_party/blink/renderer/core/dom/focused_element_change_observer.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/html/canvas/canvas_rendering_context.h"
#include "third_party/blink/renderer/core/html/canvas/recording_test_utils.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/html/html_slot_element.h"
#include "third_party/blink/renderer/core/page/focus_controller.h"
#include "third_party/blink/renderer/core/page/page_animator.h"
#include "third_party/blink/renderer/core/paint/paint_layer.h"
#include "third_party/blink/renderer/core/script/classic_script.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"
#include "third_party/blink/renderer/platform/graphics/test/gpu_compositing_test_platform.h"
#include "third_party/blink/renderer/platform/graphics/test/gpu_test_utils.h"
#include "third_party/blink/renderer/platform/testing/paint_test_configurations.h"

using ::blink_testing::ClearRectFlags;
using ::blink_testing::FillFlags;
using ::blink_testing::RecordedOpsAre;
using ::cc::DrawRectOp;
using ::cc::PaintOpEq;

namespace blink {

class HTMLCanvasElementTest : public RenderingTest,
                              public PaintTestConfigurations {
 public:
  HTMLCanvasElementTest()
      : RenderingTest(MakeGarbageCollected<SingleChildLocalFrameClient>()) {}

 protected:
  void TearDown() override;
};

INSTANTIATE_PAINT_TEST_SUITE_P(HTMLCanvasElementTest);

void HTMLCanvasElementTest::TearDown() {
  RenderingTest::TearDown();
  CanvasRenderingContext::GetCanvasPerformanceMonitor().ResetForTesting();
  SharedGpuContext::Reset();
}

TEST_P(HTMLCanvasElementTest, CleanCanvasResizeDoesntClearFrameBuffer) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  // Enable printing so that flushes preserve the last recording.
  GetDocument().SetPrinting(Document::kBeforePrinting);
  SetBodyInnerHTML("<canvas id='c' width='10' height='20'></canvas>");

  Element* script = GetDocument().CreateRawElement(html_names::kScriptTag);
  script->setTextContent(R"JS(
    var canvas = document.getElementById('c');
    var ctx = canvas.getContext('2d');
    canvas.width = 10;
    ctx.fillStyle = 'blue';
    ctx.fillRect(0, 0, 5, 5);
  )JS");
  GetDocument().body()->appendChild(script);
  RunDocumentLifecycle();

  auto* canvas =
      To<HTMLCanvasElement>(GetDocument().getElementById(AtomicString("c")));

  cc::PaintFlags fill_flags = FillFlags();
  fill_flags.setColor(SkColors::kBlue);
  EXPECT_THAT(canvas->RenderingContext()->GetLastRecording(),
              Optional(RecordedOpsAre(PaintOpEq<DrawRectOp>(
                  SkRect::MakeXYWH(0, 0, 5, 5), fill_flags))));
}

TEST_P(HTMLCanvasElementTest, CanvasResizeClearsFrameBuffer) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  // Enable printing so that flushes preserve the last recording.
  GetDocument().SetPrinting(Document::kBeforePrinting);
  SetBodyInnerHTML("<canvas id='c' width='10' height='20'></canvas>");

  Element* script = GetDocument().CreateRawElement(html_names::kScriptTag);
  script->setTextContent(R"JS(
    var canvas = document.getElementById('c');
    var ctx = canvas.getContext('2d');
    ctx.fillStyle = 'red';
    ctx.fillRect(0, 0, 10, 10);
    ctx.getImageData(0, 0, 1, 1);  // Force a frame to be rendered.

    canvas.width = 10;

    ctx.fillStyle = 'blue';
    ctx.fillRect(0, 0, 5, 5);
  )JS");
  GetDocument().body()->appendChild(script);
  RunDocumentLifecycle();

  auto* canvas =
      To<HTMLCanvasElement>(GetDocument().getElementById(AtomicString("c")));

  cc::PaintFlags fill_flags = FillFlags();
  fill_flags.setColor(SkColors::kBlue);
  EXPECT_THAT(
      canvas->RenderingContext()->GetLastRecording(),
      Optional(RecordedOpsAre(
          PaintOpEq<DrawRectOp>(SkRect::MakeXYWH(0, 0, 10, 20),
                                ClearRectFlags()),
          PaintOpEq<DrawRectOp>(SkRect::MakeXYWH(0, 0, 5, 5), fill_flags))));
}

TEST_P(HTMLCanvasElementTest, CreateLayerUpdatesCompositing) {
  // Enable script so that the canvas will create a LayoutHTMLCanvas.
  GetDocument().GetSettings()->SetScriptEnabled(true);

  SetBodyInnerHTML("<canvas id='canvas'></canvas>");
  auto* canvas = To<HTMLCanvasElement>(
      GetDocument().getElementById(AtomicString("canvas")));
  EXPECT_FALSE(canvas->GetLayoutObject()
                   ->FirstFragment()
                   .PaintProperties()
                   ->PaintOffsetTranslation());

  EXPECT_FALSE(canvas->GetLayoutObject()->NeedsPaintPropertyUpdate());
  auto* painting_layer = GetLayoutObjectByElementId("canvas")->PaintingLayer();
  EXPECT_FALSE(painting_layer->SelfNeedsRepaint());
  canvas->CreateLayer();
  EXPECT_FALSE(canvas->GetLayoutObject()->NeedsPaintPropertyUpdate());
  EXPECT_TRUE(painting_layer->SelfNeedsRepaint());
  UpdateAllLifecyclePhasesForTest();
  ASSERT_EQ(
      painting_layer,
      To<LayoutBoxModelObject>(canvas->GetLayoutObject())->PaintingLayer());
  EXPECT_FALSE(canvas->GetLayoutObject()
                   ->FirstFragment()
                   .PaintProperties()
                   ->PaintOffsetTranslation());
}

TEST_P(HTMLCanvasElementTest, CanvasMemoryUsage) {
  // Enable script so that the canvas will create a LayoutHTMLCanvas.
  GetDocument().GetSettings()->SetScriptEnabled(true);

  SetBodyInnerHTML("<canvas id='canvas' width='10px' height='10px'></canvas>");
  auto* canvas = To<HTMLCanvasElement>(
      GetDocument().getElementById(AtomicString("canvas")));
  EXPECT_TRUE(canvas->GetMemoryUsage().is_zero());

  auto* script = GetDocument().CreateRawElement(html_names::kScriptTag);
  script->setTextContent(R"JS(
    var canvas = document.getElementById('canvas');
    var ctx = canvas.getContext('2d');
    ctx.fillStyle = 'green';
    ctx.fillRect(0, 0, 10, 10);
  )JS");
  GetDocument().body()->appendChild(script);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(
      base::ByteSize(10 * 10 * /* Buffer Count */ 1 * /* Bytes per pixel */ 4),
      canvas->GetMemoryUsage());

  canvas->NotifyGpuContextLost();
  EXPECT_TRUE(canvas->GetMemoryUsage().is_zero());
}

TEST_P(HTMLCanvasElementTest, CanvasMemoryUsageGpuAccelerated) {
  // Enable script so that the canvas will create a LayoutHTMLCanvas.
  GetDocument().GetSettings()->SetScriptEnabled(true);

  auto raster_context_provider = viz::TestContextProvider::CreateRaster();
  InitializeSharedGpuContext(raster_context_provider.get());
  ScopedTestingPlatformSupport<GpuCompositingTestPlatform> accelerated_platform;
  GetDocument().GetSettings()->SetAcceleratedCompositingEnabled(true);

  SetBodyInnerHTML("<canvas id='canvas' width='10px' height='10px'></canvas>");
  auto* canvas = To<HTMLCanvasElement>(
      GetDocument().getElementById(AtomicString("canvas")));
  EXPECT_TRUE(canvas->GetMemoryUsage().is_zero());

  auto* script = GetDocument().CreateRawElement(html_names::kScriptTag);
  script->setTextContent(R"JS(
    var canvas = document.getElementById('canvas');
    var ctx = canvas.getContext('2d');
    ctx.fillStyle = 'green';
    ctx.fillRect(0, 0, 10, 10);
  )JS");
  GetDocument().body()->appendChild(script);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(
      base::ByteSize(10 * 10 * /* Buffer Count */ 1 * /* Bytes per pixel */ 4),
      canvas->GetMemoryUsage());

  canvas->NotifyGpuContextLost();
  EXPECT_TRUE(canvas->GetMemoryUsage().is_zero());
}

TEST_P(HTMLCanvasElementTest, CanvasMemoryUsageInvalidContext) {
  // Enable script so that the canvas will create a LayoutHTMLCanvas.
  GetDocument().GetSettings()->SetScriptEnabled(true);

  SetBodyInnerHTML("<canvas id='canvas' width='10px' height='10px'></canvas>");
  auto* canvas = To<HTMLCanvasElement>(
      GetDocument().getElementById(AtomicString("canvas")));
  EXPECT_TRUE(canvas->GetMemoryUsage().is_zero());

  // Create a canvas that too big to allocate, causing invalid context.
  auto* script = GetDocument().CreateRawElement(html_names::kScriptTag);
  script->setTextContent(R"JS(
    var canvas = document.getElementById('canvas');
    canvas.width = 1000000;
    canvas.height = 1000000;
    var ctx = canvas.getContext('%s');
    ctx.fillStyle = 'green';
    ctx.fillRect(0, 0, 10, 10);
  )JS");
  GetDocument().body()->appendChild(script);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(canvas->RenderingContext() == nullptr ||
              canvas->RenderingContext()->isContextLost());
  EXPECT_TRUE(canvas->GetMemoryUsage().is_zero());
}

TEST_P(HTMLCanvasElementTest, CanvasInvalidation) {
  GetDocument().GetSettings()->SetScriptEnabled(true);

  SetBodyInnerHTML("<canvas id='canvas' width='10px' height='10px'></canvas>");
  EXPECT_FALSE(
      GetDocument().GetPage()->Animator().has_canvas_invalidation_for_test());
  auto* script = GetDocument().CreateRawElement(html_names::kScriptTag);
  script->setTextContent(R"JS(
    var canvas = document.getElementById('canvas');
    var ctx = canvas.getContext('2d');
    ctx.fillStyle = 'green';
    ctx.fillRect(0, 0, 10, 10);
  )JS");
  GetDocument().body()->appendChild(script);
  EXPECT_TRUE(
      GetDocument().GetPage()->Animator().has_canvas_invalidation_for_test());
  RunDocumentLifecycle();
  EXPECT_FALSE(
      GetDocument().GetPage()->Animator().has_canvas_invalidation_for_test());
}

TEST_P(HTMLCanvasElementTest, CanvasNotInvalidatedOnFirstFrameInDOM) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  EXPECT_FALSE(
      GetDocument().GetPage()->Animator().has_canvas_invalidation_for_test());
  auto* script = GetDocument().CreateRawElement(html_names::kScriptTag);
  script->setTextContent(R"JS(
    var canvas = document.createElement('canvas');
    document.body.appendChild(canvas);
    var ctx = canvas.getContext('2d');
    ctx.fillStyle = 'green';
    ctx.fillRect(0, 0, 10, 10);
  )JS");
  GetDocument().body()->appendChild(script);
  EXPECT_FALSE(
      GetDocument().GetPage()->Animator().has_canvas_invalidation_for_test());
}

TEST_P(HTMLCanvasElementTest, CanvasNotInvalidatedOnFirstPaint) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  SetBodyInnerHTML("<canvas id='canvas' style='display:none'></canvas>");
  EXPECT_FALSE(
      GetDocument().GetPage()->Animator().has_canvas_invalidation_for_test());
  RunDocumentLifecycle();
  auto* script = GetDocument().CreateRawElement(html_names::kScriptTag);
  script->setTextContent(R"JS(
    var canvas = document.getElementById('canvas');
    canvas.style.display = 'block';
    var ctx = canvas.getContext('2d');
    ctx.fillStyle = 'green';
    ctx.fillRect(0, 0, 10, 10);
  )JS");
  GetDocument().body()->appendChild(script);
  EXPECT_FALSE(
      GetDocument().GetPage()->Animator().has_canvas_invalidation_for_test());
}

TEST_P(HTMLCanvasElementTest, IsCanvasOrInCanvasSubtreeInIframe) {
  SetBodyInnerHTML(R"HTML(
    <div id="div"></div>
    <canvas id="canvas">
      <iframe id="iframe"></iframe>
    </canvas>
  )HTML");
  SetChildFrameHTML(R"HTML(
    <div id="inner_div"></div>
    <canvas id="inner_canvas"></canvas>
  )HTML");
  auto* div = GetDocument().getElementById(AtomicString("div"));
  auto* canvas = GetDocument().getElementById(AtomicString("canvas"));
  auto* iframe = GetDocument().getElementById(AtomicString("iframe"));
  auto* inner_div = ChildDocument().getElementById(AtomicString("inner_div"));
  auto* inner_canvas =
      ChildDocument().getElementById(AtomicString("inner_canvas"));

  EXPECT_TRUE(iframe->IsCanvasOrInCanvasSubtree());
  EXPECT_TRUE(inner_div->IsCanvasOrInCanvasSubtree());
  EXPECT_TRUE(inner_div->IsInCanvasSubtree());
  EXPECT_TRUE(inner_canvas->IsCanvasOrInCanvasSubtree());
  EXPECT_TRUE(inner_canvas->IsInCanvasSubtree());

  GetDocument().SetStatePreservingAtomicMoveInProgress(true);
  div->AppendChild(iframe);
  GetDocument().SetStatePreservingAtomicMoveInProgress(false);
  EXPECT_FALSE(iframe->IsCanvasOrInCanvasSubtree());
  EXPECT_FALSE(inner_div->IsCanvasOrInCanvasSubtree());
  EXPECT_FALSE(inner_div->IsInCanvasSubtree());
  EXPECT_TRUE(inner_canvas->IsCanvasOrInCanvasSubtree());
  EXPECT_FALSE(inner_canvas->IsInCanvasSubtree());

  GetDocument().SetStatePreservingAtomicMoveInProgress(true);
  canvas->AppendChild(iframe);
  GetDocument().SetStatePreservingAtomicMoveInProgress(false);
  EXPECT_TRUE(iframe->IsCanvasOrInCanvasSubtree());
  EXPECT_TRUE(inner_div->IsCanvasOrInCanvasSubtree());
  EXPECT_TRUE(inner_div->IsInCanvasSubtree());
  EXPECT_TRUE(inner_canvas->IsCanvasOrInCanvasSubtree());
  EXPECT_TRUE(inner_canvas->IsInCanvasSubtree());

  auto* detached_div = ChildDocument().CreateRawElement(html_names::kDivTag);
  EXPECT_FALSE(detached_div->IsInCanvasSubtree());

  auto* fragment = ChildDocument().createDocumentFragment();
  auto* fragment_div = ChildDocument().CreateRawElement(html_names::kDivTag);
  fragment->AppendChild(fragment_div);
  EXPECT_FALSE(fragment_div->IsCanvasOrInCanvasSubtree());
}

TEST_P(HTMLCanvasElementTest, IsCanvasOrInCanvasSubtreeInShadowInIframe) {
  SetBodyInnerHTML(R"HTML(
    <div id="div"></div>
    <canvas id="canvas">
      <iframe id="iframe"></iframe>
    </canvas>
  )HTML");
  SetChildFrameHTML(R"HTML(
    <div id="host"></div>
  )HTML");
  auto* div = GetDocument().getElementById(AtomicString("div"));
  auto* canvas = GetDocument().getElementById(AtomicString("canvas"));
  auto* iframe = GetDocument().getElementById(AtomicString("iframe"));
  auto* host = ChildDocument().getElementById(AtomicString("host"));
  ShadowRoot& shadow_root =
      host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow_root.SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id="inner_div"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* inner_div = shadow_root.getElementById(AtomicString("inner_div"));

  EXPECT_TRUE(iframe->IsCanvasOrInCanvasSubtree());
  EXPECT_TRUE(host->IsCanvasOrInCanvasSubtree());
  EXPECT_TRUE(host->IsInCanvasSubtree());
  EXPECT_TRUE(inner_div->IsCanvasOrInCanvasSubtree());
  EXPECT_TRUE(inner_div->IsInCanvasSubtree());

  // Move iframe out of canvas.
  GetDocument().SetStatePreservingAtomicMoveInProgress(true);
  div->AppendChild(iframe);
  GetDocument().SetStatePreservingAtomicMoveInProgress(false);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(iframe->IsCanvasOrInCanvasSubtree());
  EXPECT_FALSE(host->IsCanvasOrInCanvasSubtree());
  EXPECT_FALSE(host->IsInCanvasSubtree());
  EXPECT_FALSE(inner_div->IsCanvasOrInCanvasSubtree());
  EXPECT_FALSE(inner_div->IsInCanvasSubtree());

  // Move iframe back into canvas.
  GetDocument().SetStatePreservingAtomicMoveInProgress(true);
  canvas->AppendChild(iframe);
  GetDocument().SetStatePreservingAtomicMoveInProgress(false);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(iframe->IsCanvasOrInCanvasSubtree());
  EXPECT_TRUE(host->IsCanvasOrInCanvasSubtree());
  EXPECT_TRUE(host->IsInCanvasSubtree());
  EXPECT_TRUE(inner_div->IsCanvasOrInCanvasSubtree());
  EXPECT_TRUE(inner_div->IsInCanvasSubtree());
}

TEST_P(HTMLCanvasElementTest, IsCanvasOrInCanvasSubtreeInNestedShadowInIframe) {
  SetBodyInnerHTML(R"HTML(
    <div id="div"></div>
    <canvas id="canvas">
      <iframe id="iframe"></iframe>
    </canvas>
  )HTML");
  SetChildFrameHTML(R"HTML(
    <div id="host1"></div>
  )HTML");
  auto* div = GetDocument().getElementById(AtomicString("div"));
  auto* canvas = GetDocument().getElementById(AtomicString("canvas"));
  auto* iframe = GetDocument().getElementById(AtomicString("iframe"));
  auto* host1 = ChildDocument().getElementById(AtomicString("host1"));

  ShadowRoot& shadow_root1 =
      host1->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  auto* host2 = ChildDocument().CreateRawElement(html_names::kDivTag);
  shadow_root1.AppendChild(host2);

  ShadowRoot& shadow_root2 =
      host2->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  auto* inner_div = ChildDocument().CreateRawElement(html_names::kDivTag);
  shadow_root2.AppendChild(inner_div);

  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(iframe->IsCanvasOrInCanvasSubtree());
  EXPECT_TRUE(host1->IsCanvasOrInCanvasSubtree());
  EXPECT_TRUE(host2->IsCanvasOrInCanvasSubtree());
  EXPECT_TRUE(inner_div->IsCanvasOrInCanvasSubtree());

  // Move iframe out of canvas.
  GetDocument().SetStatePreservingAtomicMoveInProgress(true);
  div->AppendChild(iframe);
  GetDocument().SetStatePreservingAtomicMoveInProgress(false);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(iframe->IsCanvasOrInCanvasSubtree());
  EXPECT_FALSE(host1->IsCanvasOrInCanvasSubtree());
  EXPECT_FALSE(host2->IsCanvasOrInCanvasSubtree());
  EXPECT_FALSE(inner_div->IsCanvasOrInCanvasSubtree());

  // Move iframe back into canvas.
  GetDocument().SetStatePreservingAtomicMoveInProgress(true);
  canvas->AppendChild(iframe);
  GetDocument().SetStatePreservingAtomicMoveInProgress(false);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(iframe->IsCanvasOrInCanvasSubtree());
  EXPECT_TRUE(host1->IsCanvasOrInCanvasSubtree());
  EXPECT_TRUE(host2->IsCanvasOrInCanvasSubtree());
  EXPECT_TRUE(inner_div->IsCanvasOrInCanvasSubtree());
}

TEST_P(HTMLCanvasElementTest, CanvasInvalidationInFrame) {
  SetBodyInnerHTML(R"HTML(
    <iframe id='iframe'></iframe>
  )HTML");
  SetChildFrameHTML(R"HTML(
    <canvas id='canvas' width='10px' height='10px'></canvas>
  )HTML");

  GetDocument().GetSettings()->SetScriptEnabled(true);
  ChildDocument().GetSettings()->SetScriptEnabled(true);
  EXPECT_FALSE(
      ChildDocument().GetPage()->Animator().has_canvas_invalidation_for_test());
  RunDocumentLifecycle();
  auto* script = ChildDocument().CreateRawElement(html_names::kScriptTag);
  script->setTextContent(R"JS(
    var canvas = document.getElementById('canvas');
    var ctx = canvas.getContext('2d');
    ctx.fillStyle = 'green';
    ctx.fillRect(0, 0, 10, 10);
  )JS");
  ChildDocument().body()->appendChild(script);
  EXPECT_TRUE(
      GetDocument().GetPage()->Animator().has_canvas_invalidation_for_test());
}

TEST_P(HTMLCanvasElementTest, BrokenCanvasHighRes) {
  EXPECT_NE(HTMLCanvasElement::BrokenCanvas(2.0).first,
            HTMLCanvasElement::BrokenCanvas(1.0).first);
  EXPECT_EQ(HTMLCanvasElement::BrokenCanvas(2.0).second, 2.0);
  EXPECT_EQ(HTMLCanvasElement::BrokenCanvas(1.0).second, 1.0);
}

TEST_P(HTMLCanvasElementTest, FallbackContentUseCounter) {
  SetBodyInnerHTML(R"HTML(
    <canvas></canvas>
  )HTML");
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kCanvasFallbackContent));
  EXPECT_FALSE(
      GetDocument().IsUseCounted(WebFeature::kCanvasFallbackElementContent));

  SetBodyInnerHTML(R"HTML(
    <canvas>fallback</canvas>
  )HTML");
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kCanvasFallbackContent));
  EXPECT_FALSE(
      GetDocument().IsUseCounted(WebFeature::kCanvasFallbackElementContent));

  GetDocument().ClearUseCounterForTesting(WebFeature::kCanvasFallbackContent);

  SetBodyInnerHTML(R"HTML(
    <canvas><div>hello</div></canvas>
  )HTML");
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kCanvasFallbackContent));
  EXPECT_TRUE(
      GetDocument().IsUseCounted(WebFeature::kCanvasFallbackElementContent));
}

TEST_P(HTMLCanvasElementTest, IsCanvasOrInCanvasSubtree) {
  SetBodyInnerHTML(R"HTML(
    <div id=div></div>
    <canvas id=canvas>
      <div id=nested_div></div>
      <canvas id=nested_canvas></canvas>
      <input id=nested_input>
    </canvas>
  )HTML");
  auto* div = GetDocument().getElementById(AtomicString("div"));
  EXPECT_FALSE(div->IsCanvasOrInCanvasSubtree());
  EXPECT_FALSE(div->IsInCanvasSubtree());
  auto* canvas = GetDocument().getElementById(AtomicString("canvas"));
  EXPECT_TRUE(canvas->IsCanvasOrInCanvasSubtree());
  EXPECT_FALSE(canvas->IsInCanvasSubtree());
  auto* nested_div = GetDocument().getElementById(AtomicString("nested_div"));
  EXPECT_TRUE(nested_div->IsCanvasOrInCanvasSubtree());
  EXPECT_TRUE(nested_div->IsInCanvasSubtree());
  auto* nested_canvas =
      GetDocument().getElementById(AtomicString("nested_canvas"));
  EXPECT_TRUE(nested_canvas->IsCanvasOrInCanvasSubtree());
  EXPECT_TRUE(nested_canvas->IsInCanvasSubtree());
  auto* nested_input =
      GetDocument().getElementById(AtomicString("nested_input"));
  EXPECT_TRUE(nested_input->IsCanvasOrInCanvasSubtree());
  EXPECT_TRUE(nested_input->IsInCanvasSubtree());
  auto* nested_input_shadow =
      To<Element>(nested_input->UserAgentShadowRoot()->firstChild());
  EXPECT_TRUE(nested_input_shadow->IsCanvasOrInCanvasSubtree());
  EXPECT_TRUE(nested_input_shadow->IsInCanvasSubtree());

  // Check `IsCanvasOrInCanvasSubtree` after a dynamic change where the nested
  // elements are individually moved out of the canvas subtree.
  div->appendChild(nested_div);
  EXPECT_FALSE(nested_div->IsCanvasOrInCanvasSubtree());
  EXPECT_FALSE(nested_div->IsInCanvasSubtree());
  div->appendChild(nested_canvas);
  EXPECT_TRUE(nested_canvas->IsCanvasOrInCanvasSubtree());
  EXPECT_FALSE(nested_canvas->IsInCanvasSubtree());
  EXPECT_TRUE(nested_input->IsCanvasOrInCanvasSubtree());
  EXPECT_TRUE(nested_input->IsInCanvasSubtree());
  EXPECT_TRUE(nested_input_shadow->IsCanvasOrInCanvasSubtree());
  EXPECT_TRUE(nested_input_shadow->IsInCanvasSubtree());
  div->appendChild(nested_input);
  EXPECT_FALSE(nested_input->IsCanvasOrInCanvasSubtree());
  EXPECT_FALSE(nested_input->IsInCanvasSubtree());
  EXPECT_FALSE(nested_input_shadow->IsCanvasOrInCanvasSubtree());
  EXPECT_FALSE(nested_input_shadow->IsInCanvasSubtree());

  // Check `IsCanvasOrInCanvasSubtree` after a dynamic change where an
  // entire subtree is moved under canvas.
  canvas->appendChild(div);
  EXPECT_TRUE(nested_div->IsCanvasOrInCanvasSubtree());
  EXPECT_TRUE(nested_div->IsInCanvasSubtree());
  EXPECT_TRUE(nested_canvas->IsCanvasOrInCanvasSubtree());
  EXPECT_TRUE(nested_canvas->IsInCanvasSubtree());
  EXPECT_TRUE(nested_input->IsCanvasOrInCanvasSubtree());
  EXPECT_TRUE(nested_input->IsInCanvasSubtree());
  EXPECT_TRUE(nested_input_shadow->IsCanvasOrInCanvasSubtree());
  EXPECT_TRUE(nested_input_shadow->IsInCanvasSubtree());
}

TEST_P(HTMLCanvasElementTest, IsCanvasOrInCanvasSubtreeSlotted) {
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"(
    <div id=slotHost>
      <template shadowrootmode=open>
        <canvas content=drawable>
          <slot name="slot1"></slot>
        </canvas>
      </template>
      <div id=slotted slot="slot1">
        <p id=slotchild>Hello</p>
      </div>
    </div>
  )");
  UpdateAllLifecyclePhasesForTest();

  auto* slotted = GetDocument().getElementById(AtomicString("slotted"));
  EXPECT_TRUE(slotted->IsCanvasOrInCanvasSubtree());
  EXPECT_TRUE(slotted->IsInCanvasSubtree());

  auto* slotted_child = GetDocument().getElementById(AtomicString("slotchild"));
  EXPECT_TRUE(slotted_child->IsCanvasOrInCanvasSubtree());
  EXPECT_TRUE(slotted_child->IsInCanvasSubtree());
}

TEST_P(HTMLCanvasElementTest, InCanvasSubtreeUnslotted) {
  ScopedCanvasDrawElementForTest forced_canvas_draw_element_feature(true);
  GetDocument().GetSettings()->SetScriptEnabled(true);
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <div id="slotHost">
      <template shadowrootmode="open">
        <canvas content=drawable>
          <slot name="slot1">
            <button id="target">fallback</button>
          </slot>
        </canvas>
      </template>
      <div id="slotted" slot="slot1">
        <p id="slotchild">Hello</p>
      </div>
      <div id="unassigned">Unassigned</div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* host = GetDocument().getElementById(AtomicString("slotHost"));
  auto* target = host->GetShadowRoot()->getElementById(AtomicString("target"));
  auto* slotted = GetDocument().getElementById(AtomicString("slotted"));
  auto* slotchild = GetDocument().getElementById(AtomicString("slotchild"));
  auto* unassigned = GetDocument().getElementById(AtomicString("unassigned"));

  EXPECT_FALSE(target->IsInCanvasSubtree());
  EXPECT_TRUE(slotted->IsInCanvasSubtree());
  EXPECT_TRUE(slotchild->IsInCanvasSubtree());
  EXPECT_FALSE(unassigned->IsInCanvasSubtree());

  // Removing the slotted child activates fallback content in the flat tree.
  slotted->remove();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(target->IsInCanvasSubtree());
  EXPECT_FALSE(slotted->IsInCanvasSubtree());
  EXPECT_FALSE(slotchild->IsInCanvasSubtree());

  // Adding the slotted child back deactivates fallback content.
  host->appendChild(slotted);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(target->IsInCanvasSubtree());
  EXPECT_TRUE(slotted->IsInCanvasSubtree());
  EXPECT_TRUE(slotchild->IsInCanvasSubtree());
}

TEST_P(HTMLCanvasElementTest, InCanvasSubtreeUnslottedInIframe) {
  SetBodyInnerHTML(R"HTML(
    <canvas id="canvas">
      <iframe id="iframe"></iframe>
    </canvas>
  )HTML");
  SetChildFrameHTML(R"HTML(
    <div id="slotHost">
      <div id="unassigned">Unassigned</div>
    </div>
  )HTML");
  auto* host = ChildDocument().getElementById(AtomicString("slotHost"));
  host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  UpdateAllLifecyclePhasesForTest();

  auto* unassigned = ChildDocument().getElementById(AtomicString("unassigned"));
  EXPECT_FALSE(unassigned->IsInCanvasSubtree());
}

TEST_P(HTMLCanvasElementTest, ContentDrawableInvalidation) {
  SetBodyInnerHTML(R"HTML(<canvas id=canvas></canvas>)HTML");
  auto* canvas = To<HTMLCanvasElement>(
      GetDocument().getElementById(AtomicString("canvas")));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(canvas->IsContentDrawable());
  EXPECT_FALSE(canvas->NeedsStyleRecalc());

  // Adding content=drawable should cause a style recalc.
  canvas->setAttribute(html_names::kContentAttr, AtomicString("drawable"));
  EXPECT_TRUE(canvas->IsContentDrawable());
  EXPECT_TRUE(canvas->NeedsStyleRecalc());

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(canvas->NeedsStyleRecalc());

  // Setting content to the same value should not cause a style recalc.
  canvas->setAttribute(html_names::kContentAttr, AtomicString("drawable"));
  EXPECT_TRUE(canvas->IsContentDrawable());
  EXPECT_FALSE(canvas->NeedsStyleRecalc());

  // Setting content to fallback should cause a style recalc.
  canvas->setAttribute(html_names::kContentAttr, AtomicString("fallback"));
  EXPECT_FALSE(canvas->IsContentDrawable());
  EXPECT_TRUE(canvas->NeedsStyleRecalc());

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(canvas->NeedsStyleRecalc());

  // Setting content to an unknown value (which is also not drawable) should not
  // cause a style recalc.
  canvas->setAttribute(html_names::kContentAttr, AtomicString("unknown"));
  EXPECT_FALSE(canvas->IsContentDrawable());
  EXPECT_FALSE(canvas->NeedsStyleRecalc());

  // Setting back to drawable should cause a style recalc.
  canvas->setAttribute(html_names::kContentAttr, AtomicString("drawable"));
  EXPECT_TRUE(canvas->IsContentDrawable());
  EXPECT_TRUE(canvas->NeedsStyleRecalc());

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(canvas->NeedsStyleRecalc());

  // Removing content attribute should cause a style recalc.
  canvas->removeAttribute(html_names::kContentAttr);
  EXPECT_FALSE(canvas->IsContentDrawable());
  EXPECT_TRUE(canvas->NeedsStyleRecalc());

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(canvas->NeedsStyleRecalc());

  // Testing legacy layoutsubtree backward compatibility.
  // Adding layoutsubtree should cause a style recalc.
  canvas->setAttribute(html_names::kLayoutsubtreeAttr, AtomicString("true"));
  EXPECT_TRUE(canvas->IsContentDrawable());
  EXPECT_TRUE(canvas->NeedsStyleRecalc());

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(canvas->NeedsStyleRecalc());

  // Removing layoutsubtree should cause a style recalc.
  canvas->removeAttribute(html_names::kLayoutsubtreeAttr);
  EXPECT_FALSE(canvas->IsContentDrawable());
  EXPECT_TRUE(canvas->NeedsStyleRecalc());
}

TEST_P(HTMLCanvasElementTest, ContentAttributePrecedence) {
  SetBodyInnerHTML(R"HTML(
    <canvas id="fallback_and_layoutsubtree" content="fallback" layoutsubtree></canvas>
    <canvas id="foo_and_layoutsubtree" content="foo" layoutsubtree></canvas>
    <canvas id="empty_and_layoutsubtree" content="" layoutsubtree></canvas>
    <canvas id="drawable_and_layoutsubtree" content="drawable" layoutsubtree></canvas>
    <canvas id="layoutsubtree_first_fallback" layoutsubtree content="fallback"></canvas>
    <canvas id="layoutsubtree_first_foo" layoutsubtree content="foo"></canvas>
    <canvas id="layoutsubtree_only" layoutsubtree></canvas>
  )HTML");

  auto* fallback_and_layoutsubtree = To<HTMLCanvasElement>(
      GetDocument().getElementById(AtomicString("fallback_and_layoutsubtree")));
  EXPECT_FALSE(fallback_and_layoutsubtree->IsContentDrawable());

  auto* foo_and_layoutsubtree = To<HTMLCanvasElement>(
      GetDocument().getElementById(AtomicString("foo_and_layoutsubtree")));
  EXPECT_FALSE(foo_and_layoutsubtree->IsContentDrawable());

  auto* empty_and_layoutsubtree = To<HTMLCanvasElement>(
      GetDocument().getElementById(AtomicString("empty_and_layoutsubtree")));
  EXPECT_FALSE(empty_and_layoutsubtree->IsContentDrawable());

  auto* drawable_and_layoutsubtree = To<HTMLCanvasElement>(
      GetDocument().getElementById(AtomicString("drawable_and_layoutsubtree")));
  EXPECT_TRUE(drawable_and_layoutsubtree->IsContentDrawable());

  auto* layoutsubtree_first_fallback =
      To<HTMLCanvasElement>(GetDocument().getElementById(
          AtomicString("layoutsubtree_first_fallback")));
  EXPECT_FALSE(layoutsubtree_first_fallback->IsContentDrawable());

  auto* layoutsubtree_first_foo = To<HTMLCanvasElement>(
      GetDocument().getElementById(AtomicString("layoutsubtree_first_foo")));
  EXPECT_FALSE(layoutsubtree_first_foo->IsContentDrawable());

  auto* canvas = To<HTMLCanvasElement>(
      GetDocument().getElementById(AtomicString("layoutsubtree_only")));
  EXPECT_TRUE(canvas->IsContentDrawable());

  // Setting content=fallback overrides layoutsubtree.
  canvas->setAttribute(html_names::kContentAttr, AtomicString("fallback"));
  EXPECT_FALSE(canvas->IsContentDrawable());

  // Calling setLayoutSubtree(true) when content=fallback is set should not make
  // the canvas drawable because content=fallback takes precedence.
  canvas->setLayoutSubtree(true);
  EXPECT_FALSE(canvas->IsContentDrawable());

  // Setting an invalid content value ("foo") also resolves to fallback and
  // takes precedence over layoutsubtree.
  canvas->setAttribute(html_names::kContentAttr, AtomicString("foo"));
  EXPECT_FALSE(canvas->IsContentDrawable());

  // Removing the content attribute allows layoutsubtree to take effect again.
  canvas->removeAttribute(html_names::kContentAttr);
  EXPECT_TRUE(canvas->IsContentDrawable());

  // Setting content=drawable takes precedence over removing layoutsubtree.
  canvas->setAttribute(html_names::kContentAttr, AtomicString("drawable"));
  EXPECT_TRUE(canvas->IsContentDrawable());
  canvas->setLayoutSubtree(false);
  EXPECT_TRUE(canvas->IsContentDrawable());
}

TEST_P(HTMLCanvasElementTest, HTMLInCanvasUseCounter) {
  ScopedCanvasDrawElementForTest forced_canvas_draw_element_feature(true);
  GetDocument().GetSettings()->SetScriptEnabled(true);

  SetBodyInnerHTML(R"HTML(
    <canvas id=cvs content=drawable>
      <div id=target>hello world</div>
    </canvas>
  )HTML");
  RunDocumentLifecycle();

  // Metrics should not be recorded until the feature is actually used.
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kHTMLInCanvas));

  Element* script = GetDocument().CreateRawElement(html_names::kScriptTag);
  script->setTextContent(R"JS(
    cvs.getContext('2d').drawElementImage(target, 0, 0);
  )JS");
  GetDocument().body()->appendChild(script);
  RunDocumentLifecycle();
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kHTMLInCanvas));
}

TEST_P(HTMLCanvasElementTest, StaleSlotAssignmentDoesNotCorruptMovedChild) {
  SetBodyInnerHTML(R"HTML(
    <canvas id="c1">
      <div id="host">
        <template shadowrootmode="open">
          <slot id="slot"></slot>
        </template>
        <div id="child">Child</div>
      </div>
    </canvas>
    <canvas id="c2"></canvas>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* host = GetDocument().getElementById(AtomicString("host"));
  auto* child = GetDocument().getElementById(AtomicString("child"));
  auto* c2 =
      To<HTMLCanvasElement>(GetDocument().getElementById(AtomicString("c2")));

  EXPECT_TRUE(child->IsInCanvasSubtree());
  child->remove();
  c2->appendChild(child);
  EXPECT_TRUE(child->IsInCanvasSubtree());
  host->remove();
  EXPECT_TRUE(child->IsInCanvasSubtree());
}

TEST_P(HTMLCanvasElementTest, AppendHostWithUnslottedChildToCanvas) {
  SetBodyInnerHTML(R"HTML(
    <canvas id="c"></canvas>
  )HTML");
  auto* c =
      To<HTMLCanvasElement>(GetDocument().getElementById(AtomicString("c")));
  auto* host = GetDocument().CreateRawElement(html_names::kDivTag);
  host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  auto* child = GetDocument().CreateRawElement(html_names::kDivTag);
  host->appendChild(child);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(child->IsInCanvasSubtree());

  c->appendChild(host);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(host->IsInCanvasSubtree());
  EXPECT_FALSE(child->IsInCanvasSubtree());
}

TEST_P(HTMLCanvasElementTest, MoveConnectedHostWithSlottedChildIntoCanvas) {
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <div id="container">
      <div id="host">
        <template shadowrootmode="open">
          <slot id="slot"></slot>
        </template>
        <div id="child">
          <div id="grandchild"></div>
        </div>
      </div>
    </div>
    <canvas id="c"></canvas>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* host = GetDocument().getElementById(AtomicString("host"));
  auto* child = GetDocument().getElementById(AtomicString("child"));
  auto* grandchild = GetDocument().getElementById(AtomicString("grandchild"));
  auto* c =
      To<HTMLCanvasElement>(GetDocument().getElementById(AtomicString("c")));

  EXPECT_FALSE(host->IsInCanvasSubtree());
  EXPECT_FALSE(child->IsInCanvasSubtree());
  EXPECT_FALSE(grandchild->IsInCanvasSubtree());

  c->appendChild(host);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(host->IsInCanvasSubtree());
  EXPECT_TRUE(child->IsInCanvasSubtree());
  EXPECT_TRUE(grandchild->IsInCanvasSubtree());
}

TEST_P(HTMLCanvasElementTest, PseudoElementChildOfShadowHost) {
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <style>
      #host::after {
        content: "Hello, world!";
      }
    </style>
    <div id="host">
      <template shadowrootmode="open"></template>
    </div>
    <canvas id="c"></canvas>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* host = GetDocument().getElementById(AtomicString("host"));
  EXPECT_FALSE(host->IsInCanvasSubtree());
  EXPECT_FALSE(host->GetPseudoElement(kPseudoIdAfter)->IsInCanvasSubtree());
  GetDocument().getElementById(AtomicString("c"))->appendChild(host);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(host->IsInCanvasSubtree());
  EXPECT_TRUE(host->GetPseudoElement(kPseudoIdAfter)->IsInCanvasSubtree());
}

TEST_P(HTMLCanvasElementTest,
       MoveBeforeIntoDisplayLockedElementDetachesLayout) {
  ScopedCanvasDrawElementForTest forced_canvas_draw_element_feature(true);
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <canvas content="drawable">
      <div drawable id="drawable">
        <div id="parent">
          <div id="target"></div>
          <div id="benign"></div>
        </div>
        <div id="unlocked_in_canvas"></div>
        <div id="locked_in_canvas" style="content-visibility: hidden"></div>
      </div>
    </canvas>
    <div id="outside_source">
      <div id="moved_into_locked_canvas"></div>
    </div>
    <div id="locked" style="content-visibility: hidden"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* parent = GetDocument().getElementById(AtomicString("parent"));
  auto* target = GetDocument().getElementById(AtomicString("target"));
  auto* benign = GetDocument().getElementById(AtomicString("benign"));
  auto* unlocked_in_canvas =
      GetDocument().getElementById(AtomicString("unlocked_in_canvas"));
  auto* locked_in_canvas =
      GetDocument().getElementById(AtomicString("locked_in_canvas"));
  auto* moved_into_locked_canvas =
      GetDocument().getElementById(AtomicString("moved_into_locked_canvas"));
  auto* locked = GetDocument().getElementById(AtomicString("locked"));

  ASSERT_TRUE(target->GetLayoutObject());
  ASSERT_TRUE(benign->GetLayoutObject());
  ASSERT_TRUE(moved_into_locked_canvas->GetLayoutObject());
  EXPECT_TRUE(target->IsInCanvasSubtree());
  EXPECT_TRUE(benign->IsInCanvasSubtree());
  EXPECT_FALSE(moved_into_locked_canvas->IsInCanvasSubtree());

  // 1. Moving an element out of canvas into a display-locked element clears
  // IsInCanvasSubtree and detaches its LayoutObject on the next lifecycle
  // update.
  locked->moveBefore(target, nullptr, ASSERT_NO_EXCEPTION);
  EXPECT_FALSE(target->IsInCanvasSubtree());

  // 2. Moving an element from outside canvas into a display-locked element
  // inside canvas sets IsInCanvasSubtree and detaches its LayoutObject from the
  // old parent on the next lifecycle update.
  locked_in_canvas->moveBefore(moved_into_locked_canvas, nullptr,
                               ASSERT_NO_EXCEPTION);
  EXPECT_TRUE(moved_into_locked_canvas->IsInCanvasSubtree());

  // 3. Moving an element between unlocked containers inside canvas preserves
  // its LayoutObject and IsInCanvasSubtree.
  unlocked_in_canvas->moveBefore(benign, nullptr, ASSERT_NO_EXCEPTION);
  EXPECT_TRUE(benign->IsInCanvasSubtree());
  EXPECT_TRUE(benign->GetLayoutObject());

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(target->IsInCanvasSubtree());
  EXPECT_FALSE(target->GetLayoutObject());
  EXPECT_FALSE(parent->GetLayoutObject()->SlowFirstChild());
  EXPECT_TRUE(moved_into_locked_canvas->IsInCanvasSubtree());
  EXPECT_FALSE(moved_into_locked_canvas->GetLayoutObject());
  ASSERT_TRUE(benign->GetLayoutObject());
  EXPECT_EQ(benign->GetLayoutObject()->Parent(),
            unlocked_in_canvas->GetLayoutObject());

  // Unlocking #locked_in_canvas attaches #moved_into_locked_canvas inside the
  // canvas subtree.
  locked_in_canvas->removeAttribute(html_names::kStyleAttr);
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(moved_into_locked_canvas->GetLayoutObject());
  EXPECT_EQ(moved_into_locked_canvas->GetLayoutObject()->Parent(),
            locked_in_canvas->GetLayoutObject());
  EXPECT_TRUE(moved_into_locked_canvas->IsInCanvasSubtree());
}

// Moving an element between a shadow host and its <slot> in either direction
// when it is the slot's only flat-tree child switches the slot between
// assigned-nodes mode and fallback mode without changing the element's
// flat-tree parent or the slot's flat-tree child list ([target] -> [target]).
// Both directions must still notify the moved node so its kIsInCanvasSubtree
// flag is updated.
TEST_P(HTMLCanvasElementTest, MoveElementBetweenShadowHostAndSlotKeepsFlag) {
  // Avoid whitespace as direct children of the shadow hosts, since whitespace
  // text nodes would be assigned to the unnamed <slot> and prevent fallback.
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <canvas content="drawable">
      <div drawable id="drawable">
        <div id="host1"><template shadowrootmode="open">
          <slot id="slot1"></slot>
        </template><div id="slotted1">
          <div id="slotted_child1"></div>
        </div></div>
        <div id="host2"><template shadowrootmode="open">
          <slot id="slot2"></slot>
        </template><div id="slotted2">
          <div id="slotted_child2"></div>
        </div></div>
        <div id="host3"><template shadowrootmode="open">
          <slot id="slot3">
            <div id="fallback1">
              <div id="fallback_child1"></div>
            </div>
          </slot>
        </template></div>
        <div id="host4"><template shadowrootmode="open">
          <slot id="slot4">
            <div id="fallback2">
              <div id="fallback_child2"></div>
            </div>
          </slot>
        </template></div>
      </div>
    </canvas>
    <div id="other"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* other = GetDocument().getElementById(AtomicString("other"));
  auto* host1 = GetDocument().getElementById(AtomicString("host1"));
  auto* slotted1 = GetDocument().getElementById(AtomicString("slotted1"));
  auto* slotted_child1 =
      GetDocument().getElementById(AtomicString("slotted_child1"));
  auto* slot1 = host1->GetShadowRoot()->getElementById(AtomicString("slot1"));

  auto* host2 = GetDocument().getElementById(AtomicString("host2"));
  auto* slotted2 = GetDocument().getElementById(AtomicString("slotted2"));
  auto* slotted_child2 =
      GetDocument().getElementById(AtomicString("slotted_child2"));
  auto* slot2 = host2->GetShadowRoot()->getElementById(AtomicString("slot2"));

  auto* host3 = GetDocument().getElementById(AtomicString("host3"));
  auto* slot3 = host3->GetShadowRoot()->getElementById(AtomicString("slot3"));
  auto* fallback1 =
      host3->GetShadowRoot()->getElementById(AtomicString("fallback1"));
  auto* fallback_child1 =
      host3->GetShadowRoot()->getElementById(AtomicString("fallback_child1"));

  auto* host4 = GetDocument().getElementById(AtomicString("host4"));
  auto* slot4 = host4->GetShadowRoot()->getElementById(AtomicString("slot4"));
  auto* fallback2 =
      host4->GetShadowRoot()->getElementById(AtomicString("fallback2"));
  auto* fallback_child2 =
      host4->GetShadowRoot()->getElementById(AtomicString("fallback_child2"));

  ASSERT_TRUE(slotted1->IsInCanvasSubtree());
  ASSERT_TRUE(slotted_child1->IsInCanvasSubtree());
  ASSERT_TRUE(slotted2->IsInCanvasSubtree());
  ASSERT_TRUE(slotted_child2->IsInCanvasSubtree());
  ASSERT_TRUE(fallback1->IsInCanvasSubtree());
  ASSERT_TRUE(fallback_child1->IsInCanvasSubtree());
  ASSERT_TRUE(fallback2->IsInCanvasSubtree());
  ASSERT_TRUE(fallback_child2->IsInCanvasSubtree());

  // 1. Assigned node -> slot fallback content (via appendChild and moveBefore),
  //    and slot fallback content -> assigned node (via appendChild and
  //    moveBefore).
  slot1->appendChild(slotted1);
  slot2->moveBefore(slotted2, nullptr, ASSERT_NO_EXCEPTION);
  host3->appendChild(fallback1);
  host4->moveBefore(fallback2, nullptr, ASSERT_NO_EXCEPTION);

  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(slotted1->IsInCanvasSubtree());
  EXPECT_TRUE(slotted_child1->IsInCanvasSubtree());
  EXPECT_TRUE(slotted2->IsInCanvasSubtree());
  EXPECT_TRUE(slotted_child2->IsInCanvasSubtree());
  EXPECT_TRUE(fallback1->IsInCanvasSubtree());
  EXPECT_TRUE(fallback_child1->IsInCanvasSubtree());
  EXPECT_TRUE(fallback2->IsInCanvasSubtree());
  EXPECT_TRUE(fallback_child2->IsInCanvasSubtree());

  // 2. Move each element back in the opposite direction.
  host1->appendChild(slotted1);
  host2->moveBefore(slotted2, nullptr, ASSERT_NO_EXCEPTION);
  slot3->appendChild(fallback1);
  slot4->moveBefore(fallback2, nullptr, ASSERT_NO_EXCEPTION);

  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(slotted1->IsInCanvasSubtree());
  EXPECT_TRUE(slotted_child1->IsInCanvasSubtree());
  EXPECT_TRUE(slotted2->IsInCanvasSubtree());
  EXPECT_TRUE(slotted_child2->IsInCanvasSubtree());
  EXPECT_TRUE(fallback1->IsInCanvasSubtree());
  EXPECT_TRUE(fallback_child1->IsInCanvasSubtree());
  EXPECT_TRUE(fallback2->IsInCanvasSubtree());
  EXPECT_TRUE(fallback_child2->IsInCanvasSubtree());

  // 3. Detour an assigned node through an unrelated parent and back into the
  //    same shadow host in a single task (via appendChild and moveBefore).
  other->appendChild(slotted1);
  EXPECT_FALSE(slotted1->IsInCanvasSubtree());
  EXPECT_FALSE(slotted_child1->IsInCanvasSubtree());
  host1->appendChild(slotted1);

  other->moveBefore(slotted2, nullptr, ASSERT_NO_EXCEPTION);
  EXPECT_FALSE(slotted2->IsInCanvasSubtree());
  EXPECT_FALSE(slotted_child2->IsInCanvasSubtree());
  host2->moveBefore(slotted2, nullptr, ASSERT_NO_EXCEPTION);

  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(slotted1->IsInCanvasSubtree());
  EXPECT_TRUE(slotted_child1->IsInCanvasSubtree());
  EXPECT_TRUE(slotted2->IsInCanvasSubtree());
  EXPECT_TRUE(slotted_child2->IsInCanvasSubtree());
}

// Moving a focused <input type=date> with no suggested value into a canvas
// subtree must not rebuild its fields, so slot assignment recalc does not move
// focus or run script.
TEST_P(HTMLCanvasElementTest, SlotIntoCanvasWithoutSuggestedValueKeepsFocus) {
  class FocusChangeCounter final : public GarbageCollected<FocusChangeCounter>,
                                   public FocusedElementChangeObserver {
   public:
    void DidChangeFocus() override { ++count_; }
    int Count() const { return count_; }

   private:
    int count_ = 0;
  };

  ScopedCanvasDrawElementForTest forced_canvas_draw_element_feature(true);
  GetPage().GetFocusController().SetActive(true);
  GetPage().GetFocusController().SetFocused(true);

  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(
      "<div id=\"host\">"
      "<template shadowrootmode=\"open\">"
      "<slot name=\"outside\"></slot>"
      "<canvas content=\"drawable\"><slot id=\"inside\" name=\"inside\">"
      "</slot></canvas>"
      "</template>"
      "<input id=\"d\" type=\"date\" value=\"2001-02-03\" slot=\"outside\">"
      "</div>");
  UpdateAllLifecyclePhasesForTest();

  auto* host = GetDocument().getElementById(AtomicString("host"));
  auto* date =
      To<HTMLInputElement>(GetDocument().getElementById(AtomicString("d")));
  auto* inside = To<HTMLSlotElement>(
      host->GetShadowRoot()->getElementById(AtomicString("inside")));
  date->Focus();
  Element* focused = GetDocument().FocusedElement();
  ASSERT_TRUE(focused);
  EXPECT_FALSE(date->IsInCanvasSubtree());
  // Make the date field layout stale, as in date.value = date.value;
  // date.defaultValue = '2003-04-05'. Without this, DateTimeEditElement::
  // GetLayout() returns early and would not move focus even without the fix.
  date->SetValue(date->Value());
  date->setAttribute(html_names::kValueAttr, AtomicString("2003-04-05"));

  auto* counter = MakeGarbageCollected<FocusChangeCounter>();
  GetDocument().AddFocusedElementChangeObserver(counter);

  date->setAttribute(html_names::kSlotAttr, AtomicString("inside"));
  inside->AssignedNodes();

  EXPECT_TRUE(date->IsInCanvasSubtree());
  EXPECT_EQ(0, counter->Count());
  EXPECT_EQ(focused, GetDocument().FocusedElement());
}

// Regression test for crbug.com/573335176. Moving a focused <input type=date>
// that shows an autofill preview into a canvas subtree clears the preview,
// which rebuilds the fields and makes slot assignment recalc dispatch a blur.
// A handler
// that re-enters recalc through assignedNodes() must bail out, so the slot it
// adds has no assigned nodes until the next recalc. This checks the re-entrancy
// guard directly instead of relying on the freed memory read crashing.
TEST_P(HTMLCanvasElementTest, ReentrantSlotRecalcDuringDidRecalcAssignedNodes) {
#if DCHECK_IS_ON()
  // Reaching this path trips a separate, pre-existing DCHECK:
  // RecalcAssignment() holds a FlatTreeTraversalForbiddenScope while the date
  // field dispatches focus and blur. See crbug.com/574469802.
  GTEST_SKIP() << "Blocked by a pre-existing DCHECK in Element::Focus()";
#else
  class ReentrantRecalcObserver final
      : public GarbageCollected<ReentrantRecalcObserver>,
        public FocusedElementChangeObserver {
   public:
    explicit ReentrantRecalcObserver(ShadowRoot* shadow_root, Element* spare)
        : shadow_root_(shadow_root), spare_(spare) {}

    void DidChangeFocus() override {
      if (invoked_) {
        return;
      }
      invoked_ = true;
      // Records that the blur really was dispatched from inside
      // SlotAssignment::RecalcAssignment(), so this test cannot silently stop
      // covering the re-entrant path.
      reentrant_ = shadow_root_->GetDocument().IsInSlotAssignmentRecalc();

      // Add a slot and move a light child into it so the assignment is dirty,
      // then re-enter recalc through assignedNodes(). Without the fix this
      // nested recalc rebuilds slots_ (freeing the buffer the outer loop is
      // iterating) and assigns |spare_| to the new slot. With the fix the
      // re-entrant recalc bails, so the new slot has no assigned nodes yet.
      auto* extra =
          MakeGarbageCollected<HTMLSlotElement>(shadow_root_->GetDocument());
      extra->setAttribute(html_names::kNameAttr, AtomicString("extra"));
      shadow_root_->AppendChild(extra);
      spare_->setAttribute(html_names::kSlotAttr, AtomicString("extra"));
      assigned_in_handler_ = extra->AssignedNodes().size();
    }

    bool Invoked() const { return invoked_; }
    bool Reentrant() const { return reentrant_; }
    wtf_size_t AssignedInHandler() const { return assigned_in_handler_; }

    void Trace(Visitor* visitor) const override {
      visitor->Trace(shadow_root_);
      visitor->Trace(spare_);
      FocusedElementChangeObserver::Trace(visitor);
    }

   private:
    Member<ShadowRoot> shadow_root_;
    Member<Element> spare_;
    bool invoked_ = false;
    bool reentrant_ = false;
    wtf_size_t assigned_in_handler_ = 0;
  };

  ScopedCanvasDrawElementForTest forced_canvas_draw_element_feature(true);
  GetDocument().GetSettings()->SetScriptEnabled(true);
  GetPage().GetFocusController().SetActive(true);
  GetPage().GetFocusController().SetFocused(true);

  // The <input> starts in the second slot and is moved to the first, so the
  // re-entrant recalc happens while the outer DidRecalcAssignedNodes() loop is
  // still running. No filler slots are needed because the test asserts the
  // re-entrancy behavior rather than relying on a freed-buffer read crashing.
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(
      "<canvas id=\"cv\" content=\"drawable\"><div id=\"host\">"
      "<template shadowrootmode=\"open\">"
      "<slot id=\"s1\" name=\"first\"></slot>"
      "<slot id=\"s2\" name=\"second\"></slot>"
      "</template>"
      "<input id=\"d\" type=\"date\" value=\"2001-02-03\" slot=\"second\">"
      "<span id=\"spare\" slot=\"unslotted\"></span>"
      "</div></canvas>");
  UpdateAllLifecyclePhasesForTest();

  auto* host = GetDocument().getElementById(AtomicString("host"));
  auto* date =
      To<HTMLInputElement>(GetDocument().getElementById(AtomicString("d")));
  auto* shadow_root = host->GetShadowRoot();
  auto* s1 =
      To<HTMLSlotElement>(shadow_root->getElementById(AtomicString("s1")));

  s1->AssignedNodes();
  date->SetValue("2001-02-04");
  // Clear the bit on the <input> only, so that re-slotting it flips the bit
  // back on and clears the suggested value, which rebuilds the date fields.
  // The slots themselves stay in the canvas subtree.
  date->SetIsInCanvasSubtree(false);
  date->SetSuggestedValue("2005-06-07");
  ASSERT_FALSE(date->SuggestedValue().IsNull());
  date->Focus();
  date->setAttribute(html_names::kValueAttr, AtomicString("2003-04-05"));

  auto* observer = MakeGarbageCollected<ReentrantRecalcObserver>(
      shadow_root, GetDocument().getElementById(AtomicString("spare")));
  GetDocument().AddFocusedElementChangeObserver(observer);

  // Moving the <input> to the first slot re-assigns slots and dispatches the
  // blur from inside the DidRecalcAssignedNodes() loop.
  date->setAttribute(html_names::kSlotAttr, AtomicString("first"));
  s1->AssignedNodes();

  ASSERT_TRUE(observer->Invoked());
  EXPECT_TRUE(observer->Reentrant());
  EXPECT_TRUE(date->SuggestedValue().IsNull());
  // The re-entrant recalc must have bailed out instead of rebuilding slots_,
  // so the slot added during the handler has no assigned nodes yet.
  EXPECT_EQ(0u, observer->AssignedInHandler());

  // The deferred recalc is picked up here and produces the correct assignment.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(date->AssignedSlot(), s1);
#endif  // DCHECK_IS_ON()
}

TEST_P(HTMLCanvasElementTest, MoveBeforeOutOfCanvasIntoShadowDom) {
  ScopedCanvasDrawElementForTest forced_canvas_draw_element_feature(true);
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <canvas id="canvas" content="drawable">
      <div id="draw" drawable>
        <div id="item1">Item 1</div>
        <div id="item2">Item 2</div>
        <div id="item3">Item 3</div>
      </div>
      <div id="canvas_host">
        <template shadowrootmode="open"><slot id="canvas_slot"></slot></template>
      </div>
      <div id="canvas_roundtrip_host"><template shadowrootmode="open"><slot id="canvas_roundtrip_slot"></slot></template><div id="item5">Item 5</div></div>
    </canvas>
    <div id="shadow_host">
      <template shadowrootmode="open"></template>
    </div>
    <div id="slotless_host">
      <template shadowrootmode="open"><div>Shadow</div></template>
    </div>
    <div id="slotted_host">
      <template shadowrootmode="open"><slot id="active_slot"></slot></template>
      <span>Assigned</span>
    </div>
    <div id="item4">Item 4</div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* draw = GetDocument().getElementById(AtomicString("draw"));
  auto* canvas_host = GetDocument().getElementById(AtomicString("canvas_host"));
  auto* canvas_slot =
      canvas_host->GetShadowRoot()->getElementById(AtomicString("canvas_slot"));
  auto* canvas_roundtrip_host =
      GetDocument().getElementById(AtomicString("canvas_roundtrip_host"));
  auto* canvas_roundtrip_slot =
      canvas_roundtrip_host->GetShadowRoot()->getElementById(
          AtomicString("canvas_roundtrip_slot"));
  auto* shadow_host = GetDocument().getElementById(AtomicString("shadow_host"));
  auto* slotless_host =
      GetDocument().getElementById(AtomicString("slotless_host"));
  auto* active_slot = GetDocument()
                          .getElementById(AtomicString("slotted_host"))
                          ->GetShadowRoot()
                          ->getElementById(AtomicString("active_slot"));
  auto* item1 = GetDocument().getElementById(AtomicString("item1"));
  auto* item2 = GetDocument().getElementById(AtomicString("item2"));
  auto* item3 = GetDocument().getElementById(AtomicString("item3"));
  auto* item4 = GetDocument().getElementById(AtomicString("item4"));
  auto* item5 = GetDocument().getElementById(AtomicString("item5"));

  EXPECT_TRUE(item1->IsInCanvasSubtree());
  EXPECT_TRUE(item2->IsInCanvasSubtree());
  EXPECT_TRUE(item3->IsInCanvasSubtree());
  EXPECT_FALSE(item4->IsInCanvasSubtree());
  EXPECT_TRUE(item5->IsInCanvasSubtree());

  // 1. moveBefore out of canvas into a ShadowRoot (crbug.com/575200203).
  shadow_host->GetShadowRoot()->moveBefore(item1, nullptr, ASSERT_NO_EXCEPTION);
  // 2. moveBefore out of canvas into a slotless shadow host
  // (crbug.com/576136338, crbug.com/575200203).
  slotless_host->moveBefore(item2, nullptr, ASSERT_NO_EXCEPTION);
  // 3. moveBefore out of canvas into a <slot> with assigned nodes
  // (crbug.com/576136338).
  active_slot->moveBefore(item3, nullptr, ASSERT_NO_EXCEPTION);
  // 4. moveBefore into a canvas <slot> while a host child is pending assignment
  // (crbug.com/577332970).
  canvas_host->AppendChild(
      GetDocument().CreateRawElement(html_names::kSpanTag));
  canvas_slot->moveBefore(item4, nullptr, ASSERT_NO_EXCEPTION);
  // 5. moveBefore a slotted canvas child out of the canvas and back into its
  // canvas shadow host in the same task.
  shadow_host->moveBefore(item5, nullptr, ASSERT_NO_EXCEPTION);
  canvas_roundtrip_host->moveBefore(item5, nullptr, ASSERT_NO_EXCEPTION);

  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(item1->IsInCanvasSubtree());
  ASSERT_TRUE(item1->GetLayoutObject());
  EXPECT_EQ(item1->GetLayoutObject()->Parent(), shadow_host->GetLayoutObject());
  EXPECT_NE(item1->GetLayoutObject()->Parent(), draw->GetLayoutObject());

  EXPECT_FALSE(item2->IsInCanvasSubtree());
  EXPECT_FALSE(item2->GetLayoutObject());

  EXPECT_FALSE(item3->IsInCanvasSubtree());
  EXPECT_FALSE(item3->GetLayoutObject());

  EXPECT_FALSE(item4->IsInCanvasSubtree());
  EXPECT_FALSE(item4->GetLayoutObject());

  EXPECT_TRUE(item5->IsInCanvasSubtree());
  EXPECT_TRUE(item5->GetLayoutObject());

  // 6. moveBefore a slotted canvas child directly into its <slot> as fallback.
  canvas_roundtrip_slot->moveBefore(item5, nullptr, ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(item5->IsInCanvasSubtree());
  EXPECT_TRUE(item5->GetLayoutObject());
}

}  // namespace blink
