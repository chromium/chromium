// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "device/fido/large_blob_compression.h"

#include <stdint.h>

#include <optional>
#include <vector>

#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "device/fido/large_blob.h"
#include "services/data_decoder/public/cpp/data_decoder.h"
#include "services/data_decoder/public/cpp/test_support/in_process_data_decoder.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace device {
namespace {

class LargeBlobCompressionTest : public testing::Test {
 protected:
  base::test::SingleThreadTaskEnvironment task_environment_;
  data_decoder::test::InProcessDataDecoder in_process_data_decoder_;
};

TEST_F(LargeBlobCompressionTest, SyncDeflateAndInflateRoundTrip) {
  base::HistogramTester histograms;
  const std::vector<uint8_t> input = {'h', 'e', 'l', 'l', 'o', ' ',
                                      'w', 'o', 'r', 'l', 'd'};

  std::optional<std::vector<uint8_t>> compressed = DeflateLargeBlobSync(input);
  ASSERT_TRUE(compressed.has_value());
  EXPECT_FALSE(compressed->empty());

  std::optional<std::vector<uint8_t>> uncompressed =
      InflateLargeBlobSync(LargeBlob(*compressed, input.size()));
  ASSERT_TRUE(uncompressed.has_value());
  EXPECT_EQ(*uncompressed, input);

  histograms.ExpectUniqueSample("WebAuthentication.LargeBlob.Deflate.Success",
                                true, 1);
  histograms.ExpectTotalCount("WebAuthentication.LargeBlob.Deflate.Time", 1);
  histograms.ExpectUniqueSample("WebAuthentication.LargeBlob.Deflate.InputSize",
                                input.size(), 1);
  histograms.ExpectUniqueSample("WebAuthentication.LargeBlob.Inflate.Success",
                                true, 1);
  histograms.ExpectTotalCount("WebAuthentication.LargeBlob.Inflate.Time", 1);
  histograms.ExpectUniqueSample(
      "WebAuthentication.LargeBlob.Inflate.OutputSize", input.size(), 1);
}

// Regression test for crbug.com/590092503.
TEST_F(LargeBlobCompressionTest, SyncEmptyBlobRoundTrip) {
  base::HistogramTester histograms;

  std::optional<std::vector<uint8_t>> compressed = DeflateLargeBlobSync({});
  ASSERT_TRUE(compressed.has_value());

  std::optional<std::vector<uint8_t>> uncompressed =
      InflateLargeBlobSync(LargeBlob(*compressed, /*original_size=*/0));
  ASSERT_TRUE(uncompressed.has_value());
  EXPECT_TRUE(uncompressed->empty());

  histograms.ExpectUniqueSample("WebAuthentication.LargeBlob.Deflate.InputSize",
                                0, 1);
  histograms.ExpectUniqueSample("WebAuthentication.LargeBlob.Inflate.Success",
                                true, 1);
  histograms.ExpectUniqueSample(
      "WebAuthentication.LargeBlob.Inflate.OutputSize", 0, 1);
}

TEST_F(LargeBlobCompressionTest, SyncInflateInvalidData) {
  base::HistogramTester histograms;
  const LargeBlob invalid(/*compressed_data=*/{0xff, 0xff, 0xff, 0xff},
                          /*original_size=*/16);

  EXPECT_FALSE(InflateLargeBlobSync(invalid).has_value());
  histograms.ExpectUniqueSample("WebAuthentication.LargeBlob.Inflate.Success",
                                false, 1);
  histograms.ExpectTotalCount("WebAuthentication.LargeBlob.Inflate.Time", 1);
  histograms.ExpectTotalCount("WebAuthentication.LargeBlob.Inflate.OutputSize",
                              0);
}

TEST_F(LargeBlobCompressionTest, DataDecoderDeflateAndInflateRoundTrip) {
  base::HistogramTester histograms;
  data_decoder::DataDecoder data_decoder;
  const std::vector<uint8_t> input = {'d', 'a', 't', 'a', '_', 'd',
                                      'e', 'c', 'o', 'd', 'e', 'r'};

  base::test::TestFuture<std::optional<std::vector<uint8_t>>> deflate_future;
  DeflateLargeBlobWithDataDecoder(input, data_decoder,
                                  deflate_future.GetCallback());
  std::optional<std::vector<uint8_t>> compressed = deflate_future.Take();
  ASSERT_TRUE(compressed.has_value());

  base::test::TestFuture<std::optional<std::vector<uint8_t>>> inflate_future;
  InflateLargeBlobWithDataDecoder(LargeBlob(*compressed, input.size()),
                                  data_decoder, inflate_future.GetCallback());
  std::optional<std::vector<uint8_t>> uncompressed = inflate_future.Take();
  ASSERT_TRUE(uncompressed.has_value());
  EXPECT_EQ(*uncompressed, input);

  histograms.ExpectUniqueSample("WebAuthentication.LargeBlob.Deflate.Success",
                                true, 1);
  histograms.ExpectTotalCount("WebAuthentication.LargeBlob.Deflate.Time", 1);
  histograms.ExpectUniqueSample("WebAuthentication.LargeBlob.Deflate.InputSize",
                                input.size(), 1);
  histograms.ExpectUniqueSample("WebAuthentication.LargeBlob.Inflate.Success",
                                true, 1);
  histograms.ExpectTotalCount("WebAuthentication.LargeBlob.Inflate.Time", 1);
  histograms.ExpectUniqueSample(
      "WebAuthentication.LargeBlob.Inflate.OutputSize", input.size(), 1);
}

TEST_F(LargeBlobCompressionTest, DataDecoderInflateInvalidData) {
  base::HistogramTester histograms;
  data_decoder::DataDecoder data_decoder;
  const LargeBlob invalid(/*compressed_data=*/{0xff, 0xff, 0xff, 0xff},
                          /*original_size=*/16);

  base::test::TestFuture<std::optional<std::vector<uint8_t>>> inflate_future;
  InflateLargeBlobWithDataDecoder(invalid, data_decoder,
                                  inflate_future.GetCallback());
  EXPECT_FALSE(inflate_future.Take().has_value());

  histograms.ExpectUniqueSample("WebAuthentication.LargeBlob.Inflate.Success",
                                false, 1);
  histograms.ExpectTotalCount("WebAuthentication.LargeBlob.Inflate.Time", 1);
  histograms.ExpectTotalCount("WebAuthentication.LargeBlob.Inflate.OutputSize",
                              0);
}

TEST_F(LargeBlobCompressionTest, CrossImplementationInterop) {
  data_decoder::DataDecoder data_decoder;
  const std::vector<uint8_t> input = {
      'i', 'n', 't', 'e', 'r', 'o', 'p', ' ', 'p', 'a', 'y', 'l', 'o', 'a', 'd',
      ' ', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '1', '2', '3',
  };

  // Deflate with DataDecoder (zlib), inflate with Rust.
  {
    base::test::TestFuture<std::optional<std::vector<uint8_t>>> deflate_future;
    DeflateLargeBlobWithDataDecoder(input, data_decoder,
                                    deflate_future.GetCallback());
    std::optional<std::vector<uint8_t>> compressed = deflate_future.Take();
    ASSERT_TRUE(compressed.has_value());

    std::optional<std::vector<uint8_t>> uncompressed =
        InflateLargeBlobSync(LargeBlob(*compressed, input.size()));
    ASSERT_TRUE(uncompressed.has_value());
    EXPECT_EQ(*uncompressed, input);
  }

  // Deflate with Rust, inflate with DataDecoder (zlib).
  {
    std::optional<std::vector<uint8_t>> compressed =
        DeflateLargeBlobSync(input);
    ASSERT_TRUE(compressed.has_value());

    base::test::TestFuture<std::optional<std::vector<uint8_t>>> inflate_future;
    InflateLargeBlobWithDataDecoder(LargeBlob(*compressed, input.size()),
                                    data_decoder, inflate_future.GetCallback());
    std::optional<std::vector<uint8_t>> uncompressed = inflate_future.Take();
    ASSERT_TRUE(uncompressed.has_value());
    EXPECT_EQ(*uncompressed, input);
  }
}

}  // namespace
}  // namespace device
