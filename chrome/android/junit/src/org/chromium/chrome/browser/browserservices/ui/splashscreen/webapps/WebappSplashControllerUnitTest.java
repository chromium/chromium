// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.browserservices.ui.splashscreen.webapps;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import android.os.Build;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.annotation.Config;

import org.chromium.base.test.BaseRobolectricTestRunner;

/** Tests for {@link WebappSplashController}. */
@RunWith(BaseRobolectricTestRunner.class)
public class WebappSplashControllerUnitTest {
    private static final int FULL_WINDOW_SHELL_VERSION =
            WebappSplashController.MIN_SHELL_APK_VERSION_FULL_WINDOW_SPLASH;

    /**
     * Test that on Android S+, the splash is padded by the system bar insets for shells which
     * screenshot their content view, and not for shells which provide a full-window screenshot.
     */
    @Test
    @Config(sdk = Build.VERSION_CODES.S)
    public void testPadSplashBySystemBarInsetsOnAndroidS() {
        // Not a WebAPK.
        assertTrue(WebappSplashController.shouldPadSplashBySystemBarInsets(0));
        assertTrue(
                WebappSplashController.shouldPadSplashBySystemBarInsets(
                        FULL_WINDOW_SHELL_VERSION - 1));
        assertFalse(
                WebappSplashController.shouldPadSplashBySystemBarInsets(FULL_WINDOW_SHELL_VERSION));
        assertFalse(
                WebappSplashController.shouldPadSplashBySystemBarInsets(
                        FULL_WINDOW_SHELL_VERSION + 1));
    }

    /** Test that pre-Android S, the splash is padded by the system bar insets for every shell. */
    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    public void testPadSplashBySystemBarInsetsPreAndroidS() {
        assertTrue(WebappSplashController.shouldPadSplashBySystemBarInsets(0));
        assertTrue(
                WebappSplashController.shouldPadSplashBySystemBarInsets(FULL_WINDOW_SHELL_VERSION));
    }
}
