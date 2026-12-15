// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_WEB_APPLICATIONS_LINK_CAPTURING_FEATURES_H_
#define CHROME_BROWSER_WEB_APPLICATIONS_LINK_CAPTURING_FEATURES_H_

#include "base/feature_list.h"
#include "build/build_config.h"

namespace apps::features {

// When enabled, updates the app settings string labels for browser-tab PWAs
// that support target-existing client modes (focus-existing or
// navigate-existing) to reflect that supported links can be opened in an
// existing app tab.
BASE_DECLARE_FEATURE(kUpdateAppStringsOnSettings);

// Kill switch, enabled by default. When enabled, navigation capturing and
// tabbed web app home-tab routing do not re-target navigations whose target
// frame inherits sandbox flags into unsandboxed app containers.
BASE_DECLARE_FEATURE(kPwaNavigationCapturingRespectSandboxFlags);

#if BUILDFLAG(IS_CHROMEOS)
// Kill switch, enabled by default. When enabled, the navigation capturing
// migration respects the explicit user choice for "Opening supported links"
// that is recorded on the `WebApp`
// (`WebApp::user_link_capturing_preference()`). The choice is always recorded;
// this switch does not guard the write. It also guards these checks, which do
// not read the recorded choice:
// - The migration, and the install and update of web apps that are not IWAs
//   and not `ChromeOsWebAppExperiments` apps, check `CanCaptureLinksInScope()`
//   before they apply the default.
// - The migration does not replace a preferred web app with the same scope.
// Please see b/578641259 for more information.
BASE_DECLARE_FEATURE(kRespectUserLinkCapturingChoiceOnChromeOS);

// Returns true if the recorded user link capturing choice must be respected.
bool ShouldRespectRecordedLinkCapturingChoice();
#endif  // BUILDFLAG(IS_CHROMEOS)

}  // namespace apps::features

#endif  // CHROME_BROWSER_WEB_APPLICATIONS_LINK_CAPTURING_FEATURES_H_
