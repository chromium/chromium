// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.usage_stats;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.atLeast;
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

import org.chromium.base.Callback;
import org.chromium.base.Promise;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.concurrent.atomic.AtomicReference;

/** Unit tests for EventTracker. */
@RunWith(BaseRobolectricTestRunner.class)
public class EventTrackerTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private UsageStatsBridge mBridge;

    @Captor
    private ArgumentCaptor<Callback<List<WebsiteEventProtos.WebsiteEvent>>> mLoadCallbackCaptor;

    @Captor private ArgumentCaptor<Callback<Boolean>> mWriteCallbackCaptor;
    @Captor private ArgumentCaptor<Callback<Boolean>> mDeleteCallbackCaptor;
    @Captor private ArgumentCaptor<String[]> mDeletedDomainsListCaptor;

    private EventTracker mEventTracker;

    @Before
    public void setUp() {
        mEventTracker = new EventTracker(mBridge);
        verify(mBridge, times(1)).getAllEvents(mLoadCallbackCaptor.capture());
    }

    @Test
    public void testRangeQueries() {
        resolveLoadCallback();
        addEntries(100, 2L, 1L, "");
        mEventTracker
                .queryWebsiteEvents(0L, 50L)
                .then(
                        (result) -> {
                            assertEquals(25, result.size());
                        });
        mEventTracker
                .queryWebsiteEvents(0L, 49L)
                .then(
                        (result) -> {
                            assertEquals(24, result.size());
                        });
        mEventTracker
                .queryWebsiteEvents(0L, 51L)
                .then(
                        (result) -> {
                            assertEquals(25, result.size());
                        });
        mEventTracker
                .queryWebsiteEvents(0L, 1000L)
                .then(
                        (result) -> {
                            assertEquals(100, result.size());
                        });
        mEventTracker
                .queryWebsiteEvents(1L, 99L)
                .then(
                        (result) -> {
                            assertEquals(49, result.size());
                        });
        RobolectricUtil.runAllBackgroundAndUi();
    }

    @Test
    public void testClearAll() {
        resolveLoadCallback();
        addEntries(100, 1L, 0L, "");
        mEventTracker
                .clearAll()
                .then(
                        (dummy) -> {
                            mEventTracker
                                    .queryWebsiteEvents(0L, 1000L)
                                    .then(
                                            (result) -> {
                                                assertEquals(0, result.size());
                                            });
                        });
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mBridge, times(1)).deleteAllEvents(mDeleteCallbackCaptor.capture());
        resolveDeleteCallback();
        RobolectricUtil.runAllBackgroundAndUi();
    }

    @Test
    public void testClearRange() {
        resolveLoadCallback();
        addEntries(100, 1L, 0L, "");
        mEventTracker
                .clearRange(0L, 50L)
                .then(
                        (dummy) -> {
                            mEventTracker
                                    .queryWebsiteEvents(0L, 50L)
                                    .then(
                                            (result) -> {
                                                assertEquals(0, result.size());
                                            });
                            mEventTracker
                                    .queryWebsiteEvents(50L, 1000L)
                                    .then(
                                            (result) -> {
                                                assertEquals(50, result.size());
                                            });
                        });
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mBridge, times(1))
                .deleteEventsInRange(eq(0L), eq(50L), mDeleteCallbackCaptor.capture());
        resolveDeleteCallback();
        RobolectricUtil.runAllBackgroundAndUi();
    }

    @Test
    public void testClearDomains() {
        resolveLoadCallback();
        addEntries(10, 1L, 0L, "a.com");
        addEntries(10, 1L, 10L, "b.com");
        addEntries(10, 1L, 20L, "c.com");
        addEntries(10, 1L, 30L, "b.com");

        List<String> deletedDomains = Arrays.asList("b.com");
        mEventTracker
                .clearDomains(deletedDomains)
                .then(
                        (dummy) -> {
                            mEventTracker
                                    .queryWebsiteEvents(0L, 40L)
                                    .then(
                                            (result) -> {
                                                assertEquals(20, result.size());
                                                for (WebsiteEvent event : result.subList(0, 10)) {
                                                    assertEquals("a.com", event.getFqdn());
                                                }
                                                for (WebsiteEvent event : result.subList(10, 20)) {
                                                    assertEquals("c.com", event.getFqdn());
                                                }
                                            });
                            mEventTracker
                                    .queryWebsiteEvents(0L, 1000L)
                                    .then(
                                            (result) -> {
                                                assertEquals(20, result.size());
                                            });
                        });
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mBridge, times(1))
                .deleteEventsWithMatchingDomains(
                        mDeletedDomainsListCaptor.capture(), mDeleteCallbackCaptor.capture());
        resolveDeleteCallback();
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(Arrays.asList(mDeletedDomainsListCaptor.getValue()), deletedDomains);
    }

    @Test
    public void testOperationsAfterBridgeDestroyed() {
        resolveLoadCallback();
        addEntries(1, 1L, 0L, "a.com");
        when(mBridge.isDestroyed()).thenReturn(true);

        AtomicReference<List<WebsiteEvent>> result = new AtomicReference<>();
        mEventTracker.queryWebsiteEvents(0L, 100L).then(result::set);
        Promise<Void> add =
                mEventTracker.addWebsiteEvent(
                        new WebsiteEvent(10L, "a.com", WebsiteEvent.EventType.START));
        Promise<Void> clearAll = mEventTracker.clearAll();
        Promise<Void> clearRange = mEventTracker.clearRange(0L, 50L);
        Promise<Void> clearDomains = mEventTracker.clearDomains(Arrays.asList("a.com"));
        RobolectricUtil.runAllBackgroundAndUi();

        assertTrue(result.get().isEmpty());
        assertTrue(add.isRejected());
        assertTrue(clearAll.isRejected());
        assertTrue(clearRange.isRejected());
        assertTrue(clearDomains.isRejected());
        verify(mBridge, never()).deleteAllEvents(any());
        verify(mBridge, never()).deleteEventsInRange(anyLong(), anyLong(), any());
        verify(mBridge, never()).deleteEventsWithMatchingDomains(any(), any());
    }

    @Test
    public void testDestroy_settlesPendingOperations() {
        AtomicReference<List<WebsiteEvent>> result = new AtomicReference<>();
        mEventTracker.queryWebsiteEvents(0L, 100L).then(result::set);
        Promise<Void> clear = mEventTracker.clearAll();

        mEventTracker.destroy();
        RobolectricUtil.runAllBackgroundAndUi();
        resolveLoadCallback();

        assertTrue(result.get().isEmpty());
        assertTrue(clear.isRejected());
        verify(mBridge, never()).deleteAllEvents(any());
    }

    private void addEntries(int quantity, long stepSize, long startTime, String fqdn) {
        for (int i = 0; i < quantity; i++) {
            mEventTracker.addWebsiteEvent(
                    new WebsiteEvent(startTime, fqdn, WebsiteEvent.EventType.START));
            RobolectricUtil.runAllBackgroundAndUi();
            verify(mBridge, atLeast(1)).addEvents(any(), mWriteCallbackCaptor.capture());

            resolveWriteCallback();
            startTime += stepSize;
        }
    }

    private void resolveLoadCallback() {
        mLoadCallbackCaptor.getValue().onResult(new ArrayList<>());
        RobolectricUtil.runAllBackgroundAndUi();
    }

    private void resolveWriteCallback() {
        mWriteCallbackCaptor.getValue().onResult(true);
        RobolectricUtil.runAllBackgroundAndUi();
    }

    private void resolveDeleteCallback() {
        mDeleteCallbackCaptor.getValue().onResult(true);
        RobolectricUtil.runAllBackgroundAndUi();
    }
}
