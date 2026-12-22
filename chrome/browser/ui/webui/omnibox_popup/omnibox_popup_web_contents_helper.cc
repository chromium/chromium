// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_web_contents_helper.h"

#include "base/functional/bind.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_window_context.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "components/tabs/public/tab_interface.h"

namespace {

// Returns the `OmniboxController` of `browser`'s location bar, if any.
OmniboxController* GetOmniboxControllerForBrowser(
    BrowserWindowInterface* browser) {
  if (!browser) {
    return nullptr;
  }
  // The window can be absent in unit tests that stub out the browser.
  BrowserWindow* const browser_window = BrowserWindow::FromBrowser(browser);
  LocationBar* const location_bar =
      browser_window ? browser_window->GetLocationBar() : nullptr;
  return location_bar ? location_bar->GetOmniboxController() : nullptr;
}

}  // namespace

OmniboxPopupWebContentsHelper::OmniboxPopupWebContentsHelper(
    content::WebContents* web_contents)
    : content::WebContentsUserData<OmniboxPopupWebContentsHelper>(
          *web_contents) {
  // If the WebUI Omnibox popup is hosted in a tab, use the `OmniboxController`
  // of the tab's current browser window, and keep following the tab as it
  // moves between windows.
  tabs::TabInterface* const tab =
      tabs::TabInterface::MaybeGetFromContents(web_contents);
  if (!tab) {
    return;
  }
  ObserveTab(tab);
  // Some reparenting paths, such as "Show as tab" for a popup window, destroy
  // the tab and wrap the `WebContents` in a new one. Follow the new tab.
  // `base::Unretained(this)` is safe because `this` owns the subscription.
  tab_interface_changed_subscription_ = webui::RegisterTabInterfaceChanged(
      web_contents,
      base::BindRepeating(&OmniboxPopupWebContentsHelper::OnTabInterfaceChanged,
                          base::Unretained(this)));
}

OmniboxPopupWebContentsHelper::~OmniboxPopupWebContentsHelper() = default;

void OmniboxPopupWebContentsHelper::AttachToWindow(
    const OmniboxPopupWindowContext& context) {
  CHECK(context.omnibox_controller);
  omnibox_controller_ = context.omnibox_controller;
  searchbox_delegate_ = context.searchbox_delegate;
  webui::SetBrowserWindowInterface(&GetWebContents(), context.browser_window);
}

void OmniboxPopupWebContentsHelper::DetachFromWindow() {
  omnibox_controller_ = nullptr;
  searchbox_delegate_ = nullptr;
  advance_focus_callback_.Reset();
  context_menu_action_callback_.Reset();
  webui::SetBrowserWindowInterface(&GetWebContents(), nullptr);
}

base::CallbackListSubscription
OmniboxPopupWebContentsHelper::RegisterTabWindowChanged(
    TabWindowChangedCallback callback) {
  return tab_window_changed_callbacks_.Add(std::move(callback));
}

#if !BUILDFLAG(IS_ANDROID)
base::CallbackListSubscription
OmniboxPopupWebContentsHelper::RegisterComposeboxHandlerReady(
    base::OnceClosure callback) {
  return composebox_handler_ready_callbacks_.Add(std::move(callback));
}

void OmniboxPopupWebContentsHelper::NotifyComposeboxHandlerReady() {
  composebox_handler_ready_callbacks_.Notify();
}
#endif  // !BUILDFLAG(IS_ANDROID)

void OmniboxPopupWebContentsHelper::ObserveTab(tabs::TabInterface* tab) {
  tab_will_detach_subscription_ = {};
  tab_did_insert_subscription_ = {};
  if (!tab) {
    SetTabWindowController(nullptr);
    return;
  }
  // The tab may not be in a window yet, in which case `OnTabDidInsert()` picks
  // up the controller once it is.
  SetTabWindowController(
      GetOmniboxControllerForBrowser(tab->GetBrowserWindowInterface()));
  // `base::Unretained(this)` is safe because `this` owns the subscriptions.
  tab_will_detach_subscription_ = tab->RegisterWillDetach(base::BindRepeating(
      &OmniboxPopupWebContentsHelper::OnTabWillDetach, base::Unretained(this)));
  tab_did_insert_subscription_ = tab->RegisterDidInsert(base::BindRepeating(
      &OmniboxPopupWebContentsHelper::OnTabDidInsert, base::Unretained(this)));
}

void OmniboxPopupWebContentsHelper::OnTabInterfaceChanged() {
  ObserveTab(webui::GetTabInterface(&GetWebContents()));
}

void OmniboxPopupWebContentsHelper::OnTabWillDetach(
    tabs::TabInterface* tab,
    tabs::TabInterface::DetachReason reason) {
  // The old window, and its `OmniboxController`, may be destroyed before the
  // tab is inserted into another window.
  SetTabWindowController(nullptr);
}

void OmniboxPopupWebContentsHelper::OnTabDidInsert(tabs::TabInterface* tab) {
  SetTabWindowController(
      GetOmniboxControllerForBrowser(tab->GetBrowserWindowInterface()));
}

void OmniboxPopupWebContentsHelper::SetTabWindowController(
    OmniboxController* controller) {
  if (omnibox_controller_ == controller) {
    return;
  }
  omnibox_controller_ = controller;
  tab_window_changed_callbacks_.Notify(controller);
}

WEB_CONTENTS_USER_DATA_KEY_IMPL(OmniboxPopupWebContentsHelper);
