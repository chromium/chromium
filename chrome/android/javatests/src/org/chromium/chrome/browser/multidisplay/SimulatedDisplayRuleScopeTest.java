// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.multidisplay;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

import android.os.Build;

import androidx.test.filters.MediumTest;

import org.junit.Test;
import org.junit.function.ThrowingRunnable;
import org.junit.runner.Description;
import org.junit.runner.RunWith;
import org.junit.runners.model.Statement;

import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.CriteriaNotSatisfiedException;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.test.util.multidisplay.SimulatedDisplayRule;

import java.util.List;
import java.util.concurrent.atomic.AtomicBoolean;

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

    private static final String LEFTOVER_OVERLAY =
            "1280x720/213,external,unique_id=mdtest_leftover";

    @Test
    @MediumTest
    public void testLeftoverOverlayIsCleanedUp() throws Throwable {
        createLeftoverOverlay();
        AtomicBoolean bodyRan = new AtomicBoolean();

        apply(
                new SimulatedDisplayRule(),
                METHOD_SCOPE,
                () -> {
                    bodyRan.set(true);
                    assertEquals(
                            "The leftover overlay should be gone",
                            List.of(),
                            SimulatedDisplayRuleTestUtils.overlayDisplays());
                });

        assertTrue(bodyRan.get());
    }

    @Test
    @MediumTest
    public void testRoleIsGrantedAndRestored() throws Throwable {
        String appPackage = SimulatedDisplayRuleTestUtils.appPackage();
        String original = SimulatedDisplayRuleTestUtils.roleHolder();
        try {
            SimulatedDisplayRuleTestUtils.removeRoleHolder(appPackage);
            waitForRoleHolder(appPackage, false);
            String readBack = SimulatedDisplayRuleTestUtils.roleHolder();
            assertFalse(
                    "The app should not hold the role before the rule starts",
                    readBack.equals(appPackage));
            AtomicBoolean bodyRan = new AtomicBoolean();

            apply(
                    new SimulatedDisplayRule(),
                    METHOD_SCOPE,
                    () -> {
                        bodyRan.set(true);
                        assertEquals(
                                "The app should hold the role",
                                appPackage,
                                SimulatedDisplayRuleTestUtils.roleHolder());
                    });

            assertTrue(bodyRan.get());
            assertEquals(
                    "The role holder should be restored",
                    readBack,
                    SimulatedDisplayRuleTestUtils.roleHolder());
        } finally {
            if (original.equals(appPackage)) {
                SimulatedDisplayRuleTestUtils.addRoleHolder(appPackage);
                waitForRoleHolder(appPackage, true);
            }
        }
        assertEquals(original, SimulatedDisplayRuleTestUtils.roleHolder());
    }

    @Test
    @MediumTest
    public void testApplyingInBothScopesAtOnceThrows() {
        SimulatedDisplayRule rule = new SimulatedDisplayRule();
        AtomicBoolean innerBodyRan = new AtomicBoolean();

        IllegalStateException error =
                assertThrows(
                        IllegalStateException.class,
                        () ->
                                apply(
                                        rule,
                                        CLASS_SCOPE,
                                        () ->
                                                apply(
                                                        rule,
                                                        METHOD_SCOPE,
                                                        () -> innerBodyRan.set(true))));

        assertTrue(error.getMessage(), error.getMessage().contains("already active"));
        assertFalse("The inner body should not run", innerBodyRan.get());
        assertEquals(List.of(), SimulatedDisplayRuleTestUtils.overlayDisplays());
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

    /** Writes the overlay setting directly and waits until that display exists. */
    private static void createLeftoverOverlay() {
        SimulatedDisplayRuleTestUtils.shell(
                "settings put global "
                        + SimulatedDisplayRuleTestUtils.OVERLAY_SETTING
                        + " "
                        + LEFTOVER_OVERLAY);
        SimulatedDisplayRuleTestUtils.waitForOverlayDisplayCount(1);
    }

    private static void waitForRoleHolder(String packageName, boolean isHolder) {
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    String holder = SimulatedDisplayRuleTestUtils.roleHolder();
                    if (holder.equals(packageName) != isHolder) {
                        throw new CriteriaNotSatisfiedException(
                                "Role holder: \"" + holder + "\", expected holder=" + isHolder);
                    }
                });
    }
}
