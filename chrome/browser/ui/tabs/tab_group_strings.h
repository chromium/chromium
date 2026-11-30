// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_TABS_TAB_GROUP_STRINGS_H_
#define CHROME_BROWSER_UI_TABS_TAB_GROUP_STRINGS_H_

#include <string>

class TabGroup;

namespace tab_groups {

// Returns a localized description of the group's contents, built from the
// title of its first tab and the number of other tabs (e.g. "Google Search"
// and 3 other tabs). It stands in for the title of an unnamed group and is
// used in accessibility strings. `tab_group` must not be empty.
std::u16string GetGroupContentString(const TabGroup* tab_group);

// Returns the title to show for the group: the title the user gave it, or
// GetGroupContentString() when the group is unnamed.
std::u16string GetGroupDisplayedTitle(const TabGroup* tab_group);

}  // namespace tab_groups

#endif  // CHROME_BROWSER_UI_TABS_TAB_GROUP_STRINGS_H_
