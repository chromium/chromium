// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/web_applications/isolated_web_apps/window_management/isolated_web_apps_window_open_permission_service_factory.h"

#include <memory>

#include "base/feature_list.h"
#include "base/no_destructor.h"
#include "chrome/browser/notifications/notification_display_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/web_applications/isolated_web_apps/window_management/isolated_web_apps_window_open_permission_service.h"
#include "chrome/browser/web_applications/web_app_provider_factory.h"
#include "components/webapps/isolated_web_apps/service/isolated_web_app_browser_context_service_factory.h"

namespace web_app {

namespace {

BASE_FEATURE(kIsolatedWebAppsWindowOpenPermissionServiceNotification,
             base::FEATURE_ENABLED_BY_DEFAULT);
}

IsolatedWebAppsWindowOpenPermissionServiceFactory*
IsolatedWebAppsWindowOpenPermissionServiceFactory::GetInstance() {
  static base::NoDestructor<IsolatedWebAppsWindowOpenPermissionServiceFactory>
      instance;
  return instance.get();
}

// static
IsolatedWebAppsWindowOpenPermissionService*
IsolatedWebAppsWindowOpenPermissionServiceFactory::GetForProfile(
    Profile* profile) {
  return static_cast<IsolatedWebAppsWindowOpenPermissionService*>(
      GetInstance()->GetServiceForBrowserContext(profile, true));
}

IsolatedWebAppsWindowOpenPermissionServiceFactory::
    IsolatedWebAppsWindowOpenPermissionServiceFactory()
    : IsolatedWebAppBrowserContextServiceFactory(
          "IsolatedWebAppsWindowOpenPermissionService") {
  DependsOn(WebAppProviderFactory::GetInstance());
  DependsOn(NotificationDisplayServiceFactory::GetInstance());
}

bool IsolatedWebAppsWindowOpenPermissionServiceFactory::
    ServiceIsCreatedWithBrowserContext() const {
  // TODO(crbug.com/428672473): switch to lazy service initialization.
  return true;
}

std::unique_ptr<KeyedService>
IsolatedWebAppsWindowOpenPermissionServiceFactory::
    BuildServiceInstanceForBrowserContext(
        content::BrowserContext* browser_context) const {
  if (!base::FeatureList::IsEnabled(
          kIsolatedWebAppsWindowOpenPermissionServiceNotification)) {
    return nullptr;
  }
  return std::make_unique<IsolatedWebAppsWindowOpenPermissionService>(
      Profile::FromBrowserContext(browser_context));
}

}  // namespace web_app
