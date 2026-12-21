// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import android.content.Context;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.components.tab_groups.TabGroupId;

import java.util.List;
import java.util.Objects;
import java.util.function.Supplier;

/** Helper class to handle tab group title related utilities. */
@NullMarked
public class TabGroupTitleUtils {
    /** Represents an unset or default tab group title. */
    public static final String UNSET_TAB_GROUP_TITLE = "";

    /**
     * @param title The title to check.
     * @return Whether the title is unset.
     */
    public static boolean isTitleUnset(String title) {
        return UNSET_TAB_GROUP_TITLE.equals(title);
    }

    /**
     * @param context Context for accessing resources.
     * @param numRelatedTabs The number of related tabs.
     * @return the default title for the tab group.
     */
    public static String getDefaultTitle(Context context, int numRelatedTabs) {
        return context.getResources()
                .getQuantityString(
                        R.plurals.bottom_tab_grid_title_placeholder,
                        numRelatedTabs,
                        numRelatedTabs);
    }

    /**
     * @param context To load resources from.
     * @param newTitle the new title.
     * @param numRelatedTabs the number of related tabs in the group.
     * @return whether the newTitle is a match for the default string.
     */
    public static boolean isDefaultTitle(Context context, String newTitle, int numRelatedTabs) {
        // TODO(crbug.com/40895368): Consider broadening this check for differing numbers of related
        // tabs. This is difficult due to this being a translated plural string.
        String defaultTitle = getDefaultTitle(context, numRelatedTabs);
        return Objects.equals(newTitle, defaultTitle);
    }

    /**
     * Returns a displayable title for a given tab group by {@link TabGroupId}. While this function
     * can help some UI surfaces, sometimes it is difficult to follow MVC with this approach.
     *
     * @param context To load resources from.
     * @param tabModel To read tab and tab group data from.
     * @param tabGroupId The identifying tab group id of the tab group.
     * @return A non-null string that can be shown to users.
     */
    public static String getDisplayableTitle(
            Context context, TabModel tabModel, @Nullable TabGroupId tabGroupId) {
        if (tabGroupId == null || !tabModel.containsTabGroup(tabGroupId)) {
            return getDefaultTitle(context, /* numRelatedTabs= */ 0);
        }
        return getDisplayableTitle(
                context,
                tabModel.getTabGroupTitle(tabGroupId),
                () -> tabModel.getTabsInGroup(tabGroupId));
    }

    /**
     * Returns the displayable title for a tab group, falling back to a default title counting
     * non-closing tabs when the explicit title is unset.
     *
     * @param context To load resources from.
     * @param explicitTitle The stored explicit title, or {@link #UNSET_TAB_GROUP_TITLE}.
     * @param tabsSupplier Supplies the group's tabs if {@code explicitTitle} is unset.
     * @return A non-null string that can be shown to users.
     */
    public static String getDisplayableTitle(
            Context context, String explicitTitle, Supplier<List<Tab>> tabsSupplier) {
        if (isTitleUnset(explicitTitle)) {
            int tabCount = 0;
            for (Tab tab : tabsSupplier.get()) {
                if (!tab.isClosing()) {
                    tabCount++;
                }
            }
            return getDefaultTitle(context, tabCount);
        } else {
            return explicitTitle;
        }
    }
}
