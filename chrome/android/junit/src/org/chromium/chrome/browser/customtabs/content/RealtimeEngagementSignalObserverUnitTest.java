// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.content;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.cc.mojom.RootScrollOffsetUpdateFrequency.ON_SCROLL_END;
import static org.chromium.chrome.browser.customtabs.content.RealtimeEngagementSignalObserver.DEFAULT_AFTER_SCROLL_END_THRESHOLD_MS;

import android.os.Bundle;
import android.os.SystemClock;

import androidx.browser.customtabs.EngagementSignalsCallback;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowSystemClock;

import org.chromium.base.UserDataHost;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.cc.mojom.RootScrollOffsetUpdateFrequency;
import org.chromium.chrome.browser.customtabs.content.RealtimeEngagementSignalObserver.ScrollState;
import org.chromium.chrome.browser.customtabs.content.TabObserverRegistrar.CustomTabTabObserver;
import org.chromium.chrome.browser.customtabs.features.TabInteractionRecorder;
import org.chromium.chrome.browser.privacy.settings.PrivacyPreferencesManagerImpl;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabHidingType;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.content.browser.GestureListenerManagerImpl;
import org.chromium.content.browser.RenderCoordinatesImpl;
import org.chromium.content_public.browser.GestureStateListener;
import org.chromium.content_public.browser.LoadCommittedDetails;
import org.chromium.content_public.browser.NavigationController;
import org.chromium.content_public.browser.NavigationEntry;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.WebContentsObserver;
import org.chromium.content_public.browser.test.mock.MockWebContents;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.function.Supplier;

/** Unit test for {@link RealtimeEngagementSignalObserver}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(shadows = {ShadowSystemClock.class})
public class RealtimeEngagementSignalObserverUnitTest {
    @Rule
    public final CustomTabActivityContentTestEnvironment env =
            new CustomTabActivityContentTestEnvironment();

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    private static final int SCROLL_EXTENT = 100;
    private static final long CURRENT_TIME_MS = 9000000L;

    RealtimeEngagementSignalObserver mEngagementSignalObserver;

    @Mock private GestureListenerManagerImpl mGestureListenerManagerImpl;
    @Mock private RenderCoordinatesImpl mRenderCoordinatesImpl;
    @Mock private PrivacyPreferencesManagerImpl mPrivacyPreferencesManagerImpl;
    @Mock private TabInteractionRecorder mTabInteractionRecorder;
    @Mock private EngagementSignalsCallback mEngagementSignalsCallback;

    @Before
    public void setUp() {
        when(mRenderCoordinatesImpl.getMaxVerticalScrollPixInt()).thenReturn(SCROLL_EXTENT);
        GestureListenerManagerImpl.setInstanceForTesting(mGestureListenerManagerImpl);
        RenderCoordinatesImpl.setInstanceForTesting(mRenderCoordinatesImpl);
        PrivacyPreferencesManagerImpl.setInstanceForTesting(mPrivacyPreferencesManagerImpl);
        TabInteractionRecorder.setInstanceForTesting(mTabInteractionRecorder);
        RealtimeEngagementSignalObserver.ScrollState.setInstanceForTesting(new ScrollState());
        doReturn(true).when(mPrivacyPreferencesManagerImpl).isUsageAndCrashReportingPermitted();
        SystemClock.setCurrentTimeMillis(CURRENT_TIME_MS);
    }

    @After
    public void tearDown() {
        RealtimeEngagementSignalObserver.ScrollState.setInstanceForTesting(null);
    }

    @Test
    public void doesNotAddListenersForSignalsIfUmaUploadIsDisabled() {
        doReturn(false).when(mPrivacyPreferencesManagerImpl).isUsageAndCrashReportingPermitted();
        initializeTabForTest();

        verify(mGestureListenerManagerImpl, never()).addListener(any(GestureStateListener.class));
    }

    @Test
    public void addsListenersForSignalsIfFeatureIsEnabled_alternativeImpl() {
        initializeTabForTest();

        verify(mGestureListenerManagerImpl)
                .addListener(any(GestureStateListener.class), eq(ON_SCROLL_END));
    }

    @Test
    public void removesGestureStateListenerWhenTabDetached() {
        initializeTabForTest();
        GestureStateListener listener = captureGestureStateListener();
        WebContentsObserver webContentsObserver = captureWebContentsObserver();
        List<TabObserver> tabObservers = captureTabObservers();
        for (TabObserver observer : tabObservers) {
            observer.onActivityAttachmentChanged(env.tabProvider.getTab(), null);
        }

        verify((MockWebContents) env.tabProvider.getTab().getWebContents())
                .removeObserver(webContentsObserver);
        verify(mGestureListenerManagerImpl).removeListener(listener);
    }

    @Test
    public void reAttachGestureStateListenerWhenTabClosed() {
        initializeTabForTest();
        GestureStateListener listener = captureGestureStateListener();
        WebContentsObserver webContentsObserver = captureWebContentsObserver();
        List<TabObserver> tabObservers = captureTabObservers();
        for (TabObserver observer : tabObservers) {
            observer.onClosingStateChanged(env.tabProvider.getTab(), /* closing= */ true);
        }

        verify((MockWebContents) env.tabProvider.getTab().getWebContents())
                .removeObserver(webContentsObserver);
        verify(mGestureListenerManagerImpl).removeListener(listener);
    }

    @Test
    public void reAttachGestureStateListenerWhenTabChanged() {
        initializeTabForTest();
        GestureStateListener listener = captureGestureStateListener();
        List<TabObserver> tabObservers = captureTabObservers();

        boolean hasCustomTabTabObserver = false;
        Tab anotherTab = env.prepareTab();
        for (TabObserver observer : tabObservers) {
            if (observer instanceof CustomTabTabObserver) {
                hasCustomTabTabObserver = true;
                ((CustomTabTabObserver) observer).onObservingDifferentTab(anotherTab);
            }
        }
        verify(mGestureListenerManagerImpl).removeListener(listener);
        assertTrue(
                "At least one CustomTabTabObserver should be captured.", hasCustomTabTabObserver);

        // Now, verify a new listener is attached.
        GestureStateListener listener2 = captureGestureStateListener();
        Assert.assertNotEquals(
                "A new listener should be created once tab swapped.", listener, listener2);
        verifyNoMemoryLeakForGestureStateListener(listener2);
    }

    @Test
    public void sendsSignalsForScrollStartThenEnd() {
        initializeTabForTest();
        GestureStateListener listener = captureGestureStateListener();

        // Start scrolling down.
        listener.onScrollStarted(0, SCROLL_EXTENT, false);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mEngagementSignalsCallback).onVerticalScrollEvent(eq(false), any(Bundle.class));
        // End scrolling at 50%.
        listener.onScrollEnded(50, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();
        // We shouldn't make any more calls.
        verify(mEngagementSignalsCallback, times(1))
                .onVerticalScrollEvent(anyBoolean(), any(Bundle.class));
    }

    @Test
    public void sendsSignalsForScrollStartDirectionChangeThenEnd() {
        initializeTabForTest();
        GestureStateListener listener = captureGestureStateListener();

        // Start by scrolling down.
        listener.onScrollStarted(0, SCROLL_EXTENT, false);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mEngagementSignalsCallback).onVerticalScrollEvent(eq(false), any(Bundle.class));
        // Change direction to up at 10%.
        listener.onVerticalScrollDirectionChanged(true, .1f);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mEngagementSignalsCallback).onVerticalScrollEvent(eq(true), any(Bundle.class));
        // Change direction to down at 5%.
        listener.onVerticalScrollDirectionChanged(false, .05f);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mEngagementSignalsCallback, times(2))
                .onVerticalScrollEvent(eq(false), any(Bundle.class));
        // End scrolling at 50%.
        listener.onScrollEnded(50, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();
        // We shouldn't make any more calls.
        verify(mEngagementSignalsCallback, times(3))
                .onVerticalScrollEvent(anyBoolean(), any(Bundle.class));
    }

    @Test
    public void doesNotSendMaxScrollSignalForZeroPercent() {
        initializeTabForTest();

        // We shouldn't make any calls.
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mEngagementSignalsCallback, never())
                .onGreatestScrollPercentageIncreased(anyInt(), any(Bundle.class));
    }

    @Test
    public void onlySendsMaxScrollSignalAfterScrollEnd() {
        initializeTabForTest();
        GestureStateListener listener = captureGestureStateListener();

        // Start by scrolling down.
        listener.onScrollStarted(0, SCROLL_EXTENT, false);
        // Scroll down to 55%.
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(55);
        listener.onScrollOffsetOrExtentChanged(55, SCROLL_EXTENT);
        // Scroll up to 30%.
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(30);
        listener.onScrollOffsetOrExtentChanged(30, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();
        // We shouldn't make any calls at this point.
        verify(mEngagementSignalsCallback, never())
                .onGreatestScrollPercentageIncreased(anyInt(), any(Bundle.class));

        // End scrolling.
        listener.onScrollEnded(30, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();
        // Now we should make the call.
        verify(mEngagementSignalsCallback, times(1))
                .onGreatestScrollPercentageIncreased(eq(55), any(Bundle.class));
    }

    @Test
    public void onlySendsMaxScrollSignalForFivesMultiples() {
        initializeTabForTest();
        GestureStateListener listener = captureGestureStateListener();

        // Start by scrolling down.
        listener.onScrollStarted(0, SCROLL_EXTENT, false);
        // Scroll down to 3%.
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(3);
        listener.onScrollOffsetOrExtentChanged(3, SCROLL_EXTENT);
        // End scrolling.
        listener.onScrollEnded(3, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();
        // We shouldn't make any calls at this point.
        verify(mEngagementSignalsCallback, never())
                .onGreatestScrollPercentageIncreased(anyInt(), any(Bundle.class));

        // Start scrolling down again.
        listener.onScrollStarted(3, SCROLL_EXTENT, false);
        // Scroll down to 8%.
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(8);
        listener.onScrollOffsetOrExtentChanged(8, SCROLL_EXTENT);
        // End scrolling.
        listener.onScrollEnded(8, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();
        // We should make a call for 5%.
        verify(mEngagementSignalsCallback, times(1))
                .onGreatestScrollPercentageIncreased(eq(5), any(Bundle.class));

        // Start scrolling down again.
        listener.onScrollStarted(8, SCROLL_EXTENT, false);
        // Scroll down to 94%.
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(94);
        listener.onScrollOffsetOrExtentChanged(94, SCROLL_EXTENT);
        // End scrolling.
        listener.onScrollEnded(94, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();
        // We should make a call for 90%.
        verify(mEngagementSignalsCallback, times(1))
                .onGreatestScrollPercentageIncreased(eq(90), any(Bundle.class));
    }

    @Test
    public void doesNotSendSignalForLowerPercentage() {
        initializeTabForTest();
        GestureStateListener listener = captureGestureStateListener();

        // Start by scrolling down.
        listener.onScrollStarted(0, SCROLL_EXTENT, false);
        // Scroll down to 63%.
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(63);
        listener.onScrollOffsetOrExtentChanged(63, SCROLL_EXTENT);
        // End scrolling.
        listener.onScrollEnded(63, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();
        // We should make a call for 60%.
        verify(mEngagementSignalsCallback, times(1))
                .onGreatestScrollPercentageIncreased(eq(60), any(Bundle.class));
        clearInvocations(mEngagementSignalsCallback);

        // Now scroll back up.
        listener.onScrollStarted(63, SCROLL_EXTENT, true);
        // Scroll up to 30%.
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(30);
        listener.onScrollOffsetOrExtentChanged(30, SCROLL_EXTENT);
        // End scrolling.
        listener.onScrollEnded(30, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();

        // We shouldn't make any more calls since the max didn't change.
        verify(mEngagementSignalsCallback, never())
                .onGreatestScrollPercentageIncreased(anyInt(), any(Bundle.class));
    }

    @Test
    public void doesNotSendSignalEqualToPreviousMax() {
        initializeTabForTest();
        GestureStateListener listener = captureGestureStateListener();

        // Start by scrolling down.
        listener.onScrollStarted(0, SCROLL_EXTENT, false);
        // Scroll down to 50%.
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(50);
        listener.onScrollOffsetOrExtentChanged(50, SCROLL_EXTENT);
        // End scrolling.
        listener.onScrollEnded(50, SCROLL_EXTENT);

        // Now scroll up, then back down to 50%.
        listener.onScrollStarted(50, SCROLL_EXTENT, true);
        // Scroll up to 30%.
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(30);
        listener.onScrollOffsetOrExtentChanged(30, SCROLL_EXTENT);
        // Back down to 50%.
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(50);
        listener.onScrollOffsetOrExtentChanged(50, SCROLL_EXTENT);
        // End scrolling.
        listener.onScrollEnded(50, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();

        // There should be only one call.
        verify(mEngagementSignalsCallback, times(1))
                .onGreatestScrollPercentageIncreased(eq(50), any(Bundle.class));
    }

    @Test
    public void resetsMaxOnNavigation_MainFrame_NewDocument() {
        initializeTabForTest();
        GestureStateListener gestureStateListener = captureGestureStateListener();
        WebContentsObserver webContentsObserver = captureWebContentsObserver();

        // Scroll down to 50%.
        gestureStateListener.onScrollStarted(0, SCROLL_EXTENT, false);
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(50);
        gestureStateListener.onScrollOffsetOrExtentChanged(50, SCROLL_EXTENT);
        gestureStateListener.onScrollEnded(50, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();

        // Verify 50% is reported.
        verify(mEngagementSignalsCallback)
                .onGreatestScrollPercentageIncreased(eq(50), any(Bundle.class));
        clearInvocations(mEngagementSignalsCallback);

        LoadCommittedDetails details =
                new LoadCommittedDetails(
                        0,
                        JUnitTestGURLs.URL_1,
                        false,
                        /* isSameDocument= */ false,
                        /* isMainFrame= */ true,
                        200);
        webContentsObserver.navigationEntryCommitted(details);

        // Scroll down to 10%.
        gestureStateListener.onScrollStarted(0, SCROLL_EXTENT, false);
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(10);
        gestureStateListener.onScrollOffsetOrExtentChanged(10, SCROLL_EXTENT);
        gestureStateListener.onScrollEnded(10, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();

        // Verify 10% is reported.
        verify(mEngagementSignalsCallback)
                .onGreatestScrollPercentageIncreased(eq(10), any(Bundle.class));
    }

    @Test
    public void doesNotResetMaxOnNavigation_MainFrame_SameDocument() {
        initializeTabForTest();
        GestureStateListener gestureStateListener = captureGestureStateListener();
        WebContentsObserver webContentsObserver = captureWebContentsObserver();

        // Scroll down to 30%.
        gestureStateListener.onScrollStarted(0, SCROLL_EXTENT, false);
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(30);
        gestureStateListener.onScrollOffsetOrExtentChanged(30, SCROLL_EXTENT);
        gestureStateListener.onScrollEnded(30, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();

        // Verify 30% is reported.
        verify(mEngagementSignalsCallback)
                .onGreatestScrollPercentageIncreased(eq(30), any(Bundle.class));
        clearInvocations(mEngagementSignalsCallback);

        LoadCommittedDetails details =
                new LoadCommittedDetails(
                        0,
                        JUnitTestGURLs.URL_1,
                        false,
                        /* isSameDocument= */ true,
                        /* isMainFrame= */ true,
                        200);
        webContentsObserver.navigationEntryCommitted(details);

        // Scroll down to 10%.
        gestureStateListener.onScrollStarted(0, SCROLL_EXTENT, false);
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(10);
        gestureStateListener.onScrollOffsetOrExtentChanged(10, SCROLL_EXTENT);
        gestureStateListener.onScrollEnded(10, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();

        // Verify % isn't reported.
        verify(mEngagementSignalsCallback, never())
                .onGreatestScrollPercentageIncreased(anyInt(), any(Bundle.class));
    }

    @Test
    public void doesNotResetMaxOnNavigation_SubFrame_NewDocument() {
        initializeTabForTest();
        GestureStateListener gestureStateListener = captureGestureStateListener();
        WebContentsObserver webContentsObserver = captureWebContentsObserver();

        // Scroll down to 90%.
        gestureStateListener.onScrollStarted(0, SCROLL_EXTENT, false);
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(90);
        gestureStateListener.onScrollOffsetOrExtentChanged(90, SCROLL_EXTENT);
        gestureStateListener.onScrollEnded(90, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();

        // Verify 90% is reported.
        verify(mEngagementSignalsCallback)
                .onGreatestScrollPercentageIncreased(eq(90), any(Bundle.class));
        clearInvocations(mEngagementSignalsCallback);

        LoadCommittedDetails details =
                new LoadCommittedDetails(
                        0,
                        JUnitTestGURLs.URL_1,
                        false,
                        /* isSameDocument= */ false,
                        /* isMainFrame= */ false,
                        200);
        webContentsObserver.navigationEntryCommitted(details);

        // Scroll down to 50%.
        gestureStateListener.onScrollStarted(0, SCROLL_EXTENT, false);
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(50);
        gestureStateListener.onScrollOffsetOrExtentChanged(50, SCROLL_EXTENT);
        gestureStateListener.onScrollEnded(50, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();

        // Verify % isn't reported.
        verify(mEngagementSignalsCallback, never())
                .onGreatestScrollPercentageIncreased(anyInt(), any(Bundle.class));
    }

    @Test
    public void resetsMaxOnTabChange() {
        initializeTabForTest();
        GestureStateListener gestureStateListener = captureGestureStateListener();

        // Scroll down to 50%.
        gestureStateListener.onScrollStarted(0, SCROLL_EXTENT, false);
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(50);
        gestureStateListener.onScrollOffsetOrExtentChanged(50, SCROLL_EXTENT);
        gestureStateListener.onScrollEnded(50, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();

        // Verify 50% is reported.
        verify(mEngagementSignalsCallback)
                .onGreatestScrollPercentageIncreased(eq(50), any(Bundle.class));
        clearInvocations(mEngagementSignalsCallback);

        // Change tabs.
        mEngagementSignalObserver.onHidden(env.tabProvider.getTab(), TabHidingType.CHANGED_TABS);

        // Scroll down to 10%.
        gestureStateListener.onScrollStarted(0, SCROLL_EXTENT, false);
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(10);
        gestureStateListener.onScrollOffsetOrExtentChanged(10, SCROLL_EXTENT);
        gestureStateListener.onScrollEnded(10, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();

        // Verify 10% is reported.
        verify(mEngagementSignalsCallback)
                .onGreatestScrollPercentageIncreased(eq(10), any(Bundle.class));
    }

    @Test
    public void sendsSignalWithAlternativeImpl_updateBeforeEnd() {
        initializeTabForTest();
        GestureStateListener listener = captureGestureStateListener(ON_SCROLL_END);

        // Start by scrolling down.
        listener.onScrollStarted(0, SCROLL_EXTENT, false);
        // Scroll down to 24%
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(24);
        listener.onScrollOffsetOrExtentChanged(24, SCROLL_EXTENT);
        // End scrolling.
        listener.onScrollEnded(24, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();
        // We should make a call with 20.
        verify(mEngagementSignalsCallback)
                .onGreatestScrollPercentageIncreased(eq(20), any(Bundle.class));
    }

    @Test
    public void sendsSignalWithAlternativeImpl_updateAfterEnd() {
        initializeTabForTest();
        GestureStateListener listener = captureGestureStateListener(ON_SCROLL_END);

        // Start by scrolling down.
        listener.onScrollStarted(0, SCROLL_EXTENT, false);
        // End scrolling.
        listener.onScrollEnded(0, SCROLL_EXTENT);
        // Send the signal for 24% 10ms after the scroll ended.
        advanceTime(10);
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(24);
        listener.onScrollOffsetOrExtentChanged(24, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();
        // We should make a call with 20.
        verify(mEngagementSignalsCallback)
                .onGreatestScrollPercentageIncreased(eq(20), any(Bundle.class));
        // Any update after this will be ignored.
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(25);
        listener.onScrollOffsetOrExtentChanged(25, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mEngagementSignalsCallback, never())
                .onGreatestScrollPercentageIncreased(eq(25), any(Bundle.class));
    }

    @Test
    public void doesNotSendLowerPercentWithAlternativeImpl() {
        initializeTabForTest();
        GestureStateListener listener = captureGestureStateListener(ON_SCROLL_END);

        // Start by scrolling down.
        listener.onScrollStarted(24, SCROLL_EXTENT, false);
        // End scrolling.
        listener.onScrollEnded(55, SCROLL_EXTENT);
        // Send the signal for 55% 10ms after the scroll ended.
        advanceTime(15);
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(55);
        listener.onScrollOffsetOrExtentChanged(55, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();
        // We should make a call with 55.
        verify(mEngagementSignalsCallback)
                .onGreatestScrollPercentageIncreased(eq(55), any(Bundle.class));

        // Scroll back up to 20%.
        listener.onScrollStarted(55, SCROLL_EXTENT, true);
        listener.onScrollEnded(20, SCROLL_EXTENT);
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(20);
        listener.onScrollOffsetOrExtentChanged(20, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();
        // We shouldn't make any other calls (after the one from above).
        verify(mEngagementSignalsCallback, times(1))
                .onGreatestScrollPercentageIncreased(anyInt(), any(Bundle.class));
    }

    @Test
    public void doNotSendSignalWithAlternativeImplAfterThreshold() {
        initializeTabForTest();
        GestureStateListener listener = captureGestureStateListener(ON_SCROLL_END);

        // Start by scrolling down.
        listener.onScrollStarted(59, SCROLL_EXTENT, false);
        // End scrolling.
        listener.onScrollEnded(59, SCROLL_EXTENT);
        // Send the signal for 59% 18ms outside the threshold.
        advanceTime(DEFAULT_AFTER_SCROLL_END_THRESHOLD_MS + 18);
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(59);
        listener.onScrollOffsetOrExtentChanged(59, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();
        // We shouldn't make a call since the call was outside the threshold.
        verify(mEngagementSignalsCallback, never())
                .onGreatestScrollPercentageIncreased(anyInt(), any(Bundle.class));
    }

    @Test
    public void doNotSendSignalWithAlternativeImplIfScrollStartReceived() {
        initializeTabForTest();
        GestureStateListener listener = captureGestureStateListener(ON_SCROLL_END);

        // Start by scrolling down.
        listener.onScrollStarted(30, SCROLL_EXTENT, false);
        // End scrolling.
        listener.onScrollEnded(30, SCROLL_EXTENT);
        // Start scrolling again after 10ms
        advanceTime(10);
        listener.onScrollStarted(30, SCROLL_EXTENT, false);
        // Send update after 5ms
        advanceTime(5);
        listener.onScrollOffsetOrExtentChanged(50, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();
        // We shouldn't make a call since the call came after a new scroll started.
        verify(mEngagementSignalsCallback, never())
                .onGreatestScrollPercentageIncreased(anyInt(), any(Bundle.class));
    }

    @Test
    public void onAllTabsClosed_hadInteraction_sendsOnSessionEnded() {
        initializeTabForTest();
        doReturn(false).when(mTabInteractionRecorder).didGetUserInteraction();
        Tab tab = createNewTab();
        mEngagementSignalObserver.onObservingDifferentTab(tab);
        doReturn(true).when(mTabInteractionRecorder).didGetUserInteraction();
        // Close all tabs.
        mEngagementSignalObserver.onClosingStateChanged(tab, true);
        doReturn(false).when(mTabInteractionRecorder).didGetUserInteraction();
        mEngagementSignalObserver.onClosingStateChanged(env.tabProvider.getTab(), true);
        mEngagementSignalObserver.onAllTabsClosed();

        RobolectricUtil.runAllBackgroundAndUi();
        verify(mEngagementSignalsCallback, times(1)).onSessionEnded(eq(true), any(Bundle.class));
    }

    @Test
    public void onAllTabsClosed_hadInteractionButIncognito_sendsOnSessionEnded() {
        initializeTabForTest();
        doReturn(false).when(mTabInteractionRecorder).didGetUserInteraction();
        Tab tab = createNewTab();
        // Turn on Incognito.
        doReturn(true).when(tab).isOffTheRecord();
        mEngagementSignalObserver.onObservingDifferentTab(tab);
        // User interacted.
        doReturn(true).when(mTabInteractionRecorder).didGetUserInteraction();
        // Close all tabs.
        mEngagementSignalObserver.onClosingStateChanged(tab, true);
        doReturn(false).when(mTabInteractionRecorder).didGetUserInteraction();
        mEngagementSignalObserver.onClosingStateChanged(env.tabProvider.getTab(), true);
        mEngagementSignalObserver.onAllTabsClosed();
        RobolectricUtil.runAllBackgroundAndUi();

        // didUserInteract is false, even though they did
        verify(mEngagementSignalsCallback, times(1)).onSessionEnded(eq(false), any(Bundle.class));
    }

    @Test
    public void onAllTabsClosed_hadInteractionButUmaUploadDisabled_sendsOnSessionEnded() {
        initializeTabForTest();
        doReturn(false).when(mTabInteractionRecorder).didGetUserInteraction();
        Tab tab = createNewTab();
        // Disable UMA upload.
        doReturn(false).when(mPrivacyPreferencesManagerImpl).isUsageAndCrashReportingPermitted();
        mEngagementSignalObserver.onObservingDifferentTab(tab);
        // User interacted.
        doReturn(true).when(mTabInteractionRecorder).didGetUserInteraction();
        // Close all tabs.
        mEngagementSignalObserver.onClosingStateChanged(tab, true);
        doReturn(false).when(mTabInteractionRecorder).didGetUserInteraction();
        mEngagementSignalObserver.onClosingStateChanged(env.tabProvider.getTab(), true);
        mEngagementSignalObserver.onAllTabsClosed();
        RobolectricUtil.runAllBackgroundAndUi();

        // didUserInteract is false, even though they did
        verify(mEngagementSignalsCallback, times(1)).onSessionEnded(eq(false), any(Bundle.class));
    }

    @Test
    public void onAllTabsClosed_hadNoInteraction_sendsOnSessionEnded() {
        initializeTabForTest();
        doReturn(false).when(mTabInteractionRecorder).didGetUserInteraction();
        Tab tab = createNewTab();
        mEngagementSignalObserver.onObservingDifferentTab(tab);
        // Close all tabs.
        mEngagementSignalObserver.onClosingStateChanged(tab, true);
        mEngagementSignalObserver.onClosingStateChanged(env.tabProvider.getTab(), true);
        mEngagementSignalObserver.onAllTabsClosed();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mEngagementSignalsCallback, times(1)).onSessionEnded(eq(false), any(Bundle.class));
    }

    @Test
    public void onAllTabsClosed_suspended_doesNotSendOnSessionEnded() {
        initializeTabForTest();
        mEngagementSignalObserver.suppressNextSessionEndedCall();
        doReturn(false).when(mTabInteractionRecorder).didGetUserInteraction();
        Tab tab = createNewTab();
        mEngagementSignalObserver.onObservingDifferentTab(tab);
        // Close all tabs.
        mEngagementSignalObserver.onClosingStateChanged(tab, true);
        mEngagementSignalObserver.onClosingStateChanged(env.tabProvider.getTab(), true);
        mEngagementSignalObserver.onAllTabsClosed();

        RobolectricUtil.runAllBackgroundAndUi();
        verify(mEngagementSignalsCallback, never()).onSessionEnded(eq(false), any(Bundle.class));

        // We should only suspend for one call.
        assertFalse(mEngagementSignalObserver.getSuspendSessionEndedForTesting());
    }

    @Test
    public void onDestroyed_hadInteraction_sendsOnSessionEnded() {
        initializeTabForTest();
        doReturn(false).when(mTabInteractionRecorder).didGetUserInteraction();
        Tab tab = createNewTab();
        mEngagementSignalObserver.onObservingDifferentTab(tab);
        // User interacted.
        doReturn(true).when(mTabInteractionRecorder).didGetUserInteraction();
        // Tab destroyed.
        mEngagementSignalObserver.onDestroyed(tab);
        RobolectricUtil.runAllBackgroundAndUi();

        // didUserInteract is true.
        verify(mEngagementSignalsCallback, times(1)).onSessionEnded(eq(true), any(Bundle.class));
    }

    @Test
    public void onDestroyed_hadInteractionButIncognito_sendsOnSessionEnded() {
        initializeTabForTest();
        doReturn(false).when(mTabInteractionRecorder).didGetUserInteraction();
        Tab tab = createNewTab();
        // Turn on Incognito.
        doReturn(true).when(tab).isOffTheRecord();
        mEngagementSignalObserver.onObservingDifferentTab(tab);
        // User interacted.
        doReturn(true).when(mTabInteractionRecorder).didGetUserInteraction();
        // Tab destroyed.
        mEngagementSignalObserver.onDestroyed(tab);
        RobolectricUtil.runAllBackgroundAndUi();

        // didUserInteract is false, but they did.
        verify(mEngagementSignalsCallback, times(1)).onSessionEnded(eq(false), any(Bundle.class));
    }

    @Test
    public void onDestroyed_hadInteractionButUmaUploadDisabled_sendsOnSessionEnded() {
        initializeTabForTest();
        doReturn(false).when(mTabInteractionRecorder).didGetUserInteraction();
        Tab tab = createNewTab();
        // Disable UMA upload.
        doReturn(false).when(mPrivacyPreferencesManagerImpl).isUsageAndCrashReportingPermitted();
        mEngagementSignalObserver.onObservingDifferentTab(tab);
        // User interacted.
        doReturn(true).when(mTabInteractionRecorder).didGetUserInteraction();
        // Tab destroyed.
        mEngagementSignalObserver.onDestroyed(tab);
        RobolectricUtil.runAllBackgroundAndUi();

        // didUserInteract is false, but they did.
        verify(mEngagementSignalsCallback, times(1)).onSessionEnded(eq(false), any(Bundle.class));
    }

    @Test
    public void onDestroyed_suspended_doesNotSendOnSessionEnded() {
        initializeTabForTest();
        // Suspend.
        mEngagementSignalObserver.suppressNextSessionEndedCall();
        doReturn(false).when(mTabInteractionRecorder).didGetUserInteraction();
        Tab tab = createNewTab();
        mEngagementSignalObserver.onObservingDifferentTab(tab);
        // Tab destroyed.
        mEngagementSignalObserver.onDestroyed(tab);
        RobolectricUtil.runAllBackgroundAndUi();

        // onSessionEnded not fired.
        verify(mEngagementSignalsCallback, never()).onSessionEnded(eq(false), any(Bundle.class));

        // We should only suspend for one call.
        assertFalse(mEngagementSignalObserver.getSuspendSessionEndedForTesting());
    }

    @Test
    public void pauseAndUnpauseSignalsOnPageWithTextFragment() {
        initializeTabForTest();
        GestureStateListener listener = captureGestureStateListener(ON_SCROLL_END);
        WebContentsObserver webContentsObserver = captureWebContentsObserver();

        // Navigate to a URL with text fragment.
        var navigationHandle = createNavigationHandle(JUnitTestGURLs.TEXT_FRAGMENT_URL);
        webContentsObserver.didFinishNavigationInPrimaryMainFrame(navigationHandle);

        // Do a scroll.
        listener.onScrollStarted(0, SCROLL_EXTENT, false);
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(24);
        listener.onScrollOffsetOrExtentChanged(24, SCROLL_EXTENT);
        listener.onScrollEnded(24, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();
        // We shouldn't get scroll signals.
        verify(mEngagementSignalsCallback, never())
                .onVerticalScrollEvent(anyBoolean(), any(Bundle.class));
        verify(mEngagementSignalsCallback, never())
                .onGreatestScrollPercentageIncreased(anyInt(), any(Bundle.class));

        // Navigate back to a URL with no text fragment.
        var navigationHandle2 = createNavigationHandle(JUnitTestGURLs.HTTP_URL);
        webContentsObserver.didFinishNavigationInPrimaryMainFrame(navigationHandle2);

        // Do a scroll.
        listener.onScrollStarted(24, SCROLL_EXTENT, false);
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(50);
        listener.onScrollOffsetOrExtentChanged(50, SCROLL_EXTENT);
        listener.onScrollEnded(50, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();
        // We should normally get signals.
        verify(mEngagementSignalsCallback).onVerticalScrollEvent(eq(false), any(Bundle.class));
        verify(mEngagementSignalsCallback)
                .onGreatestScrollPercentageIncreased(eq(50), any(Bundle.class));
    }

    @Test
    @SuppressWarnings("DirectInvocationOnMock")
    public void pauseSignalsWhenLastCommittedUrlHasTextFragment() {
        Tab initialTab = env.prepareTab();
        // The visible URL reflects a pending navigation without a text fragment, but the last
        // committed page still has one.
        when(env.webContents.getVisibleUrl()).thenReturn(JUnitTestGURLs.HTTP_URL);
        when(env.webContents.getLastCommittedUrl()).thenReturn(JUnitTestGURLs.TEXT_FRAGMENT_URL);
        doAnswer(
                        invocation -> {
                            CustomTabTabObserver observer = invocation.getArgument(0);
                            initialTab.addObserver(observer);
                            observer.onAttachedToInitialTab(initialTab);
                            return null;
                        })
                .when(env.tabObserverRegistrar)
                .registerActivityTabObserver(any());
        mEngagementSignalObserver =
                new RealtimeEngagementSignalObserver(
                        env.tabObserverRegistrar,
                        env.session.getToken(),
                        mEngagementSignalsCallback,
                        /* hadScrollDown= */ false);
        env.tabProvider.setInitialTab(initialTab, TabCreationMode.DEFAULT);

        GestureStateListener listener = captureGestureStateListener();

        // Do a scroll.
        listener.onScrollStarted(0, SCROLL_EXTENT, false);
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(50);
        listener.onScrollOffsetOrExtentChanged(50, SCROLL_EXTENT);
        listener.onScrollEnded(50, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();
        // We shouldn't get scroll signals because the committed page has a text fragment.
        verify(mEngagementSignalsCallback, never())
                .onVerticalScrollEvent(anyBoolean(), any(Bundle.class));
        verify(mEngagementSignalsCallback, never())
                .onGreatestScrollPercentageIncreased(anyInt(), any(Bundle.class));
    }

    @Test
    public void keepSignalsPausedAfterSameDocumentNavigation() {
        initializeTabForTest();
        GestureStateListener listener = captureGestureStateListener(ON_SCROLL_END);
        WebContentsObserver webContentsObserver = captureWebContentsObserver();

        // Navigate to a URL with text fragment.
        var navigationHandle = createNavigationHandle(JUnitTestGURLs.TEXT_FRAGMENT_URL);
        webContentsObserver.didFinishNavigationInPrimaryMainFrame(navigationHandle);

        // Same-document navigation to a URL with no text fragment.
        var navigationHandle2 =
                createNavigationHandle(JUnitTestGURLs.HTTP_URL, /* isSameDocument= */ true);
        webContentsObserver.didFinishNavigationInPrimaryMainFrame(navigationHandle2);

        // Do a scroll.
        listener.onScrollStarted(0, SCROLL_EXTENT, false);
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(50);
        listener.onScrollOffsetOrExtentChanged(50, SCROLL_EXTENT);
        listener.onScrollEnded(50, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();
        // We shouldn't get scroll signals.
        verify(mEngagementSignalsCallback, never())
                .onVerticalScrollEvent(anyBoolean(), any(Bundle.class));
        verify(mEngagementSignalsCallback, never())
                .onGreatestScrollPercentageIncreased(anyInt(), any(Bundle.class));
    }

    @Test
    public void pauseAndUnpauseSignalsOnPageWithFragment() {
        initializeTabForTest();
        GestureStateListener listener = captureGestureStateListener(ON_SCROLL_END);
        WebContentsObserver webContentsObserver = captureWebContentsObserver();

        // Navigate to a URL with an element fragment.
        var navigationHandle = createNavigationHandle(new GURL("https://www.example.com/#target"));
        webContentsObserver.didFinishNavigationInPrimaryMainFrame(navigationHandle);

        // Do a scroll.
        listener.onScrollStarted(0, SCROLL_EXTENT, false);
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(24);
        listener.onScrollOffsetOrExtentChanged(24, SCROLL_EXTENT);
        listener.onScrollEnded(24, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();
        // We shouldn't get scroll signals.
        verify(mEngagementSignalsCallback, never())
                .onVerticalScrollEvent(anyBoolean(), any(Bundle.class));
        verify(mEngagementSignalsCallback, never())
                .onGreatestScrollPercentageIncreased(anyInt(), any(Bundle.class));

        // Navigate back to a URL with no fragment.
        var navigationHandle2 = createNavigationHandle(JUnitTestGURLs.HTTP_URL);
        webContentsObserver.didFinishNavigationInPrimaryMainFrame(navigationHandle2);

        // Do a scroll.
        listener.onScrollStarted(24, SCROLL_EXTENT, false);
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(50);
        listener.onScrollOffsetOrExtentChanged(50, SCROLL_EXTENT);
        listener.onScrollEnded(50, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();
        // We should normally get signals.
        verify(mEngagementSignalsCallback).onVerticalScrollEvent(eq(false), any(Bundle.class));
        verify(mEngagementSignalsCallback)
                .onGreatestScrollPercentageIncreased(eq(50), any(Bundle.class));
    }

    @Test
    public void doesNotSendSignalsBeforeDownScroll() {
        initializeTabForTest();
        GestureStateListener listener = captureGestureStateListener(ON_SCROLL_END);

        // Assume we started further down on the page and scroll up.
        listener.onScrollStarted(50, SCROLL_EXTENT, true);
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(30);
        listener.onScrollOffsetOrExtentChanged(30, SCROLL_EXTENT);
        listener.onScrollEnded(30, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();
        // We shouldn't get any signals.
        verify(mEngagementSignalsCallback, never())
                .onVerticalScrollEvent(anyBoolean(), any(Bundle.class));
        verify(mEngagementSignalsCallback, never())
                .onGreatestScrollPercentageIncreased(anyInt(), any(Bundle.class));
        // Now scroll down from here.
        listener.onScrollStarted(30, SCROLL_EXTENT, false);
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(45);
        listener.onScrollOffsetOrExtentChanged(45, SCROLL_EXTENT);
        listener.onScrollEnded(45, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();
        // We should get signals as if we've only scrolled down to this %.
        verify(mEngagementSignalsCallback).onVerticalScrollEvent(eq(false), any(Bundle.class));
        verify(mEngagementSignalsCallback)
                .onGreatestScrollPercentageIncreased(eq(45), any(Bundle.class));
    }

    @Test
    public void doesNotSendSignalsBeforeDownScroll_AfterNavigation() {
        initializeTabForTest();
        GestureStateListener listener = captureGestureStateListener(ON_SCROLL_END);

        // Scroll down.
        listener.onScrollStarted(0, SCROLL_EXTENT, false);
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(25);
        listener.onScrollOffsetOrExtentChanged(25, SCROLL_EXTENT);
        listener.onScrollEnded(25, SCROLL_EXTENT);
        // We should get signals as usual.
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mEngagementSignalsCallback).onVerticalScrollEvent(eq(false), any(Bundle.class));
        verify(mEngagementSignalsCallback)
                .onGreatestScrollPercentageIncreased(eq(25), any(Bundle.class));
        // Now, navigate to another page.
        WebContentsObserver webContentsObserver = captureWebContentsObserver();
        LoadCommittedDetails details =
                new LoadCommittedDetails(
                        0,
                        JUnitTestGURLs.URL_1,
                        false,
                        /* isSameDocument= */ false,
                        /* isMainFrame= */ true,
                        200);
        webContentsObserver.navigationEntryCommitted(details);
        // Scroll up from some point in the page, e.g. back navigation or anchor fragment on page.
        // We shouldn't get any (more) signals.
        verify(mEngagementSignalsCallback, times(1))
                .onVerticalScrollEvent(anyBoolean(), any(Bundle.class));
        verify(mEngagementSignalsCallback, times(1))
                .onGreatestScrollPercentageIncreased(anyInt(), any(Bundle.class));
    }

    @Test
    public void sendInitialOffsetUpdate_AltImplEnabled() {
        initializeTabForTest(/* hadScrollDown= */ true);
        // When the alternative impl flag is enabled, the listener should be added with
        // `ON_SCROLL_END`.
        var listener = captureGestureStateListener(ON_SCROLL_END);

        // Simulate renderer sending the offset update.
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(35);
        listener.onScrollOffsetOrExtentChanged(35, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();

        // We should get a notification since we initialized the observer class with true for
        // hadScrollDown.
        verify(mEngagementSignalsCallback)
                .onGreatestScrollPercentageIncreased(eq(35), any(Bundle.class));
    }

    @Test
    public void collectUserInteraction_hasInteraction() {
        initializeTabForTest();
        Tab tab = createNewTab();
        when(mTabInteractionRecorder.didGetUserInteraction()).thenReturn(true);

        assertFalse(mEngagementSignalObserver.getDidGetUserInteractionForTesting());

        mEngagementSignalObserver.collectUserInteraction(tab);

        assertTrue(mEngagementSignalObserver.getDidGetUserInteractionForTesting());
    }

    @Test
    public void collectUserInteraction_hasNoInteraction() {
        initializeTabForTest();
        Tab tab = createNewTab();
        when(mTabInteractionRecorder.didGetUserInteraction()).thenReturn(false);

        mEngagementSignalObserver.collectUserInteraction(tab);

        assertFalse(mEngagementSignalObserver.getDidGetUserInteractionForTesting());
    }

    @Test
    public void doesNotThrowExceptionWhenTabWebContentsIsNullOnScrollOffsetChanged() {
        initializeTabForTest();
        GestureStateListener listener = captureGestureStateListener(ON_SCROLL_END);

        Tab tab = env.tabProvider.getTab();
        when(tab.getWebContents()).thenReturn(null);

        // Invoking onScrollOffsetOrExtentChanged when tab.getWebContents() is null should return
        // early without throwing a NullPointerException.
        listener.onScrollOffsetOrExtentChanged(50, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mEngagementSignalsCallback, never())
                .onGreatestScrollPercentageIncreased(anyInt(), any(Bundle.class));
    }

    @Test
    public void keepsSignalsPausedAcrossObserverRecreationAfterReplaceState() {
        ScrollState.setInstanceForTesting(null);
        initializeTabForTest();
        FakeNavigationEntryStore entries = attachFakeNavigationEntries(env.webContents);
        WebContentsObserver webContentsObserver = captureWebContentsObserver();

        entries.commitNewEntry(JUnitTestGURLs.TEXT_FRAGMENT_URL);
        webContentsObserver.didFinishNavigationInPrimaryMainFrame(
                createNavigationHandle(JUnitTestGURLs.TEXT_FRAGMENT_URL));

        entries.replaceStateEntry(JUnitTestGURLs.HTTP_URL);
        webContentsObserver.didFinishNavigationInPrimaryMainFrame(
                createNavigationHandle(JUnitTestGURLs.HTTP_URL, /* isSameDocument= */ true));

        // Recreate observer as happens when the client re-registers EngagementSignalsCallback.
        mEngagementSignalObserver.destroy();
        EngagementSignalsCallback callback2 = mock(EngagementSignalsCallback.class);
        clearInvocations(mGestureListenerManagerImpl, env.webContents);
        mEngagementSignalObserver =
                new RealtimeEngagementSignalObserver(
                        env.tabObserverRegistrar,
                        env.session.getToken(),
                        callback2,
                        /* hadScrollDown= */ false);
        GestureStateListener listener2 = captureGestureStateListener(ON_SCROLL_END);
        WebContentsObserver webContentsObserver2 = captureWebContentsObserver();

        performScroll(listener2, 50);
        verify(callback2, never()).onVerticalScrollEvent(anyBoolean(), any(Bundle.class));
        verify(callback2, never()).onGreatestScrollPercentageIncreased(anyInt(), any(Bundle.class));

        // Navigating to a clean document resumes signals.
        entries.commitNewEntry(JUnitTestGURLs.URL_1);
        webContentsObserver2.navigationEntryCommitted(
                new LoadCommittedDetails(
                        0,
                        JUnitTestGURLs.URL_1,
                        false,
                        /* isSameDocument= */ false,
                        /* isMainFrame= */ true,
                        200));
        webContentsObserver2.didFinishNavigationInPrimaryMainFrame(
                createNavigationHandle(JUnitTestGURLs.URL_1));
        performScroll(listener2, 40);
        verify(callback2).onVerticalScrollEvent(eq(false), any(Bundle.class));
        verify(callback2).onGreatestScrollPercentageIncreased(eq(40), any(Bundle.class));
    }

    @Test
    @SuppressWarnings("DirectInvocationOnMock")
    public void keepsSignalsPausedWhenObserverRegisteredLateAfterFragmentAndReplaceState() {
        ScrollState.setInstanceForTesting(null);
        Tab initialTab = env.prepareTab();
        FakeNavigationEntryStore entries = attachFakeNavigationEntries(env.webContents);
        TabObserver pauseObserver = ScrollState.getPauseStateTabObserver();

        entries.commitNewEntry(JUnitTestGURLs.TEXT_FRAGMENT_URL);
        pauseObserver.onDidFinishNavigationInPrimaryMainFrame(
                initialTab, createNavigationHandle(JUnitTestGURLs.TEXT_FRAGMENT_URL));
        entries.replaceStateEntry(JUnitTestGURLs.HTTP_URL);
        pauseObserver.onDidFinishNavigationInPrimaryMainFrame(
                initialTab,
                createNavigationHandle(JUnitTestGURLs.HTTP_URL, /* isSameDocument= */ true));

        doAnswer(
                        invocation -> {
                            CustomTabTabObserver observer = invocation.getArgument(0);
                            initialTab.addObserver(observer);
                            observer.onAttachedToInitialTab(initialTab);
                            return null;
                        })
                .when(env.tabObserverRegistrar)
                .registerActivityTabObserver(any());
        mEngagementSignalObserver =
                new RealtimeEngagementSignalObserver(
                        env.tabObserverRegistrar,
                        env.session.getToken(),
                        mEngagementSignalsCallback,
                        /* hadScrollDown= */ true);
        GestureStateListener listener = captureGestureStateListener(ON_SCROLL_END);

        // Pending initial scroll update and subsequent scrolls must both be suppressed.
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(35);
        listener.onScrollOffsetOrExtentChanged(35, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();
        performScroll(listener, 60);

        verify(mEngagementSignalsCallback, never())
                .onVerticalScrollEvent(anyBoolean(), any(Bundle.class));
        verify(mEngagementSignalsCallback, never())
                .onGreatestScrollPercentageIncreased(anyInt(), any(Bundle.class));
    }

    @Test
    public void historyBackAfterBounceAndPushStateKeepsSignalsPaused() {
        ScrollState.setInstanceForTesting(null);
        initializeTabForTest();
        FakeNavigationEntryStore entries = attachFakeNavigationEntries(env.webContents);
        GestureStateListener listener = captureGestureStateListener(ON_SCROLL_END);
        WebContentsObserver webContentsObserver = captureWebContentsObserver();

        // 1. Clean entry (index 0).
        entries.commitNewEntry(JUnitTestGURLs.URL_1);
        webContentsObserver.didFinishNavigationInPrimaryMainFrame(
                createNavigationHandle(JUnitTestGURLs.URL_1));

        // 2. Fragment entry (index 1), then pushState strips fragment (index 2).
        entries.commitNewEntry(JUnitTestGURLs.TEXT_FRAGMENT_URL);
        webContentsObserver.didFinishNavigationInPrimaryMainFrame(
                createNavigationHandle(JUnitTestGURLs.TEXT_FRAGMENT_URL));
        entries.pushStateEntry(JUnitTestGURLs.HTTP_URL);
        webContentsObserver.didFinishNavigationInPrimaryMainFrame(
                createNavigationHandle(JUnitTestGURLs.HTTP_URL, /* isSameDocument= */ true));

        // 3. Navigate away to attacker bounce page (index 3).
        entries.commitNewEntry(JUnitTestGURLs.URL_2);
        webContentsObserver.didFinishNavigationInPrimaryMainFrame(
                createNavigationHandle(JUnitTestGURLs.URL_2));

        // 4. history.back() returns to pushState'd entry (index 2) — must stay paused.
        entries.goToIndex(2);
        NavigationHandle backToFragment =
                NavigationHandle.createForTesting(
                        JUnitTestGURLs.HTTP_URL,
                        /* isInPrimaryMainFrame= */ true,
                        /* isSameDocument= */ false,
                        /* isRendererInitiated= */ false,
                        /* transition= */ 0,
                        /* hasUserGesture= */ false,
                        /* isReload= */ false,
                        /* isHistory= */ true,
                        /* isBack= */ true,
                        /* isForward= */ false,
                        /* navigationId= */ 1);
        backToFragment.callDidFinishForTesting(JUnitTestGURLs.HTTP_URL);
        webContentsObserver.didFinishNavigationInPrimaryMainFrame(backToFragment);

        performScroll(listener, 55);
        verify(mEngagementSignalsCallback, never())
                .onVerticalScrollEvent(anyBoolean(), any(Bundle.class));
        verify(mEngagementSignalsCallback, never())
                .onGreatestScrollPercentageIncreased(anyInt(), any(Bundle.class));

        // 5. Navigating back to the clean entry (index 0) resumes signals.
        entries.goToIndex(0);
        NavigationHandle backToClean =
                NavigationHandle.createForTesting(
                        JUnitTestGURLs.URL_1,
                        /* isInPrimaryMainFrame= */ true,
                        /* isSameDocument= */ false,
                        /* isRendererInitiated= */ false,
                        /* transition= */ 0,
                        /* hasUserGesture= */ false,
                        /* isReload= */ false,
                        /* isHistory= */ true,
                        /* isBack= */ true,
                        /* isForward= */ false,
                        /* navigationId= */ 2);
        backToClean.callDidFinishForTesting(JUnitTestGURLs.URL_1);
        webContentsObserver.navigationEntryCommitted(
                new LoadCommittedDetails(
                        0,
                        JUnitTestGURLs.URL_1,
                        false,
                        /* isSameDocument= */ false,
                        /* isMainFrame= */ true,
                        200));
        webContentsObserver.didFinishNavigationInPrimaryMainFrame(backToClean);

        performScroll(listener, 45);
        verify(mEngagementSignalsCallback).onVerticalScrollEvent(eq(false), any(Bundle.class));
        verify(mEngagementSignalsCallback)
                .onGreatestScrollPercentageIncreased(eq(45), any(Bundle.class));
    }

    @Test
    public void sameWebContentsOnContentChangedPreservesListenersAndSwapResetsMetrics() {
        ScrollState.setInstanceForTesting(null);
        initializeTabForTest();
        Tab tab = env.tabProvider.getTab();
        GestureStateListener listener1 = captureGestureStateListener(ON_SCROLL_END);

        // Scroll to 60% on initial WebContents.
        performScroll(listener1, 60);
        verify(mEngagementSignalsCallback)
                .onGreatestScrollPercentageIncreased(eq(60), any(Bundle.class));
        clearInvocations(mEngagementSignalsCallback, mGestureListenerManagerImpl);

        // Same-WebContents onContentChanged must short-circuit without detaching listeners.
        mEngagementSignalObserver.onContentChanged(tab);
        verify(mGestureListenerManagerImpl, never()).removeListener(any());
        verify(mGestureListenerManagerImpl, never()).addListener(any(), anyInt());

        // Swapping to a new WebContents resets ScrollState metrics atomically.
        MockWebContents newWebContents = mock(MockWebContents.class);
        NavigationController newNavController = mock(NavigationController.class);
        when(newWebContents.getNavigationController()).thenReturn(newNavController);
        when(newWebContents.getLastCommittedUrl()).thenReturn(JUnitTestGURLs.HTTP_URL);
        when(tab.getWebContents()).thenReturn(newWebContents);
        mEngagementSignalObserver.onContentChanged(tab);

        GestureStateListener listener2 = captureGestureStateListener(ON_SCROLL_END);
        // Up-scroll before first down-scroll must be ignored (proves mHadFirstDownScroll reset).
        listener2.onScrollStarted(50, SCROLL_EXTENT, /* isDirectionUp= */ true);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mEngagementSignalsCallback, never())
                .onVerticalScrollEvent(anyBoolean(), any(Bundle.class));

        // Down-scroll to 50% (< prior 60%) must report 50% (proves max percentage reset).
        performScroll(listener2, 50);
        verify(mEngagementSignalsCallback)
                .onGreatestScrollPercentageIncreased(eq(50), any(Bundle.class));
    }

    @Test
    public void multiTabSwitchPreservesPauseState() {
        ScrollState.setInstanceForTesting(null);
        initializeTabForTest();
        Tab tab1 = env.tabProvider.getTab();
        FakeNavigationEntryStore entries1 = attachFakeNavigationEntries(env.webContents);
        WebContentsObserver webContentsObserver1 = captureWebContentsObserver();

        entries1.commitNewEntry(JUnitTestGURLs.TEXT_FRAGMENT_URL);
        webContentsObserver1.didFinishNavigationInPrimaryMainFrame(
                createNavigationHandle(JUnitTestGURLs.TEXT_FRAGMENT_URL));
        entries1.replaceStateEntry(JUnitTestGURLs.HTTP_URL);
        webContentsObserver1.didFinishNavigationInPrimaryMainFrame(
                createNavigationHandle(JUnitTestGURLs.HTTP_URL, /* isSameDocument= */ true));

        // Switch to a clean second tab -> signals fire normally.
        Tab tab2 = createNewTab();
        when(tab2.getUserDataHost()).thenReturn(new UserDataHost());
        clearInvocations(mGestureListenerManagerImpl);
        mEngagementSignalObserver.onObservingDifferentTab(tab2);
        GestureStateListener listener2 = captureGestureStateListener(ON_SCROLL_END);
        performScroll(listener2, 30);
        verify(mEngagementSignalsCallback)
                .onGreatestScrollPercentageIncreased(eq(30), any(Bundle.class));
        clearInvocations(mEngagementSignalsCallback, mGestureListenerManagerImpl);

        // Switch back to tab1 -> signals stay paused.
        mEngagementSignalObserver.onObservingDifferentTab(tab1);
        GestureStateListener listener1Again = captureGestureStateListener(ON_SCROLL_END);
        performScroll(listener1Again, 45);
        verify(mEngagementSignalsCallback, never())
                .onVerticalScrollEvent(anyBoolean(), any(Bundle.class));
        verify(mEngagementSignalsCallback, never())
                .onGreatestScrollPercentageIncreased(anyInt(), any(Bundle.class));
    }

    @Test
    public void reloadKeepsSignalsPausedUnlessCrossOriginRedirectToCleanUrl() {
        ScrollState.setInstanceForTesting(null);
        initializeTabForTest();
        FakeNavigationEntryStore entries = attachFakeNavigationEntries(env.webContents);
        GestureStateListener listener = captureGestureStateListener(ON_SCROLL_END);
        WebContentsObserver webContentsObserver = captureWebContentsObserver();

        entries.commitNewEntry(JUnitTestGURLs.TEXT_FRAGMENT_URL);
        webContentsObserver.didFinishNavigationInPrimaryMainFrame(
                createNavigationHandle(JUnitTestGURLs.TEXT_FRAGMENT_URL));
        entries.replaceStateEntry(JUnitTestGURLs.HTTP_URL);
        webContentsObserver.didFinishNavigationInPrimaryMainFrame(
                createNavigationHandle(JUnitTestGURLs.HTTP_URL, /* isSameDocument= */ true));

        // Same-origin reload stays paused.
        NavigationHandle sameOriginReload =
                NavigationHandle.createForTesting(
                        JUnitTestGURLs.HTTP_URL,
                        /* isInPrimaryMainFrame= */ true,
                        /* isSameDocument= */ false,
                        /* isRendererInitiated= */ false,
                        /* transition= */ 0,
                        /* hasUserGesture= */ false,
                        /* isReload= */ true);
        sameOriginReload.callDidFinishForTesting(JUnitTestGURLs.HTTP_URL);
        webContentsObserver.didFinishNavigationInPrimaryMainFrame(sameOriginReload);
        performScroll(listener, 35);
        verify(mEngagementSignalsCallback, never())
                .onVerticalScrollEvent(anyBoolean(), any(Bundle.class));

        // Cross-origin redirect reload to clean URL reuses index 0 and clears its paused extraData.
        NavigationHandle crossOriginRedirectReload =
                NavigationHandle.createForTesting(
                        JUnitTestGURLs.HTTP_URL,
                        /* isInPrimaryMainFrame= */ true,
                        /* isSameDocument= */ false,
                        /* isRendererInitiated= */ false,
                        /* transition= */ 0,
                        /* hasUserGesture= */ false,
                        /* isReload= */ true);
        crossOriginRedirectReload.callDidRedirectForTesting(JUnitTestGURLs.URL_2);
        crossOriginRedirectReload.callDidFinishForTesting(
                JUnitTestGURLs.URL_2,
                /* hasCommitted= */ true,
                /* isSameOrigin= */ false,
                /* isErrorPage= */ false);
        entries.replaceStateEntry(JUnitTestGURLs.URL_2);
        webContentsObserver.didFinishNavigationInPrimaryMainFrame(crossOriginRedirectReload);
        Assert.assertEquals(
                "0", entries.getExtraData(0, ScrollState.ENTRY_EXTRA_DATA_SIGNALS_PAUSED_KEY));
        performScroll(listener, 40);
        verify(mEngagementSignalsCallback).onVerticalScrollEvent(eq(false), any(Bundle.class));
        verify(mEngagementSignalsCallback)
                .onGreatestScrollPercentageIncreased(eq(40), any(Bundle.class));

        // A subsequent same-origin reload of the reused clean entry stays unpaused.
        clearInvocations(mEngagementSignalsCallback);
        NavigationHandle cleanReload =
                NavigationHandle.createForTesting(
                        JUnitTestGURLs.URL_2,
                        /* isInPrimaryMainFrame= */ true,
                        /* isSameDocument= */ false,
                        /* isRendererInitiated= */ false,
                        /* transition= */ 0,
                        /* hasUserGesture= */ false,
                        /* isReload= */ true);
        cleanReload.callDidFinishForTesting(JUnitTestGURLs.URL_2);
        webContentsObserver.didFinishNavigationInPrimaryMainFrame(cleanReload);
        performScroll(listener, 55);
        verify(mEngagementSignalsCallback).onVerticalScrollEvent(eq(false), any(Bundle.class));
        verify(mEngagementSignalsCallback)
                .onGreatestScrollPercentageIncreased(eq(55), any(Bundle.class));
    }

    @Test
    public void sessionRestorePausesOnlyWhenOriginalUrlHasFragment() {
        ScrollState.setInstanceForTesting(null);
        initializeTabForTest();
        FakeNavigationEntryStore entries = attachFakeNavigationEntries(env.webContents);
        GestureStateListener listener = captureGestureStateListener(ON_SCROLL_END);
        WebContentsObserver webContentsObserver = captureWebContentsObserver();

        // Restored entry with fragment originalUrl (extraData absent after serialization).
        entries.commitEntryWithOriginalUrl(
                JUnitTestGURLs.HTTP_URL, JUnitTestGURLs.TEXT_FRAGMENT_URL);
        NavigationHandle restoreFragment = mock(NavigationHandle.class);
        when(restoreFragment.hasCommitted()).thenReturn(true);
        when(restoreFragment.isRestore()).thenReturn(true);
        when(restoreFragment.getUrl()).thenReturn(JUnitTestGURLs.HTTP_URL);
        webContentsObserver.didFinishNavigationInPrimaryMainFrame(restoreFragment);

        performScroll(listener, 35);
        verify(mEngagementSignalsCallback, never())
                .onVerticalScrollEvent(anyBoolean(), any(Bundle.class));

        // Restored clean entry resumes signals.
        entries.commitNewEntry(JUnitTestGURLs.URL_1);
        NavigationHandle restoreClean = mock(NavigationHandle.class);
        when(restoreClean.hasCommitted()).thenReturn(true);
        when(restoreClean.isRestore()).thenReturn(true);
        when(restoreClean.getUrl()).thenReturn(JUnitTestGURLs.URL_1);
        webContentsObserver.didFinishNavigationInPrimaryMainFrame(restoreClean);

        performScroll(listener, 40);
        verify(mEngagementSignalsCallback).onVerticalScrollEvent(eq(false), any(Bundle.class));
        verify(mEngagementSignalsCallback)
                .onGreatestScrollPercentageIncreased(eq(40), any(Bundle.class));
    }

    @Test
    @SuppressWarnings("DirectInvocationOnMock")
    public void sameDocAnchorOnAdoptedCleanTabDoesNotPauseWhileBrowserInitiatedDoes() {
        ScrollState.setInstanceForTesting(null);
        Tab initialTab = env.prepareTab();
        FakeNavigationEntryStore entries = attachFakeNavigationEntries(env.webContents);
        entries.commitNewEntry(JUnitTestGURLs.HTTP_URL);
        when(env.webContents.getLastCommittedUrl()).thenReturn(JUnitTestGURLs.HTTP_URL);

        doAnswer(
                        invocation -> {
                            CustomTabTabObserver observer = invocation.getArgument(0);
                            initialTab.addObserver(observer);
                            observer.onAttachedToInitialTab(initialTab);
                            return null;
                        })
                .when(env.tabObserverRegistrar)
                .registerActivityTabObserver(any());
        mEngagementSignalObserver =
                new RealtimeEngagementSignalObserver(
                        env.tabObserverRegistrar,
                        env.session.getToken(),
                        mEngagementSignalsCallback,
                        /* hadScrollDown= */ false);
        env.tabProvider.setInitialTab(initialTab, TabCreationMode.DEFAULT);
        GestureStateListener listener = captureGestureStateListener(ON_SCROLL_END);
        WebContentsObserver webContentsObserver = captureWebContentsObserver();

        // Benign renderer-initiated #section click on an adopted clean tab must NOT pause signals.
        GURL anchorUrl = new GURL("http://example.com/#section");
        entries.pushStateEntry(anchorUrl);
        NavigationHandle rendererSameDoc =
                NavigationHandle.createForTesting(
                        anchorUrl,
                        /* isInPrimaryMainFrame= */ true,
                        /* isSameDocument= */ true,
                        /* isRendererInitiated= */ true,
                        /* transition= */ 0,
                        /* hasUserGesture= */ true,
                        /* isReload= */ false);
        rendererSameDoc.callDidFinishForTesting(anchorUrl);
        webContentsObserver.didFinishNavigationInPrimaryMainFrame(rendererSameDoc);

        performScroll(listener, 30);
        verify(mEngagementSignalsCallback).onVerticalScrollEvent(eq(false), any(Bundle.class));
        verify(mEngagementSignalsCallback)
                .onGreatestScrollPercentageIncreased(eq(30), any(Bundle.class));
        clearInvocations(mEngagementSignalsCallback);

        // Browser-initiated non-history same-document fragment navigation MUST pause signals.
        entries.pushStateEntry(anchorUrl);
        NavigationHandle browserSameDoc =
                NavigationHandle.createForTesting(
                        anchorUrl,
                        /* isInPrimaryMainFrame= */ true,
                        /* isSameDocument= */ true,
                        /* isRendererInitiated= */ false,
                        /* transition= */ 0,
                        /* hasUserGesture= */ false,
                        /* isReload= */ false);
        browserSameDoc.callDidFinishForTesting(anchorUrl);
        webContentsObserver.didFinishNavigationInPrimaryMainFrame(browserSameDoc);

        performScroll(listener, 60);
        verify(mEngagementSignalsCallback, never())
                .onVerticalScrollEvent(anyBoolean(), any(Bundle.class));
        verify(mEngagementSignalsCallback, never())
                .onGreatestScrollPercentageIncreased(anyInt(), any(Bundle.class));

        // Same-document history.back() to clean Entry 0 keeps signals paused in-memory without
        // overwriting Entry 0's persisted "0" extraData.
        entries.goToIndex(0);
        NavigationHandle sameDocBackToClean =
                NavigationHandle.createForTesting(
                        JUnitTestGURLs.HTTP_URL,
                        /* isInPrimaryMainFrame= */ true,
                        /* isSameDocument= */ true,
                        /* isRendererInitiated= */ false,
                        /* transition= */ 0,
                        /* hasUserGesture= */ false,
                        /* isReload= */ false,
                        /* isHistory= */ true,
                        /* isBack= */ true,
                        /* isForward= */ false,
                        /* navigationId= */ 3);
        sameDocBackToClean.callDidFinishForTesting(JUnitTestGURLs.HTTP_URL);
        webContentsObserver.didFinishNavigationInPrimaryMainFrame(sameDocBackToClean);
        Assert.assertEquals(
                "0", entries.getExtraData(0, ScrollState.ENTRY_EXTRA_DATA_SIGNALS_PAUSED_KEY));
        performScroll(listener, 70);
        verify(mEngagementSignalsCallback, never())
                .onVerticalScrollEvent(anyBoolean(), any(Bundle.class));
        verify(mEngagementSignalsCallback, never())
                .onGreatestScrollPercentageIncreased(anyInt(), any(Bundle.class));
    }

    @Test
    @SuppressWarnings("unchecked")
    public void availabilitySupplierDoesNotCallWebContentsIsDestroyed() {
        initializeTabForTest();
        ArgumentCaptor<Supplier<Boolean>> supplierCaptor = ArgumentCaptor.forClass(Supplier.class);
        verify(env.connection)
                .setEngagementSignalsAvailableSupplier(
                        eq(env.session.getToken()), supplierCaptor.capture());

        clearInvocations(env.webContents);
        assertTrue(supplierCaptor.getValue().get());
        verify(env.webContents, never()).isDestroyed();
    }

    private void performScroll(GestureStateListener listener, int scrollPercent) {
        listener.onScrollStarted(0, SCROLL_EXTENT, false);
        when(mRenderCoordinatesImpl.getScrollYPixInt()).thenReturn(scrollPercent);
        listener.onScrollOffsetOrExtentChanged(scrollPercent, SCROLL_EXTENT);
        listener.onScrollEnded(scrollPercent, SCROLL_EXTENT);
        RobolectricUtil.runAllBackgroundAndUi();
    }

    private FakeNavigationEntryStore attachFakeNavigationEntries(MockWebContents webContents) {
        NavigationController controller = webContents.getNavigationController();
        FakeNavigationEntryStore store = new FakeNavigationEntryStore(webContents);
        when(controller.getLastCommittedEntryIndex()).thenAnswer(inv -> store.mCurrentIndex);
        when(controller.getEntryAtIndex(anyInt()))
                .thenAnswer(inv -> store.getEntry(inv.getArgument(0)));
        when(controller.getEntryExtraData(anyInt(), any()))
                .thenAnswer(inv -> store.getExtraData(inv.getArgument(0), inv.getArgument(1)));
        doAnswer(
                        inv -> {
                            store.setExtraData(
                                    inv.getArgument(0), inv.getArgument(1), inv.getArgument(2));
                            return null;
                        })
                .when(controller)
                .setEntryExtraData(anyInt(), any(), any());
        return store;
    }

    private static class FakeNavigationEntryStore {
        private static class Entry {
            GURL mUrl;
            final GURL mOriginalUrl;
            final Map<String, String> mExtraData = new HashMap<>();

            Entry(GURL url, GURL originalUrl) {
                mUrl = url;
                mOriginalUrl = originalUrl;
            }
        }

        private final MockWebContents mWebContents;
        private final List<Entry> mEntries = new ArrayList<>();
        private int mCurrentIndex = -1;

        FakeNavigationEntryStore(MockWebContents webContents) {
            mWebContents = webContents;
        }

        void commitNewEntry(GURL url) {
            commitEntryWithOriginalUrl(url, url);
        }

        void commitEntryWithOriginalUrl(GURL url, GURL originalUrl) {
            while (mEntries.size() > mCurrentIndex + 1) {
                mEntries.remove(mEntries.size() - 1);
            }
            mEntries.add(new Entry(url, originalUrl));
            mCurrentIndex = mEntries.size() - 1;
            when(mWebContents.getLastCommittedUrl()).thenReturn(url);
        }

        void replaceStateEntry(GURL url) {
            mEntries.get(mCurrentIndex).mUrl = url;
            when(mWebContents.getLastCommittedUrl()).thenReturn(url);
        }

        void pushStateEntry(GURL url) {
            // Mirrors C++ UpdateNavigationEntryDetails(..., is_new_entry=true): the new entry gets
            // original_request_url = url and inherits extraData from the previous entry.
            Entry previous = mEntries.get(mCurrentIndex);
            Entry next = new Entry(url, url);
            next.mExtraData.putAll(previous.mExtraData);
            while (mEntries.size() > mCurrentIndex + 1) {
                mEntries.remove(mEntries.size() - 1);
            }
            mEntries.add(next);
            mCurrentIndex = mEntries.size() - 1;
            when(mWebContents.getLastCommittedUrl()).thenReturn(url);
        }

        void goToIndex(int index) {
            mCurrentIndex = index;
            when(mWebContents.getLastCommittedUrl()).thenReturn(mEntries.get(index).mUrl);
        }

        NavigationEntry getEntry(int index) {
            if (index < 0 || index >= mEntries.size()) return null;
            Entry entry = mEntries.get(index);
            return new NavigationEntry(
                    index, entry.mUrl, entry.mUrl, entry.mOriginalUrl, "", null, 0, 0, false);
        }

        String getExtraData(int index, String key) {
            if (index < 0 || index >= mEntries.size()) return "";
            return mEntries.get(index).mExtraData.getOrDefault(key, "");
        }

        void setExtraData(int index, String key, String value) {
            if (index < 0 || index >= mEntries.size()) return;
            mEntries.get(index).mExtraData.put(key, value);
        }
    }

    private void advanceTime(long millis) {
        SystemClock.setCurrentTimeMillis(CURRENT_TIME_MS + millis);
    }

    @SuppressWarnings("DirectInvocationOnMock")
    private void initializeTabForTest(boolean hadScrollDown) {
        Tab initialTab = env.prepareTab();
        when(initialTab.getWebContents().getLastCommittedUrl()).thenReturn(GURL.emptyGURL());
        when(env.webContents.getLastCommittedUrl()).thenReturn(GURL.emptyGURL());
        doAnswer(
                        invocation -> {
                            CustomTabTabObserver observer = invocation.getArgument(0);
                            initialTab.addObserver(observer);
                            observer.onAttachedToInitialTab(initialTab);
                            return null;
                        })
                .when(env.tabObserverRegistrar)
                .registerActivityTabObserver(any());

        mEngagementSignalObserver =
                new RealtimeEngagementSignalObserver(
                        env.tabObserverRegistrar,
                        env.session.getToken(),
                        mEngagementSignalsCallback,
                        hadScrollDown);
        verify(env.tabObserverRegistrar).registerActivityTabObserver(mEngagementSignalObserver);

        env.tabProvider.setInitialTab(initialTab, TabCreationMode.DEFAULT);
    }

    private void initializeTabForTest() {
        initializeTabForTest(false);
    }

    private GestureStateListener captureGestureStateListener() {
        return captureGestureStateListener(ON_SCROLL_END);
    }

    private GestureStateListener captureGestureStateListener(
            @RootScrollOffsetUpdateFrequency.EnumType int frequency) {
        ArgumentCaptor<GestureStateListener> gestureStateListenerArgumentCaptor =
                ArgumentCaptor.forClass(GestureStateListener.class);
        verify(mGestureListenerManagerImpl, atLeastOnce())
                .addListener(gestureStateListenerArgumentCaptor.capture(), eq(frequency));
        return gestureStateListenerArgumentCaptor.getValue();
    }

    private WebContentsObserver captureWebContentsObserver() {
        ArgumentCaptor<WebContentsObserver> webContentsObserverArgumentCaptor =
                ArgumentCaptor.forClass(WebContentsObserver.class);
        MockWebContents webContents = (MockWebContents) env.tabProvider.getTab().getWebContents();
        verify(webContents).addObserver(webContentsObserverArgumentCaptor.capture());
        return webContentsObserverArgumentCaptor.getValue();
    }

    private List<TabObserver> captureTabObservers() {
        ArgumentCaptor<TabObserver> tabObserverArgumentCaptor =
                ArgumentCaptor.forClass(TabObserver.class);
        verify(env.tabProvider.getTab(), atLeastOnce())
                .addObserver(tabObserverArgumentCaptor.capture());
        return tabObserverArgumentCaptor.getAllValues();
    }

    private void verifyNoMemoryLeakForGestureStateListener(GestureStateListener listener) {
        listener.onScrollStarted(0, 1, false);
        listener.onVerticalScrollDirectionChanged(false, 0.1f);
        listener.onScrollEnded(1, 0);
    }

    private NavigationHandle createNavigationHandle(GURL url) {
        return createNavigationHandle(url, /* isSameDocument= */ false);
    }

    private NavigationHandle createNavigationHandle(GURL url, boolean isSameDocument) {
        var navigationHandle =
                NavigationHandle.createForTesting(
                        url,
                        /* isInPrimaryMainFrame= */ true,
                        isSameDocument,
                        /* isRendererInitiated= */ false,
                        /* transition= */ 0,
                        /* hasUserGesture= */ false,
                        /* isReload= */ false);
        navigationHandle.callDidFinishForTesting(url);
        return navigationHandle;
    }

    private Tab createNewTab() {
        Tab tab = mock(Tab.class);
        var webContents = mock(MockWebContents.class);
        when(webContents.getLastCommittedUrl()).thenReturn(GURL.emptyGURL());
        when(tab.getWebContents()).thenReturn(webContents);
        return tab;
    }
}
