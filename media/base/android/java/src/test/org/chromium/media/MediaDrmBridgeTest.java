// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.media;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.doThrow;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;

import android.media.MediaDrm;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.Implementation;
import org.robolectric.annotation.Implements;
import org.robolectric.shadow.api.Shadow;

import org.chromium.base.Callback;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.media.MediaDrmSessionManager.SessionId;

import java.util.HashMap;
import java.util.UUID;

/** Robolectric unit tests for {@link MediaDrmBridge}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(shadows = MediaDrmBridgeTest.ShadowKeyRequest.class)
public class MediaDrmBridgeTest {
    private static final UUID TEST_SCHEME_UUID =
            UUID.fromString("1077efec-c0b2-4d02-ace3-3c1e52e2fb4b");
    private static final long NATIVE_BRIDGE = 12345L;
    private static final long CREATE_PROMISE_ID = 1L;
    private static final long UPDATE_PROMISE_ID = 2L;
    private static final String VIDEO_MP4 = "video/mp4";
    private static final byte[] CRYPTO_SESSION_ID = new byte[] {0x01};
    private static final byte[] DRM_SESSION_ID = new byte[] {0x10, 0x20, 0x30};
    private static final byte[] INIT_PSSH = new byte[] {0x00, 0x00, 0x00, 0x20, 'p', 's', 's', 'h'};
    private static final byte[] UPDATE_PSSH =
            new byte[] {0x00, 0x00, 0x00, 0x24, 'p', 's', 's', 'h', 0x01, 0x02, 0x03, 0x04};
    private static final byte[] INITIAL_REQUEST_DATA = new byte[] {0x0a, 0x0b};

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private MediaDrm mMediaDrm;
    @Mock private MediaDrmStorageBridge mStorage;
    @Mock private MediaDrmBridge.Natives mNativeMock;

    private MediaDrmBridge mBridge;

    @Implements(MediaDrm.KeyRequest.class)
    public static class ShadowKeyRequest {
        private int mRequestType;
        private byte[] mData;

        @Implementation
        protected int getRequestType() {
            return mRequestType;
        }

        @Implementation
        protected byte[] getData() {
            return mData;
        }
    }

    private static MediaDrm.KeyRequest createKeyRequest(int requestType) {
        return createKeyRequest(requestType, new byte[0]);
    }

    private static MediaDrm.KeyRequest createKeyRequest(int requestType, byte[] data) {
        MediaDrm.KeyRequest request = Shadow.newInstanceOf(MediaDrm.KeyRequest.class);
        ShadowKeyRequest shadow = Shadow.extract(request);
        shadow.mRequestType = requestType;
        shadow.mData = data;
        return request;
    }

    private void stubGetKeyRequest(
            byte[] scopeId,
            byte[] initData,
            String mimeType,
            int keyType,
            MediaDrm.KeyRequest request)
            throws Exception {
        doReturn(request)
                .when(mMediaDrm)
                .getKeyRequest(eq(scopeId), eq(initData), eq(mimeType), eq(keyType), any());
    }

    private void stubPsshUpdateKeyRequest(MediaDrm.KeyRequest request) throws Exception {
        stubGetKeyRequest(
                DRM_SESSION_ID, UPDATE_PSSH, VIDEO_MP4, MediaDrm.KEY_TYPE_STREAMING, request);
    }

    private void createStreamingSession(byte[] drmId, String mimeType, long promiseId)
            throws Exception {
        doReturn(drmId).when(mMediaDrm).openSession(eq(MediaDrm.SECURITY_LEVEL_SW_SECURE_CRYPTO));
        MediaDrm.KeyRequest initialRequest =
                createKeyRequest(MediaDrm.KeyRequest.REQUEST_TYPE_INITIAL, INITIAL_REQUEST_DATA);
        stubGetKeyRequest(drmId, INIT_PSSH, mimeType, MediaDrm.KEY_TYPE_STREAMING, initialRequest);

        mBridge.createSession(
                INIT_PSSH, mimeType, MediaDrm.KEY_TYPE_STREAMING, new HashMap<>(), promiseId);
        verify(mNativeMock)
                .onPromiseResolvedWithSession(eq(NATIVE_BRIDGE), eq(promiseId), eq(drmId));
        clearInvocations(mMediaDrm, mNativeMock);
    }

    private byte[] createReleasingOfflineSession() throws Exception {
        byte[] offlineDrmId = new byte[] {0x40, 0x50, 0x60};
        byte[] licenseResponse = new byte[] {0x01, 0x02, 0x03};
        byte[] keySetId = new byte[] {0x70, 0x71, 0x72};
        MediaDrm.KeyRequest initialRequest =
                createKeyRequest(MediaDrm.KeyRequest.REQUEST_TYPE_INITIAL, INITIAL_REQUEST_DATA);
        MediaDrm.KeyRequest releaseRequest =
                createKeyRequest(MediaDrm.KeyRequest.REQUEST_TYPE_RELEASE, new byte[] {0x09});

        doReturn(offlineDrmId)
                .when(mMediaDrm)
                .openSession(eq(MediaDrm.SECURITY_LEVEL_SW_SECURE_CRYPTO));
        stubGetKeyRequest(
                offlineDrmId, INIT_PSSH, VIDEO_MP4, MediaDrm.KEY_TYPE_OFFLINE, initialRequest);
        doReturn(keySetId)
                .when(mMediaDrm)
                .provideKeyResponse(eq(offlineDrmId), eq(licenseResponse));
        stubGetKeyRequest(keySetId, null, VIDEO_MP4, MediaDrm.KEY_TYPE_RELEASE, releaseRequest);
        doAnswer(
                        invocation -> {
                            Callback<Boolean> callback = invocation.getArgument(1);
                            callback.onResult(true);
                            return null;
                        })
                .when(mStorage)
                .saveInfo(any(), any());

        mBridge.createSession(
                INIT_PSSH, VIDEO_MP4, MediaDrm.KEY_TYPE_OFFLINE, new HashMap<>(), 10L);
        ArgumentCaptor<byte[]> emeIdCaptor = ArgumentCaptor.forClass(byte[].class);
        verify(mNativeMock)
                .onPromiseResolvedWithSession(eq(NATIVE_BRIDGE), eq(10L), emeIdCaptor.capture());
        byte[] offlineEmeId = emeIdCaptor.getValue();

        mBridge.updateSession(offlineEmeId, licenseResponse, /* isPssh= */ false, 11L);
        mBridge.removeSession(offlineEmeId, 12L);
        clearInvocations(mMediaDrm, mNativeMock);
        return offlineEmeId;
    }

    private void verifyPromiseRejected(long promiseId, int systemCode) {
        verify(mNativeMock)
                .onPromiseRejected(
                        eq(NATIVE_BRIDGE), eq(promiseId), eq((long) systemCode), anyString());
        verify(mNativeMock, never()).onPromiseResolved(anyLong(), anyLong());
    }

    @Before
    public void setUp() throws Exception {
        MediaDrmBridgeJni.setInstanceForTesting(mNativeMock);

        SessionId cryptoSession = SessionId.createTemporarySessionId(CRYPTO_SESSION_ID);
        mBridge =
                new MediaDrmBridge(
                        mMediaDrm,
                        TEST_SCHEME_UUID,
                        MediaDrm.SECURITY_LEVEL_SW_SECURE_CRYPTO,
                        NATIVE_BRIDGE,
                        mStorage,
                        cryptoSession);

        createStreamingSession(DRM_SESSION_ID, VIDEO_MP4, CREATE_PROMISE_ID);
    }

    @Test
    public void testUpdateSession_PsshRequestTypeNone_ResolvesWithoutMessage() throws Exception {
        stubPsshUpdateKeyRequest(createKeyRequest(MediaDrm.KeyRequest.REQUEST_TYPE_NONE));

        mBridge.updateSession(DRM_SESSION_ID, UPDATE_PSSH, /* isPssh= */ true, UPDATE_PROMISE_ID);

        verify(mMediaDrm)
                .getKeyRequest(
                        eq(DRM_SESSION_ID),
                        eq(UPDATE_PSSH),
                        eq(VIDEO_MP4),
                        eq(MediaDrm.KEY_TYPE_STREAMING),
                        any());
        verify(mMediaDrm, never()).provideKeyResponse(any(), any());
        verify(mNativeMock).onPromiseResolved(eq(NATIVE_BRIDGE), eq(UPDATE_PROMISE_ID));
        verify(mNativeMock, never()).onSessionMessage(anyLong(), any(), anyInt(), any());
    }

    @Test
    public void testUpdateSession_PsshNonNoneRequestType_RejectsWithoutMessage() throws Exception {
        int[] nonNoneTypes =
                new int[] {
                    MediaDrm.KeyRequest.REQUEST_TYPE_RENEWAL,
                    MediaDrm.KeyRequest.REQUEST_TYPE_UPDATE,
                };
        for (int i = 0; i < nonNoneTypes.length; ++i) {
            clearInvocations(mMediaDrm, mNativeMock);
            stubPsshUpdateKeyRequest(createKeyRequest(nonNoneTypes[i]));

            long promiseId = UPDATE_PROMISE_ID + i;
            mBridge.updateSession(DRM_SESSION_ID, UPDATE_PSSH, /* isPssh= */ true, promiseId);

            verifyPromiseRejected(promiseId, MediaDrmSystemCode.GET_KEY_REQUEST_FAILED);
            verify(mNativeMock, never()).onSessionMessage(anyLong(), any(), anyInt(), any());
            verify(mMediaDrm, never()).close();
        }
    }

    @Test
    public void testUpdateSession_PsshNullKeyRequest_RejectsWithoutReleasingBridge()
            throws Exception {
        stubPsshUpdateKeyRequest(null);

        mBridge.updateSession(DRM_SESSION_ID, UPDATE_PSSH, /* isPssh= */ true, UPDATE_PROMISE_ID);

        verifyPromiseRejected(UPDATE_PROMISE_ID, MediaDrmSystemCode.GET_KEY_REQUEST_FAILED);
        verify(mMediaDrm, never()).close();
    }

    @Test
    public void testUpdateSession_PsshGetKeyRequestThrows_RejectsWithoutReleasingBridge()
            throws Exception {
        doThrow(new IllegalArgumentException("Malformed PSSH"))
                .when(mMediaDrm)
                .getKeyRequest(
                        eq(DRM_SESSION_ID),
                        eq(UPDATE_PSSH),
                        eq(VIDEO_MP4),
                        eq(MediaDrm.KEY_TYPE_STREAMING),
                        any());

        mBridge.updateSession(DRM_SESSION_ID, UPDATE_PSSH, /* isPssh= */ true, UPDATE_PROMISE_ID);

        verifyPromiseRejected(UPDATE_PROMISE_ID, MediaDrmSystemCode.GET_KEY_REQUEST_FAILED);
        verify(mMediaDrm, never()).close();

        // Subsequent PSSH update on the same session must still work.
        clearInvocations(mNativeMock);
        stubPsshUpdateKeyRequest(createKeyRequest(MediaDrm.KeyRequest.REQUEST_TYPE_NONE));

        long nextPromiseId = 3L;
        mBridge.updateSession(DRM_SESSION_ID, UPDATE_PSSH, /* isPssh= */ true, nextPromiseId);
        verify(mNativeMock).onPromiseResolved(eq(NATIVE_BRIDGE), eq(nextPromiseId));
    }

    @Test
    public void testUpdateSession_PsshKeyTypeRelease_RejectsWithIllegalState() throws Exception {
        byte[] offlineEmeId = createReleasingOfflineSession();

        mBridge.updateSession(offlineEmeId, UPDATE_PSSH, /* isPssh= */ true, UPDATE_PROMISE_ID);

        verify(mMediaDrm, never()).getKeyRequest(any(), any(), any(), anyInt(), any());
        verifyPromiseRejected(UPDATE_PROMISE_ID, MediaDrmSystemCode.ILLEGAL_STATE);
    }

    @Test
    public void testUpdateSession_PsshNonCencSession_RejectsWithIllegalState() throws Exception {
        byte[][] drmIds = new byte[][] {{0x21, 0x22}, {0x31, 0x32}};
        String[] mimeTypes = new String[] {"video/webm", "keyids"};

        for (int i = 0; i < mimeTypes.length; ++i) {
            createStreamingSession(drmIds[i], mimeTypes[i], 20L + i);

            mBridge.updateSession(
                    drmIds[i], UPDATE_PSSH, /* isPssh= */ true, UPDATE_PROMISE_ID + i);

            verify(mMediaDrm, never()).getKeyRequest(any(), any(), any(), anyInt(), any());
            verifyPromiseRejected(UPDATE_PROMISE_ID + i, MediaDrmSystemCode.ILLEGAL_STATE);
        }
    }
}
