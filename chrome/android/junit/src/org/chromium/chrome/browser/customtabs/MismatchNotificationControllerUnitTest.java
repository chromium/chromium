// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.when;

import android.os.SystemClock;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowSystemClock;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.customtabs.MismatchNotificationController.SuppressedReason;
import org.chromium.chrome.browser.customtabs.features.branding.MismatchNotificationData;
import org.chromium.chrome.browser.customtabs.features.branding.proto.AccountMismatchData.CloseType;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.FakeProfileAttributesStorage;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileAttributesStorage;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.test.util.browser.signin.AccountManagerTestRule;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.signin.test.util.TestAccounts;

import java.util.List;
import java.util.concurrent.TimeUnit;

/** Unit tests for {@link MismatchNotificationController#shouldShowAccountMismatchNotification}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(shadows = {ShadowSystemClock.class})
@EnableFeatures(SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2)
public final class MismatchNotificationControllerUnitTest {
    private static final String APP_ID = "com.example.firstpartyapp";
    private static final String OTHER_APP_ID = "com.example.otherapp";
    private static final String ACCOUNT_ID = TestAccounts.ACCOUNT1.getEmail();

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Rule
    public final AccountManagerTestRule mAccountManagerTestRule = new AccountManagerTestRule();

    @Mock private CustomTabsConnection mConnection;
    @Mock private BrowserServicesIntentDataProvider mIntentDataProvider;
    @Mock private Profile mProfile;
    @Mock private SigninManager mSigninManager;

    private FakeProfileAttributesStorage mProfileAttributesStorage;

    @Before
    public void setUp() {
        CustomTabsConnection.setInstanceForTesting(mConnection);
        IdentityServicesProvider.setSigninManagerForTesting(mSigninManager);
        mProfileAttributesStorage = new FakeProfileAttributesStorage();
        ProfileAttributesStorage.setInstanceForTesting(mProfileAttributesStorage);
    }

    @After
    public void tearDown() {
        ShadowSystemClock.reset();
    }

    @Test
    public void testShouldShow_no_appNotAllowed() {
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.CctAccountMismatchNoticeSuppressed",
                        SuppressedReason.APP_IS_NOT_ALLOWED);
        when(mConnection.isAppForAccountMismatchNotification(mIntentDataProvider))
                .thenReturn(false);

        // Even with no accounts on device, APP_IS_NOT_ALLOWED must be checked first.
        assertFalse(
                MismatchNotificationController.shouldShowAccountMismatchNotification(
                        mIntentDataProvider,
                        mProfile,
                        APP_ID,
                        ACCOUNT_ID,
                        0,
                        new MismatchNotificationData()));
        watcher.assertExpected();
    }

    @Test
    public void testShouldShow_no_noAccountsOnDevice() {
        testShouldShow_no_noAccountsOnDeviceImpl();
    }

    @Test
    @DisableFeatures(SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2)
    public void testShouldShow_no_noAccountsOnDevice_legacy() {
        testShouldShow_no_noAccountsOnDeviceImpl();
    }

    private void testShouldShow_no_noAccountsOnDeviceImpl() {
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.CctAccountMismatchNoticeSuppressed",
                        SuppressedReason.ACCOUNT_LIST_NOT_YET_AVAILABLE);
        when(mConnection.isAppForAccountMismatchNotification(mIntentDataProvider)).thenReturn(true);

        assertFalse(
                MismatchNotificationController.shouldShowAccountMismatchNotification(
                        mIntentDataProvider,
                        mProfile,
                        APP_ID,
                        ACCOUNT_ID,
                        getExpiredLastTs(),
                        null));
        watcher.assertExpected();
    }

    @Test
    public void testShouldShow_no_accountFetchingBlocked() {
        testShouldShow_no_accountFetchingBlockedImpl();
    }

    @Test
    @DisableFeatures(SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2)
    public void testShouldShow_no_accountFetchingBlocked_legacy() {
        testShouldShow_no_accountFetchingBlockedImpl();
    }

    private void testShouldShow_no_accountFetchingBlockedImpl() {
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.CctAccountMismatchNoticeSuppressed",
                        SuppressedReason.ACCOUNT_LIST_NOT_YET_AVAILABLE);
        when(mConnection.isAppForAccountMismatchNotification(mIntentDataProvider)).thenReturn(true);
        mAccountManagerTestRule.blockGetAccountsUpdate();
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);

        assertFalse(
                MismatchNotificationController.shouldShowAccountMismatchNotification(
                        mIntentDataProvider,
                        mProfile,
                        APP_ID,
                        ACCOUNT_ID,
                        getExpiredLastTs(),
                        null));
        watcher.assertExpected();
    }

    @Test
    public void testShouldShow_no_accountFetchingFailed() {
        testShouldShow_no_accountFetchingFailedImpl();
    }

    @Test
    @DisableFeatures(SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2)
    public void testShouldShow_no_accountFetchingFailed_legacy() {
        testShouldShow_no_accountFetchingFailedImpl();
    }

    private void testShouldShow_no_accountFetchingFailedImpl() {
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.CctAccountMismatchNoticeSuppressed",
                        SuppressedReason.ACCOUNT_LIST_NOT_YET_AVAILABLE);
        when(mConnection.isAppForAccountMismatchNotification(mIntentDataProvider)).thenReturn(true);
        mAccountManagerTestRule.setAccountFetchFailed();
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);

        assertFalse(
                MismatchNotificationController.shouldShowAccountMismatchNotification(
                        mIntentDataProvider,
                        mProfile,
                        APP_ID,
                        ACCOUNT_ID,
                        getExpiredLastTs(),
                        null));
        watcher.assertExpected();
    }

    @Test
    public void testShouldShow_no_signinNotAllowed() {
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.CctAccountMismatchNoticeSuppressed",
                        SuppressedReason.SIGNIN_NOT_ALLOWED);
        when(mConnection.isAppForAccountMismatchNotification(mIntentDataProvider)).thenReturn(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        when(mSigninManager.isSigninAllowed()).thenReturn(false);

        // SIGNIN_NOT_ALLOWED must be checked before WRONG_MISMATCH_TYPE.
        assertFalse(
                MismatchNotificationController.shouldShowAccountMismatchNotification(
                        mIntentDataProvider,
                        mProfile,
                        APP_ID,
                        ACCOUNT_ID,
                        0,
                        new MismatchNotificationData()));
        watcher.assertExpected();
    }

    @Test
    public void testShouldShow_no_wrongSignInState() {
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecordTimes(
                                "Signin.CctAccountMismatchNoticeSuppressed",
                                SuppressedReason.WRONG_MISMATCH_TYPE,
                                /* times= */ 5)
                        .build();
        when(mConnection.isAppForAccountMismatchNotification(mIntentDataProvider)).thenReturn(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT2);
        when(mSigninManager.isSigninAllowed()).thenReturn(true);
        var mimData = new MismatchNotificationData();

        // Both signed out (null app account).
        when(mConnection.getAppAccountName(mIntentDataProvider)).thenReturn(null);
        assertFalse(
                MismatchNotificationController.shouldShowAccountMismatchNotification(
                        mIntentDataProvider, mProfile, APP_ID, ACCOUNT_ID, 0, mimData));

        // Both signed out (empty app account).
        when(mConnection.getAppAccountName(mIntentDataProvider)).thenReturn("");
        assertFalse(
                MismatchNotificationController.shouldShowAccountMismatchNotification(
                        mIntentDataProvider, mProfile, APP_ID, ACCOUNT_ID, 0, mimData));

        mAccountManagerTestRule.getIdentityManager().setPrimaryAccount(TestAccounts.ACCOUNT1);

        // Signed in to Chrome, signed out of 1P app.
        when(mConnection.getAppAccountName(mIntentDataProvider)).thenReturn("");
        assertFalse(
                MismatchNotificationController.shouldShowAccountMismatchNotification(
                        mIntentDataProvider, mProfile, APP_ID, ACCOUNT_ID, 0, mimData));

        // Signed in to both with the same account.
        when(mConnection.getAppAccountName(mIntentDataProvider))
                .thenReturn(TestAccounts.ACCOUNT1.getEmail());
        assertFalse(
                MismatchNotificationController.shouldShowAccountMismatchNotification(
                        mIntentDataProvider, mProfile, APP_ID, ACCOUNT_ID, 0, mimData));

        // Signed in to both with different accounts.
        when(mConnection.getAppAccountName(mIntentDataProvider))
                .thenReturn(TestAccounts.ACCOUNT2.getEmail());
        assertFalse(
                MismatchNotificationController.shouldShowAccountMismatchNotification(
                        mIntentDataProvider, mProfile, APP_ID, ACCOUNT_ID, 0, mimData));

        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testShouldShow_no_appAccountSignedInToOtherProfile() {
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.CctAccountMismatchNoticeSuppressed",
                        SuppressedReason.APP_ACCOUNT_SIGNED_IN_TO_OTHER_PROFILE);
        setUpEligibleSignedOutProfile();
        mProfileAttributesStorage.setPrimaryAccountIds(List.of(TestAccounts.ACCOUNT1.getId()));

        // Checked before cadence (lastShownTime = 0 would otherwise trigger
        // NOTICE_DISPLAYED_RECENTLY).
        assertFalse(
                MismatchNotificationController.shouldShowAccountMismatchNotification(
                        mIntentDataProvider, mProfile, APP_ID, ACCOUNT_ID, 0, null));
        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testShouldShow_yes_otherAccountSignedInToOtherProfile() {
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.CctAccountMismatchNoticeSuppressed",
                        SuppressedReason.NOT_SUPPRESSED);
        setUpEligibleSignedOutProfile();
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT2);
        mProfileAttributesStorage.setPrimaryAccountIds(List.of(TestAccounts.ACCOUNT2.getId()));

        assertTrue(
                MismatchNotificationController.shouldShowAccountMismatchNotification(
                        mIntentDataProvider,
                        mProfile,
                        APP_ID,
                        ACCOUNT_ID,
                        getExpiredLastTs(),
                        null));
        watcher.assertExpected();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testShouldShow_yes_multiprofileDisabled() {
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.CctAccountMismatchNoticeSuppressed",
                        SuppressedReason.NOT_SUPPRESSED);
        setUpEligibleSignedOutProfile();
        mProfileAttributesStorage.setPrimaryAccountIds(List.of(TestAccounts.ACCOUNT1.getId()));

        assertTrue(
                MismatchNotificationController.shouldShowAccountMismatchNotification(
                        mIntentDataProvider,
                        mProfile,
                        APP_ID,
                        ACCOUNT_ID,
                        getExpiredLastTs(),
                        null));
        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testShouldShow_yes_appAccountNotInIdentityManager() {
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.CctAccountMismatchNoticeSuppressed",
                        SuppressedReason.NOT_SUPPRESSED);
        when(mConnection.isAppForAccountMismatchNotification(mIntentDataProvider)).thenReturn(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        when(mSigninManager.isSigninAllowed()).thenReturn(true);
        // TODO(crbug.com/600330087): Documents pre-existing parity behavior; returning true
        // currently crashes `MismatchNotificationController`'s constructor when the account is
        // absent from `IdentityManager`.
        when(mConnection.getAppAccountName(mIntentDataProvider))
                .thenReturn(TestAccounts.ACCOUNT2.getEmail());
        mProfileAttributesStorage.setPrimaryAccountIds(List.of(TestAccounts.ACCOUNT1.getId()));

        assertTrue(
                MismatchNotificationController.shouldShowAccountMismatchNotification(
                        mIntentDataProvider,
                        mProfile,
                        APP_ID,
                        ACCOUNT_ID,
                        getExpiredLastTs(),
                        null));
        watcher.assertExpected();
    }

    @Test
    public void testShouldShow_no_withinCadence() {
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecordTimes(
                                "Signin.CctAccountMismatchNoticeSuppressed",
                                SuppressedReason.NOTICE_DISPLAYED_RECENTLY,
                                /* times= */ 3)
                        .build();
        setUpEligibleSignedOutProfile();
        long cadence = MismatchNotificationController.MISMATCH_NOTIFICATION_CADENCE_MS;

        // Within cadence.
        assertFalse(
                MismatchNotificationController.shouldShowAccountMismatchNotification(
                        mIntentDataProvider,
                        mProfile,
                        APP_ID,
                        ACCOUNT_ID,
                        SystemClock.elapsedRealtime() - cadence / 2,
                        new MismatchNotificationData()));

        // Exact boundary (elapsed == cadence is still suppressed by <=).
        assertFalse(
                MismatchNotificationController.shouldShowAccountMismatchNotification(
                        mIntentDataProvider,
                        mProfile,
                        APP_ID,
                        ACCOUNT_ID,
                        SystemClock.elapsedRealtime() - cadence,
                        new MismatchNotificationData()));

        // Cadence check runs before INVALID_LAST_SHOW_TIME / data == null check.
        assertFalse(
                MismatchNotificationController.shouldShowAccountMismatchNotification(
                        mIntentDataProvider,
                        mProfile,
                        APP_ID,
                        ACCOUNT_ID,
                        MismatchNotificationController.INVALID_LAST_SHOW_TIME,
                        null));
        watcher.assertExpected();
    }

    @Test
    public void testShouldShow_yes_firstTry_nullData() {
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.CctAccountMismatchNoticeSuppressed",
                        SuppressedReason.NOT_SUPPRESSED);
        setUpEligibleSignedOutProfile();

        assertTrue(
                MismatchNotificationController.shouldShowAccountMismatchNotification(
                        mIntentDataProvider,
                        mProfile,
                        APP_ID,
                        ACCOUNT_ID,
                        getExpiredLastTs(),
                        null));
        watcher.assertExpected();
    }

    @Test
    public void testShouldShow_yes_firstTry_invalidLastShowTime() {
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.CctAccountMismatchNoticeSuppressed",
                        SuppressedReason.NOT_SUPPRESSED);
        setUpEligibleSignedOutProfile();
        long cadence = MismatchNotificationController.MISMATCH_NOTIFICATION_CADENCE_MS;
        ShadowSystemClock.advanceBy(cadence + 1, TimeUnit.MILLISECONDS);

        // Even if data has reached show limit, INVALID_LAST_SHOW_TIME returns true first.
        var mimData = new MismatchNotificationData();
        var appData = new MismatchNotificationData.AppUiData();
        appData.showCount = MismatchNotificationController.MISMATCH_NOTIFICATION_SHOW_LIMIT;
        mimData.setAppData(ACCOUNT_ID, APP_ID, appData);

        assertTrue(
                MismatchNotificationController.shouldShowAccountMismatchNotification(
                        mIntentDataProvider,
                        mProfile,
                        APP_ID,
                        ACCOUNT_ID,
                        MismatchNotificationController.INVALID_LAST_SHOW_TIME,
                        mimData));
        watcher.assertExpected();
    }

    @Test
    public void testShouldShow_yes_firstTryForThisApp() {
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.CctAccountMismatchNoticeSuppressed",
                        SuppressedReason.NOT_SUPPRESSED);
        setUpEligibleSignedOutProfile();

        // Data exists for another app, but not for APP_ID.
        var mimData = new MismatchNotificationData();
        var otherAppData = new MismatchNotificationData.AppUiData();
        otherAppData.showCount = MismatchNotificationController.MISMATCH_NOTIFICATION_SHOW_LIMIT;
        mimData.setAppData(ACCOUNT_ID, OTHER_APP_ID, otherAppData);

        assertTrue(
                MismatchNotificationController.shouldShowAccountMismatchNotification(
                        mIntentDataProvider,
                        mProfile,
                        APP_ID,
                        ACCOUNT_ID,
                        getExpiredLastTs(),
                        mimData));
        watcher.assertExpected();
    }

    @Test
    public void testShouldShow_yes_firstTryForThisAccount() {
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.CctAccountMismatchNoticeSuppressed",
                        SuppressedReason.NOT_SUPPRESSED);
        setUpEligibleSignedOutProfile();

        // Data exists for APP_ID under a different accountId, not ACCOUNT_ID.
        var mimData = new MismatchNotificationData();
        var otherAccountData = new MismatchNotificationData.AppUiData();
        otherAccountData.showCount =
                MismatchNotificationController.MISMATCH_NOTIFICATION_SHOW_LIMIT;
        mimData.setAppData(TestAccounts.ACCOUNT2.getEmail(), APP_ID, otherAccountData);

        assertTrue(
                MismatchNotificationController.shouldShowAccountMismatchNotification(
                        mIntentDataProvider,
                        mProfile,
                        APP_ID,
                        ACCOUNT_ID,
                        getExpiredLastTs(),
                        mimData));
        watcher.assertExpected();
    }

    @Test
    public void testShouldShow_no_userInteracted() {
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.CctAccountMismatchNoticeSuppressed",
                        SuppressedReason.NOTICE_DISMISSED_MULTIPLE_TIMES);
        setUpEligibleSignedOutProfile();

        var mimData = new MismatchNotificationData();
        var appData = new MismatchNotificationData.AppUiData();
        // Set both userActCount and showCount at their limits to also verify userActCount is
        // checked before showCount.
        appData.userActCount = MismatchNotificationController.MISMATCH_NOTIFICATION_USER_ACT_COUNT;
        appData.showCount = MismatchNotificationController.MISMATCH_NOTIFICATION_SHOW_LIMIT;
        appData.closeType = CloseType.TIMED_OUT.getNumber();
        mimData.setAppData(ACCOUNT_ID, APP_ID, appData);

        assertFalse(
                MismatchNotificationController.shouldShowAccountMismatchNotification(
                        mIntentDataProvider,
                        mProfile,
                        APP_ID,
                        ACCOUNT_ID,
                        getExpiredLastTs(),
                        mimData));
        watcher.assertExpected();
    }

    @Test
    public void testShouldShow_no_displayLimitMet() {
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.CctAccountMismatchNoticeSuppressed",
                        SuppressedReason.NOTICE_DISPLAY_LIMIT_MET);
        setUpEligibleSignedOutProfile();

        var mimData = new MismatchNotificationData();
        var appData = new MismatchNotificationData.AppUiData();
        appData.showCount = MismatchNotificationController.MISMATCH_NOTIFICATION_SHOW_LIMIT;
        mimData.setAppData(ACCOUNT_ID, APP_ID, appData);

        assertFalse(
                MismatchNotificationController.shouldShowAccountMismatchNotification(
                        mIntentDataProvider,
                        mProfile,
                        APP_ID,
                        ACCOUNT_ID,
                        getExpiredLastTs(),
                        mimData));
        watcher.assertExpected();
    }

    @Test
    public void testShouldShow_yes_allChecksPass() {
        testShouldShow_yes_allChecksPassImpl();
    }

    @Test
    @DisableFeatures(SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2)
    public void testShouldShow_yes_allChecksPass_legacy() {
        testShouldShow_yes_allChecksPassImpl();
    }

    private void testShouldShow_yes_allChecksPassImpl() {
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.CctAccountMismatchNoticeSuppressed",
                        SuppressedReason.NOT_SUPPRESSED);
        setUpEligibleSignedOutProfile();

        var mimData = new MismatchNotificationData();
        var appData = new MismatchNotificationData.AppUiData();
        appData.showCount = MismatchNotificationController.MISMATCH_NOTIFICATION_SHOW_LIMIT - 1;
        appData.userActCount =
                MismatchNotificationController.MISMATCH_NOTIFICATION_USER_ACT_COUNT - 1;
        appData.closeType = CloseType.TIMED_OUT.getNumber();
        mimData.setAppData(ACCOUNT_ID, APP_ID, appData);

        assertTrue(
                MismatchNotificationController.shouldShowAccountMismatchNotification(
                        mIntentDataProvider,
                        mProfile,
                        APP_ID,
                        ACCOUNT_ID,
                        getExpiredLastTs(),
                        mimData));
        watcher.assertExpected();
    }

    private void setUpEligibleSignedOutProfile() {
        when(mConnection.isAppForAccountMismatchNotification(mIntentDataProvider)).thenReturn(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        when(mSigninManager.isSigninAllowed()).thenReturn(true);
        when(mConnection.getAppAccountName(mIntentDataProvider))
                .thenReturn(TestAccounts.ACCOUNT1.getEmail());
    }

    private static long getExpiredLastTs() {
        return SystemClock.elapsedRealtime()
                - MismatchNotificationController.MISMATCH_NOTIFICATION_CADENCE_MS
                - 1;
    }
}
