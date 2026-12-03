// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/metrics/critical_user_journeys/critical_user_journey_browser_utils.h"

#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/desktop_browser_window_capabilities.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"

namespace metrics {

bool IsBrowserClosing(BrowserWindowInterface* browser_window) {
  if (!browser_window || browser_window->IsDeleteScheduled()) {
    return true;
  }
  if (TabStripModel* const tab_strip_model = browser_window->GetTabStripModel();
      tab_strip_model && tab_strip_model->closing_all()) {
    return true;
  }
  if (DesktopBrowserWindowCapabilities* const capabilities =
          browser_window->capabilities();
      capabilities && capabilities->IsAttemptingToCloseBrowser()) {
    return true;
  }
  return false;
}

bool IsEligibleBrowserForCuj(BrowserWindowInterface* browser_window) {
  if (!browser_window || IsBrowserClosing(browser_window)) {
    return false;
  }
  Profile* const profile = browser_window->GetProfile();
  return profile && profile->IsRegularProfile() &&
         browser_window->GetType() == BrowserWindowInterface::Type::TYPE_NORMAL;
}

void EmitBrowserCujEvent(BrowserWindowInterface* browser_window,
                         ui::CustomElementEventType event_type) {
  if (!IsEligibleBrowserForCuj(browser_window)) {
    return;
  }
  if (auto* const browser_elements = BrowserElements::From(browser_window)) {
    browser_elements->NotifyEvent(kBrowserViewElementId, event_type);
  }
}

}  // namespace metrics
