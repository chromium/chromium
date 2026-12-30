// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.usage_stats;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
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

import org.chromium.base.Callback;
import org.chromium.base.Promise;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;

import java.util.Collections;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/** Unit tests for {@link TokenTracker}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TokenTrackerTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private UsageStatsBridge mBridge;

    @Captor private ArgumentCaptor<Callback<Map<String, String>>> mLoadCallbackCaptor;
    @Captor private ArgumentCaptor<Map<String, String>> mTokenMapCaptor;
    @Captor private ArgumentCaptor<Callback<Boolean>> mWriteCallbackCaptor;

    private TokenTracker mTokenTracker;

    @Before
    public void setUp() {
        mTokenTracker = new TokenTracker(mBridge);
        verify(mBridge, times(1)).getAllTokenMappings(mLoadCallbackCaptor.capture());
    }

    @Test
    public void testStartTrackingWebsite_ConcurrentCallsSerialized() {
        resolveLoadCallback(Collections.emptyMap());

        Promise<String> first = mTokenTracker.startTrackingWebsite("www.example.com");
        Promise<String> second = mTokenTracker.startTrackingWebsite("example.com");
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mBridge, times(1))
                .setTokenMappings(mTokenMapCaptor.capture(), mWriteCallbackCaptor.capture());
        assertEquals(Map.of("1", "www.example.com"), mTokenMapCaptor.getValue());
        assertTrue(first.isPending());
        assertTrue(second.isPending());

        resolveWriteCallback(/* didSucceed= */ true);

        assertTrue(first.isFulfilled());
        assertEquals("1", first.getResult());
        verify(mBridge, times(2))
                .setTokenMappings(mTokenMapCaptor.capture(), mWriteCallbackCaptor.capture());
        assertEquals(
                Map.of("1", "www.example.com", "2", "example.com"), mTokenMapCaptor.getValue());
        assertTrue(second.isPending());

        resolveWriteCallback(/* didSucceed= */ true);

        assertTrue(second.isFulfilled());
        assertEquals("2", second.getResult());
    }

    @Test
    public void testStartTrackingWebsite_ConcurrentDuplicateFqdnReusesToken() {
        resolveLoadCallback(Collections.emptyMap());

        Promise<String> first = mTokenTracker.startTrackingWebsite("www.example.com");
        Promise<String> second = mTokenTracker.startTrackingWebsite("www.example.com");
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mBridge, times(1))
                .setTokenMappings(mTokenMapCaptor.capture(), mWriteCallbackCaptor.capture());
        clearInvocations(mBridge);
        assertTrue(first.isPending());
        assertTrue(second.isPending());

        resolveWriteCallback(/* didSucceed= */ true);

        assertTrue(first.isFulfilled());
        assertTrue(second.isFulfilled());
        assertEquals("1", first.getResult());
        assertEquals("1", second.getResult());
        verify(mBridge, never()).setTokenMappings(any(), any());
    }

    @Test
    public void testStopTrackingToken_ConcurrentCallsSerialized() {
        resolveLoadCallback(Map.of("1", "www.example.com", "2", "example.com"));

        Promise<Void> first = mTokenTracker.stopTrackingToken("1");
        Promise<Void> second = mTokenTracker.stopTrackingToken("2");
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mBridge, times(1))
                .setTokenMappings(mTokenMapCaptor.capture(), mWriteCallbackCaptor.capture());
        assertEquals(Map.of("2", "example.com"), mTokenMapCaptor.getValue());
        assertTrue(first.isPending());
        assertTrue(second.isPending());

        resolveWriteCallback(/* didSucceed= */ true);

        assertTrue(first.isFulfilled());
        verify(mBridge, times(2))
                .setTokenMappings(mTokenMapCaptor.capture(), mWriteCallbackCaptor.capture());
        assertEquals(Collections.emptyMap(), mTokenMapCaptor.getValue());
        assertTrue(second.isPending());

        resolveWriteCallback(/* didSucceed= */ true);

        assertTrue(second.isFulfilled());
    }

    @Test
    public void testWriteFailure_DoesNotDeadlockSubsequentWrites() {
        resolveLoadCallback(Collections.emptyMap());

        Promise<String> first = mTokenTracker.startTrackingWebsite("www.example.com");
        Promise<String> second = mTokenTracker.startTrackingWebsite("example.com");
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mBridge, times(1))
                .setTokenMappings(mTokenMapCaptor.capture(), mWriteCallbackCaptor.capture());
        assertTrue(first.isPending());
        assertTrue(second.isPending());

        resolveWriteCallback(/* didSucceed= */ false);

        assertTrue(first.isRejected());
        verify(mBridge, times(2))
                .setTokenMappings(mTokenMapCaptor.capture(), mWriteCallbackCaptor.capture());
        assertEquals(Map.of("2", "example.com"), mTokenMapCaptor.getValue());
        assertTrue(second.isPending());

        resolveWriteCallback(/* didSucceed= */ true);

        assertTrue(second.isFulfilled());
        assertEquals("2", second.getResult());
    }

    @Test
    public void testReadsWaitForInFlightWrite() {
        resolveLoadCallback(Collections.emptyMap());

        Promise<String> write = mTokenTracker.startTrackingWebsite("www.example.com");
        Promise<String> tokenPromise = mTokenTracker.getTokenForFqdn("www.example.com");
        Promise<List<String>> allTokensPromise = mTokenTracker.getAllTrackedTokens();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mBridge, times(1))
                .setTokenMappings(mTokenMapCaptor.capture(), mWriteCallbackCaptor.capture());
        assertTrue(write.isPending());
        assertTrue(tokenPromise.isPending());
        assertTrue(allTokensPromise.isPending());

        resolveWriteCallback(/* didSucceed= */ true);

        assertTrue(write.isFulfilled());
        assertTrue(tokenPromise.isFulfilled());
        assertEquals("1", tokenPromise.getResult());
        assertTrue(allTokensPromise.isFulfilled());
        assertEquals(Collections.singletonList("1"), allTokensPromise.getResult());
    }

    @Test
    public void testExistingTokensLoadedFromBridge() {
        resolveLoadCallback(Map.of("5", "example.com"));

        Promise<String> tracked = mTokenTracker.startTrackingWebsite("foo.com");
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mBridge, times(1))
                .setTokenMappings(mTokenMapCaptor.capture(), mWriteCallbackCaptor.capture());
        clearInvocations(mBridge);
        assertEquals(Map.of("5", "example.com", "6", "foo.com"), mTokenMapCaptor.getValue());
        resolveWriteCallback(/* didSucceed= */ true);
        assertTrue(tracked.isFulfilled());
        assertEquals("6", tracked.getResult());

        Promise<Void> stopUnknown = mTokenTracker.stopTrackingToken("999");
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(stopUnknown.isFulfilled());
        verify(mBridge, never()).setTokenMappings(any(), any());
    }

    @Test
    public void testOperationsAfterBridgeDestroyed() {
        resolveLoadCallback(Map.of("1", "example.com"));
        when(mBridge.isDestroyed()).thenReturn(true);

        Promise<String> tokenPromise = mTokenTracker.getTokenForFqdn("example.com");
        Promise<List<String>> allTokensPromise = mTokenTracker.getAllTrackedTokens();
        Promise<String> startPromise = mTokenTracker.startTrackingWebsite("foo.com");
        Promise<Void> stopPromise = mTokenTracker.stopTrackingToken("1");
        RobolectricUtil.runAllBackgroundAndUi();

        assertTrue(tokenPromise.isFulfilled());
        assertNull(tokenPromise.getResult());
        assertTrue(allTokensPromise.isFulfilled());
        assertTrue(allTokensPromise.getResult().isEmpty());
        assertTrue(startPromise.isRejected());
        assertTrue(stopPromise.isRejected());
        verify(mBridge, never()).setTokenMappings(any(), any());
    }

    @Test
    public void testDestroy_SettlesQueuedWritesAndReadsWithInFlightWrite() {
        resolveLoadCallback(Collections.emptyMap());

        Promise<String> first = mTokenTracker.startTrackingWebsite("www.example.com");
        Promise<String> second = mTokenTracker.startTrackingWebsite("example.com");
        Promise<String> tokenPromise = mTokenTracker.getTokenForFqdn("www.example.com");
        Promise<List<String>> allTokensPromise = mTokenTracker.getAllTrackedTokens();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mBridge, times(1))
                .setTokenMappings(mTokenMapCaptor.capture(), mWriteCallbackCaptor.capture());
        clearInvocations(mBridge);
        assertTrue(first.isPending());
        assertTrue(second.isPending());
        assertTrue(tokenPromise.isPending());
        assertTrue(allTokensPromise.isPending());

        mTokenTracker.destroy();
        RobolectricUtil.runAllBackgroundAndUi();

        assertTrue(first.isRejected());
        assertTrue(second.isRejected());
        assertTrue(tokenPromise.isFulfilled());
        assertNull(tokenPromise.getResult());
        assertTrue(allTokensPromise.isFulfilled());
        assertTrue(allTokensPromise.getResult().isEmpty());
        verify(mBridge, never()).setTokenMappings(any(), any());

        // A late callback from the in-flight write should be ignored without crashing.
        resolveWriteCallback(/* didSucceed= */ true);
        verify(mBridge, never()).setTokenMappings(any(), any());
    }

    private void resolveLoadCallback(Map<String, String> initialMappings) {
        mLoadCallbackCaptor.getValue().onResult(new HashMap<>(initialMappings));
        RobolectricUtil.runAllBackgroundAndUi();
    }

    private void resolveWriteCallback(boolean didSucceed) {
        mWriteCallbackCaptor.getValue().onResult(didSucceed);
        RobolectricUtil.runAllBackgroundAndUi();
    }
}
