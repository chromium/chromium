// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_EVERYWHERE_OMNIBOX_EVERYWHERE_ICON_H_
#define CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_EVERYWHERE_OMNIBOX_EVERYWHERE_ICON_H_

#include "ui/gfx/image/image_skia.h"

class TemplateURLService;

namespace ui {
class ColorVariant;
class ImageModel;
}  // namespace ui

namespace omnibox_everywhere {

// The search engine icon variant shown for Omnibox Everywhere.
enum class SearchEngineIcon {
  // The default search engine is not known yet.
  kUnknown,
  kGoogle,
  kGeneric,
};

// Returns the `SearchEngineIcon` variant for `template_url_service`, or
// `kUnknown` if `template_url_service` is null.
SearchEngineIcon GetSearchEngineIcon(
    const TemplateURLService* template_url_service);

// Returns the `ImageSkia` icon for Omnibox Everywhere based on branding
// buildflags. On branded builds, the Google "G" is returned when
// `template_url_service` indicates that Google is the default search engine,
// and the generic search loupe is returned otherwise (including when
// `template_url_service` is null). The loupe is white when
// `for_dark_background` is true, and black otherwise.
gfx::ImageSkia GetOmniboxEverywhereIcon(
    const TemplateURLService* template_url_service,
    bool for_dark_background);

// Returns a 16dp Views `ImageModel` for Omnibox Everywhere. On branded builds
// with Google as the default search engine, returns the multi-scale Google "G"
// resource directly (avoiding the Windows HICON 1x-wrap workaround in
// `GetOmniboxEverywhereIcon()`). Otherwise returns a 16dp monochrome search
// loupe vector icon tinted with `monochrome_color`.
ui::ImageModel GetOmniboxEverywhereImageModel(
    const TemplateURLService* template_url_service,
    ui::ColorVariant monochrome_color);

// Returns whether `GetOmniboxEverywhereIcon()` returns the monochrome search
// loupe, rather than the Google "G", for `template_url_service`.
bool IsOmniboxEverywhereIconMonochrome(
    const TemplateURLService* template_url_service);

}  // namespace omnibox_everywhere

#endif  // CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_EVERYWHERE_OMNIBOX_EVERYWHERE_ICON_H_
