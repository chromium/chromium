// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.tabmodel;

import static org.chromium.chrome.browser.app.tabmodel.TabPersistentStoreFactory.buildAuthoritativeStore;
import static org.chromium.chrome.browser.app.tabmodel.TabPersistentStoreFactory.buildShadowStore;

import android.app.Activity;

import org.chromium.build.annotations.EnsuresNonNull;
import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.flags.CustomTabProfileType;
import org.chromium.chrome.browser.init.ActivityProfileProvider;
import org.chromium.chrome.browser.session_crypto.SessionStateCryptor;
import org.chromium.chrome.browser.tab.TabDestroyStatus;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tabmodel.AccumulatingTabCreator;
import org.chromium.chrome.browser.tabmodel.AsyncTabParamsManager;
import org.chromium.chrome.browser.tabmodel.NextTabPolicy;
import org.chromium.chrome.browser.tabmodel.NextTabPolicy.NextTabPolicySupplier;
import org.chromium.chrome.browser.tabmodel.RecordingTabCreatorManager;
import org.chromium.chrome.browser.tabmodel.SupportedProfileType;
import org.chromium.chrome.browser.tabmodel.TabCreatorManager;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorImpl;
import org.chromium.chrome.browser.tabmodel.TabModelType;
import org.chromium.chrome.browser.tabmodel.TabOrchestratorType;
import org.chromium.chrome.browser.tabmodel.TabPersistencePolicy;
import org.chromium.chrome.browser.tabmodel.TabPersistentStore;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;

/**
 * Glue-level class that manages lifetime of root .tabmodel objects: {@link TabPersistentStore} and
 * {@link TabModelSelectorImpl} for custom tabs.
 */
@NullMarked
public class CustomTabsTabModelOrchestrator extends TabModelOrchestrator {
    public CustomTabsTabModelOrchestrator() {}

    private static final String CUSTOM_WINDOW_PREFIX = "Custom_";

    private final AccumulatingTabCreator mRegularShadowTabCreator = new AccumulatingTabCreator();
    private final AccumulatingTabCreator mIncognitoShadowTabCreator = new AccumulatingTabCreator();
    private @MonotonicNonNull RecordingTabCreatorManager mRecordingTabCreatorManager;
    private @Nullable Activity mActivity;
    private @Nullable SessionStateCryptor mSessionStateCryptor;

    /**
     * Creates the TabModelSelector and the TabPersistentStore.
     *
     * @param activity The {@link Activity} hosting the custom tab.
     * @param profileProviderSupplier The {@link ActivityProfileProvider} for the activity.
     * @param tabCreatorManager The {@link TabCreatorManager} for the orchestrator.
     * @param persistencePolicy The {@link TabPersistencePolicy} for persisting tab state.
     * @param activityType The {@link ActivityType} of the custom tab activity.
     * @param customTabProfileType The {@link CustomTabProfileType} for the custom tab, if any.
     * @param asyncTabParamsManager The {@link AsyncTabParamsManager} for managing async tabs.
     * @param sessionStateCryptor The {@link SessionStateCryptor} used for encrypting tab state.
     */
    public void createTabModels(
            Activity activity,
            ActivityProfileProvider profileProviderSupplier,
            TabCreatorManager tabCreatorManager,
            TabPersistencePolicy persistencePolicy,
            @ActivityType int activityType,
            @Nullable @CustomTabProfileType Integer customTabProfileType,
            AsyncTabParamsManager asyncTabParamsManager,
            SessionStateCryptor sessionStateCryptor) {
        mActivity = activity;
        mOriginalProfileToken = profileProviderSupplier.getProfileToken();
        mSessionStateCryptor = sessionStateCryptor;

        // Instantiate TabModelSelectorImpl
        NextTabPolicySupplier nextTabPolicySupplier = () -> NextTabPolicy.LOCATIONAL;
        mTabModelSelector =
                new TabModelSelectorImpl(
                        activity,
                        /* modalDialogManager= */ null,
                        profileProviderSupplier,
                        tabCreatorManager,
                        nextTabPolicySupplier,
                        asyncTabParamsManager,
                        /* supportUndo= */ false,
                        activityType,
                        customTabProfileType,
                        TabModelType.STANDARD,
                        /* startIncognito= */ false,
                        SupportedProfileType.MIXED);

        TabWindowManager tabWindowManager = TabWindowManagerSingleton.getInstance();
        tabWindowManager.registerCustomTabsTabModelSelector(
                activity.getTaskId(), mTabModelSelector);

        mRecordingTabCreatorManager = new RecordingTabCreatorManager(tabCreatorManager);

        // Instantiate TabPersistentStore
        mTabPersistencePolicy = persistencePolicy;
        mTabPersistentStore =
                buildAuthoritativeStore(
                        TabOrchestratorType.CUSTOM,
                        /* migrationManager= */ null,
                        mTabPersistencePolicy,
                        mTabModelSelector,
                        mRecordingTabCreatorManager,
                        tabWindowManager,
                        getCustomTabsWindowTag(activity.getTaskId()),
                        mOriginalProfileToken,
                        sessionStateCryptor,
                        /* recordLegacyTabCountMetrics= */ true,
                        /* isFromRecreating= */ false);

        wireSelectorAndStore();
        markTabModelsInitialized();
    }

    @Override
    public @TabDestroyStatus int destroy() {
        assert mTabModelSelector != null;
        TabWindowManagerSingleton.getInstance()
                .unregisterCustomTabsTabModelSelector(mTabModelSelector);
        return super.destroy();
    }

    @Override
    public void onNativeLibraryReady(TabContentManager tabContentManager) {
        assertInitialized();
        super.onNativeLibraryReady(tabContentManager);

        if (!mTabPersistentStoreDestroyedEarly) {
            mShadowTabPersistentStore =
                    buildShadowStore(
                            /* migrationManager= */ null,
                            mRegularShadowTabCreator,
                            mIncognitoShadowTabCreator,
                            mTabModelSelector,
                            mRecordingTabCreatorManager,
                            mTabPersistencePolicy,
                            mTabPersistentStore,
                            getCustomTabsWindowTag(mActivity.getTaskId()),
                            mOriginalProfileToken,
                            mSessionStateCryptor,
                            TabOrchestratorType.CUSTOM,
                            /* isNonOtrOnly= */ false,
                            /* isFromRecreating= */ false);
            if (mShadowTabPersistentStore != null) {
                mShadowTabPersistentStore.onNativeLibraryReady();
            }
            markStoresInitialized();
        }
    }

    @EnsuresNonNull({
        "mActivity",
        "mTabModelSelector",
        "mTabPersistencePolicy",
        "mSessionStateCryptor",
        "mTabPersistentStore",
        "mRecordingTabCreatorManager",
        "mOriginalProfileToken"
    })
    private void assertInitialized() {
        assert mActivity != null;
        assert mTabModelSelector != null;
        assert mTabPersistencePolicy != null;
        assert mSessionStateCryptor != null;
        assert mTabPersistentStore != null;
        assert mRecordingTabCreatorManager != null;
        assert mOriginalProfileToken != null;
    }

    /**
     * Get the window tag for a custom tab.
     *
     * @param taskId The task ID for the activity the orchestrator is associated with.
     */
    public static String getCustomTabsWindowTag(int taskId) {
        return CUSTOM_WINDOW_PREFIX + taskId;
    }
}
