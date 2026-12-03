// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_OMNIBOX_POPUP_OMNIBOX_POPUP_WINDOW_CONTEXT_H_
#define CHROME_BROWSER_UI_WEBUI_OMNIBOX_POPUP_OMNIBOX_POPUP_WINDOW_CONTEXT_H_

#include "base/memory/raw_ptr.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/searchbox_handler.h"

class BrowserWindowInterface;
class OmniboxController;

// What an omnibox popup WebUI binds to in the window that embeds it.
struct OmniboxPopupWindowContext {
  // Must be non-null when passed to `OmniboxPopupUI::AttachToWindow()`.
  raw_ptr<OmniboxController> omnibox_controller = nullptr;
  // Null in windows without a browser, e.g. captive portal windows.
  raw_ptr<BrowserWindowInterface> browser_window = nullptr;
  // Told about embedded permission prompts. May be null.
  raw_ptr<SearchboxHandler::Delegate> searchbox_delegate = nullptr;
};

#endif  // CHROME_BROWSER_UI_WEBUI_OMNIBOX_POPUP_OMNIBOX_POPUP_WINDOW_CONTEXT_H_
