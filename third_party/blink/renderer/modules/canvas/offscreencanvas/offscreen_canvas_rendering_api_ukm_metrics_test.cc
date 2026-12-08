// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/ukm/test_ukm_recorder.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_binding_for_modules.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/html/canvas/canvas_context_creation_attributes_core.h"
#include "third_party/blink/renderer/core/html/canvas/canvas_rendering_context.h"
#include "third_party/blink/renderer/core/html/canvas/html_canvas_element.h"
#include "third_party/blink/renderer/core/offscreencanvas/offscreen_canvas.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/modules/canvas/htmlcanvas/html_canvas_element_module.h"

using testing::Mock;

namespace blink {

class OffscreenCanvasRenderingAPIUkmMetricsTest : public PageTestBase {
 public:
  OffscreenCanvasRenderingAPIUkmMetricsTest();

  void SetUp() override {
    PageTestBase::SetUp();
    GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(
        "<body><canvas id='c'></canvas></body>");
    auto* canvas_element = To<HTMLCanvasElement>(GetElementById("c"));

    DummyExceptionStateForTesting exception_state;
    offscreen_canvas_element_ =
        HTMLCanvasElementModule::transferControlToOffscreen(
            ToScriptStateForMainWorld(GetDocument().GetFrame()),
            *canvas_element, exception_state);
    UpdateAllLifecyclePhasesForTest();
  }

  void CheckContext(CanvasRenderingContext::CanvasRenderingAPI context_type) {
    CanvasContextCreationAttributesCore attributes;
    offscreen_canvas_element_->GetCanvasRenderingContext(
        GetDocument().domWindow(), context_type, attributes);

    auto entries = recorder_.GetEntriesByName(
        ukm::builders::ClientRenderingAPI::kEntryName);
    EXPECT_EQ(1ul, entries.size());
    auto* entry = entries[0].get();
    ukm::TestUkmRecorder::ExpectEntryMetric(
        entry,
        ukm::builders::ClientRenderingAPI::
            kOffscreenCanvas_RenderingContextName,
        static_cast<int>(context_type));
  }

  ukm::TestAutoSetUkmRecorder& Recorder() { return recorder_; }
  OffscreenCanvas* OffscreenCanvasElement() {
    return offscreen_canvas_element_;
  }

 private:
  Persistent<OffscreenCanvas> offscreen_canvas_element_;
  ukm::TestAutoSetUkmRecorder recorder_;
};

OffscreenCanvasRenderingAPIUkmMetricsTest::
    OffscreenCanvasRenderingAPIUkmMetricsTest() = default;

TEST_F(OffscreenCanvasRenderingAPIUkmMetricsTest, OffscreenCanvas2D) {
  CheckContext(CanvasRenderingContext::CanvasRenderingAPI::k2D);
}

TEST_F(OffscreenCanvasRenderingAPIUkmMetricsTest,
       OffscreenCanvasBitmapRenderer) {
  CheckContext(CanvasRenderingContext::CanvasRenderingAPI::kBitmaprenderer);
}

TEST_F(OffscreenCanvasRenderingAPIUkmMetricsTest,
       DeduplicatesSameAPIWithinExecutionContext) {
  CanvasContextCreationAttributesCore attributes;
  ASSERT_NE(OffscreenCanvasElement()->GetCanvasRenderingContext(
                GetDocument().domWindow(),
                CanvasRenderingContext::CanvasRenderingAPI::k2D, attributes),
            nullptr);

  auto* second_offscreen = OffscreenCanvas::Create(
      ToScriptStateForMainWorld(GetDocument().GetFrame()), 10, 10);
  ASSERT_NE(second_offscreen->GetCanvasRenderingContext(
                GetDocument().domWindow(),
                CanvasRenderingContext::CanvasRenderingAPI::k2D, attributes),
            nullptr);

  auto entries = Recorder().GetEntriesByName(
      ukm::builders::ClientRenderingAPI::kEntryName);
  ASSERT_EQ(1ul, entries.size());
  ukm::TestUkmRecorder::ExpectEntryMetric(
      entries[0].get(),
      ukm::builders::ClientRenderingAPI::kOffscreenCanvas_RenderingContextName,
      static_cast<int>(CanvasRenderingContext::CanvasRenderingAPI::k2D));
}

TEST_F(OffscreenCanvasRenderingAPIUkmMetricsTest,
       RecordsDistinctAPIsAndHostTypesSeparately) {
  CanvasContextCreationAttributesCore attributes;
  ASSERT_NE(OffscreenCanvasElement()->GetCanvasRenderingContext(
                GetDocument().domWindow(),
                CanvasRenderingContext::CanvasRenderingAPI::k2D, attributes),
            nullptr);

  auto* second_offscreen = OffscreenCanvas::Create(
      ToScriptStateForMainWorld(GetDocument().GetFrame()), 10, 10);
  ASSERT_NE(second_offscreen->GetCanvasRenderingContext(
                GetDocument().domWindow(),
                CanvasRenderingContext::CanvasRenderingAPI::kBitmaprenderer,
                attributes),
            nullptr);

  auto* html_canvas = MakeGarbageCollected<HTMLCanvasElement>(GetDocument());
  GetDocument().body()->AppendChild(html_canvas);
  ASSERT_NE(html_canvas->GetCanvasRenderingContext(
                GetDocument().GetExecutionContext(), "2d", attributes),
            nullptr);

  auto entries = Recorder().GetEntriesByName(
      ukm::builders::ClientRenderingAPI::kEntryName);
  ASSERT_EQ(3ul, entries.size());
  ukm::TestUkmRecorder::ExpectEntryMetric(
      entries[0].get(),
      ukm::builders::ClientRenderingAPI::kOffscreenCanvas_RenderingContextName,
      static_cast<int>(CanvasRenderingContext::CanvasRenderingAPI::k2D));
  ukm::TestUkmRecorder::ExpectEntryMetric(
      entries[1].get(),
      ukm::builders::ClientRenderingAPI::kOffscreenCanvas_RenderingContextName,
      static_cast<int>(
          CanvasRenderingContext::CanvasRenderingAPI::kBitmaprenderer));
  ukm::TestUkmRecorder::ExpectEntryMetric(
      entries[2].get(),
      ukm::builders::ClientRenderingAPI::kCanvas_RenderingContextName,
      static_cast<int>(CanvasRenderingContext::CanvasRenderingAPI::k2D));
}

// WebGL context creation and DrawnTo UKMs are tested in
// WebGLRenderingContextBaseTest.

}  // namespace blink
