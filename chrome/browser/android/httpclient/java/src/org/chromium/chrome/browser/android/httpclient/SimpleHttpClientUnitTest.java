// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.android.httpclient;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;

import org.jni_zero.JniUniquePtr;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.net.NetworkTrafficAnnotationTag;
import org.chromium.url.JUnitTestGURLs;

import java.util.Map;

/** Unit test for {@link SimpleHttpClient}. */
@RunWith(BaseRobolectricTestRunner.class)
public class SimpleHttpClientUnitTest {
    @Rule public MockitoRule mRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock public SimpleHttpClient.Natives mNativeMock;
    @Mock public Profile mMockProfile;
    @Mock private JniUniquePtr<SimpleHttpClient.NativeHttpClientBridge> mNativeBridge;

    private SimpleHttpClient mHttpClient;

    @Before
    public void setUp() {
        ThreadUtils.hasSubtleSideEffectsSetThreadAssertsDisabledForTesting(true);
        SimpleHttpClientJni.setInstanceForTesting(mNativeMock);
        Mockito.when(mNativeMock.init(mMockProfile)).thenReturn(mNativeBridge);

        mHttpClient = new SimpleHttpClient(mMockProfile);

        Mockito.verify(mNativeMock).init(mMockProfile);
    }

    @After
    public void tearDown() {
        mHttpClient.destroy();
    }

    @Test
    public void testDestroy() {
        mHttpClient.destroy();
        Mockito.verify(mNativeBridge).destroy();
    }

    @Test
    public void testParseHeader() {
        final Map<String, String> headers = Map.of("Foo", "valFoo", "Bar", "valBar");
        final CallbackHelper responseCallback = new CallbackHelper();
        final byte[] requestBody = {};
        final String requestType = "requestType";

        mHttpClient.send(
                JUnitTestGURLs.BLUE_1,
                requestType,
                requestBody,
                headers,
                NetworkTrafficAnnotationTag.TRAFFIC_ANNOTATION_FOR_TESTS,
                (response) -> responseCallback.notifyCalled());

        Mockito.verify(mNativeMock)
                .sendNetworkRequest(
                        eq(mNativeBridge),
                        eq(JUnitTestGURLs.BLUE_1),
                        eq(requestType),
                        eq(requestBody),
                        eq(headers),
                        eq(NetworkTrafficAnnotationTag.TRAFFIC_ANNOTATION_FOR_TESTS.getHashCode()),
                        any());
    }

    @Test
    public void testAnnotatedClientIgnoresRequestDuringProfileShutdown() {
        Profile shuttingDownProfile = Mockito.mock(Profile.class);
        Mockito.when(shuttingDownProfile.isNativeInitialized()).thenReturn(true);
        Mockito.when(shuttingDownProfile.shutdownStarted()).thenReturn(true);

        AnnotatedSimpleHttpClient annotatedClient =
                new AnnotatedSimpleHttpClient(
                        shuttingDownProfile,
                        NetworkTrafficAnnotationTag.TRAFFIC_ANNOTATION_FOR_TESTS);
        annotatedClient.send(
                JUnitTestGURLs.BLUE_1.getSpec(),
                "GET",
                new byte[] {},
                Map.of(),
                (responseCode, body, headers) -> {});

        Mockito.verify(mNativeMock, Mockito.never()).init(shuttingDownProfile);
        Mockito.verify(mNativeMock, Mockito.never())
                .sendNetworkRequest(any(), any(), any(), any(), any(), Mockito.anyInt(), any());
    }

    @Test
    public void testSendAfterDestroyDoesNotCallNative() {
        mHttpClient.destroy();
        Mockito.verify(mNativeBridge).destroy();

        mHttpClient.send(
                JUnitTestGURLs.BLUE_1,
                "GET",
                new byte[] {},
                Map.of(),
                NetworkTrafficAnnotationTag.TRAFFIC_ANNOTATION_FOR_TESTS,
                (response) -> {});

        Mockito.verify(mNativeMock, Mockito.never())
                .sendNetworkRequest(any(), any(), any(), any(), any(), Mockito.anyInt(), any());
    }
}
