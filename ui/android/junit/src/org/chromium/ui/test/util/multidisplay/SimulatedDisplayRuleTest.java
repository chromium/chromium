// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.test.util.multidisplay;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

import android.os.Build;

import org.junit.Test;
import org.junit.runner.Description;
import org.junit.runner.RunWith;
import org.junit.runners.model.Statement;
import org.robolectric.annotation.Config;

import org.chromium.base.test.BaseRobolectricTestRunner;

import java.util.concurrent.atomic.AtomicBoolean;

/** Unit tests for {@link SimulatedDisplayRule}. */
@RunWith(BaseRobolectricTestRunner.class)
public class SimulatedDisplayRuleTest {
    @Test
    @Config(sdk = Build.VERSION_CODES.BAKLAVA)
    public void unsupportedSdk_throwsWithoutRunningBody() {
        SimulatedDisplayRule rule = new SimulatedDisplayRule();
        AtomicBoolean bodyRan = new AtomicBoolean();
        Statement statement =
                rule.apply(
                        new Statement() {
                            @Override
                            public void evaluate() {
                                bodyRan.set(true);
                            }
                        },
                        Description.createTestDescription(
                                SimulatedDisplayRuleTest.class, "method"));

        AssertionError error = assertThrows(AssertionError.class, statement::evaluate);

        assertTrue(
                error.getMessage(),
                error.getMessage().contains("@Restriction(DeviceFormFactor.DESKTOP_FREEFORM)"));
        assertTrue(
                error.getMessage(),
                error.getMessage()
                        .contains("@MinAndroidSdkLevel(Build.VERSION_CODES.CINNAMON_BUN)"));
        assertFalse("The body should not run", bodyRan.get());
    }
}
