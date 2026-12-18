// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_WEB_APPLICATIONS_WEB_APP_ICON_GENERATOR_H_
#define CHROME_BROWSER_WEB_APPLICATIONS_WEB_APP_ICON_GENERATOR_H_

#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/fixed_flat_set.h"
#include "base/types/optional_ref.h"
#include "build/build_config.h"
#include "chrome/browser/web_applications/model/web_app_icon_types.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"

namespace gfx {
class ImageSkia;
}

namespace web_app {

namespace icon_size {

// An iteration of valid icon sizes in pixels. Allows client code to declare a
// subset of supported sizes that are guaranteed to be valid.
enum {
  k512 = 512,
  k256 = 256,
  k128 = 128,
  k96 = 96,
  k64 = 64,
  k48 = 48,
  k32 = 32,
  k24 = 24,
  k16 = 16,
  kInvalid = 0,
};

}  // namespace icon_size

#if BUILDFLAG(IS_MAC)
inline constexpr int kInstallIconSize = icon_size::k96;
inline constexpr int kLauncherIconSize = icon_size::k256;
#elif BUILDFLAG(IS_CHROMEOS)
inline constexpr int kInstallIconSize = icon_size::k96;
inline constexpr int kLauncherIconSize = icon_size::k128;
#else
inline constexpr int kInstallIconSize = icon_size::k48;
inline constexpr int kLauncherIconSize = icon_size::k128;
#endif

// Icon sizes to be generated from downloaded icons.
inline constexpr auto kSizesToGenerate = base::MakeFixedFlatSet<SquareSizePx>({
    icon_size::k32,
    icon_size::k48,
    icon_size::k64,
    icon_size::k96,
    icon_size::k128,
    icon_size::k256,
});

// This finds the closest not-smaller bitmap in `bitmaps` for each size in
// `sizes` (or `kSizesToGenerate` if `sizes` is not provided) and resizes it to
// that size. This returns a map of sizes to bitmaps which contains only bitmaps
// of a size in `sizes` (or `kSizesToGenerate`) and at most one bitmap of each
// size.
OrderedSizeToBitmap ConstrainBitmapsToSizes(
    const std::vector<SkBitmap>& bitmaps,
    base::optional_ref<const std::set<SquareSizePx>> sizes = std::nullopt);

// Resize icons to the accepted sizes (using `kSizesToGenerate` if
// `sizes_to_generate` is not provided), and generate any that are missing.
// Note that `icon_letter` is the first letter of app name if available
// otherwise the first letter of app url.
// Output: `is_generated_icon` represents whether the icons were generated.
OrderedSizeToBitmap ResizeIconsAndGenerateMissing(
    const std::vector<SkBitmap>& icons,
    base::optional_ref<const std::set<SquareSizePx>> sizes_to_generate,
    std::u16string_view icon_letter,
    bool* is_generated_icon);

// Generate icons for default sizes, using the first letter of the application
// name.
OrderedSizeToBitmap GenerateIcons(std::u16string_view app_name);

// Converts any image with arbitrary RGB channels to a monochrome image
// according to the spec.
// https://www.w3.org/TR/appmanifest/#monochrome-icons-and-solid-fills
gfx::ImageSkia ConvertImageToSolidFillMonochrome(SkColor solid_color,
                                                 const gfx::ImageSkia& image);

}  // namespace web_app

#endif  // CHROME_BROWSER_WEB_APPLICATIONS_WEB_APP_ICON_GENERATOR_H_
