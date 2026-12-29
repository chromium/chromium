// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import static org.chromium.base.ThreadUtils.assertOnUiThread;
import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.tabmodel.TabGroupMergeNotificationType.DONT_NOTIFY;
import static org.chromium.chrome.browser.tabmodel.TabGroupMergeNotificationType.NOTIFY_ALWAYS;
import static org.chromium.chrome.browser.tabmodel.TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP;
import static org.chromium.chrome.browser.tabmodel.TabGroupTitleUtils.UNSET_TAB_GROUP_TITLE;
import static org.chromium.chrome.browser.tabmodel.TabGroupUtils.areAnyTabsPartOfSharedGroup;

import android.app.Activity;
import android.text.TextUtils;
import android.util.ArrayMap;
import android.util.ArraySet;
import android.util.SparseArray;
import android.util.SparseIntArray;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniRawPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.JniUniquePtr;
import org.jni_zero.NativeMethods;

import org.chromium.base.MathUtils;
import org.chromium.base.ObserverList;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.UserDataHost;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.base.process_launcher.ScopedServiceBindingBatch;
import org.chromium.base.supplier.LazyOneshotSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.build.annotations.EnsuresNonNullIf;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeFeatures;
import org.chromium.chrome.browser.flags.CustomTabProfileType;
import org.chromium.chrome.browser.media.MediaCaptureDevicesDispatcherAndroid;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.recent_tabs.RecentlyClosedBridge;
import org.chromium.chrome.browser.recent_tabs.RecentlyClosedBulkEvent;
import org.chromium.chrome.browser.recent_tabs.RecentlyClosedEntry;
import org.chromium.chrome.browser.recent_tabs.RecentlyClosedGroup;
import org.chromium.chrome.browser.recent_tabs.RecentlyClosedTab;
import org.chromium.chrome.browser.tab.ScopedStorageBatch;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabDestroyStatus;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabLaunchTypeUtils;
import org.chromium.chrome.browser.tab.TabRestoreEntryId;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab.TabUtils;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeatures;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tabmodel.NextTabPolicy.NextTabPolicySupplier;
import org.chromium.chrome.browser.tabmodel.PendingTabClosureManager.PendingTabClosureDelegate;
import org.chromium.chrome.browser.tabmodel.TabGroupObserver.DidRemoveTabGroupReason;
import org.chromium.chrome.browser.tabmodel.undo.UndoBarCallbackHost;
import org.chromium.chrome.browser.tabmodel.undo.UndoClosureCallback;
import org.chromium.chrome.browser.tabmodel.undo.UndoClosureSnapshot;
import org.chromium.chrome.browser.ui.android.split_view.SplitViewEnabledFn;
import org.chromium.components.split_tabs.SplitTabId;
import org.chromium.components.split_tabs.SplitTabVisualData;
import org.chromium.components.split_tabs.SplitUpdateType;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_group_sync.TabGroupUiActionHandler;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.components.tabs.DetachReason;
import org.chromium.components.tabs.TabStripCollection;
import org.chromium.components.ukm.UkmRecorder;
import org.chromium.content_public.browser.WebContents;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.Iterator;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;
import java.util.Objects;
import java.util.Set;
import java.util.function.Supplier;

/**
 * This class implements {@link TabModelInternal}.
 *
 * <p>The class uses the tab collection tree-like structure available in components/tabs/ to
 * organize tabs. The tabs in C++ tab collections are only cached with weak ptr references to the
 * C++ TabAndroid objects for memory safety; however, a strong reference is kept in {@code
 * mTabIdToTabs} to ensure the Java Tab objects are not GC'd. As a result of the weak ptrs, most of
 * this class's public methods can only be used on the UI thread.
 *
 * <p>Ideally, more of the observers and logic should be moved to be in C++ or shared with desktop's
 * tab strip model.
 */
@NullMarked
@JNINamespace("tabs")
public class TabCollectionTabModelImpl extends TabModelJniBridge {
    @JniType("tabs::TabCollectionTabModelImpl")
    interface NativeTabCollectionTabModelImpl extends JniTypeToken {}

    /** The name of the UKM event used for tab state changes. */
    private static final String UKM_METRICS_TAB_STATE_CHANGED = "Tab.StateChange";

    /**
     * Holds data for an individual tab that was part of a group merge operation that may be undone.
     */
    private static class UndoGroupTabData {
        public final Tab tab;
        public final int originalIndex;
        public final boolean originalIsPinned;
        public final @Nullable TabGroupId originalTabGroupId;

        UndoGroupTabData(
                Tab tab,
                int originalIndex,
                boolean originalIsPinned,
                @Nullable TabGroupId originalTabGroupId) {
            this.tab = tab;
            this.originalIndex = originalIndex;
            this.originalIsPinned = originalIsPinned;
            this.originalTabGroupId = originalTabGroupId;
        }
    }

    /**
     * Holds the metadata and individual tab data for a group merge operation that may be undone.
     */
    private static class UndoGroupMetadataImpl implements UndoGroupMetadata {
        private final TabGroupId mDestinationGroupId;
        private final boolean mIsIncognito;

        public final List<UndoGroupTabData> mergedTabsData = new ArrayList<>();
        public final int adoptedTabGroupOriginalIndex;
        public final List<TabGroupId> removedTabGroupIds;
        public final boolean didCreateNewGroup;
        public final boolean adoptedTabGroupTitle;
        public final boolean wasDestinationTabGroupCollapsed;

        UndoGroupMetadataImpl(
                TabGroupId destinationGroupId,
                boolean isIncognito,
                @Nullable UndoGroupTabData destinationTabData,
                int adoptedTabGroupOriginalIndex,
                List<TabGroupId> removedTabGroupIds,
                boolean didCreateNewGroup,
                boolean adoptedTabGroupTitle,
                boolean wasDestinationTabGroupCollapsed) {
            mDestinationGroupId = destinationGroupId;
            mIsIncognito = isIncognito;
            if (destinationTabData != null) {
                this.mergedTabsData.add(destinationTabData);
            }
            this.adoptedTabGroupOriginalIndex = adoptedTabGroupOriginalIndex;
            this.removedTabGroupIds = removedTabGroupIds;
            this.didCreateNewGroup = didCreateNewGroup;
            this.adoptedTabGroupTitle = adoptedTabGroupTitle;
            this.wasDestinationTabGroupCollapsed = wasDestinationTabGroupCollapsed;
        }

        void addMergedTab(
                Tab tab,
                int originalIndex,
                boolean originalIsPinned,
                @Nullable TabGroupId originalTabGroupId) {
            this.mergedTabsData.add(
                    new UndoGroupTabData(tab, originalIndex, originalIsPinned, originalTabGroupId));
        }

        @Override
        public TabGroupId getTabGroupId() {
            return mDestinationGroupId;
        }

        @Override
        public boolean isIncognito() {
            return mIsIncognito;
        }
    }

    /**
     * Implementation of {@link PendingTabClosureDelegate} that has access to the internal state of
     * {@link TabCollectionTabModelImpl}.
     */
    private class PendingTabClosureDelegateImpl implements PendingTabClosureDelegate {
        @Override
        public void insertUndoneTabClosureAt(Tab tab, int insertIndex) {
            try (ScopedStorageBatch ignored = mBatchFactory.get()) {
                insertUndoneTabClosureAtInternal(tab, insertIndex);
            }
        }

        private void insertUndoneTabClosureAtInternal(Tab tab, int insertIndex) {
            assert !tab.isDestroyed() : "Attempting to undo tab that is destroyed.";
            maybeAssertTabHasWebContents(tab);

            // Alert observers that the tab closure will be undone. Intentionally notifies before
            // the tabs have been re-inserted into the model.
            ObserverList.RewindableIterator<TabModelObserver> observers =
                    mTabModelObservers.rewindableIterator();
            while (observers.hasNext()) {
                observers
                        .next()
                        .willUndoTabClosure(Collections.singletonList(tab), /* isAllTabs= */ false);
            }

            TabGroupId tabGroupId = tab.getTabGroupId();
            boolean restoredTabGroup = tabGroupId != null && !containsTabGroup(tabGroupId);
            if (tab.hasParentCollection()) {
                throw buildAlreadyInParentCollectionException(tab, "insertUndoneTabClosureAt");
            }
            int finalIndex =
                    TabCollectionTabModelImplJni.get()
                            .addTabRecursive(
                                    assertNonNull(mNativeTabCollectionTabModelImplPtr),
                                    tab,
                                    insertIndex,
                                    tabGroupId,
                                    restoredTabGroup,
                                    tab.getIsPinned());
            invalidateCache();

            decrementClosingTabsCount();

            if (restoredTabGroup) {
                assumeNonNull(tabGroupId);
                setLastShownTabForGroup(tabGroupId, tab);
            }

            tab.onAddedToTabModel(
                    mForegroundTabs.getActiveTabSupplier(),
                    TabCollectionTabModelImpl.this::isTabMultiSelected);
            mTabIdToTabs.put(tab.getId(), tab);
            mTabCountSupplier.set(assumeNonNull(mTabCountSupplier.get()) + 1);

            TabUtils.unmuteMedia(tab);

            boolean noTabIsActivated = mForegroundTabs.getActiveTab() == null;
            if (noTabIsActivated) {
                mForegroundTabs.updateNow(tab);
            }
            if (tabGroupId != null) {
                mHidingTabGroups.remove(tabGroupId);
            }

            // Alert observers the tab closure was undone before calling setIndex if necessary as
            // * Observers may rely on this signal to re-introduce the tab to their visibility if it
            //   is selected before this it may not exist for those observers.
            // * UndoRefocusHelper may update the index out-of-band.
            observers.rewind();
            while (observers.hasNext()) {
                TabModelObserver obs = observers.next();
                obs.tabClosureUndone(tab);
            }

            // If there is no selected tab, then trigger a proper selected tab update and
            // notify any observers.
            if (noTabIsActivated && isActiveModel()) {
                // Intentionally preserve mMultiSelectedTabs before setIndex() enforces the
                // invariant on the next line.
                mForegroundTabs.updateNow(
                        /* activeTab= */ null, /* allowClearingMultiSelection= */ false);
                setIndex(finalIndex, TabSelectionType.FROM_UNDO);
            } else if (noTabIsActivated && !isActiveModel()) {
                mForegroundTabs.updateNow(tab);
            }

            if (restoredTabGroup) {
                assumeNonNull(tabGroupId);
                restoreTabGroupVisualData(tabGroupId);
            }
        }

        @Override
        public void finalizeClosure(Tab tab, @TabClosingSource int closingSource) {
            finalizeTabClosure(
                    tab,
                    /* notifyTabClosureCommitted= */ true,
                    closingSource,
                    /* deferThumbnailDeletion= */ false);
        }

        @Override
        public void notifyOnFinishingMultipleTabClosure(List<Tab> tabs) {
            TabCollectionTabModelImpl.this.notifyOnFinishingMultipleTabClosure(
                    tabs,
                    /* saveToTabRestoreService= */ true,
                    TabClosingSource.UNKNOWN,
                    /* undoCallback= */ null,
                    /* isAllTabs= */ false,
                    /* isUndoable= */ false,
                    /* removeHidingGroups= */ true);
        }

        @Override
        public void notifyOnCancelingTabClosure(
                @Nullable UndoClosureCallback undoCallback, SparseIntArray oldToNewTabIds) {
            if (undoCallback != null) {
                undoCallback.onUndo(oldToNewTabIds);
            }
        }

        @Override
        public List<Tab> getAllTabs() {
            return TabCollectionTabModelImpl.this.getAllTabs();
        }
    }

    private final ForegroundTabs mForegroundTabs;
    private final ObserverList<TabModelObserver> mTabModelObservers = new ObserverList<>();
    private final ObserverList<TabGroupObserver> mTabGroupObservers = new ObserverList<>();
    private final SettableNonNullObservableSupplier<Integer> mTabCountSupplier =
            ObservableSuppliers.createNonNull(0);
    private final Set<Integer> mMultiSelectedTabs = new LinkedHashSet<>();
    private final Set<TabGroupId> mHidingTabGroups = new ArraySet<>();

    // Cache of all open (non-closing) tabs in the model keyed by tab ID for efficient lookup
    // rather than by index (stored in C++). Also ensures the Java Tab objects are not GC'd as the
    // C++ TabAndroid objects only hold weak references to their Java counterparts.
    private final SparseArray<Tab> mTabIdToTabs = new SparseArray<>();

    // Actively-maintained cache of all open (non-closing) tabs in the model in their correct order.
    // If null, the cache is dirty/invalid and must be re-populated from native on the next read.
    // All reads must go through getTabList() to ensure the cache is valid.
    // All modifications must call invalidateCache() to mark the cache as dirty.
    private @Nullable List<Tab> mTabsList;

    private final @TabModelType int mTabModelType;
    private final TabCreator mRegularTabCreator;
    private final TabCreator mIncognitoTabCreator;
    private final TabModelOrderController mOrderController;
    private final NextTabPolicySupplier mNextTabPolicySupplier;
    private final TabModelDelegate mModelDelegate;
    private final AsyncTabParamsManager mAsyncTabParamsManager;
    private final TabRemover mTabRemover;
    private final TabUngrouper mTabUngrouper;
    private final Supplier<ScopedStorageBatch> mBatchFactory;
    private @Nullable PendingTabClosureManager mPendingTabClosureManager;
    private final TabOpenerTrackerHelper mTabOpenerTrackerHelper;

    private @Nullable TabContentManager mTabContentManager;
    private @Nullable JniUniquePtr<NativeTabCollectionTabModelImpl>
            mNativeTabCollectionTabModelImplPtr;
    private @Nullable JniRawPtr<TabStripCollection> mTabStripCollection;
    // Only ever true for the regular tab model. Called after tab state is initialized, before
    // broadcastSessionRestoreComplete().
    private boolean mInitializationComplete;
    private boolean mActive;

    // This is null until the first closing tab is encountered. This prevents #isClosingAllTabs()
    // from returning true for an uninitialized TabModel.
    private @Nullable Integer mClosingTabsCount;

    private @Nullable UserDataHost mUserDataHost;

    /**
     * @param profile The {@link Profile} tabs in the tab collection tab model belongs to.
     * @param activityType The type of activity this tab collection tab model is for.
     * @param customTabProfileType The profile type of the custom tab, or null if not a custom tab.
     * @param tabModelType The type of the TabModel.
     * @param regularTabCreator The tab creator for regular tabs.
     * @param incognitoTabCreator The tab creator for incognito tabs.
     * @param orderController Controls logic for selecting and positioning tabs.
     * @param tabContentManager Manages tab content.
     * @param nextTabPolicySupplier Supplies the next tab policy.
     * @param modelDelegate The {@link TabModelDelegate} for interacting outside the tab model.
     * @param asyncTabParamsManager To detect if an async tab operation is in progress.
     * @param tabRemover For removing tabs.
     * @param tabUngrouper For ungrouping tabs.
     * @param batchFactory A factory for creating {@link ScopedStorageBatch} objects.
     * @param supportUndo Whether the tab model supports undo functionality.
     */
    public TabCollectionTabModelImpl(
            Profile profile,
            @ActivityType int activityType,
            @Nullable @CustomTabProfileType Integer customTabProfileType,
            @TabModelType int tabModelType,
            TabCreator regularTabCreator,
            TabCreator incognitoTabCreator,
            TabModelOrderController orderController,
            TabContentManager tabContentManager,
            NextTabPolicySupplier nextTabPolicySupplier,
            TabModelDelegate modelDelegate,
            AsyncTabParamsManager asyncTabParamsManager,
            TabRemover tabRemover,
            TabUngrouper tabUngrouper,
            Supplier<ScopedStorageBatch> batchFactory,
            boolean supportUndo) {
        super(profile);
        assertOnUiThread();
        mUserDataHost = isOffTheRecord() ? null : new UserDataHost();
        mTabModelType = tabModelType;
        mRegularTabCreator = regularTabCreator;
        mIncognitoTabCreator = incognitoTabCreator;
        mOrderController = orderController;
        mTabContentManager = tabContentManager;
        mNextTabPolicySupplier = nextTabPolicySupplier;
        mModelDelegate = modelDelegate;
        mAsyncTabParamsManager = asyncTabParamsManager;
        mTabRemover = tabRemover;
        mTabUngrouper = tabUngrouper;
        mBatchFactory = batchFactory;
        if (supportUndo && !isIncognito()) {
            mPendingTabClosureManager =
                    new PendingTabClosureManager(this, new PendingTabClosureDelegateImpl());
        }
        mTabOpenerTrackerHelper = new TabOpenerTrackerHelper();
        mTabModelObservers.addObserver(mTabOpenerTrackerHelper);
        mForegroundTabs =
                new ForegroundTabs(
                        /* multiSelectionClearer= */ this::clearMultiSelectionUnlessContains,
                        /* splitTabDataProvider= */ this::getSplitTabData);

        initializeNative(activityType, customTabProfileType, tabModelType);
    }

    @Override
    public @TabDestroyStatus int destroy() {
        assertOnUiThread();
        commitPendingClosures(/* notifyIfEmpty= */ false);

        for (TabModelObserver obs : mTabModelObservers) obs.onDestroy();

        // Cache the list of tabs so we have them before native is destroyed.
        List<Tab> tabs = getAllTabs();

        // Destroy native first to avoid any weak ptrs to TabAndroid objects from outliving the
        // tab's themselves.
        if (mTabStripCollection != null) {
            mTabStripCollection.release();
            mTabStripCollection = null;
        }
        var nativePtr = mNativeTabCollectionTabModelImplPtr;
        if (nativePtr != null) {
            mNativeTabCollectionTabModelImplPtr = null;
            nativePtr.destroy();
            invalidateCache();
        }

        @TabDestroyStatus int status = TabDestroyStatus.NO_SHUTDOWN;
        for (Tab tab : tabs) {
            if (mModelDelegate.isReparentingInProgress()
                    && mAsyncTabParamsManager.hasParamsForTabId(tab.getId())) {
                continue;
            }

            if (tab.isInitialized()) {
                @TabDestroyStatus int tabStatus = tab.destroy();
                if (tabStatus == TabDestroyStatus.SLOW_SHUTDOWN) {
                    status = TabDestroyStatus.SLOW_SHUTDOWN;
                } else if (tabStatus == TabDestroyStatus.FAST_SHUTDOWN
                        && status != TabDestroyStatus.SLOW_SHUTDOWN) {
                    status = TabDestroyStatus.FAST_SHUTDOWN;
                }
            }
        }

        if (mPendingTabClosureManager != null) {
            if (mModelDelegate.isReparentingInProgress()) {
                mPendingTabClosureManager.destroyWhileReparentingInProgress();
            } else {
                mPendingTabClosureManager.destroy();
            }
        }
        removeObserver(mTabOpenerTrackerHelper);

        mTabIdToTabs.clear();
        mMultiSelectedTabs.clear();
        mTabCountSupplier.set(0);
        mTabModelObservers.clear();
        mTabGroupObservers.clear();
        mClosingTabsCount = null;
        mTabContentManager = null;

        if (mUserDataHost != null) {
            UserDataHost host = mUserDataHost;
            mUserDataHost = null;
            host.destroy();
        }

        super.destroy();
        return status;
    }

    // TabList overrides except those overridden by TabModelJniBridge.

    @Override
    public int index() {
        assertOnUiThread();
        if (isArchivedTabModel()) return TabList.INVALID_TAB_INDEX;
        return indexOf(mForegroundTabs.getActiveTab());
    }

    @Override
    public int getCount() {
        assertOnUiThread();
        return getAllTabs().size();
    }

    @Override
    public @Nullable Tab getTabAt(int index) {
        assertOnUiThread();
        if (index < 0 || index >= getAllTabs().size()) return null;
        return getAllTabs().get(index);
    }

    @Override
    public int indexOf(@Nullable Tab tab) {
        assertOnUiThread();
        if (tab == null) return TabList.INVALID_TAB_INDEX;
        return getAllTabs().indexOf(tab);
    }

    @Override
    public Iterator<Tab> iterator() {
        return getAllTabs().iterator();
    }

    // SupportsTabModelObserver overrides.

    @Override
    public void addObserver(TabModelObserver observer) {
        assertOnUiThread();
        mTabModelObservers.addObserver(observer);
    }

    @Override
    public void removeObserver(TabModelObserver observer) {
        assertOnUiThread();
        mTabModelObservers.removeObserver(observer);
    }

    // TabModel overrides except those overridden by TabModelJniBridge.

    @Override
    public @TabModelType int getTabModelType() {
        return mTabModelType;
    }

    @Override
    public @Nullable UserDataHost getUserDataHost() {
        return mUserDataHost;
    }

    @Override
    public @Nullable Tab getTabById(@TabId int tabId) {
        return mTabIdToTabs.get(tabId);
    }

    @Override
    public TabRemover getTabRemover() {
        assert mTabRemover != null;
        return mTabRemover;
    }

    @Override
    public @Nullable Tab getNextTabIfClosed(@TabId int id, boolean uponExit) {
        if (isArchivedTabModel()) return null;
        assertOnUiThread();
        Tab tab = getTabById(id);
        if (tab == null) return mForegroundTabs.getActiveTab();
        return NextTabSelectionUtil.getNextTabIfClosed(
                this,
                mModelDelegate,
                Collections.singletonList(tab),
                uponExit,
                TabCloseType.SINGLE);
    }

    @Override
    public @Nullable Tab getHierarchicalNextTab(Tab closingTab, List<Tab> closingTabs) {
        assert mNextTabPolicySupplier.get() == NextTabPolicy.HIERARCHICAL;
        return mTabOpenerTrackerHelper.findHierarchicalNextTab(
                /* tabModel= */ this, closingTab, closingTabs);
    }

    @Override
    @EnsuresNonNullIf("mPendingTabClosureManager")
    public boolean supportsPendingClosures() {
        assertOnUiThread();
        assert mPendingTabClosureManager == null || !isIncognito();
        return mPendingTabClosureManager != null;
    }

    @Override
    public boolean isClosurePending(@TabId int tabId) {
        if (!supportsPendingClosures()) return false;

        return mPendingTabClosureManager.isClosurePending(tabId);
    }

    @Override
    public void commitAllTabClosures() {
        assertOnUiThread();
        // Under the rework, undoable closures are finalized immediately, so nothing is pending
        // here. Regular-model callers still rely on allTabsClosureCommitted to dismiss any visible
        // undo affordance, and archived models notify as well for uniform TabModelObserver
        // semantics.
        commitPendingClosures(
                /* notifyIfEmpty= */ ChromeFeatureList.sUndoableTabClosureRework.isEnabled());
    }

    @Override
    public void commitTabClosure(@TabId int tabId) {
        if (!supportsPendingClosures()) return;

        mPendingTabClosureManager.commitTabClosure(tabId);
    }

    @Override
    public void cancelTabClosure(@TabId int tabId) {
        if (!supportsPendingClosures()) return;

        try (ScopedStorageBatch ignored = mBatchFactory.get()) {
            mPendingTabClosureManager.cancelTabClosure(tabId);
        }
    }

    /**
     * Reopens whole hiding synced tab groups via {@link UndoGroupRestorer#reopenHiddenGroups} and
     * restores the Recent Tabs entry referenced by {@code snapshot.entryId} (if valid); the entry
     * is consumed even if some of its tabs could not be restored. Handling a partial undo is the
     * caller's responsibility. Snapshots lacking both a valid {@code entryId} and reopenable hidden
     * groups (or lacking a valid {@code entryId} on an archived model) are not restored.
     *
     * <p>{@code snapshot}'s tabs must not be pending closure. Tabs in the entry that cannot be
     * matched to an element of {@code snapshot.tabs} are still restored (appended) but are not
     * reported, and a {@code modelIndex} of {@link TabList#INVALID_TAB_INDEX} appends the tab.
     *
     * <p>On non-archived models, the reported tabs are then returned to the tab groups they
     * belonged to, recreating groups that no longer exist with the visual data captured in {@code
     * snapshot}; see {@link UndoGroupRestorer}.
     */
    @Override
    public int[] restoreClosedTabsForUndo(
            UndoClosureSnapshot snapshot,
            boolean reselect,
            @Nullable TabGroupUiActionHandler tabGroupUiActionHandler) {
        assertOnUiThread();
        int tabCount = snapshot.tabs.size();
        boolean isArchived = isArchivedTabModel();
        // Snapshots without a valid entry id or reopenable hidden groups are not restored.
        if (mNativeTabCollectionTabModelImplPtr == null
                || (snapshot.entryId == TabRestoreEntryId.INVALID_TAB_RESTORE_ENTRY_ID
                        && (isArchived || !snapshot.hasReopenableHiddenGroups()))) {
            snapshot.cleanup();
            return createInvalidTabIds(tabCount);
        }

        snapshot.cancelCleanup();
        @Nullable TabGroupSyncService syncService = getTabGroupSyncServiceForUndo(snapshot);
        try (ScopedStorageBatch ignored = mBatchFactory.get()) {
            // TODO(crbug.com/437141942): addTab() commits all pending closures, which also
            // dismisses other undo snackbars.
            int[] restoredIds =
                    isArchived
                            ? createInvalidTabIds(tabCount)
                            : UndoGroupRestorer.reopenHiddenGroups(
                                    /* tabModel= */ this,
                                    syncService,
                                    tabGroupUiActionHandler,
                                    snapshot);
            if (snapshot.entryId != TabRestoreEntryId.INVALID_TAB_RESTORE_ENTRY_ID) {
                int[] tabRestoreServiceIds =
                        mModelDelegate.restoreForUndo(
                                /* tabModel= */ this, snapshot.entryId, snapshot.tabs);
                if (tabRestoreServiceIds.length == tabCount) {
                    for (int i = 0; i < tabCount; i++) {
                        if (tabRestoreServiceIds[i] != Tab.INVALID_TAB_ID) {
                            restoredIds[i] = tabRestoreServiceIds[i];
                        }
                    }
                }
            }
            remapOrRemoveRestoredThumbnails(snapshot, restoredIds);
            if (!isArchived) {
                UndoGroupRestorer.apply(
                        /* tabModel= */ this,
                        syncService,
                        tabGroupUiActionHandler,
                        restoredIds,
                        snapshot);
                applyUndoSelection(restoredIds, snapshot, reselect);
            }
            return restoredIds;
        }
    }

    private @Nullable TabGroupSyncService getTabGroupSyncServiceForUndo(
            UndoClosureSnapshot snapshot) {
        if (!snapshot.isTabGroupSyncEnabled || snapshot.groups.isEmpty() || isOffTheRecord()) {
            return null;
        }
        return TabGroupSyncServiceFactory.getForProfile(getProfile());
    }

    @Override
    public long getMostRecentClosureTime() {
        if (supportsPendingClosures()
                && mPendingTabClosureManager.getMostRecentClosureTime()
                        != TabModel.INVALID_TIMESTAMP
                && mPendingTabClosureManager.getMostRecentClosureTime() > 0) {
            return mPendingTabClosureManager.getMostRecentClosureTime();
        }
        return mModelDelegate.getMostRecentClosureTime();
    }

    @Override
    public void openMostRecentlyClosedEntry() {
        assertOnUiThread();
        try (ScopedStorageBatch ignored = mBatchFactory.get()) {
            openMostRecentlyClosedEntryInternal();
        }
    }

    @Override
    public @RecentlyClosedEntryType int getMostRecentlyClosedEntryType() {
        Profile profile = getProfile();
        if (profile == null || isIncognito() || profile.shutdownStarted()) {
            return RecentlyClosedEntryType.NONE;
        }

        RecentlyClosedBridge bridge =
                new RecentlyClosedBridge(profile, (TabModelSelector) mModelDelegate);
        try {
            List<RecentlyClosedEntry> entries = bridge.getRecentlyClosedEntries(1);
            if (entries == null || entries.isEmpty()) {
                return RecentlyClosedEntryType.NONE;
            }
            RecentlyClosedEntry entry = entries.get(0);

            return switch (entry) {
                case RecentlyClosedTab _ -> RecentlyClosedEntryType.TAB;
                case RecentlyClosedBulkEvent _ -> RecentlyClosedEntryType.TABS;
                case RecentlyClosedGroup _ -> RecentlyClosedEntryType.GROUP;
                case null, default -> RecentlyClosedEntryType.NONE;
            };
        } finally {
            bridge.destroy();
        }
    }

    @Override
    public TabList getComprehensiveModel() {
        if (!supportsPendingClosures()) return this;
        return mPendingTabClosureManager.getRewoundList();
    }

    @Override
    public NullableObservableSupplier<Tab> getCurrentTabSupplier() {
        return mForegroundTabs.getActiveTabSupplier();
    }

    @Override
    public NonNullObservableSupplier<List<Tab>> getForegroundTabsSupplier() {
        return mForegroundTabs.getForegroundTabsSupplier();
    }

    @Override
    public NextTabPolicySupplier getNextTabPolicySupplier() {
        return mNextTabPolicySupplier;
    }

    @Override
    public void setIndex(int i, @TabSelectionType int type) {
        assertOnUiThread();
        try (ScopedStorageBatch ignored = mBatchFactory.get()) {
            setIndexInternal(i, type);
        }
    }

    @Override
    public boolean isActiveModel() {
        assertOnUiThread();
        return mActive;
    }

    @Override
    public boolean isInitializationComplete() {
        assertOnUiThread();
        return mInitializationComplete;
    }

    @Override
    public void moveTab(@TabId int id, int newIndex) {
        assertOnUiThread();

        Tab tab = getTabById(id);
        if (tab == null) return;

        int currentIndex = indexOf(tab);
        if (currentIndex == TabList.INVALID_TAB_INDEX || currentIndex == newIndex) return;

        // Clamp negative values here to ensure the tab moves to index 0 if negative. The size_t
        // cast in C++ otherwise results in the tab going to the end of the list which is not
        // intended.
        newIndex = Math.max(0, newIndex);
        try (ScopedStorageBatch ignored = mBatchFactory.get()) {
            moveTabInternal(
                    tab,
                    currentIndex,
                    newIndex,
                    tab.getTabGroupId(),
                    tab.getIsPinned(),
                    /* isDestinationTab= */ false);
        }
    }

    @Override
    public void pinTab(int tabId, boolean showUngroupDialog) {
        Tab tab = getTabById(tabId);
        if (tab == null) return;
        if (tab.getIsPinned()) return;

        TabPinnerActionListener listener =
                new TabPinnerActionListener(() -> updatePinnedState(tabId, /* isPinned= */ true));
        getTabUngrouper()
                .ungroupTabs(
                        Collections.singletonList(tab),
                        /* trailing= */ true,
                        showUngroupDialog,
                        listener);
        listener.pinIfCollaborationDialogShown();
    }

    @Override
    public void unpinTab(int tabId) {
        updatePinnedState(tabId, /* isPinned= */ false);
    }

    @Override
    public NonNullObservableSupplier<Integer> getTabCountSupplier() {
        assertOnUiThread();
        return mTabCountSupplier;
    }

    @Override
    public TabCreator getTabCreator() {
        assertOnUiThread();
        return getTabCreator(isIncognito());
    }

    /** Updates the {@link TabContentManager} used for thumbnail cleanup and remapping on undo. */
    public void setTabContentManager(@Nullable TabContentManager tabContentManager) {
        assertOnUiThread();
        mTabContentManager = tabContentManager;
    }

    @Override
    protected void removeTabWithoutDestroy(Tab tab) {
        // Set as closing so the tab gets removed from the tab persistent store.
        tab.setClosing(true);
        removeTab(tab);
        if (mTabContentManager != null) {
            mTabContentManager.removeTabThumbnail(tab.getId());
        }
    }

    @Override
    public void moveTabToWindow(Tab tab, Activity activity, int newIndex) {
        try (ScopedStorageBatch ignored = mBatchFactory.get()) {
            mModelDelegate.moveTabToWindow(tab, activity, newIndex);
        }
    }

    @Override
    public boolean moveTabGroupToWindow(TabGroupId tabGroupId, Activity activity, int newIndex) {
        try (ScopedStorageBatch ignored = mBatchFactory.get()) {
            return mModelDelegate.moveTabGroupToWindow(
                    tabGroupId, activity, newIndex, isIncognito());
        }
    }

    @Override
    public void addTab(
            Tab tab, int index, @TabLaunchType int type, @TabCreationState int creationState) {
        assertOnUiThread();

        try (ScopedStorageBatch ignored = mBatchFactory.get()) {
            addTabInternal(tab, index, type, creationState);
        }
    }

    @Override
    public void setTabsMultiSelected(Set<Integer> tabIds, boolean isSelected) {
        assertOnUiThread();
        if (isSelected) {
            mMultiSelectedTabs.addAll(tabIds);
        } else {
            mMultiSelectedTabs.removeAll(tabIds);
        }
        notifyTabsSelectionChanged();
        assert mMultiSelectedTabs.isEmpty()
                        || TabModelUtils.getCurrentTabId(this) == Tab.INVALID_TAB_ID
                        || mMultiSelectedTabs.contains(TabModelUtils.getCurrentTabId(this))
                : "If the selection is not empty, the current tab must always be present within the"
                        + " set.";
    }

    @Override
    public void clearMultiSelection(boolean notifyObservers) {
        assertOnUiThread();
        if (mMultiSelectedTabs.isEmpty()) return;
        mMultiSelectedTabs.clear();
        if (notifyObservers) {
            notifyTabsSelectionChanged();
        }
    }

    @Override
    public boolean isTabMultiSelected(int tabId) {
        assertOnUiThread();
        // A tab is selected if it is either the active tab or explicitly multi-selected.
        return mMultiSelectedTabs.contains(tabId) || tabId == TabModelUtils.getCurrentTabId(this);
    }

    @Override
    public int getMultiSelectedTabsCount() {
        assertOnUiThread();
        Tab activeTab = mForegroundTabs.getActiveTab();
        if (activeTab == null) return 0;
        // If no other tabs are in multi-selection, this returns 1, as the active tab is always
        // considered selected.
        return mMultiSelectedTabs.isEmpty() ? 1 : mMultiSelectedTabs.size();
    }

    @Override
    public List<Integer> getOrderedMultiSelectedTabIds() {
        assertOnUiThread();
        Tab activeTab = mForegroundTabs.getActiveTab();
        if (mMultiSelectedTabs.isEmpty() && activeTab != null) {
            return Collections.singletonList(activeTab.getId());
        }
        return new ArrayList<>(mMultiSelectedTabs);
    }

    @Override
    public List<Tab> getOrderedMultiSelectedTabs() {
        assertOnUiThread();
        Tab activeTab = mForegroundTabs.getActiveTab();
        if (mMultiSelectedTabs.isEmpty() && activeTab != null) {
            return Collections.singletonList(activeTab);
        }
        List<Tab> orderedTabs = new ArrayList<>(mMultiSelectedTabs.size());
        for (Integer id : mMultiSelectedTabs) {
            Tab tab = getTabById(id);
            if (tab != null) {
                orderedTabs.add(tab);
            }
        }
        return orderedTabs;
    }

    @Override
    public int findFirstNonPinnedTabIndex() {
        assertOnUiThread();
        if (mNativeTabCollectionTabModelImplPtr == null) return 0;
        return TabCollectionTabModelImplJni.get()
                .getIndexOfFirstNonPinnedTab(mNativeTabCollectionTabModelImplPtr);
    }

    @Override
    public @Nullable JniPtr<TabStripCollection> getTabStripCollection() {
        return mTabStripCollection;
    }

    // TabModelInternal overrides.

    @Override
    public boolean closeTabs(TabClosureParams params) {
        assertOnUiThread();
        try (ScopedStorageBatch ignored = mBatchFactory.get()) {
            return closeTabsInternal(params);
        }
    }

    @Override
    public void completeInitialization() {
        // NOTE: This method is only called on the regular tab model. Incognito tab models do not
        // get notified.
        assertOnUiThread();
        assert !mInitializationComplete : "TabCollectionTabModelImpl initialized multiple times.";
        mInitializationComplete = true;

        if (getCount() != 0 && mForegroundTabs.getActiveTab() == null) {
            if (isActiveModel()) {
                setIndex(0, TabSelectionType.FROM_USER);
            } else {
                mForegroundTabs.updateNow(getTabAt(0));
            }
        }

        for (TabModelObserver observer : mTabModelObservers) observer.restoreCompleted();
    }

    @Override
    public void removeTab(Tab tab) {
        try (ScopedStorageBatch ignored = mBatchFactory.get()) {
            removeTabsAndSelectNext(
                    Collections.singletonList(tab),
                    /* recommendedNextTab= */ null,
                    TabSelectionType.FROM_CLOSE,
                    /* isUndoable= */ false,
                    TabCloseType.SINGLE,
                    DetachReason.INSERT_INTO_OTHER_WINDOW);
        }

        for (TabModelObserver obs : mTabModelObservers) obs.tabRemoved(tab);
    }

    @Override
    public void detachTabForReparenting(Tab tab) {
        assertOnUiThread();
        // The native model may already be destroyed, or the tab may already have been removed.
        if (mNativeTabCollectionTabModelImplPtr == null
                || mTabIdToTabs.indexOfKey(tab.getId()) < 0) {
            return;
        }

        // TODO(crbug.com/585322223): Unsplit in Java before detaching so per-tab observers are
        // notified via Tab#onSplitTabIdChanged(null) while keeping TabModelObservers silent, and
        // preserve Split View state across reparenting.
        detachTabInternal(tab, DetachReason.INSERT_INTO_OTHER_WINDOW);
        invalidateCache();
        if (supportsPendingClosures()) {
            mPendingTabClosureManager.notifyTabRemoved(tab);
        }

        // If the `tab` to detach was the active tab, clear it from foreground tab(s); otherwise,
        // detaching `tab` may still have unsplit the active tab's Split View (if `tab` was its
        // inactive partner), so still update foreground tabs with the active tab.
        @Nullable Tab activeTab = mForegroundTabs.getActiveTab();
        mForegroundTabs.updateNow(activeTab == tab ? null : activeTab);

        mTabCountSupplier.set(getCount());
    }

    @Override
    public void setActive(boolean active) {
        if (mActive == active) return;
        mActive = active;
    }

    @Override
    public void notifyWillActiveStateChange(boolean active) {
        for (TabModelObserver obs : mTabModelObservers) {
            obs.onWillActiveStateChange(/* tabModel= */ this, active);
        }
    }

    @Override
    public void notifyDidActiveStateChange(boolean active) {
        for (TabModelObserver obs : mTabModelObservers) {
            obs.onDidActiveStateChange(/* tabModel= */ this, active);
        }
    }

    @Override
    public void notifyWillRemoveTabGroup(TabGroupId tabGroupId) {
        assertOnUiThread();
        for (TabGroupObserver observer : mTabGroupObservers) {
            observer.onTabGroupRemoving(tabGroupId);
        }
    }

    // TabModelJniBridge overrides.

    @Override
    public void initializeNative(
            @ActivityType int activityType,
            @Nullable @CustomTabProfileType Integer customTabProfileType,
            @TabModelType int tabModelType) {
        super.initializeNative(activityType, customTabProfileType, tabModelType);
        assert mNativeTabCollectionTabModelImplPtr == null;
        mNativeTabCollectionTabModelImplPtr = TabCollectionTabModelImplJni.get().init(getProfile());
        mTabStripCollection =
                TabCollectionTabModelImplJni.get()
                        .getTabStripCollection(mNativeTabCollectionTabModelImplPtr);
        invalidateCache();
    }

    @Override
    protected TabCreator getTabCreator(boolean incognito) {
        return incognito ? mIncognitoTabCreator : mRegularTabCreator;
    }

    @Override
    protected boolean isSessionRestoreInProgress() {
        assertOnUiThread();
        return !mModelDelegate.isTabStateInitialized();
    }

    @Override
    protected void moveTabToIndex(Tab tab, int newIndex) {
        moveTab(tab.getId(), newIndex);
    }

    @Override
    protected List<Tab> getAllTabs() {
        assertOnUiThread();
        if (mTabsList == null) {
            List<Tab> rawList = null;
            if (mNativeTabCollectionTabModelImplPtr != null) {
                rawList =
                        TabCollectionTabModelImplJni.get()
                                .getAllTabs(mNativeTabCollectionTabModelImplPtr);
            }
            if (rawList == null) {
                mTabsList = Collections.emptyList();
            } else {
                mTabsList = Collections.unmodifiableList(rawList);
            }
        }
        return mTabsList;
    }

    @Override
    protected List<Tab> getHighlightedTabs() {
        assertOnUiThread();
        if (mNativeTabCollectionTabModelImplPtr == null) return Collections.emptyList();
        if (mMultiSelectedTabs.isEmpty()) {
            @Nullable Tab activeTab = mForegroundTabs.getActiveTab();
            return activeTab != null
                    ? Collections.singletonList(activeTab)
                    : Collections.emptyList();
        }
        List<Tab> highlightedTabs = new ArrayList<>(mMultiSelectedTabs.size());
        for (Tab tab : getAllTabs()) {
            if (mMultiSelectedTabs.contains(tab.getId())) {
                highlightedTabs.add(tab);
            }
        }
        return highlightedTabs;
    }

    private void invalidateCache() {
        assertOnUiThread();
        mTabsList = null;
    }

    private void updateCacheOnAddTab(Tab tab, int finalIndex) {
        assertOnUiThread();
        if (mTabsList != null) {
            int currentSize = mTabsList.size();
            List<Tab> updatedList = new ArrayList<>(currentSize + 1);
            updatedList.addAll(mTabsList);
            int safeIndex = MathUtils.clamp(finalIndex, 0, currentSize);
            updatedList.add(safeIndex, tab);
            mTabsList = Collections.unmodifiableList(updatedList);
        }
    }

    @Override
    protected List<TabGroupId> listTabGroups() {
        assertOnUiThread();
        if (mNativeTabCollectionTabModelImplPtr == null) return Collections.emptyList();
        return TabCollectionTabModelImplJni.get()
                .getAllTabGroupIds(mNativeTabCollectionTabModelImplPtr);
    }

    @Override
    protected int[] getTabGroupTabIndices(TabGroupId tabGroupId) {
        List<Tab> tabs = getTabsInGroup(tabGroupId);
        if (tabs.isEmpty()) return new int[] {};

        Tab firstTab = tabs.get(0);
        int firstIndex = indexOf(firstTab);
        assert firstIndex != INVALID_TAB_INDEX;

        Tab lastTab = tabs.get(tabs.size() - 1);
        int lastIndex = indexOf(lastTab);
        assert lastIndex != INVALID_TAB_INDEX;

        // The returned array stores 2 values representing a range. The lastIndex + 1 is odd, but we
        // use non-inclusive tab index ranges for tab groups. See native TabGroup::ListTabs().
        return new int[] {firstIndex, lastIndex + 1};
    }

    @Override
    protected @Nullable TabGroupId createTabGroup(List<Tab> tabs) {
        assertOnUiThread();
        if (mNativeTabCollectionTabModelImplPtr == null) return null;
        if (tabs.isEmpty()) return null;
        Tab tab = tabs.get(0);
        try (ScopedStorageBatch ignored = mBatchFactory.get()) {
            mergeListOfTabsToGroup(tabs, tab, /* notify= */ NOTIFY_IF_NOT_NEW_GROUP);
        }
        // All tabs will have the same group ID, so return the first one.
        return tab.getTabGroupId();
    }

    @Override
    protected @Nullable TabGroupId addTabsToGroup(@Nullable TabGroupId tabGroupId, List<Tab> tabs) {
        assertOnUiThread();
        try (ScopedStorageBatch ignored = mBatchFactory.get()) {
            return addTabsToGroupInternal(tabGroupId, tabs);
        }
    }

    @Override
    protected void setTabGroupVisualData(
            TabGroupId tabGroupId,
            String title,
            @TabGroupColorId int colorId,
            boolean isCollapsed) {
        updateTabGroupVisualData(tabGroupId, title, colorId, isCollapsed, /* animate= */ false);
    }

    /**
     * Internal helper to update tab group visual data.
     *
     * <p>Inputs of {@code null} signify "unchanged", supporting partial updates. If a property is
     * {@code null}, its current value will not be modified or written to storage.
     */
    private void updateTabGroupVisualData(
            TabGroupId tabGroupId,
            @Nullable String title,
            @Nullable Integer colorId,
            @Nullable Boolean isCollapsed,
            boolean animate) {
        assertOnUiThread();

        boolean isCached =
                TabGroupVisualDataStore.isTabGroupCachedForRestore(getProfile(), tabGroupId);

        boolean titleChanged = false;
        if (title != null) {
            String currentTitle =
                    TabGroupVisualDataStore.getTabGroupTitle(getProfile(), tabGroupId);
            if (isCached || !Objects.equals(currentTitle, title)) {
                TabGroupVisualDataStore.storeTabGroupTitle(getProfile(), tabGroupId, title);
                if (!Objects.equals(currentTitle, title)) {
                    titleChanged = true;
                }
            }
        }

        boolean colorChanged = false;
        @TabGroupColorId Integer sanitizedColorId = null;
        if (colorId != null) {
            int currentColorId = TabGroupVisualDataStore.getTabGroupColor(getProfile(), tabGroupId);
            if (isCached || currentColorId != colorId) {
                if (colorId == TabGroupColorUtils.INVALID_COLOR_ID) {
                    TabGroupVisualDataStore.deleteTabGroupColor(getProfile(), tabGroupId);
                } else {
                    TabGroupVisualDataStore.storeTabGroupColor(getProfile(), tabGroupId, colorId);
                }
                if (currentColorId != colorId) {
                    colorChanged = true;
                }
                sanitizedColorId =
                        (colorId == TabGroupColorUtils.INVALID_COLOR_ID)
                                ? TabGroupColorId.GREY
                                : colorId;
            }
        }

        boolean collapsedChanged = false;
        if (isCollapsed != null) {
            boolean currentCollapsed =
                    TabGroupVisualDataStore.getTabGroupCollapsed(getProfile(), tabGroupId);
            if (isCached || currentCollapsed != isCollapsed) {
                TabGroupVisualDataStore.storeTabGroupCollapsed(
                        getProfile(), tabGroupId, isCollapsed);
                if (currentCollapsed != isCollapsed) {
                    collapsedChanged = true;
                }
            }
        }

        if (!titleChanged && !colorChanged && !collapsedChanged) {
            return;
        }

        if (mNativeTabCollectionTabModelImplPtr != null) {
            TabCollectionTabModelImplJni.get()
                    .updateTabGroupVisualData(
                            mNativeTabCollectionTabModelImplPtr,
                            tabGroupId,
                            titleChanged ? title : null,
                            sanitizedColorId,
                            collapsedChanged ? isCollapsed : null);
        }

        for (TabGroupObserver observer : mTabGroupObservers) {
            if (titleChanged) {
                // The title parameter is nullable to support partial updates (null indicates no
                // change), but titleChanged guarantees it is non-null here. assumeNonNull is
                // required because static analysis (NullAway) cannot track this dependency.
                observer.didChangeTabGroupTitle(tabGroupId, assumeNonNull(title));
            }
            if (colorChanged) {
                observer.didChangeTabGroupColor(tabGroupId, assumeNonNull(sanitizedColorId));
            }
            if (collapsedChanged) {
                observer.didChangeTabGroupCollapsed(
                        tabGroupId, assumeNonNull(isCollapsed), animate);
            }
            observer.onTabGroupVisualsChanged(tabGroupId);
        }
    }

    @Override
    protected boolean isClosingAllTabs() {
        if (mClosingTabsCount == null) return false;
        int tabCount = getCount();
        return tabCount == 0 || mClosingTabsCount == tabCount;
    }

    // Tab group methods.

    @Override
    public void addTabGroupObserver(TabGroupObserver observer) {
        assertOnUiThread();
        mTabGroupObservers.addObserver(observer);
    }

    @Override
    public void removeTabGroupObserver(TabGroupObserver observer) {
        assertOnUiThread();
        mTabGroupObservers.removeObserver(observer);
    }

    @Override
    public List<Tab> getRepresentativeTabList() {
        // TODO(crbug.com/429145597): TabModel implementation uses the last selected tab in a tab
        // group as the representative tab. Ideally, we'd change this to use the first tab in the
        // tab group as the representative tab or just use the tab group id instead of a tab.
        // However, the tab TabList* code still depends on this being the last selected tab. A
        // refactor of TabList* code is needed to change this and waiting for the tab collection
        // launch to do this is a better time.
        assertOnUiThread();
        if (mNativeTabCollectionTabModelImplPtr == null) return Collections.emptyList();
        return TabCollectionTabModelImplJni.get()
                .getRepresentativeTabList(mNativeTabCollectionTabModelImplPtr);
    }

    @Override
    public int getIndividualTabAndGroupCount() {
        assertOnUiThread();
        if (mNativeTabCollectionTabModelImplPtr == null) return 0;
        return TabCollectionTabModelImplJni.get()
                .getIndividualTabAndGroupCount(mNativeTabCollectionTabModelImplPtr);
    }

    @Override
    public @Nullable Tab getRepresentativeTabAt(int index) {
        // TODO(crbug.com/428692223): Revisit the performance of this method by doing it in C++.
        List<Tab> representativeTabList = getRepresentativeTabList();
        if (index < 0 || index >= representativeTabList.size()) return null;
        return representativeTabList.get(index);
    }

    @Override
    public int representativeIndexOf(@Nullable Tab tab) {
        // TODO(crbug.com/428692223): Revisit the performance of this method by doing it in C++.
        if (tab == null) return TabList.INVALID_TAB_INDEX;
        TabGroupId tabGroupId = tab.getTabGroupId();
        boolean isTabGroup = tabGroupId != null;

        List<Tab> representativeTabList = getRepresentativeTabList();
        for (int i = 0; i < representativeTabList.size(); i++) {
            Tab representativeTab = representativeTabList.get(i);
            if (representativeTab == tab
                    || (isTabGroup
                            && Objects.equals(tabGroupId, representativeTab.getTabGroupId()))) {
                return i;
            }
        }
        return TabList.INVALID_TAB_INDEX;
    }

    @Override
    public int getTabGroupCount() {
        assertOnUiThread();
        if (mNativeTabCollectionTabModelImplPtr == null) return 0;
        return TabCollectionTabModelImplJni.get()
                .getTabGroupCount(mNativeTabCollectionTabModelImplPtr);
    }

    @Override
    public int getTabCountForGroup(@Nullable TabGroupId tabGroupId) {
        assertOnUiThread();
        if (mNativeTabCollectionTabModelImplPtr == null || tabGroupId == null) return 0;
        return TabCollectionTabModelImplJni.get()
                .getTabCountForGroup(mNativeTabCollectionTabModelImplPtr, tabGroupId);
    }

    @Override
    public boolean containsTabGroup(@Nullable TabGroupId tabGroupId) {
        assertOnUiThread();
        if (mNativeTabCollectionTabModelImplPtr == null || tabGroupId == null) return false;
        return TabCollectionTabModelImplJni.get()
                .tabGroupExists(mNativeTabCollectionTabModelImplPtr, tabGroupId);
    }

    @Override
    public List<Tab> getRelatedTabList(@TabId int tabId) {
        Tab tab = getTabById(tabId);
        if (tab == null) return Collections.emptyList();
        if (tab.getTabGroupId() == null) return Collections.singletonList(tab);
        return getTabsInGroup(tab.getTabGroupId());
    }

    @Override
    public List<Tab> getTabsInGroup(@Nullable TabGroupId tabGroupId) {
        assertOnUiThread();
        if (mNativeTabCollectionTabModelImplPtr == null || tabGroupId == null) {
            return Collections.emptyList();
        }

        return TabCollectionTabModelImplJni.get()
                .getTabsInGroup(mNativeTabCollectionTabModelImplPtr, tabGroupId);
    }

    @Override
    public boolean isTabInTabGroup(Tab tab) {
        assertOnUiThread();
        return tab.getTabGroupId() != null;
    }

    @Override
    public int getIndexOfTabInGroup(Tab tab) {
        assertOnUiThread();
        if (mNativeTabCollectionTabModelImplPtr == null) return TabList.INVALID_TAB_INDEX;
        TabGroupId tabGroupId = tab.getTabGroupId();
        if (tabGroupId == null) return TabList.INVALID_TAB_INDEX;
        return TabCollectionTabModelImplJni.get()
                .getIndexOfTabInGroup(
                        assertNonNull(mNativeTabCollectionTabModelImplPtr), tab, tabGroupId);
    }

    @Override
    public @TabId int getGroupLastShownTabId(@Nullable TabGroupId tabGroupId) {
        assertOnUiThread();
        if (mNativeTabCollectionTabModelImplPtr == null
                || tabGroupId == null
                || !containsTabGroup(tabGroupId)) {
            return Tab.INVALID_TAB_ID;
        }
        Tab tab = getLastShownTabForGroup(tabGroupId);
        return tab != null ? tab.getId() : Tab.INVALID_TAB_ID;
    }

    @Override
    public void moveGroupToIndex(TabGroupId tabGroupId, int newIndex) {
        assertOnUiThread();
        if (mNativeTabCollectionTabModelImplPtr == null) return;

        List<Tab> tabs = getTabsInGroup(tabGroupId);
        if (tabs.isEmpty()) return;

        try (ScopedStorageBatch ignored = mBatchFactory.get()) {
            Tab firstTab = tabs.get(0);
            int oldIndex = indexOf(firstTab);

            ObserverList.RewindableIterator<TabGroupObserver> groupObservers =
                    mTabGroupObservers.rewindableIterator();
            while (groupObservers.hasNext()) {
                groupObservers.next().willMoveTabGroup(tabGroupId);
            }

            int finalIndex =
                    TabCollectionTabModelImplJni.get()
                            .moveTabGroupTo(
                                    assertNonNull(mNativeTabCollectionTabModelImplPtr),
                                    tabGroupId,
                                    newIndex);

            if (finalIndex == oldIndex) return;

            invalidateCache();

            ObserverList.RewindableIterator<TabModelObserver> modelObservers =
                    mTabModelObservers.rewindableIterator();
            for (int i = 0; i < tabs.size(); i++) {
                Tab tab = tabs.get(i);
                modelObservers.rewind();
                while (modelObservers.hasNext()) {
                    modelObservers.next().didMoveTab(tab, finalIndex + i, oldIndex + i);
                }
            }

            groupObservers.rewind();
            while (groupObservers.hasNext()) {
                groupObservers.next().onTabGroupMoved(tabGroupId, oldIndex, finalIndex);
            }
        }
    }

    @Override
    public void createSingleTabGroup(Tab tab) {
        assertOnUiThread();
        assert tab.getTabGroupId() == null;

        try (ScopedStorageBatch ignored = mBatchFactory.get()) {
            mergeListOfTabsToGroup(
                    Collections.singletonList(tab), tab, /* notify= */ NOTIFY_IF_NOT_NEW_GROUP);
        }
    }

    @Override
    public void createTabGroupForTabGroupSync(List<Tab> tabs, TabGroupId tabGroupId) {
        if (tabs.isEmpty()) return;

        try (ScopedStorageBatch ignored = mBatchFactory.get()) {
            mergeListOfTabsToGroupInternal(
                    tabs,
                    tabs.get(0),
                    /* notify= */ DONT_NOTIFY,
                    /* indexInGroup= */ null,
                    tabGroupId);
        }
    }

    @Override
    public void mergeListOfTabsToGroup(
            List<Tab> tabs,
            Tab destinationTab,
            @Nullable Integer indexInGroup,
            @TabGroupMergeNotificationType int notify) {
        try (ScopedStorageBatch ignored = mBatchFactory.get()) {
            mergeListOfTabsToGroupInternal(
                    tabs,
                    destinationTab,
                    notify,
                    /* indexInGroup= */ indexInGroup,
                    /* targetTabGroupId= */ null);
        }
    }

    @Override
    public void mergeListOfTabsToExistingGroup(
            List<Tab> tabs,
            TabGroupId destinationGroupId,
            @Nullable Integer indexInGroup,
            @TabGroupMergeNotificationType int notify) {
        if (tabs.isEmpty() || !containsTabGroup(destinationGroupId)) {
            return;
        }

        try (ScopedStorageBatch ignored = mBatchFactory.get()) {
            mergeListOfTabsToGroupInternal(
                    tabs, /* destinationTab= */ null, notify, indexInGroup, destinationGroupId);
        }
    }

    @Override
    public TabUngrouper getTabUngrouper() {
        return mTabUngrouper;
    }

    @Override
    public void performUndoGroupOperation(UndoGroupMetadata undoGroupMetadata) {
        assertOnUiThread();

        try (ScopedStorageBatch ignored = mBatchFactory.get()) {
            performUndoGroupOperationInternal((UndoGroupMetadataImpl) undoGroupMetadata);
        }
    }

    @Override
    public void undoGroupOperationExpired(UndoGroupMetadata undoGroupMetadata) {
        assertOnUiThread();
        if (mNativeTabCollectionTabModelImplPtr == null) return;

        UndoGroupMetadataImpl undoGroupMetadataImpl = (UndoGroupMetadataImpl) undoGroupMetadata;
        for (TabGroupId removedTabGroupId : undoGroupMetadataImpl.removedTabGroupIds) {
            closeDetachedTabGroup(removedTabGroupId);
        }
    }

    @Override
    public Set<TabGroupId> getAllTabGroupIds() {
        assertOnUiThread();
        if (mNativeTabCollectionTabModelImplPtr == null) return Collections.emptySet();
        return new ArraySet<>(
                TabCollectionTabModelImplJni.get()
                        .getAllTabGroupIds(mNativeTabCollectionTabModelImplPtr));
    }

    @Override
    public boolean isTabStateInitialized() {
        return mModelDelegate.isTabStateInitialized();
    }

    @Override
    public boolean isTabGroupHiding(@Nullable TabGroupId tabGroupId) {
        assertOnUiThread();
        if (tabGroupId == null) return false;

        return mHidingTabGroups.contains(tabGroupId);
    }

    @Override
    public LazyOneshotSupplier<Set<TabGroupId>> getLazyAllTabGroupIds(
            List<Tab> tabsToExclude, boolean includePendingClosures) {
        assertOnUiThread();
        if (mNativeTabCollectionTabModelImplPtr == null) {
            return LazyOneshotSupplier.fromValue(Collections.emptySet());
        }

        if (!includePendingClosures && tabsToExclude.isEmpty()) {
            return LazyOneshotSupplier.fromSupplier(() -> getAllTabGroupIds());
        }

        // TODO(crbug.com/428692223): A dedicated JNI method for the !includePendingClosures case
        // would likely perform better as the tabs could be iterated over only a single time.
        Supplier<Set<TabGroupId>> supplier =
                () -> {
                    Set<TabGroupId> tabGroupIds = new ArraySet<>();
                    TabList tabList = includePendingClosures ? getComprehensiveModel() : this;
                    for (Tab tab : tabList) {
                        if (tabsToExclude.contains(tab)) continue;
                        TabGroupId tabGroupId = tab.getTabGroupId();
                        if (tabGroupId != null) {
                            tabGroupIds.add(tabGroupId);
                        }
                    }
                    return tabGroupIds;
                };
        return LazyOneshotSupplier.fromSupplier(supplier);
    }

    @Override
    public String getTabGroupTitle(TabGroupId tabGroupId) {
        assertOnUiThread();
        if (mNativeTabCollectionTabModelImplPtr == null) {
            return UNSET_TAB_GROUP_TITLE;
        }
        return TabCollectionTabModelImplJni.get()
                .getTabGroupTitle(mNativeTabCollectionTabModelImplPtr, tabGroupId);
    }

    @Override
    public void setTabGroupTitle(TabGroupId tabGroupId, String title) {
        assertOnUiThread();
        updateTabGroupVisualData(
                tabGroupId,
                title,
                /* colorId= */ null,
                /* isCollapsed= */ null,
                /* animate= */ false);
    }

    @Override
    public void deleteTabGroupTitle(TabGroupId tabGroupId) {
        if (!containsTabGroup(tabGroupId)) return;
        setTabGroupTitle(tabGroupId, UNSET_TAB_GROUP_TITLE);
    }

    @Override
    public int getTabGroupColor(TabGroupId tabGroupId) {
        assertOnUiThread();
        if (mNativeTabCollectionTabModelImplPtr == null) return TabGroupColorUtils.INVALID_COLOR_ID;
        return TabCollectionTabModelImplJni.get()
                .getTabGroupColor(mNativeTabCollectionTabModelImplPtr, tabGroupId);
    }

    @Override
    public @TabGroupColorId int getTabGroupColorWithFallback(TabGroupId tabGroupId) {
        int color = getTabGroupColor(tabGroupId);
        return color == TabGroupColorUtils.INVALID_COLOR_ID ? TabGroupColorId.GREY : color;
    }

    @Override
    public void setTabGroupColor(TabGroupId tabGroupId, @TabGroupColorId int color) {
        assertOnUiThread();
        updateTabGroupVisualData(
                tabGroupId,
                /* title= */ null,
                color,
                /* isCollapsed= */ null,
                /* animate= */ false);
    }

    @Override
    public boolean getTabGroupCollapsed(TabGroupId tabGroupId) {
        assertOnUiThread();
        if (mNativeTabCollectionTabModelImplPtr == null) return false;
        return TabCollectionTabModelImplJni.get()
                .getTabGroupCollapsed(mNativeTabCollectionTabModelImplPtr, tabGroupId);
    }

    @Override
    public void setTabGroupCollapsed(TabGroupId tabGroupId, boolean isCollapsed, boolean animate) {
        assertOnUiThread();
        updateTabGroupVisualData(
                tabGroupId, /* title= */ null, /* colorId= */ null, isCollapsed, animate);
    }

    @Override
    public void moveTabOutOfGroupInDirection(@TabId int sourceTabId, boolean trailing) {
        assertOnUiThread();

        try (ScopedStorageBatch ignored = mBatchFactory.get()) {
            moveTabOutOfGroupInDirectionInternal(sourceTabId, trailing);
        }
    }

    @Override
    public @Nullable SplitTabId createSplit(List<Tab> tabs, SplitTabVisualData visualData) {
        assertOnUiThread();
        if (mNativeTabCollectionTabModelImplPtr == null) return null;

        if (!SplitViewEnabledFn.isEnabled()) return null;

        if (tabs.size() != 2 || tabs.get(0) == tabs.get(1)) return null;

        for (var tab : tabs) {
            if (mTabIdToTabs.get(tab.getId()) != tab) return null;

            if (tab.getSplitTabId() != null) return null;

            // TODO(crbug.com/585322252): Support creating a Split View with pinned or grouped tabs.
            if (tab.getIsPinned() || tab.getTabGroupId() != null) return null;
        }

        try (ScopedStorageBatch ignored = mBatchFactory.get()) {
            commitPendingClosures(/* notifyIfEmpty= */ false);

            // Record the second tab's position so that we can notify didMoveTab() for it later,
            // if needed.
            //
            // We don't need to notify didMoveTab() for the first tab because
            // TabStripCollection::CreateSplit inserts the SplitTabCollection at the first tab's
            // position and moves the second tab immediately after it.
            //
            // If the second tab is after the first tab, only the second tab will be relocated
            // relative to other tabs, and we don't need to notify didMoveTab() for the first tab.
            //
            // If the second tab is before the first tab, the first tab's index only shifts left
            // by 1 as a passive result of the second tab moving past it. This is the same as
            // moving the second tab using moveTab(), where we don't notify didMoveTab() for the
            // first tab. Therefore, we also don't need to notify didMoveTab() for the first tab
            // for creating a Split View.
            Tab secondTab = tabs.get(1);
            int oldSecondTabIndex = indexOf(secondTab);

            SplitTabId splitTabId = SplitTabId.generateNew();
            TabCollectionTabModelImplJni.get()
                    .createSplit(
                            assertNonNull(mNativeTabCollectionTabModelImplPtr),
                            splitTabId,
                            tabs,
                            visualData);
            invalidateCache();

            if (supportsPendingClosures()) {
                mPendingTabClosureManager.resetState();
            }

            // Update foreground tabs before notifying TabModelObservers and TabObservers so
            // observers see the updated foreground tabs state.
            mForegroundTabs.updateNow(mForegroundTabs.getActiveTab());

            // Notify didMoveTab() if the secondTab changed position.
            //
            // We should invoke didMoveTab() before onSplitTabAdded() to accurately reflect how a
            // Split View is created: move the second tab first if necessary, then create a Split
            // View. This invocation order also matches that on Windows/Mac/Linux.
            int newSecondTabIndex = indexOf(secondTab);
            if (newSecondTabIndex != oldSecondTabIndex) {
                for (TabModelObserver obs : mTabModelObservers) {
                    obs.didMoveTab(secondTab, newSecondTabIndex, oldSecondTabIndex);
                }
            }

            // Notify TabModelObserver before TabObserver to match Windows/Mac/Linux behavior.
            List<Tab> splitTabs = List.copyOf(tabs);
            for (TabModelObserver obs : mTabModelObservers) {
                obs.onSplitTabAdded(splitTabId, splitTabs, visualData);
            }
            for (Tab tab : splitTabs) {
                tab.onSplitTabIdChanged(splitTabId);
            }

            return splitTabId;
        }
    }

    @Override
    public void unsplit(SplitTabId splitTabId) {
        assertOnUiThread();
        if (mNativeTabCollectionTabModelImplPtr == null) return;

        try (ScopedStorageBatch ignored = mBatchFactory.get()) {
            // Unsplitting moves the child tabs into the parent collection in place without adding,
            // removing, or reordering tabs in the flat tab list. So we don't need
            // commitPendingClosures(), invalidateCache(), or mPendingTabClosureManager.resetState()
            // here.
            SplitTabData removedSplitTabData =
                    TabCollectionTabModelImplJni.get()
                            .unsplit(mNativeTabCollectionTabModelImplPtr, splitTabId);
            if (removedSplitTabData == null) return;

            // Update foreground tabs before notifying TabModelObservers and TabObservers so
            // observers see the updated foreground tabs state.
            mForegroundTabs.updateNow(mForegroundTabs.getActiveTab());
            notifySplitTabRemoved(removedSplitTabData);
        }
    }

    @Override
    public void updateTabInSplit(Tab tabInSplit, Tab tabToMove, @SplitUpdateType int updateType) {
        // TODO(crbug.com/585321774): Implement this.
    }

    @Override
    public void reverseSplit(SplitTabId splitTabId) {
        assertOnUiThread();
        if (mNativeTabCollectionTabModelImplPtr == null) return;

        try (ScopedStorageBatch ignored = mBatchFactory.get()) {
            commitPendingClosures(/* notifyIfEmpty= */ false);

            List<Tab> prevTabs = assumeNonNull(getSplitTabData(splitTabId)).tabs;
            assert prevTabs.size() == 2;

            // Record the first tab's position so that we can notify didMoveTab() for it later.
            // We don't need to notify didMoveTab() for the second tab because
            // TabStripCollection::ReverseSplit() moves the first tab past the second tab, so the
            // second tab's index only shifts left by 1 passively (just like in moveTab()).
            Tab prevFirstTab = prevTabs.get(0);
            int prevFirstTabIndex = indexOf(prevFirstTab);

            List<Tab> newTabs =
                    Collections.unmodifiableList(
                            TabCollectionTabModelImplJni.get()
                                    .reverseSplit(
                                            assertNonNull(mNativeTabCollectionTabModelImplPtr),
                                            splitTabId));
            invalidateCache();
            if (supportsPendingClosures()) mPendingTabClosureManager.resetState();

            int newIndexForPrevFirstTab = indexOf(prevFirstTab);

            // Update foreground tabs before notifying TabModelObservers so observers see the
            // updated foreground tabs state.
            mForegroundTabs.updateNow(mForegroundTabs.getActiveTab());

            // Notify didMoveTab() for the previous first tab.
            //
            // We should invoke didMoveTab() before onSplitTabContentsChanged() to accurately
            // reflect how a Split View is reversed: move the first tab past the second tab. This
            // invocation order also matches that on Windows/Mac/Linux.
            for (TabModelObserver obs : mTabModelObservers) {
                obs.didMoveTab(prevFirstTab, newIndexForPrevFirstTab, prevFirstTabIndex);
            }

            // TODO(crbug.com/585322252): Notify TabGroupObserver#didMoveWithinGroup() once
            // reversing a grouped Split View is supported.
            for (TabModelObserver obs : mTabModelObservers) {
                obs.onSplitTabContentsChanged(splitTabId, prevTabs, newTabs);
            }
        }
    }

    @Override
    public void setSplitTabVisualData(SplitTabId splitTabId, SplitTabVisualData visualData) {
        assertOnUiThread();
        if (mNativeTabCollectionTabModelImplPtr == null) return;

        // Updating visual data does not add, remove, or reorder tabs in the flat tab list. Because
        // mTabsList only caches the flat ordered List<Tab> (and PendingTabClosureManager only
        // tracks that flat list), commitPendingClosures(), invalidateCache(), and
        // mPendingTabClosureManager.resetState() are intentionally omitted here.
        SplitTabVisualData oldVisualData =
                TabCollectionTabModelImplJni.get()
                        .setSplitTabVisualData(
                                mNativeTabCollectionTabModelImplPtr, splitTabId, visualData);
        if (oldVisualData == null) return;

        for (TabModelObserver obs : mTabModelObservers) {
            obs.onSplitTabVisualsChanged(splitTabId, oldVisualData, visualData);
        }
        // TODO(crbug.com/585323218): Persist updated split visual data in
        // ModelTrackingOrchestrator via saveStructureSnapshot(), skipping intermediate updates
        // during drag-resizing (only persist when a drag ends).
    }

    @Override
    public @Nullable SplitTabData getSplitTabData(SplitTabId splitTabId) {
        assertOnUiThread();
        return mNativeTabCollectionTabModelImplPtr == null
                ? null
                : TabCollectionTabModelImplJni.get()
                        .getSplitTabData(mNativeTabCollectionTabModelImplPtr, splitTabId);
    }

    @Override
    public Set<SplitTabId> listSplits() {
        assertOnUiThread();
        return mNativeTabCollectionTabModelImplPtr == null
                ? Collections.emptySet()
                : Set.copyOf(
                        TabCollectionTabModelImplJni.get()
                                .listSplits(mNativeTabCollectionTabModelImplPtr));
    }

    protected void maybeAssertTabHasWebContents(Tab tab) {
        if (mTabModelType == TabModelType.STANDARD
                && ChromeFeatures.LoadAllTabsAtStartup.isEnabled()) {
            assert tab.getWebContents() != null
                    : "WebContents must be created before adding to a standard tab model if load"
                            + " all tabs at startup is enabled.";
        } else if (TabModel.isDormantTabModel(mTabModelType)) {
            assert tab.getWebContents() == null
                    : "Dormant tab models (archived or headless) must never have WebContents"
                            + " attached.";
            assert tab.getTabModelType() == mTabModelType
                    : "Tab model type mismatch: tab="
                            + tab.getTabModelType()
                            + ", model="
                            + mTabModelType;
        }
    }

    private void addTabInternal(
            Tab tab, int index, @TabLaunchType int type, @TabCreationState int creationState) {
        commitPendingClosures(/* notifyIfEmpty= */ false);
        assert mTabIdToTabs.indexOfKey(tab.getId()) < 0
                : "Attempting to add a duplicate tab id=" + tab.getId();
        if (tab.isOffTheRecord() != isOffTheRecord()) {
            throw new IllegalStateException("Attempting to open a tab in the wrong model.");
        }
        if (mNativeTabCollectionTabModelImplPtr == null) {
            assert false : "Trying to add a tab to a destroyed TabCollectionTabModelImpl.";
            return;
        }
        maybeAssertTabHasWebContents(tab);

        ObserverList.RewindableIterator<TabModelObserver> observers =
                mTabModelObservers.rewindableIterator();
        while (observers.hasNext()) {
            observers.next().willAddTab(tab, type);
        }

        boolean hasAnyTabs = mForegroundTabs.getActiveTab() != null;
        boolean selectTab =
                mOrderController.willOpenInForeground(type, isIncognito())
                        || (!hasAnyTabs && type == TabLaunchType.FROM_LONGPRESS_BACKGROUND);
        index = mOrderController.determineInsertionIndex(type, index, tab);

        boolean shouldSelectBackgroundTab = !isActiveModel() && !hasAnyTabs && !selectTab;
        if (shouldSelectBackgroundTab) {
            mForegroundTabs.willUpdate(tab);
        }

        // TODO(crbug.com/437141942): Update the list of undoable tabs instead of
        // committing it.
        commitPendingClosures(/* notifyIfEmpty= */ false);

        Tab parentTab = getTabById(tab.getParentId());
        boolean groupWithParent = shouldGroupWithParent(tab, parentTab);
        if (groupWithParent) {
            assumeNonNull(parentTab);
            if (parentTab.getTabGroupId() == null) {
                createSingleTabGroup(parentTab);
                RecordUserAction.record("TabGroup.Created.OpenInNewTab");
            }
            tab.setTabGroupId(parentTab.getTabGroupId());
        }

        TabGroupId tabGroupId = tab.getTabGroupId();
        assert !(tabGroupId != null && tab.getIsPinned())
                : "Pinned and grouped states are mutually exclusive.";

        boolean createNewGroup = tabGroupId != null && !containsTabGroup(tabGroupId);
        if (createNewGroup) {
            assumeNonNull(tabGroupId);
            TabGroupVisualDataStore.migrateToTokenKeyedStorage(
                    getProfile(), tab.getRootId(), tabGroupId);
            createDetachedTabGroup(tabGroupId);
        }
        // When migrating to tab collections we cease the use of root id. After reading any
        // necessary data to restore a tab group's metadata we no longer need the root id and can
        // reset it to the tab's id.
        tab.setRootId(tab.getId());

        if (tab.hasParentCollection()) {
            throw buildAlreadyInParentCollectionException(
                    tab, "addTab(type=" + type + ", creationState=" + creationState + ")");
        }
        int finalIndex =
                TabCollectionTabModelImplJni.get()
                        .addTabRecursive(
                                assertNonNull(mNativeTabCollectionTabModelImplPtr),
                                tab,
                                index,
                                tabGroupId,
                                createNewGroup,
                                tab.getIsPinned());
        updateCacheOnAddTab(tab, finalIndex);

        // When adding the first background tab make sure to select it.
        if (shouldSelectBackgroundTab) {
            mForegroundTabs.updateNow(tab);
        }

        tab.onAddedToTabModel(mForegroundTabs.getActiveTabSupplier(), this::isTabMultiSelected);
        mTabIdToTabs.put(tab.getId(), tab);
        mTabCountSupplier.set(getCount());

        if (tabGroupId != null && getTabCountForGroup(tabGroupId) == 1) {
            setLastShownTabForGroup(tabGroupId, tab);
        }

        if (supportsPendingClosures()) {
            mPendingTabClosureManager.notifyTabAdded(tab, finalIndex);
        }

        tabAddedToModel(tab);
        observers.rewind();
        while (observers.hasNext()) {
            observers.next().didAddTab(tab, type, creationState, selectTab);
        }
        if (groupWithParent) {
            // Wait until after didAddTab before notifying observers so the tabs are present in the
            // collection.
            for (TabGroupObserver observer : mTabGroupObservers) {
                observer.didMergeTabToGroup(tab, /* isDestinationTab= */ false);
            }
        }

        if (selectTab) setIndex(finalIndex, TabSelectionType.FROM_NEW);
    }

    // TODO(crbug.com/585383608): Remove once double-insertion crashes are resolved.
    private IllegalStateException buildAlreadyInParentCollectionException(Tab tab, String caller) {
        boolean inSameModel = mTabIdToTabs.indexOfKey(tab.getId()) >= 0;
        boolean sameInstance = mTabIdToTabs.get(tab.getId()) == tab;
        TabModel otherModel = mModelDelegate.getModel(!isIncognito());
        boolean inOtherModel = otherModel.getTabById(tab.getId()) == tab;
        String isDetached;
        try {
            isDetached = String.valueOf(tab.isDetachedFromActivity());
        } catch (AssertionError e) {
            isDetached = "assertError";
        }
        return new IllegalStateException(
                "Tab already has a parent collection before addTabRecursive: caller="
                        + caller
                        + ", inSameModel="
                        + inSameModel
                        + ", sameInstance="
                        + sameInstance
                        + ", inOtherModel="
                        + inOtherModel
                        + ", hasAsyncTabParams="
                        + mAsyncTabParamsManager.hasParamsForTabId(tab.getId())
                        + ", tabLaunchType="
                        + tab.getLaunchType()
                        + ", modelType="
                        + mTabModelType
                        + ", tabModelType="
                        + tab.getTabModelType()
                        + ", isOffTheRecord="
                        + isOffTheRecord()
                        + ", isClosing="
                        + tab.isClosing()
                        + ", isDetached="
                        + isDetached
                        + ", isReparenting="
                        + mModelDelegate.isReparentingInProgress()
                        + ", isInitComplete="
                        + mInitializationComplete);
    }

    private void performUndoGroupOperationInternal(UndoGroupMetadataImpl undoGroupMetadata) {
        if (mNativeTabCollectionTabModelImplPtr == null) return;

        TabGroupId tabGroupId = undoGroupMetadata.getTabGroupId();
        // Suppress interim layout updates while tabs are moved out of the dissolving group.
        if (undoGroupMetadata.didCreateNewGroup) {
            notifyWillRemoveTabGroup(tabGroupId);
        }

        // Move each of the merged tabs back to their original state in reverse order. If the
        // destination tab was moved it will be moved last.
        List<UndoGroupTabData> mergedTabs = undoGroupMetadata.mergedTabsData;
        for (int i = mergedTabs.size() - 1; i >= 0; i--) {
            UndoGroupTabData undoTabData = mergedTabs.get(i);
            Tab mergedTab = undoTabData.tab;
            TabGroupId originalTabGroupId = undoTabData.originalTabGroupId;
            boolean wasSingleOrRestoredGroup = !containsTabGroup(originalTabGroupId);
            moveTabInternal(
                    mergedTab,
                    indexOf(mergedTab),
                    undoTabData.originalIndex,
                    originalTabGroupId,
                    undoTabData.originalIsPinned,
                    wasSingleOrRestoredGroup);
            // Restore the tab group information in case it was deleted or otherwise lost.
            if (wasSingleOrRestoredGroup && originalTabGroupId != null) {
                restoreTabGroupVisualData(originalTabGroupId);
            }
        }

        // If the destination tab adopted the metadata of an existing tab group, move the adopted
        // tab group back to its original position.
        if (undoGroupMetadata.adoptedTabGroupOriginalIndex != INVALID_TAB_INDEX) {
            moveGroupToIndex(tabGroupId, undoGroupMetadata.adoptedTabGroupOriginalIndex);
        }

        // Reset or delete the state of the undone group.
        if (undoGroupMetadata.adoptedTabGroupTitle) {
            deleteTabGroupTitle(tabGroupId);
        }
        if (undoGroupMetadata.didCreateNewGroup) {
            closeDetachedTabGroup(tabGroupId);
        } else if (undoGroupMetadata.wasDestinationTabGroupCollapsed) {
            setTabGroupCollapsed(tabGroupId, /* isCollapsed= */ true);
        }
    }

    private @Nullable TabGroupId addTabsToGroupInternal(
            @Nullable TabGroupId tabGroupId, List<Tab> tabs) {
        if (tabs.isEmpty()) return null;

        // In this method we explicitly use ungroup() before grouping to protect any collaborations
        // from being destroyed.

        // Case 1: Create a new group.
        if (tabGroupId == null) {
            ungroup(tabs);
            Tab destinationTab = tabs.get(0);
            mergeListOfTabsToGroup(tabs, destinationTab, /* notify= */ DONT_NOTIFY);
            return destinationTab.getTabGroupId();
        }

        // Case 2: Add tabs to an existing group.
        List<Tab> tabsInGroup = getTabsInGroup(tabGroupId);
        if (tabsInGroup.isEmpty()) return null;

        List<Tab> tabsToUngroup = new ArrayList<>();
        for (Tab tab : tabs) {
            if (!tabsInGroup.contains(tab)) {
                tabsToUngroup.add(tab);
            }
        }
        ungroup(tabsToUngroup);
        mergeListOfTabsToGroup(tabs, tabsInGroup.get(0), /* notify= */ DONT_NOTIFY);
        return tabGroupId;
    }

    private boolean closeTabsInternal(TabClosureParams params) {
        boolean allowUndo = !params.uponExit && params.allowUndo && supportsPendingClosures();
        // Under the undoable closure rework, undoable closures are finalized immediately rather
        // than kept pending.
        boolean finalizeUndoableClosure =
                allowUndo && ChromeFeatureList.sUndoableTabClosureRework.isEnabled();
        boolean isPendingClosure = allowUndo && !finalizeUndoableClosure;

        if (!allowUndo) {
            // The undo stacks assumes that previous actions in the stack are undoable. If an entry
            // is not undoable then the reversal of the operations may fail or yield an invalid
            // state. Commit the rest of the closures now to ensure that doesn't occur.
            commitPendingClosures(/* notifyIfEmpty= */ false);
        }

        if (mNativeTabCollectionTabModelImplPtr == null) return false;

        boolean canHideTabGroups = params.hideTabGroups && canHideTabGroups();

        final List<Tab> tabsToClose;
        if (params.isAllTabs) {
            tabsToClose = new ArrayList<>(getAllTabs());
            if (canHideTabGroups) {
                mHidingTabGroups.addAll(listTabGroups());
            }
        } else {
            tabsToClose = new ArrayList<>(assumeNonNull(params.tabs));
            if (canHideTabGroups) {
                Set<Tab> closingTabIds = new ArraySet<>(tabsToClose);
                for (TabGroupId tabGroupId : listTabGroups()) {
                    if (closingTabIds.containsAll(getTabsInGroup(tabGroupId))) {
                        mHidingTabGroups.add(tabGroupId);
                    }
                }
            }
        }

        tabsToClose.removeIf(
                tab -> {
                    if (mTabIdToTabs.indexOfKey(tab.getId()) < 0) {
                        assert false : "Attempting to close a tab that is not in the TabModel.";
                        return true;
                    } else if (tab.isClosing()) {
                        assert false : "Attempting to close a tab that is already closing.";
                        return true;
                    }
                    return false;
                });
        if (tabsToClose.isEmpty()) return false;

        if (finalizeUndoableClosure && !params.isAllTabs && tabsToClose.size() > 1) {
            // Report and save the closure in model order regardless of the order of the request.
            Set<Tab> tabsToCloseSet = new ArraySet<>(tabsToClose);
            tabsToClose.clear();
            for (Tab tab : getAllTabs()) {
                if (tabsToCloseSet.contains(tab)) {
                    tabsToClose.add(tab);
                }
            }
        }

        addToClosingTabsCount(tabsToClose.size());

        for (Tab tab : tabsToClose) {
            tab.setClosing(true);
        }

        // TODO(crbug.com/381471263): Simplify tab closing related observer calls. The intent is for
        // there to be a single event for each stage of tab closing regardless of how many tabs were
        // closed together.
        List<TabGroupId> closingTabGroupIds =
                maybeSendCloseTabGroupEvent(
                        tabsToClose, /* committing= */ false, /* removeHidingGroups= */ false);
        ObserverList.RewindableIterator<TabModelObserver> observers =
                mTabModelObservers.rewindableIterator();

        boolean isClosingAllTabs = tabsToClose.size() == getCount();

        observers.rewind();
        while (observers.hasNext()) {
            observers.next().willCloseTabs(tabsToClose, isClosingAllTabs, allowUndo);
        }

        if (!isPendingClosure) {
            // Keep closing groups marked as hiding until after didRemoveTabGroup so observers can
            // still tell the group was hidden.
            notifyOnFinishingMultipleTabClosure(
                    tabsToClose,
                    params.saveToTabRestoreService,
                    params.tabClosingSource,
                    params.undoCallback,
                    params.isAllTabs,
                    finalizeUndoableClosure,
                    /* removeHidingGroups= */ false);
        }

        @TabSelectionType
        int selectionType =
                params.uponExit ? TabSelectionType.FROM_EXIT : TabSelectionType.FROM_CLOSE;
        removeTabsAndSelectNext(
                tabsToClose,
                params.recommendedNextTab,
                selectionType,
                isPendingClosure,
                params.tabCloseType,
                DetachReason.DELETE);

        for (Tab tab : tabsToClose) {
            observers.rewind();
            while (observers.hasNext()) {
                observers.next().didRemoveTabForClosure(tab);
            }
        }

        if (isPendingClosure) {
            assumeNonNull(mPendingTabClosureManager);
            mPendingTabClosureManager.addTabClosureEvent(
                    tabsToClose, params.undoCallback, params.tabClosingSource);

            boolean isAllTabs = params.tabCloseType == TabCloseType.ALL;
            observers.rewind();
            while (observers.hasNext()) {
                observers.next().onTabClosePending(tabsToClose, isAllTabs, params.tabClosingSource);
            }
        } else {
            boolean deferThumbnailDeletion = false;
            if (finalizeUndoableClosure) {
                @TabId int[] closingTabIds = new int[tabsToClose.size()];
                for (int i = 0; i < tabsToClose.size(); i++) {
                    closingTabIds[i] = tabsToClose.get(i).getId();
                }
                Runnable cleanupThumbnails = () -> removeTabThumbnails(closingTabIds);
                // Wait until didRemoveTabForClosure updates model and dialog visibility, and
                // dispatch before finalizeTabClosure destroys the tabs.
                deferThumbnailDeletion =
                        UndoBarCallbackHost.dispatchPendingClosure(this, cleanupThumbnails);
            }
            for (Tab tab : tabsToClose) {
                finalizeTabClosure(
                        tab,
                        finalizeUndoableClosure,
                        params.tabClosingSource,
                        deferThumbnailDeletion);
            }
        }

        for (TabGroupId tabGroupId : closingTabGroupIds) {
            for (TabGroupObserver obs : mTabGroupObservers) {
                obs.didRemoveTabGroup(tabGroupId, DidRemoveTabGroupReason.CLOSE);
            }
        }

        if (!isPendingClosure) {
            for (TabGroupId tabGroupId : closingTabGroupIds) {
                mHidingTabGroups.remove(tabGroupId);
            }
        }

        return true;
    }

    private void setIndexInternal(int i, @TabSelectionType int type) {
        // TODO(crbug.com/425344200): Prevent passing negative indices.
        if (isArchivedTabModel()) return;
        if (mNativeTabCollectionTabModelImplPtr == null) return;

        // Batch service binding updates for the tabs becoming active and inactive. The activeness
        // change usually causes visibility changes, which updates service bindings of subframes at
        // the same time.
        try (ScopedServiceBindingBatch scope = ScopedServiceBindingBatch.scoped()) {
            // When activating a tab in this model it should become the active model.
            if (!isActiveModel()) mModelDelegate.selectModel(isIncognito());

            Tab oldActiveTab = mForegroundTabs.getActiveTab();
            int lastId = (oldActiveTab == null) ? Tab.INVALID_TAB_ID : oldActiveTab.getId();

            int currentTabCount = getCount();
            final Tab newSelectedTab;
            if (currentTabCount == 0) {
                newSelectedTab = null;
            } else {
                newSelectedTab = getTabAt(MathUtils.clamp(i, 0, currentTabCount - 1));
            }

            mForegroundTabs.willUpdate(newSelectedTab);
            mModelDelegate.requestToShowTab(newSelectedTab, type);
            @ForegroundTabs.UpdateResult
            int updateResult = mForegroundTabs.updateNow(newSelectedTab);

            if (newSelectedTab != null) {
                TabGroupId tabGroupId = newSelectedTab.getTabGroupId();
                boolean isInGroup = tabGroupId != null;
                if (isInGroup) {
                    assumeNonNull(tabGroupId);
                    setLastShownTabForGroup(tabGroupId, newSelectedTab);
                    if (getTabGroupCollapsed(tabGroupId)) {
                        setTabGroupCollapsed(tabGroupId, /* isCollapsed= */ false);
                    }
                }
                if (isInGroup) {
                    RecordUserAction.record("TabGroups.SelectedTabInTabGroup.All");
                } else {
                    RecordUserAction.record("TabGroups.SelectedTabNotInTabGroup.All");
                }

                for (TabModelObserver obs : mTabModelObservers) {
                    obs.didSelectTab(newSelectedTab, type, lastId);
                    // Required, otherwise the previously active tab will have MULTISELECTED as its
                    // VisualState.
                    obs.onTabsSelectionChanged();
                }

                boolean wasAlreadySelected =
                        (newSelectedTab.getId() == lastId && lastId != Tab.INVALID_TAB_ID);
                if (!wasAlreadySelected && type == TabSelectionType.FROM_USER) {
                    RecordUserAction.record("MobileTabSwitched");
                    if (isInGroup) {
                        RecordUserAction.record("TabGroups.SelectedTabInTabGroup.User");
                    } else {
                        RecordUserAction.record("TabGroups.SelectedTabNotInTabGroup.User");
                    }
                }
            } else if (updateResult == ForegroundTabs.UpdateResult.MULTI_SELECTION_CLEARED) {
                notifyTabsSelectionChanged();
            }
        }
    }

    private void openMostRecentlyClosedEntryInternal() {
        if (supportsPendingClosures() && mPendingTabClosureManager.openMostRecentlyClosedEntry()) {
            return;
        }

        mModelDelegate.openMostRecentlyClosedEntry(this);
        Tab activeTab = mForegroundTabs.getActiveTab();
        if (activeTab == null) {
            setIndex(0, TabSelectionType.FROM_NEW);
        }
    }

    private void applyUndoSelection(
            int[] restoredIds, UndoClosureSnapshot snapshot, boolean reselect) {
        @Nullable Tab firstRestoredTab = null;
        for (int i = 0; i < restoredIds.length; i++) {
            @TabId int restoredId = restoredIds[i];
            if (restoredId == Tab.INVALID_TAB_ID) continue;
            Tab restoredTab = getTabById(restoredId);
            if (restoredTab == null) continue;

            if (firstRestoredTab == null) firstRestoredTab = restoredTab;
            if (reselect && snapshot.tabs.get(i).wasSelected) {
                setIndex(indexOf(restoredTab), TabSelectionType.FROM_UNDO);
                return;
            }
        }

        // The fallback picks the first restored tab in snapshot.tabs order.
        if (isActiveModel() && index() == TabList.INVALID_TAB_INDEX && firstRestoredTab != null) {
            setIndex(indexOf(firstRestoredTab), TabSelectionType.FROM_UNDO);
        }
    }

    private static int[] createInvalidTabIds(int count) {
        int[] tabIds = new int[count];
        Arrays.fill(tabIds, Tab.INVALID_TAB_ID);
        return tabIds;
    }

    private void moveTabOutOfGroupInDirectionInternal(@TabId int sourceTabId, boolean trailing) {
        Tab sourceTab = getTabById(sourceTabId);
        if (sourceTab == null) return;

        TabGroupId oldTabGroupId = sourceTab.getTabGroupId();
        if (oldTabGroupId == null) return;

        List<Tab> tabsInGroup = getTabsInGroup(oldTabGroupId);
        assert tabsInGroup.size() > 0;
        final int approximateIndex;
        if (trailing) {
            approximateIndex = indexOf(tabsInGroup.get(tabsInGroup.size() - 1));
        } else {
            approximateIndex = indexOf(tabsInGroup.get(0));
        }
        moveTabInternal(
                sourceTab,
                indexOf(sourceTab),
                approximateIndex,
                /* newTabGroupId= */ null,
                /* isPinned= */ false,
                /* isDestinationTab= */ false);

        if (detachedTabGroupExists(oldTabGroupId)) {
            closeDetachedTabGroup(oldTabGroupId);
        }
    }

    // Internal methods.

    private boolean isArchivedTabModel() {
        return mTabModelType == TabModelType.ARCHIVED;
    }

    /**
     * Commits every pending closure and notifies {@link TabModelObserver#allTabsClosureCommitted}
     * if there was anything to commit or {@code notifyIfEmpty} is true. Internal operations must
     * pass {@code false} for {@code notifyIfEmpty} so they do not dismiss active undo affordances
     * when nothing is pending.
     *
     * @param notifyIfEmpty Whether to notify {@link TabModelObserver#allTabsClosureCommitted} even
     *     when no closures are pending.
     */
    private void commitPendingClosures(boolean notifyIfEmpty) {
        if (!supportsPendingClosures()) return;
        if (mPendingTabClosureManager.hasPendingClosures()) {
            mPendingTabClosureManager.commitAllTabClosures();
        } else if (!notifyIfEmpty) {
            return;
        }
        for (TabModelObserver obs : mTabModelObservers) {
            obs.allTabsClosureCommitted(isIncognito());
        }
    }

    private boolean shouldGroupWithParent(Tab tab, @Nullable Tab parentTab) {
        if (parentTab == null) return false;

        @TabLaunchType int tabLaunchType = tab.getLaunchType();
        boolean shouldGroupWithParentForTabListInterface =
                tabLaunchType == TabLaunchType.FROM_TAB_LIST_INTERFACE
                        && parentTab.getTabGroupId() != null;

        return mModelDelegate.isTabStateInitialized()
                && (TabLaunchTypeUtils.shouldLaunchAsGroupedTab(tabLaunchType)
                        || shouldGroupWithParentForTabListInterface);
    }

    private void removeTabThumbnails(@TabId int[] tabIds) {
        TabContentManager tabContentManager = mTabContentManager;
        if (tabContentManager == null) return;
        for (@TabId int tabId : tabIds) {
            tabContentManager.removeTabThumbnail(tabId);
        }
    }

    private void remapOrRemoveRestoredThumbnails(
            UndoClosureSnapshot snapshot, @TabId int[] restoredIds) {
        TabContentManager tabContentManager = mTabContentManager;
        if (tabContentManager == null) return;
        assert restoredIds.length == snapshot.tabs.size();
        for (int i = 0; i < snapshot.tabs.size(); i++) {
            @TabId int oldTabId = snapshot.tabs.get(i).id;
            @TabId int newTabId = restoredIds[i];
            if (newTabId != Tab.INVALID_TAB_ID) {
                tabContentManager.remapTabThumbnail(oldTabId, newTabId);
            } else {
                tabContentManager.removeTabThumbnail(oldTabId);
            }
        }
    }

    private void finalizeTabClosure(
            Tab tab,
            boolean notifyTabClosureCommitted,
            @TabClosingSource int closingSource,
            boolean deferThumbnailDeletion) {
        decrementClosingTabsCount();
        if (!deferThumbnailDeletion && mTabContentManager != null) {
            mTabContentManager.removeTabThumbnail(tab.getId());
        }

        ObserverList.RewindableIterator<TabModelObserver> observers =
                mTabModelObservers.rewindableIterator();
        while (observers.hasNext()) {
            observers.next().onFinishingTabClosure(tab, closingSource);
        }

        if (notifyTabClosureCommitted) {
            observers.rewind();
            while (observers.hasNext()) {
                observers.next().tabClosureCommitted(tab);
            }
        }

        // Destroy the native tab after the observer notifications have fired, otherwise they risk a
        // use after free or null dereference.
        tab.destroy();
    }

    private boolean canHideTabGroups() {
        Profile profile = getProfile();
        if (profile == null || !profile.isNativeInitialized()) return false;

        return !isIncognito() && TabGroupSyncFeatures.isTabGroupSyncEnabled(profile);
    }

    private void notifyTabsSelectionChanged() {
        for (TabModelObserver obs : mTabModelObservers) {
            obs.onTabsSelectionChanged();
        }
    }

    /**
     * Silently clears {@link #mMultiSelectedTabs} if {@code tab} is not in it.
     *
     * @param tab The tab to check for membership in {@link #mMultiSelectedTabs}.
     * @return Whether {@link #mMultiSelectedTabs} was cleared.
     */
    private boolean clearMultiSelectionUnlessContains(@Nullable Tab tab) {
        if (mMultiSelectedTabs.isEmpty()) return false;
        if (tab != null && mMultiSelectedTabs.contains(tab.getId())) return false;

        clearMultiSelection(/* notifyObservers= */ false);
        return true;
    }

    /**
     * Detaches {@code tab} from the native collection, disconnects its supplier state, and removes
     * its Java tracking entries (including multi-selection membership).
     *
     * @return Whether {@code tab} was explicitly present in {@link #mMultiSelectedTabs}.
     */
    private boolean detachTabInternal(Tab tab, @DetachReason int detachReason) {
        TabCollectionTabModelImplJni.get()
                .removeTab(assertNonNull(mNativeTabCollectionTabModelImplPtr), tab);
        tab.onRemovedFromTabModel(mForegroundTabs.getActiveTabSupplier(), detachReason);
        mTabIdToTabs.remove(tab.getId());
        return mMultiSelectedTabs.remove(tab.getId());
    }

    /**
     * Detaches {@code tabsToRemove} from this model, updates foreground tab(s), pending tab closure
     * and media-capture state, and notifies observers.
     *
     * <p>Affected Split Views are unsplit in the underlying {@code TabCollection} before detaching
     * tabs, while foreground-tab updates and Split View removal notifications are deferred so
     * observers see finalized states. Notification order for tab removal is:
     *
     * <ol>
     *   <li>Tab count update
     *   <li>Foreground tab(s) update
     *   <li>Selection / new active-tab notifications ({@code didSelectTab} / {@code
     *       onTabsSelectionChanged})
     *   <li>Split View removal ({@code onSplitTabRemoved} then {@code Tab#onSplitTabIdChanged})
     *   <li>Tab removal ({@code didRemoveTabForClosure} / {@code tabRemoved})
     * </ol>
     */
    private void removeTabsAndSelectNext(
            List<Tab> tabsToRemove,
            @Nullable Tab recommendedNextTab,
            @TabSelectionType int selectionType,
            boolean isUndoable,
            @TabCloseType int closeType,
            @DetachReason int detachReason) {
        assert selectionType == TabSelectionType.FROM_CLOSE
                || selectionType == TabSelectionType.FROM_EXIT;

        if (tabsToRemove.isEmpty()) return;

        boolean pauseMedia = isUndoable;
        boolean updatePendingTabClosureManager = !isUndoable;

        Tab activeTabInModel = mForegroundTabs.getActiveTab();
        if (recommendedNextTab != null && tabsToRemove.contains(recommendedNextTab)) {
            recommendedNextTab = null;
        }
        Tab nextTab =
                recommendedNextTab != null
                        ? recommendedNextTab
                        : NextTabSelectionUtil.getNextTabIfClosed(
                                this,
                                mModelDelegate,
                                tabsToRemove,
                                /* uponExit= */ false,
                                closeType);

        if (updatePendingTabClosureManager) commitPendingClosures(/* notifyIfEmpty= */ false);

        // Unsplit any Split Views containing tabs being removed in the underlying TabCollection
        // before detaching tabs; foreground-tab updates and Split View observer notifications are
        // deferred until all tab state updates are complete.
        List<SplitTabData> removedSplitTabData = unsplitInTabCollection(tabsToRemove);

        Tab nearbyTab = null;
        boolean nextIsIncognito =
                nextTab == null
                        ? mModelDelegate.getModel(false) instanceof StubTabModel
                        : nextTab.isOffTheRecord();
        boolean nextIsInOtherModel = nextIsIncognito != isIncognito();
        if ((nextTab == null || nextIsInOtherModel) && closeType != TabCloseType.ALL) {
            nearbyTab =
                    NextTabSelectionUtil.findNearbyNotClosingTab(
                            this, tabsToRemove.indexOf(activeTabInModel), tabsToRemove);
        }

        if (nextTab != activeTabInModel && nextIsInOtherModel) {
            mForegroundTabs.willUpdate(nearbyTab);
        }

        boolean removedFromMultiSelection = false;
        Map<TabGroupId, @Nullable Tab> tabGroupShownTabs = new ArrayMap<>();
        for (Tab tab : tabsToRemove) {
            assert mTabIdToTabs.indexOfKey(tab.getId()) >= 0 : "Tab not found in tab model.";
            if (pauseMedia) TabUtils.pauseMedia(tab);

            TabGroupId tabGroupId = tab.getTabGroupId();
            if (tabGroupId != null && !tabGroupShownTabs.containsKey(tabGroupId)) {
                Tab nextGroupTab = getNextLastShownTabForGroup(tabGroupId, tabsToRemove);
                setLastShownTabForGroup(tabGroupId, nextGroupTab);
                tabGroupShownTabs.put(tabGroupId, nextGroupTab);
            }

            // TODO(crbug.com/428692223): Vectorize this so all the tabs get removed from the
            // collection in a single pass.
            removedFromMultiSelection |= detachTabInternal(tab, detachReason);
        }
        invalidateCache();
        mTabCountSupplier.set(getCount());

        if (nextTab != activeTabInModel) {
            if (nextIsInOtherModel) {
                @ForegroundTabs.UpdateResult
                int updateResult = mForegroundTabs.updateNow(nearbyTab);
                if (updateResult == ForegroundTabs.UpdateResult.MULTI_SELECTION_CLEARED) {
                    removedFromMultiSelection = true;
                }
            }

            TabModel nextModel = mModelDelegate.getModel(nextIsIncognito);
            nextModel.setIndex(nextModel.indexOf(nextTab), selectionType);
            // setIndexInternal notifies observers on this model when a remaining tab becomes
            // active; otherwise notify directly if multi-selection or the active tab changed.
            if ((nextIsInOtherModel || getCount() == 0 || isArchivedTabModel())
                    && (removedFromMultiSelection
                            || activeTabInModel != mForegroundTabs.getActiveTab())) {
                notifyTabsSelectionChanged();
            }
        } else {
            if (!removedSplitTabData.isEmpty()) {
                @ForegroundTabs.UpdateResult
                int updateResult = mForegroundTabs.updateNow(activeTabInModel);
                if (updateResult == ForegroundTabs.UpdateResult.MULTI_SELECTION_CLEARED) {
                    removedFromMultiSelection = true;
                }
            }
            if (removedFromMultiSelection) {
                notifyTabsSelectionChanged();
            }
        }

        if (updatePendingTabClosureManager && supportsPendingClosures()) {
            mPendingTabClosureManager.resetState();
        }

        // Notify Split View observers here after mPendingTabClosureManager.resetState() so
        // observers see finalized states.
        for (SplitTabData splitTabData : removedSplitTabData) {
            notifySplitTabRemoved(splitTabData);
        }

        if (pauseMedia) {
            for (Tab tab : tabsToRemove) {
                if (!TabUtils.isCapturingForMedia(tab)) continue;
                // Stop active media capture and discard the tab to disconnect it.
                MediaCaptureDevicesDispatcherAndroid.notifyStopped(tab.getWebContents());
                tab.discard();
            }
        }

        if (!isUndoable) {
            for (Map.Entry<TabGroupId, @Nullable Tab> tabGroupShownTab :
                    tabGroupShownTabs.entrySet()) {
                if (tabGroupShownTab.getValue() == null) {
                    closeDetachedTabGroup(tabGroupShownTab.getKey());
                }
            }
        }
    }

    private void updatePinnedState(int tabId, boolean isPinned) {
        Tab tab = getTabById(tabId);
        if (tab == null || isPinned == tab.getIsPinned()) return;

        int currentIndex = indexOf(tab);
        if (currentIndex == TabList.INVALID_TAB_INDEX) return;

        if (isPinned) {
            recordPinTimestamp(tab);

            WebContents webContents = tab.getWebContents();
            if (webContents != null) {
                new UkmRecorder(webContents, UKM_METRICS_TAB_STATE_CHANGED)
                        .addBooleanMetric("IsPinned")
                        .record();
            }

        } else {
            recordPinnedDuration(tab);
        }

        // The C++ side will adjust to a valid index.
        moveTabInternal(
                tab,
                currentIndex,
                currentIndex,
                /* newTabGroupId= */ null,
                isPinned,
                /* isDestinationTab= */ false);
    }

    /**
     * Merges a list of tabs into a destination group at a specified position.
     *
     * @param tabs The list of {@link Tab}s to merge.
     * @param destinationTab The destination {@link Tab} identifying the target group, or null if
     *     merging directly into an existing group identified by {@code targetTabGroupId}.
     * @param notify Whether to notify observers to show UI like snackbars.
     * @param indexInGroup The index within the destination group to insert the tabs. Null appends
     *     to the end.
     * @param targetTabGroupId A specific {@link TabGroupId} to use if a new group is created or
     *     when {@code destinationTab} is null. Null will generate a random one for a new group.
     */
    @VisibleForTesting
    void mergeListOfTabsToGroupInternal(
            List<Tab> tabs,
            @Nullable Tab destinationTab,
            @TabGroupMergeNotificationType int notify,
            @Nullable Integer indexInGroup,
            @Nullable TabGroupId targetTabGroupId) {
        assertOnUiThread();

        if (mNativeTabCollectionTabModelImplPtr == null) return;

        assert destinationTab != null || targetTabGroupId != null;
        TabGroupId destinationTabGroupId =
                destinationTab != null ? destinationTab.getTabGroupId() : targetTabGroupId;
        if (areAnyTabsPartOfSharedGroup(this, tabs, destinationTabGroupId)) return;

        List<TabGroupId> candidateTabGroupIds = getCandidateTabGroupIdsForMerge(tabs);
        boolean willCreateNewGroup =
                candidateTabGroupIds.isEmpty() && destinationTabGroupId == null;
        assert targetTabGroupId == null
                        || willCreateNewGroup
                        || targetTabGroupId.equals(destinationTabGroupId)
                        || (!candidateTabGroupIds.isEmpty()
                                && targetTabGroupId.equals(candidateTabGroupIds.get(0)))
                : "A target tab group ID should not be provided if the merge contains a tab group"
                        + " unless it matches the destination tab's group ID or the candidate"
                        + " group ID.";

        // Find a destination tab group ID if the destination tab is not already in a group.
        boolean adoptCandidateGroupId = false;
        if (destinationTabGroupId == null) {
            if (willCreateNewGroup) {
                // None of the tabs are part of a group and we will create a new group.
                destinationTabGroupId =
                        targetTabGroupId == null ? TabGroupId.generateNew() : targetTabGroupId;
                createDetachedTabGroup(destinationTabGroupId);
            } else {
                // At least one of the tabs being merged is part of a group. Reuse the first
                // group found's metadata.
                destinationTabGroupId = candidateTabGroupIds.get(0);
                adoptCandidateGroupId = true;
            }
        }
        assert destinationTabGroupId != null;
        // All other candidate groups will be consumed/deleted. Ensure the destinationTabGroupId is
        // kept if it came from the list of candidateTabGroupIds.
        candidateTabGroupIds.remove(destinationTabGroupId);

        int adoptedTabGroupIndex = INVALID_TAB_INDEX;
        int destinationTabIndex = INVALID_TAB_INDEX;
        UndoGroupTabData undoGroupDestinationTabData = null;
        // Move destinationTab into the group only for new or adopted groups. For existing
        // groups, destinationTab is already in the group or null.
        if (destinationTab != null && (willCreateNewGroup || adoptCandidateGroupId)) {
            int originalDestinationIndex = indexOf(destinationTab);
            if (adoptCandidateGroupId) {
                // If we are using an existing group that the destination tab is not part of we need
                // to move the group to the index of the destination tab.
                List<Tab> tabsInAdoptedGroup = getTabsInGroup(destinationTabGroupId);
                adoptedTabGroupIndex = indexOf(tabsInAdoptedGroup.get(0));
                // If the undo operation will move the adopted group to a higher index, we need to
                // offset the restored index of the adopted group to account for its size.
                if (originalDestinationIndex < adoptedTabGroupIndex) {
                    adoptedTabGroupIndex += tabsInAdoptedGroup.size() - 1;
                }
                assert indexInGroup == null
                        : "indexInGroup should not be set when adopting a candidate group.";
                moveGroupToIndex(destinationTabGroupId, originalDestinationIndex);
            }

            // Move the destination tab into the group if it is not already part of the group.
            destinationTabIndex =
                    adoptCandidateGroupId ? indexOf(destinationTab) : originalDestinationIndex;
            undoGroupDestinationTabData =
                    new UndoGroupTabData(
                            destinationTab,
                            originalDestinationIndex,
                            destinationTab.getIsPinned(),
                            destinationTab.getTabGroupId());
            moveTabInternal(
                    destinationTab,
                    destinationTabIndex,
                    destinationTabIndex,
                    destinationTabGroupId,
                    /* isPinned= */ false,
                    /* isDestinationTab= */ true);
        }

        // Adopt the title of the first candidate group with a title that was merged into the
        // destination group if the destination group does not have a title.
        boolean adoptedGroupTitle = false;
        if (TextUtils.isEmpty(getTabGroupTitle(destinationTabGroupId))) {
            for (TabGroupId tabGroupId : candidateTabGroupIds) {
                String title = getTabGroupTitle(tabGroupId);
                if (!TextUtils.isEmpty(title)) {
                    adoptedGroupTitle = true;
                    setTabGroupTitle(destinationTabGroupId, title);
                    break;
                }
            }
        }

        // Ensure the destination group is not collapsed.
        boolean wasDestinationTabGroupCollapsed = getTabGroupCollapsed(destinationTabGroupId);
        if (wasDestinationTabGroupCollapsed) {
            setTabGroupCollapsed(destinationTabGroupId, /* isCollapsed= */ false);
        }

        // Calculate the initial insertion point in the tab model.
        int destinationIndexInTabModel;
        if (!willCreateNewGroup) {
            // For existing or adopted groups, insert relative to existing tabs in that group.
            List<Tab> tabsInDestGroup = getTabsInGroup(destinationTabGroupId);
            int groupSize = tabsInDestGroup.size();
            int insertionIndexInGroup =
                    (indexInGroup == null)
                            ? groupSize
                            : MathUtils.clamp(indexInGroup, 0, groupSize);
            Tab firstTabInGroup = tabsInDestGroup.get(0);
            int firstTabModelIndex = indexOf(firstTabInGroup);
            destinationIndexInTabModel = firstTabModelIndex + insertionIndexInGroup;
        } else {
            // New group is being formed; position relative to the destination tab.
            destinationIndexInTabModel =
                    (indexInGroup != null && indexInGroup == 0)
                            ? destinationTabIndex
                            : destinationTabIndex + 1;
        }

        UndoGroupMetadataImpl undoGroupMetadata =
                new UndoGroupMetadataImpl(
                        destinationTabGroupId,
                        isIncognito(),
                        undoGroupDestinationTabData,
                        adoptedTabGroupIndex,
                        candidateTabGroupIds,
                        willCreateNewGroup,
                        adoptedGroupTitle,
                        wasDestinationTabGroupCollapsed);

        for (TabGroupId tabGroupId : candidateTabGroupIds) {
            notifyWillRemoveTabGroup(tabGroupId);
        }

        // Move all tabs into the destination group.
        for (Tab tab : tabs) {
            int currentIndex = indexOf(tab);
            assert currentIndex != TabModel.INVALID_TAB_INDEX;

            int adjustedDestinationIndexInTabModel = destinationIndexInTabModel;

            // A "move" is conceptually a "remove" then an "add". When moving a tab from
            // a position *before* the destination (e.g., from index 2 to 5), the removal
            // causes all subsequent elements, including the destination, to shift left by one.
            // We must decrement the destination index to compensate for this shift and ensure
            // the tab is inserted at the correct final position.
            //
            // This adjustment is not needed when moving a tab backward (e.g., from 5 to 2),
            // as the removal does not affect the indices of items that come before it.
            if (currentIndex < destinationIndexInTabModel) {
                adjustedDestinationIndexInTabModel--;
            }

            boolean oldIsPinned = tab.getIsPinned();
            TabGroupId oldTabGroupId = tab.getTabGroupId();

            // Iff the tab is already a part of the destination group, and is at the required index,
            // we can skip the move. We require the tab to be at the right index to ensure the order
            // of the tabs in the list of tabs being merged is replicated in the tab group.
            if (destinationTabGroupId.equals(oldTabGroupId)
                    && currentIndex == adjustedDestinationIndexInTabModel) {
                destinationIndexInTabModel++;
                continue;
            }

            moveTabInternal(
                    tab,
                    currentIndex,
                    adjustedDestinationIndexInTabModel,
                    destinationTabGroupId,
                    /* isPinned= */ false,
                    /* isDestinationTab= */ false);

            if (currentIndex >= destinationIndexInTabModel) {
                destinationIndexInTabModel++;
            }

            undoGroupMetadata.addMergedTab(tab, currentIndex, oldIsPinned, oldTabGroupId);
        }

        ObserverList.RewindableIterator<TabGroupObserver> groupObservers =
                mTabGroupObservers.rewindableIterator();
        while (groupObservers.hasNext()) {
            TabGroupObserver observer = groupObservers.next();
            if (willCreateNewGroup) {
                observer.onTabGroupCreated(destinationTabGroupId);
            }

            for (TabGroupId tabGroupId : candidateTabGroupIds) {
                observer.didRemoveTabGroup(tabGroupId, DidRemoveTabGroupReason.MERGE);
            }
        }

        if ((notify == NOTIFY_IF_NOT_NEW_GROUP && !willCreateNewGroup) || notify == NOTIFY_ALWAYS) {
            groupObservers.rewind();
            while (groupObservers.hasNext()) {
                groupObservers.next().showUndoGroupSnackbar(undoGroupMetadata);
            }
        } else {
            for (TabGroupId tabGroupId : candidateTabGroupIds) {
                closeDetachedTabGroup(tabGroupId);
            }
        }
    }

    /**
     * Moves a tab to a new index. Firing observer events for any changes in pinned or tab group
     * state. Note the pinned and grouped states are mutually exclusive.
     *
     * @param tab The tab to move.
     * @param index The current index of the tab.
     * @param newIndex The new index of the tab. This might be adjusted in C++ to a valid index.
     * @param newTabGroupId The new tab group id of the tab.
     * @param isPinned Whether the tab is pinned.
     * @param isDestinationTab Whether the tab is the destination tab in a merge operation.
     */
    private void moveTabInternal(
            Tab tab,
            int index,
            int newIndex,
            @Nullable TabGroupId newTabGroupId,
            boolean isPinned,
            boolean isDestinationTab) {
        assert newTabGroupId == null || !isPinned
                : "Pinned and grouped tabs are mutually exclusive.";

        // TODO(crbug.com/437141942): Update the list of undoable tabs instead of committing it.
        commitPendingClosures(/* notifyIfEmpty= */ false);

        TabGroupId oldTabGroupId = tab.getTabGroupId();
        boolean isMovingWithinGroup = false;
        boolean isMovingOutOfGroup = false;
        if (oldTabGroupId != null) {
            isMovingWithinGroup = oldTabGroupId.equals(newTabGroupId);
            isMovingOutOfGroup = !isMovingWithinGroup;
        }
        // Moving tabs within a group does not count as merging despite newTabGroupId being
        // non-null. However, if the oldTabGroupId was null or does not match newTabGroupId we want
        // to fire this event if a newTabGroupId is provided.
        boolean isMergingIntoGroup = !isMovingWithinGroup && newTabGroupId != null;
        boolean isChangingPinState = tab.getIsPinned() != isPinned;

        boolean notifyGroupObservers =
                isMovingOutOfGroup || isMergingIntoGroup || isMovingWithinGroup;
        ObserverList.RewindableIterator<TabGroupObserver> groupObservers =
                notifyGroupObservers ? mTabGroupObservers.rewindableIterator() : null;

        if (isMovingOutOfGroup) {
            assumeNonNull(oldTabGroupId);
            assumeNonNull(groupObservers);
            while (groupObservers.hasNext()) {
                groupObservers.next().willMoveTabOutOfGroup(tab);
            }
            if (getLastShownTabForGroup(oldTabGroupId) == tab) {
                Tab nextGroupTab =
                        getNextLastShownTabForGroup(oldTabGroupId, Collections.singletonList(tab));
                setLastShownTabForGroup(oldTabGroupId, nextGroupTab);
            }
        }

        if (isMergingIntoGroup) {
            assumeNonNull(newTabGroupId);
            if (getLastShownTabForGroup(newTabGroupId) == null) {
                setLastShownTabForGroup(newTabGroupId, tab);
            }
        }

        // TODO(crbug.com/585322223, crbug.com/585322252): Handle tabs in a Split View (e.g., move
        // both tabs atomically via TabStripCollection::MoveTabsRecursive with
        // TabCollection::Type::SPLIT for reorder/pin/group operations, or unsplit before moving a
        // single tab).
        int finalIndex =
                TabCollectionTabModelImplJni.get()
                        .moveTabRecursive(
                                assertNonNull(mNativeTabCollectionTabModelImplPtr),
                                index,
                                newIndex,
                                newTabGroupId,
                                isPinned);
        invalidateCache();

        // Ensure the active tab is always the last shown tab in its group.
        Tab activeTab = mForegroundTabs.getActiveTab();
        if (activeTab != null) {
            TabGroupId activeTabGroupId = activeTab.getTabGroupId();
            if (activeTabGroupId != null) {
                setLastShownTabForGroup(activeTabGroupId, activeTab);
            }
        }

        if (supportsPendingClosures()) {
            mPendingTabClosureManager.resetState();
        }

        if (index != finalIndex) {
            for (TabModelObserver obs : mTabModelObservers) {
                obs.didMoveTab(tab, finalIndex, index);
            }
        }

        if (isMovingWithinGroup) {
            assumeNonNull(groupObservers);
            groupObservers.rewind();
            while (groupObservers.hasNext()) {
                groupObservers.next().didMoveWithinGroup(tab, index, finalIndex);
            }
        }

        if (isMovingOutOfGroup) {
            assumeNonNull(oldTabGroupId);
            boolean wasLastTabInGroup =
                    wasLastTabInGroupAndNotifyDidMoveTabOutOfGroup(tab, oldTabGroupId);
            if (wasLastTabInGroup && newTabGroupId == null) {
                @DidRemoveTabGroupReason
                int reason =
                        isPinned ? DidRemoveTabGroupReason.PIN : DidRemoveTabGroupReason.UNGROUP;
                assumeNonNull(groupObservers);
                groupObservers.rewind();
                while (groupObservers.hasNext()) {
                    groupObservers.next().didRemoveTabGroup(oldTabGroupId, reason);
                }
            }
        }

        if (isMergingIntoGroup) {
            assumeNonNull(groupObservers);
            groupObservers.rewind();
            while (groupObservers.hasNext()) {
                groupObservers.next().didMergeTabToGroup(tab, isDestinationTab);
            }
        }

        if (isChangingPinState) {
            for (TabModelObserver obs : mTabModelObservers) {
                obs.didChangePinState(tab);
            }
        }
    }

    /**
     * Unsplits all Split Views containing any tab in {@code tabs} in the underlying native {@code
     * TabCollection} only, without updating foreground tabs or notifying any observers.
     *
     * <p>Note that unsplitting moves the child tabs into the parent collection in place without
     * adding, removing, or reordering tabs in the flat tab list. So we don't need {@link
     * #commitPendingClosures(boolean)}, {@link #invalidateCache()}, or {@link
     * PendingTabClosureManager#resetState()} in this method.
     *
     * @param tabs The {@link Tab}s whose Split Views (if any) should be unsplit.
     * @return The {@link SplitTabData} of each unsplit Split View, in encounter order.
     */
    private List<SplitTabData> unsplitInTabCollection(List<Tab> tabs) {
        Set<SplitTabId> splitTabIds = null;
        for (Tab tab : tabs) {
            assert mTabIdToTabs.indexOfKey(tab.getId()) >= 0 : "Tab not found in tab model.";

            var splitTabId = tab.getSplitTabId();
            if (splitTabId != null) {
                if (splitTabIds == null) splitTabIds = new LinkedHashSet<>();
                splitTabIds.add(splitTabId);
            }
        }

        if (splitTabIds == null) return Collections.emptyList();

        List<SplitTabData> removedSplitTabData = new ArrayList<>(splitTabIds.size());
        for (SplitTabId splitTabId : splitTabIds) {
            var splitTabData =
                    TabCollectionTabModelImplJni.get()
                            .unsplit(
                                    assertNonNull(mNativeTabCollectionTabModelImplPtr), splitTabId);
            if (splitTabData != null) {
                removedSplitTabData.add(splitTabData);
            }
        }
        return removedSplitTabData;
    }

    /**
     * Notifies {@link TabModelObserver}s and {@link TabObserver}s that {@code splitTabData} was
     * removed. {@link TabModelObserver#onSplitTabRemoved} is dispatched before {@link
     * Tab#onSplitTabIdChanged} to match Windows/Mac/Linux behavior.
     *
     * @param splitTabData The {@link SplitTabData} of the removed Split View.
     */
    private void notifySplitTabRemoved(SplitTabData splitTabData) {
        for (TabModelObserver obs : mTabModelObservers) {
            obs.onSplitTabRemoved(splitTabData.splitId, splitTabData.tabs);
        }
        for (Tab tab : splitTabData.tabs) {
            tab.onSplitTabIdChanged(/* splitTabId= */ null);
        }
    }

    private List<TabGroupId> getCandidateTabGroupIdsForMerge(List<Tab> tabsToMerge) {
        Set<TabGroupId> processedTabGroups = new ArraySet<>();
        List<TabGroupId> candidateTabGroupIds = new ArrayList<>();
        for (Tab tab : tabsToMerge) {
            TabGroupId tabGroupId = tab.getTabGroupId();
            if (tabGroupId == null || processedTabGroups.contains(tabGroupId)) continue;

            if (tabsToMerge.containsAll(getTabsInGroup(tabGroupId))) {
                candidateTabGroupIds.add(tabGroupId);
            }
            processedTabGroups.add(tabGroupId);
        }
        return candidateTabGroupIds;
    }

    private void createDetachedTabGroup(TabGroupId tabGroupId) {
        String title = TabGroupVisualDataStore.getTabGroupTitle(getProfile(), tabGroupId);

        int storedColorId = TabGroupVisualDataStore.getTabGroupColor(getProfile(), tabGroupId);
        @TabGroupColorId int colorId;
        if (storedColorId != TabGroupColorUtils.INVALID_COLOR_ID) {
            colorId = storedColorId;
        } else {
            colorId = TabGroupColorUtils.getNextSuggestedColorId(this);
            TabGroupVisualDataStore.storeTabGroupColor(getProfile(), tabGroupId, colorId);
        }
        boolean isCollapsed =
                TabGroupVisualDataStore.getTabGroupCollapsed(getProfile(), tabGroupId);

        TabCollectionTabModelImplJni.get()
                .createTabGroup(
                        assertNonNull(mNativeTabCollectionTabModelImplPtr),
                        tabGroupId,
                        title,
                        colorId,
                        isCollapsed);
    }

    /**
     * Notifies observers that a tab has moved out of a group. Returns true if the tab was the last
     * tab in the group.
     */
    private boolean wasLastTabInGroupAndNotifyDidMoveTabOutOfGroup(
            Tab tab, TabGroupId oldTabGroupId) {
        boolean isLastTabInGroup = !containsTabGroup(oldTabGroupId);
        for (TabGroupObserver observer : mTabGroupObservers) {
            observer.didMoveTabOutOfGroup(tab, oldTabGroupId);
        }
        return isLastTabInGroup;
    }

    private @Nullable Tab getLastShownTabForGroup(TabGroupId tabGroupId) {
        return TabCollectionTabModelImplJni.get()
                .getLastShownTabForGroup(
                        assertNonNull(mNativeTabCollectionTabModelImplPtr), tabGroupId);
    }

    private void setLastShownTabForGroup(TabGroupId tabGroupId, @Nullable Tab tab) {
        TabCollectionTabModelImplJni.get()
                .setLastShownTabForGroup(
                        assertNonNull(mNativeTabCollectionTabModelImplPtr), tabGroupId, tab);
    }

    private @Nullable Tab getNextLastShownTabForGroup(
            TabGroupId tabGroupId, List<Tab> tabsToExclude) {
        List<Tab> tabsInGroup = getTabsInGroup(tabGroupId);
        if (tabsInGroup.isEmpty()) return null;

        Tab lastShownTab = getLastShownTabForGroup(tabGroupId);
        if (lastShownTab == null) {
            // TODO(crbug.com/428692223): Worst case O(n^2) it can be made faster with sets, but
            // this should be a very niche case and in most cases both lists will be very small.
            for (Tab tab : tabsInGroup) {
                if (!tabsToExclude.contains(tab)) return tab;
            }
            return null;
        }

        if (!tabsToExclude.contains(lastShownTab)) return lastShownTab;

        int indexInGroup = tabsInGroup.indexOf(lastShownTab);
        return NextTabSelectionUtil.findNearbyNotClosingTab(
                tabsInGroup, indexInGroup, tabsToExclude);
    }

    /**
     * Notifies observers that {@code tabs} are about to be destroyed and finishes closing any tab
     * groups that close with them.
     *
     * @param tabs The list of {@link Tab}s that were closed.
     * @param saveToTabRestoreService Whether the closed tabs can be restored to the
     *     TabRestoreService.
     * @param closingSource The tab closing source, e.g. the tablet tab strip.
     * @param undoCallback The {@link UndoClosureCallback} supplied with the closure to run if it is
     *     undone (receiving a mapping from pre-close tab IDs to restored tab IDs), or null if none
     *     was supplied or it is not known when the closure is finalized.
     * @param isAllTabs Whether the closure was a close-all; false if not known when the closure is
     *     finalized.
     * @param isUndoable Whether the closure is undoable and is being finalized while {@code tabs}
     *     are still in the model, so that it can be undone by restoring them.
     * @param removeHidingGroups Whether to stop treating the closing groups as hiding right away.
     */
    private void notifyOnFinishingMultipleTabClosure(
            List<Tab> tabs,
            boolean saveToTabRestoreService,
            @TabClosingSource int closingSource,
            @Nullable UndoClosureCallback undoCallback,
            boolean isAllTabs,
            boolean isUndoable,
            boolean removeHidingGroups) {
        for (TabModelObserver obs : mTabModelObservers) {
            obs.onFinishingMultipleTabClosure(
                    tabs,
                    saveToTabRestoreService,
                    closingSource,
                    undoCallback,
                    isAllTabs,
                    isUndoable);
        }
        maybeSendCloseTabGroupEvent(tabs, /* committing= */ true, removeHidingGroups);
    }

    private List<TabGroupId> maybeSendCloseTabGroupEvent(
            List<Tab> tabs, boolean committing, boolean removeHidingGroups) {
        LazyOneshotSupplier<Set<TabGroupId>> tabGroupIdsInComprehensiveModel =
                getLazyAllTabGroupIds(tabs, /* includePendingClosures= */ committing);
        Set<TabGroupId> processedTabGroups = new ArraySet<>();
        List<TabGroupId> closingTabGroupIds = new ArrayList<>();
        for (Tab tab : tabs) {
            @Nullable TabGroupId tabGroupId = tab.getTabGroupId();
            if (tabGroupId == null) continue;

            boolean alreadyProcessed = !processedTabGroups.add(tabGroupId);
            if (alreadyProcessed) continue;

            // If the tab group still exists in the comprehensive tab model we should not send an
            // event.
            if (assumeNonNull(tabGroupIdsInComprehensiveModel.get()).contains(tabGroupId)) {
                continue;
            }

            closingTabGroupIds.add(tabGroupId);

            if (committing) {
                if (removeHidingGroups) mHidingTabGroups.remove(tabGroupId);
                if (detachedTabGroupExists(tabGroupId)) {
                    closeDetachedTabGroup(tabGroupId);
                }
            } else {
                boolean hiding = mHidingTabGroups.contains(tabGroupId);
                for (TabGroupObserver observer : mTabGroupObservers) {
                    observer.willCloseTabGroup(tabGroupId, hiding);
                    observer.onTabGroupRemoving(tabGroupId);
                }
            }
        }
        return closingTabGroupIds;
    }

    private void closeDetachedTabGroup(TabGroupId tabGroupId) {
        TabGroupVisualDataStore.deleteAllVisualDataForGroup(getProfile(), tabGroupId);
        TabCollectionTabModelImplJni.get()
                .closeDetachedTabGroup(
                        assertNonNull(mNativeTabCollectionTabModelImplPtr), tabGroupId);
    }

    private void restoreTabGroupVisualData(TabGroupId tabGroupId) {
        setTabGroupTitle(tabGroupId, getTabGroupTitle(tabGroupId));
        setTabGroupColor(tabGroupId, getTabGroupColor(tabGroupId));
        setTabGroupCollapsed(tabGroupId, getTabGroupCollapsed(tabGroupId));
    }

    @VisibleForTesting
    boolean detachedTabGroupExists(TabGroupId tabGroupId) {
        assertOnUiThread();
        return TabCollectionTabModelImplJni.get()
                .detachedTabGroupExists(
                        assertNonNull(mNativeTabCollectionTabModelImplPtr), tabGroupId);
    }

    private void addToClosingTabsCount(int count) {
        if (mClosingTabsCount == null) mClosingTabsCount = 0;
        mClosingTabsCount += count;
    }

    private void decrementClosingTabsCount() {
        assert mClosingTabsCount != null;
        assert mClosingTabsCount > 0;
        mClosingTabsCount--;
    }

    @NativeMethods
    interface Natives {
        JniUniquePtr<NativeTabCollectionTabModelImpl> init(@JniType("Profile*") Profile profile);

        int moveTabRecursive(
                JniPtr<NativeTabCollectionTabModelImpl> self,
                int currentIndex,
                int newIndex,
                @JniType("std::optional<tab_groups::TabGroupId>") @Nullable TabGroupId tabGroupId,
                boolean isPinned);

        int addTabRecursive(
                JniPtr<NativeTabCollectionTabModelImpl> self,
                @JniType("TabAndroid*") Tab tab,
                int index,
                @JniType("std::optional<tab_groups::TabGroupId>") @Nullable TabGroupId tabGroupId,
                boolean isAttachingGroup,
                boolean isPinned);

        void removeTab(
                JniPtr<NativeTabCollectionTabModelImpl> self, @JniType("TabAndroid*") Tab tab);

        void createTabGroup(
                JniPtr<NativeTabCollectionTabModelImpl> self,
                @JniType("tab_groups::TabGroupId") TabGroupId tabGroupId,
                @JniType("std::u16string") String title,
                @TabGroupColorId int colorId,
                boolean isCollapsed);

        int moveTabGroupTo(
                JniPtr<NativeTabCollectionTabModelImpl> self,
                @JniType("tab_groups::TabGroupId") TabGroupId tabGroupId,
                int newIndex);

        @JniType("std::vector<TabAndroid*>")
        List<Tab> getTabsInGroup(
                JniPtr<NativeTabCollectionTabModelImpl> self,
                @JniType("tab_groups::TabGroupId") TabGroupId tabGroupId);

        int getTabCountForGroup(
                JniPtr<NativeTabCollectionTabModelImpl> self,
                @JniType("tab_groups::TabGroupId") TabGroupId tabGroupId);

        boolean tabGroupExists(
                JniPtr<NativeTabCollectionTabModelImpl> self,
                @JniType("tab_groups::TabGroupId") TabGroupId tabGroupId);

        int getIndividualTabAndGroupCount(JniPtr<NativeTabCollectionTabModelImpl> self);

        int getTabGroupCount(JniPtr<NativeTabCollectionTabModelImpl> self);

        int getIndexOfTabInGroup(
                JniPtr<NativeTabCollectionTabModelImpl> self,
                @JniType("TabAndroid*") Tab tab,
                @JniType("tab_groups::TabGroupId") TabGroupId tabGroupId);

        void updateTabGroupVisualData(
                JniPtr<NativeTabCollectionTabModelImpl> self,
                @JniType("tab_groups::TabGroupId") TabGroupId tabGroupId,
                @JniType("std::optional<std::u16string>") @Nullable String title,
                @JniType("std::optional<int>") @Nullable @TabGroupColorId Integer colorId,
                @JniType("std::optional<bool>") @Nullable Boolean isCollapsed);

        @JniType("std::u16string")
        String getTabGroupTitle(
                JniPtr<NativeTabCollectionTabModelImpl> self,
                @JniType("tab_groups::TabGroupId") TabGroupId tabGroupId);

        int getTabGroupColor(
                JniPtr<NativeTabCollectionTabModelImpl> self,
                @JniType("tab_groups::TabGroupId") TabGroupId tabGroupId);

        boolean getTabGroupCollapsed(
                JniPtr<NativeTabCollectionTabModelImpl> self,
                @JniType("tab_groups::TabGroupId") TabGroupId tabGroupId);

        boolean detachedTabGroupExists(
                JniPtr<NativeTabCollectionTabModelImpl> self,
                @JniType("tab_groups::TabGroupId") TabGroupId tabGroupId);

        void closeDetachedTabGroup(
                JniPtr<NativeTabCollectionTabModelImpl> self,
                @JniType("tab_groups::TabGroupId") TabGroupId tabGroupId);

        @JniType("std::vector<TabAndroid*>")
        List<Tab> getAllTabs(JniPtr<NativeTabCollectionTabModelImpl> self);

        @JniType("std::vector<tab_groups::TabGroupId>")
        List<TabGroupId> getAllTabGroupIds(JniPtr<NativeTabCollectionTabModelImpl> self);

        @JniType("std::vector<TabAndroid*>")
        List<Tab> getRepresentativeTabList(JniPtr<NativeTabCollectionTabModelImpl> self);

        void setLastShownTabForGroup(
                JniPtr<NativeTabCollectionTabModelImpl> self,
                @JniType("tab_groups::TabGroupId") TabGroupId tabGroupId,
                @JniType("TabAndroid*") @Nullable Tab tab);

        @JniType("TabAndroid*")
        @Nullable Tab getLastShownTabForGroup(
                JniPtr<NativeTabCollectionTabModelImpl> self,
                @JniType("tab_groups::TabGroupId") TabGroupId tabGroupId);

        int getIndexOfFirstNonPinnedTab(JniPtr<NativeTabCollectionTabModelImpl> self);

        JniRawPtr<TabStripCollection> getTabStripCollection(
                JniPtr<NativeTabCollectionTabModelImpl> self);

        void createSplit(
                JniPtr<NativeTabCollectionTabModelImpl> self,
                @JniType("split_tabs::SplitTabId") SplitTabId splitTabId,
                @JniType("std::vector<tabs::TabInterface*>") List<Tab> tabs,
                @JniType("split_tabs::SplitTabVisualData") SplitTabVisualData visualData);

        @Nullable SplitTabData unsplit(
                JniPtr<NativeTabCollectionTabModelImpl> self,
                @JniType("split_tabs::SplitTabId") SplitTabId splitTabId);

        @JniType("std::vector<TabAndroid*>")
        List<Tab> reverseSplit(
                JniPtr<NativeTabCollectionTabModelImpl> self,
                @JniType("split_tabs::SplitTabId") SplitTabId splitTabId);

        @JniType("std::optional<split_tabs::SplitTabVisualData>")
        @Nullable SplitTabVisualData setSplitTabVisualData(
                JniPtr<NativeTabCollectionTabModelImpl> self,
                @JniType("split_tabs::SplitTabId") SplitTabId splitTabId,
                @JniType("split_tabs::SplitTabVisualData") SplitTabVisualData visualData);

        @Nullable SplitTabData getSplitTabData(
                JniPtr<NativeTabCollectionTabModelImpl> self,
                @JniType("split_tabs::SplitTabId") SplitTabId splitTabId);

        @JniType("std::set<split_tabs::SplitTabId>")
        List<SplitTabId> listSplits(JniPtr<NativeTabCollectionTabModelImpl> self);
    }

    List<Tab> getAllTabsFromNativeForTesting() {
        assertOnUiThread();
        if (mNativeTabCollectionTabModelImplPtr == null) return Collections.emptyList();
        return TabCollectionTabModelImplJni.get().getAllTabs(mNativeTabCollectionTabModelImplPtr);
    }

    void setPendingTabClosureManagerForTesting(
            @Nullable PendingTabClosureManager pendingTabClosureManager) {
        mPendingTabClosureManager = pendingTabClosureManager;
        ResettersForTesting.register(() -> mPendingTabClosureManager = null);
    }
}
