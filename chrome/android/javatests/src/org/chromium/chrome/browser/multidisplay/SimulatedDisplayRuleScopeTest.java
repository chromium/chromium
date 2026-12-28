// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.multidisplay;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

import static org.chromium.chrome.browser.multidisplay.SimulatedDisplayRuleTestUtils.MIRROR_SETTING;
import static org.chromium.chrome.browser.multidisplay.SimulatedDisplayRuleTestUtils.OVERLAY_SETTING;
import static org.chromium.chrome.browser.multidisplay.SimulatedDisplayRuleTestUtils.TOPOLOGY_SETTING;
import static org.chromium.chrome.browser.multidisplay.SimulatedDisplayRuleTestUtils.addRoleHolder;
import static org.chromium.chrome.browser.multidisplay.SimulatedDisplayRuleTestUtils.getAppPackage;
import static org.chromium.chrome.browser.multidisplay.SimulatedDisplayRuleTestUtils.getDeskIds;
import static org.chromium.chrome.browser.multidisplay.SimulatedDisplayRuleTestUtils.getGlobalSetting;
import static org.chromium.chrome.browser.multidisplay.SimulatedDisplayRuleTestUtils.getOverlayDisplays;
import static org.chromium.chrome.browser.multidisplay.SimulatedDisplayRuleTestUtils.getRoleHolder;
import static org.chromium.chrome.browser.multidisplay.SimulatedDisplayRuleTestUtils.getSecureSetting;
import static org.chromium.chrome.browser.multidisplay.SimulatedDisplayRuleTestUtils.removeRoleHolder;
import static org.chromium.chrome.browser.multidisplay.SimulatedDisplayRuleTestUtils.shell;
import static org.chromium.chrome.browser.multidisplay.SimulatedDisplayRuleTestUtils.waitForOverlayDisplayCount;

import android.app.Activity;
import android.app.ActivityOptions;
import android.content.Context;
import android.content.Intent;
import android.graphics.Rect;
import android.os.Build;
import android.view.Display;

import androidx.test.filters.MediumTest;

import org.junit.Test;
import org.junit.function.ThrowingRunnable;
import org.junit.runner.Description;
import org.junit.runner.RunWith;
import org.junit.runners.model.Statement;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.ContextUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.CriteriaNotSatisfiedException;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.Restriction;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.multidisplay.SimulatedDisplayRuleTestUtils.Snapshot;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.test.util.BlankUiTestActivity;
import org.chromium.ui.test.util.multidisplay.DisplaySpec;
import org.chromium.ui.test.util.multidisplay.SimulatedDisplay;
import org.chromium.ui.test.util.multidisplay.SimulatedDisplayRule;

import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;

/**
 * Tests {@link SimulatedDisplayRule} setup and teardown by applying it by hand, with a method
 * {@link Description}.
 */
@RunWith(ChromeJUnit4ClassRunner.class)
@DoNotBatch(reason = "Adds and removes displays and changes the browser role")
@Restriction(DeviceFormFactor.DESKTOP_FREEFORM)
@MinAndroidSdkLevel(Build.VERSION_CODES.CINNAMON_BUN)
public class SimulatedDisplayRuleScopeTest {
    private static final Description METHOD_SCOPE =
            Description.createTestDescription(SimulatedDisplayRuleScopeTest.class, "method");
    private static final Description CLASS_SCOPE =
            Description.createSuiteDescription(SimulatedDisplayRuleScopeTest.class);

    /**
     * The overlay setting of a leftover display, without its unique id. The resolution and density
     * are arbitrary valid values (large enough to contain {@link #WINDOW_BOUNDS}), not specifically
     * meaningful.
     */
    private static final String LEFTOVER_OVERLAY_PREFIX = "1280x720/213,external,unique_id=";

    /** Unique id of a leftover display that never hosts a window. */
    private static final String LEFTOVER_UNIQUE_ID = "mdtest_leftover";

    /** Bounds of a test window, inside every display these tests create. */
    private static final Rect WINDOW_BOUNDS = new Rect(100, 100, 700, 500);

    /** Unscaled time to wait for a window to start or close. */
    private static final long WINDOW_TIMEOUT_MS = 15000;

    private static final long CHECK_INTERVAL_MS = 50;

    private static final String GET_ACTIVE_DESK_COMMAND = "wm shell desktopmode getActiveDeskId 0";
    private static final String GET_DESKS_COMMAND = "wm shell desktopmode getDeskIds 0";
    private static final String GET_DESKS_COMMAND_PREFIX = "wm shell desktopmode getDeskIds ";
    private static final String ACTIVATE_DESK_COMMAND_PREFIX = "wm shell desktopmode activateDesk ";
    private static final String DUMP_COMMAND = "dumpsys activity service SystemUIService WMShell";

    /** Output of WM Shell on an image without the desk commands. */
    private static final String INVALID_DESK_COMMAND_OUTPUT = "Invalid command: getDeskIds";

    @Test
    @MediumTest
    public void testLeftoverOverlayIsCleanedUp() throws Throwable {
        createLeftoverOverlay(LEFTOVER_UNIQUE_ID);
        AtomicBoolean bodyRan = new AtomicBoolean();

        apply(
                new SimulatedDisplayRule(),
                METHOD_SCOPE,
                () -> {
                    bodyRan.set(true);
                    assertEquals(
                            "The leftover overlay should be gone", List.of(), getOverlayDisplays());
                });

        assertTrue(bodyRan.get());
    }

    @Test
    @MediumTest
    public void testRoleIsGrantedAndRestored() throws Throwable {
        String appPackage = getAppPackage();
        String original = getRoleHolder();
        try {
            removeRoleHolder(appPackage);
            waitForRoleHolder(appPackage, false);
            String readBack = getRoleHolder();
            assertNotEquals(
                    "The app should not hold the role before the rule starts",
                    appPackage,
                    readBack);
            AtomicBoolean bodyRan = new AtomicBoolean();

            apply(
                    new SimulatedDisplayRule(),
                    METHOD_SCOPE,
                    () -> {
                        bodyRan.set(true);
                        assertEquals("The app should hold the role", appPackage, getRoleHolder());
                    });

            assertTrue(bodyRan.get());
            assertEquals("The role holder should be restored", readBack, getRoleHolder());
        } finally {
            if (original.equals(appPackage)) {
                addRoleHolder(appPackage);
                waitForRoleHolder(appPackage, true);
            }
        }
        assertEquals(original, getRoleHolder());
    }

    @Test
    @MediumTest
    public void testFailingBodyIsCleanedUp() throws Throwable {
        Snapshot before = new Snapshot();
        SimulatedDisplayRule rule = new SimulatedDisplayRule();
        RuntimeException bodyFailure = new RuntimeException("Failure from the test body");
        ThrowingRunnable body =
                () -> {
                    rule.addDisplay(DisplaySpec.FHD_LANDSCAPE_160);
                    assertEquals(1, getOverlayDisplays().size());
                    assertEquals("0", getSecureSetting(MIRROR_SETTING));
                    assertEquals("1", getSecureSetting(TOPOLOGY_SETTING));
                    throw bodyFailure;
                };

        Throwable thrown = assertThrows(Throwable.class, () -> apply(rule, METHOD_SCOPE, body));

        assertSame(bodyFailure, thrown);
        assertEquals(0, thrown.getSuppressed().length);
        assertEquals(List.of(), getOverlayDisplays());
        assertNull(getGlobalSetting(OVERLAY_SETTING));
        assertEquals(before.mMirrorSetting, getSecureSetting(MIRROR_SETTING));
        assertEquals(before.mTopologySetting, getSecureSetting(TOPOLOGY_SETTING));
    }

    @Test
    @MediumTest
    public void testApplyingInBothScopesAtOnceThrows() {
        SimulatedDisplayRule rule = new SimulatedDisplayRule();
        AtomicBoolean innerBodyRan = new AtomicBoolean();
        ThrowingRunnable innerApply = () -> apply(rule, METHOD_SCOPE, () -> innerBodyRan.set(true));

        IllegalStateException error =
                assertThrows(
                        IllegalStateException.class, () -> apply(rule, CLASS_SCOPE, innerApply));

        assertTrue(error.getMessage(), error.getMessage().contains("already active"));
        assertFalse("The inner body should not run", innerBodyRan.get());
        assertEquals(List.of(), getOverlayDisplays());
    }

    // The three tests below remove a display that has a window, which is when the OS may leave the
    // display's desk on the default display (b/591866546). Whether it does depends on the OS build
    // and on timing, and so does what happens to the window, so they assert neither. They assert
    // what the rule promises either way: the default display has the desks it had before.

    @Test
    @MediumTest
    public void testWindowOnRemovedDisplayLeavesNoDesk() throws Throwable {
        List<Integer> baselineDesks = getDeskIds(Display.DEFAULT_DISPLAY);
        SimulatedDisplayRule rule = new SimulatedDisplayRule();
        try {
            apply(
                    rule,
                    METHOD_SCOPE,
                    () -> {
                        SimulatedDisplay display = rule.addDisplay(DisplaySpec.FHD_LANDSCAPE_160);
                        startWindowOn(display.getDisplayId());
                        rule.remove(display);
                    });

            assertEquals(
                    "The desks on the default display should be restored",
                    baselineDesks,
                    getDeskIds(Display.DEFAULT_DISPLAY));
        } finally {
            closeWindows();
        }
    }

    @Test
    @MediumTest
    public void testWindowLeftAtScopeEndLeavesNoDesk() throws Throwable {
        List<Integer> baselineDesks = getDeskIds(Display.DEFAULT_DISPLAY);
        SimulatedDisplayRule rule = new SimulatedDisplayRule();
        try {
            apply(
                    rule,
                    METHOD_SCOPE,
                    () -> {
                        SimulatedDisplay display = rule.addDisplay(DisplaySpec.FHD_LANDSCAPE_160);
                        startWindowOn(display.getDisplayId());
                    });

            assertEquals(
                    "The desks on the default display should be restored",
                    baselineDesks,
                    getDeskIds(Display.DEFAULT_DISPLAY));
        } finally {
            closeWindows();
        }
    }

    @Test
    @MediumTest
    public void testLeftoverOverlayWithWindowLeavesNoDesk() throws Throwable {
        // WM Shell keeps a record of a display that hosted a window under its unique id, and would
        // treat a reused id as a reconnect, so the leftover display gets a new one on every run.
        String uniqueId = LEFTOVER_UNIQUE_ID + "_" + Long.toString(System.currentTimeMillis(), 36);
        List<Integer> baselineDesks = getDeskIds(Display.DEFAULT_DISPLAY);
        SimulatedDisplayRule rule = new SimulatedDisplayRule();
        try {
            createLeftoverOverlay(uniqueId);
            startWindowOn(getOverlayDisplays().get(0).getDisplayId());

            // A body that only checks the leftover is gone, so that teardown follows setup at
            // once.
            apply(
                    rule,
                    METHOD_SCOPE,
                    () ->
                            assertEquals(
                                    "The leftover overlay should be gone",
                                    List.of(),
                                    getOverlayDisplays()));

            assertEquals(
                    "The desks on the default display should be restored",
                    baselineDesks,
                    getDeskIds(Display.DEFAULT_DISPLAY));
        } finally {
            closeWindows();
        }
    }

    @Test
    @MediumTest
    public void testMissingDeskCommandFailsSetup() throws Throwable {
        try {
            // A leftover overlay that a working rule would remove, so that the unchanged
            // overlay setting below means something.
            createLeftoverOverlay(LEFTOVER_UNIQUE_ID);
            Snapshot before = new Snapshot();
            SimulatedDisplayRule rule =
                    SimulatedDisplayRule.createForTesting(
                            command ->
                                    command.contains("getDeskIds")
                                            ? INVALID_DESK_COMMAND_OUTPUT
                                            : shell(command));
            AtomicBoolean bodyRan = new AtomicBoolean();

            AssertionError error =
                    assertThrows(
                            AssertionError.class,
                            () -> apply(rule, METHOD_SCOPE, () -> bodyRan.set(true)));

            assertTrue(
                    error.getMessage(),
                    error.getMessage().contains("wm shell desktopmode getDeskIds 0"));
            assertFalse("The body should not run", bodyRan.get());
            assertEquals(before, new Snapshot());
            assertEquals(1, getOverlayDisplays().size());
        } finally {
            // A working rule removes the leftover display. Deleting the setting here without
            // waiting for its home screen could crash the launcher.
            apply(new SimulatedDisplayRule(), METHOD_SCOPE, () -> {});
            waitForOverlayDisplayCount(0);
        }
    }

    @Test
    @MediumTest
    public void testTransientEmptyActiveDeskIdRetriesAndSucceeds() throws Throwable {
        AtomicInteger reads = new AtomicInteger();
        SimulatedDisplayRule rule =
                SimulatedDisplayRule.createForTesting(
                        command -> {
                            // WM Shell prints nothing while SystemUI restarts.
                            if (command.equals(GET_ACTIVE_DESK_COMMAND)
                                    && reads.getAndIncrement() < 2) {
                                return "";
                            }
                            return shell(command);
                        });
        AtomicBoolean bodyRan = new AtomicBoolean();

        apply(rule, METHOD_SCOPE, () -> bodyRan.set(true));

        assertTrue("The body should run", bodyRan.get());
        assertTrue("The rule should have retried", reads.get() > 2);
    }

    @Test
    @MediumTest
    public void testDesksRestoredLateAreNotRemoved() throws Throwable {
        List<Integer> baselineDesks = getDeskIds(Display.DEFAULT_DISPLAY);
        AtomicInteger listReads = new AtomicInteger();
        SimulatedDisplayRule rule =
                SimulatedDisplayRule.createForTesting(
                        command -> {
                            // After a restart, WM Shell answers before it has restored the desks.
                            if (command.equals(GET_DESKS_COMMAND)
                                    && listReads.getAndIncrement() < 3) {
                                return "";
                            }
                            if (command.equals(GET_ACTIVE_DESK_COMMAND) && listReads.get() < 3) {
                                return "-1";
                            }
                            return shell(command);
                        });
        AtomicBoolean bodyRan = new AtomicBoolean();

        apply(rule, METHOD_SCOPE, () -> bodyRan.set(true));

        assertTrue("The body should run", bodyRan.get());
        assertEquals(
                "The default display's own desks should not be removed",
                baselineDesks,
                getDeskIds(Display.DEFAULT_DISPLAY));
    }

    @Test
    @MediumTest
    public void testInactiveDefaultDeskIsActivatedOnSetup() throws Throwable {
        List<Integer> baselineDesks = getDeskIds(Display.DEFAULT_DISPLAY);
        List<String> activated = new ArrayList<>();
        AtomicReference<String> activeDesk = new AtomicReference<>("-1");
        // Reports that no desk is active until the rule activates one. The command is not run, so
        // the device keeps its active desk.
        SimulatedDisplayRule rule =
                SimulatedDisplayRule.createForTesting(
                        command -> {
                            if (command.equals(GET_ACTIVE_DESK_COMMAND)) return activeDesk.get();
                            if (command.startsWith(ACTIVATE_DESK_COMMAND_PREFIX)) {
                                String id =
                                        command.substring(ACTIVATE_DESK_COMMAND_PREFIX.length());
                                activated.add(id);
                                activeDesk.set(id);
                                return "";
                            }
                            return shell(command);
                        });

        apply(
                rule,
                METHOD_SCOPE,
                () -> assertEquals("One desk should be activated", 1, activated.size()));

        assertEquals("Teardown should not activate a desk", 1, activated.size());
        assertTrue(
                "Activated desk " + activated + ", but the desks were " + baselineDesks,
                baselineDesks.contains(Integer.parseInt(activated.get(0))));
    }

    @Test
    @MediumTest
    public void testGhostDeskDuringAddDisplayRecoversByRecreatingDisplay() throws Throwable {
        AtomicReference<String> firstDisplayId = new AtomicReference<>();
        List<String> ghostDesks = new ArrayList<>();
        // Hides the root tasks of the first new display's desks from the dump.
        SimulatedDisplayRule rule =
                SimulatedDisplayRule.createForTesting(
                        command -> {
                            String output = shell(command);
                            if (command.startsWith(GET_DESKS_COMMAND_PREFIX)
                                    && !command.equals(GET_DESKS_COMMAND)
                                    && !output.isEmpty()
                                    && firstDisplayId.get() == null) {
                                firstDisplayId.set(
                                        command.substring(GET_DESKS_COMMAND_PREFIX.length()));
                                ghostDesks.addAll(List.of(output.split("[,\\s]+")));
                            }
                            if (command.equals(DUMP_COMMAND)) {
                                for (String id : ghostDesks) {
                                    output = output.replace("#" + id + " visible=", "#0 visible=");
                                }
                            }
                            return output;
                        });
        AtomicBoolean bodyRan = new AtomicBoolean();

        apply(
                rule,
                METHOD_SCOPE,
                () -> {
                    SimulatedDisplay display = rule.addDisplay(DisplaySpec.FHD_LANDSCAPE_160);

                    assertNotNull("A new display should list a desk", firstDisplayId.get());
                    assertNotEquals(
                            "The display with the ghost desk should be replaced",
                            Integer.parseInt(firstDisplayId.get()),
                            display.getDisplayId());
                    assertEquals(List.of(display), rule.getDisplays());
                    assertEquals(1, getOverlayDisplays().size());
                    assertEquals(
                            display.getDisplayId(), getOverlayDisplays().get(0).getDisplayId());
                    bodyRan.set(true);
                });

        assertTrue("The body should run", bodyRan.get());
    }

    private static void apply(SimulatedDisplayRule rule, Description scope, ThrowingRunnable body)
            throws Throwable {
        rule.apply(
                        new Statement() {
                            @Override
                            public void evaluate() throws Throwable {
                                body.run();
                            }
                        },
                        scope)
                .evaluate();
    }

    /**
     * Writes the overlay setting directly, with one display that has {@code uniqueId}, and waits
     * until that display exists.
     */
    private static void createLeftoverOverlay(String uniqueId) {
        shell("settings put global " + OVERLAY_SETTING + " " + LEFTOVER_OVERLAY_PREFIX + uniqueId);
        waitForOverlayDisplayCount(1);
    }

    /**
     * Starts a {@link BlankUiTestActivity} in a new task on the display, and waits until it is
     * resumed there.
     */
    private static void startWindowOn(int displayId) {
        Context context = ContextUtils.getApplicationContext();
        Intent intent = new Intent(context, BlankUiTestActivity.class);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_MULTIPLE_TASK);
        ActivityOptions options =
                ActivityOptions.makeBasic()
                        .setLaunchDisplayId(displayId)
                        .setLaunchBounds(new Rect(WINDOW_BOUNDS));
        context.startActivity(intent, options.toBundle());
        CriteriaHelper.pollUiThread(
                () -> {
                    if (!hasResumedWindowOn(displayId)) {
                        throw new CriteriaNotSatisfiedException(
                                "No BlankUiTestActivity is resumed on display "
                                        + displayId
                                        + ". Windows: "
                                        + describeWindows());
                    }
                },
                WINDOW_TIMEOUT_MS,
                CHECK_INTERVAL_MS);
    }

    /** Finishes every {@link BlankUiTestActivity} and waits until none is left. */
    private static void closeWindows() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    for (Activity activity : getWindows()) {
                        if (!activity.isFinishing()) activity.finish();
                    }
                });
        waitForNoWindows("after finishing them");
    }

    /** Waits until no {@link BlankUiTestActivity} is left. */
    private static void waitForNoWindows(String when) {
        CriteriaHelper.pollUiThread(
                () -> {
                    if (!getWindows().isEmpty()) {
                        throw new CriteriaNotSatisfiedException(
                                "BlankUiTestActivity windows are left "
                                        + when
                                        + ": "
                                        + describeWindows());
                    }
                },
                WINDOW_TIMEOUT_MS,
                CHECK_INTERVAL_MS);
    }

    /** Returns the {@link BlankUiTestActivity} instances that are not destroyed. UI thread only. */
    private static List<Activity> getWindows() {
        List<Activity> windows = new ArrayList<>();
        for (Activity activity : ApplicationStatus.getRunningActivities()) {
            if (activity instanceof BlankUiTestActivity) windows.add(activity);
        }
        return windows;
    }

    private static boolean hasResumedWindowOn(int displayId) {
        for (Activity activity : getWindows()) {
            Integer activityDisplayId = getDisplayId(activity);
            if (ApplicationStatus.getStateForActivity(activity) == ActivityState.RESUMED
                    && activityDisplayId != null
                    && activityDisplayId == displayId) {
                return true;
            }
        }
        return false;
    }

    /** Returns the id of the display the activity is on, or null if none. */
    private static @Nullable Integer getDisplayId(Activity activity) {
        Display display = activity.getDisplay();
        return display == null ? null : display.getDisplayId();
    }

    private static String describeWindows() {
        List<String> descriptions = new ArrayList<>();
        for (Activity activity : getWindows()) {
            descriptions.add(
                    activity
                            + "{state="
                            + ApplicationStatus.getStateForActivity(activity)
                            + ", display="
                            + getDisplayId(activity)
                            + "}");
        }
        return descriptions.toString();
    }

    private static void waitForRoleHolder(String packageName, boolean isHolder) {
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    String holder = getRoleHolder();
                    if (holder.equals(packageName) != isHolder) {
                        throw new CriteriaNotSatisfiedException(
                                "Role holder: \"" + holder + "\", expected holder=" + isHolder);
                    }
                });
    }
}
