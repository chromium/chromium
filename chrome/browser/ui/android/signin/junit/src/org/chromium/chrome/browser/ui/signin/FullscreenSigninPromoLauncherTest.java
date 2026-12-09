// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.signin;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.Context;
import android.content.Intent;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.ParameterizedRobolectricTestRunner;
import org.robolectric.ParameterizedRobolectricTestRunner.Parameters;

import org.chromium.base.FakeTimeTestRule;
import org.chromium.base.FeatureOverrides;
import org.chromium.base.TimeUtils;
import org.chromium.base.test.BaseRobolectricTestRule;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.prefs.LocalStatePrefs;
import org.chromium.chrome.browser.profiles.FakeProfileAttributesStorage;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileAttributesStorage;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.signin.services.SigninPreferencesManager;
import org.chromium.chrome.test.OverrideContextWrapperTestRule;
import org.chromium.chrome.test.util.browser.signin.AccountManagerTestRule;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.FeatureProperties;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.feature_engagement.UiFormat;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.components.signin.test.util.FakeAccountManagerFacade;
import org.chromium.components.signin.test.util.FakeIdentityManager;
import org.chromium.components.signin.test.util.TestAccounts;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.components.user_prefs.UserPrefsJni;

import java.util.Arrays;
import java.util.Collection;
import java.util.List;
import java.util.Set;
import java.util.concurrent.TimeUnit;

/**
 * Tests for {@link FullscreenSigninPromoLauncher}.
 *
 * <p>TODO(crbug.com/493130564): Revert to regular runner after
 * MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2 launch.
 */
@RunWith(ParameterizedRobolectricTestRunner.class)
@DisableFeatures({
    SigninFeatures.FORCE_STARTUP_SIGNIN_PROMO,
    ChromeFeatureList.USER_EDUCATION_INTERRUPTIVE_COOLDOWN_GROUP
})
@EnableFeatures(
        SigninFeatures.FULLSCREEN_SIGN_IN_PROMO_USE_DATE
                + FullscreenSigninPromoLauncherTest.INTERVAL)
public class FullscreenSigninPromoLauncherTest {
    // One day interval.
    static final String INTERVAL = ":interval/1";
    private static final long TWO_DAYS_IN_MILLIS = TimeUnit.DAYS.toMillis(2);
    private static final int CURRENT_MAJOR_VERSION = 42;

    @Parameters(name = "{index}_isIdentityMgrMigration={0}")
    public static Collection parameters() {
        return Arrays.asList(false, true);
    }

    private final boolean mIsIdentityManagerSourceOfAccounts;

    public FullscreenSigninPromoLauncherTest(boolean isIdentityManagerSourceOfAccounts) {
        mIsIdentityManagerSourceOfAccounts = isIdentityManagerSourceOfAccounts;
    }

    @Rule(order = -2)
    public BaseRobolectricTestRule mBaseRule = new BaseRobolectricTestRule();

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    private final FakeAccountManagerFacade mFakeAccountManagerFacade =
            spy(new FakeAccountManagerFacade());

    private final FakeIdentityManager mFakeIdentityManager = spy(new FakeIdentityManager());

    @Rule
    public final AccountManagerTestRule mAccountManagerTestRule =
            new AccountManagerTestRule(mFakeAccountManagerFacade, mFakeIdentityManager);

    @Rule
    public OverrideContextWrapperTestRule mAutomotiveContextWrapperTestRule =
            new OverrideContextWrapperTestRule();

    @Rule public FakeTimeTestRule mFakeTimeTestRule = new FakeTimeTestRule();

    @Mock private UserPrefs.Natives mUserPrefsNativeMock;

    @Mock private PrefService mPrefServiceMock;

    @Mock private SigninManager mSigninManagerMock;
    @Mock private SigninAndHistorySyncActivityLauncher mFullscreenSigninLauncherMock;

    @Mock private Profile mProfile;

    @Mock private Context mContext;

    @Mock private Intent mSigninIntent;

    @Mock private Tracker mTrackerMock;

    private final SigninPreferencesManager mPrefManager = SigninPreferencesManager.getInstance();

    private long mTimeInPast;

    @Before
    public void setUp() {
        FeatureOverrides.overrideFlag(
                SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2,
                mIsIdentityManagerSourceOfAccounts);
        mTimeInPast = TimeUtils.currentTimeMillis();
        mFakeTimeTestRule.advanceMillis(TWO_DAYS_IN_MILLIS);

        UserPrefsJni.setInstanceForTesting(mUserPrefsNativeMock);
        IdentityServicesProvider.setSigninManagerForTesting(mSigninManagerMock);
        when(mUserPrefsNativeMock.get(mProfile)).thenReturn(mPrefServiceMock);
        when(mPrefServiceMock.getString(Pref.GOOGLE_SERVICES_LAST_SYNCING_USERNAME)).thenReturn("");
        mAutomotiveContextWrapperTestRule.setIsAutomotive(false);
        when(mContext.getString(anyInt())).thenReturn("string");
        when(mSigninManagerMock.isSigninSupported(anyBoolean())).thenReturn(true);
    }

    @After
    public void tearDown() {
        mPrefManager.clearSigninPromoLastShownPrefsForTesting();
    }

    @Test
    public void whenAccountCacheNotPopulated() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mAccountManagerTestRule.blockGetAccountsUpdate();
        mPrefManager.setSigninPromoLastShownTimeWithRandomOffset(mTimeInPast);

        Assert.assertFalse(
                FullscreenSigninPromoLauncher.launchPromoIfNeeded(
                        mContext, mProfile, mFullscreenSigninLauncherMock, CURRENT_MAJOR_VERSION));

        if (mIsIdentityManagerSourceOfAccounts) {
            verify(mFakeIdentityManager).getRefreshTokensLoadingState();
            verify(mFakeIdentityManager, never())
                    .getExtendedAccountInfoForAccountsWithRefreshToken();
            verify(mFakeAccountManagerFacade, never()).getAccounts();
        } else {
            verify(mFakeAccountManagerFacade).getAccounts();
            verify(mFakeIdentityManager, never()).getRefreshTokensLoadingState();
        }
        verify(mFullscreenSigninLauncherMock, never())
                .createFullscreenSigninIntent(any(), any(), any(), anyInt());
        Assert.assertEquals(
                mTimeInPast, mPrefManager.getSigninPromoLastShownTimeWithRandomOffset());
    }

    @Test
    public void whenAccountFetchFailed() {
        mAccountManagerTestRule.setAccountFetchFailed();
        clearInvocations(mFakeAccountManagerFacade, mFakeIdentityManager);
        mPrefManager.setSigninPromoLastShownTimeWithRandomOffset(mTimeInPast);

        Assert.assertFalse(
                FullscreenSigninPromoLauncher.launchPromoIfNeeded(
                        mContext, mProfile, mFullscreenSigninLauncherMock, CURRENT_MAJOR_VERSION));

        if (mIsIdentityManagerSourceOfAccounts) {
            verify(mFakeIdentityManager).getRefreshTokensLoadingState();
            verify(mFakeIdentityManager, never())
                    .getExtendedAccountInfoForAccountsWithRefreshToken();
            verify(mFakeAccountManagerFacade, never()).getAccounts();
        } else {
            verify(mFakeAccountManagerFacade).getAccounts();
            verify(mFakeIdentityManager, never()).getRefreshTokensLoadingState();
        }
        verify(mFullscreenSigninLauncherMock, never())
                .createFullscreenSigninIntent(any(), any(), any(), anyInt());
        Assert.assertEquals(
                mTimeInPast, mPrefManager.getSigninPromoLastShownTimeWithRandomOffset());
    }

    @Test
    public void whenNextShowTimeIsNotReached() {
        mTimeInPast = TimeUtils.currentTimeMillis();
        mPrefManager.setSigninPromoLastShownTimeWithRandomOffset(mTimeInPast);
        mFakeTimeTestRule.advanceMillis(100);

        Assert.assertFalse(
                FullscreenSigninPromoLauncher.launchPromoIfNeeded(
                        mContext, mProfile, mFullscreenSigninLauncherMock, CURRENT_MAJOR_VERSION));

        Assert.assertEquals(
                mTimeInPast, mPrefManager.getSigninPromoLastShownTimeWithRandomOffset());
    }

    @Test
    public void whenLastShownTimeIsInTheFuture() {
        long timeInFuture = TimeUtils.currentTimeMillis() + TWO_DAYS_IN_MILLIS;
        mPrefManager.setSigninPromoLastShownTimeWithRandomOffset(timeInFuture);

        Assert.assertFalse(
                FullscreenSigninPromoLauncher.launchPromoIfNeeded(
                        mContext, mProfile, mFullscreenSigninLauncherMock, CURRENT_MAJOR_VERSION));

        assertSigninPromoRandomTimeOffsetInRange();
    }

    @Test
    public void whenRandomOffsetNotRecorded() {
        Assert.assertFalse(
                FullscreenSigninPromoLauncher.launchPromoIfNeeded(
                        mContext, mProfile, mFullscreenSigninLauncherMock, CURRENT_MAJOR_VERSION));

        Assert.assertNotEquals(-1, mPrefManager.getSigninPromoLastShownTimeWithRandomOffset());
    }

    @Test
    @DisableFeatures({SigninFeatures.FULLSCREEN_SIGN_IN_PROMO_USE_DATE})
    public void whenNoLastShownVersionShouldReturnFalseAndSaveVersion() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);

        Assert.assertFalse(
                FullscreenSigninPromoLauncher.launchPromoIfNeeded(
                        mContext, mProfile, mFullscreenSigninLauncherMock, CURRENT_MAJOR_VERSION));

        Assert.assertEquals(42, mPrefManager.getSigninPromoLastShownVersion());
    }

    @Test
    @EnableFeatures(SigninFeatures.FORCE_STARTUP_SIGNIN_PROMO)
    public void promoVisibleWhenForcingSigninPromoAtStartup() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        when(mFullscreenSigninLauncherMock.createFullscreenSigninIntent(
                        eq(mContext),
                        eq(mProfile),
                        any(),
                        eq(SigninAccessPoint.FULLSCREEN_SIGNIN_PROMO)))
                .thenReturn(mSigninIntent);

        Assert.assertTrue(
                FullscreenSigninPromoLauncher.launchPromoIfForced(
                        mContext, mProfile, mFullscreenSigninLauncherMock));

        verify(mContext).startActivity(mSigninIntent);
    }

    @Test
    @EnableFeatures(SigninFeatures.FORCE_STARTUP_SIGNIN_PROMO)
    public void promoShownWhenForcingSigninPromoAtStartupOnAuto() {
        mAutomotiveContextWrapperTestRule.setIsAutomotive(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        when(mFullscreenSigninLauncherMock.createFullscreenSigninIntent(
                        eq(mContext),
                        eq(mProfile),
                        any(),
                        eq(SigninAccessPoint.FULLSCREEN_SIGNIN_PROMO)))
                .thenReturn(mSigninIntent);

        Assert.assertTrue(
                FullscreenSigninPromoLauncher.launchPromoIfForced(
                        mContext, mProfile, mFullscreenSigninLauncherMock));

        verify(mContext).startActivity(mSigninIntent);
    }

    @Test
    public void promoShownWhenLaunchingForcedSigninFlow() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        when(mFullscreenSigninLauncherMock.createFullscreenSigninIntent(
                        eq(mContext), eq(mProfile), any(), eq(SigninAccessPoint.FORCED_SIGNIN)))
                .thenReturn(mSigninIntent);

        Assert.assertTrue(
                FullscreenSigninPromoLauncher.launchForcedSigninFlow(
                        mContext, mProfile, mFullscreenSigninLauncherMock));

        verify(mContext).startActivity(mSigninIntent);
    }

    /** The policy driven prompt is launched by {@code launchForcedSigninFlow()} only. */
    @Test
    public void promoNotForcedByFlagWhenSigninForcedByPolicy() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        LocalStatePrefs.get().setBoolean(Pref.FORCE_BROWSER_SIGNIN, true);

        Assert.assertFalse(
                FullscreenSigninPromoLauncher.launchPromoIfForced(
                        mContext, mProfile, mFullscreenSigninLauncherMock));

        verify(mFullscreenSigninLauncherMock, never())
                .createFullscreenSigninIntent(any(), any(), any(), anyInt());
        verify(mContext, never()).startActivity(any());
    }

    @Test
    public void manuallySignedOutReturnsFalse() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mPrefManager.setSigninPromoLastShownTimeWithRandomOffset(mTimeInPast);
        when(mPrefServiceMock.getString(Pref.GOOGLE_SERVICES_LAST_SYNCING_USERNAME))
                .thenReturn(TestAccounts.ACCOUNT1.getEmail());

        Assert.assertFalse(
                FullscreenSigninPromoLauncher.launchPromoIfNeeded(
                        mContext, mProfile, mFullscreenSigninLauncherMock, CURRENT_MAJOR_VERSION));

        verify(mFakeAccountManagerFacade, never()).getAccounts();
        verify(mFakeIdentityManager, never()).getRefreshTokensLoadingState();
        verify(mFakeIdentityManager, never()).getExtendedAccountInfoForAccountsWithRefreshToken();
        verify(mFullscreenSigninLauncherMock, never())
                .createFullscreenSigninIntent(any(), any(), any(), anyInt());
        Assert.assertEquals(
                mTimeInPast, mPrefManager.getSigninPromoLastShownTimeWithRandomOffset());
    }

    @Test
    public void whenSigninNotSupportedShouldReturnFalse() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        when(mSigninManagerMock.isSigninSupported(true)).thenReturn(false);

        Assert.assertFalse(
                FullscreenSigninPromoLauncher.launchPromoIfNeeded(
                        mContext, mProfile, mFullscreenSigninLauncherMock, CURRENT_MAJOR_VERSION));
    }

    @Test
    @DisableFeatures({SigninFeatures.FULLSCREEN_SIGN_IN_PROMO_USE_DATE})
    public void whenVersionDifferenceTooSmallShouldReturnFalse() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mPrefManager.setSigninPromoLastShownVersion(41);
        Assert.assertFalse(
                FullscreenSigninPromoLauncher.launchPromoIfNeeded(
                        mContext, mProfile, mFullscreenSigninLauncherMock, CURRENT_MAJOR_VERSION));
        verify(mFakeAccountManagerFacade, never()).getAccounts();
        verify(mFakeIdentityManager, never()).getRefreshTokensLoadingState();
        verify(mFakeIdentityManager, never()).getExtendedAccountInfoForAccountsWithRefreshToken();
        verify(mFullscreenSigninLauncherMock, never())
                .createFullscreenSigninIntent(any(), any(), any(), anyInt());
    }

    @Test
    public void whenNoAccountsShouldReturnFalse() {
        mPrefManager.setSigninPromoLastShownTimeWithRandomOffset(mTimeInPast);

        Assert.assertFalse(
                FullscreenSigninPromoLauncher.launchPromoIfNeeded(
                        mContext, mProfile, mFullscreenSigninLauncherMock, CURRENT_MAJOR_VERSION));

        if (mIsIdentityManagerSourceOfAccounts) {
            verify(mFakeIdentityManager).getExtendedAccountInfoForAccountsWithRefreshToken();
            verify(mFakeAccountManagerFacade, never()).getAccounts();
        } else {
            verify(mFakeAccountManagerFacade).getAccounts();
            verify(mFakeIdentityManager, never())
                    .getExtendedAccountInfoForAccountsWithRefreshToken();
        }
        verify(mFullscreenSigninLauncherMock, never())
                .createFullscreenSigninIntent(any(), any(), any(), anyInt());
        Assert.assertEquals(
                mTimeInPast, mPrefManager.getSigninPromoLastShownTimeWithRandomOffset());
    }

    @Test
    public void whenNoAccountListStoredShouldReturnTrue() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        when(mFullscreenSigninLauncherMock.createFullscreenSigninIntent(
                        eq(mContext),
                        eq(mProfile),
                        any(),
                        eq(SigninAccessPoint.FULLSCREEN_SIGNIN_PROMO)))
                .thenReturn(mSigninIntent);
        mPrefManager.setSigninPromoLastShownTimeWithRandomOffset(mTimeInPast);

        // Old implementation hasn't been storing account list
        Assert.assertTrue(
                FullscreenSigninPromoLauncher.launchPromoIfNeeded(
                        mContext, mProfile, mFullscreenSigninLauncherMock, CURRENT_MAJOR_VERSION));

        if (mIsIdentityManagerSourceOfAccounts) {
            verify(mFakeAccountManagerFacade, never()).getAccounts();
        } else {
            verify(mFakeIdentityManager, never())
                    .getExtendedAccountInfoForAccountsWithRefreshToken();
        }
        verify(mContext).startActivity(mSigninIntent);
        Assert.assertArrayEquals(
                mPrefManager.getSigninPromoLastAccountEmails().toArray(),
                new String[] {TestAccounts.ACCOUNT1.getEmail()});
        assertSigninPromoRandomTimeOffsetInRange();
    }

    @Test
    public void whenNoAccountListStoredOnAutoShouldReturnFalse() {
        mAutomotiveContextWrapperTestRule.setIsAutomotive(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mPrefManager.setSigninPromoLastShownTimeWithRandomOffset(mTimeInPast);

        Assert.assertFalse(
                FullscreenSigninPromoLauncher.launchPromoIfNeeded(
                        mContext, mProfile, mFullscreenSigninLauncherMock, CURRENT_MAJOR_VERSION));

        verify(mFullscreenSigninLauncherMock, never())
                .createFullscreenSigninIntent(
                        eq(mContext),
                        eq(mProfile),
                        any(),
                        eq(SigninAccessPoint.FULLSCREEN_SIGNIN_PROMO));
        Assert.assertEquals(
                mTimeInPast, mPrefManager.getSigninPromoLastShownTimeWithRandomOffset());
        Assert.assertEquals(null, mPrefManager.getSigninPromoLastAccountEmails());
    }

    @Test
    public void whenHasNewAccountShouldReturnTrue() {
        mAccountManagerTestRule.addAccount(TestAccounts.AADC_ADULT_ACCOUNT);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT2);
        FullscreenSigninAndHistorySyncConfig expectedConfig =
                FullscreenSigninAndHistorySyncConfig.builder(
                                "string", "string", "string", "string", "string")
                        .shouldCallTrackerDismissed(false)
                        .build();
        when(mFullscreenSigninLauncherMock.createFullscreenSigninIntent(
                        eq(mContext),
                        eq(mProfile),
                        eq(expectedConfig),
                        eq(SigninAccessPoint.FULLSCREEN_SIGNIN_PROMO)))
                .thenReturn(mSigninIntent);
        mPrefManager.setSigninPromoLastShownTimeWithRandomOffset(mTimeInPast);
        mPrefManager.setSigninPromoLastAccountEmails(Set.of(TestAccounts.ACCOUNT1.getEmail()));

        Assert.assertTrue(
                FullscreenSigninPromoLauncher.launchPromoIfNeeded(
                        mContext, mProfile, mFullscreenSigninLauncherMock, CURRENT_MAJOR_VERSION));

        verify(mContext).startActivity(mSigninIntent);
        Assert.assertEquals(2, mPrefManager.getSigninPromoLastAccountEmails().size());
        assertSigninPromoRandomTimeOffsetInRange();
    }

    @Test
    @EnableFeatures({
        SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS,
        ChromeFeatureList.ANDROID_MULTIPROFILE
    })
    public void whenAllAccountsSignedInToOtherProfilesShouldReturnFalse() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        var profileAttributesStorage = new FakeProfileAttributesStorage();
        profileAttributesStorage.setPrimaryAccountIds(List.of(TestAccounts.ACCOUNT1.getId()));
        ProfileAttributesStorage.setInstanceForTesting(profileAttributesStorage);
        when(mFullscreenSigninLauncherMock.createFullscreenSigninIntent(
                        eq(mContext),
                        eq(mProfile),
                        any(),
                        eq(SigninAccessPoint.FULLSCREEN_SIGNIN_PROMO)))
                .thenReturn(mSigninIntent);
        mPrefManager.setSigninPromoLastShownTimeWithRandomOffset(mTimeInPast);

        Assert.assertFalse(
                FullscreenSigninPromoLauncher.launchPromoIfNeeded(
                        mContext, mProfile, mFullscreenSigninLauncherMock, CURRENT_MAJOR_VERSION));

        verify(mContext, never()).startActivity(any());
    }

    @Test
    @EnableFeatures({
        SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS,
        ChromeFeatureList.ANDROID_MULTIPROFILE
    })
    public void whenSomeAccountsSignedInToOtherProfilesShouldReturnTrue() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT2);
        var profileAttributesStorage = new FakeProfileAttributesStorage();
        profileAttributesStorage.setPrimaryAccountIds(List.of(TestAccounts.ACCOUNT1.getId()));
        ProfileAttributesStorage.setInstanceForTesting(profileAttributesStorage);
        when(mFullscreenSigninLauncherMock.createFullscreenSigninIntent(
                        eq(mContext),
                        eq(mProfile),
                        any(),
                        eq(SigninAccessPoint.FULLSCREEN_SIGNIN_PROMO)))
                .thenReturn(mSigninIntent);
        mPrefManager.setSigninPromoLastShownTimeWithRandomOffset(mTimeInPast);

        Assert.assertTrue(
                FullscreenSigninPromoLauncher.launchPromoIfNeeded(
                        mContext, mProfile, mFullscreenSigninLauncherMock, CURRENT_MAJOR_VERSION));

        verify(mContext).startActivity(mSigninIntent);
    }

    @Test
    @EnableFeatures({
        SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS,
        ChromeFeatureList.ANDROID_MULTIPROFILE
    })
    public void whenOnlyAccountIsOwnPrimaryAccountShouldReturnTrue() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mFakeIdentityManager.setPrimaryAccount(TestAccounts.ACCOUNT1);
        var profileAttributesStorage = new FakeProfileAttributesStorage();
        profileAttributesStorage.setPrimaryAccountIds(List.of(TestAccounts.ACCOUNT1.getId()));
        ProfileAttributesStorage.setInstanceForTesting(profileAttributesStorage);
        when(mFullscreenSigninLauncherMock.createFullscreenSigninIntent(
                        eq(mContext),
                        eq(mProfile),
                        any(),
                        eq(SigninAccessPoint.FULLSCREEN_SIGNIN_PROMO)))
                .thenReturn(mSigninIntent);
        mPrefManager.setSigninPromoLastShownTimeWithRandomOffset(mTimeInPast);

        Assert.assertTrue(
                FullscreenSigninPromoLauncher.launchPromoIfNeeded(
                        mContext, mProfile, mFullscreenSigninLauncherMock, CURRENT_MAJOR_VERSION));

        verify(mContext).startActivity(mSigninIntent);
    }

    @Test
    @EnableFeatures({
        SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS,
        ChromeFeatureList.ANDROID_MULTIPROFILE
    })
    public void whenOnlyNewAccountIsSignedInToOtherProfileShouldReturnFalse() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT2);
        var profileAttributesStorage = new FakeProfileAttributesStorage();
        profileAttributesStorage.setPrimaryAccountIds(List.of(TestAccounts.ACCOUNT1.getId()));
        ProfileAttributesStorage.setInstanceForTesting(profileAttributesStorage);
        when(mFullscreenSigninLauncherMock.createFullscreenSigninIntent(
                        eq(mContext),
                        eq(mProfile),
                        any(),
                        eq(SigninAccessPoint.FULLSCREEN_SIGNIN_PROMO)))
                .thenReturn(mSigninIntent);
        mPrefManager.setSigninPromoLastShownTimeWithRandomOffset(mTimeInPast);
        mPrefManager.setSigninPromoLastAccountEmails(Set.of(TestAccounts.ACCOUNT2.getEmail()));

        Assert.assertFalse(
                FullscreenSigninPromoLauncher.launchPromoIfNeeded(
                        mContext, mProfile, mFullscreenSigninLauncherMock, CURRENT_MAJOR_VERSION));

        verify(mContext, never()).startActivity(any());
    }

    @Test
    public void whenHasNewAccountOnAutoShouldReturnFalse() {
        mAutomotiveContextWrapperTestRule.setIsAutomotive(true);
        mAccountManagerTestRule.addAccount(TestAccounts.AADC_ADULT_ACCOUNT);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT2);
        mPrefManager.setSigninPromoLastShownTimeWithRandomOffset(mTimeInPast);
        mPrefManager.setSigninPromoLastAccountEmails(Set.of(TestAccounts.ACCOUNT1.getEmail()));

        Assert.assertFalse(
                FullscreenSigninPromoLauncher.launchPromoIfNeeded(
                        mContext, mProfile, mFullscreenSigninLauncherMock, CURRENT_MAJOR_VERSION));

        verify(mFullscreenSigninLauncherMock, never())
                .createFullscreenSigninIntent(
                        eq(mContext),
                        eq(mProfile),
                        any(),
                        eq(SigninAccessPoint.FULLSCREEN_SIGNIN_PROMO));
        Assert.assertEquals(
                mTimeInPast, mPrefManager.getSigninPromoLastShownTimeWithRandomOffset());
        Assert.assertArrayEquals(
                new String[] {TestAccounts.ACCOUNT1.getEmail()},
                mPrefManager.getSigninPromoLastAccountEmails().toArray());
    }

    @Test
    public void whenAccountListUnchangedShouldReturnFalse() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mPrefManager.setSigninPromoLastShownTimeWithRandomOffset(mTimeInPast);
        mPrefManager.setSigninPromoLastAccountEmails(Set.of(TestAccounts.ACCOUNT1.getEmail()));

        Assert.assertFalse(
                FullscreenSigninPromoLauncher.launchPromoIfNeeded(
                        mContext, mProfile, mFullscreenSigninLauncherMock, CURRENT_MAJOR_VERSION));

        verify(mFullscreenSigninLauncherMock, never())
                .createFullscreenSigninIntent(any(), any(), any(), anyInt());
        Assert.assertEquals(
                mTimeInPast, mPrefManager.getSigninPromoLastShownTimeWithRandomOffset());
        Assert.assertArrayEquals(
                mPrefManager.getSigninPromoLastAccountEmails().toArray(),
                new String[] {TestAccounts.ACCOUNT1.getEmail()});
    }

    @Test
    public void whenNoNewAccountsShouldReturnFalse() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mPrefManager.setSigninPromoLastShownTimeWithRandomOffset(mTimeInPast);
        mPrefManager.setSigninPromoLastAccountEmails(
                Set.of(TestAccounts.ACCOUNT1.getEmail(), TestAccounts.ACCOUNT2.getEmail()));

        Assert.assertFalse(
                FullscreenSigninPromoLauncher.launchPromoIfNeeded(
                        mContext, mProfile, mFullscreenSigninLauncherMock, CURRENT_MAJOR_VERSION));

        verify(mFullscreenSigninLauncherMock, never())
                .createFullscreenSigninIntent(any(), any(), any(), anyInt());
        Assert.assertEquals(
                mTimeInPast, mPrefManager.getSigninPromoLastShownTimeWithRandomOffset());
        Assert.assertEquals(2, mPrefManager.getSigninPromoLastAccountEmails().size());
    }

    /**
     * Tests that the upgrade promo doesn't record "promo shown" preferences when the related
     * sign-in flow fails to launch, as the user will not see any UI in this case. The failure can
     * occur (a null intent is returned by SigninAndHistorySyncActivityLauncher) due to multiple
     * reasons: e.g. sign-in is disabled, the user is signed-in but can't opt-in to history sync, or
     * the user is signed-in but declined history sync too recently. See {@link
     * SigninAndHistorySyncActivityLauncherImpl#canStartSigninAndHistorySyncOrShowError}
     */
    @Test
    @EnableFeatures({
        ChromeFeatureList.USER_EDUCATION_FRAMEWORK,
        ChromeFeatureList.USER_EDUCATION_INTERRUPTIVE_COOLDOWN_GROUP
    })
    public void testSigninFlowFailsToLaunch() {
        TrackerFactory.setTrackerForTests(mTrackerMock);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mPrefManager.setSigninPromoLastShownTimeWithRandomOffset(mTimeInPast);
        when(mFullscreenSigninLauncherMock.createFullscreenSigninIntent(
                        eq(mContext),
                        eq(mProfile),
                        any(),
                        eq(SigninAccessPoint.FULLSCREEN_SIGNIN_PROMO)))
                .thenReturn(null);

        Assert.assertFalse(
                FullscreenSigninPromoLauncher.launchPromoIfNeeded(
                        mContext, mProfile, mFullscreenSigninLauncherMock, CURRENT_MAJOR_VERSION));

        verify(mTrackerMock, never()).shouldTriggerHelpUi(any(), any(FeatureProperties.class));
        verify(mContext, never()).startActivity(any());
        Assert.assertEquals(
                mTimeInPast, mPrefManager.getSigninPromoLastShownTimeWithRandomOffset());
        Assert.assertEquals(null, mPrefManager.getSigninPromoLastAccountEmails());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.USER_EDUCATION_INTERRUPTIVE_COOLDOWN_GROUP)
    @DisableFeatures(ChromeFeatureList.USER_EDUCATION_FRAMEWORK)
    public void testCooldownGroupEnabled_FrameworkDisabledShouldLaunchPromoWithoutTracker() {
        TrackerFactory.setTrackerForTests(mTrackerMock);
        mAccountManagerTestRule.addAccount(TestAccounts.AADC_ADULT_ACCOUNT);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT2);
        FullscreenSigninAndHistorySyncConfig expectedConfig =
                FullscreenSigninAndHistorySyncConfig.builder(
                                "string", "string", "string", "string", "string")
                        .shouldCallTrackerDismissed(false)
                        .build();
        when(mFullscreenSigninLauncherMock.createFullscreenSigninIntent(
                        eq(mContext),
                        eq(mProfile),
                        eq(expectedConfig),
                        eq(SigninAccessPoint.FULLSCREEN_SIGNIN_PROMO)))
                .thenReturn(mSigninIntent);
        mPrefManager.setSigninPromoLastShownTimeWithRandomOffset(mTimeInPast);
        mPrefManager.setSigninPromoLastAccountEmails(Set.of(TestAccounts.ACCOUNT1.getEmail()));

        Assert.assertTrue(
                FullscreenSigninPromoLauncher.launchPromoIfNeeded(
                        mContext, mProfile, mFullscreenSigninLauncherMock, CURRENT_MAJOR_VERSION));

        verify(mTrackerMock, never()).shouldTriggerHelpUi(any(), any(FeatureProperties.class));
        verify(mContext).startActivity(mSigninIntent);
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.USER_EDUCATION_FRAMEWORK,
        ChromeFeatureList.USER_EDUCATION_INTERRUPTIVE_COOLDOWN_GROUP
    })
    public void testCooldownGroupEnabledAndAllowedShouldLaunchPromo() {
        TrackerFactory.setTrackerForTests(mTrackerMock);
        mAccountManagerTestRule.addAccount(TestAccounts.AADC_ADULT_ACCOUNT);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT2);
        FullscreenSigninAndHistorySyncConfig expectedConfig =
                FullscreenSigninAndHistorySyncConfig.builder(
                                "string", "string", "string", "string", "string")
                        .shouldCallTrackerDismissed(true)
                        .build();
        when(mFullscreenSigninLauncherMock.createFullscreenSigninIntent(
                        eq(mContext),
                        eq(mProfile),
                        eq(expectedConfig),
                        eq(SigninAccessPoint.FULLSCREEN_SIGNIN_PROMO)))
                .thenReturn(mSigninIntent);
        mPrefManager.setSigninPromoLastShownTimeWithRandomOffset(mTimeInPast);
        mPrefManager.setSigninPromoLastAccountEmails(Set.of(TestAccounts.ACCOUNT1.getEmail()));
        FeatureProperties expectedProps = new FeatureProperties(UiFormat.FRE);
        when(mTrackerMock.shouldTriggerHelpUi(
                        eq(FeatureConstants.FULLSCREEN_SIGNIN_PROMO_FEATURE), eq(expectedProps)))
                .thenReturn(true);

        Assert.assertTrue(
                FullscreenSigninPromoLauncher.launchPromoIfNeeded(
                        mContext, mProfile, mFullscreenSigninLauncherMock, CURRENT_MAJOR_VERSION));

        verify(mTrackerMock)
                .shouldTriggerHelpUi(
                        FeatureConstants.FULLSCREEN_SIGNIN_PROMO_FEATURE, expectedProps);
        verify(mContext).startActivity(mSigninIntent);
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.USER_EDUCATION_FRAMEWORK,
        ChromeFeatureList.USER_EDUCATION_INTERRUPTIVE_COOLDOWN_GROUP
    })
    public void testCooldownGroupEnabledAndBlockedShouldNotLaunchPromo() {
        TrackerFactory.setTrackerForTests(mTrackerMock);
        mAccountManagerTestRule.addAccount(TestAccounts.AADC_ADULT_ACCOUNT);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT2);
        when(mFullscreenSigninLauncherMock.createFullscreenSigninIntent(
                        eq(mContext),
                        eq(mProfile),
                        any(),
                        eq(SigninAccessPoint.FULLSCREEN_SIGNIN_PROMO)))
                .thenReturn(mSigninIntent);
        mPrefManager.setSigninPromoLastShownTimeWithRandomOffset(mTimeInPast);
        mPrefManager.setSigninPromoLastAccountEmails(Set.of(TestAccounts.ACCOUNT1.getEmail()));
        when(mTrackerMock.shouldTriggerHelpUi(
                        eq(FeatureConstants.FULLSCREEN_SIGNIN_PROMO_FEATURE),
                        any(FeatureProperties.class)))
                .thenReturn(false);

        Assert.assertFalse(
                FullscreenSigninPromoLauncher.launchPromoIfNeeded(
                        mContext, mProfile, mFullscreenSigninLauncherMock, CURRENT_MAJOR_VERSION));

        verify(mContext, never()).startActivity(any());
        Assert.assertEquals(
                mTimeInPast, mPrefManager.getSigninPromoLastShownTimeWithRandomOffset());
    }

    private void assertSigninPromoRandomTimeOffsetInRange() {
        long nextShowTime = mPrefManager.getSigninPromoLastShownTimeWithRandomOffset();
        long lo = TimeUtils.currentTimeMillis() - TimeUnit.DAYS.toMillis(13);
        long hi = TimeUtils.currentTimeMillis();
        Assert.assertTrue(nextShowTime >= lo && nextShowTime <= hi);
    }
}
