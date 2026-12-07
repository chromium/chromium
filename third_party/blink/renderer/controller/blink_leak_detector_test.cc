// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/controller/blink_leak_detector.h"

#include "base/test/test_future.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/leak_detector/leak_detector.mojom-blink.h"
#include "third_party/blink/public/platform/web_url_response.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/platform/testing/scoped_mocked_url.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/url_test_helpers.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/wtf/hash_table.h"

namespace blink {
namespace {

class BlinkLeakDetectorTest : public SimTest {};

// Regression test for crbug.com/583128410: cancelling an in-flight EventSource
// during PerformLeakDetection() synchronously dispatches an 'error' event to
// page script, which can create a new Document (and thus insert a new
// ResourceFetcher into ResourceFetcher::MainThreadFetchers()) while
// PerformLeakDetection() is iterating over it.
TEST_F(BlinkLeakDetectorTest, EventSourceCancellationReentrancy) {
  if (!kEnableHeapHashTableModificationChecks) {
    GTEST_SKIP() << "HeapHashTable modification checks are disabled.";
  }

  const KURL sse_url("https://example.com/sse");
  WebURLResponse sse_response(sse_url);
  sse_response.SetMimeType("text/event-stream");
  sse_response.AddHttpHeaderField("Content-Type", "text/event-stream");
  sse_response.SetHttpStatusCode(200);
  test::ScopedMockedURL scoped_sse_url(sse_url);
  url_test_helpers::RegisterMockedURLLoadWithCustomResponse(
      sse_url, /*file_path=*/"", sse_response);

  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <!DOCTYPE html>
    <script>
      const es = new EventSource('https://example.com/sse');
      es.addEventListener('error', () => {
        document.implementation.createHTMLDocument('');
        console.log('error handler ran');
      });
    </script>
  )HTML");

  // Flush EventSource's initial 0ms connect timer so the underlying
  // ResourceLoader is started and in-flight (without completing the mocked URL
  // load).
  test::RunPendingTasks();

  mojo::Remote<mojom::blink::LeakDetector> leak_detector;
  BlinkLeakDetector::Bind(Window().GetTaskRunner(TaskType::kInternalTest),
                          leak_detector.BindNewPipeAndPassReceiver());

  base::test::TestFuture<mojom::blink::LeakDetectionResultPtr> result_future;
  leak_detector->PerformLeakDetection(result_future.GetCallback());

  mojom::blink::LeakDetectionResultPtr result = result_future.Take();
  ASSERT_TRUE(result);
  EXPECT_TRUE(ConsoleMessages().Contains("error handler ran"));
}

}  // namespace
}  // namespace blink
