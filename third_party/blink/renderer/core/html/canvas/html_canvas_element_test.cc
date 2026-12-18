// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/canvas/html_canvas_element.h"

#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/test/bind.h"
#include "build/build_config.h"
#include "build/buildflag.h"
#include "cc/paint/paint_op.h"
#include "cc/test/paint_op_matchers.h"
#include "components/viz/test/test_context_provider.h"
#include "components/viz/test/test_raster_interface.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/abseil-cpp/absl/status/status.h"
#include "third_party/blink/renderer/bindings/core/v8/script_evaluation_result.h"
#include "third_party/blink/renderer/bindings/core/v8/script_function.h"
#include "third_party/blink/renderer/core/css/properties/longhands.h"
#include "third_party/blink/renderer/core/dom/dom_implementation.h"
#include "third_party/blink/renderer/core/dom/focused_element_change_observer.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/dom/slot_assignment_engine.h"
#include "third_party/blink/renderer/core/dom/slot_assignment_recalc_in_progress_scope.h"
#include "third_party/blink/renderer/core/html/canvas/canvas_draw_listener.h"
#include "third_party/blink/renderer/core/html/canvas/canvas_rendering_context.h"
#include "third_party/blink/renderer/core/html/canvas/recording_test_utils.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/html/forms/html_select_element.h"
#include "third_party/blink/renderer/core/html/forms/html_text_area_element.h"
#include "third_party/blink/renderer/core/html/html_slot_element.h"
#include "third_party/blink/renderer/core/offscreencanvas/offscreen_canvas.h"
#include "third_party/blink/renderer/core/page/focus_controller.h"
#include "third_party/blink/renderer/core/page/page_animator.h"
#include "third_party/blink/renderer/core/paint/paint_layer.h"
#include "third_party/blink/renderer/core/script/classic_script.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"
#include "third_party/blink/renderer/core/workers/worker_thread_test_helper.h"
#include "third_party/blink/renderer/platform/graphics/static_bitmap_image_to_video_frame_copier.h"
#include "third_party/blink/renderer/platform/graphics/test/gpu_compositing_test_platform.h"
#include "third_party/blink/renderer/platform/graphics/test/gpu_test_utils.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/scheduler/public/post_cross_thread_task.h"
#include "third_party/blink/renderer/platform/testing/paint_test_configurations.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"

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

  void AppendScript(const String& script_text) {
    Element* script = GetDocument().CreateRawElement(html_names::kScriptTag);
    script->setTextContent(script_text);
    GetDocument().body()->appendChild(script);
  }

  void FlushCompositorTasks() {
    // `AppendScript()` executes synchronously outside of a message-loop task,
    // so `CanvasPerformanceMonitor::DidProcessTask()` does not run to reset
    // its per-task state. Reset it before running a `RunLoop` so the next
    // task's `WillProcessTask()` does not assert.
    CanvasRenderingContext::GetCanvasPerformanceMonitor().ResetForTesting();
    base::RunLoop run_loop;
    GetDocument()
        .GetExecutionContext()
        ->GetAgentGroupSchedulerCompositorTaskRunner()
        ->PostTask(FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }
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

  auto* canvas = To<HTMLCanvasElement>(GetElementById("c"));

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

  auto* canvas = To<HTMLCanvasElement>(GetElementById("c"));

  cc::PaintFlags fill_flags = FillFlags();
  fill_flags.setColor(SkColors::kBlue);
  EXPECT_THAT(
      canvas->RenderingContext()->GetLastRecording(),
      Optional(RecordedOpsAre(
          PaintOpEq<DrawRectOp>(SkRect::MakeXYWH(0, 0, 10, 20),
                                ClearRectFlags()),
          PaintOpEq<DrawRectOp>(SkRect::MakeXYWH(0, 0, 5, 5), fill_flags))));
}

TEST_P(HTMLCanvasElementTest, ContextCreationErrorReentrancyPreservesContext) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  // Enable printing so that flushes preserve the last recording.
  GetDocument().SetPrinting(Document::kBeforePrinting);
  SetBodyInnerHTML("<canvas id='c' width='10' height='20'></canvas>");

  Element* script = GetDocument().CreateRawElement(html_names::kScriptTag);
  script->setTextContent(R"JS(
    var canvas = document.getElementById('c');
    var ctx1 = null;
    canvas.addEventListener('webglcontextcreationerror', function() {
      ctx1 = canvas.getContext('2d');
      ctx1.fillStyle = 'red';
      ctx1.fillRect(0, 0, 10, 10);
      ctx1.getImageData(0, 0, 1, 1);  // Force a frame to be rendered.
    });
    var gl = canvas.getContext('webgl');
    var ctx2 = canvas.getContext('2d');
    canvas.width = 10;
    if (gl === null && ctx1 !== null && ctx1 === ctx2) {
      ctx1.fillStyle = 'blue';
      ctx1.fillRect(0, 0, 5, 5);
    }
  )JS");
  GetDocument().body()->appendChild(script);
  RunDocumentLifecycle();

  auto* canvas = To<HTMLCanvasElement>(GetElementById("c"));
  ASSERT_NE(canvas->RenderingContext(), nullptr);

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
  auto* canvas = To<HTMLCanvasElement>(GetElementById("canvas"));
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
  auto* canvas = To<HTMLCanvasElement>(GetElementById("canvas"));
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
  GetPage().SetDoesCompositeForTesting(true);

  SetBodyInnerHTML("<canvas id='canvas' width='10px' height='10px'></canvas>");
  auto* canvas = To<HTMLCanvasElement>(GetElementById("canvas"));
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
  auto* canvas = To<HTMLCanvasElement>(GetElementById("canvas"));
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

TEST_P(HTMLCanvasElementTest, IsInCanvasSubtreeInIframe) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  SetBodyInnerHTML(R"HTML(
    <div id="div"></div>
    <canvas id="canvas" content="drawable">
      <iframe id="iframe"></iframe>
    </canvas>
  )HTML");
  SetChildFrameHTML(R"HTML(
    <div id="inner_div"></div>
    <canvas id="inner_canvas"></canvas>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  auto* div = GetElementById("div");
  auto* canvas = GetElementById("canvas");
  auto* iframe = GetElementById("iframe");
  auto* inner_div = ChildDocument().getElementById(AtomicString("inner_div"));
  auto* inner_canvas =
      ChildDocument().getElementById(AtomicString("inner_canvas"));

  EXPECT_TRUE(iframe->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(inner_div->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(inner_canvas->HasInCanvasSubtreeStyle());

  GetDocument().SetStatePreservingAtomicMove(
      *iframe, Document::AtomicMoveType::kSameTree);
  div->AppendChild(iframe);
  GetDocument().ClearStatePreservingAtomicMove();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(iframe->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(inner_div->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(inner_canvas->HasInCanvasSubtreeStyle());

  GetDocument().SetStatePreservingAtomicMove(
      *iframe, Document::AtomicMoveType::kSameTree);
  canvas->AppendChild(iframe);
  GetDocument().ClearStatePreservingAtomicMove();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(iframe->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(inner_div->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(inner_canvas->HasInCanvasSubtreeStyle());

  auto* detached_div = ChildDocument().CreateRawElement(html_names::kDivTag);
  EXPECT_FALSE(detached_div->HasInCanvasSubtreeStyle());

  auto* fragment = ChildDocument().createDocumentFragment();
  auto* fragment_div = ChildDocument().CreateRawElement(html_names::kDivTag);
  fragment->AppendChild(fragment_div);
  EXPECT_FALSE(fragment_div->HasInCanvasSubtreeStyle());
}

TEST_P(HTMLCanvasElementTest, IsInCanvasSubtreeInShadowInIframe) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  SetBodyInnerHTML(R"HTML(
    <div id="div"></div>
    <canvas id="canvas" content="drawable">
      <iframe id="iframe"></iframe>
    </canvas>
  )HTML");
  SetChildFrameHTML(R"HTML(
    <div id="host"></div>
  )HTML");
  auto* div = GetElementById("div");
  auto* canvas = GetElementById("canvas");
  auto* iframe = GetElementById("iframe");
  auto* host = ChildDocument().getElementById(AtomicString("host"));
  ShadowRoot& shadow_root =
      host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow_root.SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id="inner_div"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* inner_div = shadow_root.getElementById(AtomicString("inner_div"));

  EXPECT_TRUE(iframe->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(host->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(inner_div->HasInCanvasSubtreeStyle());

  // Move iframe out of canvas.
  GetDocument().SetStatePreservingAtomicMove(
      *iframe, Document::AtomicMoveType::kSameTree);
  div->AppendChild(iframe);
  GetDocument().ClearStatePreservingAtomicMove();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(iframe->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(host->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(inner_div->HasInCanvasSubtreeStyle());

  // Move iframe back into canvas.
  GetDocument().SetStatePreservingAtomicMove(
      *iframe, Document::AtomicMoveType::kSameTree);
  canvas->AppendChild(iframe);
  GetDocument().ClearStatePreservingAtomicMove();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(iframe->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(host->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(inner_div->HasInCanvasSubtreeStyle());
}

TEST_P(HTMLCanvasElementTest, IsInCanvasSubtreeInNestedShadowInIframe) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  SetBodyInnerHTML(R"HTML(
    <div id="div"></div>
    <canvas id="canvas" content="drawable">
      <iframe id="iframe"></iframe>
    </canvas>
  )HTML");
  SetChildFrameHTML(R"HTML(
    <div id="host1"></div>
  )HTML");
  auto* div = GetElementById("div");
  auto* canvas = GetElementById("canvas");
  auto* iframe = GetElementById("iframe");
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

  EXPECT_TRUE(iframe->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(host1->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(host2->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(inner_div->HasInCanvasSubtreeStyle());

  // Move iframe out of canvas.
  GetDocument().SetStatePreservingAtomicMove(
      *iframe, Document::AtomicMoveType::kSameTree);
  div->AppendChild(iframe);
  GetDocument().ClearStatePreservingAtomicMove();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(iframe->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(host1->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(host2->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(inner_div->HasInCanvasSubtreeStyle());

  // Move iframe back into canvas.
  GetDocument().SetStatePreservingAtomicMove(
      *iframe, Document::AtomicMoveType::kSameTree);
  canvas->AppendChild(iframe);
  GetDocument().ClearStatePreservingAtomicMove();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(iframe->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(host1->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(host2->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(inner_div->HasInCanvasSubtreeStyle());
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

TEST_P(HTMLCanvasElementTest, IsInCanvasSubtree) {
  SetBodyInnerHTML(R"HTML(
    <div id=div></div>
    <canvas id=canvas>
      <div id=nested_div></div>
      <div id=display_none style="display: none">
        <div id=display_none_child></div>
      </div>
      <canvas id=nested_canvas></canvas>
      <input id=nested_input>
    </canvas>
  )HTML");
  auto* div = GetElementById("div");
  EXPECT_FALSE(div->HasInCanvasSubtreeStyle());
  auto* canvas = GetElementById("canvas");
  EXPECT_FALSE(canvas->HasInCanvasSubtreeStyle());
  auto* nested_div = GetElementById("nested_div");
  EXPECT_TRUE(nested_div->HasInCanvasSubtreeStyle());
  auto* display_none = GetElementById("display_none");
  auto* display_none_child = GetElementById("display_none_child");
  EXPECT_FALSE(display_none->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(display_none_child->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(display_none_child->EnsureComputedStyle()->IsInCanvasSubtree());
  EXPECT_TRUE(display_none->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(display_none_child->HasInCanvasSubtreeStyle());
  auto* nested_canvas = GetElementById("nested_canvas");
  EXPECT_TRUE(nested_canvas->HasInCanvasSubtreeStyle());
  auto* nested_input = GetElementById("nested_input");
  EXPECT_TRUE(nested_input->HasInCanvasSubtreeStyle());
  auto* nested_input_shadow =
      To<Element>(nested_input->UserAgentShadowRoot()->firstChild());
  EXPECT_TRUE(nested_input_shadow->HasInCanvasSubtreeStyle());

  // Check `IsInCanvasSubtree` after a dynamic change where the nested
  // elements are individually moved out of the canvas subtree.
  div->appendChild(nested_div);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(nested_div->HasInCanvasSubtreeStyle());
  div->appendChild(nested_canvas);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(nested_canvas->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(nested_input->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(nested_input_shadow->HasInCanvasSubtreeStyle());
  div->appendChild(nested_input);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(nested_input->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(nested_input_shadow->HasInCanvasSubtreeStyle());

  // Check `IsInCanvasSubtree` after a dynamic change where an
  // entire subtree is moved under canvas.
  canvas->appendChild(div);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(nested_div->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(nested_canvas->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(nested_input->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(nested_input_shadow->HasInCanvasSubtreeStyle());
}

TEST_P(HTMLCanvasElementTest, IsInCanvasSubtreeSlotted) {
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

  auto* slotted = GetElementById("slotted");
  EXPECT_TRUE(slotted->HasInCanvasSubtreeStyle());

  auto* slotted_child = GetElementById("slotchild");
  EXPECT_TRUE(slotted_child->HasInCanvasSubtreeStyle());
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

  auto* host = GetElementById("slotHost");
  auto* target = host->GetShadowRoot()->getElementById(AtomicString("target"));
  auto* slotted = GetElementById("slotted");
  auto* slotchild = GetElementById("slotchild");
  auto* unassigned = GetElementById("unassigned");

  EXPECT_FALSE(target->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(slotted->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(slotchild->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(unassigned->HasInCanvasSubtreeStyle());

  // Removing the slotted child activates fallback content in the flat tree.
  slotted->remove();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(target->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(slotted->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(slotchild->HasInCanvasSubtreeStyle());

  // Adding the slotted child back deactivates fallback content.
  host->appendChild(slotted);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(target->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(slotted->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(slotchild->HasInCanvasSubtreeStyle());
}

TEST_P(HTMLCanvasElementTest, InCanvasSubtreeUnslottedInIframe) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  SetBodyInnerHTML(R"HTML(
    <canvas id="canvas" content="drawable">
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

  ASSERT_TRUE(ChildDocument().GetFrame()->IsInCanvasSubtree());
  EXPECT_TRUE(host->HasInCanvasSubtreeStyle());
  auto* unassigned = ChildDocument().getElementById(AtomicString("unassigned"));
  EXPECT_FALSE(unassigned->HasInCanvasSubtreeStyle());
}

TEST_P(HTMLCanvasElementTest, ContentDrawableInvalidation) {
  SetBodyInnerHTML(R"HTML(<canvas id=canvas></canvas>)HTML");
  auto* canvas = To<HTMLCanvasElement>(GetElementById("canvas"));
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
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <canvas id="c1">
      <div id="host">
        <template shadowrootmode="open">
          <slot id="slot"></slot>
        </template>
        <div id="child">Child</div>
        <div id="child2">Child 2</div>
      </div>
    </canvas>
    <canvas id="c2"></canvas>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* host = GetElementById("host");
  auto* child = GetElementById("child");
  auto* c2 = To<HTMLCanvasElement>(GetElementById("c2"));

  EXPECT_TRUE(child->HasInCanvasSubtreeStyle());
  child->remove();
  c2->appendChild(child);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(child->HasInCanvasSubtreeStyle());
  host->remove();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(child->HasInCanvasSubtreeStyle());
}

TEST_P(HTMLCanvasElementTest, AppendHostWithUnslottedChildToCanvas) {
  SetBodyInnerHTML(R"HTML(
    <canvas id="c"></canvas>
  )HTML");
  auto* c = To<HTMLCanvasElement>(GetElementById("c"));
  auto* host = GetDocument().CreateRawElement(html_names::kDivTag);
  host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  auto* child = GetDocument().CreateRawElement(html_names::kDivTag);
  host->appendChild(child);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(child->HasInCanvasSubtreeStyle());

  c->appendChild(host);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(host->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(child->HasInCanvasSubtreeStyle());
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

  auto* host = GetElementById("host");
  auto* child = GetElementById("child");
  auto* grandchild = GetElementById("grandchild");
  auto* c = To<HTMLCanvasElement>(GetElementById("c"));

  EXPECT_FALSE(host->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(child->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(grandchild->HasInCanvasSubtreeStyle());

  c->appendChild(host);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(host->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(child->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(grandchild->HasInCanvasSubtreeStyle());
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

  auto* host = GetElementById("host");
  EXPECT_FALSE(host->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(
      host->GetPseudoElement(kPseudoIdAfter)->HasInCanvasSubtreeStyle());
  GetElementById("c")->appendChild(host);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(host->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(
      host->GetPseudoElement(kPseudoIdAfter)->HasInCanvasSubtreeStyle());
}

TEST_P(HTMLCanvasElementTest, TopLayerRemovalInvalidatesSubtreeAcrossFrames) {
  SetBodyInnerHTML(R"HTML(
    <style>
      [popover] {
        display: block !important;
      }
    </style>
    <canvas id="canvas" content="drawable">
      <div id="drawable" drawable>
        <div id="popover" popover="manual">
          <div id="child"></div>
          <iframe id="iframe"></iframe>
        </div>
      </div>
    </canvas>
  )HTML");
  SetChildFrameHTML(R"HTML(
    <div id="inner_target">Hello</div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* popover = To<HTMLElement>(GetElementById("popover"));
  auto* child = GetElementById("child");
  auto* iframe = GetElementById("iframe");
  auto* inner_target =
      ChildDocument().getElementById(AtomicString("inner_target"));

  popover->ShowPopoverInternal(nullptr, nullptr);
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(popover->IsInTopLayer());

  EXPECT_FALSE(
      popover->GetLayoutObject()->SubtreeShouldDoFullPaintInvalidation());
  EXPECT_FALSE(
      child->GetLayoutObject()->SubtreeShouldDoFullPaintInvalidation());
  EXPECT_FALSE(child->GetLayoutObject()->NeedsPaintPropertyUpdate());
  EXPECT_FALSE(
      iframe->GetLayoutObject()->SubtreeShouldDoFullPaintInvalidation());
  EXPECT_FALSE(iframe->GetLayoutObject()->NeedsPaintPropertyUpdate());
  EXPECT_FALSE(
      ChildDocument().GetLayoutView()->SubtreeShouldDoFullPaintInvalidation());
  EXPECT_FALSE(ChildDocument().GetLayoutView()->NeedsPaintPropertyUpdate());
  EXPECT_FALSE(
      inner_target->GetLayoutObject()->SubtreeShouldDoFullPaintInvalidation());
  EXPECT_FALSE(inner_target->GetLayoutObject()->NeedsPaintPropertyUpdate());

  popover->HidePopoverInternal(
      /*invoker=*/nullptr, HidePopoverFocusBehavior::kNone,
      HidePopoverTransitionBehavior::kNoEventsNoWaiting,
      /*exception_state=*/nullptr);
  GetDocument().UpdateStyleAndLayoutTree();
  ASSERT_FALSE(popover->IsInTopLayer());

  EXPECT_TRUE(popover->GetLayoutObject()->ShouldDoFullPaintInvalidation());
  EXPECT_TRUE(popover->GetLayoutObject()->NeedsPaintPropertyUpdate());
  EXPECT_TRUE(child->GetLayoutObject()->ShouldDoFullPaintInvalidation());
  EXPECT_TRUE(child->GetLayoutObject()->NeedsPaintPropertyUpdate());
  EXPECT_TRUE(iframe->GetLayoutObject()->ShouldDoFullPaintInvalidation());
  EXPECT_TRUE(iframe->GetLayoutObject()->NeedsPaintPropertyUpdate());
  EXPECT_TRUE(
      ChildDocument().GetLayoutView()->SubtreeShouldDoFullPaintInvalidation());
  EXPECT_TRUE(ChildDocument().GetLayoutView()->NeedsPaintPropertyUpdate());
}

TEST_P(HTMLCanvasElementTest, SlotReassignmentInvalidatesVisitedLinkStyle) {
  ScopedCanvasDrawElementForTest forced_canvas_draw_element_feature(true);
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <div id="host">
      <template shadowrootmode="open">
        <div>
          <slot name="outside"></slot>
        </div>
        <canvas content="drawable">
          <div drawable>
            <slot name="inside"></slot>
          </div>
        </canvas>
      </template>
      <div id="payload" slot="outside">
        <a id="link" href=""><span id="child">Link</span></a>
        <svg><a id="svg_link" href=""><rect width="10" height="10"/></a></svg>
      </div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* payload = GetElementById("payload");
  auto* link = GetElementById("link");
  auto* child = GetElementById("child");
  auto* svg_link = GetElementById("svg_link");

  EXPECT_FALSE(link->HasInCanvasSubtreeStyle());
  EXPECT_EQ(link->GetComputedStyle()->InsideLink(),
            EInsideLink::kInsideVisitedLink);
  EXPECT_EQ(child->GetComputedStyle()->InsideLink(),
            EInsideLink::kInsideVisitedLink);
  EXPECT_EQ(svg_link->GetComputedStyle()->InsideLink(),
            EInsideLink::kInsideVisitedLink);

  payload->setAttribute(html_names::kSlotAttr, AtomicString("inside"));
  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(link->HasInCanvasSubtreeStyle());
  EXPECT_EQ(link->GetComputedStyle()->InsideLink(),
            EInsideLink::kInsideUnvisitedLink);
  EXPECT_EQ(child->GetComputedStyle()->InsideLink(),
            EInsideLink::kInsideUnvisitedLink);
  EXPECT_EQ(svg_link->GetComputedStyle()->InsideLink(),
            EInsideLink::kInsideUnvisitedLink);

  payload->setAttribute(html_names::kSlotAttr, AtomicString("outside"));
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(link->HasInCanvasSubtreeStyle());
  EXPECT_EQ(link->GetComputedStyle()->InsideLink(),
            EInsideLink::kInsideVisitedLink);
  EXPECT_EQ(child->GetComputedStyle()->InsideLink(),
            EInsideLink::kInsideVisitedLink);
  EXPECT_EQ(svg_link->GetComputedStyle()->InsideLink(),
            EInsideLink::kInsideVisitedLink);
}

TEST_P(HTMLCanvasElementTest, RemoveAndReinsertSlottedElementToSameHost) {
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <div id="host1">
      <template shadowrootmode="open">
        <canvas content="drawable">
          <slot></slot>
        </canvas>
      </template>
      <div id="slotted1">
        <div id="child1"></div>
      </div>
    </div>
    <canvas content="drawable">
      <div id="host2">
        <template shadowrootmode="open">
          <slot></slot>
        </template>
        <div id="slotted2">
          <div id="child2"></div>
        </div>
      </div>
    </canvas>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* host1 = GetElementById("host1");
  auto* slotted1 = GetElementById("slotted1");
  auto* child1 = GetElementById("child1");
  auto* host2 = GetElementById("host2");
  auto* slotted2 = GetElementById("slotted2");
  auto* child2 = GetElementById("child2");

  EXPECT_TRUE(slotted1->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(child1->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(slotted2->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(child2->HasInCanvasSubtreeStyle());

  // Remove and reinsert into the same shadow host without an intermediate
  // slot assignment recalc. Removal clears FlatTreeNodeData so the element
  // does not inherit a stale assigned_slot_ on reinsertion; lifecycle slot
  // recalc re-assigns it and restores HasInCanvasSubtreeStyle().
  slotted1->remove();
  EXPECT_FALSE(slotted1->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(child1->HasInCanvasSubtreeStyle());
  host1->appendChild(slotted1);
  EXPECT_FALSE(slotted1->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(child1->HasInCanvasSubtreeStyle());

  slotted2->remove();
  EXPECT_FALSE(slotted2->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(child2->HasInCanvasSubtreeStyle());
  host2->appendChild(slotted2);
  EXPECT_FALSE(slotted2->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(child2->HasInCanvasSubtreeStyle());

  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(slotted1->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(child1->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(slotted2->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(child2->HasInCanvasSubtreeStyle());

  // Also test single-call re-insertion of an already-attached slotted child
  // (`host->appendChild(slotted)`), which internally removes and re-inserts
  // in the same task.
  host1->appendChild(slotted1);
  EXPECT_FALSE(slotted1->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(child1->HasInCanvasSubtreeStyle());
  host2->appendChild(slotted2);
  EXPECT_FALSE(slotted2->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(child2->HasInCanvasSubtreeStyle());

  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(slotted1->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(child1->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(slotted2->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(child2->HasInCanvasSubtreeStyle());
}

TEST_P(HTMLCanvasElementTest,
       DisplayNoneAndContentVisibilityHiddenIframeInCanvasSubtree) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  SetBodyInnerHTML(R"HTML(
    <div id="div"></div>
    <canvas id="canvas" content="drawable">
      <iframe id="iframe" style="display: none"></iframe>
    </canvas>
  )HTML");
  SetChildFrameHTML(R"HTML(
    <div id="locked" style="content-visibility: hidden">
      <div id="locked_child"></div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* div = GetDocument().getElementById(AtomicString("div"));
  auto* canvas = GetDocument().getElementById(AtomicString("canvas"));
  auto* iframe = GetDocument().getElementById(AtomicString("iframe"));
  auto* locked = ChildDocument().getElementById(AtomicString("locked"));
  auto* locked_child =
      ChildDocument().getElementById(AtomicString("locked_child"));

  // When the iframe is display:none inside a canvas, its frame is not in a
  // canvas subtree.
  EXPECT_FALSE(ChildDocument().GetFrame()->IsInCanvasSubtree());

  // Make the iframe visible, then move it out and back into the canvas to
  // verify content-visibility:hidden elements in the child frame update.
  iframe->RemoveInlineStyleProperty(CSSPropertyID::kDisplay);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(ChildDocument().GetFrame()->IsInCanvasSubtree());
  EXPECT_TRUE(locked->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(locked_child->HasInCanvasSubtreeStyle());

  GetDocument().SetStatePreservingAtomicMove(
      *iframe, Document::AtomicMoveType::kSameTree);
  div->AppendChild(iframe);
  GetDocument().ClearStatePreservingAtomicMove();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(ChildDocument().GetFrame()->IsInCanvasSubtree());
  EXPECT_FALSE(locked->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(locked_child->HasInCanvasSubtreeStyle());

  GetDocument().SetStatePreservingAtomicMove(
      *iframe, Document::AtomicMoveType::kSameTree);
  canvas->AppendChild(iframe);
  GetDocument().ClearStatePreservingAtomicMove();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(ChildDocument().GetFrame()->IsInCanvasSubtree());
  EXPECT_TRUE(locked->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(locked_child->HasInCanvasSubtreeStyle());

  // Unlocking content-visibility:hidden styles its descendants in the canvas
  // subtree.
  locked->RemoveInlineStyleProperty(CSSPropertyID::kContentVisibility);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(locked_child->HasInCanvasSubtreeStyle());

  // Making the iframe display:none again detaches its LayoutEmbeddedContent
  // and clears IsInCanvasSubtree on the child frame.
  iframe->SetInlineStyleProperty(CSSPropertyID::kDisplay, CSSValueID::kNone);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(ChildDocument().GetFrame()->IsInCanvasSubtree());
}

TEST_P(HTMLCanvasElementTest, SelectOptionsInCanvasSubtree) {
  SetBodyInnerHTML(R"HTML(
    <canvas id="canvas" content="drawable">
      <select id="select" drawable>
        <div>
          <a id="select_link" href="">
            <option id="opt">Option Text</option>
          </a>
        </div>
      </select>
    </canvas>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* select = GetDocument().getElementById(AtomicString("select"));
  auto* select_link = GetDocument().getElementById(AtomicString("select_link"));
  auto* opt = GetDocument().getElementById(AtomicString("opt"));

  EXPECT_TRUE(select->HasInCanvasSubtreeStyle());
  ASSERT_TRUE(opt->GetComputedStyle());
  EXPECT_TRUE(opt->HasInCanvasSubtreeStyle());
  ASSERT_TRUE(select_link->GetComputedStyle());
  EXPECT_TRUE(select_link->HasInCanvasSubtreeStyle());
  EXPECT_EQ(select_link->GetComputedStyle()->InsideLink(),
            EInsideLink::kInsideUnvisitedLink);
  EXPECT_EQ(opt->GetComputedStyle()->InsideLink(),
            EInsideLink::kInsideUnvisitedLink);
}

TEST_P(HTMLCanvasElementTest, RemoveSlotInsideCanvasResetsAssignedNodeFlag) {
  ScopedCanvasDrawElementForTest forced_canvas_draw_element_feature(true);
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <canvas content="drawable">
      <div drawable>
        <div id="host">
          <template shadowrootmode="open">
            <slot id="s1"></slot>
          </template>
          <div id="slotted">
            <div id="descendant"></div>
          </div>
        </div>
      </div>
    </canvas>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* host = GetElementById("host");
  Element* slotted = GetElementById("slotted");
  Element* descendant = GetElementById("descendant");
  ShadowRoot* shadow_root = host->OpenShadowRoot();
  auto* s1 =
      To<HTMLSlotElement>(shadow_root->getElementById(AtomicString("s1")));

  EXPECT_TRUE(slotted->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(descendant->HasInCanvasSubtreeStyle());

  // Removing the slot must clear both the back-pointer and
  // HasInCanvasSubtreeStyle() on its previously assigned elements immediately.
  s1->remove();
  EXPECT_EQ(nullptr, slotted->AssignedSlotWithoutRecalc());
  EXPECT_FALSE(slotted->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(descendant->HasInCanvasSubtreeStyle());

  // Inserting a new slot and updating lifecycle transitions false -> true.
  auto* s2 = MakeGarbageCollected<HTMLSlotElement>(GetDocument());
  shadow_root->appendChild(s2);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(slotted->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(descendant->HasInCanvasSubtreeStyle());
}

TEST_P(HTMLCanvasElementTest,
       ReparentRemovedSlotAsFallbackDoesNotBypassCanvasFlag) {
  ScopedCanvasDrawElementForTest forced_canvas_draw_element_feature(true);
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <canvas content="drawable">
      <div drawable>
        <div id="host1">
          <template shadowrootmode="open">
            <slot id="s1"></slot>
          </template>
          <div id="victim"></div>
        </div>
      </div>
    </canvas>
    <div id="host2">
      <template shadowrootmode="open">
        <slot id="s2"></slot>
      </template>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* host1 = GetElementById("host1");
  Element* host2 = GetElementById("host2");
  Element* victim = GetElementById("victim");
  auto* s1 = To<HTMLSlotElement>(
      host1->OpenShadowRoot()->getElementById(AtomicString("s1")));
  auto* s2 = To<HTMLSlotElement>(
      host2->OpenShadowRoot()->getElementById(AtomicString("s2")));
  ASSERT_TRUE(victim->HasInCanvasSubtreeStyle());

  // Move victim into host2 and compute host2's slot assignment.
  host2->appendChild(victim);
  EXPECT_EQ(s2, victim->AssignedSlot());
  EXPECT_FALSE(victim->HasInCanvasSubtreeStyle());

  // Remove s2 and reparent it as inactive fallback under s1 inside host1, then
  // move victim back to host1. Both s2->remove() and host2 removal clear
  // victim's stale assigned_slot_, so lifecycle update restores
  // HasInCanvasSubtreeStyle().
  s2->remove();
  EXPECT_EQ(nullptr, victim->AssignedSlotWithoutRecalc());
  s1->appendChild(s2);
  host1->appendChild(victim);
  EXPECT_EQ(nullptr, victim->AssignedSlotWithoutRecalc());

  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(s1, victim->AssignedSlot());
  EXPECT_TRUE(victim->HasInCanvasSubtreeStyle());
}

TEST_P(HTMLCanvasElementTest,
       RemoveAncestorOfSlotInsideCanvasResetsAssignedNodeFlag) {
  ScopedCanvasDrawElementForTest forced_canvas_draw_element_feature(true);
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <canvas content="drawable">
      <div drawable>
        <div id="host">
          <template shadowrootmode="open">
            <div id="wrapper">
              <slot id="s1"></slot>
            </div>
          </template>
          <div id="slotted">
            <div id="descendant"></div>
          </div>
        </div>
      </div>
    </canvas>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* host = GetElementById("host");
  Element* slotted = GetElementById("slotted");
  Element* descendant = GetElementById("descendant");
  ShadowRoot* shadow_root = host->OpenShadowRoot();
  Element* wrapper = shadow_root->getElementById(AtomicString("wrapper"));

  EXPECT_TRUE(slotted->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(descendant->HasInCanvasSubtreeStyle());

  // Removing an ancestor of the slot detaches the slot's assigned nodes and
  // clears their back-pointer and HasInCanvasSubtreeStyle().
  wrapper->remove();
  EXPECT_EQ(nullptr, slotted->AssignedSlotWithoutRecalc());
  EXPECT_FALSE(slotted->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(descendant->HasInCanvasSubtreeStyle());

  auto* s2 = MakeGarbageCollected<HTMLSlotElement>(GetDocument());
  shadow_root->appendChild(s2);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(slotted->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(descendant->HasInCanvasSubtreeStyle());
}

TEST_P(HTMLCanvasElementTest,
       MoveBeforeDirtyHostInCanvasThenRemoveDetachesChild) {
  ScopedCanvasDrawElementForTest forced_canvas_draw_element_feature(true);
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <canvas content="drawable">
      <div drawable id="drawable">
        <div id="host" style="display:contents">
          <template shadowrootmode="open">
            <slot id="s"></slot>
          </template>
          <div id="child">hello</div>
        </div>
      </div>
    </canvas>
    <div id="other"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* host = GetElementById("host");
  Element* child = GetElementById("child");
  Element* other = GetElementById("other");
  ASSERT_TRUE(child->HasInCanvasSubtreeStyle());
  ASSERT_NE(nullptr, child->GetLayoutObject());

  host->appendChild(GetDocument().CreateRawElement(html_names::kSpanTag));
  other->moveBefore(host, nullptr, ASSERT_NO_EXCEPTION);
  EXPECT_EQ(nullptr, child->AssignedSlotWithoutRecalc());

  host->remove();
  EXPECT_EQ(nullptr, child->GetLayoutObject());
  EXPECT_FALSE(child->HasInCanvasSubtreeStyle());
  UpdateAllLifecyclePhasesForTest();
}

// Moving an element between a shadow host and its <slot> in either direction
// when it is the slot's only flat-tree child switches the slot between
// assigned-nodes mode and fallback mode without changing the element's
// flat-tree parent or the slot's flat-tree child list ([target] -> [target]).
// Both directions must still keep the moved node styled as in a canvas subtree.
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

  auto* other = GetElementById("other");
  auto* host1 = GetElementById("host1");
  auto* slotted1 = GetElementById("slotted1");
  auto* slotted_child1 = GetElementById("slotted_child1");
  auto* slot1 = host1->GetShadowRoot()->getElementById(AtomicString("slot1"));

  auto* host2 = GetElementById("host2");
  auto* slotted2 = GetElementById("slotted2");
  auto* slotted_child2 = GetElementById("slotted_child2");
  auto* slot2 = host2->GetShadowRoot()->getElementById(AtomicString("slot2"));

  auto* host3 = GetElementById("host3");
  auto* slot3 = host3->GetShadowRoot()->getElementById(AtomicString("slot3"));
  auto* fallback1 =
      host3->GetShadowRoot()->getElementById(AtomicString("fallback1"));
  auto* fallback_child1 =
      host3->GetShadowRoot()->getElementById(AtomicString("fallback_child1"));

  auto* host4 = GetElementById("host4");
  auto* slot4 = host4->GetShadowRoot()->getElementById(AtomicString("slot4"));
  auto* fallback2 =
      host4->GetShadowRoot()->getElementById(AtomicString("fallback2"));
  auto* fallback_child2 =
      host4->GetShadowRoot()->getElementById(AtomicString("fallback_child2"));

  ASSERT_TRUE(slotted1->HasInCanvasSubtreeStyle());
  ASSERT_TRUE(slotted_child1->HasInCanvasSubtreeStyle());
  ASSERT_TRUE(slotted2->HasInCanvasSubtreeStyle());
  ASSERT_TRUE(slotted_child2->HasInCanvasSubtreeStyle());
  ASSERT_TRUE(fallback1->HasInCanvasSubtreeStyle());
  ASSERT_TRUE(fallback_child1->HasInCanvasSubtreeStyle());
  ASSERT_TRUE(fallback2->HasInCanvasSubtreeStyle());
  ASSERT_TRUE(fallback_child2->HasInCanvasSubtreeStyle());

  // 1. Assigned node -> slot fallback content (via appendChild and moveBefore),
  //    and slot fallback content -> assigned node (via appendChild and
  //    moveBefore).
  slot1->appendChild(slotted1);
  slot2->moveBefore(slotted2, nullptr, ASSERT_NO_EXCEPTION);
  host3->appendChild(fallback1);
  host4->moveBefore(fallback2, nullptr, ASSERT_NO_EXCEPTION);

  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(slotted1->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(slotted_child1->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(slotted2->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(slotted_child2->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(fallback1->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(fallback_child1->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(fallback2->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(fallback_child2->HasInCanvasSubtreeStyle());

  // 2. Move each element back in the opposite direction.
  host1->appendChild(slotted1);
  host2->moveBefore(slotted2, nullptr, ASSERT_NO_EXCEPTION);
  slot3->appendChild(fallback1);
  slot4->moveBefore(fallback2, nullptr, ASSERT_NO_EXCEPTION);

  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(slotted1->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(slotted_child1->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(slotted2->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(slotted_child2->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(fallback1->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(fallback_child1->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(fallback2->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(fallback_child2->HasInCanvasSubtreeStyle());

  // 3. Detour an assigned node through an unrelated parent and back into the
  //    same shadow host in a single task (via appendChild and moveBefore).
  other->appendChild(slotted1);
  EXPECT_FALSE(slotted1->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(slotted_child1->HasInCanvasSubtreeStyle());
  host1->appendChild(slotted1);

  other->moveBefore(slotted2, nullptr, ASSERT_NO_EXCEPTION);
  host2->moveBefore(slotted2, nullptr, ASSERT_NO_EXCEPTION);

  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(slotted1->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(slotted_child1->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(slotted2->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(slotted_child2->HasInCanvasSubtreeStyle());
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
  EXPECT_TRUE(target->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(benign->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(moved_into_locked_canvas->HasInCanvasSubtreeStyle());

  // 1. Moving an element out of canvas into a display-locked element clears
  // IsInCanvasSubtree and detaches its LayoutObject on the next lifecycle
  // update.
  locked->moveBefore(target, nullptr, ASSERT_NO_EXCEPTION);

  // 2. Moving an element from outside canvas into a display-locked element
  // inside canvas detaches its LayoutObject from the old parent on the next
  // lifecycle update (and does not style it as in a canvas subtree while
  // locked).
  locked_in_canvas->moveBefore(moved_into_locked_canvas, nullptr,
                               ASSERT_NO_EXCEPTION);

  // 3. Moving an element between unlocked containers inside canvas preserves
  // IsInCanvasSubtree and reattaches its LayoutObject under the new parent on
  // the next lifecycle update (eagerly detaching from the old parent when
  // MoveBeforeEagerDetachLayoutTree is enabled).
  unlocked_in_canvas->moveBefore(benign, nullptr, ASSERT_NO_EXCEPTION);
  EXPECT_TRUE(benign->HasInCanvasSubtreeStyle());
  EXPECT_EQ(benign->GetLayoutObject() != nullptr,
            !RuntimeEnabledFeatures::MoveBeforeEagerDetachLayoutTreeEnabled());

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(target->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(target->GetLayoutObject());
  EXPECT_FALSE(parent->GetLayoutObject()->SlowFirstChild());
  EXPECT_FALSE(moved_into_locked_canvas->HasInCanvasSubtreeStyle());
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
  EXPECT_TRUE(moved_into_locked_canvas->HasInCanvasSubtreeStyle());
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

  auto* host = GetElementById("host");
  auto* date = To<HTMLInputElement>(GetElementById("d"));
  auto* inside = To<HTMLSlotElement>(
      host->GetShadowRoot()->getElementById(AtomicString("inside")));
  date->Focus();
  Element* focused = GetDocument().FocusedElement();
  ASSERT_TRUE(focused);
  EXPECT_FALSE(date->HasInCanvasSubtreeStyle());
  // Make the date field layout stale, as in date.value = date.value;
  // date.defaultValue = '2003-04-05'. Without this, DateTimeEditElement::
  // GetLayout() returns early and would not move focus even without the fix.
  date->SetValue(date->Value());
  date->setAttribute(html_names::kValueAttr, AtomicString("2003-04-05"));

  auto* counter = MakeGarbageCollected<FocusChangeCounter>();
  GetDocument().AddFocusedElementChangeObserver(counter);

  date->setAttribute(html_names::kSlotAttr, AtomicString("inside"));
  inside->AssignedNodes();
  GetDocument().GetSlotAssignmentEngine().RecalcSlotAssignments();
  EXPECT_EQ(0, counter->Count());
  EXPECT_EQ(focused, GetDocument().FocusedElement());

  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(date->HasInCanvasSubtreeStyle());
  EXPECT_EQ(0, counter->Count());
  EXPECT_EQ(focused, GetDocument().FocusedElement());
}

// Regression test for crbug.com/573335176. Moving a focused <input type=date>
// that shows an autofill preview into a canvas subtree clears the preview,
// which rebuilds the fields and can move focus and run script. That must not
// happen during slot assignment recalc (R1-R3 in slot_assignment.h), so the
// preview is cleared later in the document lifecycle, before paint.
TEST_P(HTMLCanvasElementTest, SlotIntoCanvasWithSuggestedValueDefersClear) {
  class FocusDuringRecalcObserver final
      : public GarbageCollected<FocusDuringRecalcObserver>,
        public FocusedElementChangeObserver {
   public:
    explicit FocusDuringRecalcObserver(Document& document)
        : document_(&document) {}

    void DidChangeFocus() override {
      if (SlotAssignmentRecalcInProgressScope::IsActive()) {
        ++count_during_recalc_;
      }
      max_lifecycle_state_ =
          std::max(max_lifecycle_state_, document_->Lifecycle().GetState());
    }

    int CountDuringRecalc() const { return count_during_recalc_; }
    DocumentLifecycle::LifecycleState MaxLifecycleState() const {
      return max_lifecycle_state_;
    }

    void Trace(Visitor* visitor) const override {
      visitor->Trace(document_);
      FocusedElementChangeObserver::Trace(visitor);
    }

   private:
    Member<Document> document_;
    int count_during_recalc_ = 0;
    DocumentLifecycle::LifecycleState max_lifecycle_state_ =
        DocumentLifecycle::kUninitialized;
  };

  ScopedCanvasDrawElementForTest forced_canvas_draw_element_feature(true);
  GetDocument().GetSettings()->SetScriptEnabled(true);
  // This test relies on focus moving into the date input's shadow subfields,
  // which are not focusable by default on non-desktop Android.
  GetDocument().GetSettings()->SetDateTimeSubfieldsFocusableForTesting(true);
  GetPage().GetFocusController().SetActive(true);
  GetPage().GetFocusController().SetFocused(true);

  // The <input> starts in the slot outside the canvas and is moved to the slot
  // inside the canvas.
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(
      "<div id=\"host\">"
      "<template shadowrootmode=\"open\">"
      "<slot id=\"outside\" name=\"outside\"></slot>"
      "<canvas id=\"cv\" content=\"drawable\">"
      "<slot id=\"inside\" name=\"inside\"></slot>"
      "</canvas>"
      "</template>"
      "<input id=\"d\" type=\"date\" value=\"2001-02-03\" slot=\"outside\">"
      "</div>");
  UpdateAllLifecyclePhasesForTest();

  auto* host = GetElementById("host");
  auto* date = To<HTMLInputElement>(GetElementById("d"));
  auto* shadow_root = host->GetShadowRoot();
  auto* inside =
      To<HTMLSlotElement>(shadow_root->getElementById(AtomicString("inside")));

  EXPECT_FALSE(date->HasInCanvasSubtreeStyle());
  date->SetValue("2001-02-04");
  date->SetSuggestedValue("2005-06-07");
  ASSERT_FALSE(date->SuggestedValue().IsNull());
  date->Focus();
  date->setAttribute(html_names::kValueAttr, AtomicString("2003-04-05"));

  auto* observer =
      MakeGarbageCollected<FocusDuringRecalcObserver>(GetDocument());
  GetDocument().AddFocusedElementChangeObserver(observer);

  date->setAttribute(html_names::kSlotAttr, AtomicString("inside"));
  inside->AssignedNodes();
  GetDocument().GetSlotAssignmentEngine().RecalcSlotAssignments();

  // Slot assignment recalc did not clear the preview (which would rebuild the
  // fields), so focus did not change during the recalc.
  EXPECT_EQ(0, observer->CountDuringRecalc());
  EXPECT_FALSE(date->SuggestedValue().IsNull());
  EXPECT_EQ(DocumentLifecycle::kUninitialized, observer->MaxLifecycleState());

  // Style recalc sets IsInCanvasSubtree and queues the clear without mutating
  // DOM or changing focus synchronously.
  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_TRUE(date->HasInCanvasSubtreeStyle());
  EXPECT_EQ(0, observer->CountDuringRecalc());
  EXPECT_FALSE(date->SuggestedValue().IsNull());
  EXPECT_EQ(DocumentLifecycle::kUninitialized, observer->MaxLifecycleState());

  // The document lifecycle clears the preview, outside of slot assignment
  // recalc, and before paint.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(date->SuggestedValue().IsNull());
  EXPECT_EQ(0, observer->CountDuringRecalc());
  EXPECT_NE(DocumentLifecycle::kUninitialized, observer->MaxLifecycleState());
  EXPECT_LT(observer->MaxLifecycleState(), DocumentLifecycle::kInPaint);
  EXPECT_EQ(date->AssignedSlot(), inside);
}

TEST_P(HTMLCanvasElementTest,
       ClearSuggestedValueForCanvasRerunsPostLayoutSnapshotSteps) {
  class ExpandFillerOnFocusChange final
      : public GarbageCollected<ExpandFillerOnFocusChange>,
        public FocusedElementChangeObserver {
   public:
    explicit ExpandFillerOnFocusChange(Element* filler) : filler_(filler) {}

    void DidChangeFocus() override {
      invoked_ = true;
      filler_->setAttribute(html_names::kStyleAttr,
                            AtomicString("height: 200px"));
    }

    bool Invoked() const { return invoked_; }

    void Trace(Visitor* visitor) const override {
      visitor->Trace(filler_);
      FocusedElementChangeObserver::Trace(visitor);
    }

   private:
    Member<Element> filler_;
    bool invoked_ = false;
  };

  ScopedCanvasDrawElementForTest forced_canvas_draw_element_feature(true);
  ScopedRunSnapshotPostLayoutStateStepsForTest enable_post_layout_snapshots(
      true);
  GetDocument().GetSettings()->SetDateTimeSubfieldsFocusableForTesting(true);
  GetPage().GetFocusController().SetActive(true);
  GetPage().GetFocusController().SetFocused(true);

  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <style>
      #scroller {
        container-type: scroll-state;
        overflow: auto;
        width: 100px;
        height: 100px;
      }
      #filler {
        height: 50px;
      }
      #target {
        color: rgb(255, 0, 0);
      }
      @container scroll-state(scrollable: bottom) {
        #target {
          color: rgb(0, 128, 0);
        }
      }
    </style>
    <div id="scroller">
      <div id="filler"></div>
      <div id="target"></div>
    </div>
    <div id="host">
      <template shadowrootmode="open">
        <slot name="outside"></slot>
        <canvas id="cv" content="drawable">
          <slot name="inside"></slot>
        </canvas>
      </template>
      <input id="d" type="date" value="2001-02-03" slot="outside" drawable>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* target = GetElementById("target");
  ASSERT_EQ(
      Color::FromRGB(255, 0, 0),
      target->ComputedStyleRef().VisitedDependentColor(GetCSSPropertyColor()));

  auto* date = To<HTMLInputElement>(GetElementById("d"));
  date->SetValue("2001-02-04");
  date->SetSuggestedValue("2005-06-07");
  ASSERT_FALSE(date->SuggestedValue().IsNull());
  date->Focus();
  date->setAttribute(html_names::kValueAttr, AtomicString("2003-04-05"));

  auto* observer =
      MakeGarbageCollected<ExpandFillerOnFocusChange>(GetElementById("filler"));
  GetDocument().AddFocusedElementChangeObserver(observer);

  date->setAttribute(html_names::kSlotAttr, AtomicString("inside"));
  ASSERT_FALSE(observer->Invoked());

  UpdateAllLifecyclePhasesForTest();

  ASSERT_TRUE(observer->Invoked());
  EXPECT_TRUE(date->SuggestedValue().IsNull());
  // Clearing the suggested value triggers focus change -> #filler expands ->
  // #scroller becomes scrollable -> post-layout snapshot steps must re-run so
  // the scroll-state() query updates in the same lifecycle.
  EXPECT_EQ(
      Color::FromRGB(0, 128, 0),
      target->ComputedStyleRef().VisitedDependentColor(GetCSSPropertyColor()));
}

TEST_P(HTMLCanvasElementTest,
       ClearSuggestedValueAfterAdoptingDisconnectedCanvasFromOtherDocument) {
  ScopedCanvasDrawElementForTest forced_canvas_draw_element_feature(true);

  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <input id="input_id" drawable>
    <textarea id="textarea_id" drawable></textarea>
    <select id="select_id" drawable>
      <option value="Bar">Bar</option>
      <option value="Foo">Foo</option>
    </select>
  )HTML");

  auto* input = To<HTMLInputElement>(GetElementById("input_id"));
  auto* textarea = To<HTMLTextAreaElement>(GetElementById("textarea_id"));
  auto* select = To<HTMLSelectElement>(GetElementById("select_id"));
  input->SetSuggestedValue("secret_input");
  textarea->SetSuggestedValue("secret_textarea");
  select->SetSuggestedValue("Foo");

  Document* other_doc =
      GetDocument().implementation().createHTMLDocument(AtomicString());
  Element* canvas = other_doc->CreateRawElement(html_names::kCanvasTag);
  canvas->setAttribute(html_names::kContentAttr, AtomicString("drawable"));
  canvas->appendChild(input);
  canvas->appendChild(textarea);
  canvas->appendChild(select);
  GetDocument().body()->appendChild(canvas);

  // The disconnected canvas in `other_doc` never underwent style recalc, so no
  // clears are scheduled there.
  EXPECT_FALSE(other_doc->ClearScheduledSensitiveStateForCanvas());

  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(input->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(input->SuggestedValue().IsNull());
  EXPECT_EQ(WebAutofillState::kNotFilled, input->GetAutofillState());

  EXPECT_TRUE(textarea->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(textarea->SuggestedValue().IsNull());
  EXPECT_EQ(WebAutofillState::kNotFilled, textarea->GetAutofillState());

  EXPECT_TRUE(select->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(select->SuggestedValue().empty());
  EXPECT_EQ(WebAutofillState::kNotFilled, select->GetAutofillState());
}

// Tests that moving a select into a canvas also ends a preview without a
// suggested option, e.g. if the previewed value matches none of the options.
// Otherwise, page scripts could learn whether the previewed value is one of the
// options by observing whether `:autofill` stops matching.
TEST_P(HTMLCanvasElementTest,
       MoveIntoCanvasClearsSelectPreviewWithoutSuggestedOption) {
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <canvas id="canvas" content="drawable"></canvas>
    <select id="select_id" drawable>
      <option value="Bar">Bar</option>
      <option value="Foo">Foo</option>
    </select>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* canvas = GetElementById("canvas");
  auto* select = To<HTMLSelectElement>(GetElementById("select_id"));
  auto* preview = select->GetAutofillPreviewElement();
  ASSERT_TRUE(preview);
  // This is what Autofill does when the previewed value matches no option.
  select->SetSuggestedValue("not-an-option");
  select->SetAutofillState(WebAutofillState::kPreviewed);
  ASSERT_TRUE(select->IsPreviewed());
  ASSERT_TRUE(select->SuggestedValue().empty());
  ASSERT_FALSE(select->HasInCanvasSubtreeStyle());
  ASSERT_TRUE(select->matches(AtomicString(":autofill"), ASSERT_NO_EXCEPTION));
  // No option matches, so no preview popover is shown.
  ASSERT_FALSE(preview->popoverOpen());

  canvas->appendChild(select);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(select->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(select->IsPreviewed());
  EXPECT_FALSE(select->matches(AtomicString(":autofill"), ASSERT_NO_EXCEPTION));
  EXPECT_FALSE(preview->popoverOpen());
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

  EXPECT_TRUE(item1->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(item2->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(item3->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(item4->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(item5->HasInCanvasSubtreeStyle());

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

  EXPECT_FALSE(item1->HasInCanvasSubtreeStyle());
  ASSERT_TRUE(item1->GetLayoutObject());
  EXPECT_EQ(item1->GetLayoutObject()->Parent(), shadow_host->GetLayoutObject());
  EXPECT_NE(item1->GetLayoutObject()->Parent(), draw->GetLayoutObject());

  EXPECT_FALSE(item2->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(item2->GetLayoutObject());

  EXPECT_FALSE(item3->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(item3->GetLayoutObject());

  EXPECT_FALSE(item4->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(item4->GetLayoutObject());

  EXPECT_TRUE(item5->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(item5->GetLayoutObject());

  // 6. moveBefore a slotted canvas child directly into its <slot> as fallback.
  canvas_roundtrip_slot->moveBefore(item5, nullptr, ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(item5->HasInCanvasSubtreeStyle());
  EXPECT_TRUE(item5->GetLayoutObject());
}

TEST_P(HTMLCanvasElementTest, NormalCanvasDoesNotNotifyOutOfBandFrame) {
  scoped_refptr<viz::TestContextProvider> raster_context_provider =
      viz::TestContextProvider::CreateRaster();
  InitializeSharedGpuContext(raster_context_provider.get());
  ScopedTestingPlatformSupport<GpuCompositingTestPlatform> accelerated_platform;
  GetDocument().GetSettings()->SetScriptEnabled(true);
  GetPage().SetDoesCompositeForTesting(true);
  SetBodyInnerHTML(R"HTML(
    <canvas id='normal' width='10' height='10'></canvas>
  )HTML");
  auto* canvas = To<HTMLCanvasElement>(GetElementById("normal"));

  AppendScript(R"JS(
    var normalCanvas = document.getElementById('normal');
    var normalCtx = normalCanvas.getContext('2d');
  )JS");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(
      GetChromeClient().layer_tree_host()->TakeHasOutOfBandFrameForTesting());

  // Drawing to and finalizing a normal canvas should not trigger an
  // out-of-band notification.
  AppendScript("normalCtx.fillRect(0, 0, 5, 5);");
  EXPECT_FALSE(
      GetChromeClient().layer_tree_host()->TakeHasOutOfBandFrameForTesting());
  canvas->RenderingContext()->FinalizeFrame(FlushReason::kCanvasPushFrame);
  canvas->PostFinalizeFrame(FlushReason::kCanvasPushFrame);
  EXPECT_FALSE(
      GetChromeClient().layer_tree_host()->TakeHasOutOfBandFrameForTesting());
}

// TODO(crbug.com/41449024): enable desynchronized on Mac.
#if !BUILDFLAG(IS_MAC)
// The low-latency tests below need an accelerated canvas, so they enable it
// explicitly rather than rely on the process-wide default, which other tests
// running in the same process can change (see crbug.com/598114560).
TEST_P(HTMLCanvasElementTest, LowLatencyCanvasNotifiesOutOfBandFrame) {
  ScopedAccelerated2dCanvasForTest accelerated_2d_canvas(true);
  scoped_refptr<viz::TestContextProvider> raster_context_provider =
      viz::TestContextProvider::CreateRaster();
  InitializeSharedGpuContext(raster_context_provider.get());
  ScopedTestingPlatformSupport<GpuCompositingTestPlatform> accelerated_platform;
  GetDocument().GetSettings()->SetScriptEnabled(true);
  GetPage().SetDoesCompositeForTesting(true);
  SetBodyInnerHTML(R"HTML(
    <canvas id='low_latency' width='10' height='10'></canvas>
  )HTML");
  auto* canvas = To<HTMLCanvasElement>(GetElementById("low_latency"));

  AppendScript(R"JS(
    var lowLatencyCanvas = document.getElementById('low_latency');
    var lowLatencyCtx =
        lowLatencyCanvas.getContext('2d', {desynchronized: true});
  )JS");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(
      GetChromeClient().layer_tree_host()->TakeHasOutOfBandFrameForTesting());

  // Frame 1: Drawing to a visible low-latency canvas should notify when the
  // frame is finalized and dispatched.
  AppendScript("lowLatencyCtx.fillRect(0, 0, 5, 5);");
  EXPECT_FALSE(
      GetChromeClient().layer_tree_host()->TakeHasOutOfBandFrameForTesting());
  canvas->RenderingContext()->FinalizeFrame(FlushReason::kCanvasPushFrame);
  canvas->PostFinalizeFrame(FlushReason::kCanvasPushFrame);
  EXPECT_TRUE(
      GetChromeClient().layer_tree_host()->TakeHasOutOfBandFrameForTesting());

  // Frame 2: Subsequent frames should also notify when finalized.
  AppendScript("lowLatencyCtx.fillRect(2, 2, 5, 5);");
  EXPECT_FALSE(
      GetChromeClient().layer_tree_host()->TakeHasOutOfBandFrameForTesting());
  canvas->RenderingContext()->FinalizeFrame(FlushReason::kCanvasPushFrame);
  canvas->PostFinalizeFrame(FlushReason::kCanvasPushFrame);
  EXPECT_TRUE(
      GetChromeClient().layer_tree_host()->TakeHasOutOfBandFrameForTesting());
}

TEST_P(HTMLCanvasElementTest, OpaqueLowLatencyCanvasNotifiesOutOfBandFrame) {
  ScopedAccelerated2dCanvasForTest accelerated_2d_canvas(true);
  scoped_refptr<viz::TestContextProvider> raster_context_provider =
      viz::TestContextProvider::CreateRaster();
  InitializeSharedGpuContext(raster_context_provider.get());
  ScopedTestingPlatformSupport<GpuCompositingTestPlatform> accelerated_platform;
  GetDocument().GetSettings()->SetScriptEnabled(true);
  GetPage().SetDoesCompositeForTesting(true);
  SetBodyInnerHTML(R"HTML(
    <canvas id='low_latency' width='10' height='10'></canvas>
  )HTML");
  auto* canvas = To<HTMLCanvasElement>(GetElementById("low_latency"));

  AppendScript(R"JS(
    var lowLatencyCanvas = document.getElementById('low_latency');
    var lowLatencyCtx = lowLatencyCanvas.getContext(
        '2d', {alpha: false, desynchronized: true});
  )JS");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(
      GetChromeClient().layer_tree_host()->TakeHasOutOfBandFrameForTesting());

  // Frame 1: With alpha: false, finalizing a drawn frame on a visible
  // low-latency canvas should trigger an out-of-band notification.
  AppendScript("lowLatencyCtx.fillRect(0, 0, 5, 5);");
  EXPECT_FALSE(
      GetChromeClient().layer_tree_host()->TakeHasOutOfBandFrameForTesting());
  canvas->RenderingContext()->FinalizeFrame(FlushReason::kCanvasPushFrame);
  canvas->PostFinalizeFrame(FlushReason::kCanvasPushFrame);
  EXPECT_TRUE(
      GetChromeClient().layer_tree_host()->TakeHasOutOfBandFrameForTesting());

  // Frame 2: Subsequent frames should also notify when finalized.
  AppendScript("lowLatencyCtx.fillRect(2, 2, 5, 5);");
  EXPECT_FALSE(
      GetChromeClient().layer_tree_host()->TakeHasOutOfBandFrameForTesting());
  canvas->RenderingContext()->FinalizeFrame(FlushReason::kCanvasPushFrame);
  canvas->PostFinalizeFrame(FlushReason::kCanvasPushFrame);
  EXPECT_TRUE(
      GetChromeClient().layer_tree_host()->TakeHasOutOfBandFrameForTesting());
}

TEST_P(HTMLCanvasElementTest,
       HiddenLowLatencyCanvasDoesNotNotifyOutOfBandFrame) {
  ScopedAccelerated2dCanvasForTest accelerated_2d_canvas(true);
  scoped_refptr<viz::TestContextProvider> raster_context_provider =
      viz::TestContextProvider::CreateRaster();
  InitializeSharedGpuContext(raster_context_provider.get());
  ScopedTestingPlatformSupport<GpuCompositingTestPlatform> accelerated_platform;
  GetDocument().GetSettings()->SetScriptEnabled(true);
  GetPage().SetDoesCompositeForTesting(true);
  SetBodyInnerHTML(R"HTML(
    <canvas id='low_latency' width='10' height='10'></canvas>
  )HTML");
  auto* canvas = To<HTMLCanvasElement>(GetElementById("low_latency"));

  AppendScript(R"JS(
    var lowLatencyCanvas = document.getElementById('low_latency');
    var lowLatencyCtx =
        lowLatencyCanvas.getContext('2d', {desynchronized: true});
  )JS");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(
      GetChromeClient().layer_tree_host()->TakeHasOutOfBandFrameForTesting());

  // While visible, finalizing a frame should trigger an out-of-band
  // notification.
  AppendScript("lowLatencyCtx.fillRect(0, 0, 5, 5);");
  canvas->RenderingContext()->FinalizeFrame(FlushReason::kCanvasPushFrame);
  canvas->PostFinalizeFrame(FlushReason::kCanvasPushFrame);
  EXPECT_TRUE(
      GetChromeClient().layer_tree_host()->TakeHasOutOfBandFrameForTesting());

  // Once the canvas is hidden (display: none), finalizing a frame should no
  // longer trigger an out-of-band notification.
  AppendScript("lowLatencyCanvas.style.display = 'none';");
  UpdateAllLifecyclePhasesForTest();
  AppendScript("lowLatencyCtx.fillRect(1, 1, 5, 5);");
  canvas->RenderingContext()->FinalizeFrame(FlushReason::kCanvasPushFrame);
  canvas->PostFinalizeFrame(FlushReason::kCanvasPushFrame);
  EXPECT_FALSE(
      GetChromeClient().layer_tree_host()->TakeHasOutOfBandFrameForTesting());
}

namespace {

class TestCanvasDrawListener : public GarbageCollected<TestCanvasDrawListener>,
                               public CanvasDrawListener {
 public:
  explicit TestCanvasDrawListener(base::RepeatingClosure on_notify)
      : on_notify_(std::move(on_notify)) {}

  NewFrameCallback GetNewFrameCallback() override {
    on_notify_.Run();
    return base::DoNothing();
  }

  bool CanDiscardAlpha() const override { return false; }
  bool NeedsNewFrame() const override { return true; }
  void RequestFrame() override {}

 private:
  base::RepeatingClosure on_notify_;
};

}  // namespace

TEST_P(HTMLCanvasElementTest, LowLatencyCanvasNotifiesListenersBeforeDispatch) {
  ScopedAccelerated2dCanvasForTest accelerated_2d_canvas(true);
  scoped_refptr<viz::TestContextProvider> raster_context_provider =
      viz::TestContextProvider::CreateRaster();
  InitializeSharedGpuContext(raster_context_provider.get());
  ScopedTestingPlatformSupport<GpuCompositingTestPlatform> accelerated_platform;
  GetDocument().GetSettings()->SetScriptEnabled(true);
  GetPage().SetDoesCompositeForTesting(true);
  SetBodyInnerHTML(R"HTML(
    <canvas id='low_latency' width='10' height='10'></canvas>
  )HTML");
  auto* canvas = To<HTMLCanvasElement>(GetElementById("low_latency"));

  AppendScript(R"JS(
    var lowLatencyCanvas = document.getElementById('low_latency');
    var lowLatencyCtx =
        lowLatencyCanvas.getContext('2d', {desynchronized: true});
  )JS");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(
      GetChromeClient().layer_tree_host()->TakeHasOutOfBandFrameForTesting());

  int notify_count = 0;
  bool dispatched_before_notify = false;
  auto* listener = MakeGarbageCollected<TestCanvasDrawListener>(
      base::BindLambdaForTesting([&]() {
        ++notify_count;
        dispatched_before_notify = GetChromeClient()
                                       .layer_tree_host()
                                       ->TakeHasOutOfBandFrameForTesting();
      }));
  canvas->AddListener(listener);

  // Listeners must be notified before the low-latency frame is dispatched so
  // they capture the frame prior to compositing (which may discard/clear the
  // drawing buffer, e.g. WebGL with preserveDrawingBuffer=false).
  AppendScript("lowLatencyCtx.fillRect(0, 0, 5, 5);");
  canvas->RenderingContext()->FinalizeFrame(FlushReason::kCanvasPushFrame);
  canvas->PostFinalizeFrame(FlushReason::kCanvasPushFrame);

  EXPECT_EQ(notify_count, 1);
  EXPECT_FALSE(dispatched_before_notify);
  EXPECT_TRUE(
      GetChromeClient().layer_tree_host()->TakeHasOutOfBandFrameForTesting());
  canvas->RemoveListener(listener);
}
#endif  // !BUILDFLAG(IS_MAC)

TEST_P(HTMLCanvasElementTest, PlaceholderCanvasNotifiesOutOfBandFrame) {
  scoped_refptr<viz::TestContextProvider> raster_context_provider =
      viz::TestContextProvider::CreateRaster();
  InitializeSharedGpuContext(raster_context_provider.get());
  ScopedTestingPlatformSupport<GpuCompositingTestPlatform> accelerated_platform;
  GetDocument().GetSettings()->SetScriptEnabled(true);
  GetPage().SetDoesCompositeForTesting(true);
  SetBodyInnerHTML(R"HTML(
    <canvas id='canvas' width='10' height='10'></canvas>
  )HTML");
  auto* canvas = To<HTMLCanvasElement>(GetElementById("canvas"));

  AppendScript(R"JS(
    var canvas = document.getElementById('canvas');
    var offscreen = canvas.transferControlToOffscreen();
    var ctx = offscreen.getContext('2d');
  )JS");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(
      GetChromeClient().layer_tree_host()->TakeHasOutOfBandFrameForTesting());
  OffscreenCanvas* offscreen_canvas = OffscreenCanvas::FromPlaceholderId(
      GetDocument().GetExecutionContext(), canvas->GetDomNodeId());
  ASSERT_TRUE(offscreen_canvas);

  // Frame 1: Pushing a frame from an OffscreenCanvas to a visible placeholder
  // should trigger an out-of-band notification when the placeholder receives
  // the resource.
  AppendScript("ctx.fillRect(0, 0, 5, 5);");
  EXPECT_FALSE(
      GetChromeClient().layer_tree_host()->TakeHasOutOfBandFrameForTesting());
  EXPECT_TRUE(offscreen_canvas->PushFrameIfNeeded());
  FlushCompositorTasks();
  EXPECT_TRUE(
      GetChromeClient().layer_tree_host()->TakeHasOutOfBandFrameForTesting());

  // Frame 2: Subsequent pushed frames should also trigger an out-of-band
  // notification.
  AppendScript("ctx.fillRect(2, 2, 5, 5);");
  EXPECT_FALSE(
      GetChromeClient().layer_tree_host()->TakeHasOutOfBandFrameForTesting());
  EXPECT_TRUE(offscreen_canvas->PushFrameIfNeeded());
  FlushCompositorTasks();
  EXPECT_TRUE(
      GetChromeClient().layer_tree_host()->TakeHasOutOfBandFrameForTesting());
}

TEST_P(HTMLCanvasElementTest,
       HiddenPlaceholderCanvasDoesNotNotifyOutOfBandFrame) {
  scoped_refptr<viz::TestContextProvider> raster_context_provider =
      viz::TestContextProvider::CreateRaster();
  InitializeSharedGpuContext(raster_context_provider.get());
  ScopedTestingPlatformSupport<GpuCompositingTestPlatform> accelerated_platform;
  GetDocument().GetSettings()->SetScriptEnabled(true);
  GetPage().SetDoesCompositeForTesting(true);
  SetBodyInnerHTML(R"HTML(
    <canvas id='canvas' width='10' height='10'></canvas>
  )HTML");
  auto* canvas = To<HTMLCanvasElement>(GetElementById("canvas"));

  AppendScript(R"JS(
    var canvas = document.getElementById('canvas');
    var offscreen = canvas.transferControlToOffscreen();
    var ctx = offscreen.getContext('2d');
  )JS");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(
      GetChromeClient().layer_tree_host()->TakeHasOutOfBandFrameForTesting());
  OffscreenCanvas* offscreen_canvas = OffscreenCanvas::FromPlaceholderId(
      GetDocument().GetExecutionContext(), canvas->GetDomNodeId());
  ASSERT_TRUE(offscreen_canvas);

  // While the placeholder canvas is visible, pushing a frame should trigger an
  // out-of-band notification.
  AppendScript("ctx.fillRect(0, 0, 5, 5);");
  EXPECT_TRUE(offscreen_canvas->PushFrameIfNeeded());
  FlushCompositorTasks();
  EXPECT_TRUE(
      GetChromeClient().layer_tree_host()->TakeHasOutOfBandFrameForTesting());

  // Once the placeholder canvas is hidden (display: none), pushing a frame
  // should no longer trigger an out-of-band notification.
  AppendScript("canvas.style.display = 'none';");
  UpdateAllLifecyclePhasesForTest();
  AppendScript("ctx.fillRect(1, 1, 5, 5);");
  EXPECT_TRUE(offscreen_canvas->PushFrameIfNeeded());
  FlushCompositorTasks();
  EXPECT_FALSE(
      GetChromeClient().layer_tree_host()->TakeHasOutOfBandFrameForTesting());
}

TEST_P(HTMLCanvasElementTest, WorkerPlaceholderCanvasNotifiesOutOfBandFrame) {
  ScopedTestingPlatformSupport<GpuCompositingTestPlatform> accelerated_platform;
  GetDocument().GetSettings()->SetScriptEnabled(true);
  GetPage().SetDoesCompositeForTesting(true);
  SetBodyInnerHTML(R"HTML(
    <canvas id='canvas' width='10' height='10'></canvas>
  )HTML");
  auto* canvas = To<HTMLCanvasElement>(GetElementById("canvas"));
  DOMNodeId canvas_id = canvas->GetDomNodeId();
  AppendScript(
      "document.getElementById('canvas').transferControlToOffscreen();");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(
      GetChromeClient().layer_tree_host()->TakeHasOutOfBandFrameForTesting());

  MockWorkerReportingProxy reporting_proxy;
  EXPECT_CALL(reporting_proxy, DidCreateWorkerGlobalScope(testing::_)).Times(1);
  EXPECT_CALL(reporting_proxy, WillEvaluateScriptMock()).Times(1);
  EXPECT_CALL(reporting_proxy, DidEvaluateTopLevelScriptMock(true, testing::_))
      .Times(1);
  EXPECT_CALL(reporting_proxy, WillDestroyWorkerGlobalScope()).Times(1);
  EXPECT_CALL(reporting_proxy, DidTerminateWorkerThread()).Times(1);

  WorkerThreadForTest worker_thread(reporting_proxy);
  scoped_refptr<const SecurityOrigin> security_origin =
      SecurityOrigin::Create(KURL("http://fake.url/"));
  std::unique_ptr<GlobalScopeCreationParams> creation_params =
      GlobalScopeCreationParams::CreateForWorkerForTesting(
          security_origin.get(), KURL("http://fake.url/"));
  creation_params->agent_group_scheduler_compositor_task_runner =
      GetDocument()
          .GetExecutionContext()
          ->GetAgentGroupSchedulerCompositorTaskRunner();
  worker_thread.Start(std::move(creation_params),
                      WorkerBackingThreadStartupData::CreateDefault(),
                      std::make_unique<WorkerDevToolsParams>());
  RunWorkerToplevelScriptForTesting(worker_thread, security_origin.get(),
                                    "// fake source code");
  reporting_proxy.WaitUntilDidEvaluateTopLevelScript();

  scoped_refptr<viz::TestContextProvider> worker_context_provider;
  auto push_frame_on_worker =
      [](WorkerThread* thread, DOMNodeId placeholder_id,
         scoped_refptr<viz::TestContextProvider>* context_provider_out,
         bool is_first_frame, base::WaitableEvent* done_event) {
        ASSERT_TRUE(thread->IsCurrentThread());
        WorkerGlobalScope* scope = To<WorkerGlobalScope>(thread->GlobalScope());
        ScriptState* script_state = scope->ScriptController()->GetScriptState();
        ScriptState::Scope script_scope(script_state);

        OffscreenCanvas* offscreen =
            OffscreenCanvas::FromPlaceholderId(scope, placeholder_id);
        if (is_first_frame) {
          *context_provider_out = viz::TestContextProvider::CreateRaster();
          InitializeSharedGpuContext(context_provider_out->get());
          offscreen = OffscreenCanvas::Create(script_state, 10, 10,
                                              /*client_id=*/0, /*sink_id=*/0,
                                              placeholder_id);
          ASSERT_TRUE(offscreen->GetCanvasRenderingContext(
              scope, CanvasRenderingContext::CanvasRenderingAPI::k2D, {}));
        }
        ASSERT_TRUE(offscreen);
        offscreen->DidDraw(gfx::Rect(0, 0, 5, 5));
        EXPECT_TRUE(offscreen->PushFrameIfNeeded());
        done_event->Signal();
      };

  // Frame 1: Pushing a frame from a worker-thread OffscreenCanvas to a visible
  // placeholder should post UpdatePlaceholderImage to the main thread and
  // trigger an out-of-band notification.
  {
    base::WaitableEvent done;
    PostCrossThreadTask(
        *worker_thread.GetTaskRunner(TaskType::kInternalTest), FROM_HERE,
        CrossThreadBindOnce(
            push_frame_on_worker, CrossThreadUnretained(&worker_thread),
            canvas_id, CrossThreadUnretained(&worker_context_provider),
            /*is_first_frame=*/true, CrossThreadUnretained(&done)));
    done.Wait();
    FlushCompositorTasks();
    EXPECT_TRUE(
        GetChromeClient().layer_tree_host()->TakeHasOutOfBandFrameForTesting());
  }

  // Frame 2: Subsequent frames pushed from the worker thread should also
  // trigger an out-of-band notification.
  {
    base::WaitableEvent done;
    PostCrossThreadTask(
        *worker_thread.GetTaskRunner(TaskType::kInternalTest), FROM_HERE,
        CrossThreadBindOnce(
            push_frame_on_worker, CrossThreadUnretained(&worker_thread),
            canvas_id, CrossThreadUnretained(&worker_context_provider),
            /*is_first_frame=*/false, CrossThreadUnretained(&done)));
    done.Wait();
    FlushCompositorTasks();
    EXPECT_TRUE(
        GetChromeClient().layer_tree_host()->TakeHasOutOfBandFrameForTesting());
  }

  // Clean up the worker-thread GPU context before terminating the worker.
  {
    base::WaitableEvent done;
    PostCrossThreadTask(
        *worker_thread.GetTaskRunner(TaskType::kInternalTest), FROM_HERE,
        CrossThreadBindOnce(
            [](scoped_refptr<viz::TestContextProvider>* context_provider,
               base::WaitableEvent* done_event) {
              SharedGpuContext::Reset();
              context_provider->reset();
              done_event->Signal();
            },
            CrossThreadUnretained(&worker_context_provider),
            CrossThreadUnretained(&done)));
    done.Wait();
  }

  worker_thread.Terminate();
  worker_thread.WaitForShutdownForTesting();
}

}  // namespace blink
