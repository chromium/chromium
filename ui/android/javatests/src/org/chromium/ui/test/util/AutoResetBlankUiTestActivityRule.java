// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.test.util;

import android.app.Activity;
import android.content.Intent;

import androidx.test.runner.lifecycle.Stage;

import org.junit.runner.Description;
import org.junit.runners.model.Statement;

import org.chromium.base.Log;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.ActivityFinisher;
import org.chromium.base.test.BaseActivityTestRule;
import org.chromium.base.test.BaseJUnit4ClassRunner.ClassCleanupHook;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.build.annotations.ServiceImpl;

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
                return activity;
            }
        }

        finishStaleBlankUiTestActivities();
        BlankUiTestActivity.setTestNightMode(mNightMode);
        BlankUiTestActivity newActivity = super.launchActivity(startIntent);
        mLaunchedActivity =
                startIntent == null ? ReusableActivity.create(newActivity, mNightMode) : null;
        return newActivity;
    }

    @Override
    protected void after() {
        try {
            BlankUiStateResetter.dismissPopups();
            // Finishes the Activity if the test called setFinishActivity(true).
            super.after();
        } finally {
            resetAndStashReusableActivity();
        }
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

    /** Bundles a reusable BlankUiTestActivity with its launch-time metadata. */
    private static final class ReusableActivity {
        final WeakReference<BlankUiTestActivity> mActivityRef;
        final int mTheme;
        final @Nullable Boolean mNightMode;
        final int mRequestedOrientation;
        final int mOrientation;
        final BlankUiStateResetter.FragmentTracker mFragmentTracker;

        private ReusableActivity(BlankUiTestActivity activity, @Nullable Boolean nightMode) {
            ThreadUtils.assertOnUiThread();
            mActivityRef = new WeakReference<>(activity);
            mTheme = BlankUiTestActivity.getTestTheme();
            mNightMode = nightMode;
            mRequestedOrientation = activity.getRequestedOrientation();
            mOrientation = activity.getResources().getConfiguration().orientation;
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
            if (activity.getRequestedOrientation() != mRequestedOrientation
                    || activity.getResources().getConfiguration().orientation != mOrientation) {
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
