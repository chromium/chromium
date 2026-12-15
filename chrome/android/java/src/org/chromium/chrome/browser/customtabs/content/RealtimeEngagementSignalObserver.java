// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.content;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.cc.mojom.RootScrollOffsetUpdateFrequency.ON_SCROLL_END;

import android.os.Bundle;
import android.os.SystemClock;

import androidx.annotation.VisibleForTesting;
import androidx.browser.customtabs.CustomTabsSessionToken;
import androidx.browser.customtabs.EngagementSignalsCallback;

import org.chromium.base.MathUtils;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.UserData;
import org.chromium.base.UserDataHost;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.task.BackgroundOnlyAsyncTask;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskRunner;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.customtabs.CustomTabsConnection;
import org.chromium.chrome.browser.customtabs.content.TabObserverRegistrar.CustomTabTabObserver;
import org.chromium.chrome.browser.customtabs.features.TabInteractionRecorder;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.privacy.settings.PrivacyPreferencesManagerImpl;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabHidingType;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.content_public.browser.GestureListenerManager;
import org.chromium.content_public.browser.GestureStateListener;
import org.chromium.content_public.browser.LoadCommittedDetails;
import org.chromium.content_public.browser.NavigationController;
import org.chromium.content_public.browser.NavigationEntry;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.RenderCoordinates;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.WebContentsObserver;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.url.GURL;

import java.lang.ref.WeakReference;
import java.util.concurrent.TimeUnit;

/**
 * Tab observer that tracks and sends engagement signal via the CCT service connection. The
 * engagement signal includes:
 *
 * <ul>
 *   <li>User scrolling direction;
 *   <li>Max scroll percent on a specific tab;
 *   <li>Whether user had interaction with any tab when CCT closes.
 * </ul>
 *
 * The engagement signal will reset in navigation.
 */
@NullMarked
class RealtimeEngagementSignalObserver extends CustomTabTabObserver {
    private static final int SCROLL_STATE_MAX_PERCENTAGE_NOT_INCREASING = -1;
    // Limit the granularity of data the embedder receives.
    private static final int SCROLL_PERCENTAGE_GRANULARITY = 5;
    private static final String CCT_TIME_SPENT_IN_ENGAGEMENT_IPC =
            "CustomTabs.TimeSpentInEngagementEventIpc";

    // This value was chosen based on experiment data. 300ms covers about 98% of the scrolls while
    // trying to increase coverage further would require an unreasonably high threshold.
    @VisibleForTesting static final int DEFAULT_AFTER_SCROLL_END_THRESHOLD_MS = 300;

    private final TabObserverRegistrar mTabObserverRegistrar;
    private final EngagementSignalsCallback mCallback;
    private final CustomTabsSessionToken mSession;
    private final TaskRunner mSequencedTaskRunner;

    private @Nullable WebContents mWebContents;
    private @Nullable GestureStateListener mGestureStateListener;
    private @Nullable WebContentsObserver mEngagementSignalWebContentsObserver;
    private @Nullable ScrollState mScrollState;

    // Tracks the user interaction state across multiple tabs and WebContents.
    private boolean mDidGetUserInteraction;
    private boolean mPendingInitialUpdate;
    private boolean mSuspendSessionEnded;
    private long mTimeSpentInEngagementEventIpcNanos;

    /**
     * A tab observer that will send real time scrolling signals to CustomTabsConnection, if a
     * active session exists.
     *
     * @param tabObserverRegistrar See {@link
     *     BaseCustomTabActivityComponent#resolveTabObserverRegistrar()}.
     * @param connection See {@link ChromeAppComponent#resolveCustomTabsConnection()}.
     * @param session See {@link CustomTabIntentDataProvider#getSession()}.
     * @param callback The {@link EngagementSignalsCallback} to sends the signals to.
     * @param hadScrollDown Whether there has been a scroll down gesture.
     */
    public RealtimeEngagementSignalObserver(
            TabObserverRegistrar tabObserverRegistrar,
            CustomTabsSessionToken session,
            EngagementSignalsCallback callback,
            boolean hadScrollDown) {
        mSession = session;
        mTabObserverRegistrar = tabObserverRegistrar;
        mCallback = callback;

        mPendingInitialUpdate = hadScrollDown;
        // Do not register observer via tab#addObserver, so it can change tabs when necessary.
        // If there is an active tab, registering the observer will immediately call
        // `#onAttachedToInitialTab`.
        mTabObserverRegistrar.registerActivityTabObserver(this);
        mSequencedTaskRunner = PostTask.createSequencedTaskRunner(TaskTraits.USER_BLOCKING);
    }

    public void destroy() {
        removeWebContentsDependencies(mWebContents);
        CustomTabsConnection.getInstance().setEngagementSignalsAvailableSupplier(mSession, null);
        mTabObserverRegistrar.unregisterActivityTabObserver(this);
    }

    // extends CustomTabTabObserver
    @Override
    protected void onAttachedToInitialTab(Tab tab) {
        CustomTabsConnection.getInstance()
                .setEngagementSignalsAvailableSupplier(
                        mSession, () -> shouldSendEngagementSignal(tab));
        maybeStartSendingRealTimeEngagementSignals(tab);
    }

    @Override
    protected void onObservingDifferentTab(Tab tab) {
        CustomTabsConnection.getInstance()
                .setEngagementSignalsAvailableSupplier(
                        mSession, () -> shouldSendEngagementSignal(tab));
        removeWebContentsDependencies(mWebContents);
        maybeStartSendingRealTimeEngagementSignals(tab);
    }

    @Override
    protected void onAllTabsClosed() {
        notifySessionEnded(mDidGetUserInteraction);
        resetEngagementSignals();
        removeWebContentsDependencies(mWebContents);
    }

    // extends TabObserver
    @Override
    public void onContentChanged(Tab tab) {
        if (mWebContents != null
                && tab.getWebContents() == mWebContents
                && !mWebContents.isDestroyed()
                && mScrollState != null
                && mGestureStateListener != null
                && mEngagementSignalWebContentsObserver != null) {
            return;
        }
        maybeStartSendingRealTimeEngagementSignals(tab);
    }

    @Override
    public void onActivityAttachmentChanged(Tab tab, @Nullable WindowAndroid window) {
        removeWebContentsDependencies(tab.getWebContents());
        super.onActivityAttachmentChanged(tab, window);
    }

    @Override
    public void onHidden(Tab tab, @TabHidingType int reason) {
        if (reason == TabHidingType.CHANGED_TABS) {
            ScrollState.from(tab).resetMaxScrollPercentage();
        }
    }

    @Override
    public void onClosingStateChanged(Tab tab, boolean closing) {
        if (!closing) return;
        collectUserInteraction(tab);
        removeWebContentsDependencies(mWebContents);
    }

    @Override
    public void onDestroyed(Tab tab) {
        collectUserInteraction(tab);
        notifySessionEnded(mDidGetUserInteraction);
        resetEngagementSignals();
        removeWebContentsDependencies(tab.getWebContents());
    }

    /** Prevents sending the next #onSessionEnded call. */
    void suppressNextSessionEndedCall() {
        mSuspendSessionEnded = true;
    }

    /** Collect any user interaction on the given tab. */
    void collectUserInteraction(Tab tab) {
        if (!shouldSendEngagementSignal(tab)) return;

        TabInteractionRecorder recorder = TabInteractionRecorder.getFromTab(tab);
        if (recorder == null) return;

        mDidGetUserInteraction |= recorder.didGetUserInteraction();
    }

    /**
     * Create |mScrollState| and |mGestureStateListener| and start sending real-time engagement
     * signals through {@link androidx.browser.customtabs.CustomTabsCallback}.
     */
    private void maybeStartSendingRealTimeEngagementSignals(Tab tab) {
        WebContents webContents = tab != null ? tab.getWebContents() : null;
        if (!shouldSendEngagementSignal(tab) || webContents == null || webContents.isDestroyed()) {
            removeWebContentsDependencies(mWebContents);
            mPendingInitialUpdate = false;
            return;
        }

        if (mWebContents != null) {
            removeWebContentsDependencies(mWebContents);
        }

        assert mGestureStateListener == null
                : "mGestureStateListener should be null when start observing new tab.";
        assert mEngagementSignalWebContentsObserver == null
                : "mEngagementSignalWebContentsObserver should be null when start observing new"
                        + " tab.";

        mWebContents = webContents;
        mScrollState = ScrollState.from(tab);
        mScrollState.syncWithWebContents(mWebContents);

        mGestureStateListener =
                new GestureStateListener() {
                    @Override
                    public void onScrollStarted(
                            int scrollOffsetY, int scrollExtentY, boolean isDirectionUp) {
                        mPendingInitialUpdate = false;
                        // Only send the event if there has been a down scroll.
                        if (!assumeNonNull(mScrollState).onScrollStarted(isDirectionUp)) return;
                        mScrollState.onScrollStarted(isDirectionUp);
                        notifyVerticalScrollEvent(isDirectionUp);
                    }

                    @Override
                    public void onScrollOffsetOrExtentChanged(
                            int scrollOffsetY, int scrollExtentY) {
                        if (tab == null || tab.isDestroyed()) return;
                        WebContents webContents = tab.getWebContents();
                        if (webContents == null || webContents.isDestroyed()) return;

                        RenderCoordinates renderCoordinates =
                                RenderCoordinates.fromWebContents(webContents);

                        boolean validUpdateAfterScrollEnd =
                                assumeNonNull(mScrollState)
                                        .onScrollUpdate(
                                                renderCoordinates.getScrollYPixInt(),
                                                renderCoordinates.getMaxVerticalScrollPixInt(),
                                                mPendingInitialUpdate);
                        if (validUpdateAfterScrollEnd || mPendingInitialUpdate) {
                            mPendingInitialUpdate = false;
                            // #onScrollEnded was called before the final
                            // #onScrollOffsetOrExtentChanged, so
                            // we need to call #onScrollEnded to make sure the latest scroll
                            // percentage is reported in a timely manner.
                            onScrollEndedInternal(false);
                        }
                    }

                    @Override
                    public void onVerticalScrollDirectionChanged(
                            boolean directionUp, float currentScrollRatio) {
                        if (assumeNonNull(mScrollState).onScrollDirectionChanged(directionUp)) {
                            notifyVerticalScrollEvent(directionUp);
                        }
                    }

                    @Override
                    public void onScrollEnded(int scrollOffsetY, int scrollExtentY) {
                        onScrollEndedInternal(true);
                    }

                    /**
                     * @param allowUpdateAfter Whether an |#onScrollOffsetOrExtentChanged()| should
                     *     be allowed. If false, updates after |#onScrollEnded()| will be ignored.
                     */
                    private void onScrollEndedInternal(boolean allowUpdateAfter) {
                        int resultPercentage =
                                assumeNonNull(mScrollState).onScrollEnded(allowUpdateAfter);
                        if (resultPercentage != SCROLL_STATE_MAX_PERCENTAGE_NOT_INCREASING) {
                            notifyGreatestScrollPercentageIncreased(resultPercentage);
                        }
                    }
                };

        mEngagementSignalWebContentsObserver =
                new WebContentsObserver() {
                    @Override
                    public void navigationEntryCommitted(LoadCommittedDetails details) {
                        if (details.isMainFrame() && !details.isSameDocument()) {
                            assumeNonNull(mScrollState).resetMaxScrollPercentage();
                        }
                    }

                    @Override
                    public void didFinishNavigationInPrimaryMainFrame(
                            NavigationHandle navigationHandle) {
                        ScrollState.recordNavigation(tab, mWebContents, navigationHandle);
                    }
                };

        GestureListenerManager gestureListenerManager =
                assumeNonNull(GestureListenerManager.fromWebContents(assumeNonNull(mWebContents)));
        if (!gestureListenerManager.hasListener(mGestureStateListener)) {
            gestureListenerManager.addListener(mGestureStateListener, ON_SCROLL_END);
        }
        mEngagementSignalWebContentsObserver.observe(mWebContents);
    }

    private void removeWebContentsDependencies(@Nullable WebContents webContents) {
        WebContents targetWebContents = webContents != null ? webContents : mWebContents;
        if (targetWebContents != null) {
            if (mGestureStateListener != null) {
                var manager = GestureListenerManager.fromWebContents(targetWebContents);
                if (manager != null) {
                    manager.removeListener(mGestureStateListener);
                }
            }
            if (mEngagementSignalWebContentsObserver != null) {
                mEngagementSignalWebContentsObserver.observe(null);
            }
        }

        mGestureStateListener = null;
        mEngagementSignalWebContentsObserver = null;
        mScrollState = null;
        mWebContents = null;
    }

    private boolean shouldSendEngagementSignal(Tab tab) {
        // NOTE: This method is also invoked on Binder threads via
        // EngagementSignalsAvailableSupplier, so it must not call UI-thread-only native/JNI
        // methods such as WebContents#isDestroyed().
        return tab != null
                && !tab.isDestroyed()
                && tab.getWebContents() != null
                && !tab.isOffTheRecord()
                // Do not report engagement signals if user does not consent to report usage.
                && PrivacyPreferencesManagerImpl.getInstance().isUsageAndCrashReportingPermitted();
    }

    /**
     * @param isDirectionUp Whether the scroll direction is up.
     */
    private void notifyVerticalScrollEvent(boolean isDirectionUp) {
        if (mScrollState == null || mScrollState.isSignalsPaused()) return;
        try {
            long currentTimeInNanos = SystemClock.elapsedRealtimeNanos();

            if (ChromeFeatureList.sCctRealtimeEngagementEventsInBackground.isEnabled()) {
                new BackgroundOnlyAsyncTask<@Nullable Void>() {
                    @Override
                    protected @Nullable Void doInBackground() {
                        mCallback.onVerticalScrollEvent(isDirectionUp, Bundle.EMPTY);
                        return null;
                    }
                }.executeOnTaskRunner(mSequencedTaskRunner);
            } else {
                mCallback.onVerticalScrollEvent(isDirectionUp, Bundle.EMPTY);
            }
            mTimeSpentInEngagementEventIpcNanos +=
                    SystemClock.elapsedRealtimeNanos() - currentTimeInNanos;
        } catch (Exception e) {
            // Catching all exceptions is really bad, but we need it here,
            // because Android exposes us to client bugs by throwing a variety
            // of exceptions. See crbug.com/40429993.
        }
    }

    /**
     * @param scrollPercentage The new scroll percentage.
     */
    private void notifyGreatestScrollPercentageIncreased(int scrollPercentage) {
        if (mScrollState == null || mScrollState.isSignalsPaused()) return;
        try {
            long currentTimeInNanos = SystemClock.elapsedRealtimeNanos();
            if (ChromeFeatureList.sCctRealtimeEngagementEventsInBackground.isEnabled()) {
                new BackgroundOnlyAsyncTask<@Nullable Void>() {
                    @Override
                    protected @Nullable Void doInBackground() {
                        mCallback.onGreatestScrollPercentageIncreased(
                                scrollPercentage, Bundle.EMPTY);
                        return null;
                    }
                }.executeOnTaskRunner(mSequencedTaskRunner);
            } else {
                mCallback.onGreatestScrollPercentageIncreased(scrollPercentage, Bundle.EMPTY);
            }
            mTimeSpentInEngagementEventIpcNanos +=
                    SystemClock.elapsedRealtimeNanos() - currentTimeInNanos;
        } catch (Exception e) {
            // Catching all exceptions is really bad, but we need it here,
            // because Android exposes us to client bugs by throwing a variety
            // of exceptions. See crbug.com/40429993.
        }
    }

    /**
     * @param didGetUserInteraction Whether user had any interaction in the current CCT session.
     */
    private void notifySessionEnded(boolean didGetUserInteraction) {
        if (mSuspendSessionEnded) {
            mSuspendSessionEnded = false;
            return;
        }

        try {
            long currentTimeInNanos = SystemClock.elapsedRealtimeNanos();
            if (ChromeFeatureList.sCctRealtimeEngagementEventsInBackground.isEnabled()) {
                new BackgroundOnlyAsyncTask<@Nullable Void>() {
                    @Override
                    protected @Nullable Void doInBackground() {
                        mCallback.onSessionEnded(didGetUserInteraction, Bundle.EMPTY);
                        return null;
                    }
                }.executeOnTaskRunner(mSequencedTaskRunner);

            } else {
                mCallback.onSessionEnded(didGetUserInteraction, Bundle.EMPTY);
            }
            mTimeSpentInEngagementEventIpcNanos +=
                    SystemClock.elapsedRealtimeNanos() - currentTimeInNanos;
            RecordHistogram.recordTimesHistogram(
                    CCT_TIME_SPENT_IN_ENGAGEMENT_IPC,
                    TimeUnit.NANOSECONDS.toMillis(mTimeSpentInEngagementEventIpcNanos));
            mTimeSpentInEngagementEventIpcNanos = 0;
        } catch (Exception e) {
            // Catching all exceptions is really bad, but we need it here,
            // because Android exposes us to client bugs by throwing a variety
            // of exceptions. See crbug.com/40429993.
        }
    }

    private void resetEngagementSignals() {
        mDidGetUserInteraction = false;
        CustomTabsConnection.getInstance().setEngagementSignalsAvailableSupplier(mSession, null);
    }

    boolean getSuspendSessionEndedForTesting() {
        return mSuspendSessionEnded;
    }

    public boolean getDidGetUserInteractionForTesting() {
        return mDidGetUserInteraction;
    }

    /**
     * Parameter tracking the scrolling journey and fragment-based pause state for the associated
     * tab. Stored on the {@link Tab} and mirrored onto {@link NavigationEntry} extra data so the
     * paused state persists across observer recreation, tab switches, reloads, and back/forward
     * navigations even if a same-document update removes the fragment from the committed URL.
     */
    @VisibleForTesting
    static class ScrollState implements UserData {
        @VisibleForTesting
        static final String ENTRY_EXTRA_DATA_SIGNALS_PAUSED_KEY = "CctEngagementSignalsPaused";

        private static final String ENTRY_EXTRA_DATA_PAUSED_VALUE = "1";
        private static final String ENTRY_EXTRA_DATA_UNPAUSED_VALUE = "0";

        private static @Nullable ScrollState sInstanceForTesting;

        private static final TabObserver sPauseStateTabObserver =
                new TabObserver() {
                    @Override
                    public void onDidFinishNavigationInPrimaryMainFrame(
                            Tab tab, NavigationHandle navigationHandle) {
                        if (tab.isDestroyed() || tab.isOffTheRecord()) return;
                        recordNavigation(tab, tab.getWebContents(), navigationHandle);
                    }

                    @Override
                    public void onContentChanged(Tab tab) {
                        if (tab.isDestroyed() || tab.isOffTheRecord()) return;
                        WebContents webContents = tab.getWebContents();
                        if (webContents != null && !webContents.isDestroyed()) {
                            ensurePauseStateInitialized(tab, webContents);
                            return;
                        }
                        ScrollState state = get(tab);
                        if (state != null) {
                            state.syncWithWebContents(null);
                        }
                    }
                };

        boolean mIsScrollActive;
        boolean mIsDirectionUp;
        int mMaxScrollPercentage;
        int mMaxReportedScrollPercentage;
        @Nullable Long mTimeLastOnScrollEnded;
        boolean mHadFirstDownScroll;

        private @Nullable WeakReference<WebContents> mObservedWebContents;
        private @Nullable WeakReference<NavigationHandle> mLastRecordedNavigation;
        private boolean mSignalsPaused;

        static TabObserver getPauseStateTabObserver() {
            return sPauseStateTabObserver;
        }

        static void ensurePauseStateInitialized(Tab tab) {
            ensurePauseStateInitialized(tab, tab.getWebContents());
        }

        static void ensurePauseStateInitialized(Tab tab, @Nullable WebContents webContents) {
            if (tab.isDestroyed()
                    || tab.isOffTheRecord()
                    || webContents == null
                    || webContents.isDestroyed()) {
                return;
            }
            ScrollState state = getOrCreate(tab);
            if (state != null) {
                state.syncWithWebContents(webContents);
            }
        }

        static void recordNavigation(
                Tab tab, @Nullable WebContents webContents, NavigationHandle navigationHandle) {
            if (tab.isDestroyed() || tab.isOffTheRecord() || !navigationHandle.hasCommitted()) {
                return;
            }
            WebContents liveWebContents =
                    webContents != null && !webContents.isDestroyed() ? webContents : null;
            ScrollState state = getOrCreate(tab);
            if (state == null) {
                boolean paused = computeSignalsPaused(false, liveWebContents, navigationHandle);
                persistEntryStateForNavigation(liveWebContents, navigationHandle, paused);
                return;
            }
            state.onDidFinishNavigationInPrimaryMainFrame(liveWebContents, navigationHandle);
        }

        boolean isSignalsPaused() {
            return mSignalsPaused;
        }

        void syncWithWebContents(@Nullable WebContents liveWebContents) {
            if (liveWebContents != null && getObservedWebContents() == liveWebContents) return;
            mObservedWebContents =
                    liveWebContents != null ? new WeakReference<>(liveWebContents) : null;
            mLastRecordedNavigation = null;
            resetScrollMetrics();
            mSignalsPaused = computeAndSeedInitialPaused(liveWebContents);
        }

        @Override
        public void destroy() {
            mObservedWebContents = null;
            mLastRecordedNavigation = null;
            mSignalsPaused = false;
            resetScrollMetrics();
        }

        /**
         * @param isDirectionUp Whether the scroll direction is up.
         * @return Whether there has been a down scroll.
         */
        boolean onScrollStarted(boolean isDirectionUp) {
            // We shouldn't get an |onScrollStarted()| call while a scroll is still in progress,
            // but it can happen. Call |onScrollEnded()| to make sure we're in a valid state.
            if (mIsScrollActive) onScrollEnded(false);
            mIsScrollActive = true;
            mIsDirectionUp = isDirectionUp;
            mTimeLastOnScrollEnded = null;
            if (isDirectionUp && !mHadFirstDownScroll) return false;
            mHadFirstDownScroll = true;
            return true;
        }

        /**
         * Updates internal state and returns whether this was a valid scroll update after a
         * scroll-end.
         *
         * @param forceUpdate Whether apply the update regardless of the current scroll state.
         * @return Whether this was a valid update that came after a scroll end event. The
         *     `forceUpdate` param has no effect on the return value.
         */
        boolean onScrollUpdate(
                int verticalScrollOffset, int maxVerticalScrollOffset, boolean forceUpdate) {
            boolean validUpdateAfterScrollEnd = isValidUpdateAfterScrollEnd();
            if (!mHadFirstDownScroll && !forceUpdate) return validUpdateAfterScrollEnd;
            if (mIsScrollActive || validUpdateAfterScrollEnd || forceUpdate) {
                int scrollPercentage =
                        Math.round(((float) verticalScrollOffset / maxVerticalScrollOffset) * 100);
                scrollPercentage = MathUtils.clamp(scrollPercentage, 0, 100);
                if (scrollPercentage > mMaxScrollPercentage) {
                    mMaxScrollPercentage = scrollPercentage;
                }
            }
            mTimeLastOnScrollEnded = null;
            return validUpdateAfterScrollEnd;
        }

        /**
         * @return Whether the scrolling direction actually changed during an active scroll.
         */
        boolean onScrollDirectionChanged(boolean isDirectionUp) {
            if (mIsScrollActive && isDirectionUp != mIsDirectionUp) {
                // If the scroll direction changed, either the previous direction was or the new
                // direction is a down scroll.
                mHadFirstDownScroll = true;
                mIsDirectionUp = isDirectionUp;
                return true;
            }
            return false;
        }

        /**
         * @param allowUpdateAfter Whether to allow a scroll update event to be processed after this
         *        event.
         * @return the MaxReportedScrollPercentage, or SCROLL_STATE_MAX_PERCENTAGE_NOT_INCREASING if
         *         we don't want to report.
         */
        int onScrollEnded(boolean allowUpdateAfter) {
            int reportedPercentage = SCROLL_STATE_MAX_PERCENTAGE_NOT_INCREASING;
            int maxScrollPercentageFivesMultiple =
                    mMaxScrollPercentage - (mMaxScrollPercentage % SCROLL_PERCENTAGE_GRANULARITY);
            if (maxScrollPercentageFivesMultiple > mMaxReportedScrollPercentage) {
                mMaxReportedScrollPercentage = maxScrollPercentageFivesMultiple;
                reportedPercentage = mMaxReportedScrollPercentage;
            }
            if (allowUpdateAfter) {
                mTimeLastOnScrollEnded = SystemClock.elapsedRealtime();
            }
            mIsScrollActive = false;
            return reportedPercentage;
        }

        void resetMaxScrollPercentage() {
            mMaxScrollPercentage = 0;
            mMaxReportedScrollPercentage = 0;
            mHadFirstDownScroll = false;
        }

        private void resetScrollMetrics() {
            resetMaxScrollPercentage();
            mIsScrollActive = false;
            mTimeLastOnScrollEnded = null;
        }

        private @Nullable WebContents getObservedWebContents() {
            return mObservedWebContents != null ? mObservedWebContents.get() : null;
        }

        private void onDidFinishNavigationInPrimaryMainFrame(
                @Nullable WebContents liveWebContents, NavigationHandle navigationHandle) {
            if (liveWebContents != null && getObservedWebContents() != liveWebContents) {
                mObservedWebContents = new WeakReference<>(liveWebContents);
                mLastRecordedNavigation = null;
                resetScrollMetrics();
                mSignalsPaused = false;
            }

            if (getObservedWebContents() == liveWebContents
                    && mLastRecordedNavigation != null
                    && mLastRecordedNavigation.get() == navigationHandle) {
                return;
            }

            mSignalsPaused =
                    computeSignalsPaused(mSignalsPaused, liveWebContents, navigationHandle);
            persistEntryStateForNavigation(liveWebContents, navigationHandle, mSignalsPaused);
            mLastRecordedNavigation = new WeakReference<>(navigationHandle);
        }

        private static boolean computeAndSeedInitialPaused(@Nullable WebContents liveWebContents) {
            if (liveWebContents == null || liveWebContents.isDestroyed()) return false;
            Boolean entryState = getCommittedEntryPauseState(liveWebContents);
            if (entryState != null) {
                return entryState;
            }
            boolean paused =
                    hasFragment(liveWebContents.getLastCommittedUrl())
                            || hasOriginalEntryUrlFragment(liveWebContents);
            setCommittedEntryPaused(liveWebContents, paused);
            return paused;
        }

        private static boolean computeSignalsPaused(
                boolean currentSignalsPaused,
                @Nullable WebContents webContents,
                NavigationHandle navigationHandle) {
            boolean hasFragment = hasFragment(navigationHandle.getUrl());
            if (!navigationHandle.isSameDocument()) {
                if (navigationHandle.isReload()) {
                    if (navigationHandle.isRedirect() && !navigationHandle.isSameOrigin()) {
                        return hasFragment;
                    }
                    return currentSignalsPaused
                            || hasFragment
                            || isCommittedEntryPaused(webContents);
                }
                if (navigationHandle.isPageActivation()
                        || navigationHandle.isHistory()
                        || navigationHandle.isRestore()) {
                    return hasFragment || isCommittedEntryPaused(webContents);
                }
                return hasFragment;
            }
            if (hasFragment
                    && !navigationHandle.isHistory()
                    && !navigationHandle.isRendererInitiated()) {
                // Browser-initiated non-history same-document fragment navigations (e.g. a new
                // intent or hidden-tab fragment-mismatch load) can scroll to an externally chosen
                // fragment.
                return true;
            }
            return currentSignalsPaused
                    || Boolean.TRUE.equals(getCommittedEntryPauseState(webContents));
        }

        private static void persistEntryStateForNavigation(
                @Nullable WebContents liveWebContents,
                NavigationHandle navigationHandle,
                boolean paused) {
            if (paused) {
                if (!navigationHandle.isSameDocument() || !navigationHandle.isHistory()) {
                    setCommittedEntryPaused(liveWebContents, true);
                }
            } else if (!navigationHandle.isSameDocument()) {
                setCommittedEntryPaused(liveWebContents, false);
            }
        }

        private static void setCommittedEntryPaused(
                @Nullable WebContents webContents, boolean paused) {
            if (webContents == null || webContents.isDestroyed()) return;
            NavigationController controller = webContents.getNavigationController();
            if (controller == null) return;
            int index = controller.getLastCommittedEntryIndex();
            if (index >= 0) {
                controller.setEntryExtraData(
                        index,
                        ENTRY_EXTRA_DATA_SIGNALS_PAUSED_KEY,
                        paused ? ENTRY_EXTRA_DATA_PAUSED_VALUE : ENTRY_EXTRA_DATA_UNPAUSED_VALUE);
            }
        }

        private static @Nullable Boolean getCommittedEntryPauseState(
                @Nullable WebContents webContents) {
            if (webContents == null || webContents.isDestroyed()) return null;
            NavigationController controller = webContents.getNavigationController();
            if (controller == null) return null;
            int index = controller.getLastCommittedEntryIndex();
            if (index < 0) return null;
            String extraData =
                    controller.getEntryExtraData(index, ENTRY_EXTRA_DATA_SIGNALS_PAUSED_KEY);
            if (ENTRY_EXTRA_DATA_PAUSED_VALUE.equals(extraData)) return Boolean.TRUE;
            if (ENTRY_EXTRA_DATA_UNPAUSED_VALUE.equals(extraData)) return Boolean.FALSE;
            return null;
        }

        private static boolean hasOriginalEntryUrlFragment(@Nullable WebContents webContents) {
            if (webContents == null || webContents.isDestroyed()) return false;
            NavigationController controller = webContents.getNavigationController();
            if (controller == null) return false;
            int index = controller.getLastCommittedEntryIndex();
            if (index < 0) return false;
            NavigationEntry entry = controller.getEntryAtIndex(index);
            return entry != null && hasFragment(entry.getOriginalUrl());
        }

        private static boolean isCommittedEntryPaused(@Nullable WebContents webContents) {
            Boolean entryState = getCommittedEntryPauseState(webContents);
            return entryState != null ? entryState : hasOriginalEntryUrlFragment(webContents);
        }

        private static @Nullable ScrollState get(Tab tab) {
            if (sInstanceForTesting != null) return sInstanceForTesting;
            if (tab.isDestroyed()) return null;
            UserDataHost host = tab.getUserDataHost();
            return host != null ? host.getUserData(ScrollState.class) : null;
        }

        private static @Nullable ScrollState getOrCreate(Tab tab) {
            if (sInstanceForTesting != null) return sInstanceForTesting;
            if (tab.isDestroyed()) return null;
            UserDataHost host = tab.getUserDataHost();
            if (host == null) return null;
            ScrollState state = host.getUserData(ScrollState.class);
            if (state == null) {
                state = host.setUserData(ScrollState.class, new ScrollState());
            }
            return state;
        }

        private static boolean hasFragment(@Nullable GURL url) {
            return url != null && !url.getRef().isEmpty();
        }

        static ScrollState from(Tab tab) {
            if (sInstanceForTesting != null) return sInstanceForTesting;

            ScrollState scrollState = tab.getUserDataHost().getUserData(ScrollState.class);
            if (scrollState == null) {
                scrollState = new ScrollState();
                tab.getUserDataHost().setUserData(ScrollState.class, scrollState);
            }
            return scrollState;
        }

        private boolean isValidUpdateAfterScrollEnd() {
            return !mIsScrollActive
                    && mTimeLastOnScrollEnded != null
                    && (SystemClock.elapsedRealtime() - mTimeLastOnScrollEnded)
                            <= DEFAULT_AFTER_SCROLL_END_THRESHOLD_MS;
        }

        static void setInstanceForTesting(@Nullable ScrollState instance) {
            sInstanceForTesting = instance;
            ResettersForTesting.register(() -> sInstanceForTesting = null);
        }
    }
}
