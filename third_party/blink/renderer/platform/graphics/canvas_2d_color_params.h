// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_PLATFORM_GRAPHICS_CANVAS_2D_COLOR_PARAMS_H_
#define THIRD_PARTY_BLINK_RENDERER_PLATFORM_GRAPHICS_CANVAS_2D_COLOR_PARAMS_H_

#include "components/viz/common/resources/shared_image_format.h"
#include "third_party/blink/renderer/platform/graphics/predefined_color_space.h"
#include "third_party/blink/renderer/platform/platform_export.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"
#include "third_party/skia/include/core/SkColorSpace.h"
#include "third_party/skia/include/core/SkImageInfo.h"
#include "ui/gfx/hdr_metadata.h"

namespace blink {

enum class CanvasPixelFormat {
  kUint8,
  kF16,
};

// Return the viz::SharedImageFormat or SkColorType for a CanvasPixelFormat.
PLATFORM_EXPORT viz::SharedImageFormat CanvasPixelFormatToSharedImageFormat(
    CanvasPixelFormat pixel_format);
PLATFORM_EXPORT SkColorType
CanvasPixelFormatToSkColorType(CanvasPixelFormat pixel_format);

// Parameters used by CanvasRenderingContext2D and
// OffscreenCanvasRenderingContext2D.
class PLATFORM_EXPORT Canvas2DColorParams {
  DISALLOW_NEW();

 public:
  Canvas2DColorParams();
  Canvas2DColorParams(PredefinedColorSpace,
                      const gfx::HDRMetadata&,
                      CanvasPixelFormat,
                      bool has_alpha);

  PredefinedColorSpace ColorSpace() const { return color_space_; }
  CanvasPixelFormat PixelFormat() const { return pixel_format_; }
  SkAlphaType GetAlphaType() const {
    return has_alpha_ ? kPremul_SkAlphaType : kOpaque_SkAlphaType;
  }

  viz::SharedImageFormat GetSharedImageFormat() const;
  gfx::ColorSpace GetGfxColorSpace() const;
  const gfx::HDRMetadata& GetGfxHdrMetadata() const { return hdr_metadata_; }

 private:
  PredefinedColorSpace color_space_ = PredefinedColorSpace::kSRGB;
  gfx::HDRMetadata hdr_metadata_;
  CanvasPixelFormat pixel_format_ = CanvasPixelFormat::kUint8;
  bool has_alpha_ = true;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_PLATFORM_GRAPHICS_CANVAS_2D_COLOR_PARAMS_H_
