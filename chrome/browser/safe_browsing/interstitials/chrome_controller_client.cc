// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/safe_browsing/interstitials/chrome_controller_client.h"

#include "base/feature_list.h"
#include "components/safe_browsing/core/common/features.h"
#include "components/security_interstitials/content/settings_page_helper.h"
#include "components/security_interstitials/core/metrics_helper.h"
#include "extensions/buildflags/buildflags.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#endif  // !BUILDFLAG(IS_ANDROID)

ChromeControllerClient::ChromeControllerClient(
    content::WebContents* web_contents,
    std::unique_ptr<security_interstitials::MetricsHelper> metrics_helper,
    PrefService* prefs,
    const std::string& app_locale,
    const GURL& default_safe_page,
    std::unique_ptr<security_interstitials::SettingsPageHelper>
        settings_page_helper)
    : safe_browsing::SafeBrowsingControllerClient(
          web_contents,
          std::move(metrics_helper),
          prefs,
          app_locale,
          default_safe_page,
          std::move(settings_page_helper)) {}

ChromeControllerClient::~ChromeControllerClient() = default;

void ChromeControllerClient::Proceed() {
#if !BUILDFLAG(IS_ANDROID)
  // Web Apps should not be allowed to run if Safe Browsing considers them
  // dangerous. So, when users click proceed on an interstitial, move the tab
  // to a regular Chrome window and proceed as usual there.
  // TODO(crbug.com/505461569): Support Android.
  BrowserWindowInterface* browser =
      GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(
          web_contents());
  if (web_app::AppBrowserController::IsWebApp(browser)) {
    base::WeakPtr<ChromeControllerClient> weak_this =
        weak_ptr_factory_.GetWeakPtr();
    // `OpenInChrome()` reparents the tab and shows/activates the target window,
    // during which re-entrant event handlers or observers may synchronously
    // close the window or tab and destroy `this`.
    if (!chrome::OpenInChrome(browser) || !weak_this) {
      return;
    }
  }
#endif  // !BUILDFLAG(IS_ANDROID)
  safe_browsing::SafeBrowsingControllerClient::Proceed();
}
