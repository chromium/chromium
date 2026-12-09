// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/graphics/canvas_2d_color_params.h"

#include "base/notreached.h"
#include "third_party/blink/renderer/platform/graphics/skia/skia_utils.h"

namespace blink {

viz::SharedImageFormat CanvasPixelFormatToSharedImageFormat(
    CanvasPixelFormat pixel_format) {
  switch (pixel_format) {
    case CanvasPixelFormat::kF16:
      return viz::SinglePlaneFormat::kRGBA_F16;
    case CanvasPixelFormat::kUint8:
      return GetN32FormatForCanvas();
  }
  NOTREACHED();
}

SkColorType CanvasPixelFormatToSkColorType(CanvasPixelFormat pixel_format) {
  switch (pixel_format) {
    case CanvasPixelFormat::kF16:
      return kRGBA_F16_SkColorType;
    case CanvasPixelFormat::kUint8:
      return kN32_SkColorType;
  }
  NOTREACHED();
}

Canvas2DColorParams::Canvas2DColorParams() = default;

Canvas2DColorParams::Canvas2DColorParams(PredefinedColorSpace color_space,
                                         const gfx::HDRMetadata& hdr_metadata,
                                         CanvasPixelFormat pixel_format,
                                         bool has_alpha)
    : color_space_(color_space),
      hdr_metadata_(hdr_metadata),
      pixel_format_(pixel_format),
      has_alpha_(has_alpha) {}

viz::SharedImageFormat Canvas2DColorParams::GetSharedImageFormat() const {
  return CanvasPixelFormatToSharedImageFormat(pixel_format_);
}

gfx::ColorSpace Canvas2DColorParams::GetGfxColorSpace() const {
  return PredefinedColorSpaceToGfxColorSpace(color_space_);
}

}  // namespace blink
