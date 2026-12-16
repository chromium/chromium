// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_SIDE_PANEL_CUSTOMIZE_CHROME_CUSTOMIZE_CHROME_UTILS_H_
#define CHROME_BROWSER_UI_VIEWS_SIDE_PANEL_CUSTOMIZE_CHROME_CUSTOMIZE_CHROME_UTILS_H_

#include "chrome/browser/profiles/profile.h"

namespace content {
class BrowserContext;
class WebContents;
}  // namespace content
class Profile;

namespace customize_chrome {

// Whether the agents entry-point customization section is available for
// `profile`.
bool IsAgentsEnabledForProfile(Profile* profile);

// Whether the wallpaper search feature is available for |profile|.
bool IsWallpaperSearchEnabledForProfile(Profile* profile);

// Disables all extensions overriding the NTP for `browser_context`.
// Disabling an extension can synchronously close extension tabs and destroy
// tab-scoped UI such as the Customize Chrome side panel; callers owned by such
// UI must not access `this` after calling this.
void MaybeDisableExtensionOverridingNtp(
    content::BrowserContext* browser_context);

// Notifies the browser window associated with |web_contents| that the user
// applied a customization in the Customize Chrome side panel.
void NotifyCustomizationApplied(content::WebContents* web_contents);

}  // namespace customize_chrome

#endif  // CHROME_BROWSER_UI_VIEWS_SIDE_PANEL_CUSTOMIZE_CHROME_CUSTOMIZE_CHROME_UTILS_H_
