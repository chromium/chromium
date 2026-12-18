// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/webui/eche_app_ui/eche_app_navigation_throttle.h"

#include <memory>

#include "ash/webui/eche_app_ui/url_constants.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/navigation_throttle_registry.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_user_data.h"
#include "content/public/common/url_constants.h"
#include "url/gurl.h"

namespace ash::eche_app {

namespace {

class AllowedEcheHostUserData
    : public content::WebContentsUserData<AllowedEcheHostUserData> {
 private:
  friend class content::WebContentsUserData<AllowedEcheHostUserData>;

  explicit AllowedEcheHostUserData(content::WebContents* web_contents)
      : content::WebContentsUserData<AllowedEcheHostUserData>(*web_contents) {}

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

WEB_CONTENTS_USER_DATA_KEY_IMPL(AllowedEcheHostUserData);

bool IsEcheAppUrl(const GURL& url) {
  return (url.SchemeIs(content::kChromeUIScheme) &&
          url.host() == kChromeUIEcheAppHost) ||
         (url.SchemeIs(content::kChromeUIUntrustedScheme) &&
          url.host() == kChromeUIEcheAppGuestHost);
}

}  // namespace

EcheAppNavigationThrottle::EcheAppNavigationThrottle(
    content::NavigationThrottleRegistry& registry)
    : content::NavigationThrottle(registry) {}

EcheAppNavigationThrottle::~EcheAppNavigationThrottle() = default;

// static
void EcheAppNavigationThrottle::AllowWebContents(
    content::WebContents* web_contents) {
  AllowedEcheHostUserData::CreateForWebContents(web_contents);
}

// static
void EcheAppNavigationThrottle::MaybeCreateAndAdd(
    content::NavigationThrottleRegistry& registry) {
  content::NavigationHandle& handle = registry.GetNavigationHandle();
  if (!IsEcheAppUrl(handle.GetURL())) {
    return;
  }
  content::WebContents* web_contents = handle.GetWebContents();
  if (web_contents && AllowedEcheHostUserData::FromWebContents(web_contents)) {
    return;
  }
  registry.AddThrottle(std::make_unique<EcheAppNavigationThrottle>(registry));
}

content::NavigationThrottle::ThrottleCheckResult
EcheAppNavigationThrottle::WillStartRequest() {
  return BLOCK_REQUEST;
}

const char* EcheAppNavigationThrottle::GetNameForLogging() {
  return "EcheAppNavigationThrottle";
}

}  // namespace ash::eche_app
