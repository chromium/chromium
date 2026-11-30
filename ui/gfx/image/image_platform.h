// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// This file declares platform-specific helper functions in gfx::internal for
// use by image.cc.
//
// The functions are implemented in image_generic.cc (all platforms other than
// iOS), image_ios.mm and image_mac.mm.

#ifndef UI_GFX_IMAGE_IMAGE_PLATFORM_H_
#define UI_GFX_IMAGE_IMAGE_PLATFORM_H_

#include <vector>

#include "base/memory/scoped_refptr.h"
#include "build/build_config.h"
#include "ui/gfx/image/image_png_rep.h"
#include "ui/gfx/image/image_skia.h"

namespace base {
class RefCountedMemory;
}

namespace gfx::internal {

class ImageRepCocoa;
class ImageRepCocoaTouch;

#if BUILDFLAG(IS_IOS)
scoped_refptr<base::RefCountedMemory> Get1xPNGBytesFromImageRepCocoaTouch(
    const ImageRepCocoaTouch* image_rep);
ImageSkia ImageSkiaFromImageRepCocoaTouch(const ImageRepCocoaTouch* image_rep);
#elif BUILDFLAG(IS_MAC)
scoped_refptr<base::RefCountedMemory> Get1xPNGBytesFromImageRepCocoa(
    const ImageRepCocoa* image_rep);
ImageSkia ImageSkiaFromImageRepCocoa(const ImageRepCocoa* image_rep);
#endif

ImageSkia ImageSkiaFromPNG(const std::vector<ImagePNGRep>& image_png_reps);
scoped_refptr<base::RefCountedMemory> Get1xPNGBytesFromImageSkia(
    const ImageSkia* image_skia);

}  // namespace gfx::internal

#endif  // UI_GFX_IMAGE_IMAGE_PLATFORM_H_
