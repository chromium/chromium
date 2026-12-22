// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/json/json_parser.h"

#include <stddef.h>
#include <stdint.h>

#include "base/containers/span.h"
#include "base/numerics/safe_conversions.h"
#include "testing/libfuzzer/libfuzzer_base_wrappers.h"
#include "third_party/blink/renderer/platform/json/json_values.h"
#include "third_party/blink/renderer/platform/testing/blink_fuzzer_test_support.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_uchar.h"

DEFINE_LLVM_FUZZER_TEST_ONE_INPUT_SPAN(const base::span<const uint8_t> data) {
  static blink::BlinkFuzzerTestSupport test_support =
      blink::BlinkFuzzerTestSupport();
  blink::test::TaskEnvironment task_environment;
  if (data.empty()) {
    return 0;
  }
  const bool is_16bit = (data[0] & 1) != 0;
  const base::span<const uint8_t> payload = data.subspan(1u);
  blink::String input;
  if (is_16bit) {
    const size_t char_count = payload.size() / sizeof(UChar);
    base::span<UChar> buffer;
    input = blink::String::CreateUninitialized(
        base::checked_cast<unsigned>(char_count), buffer);
    base::as_writable_byte_span(buffer).copy_from(
        payload.first(char_count * sizeof(UChar)));
  } else {
    input = blink::String(payload);
  }
  blink::JSONCommentState comment_state =
      blink::JSONCommentState::kAllowedButAbsent;
  blink::ParseJSON(input, comment_state, 500);
  return 0;
}
