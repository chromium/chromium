// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/navigator/browser_navigator.h"

#include "base/feature_list.h"
#include "base/functional/callback.h"
#include "base/memory/ref_counted.h"
#include "base/notimplemented.h"
#include "base/task/single_thread_task_runner.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/navigator/browser_navigator_params_utils.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/common/webui_url_constants.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/base_window.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"

namespace {

bool WindowCanOpenTabs(const NavigateParams& params) {
  if (!params.browser) {
    return false;
  }

  if (params.browser->GetType() == BrowserWindowInterface::TYPE_NORMAL) {
    return true;
  }

  // If an empty popup is provided, create a new tab inside this popup,
  // otherwise tabs should not be created in the popup window.
  // Note: An empty popup probably should not exist, but it is possible and
  // handled in browser_navigator.cc so handle it here also.
  TabListInterface* tab_list = TabListInterface::From(params.browser);
  return tab_list && tab_list->GetTabCount() == 0;
}

// Adjusts `params->browser` and `params->disposition` so that they specify
// navigation for a suitable target browser.
//
// First, check if `params->browser` is a suitable target browser.
//
// If not, update `params->browser` by locating a suitable browser matching
// `params->initiating_profile`.
//
// If no browser can be found, coerce the disposition to NEW_WINDOW.
//
// "Suitable" is defined by the ability to navigate/create tabs.
void AdjustBrowserInNavigateParams(NavigateParams* params) {
  bool browser_was_provided = params->browser != nullptr;
  bool navigating_current_tab =
      params->disposition == ui::mojom::WindowOpenDisposition::kCurrentTab;

  if (browser_was_provided &&
      (navigating_current_tab || WindowCanOpenTabs(*params))) {
    return;
  }

  // Since the current browser is unsuitable, the new tab will be opened
  // in a different window in the foreground.
  if (params->disposition ==
      ui::mojom::WindowOpenDisposition::kNewBackgroundTab) {
    params->disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  }

  // Try to find a suitable fallback browser. A Tabbed browser is always
  // a suitable target browser.
  auto* collection =
      ProfileBrowserCollection::GetForProfile(params->initiating_profile);
  params->browser = collection ? collection->FindTabbedBrowser() : nullptr;

  // If no suitable fallback browser exists, create a new one.
  // This is designed to fail on the subsequent check in synchronous
  // Navigate().
  if (!params->browser) {
    params->disposition = ui::mojom::WindowOpenDisposition::kNewWindow;
  }
}

bool IsNtpOrAboutBlank(content::WebContents* contents) {
  if (!contents) {
    return false;
  }
  const GURL& url = contents->GetLastCommittedURL();
  bool is_ntp_url = url.host() == chrome::kChromeUINewTabHost &&
                    (url.SchemeIs(content::kChromeUIScheme) ||
                     url.SchemeIs(content::kChromeNativeScheme));
  return is_ntp_url || url == url::kAboutBlankURL;
}

// If params.source_contents is non-null it will be returned, otherwise
// gets the active WebContents from params.browser. If both are null,
// nullptr is returned.
content::WebContents* GetTargetWebContents(const NavigateParams& params) {
  if (!params.source_contents && params.browser) {
    auto* source_tab_list = TabListInterface::From(params.browser);
    if (source_tab_list && source_tab_list->GetActiveTab()) {
      return source_tab_list->GetActiveTab()->GetContents();
    }
  }
  return params.source_contents;
}

// Searches across all windows and tabs to locate a tab with the same url.
// If such a tab exists, params->browser is set to this tab, it is activated,
// and the original NTP is closed if applicable.
// If no tab exists, a fallback disposition is applied to params->disposition.
void TrySwitchToMatchingTab(NavigateParams* params) {
  CHECK(params->disposition == ui::mojom::WindowOpenDisposition::kSwitchToTab);

  auto* target_contents = GetTargetWebContents(*params);

  auto [bwi, index] =
      GetIndexAndBrowserOfMatchingTab(params->initiating_profile, *params);
  CHECK(bwi && index >= 0, base::NotFatalUntil::M162);
  auto* tab_list = TabListInterface::From(bwi);
  tabs::TabInterface* tab = tab_list->GetTab(index);

  bool should_close_source_tab = false;
  if (target_contents && target_contents != tab->GetContents()) {
    content::NavigationController& controller =
        target_contents->GetController();
    bool has_history = controller.CanGoBack() || controller.CanGoForward();
    should_close_source_tab =
        !has_history && IsNtpOrAboutBlank(target_contents);
  }

  // Activate window and tab being switched to.
  params->browser = bwi;
  params->browser->GetWindow()->Activate();
  tab_list->ActivateTab(tab->GetHandle());

  // Close the previously active tab if NTP, unless it has history.
  if (should_close_source_tab) {
    tabs::TabInterface* source_tab =
        tabs::TabInterface::GetFromContents(target_contents);
    TabListInterface* source_tab_list =
        TabListInterface::From(source_tab->GetBrowserWindowInterface());
    CHECK(source_tab_list);
    source_tab_list->CloseTab(source_tab->GetHandle());
  }
}

// Adjusts the given `NavigateParams` to ensure all its fields are consistent.
// Returns true if all fields in `NavigateParams` can be adjusted to a valid and
// consistent state so that the navigation can start. Otherwise, return false.
bool AdjustNavigateParams(NavigateParams* params) {
  CHECK(!params->navigated_or_inserted_contents, base::NotFatalUntil::M162);
  CHECK(!params->switch_to_singleton_tab, base::NotFatalUntil::M162);

  if (params->browser) {
    params->initiating_profile = params->browser->GetProfile();
  }
  CHECK(params->initiating_profile, base::NotFatalUntil::M162);

  if (params->initiating_profile->ShutdownStarted()) {
    // Don't navigate when the profile is shutting down.
    return false;
  }

  // Locate the BWI if the source_contents was provided.
  if (!params->browser && params->source_contents) {
    tabs::TabInterface* source_tab =
        tabs::TabInterface::GetFromContents(params->source_contents);
    params->browser = source_tab->GetBrowserWindowInterface();
  }

  // If OFF_THE_RECORD disposition does not require a new window,
  // convert it into NEW_FOREGROUND_TAB.
  if (params->disposition == ui::mojom::WindowOpenDisposition::kOffTheRecord &&
      params->initiating_profile->IsOffTheRecord()) {
    params->disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  }

  TabListInterface* tab_list = TabListInterface::From(params->browser);
  bool empty_tab_list = tab_list && tab_list->GetTabCount() == 0;

  if (empty_tab_list &&
      (params->disposition ==
           ui::mojom::WindowOpenDisposition::kNewBackgroundTab ||
       params->disposition == ui::mojom::WindowOpenDisposition::kCurrentTab)) {
    params->disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  }

  if (!params->source_contents && !params->browser &&
      params->disposition == ui::mojom::WindowOpenDisposition::kCurrentTab) {
    DCHECK(false)
        << "Please provide either source_contents or browser for CURRENT_TAB "
           "disposition.";
  }

  // Adjust tabstrip_add_types based on the finalized disposition.
  if (params->disposition ==
      ui::mojom::WindowOpenDisposition::kNewBackgroundTab) {
    params->tabstrip_add_types &= ~AddTabTypes::ADD_ACTIVE;
  }

  if (params->disposition ==
          ui::mojom::WindowOpenDisposition::kNewForegroundTab ||
      params->disposition == ui::mojom::WindowOpenDisposition::kNewWindow ||
      params->disposition == ui::mojom::WindowOpenDisposition::kNewPopup) {
    params->tabstrip_add_types |= AddTabTypes::ADD_ACTIVE;
  }

  if (params->tabstrip_index != -1) {
    params->tabstrip_add_types |= AddTabTypes::ADD_FORCE_INDEX;
  }

  // Pre-fill navigated_or_inserted_contents. This is used as a flag
  // downstream to determine if contents_to_insert was provided.
  if (params->contents_to_insert) {
    params->navigated_or_inserted_contents = params->contents_to_insert.get();
  }

  // Calls after this point may coerce the disposition to NEW_WINDOW.

  // Confirm that there is a source or fallback browser for dispositions
  // that do not create a new window.
  if (params->disposition ==
          ui::mojom::WindowOpenDisposition::kNewBackgroundTab ||
      params->disposition ==
          ui::mojom::WindowOpenDisposition::kNewForegroundTab ||
      params->disposition == ui::mojom::WindowOpenDisposition::kCurrentTab) {
    AdjustBrowserInNavigateParams(params);
  }

  // Ensure that SWITCH_TO_TAB will succeed, coerce disposition otherwise.
  if (params->disposition == ui::mojom::WindowOpenDisposition::kSwitchToTab) {
    auto [bwi, index] =
        GetIndexAndBrowserOfMatchingTab(params->initiating_profile, *params);

    auto* target_contents = GetTargetWebContents(*params);
    if (!bwi || index < 0) {
      params->disposition =
          IsNtpOrAboutBlank(target_contents)
              ? ui::mojom::WindowOpenDisposition::kCurrentTab
              : ui::mojom::WindowOpenDisposition::kNewForegroundTab;
      AdjustBrowserInNavigateParams(params);
    }
  }

  return true;
}

// Starts loading `params->url` in `contents`, then runs
// `params->navigation_handle_callback`.
base::WeakPtr<content::NavigationHandle> StartNavigation(
    content::WebContents* contents,
    NavigateParams* params) {
  base::WeakPtr<content::NavigationHandle> handle =
      contents->GetController().LoadURLWithParams(
          LoadURLParamsFromNavigateParams(contents, params));
  if (handle && params->navigation_handle_callback) {
    std::move(params->navigation_handle_callback).Run(*handle);
  }
  return handle;
}

using NavigateCallback =
    base::OnceCallback<void(base::WeakPtr<content::NavigationHandle>)>;

void GetTabAndPerformNavigationAsync(NavigateParams* params,
                                     NavigateCallback callback,
                                     BrowserWindowInterface* bwi);

// Runs once the window created by CreateBrowserWindowAndNavigate() is ready, or
// with a null `bwi` if it couldn't be created.
void OnBrowserWindowCreated(
    NavigateParams* params,
    NavigateCallback callback,
    scoped_refptr<
        base::RefCountedData<base::WeakPtr<content::NavigationHandle>>> handle,
    BrowserWindowInterface* bwi) {
  if (bwi) {
    params->browser = bwi;
  } else {
    params->navigated_or_inserted_contents = nullptr;
  }
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(callback), handle->data));
}

// Creates a window for `params` and starts loading the page in a new tab while
// the window opens. If `params` has contents to insert, uses those instead.
void CreateBrowserWindowAndNavigate(NavigateParams* params,
                                    BrowserWindowCreateParams create_params,
                                    NavigateCallback callback) {
  create_params.web_contents = std::move(params->contents_to_insert);
  if (create_params.web_contents) {
    CreateBrowserWindow(std::move(create_params),
                        base::BindOnce(&GetTabAndPerformNavigationAsync, params,
                                       std::move(callback)));
    return;
  }

  create_params.web_contents = content::WebContents::Create(
      content::WebContents::CreateParams(&create_params.profile.get()));
  base::WeakPtr<content::WebContents> web_contents =
      create_params.web_contents->GetWeakPtr();
  auto handle = base::MakeRefCounted<
      base::RefCountedData<base::WeakPtr<content::NavigationHandle>>>();
  CreateBrowserWindow(std::move(create_params),
                      base::BindOnce(&OnBrowserWindowCreated, params,
                                     std::move(callback), handle));

  // Before returning, CreateBrowserWindow() has either wrapped `web_contents`
  // in a tab, so tab helpers see the navigation, or destroyed it because the
  // window can't be created.
  if (content::WebContents* raw_web_contents = web_contents.get()) {
    params->navigated_or_inserted_contents = raw_web_contents;
    handle->data = StartNavigation(raw_web_contents, params);
  }
}

// Helper to create/locate windows.
// If params->contents_to_insert is non-null, std::move() will be called on it.
void GetOrCreateBrowserWindowForDisposition(NavigateParams* params,
                                            NavigateCallback callback) {
  Profile* profile = params->initiating_profile;
  switch (params->disposition) {
    case ui::mojom::WindowOpenDisposition::kOffTheRecord:
      // The existing profile was already checked and is not OTR
      // so use an OTR profile and create a new window.
      profile = profile->GetPrimaryOTRProfile(/*create_if_needed=*/true);
      [[fallthrough]];
    case ui::mojom::WindowOpenDisposition::kNewWindow: {
      CreateBrowserWindowAndNavigate(
          params, BrowserWindowCreateParams(*profile, params->user_gesture),
          std::move(callback));
      break;
    }
    case ui::mojom::WindowOpenDisposition::kNewPopup: {
      BrowserWindowCreateParams create_params(
          BrowserWindowInterface::Type::TYPE_POPUP, *profile,
          params->user_gesture);
      create_params.initial_bounds = params->window_features.bounds;
      create_params.is_trusted_source = params->trusted_source;
      CreateBrowserWindowAndNavigate(params, std::move(create_params),
                                     std::move(callback));
      break;
    }
    case ui::mojom::WindowOpenDisposition::kSwitchToTab: {
      TrySwitchToMatchingTab(params);
      [[fallthrough]];
    }
    case ui::mojom::WindowOpenDisposition::kNewBackgroundTab:
      [[fallthrough]];
    case ui::mojom::WindowOpenDisposition::kNewForegroundTab:
      [[fallthrough]];
    case ui::mojom::WindowOpenDisposition::kIgnoreAction:
      [[fallthrough]];
    case ui::mojom::WindowOpenDisposition::kCurrentTab: {
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(&GetTabAndPerformNavigationAsync, params,
                                    std::move(callback), params->browser));
      break;
    }
    default:
      NOTIMPLEMENTED();
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(&GetTabAndPerformNavigationAsync, params,
                                    std::move(callback), nullptr));
  }
}

// Helper called in GetOrCreateTabForDisposition().
// Maps the NavigateParams to the appropriate Android TabLaunchType.
TabModel::TabLaunchType GetTabLaunchType(const NavigateParams* params) {
  using TabLaunchType = TabModel::TabLaunchType;

  bool is_background = params->disposition ==
                       ui::mojom::WindowOpenDisposition::kNewBackgroundTab;
  bool is_link = ui::PageTransitionCoreTypeIs(params->transition,
                                              ui::PAGE_TRANSITION_LINK);
  // 1. Background Navigation:
  if (is_background) {
    if (params->tabstrip_index != -1) {
      // Explicit index in background: skip adjacency logic in Java so the
      // passed index is respected.
      return TabLaunchType::FROM_SYNC_BACKGROUND;
    }
    if (is_link) {
      // Background Link (e.g., Ctrl+Click).
      // Use FROM_LONGPRESS_BACKGROUND to trigger "Group with Parent" logic
      // while keeping the tab in the background.
      return TabLaunchType::FROM_LONGPRESS_BACKGROUND;
    }
    // Generic Background (e.g., Middle-click Bookmark).
    // Use FROM_BROWSER_ACTIONS. In Java, this forces the tab to the END
    // of the model (ignoring adjacency) and keeps it backgrounded.
    return TabLaunchType::FROM_BROWSER_ACTIONS;
  }

  // 2. Foreground Navigation:
  if (ui::PageTransitionCoreTypeIs(params->transition,
                                   ui::PAGE_TRANSITION_AUTO_TOPLEVEL)) {
    // Automatic/programmatic top-level navigation (e.g., Glic or actor tabs).
    // Like `FROM_CHROME_UI`, `FROM_AUTO_TOPLEVEL` disables adjacency logic so
    // any explicit `params->tabstrip_index` is honored, without classifying
    // programmatic tabs as user-initiated Chrome UI actions.
    return TabLaunchType::FROM_AUTO_TOPLEVEL;
  }

  // Explicit index for non-`AUTO_TOPLEVEL` foreground navigations: use
  // `FROM_CHROME_UI` to disable adjacency logic so the requested index is
  // respected.
  if (params->tabstrip_index != -1) {
    return TabLaunchType::FROM_CHROME_UI;
  }

  if (is_link) {
    // Foreground Link.
    // Use FROM_LINK to trigger "Adjacent to Parent" logic and selection.
    return TabLaunchType::FROM_LINK;
  }

  if (ui::PageTransitionCoreTypeIs(params->transition,
                                   ui::PAGE_TRANSITION_TYPED) ||
      ui::PageTransitionCoreTypeIs(params->transition,
                                   ui::PAGE_TRANSITION_GENERATED)) {
    // Omnibox Navigation.
    // Use FROM_OMNIBOX to disable adjacency logic (placing it at the end).
    return TabLaunchType::FROM_OMNIBOX;
  }

  // Default Generic Foreground.
  return TabLaunchType::FROM_CHROME_UI;
}

// Helper to create a new tab.
// If params->contents_to_insert is non-null, std::move() will be called on it.
tabs::TabInterface* CreateNewTab(NavigateParams* params) {
  // On Android, TabListInterface is TabModel.
  TabModel* tab_model =
      static_cast<TabModel*>(TabListInterface::From(params->browser));
  if (!tab_model) {
    return nullptr;
  }

  // Select the TabLaunchType.
  TabModel::TabLaunchType launch_type = GetTabLaunchType(params);

  // Identify parent tab.
  // Parent tab is set to nullptr to avoid adjacency overrides when
  // launching from the Omnibox (which is always appended to the end).
  TabAndroid* parent = nullptr;
  bool should_inherit_opener =
      (params->tabstrip_add_types & AddTabTypes::ADD_INHERIT_OPENER) ||
      params->user_gesture;

  if (params->source_contents &&
      launch_type != TabModel::TabLaunchType::FROM_OMNIBOX &&
      should_inherit_opener) {
    parent = TabAndroid::FromWebContents(params->source_contents);
  }

  // Use the supplied WebContents or create a new one.
  std::unique_ptr<content::WebContents> web_contents;
  if (params->contents_to_insert) {
    web_contents = std::move(params->contents_to_insert);
  } else {
    content::WebContents::CreateParams create_params(
        params->initiating_profile);
    if (params->disposition ==
        ui::mojom::WindowOpenDisposition::kNewBackgroundTab) {
      create_params.initially_hidden = true;
    }
    web_contents = content::WebContents::Create(create_params);
  }

  // Create a new tab.
  bool should_pin = (params->tabstrip_add_types & AddTabTypes::ADD_PINNED) != 0;
  tabs::TabInterface* new_tab =
      tab_model->CreateTab(parent, std::move(web_contents),
                           params->tabstrip_index, launch_type, should_pin);

  // Early out if Java tab creation failed.
  if (!new_tab || !new_tab->GetContents()) {
    return nullptr;
  }

  // Bring the new tab to the foreground if necessary.
  if (params->tabstrip_add_types & AddTabTypes::ADD_ACTIVE) {
    tab_model->ActivateTab(new_tab->GetHandle());
  }

  // The new tab's WebContents is the target for our navigation.
  params->source_contents = new_tab->GetContents();
  return new_tab;
}

// Helper to create/locate tabs.
// If params->contents_to_insert is non-null, std::move() will be called on it.
tabs::TabInterface* GetOrCreateTabForDisposition(NavigateParams* params) {
  TabModel* tab_model =
      static_cast<TabModel*>(TabListInterface::From(params->browser));
  if (!tab_model) {
    return nullptr;
  }

  switch (params->disposition) {
    case ui::mojom::WindowOpenDisposition::kNewBackgroundTab:
      [[fallthrough]];
    case ui::mojom::WindowOpenDisposition::kNewForegroundTab:
      return CreateNewTab(params);
    case ui::mojom::WindowOpenDisposition::kCurrentTab:
      // CURRENT_TAB with contents_to_insert is handled the same as
      // NEW_FOREGROUND_TAB.
      if (params->contents_to_insert) {
        return CreateNewTab(params);
      }
      // Otherwise, return the source tab.
      if (params->source_contents) {
        return tabs::TabInterface::GetFromContents(params->source_contents);
      }
      // Otherwise use the active tab.
      [[fallthrough]];
    case ui::mojom::WindowOpenDisposition::kSwitchToTab:
      [[fallthrough]];
    case ui::mojom::WindowOpenDisposition::kOffTheRecord:
      // A new incognito window has already been created with a new tab.
      [[fallthrough]];
    case ui::mojom::WindowOpenDisposition::kNewPopup:
      [[fallthrough]];
    case ui::mojom::WindowOpenDisposition::kNewWindow: {
      // A new tab is already created when the new window is created on Android.
      // Just get the active tab.
      tabs::TabInterface* active_tab = tab_model->GetActiveTab();
      if (!active_tab) {
        return nullptr;
      }
      params->source_contents = active_tab->GetContents();
      return active_tab;
    }
    case ui::mojom::WindowOpenDisposition::kIgnoreAction: {
      if (!params->source_contents) {
        tabs::TabInterface* active_tab = tab_model->GetActiveTab();
        if (active_tab) {
          params->source_contents = active_tab->GetContents();
        }
      }
      params->browser = nullptr;
      return nullptr;
    }
    default:
      NOTIMPLEMENTED();
      return nullptr;
  }
}

base::WeakPtr<content::NavigationHandle> GetTabAndPerformNavigation(
    NavigateParams* params) {
  bool is_contents_inserted = params->navigated_or_inserted_contents != nullptr;
  tabs::TabInterface* tab = GetOrCreateTabForDisposition(params);
  if (!tab || !tab->GetContents()) {
    // `ui::mojom::WindowOpenDisposition::kIgnoreAction` exits here.
    return nullptr;
  }

  if (is_contents_inserted) {
    CHECK_EQ(params->navigated_or_inserted_contents, tab->GetContents(),
             base::NotFatalUntil::M162);
  }

  params->navigated_or_inserted_contents = tab->GetContents();

  // Skip navigation if already inserted existing contents.
  if (is_contents_inserted || !params->source_contents) {
    return nullptr;
  }

  // If SWITCH_TO_TAB found the tab, skip navigation unless crashed or
  // IGNORE_AND_NAVIGATE with different URL.
  if (params->disposition == ui::mojom::WindowOpenDisposition::kSwitchToTab) {
    content::WebContents* contents = params->navigated_or_inserted_contents;

    if (contents->IsCrashed()) {
      contents->GetController().Reload(content::ReloadType::NORMAL, true);
      return nullptr;
    }

    bool should_navigate_anyway =
        params->path_behavior == NavigateParams::IGNORE_AND_NAVIGATE &&
        contents->GetURL() != params->url;

    if (!should_navigate_anyway) {
      return nullptr;
    }
  }

  // Perform navigation.
  return StartNavigation(params->navigated_or_inserted_contents, params);
}

void GetTabAndPerformNavigationAsync(
    NavigateParams* params,
    base::OnceCallback<void(base::WeakPtr<content::NavigationHandle>)> callback,
    BrowserWindowInterface* bwi) {
  base::WeakPtr<content::NavigationHandle> handle = nullptr;
  if (bwi) {
    params->browser = bwi;
    handle = GetTabAndPerformNavigation(params);
  }

  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(callback), handle));
}

}  // end namespace

base::WeakPtr<content::NavigationHandle> Navigate(NavigateParams* params) {
  if (!AdjustNavigateParams(params)) {
    return nullptr;
  }

  // Only handles dispositions that do not require window operations.
  if (params->disposition != ui::mojom::WindowOpenDisposition::kCurrentTab &&
      params->disposition != ui::mojom::WindowOpenDisposition::kIgnoreAction &&
      params->disposition !=
          ui::mojom::WindowOpenDisposition::kNewBackgroundTab &&
      params->disposition !=
          ui::mojom::WindowOpenDisposition::kNewForegroundTab) {
    return nullptr;
  }

  return GetTabAndPerformNavigation(params);
}

void Navigate(NavigateParams* params,
              base::OnceCallback<void(base::WeakPtr<content::NavigationHandle>)>
                  callback) {
  if (!AdjustNavigateParams(params)) {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), nullptr));
    return;
  }

  GetOrCreateBrowserWindowForDisposition(params, std::move(callback));
}

bool IsAnyBrowserNavigationBlockedByLockedState() {
  return false;
}
