// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.test.util;

import android.app.Activity;
import android.content.Intent;

import androidx.annotation.IntDef;
import androidx.test.runner.lifecycle.Stage;

import org.junit.runner.Description;
import org.junit.runners.model.Statement;

import org.chromium.base.Log;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.ActivityFinisher;
import org.chromium.base.test.BaseActivityTestRule;
import org.chromium.base.test.BaseJUnit4ClassRunner.ClassCleanupHook;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.build.annotations.ServiceImpl;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.lang.ref.WeakReference;
import java.util.ArrayList;
import java.util.List;
import java.util.Objects;

/**
 * Rule for @Batch tests that reuse a BlankUiTestActivity across test methods, resetting it between
 * tests instead of relaunching.
 *
 * <p>Use as a @Rule in place of BaseActivityTestRule<BlankUiTestActivity>. After each test, it
 * dismisses popups/dialogs/keyboard, removes Fragments (including detached ones) and content Views,
 * and clears touch/key callbacks so the next test's launchActivity() can reuse the Activity. It
 * launches a fresh Activity instead if an Intent is passed, or the previous test
 * finished/recreated/rotated the Activity or changed the theme or night mode.
 *
 * <p>Call setNightModeEnabled() before launchActivity() (e.g. with NightModeParams) to pin the
 * Activity's local night mode so global night-mode changes do not affect it.
 */
@NullMarked
public class AutoResetBlankUiTestActivityRule extends BaseActivityTestRule<BlankUiTestActivity> {
    private static final String TAG = "AutoResetBlankUi";

    /** The Activity (and launch-time metadata) available to reuse in the next test, if any. */
    private static @Nullable ReusableActivity sReusableActivity;

    /** Whether night mode is requested by the test, or null to follow the default. */
    private @Nullable Boolean mNightMode;

    /** The Activity this test launched or reused (with launch-time metadata), if reusable. */
    private @Nullable ReusableActivity mLaunchedActivity;

    /** The Activity's orientation at launch, to restore it in after() if rotated. */
    private @Nullable Orientation mLaunchOrientation;

    public AutoResetBlankUiTestActivityRule() {
        super(BlankUiTestActivity.class);
        setFinishActivity(false);
    }

    @Override
    public Statement apply(Statement base, Description description) {
        if (description.getMethodName() == null) {
            throw new IllegalStateException(
                    "AutoResetBlankUiTestActivityRule must be a @Rule, not a @ClassRule");
        }
        return super.apply(base, description);
    }

    /**
     * Sets whether night mode is enabled in the Activity launched by launchActivity(). Must be
     * called before launchActivity().
     */
    public void setNightModeEnabled(boolean nightModeEnabled) {
        if (getActivity() != null) {
            throw new IllegalStateException("Set the night mode before launching the Activity");
        }
        mNightMode = nightModeEnabled;
    }

    /**
     * Returns the previous test's reset Activity if it can be reused. Otherwise, launches a new
     * Activity.
     *
     * @param startIntent If not null, a new Activity is launched with it (and not reused after the
     *     test).
     */
    @Override
    public BlankUiTestActivity launchActivity(@Nullable Intent startIntent) {
        ReusableActivity reusable = takeReusableActivity(startIntent);
        if (reusable != null) {
            BlankUiTestActivity activity = reusable.getActivity();
            if (activity != null) {
                Log.i(TAG, "Reusing %s", activity);
                int testLayout = BlankUiTestActivity.getTestLayout();
                if (testLayout != 0) {
                    // A new Activity would have inflated it in onCreate().
                    ThreadUtils.runOnUiThreadBlocking(() -> activity.setContentView(testLayout));
                }
                setActivity(activity);
                mLaunchedActivity = reusable;
                mLaunchOrientation = reusable.mOrientation;
                return activity;
            }
        }

        finishStaleBlankUiTestActivities();
        BlankUiTestActivity.setTestNightMode(mNightMode);
        BlankUiTestActivity newActivity = super.launchActivity(startIntent);
        if (startIntent == null) {
            mLaunchedActivity = ReusableActivity.create(newActivity, mNightMode);
            mLaunchOrientation = mLaunchedActivity.mOrientation;
        } else {
            mLaunchedActivity = null;
            mLaunchOrientation = Orientation.of(newActivity);
        }
        return newActivity;
    }

    @Override
    protected void after() {
        try {
            BlankUiStateResetter.dismissPopups();
            // Restore orientation while the Activity is still alive (before super.after() may
            // finish it if setFinishActivity(true) was called), so WindowManager finishes
            // un-rotating the display before the Activity is finished and the next test launches.
            restoreOrientationIfNeeded();
            // Finishes the Activity if the test called setFinishActivity(true).
            super.after();
        } finally {
            resetAndStashReusableActivity();
        }
    }

    @IntDef({
        OrientationAction.NONE,
        OrientationAction.INVALIDATE_REUSE,
        OrientationAction.RESTORE_AND_WAIT,
    })
    @Retention(RetentionPolicy.SOURCE)
    private @interface OrientationAction {
        int NONE = 0;
        int INVALIDATE_REUSE = 1;
        int RESTORE_AND_WAIT = 2;
    }

    /**
     * If the test changed the Activity's orientation, marks it non-reusable and (when requested
     * orientation changed during the test) restores the launch requested orientation if needed and
     * waits for WindowManager to deliver the restored configuration before the Activity is
     * finished.
     */
    private void restoreOrientationIfNeeded() {
        BlankUiTestActivity activity = getActivity();
        Orientation launchOrientation = mLaunchOrientation;
        if (activity == null || launchOrientation == null) return;

        boolean requestedChangedDuringTest = activity.wasRequestedOrientationChanged();
        @OrientationAction
        int action =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            if (activity.isFinishing() || activity.isDestroyed()) {
                                return OrientationAction.NONE;
                            }
                            boolean requestedMatches =
                                    activity.getRequestedOrientation()
                                            == launchOrientation.mRequested;
                            boolean actualMatches =
                                    activity.getResources().getConfiguration().orientation
                                            == launchOrientation.mActual;
                            if (requestedMatches && actualMatches) {
                                return requestedChangedDuringTest
                                        ? OrientationAction.INVALIDATE_REUSE
                                        : OrientationAction.NONE;
                            }
                            return !requestedMatches || requestedChangedDuringTest
                                    ? OrientationAction.RESTORE_AND_WAIT
                                    : OrientationAction.INVALIDATE_REUSE;
                        });
        if (action == OrientationAction.NONE) return;

        // Never reuse an Activity whose orientation changed, even if restoration throws.
        mLaunchedActivity = null;
        if (action == OrientationAction.INVALIDATE_REUSE) {
            Log.i(TAG, "Not reusing %s: orientation changed", activity);
            return;
        }

        Log.i(TAG, "Restoring orientation of %s before finishing", activity);
        finishActivitiesExcept(activity);
        ApplicationTestUtils.waitForActivityState(activity, Stage.RESUMED);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    if (activity.getRequestedOrientation() != launchOrientation.mRequested) {
                        activity.setRequestedOrientation(launchOrientation.mRequested);
                    }
                });
        CriteriaHelper.pollUiThread(
                () ->
                        activity.isFinishing()
                                || activity.isDestroyed()
                                || activity.getResources().getConfiguration().orientation
                                        == launchOrientation.mActual,
                "Activity orientation did not return to " + launchOrientation.mActual,
                CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL_LONG,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
    }

    /** Resets and keeps the test's Activity for the next test; finishes any others left open. */
    private void resetAndStashReusableActivity() {
        // If the test called recreateActivity(), getActivity() returns the new, non-reusable one.
        BlankUiTestActivity activity = getActivity();
        if (activity == null) {
            // The test did not launch an Activity (e.g. skipped by an Assume), so the previous
            // test's already-reset Activity stays reusable.
            ReusableActivity reusable = sReusableActivity;
            finishActivitiesExcept(reusable == null ? null : reusable.getActivity());
            return;
        }

        ReusableActivity launched = mLaunchedActivity;
        if (launched == null
                || launched.getActivity() != activity
                || !BlankUiStateResetter.isAlive(activity)) {
            sReusableActivity = null;
            finishActivitiesExcept(null);
            return;
        }

        // Finish Activities the test opened on top of |activity| first so it can resume.
        finishActivitiesExcept(activity);
        boolean resetSucceeded = false;
        try {
            // Fragment transactions need the Activity to be resumed.
            ApplicationTestUtils.waitForActivityState(activity, Stage.RESUMED);
            resetSucceeded = BlankUiStateResetter.reset(activity, launched.mFragmentTracker);
        } finally {
            if (resetSucceeded) {
                sReusableActivity = launched;
            } else {
                sReusableActivity = null;
                ApplicationTestUtils.finishActivity(activity);
            }
        }
    }

    /**
     * Returns the previous test's Activity metadata, if the Activity can be reused, and clears it.
     */
    private @Nullable ReusableActivity takeReusableActivity(@Nullable Intent startIntent) {
        ReusableActivity reusable = sReusableActivity;
        sReusableActivity = null;
        if (reusable == null) return null;

        BlankUiTestActivity activity = reusable.getActivity();
        if (activity == null || !BlankUiStateResetter.isAlive(activity)) return null;

        String reason =
                startIntent != null
                        ? "Intent passed"
                        : ThreadUtils.runOnUiThreadBlocking(
                                () -> reusable.getMismatchOnUiThread(activity, mNightMode));
        if (reason != null) {
            Log.i(TAG, "Not reusing %s: %s", activity, reason);
            ApplicationTestUtils.finishActivity(activity);
            return null;
        }
        return reusable;
    }

    /**
     * Finishes BlankUiTestActivities that would be confused with the one about to be launched, e.g.
     * a reused Activity that a test recreated directly via Activity#recreate().
     */
    private static void finishStaleBlankUiTestActivities() {
        List<Activity> stale = new ArrayList<>();
        for (Activity activity : ActivityFinisher.snapshotActivities()) {
            if (activity instanceof BlankUiTestActivity) stale.add(activity);
        }
        finishActivities(stale);
    }

    /** Finishes the Activities other than |activity|, e.g. Activities the test left open. */
    private static void finishActivitiesExcept(@Nullable Activity activity) {
        List<Activity> ignore = new ArrayList<>();
        if (activity != null) ignore.add(activity);
        finishActivities(ActivityFinisher.snapshotActivities(ignore));
    }

    private static void finishActivities(List<Activity> activities) {
        if (activities.isEmpty()) return;
        Log.i(TAG, "Finishing leftover Activities: %s", activities);
        for (Activity activity : activities) {
            ApplicationTestUtils.finishActivity(activity);
        }
    }

    /** Launch-time orientation of an Activity. */
    private static final class Orientation {
        final int mRequested;
        final int mActual;

        Orientation(int requested, int actual) {
            mRequested = requested;
            mActual = actual;
        }

        static Orientation of(Activity activity) {
            return ThreadUtils.runOnUiThreadBlocking(() -> ofOnUiThread(activity));
        }

        static Orientation ofOnUiThread(Activity activity) {
            ThreadUtils.assertOnUiThread();
            return new Orientation(
                    activity.getRequestedOrientation(),
                    activity.getResources().getConfiguration().orientation);
        }

        boolean matchesOnUiThread(Activity activity) {
            ThreadUtils.assertOnUiThread();
            return activity.getRequestedOrientation() == mRequested
                    && activity.getResources().getConfiguration().orientation == mActual;
        }
    }

    /** Bundles a reusable BlankUiTestActivity with its launch-time metadata. */
    private static final class ReusableActivity {
        final WeakReference<BlankUiTestActivity> mActivityRef;
        final int mTheme;
        final @Nullable Boolean mNightMode;
        final Orientation mOrientation;
        final BlankUiStateResetter.FragmentTracker mFragmentTracker;

        private ReusableActivity(BlankUiTestActivity activity, @Nullable Boolean nightMode) {
            ThreadUtils.assertOnUiThread();
            mActivityRef = new WeakReference<>(activity);
            mTheme = BlankUiTestActivity.getTestTheme();
            mNightMode = nightMode;
            mOrientation = Orientation.ofOnUiThread(activity);
            mFragmentTracker = BlankUiStateResetter.attachFragmentTrackerOnUiThread(activity);
        }

        static ReusableActivity create(BlankUiTestActivity activity, @Nullable Boolean nightMode) {
            return ThreadUtils.runOnUiThreadBlocking(
                    () -> new ReusableActivity(activity, nightMode));
        }

        @Nullable BlankUiTestActivity getActivity() {
            return mActivityRef.get();
        }

        /** Returns why the Activity no longer matches a fresh launch, or null if it does. */
        @Nullable String getMismatchOnUiThread(
                BlankUiTestActivity activity, @Nullable Boolean nightMode) {
            ThreadUtils.assertOnUiThread();
            if (mTheme != BlankUiTestActivity.getTestTheme()) return "test theme changed";
            if (!Objects.equals(mNightMode, nightMode)) return "night mode changed";
            if (mNightMode != null && NightModeTestUtils.isInNightMode(activity) != mNightMode) {
                // E.g. lost when the Activity was behind an Activity in another task.
                return "night mode lost";
            }
            if (!mOrientation.matchesOnUiThread(activity)) {
                return "orientation changed";
            }
            return null;
        }
    }

    /** Clears the reused Activity and the night mode of new BlankUiTestActivities after a class. */
    @ServiceImpl(ClassCleanupHook.class)
    public static class CleanupHook implements ClassCleanupHook {
        @Override
        public void onAfterTestClass(Class<?> clazz) {
            sReusableActivity = null;
            BlankUiTestActivity.setTestNightMode(null);
        }
    }
}
