// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.signin;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.action.ViewActions.click;
import static androidx.test.espresso.action.ViewActions.scrollTo;
import static androidx.test.espresso.assertion.ViewAssertions.doesNotExist;
import static androidx.test.espresso.assertion.ViewAssertions.matches;
import static androidx.test.espresso.matcher.ViewMatchers.isCompletelyDisplayed;
import static androidx.test.espresso.matcher.ViewMatchers.isDisplayed;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.hamcrest.CoreMatchers.allOf;
import static org.hamcrest.Matchers.not;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.base.test.transit.ViewFinder.waitForView;

import android.content.Intent;
import android.content.res.Configuration;
import android.graphics.drawable.ColorDrawable;
import android.os.Build.VERSION_CODES;
import android.view.View;
import android.widget.ProgressBar;

import androidx.test.core.app.ApplicationProvider;
import androidx.test.espresso.Espresso;
import androidx.test.filters.LargeTest;
import androidx.test.filters.MediumTest;
import androidx.test.runner.lifecycle.Stage;

import org.hamcrest.Matcher;
import org.hamcrest.Matchers;
import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.BaseActivityTestRule;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.device_lock.DeviceLockActivityLauncherImpl;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.signin.services.AccountPreviewDataService;
import org.chromium.chrome.browser.signin.services.AccountPreviewPreference;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.ui.signin.ForcedSigninStatusProvider;
import org.chromium.chrome.browser.ui.signin.FullscreenSigninAndHistorySyncConfig;
import org.chromium.chrome.browser.ui.signin.SigninUtils;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninCoordinator;
import org.chromium.chrome.browser.ui.signin.history_sync.HistorySyncConfig;
import org.chromium.chrome.browser.ui.signin.history_sync.HistorySyncHelper;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.util.ActivityTestUtils;
import org.chromium.chrome.test.util.browser.signin.SigninTestRule;
import org.chromium.chrome.test.util.browser.signin.SigninTestUtil;
import org.chromium.chrome.test.util.browser.sync.SyncTestUtil;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.components.policy.test.annotations.Policies;
import org.chromium.components.policy.test.annotations.Policies.Add;
import org.chromium.components.policy.test.annotations.Policies.Item;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.signin.metrics.AccountConsistencyPromoAction;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.components.signin.metrics.SigninFunnelEvent;
import org.chromium.components.signin.test.util.TestAccounts;
import org.chromium.components.sync.DataType;
import org.chromium.components.sync.SyncService;
import org.chromium.components.sync.UserSelectableType;
import org.chromium.components.sync.protocol.SyncEnums;
import org.chromium.content_public.browser.test.NativeLibraryTestUtils;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.test.util.BlankUiTestActivity;
import org.chromium.ui.test.util.DeviceRestriction;
import org.chromium.ui.test.util.GmsCoreVersionRestriction;
import org.chromium.ui.test.util.RenderTestRule;

/** Integration tests for the re-FRE. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
@Restriction({GmsCoreVersionRestriction.RESTRICTION_TYPE_VERSION_GE_20W02})
public class FullscreenSigninAndHistorySyncIntegrationTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Rule
    public final RenderTestRule mRenderTestRule =
            RenderTestRule.Builder.withPublicCorpus()
                    .setRevision(3)
                    .setBugComponent(RenderTestRule.Component.SERVICES_SIGN_IN)
                    .build();

    @Rule(order = 0)
    public final SigninTestRule mSigninTestRule = SigninTestRule.createWithCleanups();

    @Rule(order = 1)
    public final BaseActivityTestRule<BlankUiTestActivity> mBlankUiActivityTestRule =
            new BaseActivityTestRule<>(BlankUiTestActivity.class);

    @Rule(order = 2)
    public final BaseActivityTestRule<SigninAndHistorySyncActivity> mActivityTestRule =
            new BaseActivityTestRule<>(SigninAndHistorySyncActivity.class);

    @Mock private HistorySyncHelper mHistorySyncHelperMock;
    @Mock private AccountPreviewDataService mAccountPreviewDataServiceMock;

    private SigninAndHistorySyncActivity mActivity;
    private @SigninAccessPoint int mSigninAccessPoint = SigninAccessPoint.FULLSCREEN_SIGNIN_PROMO;
    private @HistorySyncConfig.OptInMode int mHistoryOptInMode =
            HistorySyncConfig.OptInMode.OPTIONAL;
    private final SigninTestUtil.CustomDeviceLockActivityLauncher mDeviceLockActivityLauncher =
            new SigninTestUtil.CustomDeviceLockActivityLauncher();

    @Before
    public void setUp() {
        NativeLibraryTestUtils.loadNativeLibraryAndInitBrowserProcess();
        mSigninTestRule.addAccount(TestAccounts.AADC_ADULT_ACCOUNT);
        HistorySyncHelper.setInstanceForTesting(mHistorySyncHelperMock);
        DeviceLockActivityLauncherImpl.setInstanceForTesting(mDeviceLockActivityLauncher);
        FullscreenSigninCoordinator.disableAnimationsForTesting();
        // TODO(crbug.com/553426053): Use real implementation of AccountPreviewDataService instead.
        lenient()
                .when(mAccountPreviewDataServiceMock.getPreferredAccountForSignin())
                .thenReturn(null);
        // Simulate the real HistorySyncHelper's interaction with SyncService to ensure
        // UserSelectableType.HISTORY and UserSelectableType.TABS are correctly set.
        lenient()
                .doAnswer(
                        invocation -> {
                            boolean isTypeOn = invocation.getArgument(0);
                            SyncService syncService =
                                    SyncTestUtil.getSyncServiceForLastUsedProfile();
                            syncService.setSelectedType(UserSelectableType.HISTORY, isTypeOn);
                            syncService.setSelectedType(UserSelectableType.TABS, isTypeOn);
                            return null;
                        })
                .when(mHistorySyncHelperMock)
                .setHistoryAndTabsSync(anyBoolean());
    }

    @After
    public void tearDown() {
        if (mActivity != null) {
            ActivityTestUtils.clearActivityOrientation(mActivity);
        }
        ApplicationTestUtils.finishActivity(mActivity);
    }

    @Test
    @MediumTest
    public void testWithExistingAccount_refuseSignin() {
        HistogramWatcher accountConsistencyHistogram =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Signin.AccountConsistencyPromoAction",
                                AccountConsistencyPromoAction.SHOWN)
                        .expectIntRecord(
                                "Signin.AccountConsistencyPromoAction.Shown", mSigninAccessPoint)
                        .expectIntRecords(
                                "Signin.AccountConsistencyPromoAction",
                                AccountConsistencyPromoAction.DISMISSED_BUTTON)
                        .expectIntRecord(
                                "Signin.AccountConsistencyPromoAction.DismissedButton",
                                mSigninAccessPoint)
                        .expectNoRecords(
                                "Signin.SignIn.Timestamps.Fullscreen.ManagementStatusLoaded")
                        .expectNoRecords("Signin.SignIn.Timestamps.Fullscreen.SigninCompleted")
                        .build();
        HistogramWatcher accountStartedHistogram =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.SignIn.Started", mSigninAccessPoint);

        launchActivity();

        // Verify that the fullscreen sign-in promo is shown.
        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));
        // Check that the privacy disclaimer is not displayed.
        onView(withId(R.id.signin_fre_footer)).check(matches(not(isDisplayed())));
        // Refuse sign-in.
        scrollToAndClick(withId(R.id.signin_fre_dismiss_button));

        accountConsistencyHistogram.assertExpected();
        accountStartedHistogram.assertExpected();
        ApplicationTestUtils.waitForActivityState(mActivity, Stage.DESTROYED);
        assertNull(mSigninTestRule.getPrimaryAccount());
        assertFalse(SyncTestUtil.isHistorySyncEnabled());
    }

    @Test
    @MediumTest
    public void testSigninFunnelHistogram_promoShownWithAccount() {
        HistogramWatcher signinFunnelWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.SigninFunnel.FullscreenSigninPromo",
                        SigninFunnelEvent.PROMO_SHOWN_WITH_ACCOUNT);

        launchActivity();

        // Verify that the fullscreen sign-in promo is shown.
        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));
        signinFunnelWatcher.assertExpected();
    }

    @Test
    @MediumTest
    public void testSigninFunnelHistogram_nonDefaultAccountSelected() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT2);
        HistogramWatcher signinFunnelWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Signin.SigninFunnel.FullscreenSigninPromo",
                                SigninFunnelEvent.PROMO_SHOWN_WITH_ACCOUNT,
                                SigninFunnelEvent.CHOOSE_OTHER_ACCOUNT_CLICKED,
                                SigninFunnelEvent.ACCOUNT_PICKER_SHOWN,
                                SigninFunnelEvent.NON_DEFAULT_ACCOUNT_SELECTED)
                        .build();

        launchActivity();

        // Open the account picker and select the non-default account.
        waitForView(withText(TestAccounts.AADC_ADULT_ACCOUNT.getFullName())).click();
        waitForView(withText(TestAccounts.ACCOUNT2.getFullName())).click();

        // Verify that the fullscreen sign-in promo is shown with the newly selected account.
        waitForView(withText(TestAccounts.ACCOUNT2.getFullName()));
        signinFunnelWatcher.assertExpected();
    }

    @Test
    @MediumTest
    public void testSigninFunnelHistogram_defaultAccountSelected() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT2);
        HistogramWatcher signinFunnelWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Signin.SigninFunnel.FullscreenSigninPromo",
                                SigninFunnelEvent.PROMO_SHOWN_WITH_ACCOUNT,
                                SigninFunnelEvent.CHOOSE_OTHER_ACCOUNT_CLICKED,
                                SigninFunnelEvent.ACCOUNT_PICKER_SHOWN,
                                SigninFunnelEvent.DEFAULT_ACCOUNT_SELECTED)
                        .build();

        launchActivity();

        // Open the account picker and re-select the default account.
        waitForView(withText(TestAccounts.AADC_ADULT_ACCOUNT.getFullName())).click();
        waitForView(withText(TestAccounts.AADC_ADULT_ACCOUNT.getFullName())).click();

        // Verify that the fullscreen sign-in promo is shown with the default account.
        waitForView(withText(TestAccounts.AADC_ADULT_ACCOUNT.getFullName()));
        signinFunnelWatcher.assertExpected();
    }

    @Test
    @MediumTest
    public void testSigninFunnelHistogram_accountPickerDismissed() {
        HistogramWatcher signinFunnelWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Signin.SigninFunnel.FullscreenSigninPromo",
                                SigninFunnelEvent.PROMO_SHOWN_WITH_ACCOUNT,
                                SigninFunnelEvent.CHOOSE_OTHER_ACCOUNT_CLICKED,
                                SigninFunnelEvent.ACCOUNT_PICKER_SHOWN,
                                SigninFunnelEvent.ACCOUNT_PICKER_DISMISSED)
                        .build();

        launchActivity();

        // Open the account picker and dismiss it.
        waitForView(withText(TestAccounts.AADC_ADULT_ACCOUNT.getFullName())).click();
        onView(withText(R.string.signin_add_account_to_device)).check(matches(isDisplayed()));
        Espresso.pressBack();

        signinFunnelWatcher.assertExpected();
    }

    @Test
    @MediumTest
    public void testSigninFunnelHistogram_addAccountClicked_noAccount() {
        mSigninTestRule.removeAccount(TestAccounts.AADC_ADULT_ACCOUNT.getId());
        HistogramWatcher signinFunnelWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Signin.SigninFunnel.FullscreenSigninPromo",
                                SigninFunnelEvent.PROMO_SHOWN_NO_ACCOUNT,
                                SigninFunnelEvent.ADD_ACCOUNT_CLICKED,
                                SigninFunnelEvent.ACCOUNT_ADDED)
                        .build();

        launchActivity();

        // Without an account, the continue button starts the add account flow.
        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));
        mSigninTestRule.setAddAccountFlowResult(TestAccounts.ACCOUNT2);
        onView(withId(R.id.signin_fre_continue_button)).perform(scrollTo(), click());
        waitForView(SigninTestRule.ADD_ACCOUNT_BUTTON_MATCHER).click();

        // Verify that the fullscreen sign-in promo is shown with the newly added account.
        waitForView(withText(TestAccounts.ACCOUNT2.getFullName()));
        signinFunnelWatcher.assertExpected();
    }

    @Test
    @MediumTest
    @DisableIf.Device(DeviceFormFactor.DESKTOP_FREEFORM) // crbug.com/511288677
    public void testSigninFunnelHistogram_promoShownRecordedAgainOnBackFromHistorySync() {
        when(mHistorySyncHelperMock.shouldDisplayHistorySync()).thenReturn(true);
        HistogramWatcher signinFunnelWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Signin.SigninFunnel.FullscreenSigninPromo",
                                SigninFunnelEvent.SIGNIN_BUTTON_CLICKED)
                        .expectIntRecordTimes(
                                "Signin.SigninFunnel.FullscreenSigninPromo",
                                SigninFunnelEvent.PROMO_SHOWN_WITH_ACCOUNT,
                                /* times= */ 2)
                        .build();

        launchActivity();

        // Sign in from the fullscreen sign-in promo.
        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));
        onView(withId(R.id.signin_fre_continue_button)).perform(scrollTo(), click());
        SigninTestUtil.completeDeviceLockIfOnAutomotive(mDeviceLockActivityLauncher);
        mSigninTestRule.waitForSignin(TestAccounts.AADC_ADULT_ACCOUNT);

        // Go back from the history sync screen to the fullscreen sign-in promo.
        onView(withId(R.id.history_sync)).check(matches(isDisplayed()));
        Espresso.pressBack();
        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));

        signinFunnelWatcher.assertExpected();
    }

    @Test
    @MediumTest
    public void testWithExistingAccount_signIn_refuseHistorySync_historySyncOptional() {
        HistogramWatcher accountConsistencyHistogram =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Signin.AccountConsistencyPromoAction",
                                AccountConsistencyPromoAction.SHOWN)
                        .expectIntRecord(
                                "Signin.AccountConsistencyPromoAction.Shown", mSigninAccessPoint)
                        .expectIntRecords(
                                "Signin.AccountConsistencyPromoAction",
                                AccountConsistencyPromoAction.SIGNED_IN_WITH_DEFAULT_ACCOUNT)
                        .expectIntRecord(
                                "Signin.AccountConsistencyPromoAction.SignedInWithDefaultAccount",
                                mSigninAccessPoint)
                        .expectAnyRecord(
                                "Signin.SignIn.Timestamps.Fullscreen.ManagementStatusLoaded")
                        .expectAnyRecord("Signin.SignIn.Timestamps.Fullscreen.SigninCompleted")
                        .build();
        HistogramWatcher accountStartedHistogram =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.SignIn.Started", mSigninAccessPoint);
        when(mHistorySyncHelperMock.shouldDisplayHistorySync()).thenReturn(true);

        launchActivity();

        // Verify that the fullscreen sign-in promo is shown and accept.
        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));
        onView(withId(R.id.signin_fre_continue_button)).perform(scrollTo(), click());
        SigninTestUtil.completeDeviceLockIfOnAutomotive(mDeviceLockActivityLauncher);
        accountConsistencyHistogram.assertExpected();
        accountStartedHistogram.assertExpected();

        // Verify that the history opt-in dialog is shown and refuse.
        onView(withId(R.id.history_sync)).check(matches(isDisplayed()));
        waitForView(withId(R.id.button_secondary)).click();

        // Verify that the flow completion callback, which finishes the activity, is called.
        ApplicationTestUtils.waitForActivityState(mActivity, Stage.DESTROYED);
        assertFalse(SyncTestUtil.isHistorySyncEnabled());
        verify(mHistorySyncHelperMock, never()).recordHistorySyncNotShown(anyInt());
    }

    @Test
    @MediumTest
    public void testWithExistingAccount_signIn_refuseHistorySync_historySyncRequired() {
        when(mHistorySyncHelperMock.shouldDisplayHistorySync()).thenReturn(true);
        mHistoryOptInMode = HistorySyncConfig.OptInMode.REQUIRED;

        launchActivity();

        // Verify that the fullscreen sign-in promo is shown and accept.
        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));
        onView(withId(R.id.signin_fre_continue_button)).perform(scrollTo(), click());
        SigninTestUtil.completeDeviceLockIfOnAutomotive(mDeviceLockActivityLauncher);

        // Verify that the history opt-in dialog is shown and refuse.
        onView(withId(R.id.history_sync)).check(matches(isDisplayed()));
        waitForView(withId(R.id.button_secondary)).click();

        // Verify that the flow completion callback, which finishes the activity, is called.
        ApplicationTestUtils.waitForActivityState(mActivity, Stage.DESTROYED);
        assertFalse(SyncTestUtil.isHistorySyncEnabled());
        verify(mHistorySyncHelperMock, never()).recordHistorySyncNotShown(anyInt());

        // Verify that the user is signed-out.
        assertNull(mSigninTestRule.getPrimaryAccount());
    }

    @Test
    @MediumTest
    public void testWithExistingAccount_signIn_acceptHistorySync_historySyncOptional() {
        when(mHistorySyncHelperMock.shouldDisplayHistorySync()).thenReturn(true);

        launchActivity();

        // Verify that the fullscreen sign-in promo is shown and accept.
        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));
        onView(withId(R.id.signin_fre_continue_button)).perform(scrollTo(), click());
        SigninTestUtil.completeDeviceLockIfOnAutomotive(mDeviceLockActivityLauncher);

        // Verify that the history opt-in dialog is shown and accept.
        onView(withId(R.id.history_sync)).check(matches(isDisplayed()));
        waitForView(withId(R.id.button_primary)).click();

        SyncTestUtil.waitForHistorySyncEnabled();

        // Verify that the flow completion callback, which finishes the activity, is called.
        ApplicationTestUtils.waitForActivityState(mActivity, Stage.DESTROYED);
        verify(mHistorySyncHelperMock, never()).recordHistorySyncNotShown(anyInt());
    }

    @Test
    @MediumTest
    public void testWithExistingAccount_signIn_acceptHistorySync_historySyncRequired() {
        when(mHistorySyncHelperMock.shouldDisplayHistorySync()).thenReturn(true);
        mHistoryOptInMode = HistorySyncConfig.OptInMode.REQUIRED;

        launchActivity();

        // Verify that the fullscreen sign-in promo is shown and accept.
        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));
        scrollToAndClick(withId(R.id.signin_fre_continue_button));
        SigninTestUtil.completeDeviceLockIfOnAutomotive(mDeviceLockActivityLauncher);

        // Verify that the history opt-in dialog is shown and accept.
        onView(withId(R.id.history_sync)).check(matches(isDisplayed()));
        waitForView(withId(R.id.button_primary)).click();

        SyncTestUtil.waitForHistorySyncEnabled();

        // Verify that the flow completion callback, which finishes the activity, is called.
        ApplicationTestUtils.waitForActivityState(mActivity, Stage.DESTROYED);
        verify(mHistorySyncHelperMock, never()).recordHistorySyncNotShown(anyInt());
        verify(mHistorySyncHelperMock, never()).isDeclinedOften();
    }

    @Test
    @MediumTest
    public void testWithExistingAccount_signIn_noHistorySync() {
        HistogramWatcher nativeLoadedHistograms =
                HistogramWatcher.newBuilder()
                        .expectAnyRecord("Signin.Timestamps.Android.Fullscreen.NativeInitialized")
                        .expectAnyRecord("Signin.Timestamps.Android.Fullscreen.LoadCompleted")
                        .expectAnyRecord("Signin.Android.Fullscreen.SlowestLoadPoint")
                        .expectAnyRecord(
                                "Signin.SignIn.Timestamps.Fullscreen.ManagementStatusLoaded")
                        .expectAnyRecord("Signin.SignIn.Timestamps.Fullscreen.SigninCompleted")
                        .build();
        mHistoryOptInMode = HistorySyncConfig.OptInMode.NONE;

        launchActivity();

        // Verify that the fullscreen sign-in promo is shown and accept.
        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));
        onView(withId(R.id.signin_fre_continue_button)).perform(scrollTo(), click());
        SigninTestUtil.completeDeviceLockIfOnAutomotive(mDeviceLockActivityLauncher);

        ApplicationTestUtils.waitForActivityState(mActivity, Stage.DESTROYED);
        mSigninTestRule.waitForSignin(TestAccounts.AADC_ADULT_ACCOUNT);
        Assert.assertFalse(SyncTestUtil.isHistorySyncEnabled());
        verify(mHistorySyncHelperMock).recordHistorySyncNotShown(mSigninAccessPoint);
        nativeLoadedHistograms.assertExpected();
    }

    @Test
    @MediumTest
    public void testHistorySyncSuppressed_historySyncOptional() {
        when(mHistorySyncHelperMock.shouldDisplayHistorySync()).thenReturn(false);

        launchActivity();

        // Verify that the fullscreen sign-in promo is shown and accept.
        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));
        scrollToAndClick(withId(R.id.signin_fre_continue_button));
        SigninTestUtil.completeDeviceLockIfOnAutomotive(mDeviceLockActivityLauncher);

        ApplicationTestUtils.waitForActivityState(mActivity, Stage.DESTROYED);
        mSigninTestRule.waitForSignin(TestAccounts.AADC_ADULT_ACCOUNT);
        Assert.assertFalse(SyncTestUtil.isHistorySyncEnabled());
        verify(mHistorySyncHelperMock).recordHistorySyncNotShown(mSigninAccessPoint);
    }

    @Test
    @MediumTest
    public void testHistorySyncSuppressed_historySyncRequired() {
        when(mHistorySyncHelperMock.shouldDisplayHistorySync()).thenReturn(false);
        mHistoryOptInMode = HistorySyncConfig.OptInMode.REQUIRED;
        mSigninAccessPoint = SigninAccessPoint.DEEP_LINK_DEFAULT;

        launchActivity();

        // Verify that the fullscreen sign-in promo is shown and accept.
        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));
        scrollToAndClick(withId(R.id.signin_fre_continue_button));
        SigninTestUtil.completeDeviceLockIfOnAutomotive(mDeviceLockActivityLauncher);

        ApplicationTestUtils.waitForActivityState(mActivity, Stage.DESTROYED);
        mSigninTestRule.waitForSignin(TestAccounts.AADC_ADULT_ACCOUNT);
        Assert.assertFalse(SyncTestUtil.isHistorySyncEnabled());
        verify(mHistorySyncHelperMock).recordHistorySyncNotShown(mSigninAccessPoint);
    }

    @Test
    @MediumTest
    public void testHistorySyncDeclinedOften_historySyncOptional() {
        when(mHistorySyncHelperMock.shouldDisplayHistorySync()).thenReturn(true);
        when(mHistorySyncHelperMock.isDeclinedOften()).thenReturn(true);

        launchActivity();

        // Verify that the fullscreen sign-in promo is shown and accept.
        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));
        scrollToAndClick(withId(R.id.signin_fre_continue_button));
        SigninTestUtil.completeDeviceLockIfOnAutomotive(mDeviceLockActivityLauncher);

        ApplicationTestUtils.waitForActivityState(mActivity, Stage.DESTROYED);
        mSigninTestRule.waitForSignin(TestAccounts.AADC_ADULT_ACCOUNT);
        Assert.assertFalse(SyncTestUtil.isHistorySyncEnabled());
        verify(mHistorySyncHelperMock).recordHistorySyncNotShown(mSigninAccessPoint);
    }

    @Test
    @MediumTest
    public void testUserAlreadySignedIn_onlyShowsHistorySync() {
        HistogramWatcher historySyncHistogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Signin.HistorySyncOptIn.Completed", mSigninAccessPoint)
                        .expectNoRecords(
                                "Signin.SignIn.Timestamps.Fullscreen.ManagementStatusLoaded")
                        .expectNoRecords("Signin.SignIn.Timestamps.Fullscreen.SigninCompleted")
                        .build();
        mSigninTestRule.addAccountThenSignin(TestAccounts.AADC_ADULT_ACCOUNT);
        when(mHistorySyncHelperMock.shouldDisplayHistorySync()).thenReturn(true);

        launchActivity(/* shouldReplaceProgressBars= */ false);

        // Verify that the history opt-in dialog is shown and accept.
        onView(withId(R.id.history_sync)).check(matches(isDisplayed()));
        waitForView(withId(R.id.button_primary)).click();

        SyncTestUtil.waitForHistorySyncEnabled();

        // Verify that the flow completion callback, which finishes the activity, is called.
        ApplicationTestUtils.waitForActivityState(mActivity, Stage.DESTROYED);
        historySyncHistogramWatcher.assertExpected();
    }

    @Test
    @MediumTest
    public void testAadcMinorAccount_acceptsHistorySync() {
        HistogramWatcher historySyncHistogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Signin.HistorySyncOptIn.Completed", mSigninAccessPoint)
                        .build();
        mSigninTestRule.addAccountThenSignin(TestAccounts.AADC_MINOR_ACCOUNT);
        when(mHistorySyncHelperMock.shouldDisplayHistorySync()).thenReturn(true);

        launchActivity(/* shouldReplaceProgressBars= */ false);

        // Verify that the history opt-in dialog is shown and accept.
        onView(withId(R.id.history_sync)).check(matches(isDisplayed()));
        waitForView(withId(R.id.button_primary)).click();

        SyncTestUtil.waitForHistorySyncEnabled();

        // Verify that the flow completion callback, which finishes the activity, is called.
        ApplicationTestUtils.waitForActivityState(mActivity, Stage.DESTROYED);
        historySyncHistogramWatcher.assertExpected();
    }

    @Test
    @MediumTest
    @DisableIf.Device(DeviceFormFactor.DESKTOP_FREEFORM) // crbug.com/511288677
    public void testUserAlreadySignedIn_refuseHistorySync_historySyncRequired() {
        HistogramWatcher historySyncHistogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Signin.HistorySyncOptIn.Declined", mSigninAccessPoint)
                        .build();
        mSigninTestRule.addAccountThenSignin(TestAccounts.AADC_ADULT_ACCOUNT);
        when(mHistorySyncHelperMock.shouldDisplayHistorySync()).thenReturn(true);
        mHistoryOptInMode = HistorySyncConfig.OptInMode.REQUIRED;

        launchActivity(/* shouldReplaceProgressBars= */ false);

        // Verify that the history opt-in dialog is shown and refuse.
        onView(withId(R.id.history_sync)).check(matches(isDisplayed()));
        waitForView(withId(R.id.button_secondary)).click();

        // Verify that the flow completion callback, which finishes the activity, is called.
        ApplicationTestUtils.waitForActivityState(mActivity, Stage.DESTROYED);
        assertFalse(SyncTestUtil.isHistorySyncEnabled());
        verify(mHistorySyncHelperMock, never()).recordHistorySyncNotShown(anyInt());

        // Verify that the user is not signed-out.
        Assert.assertNotNull(mSigninTestRule.getPrimaryAccount());
        historySyncHistogramWatcher.assertExpected();
    }

    @Test
    @MediumTest
    public void testUserSignsInWhilePromoIsDisplayed() {
        mHistoryOptInMode = HistorySyncConfig.OptInMode.NONE;

        launchActivity();

        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));

        // Sign in from somewhere else (this can happen in split-screen mode for example)
        mSigninTestRule.addAccountThenSignin(TestAccounts.AADC_ADULT_ACCOUNT);

        // Verify that the flow completion callback, which finishes the activity, is called.
        ApplicationTestUtils.waitForActivityState(mActivity, Stage.DESTROYED);
    }

    @Test
    @MediumTest
    public void testAadcMinorAccount_refuseHistorySync() {
        HistogramWatcher historySyncHistogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Signin.HistorySyncOptIn.Declined", mSigninAccessPoint)
                        .build();
        mSigninTestRule.addAccountThenSignin(TestAccounts.AADC_MINOR_ACCOUNT);
        when(mHistorySyncHelperMock.shouldDisplayHistorySync()).thenReturn(true);
        mHistoryOptInMode = HistorySyncConfig.OptInMode.REQUIRED;

        launchActivity(/* shouldReplaceProgressBars= */ false);

        // Verify that the history opt-in dialog is shown and refuse.
        onView(withId(R.id.history_sync)).check(matches(isDisplayed()));
        waitForView(withId(R.id.button_secondary)).click();

        // Verify that the flow completion callback, which finishes the activity, is called.
        ApplicationTestUtils.waitForActivityState(mActivity, Stage.DESTROYED);
        assertFalse(SyncTestUtil.isHistorySyncEnabled());
        verify(mHistorySyncHelperMock, never()).recordHistorySyncNotShown(anyInt());
        historySyncHistogramWatcher.assertExpected();
    }

    @Test
    @MediumTest
    @Restriction(DeviceRestriction.RESTRICTION_TYPE_NON_AUTO)
    @DisableIf.Device(DeviceFormFactor.DESKTOP) // https://crbug.com/376528174
    @DisableIf.Build(
            sdk_is_greater_than = VERSION_CODES.TIRAMISU,
            message = "https://crbug.com/581754549")
    public void testScreenRotation() {
        when(mHistorySyncHelperMock.shouldDisplayHistorySync()).thenReturn(true);

        launchActivity();

        // Rotate the screen.
        ActivityTestUtils.rotateActivityToOrientation(
                mActivity, Configuration.ORIENTATION_LANDSCAPE);

        // Verify that the view switcher is displayed with the correct layout.
        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));
        if (SigninUtils.shouldShowDualPanesHorizontalLayout(mActivity)) {
            waitForView(withId(R.id.fullscreen_signin_and_history_sync_landscape));
        } else {
            onView(withId(R.id.fullscreen_signin_and_history_sync_portrait))
                    .check(matches(isDisplayed()));
        }

        // Sign in.
        onView(withId(R.id.signin_fre_continue_button)).perform(scrollTo(), click());
        SigninTestUtil.completeDeviceLockIfOnAutomotive(mDeviceLockActivityLauncher);

        // Verify that the view is displayed with the correct layout.
        onView(withId(R.id.history_sync)).check(matches(isDisplayed()));
        if (SigninUtils.shouldShowDualPanesHorizontalLayout(mActivity)) {
            onView(withId(R.id.fullscreen_signin_and_history_sync_landscape))
                    .check(matches(isDisplayed()));
        } else {
            onView(withId(R.id.fullscreen_signin_and_history_sync_portrait))
                    .check(matches(isDisplayed()));
        }

        // Rotate the screen back.
        ActivityTestUtils.rotateActivityToOrientation(
                mActivity, Configuration.ORIENTATION_PORTRAIT);
        onView(withId(R.id.fullscreen_signin_and_history_sync_portrait))
                .check(matches(isDisplayed()));

        // Accept history sync.
        onView(allOf(withId(R.id.button_primary), isCompletelyDisplayed())).perform(click());

        SyncTestUtil.waitForHistorySyncEnabled();

        // Verify that the flow completion callback, which finishes the activity, is called.
        ApplicationTestUtils.waitForActivityState(mActivity, Stage.DESTROYED);
    }

    @Test
    @MediumTest
    // TODO(crbug.com/557319722): Fails on Desktop form factor.
    @DisableIf.Device(DeviceFormFactor.DESKTOP_FREEFORM)
    public void testAddAccount() {
        HistogramWatcher signinFunnelWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Signin.SigninFunnel.FullscreenSigninPromo",
                                SigninFunnelEvent.PROMO_SHOWN_WITH_ACCOUNT,
                                SigninFunnelEvent.CHOOSE_OTHER_ACCOUNT_CLICKED,
                                SigninFunnelEvent.ACCOUNT_PICKER_SHOWN,
                                SigninFunnelEvent.ACCOUNT_PICKER_ADD_ACCOUNT_CLICKED,
                                SigninFunnelEvent.ACCOUNT_ADDED)
                        .build();
        launchActivity();

        // Verify that the fullscreen sign-in promo is shown with the default account.
        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));

        // Add the second account.
        waitForView(withText(TestAccounts.AADC_ADULT_ACCOUNT.getFullName())).click();
        onView(withText(R.string.signin_add_account_to_device)).perform(click());
        mSigninTestRule.setAddAccountFlowResult(TestAccounts.ACCOUNT2);
        waitForView(SigninTestRule.ADD_ACCOUNT_BUTTON_MATCHER).click();

        // Verify that the fullscreen sign-in promo is shown with the newly added account.
        waitForView(withId(R.id.fullscreen_signin));
        waitForView(withText(TestAccounts.ACCOUNT2.getFullName()));
        signinFunnelWatcher.assertExpected();
    }

    @Test
    @MediumTest
    @DisableIf.Device(DeviceFormFactor.DESKTOP_FREEFORM) // crbug.com/511288677
    public void testBackPress() {
        mBlankUiActivityTestRule.launchActivity(null);
        when(mHistorySyncHelperMock.shouldDisplayHistorySync()).thenReturn(true);

        launchActivity();

        // Verify that the fullscreen sign-in promo is shown and accept.
        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));
        onView(withId(R.id.signin_fre_continue_button)).perform(scrollTo(), click());
        SigninTestUtil.completeDeviceLockIfOnAutomotive(mDeviceLockActivityLauncher);
        mSigninTestRule.waitForSignin(TestAccounts.AADC_ADULT_ACCOUNT);

        // Verify that the history opt-in dialog is shown press back.
        onView(withId(R.id.history_sync)).check(matches(isDisplayed()));
        Espresso.pressBack();

        // Verify that the fullscreen sign-in promo is shown and press back again.
        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));
        Espresso.pressBack();

        // Verify that the flow completion callback, which finishes the activity, is called and that
        // the user was signed out.
        ApplicationTestUtils.waitForActivityState(mActivity, Stage.DESTROYED);
        assertFalse(SyncTestUtil.isHistorySyncEnabled());
        Assert.assertNull(mSigninTestRule.getPrimaryAccount());
    }

    @Test
    @MediumTest
    @Add(@Item(key = "BrowserSignin", string = "2"))
    public void testBackPressWhenSigninIsForcedByPolicy() {
        mBlankUiActivityTestRule.launchActivity(null);

        launchActivity();

        // Verify that the fullscreen sign-in promo is shown and press back.
        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));
        Espresso.pressBack();

        // The backpress should be ignored, verify that the fullscreen sign-in promo is still
        // displayed.
        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));
    }

    @Test
    @MediumTest
    public void testUserAlreadySignedIn_backpress_historySyncOptional() {
        NativeLibraryTestUtils.loadNativeLibraryAndInitBrowserProcess();
        mBlankUiActivityTestRule.launchActivity(null);
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);
        when(mHistorySyncHelperMock.shouldDisplayHistorySync()).thenReturn(true);

        launchActivity(/* shouldReplaceProgressBars= */ false);

        // Verify that the history opt-in dialog is shown and press back.
        onView(withId(R.id.history_sync)).check(matches(isDisplayed()));
        Espresso.pressBack();

        // Verify that the flow completion callback, which finishes the activity, is called and that
        // history sync was not enabled.
        ApplicationTestUtils.waitForActivityState(mActivity, Stage.DESTROYED);
        assertFalse(SyncTestUtil.isHistorySyncEnabled());
        Assert.assertNotNull(mSigninTestRule.getPrimaryAccount());
    }

    @Test
    @LargeTest
    @Policies.Add({@Policies.Item(key = "RandomPolicy", string = "true")})
    public void testSigninDisabledByPolicy() {
        HistogramWatcher policyLoadedHistogram =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.Timestamps.Android.Fullscreen.PoliciesLoaded");
        launchActivity();

        // Verify that the fullscreen sign-in promo is shown.
        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));
        // Management notice shouldn't be shown in the upgrade promo.
        onView(withId(R.id.fre_browser_managed_by)).check(matches(not(isDisplayed())));
        policyLoadedHistogram.assertExpected();
    }

    @Test
    @LargeTest
    @Policies.Add({@Policies.Item(key = "BrowserSignin", string = "2")})
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testSigninForcedByPolicy() {
        HistogramWatcher policyLoadedHistogram =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.Timestamps.Android.Fullscreen.PoliciesLoaded");
        mSigninAccessPoint = SigninAccessPoint.FORCED_SIGNIN;
        launchActivity();

        // Verify that the fullscreen sign-in promo is shown.
        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));

        waitForView(withId(R.id.signin_fre_selected_account));
        onView(withId(R.id.signin_fre_selected_account_expand_icon)).check(matches(isDisplayed()));
        onView(
                        allOf(
                                withId(R.id.title),
                                withText(R.string.signin_fre_title_signin_forced_by_policy)))
                .check(matches(isDisplayed()));
        onView(
                        allOf(
                                withId(R.id.subtitle),
                                withText(R.string.signin_fre_subtitle_signin_forced_by_policy)))
                .check(matches(isDisplayed()));
        onView(withId(R.id.signin_fre_continue_button)).check(matches(isDisplayed()));
        onView(withId(R.id.signin_fre_dismiss_button)).check(matches(not(isDisplayed())));
        onView(withId(R.id.signin_fre_footer)).check(matches(not(isDisplayed())));
        onView(withId(R.id.fre_browser_managed_by)).check(matches(isDisplayed()));
        onView(withId(R.id.privacy_disclaimer)).check(matches(isDisplayed()));

        ThreadUtils.runOnUiThread(
                () -> {
                    Assert.assertTrue(
                            ForcedSigninStatusProvider.getForProfile(
                                            mActivity
                                                    .getProfileProviderSupplier()
                                                    .get()
                                                    .getOriginalProfile())
                                    .isForcedSigninShowing());
                });
        policyLoadedHistogram.assertExpected();

        //
        onView(withId(R.id.signin_fre_continue_button)).perform(click());
        SigninTestUtil.completeDeviceLockIfOnAutomotive(mDeviceLockActivityLauncher);
        mSigninTestRule.waitForSignin(TestAccounts.AADC_ADULT_ACCOUNT);
        ThreadUtils.runOnUiThread(
                () -> {
                    Assert.assertFalse(
                            ForcedSigninStatusProvider.getForProfile(
                                            mActivity
                                                    .getProfileProviderSupplier()
                                                    .get()
                                                    .getOriginalProfile())
                                    .isForcedSigninShowing());
                });
    }

    @Test
    @MediumTest
    @SuppressWarnings("unchecked") // hamcrest allOf varargs
    public void testSigninDisabledByConfig() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        FullscreenSigninAndHistorySyncConfig config =
                getDefaultConfigBuilder().shouldDisableSignin(true).build();

        launchActivity(/* shouldReplaceProgressBars= */ true, config);

        waitForView(withText(R.string.continue_button));
        onView(allOf(withId(R.id.title), withText(R.string.fre_welcome)))
                .check(matches(isDisplayed()));
        onView(allOf(withId(R.id.subtitle))).check(matches(not(isDisplayed())));
        onView(withText(TestAccounts.ACCOUNT1.getEmail())).check(doesNotExist());
    }

    @Test
    @LargeTest
    @Feature("RenderTest")
    @Features.EnableFeatures(SigninFeatures.SMART_EMAIL_LINE_BREAKING)
    public void testSigninAndHistorySync() throws Exception {
        when(mHistorySyncHelperMock.shouldDisplayHistorySync()).thenReturn(true);
        FullscreenSigninAndHistorySyncConfig config = getDefaultConfigBuilder().build();

        launchActivity(/* shouldReplaceProgressBars= */ true, config);

        waitForLoadedSignInScreen();
        onView(withId(R.id.signin_fre_continue_button)).perform(scrollTo());

        mRenderTestRule.render(
                mActivityTestRule.getActivity().findViewById(android.R.id.content),
                "fullscreen_signin_and_history_sync_sign_in");

        // Go to the history sync screen and wait for the screen to show fully.
        onView(withId(R.id.signin_fre_continue_button)).perform(scrollTo(), click());
        SigninTestUtil.completeDeviceLockIfOnAutomotive(mDeviceLockActivityLauncher);
        waitForView(withId(R.id.button_primary));

        mRenderTestRule.render(
                mActivityTestRule.getActivity().findViewById(android.R.id.content),
                "fullscreen_signin_and_history_sync_history_sync");
    }

    @Test
    @MediumTest
    @Feature("RenderTest")
    @Features.EnableFeatures(SigninFeatures.SMART_EMAIL_LINE_BREAKING)
    public void testSigninAndHistorySyncCustomization() throws Exception {
        when(mHistorySyncHelperMock.shouldDisplayHistorySync()).thenReturn(true);
        // Create a config which only uses non-default resource values to test customization.
        FullscreenSigninAndHistorySyncConfig config =
                FullscreenSigninAndHistorySyncConfig.builder(
                                "custom title",
                                "custom subtitle",
                                "custom dismiss",
                                "custom history sync title",
                                "custom history sync subtitle")
                        .signinLogoId(R.drawable.ic_globe_24dp)
                        .build();
        launchActivity(/* shouldReplaceProgressBars= */ true, config);

        // Wait for the sign-in screen to show.
        waitForLoadedSignInScreen();

        mRenderTestRule.render(
                mActivityTestRule.getActivity().findViewById(android.R.id.content),
                "fullscreen_signin_and_history_sync_sign_in_customized");

        // Go to the history sync screen and wait for the screen to show fully.
        onView(withId(R.id.signin_fre_continue_button)).perform(scrollTo(), click());
        SigninTestUtil.completeDeviceLockIfOnAutomotive(mDeviceLockActivityLauncher);
        waitForView(withId(R.id.button_primary));

        mRenderTestRule.render(
                mActivityTestRule.getActivity().findViewById(android.R.id.content),
                "fullscreen_signin_and_history_sync_history_sync_customized");
    }

    @Test
    @MediumTest
    public void testWithSelectedAccountEmail_existingAccount() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT2);
        FullscreenSigninAndHistorySyncConfig config =
                getDefaultConfigBuilder()
                        .selectedAccountEmail(TestAccounts.ACCOUNT2.getEmail())
                        .build();

        launchActivity(/* shouldReplaceProgressBars= */ true, config);

        // Verify that the fullscreen sign-in promo is shown with the specified account.
        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));
        waitForView(withText(TestAccounts.ACCOUNT2.getFullName()));
    }

    @Test
    @MediumTest
    @EnableFeatures(SigninFeatures.DISABLE_ADD_ACCOUNT_WHEN_RESTRICTED)
    public void testWithSelectedAccountEmail_existingAccount_addAccountDisabled() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT2);
        mSigninTestRule.setAddingAccountsAllowed(false);
        final FullscreenSigninAndHistorySyncConfig config =
                getDefaultConfigBuilder()
                        .selectedAccountEmail(TestAccounts.ACCOUNT2.getEmail())
                        .build();

        launchActivity(/* shouldReplaceProgressBars= */ true, config);

        // The specified account is on the device, so it doesn't matter that the device doesn't
        // allow adding accounts. The fullscreen sign-in promo is shown with the specified account.
        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));
        waitForView(withText(TestAccounts.ACCOUNT2.getFullName()));
    }

    @Test
    @MediumTest
    @EnableFeatures(SigninFeatures.ENABLE_ACCOUNT_PREVIEW_PREFERRED_ACCOUNT)
    public void testFullscreenSigninWithPreferredAccount_preferredAccountEnabled() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT2);
        AccountPreviewPreference preference =
                new AccountPreviewPreference(
                        TestAccounts.ACCOUNT2.getGaiaId(),
                        new int[] {},
                        SyncEnums.DeviceFormFactor.DEVICE_FORM_FACTOR_UNSPECIFIED);
        when(mAccountPreviewDataServiceMock.getPreferredAccountForSignin()).thenReturn(preference);
        IdentityServicesProvider.setAccountPreviewDataServiceForTesting(
                mAccountPreviewDataServiceMock);

        launchActivity();

        // Since the flag is enabled and Account2 is preferred, it should default to Account2.
        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));
        waitForView(withText(TestAccounts.ACCOUNT2.getFullName()));
    }

    @Test
    @MediumTest
    @EnableFeatures(SigninFeatures.ENABLE_ACCOUNT_PREVIEW_PREFERRED_ACCOUNT)
    public void testFullscreenSigninWithPreferredAccount_noAccountsOnDevice() {
        mSigninTestRule.removeAccount(TestAccounts.AADC_ADULT_ACCOUNT.getId());
        IdentityServicesProvider.setAccountPreviewDataServiceForTesting(
                mAccountPreviewDataServiceMock);

        launchActivity();

        // Since there are no accounts on device, the fullscreen sign-in promo is shown with no
        // selected account.
        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));
        onView(withId(R.id.signin_fre_selected_account)).check(matches(not(isDisplayed())));
        onView(withText(R.string.signin_add_account_to_device)).check(matches(isDisplayed()));
        verify(mAccountPreviewDataServiceMock, never()).getPreferredAccountForSignin();
    }

    @Test
    @MediumTest
    @EnableFeatures(SigninFeatures.ENABLE_ACCOUNT_PREVIEW_PREFERRED_ACCOUNT)
    public void testFullscreenSigninWithPreferredAccount_phoneBookmarks_customSubtitle() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT2);
        AccountPreviewPreference preference =
                new AccountPreviewPreference(
                        TestAccounts.ACCOUNT2.getGaiaId(),
                        new int[] {DataType.BOOKMARKS},
                        SyncEnums.DeviceFormFactor.DEVICE_FORM_FACTOR_PHONE);
        when(mAccountPreviewDataServiceMock.getPreferredAccountForSignin()).thenReturn(preference);
        IdentityServicesProvider.setAccountPreviewDataServiceForTesting(
                mAccountPreviewDataServiceMock);

        launchActivity();

        String deviceName =
                ApplicationProvider.getApplicationContext()
                        .getString(R.string.signin_device_type_phone);
        String expectedSubtitle =
                ApplicationProvider.getApplicationContext()
                        .getString(
                                R.string
                                        .signin_account_picker_bottom_sheet_subtitle_for_device_type_bookmarks,
                                deviceName);
        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));
        waitForView(withText(expectedSubtitle));
    }

    @Test
    @MediumTest
    @EnableFeatures(SigninFeatures.ENABLE_ACCOUNT_PREVIEW_PREFERRED_ACCOUNT)
    public void testFullscreenSigninWithPreferredAccount_desktopPasswords_customSubtitle() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT2);
        AccountPreviewPreference preference =
                new AccountPreviewPreference(
                        TestAccounts.ACCOUNT2.getGaiaId(),
                        new int[] {DataType.PASSWORDS},
                        SyncEnums.DeviceFormFactor.DEVICE_FORM_FACTOR_DESKTOP);
        when(mAccountPreviewDataServiceMock.getPreferredAccountForSignin()).thenReturn(preference);
        IdentityServicesProvider.setAccountPreviewDataServiceForTesting(
                mAccountPreviewDataServiceMock);

        launchActivity();

        String deviceName =
                ApplicationProvider.getApplicationContext()
                        .getString(R.string.signin_device_type_computer);
        String expectedSubtitle =
                ApplicationProvider.getApplicationContext()
                        .getString(
                                R.string
                                        .signin_account_picker_bottom_sheet_subtitle_for_device_type_passwords,
                                deviceName);
        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));
        waitForView(withText(expectedSubtitle));
    }

    @Test
    @MediumTest
    @EnableFeatures(SigninFeatures.ENABLE_ACCOUNT_PREVIEW_PREFERRED_ACCOUNT)
    public void testFullscreenSigninWithPreferredAccount_unspecified_savedInfo_customSubtitle() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT2);
        AccountPreviewPreference preference =
                new AccountPreviewPreference(
                        TestAccounts.ACCOUNT2.getGaiaId(),
                        new int[] {DataType.AUTOFILL},
                        SyncEnums.DeviceFormFactor.DEVICE_FORM_FACTOR_UNSPECIFIED);
        when(mAccountPreviewDataServiceMock.getPreferredAccountForSignin()).thenReturn(preference);
        IdentityServicesProvider.setAccountPreviewDataServiceForTesting(
                mAccountPreviewDataServiceMock);

        launchActivity();

        String expectedSubtitle =
                ApplicationProvider.getApplicationContext()
                        .getString(
                                R.string
                                        .signin_account_picker_bottom_sheet_subtitle_on_all_devices_saved_info);
        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));
        waitForView(withText(expectedSubtitle));
    }

    @Test
    @MediumTest
    @EnableFeatures(SigninFeatures.ENABLE_ACCOUNT_PREVIEW_PREFERRED_ACCOUNT)
    public void
            testFullscreenSigninWithPreferredAccount_specifiedAccountDoesNotUseCustomSubtitle() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT2);
        AccountPreviewPreference preference =
                new AccountPreviewPreference(
                        TestAccounts.ACCOUNT2.getGaiaId(),
                        new int[] {DataType.BOOKMARKS},
                        SyncEnums.DeviceFormFactor.DEVICE_FORM_FACTOR_PHONE);
        lenient()
                .when(mAccountPreviewDataServiceMock.getPreferredAccountForSignin())
                .thenReturn(preference);
        IdentityServicesProvider.setAccountPreviewDataServiceForTesting(
                mAccountPreviewDataServiceMock);

        FullscreenSigninAndHistorySyncConfig config =
                getDefaultConfigBuilder()
                        .selectedAccountEmail(TestAccounts.AADC_ADULT_ACCOUNT.getEmail())
                        .build();
        launchActivity(/* shouldReplaceProgressBars= */ true, config);

        // AADC_ADULT_ACCOUNT is preselected, so the default subtitle should be shown.
        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));
        waitForView(withText(config.signinConfig.subtitle));
        verify(mAccountPreviewDataServiceMock, never()).getPreferredAccountForSignin();
    }

    @Test
    @MediumTest
    @EnableFeatures(SigninFeatures.ENABLE_ACCOUNT_PREVIEW_PREFERRED_ACCOUNT)
    public void testFullscreenSigninWithPreferredAccount_unspecifiedDataType_defaultSubtitle() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT2);
        AccountPreviewPreference preference =
                new AccountPreviewPreference(
                        TestAccounts.ACCOUNT2.getGaiaId(),
                        new int[] {DataType.UNSPECIFIED},
                        SyncEnums.DeviceFormFactor.DEVICE_FORM_FACTOR_PHONE);
        when(mAccountPreviewDataServiceMock.getPreferredAccountForSignin()).thenReturn(preference);
        IdentityServicesProvider.setAccountPreviewDataServiceForTesting(
                mAccountPreviewDataServiceMock);

        FullscreenSigninAndHistorySyncConfig config = getDefaultConfigBuilder().build();
        launchActivity(/* shouldReplaceProgressBars= */ true, config);

        // Subtitle should fall back to default when data type is UNSPECIFIED.
        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));
        waitForView(withText(config.signinConfig.subtitle));
    }

    @Test
    @MediumTest
    @EnableFeatures(SigninFeatures.ENABLE_ACCOUNT_PREVIEW_PREFERRED_ACCOUNT)
    public void testFullscreenSigninWithPreferredAccount_otherAccessPoint_defaultSubtitle() {
        mSigninAccessPoint = SigninAccessPoint.COLLABORATION_JOIN_TAB_GROUP;
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT2);
        AccountPreviewPreference preference =
                new AccountPreviewPreference(
                        TestAccounts.ACCOUNT2.getGaiaId(),
                        new int[] {DataType.BOOKMARKS},
                        SyncEnums.DeviceFormFactor.DEVICE_FORM_FACTOR_PHONE);
        when(mAccountPreviewDataServiceMock.getPreferredAccountForSignin()).thenReturn(preference);
        IdentityServicesProvider.setAccountPreviewDataServiceForTesting(
                mAccountPreviewDataServiceMock);

        FullscreenSigninAndHistorySyncConfig config = getDefaultConfigBuilder().build();
        launchActivity(/* shouldReplaceProgressBars= */ true, config);

        // Access points other than FULLSCREEN_SIGNIN_PROMO should not customize the subtitle.
        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));
        waitForView(withText(config.signinConfig.subtitle));
    }

    @Test
    @MediumTest
    @DisableFeatures(SigninFeatures.ENABLE_ACCOUNT_PREVIEW_PREFERRED_ACCOUNT)
    public void testFullscreenSigninWithPreferredAccount_preferredAccountDisabled() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT2);
        IdentityServicesProvider.setAccountPreviewDataServiceForTesting(
                mAccountPreviewDataServiceMock);

        launchActivity();

        // Since the flag is disabled, it should default to the first account (AADC_ADULT_ACCOUNT).
        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));
        waitForView(withText(TestAccounts.AADC_ADULT_ACCOUNT.getFullName()));
        verify(mAccountPreviewDataServiceMock, never()).getPreferredAccountForSignin();
    }

    @Test
    @MediumTest
    @EnableFeatures(SigninFeatures.ENABLE_ACCOUNT_PREVIEW_PREFERRED_ACCOUNT)
    public void testWithSelectedAccountEmail_existingAccountAndDifferentPreferredAccount() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT2);
        AccountPreviewPreference preference =
                new AccountPreviewPreference(
                        TestAccounts.AADC_ADULT_ACCOUNT.getGaiaId(),
                        new int[] {},
                        SyncEnums.DeviceFormFactor.DEVICE_FORM_FACTOR_UNSPECIFIED);
        lenient()
                .when(mAccountPreviewDataServiceMock.getPreferredAccountForSignin())
                .thenReturn(preference);
        IdentityServicesProvider.setAccountPreviewDataServiceForTesting(
                mAccountPreviewDataServiceMock);

        FullscreenSigninAndHistorySyncConfig config =
                getDefaultConfigBuilder()
                        .selectedAccountEmail(TestAccounts.ACCOUNT2.getEmail())
                        .build();

        launchActivity(/* shouldReplaceProgressBars= */ true, config);

        // Account2 is preselected via config, so it should be displayed even though
        // AADC_ADULT_ACCOUNT is preferred.
        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));
        waitForView(withText(TestAccounts.ACCOUNT2.getFullName()));
    }

    @Test
    @MediumTest
    // TODO(crbug.com/557319722): Fails on Desktop form factor.
    @DisableIf.Device(DeviceFormFactor.DESKTOP_FREEFORM)
    public void testWithSelectedAccountEmail_nonExistingAccount() {
        mSigninTestRule.setAddAccountFlowResult(TestAccounts.ACCOUNT2);
        FullscreenSigninAndHistorySyncConfig config =
                getDefaultConfigBuilder()
                        .selectedAccountEmail(TestAccounts.ACCOUNT2.getEmail())
                        .build();

        // launchActivity() helper is not used as this test starts the add account flow immediately.
        Intent intent =
                SigninAndHistorySyncActivity.createIntentForFullscreenSignin(
                        ApplicationProvider.getApplicationContext(), config, mSigninAccessPoint);
        HistogramWatcher accountAddedHistogram =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Signin.SigninFunnel.FullscreenSigninPromo",
                                SigninFunnelEvent.ACCOUNT_ADDED)
                        .allowExtraRecords("Signin.SigninFunnel.FullscreenSigninPromo")
                        .build();
        mActivity = mActivityTestRule.launchActivity(intent);

        // Brought directly to the add account flow.
        waitForView(SigninTestRule.ADD_ACCOUNT_BUTTON_MATCHER).click();

        // Verify that the fullscreen sign-in promo is shown with the newly added account.
        waitForView(withId(R.id.fullscreen_signin));
        waitForView(withText(TestAccounts.ACCOUNT2.getFullName()));
        accountAddedHistogram.assertExpected();

        // Continuing signs in with the added account and records SIGNED_IN_WITH_ADDED_ACCOUNT.
        replaceProgressBars();
        HistogramWatcher signedInHistogram =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Signin.AccountConsistencyPromoAction",
                                AccountConsistencyPromoAction.SIGNED_IN_WITH_ADDED_ACCOUNT)
                        .expectIntRecord(
                                "Signin.AccountConsistencyPromoAction.SignedInWithAddedAccount",
                                mSigninAccessPoint)
                        .expectIntRecord("Signin.SignIn.Completed", mSigninAccessPoint)
                        .build();
        onView(withId(R.id.signin_fre_continue_button)).perform(scrollTo(), click());
        SigninTestUtil.completeDeviceLockIfOnAutomotive(mDeviceLockActivityLauncher);
        mSigninTestRule.waitForSignin(TestAccounts.ACCOUNT2);
        ApplicationTestUtils.waitForActivityState(mActivity, Stage.DESTROYED);
        signedInHistogram.assertExpected();
    }

    @Test
    @MediumTest
    // TODO(crbug.com/557319722): Fails on Desktop form factor.
    @DisableIf.Device(DeviceFormFactor.DESKTOP_FREEFORM)
    public void testWithSelectedAccountEmail_nonExistingAccount_cancelAddAccount() {
        mSigninTestRule.setAddAccountFlowResult(null);
        FullscreenSigninAndHistorySyncConfig config =
                getDefaultConfigBuilder()
                        .selectedAccountEmail(TestAccounts.ACCOUNT2.getEmail())
                        .build();

        // launchActivity() helper is not used as this test starts the add account flow immediately.
        Intent intent =
                SigninAndHistorySyncActivity.createIntentForFullscreenSignin(
                        ApplicationProvider.getApplicationContext(), config, mSigninAccessPoint);
        mActivity = mActivityTestRule.launchActivity(intent);

        // Brought directly to the add account flow.
        waitForView(SigninTestRule.ADD_ACCOUNT_BUTTON_MATCHER).click();

        // Verify that the flow completion callback, which finishes the activity, is called.
        ApplicationTestUtils.waitForActivityState(mActivity, Stage.DESTROYED);
    }

    @Test
    @MediumTest
    public void testSwitchAccount_signIn() {
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT2);
        FullscreenSigninAndHistorySyncConfig config =
                getSwitchAccountConfigBuilder(TestAccounts.ACCOUNT2.getEmail()).build();

        launchActivity(/* shouldReplaceProgressBars= */ true, config);

        // Verify that the fullscreen sign-in promo is shown with the specified account.
        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));
        waitForView(withText(TestAccounts.ACCOUNT2.getFullName()));

        onView(withId(R.id.signin_fre_continue_button)).perform(scrollTo(), click());
        SigninTestUtil.completeDeviceLockIfOnAutomotive(mDeviceLockActivityLauncher);

        // Verify that the specified account is signed in.
        mSigninTestRule.waitForSignin(TestAccounts.ACCOUNT2);
        ApplicationTestUtils.waitForActivityState(mActivity, Stage.DESTROYED);
        Assert.assertEquals(TestAccounts.ACCOUNT2, mSigninTestRule.getPrimaryAccount());
    }

    @Test
    @MediumTest
    public void testSwitchAccount_dismiss() {
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT2);
        FullscreenSigninAndHistorySyncConfig config =
                getSwitchAccountConfigBuilder(TestAccounts.ACCOUNT2.getEmail()).build();

        launchActivity(/* shouldReplaceProgressBars= */ true, config);

        // Verify that the fullscreen sign-in promo is shown with the specified account.
        onView(withId(R.id.fullscreen_signin)).check(matches(isDisplayed()));
        waitForView(withText(TestAccounts.ACCOUNT2.getFullName()));

        // Dismiss the sign-in screen.
        scrollToAndClick(withId(R.id.signin_fre_dismiss_button));

        // Verify that the user is still signed in.
        ApplicationTestUtils.waitForActivityState(mActivity, Stage.DESTROYED);
        Assert.assertEquals(TestAccounts.ACCOUNT1, mSigninTestRule.getPrimaryAccount());
    }

    private void launchActivity() {
        launchActivity(true);
    }

    private void launchActivity(boolean shouldReplaceProgressBars) {
        FullscreenSigninAndHistorySyncConfig config =
                getDefaultConfigBuilder().historyOptInMode(mHistoryOptInMode).build();
        launchActivity(shouldReplaceProgressBars, config);
    }

    private void launchActivity(
            boolean shouldReplaceProgressBars, FullscreenSigninAndHistorySyncConfig config) {
        HistogramWatcher triggerLayoutInflationHistogram =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.Timestamps.Android.Fullscreen.TriggerLayoutInflation");
        HistogramWatcher activityInflatedHistogram =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.Timestamps.Android.Fullscreen.ActivityInflated");

        Intent intent =
                SigninAndHistorySyncActivity.createIntentForFullscreenSignin(
                        ApplicationProvider.getApplicationContext(), config, mSigninAccessPoint);
        mActivityTestRule.launchActivity(intent);
        mActivity = mActivityTestRule.getActivity();
        triggerLayoutInflationHistogram.assertExpected();

        ApplicationTestUtils.waitForActivityState(mActivity, Stage.RESUMED);
        activityInflatedHistogram.assertExpected();

        if (shouldReplaceProgressBars) {
            replaceProgressBars();
            waitForView(withId(R.id.fre_icon));
        }
    }

    private void replaceProgressBars() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Replace all the progress bars with placeholders. Currently the progress
                    // bar cannot be stopped otherwise due to some espresso issues (see
                    // crbug.com/40144184).
                    ProgressBar nativeAndPolicyProgressSpinner =
                            mActivity.findViewById(
                                    R.id.fre_native_and_policy_load_progress_spinner);
                    nativeAndPolicyProgressSpinner.setIndeterminateDrawable(
                            new ColorDrawable(SemanticColorUtils.getDefaultBgColor(mActivity)));
                    ProgressBar signinProgressSpinner =
                            mActivity.findViewById(R.id.fre_signin_progress_spinner);
                    signinProgressSpinner.setIndeterminateDrawable(
                            new ColorDrawable(SemanticColorUtils.getDefaultBgColor(mActivity)));
                });
    }

    private FullscreenSigninAndHistorySyncConfig.Builder getDefaultConfigBuilder() {
        return FullscreenSigninAndHistorySyncConfig.builder(
                "title", "subtitle", "dismiss", "history sync title", "history sync subtitle");
    }

    private FullscreenSigninAndHistorySyncConfig.Builder getSwitchAccountConfigBuilder(
            String selectedAccountEmail) {
        return FullscreenSigninAndHistorySyncConfig.builderForSwitchAccountFlow(
                "title",
                "subtitle",
                "dismiss",
                "history sync title",
                "history sync subtitle",
                selectedAccountEmail);
    }

    private static void scrollToAndClick(Matcher<View> matcher) {
        var view = waitForView(matcher);
        view.performViewAction(scrollTo());
        view.click();
    }

    private void waitForLoadedSignInScreen() {
        waitForView(withId(R.id.signin_fre_continue_button));
        CriteriaHelper.pollUiThread(
                () -> {
                    for (int viewId : new int[] {R.id.signin_fre_continue_button, R.id.title}) {
                        View view = mActivity.findViewById(viewId);
                        Criteria.checkThat(view, Matchers.notNullValue());
                        Criteria.checkThat(view.isShown(), Matchers.is(true));
                        Criteria.checkThat(view.getTransitionAlpha(), Matchers.is(1.0f));
                        Criteria.checkThat(view.getAlpha(), Matchers.is(1.0f));
                    }
                });
    }
}
