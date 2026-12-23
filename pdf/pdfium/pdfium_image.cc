// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "pdf/pdfium/pdfium_image.h"

#include <stdint.h>

#include <algorithm>
#include <cmath>

#include "base/check.h"
#include "base/check_op.h"
#include "base/notreached.h"
#include "pdf/page_rotation.h"
#include "pdf/pdfium/pdfium_rotation.h"
#include "third_party/pdfium/public/cpp/fpdf_scopers.h"
#include "third_party/pdfium/public/fpdf_edit.h"
#include "third_party/pdfium/public/fpdfview.h"
#include "third_party/skia/include/core/SkAlphaType.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColorType.h"
#include "third_party/skia/include/core/SkImageInfo.h"
#include "third_party/skia/include/core/SkPixmap.h"

namespace chrome_pdf {

namespace {

SkBitmap CopyAndRotateBitmap(const SkPixmap& src, PageRotation rotation) {
  const int w = src.width();
  const int h = src.height();
  const bool swap = rotation == PageRotation::kRotate90 ||
                    rotation == PageRotation::kRotate270;
  SkBitmap dst;
  if (!dst.tryAllocPixels(src.info().makeWH(swap ? h : w, swap ? w : h))) {
    return SkBitmap();
  }
  if (rotation == PageRotation::kRotate0) {
    dst.writePixels(src);
    return dst;
  }

  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      int dx;
      int dy;
      switch (rotation) {
        case PageRotation::kRotate90:
          dx = h - 1 - y;
          dy = x;
          break;
        case PageRotation::kRotate180:
          dx = w - 1 - x;
          dy = h - 1 - y;
          break;
        case PageRotation::kRotate270:
          dx = y;
          dy = w - 1 - x;
          break;
        case PageRotation::kRotate0:
          NOTREACHED();
      }
      *dst.getAddr32(dx, dy) = *src.addr32(x, y);
    }
  }
  return dst;
}

// Computes a uniform scale factor for `matrix` so
// FPDFImageObj_GetRenderedBitmap() preserves native pixel detail (at least
// 1px/pt) without exceeding `max_image_dimension`. Returns 0 if invalid.
float ComputeImageRenderScale(const FS_MATRIX& matrix,
                              unsigned int pixel_width,
                              unsigned int pixel_height,
                              uint32_t max_image_dimension) {
  // Unit-square bounding box extents in page space, and the lengths of the
  // image's own X/Y axes in PDF points (which swap under 90/270 rotation).
  const float page_width = std::abs(matrix.a) + std::abs(matrix.c);
  const float page_height = std::abs(matrix.b) + std::abs(matrix.d);
  const float image_x_length = std::hypot(matrix.a, matrix.b);
  const float image_y_length = std::hypot(matrix.c, matrix.d);
  if (!std::isfinite(page_width) || !std::isfinite(page_height) ||
      !std::isfinite(image_x_length) || !std::isfinite(image_y_length) ||
      page_width <= 0.0f || page_height <= 0.0f || image_x_length <= 0.0f ||
      image_y_length <= 0.0f) {
    return 0.0f;
  }

  float scale =
      std::min(std::max({1.0f, static_cast<float>(pixel_width) / image_x_length,
                         static_cast<float>(pixel_height) / image_y_length}),
               static_cast<float>(max_image_dimension) /
                   std::max(page_width, page_height));
  if (!std::isfinite(scale) || scale <= 0.0f) {
    return 0.0f;
  }

  // Guard against float rounding pushing the scaled bounding box (and PDFium's
  // ceil(hypot(...))) past `max_image_dimension`.
  const double max_dim = static_cast<double>(max_image_dimension);
  while (std::abs(matrix.a * scale) + std::abs(matrix.c * scale) > max_dim ||
         std::abs(matrix.b * scale) + std::abs(matrix.d * scale) > max_dim) {
    scale = std::nextafter(scale, 0.0f);
  }
  return scale;
}

}  // namespace

SkBitmap GetRenderedImageBitmap(FPDF_DOCUMENT doc,
                                FPDF_PAGE page,
                                FPDF_PAGEOBJECT page_object,
                                uint32_t max_image_dimension) {
  if (max_image_dimension == 0 ||
      FPDFPageObj_GetType(page_object) != FPDF_PAGEOBJ_IMAGE) {
    return SkBitmap();
  }

  FS_MATRIX original_matrix;
  unsigned int pixel_width;
  unsigned int pixel_height;
  if (!FPDFPageObj_GetMatrix(page_object, &original_matrix) ||
      !FPDFImageObj_GetImagePixelSize(page_object, &pixel_width,
                                      &pixel_height) ||
      pixel_width == 0 || pixel_height == 0) {
    return SkBitmap();
  }

  const float scale = ComputeImageRenderScale(
      original_matrix, pixel_width, pixel_height, max_image_dimension);
  if (scale <= 0.0f) {
    return SkBitmap();
  }

  // TODO(crbug.com/594811605): Add a PDFium API taking scale and rotation
  // directly (similar to FPDFTextObj_GetRenderedBitmap()) to avoid mutating
  // `page_object`'s matrix and rotating pixels manually.
  // FPDFImageObj_GetRenderedBitmap() renders at 1px/pt with no scale parameter,
  // so temporarily scale `original_matrix` uniformly to render at target
  // resolution while preserving aspect ratio, orientation, and clip paths.
  const FS_MATRIX render_matrix = {original_matrix.a * scale,
                                   original_matrix.b * scale,
                                   original_matrix.c * scale,
                                   original_matrix.d * scale,
                                   0.0f,
                                   0.0f};
  if (!FPDFPageObj_SetMatrix(page_object, &render_matrix)) {
    return SkBitmap();
  }
  ScopedFPDFBitmap raw_bitmap(
      FPDFImageObj_GetRenderedBitmap(doc, page, page_object));
  CHECK(FPDFPageObj_SetMatrix(page_object, &original_matrix));
  if (!raw_bitmap) {
    return SkBitmap();
  }

  CHECK_EQ(FPDFBitmap_GetFormat(raw_bitmap.get()), FPDFBitmap_BGRA);
  const SkImageInfo src_info =
      SkImageInfo::Make(FPDFBitmap_GetWidth(raw_bitmap.get()),
                        FPDFBitmap_GetHeight(raw_bitmap.get()),
                        kBGRA_8888_SkColorType, kUnpremul_SkAlphaType);
  const SkPixmap pixels(src_info, FPDFBitmap_GetBuffer(raw_bitmap.get()),
                        FPDFBitmap_GetStride(raw_bitmap.get()));
  return CopyAndRotateBitmap(
      pixels, GetPageRotation(page).value_or(PageRotation::kRotate0));
}

}  // namespace chrome_pdf
