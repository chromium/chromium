// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/web_applications/navigation_capturing_settings.h"

#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_registrar.h"

namespace web_app {

NavigationCapturingSettings::NavigationCapturingSettings(Profile& profile)
    : profile_(profile) {}

// Auxiliary contexts opened from an app window stay in that app's container if
// `url` is in the scope of the app. See https://crbug.com/379181271 for the
// history.
bool NavigationCapturingSettings::ShouldAuxiliaryContextsKeepSameContainer(
    const webapps::AppId& source_browser_app_id,
    const GURL& opener_url,
    const GURL& url) {
  // Note: `opener_url` is intentionally not checked here; if `url` is in-scope
  // of the app, keeping the app container is safe and intended even if
  // triggered from an out-of-scope or extended-scope context.
  WebAppRegistrar& registrar =
      web_app::WebAppProvider::GetForWebApps(&profile_.get())
          ->registrar_unsafe();
  return registrar.IsUrlInAppScope(url, source_browser_app_id);
}

}  // namespace web_app
