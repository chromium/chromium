// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.tabmodel.TabGroupTitleUtils.UNSET_TAB_GROUP_TITLE;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.JniPtr;

import org.chromium.base.supplier.LazyOneshotSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabDestroyStatus;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tabmodel.NextTabPolicy.NextTabPolicySupplier;
import org.chromium.chrome.browser.ui.browser_window.NativeBrowserWindowInterface;
import org.chromium.components.split_tabs.SplitTabId;
import org.chromium.components.split_tabs.SplitTabVisualData;
import org.chromium.components.split_tabs.SplitUpdateType;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.components.tabs.TabStripCollection;

import java.util.Collections;
import java.util.Iterator;
import java.util.List;
import java.util.Set;

/** Singleton class intended to stub out Tab model before it has been created. */
@VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
@NullMarked
public class EmptyTabModel implements IncognitoTabModelInternal {
    private boolean mIsIncognito;

    /**
     * Used to mock TabModel. Application code should use getInstance() to construct an
     * EmptyTabModel.
     */
    @VisibleForTesting
    public EmptyTabModel() {}

    private EmptyTabModel(boolean isIncognito) {
        mIsIncognito = isIncognito;
    }

    // "Initialization on demand holder idiom"
    private static class LazyHolder {
        private static final EmptyTabModel INSTANCE = new EmptyTabModel(false);
        private static final EmptyTabModel INCOGNITO_INSTANCE = new EmptyTabModel(true);
    }

    /**
     * Get the singleton instance of EmptyTabModel.
     *
     * @return the instance of EmptyTabModel
     */
    public static EmptyTabModel getInstance(boolean isIncognito) {
        return isIncognito ? LazyHolder.INCOGNITO_INSTANCE : LazyHolder.INSTANCE;
    }

    @Override
    public @TabModelType int getTabModelType() {
        return TabModelType.EMPTY;
    }

    @Override
    public @Nullable Profile getProfile() {
        return null;
    }

    @Override
    public void associateWithBrowserWindow(
            JniPtr<NativeBrowserWindowInterface> nativeAndroidBrowserWindow) {}

    @Override
    public void dissociateWithBrowserWindow() {}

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
    public TabRemover getTabRemover() {
        return new EmptyTabRemover();
    }

    @Override
    public boolean closeTabs(TabClosureParams tabClosureParams) {
        return false;
    }

    @Override
    public @Nullable Tab getNextTabIfClosed(int id, boolean uponExit) {
        return null;
    }

    @Override
    public int getCount() {
        // We must return 0 to be consistent with getTab(i)
        return 0;
    }

    @Override
    public @Nullable Tab getTabAt(int position) {
        return null;
    }

    @Override
    public @Nullable Tab getTabById(int tabId) {
        return null;
    }

    @Override
    public int indexOf(@Nullable Tab tab) {
        return INVALID_TAB_INDEX;
    }

    @Override
    public Iterator<Tab> iterator() {
        return new Iterator<>() {
            @Override
            public boolean hasNext() {
                return false;
            }

            @Override
            public @Nullable Tab next() {
                return null;
            }

            @Override
            public void remove() {
                throw new UnsupportedOperationException(
                        "Removal is not supported from this iterator");
            }
        };
    }

    @Override
    public int index() {
        return INVALID_TAB_INDEX;
    }

    @Override
    public NullableObservableSupplier<Tab> getCurrentTabSupplier() {
        assert false : "This should be unreachable in production, it may be mocked for testing.";
        return ObservableSuppliers.alwaysNull();
    }

    @Override
    public NonNullObservableSupplier<List<Tab>> getForegroundTabsSupplier() {
        assert false : "This should be unreachable in production, it may be mocked for testing.";
        return ObservableSuppliers.createNonNull(Collections.emptyList());
    }

    @Override
    public NextTabPolicySupplier getNextTabPolicySupplier() {
        return () -> NextTabPolicy.HIERARCHICAL;
    }

    @Override
    public void setIndex(int i, @TabSelectionType int type) {}

    @Override
    public boolean isActiveModel() {
        return false;
    }

    @Override
    public void moveTab(int id, int newIndex) {}

    @Override
    public void pinTab(int tabId, boolean showUngroupDialog) {}

    @Override
    public void unpinTab(int tabId) {}

    @Override
    public @TabDestroyStatus int destroy() {
        return TabDestroyStatus.FAST_SHUTDOWN;
    }

    @Override
    public boolean isClosurePending(int tabId) {
        return false;
    }

    @Override
    public TabList getComprehensiveModel() {
        return this;
    }

    @Override
    public void commitAllTabClosures() {}

    @Override
    public void commitTabClosure(int tabId) {}

    @Override
    public void cancelTabClosure(int tabId) {}

    @Override
    public boolean supportsPendingClosures() {
        return false;
    }

    @Override
    public NonNullObservableSupplier<Integer> getTabCountSupplier() {
        assert false : "This should be unreachable in production, it may be mocked for testing.";
        return assumeNonNull(null);
    }

    @Override
    public TabCreator getTabCreator() {
        assert false : "This should be unreachable in production, it may be mocked for testing.";
        return assumeNonNull(null);
    }

    @Override
    public void addTab(
            Tab tab, int index, @TabLaunchType int type, @TabCreationState int creationState) {
        assert false;
    }

    @Override
    public void addObserver(TabModelObserver observer) {}

    @Override
    public void removeObserver(TabModelObserver observer) {}

    @Override
    public void removeTab(Tab tab) {}

    @Override
    public void openMostRecentlyClosedEntry() {}

    @Override
    public @RecentlyClosedEntryType int getMostRecentlyClosedEntryType() {
        return RecentlyClosedEntryType.NONE;
    }

    @Override
    public long getMostRecentClosureTime() {
        return TabModel.INVALID_TIMESTAMP;
    }

    @Override
    public void addIncognitoObserver(IncognitoTabModelObserver observer) {}

    @Override
    public void removeIncognitoObserver(IncognitoTabModelObserver observer) {}

    @Override
    public void setActive(boolean active) {}

    @Override
    public void notifyWillActiveStateChange(boolean active) {}

    @Override
    public void notifyDidActiveStateChange(boolean active) {}

    @Override
    public void notifyWillRemoveTabGroup(TabGroupId tabGroupId) {}

    @Override
    public void broadcastSessionRestoreComplete() {}

    @Override
    public void setTabsMultiSelected(Set<Integer> tabIds, boolean isSelected) {}

    @Override
    public void clearMultiSelection(boolean notifyObservers) {}

    @Override
    public boolean isTabMultiSelected(int tabId) {
        return false;
    }

    @Override
    public int getMultiSelectedTabsCount() {
        return 0;
    }

    @Override
    public List<Integer> getOrderedMultiSelectedTabIds() {
        return Collections.emptyList();
    }

    @Override
    public List<Tab> getOrderedMultiSelectedTabs() {
        return Collections.emptyList();
    }

    @Override
    public int findFirstNonPinnedTabIndex() {
        return 0;
    }

    @Override
    public int getPinnedTabsCount() {
        return 0;
    }

    @Override
    public @Nullable Integer getNativeSessionId() {
        return null;
    }

    @Override
    public void setMuteSetting(List<Tab> tabs, boolean mute) {}

    @Override
    public boolean isMuted(Tab tab) {
        return false;
    }

    @Override
    public @Nullable JniPtr<TabStripCollection> getTabStripCollection() {
        return null;
    }

    @Override
    public @Nullable Tab duplicateTab(Tab tab) {
        return null;
    }

    @Override
    public void addTabGroupObserver(TabGroupObserver observer) {}

    @Override
    public void removeTabGroupObserver(TabGroupObserver observer) {}

    @Override
    public List<Tab> getRepresentativeTabList() {
        return Collections.emptyList();
    }

    @Override
    public int getIndividualTabAndGroupCount() {
        return 0;
    }

    @Override
    public @Nullable Tab getRepresentativeTabAt(int index) {
        return null;
    }

    @Override
    public int representativeIndexOf(@Nullable Tab tab) {
        return TabModel.INVALID_TAB_INDEX;
    }

    @Override
    public int getTabGroupCount() {
        return 0;
    }

    @Override
    public int getTabCountForGroup(@Nullable TabGroupId tabGroupId) {
        return 0;
    }

    @Override
    public boolean containsTabGroup(@Nullable TabGroupId tabGroupId) {
        return false;
    }

    @Override
    public List<Tab> getRelatedTabList(int tabId) {
        return Collections.emptyList();
    }

    @Override
    public List<Tab> getTabsInGroup(@Nullable TabGroupId tabGroupId) {
        return Collections.emptyList();
    }

    @Override
    public boolean isTabInTabGroup(Tab tab) {
        return false;
    }

    @Override
    public int getIndexOfTabInGroup(Tab tab) {
        return TabModel.INVALID_TAB_INDEX;
    }

    @Override
    public int getGroupLastShownTabId(@Nullable TabGroupId tabGroupId) {
        return Tab.INVALID_TAB_ID;
    }

    @Override
    public void moveGroupToIndex(TabGroupId tabGroupId, int newIndex) {}

    @Override
    public void createSingleTabGroup(Tab tab) {}

    @Override
    public void createTabGroupForTabGroupSync(List<Tab> tabs, TabGroupId tabGroupId) {}

    @Override
    public void mergeListOfTabsToGroup(
            List<Tab> tabs, Tab destinationTab, @Nullable Integer indexInGroup, int notify) {}

    @Override
    public void mergeListOfTabsToExistingGroup(
            List<Tab> tabs,
            TabGroupId destinationGroupId,
            @Nullable Integer indexInGroup,
            @TabGroupMergeNotificationType int notify) {}

    @Override
    public TabUngrouper getTabUngrouper() {
        return new EmptyTabUngrouper();
    }

    @Override
    public void performUndoGroupOperation(UndoGroupMetadata undoGroupMetadata) {}

    @Override
    public void undoGroupOperationExpired(UndoGroupMetadata undoGroupMetadata) {}

    @Override
    public Set<TabGroupId> getAllTabGroupIds() {
        return Collections.emptySet();
    }

    @Override
    public boolean isTabStateInitialized() {
        return false;
    }

    @Override
    public boolean isTabGroupHiding(@Nullable TabGroupId tabGroupId) {
        return false;
    }

    @Override
    public LazyOneshotSupplier<Set<TabGroupId>> getLazyAllTabGroupIds(
            List<Tab> tabsToExclude, boolean includePendingClosures) {
        return LazyOneshotSupplier.fromValue(Collections.emptySet());
    }

    @Override
    public String getTabGroupTitle(TabGroupId tabGroupId) {
        return UNSET_TAB_GROUP_TITLE;
    }

    @Override
    public void setTabGroupTitle(TabGroupId tabGroupId, @Nullable String title) {}

    @Override
    public void deleteTabGroupTitle(TabGroupId tabGroupId) {}

    @Override
    public int getTabGroupColor(TabGroupId tabGroupId) {
        return TabGroupColorId.GREY;
    }

    @Override
    public int getTabGroupColorWithFallback(TabGroupId tabGroupId) {
        return TabGroupColorId.GREY;
    }

    @Override
    public void setTabGroupColor(TabGroupId tabGroupId, int color) {}

    @Override
    public boolean getTabGroupCollapsed(TabGroupId tabGroupId) {
        return false;
    }

    @Override
    public void setTabGroupCollapsed(TabGroupId tabGroupId, boolean isCollapsed, boolean animate) {}

    @Override
    public void moveTabOutOfGroupInDirection(int sourceTabId, boolean trailing) {}

    @Override
    public @Nullable SplitTabId createSplit(List<Tab> tabs, SplitTabVisualData visualData) {
        return null;
    }

    @Override
    public void unsplit(SplitTabId splitTabId) {}

    @Override
    public void updateTabInSplit(Tab tabInSplit, Tab tabToMove, @SplitUpdateType int updateType) {}

    @Override
    public void reverseSplit(SplitTabId splitTabId) {}

    @Override
    public void setSplitTabVisualData(SplitTabId splitTabId, SplitTabVisualData visualData) {}

    @Override
    public @Nullable SplitTabData getSplitTabData(SplitTabId splitTabId) {
        return null;
    }

    @Override
    public Set<SplitTabId> listSplits() {
        return Collections.emptySet();
    }
}
