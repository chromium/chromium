// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.tabmodel;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.tabmodel.TabPersistenceUtils.shouldSkipTab;

import android.text.TextUtils;
import android.util.SparseBooleanArray;

import androidx.annotation.IntDef;

import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.actor.BackgroundTabRestorationHelper;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.ScopedStorageBatch;
import org.chromium.chrome.browser.tab.StorageLoadedData;
import org.chromium.chrome.browser.tab.StorageLoadedData.LoadedTabState;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabState;
import org.chromium.chrome.browser.tab.TabStateStorageFlagHelper;
import org.chromium.chrome.browser.tab.WebContentsState;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabGroupVisualDataStore;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.browser.tabmodel.TabOrchestratorType;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.url.GURL;

import java.lang.annotation.ElementType;
import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.lang.annotation.Target;
import java.util.Collections;
import java.util.Set;
import java.util.function.Predicate;
import java.util.function.Supplier;

/** Manages the tab restoration process after loading tabs from storage. */
@NullMarked
class TabRestorer {
    private static final int RESTORE_BATCH_SIZE = 5;

    @IntDef({
        State.EMPTY,
        State.RESTORE_ONCE_LOADED,
        State.ACTIVE_TAB_RESTORED,
        State.LOADED,
        State.RESTORING,
        State.CANCELLED,
        State.FINISHING,
        State.FINISHED
    })
    @Target(ElementType.TYPE_USE)
    @Retention(RetentionPolicy.SOURCE)
    private @interface State {
        // No data to restore tabs has been loaded.
        int EMPTY = 0;
        // Restore once loaded.
        int RESTORE_ONCE_LOADED = 1;
        // Active tab has been restored from cache.
        int ACTIVE_TAB_RESTORED = 2;
        // Data to restore tabs has been loaded.
        int LOADED = 3;
        // Tab restore is in progress.
        int RESTORING = 4;
        // Tab restore is cancelled.
        int CANCELLED = 5;
        // Tab restore is finished, but the finish signals have not been sent yet.
        int FINISHING = 6;
        // Tab restore is finished and all finish signals have been sent.
        int FINISHED = 7;
    }

    interface TabRestorerDelegate {
        /**
         * Called when all the data is loaded. This is guaranteed to be called before onCancelled or
         * onFinished.
         *
         * @param incognito Whether the data is for incognito tabs.
         * @param restoredTabCount The number of tabs that were restored.
         */
        void onDataLoaded(boolean incognito, int restoredTabCount);

        /**
         * Called when the tab restorer is cancelled. It is guaranteed that only one of onCancelled
         * or onFinished will be called.
         *
         * @param incognito Whether the tab restorer is for incognito tabs.
         */
        void onCancelled(boolean incognito);

        /**
         * Called when all tabs have been created. It is guaranteed that only one of onCancelled or
         * onFinished will be called.
         *
         * @param incognito Whether the tab restorer is for incognito tabs.
         */
        void onFinished(boolean incognito);

        /**
         * Called when the active tab has been restored.
         *
         * @param incognito Whether the active tab is incognito.
         */
        void onActiveTabRestored(boolean incognito);

        /**
         * Called when the details of a tab have been read.
         *
         * @see TabPersistentStoreObserver#onDetailsRead
         */
        void onDetailsRead(
                int index,
                @TabId int tabId,
                String url,
                boolean isStandardActiveIndex,
                boolean isIncognitoActiveIndex,
                boolean isIncognito,
                boolean fromMerge);
    }

    private final @TabOrchestratorType int mOrchestratorType;
    private final boolean mIncognito;
    private final boolean mIsAuthoritative;
    private final TabRestorerDelegate mDelegate;
    private final TabCreator mTabCreator;
    private final Supplier<ScopedStorageBatch> mBatchFactory;
    private final TabModelSelector mTabModelSelector;
    private final SparseBooleanArray mTabIdsToIgnore = new SparseBooleanArray();
    private @Nullable Set<@TabId Integer> mBackgroundTabIds;
    private Set<@TabId Integer> mRemainingBackgroundTabIds = Collections.emptySet();
    private final boolean mIsFromRecreating;

    private @State int mState = State.EMPTY;
    private @Nullable StorageLoadedData mData;
    private @Nullable Profile mProfile;
    private boolean mRestoreActiveTabImmediately;
    private @Nullable @TabId Integer mCachedRestoredActiveTabId;
    private int mRestoreFilteredTabCount;

    /**
     * Track the index we are restoring the next tab from. This is done globally so that {@link
     * #restoreTabStateForUrl(String)} and {@link #restoreTabStateForId(int)} can exclude tabs that
     * have already been restored.
     */
    private int mIndex;

    /**
     * @param orchestratorType The orchestrator type for this restorer.
     * @param incognito Whether the tab restorer is for incognito tabs.
     * @param delegate The delegate to notify when the tab restorer for certain events.
     * @param tabCreator The tab creator to use to create tabs. Non-authoritative mode requires a
     *     non-materializing creator (e.g., {@code AccumulatingTabCreator}) when {@link
     *     TabState#contentsState} is null.
     * @param batchFactory The factory to create scoped storage batches.
     * @param tabModelSelector The tab model selector.
     * @param isFromRecreating Whether the current activity is launched from recreating.
     * @param isAuthoritative Whether this restorer is authoritative.
     */
    TabRestorer(
            @TabOrchestratorType int orchestratorType,
            boolean incognito,
            TabRestorerDelegate delegate,
            TabCreator tabCreator,
            Supplier<ScopedStorageBatch> batchFactory,
            TabModelSelector tabModelSelector,
            boolean isFromRecreating,
            boolean isAuthoritative) {
        mOrchestratorType = orchestratorType;
        mIncognito = incognito;
        mDelegate = delegate;
        mTabCreator = tabCreator;
        mBatchFactory = batchFactory;
        mTabModelSelector = tabModelSelector;
        mIsFromRecreating = isFromRecreating;
        mIsAuthoritative = isAuthoritative;
    }

    /**
     * Should be called when the active tab for this model has been loaded from the cache.
     *
     * @param loadedTabState The tab state loaded from storage.
     */
    public void onCachedActiveTabLoaded(LoadedTabState loadedTabState) {
        TabState tabState = loadedTabState.tabState;
        if (mState == State.CANCELLED || mState >= State.LOADED) {
            return;
        }

        if (mState == State.EMPTY) {
            mState = State.ACTIVE_TAB_RESTORED;
        }

        mTabIdsToIgnore.put(loadedTabState.tabId, true);
        ensureBackgroundTabIdsFetched();

        int tabCount = mTabModelSelector.getModel(mIncognito).getCount();
        maybeRestoreTab(
                tabState,
                loadedTabState.tabId,
                tabCount,
                /* isActiveTab= */ true,
                /* allowSkip= */ false);
        mCachedRestoredActiveTabId = loadedTabState.tabId;
    }

    /**
     * Called when the tab state storage service has finished loading tabs from storage.
     *
     * @param data The data loaded from storage.
     */
    public void onDataLoaded(StorageLoadedData data) {
        mData = data;
        if (TabStateStorageFlagHelper.isStorageAuthoritative()) {
            // Capture the regular model's profile now so cleanupStorageLoadedData() can still
            // remove cached groups even if the tab model selector is destroyed while finishing.
            mProfile = mTabModelSelector.getModel(/* incognito= */ false).getProfile();
        }
        int restoredTabCount = data.getLoadedTabStates().length;

        ensureBackgroundTabIdsFetched();
        mRemainingBackgroundTabIds =
                BackgroundTabRestorationHelper.claimRemainingBackgroundTabIds(
                        mOrchestratorType, mTabModelSelector, mIncognito, mIsAuthoritative);

        // Special case for when cancellation happened during loading. In this case we cancel as
        // soon as loading has finished.
        if (mState == State.CANCELLED) {
            mDelegate.onDataLoaded(mIncognito, restoredTabCount);
            cancelInternal();
            return;
        }

        // Start was already called before the load finished. Start immediately.
        if (mState == State.RESTORE_ONCE_LOADED) {
            mState = State.LOADED;
            mDelegate.onDataLoaded(mIncognito, restoredTabCount);
            start(mRestoreActiveTabImmediately);
            return;
        }

        assert mState == State.EMPTY || mState == State.ACTIVE_TAB_RESTORED;
        mState = State.LOADED;
        mDelegate.onDataLoaded(mIncognito, restoredTabCount);
    }

    /**
     * Start the tab restoration process.
     *
     * <p>This should only be called after {@link #onDataLoaded(StorageLoadedData)} has been called.
     *
     * @param restoreActiveTabImmediately Whether the active tab should be restored immediately. If
     *     false another tab may have already been created and activated so this restores the
     *     persisted active tab in batch order without changing UI selection, while still exempting
     *     it from NTP skip filtering.
     */
    public void start(boolean restoreActiveTabImmediately) {
        mRestoreActiveTabImmediately = restoreActiveTabImmediately;

        // If load is not finished yet, schedule restore to start as soon as it finishes.
        if (mState == State.EMPTY || mState == State.ACTIVE_TAB_RESTORED) {
            mState = State.RESTORE_ONCE_LOADED;
            return;
        }
        if (mState != State.LOADED) return;

        mState = State.RESTORING;

        // If there are no tabs to restore, we can finish immediately.
        assert mData != null;
        if (mData.getLoadedTabStates().length == 0) {
            // Cleanup as soon as possible rather than posting.
            mState = State.FINISHING; // Skip assert for an invalid transition.
            onFinished();
            return;
        }

        // Synchronously restore the active tab if requested as there is no other tab already open
        // and doing this in a posted task would block user interaction with the app until finished.
        if (restoreActiveTabImmediately && !wasActiveTabRestoredFromCache()) {
            restoreActiveTabFromData();
        } else {
            // Post this task as there is an assumption that another tab is already open and this
            // operation is not blocking user interaction.
            PostTask.postTask(TaskTraits.UI_DEFAULT, this::restoreNextBatchOfTabs);
        }
    }

    /**
     * If a tab with the matching URL exists in the remaining tabs to restore this will immediately
     * restore that tab. This is relatively expensive as it requires parsing the entire tab state
     * for each tab. Note that this does not consider already restored tabs. Restoration will resume
     * normally after this, but if a tab was restored by this method it will not be restored a
     * second time.
     *
     * @param url The URL to restore the tab state for.
     * @return Whether a tab was restored.
     */
    public boolean restoreTabStateForUrl(String url) {
        if (url.isEmpty()) return false;
        return restoreTabStateByPredicate(
                loadedTabState -> matchesUrl(loadedTabState.tabState, url));
    }

    /**
     * If a tab with the matching ID exists in the remaining tabs to restore this will immediately
     * restore that tab. Note that this does not consider already restored tabs. Restoration will
     * resume normally after this, but if a tab was restored by this method it will not be restored
     * a second time.
     *
     * @param tabId The tab ID to restore the tab state for.
     * @return Whether a tab was restored.
     */
    public boolean restoreTabStateForId(@TabId int tabId) {
        return restoreTabStateByPredicate(loadedTabState -> loadedTabState.tabId == tabId);
    }

    /**
     * Cancels the tab restoration process. If loading has not finished, the cancel logic will run
     * after loading has finished.
     */
    public void cancel() {
        if (mState == State.CANCELLED || mState == State.FINISHING || mState == State.FINISHED) {
            return;
        }

        mState = State.CANCELLED;
        // This may no-op if the load hasn't finished yet, it will be completed when the load
        // finishes instead so the memory used by the StorageLoadedData can be released.
        cancelInternal();
    }

    private void ensureBackgroundTabIdsFetched() {
        if (mBackgroundTabIds == null) {
            mBackgroundTabIds =
                    BackgroundTabRestorationHelper.fetchBackgroundTabIds(
                            mOrchestratorType, mTabModelSelector, mIncognito, mIsAuthoritative);
        }
    }

    private void cancelInternal() {
        mBackgroundTabIds = Collections.emptySet();
        mRemainingBackgroundTabIds = Collections.emptySet();
        if (mData != null) {
            // Delegate still needs access to the StorageLoadedData before it is cleaned up.
            mDelegate.onCancelled(mIncognito);
            cleanupStorageLoadedData();
        }
    }

    private void postTaskToFinish() {
        mState = State.FINISHING;
        PostTask.postTask(TaskTraits.UI_DEFAULT, this::onFinished);
    }

    /** Called when the tab restoration process has finished. */
    private void onFinished() {
        if (mState == State.CANCELLED || mState == State.FINISHED) return;

        assert mState == State.FINISHING;
        mState = State.FINISHED;

        BackgroundTabRestorationHelper.restoreRemainingBackgroundTabs(
                mOrchestratorType, mTabModelSelector, mRemainingBackgroundTabIds, mIsAuthoritative);

        mBackgroundTabIds = Collections.emptySet();
        mRemainingBackgroundTabIds = Collections.emptySet();

        // Delegate still needs access to the StorageLoadedData before it is cleaned up.
        mDelegate.onFinished(mIncognito);
        cleanupStorageLoadedData();

        RecordHistogram.recordCount1000Histogram(
                "Tabs.TabStateStore.FilteredTabCount", mRestoreFilteredTabCount);
    }

    /** Cleans up the {@link StorageLoadedData}. */
    private void cleanupStorageLoadedData() {
        assumeNonNull(mData);
        Profile profile = mProfile;
        mProfile = null;
        if (TabStateStorageFlagHelper.isStorageAuthoritative()
                && profile != null
                && !profile.shutdownStarted()) {
            TabGroupVisualDataStore.removeCachedGroups(profile, mData.getGroupsData());
        }

        if (mState != State.CANCELLED) {
            for (LoadedTabState loadedTabState : mData.getLoadedTabStates()) {
                assert mTabIdsToIgnore.get(loadedTabState.tabId)
                        : "Not all tabs were restored or ignored";
            }
        }

        mData.destroy();
        mData = null;
    }

    private boolean restoreTabStateByPredicate(Predicate<LoadedTabState> predicate) {
        if (mData == null
                || mState == State.CANCELLED
                || mState == State.FINISHING
                || mState == State.FINISHED) {
            return false;
        }

        LoadedTabState[] loadedTabStates = mData.getLoadedTabStates();
        for (int i = mIndex; i < loadedTabStates.length; i++) {
            LoadedTabState loadedTabState = loadedTabStates[i];
            if (!mTabIdsToIgnore.get(loadedTabState.tabId) && predicate.test(loadedTabState)) {
                restoreTab(
                        loadedTabState,
                        /* loadedIndex= */ i,
                        /* isActive= */ false,
                        /* allowSkip= */ false);
                return true;
            }
        }
        return false;
    }

    /**
     * Restores the active tab from {@code data}. This will not restore the active tab is it was
     * already restored from the cache. Will post a task to restore the next batch if there are more
     * tabs to restore otherwise will signal the end of restoration.
     */
    private void restoreActiveTabFromData() {
        if (mState == State.CANCELLED) return;
        assert mState == State.RESTORING;

        assert mData != null;
        LoadedTabState[] loadedTabStates = mData.getLoadedTabStates();
        assert loadedTabStates.length > 0;

        int activeTabIndex = mData.getActiveTabIndex();
        int restoredActiveTabIndex =
                (activeTabIndex >= 0 && activeTabIndex < loadedTabStates.length)
                        ? activeTabIndex
                        : 0;
        LoadedTabState activeTabState = loadedTabStates[restoredActiveTabIndex];
        restoreTab(
                activeTabState,
                restoredActiveTabIndex,
                /* isActive= */ true,
                /* allowSkip= */ false);

        if (loadedTabStates.length == 1) {
            postTaskToFinish();
            return;
        }
        PostTask.postTask(TaskTraits.UI_DEFAULT, this::restoreNextBatchOfTabs);
    }

    /**
     * Restores a single tab.
     *
     * @param loadedTabState The tab state to restore.
     * @param loadedIndex The index of the tab in {@link #mData}.
     * @param isActive Whether the tab should be selected as the active tab.
     * @param allowSkip Whether skippable clean NTPs may be filtered out during restore.
     */
    private void restoreTab(
            LoadedTabState loadedTabState, int loadedIndex, boolean isActive, boolean allowSkip) {
        assert mState == State.RESTORING;

        @TabId int tabId = loadedTabState.tabId;
        if (mTabIdsToIgnore.get(tabId)) return;

        assert mData != null;
        mTabIdsToIgnore.put(tabId, true);
        assert mCachedRestoredActiveTabId == null || tabId != mCachedRestoredActiveTabId;

        assert loadedIndex >= mRestoreFilteredTabCount;
        boolean isPersistedActiveTab = isActive || loadedIndex == mData.getActiveTabIndex();
        // Place the active tab at index 0 ahead of batch restoration (matching
        // TabPersistentStoreImpl) so pre- and post-active batch tabs stay in relative order
        // around it after preceding NTP filtering, even when startup tabs already exist.
        int targetIndex = isActive ? 0 : loadedIndex - mRestoreFilteredTabCount;
        Tab tab =
                maybeRestoreTab(
                        loadedTabState.tabState,
                        tabId,
                        targetIndex,
                        isActive,
                        allowSkip && !isPersistedActiveTab);
        if (tab == null) {
            return;
        }

        boolean isIncognito = mIncognito;
        mDelegate.onDetailsRead(
                targetIndex,
                tabId,
                tab.getUrl().getSpec(),
                /* isStandardActiveIndex= */ !isIncognito && isActive,
                /* isIncognitoActiveIndex= */ isIncognito && isActive,
                /* isIncognito= */ isIncognito,
                /* fromMerge= */ false);
    }

    /**
     * Restores the next batch of tabs from {@code mData}. Will post a task to restore the next
     * batch if there are more tabs to restore otherwise will signal the end of restoration.
     */
    private void restoreNextBatchOfTabs() {
        if (mState == State.CANCELLED) return;
        assert mState == State.RESTORING;

        int batchSize = RESTORE_BATCH_SIZE;

        assert mData != null;
        LoadedTabState[] loadedTabStates = mData.getLoadedTabStates();
        int finalIndex = loadedTabStates.length;

        boolean allowSkip = canSkipNtpTabs();
        try (ScopedStorageBatch batch = mBatchFactory.get()) {
            while (batchSize > 0 && mIndex < finalIndex) {
                LoadedTabState loadedTabState = loadedTabStates[mIndex];
                if (!mTabIdsToIgnore.get(loadedTabState.tabId)) {
                    restoreTab(loadedTabState, mIndex, /* isActive= */ false, allowSkip);
                }

                mIndex++;
                batchSize--;
            }
        }

        if (mIndex < finalIndex) {
            PostTask.postTask(TaskTraits.UI_DEFAULT, this::restoreNextBatchOfTabs);
        } else {
            postTaskToFinish();
        }
    }

    /**
     * Restores a tab from the given {@link TabState} or via reparenting. Returns null if the tab
     * could not be restored.
     */
    private @Nullable Tab maybeRestoreTab(
            TabState tabState, int tabId, int index, boolean isActiveTab, boolean allowSkip) {
        boolean isReparenting = mTabCreator.isReparenting(tabId);
        if (isReparenting) {
            Tab tab =
                    mTabCreator.createFrozenTab(tabState, tabId, index, TabLaunchType.FROM_RESTORE);
            if (tab != null) {
                if (tabState.contentsState != null
                        && tab.getWebContentsState() != tabState.contentsState) {
                    tabState.contentsState = null;
                }
                if (isActiveTab) {
                    TabModel model = mTabModelSelector.getModel(mIncognito);
                    TabModelUtils.setIndex(model, model.indexOf(tab));
                    mDelegate.onActiveTabRestored(mIncognito);
                }
            }
            return tab;
        }

        if (allowSkip && shouldSkipTab(tabState)) {
            mRestoreFilteredTabCount++;
            return null;
        }

        tabState.contentsState = normalizeContentsState(tabState.contentsState);

        Tab tab = null;
        if (BackgroundTabRestorationHelper.shouldIntercept(
                        mOrchestratorType, mIncognito, mIsAuthoritative)
                && mBackgroundTabIds != null
                && mBackgroundTabIds.contains(tabId)) {
            tab =
                    BackgroundTabRestorationHelper.maybeRestoreBackgroundTab(
                            mOrchestratorType,
                            mTabModelSelector,
                            tabId,
                            index,
                            tabState,
                            mIsAuthoritative);
            if (tab != null && tab.getId() != tabId) {
                mTabIdsToIgnore.put(tab.getId(), true);
            }
        }
        if (tab == null) {
            tab = restoreTabFromState(tabState, tabId, index);
        }

        if (isActiveTab && tab != null) {
            TabModel model = mTabModelSelector.getModel(mIncognito);
            TabModelUtils.setIndex(model, model.indexOf(tab));
            mDelegate.onActiveTabRestored(mIncognito);
        }
        return tab;
    }

    private @Nullable Tab restoreTabFromState(TabState tabState, int tabId, int index) {
        GURL validUrl = GURL.isEmptyOrInvalid(tabState.url) ? null : tabState.url;
        if (validUrl == null) {
            if (tabState.contentsState == null) return null;
            return createFrozenTab(tabState, tabId, index);
        }
        if (!mIsAuthoritative) {
            return createFrozenTab(tabState, tabId, index);
        }

        if (tabState.contentsState != null
                && TextUtils.isEmpty(tabState.contentsState.getVirtualUrlFromState())) {
            tabState.contentsState = null;
        }
        if (tabState.contentsState != null) {
            return createFrozenTab(tabState, tabId, index);
        }

        tabState.contentsState = synthesizeWebContentsState(validUrl);
        return tabState.contentsState != null
                ? createFrozenTab(tabState, tabId, index)
                : createTabWithoutContentsState(validUrl, index);
    }

    /**
     * Synthesizes a single-navigation {@link WebContentsState} for a tab being restored when {@link
     * TabState#contentsState} is null.
     */
    private @Nullable WebContentsState synthesizeWebContentsState(GURL url) {
        TabModel model = mTabModelSelector.getModel(mIncognito);
        Profile profile = model.getProfile();
        if (profile == null) return null;

        WebContentsState synthesizedState =
                WebContentsState.createSingleNavigationWebContentsState(
                        profile,
                        /* title= */ "",
                        LoadUrlParams.createOpaqueRendererInitiatedParams(url));
        return normalizeContentsState(synthesizedState);
    }

    /** Creates a Tab from the given URL when tabState.contentsState is null. */
    private @Nullable Tab createTabWithoutContentsState(GURL url, int index) {
        return mTabCreator.createNewTab(
                LoadUrlParams.createOpaqueRendererInitiatedParams(url),
                TabLaunchType.FROM_RESTORE,
                /* parent= */ null,
                index);
    }

    /**
     * Creates a frozen Tab from {@code tabState}. Non-authoritative mode may pass a null {@link
     * TabState#contentsState} with a valid URL, which requires a non-materializing {@link
     * TabCreator}.
     */
    private @Nullable Tab createFrozenTab(TabState tabState, int tabId, int index) {
        assert !mIsAuthoritative || tabState.contentsState != null;

        GURL url = tabState.url;
        if (tabState.contentsState != null && !GURL.isEmptyOrInvalid(url)) {
            tabState.contentsState.setFallbackUrlForRestorationFailure(url.getSpec());
        }
        return mTabCreator.createFrozenTab(tabState, tabId, index, TabLaunchType.FROM_RESTORE);
    }

    private boolean wasActiveTabRestoredFromCache() {
        return mCachedRestoredActiveTabId != null;
    }

    private boolean canSkipNtpTabs() {
        // Recreating restores non-active NTPs; archived models contain frozen tabs that legacy
        // persistence never skips.
        return !mIsFromRecreating && mOrchestratorType != TabOrchestratorType.ARCHIVED;
    }

    private static @Nullable WebContentsState normalizeContentsState(
            @Nullable WebContentsState contentsState) {
        if (contentsState == null) return null;
        if (contentsState.buffer().limit() == 0
                || contentsState.version() < WebContentsState.MIN_SUPPORTED_VERSION) {
            return null;
        }
        return contentsState;
    }

    private static boolean matchesUrl(TabState tabState, String url) {
        WebContentsState contentsState = normalizeContentsState(tabState.contentsState);
        String stateUrl = contentsState != null ? contentsState.getVirtualUrlFromState() : null;
        if (!TextUtils.isEmpty(stateUrl)) {
            return url.equals(stateUrl);
        }
        GURL tabUrl = tabState.url;
        return !GURL.isEmptyOrInvalid(tabUrl) && url.equals(tabUrl.getSpec());
    }
}
