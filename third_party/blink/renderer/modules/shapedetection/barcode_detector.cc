// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/shapedetection/barcode_detector.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "build/build_config.h"
#include "skia/ext/image_operations.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_throw_dom_exception.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_barcode_detector_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_detected_barcode.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_point_2d.h"
#include "third_party/blink/renderer/core/dom/dom_exception.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/geometry/dom_rect.h"
#include "third_party/blink/renderer/core/inspector/console_message.h"
#include "third_party/blink/renderer/core/workers/worker_thread.h"
#include "third_party/blink/renderer/modules/canvas/imagebitmap/image_bitmap_source_util.h"
#include "third_party/blink/renderer/modules/shapedetection/barcode_detector_statics.h"
#include "third_party/blink/renderer/platform/bindings/enumeration_base.h"
#include "third_party/blink/renderer/platform/heap/cross_thread_handle.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/scheduler/public/post_cross_thread_task.h"
#include "third_party/blink/renderer/platform/scheduler/public/worker_pool.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"
#include "ui/gfx/geometry/rect_f.h"

namespace blink {

// When enabled, images larger than kMaxImageDimension are downscaled before
// passing to the barcode detection service.
BASE_FEATURE(kBarcodeDetectorDownscaleOversizedImages,
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_WIN)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

namespace {

// Minimum and maximum image dimensions supported by the barcode detection
// service. Images exceeding `kMaxImageDimension` are downscaled off-thread in
// the renderer when `kBarcodeDetectorDownscaleOversizedImages` is enabled.
// LINT.IfChange(BarcodeImageDimensions)
constexpr int kMinImageDimension = 4;
constexpr int kMaxImageDimension = 2048;
// LINT.ThenChange(
//     //services/shape_detection/barcode_detection_impl_chrome.cc:BarcodeImageDimensions,
//     //services/shape_detection/android/java/src/org/chromium/shape_detection/BarcodeDetectionImpl.java:BarcodeImageDimensions
// )

void ResizeBitmapOnBackgroundThread(
    SkBitmap bitmap,
    int scaled_width,
    int scaled_height,
    scoped_refptr<base::SingleThreadTaskRunner> task_runner,
    CrossThreadOnceFunction<void(SkBitmap)> done_callback) {
  // Use Hamming-1 for non-ringing anti-aliased downscaling of barcode edges.
  SkBitmap resized = skia::ImageOperations::Resize(
      bitmap, skia::ImageOperations::RESIZE_HAMMING1, scaled_width,
      scaled_height);
  resized.setImmutable();
  PostCrossThreadTask(
      *task_runner, FROM_HERE,
      CrossThreadBindOnce(std::move(done_callback), std::move(resized)));
}

shape_detection::mojom::blink::BarcodeFormat IdlEnumToBarcodeFormat(
    V8BarcodeFormat format) {
  using IdlFormat = V8BarcodeFormat::Enum;
  using MojoFormat = shape_detection::mojom::blink::BarcodeFormat;
  switch (format.AsEnum()) {
    case IdlFormat::kAztec:
      return MojoFormat::AZTEC;
    case IdlFormat::kCode128:
      return MojoFormat::CODE_128;
    case IdlFormat::kCode39:
      return MojoFormat::CODE_39;
    case IdlFormat::kCode93:
      return MojoFormat::CODE_93;
    case IdlFormat::kCodabar:
      return MojoFormat::CODABAR;
    case IdlFormat::kDataMatrix:
      return MojoFormat::DATA_MATRIX;
    case IdlFormat::kEan13:
      return MojoFormat::EAN_13;
    case IdlFormat::kEan8:
      return MojoFormat::EAN_8;
    case IdlFormat::kItf:
      return MojoFormat::ITF;
    case IdlFormat::kPdf417:
      return MojoFormat::PDF417;
    case IdlFormat::kQrCode:
      return MojoFormat::QR_CODE;
    case IdlFormat::kUpcA:
      return MojoFormat::UPC_A;
    case IdlFormat::kUpcE:
      return MojoFormat::UPC_E;
    case IdlFormat::kUnknown:
      return MojoFormat::UNKNOWN;
  }
}

}  // anonymous namespace

BarcodeDetector* BarcodeDetector::Create(ExecutionContext* context,
                                         const BarcodeDetectorOptions* options,
                                         ExceptionState& exception_state) {
  return MakeGarbageCollected<BarcodeDetector>(context, options,
                                               exception_state);
}

BarcodeDetector::BarcodeDetector(ExecutionContext* context,
                                 const BarcodeDetectorOptions* options,
                                 ExceptionState& exception_state)
    : service_(context) {
  auto barcode_detector_options =
      shape_detection::mojom::blink::BarcodeDetectorOptions::New();

  if (options->hasFormats()) {
    // TODO(https://github.com/WICG/shape-detection-api/issues/66):
    // potentially process UNKNOWN as platform-specific formats.
    for (const auto& format_string : options->formats()) {
      auto format = IdlEnumToBarcodeFormat(format_string);
      if (format != shape_detection::mojom::blink::BarcodeFormat::UNKNOWN)
        barcode_detector_options->formats.push_back(format);
    }

    if (barcode_detector_options->formats.empty()) {
      exception_state.ThrowTypeError("Hint option provided, but is empty.");
      return;
    }
  }

  // See https://bit.ly/2S0zRAS for task types.
  auto task_runner = context->GetTaskRunner(TaskType::kMiscPlatformAPI);

  BarcodeDetectorStatics::From(context)->CreateBarcodeDetection(
      service_.BindNewPipeAndPassReceiver(task_runner),
      std::move(barcode_detector_options));
  service_.set_disconnect_handler(
      BindOnce(&BarcodeDetector::OnConnectionError, WrapWeakPersistent(this)));
}

// static
ScriptPromise<IDLSequence<V8BarcodeFormat>>
BarcodeDetector::getSupportedFormats(ScriptState* script_state) {
  ExecutionContext* context = ExecutionContext::From(script_state);
  return BarcodeDetectorStatics::From(context)->EnumerateSupportedFormats(
      script_state);
}

// static
V8BarcodeFormat::Enum BarcodeDetector::BarcodeFormatToEnum(
    const shape_detection::mojom::BarcodeFormat format) {
  switch (format) {
    case shape_detection::mojom::BarcodeFormat::AZTEC:
      return V8BarcodeFormat::Enum::kAztec;
    case shape_detection::mojom::BarcodeFormat::CODE_128:
      return V8BarcodeFormat::Enum::kCode128;
    case shape_detection::mojom::BarcodeFormat::CODE_39:
      return V8BarcodeFormat::Enum::kCode39;
    case shape_detection::mojom::BarcodeFormat::CODE_93:
      return V8BarcodeFormat::Enum::kCode93;
    case shape_detection::mojom::BarcodeFormat::CODABAR:
      return V8BarcodeFormat::Enum::kCodabar;
    case shape_detection::mojom::BarcodeFormat::DATA_MATRIX:
      return V8BarcodeFormat::Enum::kDataMatrix;
    case shape_detection::mojom::BarcodeFormat::EAN_13:
      return V8BarcodeFormat::Enum::kEan13;
    case shape_detection::mojom::BarcodeFormat::EAN_8:
      return V8BarcodeFormat::Enum::kEan8;
    case shape_detection::mojom::BarcodeFormat::ITF:
      return V8BarcodeFormat::Enum::kItf;
    case shape_detection::mojom::BarcodeFormat::PDF417:
      return V8BarcodeFormat::Enum::kPdf417;
    case shape_detection::mojom::BarcodeFormat::QR_CODE:
      return V8BarcodeFormat::Enum::kQrCode;
    case shape_detection::mojom::BarcodeFormat::UNKNOWN:
      return V8BarcodeFormat::Enum::kUnknown;
    case shape_detection::mojom::BarcodeFormat::UPC_A:
      return V8BarcodeFormat::Enum::kUpcA;
    case shape_detection::mojom::BarcodeFormat::UPC_E:
      return V8BarcodeFormat::Enum::kUpcE;
  }
}

ScriptPromise<IDLSequence<DetectedBarcode>> BarcodeDetector::detect(
    ScriptState* script_state,
    const V8ImageBitmapSource* image_source,
    ExceptionState& exception_state) {
  std::optional<SkBitmap> bitmap = GetBitmapFromV8ImageBitmapSource(
      script_state, image_source, exception_state);
  if (!bitmap) {
    return ScriptPromise<IDLSequence<DetectedBarcode>>();
  }

  auto* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<IDLSequence<DetectedBarcode>>>(
          script_state, exception_state.GetContext());
  auto promise = resolver->Promise();
  if (bitmap->isNull()) {
    resolver->Resolve(HeapVector<Member<DetectedBarcode>>());
    return promise;
  }

  if (!service_.is_bound()) {
    resolver->RejectWithDOMException(DOMExceptionCode::kNotSupportedError,
                                     "Barcode detection service unavailable.");
    return promise;
  }

  const int width = bitmap->width();
  const int height = bitmap->height();
  const int max_dimension = std::max(width, height);
  if (max_dimension > kMaxImageDimension &&
      base::FeatureList::IsEnabled(kBarcodeDetectorDownscaleOversizedImages)) {
    const double scale =
        static_cast<double>(kMaxImageDimension) / max_dimension;
    const int scaled_width = std::min(
        kMaxImageDimension, static_cast<int>(std::lround(width * scale)));
    const int scaled_height = std::min(
        kMaxImageDimension, static_cast<int>(std::lround(height * scale)));
    if (scaled_width < kMinImageDimension ||
        scaled_height < kMinImageDimension) {
      ExecutionContext::From(script_state)
          ->AddConsoleMessage(MakeGarbageCollected<ConsoleMessage>(
              mojom::blink::ConsoleMessageSource::kOther,
              mojom::blink::ConsoleMessageLevel::kWarning,
              "BarcodeDetector: skipping image because its downscaled "
              "dimensions are below the minimum supported size."));
      resolver->Resolve(HeapVector<Member<DetectedBarcode>>());
      return promise;
    }

    const float scale_x = static_cast<float>(width) / scaled_width;
    const float scale_y = static_cast<float>(height) / scaled_height;
    if (!bitmap->isImmutable()) {
      bitmap->setImmutable();
    }
    if (!resize_task_runner_) {
      resize_task_runner_ = worker_pool::CreateSequencedTaskRunner(
          {base::TaskPriority::USER_VISIBLE,
           base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN});
    }
    scoped_refptr<base::SingleThreadTaskRunner> task_runner =
        ExecutionContext::From(script_state)
            ->GetTaskRunner(TaskType::kMiscPlatformAPI);
    detect_requests_.insert(resolver);
    PostCrossThreadTask(
        *resize_task_runner_, FROM_HERE,
        CrossThreadBindOnce(
            &ResizeBitmapOnBackgroundThread, std::move(*bitmap), scaled_width,
            scaled_height, std::move(task_runner),
            CrossThreadBindOnce(&BarcodeDetector::OnBitmapResized,
                                MakeUnwrappingCrossThreadHandle(this),
                                MakeUnwrappingCrossThreadHandle(resolver),
                                scale_x, scale_y)));
    return promise;
  }

  detect_requests_.insert(resolver);
  service_->Detect(
      std::move(*bitmap),
      BindOnce(&BarcodeDetector::OnDetectBarcodes, WrapPersistent(this),
               WrapPersistent(resolver), /*scale_x=*/1.0f, /*scale_y=*/1.0f));
  return promise;
}

void BarcodeDetector::OnBitmapResized(
    ScriptPromiseResolver<IDLSequence<DetectedBarcode>>* resolver,
    float scale_x,
    float scale_y,
    SkBitmap resized_bitmap) {
  if (!detect_requests_.Contains(resolver)) {
    return;
  }
  if (!IsInParallelAlgorithmRunnable(resolver->GetExecutionContext(),
                                     resolver->GetScriptState())) {
    detect_requests_.erase(resolver);
    return;
  }
  if (resized_bitmap.isNull()) {
    detect_requests_.erase(resolver);
    resolver->GetExecutionContext()->AddConsoleMessage(
        MakeGarbageCollected<ConsoleMessage>(
            mojom::blink::ConsoleMessageSource::kOther,
            mojom::blink::ConsoleMessageLevel::kWarning,
            "BarcodeDetector: failed to resize image; returning no results."));
    resolver->Resolve(HeapVector<Member<DetectedBarcode>>());
    return;
  }
  if (!service_.is_bound()) {
    detect_requests_.erase(resolver);
    resolver->RejectWithDOMException(DOMExceptionCode::kNotSupportedError,
                                     "Barcode detection service unavailable.");
    return;
  }
  service_->Detect(
      std::move(resized_bitmap),
      BindOnce(&BarcodeDetector::OnDetectBarcodes, WrapPersistent(this),
               WrapPersistent(resolver), scale_x, scale_y));
}

void BarcodeDetector::OnDetectBarcodes(
    ScriptPromiseResolver<IDLSequence<DetectedBarcode>>* resolver,
    float scale_x,
    float scale_y,
    Vector<shape_detection::mojom::blink::BarcodeDetectionResultPtr>
        barcode_detection_results) {
  DCHECK(detect_requests_.Contains(resolver));
  detect_requests_.erase(resolver);

  HeapVector<Member<DetectedBarcode>> detected_barcodes;
  for (const auto& barcode : barcode_detection_results) {
    HeapVector<Member<Point2D>> corner_points;
    for (const auto& corner_point : barcode->corner_points) {
      Point2D* point = Point2D::Create();
      point->setX(corner_point.x() * scale_x);
      point->setY(corner_point.y() * scale_y);
      corner_points.push_back(point);
    }

    gfx::RectF bounding_box = barcode->bounding_box;
    bounding_box.Scale(scale_x, scale_y);

    DetectedBarcode* detected_barcode = DetectedBarcode::Create();
    detected_barcode->setRawValue(barcode->raw_value);
    detected_barcode->setBoundingBox(DOMRectReadOnly::FromRectF(bounding_box));
    detected_barcode->setFormat(BarcodeFormatToEnum(barcode->format));
    detected_barcode->setCornerPoints(corner_points);
    detected_barcodes.push_back(detected_barcode);
  }

  resolver->Resolve(detected_barcodes);
}

void BarcodeDetector::OnConnectionError() {
  service_.reset();

  HeapHashSet<Member<ScriptPromiseResolverBase>> resolvers;
  resolvers.swap(detect_requests_);
  for (const auto& resolver : resolvers) {
    // Check if callback's resolver is still valid.
    if (!IsInParallelAlgorithmRunnable(resolver->GetExecutionContext(),
                                       resolver->GetScriptState())) {
      continue;
    }
    // Enter into resolver's context to support creating DOMException.
    ScriptState::Scope script_state_scope(resolver->GetScriptState());

    resolver->Reject(V8ThrowDOMException::CreateOrDie(
        resolver->GetScriptState()->GetIsolate(),
        DOMExceptionCode::kNotSupportedError,
        "Barcode Detection not implemented."));
  }
}

void BarcodeDetector::Trace(Visitor* visitor) const {
  ScriptWrappable::Trace(visitor);
  visitor->Trace(service_);
  visitor->Trace(detect_requests_);
}

}  // namespace blink
