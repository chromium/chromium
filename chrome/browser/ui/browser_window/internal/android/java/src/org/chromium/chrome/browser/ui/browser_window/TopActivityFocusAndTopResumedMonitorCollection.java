// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.browser_window;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.base.TimeUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.lifecycle.TopResumedActivityChangedObserver;
import org.chromium.chrome.browser.lifecycle.WindowFocusChangedObserver;
import org.chromium.chrome.browser.ui.browser_window.ChromeAndroidTask.ActivityScopedObjects;
import org.chromium.ui.base.ActivityWindowAndroid;

import java.util.LinkedHashMap;
import java.util.Map;

/**
 * A singleton collection of monitors, one for the top {@code Activity} of each {@link
 * ChromeAndroidTask}, that records metrics for periods where one top {@code Activity} has window
 * focus while a different top {@code Activity} on the same display is the top-resumed {@code
 * Activity}.
 *
 * <p>Android expects the top-resumed {@code Activity} to be the focused app. Brief splits can
 * happen during normal window switches since focus and top-resumed changes are delivered
 * separately. Long splits indicate that the OS failed to move the top-resumed state to the focused
 * top {@code Activity}. See crbug.com/585677760.
 *
 * <p>This class only records metrics. It doesn't change any behavior.
 */
@NullMarked
final class TopActivityFocusAndTopResumedMonitorCollection {
    @VisibleForTesting
    static final String FOCUS_AND_TOP_RESUMED_SPLIT_STARTED_HISTOGRAM =
            "Android.BrowserWindow.TopActivityFocusAndTopResumedSplit.Started";

    @VisibleForTesting
    static final String FOCUS_AND_TOP_RESUMED_SPLIT_DURATION_HISTOGRAM =
            "Android.BrowserWindow.TopActivityFocusAndTopResumedSplit.Duration";

    private static @Nullable TopActivityFocusAndTopResumedMonitorCollection sInstance;

    /**
     * Tracks window focus and top-resumed state of one top {@code Activity}. It is registered with
     * the top {@code Activity}'s {@link ActivityLifecycleDispatcher} in {@link #startMonitoring}
     * and unregistered in {@link #stopMonitoring}.
     */
    @VisibleForTesting
    static final class Monitor
            implements WindowFocusChangedObserver, TopResumedActivityChangedObserver {
        final ActivityWindowAndroid mActivityWindowAndroid;
        final ActivityLifecycleDispatcher mLifecycleDispatcher;
        private boolean mHasFocus;

        /**
         * {@link TimeUtils#elapsedRealtimeMillis()} when the top {@code Activity} last became
         * top-resumed, or null if it isn't top-resumed.
         *
         * <p>Used to pick the most recent top-resumed {@code Activity} if more than one reports
         * being top-resumed.
         */
        private @Nullable Long mTopResumedTimeMs;

        private Monitor(
                ActivityWindowAndroid activityWindowAndroid,
                ActivityLifecycleDispatcher lifecycleDispatcher) {
            mActivityWindowAndroid = activityWindowAndroid;
            mLifecycleDispatcher = lifecycleDispatcher;
            Activity activity = activityWindowAndroid.getActivity().get();
            mHasFocus = assumeNonNull(activity).hasWindowFocus();
            setTopResumed(activityWindowAndroid.isTopResumedActivity());
        }

        private void setTopResumed(boolean isTopResumed) {
            mTopResumedTimeMs = isTopResumed ? TimeUtils.elapsedRealtimeMillis() : null;
        }

        private int getDisplayId() {
            return mActivityWindowAndroid.getDisplay().getDisplayId();
        }

        @Override
        public void onWindowFocusChanged(boolean hasFocus) {
            mHasFocus = hasFocus;
            getInstance().updateMonitorState();
        }

        @Override
        public void onTopResumedActivityChanged(boolean isTopResumedActivity) {
            setTopResumed(isTopResumedActivity);
            getInstance().updateMonitorState();
        }
    }

    /** The top Activities in a focus-and-top-resumed split, and when the split started. */
    private static final class FocusAndTopResumedSplit {
        private final Monitor mFocused;
        private final Monitor mTopResumed;
        private final long mStartTimeMs;

        private FocusAndTopResumedSplit(Monitor focused, Monitor topResumed, long startTimeMs) {
            mFocused = focused;
            mTopResumed = topResumed;
            mStartTimeMs = startTimeMs;
        }

        private boolean matches(@Nullable Monitor focused, @Nullable Monitor topResumed) {
            return mFocused == focused && mTopResumed == topResumed;
        }
    }

    private final Map<ActivityWindowAndroid, Monitor> mMonitors = new LinkedHashMap<>();

    /** The current split, or null if there is no split being recorded. */
    private @Nullable FocusAndTopResumedSplit mCurrentSplit;

    static TopActivityFocusAndTopResumedMonitorCollection getInstance() {
        ThreadUtils.assertOnUiThread();
        if (sInstance == null) {
            sInstance = new TopActivityFocusAndTopResumedMonitorCollection();
            ResettersForTesting.register(() -> sInstance = null);
        }
        return sInstance;
    }

    private TopActivityFocusAndTopResumedMonitorCollection() {}

    /**
     * Starts monitoring a top {@code Activity}.
     *
     * @param topActivityScopedObjects The {@link ActivityScopedObjects} of the top {@code
     *     Activity}.
     * @param lifecycleDispatcher The top {@code Activity}'s {@link ActivityLifecycleDispatcher}.
     */
    void startMonitoring(
            ActivityScopedObjects topActivityScopedObjects,
            ActivityLifecycleDispatcher lifecycleDispatcher) {
        ThreadUtils.assertOnUiThread();
        var activityWindowAndroid = topActivityScopedObjects.mActivityWindowAndroid;
        assert !mMonitors.containsKey(activityWindowAndroid) : "Already monitoring.";

        var monitor = new Monitor(activityWindowAndroid, lifecycleDispatcher);
        mMonitors.put(activityWindowAndroid, monitor);
        lifecycleDispatcher.register(monitor);
        updateMonitorState();
    }

    /** Stops monitoring the top {@code Activity} associated with {@code activityWindowAndroid}. */
    void stopMonitoring(ActivityWindowAndroid activityWindowAndroid) {
        ThreadUtils.assertOnUiThread();
        var monitor = mMonitors.remove(activityWindowAndroid);
        if (monitor == null) return;

        monitor.mLifecycleDispatcher.unregister(monitor);
        updateMonitorState();
    }

    boolean hasFocusAndTopResumedSplitForTesting() {
        return mCurrentSplit != null;
    }

    private void updateMonitorState() {
        ThreadUtils.assertOnUiThread();

        // Find the most recent top-resumed top Activity.
        Monitor topResumed = null;
        long topResumedTimeMs = 0;
        for (var monitor : mMonitors.values()) {
            Long timeMs = monitor.mTopResumedTimeMs;
            if (timeMs != null && (topResumed == null || timeMs > topResumedTimeMs)) {
                topResumed = monitor;
                topResumedTimeMs = timeMs;
            }
        }

        // Find the focused top Activity on the top-resumed one's display. It is the top-resumed
        // top Activity itself unless there is a split.
        Monitor focused = null;
        if (topResumed != null) {
            if (topResumed.mHasFocus) {
                focused = topResumed;
            } else {
                int displayId = topResumed.getDisplayId();
                for (var monitor : mMonitors.values()) {
                    if (monitor.mHasFocus && monitor.getDisplayId() == displayId) {
                        focused = monitor;
                        break;
                    }
                }
            }
        }

        // End the current split if its top Activities are no longer the ones in a split. This
        // happens when e.g. the focused top Activity loses focus, the top-resumed state moves to
        // another top Activity (including the focused one), focus moves to another top Activity, or
        // a top Activity in the split is no longer monitored.
        if (mCurrentSplit != null && !mCurrentSplit.matches(focused, topResumed)) {
            RecordHistogram.recordLongTimesHistogram100(
                    FOCUS_AND_TOP_RESUMED_SPLIT_DURATION_HISTOGRAM,
                    TimeUtils.elapsedRealtimeMillis() - mCurrentSplit.mStartTimeMs);
            mCurrentSplit = null;
        }

        // Start a new split if there is one.
        if (focused != null && focused != topResumed && mCurrentSplit == null) {
            assumeNonNull(topResumed);
            mCurrentSplit =
                    new FocusAndTopResumedSplit(
                            focused, topResumed, TimeUtils.elapsedRealtimeMillis());
            RecordHistogram.recordBooleanHistogram(
                    FOCUS_AND_TOP_RESUMED_SPLIT_STARTED_HISTOGRAM, true);
        }
    }
}
