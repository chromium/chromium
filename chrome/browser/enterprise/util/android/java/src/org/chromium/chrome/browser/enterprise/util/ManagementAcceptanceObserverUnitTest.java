// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.enterprise.util;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.jni_zero.JniUniquePtr;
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

import org.chromium.base.Callback;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.enterprise.util.ManagementAcceptanceObserver.NativeManagementAcceptanceObserver;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.google_apis.gaia.GaiaId;

/** Unit tests for {@link ManagementAcceptanceObserver}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ManagementAcceptanceObserverUnitTest {
    private static final GaiaId GAIA_ID = new GaiaId("gaia_id_1");

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private ManagementAcceptanceObserver.Natives mNativesMock;
    @Mock private JniUniquePtr<NativeManagementAcceptanceObserver> mNativeObserverMock;
    @Mock private Profile mProfile;
    @Mock private Callback<Boolean> mCallback;
    @Captor private ArgumentCaptor<Callback<Boolean>> mCallbackCaptor;

    @Before
    public void setUp() {
        ManagementAcceptanceObserverJni.setInstanceForTesting(mNativesMock);
        when(mNativesMock.init(any(), any(), any())).thenReturn(mNativeObserverMock);
    }

    @Test
    public void constructor_initializesNativeObserver() {
        ManagementAcceptanceObserver observer =
                new ManagementAcceptanceObserver(mProfile, GAIA_ID, mCallback);

        verify(mNativesMock).init(eq(mProfile), eq(GAIA_ID), eq(mCallback));

        observer.destroy();
    }

    @Test
    public void destroy_destroysNativeObserver() {
        ManagementAcceptanceObserver observer =
                new ManagementAcceptanceObserver(mProfile, GAIA_ID, mCallback);

        observer.destroy();

        verify(mNativeObserverMock, times(1)).destroy();
    }

    @Test
    public void destroy_safeToCallMultipleTimes() {
        when(mNativesMock.init(any(), any(), any())).thenReturn(JniUniquePtr.createForTesting());
        ManagementAcceptanceObserver observer =
                new ManagementAcceptanceObserver(mProfile, GAIA_ID, mCallback);

        observer.destroy();
        observer.destroy();
    }

    @Test
    public void callback_canDestroyObserverSafely() {
        ManagementAcceptanceObserver[] observerHolder = new ManagementAcceptanceObserver[1];
        int[] callbackCount = new int[1];
        boolean[] lastAccepted = new boolean[1];
        observerHolder[0] =
                new ManagementAcceptanceObserver(
                        mProfile,
                        GAIA_ID,
                        accepted -> {
                            callbackCount[0]++;
                            lastAccepted[0] = accepted;
                            if (accepted) {
                                observerHolder[0].destroy();
                            }
                        });

        verify(mNativesMock).init(eq(mProfile), eq(GAIA_ID), mCallbackCaptor.capture());

        mCallbackCaptor.getValue().onResult(true);

        assertEquals(1, callbackCount[0]);
        assertTrue(lastAccepted[0]);
        verify(mNativeObserverMock, times(1)).destroy();
    }
}
