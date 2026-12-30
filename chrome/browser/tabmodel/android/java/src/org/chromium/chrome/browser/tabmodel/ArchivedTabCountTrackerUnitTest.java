// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import static org.junit.Assert.assertEquals;
import static org.mockito.Mockito.doNothing;
import static org.mockito.Mockito.when;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_group_sync.TabGroupSyncService.Observer;

/** Unit tests for {@link ArchivedTabCountTracker}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ArchivedTabCountTrackerUnitTest {
    private static final int INITIAL_TAB_COUNT = 1;
    private static final int TAB_MODEL_TAB_COUNT = 2;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private TabModel mTabModel;
    @Mock private TabGroupSyncService mTabGroupSyncService;

    @Captor ArgumentCaptor<Observer> mTabGroupSyncServiceObserverCaptor;

    private final SettableNonNullObservableSupplier<Integer> mArchivedTabModelTabCountSupplier =
            ObservableSuppliers.createNonNull(INITIAL_TAB_COUNT);
    private ArchivedTabCountTracker mArchivedTabCountTracker;

    @Before
    public void setUp() {
        when(mTabModel.getTabCountSupplier()).thenReturn(mArchivedTabModelTabCountSupplier);
        doNothing()
                .when(mTabGroupSyncService)
                .addObserver(mTabGroupSyncServiceObserverCaptor.capture());

        mArchivedTabCountTracker = new ArchivedTabCountTracker();
        mArchivedTabCountTracker.setupInternalObservers(mTabModel, mTabGroupSyncService);
    }

    @Test
    public void testTabModelUpdate() {
        when(mTabGroupSyncService.getArchivedGroupCount()).thenReturn(1);
        when(mTabModel.getCount()).thenReturn(TAB_MODEL_TAB_COUNT);

        mArchivedTabModelTabCountSupplier.set(TAB_MODEL_TAB_COUNT);
        assertEquals(
                TAB_MODEL_TAB_COUNT + 1, mArchivedTabCountTracker.getSupplier().get().intValue());
    }

    @Test
    public void testTabGroupSyncUpdate() {
        when(mTabGroupSyncService.getArchivedGroupCount()).thenReturn(1);
        when(mTabModel.getCount()).thenReturn(TAB_MODEL_TAB_COUNT);

        mTabGroupSyncServiceObserverCaptor.getValue().onInitialized();
        assertEquals(
                TAB_MODEL_TAB_COUNT + 1, mArchivedTabCountTracker.getSupplier().get().intValue());
    }

    @Test
    public void testAllObserversUpdate() {
        when(mTabGroupSyncService.getArchivedGroupCount()).thenReturn(1);
        when(mTabModel.getCount()).thenReturn(INITIAL_TAB_COUNT);

        mTabGroupSyncServiceObserverCaptor.getValue().onInitialized();
        assertEquals(
                INITIAL_TAB_COUNT + 1, mArchivedTabCountTracker.getSupplier().get().intValue());

        when(mTabModel.getCount()).thenReturn(TAB_MODEL_TAB_COUNT);

        mArchivedTabModelTabCountSupplier.set(TAB_MODEL_TAB_COUNT);
        assertEquals(
                TAB_MODEL_TAB_COUNT + 1, mArchivedTabCountTracker.getSupplier().get().intValue());
    }
}
