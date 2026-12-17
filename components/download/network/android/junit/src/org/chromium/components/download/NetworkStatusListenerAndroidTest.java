// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.download;

import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Shadows;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.net.ConnectionType;
import org.chromium.net.ConnectivityManagerWrapper;
import org.chromium.net.NetworkChangeNotifierAutoDetect;

/**
 * Unit test for {@link NetworkStatusListenerAndroid} and {@link BackgroundNetworkStatusListener}.
 */
@RunWith(BaseRobolectricTestRunner.class)
public class NetworkStatusListenerAndroidTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    private static final int NATIVE_PTR = 1;
    @Mock private NetworkChangeNotifierAutoDetect mAutoDetect;
    @Mock ConnectivityManagerWrapper.NetworkState mNetworkState;
    @Mock private NetworkStatusListenerAndroid.Natives mNativeMock;

    private NetworkStatusListenerAndroid mListener;

    private static class TestAutoDetectFactory
            extends BackgroundNetworkStatusListener.AutoDetectFactory {
        private final NetworkChangeNotifierAutoDetect mAutoDetect;

        TestAutoDetectFactory(NetworkChangeNotifierAutoDetect autoDetect) {
            mAutoDetect = autoDetect;
        }

        // AutoDetectFactory overrides.
        @Override
        public NetworkChangeNotifierAutoDetect create(
                NetworkChangeNotifierAutoDetect.Observer observer,
                NetworkChangeNotifierAutoDetect.RegistrationPolicy policy) {
            return mAutoDetect;
        }
    }

    @Before
    public void setUp() {
        BackgroundNetworkStatusListener.setAutoDetectFactory(
                new TestAutoDetectFactory(mAutoDetect));
        NetworkStatusListenerAndroidJni.setInstanceForTesting(mNativeMock);
    }

    private void runBackgroundThread() {
        // Flush any UI thread tasks first.
        RobolectricUtil.runAllBackgroundAndUi();

        // Run the background thread.
        ShadowLooper shadowLooper =
                Shadows.shadowOf(
                        NetworkStatusListenerAndroid.getHelperForTesting()
                                .getHandlerForTesting()
                                .getLooper());
        shadowLooper.runToEndOfTasks();

        // Flush any UI thread tasks created by the background thread.
        RobolectricUtil.runAllBackgroundAndUi();
    }

    private void initWithConnectionType(@ConnectionType int connectionType) {
        when(mAutoDetect.getCurrentNetworkState()).thenReturn(mNetworkState);
        when(mNetworkState.getConnectionType()).thenReturn(connectionType);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mListener = NetworkStatusListenerAndroid.create(NATIVE_PTR);
                });
    }

    @Test
    public void testGetCurrentConnectionType() {
        initWithConnectionType(ConnectionType.CONNECTION_3G);

        runBackgroundThread();

        // The background thread should set the connection type correctly and update the main
        // thread.
        Assert.assertEquals(ConnectionType.CONNECTION_3G, mListener.getCurrentConnectionType());
        verify(mAutoDetect, never()).updateCurrentNetworkState();
    }

    @Test
    public void testOnConnectionTypeChanged() {
        initWithConnectionType(ConnectionType.CONNECTION_3G);

        runBackgroundThread();

        Assert.assertEquals(ConnectionType.CONNECTION_3G, mListener.getCurrentConnectionType());

        // Change the connection type on main thread, the connection type should be updated.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    NetworkStatusListenerAndroid.getHelperForTesting()
                            .onConnectionTypeChanged(ConnectionType.CONNECTION_5G);
                });

        runBackgroundThread();

        Assert.assertEquals(ConnectionType.CONNECTION_5G, mListener.getCurrentConnectionType());
    }
}
