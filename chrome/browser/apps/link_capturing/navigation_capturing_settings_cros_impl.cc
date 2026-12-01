// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/apps/link_capturing/navigation_capturing_settings_cros_impl.h"

#include "chrome/browser/apps/app_service/app_service_proxy.h"
#include "chrome/browser/apps/app_service/app_service_proxy_factory.h"
#include "chrome/browser/apps/app_service/launch_utils.h"
#include "chrome/browser/web_applications/chromeos_web_app_experiments.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_registrar.h"
#include "components/webapps/isolated_web_apps/scheme.h"

namespace web_app {

namespace {
bool IsSystemWebApp(Profile* profile, const std::string& app_id) {
  bool is_system_web_app = false;
  apps::AppServiceProxyFactory::GetForProfile(profile)
      ->AppRegistryCache()
      .ForOneApp(app_id, [&is_system_web_app](const apps::AppUpdate& update) {
        if (update.InstallReason() == apps::InstallReason::kSystem) {
          is_system_web_app = true;
        }
      });
  return is_system_web_app;
}
}  // namespace

std::unique_ptr<NavigationCapturingSettings>
NavigationCapturingSettings::Create(Profile& profile) {
  return std::make_unique<NavigationCapturingSettingsCrosImpl>(profile);
}

NavigationCapturingSettingsCrosImpl::NavigationCapturingSettingsCrosImpl(
    Profile& profile)
    : NavigationCapturingSettings(profile) {}

NavigationCapturingSettingsCrosImpl::~NavigationCapturingSettingsCrosImpl() =
    default;

std::optional<webapps::AppId>
NavigationCapturingSettingsCrosImpl::GetCapturingWebAppForUrl(const GURL& url) {
  if (url.SchemeIs(webapps::kIsolatedAppScheme)) {
    return WebAppProvider::GetForWebApps(&profile_.get())
        ->registrar_unsafe()
        .FindBestAppWithUrlInScope(url, WebAppFilter::IsIsolatedApp() |
                                            WebAppFilter::IsIsolatedSubApp());
  }

  if (!apps::AppServiceProxyFactory::IsAppServiceAvailableForProfile(
          &profile_.get())) {
    return std::nullopt;
  }

  if (!url.SchemeIsHTTPOrHTTPS()) {
    return std::nullopt;
  }

  auto* proxy = apps::AppServiceProxyFactory::GetForProfile(&profile_.get());
  auto app_id = apps::FindAppIdsToLaunchForUrl(proxy, url).preferred;
  if (!app_id.has_value() ||
      proxy->AppRegistryCache().GetAppType(*app_id) != apps::AppType::kWeb ||
      IsSystemWebApp(&profile_.get(), *app_id)) {
    return std::nullopt;
  }
  return app_id;
}

// Turns the keep-same-container behavior on for auxiliary `about:blank`
// contexts opened by ChromeOsWebAppExperiments apps. See
// ChromeOsWebAppExperimentsNavigationBrowserTest for tests.
bool NavigationCapturingSettingsCrosImpl::
    ShouldAuxiliaryContextsKeepSameContainer(
        const std::optional<webapps::AppId>& source_browser_app_id,
        const GURL& opener_url,
        const GURL& url) {
  // Only apply the experiment-specific behavior when the page that opened the
  // auxiliary context is within the app's manifest scope. Pages that are only
  // in the app's extended scope (which can include third-party origins) fall
  // back to the default behavior of opening in a browser tab.
  if (source_browser_app_id.has_value() &&
      ChromeOsWebAppExperiments::IsNavigationCapturingReimplEnabledForSourceApp(
          *source_browser_app_id, url)) {
    if (WebAppProvider::GetForWebApps(&profile_.get())
            ->registrar_unsafe()
            .IsUrlInAppScope(opener_url, *source_browser_app_id)) {
      return true;
    }
  }

  return NavigationCapturingSettings::ShouldAuxiliaryContextsKeepSameContainer(
      source_browser_app_id, opener_url, url);
}

}  // namespace web_app
