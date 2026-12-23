// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.tabmodel;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.jni_zero.JniPtr;
import org.jni_zero.JniRawPtr;
import org.junit.After;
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

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.app.tabmodel.ModelTrackingOrchestrator.CollectionKeyedFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.MockTab;
import org.chromium.chrome.browser.tab.ScopedStorageBatch;
import org.chromium.chrome.browser.tab.StorageCollectionSynchronizer;
import org.chromium.chrome.browser.tab.StorageLoadedData;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabGroupCollectionData;
import org.chromium.chrome.browser.tab.TabStateAttributes;
import org.chromium.chrome.browser.tab.TabStateAttributes.DirtinessState;
import org.chromium.chrome.browser.tab.TabStateAttributesRegistry;
import org.chromium.chrome.browser.tab.TabStateStorageService;
import org.chromium.chrome.browser.tab.TabStateStorageServiceFactory;
import org.chromium.chrome.browser.tabmodel.IncognitoTabModel;
import org.chromium.chrome.browser.tabmodel.IncognitoTabModelObserver;
import org.chromium.chrome.browser.tabmodel.PersistentStoreMigrationManager;
import org.chromium.chrome.browser.tabmodel.TabGroupObserver;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelType;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.components.tabs.TabStripCollection;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.util.Arrays;
import java.util.Collections;

/** Unit tests for {@link ModelTrackingOrchestrator}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(ChromeFeatureList.TAB_STORAGE_SQLITE_PROTOTYPE)
public class ModelTrackingOrchestratorUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    private static final String WINDOW_TAG = "window_1";

    @Captor private ArgumentCaptor<IncognitoTabModelObserver> mIncognitoObserverCaptor;
    @Captor private ArgumentCaptor<TabGroupObserver> mTabGroupObserverCaptor;
    @Captor private ArgumentCaptor<TabStateStorageService.Observer> mStorageServiceObserverCaptor;
    @Captor private ArgumentCaptor<Runnable> mRunnableCaptor;

    @Mock private PersistentStoreMigrationManager mMigrationManager;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private TabModel mRegularTabModel;
    @Mock private IncognitoTabModel mIncognitoTabModel;
    @Mock private Profile mProfile;
    @Mock private ActiveTabCache mActiveTabCache;
    @Mock private TabStateStorageService mTabStateStorageService;

    @Mock private StorageCollectionSynchronizer mRegularSynchronizer;
    @Mock private StorageCollectionSynchronizer mIncognitoSynchronizer;

    private final SettableNullableObservableSupplier<Tab> mRegularTabSupplier =
            ObservableSuppliers.createNullable();
    private final SettableNullableObservableSupplier<Tab> mIncognitoTabSupplier =
            ObservableSuppliers.createNullable();

    private CollectionKeyedFactory<StorageCollectionSynchronizer> mSynchronizerFactory;
    private JniRawPtr<TabStripCollection> mRegularTabStripCollection;
    private JniRawPtr<TabStripCollection> mIncognitoTabStripCollection;
    private ModelTrackingOrchestrator mOrchestrator;

    @Before
    public void setUp() {
        TabStateStorageServiceFactory.setForTesting(mTabStateStorageService);

        when(mTabModelSelector.getModel(false)).thenReturn(mRegularTabModel);
        when(mRegularTabModel.getTabModelType()).thenReturn(TabModelType.STANDARD);
        lenient().when(mProfile.getOriginalProfile()).thenReturn(mProfile);

        mRegularTabStripCollection = JniRawPtr.createForTesting(1L);
        mIncognitoTabStripCollection = JniRawPtr.createForTesting(2L);

        mSynchronizerFactory =
                spy(
                        new CollectionKeyedFactory<StorageCollectionSynchronizer>() {
                            @Override
                            public StorageCollectionSynchronizer build(
                                    Profile profile, JniPtr<TabStripCollection> collection) {
                                if (collection == mRegularTabStripCollection) {
                                    return mRegularSynchronizer;
                                }
                                if (collection == mIncognitoTabStripCollection) {
                                    return mIncognitoSynchronizer;
                                }
                                throw new AssertionError("Unexpected collection: " + collection);
                            }
                        });
    }

    @After
    public void tearDown() {
        mRegularTabStripCollection.release();
        mIncognitoTabStripCollection.release();
    }

    private void createOrchestrator(boolean hasSessionStateCryptor, boolean isAuthoritative) {
        if (hasSessionStateCryptor) {
            when(mTabModelSelector.getModel(true)).thenReturn(mIncognitoTabModel);
        }
        mOrchestrator =
                new ModelTrackingOrchestrator(
                        WINDOW_TAG,
                        mMigrationManager,
                        mTabModelSelector,
                        mActiveTabCache,
                        hasSessionStateCryptor,
                        isAuthoritative,
                        mTabStateStorageService,
                        mSynchronizerFactory);
    }

    private static StorageLoadedData createLoadedData(int tabCount) {
        StorageLoadedData data = mock(StorageLoadedData.class);
        when(data.getLoadedTabStates()).thenReturn(new StorageLoadedData.LoadedTabState[tabCount]);
        when(data.getGroupsData()).thenReturn(new TabGroupCollectionData[0]);
        return data;
    }

    private void stubRegularModelForTracking() {
        when(mRegularTabModel.getProfile()).thenReturn(mProfile);
        when(mRegularTabModel.getTabStripCollection()).thenReturn(mRegularTabStripCollection);
        when(mRegularTabModel.getCurrentTabSupplier()).thenReturn(mRegularTabSupplier);
    }

    private void stubRegularModelForFullSave() {
        stubRegularModelForTracking();
        when(mRegularTabModel.iterator()).thenAnswer(inv -> Collections.emptyIterator());
    }

    private void stubIncognitoModelForTracking() {
        when(mIncognitoTabModel.getProfile()).thenReturn(mProfile);
        when(mIncognitoTabModel.getTabStripCollection()).thenReturn(mIncognitoTabStripCollection);
        when(mIncognitoTabModel.getCurrentTabSupplier()).thenReturn(mIncognitoTabSupplier);
    }

    private void stubIncognitoModelForFullSave() {
        stubIncognitoModelForTracking();
        when(mIncognitoTabModel.iterator()).thenAnswer(inv -> Collections.emptyIterator());
    }

    @Test
    public void testConstructor_HasSessionStateCryptor_IncognitoObserver() {
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);

        verify(mIncognitoTabModel).addIncognitoObserver(any());
    }

    @Test
    public void testConstructor_NoSessionStateCryptor_NoIncognitoObserver() {
        createOrchestrator(/* hasSessionStateCryptor= */ false, /* isAuthoritative= */ true);

        verify(mIncognitoTabModel, never()).addIncognitoObserver(any());
    }

    @Test
    public void testRegularLifecycle_Authoritative_LoadedAndRestored() {
        stubRegularModelForTracking();
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);
        assertTrue(mOrchestrator.isSynchronizerPresent(/* incognito= */ false));

        // Synchronizer is initialized on restore finished.
        mOrchestrator.onRestoredForModel(/* incognito= */ false);
        assertTrue(mOrchestrator.isSynchronizerPresent(/* incognito= */ false));
    }

    @Test
    public void testAuthoritativeNormalRestore_OnRestoreFinishedAfterInitAndTrackGeneral() {
        stubRegularModelForTracking();
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);
        mOrchestrator.onRestoredForModel(/* incognito= */ false);

        verify(mRegularSynchronizer).saveStructureSnapshot(eq(true), any());
        verify(mRegularSynchronizer).consumeCollectionObserverFactory(any());
    }

    @Test
    public void testNonAuthoritativeOnRestoreFinished_SavesStructureSnapshot() {
        stubRegularModelForFullSave();
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ false);

        mOrchestrator.onRestoredForModel(/* incognito= */ false);

        verify(mRegularSynchronizer).saveStructureSnapshot(eq(true), any());
        assertTrue(mOrchestrator.isSynchronizerPresent(false));
    }

    @Test
    public void testIncognitoCipherLoadedBeforeAndAfterOnRestoreFinished() {
        stubRegularModelForFullSave();
        stubIncognitoModelForFullSave();
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.STANDARD);
        // Without SessionStateCryptor, incognito synchronizer is not created.
        createOrchestrator(/* hasSessionStateCryptor= */ false, /* isAuthoritative= */ false);

        mOrchestrator.onAuthoritativeStateLoaded();
        mOrchestrator.setLoadIncognitoTabsOnStart(true);

        mOrchestrator.onRestoredForModel(/* incognito= */ false);
        verify(mRegularSynchronizer).saveStructureSnapshot(eq(true), any());

        mOrchestrator.onRestoredForModel(/* incognito= */ true);
        verify(mIncognitoSynchronizer, never()).saveStructureSnapshot(anyBoolean(), any());

        // With SessionStateCryptor, incognito synchronizer is created and snapshot saved.
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ false);
        mOrchestrator.onAuthoritativeStateLoaded();
        mOrchestrator.setLoadIncognitoTabsOnStart(true);
        mOrchestrator.onRestoredForModel(/* incognito= */ true);
        verify(mIncognitoSynchronizer).saveStructureSnapshot(eq(true), any());
    }

    @Test
    public void testRestoreFinished_Authoritative_WithoutDataLoaded_StartsTracking() {
        stubRegularModelForFullSave();
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.EMPTY);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);

        // When restore finishes without prior onDataLoaded() (e.g. loadState() was skipped),
        // the regular model should still transition from START to TRACKING.
        mOrchestrator.onRestoreFinished();

        assertTrue(mOrchestrator.isSynchronizerPresent(/* incognito= */ false));
        verify(mRegularSynchronizer).saveStructureSnapshot(eq(true), any());
        verify(mRegularSynchronizer).consumeCollectionObserverFactory(any());
    }

    @Test
    public void testShadowStoreCatchUpLifecycle_simpleNoIncognito() {
        stubRegularModelForFullSave();
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ false);

        mOrchestrator.onAuthoritativeStateLoaded();
        mOrchestrator.setLoadIncognitoTabsOnStart(false);

        // Confirm not caught up yet.
        verify(mMigrationManager, never()).onShadowStoreCaughtUp();

        mOrchestrator.onRestoredForModel(/* incognito= */ false);

        ArgumentCaptor<Runnable> callbackCaptor = ArgumentCaptor.forClass(Runnable.class);
        verify(mRegularSynchronizer).saveStructureSnapshot(eq(true), callbackCaptor.capture());
        callbackCaptor.getValue().run();

        ShadowLooper.runUiThreadTasks();

        // Shadow store catching up complete.
        verify(mMigrationManager).onShadowStoreCaughtUp();
    }

    @Test
    public void testFullSaveAndInitTracking_BatchesSnapshotAndDefersCaughtUp() {
        stubRegularModelForTracking();
        ScopedStorageBatch outerBatch = mock(ScopedStorageBatch.class);
        ScopedStorageBatch innerBatch = mock(ScopedStorageBatch.class);
        when(mTabStateStorageService.createBatch()).thenReturn(outerBatch, innerBatch);

        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ false);
        mOrchestrator.onAuthoritativeStateLoaded();
        mOrchestrator.setLoadIncognitoTabsOnStart(false);

        MockTab tab = createTab(1, mProfile, /* hasParentCollection= */ true);
        TabStateAttributesRegistry.createAttributesForTab(
                tab, TabStateStore.class, TabCreationState.FROZEN_ON_RESTORE);
        when(mRegularTabModel.iterator())
                .thenAnswer(inv -> Collections.singletonList((Tab) tab).iterator());

        mOrchestrator.onRestoredForModel(/* incognito= */ false);

        ArgumentCaptor<Runnable> callbackCaptor = ArgumentCaptor.forClass(Runnable.class);
        InOrder inOrder =
                inOrder(mTabStateStorageService, outerBatch, innerBatch, mRegularSynchronizer);
        inOrder.verify(mTabStateStorageService, times(2)).createBatch();
        inOrder.verify(mTabStateStorageService).saveTabData(eq(tab));
        inOrder.verify(innerBatch).close();
        inOrder.verify(mRegularSynchronizer)
                .saveStructureSnapshot(eq(true), callbackCaptor.capture());
        inOrder.verify(mRegularSynchronizer).flushPendingStructureSnapshot();
        inOrder.verify(outerBatch).close();

        verify(mMigrationManager, never()).onShadowStoreCaughtUp();

        callbackCaptor.getValue().run();
        ShadowLooper.runUiThreadTasks();
        verify(mMigrationManager).onShadowStoreCaughtUp();
    }

    @Test
    public void testShadowStoreCatchUpLifecycle_withIncognitoLoad() {
        stubRegularModelForFullSave();
        stubIncognitoModelForFullSave();
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.STANDARD);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ false);

        mOrchestrator.onAuthoritativeStateLoaded();
        mOrchestrator.setLoadIncognitoTabsOnStart(true);

        // Caught up blocked because Regular, Incognito models are not caught up.
        verify(mMigrationManager, never()).onShadowStoreCaughtUp();

        // Caught up Regular.
        mOrchestrator.onRestoredForModel(/* incognito= */ false);
        ArgumentCaptor<Runnable> regularCallbackCaptor = ArgumentCaptor.forClass(Runnable.class);
        verify(mRegularSynchronizer)
                .saveStructureSnapshot(eq(true), regularCallbackCaptor.capture());
        regularCallbackCaptor.getValue().run();
        ShadowLooper.runUiThreadTasks();

        verify(mMigrationManager, never()).onShadowStoreCaughtUp();

        // Caught up Incognito.
        mOrchestrator.onRestoredForModel(/* incognito= */ true);
        ArgumentCaptor<Runnable> incognitoCallbackCaptor = ArgumentCaptor.forClass(Runnable.class);
        verify(mIncognitoSynchronizer)
                .saveStructureSnapshot(eq(true), incognitoCallbackCaptor.capture());
        incognitoCallbackCaptor.getValue().run();
        ShadowLooper.runUiThreadTasks();

        // Now both models caught up.
        verify(mMigrationManager).onShadowStoreCaughtUp();
    }

    @Test
    public void testShadowStoreCatchUpLifecycle_incognitoNullProfile() {
        stubRegularModelForFullSave();
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ false);

        mOrchestrator.onAuthoritativeStateLoaded();
        mOrchestrator.setLoadIncognitoTabsOnStart(true);

        // Caught up Regular.
        mOrchestrator.onRestoredForModel(/* incognito= */ false);
        ArgumentCaptor<Runnable> regularCallbackCaptor = ArgumentCaptor.forClass(Runnable.class);
        verify(mRegularSynchronizer)
                .saveStructureSnapshot(eq(true), regularCallbackCaptor.capture());
        regularCallbackCaptor.getValue().run();
        ShadowLooper.runUiThreadTasks();

        verify(mMigrationManager, never()).onShadowStoreCaughtUp();

        // Incognito model has null profile (e.g. EmptyTabModel in headless).
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.STANDARD);
        when(mIncognitoTabModel.getProfile()).thenReturn(null);

        mOrchestrator.onRestoredForModel(/* incognito= */ true);

        // Should mark incognito caught up immediately without calling saveStructureSnapshot.
        verify(mIncognitoSynchronizer, never()).saveStructureSnapshot(anyBoolean(), any());
        verify(mMigrationManager).onShadowStoreCaughtUp();
    }

    @Test
    public void testShadowStoreCatchUpLifecycle_emptyRegularModel() {
        stubIncognitoModelForFullSave();
        when(mRegularTabModel.getTabModelType()).thenReturn(TabModelType.EMPTY);
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.STANDARD);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ false);

        mOrchestrator.onAuthoritativeStateLoaded();
        mOrchestrator.setLoadIncognitoTabsOnStart(true);

        verify(mMigrationManager, never()).onShadowStoreCaughtUp();

        mOrchestrator.onRestoredForModel(/* incognito= */ false);
        verify(mRegularSynchronizer, never()).saveStructureSnapshot(anyBoolean(), any());
        verify(mMigrationManager, never()).onShadowStoreCaughtUp();

        mOrchestrator.onRestoredForModel(/* incognito= */ true);
        ArgumentCaptor<Runnable> incognitoCallbackCaptor = ArgumentCaptor.forClass(Runnable.class);
        verify(mIncognitoSynchronizer)
                .saveStructureSnapshot(eq(true), incognitoCallbackCaptor.capture());
        incognitoCallbackCaptor.getValue().run();
        ShadowLooper.runUiThreadTasks();

        verify(mMigrationManager).onShadowStoreCaughtUp();
    }

    @Test
    public void testIncognitoLifecycle_OnModelCreated() {
        when(mRegularTabModel.getProfile()).thenReturn(mProfile);
        stubIncognitoModelForTracking();
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.EMPTY);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);

        verify(mIncognitoTabModel).addIncognitoObserver(mIncognitoObserverCaptor.capture());
        IncognitoTabModelObserver observer = mIncognitoObserverCaptor.getValue();

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ true);

        observer.onIncognitoModelCreated();

        assertTrue(mOrchestrator.isSynchronizerPresent(/* incognito= */ true));
    }

    @Test
    public void testIncognitoLifecycle_DidBecomeEmptyResetsSynchronizer() {
        when(mRegularTabModel.getProfile()).thenReturn(mProfile);
        stubIncognitoModelForTracking();
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.EMPTY);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);

        verify(mIncognitoTabModel).addIncognitoObserver(mIncognitoObserverCaptor.capture());
        IncognitoTabModelObserver observer = mIncognitoObserverCaptor.getValue();

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ true);

        observer.onIncognitoModelCreated();
        assertTrue(mOrchestrator.isSynchronizerPresent(/* incognito= */ true));

        observer.didBecomeEmpty();
        assertFalse(mOrchestrator.isSynchronizerPresent(/* incognito= */ true));
        verify(mActiveTabCache).clearActiveTab(true);
    }

    @Test
    public void testRestoreCancelled() {
        when(mIncognitoTabModel.getProfile()).thenReturn(mProfile);
        when(mIncognitoTabModel.getTabStripCollection()).thenReturn(mIncognitoTabStripCollection);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);

        mOrchestrator.setLoadIncognitoTabsOnStart(true);
        mOrchestrator.onRestoreCancelled();

        verify(mIncognitoSynchronizer).cancelRestore();
    }

    @Test
    public void testSaveTab_RegularTab() {
        stubRegularModelForTracking();
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);
        mOrchestrator.onRestoredForModel(/* incognito= */ false);

        MockTab tab = new MockTab(1, mProfile);
        TabStateAttributesRegistry.createAttributesForTab(
                tab, TabStateStore.class, TabCreationState.FROZEN_FOR_LAZY_LOAD);

        mRegularTabSupplier.set(tab);
        mOrchestrator.saveTab(tab);

        verify(mTabStateStorageService).saveTabData(eq(tab));
        verify(mActiveTabCache).saveActiveTab(tab);
    }

    @Test
    public void testSaveTab_ModelNotCreated() {
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);

        Profile incognitoProfile = mock(Profile.class);
        when(incognitoProfile.isOffTheRecord()).thenReturn(true);
        MockTab tab = new MockTab(1, incognitoProfile);

        mOrchestrator.saveTab(tab);

        verify(mTabStateStorageService, never()).saveTabData(any());
        verify(mActiveTabCache, never()).saveActiveTab(any());
    }

    @Test
    public void testSaveTab_ClearsDirtinessWhenDirty() {
        stubRegularModelForTracking();
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);
        mOrchestrator.onRestoredForModel(/* incognito= */ false);

        MockTab tab = new MockTab(1, mProfile);
        TabStateAttributesRegistry.createAttributesForTab(
                tab, TabStateStore.class, TabCreationState.FROZEN_FOR_LAZY_LOAD);
        TabStateAttributes attributes =
                TabStateAttributesRegistry.getAttributesFor(tab, TabStateStore.class);
        assertEquals(DirtinessState.DIRTY, attributes.getDirtinessState());

        mOrchestrator.saveTab(tab);

        verify(mTabStateStorageService).saveTabData(eq(tab));
        assertEquals(DirtinessState.CLEAN, attributes.getDirtinessState());
    }

    @Test
    public void testSaveTab_ClearsDirtinessWhenUntidyAndUrlEmpty() {
        stubRegularModelForTracking();
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);
        mOrchestrator.onRestoredForModel(/* incognito= */ false);

        MockTab tab = new MockTab(1, mProfile);
        tab.onLoadStarted(/* toDifferentDocument= */ true);
        TabStateAttributesRegistry.createAttributesForTab(
                tab, TabStateStore.class, TabCreationState.LIVE_IN_FOREGROUND);
        TabStateAttributes attributes =
                TabStateAttributesRegistry.getAttributesFor(tab, TabStateStore.class);
        TabStateAttributes.Observer observer = mock(TabStateAttributes.Observer.class);
        attributes.addObserver(observer);
        assertEquals(DirtinessState.UNTIDY, attributes.getDirtinessState());

        mOrchestrator.saveTab(tab);

        verify(mTabStateStorageService).saveTabData(eq(tab));
        assertEquals(DirtinessState.CLEAN, attributes.getDirtinessState());

        // Subsequent navigation to the first non-empty URL transitions CLEAN -> UNTIDY once.
        tab.setGurlOverrideForTesting(new GURL("https://www.example.com"));
        attributes.updateIsDirty(DirtinessState.UNTIDY);
        verify(observer).onTabStateDirtinessChanged(tab, DirtinessState.UNTIDY);
    }

    @Test
    public void testSaveTab_ClearsDirtinessWhenUntidyAndNotLoading() {
        stubRegularModelForTracking();
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);
        mOrchestrator.onRestoredForModel(/* incognito= */ false);

        MockTab tab = new MockTab(1, mProfile);
        tab.setGurlOverrideForTesting(new GURL("https://www.example.com"));
        tab.setCanGoBack(false);
        TabStateAttributesRegistry.createAttributesForTab(
                tab, TabStateStore.class, TabCreationState.LIVE_IN_FOREGROUND);
        TabStateAttributes attributes =
                TabStateAttributesRegistry.getAttributesFor(tab, TabStateStore.class);
        assertEquals(DirtinessState.UNTIDY, attributes.getDirtinessState());

        mOrchestrator.saveTab(tab);

        verify(mTabStateStorageService).saveTabData(eq(tab));
        assertEquals(DirtinessState.CLEAN, attributes.getDirtinessState());
    }

    @Test
    public void testSaveTab_ClearsDirtinessWhenUntidyAndCanGoBack() {
        stubRegularModelForTracking();
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);
        mOrchestrator.onRestoredForModel(/* incognito= */ false);

        MockTab tab = new MockTab(1, mProfile);
        tab.onLoadStarted(/* toDifferentDocument= */ true);
        tab.setGurlOverrideForTesting(new GURL("https://www.example.com"));
        tab.setCanGoBack(true);
        TabStateAttributesRegistry.createAttributesForTab(
                tab, TabStateStore.class, TabCreationState.LIVE_IN_FOREGROUND);
        TabStateAttributes attributes =
                TabStateAttributesRegistry.getAttributesFor(tab, TabStateStore.class);
        assertEquals(DirtinessState.UNTIDY, attributes.getDirtinessState());

        mOrchestrator.saveTab(tab);

        verify(mTabStateStorageService).saveTabData(eq(tab));
        assertEquals(DirtinessState.CLEAN, attributes.getDirtinessState());
    }

    @Test
    public void testSaveTab_PreservesDirtinessWhenUntidyAndUrlNonEmpty() {
        stubRegularModelForTracking();
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);
        mOrchestrator.onRestoredForModel(/* incognito= */ false);

        MockTab tab = new MockTab(1, mProfile);
        tab.onLoadStarted(/* toDifferentDocument= */ true);
        tab.setGurlOverrideForTesting(new GURL("https://www.example.com"));
        tab.setCanGoBack(false);
        TabStateAttributesRegistry.createAttributesForTab(
                tab, TabStateStore.class, TabCreationState.LIVE_IN_FOREGROUND);
        TabStateAttributes attributes =
                TabStateAttributesRegistry.getAttributesFor(tab, TabStateStore.class);
        TabStateAttributes.Observer observer = mock(TabStateAttributes.Observer.class);
        attributes.addObserver(observer);
        assertEquals(DirtinessState.UNTIDY, attributes.getDirtinessState());

        mOrchestrator.saveTab(tab);

        verify(mTabStateStorageService).saveTabData(eq(tab));
        assertEquals(DirtinessState.UNTIDY, attributes.getDirtinessState());

        // TabStateAttributes naturally deduplicates further UNTIDY signals while UNTIDY.
        attributes.updateIsDirty(DirtinessState.UNTIDY);
        verify(observer, never()).onTabStateDirtinessChanged(tab, DirtinessState.UNTIDY);
    }

    @Test
    public void testSaveStructureSnapshot_tabGroupColor() {
        stubRegularModelForTracking();
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);
        mOrchestrator.onRestoredForModel(/* incognito= */ false);

        verify(mRegularTabModel).addTabGroupObserver(mTabGroupObserverCaptor.capture());
        TabGroupObserver observer = mTabGroupObserverCaptor.getValue();

        TabGroupId groupId = TabGroupId.generateNew();
        observer.didChangeTabGroupColor(groupId, 0);

        verify(mRegularSynchronizer).saveStructureSnapshot(eq(false), any());
    }

    @Test
    public void testSaveStructureSnapshot_metadataChanges() {
        stubRegularModelForTracking();
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);
        mOrchestrator.onRestoredForModel(/* incognito= */ false);

        verify(mRegularTabModel).addTabGroupObserver(mTabGroupObserverCaptor.capture());
        TabGroupObserver observer = mTabGroupObserverCaptor.getValue();

        TabGroupId groupId = TabGroupId.generateNew();
        observer.didChangeTabGroupCollapsed(groupId, true, false);
        observer.didChangeTabGroupTitle(groupId, "New Title");

        // Verifies saveStructureSnapshot is called for collapsing and title changes.
        verify(mRegularSynchronizer, times(2)).saveStructureSnapshot(eq(false), any());
    }

    @Test
    public void testActiveTabChange_triggersSaveStructureSnapshot() {
        stubRegularModelForTracking();
        stubIncognitoModelForTracking();
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.STANDARD);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);
        mOrchestrator.onRestoredForModel(/* incognito= */ false);
        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ true);
        mOrchestrator.onRestoredForModel(/* incognito= */ true);

        MockTab regularTab = new MockTab(1, mProfile);
        mRegularTabSupplier.set(regularTab);
        verify(mRegularSynchronizer).saveStructureSnapshot(eq(false), any());

        MockTab incognitoTab = new MockTab(2, mProfile);
        mIncognitoTabSupplier.set(incognitoTab);
        verify(mIncognitoSynchronizer).saveStructureSnapshot(eq(false), any());
    }

    @Test
    public void testIncognitoCreated_BeforeDataLoaded_StartsOnDataLoaded() {
        // OTR model is already created at start.
        when(mRegularTabModel.getProfile()).thenReturn(mProfile);
        stubIncognitoModelForTracking();
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.STANDARD);

        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);
        mOrchestrator.setLoadIncognitoTabsOnStart(true);

        // Synchronizer manager is awaiting data load.
        assertFalse(mOrchestrator.isSynchronizerPresent(/* incognito= */ true));

        // OTR Restored data loads. Since model existed, tracking starts immediately.
        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ true);

        assertTrue(mOrchestrator.isSynchronizerPresent(/* incognito= */ true));
        verify(mIncognitoSynchronizer).consumeRestoreOrchestratorFactory(any());
        verify(mIncognitoSynchronizer, never()).consumeCollectionObserverFactory(any());
    }

    @Test
    public void testIncognitoCreated_BeforeDataLoaded_Pending() {
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);
        mOrchestrator.setLoadIncognitoTabsOnStart(true);

        verify(mIncognitoTabModel).addIncognitoObserver(mIncognitoObserverCaptor.capture());
        IncognitoTabModelObserver observer = mIncognitoObserverCaptor.getValue();

        // Emulate model created, but data has not loaded yet.
        observer.onIncognitoModelCreated();

        // Synchronizer should not start prematurely.
        assertFalse(mOrchestrator.isSynchronizerPresent(/* incognito= */ true));
    }

    @Test
    public void testIncognitoCreated_BeforeDataLoaded_StartsLater() {
        when(mRegularTabModel.getProfile()).thenReturn(mProfile);
        stubIncognitoModelForTracking();
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);
        mOrchestrator.setLoadIncognitoTabsOnStart(true);

        verify(mIncognitoTabModel).addIncognitoObserver(mIncognitoObserverCaptor.capture());
        IncognitoTabModelObserver observer = mIncognitoObserverCaptor.getValue();

        // Emulate model created, but data has not loaded yet.
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.STANDARD);
        observer.onIncognitoModelCreated();

        assertFalse(mOrchestrator.isSynchronizerPresent(/* incognito= */ true));

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ true);
        assertTrue(mOrchestrator.isSynchronizerPresent(/* incognito= */ true));

        verify(mIncognitoSynchronizer).consumeRestoreOrchestratorFactory(any());
        verify(mIncognitoSynchronizer, never()).consumeCollectionObserverFactory(any());
    }

    @Test
    public void testIncognitoRestored_NonAuthoritative_ModelAlreadyCreated() {
        stubIncognitoModelForFullSave();
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ false);
        mOrchestrator.setLoadIncognitoTabsOnStart(true);

        // Emulate standard active model created.
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.STANDARD);

        mOrchestrator.onDataLoaded(mock(StorageLoadedData.class), /* incognito= */ true);
        assertFalse(mOrchestrator.isSynchronizerPresent(/* incognito= */ true));

        // Standard restore completed.
        mOrchestrator.onRestoredForModel(/* incognito= */ true);

        verify(mIncognitoSynchronizer).saveStructureSnapshot(eq(true), any());
        assertTrue(mOrchestrator.isSynchronizerPresent(/* incognito= */ true));
        verify(mIncognitoSynchronizer).consumeCollectionObserverFactory(any());
        verify(mIncognitoSynchronizer, never()).consumeRestoreOrchestratorFactory(any());
    }

    @Test
    public void
            testIncognitoModelCreatedBeforeRestoreFinished_NonAuthoritative_DefersSaveStructureSnapshot() {
        stubRegularModelForFullSave();
        stubIncognitoModelForFullSave();
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ false);
        mOrchestrator.setLoadIncognitoTabsOnStart(false);

        verify(mIncognitoTabModel).addIncognitoObserver(mIncognitoObserverCaptor.capture());
        IncognitoTabModelObserver observer = mIncognitoObserverCaptor.getValue();

        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.STANDARD);
        observer.onIncognitoModelCreated();

        // Should not start tracking or save snapshot before onRestoreFinished (before shadow DB
        // raze).
        assertFalse(mOrchestrator.isSynchronizerPresent(/* incognito= */ true));
        verify(mIncognitoSynchronizer, never()).saveStructureSnapshot(anyBoolean(), any());

        // Once onRestoreFinished runs after DB raze, snapshot and tracking are initialized.
        mOrchestrator.onRestoreFinished();
        assertTrue(mOrchestrator.isSynchronizerPresent(/* incognito= */ true));
        verify(mIncognitoSynchronizer).saveStructureSnapshot(eq(true), any());
    }

    @Test
    public void
            testIncognitoModelCreatedAfterRestoreFinished_NonAuthoritative_TriggersSaveStructureSnapshot() {
        stubRegularModelForFullSave();
        stubIncognitoModelForFullSave();
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ false);
        mOrchestrator.onAuthoritativeStateLoaded();
        mOrchestrator.setLoadIncognitoTabsOnStart(true);

        verify(mIncognitoTabModel).addIncognitoObserver(mIncognitoObserverCaptor.capture());
        IncognitoTabModelObserver observer = mIncognitoObserverCaptor.getValue();

        // At onRestoreFinished time, incognito model is still EMPTY (not created).
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.EMPTY);
        mOrchestrator.onRestoreFinished();

        ArgumentCaptor<Runnable> regularCallbackCaptor = ArgumentCaptor.forClass(Runnable.class);
        verify(mRegularSynchronizer)
                .saveStructureSnapshot(eq(true), regularCallbackCaptor.capture());
        regularCallbackCaptor.getValue().run();
        ShadowLooper.runUiThreadTasks();

        verify(mMigrationManager, times(1)).onShadowStoreCaughtUp();
        assertFalse(mOrchestrator.isSynchronizerPresent(/* incognito= */ true));
        verify(mIncognitoSynchronizer, never()).saveStructureSnapshot(anyBoolean(), any());

        // Later in the session, user opens an incognito tab and model is created.
        observer.onIncognitoModelCreated();

        assertTrue(mOrchestrator.isSynchronizerPresent(/* incognito= */ true));
        ArgumentCaptor<Runnable> incognitoCallbackCaptor = ArgumentCaptor.forClass(Runnable.class);
        verify(mIncognitoSynchronizer)
                .saveStructureSnapshot(eq(true), incognitoCallbackCaptor.capture());
        incognitoCallbackCaptor.getValue().run();
        ShadowLooper.runUiThreadTasks();

        // onShadowStoreCaughtUp should not fire a second time.
        verify(mMigrationManager, times(1)).onShadowStoreCaughtUp();
    }

    @Test
    public void
            testIncognitoModelCreatedBeforeRegularSaveStructureSnapshotFinishes_NonAuthoritative_DefersCaughtUpUntilBothFinish() {
        stubRegularModelForFullSave();
        stubIncognitoModelForFullSave();
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ false);
        mOrchestrator.onAuthoritativeStateLoaded();
        mOrchestrator.setLoadIncognitoTabsOnStart(false);

        verify(mIncognitoTabModel).addIncognitoObserver(mIncognitoObserverCaptor.capture());
        IncognitoTabModelObserver observer = mIncognitoObserverCaptor.getValue();

        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.EMPTY);
        mOrchestrator.onRestoreFinished();

        ArgumentCaptor<Runnable> regularCallbackCaptor = ArgumentCaptor.forClass(Runnable.class);
        verify(mRegularSynchronizer)
                .saveStructureSnapshot(eq(true), regularCallbackCaptor.capture());

        // Incognito model is created while regular snapshot is still in flight.
        observer.onIncognitoModelCreated();

        ArgumentCaptor<Runnable> incognitoCallbackCaptor = ArgumentCaptor.forClass(Runnable.class);
        verify(mIncognitoSynchronizer)
                .saveStructureSnapshot(eq(true), incognitoCallbackCaptor.capture());

        // Completing regular snapshot alone must not fire onShadowStoreCaughtUp.
        regularCallbackCaptor.getValue().run();
        ShadowLooper.runUiThreadTasks();
        verify(mMigrationManager, never()).onShadowStoreCaughtUp();

        // Completing incognito snapshot now fires onShadowStoreCaughtUp once.
        incognitoCallbackCaptor.getValue().run();
        ShadowLooper.runUiThreadTasks();
        verify(mMigrationManager, times(1)).onShadowStoreCaughtUp();
    }

    @Test
    public void testClearTabStateDirtinessOnStartup() {
        stubRegularModelForTracking();
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ false);

        MockTab tab = createTab(1, mProfile, /* hasParentCollection= */ true);
        TabStateAttributesRegistry.createAttributesForTab(
                tab, TabStateStore.class, TabCreationState.FROZEN_FOR_LAZY_LOAD);
        TabStateAttributes attributes =
                TabStateAttributesRegistry.getAttributesFor(tab, TabStateStore.class);
        assertEquals(DirtinessState.DIRTY, attributes.getDirtinessState());

        when(mRegularTabModel.iterator())
                .thenAnswer(inv -> Collections.singletonList((Tab) tab).iterator());

        mOrchestrator.onRestoredForModel(/* incognito= */ false);

        verify(mRegularSynchronizer).saveStructureSnapshot(eq(true), any());
        verify(mTabStateStorageService).saveTabData(eq(tab));
        assertEquals(DirtinessState.CLEAN, attributes.getDirtinessState());
    }

    @Test
    public void testDestroy() {
        stubRegularModelForTracking();
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.EMPTY);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);
        mOrchestrator.onRestoredForModel(/* incognito= */ false);

        mOrchestrator.destroy();

        verify(mIncognitoTabModel).removeIncognitoObserver(any());
        verify(mRegularTabModel).removeTabGroupObserver(any());
        verify(mIncognitoSynchronizer, never()).destroy();
        verify(mRegularSynchronizer).destroy();
    }

    @Test
    public void testDestroy_WithIncognitoSynchronizerReady() {
        stubRegularModelForTracking();
        stubIncognitoModelForFullSave();
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.STANDARD);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);
        mOrchestrator.onRestoredForModel(/* incognito= */ false);

        verify(mIncognitoTabModel).addIncognitoObserver(mIncognitoObserverCaptor.capture());
        IncognitoTabModelObserver observer = mIncognitoObserverCaptor.getValue();
        observer.onIncognitoModelCreated();

        mOrchestrator.destroy();

        verify(mIncognitoSynchronizer).destroy();
        verify(mRegularSynchronizer).destroy();
    }

    @Test
    public void testReset_WhileRestoring_CancelsRestoreBeforeDestroyingSynchronizer() {
        stubRegularModelForTracking();
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.EMPTY);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);
        mOrchestrator.reset();

        InOrder inOrder = inOrder(mRegularSynchronizer);
        inOrder.verify(mRegularSynchronizer).cancelRestore();
        inOrder.verify(mRegularSynchronizer).destroy();
    }

    @Test
    public void testEmptyRegularModel() {
        when(mRegularTabModel.getProfile()).thenReturn(mProfile);
        stubIncognitoModelForTracking();
        when(mRegularTabModel.getTabModelType()).thenReturn(TabModelType.EMPTY);
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.STANDARD);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);

        verify(mRegularTabModel, never()).addTabGroupObserver(any());
        verify(mSynchronizerFactory, never()).build(any(), eq(mRegularTabStripCollection));

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);
        mOrchestrator.onRestoredForModel(/* incognito= */ false);
        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ true);
        mOrchestrator.onRestoredForModel(/* incognito= */ true);
        mOrchestrator.onRestoreFinished();

        assertFalse(mOrchestrator.isSynchronizerPresent(/* incognito= */ false));
        assertTrue(mOrchestrator.isSynchronizerPresent(/* incognito= */ true));

        mOrchestrator.destroy();
        verify(mRegularSynchronizer, never()).destroy();
        verify(mIncognitoSynchronizer).destroy();
    }

    @Test
    public void testEmptyRegularModel_ZeroLoadedTabs() {
        when(mRegularTabModel.getProfile()).thenReturn(mProfile);
        stubIncognitoModelForTracking();
        when(mRegularTabModel.getTabModelType()).thenReturn(TabModelType.EMPTY);
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.STANDARD);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);

        mOrchestrator.onDataLoaded(createLoadedData(0), /* incognito= */ false);
        mOrchestrator.onRestoredForModel(/* incognito= */ false);
        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ true);
        mOrchestrator.onRestoredForModel(/* incognito= */ true);
        mOrchestrator.onRestoreFinished();

        assertFalse(mOrchestrator.isSynchronizerPresent(/* incognito= */ false));
        assertTrue(mOrchestrator.isSynchronizerPresent(/* incognito= */ true));
        verify(mSynchronizerFactory, never()).build(any(), eq(mRegularTabStripCollection));
    }

    @Test
    public void testAuthoritativeRestore_ZeroLoadedTabs() {
        stubRegularModelForFullSave();
        stubIncognitoModelForFullSave();
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.STANDARD);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);
        mOrchestrator.setLoadIncognitoTabsOnStart(true);

        mOrchestrator.onDataLoaded(createLoadedData(0), /* incognito= */ false);
        assertFalse(mOrchestrator.isSynchronizerPresent(/* incognito= */ false));

        mOrchestrator.onRestoredForModel(/* incognito= */ false);
        mOrchestrator.onDataLoaded(createLoadedData(0), /* incognito= */ true);
        mOrchestrator.onRestoredForModel(/* incognito= */ true);

        assertTrue(mOrchestrator.isSynchronizerPresent(/* incognito= */ false));
        assertTrue(mOrchestrator.isSynchronizerPresent(/* incognito= */ true));
        verify(mRegularSynchronizer, never()).consumeRestoreOrchestratorFactory(any());
        verify(mRegularSynchronizer).saveStructureSnapshot(eq(true), any());
        verify(mRegularSynchronizer).consumeCollectionObserverFactory(any());
        verify(mIncognitoSynchronizer, never()).consumeRestoreOrchestratorFactory(any());
        verify(mIncognitoSynchronizer).saveStructureSnapshot(eq(true), any());
        verify(mIncognitoSynchronizer).consumeCollectionObserverFactory(any());
    }

    @Test
    public void testAuthoritativeRestore_LoadStateSkipped() {
        stubRegularModelForFullSave();
        stubIncognitoModelForFullSave();
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.STANDARD);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);
        mOrchestrator.setLoadIncognitoTabsOnStart(true);

        mOrchestrator.onRestoredForModel(/* incognito= */ false);
        mOrchestrator.onRestoredForModel(/* incognito= */ true);

        assertTrue(mOrchestrator.isSynchronizerPresent(/* incognito= */ false));
        assertTrue(mOrchestrator.isSynchronizerPresent(/* incognito= */ true));
        verify(mRegularSynchronizer, never()).consumeRestoreOrchestratorFactory(any());
        verify(mRegularSynchronizer).saveStructureSnapshot(eq(true), any());
        verify(mRegularSynchronizer).consumeCollectionObserverFactory(any());
        verify(mIncognitoSynchronizer, never()).consumeRestoreOrchestratorFactory(any());
        verify(mIncognitoSynchronizer).saveStructureSnapshot(eq(true), any());
        verify(mIncognitoSynchronizer).consumeCollectionObserverFactory(any());
    }

    @Test
    public void testEmptyRegularModel_CreatedLaterBeforeRestoreFinished() {
        stubRegularModelForFullSave();
        when(mRegularTabModel.getTabModelType()).thenReturn(TabModelType.EMPTY);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);

        when(mRegularTabModel.getTabModelType()).thenReturn(TabModelType.STANDARD);
        mOrchestrator.onRestoredForModel(/* incognito= */ false);

        assertTrue(mOrchestrator.isSynchronizerPresent(/* incognito= */ false));
        verify(mRegularSynchronizer).saveStructureSnapshot(eq(true), any());
        verify(mRegularSynchronizer).consumeCollectionObserverFactory(any());
    }

    @Test
    public void testEmptyRegularModel_DataLoadedBeforeModelCreated() {
        stubRegularModelForTracking();
        when(mRegularTabModel.getTabModelType()).thenReturn(TabModelType.EMPTY);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);

        assertFalse(mOrchestrator.isSynchronizerPresent(/* incognito= */ false));

        when(mRegularTabModel.getTabModelType()).thenReturn(TabModelType.STANDARD);
        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);

        assertTrue(mOrchestrator.isSynchronizerPresent(/* incognito= */ false));
        verify(mRegularSynchronizer).consumeRestoreOrchestratorFactory(any());
    }

    @Test
    public void testSaveStructureSnapshot_drainsDirtyTabs() {
        stubRegularModelForTracking();
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);
        MockTab tab = createTab(1, mProfile, /* hasParentCollection= */ true);
        TabStateAttributesRegistry.createAttributesForTab(
                tab, TabStateStore.class, TabCreationState.FROZEN_FOR_LAZY_LOAD);
        TabStateAttributes attributes =
                TabStateAttributesRegistry.getAttributesFor(tab, TabStateStore.class);
        assertEquals(DirtinessState.DIRTY, attributes.getDirtinessState());

        // Queue dirty tab before synchronizer is initialized.
        mOrchestrator.saveTab(tab);
        verify(mTabStateStorageService, never()).saveTabData(any());
        assertEquals(DirtinessState.DIRTY, attributes.getDirtinessState());

        // Load data to initialize the synchronizer.
        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);
        assertTrue(mOrchestrator.isSynchronizerPresent(/* incognito= */ false));

        Runnable callback = mock(Runnable.class);
        mOrchestrator.saveStructureSnapshot(
                /* incognito= */ false, /* clearUnusedNodes= */ true, callback);

        verify(mTabStateStorageService).saveTabData(eq(tab));
        assertEquals(DirtinessState.CLEAN, attributes.getDirtinessState());
        verify(mRegularSynchronizer).saveStructureSnapshot(eq(true), eq(callback));
    }

    @Test
    public void testRemoveTab_removesFromDirtyTabs() {
        stubRegularModelForTracking();
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);
        MockTab tab = createTab(1, mProfile, /* hasParentCollection= */ true);
        TabStateAttributesRegistry.createAttributesForTab(
                tab, TabStateStore.class, TabCreationState.FROZEN_FOR_LAZY_LOAD);

        mOrchestrator.saveTab(tab);
        mOrchestrator.removeTab(tab);

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);
        mOrchestrator.saveStructureSnapshot(
                /* incognito= */ false, /* clearUnusedNodes= */ true, () -> {});

        verify(mTabStateStorageService, never()).saveTabData(eq(tab));
    }

    @Test
    public void testDrainDirtyTabs_skipsDestroyedAndClosingTabs() {
        stubRegularModelForTracking();
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);

        MockTab closingTab = createTab(1, mProfile, /* hasParentCollection= */ true);
        TabStateAttributesRegistry.createAttributesForTab(
                closingTab, TabStateStore.class, TabCreationState.FROZEN_FOR_LAZY_LOAD);
        mOrchestrator.saveTab(closingTab);
        closingTab.setClosing(true);

        MockTab destroyedTab = createTab(2, mProfile, /* hasParentCollection= */ true);
        TabStateAttributesRegistry.createAttributesForTab(
                destroyedTab, TabStateStore.class, TabCreationState.FROZEN_FOR_LAZY_LOAD);
        mOrchestrator.saveTab(destroyedTab);
        destroyedTab.destroy();

        MockTab detachedTab = createTab(3, mProfile, /* hasParentCollection= */ false);
        TabStateAttributesRegistry.createAttributesForTab(
                detachedTab, TabStateStore.class, TabCreationState.FROZEN_FOR_LAZY_LOAD);
        mOrchestrator.saveTab(detachedTab);

        MockTab validTab = createTab(4, mProfile, /* hasParentCollection= */ true);
        TabStateAttributesRegistry.createAttributesForTab(
                validTab, TabStateStore.class, TabCreationState.FROZEN_FOR_LAZY_LOAD);
        mOrchestrator.saveTab(validTab);

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);
        mOrchestrator.saveStructureSnapshot(
                /* incognito= */ false, /* clearUnusedNodes= */ true, () -> {});

        verify(mTabStateStorageService).saveTabData(eq(validTab));
        verify(mTabStateStorageService, never()).saveTabData(eq(closingTab));
        verify(mTabStateStorageService, never()).saveTabData(eq(destroyedTab));
        verify(mTabStateStorageService, never()).saveTabData(eq(detachedTab));

        // Verify closingTab was evicted from dirty tabs and is not saved on subsequent drains.
        closingTab.setClosing(false);
        mOrchestrator.drainDirtyTabs(/* incognito= */ false);
        verify(mTabStateStorageService, never()).saveTabData(eq(closingTab));
    }

    @Test
    public void testDrainDirtyTabs_doesNothingWhenSynchronizerNotPresent() {
        stubRegularModelForTracking();
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);
        MockTab tab = createTab(1, mProfile, /* hasParentCollection= */ true);
        TabStateAttributesRegistry.createAttributesForTab(
                tab, TabStateStore.class, TabCreationState.FROZEN_FOR_LAZY_LOAD);

        mOrchestrator.saveTab(tab);
        mOrchestrator.drainDirtyTabs(/* incognito= */ false);

        verify(mTabStateStorageService, never()).saveTabData(any());

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);
        mOrchestrator.saveStructureSnapshot(
                /* incognito= */ false, /* clearUnusedNodes= */ true, () -> {});
        verify(mTabStateStorageService).saveTabData(eq(tab));
    }

    @Test
    public void
            testAuthoritativeRestore_InitializesRestoreOrchestratorBeforeTrackingAndSyncsActiveTab() {
        stubRegularModelForTracking();
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);
        MockTab activeTab = createTab(1, mProfile, /* hasParentCollection= */ true);
        mRegularTabSupplier.set(activeTab);

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);

        InOrder inOrder = inOrder(mRegularSynchronizer, mRegularTabModel, mActiveTabCache);
        inOrder.verify(mRegularSynchronizer).consumeRestoreOrchestratorFactory(any());
        inOrder.verify(mRegularTabModel).addTabGroupObserver(any());
        inOrder.verify(mActiveTabCache).startTracking(false);
        inOrder.verify(mRegularSynchronizer).saveStructureSnapshot(eq(false), any());

        mOrchestrator.onRestoredForModel(/* incognito= */ false);

        verify(mRegularSynchronizer).consumeCollectionObserverFactory(any());
        verify(mRegularSynchronizer).saveStructureSnapshot(eq(true), any());
        verify(mActiveTabCache, times(1)).startTracking(false);
        verify(mRegularTabModel, times(1)).addTabGroupObserver(any());
    }

    @Test
    public void testIncognitoAuthoritativeRestore_StartsTrackingOnModelCreated() {
        when(mRegularTabModel.getProfile()).thenReturn(mProfile);
        stubIncognitoModelForTracking();
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.EMPTY);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);
        mOrchestrator.setLoadIncognitoTabsOnStart(true);

        verify(mIncognitoTabModel).addIncognitoObserver(mIncognitoObserverCaptor.capture());
        IncognitoTabModelObserver observer = mIncognitoObserverCaptor.getValue();

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ true);
        verify(mActiveTabCache, never()).startTracking(true);
        verify(mIncognitoTabModel, never()).addTabGroupObserver(any());

        MockTab incognitoTab = createTab(2, mProfile, /* hasParentCollection= */ true);
        mIncognitoTabSupplier.set(incognitoTab);
        observer.onIncognitoModelCreated();

        InOrder inOrder = inOrder(mIncognitoSynchronizer, mIncognitoTabModel, mActiveTabCache);
        inOrder.verify(mIncognitoSynchronizer).consumeRestoreOrchestratorFactory(any());
        inOrder.verify(mIncognitoTabModel).addTabGroupObserver(any());
        inOrder.verify(mActiveTabCache).startTracking(true);
        inOrder.verify(mIncognitoSynchronizer).saveStructureSnapshot(eq(false), any());

        mOrchestrator.onRestoredForModel(/* incognito= */ true);

        verify(mIncognitoSynchronizer).consumeCollectionObserverFactory(any());
        verify(mIncognitoSynchronizer).saveStructureSnapshot(eq(true), any());
        verify(mActiveTabCache, times(1)).startTracking(true);
        verify(mIncognitoTabModel, times(1)).addTabGroupObserver(any());
    }

    @Test
    public void testIncognitoAuthoritativeRestore_ModelPendingWhenRestoreFinishes_ClearsCallback() {
        when(mRegularTabModel.getProfile()).thenReturn(mProfile);
        stubIncognitoModelForFullSave();
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.EMPTY);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);
        mOrchestrator.setLoadIncognitoTabsOnStart(true);

        verify(mIncognitoTabModel).addIncognitoObserver(mIncognitoObserverCaptor.capture());
        IncognitoTabModelObserver observer = mIncognitoObserverCaptor.getValue();

        // Data loads before incognito model is created (MODEL_PENDING), then restore finishes
        // without creating an incognito tab.
        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ true);
        mOrchestrator.onRestoredForModel(/* incognito= */ true);

        // Subsequent model creation must not invoke the stale restore orchestrator callback.
        observer.onIncognitoModelCreated();
        verify(mIncognitoSynchronizer, never()).consumeRestoreOrchestratorFactory(any());
        verify(mIncognitoSynchronizer).consumeCollectionObserverFactory(any());
    }

    @Test
    public void testOnCancelledForModel_Restoring_CallsCancelRestoreOnlyForCancelledModel() {
        stubRegularModelForTracking();
        stubIncognitoModelForTracking();
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.STANDARD);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);
        mOrchestrator.setLoadIncognitoTabsOnStart(true);

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);
        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ true);

        mOrchestrator.onCancelledForModel(/* incognito= */ true);

        verify(mIncognitoSynchronizer).cancelRestore();
        verify(mRegularSynchronizer, never()).cancelRestore();
    }

    @Test
    public void testOnCancelledForModel_ModelPending_ClearsPendingRestoreCallback() {
        when(mRegularTabModel.getProfile()).thenReturn(mProfile);
        stubIncognitoModelForFullSave();
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.EMPTY);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);
        mOrchestrator.setLoadIncognitoTabsOnStart(true);

        verify(mIncognitoTabModel).addIncognitoObserver(mIncognitoObserverCaptor.capture());
        IncognitoTabModelObserver observer = mIncognitoObserverCaptor.getValue();

        // Data finishes loading before incognito model is created (MODEL_PENDING).
        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ true);
        assertFalse(mOrchestrator.isSynchronizerPresent(/* incognito= */ true));

        mOrchestrator.onCancelledForModel(/* incognito= */ true);

        verify(mIncognitoSynchronizer, never()).cancelRestore();

        // Late model creation after cancellation must not invoke the stale callback and instead
        // initializes fresh collection tracking.
        observer.onIncognitoModelCreated();

        assertTrue(mOrchestrator.isSynchronizerPresent(/* incognito= */ true));
        verify(mIncognitoSynchronizer, never()).consumeRestoreOrchestratorFactory(any());
        verify(mIncognitoSynchronizer).consumeCollectionObserverFactory(any());
    }

    @Test
    public void testOnCancelledForModel_BothModelsThenOnRestoreCancelled_IsIdempotent() {
        stubRegularModelForTracking();
        stubIncognitoModelForTracking();
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.STANDARD);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);
        mOrchestrator.setLoadIncognitoTabsOnStart(true);

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);
        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ true);

        mOrchestrator.onCancelledForModel(/* incognito= */ true);
        mOrchestrator.onCancelledForModel(/* incognito= */ false);
        mOrchestrator.onRestoreCancelled();

        verify(mIncognitoSynchronizer, times(1)).cancelRestore();
        verify(mRegularSynchronizer, times(1)).cancelRestore();
    }

    @Test
    public void testOnCancelledForModel_AlreadyTracking_DoesNotCancelRestore() {
        stubRegularModelForTracking();
        when(mIncognitoTabModel.getProfile()).thenReturn(mProfile);
        when(mIncognitoTabModel.getTabStripCollection()).thenReturn(mIncognitoTabStripCollection);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);
        mOrchestrator.setLoadIncognitoTabsOnStart(true);

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);
        mOrchestrator.onRestoredForModel(/* incognito= */ false);

        clearInvocations(mRegularSynchronizer);
        mOrchestrator.onCancelledForModel(/* incognito= */ true);
        mOrchestrator.onRestoreCancelled();

        verify(mIncognitoSynchronizer).cancelRestore();
        verify(mRegularSynchronizer, never()).cancelRestore();
    }

    @Test
    public void testFlushPendingStructureSnapshot() {
        stubRegularModelForTracking();
        stubIncognitoModelForTracking();
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.STANDARD);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);
        mOrchestrator.setLoadIncognitoTabsOnStart(true);

        // No-op when synchronizers are not yet initialized.
        mOrchestrator.flushPendingStructureSnapshot(/* incognito= */ false);
        mOrchestrator.flushPendingStructureSnapshot(/* incognito= */ true);
        verify(mRegularSynchronizer, never()).flushPendingStructureSnapshot();
        verify(mIncognitoSynchronizer, never()).flushPendingStructureSnapshot();

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);
        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ true);

        mOrchestrator.flushPendingStructureSnapshot(/* incognito= */ false);
        mOrchestrator.flushPendingStructureSnapshot(/* incognito= */ true);

        verify(mRegularSynchronizer).flushPendingStructureSnapshot();
        verify(mIncognitoSynchronizer).flushPendingStructureSnapshot();
    }

    @Test
    public void testUnpersistedTabs_TracksUnrestorableAndFlushesOnceWhenRestorable() {
        stubRegularModelForTracking();
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);
        MockTab emptyTab = createTab(1, mProfile, /* hasParentCollection= */ true);
        MockTab contentTab = createTabWithUrl(2, new GURL("content://media/1"));
        MockTab ntpTab = createTabWithUrl(3, JUnitTestGURLs.NTP_URL);
        MockTab pinnedNtp = createTabWithUrl(4, JUnitTestGURLs.NTP_URL);
        MockTab groupedNtp = createTabWithUrl(5, JUnitTestGURLs.NTP_URL);
        MockTab directSaveTab = createTabWithUrl(6, JUnitTestGURLs.NTP_URL);
        MockTab backNtp = createTabWithUrl(7, JUnitTestGURLs.NTP_URL);
        backNtp.setCanGoBack(true);
        MockTab forwardNtp = createTabWithUrl(8, JUnitTestGURLs.NTP_URL);
        forwardNtp.setCanGoForward(true);
        MockTab alreadyPinnedNtp = createTabWithUrl(9, JUnitTestGURLs.NTP_URL);
        alreadyPinnedNtp.setIsPinned(true);
        MockTab alreadyGroupedNtp = createTabWithUrl(10, JUnitTestGURLs.NTP_URL);
        alreadyGroupedNtp.setTabGroupId(TabGroupId.generateNew());

        for (MockTab t :
                Arrays.asList(
                        emptyTab,
                        contentTab,
                        ntpTab,
                        pinnedNtp,
                        groupedNtp,
                        directSaveTab,
                        backNtp,
                        forwardNtp,
                        alreadyPinnedNtp,
                        alreadyGroupedNtp)) {
            mOrchestrator.onTabRegistered(t);
        }

        // Already-restorable NTPs at registration were not queued even after navigating away.
        for (MockTab t : Arrays.asList(backNtp, forwardNtp, alreadyPinnedNtp, alreadyGroupedNtp)) {
            t.setGurlOverrideForTesting(JUnitTestGURLs.EXAMPLE_URL);
        }
        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);
        mOrchestrator.drainDirtyTabs(/* incognito= */ false);
        verify(mTabStateStorageService, never()).createBatch();
        verify(mTabStateStorageService, never()).saveTabData(any());

        // Direct saveTab() with restorable state evicts the tab from unpersisted tracking.
        directSaveTab.setGurlOverrideForTesting(JUnitTestGURLs.EXAMPLE_URL);
        mOrchestrator.saveTab(directSaveTab);
        verify(mTabStateStorageService, times(1)).saveTabData(directSaveTab);
        clearInvocations(mTabStateStorageService);
        mOrchestrator.drainDirtyTabs(/* incognito= */ false);
        verify(mTabStateStorageService, never()).createBatch();
        verify(mTabStateStorageService, never()).saveTabData(any());

        mOrchestrator.onRestoredForModel(/* incognito= */ false);
        clearInvocations(mTabStateStorageService);

        // Active tab change triggers saveStructureSnapshot -> drainDirtyTabs.
        ntpTab.setGurlOverrideForTesting(JUnitTestGURLs.EXAMPLE_URL);
        pinnedNtp.setIsPinned(true);
        groupedNtp.setTabGroupId(TabGroupId.generateNew());
        mRegularTabSupplier.set(ntpTab);

        verify(mTabStateStorageService, times(1)).createBatch();
        verify(mTabStateStorageService, times(1)).saveTabData(ntpTab);
        verify(mTabStateStorageService, times(1)).saveTabData(pinnedNtp);
        verify(mTabStateStorageService, times(1)).saveTabData(groupedNtp);
        verify(mTabStateStorageService, times(3)).saveTabData(any());

        // Subsequent drain and returning to NTP after a restorable save do not re-save or re-queue.
        clearInvocations(mTabStateStorageService);
        mOrchestrator.drainDirtyTabs(/* incognito= */ false);
        verify(mTabStateStorageService, never()).createBatch();
        verify(mTabStateStorageService, never()).saveTabData(any());

        ntpTab.setGurlOverrideForTesting(JUnitTestGURLs.NTP_URL);
        mOrchestrator.saveTab(ntpTab);
        clearInvocations(mTabStateStorageService);
        ntpTab.setGurlOverrideForTesting(JUnitTestGURLs.URL_1);
        mOrchestrator.drainDirtyTabs(/* incognito= */ false);
        verify(mTabStateStorageService, never()).createBatch();
        verify(mTabStateStorageService, never()).saveTabData(any());
    }

    @Test
    public void testUnpersistedTabs_DeferredAndEvictedStates() {
        stubRegularModelForTracking();
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.EMPTY);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);
        MockTab restoringTab = createTabWithUrl(1, JUnitTestGURLs.NTP_URL);
        MockTab closingTab = createTabWithUrl(2, JUnitTestGURLs.NTP_URL);
        MockTab removedTab = createTabWithUrl(3, JUnitTestGURLs.NTP_URL);
        MockTab destroyedTab = createTabWithUrl(4, JUnitTestGURLs.NTP_URL);
        boolean[] detachedHasParent = {false};
        MockTab detachedTab =
                new MockTab(5, mProfile) {
                    @Override
                    public boolean hasParentCollection() {
                        return detachedHasParent[0];
                    }

                    @Override
                    public boolean isInitialized() {
                        return true;
                    }
                };
        detachedTab.setGurlOverrideForTesting(JUnitTestGURLs.NTP_URL);
        for (MockTab t :
                Arrays.asList(restoringTab, closingTab, removedTab, destroyedTab, detachedTab)) {
            mOrchestrator.onTabRegistered(t);
        }

        restoringTab.setIsBeingRestored(true);
        closingTab.setClosing(true);
        mOrchestrator.removeTab(removedTab);
        for (MockTab t :
                Arrays.asList(restoringTab, closingTab, removedTab, destroyedTab, detachedTab)) {
            t.setGurlOverrideForTesting(JUnitTestGURLs.EXAMPLE_URL);
        }
        destroyedTab.destroy();

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);
        mOrchestrator.drainDirtyTabs(/* incognito= */ false);
        verify(mTabStateStorageService, never()).createBatch();
        verify(mTabStateStorageService, never()).saveTabData(any());

        // Clearing deferred states flushes only restoring, closing (undo), and newly attached tabs.
        restoringTab.setIsBeingRestored(false);
        closingTab.setClosing(false);
        detachedHasParent[0] = true;
        mOrchestrator.drainDirtyTabs(/* incognito= */ false);
        verify(mTabStateStorageService).saveTabData(restoringTab);
        verify(mTabStateStorageService).saveTabData(closingTab);
        verify(mTabStateStorageService).saveTabData(detachedTab);
        verify(mTabStateStorageService, never()).saveTabData(removedTab);
        verify(mTabStateStorageService, never()).saveTabData(destroyedTab);

        // destroy() clears unpersisted tabs.
        clearInvocations(mTabStateStorageService);
        MockTab tabBeforeDestroy = createTabWithUrl(6, JUnitTestGURLs.NTP_URL);
        mOrchestrator.onTabRegistered(tabBeforeDestroy);
        mOrchestrator.destroy();
        tabBeforeDestroy.setGurlOverrideForTesting(JUnitTestGURLs.EXAMPLE_URL);
        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);
        mOrchestrator.drainDirtyTabs(/* incognito= */ false);
        verify(mTabStateStorageService, never()).saveTabData(tabBeforeDestroy);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.TAB_STATE_ATTRIBUTES_MARK_DIRTY_EAGERLY)
    public void testUnpersistedTabs_FlagDisabled_DoesNotTrack() {
        stubRegularModelForTracking();
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);
        MockTab tab = createTabWithUrl(1, JUnitTestGURLs.NTP_URL);

        mOrchestrator.onTabRegistered(tab);
        tab.setGurlOverrideForTesting(JUnitTestGURLs.EXAMPLE_URL);
        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);
        mOrchestrator.drainDirtyTabs(/* incognito= */ false);

        verify(mTabStateStorageService, never()).createBatch();
        verify(mTabStateStorageService, never()).saveTabData(any());
    }

    @Test
    public void testDestroy_BlocksInFlightFullSaveCallback() {
        stubRegularModelForFullSave();
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.EMPTY);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ false);

        mOrchestrator.onAuthoritativeStateLoaded();
        mOrchestrator.setLoadIncognitoTabsOnStart(false);
        mOrchestrator.onRestoredForModel(/* incognito= */ false);
        verify(mRegularSynchronizer).saveStructureSnapshot(eq(true), mRunnableCaptor.capture());
        Runnable inFlightCallback = mRunnableCaptor.getValue();
        clearInvocations(mMigrationManager);

        mOrchestrator.destroy();

        inFlightCallback.run();
        ShadowLooper.runUiThreadTasks();

        assertFalse(mOrchestrator.isModelCaughtUpForTesting(/* incognito= */ false));
        verify(mMigrationManager, never()).onShadowStoreCaughtUp();
    }

    @Test
    public void testDestroy_IsIdempotentAndBlocksPostDestroyLifecycle() {
        stubRegularModelForFullSave();
        stubIncognitoModelForFullSave();
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.STANDARD);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ false);

        mOrchestrator.onRestoreFinished();
        assertTrue(mOrchestrator.isSynchronizerPresent(/* incognito= */ false));
        assertTrue(mOrchestrator.isSynchronizerPresent(/* incognito= */ true));

        mOrchestrator.destroy();
        verify(mIncognitoTabModel, times(1)).removeIncognitoObserver(any());
        verify(mRegularTabModel, times(1)).removeTabGroupObserver(any());
        verify(mIncognitoTabModel, times(1)).removeTabGroupObserver(any());
        verify(mRegularSynchronizer, times(1)).destroy();
        verify(mIncognitoSynchronizer, times(1)).destroy();

        clearInvocations(
                mIncognitoTabModel,
                mRegularTabModel,
                mRegularSynchronizer,
                mIncognitoSynchronizer,
                mSynchronizerFactory,
                mActiveTabCache);

        mOrchestrator.destroy();
        verify(mIncognitoTabModel, never()).removeIncognitoObserver(any());
        verify(mRegularTabModel, never()).removeTabGroupObserver(any());
        verify(mIncognitoTabModel, never()).removeTabGroupObserver(any());
        verify(mRegularSynchronizer, never()).destroy();
        verify(mIncognitoSynchronizer, never()).destroy();
        verify(mActiveTabCache, never()).stopTracking(anyBoolean());

        mOrchestrator.onRestoredForModel(/* incognito= */ false);
        mOrchestrator.onRestoredForModel(/* incognito= */ true);
        ShadowLooper.runUiThreadTasks();

        assertFalse(mOrchestrator.isSynchronizerPresent(/* incognito= */ false));
        assertFalse(mOrchestrator.isSynchronizerPresent(/* incognito= */ true));
        verify(mSynchronizerFactory, never()).build(any(), any());
        verify(mRegularSynchronizer, never()).saveStructureSnapshot(anyBoolean(), any());
        verify(mIncognitoSynchronizer, never()).saveStructureSnapshot(anyBoolean(), any());
    }

    @Test
    public void testReset_RemovesTabGroupObserver() {
        stubRegularModelForTracking();
        stubIncognitoModelForTracking();
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.STANDARD);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);
        mOrchestrator.onRestoredForModel(/* incognito= */ false);
        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ true);
        mOrchestrator.onRestoredForModel(/* incognito= */ true);
        clearInvocations(
                mRegularSynchronizer, mIncognitoSynchronizer, mRegularTabModel, mIncognitoTabModel);

        mOrchestrator.reset();
        verify(mRegularSynchronizer, never()).cancelRestore();
        verify(mIncognitoSynchronizer, never()).cancelRestore();
        verify(mRegularSynchronizer).destroy();
        verify(mIncognitoSynchronizer).destroy();
        verify(mRegularTabModel).removeTabGroupObserver(any());
        verify(mIncognitoTabModel).removeTabGroupObserver(any());
    }

    @Test
    public void testShadowStoreCatchUpLifecycle_IncognitoDidBecomeEmptyDuringInFlightSave() {
        stubRegularModelForFullSave();
        stubIncognitoModelForFullSave();
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.STANDARD);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ false);

        verify(mIncognitoTabModel).addIncognitoObserver(mIncognitoObserverCaptor.capture());
        IncognitoTabModelObserver observer = mIncognitoObserverCaptor.getValue();

        mOrchestrator.onAuthoritativeStateLoaded();
        mOrchestrator.setLoadIncognitoTabsOnStart(true);
        mOrchestrator.onRestoreFinished();

        verify(mRegularSynchronizer).saveStructureSnapshot(eq(true), mRunnableCaptor.capture());
        Runnable regularCallback = mRunnableCaptor.getValue();
        verify(mIncognitoSynchronizer).saveStructureSnapshot(eq(true), mRunnableCaptor.capture());
        Runnable staleIncognitoCallback = mRunnableCaptor.getValue();

        regularCallback.run();
        ShadowLooper.runUiThreadTasks();
        verify(mMigrationManager, never()).onShadowStoreCaughtUp();

        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.EMPTY);
        observer.didBecomeEmpty();

        assertFalse(mOrchestrator.isSynchronizerPresent(/* incognito= */ true));
        verify(mMigrationManager, times(1)).onShadowStoreCaughtUp();

        staleIncognitoCallback.run();
        ShadowLooper.runUiThreadTasks();
        verify(mMigrationManager, times(1)).onShadowStoreCaughtUp();
    }

    @Test
    public void testShadowStoreCatchUpLifecycle_IncognitoDidBecomeEmptyThenReopened() {
        stubRegularModelForFullSave();
        stubIncognitoModelForFullSave();
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.STANDARD);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ false);

        verify(mIncognitoTabModel).addIncognitoObserver(mIncognitoObserverCaptor.capture());
        IncognitoTabModelObserver observer = mIncognitoObserverCaptor.getValue();

        mOrchestrator.onAuthoritativeStateLoaded();
        mOrchestrator.setLoadIncognitoTabsOnStart(true);
        mOrchestrator.onRestoreFinished();

        verify(mRegularSynchronizer).saveStructureSnapshot(eq(true), mRunnableCaptor.capture());
        Runnable regularCallback = mRunnableCaptor.getValue();
        verify(mIncognitoSynchronizer).saveStructureSnapshot(eq(true), mRunnableCaptor.capture());
        Runnable staleIncognitoCallback = mRunnableCaptor.getValue();

        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.EMPTY);
        observer.didBecomeEmpty();
        clearInvocations(mIncognitoSynchronizer);
        observer.onIncognitoModelCreated();

        verify(mIncognitoSynchronizer).saveStructureSnapshot(eq(true), mRunnableCaptor.capture());
        Runnable newIncognitoCallback = mRunnableCaptor.getValue();

        regularCallback.run();
        staleIncognitoCallback.run();
        ShadowLooper.runUiThreadTasks();
        verify(mMigrationManager, never()).onShadowStoreCaughtUp();

        newIncognitoCallback.run();
        ShadowLooper.runUiThreadTasks();
        verify(mMigrationManager, times(1)).onShadowStoreCaughtUp();
    }

    @Test
    public void testShadowStoreCatchUpLifecycle_IncognitoDidBecomeEmptyBeforeRestoreFinished() {
        when(mRegularTabModel.getTabModelType()).thenReturn(TabModelType.EMPTY);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ false);

        verify(mIncognitoTabModel).addIncognitoObserver(mIncognitoObserverCaptor.capture());
        IncognitoTabModelObserver observer = mIncognitoObserverCaptor.getValue();

        mOrchestrator.onAuthoritativeStateLoaded();
        mOrchestrator.setLoadIncognitoTabsOnStart(true);

        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.EMPTY);
        observer.didBecomeEmpty();
        verify(mMigrationManager, never()).onShadowStoreCaughtUp();

        mOrchestrator.onRestoreFinished();
        verify(mMigrationManager, times(1)).onShadowStoreCaughtUp();
    }

    @Test
    public void testReset_ClearsAuthoritativeStateLoaded() {
        stubRegularModelForFullSave();
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.EMPTY);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ false);

        mOrchestrator.onAuthoritativeStateLoaded();
        mOrchestrator.reset();
        clearInvocations(mMigrationManager, mRegularSynchronizer);

        mOrchestrator.setLoadIncognitoTabsOnStart(false);
        mOrchestrator.onRestoredForModel(/* incognito= */ false);
        verify(mRegularSynchronizer).saveStructureSnapshot(eq(true), mRunnableCaptor.capture());
        mRunnableCaptor.getValue().run();
        ShadowLooper.runUiThreadTasks();

        verify(mMigrationManager, never()).onShadowStoreCaughtUp();

        mOrchestrator.onAuthoritativeStateLoaded();
        verify(mMigrationManager, times(1)).onShadowStoreCaughtUp();
    }

    @Test
    public void testReset_ClearsAuthoritativeStateLoadedAndBlocksStaleShadowCatchUp() {
        stubRegularModelForFullSave();
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.EMPTY);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ false);

        mOrchestrator.onAuthoritativeStateLoaded();
        mOrchestrator.setLoadIncognitoTabsOnStart(false);
        mOrchestrator.onRestoredForModel(/* incognito= */ false);
        verify(mRegularSynchronizer).saveStructureSnapshot(eq(true), mRunnableCaptor.capture());
        Runnable staleInitialSaveCallback = mRunnableCaptor.getValue();

        mOrchestrator.reset();
        mOrchestrator.onAuthoritativeStateLoaded();
        mOrchestrator.setLoadIncognitoTabsOnStart(false);
        clearInvocations(mMigrationManager);

        staleInitialSaveCallback.run();
        ShadowLooper.runUiThreadTasks();
        verify(mMigrationManager, never()).onShadowStoreCaughtUp();
    }

    @Test
    public void testReset_NonOtrShadowStore_AllowsCatchUpAfterReset() {
        stubRegularModelForFullSave();
        createOrchestrator(/* hasSessionStateCryptor= */ false, /* isAuthoritative= */ false);

        mOrchestrator.setLoadIncognitoTabsOnStart(true);
        mOrchestrator.reset();
        clearInvocations(mMigrationManager, mRegularSynchronizer);

        mOrchestrator.onAuthoritativeStateLoaded();
        mOrchestrator.onRestoreFinished();
        verify(mRegularSynchronizer).saveStructureSnapshot(eq(true), mRunnableCaptor.capture());
        mRunnableCaptor.getValue().run();
        ShadowLooper.runUiThreadTasks();

        verify(mMigrationManager, times(1)).onShadowStoreCaughtUp();
    }

    @Test
    public void testOnDatabaseRecovered_IsNoOp() {
        stubRegularModelForTracking();
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);
        verify(mTabStateStorageService).addObserver(mStorageServiceObserverCaptor.capture());

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);
        mOrchestrator.onRestoredForModel(/* incognito= */ false);
        clearInvocations(
                mTabStateStorageService,
                mRegularSynchronizer,
                mSynchronizerFactory,
                mMigrationManager);

        mStorageServiceObserverCaptor.getValue().onDatabaseRecovered();

        verify(mRegularSynchronizer, never()).destroy();
        verify(mSynchronizerFactory, never()).build(any(), any());
        verify(mTabStateStorageService, never()).saveTabData(any());
        verify(mRegularSynchronizer, never()).saveStructureSnapshot(anyBoolean(), any());
        verify(mMigrationManager, never()).onShadowStoreCaughtUp();
        verify(mMigrationManager, never()).onShadowStoreRazed();
        verify(mMigrationManager, never()).onAllStoresRazed();
        verify(mMigrationManager, never()).onTabStateStorageRazed(anyBoolean());
    }

    @Test
    public void testOnDatabaseRazed_InTracking_Authoritative_ResavesOnce() {
        stubRegularModelForTracking();
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);
        verify(mTabStateStorageService).addObserver(mStorageServiceObserverCaptor.capture());

        MockTab tab = createTabWithUrl(1, JUnitTestGURLs.EXAMPLE_URL);
        TabStateAttributesRegistry.createAttributesForTab(
                tab, TabStateStore.class, TabCreationState.FROZEN_ON_RESTORE);
        when(mRegularTabModel.iterator())
                .thenAnswer(inv -> Collections.singletonList((Tab) tab).iterator());

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);
        mOrchestrator.onRestoredForModel(/* incognito= */ false);
        clearInvocations(
                mTabStateStorageService,
                mRegularSynchronizer,
                mSynchronizerFactory,
                mMigrationManager);

        mStorageServiceObserverCaptor.getValue().onDatabaseRazed();

        verify(mMigrationManager, never()).onShadowStoreCaughtUp();
        verify(mMigrationManager, never()).onShadowStoreRazed();
        verify(mMigrationManager, never()).onAllStoresRazed();
        verify(mMigrationManager).onTabStateStorageRazed(true);
        InOrder inOrder =
                inOrder(mRegularSynchronizer, mSynchronizerFactory, mTabStateStorageService);
        inOrder.verify(mRegularSynchronizer).destroy();
        inOrder.verify(mSynchronizerFactory).build(any(), eq(mRegularTabStripCollection));
        inOrder.verify(mRegularSynchronizer).consumeCollectionObserverFactory(any());
        inOrder.verify(mTabStateStorageService).saveTabData(tab);
        inOrder.verify(mRegularSynchronizer).saveStructureSnapshot(eq(true), any());
        inOrder.verify(mRegularSynchronizer).flushPendingStructureSnapshot();

        // A second raze in TRACKING must not trigger another resave loop.
        clearInvocations(
                mTabStateStorageService,
                mRegularSynchronizer,
                mSynchronizerFactory,
                mMigrationManager);
        mStorageServiceObserverCaptor.getValue().onDatabaseRazed();

        verify(mMigrationManager, never()).onShadowStoreCaughtUp();
        verify(mMigrationManager, never()).onShadowStoreRazed();
        verify(mMigrationManager, never()).onAllStoresRazed();
        verify(mMigrationManager).onTabStateStorageRazed(true);
        verify(mRegularSynchronizer, never()).destroy();
        verify(mSynchronizerFactory, never()).build(any(), any());
        verify(mTabStateStorageService, never()).saveTabData(any());
        verify(mRegularSynchronizer, never()).saveStructureSnapshot(anyBoolean(), any());
    }

    @Test
    public void testOnDatabaseRazed_InTracking_Incognito_ResavesOnce() {
        when(mRegularTabModel.getProfile()).thenReturn(mProfile);
        Profile incognitoProfile = mock(Profile.class);
        when(incognitoProfile.isOffTheRecord()).thenReturn(true);
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.STANDARD);
        when(mIncognitoTabModel.getProfile()).thenReturn(incognitoProfile);
        when(mIncognitoTabModel.getTabStripCollection()).thenReturn(mIncognitoTabStripCollection);
        when(mIncognitoTabModel.getCurrentTabSupplier()).thenReturn(mIncognitoTabSupplier);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);
        verify(mTabStateStorageService).addObserver(mStorageServiceObserverCaptor.capture());

        MockTab tab = createTab(1, incognitoProfile, /* hasParentCollection= */ true);
        tab.setGurlOverrideForTesting(JUnitTestGURLs.EXAMPLE_URL);
        TabStateAttributesRegistry.createAttributesForTab(
                tab, TabStateStore.class, TabCreationState.FROZEN_ON_RESTORE);
        when(mIncognitoTabModel.iterator())
                .thenAnswer(inv -> Collections.singletonList((Tab) tab).iterator());

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ true);
        mOrchestrator.onRestoredForModel(/* incognito= */ true);
        clearInvocations(
                mTabStateStorageService,
                mIncognitoSynchronizer,
                mSynchronizerFactory,
                mMigrationManager);

        mStorageServiceObserverCaptor.getValue().onDatabaseRazed();

        verify(mMigrationManager, never()).onShadowStoreCaughtUp();
        verify(mMigrationManager, never()).onShadowStoreRazed();
        verify(mMigrationManager, never()).onAllStoresRazed();
        verify(mMigrationManager).onTabStateStorageRazed(true);
        InOrder inOrder =
                inOrder(mIncognitoSynchronizer, mSynchronizerFactory, mTabStateStorageService);
        inOrder.verify(mIncognitoSynchronizer).destroy();
        inOrder.verify(mSynchronizerFactory).build(incognitoProfile, mIncognitoTabStripCollection);
        inOrder.verify(mIncognitoSynchronizer).consumeCollectionObserverFactory(any());
        inOrder.verify(mTabStateStorageService).saveTabData(tab);
        inOrder.verify(mIncognitoSynchronizer).saveStructureSnapshot(eq(true), any());
        inOrder.verify(mIncognitoSynchronizer).flushPendingStructureSnapshot();

        // A second raze in TRACKING must not trigger another resave loop.
        clearInvocations(
                mTabStateStorageService,
                mIncognitoSynchronizer,
                mSynchronizerFactory,
                mMigrationManager);
        mStorageServiceObserverCaptor.getValue().onDatabaseRazed();

        verify(mMigrationManager, never()).onShadowStoreCaughtUp();
        verify(mMigrationManager, never()).onShadowStoreRazed();
        verify(mMigrationManager, never()).onAllStoresRazed();
        verify(mMigrationManager).onTabStateStorageRazed(true);
        verify(mIncognitoSynchronizer, never()).destroy();
        verify(mSynchronizerFactory, never()).build(any(), any());
        verify(mTabStateStorageService, never()).saveTabData(any());
        verify(mIncognitoSynchronizer, never()).saveStructureSnapshot(anyBoolean(), any());
    }

    @Test
    public void testOnDatabaseRazed_InTracking_Shadow_ResavesAndBlocksMidSessionCatchUp() {
        stubRegularModelForTracking();
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ false);
        verify(mTabStateStorageService).addObserver(mStorageServiceObserverCaptor.capture());

        MockTab tab = createTabWithUrl(1, JUnitTestGURLs.EXAMPLE_URL);
        TabStateAttributesRegistry.createAttributesForTab(
                tab, TabStateStore.class, TabCreationState.FROZEN_ON_RESTORE);
        when(mRegularTabModel.iterator())
                .thenAnswer(inv -> Collections.singletonList((Tab) tab).iterator());

        mOrchestrator.onAuthoritativeStateLoaded();
        mOrchestrator.setLoadIncognitoTabsOnStart(false);
        mOrchestrator.onRestoredForModel(/* incognito= */ false);
        verify(mRegularSynchronizer).saveStructureSnapshot(eq(true), mRunnableCaptor.capture());
        Runnable initialSaveCallback = mRunnableCaptor.getValue();

        clearInvocations(
                mTabStateStorageService,
                mRegularSynchronizer,
                mSynchronizerFactory,
                mMigrationManager);

        ArgumentCaptor<Runnable> resaveCallbackCaptor = ArgumentCaptor.forClass(Runnable.class);
        mStorageServiceObserverCaptor.getValue().onDatabaseRazed();

        InOrder inOrder =
                inOrder(mRegularSynchronizer, mSynchronizerFactory, mTabStateStorageService);
        inOrder.verify(mRegularSynchronizer).destroy();
        inOrder.verify(mSynchronizerFactory).build(any(), eq(mRegularTabStripCollection));
        inOrder.verify(mTabStateStorageService).saveTabData(tab);
        inOrder.verify(mRegularSynchronizer)
                .saveStructureSnapshot(eq(true), resaveCallbackCaptor.capture());
        inOrder.verify(mRegularSynchronizer).flushPendingStructureSnapshot();

        // Neither the earlier in-flight initial save callback nor the best-effort resave callback
        // may promote the razed shadow store mid-session.
        initialSaveCallback.run();
        resaveCallbackCaptor.getValue().run();
        ShadowLooper.runUiThreadTasks();
        verify(mMigrationManager, never()).onShadowStoreCaughtUp();
        verify(mMigrationManager, never()).onShadowStoreRazed();
        verify(mMigrationManager, never()).onAllStoresRazed();
        verify(mMigrationManager).onTabStateStorageRazed(false);

        // A second raze in shadow mode still reconciles with isAuthoritative=false without
        // resaving.
        clearInvocations(
                mTabStateStorageService,
                mRegularSynchronizer,
                mSynchronizerFactory,
                mMigrationManager);
        mStorageServiceObserverCaptor.getValue().onDatabaseRazed();
        verify(mMigrationManager).onTabStateStorageRazed(false);
        verify(mMigrationManager, never()).onShadowStoreCaughtUp();
        verify(mRegularSynchronizer, never()).destroy();
        verify(mSynchronizerFactory, never()).build(any(), any());
        verify(mTabStateStorageService, never()).saveTabData(any());
    }

    @Test
    public void testOnDatabaseRazed_InStartAndModelPending_ReconcilesMigrationWithoutResave() {
        when(mRegularTabModel.getProfile()).thenReturn(mProfile);
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.EMPTY);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);
        verify(mTabStateStorageService).addObserver(mStorageServiceObserverCaptor.capture());

        // START state: reconciles migration state without resaving.
        mStorageServiceObserverCaptor.getValue().onDatabaseRazed();
        verify(mMigrationManager, never()).onShadowStoreCaughtUp();
        verify(mMigrationManager, never()).onShadowStoreRazed();
        verify(mMigrationManager, never()).onAllStoresRazed();
        verify(mMigrationManager).onTabStateStorageRazed(true);
        verify(mRegularSynchronizer, never()).destroy();
        verify(mTabStateStorageService, never()).saveTabData(any());

        // MODEL_PENDING state: reconciles migration state without resaving.
        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ true);
        clearInvocations(mIncognitoSynchronizer, mSynchronizerFactory, mMigrationManager);
        mStorageServiceObserverCaptor.getValue().onDatabaseRazed();
        verify(mMigrationManager, never()).onShadowStoreCaughtUp();
        verify(mMigrationManager, never()).onShadowStoreRazed();
        verify(mMigrationManager, never()).onAllStoresRazed();
        verify(mMigrationManager).onTabStateStorageRazed(true);
        verify(mIncognitoSynchronizer, never()).destroy();
        verify(mSynchronizerFactory, never()).build(any(), any());
        verify(mTabStateStorageService, never()).saveTabData(any());
    }

    @Test
    public void testOnDatabaseRazed_InRestoring_DefersFullSaveUntilRestoreFinishes() {
        stubRegularModelForTracking();
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);
        verify(mTabStateStorageService).addObserver(mStorageServiceObserverCaptor.capture());

        MockTab regularTab = createTabWithUrl(1, JUnitTestGURLs.EXAMPLE_URL);
        TabStateAttributesRegistry.createAttributesForTab(
                regularTab, TabStateStore.class, TabCreationState.FROZEN_ON_RESTORE);
        when(mRegularTabModel.iterator())
                .thenAnswer(inv -> Collections.singletonList((Tab) regularTab).iterator());

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);
        clearInvocations(
                mRegularSynchronizer,
                mSynchronizerFactory,
                mTabStateStorageService,
                mMigrationManager);

        // In RESTORING: does not interrupt restore.
        mStorageServiceObserverCaptor.getValue().onDatabaseRazed();
        verify(mMigrationManager, never()).onShadowStoreCaughtUp();
        verify(mMigrationManager, never()).onShadowStoreRazed();
        verify(mMigrationManager, never()).onAllStoresRazed();
        verify(mMigrationManager).onTabStateStorageRazed(true);
        verify(mRegularSynchronizer, never()).destroy();
        verify(mRegularSynchronizer, never()).saveStructureSnapshot(eq(true), any());

        // Finishing restore enters TRACKING and performs the single full resave.
        mOrchestrator.onRestoredForModel(/* incognito= */ false);
        InOrder inOrder =
                inOrder(mRegularSynchronizer, mSynchronizerFactory, mTabStateStorageService);
        inOrder.verify(mRegularSynchronizer).destroy();
        inOrder.verify(mSynchronizerFactory).build(any(), eq(mRegularTabStripCollection));
        inOrder.verify(mRegularSynchronizer).consumeCollectionObserverFactory(any());
        inOrder.verify(mTabStateStorageService).saveTabData(regularTab);
        inOrder.verify(mRegularSynchronizer).saveStructureSnapshot(eq(true), any());
        inOrder.verify(mRegularSynchronizer).flushPendingStructureSnapshot();

        // A subsequent raze in TRACKING must not loop since the post-raze resave already ran.
        clearInvocations(
                mRegularSynchronizer,
                mSynchronizerFactory,
                mTabStateStorageService,
                mMigrationManager);
        mStorageServiceObserverCaptor.getValue().onDatabaseRazed();
        verify(mMigrationManager).onTabStateStorageRazed(true);
        verify(mRegularSynchronizer, never()).destroy();
        verify(mSynchronizerFactory, never()).build(any(), any());
        verify(mTabStateStorageService, never()).saveTabData(any());
    }

    @Test
    public void testOnDatabaseRazed_ProfileNull_KeepsTrackingIntact() {
        stubRegularModelForTracking();
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);
        verify(mTabStateStorageService).addObserver(mStorageServiceObserverCaptor.capture());

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);
        mOrchestrator.onRestoredForModel(/* incognito= */ false);
        assertTrue(mOrchestrator.isSynchronizerPresent(/* incognito= */ false));
        clearInvocations(
                mTabStateStorageService,
                mRegularSynchronizer,
                mSynchronizerFactory,
                mMigrationManager);

        when(mRegularTabModel.getProfile()).thenReturn(null);
        mStorageServiceObserverCaptor.getValue().onDatabaseRazed();

        verify(mMigrationManager, never()).onShadowStoreCaughtUp();
        verify(mMigrationManager, never()).onShadowStoreRazed();
        verify(mMigrationManager, never()).onAllStoresRazed();
        verify(mMigrationManager).onTabStateStorageRazed(true);
        verify(mRegularSynchronizer, never()).destroy();
        verify(mSynchronizerFactory, never()).build(any(), any());
        assertTrue(mOrchestrator.isSynchronizerPresent(/* incognito= */ false));

        // Once profile is available again, TRACKING still performs its single best-effort resave.
        when(mRegularTabModel.getProfile()).thenReturn(mProfile);
        when(mRegularTabModel.iterator()).thenAnswer(inv -> Collections.emptyIterator());
        clearInvocations(mMigrationManager);
        mStorageServiceObserverCaptor.getValue().onDatabaseRazed();
        verify(mMigrationManager).onTabStateStorageRazed(true);
        verify(mRegularSynchronizer, times(1)).destroy();
        verify(mSynchronizerFactory, times(1)).build(any(), eq(mRegularTabStripCollection));
    }

    @Test
    public void testOnDatabaseRazed_AfterDestroy_Ignored() {
        stubRegularModelForFullSave();
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.EMPTY);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ false);
        verify(mTabStateStorageService).addObserver(mStorageServiceObserverCaptor.capture());

        mOrchestrator.onAuthoritativeStateLoaded();
        mOrchestrator.setLoadIncognitoTabsOnStart(false);
        mOrchestrator.onRestoredForModel(/* incognito= */ false);
        verify(mRegularSynchronizer).saveStructureSnapshot(eq(true), mRunnableCaptor.capture());
        Runnable inFlightCallback = mRunnableCaptor.getValue();
        clearInvocations(mRegularSynchronizer, mSynchronizerFactory, mMigrationManager);

        mOrchestrator.destroy();
        verify(mTabStateStorageService).removeObserver(mStorageServiceObserverCaptor.getValue());

        mStorageServiceObserverCaptor.getValue().onDatabaseRazed();
        inFlightCallback.run();
        ShadowLooper.runUiThreadTasks();

        verify(mMigrationManager, never()).onShadowStoreCaughtUp();
        verify(mMigrationManager, never()).onShadowStoreRazed();
        verify(mMigrationManager, never()).onAllStoresRazed();
        verify(mMigrationManager, never()).onTabStateStorageRazed(anyBoolean());
        verify(mSynchronizerFactory, never()).build(any(), any());
        verify(mRegularSynchronizer, never()).saveStructureSnapshot(anyBoolean(), any());
    }

    @Test
    public void testReset_PreventsResaveOnDatabaseRazed() {
        stubRegularModelForTracking();
        stubIncognitoModelForTracking();
        when(mIncognitoTabModel.getTabModelType()).thenReturn(TabModelType.STANDARD);
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);
        verify(mTabStateStorageService).addObserver(mStorageServiceObserverCaptor.capture());

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);
        mOrchestrator.onRestoredForModel(/* incognito= */ false);
        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ true);
        mOrchestrator.onRestoredForModel(/* incognito= */ true);

        mOrchestrator.reset();
        clearInvocations(
                mTabStateStorageService,
                mRegularSynchronizer,
                mIncognitoSynchronizer,
                mSynchronizerFactory,
                mMigrationManager);

        mStorageServiceObserverCaptor.getValue().onDatabaseRazed();
        verify(mMigrationManager).onTabStateStorageRazed(true);
        verify(mSynchronizerFactory, never()).build(any(), any());
        verify(mTabStateStorageService, never()).saveTabData(any());
        verify(mRegularSynchronizer, never()).saveStructureSnapshot(anyBoolean(), any());
        verify(mIncognitoSynchronizer, never()).saveStructureSnapshot(anyBoolean(), any());
    }

    @Test
    public void testOnDatabaseRazed_PreservesUnpersistedTabsAcrossResave() {
        stubRegularModelForFullSave();
        createOrchestrator(/* hasSessionStateCryptor= */ true, /* isAuthoritative= */ true);
        verify(mTabStateStorageService).addObserver(mStorageServiceObserverCaptor.capture());

        mOrchestrator.onDataLoaded(createLoadedData(1), /* incognito= */ false);
        mOrchestrator.onRestoredForModel(/* incognito= */ false);

        MockTab ntpTab = createTabWithUrl(1, JUnitTestGURLs.NTP_URL);
        mOrchestrator.onTabRegistered(ntpTab);
        clearInvocations(mTabStateStorageService);

        mStorageServiceObserverCaptor.getValue().onDatabaseRazed();
        verify(mMigrationManager).onTabStateStorageRazed(true);
        verify(mTabStateStorageService, never()).saveTabData(ntpTab);
        clearInvocations(mTabStateStorageService);

        ntpTab.setGurlOverrideForTesting(JUnitTestGURLs.EXAMPLE_URL);
        mOrchestrator.drainDirtyTabs(/* incognito= */ false);
        verify(mTabStateStorageService, times(1)).saveTabData(ntpTab);
    }

    private MockTab createTabWithUrl(int id, GURL url) {
        MockTab tab = createTab(id, mProfile, /* hasParentCollection= */ true);
        tab.setGurlOverrideForTesting(url);
        return tab;
    }

    private MockTab createTab(int id, Profile profile, boolean hasParentCollection) {
        return new MockTab(id, profile) {
            @Override
            public boolean hasParentCollection() {
                return hasParentCollection;
            }

            @Override
            public boolean isInitialized() {
                return true;
            }
        };
    }
}
