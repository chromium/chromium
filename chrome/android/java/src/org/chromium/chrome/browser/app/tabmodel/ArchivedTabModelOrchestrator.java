// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.tabmodel;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.app.tabmodel.TabPersistentStoreFactory.buildAuthoritativeStore;
import static org.chromium.chrome.browser.app.tabmodel.TabPersistentStoreFactory.buildShadowStore;
import static org.chromium.chrome.browser.tabwindow.TabWindowManager.ARCHIVED_WINDOW_TAG;

import android.content.Context;
import android.util.SparseBooleanArray;
import android.util.SparseIntArray;

import androidx.annotation.CheckResult;
import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.Callback;
import org.chromium.base.CallbackController;
import org.chromium.base.ContextUtils;
import org.chromium.base.ObserverList;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.base.TimeUtils;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.Contract;
import org.chromium.build.annotations.EnsuresNonNull;
import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.build.annotations.RequiresNonNull;
import org.chromium.build.annotations.ServiceImpl;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.browsing_data.BrowsingDataBridge;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileKeyedMap;
import org.chromium.chrome.browser.profiles.ProfileTokenProvider;
import org.chromium.chrome.browser.session_crypto.SessionStateCryptor;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabArchiveSettings;
import org.chromium.chrome.browser.tab.TabArchiver;
import org.chromium.chrome.browser.tab.TabArchiverImpl;
import org.chromium.chrome.browser.tab.TabDestroyStatus;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab.tab_restore.HistoricalTabModelObserver;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tab_ui.close_all_tabs.CloseAllTabsHelper;
import org.chromium.chrome.browser.tabmodel.AccumulatingTabCreator;
import org.chromium.chrome.browser.tabmodel.ArchivedTabCountTracker;
import org.chromium.chrome.browser.tabmodel.ArchivedTabCreator;
import org.chromium.chrome.browser.tabmodel.ArchivedTabModelSelectorHolder;
import org.chromium.chrome.browser.tabmodel.ArchivedTabModelSelectorImpl;
import org.chromium.chrome.browser.tabmodel.AsyncTabParamsManager;
import org.chromium.chrome.browser.tabmodel.NextTabPolicy;
import org.chromium.chrome.browser.tabmodel.RecordingTabCreatorManager;
import org.chromium.chrome.browser.tabmodel.TabCollectionTabModelImpl;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabCreatorManager;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorBase;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorObserver;
import org.chromium.chrome.browser.tabmodel.TabModelType;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.browser.tabmodel.TabOrchestratorType;
import org.chromium.chrome.browser.tabmodel.TabPersistentStore;
import org.chromium.chrome.browser.tabmodel.TabbedModeTabPersistencePolicy;
import org.chromium.chrome.browser.tabmodel.undo.UndoClosureCallback;
import org.chromium.chrome.browser.tabpersistence.TabMetadataFileManager;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.ui.base.WindowAndroid;

import java.lang.annotation.ElementType;
import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.lang.annotation.Target;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashSet;
import java.util.IdentityHashMap;
import java.util.List;
import java.util.Objects;
import java.util.Set;
import java.util.function.Supplier;

/**
 * Glue-level class that manages the lifetime of {@link TabPersistentStore} and {@link
 * TabModelSelectorImpl} for archived tabs. Uses the base logic from TabModelOrchestrator to wire
 * the store and selector. This class is tied to a profile, and will be cleaned up when the profile
 * goes away.
 */
@NullMarked
public class ArchivedTabModelOrchestrator extends TabModelOrchestrator {
    /** Observer for the ArchivedTabModelOrchestrator class. */
    public interface Observer {
        /**
         * Called when the archived {@link TabModel} is created.
         *
         * @param archivedTabModel The {@link TabModel} that was created.
         */
        void onTabModelCreated(TabModel archivedTabModel);
    }

    /**
     * {@link BrowsingDataBridge.ArchivedTabsLeaseDelegate} implementation loaded via {@code
     * ServiceLoaderUtil}.
     */
    @ServiceImpl(BrowsingDataBridge.ArchivedTabsLeaseDelegate.class)
    public static final class ArchivedTabsLeaseDelegateImpl
            implements BrowsingDataBridge.ArchivedTabsLeaseDelegate {
        @Override
        public void runWithArchivedTabsReady(
                Profile profile, Callback<@Nullable Destroyable> onReady) {
            runWithArchivedTabsReadyForBrowsingData(profile, onReady);
        }
    }

    /** Reasons for acquiring a lease on {@link ArchivedTabModelOrchestrator}. */
    @IntDef({
        LeaseReason.STARTUP_DECLUTTER_PASS,
        LeaseReason.RECURRING_DECLUTTER_PASS,
        LeaseReason.RESCUE_ARCHIVED_TABS,
        LeaseReason.PERSISTENT_STORE_CLEANER,
        LeaseReason.ARCHIVED_TABS_DIALOG,
        LeaseReason.DRAG_TO_ARCHIVE,
        LeaseReason.SEARCH_OVERLAY,
        LeaseReason.FOR_TESTING,
        LeaseReason.UNDO_CLOSE_ALL_TABS,
        LeaseReason.QUICK_DELETE,
        LeaseReason.TAB_ARCHIVER,
        LeaseReason.CLEAR_BROWSING_DATA
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface LeaseReason {
        int STARTUP_DECLUTTER_PASS = 0;
        int RECURRING_DECLUTTER_PASS = 1;
        int RESCUE_ARCHIVED_TABS = 2;
        int PERSISTENT_STORE_CLEANER = 3;
        int ARCHIVED_TABS_DIALOG = 4;
        int DRAG_TO_ARCHIVE = 5;
        int SEARCH_OVERLAY = 6;
        int FOR_TESTING = 7;
        int UNDO_CLOSE_ALL_TABS = 8;
        int QUICK_DELETE = 9;
        int TAB_ARCHIVER = 10;
        int CLEAR_BROWSING_DATA = 11;
    }

    // These values are persisted to logs. Entries should not be renumbered and
    // numeric values should never be reused.
    // LINT.IfChange(ArchivedTabsClearBrowsingDataOutcome)
    /** Outcome of preparing archived tabs before clearing browsing data. */
    @IntDef({
        ArchivedTabsClearBrowsingDataOutcome.FAST_SKIP,
        ArchivedTabsClearBrowsingDataOutcome.READY_SYNC,
        ArchivedTabsClearBrowsingDataOutcome.READY_ASYNC,
        ArchivedTabsClearBrowsingDataOutcome.NO_ORCHESTRATOR,
        ArchivedTabsClearBrowsingDataOutcome.DESTROYED_WHILE_WAITING,
        ArchivedTabsClearBrowsingDataOutcome.TIMEOUT,
    })
    @Target(ElementType.TYPE_USE)
    @Retention(RetentionPolicy.SOURCE)
    @interface ArchivedTabsClearBrowsingDataOutcome {
        int FAST_SKIP = 0;
        int READY_SYNC = 1;
        int READY_ASYNC = 2;
        int NO_ORCHESTRATOR = 3;
        int DESTROYED_WHILE_WAITING = 4;
        int TIMEOUT = 5;
        int NUM_ENTRIES = 6;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/tab/enums.xml:ArchivedTabsClearBrowsingDataOutcome)

    private static final int GRACE_PERIOD_DELAY_MS = 5000;
    // Covers typical 1-4s archived tab restore latency plus slow-device tail before falling back.
    private static final long CLEAR_BROWSING_DATA_WAIT_TIMEOUT_MS = 10_000L;
    private static final List<TabbedModeTabModelOrchestrator> sSavedActivityOrchestrators =
            new ArrayList<>();
    private static @Nullable ProfileKeyedMap<ArchivedTabModelOrchestrator> sProfileMap;
    private static @Nullable ArchivedTabModelOrchestrator sInstanceForTesting;

    // TODO(crbug.com/333572160): Rely on PKM destroy infra when it's working.
    private static final TabWindowManager.Observer sTabWindowManagerObserver =
            new TabWindowManager.Observer() {
                @Override
                public void onAllWindowsDestroyed() {
                    destroyProfileKeyedMap();
                }
            };

    private final TabArchiveSettings.Observer mTabArchiveSettingsObserver =
            new TabArchiveSettings.Observer() {
                @Override
                public void onSettingChanged() {
                    // In the case where CTA was destroyed in the background, skip rescuing
                    // archived tabs. It will be picked up when CTA is re-created, and the tab
                    // model orchestrator is re-registered.
                    if (!getTabArchiveSettings().getArchiveEnabled()
                            && !sSavedActivityOrchestrators.isEmpty()) {
                        rescueArchivedTabs(sSavedActivityOrchestrators.get(0));
                    }
                }
            };

    private final TabArchiver.Observer mTabArchiverObserver =
            new TabArchiver.Observer() {
                @Override
                public void onArchivePersistedTabDataCreated() {
                    assumeNonNull(mTabArchiver);
                    if (mTriggerAutodeleteAfterDataCreated) {
                        mTabArchiver.doAutodeletePass();
                        mTriggerAutodeleteAfterDataCreated = false;
                    }
                }
            };

    private final Profile mProfile;
    // TODO(crbug.com/331689555): Figure out how to do synchronization. Only one instance should
    // really be using this at a time and it makes things like undo messy if it is supported in
    // multiple places simultaneously.
    private final TabCreatorManager mArchivedTabCreatorManager;
    private final RecordingTabCreatorManager mRecordingTabCreatorManager;
    private final AsyncTabParamsManager mAsyncTabParamsManager;
    private final ObserverList<Observer> mArchivedModelObservers = new ObserverList<>();
    private final ObserverList<Runnable> mDestroyCallbacks = new ObserverList<>();

    // Currently used to perform shadow operations for an alternative storage. Not always enabled.
    private final AccumulatingTabCreator mRegularShadowTabCreator = new AccumulatingTabCreator();
    private final AccumulatingTabCreator mIncognitoShadowTabCreator = new AccumulatingTabCreator();
    private final SettableNonNullObservableSupplier<Boolean> mTabStateInitializedSupplier =
            ObservableSuppliers.createNonNull(false);
    private final Set<TabbedModeTabModelOrchestrator> mPendingRescueOrchestrators =
            Collections.newSetFromMap(new IdentityHashMap<>());
    private final List<Runnable> mPendingDeclutterPassCompletions = new ArrayList<>();
    private final long mCreationTimeMs;

    private @MonotonicNonNull WindowAndroid mWindow;
    private @MonotonicNonNull TabArchiver mTabArchiver;
    private @MonotonicNonNull TabCreator mArchivedTabCreator;
    private @MonotonicNonNull SessionStateCryptor mSessionStateCryptor;
    private boolean mInitCalled;
    private boolean mNativeLibraryReadyCalled;
    private boolean mLoadStateCalled;
    private boolean mRestoreTabsCalled;
    private boolean mRescueTabsCalled;
    private boolean mRescueTabGroupsCalled;
    private CallbackController mCallbackController = new CallbackController();
    private @Nullable HistoricalTabModelObserver mHistoricalTabModelObserver;
    private boolean mTriggerAutodeleteAfterDataCreated;
    private @Nullable TabGroupSyncService mTabGroupSyncService;
    private ArchivedTabCountTracker mArchivedTabCountTracker = new ArchivedTabCountTracker();
    private int mLeaseCount;
    private @Nullable Runnable mGracePeriodTeardownRunnable;
    private @Nullable CallbackController mTeardownCallbackController;
    private @Nullable Destroyable mRescueLease;
    private boolean mIsDestroyed;

    /** Returns whether the given profile is valid for accessing the orchestrator. */
    @Contract("null -> false")
    private static boolean isValidProfile(@Nullable Profile profile) {
        return profile != null
                && profile.isNativeInitialized()
                && !profile.shutdownStarted()
                && !profile.isOffTheRecord();
    }

    private static @Nullable TabContentManager findTabContentManager(Profile profile) {
        TabContentManager fallbackManager = null;
        for (TabbedModeTabModelOrchestrator orchestrator : sSavedActivityOrchestrators) {
            TabContentManager manager = orchestrator.getTabContentManager();
            if (manager == null || manager.isDestroyed()) continue;
            if (Objects.equals(orchestrator.getOriginalProfile(), profile)) {
                return manager;
            }
            if (fallbackManager == null) {
                fallbackManager = manager;
            }
        }
        return fallbackManager;
    }

    @Nullable TabContentManager getTabContentManager() {
        return findTabContentManager(mProfile);
    }

    /**
     * Returns an orchestrator for {@code profile} (initializing its tab models when a {@link
     * TabContentManager} is available) if available or creatable without instantiating a zombie
     * entry in {@link #sProfileMap} when no {@link TabContentManager} exists, or {@code null}
     * otherwise.
     */
    private static @Nullable ArchivedTabModelOrchestrator getOrCreateAndInitForProfile(
            @Nullable Profile profile) {
        ThreadUtils.assertOnUiThread();
        ArchivedTabModelOrchestrator orchestrator = getIfInstantiatedForProfile(profile);
        if (orchestrator != null) {
            if (!orchestrator.areTabModelsInitialized()) {
                TabContentManager tabContentManager = orchestrator.getTabContentManager();
                if (tabContentManager != null) {
                    orchestrator.maybeCreateAndInitTabModels(
                            tabContentManager, new SessionStateCryptor());
                }
            }
            return orchestrator;
        }
        if (sInstanceForTesting != null || !isValidProfile(profile)) {
            return null;
        }
        TabContentManager tabContentManager = findTabContentManager(profile);
        if (tabContentManager == null) {
            return null;
        }
        orchestrator = getForProfile(profile);
        orchestrator.maybeCreateAndInitTabModels(tabContentManager, new SessionStateCryptor());
        return orchestrator;
    }

    /**
     * Acquires a lease on the ArchivedTabModelOrchestrator for the given profile. If the
     * orchestrator is not currently instantiated, it will be created and initialized.
     *
     * @param profile The {@link Profile} to acquire a lease for.
     * @param reason The reason describing the lease consumer.
     * @return A {@link Destroyable} token that decrements the lease count upon destruction.
     */
    @CheckResult
    public static @Nullable Destroyable acquireLease(
            @Nullable Profile profile, @LeaseReason int reason) {
        ArchivedTabModelOrchestrator orchestrator = getOrCreateAndInitForProfile(profile);
        return orchestrator != null ? orchestrator.acquireLease(reason) : null;
    }

    /**
     * Synchronously returns whether the orchestrator is currently resident in memory.
     *
     * @param profile The {@link Profile} to check.
     * @return Whether the orchestrator is instantiated for the given profile.
     */
    public static boolean isInstantiatedForProfile(@Nullable Profile profile) {
        return getIfInstantiatedForProfile(profile) != null;
    }

    /**
     * Synchronously returns the orchestrator if resident in memory, or null otherwise.
     *
     * @param profile The {@link Profile} to check.
     * @return The orchestrator instance if instantiated, or null.
     */
    public static @Nullable ArchivedTabModelOrchestrator getIfInstantiatedForProfile(
            @Nullable Profile profile) {
        ThreadUtils.assertOnUiThread();
        if (sInstanceForTesting != null) {
            return sInstanceForTesting.isDestroyed() ? null : sInstanceForTesting;
        }
        if (!isValidProfile(profile) || sProfileMap == null) {
            return null;
        }
        ArchivedTabModelOrchestrator orchestrator = sProfileMap.getForProfile(profile);
        return orchestrator != null && !orchestrator.isDestroyed() ? orchestrator : null;
    }

    /**
     * Returns the ArchivedTabModelOrchestrator that corresponds to the given profile. Must be
     * called after native initialization
     *
     * @param profile The {@link Profile} to build the ArchivedTabModelOrchestrator with.
     * @return The corresponding {@link ArchivedTabModelOrchestrator}.
     */
    public static ArchivedTabModelOrchestrator getForProfile(Profile profile) {
        ThreadUtils.assertOnUiThread();
        if (sInstanceForTesting != null) {
            return sInstanceForTesting;
        }
        assert profile != null : "Profile cannot be null.";
        assert profile.isNativeInitialized() : "Profile is not native initialized.";
        assert !profile.shutdownStarted() : "Profile shutdown already started.";
        if (!isValidProfile(profile)) {
            throw new IllegalStateException(
                    "Attempting to access ArchivedTabModelOrchestrator with invalid profile");
        }

        if (sProfileMap == null) {
            sProfileMap =
                    new ProfileKeyedMap<>(
                            ProfileKeyedMap.ProfileSelection.REDIRECTED_TO_ORIGINAL,
                            ArchivedTabModelOrchestrator::destroy);
            TabWindowManagerSingleton.getInstance().addObserver(sTabWindowManagerObserver);
        }

        return sProfileMap.getForProfile(profile, ArchivedTabModelOrchestrator::new);
    }

    /** Destroys the singleton profile keyed map. */
    public static void destroyProfileKeyedMap() {
        sSavedActivityOrchestrators.clear();
        ProfileKeyedMap<ArchivedTabModelOrchestrator> profileMap = sProfileMap;
        // This block can be called at times where sProfileMap may be null
        // (crbug.com/335684785). Probably not necessary now that the observer is unregistered.
        if (profileMap == null) return;
        // Null it out before destroying so mid-destroy lookups and re-entrant
        // calls see no live map, and #getForProfile still works if we go from
        // 1 -> 0 -> 1 activities.
        sProfileMap = null;
        TabWindowManager tabWindowManager = TabWindowManagerSingleton.getInstanceIfCreated();
        if (tabWindowManager != null) {
            tabWindowManager.removeObserver(sTabWindowManagerObserver);
        }
        profileMap.destroy();
    }

    @VisibleForTesting
    ArchivedTabModelOrchestrator(Profile profile) {
        mProfile = profile;
        mCreationTimeMs = TimeUtils.elapsedRealtimeMillis();
        mArchivedTabCreatorManager =
                (boolean incognito) -> {
                    assert !incognito : "Archived tab model does not support incognito.";
                    assert mArchivedTabCreator != null;
                    return mArchivedTabCreator;
                };
        mRecordingTabCreatorManager = new RecordingTabCreatorManager(mArchivedTabCreatorManager);
        mAsyncTabParamsManager = AsyncTabParamsManagerSingleton.getInstance();
        // TODO(crbug.com/359875260): This is a temporary solution to get the
        // ArchivedTabModelSelector from within the tabmodel package.
        ArchivedTabModelSelectorHolder.setInstanceFn(
                (profileQuery) -> {
                    ArchivedTabModelOrchestrator archivedTabModelOrchestrator =
                            getIfInstantiatedForProfile(profileQuery);
                    return archivedTabModelOrchestrator == null
                            ? null
                            : archivedTabModelOrchestrator.mTabModelSelector;
                });
    }

    @Override
    public @TabDestroyStatus int destroy() {
        return destroyInternal(/* archivedTabIdSnapshot= */ null);
    }

    @SuppressWarnings("NullAway")
    private @TabDestroyStatus int destroyInternal(
            @Nullable Set<@TabId Integer> archivedTabIdSnapshot) {
        if (mIsDestroyed) return TabDestroyStatus.NO_SHUTDOWN;
        mIsDestroyed = true;

        long residentDuration = TimeUtils.elapsedRealtimeMillis() - mCreationTimeMs;
        RecordHistogram.recordLongTimesHistogram(
                "Tabs.ArchivedTabs.TimeResidentMs", residentDuration);

        mArchivedModelObservers.clear();

        finishAllDeclutterPasses();
        finishRescueArchivedTabs();
        for (Runnable callback : mDestroyCallbacks) {
            callback.run();
        }
        mDestroyCallbacks.clear();
        if (mTeardownCallbackController != null) {
            mTeardownCallbackController.destroy();
            mTeardownCallbackController = null;
            mGracePeriodTeardownRunnable = null;
        }

        if (mCallbackController != null) {
            mCallbackController.destroy();
            mCallbackController = null;
        }

        if (mWindow != null) {
            mWindow.destroy();
            mWindow = null;
        }

        if (mNativeLibraryReadyCalled) {
            getTabArchiveSettings().removeObserver(mTabArchiveSettingsObserver);
        }

        if (mTabArchiver != null) {
            mTabArchiver.removeObserver(mTabArchiverObserver);
        }

        // Null out TabWindowManager's reference and hand off any teardown snapshot.
        TabWindowManager tabWindowManager = TabWindowManagerSingleton.getInstanceIfCreated();
        if (tabWindowManager != null && mTabModelSelector != null) {
            tabWindowManager.onArchivedTabModelSelectorDestroyed(
                    mTabModelSelector, archivedTabIdSnapshot);
        }

        if (mHistoricalTabModelObserver != null) {
            mHistoricalTabModelObserver.destroy();
            mHistoricalTabModelObserver = null;
        }

        if (mTabArchiver != null) {
            mTabArchiver.destroy();
            mTabArchiver = null;
        }

        if (mArchivedTabCountTracker != null) {
            mArchivedTabCountTracker.destroy();
            mArchivedTabCountTracker = null;
        }

        mTabStateInitializedSupplier.destroy();

        return super.destroy();
    }

    @Override
    public void saveState() {
        if (mIsDestroyed) return;
        super.saveState();
    }

    /** Returns whether the tab state has finished loading from disk. */
    public boolean isTabStateInitialized() {
        return !mIsDestroyed && mTabStateInitializedSupplier.get();
    }

    /** Returns a supplier for whether the tab state is initialized. */
    public NonNullObservableSupplier<Boolean> getTabStateInitializedSupplier() {
        return mTabStateInitializedSupplier;
    }

    private Destroyable addDestroyCallback(Runnable callback) {
        ThreadUtils.assertOnUiThread();
        assert !mIsDestroyed;
        mDestroyCallbacks.addObserver(callback);
        return () -> mDestroyCallbacks.removeObserver(callback);
    }

    /**
     * Runs a runnable once tab state is initialized, executing synchronously if already
     * initialized.
     *
     * @param runnable The runnable to execute.
     * @return A {@link Destroyable} handle to cancel a pending observer, or a no-op handle if
     *     already initialized.
     */
    public Destroyable runOnTabStateInitialized(Runnable runnable) {
        ThreadUtils.assertOnUiThread();
        assert !mIsDestroyed : "Cannot observe tab state on destroyed orchestrator.";
        if (isTabStateInitialized()) {
            runnable.run();
            return () -> {};
        }
        Callback<Boolean> observer =
                new Callback<Boolean>() {
                    @Override
                    public void onResult(Boolean initialized) {
                        if (initialized) {
                            mTabStateInitializedSupplier.removeObserver(this);
                            if (mIsDestroyed) return;
                            runnable.run();
                        }
                    }
                };
        mTabStateInitializedSupplier.addSyncObserver(observer);
        return () -> mTabStateInitializedSupplier.removeObserver(observer);
    }

    /** Acquires a lease on this orchestrator instance. */
    @CheckResult
    public Destroyable acquireLease(@LeaseReason int reason) {
        ThreadUtils.assertOnUiThread();
        assert !mIsDestroyed : "Cannot acquire lease on destroyed orchestrator.";
        if (mIsDestroyed || !ChromeFeatureList.sArchivedTabsTeardown.isEnabled()) {
            return () -> {};
        }

        if (mTeardownCallbackController != null) {
            mTeardownCallbackController.destroy();
            mTeardownCallbackController = null;
            mGracePeriodTeardownRunnable = null;
        }

        mLeaseCount++;
        boolean[] released = new boolean[] {false};
        return () -> {
            ThreadUtils.assertOnUiThread();
            if (!released[0]) {
                released[0] = true;
                releaseLeaseInternal(reason);
            }
        };
    }

    private void releaseLeaseInternal(@LeaseReason int reason) {
        ThreadUtils.assertOnUiThread();
        assert mLeaseCount > 0 : "Lease count underflow for reason: " + reason;
        mLeaseCount--;
        if (mLeaseCount == 0
                && !mIsDestroyed
                && ChromeFeatureList.sArchivedTabsTeardown.isEnabled()) {
            scheduleGracePeriodTeardown();
        }
    }

    private void scheduleGracePeriodTeardown() {
        if (mGracePeriodTeardownRunnable != null) return;
        CallbackController callbackController = new CallbackController();
        mTeardownCallbackController = callbackController;
        mGracePeriodTeardownRunnable =
                callbackController.makeCancelable(
                        () -> {
                            mGracePeriodTeardownRunnable = null;
                            mTeardownCallbackController = null;
                            if (mLeaseCount == 0 && !mIsDestroyed) {
                                performTeardown();
                            }
                        });
        PostTask.postDelayedTask(
                TaskTraits.UI_DEFAULT, mGracePeriodTeardownRunnable, GRACE_PERIOD_DELAY_MS);
    }

    private void performTeardown() {
        ThreadUtils.assertOnUiThread();
        if (mIsDestroyed || !ChromeFeatureList.sArchivedTabsTeardown.isEnabled()) return;

        ArchivedTabModelOrchestrator profileOwner =
                sProfileMap == null ? null : sProfileMap.getForProfile(mProfile);
        boolean isActiveOwner =
                (sInstanceForTesting == null || sInstanceForTesting == this)
                        && (profileOwner == null || profileOwner == this);
        @Nullable Set<@TabId Integer> archivedTabIdSnapshot = null;

        // CRITICAL DATA LOSS PREVENTION:
        // Only save state and snapshot archived tab IDs if this instance is the active owner and
        // tab state finished loading completely from disk.
        // If teardown happens mid-restore, the on-disk state is already the authoritative full
        // state. Saving a partially restored state would overwrite and truncate the disk file!
        if (isActiveOwner
                && mTabPersistentStore != null
                && !mTabPersistentStoreDestroyedEarly
                && areTabModelsInitialized()
                && isTabStateInitialized()) {
            saveState();
            if (mTabModelSelector != null) {
                archivedTabIdSnapshot = new HashSet<>();
                for (TabModel model : mTabModelSelector.getModels()) {
                    for (Tab tab : model.getComprehensiveModel()) {
                        archivedTabIdSnapshot.add(tab.getId());
                    }
                }
            }
        }

        // Evict from ProfileKeyedMap BEFORE destroying so that nothing invoked during
        // destruction (e.g. PersistentStoreCleaner, ArchivedTabModelSelectorHolder, or
        // child WindowAndroid/TabModelSelector observers) can observe or acquire a lease
        // on a half-destroyed instance. Only the active owner may evict; a stale instance
        // tearing down after being superseded must not clobber the active owner.
        if (sInstanceForTesting == this) {
            sInstanceForTesting = null;
        }
        if (isActiveOwner && sProfileMap != null && sProfileMap.getForProfile(mProfile) == this) {
            ArchivedTabModelOrchestrator removed = sProfileMap.removeForProfile(mProfile);
            assert removed == this;
        }
        destroyInternal(archivedTabIdSnapshot);
    }

    /** Adds an observer. */
    public void addObserver(Observer observer) {
        mArchivedModelObservers.addObserver(observer);
    }

    /** Removes an observer. */
    public void removeObserver(Observer observer) {
        mArchivedModelObservers.removeObserver(observer);
    }

    /**
     * Registers an activity orchestrator so its {@link TabContentManager} and historical observer
     * supplier are available if the archived orchestrator is live or initialized on demand.
     */
    public static void registerActivityOrchestrator(TabbedModeTabModelOrchestrator orchestrator) {
        ThreadUtils.assertOnUiThread();
        if (!sSavedActivityOrchestrators.contains(orchestrator)) {
            sSavedActivityOrchestrators.add(orchestrator);
        }
        ArchivedTabModelOrchestrator archived =
                getIfInstantiatedForProfile(orchestrator.getOriginalProfile());
        if (archived != null) {
            archived.onActivityOrchestratorRegistered(orchestrator);
        }
    }

    private static boolean shouldFastSkipForZeroArchivedTabs(Profile originalProfile) {
        TabArchiveSettings archiveSettings = TabArchiveSettings.getInstance();
        return !isInstantiatedForProfile(originalProfile)
                && archiveSettings.hasArchivedTabCountBeenSet()
                && archiveSettings.getArchivedTabCount() == 0;
    }

    /**
     * Ensures archived tab state is initialized and holds a lease while tab browsing data is
     * cleared, invoking {@code onReady} with the lease or {@code null} when no lease is held.
     */
    @VisibleForTesting
    static void runWithArchivedTabsReadyForBrowsingData(
            Profile profile, Callback<@Nullable Destroyable> onReady) {
        ThreadUtils.assertOnUiThread();
        if (!ChromeFeatureList.sArchivedTabsTeardown.isEnabled() || profile.isOffTheRecord()) {
            onReady.onResult(null);
            return;
        }
        Profile originalProfile = profile.getOriginalProfile();
        if (!isValidProfile(originalProfile)) {
            onReady.onResult(null);
            return;
        }

        if (shouldFastSkipForZeroArchivedTabs(originalProfile)) {
            recordClearBrowsingDataOutcome(ArchivedTabsClearBrowsingDataOutcome.FAST_SKIP);
            onReady.onResult(null);
            return;
        }

        ArchivedTabModelOrchestrator orchestrator = getOrCreateAndInitForProfile(originalProfile);
        if (orchestrator == null || !orchestrator.areTabModelsInitialized()) {
            recordClearBrowsingDataOutcome(ArchivedTabsClearBrowsingDataOutcome.NO_ORCHESTRATOR);
            onReady.onResult(null);
            return;
        }

        Destroyable lease = orchestrator.acquireLease(LeaseReason.CLEAR_BROWSING_DATA);

        if (orchestrator.isTabStateInitialized()) {
            recordClearBrowsingDataOutcome(ArchivedTabsClearBrowsingDataOutcome.READY_SYNC);
            onReady.onResult(lease);
            return;
        }

        long waitStartMs = TimeUtils.elapsedRealtimeMillis();
        CallbackController timeoutController = new CallbackController();

        class Finisher {
            boolean mCompleted;
            @Nullable Destroyable mInitHandle;
            @Nullable Destroyable mDestroyHandle;

            void finish(
                    @ArchivedTabsClearBrowsingDataOutcome int outcome,
                    @Nullable Destroyable resultLease,
                    boolean postCallback) {
                if (mCompleted) return;
                mCompleted = true;
                timeoutController.destroy();
                if (mInitHandle != null) {
                    mInitHandle.destroy();
                    mInitHandle = null;
                }
                if (mDestroyHandle != null) {
                    mDestroyHandle.destroy();
                    mDestroyHandle = null;
                }
                RecordHistogram.recordTimesHistogram(
                        "Tabs.ArchivedTabs.ClearBrowsingData.WaitTimeMs",
                        TimeUtils.elapsedRealtimeMillis() - waitStartMs);
                if (resultLease == null) {
                    lease.destroy();
                }
                if (postCallback) {
                    PostTask.postTask(
                            TaskTraits.UI_DEFAULT,
                            () -> {
                                if (resultLease != null && orchestrator.isDestroyed()) {
                                    recordClearBrowsingDataOutcome(
                                            ArchivedTabsClearBrowsingDataOutcome
                                                    .DESTROYED_WHILE_WAITING);
                                    resultLease.destroy();
                                    onReady.onResult(null);
                                    return;
                                }
                                recordClearBrowsingDataOutcome(outcome);
                                onReady.onResult(resultLease);
                            });
                } else {
                    recordClearBrowsingDataOutcome(outcome);
                    onReady.onResult(resultLease);
                }
            }
        }
        Finisher finisher = new Finisher();

        // Post destroy completion so browsing-data removal does not re-enter mid-destroy before
        // super.destroy() unregisters from TabModelList.
        finisher.mDestroyHandle =
                orchestrator.addDestroyCallback(
                        () ->
                                finisher.finish(
                                        ArchivedTabsClearBrowsingDataOutcome
                                                .DESTROYED_WHILE_WAITING,
                                        /* resultLease= */ null,
                                        /* postCallback= */ true));
        PostTask.postDelayedTask(
                TaskTraits.UI_DEFAULT,
                timeoutController.makeCancelable(
                        () ->
                                finisher.finish(
                                        ArchivedTabsClearBrowsingDataOutcome.TIMEOUT,
                                        /* resultLease= */ null,
                                        /* postCallback= */ false)),
                CLEAR_BROWSING_DATA_WAIT_TIMEOUT_MS);
        // Post init completion so archived tabs are not closed inline during observer broadcast.
        finisher.mInitHandle =
                orchestrator.runOnTabStateInitialized(
                        () ->
                                finisher.finish(
                                        ArchivedTabsClearBrowsingDataOutcome.READY_ASYNC,
                                        lease,
                                        /* postCallback= */ true));
    }

    private static void recordClearBrowsingDataOutcome(
            @ArchivedTabsClearBrowsingDataOutcome int outcome) {
        RecordHistogram.recordEnumeratedHistogram(
                "Tabs.ArchivedTabs.ClearBrowsingData.Outcome",
                outcome,
                ArchivedTabsClearBrowsingDataOutcome.NUM_ENTRIES);
    }

    @VisibleForTesting
    void onActivityOrchestratorRegistered(TabbedModeTabModelOrchestrator orchestrator) {
        updateTabContentManager(getTabContentManager());
        registerHistoricalObserverSupplier(orchestrator);
    }

    private void registerHistoricalObserverSupplier(TabbedModeTabModelOrchestrator orchestrator) {
        Profile activityProfile = orchestrator.getOriginalProfile();
        Supplier<@Nullable TabModel> supplier =
                orchestrator.getArchivedHistoricalObserverSupplier();
        if ((activityProfile == null || Objects.equals(activityProfile, mProfile))
                && supplier != null) {
            initializeHistoricalTabModelObserver(supplier);
        }
    }

    /**
     * Registers an orchestrator as active for declutter. Runs a declutter pass (skipping the
     * initial archive pass when the orchestrator belongs to a recreated activity), and schedules a
     * recurring pass for long-running chrome instances (e.g. chrome is open but in the background
     * for weeks).
     */
    public void registerTabModelOrchestrator(TabbedModeTabModelOrchestrator orchestrator) {
        registerActivityOrchestrator(orchestrator);
        assertNativeReady();
        if (!getTabArchiveSettings().getArchiveEnabled()) {
            rescueArchivedTabs(orchestrator);
        } else if (orchestrator.isFromRecreating()) {
            TabModelUtils.runOnTabStateInitialized(
                    mCallbackController.makeCancelable(
                            () -> {
                                if (mIsDestroyed || orchestrator.isDestroyed()) return;
                                assertNativeReady();
                                mTabArchiver.onArchivePassSkipped();
                                orchestrator.onDeclutterPassCompleted();
                            }),
                    mTabModelSelector,
                    assertNonNull(orchestrator.getTabModelSelector()));
        } else {
            doDeclutterPass(orchestrator);
        }
    }

    /** Unregisters an orchestrator when it's destroyed. */
    public static void unregisterTabModelOrchestrator(TabbedModeTabModelOrchestrator orchestrator) {
        ThreadUtils.assertOnUiThread();
        sSavedActivityOrchestrators.remove(orchestrator);
        ArchivedTabModelOrchestrator archived =
                getIfInstantiatedForProfile(orchestrator.getOriginalProfile());
        if (archived != null) {
            archived.onActivityOrchestratorUnregistered(orchestrator);
        }
    }

    @VisibleForTesting
    void onActivityOrchestratorUnregistered(TabbedModeTabModelOrchestrator orchestrator) {
        updateTabContentManager(getTabContentManager());
        Supplier<@Nullable TabModel> supplier =
                orchestrator.getArchivedHistoricalObserverSupplier();
        if (supplier != null) {
            removeHistoricalTabModelObserver(supplier);
        }
        if (mPendingRescueOrchestrators.remove(orchestrator)
                && mPendingRescueOrchestrators.isEmpty()) {
            maybeDestroyRescueLease();
        }
    }

    public static boolean isOrchestratorRegistered(TabbedModeTabModelOrchestrator orchestrator) {
        return sSavedActivityOrchestrators.contains(orchestrator);
    }

    /** Returns a supplier for the archive tab count. */
    public NonNullObservableSupplier<Integer> getTabCountSupplier() {
        return getTabArchiveSettings().getArchivedTabCountSupplier();
    }

    public @Nullable TabModel getTabModel() {
        // If the tab model selector isn't ready yet, then return a placeholder supplier.
        if (getTabModelSelector() == null) return null;
        return getTabModelSelector().getModel(/* incognito= */ false);
    }

    /** Returns whether the orchestrator has been destroyed. */
    public boolean isDestroyed() {
        return mIsDestroyed;
    }

    /** Returns the {@link Profile} associated with this orchestrator. */
    public Profile getProfile() {
        return mProfile;
    }

    /** Returns whether the archived tab model has been initialized. */
    public boolean isTabModelInitialized() {
        return mInitCalled;
    }

    /**
     * Creates and initializes the class and fields, this must be called in the UI thread and can be
     * expensive therefore it should be called from DeferredStartupHandler. Although the lifecycle
     * methods inherited from {@link TabModelOrchestrator} are public, they aren't meant to be
     * called directly. - The {@link TabModelSelector} and the {@link TabPersistentStore} are
     * created. - The #onNativeLibraryReady method is called which plumbs these signals to the
     * TabModelSelector and TabPersistentStore. - The tab state is loaded. - The tab state is
     * restored.
     *
     * <p>Calling this multiple times (e.g. from separate chrome windows) has no effect and is safe
     * to do.
     */
    public void maybeCreateAndInitTabModels(
            TabContentManager tabContentManager, SessionStateCryptor sessionStateCryptor) {
        // NullAway complains about the early return. Split the method in two so the inner method
        // is the initializer.
        if (mIsDestroyed || mInitCalled) return;
        maybeCreateAndInitTabModelsInternal(tabContentManager, sessionStateCryptor);
    }

    private void updateTabContentManager(@Nullable TabContentManager tabContentManager) {
        if (!areTabModelsInitialized()) return;
        if (mTabPersistencePolicy != null) {
            mTabPersistencePolicy.setTabContentManager(tabContentManager);
        }
        if (getTabModel() instanceof TabCollectionTabModelImpl tabCollectionModel) {
            tabCollectionModel.setTabContentManager(tabContentManager);
        }
    }

    @EnsuresNonNull({
        "mArchivedTabCreator",
        "mTabModelSelector",
        "mTabPersistencePolicy",
        "mTabPersistentStore",
        "mWindow",
        "mSessionStateCryptor",
        "mOriginalProfileToken",
    })
    private void assertCreated() {
        assert mArchivedTabCreator != null;
        assert mTabModelSelector != null;
        assert mTabPersistencePolicy != null;
        assert mTabPersistentStore != null;
        assert mWindow != null;
        assert mSessionStateCryptor != null;
        assert mOriginalProfileToken != null;
    }

    @EnsuresNonNull({
        "mArchivedTabCreator",
        "mTabModelSelector",
        "mTabPersistencePolicy",
        "mTabPersistentStore",
        "mWindow",
        "mTabArchiver",
        "mTabGroupSyncService"
    })
    private void assertNativeReady() {
        assertCreated();
        assert mTabArchiver != null;
        assert mTabGroupSyncService != null;
    }

    private void maybeCreateAndInitTabModelsInternal(
            TabContentManager tabContentManager, SessionStateCryptor sessionStateCryptor) {
        mInitCalled = true;
        ThreadUtils.assertOnUiThread();
        assert tabContentManager != null;

        Context context = ContextUtils.getApplicationContext();
        mWindow = new WindowAndroid(context, /* occlusionTrackingAllowed= */ false);
        mArchivedTabCreator = new ArchivedTabCreator(mWindow);
        mSessionStateCryptor = sessionStateCryptor;

        mTabModelSelector =
                new ArchivedTabModelSelectorImpl(
                        mProfile,
                        mArchivedTabCreatorManager,
                        () -> NextTabPolicy.LOCATIONAL,
                        mAsyncTabParamsManager);
        TabWindowManager tabWindowManager = TabWindowManagerSingleton.getInstance();
        tabWindowManager.setArchivedTabModelSelector(mTabModelSelector);

        mOriginalProfileToken = ProfileTokenProvider.fromProfile(mProfile);
        mTabPersistencePolicy =
                new TabbedModeTabPersistencePolicy(
                        mOriginalProfileToken,
                        TabMetadataFileManager.getMetadataFileName(ARCHIVED_WINDOW_TAG),
                        /* otherWindowTag= */ null,
                        /* mergeTabsOnStartup= */ false,
                        /* tabMergingEnabled= */ false,
                        ObservableSuppliers.createNonNull(false)) {

                    @Override
                    public void notifyStateLoaded(int tabCountAtStartup) {
                        // Intentional no-op.
                    }
                };

        mMigrationManager =
                new PersistentStoreMigrationManagerImpl(mOriginalProfileToken, ARCHIVED_WINDOW_TAG);
        mTabPersistentStore =
                buildAuthoritativeStore(
                        TabOrchestratorType.ARCHIVED,
                        mMigrationManager,
                        mTabPersistencePolicy,
                        mTabModelSelector,
                        mRecordingTabCreatorManager,
                        tabWindowManager,
                        ARCHIVED_WINDOW_TAG,
                        mOriginalProfileToken,
                        sessionStateCryptor,
                        /* recordLegacyTabCountMetrics= */ false,
                        /* isFromRecreating= */ false);

        wireSelectorAndStore();
        markTabModelsInitialized();

        // This will be called from a deferred task which sets up the entire class, so therefore all
        // of the methods required for proper initialization need to be called here.
        onNativeLibraryReady(tabContentManager);
        loadState(
                /* ignoreIncognitoFiles= */ true,
                /* ignoreRegularFiles= */ false,
                /* onStandardActiveIndexRead= */ null);
        restoreTabs(/* setActiveTab= */ false);

        TabModel model = mTabModelSelector.getModel(/* incognito= */ false);
        TabModelUtils.runOnTabStateInitialized(
                mTabModelSelector,
                mCallbackController.makeCancelable(
                        (selector) -> {
                            mArchivedTabCountTracker.setupInternalObservers(
                                    model, mTabGroupSyncService);
                            // Resolve TabArchiveSettings at call time rather than binding a
                            // method reference; the singleton may be replaced (and the old
                            // instance destroyed) while this orchestrator is still alive.
                            mArchivedTabCountTracker
                                    .getSupplier()
                                    .addSyncObserverAndPostIfNonNull(
                                            (count) ->
                                                    getTabArchiveSettings()
                                                            .setArchivedTabCount(count));
                            mTabStateInitializedSupplier.set(true);
                        }));

        for (Observer observer : mArchivedModelObservers) {
            observer.onTabModelCreated(model);
        }

        mHistoricalTabModelObserver = new HistoricalTabModelObserver(model);
        for (TabbedModeTabModelOrchestrator activityOrchestrator : sSavedActivityOrchestrators) {
            registerHistoricalObserverSupplier(activityOrchestrator);
        }
    }

    /**
     * Begins the process of decluttering tabs if it hasn't been started already.
     *
     * @param orchestrator Contains the regular {@link TabModelSelector} to do a declutter pass for.
     */
    public void doDeclutterPass(TabbedModeTabModelOrchestrator orchestrator) {
        ThreadUtils.assertOnUiThread();
        assertCreated();
        TabModelUtils.runOnTabStateInitialized(
                mCallbackController.makeCancelable(() -> doDeclutterPassImpl(orchestrator)),
                mTabModelSelector,
                assertNonNull(orchestrator.getTabModelSelector()));
    }

    private void doDeclutterPassImpl(TabbedModeTabModelOrchestrator orchestrator) {
        if (mIsDestroyed || orchestrator.isDestroyed()) return;
        assertNativeReady();
        if (!getTabArchiveSettings().getArchiveEnabled()) {
            orchestrator.onDeclutterPassCompleted();
            return;
        }
        pauseSaveTabList(orchestrator);

        var observer =
                new TabArchiver.Observer() {
                    final Runnable mCompletion =
                            () -> {
                                if (mTabArchiver != null) {
                                    mTabArchiver.removeObserver(this);
                                }
                                resumeSaveTabList(orchestrator);
                                if (!orchestrator.isDestroyed()) {
                                    orchestrator.onDeclutterPassCompleted();
                                }
                            };

                    @Override
                    public void onDeclutterPassCompleted() {
                        if (mPendingDeclutterPassCompletions.remove(mCompletion)) {
                            mCompletion.run();
                        }
                    }
                };
        mPendingDeclutterPassCompletions.add(observer.mCompletion);
        mTabArchiver.addObserver(observer);

        mTriggerAutodeleteAfterDataCreated = true;
        mTabArchiver.doArchivePass(assertNonNull(orchestrator.getTabModelSelector()));
    }

    private void finishAllDeclutterPasses() {
        List<Runnable> completions = new ArrayList<>(mPendingDeclutterPassCompletions);
        mPendingDeclutterPassCompletions.clear();
        for (Runnable completion : completions) {
            completion.run();
        }
    }

    /**
     * Begins the process of rescuing archived tabs if it hasn't been started already. Rescuing tabs
     * will move them from the archived tab model into the normal tab model of the context this is
     * called from.
     *
     * @param orchestrator The orchestrator to save the rescued archived tabs.
     */
    public void rescueArchivedTabs(TabbedModeTabModelOrchestrator orchestrator) {
        ThreadUtils.assertOnUiThread();
        if (mRescueTabsCalled) {
            orchestrator.onRescueArchivedTabsCompleted();
            return;
        }
        assertCreated();
        if (!mPendingRescueOrchestrators.add(orchestrator)) return;
        if (mRescueLease == null) {
            mRescueLease = acquireLease(LeaseReason.RESCUE_ARCHIVED_TABS);
        }
        TabModelSelector selector = assertNonNull(orchestrator.getTabModelSelector());
        TabModelUtils.runOnTabStateInitialized(
                mCallbackController.makeCancelable(
                        () -> rescueArchivedTabsImpl(selector, orchestrator)),
                mTabModelSelector,
                selector);
        rescueArchivedTabGroups();
    }

    private void rescueArchivedTabsImpl(
            TabModelSelector selector, TabbedModeTabModelOrchestrator orchestrator) {
        if (mIsDestroyed
                || mRescueTabsCalled
                || orchestrator.isDestroyed()
                || !mPendingRescueOrchestrators.contains(orchestrator)) {
            return;
        }
        mRescueTabsCalled = true;
        assertNativeReady();
        pauseSaveTabList(orchestrator);
        mTabArchiver.rescueArchivedTabs(
                selector.getTabCreatorManager().getTabCreator(/* incognito= */ false));
        resumeSaveTabList(orchestrator);
        finishRescueArchivedTabs();
    }

    private void finishRescueArchivedTabs() {
        List<TabbedModeTabModelOrchestrator> pendingOrchestrators =
                new ArrayList<>(mPendingRescueOrchestrators);
        mPendingRescueOrchestrators.clear();
        maybeDestroyRescueLease();
        for (TabbedModeTabModelOrchestrator pendingOrchestrator : pendingOrchestrators) {
            if (!pendingOrchestrator.isDestroyed()) {
                pendingOrchestrator.onRescueArchivedTabsCompleted();
            }
        }
    }

    private void maybeDestroyRescueLease() {
        if (mRescueLease != null) {
            mRescueLease.destroy();
            mRescueLease = null;
        }
    }

    private void rescueArchivedTabGroups() {
        if (mTabGroupSyncService == null) return;

        if (mRescueTabGroupsCalled) return; // prevents calling when already called once
        mRescueTabGroupsCalled = true;

        // Clear all {@link SavedTabGroup}s of possible archived status as the rescue operation.
        for (String syncGroupId : mTabGroupSyncService.getAllGroupIds()) {
            SavedTabGroup savedTabGroup = mTabGroupSyncService.getGroup(syncGroupId);

            if (savedTabGroup != null && savedTabGroup.archivalTimeMs != null) {
                mTabGroupSyncService.updateArchivalStatus(syncGroupId, /* archivalStatus= */ false);
            }
        }
    }

    public void initializeHistoricalTabModelObserver(
            Supplier<@Nullable TabModel> regularTabModelSupplier) {
        if (mHistoricalTabModelObserver != null) {
            mHistoricalTabModelObserver.addSecondaryTabModelSupplier(regularTabModelSupplier);
        }
    }

    public void removeHistoricalTabModelObserver(
            Supplier<@Nullable TabModel> regularTabModelSupplier) {
        if (mHistoricalTabModelObserver != null) {
            mHistoricalTabModelObserver.removeSecondaryTabModelSupplier(regularTabModelSupplier);
        }
    }

    /**
     * Creates a {@link CloseAllTabsHelper.ArchivedTabsDelegate} for coordinating archived tab
     * lifecycle and unarchiving during a close-all-tabs operation.
     *
     * @param tabModelSelector The {@link TabModelSelector} for the activity closing all tabs.
     */
    public static CloseAllTabsHelper.ArchivedTabsDelegate createCloseAllTabsDelegate(
            TabModelSelector tabModelSelector) {
        return new CloseAllTabsDelegateImpl(tabModelSelector);
    }

    private static final class CloseAllTabsDelegateImpl
            implements CloseAllTabsHelper.ArchivedTabsDelegate {
        private final TabModelSelector mTabModelSelector;
        private @Nullable Destroyable mLease;
        private @Nullable Destroyable mCleanupWait;

        CloseAllTabsDelegateImpl(TabModelSelector tabModelSelector) {
            mTabModelSelector = tabModelSelector;
        }

        private @Nullable Profile getValidOriginalProfile() {
            TabModel regularTabModel = mTabModelSelector.getModel(/* incognito= */ false);
            Profile profile = regularTabModel.getProfile();
            if (regularTabModel.getTabModelType() == TabModelType.EMPTY || profile == null) {
                return null;
            }
            Profile originalProfile = profile.getOriginalProfile();
            return isValidProfile(originalProfile) ? originalProfile : null;
        }

        @Override
        public @Nullable Destroyable prepareForCloseAll(Runnable onReadyToClose) {
            ThreadUtils.assertOnUiThread();
            assert mLease == null && mCleanupWait == null;
            if (TabArchiveSettings.getInstance().getArchivedTabCount() == 0) {
                return null;
            }
            Profile originalProfile = getValidOriginalProfile();
            if (originalProfile == null) {
                return null;
            }
            ArchivedTabModelOrchestrator orchestrator =
                    getOrCreateAndInitForProfile(originalProfile);
            if (orchestrator == null || !orchestrator.areTabModelsInitialized()) {
                return null;
            }
            // Acquire and immediately release if already ready so a resurrected orchestrator
            // starts its grace-period teardown timer even when prepareForCloseAll returns null.
            Destroyable lease = orchestrator.acquireLease(LeaseReason.RESCUE_ARCHIVED_TABS);
            if (orchestrator.isTabStateInitialized()) {
                lease.destroy();
                return null;
            }

            mLease = lease;
            Runnable onReady =
                    () -> {
                        cleanupWait();
                        onReadyToClose.run();
                    };
            Destroyable destroyObserver = orchestrator.addDestroyCallback(onReady);
            Destroyable initObserver = orchestrator.runOnTabStateInitialized(onReady);
            mCleanupWait =
                    () -> {
                        initObserver.destroy();
                        destroyObserver.destroy();
                    };
            return () -> {
                cleanupWait();
                releaseLease();
            };
        }

        private void cleanupWait() {
            ThreadUtils.assertOnUiThread();
            if (mCleanupWait == null) return;
            Destroyable cleanupWait = mCleanupWait;
            mCleanupWait = null;
            cleanupWait.destroy();
        }

        private void releaseLease() {
            if (mLease == null) return;
            Destroyable lease = mLease;
            mLease = null;
            lease.destroy();
        }

        @Override
        public @Nullable UndoClosureCallback unarchiveAndGetUndoCallback() {
            ThreadUtils.assertOnUiThread();
            Profile originalProfile = getValidOriginalProfile();
            ArchivedTabModelOrchestrator orchestrator =
                    originalProfile != null ? getIfInstantiatedForProfile(originalProfile) : null;
            @Nullable UndoClosureCallback undoCallback =
                    originalProfile != null && orchestrator != null
                            ? orchestrator.unarchiveTabsAndGetUndoCallback(
                                    mTabModelSelector, originalProfile)
                            : null;
            cleanupWait();
            releaseLease();
            return undoCallback;
        }
    }

    /**
     * Unarchives all archived tabs into the regular {@link TabModel} so they will be closed
     * alongside regular tabs during a close-all-tabs operation, and returns an {@link
     * UndoClosureCallback} receiving a mapping from pre-close tab IDs to restored tab IDs to
     * re-archive them if the closure is undone. Returns {@code null} if the archived tab models are
     * not yet initialized or there are no archived tabs.
     *
     * @param tabModelSelector The {@link TabModelSelector} for the activity closing all tabs.
     * @param originalProfile Validated original {@link Profile} owning the archived tab model.
     */
    private @Nullable UndoClosureCallback unarchiveTabsAndGetUndoCallback(
            TabModelSelector tabModelSelector, Profile originalProfile) {
        ThreadUtils.assertOnUiThread();
        if (!areTabModelsInitialized() || !isTabStateInitialized()) {
            return null;
        }
        TabModel archivedTabModel = getTabModel();
        if (archivedTabModel == null || archivedTabModel.getCount() == 0) {
            return null;
        }

        List<Tab> tabsToUnarchive = TabModelUtils.convertTabListToListOfTabs(archivedTabModel);
        SparseBooleanArray previouslyArchivedTabIds =
                new SparseBooleanArray(tabsToUnarchive.size());
        for (Tab tab : tabsToUnarchive) {
            previouslyArchivedTabIds.put(tab.getId(), true);
        }
        getTabArchiver()
                .unarchiveAndRestoreTabs(
                        tabModelSelector
                                .getTabCreatorManager()
                                .getTabCreator(/* incognito= */ false),
                        tabsToUnarchive,
                        /* updateTimestamp= */ true,
                        /* areTabsBeingOpened= */ false);

        return new UndoCloseAllTabsHandler(
                tabModelSelector, originalProfile, previouslyArchivedTabIds);
    }

    private static class UndoCloseAllTabsHandler
            implements UndoClosureCallback, TabModelSelectorObserver {
        private final TabModelSelector mTabModelSelector;
        private final Profile mOriginalProfile;
        private final SparseBooleanArray mPreviouslyArchivedTabIds;
        private boolean mHasRun;
        private @Nullable Runnable mCleanup;

        UndoCloseAllTabsHandler(
                TabModelSelector tabModelSelector,
                Profile originalProfile,
                SparseBooleanArray previouslyArchivedTabIds) {
            mTabModelSelector = tabModelSelector;
            mOriginalProfile = originalProfile;
            mPreviouslyArchivedTabIds = previouslyArchivedTabIds;
        }

        private @Nullable TabModel getValidRegularTabModel() {
            if (!isValidProfile(mOriginalProfile)) return null;
            TabModel regularTabModel = mTabModelSelector.getModel(/* incognito= */ false);
            if (regularTabModel.getTabModelType() == TabModelType.EMPTY
                    || regularTabModel.getProfile() == null) {
                return null;
            }
            return regularTabModel;
        }

        private SparseBooleanArray resolveTabIdsToRearchive(SparseIntArray oldToNewTabIds) {
            SparseBooleanArray remappedTabIds = new SparseBooleanArray();
            for (int i = 0; i < mPreviouslyArchivedTabIds.size(); i++) {
                @TabId int oldId = mPreviouslyArchivedTabIds.keyAt(i);
                @TabId int newId = oldToNewTabIds.get(oldId, Tab.INVALID_TAB_ID);
                if (newId != Tab.INVALID_TAB_ID) {
                    remappedTabIds.put(newId, true);
                }
            }
            return remappedTabIds;
        }

        @Override
        public void onUndo(SparseIntArray oldToNewTabIds) {
            ThreadUtils.assertOnUiThread();
            if (mHasRun) return;
            mHasRun = true;
            TabModel regularTabModel = getValidRegularTabModel();
            if (regularTabModel == null) return;
            SparseBooleanArray tabIdsToRearchive = resolveTabIdsToRearchive(oldToNewTabIds);
            if (tabIdsToRearchive.size() == 0) return;
            ArchivedTabModelOrchestrator undoOrchestrator =
                    getOrCreateAndInitForProfile(mOriginalProfile);
            if (undoOrchestrator == null || !undoOrchestrator.areTabModelsInitialized()) {
                return;
            }

            Destroyable lease = undoOrchestrator.acquireLease(LeaseReason.UNDO_CLOSE_ALL_TABS);
            if (undoOrchestrator.isTabStateInitialized()) {
                rearchiveTabs(undoOrchestrator, regularTabModel, tabIdsToRearchive);
                lease.destroy();
                return;
            }

            mTabModelSelector.addObserver(this);
            Destroyable destroyObserver = undoOrchestrator.addDestroyCallback(this::cleanup);
            Destroyable initObserver =
                    undoOrchestrator.runOnTabStateInitialized(
                            () -> {
                                ThreadUtils.assertOnUiThread();
                                TabModel asyncRegularTabModel = getValidRegularTabModel();
                                if (asyncRegularTabModel != null) {
                                    rearchiveTabs(
                                            undoOrchestrator,
                                            asyncRegularTabModel,
                                            tabIdsToRearchive);
                                }
                                cleanup();
                            });
            mCleanup =
                    () -> {
                        initObserver.destroy();
                        mTabModelSelector.removeObserver(this);
                        destroyObserver.destroy();
                        lease.destroy();
                    };
        }

        private void rearchiveTabs(
                ArchivedTabModelOrchestrator undoOrchestrator,
                TabModel regularTabModel,
                SparseBooleanArray tabIdsToRearchive) {
            assert !undoOrchestrator.isDestroyed();
            List<Tab> tabsToArchive = new ArrayList<>();
            for (Tab tab : regularTabModel) {
                if (tabIdsToRearchive.get(tab.getId()) && !tab.isClosing() && !tab.isDestroyed()) {
                    tabsToArchive.add(tab);
                }
            }
            if (!tabsToArchive.isEmpty()) {
                undoOrchestrator
                        .getTabArchiver()
                        .archiveAndRemoveTabs(regularTabModel, tabsToArchive);
            }
        }

        @Override
        public void onDestroyed() {
            cleanup();
        }

        private void cleanup() {
            if (mCleanup == null) return;
            Runnable cleanup = mCleanup;
            mCleanup = null;
            cleanup.run();
        }
    }

    // TabModelOrchestrator lifecycle methods.

    @Override
    public void onNativeLibraryReady(TabContentManager tabContentManager) {
        if (mNativeLibraryReadyCalled) return;
        mNativeLibraryReadyCalled = true;
        super.onNativeLibraryReady(tabContentManager);

        assertCreated();
        if (!mTabPersistentStoreDestroyedEarly) {
            mShadowTabPersistentStore =
                    buildShadowStore(
                            mMigrationManager,
                            mRegularShadowTabCreator,
                            mIncognitoShadowTabCreator,
                            mTabModelSelector,
                            mRecordingTabCreatorManager,
                            mTabPersistencePolicy,
                            mTabPersistentStore,
                            ARCHIVED_WINDOW_TAG,
                            mOriginalProfileToken,
                            mSessionStateCryptor,
                            TabOrchestratorType.ARCHIVED,
                            /* isNonOtrOnly= */ true,
                            /* isFromRecreating= */ false);
            if (mShadowTabPersistentStore != null) {
                mShadowTabPersistentStore.onNativeLibraryReady();
            }
            markStoresInitialized();
        }

        TabArchiveSettings archiveSettings = getTabArchiveSettings();
        archiveSettings.addObserver(mTabArchiveSettingsObserver);
        mTabGroupSyncService = assertNonNull(TabGroupSyncServiceFactory.getForProfile(mProfile));
        TabModel regularTabModel = mTabModelSelector.getModel(/* incognito= */ false);

        mTabArchiver =
                new TabArchiverImpl(
                        regularTabModel,
                        mArchivedTabCreator,
                        archiveSettings,
                        System::currentTimeMillis,
                        mTabGroupSyncService,
                        () -> acquireLease(LeaseReason.TAB_ARCHIVER));
        mTabArchiver.addObserver(mTabArchiverObserver);
    }

    @Override
    public void loadState(
            boolean ignoreIncognitoFiles,
            boolean ignoreRegularFiles,
            @Nullable Callback<String> onStandardActiveIndexRead) {
        if (mLoadStateCalled) return;
        mLoadStateCalled = true;
        assert ignoreIncognitoFiles : "Must ignore incognito files for archived tabs.";
        super.loadState(ignoreIncognitoFiles, ignoreRegularFiles, onStandardActiveIndexRead);
    }

    @Override
    public void restoreTabs(boolean setActiveTab) {
        if (mRestoreTabsCalled) return;
        mRestoreTabsCalled = true;
        assert !setActiveTab : "Cannot set active tab on archived tabs.";
        super.restoreTabs(setActiveTab);
    }

    @Override
    public void cleanupInstance(int instanceId) {
        assert false : "Not reached.";
    }

    // Getter methods

    public TabArchiveSettings getTabArchiveSettings() {
        return TabArchiveSettings.getInstance();
    }

    public TabArchiver getTabArchiver() {
        assert mTabArchiver != null;
        return mTabArchiver;
    }

    // Private methods

    @RequiresNonNull("mTabPersistentStore")
    private void pauseSaveTabList(TabbedModeTabModelOrchestrator orchestrator) {
        // Temporarily disable #saveTabListAsynchronously while running a bulk operation.
        orchestrator.getTabPersistentStore().pauseSaveTabList();
        mTabPersistentStore.pauseSaveTabList();
    }

    private void resumeSaveTabList(TabbedModeTabModelOrchestrator orchestrator) {
        // Re-enable #saveTabListAsynchronously after running a bulk operation.
        // This triggers saves to the backing stores. It's possible we crash/are shutdown after
        // the first and before the second. For this reason, it's critical that we resume the
        // archived side before the tabbed side. This will cause tab duplication instead of data
        // loss. Duplication will be cleaned up and handled on the next restart. While data loss
        // would not be recoverable.
        if (mTabPersistentStore != null) {
            mTabPersistentStore.resumeSaveTabList();
        }
        if (!orchestrator.isDestroyed()) {
            orchestrator.getTabPersistentStore().resumeSaveTabList();
        }
    }

    // Testing-specific methods

    /** Returns the {@link TabCreator} for archived tabs. */
    public TabCreator getArchivedTabCreatorForTesting() {
        assertCreated();
        return mArchivedTabCreatorManager.getTabCreator(false);
    }

    public void resetRescueArchivedTabsForTesting() {
        mRescueTabsCalled = false;
        mPendingRescueOrchestrators.clear();
    }

    public void setRescueTabsCalledForTesting(boolean called) {
        mRescueTabsCalled = called;
    }

    public void resetRescueArchivedTabGroupsForTesting() {
        mRescueTabGroupsCalled = false;
    }

    public void setTabModelSelectorForTesting(TabModelSelectorBase tabModelSelector) {
        TabModelSelectorBase previous = mTabModelSelector;
        mTabModelSelector = tabModelSelector;
        mTabStateInitializedSupplier.set(tabModelSelector.isTabStateInitialized());
        if (previous != null && previous != tabModelSelector) {
            ResettersForTesting.register(
                    () -> ThreadUtils.runOnUiThreadBlocking(previous::destroy));
        }
    }

    public int getLeaseCountForTesting() {
        return mLeaseCount;
    }

    public @Nullable Runnable getGracePeriodTeardownRunnableForTesting() {
        return mGracePeriodTeardownRunnable;
    }

    public void performTeardownForTesting() {
        performTeardown();
    }

    public void setTabArchiverForTesting(TabArchiver tabArchiver) {
        mTabArchiver = tabArchiver;
    }

    void setHistoricalTabModelObserverForTesting(
            @Nullable HistoricalTabModelObserver historicalTabModelObserver) {
        mHistoricalTabModelObserver = historicalTabModelObserver;
    }

    public void setTabGroupSyncServiceForTesting(TabGroupSyncService tabGroupSyncService) {
        mTabGroupSyncService = tabGroupSyncService;
    }

    public TabArchiveSettings.Observer getTabArchiveSettingsObserverForTesting() {
        return mTabArchiveSettingsObserver;
    }

    public void setArchivedTabCreatorForTesting(TabCreator tabCreator) {
        mArchivedTabCreator = tabCreator;
    }

    public void setWindowAndroidForTesting(WindowAndroid windowAndroid) {
        mWindow = windowAndroid;
    }

    public void setSessionStateCryptorForTesting(SessionStateCryptor sessionStateCryptor) {
        mSessionStateCryptor = sessionStateCryptor;
    }

    public static void setInstanceForTesting(@Nullable ArchivedTabModelOrchestrator instance) {
        var previous = sInstanceForTesting;
        sInstanceForTesting = instance;
        ResettersForTesting.register(() -> sInstanceForTesting = previous);
    }

    static void registerSavedActivityOrchestratorForTesting(
            TabbedModeTabModelOrchestrator orchestrator) {
        sSavedActivityOrchestrators.add(orchestrator);
        ResettersForTesting.register(() -> sSavedActivityOrchestrators.remove(orchestrator));
    }

    public static ArchivedTabModelOrchestrator createForTesting(Profile profile) {
        return new ArchivedTabModelOrchestrator(profile);
    }

    public void setTabStateInitializedForTesting(boolean initialized) {
        mTabStateInitializedSupplier.set(initialized);
    }

    public @Nullable Destroyable getRescueLeaseForTesting() {
        return mRescueLease;
    }

    public ObserverList<Observer> getObserversForTesting() {
        return mArchivedModelObservers;
    }

    public static List<TabbedModeTabModelOrchestrator>
            getActivityTabModelOrchestratorsForTesting() {
        return sSavedActivityOrchestrators;
    }
}
