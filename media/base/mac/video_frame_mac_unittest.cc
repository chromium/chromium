// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/base/mac/video_frame_mac.h"

#include <CoreVideo/CoreVideo.h>
#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <utility>
#include <vector>

#include "base/apple/foundation_util.h"
#include "base/apple/scoped_cftyperef.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/read_only_shared_memory_region.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/shared_memory_mapping.h"
#include "media/base/color_plane_layout.h"
#include "media/base/video_frame.h"
#include "media/base/video_frame_layout.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/color_space.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"

namespace media {

namespace {

const int kWidth = 64;
const int kHeight = 48;
const int kVisibleRectOffset = 8;
const base::TimeDelta kTimestamp = base::Microseconds(1337);

void Increment(int* i) {
  ++(*i);
}

void ExpectWrappedPixelBuffer(CVPixelBufferRef pb,
                              const VideoFrame& frame,
                              OSType cv_format) {
  ASSERT_TRUE(pb) << frame.format();
  EXPECT_EQ(cv_format, CVPixelBufferGetPixelFormatType(pb)) << frame.format();
  EXPECT_EQ(static_cast<size_t>(frame.coded_size().width()),
            CVPixelBufferGetWidth(pb));
  EXPECT_EQ(static_cast<size_t>(frame.coded_size().height()),
            CVPixelBufferGetHeight(pb));
  if (CVPixelBufferIsPlanar(pb)) {
    EXPECT_EQ(VideoFrame::NumPlanes(frame.format()),
              CVPixelBufferGetPlaneCount(pb));
    for (size_t i = 0; i < VideoFrame::NumPlanes(frame.format()); ++i) {
      EXPECT_EQ(static_cast<size_t>(frame.columns(i)),
                CVPixelBufferGetWidthOfPlane(pb, i))
          << frame.format() << " plane " << i;
      EXPECT_EQ(static_cast<size_t>(frame.rows(i)),
                CVPixelBufferGetHeightOfPlane(pb, i))
          << frame.format() << " plane " << i;
    }
  } else {
    EXPECT_EQ(1u, VideoFrame::NumPlanes(frame.format()));
    EXPECT_EQ(0u, CVPixelBufferGetPlaneCount(pb));
  }
}

base::apple::ScopedCFTypeRef<CVPixelBufferRef>
CreateIOSurfaceBackedPixelBuffer() {
  base::apple::ScopedCFTypeRef<CFMutableDictionaryRef> io_surface_properties(
      CFDictionaryCreateMutable(kCFAllocatorDefault, 0,
                                &kCFTypeDictionaryKeyCallBacks,
                                &kCFTypeDictionaryValueCallBacks));
  base::apple::ScopedCFTypeRef<CFMutableDictionaryRef> pixel_buffer_attributes(
      CFDictionaryCreateMutable(kCFAllocatorDefault, 1,
                                &kCFTypeDictionaryKeyCallBacks,
                                &kCFTypeDictionaryValueCallBacks));
  CFDictionarySetValue(pixel_buffer_attributes.get(),
                       kCVPixelBufferIOSurfacePropertiesKey,
                       io_surface_properties.get());

  base::apple::ScopedCFTypeRef<CVPixelBufferRef> pixel_buffer;
  const CVReturn err = CVPixelBufferCreate(
      kCFAllocatorDefault, kWidth, kHeight,
      kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange,
      pixel_buffer_attributes.get(), pixel_buffer.InitializeInto());
  EXPECT_EQ(err, kCVReturnSuccess);
  return pixel_buffer;
}

double GetCleanApertureNumber(CFDictionaryRef clean_aperture, CFStringRef key) {
  double value = 0;
  CFNumberRef number =
      base::apple::GetValueFromDictionary<CFNumberRef>(clean_aperture, key);
  EXPECT_NE(number, nullptr);
  if (number) {
    CFNumberGetValue(number, kCFNumberDoubleType, &value);
  }
  return value;
}

void ExpectCleanAperture(CVPixelBufferRef pb,
                         double expected_width,
                         double expected_height,
                         double expected_horizontal_offset,
                         double expected_vertical_offset) {
  CVAttachmentMode attachment_mode = kCVAttachmentMode_ShouldPropagate;
  base::apple::ScopedCFTypeRef<CFTypeRef> clean_aperture_ref(
      CVBufferCopyAttachment(pb, kCVImageBufferCleanApertureKey,
                             &attachment_mode));
  CFDictionaryRef clean_aperture =
      base::apple::CFCast<CFDictionaryRef>(clean_aperture_ref.get());
  ASSERT_NE(clean_aperture, nullptr);
  EXPECT_EQ(attachment_mode, kCVAttachmentMode_ShouldNotPropagate);
  EXPECT_EQ(GetCleanApertureNumber(clean_aperture,
                                   kCVImageBufferCleanApertureWidthKey),
            expected_width);
  EXPECT_EQ(GetCleanApertureNumber(clean_aperture,
                                   kCVImageBufferCleanApertureHeightKey),
            expected_height);
  EXPECT_EQ(GetCleanApertureNumber(
                clean_aperture, kCVImageBufferCleanApertureHorizontalOffsetKey),
            expected_horizontal_offset);
  EXPECT_EQ(GetCleanApertureNumber(
                clean_aperture, kCVImageBufferCleanApertureVerticalOffsetKey),
            expected_vertical_offset);
}

void ExpectLockedCopiedPixelBufferMatchesFrame(CVPixelBufferRef pb,
                                               const VideoFrame& frame) {
  const size_t num_planes = VideoFrame::NumPlanes(frame.format());
  if (num_planes == 1) {
    EXPECT_FALSE(CVPixelBufferIsPlanar(pb));
    const uint8_t* dst_ptr =
        static_cast<const uint8_t*>(CVPixelBufferGetBaseAddress(pb));
    ASSERT_NE(dst_ptr, nullptr);
    EXPECT_NE(dst_ptr, frame.data(0));

    const size_t dst_stride = CVPixelBufferGetBytesPerRow(pb);
    const size_t dst_height = CVPixelBufferGetHeight(pb);
    const size_t row_bytes = static_cast<size_t>(frame.row_bytes(0));
    ASSERT_GE(dst_stride, row_bytes);
    ASSERT_EQ(dst_height, static_cast<size_t>(frame.rows(0)));

    // SAFETY: `pb` is locked and CoreVideo guarantees `dst_height * dst_stride`
    // readable bytes at `dst_ptr`.
    auto dst_plane = UNSAFE_BUFFERS(
        base::span<const uint8_t>(dst_ptr, dst_height * dst_stride));
    const auto src_plane = frame.data_span(0);
    for (size_t row = 0; row < dst_height; ++row) {
      auto src_row = src_plane.subspan(row * frame.stride(0), row_bytes);
      auto dst_row = dst_plane.subspan(row * dst_stride, dst_stride);
      EXPECT_EQ(dst_row.first(row_bytes), src_row);
      for (uint8_t pad_byte : dst_row.subspan(row_bytes)) {
        EXPECT_EQ(pad_byte, 0u);
      }
    }
  } else {
    ASSERT_TRUE(CVPixelBufferIsPlanar(pb));
    ASSERT_EQ(num_planes, CVPixelBufferGetPlaneCount(pb));
    uintptr_t prev_plane_end = 0;
    for (size_t i = 0; i < num_planes; ++i) {
      const uint8_t* dst_ptr = static_cast<const uint8_t*>(
          CVPixelBufferGetBaseAddressOfPlane(pb, i));
      ASSERT_NE(dst_ptr, nullptr);
      EXPECT_NE(dst_ptr, frame.data(i));

      const size_t dst_stride = CVPixelBufferGetBytesPerRowOfPlane(pb, i);
      const size_t dst_height = CVPixelBufferGetHeightOfPlane(pb, i);
      const size_t src_rows = static_cast<size_t>(frame.rows(i));
      const size_t row_bytes = static_cast<size_t>(frame.row_bytes(i));
      ASSERT_GE(dst_stride, row_bytes);
      ASSERT_GT(dst_height, 0u);

      const uintptr_t plane_start = reinterpret_cast<uintptr_t>(dst_ptr);
      if (i > 0) {
        EXPECT_GE(plane_start, prev_plane_end);
      }
      prev_plane_end = plane_start + dst_height * dst_stride;

      // SAFETY: `pb` is locked and CoreVideo guarantees
      // `dst_height * dst_stride` readable bytes at `dst_ptr`.
      auto dst_plane = UNSAFE_BUFFERS(
          base::span<const uint8_t>(dst_ptr, dst_height * dst_stride));
      const auto src_plane = frame.data_span(i);
      const size_t rows_to_check = std::min(src_rows, dst_height);
      for (size_t row = 0; row < rows_to_check; ++row) {
        auto src_row = src_plane.subspan(row * frame.stride(i), row_bytes);
        auto dst_row = dst_plane.subspan(row * dst_stride, dst_stride);
        EXPECT_EQ(dst_row.first(row_bytes), src_row);
        for (uint8_t pad_byte : dst_row.subspan(row_bytes)) {
          EXPECT_EQ(pad_byte, 0u);
        }
      }
    }
  }
}

void ExpectCopiedPixelBufferMatchesFrame(CVPixelBufferRef pb,
                                         const VideoFrame& frame,
                                         OSType expected_cv_format) {
  ASSERT_TRUE(pb);
  EXPECT_EQ(expected_cv_format, CVPixelBufferGetPixelFormatType(pb));
  EXPECT_EQ(static_cast<size_t>(frame.coded_size().width()),
            CVPixelBufferGetWidth(pb));
  EXPECT_EQ(static_cast<size_t>(frame.coded_size().height()),
            CVPixelBufferGetHeight(pb));
  EXPECT_GT(CVPixelBufferGetDataSize(pb), 0u);

  ASSERT_EQ(kCVReturnSuccess,
            CVPixelBufferLockBaseAddress(pb, kCVPixelBufferLock_ReadOnly));
  ExpectLockedCopiedPixelBufferMatchesFrame(pb, frame);
  CVPixelBufferUnlockBaseAddress(pb, kCVPixelBufferLock_ReadOnly);
}

}  // namespace

TEST(VideoFrameMac, CheckBasicAttributes) {
  gfx::Size size(kWidth, kHeight);
  auto frame = VideoFrame::CreateFrame(PIXEL_FORMAT_I420, size, gfx::Rect(size),
                                       size, kTimestamp);
  ASSERT_TRUE(frame.get());

  auto pb = WrapVideoFrameInCVPixelBuffer(frame);
  ASSERT_TRUE(pb.get());

  const gfx::Size coded_size = frame->coded_size();
  const VideoPixelFormat format = frame->format();

  EXPECT_EQ(coded_size.width(),
            static_cast<int>(CVPixelBufferGetWidth(pb.get())));
  EXPECT_EQ(coded_size.height(),
            static_cast<int>(CVPixelBufferGetHeight(pb.get())));
  EXPECT_EQ(VideoFrame::NumPlanes(format),
            CVPixelBufferGetPlaneCount(pb.get()));

  CVPixelBufferLockBaseAddress(pb.get(), 0);
  for (size_t i = 0; i < VideoFrame::NumPlanes(format); ++i) {
    const gfx::Size plane_size = VideoFrame::PlaneSize(format, i, coded_size);
    EXPECT_EQ(plane_size.width(),
              static_cast<int>(CVPixelBufferGetWidthOfPlane(pb.get(), i)));
    EXPECT_EQ(plane_size.height(),
              static_cast<int>(CVPixelBufferGetHeightOfPlane(pb.get(), i)));
    EXPECT_EQ(frame->data(i), CVPixelBufferGetBaseAddressOfPlane(pb.get(), i));
  }
  CVPixelBufferUnlockBaseAddress(pb.get(), 0);
}

TEST(VideoFrameMac, CheckFormats) {
  const struct SupportedFormat {
    VideoPixelFormat pixel_format;
    OSType video_range;
    OSType full_range;
  } kSupportedCases[] = {
      {PIXEL_FORMAT_ARGB, kCVPixelFormatType_32BGRA, kCVPixelFormatType_32BGRA},
      {PIXEL_FORMAT_XRGB, kCVPixelFormatType_32BGRA, kCVPixelFormatType_32BGRA},
      {PIXEL_FORMAT_I420, kCVPixelFormatType_420YpCbCr8Planar,
       kCVPixelFormatType_420YpCbCr8PlanarFullRange},
      {PIXEL_FORMAT_NV12, kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange,
       kCVPixelFormatType_420YpCbCr8BiPlanarFullRange},
      {PIXEL_FORMAT_NV16, kCVPixelFormatType_422YpCbCr8BiPlanarVideoRange,
       kCVPixelFormatType_422YpCbCr8BiPlanarFullRange},
      {PIXEL_FORMAT_NV24, kCVPixelFormatType_444YpCbCr8BiPlanarVideoRange,
       kCVPixelFormatType_444YpCbCr8BiPlanarFullRange},
      {PIXEL_FORMAT_P010LE, kCVPixelFormatType_420YpCbCr10BiPlanarVideoRange,
       kCVPixelFormatType_420YpCbCr10BiPlanarFullRange},
      {PIXEL_FORMAT_P210LE, kCVPixelFormatType_422YpCbCr10BiPlanarVideoRange,
       kCVPixelFormatType_422YpCbCr10BiPlanarFullRange},
      {PIXEL_FORMAT_P410LE, kCVPixelFormatType_444YpCbCr10BiPlanarVideoRange,
       kCVPixelFormatType_444YpCbCr10BiPlanarFullRange},
  };
  constexpr VideoPixelFormat kUnsupportedCases[] = {
      PIXEL_FORMAT_YV12, PIXEL_FORMAT_I422, PIXEL_FORMAT_I420A,
      PIXEL_FORMAT_I444, PIXEL_FORMAT_ABGR, PIXEL_FORMAT_XBGR,
      PIXEL_FORMAT_BGRA};

  gfx::Size size(kWidth, kHeight);
  for (const auto& format : kUnsupportedCases) {
    auto frame = VideoFrame::CreateFrame(format, size, gfx::Rect(size), size,
                                         kTimestamp);
    ASSERT_TRUE(frame.get()) << format;
    EXPECT_FALSE(
        CVPixelFormatForVideoFrame(format, gfx::ColorSpace::RangeID::LIMITED)
            .has_value())
        << format;
    EXPECT_FALSE(
        CVPixelFormatForVideoFrame(format, gfx::ColorSpace::RangeID::FULL)
            .has_value())
        << format;

    auto pb = WrapVideoFrameInCVPixelBuffer(frame);
    EXPECT_EQ(nullptr, pb.get()) << format;
  }

  for (const auto& test_case : kSupportedCases) {
    auto frame = VideoFrame::CreateFrame(test_case.pixel_format, size,
                                         gfx::Rect(size), size, kTimestamp);
    ASSERT_TRUE(frame.get()) << test_case.pixel_format;
    EXPECT_EQ(test_case.video_range,
              CVPixelFormatForVideoFrame(test_case.pixel_format,
                                         gfx::ColorSpace::RangeID::LIMITED)
                  .value_or(0))
        << test_case.pixel_format;
    EXPECT_EQ(test_case.full_range,
              CVPixelFormatForVideoFrame(test_case.pixel_format,
                                         gfx::ColorSpace::RangeID::FULL)
                  .value_or(0))
        << test_case.pixel_format;
    auto pb = WrapVideoFrameInCVPixelBuffer(frame);

    EXPECT_TRUE(IsAcceptableCvPixelFormat(test_case.pixel_format,
                                          test_case.video_range))
        << test_case.pixel_format;
    EXPECT_TRUE(
        IsAcceptableCvPixelFormat(test_case.pixel_format, test_case.full_range))
        << test_case.pixel_format;

    ExpectWrappedPixelBuffer(pb.get(), *frame, test_case.video_range);

    frame->set_color_space(gfx::ColorSpace(
        gfx::ColorSpace::PrimaryID::BT709, gfx::ColorSpace::TransferID::BT709,
        gfx::ColorSpace::MatrixID::BT709, gfx::ColorSpace::RangeID::FULL));
    auto full_pb = WrapVideoFrameInCVPixelBuffer(frame);
    ExpectWrappedPixelBuffer(full_pb.get(), *frame, test_case.full_range);
  }
}

TEST(VideoFrameMac, CheckNV12AFormat) {
  constexpr OSType kCVFormat =
      kCVPixelFormatType_420YpCbCr8VideoRange_8A_TriPlanar;
  gfx::Size size(kWidth, kHeight);
  auto frame = VideoFrame::CreateFrame(PIXEL_FORMAT_NV12A, size,
                                       gfx::Rect(size), size, kTimestamp);
  ASSERT_TRUE(frame.get());

  EXPECT_EQ(kCVFormat,
            CVPixelFormatForVideoFrame(PIXEL_FORMAT_NV12A,
                                       gfx::ColorSpace::RangeID::LIMITED)
                .value_or(0));
  EXPECT_FALSE(CVPixelFormatForVideoFrame(PIXEL_FORMAT_NV12A,
                                          gfx::ColorSpace::RangeID::FULL)
                   .has_value());
  EXPECT_TRUE(IsAcceptableCvPixelFormat(PIXEL_FORMAT_NV12A, kCVFormat));

  auto pb = WrapVideoFrameInCVPixelBuffer(frame);
  ExpectWrappedPixelBuffer(pb.get(), *frame, kCVFormat);

  frame->set_color_space(gfx::ColorSpace(
      gfx::ColorSpace::PrimaryID::BT709, gfx::ColorSpace::TransferID::BT709,
      gfx::ColorSpace::MatrixID::BT709, gfx::ColorSpace::RangeID::FULL));
  auto full_pb = WrapVideoFrameInCVPixelBuffer(frame);
  ExpectWrappedPixelBuffer(full_pb.get(), *frame, kCVFormat);
}

TEST(VideoFrameMac, AcceptsLosslessIOSurfaceFormats) {
  const struct {
    VideoPixelFormat pixel_format;
    OSType lossless_cv_format;
    gfx::ColorSpace::RangeID range;
  } kCases[] = {
      {PIXEL_FORMAT_NV12,
       kCVPixelFormatType_Lossless_420YpCbCr8BiPlanarVideoRange,
       gfx::ColorSpace::RangeID::LIMITED},
      {PIXEL_FORMAT_NV12,
       kCVPixelFormatType_Lossless_420YpCbCr8BiPlanarFullRange,
       gfx::ColorSpace::RangeID::FULL},
      {PIXEL_FORMAT_P010LE,
       kCVPixelFormatType_Lossless_420YpCbCr10PackedBiPlanarVideoRange,
       gfx::ColorSpace::RangeID::LIMITED},
      {PIXEL_FORMAT_P010LE,
       kCVPixelFormatType_Lossless_420YpCbCr10PackedBiPlanarFullRange,
       gfx::ColorSpace::RangeID::FULL},
      {PIXEL_FORMAT_P210LE,
       kCVPixelFormatType_Lossless_422YpCbCr10PackedBiPlanarVideoRange,
       gfx::ColorSpace::RangeID::LIMITED},
  };

  for (const auto& test_case : kCases) {
    EXPECT_TRUE(IsAcceptableCvPixelFormat(test_case.pixel_format,
                                          test_case.lossless_cv_format))
        << test_case.pixel_format;
    EXPECT_NE(
        test_case.lossless_cv_format,
        CVPixelFormatForVideoFrame(test_case.pixel_format, test_case.range)
            .value_or(0))
        << test_case.pixel_format;
  }
}

TEST(VideoFrameMac, CheckLifetime) {
  gfx::Size size(kWidth, kHeight);
  auto frame = VideoFrame::CreateFrame(PIXEL_FORMAT_I420, size, gfx::Rect(size),
                                       size, kTimestamp);
  ASSERT_TRUE(frame.get());

  int instances_destroyed = 0;
  auto wrapper_frame = VideoFrame::WrapVideoFrame(
      frame, frame->format(), frame->visible_rect(), frame->natural_size());
  wrapper_frame->AddDestructionObserver(
      base::BindOnce(&Increment, &instances_destroyed));
  ASSERT_TRUE(wrapper_frame.get());

  auto pb = WrapVideoFrameInCVPixelBuffer(wrapper_frame);
  ASSERT_TRUE(pb.get());

  wrapper_frame = nullptr;
  EXPECT_EQ(0, instances_destroyed);
  pb.reset();
  EXPECT_EQ(1, instances_destroyed);
}

static void FillFrameWithPredictableValues(const VideoFrame& frame) {
  for (size_t i = 0; i < VideoFrame::NumPlanes(frame.format()); ++i) {
    const gfx::Size& size =
        VideoFrame::PlaneSize(frame.format(), i, frame.coded_size());
    uint8_t* plane_ptr = const_cast<uint8_t*>(frame.data(i));
    for (int h = 0; h < size.height(); ++h) {
      const int row_index = h * frame.stride(i);
      for (int w = 0; w < size.width(); ++w) {
        const int index = row_index + w;
        UNSAFE_TODO(plane_ptr[index]) = static_cast<uint8_t>(w ^ h);
      }
    }
  }
}

TEST(VideoFrameMac, CorrectlyWrapsFramesWithPadding) {
  const gfx::Size coded_size(kWidth, kHeight);  // 64x48
  const gfx::Rect visible_rect(
      kVisibleRectOffset, kVisibleRectOffset, kWidth - 2 * kVisibleRectOffset,
      kHeight - 2 * kVisibleRectOffset);  // (8, 8, 48, 32)
  auto frame =
      VideoFrame::CreateFrame(PIXEL_FORMAT_I420, coded_size, visible_rect,
                              visible_rect.size(), kTimestamp);
  ASSERT_TRUE(frame);
  FillFrameWithPredictableValues(*frame);

  auto pb = WrapVideoFrameInCVPixelBuffer(frame);
  ASSERT_TRUE(pb.get());
  EXPECT_EQ(kCVPixelFormatType_420YpCbCr8Planar,
            CVPixelBufferGetPixelFormatType(pb.get()));

  // 1. CVPixelBuffer should reflect the full CODED size under Approach #2
  EXPECT_EQ(coded_size.width(),
            static_cast<int>(CVPixelBufferGetWidth(pb.get())));
  EXPECT_EQ(coded_size.height(),
            static_cast<int>(CVPixelBufferGetHeight(pb.get())));

  // 2. Retrieve and verify the Clean Aperture crop dict. Offset is relative to
  // the image center: 8 - (64 - 48) / 2.0 = 0, 8 - (48 - 32) / 2.0 = 0.
  ExpectCleanAperture(pb.get(), visible_rect.width(), visible_rect.height(),
                      /*expected_horizontal_offset=*/0.0,
                      /*expected_vertical_offset=*/0.0);

  CVPixelBufferLockBaseAddress(pb.get(), 0);
  for (size_t i = 0; i < VideoFrame::NumPlanes(frame->format()); ++i) {
    // 3. Plane dimensions in CVPixelBuffer should reflect the full coded size
    const gfx::Size plane_size =
        VideoFrame::PlaneSize(frame->format(), i, coded_size);
    EXPECT_EQ(plane_size.width(),
              static_cast<int>(CVPixelBufferGetWidthOfPlane(pb.get(), i)));
    EXPECT_EQ(plane_size.height(),
              static_cast<int>(CVPixelBufferGetHeightOfPlane(pb.get(), i)));

    uint8_t* plane_ptr = reinterpret_cast<uint8_t*>(
        CVPixelBufferGetBaseAddressOfPlane(pb.get(), i));

    // 4. Pointer should match frame->data() instead of frame->visible_data()
    ASSERT_EQ(frame->data(i), plane_ptr);

    const size_t stride =
        static_cast<size_t>(CVPixelBufferGetBytesPerRowOfPlane(pb.get(), i));
    ASSERT_EQ(frame->stride(i), stride);

    // 5. Verify pixel contents across the full coded frame
    auto frame_data = frame->data_span(i);
    for (int h = 0; h < plane_size.height(); ++h) {
      const int row_index = h * stride;
      for (int w = 0; w < plane_size.width(); ++w) {
        const int index = row_index + w;
        EXPECT_EQ(static_cast<uint8_t>(w ^ h), frame_data[index]);
      }
    }
  }
  CVPixelBufferUnlockBaseAddress(pb.get(), 0);
}

TEST(VideoFrameMac, DoesNotPropagateCleanApertureToSharedIOSurface) {
  auto source_pb = CreateIOSurfaceBackedPixelBuffer();
  ASSERT_TRUE(source_pb.get());
  IOSurfaceRef io_surface = CVPixelBufferGetIOSurface(source_pb.get());
  ASSERT_TRUE(io_surface);

  const gfx::Size coded_size(kWidth, kHeight);
  const gfx::Rect crop_a(0, 0, 48, 32);
  const gfx::Rect crop_b(16, 16, 32, 16);
  auto frame_a = VideoFrame::CreateFrame(PIXEL_FORMAT_NV12, coded_size, crop_a,
                                         crop_a.size(), kTimestamp);
  auto frame_b = VideoFrame::CreateFrame(PIXEL_FORMAT_NV12, coded_size, crop_b,
                                         crop_b.size(), kTimestamp);
  ASSERT_TRUE(frame_a);
  ASSERT_TRUE(frame_b);

  auto pb_a = WrapIOSurfaceInCVPixelBuffer(*frame_a, io_surface);
  auto pb_b = WrapIOSurfaceInCVPixelBuffer(*frame_b, io_surface);
  ASSERT_TRUE(pb_a.get());
  ASSERT_TRUE(pb_b.get());

  // Each wrapper must keep its own crop even though they share an IOSurface.
  // Horizontal offset: x - (coded_width - crop_width) / 2.
  // crop_a: 0 - (64 - 48) / 2.0 = -8
  // crop_b: 16 - (64 - 32) / 2.0 = 0
  ExpectCleanAperture(pb_a.get(), crop_a.width(), crop_a.height(), -8.0, -8.0);
  ExpectCleanAperture(pb_b.get(), crop_b.width(), crop_b.height(), 0.0, 0.0);

  // A later wrap with no crop must not inherit a previous wrapper's aperture
  // from the shared IOSurface.
  auto frame_full =
      VideoFrame::CreateFrame(PIXEL_FORMAT_NV12, coded_size,
                              gfx::Rect(coded_size), coded_size, kTimestamp);
  ASSERT_TRUE(frame_full);
  auto pb_full = WrapIOSurfaceInCVPixelBuffer(*frame_full, io_surface);
  ASSERT_TRUE(pb_full.get());
  EXPECT_FALSE(
      CVBufferHasAttachment(pb_full.get(), kCVImageBufferCleanApertureKey));
}

TEST(VideoFrameMac, WrapIOSurfaceRejectsMismatchedDimensions) {
  auto source_pb = CreateIOSurfaceBackedPixelBuffer();
  ASSERT_TRUE(source_pb.get());
  IOSurfaceRef io_surface = CVPixelBufferGetIOSurface(source_pb.get());
  ASSERT_TRUE(io_surface);

  for (const gfx::Size& mismatched_size :
       {gfx::Size(kWidth * 2, kHeight), gfx::Size(kWidth, kHeight / 2)}) {
    auto frame = VideoFrame::CreateFrame(PIXEL_FORMAT_NV12, mismatched_size,
                                         gfx::Rect(mismatched_size),
                                         mismatched_size, kTimestamp);
    ASSERT_TRUE(frame);
    EXPECT_FALSE(WrapIOSurfaceInCVPixelBuffer(*frame, io_surface));
  }
}

TEST(VideoFrameMac, CopiesOutOfOrderPlanarFrames) {
  // Regression test for crbug.com/597318759: NV12 frame with CbCr placed
  // before Y must be copied into a fresh CoreVideo-owned CVPixelBuffer rather
  // than wrapped zero-copy.
  const gfx::Size coded_size(kWidth, kHeight);
  const size_t y_stride = kWidth;
  const size_t y_size = y_stride * kHeight;
  const size_t uv_stride = kWidth;
  const size_t uv_rows =
      VideoFrame::Rows(VideoFrame::Plane::kUV, PIXEL_FORMAT_NV12, kHeight);
  const size_t uv_size = uv_stride * uv_rows;

  std::vector<uint8_t> buffer(uv_size + y_size);
  for (size_t i = 0; i < buffer.size(); ++i) {
    buffer[i] = static_cast<uint8_t>((i * 13 + 7) & 0xFF);
  }

  auto layout = VideoFrameLayout::CreateWithPlanes(
      PIXEL_FORMAT_NV12, coded_size,
      {ColorPlaneLayout(y_stride, /*offset=*/uv_size, y_size),
       ColorPlaneLayout(uv_stride, /*offset=*/0, uv_size)});
  ASSERT_TRUE(layout);

  int instances_destroyed = 0;
  auto frame = VideoFrame::WrapExternalDataWithLayout(
      *layout, gfx::Rect(coded_size), coded_size, buffer, kTimestamp);
  ASSERT_TRUE(frame);
  frame->AddDestructionObserver(
      base::BindOnce(&Increment, &instances_destroyed));

  auto pb = WrapVideoFrameInCVPixelBuffer(frame);
  ExpectCopiedPixelBufferMatchesFrame(
      pb.get(), *frame, kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange);

  // Because the data was copied, dropping `frame` must not be kept alive by
  // `pb` (ensuring no extra refcount leak).
  frame = nullptr;
  EXPECT_EQ(1, instances_destroyed);
  pb.reset();
  EXPECT_EQ(1, instances_destroyed);
}

TEST(VideoFrameMac, CopiesOverlappingPlanarFrames) {
  const gfx::Size coded_size(kWidth, kHeight);
  const size_t y_stride = kWidth;
  const size_t y_size = y_stride * kHeight;
  const size_t uv_stride = kWidth;
  const size_t uv_rows =
      VideoFrame::Rows(VideoFrame::Plane::kUV, PIXEL_FORMAT_NV12, kHeight);
  const size_t uv_size = uv_stride * uv_rows;

  std::vector<uint8_t> buffer(y_size);
  for (size_t i = 0; i < buffer.size(); ++i) {
    buffer[i] = static_cast<uint8_t>((i * 5 + 3) & 0xFF);
  }

  // Both Y and CbCr start at offset 0 (overlapping).
  auto layout = VideoFrameLayout::CreateWithPlanes(
      PIXEL_FORMAT_NV12, coded_size,
      {ColorPlaneLayout(y_stride, /*offset=*/0, y_size),
       ColorPlaneLayout(uv_stride, /*offset=*/0, uv_size)});
  ASSERT_TRUE(layout);

  auto frame = VideoFrame::WrapExternalDataWithLayout(
      *layout, gfx::Rect(coded_size), coded_size, buffer, kTimestamp);
  ASSERT_TRUE(frame);

  auto pb = WrapVideoFrameInCVPixelBuffer(frame);
  ExpectCopiedPixelBufferMatchesFrame(
      pb.get(), *frame, kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange);
}

TEST(VideoFrameMac, CopiesNonContiguousPlanarFrames) {
  const gfx::Size coded_size(kWidth, kHeight);
  const size_t y_stride = kWidth;
  const size_t uv_stride = kWidth / 2;
  std::vector<uint8_t> y_plane(y_stride * kHeight, 0x11);
  std::vector<uint8_t> u_plane(uv_stride * (kHeight / 2), 0x22);
  std::vector<uint8_t> v_plane(uv_stride * (kHeight / 2), 0x33);

  auto frame = VideoFrame::WrapExternalYuvData(
      PIXEL_FORMAT_I420, coded_size, gfx::Rect(coded_size), coded_size,
      y_stride, uv_stride, uv_stride, y_plane, u_plane, v_plane, kTimestamp);
  ASSERT_TRUE(frame);

  auto pb = WrapVideoFrameInCVPixelBuffer(frame);
  ExpectCopiedPixelBufferMatchesFrame(pb.get(), *frame,
                                      kCVPixelFormatType_420YpCbCr8Planar);
}

TEST(VideoFrameMac, CopiesOddDimensionPlanarFrames) {
  // Odd height NV12 frame (matching crbug.com/597318759's odd-height layout).
  {
    const gfx::Size coded_size(kWidth, kHeight + 1);  // 64x49
    const size_t y_stride = coded_size.width();
    const size_t y_rows = VideoFrame::Rows(
        VideoFrame::Plane::kY, PIXEL_FORMAT_NV12, coded_size.height());
    const size_t y_size = y_stride * y_rows;
    const size_t uv_stride = coded_size.width();
    const size_t uv_rows = VideoFrame::Rows(
        VideoFrame::Plane::kUV, PIXEL_FORMAT_NV12, coded_size.height());
    const size_t uv_size = uv_stride * uv_rows;

    std::vector<uint8_t> buffer(y_size + uv_size);
    for (size_t i = 0; i < buffer.size(); ++i) {
      buffer[i] = static_cast<uint8_t>((i * 7 + 1) & 0xFF);
    }

    auto layout = VideoFrameLayout::CreateWithPlanes(
        PIXEL_FORMAT_NV12, coded_size,
        {ColorPlaneLayout(y_stride, /*offset=*/0, y_size),
         ColorPlaneLayout(uv_stride, /*offset=*/y_size, uv_size)});
    ASSERT_TRUE(layout);

    auto frame = VideoFrame::WrapExternalDataWithLayout(
        *layout, gfx::Rect(coded_size), coded_size, buffer, kTimestamp);
    ASSERT_TRUE(frame);

    auto pb = WrapVideoFrameInCVPixelBuffer(frame);
    ExpectCopiedPixelBufferMatchesFrame(
        pb.get(), *frame, kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange);
  }

  // Odd width and height I420 frame.
  {
    const gfx::Size coded_size(kWidth - 1, kHeight + 1);  // 63x49
    const size_t y_stride = VideoFrame::RowBytes(
        VideoFrame::Plane::kY, PIXEL_FORMAT_I420, coded_size.width());
    const size_t y_rows = VideoFrame::Rows(
        VideoFrame::Plane::kY, PIXEL_FORMAT_I420, coded_size.height());
    const size_t y_size = y_stride * y_rows;
    const size_t uv_stride = VideoFrame::RowBytes(
        VideoFrame::Plane::kU, PIXEL_FORMAT_I420, coded_size.width());
    const size_t uv_rows = VideoFrame::Rows(
        VideoFrame::Plane::kU, PIXEL_FORMAT_I420, coded_size.height());
    const size_t uv_size = uv_stride * uv_rows;

    std::vector<uint8_t> buffer(y_size + 2 * uv_size);
    for (size_t i = 0; i < buffer.size(); ++i) {
      buffer[i] = static_cast<uint8_t>((i * 11 + 5) & 0xFF);
    }

    auto layout = VideoFrameLayout::CreateWithPlanes(
        PIXEL_FORMAT_I420, coded_size,
        {ColorPlaneLayout(y_stride, /*offset=*/0, y_size),
         ColorPlaneLayout(uv_stride, /*offset=*/y_size, uv_size),
         ColorPlaneLayout(uv_stride, /*offset=*/y_size + uv_size, uv_size)});
    ASSERT_TRUE(layout);

    auto frame = VideoFrame::WrapExternalDataWithLayout(
        *layout, gfx::Rect(coded_size), coded_size, buffer, kTimestamp);
    ASSERT_TRUE(frame);

    auto pb = WrapVideoFrameInCVPixelBuffer(frame);
    ExpectCopiedPixelBufferMatchesFrame(pb.get(), *frame,
                                        kCVPixelFormatType_420YpCbCr8Planar);
  }
}

TEST(VideoFrameMac, CopiesFramesWithUndersizedFinalRow) {
  // Planar NV12 where stride > row_bytes and the backing buffer ends right
  // after the last row's active pixels (matching Mojo SHMEM validation).
  {
    const gfx::Size coded_size(kWidth, kHeight);
    const size_t y_row_bytes = kWidth;
    const size_t y_stride = kWidth * 2;
    const size_t y_size = (kHeight - 1) * y_stride + y_row_bytes;
    const size_t uv_rows =
        VideoFrame::Rows(VideoFrame::Plane::kUV, PIXEL_FORMAT_NV12, kHeight);
    const size_t uv_row_bytes = kWidth;
    const size_t uv_stride = kWidth * 2;
    const size_t uv_size = (uv_rows - 1) * uv_stride + uv_row_bytes;

    std::vector<uint8_t> buffer(y_size + uv_size);
    for (size_t i = 0; i < buffer.size(); ++i) {
      buffer[i] = static_cast<uint8_t>((i * 3 + 9) & 0xFF);
    }

    auto layout = VideoFrameLayout::CreateWithPlanes(
        PIXEL_FORMAT_NV12, coded_size,
        {ColorPlaneLayout(y_stride, /*offset=*/0, y_size),
         ColorPlaneLayout(uv_stride, /*offset=*/y_size, uv_size)});
    ASSERT_TRUE(layout);

    auto frame = VideoFrame::WrapExternalDataWithLayout(
        *layout, gfx::Rect(coded_size), coded_size, buffer, kTimestamp);
    ASSERT_TRUE(frame);

    auto pb = WrapVideoFrameInCVPixelBuffer(frame);
    ExpectCopiedPixelBufferMatchesFrame(
        pb.get(), *frame, kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange);
  }

  // Single-plane ARGB where stride > row_bytes and the final row has no
  // trailing stride padding.
  {
    const gfx::Size coded_size(kWidth, kHeight);
    const size_t row_bytes = VideoFrame::RowBytes(VideoFrame::Plane::kARGB,
                                                  PIXEL_FORMAT_ARGB, kWidth);
    const size_t stride = row_bytes + 64;
    const size_t size = (kHeight - 1) * stride + row_bytes;

    std::vector<uint8_t> buffer(size);
    for (size_t i = 0; i < buffer.size(); ++i) {
      buffer[i] = static_cast<uint8_t>((i * 17 + 2) & 0xFF);
    }

    auto layout = VideoFrameLayout::CreateWithPlanes(
        PIXEL_FORMAT_ARGB, coded_size,
        {ColorPlaneLayout(stride, /*offset=*/0, size)});
    ASSERT_TRUE(layout);

    auto frame = VideoFrame::WrapExternalDataWithLayout(
        *layout, gfx::Rect(coded_size), coded_size, buffer, kTimestamp);
    ASSERT_TRUE(frame);

    auto pb = WrapVideoFrameInCVPixelBuffer(frame);
    ExpectCopiedPixelBufferMatchesFrame(pb.get(), *frame,
                                        kCVPixelFormatType_32BGRA);
  }
}

TEST(VideoFrameMac, CopiesFramesWithOddVisibleRect) {
  const gfx::Size coded_size(kWidth, kHeight);  // 64x48
  const gfx::Rect visible_rect(1, 1, 47, 31);
  auto frame =
      VideoFrame::CreateFrame(PIXEL_FORMAT_NV12, coded_size, visible_rect,
                              visible_rect.size(), kTimestamp);
  ASSERT_TRUE(frame);
  FillFrameWithPredictableValues(*frame);

  auto pb = WrapVideoFrameInCVPixelBuffer(frame);
  ExpectCopiedPixelBufferMatchesFrame(
      pb.get(), *frame, kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange);
  // Horizontal offset: 1 - (64 - 47) / 2.0 = -7.5
  // Vertical offset: 1 - (48 - 31) / 2.0 = -7.5
  ExpectCleanAperture(pb.get(), visible_rect.width(), visible_rect.height(),
                      /*expected_horizontal_offset=*/-7.5,
                      /*expected_vertical_offset=*/-7.5);
}

TEST(VideoFrameMac, ZeroCopyWrapsFullStrideShmemWithPaddedStride) {
  // Simulate a Mojo-deserialized 854x480 I420 SHMEM frame whose strides are
  // 32-byte aligned (> row_bytes) and whose plane spans end at
  // `(rows - 1) * stride + row_bytes`.
  const gfx::Size coded_size(854, 480);
  const std::vector<size_t> strides =
      VideoFrame::ComputeStrides(PIXEL_FORMAT_I420, coded_size);
  ASSERT_EQ(strides.size(), 3u);
  const size_t y_rows =
      VideoFrame::Rows(VideoFrame::Plane::kY, PIXEL_FORMAT_I420, 480);
  const size_t uv_rows =
      VideoFrame::Rows(VideoFrame::Plane::kU, PIXEL_FORMAT_I420, 480);
  const size_t y_row_bytes =
      VideoFrame::RowBytes(VideoFrame::Plane::kY, PIXEL_FORMAT_I420, 854);
  const size_t uv_row_bytes =
      VideoFrame::RowBytes(VideoFrame::Plane::kU, PIXEL_FORMAT_I420, 854);
  ASSERT_GT(strides[0], y_row_bytes);
  ASSERT_GT(strides[1], uv_row_bytes);

  const size_t y_full = y_rows * strides[0];
  const size_t uv_full = uv_rows * strides[1];
  const size_t y_active = (y_rows - 1) * strides[0] + y_row_bytes;
  const size_t uv_active = (uv_rows - 1) * strides[1] + uv_row_bytes;

  auto make_shmem_frame = [&](size_t region_size) -> scoped_refptr<VideoFrame> {
    auto mapped = base::ReadOnlySharedMemoryRegion::Create(region_size);
    if (!mapped.IsValid()) {
      return nullptr;
    }
    auto writable = mapped.mapping.GetMemoryAsSpan<uint8_t>();
    for (size_t i = 0; i < writable.size(); ++i) {
      writable[i] = static_cast<uint8_t>((i * 3 + 1) & 0xFF);
    }
    mapped.mapping = {};
    auto ro_mapping = mapped.region.Map();
    if (!ro_mapping.IsValid()) {
      return nullptr;
    }

    auto layout = VideoFrameLayout::CreateWithPlanes(
        PIXEL_FORMAT_I420, coded_size,
        {ColorPlaneLayout(strides[0], /*offset=*/0, y_active),
         ColorPlaneLayout(strides[1], /*offset=*/y_full, uv_active),
         ColorPlaneLayout(strides[2], /*offset=*/y_full + uv_full, uv_active)});
    if (!layout) {
      return nullptr;
    }

    auto frame = VideoFrame::WrapExternalDataWithLayout(
        *layout, gfx::Rect(coded_size), coded_size,
        ro_mapping.GetMemoryAsSpan<uint8_t>(), kTimestamp);
    if (!frame) {
      return nullptr;
    }
    frame->BackWithOwnedSharedMemory(std::move(mapped.region),
                                     std::move(ro_mapping));
    return frame;
  };

  // When the SHMEM mapping covers full `rows * stride` on all planes, keep
  // zero-copy wrapping.
  {
    auto frame = make_shmem_frame(y_full + 2 * uv_full);
    ASSERT_TRUE(frame);
    base::apple::ScopedCFTypeRef<CVPixelBufferPoolRef> pool;
    auto pb = WrapVideoFrameInCVPixelBuffer(frame, &pool);
    ASSERT_TRUE(pb.get());
    EXPECT_EQ(pool.get(), nullptr);

    ASSERT_EQ(kCVReturnSuccess, CVPixelBufferLockBaseAddress(
                                    pb.get(), kCVPixelBufferLock_ReadOnly));
    for (size_t i = 0; i < 3; ++i) {
      EXPECT_EQ(frame->data(i),
                CVPixelBufferGetBaseAddressOfPlane(pb.get(), i));
    }
    CVPixelBufferUnlockBaseAddress(pb.get(), kCVPixelBufferLock_ReadOnly);
  }

  // When the SHMEM mapping ends right after the last plane's active pixels
  // (missing trailing stride padding), fall back to copying.
  {
    auto frame = make_shmem_frame(y_full + uv_full + uv_active);
    ASSERT_TRUE(frame);
    auto pb = WrapVideoFrameInCVPixelBuffer(frame);
    ExpectCopiedPixelBufferMatchesFrame(pb.get(), *frame,
                                        kCVPixelFormatType_420YpCbCr8Planar);
  }
}

TEST(VideoFrameMac, ReusesPixelBufferPoolAcrossCopiedFrames) {
  base::apple::ScopedCFTypeRef<CVPixelBufferPoolRef> pool;

  // Normal zero-copy frame must not lazily allocate the pool.
  {
    const gfx::Size size(kWidth, kHeight);
    auto frame = VideoFrame::CreateFrame(PIXEL_FORMAT_I420, size,
                                         gfx::Rect(size), size, kTimestamp);
    ASSERT_TRUE(frame);
    auto pb = WrapVideoFrameInCVPixelBuffer(frame, &pool);
    ASSERT_TRUE(pb.get());
    EXPECT_EQ(pool.get(), nullptr);
  }

  auto make_out_of_order_nv12 =
      [&](const gfx::Size& size, uint8_t seed,
          std::vector<uint8_t>& buffer) -> scoped_refptr<VideoFrame> {
    const size_t y_stride = static_cast<size_t>(size.width());
    const size_t y_rows = VideoFrame::Rows(VideoFrame::Plane::kY,
                                           PIXEL_FORMAT_NV12, size.height());
    const size_t y_size = y_stride * y_rows;
    const size_t uv_stride = static_cast<size_t>(size.width());
    const size_t uv_rows = VideoFrame::Rows(VideoFrame::Plane::kUV,
                                            PIXEL_FORMAT_NV12, size.height());
    const size_t uv_size = uv_stride * uv_rows;

    buffer.resize(uv_size + y_size);
    for (size_t i = 0; i < buffer.size(); ++i) {
      buffer[i] = static_cast<uint8_t>((i * 7 + seed) & 0xFF);
    }

    auto layout = VideoFrameLayout::CreateWithPlanes(
        PIXEL_FORMAT_NV12, size,
        {ColorPlaneLayout(y_stride, /*offset=*/uv_size, y_size),
         ColorPlaneLayout(uv_stride, /*offset=*/0, uv_size)});
    if (!layout) {
      return nullptr;
    }
    return VideoFrame::WrapExternalDataWithLayout(*layout, gfx::Rect(size),
                                                  size, buffer, kTimestamp);
  };

  // First copy-fallback frame lazily creates the pool. Hold a reference so the
  // address cannot be recycled when verifying pool recreation below.
  base::apple::ScopedCFTypeRef<CVPixelBufferPoolRef> first_pool;
  {
    std::vector<uint8_t> buffer;
    auto frame = make_out_of_order_nv12(gfx::Size(kWidth, kHeight), 1, buffer);
    ASSERT_TRUE(frame);
    auto pb = WrapVideoFrameInCVPixelBuffer(frame, &pool);
    ASSERT_NE(pool.get(), nullptr);
    first_pool = pool;
    ExpectCopiedPixelBufferMatchesFrame(
        pb.get(), *frame, kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange);
  }

  // Second copy-fallback frame with the same size and format reuses the pool
  // and overwrites recycled pixel data cleanly.
  {
    std::vector<uint8_t> buffer;
    auto frame = make_out_of_order_nv12(gfx::Size(kWidth, kHeight), 99, buffer);
    ASSERT_TRUE(frame);
    auto pb = WrapVideoFrameInCVPixelBuffer(frame, &pool);
    EXPECT_EQ(pool.get(), first_pool.get());
    ExpectCopiedPixelBufferMatchesFrame(
        pb.get(), *frame, kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange);
  }

  // A frame with different dimensions recreates the pool.
  {
    std::vector<uint8_t> buffer;
    auto frame =
        make_out_of_order_nv12(gfx::Size(kWidth, kHeight + 1), 42, buffer);
    ASSERT_TRUE(frame);
    auto pb = WrapVideoFrameInCVPixelBuffer(frame, &pool);
    ASSERT_NE(pool.get(), nullptr);
    EXPECT_NE(pool.get(), first_pool.get());
    ExpectCopiedPixelBufferMatchesFrame(
        pb.get(), *frame, kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange);
  }
}

}  // namespace media
