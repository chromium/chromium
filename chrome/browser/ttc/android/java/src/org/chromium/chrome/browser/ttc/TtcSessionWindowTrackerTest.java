// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ttc;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import android.app.Activity;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.test.BaseRobolectricTestRunner;

/** Unit tests for {@link TtcSessionWindowTracker}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(manifest = Config.NONE)
public class TtcSessionWindowTrackerTest {
    /** Stands in for the production browser window activity. */
    public static class HostActivity extends Activity {
        boolean mChangingConfigurations;

        @Override
        public boolean isChangingConfigurations() {
            return mChangingConfigurations;
        }
    }

    /** Stands in for a browser test's window activity, a subclass of the production one. */
    public static class TestHostActivity extends HostActivity {}

    /** An activity that never hosts the session UI, e.g. settings. */
    public static class OtherActivity extends Activity {}

    private final Object mWindowA = new Object();
    private final Object mWindowB = new Object();

    private int mEndSessionCount;
    private int mWindowsChangedCount;
    private TtcSessionWindowTracker mTracker;

    @Before
    public void setUp() {
        ResettersForTesting.register(TtcSessionWindowTracker::resetForTesting);
        mTracker =
                new TtcSessionWindowTracker(() -> mEndSessionCount++, () -> mWindowsChangedCount++);
    }

    /** Creates an activity that {@link ApplicationStatus} tracks in {@code state}. */
    private static Activity createActivity(
            Class<? extends Activity> activityClass, @ActivityState int state) {
        // create() reports CREATED to ApplicationStatus, which must precede any other state.
        Activity activity = Robolectric.buildActivity(activityClass).create().get();
        if (state != ActivityState.CREATED) {
            ApplicationStatus.onStateChangeForTesting(activity, state);
        }
        return activity;
    }

    /** Adds {@code window} as a visible hosting window whose activity is a stopped host. */
    private void addStoppedHostWindow(Object window) {
        mTracker.addVisibleWindow(window);
        TtcSessionWindowTracker.onWindowReady(
                createActivity(HostActivity.class, ActivityState.STOPPED));
    }

    @Test
    public void testEndsSessionOnlyWhenLastWindowRemoved() {
        addStoppedHostWindow(mWindowA);
        addStoppedHostWindow(mWindowB);

        mTracker.removeVisibleWindow(mWindowA);
        assertEquals(0, mEndSessionCount);

        mTracker.removeVisibleWindow(mWindowB);
        assertEquals(1, mEndSessionCount);
    }

    @Test
    public void testReportsWindowChanges() {
        mTracker.addVisibleWindow(mWindowA);
        assertTrue(mTracker.isVisibleWindow(mWindowA));
        assertEquals(1, mWindowsChangedCount);

        // Neither adding a tracked window nor removing an untracked one changes anything.
        mTracker.addVisibleWindow(mWindowA);
        mTracker.removeVisibleWindow(mWindowB);
        assertEquals(1, mWindowsChangedCount);

        // Reported even when it ends the session.
        mTracker.removeVisibleWindow(mWindowA);
        assertFalse(mTracker.isVisibleWindow(mWindowA));
        assertEquals(2, mWindowsChangedCount);
        assertEquals(1, mEndSessionCount);
    }

    @Test
    public void testRemovingUntrackedWindowIsNoOp() {
        mTracker.removeVisibleWindow(mWindowA);
        assertEquals(0, mEndSessionCount);

        addStoppedHostWindow(mWindowA);
        mTracker.removeVisibleWindow(mWindowB);
        assertEquals(0, mEndSessionCount);
    }

    @Test
    public void testRemovingWindowTwiceEndsSessionOnce() {
        addStoppedHostWindow(mWindowA);

        mTracker.removeVisibleWindow(mWindowA);
        mTracker.removeVisibleWindow(mWindowA);
        assertEquals(1, mEndSessionCount);
    }

    @Test
    public void testAddingWindowTwiceIsIdempotent() {
        addStoppedHostWindow(mWindowA);
        mTracker.addVisibleWindow(mWindowA);

        mTracker.removeVisibleWindow(mWindowA);
        assertEquals(1, mEndSessionCount);
    }

    @Test
    public void testTracksWindowsAgainAfterSessionEnded() {
        addStoppedHostWindow(mWindowA);
        mTracker.removeVisibleWindow(mWindowA);
        assertEquals(1, mEndSessionCount);

        mTracker.addVisibleWindow(mWindowA);
        addStoppedHostWindow(mWindowB);
        mTracker.removeVisibleWindow(mWindowB);
        assertEquals(1, mEndSessionCount);

        mTracker.removeVisibleWindow(mWindowA);
        assertEquals(2, mEndSessionCount);
    }

    @Test
    public void testWindowWithoutActivityIsTracked() {
        mTracker.addVisibleWindow(mWindowA);
        mTracker.removeVisibleWindow(mWindowA);
        assertEquals(1, mEndSessionCount);
    }

    // The last window stops while a new browser window is visible but still starting, as when
    // the session itself opened the window: the session waits for it to register.
    @Test
    public void testWaitsForVisibleStartingHostActivity() {
        addStoppedHostWindow(mWindowA);
        Activity starting = createActivity(HostActivity.class, ActivityState.RESUMED);

        mTracker.removeVisibleWindow(mWindowA);
        assertEquals(0, mEndSessionCount);

        mTracker.addVisibleWindow(mWindowB);
        TtcSessionWindowTracker.onWindowReady(starting);
        mTracker.removeVisibleWindow(mWindowB);
        assertEquals(1, mEndSessionCount);
    }

    @Test
    public void testEndsSessionWhenStartingActivityStops() {
        addStoppedHostWindow(mWindowA);
        Activity starting = createActivity(HostActivity.class, ActivityState.STARTED);

        mTracker.removeVisibleWindow(mWindowA);
        // Pausing is still visible, e.g. behind a dialog.
        ApplicationStatus.onStateChangeForTesting(starting, ActivityState.PAUSED);
        assertEquals(0, mEndSessionCount);

        ApplicationStatus.onStateChangeForTesting(starting, ActivityState.STOPPED);
        assertEquals(1, mEndSessionCount);

        // The wait is over; later activity changes don't end the session again.
        ApplicationStatus.onStateChangeForTesting(starting, ActivityState.DESTROYED);
        assertEquals(1, mEndSessionCount);
    }

    @Test
    public void testEndsSessionWhenStartingActivityDestroyed() {
        addStoppedHostWindow(mWindowA);
        Activity starting = createActivity(HostActivity.class, ActivityState.RESUMED);

        mTracker.removeVisibleWindow(mWindowA);
        ApplicationStatus.onStateChangeForTesting(starting, ActivityState.DESTROYED);
        assertEquals(1, mEndSessionCount);
    }

    // The window that was being waited for comes up but doesn't host the session, e.g. because it
    // is incognito: nothing is left to wait for.
    @Test
    public void testEndsSessionWhenStartingActivityIsReadyWithoutHosting() {
        addStoppedHostWindow(mWindowA);
        Activity starting = createActivity(HostActivity.class, ActivityState.RESUMED);

        mTracker.removeVisibleWindow(mWindowA);
        assertEquals(0, mEndSessionCount);

        TtcSessionWindowTracker.onWindowReady(starting);
        assertEquals(1, mEndSessionCount);
    }

    // A visible window that is up but doesn't host the session, e.g. an incognito window, or one
    // that stopped hosting it while still visible, isn't waited for.
    @Test
    public void testDoesNotWaitForReadyVisibleActivity() {
        Activity detaching = createActivity(HostActivity.class, ActivityState.RESUMED);
        mTracker.addVisibleWindow(mWindowA);
        TtcSessionWindowTracker.onWindowReady(detaching);
        addStoppedHostWindow(mWindowB);
        TtcSessionWindowTracker.onWindowReady(
                createActivity(HostActivity.class, ActivityState.RESUMED));
        mTracker.removeVisibleWindow(mWindowA);
        assertEquals(0, mEndSessionCount);

        mTracker.removeVisibleWindow(mWindowB);
        assertEquals(1, mEndSessionCount);
    }

    @Test
    public void testDoesNotWaitForOtherActivityTypes() {
        addStoppedHostWindow(mWindowA);
        createActivity(OtherActivity.class, ActivityState.RESUMED);

        mTracker.removeVisibleWindow(mWindowA);
        assertEquals(1, mEndSessionCount);
    }

    @Test
    public void testDoesNotWaitForInvisibleHostActivity() {
        addStoppedHostWindow(mWindowA);
        createActivity(HostActivity.class, ActivityState.CREATED);

        mTracker.removeVisibleWindow(mWindowA);
        assertEquals(1, mEndSessionCount);
    }

    // A browser test's window is a subclass of the production activity that a new window uses.
    @Test
    public void testWaitsForSuperclassOfHostActivity() {
        mTracker.addVisibleWindow(mWindowA);
        TtcSessionWindowTracker.onWindowReady(
                createActivity(TestHostActivity.class, ActivityState.STOPPED));
        createActivity(HostActivity.class, ActivityState.RESUMED);

        mTracker.removeVisibleWindow(mWindowA);
        assertEquals(0, mEndSessionCount);
    }

    @Test
    public void testWaitsForSubclassOfHostActivity() {
        addStoppedHostWindow(mWindowA);
        createActivity(TestHostActivity.class, ActivityState.RESUMED);

        mTracker.removeVisibleWindow(mWindowA);
        assertEquals(0, mEndSessionCount);
    }

    @Test
    public void testDestroyStopsWaitingForStartingActivity() {
        addStoppedHostWindow(mWindowA);
        Activity starting = createActivity(HostActivity.class, ActivityState.RESUMED);

        mTracker.removeVisibleWindow(mWindowA);
        mTracker.destroy();

        TtcSessionWindowTracker.onWindowReady(starting);
        assertEquals(0, mEndSessionCount);

        ApplicationStatus.onStateChangeForTesting(starting, ActivityState.STOPPED);
        assertEquals(0, mEndSessionCount);
    }

    // A window that shows up after the service shut down mustn't start a new wait.
    @Test
    public void testIgnoresWindowsAfterDestroy() {
        addStoppedHostWindow(mWindowA);
        mTracker.destroy();
        Activity starting = createActivity(HostActivity.class, ActivityState.RESUMED);

        mTracker.addVisibleWindow(mWindowB);
        mTracker.removeVisibleWindow(mWindowB);
        assertEquals(0, mEndSessionCount);

        ApplicationStatus.onStateChangeForTesting(starting, ActivityState.STOPPED);
        assertEquals(0, mEndSessionCount);
    }

    // Each profile has its own tracker, but which activities are ready is shared by all of them.

    // A window of another profile reports ready before this profile's tracker exists, e.g. because
    // this profile is loaded later. It isn't waited for.
    @Test
    public void testDoesNotWaitForWindowThatWasReadyBeforeTrackerExisted() {
        TtcSessionWindowTracker.onWindowReady(
                createActivity(HostActivity.class, ActivityState.RESUMED));
        TtcSessionWindowTracker laterTracker =
                new TtcSessionWindowTracker(() -> mEndSessionCount++, () -> {});
        laterTracker.addVisibleWindow(mWindowA);

        laterTracker.removeVisibleWindow(mWindowA);
        assertEquals(1, mEndSessionCount);
    }

    // Every tracker that waits for a starting window checks again once it is ready. The session
    // that the window hosts is kept, and a session of another profile ends.
    @Test
    public void testReadyWindowEndsOnlyTheSessionsItDoesNotHost() {
        int[] otherEndSessionCount = {0};
        TtcSessionWindowTracker otherTracker =
                new TtcSessionWindowTracker(() -> otherEndSessionCount[0]++, () -> {});
        addStoppedHostWindow(mWindowA);
        otherTracker.addVisibleWindow(mWindowB);
        Activity starting = createActivity(HostActivity.class, ActivityState.RESUMED);

        mTracker.removeVisibleWindow(mWindowA);
        otherTracker.removeVisibleWindow(mWindowB);
        assertEquals(0, mEndSessionCount);
        assertEquals(0, otherEndSessionCount[0]);

        // The starting window turns out to host the other profile's session.
        otherTracker.addVisibleWindow(new Object());
        TtcSessionWindowTracker.onWindowReady(starting);
        assertEquals(1, mEndSessionCount);
        assertEquals(0, otherEndSessionCount[0]);
    }

    // Recreation creates the replacement in the same message, before the posted check runs.

    @Test
    public void testRecreatingWindowEndsSessionWithoutReplacement() {
        addStoppedHostWindow(mWindowA);

        mTracker.removeVisibleWindow(mWindowA, /* recreating= */ true);
        assertEquals(0, mEndSessionCount);

        ShadowLooper.idleMainLooper();
        assertEquals(1, mEndSessionCount);
    }

    @Test
    public void testRecreatedWindowKeepsSessionAlive() {
        addStoppedHostWindow(mWindowA);

        mTracker.removeVisibleWindow(mWindowA, /* recreating= */ true);
        mTracker.addVisibleWindow(mWindowB);
        ShadowLooper.idleMainLooper();
        assertEquals(0, mEndSessionCount);

        mTracker.removeVisibleWindow(mWindowB);
        assertEquals(1, mEndSessionCount);
    }

    @Test
    public void testRecreatingWindowEndsSessionWhenReplacementStopsBeforeReady() {
        addStoppedHostWindow(mWindowA);

        mTracker.removeVisibleWindow(mWindowA, /* recreating= */ true);
        Activity replacement = createActivity(HostActivity.class, ActivityState.RESUMED);
        ShadowLooper.idleMainLooper();
        assertEquals(0, mEndSessionCount);

        ApplicationStatus.onStateChangeForTesting(replacement, ActivityState.STOPPED);
        assertEquals(1, mEndSessionCount);
    }

    // The replacement comes up without hosting the session, e.g. because it is incognito.
    @Test
    public void testRecreatingWindowEndsSessionWhenReplacementIsReadyWithoutHosting() {
        addStoppedHostWindow(mWindowA);

        mTracker.removeVisibleWindow(mWindowA, /* recreating= */ true);
        Activity replacement = createActivity(HostActivity.class, ActivityState.RESUMED);
        ShadowLooper.idleMainLooper();
        assertEquals(0, mEndSessionCount);

        TtcSessionWindowTracker.onWindowReady(replacement);
        assertEquals(1, mEndSessionCount);
    }

    // E.g. connecting a monitor can change the configuration twice in a row.
    @Test
    public void testReplacementRecreatedAgainKeepsSessionAlive() {
        addStoppedHostWindow(mWindowA);

        mTracker.removeVisibleWindow(mWindowA, /* recreating= */ true);
        HostActivity replacement =
                (HostActivity) createActivity(HostActivity.class, ActivityState.RESUMED);
        ShadowLooper.idleMainLooper();

        replacement.mChangingConfigurations = true;
        ApplicationStatus.onStateChangeForTesting(replacement, ActivityState.STOPPED);
        Activity secondReplacement = createActivity(HostActivity.class, ActivityState.RESUMED);
        ShadowLooper.idleMainLooper();
        assertEquals(0, mEndSessionCount);

        mTracker.addVisibleWindow(mWindowB);
        TtcSessionWindowTracker.onWindowReady(secondReplacement);
        assertEquals(0, mEndSessionCount);
    }

    @Test
    public void testDestroyCancelsCheckAfterRecreate() {
        addStoppedHostWindow(mWindowA);

        mTracker.removeVisibleWindow(mWindowA, /* recreating= */ true);
        mTracker.destroy();
        ShadowLooper.idleMainLooper();
        assertEquals(0, mEndSessionCount);
    }

    // The reset that tests run between test cases.

    // It stops a tracker from waiting. It doesn't just forget the tracker while the tracker still
    // listens for activity changes.
    @Test
    public void testResetStopsWaitingTrackers() {
        addStoppedHostWindow(mWindowA);
        Activity starting = createActivity(HostActivity.class, ActivityState.RESUMED);
        mTracker.removeVisibleWindow(mWindowA);
        assertEquals(0, mEndSessionCount);

        TtcSessionWindowTracker.resetForTesting();

        ApplicationStatus.onStateChangeForTesting(starting, ActivityState.STOPPED);
        assertEquals(0, mEndSessionCount);
    }

    // It forgets which activity classes host the session UI, so an activity type that reported in
    // one test case isn't waited for in the next.
    @Test
    public void testResetForgetsReadyWindows() {
        addStoppedHostWindow(mWindowA);
        TtcSessionWindowTracker.resetForTesting();
        createActivity(HostActivity.class, ActivityState.RESUMED);

        mTracker.removeVisibleWindow(mWindowA);
        assertEquals(1, mEndSessionCount);
    }
}
