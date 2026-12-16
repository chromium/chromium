// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;

import androidx.browser.customtabs.CustomTabsIntent;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;

import org.chromium.base.BaseSwitches;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.session_crypto.SessionStateCryptor;

/** Unit tests for {@link CustomTabActivity}. */
@RunWith(BaseRobolectricTestRunner.class)
public class CustomTabActivityUnitTest {
    /** Records the value passed to setAllowCrossUidActivitySwitchFromBelow(). */
    public static class TestActivity extends Activity {
        public @Nullable Boolean mAllowCrossUidActivitySwitchFromBelow;

        @Override
        public void setAllowCrossUidActivitySwitchFromBelow(boolean allowed) {
            mAllowCrossUidActivitySwitchFromBelow = allowed;
        }
    }

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private BrowserServicesIntentDataProvider mIntentDataProvider;

    private TestActivity mActivity;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(TestActivity.class).get();
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.VANILLA_ICE_CREAM)
    public void testAllowCrossUidActivitySwitchFromBelow_targetNetwork() {
        when(mIntentDataProvider.hasTargetNetwork()).thenReturn(true);
        CustomTabActivity.maybeAllowCrossUidActivitySwitchFromBelow(mActivity, mIntentDataProvider);
        assertTrue(mActivity.mAllowCrossUidActivitySwitchFromBelow);
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.VANILLA_ICE_CREAM)
    public void testAllowCrossUidActivitySwitchFromBelow_noTargetNetwork() {
        when(mIntentDataProvider.hasTargetNetwork()).thenReturn(false);
        CustomTabActivity.maybeAllowCrossUidActivitySwitchFromBelow(mActivity, mIntentDataProvider);
        assertNull(mActivity.mAllowCrossUidActivitySwitchFromBelow);
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.UPSIDE_DOWN_CAKE)
    public void testAllowCrossUidActivitySwitchFromBelow_preVanillaIceCream() {
        CustomTabActivity.maybeAllowCrossUidActivitySwitchFromBelow(mActivity, mIntentDataProvider);
        assertNull(mActivity.mAllowCrossUidActivitySwitchFromBelow);
    }

    @Test
    @CommandLineFlags.Add({
        ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE,
        BaseSwitches.DISABLE_NATIVE_INITIALIZATION
    })
    public void testPerformPreInflationStartup_restoresSessionStateCryptorPreNative() {
        byte[] plaintext = new byte[] {1, 2, 3, 4};
        byte[] tabStateKey = new byte[48];
        tabStateKey[0] = 42;
        SessionStateCryptor source = new SessionStateCryptor();
        byte[] ciphertext = source.encrypt(plaintext);
        source.setKeyForTabStateStorage(tabStateKey);

        Bundle savedState = new Bundle();
        source.saveToBundle(savedState);

        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.setData(Uri.parse("https://example.com"));

        ActivityController<CustomTabActivity> controller =
                Robolectric.buildActivity(CustomTabActivity.class, intent);
        try {
            CustomTabActivity activity = controller.create(savedState).get();
            SessionStateCryptor restored = activity.getSessionStateCryptorForTesting();
            assertArrayEquals(plaintext, restored.decrypt(ciphertext));
            assertArrayEquals(tabStateKey, restored.getKeyForTabStateStorage());
        } finally {
            controller.destroy();
        }
    }

    @Test
    @CommandLineFlags.Add({
        ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE,
        BaseSwitches.DISABLE_NATIVE_INITIALIZATION
    })
    public void testOnMenuOrKeyboardAction_bookmarkThisPage_nullTab_returnsFalse() {
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.setData(Uri.parse("https://example.com"));

        ActivityController<CustomTabActivity> controller =
                Robolectric.buildActivity(CustomTabActivity.class, intent);
        UserActionTester userActionTester = new UserActionTester();
        try {
            CustomTabActivity activity = controller.create().get();
            assertFalse(
                    activity.onMenuOrKeyboardAction(
                            R.id.bookmark_this_page_id,
                            /* fromMenu= */ false,
                            /* menuItemData= */ null,
                            /* triggeringMotion= */ null));
            assertEquals(0, userActionTester.getActionCount("MobileMenuAddToBookmarks"));
        } finally {
            userActionTester.tearDown();
            controller.destroy();
        }
    }
}
