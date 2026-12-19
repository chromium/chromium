// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/canvas/offscreencanvas2d/offscreen_canvas_rendering_context_2d.h"

#include "base/test/scoped_feature_list.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_image_bitmap_options.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_image_encode_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_begin_layer_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_blob_htmlcanvaselement_htmlimageelement_htmlvideoelement_imagebitmap_imagedata_offscreencanvas_svgimageelement_videoframe.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_cssimagevalue_htmlcanvaselement_htmlimageelement_htmlvideoelement_imagebitmap_offscreencanvas_svgimageelement_videoframe.h"
#include "third_party/blink/renderer/core/accessibility/ax_context.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/html/canvas/canvas_rendering_context.h"
#include "third_party/blink/renderer/core/html/canvas/html_canvas_element.h"
#include "third_party/blink/renderer/core/html/canvas/image_data.h"
#include "third_party/blink/renderer/core/offscreencanvas/offscreen_canvas.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/modules/canvas/htmlcanvas/html_canvas_element_module.h"
#include "third_party/blink/renderer/modules/canvas/imagebitmap/image_bitmap_factories.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "ui/accessibility/accessibility_features.h"

namespace blink {
namespace {

OffscreenCanvasRenderingContext2D* GetContext(V8TestingScope& scope,
                                              OffscreenCanvas* host) {
  CanvasRenderingContext* context = host->GetCanvasRenderingContext(
      scope.GetExecutionContext(),
      CanvasRenderingContext::CanvasRenderingAPI::k2D,
      CanvasContextCreationAttributesCore());
  CHECK(context->IsRenderingContext2D());
  return static_cast<OffscreenCanvasRenderingContext2D*>(context);
}

TEST(OffscreenCanvasHostTest,
     TransferToOffscreenThrowsErrorsProducedByContext) {
  test::TaskEnvironment task_environment_;
  ScopedCanvas2dLayersForTest layer_feature(/*enabled=*/true);
  V8TestingScope scope;
  auto* host = OffscreenCanvas::Create(scope.GetScriptState(), /*width=*/1,
                                       /*height=*/1);
  OffscreenCanvasRenderingContext2D* context = GetContext(scope, host);

  // Make the context implementation of `transferToImageBitmap` fail by doing
  // an invalid operation (call `transferToImageBitmap` inside a layer).
  NonThrowableExceptionState no_exception;
  context->beginLayer(scope.GetScriptState(), BeginLayerOptions::Create(),
                      no_exception);
  host->transferToImageBitmap(scope.GetScriptState(),
                              scope.GetExceptionState());
  EXPECT_EQ(scope.GetExceptionState().CodeAs<DOMExceptionCode>(),
            DOMExceptionCode::kInvalidStateError);
}

TEST(OffscreenCanvasHostTest, TransferToOffscreenThrowsUnknownErrorAsFallback) {
  test::TaskEnvironment task_environment;
  ScopedCanvas2dLayersForTest layer_feature(/*enabled=*/true);
  V8TestingScope scope;
  // Make `transferToImageBitmap` fail by creating the canvas that is too big.
  auto* host =
      OffscreenCanvas::Create(scope.GetScriptState(), /*width=*/100000000,
                              /*height=*/100000000);
  // A context must exist for `transferToImageBitmap` to work.
  GetContext(scope, host);

  host->transferToImageBitmap(scope.GetScriptState(),
                              scope.GetExceptionState());
  EXPECT_EQ(scope.GetExceptionState().CodeAs<DOMExceptionCode>(),
            DOMExceptionCode::kUnknownError);
}

class OffscreenCanvasRenderingContext2DTest : public testing::Test {
 protected:
  void TearDown() override {
    CanvasRenderingContext::GetCanvasPerformanceMonitor().ResetForTesting();
    testing::Test::TearDown();
  }

  test::TaskEnvironment task_environment_;
};

TEST_F(OffscreenCanvasRenderingContext2DTest, TransferToOffscreenThrowsInLayers) {
  ScopedCanvas2dLayersForTest layer_feature(/*enabled=*/true);
  V8TestingScope scope;
  auto* host = OffscreenCanvas::Create(scope.GetScriptState(), /*width=*/10,
                                       /*height=*/10);
  OffscreenCanvasRenderingContext2D* context = GetContext(scope, host);
  NonThrowableExceptionState no_exception;
  // `TransferToImageBitmap` shouldn't throw on it's own.
  context->TransferToImageBitmap(scope.GetScriptState(), no_exception);
  // Make sure the exception isn't caused by calling the function twice.
  context->TransferToImageBitmap(scope.GetScriptState(), no_exception);
  // Calling again inside a layer should throw.
  context->beginLayer(scope.GetScriptState(), BeginLayerOptions::Create(),
                      no_exception);
  context->TransferToImageBitmap(scope.GetScriptState(),
                                 scope.GetExceptionState());
  EXPECT_EQ(scope.GetExceptionState().CodeAs<DOMExceptionCode>(),
            DOMExceptionCode::kInvalidStateError);
}

// Checks `convertToBlob` throws an exception if called inside a layer.
TEST_F(OffscreenCanvasRenderingContext2DTest, UnclosedLayerConvertToBlob) {
  ScopedCanvas2dLayersForTest layer_feature(/*enabled=*/true);
  V8TestingScope scope;
  auto* host = OffscreenCanvas::Create(scope.GetScriptState(), /*width=*/10,
                                       /*height=*/10);
  OffscreenCanvasRenderingContext2D* context = GetContext(scope, host);

  NonThrowableExceptionState no_exception;
  auto* options = ImageEncodeOptions::Create();

  context->beginLayer(scope.GetScriptState(), BeginLayerOptions::Create(),
                      no_exception);

  // Throws inside layers:
  host->convertToBlob(scope.GetScriptState(), options,
                      scope.GetExceptionState());
  EXPECT_EQ(scope.GetExceptionState().CodeAs<DOMExceptionCode>(),
            DOMExceptionCode::kInvalidStateError);

  context->endLayer(no_exception);

  // Doesn't throw outside layers:
  host->convertToBlob(scope.GetScriptState(), options, no_exception);
}

// Checks `CreateImageBitmap` throws an exception if called inside a layer.
TEST_F(OffscreenCanvasRenderingContext2DTest, UnclosedLayerCreateImageBitmap) {
  ScopedCanvas2dLayersForTest layer_feature(/*enabled=*/true);
  V8TestingScope scope;
  auto* host = OffscreenCanvas::Create(scope.GetScriptState(), /*width=*/10,
                                       /*height=*/10);
  OffscreenCanvasRenderingContext2D* context = GetContext(scope, host);

  NonThrowableExceptionState no_exception;
  auto* image = MakeGarbageCollected<V8ImageBitmapSource>(host);
  auto* options = ImageBitmapOptions::Create();

  context->beginLayer(scope.GetScriptState(), BeginLayerOptions::Create(),
                      no_exception);

  // Throws inside layers:
  ImageBitmapFactories::CreateImageBitmap(scope.GetScriptState(), image,
                                          options, scope.GetExceptionState());
  EXPECT_EQ(scope.GetExceptionState().CodeAs<DOMExceptionCode>(),
            DOMExceptionCode::kInvalidStateError);

  context->endLayer(no_exception);

  // Doesn't throw outside layers:
  ImageBitmapFactories::CreateImageBitmap(scope.GetScriptState(), image,
                                          options, no_exception);
}

// Checks `createPattern` throws an exception the source has unclosed layers.
TEST_F(OffscreenCanvasRenderingContext2DTest, UnclosedLayerCreatePattern) {
  ScopedCanvas2dLayersForTest layer_feature(/*enabled=*/true);
  V8TestingScope scope;
  auto* host = OffscreenCanvas::Create(scope.GetScriptState(), /*width=*/10,
                                       /*height=*/10);
  OffscreenCanvasRenderingContext2D* context = GetContext(scope, host);

  NonThrowableExceptionState no_exception;
  auto* image = MakeGarbageCollected<V8CanvasImageSource>(host);

  context->beginLayer(scope.GetScriptState(), BeginLayerOptions::Create(),
                      no_exception);

  // Throws inside layers:
  context->createPattern(image, "repeat", scope.GetExceptionState());
  EXPECT_EQ(scope.GetExceptionState().CodeAs<DOMExceptionCode>(),
            DOMExceptionCode::kInvalidStateError);

  context->endLayer(no_exception);

  // Doesn't throw outside layers:
  context->createPattern(image, "repeat", no_exception);
}

// Checks `drawImage` throws an exception the source has unclosed layers.
TEST_F(OffscreenCanvasRenderingContext2DTest, UnclosedLayerDrawImage) {
  ScopedCanvas2dLayersForTest layer_feature(/*enabled=*/true);
  V8TestingScope scope;
  auto* host = OffscreenCanvas::Create(scope.GetScriptState(), /*width=*/10,
                                       /*height=*/10);
  OffscreenCanvasRenderingContext2D* context = GetContext(scope, host);

  NonThrowableExceptionState no_exception;
  auto* image = MakeGarbageCollected<V8CanvasImageSource>(host);

  context->beginLayer(scope.GetScriptState(), BeginLayerOptions::Create(),
                      no_exception);

  // Throws inside layers:
  context->drawImage(image, /*x=*/0, /*y=*/0, scope.GetExceptionState());
  EXPECT_EQ(scope.GetExceptionState().CodeAs<DOMExceptionCode>(),
            DOMExceptionCode::kInvalidStateError);

  context->endLayer(no_exception);

  // Doesn't throw outside layers:
  context->drawImage(image, /*x=*/0, /*y=*/0, no_exception);
}

// Checks `getImageData` throws an exception if called inside a layer.
TEST_F(OffscreenCanvasRenderingContext2DTest, UnclosedLayerGetImageData) {
  ScopedCanvas2dLayersForTest layer_feature(/*enabled=*/true);
  V8TestingScope scope;
  auto* host = OffscreenCanvas::Create(scope.GetScriptState(), /*width=*/10,
                                       /*height=*/10);
  OffscreenCanvasRenderingContext2D* context = GetContext(scope, host);
  NonThrowableExceptionState no_exception;

  context->beginLayer(scope.GetScriptState(), BeginLayerOptions::Create(),
                      no_exception);

  // Throws inside layers:
  context->getImageData(/*sx=*/0, /*sy=*/0, /*sw=*/1, /*sh=*/1,
                        scope.GetExceptionState());
  EXPECT_EQ(scope.GetExceptionState().CodeAs<DOMExceptionCode>(),
            DOMExceptionCode::kInvalidStateError);

  context->endLayer(no_exception);

  // Doesn't throw outside layers:
  context->getImageData(/*sx=*/0, /*sy=*/0, /*sw=*/1, /*sh=*/1, no_exception);
}

// Checks `putImageData` throws an exception if called inside a layer.
TEST_F(OffscreenCanvasRenderingContext2DTest, UnclosedLayerPutImageData) {
  ScopedCanvas2dLayersForTest layer_feature(/*enabled=*/true);
  V8TestingScope scope;
  auto* host = OffscreenCanvas::Create(scope.GetScriptState(), /*width=*/10,
                                       /*height=*/10);
  OffscreenCanvasRenderingContext2D* context = GetContext(scope, host);

  NonThrowableExceptionState no_exception;
  ImageData* image_data =
      ImageData::Create(context->Width(), context->Height(), no_exception);

  context->beginLayer(scope.GetScriptState(), BeginLayerOptions::Create(),
                      no_exception);

  // Throws inside layers:
  context->putImageData(image_data, /*dx=*/0, /*dy=*/0,
                        scope.GetExceptionState());
  EXPECT_EQ(scope.GetExceptionState().CodeAs<DOMExceptionCode>(),
            DOMExceptionCode::kInvalidStateError);

  context->endLayer(no_exception);

  // Doesn't throw outside layers:
  context->putImageData(image_data, /*dx=*/0, /*dy=*/0, no_exception);
}

// Checks `transferToImageBitmap` throws an exception if called inside a layer.
TEST_F(OffscreenCanvasRenderingContext2DTest,
       UnclosedLayerTransferToImageBitmap) {
  ScopedCanvas2dLayersForTest layer_feature(/*enabled=*/true);
  V8TestingScope scope;
  auto* host = OffscreenCanvas::Create(scope.GetScriptState(), /*width=*/10,
                                       /*height=*/10);
  OffscreenCanvasRenderingContext2D* context = GetContext(scope, host);
  NonThrowableExceptionState no_exception;

  context->beginLayer(scope.GetScriptState(), BeginLayerOptions::Create(),
                      no_exception);

  // Throws inside layers:
  host->transferToImageBitmap(scope.GetScriptState(),
                              scope.GetExceptionState());
  EXPECT_EQ(scope.GetExceptionState().CodeAs<DOMExceptionCode>(),
            DOMExceptionCode::kInvalidStateError);

  context->endLayer(no_exception);

  // Doesn't throw outside layers:
  host->transferToImageBitmap(scope.GetScriptState(), no_exception);
}

// Regression test for https://crbug.com/1509382.
TEST_F(OffscreenCanvasRenderingContext2DTest, NoCrashOnDocumentShutdown) {
  V8TestingScope scope;
  auto* host = OffscreenCanvas::Create(scope.GetScriptState(), /*width=*/10,
                                       /*height=*/10);
  OffscreenCanvasRenderingContext2D* context = GetContext(scope, host);
  context->setFont("12px Ahem");
  scope.GetDocument().Shutdown();
  context->measureText("hello world");
}

TEST_F(OffscreenCanvasRenderingContext2DTest, AccessibilityCanvasAnnotation) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(::features::kAccessibilityCanvas);

  V8TestingScope scope;

  // Enable scripts.
  scope.GetDocument().GetPage()->GetSettings().SetScriptEnabled(true);

  // Create HTMLCanvasElement via HTML.
  scope.GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(
      "<body><canvas id='c'></canvas></body>");
  auto* canvas = To<HTMLCanvasElement>(
      scope.GetDocument().getElementById(AtomicString("c")));
  ASSERT_TRUE(canvas);
  canvas->SetIsDisplayed(true);

  // Transfer control to OffscreenCanvas and get context FIRST.
  NonThrowableExceptionState exception_state;
  OffscreenCanvas* offscreen_canvas =
      HTMLCanvasElementModule::transferControlToOffscreen(
          scope.GetScriptState(), *canvas, exception_state);
  ASSERT_TRUE(offscreen_canvas);

  OffscreenCanvasRenderingContext2D* context =
      GetContext(scope, offscreen_canvas);
  ASSERT_TRUE(context);

  // Enable accessibility AFTER context is created.
  AXContext ax_context(scope.GetDocument(), ui::kAXModeComplete);

  // Force layout update to ensure AX objects are created.
  scope.GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  // Check if accessibility manager is created.
  ASSERT_TRUE(canvas->GetAccessibilityManagerForTesting());
  // Check if it should capture rendered text.
  ASSERT_TRUE(canvas->ShouldCaptureRenderedText());

  // OffscreenCanvas should also want to capture text.
  ASSERT_TRUE(offscreen_canvas->ShouldCaptureRenderedText());

  // Initially, canvas annotation should be empty.
  EXPECT_TRUE(canvas->CanvasAnnotation().empty());

  // Draw some text on OffscreenCanvas.
  context->fillText("Hello", 0, 0);
  canvas->GetAccessibilityManagerForTesting()->UpdateAnnotation();

  // Since we are on the main thread, the text recording should be synchronous.
  EXPECT_EQ(canvas->CanvasAnnotation(), "Hello");

  // Draw more text.
  context->fillText("World", 50, 0);
  canvas->GetAccessibilityManagerForTesting()->UpdateAnnotation();
  EXPECT_EQ(canvas->CanvasAnnotation(), "Hello World");

  // Clear rect.
  context->clearRect(40, -10, 60, 20);
  canvas->GetAccessibilityManagerForTesting()->UpdateAnnotation();
  EXPECT_EQ(canvas->CanvasAnnotation(), "Hello");

  // Full clear.
  context->clearRect(0, 0, offscreen_canvas->width(),
                     offscreen_canvas->height());
  canvas->GetAccessibilityManagerForTesting()->UpdateAnnotation();
  EXPECT_TRUE(canvas->CanvasAnnotation().empty());
}

TEST_F(OffscreenCanvasRenderingContext2DTest, WillDrawTracksText) {
  V8TestingScope scope;
  scope.GetDocument().GetPage()->GetSettings().SetScriptEnabled(true);
  auto* host = OffscreenCanvas::Create(scope.GetScriptState(), /*width=*/100,
                                       /*height=*/100);
  OffscreenCanvasRenderingContext2D* context = GetContext(scope, host);
  context->setFont("12px Ahem");
  EXPECT_FALSE(context->did_draw_text_for_testing());

  // Non-text drawing should not set did_draw_text_.
  context->fillRect(0, 0, 10, 10);
  EXPECT_FALSE(context->did_draw_text_for_testing());

  // Text drawing must set did_draw_text_ to true via
  // CanvasRenderingContext::DidDraw.
  context->fillText("Hello", 10, 10);
  EXPECT_TRUE(context->did_draw_text_for_testing());
}

TEST_F(OffscreenCanvasRenderingContext2DTest,
       SaveRestoreWithoutDrawsBoundsRecording) {
  V8TestingScope scope;
  auto* host = OffscreenCanvas::Create(scope.GetScriptState(), /*width=*/10,
                                       /*height=*/10);
  OffscreenCanvasRenderingContext2D* context = GetContext(scope, host);
  NonThrowableExceptionState exception_state;

  // Prime the recorder so max_recorded_op_bytes() reflects the active backend.
  context->save();
  context->restore(exception_state);
  const size_t max_bytes = context->max_recorded_op_bytes();

  const size_t kPairs = (max_bytes / 16) + 1024;
  for (size_t i = 0; i < kPairs; ++i) {
    context->save();
    context->restore(exception_state);
  }
  EXPECT_LE(context->Recorder()->ReleasableOpBytesUsed(), max_bytes);
  EXPECT_FALSE(context->Recorder()->HasReleasableDrawOps());
}

}  // namespace
}  // namespace blink
