// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertSame;

import androidx.test.filters.MediumTest;

import org.junit.AfterClass;
import org.junit.BeforeClass;
import org.junit.FixMethodOrder;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TestWatcher;
import org.junit.runner.Description;
import org.junit.runner.RunWith;
import org.junit.runners.MethodSorters;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.params.ParameterAnnotations.UseMethodParameter;
import org.chromium.base.test.params.ParameterAnnotations.UseMethodParameterBefore;
import org.chromium.base.test.params.ParameterAnnotations.UseRunnerDelegate;
import org.chromium.base.test.params.ParameterizedRunner;
import org.chromium.base.test.util.Batch;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.test.ChromeJUnit4RunnerDelegate;
import org.chromium.ui.base.LocalizationUtils;

import java.lang.ref.WeakReference;

/** RTL layout direction reuse/relaunch tests for {@link AutoResetCtaTransitTestRule}. */
@RunWith(ParameterizedRunner.class)
@UseRunnerDelegate(ChromeJUnit4RunnerDelegate.class)
@Batch(Batch.PER_CLASS)
@FixMethodOrder(MethodSorters.NAME_ASCENDING)
@NullMarked
public class AutoResetCtaTransitTestRuleRtlTest {
    private static @Nullable WeakReference<ChromeTabbedActivity> sPreviousActivity;
    private static @Nullable Boolean sPreviousRtl;

    @Rule(order = 0)
    public TestWatcher mResetPreviousOnFailure =
            new TestWatcher() {
                @Override
                protected void failed(Throwable e, Description description) {
                    sPreviousActivity = null;
                    sPreviousRtl = null;
                }
            };

    @Rule(order = 1)
    public AutoResetCtaTransitTestRule mCtaTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    @BeforeClass
    public static void setUpClass() {
        sPreviousActivity = null;
        sPreviousRtl = null;
    }

    @AfterClass
    public static void tearDownClass() {
        sPreviousActivity = null;
        sPreviousRtl = null;
    }

    @UseMethodParameterBefore(LayoutDirectionParams.class)
    public void setUpLayoutDirection(boolean rtlEnabled) {
        mCtaTestRule.setRtlEnabled(rtlEnabled);
    }

    @Test
    @MediumTest
    public void testA_defaultLayoutDirection() {
        verifyRtl(ChromeRtlState.isSystemLayoutRtl());
    }

    @Test
    @MediumTest
    public void testB_explicitRtl() {
        mCtaTestRule.setRtlEnabled(true);
        verifyRtl(/* expectedRtl= */ true);
    }

    @Test
    @MediumTest
    public void testC_returnsToDefaultAfterRtl() {
        verifyRtl(ChromeRtlState.isSystemLayoutRtl());
    }

    @Test
    @MediumTest
    public void testD_ensureActivityInInitialStateAppliesRtl() {
        ChromeTabbedActivity previousActivity = mCtaTestRule.getActivity();
        boolean targetRtl = !ThreadUtils.runOnUiThreadBlocking(LocalizationUtils::isLayoutRtl);
        mCtaTestRule.setRtlEnabled(targetRtl);
        mCtaTestRule.ensureActivityInInitialState();

        ChromeTabbedActivity relaunchedActivity = mCtaTestRule.getActivity();
        assertNotSame(previousActivity, relaunchedActivity);
        assertEquals(targetRtl, ThreadUtils.runOnUiThreadBlocking(LocalizationUtils::isLayoutRtl));

        // startOnBlankPage() should reuse the Activity already launched in the target direction.
        mCtaTestRule.startOnBlankPage();
        assertSame(relaunchedActivity, mCtaTestRule.getActivity());
        sPreviousActivity = new WeakReference<>(relaunchedActivity);
        sPreviousRtl = targetRtl;
    }

    @Test
    @MediumTest
    @UseMethodParameter(LayoutDirectionParams.class)
    public void testE_firstInLayoutDirectionGroup(boolean rtlEnabled) {
        verifyRtl(rtlEnabled);
    }

    @Test
    @MediumTest
    @UseMethodParameter(LayoutDirectionParams.class)
    public void testF_reusesActivityInSameLayoutDirection(boolean rtlEnabled) {
        verifyRtl(rtlEnabled);
    }

    private void verifyRtl(boolean expectedRtl) {
        mCtaTestRule.startOnBlankPage();
        ChromeTabbedActivity activity = mCtaTestRule.getActivity();
        assertEquals(
                expectedRtl, ThreadUtils.runOnUiThreadBlocking(LocalizationUtils::isLayoutRtl));
        if (sPreviousActivity != null && sPreviousRtl != null) {
            if (sPreviousRtl == expectedRtl) {
                assertSame(sPreviousActivity.get(), activity);
            } else {
                assertNotSame(sPreviousActivity.get(), activity);
            }
        }
        sPreviousActivity = new WeakReference<>(activity);
        sPreviousRtl = expectedRtl;
    }
}
