// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.tabmodel;

import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.supplier.SupplierUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.tab.StorageLoadedData;
import org.chromium.chrome.browser.tab.StorageLoadedData.LoadedTabState;
import org.chromium.chrome.browser.tab.TabState;
import org.chromium.chrome.browser.tabmodel.TabCreatorManager;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabOrchestratorType;
import org.chromium.components.browser_ui.notifications.NotificationProxyUtils;

/** Unit tests for {@link CombinedTabRestorer}. */
@RunWith(BaseRobolectricTestRunner.class)
public class CombinedTabRestorerUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private CombinedTabRestorer.CombinedTabRestorerDelegate mDelegate;
    @Mock private TabCreatorManager mTabCreatorManager;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private StorageLoadedData mStorageLoadedData;

    private CombinedTabRestorer mRestorer;

    @Before
    public void setUp() {
        NotificationProxyUtils.setNotificationEnabledForTest(false);
        lenient()
                .when(mStorageLoadedData.getLoadedTabStates())
                .thenReturn(new StorageLoadedData.LoadedTabState[0]);
    }

    @After
    public void tearDown() {
        NotificationProxyUtils.setNotificationEnabledForTest(null);
    }

    private CombinedTabRestorer createRestorer(
            boolean restoreIncognitoTabs, boolean restoreRegularTabs) {
        return new CombinedTabRestorer(
                TabOrchestratorType.TABBED,
                restoreIncognitoTabs,
                restoreRegularTabs,
                mDelegate,
                mTabCreatorManager,
                SupplierUtils.ofNull(),
                mTabModelSelector,
                /* logRestoreDuration= */ false,
                /* isFromRecreating= */ false,
                /* isAuthoritative= */ true);
    }

    @Test
    public void testRestoreNone() {
        mRestorer =
                createRestorer(/* restoreIncognitoTabs= */ false, /* restoreRegularTabs= */ false);
    }

    @Test
    public void testRestoreOnlyIncognito() {
        mRestorer =
                createRestorer(/* restoreIncognitoTabs= */ true, /* restoreRegularTabs= */ false);

        mRestorer.onDataLoaded(mStorageLoadedData, /* incognito= */ true);

        verify(mDelegate).onLoadFinished(/* loadedTabCount= */ anyInt());
    }

    @Test
    public void testRestoreOnlyRegular() {
        mRestorer =
                createRestorer(/* restoreIncognitoTabs= */ false, /* restoreRegularTabs= */ true);

        mRestorer.onDataLoaded(mStorageLoadedData, /* incognito= */ false);

        verify(mDelegate).onLoadFinished(/* loadedTabCount= */ anyInt());
    }

    @Test
    public void testRestoreBoth() {
        mRestorer =
                createRestorer(/* restoreIncognitoTabs= */ true, /* restoreRegularTabs= */ true);

        mRestorer.onDataLoaded(mStorageLoadedData, /* incognito= */ false);
        verify(mDelegate, never()).onLoadFinished(/* loadedTabCount= */ anyInt());

        mRestorer.onDataLoaded(mStorageLoadedData, /* incognito= */ true);
        verify(mDelegate).onLoadFinished(/* loadedTabCount= */ anyInt());
    }

    @Test
    public void testCancelOnlyIncognito_NotifiesOnCancelledForModel() {
        mRestorer =
                createRestorer(/* restoreIncognitoTabs= */ true, /* restoreRegularTabs= */ true);
        StorageLoadedData regularData = mock(StorageLoadedData.class);
        when(regularData.getLoadedTabStates())
                .thenReturn(new LoadedTabState[] {new LoadedTabState(0, new TabState())});

        mRestorer.onDataLoaded(regularData, /* incognito= */ false);
        mRestorer.onDataLoaded(mStorageLoadedData, /* incognito= */ true);

        mRestorer.cancelLoadingTabs(/* incognito= */ true);

        verify(mDelegate).onCancelledForModel(/* incognito= */ true);
        verify(mDelegate, never()).onCancelledForModel(/* incognito= */ false);
        verify(mDelegate, never()).onCancelled();
        verify(mDelegate, never()).onRestoreFinished();

        mRestorer.cancelLoadingTabs(/* incognito= */ false);

        verify(mDelegate).onCancelledForModel(/* incognito= */ false);
        verify(mDelegate).onCancelled();
        verify(mDelegate, never()).onRestoreFinished();
    }
}
