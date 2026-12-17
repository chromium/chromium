// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import org.chromium.base.Callback;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tabmodel.undo.UndoClosureSnapshot;
import org.chromium.components.split_tabs.SplitTabId;
import org.chromium.components.split_tabs.SplitTabVisualData;
import org.chromium.components.split_tabs.SplitUpdateType;
import org.chromium.components.tab_group_sync.TabGroupUiActionHandler;
import org.chromium.components.tab_groups.TabGroupId;

import java.util.Collections;
import java.util.List;

/**
 * A TabModel implementation that stubs out all mutating operations and throws exceptions. Used to
 * enforce that a window only uses one type of profile (regular or incognito).
 */
@NullMarked
public class StubTabModel extends EmptyTabModel {
    private final boolean mIsIncognito;
    private final String mMessage;
    private final @Nullable Profile mProfile;
    private final NonNullObservableSupplier<List<Tab>> mForegroundTabsSupplier =
            ObservableSuppliers.createNonNull(Collections.emptyList());
    private final NonNullObservableSupplier<Integer> mTabCountSupplier =
            ObservableSuppliers.alwaysZero();
    private final TabRemover mTabRemover =
            new TabRemover() {
                @Override
                public void closeTabs(
                        TabClosureParams tabClosureParams,
                        boolean allowDialog,
                        @Nullable TabModelActionListener listener) {
                    if (tabClosureParams.tabCloseType != TabCloseType.ALL) {
                        throw error();
                    }
                }

                @Override
                public void prepareCloseTabs(
                        TabClosureParams tabClosureParams,
                        boolean allowDialog,
                        @Nullable TabModelActionListener listener,
                        Callback<TabClosureParams> onPreparedCallback) {
                    if (tabClosureParams.tabCloseType != TabCloseType.ALL) {
                        throw error();
                    }
                }

                @Override
                public void forceCloseTabs(TabClosureParams tabClosureParams) {
                    if (tabClosureParams.tabCloseType != TabCloseType.ALL) {
                        throw error();
                    }
                }

                @Override
                public void removeTab(
                        Tab tab, boolean allowDialog, @Nullable TabModelActionListener listener) {
                    throw error();
                }
            };

    public StubTabModel(boolean isIncognito, @Nullable Profile profile) {
        super();
        mIsIncognito = isIncognito;
        mProfile = profile;
        mMessage =
                isIncognito
                        ? "Cannot use Incognito tabs in a Regular-only window."
                        : "Cannot use Regular tabs in an Incognito-only window.";
    }

    private UnsupportedOperationException error() {
        return new UnsupportedOperationException(mMessage);
    }

    @Override
    public @Nullable Profile getProfile() {
        return mProfile;
    }

    @Override
    public boolean isIncognito() {
        return mIsIncognito;
    }

    @Override
    public boolean isOffTheRecord() {
        return mIsIncognito;
    }

    @Override
    public boolean isIncognitoBranded() {
        return mIsIncognito;
    }

    @Override
    public NullableObservableSupplier<Tab> getCurrentTabSupplier() {
        return ObservableSuppliers.alwaysNull();
    }

    @Override
    public NonNullObservableSupplier<List<Tab>> getForegroundTabsSupplier() {
        return mForegroundTabsSupplier;
    }

    @Override
    public NonNullObservableSupplier<Integer> getTabCountSupplier() {
        return mTabCountSupplier;
    }

    // Mutating methods that must throw to enforce isolation

    @Override
    public void setIndex(int i, @TabSelectionType int type) {
        throw error();
    }

    @Override
    public void moveTab(int id, int newIndex) {
        throw error();
    }

    @Override
    public void pinTab(int tabId, boolean showUngroupDialog) {
        throw error();
    }

    @Override
    public void unpinTab(int tabId) {
        throw error();
    }

    @Override
    public TabCreator getTabCreator() {
        throw error();
    }

    @Override
    public void addTab(
            Tab tab, int index, @TabLaunchType int type, @TabCreationState int creationState) {
        throw error();
    }

    @Override
    public void removeTab(Tab tab) {
        throw error();
    }

    @Override
    public void detachTabForReparenting(Tab tab) {
        throw error();
    }

    @Override
    public @Nullable Tab duplicateTab(Tab tab) {
        throw error();
    }

    @Override
    public void moveGroupToIndex(TabGroupId tabGroupId, int newIndex) {
        throw error();
    }

    @Override
    public void createSingleTabGroup(Tab tab) {
        throw error();
    }

    @Override
    public void createTabGroupForTabGroupSync(List<Tab> tabs, TabGroupId tabGroupId) {
        throw error();
    }

    @Override
    public void mergeListOfTabsToGroup(
            List<Tab> tabs, Tab destinationTab, @Nullable Integer indexInGroup, int notify) {
        throw error();
    }

    @Override
    public void mergeListOfTabsToExistingGroup(
            List<Tab> tabs,
            TabGroupId destinationGroupId,
            @Nullable Integer indexInGroup,
            @TabGroupMergeNotificationType int notify) {
        throw error();
    }

    @Override
    public void moveTabOutOfGroupInDirection(int sourceTabId, boolean trailing) {
        throw error();
    }

    @Override
    public boolean closeTabs(TabClosureParams tabClosureParams) {
        if (tabClosureParams.tabCloseType == TabCloseType.ALL) {
            return false;
        }
        throw error();
    }

    @Override
    public TabRemover getTabRemover() {
        return mTabRemover;
    }

    @Override
    public TabUngrouper getTabUngrouper() {
        throw error();
    }

    @Override
    public int[] restoreClosedTabsForUndo(
            UndoClosureSnapshot snapshot,
            boolean reselect,
            @Nullable TabGroupUiActionHandler tabGroupUiActionHandler) {
        throw error();
    }

    @Override
    public void openMostRecentlyClosedEntry() {
        throw error();
    }

    @Override
    public void setActive(boolean active) {
        if (active) {
            throw error();
        }
    }

    @Override
    public void notifyWillActiveStateChange(boolean active) {
        // The logic here should be consistent with setActive().
        if (active) {
            throw error();
        }
    }

    @Override
    public void notifyDidActiveStateChange(boolean active) {
        // The logic here should be consistent with setActive().
        if (active) {
            throw error();
        }
    }

    @Override
    public void notifyWillRemoveTabGroup(TabGroupId tabGroupId) {
        throw error();
    }

    @Override
    public @Nullable Tab getHierarchicalNextTab(Tab closingTab, List<Tab> closingTabs) {
        throw error();
    }

    @Override
    public @Nullable SplitTabId createSplit(List<Tab> tabs, SplitTabVisualData visualData) {
        throw error();
    }

    @Override
    public void unsplit(SplitTabId splitTabId) {
        throw error();
    }

    @Override
    public void updateTabInSplit(Tab tabInSplit, Tab tabToMove, @SplitUpdateType int updateType) {
        throw error();
    }

    @Override
    public void reverseSplit(SplitTabId splitTabId) {
        throw error();
    }

    @Override
    public void setSplitTabVisualData(SplitTabId splitTabId, SplitTabVisualData visualData) {
        throw error();
    }
}
