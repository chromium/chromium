// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit.tabmodel;

import org.chromium.base.test.transit.ConditionStatus;
import org.chromium.base.test.transit.UiThreadCondition;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.components.tab_groups.TabGroupId;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.function.Supplier;

/** Check that the tab group represented by the card exists in the tab model. */
public class TabGroupExistsCondition extends UiThreadCondition {

    private final Supplier<TabModel> mTabModelSupplier;
    private final List<Integer> mTabIdsToGroup;

    public TabGroupExistsCondition(
            Supplier<TabModel> tabModelSupplier, List<Integer> tabIdsToGroup) {
        mTabModelSupplier = dependOnSupplier(tabModelSupplier, "TabModel");
        mTabIdsToGroup = tabIdsToGroup;
    }

    @Override
    protected ConditionStatus checkWithSuppliers() {
        TabModel tabModel = mTabModelSupplier.get();
        int firstTabId = mTabIdsToGroup.get(0);
        Tab firstTab = tabModel.getTabById(firstTabId);
        if (firstTab == null) {
            return notFulfilled("tab %d not found", firstTabId);
        }
        TabGroupId tabGroupId = firstTab.getTabGroupId();
        if (tabGroupId == null) {
            return notFulfilled("tab %d is not in a tab group", firstTabId);
        }
        List<Tab> tabsInGroup = tabModel.getTabsInGroup(tabGroupId);
        if (tabsInGroup.isEmpty()) {
            return notFulfilled("tabsInGroup is empty");
        }

        List<@TabId Integer> tabIds = new ArrayList<>(tabsInGroup.size());
        for (Tab tab : tabsInGroup) {
            tabIds.add(tab.getId());
        }

        Collections.sort(tabIds);
        return whether(mTabIdsToGroup.equals(tabIds), "tabIds: %s", tabIds);
    }

    @Override
    public String buildDescription() {
        return String.format("TabGroup exists with tabIds %s", mTabIdsToGroup);
    }
}
