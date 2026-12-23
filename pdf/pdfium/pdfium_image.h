// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef PDF_PDFIUM_PDFIUM_IMAGE_H_
#define PDF_PDFIUM_PDFIUM_IMAGE_H_

#include <stdint.h>

#include "third_party/pdfium/public/fpdfview.h"

class SkBitmap;

namespace chrome_pdf {

// Renders `page_object` as displayed on `page`, preserving its PDF transform
// matrix (non-uniform scaling, flips, rotation), clip path, alpha channel, and
// page rotation. Scales up uniformly to preserve the original image's pixel
// resolution (at least 1 px/pt), with width and height capped at
// `max_image_dimension`. Uses `kUnpremul_SkAlphaType`. Returns an empty
// `SkBitmap` if `page_object` is not a visible image, `max_image_dimension` is
// 0, or rendering fails.
SkBitmap GetRenderedImageBitmap(FPDF_DOCUMENT doc,
                                FPDF_PAGE page,
                                FPDF_PAGEOBJECT page_object,
                                uint32_t max_image_dimension);

}  // namespace chrome_pdf

#endif  // PDF_PDFIUM_PDFIUM_IMAGE_H_
