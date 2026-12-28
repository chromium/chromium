// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.tabmodel;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.reset;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.Callback;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.price_tracking.PriceTrackingFeatures;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.ProfileTokenProvider;
import org.chromium.chrome.browser.session_crypto.SessionStateCryptor;
import org.chromium.chrome.browser.tab.MockTab;
import org.chromium.chrome.browser.tab.ScopedStorageBatch;
import org.chromium.chrome.browser.tab.StorageLoadWarningCode;
import org.chromium.chrome.browser.tab.StorageLoadedData;
import org.chromium.chrome.browser.tab.StorageLoadedData.LoadedTabState;
import org.chromium.chrome.browser.tab.StorageLoadedData.StorageLoadWarning;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabState;
import org.chromium.chrome.browser.tab.TabStateAttributes;
import org.chromium.chrome.browser.tab.TabStateAttributes.DirtinessState;
import org.chromium.chrome.browser.tab.TabStateAttributesRegistry;
import org.chromium.chrome.browser.tab.TabStateStorageService;
import org.chromium.chrome.browser.tab.TabStateStorageServiceFactory;
import org.chromium.chrome.browser.tab.WebContentsState;
import org.chromium.chrome.browser.tabmodel.PersistentStoreMigrationManager;
import org.chromium.chrome.browser.tabmodel.PersistentStoreMigrationManager.StoreType;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabCreatorManager;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelObserver;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabOrchestratorType;
import org.chromium.chrome.browser.tabmodel.TabPersistencePolicy;
import org.chromium.chrome.browser.tabmodel.TabPersistenceUtils;
import org.chromium.chrome.browser.tabmodel.TabPersistentStore.TabPersistentStoreObserver;
import org.chromium.url.GURL;

import java.util.List;

/** Unit tests for {@link TabStateStore}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabStateStoreUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    private static final String WINDOW_TAG = "window_1";
    private static final int CLEANUP_WINDOW_ID = 123;
    private static final String CLEANUP_WINDOW_TAG = String.valueOf(CLEANUP_WINDOW_ID);

    @Mock private TabModelSelector mTabModelSelector;
    @Mock private TabModel mRegularTabModel;
    @Mock private TabModel mIncognitoTabModel;
    @Mock private Profile mProfile;
    @Mock private TabCreatorManager mTabCreatorManager;
    @Mock private TabCreator mTabCreator;
    @Mock private TabPersistencePolicy mTabPersistencePolicy;
    @Mock private PersistentStoreMigrationManager mMigrationManager;
    @Mock private SessionStateCryptor mSessionStateCryptor;
    @Mock private TabStateStorageService mTabStateStorageService;
    @Mock private ScopedStorageBatch mScopedStorageBatch;
    @Mock private TabPersistentStoreObserver mObserver;
    @Mock private ModelTrackingOrchestrator mModelTrackingOrchestrator;
    @Mock private ActiveTabCache mActiveTabCache;
    @Mock private TabCountTracker mTabCountTracker;
    @Mock private StorageLoadedData mRegularData;
    @Mock private StorageLoadedData mIncognitoData;
    @Captor private ArgumentCaptor<Callback<StorageLoadedData>> mCallbackCaptor;

    private final ModelTrackingOrchestrator.Factory mModelTrackingOrchestratorFactory =
            (a, b, c, d, e, f, g) -> mModelTrackingOrchestrator;
    private final ActiveTabCache.Factory mActiveTabCacheFactory =
            (token, a, b, c) -> mActiveTabCache;
    private final SettableNullableObservableSupplier<Tab> mRegularTabSupplier =
            ObservableSuppliers.createNullable();
    private final SettableNullableObservableSupplier<Tab> mIncognitoTabSupplier =
            ObservableSuppliers.createNullable();
    private TabStateStore mTabStateStore;

    private Tab createMockTabWithParentCollection(int id, Profile profile) {
        return new MockTab(id, profile) {
            @Override
            public boolean hasParentCollection() {
                return true;
            }

            @Override
            public boolean isInitialized() {
                return true;
            }
        };
    }

    private void createNonAuthoritativeStore() {
        mTabStateStore =
                new TabStateStore(
                        TabOrchestratorType.TABBED,
                        mTabModelSelector,
                        WINDOW_TAG,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabCreatorManager,
                        mTabPersistencePolicy,
                        mMigrationManager,
                        mSessionStateCryptor,
                        mTabCountTracker,
                        mModelTrackingOrchestratorFactory,
                        mActiveTabCacheFactory,
                        /* isAuthoritative= */ false,
                        /* isFromRecreating= */ false);
        mTabStateStore.addObserver(mObserver);
        when(mMigrationManager.shouldRazeStoreForWindow(false)).thenReturn(false);
    }

    private void stubProfileBaseName() {
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mProfile.getBaseName()).thenReturn(ProfileManager.DEFAULT_PROFILE_BASE_NAME);
    }

    private void stubCurrentTabModelSupplier() {
        when(mTabModelSelector.getCurrentTabModelSupplier())
                .thenReturn(ObservableSuppliers.createMonotonic(mRegularTabModel));
    }

    private void stubEmptyLoadedData(StorageLoadedData data) {
        when(data.getWarnings()).thenReturn(new StorageLoadWarning[0]);
        when(data.getLoadedTabStates()).thenReturn(new LoadedTabState[0]);
    }

    private void loadAndRestoreNonAuthoritativeStore() {
        createNonAuthoritativeStore();
        mTabStateStore.onNativeLibraryReady();
        stubCurrentTabModelSupplier();
        stubEmptyLoadedData(mRegularData);
        stubEmptyLoadedData(mIncognitoData);
        clearInvocations(
                mMigrationManager,
                mModelTrackingOrchestrator,
                mTabStateStorageService,
                mScopedStorageBatch,
                mTabCountTracker,
                mActiveTabCache);

        mTabStateStore.loadState(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        verify(mTabStateStorageService, times(2))
                .loadAllData(eq(WINDOW_TAG), anyBoolean(), mCallbackCaptor.capture());

        List<Callback<StorageLoadedData>> callbacks = mCallbackCaptor.getAllValues();
        stubEmptyLoadedData(mRegularData);
        stubEmptyLoadedData(mIncognitoData);
        callbacks.get(0).onResult(mRegularData);
        callbacks.get(1).onResult(mIncognitoData);

        verify(mObserver).onInitialized(0);
        stubCurrentTabModelSupplier();

        mTabStateStore.restoreTabs(true);
        ShadowLooper.runUiThreadTasks();
    }

    @Before
    public void setUp() throws Exception {
        PriceTrackingFeatures.setPriceAnnotationsEnabledForTesting(false);

        when(mTabModelSelector.getModel(false)).thenReturn(mRegularTabModel);
        when(mTabModelSelector.getModel(true)).thenReturn(mIncognitoTabModel);
        when(mRegularTabModel.getProfile()).thenReturn(mProfile);

        TabStateStorageServiceFactory.setForTesting(mTabStateStorageService);

        mTabStateStore =
                new TabStateStore(
                        TabOrchestratorType.TABBED,
                        mTabModelSelector,
                        WINDOW_TAG,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabCreatorManager,
                        mTabPersistencePolicy,
                        mMigrationManager,
                        mSessionStateCryptor,
                        mTabCountTracker,
                        mModelTrackingOrchestratorFactory,
                        mActiveTabCacheFactory,
                        /* isAuthoritative= */ true,
                        /* isFromRecreating= */ false);
        mTabStateStore.addObserver(mObserver);
    }

    @Test
    public void testClearState() {
        stubProfileBaseName();
        mTabStateStore.onNativeLibraryReady();
        mTabStateStore.clearState();
        verify(mTabStateStorageService).clearState();
    }

    @Test
    public void testRestoreTabsWithoutLoadState_Authoritative() {
        // Mirrors startup with --no-restore-state, where loadState() is skipped.
        stubProfileBaseName();
        mTabStateStore.onNativeLibraryReady();
        mTabStateStore.clearState();
        verify(mObserver).onStateLoaded();
        clearInvocations(mObserver, mMigrationManager);

        when(mModelTrackingOrchestrator.isSynchronizerPresent(false)).thenReturn(true);
        when(mModelTrackingOrchestrator.isSynchronizerPresent(true)).thenReturn(true);
        when(mRegularTabModel.getCount()).thenReturn(1);
        when(mIncognitoTabModel.getCount()).thenReturn(0);
        stubCurrentTabModelSupplier();

        mTabStateStore.restoreTabs(/* setActiveTab= */ true);

        verify(mTabStateStorageService, never()).loadAllData(any(), anyBoolean(), any());
        InOrder inOrder = inOrder(mTabCountTracker, mObserver);
        inOrder.verify(mTabCountTracker).updateTabCount(false, 1);
        inOrder.verify(mTabCountTracker).updateTabCount(true, 0);
        inOrder.verify(mObserver).onStateLoaded();

        // clearState() already cleared the persisted state; nothing is razed again.
        verify(mTabStateStorageService, never()).clearWindow(any());
        verify(mMigrationManager, never()).onWindowCleared();
        verify(mMigrationManager, never()).onShadowStoreRazed();
        verify(mModelTrackingOrchestrator).setLoadIncognitoTabsOnStart(false);
        verify(mMigrationManager).onAuthoritativeStoreInitialized(StoreType.TAB_STATE_STORE);
        verify(mModelTrackingOrchestrator, never()).onRestoreCancelled();
        verify(mModelTrackingOrchestrator, never()).destroy();
        verify(mModelTrackingOrchestrator).onRestoreFinished();

        // A second call is a no-op.
        clearInvocations(
                mObserver, mModelTrackingOrchestrator, mMigrationManager, mTabCountTracker);
        mTabStateStore.restoreTabs(/* setActiveTab= */ true);
        verify(mObserver, never()).onStateLoaded();
        verify(mModelTrackingOrchestrator, never()).setLoadIncognitoTabsOnStart(anyBoolean());
        verify(mMigrationManager, never()).onAuthoritativeStoreInitialized(anyInt());
        verify(mModelTrackingOrchestrator, never()).onRestoreFinished();
        verify(mTabCountTracker, never()).updateTabCount(anyBoolean(), anyInt());
    }

    @Test
    public void testClearStateThenRestoreTabs_WithoutLoadState_NonAuthoritative() {
        // Mirrors startup with --no-restore-state for the shadow store, where the authoritative
        // store finishes loading after the shadow store's restoreTabs().
        stubProfileBaseName();
        createNonAuthoritativeStore();
        mTabStateStore.onNativeLibraryReady();
        mTabStateStore.clearState();
        verify(mObserver).onStateLoaded();
        clearInvocations(mObserver);
        stubCurrentTabModelSupplier();

        mTabStateStore.restoreTabs(/* setActiveTab= */ true);

        verify(mTabStateStorageService, never()).loadAllData(any(), anyBoolean(), any());
        verify(mObserver).onStateLoaded();
        verify(mModelTrackingOrchestrator).setLoadIncognitoTabsOnStart(false);
        // Not razed or caught up until the authoritative store has loaded.
        verify(mTabStateStorageService, never()).clearWindow(any());
        verify(mMigrationManager, never()).onShadowStoreRazed();
        verify(mModelTrackingOrchestrator, never()).onRestoreFinished();

        mTabStateStore.onAuthoritativeStateLoaded();

        verify(mModelTrackingOrchestrator).onAuthoritativeStateLoaded();
        verify(mModelTrackingOrchestrator).onRestoreFinished();
        verify(mTabStateStorageService, never()).clearWindow(any());
        verify(mMigrationManager, never()).onShadowStoreRazed();
    }

    @Test
    public void testClearStateThenRestoreTabs_WithoutLoadState_NonAuthoritative_AuthLoadedFirst() {
        // In production the authoritative store's clearState() notifies the shadow store before
        // the shadow store's restoreTabs() is called.
        stubProfileBaseName();
        createNonAuthoritativeStore();
        mTabStateStore.onNativeLibraryReady();
        mTabStateStore.clearState();
        verify(mObserver).onStateLoaded();
        clearInvocations(mObserver);
        mTabStateStore.onAuthoritativeStateLoaded();
        verify(mModelTrackingOrchestrator, never()).onRestoreFinished();
        stubCurrentTabModelSupplier();

        mTabStateStore.restoreTabs(/* setActiveTab= */ true);

        verify(mObserver).onStateLoaded();
        verify(mModelTrackingOrchestrator).setLoadIncognitoTabsOnStart(false);
        verify(mModelTrackingOrchestrator).onRestoreFinished();
        verify(mTabStateStorageService, never()).clearWindow(any());
        verify(mMigrationManager, never()).onShadowStoreRazed();

        // A second call is a no-op.
        clearInvocations(
                mObserver, mTabStateStorageService, mModelTrackingOrchestrator, mMigrationManager);
        mTabStateStore.restoreTabs(/* setActiveTab= */ true);
        verify(mObserver, never()).onStateLoaded();
        verify(mTabStateStorageService, never()).clearWindow(any());
        verify(mModelTrackingOrchestrator, never()).onRestoreFinished();
        verify(mMigrationManager, never()).onShadowStoreRazed();
    }

    @Test
    public void testLoadStateAndRestoreTabs_AuthoritativeDoesNotDuplicateRegistrationOrFullSave() {
        mTabStateStore.onNativeLibraryReady();

        Tab tab = createMockTabWithParentCollection(1, mProfile);
        TabStateAttributesRegistry.createAttributesForTab(
                tab, TabStateStore.class, TabCreationState.LIVE_IN_FOREGROUND);

        mTabStateStore.loadState(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);
        verify(mMigrationManager).onAuthoritativeStoreInitialized(StoreType.TAB_STATE_STORE);

        mTabStateStore.restoreTabs(/* setActiveTab= */ true);
        verify(mMigrationManager, times(1))
                .onAuthoritativeStoreInitialized(StoreType.TAB_STATE_STORE);

        mTabStateStore.onTabRegistered(tab);
        verify(mModelTrackingOrchestrator, times(1)).saveTab(tab);
    }

    @Test
    public void testLoadStateAndRestoreTabs_ShadowCatchUpUpdatesCounts() {
        createNonAuthoritativeStore();
        mTabStateStore.onNativeLibraryReady();

        when(mModelTrackingOrchestrator.isSynchronizerPresent(false)).thenReturn(true);
        when(mModelTrackingOrchestrator.isSynchronizerPresent(true)).thenReturn(true);
        when(mRegularTabModel.getCount()).thenReturn(2);
        when(mIncognitoTabModel.getCount()).thenReturn(1);
        when(mRegularTabModel.getCurrentTabSupplier()).thenReturn(mRegularTabSupplier);
        when(mIncognitoTabModel.getCurrentTabSupplier()).thenReturn(mIncognitoTabSupplier);
        stubCurrentTabModelSupplier();
        stubEmptyLoadedData(mRegularData);
        stubEmptyLoadedData(mIncognitoData);

        mTabStateStore.loadState(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        ArgumentCaptor<TabModelObserver> captor = ArgumentCaptor.forClass(TabModelObserver.class);
        verify(mRegularTabModel).addObserver(captor.capture());

        verify(mTabStateStorageService, times(2))
                .loadAllData(eq(WINDOW_TAG), anyBoolean(), mCallbackCaptor.capture());
        List<Callback<StorageLoadedData>> callbacks = mCallbackCaptor.getAllValues();
        callbacks.get(0).onResult(mRegularData);
        callbacks.get(1).onResult(mIncognitoData);

        InOrder inOrder = inOrder(mTabCountTracker, mObserver);
        mTabStateStore.onAuthoritativeStateLoaded();
        mTabStateStore.restoreTabs(/* setActiveTab= */ false);
        ShadowLooper.runUiThreadTasks();

        inOrder.verify(mTabCountTracker).updateTabCount(false, 2);
        inOrder.verify(mTabCountTracker).updateTabCount(true, 1);
        inOrder.verify(mObserver).onStateLoaded();
    }

    @Test
    public void testClearStateThenLoadStateAndRestoreTabs_Authoritative() {
        stubProfileBaseName();
        mTabStateStore.onNativeLibraryReady();
        mTabStateStore.clearState();
        verify(mTabStateStorageService).clearState();
        verify(mObserver).onStateLoaded();

        clearInvocations(mObserver);
        stubCurrentTabModelSupplier();
        stubEmptyLoadedData(mRegularData);
        stubEmptyLoadedData(mIncognitoData);
        mTabStateStore.loadState(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);
        verify(mTabStateStorageService, times(2))
                .loadAllData(eq(WINDOW_TAG), anyBoolean(), mCallbackCaptor.capture());

        List<Callback<StorageLoadedData>> callbacks = mCallbackCaptor.getAllValues();
        callbacks.get(0).onResult(mRegularData);
        callbacks.get(1).onResult(mIncognitoData);

        mTabStateStore.restoreTabs(/* setActiveTab= */ true);
        ShadowLooper.runUiThreadTasks();

        verify(mObserver).onStateLoaded();
        verify(mModelTrackingOrchestrator).onRestoreFinished();
    }

    @Test
    public void testPostRestoreTabRegistration_UpdatesCountAndSavesTab() {
        mTabStateStore.onNativeLibraryReady();

        Tab regularTab = createMockTabWithParentCollection(1, mProfile);
        TabStateAttributesRegistry.createAttributesForTab(
                regularTab, TabStateStore.class, TabCreationState.LIVE_IN_FOREGROUND);

        when(mIncognitoTabModel.getCount()).thenReturn(1);
        when(mRegularTabModel.getCount()).thenReturn(1);
        when(mModelTrackingOrchestrator.isSynchronizerPresent(false)).thenReturn(true);
        when(mModelTrackingOrchestrator.isSynchronizerPresent(true)).thenReturn(true);

        mTabStateStore.loadState(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);
        mTabStateStore.restoreTabs(/* setActiveTab= */ true);

        mTabStateStore.onTabRegistered(regularTab);
        verify(mModelTrackingOrchestrator).saveTab(regularTab);
        verify(mTabCountTracker).updateTabCount(false, 1);

        Profile incognitoProfile = mock(Profile.class);
        when(incognitoProfile.isOffTheRecord()).thenReturn(true);
        Tab incognitoTab = createMockTabWithParentCollection(2, incognitoProfile);
        TabStateAttributesRegistry.createAttributesForTab(
                incognitoTab, TabStateStore.class, TabCreationState.LIVE_IN_FOREGROUND);
        mTabStateStore.onTabRegistered(incognitoTab);
        verify(mModelTrackingOrchestrator).saveTab(incognitoTab);
        verify(mTabCountTracker).updateTabCount(true, 1);
    }

    @Test
    public void testCleanupStateFile() {
        stubProfileBaseName();
        mTabStateStore.onNativeLibraryReady();
        mTabStateStore.cleanupStateFile(CLEANUP_WINDOW_ID);
        verify(mTabStateStorageService).clearWindow(CLEANUP_WINDOW_TAG);
    }

    @Test
    public void testOnNativeLibraryReady_Authoritative_Raze() {
        mTabStateStore =
                new TabStateStore(
                        TabOrchestratorType.TABBED,
                        mTabModelSelector,
                        WINDOW_TAG,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabCreatorManager,
                        mTabPersistencePolicy,
                        mMigrationManager,
                        mSessionStateCryptor,
                        mTabCountTracker,
                        mModelTrackingOrchestratorFactory,
                        mActiveTabCacheFactory,
                        /* isAuthoritative= */ true,
                        /* isFromRecreating= */ false);
        when(mMigrationManager.shouldRazeStoreForWindow(true)).thenReturn(true);

        mTabStateStore.onNativeLibraryReady();

        verify(mTabStateStorageService).clearWindow(WINDOW_TAG);
        verify(mTabCountTracker).clearCurrentWindow();
        verify(mActiveTabCache).clearCurrentWindow();
        verify(mMigrationManager).onWindowCleared();
        verify(mMigrationManager).onAuthoritativeStoreInitialized(StoreType.TAB_STATE_STORE);
    }

    @Test
    public void testOnNativeLibraryReady_Authoritative_NoRaze() {
        mTabStateStore =
                new TabStateStore(
                        TabOrchestratorType.TABBED,
                        mTabModelSelector,
                        WINDOW_TAG,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabCreatorManager,
                        mTabPersistencePolicy,
                        mMigrationManager,
                        mSessionStateCryptor,
                        mTabCountTracker,
                        mModelTrackingOrchestratorFactory,
                        mActiveTabCacheFactory,
                        /* isAuthoritative= */ true,
                        /* isFromRecreating= */ false);
        when(mMigrationManager.shouldRazeStoreForWindow(true)).thenReturn(false);

        mTabStateStore.onNativeLibraryReady();

        verify(mTabStateStorageService, never()).clearWindow(WINDOW_TAG);
        verify(mTabCountTracker, never()).clearCurrentWindow();
        verify(mActiveTabCache, never()).clearCurrentWindow();
        verify(mMigrationManager, never()).onWindowCleared();
        verify(mMigrationManager).onAuthoritativeStoreInitialized(StoreType.TAB_STATE_STORE);
    }

    @Test
    public void testOnNativeLibraryReady_NonAuthoritative_Raze() {
        mTabStateStore =
                new TabStateStore(
                        TabOrchestratorType.TABBED,
                        mTabModelSelector,
                        WINDOW_TAG,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabCreatorManager,
                        mTabPersistencePolicy,
                        mMigrationManager,
                        mSessionStateCryptor,
                        mTabCountTracker,
                        mModelTrackingOrchestratorFactory,
                        mActiveTabCacheFactory,
                        /* isAuthoritative= */ false,
                        /* isFromRecreating= */ false);
        when(mMigrationManager.shouldRazeStoreForWindow(false)).thenReturn(true);

        mTabStateStore.onNativeLibraryReady();

        verify(mTabStateStorageService).clearWindow(WINDOW_TAG);
        verify(mTabCountTracker).clearCurrentWindow();
        verify(mActiveTabCache).clearCurrentWindow();
        verify(mMigrationManager).onShadowStoreRazed();
        verify(mMigrationManager, never()).onAuthoritativeStoreInitialized(anyInt());
    }

    @Test
    public void testOnNativeLibraryReady_NonAuthoritative_NoRaze() {
        mTabStateStore =
                new TabStateStore(
                        TabOrchestratorType.TABBED,
                        mTabModelSelector,
                        WINDOW_TAG,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabCreatorManager,
                        mTabPersistencePolicy,
                        mMigrationManager,
                        mSessionStateCryptor,
                        mTabCountTracker,
                        mModelTrackingOrchestratorFactory,
                        mActiveTabCacheFactory,
                        /* isAuthoritative= */ false,
                        /* isFromRecreating= */ false);
        when(mMigrationManager.shouldRazeStoreForWindow(false)).thenReturn(false);

        mTabStateStore.onNativeLibraryReady();

        verify(mTabStateStorageService, never()).clearWindow(WINDOW_TAG);
        verify(mTabCountTracker, never()).clearCurrentWindow();
        verify(mActiveTabCache, never()).clearCurrentWindow();
        verify(mMigrationManager, never()).onShadowStoreRazed();
        verify(mMigrationManager, never()).onAuthoritativeStoreInitialized(anyInt());
    }

    @Test
    public void testOnNativeLibraryReady_withKey() {
        byte[] key = new byte[] {1, 2, 3};
        when(mSessionStateCryptor.getKeyForTabStateStorage()).thenReturn(key);

        mTabStateStore.onNativeLibraryReady();

        verify(mTabStateStorageService).setKey(WINDOW_TAG, key);
        verify(mRegularTabModel).addObserver(any());
        verify(mIncognitoTabModel).addObserver(any());
    }

    @Test
    public void testOnNativeLibraryReady_generatesKey() {
        mTabStateStore.onNativeLibraryReady();
        byte[] newKey = new byte[] {4, 5, 6};
        when(mSessionStateCryptor.getKeyForTabStateStorage()).thenReturn(null);
        when(mTabStateStorageService.generateKey(WINDOW_TAG)).thenReturn(newKey);

        mTabStateStore =
                new TabStateStore(
                        TabOrchestratorType.TABBED,
                        mTabModelSelector,
                        WINDOW_TAG,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabCreatorManager,
                        mTabPersistencePolicy,
                        mMigrationManager,
                        mSessionStateCryptor,
                        mTabCountTracker,
                        mModelTrackingOrchestratorFactory,
                        mActiveTabCacheFactory,
                        /* isAuthoritative= */ true,
                        /* isFromRecreating= */ false);
        mTabStateStore.onNativeLibraryReady();

        verify(mSessionStateCryptor).setKeyForTabStateStorage(newKey);
        verify(mTabStateStorageService, never()).setKey(any(), any());
    }

    @Test
    public void testSaveState_SavesDirtyTab() {
        mTabStateStore.onNativeLibraryReady();
        Tab tab = createMockTabWithParentCollection(1, mProfile);

        TabStateAttributesRegistry.createAttributesForTab(
                tab, TabStateStore.class, TabCreationState.LIVE_IN_FOREGROUND);

        // Force dirtiness update.
        tab.setIsPinned(true);
        tab.setIsPinned(false);

        mRegularTabSupplier.set(tab);
        mIncognitoTabSupplier.set(null);
        when(mRegularTabModel.getCurrentTabSupplier()).thenReturn(mRegularTabSupplier);

        mTabStateStore.saveState();

        verify(mModelTrackingOrchestrator).saveTab(tab);
    }

    @Test
    public void testOnTabStateDirtinessChanged_UntidyDoesNotSave_DirtySaves() {
        mTabStateStore.onNativeLibraryReady();
        Tab tab = createMockTabWithParentCollection(1, mProfile);

        TabStateAttributesRegistry.createAttributesForTab(
                tab, TabStateStore.class, TabCreationState.LIVE_IN_FOREGROUND);
        mTabStateStore.onTabRegistered(tab);
        reset(mModelTrackingOrchestrator);

        TabStateAttributes attributes =
                TabStateAttributesRegistry.getAttributesFor(tab, TabStateStore.class);

        // Transition to UNTIDY.
        attributes.updateIsDirty(TabStateAttributes.DirtinessState.UNTIDY);
        verify(mModelTrackingOrchestrator, never()).saveTab(tab);

        // Transition to DIRTY.
        attributes.updateIsDirty(TabStateAttributes.DirtinessState.DIRTY);
        verify(mModelTrackingOrchestrator).saveTab(tab);
    }

    @Test
    public void testOnTabStateDirtinessChanged_UntidySavesWhenUrlNonEmptyAndCannotGoBack() {
        mTabStateStore.onNativeLibraryReady();
        MockTab tab = (MockTab) createMockTabWithParentCollection(1, mProfile);

        TabStateAttributesRegistry.createAttributesForTab(
                tab, TabStateStore.class, TabCreationState.FROZEN_ON_RESTORE);
        mTabStateStore.onTabRegistered(tab);
        clearInvocations(mModelTrackingOrchestrator);

        TabStateAttributes attributes =
                TabStateAttributesRegistry.getAttributesFor(tab, TabStateStore.class);

        // 1. UNTIDY while URL is empty does not save even when loading.
        tab.onLoadStarted(/* toDifferentDocument= */ true);
        attributes.updateIsDirty(DirtinessState.UNTIDY);
        verify(mModelTrackingOrchestrator, never()).saveTab(tab);

        // 2. UNTIDY while loading and URL is non-empty but canGoBack() is true does not save.
        attributes.clearTabStateDirtiness();
        tab.setGurlOverrideForTesting(new GURL("https://www.example.com"));
        tab.setCanGoBack(true);
        attributes.updateIsDirty(DirtinessState.UNTIDY);
        verify(mModelTrackingOrchestrator, never()).saveTab(tab);

        // 3. UNTIDY while not loading does not save even when URL is non-empty and !canGoBack().
        attributes.clearTabStateDirtiness();
        tab.onLoadStopped();
        tab.setCanGoBack(false);
        attributes.updateIsDirty(DirtinessState.UNTIDY);
        verify(mModelTrackingOrchestrator, never()).saveTab(tab);

        // 4. UNTIDY when loading, URL is non-empty, and !canGoBack() saves.
        attributes.clearTabStateDirtiness();
        tab.onLoadStarted(/* toDifferentDocument= */ true);
        attributes.updateIsDirty(DirtinessState.UNTIDY);
        verify(mModelTrackingOrchestrator).saveTab(tab);
        clearInvocations(mModelTrackingOrchestrator);

        // 5. Transition to DIRTY still saves even when canGoBack() is true.
        tab.setCanGoBack(true);
        attributes.updateIsDirty(DirtinessState.DIRTY);
        verify(mModelTrackingOrchestrator).saveTab(tab);
    }

    private void stubOrchestratorSaveTabDirtinessUpdate() {
        doAnswer(
                        invocation -> {
                            Tab savedTab = invocation.getArgument(0);
                            TabStateAttributes attrs =
                                    TabStateAttributesRegistry.getAttributesFor(
                                            savedTab, TabStateStore.class);
                            if (attrs != null
                                    && !TabPersistenceUtils.shouldSaveUntidyTab(
                                            savedTab, attrs.getDirtinessState())) {
                                attrs.clearTabStateDirtiness();
                            }
                            return null;
                        })
                .when(mModelTrackingOrchestrator)
                .saveTab(any());
    }

    @Test
    public void testOnTabRegistered_WithEmptyUrl_ClearsUntidyThenSavesFirstNonEmptyUrlOnce() {
        mTabStateStore.onNativeLibraryReady();
        stubOrchestratorSaveTabDirtinessUpdate();

        MockTab tab = (MockTab) createMockTabWithParentCollection(1, mProfile);
        tab.onLoadStarted(/* toDifferentDocument= */ true);
        TabStateAttributesRegistry.createAttributesForTab(
                tab, TabStateStore.class, TabCreationState.LIVE_IN_FOREGROUND);
        TabStateAttributes attributes =
                TabStateAttributesRegistry.getAttributesFor(tab, TabStateStore.class);

        // Registration with empty URL saves and resets UNTIDY -> CLEAN.
        mTabStateStore.onTabRegistered(tab);
        verify(mModelTrackingOrchestrator).saveTab(tab);
        Assert.assertEquals(DirtinessState.CLEAN, attributes.getDirtinessState());
        clearInvocations(mModelTrackingOrchestrator);

        // First non-empty URL navigation fires CLEAN -> UNTIDY once and preserves UNTIDY.
        tab.setGurlOverrideForTesting(new GURL("https://www.example.com"));
        tab.setCanGoBack(false);
        attributes.updateIsDirty(DirtinessState.UNTIDY);
        verify(mModelTrackingOrchestrator).saveTab(tab);
        Assert.assertEquals(DirtinessState.UNTIDY, attributes.getDirtinessState());
        clearInvocations(mModelTrackingOrchestrator);

        // Further UNTIDY updates are deduplicated by TabStateAttributes.
        attributes.updateIsDirty(DirtinessState.UNTIDY);
        verify(mModelTrackingOrchestrator, never()).saveTab(tab);
    }

    @Test
    public void
            testOnTabRegistered_WithNonEmptyUrl_PreservesUntidyAndDeduplicatesSubsequentUntidy() {
        mTabStateStore.onNativeLibraryReady();
        stubOrchestratorSaveTabDirtinessUpdate();

        MockTab tab = (MockTab) createMockTabWithParentCollection(1, mProfile);
        tab.onLoadStarted(/* toDifferentDocument= */ true);
        tab.setGurlOverrideForTesting(new GURL("https://www.example.com"));
        tab.setCanGoBack(false);

        TabStateAttributesRegistry.createAttributesForTab(
                tab, TabStateStore.class, TabCreationState.LIVE_IN_FOREGROUND);
        TabStateAttributes attributes =
                TabStateAttributesRegistry.getAttributesFor(tab, TabStateStore.class);

        mTabStateStore.onTabRegistered(tab);
        verify(mModelTrackingOrchestrator).saveTab(tab);
        Assert.assertEquals(DirtinessState.UNTIDY, attributes.getDirtinessState());
        clearInvocations(mModelTrackingOrchestrator);

        // Because saveTab preserved UNTIDY, TabStateAttributes naturally deduplicates UNTIDY.
        attributes.updateIsDirty(DirtinessState.UNTIDY);
        verify(mModelTrackingOrchestrator, never()).saveTab(tab);
    }

    @Test
    public void testSaveState_DoesNotSaveCleanTab() {
        mTabStateStore.onNativeLibraryReady();
        Tab tab = MockTab.createAndInitialize(1, mProfile);
        TabStateAttributesRegistry.createAttributesForTab(
                tab, TabStateStore.class, TabCreationState.LIVE_IN_FOREGROUND);
        mRegularTabSupplier.set(tab);
        mIncognitoTabSupplier.set(null);
        when(mRegularTabModel.getCurrentTabSupplier()).thenReturn(mRegularTabSupplier);

        mTabStateStore.saveState();
        mTabStateStore.saveState();

        verify(mModelTrackingOrchestrator, never()).saveTab(tab);
    }

    @Test
    public void testLoadAndRestore_Success() {
        mTabStateStore.onNativeLibraryReady();
        Assert.assertFalse(mTabStateStore.hasLoadWarnings());
        stubCurrentTabModelSupplier();
        stubEmptyLoadedData(mRegularData);
        stubEmptyLoadedData(mIncognitoData);

        mTabStateStore.loadState(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        verify(mTabStateStorageService, times(2))
                .loadAllData(eq(WINDOW_TAG), anyBoolean(), mCallbackCaptor.capture());

        List<Callback<StorageLoadedData>> callbacks = mCallbackCaptor.getAllValues();

        callbacks.get(0).onResult(mRegularData);
        callbacks.get(1).onResult(mIncognitoData);

        Assert.assertFalse(mTabStateStore.hasLoadWarnings());

        verify(mObserver).onInitialized(0);

        mTabStateStore.restoreTabs(true);
        ShadowLooper.runUiThreadTasks();

        verify(mObserver).onStateLoaded();
        verify(mModelTrackingOrchestrator).onRestoredForModel(false);
        verify(mModelTrackingOrchestrator).onRestoredForModel(true);
        verify(mModelTrackingOrchestrator).onRestoreFinished();
    }

    @Test
    public void testLoadAndRestore_Cancel() {
        mTabStateStore.onNativeLibraryReady();
        when(mTabCreatorManager.getTabCreator(anyBoolean())).thenReturn(mTabCreator);
        when(mRegularData.getWarnings()).thenReturn(new StorageLoadWarning[0]);
        when(mIncognitoData.getWarnings()).thenReturn(new StorageLoadWarning[0]);

        mTabStateStore.destroy();
        mTabStateStore.loadState(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        verify(mTabStateStorageService, times(2))
                .loadAllData(eq(WINDOW_TAG), anyBoolean(), mCallbackCaptor.capture());

        List<Callback<StorageLoadedData>> callbacks = mCallbackCaptor.getAllValues();

        callbacks.get(0).onResult(mRegularData);
        callbacks.get(1).onResult(mIncognitoData);

        verify(mRegularData).destroy();
        verify(mIncognitoData).destroy();
        verify(mRegularData, never()).getLoadedTabStates();
        verify(mIncognitoData, never()).getLoadedTabStates();
    }

    @Test
    public void testLoadAndRestore_WillCloseAllTabs_CancelsLoading() {
        mTabStateStore.onNativeLibraryReady();
        when(mTabCreatorManager.getTabCreator(anyBoolean())).thenReturn(mTabCreator);

        TabState tabState = new TabState();
        tabState.contentsState = mock(WebContentsState.class);
        LoadedTabState loadedTabState = new LoadedTabState(0, tabState);
        when(mRegularData.getWarnings()).thenReturn(new StorageLoadWarning[0]);
        when(mRegularData.getLoadedTabStates()).thenReturn(new LoadedTabState[] {loadedTabState});
        stubCurrentTabModelSupplier();

        mTabStateStore.loadState(/* ignoreIncognitoFiles= */ true, /* ignoreRegularFiles= */ false);

        ArgumentCaptor<TabModelObserver> captor = ArgumentCaptor.forClass(TabModelObserver.class);
        verify(mRegularTabModel).addObserver(captor.capture());
        TabModelObserver observer = captor.getValue();

        Tab tab = createMockTabWithParentCollection(0, mProfile);
        observer.willCloseTabs(List.of(tab), /* isAllTabs= */ true, /* allowUndo= */ false);

        verify(mTabStateStorageService)
                .loadAllData(eq(WINDOW_TAG), anyBoolean(), mCallbackCaptor.capture());

        List<Callback<StorageLoadedData>> callbacks = mCallbackCaptor.getAllValues();

        InOrder inOrder = inOrder(mModelTrackingOrchestrator, mObserver);
        callbacks.get(0).onResult(mRegularData);

        inOrder.verify(mModelTrackingOrchestrator).onRestoreCancelled();
        inOrder.verify(mObserver).onStateLoaded();
    }

    @Test
    public void testLoadStateFailure_Authoritative() {
        mTabStateStore.onNativeLibraryReady();
        mTabStateStore.loadState(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        verify(mTabStateStorageService, times(2))
                .loadAllData(eq(WINDOW_TAG), anyBoolean(), mCallbackCaptor.capture());

        Callback<StorageLoadedData> regularCallback = mCallbackCaptor.getAllValues().get(0);

        when(mRegularData.getWarnings())
                .thenReturn(
                        new StorageLoadWarning[] {
                            new StorageLoadWarning(StorageLoadWarningCode.PARSE_ERROR, "error")
                        });

        TabState tabState = new TabState();
        tabState.contentsState = mock(WebContentsState.class);
        LoadedTabState loadedTabState = new LoadedTabState(0, tabState);
        when(mRegularData.getLoadedTabStates()).thenReturn(new LoadedTabState[] {loadedTabState});

        regularCallback.onResult(mRegularData);

        Assert.assertTrue(mTabStateStore.hasLoadWarnings());

        verify(mTabStateStorageService, never())
                .clearUnusedNodesForWindow(any(), anyBoolean(), any());
        verify(mTabCountTracker, never()).clearTabCount(anyBoolean());
        verify(mActiveTabCache, never()).clearActiveTab(anyBoolean());
        verify(mMigrationManager, never()).onShadowStoreRazed();
    }

    @Test
    public void testLoadStateFailure_NonAuthoritative() {
        mTabStateStore =
                new TabStateStore(
                        TabOrchestratorType.TABBED,
                        mTabModelSelector,
                        WINDOW_TAG,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabCreatorManager,
                        mTabPersistencePolicy,
                        mMigrationManager,
                        mSessionStateCryptor,
                        mTabCountTracker,
                        mModelTrackingOrchestratorFactory,
                        mActiveTabCacheFactory,
                        /* isAuthoritative= */ false,
                        /* isFromRecreating= */ false);
        mTabStateStore.addObserver(mObserver);

        mTabStateStore.onNativeLibraryReady();
        mTabStateStore.loadState(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        verify(mTabStateStorageService, times(2))
                .loadAllData(eq(WINDOW_TAG), anyBoolean(), mCallbackCaptor.capture());

        Callback<StorageLoadedData> regularCallback = mCallbackCaptor.getAllValues().get(0);

        when(mRegularData.getWarnings())
                .thenReturn(
                        new StorageLoadWarning[] {
                            new StorageLoadWarning(StorageLoadWarningCode.PARSE_ERROR, "error")
                        });

        Assert.assertThrows(AssertionError.class, () -> regularCallback.onResult(mRegularData));

        Assert.assertTrue(mTabStateStore.hasLoadWarnings());

        verify(mTabStateStorageService, never())
                .clearUnusedNodesForWindow(any(), anyBoolean(), any());
        verify(mTabCountTracker).clearTabCount(false);
        verify(mActiveTabCache).clearActiveTab(false);
        verify(mMigrationManager).onShadowStoreRazed();
        verify(mRegularData).destroy();
        verify(mRegularData, never()).getLoadedTabStates();
    }

    @Test
    public void testOnAuthoritativeStateLoaded() {
        mTabStateStore =
                new TabStateStore(
                        TabOrchestratorType.TABBED,
                        mTabModelSelector,
                        WINDOW_TAG,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabCreatorManager,
                        mTabPersistencePolicy,
                        mMigrationManager,
                        mSessionStateCryptor,
                        mTabCountTracker,
                        mModelTrackingOrchestratorFactory,
                        mActiveTabCacheFactory,
                        /* isAuthoritative= */ false,
                        /* isFromRecreating= */ false);

        mTabStateStore.onNativeLibraryReady();
        mTabStateStore.onAuthoritativeStateLoaded();
        verify(mModelTrackingOrchestrator).onAuthoritativeStateLoaded();
    }

    @Test
    public void testDestroy() {
        mTabStateStore.onNativeLibraryReady();
        mTabStateStore.loadState(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        verify(mTabStateStorageService, times(2))
                .loadAllData(eq(WINDOW_TAG), anyBoolean(), mCallbackCaptor.capture());

        List<Callback<StorageLoadedData>> callbacks = mCallbackCaptor.getAllValues();

        mTabStateStore.destroy();

        verify(mRegularTabModel).removeObserver(any());
        verify(mIncognitoTabModel).removeObserver(any());
        verify(mModelTrackingOrchestrator).destroy();

        Callback<StorageLoadedData> regularCallback = callbacks.get(0);
        when(mRegularData.getWarnings()).thenReturn(new StorageLoadWarning[0]);
        regularCallback.onResult(mRegularData);
        verify(mObserver, never()).onInitialized(anyInt());
        verify(mRegularData).destroy();
    }

    @Test
    public void testTabCountTracker_getRestoredTabCount() {
        mTabStateStore.onNativeLibraryReady();

        mTabStateStore.loadState(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        verify(mTabCountTracker).getRestoredTabCount(false);
        verify(mTabCountTracker).getRestoredTabCount(true);
    }

    @Test
    public void testTabCountTracker_clearTabCount() {
        mTabStateStore.onNativeLibraryReady();

        mTabStateStore.loadState(/* ignoreIncognitoFiles= */ true, /* ignoreRegularFiles= */ false);

        verify(mTabCountTracker).getRestoredTabCount(false);
        verify(mTabCountTracker, never()).getRestoredTabCount(true);
        verify(mTabCountTracker).clearTabCount(true);
    }

    @Test
    public void testClearCurrentWindowOnRestore_Authoritative() {
        mTabStateStore.onNativeLibraryReady();
        reset(
                mMigrationManager,
                mModelTrackingOrchestrator,
                mTabStateStorageService,
                mTabCountTracker);

        mTabStateStore.loadState(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        verify(mTabStateStorageService, times(2))
                .loadAllData(eq(WINDOW_TAG), anyBoolean(), mCallbackCaptor.capture());

        List<Callback<StorageLoadedData>> callbacks = mCallbackCaptor.getAllValues();

        StorageLoadedData regularData = mock(StorageLoadedData.class);
        when(regularData.getWarnings()).thenReturn(new StorageLoadWarning[0]);
        when(regularData.getLoadedTabStates()).thenReturn(new LoadedTabState[0]);
        callbacks.get(0).onResult(regularData);

        StorageLoadedData incognitoData = mock(StorageLoadedData.class);
        when(incognitoData.getWarnings()).thenReturn(new StorageLoadWarning[0]);
        when(incognitoData.getLoadedTabStates()).thenReturn(new LoadedTabState[0]);
        stubCurrentTabModelSupplier();
        callbacks.get(1).onResult(incognitoData);

        verify(mObserver).onInitialized(0);

        mTabStateStore.restoreTabs(true);
        ShadowLooper.runUiThreadTasks();

        verify(mObserver).onStateLoaded();
        verify(mModelTrackingOrchestrator).onRestoreFinished();
        verify(mTabStateStorageService, never()).clearWindow(WINDOW_TAG);
        verify(mTabCountTracker, never()).clearCurrentWindow();
        verify(mActiveTabCache, never()).clearCurrentWindow();
        verify(mMigrationManager, never()).onWindowCleared();
        verify(mMigrationManager, never()).onShadowStoreRazed();
    }

    @Test
    public void testClearCurrentWindowOnRestore_NonAuthoritative() {
        loadAndRestoreNonAuthoritativeStore();

        verify(mObserver).onStateLoaded();
        verify(mModelTrackingOrchestrator, never()).onRestoreFinished();
        verify(mTabStateStorageService, never()).clearWindow(WINDOW_TAG);
        verify(mTabCountTracker, never()).clearCurrentWindow();
        verify(mActiveTabCache, never()).clearCurrentWindow();
        verify(mMigrationManager, never()).onShadowStoreRazed();

        when(mModelTrackingOrchestrator.isSynchronizerPresent(false)).thenReturn(true);
        when(mRegularTabModel.getCount()).thenReturn(2);
        when(mRegularTabModel.getCurrentTabSupplier()).thenReturn(mRegularTabSupplier);
        when(mTabStateStorageService.createBatch()).thenReturn(mScopedStorageBatch);
        mRegularTabSupplier.set(createMockTabWithParentCollection(1, mProfile));
        clearInvocations(mTabStateStorageService, mScopedStorageBatch, mModelTrackingOrchestrator);

        mTabStateStore.onAuthoritativeStateLoaded();

        InOrder inOrder =
                inOrder(mTabStateStorageService, mScopedStorageBatch, mModelTrackingOrchestrator);
        inOrder.verify(mTabStateStorageService).createBatch();
        inOrder.verify(mModelTrackingOrchestrator).onRestoreFinished();
        inOrder.verify(mTabStateStorageService).clearUnusedNodesForWindow(WINDOW_TAG, true, null);
        inOrder.verify(mScopedStorageBatch).close();

        verify(mModelTrackingOrchestrator).onAuthoritativeStateLoaded();
        verify(mTabStateStorageService, never()).clearWindow(WINDOW_TAG);
        verify(mMigrationManager, never()).onShadowStoreRazed();
        verify(mTabCountTracker).updateTabCount(false, 2);
        verify(mActiveTabCache, never()).clearActiveTab(false);
        verify(mTabCountTracker).clearTabCount(true);
        verify(mActiveTabCache).clearActiveTab(true);
    }

    @Test
    public void testShadowCatchUp_ZeroTabsClearsActiveTabCache() {
        loadAndRestoreNonAuthoritativeStore();

        when(mModelTrackingOrchestrator.isSynchronizerPresent(false)).thenReturn(true);
        when(mRegularTabModel.getCount()).thenReturn(0);
        when(mRegularTabModel.getCurrentTabSupplier()).thenReturn(mRegularTabSupplier);
        mRegularTabSupplier.set(null);

        mTabStateStore.onAuthoritativeStateLoaded();

        verify(mTabCountTracker).updateTabCount(false, 0);
        verify(mActiveTabCache).clearActiveTab(false);
        verify(mTabStateStorageService).clearUnusedNodesForWindow(WINDOW_TAG, true, null);
        verify(mTabCountTracker).clearTabCount(true);
        verify(mActiveTabCache).clearActiveTab(true);
    }

    @Test
    public void testClearCurrentWindowOnRestore_NonAuthoritative_AuthLoadedFirst() {
        mTabStateStore =
                new TabStateStore(
                        TabOrchestratorType.TABBED,
                        mTabModelSelector,
                        WINDOW_TAG,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabCreatorManager,
                        mTabPersistencePolicy,
                        mMigrationManager,
                        mSessionStateCryptor,
                        mTabCountTracker,
                        mModelTrackingOrchestratorFactory,
                        mActiveTabCacheFactory,
                        /* isAuthoritative= */ false,
                        /* isFromRecreating= */ false);
        mTabStateStore.addObserver(mObserver);

        mTabStateStore.onNativeLibraryReady();
        reset(
                mMigrationManager,
                mModelTrackingOrchestrator,
                mTabStateStorageService,
                mTabCountTracker);

        mTabStateStore.loadState(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        verify(mTabStateStorageService, times(2))
                .loadAllData(eq(WINDOW_TAG), anyBoolean(), mCallbackCaptor.capture());

        // Authoritative store finishes loading before shadow restoreTabs completes.
        mTabStateStore.onAuthoritativeStateLoaded();
        verify(mModelTrackingOrchestrator).onAuthoritativeStateLoaded();
        verify(mModelTrackingOrchestrator, never()).onRestoreFinished();
        verify(mTabStateStorageService, never()).clearWindow(WINDOW_TAG);
        verify(mMigrationManager, never()).onShadowStoreRazed();

        List<Callback<StorageLoadedData>> callbacks = mCallbackCaptor.getAllValues();
        stubEmptyLoadedData(mRegularData);
        stubEmptyLoadedData(mIncognitoData);
        callbacks.get(0).onResult(mRegularData);
        callbacks.get(1).onResult(mIncognitoData);

        verify(mObserver).onInitialized(0);
        stubCurrentTabModelSupplier();

        mTabStateStore.restoreTabs(true);
        ShadowLooper.runUiThreadTasks();

        verify(mObserver).onStateLoaded();
        verify(mModelTrackingOrchestrator).onRestoreFinished();
        verify(mTabStateStorageService, never()).clearWindow(WINDOW_TAG);
        verify(mMigrationManager, never()).onShadowStoreRazed();
        verify(mTabStateStorageService).clearUnusedNodesForWindow(WINDOW_TAG, false, null);
        verify(mTabStateStorageService).clearUnusedNodesForWindow(WINDOW_TAG, true, null);
        verify(mTabCountTracker).clearTabCount(false);
        verify(mTabCountTracker).clearTabCount(true);
        verify(mActiveTabCache).clearActiveTab(false);
        verify(mActiveTabCache).clearActiveTab(true);

        // restoreTabs() after the cancelled restore must not raze the caught up shadow store.
        clearInvocations(mMigrationManager, mModelTrackingOrchestrator);
        mTabStateStore.restoreTabs(/* setActiveTab= */ true);
        verify(mMigrationManager, never()).onShadowStoreRazed();
        verify(mModelTrackingOrchestrator, never()).onRestoreFinished();
    }

    @Test
    public void testDestroyAndOnAuthoritativeStateLoadedAfterDestroy_NonAuthoritative() {
        mTabStateStore =
                new TabStateStore(
                        TabOrchestratorType.TABBED,
                        mTabModelSelector,
                        WINDOW_TAG,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabCreatorManager,
                        mTabPersistencePolicy,
                        mMigrationManager,
                        mSessionStateCryptor,
                        mTabCountTracker,
                        mModelTrackingOrchestratorFactory,
                        mActiveTabCacheFactory,
                        /* isAuthoritative= */ false,
                        /* isFromRecreating= */ false);
        mTabStateStore.addObserver(mObserver);

        mTabStateStore.onNativeLibraryReady();
        when(mTabCreatorManager.getTabCreator(anyBoolean())).thenReturn(mTabCreator);
        reset(
                mMigrationManager,
                mModelTrackingOrchestrator,
                mTabStateStorageService,
                mTabCountTracker);

        TabState tabState = new TabState();
        tabState.contentsState = mock(WebContentsState.class);
        LoadedTabState loadedTabState = new LoadedTabState(0, tabState);
        when(mRegularData.getWarnings()).thenReturn(new StorageLoadWarning[0]);
        when(mRegularData.getLoadedTabStates()).thenReturn(new LoadedTabState[] {loadedTabState});
        stubEmptyLoadedData(mIncognitoData);

        mTabStateStore.loadState(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        verify(mTabStateStorageService, times(2))
                .loadAllData(eq(WINDOW_TAG), anyBoolean(), mCallbackCaptor.capture());

        List<Callback<StorageLoadedData>> callbacks = mCallbackCaptor.getAllValues();
        callbacks.get(0).onResult(mRegularData);
        callbacks.get(1).onResult(mIncognitoData);

        // Destroy while CombinedTabRestorer is active before restoreTabs completes.
        mTabStateStore.destroy();

        verify(mObserver, never()).onStateLoaded();
        verify(mModelTrackingOrchestrator, never()).onRestoreCancelled();
        verify(mTabStateStorageService, never()).clearWindow(WINDOW_TAG);

        // Calling onAuthoritativeStateLoaded after destroy should be a no-op.
        mTabStateStore.onAuthoritativeStateLoaded();
        verify(mModelTrackingOrchestrator, never()).onAuthoritativeStateLoaded();
        verify(mModelTrackingOrchestrator, never()).onRestoreFinished();
    }

    @Test
    public void
            testLoadAndRestore_WillCloseAllTabs_NonAuthoritative_CompletesCatchUpWhenAuthLoaded() {
        mTabStateStore =
                new TabStateStore(
                        TabOrchestratorType.TABBED,
                        mTabModelSelector,
                        WINDOW_TAG,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabCreatorManager,
                        mTabPersistencePolicy,
                        mMigrationManager,
                        mSessionStateCryptor,
                        mTabCountTracker,
                        mModelTrackingOrchestratorFactory,
                        mActiveTabCacheFactory,
                        /* isAuthoritative= */ false,
                        /* isFromRecreating= */ false);
        mTabStateStore.addObserver(mObserver);

        mTabStateStore.onNativeLibraryReady();
        when(mTabCreatorManager.getTabCreator(anyBoolean())).thenReturn(mTabCreator);
        reset(
                mMigrationManager,
                mModelTrackingOrchestrator,
                mTabStateStorageService,
                mTabCountTracker);

        TabState tabState = new TabState();
        tabState.contentsState = mock(WebContentsState.class);
        LoadedTabState loadedTabState = new LoadedTabState(0, tabState);
        when(mRegularData.getWarnings()).thenReturn(new StorageLoadWarning[0]);
        when(mRegularData.getLoadedTabStates()).thenReturn(new LoadedTabState[] {loadedTabState});
        stubCurrentTabModelSupplier();

        mTabStateStore.loadState(/* ignoreIncognitoFiles= */ true, /* ignoreRegularFiles= */ false);

        ArgumentCaptor<TabModelObserver> captor = ArgumentCaptor.forClass(TabModelObserver.class);
        verify(mRegularTabModel).addObserver(captor.capture());
        TabModelObserver observer = captor.getValue();

        Tab tab = createMockTabWithParentCollection(0, mProfile);
        observer.willCloseTabs(List.of(tab), /* isAllTabs= */ true, /* allowUndo= */ false);

        verify(mTabStateStorageService)
                .loadAllData(eq(WINDOW_TAG), anyBoolean(), mCallbackCaptor.capture());

        List<Callback<StorageLoadedData>> callbacks = mCallbackCaptor.getAllValues();
        callbacks.get(0).onResult(mRegularData);

        verify(mObserver).onStateLoaded();
        verify(mModelTrackingOrchestrator, never()).onRestoreCancelled();
        verify(mTabStateStorageService, never()).clearWindow(WINDOW_TAG);

        mTabStateStore.onAuthoritativeStateLoaded();

        verify(mModelTrackingOrchestrator).onAuthoritativeStateLoaded();
        verify(mModelTrackingOrchestrator).onRestoreFinished();
        verify(mTabStateStorageService, never()).clearWindow(WINDOW_TAG);
        verify(mMigrationManager, never()).onShadowStoreRazed();
        verify(mTabStateStorageService).clearUnusedNodesForWindow(WINDOW_TAG, false, null);
        verify(mTabStateStorageService, times(2)).clearUnusedNodesForWindow(WINDOW_TAG, true, null);
        verify(mTabCountTracker).clearTabCount(false);
        verify(mTabCountTracker, times(2)).clearTabCount(true);
        verify(mActiveTabCache).clearActiveTab(false);
        verify(mActiveTabCache, times(2)).clearActiveTab(true);
    }

    @Test
    public void testLoadAndRestore_WillCloseAllTabs_NonAuthoritative_AuthLoadedFirst() {
        mTabStateStore =
                new TabStateStore(
                        TabOrchestratorType.TABBED,
                        mTabModelSelector,
                        WINDOW_TAG,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabCreatorManager,
                        mTabPersistencePolicy,
                        mMigrationManager,
                        mSessionStateCryptor,
                        mTabCountTracker,
                        mModelTrackingOrchestratorFactory,
                        mActiveTabCacheFactory,
                        /* isAuthoritative= */ false,
                        /* isFromRecreating= */ false);
        mTabStateStore.addObserver(mObserver);

        mTabStateStore.onNativeLibraryReady();
        when(mTabCreatorManager.getTabCreator(anyBoolean())).thenReturn(mTabCreator);
        clearInvocations(
                mMigrationManager,
                mModelTrackingOrchestrator,
                mTabStateStorageService,
                mTabCountTracker);
        when(mModelTrackingOrchestrator.isSynchronizerPresent(false)).thenReturn(true);
        when(mModelTrackingOrchestrator.isSynchronizerPresent(true)).thenReturn(true);
        when(mRegularTabModel.getCurrentTabSupplier()).thenReturn(mRegularTabSupplier);
        when(mIncognitoTabModel.getCurrentTabSupplier()).thenReturn(mIncognitoTabSupplier);
        stubCurrentTabModelSupplier();

        TabState tabState = new TabState();
        tabState.contentsState = mock(WebContentsState.class);
        LoadedTabState loadedTabState = new LoadedTabState(0, tabState);
        when(mRegularData.getWarnings()).thenReturn(new StorageLoadWarning[0]);
        when(mRegularData.getLoadedTabStates()).thenReturn(new LoadedTabState[] {loadedTabState});

        mTabStateStore.loadState(/* ignoreIncognitoFiles= */ true, /* ignoreRegularFiles= */ false);

        ArgumentCaptor<TabModelObserver> captor = ArgumentCaptor.forClass(TabModelObserver.class);
        verify(mRegularTabModel).addObserver(captor.capture());
        TabModelObserver observer = captor.getValue();

        Tab tab = createMockTabWithParentCollection(0, mProfile);
        observer.willCloseTabs(List.of(tab), /* isAllTabs= */ true, /* allowUndo= */ false);

        verify(mTabStateStorageService)
                .loadAllData(eq(WINDOW_TAG), anyBoolean(), mCallbackCaptor.capture());

        mTabStateStore.onAuthoritativeStateLoaded();
        verify(mModelTrackingOrchestrator, never()).onRestoreFinished();

        List<Callback<StorageLoadedData>> callbacks = mCallbackCaptor.getAllValues();
        InOrder inOrder = inOrder(mModelTrackingOrchestrator, mTabCountTracker, mObserver);

        callbacks.get(0).onResult(mRegularData);

        inOrder.verify(mModelTrackingOrchestrator).onRestoreFinished();
        inOrder.verify(mTabCountTracker).updateTabCount(false, 0);
        inOrder.verify(mTabCountTracker).updateTabCount(true, 0);
        inOrder.verify(mObserver).onStateLoaded();

        verify(mTabStateStorageService, never()).clearWindow(WINDOW_TAG);
        verify(mMigrationManager, never()).onShadowStoreRazed();
        verify(mActiveTabCache).clearActiveTab(false);
        verify(mActiveTabCache, times(2)).clearActiveTab(true);
    }

    @Test
    public void testDoNotSaveCleanTabOnRegistration_Authoritative() {
        mTabStateStore.onNativeLibraryReady();

        Tab tab = createMockTabWithParentCollection(1, mProfile);
        TabStateAttributesRegistry.createAttributesForTab(
                tab, TabStateStore.class, TabCreationState.FROZEN_ON_RESTORE);

        mTabStateStore.onTabRegistered(tab);

        verify(mModelTrackingOrchestrator).onTabRegistered(tab);
        verify(mModelTrackingOrchestrator, never()).saveTab(tab);
    }

    @Test
    public void testSaveCleanTabOnRegistration_NonAuthoritative() {
        mTabStateStore =
                new TabStateStore(
                        TabOrchestratorType.TABBED,
                        mTabModelSelector,
                        WINDOW_TAG,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabCreatorManager,
                        mTabPersistencePolicy,
                        mMigrationManager,
                        mSessionStateCryptor,
                        mTabCountTracker,
                        mModelTrackingOrchestratorFactory,
                        mActiveTabCacheFactory,
                        /* isAuthoritative= */ false,
                        /* isFromRecreating= */ false);
        mTabStateStore.addObserver(mObserver);

        mTabStateStore.onNativeLibraryReady();

        Tab tab = createMockTabWithParentCollection(1, mProfile);
        TabStateAttributesRegistry.createAttributesForTab(
                tab, TabStateStore.class, TabCreationState.FROZEN_ON_RESTORE);

        mTabStateStore.onTabRegistered(tab);

        verify(mModelTrackingOrchestrator).saveTab(tab);
    }

    @Test
    public void testLoadState_IgnoreRegular() {
        mTabStateStore.onNativeLibraryReady();

        mTabStateStore.loadState(/* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ true);

        verify(mTabStateStorageService, never()).loadAllData(eq(WINDOW_TAG), eq(false), any());
        verify(mTabStateStorageService).loadAllData(eq(WINDOW_TAG), eq(true), any());
        verify(mTabCountTracker).clearTabCount(false);
        verify(mActiveTabCache).clearActiveTab(false);
        verify(mTabStateStorageService).clearUnusedNodesForWindow(WINDOW_TAG, false, null);
    }

    @Test
    public void testLoadState_NoIgnoreRegular() {
        mTabStateStore.onNativeLibraryReady();

        mTabStateStore.loadState(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        verify(mTabStateStorageService).loadAllData(eq(WINDOW_TAG), eq(false), any());
        verify(mTabStateStorageService).loadAllData(eq(WINDOW_TAG), eq(true), any());
        verify(mTabCountTracker, never()).clearTabCount(false);
        verify(mActiveTabCache, never()).clearActiveTab(false);
    }

    @Test
    public void testLoadState_IgnoreIncognito() {
        mTabStateStore.onNativeLibraryReady();

        mTabStateStore.loadState(/* ignoreIncognitoFiles= */ true, /* ignoreRegularFiles= */ false);

        verify(mModelTrackingOrchestrator).setLoadIncognitoTabsOnStart(false);
        verify(mTabStateStorageService).loadAllData(eq(WINDOW_TAG), eq(false), any());
        verify(mTabStateStorageService, never()).loadAllData(eq(WINDOW_TAG), eq(true), any());
        verify(mTabCountTracker).clearTabCount(true);
        verify(mActiveTabCache).clearActiveTab(true);
        verify(mTabStateStorageService).clearUnusedNodesForWindow(WINDOW_TAG, true, null);
    }

    @Test
    public void testLoadState_LoadIncognito() {
        mTabStateStore.onNativeLibraryReady();

        mTabStateStore.loadState(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        verify(mModelTrackingOrchestrator).setLoadIncognitoTabsOnStart(true);
        verify(mTabStateStorageService).loadAllData(eq(WINDOW_TAG), eq(false), any());
        verify(mTabStateStorageService).loadAllData(eq(WINDOW_TAG), eq(true), any());
        verify(mTabCountTracker, never()).clearTabCount(true);
        verify(mTabStateStorageService, never()).clearUnusedNodesForWindow(any(), eq(true), any());
    }

    @Test
    public void testLoadState_NoSessionStateCryptor() {
        // Create a new TabStateStore instance without a SessionStateCryptor
        TabStateStore noCipherTabStateStore =
                new TabStateStore(
                        TabOrchestratorType.TABBED,
                        mTabModelSelector,
                        WINDOW_TAG,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabCreatorManager,
                        mTabPersistencePolicy,
                        mMigrationManager,
                        /* sessionStateCryptor= */ null,
                        mTabCountTracker,
                        mModelTrackingOrchestratorFactory,
                        mActiveTabCacheFactory,
                        /* isAuthoritative= */ true,
                        /* isFromRecreating= */ false);
        noCipherTabStateStore.addObserver(mObserver);
        noCipherTabStateStore.onNativeLibraryReady();

        noCipherTabStateStore.loadState(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        // Incognito data should not be loaded.
        verify(mModelTrackingOrchestrator).setLoadIncognitoTabsOnStart(false);
        verify(mTabStateStorageService).loadAllData(eq(WINDOW_TAG), eq(false), any());
        verify(mTabStateStorageService, never()).loadAllData(eq(WINDOW_TAG), eq(true), any());
        verify(mTabCountTracker).clearTabCount(true);
        verify(mTabStateStorageService).clearUnusedNodesForWindow(WINDOW_TAG, true, null);
    }

    private void verifyClearCurrentWindow(boolean isAuthoritative) {
        if (!isAuthoritative) {
            createNonAuthoritativeStore();
        }
        mTabStateStore.onNativeLibraryReady();
        mTabStateStore.clearCurrentWindow();

        InOrder inOrder =
                inOrder(
                        mMigrationManager,
                        mModelTrackingOrchestrator,
                        mTabStateStorageService,
                        mTabCountTracker,
                        mActiveTabCache);
        if (isAuthoritative) {
            inOrder.verify(mMigrationManager).onWindowCleared();
        } else {
            inOrder.verify(mMigrationManager).onShadowStoreRazed();
        }
        inOrder.verify(mModelTrackingOrchestrator).reset();
        inOrder.verify(mTabStateStorageService).clearWindow(WINDOW_TAG);
        inOrder.verify(mTabCountTracker).clearCurrentWindow();
        inOrder.verify(mActiveTabCache).clearCurrentWindow();
    }

    @Test
    public void testClearCurrentWindow_Authoritative() {
        verifyClearCurrentWindow(/* isAuthoritative= */ true);
    }

    @Test
    public void testClearCurrentWindow_NonAuthoritative() {
        verifyClearCurrentWindow(/* isAuthoritative= */ false);
    }

    @Test
    public void testLoadState_IgnoreBothRegularAndIncognito() {
        mTabStateStore.onNativeLibraryReady();
        stubCurrentTabModelSupplier();

        mTabStateStore.loadState(/* ignoreIncognitoFiles= */ true, /* ignoreRegularFiles= */ true);

        verify(mTabStateStorageService, never()).loadAllData(eq(WINDOW_TAG), anyBoolean(), any());
        verify(mObserver).onInitialized(0);

        mTabStateStore.restoreTabs(true);
        ShadowLooper.runUiThreadTasks();

        verify(mObserver).onStateLoaded();
        verify(mModelTrackingOrchestrator).onRestoreFinished();
    }

    @Test
    public void testOnTabUnregistered_callsRemoveTab() {
        mTabStateStore.onNativeLibraryReady();
        Tab tab = createMockTabWithParentCollection(1, mProfile);
        TabStateAttributesRegistry.createAttributesForTab(
                tab, TabStateStore.class, TabCreationState.LIVE_IN_FOREGROUND);
        mTabStateStore.onTabRegistered(tab);

        mTabStateStore.onTabUnregistered(tab);

        verify(mModelTrackingOrchestrator).removeTab(eq(tab));
    }

    @Test
    public void testSaveState_drainsDirtyTabs() {
        mTabStateStore.onNativeLibraryReady();
        when(mRegularTabModel.getCurrentTabSupplier()).thenReturn(mRegularTabSupplier);

        mTabStateStore.saveState();

        verify(mModelTrackingOrchestrator).drainDirtyTabs(/* incognito= */ false);
        verify(mModelTrackingOrchestrator).drainDirtyTabs(/* incognito= */ true);
    }

    @Test
    public void testLoadAndRestore_WillCloseOnlyIncognito_Authoritative() {
        mTabStateStore.onNativeLibraryReady();
        when(mTabCreatorManager.getTabCreator(anyBoolean())).thenReturn(mTabCreator);

        LoadedTabState regularTab = new LoadedTabState(0, new TabState());
        LoadedTabState incognitoTab = new LoadedTabState(1, new TabState());
        when(mRegularData.getWarnings()).thenReturn(new StorageLoadWarning[0]);
        when(mIncognitoData.getWarnings()).thenReturn(new StorageLoadWarning[0]);
        when(mRegularData.getLoadedTabStates()).thenReturn(new LoadedTabState[] {regularTab});
        when(mIncognitoData.getLoadedTabStates()).thenReturn(new LoadedTabState[] {incognitoTab});
        stubCurrentTabModelSupplier();

        mTabStateStore.loadState(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        ArgumentCaptor<TabModelObserver> captor = ArgumentCaptor.forClass(TabModelObserver.class);
        verify(mIncognitoTabModel).addObserver(captor.capture());
        TabModelObserver observer = captor.getValue();

        Profile incognitoProfile = mock(Profile.class);
        when(incognitoProfile.isOffTheRecord()).thenReturn(true);
        Tab tab = createMockTabWithParentCollection(1, incognitoProfile);
        observer.willCloseTabs(List.of(tab), /* isAllTabs= */ true, /* allowUndo= */ false);

        verify(mTabStateStorageService, times(2))
                .loadAllData(eq(WINDOW_TAG), anyBoolean(), mCallbackCaptor.capture());
        List<Callback<StorageLoadedData>> callbacks = mCallbackCaptor.getAllValues();
        callbacks.get(0).onResult(mRegularData);
        callbacks.get(1).onResult(mIncognitoData);

        verify(mModelTrackingOrchestrator).onCancelledForModel(/* incognito= */ true);
        verify(mModelTrackingOrchestrator, never()).onCancelledForModel(/* incognito= */ false);
        verify(mModelTrackingOrchestrator, never()).onRestoreCancelled();

        clearInvocations(mModelTrackingOrchestrator);
        mTabStateStore.destroy();
        verify(mModelTrackingOrchestrator, never()).onCancelledForModel(anyBoolean());
        verify(mModelTrackingOrchestrator, never()).onRestoreCancelled();
    }

    @Test
    public void testLoadAndRestore_WillCloseOnlyIncognito_NonAuthoritative() {
        createNonAuthoritativeStore();
        mTabStateStore.onNativeLibraryReady();
        when(mTabCreatorManager.getTabCreator(anyBoolean())).thenReturn(mTabCreator);

        LoadedTabState regularTab = new LoadedTabState(0, new TabState());
        LoadedTabState incognitoTab = new LoadedTabState(1, new TabState());
        when(mRegularData.getWarnings()).thenReturn(new StorageLoadWarning[0]);
        when(mIncognitoData.getWarnings()).thenReturn(new StorageLoadWarning[0]);
        when(mRegularData.getLoadedTabStates()).thenReturn(new LoadedTabState[] {regularTab});
        when(mIncognitoData.getLoadedTabStates()).thenReturn(new LoadedTabState[] {incognitoTab});

        mTabStateStore.loadState(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        ArgumentCaptor<TabModelObserver> captor = ArgumentCaptor.forClass(TabModelObserver.class);
        verify(mIncognitoTabModel).addObserver(captor.capture());
        TabModelObserver observer = captor.getValue();

        Profile incognitoProfile = mock(Profile.class);
        when(incognitoProfile.isOffTheRecord()).thenReturn(true);
        Tab tab = createMockTabWithParentCollection(1, incognitoProfile);
        observer.willCloseTabs(List.of(tab), /* isAllTabs= */ true, /* allowUndo= */ false);

        verify(mTabStateStorageService, times(2))
                .loadAllData(eq(WINDOW_TAG), anyBoolean(), mCallbackCaptor.capture());
        List<Callback<StorageLoadedData>> callbacks = mCallbackCaptor.getAllValues();
        callbacks.get(0).onResult(mRegularData);
        callbacks.get(1).onResult(mIncognitoData);

        verify(mModelTrackingOrchestrator, never()).onCancelledForModel(anyBoolean());
        verify(mModelTrackingOrchestrator, never()).onRestoreCancelled();
    }

    @Test
    public void testSaveState_BatchesSavesAndFlushesSnapshots() {
        mTabStateStore.onNativeLibraryReady();
        when(mTabStateStorageService.createBatch()).thenReturn(mScopedStorageBatch);
        when(mModelTrackingOrchestrator.isSynchronizerPresent(/* incognito= */ true))
                .thenReturn(true);
        when(mRegularTabModel.getCurrentTabSupplier()).thenReturn(mRegularTabSupplier);
        when(mIncognitoTabModel.getCurrentTabSupplier()).thenReturn(mIncognitoTabSupplier);

        Tab activeTab = createMockTabWithParentCollection(1, mProfile);
        TabStateAttributesRegistry.createAttributesForTab(
                activeTab, TabStateStore.class, TabCreationState.FROZEN_ON_RESTORE);
        mRegularTabSupplier.set(activeTab);

        mTabStateStore.saveState();

        InOrder inOrder =
                inOrder(mScopedStorageBatch, mModelTrackingOrchestrator, mTabStateStorageService);
        inOrder.verify(mTabStateStorageService).createBatch();
        inOrder.verify(mModelTrackingOrchestrator).drainDirtyTabs(/* incognito= */ false);
        inOrder.verify(mModelTrackingOrchestrator).drainDirtyTabs(/* incognito= */ true);
        inOrder.verify(mModelTrackingOrchestrator)
                .flushPendingStructureSnapshot(/* incognito= */ false);
        inOrder.verify(mModelTrackingOrchestrator)
                .flushPendingStructureSnapshot(/* incognito= */ true);
        inOrder.verify(mScopedStorageBatch).close();
        inOrder.verify(mTabStateStorageService).boostPriority();
        verify(mModelTrackingOrchestrator, never()).saveTab(activeTab);
    }

    @Test
    public void testSaveState_SavesDirtyActiveTabAndSkipsPostDestroy() {
        mTabStateStore.onNativeLibraryReady();
        when(mModelTrackingOrchestrator.isSynchronizerPresent(/* incognito= */ true))
                .thenReturn(true);
        when(mRegularTabModel.getCurrentTabSupplier()).thenReturn(mRegularTabSupplier);
        when(mIncognitoTabModel.getCurrentTabSupplier()).thenReturn(mIncognitoTabSupplier);

        Tab regularActiveTab = createMockTabWithParentCollection(1, mProfile);
        TabStateAttributesRegistry.createAttributesForTab(
                regularActiveTab, TabStateStore.class, TabCreationState.LIVE_IN_FOREGROUND);
        regularActiveTab.setIsPinned(true);
        regularActiveTab.setIsPinned(false);
        mRegularTabSupplier.set(regularActiveTab);

        Profile incognitoProfile = mock(Profile.class);
        when(incognitoProfile.isOffTheRecord()).thenReturn(true);
        Tab incognitoActiveTab = createMockTabWithParentCollection(2, incognitoProfile);
        TabStateAttributesRegistry.createAttributesForTab(
                incognitoActiveTab, TabStateStore.class, TabCreationState.LIVE_IN_FOREGROUND);
        incognitoActiveTab.setIsPinned(true);
        incognitoActiveTab.setIsPinned(false);
        mIncognitoTabSupplier.set(incognitoActiveTab);

        mTabStateStore.saveState();

        verify(mModelTrackingOrchestrator).saveTab(regularActiveTab);
        verify(mModelTrackingOrchestrator).saveTab(incognitoActiveTab);

        clearInvocations(mTabStateStorageService, mModelTrackingOrchestrator);
        mTabStateStore.destroy();
        mTabStateStore.saveState();

        verify(mTabStateStorageService, never()).createBatch();
        verify(mTabStateStorageService, never()).boostPriority();
        verify(mModelTrackingOrchestrator, never()).drainDirtyTabs(anyBoolean());
        verify(mModelTrackingOrchestrator, never()).flushPendingStructureSnapshot(anyBoolean());
    }

    @Test
    public void testResumeSaveTabList_runsCallback() {
        mTabStateStore.onNativeLibraryReady();
        mTabStateStore.pauseSaveTabList();

        Runnable onSaveTabListRunnable = mock(Runnable.class);
        mTabStateStore.resumeSaveTabList(onSaveTabListRunnable);

        verify(onSaveTabListRunnable).run();
    }

    @Test
    public void testSaveState_SavesActiveUntidyLoadingTabBeforeDrainDirtyTabs() {
        mTabStateStore.onNativeLibraryReady();
        when(mTabStateStorageService.createBatch()).thenReturn(mScopedStorageBatch);
        when(mModelTrackingOrchestrator.isSynchronizerPresent(/* incognito= */ true))
                .thenReturn(true);
        when(mRegularTabModel.getCurrentTabSupplier()).thenReturn(mRegularTabSupplier);
        when(mIncognitoTabModel.getCurrentTabSupplier()).thenReturn(mIncognitoTabSupplier);

        MockTab regularActiveTab = (MockTab) createMockTabWithParentCollection(1, mProfile);
        regularActiveTab.onLoadStarted(/* toDifferentDocument= */ true);
        regularActiveTab.setGurlOverrideForTesting(new GURL("https://example.com"));
        TabStateAttributesRegistry.createAttributesForTab(
                regularActiveTab, TabStateStore.class, TabCreationState.LIVE_IN_FOREGROUND);
        mRegularTabSupplier.set(regularActiveTab);

        Profile incognitoProfile = mock(Profile.class);
        when(incognitoProfile.isOffTheRecord()).thenReturn(true);
        Tab incognitoActiveTab = createMockTabWithParentCollection(2, incognitoProfile);
        TabStateAttributesRegistry.createAttributesForTab(
                incognitoActiveTab, TabStateStore.class, TabCreationState.LIVE_IN_FOREGROUND);
        mIncognitoTabSupplier.set(incognitoActiveTab);

        mTabStateStore.saveState();

        InOrder inOrder = inOrder(mScopedStorageBatch, mModelTrackingOrchestrator);
        inOrder.verify(mModelTrackingOrchestrator).saveTab(regularActiveTab);
        inOrder.verify(mModelTrackingOrchestrator).saveTab(incognitoActiveTab);
        inOrder.verify(mModelTrackingOrchestrator).drainDirtyTabs(/* incognito= */ false);
        inOrder.verify(mModelTrackingOrchestrator).drainDirtyTabs(/* incognito= */ true);
        inOrder.verify(mScopedStorageBatch).close();
    }

    @Test
    public void testDestroy_DestroysModelTrackingBeforeCancellingRestorer() {
        mTabStateStore.onNativeLibraryReady();
        when(mTabCreatorManager.getTabCreator(anyBoolean())).thenReturn(mTabCreator);
        stubCurrentTabModelSupplier();

        when(mRegularData.getWarnings()).thenReturn(new StorageLoadWarning[0]);
        when(mRegularData.getLoadedTabStates())
                .thenReturn(new LoadedTabState[] {new LoadedTabState(1, new TabState())});
        stubEmptyLoadedData(mIncognitoData);

        mTabStateStore.loadState(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);
        verify(mTabStateStorageService, times(2))
                .loadAllData(eq(WINDOW_TAG), anyBoolean(), mCallbackCaptor.capture());
        List<Callback<StorageLoadedData>> callbacks = mCallbackCaptor.getAllValues();
        callbacks.get(0).onResult(mRegularData);
        callbacks.get(1).onResult(mIncognitoData);

        mTabStateStore.destroy();

        // Cancelling regular restorer synchronously finishes 0-tab incognito restorer first.
        InOrder inOrder = inOrder(mModelTrackingOrchestrator, mIncognitoData, mRegularData);
        inOrder.verify(mModelTrackingOrchestrator).destroy();
        inOrder.verify(mIncognitoData).destroy();
        inOrder.verify(mRegularData).destroy();
        verify(mModelTrackingOrchestrator, never()).onRestoredForModel(anyBoolean());
    }
}
