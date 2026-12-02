// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/ai/exception_helpers.h"

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/ai/ai_common.mojom-blink.h"
#include "third_party/blink/public/mojom/ai/model_streaming_responder.mojom-blink.h"
#include "third_party/blink/renderer/core/dom/dom_exception.h"
#include "third_party/blink/renderer/platform/bindings/exception_code.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"

namespace blink {
namespace {

TEST(ConvertModelStreamingResponseErrorToDOMException,
     InputTooLargeIncludesTokenCounts) {
  test::TaskEnvironment task_environment;
  DOMException* exception = ConvertModelStreamingResponseErrorToDOMException(
      mojom::blink::ModelStreamingResponseStatus::kErrorInputTooLarge,
      mojom::blink::QuotaErrorInfo::New(/*requested=*/5000u,
                                        /*quota=*/4096u));
  ASSERT_TRUE(exception);
  EXPECT_EQ(DOMException::GetErrorName(DOMExceptionCode::kQuotaExceededError),
            exception->name());
  EXPECT_EQ(
      "The input (5000 tokens) exceeds the model's context window quota (4096 "
      "tokens).",
      exception->message());
}

}  // namespace
}  // namespace blink
