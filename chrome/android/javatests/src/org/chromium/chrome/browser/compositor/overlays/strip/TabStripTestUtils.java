// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.overlays.strip;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;

import org.chromium.base.ThreadUtils;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.compositor.layouts.LayoutManagerChrome;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

// Test helper for Tab Strip features.
public class TabStripTestUtils {

    /**
     * Creates a tab group from two tabs (by index) in the selected model. Note: with multiple
     * groups, the title may not appear at firstIndex, the assert needs to be updated accordingly.
     *
     * @param activity The hosting ChromeTabbedActivity.
     * @param isIncognito Whether the tab is in incognito.
     * @param firstIndex The first tab index to group.
     * @param secondIndex The second tab index to group.
     */
    public static void createTabGroup(
            ChromeTabbedActivity activity, boolean isIncognito, int firstIndex, int secondIndex) {
        // 1. Assert the correct tab model is selected.
        assertEquals(
                "The wrong tab model is selected",
                isIncognito,
                activity.getTabModelSelector().isIncognitoSelected());

        // 2. Group the two tabs.
        List<Tab> tabGroup =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                new ArrayList<>(
                                        Arrays.asList(
                                                activity.getCurrentTabModel().getTabAt(firstIndex),
                                                activity.getCurrentTabModel()
                                                        .getTabAt(secondIndex))));
        TabUiTestHelper.createTabGroup(activity, isIncognito, tabGroup);
        StripLayoutHelper stripLayoutHelper = getActiveStripLayoutHelper(activity);
        StripLayoutView[] views = stripLayoutHelper.getStripLayoutViewsForTesting();
        assertTrue(
                "The view should be a group title.",
                views[firstIndex] instanceof StripLayoutGroupTitle);
    }

    /**
     * @param activity The hosting ChromeTabbedActivity.
     * @param isIncognito Whether the tab is in incognito.
     * @return The {@link TabModel} to act on.
     */
    public static TabModel getTabModel(ChromeTabbedActivity activity, boolean isIncognito) {
        return activity.getTabModelSelector().getModel(isIncognito);
    }

    /**
     * @param activity The main activity that contains the TabStrips.
     * @return The TabStrip for the specified model.
     */
    public static StripLayoutHelper getActiveStripLayoutHelper(ChromeTabbedActivity activity) {
        LayoutManagerChrome layoutManager = activity.getLayoutManager();
        if (layoutManager == null) return null;
        StripLayoutHelperManager manager = layoutManager.getStripLayoutHelperManager();
        if (manager != null) {
            return manager.getActiveStripLayoutHelper();
        }
        return null;
    }
}
