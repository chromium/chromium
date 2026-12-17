// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tasks.tab_management.labels.TabCardLabelData;
import org.chromium.components.tab_groups.TabGroupId;

import java.util.Map;
import java.util.Set;

/** Interface for the notification handler for tab notifications components. */
@NullMarked
public interface TabListNotificationHandler {
    /**
     * Update the notification bubble indicating a new status for all tab strip items.
     *
     * @param tabIdsToBeUpdated The set of tab ids that require an update.
     * @param hasUpdate Whether the tab items should show a new update status or not.
     */
    void updateTabStripNotificationBubble(Set<Integer> tabIdsToBeUpdated, boolean hasUpdate);

    /**
     * Update the {@link TabCardLabelData} for tabs in the tab list.
     *
     * @param labelData A map of tab IDs to {@link TabCardLabelData} to update. Can use a null value
     *     to reset.
     */
    void updateTabCardLabels(Map<Integer, @Nullable TabCardLabelData> labelData);

    /**
     * Update the {@link TabCardLabelData} for tab groups in the tab list.
     *
     * @param labelData A map of tab group IDs to {@link TabCardLabelData} to update. Can use a null
     *     value to reset.
     */
    void updateTabGroupCardLabels(Map<TabGroupId, @Nullable TabCardLabelData> labelData);
}
