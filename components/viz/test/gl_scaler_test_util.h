// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_VIZ_TEST_GL_SCALER_TEST_UTIL_H_
#define COMPONENTS_VIZ_TEST_GL_SCALER_TEST_UTIL_H_

#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/geometry/size.h"

namespace viz {

// A collection of utility functions used in pixel tests.
class GLScalerTestUtil {
 public:
  // Returns an SkBitmap with pixels allocated, having a RGBA format with
  // unpremultiplied alpha.
  static SkBitmap AllocateRGBABitmap(const gfx::Size& size);

  // Performs an in-place transform of the given |image| from
  // DefaultRGBColorSpace() to DefaultYUVColorSpace(). The color channels (plus
  // one alpha) remain interleaved (i.e., no pixel blending or format transform
  // is being done).
  static void ConvertRGBABitmapToYUV(SkBitmap* image);

  static SkBitmap CopyAndConvertToRGBA(const SkBitmap& bitmap);

  // This takes all of the data in |plane| and uses it to populate a single
  // color channel of all the pixels of |out|. The |plane| can be a full-size or
  // half-size (subsampled) plane. The channels other than the one specified via
  // |channel| will be left unmodified.
  static void UnpackPlanarBitmap(const SkBitmap& plane,
                                 int channel,
                                 SkBitmap* out);

  // This takes all of the data in |plane| and uses it to populate a green and
  // blue color channels of all the pixels of |out|. The |plane| can be a
  // full-size or half-size (subsampled) plane. This leaves the R and A channels
  // of |out| unmodified.
  static void UnpackUVBitmap(const SkBitmap& plane, SkBitmap* out);

#ifdef SK_CPU_BENDIAN
  // Bit shift offsets (within a uint32_t RGBA quad) to access each color
  // channel's byte.
  static constexpr int kRedShift = 24;
  static constexpr int kGreenShift = 16;
  static constexpr int kBlueShift = 8;
  static constexpr int kAlphaShift = 0;
#else
  static constexpr int kRedShift = 0;
  static constexpr int kGreenShift = 8;
  static constexpr int kBlueShift = 16;
  static constexpr int kAlphaShift = 24;
#endif
};

}  // namespace viz

#endif  // COMPONENTS_VIZ_TEST_GL_SCALER_TEST_UTIL_H_
