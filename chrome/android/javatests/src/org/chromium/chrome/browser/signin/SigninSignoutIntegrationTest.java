// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.signin;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.action.ViewActions.click;
import static androidx.test.espresso.contrib.RecyclerViewActions.scrollTo;
import static androidx.test.espresso.matcher.ViewMatchers.hasDescendant;
import static androidx.test.espresso.matcher.ViewMatchers.isDescendantOfA;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withParent;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.hamcrest.core.AllOf.allOf;
import static org.junit.Assert.assertFalse;
import static org.mockito.Mockito.atLeast;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;

import androidx.test.filters.LargeTest;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.RuleChain;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.settings.MainSettings;
import org.chromium.chrome.browser.settings.SettingsTestRule;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.signin.services.SigninMetricsUtils;
import org.chromium.chrome.browser.signin.services.SigninMetricsUtilsJni;
import org.chromium.chrome.browser.sync.settings.AccountManagementFragment;
import org.chromium.chrome.browser.ui.signin.history_sync.HistorySyncHelper;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.util.browser.signin.SigninTestRule;
import org.chromium.components.externalauth.ExternalAuthUtils;
import org.chromium.components.signin.base.CoreAccountInfo;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.components.signin.test.util.TestAccounts;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.test.util.MockitoHelper;

/** Test the lifecycle of sign-in and sign-out. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
public class SigninSignoutIntegrationTest {
    @Rule
    public final SettingsTestRule<AccountManagementFragment> mSettingsActivityTestRule =
            new SettingsTestRule<>(AccountManagementFragment.class);

    private final SettingsTestRule<MainSettings> mMainSettingsActivityTestRule =
            new SettingsTestRule<>(MainSettings.class);

    private final FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    private final SigninTestRule mSigninTestRule = SigninTestRule.createWithCleanups();

    // Mock sign-in environment needs to be destroyed after ChromeActivity in case there are
    // observers registered in the AccountManagerFacade mock.
    @Rule
    public final RuleChain mRuleChain =
            RuleChain.outerRule(mSigninTestRule)
                    .around(mActivityTestRule)
                    .around(mMainSettingsActivityTestRule);

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private ExternalAuthUtils mExternalAuthUtilsMock;

    @Mock private SigninMetricsUtils.Natives mSigninMetricsUtilsNativeMock;

    @Mock private SigninManager.SignInStateObserver mSignInStateObserverMock;

    @Mock private HistorySyncHelper mHistorySyncHelper;

    private SigninManager mSigninManager;

    @Before
    public void setUp() {
        SigninMetricsUtilsJni.setInstanceForTesting(mSigninMetricsUtilsNativeMock);
        mActivityTestRule.startOnBlankPage();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mSigninManager =
                            IdentityServicesProvider.get()
                                    .getSigninManager(mActivityTestRule.getProfile(false));
                    mSigninManager.addSignInStateObserver(mSignInStateObserverMock);
                });
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> mSigninManager.removeSignInStateObserver(mSignInStateObserverMock));
    }

    @Test
    @LargeTest
    @DisableIf.Device(DeviceFormFactor.AUTOMOTIVE) // crbug.com/572800472
    public void testSignIn() {
        var signinHistogram =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.SignIn.Completed", SigninAccessPoint.SETTINGS);
        ExternalAuthUtils.setInstanceForTesting(mExternalAuthUtilsMock);
        HistorySyncHelper.setInstanceForTesting(mHistorySyncHelper);
        doReturn(false).when(mHistorySyncHelper).shouldDisplayHistorySync();
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        mMainSettingsActivityTestRule.startSettingsActivity();

        onView(allOf(withId(R.id.recycler_view), isDescendantOfA(withId(R.id.preferences_header))))
                .perform(scrollTo(hasDescendant(withText(R.string.signin_settings_title))));
        onView(withText(R.string.signin_settings_title)).perform(click());
        onView(
                        allOf(
                                withId(R.id.account_picker_continue_as_button),
                                withParent(withId(R.id.account_picker_state_collapsed))))
                .perform(click());

        CriteriaHelper.pollUiThread(() -> mSigninManager.getIdentityManager().hasPrimaryAccount());
        verify(mSignInStateObserverMock).onSignedIn();
        verify(mSignInStateObserverMock, never()).onSignedOut();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertEquals(
                            TestAccounts.ACCOUNT1,
                            mSigninManager.getIdentityManager().getPrimaryAccountInfo());
                    Assert.assertTrue(
                            mSigninManager.getIdentityManager().isClearPrimaryAccountAllowed());
                    assertFalse(mSigninManager.isSigninAllowed());
                });
        // Notified once when sign-in starts and once when it finishes. The UI thread block above
        // drains both UI_DEFAULT notification tasks.
        verify(mSignInStateObserverMock, times(2)).onSignInAllowedChanged();
        signinHistogram.assertExpected(
                "Signin should be recorded with the settings page as the access point.");
    }

    @Test
    @LargeTest
    public void testSignInNonDisplayableAccountEmail() {
        mSigninTestRule.addAccount(TestAccounts.CHILD_ACCOUNT_NON_DISPLAYABLE_EMAIL);

        // The child account will be automatically signed in.
        CriteriaHelper.pollUiThread(() -> mSigninManager.getIdentityManager().hasPrimaryAccount());
        // Drain the UI_DEFAULT tasks posted by notifySignInAllowedChanged().
        ThreadUtils.runOnUiThreadBlocking(() -> {});
        verify(mSignInStateObserverMock).onSignedIn();
        // At least twice for sign-in start/finish; supervised user pref store activation may also
        // notify for SIGNIN_ALLOWED.
        verify(mSignInStateObserverMock, atLeast(2)).onSignInAllowedChanged();
    }

    @Test
    @LargeTest
    public void testSignOut() {
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);
        mSettingsActivityTestRule.startSettingsActivity();
        onView(withText(R.string.sign_out)).perform(click());
        assertSignedOut();
        MockitoHelper.waitForEvent(mSignInStateObserverMock).onSignedOut();
    }

    @Test
    @LargeTest
    public void testChildAccountSignIn() {
        mSigninTestRule.addChildTestAccountThenWaitForSignin();
        CriteriaHelper.pollUiThread(() -> mSigninManager.getIdentityManager().hasPrimaryAccount());
        // Drain the UI_DEFAULT tasks posted by notifySignInAllowedChanged().
        ThreadUtils.runOnUiThreadBlocking(() -> {});

        verify(mSignInStateObserverMock).onSignedIn();
        verify(mSignInStateObserverMock, never()).onSignedOut();
        // At least twice for sign-in start/finish; supervised user pref store activation may also
        // notify for SIGNIN_ALLOWED.
        verify(mSignInStateObserverMock, atLeast(2)).onSignInAllowedChanged();
    }

    @Test
    @LargeTest
    public void testSecondaryAccountRemovedOnChildAccountSignIn() {
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);

        try (var _ = mSigninTestRule.blockGetAccountsUpdateAndPopulateCache()) {
            // Remove TestAccounts.ACCOUNT1 from the device so that its still signed in.
            mSigninTestRule.removeAccount(TestAccounts.ACCOUNT1.getId());

            // The supervised account must be added as the first account in the account list for
            // supervision to be enforced
            mSigninTestRule.addAccount(TestAccounts.CHILD_ACCOUNT);
            mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        }

        // SigninChecker should kick in and switch the primary account to the supervised account.
        CriteriaHelper.pollUiThread(
                () -> {
                    CoreAccountInfo account = mSigninTestRule.getPrimaryAccount();
                    return account != null
                            && TestAccounts.CHILD_ACCOUNT.getId().equals(account.getId());
                });
    }

    private void assertSignedOut() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertFalse(
                            "Account should be signed out!",
                            mSigninManager.getIdentityManager().hasPrimaryAccount());
                });
    }
}
