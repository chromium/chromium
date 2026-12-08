// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/containers/span.h"
#include "components/ukm/test_ukm_recorder.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/dom_implementation.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/html/canvas/canvas_context_creation_attributes_core.h"
#include "third_party/blink/renderer/core/html/canvas/canvas_rendering_context.h"
#include "third_party/blink/renderer/core/html/canvas/html_canvas_element.h"
#include "third_party/blink/renderer/core/offscreencanvas/offscreen_canvas.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/platform/wtf/shared_buffer.h"

namespace blink {

class CanvasRenderingAPIUkmMetricsTest : public PageTestBase {
 public:
  CanvasRenderingAPIUkmMetricsTest();

  void SetUp() override {
    PageTestBase::SetUp();
    GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(
        "<body><canvas id='c'></canvas></body>");
    canvas_element_ = To<HTMLCanvasElement>(GetElementById("c"));
    UpdateAllLifecyclePhasesForTest();
  }

  void CheckContext(String context_type,
                    CanvasRenderingContext::CanvasRenderingAPI expected_value) {
    CanvasContextCreationAttributesCore attributes;
    canvas_element_->GetCanvasRenderingContext(
        GetDocument().GetExecutionContext(), context_type, attributes);

    auto entries = recorder_.GetEntriesByName(
        ukm::builders::ClientRenderingAPI::kEntryName);
    EXPECT_EQ(1ul, entries.size());
    auto* entry = entries[0].get();
    ukm::TestUkmRecorder::ExpectEntryMetric(
        entry, ukm::builders::ClientRenderingAPI::kCanvas_RenderingContextName,
        static_cast<int>(expected_value));
  }

  ukm::TestAutoSetUkmRecorder& Recorder() { return recorder_; }
  HTMLCanvasElement* CanvasElement() { return canvas_element_; }

 private:
  ukm::TestAutoSetUkmRecorder recorder_;
  Persistent<HTMLCanvasElement> canvas_element_;
};

CanvasRenderingAPIUkmMetricsTest::CanvasRenderingAPIUkmMetricsTest() = default;

TEST_F(CanvasRenderingAPIUkmMetricsTest, Canvas2D) {
  CheckContext("2d", CanvasRenderingContext::CanvasRenderingAPI::k2D);
}

TEST_F(CanvasRenderingAPIUkmMetricsTest, CanvasBitmapRenderer) {
  CheckContext("bitmaprenderer",
               CanvasRenderingContext::CanvasRenderingAPI::kBitmaprenderer);
}

TEST_F(CanvasRenderingAPIUkmMetricsTest, DeduplicatesSameAPIWithinDocument) {
  CanvasContextCreationAttributesCore attributes;
  ASSERT_NE(CanvasElement()->GetCanvasRenderingContext(
                GetDocument().GetExecutionContext(), "2d", attributes),
            nullptr);

  auto* second_canvas = MakeGarbageCollected<HTMLCanvasElement>(GetDocument());
  GetDocument().body()->AppendChild(second_canvas);
  ASSERT_NE(second_canvas->GetCanvasRenderingContext(
                GetDocument().GetExecutionContext(), "2d", attributes),
            nullptr);

  auto entries = Recorder().GetEntriesByName(
      ukm::builders::ClientRenderingAPI::kEntryName);
  ASSERT_EQ(1ul, entries.size());
  ukm::TestUkmRecorder::ExpectEntryMetric(
      entries[0].get(),
      ukm::builders::ClientRenderingAPI::kCanvas_RenderingContextName,
      static_cast<int>(CanvasRenderingContext::CanvasRenderingAPI::k2D));
}

TEST_F(CanvasRenderingAPIUkmMetricsTest,
       RecordsDistinctAPIsWithinSameDocument) {
  CanvasContextCreationAttributesCore attributes;
  ASSERT_NE(CanvasElement()->GetCanvasRenderingContext(
                GetDocument().GetExecutionContext(), "2d", attributes),
            nullptr);

  auto* second_canvas = MakeGarbageCollected<HTMLCanvasElement>(GetDocument());
  GetDocument().body()->AppendChild(second_canvas);
  ASSERT_NE(
      second_canvas->GetCanvasRenderingContext(
          GetDocument().GetExecutionContext(), "bitmaprenderer", attributes),
      nullptr);

  auto entries = Recorder().GetEntriesByName(
      ukm::builders::ClientRenderingAPI::kEntryName);
  ASSERT_EQ(2ul, entries.size());
  ukm::TestUkmRecorder::ExpectEntryMetric(
      entries[0].get(),
      ukm::builders::ClientRenderingAPI::kCanvas_RenderingContextName,
      static_cast<int>(CanvasRenderingContext::CanvasRenderingAPI::k2D));
  ukm::TestUkmRecorder::ExpectEntryMetric(
      entries[1].get(),
      ukm::builders::ClientRenderingAPI::kCanvas_RenderingContextName,
      static_cast<int>(
          CanvasRenderingContext::CanvasRenderingAPI::kBitmaprenderer));
}

TEST_F(CanvasRenderingAPIUkmMetricsTest,
       DeduplicatesAcrossCreateHTMLDocumentSharingExecutionContext) {
  CanvasContextCreationAttributesCore attributes;
  ASSERT_NE(CanvasElement()->GetCanvasRenderingContext(
                GetDocument().GetExecutionContext(), "2d", attributes),
            nullptr);

  Document* data_doc = GetDocument().implementation().createHTMLDocument();
  ASSERT_EQ(data_doc->GetExecutionContext(),
            GetDocument().GetExecutionContext());

  auto* data_canvas = MakeGarbageCollected<HTMLCanvasElement>(*data_doc);
  ASSERT_NE(data_canvas->GetCanvasRenderingContext(
                GetDocument().GetExecutionContext(), "2d", attributes),
            nullptr);

  auto entries = Recorder().GetEntriesByName(
      ukm::builders::ClientRenderingAPI::kEntryName);
  ASSERT_EQ(1ul, entries.size());
  EXPECT_EQ(entries[0]->source_id, GetDocument().UkmSourceID());
  ukm::TestUkmRecorder::ExpectEntryMetric(
      entries[0].get(),
      ukm::builders::ClientRenderingAPI::kCanvas_RenderingContextName,
      static_cast<int>(CanvasRenderingContext::CanvasRenderingAPI::k2D));
}

TEST_F(CanvasRenderingAPIUkmMetricsTest,
       CreateHTMLDocumentBeforeMainDocumentUsesWindowSourceId) {
  CanvasContextCreationAttributesCore attributes;
  Document* data_doc = GetDocument().implementation().createHTMLDocument();
  ASSERT_EQ(data_doc->GetExecutionContext(),
            GetDocument().GetExecutionContext());
  ASSERT_NE(data_doc->UkmSourceID(), GetDocument().UkmSourceID());

  auto* data_canvas = MakeGarbageCollected<HTMLCanvasElement>(*data_doc);
  ASSERT_NE(data_canvas->GetCanvasRenderingContext(
                GetDocument().GetExecutionContext(), "2d", attributes),
            nullptr);
  ASSERT_NE(CanvasElement()->GetCanvasRenderingContext(
                GetDocument().GetExecutionContext(), "2d", attributes),
            nullptr);

  auto entries = Recorder().GetEntriesByName(
      ukm::builders::ClientRenderingAPI::kEntryName);
  ASSERT_EQ(1ul, entries.size());
  EXPECT_EQ(entries[0]->source_id, GetDocument().UkmSourceID());
  ukm::TestUkmRecorder::ExpectEntryMetric(
      entries[0].get(),
      ukm::builders::ClientRenderingAPI::kCanvas_RenderingContextName,
      static_cast<int>(CanvasRenderingContext::CanvasRenderingAPI::k2D));
}

TEST_F(CanvasRenderingAPIUkmMetricsTest, ResetsDeduplicationOnWindowReuse) {
  CanvasContextCreationAttributesCore attributes;
  LocalDOMWindow* initial_window = GetDocument().domWindow();
  const ukm::SourceId initial_source_id = GetDocument().UkmSourceID();

  ASSERT_NE(CanvasElement()->GetCanvasRenderingContext(
                GetDocument().GetExecutionContext(), "2d", attributes),
            nullptr);

  // Install a new Document on the same LocalDOMWindow via ClearForReuse().
  scoped_refptr<SharedBuffer> data = SharedBuffer::Create(
      base::byte_span_from_cstring("<body><canvas id='c2'></canvas></body>"));
  GetFrame().ForceSynchronousDocumentInstall(AtomicString("text/html"), *data);
  ASSERT_EQ(GetDocument().domWindow(), initial_window);
  const ukm::SourceId new_source_id = GetDocument().UkmSourceID();
  ASSERT_NE(new_source_id, initial_source_id);

  auto* second_canvas = To<HTMLCanvasElement>(GetElementById("c2"));
  ASSERT_NE(second_canvas, nullptr);
  ASSERT_NE(second_canvas->GetCanvasRenderingContext(
                GetDocument().GetExecutionContext(), "2d", attributes),
            nullptr);

  auto entries = Recorder().GetEntriesByName(
      ukm::builders::ClientRenderingAPI::kEntryName);
  ASSERT_EQ(2ul, entries.size());
  EXPECT_EQ(entries[0]->source_id, initial_source_id);
  ukm::TestUkmRecorder::ExpectEntryMetric(
      entries[0].get(),
      ukm::builders::ClientRenderingAPI::kCanvas_RenderingContextName,
      static_cast<int>(CanvasRenderingContext::CanvasRenderingAPI::k2D));
  EXPECT_EQ(entries[1]->source_id, new_source_id);
  ukm::TestUkmRecorder::ExpectEntryMetric(
      entries[1].get(),
      ukm::builders::ClientRenderingAPI::kCanvas_RenderingContextName,
      static_cast<int>(CanvasRenderingContext::CanvasRenderingAPI::k2D));
}

// WebGL context creation and DrawnTo UKMs are tested in
// WebGLRenderingContextBaseTest.

}  // namespace blink
