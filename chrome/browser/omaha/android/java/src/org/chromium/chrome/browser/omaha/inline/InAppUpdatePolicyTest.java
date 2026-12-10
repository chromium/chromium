// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omaha.inline;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import android.app.ActivityManager;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.DeviceInfo;
import org.chromium.base.FakeTimeTestRule;
import org.chromium.base.FeatureOverrides;
import org.chromium.base.TimeUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;

import java.util.concurrent.TimeUnit;

/** Unit tests for {@link InAppUpdatePolicy}. */
@RunWith(BaseRobolectricTestRunner.class)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
@EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
public class InAppUpdatePolicyTest {
    @Rule public FakeTimeTestRule mFakeTimeRule = new FakeTimeTestRule();

    @Before
    public void setUp() {
        InAppUpdatePolicy.setIsOfficialBuildForTesting(true);
        InAppUpdatePolicy.resetForTesting();
    }

    @After
    public void tearDown() {
        InAppUpdatePolicy.resetForTesting();
        DeviceInfo.setIsAutomotiveForTesting(false);
    }

    // Eligibility guards and short-circuiting.

    @Test
    public void testIsEligible_guardsAndPromptBlocking() {
        // Base case: all guards pass.
        assertTrue(InAppUpdatePolicy.isEligible());
        assertTrue(InAppUpdatePolicy.isDiscoveryPromptAllowed());
        assertTrue(InAppUpdatePolicy.isRestartPromptAllowed());

        // Unofficial build blocks eligibility and prompts.
        InAppUpdatePolicy.setIsOfficialBuildForTesting(false);
        assertFalse(InAppUpdatePolicy.isEligible());
        assertFalse(InAppUpdatePolicy.isDiscoveryPromptAllowed());
        assertFalse(InAppUpdatePolicy.isRestartPromptAllowed());
        InAppUpdatePolicy.setIsOfficialBuildForTesting(true);

        // Automotive blocks eligibility and prompts.
        DeviceInfo.setIsAutomotiveForTesting(true);
        assertFalse(InAppUpdatePolicy.isEligible());
        assertFalse(InAppUpdatePolicy.isDiscoveryPromptAllowed());
        assertFalse(InAppUpdatePolicy.isRestartPromptAllowed());
        DeviceInfo.setIsAutomotiveForTesting(false);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testIsEligible_featureDisabled_blocksPrompts() {
        assertFalse(InAppUpdatePolicy.isEligible());
        assertFalse(InAppUpdatePolicy.isDiscoveryPromptAllowed());
        assertFalse(InAppUpdatePolicy.isRestartPromptAllowed());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    @CommandLineFlags.Add({InAppUpdatePolicy.FORCE_IN_APP_UPDATE})
    public void testIsEligible_forceUpdateOverridesEveryGuard() {
        DeviceInfo.setIsAutomotiveForTesting(true);
        InAppUpdatePolicy.setIsOfficialBuildForTesting(false);

        assertTrue(InAppUpdatePolicy.isForceUpdate());
        assertTrue(InAppUpdatePolicy.isEligible());
    }

    // Exact millisecond boundary tests.

    @Test
    public void testDiscoveryPrompt_exactBoundary() {
        assertTrue(InAppUpdatePolicy.isDiscoveryPromptAllowed());

        InAppUpdatePolicy.recordUpdateDeclined();

        // 1 ms before the window expires: prompt must remain blocked.
        mFakeTimeRule.advanceMillis(
                TimeUnit.HOURS.toMillis(InAppUpdatePolicy.DEFAULT_DISCOVERY_BACKOFF_HOURS) - 1);
        assertFalse(InAppUpdatePolicy.isDiscoveryPromptAllowed());

        // Advancing 1 ms reaches exactly 24 hours: prompt is allowed (< vs <= boundary).
        mFakeTimeRule.advanceMillis(1);
        assertTrue(InAppUpdatePolicy.isDiscoveryPromptAllowed());
    }

    @Test
    public void testDiscoveryPrompt_failureExactBoundary() {
        InAppUpdatePolicy.recordDownloadFailed();

        // 1 ms before the failure window expires: prompt must remain blocked.
        mFakeTimeRule.advanceMillis(
                TimeUnit.HOURS.toMillis(InAppUpdatePolicy.DEFAULT_FAILURE_BACKOFF_HOURS) - 1);
        assertFalse(InAppUpdatePolicy.isDiscoveryPromptAllowed());

        // Advancing 1 ms reaches exactly 6 hours: prompt is allowed (< vs <= boundary).
        mFakeTimeRule.advanceMillis(1);
        assertTrue(InAppUpdatePolicy.isDiscoveryPromptAllowed());
    }

    @Test
    public void testRestartPrompt_exactBoundary() {
        assertTrue(InAppUpdatePolicy.isRestartPromptAllowed());

        InAppUpdatePolicy.recordRestartDeclined();

        // 1 ms before the restart window expires: prompt must remain blocked.
        mFakeTimeRule.advanceMillis(
                TimeUnit.HOURS.toMillis(InAppUpdatePolicy.DEFAULT_RESTART_BACKOFF_HOURS) - 1);
        assertFalse(InAppUpdatePolicy.isRestartPromptAllowed());

        // Advancing 1 ms reaches exactly 24 hours: prompt is allowed (< vs <= boundary).
        mFakeTimeRule.advanceMillis(1);
        assertTrue(InAppUpdatePolicy.isRestartPromptAllowed());
    }

    // Precedence and cross-throttle independence.

    @Test
    public void testFailureWindowIsShorterThanDeclineWindow() {
        long age = TimeUnit.HOURS.toMillis(InAppUpdatePolicy.DEFAULT_FAILURE_BACKOFF_HOURS) + 1;
        assertTrue(
                age < TimeUnit.HOURS.toMillis(InAppUpdatePolicy.DEFAULT_DISCOVERY_BACKOFF_HOURS));

        InAppUpdatePolicy.recordUpdateDeclined();
        mFakeTimeRule.advanceMillis(age);
        assertFalse(InAppUpdatePolicy.isDiscoveryPromptAllowed());

        InAppUpdatePolicy.resetForTesting();
        InAppUpdatePolicy.recordDownloadFailed();
        mFakeTimeRule.advanceMillis(age);
        assertTrue(InAppUpdatePolicy.isDiscoveryPromptAllowed());
    }

    @Test
    public void testThrottles_independenceAndClear() {
        // Declining download blocks discovery prompt, but not restart prompt.
        InAppUpdatePolicy.recordUpdateDeclined();
        assertFalse(InAppUpdatePolicy.isDiscoveryPromptAllowed());
        assertTrue(InAppUpdatePolicy.isRestartPromptAllowed());
        InAppUpdatePolicy.resetForTesting();

        // Failing download blocks discovery prompt, but not restart prompt.
        InAppUpdatePolicy.recordDownloadFailed();
        assertFalse(InAppUpdatePolicy.isDiscoveryPromptAllowed());
        assertTrue(InAppUpdatePolicy.isRestartPromptAllowed());
        InAppUpdatePolicy.resetForTesting();

        // Declining restart blocks restart prompt, but not discovery prompt.
        InAppUpdatePolicy.recordRestartDeclined();
        assertFalse(InAppUpdatePolicy.isRestartPromptAllowed());
        assertTrue(InAppUpdatePolicy.isDiscoveryPromptAllowed());

        // Clearing restart backoff re-enables restart prompt.
        InAppUpdatePolicy.clearRestartBackoff();
        assertTrue(InAppUpdatePolicy.isRestartPromptAllowed());
    }

    // Storage, overrides, and device edge cases.

    @Test
    @CommandLineFlags.Add({InAppUpdatePolicy.FORCE_IN_APP_UPDATE})
    public void testForceUpdate_bypassesEveryThrottle() {
        InAppUpdatePolicy.recordUpdateDeclined();
        InAppUpdatePolicy.recordDownloadFailed();
        InAppUpdatePolicy.recordRestartDeclined();

        assertTrue(InAppUpdatePolicy.isDiscoveryPromptAllowed());
        assertTrue(InAppUpdatePolicy.isRestartPromptAllowed());
    }

    @Test
    public void testFutureTimestamp_failsOpenWithoutClearingStorage() {
        long futureTime = TimeUtils.currentTimeMillis() + TimeUnit.HOURS.toMillis(1);
        ChromeSharedPreferences.getInstance()
                .writeLong(InAppUpdatePolicy.PREF_KEY_DISCOVERY_BACKOFF, futureTime);
        ChromeSharedPreferences.getInstance()
                .writeLong(InAppUpdatePolicy.PREF_KEY_RESTART_BACKOFF, futureTime);

        assertTrue(InAppUpdatePolicy.isDiscoveryPromptAllowed());
        assertTrue(InAppUpdatePolicy.isRestartPromptAllowed());

        var prefs = ChromeSharedPreferences.getInstance();
        assertTrue(prefs.contains(InAppUpdatePolicy.PREF_KEY_DISCOVERY_BACKOFF));
        assertTrue(prefs.contains(InAppUpdatePolicy.PREF_KEY_RESTART_BACKOFF));
    }

    @Test
    public void testThrottlesAreIndependentlyStored() {
        InAppUpdatePolicy.recordUpdateDeclined();
        InAppUpdatePolicy.recordDownloadFailed();
        InAppUpdatePolicy.recordRestartDeclined();

        var prefs = ChromeSharedPreferences.getInstance();
        assertTrue(prefs.contains(InAppUpdatePolicy.PREF_KEY_DISCOVERY_BACKOFF));
        assertTrue(prefs.contains(InAppUpdatePolicy.PREF_KEY_FAILURE_BACKOFF));
        assertTrue(prefs.contains(InAppUpdatePolicy.PREF_KEY_RESTART_BACKOFF));

        InAppUpdatePolicy.clearRestartBackoff();

        assertTrue(prefs.contains(InAppUpdatePolicy.PREF_KEY_DISCOVERY_BACKOFF));
        assertTrue(prefs.contains(InAppUpdatePolicy.PREF_KEY_FAILURE_BACKOFF));
        assertFalse(prefs.contains(InAppUpdatePolicy.PREF_KEY_RESTART_BACKOFF));
    }

    // Field trial parameter overrides.

    @Test
    @EnableFeatures(
            ChromeFeatureList.IN_APP_UPDATE_FLOW
                    + ":"
                    + InAppUpdatePolicy.PARAM_DISCOVERY_BACKOFF_HOURS
                    + "/12")
    public void testDiscoveryPrompt_customDiscoveryBackoffParamHonored() {
        InAppUpdatePolicy.recordUpdateDeclined();

        // 1 ms before 12 hours: still blocked.
        mFakeTimeRule.advanceMillis(TimeUnit.HOURS.toMillis(12) - 1);
        assertFalse(InAppUpdatePolicy.isDiscoveryPromptAllowed());

        // Exactly 12 hours: allowed (under default 24h it would still be blocked).
        mFakeTimeRule.advanceMillis(1);
        assertTrue(InAppUpdatePolicy.isDiscoveryPromptAllowed());
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.IN_APP_UPDATE_FLOW
                    + ":"
                    + InAppUpdatePolicy.PARAM_FAILURE_BACKOFF_HOURS
                    + "/2")
    public void testDiscoveryPrompt_customFailureBackoffParamHonored() {
        InAppUpdatePolicy.recordDownloadFailed();

        // 1 ms before 2 hours: still blocked.
        mFakeTimeRule.advanceMillis(TimeUnit.HOURS.toMillis(2) - 1);
        assertFalse(InAppUpdatePolicy.isDiscoveryPromptAllowed());

        // Exactly 2 hours: allowed (under default 6h it would still be blocked).
        mFakeTimeRule.advanceMillis(1);
        assertTrue(InAppUpdatePolicy.isDiscoveryPromptAllowed());
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.IN_APP_UPDATE_FLOW
                    + ":"
                    + InAppUpdatePolicy.PARAM_RESTART_BACKOFF_HOURS
                    + "/8")
    public void testRestartPrompt_customRestartBackoffParamHonored() {
        InAppUpdatePolicy.recordRestartDeclined();

        // 1 ms before 8 hours: still blocked.
        mFakeTimeRule.advanceMillis(TimeUnit.HOURS.toMillis(8) - 1);
        assertFalse(InAppUpdatePolicy.isRestartPromptAllowed());

        // Exactly 8 hours: allowed (under default 24h it would still be blocked).
        mFakeTimeRule.advanceMillis(1);
        assertTrue(InAppUpdatePolicy.isRestartPromptAllowed());
    }

    // Discovery staleness threshold.

    @Test
    public void testStalenessThreshold_defaultAllowsAnyStaleness() {
        // The default threshold of 0 keeps the prompt eligible as soon as Play reports an update,
        // including when Play does not report staleness at all.
        assertTrue(InAppUpdatePolicy.isStalenessThresholdMet(null));
        assertTrue(InAppUpdatePolicy.isStalenessThresholdMet(0));
        assertTrue(InAppUpdatePolicy.isStalenessThresholdMet(30));
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.IN_APP_UPDATE_FLOW
                    + ":"
                    + InAppUpdatePolicy.PARAM_DISCOVERY_MIN_STALENESS_DAYS
                    + "/3")
    public void testStalenessThreshold_customParam() {
        assertFalse(InAppUpdatePolicy.isStalenessThresholdMet(0));
        assertFalse(InAppUpdatePolicy.isStalenessThresholdMet(2));
        assertTrue(InAppUpdatePolicy.isStalenessThresholdMet(3));
        assertTrue(InAppUpdatePolicy.isStalenessThresholdMet(10));

        // Without a staleness value the update cannot be shown to meet the threshold.
        assertFalse(InAppUpdatePolicy.isStalenessThresholdMet(null));
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.IN_APP_UPDATE_FLOW
                    + ":"
                    + InAppUpdatePolicy.PARAM_DISCOVERY_MIN_STALENESS_DAYS
                    + "/-1")
    public void testStalenessThreshold_negativeParamTreatedAsDisabled() {
        assertTrue(InAppUpdatePolicy.isStalenessThresholdMet(null));
        assertTrue(InAppUpdatePolicy.isStalenessThresholdMet(0));
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.IN_APP_UPDATE_FLOW
                    + ":"
                    + InAppUpdatePolicy.PARAM_DISCOVERY_MIN_STALENESS_DAYS
                    + "/7")
    @CommandLineFlags.Add({InAppUpdatePolicy.FORCE_IN_APP_UPDATE})
    public void testStalenessThreshold_forceUpdateBypassesThreshold() {
        assertTrue(InAppUpdatePolicy.isStalenessThresholdMet(null));
        assertTrue(InAppUpdatePolicy.isStalenessThresholdMet(0));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testDiscoveryMode() {
        assertEquals(InAppUpdatePolicy.DiscoveryMode.MESSAGE, InAppUpdatePolicy.getDiscoveryMode());

        for (String param :
                new String[] {InAppUpdatePolicy.DISCOVERY_MODE_PLAY_DIALOG, "PLAY_DIALOG"}) {
            FeatureOverrides.overrideParam(
                    ChromeFeatureList.IN_APP_UPDATE_FLOW,
                    InAppUpdatePolicy.PARAM_DISCOVERY_MODE,
                    param);
            assertEquals(
                    InAppUpdatePolicy.DiscoveryMode.PLAY_DIALOG,
                    InAppUpdatePolicy.getDiscoveryMode());
        }
        for (String param :
                new String[] {InAppUpdatePolicy.DISCOVERY_MODE_MESSAGE, "MESSAGE", "none"}) {
            FeatureOverrides.overrideParam(
                    ChromeFeatureList.IN_APP_UPDATE_FLOW,
                    InAppUpdatePolicy.PARAM_DISCOVERY_MODE,
                    param);
            assertEquals(
                    InAppUpdatePolicy.DiscoveryMode.MESSAGE, InAppUpdatePolicy.getDiscoveryMode());
        }
    }

    @Test
    @DisableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testDiscoveryMode_featureDisabled_returnsMessageEvenWithParam() {
        FeatureOverrides.overrideParam(
                ChromeFeatureList.IN_APP_UPDATE_FLOW,
                InAppUpdatePolicy.PARAM_DISCOVERY_MODE,
                InAppUpdatePolicy.DISCOVERY_MODE_PLAY_DIALOG);
        assertEquals(InAppUpdatePolicy.DiscoveryMode.MESSAGE, InAppUpdatePolicy.getDiscoveryMode());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testRestartMode() {
        assertEquals(InAppUpdatePolicy.RestartMode.SNACKBAR, InAppUpdatePolicy.getRestartMode());

        ChromeFeatureList.sInAppUpdateRestartMode.setForTesting("background");
        assertEquals(InAppUpdatePolicy.RestartMode.BACKGROUND, InAppUpdatePolicy.getRestartMode());

        ChromeFeatureList.sInAppUpdateRestartMode.setForTesting("both");
        assertEquals(InAppUpdatePolicy.RestartMode.SNACKBAR, InAppUpdatePolicy.getRestartMode());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testRestartMode_featureDisabled_returnsSnackbarEvenWithParam() {
        ChromeFeatureList.sInAppUpdateRestartMode.setForTesting("background");
        assertEquals(InAppUpdatePolicy.RestartMode.SNACKBAR, InAppUpdatePolicy.getRestartMode());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testBackgroundRestartDelayMinutes() {
        assertEquals(3, InAppUpdatePolicy.getBackgroundRestartDelayMinutes());

        FeatureOverrides.overrideParam(
                ChromeFeatureList.IN_APP_UPDATE_FLOW,
                InAppUpdatePolicy.PARAM_BACKGROUND_RESTART_DELAY_MINUTES,
                "15");
        assertEquals(15, InAppUpdatePolicy.getBackgroundRestartDelayMinutes());

        FeatureOverrides.overrideParam(
                ChromeFeatureList.IN_APP_UPDATE_FLOW,
                InAppUpdatePolicy.PARAM_BACKGROUND_RESTART_DELAY_MINUTES,
                "-5");
        assertEquals(0, InAppUpdatePolicy.getBackgroundRestartDelayMinutes());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testBackgroundRestartWindowMinutes() {
        assertEquals(2, InAppUpdatePolicy.getBackgroundRestartWindowMinutes());

        FeatureOverrides.overrideParam(
                ChromeFeatureList.IN_APP_UPDATE_FLOW,
                InAppUpdatePolicy.PARAM_BACKGROUND_RESTART_WINDOW_MINUTES,
                "4");
        assertEquals(4, InAppUpdatePolicy.getBackgroundRestartWindowMinutes());

        FeatureOverrides.overrideParam(
                ChromeFeatureList.IN_APP_UPDATE_FLOW,
                InAppUpdatePolicy.PARAM_BACKGROUND_RESTART_WINDOW_MINUTES,
                "0");
        assertEquals(1, InAppUpdatePolicy.getBackgroundRestartWindowMinutes());
    }

    @Test
    public void testIsForegroundServiceActive_importanceThreshold() {
        InAppUpdatePolicy.setProcessImportanceForTesting(
                ActivityManager.RunningAppProcessInfo.IMPORTANCE_FOREGROUND_SERVICE);
        assertTrue(InAppUpdatePolicy.isForegroundServiceActive());

        InAppUpdatePolicy.setProcessImportanceForTesting(
                ActivityManager.RunningAppProcessInfo.IMPORTANCE_VISIBLE);
        assertFalse(InAppUpdatePolicy.isForegroundServiceActive());
    }
}
