// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.signin.fullscreen_signin;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.junit.Assume.assumeFalse;
import static org.junit.Assume.assumeTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import android.animation.Animator;
import android.animation.Animator.AnimatorListener;
import android.content.Context;
import android.view.ViewGroup;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.ParameterizedRobolectricTestRunner;
import org.robolectric.ParameterizedRobolectricTestRunner.Parameters;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.shadows.ShadowLooper;
import org.robolectric.shadows.ShadowToast;

import org.chromium.base.DeviceInfo;
import org.chromium.base.FeatureOverrides;
import org.chromium.base.Promise;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRule;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.prefs.LocalStatePrefs;
import org.chromium.chrome.browser.privacy.settings.PrivacyPreferencesManager;
import org.chromium.chrome.browser.profiles.FakeProfileAttributesStorage;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileAttributesStorage;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.signin.services.AccountPreviewDataService;
import org.chromium.chrome.browser.signin.services.AccountPreviewPreference;
import org.chromium.chrome.browser.signin.services.BadgeConfig;
import org.chromium.chrome.browser.signin.services.DisplayableProfileData;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.signin.services.SigninManager.SignInCallback;
import org.chromium.chrome.browser.signin.services.SigninManager.SignInStateObserver;
import org.chromium.chrome.browser.signin.services.SigninMetricsUtils;
import org.chromium.chrome.browser.signin.services.SigninMetricsUtilsJni;
import org.chromium.chrome.browser.sync.SyncServiceFactory;
import org.chromium.chrome.browser.ui.signin.ForcedSigninStatusProvider;
import org.chromium.chrome.browser.ui.signin.R;
import org.chromium.chrome.browser.ui.signin.SigninAndHistorySyncCoordinator.SigninFlow;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninCoordinator.Delegate;
import org.chromium.chrome.test.util.browser.signin.AccountManagerTestRule;
import org.chromium.components.externalauth.ExternalAuthUtils;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.signin.AccountManagerFacade.ChildAccountStatusListener;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.signin.base.AccountInfo;
import org.chromium.components.signin.metrics.AccountConsistencyPromoAction;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.components.signin.metrics.SigninFunnelEvent;
import org.chromium.components.signin.metrics.SignoutReason;
import org.chromium.components.signin.test.util.AccountCapabilitiesBuilder;
import org.chromium.components.signin.test.util.FakeAccountManagerFacade;
import org.chromium.components.signin.test.util.TestAccounts;
import org.chromium.components.sync.DataType;
import org.chromium.components.sync.SyncService;
import org.chromium.components.sync.UserSelectableType;
import org.chromium.components.sync.protocol.SyncEnums.DeviceFormFactor;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.google_apis.gaia.CoreAccountId;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.widget.ToastManager;

import java.util.Arrays;
import java.util.Collection;
import java.util.List;
import java.util.Locale;

/**
 * Unit tests for {@link FullscreenSigninMediator} and {@link FullscreenSigninMediatorLegacy}.
 *
 * <p>TODO(crbug.com/493130564, crbug.com/491392611): Revert to regular runner after
 * MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS and FULLSCREEN_SIGNIN_MEDIATOR_STATE_MACHINE launch.
 */
@RunWith(ParameterizedRobolectricTestRunner.class)
public class FullscreenSigninMediatorTest {
    @Rule(order = Rule.DEFAULT_ORDER - 1)
    public final BaseRobolectricTestRule mBaseRule = new BaseRobolectricTestRule();

    @Parameters(name = "{index}_isIdentityMgr={0}_isStateMachine={1}")
    public static Collection<Object[]> parameters() {
        // The state machine mediator reads accounts only from IdentityManager and assumes
        // MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS is enabled, so {false, true} is not tested.
        return Arrays.asList(new Object[][] {{false, false}, {true, false}, {true, true}});
    }

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    private final FakeAccountManagerFacade mFakeAccountManagerFacade =
            spy(new FakeAccountManagerFacade());

    @Rule
    public final AccountManagerTestRule mAccountManagerTestRule =
            new AccountManagerTestRule(mFakeAccountManagerFacade);

    @Mock private Delegate mDelegateMock;
    @Mock private ModalDialogManager mModalDialogManagerMock;
    @Mock private PrivacyPreferencesManager mPrivacyPreferencesManagerMock;
    @Mock private ProfileProvider mProfileProviderMock;
    @Mock private Profile mProfileMock;
    @Mock private SigninManager mSigninManagerMock;
    @Mock private AccountPreviewDataService mAccountPreviewDataServiceMock;
    @Mock private ForcedSigninStatusProvider mForcedSigninStatusProviderMock;
    @Mock private SigninMetricsUtils.Natives mSigninMetricsUtilsJniMock;
    @Mock private ExternalAuthUtils mExternalAuthUtilsMock;
    @Mock private PrefService mPrefServiceMock;
    @Mock private SyncService mSyncServiceMock;
    @Captor private ArgumentCaptor<SignInCallback> mSignInCallbackCaptor;
    @Captor private ArgumentCaptor<Runnable> mSignOutCallbackCaptor;

    private final OneshotSupplierImpl<ProfileProvider> mProfileSupplier =
            new OneshotSupplierImpl<>();
    private OneshotSupplierImpl<Boolean> mPolicyLoadListener = new OneshotSupplierImpl<>();
    private SettableMonotonicObservableSupplier<Boolean> mChildAccountStatusSupplier =
            ObservableSuppliers.createMonotonic();
    private final Promise<Void> mNativeInitializationPromise = new Promise<>();
    private final FakeProfileAttributesStorage mProfileAttributesStorage =
            new FakeProfileAttributesStorage();
    private final boolean mIsIdentityManagerSourceOfAccounts;
    private final boolean mIsStateMachineEnabled;

    private FullscreenSigninCoordinator.Mediator mMediator;
    private PropertyModel mModel;

    // Config used by createMediator(). Tests can change these before calling it.
    private int mLogoId;
    private String mSelectedAccountEmail;
    private @SigninAccessPoint int mAccessPoint = SigninAccessPoint.START_PAGE;

    public FullscreenSigninMediatorTest(
            boolean isIdentityManagerSourceOfAccounts, boolean isStateMachineEnabled) {
        mIsIdentityManagerSourceOfAccounts = isIdentityManagerSourceOfAccounts;
        mIsStateMachineEnabled = isStateMachineEnabled;
    }

    @Before
    public void setUp() {
        // The account picker tests inflate real account rows, which need a theme and read
        // SMART_EMAIL_LINE_BREAKING.
        RuntimeEnvironment.getApplication().setTheme(R.style.Theme_BrowserUI_DayNight);
        FeatureOverrides.enable(SigninFeatures.SMART_EMAIL_LINE_BREAKING);
        FeatureOverrides.overrideFlag(
                SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS,
                mIsIdentityManagerSourceOfAccounts);
        FeatureOverrides.overrideFlag(
                SigninFeatures.FULLSCREEN_SIGNIN_MEDIATOR_STATE_MACHINE, mIsStateMachineEnabled);
        ProfileAttributesStorage.setInstanceForTesting(mProfileAttributesStorage);

        IdentityServicesProvider.setSigninManagerForTesting(mSigninManagerMock);
        lenient().when(mSigninManagerMock.canAddAccount()).thenReturn(true);
        IdentityServicesProvider.setAccountPreviewDataServiceForTesting(
                mAccountPreviewDataServiceMock);
        ForcedSigninStatusProvider.setInstanceForTesting(mForcedSigninStatusProviderMock);
        SigninMetricsUtilsJni.setInstanceForTesting(mSigninMetricsUtilsJniMock);

        lenient().when(mProfileProviderMock.getOriginalProfile()).thenReturn(mProfileMock);
        mProfileSupplier.set(mProfileProviderMock);
        UserPrefs.setPrefServiceForTesting(mProfileMock, mPrefServiceMock);

        lenient().when(mDelegateMock.getProfileSupplier()).thenReturn(mProfileSupplier);
        // Like the first run, which most tests here exercise, the screen has a welcome version.
        lenient().when(mDelegateMock.isWelcomeScreenSupported()).thenReturn(true);
        when(mDelegateMock.getNativeInitializationPromise())
                .thenReturn(mNativeInitializationPromise);
        when(mDelegateMock.getPolicyLoadListener()).thenReturn(mPolicyLoadListener);
        when(mDelegateMock.getChildAccountStatusSupplier()).thenReturn(mChildAccountStatusSupplier);

        // Policies and child account status are ready, while native initialization is fulfilled in
        // initializeNative().
        mPolicyLoadListener.set(false);
        mChildAccountStatusSupplier.set(false);
    }

    @After
    public void tearDown() {
        destroyMediator();
        ShadowToast.reset();
        ToastManager.resetForTesting();
    }

    @Test
    public void testInitialLoadWhenAllInputsReadyAtConstruction_doesNotRecordLoadHistograms() {
        setUpSigninSupported(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mNativeInitializationPromise.fulfill(null);

        createMediator();

        assertLoadingSpinnerVisibility(false);
        assertSelectedAccountIsDisplayed(TestAccounts.ACCOUNT1);
        assertTrue(mModel.get(FullscreenSigninProperties.IS_SIGNIN_SUPPORTED));
        assertFalse(mModel.get(FullscreenSigninProperties.SHOULD_HIDE_DISMISS_BUTTON));
        verify(mDelegateMock, times(1)).onInitialLoadCompleted();
        verify(mSigninMetricsUtilsJniMock)
                .logSigninFunnelEvent(
                        SigninAccessPoint.START_PAGE, SigninFunnelEvent.PROMO_SHOWN_WITH_ACCOUNT);
        verify(mDelegateMock, never()).recordNativeInitializedHistogram();
        verify(mDelegateMock, never()).recordLoadCompletedHistograms(anyInt());
    }

    @Test
    public void testInitialLoadWhenOnlyPoliciesMissingAtConstruction_recordsLoadHistograms() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mPolicyLoadListener = new OneshotSupplierImpl<>();
        when(mDelegateMock.getPolicyLoadListener()).thenReturn(mPolicyLoadListener);
        mNativeInitializationPromise.fulfill(null);

        createMediator();
        mPolicyLoadListener.set(false);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mDelegateMock, times(1)).recordNativeInitializedHistogram();
        verify(mDelegateMock).recordLoadCompletedHistograms(FullscreenSigninLoadPoint.POLICY_LOAD);
    }

    @Test
    public void testInitialLoadWaitsForNativeInitialization() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);

        createMediator();
        assertLoadingSpinnerVisibility(true);
        assertNoAccountIsDisplayed();
        verify(mDelegateMock, never()).onInitialLoadCompleted();
        verify(mDelegateMock, never()).recordLoadCompletedHistograms(anyInt());

        initializeNative();
        assertLoadingSpinnerVisibility(false);
        assertSelectedAccountIsDisplayed(TestAccounts.ACCOUNT1);
        InOrder inOrder = inOrder(mDelegateMock);
        inOrder.verify(mDelegateMock).recordNativeInitializedHistogram();
        inOrder.verify(mDelegateMock).onInitialLoadCompleted();
        inOrder.verify(mDelegateMock)
                .recordLoadCompletedHistograms(FullscreenSigninLoadPoint.NATIVE_INITIALIZATION);
    }

    @Test
    public void testDestroyBeforeNativeInitialization() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        createMediator();

        destroyMediator();
        initializeNative();

        assertLoadingSpinnerVisibility(true);
        assertNoAccountIsDisplayed();
        verify(mDelegateMock, never()).recordLoadCompletedHistograms(anyInt());
        verify(mDelegateMock, never()).recordNativeInitializedHistogram();
    }

    @Test
    public void testInitialLoadWaitsForAccounts() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);

        try (var blocker = mAccountManagerTestRule.blockGetAccountsUpdate()) {
            createMediator();
            initializeNative();
            assertLoadingSpinnerVisibility(true);
            assertNoAccountIsDisplayed();
            verify(mDelegateMock, never()).recordLoadCompletedHistograms(anyInt());
        }
        RobolectricUtil.runAllBackgroundAndUi();

        assertLoadingSpinnerVisibility(false);
        assertSelectedAccountIsDisplayed(TestAccounts.ACCOUNT1);
        verify(mDelegateMock)
                .recordLoadCompletedHistograms(FullscreenSigninLoadPoint.ACCOUNT_FETCHING);
    }

    @Test
    public void testInitialLoadWaitsForPolicyLoad() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mPolicyLoadListener = new OneshotSupplierImpl<>();
        when(mDelegateMock.getPolicyLoadListener()).thenReturn(mPolicyLoadListener);

        createMediator();
        initializeNative();
        assertLoadingSpinnerVisibility(true);
        verify(mDelegateMock, never()).recordLoadCompletedHistograms(anyInt());

        mPolicyLoadListener.set(false);
        RobolectricUtil.runAllBackgroundAndUi();

        assertLoadingSpinnerVisibility(false);
        assertSelectedAccountIsDisplayed(TestAccounts.ACCOUNT1);
        verify(mDelegateMock).recordLoadCompletedHistograms(FullscreenSigninLoadPoint.POLICY_LOAD);
    }

    @Test
    public void testInitialLoadWaitsForChildAccountStatusLoad() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mChildAccountStatusSupplier = ObservableSuppliers.createMonotonic();
        when(mDelegateMock.getChildAccountStatusSupplier()).thenReturn(mChildAccountStatusSupplier);

        createMediator();
        initializeNative();
        assertLoadingSpinnerVisibility(true);
        verify(mDelegateMock, never()).recordLoadCompletedHistograms(anyInt());

        mChildAccountStatusSupplier.set(false);
        RobolectricUtil.runAllBackgroundAndUi();

        assertLoadingSpinnerVisibility(false);
        assertSelectedAccountIsDisplayed(TestAccounts.ACCOUNT1);
        verify(mDelegateMock)
                .recordLoadCompletedHistograms(FullscreenSigninLoadPoint.CHILD_STATUS_LOAD);
    }

    @Test
    public void testProfileDataUpdateUpdatesSelectedAccount() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        createMediator();
        initializeNative();
        assertSelectedAccountIsDisplayed(TestAccounts.ACCOUNT1);

        AccountInfo updatedAccount =
                new AccountInfo.Builder(TestAccounts.ACCOUNT1).fullName("Updated Name").build();
        mAccountManagerTestRule.updateAccount(updatedAccount);
        RobolectricUtil.runAllBackgroundAndUi();

        assertSelectedAccountIsDisplayed(updatedAccount);
        // The initial load completes only once, even though the accounts changed afterwards.
        verify(mDelegateMock).onInitialLoadCompleted();
    }

    @Test
    public void testAccountRemovalClearsSelectedAccount() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        createMediator();
        initializeNative();
        assertSelectedAccountIsDisplayed(TestAccounts.ACCOUNT1);
        assertTrue(mModel.get(FullscreenSigninProperties.ENABLE_ACCOUNT_SELECTION));

        mAccountManagerTestRule.removeAccount(TestAccounts.ACCOUNT1.getId());
        RobolectricUtil.runAllBackgroundAndUi();

        assertNoAccountIsDisplayed();
        assertFalse(mModel.get(FullscreenSigninProperties.ENABLE_ACCOUNT_SELECTION));
    }

    @Test
    public void testSelectedAccount_keptAcrossAccountUpdates() {
        setUpSigninSupported(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT2);
        mSelectedAccountEmail = TestAccounts.ACCOUNT2.getEmail();
        createMediator();
        initializeNative();
        assertSelectedAccountIsDisplayed(TestAccounts.ACCOUNT2);

        mAccountManagerTestRule.addAccount(TestAccounts.TEST_ACCOUNT_NO_NAME);
        RobolectricUtil.runAllBackgroundAndUi();
        assertSelectedAccountIsDisplayed(TestAccounts.ACCOUNT2);

        mAccountManagerTestRule.removeAccount(TestAccounts.ACCOUNT2.getId());
        RobolectricUtil.runAllBackgroundAndUi();
        assertSelectedAccountIsDisplayed(TestAccounts.ACCOUNT1);
    }

    @Test
    public void testChildBadgeIsSetForChildAccount() {
        assumeFalse(mIsStateMachineEnabled);
        mAccountManagerTestRule.addAccount(TestAccounts.CHILD_ACCOUNT);
        createMediator();
        initializeNative();

        assertSelectedAccountIsDisplayed(TestAccounts.CHILD_ACCOUNT);
        assertTrue(mModel.get(FullscreenSigninProperties.SHOW_ACCOUNT_SUPERVISION_NOTICE));
        Context context = RuntimeEnvironment.getApplication();
        assertEquals(
                BadgeConfig.create(R.drawable.ic_account_child_20dp)
                        .withDefaultSizeChildAccountConfig()
                        .build(context),
                mMediator.getContinueButtonBadgeConfigForTesting());
        assertEquals(
                BadgeConfig.create(R.drawable.ic_account_child_40dp)
                        .withLargeChildAccountConfig()
                        .build(context),
                mMediator.getSigninAnimationBadgeConfigForTesting());
    }

    @Test
    public void testSignInWithChildAccount_usesForcedSigninAccessPoint() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        // Skip the account management check, so that sign-in is requested directly.
        when(mSigninManagerMock.getUserAcceptedAccountManagement()).thenReturn(true);
        FullscreenSigninCoordinator.disableAnimationsForTesting();
        mAccountManagerTestRule.addAccount(TestAccounts.CHILD_ACCOUNT);
        createMediator();
        initializeNative();

        // Child accounts can't skip sign-in, so they sign in with FORCED_SIGNIN rather than the
        // configured access point.
        assertTrue(mModel.get(FullscreenSigninProperties.SHOULD_HIDE_DISMISS_BUTTON));
        mModel.get(FullscreenSigninProperties.ON_CONTINUE_AS_CLICKED).onClick(null);
        verify(mSigninManagerMock)
                .signin(eq(TestAccounts.CHILD_ACCOUNT), eq(SigninAccessPoint.FORCED_SIGNIN), any());
    }

    @Test
    public void testChildBadgeIsRemovedWhenAccountStopsBeingSupervised() {
        assumeFalse(mIsStateMachineEnabled);
        mAccountManagerTestRule.addAccount(TestAccounts.CHILD_ACCOUNT);
        createMediator();
        initializeNative();
        assertSelectedAccountIsDisplayed(TestAccounts.CHILD_ACCOUNT);
        assertTrue(mModel.get(FullscreenSigninProperties.SHOW_ACCOUNT_SUPERVISION_NOTICE));
        assertNotNull(mMediator.getContinueButtonBadgeConfigForTesting());
        assertNotNull(mMediator.getSigninAnimationBadgeConfigForTesting());

        // The account stops being supervised while the screen is shown. The child account status
        // is re-checked on account list updates, simulate the resulting callback.
        AccountInfo unsupervisedAccount =
                new AccountInfo.Builder(TestAccounts.CHILD_ACCOUNT)
                        .accountCapabilities(
                                new AccountCapabilitiesBuilder()
                                        .setIsSubjectToParentalControls(false)
                                        .build())
                        .build();
        mAccountManagerTestRule.updateAccount(unsupervisedAccount);
        captureChildAccountStatusListener()
                .onStatusReady(/* isChild= */ false, /* childAccount= */ null);
        RobolectricUtil.runAllBackgroundAndUi();

        assertSelectedAccountIsDisplayed(unsupervisedAccount);
        assertFalse(mModel.get(FullscreenSigninProperties.SHOW_ACCOUNT_SUPERVISION_NOTICE));
        assertNull(mMediator.getContinueButtonBadgeConfigForTesting());
        assertNull(mMediator.getSigninAnimationBadgeConfigForTesting());
    }

    @Test
    public void testDestroyStopsObservingAccounts() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        createMediator();
        initializeNative();

        destroyMediator();
        mAccountManagerTestRule.removeAccount(TestAccounts.ACCOUNT1.getId());
        RobolectricUtil.runAllBackgroundAndUi();

        assertSelectedAccountIsDisplayed(TestAccounts.ACCOUNT1);
    }

    @Test
    public void testChildAccountStatusReadyAfterDestroy() {
        assumeFalse(mIsStateMachineEnabled);
        mAccountManagerTestRule.addAccount(TestAccounts.CHILD_ACCOUNT);
        createMediator();
        initializeNative();
        ChildAccountStatusListener listener = captureChildAccountStatusListener();

        destroyMediator();
        lenient().when(mDelegateMock.getProfileSupplier()).thenReturn(null);
        listener.onStatusReady(/* isChild= */ false, /* childAccount= */ null);

        assertTrue(mModel.get(FullscreenSigninProperties.SHOW_ACCOUNT_SUPERVISION_NOTICE));
    }

    @Test
    public void testSignInWithDefaultLogoWaitsForAnimation() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        // Skip the account management check, so that sign-in is requested directly.
        when(mSigninManagerMock.getUserAcceptedAccountManagement()).thenReturn(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        createMediator();
        initializeNative();

        mModel.get(FullscreenSigninProperties.ON_CONTINUE_AS_CLICKED).onClick(null);

        assertTrue(mModel.get(FullscreenSigninProperties.START_ANIMATION));
        AnimatorListener listener = mModel.get(FullscreenSigninProperties.ANIMATOR_LISTENER);
        assertNotNull(listener);
        // Sign-in doesn't continue until the animation ends.
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        verify(mSigninManagerMock, never()).signin(any(), anyInt(), any());

        listener.onAnimationEnd(mock(Animator.class));
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mSigninManagerMock).signin(eq(TestAccounts.ACCOUNT1), anyInt(), any());
    }

    @Test
    public void testSignInWithCustomLogoCompletesWithoutAnimation() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        // Skip the account management check, so that sign-in is requested directly.
        when(mSigninManagerMock.getUserAcceptedAccountManagement()).thenReturn(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mLogoId = R.drawable.ic_domain;
        createMediator();
        initializeNative();

        mModel.get(FullscreenSigninProperties.ON_CONTINUE_AS_CLICKED).onClick(null);

        // The animation view is hidden when a custom logo is used, so the animation isn't started.
        assertFalse(mModel.get(FullscreenSigninProperties.SHOW_ANIMATION));
        assertFalse(mModel.get(FullscreenSigninProperties.START_ANIMATION));
        assertNull(mModel.get(FullscreenSigninProperties.ANIMATOR_LISTENER));
        verify(mSigninManagerMock, never()).signin(any(), anyInt(), any());

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mSigninManagerMock).signin(eq(TestAccounts.ACCOUNT1), anyInt(), any());
    }

    @Test
    public void testSigninFunnel_promoShownWithAccount() {
        setUpSigninSupported(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        createMediator();
        verify(mSigninMetricsUtilsJniMock, never()).logSigninFunnelEvent(anyInt(), anyInt());

        initializeNative();

        InOrder inOrder = inOrder(mSigninMetricsUtilsJniMock, mDelegateMock);
        inOrder.verify(mSigninMetricsUtilsJniMock)
                .logSigninFunnelEvent(
                        SigninAccessPoint.START_PAGE, SigninFunnelEvent.PROMO_SHOWN_WITH_ACCOUNT);
        inOrder.verify(mDelegateMock).onInitialLoadCompleted();
        inOrder.verify(mDelegateMock).recordLoadCompletedHistograms(anyInt());
    }

    @Test
    public void testSigninFunnel_promoShownNoAccount() {
        setUpSigninSupported(true);
        createMediator();

        initializeNative();

        verify(mSigninMetricsUtilsJniMock)
                .logSigninFunnelEvent(
                        SigninAccessPoint.START_PAGE, SigninFunnelEvent.PROMO_SHOWN_NO_ACCOUNT);
    }

    @Test
    public void testSigninFunnel_notLoggedWhenSigninNotSupported() {
        setUpSigninSupported(false);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        createMediator();

        initializeNative();
        mMediator.reset();

        verify(mSigninMetricsUtilsJniMock, never()).logSigninFunnelEvent(anyInt(), anyInt());
        verify(mDelegateMock, never()).logPromoShownFunnelEventOnBackPress(anyInt(), anyInt());
    }

    @Test
    public void testSigninFunnel_notLoggedWhenPoliciesDisallowSignin() {
        setUpSigninSupported(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mPolicyLoadListener = new OneshotSupplierImpl<>();
        when(mDelegateMock.getPolicyLoadListener()).thenReturn(mPolicyLoadListener);
        createMediator();
        initializeNative();
        assertTrue(mModel.get(FullscreenSigninProperties.IS_SIGNIN_SUPPORTED));

        // Policies apply their prefs before they're reported as loaded.
        when(mPrefServiceMock.getBoolean(Pref.SIGNIN_ALLOWED)).thenReturn(false);
        mPolicyLoadListener.set(true);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mDelegateMock).onInitialLoadCompleted();
        verify(mSigninMetricsUtilsJniMock, never()).logSigninFunnelEvent(anyInt(), anyInt());
        assertFalse(mModel.get(FullscreenSigninProperties.IS_SIGNIN_SUPPORTED));
        assertTrue(mModel.get(FullscreenSigninProperties.SHOULD_HIDE_DISMISS_BUTTON));
    }

    @Test
    public void testSigninFunnel_notLoggedAfterDestroy() {
        setUpSigninSupported(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        createMediator();
        destroyMediator();

        initializeNative();

        verify(mSigninMetricsUtilsJniMock, never()).logSigninFunnelEvent(anyInt(), anyInt());
    }

    @Test
    public void testSigninFunnel_promoShownLoggedAgainOnReset_coordinatorReused() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        // Simulates a flow that reuses the coordinator on back press, like the FRE.
        doAnswer(
                        invocation -> {
                            SigninMetricsUtils.logSigninFunnelEvent(
                                    invocation.getArgument(0), invocation.getArgument(1));
                            return null;
                        })
                .when(mDelegateMock)
                .logPromoShownFunnelEventOnBackPress(anyInt(), anyInt());
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        createMediator();
        initializeNative();

        mMediator.reset();

        verify(mSigninMetricsUtilsJniMock, times(2))
                .logSigninFunnelEvent(
                        SigninAccessPoint.START_PAGE, SigninFunnelEvent.PROMO_SHOWN_WITH_ACCOUNT);
    }

    @Test
    public void testSigninFunnel_promoShownNotLoggedAgainOnReset_coordinatorRecreated() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        // Simulates a flow that recreates the coordinator on back press, like the fullscreen
        // sign-in promo, where the delegate doesn't log the event again.
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        createMediator();
        initializeNative();

        mMediator.reset();

        verify(mSigninMetricsUtilsJniMock, times(1))
                .logSigninFunnelEvent(
                        SigninAccessPoint.START_PAGE, SigninFunnelEvent.PROMO_SHOWN_WITH_ACCOUNT);
    }

    @Test
    public void testSigninFunnel_resetWithNoAccount_notifiesDelegate() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        createMediator();
        initializeNative();

        mMediator.reset();

        verify(mDelegateMock)
                .logPromoShownFunnelEventOnBackPress(
                        SigninAccessPoint.START_PAGE, SigninFunnelEvent.PROMO_SHOWN_NO_ACCOUNT);
    }

    @Test
    public void testPendingChildAccountShowsSupervisedUi() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        // The selected account isn't on the device yet, so it becomes a pending selection.
        mSelectedAccountEmail = TestAccounts.CHILD_ACCOUNT.getEmail();
        createMediator();
        initializeNative();
        assertNoAccountIsDisplayed();
        assertFalse(mModel.get(FullscreenSigninProperties.SHOW_ACCOUNT_SUPERVISION_NOTICE));

        // The parental check needs the account in AccountManagerFacade first.
        mAccountManagerTestRule.getAccountManagerFacade().addAccount(TestAccounts.CHILD_ACCOUNT);
        mAccountManagerTestRule
                .getIdentityManager()
                .addOrUpdateExtendedAccountInfo(TestAccounts.CHILD_ACCOUNT);
        RobolectricUtil.runAllBackgroundAndUi();

        assertSelectedAccountIsDisplayed(TestAccounts.CHILD_ACCOUNT);
        assertTrue(mModel.get(FullscreenSigninProperties.SHOW_ACCOUNT_SUPERVISION_NOTICE));
        assertNull(mModel.get(FullscreenSigninProperties.SUBTITLE_STRING));
        assertTrue(mModel.get(FullscreenSigninProperties.SHOULD_HIDE_DISMISS_BUTTON));
        assertFalse(mModel.get(FullscreenSigninProperties.ENABLE_ACCOUNT_SELECTION));
    }

    @Test
    public void testSelectedAccountNotOnDevice_addingAllowed_startsAddingAccount() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mSelectedAccountEmail = TestAccounts.ACCOUNT2.getEmail();

        createMediator();
        initializeNative();

        verify(mDelegateMock).addAccount(TestAccounts.ACCOUNT2.getEmail());
        verify(mDelegateMock, never()).abortFlow();
        assertFalse(wasCantAddAccountToastShown());
    }

    @Test
    public void testSelectedAccountNotOnDevice_addingBlocked_showsToastAndAborts() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mSelectedAccountEmail = TestAccounts.ACCOUNT2.getEmail();
        when(mSigninManagerMock.canAddAccount()).thenReturn(false);

        createMediator();
        initializeNative();

        assertTrue(wasCantAddAccountToastShown());
        verify(mDelegateMock).abortFlow();
        verify(mDelegateMock, never()).addAccount(any());
        verify(mDelegateMock, never()).onInitialLoadCompleted();
        verify(mSigninManagerMock, never()).addSignInStateObserver(any());
        verify(mSigninMetricsUtilsJniMock, never()).logSigninFunnelEvent(anyInt(), anyInt());
        // The spinner keeps covering the other account while the screen closes.
        assertLoadingSpinnerVisibility(true);
    }

    @Test
    public void testSelectedAccountNotOnDevice_addingBlocked_inputsReadyAtConstruction() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mSelectedAccountEmail = TestAccounts.ACCOUNT2.getEmail();
        when(mSigninManagerMock.canAddAccount()).thenReturn(false);
        mNativeInitializationPromise.fulfill(null);

        createMediator();

        assertTrue(wasCantAddAccountToastShown());
        verify(mDelegateMock).abortFlow();
        // The model starts without the spinner in this case, so the abort has to show it.
        assertLoadingSpinnerVisibility(true);
    }

    @Test
    public void testSelectedAccountOnDevice_showsAccount() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mSelectedAccountEmail = TestAccounts.ACCOUNT1.getEmail();

        createMediator();
        initializeNative();

        assertSelectedAccountIsDisplayed(TestAccounts.ACCOUNT1);
        verify(mDelegateMock, never()).abortFlow();
        verify(mDelegateMock, never()).addAccount(any());
        assertFalse(wasCantAddAccountToastShown());
    }

    @Test
    public void testSelectedAccountOnDeviceWithDifferentCase_doesNotStartAddingAccount() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        // The email differs from the account's only in case, which doesn't make it another
        // account.
        mSelectedAccountEmail = TestAccounts.ACCOUNT1.getEmail().toUpperCase(Locale.US);

        createMediator();
        initializeNative();

        assertSelectedAccountIsDisplayed(TestAccounts.ACCOUNT1);
        verify(mDelegateMock, never()).addAccount(any());
        verify(mDelegateMock, never()).abortFlow();
    }

    @Test
    public void testSelectedAccountNotOnDevice_addingBlocked_forcedSignin_showsToastAndAborts() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mSelectedAccountEmail = TestAccounts.ACCOUNT2.getEmail();
        enableForcedSigninPolicy();
        when(mSigninManagerMock.canAddAccount()).thenReturn(false);

        createMediator();
        initializeNative();

        // The requested account can't be added, whether sign-in is forced or not.
        assertTrue(wasCantAddAccountToastShown());
        verify(mDelegateMock).abortFlow();
        verify(mDelegateMock, never()).addAccount(any());
        verify(mForcedSigninStatusProviderMock, never()).showForcedSigninScreen();
    }

    @Test
    public void testSelectedAccountNotOnDevice_addingAllowed_forcedSignin_startsAddingAccount() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mSelectedAccountEmail = TestAccounts.ACCOUNT2.getEmail();
        enableForcedSigninPolicy();

        createMediator();
        initializeNative();

        verify(mForcedSigninStatusProviderMock).showForcedSigninScreen();
        verify(mDelegateMock).addAccount(TestAccounts.ACCOUNT2.getEmail());
        verify(mDelegateMock, never()).abortFlow();
        assertFalse(wasCantAddAccountToastShown());
    }

    @Test
    public void testForcedSignin_showsAndHidesForcedSigninScreen() {
        setUpSigninSupported(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        enableForcedSigninPolicy();
        final int forcedSigninToken = 42;
        when(mForcedSigninStatusProviderMock.showForcedSigninScreen())
                .thenReturn(forcedSigninToken);

        createMediator();
        initializeNative();

        verify(mForcedSigninStatusProviderMock).showForcedSigninScreen();
        assertTrue(mModel.get(FullscreenSigninProperties.SHOULD_HIDE_DISMISS_BUTTON));
        destroyMediator();
        verify(mForcedSigninStatusProviderMock).hideForcedSigninScreen(forcedSigninToken);
    }

    @Test
    public void testSigninNotSupported_showsWelcomeScreen() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        // For example, the device has no accounts and doesn't allow adding one.
        when(mSigninManagerMock.isSigninSupported(true)).thenReturn(false);

        createMediator();
        initializeNative();

        assertFalse(mModel.get(FullscreenSigninProperties.IS_SIGNIN_SUPPORTED));
        assertEquals(
                RuntimeEnvironment.getApplication().getString(R.string.fre_welcome),
                mModel.get(FullscreenSigninProperties.TITLE_STRING));
        assertNull(mModel.get(FullscreenSigninProperties.SUBTITLE_STRING));
        assertTrue(mModel.get(FullscreenSigninProperties.SHOULD_HIDE_DISMISS_BUTTON));
        assertLoadingSpinnerVisibility(false);
    }

    @Test
    public void testSigninFunnel_signinButtonClicked_ignoredIfAlreadyClicked() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        createMediator();
        initializeNative();

        mModel.get(FullscreenSigninProperties.ON_CONTINUE_AS_CLICKED).onClick(null);
        assertTrue(mMediator.isContinueOrDismissClicked());
        mModel.get(FullscreenSigninProperties.ON_CONTINUE_AS_CLICKED).onClick(null);

        verify(mSigninMetricsUtilsJniMock, times(1))
                .logSigninFunnelEvent(
                        SigninAccessPoint.START_PAGE, SigninFunnelEvent.SIGNIN_BUTTON_CLICKED);
        verify(mDelegateMock, times(1)).acceptTermsOfService(true);
        verify(mDelegateMock, times(1))
                .recordUserSignInHistograms(
                        AccountConsistencyPromoAction.SIGNED_IN_WITH_DEFAULT_ACCOUNT);
    }

    @Test
    public void testSigninFunnel_signinDeclinedButtonClicked_ignoredIfAlreadyClicked() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        createMediator();
        initializeNative();

        mModel.get(FullscreenSigninProperties.ON_CONTINUE_AS_CLICKED).onClick(null);
        assertTrue(mMediator.isContinueOrDismissClicked());
        mModel.get(FullscreenSigninProperties.ON_DISMISS_CLICKED).onClick(null);

        verify(mSigninMetricsUtilsJniMock, never())
                .logSigninFunnelEvent(
                        SigninAccessPoint.START_PAGE,
                        SigninFunnelEvent.SIGNIN_DECLINED_BUTTON_CLICKED);
        verify(mDelegateMock, never()).recordSigninDismissedHistograms();
        verify(mDelegateMock, times(1)).acceptTermsOfService(true);
        verify(mDelegateMock, never()).advanceToNextPage();
    }

    @Test
    public void testSigninFunnel_accountPickerShown() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        createMediator();
        initializeNative();

        openAccountPicker();

        verify(mSigninMetricsUtilsJniMock)
                .logSigninFunnelEvent(
                        SigninAccessPoint.START_PAGE,
                        SigninFunnelEvent.CHOOSE_OTHER_ACCOUNT_CLICKED);
        verify(mSigninMetricsUtilsJniMock)
                .logSigninFunnelEvent(
                        SigninAccessPoint.START_PAGE, SigninFunnelEvent.ACCOUNT_PICKER_SHOWN);
    }

    @Test
    public void testSigninFunnel_defaultAccountSelected() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT2);
        createMediator();
        initializeNative();

        selectAccountInPicker(0);

        assertSelectedAccountIsDisplayed(TestAccounts.ACCOUNT1);
        verify(mSigninMetricsUtilsJniMock)
                .logSigninFunnelEvent(
                        SigninAccessPoint.START_PAGE, SigninFunnelEvent.DEFAULT_ACCOUNT_SELECTED);
    }

    @Test
    public void testSigninFunnel_nonDefaultAccountSelected() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT2);
        createMediator();
        initializeNative();

        selectAccountInPicker(1);

        assertSelectedAccountIsDisplayed(TestAccounts.ACCOUNT2);
        verify(mSigninMetricsUtilsJniMock)
                .logSigninFunnelEvent(
                        SigninAccessPoint.START_PAGE,
                        SigninFunnelEvent.NON_DEFAULT_ACCOUNT_SELECTED);
    }

    @Test
    public void testSigninFunnel_pendingSelectedAccount_noAccountSelectedEventLogged() {
        setUpSigninSupported(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT2);
        mSelectedAccountEmail = TestAccounts.ACCOUNT2.getEmail();
        createMediator();
        initializeNative();

        assertSelectedAccountIsDisplayed(TestAccounts.ACCOUNT2);
        verify(mSigninMetricsUtilsJniMock, never())
                .logSigninFunnelEvent(anyInt(), eq(SigninFunnelEvent.DEFAULT_ACCOUNT_SELECTED));
        verify(mSigninMetricsUtilsJniMock, never())
                .logSigninFunnelEvent(anyInt(), eq(SigninFunnelEvent.NON_DEFAULT_ACCOUNT_SELECTED));
    }

    @Test
    public void testPreselectedAccountNotOnDevice_addsAccount() {
        assumeFalse(mIsStateMachineEnabled);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);

        showSigninScreen(TestAccounts.ACCOUNT2);

        verify(mDelegateMock).addAccount(TestAccounts.ACCOUNT2.getEmail());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testPreselectedAccountSignedInToOtherProfile_isIgnored() {
        assumeLegacyMediatorWithIdentityManager();
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT2);
        setPrimaryAccountsOfOtherProfiles(TestAccounts.ACCOUNT2.getId());

        showSigninScreen(TestAccounts.ACCOUNT2);

        // The default account is selected and the account isn't added again.
        verify(mDelegateMock, never()).addAccount(any());
        assertSelectedAccountIsDisplayed(TestAccounts.ACCOUNT1);
        // "Add account" in the account picker isn't prefilled with the account.
        ((FullscreenSigninMediatorLegacy) mMediator).addAccount();
        mMediator.onAddAccountCanceled();
        verify(mDelegateMock).addAccount(null);
        verify(mDelegateMock, never()).abortFlow();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testPreselectedAccountSignedInToOtherProfile_selectsPreferredAccount() {
        assumeTrue(mIsIdentityManagerSourceOfAccounts);
        FeatureOverrides.enable(SigninFeatures.ENABLE_ACCOUNT_PREVIEW_PREFERRED_ACCOUNT);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT2);
        mAccountManagerTestRule.addAccount(TestAccounts.TEST_ACCOUNT_NO_NAME);
        setPrimaryAccountsOfOtherProfiles(TestAccounts.TEST_ACCOUNT_NO_NAME.getId());
        when(mDelegateMock.canUsePreferredAccount()).thenReturn(true);
        when(mAccountPreviewDataServiceMock.getPreferredAccountForSignin())
                .thenReturn(
                        new AccountPreviewPreference(
                                TestAccounts.ACCOUNT2.getGaiaId(),
                                new int[] {},
                                DeviceFormFactor.DEVICE_FORM_FACTOR_UNSPECIFIED));

        showSigninScreen(TestAccounts.TEST_ACCOUNT_NO_NAME);

        assertSelectedAccountIsDisplayed(TestAccounts.ACCOUNT2);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testAccountOfOtherProfileIsNotSelectedByDefault() {
        assumeTrue(mIsIdentityManagerSourceOfAccounts);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT2);
        setPrimaryAccountsOfOtherProfiles(TestAccounts.ACCOUNT1.getId());

        showSigninScreen(/* preselectedAccount= */ null);

        assertSelectedAccountIsDisplayed(TestAccounts.ACCOUNT2);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testAccountsSignedInToOtherProfilesAreHiddenLive() {
        assumeTrue(mIsIdentityManagerSourceOfAccounts);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT2);
        showSigninScreen(/* preselectedAccount= */ null);
        assertSelectedAccountIsDisplayed(TestAccounts.ACCOUNT1);

        // The selected account is hidden: the default account is selected instead.
        setPrimaryAccountsOfOtherProfiles(TestAccounts.ACCOUNT1.getId());
        RobolectricUtil.runAllBackgroundAndUi();
        assertSelectedAccountIsDisplayed(TestAccounts.ACCOUNT2);

        // All accounts are hidden.
        setPrimaryAccountsOfOtherProfiles(
                TestAccounts.ACCOUNT1.getId(), TestAccounts.ACCOUNT2.getId());
        RobolectricUtil.runAllBackgroundAndUi();
        assertNoAccountIsDisplayed();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testSelectedAccountSignedInToOtherProfileDuringSignin_refreshesOnAbort() {
        assumeLegacyMediatorWithIdentityManager();
        // Skip the account management check, so that sign-in is requested directly.
        when(mSigninManagerMock.getUserAcceptedAccountManagement()).thenReturn(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT2);
        // With a custom logo, sign-in starts after a delay instead of an animation.
        mLogoId = R.drawable.ic_domain;
        showSigninScreen(/* preselectedAccount= */ null);
        mModel.get(FullscreenSigninProperties.ON_CONTINUE_AS_CLICKED).onClick(null);

        setPrimaryAccountsOfOtherProfiles(TestAccounts.ACCOUNT1.getId());
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        // The mediator doesn't switch accounts mid-sign-in; SigninManager aborts it instead, and
        // the screen refreshes to the remaining account once aborted.
        verify(mSigninManagerMock)
                .signin(eq(TestAccounts.ACCOUNT1), anyInt(), mSignInCallbackCaptor.capture());
        mSignInCallbackCaptor.getValue().onSignInAborted();
        assertSelectedAccountIsDisplayed(TestAccounts.ACCOUNT2);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testSelectedAccountSignedInToOtherProfileDuringSignin_refreshesOnReset() {
        assumeLegacyMediatorWithIdentityManager();
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT2);
        showSigninScreen(/* preselectedAccount= */ null);
        mModel.get(FullscreenSigninProperties.ON_CONTINUE_AS_CLICKED).onClick(null);

        setPrimaryAccountsOfOtherProfiles(TestAccounts.ACCOUNT1.getId());
        RobolectricUtil.runAllBackgroundAndUi();
        assertSelectedAccountIsDisplayed(TestAccounts.ACCOUNT1);

        mMediator.reset();
        assertSelectedAccountIsDisplayed(TestAccounts.ACCOUNT2);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testOnlyAccountPreselectedAndSignedInToOtherProfile_addsAccountWithoutEmail() {
        assumeLegacyMediatorWithIdentityManager();
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        setPrimaryAccountsOfOtherProfiles(TestAccounts.ACCOUNT1.getId());
        showSigninScreen(TestAccounts.ACCOUNT1);
        assertNoAccountIsDisplayed();

        mModel.get(FullscreenSigninProperties.ON_CONTINUE_AS_CLICKED).onClick(null);
        mMediator.onAddAccountCanceled();

        verify(mDelegateMock).addAccount(null);
        verify(mDelegateMock, never()).abortFlow();
    }

    @Test
    public void testSigninFunnel_accountPickerDismissed() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        createMediator();
        initializeNative();

        dismissAccountPicker(openAccountPicker());

        verify(mSigninMetricsUtilsJniMock)
                .logSigninFunnelEvent(
                        SigninAccessPoint.START_PAGE, SigninFunnelEvent.ACCOUNT_PICKER_DISMISSED);
    }

    @Test
    public void testSigninFunnel_accountPickerDismissed_notLoggedAfterDestroy() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        createMediator();
        initializeNative();

        PropertyModel dialogModel = openAccountPicker();
        destroyMediator();
        dismissAccountPicker(dialogModel);

        verify(mSigninMetricsUtilsJniMock, never())
                .logSigninFunnelEvent(anyInt(), eq(SigninFunnelEvent.ACCOUNT_PICKER_DISMISSED));
    }

    @Test
    public void testSigninFunnel_accountAdded() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        createMediator();
        initializeNative();

        mMediator.onAccountAdded(TestAccounts.ACCOUNT1.getEmail());

        verify(mSigninMetricsUtilsJniMock)
                .logSigninFunnelEvent(
                        SigninAccessPoint.START_PAGE, SigninFunnelEvent.ACCOUNT_ADDED);
    }

    @Test
    public void testSigninFunnel_accountAdded_notLoggedAfterDestroy() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        createMediator();
        initializeNative();

        FullscreenSigninCoordinator.Mediator mediator = mMediator;
        destroyMediator();
        mediator.onAccountAdded(TestAccounts.ACCOUNT1.getEmail());

        verify(mSigninMetricsUtilsJniMock, never())
                .logSigninFunnelEvent(anyInt(), eq(SigninFunnelEvent.ACCOUNT_ADDED));
    }

    @Test
    public void testSignInAbortedKeepsForcedSigninTitle() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        enableForcedSigninPolicy();
        when(mSigninManagerMock.getUserAcceptedAccountManagement()).thenReturn(true);
        FullscreenSigninCoordinator.disableAnimationsForTesting();

        createMediator();
        initializeNative();
        String forcedTitle =
                RuntimeEnvironment.getApplication()
                        .getString(R.string.signin_fre_title_signin_forced_by_policy);
        assertEquals(forcedTitle, mModel.get(FullscreenSigninProperties.TITLE_STRING));

        mModel.get(FullscreenSigninProperties.ON_CONTINUE_AS_CLICKED).onClick(null);
        verify(mSigninManagerMock).signin(any(), anyInt(), mSignInCallbackCaptor.capture());
        // The title shows the welcome text while signing in.
        assertNotEquals(forcedTitle, mModel.get(FullscreenSigninProperties.TITLE_STRING));

        mSignInCallbackCaptor.getValue().onSignInAborted();

        assertEquals(forcedTitle, mModel.get(FullscreenSigninProperties.TITLE_STRING));
        assertFalse(mMediator.isContinueOrDismissClicked());
    }

    @Test
    public void testSyncDataManagedByPolicy_showsSubtitleWithoutSync() {
        setUpSigninSupported(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        when(mSyncServiceMock.isTypeManagedByPolicy(anyInt())).thenReturn(false);
        when(mSyncServiceMock.isTypeManagedByPolicy(UserSelectableType.LAST_TYPE)).thenReturn(true);

        createMediator();
        initializeNative();

        assertEquals(
                RuntimeEnvironment.getApplication()
                        .getString(R.string.signin_fre_subtitle_without_sync),
                mModel.get(FullscreenSigninProperties.SUBTITLE_STRING));
    }

    @Test
    public void testEnterpriseManagementNotice_shownWhenPoliciesPresent() {
        setUpSigninSupported(true);
        mPolicyLoadListener = new OneshotSupplierImpl<>();
        mPolicyLoadListener.set(true);
        when(mDelegateMock.getPolicyLoadListener()).thenReturn(mPolicyLoadListener);
        when(mDelegateMock.shouldDisplayManagementNoticeOnManagedDevices()).thenReturn(true);

        createMediator();
        initializeNative();

        assertTrue(mModel.get(FullscreenSigninProperties.SHOW_ENTERPRISE_MANAGEMENT_NOTICE));
        assertNull(mModel.get(FullscreenSigninProperties.SUBTITLE_STRING));
    }

    @Test
    public void testReset_afterSignInComplete_resetsStateAndAllowsContinueAgain() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        when(mSigninManagerMock.getUserAcceptedAccountManagement()).thenReturn(true);
        FullscreenSigninCoordinator.disableAnimationsForTesting();
        createMediator();
        initializeNative();
        assertFalse(mMediator.isContinueOrDismissClicked());

        mModel.get(FullscreenSigninProperties.ON_CONTINUE_AS_CLICKED).onClick(null);
        assertTrue(mModel.get(FullscreenSigninProperties.SHOW_SIGNIN_PROGRESS_SPINNER_WITH_TEXT));
        assertTrue(mMediator.isContinueOrDismissClicked());
        verify(mSigninManagerMock).signin(any(), anyInt(), mSignInCallbackCaptor.capture());
        // In production, the account is primary once sign-in completes.
        mAccountManagerTestRule.getIdentityManager().setPrimaryAccount(TestAccounts.ACCOUNT1);
        mSignInCallbackCaptor.getValue().onSignInComplete();
        verify(mDelegateMock).advanceToNextPage();
        assertTrue(mMediator.isContinueOrDismissClicked());

        mMediator.reset();

        assertFalse(mModel.get(FullscreenSigninProperties.SHOW_SIGNIN_PROGRESS_SPINNER_WITH_TEXT));
        assertFalse(mModel.get(FullscreenSigninProperties.SHOW_SIGNIN_PROGRESS_SPINNER));
        assertFalse(mMediator.isContinueOrDismissClicked());
        mModel.get(FullscreenSigninProperties.ON_CONTINUE_AS_CLICKED).onClick(null);
        // The selected account is already signed in, so the screen advances without signing in
        // again.
        verify(mDelegateMock, times(2)).advanceToNextPage();
        verify(mSigninManagerMock, times(1)).signin(any(), anyInt(), any());
    }

    @Test
    public void testReset_restoresHeaderAndAnimationState() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        createMediator();
        initializeNative();
        String initialTitle = mModel.get(FullscreenSigninProperties.TITLE_STRING);
        int initialLogoId = mModel.get(FullscreenSigninProperties.LOGO_DRAWABLE_ID);

        mModel.get(FullscreenSigninProperties.ON_CONTINUE_AS_CLICKED).onClick(null);
        assertNotNull(mModel.get(FullscreenSigninProperties.PROFILE_PICTURE));
        assertTrue(mModel.get(FullscreenSigninProperties.START_ANIMATION));
        assertNotNull(mModel.get(FullscreenSigninProperties.ANIMATOR_LISTENER));

        mMediator.reset();

        assertFalse(mModel.get(FullscreenSigninProperties.SHOW_SIGNIN_PROGRESS_SPINNER_WITH_TEXT));
        assertFalse(mModel.get(FullscreenSigninProperties.SHOW_SIGNIN_PROGRESS_SPINNER));
        assertEquals(initialLogoId, mModel.get(FullscreenSigninProperties.LOGO_DRAWABLE_ID));
        assertEquals(initialLogoId == 0, mModel.get(FullscreenSigninProperties.SHOW_ANIMATION));
        assertEquals(initialTitle, mModel.get(FullscreenSigninProperties.TITLE_STRING));
        assertNull(mModel.get(FullscreenSigninProperties.ANIMATOR_LISTENER));
        assertFalse(mModel.get(FullscreenSigninProperties.START_ANIMATION));
        assertNull(mModel.get(FullscreenSigninProperties.PROFILE_PICTURE));
    }

    @Test
    public void testResetAfterDestroy_doesNotUseDelegate() {
        setUpSigninSupported(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        createMediator();
        initializeNative();
        FullscreenSigninCoordinator.Mediator mediator = mMediator;
        destroyMediator();
        clearInvocations(mDelegateMock);

        mediator.reset();

        verifyNoInteractions(mDelegateMock);
    }

    @Test
    public void testDismissWhenSignedIn_signsOutThenAdvances() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mAccountManagerTestRule.getIdentityManager().setPrimaryAccount(TestAccounts.ACCOUNT1);
        createMediator();
        initializeNative();

        mModel.get(FullscreenSigninProperties.ON_DISMISS_CLICKED).onClick(null);

        assertTrue(mModel.get(FullscreenSigninProperties.SHOW_SIGNIN_PROGRESS_SPINNER));
        verify(mSigninManagerMock)
                .signOut(eq(SignoutReason.ABORT_SIGNIN), mSignOutCallbackCaptor.capture());
        verify(mDelegateMock).recordSigninDismissedHistograms();
        verify(mDelegateMock).acceptTermsOfService(true);
        verify(mDelegateMock, never()).advanceToNextPage();

        // In production, sign-out clears the primary account before calling back.
        mAccountManagerTestRule.getIdentityManager().setPrimaryAccount(null);
        mSignOutCallbackCaptor.getValue().run();
        verify(mDelegateMock).advanceToNextPage();
    }

    @Test
    public void testDismissWhenSignedIn_ignoresClicksUntilReset() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mAccountManagerTestRule.getIdentityManager().setPrimaryAccount(TestAccounts.ACCOUNT1);
        createMediator();
        initializeNative();
        assertFalse(mMediator.isContinueOrDismissClicked());

        mModel.get(FullscreenSigninProperties.ON_DISMISS_CLICKED).onClick(null);
        assertTrue(mMediator.isContinueOrDismissClicked());
        mModel.get(FullscreenSigninProperties.ON_DISMISS_CLICKED).onClick(null);
        mModel.get(FullscreenSigninProperties.ON_CONTINUE_AS_CLICKED).onClick(null);

        verify(mSigninManagerMock, times(1))
                .signOut(eq(SignoutReason.ABORT_SIGNIN), mSignOutCallbackCaptor.capture());
        verify(mDelegateMock, times(1)).recordSigninDismissedHistograms();
        verify(mSigninManagerMock, never()).signin(any(), anyInt(), any());

        // Stays locked after sign-out completes, until the screen is reset. In production,
        // sign-out clears the primary account before calling back.
        mAccountManagerTestRule.getIdentityManager().setPrimaryAccount(null);
        mSignOutCallbackCaptor.getValue().run();
        assertTrue(mMediator.isContinueOrDismissClicked());
        mMediator.reset();
        assertFalse(mModel.get(FullscreenSigninProperties.SHOW_SIGNIN_PROGRESS_SPINNER));
        assertFalse(mMediator.isContinueOrDismissClicked());
    }

    @Test
    public void testContinueOnAutomotive_displaysDeviceLockBeforeSignin() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        DeviceInfo.setIsAutomotiveForTesting(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        when(mSigninManagerMock.getUserAcceptedAccountManagement()).thenReturn(true);
        FullscreenSigninCoordinator.disableAnimationsForTesting();
        createMediator();
        initializeNative();

        mModel.get(FullscreenSigninProperties.ON_CONTINUE_AS_CLICKED).onClick(null);
        verify(mDelegateMock).displayDeviceLockPage(TestAccounts.ACCOUNT1.getId());
        verify(mSigninManagerMock, never()).signin(any(), anyInt(), any());
        verify(mDelegateMock, never()).acceptTermsOfService(anyBoolean());
        verify(mDelegateMock, never()).recordUserSignInHistograms(anyInt());

        mMediator.proceedWithSignIn();
        verify(mDelegateMock).acceptTermsOfService(true);
        verify(mDelegateMock)
                .recordUserSignInHistograms(
                        AccountConsistencyPromoAction.SIGNED_IN_WITH_DEFAULT_ACCOUNT);
        verify(mSigninManagerMock)
                .signin(eq(TestAccounts.ACCOUNT1), eq(SigninAccessPoint.START_PAGE), any());
    }

    @Test
    public void testContinueOnAutomotive_deviceLockCanceled_allowsRetry() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        DeviceInfo.setIsAutomotiveForTesting(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        createMediator();
        initializeNative();

        mModel.get(FullscreenSigninProperties.ON_CONTINUE_AS_CLICKED).onClick(null);
        // The legacy mediator doesn't lock the screen while device lock is shown, so the cancel
        // only has an effect in the state-machine mediator, which must accept Continue again.
        mMediator.onDeviceLockCanceled();

        assertFalse(mMediator.isContinueOrDismissClicked());
        mModel.get(FullscreenSigninProperties.ON_CONTINUE_AS_CLICKED).onClick(null);
        verify(mDelegateMock, times(2)).displayDeviceLockPage(TestAccounts.ACCOUNT1.getId());
    }

    @Test
    public void testSetConfig_updatesTitleAndSubtitleAfterInitialLoad() {
        setUpSigninSupported(true);
        createMediator();
        initializeNative();
        assertEquals("title", mModel.get(FullscreenSigninProperties.TITLE_STRING));
        assertEquals("subtitle", mModel.get(FullscreenSigninProperties.SUBTITLE_STRING));

        mMediator.setConfig(createConfig("new_title", "new_subtitle"));

        assertEquals("new_title", mModel.get(FullscreenSigninProperties.TITLE_STRING));
        assertEquals("new_subtitle", mModel.get(FullscreenSigninProperties.SUBTITLE_STRING));
    }

    @Test
    public void testSetConfig_preservesForcedByPolicyTitleAndSubtitle() {
        setUpSigninSupported(true);
        enableForcedSigninPolicy();
        createMediator();
        initializeNative();
        Context context = RuntimeEnvironment.getApplication();
        assertEquals(
                context.getString(R.string.signin_fre_title_signin_forced_by_policy),
                mModel.get(FullscreenSigninProperties.TITLE_STRING));
        assertEquals(
                context.getString(R.string.signin_fre_subtitle_signin_forced_by_policy),
                mModel.get(FullscreenSigninProperties.SUBTITLE_STRING));

        mMediator.setConfig(createConfig("new_title", "new_subtitle"));

        assertEquals(
                context.getString(R.string.signin_fre_title_signin_forced_by_policy),
                mModel.get(FullscreenSigninProperties.TITLE_STRING));
        assertEquals(
                context.getString(R.string.signin_fre_subtitle_signin_forced_by_policy),
                mModel.get(FullscreenSigninProperties.SUBTITLE_STRING));
    }

    @Test
    public void testSetConfig_preservesUnsupportedSigninTitleAndSubtitle() {
        setUpSigninSupported(false);
        createMediator();
        initializeNative();
        Context context = RuntimeEnvironment.getApplication();
        assertEquals(
                context.getString(R.string.fre_welcome),
                mModel.get(FullscreenSigninProperties.TITLE_STRING));
        assertNull(mModel.get(FullscreenSigninProperties.SUBTITLE_STRING));

        mMediator.setConfig(createConfig("new_title", "new_subtitle"));

        assertEquals(
                context.getString(R.string.fre_welcome),
                mModel.get(FullscreenSigninProperties.TITLE_STRING));
        assertNull(mModel.get(FullscreenSigninProperties.SUBTITLE_STRING));
    }

    @Test
    public void testSigninDisallowedAfterInitialLoad_continuesWithoutSignin() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        createMediator();
        initializeNative();
        assertTrue(mModel.get(FullscreenSigninProperties.IS_SIGNIN_SUPPORTED));

        // For example, the BrowserSignin policy arrives through cloud policy.
        changeSigninAllowedPref(false);

        assertFalse(mModel.get(FullscreenSigninProperties.IS_SIGNIN_SUPPORTED));
        assertEquals(
                RuntimeEnvironment.getApplication().getString(R.string.fre_welcome),
                mModel.get(FullscreenSigninProperties.TITLE_STRING));
        assertNull(mModel.get(FullscreenSigninProperties.SUBTITLE_STRING));
        assertTrue(mModel.get(FullscreenSigninProperties.SHOULD_HIDE_DISMISS_BUTTON));

        mModel.get(FullscreenSigninProperties.ON_CONTINUE_AS_CLICKED).onClick(null);

        verify(mDelegateMock).acceptTermsOfService(true);
        verify(mDelegateMock).advanceToNextPage();
        verify(mSigninManagerMock, never()).signin(any(), anyInt(), any());
    }

    @Test
    public void testSigninAllowedAfterInitialLoad_offersSignin() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        lenient().when(mPrefServiceMock.getBoolean(Pref.SIGNIN_ALLOWED)).thenReturn(false);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        createMediator();
        initializeNative();
        assertFalse(mModel.get(FullscreenSigninProperties.IS_SIGNIN_SUPPORTED));

        changeSigninAllowedPref(true);

        assertTrue(mModel.get(FullscreenSigninProperties.IS_SIGNIN_SUPPORTED));
        assertEquals("title", mModel.get(FullscreenSigninProperties.TITLE_STRING));
        assertEquals("subtitle", mModel.get(FullscreenSigninProperties.SUBTITLE_STRING));
        assertFalse(mModel.get(FullscreenSigninProperties.SHOULD_HIDE_DISMISS_BUTTON));
    }

    @Test
    public void testSigninAllowedAfterInitialLoad_signinNotSupported_keepsWelcomeScreen() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        lenient().when(mPrefServiceMock.getBoolean(Pref.SIGNIN_ALLOWED)).thenReturn(false);
        // For example, the device has no accounts and doesn't allow adding one.
        when(mSigninManagerMock.isSigninSupported(true)).thenReturn(false);
        createMediator();
        initializeNative();
        assertFalse(mModel.get(FullscreenSigninProperties.IS_SIGNIN_SUPPORTED));

        changeSigninAllowedPref(true);

        assertFalse(mModel.get(FullscreenSigninProperties.IS_SIGNIN_SUPPORTED));
        assertEquals(
                RuntimeEnvironment.getApplication().getString(R.string.fre_welcome),
                mModel.get(FullscreenSigninProperties.TITLE_STRING));
    }

    @Test
    public void testSigninDisallowedAfterInitialLoad_withoutWelcomeScreen_abortsFlow() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        when(mDelegateMock.isWelcomeScreenSupported()).thenReturn(false);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        createMediator();
        initializeNative();
        assertTrue(mModel.get(FullscreenSigninProperties.IS_SIGNIN_SUPPORTED));

        changeSigninAllowedPref(false);

        verify(mDelegateMock).abortFlow();
        // The content stays hidden while the screen closes.
        assertLoadingSpinnerVisibility(true);
    }

    @Test
    public void testSigninDisallowedBeforeInitialLoad_showsWelcomeScreen() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mPolicyLoadListener = new OneshotSupplierImpl<>();
        when(mDelegateMock.getPolicyLoadListener()).thenReturn(mPolicyLoadListener);
        createMediator();
        initializeNative();

        // For example, the BrowserSignin policy arrives while the screen is loading.
        lenient().when(mPrefServiceMock.getBoolean(Pref.SIGNIN_ALLOWED)).thenReturn(false);
        mPolicyLoadListener.set(true);
        RobolectricUtil.runAllBackgroundAndUi();

        assertFalse(mModel.get(FullscreenSigninProperties.IS_SIGNIN_SUPPORTED));
        assertEquals(
                RuntimeEnvironment.getApplication().getString(R.string.fre_welcome),
                mModel.get(FullscreenSigninProperties.TITLE_STRING));
        verify(mDelegateMock, never()).abortFlow();
    }

    @Test
    public void testSigninDisallowedBeforeInitialLoad_withoutWelcomeScreen_abortsFlow() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        when(mDelegateMock.isWelcomeScreenSupported()).thenReturn(false);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mPolicyLoadListener = new OneshotSupplierImpl<>();
        when(mDelegateMock.getPolicyLoadListener()).thenReturn(mPolicyLoadListener);
        createMediator();
        initializeNative();

        lenient().when(mPrefServiceMock.getBoolean(Pref.SIGNIN_ALLOWED)).thenReturn(false);
        mPolicyLoadListener.set(true);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mDelegateMock).abortFlow();
        verify(mSigninManagerMock, never()).addSignInStateObserver(any());
        assertLoadingSpinnerVisibility(true);
    }

    @Test
    public void testSigninDisallowedAtLoad_withoutWelcomeScreen_inputsReadyAtConstruction() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        when(mDelegateMock.isWelcomeScreenSupported()).thenReturn(false);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        lenient().when(mPrefServiceMock.getBoolean(Pref.SIGNIN_ALLOWED)).thenReturn(false);
        mNativeInitializationPromise.fulfill(null);

        createMediator();

        verify(mDelegateMock).abortFlow();
        // The model starts without the spinner in this case, so the abort has to show it.
        assertLoadingSpinnerVisibility(true);
    }

    @Test
    public void testSigninNotSupportedAtLoad_withoutWelcomeScreen_doesNotAbortFlow() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        when(mDelegateMock.isWelcomeScreenSupported()).thenReturn(false);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        // For example, Google Play services needs an update, which launchers don't check.
        when(mSigninManagerMock.isSigninSupported(true)).thenReturn(false);

        createMediator();
        initializeNative();

        verify(mDelegateMock, never()).abortFlow();
        assertFalse(mModel.get(FullscreenSigninProperties.IS_SIGNIN_SUPPORTED));
    }

    @Test
    public void testSigninAllowedAgain_subtitleUsesCurrentPreferredAccount() {
        assumeFalse(mIsStateMachineEnabled);
        FeatureOverrides.enable(SigninFeatures.ENABLE_ACCOUNT_PREVIEW_PREFERRED_ACCOUNT);
        setUpSigninSupported(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        when(mDelegateMock.canUsePreferredAccount()).thenReturn(true);
        when(mAccountPreviewDataServiceMock.getPreferredAccountForSignin())
                .thenReturn(
                        new AccountPreviewPreference(
                                TestAccounts.ACCOUNT1.getGaiaId(),
                                new int[] {DataType.BOOKMARKS},
                                DeviceFormFactor.DEVICE_FORM_FACTOR_UNSPECIFIED));
        // The subtitle is only tailored to the preferred account for this access point.
        mAccessPoint = SigninAccessPoint.FULLSCREEN_SIGNIN_PROMO;
        createMediator();
        initializeNative();
        assertEquals(
                RuntimeEnvironment.getApplication()
                        .getString(
                                R.string
                                        .signin_account_picker_bottom_sheet_subtitle_on_all_devices_bookmarks),
                mModel.get(FullscreenSigninProperties.SUBTITLE_STRING));

        // The service clears the preferred account when sign-in becomes disallowed.
        changeSigninAllowedPref(false);
        when(mAccountPreviewDataServiceMock.getPreferredAccountForSignin()).thenReturn(null);
        changeSigninAllowedPref(true);

        assertEquals("subtitle", mModel.get(FullscreenSigninProperties.SUBTITLE_STRING));
    }

    @Test
    public void testSigninDisallowedWhileSigningIn_updatesScreenWhenSigninIsAborted() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        when(mSigninManagerMock.getUserAcceptedAccountManagement()).thenReturn(true);
        FullscreenSigninCoordinator.disableAnimationsForTesting();
        createMediator();
        initializeNative();
        mModel.get(FullscreenSigninProperties.ON_CONTINUE_AS_CLICKED).onClick(null);
        verify(mSigninManagerMock).signin(any(), anyInt(), mSignInCallbackCaptor.capture());
        String signingInTitle = mModel.get(FullscreenSigninProperties.TITLE_STRING);

        changeSigninAllowedPref(false);

        assertTrue(mModel.get(FullscreenSigninProperties.IS_SIGNIN_SUPPORTED));
        assertFalse(mModel.get(FullscreenSigninProperties.SHOULD_HIDE_DISMISS_BUTTON));
        assertEquals(signingInTitle, mModel.get(FullscreenSigninProperties.TITLE_STRING));

        mSignInCallbackCaptor.getValue().onSignInAborted();

        assertFalse(mModel.get(FullscreenSigninProperties.IS_SIGNIN_SUPPORTED));
        assertTrue(mModel.get(FullscreenSigninProperties.SHOULD_HIDE_DISMISS_BUTTON));
        assertEquals(
                RuntimeEnvironment.getApplication().getString(R.string.fre_welcome),
                mModel.get(FullscreenSigninProperties.TITLE_STRING));
        assertFalse(mMediator.isContinueOrDismissClicked());
    }

    @Test
    public void testSigninDisallowedAfterSignin_updatesScreenOnBackPress() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        when(mSigninManagerMock.getUserAcceptedAccountManagement()).thenReturn(true);
        FullscreenSigninCoordinator.disableAnimationsForTesting();
        createMediator();
        initializeNative();
        mModel.get(FullscreenSigninProperties.ON_CONTINUE_AS_CLICKED).onClick(null);
        verify(mSigninManagerMock).signin(any(), anyInt(), mSignInCallbackCaptor.capture());
        mSignInCallbackCaptor.getValue().onSignInComplete();
        verify(mDelegateMock).advanceToNextPage();
        assertNotNull(mModel.get(FullscreenSigninProperties.PROFILE_PICTURE));

        changeSigninAllowedPref(false);
        mMediator.reset();

        assertFalse(mModel.get(FullscreenSigninProperties.IS_SIGNIN_SUPPORTED));
        assertEquals(
                RuntimeEnvironment.getApplication().getString(R.string.fre_welcome),
                mModel.get(FullscreenSigninProperties.TITLE_STRING));
        assertNull(mModel.get(FullscreenSigninProperties.PROFILE_PICTURE));
        verify(mDelegateMock, never()).logPromoShownFunnelEventOnBackPress(anyInt(), anyInt());
    }

    @Test
    public void testSigninDisallowed_dismissesAccountPicker() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        createMediator();
        initializeNative();
        PropertyModel dialogModel = openAccountPicker();

        changeSigninAllowedPref(false);

        verify(mModalDialogManagerMock)
                .dismissDialog(dialogModel, DialogDismissalCause.ACTION_ON_CONTENT);
    }

    @Test
    public void testDestroyStopsObservingSignInState() {
        assumeFalse(mIsStateMachineEnabled);
        setUpSigninSupported(true);
        createMediator();
        initializeNative();
        ArgumentCaptor<SignInStateObserver> observerCaptor =
                ArgumentCaptor.forClass(SignInStateObserver.class);
        verify(mSigninManagerMock).addSignInStateObserver(observerCaptor.capture());

        destroyMediator();

        verify(mSigninManagerMock).removeSignInStateObserver(observerCaptor.getValue());
    }

    /**
     * Skips tests of account-selection behaviors not yet implemented in the state-machine mediator,
     * and the legacy AccountManagerFacade path where filtering doesn't apply.
     */
    private void assumeLegacyMediatorWithIdentityManager() {
        assumeFalse(mIsStateMachineEnabled);
        assumeTrue(mIsIdentityManagerSourceOfAccounts);
    }

    /**
     * Shows the sign-in screen with sign-in supported.
     *
     * @param preselectedAccount the account requested by the config, or null for none.
     */
    private void showSigninScreen(AccountInfo preselectedAccount) {
        setUpSigninSupported(true);
        mSelectedAccountEmail = preselectedAccount == null ? null : preselectedAccount.getEmail();
        createMediator();
        initializeNative();
    }

    private void setPrimaryAccountsOfOtherProfiles(CoreAccountId... accountIds) {
        mProfileAttributesStorage.setPrimaryAccountIds(List.of(accountIds));
    }

    private void setUpSigninSupported(boolean isSigninSupported) {
        when(mExternalAuthUtilsMock.canUseGooglePlayServices()).thenReturn(isSigninSupported);
        ExternalAuthUtils.setInstanceForTesting(mExternalAuthUtilsMock);
        lenient().when(mSigninManagerMock.isSigninSupported(true)).thenReturn(isSigninSupported);
        lenient().when(mPrefServiceMock.getBoolean(Pref.SIGNIN_ALLOWED)).thenReturn(true);
        if (!isSigninSupported) return;

        SyncServiceFactory.setInstanceForTesting(mSyncServiceMock);
    }

    /**
     * Enables the forced sign-in policy and reports that policies are present. Must be called
     * before {@link #createMediator()}, because it replaces the policy load listener.
     */
    private void enableForcedSigninPolicy() {
        LocalStatePrefs.get().setBoolean(Pref.FORCE_BROWSER_SIGNIN, true);
        mPolicyLoadListener = new OneshotSupplierImpl<>();
        mPolicyLoadListener.set(true);
        when(mDelegateMock.getPolicyLoadListener()).thenReturn(mPolicyLoadListener);
    }

    private void createMediator() {
        FullscreenSigninConfig config = createConfig("title", "subtitle");
        mMediator =
                mIsStateMachineEnabled
                        ? new FullscreenSigninMediator(
                                RuntimeEnvironment.getApplication(),
                                mModalDialogManagerMock,
                                mDelegateMock,
                                mPrivacyPreferencesManagerMock,
                                config,
                                mAccessPoint)
                        : new FullscreenSigninMediatorLegacy(
                                RuntimeEnvironment.getApplication(),
                                mModalDialogManagerMock,
                                mDelegateMock,
                                mPrivacyPreferencesManagerMock,
                                config,
                                mAccessPoint);
        mModel = mMediator.getModel();
        RobolectricUtil.runAllBackgroundAndUi();
    }

    private FullscreenSigninConfig createConfig(String title, String subtitle) {
        return new FullscreenSigninConfig(
                title,
                subtitle,
                /* dismissText= */ "dismiss",
                mLogoId,
                /* shouldDisableSignin= */ false,
                /* surveyType= */ null,
                mSelectedAccountEmail,
                SigninFlow.DEFAULT_SIGNIN);
    }

    private PropertyModel openAccountPicker() {
        mModel.get(FullscreenSigninProperties.ON_SELECTED_ACCOUNT_CLICKED).onClick(null);
        ArgumentCaptor<PropertyModel> dialogModelCaptor =
                ArgumentCaptor.forClass(PropertyModel.class);
        verify(mModalDialogManagerMock, atLeastOnce())
                .showDialog(dialogModelCaptor.capture(), anyInt());
        return dialogModelCaptor.getValue();
    }

    private void selectAccountInPicker(int accountIndex) {
        PropertyModel dialogModel = openAccountPicker();
        ViewGroup accountPickerView =
                (ViewGroup) dialogModel.get(ModalDialogProperties.CUSTOM_VIEW);
        // RecyclerView only creates rows once it has been laid out, and the dialog isn't attached
        // to a window in this test, so lay it out manually.
        accountPickerView.measure(0, 0);
        accountPickerView.layout(0, 0, 100, 1000);
        accountPickerView.getChildAt(accountIndex).performClick();
    }

    private void dismissAccountPicker(PropertyModel dialogModel) {
        dialogModel
                .get(ModalDialogProperties.CONTROLLER)
                .onDismiss(dialogModel, DialogDismissalCause.NAVIGATE_BACK_OR_TOUCH_OUTSIDE);
    }

    private ChildAccountStatusListener captureChildAccountStatusListener() {
        ArgumentCaptor<ChildAccountStatusListener> listenerCaptor =
                ArgumentCaptor.forClass(ChildAccountStatusListener.class);
        verify(mFakeAccountManagerFacade, atLeastOnce())
                .checkIsSubjectToParentalControls(any(), listenerCaptor.capture());
        return listenerCaptor.getValue();
    }

    /**
     * Sets {@link Pref#SIGNIN_ALLOWED} and notifies the mediator, as {@link SigninManager} does.
     */
    private void changeSigninAllowedPref(boolean isSigninAllowed) {
        ArgumentCaptor<SignInStateObserver> observerCaptor =
                ArgumentCaptor.forClass(SignInStateObserver.class);
        verify(mSigninManagerMock).addSignInStateObserver(observerCaptor.capture());
        lenient()
                .when(mPrefServiceMock.getBoolean(Pref.SIGNIN_ALLOWED))
                .thenReturn(isSigninAllowed);
        observerCaptor.getValue().onSignInAllowedChanged();
    }

    private void destroyMediator() {
        if (mMediator != null) {
            mMediator.destroy();
            mMediator = null;
        }
    }

    private void initializeNative() {
        mNativeInitializationPromise.fulfill(null);
        RobolectricUtil.runAllBackgroundAndUi();
    }

    private void assertLoadingSpinnerVisibility(boolean isVisible) {
        assertEquals(
                isVisible,
                mModel.get(FullscreenSigninProperties.SHOW_INITIAL_LOAD_PROGRESS_SPINNER));
    }

    private void assertNoAccountIsDisplayed() {
        assertNull(mModel.get(FullscreenSigninProperties.BOTTOM_GROUP_ACCOUNT_DATA));
    }

    private void assertSelectedAccountIsDisplayed(AccountInfo accountInfo) {
        DisplayableProfileData selectedAccount =
                mModel.get(FullscreenSigninProperties.BOTTOM_GROUP_ACCOUNT_DATA);
        assertNotNull(selectedAccount);
        assertEquals(accountInfo.getId(), selectedAccount.getAccountId());
        assertEquals(accountInfo.getEmail(), selectedAccount.getAccountEmail());
        assertEquals(accountInfo.getFullName(), selectedAccount.getFullName());
    }

    private static boolean wasCantAddAccountToastShown() {
        final Context context = RuntimeEnvironment.getApplication();
        return ShadowToast.showedCustomToast(
                context.getString(R.string.signin_cant_add_account_toast_message), R.id.toast_text);
    }
}
