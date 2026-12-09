// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.signin.services;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.when;

import androidx.test.filters.MediumTest;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TestRule;
import org.junit.runner.RunWith;
import org.junit.runners.model.Statement;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.FeatureOverrides;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.params.ParameterAnnotations.ClassParameter;
import org.chromium.base.test.params.ParameterAnnotations.UseRunnerDelegate;
import org.chromium.base.test.params.ParameterSet;
import org.chromium.base.test.params.ParameterizedRunner;
import org.chromium.base.test.transit.TrafficControl;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.EnableLeakChecks;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.RequiresRestart;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.test.ChromeJUnit4RunnerDelegate;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.util.browser.signin.SigninTestRule;
import org.chromium.components.externalauth.ExternalAuthUtils;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.signin.base.AccountInfo;
import org.chromium.components.signin.metrics.SignoutReason;
import org.chromium.components.signin.test.util.FakeAccountManagerFacade;
import org.chromium.components.signin.test.util.TestAccounts;
import org.chromium.components.user_prefs.UserPrefs;

import java.util.Arrays;
import java.util.List;

/**
 * This class tests the sign-in checks done at Chrome start-up or when accounts change on device.
 *
 * <p>TODO(crbug.com/493130564): After MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2 launch: use
 * ChromeJUnit4ClassRunner, replace @DoNotBatch with @Batch(Batch.PER_CLASS), and remove the class
 * parameters, constructor, and setUp().
 */
@RunWith(ParameterizedRunner.class)
@UseRunnerDelegate(ChromeJUnit4RunnerDelegate.class)
@DoNotBatch(
        reason =
                "TODO(crbug.com/493130564): Restore @Batch(Batch.PER_CLASS) after"
                        + " MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2 launch. SigninChecker"
                        + " picks the source of accounts once, when the Profile is created.")
@EnableLeakChecks
public class SigninCheckerTest {
    @ClassParameter
    private static final List<ParameterSet> sClassParameters =
            Arrays.asList(
                    new ParameterSet().value(false).name("withAccountManagerFacadeSource"),
                    new ParameterSet().value(true).name("withIdentityManagerSource"));

    private final boolean mIsIdentityManagerSourceOfAccounts;

    public SigninCheckerTest(boolean isIdentityManagerSourceOfAccounts) {
        mIsIdentityManagerSourceOfAccounts = isIdentityManagerSourceOfAccounts;
    }

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    private final SigninTestRule mSigninTestRule = SigninTestRule.createWithCleanups();

    // For @RequiresRestart tests (which run in an isolated process invocation outside the
    // PER_CLASS batch), skip SigninTestRule.tearDownRule() so cleanUpAccountsAndSignOut() does not
    // remove the account's refresh token and destroy the pending native AccountManagedStatusFinder
    // before LeakCanaryChecker.onAfterTestClass() inspects the heap.
    @Rule(order = 0)
    public final TestRule mSigninTestRuleWrapper =
            (base, description) -> {
                if (description.getAnnotation(RequiresRestart.class) != null) {
                    return new Statement() {
                        @Override
                        public void evaluate() throws Throwable {
                            mSigninTestRule.setUpRule();
                            base.evaluate();
                        }
                    };
                }
                return mSigninTestRule.apply(base, description);
            };

    @Rule(order = 1)
    public final FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Mock private ExternalAuthUtils mExternalAuthUtilsMock;

    @Before
    public void setUp() {
        FeatureOverrides.overrideFlag(
                SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2,
                mIsIdentityManagerSourceOfAccounts);
    }

    @Test
    @MediumTest
    @RequiresRestart("Must add the child account before Chrome and SigninChecker start")
    public void signinWhenChildAccountIsAlreadyOnDeviceOnStartup() {
        mSigninTestRule.addAccount(TestAccounts.CHILD_ACCOUNT);
        mActivityTestRule.startOnBlankPage();

        CriteriaHelper.pollUiThread(
                () -> TestAccounts.CHILD_ACCOUNT.equals(mSigninTestRule.getPrimaryAccount()));
        Assert.assertEquals(2, getNumOfChildAccountChecksDone());
    }

    @Test
    @MediumTest
    public void signinWhenChildAccountIsTheOnlyAccount() {
        startMainActivityAndResetCounter();
        mSigninTestRule.addAccount(TestAccounts.CHILD_ACCOUNT);

        CriteriaHelper.pollUiThread(
                () -> {
                    return TestAccounts.CHILD_ACCOUNT.equals(mSigninTestRule.getPrimaryAccount());
                });
        Assert.assertEquals(2, getNumOfChildAccountChecksDone());
    }

    @Test
    @MediumTest
    public void noSigninWhenChildAccountIsTheOnlyAccountButSigninIsNotAllowed() {
        startMainActivityAndResetCounter();
        UserActionTester actionTester = new UserActionTester();
        when(mExternalAuthUtilsMock.isGooglePlayServicesMissing(any())).thenReturn(true);
        ExternalAuthUtils.setInstanceForTesting(mExternalAuthUtilsMock);

        mSigninTestRule.addAccount(TestAccounts.CHILD_ACCOUNT);

        Assert.assertEquals(1, getNumOfChildAccountChecksDone());
        Assert.assertNull(mSigninTestRule.getPrimaryAccount());
        Assert.assertFalse(
                actionTester.getActions().contains("Signin_Signin_WipeDataOnChildAccountSignin2"));
    }

    @Test
    @MediumTest
    public void noSigninWhenChildAccountIsTheSecondaryAccount() {
        startMainActivityAndResetCounter();
        // If a child account co-exists with another account on the device, then the child account
        // must be the first device (this is enforced by the Kids Module).  The behaviour in this
        // test case therefore is not currently hittable on a real device; however it is included
        // here for completeness.
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        mSigninTestRule.addAccount(TestAccounts.CHILD_ACCOUNT);
        UserActionTester actionTester = new UserActionTester();

        Assert.assertEquals(2, getNumOfChildAccountChecksDone());
        Assert.assertNull(mSigninTestRule.getPrimaryAccount());
        Assert.assertFalse(
                actionTester.getActions().contains("Signin_Signin_WipeDataOnChildAccountSignin2"));
    }

    @Test
    @MediumTest
    public void signinWhenChildAccountIsFirstAccount() {
        startMainActivityAndResetCounter();
        mSigninTestRule.addAccount(TestAccounts.CHILD_ACCOUNT);
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);

        CriteriaHelper.pollUiThread(
                () -> {
                    return TestAccounts.CHILD_ACCOUNT.equals(mSigninTestRule.getPrimaryAccount());
                });

        // The check should be done twice at account addition and once during force sign-in.
        Assert.assertEquals(3, getNumOfChildAccountChecksDone());
    }

    @Test
    @MediumTest
    @RequiresRestart("Leaves AccountManagedStatusFinder pending until after-class LeakCanary runs")
    @EnableFeatures({ChromeFeatureList.VERIFY_STARTUP_SIGNIN_STATE})
    public void startupSigninStateCheckDoesNotLeakActivityWhenPending() {
        startMainActivityAndResetCounter();
        mActivityTestRule.closeAllWindowsAndDeleteInstanceAndTabState();
        TrafficControl.hopOffPublicTransit();
        AccountInfo pendingManagedAccount =
                new AccountInfo.Builder(
                                "user@example.com",
                                FakeAccountManagerFacade.toGaiaId("user@example.com"))
                        .build();
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        IdentityServicesProvider.get()
                                .getSigninManager(ProfileManager.getLastUsedRegularProfile())
                                .setUserAcceptedAccountManagement(true));
        mSigninTestRule.addAccountThenSignin(pendingManagedAccount);
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        IdentityServicesProvider.get()
                                .getSigninManager(ProfileManager.getLastUsedRegularProfile())
                                .setUserAcceptedAccountManagement(false));
        mActivityTestRule.startOnBlankPage();
    }

    @Test
    @MediumTest
    public void signOutWhenSigninAllowedBecomesFalse() throws Exception {
        startMainActivityAndResetCounter();
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.SignOut.Completed", SignoutReason.PREF_CHANGED);

        try {
            ThreadUtils.runOnUiThreadBlocking(
                    () ->
                            UserPrefs.get(mActivityTestRule.getProfile(false))
                                    .setBoolean(Pref.SIGNIN_ALLOWED, false));

            CriteriaHelper.pollUiThread(() -> mSigninTestRule.getPrimaryAccount() == null);
            waitForPendingSigninOperations();
            histogramWatcher.assertExpected();
        } finally {
            ThreadUtils.runOnUiThreadBlocking(
                    () ->
                            UserPrefs.get(mActivityTestRule.getProfile(false))
                                    .setBoolean(Pref.SIGNIN_ALLOWED, true));
        }
    }

    @Test
    @MediumTest
    @DisableFeatures(SigninFeatures.SIGN_OUT_WHEN_SIGNIN_NOT_ALLOWED)
    public void signOutOnStartupWhenSigninNotAllowed() throws Exception {
        startMainActivityAndResetCounter();
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.SignOut.Completed",
                        SignoutReason.SIGNIN_NOT_ALLOWED_ON_PROFILE_INIT);

        SigninChecker startupChecker = null;
        try {
            ThreadUtils.runOnUiThreadBlocking(
                    () ->
                            UserPrefs.get(mActivityTestRule.getProfile(false))
                                    .setBoolean(Pref.SIGNIN_ALLOWED, false));
            waitForPendingSigninOperations();
            Assert.assertEquals(TestAccounts.ACCOUNT1, mSigninTestRule.getPrimaryAccount());

            FeatureOverrides.enable(SigninFeatures.SIGN_OUT_WHEN_SIGNIN_NOT_ALLOWED);
            startupChecker =
                    ThreadUtils.runOnUiThreadBlocking(
                            () -> {
                                Profile profile = mActivityTestRule.getProfile(false);
                                SigninManager signinManager =
                                        IdentityServicesProvider.get().getSigninManager(profile);
                                return new SigninChecker(signinManager, UserPrefs.get(profile));
                            });

            CriteriaHelper.pollUiThread(() -> mSigninTestRule.getPrimaryAccount() == null);
            waitForPendingSigninOperations();
            histogramWatcher.assertExpected();
        } finally {
            SigninChecker checkerToDestroy = startupChecker;
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        if (checkerToDestroy != null) {
                            checkerToDestroy.destroy();
                        }
                        UserPrefs.get(mActivityTestRule.getProfile(false))
                                .setBoolean(Pref.SIGNIN_ALLOWED, true);
                    });
        }
    }

    @Test
    @MediumTest
    @DisableFeatures(SigninFeatures.SIGN_OUT_WHEN_SIGNIN_NOT_ALLOWED)
    public void noSignOutWhenKillSwitchDisabled() throws Exception {
        startMainActivityAndResetCounter();
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);

        try {
            ThreadUtils.runOnUiThreadBlocking(
                    () ->
                            UserPrefs.get(mActivityTestRule.getProfile(false))
                                    .setBoolean(Pref.SIGNIN_ALLOWED, false));
            waitForPendingSigninOperations();

            Assert.assertEquals(TestAccounts.ACCOUNT1, mSigninTestRule.getPrimaryAccount());
        } finally {
            ThreadUtils.runOnUiThreadBlocking(
                    () ->
                            UserPrefs.get(mActivityTestRule.getProfile(false))
                                    .setBoolean(Pref.SIGNIN_ALLOWED, true));
        }
    }

    @Test
    @MediumTest
    public void noSignOutWhenSigninAllowedRevertsToTrueBeforeTaskRuns() throws Exception {
        startMainActivityAndResetCounter();
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PrefService prefService = UserPrefs.get(mActivityTestRule.getProfile(false));
                    prefService.setBoolean(Pref.SIGNIN_ALLOWED, false);
                    prefService.setBoolean(Pref.SIGNIN_ALLOWED, true);
                });
        waitForPendingSigninOperations();

        Assert.assertEquals(TestAccounts.ACCOUNT1, mSigninTestRule.getPrimaryAccount());
    }

    @Test
    @MediumTest
    @DisableFeatures(SigninFeatures.SIGN_OUT_WHEN_SIGNIN_NOT_ALLOWED)
    public void noSignOutAfterDestroy() throws Exception {
        startMainActivityAndResetCounter();
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);

        try {
            ThreadUtils.runOnUiThreadBlocking(
                    () ->
                            UserPrefs.get(mActivityTestRule.getProfile(false))
                                    .setBoolean(Pref.SIGNIN_ALLOWED, false));
            waitForPendingSigninOperations();

            FeatureOverrides.enable(SigninFeatures.SIGN_OUT_WHEN_SIGNIN_NOT_ALLOWED);
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        Profile profile = mActivityTestRule.getProfile(false);
                        SigninManager signinManager =
                                IdentityServicesProvider.get().getSigninManager(profile);
                        SigninChecker startupChecker =
                                new SigninChecker(signinManager, UserPrefs.get(profile));
                        startupChecker.destroy();
                    });
            waitForPendingSigninOperations();

            Assert.assertEquals(TestAccounts.ACCOUNT1, mSigninTestRule.getPrimaryAccount());
        } finally {
            ThreadUtils.runOnUiThreadBlocking(
                    () ->
                            UserPrefs.get(mActivityTestRule.getProfile(false))
                                    .setBoolean(Pref.SIGNIN_ALLOWED, true));
        }
    }

    private void startMainActivityAndResetCounter() {
        mActivityTestRule.startOnBlankPage();
        ThreadUtils.runOnUiThreadBlocking(() -> getSigninChecker().resetForTesting());
    }

    private void waitForPendingSigninOperations() throws Exception {
        CallbackHelper operationDone = new CallbackHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        IdentityServicesProvider.get()
                                .getSigninManager(mActivityTestRule.getProfile(false))
                                .runAfterOperationInProgress(operationDone::notifyCalled));
        operationDone.waitForOnly();
    }

    private SigninChecker getSigninChecker() {
        SigninManagerImpl signinManager =
                (SigninManagerImpl)
                        IdentityServicesProvider.get()
                                .getSigninManager(mActivityTestRule.getProfile(false));
        assert signinManager != null;
        SigninChecker checker = signinManager.getSigninCheckerForTesting();
        assert checker != null;
        return checker;
    }

    private int getNumOfChildAccountChecksDone() {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> getSigninChecker().getNumOfChildAccountChecksDoneForTests());
    }
}
