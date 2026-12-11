// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.suggestions;

import static org.junit.Assert.assertEquals;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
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

import org.chromium.base.TimeUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.omnibox.OmniboxMetrics;
import org.chromium.chrome.browser.omnibox.OmniboxMetrics.ImeActionKeyDownResult;
import org.chromium.chrome.browser.omnibox.OmniboxMetrics.PrefetchResult;
import org.chromium.components.omnibox.AutocompleteMatch;
import org.chromium.components.omnibox.AutocompleteMatchBuilder;
import org.chromium.components.omnibox.OmniboxFeatures;
import org.chromium.components.omnibox.OmniboxSuggestionType;
import org.chromium.content_public.browser.WebContents;
import org.chromium.omnibox.mojom.NavigationPredictor;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

/** Tests for {@link NavigationPrefetcher}. */
@RunWith(BaseRobolectricTestRunner.class)
public class NavigationPrefetcherUnitTest {
    private static final long TEST_EVENT_TIME = 123L;
    private static final int MAX_SIGNALS =
            OmniboxFeatures.DEFAULT_MAX_PREFETCHES_PER_OMNIBOX_SESSION;

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private AutocompleteController mAutocomplete;
    @Mock private WebContents mWebContents;

    @Captor private ArgumentCaptor<AutocompleteMatch> mMatchCaptor;

    private NavigationPrefetcher mPrefetcher;
    private AutocompleteMatch mMatch;
    private AutocompleteMatch mOtherMatch;

    @Before
    public void setUp() {
        mPrefetcher = new NavigationPrefetcher();
        mMatch = createMatch(JUnitTestGURLs.URL_1, /* nativeObjectRef= */ 1);
        mOtherMatch = createMatch(JUnitTestGURLs.URL_2, /* nativeObjectRef= */ 2);
        mPrefetcher.beginInput();
    }

    private static AutocompleteMatch createMatch(GURL url, long nativeObjectRef) {
        AutocompleteMatch match =
                AutocompleteMatchBuilder.searchWithType(OmniboxSuggestionType.SEARCH_SUGGEST)
                        .setUrl(url)
                        .build();
        match.updateNativeObjectRef(nativeObjectRef);
        return match;
    }

    /** Makes the controller start a prefetch for every signal. */
    private void startPrefetchForSignals() {
        when(mAutocomplete.onNavigationLikely(any(), any(), anyInt(), anyInt())).thenReturn(true);
    }

    private void sendTouchDown(AutocompleteMatch match) {
        mPrefetcher.onNavigationLikely(
                mAutocomplete,
                mWebContents,
                match,
                /* matchIndex= */ 0,
                TEST_EVENT_TIME,
                NavigationPredictor.TOUCH_DOWN);
    }

    private void sendEnterKeyDown(AutocompleteMatch match) {
        mPrefetcher.onNavigationLikely(
                mAutocomplete,
                mWebContents,
                match,
                /* matchIndex= */ 0,
                TEST_EVENT_TIME,
                NavigationPredictor.ENTER_KEY_DOWN);
    }

    /** Sends an IME action key-down signal with suggestions that match the current text. */
    private void sendImeActionKeyDown(Long downTimeMs, AutocompleteMatch defaultMatch) {
        mPrefetcher.onImeActionKeyDown(
                mAutocomplete,
                mWebContents,
                downTimeMs,
                /* isInZeroPrefixContext= */ false,
                /* isConventionalRequestType= */ true,
                defaultMatch);
    }

    /** Sends an IME action key-down signal while the current suggestions are stale. */
    private void sendImeActionKeyDownWithStaleSuggestions() {
        sendImeActionKeyDown(TEST_EVENT_TIME, /* defaultMatch= */ null);
    }

    private static HistogramWatcher expectImeActionKeyDownResult(
            @ImeActionKeyDownResult int result) {
        return HistogramWatcher.newSingleRecordWatcher(
                OmniboxMetrics.HISTOGRAM_IME_ACTION_KEY_DOWN_RESULT, result);
    }

    private static HistogramWatcher expectNoLeadTime() {
        return HistogramWatcher.newBuilder()
                .expectNoRecords(OmniboxMetrics.HISTOGRAM_IME_ACTION_KEY_DOWN_LEAD_TIME)
                .build();
    }

    private static HistogramWatcher expectTouchDownDelayTimes(int times) {
        return HistogramWatcher.newBuilder()
                .expectAnyRecordTimes(
                        OmniboxMetrics.HISTOGRAM_SEARCH_PREFETCH_SUGGESTION_TOUCH_DOWN_DELAY, times)
                .build();
    }

    private static HistogramWatcher expectPrefetchResultAndNumPrefetches(
            @PrefetchResult int result, int numPrefetches) {
        return HistogramWatcher.newBuilder()
                .expectIntRecord(
                        OmniboxMetrics.HISTOGRAM_SEARCH_PREFETCH_TOUCH_DOWN_PREFETCH_RESULT, result)
                .expectIntRecord(
                        OmniboxMetrics
                                .HISTOGRAM_SEARCH_PREFETCH_NUM_PREFETCHES_STARTED_IN_OMNIBOX_SESSION,
                        numPrefetches)
                .build();
    }

    @Test
    public void touchDown_forwardedAndDelayRecorded() {
        int delay = 100;
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                OmniboxMetrics
                                        .HISTOGRAM_SEARCH_PREFETCH_SUGGESTION_TOUCH_DOWN_DELAY,
                                delay)
                        .build();

        mPrefetcher.onNavigationLikely(
                mAutocomplete,
                mWebContents,
                mMatch,
                /* matchIndex= */ 3,
                TimeUtils.uptimeMillis() - delay,
                NavigationPredictor.TOUCH_DOWN);

        verify(mAutocomplete)
                .onNavigationLikely(mWebContents, mMatch, 3, NavigationPredictor.TOUCH_DOWN);
        histogramWatcher.assertExpected();
    }

    @Test
    public void touchDown_forwardedWithoutWebContents() {
        mPrefetcher.onNavigationLikely(
                mAutocomplete,
                /* webContents= */ null,
                mMatch,
                /* matchIndex= */ 0,
                TEST_EVENT_TIME,
                NavigationPredictor.TOUCH_DOWN);

        verify(mAutocomplete).onNavigationLikely(null, mMatch, 0, NavigationPredictor.TOUCH_DOWN);
    }

    @Test
    public void touchDown_limitedPerSession() {
        // Send one signal more than the maximum allowed. The extra one is not sent to native.
        for (int i = 0; i < MAX_SIGNALS + 1; i++) {
            sendTouchDown(mMatch);
        }

        verify(mAutocomplete, times(MAX_SIGNALS))
                .onNavigationLikely(any(), any(), anyInt(), eq(NavigationPredictor.TOUCH_DOWN));
    }

    @Test
    public void touchDown_limitResetOnSessionEnd() {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                OmniboxMetrics
                                        .HISTOGRAM_SEARCH_PREFETCH_NUM_PREFETCHES_STARTED_IN_OMNIBOX_SESSION,
                                MAX_SIGNALS)
                        .expectIntRecord(
                                OmniboxMetrics
                                        .HISTOGRAM_SEARCH_PREFETCH_NUM_PREFETCHES_STARTED_IN_OMNIBOX_SESSION,
                                1)
                        .build();
        startPrefetchForSignals();
        for (int i = 0; i < MAX_SIGNALS + 1; i++) {
            sendTouchDown(mMatch);
        }

        // Ending the session resets the state, so new signals are sent again.
        mPrefetcher.endInput(/* wasInInputSession= */ true);
        mPrefetcher.beginInput();
        sendTouchDown(mMatch);
        mPrefetcher.endInput(/* wasInInputSession= */ true);

        verify(mAutocomplete, times(MAX_SIGNALS + 1))
                .onNavigationLikely(any(), any(), anyInt(), eq(NavigationPredictor.TOUCH_DOWN));
        histogramWatcher.assertExpected();
    }

    @Test
    public void enterKeyDown_forwarded() {
        var histogramWatcher = expectTouchDownDelayTimes(1);

        sendEnterKeyDown(mMatch);

        verify(mAutocomplete)
                .onNavigationLikely(mWebContents, mMatch, 0, NavigationPredictor.ENTER_KEY_DOWN);
        verify(mAutocomplete, never())
                .onNavigationLikely(any(), any(), anyInt(), eq(NavigationPredictor.TOUCH_DOWN));
        histogramWatcher.assertExpected();
    }

    @Test
    public void imeActionKeyDown_prefetchStarted() {
        var histogramWatcher =
                expectImeActionKeyDownResult(ImeActionKeyDownResult.PREFETCH_STARTED);
        startPrefetchForSignals();

        sendImeActionKeyDown(TEST_EVENT_TIME, mMatch);

        verify(mAutocomplete)
                .onNavigationLikely(mWebContents, mMatch, 0, NavigationPredictor.ENTER_KEY_DOWN);
        histogramWatcher.assertExpected();
    }

    @Test
    public void imeActionKeyDown_prefetchNotStarted() {
        var histogramWatcher =
                expectImeActionKeyDownResult(ImeActionKeyDownResult.PREFETCH_NOT_STARTED);
        // The controller declines the prefetch by default.

        sendImeActionKeyDown(TEST_EVENT_TIME, mMatch);

        verify(mAutocomplete)
                .onNavigationLikely(mWebContents, mMatch, 0, NavigationPredictor.ENTER_KEY_DOWN);
        histogramWatcher.assertExpected();
    }

    @Test
    public void imeActionKeyDown_staleSuggestions() {
        var histogramWatcher =
                expectImeActionKeyDownResult(ImeActionKeyDownResult.DROPPED_STALE_SUGGESTIONS);

        sendImeActionKeyDownWithStaleSuggestions();

        verify(mAutocomplete, never()).onNavigationLikely(any(), any(), anyInt(), anyInt());
        histogramWatcher.assertExpected();
    }

    @Test
    public void imeActionKeyDown_zeroPrefix() {
        var histogramWatcher =
                expectImeActionKeyDownResult(ImeActionKeyDownResult.DROPPED_ZERO_PREFIX);

        mPrefetcher.onImeActionKeyDown(
                mAutocomplete,
                mWebContents,
                TEST_EVENT_TIME,
                /* isInZeroPrefixContext= */ true,
                /* isConventionalRequestType= */ true,
                mMatch);

        verify(mAutocomplete, never()).onNavigationLikely(any(), any(), anyInt(), anyInt());
        histogramWatcher.assertExpected();
    }

    @Test
    public void imeActionKeyDown_nonConventionalRequest() {
        HistogramWatcher histogramWatcher =
                expectImeActionKeyDownResult(
                        ImeActionKeyDownResult.DROPPED_NON_CONVENTIONAL_REQUEST);

        mPrefetcher.onImeActionKeyDown(
                mAutocomplete,
                mWebContents,
                TEST_EVENT_TIME,
                /* isInZeroPrefixContext= */ false,
                /* isConventionalRequestType= */ false,
                mMatch);

        verify(mAutocomplete, never()).onNavigationLikely(any(), any(), anyInt(), anyInt());
        histogramWatcher.assertExpected();
    }

    @Test
    public void imeActionKeyDown_zeroPrefixCheckedBeforeStaleSuggestions() {
        var histogramWatcher =
                expectImeActionKeyDownResult(ImeActionKeyDownResult.DROPPED_ZERO_PREFIX);

        mPrefetcher.onImeActionKeyDown(
                mAutocomplete,
                mWebContents,
                TEST_EVENT_TIME,
                /* isInZeroPrefixContext= */ true,
                /* isConventionalRequestType= */ true,
                /* defaultMatchForCurrentText= */ null);

        histogramWatcher.assertExpected();
    }

    @Test
    public void imeActionKeyDown_outsideInputSession() {
        var histogramWatcher =
                expectImeActionKeyDownResult(ImeActionKeyDownResult.DROPPED_NO_INPUT_SESSION);

        mPrefetcher.onImeActionKeyDownOutsideInputSession();

        histogramWatcher.assertExpected();
    }

    @Test
    public void imeActionKeyDown_prefetchLimitReached() {
        var histogramWatcher =
                expectImeActionKeyDownResult(ImeActionKeyDownResult.DROPPED_PREFETCH_LIMIT_REACHED);
        for (int i = 0; i < MAX_SIGNALS; i++) {
            sendTouchDown(mMatch);
        }

        sendImeActionKeyDown(TEST_EVENT_TIME, mMatch);

        verify(mAutocomplete, times(MAX_SIGNALS))
                .onNavigationLikely(any(), any(), anyInt(), anyInt());
        histogramWatcher.assertExpected();
    }

    @Test
    public void imeActionKeyDown_staleSuggestionsCheckedBeforePrefetchLimit() {
        var histogramWatcher =
                expectImeActionKeyDownResult(ImeActionKeyDownResult.DROPPED_STALE_SUGGESTIONS);
        for (int i = 0; i < MAX_SIGNALS; i++) {
            sendTouchDown(mMatch);
        }

        sendImeActionKeyDownWithStaleSuggestions();

        histogramWatcher.assertExpected();
    }

    @Test
    public void imeActionKeyDown_prefetchLimitCheckedBeforeNonConventionalRequest() {
        HistogramWatcher histogramWatcher =
                expectImeActionKeyDownResult(ImeActionKeyDownResult.DROPPED_PREFETCH_LIMIT_REACHED);
        for (int i = 0; i < MAX_SIGNALS; i++) {
            sendTouchDown(mMatch);
        }

        mPrefetcher.onImeActionKeyDown(
                mAutocomplete,
                mWebContents,
                TEST_EVENT_TIME,
                /* isInZeroPrefixContext= */ false,
                /* isConventionalRequestType= */ false,
                mMatch);

        histogramWatcher.assertExpected();
    }

    @Test
    public void imeActionKeyDown_countsTowardPrefetchLimit() {
        for (int i = 0; i < MAX_SIGNALS; i++) {
            sendImeActionKeyDown(TEST_EVENT_TIME, mMatch);
        }

        sendTouchDown(mOtherMatch);

        verify(mAutocomplete, times(MAX_SIGNALS))
                .onNavigationLikely(any(), any(), anyInt(), eq(NavigationPredictor.ENTER_KEY_DOWN));
        verify(mAutocomplete, never())
                .onNavigationLikely(any(), any(), anyInt(), eq(NavigationPredictor.TOUCH_DOWN));
    }

    @Test
    public void enterKeyDown_skippedAfterImeForwardOfSameUrl() {
        var histogramWatcher = expectTouchDownDelayTimes(1);
        startPrefetchForSignals();
        sendImeActionKeyDown(TEST_EVENT_TIME, mMatch);

        // The match is a different object with the same destination URL.
        sendEnterKeyDown(createMatch(JUnitTestGURLs.URL_1, /* nativeObjectRef= */ 3));

        verify(mAutocomplete)
                .onNavigationLikely(any(), any(), anyInt(), eq(NavigationPredictor.ENTER_KEY_DOWN));
        histogramWatcher.assertExpected();
    }

    @Test
    public void enterKeyDown_skippedAfterImeForwardWithoutPrefetch() {
        // Native declines the prefetch, e.g. because the match is already prefetched.
        sendImeActionKeyDown(TEST_EVENT_TIME, mMatch);

        sendEnterKeyDown(mMatch);

        verify(mAutocomplete)
                .onNavigationLikely(any(), any(), anyInt(), eq(NavigationPredictor.ENTER_KEY_DOWN));
    }

    @Test
    public void enterKeyDown_forwardedWhenDefaultMatchChanged() {
        sendImeActionKeyDown(TEST_EVENT_TIME, mMatch);

        sendEnterKeyDown(mOtherMatch);

        verify(mAutocomplete, times(2))
                .onNavigationLikely(
                        any(),
                        mMatchCaptor.capture(),
                        anyInt(),
                        eq(NavigationPredictor.ENTER_KEY_DOWN));
        assertEquals(JUnitTestGURLs.URL_1, mMatchCaptor.getAllValues().get(0).getUrl());
        assertEquals(JUnitTestGURLs.URL_2, mMatchCaptor.getAllValues().get(1).getUrl());
    }

    @Test
    public void enterKeyDown_forwardedWhenImeSignalDropped() {
        // The latest keystroke has not been processed by autocomplete at touch-down.
        sendImeActionKeyDownWithStaleSuggestions();

        sendEnterKeyDown(mMatch);

        verify(mAutocomplete)
                .onNavigationLikely(mWebContents, mMatch, 0, NavigationPredictor.ENTER_KEY_DOWN);
    }

    @Test
    public void enterKeyDown_forwardedAfterImeForwardInPreviousSession() {
        sendImeActionKeyDown(TEST_EVENT_TIME, mMatch);
        mPrefetcher.endInput(/* wasInInputSession= */ true);
        mPrefetcher.beginInput();

        sendEnterKeyDown(mMatch);

        verify(mAutocomplete, times(2))
                .onNavigationLikely(any(), any(), anyInt(), eq(NavigationPredictor.ENTER_KEY_DOWN));
    }

    @Test
    public void enterKeyDown_forwardedAfterSessionBeginWithoutSessionEnd() {
        sendImeActionKeyDown(TEST_EVENT_TIME, mMatch);

        // Jumping to another tab with an active omnibox begins a session without ending the
        // previous one.
        mPrefetcher.beginInput();
        sendEnterKeyDown(mMatch);

        verify(mAutocomplete, times(2))
                .onNavigationLikely(any(), any(), anyInt(), eq(NavigationPredictor.ENTER_KEY_DOWN));
    }

    @Test
    public void touchDown_forwardedAfterImeForwardOfSameUrl() {
        sendImeActionKeyDown(TEST_EVENT_TIME, mMatch);

        sendTouchDown(mMatch);

        verify(mAutocomplete)
                .onNavigationLikely(mWebContents, mMatch, 0, NavigationPredictor.TOUCH_DOWN);
    }

    @Test
    public void prefetchResult_hit() {
        var histogramWatcher = expectPrefetchResultAndNumPrefetches(PrefetchResult.HIT, 1);
        startPrefetchForSignals();
        sendTouchDown(mMatch);

        mPrefetcher.onSuggestionOpened(mMatch);
        mPrefetcher.endInput(/* wasInInputSession= */ true);

        histogramWatcher.assertExpected();
    }

    @Test
    public void prefetchResult_miss() {
        var histogramWatcher = expectPrefetchResultAndNumPrefetches(PrefetchResult.MISS, 1);
        startPrefetchForSignals();
        sendTouchDown(mMatch);

        mPrefetcher.onSuggestionOpened(mOtherMatch);
        mPrefetcher.endInput(/* wasInInputSession= */ true);

        histogramWatcher.assertExpected();
    }

    @Test
    public void prefetchResult_noPrefetch() {
        var histogramWatcher = expectPrefetchResultAndNumPrefetches(PrefetchResult.NO_PREFETCH, 0);
        // The controller declines the prefetch by default.
        sendTouchDown(mMatch);

        mPrefetcher.onSuggestionOpened(mMatch);
        mPrefetcher.endInput(/* wasInInputSession= */ true);

        histogramWatcher.assertExpected();
    }

    @Test
    public void prefetchResult_hitWhenEnterSkipped() {
        var histogramWatcher = expectPrefetchResultAndNumPrefetches(PrefetchResult.HIT, 1);
        startPrefetchForSignals();
        sendImeActionKeyDown(TEST_EVENT_TIME, mMatch);
        sendEnterKeyDown(mMatch);

        mPrefetcher.onSuggestionOpened(mMatch);
        mPrefetcher.endInput(/* wasInInputSession= */ true);

        histogramWatcher.assertExpected();
    }

    @Test
    public void prefetchResult_noPrefetchAfterSessionEnd() {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                OmniboxMetrics.HISTOGRAM_SEARCH_PREFETCH_TOUCH_DOWN_PREFETCH_RESULT,
                                PrefetchResult.NO_PREFETCH)
                        .build();
        startPrefetchForSignals();
        sendTouchDown(mMatch);
        mPrefetcher.endInput(/* wasInInputSession= */ true);
        mPrefetcher.beginInput();

        mPrefetcher.onSuggestionOpened(mMatch);

        histogramWatcher.assertExpected();
    }

    @Test
    public void numPrefetchesStarted_notRecordedWithoutInputSession() {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(
                                OmniboxMetrics
                                        .HISTOGRAM_SEARCH_PREFETCH_NUM_PREFETCHES_STARTED_IN_OMNIBOX_SESSION)
                        .build();

        mPrefetcher.endInput(/* wasInInputSession= */ false);

        histogramWatcher.assertExpected();
    }

    @Test
    public void leadTime_recordedOnceOnActivation() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        OmniboxMetrics.HISTOGRAM_IME_ACTION_KEY_DOWN_LEAD_TIME, 80);
        // Only the last touch-down before the activation counts.
        sendImeActionKeyDown(/* downTimeMs= */ 900L, mMatch);
        sendImeActionKeyDown(/* downTimeMs= */ 1000L, mMatch);

        mPrefetcher.onTypedTextActivated(/* activationTimeMs= */ 1080L);
        mPrefetcher.onTypedTextActivated(/* activationTimeMs= */ 1200L);

        histogramWatcher.assertExpected();
    }

    @Test
    public void leadTime_recordedForDroppedSignal() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        OmniboxMetrics.HISTOGRAM_IME_ACTION_KEY_DOWN_LEAD_TIME, 80);
        sendImeActionKeyDown(/* downTimeMs= */ 1000L, /* defaultMatch= */ null);

        mPrefetcher.onTypedTextActivated(/* activationTimeMs= */ 1080L);

        histogramWatcher.assertExpected();
    }

    @Test
    public void leadTime_notRecordedWhenActivationPrecedesTouchDown() {
        var histogramWatcher = expectNoLeadTime();
        sendImeActionKeyDown(/* downTimeMs= */ 1000L, mMatch);

        // A key event without an event time must not record a (clamped) negative lead time. The
        // touch-down is still consumed.
        mPrefetcher.onTypedTextActivated(/* activationTimeMs= */ 0L);
        mPrefetcher.onTypedTextActivated(/* activationTimeMs= */ 1080L);

        histogramWatcher.assertExpected();
    }

    @Test
    public void leadTime_notRecordedWithoutSignal() {
        var histogramWatcher = expectNoLeadTime();

        mPrefetcher.onTypedTextActivated(TEST_EVENT_TIME);

        histogramWatcher.assertExpected();
    }

    @Test
    public void leadTime_notRecordedForSignalOutsideInputSession() {
        var histogramWatcher = expectNoLeadTime();
        mPrefetcher.onImeActionKeyDownOutsideInputSession();

        mPrefetcher.onTypedTextActivated(TEST_EVENT_TIME);

        histogramWatcher.assertExpected();
    }

    @Test
    public void leadTime_resetOnSessionEnd() {
        var histogramWatcher = expectNoLeadTime();
        sendImeActionKeyDown(TEST_EVENT_TIME, mMatch);
        mPrefetcher.endInput(/* wasInInputSession= */ true);
        mPrefetcher.beginInput();

        mPrefetcher.onTypedTextActivated(TEST_EVENT_TIME);

        histogramWatcher.assertExpected();
    }

    @Test
    public void leadTime_resetOnSessionBeginWithoutSessionEnd() {
        var histogramWatcher = expectNoLeadTime();
        sendImeActionKeyDown(TEST_EVENT_TIME, mMatch);

        // Jumping to another tab with an active omnibox begins a session without ending the
        // previous one.
        mPrefetcher.beginInput();
        mPrefetcher.onTypedTextActivated(TEST_EVENT_TIME + 80L);

        histogramWatcher.assertExpected();
    }

    @Test
    public void leadTime_nullDownTimePrefetchesWithoutLeadTime() {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                OmniboxMetrics.HISTOGRAM_IME_ACTION_KEY_DOWN_RESULT,
                                ImeActionKeyDownResult.PREFETCH_STARTED)
                        .expectNoRecords(OmniboxMetrics.HISTOGRAM_IME_ACTION_KEY_DOWN_LEAD_TIME)
                        .expectNoRecords(
                                OmniboxMetrics
                                        .HISTOGRAM_SEARCH_PREFETCH_SUGGESTION_TOUCH_DOWN_DELAY)
                        .build();
        startPrefetchForSignals();

        sendImeActionKeyDown(/* downTimeMs= */ null, mMatch);
        mPrefetcher.onTypedTextActivated(TEST_EVENT_TIME);

        verify(mAutocomplete)
                .onNavigationLikely(mWebContents, mMatch, 0, NavigationPredictor.ENTER_KEY_DOWN);
        histogramWatcher.assertExpected();
    }

    @Test
    public void leadTime_nullDownTimeClearsPriorValidTimestamp() {
        var histogramWatcher = expectNoLeadTime();
        sendImeActionKeyDown(/* downTimeMs= */ 1000L, mMatch);
        sendImeActionKeyDown(/* downTimeMs= */ null, mMatch);

        mPrefetcher.onTypedTextActivated(/* activationTimeMs= */ 1080L);

        histogramWatcher.assertExpected();
    }
}
