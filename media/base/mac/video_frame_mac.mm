// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/base/mac/video_frame_mac.h"

#include <CoreFoundation/CoreFoundation.h>
#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <array>
#include <optional>
#include <utility>
#include <vector>

#include "base/apple/bridging.h"
#include "base/apple/foundation_util.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/logging.h"
#include "base/memory/read_only_shared_memory_region.h"
#include "base/numerics/checked_math.h"
#include "base/strings/sys_string_conversions.h"
#include "media/base/color_plane_layout.h"
#include "media/base/mac/color_space_util_mac.h"
#include "media/base/media_switches.h"
#include "media/base/video_frame.h"
#include "media/base/video_frame_converter_internals.h"
#include "media/base/video_frame_layout.h"
#include "media/base/video_util.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/gpu_memory_buffer_handle.h"
#include "ui/gfx/hdr_metadata.h"
#include "ui/gfx/hdr_metadata_mac.h"

namespace media {

namespace {

// Maximum number of planes supported by this implementation.
constexpr size_t kMaxPlanes = 3;

enum class CVPixelFormatStorage {
  kUncompressed,
  kCompressed,
};

struct VideoFrameCVPixelFormatInfo {
  VideoPixelFormat video_format;
  OSType cv_pixel_format;
  gfx::ColorSpace::RangeID range;
  CVPixelFormatStorage storage = CVPixelFormatStorage::kUncompressed;
};

constexpr auto kVideoFrameCVPixelFormatInfos =
    std::to_array<VideoFrameCVPixelFormatInfo>({
        {
            PIXEL_FORMAT_ARGB,
            kCVPixelFormatType_32BGRA,
            gfx::ColorSpace::RangeID::LIMITED,
        },
        {
            PIXEL_FORMAT_ARGB,
            kCVPixelFormatType_32BGRA,
            gfx::ColorSpace::RangeID::FULL,
        },
        {
            PIXEL_FORMAT_XRGB,
            kCVPixelFormatType_32BGRA,
            gfx::ColorSpace::RangeID::LIMITED,
        },
        {
            PIXEL_FORMAT_XRGB,
            kCVPixelFormatType_32BGRA,
            gfx::ColorSpace::RangeID::FULL,
        },
        {
            PIXEL_FORMAT_I420,
            kCVPixelFormatType_420YpCbCr8Planar,
            gfx::ColorSpace::RangeID::LIMITED,
        },
        {
            PIXEL_FORMAT_I420,
            kCVPixelFormatType_420YpCbCr8PlanarFullRange,
            gfx::ColorSpace::RangeID::FULL,
        },
        {
            PIXEL_FORMAT_NV12,
            kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange,
            gfx::ColorSpace::RangeID::LIMITED,
        },
        {
            PIXEL_FORMAT_NV12,
            kCVPixelFormatType_420YpCbCr8BiPlanarFullRange,
            gfx::ColorSpace::RangeID::FULL,
        },
        {
            PIXEL_FORMAT_NV12,
            kCVPixelFormatType_Lossless_420YpCbCr8BiPlanarVideoRange,
            gfx::ColorSpace::RangeID::LIMITED,
            CVPixelFormatStorage::kCompressed,
        },
        {
            PIXEL_FORMAT_NV12,
            kCVPixelFormatType_Lossless_420YpCbCr8BiPlanarFullRange,
            gfx::ColorSpace::RangeID::FULL,
            CVPixelFormatStorage::kCompressed,
        },
        {
            PIXEL_FORMAT_NV12A,
            kCVPixelFormatType_420YpCbCr8VideoRange_8A_TriPlanar,
            gfx::ColorSpace::RangeID::LIMITED,
        },
        {
            PIXEL_FORMAT_NV16,
            kCVPixelFormatType_422YpCbCr8BiPlanarVideoRange,
            gfx::ColorSpace::RangeID::LIMITED,
        },
        {
            PIXEL_FORMAT_NV16,
            kCVPixelFormatType_422YpCbCr8BiPlanarFullRange,
            gfx::ColorSpace::RangeID::FULL,
        },
        {
            PIXEL_FORMAT_NV24,
            kCVPixelFormatType_444YpCbCr8BiPlanarVideoRange,
            gfx::ColorSpace::RangeID::LIMITED,
        },
        {
            PIXEL_FORMAT_NV24,
            kCVPixelFormatType_444YpCbCr8BiPlanarFullRange,
            gfx::ColorSpace::RangeID::FULL,
        },
        {
            PIXEL_FORMAT_P010LE,
            kCVPixelFormatType_420YpCbCr10BiPlanarVideoRange,
            gfx::ColorSpace::RangeID::LIMITED,
        },
        {
            PIXEL_FORMAT_P010LE,
            kCVPixelFormatType_420YpCbCr10BiPlanarFullRange,
            gfx::ColorSpace::RangeID::FULL,
        },
        {
            PIXEL_FORMAT_P010LE,
            kCVPixelFormatType_Lossless_420YpCbCr10PackedBiPlanarVideoRange,
            gfx::ColorSpace::RangeID::LIMITED,
            CVPixelFormatStorage::kCompressed,
        },
        {
            PIXEL_FORMAT_P010LE,
            kCVPixelFormatType_Lossless_420YpCbCr10PackedBiPlanarFullRange,
            gfx::ColorSpace::RangeID::FULL,
            CVPixelFormatStorage::kCompressed,
        },
        {
            PIXEL_FORMAT_P210LE,
            kCVPixelFormatType_422YpCbCr10BiPlanarVideoRange,
            gfx::ColorSpace::RangeID::LIMITED,
        },
        {
            PIXEL_FORMAT_P210LE,
            kCVPixelFormatType_422YpCbCr10BiPlanarFullRange,
            gfx::ColorSpace::RangeID::FULL,
        },
        {
            PIXEL_FORMAT_P210LE,
            kCVPixelFormatType_Lossless_422YpCbCr10PackedBiPlanarVideoRange,
            gfx::ColorSpace::RangeID::LIMITED,
            CVPixelFormatStorage::kCompressed,
        },
        {
            PIXEL_FORMAT_P410LE,
            kCVPixelFormatType_444YpCbCr10BiPlanarVideoRange,
            gfx::ColorSpace::RangeID::LIMITED,
        },
        {
            PIXEL_FORMAT_P410LE,
            kCVPixelFormatType_444YpCbCr10BiPlanarFullRange,
            gfx::ColorSpace::RangeID::FULL,
        },
    });

// CVPixelBuffer release callback. See |GetCvPixelBufferRepresentation()|.
void CvPixelBufferReleaseCallback(void* frame_ref,
                                  const void* data,
                                  size_t size,
                                  size_t num_planes,
                                  const void* planes[]) {
  free(const_cast<void*>(data));
  reinterpret_cast<const VideoFrame*>(frame_ref)->Release();
}

void CvPixelBufferReleaseBytesCallback(void* release_refcon, const void* data) {
  reinterpret_cast<const VideoFrame*>(release_refcon)->Release();
}

bool CvPixelBufferHasColorSpace(CVPixelBufferRef pixel_buffer) {
  return CVBufferHasAttachment(pixel_buffer, kCVImageBufferColorPrimariesKey) &&
         CVBufferHasAttachment(pixel_buffer,
                               kCVImageBufferTransferFunctionKey) &&
         CVBufferHasAttachment(pixel_buffer, kCVImageBufferYCbCrMatrixKey);
}

void SetCvPixelBufferColorSpace(const gfx::ColorSpace& frame_cs,
                                CVPixelBufferRef pixel_buffer) {
  // Apply required colorimetric attachments.
  CFStringRef primary, transfer, matrix;
  if (frame_cs.IsValid() &&
      GetImageBufferColorValues(frame_cs, &primary, &transfer, &matrix)) {
    CVBufferSetAttachment(pixel_buffer, kCVImageBufferColorPrimariesKey,
                          primary, kCVAttachmentMode_ShouldPropagate);
    CVBufferSetAttachment(pixel_buffer, kCVImageBufferTransferFunctionKey,
                          transfer, kCVAttachmentMode_ShouldPropagate);
    CVBufferSetAttachment(pixel_buffer, kCVImageBufferYCbCrMatrixKey, matrix,
                          kCVAttachmentMode_ShouldPropagate);
  } else if (!CvPixelBufferHasColorSpace(pixel_buffer)) {
    // RGB color spaces (MatrixID::RGB) intentionally fall through to the
    // BT.709 default here, as VideoToolbox performs the RGB->YUV conversion
    // using these colorimetric attachments.
    CVBufferSetAttachment(pixel_buffer, kCVImageBufferColorPrimariesKey,
                          kCVImageBufferColorPrimaries_ITU_R_709_2,
                          kCVAttachmentMode_ShouldPropagate);
    CVBufferSetAttachment(pixel_buffer, kCVImageBufferTransferFunctionKey,
                          kCVImageBufferTransferFunction_ITU_R_709_2,
                          kCVAttachmentMode_ShouldPropagate);
    CVBufferSetAttachment(pixel_buffer, kCVImageBufferYCbCrMatrixKey,
                          kCVImageBufferYCbCrMatrix_ITU_R_709_2,
                          kCVAttachmentMode_ShouldPropagate);
  }
}

void SetCvPixelBufferHdrMetadata(const gfx::HDRMetadata& hdr_metadata,
                                 CVPixelBufferRef pixel_buffer) {
  if (auto mdcv = gfx::GenerateMasteringDisplayColorVolume(
          hdr_metadata, /*fallback_to_defaults=*/false)) {
    CVBufferSetAttachment(pixel_buffer,
                          kCVImageBufferMasteringDisplayColorVolumeKey,
                          mdcv.get(), kCVAttachmentMode_ShouldPropagate);
  }
  if (auto clli = gfx::GenerateContentLightLevelInfo(hdr_metadata)) {
    CVBufferSetAttachment(pixel_buffer, kCVImageBufferContentLightLevelInfoKey,
                          clli.get(), kCVAttachmentMode_ShouldPropagate);
  }
}

void SetCvPixelBufferAttachments(const VideoFrame& frame,
                                 CVPixelBufferRef pixel_buffer) {
  SetCvPixelBufferColorSpace(frame.ColorSpace(), pixel_buffer);
  SetCvPixelBufferHdrMetadata(frame.hdr_metadata(), pixel_buffer);
}

void ApplyCvPixelBufferCleanApertureIfNeeded(const VideoFrame& frame,
                                             CVPixelBufferRef pixel_buffer) {
  const auto& coded_size = frame.coded_size();
  const auto& visible_rect = frame.visible_rect();
  if (visible_rect == gfx::Rect(coded_size)) {
    return;
  }

  // Unlike our visible rect, the clean aperture offsets are relative to the
  // center of image. There's not a lot of documentation on this calculation,
  // but see crabby_avifCleanApertureBoxConvertCropRect() for another impl.
  double horizontal_offset =
      visible_rect.x() - (coded_size.width() - visible_rect.width()) / 2.0;
  double vertical_offset =
      visible_rect.y() - (coded_size.height() - visible_rect.height()) / 2.0;
  NSDictionary* clean_aperture = @{
    base::apple::CFToNSPtrCast(kCVImageBufferCleanApertureWidthKey) :
        @(visible_rect.width()),
    base::apple::CFToNSPtrCast(kCVImageBufferCleanApertureHeightKey) :
        @(visible_rect.height()),
    base::apple::CFToNSPtrCast(kCVImageBufferCleanApertureHorizontalOffsetKey) :
        @(horizontal_offset),
    base::apple::CFToNSPtrCast(kCVImageBufferCleanApertureVerticalOffsetKey) :
        @(vertical_offset)
  };
  // Do not propagate. A propagating attachment is written back to the backing
  // IOSurface, so concurrent wrappers of the same capture surface (e.g.
  // multiple encoders with different visible rects) would overwrite each
  // other's crop and flicker. The crop is a property of this VideoFrame wrap,
  // not of the shared surface.
  CVBufferSetAttachment(pixel_buffer, kCVImageBufferCleanApertureKey,
                        base::apple::NSToCFPtrCast(clean_aperture),
                        kCVAttachmentMode_ShouldNotPropagate);
}

bool CanWrapFrameZeroCopy(const VideoFrame& frame) {
  const size_t num_planes = VideoFrame::NumPlanes(frame.format());
  if (num_planes == 0) {
    return false;
  }

  // Planar CVPixelBuffers wrapped via CVPixelBufferCreateWithPlanarBytes() use
  // a dummy heap descriptor with `dataSize = 0`. VideoToolbox derives plane
  // sizes from adjacent plane base addresses (and `baseAddress + dataSize` for
  // the last plane), so out-of-order, overlapping, or non-contiguous planes
  // cause plane-size underflow/over-estimation, and odd dimensions or odd crop
  // rectangles can cause pixel-transfer kernels to round up and read past a
  // plane's end (crbug.com/597318759).
  const gfx::Size& coded_size = frame.coded_size();
  const gfx::Rect& visible_rect = frame.visible_rect();
  if (num_planes > 1 &&
      ((coded_size.width() & 1) != 0 || (coded_size.height() & 1) != 0 ||
       (visible_rect.x() & 1) != 0 || (visible_rect.y() & 1) != 0 ||
       (visible_rect.width() & 1) != 0 || (visible_rect.height() & 1) != 0)) {
    return false;
  }

  const bool is_shmem = frame.storage_type() == VideoFrame::STORAGE_SHMEM &&
                        frame.shm_region() && frame.shm_region()->IsValid() &&
                        frame.layout().planes().size() == num_planes;
  const size_t shm_size = is_shmem ? frame.shm_region()->GetSize() : 0;
  uintptr_t shm_base = 0;

  uintptr_t expected_next_plane = 0;
  for (size_t i = 0; i < num_planes; ++i) {
    const int rows = frame.rows(i);
    const int row_bytes = frame.row_bytes(i);
    const size_t stride = frame.stride(i);
    if (rows <= 0 || row_bytes <= 0 ||
        stride < static_cast<size_t>(row_bytes)) {
      return false;
    }

    // CoreVideo requires every row (including the final row) to have full
    // `stride` readable bytes (crbug.com/513103345).
    const auto required_bytes_checked =
        base::CheckMul(static_cast<size_t>(rows), stride);
    const auto active_bytes_checked =
        base::CheckAdd(base::CheckMul(static_cast<size_t>(rows - 1), stride),
                       static_cast<size_t>(row_bytes));
    if (!required_bytes_checked.IsValid() || !active_bytes_checked.IsValid()) {
      return false;
    }
    const size_t required_bytes = required_bytes_checked.ValueOrDie();
    const base::span<const uint8_t> plane_span = frame.data_span(i);
    if (plane_span.size() < active_bytes_checked.ValueOrDie()) {
      return false;
    }
    const uintptr_t plane_start =
        reinterpret_cast<uintptr_t>(plane_span.data());

    if (is_shmem) {
      const size_t plane_offset = frame.layout().planes()[i].offset;
      if (plane_start < plane_offset) {
        return false;
      }
      const uintptr_t derived_base = plane_start - plane_offset;
      if (i == 0) {
        shm_base = derived_base;
      } else if (derived_base != shm_base) {
        return false;
      }
    }

    size_t plane_byte_size = plane_span.size();
    if (plane_byte_size < required_bytes) {
      // Mojo SHMEM deserialization sizes each plane to
      // `(rows - 1) * stride + row_bytes` even when the backing shared memory
      // mapping includes trailing stride padding on the final row (for
      // example, 32-byte aligned strides on 854x480). Allow zero-copy when the
      // shared memory mapping provably covers the full `rows * stride` bytes.
      if (!is_shmem) {
        return false;
      }
      const auto plane_end_offset =
          base::CheckAdd(frame.layout().planes()[i].offset, required_bytes);
      if (!plane_end_offset.IsValid() ||
          plane_end_offset.ValueOrDie() > shm_size) {
        return false;
      }
      plane_byte_size = required_bytes;
    }

    if (num_planes > 1) {
      if (i > 0 && plane_start != expected_next_plane) {
        return false;
      }
      const auto plane_end = base::CheckAdd(plane_start, plane_byte_size);
      if (!plane_end.IsValid()) {
        return false;
      }
      expected_next_plane = plane_end.ValueOrDie();
    }
  }
  return true;
}

bool PoolMatchesAttributes(CVPixelBufferPoolRef pool,
                           const gfx::Size& coded_size,
                           OSType cv_format) {
  if (!pool) {
    return false;
  }
  CFDictionaryRef attrs = CVPixelBufferPoolGetPixelBufferAttributes(pool);
  if (!attrs) {
    return false;
  }
  auto get_int64 = [attrs](CFStringRef key) -> std::optional<int64_t> {
    CFNumberRef num =
        base::apple::GetValueFromDictionary<CFNumberRef>(attrs, key);
    if (!num) {
      return std::nullopt;
    }
    int64_t value = 0;
    if (!CFNumberGetValue(num, kCFNumberSInt64Type, &value)) {
      return std::nullopt;
    }
    return value;
  };
  return get_int64(kCVPixelBufferPixelFormatTypeKey) == int64_t{cv_format} &&
         get_int64(kCVPixelBufferWidthKey) == coded_size.width() &&
         get_int64(kCVPixelBufferHeightKey) == coded_size.height();
}

base::apple::ScopedCFTypeRef<CVPixelBufferRef> AllocatePixelBufferForCopy(
    const gfx::Size& coded_size,
    OSType cv_format,
    base::apple::ScopedCFTypeRef<CVPixelBufferPoolRef>* pixel_buffer_pool) {
  base::apple::ScopedCFTypeRef<CVPixelBufferRef> pixel_buffer;
  if (!pixel_buffer_pool) {
    CVReturn result = CVPixelBufferCreate(
        kCFAllocatorDefault, coded_size.width(), coded_size.height(), cv_format,
        /*pixelBufferAttributes=*/nullptr, pixel_buffer.InitializeInto());
    if (result != kCVReturnSuccess) {
      DLOG(ERROR) << "CVPixelBufferCreate failed: " << result;
      return base::apple::ScopedCFTypeRef<CVPixelBufferRef>(nullptr);
    }
    return pixel_buffer;
  }

  if (!PoolMatchesAttributes(pixel_buffer_pool->get(), coded_size, cv_format)) {
    if (*pixel_buffer_pool) {
      CVPixelBufferPoolFlush(pixel_buffer_pool->get(),
                             kCVPixelBufferPoolFlushExcessBuffers);
      pixel_buffer_pool->reset();
    }
    NSDictionary* pixel_buffer_attributes = @{
      base::apple::CFToNSPtrCast(kCVPixelBufferPixelFormatTypeKey) :
          @(cv_format),
      base::apple::CFToNSPtrCast(kCVPixelBufferWidthKey) :
          @(coded_size.width()),
      base::apple::CFToNSPtrCast(kCVPixelBufferHeightKey) :
          @(coded_size.height()),
    };
    CVReturn pool_result = CVPixelBufferPoolCreate(
        kCFAllocatorDefault, /*poolAttributes=*/nullptr,
        base::apple::NSToCFPtrCast(pixel_buffer_attributes),
        pixel_buffer_pool->InitializeInto());
    if (pool_result != kCVReturnSuccess) {
      DLOG(ERROR) << "CVPixelBufferPoolCreate failed: " << pool_result;
      pixel_buffer_pool->reset();
      return base::apple::ScopedCFTypeRef<CVPixelBufferRef>(nullptr);
    }
  }

  CVReturn result = CVPixelBufferPoolCreatePixelBuffer(
      kCFAllocatorDefault, pixel_buffer_pool->get(),
      pixel_buffer.InitializeInto());
  if (result != kCVReturnSuccess) {
    DLOG(ERROR) << "CVPixelBufferPoolCreatePixelBuffer failed: " << result;
    return base::apple::ScopedCFTypeRef<CVPixelBufferRef>(nullptr);
  }
  return pixel_buffer;
}

bool CopyPlanesToLockedCVPixelBuffer(scoped_refptr<VideoFrame> frame,
                                     CVPixelBufferRef pixel_buffer) {
  const VideoPixelFormat format = frame->format();
  const gfx::Size& coded_size = frame->coded_size();
  const size_t num_planes = VideoFrame::NumPlanes(format);
  if (num_planes == 0 || num_planes > kMaxPlanes) {
    return false;
  }
  const bool is_planar = CVPixelBufferIsPlanar(pixel_buffer);
  if (num_planes == 1) {
    if (is_planar) {
      return false;
    }
  } else {
    if (!is_planar || CVPixelBufferGetPlaneCount(pixel_buffer) != num_planes) {
      return false;
    }
  }

  // Validate source spans before calling CopyVisiblePlanes(), since
  // VideoFrame::GetVisiblePlaneData() CHECKs span bounds.
  for (size_t i = 0; i < num_planes; ++i) {
    const int src_rows = frame->rows(i);
    const int row_bytes = frame->row_bytes(i);
    if (src_rows <= 0 || row_bytes <= 0 ||
        frame->stride(i) < static_cast<size_t>(row_bytes)) {
      return false;
    }
    const auto src_required = base::CheckAdd(
        base::CheckMul(static_cast<size_t>(src_rows - 1), frame->stride(i)),
        static_cast<size_t>(row_bytes));
    if (!src_required.IsValid() ||
        frame->data_span(i).size() < src_required.ValueOrDie()) {
      return false;
    }
  }

  std::vector<ColorPlaneLayout> dst_layouts;
  dst_layouts.reserve(num_planes);
  std::array<base::span<uint8_t>, kMaxPlanes> dst_spans;
  for (size_t i = 0; i < num_planes; ++i) {
    uint8_t* dst_ptr = static_cast<uint8_t*>(
        is_planar ? CVPixelBufferGetBaseAddressOfPlane(pixel_buffer, i)
                  : CVPixelBufferGetBaseAddress(pixel_buffer));
    const size_t dst_stride =
        is_planar ? CVPixelBufferGetBytesPerRowOfPlane(pixel_buffer, i)
                  : CVPixelBufferGetBytesPerRow(pixel_buffer);
    const size_t dst_height =
        is_planar ? CVPixelBufferGetHeightOfPlane(pixel_buffer, i)
                  : CVPixelBufferGetHeight(pixel_buffer);
    const size_t src_rows = static_cast<size_t>(frame->rows(i));
    const size_t row_bytes = static_cast<size_t>(frame->row_bytes(i));
    const auto dst_plane_bytes = base::CheckMul(dst_height, dst_stride);
    if (!dst_ptr || dst_stride < row_bytes || dst_height < src_rows ||
        !dst_plane_bytes.IsValid()) {
      return false;
    }

    // SAFETY: `pixel_buffer` is locked for read/write access and CoreVideo
    // guarantees `dst_ptr` points to at least `dst_height * dst_stride` bytes.
    auto dst_plane = UNSAFE_BUFFERS(
        base::span<uint8_t>(dst_ptr, dst_plane_bytes.ValueOrDie()));
    dst_spans[i] = dst_plane;
    dst_layouts.emplace_back(dst_stride, /*offset=*/0, dst_plane.size());

    // Zero any trailing stride padding or extra rows so freshly allocated or
    // recycled pooled buffers never leave stale bytes outside active pixels.
    if (dst_stride > row_bytes) {
      for (size_t row = 0; row < src_rows; ++row) {
        std::ranges::fill(dst_plane.subspan(row * dst_stride + row_bytes,
                                            dst_stride - row_bytes),
                          uint8_t{0});
      }
    }
    if (dst_height > src_rows) {
      std::ranges::fill(dst_plane.subspan(src_rows * dst_stride), uint8_t{0});
    }
  }

  auto dst_layout =
      VideoFrameLayout::CreateWithPlanes(format, coded_size, dst_layouts);
  if (!dst_layout) {
    return false;
  }

  const gfx::Rect full_rect(coded_size);
  scoped_refptr<VideoFrame> dst_frame;
  if (num_planes == 1) {
    dst_frame = VideoFrame::WrapExternalDataWithLayout(
        *dst_layout, full_rect, coded_size, dst_spans[0], frame->timestamp());
  } else {
    dst_frame = VideoFrame::WrapExternalYuvDataWithLayout(
        *dst_layout, full_rect, coded_size, dst_spans[0], dst_spans[1],
        dst_spans[2], frame->timestamp());
  }
  if (!dst_frame) {
    return false;
  }

  // CopyVisiblePlanes() copies `visible_rect`, so wrap cropped inputs with the
  // full coded rect to preserve the exact coded pixels (the original
  // `visible_rect` is applied via clean aperture below).
  scoped_refptr<VideoFrame> src_frame = std::move(frame);
  if (src_frame->visible_rect() != full_rect) {
    src_frame = VideoFrame::WrapVideoFrame(std::move(src_frame), format,
                                           full_rect, coded_size);
    if (!src_frame) {
      return false;
    }
  }

  internals::CopyVisiblePlanes(*src_frame, *dst_frame);
  return true;
}

base::apple::ScopedCFTypeRef<CVPixelBufferRef> CopyVideoFrameToCVPixelBuffer(
    scoped_refptr<VideoFrame> frame,
    OSType cv_format,
    base::apple::ScopedCFTypeRef<CVPixelBufferPoolRef>* pixel_buffer_pool) {
  auto pixel_buffer = AllocatePixelBufferForCopy(frame->coded_size(), cv_format,
                                                 pixel_buffer_pool);
  if (!pixel_buffer) {
    return base::apple::ScopedCFTypeRef<CVPixelBufferRef>(nullptr);
  }

  CVReturn result = CVPixelBufferLockBaseAddress(pixel_buffer.get(), 0);
  if (result != kCVReturnSuccess) {
    DLOG(ERROR) << "CVPixelBufferLockBaseAddress failed: " << result;
    return base::apple::ScopedCFTypeRef<CVPixelBufferRef>(nullptr);
  }
  ApplyCvPixelBufferCleanApertureIfNeeded(*frame, pixel_buffer.get());
  SetCvPixelBufferAttachments(*frame, pixel_buffer.get());
  const bool copied =
      CopyPlanesToLockedCVPixelBuffer(std::move(frame), pixel_buffer.get());
  CVPixelBufferUnlockBaseAddress(pixel_buffer.get(), 0);
  if (!copied) {
    DLOG(ERROR) << "Failed to copy VideoFrame planes to CVPixelBuffer";
    return base::apple::ScopedCFTypeRef<CVPixelBufferRef>(nullptr);
  }

  return pixel_buffer;
}

}  // namespace

std::optional<OSType> CVPixelFormatForVideoFrame(
    VideoPixelFormat format,
    gfx::ColorSpace::RangeID range) {
  range = range == gfx::ColorSpace::RangeID::FULL
              ? gfx::ColorSpace::RangeID::FULL
              : gfx::ColorSpace::RangeID::LIMITED;
  const auto found = std::ranges::find_if(
      kVideoFrameCVPixelFormatInfos, [format, range](const auto& info) {
        return info.video_format == format && info.range == range &&
               info.storage == CVPixelFormatStorage::kUncompressed;
      });
  if (found == kVideoFrameCVPixelFormatInfos.end()) {
    return std::nullopt;
  }
  return found->cv_pixel_format;
}

bool IsAcceptableCvPixelFormat(VideoPixelFormat format,
                               OSType cv_pixel_format) {
  return std::ranges::any_of(kVideoFrameCVPixelFormatInfos,
                             [format, cv_pixel_format](const auto& info) {
                               return info.video_format == format &&
                                      info.cv_pixel_format == cv_pixel_format;
                             });
}

base::apple::ScopedCFTypeRef<CVPixelBufferRef> WrapIOSurfaceInCVPixelBuffer(
    const VideoFrame& frame,
    IOSurfaceRef io_surface) {
  base::apple::ScopedCFTypeRef<CVPixelBufferRef> pixel_buffer;
  CVReturn cv_return = CVPixelBufferCreateWithIOSurface(
      nullptr, io_surface, nullptr, pixel_buffer.InitializeInto());
  if (cv_return != kCVReturnSuccess) {
    DLOG(ERROR) << "CVPixelBufferCreateWithIOSurface failed: " << cv_return;
    pixel_buffer.reset();
  } else if (!IsAcceptableCvPixelFormat(
                 frame.format(),
                 CVPixelBufferGetPixelFormatType(pixel_buffer.get()))) {
    DLOG(ERROR) << "Dropping CVPixelBuffer w/ incorrect format.";
    pixel_buffer.reset();
  } else if (CVPixelBufferGetWidth(pixel_buffer.get()) !=
                 static_cast<size_t>(frame.coded_size().width()) ||
             CVPixelBufferGetHeight(pixel_buffer.get()) !=
                 static_cast<size_t>(frame.coded_size().height())) {
    DLOG(ERROR) << "Dropping CVPixelBuffer w/ mismatched dimensions.";
    pixel_buffer.reset();
  } else {
    SetCvPixelBufferAttachments(frame, pixel_buffer.get());
    ApplyCvPixelBufferCleanApertureIfNeeded(frame, pixel_buffer.get());
  }
  return pixel_buffer;
}

base::apple::ScopedCFTypeRef<CVPixelBufferRef> WrapVideoFrameInCVPixelBuffer(
    scoped_refptr<VideoFrame> frame,
    base::apple::ScopedCFTypeRef<CVPixelBufferPoolRef>* pixel_buffer_pool) {
  base::apple::ScopedCFTypeRef<CVPixelBufferRef> pixel_buffer;
  if (!frame) {
    return pixel_buffer;
  }

  const auto& coded_size = frame->coded_size();
  const bool crop_needed = frame->visible_rect() != gfx::Rect(coded_size);
  if (!crop_needed || base::FeatureList::IsEnabled(
                          kVTVideoEncodeAcceleratorOpaqueSharedImageEncode)) {
    // If the frame has a mappable SharedImage, yank out its IOSurface if it
    // exists.
    if (frame->HasMappableSharedImage()) {
      auto handle = frame->GetGpuMemoryBufferHandle();
      if (handle.type == gfx::GpuMemoryBufferType::IO_SURFACE_BUFFER) {
        CHECK(handle.io_surface());
        return WrapIOSurfaceInCVPixelBuffer(*frame, handle.io_surface().get());
      }
    }
  }

  // If the mappable SharedImage could not be wrapped above, map it and handle
  // it like a software frame. There is no memcpy here.
  if (frame->HasMappableSharedImage()) {
    frame = ConvertToMemoryMappedFrame(std::move(frame));
  }
  if (!frame || !frame->HasDirectCpuAccess()) {
    return pixel_buffer;
  }

  // Most VideoFrame YUV formats are 'YVU' ordered, which CVPixelBuffer does
  // not support. This means we effectively can only represent I420, the
  // biplanar NV12/NV16/NV24 and P010/P210/P410 family, and single-plane 32BGRA
  // (for ARGB/XRGB).
  // In addition, if the VideoFrame does not carry valid YCbCr colorimetric
  // information, standard video range and ITU Rec 709 primaries are assumed.
  const VideoPixelFormat video_frame_format = frame->format();
  auto range = frame->ColorSpace().GetRangeID();
  if (video_frame_format == PIXEL_FORMAT_NV12A &&
      range == gfx::ColorSpace::RangeID::FULL) {
    DVLOG(1) << "Full range NV12A is not supported by the OS.";
    range = gfx::ColorSpace::RangeID::LIMITED;
  }
  const std::optional<OSType> cv_format =
      CVPixelFormatForVideoFrame(video_frame_format, range);
  if (!cv_format) {
    DLOG(ERROR) << "Unsupported frame format: " << video_frame_format;
    return pixel_buffer;
  }

  DCHECK(IsAcceptableCvPixelFormat(video_frame_format, cv_format.value()));

  const size_t num_planes = VideoFrame::NumPlanes(video_frame_format);
  DCHECK_LE(num_planes, kMaxPlanes);

  if (!CanWrapFrameZeroCopy(*frame)) {
    return CopyVideoFrameToCVPixelBuffer(std::move(frame), cv_format.value(),
                                         pixel_buffer_pool);
  }

  CVReturn result;
  if (num_planes == 1) {
    // CVPixelBufferCreateWithPlanarBytes fails for nonplanar formats like
    // kCVPixelFormatType_32BGRA.
    result = CVPixelBufferCreateWithBytes(
        kCFAllocatorDefault, coded_size.width(), coded_size.height(),
        cv_format.value(), const_cast<uint8_t*>(frame->data(0)),
        frame->stride(0), &CvPixelBufferReleaseBytesCallback, frame.get(),
        nullptr, pixel_buffer.InitializeInto());
  } else {
    // Build arrays for each plane's data pointer, dimensions and byte
    // alignment.
    std::vector<void*> plane_ptrs(num_planes);
    std::vector<size_t> plane_widths(num_planes);
    std::vector<size_t> plane_heights(num_planes);
    std::vector<size_t> plane_bytes_per_row(num_planes);
    for (size_t plane_i = 0; plane_i < num_planes; ++plane_i) {
      plane_ptrs[plane_i] = const_cast<uint8_t*>(frame->data(plane_i));
      plane_widths[plane_i] = frame->columns(plane_i);
      plane_heights[plane_i] = frame->rows(plane_i);
      plane_bytes_per_row[plane_i] = frame->stride(plane_i);
    }

    // CVPixelBufferCreateWithPlanarBytes needs a dummy plane descriptor or the
    // release callback will not execute. The descriptor is freed in the
    // callback.
    void* descriptor =
        calloc(1, std::max(sizeof(CVPlanarPixelBufferInfo_YCbCrPlanar),
                           sizeof(CVPlanarPixelBufferInfo_YCbCrBiPlanar)));

    // Wrap the frame's data in a CVPixelBuffer. Because this is a C API, we
    // can't give it a smart pointer to the frame, so instead pass a raw pointer
    // and increment the frame's reference count manually.
    result = CVPixelBufferCreateWithPlanarBytes(
        kCFAllocatorDefault, coded_size.width(), coded_size.height(),
        cv_format.value(), descriptor, 0, num_planes, plane_ptrs.data(),
        plane_widths.data(), plane_heights.data(), plane_bytes_per_row.data(),
        &CvPixelBufferReleaseCallback, frame.get(), nullptr,
        pixel_buffer.InitializeInto());
    if (result != kCVReturnSuccess) {
      free(descriptor);
    }
  }
  if (result != kCVReturnSuccess) {
    DLOG(ERROR) << " CVPixelBufferCreate failed: " << result;
    return base::apple::ScopedCFTypeRef<CVPixelBufferRef>(nullptr);
  }

  // We must guarantee that every row of the CVPixelBuffer has the full stride,
  // so we can't directly pass visible_data() pointers in. We must instead pass
  // the full coded data along with the crop rect.
  ApplyCvPixelBufferCleanApertureIfNeeded(*frame, pixel_buffer.get());

  // The CVPixelBuffer now references the data of the frame, so increment its
  // reference count manually. The release callback set on the pixel buffer will
  // release the frame.
  frame->AddRef();
  SetCvPixelBufferAttachments(*frame, pixel_buffer.get());
  return pixel_buffer;
}

}  // namespace media
