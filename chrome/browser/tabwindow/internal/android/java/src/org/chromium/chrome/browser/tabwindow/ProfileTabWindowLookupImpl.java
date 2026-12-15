// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabwindow;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelType;
import org.chromium.components.tab_groups.TabGroupId;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/** {@link ProfileTabWindowLookup} that reads the selectors of a {@link TabWindowManagerImpl}. */
@NullMarked
class ProfileTabWindowLookupImpl implements ProfileTabWindowLookup {
    private final TabWindowManagerImpl mTabWindowManager;
    private final Profile mProfile;

    ProfileTabWindowLookupImpl(TabWindowManagerImpl tabWindowManager, Profile profile) {
        mTabWindowManager = tabWindowManager;
        mProfile = profile;
    }

    @Override
    public List<TabModel> getAllTabModels() {
        if (mProfile.shutdownStarted()) return Collections.emptyList();
        List<TabModel> models = new ArrayList<>();
        for (TabModelSelector selector : mTabWindowManager.getAllTabModelSelectors()) {
            TabModel tabModel = getMatchingTabModel(selector);
            if (tabModel != null) {
                models.add(tabModel);
            }
        }
        return models;
    }

    @Override
    public @Nullable TabModel getTabModelByWindowId(@WindowId int windowId) {
        if (mProfile.shutdownStarted()) return null;
        return getMatchingTabModel(mTabWindowManager.getTabModelSelectorById(windowId));
    }

    @Override
    public @WindowId int findWindowIdForTabGroup(
            TabGroupId tabGroupId, boolean includeClosingGroups) {
        if (mProfile.shutdownStarted()) return TabWindowManager.INVALID_WINDOW_ID;
        if (mProfile.isOffTheRecord()
                && !ChromeFeatureList.sCrossWindowTabGroupOperations.isEnabled()) {
            return TabWindowManager.INVALID_WINDOW_ID;
        }
        for (TabModelSelector selector : mTabWindowManager.getAllTabModelSelectors()) {
            if (!selector.isTabStateInitialized()) continue;

            TabModel tabModel = getMatchingTabModel(selector);
            if (tabModel == null) continue;
            if (tabModel.containsTabGroup(tabGroupId)) {
                return mTabWindowManager.getWindowIdForSelector(selector);
            }
            if (includeClosingGroups && hasGroupInComprehensiveModel(tabModel, tabGroupId)) {
                return mTabWindowManager.getWindowIdForSelector(selector);
            }
        }

        return TabWindowManager.INVALID_WINDOW_ID;
    }

    @Override
    public @Nullable Tab getTabById(@TabId int tabId) {
        if (mProfile.shutdownStarted()) return null;
        for (TabModelSelector selector : mTabWindowManager.getAllTabModelSelectors()) {
            Tab tab = getTabFromTabModelSelector(selector, tabId);
            if (tab != null) return tab;
        }
        for (TabModelSelector selector : mTabWindowManager.getCustomTabsTabModelSelectors()) {
            Tab tab = getTabFromTabModelSelector(selector, tabId);
            if (tab != null) return tab;
        }
        Tab asyncTab = mTabWindowManager.getAsyncTabById(tabId);
        if (asyncTab != null && mProfile.equals(asyncTab.getProfile())) {
            return asyncTab;
        }
        return getTabFromTabModelSelector(mTabWindowManager.getArchivedTabModelSelector(), tabId);
    }

    @Override
    public @Nullable Tab getTabById(@TabId int tabId, @WindowId int windowId) {
        if (mProfile.shutdownStarted()) return null;
        return getTabFromTabModelSelector(
                mTabWindowManager.getTabModelSelectorById(windowId), tabId);
    }

    private @Nullable Tab getTabFromTabModelSelector(
            @Nullable TabModelSelector selector, @TabId int tabId) {
        TabModel tabModel = getMatchingTabModel(selector);
        return tabModel != null ? tabModel.getTabById(tabId) : null;
    }

    private static boolean hasGroupInComprehensiveModel(TabModel tabModel, TabGroupId tabGroupId) {
        for (Tab tab : tabModel.getComprehensiveModel()) {
            if (tabGroupId.equals(tab.getTabGroupId())) {
                return true;
            }
        }
        return false;
    }

    private @Nullable TabModel getMatchingTabModel(@Nullable TabModelSelector selector) {
        if (selector == null) return null;
        TabModel tabModel = selector.getModel(mProfile.isOffTheRecord());
        if (tabModel.getTabModelType() == TabModelType.EMPTY
                || !mProfile.equals(tabModel.getProfile())) {
            return null;
        }
        return tabModel;
    }
}
