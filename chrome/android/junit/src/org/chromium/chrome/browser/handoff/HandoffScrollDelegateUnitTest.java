// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.handoff;

import static org.junit.Assert.assertEquals;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.verifyNoMoreInteractions;
import static org.mockito.Mockito.when;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.blink.mojom.TextFragmentReceiver;
import org.chromium.cc.mojom.RootScrollOffsetUpdateFrequency;
import org.chromium.chrome.browser.ActivityTabProvider;
import org.chromium.chrome.browser.ExternalIntentUrlChecker;
import org.chromium.chrome.browser.ExternalIntentUrlCheckerJni;
import org.chromium.chrome.browser.handoff.HandoffRetentionDelegate.HandoffStateBuilder;
import org.chromium.chrome.browser.handoff.HandoffScrollDelegate.HandoffScrollAttachmentStatus;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.content.browser.GestureListenerManagerImpl;
import org.chromium.content.browser.RenderCoordinatesImpl;
import org.chromium.content_public.browser.RenderFrameHost;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.url.GURL;

import java.util.concurrent.TimeUnit;

/** Unit tests for {@link HandoffScrollDelegate}. */
@RunWith(BaseRobolectricTestRunner.class)
public class HandoffScrollDelegateUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private Tab mTab;
    @Mock private ExternalIntentUrlChecker.Natives mExternalIntentUrlCheckerJni;
    @Mock private WebContents mWebContents;
    @Mock private RenderFrameHost mMainFrame;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private TextFragmentReceiver.Proxy mTextFragmentReceiver;
    @Mock private RenderCoordinatesImpl mRenderCoordinates;
    @Mock private GestureListenerManagerImpl mGestureListenerManager;

    private ActivityTabProvider mActivityTabProvider;
    private GURL mTabUrl;
    private HandoffScrollDelegate mScrollDelegate;

    @Before
    public void setUp() {
        ExternalIntentUrlCheckerJni.setInstanceForTesting(mExternalIntentUrlCheckerJni);
        RenderCoordinatesImpl.setInstanceForTesting(mRenderCoordinates);
        GestureListenerManagerImpl.setInstanceForTesting(mGestureListenerManager);

        mActivityTabProvider = new ActivityTabProvider();
        setTabUrl("https://example.com");
        lenient()
                .when(mExternalIntentUrlCheckerJni.validateUrl(any()))
                .thenAnswer(
                        invocation -> {
                            GURL url = invocation.getArgument(0);
                            return url.getScheme().equals("https")
                                    || url.getScheme().equals("http");
                        });

        mActivityTabProvider.setForTesting(mTab);
    }

    private void setTabUrl(String url) {
        mTabUrl = new GURL(url);
        lenient().when(mTab.getUrl()).thenReturn(mTabUrl);
    }

    private void initializeDelegate() {
        mScrollDelegate =
                new HandoffScrollDelegate(
                        ContextUtils.getApplicationContext(), mActivityTabProvider);
        ShadowLooper.idleMainLooper();
    }

    private void setUpExtractableWebContents() {
        setUpExtractableWebContents(/* scrollOffsetY= */ 50);
    }

    private void setUpExtractableWebContents(int scrollOffsetY) {
        when(mTab.getWebContents()).thenReturn(mWebContents);
        when(mWebContents.getTopLevelNativeWindow()).thenReturn(mWindowAndroid);
        when(mWebContents.getMainFrame()).thenReturn(mMainFrame);
        when(mRenderCoordinates.getScrollYPixInt()).thenReturn(scrollOffsetY);
        when(mMainFrame.isRenderFrameLive()).thenReturn(true);
        when(mMainFrame.getInterfaceToRendererFrame(TextFragmentReceiver.MANAGER))
                .thenReturn(mTextFragmentReceiver);
    }

    private void simulateExtractedTextFragment(String selector) {
        ShadowLooper.idleMainLooper(
                HandoffScrollDelegate.FETCH_TEXT_DEBOUNCE_MS, TimeUnit.MILLISECONDS);
        ArgumentCaptor<TextFragmentReceiver.RequestSelectorForViewportCenter_Response> captor =
                ArgumentCaptor.forClass(
                        TextFragmentReceiver.RequestSelectorForViewportCenter_Response.class);
        verify(mTextFragmentReceiver, atLeastOnce())
                .requestSelectorForViewportCenter(captor.capture());
        captor.getValue().call(selector, /* error= */ 0, /* readyStatus= */ 0);
    }

    private String populateAndGetUrl() {
        HandoffStateBuilder builder = new HandoffStateBuilder(mTabUrl.getSpec());
        mScrollDelegate.populateHandoffData(mTab, builder);
        return builder.getUrl();
    }

    @Test
    public void testPopulateHandoffData_WithTextFragment_AppendsFragmentAndRecordsMetrics() {
        setUpExtractableWebContents();
        initializeDelegate();
        HistogramWatcher fetchWatcher =
                HistogramWatcher.newBuilder()
                        .expectAnyRecord("Android.Handoff.ScrollPosition.FetchDuration")
                        .build();
        simulateExtractedTextFragment("hello%20world");
        fetchWatcher.assertExpected();

        HistogramWatcher attachWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Handoff.ScrollPosition.AttachmentStatus",
                        HandoffScrollAttachmentStatus.TEXT_ATTACHED);
        assertEquals("https://example.com/#:~:text=hello%20world", populateAndGetUrl());
        attachWatcher.assertExpected();
    }

    @Test
    public void testPopulateHandoffData_MissedDueToDebounceAndNoText() {
        // 1. Switching to a scrolled tab schedules a debounced fetch; requesting Handoff before the
        // 300ms debounce expires records MISSED_DUE_TO_DEBOUNCE.
        initializeDelegate();
        mActivityTabProvider.setForTesting(null);
        setUpExtractableWebContents();
        mActivityTabProvider.setForTesting(mTab);

        HistogramWatcher switchDebounceWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Handoff.ScrollPosition.AttachmentStatus",
                        HandoffScrollAttachmentStatus.MISSED_DUE_TO_DEBOUNCE);
        assertEquals("https://example.com/", populateAndGetUrl());
        switchDebounceWatcher.assertExpected();

        // 2. Scrolling also schedules a debounced fetch (MISSED_DUE_TO_DEBOUNCE), and once the
        // Mojo IPC completes with an empty selector, NO_TEXT is recorded.
        mScrollDelegate.getGestureStateListenerForTesting().onScrollEnded(50, 100);
        HistogramWatcher scrollDebounceWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Handoff.ScrollPosition.AttachmentStatus",
                        HandoffScrollAttachmentStatus.MISSED_DUE_TO_DEBOUNCE);
        assertEquals("https://example.com/", populateAndGetUrl());
        scrollDebounceWatcher.assertExpected();

        simulateExtractedTextFragment("");
        HistogramWatcher noTextWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Handoff.ScrollPosition.AttachmentStatus",
                        HandoffScrollAttachmentStatus.NO_TEXT);
        assertEquals("https://example.com/", populateAndGetUrl());
        noTextWatcher.assertExpected();
    }

    @Test
    public void testUnscrolledTab_SkipsMojoFetchAndStripsExistingTextDirective() {
        // 1. Tab is at the top of the page (scrollY = 0) with a stale ":~:text=" directive.
        setTabUrl("https://example.com/page#section-1:~:text=old%20quote");
        when(mTab.getWebContents()).thenReturn(mWebContents);
        when(mRenderCoordinates.getScrollYPixInt()).thenReturn(0);

        // 2. Advance past the 300ms debounce window and verify no Mojo IPC was sent to Blink.
        HistogramWatcher fetchWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.Handoff.ScrollPosition.FetchDuration")
                        .build();
        initializeDelegate();
        ShadowLooper.idleMainLooper(
                HandoffScrollDelegate.FETCH_TEXT_DEBOUNCE_MS, TimeUnit.MILLISECONDS);
        verify(mExternalIntentUrlCheckerJni, never()).validateUrl(any());
        fetchWatcher.assertExpected();

        // 3. Even with no cached selector, populateHandoffData strips the stale text directive
        // while preserving "#section-1".
        HistogramWatcher attachWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Handoff.ScrollPosition.AttachmentStatus",
                        HandoffScrollAttachmentStatus.NO_SCROLL);
        assertEquals("https://example.com/page#section-1", populateAndGetUrl());
        attachWatcher.assertExpected();
    }

    @Test
    public void testOnScroll_RetainsPreviousTextFragmentUntilRefetchAndClearsAtTop() {
        // 1. Extract an initial selector, then start a new scroll without finishing the 300ms
        // debounce; Handoff should fall back to the prior selector until the new fetch completes.
        setUpExtractableWebContents();
        initializeDelegate();
        simulateExtractedTextFragment("prior%20fragment");
        mScrollDelegate.getGestureStateListenerForTesting().onScrollStarted(50, 100, false);
        mScrollDelegate.getGestureStateListenerForTesting().onScrollEnded(80, 100);

        assertEquals("https://example.com/#:~:text=prior%20fragment", populateAndGetUrl());

        // 2. Scrolling back to the top of the page (scrollY == 0) immediately clears the selector.
        mScrollDelegate.getGestureStateListenerForTesting().onScrollEnded(0, 100);
        assertEquals("https://example.com/", populateAndGetUrl());

        // 3. Duplicate onUrlUpdated with the same URL retains the cached selector, whereas
        // navigating to a new URL clears it.
        mScrollDelegate.getGestureStateListenerForTesting().onScrollEnded(50, 100);
        simulateExtractedTextFragment("restored%20fragment");
        mScrollDelegate.getActiveTabObserverForTesting().onUrlUpdated(mTab);
        assertEquals("https://example.com/#:~:text=restored%20fragment", populateAndGetUrl());

        setTabUrl("https://example.com/other");
        mScrollDelegate.getActiveTabObserverForTesting().onUrlUpdated(mTab);
        assertEquals("https://example.com/other", populateAndGetUrl());
    }

    @Test
    public void testScrollAndFlingGestures_RefetchTextFragment() {
        // 1. Extract an initial selector before flinging.
        setUpExtractableWebContents();
        initializeDelegate();
        simulateExtractedTextFragment("initial");

        // 2. Fling start cancels the prior state, and fling end schedules a fresh extraction.
        mScrollDelegate.getGestureStateListenerForTesting().onFlingStartGesture(0, 100, false);
        mScrollDelegate.getGestureStateListenerForTesting().onFlingEndGesture(50, 100);
        simulateExtractedTextFragment("after%20fling");

        // 3. Verify the outgoing URL uses the post-fling selector.
        assertEquals("https://example.com/#:~:text=after%20fling", populateAndGetUrl());
    }

    @Test
    public void testTabHiddenAndShown_SkipsWhileHiddenAndRefetchesOnShow() {
        // 1. Scrolling while the tab is hidden skips the Mojo IPC during the debounce callback.
        setUpExtractableWebContents();
        initializeDelegate();
        clearInvocations(mTextFragmentReceiver);

        when(mTab.isHidden()).thenReturn(true);
        mScrollDelegate.getGestureStateListenerForTesting().onScrollEnded(50, 100);
        ShadowLooper.idleMainLooper(
                HandoffScrollDelegate.FETCH_TEXT_DEBOUNCE_MS, TimeUnit.MILLISECONDS);
        verifyNoMoreInteractions(mTextFragmentReceiver);

        // 2. Showing the tab again re-triggers the pending selector extraction.
        when(mTab.isHidden()).thenReturn(false);
        mScrollDelegate.getActiveTabObserverForTesting().onShown(mTab, TabSelectionType.FROM_USER);
        simulateExtractedTextFragment("shown%20fragment");

        assertEquals("https://example.com/#:~:text=shown%20fragment", populateAndGetUrl());
    }

    @Test
    public void testOnContentChanged_RebindsListenerAndClearsTextFragment() {
        // 1. Extract an initial selector on the original WebContents.
        setUpExtractableWebContents();
        initializeDelegate();
        simulateExtractedTextFragment("initial%20fragment");
        verify(mGestureListenerManager)
                .addListener(
                        eq(mScrollDelegate.getGestureStateListenerForTesting()),
                        eq(RootScrollOffsetUpdateFrequency.ON_SCROLL_END));
        clearInvocations(mGestureListenerManager, mTextFragmentReceiver);

        // 2. Swap WebContents on the active tab (unscrolled) and fire onContentChanged.
        WebContents newWebContents = mock(WebContents.class);
        when(mTab.getWebContents()).thenReturn(newWebContents);
        when(mRenderCoordinates.getScrollYPixInt()).thenReturn(0);
        mScrollDelegate.getActiveTabObserverForTesting().onContentChanged(mTab);

        // 3. Verify the gesture listener is detached from the old WebContents and attached to the
        // new one, and the cached text fragment is cleared.
        InOrder inOrder = inOrder(mGestureListenerManager);
        inOrder.verify(mGestureListenerManager)
                .removeListener(eq(mScrollDelegate.getGestureStateListenerForTesting()));
        inOrder.verify(mGestureListenerManager)
                .addListener(
                        eq(mScrollDelegate.getGestureStateListenerForTesting()),
                        eq(RootScrollOffsetUpdateFrequency.ON_SCROLL_END));

        assertEquals("https://example.com/", populateAndGetUrl());
    }

    @Test
    public void testOnPageLoadFinished_SchedulesFetchWhenScrolled() {
        // 1. Initialize at scrollY == 0 so no extraction is scheduled before loading finishes.
        setUpExtractableWebContents(/* scrollOffsetY= */ 0);
        initializeDelegate();

        // 2. Restore scroll position (scrollY > 0) when page load finishes and verify extraction.
        when(mRenderCoordinates.getScrollYPixInt()).thenReturn(50);
        mScrollDelegate
                .getActiveTabObserverForTesting()
                .onPageLoadFinished(mTab, new GURL("https://example.com"));
        simulateExtractedTextFragment("loaded%20fragment");

        assertEquals("https://example.com/#:~:text=loaded%20fragment", populateAndGetUrl());
    }

    @Test
    public void testStaleMojoCallbackAfterScroll_IsIgnored() {
        // 1. Capture the in-flight Mojo callback before the renderer replies.
        setUpExtractableWebContents();
        initializeDelegate();
        ShadowLooper.idleMainLooper(
                HandoffScrollDelegate.FETCH_TEXT_DEBOUNCE_MS, TimeUnit.MILLISECONDS);

        ArgumentCaptor<TextFragmentReceiver.RequestSelectorForViewportCenter_Response> captor =
                ArgumentCaptor.forClass(
                        TextFragmentReceiver.RequestSelectorForViewportCenter_Response.class);
        verify(mTextFragmentReceiver).requestSelectorForViewportCenter(captor.capture());

        // 2. Starting a new scroll increments mFetchGeneration, so the late callback is ignored.
        mScrollDelegate.getGestureStateListenerForTesting().onScrollStarted(0, 100, false);
        captor.getValue().call("stale%20selector", /* error= */ 0, /* readyStatus= */ 0);

        assertEquals("https://example.com/", populateAndGetUrl());
    }

    @Test
    public void testDestroy_DetachesObserversAndCancelsFetches() {
        // 1. Destroy while a Mojo request is in flight: tab and gesture observers must detach and
        // the late callback must be ignored.
        setUpExtractableWebContents();
        initializeDelegate();
        ShadowLooper.idleMainLooper(
                HandoffScrollDelegate.FETCH_TEXT_DEBOUNCE_MS, TimeUnit.MILLISECONDS);
        ArgumentCaptor<TextFragmentReceiver.RequestSelectorForViewportCenter_Response> captor =
                ArgumentCaptor.forClass(
                        TextFragmentReceiver.RequestSelectorForViewportCenter_Response.class);
        verify(mTextFragmentReceiver).requestSelectorForViewportCenter(captor.capture());
        clearInvocations(mTab, mGestureListenerManager, mTextFragmentReceiver);

        mScrollDelegate.destroy();

        verify(mTab).removeObserver(eq(mScrollDelegate.getActiveTabObserverForTesting()));
        verify(mGestureListenerManager)
                .removeListener(eq(mScrollDelegate.getGestureStateListenerForTesting()));
        captor.getValue().call("late%20selector", /* error= */ 0, /* readyStatus= */ 0);
        assertEquals("https://example.com/", populateAndGetUrl());

        // 2. Destroy while a debounced fetch is pending: advancing the looper must not send IPC.
        clearInvocations(mTextFragmentReceiver);
        initializeDelegate();
        mScrollDelegate.destroy();
        ShadowLooper.idleMainLooper(
                HandoffScrollDelegate.FETCH_TEXT_DEBOUNCE_MS, TimeUnit.MILLISECONDS);
        verifyNoMoreInteractions(mTextFragmentReceiver);
    }

    @Test
    public void testIncognitoTab_DetachesGestureListenerAndSkipsMojoExtraction() {
        // 1. Start on a regular tab with an attached gesture listener.
        when(mTab.getWebContents()).thenReturn(mWebContents);
        initializeDelegate();
        clearInvocations(mGestureListenerManager);

        // 2. Switch to an Incognito tab and verify the gesture listener detaches without
        // reattaching or touching the Incognito WebContents for scroll or Mojo extraction.
        Tab incognitoTab = mock(Tab.class);
        WebContents incognitoWebContents = mock(WebContents.class);
        when(incognitoTab.isIncognitoBranded()).thenReturn(true);
        lenient().when(incognitoTab.getWebContents()).thenReturn(incognitoWebContents);
        mActivityTabProvider.setForTesting(incognitoTab);
        ShadowLooper.idleMainLooper(
                HandoffScrollDelegate.FETCH_TEXT_DEBOUNCE_MS, TimeUnit.MILLISECONDS);

        verify(mGestureListenerManager)
                .removeListener(eq(mScrollDelegate.getGestureStateListenerForTesting()));
        verifyNoMoreInteractions(mGestureListenerManager);
        verifyNoInteractions(incognitoWebContents);
    }

    @Test
    public void testIneligibleUrl_SkipsMojoExtraction() {
        // 1. Start on an eligible scrolled tab so the Blink Mojo receiver path is live.
        setUpExtractableWebContents();
        initializeDelegate();
        simulateExtractedTextFragment("hello%20world");
        clearInvocations(mTextFragmentReceiver, mExternalIntentUrlCheckerJni);

        // 2. Navigate to an ineligible URL and verify HandoffUtils.isHandoffEnabled skips Mojo.
        setTabUrl("chrome://settings");
        mScrollDelegate.getActiveTabObserverForTesting().onUrlUpdated(mTab);
        ShadowLooper.idleMainLooper(
                HandoffScrollDelegate.FETCH_TEXT_DEBOUNCE_MS, TimeUnit.MILLISECONDS);

        verify(mExternalIntentUrlCheckerJni).validateUrl(eq(mTabUrl));
        verifyNoMoreInteractions(mTextFragmentReceiver);
    }
}
