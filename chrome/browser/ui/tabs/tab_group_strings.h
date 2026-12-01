// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_TABS_TAB_GROUP_STRINGS_H_
#define CHROME_BROWSER_UI_TABS_TAB_GROUP_STRINGS_H_

#include <string>

class TabGroup;

namespace tabs {
struct TabGroupData;
}

namespace tab_groups {

// Returns a localized description of the group's contents, built from the
// title of its first tab and the number of other tabs (e.g. "Google Search"
// and 3 other tabs). It stands in for the title of an unnamed group and is
// used in accessibility strings. `tab_group` must not be empty.
std::u16string GetGroupContentString(const TabGroup* tab_group);

// Returns the title to show for the group: the title the user gave it, or
// GetGroupContentString() when the group is unnamed.
std::u16string GetGroupDisplayedTitle(const TabGroup* tab_group);

// Returns the accessible name of a tab group header, built from the hover
// card data of the group: whether it is shared, its title (or the number of
// tabs when it is unnamed), the titles of its first tabs and whether it is
// collapsed.
std::u16string GetHoverCardAccessibilityText(const tabs::TabGroupData& data);

// Like GetHoverCardAccessibilityText(), for a group that is in focus mode.
std::u16string GetFocusedGroupAccessibilityText(const tabs::TabGroupData& data);

// Like GetHoverCardAccessibilityText(), for an ephemeral group. The text
// describes the focused tabs rather than a group.
std::u16string GetEphemeralGroupAccessibilityText(
    const tabs::TabGroupData& data);

}  // namespace tab_groups

#endif  // CHROME_BROWSER_UI_TABS_TAB_GROUP_STRINGS_H_
