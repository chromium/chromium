// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_WEB_APPLICATIONS_NAVIGATION_CAPTURING_SETTINGS_H_
#define CHROME_BROWSER_WEB_APPLICATIONS_NAVIGATION_CAPTURING_SETTINGS_H_

#include <memory>
#include <optional>

#include "base/memory/raw_ref.h"
#include "components/webapps/common/web_app_id.h"

class Profile;

namespace web_app {

// This class is used by the `NavigationCapturingProcess` to get an installed
// PWA's `apps::AppId` that captures a given url. This is abstracted behind an
// interface because ChromeOS uses a separate storage / source of truth for this
// information than other platforms, and has some extra constraints &
// requirements due to needing to support ARC++ / Android apps.
//
// This class is used exclusively on the UI thread.
class NavigationCapturingSettings {
 public:
  static std::unique_ptr<NavigationCapturingSettings> Create(Profile&);
  virtual ~NavigationCapturingSettings() = default;

  // Returns the app_id for the web app that a url should be captured in.
  // Otherwise, return nullopt.
  virtual std::optional<webapps::AppId> GetCapturingWebAppForUrl(
      const GURL& url) = 0;

  // Return if auxiliary contexts should be created in the same container (app
  // or browser) that the navigation happened in. The default implementation
  // returns true when the navigation happens in an app window and `url` is in
  // the scope of that app. This can be turned off with the
  // `aux_context_keep_same_container` param of `kPwaNavigationCapturing`.
  //
  // ChromeOS additionally returns true for some ChromeOsWebAppExperiments
  // cases, see `NavigationCapturingSettingsCrosImpl`.
  // `opener_url` is the last committed URL of the frame that opened the
  // auxiliary context.
  virtual bool ShouldAuxiliaryContextsKeepSameContainer(
      const std::optional<webapps::AppId>& source_browser_app_id,
      const GURL& opener_url,
      const GURL& url);

 protected:
  explicit NavigationCapturingSettings(Profile&);
  raw_ref<Profile> profile_;
};

}  // namespace web_app

#endif  // CHROME_BROWSER_WEB_APPLICATIONS_NAVIGATION_CAPTURING_SETTINGS_H_
