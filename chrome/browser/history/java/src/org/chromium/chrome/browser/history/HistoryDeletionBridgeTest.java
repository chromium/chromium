// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.history;

import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertThrows;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;

/** Unit tests for HistoryDeletionBridge. */
@RunWith(BaseRobolectricTestRunner.class)
public class HistoryDeletionBridgeTest {
    private static final long NATIVE_BRIDGE_PTR_ONE = 1L;
    private static final long NATIVE_BRIDGE_PTR_TWO = 2L;
    private static final long NATIVE_BRIDGE_PTR_THREE = 3L;

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock HistoryDeletionBridge.Natives mNativeMocks;

    @Mock HistoryDeletionBridge.Observer mHistoryDeletionBridgeObserverOne;

    @Mock HistoryDeletionBridge.Observer mHistoryDeletionBridgeObserverTwo;

    @Mock HistoryDeletionInfo mHistoryDeletionInfo;
    @Mock private HistoryDeletionInfo mOtherHistoryDeletionInfo;

    @Mock Profile mProfile;
    @Mock private Profile mOtherProfile;
    @Mock private Profile mOtrProfile;

    HistoryDeletionBridge mHistoryDeletionBridge;

    @Before
    public void setUp() {
        HistoryDeletionBridgeJni.setInstanceForTesting(mNativeMocks);
        mHistoryDeletionBridge = new HistoryDeletionBridge(mProfile);
    }

    @After
    public void tearDown() {
        ProfileManager.onProfileDestroyed(mProfile);
        ProfileManager.onProfileDestroyed(mOtherProfile);
    }

    @Test
    public void testObserverMethodsCalled() {
        mHistoryDeletionBridge.addObserver(mHistoryDeletionBridgeObserverOne);
        mHistoryDeletionBridge.addObserver(mHistoryDeletionBridgeObserverTwo);
        mHistoryDeletionBridge.onURLsDeleted(mHistoryDeletionInfo);

        Mockito.verify(mHistoryDeletionBridgeObserverOne).onURLsDeleted(mHistoryDeletionInfo);
        Mockito.verify(mHistoryDeletionBridgeObserverTwo).onURLsDeleted(mHistoryDeletionInfo);
    }

    @Test
    public void testObserverRemovedDoesNotCall() {
        mHistoryDeletionBridge.addObserver(mHistoryDeletionBridgeObserverOne);
        mHistoryDeletionBridge.addObserver(mHistoryDeletionBridgeObserverTwo);
        mHistoryDeletionBridge.removeObserver(mHistoryDeletionBridgeObserverOne);
        mHistoryDeletionBridge.onURLsDeleted(mHistoryDeletionInfo);

        Mockito.verify(mHistoryDeletionBridgeObserverOne, Mockito.never())
                .onURLsDeleted(mHistoryDeletionInfo);
        Mockito.verify(mHistoryDeletionBridgeObserverTwo).onURLsDeleted(mHistoryDeletionInfo);
    }

    @Test
    public void testGetForProfile_distinctAndReusedPerProfile() {
        when(mNativeMocks.init(any(), eq(mProfile))).thenReturn(NATIVE_BRIDGE_PTR_ONE);
        when(mNativeMocks.init(any(), eq(mOtherProfile))).thenReturn(NATIVE_BRIDGE_PTR_TWO);

        HistoryDeletionBridge bridgeOne = HistoryDeletionBridge.getForProfile(mProfile);
        HistoryDeletionBridge bridgeTwo = HistoryDeletionBridge.getForProfile(mOtherProfile);

        assertNotSame(bridgeOne, bridgeTwo);
        assertSame(bridgeOne, HistoryDeletionBridge.getForProfile(mProfile));
        assertSame(bridgeTwo, HistoryDeletionBridge.getForProfile(mOtherProfile));
        verify(mNativeMocks, times(1)).init(bridgeOne, mProfile);
        verify(mNativeMocks, times(1)).init(bridgeTwo, mOtherProfile);
    }

    @Test
    public void testOnUrlsDeleted_isolatedPerProfile() {
        HistoryDeletionBridge bridgeOne = HistoryDeletionBridge.getForProfile(mProfile);
        HistoryDeletionBridge bridgeTwo = HistoryDeletionBridge.getForProfile(mOtherProfile);
        bridgeOne.addObserver(mHistoryDeletionBridgeObserverOne);
        bridgeTwo.addObserver(mHistoryDeletionBridgeObserverTwo);

        bridgeOne.onURLsDeleted(mHistoryDeletionInfo);

        verify(mHistoryDeletionBridgeObserverOne).onURLsDeleted(mHistoryDeletionInfo);
        verify(mHistoryDeletionBridgeObserverTwo, never()).onURLsDeleted(any());

        bridgeTwo.onURLsDeleted(mOtherHistoryDeletionInfo);

        verify(mHistoryDeletionBridgeObserverTwo).onURLsDeleted(mOtherHistoryDeletionInfo);
        verify(mHistoryDeletionBridgeObserverOne, never()).onURLsDeleted(mOtherHistoryDeletionInfo);
    }

    @Test
    public void testGetForProfile_offTheRecordProfile_asserts() {
        when(mOtrProfile.isOffTheRecord()).thenReturn(true);

        assertThrows(AssertionError.class, () -> HistoryDeletionBridge.getForProfile(mOtrProfile));
        verify(mNativeMocks, never()).init(any(), eq(mOtrProfile));
    }

    @Test
    public void testOnProfileDestroyed_evictsAndDestroysOnlyDestroyedProfile() {
        when(mNativeMocks.init(any(), eq(mProfile)))
                .thenReturn(NATIVE_BRIDGE_PTR_ONE, NATIVE_BRIDGE_PTR_THREE);
        when(mNativeMocks.init(any(), eq(mOtherProfile))).thenReturn(NATIVE_BRIDGE_PTR_TWO);

        HistoryDeletionBridge bridgeOne = HistoryDeletionBridge.getForProfile(mProfile);
        HistoryDeletionBridge bridgeTwo = HistoryDeletionBridge.getForProfile(mOtherProfile);

        ProfileManager.onProfileDestroyed(mProfile);

        verify(mNativeMocks).destroy(NATIVE_BRIDGE_PTR_ONE);
        verify(mNativeMocks, never()).destroy(NATIVE_BRIDGE_PTR_TWO);
        assertSame(bridgeTwo, HistoryDeletionBridge.getForProfile(mOtherProfile));

        HistoryDeletionBridge recreatedBridgeOne = HistoryDeletionBridge.getForProfile(mProfile);
        assertNotSame(bridgeOne, recreatedBridgeOne);
        verify(mNativeMocks).init(recreatedBridgeOne, mProfile);
        verify(mNativeMocks, times(1)).init(bridgeTwo, mOtherProfile);
    }
}
