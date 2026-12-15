// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <limits>
#include <vector>

#include "base/memory/scoped_refptr.h"
#include "build/build_config.h"
#include "cc/paint/paint_op_buffer.h"
#include "cc/paint/refcounted_buffer.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_blob_callback.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_image_bitmap_options.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_image_data_settings.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_element_elementimage.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_float16array_float32array_uint8clampedarray.h"  // IWYU pragma: keep
#include "third_party/blink/renderer/bindings/modules/v8/v8_begin_layer_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_typedefs.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_blob_htmlcanvaselement_htmlimageelement_htmlvideoelement_imagebitmap_imagedata_offscreencanvas_svgimageelement_videoframe.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_cssimagevalue_htmlcanvaselement_htmlimageelement_htmlvideoelement_imagebitmap_offscreencanvas_svgimageelement_videoframe.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/html/canvas/canvas_context_creation_attributes_core.h"
#include "third_party/blink/renderer/core/html/canvas/canvas_performance_monitor.h"
#include "third_party/blink/renderer/core/html/canvas/canvas_rendering_context.h"
#include "third_party/blink/renderer/core/html/canvas/html_canvas_element.h"
#include "third_party/blink/renderer/core/html/canvas/image_data.h"
#include "third_party/blink/renderer/core/html/html_image_element.h"
#include "third_party/blink/renderer/core/imagebitmap/image_bitmap.h"
#include "third_party/blink/renderer/core/layout/geometry/physical_rect.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/core/loader/resource/image_resource_content.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/core/typed_arrays/array_buffer_view_helpers.h"
#include "third_party/blink/renderer/core/typed_arrays/dom_typed_array.h"
#include "third_party/blink/renderer/modules/canvas/canvas2d/canvas_rendering_context_2d.h"
#include "third_party/blink/renderer/modules/canvas/canvas2d/canvas_style_test_utils.h"
#include "third_party/blink/renderer/modules/canvas/canvas2d/mesh_2d_index_buffer.h"
#include "third_party/blink/renderer/modules/canvas/canvas2d/mesh_2d_uv_buffer.h"
#include "third_party/blink/renderer/modules/canvas/canvas2d/mesh_2d_vertex_buffer.h"
#include "third_party/blink/renderer/modules/canvas/imagebitmap/image_bitmap_factories.h"
#include "third_party/blink/renderer/modules/canvas/imagebitmap/image_bitmap_rendering_context.h"
#include "third_party/blink/renderer/platform/bindings/exception_code.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/graphics/canvas_drawable_paint_record.h"
#include "third_party/blink/renderer/platform/graphics/image_orientation.h"
#include "third_party/blink/renderer/platform/graphics/paint/drawing_recorder.h"
#include "third_party/blink/renderer/platform/graphics/paint/paint_record_builder.h"
#include "third_party/blink/renderer/platform/graphics/unaccelerated_static_bitmap_image.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/casting.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkImage.h"
#include "third_party/skia/include/core/SkPoint.h"
#include "third_party/skia/include/core/SkRect.h"
#include "v8/include/v8-context.h"
#include "v8/include/v8-local-handle.h"

// GoogleTest expectation macros trigger a bug in IWYU:
// https://github.com/include-what-you-use/include-what-you-use/issues/1546
// IWYU pragma: no_include <string>
// IWYU pragma: no_include <tuple>

namespace v8 {
class Isolate;
}  // namespace v8

namespace blink {

class CanvasRenderingContext2DAPITest : public PageTestBase {
 public:
  ScriptState* GetScriptState() {
    return ToScriptStateForMainWorld(GetDocument().GetFrame());
  }
  v8::Isolate* GetIsolate() { return GetScriptState()->GetIsolate(); }
  CanvasRenderingContext2D* Context2D() const;

 protected:
  CanvasRenderingContext2DAPITest();
  void SetUp() override;
  void TearDown() override;

  HTMLCanvasElement& CanvasElement() const { return *canvas_element_; }

  void CreateContext();

 private:
  Persistent<HTMLCanvasElement> canvas_element_;
};

CanvasRenderingContext2DAPITest::CanvasRenderingContext2DAPITest() = default;

CanvasRenderingContext2D* CanvasRenderingContext2DAPITest::Context2D() const {
  // If the following check fails, perhaps you forgot to call createContext
  // in your test?
  EXPECT_NE(nullptr, CanvasElement().RenderingContext());
  EXPECT_TRUE(CanvasElement().RenderingContext()->IsRenderingContext2D());
  return static_cast<CanvasRenderingContext2D*>(
      CanvasElement().RenderingContext());
}

void CanvasRenderingContext2DAPITest::CreateContext() {
  String canvas_type("2d");
  CanvasContextCreationAttributesCore attributes;
  attributes.alpha = true;
  canvas_element_->GetCanvasRenderingContext(
      ExecutionContext::From(GetScriptState()), canvas_type, attributes);
  Context2D();  // Calling this for the checks
}

void CanvasRenderingContext2DAPITest::SetUp() {
  PageTestBase::SetUp();
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(
      "<body><canvas id='c'></canvas></body>");
  UpdateAllLifecyclePhasesForTest();
  canvas_element_ = To<HTMLCanvasElement>(GetElementById("c"));
}

void CanvasRenderingContext2DAPITest::TearDown() {
  PageTestBase::TearDown();
  CanvasRenderingContext::GetCanvasPerformanceMonitor().ResetForTesting();
}

TEST_F(CanvasRenderingContext2DAPITest, SetShadowColor_Clamping) {
  CreateContext();

  Context2D()->setShadowColor("rgba(0,0,0,0)");
  EXPECT_EQ(String("rgba(0, 0, 0, 0)"), Context2D()->shadowColor());
  Context2D()->setShadowColor("rgb(0,0,0)");
  EXPECT_EQ(String("#000000"), Context2D()->shadowColor());
  Context2D()->setShadowColor("rgb(0,999,0)");
  EXPECT_EQ(String("#00ff00"), Context2D()->shadowColor());
  Context2D()->setShadowColor(
      "rgb(0,"
      "999999999999999999999999999999999999999999999999999999999999999999999999"
      "999999999999999999999999999999999999999999999999999999999999999999999999"
      "999999999999999999999999999999999999999999999999999999999999999999999999"
      "999999999999999999999999999999999999999999999999999999999999999999999999"
      "999999999999999999999999999999999999999999999999999999999999999999999999"
      "999999999999999999999999999999999999999999999999999999999999999999999999"
      "999999999999999999999999999999999999999999999999999999999999999999999999"
      ",0)");
  EXPECT_EQ(String("#00ff00"), Context2D()->shadowColor());
  Context2D()->setShadowColor("rgb(0,0,256)");
  EXPECT_EQ(String("#0000ff"), Context2D()->shadowColor());
  Context2D()->setShadowColor(
      "rgb(999999999999999999999999,0,-9999999999999999999999999999)");
  EXPECT_EQ(String("#ff0000"), Context2D()->shadowColor());
  Context2D()->setShadowColor(
      "rgba("
      "999999999999999999999999999999999999999999999999999999999999999999999999"
      "9999999999,9,0,1)");
  EXPECT_EQ(String("#ff0900"), Context2D()->shadowColor());
  Context2D()->setShadowColor(
      "rgba("
      "999999999999999999999999999999999999999999999999999999999999999999999999"
      "9999999999,9,0,-99999999999999999999999999999999999999)");
  EXPECT_EQ(String("rgba(255, 9, 0, 0)"), Context2D()->shadowColor());
  Context2D()->setShadowColor(
      "rgba(7,"
      "999999999999999999999999999999999999999999999999999999999999999999999999"
      "9999999999,0,"
      "999999999999999999999999999999999999999999999999999999999999999999999999"
      "999999999999999999999999999999999999999999999999999999999999999999999999"
      "999999999999999999999999999999999999999999999999999999999999999999999999"
      "999999999999999999999999999999999999999999999999999999999999999999999999"
      "999999999999999999999999999999999999999999999999999999999999999999999999"
      "999999999999999999999999999999999999999999999999999999999999999999999999"
      "999999999999999999999999999999999999999999999999999999999999999999999999"
      "99999999999999999)");
  EXPECT_EQ(String("#07ff00"), Context2D()->shadowColor());
  Context2D()->setShadowColor(
      "rgba(-7,"
      "999999999999999999999999999999999999999999999999999999999999999999999999"
      "9999999999,0,"
      "999999999999999999999999999999999999999999999999999999999999999999999999"
      "999999999999999999999999999999999999999999999999999999999999999999999999"
      "999999999999999999999999999999999999999999999999999999999999999999999999"
      "999999999999999999999999999999999999999999999999999999999999999999999999"
      "999999999999999999999999999999999999999999999999999999999999999999999999"
      "999999999999999999999999999999999999999999999999999999999999999999999999"
      "999999999999999999999999999999999999999999999999999999999999999999999999"
      "99999999999999999)");
  EXPECT_EQ(String("#00ff00"), Context2D()->shadowColor());
  Context2D()->setShadowColor("rgba(0%,100%,0%,0.4)");
  EXPECT_EQ(String("rgba(0, 255, 0, 0.4)"), Context2D()->shadowColor());
}

String TrySettingStrokeStyle(CanvasRenderingContext2DAPITest* test,
                             const String& value) {
  SetStrokeStyleString(test->Context2D(), test->GetScriptState(), "#666");
  SetStrokeStyleString(test->Context2D(), test->GetScriptState(), value);
  return GetStrokeStyleAsString(test->Context2D(), test->GetScriptState());
}

String TrySettingFillStyle(CanvasRenderingContext2DAPITest* test,
                           const String& value) {
  SetFillStyleString(test->Context2D(), test->GetScriptState(), "#666");
  SetFillStyleString(test->Context2D(), test->GetScriptState(), value);
  return GetFillStyleAsString(test->Context2D(), test->GetScriptState());
}

String TrySettingShadowColor(CanvasRenderingContext2D* ctx,
                             const String& value) {
  ctx->setShadowColor("#666");
  ctx->setShadowColor(value);
  return ctx->shadowColor();
}

void TrySettingColor(CanvasRenderingContext2DAPITest* test,
                     const String& value,
                     const String& expected) {
  EXPECT_EQ(expected, TrySettingStrokeStyle(test, value));
  EXPECT_EQ(expected, TrySettingFillStyle(test, value));
  EXPECT_EQ(expected, TrySettingShadowColor(test->Context2D(), value));
}

TEST_F(CanvasRenderingContext2DAPITest, ColorSerialization) {
  v8::HandleScope handle_scope(GetIsolate());

  CreateContext();
  // Check round trips
  TrySettingColor(this, "transparent", "rgba(0, 0, 0, 0)");
  TrySettingColor(this, "red", "#ff0000");
  TrySettingColor(this, "white", "#ffffff");
  TrySettingColor(this, "", "#666666");
  TrySettingColor(this, "RGBA(0, 0, 0, 0)", "rgba(0, 0, 0, 0)");
  TrySettingColor(this, "rgba(0,255,0,1.0)", "#00ff00");
  TrySettingColor(this, "rgba(1,2,3,0.4)", "rgba(1, 2, 3, 0.4)");
  TrySettingColor(this, "RgB(1,2,3)", "#010203");
  TrySettingColor(this, "rGbA(1,2,3,0)", "rgba(1, 2, 3, 0)");
}

TEST_F(CanvasRenderingContext2DAPITest, DefaultAttributeValues) {
  v8::HandleScope handle_scope(GetIsolate());

  CreateContext();

  EXPECT_EQ(String("#000000"),
            GetStrokeStyleAsString(Context2D(), GetScriptState()));

  EXPECT_EQ(String("#000000"),
            GetFillStyleAsString(Context2D(), GetScriptState()));

  EXPECT_EQ(String("rgba(0, 0, 0, 0)"), Context2D()->shadowColor());
}

TEST_F(CanvasRenderingContext2DAPITest, LineDashStateSave) {
  CreateContext();

  Vector<double> simple_dash;
  simple_dash.push_back(4);
  simple_dash.push_back(2);

  Context2D()->setLineDash(simple_dash);
  EXPECT_EQ(simple_dash, Context2D()->getLineDash());
  Context2D()->save();
  // Realize the save.
  Context2D()->scale(2, 2);
  EXPECT_EQ(simple_dash, Context2D()->getLineDash());
  NonThrowableExceptionState exception_state;
  Context2D()->restore(exception_state);
  EXPECT_EQ(simple_dash, Context2D()->getLineDash());
}

TEST_F(CanvasRenderingContext2DAPITest, CreateImageData) {
  CreateContext();

  NonThrowableExceptionState exception_state;

  // create a 100x50 imagedata and fill it with white pixels
  ImageDataSettings* settings = ImageDataSettings::Create();
  ImageData* image_data =
      Context2D()->createImageData(100, 50, settings, exception_state);
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_EQ(100, image_data->width());
  EXPECT_EQ(50, image_data->height());

  std::ranges::fill(image_data->data()->GetAsUint8ClampedArray()->AsSpan(),
                    255);

  EXPECT_EQ(255, image_data->data()->GetAsUint8ClampedArray()->AsSpan()[32]);

  // createImageData(imageData) should create a new ImageData of the same size
  // as 'imageData' but filled with transparent black

  ImageData* same_size_image_data =
      Context2D()->createImageData(image_data, exception_state);
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_EQ(100, same_size_image_data->width());
  EXPECT_EQ(50, same_size_image_data->height());
  EXPECT_EQ(
      0, same_size_image_data->data()->GetAsUint8ClampedArray()->AsSpan()[32]);

  // createImageData(width, height) takes the absolute magnitude of the size
  // arguments

  ImageData* imgdata1 =
      Context2D()->createImageData(10, 20, settings, exception_state);
  EXPECT_FALSE(exception_state.HadException());
  ImageData* imgdata2 =
      Context2D()->createImageData(-10, 20, settings, exception_state);
  EXPECT_FALSE(exception_state.HadException());
  ImageData* imgdata3 =
      Context2D()->createImageData(10, -20, settings, exception_state);
  EXPECT_FALSE(exception_state.HadException());
  ImageData* imgdata4 =
      Context2D()->createImageData(-10, -20, settings, exception_state);
  EXPECT_FALSE(exception_state.HadException());

  EXPECT_EQ(800u, imgdata1->data()->GetAsUint8ClampedArray()->length());
  EXPECT_EQ(800u, imgdata2->data()->GetAsUint8ClampedArray()->length());
  EXPECT_EQ(800u, imgdata3->data()->GetAsUint8ClampedArray()->length());
  EXPECT_EQ(800u, imgdata4->data()->GetAsUint8ClampedArray()->length());
}

TEST_F(CanvasRenderingContext2DAPITest, CreateImageDataTooBig) {
  CreateContext();
  DummyExceptionStateForTesting exception_state;
  ImageDataSettings* settings = ImageDataSettings::Create();
  ImageData* too_big_image_data =
      Context2D()->createImageData(1000000, 1000000, settings, exception_state);
  EXPECT_EQ(nullptr, too_big_image_data);
  EXPECT_TRUE(exception_state.HadException());
  EXPECT_EQ(ESErrorType::kRangeError, exception_state.CodeAs<ESErrorType>());
}

TEST_F(CanvasRenderingContext2DAPITest, CreateImageDataMinInt) {
  CreateContext();
  ImageDataSettings* settings = ImageDataSettings::Create();
  constexpr int kMinInt = std::numeric_limits<int>::min();

  {
    DummyExceptionStateForTesting exception_state;
    ImageData* image_data =
        Context2D()->createImageData(16777217, kMinInt, exception_state);
    EXPECT_EQ(nullptr, image_data);
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(DOMExceptionCode::kIndexSizeError,
              exception_state.CodeAs<DOMExceptionCode>());
  }

  {
    DummyExceptionStateForTesting exception_state;
    ImageData* image_data =
        Context2D()->createImageData(kMinInt, 16777217, exception_state);
    EXPECT_EQ(nullptr, image_data);
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(DOMExceptionCode::kIndexSizeError,
              exception_state.CodeAs<DOMExceptionCode>());
  }

  {
    DummyExceptionStateForTesting exception_state;
    ImageData* image_data =
        Context2D()->createImageData(1, kMinInt, settings, exception_state);
    EXPECT_EQ(nullptr, image_data);
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(DOMExceptionCode::kIndexSizeError,
              exception_state.CodeAs<DOMExceptionCode>());
  }

  {
    DummyExceptionStateForTesting exception_state;
    ImageData* image_data = Context2D()->createImageData(
        kMinInt, kMinInt, settings, exception_state);
    EXPECT_EQ(nullptr, image_data);
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(DOMExceptionCode::kIndexSizeError,
              exception_state.CodeAs<DOMExceptionCode>());
  }
}

TEST_F(CanvasRenderingContext2DAPITest, GetImageDataTooBig) {
  CreateContext();
  DummyExceptionStateForTesting exception_state;
  ImageDataSettings* settings = ImageDataSettings::Create();
  ImageData* image_data = Context2D()->getImageData(0, 0, 1000000, 1000000,
                                                    settings, exception_state);
  EXPECT_EQ(nullptr, image_data);
  EXPECT_TRUE(exception_state.HadException());
  EXPECT_EQ(ESErrorType::kRangeError, exception_state.CodeAs<ESErrorType>());
}

TEST_F(CanvasRenderingContext2DAPITest,
       GetImageDataIntegerOverflowNegativeParams) {
  CreateContext();
  ImageDataSettings* settings = ImageDataSettings::Create();
  {
    DummyExceptionStateForTesting exception_state;
    ImageData* image_data = Context2D()->getImageData(
        1, -2147483647, 1, -2147483647, settings, exception_state);
    EXPECT_EQ(nullptr, image_data);
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(ESErrorType::kRangeError, exception_state.CodeAs<ESErrorType>());
  }

  {
    DummyExceptionStateForTesting exception_state;
    ImageData* image_data = Context2D()->getImageData(
        -2147483647, 1, -2147483647, 1, settings, exception_state);
    EXPECT_EQ(nullptr, image_data);
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(ESErrorType::kRangeError, exception_state.CodeAs<ESErrorType>());
  }
}

// Checks `CreateImageBitmap` throws an exception if called inside a layer.
TEST_F(CanvasRenderingContext2DAPITest, UnclosedLayerCreateImageBitmap) {
  V8TestingScope scope;
  ScopedCanvas2dLayersForTest layer_feature(/*enabled=*/true);
  CreateContext();

  NonThrowableExceptionState no_exception;
  auto* image = MakeGarbageCollected<V8ImageBitmapSource>(&CanvasElement());
  auto* options = ImageBitmapOptions::Create();

  Context2D()->beginLayer(GetScriptState(), BeginLayerOptions::Create(),
                          no_exception);

  // Throws inside layers:
  DummyExceptionStateForTesting exception_state;
  ImageBitmapFactories::CreateImageBitmap(GetScriptState(), image, options,
                                          exception_state);
  EXPECT_EQ(exception_state.CodeAs<DOMExceptionCode>(),
            DOMExceptionCode::kInvalidStateError);

  Context2D()->endLayer(no_exception);

  // Doesn't throw outside layers:
  ImageBitmapFactories::CreateImageBitmap(GetScriptState(), image, options,
                                          no_exception);
}

// Checks `createPattern` throws an exception the source has unclosed layers.
TEST_F(CanvasRenderingContext2DAPITest, UnclosedLayerCreatePattern) {
  V8TestingScope scope;
  ScopedCanvas2dLayersForTest layer_feature(/*enabled=*/true);
  CreateContext();

  NonThrowableExceptionState no_exception;
  auto* image = MakeGarbageCollected<V8CanvasImageSource>(&CanvasElement());

  Context2D()->beginLayer(GetScriptState(), BeginLayerOptions::Create(),
                          no_exception);

  // Throws inside layers:
  DummyExceptionStateForTesting exception_state;
  Context2D()->createPattern(image, "repeat", exception_state);
  EXPECT_EQ(exception_state.CodeAs<DOMExceptionCode>(),
            DOMExceptionCode::kInvalidStateError);

  Context2D()->endLayer(no_exception);

  // Doesn't throw outside layers:
  Context2D()->createPattern(image, "repeat", no_exception);
}

// Checks `drawImage` throws an exception the source has unclosed layers.
TEST_F(CanvasRenderingContext2DAPITest, UnclosedLayerDrawImage) {
  ScopedCanvas2dLayersForTest layer_feature(/*enabled=*/true);
  CreateContext();

  NonThrowableExceptionState no_exception;
  auto* image = MakeGarbageCollected<V8CanvasImageSource>(&CanvasElement());

  Context2D()->beginLayer(GetScriptState(), BeginLayerOptions::Create(),
                          no_exception);

  // Throws inside layers:
  DummyExceptionStateForTesting exception_state;
  Context2D()->drawImage(image, /*x=*/0, /*y=*/0, exception_state);
  EXPECT_EQ(exception_state.CodeAs<DOMExceptionCode>(),
            DOMExceptionCode::kInvalidStateError);

  Context2D()->endLayer(no_exception);

  // Doesn't throw outside layers:
  Context2D()->drawImage(image, /*x=*/0, /*y=*/0, no_exception);
}

// Checks `getImageData` throws an exception if called inside a layer.
TEST_F(CanvasRenderingContext2DAPITest, UnclosedLayerGetImageData) {
  ScopedCanvas2dLayersForTest layer_feature(/*enabled=*/true);
  CreateContext();
  NonThrowableExceptionState no_exception;

  Context2D()->beginLayer(GetScriptState(), BeginLayerOptions::Create(),
                          no_exception);

  // Throws inside layers:
  DummyExceptionStateForTesting exception_state;
  Context2D()->getImageData(/*sx=*/0, /*sy=*/0, /*sw=*/1, /*sh=*/1,
                            exception_state);
  EXPECT_EQ(exception_state.CodeAs<DOMExceptionCode>(),
            DOMExceptionCode::kInvalidStateError);

  Context2D()->endLayer(no_exception);

  // Doesn't throw outside layers:
  Context2D()->getImageData(/*sx=*/0, /*sy=*/0, /*sw=*/1, /*sh=*/1,
                            no_exception);
}

// Checks `putImageData` throws an exception if called inside a layer.
TEST_F(CanvasRenderingContext2DAPITest, UnclosedLayerPutImageData) {
  ScopedCanvas2dLayersForTest layer_feature(/*enabled=*/true);
  CreateContext();

  NonThrowableExceptionState no_exception;
  ImageData* image_data = ImageData::Create(
      Context2D()->Width(), Context2D()->Height(), no_exception);

  Context2D()->beginLayer(GetScriptState(), BeginLayerOptions::Create(),
                          no_exception);

  // Throws inside layers:
  DummyExceptionStateForTesting exception_state;
  Context2D()->putImageData(image_data, /*dx=*/0, /*dy=*/0, exception_state);
  EXPECT_EQ(exception_state.CodeAs<DOMExceptionCode>(),
            DOMExceptionCode::kInvalidStateError);

  Context2D()->endLayer(no_exception);

  // Doesn't throw outside layers:
  Context2D()->putImageData(image_data, /*dx=*/0, /*dy=*/0, no_exception);
}

// Checks `toBlob` throws an exception if called inside a layer.
TEST_F(CanvasRenderingContext2DAPITest, UnclosedLayerToBlob) {
  V8TestingScope scope;
  ScopedCanvas2dLayersForTest layer_feature(/*enabled=*/true);
  CreateContext();

  NonThrowableExceptionState no_exception;
  auto* callback = V8BlobCallback::Create(scope.GetContext()->Global());

  Context2D()->beginLayer(GetScriptState(), BeginLayerOptions::Create(),
                          no_exception);

  // Throws inside layers:
  DummyExceptionStateForTesting exception_state;
  CanvasElement().toBlob(callback, /*mime_type=*/"image/png", exception_state);
  EXPECT_EQ(exception_state.CodeAs<DOMExceptionCode>(),
            DOMExceptionCode::kInvalidStateError);

  Context2D()->endLayer(no_exception);

  // Doesn't throw outside layers:
  CanvasElement().toBlob(callback, /*mime_type=*/"image/png", no_exception);
}

// Checks `toDataURL` throws an exception if called inside a layer.
TEST_F(CanvasRenderingContext2DAPITest, UnclosedLayerToDataUrl) {
  ScopedCanvas2dLayersForTest layer_feature(/*enabled=*/true);
  CreateContext();
  NonThrowableExceptionState no_exception;

  Context2D()->beginLayer(GetScriptState(), BeginLayerOptions::Create(),
                          no_exception);

  // Throws inside layers:
  DummyExceptionStateForTesting exception_state;
  CanvasElement().toDataURL(/*mime_type=*/"image/png", exception_state);
  EXPECT_EQ(exception_state.CodeAs<DOMExceptionCode>(),
            DOMExceptionCode::kInvalidStateError);

  Context2D()->endLayer(no_exception);

  // Doesn't throw outside layers:
  CanvasElement().toDataURL(/*mime_type=*/"image/png", no_exception);
}

// Checks `drawMesh` throws an exception if called inside a layer.
TEST_F(CanvasRenderingContext2DAPITest, UnclosedLayerDrawMesh) {
  ScopedCanvas2dLayersForTest layer_feature(/*enabled=*/true);
  CreateContext();

  NonThrowableExceptionState no_exception;
  auto* image = MakeGarbageCollected<V8CanvasImageSource>(&CanvasElement());

  const Mesh2DVertexBuffer* vbuf = MakeGarbageCollected<Mesh2DVertexBuffer>(
      base::MakeRefCounted<cc::RefCountedBuffer<SkPoint>>(
          std::vector<SkPoint>{{0, 0}, {100, 0}, {100, 100}}));
  const Mesh2DUVBuffer* uvbuf = MakeGarbageCollected<Mesh2DUVBuffer>(
      base::MakeRefCounted<cc::RefCountedBuffer<SkPoint>>(
          std::vector<SkPoint>{{0, 0}, {1, 0}, {1, 1}}));
  const Mesh2DIndexBuffer* ibuf = MakeGarbageCollected<Mesh2DIndexBuffer>(
      base::MakeRefCounted<cc::RefCountedBuffer<uint16_t>>(
          std::vector<uint16_t>{0, 1, 2}));

  Context2D()->beginLayer(GetScriptState(), BeginLayerOptions::Create(),
                          no_exception);

  // Throws inside layers:
  DummyExceptionStateForTesting exception_state;
  Context2D()->drawMesh(vbuf, uvbuf, ibuf, image, exception_state);
  EXPECT_EQ(exception_state.CodeAs<DOMExceptionCode>(),
            DOMExceptionCode::kInvalidStateError);

  Context2D()->endLayer(no_exception);

  // Doesn't throw outside layers:
  Context2D()->drawMesh(vbuf, uvbuf, ibuf, image, no_exception);
}

void ResetCanvasForAccessibilityRectTest(Document& document) {
  document.documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <canvas id='canvas' style='position:absolute; top:0px; left:0px;
    padding:10px; margin:5px;'>
    <button id='button'></button></canvas>
  )HTML");
  auto* canvas =
      To<HTMLCanvasElement>(document.getElementById(AtomicString("canvas")));

  String canvas_type("2d");
  CanvasContextCreationAttributesCore attributes;
  attributes.alpha = true;
  canvas->GetCanvasRenderingContext(document.GetExecutionContext(), canvas_type,
                                    attributes);

  EXPECT_NE(nullptr, canvas->RenderingContext());
  EXPECT_TRUE(canvas->RenderingContext()->IsRenderingContext2D());
}

using testing::ElementsAre;
using testing::IsNull;
using testing::Pointee;

MATCHER_P(Mesh2dBufferIs, matcher, "") {
  return ExplainMatchResult(matcher, arg.GetBuffer()->data(), result_listener);
}

NotShared<DOMFloat32Array> CreateFloat32Array(std::vector<float> array) {
  return NotShared<DOMFloat32Array>(DOMFloat32Array::Create(array));
}

NotShared<DOMUint16Array> CreateUint16Array(std::vector<uint16_t> array) {
  return NotShared<DOMUint16Array>(DOMUint16Array::Create(array));
}

TEST_F(CanvasRenderingContext2DAPITest, Mesh2DVertexBuffer0Floats) {
  CreateContext();
  DummyExceptionStateForTesting exception_state;
  EXPECT_THAT(Context2D()->createMesh2DVertexBuffer(CreateFloat32Array({}),
                                                    exception_state),
              IsNull());
  EXPECT_TRUE(exception_state.HadException());
}

TEST_F(CanvasRenderingContext2DAPITest, Mesh2DVertexBuffer1Float) {
  CreateContext();
  DummyExceptionStateForTesting exception_state;
  EXPECT_THAT(Context2D()->createMesh2DVertexBuffer(CreateFloat32Array({101}),
                                                    exception_state),
              IsNull());
  EXPECT_TRUE(exception_state.HadException());
}

TEST_F(CanvasRenderingContext2DAPITest, Mesh2DVertexBuffer2Floats) {
  CreateContext();
  NonThrowableExceptionState exception_state;
  EXPECT_THAT(Context2D()->createMesh2DVertexBuffer(
                  CreateFloat32Array({101, 102}), exception_state),
              Pointee(Mesh2dBufferIs(ElementsAre(SkPoint(101, 102)))));
}

TEST_F(CanvasRenderingContext2DAPITest, Mesh2DVertexBuffer3Floats) {
  CreateContext();
  DummyExceptionStateForTesting exception_state;
  EXPECT_THAT(Context2D()->createMesh2DVertexBuffer(
                  CreateFloat32Array({101, 102, 103}), exception_state),
              IsNull());
  EXPECT_TRUE(exception_state.HadException());
}

TEST_F(CanvasRenderingContext2DAPITest, Mesh2DVertexBuffer4Floats) {
  CreateContext();
  NonThrowableExceptionState exception_state;
  EXPECT_THAT(Context2D()->createMesh2DVertexBuffer(
                  CreateFloat32Array({101, 102, 103, 104}), exception_state),
              Pointee(Mesh2dBufferIs(
                  ElementsAre(SkPoint(101, 102), SkPoint(103, 104)))));
}

TEST_F(CanvasRenderingContext2DAPITest, Mesh2DUVBuffer0Floats) {
  CreateContext();
  DummyExceptionStateForTesting exception_state;
  EXPECT_THAT(Context2D()->createMesh2DUVBuffer(CreateFloat32Array({}),
                                                exception_state),
              IsNull());
  EXPECT_TRUE(exception_state.HadException());
}

TEST_F(CanvasRenderingContext2DAPITest, Mesh2DUVBuffer1Float) {
  CreateContext();
  DummyExceptionStateForTesting exception_state;
  EXPECT_THAT(Context2D()->createMesh2DUVBuffer(CreateFloat32Array({101}),
                                                exception_state),
              IsNull());
  EXPECT_TRUE(exception_state.HadException());
}

TEST_F(CanvasRenderingContext2DAPITest, Mesh2DUVBuffer2Floats) {
  CreateContext();
  NonThrowableExceptionState exception_state;
  EXPECT_THAT(Context2D()->createMesh2DUVBuffer(CreateFloat32Array({101, 102}),
                                                exception_state),
              Pointee(Mesh2dBufferIs(ElementsAre(SkPoint(101, 102)))));
}

TEST_F(CanvasRenderingContext2DAPITest, Mesh2DUVBuffer3Floats) {
  CreateContext();
  DummyExceptionStateForTesting exception_state;
  EXPECT_THAT(Context2D()->createMesh2DUVBuffer(
                  CreateFloat32Array({101, 102, 103}), exception_state),
              IsNull());
  EXPECT_TRUE(exception_state.HadException());
}

TEST_F(CanvasRenderingContext2DAPITest, Mesh2DUVBuffer4Floats) {
  CreateContext();
  NonThrowableExceptionState exception_state;
  EXPECT_THAT(Context2D()->createMesh2DUVBuffer(
                  CreateFloat32Array({101, 102, 103, 104}), exception_state),
              Pointee(Mesh2dBufferIs(
                  ElementsAre(SkPoint(101, 102), SkPoint(103, 104)))));
}

TEST_F(CanvasRenderingContext2DAPITest, Mesh2DIndexBuffer0Uints) {
  CreateContext();
  DummyExceptionStateForTesting exception_state;
  EXPECT_THAT(Context2D()->createMesh2DIndexBuffer(CreateUint16Array({}),
                                                   exception_state),
              IsNull());
  EXPECT_TRUE(exception_state.HadException());
}

TEST_F(CanvasRenderingContext2DAPITest, Mesh2DIndexBuffer1Uint) {
  CreateContext();
  DummyExceptionStateForTesting exception_state;
  EXPECT_THAT(Context2D()->createMesh2DIndexBuffer(CreateUint16Array({1}),
                                                   exception_state),
              IsNull());
  EXPECT_TRUE(exception_state.HadException());
}

TEST_F(CanvasRenderingContext2DAPITest, Mesh2DIndexBuffer2Uints) {
  CreateContext();
  DummyExceptionStateForTesting exception_state;
  EXPECT_THAT(Context2D()->createMesh2DIndexBuffer(CreateUint16Array({1, 2}),
                                                   exception_state),
              IsNull());
  EXPECT_TRUE(exception_state.HadException());
}

TEST_F(CanvasRenderingContext2DAPITest, Mesh2DUVBuffer3Uints) {
  CreateContext();
  NonThrowableExceptionState exception_state;
  EXPECT_THAT(Context2D()->createMesh2DIndexBuffer(CreateUint16Array({1, 2, 3}),
                                                   exception_state),
              Pointee(Mesh2dBufferIs(ElementsAre(1, 2, 3))));
}

TEST_F(CanvasRenderingContext2DAPITest, Mesh2DIndexBuffer4Uints) {
  CreateContext();
  DummyExceptionStateForTesting exception_state;
  EXPECT_THAT(Context2D()->createMesh2DIndexBuffer(
                  CreateUint16Array({1, 2, 3, 4}), exception_state),
              IsNull());
  EXPECT_TRUE(exception_state.HadException());
}

TEST_F(CanvasRenderingContext2DAPITest, Mesh2DIndexBuffer5Uints) {
  CreateContext();
  DummyExceptionStateForTesting exception_state;
  EXPECT_THAT(Context2D()->createMesh2DIndexBuffer(
                  CreateUint16Array({1, 2, 3, 4, 5}), exception_state),
              IsNull());
  EXPECT_TRUE(exception_state.HadException());
}

TEST_F(CanvasRenderingContext2DAPITest, Mesh2DUVBuffer6Uints) {
  CreateContext();
  NonThrowableExceptionState exception_state;
  EXPECT_THAT(Context2D()->createMesh2DIndexBuffer(
                  CreateUint16Array({1, 2, 3, 4, 5, 6}), exception_state),
              Pointee(Mesh2dBufferIs(ElementsAre(1, 2, 3, 4, 5, 6))));
}

TEST_F(CanvasRenderingContext2DAPITest, DrawMesh) {
  CreateContext();
  CanvasRenderingContext2D* ctx = Context2D();
  V8CanvasImageSource* image_source =
      MakeGarbageCollected<V8CanvasImageSource>(&CanvasElement());

  DummyExceptionStateForTesting exception_state;
  const auto* vert_buffer = ctx->createMesh2DVertexBuffer(
      CreateFloat32Array({0, 0, 100, 0, 100, 100}), exception_state);
  ASSERT_NE(vert_buffer, nullptr);

  const auto* uv_buffer = ctx->createMesh2DUVBuffer(
      CreateFloat32Array({0, 0, 1, 0, 1, 1}), exception_state);
  ASSERT_NE(uv_buffer, nullptr);

  const auto* index_buffer = ctx->createMesh2DIndexBuffer(
      CreateUint16Array({0, 1, 2}), exception_state);
  ASSERT_NE(index_buffer, nullptr);

  ASSERT_FALSE(exception_state.HadException());

  // valid call
  ctx->drawMesh(vert_buffer, uv_buffer, index_buffer, image_source,
                exception_state);
  EXPECT_FALSE(exception_state.HadException());
}

class CanvasRenderingContext2DSimTest : public SimTest {
 protected:
  void TearDown() override {
    CanvasRenderingContext::GetCanvasPerformanceMonitor().ResetForTesting();
    SimTest::TearDown();
  }
};

TEST_F(CanvasRenderingContext2DSimTest,
       DrawElementImageOmitsReadBackDisallowedOps) {
  ScopedCanvasDrawElementForTest forced_canvas_draw_element_feature(true);
  SimRequest main_resource("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  main_resource.Complete(R"HTML(
    <!DOCTYPE html>
    <canvas id="c" width="100" height="100" content="drawable">
      <div id="target" drawable
           style="width: 20px; height: 20px; background: rgb(0, 255, 0);">
        <img id="disallowed_img" width="20" height="20">
      </div>
    </canvas>
  )HTML");
  Compositor().BeginFrame();

  ScriptState* script_state =
      ToScriptStateForMainWorld(GetDocument().GetFrame());
  ScriptState::Scope scope(script_state);
  auto* canvas =
      To<HTMLCanvasElement>(GetDocument().getElementById(AtomicString("c")));
  CanvasContextCreationAttributesCore attributes;
  attributes.alpha = true;
  auto* context =
      static_cast<CanvasRenderingContext2D*>(canvas->GetCanvasRenderingContext(
          ExecutionContext::From(script_state), "2d", attributes));
  ASSERT_NE(context, nullptr);

  // Attach an origin-tainted StaticBitmapImage through ImageResourceContent::
  // CreateLoaded() so ImageResourceContent::IsCorsSameOrigin() stays true
  // (simulating a front-end invalidation bug that paints a cross-origin image)
  // while the underlying cc::PaintImage has is_read_back_disallowed() == true.
  SkBitmap red_bitmap;
  red_bitmap.allocN32Pixels(20, 20);
  red_bitmap.eraseColor(SK_ColorRED);
  scoped_refptr<UnacceleratedStaticBitmapImage> tainted_image =
      UnacceleratedStaticBitmapImage::Create(
          SkImages::RasterFromBitmap(red_bitmap));
  tainted_image->SetOriginClean(false);
  ASSERT_TRUE(
      tainted_image->PaintImageForCurrentFrame().is_read_back_disallowed());

  auto* img = To<HTMLImageElement>(
      GetDocument().getElementById(AtomicString("disallowed_img")));
  img->SetImageForTest(ImageResourceContent::CreateLoaded(tainted_image.get()));
  Compositor().BeginFrame();

  Element* target = GetDocument().getElementById(AtomicString("target"));
  auto* element_source =
      MakeGarbageCollected<V8UnionElementOrElementImage>(target);

  // 2D drawElementImage(Element) omits the disallowed red image op and draws
  // the allowed green background without throwing.
  DummyExceptionStateForTesting exception_state;
  context->drawElementImage(element_source, 0, 0, nullptr, exception_state);
  EXPECT_FALSE(exception_state.HadException());
  ImageData* data = context->getImageData(5, 5, 1, 1, exception_state);
  ASSERT_NE(data, nullptr);
  EXPECT_FALSE(exception_state.HadException());
  DOMUint8ClampedArray* bytes = data->data()->GetAsUint8ClampedArray().Get();
  ASSERT_NE(bytes, nullptr);
  EXPECT_EQ(bytes->Item(0), 0u);
  EXPECT_EQ(bytes->Item(1), 255u);
  EXPECT_EQ(bytes->Item(2), 0u);
  EXPECT_EQ(bytes->Item(3), 255u);
}

TEST_F(CanvasRenderingContext2DAPITest,
       TaintedCanvasPaintMarksReadBackDisallowed) {
  ScriptState::Scope scope(GetScriptState());
  CreateContext();
  SetFillStyleString(Context2D(), GetScriptState(), "rgb(255, 0, 0)");
  Context2D()->fillRect(0, 0, 10, 10);
  UpdateAllLifecyclePhasesForTest();

  auto record_canvas_paint = [&]() {
    PaintRecordBuilder builder;
    {
      DrawingRecorder recorder(
          builder.Context(), *CanvasElement().GetLayoutObject(),
          DisplayItem::kDocumentBackground, gfx::Rect(300, 150));
      CanvasElement().Paint(builder.Context(),
                            PhysicalRect(gfx::Rect(0, 0, 300, 150)),
                            /*flatten_composited_layers=*/true);
    }
    return builder.EndRecording();
  };

  auto raster_filtered_pixel = [](const cc::PaintRecord& record) {
    cc::PaintRecord filtered = record.buffer().DeepCopyAsRecord(
        /*strip_read_back_disallowed_ops=*/true);
    EXPECT_FALSE(filtered.has_read_back_disallowed_content());
    SkBitmap out;
    out.allocN32Pixels(20, 20);
    out.eraseColor(SK_ColorTRANSPARENT);
    SkCanvas canvas(out);
    filtered.Playback(&canvas);
    return out.getColor(5, 5);
  };

  EXPECT_TRUE(CanvasElement().OriginClean());
  cc::PaintRecord clean_record = record_canvas_paint();
  EXPECT_FALSE(clean_record.has_read_back_disallowed_content());
  EXPECT_EQ(raster_filtered_pixel(clean_record), SK_ColorRED);

  CanvasElement().SetOriginTainted();
  EXPECT_FALSE(CanvasElement().OriginClean());
  cc::PaintRecord tainted_record = record_canvas_paint();
  EXPECT_TRUE(tainted_record.has_read_back_disallowed_content());
  // Filtering with strip_read_back_disallowed_ops=true omits the tainted
  // canvas's DrawImageRectOp rather than leaving the snapshot pixels behind.
  EXPECT_EQ(raster_filtered_pixel(tainted_record), SK_ColorTRANSPARENT);
}

namespace {

constexpr int kBitmapRendererTargetSize = 4;

struct BitmapRendererOrientationCase {
  const char* name;
  ImageOrientationEnum orientation;
  SkColor tl;
  SkColor tr;
  SkColor bl;
  SkColor br;
};

constexpr BitmapRendererOrientationCase kBitmapRendererOrientationCases[] = {
    {"EXIF 1 (default)", ImageOrientationEnum::kOriginTopLeft, SK_ColorRED,
     SK_ColorGREEN, SK_ColorBLUE, SK_ColorYELLOW},
    {"EXIF 6 (90 deg CW)", ImageOrientationEnum::kOriginRightTop, SK_ColorBLUE,
     SK_ColorRED, SK_ColorYELLOW, SK_ColorGREEN},
};

// Creates an 8x4 four-quadrant image (TL=red, TR=green, BL=blue, BR=yellow)
// tagged with `orientation`. Non-square coded dimensions exceed both the 2x2
// test canvas `Size()` and the 4x4 raster target so cropping or mis-oriented
// `src_rect` changes the corner colors.
scoped_refptr<UnacceleratedStaticBitmapImage> CreateFourQuadrantOrientedImage(
    ImageOrientationEnum orientation) {
  SkBitmap bitmap;
  bitmap.allocN32Pixels(8, 4);
  bitmap.erase(SK_ColorRED, SkIRect::MakeXYWH(0, 0, 4, 2));
  bitmap.erase(SK_ColorGREEN, SkIRect::MakeXYWH(4, 0, 4, 2));
  bitmap.erase(SK_ColorBLUE, SkIRect::MakeXYWH(0, 2, 4, 2));
  bitmap.erase(SK_ColorYELLOW, SkIRect::MakeXYWH(4, 2, 4, 2));
  bitmap.setImmutable();
  return UnacceleratedStaticBitmapImage::Create(
      SkImages::RasterFromBitmap(bitmap), orientation);
}

SkBitmap RasterizeRecord(const cc::PaintRecord& record) {
  SkBitmap out;
  out.allocN32Pixels(kBitmapRendererTargetSize, kBitmapRendererTargetSize);
  out.eraseColor(SK_ColorTRANSPARENT);
  SkCanvas sk_canvas(out);
  record.Playback(&sk_canvas);
  return out;
}

void ExpectQuadrantCorners(const SkBitmap& bitmap,
                           const BitmapRendererOrientationCase& tc) {
  constexpr int kMax = kBitmapRendererTargetSize - 1;
  EXPECT_EQ(bitmap.getColor(0, 0), tc.tl);
  EXPECT_EQ(bitmap.getColor(kMax, 0), tc.tr);
  EXPECT_EQ(bitmap.getColor(0, kMax), tc.bl);
  EXPECT_EQ(bitmap.getColor(kMax, kMax), tc.br);
}

}  // namespace

// Tests that `HTMLCanvasElement::PaintInternal` uses the transferred bitmap's
// raw coded size as `src_rect` (rather than the mismatched canvas `Size()`)
// for both default-oriented and EXIF-rotated `bitmaprenderer` snapshots.
TEST_F(CanvasRenderingContext2DAPITest,
       BitmapRendererPaintInternalUsesSnapshotSizeAndOrientation) {
  ScriptState::Scope scope(GetScriptState());
  SetBodyInnerHTML("<canvas id='br' width='2' height='2'></canvas>");
  auto* canvas =
      To<HTMLCanvasElement>(GetDocument().getElementById(AtomicString("br")));
  auto* context = static_cast<ImageBitmapRenderingContext*>(
      canvas->GetCanvasRenderingContext(GetDocument().GetExecutionContext(),
                                        "bitmaprenderer",
                                        CanvasContextCreationAttributesCore()));
  ASSERT_NE(context, nullptr);
  UpdateAllLifecyclePhasesForTest();

  const gfx::Rect target_rect(kBitmapRendererTargetSize,
                              kBitmapRendererTargetSize);
  for (const auto& tc : kBitmapRendererOrientationCases) {
    SCOPED_TRACE(tc.name);
    context->transferFromImageBitmap(
        MakeGarbageCollected<ImageBitmap>(
            CreateFourQuadrantOrientedImage(tc.orientation)),
        ASSERT_NO_EXCEPTION);

    PaintRecordBuilder builder;
    {
      DrawingRecorder recorder(builder.Context(), *canvas->GetLayoutObject(),
                               DisplayItem::kDocumentBackground, target_rect);
      canvas->Paint(builder.Context(), PhysicalRect(target_rect),
                    /*flatten_composited_layers=*/true);
    }
    ExpectQuadrantCorners(RasterizeRecord(builder.EndRecording()), tc);
  }
}

// Tests that `LocalFrameView::GetCanvasSnapshot` uses the transferred bitmap's
// raw coded size as `src_rect` when snapshotting a nested `bitmaprenderer`
// canvas for HTML-in-Canvas.
TEST_F(CanvasRenderingContext2DSimTest,
       BitmapRendererNestedCanvasSnapshotUsesSnapshotSizeAndOrientation) {
  ScopedCanvasDrawElementForTest forced_canvas_draw_element_feature(true);
  SimRequest main_resource("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  main_resource.Complete(R"HTML(
    <!DOCTYPE html>
    <body style="margin: 0;">
      <canvas id="c" width="20" height="20" content="drawable">
        <div id="holder" drawable style="width: 4px; height: 4px;">
          <canvas id="nested" width="2" height="2"
                  style="display: block; width: 4px; height: 4px;"></canvas>
        </div>
      </canvas>
    </body>
  )HTML");
  Compositor().BeginFrame();

  ScriptState* script_state =
      ToScriptStateForMainWorld(GetDocument().GetFrame());
  ScriptState::Scope scope(script_state);
  auto* outer =
      To<HTMLCanvasElement>(GetDocument().getElementById(AtomicString("c")));
  auto* nested = To<HTMLCanvasElement>(
      GetDocument().getElementById(AtomicString("nested")));
  auto* nested_ctx = static_cast<ImageBitmapRenderingContext*>(
      nested->GetCanvasRenderingContext(ExecutionContext::From(script_state),
                                        "bitmaprenderer",
                                        CanvasContextCreationAttributesCore()));
  ASSERT_NE(nested_ctx, nullptr);
  Element* holder = GetDocument().getElementById(AtomicString("holder"));

  for (const auto& tc : kBitmapRendererOrientationCases) {
    SCOPED_TRACE(tc.name);
    nested_ctx->transferFromImageBitmap(
        MakeGarbageCollected<ImageBitmap>(
            CreateFourQuadrantOrientedImage(tc.orientation)),
        ASSERT_NO_EXCEPTION);
    std::optional<CanvasDrawablePaintRecord> drawable_record =
        outer->GetCanvasDrawablePaintRecord(holder->GetDomNodeId());
    ASSERT_TRUE(drawable_record.has_value());
    ExpectQuadrantCorners(RasterizeRecord(drawable_record->record), tc);
  }
}

TEST_F(CanvasRenderingContext2DAPITest, AccentColorTracksCanvasStyle) {
  v8::HandleScope handle_scope(GetIsolate());
  CreateContext();

  CanvasElement().SetInlineStyleProperty(CSSPropertyID::kAccentColor,
                                         "rgb(12, 34, 56)");
  Context2D()->setShadowColor("AccentColor");
  SetFillStyleString(Context2D(), GetScriptState(), "AccentColor");
  SetStrokeStyleString(Context2D(), GetScriptState(), "AccentColor");
  SetFillStyleString(Context2D(), GetScriptState(), "AccentColor");
  SetStrokeStyleString(Context2D(), GetScriptState(), "AccentColor");
  Context2D()->save();

  CanvasElement().SetInlineStyleProperty(CSSPropertyID::kAccentColor,
                                         "rgb(78, 90, 123)");
  // Previously assigned colors are snapshots, not live style references.
  EXPECT_EQ("#0c2238", GetFillStyleAsString(Context2D(), GetScriptState()));
  Context2D()->setShadowColor("AccentColor");
  EXPECT_EQ("#4e5a7b", Context2D()->shadowColor());
  SetFillStyleString(Context2D(), GetScriptState(), "white");
  SetStrokeStyleString(Context2D(), GetScriptState(), "white");

  DummyExceptionStateForTesting exception_state;
  Context2D()->restore(exception_state);
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_EQ("#0c2238", GetFillStyleAsString(Context2D(), GetScriptState()));
  SetFillStyleString(Context2D(), GetScriptState(), "AccentColor");
  SetStrokeStyleString(Context2D(), GetScriptState(), "AccentColor");
  EXPECT_EQ("#4e5a7b", GetFillStyleAsString(Context2D(), GetScriptState()));
  EXPECT_EQ("#4e5a7b", GetStrokeStyleAsString(Context2D(), GetScriptState()));
}

TEST_F(CanvasRenderingContext2DAPITest, AccentColorTextTracksCanvasStyle) {
  v8::HandleScope handle_scope(GetIsolate());
  CreateContext();

  CanvasElement().SetInlineStyleProperty(CSSPropertyID::kAccentColor, "black");
  TrySettingColor(this, "AccentColorText", "#ffffff");
  CanvasElement().SetInlineStyleProperty(CSSPropertyID::kAccentColor, "white");
  TrySettingColor(this, "AccentColorText", "#000000");
}

TEST_F(CanvasRenderingContext2DAPITest, AccentColorFunctionsTrackCanvasStyle) {
  v8::HandleScope handle_scope(GetIsolate());
  CreateContext();

  const struct {
    const char* expression;
    const char* with_black_accent;
    const char* with_white_accent;
  } cases[] = {
      {"light-dark(AccentColor, red)", "#000000", "#ffffff"},
      {"light-dark(AccentColorText, red)", "#ffffff", "#000000"},
      {"contrast-color(AccentColor)", "#ffffff", "#000000"},
      {"contrast-color(AccentColorText)", "#000000", "#ffffff"},
  };
  for (const auto& test : cases) {
    SCOPED_TRACE(test.expression);
    CanvasElement().SetInlineStyleProperty(CSSPropertyID::kColorScheme,
                                           "light");
    CanvasElement().SetInlineStyleProperty(CSSPropertyID::kAccentColor,
                                           "black");
    TrySettingColor(this, test.expression, test.with_black_accent);
    CanvasElement().SetInlineStyleProperty(CSSPropertyID::kAccentColor,
                                           "white");
    SetFillStyleString(Context2D(), GetScriptState(), test.expression);
    SetStrokeStyleString(Context2D(), GetScriptState(), test.expression);
    Context2D()->setShadowColor(test.expression);
    EXPECT_EQ(test.with_white_accent,
              GetFillStyleAsString(Context2D(), GetScriptState()));
    EXPECT_EQ(test.with_white_accent,
              GetStrokeStyleAsString(Context2D(), GetScriptState()));
    EXPECT_EQ(test.with_white_accent, Context2D()->shadowColor());
  }
}

TEST_F(CanvasRenderingContext2DAPITest, AccentColorInInactiveLightDarkBranch) {
  ScopedCSSAlphaColorFunctionForTest alpha_color(true);
  v8::HandleScope handle_scope(GetIsolate());
  CreateContext();

  const struct {
    const char* expression;
    const char* light;
    const char* dark;
  } cases[] = {
      {"light-dark(red, AccentColor)", "#ff0000", "#00ff00"},
      {"light-dark(AccentColor, red)", "#00ff00", "#ff0000"},
      {"light-dark(red, AccentColorText)", "#ff0000", "#000000"},
      {"color-mix(in srgb, light-dark(red, AccentColor), white)",
       "color(srgb 1 0.5 0.5)", "color(srgb 0.5 1 0.5)"},
      {"rgb(from light-dark(red, AccentColor) r g b)", "color(srgb 1 0 0)",
       "color(srgb 0 1 0)"},
      {"contrast-color(light-dark(black, AccentColor))", "#ffffff", "#000000"},
      {"alpha(from light-dark(red, AccentColor) / 0.5)",
       "color(srgb 1 0 0 / 0.5)", "color(srgb 0 1 0 / 0.5)"},
  };
  for (const auto& test : cases) {
    SCOPED_TRACE(test.expression);
    CanvasElement().SetInlineStyleProperty(CSSPropertyID::kAccentColor, "lime");
    CanvasElement().SetInlineStyleProperty(CSSPropertyID::kColorScheme, "dark");
    UpdateAllLifecyclePhasesForTest();
    for (bool dark : {false, true, false}) {
      SCOPED_TRACE(dark);
      CanvasElement().SetInlineStyleProperty(CSSPropertyID::kColorScheme,
                                             dark ? "dark" : "light");
      ASSERT_TRUE(CanvasElement().NeedsStyleRecalc());
      const char* expected = dark ? test.dark : test.light;
      // Exercise both the resolved-color cache and same-string shortcut.
      for (int assignment = 0; assignment < 3; ++assignment) {
        SetFillStyleString(Context2D(), GetScriptState(), test.expression);
        SetStrokeStyleString(Context2D(), GetScriptState(), test.expression);
        Context2D()->setShadowColor(test.expression);
        EXPECT_EQ(expected,
                  GetFillStyleAsString(Context2D(), GetScriptState()));
        EXPECT_EQ(expected,
                  GetStrokeStyleAsString(Context2D(), GetScriptState()));
        EXPECT_EQ(expected, Context2D()->shadowColor());
      }
    }
  }
}

TEST_F(CanvasRenderingContext2DAPITest, LiteralColorsDoNotSynchronizeStyle) {
  v8::HandleScope handle_scope(GetIsolate());
  CreateContext();
  UpdateAllLifecyclePhasesForTest();
  CanvasElement().SetInlineStyleProperty(CSSPropertyID::kAccentColor, "red");
  ASSERT_TRUE(CanvasElement().NeedsStyleRecalc());

  SetFillStyleString(Context2D(), GetScriptState(), "#123456");
  SetFillStyleString(Context2D(), GetScriptState(), "#123456");
  SetStrokeStyleString(Context2D(), GetScriptState(), "rgb(12, 34, 56)");
  Context2D()->setShadowColor("blue");
  EXPECT_TRUE(CanvasElement().NeedsStyleRecalc());

  SetFillStyleString(Context2D(), GetScriptState(),
                     "color-mix(in srgb, red, blue)");
  EXPECT_TRUE(CanvasElement().NeedsStyleRecalc());
}

}  // namespace blink
