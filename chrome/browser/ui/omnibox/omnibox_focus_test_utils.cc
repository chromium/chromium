// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/omnibox/omnibox_focus_test_utils.h"

#include "base/test/run_until.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"

namespace omnibox::test {

bool IsOmniboxFocused(const BrowserWindowInterface* browser) {
  const BrowserWindow* const window = BrowserWindow::FromBrowser(browser);
  LocationBar* const location_bar = window ? window->GetLocationBar() : nullptr;
  OmniboxController* const controller =
      location_bar ? location_bar->GetOmniboxController() : nullptr;
  return controller && controller->edit_model()->has_focus();
}

bool WaitForOmniboxFocus(const BrowserWindowInterface* browser, bool focused) {
  // There is no observer for omnibox focus changes, so poll.
  return base::test::RunUntil(
      [&]() { return IsOmniboxFocused(browser) == focused; });
}

}  // namespace omnibox::test
