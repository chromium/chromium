// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/web_applications/tabbed_web_app_navigation_throttle.h"

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/unload_controller.h"
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#include "chrome/browser/ui/web_applications/web_app_tabbed_utils.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_registrar.h"
#include "chrome/browser/web_applications/web_app_tab_helper.h"
#include "chrome/browser/web_applications/web_app_utils.h"
#include "components/tabs/public/tab_interface.h"
#include "components/webapps/common/web_app_id.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/window_open_disposition.h"
#include "url/gurl.h"

namespace web_app {

namespace {

// Returns true if `browser_window` is null, is closing, or closes all its
// tabs.
bool IsClosing(BrowserWindowInterface* browser_window) {
  if (!browser_window || browser_window->IsDeleteScheduled()) {
    return true;
  }
  UnloadController* unload_controller = UnloadController::From(browser_window);
  return (unload_controller &&
          unload_controller->is_attempting_to_close_browser()) ||
         browser_window->GetTabStripModel()->closing_all();
}

// Navigates the pinned home tab to `params.url` if it is not already there,
// activates it, and then closes `blank_tab_to_close` if it is still a blank
// non-home tab in `browser_window`. This runs as a posted task, so the window
// or tabs can be gone or changed when it runs.
void FocusHomeTabTask(base::WeakPtr<BrowserWindowInterface> browser_window,
                      base::WeakPtr<content::WebContents> home_tab,
                      content::OpenURLParams params,
                      base::WeakPtr<content::WebContents> blank_tab_to_close) {
  if (IsClosing(browser_window.get()) || !home_tab) {
    return;
  }
  const AppBrowserController* app_controller =
      AppBrowserController::From(browser_window.get());
  if (!app_controller || app_controller->GetPinnedHomeTab() != home_tab.get()) {
    return;
  }
  if (params.url != home_tab->GetLastCommittedURL()) {
    // Only do the navigation if the URL has changed.
    home_tab->OpenURL(std::move(params), /*navigation_handle_callback=*/{});
    // `OpenURL()` can run other code that closes the window or the home tab.
    if (IsClosing(browser_window.get()) || !home_tab) {
      return;
    }
  }
  TabStripModel* tab_strip = browser_window->GetTabStripModel();
  const int index = tab_strip->GetIndexOfWebContents(home_tab.get());
  if (index == TabStripModel::kNoTab) {
    return;
  }
  tab_strip->ActivateTabAt(index);

  // `ActivateTabAt()` can notify observers that close or modify tabs. Re-check
  // all state before closing the blank tab.
  if (!blank_tab_to_close || IsClosing(browser_window.get())) {
    return;
  }
  tab_strip = browser_window->GetTabStripModel();
  app_controller = AppBrowserController::From(browser_window.get());
  if (!app_controller || tab_strip->count() <= 1 ||
      app_controller->GetPinnedHomeTab() == blank_tab_to_close.get() ||
      tab_strip->GetIndexOfWebContents(blank_tab_to_close.get()) ==
          TabStripModel::kNoTab ||
      blank_tab_to_close->GetLastCommittedURL().is_valid()) {
    return;
  }
  DVLOG(1) << "TabbedWebAppNavigationThrottle: Closing blank tab";
  blank_tab_to_close->ClosePage();
}

// Opens `params.url` in a new tab from `source`. This runs as a posted task,
// so `source` or its window can be gone or closing when it runs. Unlike
// `FocusHomeTabTask()`, this does not check `GetPinnedHomeTab()`: the
// original navigation was already canceled, and `OpenURL()` with
// `kNewForegroundTab` stays safe even if `source` is no longer the home tab.
void OpenInNewTabTask(base::WeakPtr<content::WebContents> source,
                      content::OpenURLParams params) {
  if (!source) {
    return;
  }
  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(source.get());
  BrowserWindowInterface* browser_window =
      tab ? tab->GetBrowserWindowInterface() : nullptr;
  if (IsClosing(browser_window)) {
    return;
  }
  source->OpenURL(std::move(params), /*navigation_handle_callback=*/{});
}

}  // namespace

TabbedWebAppNavigationThrottle::TabbedWebAppNavigationThrottle(
    content::NavigationThrottleRegistry& registry)
    : content::NavigationThrottle(registry) {}

TabbedWebAppNavigationThrottle::~TabbedWebAppNavigationThrottle() = default;

const char* TabbedWebAppNavigationThrottle::GetNameForLogging() {
  return "TabbedWebAppNavigationThrottle";
}

// static
void TabbedWebAppNavigationThrottle::MaybeCreateAndAdd(
    content::NavigationThrottleRegistry& registry) {
  content::NavigationHandle& handle = registry.GetNavigationHandle();
  if (!handle.IsInPrimaryMainFrame()) {
    return;
  }

  // Do not intercept programmatic home tab creation/restoration.
  if (ui::PageTransitionCoreTypeIs(handle.GetPageTransition(),
                                   ui::PAGE_TRANSITION_AUTO_BOOKMARK)) {
    return;
  }

  // Reloading the page should not cause the tab to change.
  if (handle.GetReloadType() != content::ReloadType::NONE) {
    return;
  }

  content::WebContents* web_contents = handle.GetWebContents();
  const tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(web_contents);
  if (!tab) {
    return;
  }

  const BrowserWindowInterface* browser_window =
      tab->GetBrowserWindowInterface();
  if (!browser_window || !AppBrowserController::IsWebApp(browser_window)) {
    return;
  }

  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  if (!AreWebAppsEnabled(profile)) {
    return;
  }

  const WebAppProvider* provider =
      WebAppProvider::GetForWebContents(web_contents);
  CHECK(provider);

  const webapps::AppId& app_id =
      AppBrowserController::From(browser_window)->app_id();

  std::optional<GURL> home_tab_url =
      provider->registrar_unsafe().GetAppPinnedHomeTabUrl(app_id);

  // Only create the throttle for tabbed web apps that have a home tab.
  if (WebAppTabHelper::FromWebContents(web_contents) &&
      provider->registrar_unsafe().IsTabbedWindowModeEnabled(app_id) &&
      home_tab_url.has_value()) {
    registry.AddThrottle(
        std::make_unique<TabbedWebAppNavigationThrottle>(registry));
  }
}

content::NavigationThrottle::ThrottleCheckResult
TabbedWebAppNavigationThrottle::WillStartRequest() {
  content::WebContents* web_contents = navigation_handle()->GetWebContents();
  tabs::TabInterface* tab = tabs::TabInterface::GetFromContents(web_contents);
  CHECK(tab);
  BrowserWindowInterface* browser_window = tab->GetBrowserWindowInterface();
  CHECK(browser_window);
  const AppBrowserController* app_controller =
      AppBrowserController::From(browser_window);
  CHECK(app_controller);
  const WebAppProvider* provider =
      WebAppProvider::GetForWebContents(web_contents);
  CHECK(provider);

  const webapps::AppId& app_id = app_controller->app_id();

  if (!app_controller->GetPinnedHomeTab() ||
      !provider->registrar_unsafe()
           .GetAppPinnedHomeTabUrl(app_id)
           .has_value()) {
    return content::NavigationThrottle::PROCEED;
  }

  bool navigating_from_home_tab =
      app_controller->GetPinnedHomeTab() == web_contents;
  bool navigation_url_is_home_url =
      app_controller->IsUrlInHomeTabScope(navigation_handle()->GetURL());

  DVLOG(1) << "TabbedWebAppNavigationThrottle::WillStartRequest GURL: "
           << navigation_handle()->GetURL()
           << ", navigating_from_home_tab: " << navigating_from_home_tab
           << ", navigation_url_is_home_url: " << navigation_url_is_home_url
           << ", web_contents: " << web_contents
           << ", GetPinnedHomeTab: " << app_controller->GetPinnedHomeTab();

  // Navigations from the home tab to another URL should open in a new tab.
  if (navigating_from_home_tab && !navigation_url_is_home_url) {
    DVLOG(1) << "TabbedWebAppNavigationThrottle: Redirecting to OpenInNewTab";
    OpenInNewTab();
    return content::NavigationThrottle::CANCEL_AND_IGNORE;
  }

  // Navigations to the home tab URL should open in the home tab.
  if (!navigating_from_home_tab && navigation_url_is_home_url) {
    // target=_blank links to the home tab cause a blank tab to be opened. We
    // should close it.
    const bool close_blank_tab =
        browser_window->GetTabStripModel()->count() > 1 &&
        !web_contents->GetLastCommittedURL().is_valid();
    DVLOG(1) << "TabbedWebAppNavigationThrottle: Redirecting to FocusHomeTab";
    FocusHomeTab(*browser_window, *app_controller, close_blank_tab);
    return content::NavigationThrottle::CANCEL_AND_IGNORE;
  }

  DVLOG(1) << "TabbedWebAppNavigationThrottle: Proceeding";
  return content::NavigationThrottle::PROCEED;
}

content::NavigationThrottle::ThrottleCheckResult
TabbedWebAppNavigationThrottle::WillRedirectRequest() {
  DVLOG(1) << "TabbedWebAppNavigationThrottle::WillRedirectRequest GURL: "
           << navigation_handle()->GetURL();
  // TODO(crbug.com/400761084): Figure out how redirects should be handled.
  return content::NavigationThrottle::PROCEED;
}

void TabbedWebAppNavigationThrottle::OpenInNewTab() {
  content::OpenURLParams params =
      content::OpenURLParams::FromNavigationHandle(navigation_handle());
  params.disposition = WindowOpenDisposition::NEW_FOREGROUND_TAB;
  // Clear the FrameTreeNode id, as the new navigation will be in a new tab
  // rather than the frame of the original navigation.
  params.frame_tree_node_id = content::FrameTreeNodeId();
  // Post the open, so that it does not run inside this navigation start.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&OpenInNewTabTask,
                     navigation_handle()->GetWebContents()->GetWeakPtr(),
                     std::move(params)));
}

void TabbedWebAppNavigationThrottle::FocusHomeTab(
    BrowserWindowInterface& browser_window,
    const AppBrowserController& app_controller,
    bool close_blank_tab) {
  content::OpenURLParams params =
      content::OpenURLParams::FromNavigationHandle(navigation_handle());
  params.disposition = WindowOpenDisposition::CURRENT_TAB;
  params.frame_tree_node_id = content::FrameTreeNodeId();

  content::WebContents* web_contents = navigation_handle()->GetWebContents();
  content::WebContents* pinned_home_tab = app_controller.GetPinnedHomeTab();
  CHECK(pinned_home_tab);
  CHECK_NE(pinned_home_tab, web_contents);
  base::WeakPtr<content::WebContents> blank_tab_to_close =
      close_blank_tab ? web_contents->GetWeakPtr() : nullptr;
  // Post the navigation, the activation, and any blank tab close, so that they
  // do not run inside this navigation start.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&FocusHomeTabTask, browser_window.GetWeakPtr(),
                     pinned_home_tab->GetWeakPtr(), std::move(params),
                     std::move(blank_tab_to_close)));
}

}  // namespace web_app
