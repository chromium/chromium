// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/gfx/image/image_unittest_util.h"

#import <CoreGraphics/CoreGraphics.h>

#include "base/apple/owned_objc.h"
#include "base/apple/scoped_cftyperef.h"
#include "base/bit_cast.h"
#include "build/build_config.h"
#include "third_party/skia/include/core/SkBitmap.h"

#if BUILDFLAG(IS_MAC)
#import <AppKit/AppKit.h>

#include "skia/ext/skia_utils_mac.h"
#elif BUILDFLAG(IS_IOS)
#import <UIKit/UIKit.h>

#include "skia/ext/skia_utils_ios.h"
#include "ui/base/resource/resource_scale_factor.h"
#endif

namespace gfx::test {

PlatformImage CreatePlatformImage() {
  SkBitmap bitmap(CreateBitmap(25, 25));
#if BUILDFLAG(IS_IOS)
  const float scale = ui::GetScaleForMaxSupportedResourceScaleFactor();

  if (scale > 1.0) {
    // Always create a 25pt x 25pt image.
    const int size = static_cast<int>(25 * scale);
    bitmap = CreateBitmap(size, size);
  }

  base::apple::ScopedCFTypeRef<CGColorSpaceRef> color_space(
      CGColorSpaceCreateDeviceRGB());
  UIImage* image =
      skia::SkBitmapToUIImageWithColorSpace(bitmap, scale, color_space.get());
  return base::apple::OwnedUIImage(image);
#elif BUILDFLAG(IS_MAC)
  NSImage* image = skia::SkBitmapToNSImage(bitmap);
  return base::apple::OwnedNSImage(image);
#endif
}

PlatformImage ToPlatformType(const gfx::Image& image) {
#if BUILDFLAG(IS_IOS)
  return base::apple::OwnedUIImage(image.ToUIImage());
#elif BUILDFLAG(IS_MAC)
  return base::apple::OwnedNSImage(image.ToNSImage());
#endif
}

gfx::Image FromPlatformType(PlatformImage image) {
  return gfx::Image(image.Get());
}

// The |x| and |y| coordinates are interpreted as scale-independent on the Mac
// and on iOS.
SkColor GetPlatformImageColor(PlatformImage image, int x, int y) {
#if BUILDFLAG(IS_MAC)
  NSImage* ns_image = image.Get();
  CGImageRef image_ref = [ns_image CGImageForProposedRect:nil
                                                  context:nil
                                                    hints:nil];
  CGRect target_pixel =
      CGRectMake(x * CGImageGetWidth(image_ref) / ns_image.size.width,
                 y * CGImageGetHeight(image_ref) / ns_image.size.height, 1, 1);
#elif BUILDFLAG(IS_IOS)
  UIImage* ui_image = image.Get();
  CGImageRef image_ref = ui_image.CGImage;
  CGRect target_pixel =
      CGRectMake(x * ui_image.scale, y * ui_image.scale, 1, 1);
#endif

  // Start by extracting the target pixel into a 1x1 CGImage.
  base::apple::ScopedCFTypeRef<CGImageRef> pixel_image(
      CGImageCreateWithImageInRect(image_ref, target_pixel));

  // Draw that pixel into a 1x1 bitmap context.
  base::apple::ScopedCFTypeRef<CGColorSpaceRef> color_space(
      CGColorSpaceCreateDeviceRGB());
  base::apple::ScopedCFTypeRef<CGContextRef> bitmap_context(
      CGBitmapContextCreate(
          /*data=*/nullptr,
          /*width=*/1,
          /*height=*/1,
          /*bitsPerComponent=*/8,
          /*bytesPerRow=*/4, color_space.get(),
          static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedFirst) |
              kCGImageByteOrder32Host));
  CGContextDrawImage(bitmap_context.get(), CGRectMake(0, 0, 1, 1),
                     pixel_image.get());

  // The CGBitmapContext has the same memory layout as SkColor, so we can just
  // read an SkColor straight out of the context.
  return *reinterpret_cast<SkColor*>(
      CGBitmapContextGetData(bitmap_context.get()));
}

}  // namespace gfx::test
