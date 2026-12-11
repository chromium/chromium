// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.suggestions;

import org.chromium.base.TimeUtils.UptimeMillisTimer;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.omnibox.OmniboxMetrics;
import org.chromium.chrome.browser.omnibox.OmniboxMetrics.ImeActionKeyDownResult;
import org.chromium.components.omnibox.AutocompleteMatch;
import org.chromium.components.omnibox.OmniboxFeatures;
import org.chromium.content_public.browser.WebContents;
import org.chromium.omnibox.mojom.NavigationPredictor;
import org.chromium.url.GURL;

/**
 * Forwards "navigation is likely" signals to the {@link AutocompleteController}, which may start a
 * prefetch for the suggestion, and records the related metrics.
 *
 * <p>The signals are a touch-down on a suggestion, an Enter key-down, and the IME signal for a
 * touch-down on its action key. This class owns the prefetch state of the Omnibox input session:
 * the per-session limit of forwarded signals, and what the IME signal forwarded, so that the Enter
 * key-down of the same key press is not forwarded again.
 *
 * <p>The class knows nothing about the suggestions list. The caller passes what it knows about the
 * session and the suggestions with each call, and tells this class when an input session begins and
 * ends.
 */
@NullMarked
final class NavigationPrefetcher {
    /** Value of {@link #mImeActionKeyDownTimeMs} when no IME action key-down is pending. */
    private static final long NO_IME_ACTION_KEY_DOWN = -1;

    // The number of signals sent to native during an omnibox session.
    private int mNumSignalsForwardedInSession;
    // The number of prefetches that were started from the signals during an omnibox session.
    private int mNumPrefetchesStartedInSession;
    // The suggestion that the last prefetch was started for within the current omnibox session.
    private @Nullable AutocompleteMatch mLastPrefetchStartedSuggestion;

    /**
     * Touch-down time of the last IME action key-down signal in the current omnibox session, in the
     * uptimeMillis time base, or {@link #NO_IME_ACTION_KEY_DOWN}.
     */
    private long mImeActionKeyDownTimeMs = NO_IME_ACTION_KEY_DOWN;

    /**
     * Destination URL of the default match that the IME action key-down signal forwarded for
     * prefetch in the current omnibox session, if any.
     */
    private @Nullable GURL mImeActionKeyDownForwardedUrl;

    /**
     * Called when an input session begins. Forgets the IME action key-down signal of the previous
     * session: switching between tabs with active omniboxes can begin a session without ending the
     * previous one. The rest of the state is only reset by {@link #endInput}.
     */
    void beginInput() {
        resetImeActionKeyDownState();
    }

    /**
     * Called when an input session ends. Resets all the per-session state.
     *
     * @param wasInInputSession Whether an input session was active. The per-session metrics are
     *     only recorded if it was.
     */
    void endInput(boolean wasInInputSession) {
        if (wasInInputSession) {
            OmniboxMetrics.recordNumPrefetchesStartedInOmniboxSession(
                    mNumPrefetchesStartedInSession);
        }
        mNumSignalsForwardedInSession = 0;
        mNumPrefetchesStartedInSession = 0;
        mLastPrefetchStartedSuggestion = null;
        resetImeActionKeyDownState();
    }

    /**
     * Signals that the user is likely about to navigate to a suggestion (non-search matches are
     * ignored natively). Must be called during an input session.
     *
     * <p>Nothing is forwarded once the per-session limit is reached. An Enter key-down is also not
     * forwarded if the IME action key-down signal already forwarded a match with the same
     * destination URL in this session, typically on touch-down of the same key press. Native
     * prefetch dedupes by (canonical) search URL, so the second call would only be declined, while
     * still recording touch-down metrics again.
     *
     * @param autocomplete The controller of the current input session.
     * @param webContents The web contents for the tab where the suggestion will be shown.
     * @param suggestion The AutocompleteMatch that is about to be opened.
     * @param matchIndex Position of the suggestion in the drop down view.
     * @param eventTime Uptime of the triggering input event in milliseconds.
     * @param navigationPredictor The user interaction that triggered this signal.
     */
    void onNavigationLikely(
            AutocompleteController autocomplete,
            @Nullable WebContents webContents,
            AutocompleteMatch suggestion,
            int matchIndex,
            long eventTime,
            @NavigationPredictor.EnumType int navigationPredictor) {
        if (navigationPredictor == NavigationPredictor.ENTER_KEY_DOWN
                && suggestion.getUrl().equals(mImeActionKeyDownForwardedUrl)) {
            return;
        }
        if (isLimitReached()) return;
        forward(autocomplete, webContents, suggestion, matchIndex, eventTime, navigationPredictor);
    }

    /**
     * Handles the IME signal for a touch-down on its action key (e.g. Go/Search), sent before the
     * key is released, during an input session. Prefetches the default match, only if the current
     * suggestions were computed for the current Omnibox text in a conventional search request.
     * Non-conventional requests, stale suggestions (e.g. when the latest keystroke has not been
     * processed by autocomplete yet) and zero-prefix suggestions are not prefetched.
     *
     * @param autocomplete The controller of the current input session.
     * @param webContents The web contents for the tab where the suggestion will be shown.
     * @param downTimeMs The validated touch-down time in the uptimeMillis time base, or {@code
     *     null} if the IME did not provide a valid timestamp.
     * @param isInZeroPrefixContext Whether the input is in zero-prefix context.
     * @param isConventionalRequestType Whether the input is a conventional search request.
     * @param defaultMatchForCurrentText The default match, or {@code null} if the current
     *     suggestions were not computed for the current Omnibox text.
     */
    void onImeActionKeyDown(
            AutocompleteController autocomplete,
            @Nullable WebContents webContents,
            @Nullable Long downTimeMs,
            boolean isInZeroPrefixContext,
            boolean isConventionalRequestType,
            @Nullable AutocompleteMatch defaultMatchForCurrentText) {
        mImeActionKeyDownTimeMs = downTimeMs != null ? downTimeMs : NO_IME_ACTION_KEY_DOWN;
        OmniboxMetrics.recordImeActionKeyDownResult(
                prefetchOnImeActionKeyDown(
                        autocomplete,
                        webContents,
                        downTimeMs,
                        isInZeroPrefixContext,
                        isConventionalRequestType,
                        defaultMatchForCurrentText));
    }

    /**
     * Handles the IME signal for a touch-down on its action key when no input session is active.
     * The signal is dropped.
     */
    void onImeActionKeyDownOutsideInputSession() {
        OmniboxMetrics.recordImeActionKeyDownResult(
                ImeActionKeyDownResult.DROPPED_NO_INPUT_SESSION);
    }

    /**
     * Called when the typed Omnibox text is activated (e.g. on Enter) during an input session.
     * Records the time from the last IME action key touch-down in this session to the activation,
     * and consumes the touch-down so that it is recorded at most once. Nothing is recorded if the
     * activation time is before the touch-down (e.g. a key event without a time).
     *
     * @param activationTimeMs The time of the activation, in the uptimeMillis time base.
     */
    void onTypedTextActivated(long activationTimeMs) {
        if (mImeActionKeyDownTimeMs == NO_IME_ACTION_KEY_DOWN) return;
        long leadTimeMs = activationTimeMs - mImeActionKeyDownTimeMs;
        mImeActionKeyDownTimeMs = NO_IME_ACTION_KEY_DOWN;
        if (leadTimeMs >= 0) OmniboxMetrics.recordImeActionKeyDownLeadTime(leadTimeMs);
    }

    /**
     * Called when the user navigates to a suggestion. Records whether the last prefetch started in
     * this session was for that suggestion.
     *
     * @param suggestion The suggestion that is navigated to.
     */
    void onSuggestionOpened(AutocompleteMatch suggestion) {
        OmniboxMetrics.recordTouchDownPrefetchResult(suggestion, mLastPrefetchStartedSuggestion);
    }

    /**
     * Prefetches the default match on the IME action key-down signal, if it is eligible.
     *
     * @return The outcome, for metrics.
     */
    private @ImeActionKeyDownResult int prefetchOnImeActionKeyDown(
            AutocompleteController autocomplete,
            @Nullable WebContents webContents,
            @Nullable Long downTimeMs,
            boolean isInZeroPrefixContext,
            boolean isConventionalRequestType,
            @Nullable AutocompleteMatch defaultMatchForCurrentText) {
        if (isInZeroPrefixContext) return ImeActionKeyDownResult.DROPPED_ZERO_PREFIX;
        if (defaultMatchForCurrentText == null) {
            return ImeActionKeyDownResult.DROPPED_STALE_SUGGESTIONS;
        }
        if (isLimitReached()) return ImeActionKeyDownResult.DROPPED_PREFETCH_LIMIT_REACHED;
        if (!isConventionalRequestType) {
            return ImeActionKeyDownResult.DROPPED_NON_CONVENTIONAL_REQUEST;
        }
        // Remember the match even if no prefetch was started: native declined it (e.g. it is
        // already prefetched), so forwarding it again on Enter would usually be declined as well.
        mImeActionKeyDownForwardedUrl = defaultMatchForCurrentText.getUrl();
        return forward(
                        autocomplete,
                        webContents,
                        defaultMatchForCurrentText,
                        /* matchIndex= */ 0,
                        downTimeMs,
                        NavigationPredictor.ENTER_KEY_DOWN)
                ? ImeActionKeyDownResult.PREFETCH_STARTED
                : ImeActionKeyDownResult.PREFETCH_NOT_STARTED;
    }

    /** Returns whether the per-session limit of forwarded signals has been reached. */
    private boolean isLimitReached() {
        return mNumSignalsForwardedInSession >= OmniboxFeatures.getMaxPrefetchesPerOmniboxSession();
    }

    /**
     * Forwards a navigation-likely signal to the autocomplete controller, which may start a
     * prefetch for the suggestion. Must be called below the per-session limit.
     *
     * @param eventTime Uptime of the triggering input event in milliseconds, or {@code null} if it
     *     is not known. The touch down delay is only recorded when it is known.
     * @return Whether a prefetch was started.
     */
    private boolean forward(
            AutocompleteController autocomplete,
            @Nullable WebContents webContents,
            AutocompleteMatch suggestion,
            int matchIndex,
            @Nullable Long eventTime,
            @NavigationPredictor.EnumType int navigationPredictor) {
        mNumSignalsForwardedInSession++;

        if (eventTime != null) {
            OmniboxMetrics.recordSuggestionTouchDownDelay(
                    new UptimeMillisTimer(eventTime).getElapsedMillis());
        }

        boolean wasPrefetchStarted =
                autocomplete.onNavigationLikely(
                        webContents, suggestion, matchIndex, navigationPredictor);
        if (wasPrefetchStarted) {
            mNumPrefetchesStartedInSession++;
            mLastPrefetchStartedSuggestion = suggestion;
        }
        return wasPrefetchStarted;
    }

    private void resetImeActionKeyDownState() {
        mImeActionKeyDownTimeMs = NO_IME_ACTION_KEY_DOWN;
        mImeActionKeyDownForwardedUrl = null;
    }
}
