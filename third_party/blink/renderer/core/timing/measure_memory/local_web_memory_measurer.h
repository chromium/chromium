// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_TIMING_MEASURE_MEMORY_LOCAL_WEB_MEMORY_MEASURER_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_TIMING_MEASURE_MEMORY_LOCAL_WEB_MEMORY_MEASURER_H_

#include "base/functional/callback.h"
#include "components/performance_manager/public/mojom/web_memory.mojom-blink.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "v8/include/v8.h"

namespace blink {

// Performs a memory measurement of a worker V8 isolate. It is a much
// simplified version of performance_manager::v8_memory::WebMemoryMeasurer
// and does not require aggregation of multiple nodes.
//
// This is used in service and shared workers.
class CORE_EXPORT LocalWebMemoryMeasurer : public v8::MeasureMemoryDelegate {
 public:
  using WebMemoryAttribution =
      performance_manager::mojom::blink::WebMemoryAttribution;
  using WebMemoryMeasurement =
      performance_manager::mojom::blink::WebMemoryMeasurement;
  using WebMemoryMeasurementPtr =
      performance_manager::mojom::blink::WebMemoryMeasurementPtr;
  using ResultCallback = base::OnceCallback<void(WebMemoryMeasurementPtr)>;

  ~LocalWebMemoryMeasurer() override;

  // Measures the memory usage of the given isolate using the given
  // measurement mode. When the measurement is done, it constructs
  // a new WebMemoryMeasurement containing a single breakdown entry
  // with the attribution set to the given scope and URL, and invokes
  // `callback` with the measurement result.
  static void StartMeasurement(v8::Isolate*,
                               WebMemoryMeasurement::Mode,
                               ResultCallback callback,
                               WebMemoryAttribution::Scope,
                               String attribution_url);

  // v8::MeasureMemoryDelegate overrides.
  bool ShouldMeasure(v8::Local<v8::Context> context) override;
  void MeasurementComplete(v8::MeasureMemoryDelegate::Result result) override;

 private:
  LocalWebMemoryMeasurer(ResultCallback,
                         WebMemoryAttribution::Scope,
                         String attribution_url);
  ResultCallback callback_;
  WebMemoryAttribution::Scope attribution_scope_;
  String attribution_url_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_TIMING_MEASURE_MEMORY_LOCAL_WEB_MEMORY_MEASURER_H_
