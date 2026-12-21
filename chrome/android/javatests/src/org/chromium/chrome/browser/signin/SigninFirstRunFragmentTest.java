// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.signin;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.Espresso.pressBack;
import static androidx.test.espresso.action.ViewActions.click;
import static androidx.test.espresso.action.ViewActions.scrollTo;
import static androidx.test.espresso.assertion.ViewAssertions.doesNotExist;
import static androidx.test.espresso.assertion.ViewAssertions.matches;
import static androidx.test.espresso.matcher.RootMatchers.isDialog;
import static androidx.test.espresso.matcher.ViewMatchers.hasBackground;
import static androidx.test.espresso.matcher.ViewMatchers.isChecked;
import static androidx.test.espresso.matcher.ViewMatchers.isDisplayed;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.hamcrest.Matchers.allOf;
import static org.hamcrest.Matchers.containsString;
import static org.hamcrest.Matchers.not;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.reset;
import static org.mockito.Mockito.timeout;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.base.test.transit.ViewFinder.waitForView;
import static org.chromium.ui.test.util.MockitoHelper.doCallback;
import static org.chromium.ui.test.util.MockitoHelper.doRunnable;

import android.content.res.Configuration;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.graphics.drawable.BitmapDrawable;
import android.graphics.drawable.Drawable;
import android.text.TextUtils;
import android.view.View;

import androidx.core.graphics.drawable.RoundedBitmapDrawable;
import androidx.test.espresso.ViewAction;
import androidx.test.espresso.ViewInteraction;
import androidx.test.filters.LargeTest;
import androidx.test.filters.MediumTest;

import org.hamcrest.Matcher;
import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.Callback;
import org.chromium.base.Promise;
import org.chromium.base.ThreadUtils;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.params.ParameterAnnotations;
import org.chromium.base.test.params.ParameterizedRunner;
import org.chromium.base.test.transit.ViewElement;
import org.chromium.base.test.transit.ViewFinder;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.Features;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.RequiresRestart;
import org.chromium.base.test.util.Restriction;
import org.chromium.base.test.util.ScalableTimeout;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.firstrun.FirstRunPageDelegate;
import org.chromium.chrome.browser.firstrun.FirstRunStatus;
import org.chromium.chrome.browser.firstrun.FirstRunUtils;
import org.chromium.chrome.browser.firstrun.MobileFreProgress;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.prefs.LocalStatePrefs;
import org.chromium.chrome.browser.privacy.settings.PrivacyPreferencesManagerImpl;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.signin.services.BadgeConfig;
import org.chromium.chrome.browser.signin.services.DisplayableProfileData;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.signin.services.SigninManager.SignInCallback;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninCoordinator;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninLoadPoint;
import org.chromium.chrome.test.ChromeJUnit4RunnerDelegate;
import org.chromium.chrome.test.util.ActivityTestUtils;
import org.chromium.chrome.test.util.browser.signin.SigninTestRule;
import org.chromium.chrome.test.util.browser.signin.SigninTestUtil;
import org.chromium.components.externalauth.ExternalAuthUtils;
import org.chromium.components.policy.EnterpriseInfo;
import org.chromium.components.policy.EnterpriseInfo.OwnedState;
import org.chromium.components.policy.test.FakeEnterpriseInfo;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.signin.base.AccountInfo;
import org.chromium.components.signin.base.CoreAccountInfo;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.signin.identitymanager.IdentityManagerImpl;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.components.signin.test.util.SigninMatchers;
import org.chromium.components.signin.test.util.TestAccounts;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.content_public.browser.test.NativeLibraryTestUtils;
import org.chromium.ui.UiUtils;
import org.chromium.ui.test.util.AutoResetBlankUiTestActivityRule;
import org.chromium.ui.test.util.BlankUiTestActivity;
import org.chromium.ui.test.util.DeviceRestriction;
import org.chromium.ui.test.util.NightModeTestUtils;
import org.chromium.ui.test.util.ViewUtils;

/** Tests for the class {@link SigninFirstRunFragment}. */
@RunWith(ParameterizedRunner.class)
@ParameterAnnotations.UseRunnerDelegate(ChromeJUnit4RunnerDelegate.class)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
@DisableFeatures(ChromeFeatureList.FRE_STRING_CHANGES)
@Batch(Batch.PER_CLASS)
public class SigninFirstRunFragmentTest {
    /** This class is used to test {@link SigninFirstRunFragment}. */
    public static class CustomSigninFirstRunFragment extends SigninFirstRunFragment {
        private FirstRunPageDelegate mFirstRunPageDelegate;

        @Override
        public FirstRunPageDelegate getPageDelegate() {
            return mFirstRunPageDelegate;
        }

        void setPageDelegate(FirstRunPageDelegate delegate) {
            mFirstRunPageDelegate = delegate;
        }
    }

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule(order = 0)
    public final SigninTestRule mSigninTestRule = SigninTestRule.createWithCleanups();

    @Rule(order = 1)
    public final AutoResetBlankUiTestActivityRule mActivityTestRule =
            new AutoResetBlankUiTestActivityRule();

    @Mock private ExternalAuthUtils mExternalAuthUtilsMock;
    @Mock private FirstRunPageDelegate mFirstRunPageDelegateMock;
    @Mock private PolicyLoadListener mPolicyLoadListenerMock;
    private SettableMonotonicObservableSupplier<Boolean> mChildAccountStatusSupplier;
    @Mock private SigninManager mSigninManagerMock;
    @Captor private ArgumentCaptor<Callback<Boolean>> mCallbackCaptor;
    @Mock private PrivacyPreferencesManagerImpl mPrivacyPreferencesManagerMock;
    @Mock private ProfileProvider mProfileProvider;

    private Promise<Void> mNativeInitializationPromise;
    private final FakeEnterpriseInfo mFakeEnterpriseInfo = new FakeEnterpriseInfo();
    private CustomSigninFirstRunFragment mFragment;

    @ParameterAnnotations.UseMethodParameterBefore(NightModeTestUtils.NightModeParams.class)
    public void setupNightMode(boolean nightModeEnabled) {
        mActivityTestRule.setNightModeEnabled(nightModeEnabled);
    }

    @Before
    public void setUp() {
        FirstRunStatus.setFirstRunTriggeredForTesting(true);

        // SigninTestRule requires access to Profile which in turn requires browser process to be
        // initialized. Calling this method in #setUpBeforeActivityLaunched() method causes a
        // crash.
        NativeLibraryTestUtils.loadNativeLibraryAndInitBrowserProcess();

        when(mExternalAuthUtilsMock.canUseGooglePlayServices()).thenReturn(true);
        ExternalAuthUtils.setInstanceForTesting(mExternalAuthUtilsMock);
        EnterpriseInfo.setInstanceForTest(mFakeEnterpriseInfo);
        mFakeEnterpriseInfo.initialize(
                new OwnedState(/* isDeviceOwned= */ false, /* isProfileOwned= */ false));
        FirstRunUtils.setDisableDelayOnExitFreForTest(true);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mNativeInitializationPromise = new Promise<>();
                    mNativeInitializationPromise.fulfill(null);
                    // Initially return an unfulfilled promise so that the loading will not be
                    // skipped.Then use thenAnswer in case mNativeSideIsInitialized is changed in
                    // some tests.
                    when(mFirstRunPageDelegateMock.getNativeInitializationPromise())
                            .thenReturn(new Promise<>())
                            .thenAnswer(ignored -> mNativeInitializationPromise);
                });

        when(mPolicyLoadListenerMock.get()).thenReturn(false);
        when(mFirstRunPageDelegateMock.getPolicyLoadListener()).thenReturn(mPolicyLoadListenerMock);
        mChildAccountStatusSupplier =
                ThreadUtils.runOnUiThreadBlocking(() -> ObservableSuppliers.createMonotonic(false));
        when(mFirstRunPageDelegateMock.getChildAccountStatusSupplier())
                .thenReturn(mChildAccountStatusSupplier);
        when(mFirstRunPageDelegateMock.isLaunchedFromCct()).thenReturn(false);

        OneshotSupplierImpl<ProfileProvider> profileSupplier =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            OneshotSupplierImpl<ProfileProvider> supplier =
                                    new OneshotSupplierImpl<>();
                            when(mProfileProvider.getOriginalProfile())
                                    .thenReturn(ProfileManager.getLastUsedRegularProfile());
                            supplier.set(mProfileProvider);
                            return supplier;
                        });
        when(mFirstRunPageDelegateMock.getProfileProviderSupplier()).thenReturn(profileSupplier);

        mActivityTestRule.launchActivity(null);
        mFragment = new CustomSigninFirstRunFragment();
        mFragment.setPageDelegate(mFirstRunPageDelegateMock);

        // Disable animations by default.
        FullscreenSigninCoordinator.disableAnimationsForTesting();
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PrefService prefService =
                            UserPrefs.get(ProfileManager.getLastUsedRegularProfile());
                    prefService.clearPref(Pref.SIGNIN_ALLOWED);
                    LocalStatePrefs.get().clearPref(Pref.FORCE_BROWSER_SIGNIN);
                });
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testFragmentWhenAddingAccountDynamically() {
        launchActivityWithFragment();
        Assert.assertFalse(
                mFragment.getView().findViewById(R.id.signin_fre_selected_account).isShown());
        onScrollToView(withText(R.string.signin_add_account_to_device))
                .check(matches(isDisplayed()));
        onScrollToView(withId(R.id.signin_fre_dismiss_button)).check(matches(isDisplayed()));

        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);

        checkFragmentWithSelectedAccount(TestAccounts.ACCOUNT1);
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testFragmentWithDismissButtonText() {
        launchActivityWithFragment();
        onView(withText(R.string.signin_fre_stay_signed_out_button)).check(matches(isDisplayed()));
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testFragmentWhenAddingChildAccountDynamically() {
        launchActivityWithFragment();
        onScrollToView(withText(R.string.signin_add_account_to_device))
                .check(matches(isDisplayed()));
        onScrollToView(withId(R.id.signin_fre_dismiss_button)).check(matches(isDisplayed()));

        mSigninTestRule.addAccount(TestAccounts.CHILD_ACCOUNT);
        when(mPolicyLoadListenerMock.get()).thenReturn(true);

        checkFragmentWithChildAccount(
                /* hasDisplayableFullName= */ true,
                /* hasDisplayableEmail= */ true,
                TestAccounts.CHILD_ACCOUNT);
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testFragmentWhenRemovingChildAccountDynamically() {
        mSigninTestRule.addAccount(TestAccounts.CHILD_ACCOUNT);
        launchActivityWithFragment();
        checkFragmentWithChildAccount(true, true, TestAccounts.CHILD_ACCOUNT);

        mSigninTestRule.removeAccount(TestAccounts.CHILD_ACCOUNT.getId());

        CriteriaHelper.pollUiThread(
                () -> {
                    return !mFragment
                            .getView()
                            .findViewById(R.id.signin_fre_selected_account)
                            .isShown();
                });
        onView(withText(R.string.signin_add_account_to_device)).check(matches(isDisplayed()));
        onView(withId(R.id.signin_fre_dismiss_button)).check(matches(isDisplayed()));
        onView(withId(R.id.signin_fre_footer)).check(matches(isDisplayed()));
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testFragmentWhenDefaultAccountIsRemoved() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        mSigninTestRule.addAccount(TestAccounts.TEST_ACCOUNT_NO_NAME);
        launchActivityWithFragment();

        mSigninTestRule.removeAccount(TestAccounts.ACCOUNT1.getId());

        checkFragmentWithSelectedAccount(TestAccounts.TEST_ACCOUNT_NO_NAME);
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testRemovingAllAccountsDismissesAccountPickerDialog() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        launchActivityWithFragment();
        checkFragmentWithSelectedAccount(TestAccounts.ACCOUNT1);
        onView(withText(TestAccounts.ACCOUNT1.getFullName())).perform(click());
        onView(withText(R.string.signin_account_picker_dialog_title))
                .inRoot(isDialog())
                .check(matches(isDisplayed()));

        mSigninTestRule.removeAccount(TestAccounts.ACCOUNT1.getId());

        onView(withText(R.string.signin_account_picker_dialog_title)).check(doesNotExist());
        onView(withText(R.string.signin_add_account_to_device)).check(matches(isDisplayed()));
        onView(withId(R.id.signin_fre_dismiss_button)).check(matches(isDisplayed()));
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testFragmentWithDefaultAccount() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        HistogramWatcher accountStartedHistogram =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.SignIn.Started", SigninAccessPoint.START_PAGE);
        launchActivityWithFragment();

        accountStartedHistogram.assertExpected();
        checkFragmentWithSelectedAccount(TestAccounts.ACCOUNT1);
        onView(withId(R.id.fre_browser_managed_by)).check(matches(not(isDisplayed())));
    }

    @Test
    @MediumTest
    public void testFragmentWhenCannotUseGooglePlayService() {
        when(mExternalAuthUtilsMock.canUseGooglePlayServices()).thenReturn(false);

        launchActivityWithFragment();

        CriteriaHelper.pollUiThread(
                () -> {
                    return !mFragment
                            .getView()
                            .findViewById(R.id.signin_fre_selected_account)
                            .isShown();
                });
        waitForView(withText(R.string.continue_button));
        onView(withId(R.id.signin_fre_dismiss_button)).check(matches(not(isDisplayed())));
        waitForView(withId(R.id.signin_fre_footer));
    }

    @Test
    @MediumTest
    @EnableFeatures(SigninFeatures.DISABLE_ADD_ACCOUNT_WHEN_RESTRICTED)
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testFragmentWhenNoAccountsAndAddingBlocked() {
        mSigninTestRule.setAddingAccountsAllowed(false);

        launchActivityWithFragment();

        // The first run shows its welcome screen without sign-in, like when Google Play services
        // can't be used.
        waitForView(withText(R.string.fre_welcome));
        waitForView(withText(R.string.continue_button));
        onView(withId(R.id.signin_fre_selected_account)).check(matches(not(isDisplayed())));
        onView(withId(R.id.signin_fre_dismiss_button)).check(matches(not(isDisplayed())));
        waitForView(withId(R.id.signin_fre_footer));
    }

    @Test
    @MediumTest
    @EnableFeatures(SigninFeatures.DISABLE_ADD_ACCOUNT_WHEN_RESTRICTED)
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testFragmentWithDefaultAccountWhenAddingBlocked() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        mSigninTestRule.setAddingAccountsAllowed(false);

        launchActivityWithFragment();

        // The device has an account to sign in with, so the screen doesn't change.
        checkFragmentWithSelectedAccount(TestAccounts.ACCOUNT1);
    }

    @Test
    @MediumTest
    public void testFragmentWhenSigninIsDisabledByPolicy() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PrefService prefService =
                            UserPrefs.get(ProfileManager.getLastUsedRegularProfile());
                    prefService.setBoolean(Pref.SIGNIN_ALLOWED, false);
                });
        when(mPolicyLoadListenerMock.get()).thenReturn(true);
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);

        launchActivityWithFragment();

        checkFragmentWhenSigninIsDisabledByPolicy();
    }

    @Test
    @LargeTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testFragmentWhenSigninIsForcedByPolicy() {
        // TODO(crbug.com/481972235): Replace this by The {@link @Policies.Add} annotation.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PrefService prefService = LocalStatePrefs.get();
                    prefService.setBoolean(Pref.FORCE_BROWSER_SIGNIN, true);
                });
        when(mPolicyLoadListenerMock.get()).thenReturn(true);
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);

        launchActivityWithFragment();

        final String continueAsButtonText =
                getContinueAsButtonText(TestAccounts.ACCOUNT1, /* hasDisplayableFullName= */ true);
        checkFragmentWhenSigninIsForcedByPolicy(continueAsButtonText);

        clickContinueButton(continueAsButtonText);
        verify(mFirstRunPageDelegateMock).acceptTermsOfService(true);
        mSigninTestRule.waitForSignin(TestAccounts.ACCOUNT1);
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testFragmentWhenSigninErrorOccurs() {
        IdentityServicesProvider.setSigninManagerForTesting(mSigninManagerMock);
        when(mSigninManagerMock.isSigninSupported(anyBoolean())).thenReturn(true);
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        doCallback(/* index= */ 2, (SignInCallback callback) -> callback.onSignInAborted())
                .when(mSigninManagerMock)
                .signin(eq(TestAccounts.ACCOUNT1), anyInt(), any());
        doCallback(/* index= */ 1, (Callback<Boolean> callback) -> callback.onResult(false))
                .when(mSigninManagerMock)
                .isAccountManaged(eq(TestAccounts.ACCOUNT1), any());
        launchActivityWithFragment();
        checkFragmentWithSelectedAccount(TestAccounts.ACCOUNT1);

        final String continueAsText =
                mActivityTestRule
                        .getActivity()
                        .getString(
                                R.string.sync_promo_continue_as,
                                TestAccounts.ACCOUNT1.getGivenName());
        clickContinueButton(continueAsText);

        verify(mFirstRunPageDelegateMock).acceptTermsOfService(true);
        verify(mFirstRunPageDelegateMock, never()).advanceToNextPage();
        // TODO(crbug.com/40790332): For now we enable the buttons again to not block the users from
        // continuing to the next page. Should show a dialog with the signin error.
        checkFragmentWithSelectedAccount(TestAccounts.ACCOUNT1);

        // Clicking continue again should retry sign-in and succeed once the error clears.
        doCallback(/* index= */ 2, (SignInCallback callback) -> callback.onSignInComplete())
                .when(mSigninManagerMock)
                .signin(eq(TestAccounts.ACCOUNT1), anyInt(), any());
        clickContinueButton(continueAsText);
        verify(mFirstRunPageDelegateMock).advanceToNextPage();
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    @EnableFeatures(ChromeFeatureList.ANDROID_NEW_MANAGEMENT_NOTICE)
    public void testManagementNoticeAccepted() {
        setUpManagedAccountSignin();
        launchActivityWithFragment();
        checkFragmentWithSelectedAccount(TestAccounts.MANAGED_ACCOUNT);

        clickContinueButton(getContinueAsButtonText(TestAccounts.MANAGED_ACCOUNT, true));
        checkManagementNoticeIsDisplayed();

        onView(withId(R.id.disclaimer_accept_button)).perform(click());

        onView(withId(R.id.disclaimer_title)).check(doesNotExist());
        verify(mSigninManagerMock).setUserAcceptedAccountManagement(true);
        verify(mSigninManagerMock)
                .signin(eq(TestAccounts.MANAGED_ACCOUNT), anyInt(), any(SignInCallback.class));
        verify(mFirstRunPageDelegateMock).acceptTermsOfService(true);
        waitForEvent(mFirstRunPageDelegateMock).advanceToNextPage();
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    @EnableFeatures(ChromeFeatureList.ANDROID_NEW_MANAGEMENT_NOTICE)
    public void testManagementNoticeDeclined() {
        setUpManagedAccountSignin();
        launchActivityWithFragment();
        checkFragmentWithSelectedAccount(TestAccounts.MANAGED_ACCOUNT);

        clickContinueButton(getContinueAsButtonText(TestAccounts.MANAGED_ACCOUNT, true));
        checkManagementNoticeIsDisplayed();

        onView(withId(R.id.disclaimer_cancel_button)).perform(click());

        // Declining the notice should abort the sign-in and bring back the main FRE view.
        onView(withId(R.id.disclaimer_title)).check(doesNotExist());
        verify(mSigninManagerMock, never()).setUserAcceptedAccountManagement(true);
        verify(mSigninManagerMock, never()).signin(any(), anyInt(), any());
        verify(mFirstRunPageDelegateMock, never()).advanceToNextPage();
        checkFragmentWithSelectedAccount(TestAccounts.MANAGED_ACCOUNT);
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    @EnableFeatures(ChromeFeatureList.ANDROID_NEW_MANAGEMENT_NOTICE)
    public void testManagementNoticeDismissedWithBackPress() {
        setUpManagedAccountSignin();
        launchActivityWithFragment();
        checkFragmentWithSelectedAccount(TestAccounts.MANAGED_ACCOUNT);

        clickContinueButton(getContinueAsButtonText(TestAccounts.MANAGED_ACCOUNT, true));
        checkManagementNoticeIsDisplayed();

        pressBack();

        // Back press should be treated as declining the notice: the sign-in is aborted and the
        // main FRE view is brought back.
        onView(withId(R.id.disclaimer_title)).check(doesNotExist());
        verify(mSigninManagerMock, never()).setUserAcceptedAccountManagement(true);
        verify(mSigninManagerMock, never()).signin(any(), anyInt(), any());
        verify(mFirstRunPageDelegateMock, never()).advanceToNextPage();
        checkFragmentWithSelectedAccount(TestAccounts.MANAGED_ACCOUNT);
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    @EnableFeatures(ChromeFeatureList.ANDROID_NEW_MANAGEMENT_NOTICE)
    public void testManagementNoticeLearnMoreLinkClicked() {
        setUpManagedAccountSignin();
        launchActivityWithFragment();
        checkFragmentWithSelectedAccount(TestAccounts.MANAGED_ACCOUNT);

        clickContinueButton(getContinueAsButtonText(TestAccounts.MANAGED_ACCOUNT, true));
        checkManagementNoticeIsDisplayed();

        onView(withId(R.id.disclaimer_footer)).perform(ViewUtils.clickOnClickableSpan(0));

        // The exact URL is verified in EnterpriseSignalsDisclaimerMediatorUnitTest.
        verify(mFirstRunPageDelegateMock).showInfoPage(anyString());
        checkManagementNoticeIsDisplayed();
        verify(mSigninManagerMock, never()).signin(any(), anyInt(), any());
    }

    @Test
    @MediumTest
    public void testFragmentWhenAddingAccountDynamicallyAndSigninIsDisabledByPolicy() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PrefService prefService =
                            UserPrefs.get(ProfileManager.getLastUsedRegularProfile());
                    prefService.setBoolean(Pref.SIGNIN_ALLOWED, false);
                });
        when(mPolicyLoadListenerMock.get()).thenReturn(true);
        launchActivityWithFragment();
        checkFragmentWhenSigninIsDisabledByPolicy();

        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);

        checkFragmentWhenSigninIsDisabledByPolicy();
    }

    @Test
    @MediumTest
    public void testContinueButtonWhenCannotUseGooglePlayService() {
        when(mExternalAuthUtilsMock.canUseGooglePlayServices()).thenReturn(false);
        launchActivityWithFragment();
        ViewFinder.waitForNoView(withId(R.id.signin_fre_selected_account));

        onScrollToView(withText(R.string.continue_button)).perform(click());

        verify(mFirstRunPageDelegateMock).acceptTermsOfService(true);
        verify(mFirstRunPageDelegateMock).advanceToNextPage();
        verify(mFirstRunPageDelegateMock, never()).recordFreProgressHistogram(anyInt());
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testFragmentWhenChoosingAnotherAccount() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        mSigninTestRule.addAccount(TestAccounts.TEST_ACCOUNT_NO_NAME);
        launchActivityWithFragment();
        checkFragmentWithSelectedAccount(TestAccounts.ACCOUNT1);

        onView(SigninMatchers.withFormattedEmailText(TestAccounts.ACCOUNT1.getEmail()))
                .perform(click());
        onView(SigninMatchers.withFormattedEmailText(TestAccounts.TEST_ACCOUNT_NO_NAME.getEmail()))
                .inRoot(isDialog())
                .perform(click());

        checkFragmentWithSelectedAccount(TestAccounts.TEST_ACCOUNT_NO_NAME);
        onView(withId(R.id.fre_browser_managed_by)).check(matches(not(isDisplayed())));
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testFragmentWhenChoosingAnotherAccountViaExpandIcon() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        mSigninTestRule.addAccount(TestAccounts.TEST_ACCOUNT_NO_NAME);
        launchActivityWithFragment();
        checkFragmentWithSelectedAccount(TestAccounts.ACCOUNT1);

        // The expand icon has no click listener of its own. Click the icon to check that the
        // click reaches the selected account row, which opens the account picker.
        onScrollToView(withId(R.id.signin_fre_selected_account_expand_icon)).perform(click());
        onView(SigninMatchers.withFormattedEmailText(TestAccounts.TEST_ACCOUNT_NO_NAME.getEmail()))
                .inRoot(isDialog())
                .perform(click());

        checkFragmentWithSelectedAccount(TestAccounts.TEST_ACCOUNT_NO_NAME);
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testFragmentWithDefaultAccountWhenPolicyAvailableOnDevice() {
        when(mPolicyLoadListenerMock.get()).thenReturn(true);
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);

        launchActivityWithFragment();

        checkFragmentWithSelectedAccount(
                TestAccounts.ACCOUNT1,
                /* shouldShowSubtitle= */ false,
                FullscreenSigninLoadPoint.NATIVE_INITIALIZATION);
        onView(withId(R.id.fre_browser_managed_by)).check(matches(isDisplayed()));
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testFragmentWithChildAccount() {
        mSigninTestRule.addAccount(TestAccounts.CHILD_ACCOUNT);

        launchActivityWithFragment();
        checkFragmentWithChildAccount(
                /* hasDisplayableFullName= */ true,
                /* hasDisplayableEmail= */ true,
                TestAccounts.CHILD_ACCOUNT);
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testFragmentWithChildAccountWithNonDisplayableAccountEmail() {
        mSigninTestRule.addAccount(TestAccounts.CHILD_ACCOUNT_NON_DISPLAYABLE_EMAIL);

        launchActivityWithFragment();

        checkFragmentWithChildAccount(
                /* hasDisplayableFullName= */ true,
                /* hasDisplayableEmail= */ false,
                TestAccounts.CHILD_ACCOUNT_NON_DISPLAYABLE_EMAIL);
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testFragmentWithChildAccountWithNonDisplayableAccountEmailWithEmptyDisplayName() {
        mSigninTestRule.addAccount(TestAccounts.CHILD_ACCOUNT_NON_DISPLAYABLE_EMAIL_AND_NO_NAME);

        launchActivityWithFragment();

        checkFragmentWithChildAccount(
                /* hasDisplayableFullName= */ false,
                /* hasDisplayableEmail= */ false,
                TestAccounts.CHILD_ACCOUNT_NON_DISPLAYABLE_EMAIL_AND_NO_NAME);
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testSigninWithDefaultAccount() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        launchActivityWithFragment();
        final String continueAsText =
                mActivityTestRule
                        .getActivity()
                        .getString(
                                R.string.sync_promo_continue_as,
                                TestAccounts.ACCOUNT1.getGivenName());

        onScrollToView(withText(continueAsText)).perform(click());
        // ToS should be accepted right away, without waiting for the sign-in to complete.
        verify(mFirstRunPageDelegateMock).acceptTermsOfService(true);

        CriteriaHelper.pollUiThread(
                () -> {
                    return IdentityServicesProvider.get()
                            .getIdentityManager(ProfileManager.getLastUsedRegularProfile())
                            .hasPrimaryAccount();
                });
        final CoreAccountInfo primaryAccount = mSigninTestRule.getPrimaryAccount();
        Assert.assertEquals(TestAccounts.ACCOUNT1.getEmail(), primaryAccount.getEmail());
        // Sign-in has completed, so the FRE should advance to the next page.
        verify(mFirstRunPageDelegateMock).advanceToNextPage();
        verify(mFirstRunPageDelegateMock)
                .recordFreProgressHistogram(MobileFreProgress.WELCOME_SIGNIN_WITH_DEFAULT_ACCOUNT);
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testSigninAnimationWithLargeProfilePicture() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        launchActivityWithFragment();

        final String continueAsText =
                mActivityTestRule
                        .getActivity()
                        .getString(
                                R.string.sync_promo_continue_as,
                                TestAccounts.ACCOUNT1.getGivenName());

        onScrollToView(withText(continueAsText)).perform(click());

        // Verify that the title changed to the "signed in" title (part of the animation).
        final String signedInTitle =
                mActivityTestRule
                        .getActivity()
                        .getString(
                                R.string.signed_in_fre_title, TestAccounts.ACCOUNT1.getGivenName());
        onView(allOf(withId(R.id.title), withText(signedInTitle))).check(matches(isDisplayed()));

        // Verify that the profile picture in the model has the correct (large) size.
        CriteriaHelper.pollUiThread(
                () -> {
                    Drawable profilePicture = mFragment.getProfilePictureForTesting();
                    if (profilePicture == null) return false;

                    // Large avatar size is 110dp.
                    int expectedSize =
                            mFragment
                                    .getResources()
                                    .getDimensionPixelSize(
                                            R.dimen.fullscreen_signin_logo_default_height);
                    return profilePicture.getIntrinsicWidth() == expectedSize
                            && profilePicture.getIntrinsicHeight() == expectedSize;
                });

        // Sign-in should complete and advance to the next page.
        verify(mFirstRunPageDelegateMock, timeout(ScalableTimeout.scaleTimeout(2000)))
                .advanceToNextPage();
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testProfilePictureUpdateWithChildBadge() {
        launchActivityWithFragment();

        // Add a child account.
        mSigninTestRule.addAccount(TestAccounts.CHILD_ACCOUNT);
        when(mPolicyLoadListenerMock.get()).thenReturn(true);

        // Verify that both caches have the correct badge config.
        CriteriaHelper.pollUiThread(
                () -> {
                    // Check animation cache (large badge).
                    BadgeConfig animationBadgeConfig =
                            mFragment.getSigninAnimationBadgeConfigForTesting();
                    BadgeConfig expectedAnimationBadgeConfig =
                            BadgeConfig.create(R.drawable.ic_account_child_40dp)
                                    .withLargeChildAccountConfig()
                                    .build(mFragment.getContext());

                    if (!expectedAnimationBadgeConfig.equals(animationBadgeConfig)) {
                        return false;
                    }

                    // Check continue button cache (default badge).
                    BadgeConfig continueBadgeConfig =
                            mFragment.getContinueButtonBadgeConfigForTesting();
                    BadgeConfig expectedContinueBadgeConfig =
                            BadgeConfig.create(R.drawable.ic_account_child_20dp)
                                    .withDefaultSizeChildAccountConfig()
                                    .build(mFragment.getContext());
                    return expectedContinueBadgeConfig.equals(continueBadgeConfig);
                });
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testProfilePictureUpdateBeforeAnimationStarts() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        launchActivityWithFragment();

        // Wait for the selected account to become visible.
        waitForView(SigninMatchers.withFormattedEmailText(TestAccounts.ACCOUNT1.getEmail()));

        // Update account info with a new image (RED).
        mSigninTestRule.updateAccount(
                new AccountInfo.Builder(TestAccounts.ACCOUNT1)
                        .accountImage(UiUtils.createBitmap(100, Color.RED))
                        .build());

        // Verify that the profile picture in the model is NOT updated yet (since animation hasn't
        // started). It should still be the Chrome logo.
        onView(withId(R.id.fre_icon)).check(matches(isDisplayed()));

        // Check that the title is still the default one.
        onView(allOf(withId(R.id.title), withText(R.string.signin_fre_title)))
                .check(matches(isDisplayed()));
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testProfilePictureUpdateAfterAnimationStarted() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        launchActivityWithFragment();

        // Wait for the selected account to become visible.
        waitForView(SigninMatchers.withFormattedEmailText(TestAccounts.ACCOUNT1.getEmail()));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Mock that animation has started.
                    mFragment.setStartAnimationForTesting(true);
                });

        // Update account info with a new image (RED) and name.
        AccountInfo updatedAccount =
                new AccountInfo.Builder(TestAccounts.ACCOUNT1)
                        .fullName("Updated Name")
                        .givenName("Updated")
                        .accountImage(UiUtils.createBitmap(100, Color.RED))
                        .build();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    IdentityManager identityManager =
                            IdentityServicesProvider.get()
                                    .getIdentityManager(ProfileManager.getLastUsedRegularProfile());
                    // Notify observers that the extended account info has changed.
                    ((IdentityManagerImpl) identityManager)
                            .onExtendedAccountInfoUpdated(updatedAccount);
                });

        // Verify that the profile picture and name in the model are updated.
        CriteriaHelper.pollUiThread(
                () -> {
                    Drawable profilePicture = mFragment.getProfilePictureForTesting();
                    Bitmap bitmap = null;
                    if (profilePicture instanceof BitmapDrawable) {
                        bitmap = ((BitmapDrawable) profilePicture).getBitmap();
                    } else if (profilePicture instanceof RoundedBitmapDrawable) {
                        bitmap = ((RoundedBitmapDrawable) profilePicture).getBitmap();
                    } else {
                        return false;
                    }

                    // Check a pixel in the middle to see if it's RED.
                    return bitmap.getPixel(bitmap.getWidth() / 2, bitmap.getHeight() / 2)
                            == Color.RED;
                },
                ScalableTimeout.scaleTimeout(10000),
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);

        // Check that the continue button text is updated with the new name.
        waitForView(withId(R.id.signin_fre_continue_button), withText(containsString("Updated")));
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testSigninWithNonDefaultAccount() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        mSigninTestRule.addAccount(TestAccounts.TEST_ACCOUNT_NO_NAME);
        launchActivityWithFragment();
        onScrollToView(SigninMatchers.withFormattedEmailText(TestAccounts.ACCOUNT1.getEmail()))
                .perform(click());
        onView(SigninMatchers.withFormattedEmailText(TestAccounts.TEST_ACCOUNT_NO_NAME.getEmail()))
                .inRoot(isDialog())
                .perform(click());
        final String continueAsText =
                mActivityTestRule
                        .getActivity()
                        .getString(
                                R.string.sync_promo_continue_as,
                                TestAccounts.TEST_ACCOUNT_NO_NAME.getEmail());

        onScrollToView(withText(continueAsText)).perform(click());

        CriteriaHelper.pollUiThread(
                () -> {
                    return IdentityServicesProvider.get()
                            .getIdentityManager(ProfileManager.getLastUsedRegularProfile())
                            .hasPrimaryAccount();
                });
        final CoreAccountInfo primaryAccount = mSigninTestRule.getPrimaryAccount();
        Assert.assertEquals(
                TestAccounts.TEST_ACCOUNT_NO_NAME.getEmail(), primaryAccount.getEmail());
        verify(mFirstRunPageDelegateMock)
                .recordFreProgressHistogram(
                        MobileFreProgress.WELCOME_SIGNIN_WITH_NON_DEFAULT_ACCOUNT);
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testContinueButtonWithAnAccountOtherThanTheSignedInAccount() {
        final AccountInfo targetPrimaryAccount = TestAccounts.ACCOUNT1;
        final AccountInfo primaryAccount = TestAccounts.ACCOUNT2;
        mSigninTestRule.addAccount(targetPrimaryAccount);
        mSigninTestRule.addAccountThenSignin(primaryAccount);
        Assert.assertNotEquals(
                "The primary account should be a different account!",
                targetPrimaryAccount.getEmail(),
                primaryAccount.getEmail());
        launchActivityWithFragment();

        final String continueAsText =
                mActivityTestRule
                        .getActivity()
                        .getString(
                                R.string.sync_promo_continue_as,
                                targetPrimaryAccount.getGivenName());
        onScrollToView(withText(continueAsText)).perform(click());

        verify(mFirstRunPageDelegateMock).acceptTermsOfService(true);
        CriteriaHelper.pollUiThread(
                () -> {
                    return targetPrimaryAccount.equals(
                            IdentityServicesProvider.get()
                                    .getIdentityManager(ProfileManager.getLastUsedRegularProfile())
                                    .getPrimaryAccountInfo());
                });
        verify(mFirstRunPageDelegateMock).advanceToNextPage();
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testContinueButtonWithTheSignedInAccount() {
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);
        launchActivityWithFragment();

        final String continueAsText =
                mActivityTestRule
                        .getActivity()
                        .getString(
                                R.string.sync_promo_continue_as,
                                TestAccounts.ACCOUNT1.getGivenName());
        clickContinueButton(continueAsText);

        onView(withId(R.id.fre_signin_progress_spinner)).check(matches(not(isDisplayed())));
        verify(mFirstRunPageDelegateMock).acceptTermsOfService(true);
        verify(mFirstRunPageDelegateMock).advanceToNextPage();
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testDismissButtonWhenUserIsSignedIn() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT2);
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);
        launchActivityWithFragment();

        onScrollToView(withId(R.id.signin_fre_dismiss_button)).perform(click());

        CriteriaHelper.pollUiThread(
                () -> {
                    return !IdentityServicesProvider.get()
                            .getIdentityManager(ProfileManager.getLastUsedRegularProfile())
                            .hasPrimaryAccount();
                });
        waitForEvent(mFirstRunPageDelegateMock).acceptTermsOfService(true);
        waitForEvent(mFirstRunPageDelegateMock).advanceToNextPage();
        waitForEvent(mFirstRunPageDelegateMock)
                .recordFreProgressHistogram(MobileFreProgress.WELCOME_DISMISS);
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    @Features.EnableFeatures(SigninFeatures.SMART_EMAIL_LINE_BREAKING)
    public void testDismissButtonWithDefaultAccount() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        launchActivityWithFragment();

        onScrollToView(withId(R.id.signin_fre_dismiss_button)).perform(click());
        Assert.assertNull(mSigninTestRule.getPrimaryAccount());
        verify(mFirstRunPageDelegateMock).acceptTermsOfService(true);
        verify(mFirstRunPageDelegateMock).advanceToNextPage();
        verify(mFirstRunPageDelegateMock)
                .recordFreProgressHistogram(MobileFreProgress.WELCOME_DISMISS);
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testContinueButtonWithChildAccount() {
        mSigninTestRule.addAccount(TestAccounts.CHILD_ACCOUNT);

        launchActivityWithFragment();
        final String continueAsButtonText =
                getContinueAsButtonText(TestAccounts.CHILD_ACCOUNT, true);

        clickContinueButton(continueAsButtonText);

        verify(mFirstRunPageDelegateMock).acceptTermsOfService(true);
        checkFragmentWithSignInSpinner(
                TestAccounts.CHILD_ACCOUNT, continueAsButtonText, /* isChildAccount= */ true);
    }

    @Test
    @MediumTest
    @Restriction(DeviceRestriction.RESTRICTION_TYPE_AUTO)
    @SuppressWarnings("unchecked") // hamcrest allOf varargs
    public void testSignInDisabledOnAutomotive() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        launchActivityWithFragment();

        waitForView(withId(R.id.signin_fre_continue_button), withText(R.string.continue_button));
        onView(withId(R.id.signin_fre_dismiss_button)).check(matches(not(isDisplayed())));

        onView(allOf(withId(R.id.title), withText(R.string.fre_welcome)))
                .check(matches(isDisplayed()));
        onView(allOf(withId(R.id.subtitle))).check(matches(not(isDisplayed())));
        onView(withText(TestAccounts.ACCOUNT1.getEmail())).check(doesNotExist());
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testContinueButtonWithChildAccountWithNonDisplayableAccountEmail() {
        mSigninTestRule.addAccount(TestAccounts.CHILD_ACCOUNT_NON_DISPLAYABLE_EMAIL);

        launchActivityWithFragment();

        final String continueAsButtonText =
                getContinueAsButtonText(TestAccounts.CHILD_ACCOUNT_NON_DISPLAYABLE_EMAIL, true);
        clickContinueButton(continueAsButtonText);

        verify(mFirstRunPageDelegateMock).acceptTermsOfService(true);
        checkFragmentWithSignInSpinner(
                TestAccounts.CHILD_ACCOUNT_NON_DISPLAYABLE_EMAIL,
                continueAsButtonText,
                /* isChildAccount= */ true);
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void
            testContinueButtonWithChildAccountWithNonDisplayableAccountEmailWithEmptyDisplayName() {
        mSigninTestRule.addAccount(TestAccounts.CHILD_ACCOUNT_NON_DISPLAYABLE_EMAIL_AND_NO_NAME);

        launchActivityWithFragment();

        final String continueAsButtonText =
                getContinueAsButtonText(
                        TestAccounts.CHILD_ACCOUNT_NON_DISPLAYABLE_EMAIL_AND_NO_NAME, false);
        clickContinueButton(continueAsButtonText);

        verify(mFirstRunPageDelegateMock).acceptTermsOfService(true);
        checkFragmentWithSignInSpinner(
                TestAccounts.CHILD_ACCOUNT_NON_DISPLAYABLE_EMAIL_AND_NO_NAME,
                continueAsButtonText,
                /* isChildAccount= */ true);
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testProgressSpinnerOnContinueButtonPress() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        launchActivityWithFragment();

        final String continueAsText =
                mActivityTestRule
                        .getActivity()
                        .getString(
                                R.string.sync_promo_continue_as,
                                TestAccounts.ACCOUNT1.getGivenName());
        clickContinueButton(continueAsText);

        verify(mFirstRunPageDelegateMock).acceptTermsOfService(true);
        checkFragmentWithSignInSpinner(
                TestAccounts.ACCOUNT1, continueAsText, /* isChildAccount= */ false);
    }

    @Test
    @MediumTest
    @ParameterAnnotations.UseMethodParameter(NightModeTestUtils.NightModeParams.class)
    public void testFragmentWhenClickingOnTosLinkInDarkMode(boolean nightModeEnabled) {
        launchActivityWithFragment();

        onView(withId(R.id.signin_fre_footer)).perform(clickOnTosLink());

        verify(mFirstRunPageDelegateMock)
                .showInfoPage(
                        nightModeEnabled
                                ? R.string.google_terms_of_service_dark_mode_url
                                : R.string.google_terms_of_service_url);
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testUIStateChangeOnContinueButtonPress_XplatSyncedSetup() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        launchActivityWithFragment();

        final String continueAsText =
                mActivityTestRule
                        .getActivity()
                        .getString(
                                R.string.sync_promo_continue_as,
                                TestAccounts.ACCOUNT1.getGivenName());
        clickContinueButton(continueAsText);

        final String expectedTitle =
                mActivityTestRule
                        .getActivity()
                        .getString(
                                R.string.signed_in_fre_title, TestAccounts.ACCOUNT1.getGivenName());
        final String expectedLoadingText =
                mActivityTestRule.getActivity().getString(R.string.fre_signing_in);
        onView(allOf(withId(R.id.title), withText(expectedTitle))).check(matches(isDisplayed()));
        onView(withId(R.id.fre_icon)).check(matches(isDisplayed()));
        onView(withId(R.id.fre_icon))
                .check(matches(not(hasBackground(R.drawable.fre_product_logo))));
        onView(withId(R.id.fre_signin_progress_spinner)).check(matches(isDisplayed()));
        onView(allOf(withId(R.id.fre_signin_progress_text), withText(expectedLoadingText)))
                .check(matches(isDisplayed()));
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testSuccessfulSignInFlow_XplatSyncedSetup() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        launchActivityWithFragment();
        final String continueAsText =
                mActivityTestRule
                        .getActivity()
                        .getString(
                                R.string.sync_promo_continue_as,
                                TestAccounts.ACCOUNT1.getGivenName());
        clickContinueButton(continueAsText);

        verify(mFirstRunPageDelegateMock, timeout(CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL))
                .advanceToNextPage();
        verify(mFirstRunPageDelegateMock)
                .recordFreProgressHistogram(MobileFreProgress.WELCOME_SIGNIN_WITH_DEFAULT_ACCOUNT);
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testSignInFailureUIReversion_XplatSyncedSetup() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        IdentityServicesProvider.setSigninManagerForTesting(mSigninManagerMock);
        when(mSigninManagerMock.isSigninSupported(anyBoolean())).thenReturn(true);
        doCallback(
                        /* index= */ 2,
                        (SignInCallback callback) -> {
                            callback.onSignInAborted();
                        })
                .when(mSigninManagerMock)
                .signin(eq(TestAccounts.ACCOUNT1), anyInt(), any());
        doCallback(/* index= */ 1, (Callback<Boolean> callback) -> callback.onResult(false))
                .when(mSigninManagerMock)
                .isAccountManaged(eq(TestAccounts.ACCOUNT1), any());
        launchActivityWithFragment();
        final String continueAsText =
                mActivityTestRule
                        .getActivity()
                        .getString(
                                R.string.sync_promo_continue_as,
                                TestAccounts.ACCOUNT1.getGivenName());
        clickContinueButton(continueAsText);

        verify(mFirstRunPageDelegateMock).acceptTermsOfService(true);
        verify(mFirstRunPageDelegateMock, never()).advanceToNextPage();
        onView(
                        allOf(
                                withId(R.id.title),
                                withText(
                                        mActivityTestRule
                                                .getActivity()
                                                .getString(R.string.signin_fre_title))))
                .check(matches(isDisplayed()));
        onView(withId(R.id.fre_icon)).check(matches(isDisplayed()));
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testChildAccountSignInFlow_XplatSyncedSetup() {
        mSigninTestRule.addAccount(TestAccounts.CHILD_ACCOUNT);
        when(mPolicyLoadListenerMock.get()).thenReturn(true);
        launchActivityWithFragment();

        final String continueAsText = getContinueAsButtonText(TestAccounts.CHILD_ACCOUNT, true);
        clickContinueButton(continueAsText);

        final String expectedTitle =
                mActivityTestRule
                        .getActivity()
                        .getString(
                                R.string.signed_in_fre_title,
                                TestAccounts.CHILD_ACCOUNT.getGivenName());
        final String expectedLoadingText =
                mActivityTestRule.getActivity().getString(R.string.fre_signing_in);
        onView(allOf(withId(R.id.title), withText(expectedTitle))).check(matches(isDisplayed()));
        onView(withId(R.id.fre_browser_managed_by)).check(matches(isDisplayed()));
        onView(withText(R.string.fre_browser_managed_by_parent)).check(matches(isDisplayed()));
        onView(withId(R.id.fre_signin_progress_spinner)).check(matches(isDisplayed()));
        onView(allOf(withId(R.id.fre_signin_progress_text), withText(expectedLoadingText)))
                .check(matches(isDisplayed()));
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testStatePreservationOnRotation_XplatSyncedSetup() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        launchActivityWithFragment();

        final String continueAsText =
                mActivityTestRule
                        .getActivity()
                        .getString(
                                R.string.sync_promo_continue_as,
                                TestAccounts.ACCOUNT1.getGivenName());
        clickContinueButton(continueAsText);

        final String expectedTitle =
                mActivityTestRule
                        .getActivity()
                        .getString(
                                R.string.signed_in_fre_title, TestAccounts.ACCOUNT1.getGivenName());
        onView(allOf(withId(R.id.title), withText(expectedTitle))).check(matches(isDisplayed()));
        onView(withId(R.id.fre_signin_progress_spinner)).check(matches(isDisplayed()));

        ActivityTestUtils.rotateActivityToOrientation(
                mActivityTestRule.getActivity(), Configuration.ORIENTATION_LANDSCAPE);

        onView(withId(R.id.fre_signin_progress_spinner)).check(matches(isDisplayed()));
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testUIWithNoGivenNameAccount_XplatSyncedSetup() {
        mSigninTestRule.addAccount(TestAccounts.TEST_ACCOUNT_NO_NAME);
        launchActivityWithFragment();

        final String continueAsText =
                mActivityTestRule
                        .getActivity()
                        .getString(
                                R.string.sync_promo_continue_as,
                                TestAccounts.TEST_ACCOUNT_NO_NAME.getEmail());
        clickContinueButton(continueAsText);

        // Given name is empty, so title should format with an empty string.
        final String expectedTitle =
                mActivityTestRule
                        .getActivity()
                        .getString(
                                R.string.signed_in_fre_title,
                                TestAccounts.TEST_ACCOUNT_NO_NAME.getEmail());
        onView(allOf(withId(R.id.title), withText(expectedTitle))).check(matches(isDisplayed()));
    }

    @Test
    @MediumTest
    public void testFragmentWhenClickingOnUmaDialogLink() {
        launchActivityWithFragment();

        clickOnUmaDialogLinkAndWait();

        onView(withText(R.string.signin_fre_uma_dialog_title)).check(matches(isDisplayed()));
        onView(withId(R.id.fre_uma_dialog_switch)).check(matches(isDisplayed()));
        onView(withText(R.string.signin_fre_uma_dialog_first_section_header))
                .check(matches(isDisplayed()));
        onView(withText(R.string.signin_fre_uma_dialog_first_section_body))
                .check(matches(isDisplayed()));
        onView(withText(R.string.signin_fre_uma_dialog_second_section_header))
                .check(matches(isDisplayed()));
        onView(withText(R.string.signin_fre_uma_dialog_second_section_body_with_history_sync))
                .check(matches(isDisplayed()));
        onView(withText(R.string.done)).check(matches(isDisplayed()));
    }

    @Test
    @MediumTest
    public void testFragmentWhenDismissingUmaDialog() {
        launchActivityWithFragment();
        clickOnUmaDialogLinkAndWait();

        onView(withText(R.string.done)).perform(click());

        onView(withText(R.string.signin_fre_uma_dialog_title)).check(doesNotExist());
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testDismissButtonWhenAllowCrashUploadTurnedOff() {
        launchActivityWithFragment();
        clickOnUmaDialogLinkAndWait();
        onView(withId(R.id.fre_uma_dialog_switch)).perform(click());
        onView(withText(R.string.done)).perform(click());

        onScrollToView(withId(R.id.signin_fre_dismiss_button)).perform(click());

        verify(mFirstRunPageDelegateMock).acceptTermsOfService(false);
        verify(mFirstRunPageDelegateMock, timeout(1000)).advanceToNextPage();
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testUmaDialogSwitchIsOffWhenAllowCrashUploadWasTurnedOffBefore() {
        launchActivityWithFragment();
        clickOnUmaDialogLinkAndWait();
        onView(withId(R.id.fre_uma_dialog_switch)).check(matches(isChecked())).perform(click());
        onView(withText(R.string.done)).perform(click());

        clickOnUmaDialogLinkAndWait();

        onView(withId(R.id.fre_uma_dialog_switch))
                .check(matches(not(isChecked())))
                .perform(click());
        onView(withText(R.string.done)).perform(click());
        onScrollToView(withId(R.id.signin_fre_dismiss_button)).perform(click());

        verify(mFirstRunPageDelegateMock).acceptTermsOfService(true);
        verify(mFirstRunPageDelegateMock).advanceToNextPage();
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testContinueButtonWhenAllowCrashUploadTurnedOff() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        launchActivityWithFragment();
        clickOnUmaDialogLinkAndWait();
        onView(withId(R.id.fre_uma_dialog_switch)).perform(click());
        onView(withText(R.string.done)).perform(click());

        final String continueAsText =
                mActivityTestRule
                        .getActivity()
                        .getString(
                                R.string.sync_promo_continue_as,
                                TestAccounts.ACCOUNT1.getGivenName());
        clickContinueButton(continueAsText);

        verify(mFirstRunPageDelegateMock).acceptTermsOfService(false);
        verify(mFirstRunPageDelegateMock, timeout(CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL))
                .advanceToNextPage();
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testFragmentWhenAddingAnotherAccount() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        launchActivityWithFragment();
        checkFragmentWithSelectedAccount(TestAccounts.ACCOUNT1);

        onScrollToView(withText(TestAccounts.ACCOUNT1.getFullName())).perform(click());
        onScrollToView(withText(R.string.signin_add_account_to_device)).perform(click());
        mSigninTestRule.setAddAccountFlowResult(TestAccounts.TEST_ACCOUNT_NO_NAME);
        waitForView(SigninTestRule.ADD_ACCOUNT_BUTTON_MATCHER).click();

        checkFragmentWithSelectedAccount(TestAccounts.TEST_ACCOUNT_NO_NAME);
        verify(mFirstRunPageDelegateMock)
                .recordFreProgressHistogram(MobileFreProgress.WELCOME_ADD_ACCOUNT);
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testFragmentWhenAddingDefaultAccount() {
        launchActivityWithFragment();

        onScrollToView(withText(R.string.signin_add_account_to_device)).perform(click());
        mSigninTestRule.setAddAccountFlowResult(TestAccounts.TEST_ACCOUNT_NO_NAME);
        waitForView(SigninTestRule.ADD_ACCOUNT_BUTTON_MATCHER).click();

        checkFragmentWithSelectedAccount(TestAccounts.TEST_ACCOUNT_NO_NAME);
        verify(mFirstRunPageDelegateMock)
                .recordFreProgressHistogram(MobileFreProgress.WELCOME_ADD_ACCOUNT);
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testFragmentWhenAddingDefaultAccountCanceled_allowsRetry() {
        launchActivityWithFragment();

        onScrollToView(withText(R.string.signin_add_account_to_device)).perform(click());
        waitForView(SigninTestRule.CANCEL_ADD_ACCOUNT_BUTTON_MATCHER).click();

        // Canceling the add-account flow on the FRE welcome screen should keep the welcome screen
        // interactive so the user can try again.
        onScrollToView(withText(R.string.signin_add_account_to_device)).perform(click());
        mSigninTestRule.setAddAccountFlowResult(TestAccounts.TEST_ACCOUNT_NO_NAME);
        waitForView(SigninTestRule.ADD_ACCOUNT_BUTTON_MATCHER).click();

        checkFragmentWithSelectedAccount(TestAccounts.TEST_ACCOUNT_NO_NAME);
        verify(mFirstRunPageDelegateMock, never()).exitFirstRun();
        verify(mFirstRunPageDelegateMock, times(2))
                .recordFreProgressHistogram(MobileFreProgress.WELCOME_ADD_ACCOUNT);
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testFragmentSigninWhenAddedAccountIsNotYetAvailable() {
        // This will freeze AccountManagerFacade with the currently available list of accounts.
        // The added account from add account flow later on will not be available.
        try (var ignored = mSigninTestRule.blockGetAccountsUpdateAndPopulateCache()) {
            launchActivityWithFragment();
            onScrollToView(withText(R.string.signin_add_account_to_device)).perform(click());
            mSigninTestRule.setAddAccountFlowResult(TestAccounts.TEST_ACCOUNT_NO_NAME);
            waitForView(SigninTestRule.ADD_ACCOUNT_BUTTON_MATCHER).click();

            // The account is not visible and thus add account button is shown.
            onView(withText(R.string.signin_add_account_to_device)).check(matches(isDisplayed()));
        }

        // Allow account list update and the continue button starts sign-in.
        checkFragmentWithSelectedAccount(TestAccounts.TEST_ACCOUNT_NO_NAME);
        String continueAsText =
                mActivityTestRule
                        .getActivity()
                        .getString(
                                R.string.sync_promo_continue_as,
                                TestAccounts.TEST_ACCOUNT_NO_NAME.getEmail());
        clickContinueButton(continueAsText);
        verify(mFirstRunPageDelegateMock, timeout(CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL))
                .advanceToNextPage();
        checkFragmentWithSignInSpinner(
                TestAccounts.TEST_ACCOUNT_NO_NAME, continueAsText, /* isChildAccount= */ false);
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testFragmentWhenPolicyIsLoadedAfterNativeAndChildStatusAndAccounts() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        when(mPolicyLoadListenerMock.get()).thenReturn(null);
        launchActivityWithFragment();
        checkFragmentWhenLoading();

        // TODO(crbug.com/40232416): Use OneshotSupplierImpl instead.
        when(mPolicyLoadListenerMock.get()).thenReturn(false);
        verify(mPolicyLoadListenerMock, atLeastOnce()).onAvailable(mCallbackCaptor.capture());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    for (Callback<Boolean> callback : mCallbackCaptor.getAllValues()) {
                        callback.onResult(false);
                    }
                });

        checkFragmentWithSelectedAccount(
                TestAccounts.ACCOUNT1, FullscreenSigninLoadPoint.POLICY_LOAD);
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testFragmentWhenNativeIsLoadedAfterPolicyAndChildStatusAndAccounts() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mNativeInitializationPromise = new Promise<>();
                });
        launchActivityWithFragment();
        checkFragmentWhenLoading();

        ThreadUtils.runOnUiThreadBlocking(() -> mNativeInitializationPromise.fulfill(null));

        checkFragmentWithSelectedAccount(
                TestAccounts.ACCOUNT1, FullscreenSigninLoadPoint.NATIVE_INITIALIZATION);
        verify(mFirstRunPageDelegateMock).recordNativeInitializedHistogram();
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testFragmentWhenChildStatusIsLoadedAfterNativeAndPolicyAndAccounts() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mChildAccountStatusSupplier = ObservableSuppliers.createMonotonic();
                });
        when(mFirstRunPageDelegateMock.getChildAccountStatusSupplier())
                .thenReturn(mChildAccountStatusSupplier);
        launchActivityWithFragment();
        checkFragmentWhenLoading();

        ThreadUtils.runOnUiThreadBlocking(() -> mChildAccountStatusSupplier.set(false));

        checkFragmentWithSelectedAccount(
                TestAccounts.ACCOUNT1, FullscreenSigninLoadPoint.CHILD_STATUS_LOAD);
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    @SigninTestRule.BlockGetAccounts
    @RequiresRestart(
            "Tests initial account loading state before IdentityManager loads refresh tokens")
    public void testFragmentWhenAccountsAreLoadedAfterChildStatusAndNativeAndPolicy() {
        launchActivityWithFragment();
        checkFragmentWhenLoading();

        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        mSigninTestRule.unblockGetAccounts();
        checkFragmentWithSelectedAccount(
                TestAccounts.ACCOUNT1, FullscreenSigninLoadPoint.ACCOUNT_FETCHING);
    }

    @Test
    @MediumTest
    public void testLoadCompletedHistogramsRecordedOnlyOnce() {
        launchActivityWithFragment();
        verify(mFirstRunPageDelegateMock, timeout(CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL))
                .recordLoadCompletedHistograms(FullscreenSigninLoadPoint.NATIVE_INITIALIZATION);
        verify(mFirstRunPageDelegateMock).recordNativeInitializedHistogram();

        // Changing the activity orientation will create FullscreenSigninCoordinator again and call
        // SigninFirstRunFragment.notifyCoordinatorWhenNativePolicyAndChildStatusAreLoaded()
        ActivityTestUtils.rotateActivityToOrientation(
                mActivityTestRule.getActivity(), Configuration.ORIENTATION_LANDSCAPE);

        // These histograms should not be recorded again. The call count should be the same as
        // before as mockito does not reset invocation counts between consecutive verify calls.
        verify(mFirstRunPageDelegateMock)
                .recordLoadCompletedHistograms(FullscreenSigninLoadPoint.NATIVE_INITIALIZATION);
        verify(mFirstRunPageDelegateMock).recordNativeInitializedHistogram();
    }

    @Test
    @MediumTest
    public void testFragmentWithTosDialogBehaviorPolicy() throws Exception {
        CallbackHelper callbackHelper = new CallbackHelper();
        doRunnable(callbackHelper::notifyCalled).when(mFirstRunPageDelegateMock).exitFirstRun();
        when(mFirstRunPageDelegateMock.isLaunchedFromCct()).thenReturn(true);
        mFakeEnterpriseInfo.initialize(
                new OwnedState(/* isDeviceOwned= */ true, /* isProfileOwned= */ false));
        doCallback((Callback<Boolean> callback) -> callback.onResult(true))
                .when(mPolicyLoadListenerMock)
                .onAvailable(any());
        when(mPolicyLoadListenerMock.get()).thenReturn(true);
        FirstRunUtils.setCctTosDialogEnabledForTesting(false);
        launchActivityWithFragment();

        callbackHelper.waitForOnly();
        verify(mFirstRunPageDelegateMock, never()).acceptTermsOfService(anyBoolean());
        verify(mFirstRunPageDelegateMock).exitFirstRun();
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testFragmentWithTosDialogBehaviorPolicy_NotLaunchedFromCct() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        when(mFirstRunPageDelegateMock.isLaunchedFromCct()).thenReturn(false);
        mFakeEnterpriseInfo.initialize(
                new OwnedState(/* isDeviceOwned= */ true, /* isProfileOwned= */ false));
        doCallback((Callback<Boolean> callback) -> callback.onResult(true))
                .when(mPolicyLoadListenerMock)
                .onAvailable(any());
        when(mPolicyLoadListenerMock.get()).thenReturn(true);
        FirstRunUtils.setCctTosDialogEnabledForTesting(false);
        launchActivityWithFragment();

        checkFragmentWithSelectedAccount(
                TestAccounts.ACCOUNT1,
                /* shouldShowSubtitle= */ false,
                FullscreenSigninLoadPoint.NATIVE_INITIALIZATION);
        verify(mFirstRunPageDelegateMock, never()).acceptTermsOfService(anyBoolean());
        verify(mFirstRunPageDelegateMock, never()).exitFirstRun();
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testFragmentWithMetricsReportingDisabled() throws Exception {
        when(mPolicyLoadListenerMock.get()).thenReturn(true);
        when(mPrivacyPreferencesManagerMock.isUsageAndCrashReportingPermittedByPolicy())
                .thenReturn(false);
        PrivacyPreferencesManagerImpl.setInstanceForTesting(mPrivacyPreferencesManagerMock);
        launchActivityWithFragment();

        onScrollToView(withId(R.id.signin_fre_dismiss_button)).perform(click());

        verify(mFirstRunPageDelegateMock).acceptTermsOfService(false);
        verify(mFirstRunPageDelegateMock).advanceToNextPage();
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testShowsTitleAndSubtitleWhenNativeInitializationFinished() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mNativeInitializationPromise = new Promise<>();
                });
        launchActivityWithFragment();
        onView(withId(R.id.fre_native_and_policy_load_progress_spinner))
                .check(matches(isDisplayed()));
        onView(withId(R.id.title)).check(matches(not(isDisplayed())));
        onView(withId(R.id.subtitle)).check(matches(not(isDisplayed())));

        ThreadUtils.runOnUiThreadBlocking(() -> mNativeInitializationPromise.fulfill(null));

        onView(allOf(withId(R.id.title), withText(R.string.signin_fre_title)))
                .check(matches(isDisplayed()));
        onView(allOf(withId(R.id.subtitle), withText(R.string.signin_fre_subtitle)))
                .check(matches(isDisplayed()));
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    @EnableFeatures(
            ChromeFeatureList.FRE_STRING_CHANGES
                    + ":"
                    + ChromeFeatureList.FRE_STRING_CHANGES_PERSONALIZED
                    + "/true")
    public void testShowsPersonalizedTitleAndSubtitleWhenEnabled() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mNativeInitializationPromise = new Promise<>();
                });
        launchActivityWithFragment();
        ThreadUtils.runOnUiThreadBlocking(() -> mNativeInitializationPromise.fulfill(null));

        onView(allOf(withId(R.id.title), withText(R.string.signin_fre_personalized_title)))
                .check(matches(isDisplayed()));
        onView(allOf(withId(R.id.subtitle), withText(R.string.signin_fre_experiment_subtitle)))
                .check(matches(isDisplayed()));
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    @EnableFeatures(
            ChromeFeatureList.FRE_STRING_CHANGES
                    + ":"
                    + ChromeFeatureList.FRE_STRING_CHANGES_SAFETY
                    + "/true")
    public void testShowsSafetyTitleAndSubtitleWhenEnabled() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mNativeInitializationPromise = new Promise<>();
                });
        launchActivityWithFragment();
        ThreadUtils.runOnUiThreadBlocking(() -> mNativeInitializationPromise.fulfill(null));

        onView(allOf(withId(R.id.title), withText(R.string.signin_fre_safety_title)))
                .check(matches(isDisplayed()));
        onView(allOf(withId(R.id.subtitle), withText(R.string.signin_fre_experiment_subtitle)))
                .check(matches(isDisplayed()));
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    @EnableFeatures(
            ChromeFeatureList.FRE_STRING_CHANGES
                    + ":"
                    + ChromeFeatureList.FRE_STRING_CHANGES_SEAMLESSNESS
                    + "/true")
    public void testShowsSeamlessnessTitleAndSubtitleWhenEnabled() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mNativeInitializationPromise = new Promise<>();
                });
        launchActivityWithFragment();
        ThreadUtils.runOnUiThreadBlocking(() -> mNativeInitializationPromise.fulfill(null));

        onView(allOf(withId(R.id.title), withText(R.string.signin_fre_seamlessness_title)))
                .check(matches(isDisplayed()));
        onView(allOf(withId(R.id.subtitle), withText(R.string.signin_fre_experiment_subtitle)))
                .check(matches(isDisplayed()));
    }

    @Test
    @MediumTest
    public void testDismissWithTosDialogBehaviorPolicy() throws Exception {
        reset(mPolicyLoadListenerMock);
        when(mPolicyLoadListenerMock.onAvailable(any())).thenReturn(null);
        when(mFirstRunPageDelegateMock.isLaunchedFromCct()).thenReturn(true);
        mFakeEnterpriseInfo.initialize(
                new OwnedState(/* isDeviceOwned= */ true, /* isProfileOwned= */ false));
        FirstRunUtils.setCctTosDialogEnabledForTesting(false);
        launchActivityWithFragment();

        // Detach the current fragment. Needs to be done before the PolicyLoadListener
        // callback
        // otherwise this test is racy.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ((BlankUiTestActivity) mActivityTestRule.getActivity())
                            .getSupportFragmentManager()
                            .beginTransaction()
                            .detach(mFragment)
                            .commit();
                });
        CriteriaHelper.pollUiThread(() -> mFragment.isDetached());
        mFragment.setPageDelegate(null);

        // Emulate policy loading being completed, and the ToS behavior policy wants to skip the
        // ToS/FRE. The fragment should now start waiting some duration.
        when(mPolicyLoadListenerMock.get()).thenReturn(true);
        verify(mPolicyLoadListenerMock, atLeastOnce()).onAvailable(mCallbackCaptor.capture());

        // Wait for the delayed task to run. Although this test setup reduces delay to 0 seconds.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCallbackCaptor.getValue().onResult(true);
                });

        // Delayed task should run, but not call into the delegate.
        CriteriaHelper.pollUiThread(mFragment::getDelayedExitFirstRunCalledForTesting);
        verify(mFirstRunPageDelegateMock, never()).acceptTermsOfService(anyBoolean());
        verify(mFirstRunPageDelegateMock, never()).exitFirstRun();
    }

    private void checkFragmentWithSelectedAccount(
            AccountInfo accountInfo,
            boolean shouldShowSubtitle,
            @FullscreenSigninLoadPoint int slowestLoadPoint) {
        waitForView(withId(R.id.signin_fre_selected_account));
        verify(mFirstRunPageDelegateMock).recordLoadCompletedHistograms(slowestLoadPoint);
        final DisplayableProfileData profileData =
                new DisplayableProfileData(
                        accountInfo.getId(),
                        accountInfo.getEmail(),
                        mock(Drawable.class),
                        accountInfo.getFullName(),
                        accountInfo.getGivenName(),
                        /* hasDisplayableEmailAddress= */ true,
                        /* hasAiTierRing= */ false,
                        /* aiSubscriptionTier= */ 0);
        onScrollToView(allOf(withId(R.id.title), withText(R.string.signin_fre_title)))
                .check(matches(isDisplayed()));
        if (shouldShowSubtitle) {
            onScrollToView(allOf(withId(R.id.subtitle), withText(R.string.signin_fre_subtitle)))
                    .check(matches(isDisplayed()));
        } else {
            onView(withId(R.id.subtitle)).check(matches(not(isDisplayed())));
        }
        onScrollToView(SigninMatchers.withFormattedEmailText(accountInfo.getEmail()))
                .check(matches(isDisplayed()));
        if (!TextUtils.isEmpty(accountInfo.getFullName())) {
            onScrollToView(withText(accountInfo.getFullName())).check(matches(isDisplayed()));
        }
        onView(withId(R.id.signin_fre_selected_account_expand_icon)).check(matches(isDisplayed()));
        final String continueAsText =
                mFragment.getString(
                        R.string.sync_promo_continue_as,
                        profileData.getGivenNameOrFullNameOrEmail());
        onScrollToView(withText(continueAsText)).check(matches(isDisplayed()));
        onScrollToView(withId(R.id.signin_fre_dismiss_button)).check(matches(isDisplayed()));
        onView(withId(R.id.signin_fre_footer)).check(matches(isDisplayed()));
    }

    private void checkFragmentWithSelectedAccount(AccountInfo accountInfo) {
        checkFragmentWithSelectedAccount(
                accountInfo, true, FullscreenSigninLoadPoint.NATIVE_INITIALIZATION);
    }

    private void checkFragmentWithSelectedAccount(
            AccountInfo accountInfo, @FullscreenSigninLoadPoint int slowestLoadPoint) {
        checkFragmentWithSelectedAccount(accountInfo, true, slowestLoadPoint);
    }

    private void checkFragmentWhenLoading() {
        onView(withId(R.id.fre_native_and_policy_load_progress_spinner))
                .check(matches(isDisplayed()));
        onView(withId(R.id.title)).check(matches(not(isDisplayed())));
        onView(withId(R.id.subtitle)).check(matches(not(isDisplayed())));
        onView(withId(R.id.signin_fre_selected_account)).check(matches(not(isDisplayed())));
        onView(withId(R.id.signin_fre_selected_account_expand_icon))
                .check(matches(not(isDisplayed())));
        onView(withId(R.id.signin_fre_continue_button)).check(matches(not(isDisplayed())));
        onView(withId(R.id.signin_fre_dismiss_button)).check(matches(not(isDisplayed())));
        onView(withId(R.id.signin_fre_footer)).check(matches(not(isDisplayed())));
    }

    private void checkFragmentWithChildAccount(
            boolean hasDisplayableFullName, boolean hasDisplayableEmail, AccountInfo accountInfo) {
        waitForDisabledSelectedAccountView();
        verify(mFirstRunPageDelegateMock)
                .recordLoadCompletedHistograms(FullscreenSigninLoadPoint.NATIVE_INITIALIZATION);
        onView(allOf(withId(R.id.title), withText(R.string.signin_fre_title)))
                .check(matches(isDisplayed()));
        onView(withId(R.id.subtitle)).check(matches(not(isDisplayed())));
        if (hasDisplayableEmail) {
            onScrollToView(SigninMatchers.withFormattedEmailText(accountInfo.getEmail()))
                    .check(matches(isDisplayed()));
        } else {
            onView(SigninMatchers.withFormattedEmailText(accountInfo.getEmail()))
                    .check(doesNotExist());
        }
        if (hasDisplayableFullName) {
            onScrollToView(withText(accountInfo.getFullName())).check(matches(isDisplayed()));
        } else {
            onScrollToView(withText(mFragment.getString(R.string.default_google_account_username)))
                    .check(matches(isDisplayed()));
        }
        final String continueAsText = getContinueAsButtonText(accountInfo, hasDisplayableFullName);
        onScrollToView(withText(continueAsText)).check(matches(isDisplayed()));
        onView(withId(R.id.signin_fre_dismiss_button)).check(matches(not(isDisplayed())));
        onView(withId(R.id.signin_fre_footer)).check(matches(isDisplayed()));
        onView(withId(R.id.fre_browser_managed_by)).check(matches(isDisplayed()));
        onView(withId(R.id.privacy_disclaimer)).check(matches(isDisplayed()));
        onView(withText(R.string.fre_browser_managed_by_parent)).check(matches(isDisplayed()));
    }

    private String getContinueAsButtonText(
            AccountInfo accountInfo, boolean hasDisplayableFullName) {
        if (!hasDisplayableFullName) {
            return mFragment.getString(R.string.sync_promo_continue);
        }
        if (!TextUtils.isEmpty(accountInfo.getGivenName())) {
            return mFragment.getString(R.string.sync_promo_continue_as, accountInfo.getGivenName());
        }
        if (!TextUtils.isEmpty(accountInfo.getFullName())) {
            return mFragment.getString(R.string.sync_promo_continue_as, accountInfo.getFullName());
        }
        return mFragment.getString(R.string.sync_promo_continue_as, accountInfo.getEmail());
    }

    private void checkFragmentWithSignInSpinner(
            AccountInfo accountInfo, String continueAsText, boolean isChildAccount) {
        onView(withId(R.id.fre_signin_progress_spinner)).check(matches(isDisplayed()));
        onView(withText(R.string.fre_signing_in)).check(matches(isDisplayed()));
        final DisplayableProfileData profileData =
                new DisplayableProfileData(
                        accountInfo.getId(),
                        accountInfo.getEmail(),
                        mock(Drawable.class),
                        accountInfo.getFullName(),
                        accountInfo.getGivenName(),
                        accountInfo.canHaveEmailAddressDisplayed(),
                        /* hasAiTierRing= */ false,
                        /* aiSubscriptionTier= */ 0);
        final String expectedTitle =
                mActivityTestRule
                        .getActivity()
                        .getString(
                                R.string.signed_in_fre_title,
                                profileData.getGivenNameOrFullNameOrEmail());
        onScrollToView(withText(expectedTitle)).check(matches(isDisplayed()));
        if (isChildAccount) {
            onView(withId(R.id.fre_browser_managed_by)).check(matches(isDisplayed()));
            onView(withText(R.string.fre_browser_managed_by_parent)).check(matches(isDisplayed()));
        } else {
            onView(allOf(withId(R.id.subtitle), withText(R.string.signin_fre_subtitle)))
                    .check(matches(isDisplayed()));
            onView(SigninMatchers.withFormattedEmailText(accountInfo.getEmail()))
                    .check(matches(not(isDisplayed())));
        }
        if (!TextUtils.isEmpty(accountInfo.getFullName())) {
            onView(withText(accountInfo.getFullName())).check(matches(not(isDisplayed())));
        }
        onView(withId(R.id.signin_fre_selected_account_expand_icon))
                .check(matches(not(isDisplayed())));
        onView(withText(continueAsText)).check(matches(not(isDisplayed())));
        onView(withId(R.id.signin_fre_dismiss_button)).check(matches(not(isDisplayed())));
        onView(withId(R.id.signin_fre_footer)).check(matches(not(isDisplayed())));
    }

    private void checkFragmentWhenSigninIsDisabledByPolicy() {
        ViewFinder.waitForNoView(withId(R.id.signin_fre_selected_account));
        ViewFinder.waitForNoView(withId(R.id.signin_fre_dismiss_button));
        verify(mFirstRunPageDelegateMock)
                .recordLoadCompletedHistograms(FullscreenSigninLoadPoint.NATIVE_INITIALIZATION);
        waitForView(withId(R.id.fre_browser_managed_by));
        waitForView(withText(R.string.continue_button));
        waitForView(withId(R.id.signin_fre_footer));
    }

    private void checkFragmentWhenSigninIsForcedByPolicy(String continueButtonText) {
        waitForView(withId(R.id.signin_fre_selected_account));
        onView(withId(R.id.signin_fre_selected_account_expand_icon)).check(matches(isDisplayed()));
        verify(mFirstRunPageDelegateMock)
                .recordLoadCompletedHistograms(FullscreenSigninLoadPoint.NATIVE_INITIALIZATION);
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
        onView(withId(R.id.signin_fre_dismiss_button)).check(matches(not(isDisplayed())));
        onView(withId(R.id.signin_fre_footer)).check(matches(isDisplayed()));
        onView(withId(R.id.fre_browser_managed_by)).check(matches(isDisplayed()));
        onView(withId(R.id.privacy_disclaimer)).check(matches(isDisplayed()));
        onView(withText(continueButtonText)).check(matches(isDisplayed()));
    }

    private void waitForDisabledSelectedAccountView() {
        ViewElement.Options visibleButDisabledViewOption = ViewElement.expectDisabledOption();
        ViewFinder.waitForView(
                withId(R.id.signin_fre_selected_account), visibleButDisabledViewOption);
        onView(withId(R.id.signin_fre_selected_account_expand_icon))
                .check(matches(not(isDisplayed())));
    }

    private void launchActivityWithFragment() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ((BlankUiTestActivity) mActivityTestRule.getActivity())
                            .getSupportFragmentManager()
                            .beginTransaction()
                            .add(android.R.id.content, mFragment)
                            .commit();
                });
        // Wait for fragment to be added to the activity.
        CriteriaHelper.pollUiThread(() -> mFragment.isResumed());

        waitForView(withId(R.id.fre_icon));
    }

    /**
     * The dialog does not open instantly, and if we do not wait we get a small percentage of
     * flakes. See https://crbug.com/40231389.
     */
    private void clickOnUmaDialogLinkAndWait() {
        onView(withId(R.id.signin_fre_footer)).perform(clickOnUmaDialogLink());
        waitForView(withText(R.string.done));
    }

    private ViewAction clickOnUmaDialogLink() {
        return ViewUtils.clickOnClickableSpan(1);
    }

    private ViewAction clickOnTosLink() {
        return ViewUtils.clickOnClickableSpan(0);
    }

    private static <T> T waitForEvent(T mock) {
        return verify(
                mock,
                timeout(ScalableTimeout.scaleTimeout(CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL)));
    }

    private void clickContinueButton(String continueAsText) {
        onScrollToView(withText(continueAsText)).perform(click());
        SigninTestUtil.completeAutoDeviceLockForFirstRunIfNeeded(mFragment);
    }

    /**
     * Adds {@link TestAccounts#MANAGED_ACCOUNT} and mocks the {@link SigninManager} so that the
     * account is reported as managed and sign-in succeeds.
     */
    private void setUpManagedAccountSignin() {
        IdentityServicesProvider.setSigninManagerForTesting(mSigninManagerMock);
        when(mSigninManagerMock.isSigninSupported(anyBoolean())).thenReturn(true);
        mSigninTestRule.addAccount(TestAccounts.MANAGED_ACCOUNT);
        doCallback(/* index= */ 1, (Callback<Boolean> callback) -> callback.onResult(true))
                .when(mSigninManagerMock)
                .isAccountManaged(eq(TestAccounts.MANAGED_ACCOUNT), any());
        doCallback(/* index= */ 2, (SignInCallback callback) -> callback.onSignInComplete())
                .when(mSigninManagerMock)
                .signin(eq(TestAccounts.MANAGED_ACCOUNT), anyInt(), any());
    }

    private void checkManagementNoticeIsDisplayed() {
        waitForView(withId(R.id.disclaimer_title));
        onView(withId(R.id.disclaimer_accept_button)).check(matches(isDisplayed()));
        onView(withId(R.id.disclaimer_cancel_button)).check(matches(isDisplayed()));
        // The main FRE view should be replaced by the notice.
        onView(withId(R.id.signin_fre_continue_button)).check(doesNotExist());
        verify(mSigninManagerMock, never()).signin(any(), anyInt(), any());
    }

    /**
     * Tests in this test suite is flaky on Android sdk 35+ because some ui elements are not visible
     * in the scrollview. This method is called from places where tests are flaky. See
     * crbug.com/358148764.
     */
    private ViewInteraction onScrollToView(Matcher<View> viewMatcher) {
        return onView(viewMatcher).perform(scrollTo());
    }
}
