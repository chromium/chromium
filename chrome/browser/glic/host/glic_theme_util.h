// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_HOST_GLIC_THEME_UTIL_H_
#define CHROME_BROWSER_GLIC_HOST_GLIC_THEME_UTIL_H_

#include "third_party/skia/include/core/SkColor.h"

class Profile;

namespace content {
class WebContents;
}

namespace ui {
class ColorProvider;
}

namespace glic {

// Returns the background color for Glic (kColorGlicBackground).
SkColor GetGlicBackgroundColor(Profile* profile,
                               const ui::ColorProvider& color_provider);

// Sets a ColorProviderSource on a detached Glic WebContents so its color mode
// matches `profile`'s theme before it is hosted in a widget. No-op on Android.
void SetProfileColorProviderSource(Profile* profile,
                                   content::WebContents* web_contents);

// Restores the profile ColorProviderSource previously attached by
// SetProfileColorProviderSource(), if any, when a surviving WebContents is
// detached from a widget. No-op on Android.
void RestoreProfileColorProviderSource(content::WebContents* web_contents);

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_HOST_GLIC_THEME_UTIL_H_
