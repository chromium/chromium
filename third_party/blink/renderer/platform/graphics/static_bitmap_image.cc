// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/graphics/static_bitmap_image.h"

#include <utility>

#include "base/numerics/checked_math.h"
#include "gpu/command_buffer/client/gles2_interface.h"
#include "skia/ext/skia_utils_base.h"
#include "third_party/blink/renderer/platform/graphics/accelerated_static_bitmap_image.h"
#include "third_party/blink/renderer/platform/graphics/graphics_context.h"
#include "third_party/blink/renderer/platform/graphics/image_observer.h"
#include "third_party/blink/renderer/platform/graphics/paint/paint_image.h"
#include "third_party/blink/renderer/platform/graphics/unaccelerated_static_bitmap_image.h"
#include "third_party/blink/renderer/platform/transforms/affine_transform.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkBlendMode.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "third_party/skia/include/core/SkColorSpace.h"
#include "third_party/skia/include/core/SkImage.h"
#include "third_party/skia/include/core/SkImageInfo.h"
#include "third_party/skia/include/core/SkPaint.h"
#include "third_party/skia/include/core/SkPixmap.h"
#include "third_party/skia/include/core/SkSamplingOptions.h"
#include "third_party/skia/include/core/SkShader.h"
#include "third_party/skia/include/core/SkSurface.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "v8/include/v8.h"

namespace blink {

namespace {

// Returns a non-lazy software `SkImage` ready for oriented raster drawing.
// Materializes lazy-generated images up front via `paint_image.readPixels()` so
// decode or allocation failures return nullptr instead of being silently
// skipped by `SkCanvas::drawImage()` / `drawPaint()`. When `preserve_unpremul`
// is true and color spaces differ, converts color space via `readPixels()`
// because `makeRawShader()` bypasses color-space conversion.
sk_sp<SkImage> ResolveSourceImageForOrientation(const PaintImage& paint_image,
                                                const gfx::Size& coded_size,
                                                const SkPixmap& dst_pixmap,
                                                bool preserve_unpremul) {
  bool needs_cs_conversion = false;
  if (preserve_unpremul) {
    if (const SkColorSpace* dst_cs = dst_pixmap.colorSpace()) {
      const SkColorSpace* src_cs = paint_image.GetSkImageInfo().colorSpace();
      sk_sp<SkColorSpace> default_srgb =
          src_cs ? nullptr : SkColorSpace::MakeSRGB();
      needs_cs_conversion =
          !SkColorSpace::Equals(src_cs ? src_cs : default_srgb.get(), dst_cs);
    }
  }

  sk_sp<SkImage> sw_image =
      needs_cs_conversion ? nullptr : paint_image.GetSwSkImage();
  if (sw_image && !sw_image->isLazyGenerated()) {
    return sw_image;
  }
  if (!needs_cs_conversion && !sw_image) {
    return nullptr;
  }

  SkBitmap decoded;
  const SkImageInfo decode_info =
      needs_cs_conversion
          ? dst_pixmap.info().makeDimensions(gfx::SizeToSkISize(coded_size))
          : sw_image->imageInfo();
  if (!decoded.tryAllocPixels(decode_info) ||
      !paint_image.readPixels(decoded.pixmap(), 0, 0)) {
    return nullptr;
  }
  decoded.setImmutable();
  return decoded.asImage();
}

}  // namespace

scoped_refptr<StaticBitmapImage> StaticBitmapImage::Create(
    PaintImage image,
    ImageOrientation orientation) {
  DCHECK(!image.IsTextureBacked());
  return UnacceleratedStaticBitmapImage::Create(std::move(image), orientation);
}

scoped_refptr<StaticBitmapImage> StaticBitmapImage::Create(
    sk_sp<SkData> data,
    const SkImageInfo& info,
    const gfx::HDRMetadata& hdr_metadata,
    ImageOrientation orientation) {
  return UnacceleratedStaticBitmapImage::Create(
      SkImages::RasterFromData(info, std::move(data), info.minRowBytes()),
      orientation, hdr_metadata);
}

gfx::Size StaticBitmapImage::SizeWithConfig(SizeConfig config) const {
  gfx::Size size = GetSize();
  if (config.apply_orientation && orientation_.UsesWidthAsHeight())
    size.Transpose();
  return size;
}

Vector<uint8_t> StaticBitmapImage::CopyImageData(const SkImageInfo& info,
                                                 bool apply_orientation) {
  if (info.isEmpty())
    return {};
  PaintImage paint_image = PaintImageForCurrentFrame();
  if (paint_image.GetSkImageInfo().isEmpty())
    return {};

  wtf_size_t byte_length =
      base::checked_cast<wtf_size_t>(info.computeMinByteSize());
  if (byte_length > partition_alloc::MaxAllocationSize()) {
    return {};
  }
  Vector<uint8_t> dst_buffer(byte_length);
  const SkPixmap dst_pixmap =
      skia::MakeSkPixmap(info, dst_buffer, info.minRowBytes()).value();

  bool read_pixels_successful = paint_image.readPixels(dst_pixmap, 0, 0);
  DCHECK(read_pixels_successful);
  if (!read_pixels_successful)
    return {};

  // Orient the data, and re-read the pixels.
  if (apply_orientation && !HasDefaultOrientation()) {
    paint_image = Image::ResizeAndOrientImage(paint_image, Orientation(),
                                              gfx::Vector2dF(1, 1), 1,
                                              kInterpolationNone);
    read_pixels_successful = paint_image.readPixels(dst_pixmap, 0, 0);
    DCHECK(read_pixels_successful);
    if (!read_pixels_successful)
      return {};
  }

  return dst_buffer;
}

bool StaticBitmapImage::ReadPixelsWithOrientation(const SkPixmap& dst_pixmap) {
  PaintImage paint_image = PaintImageForCurrentFrame();
  if (!paint_image) {
    return false;
  }

  const gfx::Size oriented_size = PreferredDisplaySize();
  if (dst_pixmap.width() != oriented_size.width() ||
      dst_pixmap.height() != oriented_size.height() ||
      !dst_pixmap.writable_addr() || dst_pixmap.info().isEmpty() ||
      !dst_pixmap.info().validRowBytes(dst_pixmap.rowBytes())) {
    return false;
  }

  // Fast path: when no orientation transform is needed, delegate directly to
  // Skia's `readPixels` without wrapping a surface or shader.
  if (HasDefaultOrientation()) {
    return paint_image.readPixels(dst_pixmap, 0, 0);
  }

  const bool preserve_unpremul =
      paint_image.GetAlphaType() == kUnpremul_SkAlphaType &&
      dst_pixmap.alphaType() != kPremul_SkAlphaType;
  sk_sp<SkImage> sw_image = ResolveSourceImageForOrientation(
      paint_image, GetSize(), dst_pixmap, preserve_unpremul);
  if (!sw_image) {
    return false;
  }

  // When preserving unpremultiplied RGB (`kUnpremul` source into `kUnpremul` or
  // `kOpaque` destination), sample via `makeRawShader()` with `kSrc` blending
  // and wrap `kUnpremul` destinations as `kPremul` so Skia's raster pipeline
  // orients pixels in batch without premul/unpremul (which would zero RGB
  // channels where alpha is 0 and diverge from `readPixels()` for `kOpaque`).
  const SkImageInfo surface_info =
      preserve_unpremul && dst_pixmap.alphaType() == kUnpremul_SkAlphaType
          ? dst_pixmap.info().makeAlphaType(kPremul_SkAlphaType)
          : dst_pixmap.info();
  sk_sp<SkSurface> surface = SkSurfaces::WrapPixels(
      surface_info, dst_pixmap.writable_addr(), dst_pixmap.rowBytes());
  if (!surface) {
    return false;
  }

  SkCanvas* canvas = surface->getCanvas();
  canvas->concat(
      Orientation().TransformFromDefault(gfx::SizeF(oriented_size)).ToSkM44());
  SkPaint paint;
  paint.setBlendMode(SkBlendMode::kSrc);
  if (preserve_unpremul) {
    sk_sp<SkShader> raw_shader = sw_image->makeRawShader(SkSamplingOptions());
    if (!raw_shader) {
      return false;
    }
    paint.setShader(std::move(raw_shader));
    canvas->drawPaint(paint);
  } else {
    canvas->drawImage(sw_image, 0, 0, SkSamplingOptions(), &paint);
  }
  return true;
}

void StaticBitmapImage::DrawHelper(cc::PaintCanvas* canvas,
                                   const cc::PaintFlags& flags,
                                   const gfx::RectF& dst_rect,
                                   const gfx::RectF& src_rect,
                                   const ImageDrawOptions& draw_options,
                                   const PaintImage& image) {
  gfx::RectF adjusted_src_rect = src_rect;
  adjusted_src_rect.Intersect(gfx::RectF(image.width(), image.height()));

  if (dst_rect.IsEmpty() || adjusted_src_rect.IsEmpty())
    return;  // Nothing to draw.

  cc::PaintCanvasAutoRestore auto_restore(canvas, false);
  gfx::RectF adjusted_dst_rect = dst_rect;
  if (draw_options.respect_orientation &&
      orientation_ != ImageOrientationEnum::kDefault) {
    canvas->save();

    // ImageOrientation expects the origin to be at (0, 0)
    canvas->translate(adjusted_dst_rect.x(), adjusted_dst_rect.y());
    adjusted_dst_rect.set_origin(gfx::PointF());

    canvas->concat(
        orientation_.TransformFromDefault(adjusted_dst_rect.size()).ToSkM44());

    if (orientation_.UsesWidthAsHeight())
      adjusted_dst_rect.set_size(gfx::TransposeSize(adjusted_dst_rect.size()));
  }

  canvas->drawImageRect(image, gfx::RectFToSkRect(adjusted_src_rect),
                        gfx::RectFToSkRect(adjusted_dst_rect),
                        draw_options.sampling_options, &flags,
                        ToSkiaRectConstraint(draw_options.clamping_mode));
}

}  // namespace blink
