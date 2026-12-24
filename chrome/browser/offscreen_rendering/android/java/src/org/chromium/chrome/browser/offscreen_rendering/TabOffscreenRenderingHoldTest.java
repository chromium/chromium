// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.offscreen_rendering;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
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

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.content_public.browser.WebContents;

/** Unit tests for {@link TabOffscreenRenderingHold}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabOffscreenRenderingHoldTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private OffscreenRenderingManager mManager;
    @Mock private OffscreenRenderingManager.Hold mHold;
    @Mock private Tab mTab;
    @Mock private WebContents mWebContents;
    @Mock private Runnable mOnClosed;
    @Captor private ArgumentCaptor<TabObserver> mTabObserverCaptor;

    @Before
    public void setUp() {
        OffscreenRenderingManager.setInstanceForTesting(mManager);
    }

    private void stubAcquireSuccess() {
        when(mTab.getWebContents()).thenReturn(mWebContents);
        when(mManager.acquire(mWebContents, 800, 600, OffscreenRenderingCaller.TAB_PICKER))
                .thenReturn(mHold);
    }

    @Test
    public void testAcquire_returnsNullWhenInvalidOrManagerReturnsNull() {
        when(mTab.isDestroyed()).thenReturn(true);
        assertNull(
                TabOffscreenRenderingHold.acquire(
                        mTab, 800, 600, OffscreenRenderingCaller.TAB_PICKER, mOnClosed));

        when(mTab.isDestroyed()).thenReturn(false);
        when(mTab.isClosing()).thenReturn(true);
        assertNull(
                TabOffscreenRenderingHold.acquire(
                        mTab, 800, 600, OffscreenRenderingCaller.TAB_PICKER, mOnClosed));

        when(mTab.isClosing()).thenReturn(false);
        when(mTab.getWebContents()).thenReturn(null);
        assertNull(
                TabOffscreenRenderingHold.acquire(
                        mTab, 800, 600, OffscreenRenderingCaller.TAB_PICKER, mOnClosed));

        when(mTab.getWebContents()).thenReturn(mWebContents);
        when(mWebContents.isDestroyed()).thenReturn(true);
        assertNull(
                TabOffscreenRenderingHold.acquire(
                        mTab, 800, 600, OffscreenRenderingCaller.TAB_PICKER, mOnClosed));

        when(mWebContents.isDestroyed()).thenReturn(false);
        when(mManager.acquire(mWebContents, 800, 600, OffscreenRenderingCaller.TAB_PICKER))
                .thenReturn(null);
        assertNull(
                TabOffscreenRenderingHold.acquire(
                        mTab, 800, 600, OffscreenRenderingCaller.TAB_PICKER, mOnClosed));

        verify(mTab, never()).addObserver(any());
        verify(mOnClosed, never()).run();
    }

    @Test
    public void testAcquire_returnsNullWhenTabAlreadyClosing() {
        when(mTab.isClosing()).thenReturn(true);

        assertNull(
                TabOffscreenRenderingHold.acquire(
                        mTab, 800, 600, OffscreenRenderingCaller.TAB_PICKER, mOnClosed));

        verify(mManager, never()).acquire(any(), anyInt(), anyInt(), anyInt());
        verify(mTab, never()).addObserver(any());
        verify(mOnClosed, never()).run();
    }

    @Test
    public void testAcquire_closesHoldIfTabStartsClosingDuringAcquire() {
        stubAcquireSuccess();
        when(mTab.isClosing()).thenReturn(false, true);

        assertNull(
                TabOffscreenRenderingHold.acquire(
                        mTab, 800, 600, OffscreenRenderingCaller.TAB_PICKER, mOnClosed));

        verify(mHold).close();
        verify(mTab, never()).addObserver(any());
        verify(mOnClosed, never()).run();
    }

    @Test
    public void testClose_isIdempotentAndInvokesOnClosedOnce() {
        stubAcquireSuccess();
        when(mHold.isActive()).thenReturn(true);
        TabOffscreenRenderingHold tabHold =
                TabOffscreenRenderingHold.acquire(
                        mTab, 800, 600, OffscreenRenderingCaller.TAB_PICKER, mOnClosed);
        assertNotNull(tabHold);
        assertTrue(tabHold.isActive());
        verify(mTab).addObserver(mTabObserverCaptor.capture());

        tabHold.close();
        tabHold.close();

        assertFalse(tabHold.isActive());
        verify(mTab, times(1)).removeObserver(mTabObserverCaptor.getValue());
        verify(mHold, times(1)).close();
        verify(mOnClosed, times(1)).run();
    }

    @Test
    public void testIsActive_reflectsUnderlyingHold() {
        stubAcquireSuccess();
        when(mHold.isActive()).thenReturn(true);
        TabOffscreenRenderingHold tabHold =
                TabOffscreenRenderingHold.acquire(
                        mTab, 800, 600, OffscreenRenderingCaller.TAB_PICKER, /* onClosed= */ null);
        assertNotNull(tabHold);
        assertTrue(tabHold.isActive());

        when(mHold.isActive()).thenReturn(false);
        assertFalse(tabHold.isActive());

        tabHold.close();
        verify(mHold).close();
    }

    @Test
    public void testOnClosingStateChanged_closesOnlyWhenClosingTrue() {
        stubAcquireSuccess();
        when(mHold.isActive()).thenReturn(true);
        TabOffscreenRenderingHold tabHold =
                TabOffscreenRenderingHold.acquire(
                        mTab, 800, 600, OffscreenRenderingCaller.TAB_PICKER, mOnClosed);
        assertNotNull(tabHold);
        verify(mTab).addObserver(mTabObserverCaptor.capture());
        TabObserver observer = mTabObserverCaptor.getValue();

        observer.onClosingStateChanged(mTab, /* closing= */ false);
        assertTrue(tabHold.isActive());
        verify(mHold, never()).close();
        verify(mOnClosed, never()).run();

        observer.onClosingStateChanged(mTab, /* closing= */ true);
        assertFalse(tabHold.isActive());
        verify(mTab).removeObserver(observer);
        verify(mHold).close();
        verify(mOnClosed).run();
    }

    @Test
    public void testOnDestroyed_closesHoldAndRemovesObserver() {
        stubAcquireSuccess();
        TabOffscreenRenderingHold tabHold =
                TabOffscreenRenderingHold.acquire(
                        mTab, 800, 600, OffscreenRenderingCaller.TAB_PICKER, mOnClosed);
        assertNotNull(tabHold);
        verify(mTab).addObserver(mTabObserverCaptor.capture());
        TabObserver observer = mTabObserverCaptor.getValue();

        observer.onDestroyed(mTab);

        assertFalse(tabHold.isActive());
        verify(mTab).removeObserver(observer);
        verify(mHold).close();
        verify(mOnClosed).run();
        verify(mManager, times(1)).acquire(any(), anyInt(), anyInt(), anyInt());
    }
}
