// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_web_contents_helper.h"

#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_window_context.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"

OmniboxPopupWebContentsHelper::OmniboxPopupWebContentsHelper(
    content::WebContents* web_contents)
    : content::WebContentsUserData<OmniboxPopupWebContentsHelper>(
          *web_contents) {
  // If the WebUI Omnibox popup is hosted in a tab, find the OmniboxController
  // on the current browser window, and make it available to the OmniboxPopupUI.
  if (BrowserWindowInterface* browser =
          GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(
              web_contents)) {
    // The window can be absent in unit tests that stub out the browser.
    BrowserWindow* const browser_window = BrowserWindow::FromBrowser(browser);
    if (auto* location_bar =
            browser_window ? browser_window->GetLocationBar() : nullptr) {
      set_omnibox_controller(location_bar->GetOmniboxController());
    }
  }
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
  webui::SetBrowserWindowInterface(&GetWebContents(), nullptr);
}

WEB_CONTENTS_USER_DATA_KEY_IMPL(OmniboxPopupWebContentsHelper);
