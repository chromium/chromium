// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.tabmodel;

import androidx.annotation.WorkerThread;

import org.chromium.base.Callback;
import org.chromium.base.CallbackController;
import org.chromium.base.Log;
import org.chromium.base.Promise;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.SequencedTaskRunner;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.app.tabmodel.CustomTabAppTabModel.PersistedAppTabState;
import org.chromium.chrome.browser.customtabs.BaseCustomTabActivity;
import org.chromium.chrome.browser.customtabs.CustomTabTabPersistencePolicy;
import org.chromium.chrome.browser.customtabs.CustomTabsConnection;
import org.chromium.chrome.browser.customtabs.apptabs.TabbedCctAccountUtils;
import org.chromium.chrome.browser.customtabs.content.CustomTabActivityNavigationController.FinishReason;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.session_crypto.SessionStateCryptor;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorObserver;
import org.chromium.chrome.browser.tabpersistence.TabMetadataFileManager;
import org.chromium.chrome.browser.tabpersistence.TabMetadataFileManager.TabModelMetadata;
import org.chromium.chrome.browser.tabpersistence.TabMetadataFileManager.TabModelSelectorMetadata;
import org.chromium.chrome.browser.tabpersistence.TabStateDirectory;

import java.io.File;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.function.BooleanSupplier;

/**
 * Per-app, per-account singleton orchestrator for app-scoped Custom Tabs (Tabbed CCT).
 *
 * <p>Manages two kinds of tabs for a verified client app ({@code packageName}) and account ID:
 *
 * <ul>
 *   <li>Live {@link Tab}s in each {@code CustomTabActivity} (each owning its own {@link
 *       CustomTabsTabModelOrchestrator} for its {@code tab_state_active_<taskId>_<uuid>} file),
 *       aggregated across active Custom Tab activities via {@link #getActivityTabModelSelectors()}.
 *   <li>Closed tabs persisted on disk whose retired metadata files ({@code
 *       tab_state_retired_<taskId>_<uuid>_<timestamp>}) are merged into the canonical per-app
 *       metadata file ({@link CustomTabTabPersistencePolicy#APP_METADATA_FILE_NAME}).
 * </ul>
 *
 * <p>A singleton instance is maintained per client app ({@code packageName}), shared by Custom Tabs
 * opened with the same identity under the same account ID. Two instances for different accounts of
 * the same app cannot coexist: if a Custom Tab launches for account B while an instance for account
 * A is active, the account A instance is torn down by saving/retiring its active metadata, closing
 * its live {@link Tab}s, and finishing its Custom Tab activities before the account B instance
 * takes over.
 */
@NullMarked
public class CustomTabAppTabModelOrchestrator {
    private static final String TAG = "CctAppTabOrch";

    /** Active singleton orchestrator per verified client package name. */
    private static final Map<String, CustomTabAppTabModelOrchestrator> sInstancesByPackage =
            new HashMap<>();

    /**
     * Shared sequenced task runner for retiring, merging, and reading per-app metadata files across
     * all {@link CustomTabAppTabModelOrchestrator} instances. Lazily initialized so {@link
     * ResettersForTesting} can reset it between tests without leaking undrained tasks.
     */
    private static @Nullable SequencedTaskRunner sTaskRunner;

    private final String mClientPackageName;
    private final @Nullable String mAccountId;
    private final SessionStateCryptor mSessionStateCryptor = new SessionStateCryptor();
    private final List<BaseCustomTabActivity> mActivities = new ArrayList<>();
    private final List<TabModelSelector> mActivityTabModelSelectors = new ArrayList<>();
    private final Map<BaseCustomTabActivity, Callback<TabModelSelector>> mSelectorObservers =
            new HashMap<>();
    private final Map<TabModelSelector, TabModelSelectorObserver> mTabStateInitObservers =
            new HashMap<>();

    /**
     * Lifecycle: Initialized each time #createTabModel() is called to create a new
     * CustomTabsAppTabModel instance and passed to it for the UI. It is reused by #switchToTab
     * after returning from Tab switcher UI, to get the right TabState to unfreeze if the chosen tab
     * is from persisted disk state. Reset after use in #switchToTab or at #destroy.
     */
    // TODO(crbug.com/590128325): Consider the case where multiple Tab switcher UI screens run at
    // the same time, updating the underlying TabModel.
    private final Map<@TabId Integer, PersistedAppTabState> mPersistedTabs = new HashMap<>();

    private boolean mTornDown;
    private int mPersistedStateGeneration;

    private static SequencedTaskRunner getOrCreateTaskRunner() {
        if (sTaskRunner == null) {
            sTaskRunner = PostTask.createSequencedTaskRunner(TaskTraits.USER_BLOCKING_MAY_BLOCK);
            ResettersForTesting.register(() -> sTaskRunner = null);
        }
        return sTaskRunner;
    }

    /**
     * Returns the singleton {@link CustomTabAppTabModelOrchestrator} for the given {@code
     * clientPackageName} and {@code accountId}.
     *
     * <p>If an orchestrator already exists for {@code clientPackageName} under a different account,
     * the existing orchestrator is torn down first (closing all live tabs and Custom Tab activities
     * for the previous account, and cancelling any hidden tab preloaded for it) before creating the
     * new instance.
     *
     * @param activity The hosting Custom Tab activity.
     * @param clientPackageName Verified package name of the client app.
     * @param accountId Optional account ID from the launch intent, or null for the default account.
     * @return The {@link CustomTabAppTabModelOrchestrator} instance.
     */
    public static CustomTabAppTabModelOrchestrator getOrCreate(
            BaseCustomTabActivity activity, String clientPackageName, @Nullable String accountId) {
        ThreadUtils.assertOnUiThread();
        CustomTabAppTabModelOrchestrator existing = sInstancesByPackage.get(clientPackageName);
        if (existing != null && !existing.mTornDown) {
            if (!existing.isSameAccount(accountId)) {
                existing.tearDownForAccountSwitch(accountId);
            } else {
                existing.registerActivity(activity);
                existing.scheduleMergeRetiredMetadataFiles();
                return existing;
            }
        }

        CustomTabAppTabModelOrchestrator orchestrator =
                new CustomTabAppTabModelOrchestrator(clientPackageName, accountId);
        orchestrator.registerActivity(activity);
        if (sInstancesByPackage.isEmpty()) {
            ResettersForTesting.register(sInstancesByPackage::clear);
        }
        sInstancesByPackage.put(clientPackageName, orchestrator);
        orchestrator.scheduleMergeRetiredMetadataFiles();
        return orchestrator;
    }

    private CustomTabAppTabModelOrchestrator(String clientPackageName, @Nullable String accountId) {
        mClientPackageName = clientPackageName;
        mAccountId = accountId;
    }

    /**
     * Returns the active orchestrator instance for {@code clientPackageName}, or null. Used by the
     * Tab Switcher activity, which runs on top of the Custom Tab and has no direct reference.
     */
    public static @Nullable CustomTabAppTabModelOrchestrator getInstanceForPackage(
            String clientPackageName) {
        ThreadUtils.assertOnUiThread();
        return sInstancesByPackage.get(clientPackageName);
    }

    /**
     * Returns the active orchestrator for {@code clientPackageName} if it belongs to {@code
     * accountId}, or null. An orchestrator for another account is about to be torn down, so it must
     * not be used.
     */
    public static @Nullable CustomTabAppTabModelOrchestrator getInstanceForPackage(
            String clientPackageName, @Nullable String accountId) {
        CustomTabAppTabModelOrchestrator orchestrator = getInstanceForPackage(clientPackageName);
        return orchestrator != null && orchestrator.isSameAccount(accountId) ? orchestrator : null;
    }

    /**
     * Returns the most recently resumed live Custom Tab activity for {@code clientPackageName} and
     * {@code accountId}, or null. Activities that haven't resumed yet count from when they were
     * registered.
     */
    public static @Nullable BaseCustomTabActivity getMostRecentLiveActivity(
            String clientPackageName, @Nullable String accountId) {
        CustomTabAppTabModelOrchestrator orchestrator =
                getInstanceForPackage(clientPackageName, accountId);
        if (orchestrator == null) return null;
        for (int i = orchestrator.mActivities.size() - 1; i >= 0; i--) {
            BaseCustomTabActivity activity = orchestrator.mActivities.get(i);
            if (!activity.isFinishing() && !activity.isDestroyed()) return activity;
        }
        return null;
    }

    /** Marks {@code activity} as the most recently used one, e.g. when it resumes. */
    public void onActivityResumed(BaseCustomTabActivity activity) {
        if (mTornDown || !mActivities.remove(activity)) return;
        mActivities.add(activity);
    }

    /** Returns the client package name associated with this orchestrator. */
    public String getClientPackageName() {
        return mClientPackageName;
    }

    /**
     * Returns the account ID associated with this orchestrator, or null for the default account.
     */
    public @Nullable String getAccountId() {
        return mAccountId;
    }

    /** Returns the number of live activities currently sharing this orchestrator. */
    public int getActiveActivityCountForTesting() {
        return mActivities.size();
    }

    /**
     * Returns the cached {@link TabModelSelector}s of all live Custom Tab activities currently
     * registered with this orchestrator whose tab state has been initialized ({@link
     * TabModelSelector#isTabStateInitialized()}).
     */
    public List<TabModelSelector> getActivityTabModelSelectors() {
        ThreadUtils.assertOnUiThread();
        return Collections.unmodifiableList(mActivityTabModelSelectors);
    }

    /**
     * Same as {@link #createTabModel(BooleanSupplier, int)} with a never-canceled supplier and no
     * active tab ({@link Tab#INVALID_TAB_ID}).
     *
     * @return A {@link Promise} fulfilled with the new {@link CustomTabAppTabModel}.
     * @throws IllegalStateException if no initialized regular {@link TabModelSelector} is
     *     registered or if the registered regular {@link TabModel}s do not share a valid regular
     *     {@link Profile}.
     */
    public Promise<CustomTabAppTabModel> createTabModel() {
        return createTabModel(/* isCanceled= */ () -> false, Tab.INVALID_TAB_ID);
    }

    /**
     * Asynchronously constructs a new immutable {@link CustomTabAppTabModel} aggregating regular
     * live {@link Tab}s across {@link #getActivityTabModelSelectors()} and closed {@link Tab}s
     * listed in {@link CustomTabTabPersistencePolicy#APP_METADATA_FILE_NAME}, sorted in creation
     * order ({@link Tab#getId()} ascending, oldest first and most recently created last). The
     * {@link Tab} with {@code activeTabId}, if included, is exposed via {@link
     * CustomTabAppTabModel#getCurrentTabSupplier()} and {@link CustomTabAppTabModel#index()} so the
     * Tab Switcher can highlight it.
     *
     * <p>Persisted metadata and {@code TabState} files are read on the shared sequenced task runner
     * so reads serialize behind any pending retire or merge tasks without blocking the UI thread.
     * If another activity releases and schedules a metadata merge while the background read is in
     * flight, the read is automatically retried behind that merge so retired tabs are not missed.
     *
     * <p>The returned model is not cached or owned by this orchestrator; the caller (e.g. Tab
     * Switcher UI MVC) must always call {@link CustomTabAppTabModel#destroy()} on the fulfilled
     * model (even if the caller has since moved on) so dormant frozen {@link Tab}s instantiated
     * from {@code tab_state_app} are destroyed. In particular, callers must not silently drop the
     * {@link Promise} result via {@link CallbackController}, because frozen {@link Tab}s are
     * allocated before {@link Promise#fulfill} posts callbacks to the UI looper and would otherwise
     * leak. Pass {@code isCanceled} to skip frozen {@link Tab} allocation when the caller moves on
     * before the background read completes.
     *
     * @param isCanceled UI-thread supplier queried before starting and before instantiating frozen
     *     {@link Tab}s on the UI post-back. When {@code true}, skips allocating frozen {@link Tab}s
     *     and fulfills the {@link Promise} with a destroyed empty model.
     * @param activeTabId ID of the {@link Tab} to highlight (for example, the launching Custom
     *     Tab's current tab), or {@link Tab#INVALID_TAB_ID} for none.
     * @return A {@link Promise} fulfilled with the new {@link CustomTabAppTabModel}, or with a
     *     destroyed empty model if canceled or torn down.
     * @throws IllegalStateException if no initialized regular {@link TabModelSelector} is
     *     registered or if the registered regular {@link TabModel}s do not share a valid regular
     *     {@link Profile}.
     */
    public Promise<CustomTabAppTabModel> createTabModel(
            BooleanSupplier isCanceled, @TabId int activeTabId) {
        ThreadUtils.assertOnUiThread();
        if (mTornDown || isCanceled.getAsBoolean()) {
            return Promise.fulfilled(CustomTabAppTabModel.createDestroyedEmpty());
        }
        Profile regularProfile = resolveRegularProfile();
        Promise<CustomTabAppTabModel> promise = new Promise<>();
        loadTabModelAsync(regularProfile, promise, isCanceled, activeTabId);
        return promise;
    }

    private void loadTabModelAsync(
            Profile regularProfile,
            Promise<CustomTabAppTabModel> promise,
            BooleanSupplier isCanceled,
            @TabId int activeTabId) {
        ThreadUtils.assertOnUiThread();
        int expectedGeneration = mPersistedStateGeneration;
        getOrCreateTaskRunner()
                .execute(
                        () -> {
                            File stateDir =
                                    TabStateDirectory.getCustomTabAppStateDirectory(
                                            mClientPackageName, mAccountId);
                            List<PersistedAppTabState> persistedTabs =
                                    CustomTabAppTabModel.loadPersistedTabsOnBackgroundThread(
                                            stateDir, mSessionStateCryptor);
                            PostTask.postTask(
                                    TaskTraits.UI_DEFAULT,
                                    () -> {
                                        if (mTornDown
                                                || isCanceled.getAsBoolean()
                                                || regularProfile.shutdownStarted()) {
                                            promise.fulfill(
                                                    CustomTabAppTabModel.createDestroyedEmpty());
                                            return;
                                        }
                                        if (mPersistedStateGeneration != expectedGeneration) {
                                            loadTabModelAsync(
                                                    regularProfile,
                                                    promise,
                                                    isCanceled,
                                                    activeTabId);
                                            return;
                                        }
                                        Set<@TabId Integer> liveTabIds = collectLiveTabIds();
                                        mPersistedTabs.clear();
                                        for (PersistedAppTabState persistedTab : persistedTabs) {
                                            if (!liveTabIds.contains(persistedTab.tabId)) {
                                                mPersistedTabs.put(
                                                        persistedTab.tabId, persistedTab);
                                            }
                                        }
                                        promise.fulfill(
                                                CustomTabAppTabModel.create(
                                                        regularProfile,
                                                        mActivityTabModelSelectors,
                                                        persistedTabs,
                                                        activeTabId));
                                    });
                        });
    }

    private Set<@TabId Integer> collectLiveTabIds() {
        Set<@TabId Integer> liveTabIds = new HashSet<>();
        for (TabModelSelector selector : mActivityTabModelSelectors) {
            TabModel regularModel = selector.getModel(/* incognito= */ false);
            if (regularModel.isOffTheRecord()) {
                continue;
            }
            for (Tab tab : regularModel) {
                if (tab != null
                        && !tab.isOffTheRecord()
                        && !tab.isClosing()
                        && !tab.isDestroyed()) {
                    liveTabIds.add(tab.getId());
                }
            }
        }
        return liveTabIds;
    }

    /**
     * Switches {@code targetActivity} to display the tab identified by {@code tabId}:
     *
     * <ul>
     *   <li>If {@code tabId} is already in {@code targetActivity}, brings it to the foreground.
     *   <li>If {@code tabId} is live in another Custom Tab activity managed by this orchestrator,
     *       reparents that activity's regular {@link TabModel} into {@code targetActivity}, brings
     *       the selected {@link Tab} to the foreground, and closes the other activity.
     *   <li>Otherwise, looks up {@code tabId} in the persisted tabs cached by {@link
     *       #createTabModel}, restores the frozen tab into {@code targetActivity}'s regular {@link
     *       TabModel}, brings it to the foreground, and asynchronously removes its entry from
     *       {@code tab_state_app}.
     * </ul>
     *
     * @param targetActivity The active Custom Tab activity receiving the selected tab.
     * @param tabId The ID of the selected {@link Tab}.
     * @return {@code true} if the tab was found and switched/moved/restored; {@code false}
     *     otherwise.
     */
    public boolean switchToTab(BaseCustomTabActivity targetActivity, @TabId int tabId) {
        ThreadUtils.assertOnUiThread();
        if (mTornDown
                || !isActivityReady(targetActivity)
                || !mActivities.contains(targetActivity)
                || tabId == Tab.INVALID_TAB_ID) {
            return false;
        }

        // Selected tab is already in the current active CCT activity.
        Tab tabInTarget = findLiveRegularTab(targetActivity, tabId);
        if (tabInTarget != null) {
            mPersistedTabs.clear();
            targetActivity.getCustomTabActivityTabController().selectTab(tabInTarget);
            return true;
        }

        // Selected tab is live in another CCT activity.
        for (BaseCustomTabActivity sourceActivity : mActivities) {
            if (sourceActivity == targetActivity || !isActivityReady(sourceActivity)) {
                continue;
            }
            Tab tabInSource = findLiveRegularTab(sourceActivity, tabId);
            if (tabInSource != null) {
                mPersistedTabs.clear();
                moveTabsFromActivity(sourceActivity, targetActivity, tabInSource);
                return true;
            }
        }

        // Selected tab is a frozen persisted tab cached by loadTabModelAsync().
        PersistedAppTabState persistedTab = mPersistedTabs.get(tabId);
        if (persistedTab == null) {
            return false;
        }
        Tab restoredTab =
                targetActivity
                        .getCustomTabActivityTabController()
                        .restoreFrozenAppTab(
                                tabId, persistedTab.tabState, persistedTab.url, mClientPackageName);
        if (restoredTab == null) {
            return false;
        }
        mPersistedTabs.clear();
        scheduleRemoveTabFromAppMetadata(tabId);
        return true;
    }

    /**
     * Asynchronously removes {@code tabId} from {@link
     * CustomTabTabPersistencePolicy#APP_METADATA_FILE_NAME} on the shared metadata task runner.
     */
    private void scheduleRemoveTabFromAppMetadata(@TabId int tabId) {
        ThreadUtils.assertOnUiThread();
        mPersistedStateGeneration++;
        getOrCreateTaskRunner().execute(() -> removeTabFromAppMetadataOnBackgroundThread(tabId));
    }

    @WorkerThread
    private void removeTabFromAppMetadataOnBackgroundThread(@TabId int tabId) {
        ThreadUtils.assertOnBackgroundThread();
        File stateDir =
                TabStateDirectory.getCustomTabAppStateDirectory(mClientPackageName, mAccountId);
        File appMetadataFile =
                new File(stateDir, CustomTabTabPersistencePolicy.APP_METADATA_FILE_NAME);
        if (!appMetadataFile.exists()) {
            return;
        }
        LinkedHashMap<@TabId Integer, String> remainingTabs = new LinkedHashMap<>();
        if (!TabMetadataFileManager.readRegularTabsFromMetadataFile(appMetadataFile, remainingTabs)
                || remainingTabs.remove(tabId) == null) {
            return;
        }
        if (remainingTabs.isEmpty()) {
            if (appMetadataFile.delete()) {
                return;
            }
            Log.e(TAG, "Failed to delete empty app metadata file: %s", appMetadataFile);
        }
        writeTabsToAppMetadataFile(appMetadataFile, remainingTabs);
    }

    private static boolean writeTabsToAppMetadataFile(
            File appMetadataFile, LinkedHashMap<@TabId Integer, String> tabs) {
        TabModelMetadata normalMetadata =
                new TabModelMetadata(tabs.isEmpty() ? TabModel.INVALID_TAB_INDEX : tabs.size() - 1);
        for (Map.Entry<@TabId Integer, String> entry : tabs.entrySet()) {
            normalMetadata.ids.add(entry.getKey());
            normalMetadata.urls.add(entry.getValue());
        }
        TabModelMetadata incognitoMetadata = new TabModelMetadata(TabModel.INVALID_TAB_INDEX);
        return TabMetadataFileManager.saveListToFile(
                appMetadataFile, new TabModelSelectorMetadata(normalMetadata, incognitoMetadata));
    }

    private static boolean isActivityReady(BaseCustomTabActivity activity) {
        return !activity.isFinishing()
                && !activity.isDestroyed()
                && activity.areTabModelsInitialized()
                && activity.getTabModelSelector().isTabStateInitialized();
    }

    private static @Nullable Tab findLiveRegularTab(
            BaseCustomTabActivity activity, @TabId int tabId) {
        TabModel regularModel = activity.getTabModelSelector().getModel(/* incognito= */ false);
        Tab tab = regularModel.getTabById(tabId);
        return CustomTabAppTabModel.isEligibleLiveRegularTab(tab) ? tab : null;
    }

    private void moveTabsFromActivity(
            BaseCustomTabActivity sourceActivity,
            BaseCustomTabActivity targetActivity,
            Tab selectedTab) {
        TabModel sourceRegularModel =
                sourceActivity.getTabModelSelector().getModel(/* incognito= */ false);
        List<Tab> tabsToMove = new ArrayList<>();
        for (Tab tab : sourceRegularModel) {
            if (CustomTabAppTabModel.isEligibleLiveRegularTab(tab)) {
                tabsToMove.add(tab);
            }
        }
        assert tabsToMove.contains(selectedTab);

        // Mark the source activity as finishing for reparenting before detaching so any
        // onAllTabsClosed() callback does not overwrite FinishReason.REPARENTING with OTHER.
        sourceActivity.getCustomTabActivityNavigationController().finish(FinishReason.REPARENTING);
        // Tear down the persistent store before detaching (draining any in-flight SaveTabTask via
        // cancelOrWait()) so background writes do not race with targetActivity's saveState() or
        // deleteMetadataStateFileAsync().
        TabModelOrchestrator sourceOrchestrator =
                sourceActivity.getTabModelOrchestratorSupplier().get();
        if (sourceOrchestrator != null) {
            sourceOrchestrator.clearCurrentWindow();
            sourceOrchestrator.destroyTabPersistentStore();
        }
        sourceActivity.getCustomTabActivityTabController().detachTabsForMove(tabsToMove);
        // Source activity may already be stopped and skip onStopWithNative(), so delete its
        // active metadata file proactively.
        sourceActivity.getCustomTabTabPersistencePolicy().deleteMetadataStateFileAsync();

        // Proactively detach the source activity from this orchestrator in case it is already
        // stopped and skips onStopWithNative().
        sourceActivity.releaseAppTabModelOrchestrator();

        targetActivity
                .getCustomTabActivityTabController()
                .adoptReparentedTabs(tabsToMove, selectedTab);
    }

    private Profile resolveRegularProfile() {
        if (mActivityTabModelSelectors.isEmpty()) {
            throw new IllegalStateException(
                    "Cannot resolve regular Profile when mActivityTabModelSelectors is empty.");
        }
        Profile resolvedProfile = null;
        for (TabModelSelector selector : mActivityTabModelSelectors) {
            if (!selector.isTabStateInitialized()) {
                throw new IllegalStateException(
                        "Uninitialized TabModelSelector in mActivityTabModelSelectors.");
            }
            Profile profile = selector.getModel(/* incognito= */ false).getProfile();
            if (profile == null) {
                throw new IllegalStateException(
                        "Regular TabModel in mActivityTabModelSelectors has a null Profile.");
            }
            if (profile.isOffTheRecord()) {
                throw new IllegalStateException(
                        "Regular TabModel in mActivityTabModelSelectors has an OTR Profile.");
            }
            if (profile.shutdownStarted()) {
                throw new IllegalStateException(
                        "Regular TabModel in mActivityTabModelSelectors has a shutting-down"
                                + " Profile.");
            }
            if (resolvedProfile == null) {
                resolvedProfile = profile;
            } else if (!resolvedProfile.equals(profile)) {
                throw new IllegalStateException(
                        "All regular TabModels in mActivityTabModelSelectors must share the same"
                                + " Profile.");
            }
        }
        assert resolvedProfile != null;
        return resolvedProfile;
    }

    private boolean isSameAccount(@Nullable String otherAccountId) {
        return TabbedCctAccountUtils.isSameAccount(mAccountId, otherAccountId);
    }

    private void registerActivity(BaseCustomTabActivity activity) {
        if (mActivities.contains(activity)) {
            return;
        }
        mActivities.add(activity);
        Callback<TabModelSelector> observer =
                selector -> onActivitySelectorAvailable(activity, selector);
        mSelectorObservers.put(activity, observer);
        activity.getTabModelSelectorSupplier().addSyncObserverAndCallIfNonNull(observer);
    }

    private void onActivitySelectorAvailable(
            BaseCustomTabActivity activity, TabModelSelector selector) {
        if (mTornDown || !mActivities.contains(activity)) {
            return;
        }
        if (selector.isTabStateInitialized()) {
            unobserveSelectorTabStateInit(selector);
            if (!mActivityTabModelSelectors.contains(selector)) {
                mActivityTabModelSelectors.add(selector);
            }
            return;
        }
        if (mTabStateInitObservers.containsKey(selector)) {
            return;
        }
        TabModelSelectorObserver initObserver =
                new TabModelSelectorObserver() {
                    @Override
                    public void onTabStateInitialized() {
                        selector.removeObserver(this);
                        mTabStateInitObservers.remove(selector);
                        if (!mTornDown
                                && mActivities.contains(activity)
                                && !mActivityTabModelSelectors.contains(selector)) {
                            mActivityTabModelSelectors.add(selector);
                        }
                    }
                };
        mTabStateInitObservers.put(selector, initObserver);
        selector.addObserver(initObserver);
    }

    private void unobserveSelectorTabStateInit(TabModelSelector selector) {
        TabModelSelectorObserver initObserver = mTabStateInitObservers.remove(selector);
        if (initObserver != null) {
            selector.removeObserver(initObserver);
        }
    }

    private void unregisterActivitySelectorObserver(BaseCustomTabActivity activity) {
        Callback<TabModelSelector> observer = mSelectorObservers.remove(activity);
        if (observer != null) {
            activity.getTabModelSelectorSupplier().removeObserver(observer);
        }
        TabModelSelector selector = activity.getTabModelSelectorSupplier().get();
        if (selector != null) {
            unobserveSelectorTabStateInit(selector);
            mActivityTabModelSelectors.remove(selector);
        }
    }

    /**
     * Releases a {@link BaseCustomTabActivity}'s reference to this orchestrator when the activity
     * is destroyed. Destroys the orchestrator only when the last {@code CustomTabActivity} opened
     * for the same identity and account ID is closed.
     */
    public void releaseActivity(BaseCustomTabActivity activity) {
        ThreadUtils.assertOnUiThread();
        mActivities.remove(activity);
        unregisterActivitySelectorObserver(activity);
        if (mTornDown) {
            return;
        }
        if (mActivities.isEmpty()) {
            destroy();
        } else {
            scheduleMergeRetiredMetadataFiles();
        }
    }

    /** Returns whether this orchestrator has been destroyed. */
    public boolean isDestroyedForTesting() {
        return mTornDown;
    }

    /**
     * Drops the closed-tab state cached by {@link #createTabModel} for {@link #switchToTab}. Call
     * when the Tab Switcher closes without restoring a tab, so the cached state isn't kept in
     * memory for the rest of the Custom Tab session.
     */
    public void clearPersistedTabsCache() {
        ThreadUtils.assertOnUiThread();
        mPersistedTabs.clear();
    }

    /** Destroys this orchestrator and unregisters it from the active singleton map. */
    public void destroy() {
        ThreadUtils.assertOnUiThread();
        if (mTornDown) {
            return;
        }
        if (sInstancesByPackage.get(mClientPackageName) == this) {
            sInstancesByPackage.remove(mClientPackageName);
        }
        for (BaseCustomTabActivity activity : mActivities) {
            unregisterActivitySelectorObserver(activity);
        }
        for (Map.Entry<TabModelSelector, TabModelSelectorObserver> entry :
                mTabStateInitObservers.entrySet()) {
            entry.getKey().removeObserver(entry.getValue());
        }
        mTabStateInitObservers.clear();
        mActivities.clear();
        mActivityTabModelSelectors.clear();
        mSelectorObservers.clear();
        mPersistedTabs.clear();
        mTornDown = true;
    }

    /**
     * Tears down this orchestrator when a Custom Tab is launched for the same app under a different
     * account: saves and retires each Custom Tab activity's active metadata file to disk, closes
     * all live {@link Tab} objects for this account, finishes all Custom Tab activities for this
     * account, cancels any hidden tab this app preloaded for an account other than {@code
     * newAccountId}, and destroys this orchestrator.
     *
     * @param newAccountId Account ID of the Custom Tab launch that triggered the switch, or null
     *     for the default account.
     */
    private void tearDownForAccountSwitch(@Nullable String newAccountId) {
        ThreadUtils.assertOnUiThread();
        if (mTornDown) return;

        TabClosureParams closeAllParams =
                TabClosureParams.closeAllTabs().allowUndo(false).uponExit(true).build();
        List<BaseCustomTabActivity> activitiesToClose = new ArrayList<>(mActivities);
        for (BaseCustomTabActivity customTabActivity : activitiesToClose) {
            if (!customTabActivity.isFinishing() && !customTabActivity.isDestroyed()) {
                if (customTabActivity.areTabModelsInitialized()) {
                    TabModelOrchestrator activityOrchestrator =
                            customTabActivity.getTabModelOrchestratorSupplier().get();
                    TabModelSelector selector = customTabActivity.getTabModelSelector();
                    boolean hadNoRegularTabs = false;
                    // Only save state if tab state has finished loading/initializing; otherwise
                    // saveState() would overwrite an existing tab_state_active_* file on disk with
                    // 0 tabs before loadState() restores them.
                    if (selector.isTabStateInitialized() && activityOrchestrator != null) {
                        customTabActivity
                                .getCustomTabActivityTabController()
                                .closePlaceholderTabs();
                        if (selector.getModel(/* incognito= */ false).getCount() == 0) {
                            hadNoRegularTabs = true;
                            activityOrchestrator.clearCurrentWindow();
                            customTabActivity
                                    .getCustomTabTabPersistencePolicy()
                                    .deleteMetadataStateFileAsync();
                        } else {
                            activityOrchestrator.saveState();
                        }
                    }
                    if (!hadNoRegularTabs) {
                        customTabActivity
                                .getCustomTabTabPersistencePolicy()
                                .retireMetadataStateFileAsync();
                    }
                    if (activityOrchestrator != null) {
                        activityOrchestrator.destroyTabPersistentStore();
                    }
                    for (TabModel model : selector.getModels()) {
                        if (model.getCount() > 0) {
                            model.getTabRemover()
                                    .closeTabs(closeAllParams, /* allowDialog= */ false);
                        }
                    }
                }
                customTabActivity
                        .getCustomTabActivityNavigationController()
                        .finish(FinishReason.OTHER);
            }
        }

        // A hidden tab preloaded for the previous account must not be shown under the new one.
        CustomTabsConnection.getInstance()
                .cancelSpeculationIfAccountMismatch(mClientPackageName, newAccountId);
        destroy();
    }

    /**
     * Asynchronously checks the app/account state directory for any retired tab state metadata
     * files ({@code tab_state_retired_*}) and merges them into {@link
     * CustomTabTabPersistencePolicy#APP_METADATA_FILE_NAME}.
     */
    private void scheduleMergeRetiredMetadataFiles() {
        ThreadUtils.assertOnUiThread();
        mPersistedStateGeneration++;
        getOrCreateTaskRunner().execute(this::mergeRetiredMetadataFilesOnBackgroundThread);
    }

    /**
     * Synchronously merges any retired tab metadata files ({@code
     * tab_state_retired_<taskId>_<uuid>_<timestamp>}) in the app/account state directory into
     * {@link CustomTabTabPersistencePolicy#APP_METADATA_FILE_NAME} and deletes the retired files.
     */
    @WorkerThread
    private void mergeRetiredMetadataFilesOnBackgroundThread() {
        ThreadUtils.assertOnBackgroundThread();
        File stateDir =
                TabStateDirectory.getOrCreateCustomTabAppStateDirectory(
                        mClientPackageName, mAccountId);
        File[] files = stateDir.listFiles();
        if (files == null) return;

        List<File> retiredFiles = new ArrayList<>();
        for (File file : files) {
            String name = file.getName();
            if (TabMetadataFileManager.isMetadataFile(name)
                    && name.startsWith(
                            CustomTabTabPersistencePolicy.RETIRED_METADATA_FILE_PREFIX)) {
                retiredFiles.add(file);
            }
        }
        if (retiredFiles.isEmpty()) return;

        File appMetadataFile =
                new File(stateDir, CustomTabTabPersistencePolicy.APP_METADATA_FILE_NAME);
        LinkedHashMap<@TabId Integer, String> mergedRegularTabs = new LinkedHashMap<>();

        if (appMetadataFile.exists()
                && !TabMetadataFileManager.readRegularTabsFromMetadataFile(
                        appMetadataFile, mergedRegularTabs)) {
            return;
        }

        List<File> filesToDelete = new ArrayList<>();
        for (File retiredFile : retiredFiles) {
            if (TabMetadataFileManager.readRegularTabsFromMetadataFile(
                    retiredFile, mergedRegularTabs)) {
                filesToDelete.add(retiredFile);
            }
        }
        if (filesToDelete.isEmpty()) return;

        if (!writeTabsToAppMetadataFile(appMetadataFile, mergedRegularTabs)) {
            return;
        }

        for (File retiredFile : filesToDelete) {
            if (!retiredFile.delete()) {
                Log.e(TAG, "Failed to delete merged retired metadata file: %s", retiredFile);
            }
        }
    }

    /**
     * Returns the shared {@link SequencedTaskRunner} used for retiring and merging metadata files.
     */
    public SequencedTaskRunner getTaskRunner() {
        return getOrCreateTaskRunner();
    }
}
