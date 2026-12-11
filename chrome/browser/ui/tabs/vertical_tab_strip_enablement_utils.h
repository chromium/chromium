// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_TABS_VERTICAL_TAB_STRIP_ENABLEMENT_UTILS_H_
#define CHROME_BROWSER_UI_TABS_VERTICAL_TAB_STRIP_ENABLEMENT_UTILS_H_

#include "chrome/browser/ui/tabs/vertical_tab_strip_metrics.h"

class BrowserWindowInterface;
class Profile;

namespace tabs {

class VerticalTabStripStateController;

// Enables vertical tabs from an asymmetrical entry point (such as IPH or What's
// New) and displays the undo infobar across eligible windows of `profile` if
// this is the user's first time entering vertical tabs. `profile` must be
// non-null and `controller` may be null (falling back to updating `profile`'s
// prefs directly).
void EnableVerticalTabsFromAsymmetricalEntryPoint(
    Profile* profile,
    VerticalTabStripStateController* controller,
    VerticalTabStripEntryPoint entry_point);

// Returns true if `browser` is eligible to display the vertical tabs undo
// infobar (normal, non-OTR, non-guest window belonging to the triggering
// profile while displaying vertical tabs).
bool ShouldShowVerticalTabsUndoInfoBar(BrowserWindowInterface* browser);

}  // namespace tabs

#endif  // CHROME_BROWSER_UI_TABS_VERTICAL_TAB_STRIP_ENABLEMENT_UTILS_H_
