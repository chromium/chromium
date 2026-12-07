// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/websockets/websocket_inflater.h"

#include <algorithm>
#include <string>
#include <tuple>
#include <vector>

#include "base/containers/extend.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "net/base/features.h"
#include "net/base/io_buffer.h"
#include "net/websockets/websocket_deflater.h"
#include "net/websockets/websocket_test_util.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace net {

namespace {

std::string ToString(IOBufferWithSize* buffer) {
  return std::string(buffer->data(), buffer->size());
}

// Runs each test with //third_party/zlib, and with the `zlib-rs` crate
// (`features::kRustZlibInWebSockets`).
class WebSocketInflaterTest : public testing::TestWithParam<bool> {
 public:
  WebSocketInflaterTest() {
    feature_list_.InitWithFeatureState(features::kRustZlibInWebSockets,
                                       GetParam());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         WebSocketInflaterTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "RustZlib" : "CZlib";
                         });

TEST_P(WebSocketInflaterTest, Construct) {
  WebSocketInflater inflater;
  ASSERT_TRUE(inflater.Initialize(15));

  EXPECT_EQ(0u, inflater.CurrentOutputSize());
}

TEST_P(WebSocketInflaterTest, InflateHelloTakeOverContext) {
  WebSocketInflater inflater;
  ASSERT_TRUE(inflater.Initialize(15));
  scoped_refptr<IOBufferWithSize> actual1, actual2;

  ASSERT_TRUE(inflater.AddBytes(
      base::byte_span_from_cstring("\xf2\x48\xcd\xc9\xc9\x07\x00")));
  ASSERT_TRUE(inflater.Finish());
  actual1 = inflater.GetOutput(inflater.CurrentOutputSize());
  ASSERT_TRUE(actual1.get());
  EXPECT_EQ("Hello", ToString(actual1.get()));
  EXPECT_EQ(0u, inflater.CurrentOutputSize());

  ASSERT_TRUE(
      inflater.AddBytes(base::byte_span_from_cstring("\xf2\x00\x11\x00\x00")));
  ASSERT_TRUE(inflater.Finish());
  actual2 = inflater.GetOutput(inflater.CurrentOutputSize());
  ASSERT_TRUE(actual2.get());
  EXPECT_EQ("Hello", ToString(actual2.get()));
  EXPECT_EQ(0u, inflater.CurrentOutputSize());
}

TEST_P(WebSocketInflaterTest, InflateHelloSmallCapacity) {
  WebSocketInflater inflater(1, 1);
  ASSERT_TRUE(inflater.Initialize(15));
  std::string actual;

  ASSERT_TRUE(inflater.AddBytes(
      base::byte_span_from_cstring("\xf2\x48\xcd\xc9\xc9\x07\x00")));
  ASSERT_TRUE(inflater.Finish());
  for (size_t i = 0; i < 5; ++i) {
    ASSERT_EQ(1u, inflater.CurrentOutputSize());
    scoped_refptr<IOBufferWithSize> buffer = inflater.GetOutput(1);
    ASSERT_TRUE(buffer.get());
    ASSERT_EQ(1, buffer->size());
    actual += ToString(buffer.get());
  }
  EXPECT_EQ("Hello", actual);
  EXPECT_EQ(0u, inflater.CurrentOutputSize());
}

TEST_P(WebSocketInflaterTest, InflateHelloSmallCapacityGetTotalOutput) {
  WebSocketInflater inflater(1, 1);
  ASSERT_TRUE(inflater.Initialize(15));
  scoped_refptr<IOBufferWithSize> actual;

  ASSERT_TRUE(inflater.AddBytes(
      base::byte_span_from_cstring("\xf2\x48\xcd\xc9\xc9\x07\x00")));
  ASSERT_TRUE(inflater.Finish());
  ASSERT_EQ(1u, inflater.CurrentOutputSize());
  actual = inflater.GetOutput(1024);
  EXPECT_EQ("Hello", ToString(actual.get()));
  EXPECT_EQ(0u, inflater.CurrentOutputSize());
}

TEST_P(WebSocketInflaterTest, InflateInvalidData) {
  WebSocketInflater inflater;
  ASSERT_TRUE(inflater.Initialize(15));
  EXPECT_FALSE(inflater.AddBytes(
      base::byte_span_from_cstring("\xf2\x48\xcd\xc9INVALID DATA")));
}

TEST_P(WebSocketInflaterTest, ChokedInvalidData) {
  WebSocketInflater inflater(1, 1);
  ASSERT_TRUE(inflater.Initialize(15));

  EXPECT_TRUE(inflater.AddBytes(
      base::byte_span_from_cstring("\xf2\x48\xcd\xc9INVALID DATA")));
  EXPECT_TRUE(inflater.Finish());
  EXPECT_EQ(1u, inflater.CurrentOutputSize());
  EXPECT_FALSE(inflater.GetOutput(1024).get());
}

TEST_P(WebSocketInflaterTest, MultipleAddBytesCalls) {
  WebSocketInflater inflater;
  ASSERT_TRUE(inflater.Initialize(15));
  std::string input("\xf2\x48\xcd\xc9\xc9\x07\x00", 7);
  scoped_refptr<IOBufferWithSize> actual;

  for (char& c : input) {
    ASSERT_TRUE(inflater.AddBytes(base::byte_span_from_ref(c)));
  }
  ASSERT_TRUE(inflater.Finish());
  actual = inflater.GetOutput(5);
  ASSERT_TRUE(actual.get());
  EXPECT_EQ("Hello", ToString(actual.get()));
}

TEST_P(WebSocketInflaterTest, Reset) {
  WebSocketInflater inflater;
  ASSERT_TRUE(inflater.Initialize(15));
  scoped_refptr<IOBufferWithSize> actual1, actual2;

  ASSERT_TRUE(inflater.AddBytes(
      base::byte_span_from_cstring("\xf2\x48\xcd\xc9\xc9\x07\x00")));
  ASSERT_TRUE(inflater.Finish());
  actual1 = inflater.GetOutput(inflater.CurrentOutputSize());
  ASSERT_TRUE(actual1.get());
  EXPECT_EQ("Hello", ToString(actual1.get()));
  EXPECT_EQ(0u, inflater.CurrentOutputSize());

  // Reset the stream with a block [BFINAL = 1, BTYPE = 00, LEN = 0]
  ASSERT_TRUE(inflater.AddBytes(base::byte_span_from_cstring("\x01")));
  ASSERT_TRUE(inflater.Finish());
  ASSERT_EQ(0u, inflater.CurrentOutputSize());

  ASSERT_TRUE(inflater.AddBytes(
      base::byte_span_from_cstring("\xf2\x48\xcd\xc9\xc9\x07\x00")));
  ASSERT_TRUE(inflater.Finish());
  actual2 = inflater.GetOutput(inflater.CurrentOutputSize());
  ASSERT_TRUE(actual2.get());
  EXPECT_EQ("Hello", ToString(actual2.get()));
  EXPECT_EQ(0u, inflater.CurrentOutputSize());
}

TEST_P(WebSocketInflaterTest, ResetAndLostContext) {
  WebSocketInflater inflater;
  scoped_refptr<IOBufferWithSize> actual1, actual2;
  ASSERT_TRUE(inflater.Initialize(15));

  ASSERT_TRUE(inflater.AddBytes(
      base::byte_span_from_cstring("\xf2\x48\xcd\xc9\xc9\x07\x00")));
  ASSERT_TRUE(inflater.Finish());
  actual1 = inflater.GetOutput(inflater.CurrentOutputSize());
  ASSERT_TRUE(actual1.get());
  EXPECT_EQ("Hello", ToString(actual1.get()));
  EXPECT_EQ(0u, inflater.CurrentOutputSize());

  // Reset the stream with a block [BFINAL = 1, BTYPE = 00, LEN = 0]
  ASSERT_TRUE(inflater.AddBytes(base::byte_span_from_cstring("\x01")));
  ASSERT_TRUE(inflater.Finish());
  ASSERT_EQ(0u, inflater.CurrentOutputSize());

  // The context is already reset.
  ASSERT_FALSE(
      inflater.AddBytes(base::byte_span_from_cstring("\xf2\x00\x11\x00\x00")));
}

TEST_P(WebSocketInflaterTest, CallAddBytesAndFinishWithoutGetOutput) {
  WebSocketInflater inflater;
  scoped_refptr<IOBufferWithSize> actual1, actual2;
  ASSERT_TRUE(inflater.Initialize(15));

  ASSERT_TRUE(inflater.AddBytes(
      base::byte_span_from_cstring("\xf2\x48\xcd\xc9\xc9\x07\x00")));
  ASSERT_TRUE(inflater.Finish());
  EXPECT_EQ(5u, inflater.CurrentOutputSize());

  // This is a test for memory leak detectors.
}

TEST_P(WebSocketInflaterTest, CallAddBytesAndFinishWithoutGetOutputChoked) {
  WebSocketInflater inflater(1, 1);
  scoped_refptr<IOBufferWithSize> actual1, actual2;
  ASSERT_TRUE(inflater.Initialize(15));

  ASSERT_TRUE(inflater.AddBytes(
      base::byte_span_from_cstring("\xf2\x48\xcd\xc9\xc9\x07\x00")));
  ASSERT_TRUE(inflater.Finish());
  EXPECT_EQ(1u, inflater.CurrentOutputSize());

  // This is a test for memory leak detectors.
}

TEST_P(WebSocketInflaterTest, LargeRandomDeflateInflate) {
  const size_t size = 64 * 1024;
  LinearCongruentialGenerator generator(133);
  std::vector<uint8_t> input;
  std::vector<uint8_t> output;
  scoped_refptr<IOBufferWithSize> compressed;

  WebSocketDeflater deflater(WebSocketDeflater::TAKE_OVER_CONTEXT);
  ASSERT_TRUE(deflater.Initialize(8));
  WebSocketInflater inflater(256, 256);
  ASSERT_TRUE(inflater.Initialize(8));

  for (size_t i = 0; i < size; ++i) {
    input.push_back(static_cast<uint8_t>(generator.Generate()));
  }

  ASSERT_TRUE(deflater.AddBytes(input));
  ASSERT_TRUE(deflater.Finish());

  compressed = deflater.GetOutput(deflater.CurrentOutputSize());

  ASSERT_TRUE(compressed.get());
  ASSERT_EQ(0u, deflater.CurrentOutputSize());

  ASSERT_TRUE(inflater.AddBytes(compressed->span()));
  ASSERT_TRUE(inflater.Finish());

  while (inflater.CurrentOutputSize() > 0) {
    scoped_refptr<IOBufferWithSize> uncompressed =
        inflater.GetOutput(inflater.CurrentOutputSize());
    ASSERT_TRUE(uncompressed.get());
    base::Extend(output, uncompressed->span());
  }

  EXPECT_EQ(output, input);
}

// After a block with BFINAL set to 1, the inflater keeps the size of its
// window.
TEST_P(WebSocketInflaterTest, ResetKeepsWindowSize) {
  LinearCongruentialGenerator generator(133);
  std::vector<uint8_t> message(300);
  for (uint8_t& byte : message) {
    byte = static_cast<uint8_t>(generator.Generate());
  }

  // The second message is a back-reference to the first one, 300 bytes back.
  WebSocketDeflater deflater(WebSocketDeflater::TAKE_OVER_CONTEXT);
  ASSERT_TRUE(deflater.Initialize(15));
  ASSERT_TRUE(deflater.AddBytes(message));
  ASSERT_TRUE(deflater.Finish());
  scoped_refptr<IOBufferWithSize> compressed1 =
      deflater.GetOutput(deflater.CurrentOutputSize());
  ASSERT_TRUE(deflater.AddBytes(message));
  ASSERT_TRUE(deflater.Finish());
  scoped_refptr<IOBufferWithSize> compressed2 =
      deflater.GetOutput(deflater.CurrentOutputSize());

  WebSocketInflater inflater;
  ASSERT_TRUE(inflater.Initialize(8));
  // Reset the stream with a block [BFINAL = 1, BTYPE = 00, LEN = 0]
  ASSERT_TRUE(inflater.AddBytes(base::byte_span_from_cstring("\x01")));
  ASSERT_TRUE(inflater.Finish());
  ASSERT_EQ(0u, inflater.CurrentOutputSize());

  ASSERT_TRUE(inflater.AddBytes(compressed1->span()));
  ASSERT_TRUE(inflater.Finish());
  scoped_refptr<IOBufferWithSize> actual =
      inflater.GetOutput(inflater.CurrentOutputSize());
  ASSERT_TRUE(actual.get());
  EXPECT_EQ(message, base::ToVector(actual->span()));

  // The window keeps only the last 256 bytes.
  EXPECT_FALSE(inflater.AddBytes(compressed2->span()));
}

// Returns `size` bytes that are random, except for copies of earlier bytes,
// from up to twice as far back as the window of `window_bits`.
std::vector<uint8_t> GenerateCompressibleData(size_t size, int window_bits) {
  LinearCongruentialGenerator generator(133);
  std::vector<uint8_t> data;
  while (data.size() < size) {
    if (data.size() < 16 || generator.Generate() % 2) {
      data.push_back(static_cast<uint8_t>(generator.Generate()));
      continue;
    }
    // Cover the short and the long distances alike.
    const size_t max_distance = std::min(
        data.size(), size_t{2} << (generator.Generate() % (window_bits + 1)));
    const size_t distance = 1 + generator.Generate() % max_distance;
    const size_t length = 3 + generator.Generate() % 256;
    for (size_t i = 0; i < length; ++i) {
      const uint8_t byte = data[data.size() - distance];
      data.push_back(byte);
    }
  }
  data.resize(size);
  return data;
}

// Compresses with //third_party/zlib or the `zlib-rs` crate
// (`features::kRustZlibInWebSockets`), and decompresses with either, with each
// window size and context takeover mode.
class WebSocketZlibInteropTest
    : public testing::TestWithParam<
          std::tuple<int, bool, bool, WebSocketDeflater::ContextTakeOverMode>> {
};

std::string InteropTestName(
    const testing::TestParamInfo<WebSocketZlibInteropTest::ParamType>& info) {
  const auto [window_bits, rust_deflater, rust_inflater, mode] = info.param;
  return base::StrCat({rust_deflater ? "RustZlib" : "CZlib", "To",
                       rust_inflater ? "RustZlib" : "CZlib", "_WindowBits",
                       base::NumberToString(window_bits),
                       mode == WebSocketDeflater::TAKE_OVER_CONTEXT
                           ? "_TakeOverContext"
                           : "_DoNotTakeOverContext"});
}

INSTANTIATE_TEST_SUITE_P(
    All,
    WebSocketZlibInteropTest,
    testing::Combine(
        testing::Range(8, 16),
        testing::Bool(),
        testing::Bool(),
        testing::Values(WebSocketDeflater::TAKE_OVER_CONTEXT,
                        WebSocketDeflater::DO_NOT_TAKE_OVER_CONTEXT)),
    InteropTestName);

TEST_P(WebSocketZlibInteropTest, DeflateInflateMessages) {
  const auto [window_bits, rust_deflater, rust_inflater, mode] = GetParam();
  WebSocketDeflater deflater(mode);
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatureState(features::kRustZlibInWebSockets,
                                      rust_deflater);
    ASSERT_TRUE(deflater.Initialize(window_bits));
  }
  // With `window_bits` = 8, the inflater has a window of 256 bytes, but the
  // deflater one of 512 bytes (see `WebSocketDeflater::Initialize()`).
  WebSocketInflater inflater(256, 256);
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatureState(features::kRustZlibInWebSockets,
                                      rust_inflater);
    ASSERT_TRUE(inflater.Initialize(window_bits));
  }

  const std::vector<uint8_t> data =
      GenerateCompressibleData(64 * 1024, window_bits);
  LinearCongruentialGenerator generator(7);
  base::span<const uint8_t> remaining(data);
  while (!remaining.empty()) {
    const size_t message_size =
        std::min<size_t>(remaining.size(), 1 + generator.Generate() % 8192);
    const base::span<const uint8_t> message =
        remaining.take_first(message_size);
    ASSERT_TRUE(deflater.AddBytes(message));
    ASSERT_TRUE(deflater.Finish());
    scoped_refptr<IOBufferWithSize> compressed =
        deflater.GetOutput(deflater.CurrentOutputSize());
    ASSERT_TRUE(inflater.AddBytes(compressed->span()));
    ASSERT_TRUE(inflater.Finish());
    std::vector<uint8_t> output;
    while (inflater.CurrentOutputSize() > 0) {
      scoped_refptr<IOBufferWithSize> uncompressed =
          inflater.GetOutput(inflater.CurrentOutputSize());
      ASSERT_TRUE(uncompressed.get());
      base::Extend(output, uncompressed->span());
    }
    ASSERT_EQ(base::ToVector(message), output);
  }
}

}  // unnamed namespace

}  // namespace net
