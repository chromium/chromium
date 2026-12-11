// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/graphics/static_bitmap_image_transform.h"

#include <utility>

#include "base/compiler_specific.h"
#include "cc/paint/skia_paint_canvas.h"
#include "components/viz/common/resources/shared_image_format_utils.h"
#include "gpu/command_buffer/client/shared_image_interface.h"
#include "gpu/command_buffer/common/shared_image_usage.h"
#include "third_party/blink/renderer/platform/graphics/accelerated_static_bitmap_image.h"
#include "third_party/blink/renderer/platform/graphics/skia/skia_utils.h"
#include "third_party/blink/renderer/platform/graphics/unaccelerated_static_bitmap_image.h"
#include "third_party/blink/renderer/platform/transforms/affine_transform.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkSurface.h"
#include "ui/gfx/geometry/skia_conversions.h"

namespace blink {

namespace {

// Transformations of StaticBitmapImages have historically also converted them
// to N32 format. This function very cautiously only lifts this restriction for
// StaticBitmapImages that are already viz::SinglePlaneFormat::kRGBA_F16. This
// caution is a response to issues such as the one described in
// https://crrev.com/1364046.
viz::SharedImageFormat GetDestSharedImageFormat(
    viz::SharedImageFormat source_format) {
  if (source_format == viz::SinglePlaneFormat::kRGBA_F16) {
    return viz::SinglePlaneFormat::kRGBA_F16;
  }
  return GetN32FormatForCanvas();
}

void FlipSkPixmapInPlace(SkPixmap& pm, bool horizontal) {
  uint8_t* data = reinterpret_cast<uint8_t*>(pm.writable_addr());
  const size_t row_bytes = pm.rowBytes();
  const size_t pixel_bytes = pm.info().bytesPerPixel();
  if (horizontal) {
    for (int i = 0; i < pm.height() - 1; i++) {
      for (int j = 0; j < pm.width() / 2; j++) {
        size_t first_element = i * row_bytes + j * pixel_bytes;
        size_t last_element = i * row_bytes + (j + 1) * pixel_bytes;
        size_t bottom_element = (i + 1) * row_bytes - (j + 1) * pixel_bytes;
        UNSAFE_TODO(std::swap_ranges(&data[first_element], &data[last_element],
                                     &data[bottom_element]));
      }
    }
  } else {
    for (int i = 0; i < pm.height() / 2; i++) {
      size_t top_first_element = i * row_bytes;
      size_t top_last_element = (i + 1) * row_bytes;
      size_t bottom_first_element = (pm.height() - 1 - i) * row_bytes;
      UNSAFE_TODO(std::swap_ranges(&data[top_first_element],
                                   &data[top_last_element],
                                   &data[bottom_first_element]));
    }
  }
}

// Return the effective orientation of `source`, which may have been
// overridden by `params`.
ImageOrientation GetSourceOrientation(
    scoped_refptr<StaticBitmapImage> source,
    const StaticBitmapImageTransform::Params& params) {
  if (!params.orientation_from_image) {
    return ImageOrientationEnum::kOriginTopLeft;
  }
  return source->Orientation();
}

// Return the oriented size of `source`.
gfx::Size GetSourceSize(scoped_refptr<StaticBitmapImage> source,
                        const StaticBitmapImageTransform::Params& params) {
  gfx::Size source_size = source->GetSize();
  const auto source_orientation = GetSourceOrientation(source, params);

  return source_orientation.UsesWidthAsHeight()
             ? gfx::TransposeSize(source_size)
             : source_size;
}

void BlitToCanvas(cc::PaintCanvas& canvas,
                  cc::PaintImage& source_paint_image,
                  ImageOrientation source_orientation,
                  SkRect source_rect,
                  SkISize dest_size,
                  const StaticBitmapImageTransform::Params& options) {
  cc::PaintFlags paint;
  paint.setTargetedHdrHeadroom(
      cc::PaintFlags::TargetedHdrHeadroom::kDisableEverything);
  paint.setBlendMode(SkBlendMode::kSrc);
  if (options.flip_y) {
    if (source_orientation.UsesWidthAsHeight()) {
      canvas.translate(dest_size.width(), 0);
      canvas.scale(-1, 1);
    } else {
      canvas.translate(0, dest_size.height());
      canvas.scale(1, -1);
    }
  }
  canvas.drawImageRect(source_paint_image, source_rect, SkRect::Make(dest_size),
                       options.sampling, &paint,
                       SkCanvas::kStrict_SrcRectConstraint);
}

void ComputeSubsetParameters(scoped_refptr<StaticBitmapImage> source,
                             const StaticBitmapImageTransform::Params& params,
                             SkIRect& source_skrect,
                             SkIRect& source_skrect_valid,
                             SkISize& dest_sksize) {
  const gfx::Size source_size = GetSourceSize(source, params);
  const ImageOrientation source_orientation =
      GetSourceOrientation(source, params);
  gfx::Size unoriented_source_size = source_size;
  gfx::Size unoriented_dest_size = params.dest_size;
  if (source_orientation.UsesWidthAsHeight()) {
    unoriented_source_size = gfx::TransposeSize(unoriented_source_size);
    unoriented_dest_size = gfx::TransposeSize(unoriented_dest_size);
  }
  auto t = source_orientation.TransformFromDefault(
      gfx::SizeF(unoriented_source_size));
  const gfx::Rect source_rect_valid =
      gfx::IntersectRects(params.source_rect, gfx::Rect(source_size));

  const gfx::Rect unoriented_source_rect = t.MapRect(params.source_rect);
  const gfx::Rect unoriented_source_rect_valid = t.MapRect(source_rect_valid);

  source_skrect = gfx::RectToSkIRect(unoriented_source_rect);
  source_skrect_valid = gfx::RectToSkIRect(unoriented_source_rect_valid);
  dest_sksize = gfx::SizeToSkISize(unoriented_dest_size);
}

}  // namespace

// Perform the requested transformations on the CPU.
scoped_refptr<StaticBitmapImage> StaticBitmapImageTransform::ApplyUsingPixmap(
    scoped_refptr<StaticBitmapImage> source,
    const StaticBitmapImageTransform::Params& options) {
  auto source_paint_image = source->PaintImageForCurrentFrame();
  const auto source_orientation = GetSourceOrientation(source, options);

  // Compute the unoriented source and dest rects and sizes.
  SkIRect source_rect;
  SkIRect source_rect_valid;
  SkISize dest_size;
  ComputeSubsetParameters(source, options, source_rect, source_rect_valid,
                          dest_size);

  // Let `bm` be the image that we're manipulating step-by-step.
  SkBitmap bm;

  // Allocate the cropped source image.
  {
    SkAlphaType bm_alpha_type = source->GetAlphaType();
    if (bm_alpha_type != kOpaque_SkAlphaType) {
      if (options.premultiply_alpha) {
        bm_alpha_type = kPremul_SkAlphaType;
      } else {
        bm_alpha_type = kUnpremul_SkAlphaType;
      }
    }
    const auto bm_color_space =
        options.dest_color_space.value_or(source->GetColorSpace());
    const auto bm_info = SkImageInfo::Make(
        source_rect.size(),
        ToClosestSkColorType(
            GetDestSharedImageFormat(source->GetSharedImageFormat())),
        bm_alpha_type, bm_color_space.ToSkColorSpace());
    if (!bm.tryAllocPixels(bm_info)) {
      return nullptr;
    }
  }

  // Populate the cropped image by calling `readPixels`. This can also do alpha
  // conversion.
  {
    // Let `pm_valid_rect` be the intersection of `source_rect` with
    // `source_size`. It will be a subset of `bm`, and we wil read into it.
    SkIRect pm_valid_rect = SkIRect::MakeXYWH(
        source_rect_valid.x() - source_rect.x(),
        source_rect_valid.y() - source_rect.y(), source_rect_valid.width(),
        source_rect_valid.height());
    SkPixmap pm_valid;
    if (!source_rect_valid.isEmpty() &&
        !bm.pixmap().extractSubset(&pm_valid, pm_valid_rect)) {
      NOTREACHED();
    }
    if (!source_rect_valid.isEmpty()) {
      if (!source_paint_image.readPixels(pm_valid, source_rect_valid.x(),
                                         source_rect_valid.y())) {
        return nullptr;
      }
    }
  }

  // Apply scaling.
  if (bm.dimensions() != dest_size) {
    SkBitmap bm_scaled;
    if (!bm_scaled.tryAllocPixels(bm.info().makeDimensions(dest_size))) {
      return nullptr;
    }
    bm.pixmap().scalePixels(bm_scaled.pixmap(), options.sampling);
    bm = bm_scaled;
  }

  // Apply vertical flip by using a different ImageOrientation.
  if (options.flip_y) {
    SkPixmap pm = bm.pixmap();
    FlipSkPixmapInPlace(pm, source_orientation.UsesWidthAsHeight());
  }

  // Create the resulting SkImage.
  bm.setImmutable();
  auto dest_image = bm.asImage();

  // Strip the color space if requested.
  gfx::HDRMetadata dest_hdr_metadata = source->GetHdrMetadata();
  if (options.reinterpret_as_srgb) {
    dest_image = dest_image->reinterpretColorSpace(SkColorSpace::MakeSRGB());
    dest_hdr_metadata = gfx::HDRMetadata();
  }

  // Return the result.
  auto dest_paint_image =
      PaintImageBuilder::WithDefault()
          .set_id(cc::PaintImage::GetNextId())
          .set_image(std::move(dest_image), cc::PaintImage::GetNextContentId())
          .set_hdr_metadata(dest_hdr_metadata)
          .TakePaintImage();
  return UnacceleratedStaticBitmapImage::Create(std::move(dest_paint_image),
                                                source_orientation);
}

// Perform all transformations using a blit, which will result in a new
// premultiplied-alpha result.
scoped_refptr<StaticBitmapImage> StaticBitmapImageTransform::ApplyWithBlit(
    scoped_refptr<StaticBitmapImage> source,
    const StaticBitmapImageTransform::Params& options) {
  // This path will necessarily premultiply alpha.
  CHECK(options.premultiply_alpha);

  // Compute the parameters for the blit.
  const auto dest_format =
      GetDestSharedImageFormat(source->GetSharedImageFormat());

  // The spec requires that any pixels not copied from the source be transparent
  // black in the destination image. Thus, it is necessary that the destination
  // here be premul (i.e., preserve the initial transparency of the destination
  // image before the copy from the source), regardless of whether the source is
  // premul or opaque.
  const SkAlphaType dest_alpha_type = kPremul_SkAlphaType;
  const auto dest_color_space =
      options.dest_color_space.value_or(source->GetColorSpace());
  SkIRect source_rect;
  SkIRect source_rect_valid;
  SkISize dest_size;
  gfx::HDRMetadata dest_hdr_metadata = options.reinterpret_as_srgb
                                           ? gfx::HDRMetadata()
                                           : source->GetHdrMetadata();
  ComputeSubsetParameters(source, options, source_rect, source_rect_valid,
                          dest_size);

  // If `source` is accelerated and there is a context provider, try to create
  // an accelerated snapshot.
  auto source_paint_image = source->PaintImageForCurrentFrame();
  const auto source_orientation = GetSourceOrientation(source, options);
  if (source_paint_image.IsTextureBacked()) {
    CHECK(source->IsTextureBacked());
    auto* accelerated_source =
        static_cast<AcceleratedStaticBitmapImage*>(source.get());

    if (auto provider = accelerated_source->SkiaContextProviderWrapper()) {
      if (auto image = AcceleratedStaticBitmapImage::CreateFromRaster(
              gfx::Size(dest_size.width(), dest_size.height()), dest_format,
              dest_alpha_type, dest_color_space, dest_hdr_metadata, provider,
              gpu::Intersection(
                  source->GetSharedImage()->usage(),
                  AcceleratedStaticBitmapImage::kAllowedReadUsages),
              [&](cc::PaintCanvas& canvas) {
                BlitToCanvas(canvas, source_paint_image, source_orientation,
                             SkRect::Make(source_rect), dest_size, options);
              })) {
        image->SetOrientation(source_orientation);
        return image;
      }
    }
  }

  // If unable to create an accelerated snapshot, fall back to software.
  SkSurfaceProps surface_props;
  sk_sp<SkSurface> surface = SkSurfaces::Raster(
      SkImageInfo::Make(dest_size.width(), dest_size.height(),
                        ToClosestSkColorType(dest_format), dest_alpha_type,
                        dest_color_space.ToSkColorSpace()),
      &surface_props);
  if (!surface) {
    return nullptr;
  }

  // Perform the blit and return the drawn resource.
  cc::SkiaPaintCanvas canvas(surface->getCanvas());
  BlitToCanvas(canvas, source_paint_image, source_orientation,
               SkRect::Make(source_rect), dest_size, options);
  return UnacceleratedStaticBitmapImage::Create(
      surface->makeImageSnapshot(), source_orientation, dest_hdr_metadata);
}

// Apply the transformations indicated in `options` on `source`, and return the
// result. When possible, this will avoid creating a new object and backing,
// unless `force_copy` is specified, in which case it will always create a new
// object and backing.
scoped_refptr<StaticBitmapImage> StaticBitmapImageTransform::Apply(
    scoped_refptr<StaticBitmapImage> source,
    const StaticBitmapImageTransform::Params& options) {
  // It's not obvious what `reinterpret_as_srgb` should mean if we also specify
  // `dest_color_space`. Don't try to give an answer.
  if (options.dest_color_space) {
    CHECK(!options.reinterpret_as_srgb);
  }

  // Early-out for empty transformations.
  if (!source || options.source_rect.IsEmpty() || options.dest_size.IsEmpty()) {
    return nullptr;
  }

  const auto source_color_space = source->GetColorSpace();
  const bool needs_flip = options.flip_y;
  const bool needs_crop =
      options.source_rect != gfx::Rect(GetSourceSize(source, options));
  const bool needs_resize = options.source_rect.size() != options.dest_size;
  const bool needs_strip_orientation = !options.orientation_from_image;
  const bool needs_strip_color_space = options.reinterpret_as_srgb;
  const bool needs_convert_color_space =
      options.dest_color_space &&
      options.dest_color_space.value() != source_color_space;
  const bool needs_alpha_change =
      (source->GetAlphaType() == kUnpremul_SkAlphaType) !=
      (!options.premultiply_alpha);

  // If we aren't doing anything (and this wasn't a forced copy), just return
  // the original.
  if (!options.force_copy && !needs_flip && !needs_crop && !needs_resize &&
      !needs_strip_orientation && !needs_strip_color_space &&
      !needs_convert_color_space && !needs_alpha_change) {
    return source;
  }

  // Using a blit will premultiply content, so if unpremultiplied results are
  // requested, fall back to software. The test ImageBitmapTest.AvoidGPUReadback
  // expects this, even if the source had premultiplied alpha (in which case we
  // are falling back to the CPU for no increased precision).
  scoped_refptr<StaticBitmapImage> result =
      !options.premultiply_alpha ? ApplyUsingPixmap(source, options)
                                 : ApplyWithBlit(source, options);
  if (result) {
    result->SetOriginClean(source->OriginClean());
  }
  return result;
}

scoped_refptr<StaticBitmapImage> StaticBitmapImageTransform::Clone(
    scoped_refptr<StaticBitmapImage> source) {
  if (!source) {
    return nullptr;
  }
  StaticBitmapImageTransform::Params options;
  options.source_rect = gfx::Rect(GetSourceSize(source, options));
  options.dest_size = GetSourceSize(source, options);
  options.premultiply_alpha = source->GetAlphaType() != kUnpremul_SkAlphaType;
  options.force_copy = true;
  return Apply(source, options);
}

scoped_refptr<StaticBitmapImage>
StaticBitmapImageTransform::ConvertToColorSpace(
    scoped_refptr<StaticBitmapImage> source,
    const gfx::ColorSpace& color_space) {
  StaticBitmapImageTransform::Params options;
  options.source_rect = gfx::Rect(GetSourceSize(source, options));
  options.dest_size = GetSourceSize(source, options);
  options.premultiply_alpha = source->GetAlphaType() != kUnpremul_SkAlphaType;
  options.dest_color_space = color_space;
  return Apply(source, options);
}

}  // namespace blink
