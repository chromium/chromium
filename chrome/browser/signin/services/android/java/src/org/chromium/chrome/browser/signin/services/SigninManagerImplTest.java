// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.signin.services;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.any;
import static org.mockito.Mockito.anyBoolean;
import static org.mockito.Mockito.anyLong;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.eq;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.timeout;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;

import android.content.Context;

import androidx.test.filters.MediumTest;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.BaseJUnit4ClassRunner;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.bookmarks.BookmarkModel;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.prefs.LocalStatePrefs;
import org.chromium.chrome.browser.profiles.FakeProfileAttributesStorage;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileAttributesStorage;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.util.BookmarkTestUtil;
import org.chromium.chrome.test.util.browser.signin.SigninTestRule;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.externalauth.ExternalAuthUtils;
import org.chromium.components.externalauth.UserRecoverableErrorHandler;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.signin.identitymanager.IdentityManagerImpl;
import org.chromium.components.signin.identitymanager.PrimaryAccountEligibility;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.components.signin.metrics.SignoutReason;
import org.chromium.components.signin.test.util.TestAccounts;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.content_public.browser.test.NativeLibraryTestUtils;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.atomic.AtomicInteger;

/**
 * Integration test for {@link SigninManagerImpl}.
 *
 * <p>These tests initialize the native part of the service.
 */
@RunWith(BaseJUnit4ClassRunner.class)
@DoNotBatch(reason = "Integration test suite that changes the list of accounts")
public class SigninManagerImplTest {

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Rule public final SigninTestRule mSigninTestRule = new SigninTestRule();

    @Rule
    public final FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Mock private SigninManager.SignInStateObserver mSignInStateObserver;
    @Mock private SigninManagerImpl.Natives mNativeMock;
    @Mock private IdentityManager.Observer mIdentityManagerObserver;

    private final FakeExternalAuthUtils mExternalAuthUtils = new FakeExternalAuthUtils();

    private SigninManager mSigninManager;
    private IdentityManagerImpl mIdentityManager;
    private BookmarkModel mBookmarkModel;

    @Before
    public void setUp() {
        mActivityTestRule.startOnBlankPage();
        NativeLibraryTestUtils.loadNativeLibraryAndInitBrowserProcess();
        // Pretend Google Play services are available as it is required for the sign-in.
        mExternalAuthUtils.setGooglePlayServicesMissing(false);
        ExternalAuthUtils.setInstanceForTesting(mExternalAuthUtils);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Profile profile = mActivityTestRule.getProfile(false);
                    mIdentityManager =
                            (IdentityManagerImpl)
                                    IdentityServicesProvider.get().getIdentityManager(profile);
                    mSigninManager = IdentityServicesProvider.get().getSigninManager(profile);
                    mSigninManager.addSignInStateObserver(mSignInStateObserver);

                    PrefService prefService = UserPrefs.get(profile);
                    prefService.setBoolean(Pref.SIGNIN_ALLOWED, true);

                    mBookmarkModel = mActivityTestRule.getActivity().getBookmarkModelForTesting();
                });
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mSigninManager.removeSignInStateObserver(mSignInStateObserver);
                    LocalStatePrefs.get().clearPref(Pref.FORCE_BROWSER_SIGNIN);
                    LocalStatePrefs.get().clearPref(Pref.GOOGLE_SERVICES_USERNAME_PATTERN);
                    UserPrefs.get(mActivityTestRule.getProfile(false))
                            .setBoolean(Pref.SIGNIN_ALLOWED, true);
                });
    }

    @Test
    @MediumTest
    public void testSignin() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);

        SigninManager.SignInCallback callback = mock(SigninManager.SignInCallback.class);
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mSigninManager.signin(
                                TestAccounts.ACCOUNT1, SigninAccessPoint.WEB_SIGNIN, callback));

        // Signin should be complete and callback should be invoked.
        verify(callback).onSignInComplete();
        verify(callback, never()).onSignInAborted();

        // The primary account is now present and consented to sign in.
        assertNotNull(mSigninTestRule.getPrimaryAccount());
    }

    @Test
    @MediumTest
    @Feature("Multi-Profile")
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testSigninAbortedIfAccountIsPrimaryAccountOfOtherProfile() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    var storage = new FakeProfileAttributesStorage();
                    storage.setPrimaryAccountIds(List.of(TestAccounts.ACCOUNT1.getId()));
                    ProfileAttributesStorage.setInstanceForTesting(storage);
                });

        SigninManager.SignInCallback callback = mock(SigninManager.SignInCallback.class);
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mSigninManager.signin(
                                TestAccounts.ACCOUNT1, SigninAccessPoint.WEB_SIGNIN, callback));

        verify(callback).onSignInAborted();
        verify(callback, never()).onSignInComplete();
        assertNull(mSigninTestRule.getPrimaryAccount());
    }

    @Test
    @MediumTest
    public void testSigninAbortsWhenSigninDisallowedByPref() {
        mSigninTestRule.addAccount(TestAccounts.MANAGED_ACCOUNT);
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        UserPrefs.get(mActivityTestRule.getProfile(false))
                                .setBoolean(Pref.SIGNIN_ALLOWED, false));
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Signin.SigninAbortedAccessPoint", SigninAccessPoint.WEB_SIGNIN)
                        // Recorded when the account is registered for user policy.
                        .expectNoRecords(
                                "Signin.Android.AccountManagementAcceptedBeforeUserPolicyFetch")
                        .build();

        SigninManager.SignInCallback callback = mock(SigninManager.SignInCallback.class);
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mSigninManager.signin(
                                TestAccounts.MANAGED_ACCOUNT,
                                SigninAccessPoint.WEB_SIGNIN,
                                callback));

        verify(callback).onSignInAborted();
        verify(callback, never()).onSignInComplete();
        histogramWatcher.assertExpected();
        assertNull(mSigninTestRule.getPrimaryAccount());

        // No sign-in was left in progress.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    UserPrefs.get(mActivityTestRule.getProfile(false))
                            .setBoolean(Pref.SIGNIN_ALLOWED, true);
                    assertTrue(mSigninManager.isSigninAllowed());
                });
    }

    @Test
    @MediumTest
    public void testSigninAbortsWhenAlreadySignedIn() {
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT2);
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.SigninAbortedAccessPoint", SigninAccessPoint.WEB_SIGNIN);
        SigninManagerImpl.Natives natives = SigninManagerImplJni.get();
        SigninManagerImplJni.setInstanceForTesting(mNativeMock);

        SigninManager.SignInCallback callback = mock(SigninManager.SignInCallback.class);
        try {
            ThreadUtils.runOnUiThreadBlocking(
                    () ->
                            mSigninManager.signin(
                                    TestAccounts.ACCOUNT2, SigninAccessPoint.WEB_SIGNIN, callback));
        } finally {
            SigninManagerImplJni.setInstanceForTesting(natives);
        }

        verify(callback).onSignInAborted();
        verify(callback, never()).onSignInComplete();
        histogramWatcher.assertExpected();
        // No user policy was fetched for the new account, and the signed-in account's user policy
        // was left in place.
        verify(mNativeMock, never()).fetchAndApplyCloudPolicy(anyLong(), any(), any());
        verify(mNativeMock, never()).stopApplyingCloudPolicy(anyLong());
        assertEquals(TestAccounts.ACCOUNT1.getId(), mSigninTestRule.getPrimaryAccount().getId());
    }

    @Test
    @MediumTest
    @Feature("Multi-Profile")
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testSigninAbortedAfterPolicyFetchStopsApplyingCloudPolicy() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    var storage = new FakeProfileAttributesStorage();
                    storage.setPrimaryAccountIds(List.of(TestAccounts.ACCOUNT1.getId()));
                    ProfileAttributesStorage.setInstanceForTesting(storage);
                });
        SigninManagerImpl.Natives natives = SigninManagerImplJni.get();
        SigninManagerImplJni.setInstanceForTesting(mNativeMock);

        SigninManager.SignInCallback callback = mock(SigninManager.SignInCallback.class);
        ArgumentCaptor<Runnable> policyCallback = ArgumentCaptor.forClass(Runnable.class);
        try {
            ThreadUtils.runOnUiThreadBlocking(
                    () ->
                            mSigninManager.signin(
                                    TestAccounts.ACCOUNT1, SigninAccessPoint.WEB_SIGNIN, callback));
            verify(mNativeMock)
                    .fetchAndApplyCloudPolicy(anyLong(), any(), policyCallback.capture());
            // The account is the primary account of another profile, so sign-in aborts once the
            // policy step finishes.
            ThreadUtils.runOnUiThreadBlocking(policyCallback.getValue());
        } finally {
            SigninManagerImplJni.setInstanceForTesting(natives);
        }

        verify(callback).onSignInAborted();
        verify(callback, never()).onSignInComplete();
        verify(mNativeMock).stopApplyingCloudPolicy(anyLong());
        assertNull(mSigninTestRule.getPrimaryAccount());
    }

    @Test
    @MediumTest
    public void testSigninAbortsWhenGooglePlayServicesMissing() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        mExternalAuthUtils.setGooglePlayServicesMissing(true);

        SigninManager.SignInCallback callback = mock(SigninManager.SignInCallback.class);
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mSigninManager.signin(
                                TestAccounts.ACCOUNT1, SigninAccessPoint.WEB_SIGNIN, callback));

        verify(callback).onSignInAborted();
        verify(callback, never()).onSignInComplete();
        assertNull(mSigninTestRule.getPrimaryAccount());
    }

    @Test
    @MediumTest
    public void testConcurrentSigninThrows() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT2);
        SigninManagerImpl.Natives natives = SigninManagerImplJni.get();
        // The mock doesn't run the policy callback, so the first sign-in stays in progress.
        SigninManagerImplJni.setInstanceForTesting(mNativeMock);

        SigninManager.SignInCallback firstCallback = mock(SigninManager.SignInCallback.class);
        SigninManager.SignInCallback secondCallback = mock(SigninManager.SignInCallback.class);
        ArgumentCaptor<Runnable> policyCallback = ArgumentCaptor.forClass(Runnable.class);
        try {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        mSigninManager.signin(
                                TestAccounts.ACCOUNT1, SigninAccessPoint.WEB_SIGNIN, firstCallback);
                        assertThrows(
                                IllegalStateException.class,
                                () ->
                                        mSigninManager.signin(
                                                TestAccounts.ACCOUNT2,
                                                SigninAccessPoint.WEB_SIGNIN,
                                                secondCallback));
                    });
            verify(mNativeMock)
                    .fetchAndApplyCloudPolicy(anyLong(), any(), policyCallback.capture());
        } finally {
            SigninManagerImplJni.setInstanceForTesting(natives);
        }
        verifyNoInteractions(secondCallback);

        // The first sign-in is unaffected and completes once its policy step finishes.
        ThreadUtils.runOnUiThreadBlocking(policyCallback.getValue());
        verify(firstCallback).onSignInComplete();
        assertEquals(TestAccounts.ACCOUNT1.getId(), mSigninTestRule.getPrimaryAccount().getId());
    }

    @Test
    @MediumTest
    public void testSetUninstallExtensionsOnAccountRemoved() {
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);

        SigninManagerImplJni.setInstanceForTesting(mNativeMock);

        verify(mNativeMock, never())
                .setUninstallAccountExtensionsOnSignout(anyLong(), anyBoolean());

        // Removing the account from the device should trigger onAccountsChanged() which sets the
        // configuration for extensions to be uninstalled.
        mSigninTestRule.removeAccount(TestAccounts.ACCOUNT1.getId());

        verify(mNativeMock).setUninstallAccountExtensionsOnSignout(anyLong(), eq(true));
    }

    @Test
    @MediumTest
    public void testDataNotWipedOnSignOut() {
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);
        verifyDataNotWipedOnSignout();
    }

    @Test
    @MediumTest
    public void testDataNotWipedOnSignOutWithManagedAccount() {
        mSigninTestRule.addAccountThenSignin(TestAccounts.MANAGED_ACCOUNT);
        verifyDataNotWipedOnSignout();
    }

    @Test
    @MediumTest
    @EnableFeatures(SigninFeatures.USER_POLICY_FETCH_REQUIRES_ACCEPTANCE)
    public void testPolicyFetchRequiresAcceptance_NotAccepted() {
        mSigninTestRule.addAccount(TestAccounts.MANAGED_ACCOUNT);

        ThreadUtils.runOnUiThreadBlocking(
                () -> mSigninManager.setUserAcceptedAccountManagement(false));

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.Android.AccountManagementAcceptedBeforeUserPolicyFetch", false);

        SigninManager.SignInCallback callback = mock(SigninManager.SignInCallback.class);
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mSigninManager.signin(
                                TestAccounts.MANAGED_ACCOUNT,
                                SigninAccessPoint.WEB_SIGNIN,
                                callback));

        verify(callback, timeout(CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL)).onSignInComplete();
        histogramWatcher.assertExpected();
    }

    @Test
    @MediumTest
    @DisableFeatures(SigninFeatures.USER_POLICY_FETCH_REQUIRES_ACCEPTANCE)
    public void testPolicyFetchRequiresAcceptance_FeatureDisabled() {
        mSigninTestRule.addAccount(TestAccounts.MANAGED_ACCOUNT);

        ThreadUtils.runOnUiThreadBlocking(
                () -> mSigninManager.setUserAcceptedAccountManagement(false));

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.Android.AccountManagementAcceptedBeforeUserPolicyFetch", false);

        SigninManager.SignInCallback callback = mock(SigninManager.SignInCallback.class);
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mSigninManager.signin(
                                TestAccounts.MANAGED_ACCOUNT,
                                SigninAccessPoint.WEB_SIGNIN,
                                callback));

        verify(callback, timeout(CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL)).onSignInComplete();
        histogramWatcher.assertExpected();
    }

    @Test
    @MediumTest
    @EnableFeatures(SigninFeatures.USER_POLICY_FETCH_REQUIRES_ACCEPTANCE)
    public void testPolicyFetchRequiresAcceptance_Accepted() {
        mSigninTestRule.addAccount(TestAccounts.MANAGED_ACCOUNT);

        ThreadUtils.runOnUiThreadBlocking(
                () -> mSigninManager.setUserAcceptedAccountManagement(true));

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.Android.AccountManagementAcceptedBeforeUserPolicyFetch", true);

        SigninManager.SignInCallback callback = mock(SigninManager.SignInCallback.class);
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mSigninManager.signin(
                                TestAccounts.MANAGED_ACCOUNT,
                                SigninAccessPoint.WEB_SIGNIN,
                                callback));

        verify(callback, timeout(CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL)).onSignInComplete();
        histogramWatcher.assertExpected();
    }

    @Test
    @MediumTest
    public void testSyncPromoShowCountResetsWhenSignOutSyncingAccount() {
        var keyPrefix =
                ChromePreferenceKeys.SYNC_PROMO_SHOW_COUNT.createKey(
                        SigninPreferencesManager.SigninPromoAccessPointId.NTP);
        ChromeSharedPreferences.getInstance().writeInt(keyPrefix, 1);
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mSigninManager.signOut(SignoutReason.TEST);
                    mSigninManager.runAfterOperationInProgress(
                            () -> {
                                assertEquals(
                                        0,
                                        ChromeSharedPreferences.getInstance().readInt(keyPrefix));
                            });
                });
    }

    @Test
    @MediumTest
    public void testCallbackNotifiedWhenNoOperationIsInProgress() {
        AtomicInteger callCount = new AtomicInteger(0);

        ThreadUtils.runOnUiThreadBlocking(
                () -> mSigninManager.runAfterOperationInProgress(callCount::incrementAndGet));
        CriteriaHelper.pollUiThread(() -> callCount.get() == 1);
    }

    @Test
    @MediumTest
    public void testCallbackNotifiedOnSignout() {
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);

        AtomicInteger callCount = new AtomicInteger(0);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mSigninManager.signOut(SignoutReason.TEST);
                    mSigninManager.runAfterOperationInProgress(callCount::incrementAndGet);
                    assertEquals(0, callCount.get());
                });

        CriteriaHelper.pollUiThread(() -> callCount.get() == 1);
    }

    @Test
    @MediumTest
    public void testCallbackNotifiedOnSignin() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);

        AtomicInteger callCount = new AtomicInteger(0);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mSigninManager.signin(
                            TestAccounts.ACCOUNT1,
                            SigninAccessPoint.WEB_SIGNIN,
                            new SigninManager.SignInCallback() {});
                    mSigninManager.runAfterOperationInProgress(callCount::incrementAndGet);
                    assertEquals(0, callCount.get());
                });

        CriteriaHelper.pollUiThread(() -> callCount.get() == 1);
    }

    @Test
    @MediumTest
    public void testSignInStateObserverCalledOnSignIn() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(mSigninManager.isSigninAllowed());
                    mSigninManager.signin(
                            TestAccounts.ACCOUNT1,
                            SigninAccessPoint.START_PAGE,
                            new SigninManager.SignInCallback() {});
                });

        verify(mSignInStateObserver, timeout(CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL).times(3))
                .onSignInAllowedChanged();
        verify(mSignInStateObserver, timeout(CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL))
                .onSignOutAllowedChanged();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertFalse(mSigninManager.isSigninAllowed());
                    assertTrue(mSigninManager.isSignOutAllowed());
                });
    }

    @Test
    @MediumTest
    public void testSignInStateObserverCalledOnSignOut() {
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(mSigninManager.isSignOutAllowed());
                    mSigninManager.signOut(SignoutReason.TEST);
                });

        verify(mSignInStateObserver, times(3)).onSignInAllowedChanged();
        verify(mSignInStateObserver, timeout(CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL).times(2))
                .onSignOutAllowedChanged();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(mSigninManager.isSigninAllowed());
                    assertFalse(mSigninManager.isSignOutAllowed());
                });
    }

    @Test
    @MediumTest
    public void testSignOutNotAllowedForChildAccounts() {
        mSigninTestRule.addChildTestAccountThenWaitForSignin();
        assertNotNull(mSigninTestRule.getPrimaryAccount());

        ThreadUtils.runOnUiThreadBlocking(() -> assertFalse(mSigninManager.isSignOutAllowed()));
    }

    @Test
    @MediumTest
    public void testSignOutWhenSigninAllowedBecomesFalse_managedAccountPreservesData() {
        mSigninTestRule.addAccountThenSignin(TestAccounts.MANAGED_ACCOUNT);
        GURL url = new GURL(UrlConstants.ABOUT_URL);
        BookmarkId bookmarkId = addBookmark("test", url);

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        UserPrefs.get(mActivityTestRule.getProfile(false))
                                .setBoolean(Pref.SIGNIN_ALLOWED, false));

        CriteriaHelper.pollUiThread(() -> !mIdentityManager.hasPrimaryAccount());
        verify(mSignInStateObserver, timeout(CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL))
                .onSignedOut();
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        assertNotNull(
                                "Bookmark should not have been wiped",
                                mBookmarkModel.getBookmarkById(bookmarkId)));
    }

    @Test
    @MediumTest
    public void testDoesNotSignOutWhileSignInInProgress_abortsSignIn() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        SigninManagerImplJni.setInstanceForTesting(mNativeMock);
        SigninManager.SignInCallback callback = mock(SigninManager.SignInCallback.class);
        ArgumentCaptor<Runnable> policyCallbackCaptor = ArgumentCaptor.forClass(Runnable.class);

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mSigninManager.signin(
                                TestAccounts.ACCOUNT1, SigninAccessPoint.START_PAGE, callback));
        verify(mNativeMock)
                .fetchAndApplyCloudPolicy(
                        anyLong(), eq(TestAccounts.ACCOUNT1), policyCallbackCaptor.capture());

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        UserPrefs.get(mActivityTestRule.getProfile(false))
                                .setBoolean(Pref.SIGNIN_ALLOWED, false));
        // Drain UI_DEFAULT tasks before resuming sign-in; sign-out must not run.
        ThreadUtils.runOnUiThreadBlocking(() -> {});
        verify(mSignInStateObserver, never()).onSignedOut();

        // Resuming sign-in fails in native PrimaryAccountMutatorImpl::SetPrimaryAccount() with
        // PrimaryAccountError.SIGNIN_NOT_ALLOWED and aborts cleanly.
        ThreadUtils.runOnUiThreadBlocking(() -> policyCallbackCaptor.getValue().run());
        // Drain UI_DEFAULT tasks posted by notifyCallbacksWaitingForOperation().
        ThreadUtils.runOnUiThreadBlocking(() -> {});

        verify(callback).onSignInAborted();
        verify(callback, never()).onSignInComplete();
        verify(mNativeMock, never()).wipeGoogleServiceWorkerCaches(anyLong(), any());
        verify(mSignInStateObserver, never()).onSignedOut();
        assertNull(mSigninTestRule.getPrimaryAccount());
    }

    @Test
    @MediumTest
    public void testDoesNotDoubleSignOutWhenSignOutAlreadyInProgress() {
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);
        SigninManagerImplJni.setInstanceForTesting(mNativeMock);
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.SignOut.Completed", SignoutReason.USER_CLICKED_SIGNOUT_SETTINGS);
        ArgumentCaptor<Runnable> wipeCachesCallbackCaptor = ArgumentCaptor.forClass(Runnable.class);

        ThreadUtils.runOnUiThreadBlocking(
                () -> mSigninManager.signOut(SignoutReason.USER_CLICKED_SIGNOUT_SETTINGS));
        verify(mNativeMock)
                .wipeGoogleServiceWorkerCaches(anyLong(), wipeCachesCallbackCaptor.capture());

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        UserPrefs.get(mActivityTestRule.getProfile(false))
                                .setBoolean(Pref.SIGNIN_ALLOWED, false));
        ThreadUtils.runOnUiThreadBlocking(() -> wipeCachesCallbackCaptor.getValue().run());
        // Drain UI_DEFAULT tasks posted by notifyCallbacksWaitingForOperation().
        ThreadUtils.runOnUiThreadBlocking(() -> {});

        verify(mNativeMock).wipeGoogleServiceWorkerCaches(anyLong(), any());
        verify(mSignInStateObserver).onSignedOut();
        assertNull(mSigninTestRule.getPrimaryAccount());
        histogramWatcher.assertExpected();
    }

    @Test
    @MediumTest
    public void testDefersSignOutWhileWipeUserDataInProgress() {
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);
        SigninManagerImplJni.setInstanceForTesting(mNativeMock);
        doAnswer(
                        invocation -> {
                            invocation.<Runnable>getArgument(1).run();
                            return null;
                        })
                .when(mNativeMock)
                .wipeGoogleServiceWorkerCaches(anyLong(), any());
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.SignOut.Completed", SignoutReason.PREF_CHANGED);
        ArgumentCaptor<Runnable> wipeProfileCallbackCaptor =
                ArgumentCaptor.forClass(Runnable.class);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mSigninManager.wipeSyncUserData(() -> {});
                    UserPrefs.get(mActivityTestRule.getProfile(false))
                            .setBoolean(Pref.SIGNIN_ALLOWED, false);
                });
        verify(mNativeMock).wipeProfileData(anyLong(), wipeProfileCallbackCaptor.capture());

        // Drain UI_DEFAULT tasks; runAfterOperationInProgress() must defer sign-out while
        // wipeSyncUserData is still running.
        ThreadUtils.runOnUiThreadBlocking(() -> {});
        ThreadUtils.runOnUiThreadBlocking(() -> assertTrue(mIdentityManager.hasPrimaryAccount()));
        verify(mSignInStateObserver, never()).onSignedOut();

        ThreadUtils.runOnUiThreadBlocking(() -> wipeProfileCallbackCaptor.getValue().run());

        CriteriaHelper.pollUiThread(() -> !mIdentityManager.hasPrimaryAccount());
        verify(mSignInStateObserver, timeout(CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL))
                .onSignedOut();
        assertNull(mSigninTestRule.getPrimaryAccount());
        histogramWatcher.assertExpected();
    }

    @Test
    @MediumTest
    public void testSignInIsSupportedWithGooglePlayServicesAvailable() {
        mExternalAuthUtils.setCanUseGooglePlayServices(true);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(
                            mSigninManager.isSigninSupported(
                                    /* requireUpdatedPlayServices= */ true));
                    assertTrue(
                            mSigninManager.isSigninSupported(
                                    /* requireUpdatedPlayServices= */ false));
                });
    }

    @Test
    @MediumTest
    public void testSignInIsSupportedWithGooglePlayServicesNotAvailable() {
        mExternalAuthUtils.setCanUseGooglePlayServices(false);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertFalse(
                            mSigninManager.isSigninSupported(
                                    /* requireUpdatedPlayServices= */ true));
                    assertTrue(
                            mSigninManager.isSigninSupported(
                                    /* requireUpdatedPlayServices= */ false));
                });
    }

    @Test
    @MediumTest
    public void testIsSwitchAccountAllowed_signinNotSupported() {
        mExternalAuthUtils.setGooglePlayServicesMissing(true);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertFalse(mSigninManager.isSwitchAccountAllowed());
                });
    }

    @Test
    @MediumTest
    public void testDidAccountFetchSucceed() {
        assertTrue(mSigninManager.didAccountsFetchSucceed());

        mSigninTestRule.setAccountFetchFailed();
        assertFalse(mSigninManager.didAccountsFetchSucceed());
    }

    @Test
    @MediumTest
    @EnableFeatures(SigninFeatures.DISABLE_ADD_ACCOUNT_WHEN_RESTRICTED)
    public void testCanAddAccount_addingAllowed() {
        assertTrue(mSigninManager.canAddAccount());
    }

    @Test
    @MediumTest
    @EnableFeatures(SigninFeatures.DISABLE_ADD_ACCOUNT_WHEN_RESTRICTED)
    public void testCanAddAccount_addingBlocked_flagEnabled() {
        mSigninTestRule.setAddingAccountsAllowed(false);

        assertFalse(mSigninManager.canAddAccount());
    }

    @Test
    @MediumTest
    @DisableFeatures(SigninFeatures.DISABLE_ADD_ACCOUNT_WHEN_RESTRICTED)
    public void testCanAddAccount_addingBlocked_flagDisabled() {
        mSigninTestRule.setAddingAccountsAllowed(false);

        assertTrue(mSigninManager.canAddAccount());
    }

    @Test
    @MediumTest
    @EnableFeatures(SigninFeatures.DISABLE_ADD_ACCOUNT_WHEN_RESTRICTED)
    public void testIsSigninSupported_noAccountsAndAddingBlocked_flagEnabled() {
        mExternalAuthUtils.setCanUseGooglePlayServices(true);
        mSigninTestRule.setAddingAccountsAllowed(false);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertFalse(
                            mSigninManager.isSigninSupported(
                                    /* requireUpdatedPlayServices= */ false));
                    assertFalse(
                            mSigninManager.isSigninSupported(
                                    /* requireUpdatedPlayServices= */ true));
                    assertFalse(mSigninManager.isSigninAllowed());
                });
    }

    @Test
    @MediumTest
    @DisableFeatures(SigninFeatures.DISABLE_ADD_ACCOUNT_WHEN_RESTRICTED)
    public void testIsSigninSupported_noAccountsAndAddingBlocked_flagDisabled() {
        mSigninTestRule.setAddingAccountsAllowed(false);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(
                            mSigninManager.isSigninSupported(
                                    /* requireUpdatedPlayServices= */ false));
                    assertTrue(mSigninManager.isSigninAllowed());
                });
    }

    @Test
    @MediumTest
    @EnableFeatures(SigninFeatures.DISABLE_ADD_ACCOUNT_WHEN_RESTRICTED)
    public void testIsSigninSupported_noAccountsAndAddingAllowed() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(
                            mSigninManager.isSigninSupported(
                                    /* requireUpdatedPlayServices= */ false));
                    assertTrue(mSigninManager.isSigninAllowed());
                });
    }

    @Test
    @MediumTest
    @EnableFeatures(SigninFeatures.DISABLE_ADD_ACCOUNT_WHEN_RESTRICTED)
    public void testIsSigninSupported_accountOnDeviceAndAddingBlocked() {
        mSigninTestRule.setAddingAccountsAllowed(false);
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(
                            mSigninManager.isSigninSupported(
                                    /* requireUpdatedPlayServices= */ false));
                    assertTrue(mSigninManager.isSigninAllowed());
                });
    }

    @Test
    @MediumTest
    @EnableFeatures(SigninFeatures.DISABLE_ADD_ACCOUNT_WHEN_RESTRICTED)
    public void testIsSigninSupported_accountFetchFailedAndAddingBlocked() {
        mSigninTestRule.setAddingAccountsAllowed(false);
        mSigninTestRule.setAccountFetchFailed();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(
                            mSigninManager.isSigninSupported(
                                    /* requireUpdatedPlayServices= */ false));
                    assertTrue(mSigninManager.isSigninAllowed());
                });
    }

    @Test
    @MediumTest
    @EnableFeatures(SigninFeatures.DISABLE_ADD_ACCOUNT_WHEN_RESTRICTED)
    public void testIsSigninSupported_forcedSigninAndAddingBlocked() {
        mSigninTestRule.setAddingAccountsAllowed(false);
        ThreadUtils.runOnUiThreadBlocking(
                () -> LocalStatePrefs.get().setBoolean(Pref.FORCE_BROWSER_SIGNIN, true));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(
                            mSigninManager.isSigninSupported(
                                    /* requireUpdatedPlayServices= */ false));
                    assertTrue(mSigninManager.isSigninAllowed());
                });
    }

    @Test
    @MediumTest
    @SigninTestRule.BlockGetAccounts
    @EnableFeatures(SigninFeatures.DISABLE_ADD_ACCOUNT_WHEN_RESTRICTED)
    public void testIsSigninSupported_accountsLoadingAndAddingBlocked() {
        mSigninTestRule.setAddingAccountsAllowed(false);

        // The answer isn't known while the account list is loading.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(
                            mSigninManager.isSigninSupported(
                                    /* requireUpdatedPlayServices= */ false));
                    assertTrue(mSigninManager.isSigninAllowed());
                });

        mSigninTestRule.unblockGetAccounts();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertFalse(
                            mSigninManager.isSigninSupported(
                                    /* requireUpdatedPlayServices= */ false));
                    assertFalse(mSigninManager.isSigninAllowed());
                });
    }

    @Test
    @MediumTest
    @EnableFeatures(SigninFeatures.SUPPORT_RESTRICT_SIGNIN_TO_PATTERN_POLICY)
    public void testPrimaryAccountEligibility() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);
        mSigninTestRule.addAccount(TestAccounts.MANAGED_ACCOUNT);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Without a pattern, every account is eligible, even if unknown.
                    assertFalse(mSigninManager.isPrimaryAccountEligibilityRestrictedByPolicy());
                    assertEquals(
                            PrimaryAccountEligibility.ELIGIBLE,
                            mSigninManager.getPrimaryAccountEligibility(
                                    TestAccounts.ACCOUNT1.getId()));
                    assertNull(
                            mIdentityManager.findExtendedAccountInfoByAccountId(
                                    TestAccounts.ACCOUNT2.getId()));
                    assertEquals(
                            PrimaryAccountEligibility.ELIGIBLE,
                            mSigninManager.getPrimaryAccountEligibility(
                                    TestAccounts.ACCOUNT2.getId()));

                    // With a pattern, only matching known accounts are eligible.
                    LocalStatePrefs.get()
                            .setString(Pref.GOOGLE_SERVICES_USERNAME_PATTERN, ".*@example\\.com");
                    assertTrue(mSigninManager.isPrimaryAccountEligibilityRestrictedByPolicy());
                    assertEquals(
                            PrimaryAccountEligibility.ELIGIBLE,
                            mSigninManager.getPrimaryAccountEligibility(
                                    TestAccounts.MANAGED_ACCOUNT.getId()));
                    assertEquals(
                            PrimaryAccountEligibility.NOT_ALLOWED_BY_POLICY,
                            mSigninManager.getPrimaryAccountEligibility(
                                    TestAccounts.ACCOUNT1.getId()));
                    assertEquals(
                            PrimaryAccountEligibility.NOT_ALLOWED_BY_POLICY,
                            mSigninManager.getPrimaryAccountEligibility(
                                    TestAccounts.ACCOUNT2.getId()));

                    // Unknown accounts aren't eligible even under a catch-all pattern.
                    LocalStatePrefs.get().setString(Pref.GOOGLE_SERVICES_USERNAME_PATTERN, ".*");
                    assertEquals(
                            PrimaryAccountEligibility.NOT_ALLOWED_BY_POLICY,
                            mSigninManager.getPrimaryAccountEligibility(
                                    TestAccounts.ACCOUNT2.getId()));

                    // An invalid pattern blocks even known accounts.
                    LocalStatePrefs.get().setString(Pref.GOOGLE_SERVICES_USERNAME_PATTERN, "[");
                    assertEquals(
                            PrimaryAccountEligibility.NOT_ALLOWED_BY_POLICY,
                            mSigninManager.getPrimaryAccountEligibility(
                                    TestAccounts.MANAGED_ACCOUNT.getId()));
                });

        // A previously eligible account stops being eligible once removed from IdentityManager.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        LocalStatePrefs.get()
                                .setString(
                                        Pref.GOOGLE_SERVICES_USERNAME_PATTERN, ".*@example\\.com"));
        mSigninTestRule.removeAccount(TestAccounts.MANAGED_ACCOUNT.getId());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertNull(
                            mIdentityManager.findExtendedAccountInfoByAccountId(
                                    TestAccounts.MANAGED_ACCOUNT.getId()));
                    assertEquals(
                            PrimaryAccountEligibility.NOT_ALLOWED_BY_POLICY,
                            mSigninManager.getPrimaryAccountEligibility(
                                    TestAccounts.MANAGED_ACCOUNT.getId()));

                    LocalStatePrefs.get().clearPref(Pref.GOOGLE_SERVICES_USERNAME_PATTERN);
                    assertFalse(mSigninManager.isPrimaryAccountEligibilityRestrictedByPolicy());
                    assertEquals(
                            PrimaryAccountEligibility.ELIGIBLE,
                            mSigninManager.getPrimaryAccountEligibility(
                                    TestAccounts.MANAGED_ACCOUNT.getId()));
                });
    }

    @Test
    @MediumTest
    @DisableFeatures(SigninFeatures.SUPPORT_RESTRICT_SIGNIN_TO_PATTERN_POLICY)
    public void testPrimaryAccountEligibility_featureDisabled() {
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    LocalStatePrefs.get()
                            .setString(Pref.GOOGLE_SERVICES_USERNAME_PATTERN, ".*@example\\.com");
                    assertFalse(mSigninManager.isPrimaryAccountEligibilityRestrictedByPolicy());
                    assertEquals(
                            PrimaryAccountEligibility.ELIGIBLE,
                            mSigninManager.getPrimaryAccountEligibility(
                                    TestAccounts.ACCOUNT1.getId()));
                    assertNull(
                            mIdentityManager.findExtendedAccountInfoByAccountId(
                                    TestAccounts.ACCOUNT2.getId()));
                    assertEquals(
                            PrimaryAccountEligibility.ELIGIBLE,
                            mSigninManager.getPrimaryAccountEligibility(
                                    TestAccounts.ACCOUNT2.getId()));
                });
    }

    @Test
    @MediumTest
    @EnableFeatures(SigninFeatures.SUPPORT_RESTRICT_SIGNIN_TO_PATTERN_POLICY)
    public void testSignInStateObserverCalledOnUsernamePatternChange() {
        mSigninTestRule.addAccount(TestAccounts.MANAGED_ACCOUNT);
        final List<Boolean> restrictedStatesObserved = new ArrayList<>();
        final List<Integer> eligibilitiesObserved = new ArrayList<>();
        // Each call adds one entry to both lists, so the lists also show how often the observer
        // was called. mSignInStateObserver isn't stubbed for this, because SigninManager calls it
        // from tasks posted to the UI thread, and such a call can race with the stubbing.
        final SigninManager.SignInStateObserver observer =
                new SigninManager.SignInStateObserver() {
                    @Override
                    public void onPrimaryAccountEligibilityChanged() {
                        restrictedStatesObserved.add(
                                mSigninManager.isPrimaryAccountEligibilityRestrictedByPolicy());
                        eligibilitiesObserved.add(
                                mSigninManager.getPrimaryAccountEligibility(
                                        TestAccounts.MANAGED_ACCOUNT.getId()));
                    }
                };

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mSigninManager.addSignInStateObserver(observer);

                    LocalStatePrefs.get()
                            .setString(Pref.GOOGLE_SERVICES_USERNAME_PATTERN, ".*@example\\.com");
                    assertEquals(List.of(true), restrictedStatesObserved);
                    assertEquals(
                            List.of(PrimaryAccountEligibility.ELIGIBLE), eligibilitiesObserved);

                    // A change from one pattern to another also notifies the observer.
                    LocalStatePrefs.get()
                            .setString(Pref.GOOGLE_SERVICES_USERNAME_PATTERN, ".*@other\\.com");
                    assertEquals(List.of(true, true), restrictedStatesObserved);
                    assertEquals(
                            List.of(
                                    PrimaryAccountEligibility.ELIGIBLE,
                                    PrimaryAccountEligibility.NOT_ALLOWED_BY_POLICY),
                            eligibilitiesObserved);

                    LocalStatePrefs.get().clearPref(Pref.GOOGLE_SERVICES_USERNAME_PATTERN);
                    assertEquals(List.of(true, true, false), restrictedStatesObserved);
                    assertEquals(
                            List.of(
                                    PrimaryAccountEligibility.ELIGIBLE,
                                    PrimaryAccountEligibility.NOT_ALLOWED_BY_POLICY,
                                    PrimaryAccountEligibility.ELIGIBLE),
                            eligibilitiesObserved);

                    mSigninManager.removeSignInStateObserver(observer);
                });
    }

    @Test
    @MediumTest
    @DisableFeatures(SigninFeatures.SUPPORT_RESTRICT_SIGNIN_TO_PATTERN_POLICY)
    public void testSignInStateObserverNotCalledOnUsernamePatternChange_featureDisabled() {
        final AtomicInteger eligibilityChangeCount = new AtomicInteger();
        final SigninManager.SignInStateObserver observer =
                new SigninManager.SignInStateObserver() {
                    @Override
                    public void onPrimaryAccountEligibilityChanged() {
                        eligibilityChangeCount.incrementAndGet();
                    }
                };

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mSigninManager.addSignInStateObserver(observer);

                    LocalStatePrefs.get()
                            .setString(Pref.GOOGLE_SERVICES_USERNAME_PATTERN, ".*@example\\.com");
                    assertEquals(0, eligibilityChangeCount.get());

                    mSigninManager.removeSignInStateObserver(observer);
                });
    }

    @Test
    @MediumTest
    @SigninTestRule.BlockGetAccounts
    @EnableFeatures(SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS)
    public void testAccountFetchFailedSetsRefreshTokensLoadingFailed() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mIdentityManager.addObserver(mIdentityManagerObserver);
                    assertEquals(
                            IdentityManager.RefreshTokensLoadingState.IN_PROGRESS,
                            mIdentityManager.getRefreshTokensLoadingState());
                });

        mSigninTestRule.setAccountFetchFailed();
        mSigninTestRule.unblockGetAccounts();

        verify(mIdentityManagerObserver)
                .onRefreshTokensLoaded(IdentityManager.RefreshTokensLoadingState.FAILED);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(
                            IdentityManager.RefreshTokensLoadingState.FAILED,
                            mIdentityManager.getRefreshTokensLoadingState());
                });

        // Subsequent account seeding should reset the failed state.
        mSigninTestRule.addAccount(TestAccounts.ACCOUNT1);

        verify(mIdentityManagerObserver)
                .onRefreshTokensLoaded(IdentityManager.RefreshTokensLoadingState.SUCCEEDED);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(
                            IdentityManager.RefreshTokensLoadingState.SUCCEEDED,
                            mIdentityManager.getRefreshTokensLoadingState());
                    mIdentityManager.removeObserver(mIdentityManagerObserver);
                });
    }

    @Test
    @MediumTest
    @EnableFeatures(SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS)
    public void
            testAccountFetchFailedAfterRefreshTokensLoadedDoesNotSetRefreshTokensLoadingFailed() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mIdentityManager.addObserver(mIdentityManagerObserver);
                    assertEquals(
                            IdentityManager.RefreshTokensLoadingState.SUCCEEDED,
                            mIdentityManager.getRefreshTokensLoadingState());
                });

        var blocker = mSigninTestRule.blockGetAccountsUpdate();
        mSigninTestRule.setAccountFetchFailed();
        blocker.close();

        assertFalse(mSigninManager.didAccountsFetchSucceed());
        verifyNoInteractions(mIdentityManagerObserver);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(
                            IdentityManager.RefreshTokensLoadingState.SUCCEEDED,
                            mIdentityManager.getRefreshTokensLoadingState());
                    mIdentityManager.removeObserver(mIdentityManagerObserver);
                });
    }

    private void verifyDataNotWipedOnSignout() {
        GURL url = new GURL(UrlConstants.ABOUT_URL);
        BookmarkId bookmarkId = addBookmark("test", url);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Trigger the sign out flow without wiping user data.
                    mSigninManager.signOut(SignoutReason.TEST);
                    mSigninManager.runAfterOperationInProgress(
                            () -> {
                                assertNotNull(
                                        "Bookmark should not have been wiped",
                                        mBookmarkModel.getBookmarkById(bookmarkId));
                            });
                });
    }

    private BookmarkId addBookmark(String title, GURL url) {
        BookmarkTestUtil.readPartnerBookmarks(mActivityTestRule.getActivityTestRule());
        BookmarkTestUtil.waitForBookmarkModelLoaded(mBookmarkModel);
        return ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mBookmarkModel.addBookmark(
                                mBookmarkModel.getMobileFolderId(), 0, title, url));
    }

    private static class FakeExternalAuthUtils extends ExternalAuthUtils {
        private volatile boolean mCanUseGooglePlayServices;
        private volatile boolean mIsGooglePlayServicesMissing;

        void setCanUseGooglePlayServices(boolean canUse) {
            mCanUseGooglePlayServices = canUse;
        }

        void setGooglePlayServicesMissing(boolean missing) {
            mIsGooglePlayServicesMissing = missing;
        }

        @Override
        public boolean isGooglePlayServicesMissing(Context context) {
            return mIsGooglePlayServicesMissing;
        }

        @Override
        public boolean canUseGooglePlayServices(UserRecoverableErrorHandler errorHandler) {
            return mCanUseGooglePlayServices;
        }

        @Override
        public boolean isGoogleSigned(@Nullable String packageName) {
            // TODO(crbug.com/589280536): Return true to match prod behavior.
            return false;
        }
    }
}
