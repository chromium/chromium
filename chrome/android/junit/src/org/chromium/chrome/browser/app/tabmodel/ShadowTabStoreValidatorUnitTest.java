// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.tabmodel;

import static org.mockito.Mockito.verify;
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

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tabmodel.AccumulatingTabCreator;
import org.chromium.chrome.browser.tabmodel.PersistentStoreMigrationManager;
import org.chromium.chrome.browser.tabmodel.PersistentStoreMigrationManager.StoreType;
import org.chromium.chrome.browser.tabmodel.RecordingTabCreator;
import org.chromium.chrome.browser.tabmodel.RecordingTabCreator.TabCreationData;
import org.chromium.chrome.browser.tabmodel.TabOrchestratorType;
import org.chromium.chrome.browser.tabmodel.TabPersistentStore;
import org.chromium.chrome.browser.tabmodel.TabPersistentStore.TabPersistentStoreObserver;

/** Unit tests for {@link ShadowTabStoreValidator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ShadowTabStoreValidatorUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private Profile mProfile;
    @Mock private TabPersistentStore mAuthoritativeStore;
    @Mock private TabStateStore mShadowStore;
    @Mock private PersistentStoreMigrationManager mPersistentStoreMigrationManager;

    @Captor private ArgumentCaptor<TabPersistentStoreObserver> mAuthoritativeObserverCaptor;
    @Captor private ArgumentCaptor<TabPersistentStoreObserver> mShadowObserverCaptor;

    private RecordingTabCreator mAuthoritativeTabCreator;
    private AccumulatingTabCreator mShadowTabCreator;

    @Before
    public void setUp() {
        when(mAuthoritativeStore.getStoreType()).thenReturn(StoreType.LEGACY);
        when(mShadowStore.getStoreType()).thenReturn(StoreType.TAB_STATE_STORE);

        mAuthoritativeTabCreator = new RecordingTabCreator();
        mShadowTabCreator = new AccumulatingTabCreator();
    }

    @Test
    public void testRecordDiffMetrics_SuppressesMetrics_WhenShadowStoreNotCaughtUp() {
        // Not caught up at construction time.
        when(mPersistentStoreMigrationManager.isShadowStoreCaughtUp()).thenReturn(false);

        new ShadowTabStoreValidator(
                mProfile,
                mAuthoritativeStore,
                mShadowStore,
                mAuthoritativeTabCreator,
                mShadowTabCreator,
                mPersistentStoreMigrationManager,
                "window_1",
                TabOrchestratorType.TABBED);

        verify(mAuthoritativeStore).addObserver(mAuthoritativeObserverCaptor.capture());
        verify(mShadowStore).addObserver(mShadowObserverCaptor.capture());

        // Authoritative store has 1 tab, shadow store has 0 tabs.
        TabCreationData tabData =
                new TabCreationData(1, "https://www.google.com", 1000L, false, null);
        mAuthoritativeTabCreator.getFrozenTabCreationData().add(tabData);

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(
                                "Tabs.TabStateStore.TabCountDelta.AuthoritativeHigher."
                                        + TabStoreMetricsService.toHistogramTag(
                                                TabOrchestratorType.TABBED))
                        .build();

        // Trigger completion for both stores.
        mAuthoritativeObserverCaptor.getValue().onStateLoaded();
        mShadowObserverCaptor.getValue().onStateLoaded();

        histogramWatcher.assertExpected();
    }

    @Test
    public void testRecordDiffMetrics_SuppressesMetrics_WhenShadowStoreHasLoadWarnings() {
        when(mPersistentStoreMigrationManager.isShadowStoreCaughtUp()).thenReturn(true);
        when(mShadowStore.hasLoadWarnings()).thenReturn(true);

        new ShadowTabStoreValidator(
                mProfile,
                mAuthoritativeStore,
                mShadowStore,
                mAuthoritativeTabCreator,
                mShadowTabCreator,
                mPersistentStoreMigrationManager,
                "window_1",
                TabOrchestratorType.TABBED);

        verify(mAuthoritativeStore).addObserver(mAuthoritativeObserverCaptor.capture());
        verify(mShadowStore).addObserver(mShadowObserverCaptor.capture());

        TabCreationData tabData =
                new TabCreationData(1, "https://www.google.com", 1000L, false, null);
        mAuthoritativeTabCreator.getFrozenTabCreationData().add(tabData);

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(
                                "Tabs.TabStateStore.TabCountDelta.AuthoritativeHigher."
                                        + TabStoreMetricsService.toHistogramTag(
                                                TabOrchestratorType.TABBED))
                        .build();

        mAuthoritativeObserverCaptor.getValue().onStateLoaded();
        mShadowObserverCaptor.getValue().onStateLoaded();

        histogramWatcher.assertExpected();
    }

    @Test
    public void testRecordDiffMetrics_RecordsMetrics_WhenShadowStoreCaughtUp() {
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mProfile.getBaseName()).thenReturn("Default");
        when(mPersistentStoreMigrationManager.isShadowStoreCaughtUp()).thenReturn(true);
        when(mShadowStore.hasLoadWarnings()).thenReturn(false);

        new ShadowTabStoreValidator(
                mProfile,
                mAuthoritativeStore,
                mShadowStore,
                mAuthoritativeTabCreator,
                mShadowTabCreator,
                mPersistentStoreMigrationManager,
                "window_1",
                TabOrchestratorType.TABBED);

        verify(mAuthoritativeStore).addObserver(mAuthoritativeObserverCaptor.capture());
        verify(mShadowStore).addObserver(mShadowObserverCaptor.capture());

        TabCreationData tabData =
                new TabCreationData(1, "https://www.google.com", 1000L, false, null);
        mAuthoritativeTabCreator.getFrozenTabCreationData().add(tabData);

        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Tabs.TabStateStore.TabCountDelta.AuthoritativeHigher."
                                + TabStoreMetricsService.toHistogramTag(TabOrchestratorType.TABBED),
                        1);

        mAuthoritativeObserverCaptor.getValue().onStateLoaded();
        mShadowObserverCaptor.getValue().onStateLoaded();

        histogramWatcher.assertExpected();
    }
}
