// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.recent_tabs;

import org.chromium.build.annotations.NullMarked;
import org.chromium.components.tab_groups.TabGroupId;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/** Represents a recent closure of multiple tabs and groups (AKA Window) from TabRestoreService. */
@NullMarked
public class RecentlyClosedBulkEvent extends SessionRecentlyClosedEntry
        implements TabGroupContainer {
    private final List<RecentlyClosedTab> mTabs = new ArrayList<>();
    private final Map<TabGroupId, String> mTabGroupIdToTitle = new HashMap<>();

    /**
     * @param sessionId The Session ID of this entry.
     * @param timestamp The milliseconds since the Unix Epoch this entry was created.
     */
    public RecentlyClosedBulkEvent(int sessionId, long timestamp) {
        super(sessionId, timestamp);
    }

    /** Returns a list of {@link RecentlyClosedTab} in this event. */
    @Override
    public List<RecentlyClosedTab> getTabs() {
        return mTabs;
    }

    /** Returns a map of {@link RecentlyClosedTab#getTabGroupId()} to group titles. */
    public Map<TabGroupId, String> getTabGroupIdToTitleMap() {
        return mTabGroupIdToTitle;
    }
}
