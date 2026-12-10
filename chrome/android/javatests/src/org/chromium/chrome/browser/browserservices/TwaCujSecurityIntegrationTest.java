// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.browserservices;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;

import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.os.Bundle;

import androidx.test.core.app.ApplicationProvider;
import androidx.test.filters.LargeTest;

import org.hamcrest.Matchers;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.RuleChain;
import org.junit.runner.RunWith;

import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.ImportantFormFactors;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.customtabs.CustomTabActivity;
import org.chromium.chrome.browser.customtabs.TranslucentCustomTabActivity;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.test.MockCertVerifierRuleAndroid;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.content_public.common.ContentSwitches;
import org.chromium.twa.test.TwaTestContracts;
import org.chromium.ui.base.DeviceFormFactor;

/**
 * Cross-UID security integration tests for Trusted Web Activities covering unexported
 * CustomTabActivity cross-UID launch guards across three distinct Android apps/UIDs:
 *
 * <ul>
 *   <li>Chrome ({@code org.chromium.chrome.tests}, instrumentation target under test)
 *   <li>The TWA client app ({@code org.chromium.twa.test}, {@code JavatestsTwa.apk})
 *   <li>A third-party app ({@code org.chromium.twa.thirdparty}, {@code JavatestsTwaThirdParty.apk})
 * </ul>
 */
@NullMarked
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add({
    ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE,
    ChromeSwitches.DISABLE_STARTUP_PROMOS,
    ContentSwitches.FORCE_ONLINE_CONNECTION_STATE_FOR_INDICATOR,
    ContentSwitches.HOST_RESOLVER_RULES + "=MAP * 127.0.0.1",
    "enable-features=ShareTargetWaitForServiceWorker:timeout/50ms"
})
@Batch(Batch.PER_CLASS)
@ImportantFormFactors(DeviceFormFactor.DESKTOP)
public class TwaCujSecurityIntegrationTest {
    private final TwaCujTestRule mTwaRule = new TwaCujTestRule();

    @Rule
    public final RuleChain mRuleChain =
            RuleChain.outerRule(new MockCertVerifierRuleAndroid(0 /* net::OK */)).around(mTwaRule);

    @Test
    @LargeTest
    public void testDirectUnexportedCustomTabBlocked() throws Exception {
        Context context = ApplicationProvider.getApplicationContext();

        // Cross-UID manifest-export regression guard: both CustomTabActivity and
        // TranslucentCustomTabActivity are guarded via ActivityInfo.exported == false, and
        // CustomTabActivity is additionally probed via a live cross-UID launch matching its
        // inherited supports_vr filter action so Android 13+ reaches the exported="false" check
        // and throws SecurityException.
        assertEquals(TwaTestContracts.CHROME_TESTS_PACKAGE, context.getPackageName());
        assertEquals(TwaTestContracts.CUSTOM_TAB_ACTIVITY, CustomTabActivity.class.getName());
        ActivityInfo customTabInfo =
                context.getPackageManager()
                        .getActivityInfo(new ComponentName(context, CustomTabActivity.class), 0);
        assertFalse("CustomTabActivity must remain unexported", customTabInfo.exported);
        ActivityInfo translucentInfo =
                context.getPackageManager()
                        .getActivityInfo(
                                new ComponentName(context, TranslucentCustomTabActivity.class), 0);
        assertFalse(
                "TranslucentCustomTabActivity must remain unexported", translucentInfo.exported);

        Intent directCctTest = TwaCujTestRule.createTwaLaunchIntent("https://example.com", 40);
        directCctTest.putExtra(TwaTestContracts.EXTRA_TEST_DIRECT_UNEXPORTED_CCT, true);
        TwaCujTestRule.launchCrossUidIntent(directCctTest);
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    Bundle state =
                            TwaCujTestRule.callTwaControl(TwaTestContracts.METHOD_GET_STATE, null);
                    Criteria.checkThat(state, Matchers.notNullValue());
                    if (state != null) {
                        Criteria.checkThat(
                                state.getBoolean(
                                        TwaTestContracts.KEY_LAST_DIRECT_CCT_SECURITY_EXCEPTION),
                                Matchers.is(true));
                    }
                },
                TwaCujTestRule.TIMEOUT_MS,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
    }
}
