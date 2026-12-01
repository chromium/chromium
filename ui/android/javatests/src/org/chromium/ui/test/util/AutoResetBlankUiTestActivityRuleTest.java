// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.test.util;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.res.Configuration;
import android.os.Build;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.TextView;

import androidx.appcompat.app.AppCompatDelegate;
import androidx.fragment.app.Fragment;
import androidx.test.filters.SmallTest;
import androidx.test.runner.lifecycle.Stage;

import org.junit.Assume;
import org.junit.BeforeClass;
import org.junit.FixMethodOrder;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TestWatcher;
import org.junit.runner.Description;
import org.junit.runner.RunWith;
import org.junit.runners.MethodSorters;

import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.ThreadUtils;
import org.chromium.base.lifetime.LifetimeAssert;
import org.chromium.base.test.ActivityFinisher;
import org.chromium.base.test.params.BaseJUnit4RunnerDelegate;
import org.chromium.base.test.params.ParameterAnnotations.UseMethodParameter;
import org.chromium.base.test.params.ParameterAnnotations.UseRunnerDelegate;
import org.chromium.base.test.params.ParameterizedRunner;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.R;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.test.util.NightModeTestUtils.NightModeParams;
import org.chromium.ui.widget.ChromePopupWindow;

import java.lang.ref.WeakReference;
import java.util.Collections;
import java.util.List;
import java.util.Objects;
import java.util.concurrent.atomic.AtomicInteger;

/**
 * Tests for {@link AutoResetBlankUiTestActivityRule}.
 *
 * <p>Tests run in alphabetical order within each group and verify Activity reuse, state reset, and
 * relaunch on rotate/finish/recreate/night-mode changes.
 */
@RunWith(ParameterizedRunner.class)
@UseRunnerDelegate(BaseJUnit4RunnerDelegate.class)
@Batch(Batch.UNIT_TESTS)
@FixMethodOrder(MethodSorters.NAME_ASCENDING)
public class AutoResetBlankUiTestActivityRuleTest {
    @Rule(order = 0)
    public final TestWatcher mResetPreviousOnFailure =
            new TestWatcher() {
                @Override
                protected void failed(Throwable e, Description description) {
                    sPreviousActivity = null;
                    sRotatedPreviousActivity = false;
                    sLastRotatedActivityOrientation = Configuration.ORIENTATION_UNDEFINED;
                }
            };

    @Rule(order = 1)
    public final AutoResetBlankUiTestActivityRule mActivityTestRule =
            new AutoResetBlankUiTestActivityRule();

    private static @Nullable WeakReference<BlankUiTestActivity> sPreviousActivity;
    private static @Nullable Boolean sPreviousNightMode;
    private static boolean sPreviousInvalidatedActivity;
    private static boolean sRotatedPreviousActivity;
    private static volatile int sLastRotatedActivityOrientation;
    private static int sNightModeChanges;
    private static final AtomicInteger sEventCallbackCalls = new AtomicInteger();
    private static int sInitialNightMode;
    private static @Nullable Integer sInitialRequestedOrientation;
    private static int sInitialOrientation;

    @BeforeClass
    public static void setUpClass() {
        sInitialNightMode = AppCompatDelegate.getDefaultNightMode();
        sPreviousActivity = null;
        sPreviousNightMode = null;
        sPreviousInvalidatedActivity = false;
        sRotatedPreviousActivity = false;
        sLastRotatedActivityOrientation = Configuration.ORIENTATION_UNDEFINED;
        sNightModeChanges = 0;
        sEventCallbackCalls.set(0);
        sInitialRequestedOrientation = null;
    }

    @Test
    @SmallTest
    public void testA_defaultNightModeAndDirtyActivity() {
        BlankUiTestActivity activity = launchActivity(/* nightMode= */ null);
        // A no-op setRequestedOrientation (e.g. clearActivityOrientation() in @After) should still
        // allow the next test to reuse the Activity.
        ThreadUtils.runOnUiThreadBlocking(
                () -> activity.setRequestedOrientation(activity.getRequestedOrientation()));
        dirtyActivity(activity);
    }

    @Test
    @SmallTest
    public void testB_leaveSecondActivityOpen() {
        launchActivity(/* nightMode= */ null);
        Intent intent = new Intent(ContextUtils.getApplicationContext(), BlankUiTestActivity.class);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_MULTIPLE_TASK);
        ApplicationTestUtils.waitForActivityWithClass(
                BlankUiTestActivity.class,
                Stage.RESUMED,
                () -> ContextUtils.getApplicationContext().startActivity(intent));
    }

    @Test
    @SmallTest
    public void testC_noLaunchActivity() {
        // Does not launch an Activity (like a test skipped by an Assume before launchActivity()).
        // The next test should still reuse the previous test's Activity.
    }

    @Test
    @SmallTest
    public void testD_setTestLayoutReinflatesOnReuse() {
        BlankUiTestActivity previousActivity =
                sPreviousActivity == null ? null : sPreviousActivity.get();
        BlankUiTestActivity.setTestLayout(android.R.layout.simple_list_item_1);
        try {
            BlankUiTestActivity activity = mActivityTestRule.launchActivity(null);
            if (previousActivity != null) {
                assertSame("Expected the Activity to be reused", previousActivity, activity);
            }
            assertNotNull(
                    "Test layout should be re-inflated on reuse",
                    activity.findViewById(android.R.id.text1));
            sPreviousActivity = new WeakReference<>(activity);
        } finally {
            BlankUiTestActivity.setTestLayout(0);
        }
    }

    @Test
    @SmallTest
    public void testE_setTestThemeRelaunches() {
        BlankUiTestActivity previousActivity =
                sPreviousActivity == null ? null : sPreviousActivity.get();
        BlankUiTestActivity.setTestTheme(R.style.Theme_AppCompat_Light);
        try {
            BlankUiTestActivity activity = mActivityTestRule.launchActivity(null);
            if (previousActivity != null) {
                assertNotSame("Theme change should relaunch Activity", previousActivity, activity);
            }
            assertActivityIsClean(activity);
            sPreviousActivity = new WeakReference<>(activity);
            // Resetting setTestTheme(0) below should cause the next test to relaunch too.
            sPreviousInvalidatedActivity = true;
        } finally {
            BlankUiTestActivity.setTestTheme(0);
        }
    }

    @Test
    @SmallTest
    public void testF_launchAfterThemeReset() {
        launchActivity(/* nightMode= */ null);
    }

    @Test
    @SmallTest
    public void testG_launchWithIntent() {
        BlankUiTestActivity previousActivity =
                sPreviousActivity == null ? null : sPreviousActivity.get();
        Intent intent = new Intent(ContextUtils.getApplicationContext(), BlankUiTestActivity.class);
        BlankUiTestActivity activity = mActivityTestRule.launchActivity(intent);
        if (previousActivity != null) {
            assertNotSame("Non-null Intent should relaunch Activity", previousActivity, activity);
        }
        assertActivityIsClean(activity);
        sPreviousActivity = new WeakReference<>(activity);
        sPreviousInvalidatedActivity = true;
    }

    @Test
    @SmallTest
    public void testH1_rotateActivity() {
        BlankUiTestActivity activity = launchActivity(/* nightMode= */ null);
        rotateActivity(activity);
    }

    @Test
    @SmallTest
    public void testH2_rotateAndClearOrientation() {
        assertPreviousRotatedActivityFinished();
        BlankUiTestActivity activity = launchActivity(/* nightMode= */ null);
        rotateActivity(activity);
        // Mirrors ActivityTestUtils.clearActivityOrientation() in @After, which clears the
        // requested orientation without waiting for WindowManager to finish un-rotating.
        ThreadUtils.runOnUiThreadBlocking(
                () -> activity.setRequestedOrientation(sInitialRequestedOrientation));
    }

    @Test
    @SmallTest
    public void testI_recreateActivity() {
        assertPreviousRotatedActivityFinished();
        // Followed by an unparameterized test, so reuse is not also invalidated by night mode.
        launchActivity(/* nightMode= */ null);
        mActivityTestRule.recreateActivity();
        sPreviousActivity = new WeakReference<>(mActivityTestRule.getActivity());
        sPreviousInvalidatedActivity = true;
    }

    @Test
    @SmallTest
    public void testJ_finishActivity() {
        launchActivity(/* nightMode= */ null);
        mActivityTestRule.finishActivity();
        sPreviousInvalidatedActivity = true;
    }

    @Test
    @SmallTest
    @UseMethodParameter(NightModeParams.class)
    public void testK_defaultNightModeChangedByTest(boolean nightMode) {
        BlankUiTestActivity activity = launchActivity(nightMode);
        // E.g. Chrome's GlobalNightModeStateController when the browser process starts.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        AppCompatDelegate.setDefaultNightMode(
                                nightMode
                                        ? AppCompatDelegate.MODE_NIGHT_NO
                                        : AppCompatDelegate.MODE_NIGHT_YES));
        try {
            assertEquals(nightMode, NightModeTestUtils.isInNightMode(activity));
        } finally {
            int initialNightMode =
                    sInitialNightMode == AppCompatDelegate.MODE_NIGHT_UNSPECIFIED
                            ? AppCompatDelegate.MODE_NIGHT_FOLLOW_SYSTEM
                            : sInitialNightMode;
            ThreadUtils.runOnUiThreadBlocking(
                    () -> AppCompatDelegate.setDefaultNightMode(initialNightMode));
        }
    }

    @Test
    @SmallTest
    @UseMethodParameter(NightModeParams.class)
    public void testL_reusesActivityInSameNightMode(boolean nightMode) {
        launchActivity(nightMode);
    }

    private BlankUiTestActivity launchActivity(@Nullable Boolean nightMode) {
        if (nightMode != null) mActivityTestRule.setNightModeEnabled(nightMode);
        BlankUiTestActivity activity = mActivityTestRule.launchActivity(null);

        BlankUiTestActivity previousActivity =
                sPreviousActivity == null ? null : sPreviousActivity.get();
        boolean nightModeChanged =
                sPreviousActivity != null && !Objects.equals(nightMode, sPreviousNightMode);
        if (nightModeChanged) sNightModeChanges++;
        if (previousActivity != null) {
            if (nightModeChanged || sPreviousInvalidatedActivity) {
                assertNotSame("Expected a new Activity", previousActivity, activity);
            } else {
                assertSame("Expected the Activity to be reused", previousActivity, activity);
            }
        }
        assertTrue(
                "Tests should be grouped by night mode, but it changed "
                        + sNightModeChanges
                        + " times",
                sNightModeChanges <= 2);
        sPreviousActivity = new WeakReference<>(activity);
        sPreviousNightMode = nightMode;
        sPreviousInvalidatedActivity = false;

        assertNightMode(activity, nightMode);
        assertActivityIsClean(activity);
        return activity;
    }

    private static void assertNightMode(BlankUiTestActivity activity, @Nullable Boolean nightMode) {
        if (nightMode == null) {
            assertEquals(
                    AppCompatDelegate.MODE_NIGHT_UNSPECIFIED,
                    activity.getDelegate().getLocalNightMode());
            return;
        }
        assertEquals(nightMode, NightModeTestUtils.isInNightMode(activity));
    }

    private static void assertActivityIsClean(BlankUiTestActivity activity) {
        List<Activity> activities = ActivityFinisher.snapshotActivities();
        assertEquals(Collections.singletonList(activity), activities);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    int requestedOrientation = activity.getRequestedOrientation();
                    int orientation = activity.getResources().getConfiguration().orientation;
                    if (sInitialRequestedOrientation == null) {
                        sInitialRequestedOrientation = requestedOrientation;
                        sInitialOrientation = orientation;
                    }
                    assertEquals((int) sInitialRequestedOrientation, requestedOrientation);
                    assertEquals(sInitialOrientation, orientation);
                    ViewGroup content = activity.findViewById(android.R.id.content);
                    assertEquals(0, content.getChildCount());
                    assertTrue(activity.getSupportFragmentManager().getFragments().isEmpty());
                    assertNull(activity.getSupportFragmentManager().findFragmentByTag("detached"));
                    assertFalse(activity.getModalDialogManager().isShowing());
                    assertEquals(0, ChromePopupWindow.dismissAllPopupsForTesting());

                    sEventCallbackCalls.set(0);
                    MotionEvent motionEvent =
                            MotionEvent.obtain(0, 0, MotionEvent.ACTION_CANCEL, 0, 0, 0);
                    try {
                        activity.dispatchTouchEvent(motionEvent);
                    } finally {
                        motionEvent.recycle();
                    }
                    activity.dispatchKeyEvent(
                            new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_UNKNOWN));
                    assertEquals(0, sEventCallbackCalls.get());
                });
    }

    private static void dirtyActivity(BlankUiTestActivity activity) {
        ApplicationTestUtils.waitForActivityState(activity, Stage.RESUMED);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    activity.setContentView(new TextView(activity));
                    activity.getSupportFragmentManager()
                            .beginTransaction()
                            .add(new LifetimeTrackedFragment(), "tag")
                            .commitNow();
                    Fragment detachedFragment = new Fragment();
                    activity.getSupportFragmentManager()
                            .beginTransaction()
                            .add(detachedFragment, "detached")
                            .commitNow();
                    activity.getSupportFragmentManager()
                            .beginTransaction()
                            .detach(detachedFragment)
                            .commitNow();
                    PropertyModel dialog =
                            new PropertyModel.Builder(ModalDialogProperties.ALL_KEYS)
                                    .with(
                                            ModalDialogProperties.CONTROLLER,
                                            new ModalDialogProperties.Controller() {
                                                @Override
                                                public void onClick(
                                                        PropertyModel model, int buttonType) {}

                                                @Override
                                                public void onDismiss(
                                                        PropertyModel model, int dismissalCause) {}
                                            })
                                    .with(ModalDialogProperties.TITLE, "Title")
                                    .build();
                    activity.getModalDialogManager().showDialog(dialog, ModalDialogType.APP);
                    ChromePopupWindow popup = new ChromePopupWindow(activity);
                    popup.setContentView(new TextView(activity));
                    popup.showAtLocation(activity.getWindow().getDecorView(), Gravity.CENTER, 0, 0);
                    activity.setTouchEventCallback(event -> sEventCallbackCalls.incrementAndGet());
                    activity.setKeyEventCallback(event -> sEventCallbackCalls.incrementAndGet());
                });
    }

    private static void rotateActivity(BlankUiTestActivity activity) {
        Assume.assumeFalse("Automotive devices do not rotate", DeviceInfo.isAutomotive());
        Assume.assumeFalse(
                "Multi-window activities do not rotate",
                ThreadUtils.runOnUiThreadBlocking(activity::isInMultiWindowMode));
        Assume.assumeFalse(
                "Android 16+ ignores orientation requests on large screens",
                Build.VERSION.SDK_INT >= Build.VERSION_CODES.BAKLAVA
                        && activity.getResources().getConfiguration().smallestScreenWidthDp >= 600);
        // The rotated Activity is un-rotated and finished in after(), not reused.
        sPreviousInvalidatedActivity = true;
        int rotatedOrientation =
                sInitialOrientation == Configuration.ORIENTATION_LANDSCAPE
                        ? Configuration.ORIENTATION_PORTRAIT
                        : Configuration.ORIENTATION_LANDSCAPE;
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        activity.setRequestedOrientation(
                                rotatedOrientation == Configuration.ORIENTATION_LANDSCAPE
                                        ? ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE
                                        : ActivityInfo.SCREEN_ORIENTATION_PORTRAIT));
        sRotatedPreviousActivity = true;
        CriteriaHelper.pollUiThread(
                () -> activity.getResources().getConfiguration().orientation == rotatedOrientation);
        sLastRotatedActivityOrientation = rotatedOrientation;
        // Track configuration updates delivered to the rotated Activity before after() finishes it.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        activity.setContentView(
                                new View(activity) {
                                    @Override
                                    protected void onConfigurationChanged(Configuration newConfig) {
                                        sLastRotatedActivityOrientation = newConfig.orientation;
                                    }
                                }));
    }

    private static void assertPreviousRotatedActivityFinished() {
        if (sRotatedPreviousActivity) {
            sRotatedPreviousActivity = false;
            assertEquals(
                    "Rotated Activity should receive the initial orientation before finishing",
                    sInitialOrientation,
                    sLastRotatedActivityOrientation);
            assertTrue(
                    "Rotated Activity should be un-rotated and finished in after()",
                    ActivityFinisher.snapshotActivities().isEmpty());
        }
    }

    /** Verifies Fragments are destroyed in after(), before Batch.UNIT_TESTS LifetimeAssert runs. */
    public static class LifetimeTrackedFragment extends Fragment {
        private final @Nullable LifetimeAssert mLifetimeAssert = LifetimeAssert.create(this);

        @Override
        public void onDestroy() {
            super.onDestroy();
            LifetimeAssert.destroy(mLifetimeAssert);
        }
    }
}
