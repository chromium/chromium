// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/image-decoders/jpeg/jpeg_image_decoder.h"

#include <algorithm>
#include <array>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>

#include "base/containers/heap_array.h"
#include "base/containers/span.h"
#include "base/memory/scoped_refptr.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "build/buildflag.h"
#include "build/chromecast_buildflags.h"
#include "skia/rusty_jpeg_feature.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/web_data.h"
#include "third_party/blink/renderer/platform/graphics/bitmap_image_metrics.h"
#include "third_party/blink/renderer/platform/image-decoders/image_animation.h"
#include "third_party/blink/renderer/platform/image-decoders/image_decoder.h"
#include "third_party/blink/renderer/platform/image-decoders/image_decoder_test_helpers.h"
#include "third_party/blink/renderer/platform/image-decoders/jpeg/jpeg_decoder_factory.h"
#include "third_party/blink/renderer/platform/image-decoders/jpeg/jpeg_rust_image_decoder.h"
#include "third_party/blink/renderer/platform/image-decoders/segment_reader.h"
#include "third_party/blink/renderer/platform/wtf/shared_buffer.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/skia/experimental/rust_jpeg/decoder/SkJpegRustDecoder.h"
#include "third_party/skia/include/core/SkData.h"
#include "third_party/skia/include/private/SkJpegMetadataDecoder.h"

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
#include "ui/base/test/skia_gold_matching_algorithm.h"  // nogncheck
#include "ui/base/test/skia_gold_pixel_diff.h"          // nogncheck
#endif

namespace blink {

static const size_t kLargeEnoughSize = 1000 * 1000;

namespace {

class SnapshotCountingReader final : public SegmentReader {
 public:
  explicit SnapshotCountingReader(
      scoped_refptr<SegmentReader> reader,
      size_t max_segment_size = std::numeric_limits<size_t>::max())
      : reader_(std::move(reader)), max_segment_size_(max_segment_size) {}

  size_t size() const override { return reader_->size(); }
  base::span<const uint8_t> GetSomeData(size_t position) const override {
    ++read_count_;
    const auto data = reader_->GetSomeData(position);
    return data.first(std::min(data.size(), max_segment_size_));
  }
  sk_sp<const SkData> GetAsSkData() const override {
    ++snapshot_count_;
    return reader_->GetAsSkData();
  }
  unsigned snapshot_count() const { return snapshot_count_; }
  unsigned read_count() const { return read_count_; }

 private:
  ~SnapshotCountingReader() override = default;
  const scoped_refptr<SegmentReader> reader_;
  const size_t max_segment_size_;
  mutable unsigned snapshot_count_ = 0;
  mutable unsigned read_count_ = 0;
};

struct LosslessTestCase {
  const char* path;
  wtf_size_t components;
};

constexpr std::array<LosslessTestCase, 6> kLosslessTestCases = {{
    {"/images/jpeg-suite/lossless_huffman/32x32x8_grayscale.jpg", 1},
    {"/images/jpeg-suite/lossless_huffman/32x32x8_grayscale_predictor1.jpg", 1},
    {"/images/jpeg-suite/lossless_huffman/32x32x8_grayscale_predictor7.jpg", 1},
    {"/images/jpeg-suite/lossless_huffman/32x32x8_ycbcr_interleaved.jpg", 3},
    {"/images/jpeg-suite/lossless_arithmetic/32x32x8_grayscale.jpg", 1},
    {"/images/jpeg-suite/lossless_arithmetic/32x32x8_ycbcr_interleaved.jpg", 3},
}};

constexpr std::array<const char*, 5> kHuffmanRecoveryFiles = {
    "huffman-invalid-dc.jpg", "huffman-invalid-ac.jpg",
    "huffman-premature-eoi-444.jpg", "huffman-empty-restart.jpg",
    "huffman-short-restart.jpg"};

std::unique_ptr<JPEGImageDecoder> CreateJPEGDecoder(
    wtf_size_t max_decoded_bytes,
    const gfx::Size& desired_size = gfx::Size()) {
  return std::make_unique<JPEGImageDecoder>(
      ImageDecoder::kAlphaNotPremultiplied, ColorBehavior::kTransformToSRGB,
      cc::AuxImage::kDefault, max_decoded_bytes, desired_size);
}

std::unique_ptr<ImageDecoder> CreateJPEGDecoder() {
  return CreateJPEGDecoder(ImageDecoder::kNoDecodedImageByteLimit);
}

std::unique_ptr<ImageDecoder> CreateCppJPEGDecoder() {
  return std::make_unique<JPEGImageDecoder>(
      ImageDecoder::kAlphaNotPremultiplied, ColorBehavior::kTransformToSRGB,
      cc::AuxImage::kDefault, ImageDecoder::kNoDecodedImageByteLimit);
}

std::unique_ptr<ImageDecoder> CreateRustJPEGDecoder() {
  return std::make_unique<JpegRustImageDecoder>(
      ImageDecoder::kAlphaNotPremultiplied, ColorBehavior::kTransformToSRGB,
      cc::AuxImage::kDefault, ImageDecoder::kNoDecodedImageByteLimit);
}

std::unique_ptr<ImageDecoder> CreateScaledRustJPEGDecoder() {
  return std::make_unique<JpegRustImageDecoder>(
      ImageDecoder::kAlphaNotPremultiplied, ColorBehavior::kTransformToSRGB,
      cc::AuxImage::kDefault, ImageDecoder::kNoDecodedImageByteLimit,
      gfx::Size(4, 4));
}

std::unique_ptr<ImageDecoder> CreateMemoryBoundRustJPEGDecoder() {
  return std::make_unique<JpegRustImageDecoder>(
      ImageDecoder::kAlphaNotPremultiplied, ColorBehavior::kTransformToSRGB,
      cc::AuxImage::kDefault, 16 * 16 * 4);
}

std::unique_ptr<ImageDecoder> CreateFactoryJPEGDecoder() {
  return CreateJpegImageDecoder(
      ImageDecoder::kAlphaNotPremultiplied, ColorBehavior::kTransformToSRGB,
      cc::AuxImage::kDefault, ImageDecoder::kNoDecodedImageByteLimit);
}

enum class JPEGExpectedDifference {
  kNone,
  kSizeAvailability,
  kLibjpegTurboDecodeFailure,
  kRustDecodeSuccess,
};

struct JPEGComparisonTestCase {
  const char* path;
  JPEGExpectedDifference expected_difference;
  int max_channel_delta;
  double average_channel_delta;
  const char* description;
};

std::string JPEGComparisonTestName(
    const testing::TestParamInfo<JPEGComparisonTestCase>& info) {
  std::string name = info.param.path;
  constexpr char kImagePrefix[] = "/images/";
  if (base::StartsWith(name, kImagePrefix)) {
    name.erase(0, std::size(kImagePrefix) - 1);
  }
  if (base::EndsWith(name, ".jpg")) {
    name.erase(name.size() - 4);
  }
  // Parameterized test names may only contain alphanumeric characters or '_'.
  std::ranges::replace_if(
      name, std::not_fn([](char c) { return IsAsciiAlphanumeric(c); }), '_');
  return name;
}

JPEGComparisonTestCase NoDifference(const char* path) {
  return JPEGComparisonTestCase{path, JPEGExpectedDifference::kNone, 2, 1.0,
                                nullptr};
}

JPEGComparisonTestCase SmallPixelDifference(const char* path,
                                            int max_channel_delta,
                                            const char* description) {
  return JPEGComparisonTestCase{path, JPEGExpectedDifference::kNone,
                                max_channel_delta, 1.0, description};
}

JPEGComparisonTestCase SizeAvailabilityDifference(const char* path,
                                                  const char* description) {
  return JPEGComparisonTestCase{path, JPEGExpectedDifference::kSizeAvailability,
                                0, 0, description};
}

JPEGComparisonTestCase LibjpegTurboDecodeFailure(const char* path,
                                                 const char* description) {
  return JPEGComparisonTestCase{
      path, JPEGExpectedDifference::kLibjpegTurboDecodeFailure, 0, 0,
      description};
}

JPEGComparisonTestCase ArithmeticDecodeDifference(const char* path) {
  return LibjpegTurboDecodeFailure(
      path,
      "The libjpeg-turbo build omits arithmetic decoding while zune-jpeg "
      "decodes this image.");
}

JPEGComparisonTestCase LosslessDecodeSuccess(const char* path) {
  return JPEGComparisonTestCase{
      path, JPEGExpectedDifference::kRustDecodeSuccess, 0, 0,
      "Native Blink rejects lossless component-to-RGB conversion and its "
      "libjpeg-turbo build omits arithmetic decoding. Rust must decode the "
      "image successfully."};
}

int ChannelDelta(uint8_t a, uint8_t b) {
  return std::abs(static_cast<int>(a) - static_cast<int>(b));
}

struct RewrittenJpeg {
  Vector<uint8_t> bytes;
  wtf_size_t sof_rewritten = 0;
  wtf_size_t sos_rewritten = 0;
  wtf_size_t jfif_stripped = 0;
};

// Rewrites a 3-component {1, 2, 3} JPEG's SOF/SOS component IDs to
// `target_ids` and strips APP0 JFIF segments so decoders exercise marker-less
// component-ID colorspace heuristics. Returns std::nullopt if the input is
// malformed, truncated, or does not use {1, 2, 3} component IDs.
std::optional<RewrittenJpeg> RewriteJpegComponentIds(
    base::span<const uint8_t> source,
    std::array<uint8_t, 3> target_ids) {
  if (source.size() < 2 || source[0] != 0xFF || source[1] != 0xD8) {
    return std::nullopt;
  }
  RewrittenJpeg result;
  result.bytes.ReserveInitialCapacity(
      base::checked_cast<wtf_size_t>(source.size()));
  result.bytes.append_range(source.first<2>());

  size_t pos = 2;
  bool reached_eoi = false;
  while (pos < source.size()) {
    if (source[pos] != 0xFF) {
      return std::nullopt;
    }
    while (pos < source.size() && source[pos] == 0xFF) {
      ++pos;
    }
    if (pos >= source.size()) {
      return std::nullopt;
    }
    const uint8_t marker = source[pos++];
    if (marker == 0x00 || marker == 0xD8) {
      return std::nullopt;
    }
    if (marker == 0xD9) {
      result.bytes.push_back(0xFF);
      result.bytes.push_back(marker);
      reached_eoi = true;
      break;
    }
    if ((marker >= 0xD0 && marker <= 0xD7) || marker == 0x01) {
      result.bytes.push_back(0xFF);
      result.bytes.push_back(marker);
      continue;
    }
    if (pos + 2 > source.size()) {
      return std::nullopt;
    }
    const size_t seg_len = (static_cast<size_t>(source[pos]) << 8) |
                           static_cast<size_t>(source[pos + 1]);
    if (seg_len < 2 || pos + seg_len > source.size()) {
      return std::nullopt;
    }
    constexpr std::array<uint8_t, 5> kJfifSignature = {'J', 'F', 'I', 'F',
                                                       '\0'};
    if (marker == 0xE0 && seg_len >= 2u + kJfifSignature.size() &&
        std::ranges::equal(source.subspan(pos + 2u, kJfifSignature.size()),
                           kJfifSignature)) {
      ++result.jfif_stripped;
      pos += seg_len;
      continue;
    }

    const wtf_size_t seg_start = result.bytes.size();
    result.bytes.push_back(0xFF);
    result.bytes.push_back(marker);
    result.bytes.append_range(source.subspan(pos, seg_len));

    if (marker == 0xC0 || marker == 0xC1 || marker == 0xC2) {
      if (seg_len != 17u || result.bytes[seg_start + 9] != 3) {
        return std::nullopt;
      }
      for (wtf_size_t c = 0; c < 3; ++c) {
        if (result.bytes[seg_start + 10 + c * 3] != c + 1) {
          return std::nullopt;
        }
        result.bytes[seg_start + 10 + c * 3] = target_ids[c];
      }
      ++result.sof_rewritten;
    } else if (marker == 0xDA) {
      if (seg_len < 8u) {
        return std::nullopt;
      }
      const uint8_t ns = result.bytes[seg_start + 4];
      if (ns == 0 || seg_len != 6u + static_cast<size_t>(ns) * 2u) {
        return std::nullopt;
      }
      for (uint8_t c = 0; c < ns; ++c) {
        const uint8_t old_id = result.bytes[seg_start + 5 + c * 2];
        if (old_id < 1 || old_id > 3) {
          return std::nullopt;
        }
        result.bytes[seg_start + 5 + c * 2] = target_ids[old_id - 1];
      }
      ++result.sos_rewritten;
    }

    pos += seg_len;
    if (marker == 0xDA) {
      while (pos < source.size()) {
        if (source[pos] == 0xFF) {
          if (pos + 1 >= source.size()) {
            return std::nullopt;
          }
          const uint8_t next = source[pos + 1];
          if (next == 0x00 || (next >= 0xD0 && next <= 0xD7)) {
            result.bytes.push_back(source[pos]);
            result.bytes.push_back(next);
            pos += 2;
            continue;
          }
          if (next == 0xFF) {
            result.bytes.push_back(source[pos++]);
            continue;
          }
          break;
        }
        result.bytes.push_back(source[pos++]);
      }
    }
  }
  if (!reached_eoi) {
    return std::nullopt;
  }
  return result;
}

void ExpectRustYuvMatchesLegacy(SharedBuffer& data) {
  std::array<Vector<uint8_t>, cc::kNumYUVPlanes> legacy_storage;
  std::array<Vector<uint8_t>, cc::kNumYUVPlanes> rust_storage;
  auto legacy = CreateCppJPEGDecoder();
  auto rust = CreateRustJPEGDecoder();
  legacy->SetData(&data, true);
  rust->SetData(&data, true);
  ASSERT_TRUE(legacy->IsSizeAvailable());
  ASSERT_TRUE(rust->IsSizeAvailable());
  ASSERT_TRUE(legacy->CanDecodeToYUV());
  ASSERT_TRUE(rust->CanDecodeToYUV());
  EXPECT_EQ(rust->GetYUVSubsampling(), legacy->GetYUVSubsampling());
  EXPECT_EQ(rust->GetYUVColorSpace(), legacy->GetYUVColorSpace());
  EXPECT_EQ(rust->GetYUVBitDepth(), legacy->GetYUVBitDepth());

  ImagePlanes::PlaneBuffers legacy_planes;
  ImagePlanes::PlaneBuffers rust_planes;
  std::array<gfx::Size, cc::kNumYUVPlanes> sizes;
  std::array<wtf_size_t, cc::kNumYUVPlanes> strides;
  for (int plane = 0; plane < cc::kNumYUVPlanes; ++plane) {
    const auto index = static_cast<cc::YUVIndex>(plane);
    sizes[plane] = rust->DecodedYUVSize(index);
    ASSERT_EQ(sizes[plane], legacy->DecodedYUVSize(index));
    ASSERT_GT(sizes[plane].width(), 0);
    ASSERT_GT(sizes[plane].height(), 0);
    strides[plane] = rust->DecodedYUVWidthBytes(index);
    ASSERT_EQ(strides[plane], legacy->DecodedYUVWidthBytes(index));
    ASSERT_GE(strides[plane], static_cast<wtf_size_t>(sizes[plane].width()));
    legacy_storage[plane] =
        Vector<uint8_t>(strides[plane] * sizes[plane].height(), 0xAA);
    rust_storage[plane] =
        Vector<uint8_t>(strides[plane] * sizes[plane].height(), 0x55);
    legacy_planes[plane] = {legacy_storage[plane].data(), strides[plane]};
    rust_planes[plane] = {rust_storage[plane].data(), strides[plane]};
  }
  legacy->SetImagePlanes(
      std::make_unique<ImagePlanes>(legacy_planes, kR8_unorm_SkColorType));
  rust->SetImagePlanes(
      std::make_unique<ImagePlanes>(rust_planes, kR8_unorm_SkColorType));
  legacy->DecodeToYUV();
  rust->DecodeToYUV();
  ASSERT_FALSE(legacy->Failed());
  ASSERT_FALSE(rust->Failed());
  ASSERT_TRUE(legacy->HasDisplayableYUVData());
  ASSERT_TRUE(rust->HasDisplayableYUVData());
  legacy->SetImagePlanes(nullptr);
  rust->SetImagePlanes(nullptr);

  for (int plane = 0; plane < cc::kNumYUVPlanes; ++plane) {
    for (int y = 0; y < sizes[plane].height(); ++y) {
      for (int x = 0; x < sizes[plane].width(); ++x) {
        const wtf_size_t offset = y * strides[plane] + x;
        ASSERT_LE(ChannelDelta(rust_storage[plane][offset],
                               legacy_storage[plane][offset]),
                  2)
            << "plane " << plane << " at (" << x << ", " << y << ")";
      }
    }
  }
}

void Downsample(size_t max_decoded_bytes,
                const char* image_file_path,
                const gfx::Size& expected_size) {
  scoped_refptr<SharedBuffer> data = ReadFileToSharedBuffer(image_file_path);
  ASSERT_TRUE(data);

  std::unique_ptr<ImageDecoder> decoder = CreateJPEGDecoder(max_decoded_bytes);
  decoder->SetData(data.get(), true);

  ImageFrame* frame = decoder->DecodeFrameBufferAtIndex(0);
  ASSERT_TRUE(frame);
  EXPECT_EQ(expected_size.width(), frame->Bitmap().width());
  EXPECT_EQ(expected_size.height(), frame->Bitmap().height());
  EXPECT_EQ(expected_size, decoder->DecodedSize());
}

void ReadYUV(ImageDecoder* decoder,
             const char* image_file_path,
             const gfx::Size& expected_y_size,
             const gfx::Size& expected_uv_size,
             const bool expect_decoding_failure = false) {
  scoped_refptr<SharedBuffer> data = ReadFileToSharedBuffer(image_file_path);
  ASSERT_TRUE(data);

  decoder->SetData(data.get(), true);

  ASSERT_TRUE(decoder->IsSizeAvailable());
  ASSERT_TRUE(decoder->CanDecodeToYUV());

  gfx::Size size = decoder->DecodedSize();

  gfx::Size y_size = decoder->DecodedYUVSize(cc::YUVIndex::kY);
  gfx::Size u_size = decoder->DecodedYUVSize(cc::YUVIndex::kU);
  gfx::Size v_size = decoder->DecodedYUVSize(cc::YUVIndex::kV);

  EXPECT_EQ(size, y_size);
  EXPECT_EQ(u_size, v_size);

  EXPECT_EQ(expected_y_size, y_size);
  EXPECT_EQ(expected_uv_size, u_size);

  wtf_size_t row_bytes[3];
  row_bytes[0] = decoder->DecodedYUVWidthBytes(cc::YUVIndex::kY);
  row_bytes[1] = decoder->DecodedYUVWidthBytes(cc::YUVIndex::kU);
  row_bytes[2] = decoder->DecodedYUVWidthBytes(cc::YUVIndex::kV);

  size_t planes_data_size = row_bytes[0] * y_size.height() +
                            row_bytes[1] * u_size.height() +
                            row_bytes[2] * v_size.height();
  auto planes_data = base::HeapArray<char>::WithSize(planes_data_size);

  const ImagePlanes::PlaneBuffers buffers = {{
      {planes_data.data(), row_bytes[0]},
      {planes_data.subspan(row_bytes[0] * y_size.height()).data(),
       row_bytes[1]},
      {planes_data.last(row_bytes[2] * v_size.height()).data(), row_bytes[2]},
  }};
  decoder->SetImagePlanes(
      std::make_unique<ImagePlanes>(buffers, kR8_unorm_SkColorType));

  decoder->DecodeToYUV();

  EXPECT_EQ(expect_decoding_failure, decoder->Failed());
  EXPECT_TRUE(decoder->HasDisplayableYUVData());
  decoder->SetImagePlanes(nullptr);
}

void ReadYUV(std::unique_ptr<ImageDecoder> decoder,
             const char* image_file_path,
             const gfx::Size& expected_y_size,
             const gfx::Size& expected_uv_size,
             const bool expect_decoding_failure = false) {
  ReadYUV(decoder.get(), image_file_path, expected_y_size, expected_uv_size,
          expect_decoding_failure);
}

void ReadYUV(size_t max_decoded_bytes,
             const char* image_file_path,
             const gfx::Size& expected_y_size,
             const gfx::Size& expected_uv_size,
             const bool expect_decoding_failure = false) {
  ReadYUV(CreateJPEGDecoder(max_decoded_bytes), image_file_path,
          expected_y_size, expected_uv_size, expect_decoding_failure);
}

void TestJpegBppHistogram(const char* image_name,
                          const char* histogram_name = nullptr,
                          base::HistogramBase::Sample32 sample = 0) {
  TestBppHistogram(CreateJPEGDecoder, "Jpeg", image_name, histogram_name,
                   sample);
}

}  // anonymous namespace

// Tests failure on a too big image.
TEST(JPEGImageDecoderTest, tooBig) {
  std::unique_ptr<ImageDecoder> decoder =
      CreateJPEGDecoder(std::numeric_limits<wtf_size_t>::max());
  EXPECT_FALSE(decoder->SetSize(100000u, 100000u));
  EXPECT_TRUE(decoder->Failed());
}

TEST(JPEGImageDecoderTest, RustFeaturePreservesDecodedMemoryBudget) {
  base::test::ScopedFeatureList features(skia::kRustyJpegFeature);
  scoped_refptr<SharedBuffer> data =
      ReadFileToSharedBuffer("/images/resources/gracehopper.jpg");
  ASSERT_TRUE(data);

  auto decoder = CreateJpegImageDecoder(ImageDecoder::kAlphaNotPremultiplied,
                                        ColorBehavior::kTransformToSRGB,
                                        cc::AuxImage::kDefault, 40 * 40 * 4);
  decoder->SetData(data.get(), true);

  ImageFrame* frame = decoder->DecodeFrameBufferAtIndex(0);
  ASSERT_TRUE(frame);
  EXPECT_EQ(gfx::Size(32, 32), decoder->DecodedSize());
  EXPECT_FALSE(decoder->Failed());
}

TEST(JPEGImageDecoderTest, RustDecodedMemoryBudgetMatchesNative) {
  base::test::ScopedFeatureList features(skia::kRustyJpegFeature);
  for (const char* path :
       {"/fast/replaced/resources/compass.jpg",
        "/images/resources/icc-v2-gbr-422-whole-mcus.jpg",
        "/images/resources/icc-v2-gbr.jpg",
        "/images/resources/ycbcr-420-progressive.jpg",
        "/images/jpeg-suite/baseline/8x8x8_grayscale_white.jpg"}) {
    SCOPED_TRACE(path);
    auto data = ReadFileToSharedBuffer(path);
    ASSERT_TRUE(data);
    auto full_size = CreateJPEGDecoder(ImageDecoder::kNoDecodedImageByteLimit);
    full_size->SetData(data.get(), true);
    ASSERT_TRUE(full_size->IsSizeAvailable());
    const wtf_size_t original_bytes =
        static_cast<wtf_size_t>(full_size->Size().Area64()) * 4;
    Vector<wtf_size_t> budgets = {
        0,
        1,
        original_bytes - 1,
        original_bytes,
        original_bytes + 1,
        static_cast<wtf_size_t>(std::numeric_limits<int>::max())};
    for (unsigned numerator = 1; numerator < 8; ++numerator) {
      const wtf_size_t boundary = static_cast<wtf_size_t>(
          static_cast<uint64_t>(original_bytes) * numerator * numerator / 64);
      budgets.push_back(boundary - 1);
      budgets.push_back(boundary);
      budgets.push_back(boundary + 1);
    }
    for (wtf_size_t budget : budgets) {
      SCOPED_TRACE(budget);
      for (const auto& desired : {gfx::Size(), gfx::Size(1, 1),
                                  gfx::Size(50, 50), gfx::Size(600, 400)}) {
        SCOPED_TRACE(desired.ToString());
        auto reference = CreateJPEGDecoder(budget, desired);
        std::unique_ptr<ImageDecoder> rust =
            std::make_unique<JpegRustImageDecoder>(
                ImageDecoder::kAlphaNotPremultiplied,
                ColorBehavior::kTransformToSRGB, cc::AuxImage::kDefault, budget,
                desired);
        auto factory =
            CreateJpegImageDecoder(ImageDecoder::kAlphaNotPremultiplied,
                                   ColorBehavior::kTransformToSRGB,
                                   cc::AuxImage::kDefault, budget, desired);
        reference->SetData(data.get(), true);
        const bool size_available = reference->IsSizeAvailable();
        for (ImageDecoder* decoder : {rust.get(), factory.get()}) {
          decoder->SetData(data.get(), true);
          ASSERT_EQ(decoder->IsSizeAvailable(), size_available);
          EXPECT_EQ(decoder->Failed(), reference->Failed());
          if (!size_available) {
            continue;
          }
          EXPECT_EQ(decoder->Size(), reference->Size());
          EXPECT_EQ(decoder->FrameSizeAtIndex(0),
                    reference->FrameSizeAtIndex(0));
          EXPECT_EQ(decoder->DecodedSize(), reference->DecodedSize());
          EXPECT_EQ(decoder->DensityCorrectedSize(),
                    reference->DensityCorrectedSize());
          EXPECT_EQ(decoder->GetSupportedDecodeSizes(),
                    reference->GetSupportedDecodeSizes());
          ImageFrame* frame = decoder->DecodeFrameBufferAtIndex(0);
          ASSERT_TRUE(frame);
          ASSERT_EQ(frame->GetStatus(), ImageFrame::kFrameComplete);
          EXPECT_EQ(frame->Bitmap().dimensions(),
                    SkISize::Make(reference->DecodedSize().width(),
                                  reference->DecodedSize().height()));
          EXPECT_FALSE(decoder->Failed());
          if (decoder->DecodedSize() != decoder->Size()) {
            EXPECT_FALSE(decoder->CanDecodeToYUV());
          }
        }
      }
    }
  }
}

TEST(JPEGImageDecoderTest, RustFactoryUsesRustWithFiniteBudget) {
  auto data = ReadFileToSharedBuffer(
      "/images/jpeg-suite/extended_arithmetic/32x32x8_ycbcr.jpg");
  ASSERT_TRUE(data);
  for (bool use_rust : {false, true}) {
    SCOPED_TRACE(use_rust);
    base::test::ScopedFeatureList features;
    features.InitWithFeatureState(skia::kRustyJpegFeature, use_rust);
    for (cc::AuxImage aux_image :
         {cc::AuxImage::kDefault, cc::AuxImage::kGainmap}) {
      SCOPED_TRACE(static_cast<int>(aux_image));
      auto decoder = CreateJpegImageDecoder(
          ImageDecoder::kAlphaNotPremultiplied, ColorBehavior::kTransformToSRGB,
          aux_image, 32 * 32 * 4);
      decoder->SetData(data.get(), true);
      ImageFrame* frame = decoder->DecodeFrameBufferAtIndex(0);
      // Bundled libjpeg-turbo rejects arithmetic JPEG; zune-jpeg decodes it.
      if (use_rust && aux_image == cc::AuxImage::kDefault) {
        ASSERT_TRUE(frame);
        EXPECT_EQ(frame->GetStatus(), ImageFrame::kFrameComplete);
        EXPECT_EQ(decoder->DecodedSize(), gfx::Size(32, 32));
        EXPECT_FALSE(decoder->Failed());
      } else {
        EXPECT_TRUE(decoder->Failed());
        EXPECT_FALSE(frame && frame->GetStatus() == ImageFrame::kFrameComplete);
      }
    }
  }
}

// Tests that the JPEG decoder can downsample image whose width and height are
// multiples of 8, to ensure we compute the correct DecodedSize and pass correct
// parameters to libjpeg to output the image with the expected size.
TEST(JPEGImageDecoderTest, downsampleImageSizeMultipleOf8) {
  const char* jpeg_file = "/images/resources/gracehopper.jpg";  // 256x256

  // 1/8 downsample.
  Downsample(40 * 40 * 4, jpeg_file, gfx::Size(32, 32));

  // 2/8 downsample.
  Downsample(70 * 70 * 4, jpeg_file, gfx::Size(64, 64));

  // 3/8 downsample.
  Downsample(100 * 100 * 4, jpeg_file, gfx::Size(96, 96));

  // 4/8 downsample.
  Downsample(130 * 130 * 4, jpeg_file, gfx::Size(128, 128));

  // 5/8 downsample.
  Downsample(170 * 170 * 4, jpeg_file, gfx::Size(160, 160));

  // 6/8 downsample.
  Downsample(200 * 200 * 4, jpeg_file, gfx::Size(192, 192));

  // 7/8 downsample.
  Downsample(230 * 230 * 4, jpeg_file, gfx::Size(224, 224));
}

// Tests that JPEG decoder can downsample image whose width and height are not
// multiple of 8. Ensures that we round using the same algorithm as libjpeg.
TEST(JPEGImageDecoderTest, downsampleImageSizeNotMultipleOf8) {
  const char* jpeg_file = "/images/resources/icc-v2-gbr.jpg";  // 275x207

  // 1/8 downsample.
  Downsample(40 * 40 * 4, jpeg_file, gfx::Size(35, 26));

  // 2/8 downsample.
  Downsample(70 * 70 * 4, jpeg_file, gfx::Size(69, 52));

  // 3/8 downsample.
  Downsample(100 * 100 * 4, jpeg_file, gfx::Size(104, 78));

  // 4/8 downsample.
  Downsample(130 * 130 * 4, jpeg_file, gfx::Size(138, 104));

  // 5/8 downsample.
  Downsample(170 * 170 * 4, jpeg_file, gfx::Size(172, 130));

  // 6/8 downsample.
  Downsample(200 * 200 * 4, jpeg_file, gfx::Size(207, 156));

  // 7/8 downsample.
  Downsample(230 * 230 * 4, jpeg_file, gfx::Size(241, 182));
}

// Tests that upsampling is not allowed.
TEST(JPEGImageDecoderTest, upsample) {
  const char* jpeg_file = "/images/resources/gracehopper.jpg";  // 256x256
  Downsample(kLargeEnoughSize, jpeg_file, gfx::Size(256, 256));
}

TEST(JPEGImageDecoderTest, yuv) {
  // This image is 256x256 with YUV 4:2:0
  const char* jpeg_file = "/images/resources/gracehopper.jpg";
  ReadYUV(kLargeEnoughSize, jpeg_file, gfx::Size(256, 256),
          gfx::Size(128, 128));

  // Each plane is in its own scan.
  const char* jpeg_file_non_interleaved =
      "/images/resources/cs-uma-ycbcr-420-non-interleaved.jpg";  // 64x64
  ReadYUV(kLargeEnoughSize, jpeg_file_non_interleaved, gfx::Size(64, 64),
          gfx::Size(32, 32));

  const char* jpeg_file_image_size_not_multiple_of8 =
      "/images/resources/cropped_mandrill.jpg";  // 439x154
  ReadYUV(kLargeEnoughSize, jpeg_file_image_size_not_multiple_of8,
          gfx::Size(439, 154), gfx::Size(220, 77));

  // Make sure we revert to RGBA decoding when we're about to downscale,
  // which can occur on memory-constrained android devices.
  scoped_refptr<SharedBuffer> data = ReadFileToSharedBuffer(jpeg_file);
  ASSERT_TRUE(data);

  std::unique_ptr<JPEGImageDecoder> decoder = CreateJPEGDecoder(230 * 230 * 4);
  decoder->SetData(data.get(), true);

  ASSERT_TRUE(decoder->IsSizeAvailable());
  ASSERT_FALSE(decoder->CanDecodeToYUV());
}

// Tests that a progressive image missing an EOI marker causes a YUV decoding
// failure but also results in displayable YUV data.
TEST(JPEGImageDecoderTest, missingEoi) {
  const char* jpeg_file = "/images/resources/missing-eoi.jpg";  // 1599x899
  ReadYUV((1599 * 899 * 4), jpeg_file, gfx::Size(1599, 899),
          gfx::Size(800, 450),
          /*expect_decoding_failure=*/true);
}

TEST(JPEGImageDecoderTest,
     byteByByteBaselineJPEGWithColorProfileAndRestartMarkers) {
  TestByteByByteDecode(&CreateJPEGDecoder,
                       "/images/resources/"
                       "small-square-with-colorspin-profile.jpg",
                       1u, kAnimationNone);
}

TEST(JPEGImageDecoderTest, byteByByteProgressiveJPEG) {
  TestByteByByteDecode(&CreateJPEGDecoder, "/images/resources/bug106024.jpg",
                       1u, kAnimationNone);
}

TEST(JPEGImageDecoderTest, byteByByteProgressiveJPEGWithRustEnabled) {
  base::test::ScopedFeatureList features(skia::kRustyJpegFeature);
  TestByteByByteDecode(&CreateFactoryJPEGDecoder,
                       "/images/resources/bug106024.jpg", 1u, kAnimationNone);
}

TEST(JPEGImageDecoderTest, RustScaledByteByByteBaselineAndProgressive) {
  TestByteByByteDecode(&CreateScaledRustJPEGDecoder,
                       "/images/resources/green.jpg", 1u, kAnimationNone);
  TestByteByByteDecode(&CreateScaledRustJPEGDecoder,
                       "/images/resources/ycbcr-420-progressive.jpg", 1u,
                       kAnimationNone);
}

TEST(JPEGImageDecoderTest, RustMemoryBoundByteByByteBaselineAndProgressive) {
  const struct {
    const char* path;
    gfx::Size decoded_size;
  } cases[] = {
      {"/images/jpeg-suite/baseline/"
       "32x32x8_ycbcr_2x2_1x1_1x1_interleaved.jpg",
       gfx::Size(16, 16)},
      {"/images/resources/ycbcr-420-progressive.jpg", gfx::Size(13, 13)},
  };
  for (const auto& test : cases) {
    SCOPED_TRACE(test.path);
    auto data = ReadFileToSharedBuffer(test.path);
    ASSERT_TRUE(data);
    // Keep every-byte retries inexpensive on sanitizer and flakiness bots.
    ASSERT_LT(data->size(), 4096u);
    auto decoder = CreateMemoryBoundRustJPEGDecoder();
    decoder->SetData(data.get(), true);
    ASSERT_TRUE(decoder->IsSizeAvailable());
    ASSERT_EQ(decoder->DecodedSize(), test.decoded_size);
    EXPECT_NE(decoder->DecodedSize(), decoder->Size());
    TestByteByByteDecode(&CreateMemoryBoundRustJPEGDecoder, data.get(), 1u,
                         kAnimationNone);
  }
}

TEST(JPEGImageDecoderTest, LosslessExactSamples) {
  // CC0 raw 32x32 grayscale samples, independently decoded with libjpeg-turbo.
  // https://github.com/etemesi254/zune-image/pull/516
  // Upstream revision: ba66f0396fff6e68181ace64f4e8c5a901254002
  const Vector<char> grayscale =
      ReadFile(kDecodersTestingDir, "lossless-grayscale.gray");
  ASSERT_EQ(grayscale.size(), 32u * 32u);
  // RGB is PR516's explicit fixed-point conversion of independently verified
  // component samples, not libjpeg-turbo's rejected lossless RGB output.
  const Vector<char> rgb = ReadFile(kDecodersTestingDir, "lossless-ycbcr.rgb");
  ASSERT_EQ(rgb.size(), 32u * 32u * 3u);

  for (const auto& test_case : kLosslessTestCases) {
    SCOPED_TRACE(test_case.path);
    const Vector<char>& expected = test_case.components == 1 ? grayscale : rgb;
    auto data = ReadFileToSharedBuffer(test_case.path);
    ASSERT_TRUE(data);
    for (bool use_rust : {false, true}) {
      SCOPED_TRACE(use_rust);
      base::test::ScopedFeatureList features;
      features.InitWithFeatureState(skia::kRustyJpegFeature, use_rust);
      for (bool use_factory : {false, true}) {
        SCOPED_TRACE(use_factory);
        auto decoder = use_factory ? CreateFactoryJPEGDecoder()
                       : use_rust  ? CreateRustJPEGDecoder()
                                   : CreateCppJPEGDecoder();
        decoder->SetData(data.get(), true);
        if (!use_rust) {
          ImageFrame* frame = decoder->DecodeFrameBufferAtIndex(0);
          EXPECT_TRUE(decoder->Failed());
          EXPECT_FALSE(frame &&
                       frame->GetStatus() == ImageFrame::kFrameComplete);
          continue;
        }
        ASSERT_TRUE(decoder->IsSizeAvailable());
        EXPECT_EQ(decoder->Size(), gfx::Size(32, 32));
        ImageFrame* frame = decoder->DecodeFrameBufferAtIndex(0);
        ASSERT_TRUE(frame);
        ASSERT_EQ(frame->GetStatus(), ImageFrame::kFrameComplete);
        ASSERT_FALSE(decoder->Failed());
        EXPECT_EQ(decoder->DecodedSize(), gfx::Size(32, 32));
        ASSERT_EQ(frame->Bitmap().dimensions(), SkISize::Make(32, 32));
        EXPECT_FALSE(decoder->CanDecodeToYUV());
        for (int y = 0; y < 32; ++y) {
          for (int x = 0; x < 32; ++x) {
            const wtf_size_t offset = (y * 32 + x) * test_case.components;
            const uint8_t red = static_cast<uint8_t>(expected[offset]);
            const uint8_t green =
                test_case.components == 1
                    ? red
                    : static_cast<uint8_t>(expected[offset + 1]);
            const uint8_t blue =
                test_case.components == 1
                    ? red
                    : static_cast<uint8_t>(expected[offset + 2]);
            EXPECT_EQ(frame->Bitmap().getColor(x, y),
                      SkColorSetARGB(255, red, green, blue))
                << "pixel " << x << ", " << y;
          }
        }
      }
    }
  }
}

TEST(JPEGImageDecoderTest, RustLosslessRGBExactSamples) {
  // PR516's independently verified components, reinterpreted as RGB by APP14.
  // https://github.com/etemesi254/zune-image/pull/516
  // Upstream revision: f7d10ff8e5e80dd23b2d43f14f49b21a3982bd17
  const Vector<char> expected =
      ReadFile(kDecodersTestingDir, "lossless-rgb.rgb");
  ASSERT_EQ(expected.size(), 32u * 32u * 3u);
  constexpr uint8_t kAdobeRgb[] = {0xff, 0xee, 0,   14, 'A', 'd', 'o', 'b',
                                   'e',  0,    100, 0,  0,   0,   0,   0};
  base::test::ScopedFeatureList features(skia::kRustyJpegFeature);
  for (const char* path : {
           "/images/jpeg-suite/lossless_huffman/32x32x8_ycbcr_interleaved.jpg",
           "/images/jpeg-suite/lossless_arithmetic/"
           "32x32x8_ycbcr_interleaved.jpg",
       }) {
    SCOPED_TRACE(path);
    auto original = ReadFileToSharedBuffer(path);
    ASSERT_TRUE(original);
    const Vector<char> bytes = original->CopyAs<Vector<char>>();
    // Strip the APP0 JFIF segment before inserting Adobe APP14 transform=0 so
    // the fixture represents Adobe RGB rather than JFIF YCbCr (matching
    // libjpeg-turbo's default_decompress_parms() precedence).
    ASSERT_GT(bytes.size(), 6u);
    ASSERT_EQ(static_cast<uint8_t>(bytes[2]), 0xff);
    ASSERT_EQ(static_cast<uint8_t>(bytes[3]), 0xe0);
    const wtf_size_t jfif_len =
        (static_cast<wtf_size_t>(static_cast<uint8_t>(bytes[4])) << 8) |
        static_cast<uint8_t>(bytes[5]);
    const wtf_size_t after_jfif = 4u + jfif_len;
    ASSERT_LT(after_jfif, bytes.size());
    auto data = SharedBuffer::Create(base::span(bytes).first<2>());
    data->Append(base::as_chars(base::span(kAdobeRgb)));
    data->Append(base::span(bytes).subspan(after_jfif));
    for (bool use_factory : {false, true}) {
      SCOPED_TRACE(use_factory);
      auto decoder =
          use_factory ? CreateFactoryJPEGDecoder() : CreateRustJPEGDecoder();
      decoder->SetData(data.get(), true);
      auto* frame = decoder->DecodeFrameBufferAtIndex(0);
      ASSERT_TRUE(frame);
      ASSERT_EQ(frame->GetStatus(), ImageFrame::kFrameComplete);
      ASSERT_FALSE(decoder->Failed());
      ASSERT_EQ(frame->Bitmap().dimensions(), SkISize::Make(32, 32));
      EXPECT_FALSE(decoder->CanDecodeToYUV());
      for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 32; ++x) {
          const wtf_size_t offset = (y * 32 + x) * 3;
          EXPECT_EQ(frame->Bitmap().getColor(x, y),
                    SkColorSetARGB(255, static_cast<uint8_t>(expected[offset]),
                                   static_cast<uint8_t>(expected[offset + 1]),
                                   static_cast<uint8_t>(expected[offset + 2])));
        }
      }
    }
    TestByteByByteDecode(&CreateRustJPEGDecoder, data.get(), 1u,
                         kAnimationNone);
    TestByteByByteDecode(&CreateFactoryJPEGDecoder, data.get(), 1u,
                         kAnimationNone);
  }
}

TEST(JPEGImageDecoderTest, LosslessByteByByteRetries) {
  base::test::ScopedFeatureList features(skia::kRustyJpegFeature);
  for (const auto& test_case : kLosslessTestCases) {
    SCOPED_TRACE(test_case.path);
    TestByteByByteDecode(&CreateRustJPEGDecoder, test_case.path, 1u,
                         kAnimationNone);
    TestByteByByteDecode(&CreateFactoryJPEGDecoder, test_case.path, 1u,
                         kAnimationNone);
  }
}

TEST(JPEGImageDecoderTest, RustLosslessRejectsUnsupportedModes) {
  for (const char* path :
       {"/images/jpeg-suite/lossless_huffman/32x32x16_grayscale.jpg",
        "/images/jpeg-suite/lossless_huffman/32x32x8_ycbcr.jpg",
        "/images/jpeg-suite/lossless_arithmetic/32x32x8_ycbcr.jpg"}) {
    SCOPED_TRACE(path);
    auto data = ReadFileToSharedBuffer(path);
    ASSERT_TRUE(data);
    auto decoder = CreateRustJPEGDecoder();
    decoder->SetData(data.get(), true);
    ImageFrame* frame = decoder->DecodeFrameBufferAtIndex(0);
    EXPECT_TRUE(decoder->Failed());
    EXPECT_FALSE(frame && frame->GetStatus() == ImageFrame::kFrameComplete);
  }
}

TEST(JPEGImageDecoderTest, RustHuffmanRecoveryMatchesNativePixels) {
  // Authored DC/AC and premature-EOI controls from zune-image PR518.
  // https://github.com/etemesi254/zune-image/pull/518
  // Upstream revision: 15fbe652fac79431607ac4f441b13f3aed1c0102
  base::test::ScopedFeatureList features(skia::kRustyJpegFeature);
  for (const char* file : kHuffmanRecoveryFiles) {
    SCOPED_TRACE(file);
    auto data = ReadFileToSharedBuffer(kDecodersTestingDir, file);
    ASSERT_TRUE(data);
    auto reference = CreateCppJPEGDecoder();
    reference->SetData(data.get(), true);
    auto* expected = reference->DecodeFrameBufferAtIndex(0);
    ASSERT_TRUE(expected);
    ASSERT_EQ(expected->GetStatus(), ImageFrame::kFrameComplete);
    ASSERT_FALSE(reference->Failed());
    auto rust = CreateRustJPEGDecoder();
    auto factory = CreateFactoryJPEGDecoder();
    for (ImageDecoder* decoder : {rust.get(), factory.get()}) {
      decoder->SetData(data.get(), true);
      auto* frame = decoder->DecodeFrameBufferAtIndex(0);
      ASSERT_TRUE(frame);
      ASSERT_EQ(frame->GetStatus(), ImageFrame::kFrameComplete);
      EXPECT_FALSE(decoder->Failed());
      EXPECT_EQ(decoder->DecodedSize(), reference->DecodedSize());
      ASSERT_EQ(frame->Bitmap().dimensions(), expected->Bitmap().dimensions());
      for (int y = 0; y < frame->Bitmap().height(); ++y) {
        for (int x = 0; x < frame->Bitmap().width(); ++x) {
          ASSERT_EQ(frame->Bitmap().getColor(x, y),
                    expected->Bitmap().getColor(x, y))
              << "pixel " << x << ", " << y;
        }
      }
    }
  }
}

TEST(JPEGImageDecoderTest, RustHuffmanUnknownMarkerIsFatal) {
  // PR518's authored grayscale control with an unknown marker in its entropy.
  // https://github.com/etemesi254/zune-image/pull/518
  // Upstream revision: 1cf270bddd90767836960073e587d8fd06fa8ba4
  base::test::ScopedFeatureList features(skia::kRustyJpegFeature);
  auto data =
      ReadFileToSharedBuffer(kDecodersTestingDir, "huffman-unknown-marker.jpg");
  ASSERT_TRUE(data);
  const Vector<char> bytes = data->CopyAs<Vector<char>>();
  ASSERT_FALSE(bytes.empty());
  for (bool use_factory : {false, true}) {
    for (bool incremental : {false, true}) {
      SCOPED_TRACE(use_factory);
      SCOPED_TRACE(incremental);
      auto decoder =
          use_factory ? CreateFactoryJPEGDecoder() : CreateRustJPEGDecoder();
      const wtf_size_t step = incremental ? 1 : bytes.size();
      for (wtf_size_t length = step; length <= bytes.size(); length += step) {
        decoder->SetData(SharedBuffer::Create(base::span(bytes).first(length)),
                         length == bytes.size());
        ImageFrame* frame = decoder->DecodeFrameBufferAtIndex(0);
        EXPECT_FALSE(frame && frame->GetStatus() == ImageFrame::kFrameComplete);
        if (decoder->Failed()) {
          break;
        }
      }
      EXPECT_TRUE(decoder->Failed());
    }
  }
}

TEST(JPEGImageDecoderTest, RustHuffmanRecoveryFillsNeutralTail) {
  base::test::ScopedFeatureList features(skia::kRustyJpegFeature);
  auto data = ReadFileToSharedBuffer(kDecodersTestingDir,
                                     "huffman-premature-eoi-444.jpg");
  ASSERT_TRUE(data);
  auto rust = CreateRustJPEGDecoder();
  auto factory = CreateFactoryJPEGDecoder();
  for (ImageDecoder* decoder : {rust.get(), factory.get()}) {
    decoder->SetData(data.get(), true);
    auto* frame = decoder->DecodeFrameBufferAtIndex(0);
    ASSERT_TRUE(frame);
    ASSERT_EQ(frame->GetStatus(), ImageFrame::kFrameComplete);
    ASSERT_EQ(frame->Bitmap().dimensions(), SkISize::Make(32, 24));
    EXPECT_FALSE(decoder->Failed());
    for (int y = 0; y < 24; ++y) {
      for (int x = 0; x < 32; ++x) {
        const SkColor expected =
            y < 8 && x < 8    ? SkColorSetARGB(255, 138, 128, 139)
            : y < 8 && x < 16 ? SkColorSetARGB(255, 142, 132, 143)
                              : SkColorSetARGB(255, 128, 128, 128);
        ASSERT_EQ(frame->Bitmap().getColor(x, y), expected)
            << "pixel " << x << ", " << y;
      }
    }
  }
}

TEST(JPEGImageDecoderTest, RustHuffmanRecoveryByteByByteRetries) {
  base::test::ScopedFeatureList features(skia::kRustyJpegFeature);
  for (const char* file : kHuffmanRecoveryFiles) {
    SCOPED_TRACE(file);
    TestByteByByteDecode(&CreateRustJPEGDecoder, kDecodersTestingDir, file, 1u,
                         kAnimationNone);
    TestByteByByteDecode(&CreateFactoryJPEGDecoder, kDecodersTestingDir, file,
                         1u, kAnimationNone);
  }
}

TEST(JPEGImageDecoderTest, RustHuffmanRecoveryResumesAfterRestart) {
  struct RestartTestCase {
    const char* file;
    int height;
    std::array<uint8_t, 8> samples;
  };
  constexpr std::array<RestartTestCase, 2> kCases = {{
      {"huffman-empty-restart.jpg", 16, {128, 128, 132, 136}},
      {"huffman-short-restart.jpg",
       32,
       {132, 136, 136, 128, 132, 136, 140, 144}},
  }};
  base::test::ScopedFeatureList features(skia::kRustyJpegFeature);
  for (const auto& test_case : kCases) {
    SCOPED_TRACE(test_case.file);
    auto data = ReadFileToSharedBuffer(kDecodersTestingDir, test_case.file);
    ASSERT_TRUE(data);
    auto rust = CreateRustJPEGDecoder();
    auto factory = CreateFactoryJPEGDecoder();
    for (ImageDecoder* decoder : {rust.get(), factory.get()}) {
      decoder->SetData(data.get(), true);
      auto* frame = decoder->DecodeFrameBufferAtIndex(0);
      ASSERT_TRUE(frame);
      ASSERT_EQ(frame->GetStatus(), ImageFrame::kFrameComplete);
      ASSERT_EQ(frame->Bitmap().dimensions(),
                SkISize::Make(16, test_case.height));
      EXPECT_FALSE(decoder->Failed());
      for (int y = 0; y < test_case.height; ++y) {
        for (int x = 0; x < 16; ++x) {
          const uint8_t sample = test_case.samples[(y / 8) * 2 + x / 8];
          ASSERT_EQ(frame->Bitmap().getColor(x, y),
                    SkColorSetARGB(255, sample, sample, sample))
              << "pixel " << x << ", " << y;
        }
      }
    }
  }
}

TEST(JPEGImageDecoderTest, byteByByteRGBJPEGWithAdobeMarkers) {
  TestByteByByteDecode(&CreateJPEGDecoder,
                       "/images/resources/rgb-jpeg-with-adobe-marker-only.jpg",
                       1u, kAnimationNone);
}

class JPEGDecoderComparisonTest
    : public testing::TestWithParam<JPEGComparisonTestCase> {};

TEST_P(JPEGDecoderComparisonTest, CompareDecoders) {
  const JPEGComparisonTestCase& test_case = GetParam();
  const char* jpeg_path = test_case.path;
  if (test_case.description) {
    SCOPED_TRACE(test_case.description);
  }

  scoped_refptr<SharedBuffer> data = ReadFileToSharedBuffer(jpeg_path);
  ASSERT_NE(data.get(), nullptr) << "Unable to load: " << jpeg_path;
  ASSERT_FALSE(data->empty());

  std::unique_ptr<ImageDecoder> cpp_decoder = CreateCppJPEGDecoder();
  std::unique_ptr<ImageDecoder> rust_decoder = CreateRustJPEGDecoder();

  cpp_decoder->SetData(data.get(), true);
  rust_decoder->SetData(data.get(), true);

  if (test_case.expected_difference ==
      JPEGExpectedDifference::kRustDecodeSuccess) {
    ImageFrame* cpp_frame = cpp_decoder->DecodeFrameBufferAtIndex(0);
    EXPECT_TRUE(cpp_decoder->Failed()) << jpeg_path;
    EXPECT_FALSE(cpp_frame &&
                 cpp_frame->GetStatus() == ImageFrame::kFrameComplete)
        << jpeg_path;
    ASSERT_TRUE(rust_decoder->IsSizeAvailable()) << jpeg_path;
    ImageFrame* rust_frame = rust_decoder->DecodeFrameBufferAtIndex(0);
    ASSERT_TRUE(rust_frame) << jpeg_path;
    EXPECT_FALSE(rust_decoder->Failed()) << jpeg_path;
    EXPECT_EQ(rust_frame->GetStatus(), ImageFrame::kFrameComplete) << jpeg_path;
    return;
  }

  bool cpp_size_available = cpp_decoder->IsSizeAvailable();
  bool rust_size_available = rust_decoder->IsSizeAvailable();
  if (test_case.expected_difference ==
      JPEGExpectedDifference::kSizeAvailability) {
    EXPECT_NE(cpp_size_available, rust_size_available)
        << jpeg_path << ": expected IsSizeAvailable difference";
    return;
  }
  EXPECT_EQ(cpp_size_available, rust_size_available)
      << jpeg_path << ": IsSizeAvailable mismatch"
      << " (JPEGImageDecoder: " << cpp_size_available
      << ", JpegRustImageDecoder: " << rust_size_available << ")";
  if (!cpp_size_available || !rust_size_available) {
    return;
  }

  EXPECT_EQ(cpp_decoder->Size().width(), rust_decoder->Size().width())
      << jpeg_path << ": Width mismatch";
  EXPECT_EQ(cpp_decoder->Size().height(), rust_decoder->Size().height())
      << jpeg_path << ": Height mismatch";

  ImageFrame* cpp_frame = cpp_decoder->DecodeFrameBufferAtIndex(0);
  ImageFrame* rust_frame = rust_decoder->DecodeFrameBufferAtIndex(0);

  bool cpp_failed = cpp_decoder->Failed();
  bool rust_failed = rust_decoder->Failed();
  if (test_case.expected_difference ==
      JPEGExpectedDifference::kLibjpegTurboDecodeFailure) {
    EXPECT_TRUE(cpp_failed)
        << jpeg_path << ": expected libjpeg-turbo decode failure";
    EXPECT_FALSE(rust_failed)
        << jpeg_path << ": expected zune-jpeg decode success";
    return;
  }
  EXPECT_EQ(cpp_failed, rust_failed)
      << jpeg_path << ": Failed state mismatch after decode"
      << " (JPEGImageDecoder: " << cpp_failed
      << ", JpegRustImageDecoder: " << rust_failed << ")";
  if (cpp_failed || rust_failed) {
    return;
  }

  if (!cpp_frame || !rust_frame) {
    EXPECT_EQ(cpp_frame == nullptr, rust_frame == nullptr)
        << jpeg_path << ": Frame null mismatch";
    return;
  }

  EXPECT_EQ(cpp_frame->GetStatus(), rust_frame->GetStatus())
      << jpeg_path << ": Frame status mismatch";
  if (cpp_frame->GetStatus() != ImageFrame::kFrameComplete ||
      rust_frame->GetStatus() != ImageFrame::kFrameComplete) {
    return;
  }

  const SkBitmap& cpp_bitmap = cpp_frame->Bitmap();
  const SkBitmap& rust_bitmap = rust_frame->Bitmap();

  EXPECT_EQ(cpp_bitmap.width(), rust_bitmap.width())
      << jpeg_path << ": Bitmap width mismatch";
  EXPECT_EQ(cpp_bitmap.height(), rust_bitmap.height())
      << jpeg_path << ": Bitmap height mismatch";
  ASSERT_EQ(cpp_bitmap.width(), rust_bitmap.width());
  ASSERT_EQ(cpp_bitmap.height(), rust_bitmap.height());

  uint64_t total_channel_delta = 0;
  int max_channel_delta = 0;
  for (int y = 0; y < cpp_bitmap.height(); ++y) {
    for (int x = 0; x < cpp_bitmap.width(); ++x) {
      SkColor cpp_color = cpp_bitmap.getColor(x, y);
      SkColor rust_color = rust_bitmap.getColor(x, y);
      int channel_deltas[] = {
          ChannelDelta(SkColorGetA(cpp_color), SkColorGetA(rust_color)),
          ChannelDelta(SkColorGetR(cpp_color), SkColorGetR(rust_color)),
          ChannelDelta(SkColorGetG(cpp_color), SkColorGetG(rust_color)),
          ChannelDelta(SkColorGetB(cpp_color), SkColorGetB(rust_color))};
      for (int channel_delta : channel_deltas) {
        total_channel_delta += channel_delta;
        max_channel_delta = std::max(max_channel_delta, channel_delta);
      }
    }
  }

  const double average_channel_delta =
      static_cast<double>(total_channel_delta) /
      (cpp_bitmap.width() * cpp_bitmap.height() * 4);
  EXPECT_LE(max_channel_delta, test_case.max_channel_delta)
      << jpeg_path << ": maximum channel delta exceeds tolerance";
  EXPECT_LE(average_channel_delta, test_case.average_channel_delta)
      << jpeg_path << ": average channel delta exceeds tolerance";
}

INSTANTIATE_TEST_SUITE_P(
    JPEGComparison,
    JPEGDecoderComparisonTest,
    testing::Values(
        NoDifference("/images/jpeg-suite/baseline/16x16x8_grayscale.jpg"),
        NoDifference("/images/jpeg-suite/baseline/1x1x8_grayscale.jpg"),
        NoDifference("/images/jpeg-suite/baseline/32x32x8_cmyk.jpg"),
        NoDifference(
            "/images/jpeg-suite/baseline/32x32x8_cmyk_interleaved.jpg"),
        NoDifference("/images/jpeg-suite/baseline/32x32x8_comment.jpg"),
        NoDifference("/images/jpeg-suite/baseline/32x32x8_comments.jpg"),
        SizeAvailabilityDifference(
            "/images/jpeg-suite/baseline/32x32x8_dnl.jpg",
            "DNL (Define Number of Lines) changes size discovery behavior: "
            "libjpeg-turbo/Blink does not expose size up front here, while "
            "zune-jpeg accepts the header."),
        NoDifference("/images/jpeg-suite/baseline/32x32x8_grayscale.jpg"),
        NoDifference(
            "/images/jpeg-suite/baseline/32x32x8_grayscale_quantization.jpg"),
        NoDifference("/images/jpeg-suite/baseline/32x32x8_restarts.jpg"),
        NoDifference("/images/jpeg-suite/baseline/32x32x8_rgb.jpg"),
        NoDifference("/images/jpeg-suite/baseline/32x32x8_rgb_interleaved.jpg"),
        NoDifference("/images/jpeg-suite/baseline/32x32x8_ycbcr.jpg"),
        SmallPixelDifference(
            "/images/jpeg-suite/baseline/32x32x8_ycbcr_2x2_1x1_1x1.jpg",
            3,
            "Non-interleaved mixed-sampling YCbCr is visually equivalent but "
            "not bit-exact between libjpeg-turbo and zune-jpeg."),
        SmallPixelDifference(
            "/images/jpeg-suite/baseline/"
            "32x32x8_ycbcr_2x2_1x1_1x1_interleaved.jpg",
            3,
            "Interleaved mixed-sampling YCbCr is visually equivalent but not "
            "bit-exact between libjpeg-turbo and zune-jpeg."),
        NoDifference(
            "/images/jpeg-suite/baseline/32x32x8_ycbcr_2x2_2x1_1x2.jpg"),
        NoDifference("/images/jpeg-suite/baseline/"
                     "32x32x8_ycbcr_2x2_2x1_1x2_interleaved.jpg"),
        NoDifference(
            "/images/jpeg-suite/baseline/32x32x8_ycbcr_interleaved.jpg"),
        NoDifference(
            "/images/jpeg-suite/baseline/32x32x8_ycbcr_quantization.jpg"),
        NoDifference("/images/jpeg-suite/baseline/5x5x8_grayscale.jpg"),
        NoDifference("/images/jpeg-suite/baseline/8x8x8_grayscale.jpg"),
        NoDifference("/images/jpeg-suite/baseline/8x8x8_grayscale_black.jpg"),
        NoDifference("/images/jpeg-suite/baseline/8x8x8_grayscale_white.jpg"),
        NoDifference("/images/jpeg-suite/baseline/"
                     "8x8x8_grayscale_zero_coefficients.jpg"),
        ArithmeticDecodeDifference("/images/jpeg-suite/extended_arithmetic/"
                                   "32x32x8_conditioning_bounds_4_6.jpg"),
        ArithmeticDecodeDifference(
            "/images/jpeg-suite/extended_arithmetic/32x32x8_conditioning_kx_6."
            "jpg"),
        ArithmeticDecodeDifference(
            "/images/jpeg-suite/extended_arithmetic/32x32x8_grayscale.jpg"),
        ArithmeticDecodeDifference(
            "/images/jpeg-suite/extended_arithmetic/32x32x8_ycbcr.jpg"),
        ArithmeticDecodeDifference("/images/jpeg-suite/extended_arithmetic/"
                                   "32x32x8_ycbcr_interleaved.jpg"),
        NoDifference(
            "/images/jpeg-suite/extended_huffman/32x32x12_grayscale.jpg"),
        NoDifference("/images/jpeg-suite/extended_huffman/32x32x8_cmyk.jpg"),
        NoDifference(
            "/images/jpeg-suite/extended_huffman/32x32x8_cmyk_interleaved.jpg"),
        NoDifference(
            "/images/jpeg-suite/extended_huffman/32x32x8_grayscale.jpg"),
        NoDifference("/images/jpeg-suite/extended_huffman/"
                     "32x32x8_grayscale_quantization.jpg"),
        NoDifference(
            "/images/jpeg-suite/extended_huffman/32x32x8_restarts.jpg"),
        NoDifference("/images/jpeg-suite/extended_huffman/32x32x8_rgb.jpg"),
        NoDifference(
            "/images/jpeg-suite/extended_huffman/32x32x8_rgb_interleaved.jpg"),
        NoDifference("/images/jpeg-suite/extended_huffman/32x32x8_ycbcr.jpg"),
        SmallPixelDifference(
            "/images/jpeg-suite/extended_huffman/"
            "32x32x8_ycbcr_2x2_1x1_1x1.jpg",
            3,
            "Non-interleaved mixed-sampling YCbCr is visually equivalent but "
            "not bit-exact between libjpeg-turbo and zune-jpeg."),
        SmallPixelDifference(
            "/images/jpeg-suite/extended_huffman/"
            "32x32x8_ycbcr_2x2_1x1_1x1_interleaved.jpg",
            3,
            "Interleaved mixed-sampling YCbCr is visually equivalent but not "
            "bit-exact between libjpeg-turbo and zune-jpeg."),
        NoDifference("/images/jpeg-suite/extended_huffman/"
                     "32x32x8_ycbcr_2x2_2x1_1x2.jpg"),
        NoDifference("/images/jpeg-suite/extended_huffman/"
                     "32x32x8_ycbcr_2x2_2x1_1x2_interleaved.jpg"),
        NoDifference("/images/jpeg-suite/extended_huffman/"
                     "32x32x8_ycbcr_interleaved.jpg"),
        NoDifference("/images/jpeg-suite/extended_huffman/"
                     "32x32x8_ycbcr_quantization.jpg"),
        LosslessDecodeSuccess(
            "/images/jpeg-suite/lossless_arithmetic/32x32x8_grayscale.jpg"),
        NoDifference(
            "/images/jpeg-suite/lossless_arithmetic/32x32x8_ycbcr.jpg"),
        LosslessDecodeSuccess("/images/jpeg-suite/lossless_arithmetic/"
                              "32x32x8_ycbcr_interleaved.jpg"),
        NoDifference(
            "/images/jpeg-suite/lossless_huffman/32x32x16_grayscale.jpg"),
        LosslessDecodeSuccess(
            "/images/jpeg-suite/lossless_huffman/32x32x8_grayscale.jpg"),
        LosslessDecodeSuccess("/images/jpeg-suite/lossless_huffman/"
                              "32x32x8_grayscale_predictor1.jpg"),
        LosslessDecodeSuccess("/images/jpeg-suite/lossless_huffman/"
                              "32x32x8_grayscale_predictor7.jpg"),
        NoDifference("/images/jpeg-suite/lossless_huffman/32x32x8_ycbcr.jpg"),
        LosslessDecodeSuccess("/images/jpeg-suite/lossless_huffman/"
                              "32x32x8_ycbcr_interleaved.jpg"),
        ArithmeticDecodeDifference(
            "/images/jpeg-suite/progressive_arithmetic/32x32x8_grayscale.jpg"),
        ArithmeticDecodeDifference("/images/jpeg-suite/progressive_arithmetic/"
                                   "32x32x8_grayscale_spectral.jpg"),
        ArithmeticDecodeDifference("/images/jpeg-suite/progressive_arithmetic/"
                                   "32x32x8_grayscale_spectral_all.jpg"),
        ArithmeticDecodeDifference(
            "/images/jpeg-suite/progressive_arithmetic/"
            "32x32x8_grayscale_spectral_all_reverse.jpg"),
        ArithmeticDecodeDifference("/images/jpeg-suite/progressive_arithmetic/"
                                   "32x32x8_grayscale_successive.jpg"),
        ArithmeticDecodeDifference("/images/jpeg-suite/progressive_arithmetic/"
                                   "32x32x8_grayscale_successive_ac.jpg"),
        ArithmeticDecodeDifference("/images/jpeg-suite/progressive_arithmetic/"
                                   "32x32x8_grayscale_successive_dc.jpg"),
        ArithmeticDecodeDifference(
            "/images/jpeg-suite/progressive_arithmetic/32x32x8_ycbcr.jpg"),
        ArithmeticDecodeDifference("/images/jpeg-suite/progressive_arithmetic/"
                                   "32x32x8_ycbcr_interleaved.jpg"),
        NoDifference(
            "/images/jpeg-suite/progressive_huffman/32x32x12_grayscale.jpg"),
        LibjpegTurboDecodeFailure(
            "/images/jpeg-suite/progressive_huffman/32x32x8_cmyk.jpg",
            "Progressive CMYK JPEG: libjpeg-turbo reports decode failure in "
            "Blink while zune-jpeg decodes the image."),
        LibjpegTurboDecodeFailure(
            "/images/jpeg-suite/progressive_huffman/"
            "32x32x8_cmyk_interleaved.jpg",
            "Progressive interleaved CMYK JPEG: libjpeg-turbo reports decode "
            "failure in Blink while zune-jpeg decodes the image."),
        LibjpegTurboDecodeFailure(
            "/images/jpeg-suite/progressive_huffman/32x32x8_grayscale.jpg",
            "Progressive Huffman grayscale JPEG: libjpeg-turbo reports decode "
            "failure in Blink while zune-jpeg decodes the image."),
        LibjpegTurboDecodeFailure(
            "/images/jpeg-suite/progressive_huffman/"
            "32x32x8_grayscale_quantization.jpg",
            "Progressive Huffman grayscale JPEG with quantization-table "
            "variation: libjpeg-turbo reports decode failure in Blink while "
            "zune-jpeg decodes the image."),
        NoDifference("/images/jpeg-suite/progressive_huffman/"
                     "32x32x8_grayscale_spectral.jpg"),
        NoDifference("/images/jpeg-suite/progressive_huffman/"
                     "32x32x8_grayscale_spectral_all.jpg"),
        NoDifference("/images/jpeg-suite/progressive_huffman/"
                     "32x32x8_grayscale_spectral_all_reverse.jpg"),
        NoDifference("/images/jpeg-suite/progressive_huffman/"
                     "32x32x8_grayscale_successive.jpg"),
        NoDifference("/images/jpeg-suite/progressive_huffman/"
                     "32x32x8_grayscale_successive_ac.jpg"),
        NoDifference("/images/jpeg-suite/progressive_huffman/"
                     "32x32x8_grayscale_successive_dc.jpg"),
        LibjpegTurboDecodeFailure(
            "/images/jpeg-suite/progressive_huffman/32x32x8_restarts.jpg",
            "Progressive Huffman JPEG with restart markers: libjpeg-turbo "
            "reports decode failure in Blink while zune-jpeg decodes the "
            "image."),
        LibjpegTurboDecodeFailure(
            "/images/jpeg-suite/progressive_huffman/32x32x8_rgb.jpg",
            "Progressive RGB JPEG has a malformed combined DC+AC scan: "
            "libjpeg-turbo reports decode failure while zune-jpeg accepts it."),
        LibjpegTurboDecodeFailure(
            "/images/jpeg-suite/progressive_huffman/"
            "32x32x8_rgb_interleaved.jpg",
            "Progressive interleaved RGB JPEG has a malformed combined DC+AC "
            "scan: libjpeg-turbo reports decode failure while zune-jpeg "
            "accepts it."),
        LibjpegTurboDecodeFailure(
            "/images/jpeg-suite/progressive_huffman/32x32x8_ycbcr.jpg",
            "Progressive Huffman YCbCr JPEG: libjpeg-turbo reports decode "
            "failure in Blink while zune-jpeg decodes the image."),
        LibjpegTurboDecodeFailure(
            "/images/jpeg-suite/progressive_huffman/"
            "32x32x8_ycbcr_2x2_1x1_1x1.jpg",
            "Progressive Huffman mixed-sampling YCbCr JPEG: libjpeg-turbo "
            "reports decode failure in Blink while zune-jpeg decodes the "
            "image."),
        LibjpegTurboDecodeFailure(
            "/images/jpeg-suite/progressive_huffman/"
            "32x32x8_ycbcr_2x2_1x1_1x1_interleaved.jpg",
            "Progressive Huffman interleaved mixed-sampling YCbCr JPEG: "
            "libjpeg-turbo reports decode failure in Blink while zune-jpeg "
            "decodes the image."),
        LibjpegTurboDecodeFailure(
            "/images/jpeg-suite/progressive_huffman/"
            "32x32x8_ycbcr_2x2_2x1_1x2.jpg",
            "Progressive Huffman mixed-sampling YCbCr JPEG: libjpeg-turbo "
            "reports decode failure in Blink while zune-jpeg decodes the "
            "image."),
        LibjpegTurboDecodeFailure(
            "/images/jpeg-suite/progressive_huffman/"
            "32x32x8_ycbcr_2x2_2x1_1x2_interleaved.jpg",
            "Progressive Huffman interleaved mixed-sampling YCbCr JPEG: "
            "libjpeg-turbo reports decode failure in Blink while zune-jpeg "
            "decodes the image."),
        LibjpegTurboDecodeFailure(
            "/images/jpeg-suite/progressive_huffman/"
            "32x32x8_ycbcr_interleaved.jpg",
            "Progressive Huffman interleaved YCbCr JPEG: libjpeg-turbo reports "
            "decode failure in Blink while zune-jpeg decodes the image."),
        LibjpegTurboDecodeFailure(
            "/images/jpeg-suite/progressive_huffman/"
            "32x32x8_ycbcr_quantization.jpg",
            "Progressive Huffman YCbCr JPEG with quantization-table variation: "
            "libjpeg-turbo reports decode failure in Blink while zune-jpeg "
            "decodes the image."),
        SmallPixelDifference(
            "/images/resources/gracehopper.jpg",
            5,
            "libjpeg-turbo and zune-jpeg are not bit-exact for this baseline "
            "YCbCr image, but the average channel delta remains low."),
        SmallPixelDifference(
            "/images/resources/bug106024.jpg",
            4,
            "libjpeg-turbo and zune-jpeg are not bit-exact for this "
            "progressive "
            "image, but the average channel delta remains low."),
        NoDifference(
            "/images/resources/small-square-with-colorspin-profile.jpg"),
        NoDifference("/images/resources/rgb-jpeg-with-adobe-marker-only.jpg")),
    JPEGComparisonTestName);

// This tests decoding a JPEG with many progressive scans.  Decoding should
// fail, but not hang (crbug.com/642462).
TEST(JPEGImageDecoderTest, manyProgressiveScans) {
  scoped_refptr<SharedBuffer> test_data =
      ReadFileToSharedBuffer(kDecodersTestingDir, "many-progressive-scans.jpg");
  ASSERT_TRUE(test_data.get());

  std::unique_ptr<ImageDecoder> test_decoder = CreateJPEGDecoder();
  test_decoder->SetData(test_data.get(), true);
  EXPECT_EQ(1u, test_decoder->FrameCount());
  ASSERT_TRUE(test_decoder->DecodeFrameBufferAtIndex(0));
  EXPECT_TRUE(test_decoder->Failed());
}

// This tests decoding a multi-scan non-interleaved sequential JPEG.
// Decoding should fail with incomplete data.
TEST(JPEGImageDecoderTest, nonInterleavedSequentialBufferedDecompress) {
  Vector<char> test_data =
      ReadFile("/images/jpeg-suite/baseline/32x32x8_ycbcr.jpg");
  ASSERT_FALSE(test_data.empty());

  const size_t partial_size = test_data.size() / 2;
  scoped_refptr<SharedBuffer> partial_buffer = SharedBuffer::Create();
  partial_buffer->Append(base::span<const char>(test_data).first(partial_size));

  std::unique_ptr<ImageDecoder> test_decoder = CreateJPEGDecoder();
  test_decoder->SetData(partial_buffer, false);

  ImageFrame* frame = test_decoder->DecodeFrameBufferAtIndex(0);
  ASSERT_TRUE(frame);
  EXPECT_NE(frame->GetStatus(), ImageFrame::kFramePartial);
  EXPECT_NE(frame->GetStatus(), ImageFrame::kFrameComplete);
  EXPECT_FALSE(test_decoder->Failed());

  scoped_refptr<SharedBuffer> full_buffer = SharedBuffer::Create();
  full_buffer->Append(base::span<const char>(test_data));
  test_decoder->SetData(full_buffer, true);

  frame = test_decoder->DecodeFrameBufferAtIndex(0);
  ASSERT_TRUE(frame);
  EXPECT_EQ(frame->GetStatus(), ImageFrame::kFrameComplete);
}

// Decode a JPEG with EXIF data that defines a density corrected size. The EXIF
// data has the initial IFD at the end of the data blob, and out-of-line data
// defined just after the header.
// The order of the EXIF data is:
//   <header> <out-of-line data> <Exif IFD> <0th IFD>
TEST(JPEGImageDecoderTest, exifWithInitialIfdLast) {
  scoped_refptr<SharedBuffer> test_data =
      ReadFileToSharedBuffer(kDecodersTestingDir, "green-exif-ifd-last.jpg");
  ASSERT_TRUE(test_data.get());

  std::unique_ptr<ImageDecoder> test_decoder = CreateJPEGDecoder();
  test_decoder->SetData(test_data.get(), true);
  EXPECT_EQ(1u, test_decoder->FrameCount());
  ASSERT_TRUE(test_decoder->DecodeFrameBufferAtIndex(0));
  EXPECT_EQ(test_decoder->Orientation(), ImageOrientationEnum::kOriginTopRight);
  EXPECT_EQ(test_decoder->DensityCorrectedSize(), gfx::Size(32, 32));
}

TEST(JPEGImageDecoderTest, ExifDensityWithRustEnabled) {
  base::test::ScopedFeatureList features(skia::kRustyJpegFeature);
  scoped_refptr<SharedBuffer> test_data =
      ReadFileToSharedBuffer(kDecodersTestingDir, "green-exif-ifd-last.jpg");
  ASSERT_TRUE(test_data);

  std::unique_ptr<ImageDecoder> test_decoder = CreateFactoryJPEGDecoder();
  test_decoder->SetData(test_data.get(), true);
  EXPECT_EQ(1u, test_decoder->FrameCount());
  ASSERT_TRUE(test_decoder->DecodeFrameBufferAtIndex(0));
  EXPECT_EQ(test_decoder->Orientation(), ImageOrientationEnum::kOriginTopRight);
  EXPECT_EQ(test_decoder->DensityCorrectedSize(), gfx::Size(32, 32));
}

TEST(JPEGImageDecoderTest, RustMetadataDoesNotSnapshotInput) {
  for (bool has_exif : {false, true}) {
    SCOPED_TRACE(has_exif);
    auto data = has_exif
                    ? ReadFileToSharedBuffer(kDecodersTestingDir,
                                             "green-exif-ifd-last.jpg")
                    : ReadFileToSharedBuffer("/images/resources/green.jpg");
    ASSERT_TRUE(data);
    for (const auto& desired_size : {gfx::Size(), gfx::Size(8, 8)}) {
      SCOPED_TRACE(desired_size.ToString());
      auto reference = CreateJPEGDecoder(ImageDecoder::kNoDecodedImageByteLimit,
                                         desired_size);
      reference->SetData(data, true);
      ASSERT_TRUE(reference->IsSizeAvailable());
      for (bool complete : {false, true}) {
        SCOPED_TRACE(complete);
        auto reader = base::MakeRefCounted<SnapshotCountingReader>(
            SegmentReader::CreateFromSharedBuffer(data), 17);
        JpegRustImageDecoder decoder(
            ImageDecoder::kAlphaNotPremultiplied,
            ColorBehavior::kTransformToSRGB, cc::AuxImage::kDefault,
            ImageDecoder::kNoDecodedImageByteLimit, desired_size);
        decoder.SetData(reader, complete);
        ASSERT_TRUE(decoder.IsSizeAvailable());
        EXPECT_EQ(decoder.DecodedSize(), reference->DecodedSize());
        EXPECT_EQ(decoder.Orientation(), reference->Orientation());
        EXPECT_EQ(decoder.DensityCorrectedSize(),
                  reference->DensityCorrectedSize());
        EXPECT_EQ(reader->snapshot_count(), 0u);

        SkGainmapInfo info;
        info.fDisplayRatioHdr = 123.f;
        scoped_refptr<SegmentReader> gainmap_data = reader;
        const unsigned reads = reader->read_count();
        EXPECT_FALSE(decoder.GetGainmapInfoAndData(info, gainmap_data));
        EXPECT_EQ(info.fDisplayRatioHdr, 123.f);
        EXPECT_EQ(gainmap_data.get(), reader.get());
        EXPECT_EQ(reader->read_count(), reads);
        EXPECT_EQ(reader->snapshot_count(), 0u);
      }
    }
  }
}

TEST(JPEGImageDecoderTest, SupportedSizesSquare) {
  const char* jpeg_file = "/images/resources/gracehopper.jpg";  // 256x256
  scoped_refptr<SharedBuffer> data = ReadFileToSharedBuffer(jpeg_file);
  ASSERT_TRUE(data);

  std::unique_ptr<ImageDecoder> decoder =
      CreateJPEGDecoder(std::numeric_limits<int>::max());
  decoder->SetData(data.get(), true);
  // This will decode the size and needs to be called to avoid DCHECKs
  ASSERT_TRUE(decoder->IsSizeAvailable());
  Vector<SkISize> expected_sizes = {
      SkISize::Make(32, 32),   SkISize::Make(64, 64),   SkISize::Make(96, 96),
      SkISize::Make(128, 128), SkISize::Make(160, 160), SkISize::Make(192, 192),
      SkISize::Make(224, 224), SkISize::Make(256, 256)};
  auto sizes = decoder->GetSupportedDecodeSizes();
  ASSERT_EQ(expected_sizes.size(), sizes.size());
  for (size_t i = 0; i < sizes.size(); ++i) {
    EXPECT_TRUE(expected_sizes[i] == sizes[i])
        << "Expected " << expected_sizes[i].width() << "x"
        << expected_sizes[i].height() << ". Got " << sizes[i].width() << "x"
        << sizes[i].height();
  }
}

TEST(JPEGImageDecoderTest, SupportedSizesRectangle) {
  // This 272x200 image uses 4:2:2 sampling format. The MCU is therefore 16x8.
  // The width is a multiple of 16 and the height is a multiple of 8, so it's
  // okay for the decoder to downscale it.
  const char* jpeg_file = "/images/resources/icc-v2-gbr-422-whole-mcus.jpg";

  scoped_refptr<SharedBuffer> data = ReadFileToSharedBuffer(jpeg_file);
  ASSERT_TRUE(data);

  std::unique_ptr<ImageDecoder> decoder =
      CreateJPEGDecoder(std::numeric_limits<int>::max());
  decoder->SetData(data.get(), true);
  // This will decode the size and needs to be called to avoid DCHECKs
  ASSERT_TRUE(decoder->IsSizeAvailable());
  Vector<SkISize> expected_sizes = {
      SkISize::Make(34, 25),   SkISize::Make(68, 50),   SkISize::Make(102, 75),
      SkISize::Make(136, 100), SkISize::Make(170, 125), SkISize::Make(204, 150),
      SkISize::Make(238, 175), SkISize::Make(272, 200)};

  auto sizes = decoder->GetSupportedDecodeSizes();
  ASSERT_EQ(expected_sizes.size(), sizes.size());
  for (size_t i = 0; i < sizes.size(); ++i) {
    EXPECT_TRUE(expected_sizes[i] == sizes[i])
        << "Expected " << expected_sizes[i].width() << "x"
        << expected_sizes[i].height() << ". Got " << sizes[i].width() << "x"
        << sizes[i].height();
  }
}

TEST(JPEGImageDecoderTest,
     SupportedSizesRectangleNotMultipleOfMCUIfMemoryBound) {
  // This 275x207 image uses 4:2:0 sampling format. The MCU is therefore 16x16.
  // Neither the width nor the height is a multiple of the MCU, so downscaling
  // should not be supported. However, we limit the memory so that the decoder
  // is forced to support downscaling.
  const char* jpeg_file = "/images/resources/icc-v2-gbr.jpg";

  scoped_refptr<SharedBuffer> data = ReadFileToSharedBuffer(jpeg_file);
  ASSERT_TRUE(data);

  // Make the memory limit one fewer byte than what is needed in order to force
  // downscaling.
  std::unique_ptr<ImageDecoder> decoder = CreateJPEGDecoder(275 * 207 * 4 - 1);
  decoder->SetData(data.get(), true);
  // This will decode the size and needs to be called to avoid DCHECKs
  ASSERT_TRUE(decoder->IsSizeAvailable());
  Vector<SkISize> expected_sizes = {
      SkISize::Make(35, 26),   SkISize::Make(69, 52),   SkISize::Make(104, 78),
      SkISize::Make(138, 104), SkISize::Make(172, 130), SkISize::Make(207, 156),
      SkISize::Make(241, 182)};

  auto sizes = decoder->GetSupportedDecodeSizes();
  ASSERT_EQ(expected_sizes.size(), sizes.size());
  for (size_t i = 0; i < sizes.size(); ++i) {
    EXPECT_TRUE(expected_sizes[i] == sizes[i])
        << "Expected " << expected_sizes[i].width() << "x"
        << expected_sizes[i].height() << ". Got " << sizes[i].width() << "x"
        << sizes[i].height();
  }
}

TEST(JPEGImageDecoderTest, SupportedSizesRectangleNotMultipleOfMCU) {
  struct {
    const char* jpeg_file;
    SkISize expected_size;
  } recs[] = {
      {// This 264x192 image uses 4:2:0 sampling format. The MCU is therefore
       // 16x16. The height is a multiple of 16, but the width is not a
       // multiple of 16, so it's not okay for the decoder to downscale it.
       "/images/resources/icc-v2-gbr-420-width-not-whole-mcu.jpg",
       SkISize::Make(264, 192)},
      {// This 272x200 image uses 4:2:0 sampling format. The MCU is therefore
       // 16x16. The width is a multiple of 16, but the width is not a multiple
       // of 16, so it's not okay for the decoder to downscale it.
       "/images/resources/icc-v2-gbr-420-height-not-whole-mcu.jpg",
       SkISize::Make(272, 200)}};
  for (const auto& rec : recs) {
    scoped_refptr<SharedBuffer> data = ReadFileToSharedBuffer(rec.jpeg_file);
    ASSERT_TRUE(data);
    std::unique_ptr<ImageDecoder> decoder =
        CreateJPEGDecoder(std::numeric_limits<int>::max());
    decoder->SetData(data.get(), true);
    // This will decode the size and needs to be called to avoid DCHECKs
    ASSERT_TRUE(decoder->IsSizeAvailable());
    auto sizes = decoder->GetSupportedDecodeSizes();
    ASSERT_EQ(1u, sizes.size());
    EXPECT_EQ(rec.expected_size, sizes[0])
        << "Expected " << rec.expected_size.width() << "x"
        << rec.expected_size.height() << ". Got " << sizes[0].width() << "x"
        << sizes[0].height();
  }
}

TEST(JPEGImageDecoderTest, SupportedSizesTruncatedIfMemoryBound) {
  const char* jpeg_file = "/images/resources/gracehopper.jpg";  // 256x256
  scoped_refptr<SharedBuffer> data = ReadFileToSharedBuffer(jpeg_file);
  ASSERT_TRUE(data);

  // Limit the memory so that 128 would be the largest size possible.
  std::unique_ptr<ImageDecoder> decoder = CreateJPEGDecoder(130 * 130 * 4);
  decoder->SetData(data.get(), true);
  // This will decode the size and needs to be called to avoid DCHECKs
  ASSERT_TRUE(decoder->IsSizeAvailable());
  Vector<SkISize> expected_sizes = {
      SkISize::Make(32, 32), SkISize::Make(64, 64), SkISize::Make(96, 96),
      SkISize::Make(128, 128)};
  auto sizes = decoder->GetSupportedDecodeSizes();
  ASSERT_EQ(expected_sizes.size(), sizes.size());
  for (size_t i = 0; i < sizes.size(); ++i) {
    EXPECT_TRUE(expected_sizes[i] == sizes[i])
        << "Expected " << expected_sizes[i].width() << "x"
        << expected_sizes[i].height() << ". Got " << sizes[i].width() << "x"
        << sizes[i].height();
  }
}

TEST(JPEGImageDecoderTest, SupportedScaleNumeratorBound) {
  auto numerator_default = JPEGImageDecoder::DesiredScaleNumerator(10, 9, 8);
  ASSERT_EQ(numerator_default, static_cast<unsigned>(8));

  auto numerator_normal =
      JPEGImageDecoder::DesiredScaleNumerator(1024, 2048, 8);
  ASSERT_EQ(numerator_normal, static_cast<unsigned>(5));

  auto numerator_overflow =
      JPEGImageDecoder::DesiredScaleNumerator(0x4000000, 0x4100000, 8);
  ASSERT_EQ(numerator_overflow, static_cast<unsigned>(7));

  // When max_decoded_bytes is smaller than 1/64 of original_bytes, numerator
  // should clamp to 1 (the lowest supported size) instead of 0.
  auto numerator_small = JPEGImageDecoder::DesiredScaleNumerator(1, 1000, 8);
  ASSERT_EQ(numerator_small, 1u);
}

// Regression test for crbug.com/562384494.
TEST(JPEGImageDecoderTest,
     SupportedSizesSmallDesiredSizeUsesLowestSupportedSize) {
  const char* jpeg_file = "/images/resources/gracehopper.jpg";  // 256x256
  scoped_refptr<SharedBuffer> data = ReadFileToSharedBuffer(jpeg_file);
  ASSERT_TRUE(data);

  // Request a desired size so small that floor(sqrt(desired/orig)*8) would be
  // 0.
  std::unique_ptr<ImageDecoder> decoder = CreateJPEGDecoder(
      ImageDecoder::kNoDecodedImageByteLimit, gfx::Size(10, 10));
  decoder->SetData(data.get(), true);
  ASSERT_TRUE(decoder->IsSizeAvailable());
  EXPECT_FALSE(decoder->Failed());
  EXPECT_EQ(gfx::Size(32, 32), decoder->DecodedSize());
  Vector<SkISize> expected_sizes = {SkISize::Make(32, 32)};
  auto sizes = decoder->GetSupportedDecodeSizes();
  ASSERT_EQ(expected_sizes.size(), sizes.size());
  EXPECT_EQ(expected_sizes[0], sizes[0]);

  auto* frame = decoder->DecodeFrameBufferAtIndex(0);
  ASSERT_TRUE(frame);
  EXPECT_EQ(ImageFrame::kFrameComplete, frame->GetStatus());
  EXPECT_EQ(SkISize::Make(32, 32), frame->Bitmap().dimensions());
}

TEST(JPEGImageDecoderTest, RustFactoryAdvertisesReducedDecodeSizes) {
  base::test::ScopedFeatureList features(skia::kRustyJpegFeature);
  auto data = ReadFileToSharedBuffer("/fast/replaced/resources/compass.jpg");
  ASSERT_TRUE(data);
  auto decoder = CreateFactoryJPEGDecoder();
  decoder->SetData(data.get(), true);
  ASSERT_TRUE(decoder->IsSizeAvailable());
  const Vector<SkISize> expected = {
      SkISize::Make(16, 16),   SkISize::Make(32, 32),  SkISize::Make(48, 48),
      SkISize::Make(64, 64),   SkISize::Make(80, 80),  SkISize::Make(96, 96),
      SkISize::Make(112, 112), SkISize::Make(128, 128)};
  EXPECT_EQ(decoder->GetSupportedDecodeSizes(), expected);
  EXPECT_EQ(decoder->Size(), gfx::Size(128, 128));
  EXPECT_EQ(decoder->DecodedSize(), decoder->Size());

  auto desired_decoder = CreateJpegImageDecoder(
      ImageDecoder::kAlphaNotPremultiplied, ColorBehavior::kTransformToSRGB,
      cc::AuxImage::kDefault, ImageDecoder::kNoDecodedImageByteLimit,
      gfx::Size(64, 64));
  desired_decoder->SetData(data.get(), true);
  ASSERT_TRUE(desired_decoder->IsSizeAvailable());
  const Vector<SkISize> expected_desired_sizes = {
      SkISize::Make(16, 16), SkISize::Make(32, 32), SkISize::Make(48, 48),
      SkISize::Make(64, 64)};
  EXPECT_EQ(desired_decoder->GetSupportedDecodeSizes(), expected_desired_sizes);
  EXPECT_EQ(desired_decoder->DecodedSize(), gfx::Size(64, 64));
  ImageFrame* frame = desired_decoder->DecodeFrameBufferAtIndex(0);
  ASSERT_TRUE(frame);
  EXPECT_EQ(frame->GetStatus(), ImageFrame::kFrameComplete);
  EXPECT_EQ(frame->Bitmap().dimensions(), SkISize::Make(64, 64));
}

TEST(JPEGImageDecoderTest, RustDesiredSizeSelectsActualReducedOutput) {
  auto data = ReadFileToSharedBuffer("/fast/replaced/resources/compass.jpg");
  ASSERT_TRUE(data);
  for (int desired : {1, 16, 31, 32, 47, 48, 63, 64, 70, 79, 80, 95, 96, 111,
                      112, 127, 128, 129, 256}) {
    SCOPED_TRACE(desired);
    JpegRustImageDecoder decoder(ImageDecoder::kAlphaNotPremultiplied,
                                 ColorBehavior::kIgnore, cc::AuxImage::kDefault,
                                 ImageDecoder::kNoDecodedImageByteLimit,
                                 gfx::Size(desired, desired));
    decoder.SetData(data.get(), true);
    ASSERT_TRUE(decoder.IsSizeAvailable());
    const int side = 16 * std::clamp(desired / 16, 1, 8);
    EXPECT_EQ(decoder.Size(), gfx::Size(128, 128));
    EXPECT_EQ(decoder.DecodedSize(), gfx::Size(side, side));
    EXPECT_EQ(decoder.GetSupportedDecodeSizes().back(),
              SkISize::Make(side, side));
    ImageFrame* frame = decoder.DecodeFrameBufferAtIndex(0);
    ASSERT_TRUE(frame);
    EXPECT_EQ(frame->GetStatus(), ImageFrame::kFrameComplete);
    EXPECT_EQ(frame->Bitmap().dimensions(), SkISize::Make(side, side));
    EXPECT_FALSE(decoder.Failed());
    if (side < 128) {
      EXPECT_FALSE(decoder.CanDecodeToYUV());
    }
  }
}

TEST(JPEGImageDecoderTest, RustFactoryKeepsPartialMcusAtFullSize) {
  base::test::ScopedFeatureList features(skia::kRustyJpegFeature);
  for (const char* path :
       {"/images/resources/ycbcr-420.jpg", "/images/resources/ycbcr-440.jpg",
        "/images/resources/ycbcr-444.jpg"}) {
    SCOPED_TRACE(path);
    auto data = ReadFileToSharedBuffer(path);
    ASSERT_TRUE(data);
    auto decoder = CreateFactoryJPEGDecoder();
    decoder->SetData(data.get(), true);
    ASSERT_TRUE(decoder->IsSizeAvailable());
    const Vector<SkISize> expected = {SkISize::Make(99, 99)};
    EXPECT_EQ(decoder->GetSupportedDecodeSizes(), expected);
    EXPECT_EQ(decoder->Size(), gfx::Size(99, 99));
    EXPECT_EQ(decoder->DecodedSize(), decoder->Size());
    ImageFrame* frame = decoder->DecodeFrameBufferAtIndex(0);
    ASSERT_TRUE(frame);
    EXPECT_EQ(frame->GetStatus(), ImageFrame::kFrameComplete);
    EXPECT_FALSE(decoder->Failed());
  }
}

TEST(JPEGImageDecoderTest, RustPartialMcusHonorExplicitDesiredSize) {
  auto data = ReadFileToSharedBuffer("/images/resources/ycbcr-420.jpg");
  ASSERT_TRUE(data);
  JpegRustImageDecoder decoder(ImageDecoder::kAlphaNotPremultiplied,
                               ColorBehavior::kIgnore, cc::AuxImage::kDefault,
                               ImageDecoder::kNoDecodedImageByteLimit,
                               gfx::Size(50, 50));
  decoder.SetData(data.get(), true);
  ASSERT_TRUE(decoder.IsSizeAvailable());
  EXPECT_EQ(decoder.Size(), gfx::Size(99, 99));
  EXPECT_EQ(decoder.DecodedSize(), gfx::Size(50, 50));
  EXPECT_FALSE(decoder.CanDecodeToYUV());
  ImageFrame* frame = decoder.DecodeFrameBufferAtIndex(0);
  ASSERT_TRUE(frame);
  EXPECT_EQ(frame->GetStatus(), ImageFrame::kFrameComplete);
  EXPECT_EQ(frame->Bitmap().dimensions(), SkISize::Make(50, 50));
  EXPECT_FALSE(decoder.Failed());
}

TEST(JPEGImageDecoderTest, RustFinalPackedProgressivePixelsMatchNative) {
  auto data = ReadFileToSharedBuffer(
      "/images/resources/non-interleaved_progressive.jpg");
  ASSERT_TRUE(data);
  auto native = CreateCppJPEGDecoder();
  native->SetData(data.get(), true);
  ASSERT_TRUE(native->IsSizeAvailable());
  ImageFrame* expected = native->DecodeFrameBufferAtIndex(0);
  ASSERT_TRUE(expected);
  ASSERT_EQ(expected->GetStatus(), ImageFrame::kFramePartial);

  for (bool grow_first : {false, true}) {
    SCOPED_TRACE(grow_first);
    auto rust = CreateRustJPEGDecoder();
    if (grow_first) {
      const Vector<char> bytes = data->CopyAs<Vector<char>>();
      rust->SetData(
          SharedBuffer::Create(base::span(bytes).first(bytes.size() / 2)),
          false);
      ASSERT_TRUE(rust->IsSizeAvailable());
      rust->DecodeFrameBufferAtIndex(0);
      EXPECT_FALSE(rust->Failed());
      rust->SetData(scoped_refptr<SegmentReader>(), false);
      rust->SetData(data.get(), false);
      rust->DecodeFrameBufferAtIndex(0);
      EXPECT_FALSE(rust->Failed());
      rust->SetData(scoped_refptr<SegmentReader>(), false);
    }
    auto final_reader = base::MakeRefCounted<SnapshotCountingReader>(
        SegmentReader::CreateFromSharedBuffer(data));
    rust->SetData(final_reader, true);
    ASSERT_TRUE(rust->IsSizeAvailable());
    const unsigned snapshots_before_decode = final_reader->snapshot_count();
    ImageFrame* actual = rust->DecodeFrameBufferAtIndex(0);
    ASSERT_TRUE(actual);
    ASSERT_EQ(actual->GetStatus(), ImageFrame::kFramePartial);
    ASSERT_EQ(actual->Bitmap().dimensions(), expected->Bitmap().dimensions());
    for (int y = 0; y < actual->Bitmap().height(); ++y) {
      for (int x = 0; x < actual->Bitmap().width(); ++x) {
        ASSERT_EQ(actual->Bitmap().getColor(x, y),
                  expected->Bitmap().getColor(x, y))
            << "x=" << x << " y=" << y;
      }
    }
    EXPECT_EQ(rust->Failed(), native->Failed());
    EXPECT_EQ(final_reader->snapshot_count(), snapshots_before_decode);
    rust->DecodeFrameBufferAtIndex(0);
    EXPECT_EQ(final_reader->snapshot_count(), snapshots_before_decode);
  }
}

TEST(JPEGImageDecoderTest, RustFinalInputMatchesOneShotAfterReaderDetach) {
  base::test::ScopedFeatureList features(skia::kRustyJpegFeature);
  for (const char* path : {"/images/jpeg-suite/baseline/"
                           "32x32x8_ycbcr_2x2_1x1_1x1_interleaved.jpg",
                           "/images/resources/ycbcr-420-progressive.jpg"}) {
    SCOPED_TRACE(path);
    for (bool truncate : {false, true}) {
      SCOPED_TRACE(truncate);
      Vector<char> bytes = ReadFile(path);
      ASSERT_GT(bytes.size(), 2u);
      ASSERT_EQ(static_cast<uint8_t>(bytes[bytes.size() - 2]), 0xff);
      ASSERT_EQ(static_cast<uint8_t>(bytes.back()), 0xd9);
      if (truncate) {
        bytes.resize(bytes.size() - 2);
      }
      auto data = SharedBuffer::Create(bytes);
      for (wtf_size_t budget :
           {ImageDecoder::kNoDecodedImageByteLimit, wtf_size_t{16 * 16 * 4}}) {
        SCOPED_TRACE(budget);
        for (const gfx::Size& desired : {gfx::Size(), gfx::Size(16, 16)}) {
          SCOPED_TRACE(desired.ToString());
          for (bool use_factory : {false, true}) {
            SCOPED_TRACE(use_factory);
            auto create_decoder = [&]() -> std::unique_ptr<ImageDecoder> {
              if (use_factory) {
                return CreateJpegImageDecoder(
                    ImageDecoder::kAlphaNotPremultiplied,
                    ColorBehavior::kTransformToSRGB, cc::AuxImage::kDefault,
                    budget, desired);
              }
              return std::make_unique<JpegRustImageDecoder>(
                  ImageDecoder::kAlphaNotPremultiplied,
                  ColorBehavior::kTransformToSRGB, cc::AuxImage::kDefault,
                  budget, desired);
            };
            auto reference = create_decoder();
            reference->SetData(data.get(), true);
            auto* expected = reference->DecodeFrameBufferAtIndex(0);
            ASSERT_TRUE(expected);

            auto decoder = create_decoder();
            decoder->SetData(
                SharedBuffer::Create(base::span(bytes).first(bytes.size() / 2)),
                false);
            ASSERT_TRUE(decoder->IsSizeAvailable());
            decoder->DecodeFrameBufferAtIndex(0);
            ASSERT_FALSE(decoder->Failed());
            decoder->SetData(scoped_refptr<SegmentReader>(), false);
            auto final_reader = base::MakeRefCounted<SnapshotCountingReader>(
                SegmentReader::CreateFromSharedBuffer(data));
            decoder->SetData(final_reader, true);
            // Receiving the last chunk must not replay or snapshot the input.
            EXPECT_EQ(final_reader->snapshot_count(), 0u);
            auto* frame = decoder->DecodeFrameBufferAtIndex(0);
            ASSERT_TRUE(frame);
            EXPECT_EQ(frame->GetStatus(), expected->GetStatus());
            EXPECT_EQ(decoder->Failed(), reference->Failed());
            EXPECT_EQ(decoder->DecodedSize(), reference->DecodedSize());
            ASSERT_EQ(frame->Bitmap().dimensions(),
                      expected->Bitmap().dimensions());
            EXPECT_EQ(HashBitmap(frame->Bitmap()),
                      HashBitmap(expected->Bitmap()));
            if (!truncate) {
              EXPECT_EQ(frame->GetStatus(), ImageFrame::kFrameComplete);
              EXPECT_FALSE(decoder->Failed());
            }
            EXPECT_EQ(final_reader->snapshot_count(), 0u);
            const unsigned snapshots_after_decode =
                final_reader->snapshot_count();
            decoder->DecodeFrameBufferAtIndex(0);
            EXPECT_EQ(final_reader->snapshot_count(), snapshots_after_decode);
            EXPECT_EQ(HashBitmap(frame->Bitmap()),
                      HashBitmap(expected->Bitmap()));
          }
        }
      }
    }
  }
}

TEST(JPEGImageDecoderTest,
     RustBufferedSequentialKeepsCorruptFramesUnpublished) {
  for (const char* path :
       {"/images/resources/12-55.jpg", "/images/resources/23-55.jpg",
        "/images/resources/182.jpg"}) {
    SCOPED_TRACE(path);
    auto data = ReadFileToSharedBuffer(path);
    ASSERT_TRUE(data);
    auto native = CreateCppJPEGDecoder();
    auto rust = CreateRustJPEGDecoder();
    native->SetData(data.get(), true);
    rust->SetData(data.get(), true);
    ASSERT_TRUE(native->IsSizeAvailable());
    ASSERT_TRUE(rust->IsSizeAvailable());
    ImageFrame* expected = native->DecodeFrameBufferAtIndex(0);
    ImageFrame* actual = rust->DecodeFrameBufferAtIndex(0);
    ASSERT_TRUE(expected);
    ASSERT_TRUE(actual);
    EXPECT_TRUE(native->Failed());
    EXPECT_TRUE(rust->Failed());
    EXPECT_EQ(expected->GetStatus(), ImageFrame::kFrameEmpty);
    ASSERT_EQ(actual->GetStatus(), ImageFrame::kFramePartial);
    ASSERT_EQ(actual->Bitmap().dimensions(), SkISize::Make(32, 29));
    for (int y = 0; y < actual->Bitmap().height(); ++y) {
      for (int x = 0; x < actual->Bitmap().width(); ++x) {
        ASSERT_EQ(actual->Bitmap().getColor(x, y), SK_ColorTRANSPARENT)
            << "x=" << x << " y=" << y;
      }
    }
  }
}

TEST(JPEGImageDecoderTest, RustScaledPixelsMatchNativeWithoutTolerance) {
  const struct {
    const char* path;
    int side;
  } cases[] = {
      {"/fast/replaced/resources/compass.jpg", 128},
      {"/images/resources/red-at-12-oclock-with-color-profile.jpg", 800},
  };
  for (const auto& test : cases) {
    SCOPED_TRACE(test.path);
    auto data = ReadFileToSharedBuffer(test.path);
    ASSERT_TRUE(data);
    for (int numerator = 1; numerator < 8; ++numerator) {
      SCOPED_TRACE(numerator);
      const gfx::Size desired(test.side * numerator / 8,
                              test.side * numerator / 8);
      auto native =
          CreateJPEGDecoder(ImageDecoder::kNoDecodedImageByteLimit, desired);
      JpegRustImageDecoder rust(
          ImageDecoder::kAlphaNotPremultiplied, ColorBehavior::kTransformToSRGB,
          cc::AuxImage::kDefault, ImageDecoder::kNoDecodedImageByteLimit,
          desired);
      native->SetData(data.get(), true);
      rust.SetData(data.get(), true);
      ASSERT_TRUE(native->IsSizeAvailable());
      ASSERT_TRUE(rust.IsSizeAvailable());
      ImageFrame* expected = native->DecodeFrameBufferAtIndex(0);
      ImageFrame* actual = rust.DecodeFrameBufferAtIndex(0);
      ASSERT_TRUE(expected);
      ASSERT_TRUE(actual);
      ASSERT_EQ(expected->GetStatus(), ImageFrame::kFrameComplete);
      ASSERT_EQ(actual->GetStatus(), ImageFrame::kFrameComplete);
      ASSERT_EQ(actual->Bitmap().dimensions(), expected->Bitmap().dimensions());
      for (int y = 0; y < desired.height(); ++y) {
        for (int x = 0; x < desired.width(); ++x) {
          EXPECT_EQ(actual->Bitmap().getColor(x, y),
                    expected->Bitmap().getColor(x, y));
        }
      }
    }
  }
}

TEST(JPEGImageDecoderTest, TooBigDesiredSize) {
  std::unique_ptr<ImageDecoder> decoder = CreateJPEGDecoder(
      ImageDecoder::kNoDecodedImageByteLimit, gfx::Size(100000, 100000));
  EXPECT_TRUE(decoder->Failed());
}

// Regression test for crbug.com/500104917.
TEST(JPEGImageDecoderTest, DesiredScaleNumeratorPrecision) {
  // 16777216 = 2^24. Single-precision float can represent integers exactly
  // up to this value. 16777217 is rounded to 16777216.0f.
  wtf_size_t max_decoded_bytes = 16777216;
  wtf_size_t original_bytes = 16777217;
  unsigned scale_denominator = 8;

  // With float:
  // floor(sqrt(16777216.0f / 16777216.0f) * 8) = 8
  // With double:
  // floor(sqrt(16777216.0 / 16777217.0) * 8) = 7
  auto numerator = JPEGImageDecoder::DesiredScaleNumerator(
      max_decoded_bytes, original_bytes, scale_denominator);
  EXPECT_EQ(numerator, 7u);
}

struct ColorSpaceTestParam {
  std::string file;
  bool expected_success = false;
  bool expect_yuv_decoding = false;
  gfx::Size expected_uv_size;
};

void PrintTo(const ColorSpaceTestParam& param, std::ostream* os) {
  *os << "{\"" << param.file << "\", " << param.expected_success << ","
      << param.expected_uv_size.ToString() << "," << param.expect_yuv_decoding
      << "}";
}

class ColorSpaceTest : public ::testing::TestWithParam<ColorSpaceTestParam> {};

// Tests YUV decoding path with different color encodings (and chroma
// subsamplings if applicable).
TEST_P(ColorSpaceTest, YuvDecode) {
  // Test only successful decoding
  if (!GetParam().expected_success) {
    return;
  }

  if (GetParam().expect_yuv_decoding) {
    const auto jpeg_file = ("/images/resources/" + GetParam().file);
    ReadYUV(kLargeEnoughSize, jpeg_file.c_str(), gfx::Size(64, 64),
            GetParam().expected_uv_size,
            /*expect_decoding_failure=*/false);
  }
}

// Tests RGB decoding path with different color encodings (and chroma
// subsamplings if applicable).
TEST_P(ColorSpaceTest, RgbDecode) {
  // Test only successful decoding
  if (!GetParam().expected_success) {
    return;
  }

  if (!GetParam().expect_yuv_decoding) {
    const auto jpeg_file = ("/images/resources/" + GetParam().file);
    scoped_refptr<SharedBuffer> data =
        ReadFileToSharedBuffer(jpeg_file.c_str());
    ASSERT_TRUE(data);

    std::unique_ptr<ImageDecoder> decoder = CreateJPEGDecoder(kLargeEnoughSize);
    decoder->SetData(data.get(), true);

    gfx::Size size = decoder->DecodedSize();
    EXPECT_EQ(gfx::Size(64, 64), size);
    ASSERT_FALSE(decoder->CanDecodeToYUV());

    const ImageFrame* frame = decoder->DecodeFrameBufferAtIndex(0);
    ASSERT_TRUE(frame);
    EXPECT_EQ(frame->GetStatus(), ImageFrame::kFrameComplete);
    EXPECT_FALSE(decoder->Failed());
    return;
  }
}

const ColorSpaceTest::ParamType kColorSpaceTestParams[] = {
    {"cs-uma-grayscale.jpg", true},
    {"cs-uma-rgb.jpg", true},
    // Each component is in a separate scan. Should not make a difference.
    {"cs-uma-rgb-non-interleaved.jpg", true},
    {"cs-uma-cmyk.jpg", true},
    // 4 components/no markers, so we expect libjpeg_turbo to guess CMYK.
    {"cs-uma-cmyk-no-jfif-or-adobe-markers.jpg", true},
    // 4 components are not legal in JFIF, but we expect libjpeg_turbo to guess
    // CMYK.
    {"cs-uma-cmyk-jfif-marker.jpg", true},
    {"cs-uma-ycck.jpg", true},
    // Contains CMYK data but uses a bad Adobe color transform, so libjpeg_turbo
    // will guess YCCK.
    {"cs-uma-cmyk-unknown-transform.jpg", true},
    {"cs-uma-ycbcr-410.jpg", true, false},
    {"cs-uma-ycbcr-411.jpg", true, false},
    {"cs-uma-ycbcr-420.jpg", true, true, gfx::Size(32, 32)},
    // Each component is in a separate scan. Should not make a difference.
    {"cs-uma-ycbcr-420-non-interleaved.jpg", true, true, gfx::Size(32, 32)},
    // 3 components/both JFIF and Adobe markers, so we expect libjpeg_turbo to
    // guess YCbCr.
    {"cs-uma-ycbcr-420-both-jfif-adobe.jpg", true, true, gfx::Size(32, 32)},
    {"cs-uma-ycbcr-422.jpg", true, true, gfx::Size(32, 64)},
    {"cs-uma-ycbcr-440.jpg", true, false},
    {"cs-uma-ycbcr-444.jpg", true, true, gfx::Size(64, 64)},
    // Contains RGB data but uses a bad Adobe color transform, so libjpeg_turbo
    // will guess YCbCr.
    {"cs-uma-rgb-unknown-transform.jpg", true, true, gfx::Size(64, 64)},
    {"cs-uma-ycbcr-other.jpg", true, false},
    // Contains only 2 components. We expect the decode to fail and not produce
    // any samples.
    {"cs-uma-two-channels-jfif-marker.jpg", false}};

INSTANTIATE_TEST_SUITE_P(JPEGImageDecoderTest,
                         ColorSpaceTest,
                         ::testing::ValuesIn(kColorSpaceTestParams));

TEST(JPEGImageDecoderTest, PartialDataWithoutSize) {
  const char* jpeg_file = "/images/resources/gracehopper.jpg";
  Vector<char> full_data = ReadFile(jpeg_file);

  constexpr size_t kDataLengthWithoutSize = 4;
  ASSERT_LT(kDataLengthWithoutSize, full_data.size());
  scoped_refptr<SharedBuffer> partial_data =
      SharedBuffer::Create(base::span(full_data).first(kDataLengthWithoutSize));

  std::unique_ptr<ImageDecoder> decoder = CreateJPEGDecoder();
  decoder->SetData(partial_data.get(), false);
  EXPECT_FALSE(decoder->IsSizeAvailable());
  EXPECT_FALSE(decoder->Failed());
  decoder->SetData(SharedBuffer::Create(std::move(full_data)), true);
  EXPECT_TRUE(decoder->IsSizeAvailable());
  EXPECT_FALSE(decoder->Failed());
}

TEST(JPEGImageDecoderTest, PartialRgbDecodeBlocksYuvDecoding) {
  const char* jpeg_file = "/images/resources/non-interleaved_progressive.jpg";
  Vector<char> full_data = ReadFile(jpeg_file);

  {
    auto yuv_decoder = CreateJPEGDecoder();
    yuv_decoder->SetData(SharedBuffer::Create(full_data), true);
    EXPECT_TRUE(yuv_decoder->IsSizeAvailable());
    EXPECT_FALSE(yuv_decoder->Failed());
    EXPECT_TRUE(yuv_decoder->CanDecodeToYUV());
  }

  const size_t kJustEnoughDataToStartHeaderParsing = (full_data.size() + 1) / 2;
  auto partial_data = SharedBuffer::Create(
      base::span(full_data).first(kJustEnoughDataToStartHeaderParsing));
  ASSERT_TRUE(partial_data);

  auto decoder = CreateJPEGDecoder();
  decoder->SetData(partial_data.get(), false);
  EXPECT_TRUE(decoder->IsSizeAvailable());
  EXPECT_FALSE(decoder->Failed());
  EXPECT_FALSE(decoder->CanDecodeToYUV());

  const ImageFrame* frame = decoder->DecodeFrameBufferAtIndex(0);
  ASSERT_TRUE(frame);
  EXPECT_NE(frame->GetStatus(), ImageFrame::kFrameComplete);
  decoder->SetData(SharedBuffer::Create(std::move(full_data)), true);
  EXPECT_FALSE(decoder->CanDecodeToYUV());
}

class RustJPEGYuvTest : public testing::TestWithParam<const char*> {};

TEST_P(RustJPEGYuvTest, DecodesSegmentedInputWithoutSnapshot) {
  for (bool truncate : {false, true}) {
    SCOPED_TRACE(truncate);
    Vector<char> bytes = ReadFile(GetParam());
    ASSERT_GT(bytes.size(), 2u);
    ASSERT_EQ(static_cast<uint8_t>(bytes[bytes.size() - 2]), 0xff);
    ASSERT_EQ(static_cast<uint8_t>(bytes.back()), 0xd9);
    if (truncate) {
      bytes.resize(bytes.size() - 2);
    }
    for (bool grow_first : {false, true}) {
      SCOPED_TRACE(grow_first);
      const size_t prefix_size = grow_first ? bytes.size() / 2 : bytes.size();
      auto data = SharedBuffer::Create(base::span(bytes).first(prefix_size));
      auto reader = base::MakeRefCounted<SnapshotCountingReader>(
          SegmentReader::CreateFromSharedBuffer(data), 17);
      auto decoder = CreateRustJPEGDecoder();
      if (grow_first) {
        decoder->SetData(reader, false);
        ASSERT_TRUE(decoder->IsSizeAvailable());
        EXPECT_FALSE(decoder->CanDecodeToYUV());
        data->Append(base::span(bytes).subspan(prefix_size));
      }
      decoder->SetData(reader, true);
      ASSERT_TRUE(decoder->IsSizeAvailable());
      ASSERT_TRUE(decoder->CanDecodeToYUV());
      const unsigned snapshots_before_decode = reader->snapshot_count();

      // Preserve the immutable-data entry point's handling of truncated scans,
      // including baseline inputs that it cannot finish without EOI.
      SkCodec::Result reference_result;
      auto reference = SkJpegRustDecoder::Decode(
          SkData::MakeWithCopy(bytes.data(), bytes.size()), &reference_result);
      ASSERT_TRUE(reference);
      SkYUVAPixmapInfo reference_info;
      ASSERT_TRUE(reference->queryYUVAInfo(
          SkYUVAPixmapInfo::SupportedDataTypes::All(), &reference_info));
      std::array<Vector<uint8_t>, cc::kNumYUVPlanes> storage;
      std::array<Vector<uint8_t>, cc::kNumYUVPlanes> expected;
      std::array<SkPixmap, cc::kNumYUVPlanes> reference_pixmaps;
      ImagePlanes::PlaneBuffers planes;
      std::array<wtf_size_t, cc::kNumYUVPlanes> strides;
      constexpr uint8_t kPadding = 0xa5;
      for (int plane = 0; plane < cc::kNumYUVPlanes; ++plane) {
        const auto index = static_cast<cc::YUVIndex>(plane);
        const gfx::Size size = decoder->DecodedYUVSize(index);
        strides[plane] = decoder->DecodedYUVWidthBytes(index) + 7;
        storage[plane] =
            Vector<uint8_t>(strides[plane] * size.height(), kPadding);
        planes[plane] = {storage[plane].data(), strides[plane]};
        ASSERT_EQ(reference_info.planeInfo(plane).dimensions(),
                  SkISize::Make(size.width(), size.height()));
        expected[plane] = storage[plane];
        reference_pixmaps[plane] =
            SkPixmap(reference_info.planeInfo(plane), expected[plane].data(),
                     strides[plane]);
      }
      const auto reference_planes = SkYUVAPixmaps::FromExternalPixmaps(
          reference_info.yuvaInfo(), reference_pixmaps.data());
      ASSERT_TRUE(reference_planes.isValid());
      reference_result = reference->getYUVAPlanes(reference_planes);
      const bool expected_success = reference_result == SkCodec::kSuccess;
      if (!truncate) {
        ASSERT_TRUE(expected_success);
      }
      decoder->SetImagePlanes(
          std::make_unique<ImagePlanes>(planes, kR8_unorm_SkColorType));
      for (int attempt = 0; attempt < 2; ++attempt) {
        decoder->DecodeToYUV();
        ASSERT_EQ(decoder->Failed(), !expected_success);
        EXPECT_EQ(decoder->HasDisplayableYUVData(), expected_success);
        EXPECT_EQ(reader->snapshot_count(), snapshots_before_decode);
        for (int plane = 0; plane < cc::kNumYUVPlanes; ++plane) {
          EXPECT_EQ(storage[plane], expected[plane]);
        }
        if (decoder->Failed()) {
          break;
        }
      }
      for (int plane = 0; plane < cc::kNumYUVPlanes; ++plane) {
        const auto index = static_cast<cc::YUVIndex>(plane);
        const gfx::Size size = decoder->DecodedYUVSize(index);
        for (int row = 0; row < size.height(); ++row) {
          for (wtf_size_t column = size.width(); column < strides[plane];
               ++column) {
            ASSERT_EQ(storage[plane][row * strides[plane] + column], kPadding);
          }
        }
      }
    }
  }
}

TEST_P(RustJPEGYuvTest, MatchesLegacyPlanesWithPadding) {
  base::test::ScopedFeatureList features(skia::kRustyJpegFeature);
  auto data = ReadFileToSharedBuffer(GetParam());
  ASSERT_TRUE(data);
  std::array<std::unique_ptr<ImageDecoder>, 2> decoders = {
      CreateCppJPEGDecoder(), CreateFactoryJPEGDecoder()};
  std::array<std::array<Vector<uint8_t>, cc::kNumYUVPlanes>, 2> storage;
  std::array<std::array<wtf_size_t, cc::kNumYUVPlanes>, 2> strides;
  std::array<std::array<gfx::Size, cc::kNumYUVPlanes>, 2> plane_sizes;
  std::array<cc::YUVSubsampling, 2> subsampling;
  constexpr uint8_t kPadding = 0xa5;
  constexpr wtf_size_t kExtraRowBytes = 7;

  for (size_t decoder_index = 0; decoder_index < decoders.size();
       ++decoder_index) {
    SCOPED_TRACE(decoder_index);
    ImageDecoder& decoder = *decoders[decoder_index];
    decoder.SetData(data.get(), true);
    ASSERT_TRUE(decoder.IsSizeAvailable());
    ASSERT_TRUE(decoder.CanDecodeToYUV());
    EXPECT_EQ(decoder.GetYUVBitDepth(), 8u);
    EXPECT_EQ(decoder.GetYUVColorSpace(), kJPEG_Full_SkYUVColorSpace);
    subsampling[decoder_index] = decoder.GetYUVSubsampling();
    ImagePlanes::PlaneBuffers planes;
    for (int plane = 0; plane < cc::kNumYUVPlanes; ++plane) {
      const auto index = static_cast<cc::YUVIndex>(plane);
      const gfx::Size size = decoder.DecodedYUVSize(index);
      plane_sizes[decoder_index][plane] = size;
      strides[decoder_index][plane] =
          decoder.DecodedYUVWidthBytes(index) + kExtraRowBytes;
      storage[decoder_index][plane] = Vector<uint8_t>(
          strides[decoder_index][plane] * size.height(), kPadding);
      planes[plane] = {storage[decoder_index][plane].data(),
                       strides[decoder_index][plane]};
    }
    decoder.SetImagePlanes(
        std::make_unique<ImagePlanes>(planes, kR8_unorm_SkColorType));
    decoder.DecodeToYUV();
    ASSERT_FALSE(decoder.Failed());
    ASSERT_TRUE(decoder.HasDisplayableYUVData());
  }

  EXPECT_EQ(subsampling[0], subsampling[1]);
  for (int plane = 0; plane < cc::kNumYUVPlanes; ++plane) {
    const gfx::Size size = plane_sizes[0][plane];
    ASSERT_EQ(size, plane_sizes[1][plane]);
    for (int row = 0; row < size.height(); ++row) {
      for (int column = 0; column < size.width(); ++column) {
        const uint8_t cpp_sample =
            storage[0][plane][row * strides[0][plane] + column];
        const uint8_t rust_sample =
            storage[1][plane][row * strides[1][plane] + column];
        ASSERT_LE(ChannelDelta(cpp_sample, rust_sample), 2)
            << "plane " << plane << ", row " << row << ", column " << column;
      }
      for (wtf_size_t column = size.width(); column < strides[1][plane];
           ++column) {
        ASSERT_EQ(storage[1][plane][row * strides[1][plane] + column],
                  kPadding);
      }
    }
  }
}

INSTANTIATE_TEST_SUITE_P(
    JPEGImageDecoderTest,
    RustJPEGYuvTest,
    testing::Values(
        "/images/resources/ycbcr-420.jpg",
        "/images/resources/ycbcr-422.jpg",
        "/images/resources/ycbcr-444.jpg",
        "/images/resources/ycbcr-420-progressive.jpg",
        "/images/jpeg-suite/baseline/32x32x8_ycbcr_2x2_1x1_1x1.jpg",
        "/external/wpt/webcodecs/four-colors-limited-range-420-8bpc.jpg"));

TEST(JPEGImageDecoderTest, RustYuvDecodesDcOnlyProgressive) {
  // libjpeg's block smoothing synthesizes AC detail for this DC-only image.
  ReadYUV(CreateRustJPEGDecoder(),
          "/images/resources/cs-uma-ycbcr-420-non-interleaved.jpg",
          gfx::Size(64, 64), gfx::Size(32, 32));
}

TEST(JPEGImageDecoderTest, RustYuvRequiresCompleteData) {
  auto data = ReadFileToSharedBuffer("/images/resources/ycbcr-420.jpg");
  ASSERT_TRUE(data);
  auto decoder = CreateRustJPEGDecoder();
  decoder->SetData(data.get(), false);
  ASSERT_TRUE(decoder->IsSizeAvailable());
  EXPECT_FALSE(decoder->CanDecodeToYUV());
  EXPECT_EQ(decoder->FrameCount(), 1u);
  decoder->SetData(data.get(), true);
  EXPECT_TRUE(decoder->CanDecodeToYUV());
}

TEST(JPEGImageDecoderTest, RustYuvDoesNotDisturbPartialRgbDecode) {
  const char* path = "/images/resources/ycbcr-420-progressive.jpg";
  Vector<char> data = ReadFile(path);
  ASSERT_FALSE(data.empty());
  auto partial_data =
      SharedBuffer::Create(base::span(data).first((data.size() + 1) / 2));
  auto decoder = CreateRustJPEGDecoder();
  decoder->SetData(partial_data.get(), false);
  ASSERT_TRUE(decoder->IsSizeAvailable());
  ASSERT_FALSE(decoder->CanDecodeToYUV());
  const auto* partial_frame = decoder->DecodeFrameBufferAtIndex(0);
  ASSERT_TRUE(partial_frame);
  ASSERT_NE(partial_frame->GetStatus(), ImageFrame::kFrameComplete);
  decoder->SetData(SharedBuffer::Create(std::move(data)), true);
  ASSERT_TRUE(decoder->CanDecodeToYUV());
  ASSERT_NO_FATAL_FAILURE(ReadYUV(decoder.get(), path,
                                  decoder->DecodedYUVSize(cc::YUVIndex::kY),
                                  decoder->DecodedYUVSize(cc::YUVIndex::kU)));
  const auto* frame = decoder->DecodeFrameBufferAtIndex(0);
  ASSERT_TRUE(frame);
  ASSERT_EQ(frame->GetStatus(), ImageFrame::kFrameComplete);
  EXPECT_FALSE(decoder->Failed());

  auto reference = CreateRustJPEGDecoder();
  reference->SetData(ReadFileToSharedBuffer(path), true);
  const auto* expected = reference->DecodeFrameBufferAtIndex(0);
  ASSERT_TRUE(expected);
  ASSERT_EQ(expected->GetStatus(), ImageFrame::kFrameComplete);
  ASSERT_EQ(frame->Bitmap().dimensions(), expected->Bitmap().dimensions());
  for (int row = 0; row < frame->Bitmap().height(); ++row) {
    for (int column = 0; column < frame->Bitmap().width(); ++column) {
      ASSERT_EQ(frame->Bitmap().getColor(column, row),
                expected->Bitmap().getColor(column, row))
          << "row " << row << ", column " << column;
    }
  }
}

TEST(JPEGImageDecoderTest, RustYuvPreservesCachedRgbPixels) {
  const char* path = "/images/resources/ycbcr-420.jpg";
  auto data = ReadFileToSharedBuffer(path);
  ASSERT_TRUE(data);
  auto decoder = CreateRustJPEGDecoder();
  decoder->SetData(data.get(), true);
  ASSERT_TRUE(decoder->CanDecodeToYUV());
  const auto* frame = decoder->DecodeFrameBufferAtIndex(0);
  ASSERT_TRUE(frame);
  ASSERT_EQ(frame->GetStatus(), ImageFrame::kFrameComplete);
  Vector<uint32_t> expected;
  for (int row = 0; row < frame->Bitmap().height(); ++row) {
    for (int column = 0; column < frame->Bitmap().width(); ++column) {
      expected.push_back(frame->Bitmap().getColor(column, row));
    }
  }
  const void* pixels = frame->Bitmap().getPixels();
  decoder->ClearCacheExceptFrame(kNotFound);
  decoder->SetData(data.get(), true);
  ASSERT_TRUE(decoder->CanDecodeToYUV());
  ASSERT_NO_FATAL_FAILURE(ReadYUV(decoder.get(), path,
                                  decoder->DecodedYUVSize(cc::YUVIndex::kY),
                                  decoder->DecodedYUVSize(cc::YUVIndex::kU)));
  frame = decoder->DecodeFrameBufferAtIndex(0);
  ASSERT_TRUE(frame);
  ASSERT_EQ(frame->GetStatus(), ImageFrame::kFrameComplete);
  EXPECT_EQ(frame->Bitmap().getPixels(), pixels);
  EXPECT_FALSE(decoder->Failed());
  wtf_size_t offset = 0;
  for (int row = 0; row < frame->Bitmap().height(); ++row) {
    for (int column = 0; column < frame->Bitmap().width(); ++column) {
      ASSERT_EQ(frame->Bitmap().getColor(column, row), expected[offset++])
          << "row " << row << ", column " << column;
    }
  }
}

TEST(JPEGImageDecoderTest, RustYuvRejectsUnsupportedColorAndSubsampling) {
  for (const char* path : {
           "/images/resources/cs-uma-grayscale.jpg",
           "/images/resources/cs-uma-rgb.jpg",
           "/images/resources/cs-uma-cmyk.jpg",
           "/images/resources/cs-uma-ycbcr-410.jpg",
           "/images/resources/cs-uma-ycbcr-411.jpg",
           "/images/resources/cs-uma-ycbcr-440.jpg",
           "/images/resources/ycbcr-420-custom-color-profile.jpg",
       }) {
    SCOPED_TRACE(path);
    auto data = ReadFileToSharedBuffer(path);
    ASSERT_TRUE(data);
    auto decoder = CreateRustJPEGDecoder();
    decoder->SetData(data.get(), true);
    ASSERT_TRUE(decoder->IsSizeAvailable());
    EXPECT_FALSE(decoder->Failed());
    EXPECT_FALSE(decoder->CanDecodeToYUV());
  }
}

TEST(JPEGImageDecoderTest, RustYuvRejectsInvalidStride) {
  auto data = ReadFileToSharedBuffer("/images/resources/ycbcr-420.jpg");
  ASSERT_TRUE(data);
  auto decoder = CreateRustJPEGDecoder();
  decoder->SetData(data.get(), true);
  ASSERT_TRUE(decoder->CanDecodeToYUV());
  std::array<Vector<uint8_t>, cc::kNumYUVPlanes> storage;
  ImagePlanes::PlaneBuffers planes;
  for (int plane = 0; plane < cc::kNumYUVPlanes; ++plane) {
    const auto index = static_cast<cc::YUVIndex>(plane);
    const gfx::Size size = decoder->DecodedYUVSize(index);
    const wtf_size_t stride = size.width() - 1;
    storage[plane] = Vector<uint8_t>(stride * size.height(), 0);
    planes[plane] = {storage[plane].data(), stride};
  }
  decoder->SetImagePlanes(
      std::make_unique<ImagePlanes>(planes, kR8_unorm_SkColorType));
  decoder->DecodeToYUV();
  EXPECT_TRUE(decoder->Failed());
  EXPECT_FALSE(decoder->CanDecodeToYUV());
  EXPECT_FALSE(decoder->HasDisplayableYUVData());
}

TEST(JPEGImageDecoderTest, RustYuvDisplaysTruncatedProgressiveInput) {
  struct TestCase {
    const char* path;
    gfx::Size y_size;
    gfx::Size uv_size;
  };
  for (const auto& test : {
           TestCase{"/images/resources/missing-eoi.jpg", gfx::Size(1599, 899),
                    gfx::Size(800, 450)},
           TestCase{"/images/resources/half_scan.jpg", gfx::Size(750, 550),
                    gfx::Size(750, 550)},
           TestCase{"/images/resources/half_scan-2.jpg", gfx::Size(720, 540),
                    gfx::Size(720, 540)},
           TestCase{"/images/resources/non-interleaved_progressive.jpg",
                    gfx::Size(640, 480), gfx::Size(640, 480)},
       }) {
    SCOPED_TRACE(test.path);
    ReadYUV(CreateRustJPEGDecoder(), test.path, test.y_size, test.uv_size);
  }
}

TEST(JPEGImageDecoderTest, RustYuvDoesNotPublishUnseenColorComponents) {
  auto data = ReadFileToSharedBuffer(
      "/images/resources/non-interleaved_progressive-1.jpg");
  ASSERT_TRUE(data);
  auto decoder = CreateRustJPEGDecoder();
  decoder->SetData(data.get(), true);
  ASSERT_TRUE(decoder->CanDecodeToYUV());
  std::array<Vector<uint8_t>, cc::kNumYUVPlanes> storage;
  ImagePlanes::PlaneBuffers planes;
  constexpr uint8_t kSentinel = 0xa5;
  for (int plane = 0; plane < cc::kNumYUVPlanes; ++plane) {
    const auto index = static_cast<cc::YUVIndex>(plane);
    const gfx::Size size = decoder->DecodedYUVSize(index);
    const wtf_size_t stride = decoder->DecodedYUVWidthBytes(index);
    storage[plane] = Vector<uint8_t>(stride * size.height(), kSentinel);
    planes[plane] = {storage[plane].data(), stride};
  }
  decoder->SetImagePlanes(
      std::make_unique<ImagePlanes>(planes, kR8_unorm_SkColorType));
  decoder->DecodeToYUV();
  EXPECT_TRUE(decoder->Failed());
  EXPECT_FALSE(decoder->HasDisplayableYUVData());
  for (const auto& plane : storage) {
    EXPECT_TRUE(std::ranges::all_of(
        plane, [](uint8_t value) { return value == kSentinel; }));
  }
}

TEST(JPEGImageDecoderTest, RustYuvPreservesExifOrientation) {
  constexpr char kPath[] =
      "/external/wpt/webcodecs/four-colors-limited-range-420-8bpc.jpg";
  const gfx::Size coded_size(320, 240);
  const gfx::Size chroma_size(160, 120);
  std::array<Vector<uint8_t>, cc::kNumYUVPlanes> expected_planes;
  uint32_t expected_rgb_hash = 0;
  for (int orientation = 1; orientation <= 8; ++orientation) {
    SCOPED_TRACE(orientation);
    Vector<char> data = ReadFile(kPath);
    ASSERT_GT(data.size(), 0x31u);
    ASSERT_EQ(data[0x31], 1);
    data[0x31] = orientation;
    auto decoder = CreateRustJPEGDecoder();
    decoder->SetData(SharedBuffer::Create(std::move(data)), true);
    ASSERT_TRUE(decoder->IsSizeAvailable());
    ASSERT_EQ(decoder->Size(), coded_size);
    EXPECT_EQ(decoder->Orientation(),
              static_cast<ImageOrientationEnum>(orientation));
    ASSERT_TRUE(decoder->CanDecodeToYUV());
    std::array<Vector<uint8_t>, cc::kNumYUVPlanes> storage;
    ImagePlanes::PlaneBuffers planes;
    for (int plane = 0; plane < cc::kNumYUVPlanes; ++plane) {
      const auto index = static_cast<cc::YUVIndex>(plane);
      const gfx::Size size = decoder->DecodedYUVSize(index);
      EXPECT_EQ(size, plane == 0 ? coded_size : chroma_size);
      const wtf_size_t stride = decoder->DecodedYUVWidthBytes(index);
      storage[plane] = Vector<uint8_t>(stride * size.height(), 0);
      planes[plane] = {storage[plane].data(), stride};
    }
    decoder->SetImagePlanes(
        std::make_unique<ImagePlanes>(planes, kR8_unorm_SkColorType));
    decoder->DecodeToYUV();
    ASSERT_FALSE(decoder->Failed());
    ASSERT_TRUE(decoder->HasDisplayableYUVData());
    for (int plane = 0; plane < cc::kNumYUVPlanes; ++plane) {
      if (orientation == 1) {
        expected_planes[plane] = storage[plane];
      } else {
        EXPECT_EQ(storage[plane], expected_planes[plane]) << "plane " << plane;
      }
    }
    decoder->SetImagePlanes(nullptr);
    const auto* frame = decoder->DecodeFrameBufferAtIndex(0);
    ASSERT_TRUE(frame);
    EXPECT_EQ(frame->GetStatus(), ImageFrame::kFrameComplete);
    EXPECT_EQ(frame->Bitmap().width(), coded_size.width());
    EXPECT_EQ(frame->Bitmap().height(), coded_size.height());
    if (orientation == 1) {
      expected_rgb_hash = HashBitmap(frame->Bitmap());
    } else {
      EXPECT_EQ(expected_rgb_hash, HashBitmap(frame->Bitmap()));
    }
    EXPECT_FALSE(decoder->Failed());
    EXPECT_EQ(decoder->Orientation(),
              static_cast<ImageOrientationEnum>(orientation));
  }
}

TEST(JPEGImageDecoderTest, Gainmap) {
  const char* jpeg_file = "/images/resources/gainmap-trattore0.jpg";
  scoped_refptr<SharedBuffer> full_data = ReadFileToSharedBuffer(jpeg_file);
  ASSERT_TRUE(full_data);
  for (bool use_rust : {false, true}) {
    SCOPED_TRACE(use_rust);
    base::test::ScopedFeatureList features;
    features.InitWithFeatureState(skia::kRustyJpegFeature, use_rust);
    auto base_decoder = CreateFactoryJPEGDecoder();
    base_decoder->SetData(full_data.get(), true);
    ASSERT_TRUE(base_decoder->IsSizeAvailable());
    EXPECT_EQ(gfx::Size(134, 100), base_decoder->DecodedSize());
    SkGainmapInfo gainmap_info;
    scoped_refptr<SegmentReader> gainmap_data;
    ASSERT_TRUE(
        base_decoder->GetGainmapInfoAndData(gainmap_info, gainmap_data));
    EXPECT_NEAR(gainmap_info.fDisplayRatioHdr, 2.718f, 1.0e-3f);
    ASSERT_TRUE(gainmap_data);
    EXPECT_EQ(gainmap_data->size(), full_data->size());
    auto* base_frame = base_decoder->DecodeFrameBufferAtIndex(0);
    ASSERT_TRUE(base_frame);
    ASSERT_EQ(base_frame->GetStatus(), ImageFrame::kFrameComplete);

    auto gainmap_decoder = CreateJpegImageDecoder(
        ImageDecoder::kAlphaNotPremultiplied, ColorBehavior::kTransformToSRGB,
        cc::AuxImage::kGainmap, ImageDecoder::kNoDecodedImageByteLimit);
    EXPECT_EQ(gainmap_decoder->GetAuxImage(), cc::AuxImage::kGainmap);
    gainmap_decoder->SetData(gainmap_data.get(), true);
    ASSERT_TRUE(gainmap_decoder->IsSizeAvailable());
    EXPECT_EQ(gfx::Size(33, 25), gainmap_decoder->DecodedSize());
    auto* frame = gainmap_decoder->DecodeFrameBufferAtIndex(0);
    ASSERT_TRUE(frame);
    ASSERT_EQ(frame->GetStatus(), ImageFrame::kFrameComplete);
    EXPECT_FALSE(gainmap_decoder->Failed());

    auto encoded_data = gainmap_data->GetAsSkData();
    auto metadata = SkJpegMetadataDecoder::Make(encoded_data);
    ASSERT_TRUE(metadata);
    auto [image, info] = metadata->findGainmapImage(encoded_data);
    ASSERT_TRUE(image);
    auto reference =
        use_rust ? CreateRustJPEGDecoder() : CreateCppJPEGDecoder();
    reference->SetData(SegmentReader::CreateFromSkData(std::move(image)), true);
    auto* expected = reference->DecodeFrameBufferAtIndex(0);
    ASSERT_TRUE(expected);
    ASSERT_EQ(expected->GetStatus(), ImageFrame::kFrameComplete);
    ASSERT_EQ(frame->Bitmap().dimensions(), expected->Bitmap().dimensions());
    EXPECT_EQ(HashBitmap(frame->Bitmap()), HashBitmap(expected->Bitmap()));
  }
}

TEST(JPEGImageDecoderTest, RustGainmapMatchesStandaloneDecode) {
  base::test::ScopedFeatureList features(skia::kRustyJpegFeature);
  auto data = ReadFileToSharedBuffer("/images/resources/gainmap-trattore0.jpg");
  ASSERT_TRUE(data);
  auto encoded_data =
      SegmentReader::CreateFromSharedBuffer(data)->GetAsSkData();
  auto metadata = SkJpegMetadataDecoder::Make(encoded_data);
  ASSERT_TRUE(metadata);
  auto [image, info] = metadata->findGainmapImage(encoded_data);
  ASSERT_TRUE(image);
  auto image_data = SegmentReader::CreateFromSkData(std::move(image));
  for (wtf_size_t budget :
       {wtf_size_t{0}, wtf_size_t{1}, wtf_size_t{16 * 16 * 4},
        ImageDecoder::kNoDecodedImageByteLimit}) {
    SCOPED_TRACE(budget);
    for (const auto& desired :
         {gfx::Size(), gfx::Size(8, 8), gfx::Size(16, 16)}) {
      SCOPED_TRACE(desired.ToString());
      auto reference = std::make_unique<JpegRustImageDecoder>(
          ImageDecoder::kAlphaNotPremultiplied, ColorBehavior::kTransformToSRGB,
          cc::AuxImage::kDefault, budget, desired);
      reference->SetData(image_data, true);
      const bool size_available = reference->IsSizeAvailable();
      std::unique_ptr<ImageDecoder> rust =
          std::make_unique<JpegRustImageDecoder>(
              ImageDecoder::kAlphaNotPremultiplied,
              ColorBehavior::kTransformToSRGB, cc::AuxImage::kGainmap, budget,
              desired);
      auto factory = CreateJpegImageDecoder(
          ImageDecoder::kAlphaNotPremultiplied, ColorBehavior::kTransformToSRGB,
          cc::AuxImage::kGainmap, budget, desired);
      for (ImageDecoder* decoder : {rust.get(), factory.get()}) {
        EXPECT_EQ(decoder->GetAuxImage(), cc::AuxImage::kGainmap);
        decoder->SetData(data.get(), true);
        ASSERT_EQ(decoder->IsSizeAvailable(), size_available);
        EXPECT_EQ(decoder->Failed(), reference->Failed());
        if (!size_available) {
          continue;
        }
        EXPECT_EQ(decoder->Size(), gfx::Size(33, 25));
        EXPECT_EQ(decoder->FrameSizeAtIndex(0), reference->FrameSizeAtIndex(0));
        EXPECT_EQ(decoder->DecodedSize(), reference->DecodedSize());
        EXPECT_EQ(decoder->DensityCorrectedSize(),
                  reference->DensityCorrectedSize());
        EXPECT_EQ(decoder->GetSupportedDecodeSizes(),
                  reference->GetSupportedDecodeSizes());
        EXPECT_EQ(decoder->Orientation(), reference->Orientation());
        EXPECT_EQ(decoder->CanDecodeToYUV(), reference->CanDecodeToYUV());
        auto* expected = reference->DecodeFrameBufferAtIndex(0);
        ASSERT_TRUE(expected);
        ASSERT_EQ(expected->GetStatus(), ImageFrame::kFrameComplete);
        auto* frame = decoder->DecodeFrameBufferAtIndex(0);
        ASSERT_TRUE(frame);
        ASSERT_EQ(frame->GetStatus(), ImageFrame::kFrameComplete);
        EXPECT_FALSE(decoder->Failed());
        ASSERT_EQ(frame->Bitmap().dimensions(),
                  expected->Bitmap().dimensions());
        EXPECT_EQ(HashBitmap(frame->Bitmap()), HashBitmap(expected->Bitmap()));
      }
    }
  }
}

TEST(JPEGImageDecoderTest, RustGainmapWaitsForCompleteInput) {
  base::test::ScopedFeatureList features(skia::kRustyJpegFeature);
  Vector<char> data = ReadFile("/images/resources/gainmap-trattore0.jpg");
  ASSERT_FALSE(data.empty());
  auto decoder = CreateJpegImageDecoder(
      ImageDecoder::kAlphaNotPremultiplied, ColorBehavior::kTransformToSRGB,
      cc::AuxImage::kGainmap, ImageDecoder::kNoDecodedImageByteLimit);
  for (wtf_size_t size :
       {wtf_size_t{1}, data.size() / 2, data.size() - 1, data.size()}) {
    decoder->SetData(SharedBuffer::Create(base::span(data).first(size)), false);
    EXPECT_FALSE(decoder->IsSizeAvailable());
    EXPECT_FALSE(decoder->DecodeFrameBufferAtIndex(0));
    EXPECT_FALSE(decoder->CanDecodeToYUV());
    EXPECT_FALSE(decoder->Failed());
  }
  decoder->SetData(scoped_refptr<SegmentReader>(), false);
  EXPECT_FALSE(decoder->Failed());
  decoder->SetData(SharedBuffer::Create(base::span(data)), true);
  ASSERT_TRUE(decoder->IsSizeAvailable());
  EXPECT_EQ(decoder->DecodedSize(), gfx::Size(33, 25));
  auto* frame = decoder->DecodeFrameBufferAtIndex(0);
  ASSERT_TRUE(frame);
  ASSERT_EQ(frame->GetStatus(), ImageFrame::kFrameComplete);
  const uint32_t expected_hash = HashBitmap(frame->Bitmap());
  decoder->ClearCacheExceptFrame(kNotFound);
  decoder->SetData(scoped_refptr<SegmentReader>(), false);
  EXPECT_FALSE(decoder->CanDecodeToYUV());
  decoder->SetData(SharedBuffer::Create(base::span(data)), false);
  frame = decoder->DecodeFrameBufferAtIndex(0);
  ASSERT_TRUE(frame);
  ASSERT_EQ(frame->GetStatus(), ImageFrame::kFrameComplete);
  EXPECT_EQ(HashBitmap(frame->Bitmap()), expected_hash);
  decoder->ClearCacheExceptFrame(kNotFound);
  decoder->SetData(scoped_refptr<SegmentReader>(), false);
  decoder->SetData(SharedBuffer::Create(std::move(data)), true);
  frame = decoder->DecodeFrameBufferAtIndex(0);
  ASSERT_TRUE(frame);
  ASSERT_EQ(frame->GetStatus(), ImageFrame::kFrameComplete);
  EXPECT_EQ(HashBitmap(frame->Bitmap()), expected_hash);
  EXPECT_FALSE(decoder->Failed());
}

TEST(JPEGImageDecoderTest, RustGainmapDoesNotSnapshotContainer) {
  auto data = ReadFileToSharedBuffer("/images/resources/gainmap-trattore0.jpg");
  ASSERT_TRUE(data);
  auto reader = base::MakeRefCounted<SnapshotCountingReader>(
      SegmentReader::CreateFromSharedBuffer(data), 17);
  auto decoder = CreateRustJPEGDecoder();
  decoder->SetData(reader, true);
  ASSERT_TRUE(decoder->IsSizeAvailable());
  EXPECT_EQ(reader->snapshot_count(), 0u);

  SkGainmapInfo info;
  scoped_refptr<SegmentReader> gainmap_data;
  ASSERT_TRUE(decoder->GetGainmapInfoAndData(info, gainmap_data));
  EXPECT_NEAR(info.fDisplayRatioHdr, 2.718f, 1.0e-3f);
  EXPECT_EQ(gainmap_data.get(), reader.get());
  ASSERT_TRUE(decoder->GetGainmapInfoAndData(info, gainmap_data));
  EXPECT_EQ(reader->snapshot_count(), 0u);

  JpegRustImageDecoder gainmap_decoder(
      ImageDecoder::kAlphaNotPremultiplied, ColorBehavior::kTransformToSRGB,
      cc::AuxImage::kGainmap, ImageDecoder::kNoDecodedImageByteLimit);
  gainmap_decoder.SetData(gainmap_data, true);
  ASSERT_TRUE(gainmap_decoder.IsSizeAvailable());
  EXPECT_EQ(gainmap_decoder.Size(), gfx::Size(33, 25));
  ImageFrame* frame = gainmap_decoder.DecodeFrameBufferAtIndex(0);
  ASSERT_TRUE(frame);
  EXPECT_EQ(frame->GetStatus(), ImageFrame::kFrameComplete);
  EXPECT_FALSE(gainmap_decoder.Failed());
  EXPECT_EQ(reader->snapshot_count(), 0u);

  frame = decoder->DecodeFrameBufferAtIndex(0);
  ASSERT_TRUE(frame);
  EXPECT_EQ(frame->GetStatus(), ImageFrame::kFrameComplete);
  EXPECT_FALSE(decoder->Failed());
  EXPECT_EQ(reader->snapshot_count(), 0u);
}

TEST(JPEGImageDecoderTest, RustGainmapQueryRetriesWithoutSnapshots) {
  const Vector<char> bytes =
      ReadFile("/images/resources/gainmap-trattore0.jpg");
  ASSERT_FALSE(bytes.empty());
  auto reader = base::MakeRefCounted<SnapshotCountingReader>(
      SegmentReader::CreateFromSharedBuffer(
          SharedBuffer::Create(base::span(bytes).first(bytes.size() - 1))),
      17);
  auto decoder = CreateRustJPEGDecoder();
  decoder->SetData(reader, false);
  ASSERT_TRUE(decoder->IsSizeAvailable());

  SkGainmapInfo info;
  info.fDisplayRatioHdr = 123.f;
  scoped_refptr<SegmentReader> gainmap_data = reader;
  EXPECT_FALSE(decoder->GetGainmapInfoAndData(info, gainmap_data));
  EXPECT_EQ(info.fDisplayRatioHdr, 123.f);
  EXPECT_EQ(gainmap_data.get(), reader.get());
  EXPECT_FALSE(decoder->Failed());
  EXPECT_EQ(reader->snapshot_count(), 0u);

  auto complete_reader = base::MakeRefCounted<SnapshotCountingReader>(
      SegmentReader::CreateFromSharedBuffer(
          SharedBuffer::Create(base::span(bytes))),
      17);
  decoder->SetData(complete_reader, true);
  ASSERT_TRUE(decoder->GetGainmapInfoAndData(info, gainmap_data));
  EXPECT_NEAR(info.fDisplayRatioHdr, 2.718f, 1.0e-3f);
  EXPECT_EQ(gainmap_data.get(), complete_reader.get());
  EXPECT_EQ(complete_reader->snapshot_count(), 0u);
}

TEST(JPEGImageDecoderTest, RustGainmapRejectsMissingOrTruncatedImage) {
  base::test::ScopedFeatureList features(skia::kRustyJpegFeature);
  Vector<char> gainmap_data =
      ReadFile("/images/resources/gainmap-trattore0.jpg");
  ASSERT_FALSE(gainmap_data.empty());
  for (const auto& data :
       {SharedBuffer::Create(),
        ReadFileToSharedBuffer("/images/resources/green.jpg"),
        SharedBuffer::Create(base::span(gainmap_data).first<4>()),
        SharedBuffer::Create(
            base::span(gainmap_data).first(gainmap_data.size() / 2))}) {
    ASSERT_TRUE(data);
    std::unique_ptr<ImageDecoder> rust = std::make_unique<JpegRustImageDecoder>(
        ImageDecoder::kAlphaNotPremultiplied, ColorBehavior::kTransformToSRGB,
        cc::AuxImage::kGainmap, ImageDecoder::kNoDecodedImageByteLimit);
    auto factory = CreateJpegImageDecoder(
        ImageDecoder::kAlphaNotPremultiplied, ColorBehavior::kTransformToSRGB,
        cc::AuxImage::kGainmap, ImageDecoder::kNoDecodedImageByteLimit);
    for (ImageDecoder* decoder : {rust.get(), factory.get()}) {
      decoder->SetData(data.get(), true);
      EXPECT_TRUE(decoder->Failed());
      EXPECT_FALSE(decoder->IsSizeAvailable());
      EXPECT_FALSE(decoder->DecodeFrameBufferAtIndex(0));
      EXPECT_FALSE(decoder->CanDecodeToYUV());
    }
  }
}

TEST(JPEGImageDecoderTest, RustMetadataWithoutGainmap) {
  auto decoder = CreateRustJPEGDecoder();
  EXPECT_EQ(String("jpg"), decoder->FilenameExtension());
  EXPECT_EQ(AtomicString("image/jpeg"), decoder->MimeType());

  SkGainmapInfo gainmap_info;
  scoped_refptr<SegmentReader> gainmap_data;
  EXPECT_FALSE(decoder->GetGainmapInfoAndData(gainmap_info, gainmap_data));

  decoder->SetData(SegmentReader::CreateFromROBuffer(nullptr), true);
  EXPECT_FALSE(decoder->GetGainmapInfoAndData(gainmap_info, gainmap_data));

  decoder->SetData(SharedBuffer::Create(), true);
  EXPECT_FALSE(decoder->GetGainmapInfoAndData(gainmap_info, gainmap_data));

  scoped_refptr<SharedBuffer> jpeg_data =
      ReadFileToSharedBuffer("/images/resources/green.jpg");
  ASSERT_TRUE(jpeg_data);
  decoder->SetData(std::move(jpeg_data), true);
  EXPECT_FALSE(decoder->GetGainmapInfoAndData(gainmap_info, gainmap_data));
}

TEST(JPEGImageDecoderTest, RustYuvJfifOverridesAdobeApp14) {
  Vector<char> source = ReadFile("/images/resources/ycbcr-420.jpg");
  ASSERT_GT(source.size(), 4u);

  // Build two variants with an Adobe APP14 transform=0 marker inserted before
  // SOS: one retaining the APP0 JFIF marker (must remain YCbCr and YUV-eligible
  // to match libjpeg-turbo) and one stripping APP0 JFIF (must be RGB and not
  // YUV-eligible).
  auto make_adobe0_variant = [&](bool keep_jfif) -> Vector<char> {
    static constexpr uint8_t kAdobeTransform0[] = {
        0xFF, 0xEE, 0x00, 0x0E, 'A',  'd',  'o',  'b',
        'e',  0x00, 0x64, 0x00, 0x00, 0x00, 0x00, 0x00,
    };
    Vector<char> out;
    out.ReserveInitialCapacity(source.size() + sizeof(kAdobeTransform0));
    auto append_range = [&](wtf_size_t start, wtf_size_t end) {
      for (wtf_size_t i = start; i < end; ++i) {
        out.push_back(source[i]);
      }
    };
    out.push_back(source[0]);
    out.push_back(source[1]);
    wtf_size_t pos = 2;
    while (pos + 1 < source.size()) {
      const uint8_t b0 = static_cast<uint8_t>(source[pos]);
      if (b0 != 0xFF) {
        append_range(pos, source.size());
        break;
      }
      wtf_size_t marker_pos = pos;
      while (marker_pos < source.size() &&
             static_cast<uint8_t>(source[marker_pos]) == 0xFF) {
        ++marker_pos;
      }
      if (marker_pos >= source.size()) {
        break;
      }
      const uint8_t marker = static_cast<uint8_t>(source[marker_pos]);
      if (marker == 0xDA) {
        for (uint8_t byte : kAdobeTransform0) {
          out.push_back(static_cast<char>(byte));
        }
        append_range(pos, source.size());
        break;
      }
      if (marker_pos + 2 >= source.size()) {
        break;
      }
      const wtf_size_t seg_len =
          (static_cast<wtf_size_t>(static_cast<uint8_t>(source[marker_pos + 1]))
           << 8) |
          static_cast<uint8_t>(source[marker_pos + 2]);
      const wtf_size_t seg_end = marker_pos + 1 + seg_len;
      if (seg_len < 2 || seg_end > source.size()) {
        break;
      }
      if (keep_jfif || marker != 0xE0) {
        append_range(pos, seg_end);
      }
      pos = seg_end;
    }
    return out;
  };

  auto jfif_and_adobe0 = SharedBuffer::Create(make_adobe0_variant(true));
  ASSERT_NO_FATAL_FAILURE(ExpectRustYuvMatchesLegacy(*jfif_and_adobe0));

  auto adobe0_only = SharedBuffer::Create(make_adobe0_variant(false));
  auto legacy_rgb = CreateCppJPEGDecoder();
  auto rust_rgb = CreateRustJPEGDecoder();
  legacy_rgb->SetData(adobe0_only.get(), true);
  rust_rgb->SetData(adobe0_only.get(), true);
  ASSERT_TRUE(legacy_rgb->IsSizeAvailable());
  ASSERT_TRUE(rust_rgb->IsSizeAvailable());
  EXPECT_FALSE(legacy_rgb->CanDecodeToYUV());
  EXPECT_FALSE(rust_rgb->CanDecodeToYUV());
}

TEST(JPEGImageDecoderTest, RustYuvZeroBasedComponentIds) {
  struct TestCase {
    const char* path;
    bool expect_multiple_scans;
  };
  for (const auto& test_case : std::to_array<TestCase>(
           {{"/images/resources/ycbcr-420.jpg", false},
            {"/images/resources/ycbcr-420-progressive.jpg", true}})) {
    SCOPED_TRACE(test_case.path);
    Vector<char> source = ReadFile(test_case.path);
    ASSERT_GT(source.size(), 4u);
    const auto source_bytes = base::as_byte_span(source);

    // Strip APP0 JFIF so both decoders exercise marker-less component-ID
    // colorspace classification rather than short-circuiting on JFIF.
    auto zero_based_jpeg = RewriteJpegComponentIds(source_bytes, {0, 1, 2});
    ASSERT_TRUE(zero_based_jpeg.has_value());
    ASSERT_EQ(zero_based_jpeg->sof_rewritten, 1u);
    ASSERT_EQ(zero_based_jpeg->jfif_stripped, 1u);
    if (test_case.expect_multiple_scans) {
      ASSERT_GT(zero_based_jpeg->sos_rewritten, 1u);
    } else {
      ASSERT_EQ(zero_based_jpeg->sos_rewritten, 1u);
    }
    auto zero_based = SharedBuffer::Create(zero_based_jpeg->bytes);
    ASSERT_NO_FATAL_FAILURE(ExpectRustYuvMatchesLegacy(*zero_based));

    // ASCII 'R', 'G', 'B' without JFIF must still be classified as RGB and
    // rejected from YUV decoding.
    auto rgb_ids_jpeg = RewriteJpegComponentIds(source_bytes, {'R', 'G', 'B'});
    ASSERT_TRUE(rgb_ids_jpeg.has_value());
    ASSERT_EQ(rgb_ids_jpeg->sof_rewritten, 1u);
    ASSERT_EQ(rgb_ids_jpeg->sos_rewritten, zero_based_jpeg->sos_rewritten);
    ASSERT_EQ(rgb_ids_jpeg->jfif_stripped, 1u);
    auto rgb_ids = SharedBuffer::Create(rgb_ids_jpeg->bytes);
    auto legacy_rgb = CreateCppJPEGDecoder();
    auto rust_rgb = CreateRustJPEGDecoder();
    legacy_rgb->SetData(rgb_ids.get(), true);
    rust_rgb->SetData(rgb_ids.get(), true);
    ASSERT_TRUE(legacy_rgb->IsSizeAvailable());
    ASSERT_TRUE(rust_rgb->IsSizeAvailable());
    EXPECT_FALSE(legacy_rgb->CanDecodeToYUV());
    EXPECT_FALSE(rust_rgb->CanDecodeToYUV());
  }
}

TEST(JPEGImageDecoderTest, BppHistogramSmall) {
  constexpr int kImageArea = 500 * 644;  // = 322000
  constexpr int kFileSize = 98527;
  constexpr int kSample =
      (kFileSize * 100 * 8 + kImageArea / 2) / kImageArea;  // = 245
  TestJpegBppHistogram("/images/resources/flowchart.jpg",
                       "Blink.DecodedImage.JpegDensity.Count.0.4MP", kSample);
}

TEST(JPEGImageDecoderTest, BppHistogramSmall16x16) {
  // The centi bpp = 764 * 100 * 8 / (16 * 16) ~= 2388, which is greater than
  // the histogram's max value (1000), so this sample goes into the overflow
  // bucket.
  constexpr int kSample = 1000;
  TestJpegBppHistogram("/images/resources/green.jpg",
                       "Blink.DecodedImage.JpegDensity.Count.0.1MP", kSample);
}

TEST(JPEGImageDecoderTest, BppHistogramSmall900000) {
  constexpr int kImageArea = 1200 * 750;  // = 900000
  constexpr int kFileSize = 13726;
  constexpr int kSample =
      (kFileSize * 100 * 8 + kImageArea / 2) / kImageArea;  // = 12
  TestJpegBppHistogram("/images/resources/peach_900000.jpg",
                       "Blink.DecodedImage.JpegDensity.Count.0.9MP", kSample);
}

TEST(JPEGImageDecoderTest, BppHistogramBig) {
  constexpr int kImageArea = 4032 * 3024;  // = 12192768
  constexpr int kFileSize = 54423;
  constexpr int kSample =
      (kFileSize * 100 * 8 + kImageArea / 2) / kImageArea;  // = 4
  TestJpegBppHistogram("/images/resources/bee.jpg",
                       "Blink.DecodedImage.JpegDensity.Count.13MP", kSample);
}

TEST(JPEGImageDecoderTest, BppHistogramBig13000000) {
  constexpr int kImageArea = 4000 * 3250;  // = 13000000
  constexpr int kFileSize = 49203;
  constexpr int kSample =
      (kFileSize * 100 * 8 + kImageArea / 2) / kImageArea;  // = 3
  TestJpegBppHistogram("/images/resources/peach_13000000.jpg",
                       "Blink.DecodedImage.JpegDensity.Count.13MP", kSample);
}

TEST(JPEGImageDecoderTest, BppHistogramHuge) {
  constexpr int kImageArea = 4624 * 3472;  // = 16054528
  constexpr int kFileSize = 60007;
  constexpr int kSample =
      (kFileSize * 100 * 8 + kImageArea / 2) / kImageArea;  // = 3
  TestJpegBppHistogram("/images/resources/peach.jpg",
                       "Blink.DecodedImage.JpegDensity.Count.14+MP", kSample);
}

TEST(JPEGImageDecoderTest, BppHistogramHuge13000002) {
  constexpr int kImageArea = 3961 * 3282;  // = 13000002
  constexpr int kFileSize = 49325;
  constexpr int kSample =
      (kFileSize * 100 * 8 + kImageArea / 2) / kImageArea;  // = 3
  TestJpegBppHistogram("/images/resources/peach_13000002.jpg",
                       "Blink.DecodedImage.JpegDensity.Count.14+MP", kSample);
}

TEST(JPEGImageDecoderTest, BppHistogramInvalid) {
  base::HistogramTester histogram_tester;
  std::unique_ptr<ImageDecoder> decoder = CreateJPEGDecoder();
  decoder->SetData(
      ReadFileToSharedBuffer("/images/resources/green-truncated.jpg"), true);
  ASSERT_TRUE(decoder->IsSizeAvailable());
  EXPECT_FALSE(decoder->Failed());
  EXPECT_EQ(decoder->FrameCount(), 1u);
  ImageFrame* frame = decoder->DecodeFrameBufferAtIndex(0);
  ASSERT_TRUE(frame);
  EXPECT_NE(ImageFrame::kFrameComplete, frame->GetStatus());
  EXPECT_TRUE(decoder->Failed());
  const base::HistogramTester::CountsMap empty_counts;
  EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                  "Blink.DecodedImage.JpegDensity.Count."),
              testing::ContainerEq(empty_counts));
}

TEST(JPEGImageDecoderTest, BppHistogramGrayscale) {
  TestJpegBppHistogram("/images/resources/cs-uma-grayscale.jpg");
}

// Decode a JPEG with C2PA metadata, and verify that it is detected correctly
TEST(JPEGImageDecoderTest, c2paManifestPresent) {
  scoped_refptr<SharedBuffer> test_data = ReadFileToSharedBuffer(
      "/images/resources/jpeg-with-c2pa-adobe-20220124-C.jpg");
  ASSERT_TRUE(test_data.get());

  std::unique_ptr<ImageDecoder> test_decoder = CreateJPEGDecoder();
  test_decoder->SetData(test_data.get(), true);
  EXPECT_EQ(test_decoder->GetC2PAManifestStatus(),
            C2PAManifestStatus::kDetected);
}

// Decode a JPEG without C2PA metadata, verify that none is found
TEST(JPEGImageDecoderTest, c2paManifestNotPresent) {
  scoped_refptr<SharedBuffer> test_data =
      ReadFileToSharedBuffer("/images/resources/gracehopper.jpg");
  ASSERT_TRUE(test_data.get());

  std::unique_ptr<ImageDecoder> test_decoder = CreateJPEGDecoder();
  test_decoder->SetData(test_data.get(), true);
  EXPECT_EQ(test_decoder->GetC2PAManifestStatus(),
            C2PAManifestStatus::kNotDetected);
}

TEST(JPEGImageDecoderTest, c2paManifestUnknownWithoutData) {
  std::unique_ptr<ImageDecoder> test_decoder = CreateJPEGDecoder();
  EXPECT_EQ(test_decoder->GetC2PAManifestStatus(),
            C2PAManifestStatus::kUnknown);
}

// JPEG Suite parameterized tests, modeled after BMPImageDecoderSuiteTest.
// Test images are sourced from https://github.com/robert-ancell/jpegsuite
// using a representative subset across all 7 upstream encoding-mode
// directories.
class JPEGSuiteEntry {
 public:
  // `entry_dir` and `entry_jpg` locate the test file at:
  // `third_party/blink/web_tests/images/jpeg-suite/<entry_dir>/<entry_jpg>.jpg`
  //
  // `expected_result` indicates whether Chromium's JPEG decoder (libjpeg-turbo)
  // is expected to succeed or fail decoding this image. This is set empirically
  // based on actual decoder behavior, not assumed from the encoding mode.
  //
  // `revision` is a Skia Gold revision string that must be incremented
  // whenever test expectations change.
  //
  // `expected_width` and `expected_height` specify the expected decoded image
  // dimensions. Only meaningful for images expected to succeed decoding.
  enum class ExpectedResult { kSuccess, kFailure };

  JPEGSuiteEntry(std::string entry_dir,
                 std::string entry_jpg,
                 ExpectedResult expected_result = ExpectedResult::kSuccess,
                 int expected_width = 0,
                 int expected_height = 0,
                 std::string revision = "rev0")
      : entry_dir_(std::move(entry_dir)),
        entry_jpg_(std::move(entry_jpg)),
        expected_width_(expected_width),
        expected_height_(expected_height),
        expected_result_(expected_result),
        revision_(std::move(revision)) {}

  const std::string& entry_dir() const { return entry_dir_; }
  const std::string& entry_jpg() const { return entry_jpg_; }
  int expected_width() const { return expected_width_; }
  int expected_height() const { return expected_height_; }
  ExpectedResult expected_result() const { return expected_result_; }
  const std::string& revision() const { return revision_; }

 private:
  std::string entry_dir_;
  std::string entry_jpg_;
  int expected_width_;
  int expected_height_;
  ExpectedResult expected_result_;
  std::string revision_;
};

class JPEGImageDecoderSuiteTest
    : public testing::TestWithParam<JPEGSuiteEntry> {};

TEST_P(JPEGImageDecoderSuiteTest, VerifyJPEGSuiteImage) {
  const JPEGSuiteEntry& entry = GetParam();
  std::string jpg_path = base::StringPrintf(
      "/images/jpeg-suite/%s/%s.jpg", entry.entry_dir(), entry.entry_jpg());
  scoped_refptr<SharedBuffer> data = ReadFileToSharedBuffer(jpg_path.c_str());
  ASSERT_NE(data.get(), nullptr) << "unable to load '" << jpg_path << "'";
  ASSERT_FALSE(data->empty());

  std::unique_ptr<ImageDecoder> decoder = CreateJPEGDecoder();
  // Note: We intentionally pass all data at once. Testing incremental/
  // progressive decoding with partial data is out of scope for this suite,
  // since intermediate output depends on decoder implementation details.
  decoder->SetData(data, /*all_data_received=*/true);
  ImageFrame* frame = decoder->DecodeFrameBufferAtIndex(0);

  [[maybe_unused]] const SkBitmap* result_image = nullptr;
  SkBitmap empty_bitmap;
  if (frame && frame->GetStatus() == ImageFrame::kFrameComplete) {
    EXPECT_FALSE(decoder->Failed());
    EXPECT_NE(entry.expected_result(), JPEGSuiteEntry::ExpectedResult::kFailure)
        << "Expected decode failure but succeeded: " << jpg_path;
    result_image = &frame->Bitmap();
    // Validate decoded image dimensions on all platforms.
    EXPECT_EQ(entry.expected_width(), frame->Bitmap().width())
        << "Width mismatch for " << jpg_path;
    EXPECT_EQ(entry.expected_height(), frame->Bitmap().height())
        << "Height mismatch for " << jpg_path;
  } else {
    EXPECT_EQ(entry.expected_result(), JPEGSuiteEntry::ExpectedResult::kFailure)
        << "Expected decode success but failed: " << jpg_path;
    // Represent failures as a 1x1 transparent black pixel in Skia Gold.
    empty_bitmap.allocPixels(SkImageInfo::MakeN32(1, 1, kPremul_SkAlphaType));
    empty_bitmap.eraseColor(SK_ColorTRANSPARENT);
    result_image = &empty_bitmap;
  }

// On Linux, skip Skia Gold pixel comparison due to flaky goldctl network
// timeouts (crbug.com/422362214). Size validation above is sufficient.
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
  raw_ptr<ui::test::SkiaGoldPixelDiff> skia_gold =
      ui::test::SkiaGoldPixelDiff::GetSession();
  ui::test::PositiveIfOnlyImageAlgorithm positive_if_exact_image_only;
  std::string golden_name = ui::test::SkiaGoldPixelDiff::GetGoldenImageName(
      "JPEGImageDecoderTest", "VerifyJPEGSuite",
      base::StringPrintf("%s_%s.%s", entry.entry_dir(), entry.entry_jpg(),
                         entry.revision()));
  EXPECT_TRUE(skia_gold->CompareScreenshot(golden_name, *result_image,
                                           &positive_if_exact_image_only))
      << jpg_path;
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
}

// ExpectedResult describes Blink's output pipeline, not all capabilities of
// libjpeg-turbo. The library can decode Huffman lossless component samples, but
// Blink requests RGB-family output, a conversion it rejects in lossless mode.
// The bundled native build also omits arithmetic decoding.
INSTANTIATE_TEST_SUITE_P(
    JPEGSuite,
    JPEGImageDecoderSuiteTest,
    testing::Values(
        // baseline/ — size variations (partial MCU handling)
        JPEGSuiteEntry{"baseline", "1x1x8_grayscale",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 1, 1},
        JPEGSuiteEntry{"baseline", "5x5x8_grayscale",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 5, 5},
        JPEGSuiteEntry{"baseline", "8x8x8_grayscale",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 8, 8},
        JPEGSuiteEntry{"baseline", "16x16x8_grayscale",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 16, 16},
        // baseline/ — extreme values
        JPEGSuiteEntry{"baseline", "8x8x8_grayscale_black",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 8, 8},
        JPEGSuiteEntry{"baseline", "8x8x8_grayscale_white",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 8, 8},
        JPEGSuiteEntry{"baseline", "8x8x8_grayscale_zero_coefficients",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 8, 8},
        // baseline/ — marker features
        JPEGSuiteEntry{"baseline", "32x32x8_comment",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},
        JPEGSuiteEntry{"baseline", "32x32x8_comments",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},
        // baseline/ — core color/interleaving/subsampling
        JPEGSuiteEntry{"baseline", "32x32x8_grayscale",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},
        JPEGSuiteEntry{"baseline", "32x32x8_ycbcr",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},
        JPEGSuiteEntry{"baseline", "32x32x8_ycbcr_interleaved",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},
        JPEGSuiteEntry{"baseline", "32x32x8_rgb",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},
        JPEGSuiteEntry{"baseline", "32x32x8_rgb_interleaved",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},
        JPEGSuiteEntry{"baseline", "32x32x8_cmyk",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},
        JPEGSuiteEntry{"baseline", "32x32x8_cmyk_interleaved",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},
        JPEGSuiteEntry{"baseline", "32x32x8_ycbcr_2x2_1x1_1x1",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},
        JPEGSuiteEntry{"baseline", "32x32x8_ycbcr_2x2_1x1_1x1_interleaved",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},
        JPEGSuiteEntry{"baseline", "32x32x8_ycbcr_2x2_2x1_1x2",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},
        JPEGSuiteEntry{"baseline", "32x32x8_ycbcr_2x2_2x1_1x2_interleaved",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},
        JPEGSuiteEntry{"baseline", "32x32x8_restarts",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},
        JPEGSuiteEntry{"baseline", "32x32x8_grayscale_quantization",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},
        JPEGSuiteEntry{"baseline", "32x32x8_ycbcr_quantization",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},

        // extended_huffman/ — core color/interleaving/subsampling
        JPEGSuiteEntry{"extended_huffman", "32x32x8_grayscale",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},
        JPEGSuiteEntry{"extended_huffman", "32x32x8_ycbcr",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},
        JPEGSuiteEntry{"extended_huffman", "32x32x8_ycbcr_interleaved",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},
        JPEGSuiteEntry{"extended_huffman", "32x32x8_rgb",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},
        JPEGSuiteEntry{"extended_huffman", "32x32x8_rgb_interleaved",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},
        JPEGSuiteEntry{"extended_huffman", "32x32x8_cmyk",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},
        JPEGSuiteEntry{"extended_huffman", "32x32x8_cmyk_interleaved",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},
        JPEGSuiteEntry{"extended_huffman", "32x32x8_ycbcr_2x2_1x1_1x1",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},
        JPEGSuiteEntry{"extended_huffman",
                       "32x32x8_ycbcr_2x2_1x1_1x1_interleaved",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},
        JPEGSuiteEntry{"extended_huffman", "32x32x8_ycbcr_2x2_2x1_1x2",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},
        JPEGSuiteEntry{"extended_huffman",
                       "32x32x8_ycbcr_2x2_2x1_1x2_interleaved",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},
        JPEGSuiteEntry{"extended_huffman", "32x32x8_restarts",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},
        JPEGSuiteEntry{"extended_huffman", "32x32x8_grayscale_quantization",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},
        JPEGSuiteEntry{"extended_huffman", "32x32x8_ycbcr_quantization",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},

        // progressive_huffman/ — scan variations
        JPEGSuiteEntry{"progressive_huffman", "32x32x8_grayscale_spectral",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},
        JPEGSuiteEntry{"progressive_huffman", "32x32x8_grayscale_spectral_all",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},
        JPEGSuiteEntry{"progressive_huffman",
                       "32x32x8_grayscale_spectral_all_reverse",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},
        JPEGSuiteEntry{"progressive_huffman", "32x32x8_grayscale_successive",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},
        JPEGSuiteEntry{"progressive_huffman", "32x32x8_grayscale_successive_ac",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},
        JPEGSuiteEntry{"progressive_huffman", "32x32x8_grayscale_successive_dc",
                       JPEGSuiteEntry::ExpectedResult::kSuccess, 32, 32},

        // ===== Images expected to fail decoding (arithmetic coding, =====
        // ===== lossless, 12-bit, DNL, or broken progressive scans)  =====

        // baseline/ — DNL marker
        JPEGSuiteEntry{"baseline", "32x32x8_dnl",
                       JPEGSuiteEntry::ExpectedResult::kFailure},

        // extended_huffman/ — 12-bit
        JPEGSuiteEntry{"extended_huffman", "32x32x12_grayscale",
                       JPEGSuiteEntry::ExpectedResult::kFailure},

        // extended_arithmetic/ — core + conditioning
        JPEGSuiteEntry{"extended_arithmetic", "32x32x8_grayscale",
                       JPEGSuiteEntry::ExpectedResult::kFailure},
        JPEGSuiteEntry{"extended_arithmetic", "32x32x8_ycbcr",
                       JPEGSuiteEntry::ExpectedResult::kFailure},
        JPEGSuiteEntry{"extended_arithmetic", "32x32x8_ycbcr_interleaved",
                       JPEGSuiteEntry::ExpectedResult::kFailure},
        JPEGSuiteEntry{"extended_arithmetic", "32x32x8_conditioning_bounds_4_6",
                       JPEGSuiteEntry::ExpectedResult::kFailure},
        JPEGSuiteEntry{"extended_arithmetic", "32x32x8_conditioning_kx_6",
                       JPEGSuiteEntry::ExpectedResult::kFailure},

        // progressive_huffman/ — core (broken data stream in these files)
        JPEGSuiteEntry{"progressive_huffman", "32x32x8_grayscale",
                       JPEGSuiteEntry::ExpectedResult::kFailure},
        JPEGSuiteEntry{"progressive_huffman", "32x32x8_ycbcr",
                       JPEGSuiteEntry::ExpectedResult::kFailure},
        JPEGSuiteEntry{"progressive_huffman", "32x32x8_ycbcr_interleaved",
                       JPEGSuiteEntry::ExpectedResult::kFailure},
        JPEGSuiteEntry{"progressive_huffman", "32x32x8_rgb",
                       JPEGSuiteEntry::ExpectedResult::kFailure},
        JPEGSuiteEntry{"progressive_huffman", "32x32x8_rgb_interleaved",
                       JPEGSuiteEntry::ExpectedResult::kFailure},
        JPEGSuiteEntry{"progressive_huffman", "32x32x8_cmyk",
                       JPEGSuiteEntry::ExpectedResult::kFailure},
        JPEGSuiteEntry{"progressive_huffman", "32x32x8_cmyk_interleaved",
                       JPEGSuiteEntry::ExpectedResult::kFailure},
        JPEGSuiteEntry{"progressive_huffman", "32x32x8_ycbcr_2x2_1x1_1x1",
                       JPEGSuiteEntry::ExpectedResult::kFailure},
        JPEGSuiteEntry{"progressive_huffman",
                       "32x32x8_ycbcr_2x2_1x1_1x1_interleaved",
                       JPEGSuiteEntry::ExpectedResult::kFailure},
        JPEGSuiteEntry{"progressive_huffman", "32x32x8_ycbcr_2x2_2x1_1x2",
                       JPEGSuiteEntry::ExpectedResult::kFailure},
        JPEGSuiteEntry{"progressive_huffman",
                       "32x32x8_ycbcr_2x2_2x1_1x2_interleaved",
                       JPEGSuiteEntry::ExpectedResult::kFailure},
        JPEGSuiteEntry{"progressive_huffman", "32x32x8_restarts",
                       JPEGSuiteEntry::ExpectedResult::kFailure},
        JPEGSuiteEntry{"progressive_huffman", "32x32x8_grayscale_quantization",
                       JPEGSuiteEntry::ExpectedResult::kFailure},
        JPEGSuiteEntry{"progressive_huffman", "32x32x8_ycbcr_quantization",
                       JPEGSuiteEntry::ExpectedResult::kFailure},
        // progressive_huffman/ — 12-bit
        JPEGSuiteEntry{"progressive_huffman", "32x32x12_grayscale",
                       JPEGSuiteEntry::ExpectedResult::kFailure},

        // progressive_arithmetic/
        JPEGSuiteEntry{"progressive_arithmetic", "32x32x8_grayscale",
                       JPEGSuiteEntry::ExpectedResult::kFailure},
        JPEGSuiteEntry{"progressive_arithmetic", "32x32x8_ycbcr",
                       JPEGSuiteEntry::ExpectedResult::kFailure},
        JPEGSuiteEntry{"progressive_arithmetic", "32x32x8_ycbcr_interleaved",
                       JPEGSuiteEntry::ExpectedResult::kFailure},
        JPEGSuiteEntry{"progressive_arithmetic", "32x32x8_grayscale_spectral",
                       JPEGSuiteEntry::ExpectedResult::kFailure},
        JPEGSuiteEntry{"progressive_arithmetic",
                       "32x32x8_grayscale_spectral_all",
                       JPEGSuiteEntry::ExpectedResult::kFailure},
        JPEGSuiteEntry{"progressive_arithmetic",
                       "32x32x8_grayscale_spectral_all_reverse",
                       JPEGSuiteEntry::ExpectedResult::kFailure},
        JPEGSuiteEntry{"progressive_arithmetic", "32x32x8_grayscale_successive",
                       JPEGSuiteEntry::ExpectedResult::kFailure},
        JPEGSuiteEntry{"progressive_arithmetic",
                       "32x32x8_grayscale_successive_ac",
                       JPEGSuiteEntry::ExpectedResult::kFailure},
        JPEGSuiteEntry{"progressive_arithmetic",
                       "32x32x8_grayscale_successive_dc",
                       JPEGSuiteEntry::ExpectedResult::kFailure},

        // lossless_huffman/
        JPEGSuiteEntry{"lossless_huffman", "32x32x8_grayscale",
                       JPEGSuiteEntry::ExpectedResult::kFailure},
        JPEGSuiteEntry{"lossless_huffman", "32x32x8_ycbcr",
                       JPEGSuiteEntry::ExpectedResult::kFailure},
        JPEGSuiteEntry{"lossless_huffman", "32x32x8_ycbcr_interleaved",
                       JPEGSuiteEntry::ExpectedResult::kFailure},
        JPEGSuiteEntry{"lossless_huffman", "32x32x8_grayscale_predictor1",
                       JPEGSuiteEntry::ExpectedResult::kFailure},
        JPEGSuiteEntry{"lossless_huffman", "32x32x8_grayscale_predictor7",
                       JPEGSuiteEntry::ExpectedResult::kFailure},
        JPEGSuiteEntry{"lossless_huffman", "32x32x16_grayscale",
                       JPEGSuiteEntry::ExpectedResult::kFailure},

        // lossless_arithmetic/
        JPEGSuiteEntry{"lossless_arithmetic", "32x32x8_grayscale",
                       JPEGSuiteEntry::ExpectedResult::kFailure},
        JPEGSuiteEntry{"lossless_arithmetic", "32x32x8_ycbcr",
                       JPEGSuiteEntry::ExpectedResult::kFailure},
        JPEGSuiteEntry{"lossless_arithmetic", "32x32x8_ycbcr_interleaved",
                       JPEGSuiteEntry::ExpectedResult::kFailure}));

}  // namespace blink
