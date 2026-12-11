// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.handoff;

import android.content.Context;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;

import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.cc.mojom.RootScrollOffsetUpdateFrequency;
import org.chromium.chrome.browser.ActivityTabProvider;
import org.chromium.chrome.browser.ActivityTabProvider.ActivityTabTabObserver;
import org.chromium.chrome.browser.share.link_to_text.LinkToTextHelper;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.content_public.browser.GestureListenerManager;
import org.chromium.content_public.browser.GestureStateListener;
import org.chromium.content_public.browser.RenderCoordinates;
import org.chromium.content_public.browser.RenderFrameHost;
import org.chromium.content_public.browser.WebContents;
import org.chromium.url.GURL;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.Objects;

/**
 * Retention delegate that observes active tab scroll events, pre-fetches a {@code :~:text=}
 * fragment selector from Blink after a 300ms debounce, and appends it to the outgoing Handoff URL.
 */
@NullMarked
class HandoffScrollDelegate implements HandoffRetentionDelegate {
    @VisibleForTesting static final int FETCH_TEXT_DEBOUNCE_MS = 300;

    // These values are persisted to logs. Entries should not be renumbered and numeric values
    // should never be reused.
    // LINT.IfChange(HandoffScrollAttachmentStatus)
    @IntDef({
        HandoffScrollAttachmentStatus.TEXT_ATTACHED,
        HandoffScrollAttachmentStatus.MISSED_DUE_TO_DEBOUNCE,
        HandoffScrollAttachmentStatus.NO_SCROLL,
        HandoffScrollAttachmentStatus.NO_TEXT,
    })
    @Retention(RetentionPolicy.SOURCE)
    @interface HandoffScrollAttachmentStatus {
        // Non-empty text fragment selector was attached to the outgoing Handoff URL.
        int TEXT_ATTACHED = 0;

        // User scrolled, but Handoff occurred during the 300ms debounce or while IPC was in flight.
        int MISSED_DUE_TO_DEBOUNCE = 1;

        // Page was unscrolled at the top (scrollOffsetY == 0).
        int NO_SCROLL = 2;

        // Page was scrolled (scrollOffsetY > 0), but Blink found no text at the reading position.
        int NO_TEXT = 3;

        int NUM_ENTRIES = 4;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/android/enums.xml:HandoffScrollAttachmentStatus)

    private final Context mContext;
    private final ActivityTabProvider mActivityTabProvider;
    private final ActivityTabTabObserver mScrollTabObserver;
    private final Handler mHandler = new Handler(Looper.getMainLooper());
    private final Runnable mFetchRunnable = this::fetchActiveTabTextFragment;

    private @Nullable WebContents mActiveWebContents;
    private @Nullable GURL mTabLastUrlSeen;
    private String mActiveTabTextFragment = "";

    // True while scrolling or while a debounced Mojo selector fetch is pending/in-flight, so
    // onShown and onPageLoadFinished know whether to re-trigger extraction.
    private boolean mHasPendingScrollFetch;

    // Monotonically increasing token incremented when starting or canceling a fetch to ignore
    // stale Mojo callbacks from earlier in-flight requests.
    private int mFetchGeneration;

    private final GestureStateListener mGestureStateListener =
            new GestureStateListener() {
                @Override
                public void onScrollStarted(
                        int scrollOffsetY, int scrollExtentY, boolean isDirectionUp) {
                    cancelPendingFetch();
                    mHasPendingScrollFetch = true;
                }

                @Override
                public void onFlingStartGesture(
                        int scrollOffsetY, int scrollExtentY, boolean isDirectionUp) {
                    cancelPendingFetch();
                    mHasPendingScrollFetch = true;
                }

                @Override
                public void onScrollEnded(int scrollOffsetY, int scrollExtentY) {
                    scheduleTextFragmentFetch(scrollOffsetY);
                }

                @Override
                public void onFlingEndGesture(int scrollOffsetY, int scrollExtentY) {
                    scheduleTextFragmentFetch(scrollOffsetY);
                }

                @Override
                public void onScrollOffsetOrExtentChanged(int scrollOffsetY, int scrollExtentY) {
                    // Handles #anchor/JS scrolls, pinch-zoom, and scroll-anchoring layout shifts.
                    scheduleTextFragmentFetch(scrollOffsetY);
                }
            };

    HandoffScrollDelegate(Context context, ActivityTabProvider activityTabProvider) {
        mContext = context;
        mActivityTabProvider = activityTabProvider;
        Tab currentTab = activityTabProvider.get();
        mTabLastUrlSeen =
                (currentTab != null && !currentTab.isIncognitoBranded())
                        ? currentTab.getUrl()
                        : null;

        mScrollTabObserver =
                new ActivityTabTabObserver(activityTabProvider) {
                    @Override
                    protected void onObservingDifferentTab(@Nullable Tab tab) {
                        cancelAndClearTextFragment();
                        updateGestureListener(tab);
                        if (tab != null && !tab.isIncognitoBranded()) {
                            mTabLastUrlSeen = tab.getUrl();
                            scheduleTextFragmentFetch();
                        } else {
                            mTabLastUrlSeen = null;
                        }
                    }

                    @Override
                    public void onContentChanged(Tab tab) {
                        // Rebind gesture listener when WebContents swaps (e.g. prerender or tab
                        // restore).
                        cancelAndClearTextFragment();
                        updateGestureListener(tab);
                        if (!tab.isIncognitoBranded()) {
                            scheduleTextFragmentFetch();
                        }
                    }

                    @Override
                    public void onShown(Tab tab, @TabSelectionType int type) {
                        // If the user scrolled and immediately backgrounded Chrome before we
                        // finished extracting the new text, fetch it now that the tab is visible.
                        if (!tab.isIncognitoBranded()
                                && (mActiveTabTextFragment.isEmpty() || mHasPendingScrollFetch)) {
                            scheduleTextFragmentFetch();
                        }
                    }

                    @Override
                    public void onUrlUpdated(Tab tab) {
                        // Ignore duplicate calls to #onUrlUpdate within the same navigation.
                        GURL currentUrl = tab.getUrl();
                        if (Objects.equals(currentUrl, mTabLastUrlSeen)) return;
                        if (tab.isIncognitoBranded()) return;
                        mTabLastUrlSeen = currentUrl;

                        cancelAndClearTextFragment();
                        scheduleTextFragmentFetch();
                    }

                    @Override
                    public void onPageLoadFinished(Tab tab, GURL url) {
                        // When navigating back or restoring a tab, Chrome may restore the scroll
                        // position before the page finishes loading. Fetch the text once loaded.
                        if (!tab.isIncognitoBranded()
                                && (mActiveTabTextFragment.isEmpty() || mHasPendingScrollFetch)) {
                            scheduleTextFragmentFetch();
                        }
                    }
                };
    }

    @Override
    public void populateHandoffData(Tab tab, HandoffStateBuilder builder) {
        @HandoffScrollAttachmentStatus int attachmentStatus;
        if (!mActiveTabTextFragment.isEmpty()) {
            attachmentStatus = HandoffScrollAttachmentStatus.TEXT_ATTACHED;
        } else if (mHasPendingScrollFetch) {
            attachmentStatus = HandoffScrollAttachmentStatus.MISSED_DUE_TO_DEBOUNCE;
        } else if (getScrollOffsetY(tab) > 0) {
            attachmentStatus = HandoffScrollAttachmentStatus.NO_TEXT;
        } else {
            attachmentStatus = HandoffScrollAttachmentStatus.NO_SCROLL;
        }
        RecordHistogram.recordEnumeratedHistogram(
                "Android.Handoff.ScrollPosition.AttachmentStatus",
                attachmentStatus,
                HandoffScrollAttachmentStatus.NUM_ENTRIES);

        builder.setUrl(HandoffUtils.appendTextFragment(builder.getUrl(), mActiveTabTextFragment));
    }

    @Override
    public void destroy() {
        cancelAndClearTextFragment();
        updateGestureListener(null);
        mScrollTabObserver.destroy();
    }

    ActivityTabTabObserver getActiveTabObserverForTesting() {
        return mScrollTabObserver;
    }

    GestureStateListener getGestureStateListenerForTesting() {
        return mGestureStateListener;
    }

    private void cancelPendingFetch() {
        mHandler.removeCallbacks(mFetchRunnable);
        // Invalidate any in-flight Mojo request.
        mFetchGeneration++;
    }

    private void cancelAndClearTextFragment() {
        cancelPendingFetch();
        mActiveTabTextFragment = "";
        mHasPendingScrollFetch = false;
    }

    private void scheduleTextFragmentFetch() {
        scheduleTextFragmentFetch(getScrollOffsetY(mActivityTabProvider.get()));
    }

    private int getScrollOffsetY(@Nullable Tab tab) {
        WebContents webContents = (tab != null) ? tab.getWebContents() : null;
        RenderCoordinates coords =
                (webContents != null && !webContents.isDestroyed())
                        ? RenderCoordinates.fromWebContents(webContents)
                        : null;
        return (coords != null) ? coords.getScrollYPixInt() : 0;
    }

    private void scheduleTextFragmentFetch(int scrollOffsetY) {
        cancelPendingFetch();
        mHasPendingScrollFetch = scrollOffsetY > 0;
        if (mHasPendingScrollFetch) {
            // Wait for scrolling to settle before asking Blink to extract viewport text.
            mHandler.postDelayed(mFetchRunnable, FETCH_TEXT_DEBOUNCE_MS);
        } else {
            // At the top of the page, no scroll selector is needed.
            mActiveTabTextFragment = "";
        }
    }

    private void updateGestureListener(@Nullable Tab tab) {
        WebContents newWebContents =
                (tab != null && !tab.isIncognitoBranded()) ? tab.getWebContents() : null;
        if (mActiveWebContents == newWebContents) return;

        // 1. Detach the scroll listener from the previous WebContents.
        if (mActiveWebContents != null && !mActiveWebContents.isDestroyed()) {
            GestureListenerManager glm = GestureListenerManager.fromWebContents(mActiveWebContents);
            if (glm != null) {
                glm.removeListener(mGestureStateListener);
            }
        }
        // 2. Attach the scroll listener to the new active WebContents.
        mActiveWebContents = newWebContents;
        if (mActiveWebContents != null && !mActiveWebContents.isDestroyed()) {
            GestureListenerManager glm = GestureListenerManager.fromWebContents(mActiveWebContents);
            if (glm != null) {
                glm.addListener(
                        mGestureStateListener, RootScrollOffsetUpdateFrequency.ON_SCROLL_END);
            }
        }
    }

    private void fetchActiveTabTextFragment() {
        Tab tab = mActivityTabProvider.get();
        if (!HandoffUtils.isHandoffEnabled(mContext, tab)) {
            mActiveTabTextFragment = "";
            mHasPendingScrollFetch = false;
            return;
        }

        // Skip extraction if the tab is backgrounded or its native view/renderer is not ready yet;
        // mHasPendingScrollFetch stays true so onShown or onPageLoadFinished can retry later.
        WebContents webContents = tab.getWebContents();
        if (tab.isHidden()
                || webContents == null
                || webContents.isDestroyed()
                || webContents.getTopLevelNativeWindow() == null) {
            return;
        }

        RenderFrameHost mainFrame = webContents.getMainFrame();
        if (mainFrame == null || !mainFrame.isRenderFrameLive()) {
            return;
        }

        // Request the text fragment for the center of the current viewport from Blink.
        final int requestGeneration = ++mFetchGeneration;
        final GURL requestUrl = tab.getUrl();
        final long fetchStartTimeMs = SystemClock.elapsedRealtime();
        LinkToTextHelper.requestSelectorForViewportCenter(
                webContents,
                (selector) -> {
                    // Drop responses invalidated by a scroll, tab switch, or navigation.
                    if (requestGeneration != mFetchGeneration) return;
                    Tab currentTab = mActivityTabProvider.get();
                    if (currentTab != tab || !Objects.equals(currentTab.getUrl(), requestUrl)) {
                        return;
                    }
                    RecordHistogram.recordTimesHistogram(
                            "Android.Handoff.ScrollPosition.FetchDuration",
                            SystemClock.elapsedRealtime() - fetchStartTimeMs);
                    mHasPendingScrollFetch = false;
                    mActiveTabTextFragment = (selector != null) ? selector : "";
                });
    }
}
