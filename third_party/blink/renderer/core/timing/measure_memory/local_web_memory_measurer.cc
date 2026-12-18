// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/timing/measure_memory/local_web_memory_measurer.h"

#include <memory>
#include <utility>

#include "base/byte_size.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/not_fatal_until.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace blink {

using performance_manager::mojom::blink::WebMemoryAttribution;
using performance_manager::mojom::blink::WebMemoryAttributionPtr;
using performance_manager::mojom::blink::WebMemoryBreakdownEntry;
using performance_manager::mojom::blink::WebMemoryBreakdownEntryPtr;
using performance_manager::mojom::blink::WebMemoryMeasurement;
using performance_manager::mojom::blink::WebMemoryMeasurementPtr;

namespace {
v8::MeasureMemoryExecution ToV8MeasureMemoryExecution(
    WebMemoryMeasurement::Mode mode) {
  switch (mode) {
    case WebMemoryMeasurement::Mode::kDefault:
      return v8::MeasureMemoryExecution::kDefault;
    case WebMemoryMeasurement::Mode::kEager:
      return v8::MeasureMemoryExecution::kEager;
  }
  NOTREACHED();
}
}  // anonymous namespace

// static
void LocalWebMemoryMeasurer::StartMeasurement(
    v8::Isolate* isolate,
    WebMemoryMeasurement::Mode mode,
    ResultCallback callback,
    WebMemoryAttribution::Scope attribution_scope,
    String attribution_url) {
  // We cannot use std::make_unique here because the constructor is private.
  auto delegate =
      std::unique_ptr<LocalWebMemoryMeasurer>(new LocalWebMemoryMeasurer(
          std::move(callback), attribution_scope, std::move(attribution_url)));
  isolate->MeasureMemory(std::move(delegate), ToV8MeasureMemoryExecution(mode));
}

LocalWebMemoryMeasurer::LocalWebMemoryMeasurer(
    ResultCallback callback,
    WebMemoryAttribution::Scope attribution_scope,
    String attribution_url)
    : callback_(std::move(callback)),
      attribution_scope_(attribution_scope),
      attribution_url_(std::move(attribution_url)) {}

LocalWebMemoryMeasurer::~LocalWebMemoryMeasurer() = default;

bool LocalWebMemoryMeasurer::ShouldMeasure(v8::Local<v8::Context> context) {
  return true;
}

void LocalWebMemoryMeasurer::MeasurementComplete(
    v8::MeasureMemoryDelegate::Result result) {
  CHECK_EQ(result.contexts.size(), result.sizes_in_bytes.size(),
           base::NotFatalUntil::M167);
  // All contexts in the worker isolate belong to this worker, so all memory of
  // the isolate can be attributed to it.
  base::ByteSize bytes(result.unattributed_size_in_bytes);
  for (size_t size : result.sizes_in_bytes) {
    bytes += base::ByteSize(size);
  }
  WebMemoryAttributionPtr attribution = WebMemoryAttribution::New();
  attribution->scope = attribution_scope_;
  attribution->url = attribution_url_;
  WebMemoryBreakdownEntryPtr breakdown = WebMemoryBreakdownEntry::New();
  breakdown->attribution.emplace_back(std::move(attribution));
  breakdown->memory = bytes;
  WebMemoryMeasurementPtr measurement = WebMemoryMeasurement::New();
  measurement->breakdown.push_back(std::move(breakdown));
  measurement->blink_memory = base::ByteSize(0);
  measurement->shared_memory = base::ByteSize(0);
  std::move(callback_).Run(std::move(measurement));
}

}  // namespace blink
