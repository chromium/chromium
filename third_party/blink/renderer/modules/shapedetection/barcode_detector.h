// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_MODULES_SHAPEDETECTION_BARCODE_DETECTOR_H_
#define THIRD_PARTY_BLINK_RENDERER_MODULES_SHAPEDETECTION_BARCODE_DETECTOR_H_

#include "base/feature_list.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/sequenced_task_runner.h"
#include "services/shape_detection/public/mojom/barcodedetection.mojom-blink.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_barcode_format.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_typedefs.h"
#include "third_party/blink/renderer/modules/modules_export.h"
#include "third_party/blink/renderer/platform/bindings/script_wrappable.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_set.h"
#include "third_party/blink/renderer/platform/mojo/heap_mojo_remote.h"
#include "third_party/blink/renderer/platform/mojo/heap_mojo_wrapper_mode.h"

class SkBitmap;

namespace blink {

MODULES_EXPORT BASE_DECLARE_FEATURE(kBarcodeDetectorDownscaleOversizedImages);

class DetectedBarcode;
class ExecutionContext;
class BarcodeDetectorOptions;

class MODULES_EXPORT BarcodeDetector final : public ScriptWrappable {
  DEFINE_WRAPPERTYPEINFO();

 public:
  static BarcodeDetector* Create(ExecutionContext*,
                                 const BarcodeDetectorOptions*,
                                 ExceptionState& exception_state);

  // Barcode Detection API functions.
  static ScriptPromise<IDLSequence<V8BarcodeFormat>> getSupportedFormats(
      ScriptState*);

  static V8BarcodeFormat::Enum BarcodeFormatToEnum(
      const shape_detection::mojom::BarcodeFormat format);

  ScriptPromise<IDLSequence<DetectedBarcode>> detect(ScriptState*,
                                                     const V8ImageBitmapSource*,
                                                     ExceptionState&);

  explicit BarcodeDetector(ExecutionContext*,
                           const BarcodeDetectorOptions*,
                           ExceptionState&);
  ~BarcodeDetector() override = default;

  void Trace(Visitor*) const override;

  base::SequencedTaskRunner* resize_task_runner_for_testing() const {
    return resize_task_runner_.get();
  }

 private:
  void OnBitmapResized(ScriptPromiseResolver<IDLSequence<DetectedBarcode>>*,
                       float scale_x,
                       float scale_y,
                       SkBitmap resized_bitmap);

  void OnDetectBarcodes(
      ScriptPromiseResolver<IDLSequence<DetectedBarcode>>*,
      float scale_x,
      float scale_y,
      Vector<shape_detection::mojom::blink::BarcodeDetectionResultPtr>);

  void OnConnectionError();

  HeapMojoRemote<shape_detection::mojom::blink::BarcodeDetection> service_;

  HeapHashSet<Member<ScriptPromiseResolverBase>> detect_requests_;

  scoped_refptr<base::SequencedTaskRunner> resize_task_runner_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_MODULES_SHAPEDETECTION_BARCODE_DETECTOR_H_
