// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.tabmodel;

import static org.chromium.build.NullUtil.assumeNonNull;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.Log;
import org.chromium.base.ObserverList;
import org.chromium.base.TriStateUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.annotations.EnsuresNonNull;
import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.app.tabmodel.CombinedTabRestorer.CombinedTabRestorerDelegate;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileTokenProvider;
import org.chromium.chrome.browser.profiles.proto.ProfileTokenProtos.ProfileToken;
import org.chromium.chrome.browser.session_crypto.SessionStateCryptor;
import org.chromium.chrome.browser.tab.ScopedStorageBatch;
import org.chromium.chrome.browser.tab.StorageLoadedData;
import org.chromium.chrome.browser.tab.StorageLoadedData.LoadedTabState;
import org.chromium.chrome.browser.tab.StorageLoadedData.StorageLoadWarning;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab.TabStateAttributes;
import org.chromium.chrome.browser.tab.TabStateAttributes.DirtinessState;
import org.chromium.chrome.browser.tab.TabStateAttributesRegistry;
import org.chromium.chrome.browser.tab.TabStateStorageService;
import org.chromium.chrome.browser.tab.TabStateStorageServiceFactory;
import org.chromium.chrome.browser.tabmodel.PersistentStoreMigrationManager;
import org.chromium.chrome.browser.tabmodel.PersistentStoreMigrationManager.StoreType;
import org.chromium.chrome.browser.tabmodel.TabCreatorManager;
import org.chromium.chrome.browser.tabmodel.TabModelObserver;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorTabRegistrationObserver;
import org.chromium.chrome.browser.tabmodel.TabOrchestratorType;
import org.chromium.chrome.browser.tabmodel.TabPersistencePolicy;
import org.chromium.chrome.browser.tabmodel.TabPersistenceUtils;
import org.chromium.chrome.browser.tabmodel.TabPersistentStore;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;

import java.util.List;

/** Orchestrates saving of tabs to the {@link TabStateStorageService}. */
@NullMarked
public class TabStateStore implements TabPersistentStore {
    private static final String TAG = "TabStateStore";
    private static final String RESTORED_TAB_COUNT_DELTA =
            "Tabs.TabStateStore.InternalTabCountDelta.";

    private @MonotonicNonNull TabStateStorageService mTabStateStorageService;
    private final @TabOrchestratorType int mOrchestratorType;
    private final PersistentStoreMigrationManager mMigrationManager;
    private final TabCreatorManager mTabCreatorManager;
    private final TabModelSelector mTabModelSelector;
    private final String mWindowTag;
    private final ProfileToken mProfileToken;

    private final TabCountTracker mTabCountTracker;
    private final ModelTrackingOrchestrator.Factory mOrchestratorFactory;
    private final TabPersistencePolicy mTabPersistencePolicy;
    private final @Nullable SessionStateCryptor mSessionStateCryptor;
    private final boolean mIsAuthoritative;
    private final TabStateAttributes.Observer mAttributesObserver =
            this::onTabStateDirtinessChanged;
    private final ObserverList<TabPersistentStoreObserver> mObservers = new ObserverList<>();
    private final ActiveTabCache mActiveTabCache;
    private final boolean mIsFromRecreating;
    private @MonotonicNonNull ModelTrackingOrchestrator mModelTrackingManager;
    private boolean mHasSessionStateCryptor;

    private @Nullable TabModelSelectorTabRegistrationObserver mTabRegistrationObserver;
    private @Nullable CombinedTabRestorer mCombinedTabRestorer;
    private @Nullable CombinedTabRestorer mMergeCombinedTabRestorer;
    private int mRestoredTabCount;
    private boolean mIsDestroyed;
    private boolean mHasLoadWarnings;
    private boolean mIsRestoreFinished;
    private boolean mIsAuthoritativeStateLoaded;
    private boolean mShadowPostRestoreInitialized;

    private final TabModelObserver mTabModelObserver =
            new TabModelObserver() {
                @Override
                public void onTabCloseUndone(List<Tab> tabs, boolean isAllTabs) {
                    if (tabs.isEmpty()) return;
                    updateTabCountForModel(tabs.get(0).isOffTheRecord());
                }

                @Override
                public void tabClosureUndone(Tab tab) {
                    updateTabCountForModel(tab.isOffTheRecord());
                }

                @Override
                public void willCloseTabs(List<Tab> tabs, boolean isAllTabs, boolean allowUndo) {
                    if (!isAllTabs) return;
                    cancelLoadingTabs(tabs.get(0).isOffTheRecord());
                }
            };

    private class InnerRegistrationObserver
            implements TabModelSelectorTabRegistrationObserver.Observer {
        @Override
        public void onTabRegistered(Tab tab) {
            TabStateStore.this.onTabRegistered(tab);
        }

        @Override
        public void onTabUnregistered(Tab tab) {
            TabStateStore.this.onTabUnregistered(tab);
        }
    }

    private final CombinedTabRestorerDelegate mCombinedTabRestorerDelegate =
            new CombinedTabRestorerDelegate() {
                @Override
                public void onLoadFinished(int loadedTabCount) {
                    onAllDataLoaded(loadedTabCount);
                }

                @Override
                public void onCancelled() {
                    if (mIsDestroyed) return;

                    mCombinedTabRestorer = null;
                    mIsRestoreFinished = true;

                    if (mIsAuthoritative) {
                        assumeNonNull(mModelTrackingManager).onRestoreCancelled();
                    } else {
                        maybeCompleteShadowRestoreAndCatchUp();
                    }

                    for (TabPersistentStoreObserver observer : mObservers) {
                        observer.onStateLoaded();
                    }
                }

                @Override
                public void onCancelledForModel(boolean incognito) {
                    if (mIsDestroyed || !mIsAuthoritative) return;
                    assumeNonNull(mModelTrackingManager).onCancelledForModel(incognito);
                }

                @Override
                public void onRestoredForModel(boolean incognito) {
                    if (mIsDestroyed || !mIsAuthoritative) return;
                    assumeNonNull(mModelTrackingManager).onRestoredForModel(incognito);
                }

                @Override
                public void onActiveTabRestored(boolean incognito) {
                    for (TabPersistentStoreObserver observer : mObservers) {
                        observer.onActiveTabLoaded(incognito);
                    }
                }

                @Override
                public void onRestoreFinished() {
                    onFinishedCreatingAllTabs();
                }

                @Override
                public void onDetailsRead(
                        int index,
                        @TabId int tabId,
                        String url,
                        boolean isStandardActiveIndex,
                        boolean isIncognitoActiveIndex,
                        boolean isIncognito,
                        boolean fromMerge) {
                    for (TabPersistentStoreObserver observer : mObservers) {
                        observer.onDetailsRead(
                                index,
                                tabId,
                                url,
                                isStandardActiveIndex,
                                isIncognitoActiveIndex,
                                TriStateUtils.from(isIncognito),
                                fromMerge);
                    }
                }
            };

    /**
     * Creates an instance of {@link TabStateStore}.
     *
     * @param orchestratorType The orchestrator type for this store.
     * @param tabModelSelector The {@link TabModelSelector} to observe changes in. Regardless of the
     *     mode this store is in, this will be the real selector with real models. This should be
     *     treated as a read only object, no modifications should go through it.
     * @param windowTag The window tag to use for the window.
     * @param originalProfileToken The token of the regular profile.
     * @param tabCreatorManager Used to create new tabs on initial load. This may return real
     *     creators, or faked out creators if in non-authoritative mode.
     * @param tabPersistencePolicy The {@link TabPersistencePolicy} to use for the window.
     * @param migrationManager The migration manager for the window.
     * @param sessionStateCryptor The {@link SessionStateCryptor} to use for encryption. If null, it
     *     will not be possible to load/save off the record nodes.
     * @param tabCountTracker Tracks the number of tabs in the window.
     * @param orchestratorFactory The factory to create {@link ModelTrackingOrchestrator} instances.
     * @param activeTabCacheFactory The factory to create {@link ModelTrackingOrchestrator}
     *     instances.
     * @param isAuthoritative Whether the store is authoritative for the window.
     * @param isFromRecreating Whether the current activity is launched from recreating.
     */
    public TabStateStore(
            @TabOrchestratorType int orchestratorType,
            TabModelSelector tabModelSelector,
            String windowTag,
            ProfileToken originalProfileToken,
            TabCreatorManager tabCreatorManager,
            TabPersistencePolicy tabPersistencePolicy,
            PersistentStoreMigrationManager migrationManager,
            @Nullable SessionStateCryptor sessionStateCryptor,
            TabCountTracker tabCountTracker,
            ModelTrackingOrchestrator.Factory orchestratorFactory,
            ActiveTabCache.Factory activeTabCacheFactory,
            boolean isAuthoritative,
            boolean isFromRecreating) {
        mOrchestratorType = orchestratorType;
        mTabModelSelector = tabModelSelector;
        mWindowTag = windowTag;
        mProfileToken = originalProfileToken;
        mTabCreatorManager = tabCreatorManager;
        mTabPersistencePolicy = tabPersistencePolicy;
        mMigrationManager = migrationManager;
        mSessionStateCryptor = sessionStateCryptor;
        mIsAuthoritative = isAuthoritative;
        mOrchestratorFactory = orchestratorFactory;
        mTabCountTracker = tabCountTracker;
        mIsFromRecreating = isFromRecreating;

        // Begins fetching the active tab immediately.
        mActiveTabCache =
                activeTabCacheFactory.build(
                        mProfileToken, mWindowTag, mTabModelSelector, mSessionStateCryptor);
    }

    @Initializer
    @Override
    public void onNativeLibraryReady() {
        // Prevent calling this method again after initialization.
        if (mTabStateStorageService != null) return;

        Profile profile = mTabModelSelector.getModel(/* incognito= */ false).getProfile();
        assert profile != null;
        TabStateStorageService service = TabStateStorageServiceFactory.getForProfile(profile);
        assert service != null;
        mTabStateStorageService = service;

        if (mSessionStateCryptor != null) {
            byte[] key = mSessionStateCryptor.getKeyForTabStateStorage();
            if (key == null) {
                key = mTabStateStorageService.generateKey(mWindowTag);
                mSessionStateCryptor.setKeyForTabStateStorage(key);
            } else {
                mTabStateStorageService.setKey(mWindowTag, key);
            }
            mHasSessionStateCryptor = true;
        } else {
            mHasSessionStateCryptor = false;
        }

        if (mMigrationManager.shouldRazeStoreForWindow(mIsAuthoritative)) {
            clearCurrentWindow();
        }

        if (mIsAuthoritative) {
            mMigrationManager.onAuthoritativeStoreInitialized(StoreType.TAB_STATE_STORE);
        }

        mModelTrackingManager =
                mOrchestratorFactory.build(
                        mWindowTag,
                        mMigrationManager,
                        mTabModelSelector,
                        mActiveTabCache,
                        mHasSessionStateCryptor,
                        mIsAuthoritative,
                        mTabStateStorageService);

        mTabModelSelector.getModel(false).addObserver(mTabModelObserver);
        mTabModelSelector.getModel(true).addObserver(mTabModelObserver);
    }

    @Override
    public void saveState() {
        if (mIsDestroyed) return;
        assertInitialized();

        try (ScopedStorageBatch ignored = mTabStateStorageService.createBatch()) {
            saveTabIfNotClean(mTabModelSelector.getModel(false).getCurrentTabSupplier().get());
            if (mModelTrackingManager.isSynchronizerPresent(/* incognito= */ true)) {
                saveTabIfNotClean(mTabModelSelector.getModel(true).getCurrentTabSupplier().get());
            }

            mModelTrackingManager.drainDirtyTabs(/* incognito= */ false);
            mModelTrackingManager.drainDirtyTabs(/* incognito= */ true);

            mModelTrackingManager.flushPendingStructureSnapshot(/* incognito= */ false);
            mModelTrackingManager.flushPendingStructureSnapshot(/* incognito= */ true);
        }

        // If Chrome fully controlled its own lifecycle on Android we would block shutdown until the
        // DB task runner is flushed. The DB thread already has the BLOCK_SHUTDOWN trait, that does
        // not guarantee anything on Android; see https://crbug.com/40256943. A blocking wait
        // won't improve the background thread's chances of finishing and it would block other
        // shutdown work. The best we can do is manually boost the DB thread priority.
        mTabStateStorageService.boostPriority();
    }

    @Override
    public void loadState(boolean ignoreIncognitoFiles, boolean ignoreRegularFiles) {
        assertInitialized();

        ignoreIncognitoFiles |= !mHasSessionStateCryptor;
        mModelTrackingManager.setLoadIncognitoTabsOnStart(!ignoreIncognitoFiles);

        mRestoredTabCount = 0;
        if (!ignoreRegularFiles) {
            mRestoredTabCount += mTabCountTracker.getRestoredTabCount(/* incognito= */ false);
        }
        if (!ignoreIncognitoFiles) {
            mRestoredTabCount += mTabCountTracker.getRestoredTabCount(/* incognito= */ true);
        }

        assert mCombinedTabRestorer == null;
        mCombinedTabRestorer =
                new CombinedTabRestorer(
                        mOrchestratorType,
                        !ignoreIncognitoFiles,
                        !ignoreRegularFiles,
                        mCombinedTabRestorerDelegate,
                        mTabCreatorManager,
                        mTabStateStorageService::createBatch,
                        mTabModelSelector,
                        /* logRestoreDuration= */ true,
                        mIsFromRecreating,
                        mIsAuthoritative);

        boolean[] restoreOrder =
                mTabModelSelector.isIncognitoSelected()
                        ? new boolean[] {true, false}
                        : new boolean[] {false, true};
        for (boolean incognito : restoreOrder) {
            if (incognito && ignoreIncognitoFiles) continue;
            if (!incognito && ignoreRegularFiles) continue;
            loadCachedActiveTab(incognito);
            mTabStateStorageService.loadAllData(
                    mWindowTag, incognito, data -> onDataLoaded(data, incognito));
        }

        if (ignoreIncognitoFiles) {
            clearStateForWindow(/* incognito= */ true);
        }
        if (ignoreRegularFiles) {
            clearStateForWindow(/* incognito= */ false);
        }
        if (ignoreIncognitoFiles && ignoreRegularFiles) {
            onAllDataLoaded(0);
        }
    }

    @Override
    public void mergeState() {
        assertInitialized();
        if (mCombinedTabRestorer != null) {
            Log.e(TAG, "mergeState aborted as initial restore is in progress.");
            return;
        } else if (mMergeCombinedTabRestorer != null || mTabPersistencePolicy.isMergeInProgress()) {
            Log.e(TAG, "mergeState aborted as merge restore is in progress.");
            return;
        }
        mTabPersistencePolicy.setMergeInProgress(true);

        String windowTagToMerge = mTabPersistencePolicy.getWindowTagToBeMerged();
        assert windowTagToMerge != null : "Window tag must be non-null if merge is enabled.";

        assert mMergeCombinedTabRestorer == null;
        CombinedTabRestorerDelegate delegate =
                new CombinedTabRestorerDelegate() {
                    @Override
                    public void onLoadFinished(int loadedTabCount) {
                        mTabStateStorageService.clearWindow(windowTagToMerge);
                    }

                    @Override
                    public void onRestoreFinished() {
                        mTabPersistencePolicy.setMergeInProgress(false);
                        mMergeCombinedTabRestorer = null;
                    }
                };

        // TODO(crbug.com/463956290): Confirm the key for incognito tabs is valid.
        assertOtrOperationSafe(/* isOtrOperation= */ true);
        mMergeCombinedTabRestorer =
                new CombinedTabRestorer(
                        mOrchestratorType,
                        /* restoreIncognitoTabs= */ true,
                        /* restoreRegularTabs= */ true,
                        delegate,
                        mTabCreatorManager,
                        mTabStateStorageService::createBatch,
                        mTabModelSelector,
                        /* logRestoreDuration= */ false,
                        mIsFromRecreating,
                        mIsAuthoritative);

        for (boolean incognito : new boolean[] {false, true}) {
            final boolean incognitoFinal = incognito;
            mTabStateStorageService.loadAllData(
                    windowTagToMerge,
                    incognitoFinal,
                    data -> {
                        if (mIsDestroyed) {
                            data.destroy();
                            return;
                        }
                        assumeNonNull(mMergeCombinedTabRestorer);
                        mMergeCombinedTabRestorer.onDataLoaded(data, incognitoFinal);
                        new PersistentStoreMigrationManagerImpl(mProfileToken, windowTagToMerge)
                                .onWindowCleared();
                    });
        }
        mMergeCombinedTabRestorer.start(
                mTabModelSelector.isIncognitoSelected(), /* restoreActiveTabImmediately= */ false);
    }

    @Override
    public void restoreTabs(boolean setActiveTab) {
        assertInitialized();
        if (mCombinedTabRestorer == null) {
            finishRestoreWithoutLoadState();
            return;
        }
        mCombinedTabRestorer.start(mTabModelSelector.isIncognitoSelected(), setActiveTab);
    }

    /**
     * Completes the restore lifecycle when {@link #loadState} was skipped (e.g. when starting with
     * {@code --no-restore-state}, where {@link #clearState} is called instead and there is nothing
     * to restore). No-op if the restore already finished or was cancelled, or if the store was
     * destroyed.
     */
    private void finishRestoreWithoutLoadState() {
        assertInitialized();
        if (mIsDestroyed || mIsRestoreFinished) return;

        mModelTrackingManager.setLoadIncognitoTabsOnStart(false);
        if (mIsAuthoritative) {
            // Re-assert authoritative initialization because TabModelOrchestrator.clearState()
            // calls onAllStoresRazed() after onNativeLibraryReady(), resetting the stored
            // authoritative store type to UNKNOWN.
            mMigrationManager.onAuthoritativeStoreInitialized(StoreType.TAB_STATE_STORE);
            assert mTabRegistrationObserver == null;
            mTabRegistrationObserver =
                    new TabModelSelectorTabRegistrationObserver(mTabModelSelector);
            mTabRegistrationObserver.addObserverAndNotifyExistingTabRegistration(
                    new InnerRegistrationObserver());
        }
        onFinishedCreatingAllTabs();
    }

    @Override
    public void restoreTabStateForUrl(String url) {
        assertInitialized();
        if (mCombinedTabRestorer == null) return;
        mCombinedTabRestorer.restoreTabStateForUrl(url);
    }

    @Override
    public void restoreTabStateForId(int id) {
        assertInitialized();
        if (mCombinedTabRestorer == null) return;
        mCombinedTabRestorer.restoreTabStateForId(id);
    }

    @Override
    public int getRestoredTabCount() {
        assertInitialized();
        return mRestoredTabCount;
    }

    @Override
    public void clearState() {
        assertInitialized();

        // Clearing the state globally is intentional.
        Profile profile = mTabModelSelector.getModel(/* incognito= */ false).getProfile();
        assert profile != null;
        new TabStateStoreCleaner().clearState(profile);

        for (TabPersistentStoreObserver observer : mObservers) {
            observer.onStateLoaded();
        }
    }

    private void cancelLoadingTabs(boolean incognito) {
        assertInitialized();
        if (mCombinedTabRestorer != null) {
            mCombinedTabRestorer.cancelLoadingTabs(incognito);
        }
    }

    @Override
    public void destroy() {
        assert !mIsDestroyed;
        mIsDestroyed = true;

        if (mTabRegistrationObserver != null) {
            mTabRegistrationObserver.destroy();
        }

        mTabModelSelector.getModel(false).removeObserver(mTabModelObserver);
        mTabModelSelector.getModel(true).removeObserver(mTabModelObserver);

        // Destroy collection tracking before cancelling mCombinedTabRestorer so C++
        // StorageRestoreOrchestrator unregisters from StorageLoadedData (owned by
        // StorageLoadedDataAndroid) before mData.destroy() destroys it.
        if (mModelTrackingManager != null) {
            mModelTrackingManager.destroy();
        }

        if (mCombinedTabRestorer != null) {
            mCombinedTabRestorer.cancel();
            mCombinedTabRestorer = null;
        }

        if (mMergeCombinedTabRestorer != null) {
            mMergeCombinedTabRestorer.cancel();
            mMergeCombinedTabRestorer = null;
            // Reset if an ongoing merge gets cancelled.
            mTabPersistencePolicy.setMergeInProgress(false);
        }
    }

    @Override
    public void pauseSaveTabList() {
        // TODO(https://crbug.com/448151052): This should freeze saves for the collection tree until
        // resumed. If we have proper batching it might not be necessary to pause.
        assertInitialized();
    }

    @Override
    public void resumeSaveTabList(Runnable onSaveTabListRunnable) {
        // TODO(https://crbug.com/448151052): This should catch up on saves for the collection tree
        // after a pause. If we have proper batching it might not be necessary to pause.
        assertInitialized();
        // Saves are never paused, so there is nothing to wait for.
        onSaveTabListRunnable.run();
    }

    @Override
    public void cleanupStateFile(int windowId) {
        Profile profile = mTabModelSelector.getModel(/* incognito= */ false).getProfile();
        assert profile != null;
        new TabStateStoreCleaner().cleanupStateFile(windowId, profile);
    }

    @Override
    public void clearCurrentWindow() {
        assert mTabStateStorageService != null;

        if (mIsAuthoritative) {
            mMigrationManager.onWindowCleared();
        } else {
            mMigrationManager.onShadowStoreRazed();
        }

        if (mModelTrackingManager != null) {
            mModelTrackingManager.reset();
        }
        mTabStateStorageService.clearWindow(mWindowTag);
        mTabCountTracker.clearCurrentWindow();
        mActiveTabCache.clearCurrentWindow();
    }

    /** Returns whether any {@link StorageLoadWarning}s occurred during data loading. */
    public boolean hasLoadWarnings() {
        return mHasLoadWarnings;
    }

    @Override
    public void addObserver(TabPersistentStoreObserver observer) {
        mObservers.addObserver(observer);
    }

    @Override
    public void removeObserver(TabPersistentStoreObserver observer) {
        mObservers.removeObserver(observer);
    }

    @Override
    public @StoreType int getStoreType() {
        return StoreType.TAB_STATE_STORE;
    }

    /** Called when the authoritative store has finished loading state for the window. */
    public void onAuthoritativeStateLoaded() {
        assert !mIsAuthoritative;
        if (mIsDestroyed) return;
        assertInitialized();
        mIsAuthoritativeStateLoaded = true;
        mModelTrackingManager.onAuthoritativeStateLoaded();
        maybeCompleteShadowRestoreAndCatchUp();
    }

    private void onTabStateDirtinessChanged(Tab tab, @DirtinessState int dirtiness) {
        if (dirtiness == DirtinessState.DIRTY
                || TabPersistenceUtils.shouldSaveUntidyTab(tab, dirtiness)) {
            saveTab(tab);
        }
    }

    private void saveTabIfNotClean(@Nullable Tab tab) {
        if (tab == null) return;

        TabStateAttributes attributes =
                TabStateAttributesRegistry.getAttributesFor(tab, TabStateStore.class);
        if (attributes == null) return;
        if (attributes.getDirtinessState() != DirtinessState.CLEAN) {
            saveTab(tab);
        }
    }

    private void saveTab(Tab tab) {
        assertInitialized();
        assertOtrOperationSafe(tab.isOffTheRecord());
        // If a tab is in a closing or destroyed state we shouldn't save it. Tabs that are
        // not attached to a parent collection will not be restored at startup and shouldn't be
        // saved. If the tab becomes attached to a collection later it will be saved then.
        if (tab.isDestroyed() || tab.isClosing() || !tab.hasParentCollection()) return;
        mModelTrackingManager.saveTab(tab);
    }

    private void assertOtrOperationSafe(boolean isOtrOperation) {
        assert !isOtrOperation || mHasSessionStateCryptor;
    }

    @VisibleForTesting
    void onTabRegistered(Tab tab) {
        assertInitialized();
        boolean isTabOtr = tab.isOffTheRecord();
        assertOtrOperationSafe(isTabOtr);

        TabStateAttributes attributes =
                TabStateAttributesRegistry.getAttributesFor(tab, TabStateStore.class);
        assumeNonNull(attributes);
        mModelTrackingManager.onTabRegistered(tab);
        // Save every clean tab on registration if we are not authoritative, we are catching up.
        if (attributes.addObserver(mAttributesObserver) != DirtinessState.CLEAN
                || !mIsAuthoritative) {
            saveTab(tab);
        }
        updateTabCountForModel(isTabOtr);
    }

    @VisibleForTesting
    void onTabUnregistered(Tab tab) {
        assertInitialized();
        if (!tab.isDestroyed()) {
            assumeNonNull(TabStateAttributesRegistry.getAttributesFor(tab, TabStateStore.class))
                    .removeObserver(mAttributesObserver);
        }
        mModelTrackingManager.removeTab(tab);
        // TODO(https://crbug.com/430996004): If closing, delete the tab record.
        updateTabCountForModel(tab.isOffTheRecord());
    }

    private void loadCachedActiveTab(boolean incognito) {
        assertInitialized();

        LoadedTabState tabState = mActiveTabCache.getPreLoadedActiveTabOrLoad(incognito);
        if (tabState == null) return;

        assumeNonNull(mCombinedTabRestorer).onCachedActiveTabLoaded(tabState, incognito);
    }

    /** Called when the data for one of the models has been loaded. */
    private void onDataLoaded(StorageLoadedData data, boolean incognito) {
        assertInitialized();
        assertOtrOperationSafe(incognito);

        StorageLoadWarning[] warnings = data.getWarnings();
        RecordHistogram.recordCount1000Histogram(
                "Tabs.TabStateStore.LoadWarningCount", warnings.length);
        if (warnings.length > 0) {
            mHasLoadWarnings = true;
        }
        if (!mIsAuthoritative && warnings.length > 0) {
            // Defer clearing the DB until next startup's onNativeLibraryReady() so a kill
            // before SharedPreferences.apply() flushes does not leave a warning-free empty DB.
            mTabCountTracker.clearTabCount(incognito);
            mActiveTabCache.clearActiveTab(incognito);

            StringBuilder errorMsgBuilder = new StringBuilder("Failed to load data with warnings:");
            for (StorageLoadWarning warning : warnings) {
                errorMsgBuilder
                        .append("\nCode: ")
                        .append(warning.code)
                        .append(", Message: ")
                        .append(warning.message);
            }
            String formattedErrorMessage = errorMsgBuilder.toString();
            Log.e(TAG, formattedErrorMessage);

            mMigrationManager.onShadowStoreRazed();
            data.destroy();

            // Leave to guarantee failures are caught in debug.
            assert false : formattedErrorMessage;
            return;
        }

        if (mIsDestroyed) {
            data.destroy();
            return;
        }

        assumeNonNull(mModelTrackingManager).onDataLoaded(data, incognito);
        assumeNonNull(mCombinedTabRestorer).onDataLoaded(data, incognito);
    }

    /** Called after both the regular and incognito data has been loaded. */
    private void onAllDataLoaded(int loadedTabCount) {
        assertInitialized();

        if (mMigrationManager.isShadowStoreCaughtUp() || mIsAuthoritative) {
            int tabCountDelta = loadedTabCount - mRestoredTabCount;
            if (tabCountDelta > 0) {
                RecordHistogram.recordCount1000Histogram(
                        RESTORED_TAB_COUNT_DELTA + "DatabaseHigher", tabCountDelta);
            } else if (tabCountDelta < 0) {
                RecordHistogram.recordCount1000Histogram(
                        RESTORED_TAB_COUNT_DELTA + "CounterHigher", -tabCountDelta);
            }
        }

        mRestoredTabCount = loadedTabCount;
        for (TabPersistentStoreObserver observer : mObservers) {
            observer.onInitialized(mRestoredTabCount);
        }

        if (mIsAuthoritative) {
            assert mTabRegistrationObserver == null;
            mTabRegistrationObserver =
                    new TabModelSelectorTabRegistrationObserver(mTabModelSelector);
            mTabRegistrationObserver.addObserverAndNotifyExistingTabRegistration(
                    new InnerRegistrationObserver());
        }
    }

    /** Called after all tabs have been created. */
    private void onFinishedCreatingAllTabs() {
        if (mIsDestroyed) return;

        mCombinedTabRestorer = null;
        mIsRestoreFinished = true;

        if (mIsAuthoritative) {
            assumeNonNull(mModelTrackingManager).onRestoreFinished();
            updateTabCountForModel(/* incognito= */ false);
            updateTabCountForModel(/* incognito= */ true);
        } else {
            maybeCompleteShadowRestoreAndCatchUp();
        }

        for (TabPersistentStoreObserver observer : mObservers) {
            observer.onStateLoaded();
        }
    }

    private void maybeCompleteShadowRestoreAndCatchUp() {
        assert !mIsAuthoritative;
        if (mIsDestroyed
                || mShadowPostRestoreInitialized
                || !mIsRestoreFinished
                || !mIsAuthoritativeStateLoaded) {
            return;
        }
        assertInitialized();
        mShadowPostRestoreInitialized = true;

        // Replace the previous shadow snapshot atomically via SaveStructureSnapshot(true)
        // instead of razing the DB up front while SharedPreferences.apply() may still be pending.
        assert mTabRegistrationObserver == null;
        mTabRegistrationObserver = new TabModelSelectorTabRegistrationObserver(mTabModelSelector);
        mTabRegistrationObserver.addObserverAndNotifyExistingTabRegistration(
                new InnerRegistrationObserver());

        try (ScopedStorageBatch ignored = mTabStateStorageService.createBatch()) {
            mModelTrackingManager.onRestoreFinished();
            reconcileShadowModelMetadata(/* incognito= */ false);
            reconcileShadowModelMetadata(/* incognito= */ true);
        }
    }

    private void reconcileShadowModelMetadata(boolean incognito) {
        assertInitialized();
        if (!mModelTrackingManager.isSynchronizerPresent(incognito)) {
            clearStateForWindow(incognito);
            return;
        }
        updateTabCountForModel(incognito);
        @Nullable Tab activeTab =
                mTabModelSelector.getModel(incognito).getCurrentTabSupplier().get();
        if (activeTab == null) {
            mActiveTabCache.clearActiveTab(incognito);
        }
    }

    @EnsuresNonNull({"mTabStateStorageService", "mModelTrackingManager"})
    private void assertInitialized() {
        assert mTabStateStorageService != null;
        assert mModelTrackingManager != null;
    }

    private void updateTabCountForModel(boolean incognito) {
        assertInitialized();

        if (!mModelTrackingManager.isSynchronizerPresent(incognito)) return;
        int tabCountForModel = mTabModelSelector.getModel(incognito).getCount();
        mTabCountTracker.updateTabCount(incognito, tabCountForModel);
    }

    private void clearStateForWindow(boolean incognito) {
        assertInitialized();
        mTabCountTracker.clearTabCount(incognito);
        mTabStateStorageService.clearUnusedNodesForWindow(
                mWindowTag, incognito, /* tabStripCollection= */ null);
        mActiveTabCache.clearActiveTab(incognito);
    }

    /**
     * Helper class to manage cleaning up the TabStateStore. This is meant to be used to clean up
     * state when a {@link TabStateStore} instance does not exist for the calling window.
     */
    public static class TabStateStoreCleaner {
        /**
         * Fully clears the persisted state for all windows.
         *
         * @param profile The profile associated with the window.
         */
        public void clearState(Profile profile) {
            TabStateStorageService service = TabStateStorageServiceFactory.getForProfile(profile);
            assert service != null;
            service.clearState();
            ProfileToken profileToken = ProfileTokenProvider.fromProfile(profile);
            TabCountTracker.clearGlobalState(profileToken);
            ActiveTabCache.clearGlobalState(profileToken);
        }

        /**
         * Cleans up the state file for a given window.
         *
         * @param windowId The ID of the window to clean up.
         * @param profile The profile associated with the window.
         */
        public void cleanupStateFile(int windowId, Profile profile) {
            TabStateStorageService service = TabStateStorageServiceFactory.getForProfile(profile);
            assert service != null;

            // The archived tab state file does not support this operation.
            assert windowId != TabWindowManager.INVALID_WINDOW_ID;
            String windowTag = Integer.toString(windowId);

            service.clearWindow(windowTag);
            ProfileToken profileToken = ProfileTokenProvider.fromProfile(profile);
            TabCountTracker.cleanupWindow(profileToken, windowTag);
            ActiveTabCache.cleanupWindow(profileToken, windowTag);
        }
    }
}
