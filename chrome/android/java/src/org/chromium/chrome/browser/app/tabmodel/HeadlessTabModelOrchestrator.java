// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
package org.chromium.chrome.browser.app.tabmodel;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.app.tabmodel.TabPersistentStoreFactory.buildAuthoritativeStore;
import static org.chromium.chrome.browser.app.tabmodel.TabPersistentStoreFactory.buildShadowStore;

import org.chromium.base.ContextUtils;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileTokenProvider;
import org.chromium.chrome.browser.profiles.proto.ProfileTokenProtos.ProfileToken;
import org.chromium.chrome.browser.session_crypto.SessionStateCryptor;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncControllerImpl;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tabmodel.AccumulatingTabCreator;
import org.chromium.chrome.browser.tabmodel.HeadlessTabModelSelectorImpl;
import org.chromium.chrome.browser.tabmodel.PersistentStoreMigrationManager;
import org.chromium.chrome.browser.tabmodel.RecordingTabCreatorManager;
import org.chromium.chrome.browser.tabmodel.TabCreatorManager;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorImpl;
import org.chromium.chrome.browser.tabmodel.TabOrchestratorType;
import org.chromium.chrome.browser.tabmodel.TabPersistencePolicy;
import org.chromium.chrome.browser.tabmodel.TabPersistentStore;
import org.chromium.chrome.browser.tabmodel.TabPersistentStore.TabPersistentStoreObserver;
import org.chromium.chrome.browser.tabmodel.TabbedModeTabPersistencePolicy;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.browser.tabwindow.WindowId;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.tab_group_sync.TabGroupSyncController;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.user_prefs.UserPrefs;

import java.util.function.Supplier;

/**
 * Performs the same purpose as the other orchestrators, but does not currently share any interface
 * or allow polymorphism as its lifecycle is substantially different.
 */
@NullMarked
public class HeadlessTabModelOrchestrator implements Destroyable {
    // Shared across all HeadlessTabModelOrchestrators.
    private static final SessionStateCryptor sSessionStateCryptor = new SessionStateCryptor();
    private final TabPersistentStore mTabPersistentStore;
    private final @Nullable TabPersistentStore mShadowTabPersistentStore;
    private final TabModelSelectorImpl mTabModelSelector;
    private final TabGroupSyncController mTabGroupSyncController;

    /**
     * @param windowId The id of the window to load tabs for.
     * @param profile The profile to scope access to.
     */
    public HeadlessTabModelOrchestrator(@WindowId int windowId, Profile profile) {
        ProfileToken profileToken = ProfileTokenProvider.fromProfile(profile);
        TabPersistencePolicy policy =
                new TabbedModeTabPersistencePolicy(
                        profileToken,
                        windowId,
                        /* mergeTabsOnStartup= */ false,
                        /* tabMergingEnabled= */ false,
                        ObservableSuppliers.createNonNull(false));
        HeadlessTabCreator tabCreator = new HeadlessTabCreator(profile, /* isIncognito= */ false);
        HeadlessTabCreator incogTabCreator =
                new HeadlessTabCreator(profile, /* isIncognito= */ true);
        TabCreatorManager tabCreatorManager = (incog) -> incog ? incogTabCreator : tabCreator;
        RecordingTabCreatorManager recordingTabCreatorManager =
                new RecordingTabCreatorManager(tabCreatorManager);

        mTabModelSelector = new HeadlessTabModelSelectorImpl(profile, tabCreatorManager);
        TabWindowManager tabWindowManager = TabWindowManagerSingleton.getInstance();

        String windowTag = String.valueOf(windowId);
        PersistentStoreMigrationManager migrationManager =
                new PersistentStoreMigrationManagerImpl(profileToken, windowTag);
        mTabPersistentStore =
                buildAuthoritativeStore(
                        TabOrchestratorType.HEADLESS,
                        migrationManager,
                        policy,
                        mTabModelSelector,
                        recordingTabCreatorManager,
                        tabWindowManager,
                        windowTag,
                        profileToken,
                        sSessionStateCryptor,
                        /* recordLegacyTabCountMetrics= */ true,
                        /* isFromRecreating= */ false);

        AccumulatingTabCreator regularShadowTabCreator = new AccumulatingTabCreator();
        AccumulatingTabCreator incognitoShadowTabCreator = new AccumulatingTabCreator();

        mShadowTabPersistentStore =
                buildShadowStore(
                        migrationManager,
                        regularShadowTabCreator,
                        incognitoShadowTabCreator,
                        mTabModelSelector,
                        recordingTabCreatorManager,
                        policy,
                        mTabPersistentStore,
                        windowTag,
                        profileToken,
                        sSessionStateCryptor,
                        TabOrchestratorType.HEADLESS,
                        /* isNonOtrOnly= */ true,
                        /* isFromRecreating= */ false);

        mTabModelSelector.selectModel(false);
        mTabPersistentStore.addObserver(
                new TabPersistentStoreObserver() {
                    @Override
                    public void onStateLoaded() {
                        mTabModelSelector.markTabStateInitialized();
                        mTabPersistentStore.removeObserver(this);
                    }
                });
        TabContentManager tabContentManager =
                new TabContentManager(
                        ContextUtils.getApplicationContext(),
                        new HeadlessBrowserControlsStateProvider(),
                        /* snapshotsEnabled= */ false,
                        mTabModelSelector::getTabById,
                        TabWindowManagerSingleton.getInstance());
        mTabModelSelector.onNativeLibraryReady(tabContentManager);
        policy.setTabContentManager(tabContentManager);

        mTabPersistentStore.onNativeLibraryReady();
        if (mShadowTabPersistentStore != null) mShadowTabPersistentStore.onNativeLibraryReady();

        // Ignore incognito files since we don't support incognito.
        // 1. We don't have a valid SessionStateCryptor to decrypt from.
        // 2. The purpose of headless is primarily for history/sync features which don't work on
        // incognito.
        mTabPersistentStore.loadState(
                /* ignoreIncognitoFiles= */ true, /* ignoreRegularFiles= */ false);
        mTabPersistentStore.restoreTabs(/* setActiveTab= */ true);
        if (mShadowTabPersistentStore != null) {
            mShadowTabPersistentStore.loadState(
                    /* ignoreIncognitoFiles= */ true, /* ignoreRegularFiles= */ false);
            mShadowTabPersistentStore.restoreTabs(/* setActiveTab= */ true);
        }

        TabGroupSyncService tabGroupSyncService = TabGroupSyncServiceFactory.getForProfile(profile);
        assumeNonNull(tabGroupSyncService);
        PrefService prefs = UserPrefs.get(profile);
        Supplier<Boolean> isActive = SupplierUtils.alwaysFalse();
        mTabGroupSyncController =
                new TabGroupSyncControllerImpl(
                        mTabModelSelector, tabGroupSyncService, prefs, isActive);
    }

    @Override
    public void destroy() {
        if (mShadowTabPersistentStore != null) {
            mShadowTabPersistentStore.destroy();
        }

        mTabPersistentStore.destroy();
        mTabGroupSyncController.destroy();
        mTabModelSelector.destroy();
    }

    /** Returns the owned selector that this orchestrator is managing. */
    public TabModelSelector getTabModelSelector() {
        return mTabModelSelector;
    }
}
