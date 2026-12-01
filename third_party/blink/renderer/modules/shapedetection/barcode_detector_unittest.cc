// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/shapedetection/barcode_detector.h"

#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "services/shape_detection/public/mojom/barcodedetection.mojom-blink.h"
#include "services/shape_detection/public/mojom/barcodedetection_provider.mojom-blink.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/renderer/bindings/core/v8/idl_types.h"
#include "third_party/blink/renderer/bindings/core/v8/native_value_traits_impl.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_tester.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_barcode_detector_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_detected_barcode.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_point_2d.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_blob_htmlcanvaselement_htmlimageelement_htmlvideoelement_imagebitmap_imagedata_offscreencanvas_svgimageelement_videoframe.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/geometry/dom_rect_read_only.h"
#include "third_party/blink/renderer/core/html/canvas/image_data.h"
#include "third_party/blink/renderer/core/inspector/console_message.h"
#include "third_party/blink/renderer/core/inspector/console_message_storage.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect_f.h"

namespace blink {

namespace {

using ::base::test::InvokeFuture;
using ::base::test::TestFuture;

class MockBarcodeDetection
    : public shape_detection::mojom::blink::BarcodeDetection {
 public:
  void Bind(
      mojo::PendingReceiver<shape_detection::mojom::blink::BarcodeDetection>
          receiver) {
    receiver_.reset();
    receiver_.Bind(std::move(receiver));
  }

  void Disconnect() { receiver_.reset(); }

  MOCK_METHOD(void,
              Detect,
              (const SkBitmap& bitmap_data, DetectCallback callback),
              (override));

 private:
  mojo::Receiver<shape_detection::mojom::blink::BarcodeDetection> receiver_{
      this};
};

class FakeBarcodeDetectionProvider
    : public shape_detection::mojom::blink::BarcodeDetectionProvider {
 public:
  explicit FakeBarcodeDetectionProvider(
      const BrowserInterfaceBrokerProxy& broker)
      : broker_(broker) {
    broker_->SetBinderForTesting(
        shape_detection::mojom::blink::BarcodeDetectionProvider::Name_,
        BindRepeating(&FakeBarcodeDetectionProvider::Bind, Unretained(this)));
  }

  ~FakeBarcodeDetectionProvider() override {
    broker_->SetBinderForTesting(
        shape_detection::mojom::blink::BarcodeDetectionProvider::Name_, {});
  }

  void Bind(mojo::ScopedMessagePipeHandle handle) {
    receiver_.reset();
    receiver_.Bind(mojo::PendingReceiver<
                   shape_detection::mojom::blink::BarcodeDetectionProvider>(
        std::move(handle)));
  }

  void CreateBarcodeDetection(
      mojo::PendingReceiver<shape_detection::mojom::blink::BarcodeDetection>
          receiver,
      shape_detection::mojom::blink::BarcodeDetectorOptionsPtr options)
      override {
    detection_.Bind(std::move(receiver));
    if (on_create_callback_) {
      std::move(on_create_callback_).Run();
    }
  }

  void EnumerateSupportedFormats(
      EnumerateSupportedFormatsCallback callback) override {
    std::move(callback).Run({});
  }

  MockBarcodeDetection& detection() { return detection_; }
  void SetCreateCallback(base::OnceClosure callback) {
    on_create_callback_ = std::move(callback);
  }

 private:
  const raw_ref<const BrowserInterfaceBrokerProxy> broker_;
  testing::StrictMock<MockBarcodeDetection> detection_;
  mojo::Receiver<shape_detection::mojom::blink::BarcodeDetectionProvider>
      receiver_{this};
  base::OnceClosure on_create_callback_;
};

Vector<shape_detection::mojom::blink::BarcodeDetectionResultPtr>
MakeMockBarcodeResults() {
  Vector<shape_detection::mojom::blink::BarcodeDetectionResultPtr> mock_results;
  auto mock_result =
      shape_detection::mojom::blink::BarcodeDetectionResult::New();
  mock_result->raw_value = "https://chromium.org";
  mock_result->bounding_box =
      gfx::RectF(/*x=*/10.0f, /*y=*/20.0f, /*width=*/100.0f, /*height=*/50.0f);
  mock_result->corner_points = {
      gfx::PointF(/*x=*/10.0f, /*y=*/20.0f),
      gfx::PointF(/*x=*/110.0f, /*y=*/20.0f),
      gfx::PointF(/*x=*/110.0f, /*y=*/70.0f),
      gfx::PointF(/*x=*/10.0f, /*y=*/70.0f),
  };
  mock_result->format = shape_detection::mojom::blink::BarcodeFormat::QR_CODE;
  mock_results.push_back(std::move(mock_result));
  return mock_results;
}

void ExpectScaledBarcodeResult(const DetectedBarcode* barcode,
                               float scale_x,
                               float scale_y) {
  EXPECT_FLOAT_EQ(10.0f * scale_x, barcode->boundingBox()->x());
  EXPECT_FLOAT_EQ(20.0f * scale_y, barcode->boundingBox()->y());
  EXPECT_FLOAT_EQ(100.0f * scale_x, barcode->boundingBox()->width());
  EXPECT_FLOAT_EQ(50.0f * scale_y, barcode->boundingBox()->height());
  ASSERT_EQ(4u, barcode->cornerPoints().size());
  EXPECT_FLOAT_EQ(10.0f * scale_x, barcode->cornerPoints()[0]->x());
  EXPECT_FLOAT_EQ(20.0f * scale_y, barcode->cornerPoints()[0]->y());
  EXPECT_FLOAT_EQ(110.0f * scale_x, barcode->cornerPoints()[1]->x());
  EXPECT_FLOAT_EQ(20.0f * scale_y, barcode->cornerPoints()[1]->y());
  EXPECT_FLOAT_EQ(110.0f * scale_x, barcode->cornerPoints()[2]->x());
  EXPECT_FLOAT_EQ(70.0f * scale_y, barcode->cornerPoints()[2]->y());
  EXPECT_FLOAT_EQ(10.0f * scale_x, barcode->cornerPoints()[3]->x());
  EXPECT_FLOAT_EQ(70.0f * scale_y, barcode->cornerPoints()[3]->y());
}

class BarcodeDetectorTest : public testing::Test {
 protected:
  explicit BarcodeDetectorTest(bool enable_downscale = true) {
    if (enable_downscale) {
      feature_list_.InitAndEnableFeature(
          kBarcodeDetectorDownscaleOversizedImages);
    } else {
      feature_list_.InitAndDisableFeature(
          kBarcodeDetectorDownscaleOversizedImages);
    }
    task_environment_.emplace();
  }

  test::TaskEnvironment& task_environment() { return *task_environment_; }

 private:
  // `feature_list_` must be initialized before `task_environment_` and
  // destroyed after it so background worker threads never race on the global
  // FeatureList.
  base::test::ScopedFeatureList feature_list_;
  std::optional<test::TaskEnvironment> task_environment_;
};

class BarcodeDetectorDownscaleDisabledTest : public BarcodeDetectorTest {
 protected:
  BarcodeDetectorDownscaleDisabledTest()
      : BarcodeDetectorTest(/*enable_downscale=*/false) {}
};

TEST_F(BarcodeDetectorTest, PassesNormalImageWithoutScaling) {
  V8TestingScope scope;
  FakeBarcodeDetectionProvider provider(
      scope.GetExecutionContext()->GetBrowserInterfaceBroker());
  auto* detector = BarcodeDetector::Create(scope.GetExecutionContext(),
                                           BarcodeDetectorOptions::Create(),
                                           scope.GetExceptionState());
  auto* source = MakeGarbageCollected<V8ImageBitmapSource>(
      ImageData::Create(/*width=*/100, /*height=*/50, ASSERT_NO_EXCEPTION));

  TestFuture<SkBitmap,
             shape_detection::mojom::blink::BarcodeDetection::DetectCallback>
      detect_future;
  EXPECT_CALL(provider.detection(), Detect)
      .WillOnce(InvokeFuture(detect_future));

  auto promise = detector->detect(scope.GetScriptState(), source,
                                  scope.GetExceptionState());
  ASSERT_FALSE(scope.GetExceptionState().HadException());

  auto [bitmap, callback] = detect_future.Take();
  EXPECT_EQ(bitmap.width(), 100);
  EXPECT_EQ(bitmap.height(), 50);

  std::move(callback).Run(MakeMockBarcodeResults());

  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  ASSERT_TRUE(tester.IsFulfilled());

  auto results = NativeValueTraits<IDLSequence<DetectedBarcode>>::NativeValue(
      scope.GetIsolate(), tester.Value().V8Value(), ASSERT_NO_EXCEPTION);
  ASSERT_EQ(1u, results.size());
  ExpectScaledBarcodeResult(results[0], /*scale_x=*/1.0f, /*scale_y=*/1.0f);
}

TEST_F(BarcodeDetectorTest, PassesMaxBoundaryImageWithoutScaling) {
  V8TestingScope scope;
  FakeBarcodeDetectionProvider provider(
      scope.GetExecutionContext()->GetBrowserInterfaceBroker());
  auto* detector = BarcodeDetector::Create(scope.GetExecutionContext(),
                                           BarcodeDetectorOptions::Create(),
                                           scope.GetExceptionState());
  auto* source = MakeGarbageCollected<V8ImageBitmapSource>(
      ImageData::Create(/*width=*/2048, /*height=*/2048, ASSERT_NO_EXCEPTION));

  TestFuture<SkBitmap,
             shape_detection::mojom::blink::BarcodeDetection::DetectCallback>
      detect_future;
  EXPECT_CALL(provider.detection(), Detect)
      .WillOnce(InvokeFuture(detect_future));

  auto promise = detector->detect(scope.GetScriptState(), source,
                                  scope.GetExceptionState());
  ASSERT_FALSE(scope.GetExceptionState().HadException());

  auto [bitmap, callback] = detect_future.Take();
  EXPECT_EQ(bitmap.width(), 2048);
  EXPECT_EQ(bitmap.height(), 2048);
  std::move(callback).Run({});

  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsFulfilled());
}

TEST_F(BarcodeDetectorTest, DownscalesJustAboveMaxBoundary) {
  V8TestingScope scope;
  FakeBarcodeDetectionProvider provider(
      scope.GetExecutionContext()->GetBrowserInterfaceBroker());
  auto* detector = BarcodeDetector::Create(scope.GetExecutionContext(),
                                           BarcodeDetectorOptions::Create(),
                                           scope.GetExceptionState());
  auto* source = MakeGarbageCollected<V8ImageBitmapSource>(
      ImageData::Create(/*width=*/2049, /*height=*/2049, ASSERT_NO_EXCEPTION));

  TestFuture<SkBitmap,
             shape_detection::mojom::blink::BarcodeDetection::DetectCallback>
      detect_future;
  EXPECT_CALL(provider.detection(), Detect)
      .WillOnce(InvokeFuture(detect_future));

  auto promise = detector->detect(scope.GetScriptState(), source,
                                  scope.GetExceptionState());
  ASSERT_FALSE(scope.GetExceptionState().HadException());

  auto [bitmap, callback] = detect_future.Take();
  EXPECT_EQ(bitmap.width(), 2048);
  EXPECT_EQ(bitmap.height(), 2048);
  std::move(callback).Run(MakeMockBarcodeResults());

  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  ASSERT_TRUE(tester.IsFulfilled());

  auto results = NativeValueTraits<IDLSequence<DetectedBarcode>>::NativeValue(
      scope.GetIsolate(), tester.Value().V8Value(), ASSERT_NO_EXCEPTION);
  ASSERT_EQ(1u, results.size());
  const float expected_scale = 2049.0f / 2048.0f;
  ExpectScaledBarcodeResult(results[0], expected_scale, expected_scale);
}

TEST_F(BarcodeDetectorTest, DownscalesOversizedImageAndRescalesCoordinates) {
  V8TestingScope scope;
  FakeBarcodeDetectionProvider provider(
      scope.GetExecutionContext()->GetBrowserInterfaceBroker());
  auto* detector = BarcodeDetector::Create(scope.GetExecutionContext(),
                                           BarcodeDetectorOptions::Create(),
                                           scope.GetExceptionState());
  auto* source = MakeGarbageCollected<V8ImageBitmapSource>(
      ImageData::Create(/*width=*/4096, /*height=*/2048, ASSERT_NO_EXCEPTION));

  TestFuture<SkBitmap,
             shape_detection::mojom::blink::BarcodeDetection::DetectCallback>
      detect_future;
  EXPECT_CALL(provider.detection(), Detect)
      .WillOnce(InvokeFuture(detect_future));

  auto promise = detector->detect(scope.GetScriptState(), source,
                                  scope.GetExceptionState());
  ASSERT_FALSE(scope.GetExceptionState().HadException());

  auto [bitmap, callback] = detect_future.Take();
  EXPECT_EQ(bitmap.width(), 2048);
  EXPECT_EQ(bitmap.height(), 1024);

  std::move(callback).Run(MakeMockBarcodeResults());

  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  ASSERT_TRUE(tester.IsFulfilled());

  auto results = NativeValueTraits<IDLSequence<DetectedBarcode>>::NativeValue(
      scope.GetIsolate(), tester.Value().V8Value(), ASSERT_NO_EXCEPTION);
  ASSERT_EQ(1u, results.size());
  ExpectScaledBarcodeResult(results[0], /*scale_x=*/2.0f, /*scale_y=*/2.0f);
}

TEST_F(BarcodeDetectorTest, DownscalesPortraitImageAndRescalesCoordinates) {
  V8TestingScope scope;
  FakeBarcodeDetectionProvider provider(
      scope.GetExecutionContext()->GetBrowserInterfaceBroker());
  auto* detector = BarcodeDetector::Create(scope.GetExecutionContext(),
                                           BarcodeDetectorOptions::Create(),
                                           scope.GetExceptionState());
  auto* source = MakeGarbageCollected<V8ImageBitmapSource>(
      ImageData::Create(/*width=*/1536, /*height=*/3072, ASSERT_NO_EXCEPTION));

  TestFuture<SkBitmap,
             shape_detection::mojom::blink::BarcodeDetection::DetectCallback>
      detect_future;
  EXPECT_CALL(provider.detection(), Detect)
      .WillOnce(InvokeFuture(detect_future));

  auto promise = detector->detect(scope.GetScriptState(), source,
                                  scope.GetExceptionState());
  ASSERT_FALSE(scope.GetExceptionState().HadException());

  auto [bitmap, callback] = detect_future.Take();
  EXPECT_EQ(bitmap.width(), 1024);
  EXPECT_EQ(bitmap.height(), 2048);

  std::move(callback).Run(MakeMockBarcodeResults());

  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  ASSERT_TRUE(tester.IsFulfilled());

  auto results = NativeValueTraits<IDLSequence<DetectedBarcode>>::NativeValue(
      scope.GetIsolate(), tester.Value().V8Value(), ASSERT_NO_EXCEPTION);
  ASSERT_EQ(1u, results.size());
  ExpectScaledBarcodeResult(results[0], /*scale_x=*/1.5f, /*scale_y=*/1.5f);
}

TEST_F(BarcodeDetectorTest, DownscalesOddDimensionsWithIndependentAxisScales) {
  V8TestingScope scope;
  FakeBarcodeDetectionProvider provider(
      scope.GetExecutionContext()->GetBrowserInterfaceBroker());
  auto* detector = BarcodeDetector::Create(scope.GetExecutionContext(),
                                           BarcodeDetectorOptions::Create(),
                                           scope.GetExceptionState());
  auto* source = MakeGarbageCollected<V8ImageBitmapSource>(
      ImageData::Create(/*width=*/4000, /*height=*/1999, ASSERT_NO_EXCEPTION));

  TestFuture<SkBitmap,
             shape_detection::mojom::blink::BarcodeDetection::DetectCallback>
      detect_future;
  EXPECT_CALL(provider.detection(), Detect)
      .WillOnce(InvokeFuture(detect_future));

  auto promise = detector->detect(scope.GetScriptState(), source,
                                  scope.GetExceptionState());
  ASSERT_FALSE(scope.GetExceptionState().HadException());

  auto [bitmap, callback] = detect_future.Take();
  EXPECT_EQ(bitmap.width(), 2048);
  EXPECT_EQ(bitmap.height(), 1023);

  std::move(callback).Run(MakeMockBarcodeResults());

  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  ASSERT_TRUE(tester.IsFulfilled());

  auto results = NativeValueTraits<IDLSequence<DetectedBarcode>>::NativeValue(
      scope.GetIsolate(), tester.Value().V8Value(), ASSERT_NO_EXCEPTION);
  ASSERT_EQ(1u, results.size());
  ExpectScaledBarcodeResult(results[0], /*scale_x=*/4000.0f / 2048.0f,
                            /*scale_y=*/1999.0f / 1023.0f);
}

TEST_F(BarcodeDetectorTest, DownscalesAtMinDimensionBoundary) {
  V8TestingScope scope;
  FakeBarcodeDetectionProvider provider(
      scope.GetExecutionContext()->GetBrowserInterfaceBroker());
  auto* detector = BarcodeDetector::Create(scope.GetExecutionContext(),
                                           BarcodeDetectorOptions::Create(),
                                           scope.GetExceptionState());
  auto* source = MakeGarbageCollected<V8ImageBitmapSource>(
      ImageData::Create(/*width=*/4096, /*height=*/8, ASSERT_NO_EXCEPTION));

  TestFuture<SkBitmap,
             shape_detection::mojom::blink::BarcodeDetection::DetectCallback>
      detect_future;
  EXPECT_CALL(provider.detection(), Detect)
      .WillOnce(InvokeFuture(detect_future));

  auto promise = detector->detect(scope.GetScriptState(), source,
                                  scope.GetExceptionState());
  ASSERT_FALSE(scope.GetExceptionState().HadException());

  auto [bitmap, callback] = detect_future.Take();
  EXPECT_EQ(bitmap.width(), 2048);
  EXPECT_EQ(bitmap.height(), 4);
  std::move(callback).Run({});

  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsFulfilled());
  EXPECT_EQ(0u, scope.GetPage().GetConsoleMessageStorage().size());
}

TEST_F(BarcodeDetectorTest, ResolvesEmptyForExtremeAspectRatioAfterDownscale) {
  V8TestingScope scope;
  FakeBarcodeDetectionProvider provider(
      scope.GetExecutionContext()->GetBrowserInterfaceBroker());
  auto* detector = BarcodeDetector::Create(scope.GetExecutionContext(),
                                           BarcodeDetectorOptions::Create(),
                                           scope.GetExceptionState());
  auto* source = MakeGarbageCollected<V8ImageBitmapSource>(
      ImageData::Create(/*width=*/4096, /*height=*/4, ASSERT_NO_EXCEPTION));

  EXPECT_CALL(provider.detection(), Detect).Times(0);

  auto promise = detector->detect(scope.GetScriptState(), source,
                                  scope.GetExceptionState());
  ASSERT_FALSE(scope.GetExceptionState().HadException());
  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  ASSERT_TRUE(tester.IsFulfilled());

  auto results = NativeValueTraits<IDLSequence<DetectedBarcode>>::NativeValue(
      scope.GetIsolate(), tester.Value().V8Value(), ASSERT_NO_EXCEPTION);
  EXPECT_TRUE(results.empty());

  auto& console = scope.GetPage().GetConsoleMessageStorage();
  ASSERT_EQ(1u, console.size());
  EXPECT_EQ(mojom::blink::ConsoleMessageLevel::kWarning,
            console.at(0)->GetLevel());
}

TEST_F(BarcodeDetectorTest,
       ResolvesEmptyForExtremeAspectRatioJustBelowMinDimension) {
  V8TestingScope scope;
  FakeBarcodeDetectionProvider provider(
      scope.GetExecutionContext()->GetBrowserInterfaceBroker());
  auto* detector = BarcodeDetector::Create(scope.GetExecutionContext(),
                                           BarcodeDetectorOptions::Create(),
                                           scope.GetExceptionState());
  // 4096x6 downscales to 2048x3, just below kMinImageDimension (4).
  auto* source = MakeGarbageCollected<V8ImageBitmapSource>(
      ImageData::Create(/*width=*/4096, /*height=*/6, ASSERT_NO_EXCEPTION));

  EXPECT_CALL(provider.detection(), Detect).Times(0);

  auto promise = detector->detect(scope.GetScriptState(), source,
                                  scope.GetExceptionState());
  ASSERT_FALSE(scope.GetExceptionState().HadException());
  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  ASSERT_TRUE(tester.IsFulfilled());

  auto results = NativeValueTraits<IDLSequence<DetectedBarcode>>::NativeValue(
      scope.GetIsolate(), tester.Value().V8Value(), ASSERT_NO_EXCEPTION);
  EXPECT_TRUE(results.empty());

  auto& console = scope.GetPage().GetConsoleMessageStorage();
  ASSERT_EQ(1u, console.size());
  EXPECT_EQ(mojom::blink::ConsoleMessageLevel::kWarning,
            console.at(0)->GetLevel());
}

TEST_F(BarcodeDetectorTest,
       ResolvesEmptyForPortraitExtremeAspectRatioAfterDownscale) {
  V8TestingScope scope;
  FakeBarcodeDetectionProvider provider(
      scope.GetExecutionContext()->GetBrowserInterfaceBroker());
  auto* detector = BarcodeDetector::Create(scope.GetExecutionContext(),
                                           BarcodeDetectorOptions::Create(),
                                           scope.GetExceptionState());
  auto* source = MakeGarbageCollected<V8ImageBitmapSource>(
      ImageData::Create(/*width=*/4, /*height=*/4096, ASSERT_NO_EXCEPTION));

  EXPECT_CALL(provider.detection(), Detect).Times(0);

  auto promise = detector->detect(scope.GetScriptState(), source,
                                  scope.GetExceptionState());
  ASSERT_FALSE(scope.GetExceptionState().HadException());
  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  ASSERT_TRUE(tester.IsFulfilled());

  auto results = NativeValueTraits<IDLSequence<DetectedBarcode>>::NativeValue(
      scope.GetIsolate(), tester.Value().V8Value(), ASSERT_NO_EXCEPTION);
  EXPECT_TRUE(results.empty());

  auto& console = scope.GetPage().GetConsoleMessageStorage();
  ASSERT_EQ(1u, console.size());
  EXPECT_EQ(mojom::blink::ConsoleMessageLevel::kWarning,
            console.at(0)->GetLevel());
}

TEST_F(BarcodeDetectorTest, MultipleConcurrentDetectsWithDifferentDimensions) {
  V8TestingScope scope;
  FakeBarcodeDetectionProvider provider(
      scope.GetExecutionContext()->GetBrowserInterfaceBroker());
  auto* detector = BarcodeDetector::Create(scope.GetExecutionContext(),
                                           BarcodeDetectorOptions::Create(),
                                           scope.GetExceptionState());
  auto* source1 = MakeGarbageCollected<V8ImageBitmapSource>(
      ImageData::Create(/*width=*/4096, /*height=*/2048, ASSERT_NO_EXCEPTION));
  auto* source2 = MakeGarbageCollected<V8ImageBitmapSource>(
      ImageData::Create(/*width=*/1536, /*height=*/3072, ASSERT_NO_EXCEPTION));

  TestFuture<SkBitmap,
             shape_detection::mojom::blink::BarcodeDetection::DetectCallback>
      detect_future1;
  TestFuture<SkBitmap,
             shape_detection::mojom::blink::BarcodeDetection::DetectCallback>
      detect_future2;
  {
    testing::InSequence seq;
    EXPECT_CALL(provider.detection(), Detect)
        .WillOnce(InvokeFuture(detect_future1));
    EXPECT_CALL(provider.detection(), Detect)
        .WillOnce(InvokeFuture(detect_future2));
  }

  auto promise1 = detector->detect(scope.GetScriptState(), source1,
                                   scope.GetExceptionState());
  ASSERT_FALSE(scope.GetExceptionState().HadException());
  auto promise2 = detector->detect(scope.GetScriptState(), source2,
                                   scope.GetExceptionState());
  ASSERT_FALSE(scope.GetExceptionState().HadException());

  auto [bitmap1, callback1] = detect_future1.Take();
  EXPECT_EQ(bitmap1.width(), 2048);
  EXPECT_EQ(bitmap1.height(), 1024);

  auto [bitmap2, callback2] = detect_future2.Take();
  EXPECT_EQ(bitmap2.width(), 1024);
  EXPECT_EQ(bitmap2.height(), 2048);

  std::move(callback1).Run(MakeMockBarcodeResults());
  std::move(callback2).Run(MakeMockBarcodeResults());

  ScriptPromiseTester tester1(scope.GetScriptState(), promise1);
  ScriptPromiseTester tester2(scope.GetScriptState(), promise2);
  tester1.WaitUntilSettled();
  tester2.WaitUntilSettled();
  ASSERT_TRUE(tester1.IsFulfilled());
  ASSERT_TRUE(tester2.IsFulfilled());

  auto results1 = NativeValueTraits<IDLSequence<DetectedBarcode>>::NativeValue(
      scope.GetIsolate(), tester1.Value().V8Value(), ASSERT_NO_EXCEPTION);
  ASSERT_EQ(1u, results1.size());
  ExpectScaledBarcodeResult(results1[0], /*scale_x=*/2.0f, /*scale_y=*/2.0f);

  auto results2 = NativeValueTraits<IDLSequence<DetectedBarcode>>::NativeValue(
      scope.GetIsolate(), tester2.Value().V8Value(), ASSERT_NO_EXCEPTION);
  ASSERT_EQ(1u, results2.size());
  ExpectScaledBarcodeResult(results2[0], /*scale_x=*/1.5f, /*scale_y=*/1.5f);
}

void FlushBackgroundResize(
    BarcodeDetector* detector,
    scoped_refptr<base::SingleThreadTaskRunner> main_task_runner) {
  ASSERT_TRUE(detector->resize_task_runner_for_testing());
  base::RunLoop loop;
  detector->resize_task_runner_for_testing()->PostTask(
      FROM_HERE, base::BindOnce(
                     [](scoped_refptr<base::SingleThreadTaskRunner> runner,
                        base::OnceClosure quit) {
                       runner->PostTask(FROM_HERE, std::move(quit));
                     },
                     std::move(main_task_runner), loop.QuitClosure()));
  loop.Run();
}

TEST_F(BarcodeDetectorTest, ExecutionContextDestroyedDuringBackgroundResize) {
  V8TestingScope scope;
  FakeBarcodeDetectionProvider provider(
      scope.GetExecutionContext()->GetBrowserInterfaceBroker());
  auto* detector = BarcodeDetector::Create(scope.GetExecutionContext(),
                                           BarcodeDetectorOptions::Create(),
                                           scope.GetExceptionState());
  auto* source = MakeGarbageCollected<V8ImageBitmapSource>(
      ImageData::Create(/*width=*/4096, /*height=*/2048, ASSERT_NO_EXCEPTION));
  scoped_refptr<base::SingleThreadTaskRunner> main_task_runner =
      scope.GetExecutionContext()->GetTaskRunner(TaskType::kMiscPlatformAPI);

  EXPECT_CALL(provider.detection(), Detect).Times(0);

  detector->detect(scope.GetScriptState(), source, scope.GetExceptionState());
  ASSERT_FALSE(scope.GetExceptionState().HadException());

  scope.GetExecutionContext()->NotifyContextDestroyed();
  FlushBackgroundResize(detector, std::move(main_task_runner));
  ThreadState::Current()->CollectAllGarbageForTesting();
}

TEST_F(BarcodeDetectorTest, DisconnectDuringBackgroundResizeRejectsCleanly) {
  V8TestingScope scope;
  FakeBarcodeDetectionProvider provider(
      scope.GetExecutionContext()->GetBrowserInterfaceBroker());
  base::RunLoop loop;
  provider.SetCreateCallback(loop.QuitClosure());
  auto* detector = BarcodeDetector::Create(scope.GetExecutionContext(),
                                           BarcodeDetectorOptions::Create(),
                                           scope.GetExceptionState());
  loop.Run();
  auto* source = MakeGarbageCollected<V8ImageBitmapSource>(
      ImageData::Create(/*width=*/4096, /*height=*/2048, ASSERT_NO_EXCEPTION));
  scoped_refptr<base::SingleThreadTaskRunner> main_task_runner =
      scope.GetExecutionContext()->GetTaskRunner(TaskType::kMiscPlatformAPI);

  EXPECT_CALL(provider.detection(), Detect).Times(0);

  auto promise = detector->detect(scope.GetScriptState(), source,
                                  scope.GetExceptionState());
  ASSERT_FALSE(scope.GetExceptionState().HadException());

  provider.detection().Disconnect();

  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsRejected());

  // Flush the background resize task and its main-thread callback to verify
  // Detect() is not invoked after disconnect.
  FlushBackgroundResize(detector, std::move(main_task_runner));
}

TEST_F(BarcodeDetectorDownscaleDisabledTest, KillswitchDisablesDownscaling) {
  V8TestingScope scope;
  FakeBarcodeDetectionProvider provider(
      scope.GetExecutionContext()->GetBrowserInterfaceBroker());
  auto* detector = BarcodeDetector::Create(scope.GetExecutionContext(),
                                           BarcodeDetectorOptions::Create(),
                                           scope.GetExceptionState());
  auto* source = MakeGarbageCollected<V8ImageBitmapSource>(
      ImageData::Create(/*width=*/4096, /*height=*/2048, ASSERT_NO_EXCEPTION));

  TestFuture<SkBitmap,
             shape_detection::mojom::blink::BarcodeDetection::DetectCallback>
      detect_future;
  EXPECT_CALL(provider.detection(), Detect)
      .WillOnce(InvokeFuture(detect_future));

  auto promise = detector->detect(scope.GetScriptState(), source,
                                  scope.GetExceptionState());
  ASSERT_FALSE(scope.GetExceptionState().HadException());

  auto [bitmap, callback] = detect_future.Take();
  EXPECT_EQ(bitmap.width(), 4096);
  EXPECT_EQ(bitmap.height(), 2048);
  std::move(callback).Run({});

  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsFulfilled());
}

}  // namespace

}  // namespace blink
