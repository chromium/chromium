// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.multidisplay;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

import static org.chromium.chrome.browser.multidisplay.SimulatedDisplayRuleTestUtils.MIRROR_SETTING;
import static org.chromium.chrome.browser.multidisplay.SimulatedDisplayRuleTestUtils.OVERLAY_SETTING;
import static org.chromium.chrome.browser.multidisplay.SimulatedDisplayRuleTestUtils.TOPOLOGY_SETTING;
import static org.chromium.chrome.browser.multidisplay.SimulatedDisplayRuleTestUtils.addRoleHolder;
import static org.chromium.chrome.browser.multidisplay.SimulatedDisplayRuleTestUtils.getAppPackage;
import static org.chromium.chrome.browser.multidisplay.SimulatedDisplayRuleTestUtils.getGlobalSetting;
import static org.chromium.chrome.browser.multidisplay.SimulatedDisplayRuleTestUtils.getOverlayDisplays;
import static org.chromium.chrome.browser.multidisplay.SimulatedDisplayRuleTestUtils.getRoleHolder;
import static org.chromium.chrome.browser.multidisplay.SimulatedDisplayRuleTestUtils.getSecureSetting;
import static org.chromium.chrome.browser.multidisplay.SimulatedDisplayRuleTestUtils.removeRoleHolder;
import static org.chromium.chrome.browser.multidisplay.SimulatedDisplayRuleTestUtils.shell;
import static org.chromium.chrome.browser.multidisplay.SimulatedDisplayRuleTestUtils.waitForOverlayDisplayCount;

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
import org.chromium.chrome.browser.multidisplay.SimulatedDisplayRuleTestUtils.Snapshot;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.test.util.multidisplay.DisplaySpec;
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
        shell("settings put global " + OVERLAY_SETTING + " " + LEFTOVER_OVERLAY);
        waitForOverlayDisplayCount(1);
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
