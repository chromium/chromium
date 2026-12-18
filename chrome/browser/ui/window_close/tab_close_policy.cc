// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/window_close/tab_close_policy.h"

#include "build/build_config.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#include "chrome/browser/ui/web_applications/web_app_tabbed_utils.h"
#include "chrome/browser/web_applications/policy/web_app_policy_manager.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_tab_helper.h"
#include "components/tabs/public/tab_interface.h"
#include "components/webapps/common/web_app_id.h"
#include "content/public/browser/web_contents.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/boca/on_task/on_task_locked_controller.h"
#include "chrome/browser/platform_util.h"
#include "chrome/browser/ui/chromeos/locked_state/locked_state_controller.h"
#include "chrome/common/chrome_features.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

namespace {

bool IsPreventCloseEnabledForAppId(content::WebContents* contents,
                                   const webapps::AppId& app_id) {
  web_app::WebAppProvider* const provider =
      web_app::WebAppProvider::GetForWebContents(contents);
  return provider && provider->policy_manager().IsPreventCloseEnabled(app_id);
}

BrowserWindowInterface::ClosingStatus CanCloseWindowImpl(
    const BrowserWindowInterface* browser,
    bool bypass_policy,
    bool blocked_by_tab_drag) {
  if (blocked_by_tab_drag) {
    return BrowserWindowInterface::ClosingStatus::kDeniedByUser;
  }
  if (!bypass_policy &&
      TabClosePolicy::IsPreventCloseEnabledForWindow(browser)) {
    return BrowserWindowInterface::ClosingStatus::kDeniedByPolicy;
  }
  return BrowserWindowInterface::ClosingStatus::kPermitted;
}

}  // namespace

// static
bool TabClosePolicy::IsPreventCloseEnabledForTab(
    const BrowserWindowInterface* browser,
    const tabs::TabInterface* tab) {
  if (!browser || !tab || !web_app::AppBrowserController::IsWebApp(browser)) {
    return false;
  }
  content::WebContents* const contents = tab->GetContents();
  if (!contents) {
    return false;
  }
  const webapps::AppId* const app_id =
      web_app::WebAppTabHelper::GetAppId(contents);
  if (!app_id) {
    return false;
  }
  return IsPreventCloseEnabledForAppId(contents, *app_id);
}

// static
bool TabClosePolicy::IsPreventCloseEnabledForWindow(
    const BrowserWindowInterface* browser) {
  if (!browser || !web_app::AppBrowserController::IsWebApp(browser)) {
    return false;
  }
  const TabStripModel* const model = browser->GetTabStripModel();
  if (!model) {
    return false;
  }
  content::WebContents* const active_web_contents =
      model->GetActiveWebContents();
  if (!active_web_contents) {
    return false;
  }
  const auto* const app_controller =
      web_app::AppBrowserController::From(browser);
  return IsPreventCloseEnabledForAppId(active_web_contents,
                                       app_controller->app_id());
}

// static
bool TabClosePolicy::IsBlockedByChromeOSLock(
    const BrowserWindowInterface* browser) {
#if BUILDFLAG(IS_CHROMEOS)
  if (!browser) {
    return false;
  }
  if (features::IsUseUnifiedLockedStateControllerEnabled()) {
    const auto* const locked_state_controller =
        chromeos::LockedStateController::From(browser);
    return locked_state_controller &&
           !locked_state_controller->GetCapabilities().allow_tab_modification;
  }
  if (platform_util::IsBrowserLockedFullscreen(browser)) {
    return true;
  }
  const auto* const on_task_controller =
      ash::boca::OnTaskLockedController::From(browser);
  return on_task_controller && on_task_controller->is_locked_for_on_task();
#else
  return false;
#endif  // BUILDFLAG(IS_CHROMEOS)
}

// static
bool TabClosePolicy::IsBlockedByTabDrag(const BrowserWindowInterface* browser) {
  if (!browser) {
    return false;
  }
  const BrowserWindow* const window = BrowserWindow::FromBrowser(browser);
  return window && !window->IsTabStripCloseable();
}

// static
bool TabClosePolicy::CanCloseTab(const BrowserWindowInterface* browser,
                                 const tabs::TabInterface* tab,
                                 bool bypass_policy) {
  if (bypass_policy) {
    return true;
  }
  return !IsPreventCloseEnabledForTab(browser, tab);
}

// static
bool TabClosePolicy::CanCloseTabIndividually(
    const BrowserWindowInterface* browser,
    const tabs::TabInterface* tab) {
  if (!browser) {
    return true;
  }
  const TabStripModel* const model = browser->GetTabStripModel();
  if (model && !web_app::IsTabClosable(model, tab)) {
    return false;
  }
  if (IsBlockedByChromeOSLock(browser)) {
    return false;
  }
  return true;
}

// static
BrowserWindowInterface::ClosingStatus TabClosePolicy::CanCloseWindow(
    const BrowserWindowInterface* browser,
    bool bypass_policy) {
  return CanCloseWindowImpl(browser, bypass_policy,
                            IsBlockedByTabDrag(browser));
}

// static
BrowserWindowInterface::ClosingStatus TabClosePolicy::CanCloseWindowForTesting(
    const BrowserWindowInterface* browser,
    bool bypass_policy,
    bool is_tab_strip_closeable) {
  return CanCloseWindowImpl(browser, bypass_policy, !is_tab_strip_closeable);
}
