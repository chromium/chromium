// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_icon.h"

#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "components/vector_icons/vector_icons.h"
#include "ui/base/models/image_model.h"
#include "ui/color/color_variant.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_rep.h"
#include "ui/gfx/paint_vector_icon.h"

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
#include "chrome/grit/theme_resources.h"
#include "components/search/search.h"
#include "ui/base/resource/resource_bundle.h"
#endif

namespace omnibox_everywhere {

SearchEngineIcon GetSearchEngineIcon(
    const TemplateURLService* template_url_service) {
  if (!template_url_service) {
    return SearchEngineIcon::kUnknown;
  }
  return IsOmniboxEverywhereIconMonochrome(template_url_service)
             ? SearchEngineIcon::kGeneric
             : SearchEngineIcon::kGoogle;
}

// TODO(crbug.com/560196103): Use the colored Google "G" only for
// Googlers/dogfood and the monochrome "G" otherwise.

gfx::ImageSkia GetOmniboxEverywhereIcon(
    const TemplateURLService* template_url_service,
    bool for_dark_background) {
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  // Like the omnibox, never show the Google "G" for other search engines.
  if (!IsOmniboxEverywhereIconMonochrome(template_url_service)) {
    gfx::ImageSkia icon =
        *ui::ResourceBundle::GetSharedInstance().GetImageSkiaNamed(
            IDR_GOOGLE_G_GRADIENT_16_ALT);
#if BUILDFLAG(IS_WIN)
    // `StatusIconWin::SetImage()` builds its `HICON` from `*image.bitmap()`,
    // which unconditionally extracts the 1.0f representation. Wrap the 2.0f
    // (32x32) representation as 1x so the tray icon stays sharp on High-DPI
    // displays.
    return gfx::ImageSkia::CreateFrom1xBitmap(
        icon.GetRepresentation(2.0f).GetBitmap());
#else
    return icon;
#endif
  }
#endif
#if BUILDFLAG(IS_WIN)
  constexpr int kIconDipSize = 32;
#else
  constexpr int kIconDipSize = 16;
#endif
  return gfx::CreateVectorIcon(
      vector_icons::kSearchIcon, kIconDipSize,
      for_dark_background ? SK_ColorWHITE : SK_ColorBLACK);
}

ui::ImageModel GetOmniboxEverywhereImageModel(
    const TemplateURLService* template_url_service,
    ui::ColorVariant monochrome_color) {
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  if (!IsOmniboxEverywhereIconMonochrome(template_url_service)) {
    return ui::ImageModel::FromResourceId(IDR_GOOGLE_G_GRADIENT_16_ALT);
  }
#endif
  constexpr int kIconDipSize = 16;
  return ui::ImageModel::FromVectorIcon(vector_icons::kSearchIcon,
                                        monochrome_color, kIconDipSize);
}

bool IsOmniboxEverywhereIconMonochrome(
    const TemplateURLService* template_url_service) {
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  return !search::DefaultSearchProviderIsGoogle(template_url_service);
#else
  return true;
#endif
}

}  // namespace omnibox_everywhere
