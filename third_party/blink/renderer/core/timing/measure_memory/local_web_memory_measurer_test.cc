// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/timing/measure_memory/local_web_memory_measurer.h"

#include <utility>

#include "base/byte_size.h"
#include "base/run_loop.h"
#include "base/task/bind_post_task.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/workers/dedicated_worker_test.h"
#include "third_party/blink/renderer/platform/bindings/v8_per_isolate_data.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "v8/include/v8-isolate.h"
#include "v8/include/v8-local-handle.h"
#include "v8/include/v8-statistics.h"

namespace blink {

namespace {

class LocalWebMemoryMeasurerTest : public DedicatedWorkerTest {
 public:
  LocalWebMemoryMeasurerTest()
      : DedicatedWorkerTest(
            base::test::TaskEnvironment::TimeSource::SYSTEM_TIME) {}
};

TEST_F(LocalWebMemoryMeasurerTest, MeasureMemoryMultipleContexts) {
  const String source_code = "globalThis.array = new Array(1000000).fill(0);";
  StartWorker(source_code);
  WaitUntilWorkerIsRunning();

  constexpr base::ByteSize kBytesPerArrayElement = base::ByteSize(4);
  constexpr size_t kArrayLength = 1000000;
  constexpr base::ByteSize kExpectedLowerBound =
      kBytesPerArrayElement * kArrayLength;

  base::RunLoop run_loop;
  LocalWebMemoryMeasurer::WebMemoryMeasurementPtr result;
  LocalWebMemoryMeasurer::ResultCallback on_complete =
      base::BindPostTaskToCurrentDefault(blink::BindOnce(
          [](base::RunLoop* run_loop,
             LocalWebMemoryMeasurer::WebMemoryMeasurementPtr* result,
             LocalWebMemoryMeasurer::WebMemoryMeasurementPtr measurement) {
            *result = std::move(measurement);
            run_loop->Quit();
          },
          blink::Unretained(&run_loop), blink::Unretained(&result)));

  RunOnWorkerThread(CrossThreadBindOnce(
      [](LocalWebMemoryMeasurer::ResultCallback callback,
         ExecutionContext* context) {
        v8::Isolate* isolate = context->GetIsolate();
        v8::HandleScope handle_scope(isolate);
        // Create an extra v8::Context in the worker isolate.
        V8PerIsolateData::From(isolate)->EnsureScriptRegexpContext();
        v8::HeapStatistics heap_statistics;
        isolate->GetHeapStatistics(&heap_statistics);
        EXPECT_EQ(heap_statistics.number_of_native_contexts(), 2u);

        LocalWebMemoryMeasurer::StartMeasurement(
            isolate, LocalWebMemoryMeasurer::WebMemoryMeasurement::Mode::kEager,
            std::move(callback),
            LocalWebMemoryMeasurer::WebMemoryAttribution::Scope::kServiceWorker,
            String("http://fake.url/"));
      },
      std::move(on_complete)));

  run_loop.Run();
  ASSERT_TRUE(result);
  ASSERT_EQ(result->breakdown.size(), 1u);
  ASSERT_TRUE(result->breakdown[0]->memory.has_value());
  EXPECT_LE(kExpectedLowerBound, *result->breakdown[0]->memory);
  ASSERT_EQ(result->breakdown[0]->attribution.size(), 1u);
  EXPECT_EQ(LocalWebMemoryMeasurer::WebMemoryAttribution::Scope::kServiceWorker,
            result->breakdown[0]->attribution[0]->scope);
  EXPECT_EQ(String("http://fake.url/"),
            result->breakdown[0]->attribution[0]->url);
}

}  // namespace

}  // namespace blink
