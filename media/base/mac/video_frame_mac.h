// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_BASE_MAC_VIDEO_FRAME_MAC_H_
#define MEDIA_BASE_MAC_VIDEO_FRAME_MAC_H_

#include <CoreVideo/CVPixelBuffer.h>
#include <CoreVideo/CVPixelBufferPool.h>
#include <IOSurface/IOSurfaceRef.h>

#include <optional>

#include "base/apple/scoped_cftyperef.h"
#include "base/memory/scoped_refptr.h"
#include "media/base/media_export.h"
#include "media/base/video_types.h"
#include "ui/gfx/color_space.h"

namespace media {

class VideoFrame;

// Returns the non-compressed `CVPixelFormatType` for `format` and `range`.
MEDIA_EXPORT std::optional<OSType> CVPixelFormatForVideoFrame(
    VideoPixelFormat format,
    gfx::ColorSpace::RangeID range);

// Returns whether `cv_pixel_format` is compatible with `format` for an
// IOSurface-backed `VideoFrame`, including supported lossless formats.
MEDIA_EXPORT bool IsAcceptableCvPixelFormat(VideoPixelFormat format,
                                            OSType cv_pixel_format);

// Wrap a VideoFrame's data in a CVPixelBuffer object. When the frame's memory
// layout is compatible with CoreVideo's zero-copy wrapping requirements, the
// frame's lifetime is extended for the duration of the pixel buffer's lifetime;
// otherwise the pixel data is copied into a newly allocated CVPixelBuffer.
//
// If `pixel_buffer_pool` is non-null and a copy is required, a pool matching
// the frame's coded size and pixel format is lazily created/reused in
// `*pixel_buffer_pool` to avoid repeated buffer allocations.
//
// The supported formats are ARGB, XRGB, I420, NV12, NV12A, NV16, NV24, P010LE,
// P210LE, and P410LE. A visible rect smaller than the coded size is represented
// with a clean-aperture attachment. If an unsupported frame is specified, null
// is returned.
MEDIA_EXPORT base::apple::ScopedCFTypeRef<CVPixelBufferRef>
WrapVideoFrameInCVPixelBuffer(
    scoped_refptr<VideoFrame> frame,
    base::apple::ScopedCFTypeRef<CVPixelBufferPoolRef>* pixel_buffer_pool =
        nullptr);

// Wraps IOSurface in a CVPixelBuffer, validates its format, and applies
// attachments from frame. Returns null if the IOSurface cannot be wrapped or
// its pixel format does not match frame.
MEDIA_EXPORT base::apple::ScopedCFTypeRef<CVPixelBufferRef>
WrapIOSurfaceInCVPixelBuffer(const VideoFrame& frame, IOSurfaceRef io_surface);

}  // namespace media

#endif  // MEDIA_BASE_MAC_VIDEO_FRAME_MAC_H_
