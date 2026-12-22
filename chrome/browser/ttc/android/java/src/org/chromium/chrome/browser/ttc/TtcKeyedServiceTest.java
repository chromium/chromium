// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ttc;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.ui.base.WindowAndroid;

/** Unit tests for {@link TtcKeyedService}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TtcKeyedServiceTest {
    private static final long NATIVE_PTR = 1;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private TtcKeyedService.Natives mNatives;
    @Mock private TtcKeyedService.Observer mObserver;

    @Mock private WindowAndroid mWindowA;
    @Mock private WindowAndroid mWindowB;

    private TtcKeyedService mService;

    @Before
    public void setUp() {
        TtcKeyedServiceJni.setInstanceForTesting(mNatives);
        mService = TtcKeyedService.create(NATIVE_PTR);
        mService.addObserver(mObserver);
    }

    @Test
    public void testSetMicMutedLeavesNotifyingToNative() {
        when(mNatives.setMicMuted(NATIVE_PTR, true)).thenReturn(true);

        mService.setMicMuted(true);

        verify(mNatives).setMicMuted(NATIVE_PTR, true);
        // The native side reports the change, whatever made it.
        verify(mObserver, never()).onMicMutedChanged(anyBoolean());
    }

    @Test
    public void testGetSpeaker() {
        when(mNatives.getSpeaker(NATIVE_PTR)).thenReturn(Speaker.MODEL);
        assertEquals(Speaker.MODEL, mService.getSpeaker());
    }

    @Test
    public void testGetSpeakerWithoutNative() {
        TtcKeyedService service = TtcKeyedService.create(0);
        assertEquals(Speaker.IDLE, service.getSpeaker());
    }

    @Test
    public void testSaveDebugTrace() {
        when(mNatives.canSaveDebugTrace(NATIVE_PTR)).thenReturn(true);
        assertTrue(mService.canSaveDebugTrace());

        mService.saveDebugTrace();
        verify(mNatives).saveDebugTrace(NATIVE_PTR);
    }

    @Test
    public void testSaveDebugTraceWithoutNative() {
        TtcKeyedService service = TtcKeyedService.create(0);
        assertFalse(service.canSaveDebugTrace());
        // No-op without native.
        service.saveDebugTrace();
        verify(mNatives, never()).saveDebugTrace(anyLong());
    }

    @Test
    public void testShutdownNotifiesObserversAndStopsCallingNative() {
        mService.clearNativePtr();
        verify(mObserver).onServiceShutdown();

        assertFalse(mService.isSessionActive());
        mService.startSession();
        verify(mNatives, never()).isSessionActive(anyLong());
        verify(mNatives, never()).startSession(anyLong());
    }

    @Test
    public void testOnlyVoiceFocusedWindowShowsSessionUi() {
        mService.onServiceStateChanged(ServiceState.SESSION_ACTIVE, mWindowA);
        mService.getWindowTracker().addVisibleWindow(mWindowA);
        mService.getWindowTracker().addVisibleWindow(mWindowB);
        assertTrue(mService.shouldShowSessionUi(mWindowA));
        assertFalse(mService.shouldShowSessionUi(mWindowB));

        clearInvocations(mObserver);
        mService.onVoiceFocusedWindowChanged(mWindowB);
        verify(mObserver).onSessionUiWindowChanged();
        assertFalse(mService.shouldShowSessionUi(mWindowA));
        assertTrue(mService.shouldShowSessionUi(mWindowB));

        // Reporting the same window again changes nothing.
        mService.onVoiceFocusedWindowChanged(mWindowB);
        verify(mObserver).onSessionUiWindowChanged();
    }

    @Test
    public void testEveryWindowShowsSessionUiWhileVoiceFocusedWindowIsHidden() {
        mService.onServiceStateChanged(ServiceState.SESSION_ACTIVE, mWindowA);
        mService.getWindowTracker().addVisibleWindow(mWindowA);
        mService.getWindowTracker().addVisibleWindow(mWindowB);

        clearInvocations(mObserver);
        mService.getWindowTracker().removeVisibleWindow(mWindowA);
        verify(mObserver).onSessionUiWindowChanged();
        assertTrue(mService.shouldShowSessionUi(mWindowB));
    }

    @Test
    public void testEveryWindowShowsSessionUiWhileVoiceFocusedWindowIsUnknown() {
        mService.onServiceStateChanged(ServiceState.SESSION_ACTIVE, null);
        mService.getWindowTracker().addVisibleWindow(mWindowA);
        assertTrue(mService.shouldShowSessionUi(mWindowB));

        // A session that ends forgets its window.
        mService.onVoiceFocusedWindowChanged(mWindowA);
        assertFalse(mService.shouldShowSessionUi(mWindowB));
        mService.onServiceStateChanged(ServiceState.SESSION_INACTIVE, null);
        assertTrue(mService.shouldShowSessionUi(mWindowB));
    }
}
