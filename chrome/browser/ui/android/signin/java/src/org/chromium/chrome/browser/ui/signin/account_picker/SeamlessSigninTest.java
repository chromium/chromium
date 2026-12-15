// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.signin.account_picker;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.action.ViewActions.swipeDown;
import static androidx.test.espresso.assertion.ViewAssertions.doesNotExist;
import static androidx.test.espresso.intent.Intents.intended;
import static androidx.test.espresso.intent.Intents.intending;
import static androidx.test.espresso.intent.matcher.IntentMatchers.hasAction;
import static androidx.test.espresso.intent.matcher.IntentMatchers.hasExtraWithKey;
import static androidx.test.espresso.intent.matcher.IntentMatchers.hasPackage;
import static androidx.test.espresso.matcher.ViewMatchers.isDescendantOfA;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.hamcrest.Matchers.allOf;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.timeout;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.base.test.transit.MoreViewMatchers.isDescendantOf;
import static org.chromium.base.test.transit.ViewFinder.waitForView;
import static org.chromium.ui.test.util.MockitoHelper.doCallback;
import static org.chromium.ui.test.util.ViewUtils.clickOnClickableSpan;

import android.app.Activity;
import android.app.Instrumentation;
import android.content.Intent;
import android.view.View;

import androidx.annotation.IdRes;
import androidx.browser.customtabs.CustomTabsIntent;
import androidx.test.espresso.Espresso;
import androidx.test.espresso.intent.Intents;
import androidx.test.filters.MediumTest;

import org.hamcrest.Matcher;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.Callback;
import org.chromium.base.FeatureOverrides;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.params.ParameterAnnotations.ClassParameter;
import org.chromium.base.test.params.ParameterAnnotations.UseRunnerDelegate;
import org.chromium.base.test.params.ParameterSet;
import org.chromium.base.test.params.ParameterizedRunner;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.signin.services.AccountPreviewDataService;
import org.chromium.chrome.browser.signin.services.SigninFlowTimestampsLogger.Event;
import org.chromium.chrome.browser.signin.services.SigninFlowTimestampsLogger.FlowVariant;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.signin.services.SigninPreferencesManager;
import org.chromium.chrome.browser.ui.signin.R;
import org.chromium.chrome.test.ChromeJUnit4RunnerDelegate;
import org.chromium.chrome.test.OverrideContextWrapperTestRule;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.util.browser.signin.AccountManagerTestRule;
import org.chromium.chrome.test.util.browser.signin.SigninTestUtil;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.signin.metrics.AccountConsistencyPromoAction;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.components.signin.metrics.SignoutReason;
import org.chromium.components.signin.test.util.FakeIdentityManager;
import org.chromium.components.signin.test.util.TestAccounts;

import java.util.Arrays;
import java.util.List;
import java.util.concurrent.atomic.AtomicReference;

/**
 * Tests for the seamless sign-in coordinator.
 *
 * <p>TODO(crbug.com/493130564): Revert to regular runner after
 * MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2 launch.
 */
@RunWith(ParameterizedRunner.class)
@UseRunnerDelegate(ChromeJUnit4RunnerDelegate.class)
@EnableFeatures(SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS)
@DisableFeatures(ChromeFeatureList.ACCOUNT_PICKER_DIALOG)
@Batch(Batch.PER_CLASS)
public class SeamlessSigninTest {
    @ClassParameter
    private static final List<ParameterSet> sClassParameters =
            Arrays.asList(
                    new ParameterSet().value(false).name("withAccountManagerFacadeSource"),
                    new ParameterSet().value(true).name("withIdentityManagerSource"));

    private static final String TEST_DOMAIN = "test.com";
    private static final String TIMESTAMP_MANAGEMENT_STATUS_LOADED =
            "Signin.SignIn.Timestamps." + FlowVariant.OTHER + "." + Event.MANAGEMENT_STATUS_LOADED;
    private static final String TIMESTAMP_SIGNIN_ABORTED =
            "Signin.SignIn.Timestamps." + FlowVariant.OTHER + "." + Event.SIGNIN_ABORTED;

    @Rule
    public final AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    @Rule
    public final AccountManagerTestRule mAccountManagerTestRule = new AccountManagerTestRule();

    @Rule
    public OverrideContextWrapperTestRule mAutoTestRule = new OverrideContextWrapperTestRule();

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private AccountPickerDelegate mAccountPickerDelegateMock;

    @Mock private SigninManager mSigninManagerMock;
    @Mock private SigninPreferencesManager mSigninPreferencesManagerMock;
    @Mock private AccountPreviewDataService mAccountPreviewDataServiceMock;

    private final FakeIdentityManager mIdentityManager =
            mAccountManagerTestRule.getIdentityManager();
    private final boolean mIsIdentityManagerSourceOfAccounts;
    private final AtomicReference<Boolean> mIsNextSigninSuccessful = new AtomicReference<>(true);

    private BottomSheetController mBottomSheetController;
    private SeamlessSigninCoordinator mCoordinator;
    private SigninTestUtil.CustomDeviceLockActivityLauncher mDeviceLockActivityLauncher;
    private boolean mIsAccountManaged;

    public SeamlessSigninTest(boolean isIdentityManagerSourceOfAccounts) {
        mIsIdentityManagerSourceOfAccounts = isIdentityManagerSourceOfAccounts;
    }

    @Before
    public void setUp() {
        FeatureOverrides.overrideFlag(
                SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2,
                mIsIdentityManagerSourceOfAccounts);
        mActivityTestRule.startOnBlankPage();
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mAutoTestRule.setIsAutomotive(false);

        doCallback(
                        /* index= */ 2,
                        (SigninManager.SignInCallback callback) -> {
                            Boolean result = mIsNextSigninSuccessful.get();
                            if (result == null) {
                                return;
                            } else if (result) {
                                callback.onSignInComplete();
                            } else {
                                callback.onSignInAborted();
                            }
                        })
                .when(mSigninManagerMock)
                .signin(eq(TestAccounts.ACCOUNT1), anyInt(), any());
        doCallback(
                        /* index= */ 1,
                        (Callback<Boolean> callback) -> callback.onResult(mIsAccountManaged))
                .when(mSigninManagerMock)
                .isAccountManaged(eq(TestAccounts.ACCOUNT1), any());
        when(mSigninManagerMock.extractDomainName(TestAccounts.ACCOUNT1.getEmail()))
                .thenReturn(TEST_DOMAIN);

        // TODO(crbug.com/469772349): Use real implementation instead of stubbing
        // AccountPickerDelegate.
        when(mAccountPickerDelegateMock.getSigninFlowVariant()).thenReturn(FlowVariant.OTHER);
        doCallback(
                        /* index= */ 1,
                        (Callback<Integer> callback) ->
                                callback.onResult(PostSigninOperationResult.SUCCESS))
                .when(mAccountPickerDelegateMock)
                .runPostSigninAction(eq(TestAccounts.ACCOUNT1), any());

        mBottomSheetController =
                mActivityTestRule
                        .getActivity()
                        .getRootUiCoordinatorForTesting()
                        .getBottomSheetController();
    }

    @After
    public void tearDown() {
        if (mCoordinator != null) {
            ThreadUtils.runOnUiThreadBlocking(() -> mCoordinator.destroy());
        }
    }

    @Test
    @MediumTest
    public void testDefaultAccountSuccessfulSignIn_neverOpensBottomSheet() {
        var accountConsistencyHistogram =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Signin.AccountConsistencyPromoAction",
                                AccountConsistencyPromoAction.SIGNED_IN_WITH_DEFAULT_ACCOUNT)
                        .expectAnyRecord(TIMESTAMP_MANAGEMENT_STATUS_LOADED)
                        .expectNoRecords(TIMESTAMP_SIGNIN_ABORTED)
                        .build();
        mIsAccountManaged = false;
        createCoordinatorAndLaunchSigninFlow();

        // Sign-in should be triggered immediately. Initial UI state never initializes the view nor
        // shows the bottom sheet.
        verifySignInCompleted();
        assertBottomSheetNeverShown();
        accountConsistencyHistogram.assertExpected();
    }

    @Test
    @MediumTest
    public void testManagedAccountSuccessfulSignIn() {
        var accountConsistencyHistogram =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Signin.AccountConsistencyPromoAction",
                                AccountConsistencyPromoAction.SHOWN,
                                AccountConsistencyPromoAction.CONFIRM_MANAGEMENT_SHOWN,
                                AccountConsistencyPromoAction.CONFIRM_MANAGEMENT_ACCEPTED,
                                AccountConsistencyPromoAction.SIGNED_IN_WITH_DEFAULT_ACCOUNT)
                        .expectAnyRecord(TIMESTAMP_MANAGEMENT_STATUS_LOADED)
                        .expectNoRecords(TIMESTAMP_SIGNIN_ABORTED)
                        .build();
        mIsAccountManaged = true;
        createCoordinatorAndLaunchSigninFlow();

        waitForManagementNoticeSheet();
        clickContinueButtonManagementNotice();

        verifySignInCompleted();
        accountConsistencyHistogram.assertExpected();
    }

    @Test
    @MediumTest
    public void testManagedAccountSuccessfulSignIn_showsLoadingSpinner() {
        mIsAccountManaged = true;
        createCoordinatorAndLaunchSigninFlow();

        waitForManagementNoticeSheet();
        emulateLongSignin();
        clickContinueButtonManagementNotice();

        // The spinner (progress screen) should be shown while sign-in happens.
        waitForSignInInProgressSheet();
    }

    @Test
    @MediumTest
    public void testManagedAccount_clicksBackButton_dismissesBottomSheet() {
        var accountConsistencyHistogram =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Signin.AccountConsistencyPromoAction",
                                AccountConsistencyPromoAction.SHOWN,
                                AccountConsistencyPromoAction.CONFIRM_MANAGEMENT_SHOWN,
                                AccountConsistencyPromoAction.DISMISSED_BACK)
                        .expectAnyRecord(TIMESTAMP_MANAGEMENT_STATUS_LOADED)
                        .expectNoRecords(TIMESTAMP_SIGNIN_ABORTED)
                        .build();
        mIsAccountManaged = true;
        createCoordinatorAndLaunchSigninFlow();

        waitForManagementNoticeSheet();
        Espresso.pressBack();

        CriteriaHelper.pollUiThread(() -> !mBottomSheetController.isSheetOpen());
        verifySignInNeverStarted();
        verify(mAccountPickerDelegateMock).onSignInCancel();
        accountConsistencyHistogram.assertExpected();
    }

    @Test
    @MediumTest
    public void testManagedAccount_clicksCancelButton_dismissesBottomSheet() {
        var accountConsistencyHistogram =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Signin.AccountConsistencyPromoAction",
                                AccountConsistencyPromoAction.SHOWN,
                                AccountConsistencyPromoAction.CONFIRM_MANAGEMENT_SHOWN,
                                AccountConsistencyPromoAction.DISMISSED_BUTTON)
                        .expectAnyRecord(TIMESTAMP_MANAGEMENT_STATUS_LOADED)
                        .expectNoRecords(TIMESTAMP_SIGNIN_ABORTED)
                        .build();
        mIsAccountManaged = true;
        createCoordinatorAndLaunchSigninFlow();

        waitForManagementNoticeSheet();
        clickCancelButtonManagementNotice();

        CriteriaHelper.pollUiThread(() -> !mBottomSheetController.isSheetOpen());
        verifySignInNeverStarted();
        verify(mAccountPickerDelegateMock).onSignInCancel();
        accountConsistencyHistogram.assertExpected();
    }

    @Test
    @MediumTest
    public void testManagedAccount_swipeDown_dismissesBottomSheet() {
        var accountConsistencyHistogram =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Signin.AccountConsistencyPromoAction",
                                AccountConsistencyPromoAction.SHOWN,
                                AccountConsistencyPromoAction.CONFIRM_MANAGEMENT_SHOWN,
                                AccountConsistencyPromoAction.DISMISSED_SWIPE_DOWN)
                        .expectAnyRecord(TIMESTAMP_MANAGEMENT_STATUS_LOADED)
                        .expectNoRecords(TIMESTAMP_SIGNIN_ABORTED)
                        .build();
        mIsAccountManaged = true;
        createCoordinatorAndLaunchSigninFlow();
        waitForManagementNoticeSheet();

        waitForView(withId(R.id.account_picker_state_confirm_management))
                .performViewAction(swipeDown());

        CriteriaHelper.pollUiThread(() -> !mBottomSheetController.isSheetOpen());
        verifySignInNeverStarted();
        verify(mAccountPickerDelegateMock).onSignInCancel();
        accountConsistencyHistogram.assertExpected();
    }

    @Test
    @MediumTest
    public void testManagedAccount_signInByAnotherFlow_dismissesBottomSheet() {
        var accountConsistencyHistogram =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Signin.AccountConsistencyPromoAction",
                                AccountConsistencyPromoAction.SHOWN,
                                AccountConsistencyPromoAction.CONFIRM_MANAGEMENT_SHOWN)
                        .build();
        mIsAccountManaged = true;
        createCoordinatorAndLaunchSigninFlow();
        waitForManagementNoticeSheet();

        mIdentityManager.setPrimaryAccount(TestAccounts.ACCOUNT1);

        CriteriaHelper.pollUiThread(() -> !mBottomSheetController.isSheetOpen());
        verifySignInNeverStarted();
        verify(mSigninManagerMock, never()).signOut(anyInt());
        verify(mAccountPickerDelegateMock).onSignInCancel();
        accountConsistencyHistogram.assertExpected();
    }

    @Test
    @MediumTest
    public void testAutomotiveDevice_signInDefaultAccount() {
        var accountConsistencyHistogram =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Signin.AccountConsistencyPromoAction",
                                AccountConsistencyPromoAction.SIGNED_IN_WITH_DEFAULT_ACCOUNT)
                        .expectAnyRecord(TIMESTAMP_MANAGEMENT_STATUS_LOADED)
                        .expectNoRecords(TIMESTAMP_SIGNIN_ABORTED)
                        .build();
        mAutoTestRule.setIsAutomotive(true);
        createCoordinatorAndLaunchSigninFlow();

        SigninTestUtil.completeDeviceLockIfOnAutomotive(mDeviceLockActivityLauncher);

        verifySignInCompleted();
        assertBottomSheetNeverShown();
        accountConsistencyHistogram.assertExpected();
    }

    @Test
    @MediumTest
    public void testAutomotiveDevice_deviceLockCancelled() {
        var accountConsistencyHistogram =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Signin.AccountConsistencyPromoAction")
                        .build();
        mAutoTestRule.setIsAutomotive(true);
        createCoordinatorAndLaunchSigninFlow();
        SigninTestUtil.completeDeviceLock(
                mDeviceLockActivityLauncher,
                /** deviceLockCreated= */
                false);

        verifySignInNeverStarted();
        assertBottomSheetNeverShown();
        verify(mAccountPickerDelegateMock).onSignInCancel();
        accountConsistencyHistogram.assertExpected();
    }

    @Test
    @MediumTest
    public void testAutomotiveDevice_signInManagedAccount() {
        var accountConsistencyHistogram =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Signin.AccountConsistencyPromoAction",
                                AccountConsistencyPromoAction.SHOWN,
                                AccountConsistencyPromoAction.CONFIRM_MANAGEMENT_SHOWN,
                                AccountConsistencyPromoAction.CONFIRM_MANAGEMENT_ACCEPTED,
                                AccountConsistencyPromoAction.SIGNED_IN_WITH_DEFAULT_ACCOUNT)
                        .expectAnyRecord(TIMESTAMP_MANAGEMENT_STATUS_LOADED)
                        .expectNoRecords(TIMESTAMP_SIGNIN_ABORTED)
                        .build();
        mIsAccountManaged = true;
        mAutoTestRule.setIsAutomotive(true);
        createCoordinatorAndLaunchSigninFlow();

        SigninTestUtil.completeDeviceLockIfOnAutomotive(mDeviceLockActivityLauncher);
        waitForManagementNoticeSheet();
        clickContinueButtonManagementNotice();

        verifySignInCompleted();
        accountConsistencyHistogram.assertExpected();
    }

    @Test
    @MediumTest
    public void testAutomotiveDevice_signInManagedAccount_showsLoadingSpinner() {
        mIsAccountManaged = true;
        mAutoTestRule.setIsAutomotive(true);
        createCoordinatorAndLaunchSigninFlow();

        SigninTestUtil.completeDeviceLockIfOnAutomotive(mDeviceLockActivityLauncher);
        waitForManagementNoticeSheet();
        emulateLongSignin();
        clickContinueButtonManagementNotice();

        waitForSignInInProgressSheet();
    }

    @Test
    @MediumTest
    public void testSignInDefaultAccount_alreadySignedIn() {
        var accountConsistencyHistogram =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Signin.AccountConsistencyPromoAction",
                                AccountConsistencyPromoAction.SIGNED_IN_WITH_DEFAULT_ACCOUNT)
                        .expectAnyRecord(TIMESTAMP_MANAGEMENT_STATUS_LOADED)
                        .expectNoRecords(TIMESTAMP_SIGNIN_ABORTED)
                        .build();
        mIdentityManager.setPrimaryAccount(TestAccounts.ACCOUNT1);
        createCoordinatorAndLaunchSigninFlow();

        InOrder calledInOrder = inOrder(mAccountPickerDelegateMock, mSigninManagerMock);
        calledInOrder.verify(mSigninManagerMock).signOut(SignoutReason.SIGNIN_RETRIGGERED);
        calledInOrder.verify(mSigninManagerMock).signin(eq(TestAccounts.ACCOUNT1), anyInt(), any());
        accountConsistencyHistogram.assertExpected();
    }

    @Test
    @MediumTest
    public void testFailedSignInDefaultAccount_errorScreenShown() {
        var accountConsistencyHistogram =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Signin.AccountConsistencyPromoAction",
                                AccountConsistencyPromoAction.SHOWN,
                                AccountConsistencyPromoAction.SIGNED_IN_WITH_DEFAULT_ACCOUNT)
                        .expectAnyRecord(TIMESTAMP_MANAGEMENT_STATUS_LOADED)
                        .expectAnyRecord(TIMESTAMP_SIGNIN_ABORTED)
                        .build();
        mIsNextSigninSuccessful.set(false);

        createCoordinatorAndLaunchSigninFlow();

        waitForErrorSheet();
        verifySigninFailed();
        accountConsistencyHistogram.assertExpected();
    }

    @Test
    @MediumTest
    public void testFailedSignInDefaultAccount_errorScreenShown_backButtonDismissesSheet() {
        var accountConsistencyHistogram =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Signin.AccountConsistencyPromoAction",
                                AccountConsistencyPromoAction.SHOWN,
                                AccountConsistencyPromoAction.SIGNED_IN_WITH_DEFAULT_ACCOUNT,
                                AccountConsistencyPromoAction.DISMISSED_BACK)
                        .expectAnyRecord(TIMESTAMP_MANAGEMENT_STATUS_LOADED)
                        .expectAnyRecord(TIMESTAMP_SIGNIN_ABORTED)
                        .build();
        mIsNextSigninSuccessful.set(false);
        createCoordinatorAndLaunchSigninFlow();
        waitForErrorSheet();

        Espresso.pressBack();

        CriteriaHelper.pollUiThread(() -> !mBottomSheetController.isSheetOpen());
        verifySigninFailed();
        verify(mAccountPickerDelegateMock).onSignInCancel();
        accountConsistencyHistogram.assertExpected();
    }

    @Test
    @MediumTest
    @DisabledTest(message = "https://crbug.com/590535524")
    public void testDefaultAccountErrorScreenShown_swipingDownDismissesSheet() {
        var accountConsistencyHistogram =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Signin.AccountConsistencyPromoAction",
                                AccountConsistencyPromoAction.SHOWN,
                                AccountConsistencyPromoAction.SIGNED_IN_WITH_DEFAULT_ACCOUNT,
                                AccountConsistencyPromoAction.DISMISSED_SWIPE_DOWN)
                        .expectAnyRecord(TIMESTAMP_MANAGEMENT_STATUS_LOADED)
                        .expectAnyRecord(TIMESTAMP_SIGNIN_ABORTED)
                        .build();
        mIsNextSigninSuccessful.set(false);
        createCoordinatorAndLaunchSigninFlow();
        waitForErrorSheet();

        waitForView(withId(R.id.account_picker_state_general_error)).performViewAction(swipeDown());

        CriteriaHelper.pollUiThread(() -> !mBottomSheetController.isSheetOpen());
        verifySigninFailed();
        verify(mAccountPickerDelegateMock).onSignInCancel();
        accountConsistencyHistogram.assertExpected();
    }

    @Test
    @MediumTest
    public void testFailedSignInManagedAccount_errorScreenShown() {
        var accountConsistencyHistogram =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Signin.AccountConsistencyPromoAction",
                                AccountConsistencyPromoAction.SHOWN,
                                AccountConsistencyPromoAction.CONFIRM_MANAGEMENT_SHOWN,
                                AccountConsistencyPromoAction.CONFIRM_MANAGEMENT_ACCEPTED,
                                AccountConsistencyPromoAction.SIGNED_IN_WITH_DEFAULT_ACCOUNT)
                        .expectAnyRecord(TIMESTAMP_MANAGEMENT_STATUS_LOADED)
                        .expectAnyRecord(TIMESTAMP_SIGNIN_ABORTED)
                        .build();
        mIsAccountManaged = true;
        mIsNextSigninSuccessful.set(false);
        createCoordinatorAndLaunchSigninFlow();
        waitForManagementNoticeSheet();

        clickContinueButtonManagementNotice();

        waitForErrorSheet();
        verifySigninFailed();
        accountConsistencyHistogram.assertExpected();
    }

    @Test
    @MediumTest
    public void testFailedSignInManagedAccount_errorScreenShown_backButtonDismissesSheet() {
        var accountConsistencyHistogram =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Signin.AccountConsistencyPromoAction",
                                AccountConsistencyPromoAction.SHOWN,
                                AccountConsistencyPromoAction.CONFIRM_MANAGEMENT_SHOWN,
                                AccountConsistencyPromoAction.CONFIRM_MANAGEMENT_ACCEPTED,
                                AccountConsistencyPromoAction.SIGNED_IN_WITH_DEFAULT_ACCOUNT,
                                AccountConsistencyPromoAction.DISMISSED_BACK)
                        .expectAnyRecord(TIMESTAMP_MANAGEMENT_STATUS_LOADED)
                        .expectAnyRecord(TIMESTAMP_SIGNIN_ABORTED)
                        .build();
        mIsAccountManaged = true;
        mIsNextSigninSuccessful.set(false);
        createCoordinatorAndLaunchSigninFlow();
        waitForManagementNoticeSheet();
        clickContinueButtonManagementNotice();
        waitForErrorSheet();

        // User navigates from management confirmation screen to error screen. Back button
        // should dismiss the sheet rather than navigate back to confirmation screen.
        Espresso.pressBack();

        CriteriaHelper.pollUiThread(() -> !mBottomSheetController.isSheetOpen());
        verifySigninFailed();
        verify(mAccountPickerDelegateMock).onSignInCancel();
        accountConsistencyHistogram.assertExpected();
    }

    @Test
    @MediumTest
    public void testDuringSignIn_removingAccountAbandonsSignInFlow() {
        var accountConsistencyHistogram =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Signin.AccountConsistencyPromoAction",
                                AccountConsistencyPromoAction.SIGNED_IN_WITH_DEFAULT_ACCOUNT)
                        .expectAnyRecord(TIMESTAMP_MANAGEMENT_STATUS_LOADED)
                        .expectAnyRecord(TIMESTAMP_SIGNIN_ABORTED)
                        .build();
        emulateLongSignin();
        createCoordinatorAndLaunchSigninFlow();

        // Remove the account while signin() is executing.
        mAccountManagerTestRule.removeAccount(TestAccounts.ACCOUNT1.getId());

        verify(mAccountPickerDelegateMock, timeout(CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL))
                .onSignInCancel();
        assertBottomSheetNeverShown();
        accountConsistencyHistogram.assertExpected();
    }

    @Test
    @MediumTest
    public void testWhileOnErrorSheetForDefaultAccount_removingAccountAbandonsSignInFlow() {
        var accountConsistencyHistogram =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Signin.AccountConsistencyPromoAction",
                                AccountConsistencyPromoAction.SHOWN,
                                AccountConsistencyPromoAction.SIGNED_IN_WITH_DEFAULT_ACCOUNT)
                        .expectAnyRecord(TIMESTAMP_MANAGEMENT_STATUS_LOADED)
                        .expectAnyRecordTimes(TIMESTAMP_SIGNIN_ABORTED, 2)
                        .build();
        mIsNextSigninSuccessful.set(false);
        createCoordinatorAndLaunchSigninFlow();
        waitForErrorSheet();

        // Remove the account while the error sheet is shown.
        mAccountManagerTestRule.removeAccount(TestAccounts.ACCOUNT1.getId());

        verify(mAccountPickerDelegateMock, timeout(CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL))
                .onSignInCancel();
        CriteriaHelper.pollUiThread(() -> !mBottomSheetController.isSheetOpen());
        accountConsistencyHistogram.assertExpected();
    }

    @Test
    @MediumTest
    public void testWaitingOnManagementConfirmation_removingAccountAbandonsSignInFlow() {
        var accountConsistencyHistogram =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Signin.AccountConsistencyPromoAction",
                                AccountConsistencyPromoAction.SHOWN,
                                AccountConsistencyPromoAction.CONFIRM_MANAGEMENT_SHOWN)
                        .expectAnyRecord(TIMESTAMP_MANAGEMENT_STATUS_LOADED)
                        .expectAnyRecord(TIMESTAMP_SIGNIN_ABORTED)
                        .build();
        mIsAccountManaged = true;
        createCoordinatorAndLaunchSigninFlow();
        waitForManagementNoticeSheet();

        // Remove the account while the management notice sheet is shown.
        mAccountManagerTestRule.removeAccount(TestAccounts.ACCOUNT1.getId());

        verify(mAccountPickerDelegateMock, timeout(CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL))
                .onSignInCancel();
        CriteriaHelper.pollUiThread(() -> !mBottomSheetController.isSheetOpen());
        accountConsistencyHistogram.assertExpected();
    }

    @Test
    @MediumTest
    public void testOnDeviceLockActivity_removingAccountAbandonsSignInFlow() {
        var accountConsistencyHistogram =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Signin.AccountConsistencyPromoAction")
                        .expectNoRecords(TIMESTAMP_MANAGEMENT_STATUS_LOADED)
                        .expectNoRecords(TIMESTAMP_SIGNIN_ABORTED)
                        .build();
        mAutoTestRule.setIsAutomotive(true);
        createCoordinatorAndLaunchSigninFlow();

        // Remove the account before user completes the device lock.
        mAccountManagerTestRule.removeAccount(TestAccounts.ACCOUNT1.getId());

        verify(mAccountPickerDelegateMock, timeout(CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL))
                .onSignInCancel();
        assertBottomSheetNeverShown();
        accountConsistencyHistogram.assertExpected();
    }

    @Test
    @MediumTest
    public void testTryAgainButton_withDefaultAccount_spinnerShown() {
        mIsNextSigninSuccessful.set(false);
        createCoordinatorAndLaunchSigninFlow();
        waitForErrorSheet();

        // Clicking on the |Try again| button should show spinner
        emulateLongSignin();
        clickContinueButtonToTryAgainGeneralError();

        waitForSignInInProgressSheet();
    }

    @Test
    @MediumTest
    public void testTryAgainButton_withDefaultAccount_secondSignInSuccessful() {
        var accountConsistencyHistogram =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Signin.AccountConsistencyPromoAction",
                                AccountConsistencyPromoAction.SHOWN)
                        .expectIntRecordTimes(
                                "Signin.AccountConsistencyPromoAction",
                                AccountConsistencyPromoAction.SIGNED_IN_WITH_DEFAULT_ACCOUNT,
                                2)
                        .expectAnyRecordTimes(TIMESTAMP_MANAGEMENT_STATUS_LOADED, 2)
                        .expectAnyRecord(TIMESTAMP_SIGNIN_ABORTED)
                        .build();
        mIsNextSigninSuccessful.set(false);
        createCoordinatorAndLaunchSigninFlow();
        waitForErrorSheet();

        // Clicking on the |Try again| button should perform the sign-in
        mIsNextSigninSuccessful.set(true);
        clickContinueButtonToTryAgainGeneralError();

        verify(mSigninManagerMock, times(2)).signin(eq(TestAccounts.ACCOUNT1), anyInt(), any());
        verify(mAccountPickerDelegateMock).onSignInComplete(eq(TestAccounts.ACCOUNT1), any());
        accountConsistencyHistogram.assertExpected();
    }

    @Test
    @MediumTest
    public void testTryAgainButton_withManagedAccount_spinnerShown() {
        mIsAccountManaged = true;
        mIsNextSigninSuccessful.set(false);
        createCoordinatorAndLaunchSigninFlow();
        waitForManagementNoticeSheet();
        clickContinueButtonManagementNotice();
        waitForErrorSheet();

        // Clicking on the |Try again| button should show spinner
        emulateLongSignin();
        clickContinueButtonToTryAgainGeneralError();

        waitForSignInInProgressSheet();
    }

    @Test
    @MediumTest
    public void testTryAgainButton_withManagedAccount_secondSignInSuccessful() {
        var accountConsistencyHistogram =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Signin.AccountConsistencyPromoAction",
                                AccountConsistencyPromoAction.SHOWN,
                                AccountConsistencyPromoAction.CONFIRM_MANAGEMENT_SHOWN,
                                AccountConsistencyPromoAction.CONFIRM_MANAGEMENT_ACCEPTED)
                        .expectIntRecordTimes(
                                "Signin.AccountConsistencyPromoAction",
                                AccountConsistencyPromoAction.SIGNED_IN_WITH_DEFAULT_ACCOUNT,
                                2)
                        .expectAnyRecord(TIMESTAMP_MANAGEMENT_STATUS_LOADED)
                        .expectAnyRecord(TIMESTAMP_SIGNIN_ABORTED)
                        .build();
        mIsAccountManaged = true;
        mIsNextSigninSuccessful.set(false);
        createCoordinatorAndLaunchSigninFlow();
        waitForManagementNoticeSheet();
        clickContinueButtonManagementNotice();
        waitForErrorSheet();

        // Clicking on the |Try again| button should perform the sign-in
        mIsNextSigninSuccessful.set(true);
        clickContinueButtonToTryAgainGeneralError();

        verify(mSigninManagerMock, times(2)).signin(eq(TestAccounts.ACCOUNT1), anyInt(), any());
        verify(mAccountPickerDelegateMock).onSignInComplete(eq(TestAccounts.ACCOUNT1), any());
        accountConsistencyHistogram.assertExpected();
    }

    @Test
    @MediumTest
    public void testBottomErrorSheetDismissalTriggersDestruction() {
        mIsNextSigninSuccessful.set(false);
        createCoordinatorAndLaunchSigninFlow();
        waitForErrorSheet();

        // No dismissal metrics should be logged for programmatic (non-user-initiated) dismissals.
        var accountConsistencyHistogram =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Signin.AccountConsistencyPromoAction")
                        .build();
        // Dismissing the error sheet should trigger destroy() in the mediator.
        ThreadUtils.runOnUiThreadBlocking(() -> mCoordinator.dismiss());

        CriteriaHelper.pollUiThread(() -> !mBottomSheetController.isSheetOpen());
        verify(mAccountPickerDelegateMock).onAccountPickerDestroy();
        accountConsistencyHistogram.assertExpected();
    }

    @Test
    @MediumTest
    public void testDismissalWithoutVisibleBottomSheetTriggersDestruction() {
        createCoordinatorAndLaunchSigninFlow();
        assertBottomSheetNeverShown();

        // In the successful scenario where the bottom sheet is never shown, calling dismiss
        // should still trigger destroy() in the mediator.
        ThreadUtils.runOnUiThreadBlocking(() -> mCoordinator.dismiss());
        verify(mAccountPickerDelegateMock, never()).onSignInCancel();
        verify(mAccountPickerDelegateMock).onAccountPickerDestroy();
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.ANDROID_NEW_MANAGEMENT_NOTICE)
    public void testNewManagementNotice_acceptStartsSignin() {
        var accountConsistencyHistogram =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Signin.AccountConsistencyPromoAction",
                                AccountConsistencyPromoAction.SHOWN,
                                AccountConsistencyPromoAction.CONFIRM_MANAGEMENT_SHOWN,
                                AccountConsistencyPromoAction.CONFIRM_MANAGEMENT_ACCEPTED,
                                AccountConsistencyPromoAction.SIGNED_IN_WITH_DEFAULT_ACCOUNT)
                        .expectNoRecords(TIMESTAMP_SIGNIN_ABORTED)
                        .build();
        mIsAccountManaged = true;
        createCoordinatorAndLaunchSigninFlow();
        waitForNewManagementNotice();

        clickDisclaimerButton(R.id.disclaimer_accept_button);

        verifySignInCompleted();
        accountConsistencyHistogram.assertExpected();
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.ANDROID_NEW_MANAGEMENT_NOTICE)
    public void testNewManagementNotice_cancelDismissesBottomSheet() {
        var accountConsistencyHistogram =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Signin.AccountConsistencyPromoAction",
                                AccountConsistencyPromoAction.SHOWN,
                                AccountConsistencyPromoAction.CONFIRM_MANAGEMENT_SHOWN,
                                AccountConsistencyPromoAction.DISMISSED_BUTTON)
                        .build();
        mIsAccountManaged = true;
        createCoordinatorAndLaunchSigninFlow();
        waitForNewManagementNotice();

        clickDisclaimerButton(R.id.disclaimer_cancel_button);

        CriteriaHelper.pollUiThread(() -> !mBottomSheetController.isSheetOpen());
        verifySignInNeverStarted();
        verify(mAccountPickerDelegateMock).onSignInCancel();
        accountConsistencyHistogram.assertExpected();
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.ANDROID_NEW_MANAGEMENT_NOTICE)
    public void testNewManagementNotice_backPressDismissesBottomSheet() {
        var accountConsistencyHistogram =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Signin.AccountConsistencyPromoAction",
                                AccountConsistencyPromoAction.SHOWN,
                                AccountConsistencyPromoAction.CONFIRM_MANAGEMENT_SHOWN,
                                AccountConsistencyPromoAction.DISMISSED_BACK)
                        .build();
        mIsAccountManaged = true;
        createCoordinatorAndLaunchSigninFlow();
        waitForNewManagementNotice();

        Espresso.pressBack();

        CriteriaHelper.pollUiThread(() -> !mBottomSheetController.isSheetOpen());
        verifySignInNeverStarted();
        verify(mAccountPickerDelegateMock).onSignInCancel();
        accountConsistencyHistogram.assertExpected();
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.ANDROID_NEW_MANAGEMENT_NOTICE)
    public void testNewManagementNotice_learnMoreOpensInfoPage() {
        mIsAccountManaged = true;
        createCoordinatorAndLaunchSigninFlow();
        waitForNewManagementNotice();

        Intents.init();
        try {
            // Stub the intent so that no custom tab is actually opened on top of the test
            // activity.
            Matcher<Intent> customTabIntentMatcher =
                    allOf(
                            hasAction(Intent.ACTION_VIEW),
                            hasPackage(mActivityTestRule.getActivity().getPackageName()),
                            hasExtraWithKey(CustomTabsIntent.EXTRA_SESSION));
            intending(customTabIntentMatcher)
                    .respondWith(new Instrumentation.ActivityResult(Activity.RESULT_OK, null));

            onView(withId(R.id.disclaimer_description)).perform(clickOnClickableSpan(0));

            intended(customTabIntentMatcher);
        } finally {
            Intents.release();
        }
        // The management notice is still displayed, so the user can proceed after reading the
        // info page.
        waitForNewManagementNotice();
        verifySignInNeverStarted();
        verify(mAccountPickerDelegateMock, never()).onSignInCancel();
    }

    private void assertBottomSheetNeverShown() {
        // View should never have been initialized
        assertNull(mCoordinator.getBottomSheetViewForTesting());
        assertFalse(mBottomSheetController.isSheetOpen());
    }

    private void createCoordinatorAndLaunchSigninFlow() {
        mDeviceLockActivityLauncher = new SigninTestUtil.CustomDeviceLockActivityLauncher();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCoordinator =
                            new SeamlessSigninCoordinator(
                                    mActivityTestRule.getActivity().getWindowAndroid(),
                                    mActivityTestRule.getActivity(),
                                    mIdentityManager,
                                    mSigninManagerMock,
                                    mSigninPreferencesManagerMock,
                                    mAccountPreviewDataServiceMock,
                                    mActivityTestRule.getActivity().getModalDialogManager(),
                                    mBottomSheetController,
                                    mAccountPickerDelegateMock,
                                    AccountPickerBottomSheetTestUtil.getBottomSheetStrings(
                                            mActivityTestRule.getActivity(),
                                            SigninAccessPoint.BOOKMARK_MANAGER),
                                    mDeviceLockActivityLauncher,
                                    SigninAccessPoint.BOOKMARK_MANAGER,
                                    TestAccounts.ACCOUNT1.getId());
                    mCoordinator.launchSigninFlow();
                });
    }

    private void waitForManagementNoticeSheet() {
        waitForBottomSheetView(
                allOf(
                        withId(R.id.account_picker_continue_as_button),
                        isDescendantOfA(withId(R.id.account_picker_state_confirm_management))));

        String expectedPolicyText =
                mActivityTestRule
                        .getActivity()
                        .getString(R.string.managed_signin_with_user_policy_subtitle, TEST_DOMAIN);

        waitForBottomSheetView(
                allOf(
                        withId(R.id.account_picker_confirm_management_description),
                        withText(expectedPolicyText)));
    }

    private void waitForNewManagementNotice() {
        waitForBottomSheetView(withId(R.id.disclaimer_title));
        waitForView(withId(R.id.disclaimer_accept_button));
        waitForView(withId(R.id.disclaimer_cancel_button));
        onView(withId(R.id.account_picker_confirm_management_description)).check(doesNotExist());
    }

    private void clickDisclaimerButton(@IdRes int buttonId) {
        waitForView(withId(buttonId)).click();
    }

    private void waitForSignInInProgressSheet() {
        waitForBottomSheetView(
                allOf(
                        withId(R.id.account_picker_signin_spinner_view),
                        isDescendantOfA(withId(R.id.account_picker_state_signin_in_progress))));
    }

    private void waitForErrorSheet() {
        waitForBottomSheetView(withId(R.id.account_picker_general_error_title));
    }

    private void waitForBottomSheetView(Matcher<View> matcher) {
        waitForView(matcher, isDescendantOf(mCoordinator.getBottomSheetViewForTesting()));
    }

    private void clickContinueButtonManagementNotice() {
        waitForView(
                        withId(R.id.account_picker_continue_as_button),
                        isDescendantOfA(withId(R.id.account_picker_state_confirm_management)))
                .click();
    }

    private void clickContinueButtonToTryAgainGeneralError() {
        waitForView(
                        withId(R.id.account_picker_continue_as_button),
                        isDescendantOfA(withId(R.id.account_picker_state_general_error)))
                .click();
    }

    private void clickCancelButtonManagementNotice() {
        waitForView(withId(R.id.confirm_management_cancel_button)).click();
    }

    private void verifySignInCompleted() {
        if (mIsAccountManaged) {
            verify(mSigninManagerMock).setUserAcceptedAccountManagement(true);
        }
        verify(mSigninManagerMock).signin(eq(TestAccounts.ACCOUNT1), anyInt(), any());
        verify(mAccountPickerDelegateMock).onSignInComplete(eq(TestAccounts.ACCOUNT1), any());
        verify(mAccountPickerDelegateMock, never()).onSignInCancel();
    }

    private void verifySigninFailed() {
        verify(mSigninManagerMock).signin(eq(TestAccounts.ACCOUNT1), anyInt(), any());
        verify(mAccountPickerDelegateMock, never())
                .onSignInComplete(eq(TestAccounts.ACCOUNT1), any());
    }

    private void verifySignInNeverStarted() {
        verify(mSigninManagerMock, never()).setUserAcceptedAccountManagement(anyBoolean());
        verify(mSigninManagerMock, never()).signin(any(), anyInt(), any());
    }

    private void emulateLongSignin() {
        // Stop the sign-in callback chain. This is helpful for reliably freezing the sign-in
        // process and verifying the spinner UI is visible.
        mIsNextSigninSuccessful.set(null);
    }
}
