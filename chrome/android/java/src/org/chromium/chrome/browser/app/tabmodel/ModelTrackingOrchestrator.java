// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.tabmodel;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.tab.TabStateStorageServiceFactory.createBatch;

import android.util.ArraySet;

import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;

import org.jni_zero.JniPtr;

import org.chromium.base.Callback;
import org.chromium.base.CallbackUtils;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.CollectionStorageObserverFactory;
import org.chromium.chrome.browser.tab.ScopedStorageBatch;
import org.chromium.chrome.browser.tab.StorageCollectionSynchronizer;
import org.chromium.chrome.browser.tab.StorageLoadedData;
import org.chromium.chrome.browser.tab.StorageRestoreOrchestratorFactory;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabStateAttributes;
import org.chromium.chrome.browser.tab.TabStateAttributesRegistry;
import org.chromium.chrome.browser.tab.TabStateStorageService;
import org.chromium.chrome.browser.tabmodel.IncognitoTabModel;
import org.chromium.chrome.browser.tabmodel.IncognitoTabModelObserver;
import org.chromium.chrome.browser.tabmodel.PersistentStoreMigrationManager;
import org.chromium.chrome.browser.tabmodel.TabGroupObserver;
import org.chromium.chrome.browser.tabmodel.TabGroupVisualDataStore;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelType;
import org.chromium.chrome.browser.tabmodel.TabPersistenceUtils;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.components.tabs.TabStripCollection;
import org.chromium.url.GURL;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.Iterator;
import java.util.List;
import java.util.Set;

/**
 * Manages the tracking lifecycles of {@link StorageCollectionSynchronizer}s and orchestrates the
 * visual data update tracking for both the incognito and regular {@link TabModel}s to storage.
 */
@NullMarked
public class ModelTrackingOrchestrator {
    /** Factory for creating a {@link ModelTrackingOrchestrator}. */
    @FunctionalInterface
    public interface Factory {
        /**
         * @param windowTag The window tag to use for the window.
         * @param migrationManager The migration manager for the window.
         * @param tabModelSelector The {@link TabModelSelector} to observe changes for.
         * @param activeTabCache Used to cache active tab state for the window.
         * @param hasSessionStateCryptor Whether a {@code SessionStateCryptor} was provided for OTR
         *     data.
         * @param isAuthoritative Whether this store is the authoritative store for the window.
         * @param tabStateStorageService The storage service for the window.
         */
        ModelTrackingOrchestrator build(
                String windowTag,
                PersistentStoreMigrationManager migrationManager,
                TabModelSelector tabModelSelector,
                ActiveTabCache activeTabCache,
                boolean hasSessionStateCryptor,
                boolean isAuthoritative,
                TabStateStorageService tabStateStorageService);
    }

    /** Factory for building components keyed by Profile and Collection. */
    @FunctionalInterface
    public interface CollectionKeyedFactory<T> {
        /**
         * @param profile The profile associated with the collection.
         * @param collection The {@link TabStripCollection} keyed under the profile.
         */
        T build(Profile profile, JniPtr<TabStripCollection> collection);
    }

    /** The state of the synchronization lifecycle for a specific model. */
    @IntDef({
        SynchronizerState.START,
        SynchronizerState.MODEL_PENDING,
        SynchronizerState.RESTORING,
        SynchronizerState.TRACKING,
    })
    @Retention(RetentionPolicy.SOURCE)
    private @interface SynchronizerState {
        /**
         * Initial state before any data has been loaded or after a tab model has been destroyed.
         */
        int START = 0;

        /** Data has been loaded from storage, but the TabModel has not been created yet. */
        int MODEL_PENDING = 1;

        /**
         * The TabModel has been created and tabs are currently being restored from storage. Changes
         * to the TabModel are tracked during this time.
         */
        int RESTORING = 2;

        /** Tracking changes to the TabModel. */
        int TRACKING = 3;
    }

    private final PersistentStoreMigrationManager mMigrationManager;
    private final TabModelSelector mTabModelSelector;
    private final ActiveTabCache mActiveTabCache;
    private final boolean mIsAuthoritative;
    private final TabStateStorageService mTabStateStorageService;
    private final CollectionKeyedFactory<StorageCollectionSynchronizer> mSynchronizerFactory;
    private final IncognitoTabModelObserver mIncognitoTabModelObserver =
            new IncognitoTabModelObserver() {
                @Override
                public void onIncognitoModelCreated() {
                    assumeNonNull(mIncognitoSynchronizerManager).onModelCreated();
                }

                @Override
                public void didBecomeEmpty() {
                    mActiveTabCache.clearActiveTab(/* incognito= */ true);
                    assumeNonNull(mIncognitoSynchronizerManager)
                            .reset(/* clearUnpersistedTabs= */ true);
                    if (!mIsAuthoritative && mIsRestoreFinished) {
                        markModelCaughtUp(/* incognito= */ true);
                    }
                }
            };

    private final SynchronizerManager mRegularSynchronizerManager =
            new SynchronizerManager(/* incognito= */ false);
    private final @Nullable SynchronizerManager mIncognitoSynchronizerManager;

    private final Callback<@Nullable Tab> mRegularActiveTabObserver =
            tab -> onActiveTabChange(/* incognito= */ false);
    private final Callback<@Nullable Tab> mIncognitoActiveTabObserver =
            tab -> onActiveTabChange(/* incognito= */ true);

    private final TabGroupObserver mRegularVisualDataUpdateObserver =
            createVisualDataUpdateObserver(/* incognito= */ false);
    private final TabGroupObserver mIncognitoVisualDataUpdateObserver =
            createVisualDataUpdateObserver(/* incognito= */ true);
    private final TabStateStorageService.Observer mStorageServiceObserver =
            new TabStateStorageService.Observer() {
                @Override
                public void onDatabaseRazed() {
                    ModelTrackingOrchestrator.this.onDatabaseRazed();
                }
            };

    private final Set<Tab> mRegularDirtyTabs = new HashSet<>();
    private final Set<Tab> mIncognitoDirtyTabs = new HashSet<>();
    private final Set<Tab> mRegularUnpersistedTabs = new ArraySet<>();
    private final Set<Tab> mIncognitoUnpersistedTabs = new ArraySet<>();

    private @Nullable StorageCollectionSynchronizer mIncognitoSynchronizer;
    private @Nullable StorageCollectionSynchronizer mRegularSynchronizer;
    private boolean mLoadIncognitoTabsOnStart;
    private boolean mRegularModelCaughtUp;
    private boolean mIncognitoModelCaughtUp;
    private boolean mIsAuthoritativeStateLoaded;
    private boolean mIsRestoreFinished;
    private boolean mShadowStoreCaughtUpNotified;
    private boolean mIsDestroyed;
    private boolean mDatabaseRazed;

    /**
     * @param windowTag The window tag to use for the window.
     * @param migrationManager The migration manager for the window.
     * @param tabModelSelector The {@link TabModelSelector} to observe changes for.
     * @param activeTabCache Used to cache active tab state for the window.
     * @param hasSessionStateCryptor Whether a {@code SessionStateCryptor} was provided for OTR
     *     data.
     * @param isAuthoritative Whether this store is the authoritative store for the window.
     * @param tabStateStorageService The storage service for the window.
     */
    public ModelTrackingOrchestrator(
            String windowTag,
            PersistentStoreMigrationManager migrationManager,
            TabModelSelector tabModelSelector,
            ActiveTabCache activeTabCache,
            boolean hasSessionStateCryptor,
            boolean isAuthoritative,
            TabStateStorageService tabStateStorageService) {
        this(
                windowTag,
                migrationManager,
                tabModelSelector,
                activeTabCache,
                hasSessionStateCryptor,
                isAuthoritative,
                tabStateStorageService,
                StorageCollectionSynchronizer::new);
    }

    @VisibleForTesting
    ModelTrackingOrchestrator(
            String windowTag,
            PersistentStoreMigrationManager migrationManager,
            TabModelSelector tabModelSelector,
            ActiveTabCache activeTabCache,
            boolean hasSessionStateCryptor,
            boolean isAuthoritative,
            TabStateStorageService tabStateStorageService,
            CollectionKeyedFactory<StorageCollectionSynchronizer> synchronizerFactory) {
        mMigrationManager = migrationManager;
        mTabModelSelector = tabModelSelector;
        mActiveTabCache = activeTabCache;
        mIsAuthoritative = isAuthoritative;
        mTabStateStorageService = tabStateStorageService;
        mSynchronizerFactory = synchronizerFactory;

        if (!wasModelCreated(/* incognito= */ false)) {
            mRegularModelCaughtUp = true;
        }

        if (hasSessionStateCryptor) {
            mIncognitoSynchronizerManager = new SynchronizerManager(/* incognito= */ true);

            TabModel incognitoModel = tabModelSelector.getModel(true);
            if (incognitoModel instanceof IncognitoTabModel itm) {
                itm.addIncognitoObserver(mIncognitoTabModelObserver);
            }
        } else {
            mIncognitoSynchronizerManager = null;
        }

        mTabStateStorageService.addObserver(mStorageServiceObserver);
    }

    /** Called when the authoritative store has finished loading state for the window. */
    public void onAuthoritativeStateLoaded() {
        mIsAuthoritativeStateLoaded = true;
        maybeMarkShadowStoreCaughtUp();
    }

    /**
     * Sets whether to load incognito tabs on start.
     *
     * @param loadIncognitoTabsOnStart Whether the incognito tab model has tabs to load on start.
     */
    public void setLoadIncognitoTabsOnStart(boolean loadIncognitoTabsOnStart) {
        mLoadIncognitoTabsOnStart = loadIncognitoTabsOnStart;
        if (!loadIncognitoTabsOnStart) {
            markModelCaughtUp(/* incognito= */ true);
        }
    }

    /**
     * Called when the {@link TabStateStorageService} has loaded the data for a model.
     *
     * @param data The loaded tab and group data.
     * @param incognito Whether the data is for an incognito model.
     */
    public void onDataLoaded(StorageLoadedData data, boolean incognito) {
        if (mIsAuthoritative) {
            TabGroupVisualDataStore.cacheGroups(data.getGroupsData());
        }

        if (incognito) {
            if (mIncognitoSynchronizerManager != null) {
                mIncognitoSynchronizerManager.onDataLoaded(data);
            }
        } else {
            mRegularSynchronizerManager.onDataLoaded(data);
        }
    }

    /**
     * Called when the {@link CombinedTabRestorer} has finished restoring all tabs for one model.
     *
     * @param incognito Whether the model is incognito.
     */
    public void onRestoredForModel(boolean incognito) {
        if (mIsDestroyed) return;
        if (!incognito) {
            mRegularSynchronizerManager.onRestoreFinished();
        } else if (mIncognitoSynchronizerManager != null) {
            mIncognitoSynchronizerManager.onRestoreFinished();
        }
    }

    /**
     * Called when the {@link CombinedTabRestorer} has been cancelled for one model.
     *
     * @param incognito Whether the model is incognito.
     */
    public void onCancelledForModel(boolean incognito) {
        if (!mIsAuthoritative) return;
        if (!incognito) {
            mRegularSynchronizerManager.onRestoreCancelled();
            return;
        }
        if (mIncognitoSynchronizerManager == null) return;
        mIncognitoSynchronizerManager.onRestoreCancelled();
    }

    /** Called when the {@link CombinedTabRestorer} has been cancelled for both models. */
    public void onRestoreCancelled() {
        onCancelledForModel(/* incognito= */ false);
        onCancelledForModel(/* incognito= */ true);
    }

    /**
     * Called when the {@link CombinedTabRestorer} has finished restoring all tabs for both models.
     */
    public void onRestoreFinished() {
        mIsRestoreFinished = true;
        onRestoredForModel(/* incognito= */ false);
        onRestoredForModel(/* incognito= */ true);
    }

    /** Performs the cleanup required for the synchronizers when the TabStateStore is destroyed. */
    public void destroy() {
        if (mIsDestroyed) return;
        mIsDestroyed = true;
        mTabStateStorageService.removeObserver(mStorageServiceObserver);

        TabModel incognitoModel = mTabModelSelector.getModel(true);
        if (mIncognitoSynchronizerManager != null
                && incognitoModel instanceof IncognitoTabModel itm) {
            itm.removeIncognitoObserver(mIncognitoTabModelObserver);
        }

        reset();
    }

    /** Resets tracking state for both models. */
    public void reset() {
        mIncognitoModelCaughtUp = !mIsDestroyed && mIncognitoSynchronizerManager == null;
        mRegularModelCaughtUp = !mIsDestroyed && !wasModelCreated(/* incognito= */ false);
        mIsAuthoritativeStateLoaded = false;
        mIsRestoreFinished = false;
        mShadowStoreCaughtUpNotified = false;
        mLoadIncognitoTabsOnStart = false;
        mDatabaseRazed = false;

        mRegularSynchronizerManager.reset(/* clearUnpersistedTabs= */ true);
        if (mIncognitoSynchronizerManager != null) {
            mIncognitoSynchronizerManager.reset(/* clearUnpersistedTabs= */ true);
        } else {
            mIncognitoDirtyTabs.clear();
            mIncognitoUnpersistedTabs.clear();
        }
    }

    private Set<Tab> getDirtyTabs(boolean incognito) {
        return incognito ? mIncognitoDirtyTabs : mRegularDirtyTabs;
    }

    private Set<Tab> getUnpersistedTabs(boolean incognito) {
        return incognito ? mIncognitoUnpersistedTabs : mRegularUnpersistedTabs;
    }

    /**
     * Returns whether {@code tab} has restorable state worth persisting.
     *
     * <p>A tab is restorable when it has a non-empty, non-{@code content://} URL and is either not
     * an NTP, or is pinned, in a tab group, or has back/forward navigation history. Tabs that do
     * not meet these criteria are kept clean by {@link TabStateAttributes} (or skipped on restore),
     * so they are tracked as unpersisted until they become restorable.
     */
    private static boolean isTabRestorable(Tab tab) {
        GURL url = tab.getUrl();
        if (url.isEmpty() || UrlConstants.CONTENT_SCHEME.equals(url.getScheme())) {
            return false;
        }
        return !UrlUtilities.isNtpUrl(url)
                || tab.getIsPinned()
                || tab.getTabGroupId() != null
                || tab.canGoBack()
                || tab.canGoForward();
    }

    /**
     * Tracks tabs that are registered without restorable state so they can be flushed once they
     * acquire a restorable URL.
     *
     * @param tab The newly registered tab.
     */
    void onTabRegistered(Tab tab) {
        if (!ChromeFeatureList.sTabStateAttributesMarkDirtyEagerly.isEnabled()) return;
        if (!isTabRestorable(tab)) {
            getUnpersistedTabs(tab.isOffTheRecord()).add(tab);
        }
    }

    /**
     * Removes the tab from tracking and any pending dirty or unpersisted tab sets.
     *
     * @param tab The tab to remove.
     */
    void removeTab(Tab tab) {
        boolean incognito = tab.isOffTheRecord();
        getDirtyTabs(incognito).remove(tab);
        getUnpersistedTabs(incognito).remove(tab);
    }

    /**
     * Drains and saves all pending dirty and newly restorable unpersisted tabs for the specified
     * model via {@link #saveTab(Tab)}.
     *
     * @param incognito Whether to drain dirty tabs for the incognito model.
     */
    void drainDirtyTabs(boolean incognito) {
        if (!isSynchronizerPresent(incognito)) return;

        Set<Tab> dirtyTabs = getDirtyTabs(incognito);
        Set<Tab> unpersistedTabs = getUnpersistedTabs(incognito);
        if (dirtyTabs.isEmpty() && unpersistedTabs.isEmpty()) return;

        TabModel model = mTabModelSelector.getModel(incognito);
        Profile profile = model.getProfile();
        if (profile == null) return;

        List<Tab> tabsToSave = new ArrayList<>(dirtyTabs);
        for (Iterator<Tab> it = unpersistedTabs.iterator(); it.hasNext(); ) {
            Tab tab = it.next();
            if (tab.isDestroyed()) {
                it.remove();
            } else if (!tab.isClosing()
                    && !tab.isBeingRestored()
                    && tab.hasParentCollection()
                    && isTabRestorable(tab)
                    && !dirtyTabs.contains(tab)) {
                tabsToSave.add(tab);
            }
        }
        if (tabsToSave.isEmpty()) return;

        try (ScopedStorageBatch ignored = createBatch(profile)) {
            for (Tab tab : tabsToSave) {
                if (tab.isDestroyed() || tab.isClosing()) {
                    dirtyTabs.remove(tab);
                    continue;
                }
                if (!tab.hasParentCollection()) {
                    continue;
                }
                saveTab(tab);
            }
        }
    }

    /**
     * Saves the tab via the {@link TabStateStorageService}.
     *
     * @param tab The tab to save.
     */
    public void saveTab(Tab tab) {
        boolean incognito = tab.isOffTheRecord();
        Set<Tab> dirtyTabs = getDirtyTabs(incognito);
        if (!isSynchronizerPresent(incognito)) {
            dirtyTabs.add(tab);
            return;
        }

        TabStateAttributes attributes =
                TabStateAttributesRegistry.getAttributesFor(tab, TabStateStore.class);
        // Do not clear UNTIDY when saving an initial non-empty URL so TabStateAttributes
        // deduplicates further UNTIDY updates during the initial load while still allowing
        // onLoadStopped to promote UNTIDY to DIRTY.
        if (attributes != null
                && !TabPersistenceUtils.shouldSaveUntidyTab(tab, attributes.getDirtinessState())) {
            attributes.clearTabStateDirtiness();
        }

        mTabStateStorageService.saveTabData(tab);

        TabModel model = mTabModelSelector.getModel(incognito);
        if (model.getCurrentTabSupplier().get() == tab) {
            mActiveTabCache.saveActiveTab(tab);
        }

        dirtyTabs.remove(tab);
        if (isTabRestorable(tab)) {
            getUnpersistedTabs(incognito).remove(tab);
        }
    }

    /**
     * Saves a structural snapshot of the collection tree to storage.
     *
     * @param incognito Whether the snapshot is for the incognito model.
     * @param clearUnusedNodes Whether to prune unreferenced nodes in storage.
     * @param callback Callback to run once the snapshot has been committed to storage.
     */
    public void saveStructureSnapshot(
            boolean incognito, boolean clearUnusedNodes, Runnable callback) {
        StorageCollectionSynchronizer synchronizer =
                incognito ? mIncognitoSynchronizer : mRegularSynchronizer;
        if (synchronizer == null) {
            callback.run();
            return;
        }
        drainDirtyTabs(incognito);
        synchronizer.saveStructureSnapshot(clearUnusedNodes, callback);
    }

    /**
     * Flushes any pending structural snapshot for the specified model immediately.
     *
     * @param incognito Whether to flush the snapshot for the incognito model.
     */
    public void flushPendingStructureSnapshot(boolean incognito) {
        StorageCollectionSynchronizer synchronizer =
                incognito ? mIncognitoSynchronizer : mRegularSynchronizer;
        if (synchronizer != null) {
            synchronizer.flushPendingStructureSnapshot();
        }
    }

    /**
     * Whether the synchronizer for the given model is present.
     *
     * @param incognito Whether the synchronizer is for an incognito model.
     */
    public boolean isSynchronizerPresent(boolean incognito) {
        StorageCollectionSynchronizer synchronizer =
                incognito ? mIncognitoSynchronizer : mRegularSynchronizer;
        return synchronizer != null;
    }

    boolean isModelCaughtUpForTesting(boolean incognito) {
        return incognito ? mIncognitoModelCaughtUp : mRegularModelCaughtUp;
    }

    private StorageCollectionSynchronizer getSynchronizer(
            ProfileAndCollection profileAndCollection, boolean incognito) {
        if (incognito) {
            if (mIncognitoSynchronizer != null) {
                return mIncognitoSynchronizer;
            }
            mIncognitoSynchronizer =
                    mSynchronizerFactory.build(
                            profileAndCollection.profile, profileAndCollection.collection);
            return mIncognitoSynchronizer;
        }

        if (mRegularSynchronizer != null) {
            return mRegularSynchronizer;
        }
        mRegularSynchronizer =
                mSynchronizerFactory.build(
                        profileAndCollection.profile, profileAndCollection.collection);
        return mRegularSynchronizer;
    }

    private void initRestoreOrchestrator(StorageLoadedData data, boolean incognito) {
        var profileAndCollection = getProfileAndCollection(mTabModelSelector, incognito);
        var synchronizer = getSynchronizer(profileAndCollection, incognito);

        StorageRestoreOrchestratorFactory factory =
                new StorageRestoreOrchestratorFactory(
                        profileAndCollection.profile, profileAndCollection.collection, data);
        synchronizer.consumeRestoreOrchestratorFactory(factory);
    }

    private void initCollectionTracking(boolean incognito) {
        Profile profile = mTabModelSelector.getModel(incognito).getProfile();
        if (profile == null) return;

        var profileAndCollection = getProfileAndCollection(mTabModelSelector, incognito);
        var synchronizer = getSynchronizer(profileAndCollection, incognito);

        CollectionStorageObserverFactory factory =
                new CollectionStorageObserverFactory(
                        profileAndCollection.profile, profileAndCollection.collection);
        synchronizer.consumeCollectionObserverFactory(factory);
    }

    private boolean fullSaveAndInitTracking(boolean incognito) {
        TabModel tabModel = mTabModelSelector.getModel(incognito);
        Profile profile = tabModel.getProfile();
        if (profile == null) {
            markModelCaughtUp(incognito);
            return false;
        }

        if (incognito) {
            mIncognitoModelCaughtUp = false;
        } else {
            mRegularModelCaughtUp = false;
        }

        for (Tab tab : tabModel) {
            getDirtyTabs(incognito).add(tab);
        }

        SynchronizerManager manager =
                incognito
                        ? assumeNonNull(mIncognitoSynchronizerManager)
                        : mRegularSynchronizerManager;
        final int resetGeneration = manager.mResetGeneration;
        initializeTrackingSuite(incognito);
        try (ScopedStorageBatch ignored = mTabStateStorageService.createBatch()) {
            saveStructureSnapshot(
                    incognito,
                    /* clearUnusedNodes= */ true,
                    () ->
                            PostTask.postTask(
                                    TaskTraits.UI_DEFAULT,
                                    () -> {
                                        if (!mIsDestroyed
                                                && resetGeneration == manager.mResetGeneration) {
                                            markModelCaughtUp(incognito);
                                        }
                                    }));
            flushPendingStructureSnapshot(incognito);
        }
        return true;
    }

    private void onDatabaseRazed() {
        if (mIsDestroyed) return;
        mDatabaseRazed = true;
        // TODO(crbug.com/581769499): A profile-wide SQLite raze also wipes rows for closed
        // windows whose shadow migration prefs remain marked caught-up, which can cause a
        // one-time ShadowTabStoreValidator diff metric on next open or boot a closed
        // rolled-back window onto an empty DB if authoritative flips back on before reopen.
        // Likewise, if maybePerformMigrationSwap() already promoted TAB_STATE_STORE and a second
        // raze skips resaving via mHasResavedAfterRaze, next launch boots onto an empty DB;
        // reconcile both cases in a follow-up alongside closed-window migration-manager state.
        mRegularSynchronizerManager.resaveIfTracking();
        if (mIncognitoSynchronizerManager != null) {
            mIncognitoSynchronizerManager.resaveIfTracking();
        }
    }

    private void markModelCaughtUp(boolean incognito) {
        if (incognito) {
            mIncognitoModelCaughtUp = true;
        } else {
            mRegularModelCaughtUp = true;
        }

        maybeMarkShadowStoreCaughtUp();
    }

    private void maybeMarkShadowStoreCaughtUp() {
        if (mShadowStoreCaughtUpNotified || mDatabaseRazed) return;
        if (mRegularModelCaughtUp && mIncognitoModelCaughtUp && mIsAuthoritativeStateLoaded) {
            mShadowStoreCaughtUpNotified = true;
            mMigrationManager.onShadowStoreCaughtUp();
        }
    }

    private void cancelRestore(boolean incognito) {
        assert mIsAuthoritative;

        Profile profile = mTabModelSelector.getModel(incognito).getProfile();
        if (profile == null) return;

        var profileAndCollection = getProfileAndCollection(mTabModelSelector, incognito);
        getSynchronizer(profileAndCollection, incognito).cancelRestore();
    }

    private void initActiveTabTracking(boolean incognito) {
        mActiveTabCache.startTracking(incognito);

        Callback<@Nullable Tab> obs =
                incognito ? mIncognitoActiveTabObserver : mRegularActiveTabObserver;
        mTabModelSelector.getModel(incognito).getCurrentTabSupplier().addSyncObserver(obs);
    }

    private void initVisualDataTracking(boolean incognito) {
        TabModel tabModel = getTabModel(incognito);
        assert tabModel != null;

        tabModel.addTabGroupObserver(
                incognito ? mIncognitoVisualDataUpdateObserver : mRegularVisualDataUpdateObserver);
    }

    private TabGroupObserver createVisualDataUpdateObserver(boolean incognito) {
        return new TabGroupObserver() {
            @Override
            public void didChangeTabGroupCollapsed(
                    TabGroupId tabGroupId, boolean isCollapsed, boolean animate) {
                saveStructureSnapshot(
                        incognito, /* clearUnusedNodes= */ false, CallbackUtils.emptyRunnable());
            }

            @Override
            public void didChangeTabGroupColor(
                    TabGroupId tabGroupId, @TabGroupColorId int newColor) {
                saveStructureSnapshot(
                        incognito, /* clearUnusedNodes= */ false, CallbackUtils.emptyRunnable());
            }

            @Override
            public void didChangeTabGroupTitle(TabGroupId tabGroupId, @Nullable String newTitle) {
                saveStructureSnapshot(
                        incognito, /* clearUnusedNodes= */ false, CallbackUtils.emptyRunnable());
            }
        };
    }

    private TabModel getTabModel(boolean incognito) {
        return mTabModelSelector.getModel(incognito);
    }

    private static ProfileAndCollection getProfileAndCollection(
            TabModelSelector selector, boolean incognito) {
        TabModel tabModel = selector.getModel(incognito);
        Profile profile = tabModel.getProfile();
        assert profile != null;
        JniPtr<TabStripCollection> tabStripCollection = tabModel.getTabStripCollection();
        assert tabStripCollection != null;
        return new ProfileAndCollection(profile, tabStripCollection);
    }

    private void initializeTrackingSuite(boolean incognito) {
        initCollectionTracking(incognito);
        initVisualDataTracking(incognito);
        initActiveTabTracking(incognito);
    }

    private void onActiveTabChange(boolean incognito) {
        saveStructureSnapshot(
                incognito, /* clearUnusedNodes= */ false, CallbackUtils.emptyRunnable());
    }

    private boolean wasModelCreated(boolean incognito) {
        return getTabModel(incognito).getTabModelType() != TabModelType.EMPTY;
    }

    private void cleanActiveTabTracking(boolean incognito) {
        if (!wasModelCreated(incognito)) return;

        mActiveTabCache.stopTracking(incognito);
        TabModel model = mTabModelSelector.getModel(incognito);
        Callback<@Nullable Tab> obs =
                incognito ? mIncognitoActiveTabObserver : mRegularActiveTabObserver;
        model.getCurrentTabSupplier().removeObserver(obs);
    }

    private static class ProfileAndCollection {
        public final Profile profile;
        public final JniPtr<TabStripCollection> collection;

        public ProfileAndCollection(Profile profile, JniPtr<TabStripCollection> collection) {
            this.profile = profile;
            this.collection = collection;
        }
    }

    /** Manages the Synchronizer for a {@link TabModel}. */
    private class SynchronizerManager {
        private final boolean mIncognito;
        private @SynchronizerState int mState = SynchronizerState.START;
        private @Nullable Runnable mInitRestoreOrchestratorCallback;
        private boolean mIsRestoreCancelled;
        private int mResetGeneration;
        private boolean mHasResavedAfterRaze;

        SynchronizerManager(boolean incognito) {
            mIncognito = incognito;
        }

        /**
         * Performs a single best-effort full save after a database raze while tracking.
         *
         * @return Whether a full resave was triggered.
         */
        public boolean resaveIfTracking() {
            if (mState != SynchronizerState.TRACKING || mHasResavedAfterRaze) {
                return false;
            }
            if (getTabModel(mIncognito).getProfile() == null) {
                return false;
            }
            reset(/* clearUnpersistedTabs= */ false);
            mHasResavedAfterRaze = true;
            fullSaveAndInitTracking(mIncognito);
            mState = SynchronizerState.TRACKING;
            return true;
        }

        public void onDataLoaded(StorageLoadedData data) {
            mIsRestoreCancelled = false;
            if (mIsAuthoritative && data.getLoadedTabStates().length > 0) {
                assert mState == SynchronizerState.START;
                mState = SynchronizerState.MODEL_PENDING;
                mInitRestoreOrchestratorCallback = () -> initRestoreOrchestrator(data, mIncognito);
                // This handles the case where the model was already created before data
                // loaded (e.g. standard regular windows, or incognito windows where we
                // missed IncognitoTabModelObserver#onIncognitoModelCreated()).
                if (wasModelCreated(mIncognito)) {
                    onModelCreated();
                }
            }
        }

        public void onModelCreated() {
            if (!mIsAuthoritative && !mIsRestoreFinished) return;
            if (mIsAuthoritative && mState == SynchronizerState.MODEL_PENDING) {
                mState = SynchronizerState.RESTORING;
                assumeNonNull(mInitRestoreOrchestratorCallback).run();
                mInitRestoreOrchestratorCallback = null;
                initVisualDataTracking(mIncognito);
                initActiveTabTracking(mIncognito);
                if (getTabModel(mIncognito).getCurrentTabSupplier().get() != null) {
                    onActiveTabChange(mIncognito);
                }
            } else if (mState == SynchronizerState.START && !mLoadIncognitoTabsOnStart) {
                if (fullSaveAndInitTracking(mIncognito)) {
                    mState = SynchronizerState.TRACKING;
                }
            }
        }

        public void onRestoreFinished() {
            if (mState == SynchronizerState.START) {
                if (wasModelCreated(mIncognito)) {
                    if (fullSaveAndInitTracking(mIncognito)) {
                        mState = SynchronizerState.TRACKING;
                    }
                } else if (!mIsAuthoritative) {
                    markModelCaughtUp(mIncognito);
                }
            } else if (mIsAuthoritative && mState == SynchronizerState.MODEL_PENDING) {
                mInitRestoreOrchestratorCallback = null;
                mState = SynchronizerState.START;
            } else if (mIsAuthoritative && mState == SynchronizerState.RESTORING) {
                mState = SynchronizerState.TRACKING;
                if (!mDatabaseRazed || !resaveIfTracking()) {
                    initCollectionTracking(mIncognito);
                    saveStructureSnapshot(
                            mIncognito,
                            /* clearUnusedNodes= */ true,
                            CallbackUtils.emptyRunnable());
                }
            }
            if (mIncognito) {
                mLoadIncognitoTabsOnStart = false;
            }
        }

        public void onRestoreCancelled() {
            if (mState == SynchronizerState.TRACKING) return;
            if (!mIsRestoreCancelled
                    && (mState == SynchronizerState.RESTORING
                            || (mState == SynchronizerState.START
                                    && (!mIncognito || mLoadIncognitoTabsOnStart)))) {
                cancelRestore(mIncognito);
                mIsRestoreCancelled = true;
            }
            mInitRestoreOrchestratorCallback = null;
            mState = SynchronizerState.START;
            if (mIncognito) {
                mLoadIncognitoTabsOnStart = false;
            }
        }

        /**
         * Resets tracking state for this synchronizer.
         *
         * @param clearUnpersistedTabs Whether to clear tracked unpersisted tabs.
         */
        void reset(boolean clearUnpersistedTabs) {
            mResetGeneration++;
            getDirtyTabs(mIncognito).clear();
            if (clearUnpersistedTabs) {
                getUnpersistedTabs(mIncognito).clear();
            }
            if (mIncognito) {
                if (mIncognitoSynchronizer != null) {
                    mIncognitoSynchronizer.destroy();
                    mIncognitoSynchronizer = null;
                }
                mLoadIncognitoTabsOnStart = false;
            } else {
                if (mRegularSynchronizer != null) {
                    mRegularSynchronizer.destroy();
                    mRegularSynchronizer = null;
                }
            }
            getTabModel(mIncognito)
                    .removeTabGroupObserver(
                            mIncognito
                                    ? mIncognitoVisualDataUpdateObserver
                                    : mRegularVisualDataUpdateObserver);
            mState = SynchronizerState.START;
            mInitRestoreOrchestratorCallback = null;
            mIsRestoreCancelled = false;
            mHasResavedAfterRaze = false;
            cleanActiveTabTracking(mIncognito);
        }
    }
}
