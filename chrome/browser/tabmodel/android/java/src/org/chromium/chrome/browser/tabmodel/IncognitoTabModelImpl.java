// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import org.jni_zero.JniPtr;

import org.chromium.base.Callback;
import org.chromium.base.ObserverList;
import org.chromium.base.ThreadUtils;
import org.chromium.base.supplier.LazyOneshotSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabDestroyStatus;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tabmodel.NextTabPolicy.NextTabPolicySupplier;
import org.chromium.chrome.browser.tabmodel.undo.UndoClosureSnapshot;
import org.chromium.chrome.browser.ui.browser_window.NativeBrowserWindowInterface;
import org.chromium.components.split_tabs.SplitTabId;
import org.chromium.components.split_tabs.SplitTabVisualData;
import org.chromium.components.split_tabs.SplitUpdateType;
import org.chromium.components.tab_group_sync.TabGroupUiActionHandler;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.components.tabs.TabStripCollection;

import java.util.Arrays;
import java.util.Collections;
import java.util.Iterator;
import java.util.List;
import java.util.Set;

/**
 * A TabModel implementation that handles off the record tabs.
 *
 * <p>This is not thread safe and must only be operated on the UI thread.
 *
 * <p>The lifetime of this object is not tied to that of the native TabModel. This ensures the
 * native TabModel is present when at least one incognito Tab has been created and added. When no
 * Tabs remain, the native model will be destroyed and only rebuilt when a new incognito Tab is
 * created.
 */
@NullMarked
class IncognitoTabModelImpl implements IncognitoTabModelInternal {
    /** Creates TabModels for use in IncognitoModel. */
    public interface IncognitoTabModelDelegate {
        /** Creates a fully working TabModel to delegate calls to. */
        TabModelInternal createTabModel();

        /** Returns the tab creator for incognito tabs. */
        TabCreator getIncognitoTabCreator();

        /** Returns the original profile that owns the incognito tab model. */
        Profile getOriginalProfile();
    }

    private final IncognitoTabModelDelegate mDelegate;
    private final ObserverList<TabModelObserver> mObservers = new ObserverList<>();
    private final ObserverList<IncognitoTabModelObserver> mIncognitoObservers =
            new ObserverList<>();
    private final ObserverList<TabGroupObserver> mTabGroupObservers = new ObserverList<>();
    private final Callback<@Nullable Tab> mDelegateModelCurrentTabSupplierObserver;
    private final SettableNullableObservableSupplier<Tab> mCurrentTabSupplier =
            ObservableSuppliers.createNullable();
    private final Callback<List<Tab>> mDelegateModelForegroundTabsSupplierObserver;
    private final SettableNonNullObservableSupplier<List<Tab>> mForegroundTabsSupplier =
            ObservableSuppliers.createNonNull(Collections.emptyList());
    private final Callback<Integer> mDelegateModelTabCountSupplierObserver;
    private final SettableNonNullObservableSupplier<Integer> mTabCountSupplier =
            ObservableSuppliers.createNonNull(0);
    private final TabRemover mTabRemoverProxy =
            new TabRemover() {
                @Override
                public void closeTabs(
                        TabClosureParams tabClosureParams,
                        boolean allowDialog,
                        @Nullable TabModelActionListener listener) {
                    mDelegateModel
                            .getTabRemover()
                            .closeTabs(tabClosureParams, allowDialog, listener);
                }

                @Override
                public void prepareCloseTabs(
                        TabClosureParams tabClosureParams,
                        boolean allowDialog,
                        @Nullable TabModelActionListener listener,
                        Callback<TabClosureParams> onPreparedCallback) {
                    mDelegateModel
                            .getTabRemover()
                            .prepareCloseTabs(
                                    tabClosureParams, allowDialog, listener, onPreparedCallback);
                }

                @Override
                public void forceCloseTabs(TabClosureParams tabClosureParams) {
                    mDelegateModel.getTabRemover().forceCloseTabs(tabClosureParams);
                }

                @Override
                public void removeTab(
                        Tab tab, boolean allowDialog, @Nullable TabModelActionListener listener) {
                    mDelegateModel.getTabRemover().removeTab(tab, allowDialog, listener);
                }
            };

    private @Nullable JniPtr<NativeBrowserWindowInterface> mNativeAndroidBrowserWindow;
    private TabModelInternal mDelegateModel;
    private int mCountOfAddingOrClosingTabs;
    private boolean mActive;

    /** Constructor for IncognitoTabModel. */
    // https://github.com/uber/NullAway/issues/1128
    @SuppressWarnings("NullAway")
    IncognitoTabModelImpl(IncognitoTabModelDelegate tabModelCreator) {
        mDelegate = tabModelCreator;
        mDelegateModel = EmptyTabModel.getInstance(true);
        mDelegateModelCurrentTabSupplierObserver = mCurrentTabSupplier::set;
        mDelegateModelForegroundTabsSupplierObserver =
                tabs -> {
                    if (!mForegroundTabsSupplier.get().equals(tabs)) {
                        mForegroundTabsSupplier.set(tabs);
                    }
                };
        mDelegateModelTabCountSupplierObserver = mTabCountSupplier::set;
    }

    /** Ensures that the real TabModel has been created. */
    protected void ensureTabModelImpl() {
        ThreadUtils.assertOnUiThread();
        if (!(mDelegateModel instanceof EmptyTabModel)) return;

        mDelegateModel = mDelegate.createTabModel();
        if (mNativeAndroidBrowserWindow != null) {
            mDelegateModel.associateWithBrowserWindow(mNativeAndroidBrowserWindow);
        }
        mDelegateModel.setActive(mActive);
        mDelegateModel
                .getCurrentTabSupplier()
                .addSyncObserverAndPostIfNonNull(mDelegateModelCurrentTabSupplierObserver);
        mDelegateModel
                .getForegroundTabsSupplier()
                .addSyncObserverAndPostIfNonNull(mDelegateModelForegroundTabsSupplierObserver);
        mDelegateModel
                .getTabCountSupplier()
                .addSyncObserverAndPostIfNonNull(mDelegateModelTabCountSupplierObserver);
        for (TabModelObserver observer : mObservers) {
            mDelegateModel.addObserver(observer);
        }
        for (TabGroupObserver observer : mTabGroupObservers) {
            mDelegateModel.addTabGroupObserver(observer);
        }
        for (IncognitoTabModelObserver observer : mIncognitoObservers) {
            observer.onIncognitoModelCreated();
        }
    }

    /**
     * Resets the delegate TabModel to be a stub EmptyTabModel and notifies
     * {@link IncognitoTabModelObserver}s.
     */
    protected void destroyIncognitoIfNecessary() {
        ThreadUtils.assertOnUiThread();
        if (!isEmpty()
                || mDelegateModel instanceof EmptyTabModel
                || mCountOfAddingOrClosingTabs != 0) {
            return;
        }

        for (IncognitoTabModelObserver observer : mIncognitoObservers) {
            observer.didBecomeEmpty();
        }

        mDelegateModel
                .getCurrentTabSupplier()
                .removeObserver(mDelegateModelCurrentTabSupplierObserver);
        mDelegateModel
                .getForegroundTabsSupplier()
                .removeObserver(mDelegateModelForegroundTabsSupplierObserver);
        mDelegateModel.getTabCountSupplier().removeObserver(mDelegateModelTabCountSupplierObserver);
        mDelegateModel.destroy();
        mCurrentTabSupplier.set(null);
        mForegroundTabsSupplier.set(Collections.emptyList());
        mTabCountSupplier.set(0);

        mDelegateModel = EmptyTabModel.getInstance(true);
    }

    private boolean isEmpty() {
        return getComprehensiveModel().getCount() == 0;
    }

    // Triggers IncognitoTabModelObserver.wasFirstTabCreated function. This function should only be
    // called just after the first tab is created.
    private void notifyIncognitoObserverFirstTabCreated(boolean shouldTrigger) {
        if (!shouldTrigger) return;
        assert getCount() == 1;

        for (IncognitoTabModelObserver observer : mIncognitoObservers) {
            observer.wasFirstTabCreated();
        }
    }

    @Override
    public @TabModelType int getTabModelType() {
        // This may alternate between EMPTY and STANDARD depending on the delegate model.
        return mDelegateModel.getTabModelType();
    }

    @Override
    public @Nullable Profile getProfile() {
        return mDelegateModel.getProfile();
    }

    @Override
    public Profile getOriginalProfile() {
        return mDelegate.getOriginalProfile();
    }

    @Override
    public void associateWithBrowserWindow(
            JniPtr<NativeBrowserWindowInterface> nativeAndroidBrowserWindow) {
        assert mNativeAndroidBrowserWindow == null;
        mNativeAndroidBrowserWindow = nativeAndroidBrowserWindow;
        mDelegateModel.associateWithBrowserWindow(nativeAndroidBrowserWindow);
    }

    @Override
    public void dissociateWithBrowserWindow() {
        assert mNativeAndroidBrowserWindow != null;
        mDelegateModel.dissociateWithBrowserWindow();
        mNativeAndroidBrowserWindow = null;
    }

    @Override
    public boolean isIncognito() {
        return true;
    }

    @Override
    public boolean isOffTheRecord() {
        return mDelegateModel.isOffTheRecord();
    }

    @Override
    public boolean isIncognitoBranded() {
        return mDelegateModel.isIncognitoBranded();
    }

    @Override
    public TabRemover getTabRemover() {
        return mTabRemoverProxy;
    }

    @Override
    public boolean closeTabs(TabClosureParams tabClosureParams) {
        mCountOfAddingOrClosingTabs++;
        boolean retVal = mDelegateModel.closeTabs(tabClosureParams);
        mCountOfAddingOrClosingTabs--;
        destroyIncognitoIfNecessary();
        return retVal;
    }

    @Override
    public @Nullable Tab getNextTabIfClosed(int id, boolean uponExit) {
        return mDelegateModel.getNextTabIfClosed(id, uponExit);
    }

    @Override
    public int getCount() {
        return mDelegateModel.getCount();
    }

    @Override
    public @Nullable Tab getTabAt(int index) {
        return mDelegateModel.getTabAt(index);
    }

    @Override
    public @Nullable Tab getTabById(int tabId) {
        return mDelegateModel.getTabById(tabId);
    }

    @Override
    public int indexOf(@Nullable Tab tab) {
        return mDelegateModel.indexOf(tab);
    }

    @Override
    public Iterator<Tab> iterator() {
        // The underlying model already returns a read-only iterator.
        return mDelegateModel.iterator();
    }

    @Override
    public int index() {
        return mDelegateModel.index();
    }

    @Override
    public NullableObservableSupplier<Tab> getCurrentTabSupplier() {
        return mCurrentTabSupplier;
    }

    @Override
    public NonNullObservableSupplier<List<Tab>> getForegroundTabsSupplier() {
        return mForegroundTabsSupplier;
    }

    @Override
    public NextTabPolicySupplier getNextTabPolicySupplier() {
        return mDelegateModel.getNextTabPolicySupplier();
    }

    @Override
    public void setIndex(int i, @TabSelectionType int type) {
        mDelegateModel.setIndex(i, type);
    }

    @Override
    public boolean isActiveModel() {
        return mActive;
    }

    @Override
    public void moveTab(int id, int newIndex) {
        mDelegateModel.moveTab(id, newIndex);
    }

    @Override
    public void pinTab(int tabId, boolean showUngroupDialog) {
        mDelegateModel.pinTab(tabId, showUngroupDialog);
    }

    @Override
    public void unpinTab(int tabId) {
        mDelegateModel.unpinTab(tabId);
    }

    @Override
    public @TabDestroyStatus int destroy() {
        return mDelegateModel.destroy();
    }

    @Override
    public boolean isClosurePending(int tabId) {
        return mDelegateModel.isClosurePending(tabId);
    }

    @Override
    public boolean supportsPendingClosures() {
        return mDelegateModel.supportsPendingClosures();
    }

    @Override
    public TabList getComprehensiveModel() {
        return mDelegateModel.getComprehensiveModel();
    }

    @Override
    public void commitAllTabClosures() {
        // Return early if no tabs are open. In particular, we don't want to destroy the incognito
        // tab model, in case we are about to add a tab to it.
        if (isEmpty()) return;
        mDelegateModel.commitAllTabClosures();
        destroyIncognitoIfNecessary();
    }

    @Override
    public void commitTabClosure(int tabId) {
        mDelegateModel.commitTabClosure(tabId);
        destroyIncognitoIfNecessary();
    }

    @Override
    public void cancelTabClosure(int tabId) {
        mDelegateModel.cancelTabClosure(tabId);
    }

    @Override
    public int[] restoreClosedTabsForUndo(
            UndoClosureSnapshot snapshot,
            boolean reselect,
            @Nullable TabGroupUiActionHandler tabGroupUiActionHandler) {
        int[] result = new int[snapshot.tabs.size()];
        Arrays.fill(result, Tab.INVALID_TAB_ID);
        return result;
    }

    @Override
    public NonNullObservableSupplier<Integer> getTabCountSupplier() {
        return mTabCountSupplier;
    }

    @Override
    public TabCreator getTabCreator() {
        return mDelegate.getIncognitoTabCreator();
    }

    @Override
    public void addTab(
            Tab tab, int index, @TabLaunchType int type, @TabCreationState int creationState) {
        mCountOfAddingOrClosingTabs++;
        ensureTabModelImpl();
        boolean shouldTriggerFirstTabCreated = getCount() == 0;
        mDelegateModel.addTab(tab, index, type, creationState);
        notifyIncognitoObserverFirstTabCreated(shouldTriggerFirstTabCreated);
        mCountOfAddingOrClosingTabs--;
    }

    @Override
    public void addObserver(TabModelObserver observer) {
        mObservers.addObserver(observer);
        mDelegateModel.addObserver(observer);
    }

    @Override
    public void removeObserver(TabModelObserver observer) {
        mObservers.removeObserver(observer);
        mDelegateModel.removeObserver(observer);
    }

    @Override
    public void addIncognitoObserver(IncognitoTabModelObserver observer) {
        mIncognitoObservers.addObserver(observer);
    }

    @Override
    public void removeIncognitoObserver(IncognitoTabModelObserver observer) {
        mIncognitoObservers.removeObserver(observer);
    }

    @Override
    public void removeTab(Tab tab) {
        mCountOfAddingOrClosingTabs++;
        mDelegateModel.removeTab(tab);
        mCountOfAddingOrClosingTabs--;
        // Call destroyIncognitoIfNecessary() in case the last incognito tab in this model is
        // reparented to a different activity. See crbug.com/40469243.
        destroyIncognitoIfNecessary();
    }

    @Override
    public void detachTabForReparenting(Tab tab) {
        ThreadUtils.assertOnUiThread();
        mDelegateModel.detachTabForReparenting(tab);
    }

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
    public void setActive(boolean active) {
        mActive = active;
        if (active) ensureTabModelImpl();
        mDelegateModel.setActive(active);
        if (!active) destroyIncognitoIfNecessary();
    }

    @Override
    public void notifyWillActiveStateChange(boolean active) {
        mDelegateModel.notifyWillActiveStateChange(active);
    }

    @Override
    public void notifyDidActiveStateChange(boolean active) {
        mDelegateModel.notifyDidActiveStateChange(active);
    }

    @Override
    public void notifyWillRemoveTabGroup(TabGroupId tabGroupId) {
        mDelegateModel.notifyWillRemoveTabGroup(tabGroupId);
    }

    @Override
    public void broadcastSessionRestoreComplete() {}

    @Override
    public void setTabsMultiSelected(Set<Integer> tabIds, boolean isSelected) {
        mDelegateModel.setTabsMultiSelected(tabIds, isSelected);
    }

    @Override
    public void clearMultiSelection(boolean notifyObservers) {
        mDelegateModel.clearMultiSelection(notifyObservers);
    }

    @Override
    public boolean isTabMultiSelected(int tabId) {
        return mDelegateModel.isTabMultiSelected(tabId);
    }

    @Override
    public int getMultiSelectedTabsCount() {
        return mDelegateModel.getMultiSelectedTabsCount();
    }

    @Override
    public List<Integer> getOrderedMultiSelectedTabIds() {
        return mDelegateModel.getOrderedMultiSelectedTabIds();
    }

    @Override
    public List<Tab> getOrderedMultiSelectedTabs() {
        return mDelegateModel.getOrderedMultiSelectedTabs();
    }

    @Override
    public int findFirstNonPinnedTabIndex() {
        return mDelegateModel.findFirstNonPinnedTabIndex();
    }

    @Override
    public int getPinnedTabsCount() {
        return mDelegateModel.getPinnedTabsCount();
    }

    @Override
    public @Nullable Integer getNativeSessionId() {
        return mDelegateModel.getNativeSessionId();
    }

    @Override
    public void setMuteSetting(List<Tab> tabs, boolean mute) {
        mDelegateModel.setMuteSetting(tabs, mute);
    }

    @Override
    public boolean isMuted(Tab tab) {
        return mDelegateModel.isMuted(tab);
    }

    @Override
    public @Nullable JniPtr<TabStripCollection> getTabStripCollection() {
        return mDelegateModel.getTabStripCollection();
    }

    @Override
    public @Nullable Tab duplicateTab(Tab tab) {
        return mDelegateModel.duplicateTab(tab);
    }

    @Override
    public void addTabGroupObserver(TabGroupObserver observer) {
        mTabGroupObservers.addObserver(observer);
        mDelegateModel.addTabGroupObserver(observer);
    }

    @Override
    public void removeTabGroupObserver(TabGroupObserver observer) {
        mTabGroupObservers.removeObserver(observer);
        mDelegateModel.removeTabGroupObserver(observer);
    }

    @Override
    public List<Tab> getRepresentativeTabList() {
        return mDelegateModel.getRepresentativeTabList();
    }

    @Override
    public int getIndividualTabAndGroupCount() {
        return mDelegateModel.getIndividualTabAndGroupCount();
    }

    @Override
    public @Nullable Tab getRepresentativeTabAt(int index) {
        return mDelegateModel.getRepresentativeTabAt(index);
    }

    @Override
    public int representativeIndexOf(@Nullable Tab tab) {
        return mDelegateModel.representativeIndexOf(tab);
    }

    @Override
    public int getTabGroupCount() {
        return mDelegateModel.getTabGroupCount();
    }

    @Override
    public int getTabCountForGroup(@Nullable TabGroupId tabGroupId) {
        return mDelegateModel.getTabCountForGroup(tabGroupId);
    }

    @Override
    public boolean containsTabGroup(@Nullable TabGroupId tabGroupId) {
        return mDelegateModel.containsTabGroup(tabGroupId);
    }

    @Override
    public List<Tab> getRelatedTabList(int tabId) {
        return mDelegateModel.getRelatedTabList(tabId);
    }

    @Override
    public List<Tab> getTabsInGroup(@Nullable TabGroupId tabGroupId) {
        return mDelegateModel.getTabsInGroup(tabGroupId);
    }

    @Override
    public boolean isTabInTabGroup(Tab tab) {
        return mDelegateModel.isTabInTabGroup(tab);
    }

    @Override
    public int getIndexOfTabInGroup(Tab tab) {
        return mDelegateModel.getIndexOfTabInGroup(tab);
    }

    @Override
    public int getGroupLastShownTabId(@Nullable TabGroupId tabGroupId) {
        return mDelegateModel.getGroupLastShownTabId(tabGroupId);
    }

    @Override
    public void moveGroupToIndex(TabGroupId tabGroupId, int newIndex) {
        mDelegateModel.moveGroupToIndex(tabGroupId, newIndex);
    }

    @Override
    public void createSingleTabGroup(Tab tab) {
        mDelegateModel.createSingleTabGroup(tab);
    }

    @Override
    public void createTabGroupForTabGroupSync(List<Tab> tabs, TabGroupId tabGroupId) {
        mDelegateModel.createTabGroupForTabGroupSync(tabs, tabGroupId);
    }

    @Override
    public void mergeListOfTabsToGroup(
            List<Tab> tabs, Tab destinationTab, @Nullable Integer indexInGroup, int notify) {
        mDelegateModel.mergeListOfTabsToGroup(tabs, destinationTab, indexInGroup, notify);
    }

    @Override
    public void mergeListOfTabsToExistingGroup(
            List<Tab> tabs,
            TabGroupId destinationGroupId,
            @Nullable Integer indexInGroup,
            @TabGroupMergeNotificationType int notify) {
        mDelegateModel.mergeListOfTabsToExistingGroup(
                tabs, destinationGroupId, indexInGroup, notify);
    }

    @Override
    public TabUngrouper getTabUngrouper() {
        return new TabUngrouper() {
            @Override
            public void ungroupTabs(
                    List<Tab> tabs,
                    boolean trailing,
                    boolean allowDialog,
                    @Nullable TabModelActionListener listener) {
                mDelegateModel.getTabUngrouper().ungroupTabs(tabs, trailing, allowDialog, listener);
            }

            @Override
            public void ungroupTabGroup(
                    TabGroupId tabGroupId,
                    boolean trailing,
                    boolean allowDialog,
                    @Nullable TabModelActionListener listener) {
                mDelegateModel
                        .getTabUngrouper()
                        .ungroupTabGroup(tabGroupId, trailing, allowDialog, listener);
            }
        };
    }

    @Override
    public void performUndoGroupOperation(UndoGroupMetadata undoGroupMetadata) {
        mDelegateModel.performUndoGroupOperation(undoGroupMetadata);
    }

    @Override
    public void undoGroupOperationExpired(UndoGroupMetadata undoGroupMetadata) {
        mDelegateModel.undoGroupOperationExpired(undoGroupMetadata);
    }

    @Override
    public Set<TabGroupId> getAllTabGroupIds() {
        return mDelegateModel.getAllTabGroupIds();
    }

    @Override
    public boolean isTabStateInitialized() {
        return mDelegateModel.isTabStateInitialized();
    }

    @Override
    public boolean isTabGroupHiding(@Nullable TabGroupId tabGroupId) {
        return mDelegateModel.isTabGroupHiding(tabGroupId);
    }

    @Override
    public LazyOneshotSupplier<Set<TabGroupId>> getLazyAllTabGroupIds(
            List<Tab> tabsToExclude, boolean includePendingClosures) {
        return mDelegateModel.getLazyAllTabGroupIds(tabsToExclude, includePendingClosures);
    }

    @Override
    public String getTabGroupTitle(TabGroupId tabGroupId) {
        return mDelegateModel.getTabGroupTitle(tabGroupId);
    }

    @Override
    public void setTabGroupTitle(TabGroupId tabGroupId, String title) {
        mDelegateModel.setTabGroupTitle(tabGroupId, title);
    }

    @Override
    public void deleteTabGroupTitle(TabGroupId tabGroupId) {
        mDelegateModel.deleteTabGroupTitle(tabGroupId);
    }

    @Override
    public int getTabGroupColor(TabGroupId tabGroupId) {
        return mDelegateModel.getTabGroupColor(tabGroupId);
    }

    @Override
    public int getTabGroupColorWithFallback(TabGroupId tabGroupId) {
        return mDelegateModel.getTabGroupColorWithFallback(tabGroupId);
    }

    @Override
    public void setTabGroupColor(TabGroupId tabGroupId, int color) {
        mDelegateModel.setTabGroupColor(tabGroupId, color);
    }

    @Override
    public boolean getTabGroupCollapsed(TabGroupId tabGroupId) {
        return mDelegateModel.getTabGroupCollapsed(tabGroupId);
    }

    @Override
    public void setTabGroupCollapsed(TabGroupId tabGroupId, boolean isCollapsed, boolean animate) {
        mDelegateModel.setTabGroupCollapsed(tabGroupId, isCollapsed, animate);
    }

    @Override
    public void moveTabOutOfGroupInDirection(int sourceTabId, boolean trailing) {
        mDelegateModel.moveTabOutOfGroupInDirection(sourceTabId, trailing);
    }

    @Override
    public @Nullable SplitTabId createSplit(List<Tab> tabs, SplitTabVisualData visualData) {
        return mDelegateModel.createSplit(tabs, visualData);
    }

    @Override
    public void unsplit(SplitTabId splitTabId) {
        mDelegateModel.unsplit(splitTabId);
    }

    @Override
    public void updateTabInSplit(Tab tabInSplit, Tab tabToMove, @SplitUpdateType int updateType) {
        mDelegateModel.updateTabInSplit(tabInSplit, tabToMove, updateType);
    }

    @Override
    public void reverseSplit(SplitTabId splitTabId) {
        mDelegateModel.reverseSplit(splitTabId);
    }

    @Override
    public void setSplitTabVisualData(SplitTabId splitTabId, SplitTabVisualData visualData) {
        mDelegateModel.setSplitTabVisualData(splitTabId, visualData);
    }

    @Override
    public @Nullable SplitTabData getSplitTabData(SplitTabId splitTabId) {
        return mDelegateModel.getSplitTabData(splitTabId);
    }

    @Override
    public Set<SplitTabId> listSplits() {
        return mDelegateModel.listSplits();
    }
}
