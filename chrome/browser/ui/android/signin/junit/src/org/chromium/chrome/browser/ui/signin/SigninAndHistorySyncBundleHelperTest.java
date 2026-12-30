// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.signin;

import static org.junit.Assert.assertEquals;

import android.os.Bundle;

import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.ui.signin.account_picker.AccountPickerBottomSheetStrings;
import org.chromium.chrome.browser.ui.signin.history_sync.HistorySyncConfig;
import org.chromium.google_apis.gaia.CoreAccountId;
import org.chromium.google_apis.gaia.GaiaId;

/** Unit tests for {@link SigninAndHistorySyncBundleHelper}. */
@RunWith(BaseRobolectricTestRunner.class)
public class SigninAndHistorySyncBundleHelperTest {

    @Test
    public void testPutAndGetFullscreenSigninAndHistorySyncConfig() {
        final FullscreenSigninAndHistorySyncConfig initialConfig =
                FullscreenSigninAndHistorySyncConfig.builderForSwitchAccountFlow(
                                "title",
                                "subtitle",
                                "dismiss",
                                "history title",
                                "history subtitle",
                                "test@gmail.com")
                        .historyOptInMode(HistorySyncConfig.OptInMode.REQUIRED)
                        .signinLogoId(3)
                        .shouldDisableSignin(true)
                        .shouldCallTrackerDismissed(true)
                        .build();

        Bundle bundle = SigninAndHistorySyncBundleHelper.getBundle(initialConfig);
        final FullscreenSigninAndHistorySyncConfig extractedConfig =
                SigninAndHistorySyncBundleHelper.getFullscreenConfig(bundle);

        assertEquals(initialConfig, extractedConfig);
    }

    @Test
    public void testPutAndGetBottomSheetSigninAndHistorySyncConfig() {
        final BottomSheetSigninAndHistorySyncConfig initialConfig =
                new BottomSheetSigninAndHistorySyncConfig.Builder(
                                new AccountPickerBottomSheetStrings.Builder("title")
                                        .setSubtitleString("subtitle")
                                        .setDismissButtonString("dismiss")
                                        .build(),
                                BottomSheetSigninAndHistorySyncConfig.NoAccountSigninMode
                                        .BOTTOM_SHEET,
                                BottomSheetSigninAndHistorySyncConfig.WithAccountSigninMode
                                        .DEFAULT_ACCOUNT_BOTTOM_SHEET,
                                HistorySyncConfig.OptInMode.REQUIRED,
                                "history title",
                                "history subtitle")
                        .selectedCoreAccountId(new CoreAccountId(new GaiaId("gaia-id")))
                        .build();

        Bundle bundle = SigninAndHistorySyncBundleHelper.getBundle(initialConfig);
        final BottomSheetSigninAndHistorySyncConfig extractedConfig =
                SigninAndHistorySyncBundleHelper.getBottomSheetConfig(bundle);

        assertEquals(initialConfig, extractedConfig);
    }

    @Test
    public void testPutAndGetBottomSheetSigninAndHistorySyncConfig_seamlessSignin() {
        final BottomSheetSigninAndHistorySyncConfig initialConfig =
                new BottomSheetSigninAndHistorySyncConfig.Builder(
                                new AccountPickerBottomSheetStrings.Builder("title")
                                        .setSubtitleString("subtitle")
                                        .setDismissButtonString("dismiss")
                                        .build(),
                                BottomSheetSigninAndHistorySyncConfig.NoAccountSigninMode
                                        .BOTTOM_SHEET,
                                BottomSheetSigninAndHistorySyncConfig.WithAccountSigninMode
                                        .SEAMLESS_SIGNIN,
                                HistorySyncConfig.OptInMode.REQUIRED,
                                "history title",
                                "history subtitle")
                        .useSeamlessWithAccountSignin(new CoreAccountId(new GaiaId("gaia-id")))
                        .build();

        Bundle bundle = SigninAndHistorySyncBundleHelper.getBundle(initialConfig);
        final BottomSheetSigninAndHistorySyncConfig extractedConfig =
                SigninAndHistorySyncBundleHelper.getBottomSheetConfig(bundle);

        assertEquals(initialConfig, extractedConfig);
    }
}
