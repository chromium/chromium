// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.tabmodel;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.TriState;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Feature;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutHelperManager.TabModelStartupInfo;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorBase;
import org.chromium.chrome.browser.tabmodel.TabPersistencePolicy;
import org.chromium.chrome.browser.tabmodel.TabPersistentStore;
import org.chromium.chrome.browser.tabmodel.TabPersistentStore.TabPersistentStoreObserver;

/** Tests for {@link TabModelOrchestrator} */
@RunWith(BaseRobolectricTestRunner.class)
public class TabModelOrchestratorUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private TabModel mMockTabModel;
    @Mock private TabModelSelectorBase mMockTabModelSelectorBase;
    @Mock private TabPersistentStore mMockTabPersistentStore;
    @Mock private TabPersistentStore mMockShadowPersistentStore;
    @Mock private TabPersistencePolicy mTabPersistencePolicy;

    private final SettableMonotonicObservableSupplier<TabModelStartupInfo>
            mTabModelStartupInfoSupplier = ObservableSuppliers.createMonotonic();
    private TabModelOrchestrator mTabModelOrchestrator;
    private ArgumentCaptor<TabPersistentStoreObserver> mObserverCaptor;

    @Before
    public void setUp() {
        mTabModelOrchestrator = new TabModelOrchestrator();
        mTabModelOrchestrator.initForTesting(
                mMockTabModelSelectorBase,
                mMockTabPersistentStore,
                mTabPersistencePolicy,
                mMockShadowPersistentStore);

        mObserverCaptor = ArgumentCaptor.forClass(TabPersistentStoreObserver.class);
        mTabModelOrchestrator.wireSelectorAndStore();
        mTabModelOrchestrator.setStartupInfoObservableSupplier(mTabModelStartupInfoSupplier);
        verify(mMockTabPersistentStore).addObserver(mObserverCaptor.capture());
    }

    @Test
    @Feature({"TabStripPerformance"})
    public void testTabModelStartupInfo() {
        // Send test tab model info.
        int numIncognitoTabs = 2;
        int numStandardTabs = 3;
        int incognitoIndex = 1;
        int standardIndex = 2;
        boolean fromMerge = false;
        readTabState(numStandardTabs, numIncognitoTabs, standardIndex, incognitoIndex, fromMerge);

        // Verify that the {@link TabModelStartupInfo} is as expected.
        TabModelStartupInfo startupInfo = mTabModelStartupInfoSupplier.get();

        assertEquals("Unexpected standard tab count.", numStandardTabs, startupInfo.standardCount);
        assertEquals(
                "Unexpected incognito tab count.", numIncognitoTabs, startupInfo.incognitoCount);
        assertEquals(
                "Unexpected standard active tab index.",
                standardIndex,
                startupInfo.standardActiveIndex);
        assertEquals(
                "Unexpected incognito active tab index.",
                incognitoIndex,
                startupInfo.incognitoActiveIndex);
    }

    @Test
    @Feature({"TabStripPerformance"})
    public void testTabModelStartupInfo_MultipleTabsCreatedOnStartup() {
        int standardTabsCreated = 4;
        int incognitoTabsCreated = 3;
        TabModel standardModel = mock(TabModel.class);
        TabModel incognitoModel = mock(TabModel.class);
        when(standardModel.getCount()).thenReturn(standardTabsCreated);
        when(incognitoModel.getCount()).thenReturn(incognitoTabsCreated);

        int numIncognitoTabs = 2;
        int numStandardTabs = 3;
        int incognitoIndex = 1;
        int standardIndex = 2;
        readTabState(
                numStandardTabs,
                numIncognitoTabs,
                standardIndex,
                incognitoIndex,
                false,
                standardModel,
                incognitoModel);

        TabModelStartupInfo startupInfo = mTabModelStartupInfoSupplier.get();

        assertEquals(
                "Unexpected standard tab count.",
                numStandardTabs + standardTabsCreated,
                startupInfo.standardCount);
        assertEquals(
                "Unexpected incognito tab count.",
                numIncognitoTabs + incognitoTabsCreated,
                startupInfo.incognitoCount);
        assertEquals(
                "Unexpected standard active tab index.",
                standardIndex,
                startupInfo.standardActiveIndex);
        assertEquals(
                "Unexpected incognito active tab index.",
                incognitoIndex,
                startupInfo.incognitoActiveIndex);
        assertTrue(startupInfo.createdStandardTabOnStartup);
        assertTrue(startupInfo.createdIncognitoTabOnStartup);
    }

    @Test
    @Feature({"TabStripPerformance"})
    public void testTabModelStartupInfo_FromMerge() {
        // Send test tab model info.
        int numIncognitoTabs = 2;
        int numStandardTabs = 3;
        int incognitoIndex = 1;
        int standardIndex = 2;
        boolean fromMerge = true;
        readTabState(numStandardTabs, numIncognitoTabs, standardIndex, incognitoIndex, fromMerge);

        // Verify that the {@link TabModelStartupInfo} is as expected.
        TabModelStartupInfo startupInfo = mTabModelStartupInfoSupplier.get();

        assertEquals("Unexpected standard tab count.", numStandardTabs, startupInfo.standardCount);
        assertEquals(
                "Unexpected incognito tab count.", numIncognitoTabs, startupInfo.incognitoCount);
        assertEquals(
                "Merged tab states shouldn't set the standard active tab index.",
                TabModel.INVALID_TAB_INDEX,
                startupInfo.standardActiveIndex);
        assertEquals(
                "Merged tab states shouldn't set the incognito active tab index.",
                TabModel.INVALID_TAB_INDEX,
                startupInfo.incognitoActiveIndex);
    }

    @Test
    @Feature({"TabStripPerformance"})
    public void testTabModelStartupInfo_IgnoreRegular() {
        mTabModelOrchestrator.loadState(
                /* ignoreIncognitoFiles= */ false,
                /* ignoreRegularFiles= */ true,
                /* onStandardActiveIndexRead= */ null);
        verify(mMockShadowPersistentStore)
                .loadState(/* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ true);

        // Send test tab model info.
        int numIncognitoTabs = 2;
        int numStandardTabs = 3;
        int incognitoIndex = 1;
        int standardIndex = 2;
        boolean fromMerge = false;
        readTabState(numStandardTabs, numIncognitoTabs, standardIndex, incognitoIndex, fromMerge);

        // Verify that the {@link TabModelStartupInfo} is as expected.
        TabModelStartupInfo startupInfo = mTabModelStartupInfoSupplier.get();

        assertEquals("Unexpected standard tab count.", 0, startupInfo.standardCount);
        assertEquals(
                "Unexpected incognito tab count.", numIncognitoTabs, startupInfo.incognitoCount);
        assertEquals(
                "Unexpected standard active tab index.",
                TabModel.INVALID_TAB_INDEX,
                startupInfo.standardActiveIndex);
        assertEquals(
                "Unexpected incognito active tab index.",
                incognitoIndex,
                startupInfo.incognitoActiveIndex);
    }

    @Test
    @Feature({"TabStripPerformance"})
    public void testTabModelStartupInfo_NoIgnoreRegular() {
        mTabModelOrchestrator.loadState(
                /* ignoreIncognitoFiles= */ false,
                /* ignoreRegularFiles= */ false,
                /* onStandardActiveIndexRead= */ null);
        verify(mMockShadowPersistentStore)
                .loadState(/* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        // Send test tab model info.
        int numIncognitoTabs = 2;
        int numStandardTabs = 3;
        int incognitoIndex = 1;
        int standardIndex = 2; // Active standard tab is at index 2 (of [0, 1, 2])
        boolean fromMerge = false;
        readTabState(numStandardTabs, numIncognitoTabs, standardIndex, incognitoIndex, fromMerge);

        // Verify that the {@link TabModelStartupInfo} is as expected.
        TabModelStartupInfo startupInfo = mTabModelStartupInfoSupplier.get();

        assertEquals("Unexpected standard tab count.", numStandardTabs, startupInfo.standardCount);
        assertEquals(
                "Unexpected incognito tab count.", numIncognitoTabs, startupInfo.incognitoCount);
        assertEquals(
                "Unexpected standard active tab index.",
                standardIndex,
                startupInfo.standardActiveIndex);
    }

    @Test
    @Feature({"TabStripPerformance"})
    public void testTabModelStartupInfo_IgnoreIncognito() {
        mTabModelOrchestrator.loadState(true, false, null);
        verify(mMockShadowPersistentStore).loadState(true, false);

        // Send test tab model info.
        int numIncognitoTabs = 2;
        int numStandardTabs = 3;
        int incognitoIndex = 1;
        int standardIndex = 2;
        boolean fromMerge = false;
        readTabState(numStandardTabs, numIncognitoTabs, standardIndex, incognitoIndex, fromMerge);

        // Verify that the {@link TabModelStartupInfo} is as expected.
        TabModelStartupInfo startupInfo = mTabModelStartupInfoSupplier.get();

        assertEquals("Unexpected standard tab count.", numStandardTabs, startupInfo.standardCount);
        assertEquals("Unexpected incognito tab count.", 0, startupInfo.incognitoCount);
        assertEquals(
                "Unexpected standard active tab index.",
                standardIndex,
                startupInfo.standardActiveIndex);
        assertEquals(
                "Unexpected incognito active tab index.",
                TabModel.INVALID_TAB_INDEX,
                startupInfo.incognitoActiveIndex);
    }

    @Test
    public void testSaveState() {
        mTabModelOrchestrator.saveState();
        verify(mMockTabPersistentStore).saveState();
        verify(mMockShadowPersistentStore).saveState();
    }

    @Test
    public void testMergeState() {
        mTabModelOrchestrator.mergeState();
        verify(mMockTabPersistentStore).mergeState();
        verify(mMockShadowPersistentStore).mergeState();
    }

    @Test
    public void testClearState() {
        mTabModelOrchestrator.markStoresInitialized();
        assertTrue(mTabModelOrchestrator.areStoresInitialized());

        mTabModelOrchestrator.clearState();
        verify(mMockTabPersistentStore).clearState();
        verify(mMockShadowPersistentStore).clearState();
    }

    @Test
    public void testTryToRestoreTabStateForUrl() {
        when(mMockTabModelSelectorBase.isTabStateInitialized()).thenReturn(false);

        String url = "https://www.google.com";
        mTabModelOrchestrator.tryToRestoreTabStateForUrl(url);

        verify(mMockTabPersistentStore).restoreTabStateForUrl(url);
        verify(mMockShadowPersistentStore).restoreTabStateForUrl(url);
    }

    @Test
    public void testTryToRestoreTabStateForId() {
        when(mMockTabModelSelectorBase.isTabStateInitialized()).thenReturn(false);

        int id = 5;
        mTabModelOrchestrator.tryToRestoreTabStateForId(id);

        verify(mMockTabPersistentStore).restoreTabStateForId(id);
        verify(mMockShadowPersistentStore).restoreTabStateForId(id);
    }

    @Test
    public void testDestroy() {
        mTabModelOrchestrator.destroy();
        verify(mMockTabPersistentStore).destroy();
        verify(mMockTabModelSelectorBase).destroy();
        verify(mMockShadowPersistentStore).destroy();
    }

    @Test
    public void testDestroyTabPersistentStore() {
        mTabModelOrchestrator.destroyTabPersistentStore();
        verify(mMockTabPersistentStore).destroy();
        verify(mMockShadowPersistentStore).destroy();
    }

    @Test
    public void testDestroyTabPersistentStore_Idempotent() {
        mTabModelOrchestrator.destroyTabPersistentStore();
        mTabModelOrchestrator.destroyTabPersistentStore();
        verify(mMockTabPersistentStore).destroy();
        verify(mMockShadowPersistentStore).destroy();

        mTabModelOrchestrator.destroy();
        mTabModelOrchestrator.destroyTabPersistentStore();
        verify(mMockTabPersistentStore).destroy();
        verify(mMockShadowPersistentStore).destroy();
    }

    @Test
    public void testDestroyAfterDestroyTabPersistentStore() {
        mTabModelOrchestrator.destroyTabPersistentStore();
        verify(mMockTabPersistentStore).destroy();
        verify(mMockShadowPersistentStore).destroy();

        mTabModelOrchestrator.destroy();
        verify(mMockTabPersistentStore).destroy();
        verify(mMockShadowPersistentStore).destroy();
        verify(mMockTabModelSelectorBase).destroy();
    }

    @Test
    public void testMethodsNotCalledAfterEarlyDestroy() {
        mTabModelOrchestrator.destroyTabPersistentStore();
        verify(mMockTabPersistentStore).destroy();
        verify(mMockShadowPersistentStore).destroy();

        mTabModelOrchestrator.saveState();
        mTabModelOrchestrator.mergeState();

        verify(mMockTabPersistentStore, never()).saveState();
        verify(mMockShadowPersistentStore, never()).saveState();
        verify(mMockTabPersistentStore, never()).mergeState();
        verify(mMockShadowPersistentStore, never()).mergeState();

        mTabModelOrchestrator.destroy();
        verify(mMockTabPersistentStore).destroy();
        verify(mMockShadowPersistentStore).destroy();
    }

    @Test
    public void testInitForTesting_DestroysPreviousStores() {
        TabPersistentStore replacementStore = mock(TabPersistentStore.class);
        TabPersistentStore replacementShadowStore = mock(TabPersistentStore.class);

        mTabModelOrchestrator.initForTesting(
                mMockTabModelSelectorBase,
                replacementStore,
                mTabPersistencePolicy,
                replacementShadowStore);

        verify(mMockTabPersistentStore).destroy();
        verify(mMockShadowPersistentStore).destroy();
        verify(replacementStore, never()).destroy();
        verify(replacementShadowStore, never()).destroy();
    }

    private void readTabState(
            int numStandardTabs,
            int numIncognitoTabs,
            int standardIndex,
            int incognitoIndex,
            boolean fromMerge) {
        readTabState(
                numStandardTabs,
                numIncognitoTabs,
                standardIndex,
                incognitoIndex,
                fromMerge,
                mMockTabModel,
                mMockTabModel);
    }

    private void readTabState(
            int numStandardTabs,
            int numIncognitoTabs,
            int standardIndex,
            int incognitoIndex,
            boolean fromMerge,
            TabModel standardModel,
            TabModel incognitoModel) {
        TabPersistentStoreObserver observer = mObserverCaptor.getValue();
        int index = 0;

        for (int i = 0; i < numIncognitoTabs; i++) {
            observer.onDetailsRead(
                    index,
                    index,
                    "Tab " + index,
                    false,
                    i == incognitoIndex,
                    TriState.TRUE,
                    fromMerge);
            index++;
        }

        for (int i = 0; i < numStandardTabs; i++) {
            observer.onDetailsRead(
                    index,
                    index,
                    "Tab " + index,
                    i == standardIndex,
                    false,
                    TriState.FALSE,
                    fromMerge);
            index++;
        }

        observer.onInitialized(numIncognitoTabs + numStandardTabs);
        when(mMockTabModelSelectorBase.getModel(false)).thenReturn(standardModel);
        when(mMockTabModelSelectorBase.getModel(true)).thenReturn(incognitoModel);
        mTabModelOrchestrator.restoreTabs(false);
        verify(mMockShadowPersistentStore).restoreTabs(false);
    }
}
