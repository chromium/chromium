// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab;

import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.verifyNoMoreInteractions;

import org.jni_zero.JniRawPtr;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.Callback;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.components.tabs.TabStripCollection;

import java.util.List;

/** Unit tests for {@link TabStateStorageService}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabStateStorageServiceUnitTest {
    private static final long NATIVE_PTR = 101L;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private TabStateStorageService.Natives mNatives;
    @Mock private TabStateStorageService.Observer mObserver;
    @Mock private Tab mTab;
    @Mock private Callback<StorageLoadedData> mLoadCallback;
    @Mock private Callback<Integer> mCountCallback;

    private TabStateStorageService mService;
    private JniRawPtr<TabStripCollection> mTabStripCollection;

    @Before
    public void setUp() {
        TabStateStorageServiceJni.setInstanceForTesting(mNatives);
        mService = TabStateStorageService.create(NATIVE_PTR);
        mTabStripCollection = JniRawPtr.createForTesting(202L);
    }

    @After
    public void tearDown() {
        mTabStripCollection.release();
    }

    @Test
    public void testObservers_NotifiesAndRemoves() {
        mService.addObserver(mObserver);

        mService.onDatabaseRazed();
        verify(mObserver).onDatabaseRazed();

        mService.onDatabaseRecovered();
        verify(mObserver).onDatabaseRecovered();

        mService.removeObserver(mObserver);
        mService.onDatabaseRazed();
        mService.onDatabaseRecovered();
        verifyNoMoreInteractions(mObserver);
    }

    @Test
    public void testClearNativePtr_GuardsAllNativeCalls() {
        mService.addObserver(mObserver);
        mService.clearNativePtr();

        mService.boostPriority();
        mService.saveTabData(mTab);
        mService.saveTabData("win0", /* isOffTheRecord= */ false, mTab);
        mService.loadAllData("win0", /* isOffTheRecord= */ false, mLoadCallback);
        mService.countTabsForWindow("win0", /* isOffTheRecord= */ false, mCountCallback);
        mService.clearState();
        mService.clearWindow("win0");
        mService.clearAllWindowsExcept(List.of("win0"));
        mService.clearUnusedNodesForWindow(
                "win0", /* isOffTheRecord= */ false, mTabStripCollection);
        mService.clearUnusedNodesForWindow("win0", /* isOffTheRecord= */ false, null);
        mService.printAll();
        try (ScopedStorageBatch batch = mService.createBatch()) {
            batch.close();
        }
        mService.setKey("win0", new byte[] {1, 2});
        mService.removeKey("win0");
        mService.onDatabaseRazed();
        mService.onDatabaseRecovered();

        verifyNoInteractions(mNatives, mObserver);
    }

    @Test
    public void testNativeCalls_ForwardedWhileNativeAlive() {
        mService.boostPriority();
        verify(mNatives).boostPriority(NATIVE_PTR);

        mService.clearWindow("win0");
        verify(mNatives).clearWindow(NATIVE_PTR, "win0");

        TabStateStorageService.Observer secondObserver =
                mock(TabStateStorageService.Observer.class);
        mService.addObserver(secondObserver);
        mService.onDatabaseRecovered();
        verify(secondObserver).onDatabaseRecovered();
    }
}
