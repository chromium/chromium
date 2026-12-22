// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ttc;

import android.app.Activity;
import android.os.Handler;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.ApplicationStatus.ActivityStateListener;
import org.chromium.base.ThreadUtils;
import org.chromium.build.annotations.NullMarked;

import java.util.ArrayList;
import java.util.Collections;
import java.util.HashSet;
import java.util.Set;
import java.util.WeakHashMap;

/**
 * Ends a profile's TTC session once no window that hosts the session UI is visible.
 *
 * <p>A session belongs to the profile, not to the window it was started from: voice focus and the
 * session UI follow the window the user is in. So one window stopping, closing or switching to
 * incognito must not end the session while another window is still visible. Microphone capture
 * can't continue in the background, so the session ends when the last visible window goes away.
 *
 * <p>A window reports here only once its native side is up, but the OS stops the previous window as
 * soon as a newly launched one is resumed, which can be before that. So when the last visible
 * window goes away while a browser window activity is visible that hasn't reported yet (for example
 * one the session itself just opened with create_window), the session is kept until that activity
 * either reports or stops. Every window reports once ready, whether or not it hosts the session UI
 * and whichever profile it belongs to, so neither an incognito window nor a window of another
 * profile is waited for once it is up.
 *
 * <p>An activity that is recreated, e.g. for a theme or display change, stops before its
 * replacement is created. Android creates the replacement right away, without handling any other
 * message in between, so a window going away for recreation is only checked after the current
 * message. By then the replacement is visible and is waited for like any other starting window.
 *
 * <p>There is one tracker per profile, owned by its {@link TtcKeyedService}. Which activities are
 * ready is shared by all trackers, since an activity reports only once and a tracker can't tell
 * which profile an activity that hasn't reported belongs to.
 */
@NullMarked
class TtcSessionWindowTracker {
    // Activities of windows whose native side is up, hosting a session UI or not, of any profile.
    // A visible activity of the same type that isn't among them is still starting.
    private static final Set<Activity> sReadyActivities =
            Collections.newSetFromMap(new WeakHashMap<>());

    // Activity classes seen in onWindowReady(), kept so GC doesn't lose them.
    private static final Set<Class<? extends Activity>> sHostActivityClasses = new HashSet<>();

    // Trackers that are keeping their session alive for an activity that is still starting.
    private static final Set<TtcSessionWindowTracker> sWaitingTrackers = new HashSet<>();

    private final Runnable mEndSession;
    private final Runnable mOnVisibleWindowsChanged;
    private final Handler mHandler = ThreadUtils.getUiThreadHandler();
    private final Runnable mCheckAfterRecreate = this::checkAfterRecreate;

    // Windows hosting a visible session UI.
    private final Set<Object> mVisibleWindows = new HashSet<>();

    // Set while the session is being kept alive for an activity that is still starting.
    private boolean mWaitingForWindow;

    // Set once the service has shut down, after which windows are no longer tracked.
    private boolean mDestroyed;

    private final ActivityStateListener mActivityStateListener =
            (activity, newState) -> {
                if (newState != ActivityState.STOPPED && newState != ActivityState.DESTROYED) {
                    return;
                }
                if (activity.isChangingConfigurations()) {
                    postCheckAfterRecreate();
                } else {
                    endSessionUnlessWindowStarting();
                }
            };

    /**
     * @param endSession Ends the profile's session. Run when the last visible window goes away.
     * @param onVisibleWindowsChanged Run when a window is added or removed.
     */
    TtcSessionWindowTracker(Runnable endSession, Runnable onVisibleWindowsChanged) {
        mEndSession = endSession;
        mOnVisibleWindowsChanged = onVisibleWindowsChanged;
    }

    /**
     * Records that the window with {@code activity} has its native side up, so no profile's session
     * waits for it any longer. A window that hosts a session UI must call {@link #addVisibleWindow}
     * on that profile's tracker first if it is visible, since this may otherwise end the session it
     * was being kept alive for.
     */
    static void onWindowReady(Activity activity) {
        ThreadUtils.assertOnUiThread();
        sReadyActivities.add(activity);
        sHostActivityClasses.add(activity.getClass());
        // Copied because a tracker that stops waiting removes itself.
        for (TtcSessionWindowTracker tracker : new ArrayList<>(sWaitingTrackers)) {
            // Ending one session may have stopped another tracker from waiting.
            if (tracker.mWaitingForWindow) tracker.endSessionUnlessWindowStarting();
        }
    }

    /**
     * Forgets which windows reported ready and stops every tracker from waiting, without ending its
     * session. A test whose activities don't outlive it registers this with ResettersForTesting, so
     * that the next test starts clean. It isn't registered from {@link #onWindowReady}, because
     * tests that reuse an activity across test cases need that activity to stay ready.
     */
    static void resetForTesting() {
        // Copied because a tracker that stops waiting removes itself.
        for (TtcSessionWindowTracker tracker : new ArrayList<>(sWaitingTrackers)) {
            tracker.setWaitingForWindow(false);
        }
        sReadyActivities.clear();
        sHostActivityClasses.clear();
    }

    /** Records that {@code window} is visible and hosting the session UI. Idempotent. */
    void addVisibleWindow(Object window) {
        ThreadUtils.assertOnUiThread();
        // A window that isn't tracked can't end the session or start a wait when it is removed.
        if (mDestroyed) return;
        boolean added = mVisibleWindows.add(window);
        setWaitingForWindow(false);
        if (added) mOnVisibleWindowsChanged.run();
    }

    /** Whether {@code window} is visible and hosting the session UI. */
    boolean isVisibleWindow(Object window) {
        return mVisibleWindows.contains(window);
    }

    /** Same as {@link #removeVisibleWindow(Object, boolean)} for a window that isn't recreating. */
    void removeVisibleWindow(Object window) {
        removeVisibleWindow(window, /* recreating= */ false);
    }

    /**
     * Records that {@code window} no longer hosts a visible session UI, and ends the session if it
     * was the last one and no other browser window is still starting. If {@code recreating}, that
     * check runs after the current message, once the replacement is visible. No-op for a window
     * that isn't tracked.
     */
    void removeVisibleWindow(Object window, boolean recreating) {
        ThreadUtils.assertOnUiThread();
        if (!mVisibleWindows.remove(window)) return;
        if (mVisibleWindows.isEmpty()) {
            if (recreating) {
                postCheckAfterRecreate();
            } else {
                endSessionUnlessWindowStarting();
            }
        }
        mOnVisibleWindowsChanged.run();
    }

    /** Unregisters any active listener and stops tracking windows. */
    void destroy() {
        ThreadUtils.assertOnUiThread();
        mDestroyed = true;
        mHandler.removeCallbacks(mCheckAfterRecreate);
        setWaitingForWindow(false);
        mVisibleWindows.clear();
    }

    private void postCheckAfterRecreate() {
        // A recreated activity reports both STOPPED and DESTROYED; one check is enough.
        mHandler.removeCallbacks(mCheckAfterRecreate);
        mHandler.post(mCheckAfterRecreate);
    }

    private void checkAfterRecreate() {
        // The replacement may have shown up and registered already.
        if (mVisibleWindows.isEmpty()) endSessionUnlessWindowStarting();
    }

    private void endSessionUnlessWindowStarting() {
        for (Activity activity : ApplicationStatus.getRunningActivities()) {
            if (isVisible(activity) && isStartingHostActivity(activity)) {
                setWaitingForWindow(true);
                return;
            }
        }
        setWaitingForWindow(false);
        mEndSession.run();
    }

    private void setWaitingForWindow(boolean waiting) {
        if (waiting == mWaitingForWindow) return;
        mWaitingForWindow = waiting;
        if (waiting) {
            sWaitingTrackers.add(this);
            ApplicationStatus.registerStateListenerForAllActivities(mActivityStateListener);
        } else {
            sWaitingTrackers.remove(this);
            ApplicationStatus.unregisterActivityStateListener(mActivityStateListener);
        }
    }

    /**
     * Whether {@code activity} is of a type that hosts the session UI but hasn't reported ready.
     * The type check runs both ways because the activities that host it are related by inheritance:
     * ChromeTabbedActivity2 extends ChromeTabbedActivity for pre-S multi-window, and a browser
     * test's first window is a subclass of the ChromeTabbedActivity that create_window opens.
     */
    private boolean isStartingHostActivity(Activity activity) {
        if (sReadyActivities.contains(activity)) return false;
        for (Class<? extends Activity> hostClass : sHostActivityClasses) {
            if (hostClass.isInstance(activity) || activity.getClass().isAssignableFrom(hostClass)) {
                return true;
            }
        }
        return false;
    }

    private static boolean isVisible(Activity activity) {
        @ActivityState int state = ApplicationStatus.getStateForActivity(activity);
        return state == ActivityState.STARTED
                || state == ActivityState.RESUMED
                || state == ActivityState.PAUSED;
    }
}
