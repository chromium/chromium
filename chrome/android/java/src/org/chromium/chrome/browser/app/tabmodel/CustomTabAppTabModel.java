// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.tabmodel;

import static org.chromium.chrome.browser.tabmodel.TabGroupTitleUtils.UNSET_TAB_GROUP_TITLE;

import android.util.SparseIntArray;

import androidx.annotation.WorkerThread;

import org.jni_zero.JniPtr;

import org.chromium.base.Callback;
import org.chromium.base.ThreadUtils;
import org.chromium.base.TriState;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.supplier.LazyOneshotSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.customtabs.CustomTabTabPersistencePolicy;
import org.chromium.chrome.browser.customtabs.apptabs.AppTabsPlaceholder;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.session_crypto.SessionStateCryptor;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabBuilder;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabHelpers;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab.TabState;
import org.chromium.chrome.browser.tabmodel.NextTabPolicy;
import org.chromium.chrome.browser.tabmodel.NextTabPolicy.NextTabPolicySupplier;
import org.chromium.chrome.browser.tabmodel.SplitTabData;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabGroupColorUtils;
import org.chromium.chrome.browser.tabmodel.TabGroupMergeNotificationType;
import org.chromium.chrome.browser.tabmodel.TabGroupObserver;
import org.chromium.chrome.browser.tabmodel.TabList;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelActionListener;
import org.chromium.chrome.browser.tabmodel.TabModelObserver;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelType;
import org.chromium.chrome.browser.tabmodel.TabRemover;
import org.chromium.chrome.browser.tabmodel.TabUngrouper;
import org.chromium.chrome.browser.tabmodel.UndoGroupMetadata;
import org.chromium.chrome.browser.tabmodel.undo.UndoClosureSnapshot;
import org.chromium.chrome.browser.tabpersistence.TabMetadataFileManager;
import org.chromium.chrome.browser.tabpersistence.TabStateFileManager;
import org.chromium.chrome.browser.ui.browser_window.NativeBrowserWindowInterface;
import org.chromium.components.split_tabs.SplitTabId;
import org.chromium.components.split_tabs.SplitTabVisualData;
import org.chromium.components.split_tabs.SplitUpdateType;
import org.chromium.components.tab_group_sync.TabGroupUiActionHandler;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.components.tabs.TabStripCollection;
import org.chromium.content_public.browser.LoadUrlParams;

import java.io.File;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashSet;
import java.util.Iterator;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;

/**
 * Immutable {@link TabModel} snapshot for {@link CustomTabAppTabModelOrchestrator}.
 *
 * <p>Aggregates live regular (non-off-the-record) {@link Tab}s from registered {@link
 * TabModelSelector}s alongside closed regular {@link Tab}s persisted in {@link
 * CustomTabTabPersistencePolicy#APP_METADATA_FILE_NAME}, sorted in creation order ({@link
 * Tab#getId()} ascending, oldest first and most recently created last) for display in the Tab
 * Switcher. An optional active {@link Tab} is exposed via {@link #getCurrentTabSupplier()} and
 * {@link #index()} so the Tab Switcher can highlight it.
 *
 * <p>Because this snapshot does not observe live {@link Tab} lifecycles after construction, a live
 * {@link Tab} returned by {@link #getTabAt(int)}, {@link #getTabById(int)}, {@link
 * #getCurrentTabSupplier()}, or {@link #iterator()} may be closed or destroyed externally while the
 * snapshot is open (for example, by JavaScript or another Custom Tab activity finishing). Callers
 * must check {@link Tab#isDestroyed()} before interacting with returned tabs.
 *
 * <p>Mutating operations throw {@link UnsupportedOperationException}. Calling {@link #destroy()}
 * destroys only the dormant/frozen {@link Tab}s instantiated from {@code tab_state_app}, leaving
 * live {@link Tab}s owned by active Custom Tab activities untouched.
 */
@NullMarked
public class CustomTabAppTabModel implements TabModel, Destroyable {
    private static final String IMMUTABLE_MESSAGE = "CustomTabAppTabModel is immutable.";

    private static final TabRemover IMMUTABLE_TAB_REMOVER =
            new TabRemover() {
                @Override
                public void closeTabs(
                        TabClosureParams tabClosureParams,
                        boolean allowDialog,
                        @Nullable TabModelActionListener listener) {
                    throw unsupported();
                }

                @Override
                public void prepareCloseTabs(
                        TabClosureParams tabClosureParams,
                        boolean allowDialog,
                        @Nullable TabModelActionListener listener,
                        Callback<TabClosureParams> onPreparedCallback) {
                    throw unsupported();
                }

                @Override
                public void forceCloseTabs(TabClosureParams tabClosureParams) {
                    throw unsupported();
                }

                @Override
                public void removeTab(
                        Tab tab, boolean allowDialog, @Nullable TabModelActionListener listener) {
                    throw unsupported();
                }
            };

    private static final TabUngrouper IMMUTABLE_TAB_UNGROUPER =
            new TabUngrouper() {
                @Override
                public void ungroupTabs(
                        List<Tab> tabs,
                        boolean trailing,
                        boolean allowDialog,
                        @Nullable TabModelActionListener listener) {
                    throw unsupported();
                }

                @Override
                public void ungroupTabGroup(
                        TabGroupId tabGroupId,
                        boolean trailing,
                        boolean allowDialog,
                        @Nullable TabModelActionListener listener) {
                    throw unsupported();
                }
            };

    /**
     * Dormant delegate factory for frozen Custom Tabs instantiated from {@code tab_state_app}.
     * Reports {@link HeadlessTabDelegateFactory#isCustomTab()} as {@code true} and {@link
     * HeadlessTabDelegateFactory#isTabInBrowser()} as {@code false} so {@link TabHelpers} skips
     * browser-only initialization (such as {@code ShoppingPersistedTabData}) on ephemeral snapshot
     * tabs.
     */
    private static final HeadlessTabDelegateFactory FROZEN_CCT_DELEGATE_FACTORY =
            new HeadlessTabDelegateFactory(TabModelType.HEADLESS) {
                @Override
                public boolean isCustomTab() {
                    return true;
                }

                @Override
                public boolean isTabInBrowser() {
                    return false;
                }
            };

    /** Deserialized persisted tab entry read from {@code tab_state_app} on a background thread. */
    static final class PersistedAppTabState {
        public final @TabId int tabId;
        public final String url;
        public final @Nullable TabState tabState;

        PersistedAppTabState(@TabId int tabId, String url, @Nullable TabState tabState) {
            this.tabId = tabId;
            this.url = url;
            this.tabState = tabState;
        }
    }

    private final @Nullable Profile mProfile;
    private final List<Tab> mTabs;
    private final List<Tab> mUnmodifiableTabs;
    private final List<Tab> mOwnedTabs;
    private final SparseIntArray mTabIdToIndex;
    private final SettableNonNullObservableSupplier<List<Tab>> mForegroundTabsSupplier;
    private final SettableNonNullObservableSupplier<Integer> mTabCountSupplier;
    private final SettableNullableObservableSupplier<Tab> mCurrentTabSupplier;

    private boolean mIsDestroyed;

    /**
     * Reads {@link CustomTabTabPersistencePolicy#APP_METADATA_FILE_NAME} and restores the
     * corresponding {@link TabState} files from {@code stateDir} on a background thread.
     *
     * <p>{@code WebContentsState#getMetadata()} must only be called on the UI thread, so this
     * method stops at {@link TabState} deserialization and leaves dormant {@link Tab} instantiation
     * to {@link #create}.
     */
    @WorkerThread
    static List<PersistedAppTabState> loadPersistedTabsOnBackgroundThread(
            @Nullable File stateDir, SessionStateCryptor sessionStateCryptor) {
        ThreadUtils.assertOnBackgroundThread();
        if (stateDir == null) {
            return Collections.emptyList();
        }
        File appMetadataFile =
                new File(stateDir, CustomTabTabPersistencePolicy.APP_METADATA_FILE_NAME);
        if (!appMetadataFile.exists()) {
            return Collections.emptyList();
        }
        LinkedHashMap<@TabId Integer, String> persistedRegularTabs = new LinkedHashMap<>();
        if (!TabMetadataFileManager.readRegularTabsFromMetadataFile(
                appMetadataFile, persistedRegularTabs)) {
            return Collections.emptyList();
        }
        List<PersistedAppTabState> result = new ArrayList<>(persistedRegularTabs.size());
        for (Map.Entry<@TabId Integer, String> entry : persistedRegularTabs.entrySet()) {
            @TabId int tabId = entry.getKey();
            if (tabId == Tab.INVALID_TAB_ID) {
                continue;
            }
            TabState tabState =
                    TabStateFileManager.restoreTabState(
                            stateDir, tabId, sessionStateCryptor, TriState.FALSE);
            result.add(new PersistedAppTabState(tabId, entry.getValue(), tabState));
        }
        return result;
    }

    /**
     * Builds an immutable {@link CustomTabAppTabModel} from live regular {@link Tab}s in {@code
     * activityTabModelSelectors} and pre-loaded closed {@link Tab}s from {@code
     * persistedTabStates}, sorted by {@link Tab#getId()} ascending (oldest first, most recently
     * created last).
     *
     * <p>Incognito / off-the-record, closing, destroyed, and {@link AppTabsPlaceholder} tabs are
     * skipped.
     *
     * @param profile Regular {@link Profile} shared by the app's regular {@link TabModel}s.
     * @param activityTabModelSelectors Live {@link TabModelSelector}s of active Custom Tab
     *     activities for the app/account.
     * @param persistedTabStates Closed regular tab entries deserialized from {@code tab_state_app}
     *     on a background thread.
     * @param activeTabId ID of the {@link Tab} to expose as current (for highlighting), or {@link
     *     Tab#INVALID_TAB_ID} for none. Ignored if no included {@link Tab} has this ID.
     * @return A newly constructed immutable {@link CustomTabAppTabModel}.
     */
    static CustomTabAppTabModel create(
            Profile profile,
            List<TabModelSelector> activityTabModelSelectors,
            List<PersistedAppTabState> persistedTabStates,
            @TabId int activeTabId) {
        ThreadUtils.assertOnUiThread();
        assert !profile.isOffTheRecord() : "CustomTabAppTabModel requires a regular Profile.";
        assert !profile.shutdownStarted()
                : "CustomTabAppTabModel requires a non-shutting-down Profile.";

        List<Tab> collectedTabs = new ArrayList<>();
        List<Tab> ownedTabs = new ArrayList<>();
        Set<@TabId Integer> seenTabIds = new HashSet<>();

        for (TabModelSelector selector : activityTabModelSelectors) {
            TabModel regularModel = selector.getModel(/* incognito= */ false);
            if (regularModel.isOffTheRecord()) {
                continue;
            }
            for (Tab tab : regularModel) {
                if (!isEligibleLiveRegularTab(tab)) {
                    continue;
                }
                if (!seenTabIds.add(tab.getId())) {
                    assert false : "Duplicate live Tab ID in CustomTabAppTabModel: " + tab.getId();
                    continue;
                }
                collectedTabs.add(tab);
            }
        }

        // TODO(crbug.com/586466888): Batch or incrementally create frozen Tabs asynchronously so
        // snapshots with many persisted tabs do not cause UI jank or ANRs.
        for (PersistedAppTabState persistedTab : persistedTabStates) {
            @TabId int tabId = persistedTab.tabId;
            if (tabId == Tab.INVALID_TAB_ID || !seenTabIds.add(tabId)) {
                continue;
            }
            Tab frozenTab =
                    createFrozenTab(profile, tabId, persistedTab.url, persistedTab.tabState);
            assert frozenTab.getId() == tabId;
            collectedTabs.add(frozenTab);
            ownedTabs.add(frozenTab);
        }

        collectedTabs.sort((t1, t2) -> Integer.compare(t1.getId(), t2.getId()));
        return new CustomTabAppTabModel(profile, collectedTabs, ownedTabs, activeTabId);
    }

    static CustomTabAppTabModel createDestroyedEmpty() {
        CustomTabAppTabModel model =
                new CustomTabAppTabModel(
                        /* profile= */ null,
                        Collections.emptyList(),
                        Collections.emptyList(),
                        Tab.INVALID_TAB_ID);
        model.mIsDestroyed = true;
        return model;
    }

    private static Tab createFrozenTab(
            Profile profile, @TabId int tabId, String url, @Nullable TabState tabState) {
        if (tabState != null
                && tabState.contentsState != null
                && tabState.contentsState.getMetadata() != null) {
            tabState.contentsState.setFallbackUrlForRestorationFailure(url);
            Tab tab =
                    TabBuilder.createFromFrozenState(profile)
                            .setId(tabId)
                            .setDelegateFactory(FROZEN_CCT_DELEGATE_FACTORY)
                            .setTabState(tabState)
                            .build();
            // TabImpl#initialize() overwrites Tab.INVALID_TIMESTAMP (TabState.TIMESTAMP_NOT_SET)
            // with System.currentTimeMillis(), so restore the unset sentinel.
            if (tabState.timestampMillis == TabState.TIMESTAMP_NOT_SET) {
                tab.setTimestampMillis(TabState.TIMESTAMP_NOT_SET);
            }
            return tab;
        }

        Tab fallbackTab =
                TabBuilder.createForLazyLoad(profile, new LoadUrlParams(url), /* title= */ null)
                        .setId(tabId)
                        .setLaunchType(TabLaunchType.FROM_RESTORE)
                        .setDelegateFactory(FROZEN_CCT_DELEGATE_FACTORY)
                        .build();
        long timestamp =
                (tabState != null && tabState.timestampMillis != TabState.TIMESTAMP_NOT_SET)
                        ? tabState.timestampMillis
                        : TabState.TIMESTAMP_NOT_SET;
        fallbackTab.setTimestampMillis(timestamp);
        return fallbackTab;
    }

    private CustomTabAppTabModel(
            @Nullable Profile profile,
            List<Tab> tabs,
            List<Tab> ownedTabs,
            @TabId int activeTabId) {
        mProfile = profile;
        mTabs = new ArrayList<>(tabs);
        mUnmodifiableTabs = Collections.unmodifiableList(mTabs);
        mOwnedTabs = new ArrayList<>(ownedTabs);
        mTabIdToIndex = new SparseIntArray(mTabs.size());
        for (int i = 0; i < mTabs.size(); i++) {
            @TabId int tabId = mTabs.get(i).getId();
            assert mTabIdToIndex.indexOfKey(tabId) < 0
                    : "Duplicate Tab ID in CustomTabAppTabModel: " + tabId;
            mTabIdToIndex.put(tabId, i);
        }
        mTabCountSupplier = ObservableSuppliers.createNonNull(mTabs.size());
        @Nullable Tab activeTab =
                activeTabId == Tab.INVALID_TAB_ID ? null : getTabById(activeTabId);
        mCurrentTabSupplier = ObservableSuppliers.createNullable(activeTab);
        mForegroundTabsSupplier =
                ObservableSuppliers.createNonNull(
                        activeTab != null ? List.of(activeTab) : Collections.emptyList());
    }

    /**
     * Returns whether {@code tab} is a live, regular (non-off-the-record) {@link Tab} eligible for
     * the app tab model: not closing, not destroyed, and not an {@link AppTabsPlaceholder}.
     */
    static boolean isEligibleLiveRegularTab(@Nullable Tab tab) {
        return tab != null
                && !tab.isOffTheRecord()
                && !tab.isClosing()
                && !tab.isDestroyed()
                && !AppTabsPlaceholder.is(tab);
    }

    private static UnsupportedOperationException unsupported() {
        return new UnsupportedOperationException(IMMUTABLE_MESSAGE);
    }

    /** Returns whether {@link #destroy()} has been called on this model. */
    public boolean isDestroyed() {
        return mIsDestroyed;
    }

    @Override
    public void destroy() {
        ThreadUtils.assertOnUiThread();
        if (mIsDestroyed) {
            return;
        }
        mIsDestroyed = true;
        // Clear lookups and the current tab before notifying the tab count, so observers never see
        // a stale (possibly destroyed) current tab once the count reaches 0. Destroy owned frozen
        // tabs last.
        mTabs.clear();
        mTabIdToIndex.clear();
        mCurrentTabSupplier.set(null);
        mForegroundTabsSupplier.set(Collections.emptyList());
        mTabCountSupplier.set(0);
        for (Tab tab : mOwnedTabs) {
            if (!tab.isDestroyed()) {
                tab.destroy();
            }
        }
        mOwnedTabs.clear();
    }

    // TabList implementation.

    @Deprecated
    @Override
    public boolean isIncognito() {
        return false;
    }

    @Override
    public boolean isOffTheRecord() {
        return false;
    }

    @Override
    public boolean isIncognitoBranded() {
        return false;
    }

    @Override
    public int index() {
        return indexOf(mCurrentTabSupplier.get());
    }

    @Override
    public int getCount() {
        return mTabs.size();
    }

    @Override
    public @Nullable Tab getTabAt(int index) {
        if (index < 0 || index >= mTabs.size()) {
            return null;
        }
        return mTabs.get(index);
    }

    @Override
    public int indexOf(@Nullable Tab tab) {
        if (tab == null) {
            return INVALID_TAB_INDEX;
        }
        int idx = mTabIdToIndex.get(tab.getId(), INVALID_TAB_INDEX);
        return (idx != INVALID_TAB_INDEX && mTabs.get(idx) == tab) ? idx : INVALID_TAB_INDEX;
    }

    @Override
    public Iterator<Tab> iterator() {
        return mUnmodifiableTabs.iterator();
    }

    // TabModel implementation.

    @Override
    public @TabModelType int getTabModelType() {
        // TODO(crbug.com/586466888): Consider adding a dedicated TabModelType if callers need to
        // distinguish CustomTabAppTabModel from headless read-only models.
        // Intentional stop-gap: CustomTabAppTabModel is a read-only snapshot that mixes live CCT
        // tabs (with WebContents) and dormant frozen tabs; HEADLESS is the closest read-only type.
        return TabModelType.HEADLESS;
    }

    @Override
    public @Nullable Profile getProfile() {
        return mProfile;
    }

    @Override
    public void associateWithBrowserWindow(
            JniPtr<NativeBrowserWindowInterface> nativeAndroidBrowserWindow) {}

    @Override
    public void dissociateWithBrowserWindow() {}

    @Override
    public @Nullable Tab getTabById(@TabId int tabId) {
        int idx = mTabIdToIndex.get(tabId, INVALID_TAB_INDEX);
        return idx != INVALID_TAB_INDEX ? mTabs.get(idx) : null;
    }

    @Override
    public TabRemover getTabRemover() {
        return IMMUTABLE_TAB_REMOVER;
    }

    @Override
    public @Nullable Tab getNextTabIfClosed(@TabId int id, boolean uponExit) {
        return null;
    }

    @Override
    public boolean supportsPendingClosures() {
        return false;
    }

    @Override
    public boolean isClosurePending(@TabId int tabId) {
        return false;
    }

    @Override
    public void commitAllTabClosures() {
        throw unsupported();
    }

    @Override
    public void commitTabClosure(@TabId int tabId) {
        throw unsupported();
    }

    @Override
    public void cancelTabClosure(@TabId int tabId) {
        throw unsupported();
    }

    @Override
    public int[] restoreClosedTabsForUndo(
            UndoClosureSnapshot snapshot,
            boolean reselect,
            @Nullable TabGroupUiActionHandler tabGroupUiActionHandler) {
        throw unsupported();
    }

    @Override
    public void openMostRecentlyClosedEntry() {
        throw unsupported();
    }

    @Override
    public @RecentlyClosedEntryType int getMostRecentlyClosedEntryType() {
        return RecentlyClosedEntryType.NONE;
    }

    @Override
    public long getMostRecentClosureTime() {
        return TabModel.INVALID_TIMESTAMP;
    }

    @Override
    public TabList getComprehensiveModel() {
        return this;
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
        return () -> NextTabPolicy.HIERARCHICAL;
    }

    @Override
    public void setIndex(int i, @TabSelectionType int type) {
        throw unsupported();
    }

    @Override
    public boolean isActiveModel() {
        return false;
    }

    @Override
    public void moveTab(@TabId int id, int newIndex) {
        throw unsupported();
    }

    @Override
    public void pinTab(int tabId, boolean showUngroupDialog) {
        throw unsupported();
    }

    @Override
    public void unpinTab(int tabId) {
        throw unsupported();
    }

    @Override
    public NonNullObservableSupplier<Integer> getTabCountSupplier() {
        return mTabCountSupplier;
    }

    @Override
    public TabCreator getTabCreator() {
        throw unsupported();
    }

    @Override
    public void addTab(
            Tab tab, int index, @TabLaunchType int type, @TabCreationState int creationState) {
        throw unsupported();
    }

    @Override
    public void broadcastSessionRestoreComplete() {
        throw unsupported();
    }

    @Override
    public void setTabsMultiSelected(Set<Integer> tabIds, boolean isSelected) {
        throw unsupported();
    }

    @Override
    public void clearMultiSelection(boolean notifyObservers) {
        throw unsupported();
    }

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

    // Custom Tabs do not support pinning; tabs are ordered strictly by tab ID ascending.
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
    public void setMuteSetting(List<Tab> tabs, boolean mute) {
        throw unsupported();
    }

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
        throw unsupported();
    }

    @Override
    public void addObserver(TabModelObserver observer) {}

    @Override
    public void removeObserver(TabModelObserver observer) {}

    @Override
    public void addTabGroupObserver(TabGroupObserver observer) {}

    @Override
    public void removeTabGroupObserver(TabGroupObserver observer) {}

    @Deprecated
    @Override
    public List<Tab> getRepresentativeTabList() {
        return mUnmodifiableTabs;
    }

    @Deprecated
    @Override
    public int getIndividualTabAndGroupCount() {
        return mTabs.size();
    }

    @Deprecated
    @Override
    public @Nullable Tab getRepresentativeTabAt(int index) {
        return getTabAt(index);
    }

    @Deprecated
    @Override
    public int representativeIndexOf(@Nullable Tab tab) {
        return indexOf(tab);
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
    public List<Tab> getRelatedTabList(@TabId int tabId) {
        Tab tab = getTabById(tabId);
        return tab != null ? Collections.singletonList(tab) : Collections.emptyList();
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
        return INVALID_TAB_INDEX;
    }

    @Deprecated
    @Override
    public @TabId int getGroupLastShownTabId(@Nullable TabGroupId tabGroupId) {
        return Tab.INVALID_TAB_ID;
    }

    @Override
    public void moveGroupToIndex(TabGroupId tabGroupId, int newIndex) {
        throw unsupported();
    }

    @Override
    public void createSingleTabGroup(Tab tab) {
        throw unsupported();
    }

    @Override
    public void createTabGroupForTabGroupSync(List<Tab> tabs, TabGroupId tabGroupId) {
        throw unsupported();
    }

    @Override
    public void mergeListOfTabsToGroup(
            List<Tab> tabs,
            Tab destinationTab,
            @Nullable Integer indexInGroup,
            @TabGroupMergeNotificationType int notify) {
        throw unsupported();
    }

    @Override
    public void mergeListOfTabsToExistingGroup(
            List<Tab> tabs,
            TabGroupId destinationGroupId,
            @Nullable Integer indexInGroup,
            @TabGroupMergeNotificationType int notify) {
        throw unsupported();
    }

    @Override
    public TabUngrouper getTabUngrouper() {
        return IMMUTABLE_TAB_UNGROUPER;
    }

    @Override
    public void performUndoGroupOperation(UndoGroupMetadata undoGroupMetadata) {
        throw unsupported();
    }

    @Override
    public void undoGroupOperationExpired(UndoGroupMetadata undoGroupMetadata) {
        throw unsupported();
    }

    @Override
    public Set<TabGroupId> getAllTabGroupIds() {
        return Collections.emptySet();
    }

    @Override
    public boolean isTabStateInitialized() {
        return !mIsDestroyed;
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
    public void setTabGroupTitle(TabGroupId tabGroupId, String title) {
        throw unsupported();
    }

    @Override
    public void deleteTabGroupTitle(TabGroupId tabGroupId) {
        throw unsupported();
    }

    @Override
    public int getTabGroupColor(TabGroupId tabGroupId) {
        return TabGroupColorUtils.INVALID_COLOR_ID;
    }

    @Override
    public @TabGroupColorId int getTabGroupColorWithFallback(TabGroupId tabGroupId) {
        return TabGroupColorId.GREY;
    }

    @Override
    public void setTabGroupColor(TabGroupId tabGroupId, @TabGroupColorId int color) {
        throw unsupported();
    }

    @Override
    public boolean getTabGroupCollapsed(TabGroupId tabGroupId) {
        return false;
    }

    @Override
    public void setTabGroupCollapsed(TabGroupId tabGroupId, boolean isCollapsed, boolean animate) {
        throw unsupported();
    }

    @Override
    public void unsplit(SplitTabId splitTabId) {
        throw unsupported();
    }

    @Override
    public void updateTabInSplit(Tab tabInSplit, Tab tabToMove, @SplitUpdateType int updateType) {
        throw unsupported();
    }

    @Override
    public void reverseSplit(SplitTabId splitTabId) {
        throw unsupported();
    }

    @Override
    public void setSplitTabVisualData(SplitTabId splitTabId, SplitTabVisualData visualData) {
        throw unsupported();
    }

    @Override
    public @Nullable SplitTabId createSplit(List<Tab> tabs, SplitTabVisualData visualData) {
        throw unsupported();
    }

    @Override
    public @Nullable SplitTabData getSplitTabData(SplitTabId splitTabId) {
        return null;
    }

    @Override
    public Set<SplitTabId> listSplits() {
        return Collections.emptySet();
    }
}
