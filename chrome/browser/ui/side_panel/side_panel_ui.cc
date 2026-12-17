// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/side_panel/side_panel_ui.h"

#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"

DEFINE_USER_DATA(SidePanelUI);

SidePanelUI::ShowOptions::ShowOptions(SidePanelOpenTrigger open_trigger)
    : open_trigger(open_trigger) {}

// static
SidePanelUI* SidePanelUI::From(BrowserWindowInterface* browser) {
  return browser ? Get(browser->GetUnownedUserDataHost()) : nullptr;
}

// static
const SidePanelUI* SidePanelUI::From(const BrowserWindowInterface* browser) {
  return browser ? Get(browser->GetUnownedUserDataHost()) : nullptr;
}

content::WebContents* SidePanelUI::GetFocusedZoomableContents() {
  return nullptr;
}

SidePanelEntry* SidePanelUI::GetLoadingEntryForTesting() const {
  return nullptr;
}
