// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.signin;

import static org.junit.Assert.assertThrows;

import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncConfig.NoAccountSigninMode;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncConfig.WithAccountSigninMode;
import org.chromium.chrome.browser.ui.signin.account_picker.AccountPickerBottomSheetStrings;
import org.chromium.chrome.browser.ui.signin.history_sync.HistorySyncConfig.OptInMode;
import org.chromium.components.signin.test.util.TestAccounts;
import org.chromium.google_apis.gaia.CoreAccountId;

/** Unit tests for {@link BottomSheetSigninAndHistorySyncConfig}. */
@RunWith(BaseRobolectricTestRunner.class)
public class BottomSheetSigninAndHistorySyncConfigTest {

    private static final AccountPickerBottomSheetStrings BOTTOM_SHEET_STRINGS =
            new AccountPickerBottomSheetStrings.Builder("Bottom Sheet Title").build();
    private static final String HISTORY_SYNC_TITLE = "History Sync Title";
    private static final String HISTORY_SYNC_SUBTITLE = "History Sync Subtitle";

    @Test(expected = AssertionError.class)
    public void testSeamlessSigninWithMissingAccountId_throwsAssertion() {
        new BottomSheetSigninAndHistorySyncConfig.Builder(
                        BOTTOM_SHEET_STRINGS,
                        NoAccountSigninMode.BOTTOM_SHEET,
                        WithAccountSigninMode.SEAMLESS_SIGNIN,
                        OptInMode.OPTIONAL,
                        HISTORY_SYNC_TITLE,
                        HISTORY_SYNC_SUBTITLE)
                .shouldShowSigninSnackbar(true)
                .build();
    }

    @Test
    public void testSeamlessSigninWithoutSnackbarEnabled_throwsAssertion() {
        BottomSheetSigninAndHistorySyncConfig.Builder builder =
                createBuilder(WithAccountSigninMode.SEAMLESS_SIGNIN)
                        .useSeamlessWithAccountSignin(TestAccounts.ACCOUNT1.getId())
                        .shouldShowSigninSnackbar(false);
        assertThrows(AssertionError.class, builder::build);
    }

    @Test
    public void testSelectedCoreAccountIdWithSeamlessMode_throwsAssertion() {
        CoreAccountId accountId = TestAccounts.ACCOUNT1.getId();
        BottomSheetSigninAndHistorySyncConfig.Builder builder =
                createBuilder(WithAccountSigninMode.SEAMLESS_SIGNIN);
        assertThrows(AssertionError.class, () -> builder.selectedCoreAccountId(accountId));
    }

    @Test
    public void testSelectedCoreAccountIdTwice_throwsAssertion() {
        CoreAccountId accountId = TestAccounts.ACCOUNT1.getId();
        BottomSheetSigninAndHistorySyncConfig.Builder builder =
                createBuilder(WithAccountSigninMode.DEFAULT_ACCOUNT_BOTTOM_SHEET)
                        .selectedCoreAccountId(accountId);
        assertThrows(AssertionError.class, () -> builder.selectedCoreAccountId(accountId));
    }

    @Test
    public void testUseSeamlessAfterSelectedCoreAccountId_throwsAssertion() {
        CoreAccountId accountId = TestAccounts.ACCOUNT1.getId();
        BottomSheetSigninAndHistorySyncConfig.Builder builder =
                createBuilder(WithAccountSigninMode.DEFAULT_ACCOUNT_BOTTOM_SHEET)
                        .selectedCoreAccountId(accountId);
        assertThrows(AssertionError.class, () -> builder.useSeamlessWithAccountSignin(accountId));
    }

    @Test
    public void testSelectedCoreAccountIdAfterUseSeamless_throwsAssertion() {
        CoreAccountId accountId = TestAccounts.ACCOUNT1.getId();
        BottomSheetSigninAndHistorySyncConfig.Builder builder =
                createBuilder(WithAccountSigninMode.DEFAULT_ACCOUNT_BOTTOM_SHEET)
                        .useSeamlessWithAccountSignin(accountId);
        assertThrows(AssertionError.class, () -> builder.selectedCoreAccountId(accountId));
    }

    @Test
    public void testUseSeamlessTwice_throwsAssertion() {
        CoreAccountId accountId = TestAccounts.ACCOUNT1.getId();
        BottomSheetSigninAndHistorySyncConfig.Builder builder =
                createBuilder(WithAccountSigninMode.DEFAULT_ACCOUNT_BOTTOM_SHEET)
                        .useSeamlessWithAccountSignin(accountId);
        assertThrows(AssertionError.class, () -> builder.useSeamlessWithAccountSignin(accountId));
    }

    private static BottomSheetSigninAndHistorySyncConfig.Builder createBuilder(
            @WithAccountSigninMode int withAccountSigninMode) {
        return new BottomSheetSigninAndHistorySyncConfig.Builder(
                BOTTOM_SHEET_STRINGS,
                NoAccountSigninMode.BOTTOM_SHEET,
                withAccountSigninMode,
                OptInMode.OPTIONAL,
                HISTORY_SYNC_TITLE,
                HISTORY_SYNC_SUBTITLE);
    }
}
