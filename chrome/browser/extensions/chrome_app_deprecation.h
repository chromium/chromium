// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_CHROME_APP_DEPRECATION_H_
#define CHROME_BROWSER_EXTENSIONS_CHROME_APP_DEPRECATION_H_

#include <string>

#include "build/build_config.h"

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include "base/feature_list.h"
#endif

namespace content {
class BrowserContext;
}

namespace extensions {

namespace testing {
// Because the allow-list needs to stick around for a while, this flag makes it
// easy for us to continue testing chrome apps on Windows/Mac/Linux without
// having to jump through hurdles to add ids to the allow-list.
// TODO(http://b/268221237): Remove this & tests on WML once allow-list is
// removed.
extern bool g_enable_chrome_apps_for_testing;

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// Allows deprecated Chrome Apps to run background pages in legacy tests while
// still treating them as deprecated for UI launch and dialog flows.
// TODO(b/452923192): Remove once legacy Win/Mac/Linux Chrome App tests are
// migrated or removed.
extern bool g_allow_deprecated_chrome_app_background_pages_for_testing;
#endif
}  // namespace testing

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// Returns whether the extension with `extension_id` is an unsupported
// deprecated app (hosted app, legacy packaged app, or platform app) on
// Windows/Mac/Linux.
bool IsExtensionUnsupportedDeprecatedApp(content::BrowserContext* context,
                                         const std::string& extension_id);
#endif

namespace chrome_app_deprecation {

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
BASE_DECLARE_FEATURE(kBlockDeprecatedChromeAppBackgroundPages);
#endif

// Returns if the app is managed by extension default apps.
bool IsPreinstalledAppId(const std::string& app_id);

void SetPreinstalledAppIdForTesting(const char* app_id);

}  // namespace chrome_app_deprecation
}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_CHROME_APP_DEPRECATION_H_
