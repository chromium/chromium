// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_RECENT_TABS_MODEL_RECENTLY_CLOSED_REOPEN_UTIL_H_
#define IOS_CHROME_BROWSER_RECENT_TABS_MODEL_RECENTLY_CLOSED_REOPEN_UTIL_H_

class PrefService;

// Records that the user just reopened a recently closed tab from Recent Tabs.
// `prefs` must be a non-null regular profile PrefService.
void RecordRecentlyClosedTabReopen(PrefService* prefs);

#endif  // IOS_CHROME_BROWSER_RECENT_TABS_MODEL_RECENTLY_CLOSED_REOPEN_UTIL_H_
