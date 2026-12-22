// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.signin;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.isNull;
import static org.mockito.ArgumentMatchers.notNull;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.doThrow;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.robolectric.Shadows.shadowOf;

import android.Manifest;
import android.accounts.Account;
import android.accounts.AccountManager;
import android.app.admin.DevicePolicyManager;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.os.Bundle;
import android.os.UserManager;

import androidx.test.rule.GrantPermissionRule;

import org.junit.Assert;
import org.junit.Assume;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowAccountManager;
import org.robolectric.shadows.ShadowUserManager;

import org.chromium.base.Callback;
import org.chromium.base.FakeTimeTestRule;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.components.extensions.ExtensionsBuildflags;
import org.chromium.components.externalauth.ExternalAuthUtils;
import org.chromium.components.signin.AccountManagerDelegate.CapabilityResponse;
import org.chromium.components.signin.AccountManagerFacade.ChildAccountStatusListener;
import org.chromium.components.signin.AccountManagerFacadeImpl.AddAccountRestrictionState;
import org.chromium.components.signin.AccountManagerFacadeImpl.CreateAddAccountIntentResult;
import org.chromium.components.signin.base.AccountCapabilities;
import org.chromium.components.signin.base.AccountInfo;
import org.chromium.components.signin.base.CoreAccountInfo;
import org.chromium.components.signin.test.util.AccountCapabilitiesBuilder;
import org.chromium.components.signin.test.util.FakeAccountManagerDelegate;
import org.chromium.components.signin.test.util.FakePlatformAccount;
import org.chromium.components.signin.test.util.TestAccounts;
import org.chromium.google_apis.gaia.CoreAccountId;
import org.chromium.google_apis.gaia.GaiaId;

import java.util.List;
import java.util.concurrent.atomic.AtomicBoolean;

/**
 * Robolectric tests for {@link AccountManagerFacade}. See also {@link AccountManagerFacadeTest}.
 */
@RunWith(BaseRobolectricTestRunner.class)
@Config(
        shadows = {
            ShadowUserManager.class,
            ShadowAccountManager.class,
        })
public class AccountManagerFacadeImplTest {
    private static final String SYSTEM_ACCOUNT_MANAGER_LATENCY_SUCCESS =
            "Signin.Android.SystemAccountManagerAccessTokenLatency.Success";
    private static final String SYSTEM_ACCOUNT_MANAGER_LATENCY_FAILURE =
            "Signin.Android.SystemAccountManagerAccessTokenLatency.Failure";
    private static final String ADD_ACCOUNT_RESTRICTION_STATE_HISTOGRAM =
            "Signin.Android.AddAccountRestrictionState";
    private static final String CREATE_ADD_ACCOUNT_INTENT_RESULT_HISTOGRAM =
            "Signin.Android.CreateAddAccountIntentResult";

    private static final AccountInfo TEST_ACCOUNT =
            new AccountInfo.Builder("test@gmail.com", new GaiaId("testGaiaId")).build();

    public static final AccountInfo TEST_ACCOUNT_NOT_SUBJECT_TO_PARENTAL_CONTROLS =
            new AccountInfo.Builder("test@gmail.com", new GaiaId("testGaiaId"))
                    .accountCapabilities(
                            new AccountCapabilitiesBuilder()
                                    .setIsSubjectToParentalControls(false)
                                    .build())
                    .build();

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Rule
    public final GrantPermissionRule mGrantPermissionRule =
            GrantPermissionRule.grant(Manifest.permission.GET_ACCOUNTS);

    @Rule public final FakeTimeTestRule mFakeTimeTestRule = new FakeTimeTestRule();

    @Mock private AccountManagerFacade.GetAccessTokenCallback mGetAccessTokenCallbackMock;

    @Mock ExternalAuthUtils mExternalAuthUtilsMock;

    @Mock private ChildAccountStatusListener mChildAccountStatusListenerMock;

    @Mock private Callback<Boolean> mMockCallback;

    @Mock private Callback<Intent> mIntentCallbackMock;

    @Mock private AccountsChangeObserver mObserverMock;

    private final Context mContext = RuntimeEnvironment.getApplication();
    private ShadowUserManager mShadowUserManager;
    private ShadowAccountManager mShadowAccountManager;
    private DevicePolicyManager mDevicePolicyManager;
    private ComponentName mAdmin;

    private FakeAccountManagerDelegate mDelegate;
    private AccountManagerFacadeImpl mFacade;

    @Mock private AccountManagerDelegate mDelegateMock;

    @Before
    public void setUp() {
        if (SigninFeatureMap.sMigrateAccountManagerDelegate.isEnabled()) {
            Assume.assumeFalse(
                    "MigrateAccountManagerDelegate is not supported when extensions are enabled.",
                    ExtensionsBuildflags.ENABLE_EXTENSIONS_CORE);
        }
        lenient().when(mExternalAuthUtilsMock.canUseGooglePlayServices()).thenReturn(true);
        ExternalAuthUtils.setInstanceForTesting(mExternalAuthUtilsMock);

        mShadowUserManager =
                shadowOf((UserManager) mContext.getSystemService(Context.USER_SERVICE));
        mShadowAccountManager = shadowOf(AccountManager.get(mContext));
        mDevicePolicyManager =
                (DevicePolicyManager) mContext.getSystemService(Context.DEVICE_POLICY_SERVICE);
        mAdmin = new ComponentName(mContext, "TestDeviceAdminReceiver");
        // Only a device or profile owner may disable account management.
        shadowOf(mDevicePolicyManager).setProfileOwner(mAdmin);
        ThreadUtils.hasSubtleSideEffectsSetThreadAssertsDisabledForTesting(true);
        mDelegate = spy(new FakeAccountManagerDelegate());
        mFacade = new AccountManagerFacadeImpl(mDelegate);
        RobolectricUtil.runAllBackgroundAndUi();
        mFacade.resetAccountsForTesting();
    }

    @Test
    public void testCountOfAccountLoggedAfterAccountsFetched() throws Exception {
        HistogramWatcher numberOfAccountsHistogram =
                HistogramWatcher.newSingleRecordWatcher("Signin.AndroidNumberOfDeviceAccounts", 1);
        addTestAccount("test@gmail.com");

        new AccountManagerFacadeImpl(mDelegate);
        RobolectricUtil.runAllBackgroundAndUi();

        numberOfAccountsHistogram.assertExpected();
    }

    @Test
    @Features.DisableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testAddAccountRestrictionState_allowedWithAccounts() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ADD_ACCOUNT_RESTRICTION_STATE_HISTOGRAM,
                        AddAccountRestrictionState.ALLOWED_WITH_ACCOUNTS);
        addTestAccount("test@gmail.com");

        new AccountManagerFacadeImpl(mDelegate);
        RobolectricUtil.runAllBackgroundAndUi();

        histogramWatcher.assertExpected();
    }

    @Test
    @Features.DisableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testAddAccountRestrictionState_allowedNoAccounts() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ADD_ACCOUNT_RESTRICTION_STATE_HISTOGRAM,
                        AddAccountRestrictionState.ALLOWED_NO_ACCOUNTS);

        new AccountManagerFacadeImpl(mDelegate);
        RobolectricUtil.runAllBackgroundAndUi();

        histogramWatcher.assertExpected();
    }

    @Test
    @Features.DisableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testAddAccountRestrictionState_blockedWithAccounts() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ADD_ACCOUNT_RESTRICTION_STATE_HISTOGRAM,
                        AddAccountRestrictionState.BLOCKED_WITH_ACCOUNTS);
        mDevicePolicyManager.addUserRestriction(mAdmin, UserManager.DISALLOW_MODIFY_ACCOUNTS);
        addTestAccount("test@gmail.com");

        new AccountManagerFacadeImpl(mDelegate);
        RobolectricUtil.runAllBackgroundAndUi();

        histogramWatcher.assertExpected();
    }

    @Test
    @Features.DisableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testAddAccountRestrictionState_blockedNoAccounts() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ADD_ACCOUNT_RESTRICTION_STATE_HISTOGRAM,
                        AddAccountRestrictionState.BLOCKED_NO_ACCOUNTS);
        mDevicePolicyManager.addUserRestriction(mAdmin, UserManager.DISALLOW_MODIFY_ACCOUNTS);

        new AccountManagerFacadeImpl(mDelegate);
        RobolectricUtil.runAllBackgroundAndUi();

        histogramWatcher.assertExpected();
    }

    @Test
    @Features.DisableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testAddAccountRestrictionState_fetchFails() throws Exception {
        doThrow(AccountManagerDelegateException.class).when(mDelegate).getAccountsSynchronous();
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(ADD_ACCOUNT_RESTRICTION_STATE_HISTOGRAM)
                        // Shows that the accounts promise was fulfilled (with the empty fallback
                        // list), so the restriction state was skipped on purpose.
                        .expectIntRecord("Signin.AndroidNumberOfDeviceAccounts", 0)
                        .build();

        AccountManagerFacade facade = new AccountManagerFacadeImpl(mDelegate);
        // Lets all MAXIMUM_RETRIES retries run, after which the facade gives up.
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        assertFalse(facade.didAccountFetchSucceed());
        histogramWatcher.assertExpected();
    }

    @Test
    @Features.DisableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testAddAccountRestrictionState_recordedOncePerFacade() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ADD_ACCOUNT_RESTRICTION_STATE_HISTOGRAM,
                        AddAccountRestrictionState.ALLOWED_WITH_ACCOUNTS);
        addTestAccount("test1@gmail.com");
        new AccountManagerFacadeImpl(mDelegate);
        RobolectricUtil.runAllBackgroundAndUi();

        // Later account list updates don't record the histogram again.
        addTestAccount("test2@gmail.com");
        mDelegate.callOnAccountsChanged();
        RobolectricUtil.runAllBackgroundAndUi();

        histogramWatcher.assertExpected();
    }

    @Test
    public void testCreateAddAccountIntentResult_noIntentOther() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        CREATE_ADD_ACCOUNT_INTENT_RESULT_HISTOGRAM,
                        CreateAddAccountIntentResult.NO_INTENT_OTHER);

        mFacade.createAddAccountIntent(/* prefilledEmail= */ null, mIntentCallbackMock);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mIntentCallbackMock).onResult(isNull());
        histogramWatcher.assertExpected();
    }

    @Test
    public void testCreateAddAccountIntentResult_noIntentRestricted() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        CREATE_ADD_ACCOUNT_INTENT_RESULT_HISTOGRAM,
                        CreateAddAccountIntentResult.NO_INTENT_RESTRICTED);
        mDevicePolicyManager.addUserRestriction(mAdmin, UserManager.DISALLOW_MODIFY_ACCOUNTS);

        mFacade.createAddAccountIntent(/* prefilledEmail= */ null, mIntentCallbackMock);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mIntentCallbackMock).onResult(isNull());
        histogramWatcher.assertExpected();
    }

    @Test
    public void testCreateAddAccountIntentResult_noIntentManagementDisabled() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        CREATE_ADD_ACCOUNT_INTENT_RESULT_HISTOGRAM,
                        CreateAddAccountIntentResult.NO_INTENT_MANAGEMENT_DISABLED);
        mDevicePolicyManager.setAccountManagementDisabled(
                mAdmin, AccountUtils.GOOGLE_ACCOUNT_TYPE, true);

        mFacade.createAddAccountIntent(/* prefilledEmail= */ null, mIntentCallbackMock);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mIntentCallbackMock).onResult(isNull());
        histogramWatcher.assertExpected();
    }

    @Test
    public void testCreateAddAccountIntentResult_restrictionWinsOverManagementDisabled() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        CREATE_ADD_ACCOUNT_INTENT_RESULT_HISTOGRAM,
                        CreateAddAccountIntentResult.NO_INTENT_RESTRICTED);
        mDevicePolicyManager.addUserRestriction(mAdmin, UserManager.DISALLOW_MODIFY_ACCOUNTS);
        mDevicePolicyManager.setAccountManagementDisabled(
                mAdmin, AccountUtils.GOOGLE_ACCOUNT_TYPE, true);

        mFacade.createAddAccountIntent(/* prefilledEmail= */ null, mIntentCallbackMock);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mIntentCallbackMock).onResult(isNull());
        histogramWatcher.assertExpected();
    }

    @Test
    public void testCreateAddAccountIntentResult_intentCreated() {
        // The stub returns the intent synchronously, so there is no task to run.
        doAnswer(
                        invocation -> {
                            Callback<Intent> callback = invocation.getArgument(1);
                            callback.onResult(new Intent());
                            return null;
                        })
                .when(mDelegate)
                .createAddAccountIntent(any(), any());
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        CREATE_ADD_ACCOUNT_INTENT_RESULT_HISTOGRAM,
                        CreateAddAccountIntentResult.INTENT_CREATED);

        mFacade.createAddAccountIntent(/* prefilledEmail= */ null, mIntentCallbackMock);

        verify(mIntentCallbackMock).onResult(notNull());
        histogramWatcher.assertExpected();
    }

    @Test
    public void testIsAddingAccountsAllowed_allowed() {
        assertTrue(mFacade.isAddingAccountsAllowed());
    }

    @Test
    public void testIsAddingAccountsAllowed_blocked() {
        mDevicePolicyManager.addUserRestriction(mAdmin, UserManager.DISALLOW_MODIFY_ACCOUNTS);

        assertFalse(mFacade.isAddingAccountsAllowed());
    }

    @Test
    public void testCanonicalAccount() throws Exception {
        addTestAccount("test@gmail.com");
        var coreAccountInfos = mFacade.getAccounts().getResult();

        Assert.assertNotNull(AccountUtils.findAccountByEmail(coreAccountInfos, "test@gmail.com"));
        Assert.assertNotNull(AccountUtils.findAccountByEmail(coreAccountInfos, "Test@gmail.com"));
        Assert.assertNotNull(AccountUtils.findAccountByEmail(coreAccountInfos, "te.st@gmail.com"));
        Assert.assertNull(AccountUtils.findAccountByEmail(coreAccountInfos, "te@googlemail.com"));
    }

    @Test
    public void testAccountFetching() throws Exception {
        HistogramWatcher retriesHistogram =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Signin.GetAccountsBackoffRetries")
                        .build();
        HistogramWatcher successHistogram =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Signin.GetAccountsBackoffSuccess")
                        .build();

        FakeAccountManagerDelegate delegate = new FakeAccountManagerDelegate();
        delegate.addAccount(TEST_ACCOUNT);
        AccountManagerFacade facade = new AccountManagerFacadeImpl(delegate);
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(facade.getAccounts().getResult(), List.of(TEST_ACCOUNT));
        assertTrue(facade.didAccountFetchSucceed());
        retriesHistogram.assertExpected();
        successHistogram.assertExpected();
    }

    @Test
    @Features.DisableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testErrorFetchingAccounts() throws Exception {
        doThrow(AccountManagerDelegateException.class)
                .doReturn(new Account[] {CoreAccountInfo.getAndroidAccountFrom(TEST_ACCOUNT)})
                .when(mDelegateMock)
                .getAccountsSynchronous();
        doReturn(TEST_ACCOUNT.getGaiaId())
                .when(mDelegateMock)
                .getAccountGaiaId(TEST_ACCOUNT.getEmail());

        HistogramWatcher retriesHistogram =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Signin.GetAccountsBackoffRetries", /* value= */ 1)
                        .build();
        HistogramWatcher successHistogram =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord("Signin.GetAccountsBackoffSuccess", true)
                        .build();

        AccountManagerFacade facade = new AccountManagerFacadeImpl(mDelegateMock);
        RobolectricUtil.runAllBackgroundAndUi();

        // Called once on AccountManagerFacade creation.
        verify(mDelegateMock).getAccountsSynchronous();
        assertFalse(facade.getAccounts().isFulfilled());

        // The delegate call is retried once, and succeeds.
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        verify(mDelegateMock, times(2)).getAccountsSynchronous();
        assertTrue(facade.getAccounts().isFulfilled());
        assertTrue(facade.didAccountFetchSucceed());
        assertEquals(facade.getAccounts().getResult(), List.of(TEST_ACCOUNT));
        retriesHistogram.assertExpected();
        successHistogram.assertExpected();
    }

    @Test
    @Features.DisableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testErrorFetchingAccounts_maxNumberOfRetries() throws Exception {
        doThrow(AccountManagerDelegateException.class).when(mDelegate).getAccountsSynchronous();
        HistogramWatcher retriesHistogram =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Signin.GetAccountsBackoffRetries")
                        .build();
        HistogramWatcher successHistogram =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord("Signin.GetAccountsBackoffSuccess", false)
                        .build();

        mDelegate.callOnAccountsChanged();
        RobolectricUtil.runAllBackgroundAndUi();
        // Called once on AccountManagerFacade creation and a second time when
        // onAccountsChanged is called.
        verify(mDelegate, times(2)).getAccountsSynchronous();

        // The delegate call fails indefinitely but is only retried MAXIMUM_RETRIES times (plus the
        // two interactions checked above).
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        verify(mDelegate, times(AccountManagerFacadeImpl.MAXIMUM_RETRIES + 2))
                .getAccountsSynchronous();
        assertFalse(mFacade.didAccountFetchSucceed());
        assertEquals(mFacade.getAccounts().getResult(), List.of());
        retriesHistogram.assertExpected();
        successHistogram.assertExpected();
    }

    @Test
    @Features.DisableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testAccountFetchingFailsThenSucceeds() throws Exception {
        // Initially, account fetching fails.
        doThrow(AccountManagerDelegateException.class).when(mDelegate).getAccountsSynchronous();
        mDelegate.callOnAccountsChanged();
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        assertFalse(mFacade.didAccountFetchSucceed());
        assertEquals(mFacade.getAccounts().getResult(), List.of());

        // Accounts are updated again.
        mDelegate.callOnAccountsChanged();
        RobolectricUtil.runAllBackgroundAndUi();
        // Account fetch is still marked as non-successful.
        assertFalse(mFacade.didAccountFetchSucceed());
        // This time account fetch will succeed.
        doReturn(new Account[] {CoreAccountInfo.getAndroidAccountFrom(TEST_ACCOUNT)})
                .when(mDelegate)
                .getAccountsSynchronous();
        doReturn(TEST_ACCOUNT.getGaiaId())
                .when(mDelegate)
                .getAccountGaiaId(TEST_ACCOUNT.getEmail());
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        assertTrue(mFacade.didAccountFetchSucceed());
        assertEquals(mFacade.getAccounts().getResult(), List.of(TEST_ACCOUNT));
    }

    @Test
    @Features.DisableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testErrorFetchingAccounts_securityExceptionFailsFast() throws Exception {
        doThrow(SecurityException.class).when(mDelegate).getAccountsSynchronous();

        mDelegate.callOnAccountsChanged();
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        // Called once on AccountManagerFacade creation and a second time when
        // onAccountsChanged is called, with no retries.
        verify(mDelegate, times(2)).getAccountsSynchronous();
        assertFalse(mFacade.didAccountFetchSucceed());
        assertEquals(List.of(), mFacade.getAccounts().getResult());
    }

    @Test
    @Features.DisableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testErrorFetchingGaiaId_securityExceptionFailsFast() {
        mFacade.addObserver(mObserverMock);
        doThrow(SecurityException.class).when(mDelegate).getAccountGaiaId(TEST_ACCOUNT.getEmail());

        mDelegate.addAccount(TEST_ACCOUNT);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        verify(mDelegate, times(1)).getAccountGaiaId(TEST_ACCOUNT.getEmail());
        assertFalse(mFacade.didAccountFetchSucceed());
        assertEquals(List.of(), mFacade.getAccounts().getResult());
        verify(mObserverMock).onAccountsChanged();
    }

    @Test
    @Features.DisableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testErrorFetchingGaiaId_securityExceptionPreservesPreviousAccounts() {
        CoreAccountInfo accountA = addTestAccount("test1@gmail.com");
        AccountInfo accountB =
                new AccountInfo.Builder(
                                "test2@gmail.com",
                                FakeAccountManagerDelegate.toGaiaId("test2@gmail.com"))
                        .build();
        lenient()
                .doThrow(SecurityException.class)
                .when(mDelegate)
                .getAccountGaiaId(accountB.getEmail());

        mDelegate.addAccount(accountB);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        verify(mDelegate, times(1)).getAccountGaiaId(accountB.getEmail());
        assertFalse(mFacade.didAccountFetchSucceed());
        assertEquals(List.of(accountA), mFacade.getAccounts().getResult());
    }

    @Test
    @Features.DisableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testErrorFetchingGaiaId_didAccountFetchSucceedStaysFalseWhileGaiaFetchInFlight() {
        AtomicBoolean didSucceedWhileInFlight = new AtomicBoolean(true);
        doThrow(SecurityException.class)
                .doAnswer(
                        invocation -> {
                            didSucceedWhileInFlight.set(mFacade.didAccountFetchSucceed());
                            return TEST_ACCOUNT.getGaiaId();
                        })
                .when(mDelegate)
                .getAccountGaiaId(TEST_ACCOUNT.getEmail());

        mDelegate.addAccount(TEST_ACCOUNT);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        assertFalse(mFacade.didAccountFetchSucceed());
        assertEquals(List.of(), mFacade.getAccounts().getResult());

        mDelegate.callOnAccountsChanged();
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        assertFalse(didSucceedWhileInFlight.get());
        assertTrue(mFacade.didAccountFetchSucceed());
        assertEquals(List.of(TEST_ACCOUNT), mFacade.getAccounts().getResult());
    }

    // If this test starts flaking, please re-open crbug.com/568636 and make sure there is some sort
    // of stack trace or error message in that bug BEFORE disabling the test.
    @Test
    public void testNonCanonicalAccount() throws Exception {
        addTestAccount("test.me@gmail.com");
        RobolectricUtil.runAllBackgroundAndUi();
        var accounts = mFacade.getAccounts().getResult();

        Assert.assertNotNull(AccountUtils.findAccountByEmail(accounts, "test.me@gmail.com"));
        Assert.assertNotNull(AccountUtils.findAccountByEmail(accounts, "testme@gmail.com"));
        Assert.assertNotNull(AccountUtils.findAccountByEmail(accounts, "Testme@gmail.com"));
        Assert.assertNotNull(AccountUtils.findAccountByEmail(accounts, "te.st.me@gmail.com"));
    }

    @Test
    public void testGetCoreAccountInfos() throws Exception {
        CoreAccountInfo accountInfo1 = addTestAccount("test1@gmail.com");
        CoreAccountInfo accountInfo2 = addTestAccount("test2@gmail.com");

        assertEquals(List.of(accountInfo1, accountInfo2), mFacade.getAccounts().getResult());

        removeTestAccount(accountInfo1.getId());
        assertEquals(List.of(accountInfo2), mFacade.getAccounts().getResult());
    }

    @Test
    @Features.DisableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testGetCoreAccountInfosWhenGaiaIdIsNull() throws Exception {
        final String accountEmail = "test@gmail.com";
        final GaiaId accountGaiaId = FakeAccountManagerDelegate.toGaiaId(accountEmail);
        AtomicBoolean accountRemoved = new AtomicBoolean(false);
        doAnswer(
                        invocation -> {
                            // Simulate removal of account during the gaia-id fetch process.
                            // This method may be called after the account is already removed.
                            // Without this check FakeAccountManagerDelegate.removeAccount() will
                            // crash because the account doesn't exist.
                            if (!accountRemoved.get()) {
                                mDelegate.removeAccount(new CoreAccountId(accountGaiaId));
                                accountRemoved.set(true);
                            }
                            return null;
                        })
                .when(mDelegate)
                .getAccountGaiaId(accountEmail);

        addTestAccount(accountEmail);

        verify(mDelegate, atLeastOnce()).getAccountGaiaId(accountEmail);
        assertTrue(mFacade.getAccounts().getResult().isEmpty());
    }

    @Test
    @Features.DisableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testCoreAccountInfosAreCached() throws Exception {
        final String accountEmail = "test@gmail.com";
        addTestAccount(accountEmail);

        mFacade.getAccounts().getResult();
        mFacade.getAccounts().getResult();

        // The second call to getAccounts() should not re-fetch gaia id.
        verify(mDelegate).getAccountGaiaId(accountEmail);
    }

    @Test
    public void testGetCoreAccountInfosWithAccountPattern() throws Exception {
        setAccountRestrictionPatterns("*@example.com");
        CoreAccountInfo accountInfo1 = addTestAccount("test1@example.com");
        assertEquals(List.of(accountInfo1), mFacade.getAccounts().getResult());

        addTestAccount("test@gmail.com"); // Doesn't match the pattern.
        assertEquals(List.of(accountInfo1), mFacade.getAccounts().getResult());

        CoreAccountInfo accountInfo2 = addTestAccount("test2@example.com");
        assertEquals(List.of(accountInfo1, accountInfo2), mFacade.getAccounts().getResult());

        addTestAccount("test2@gmail.com"); // Doesn't match the pattern.
        assertEquals(List.of(accountInfo1, accountInfo2), mFacade.getAccounts().getResult());

        removeTestAccount(accountInfo1.getId());
        assertEquals(List.of(accountInfo2), mFacade.getAccounts().getResult());
    }

    @Test
    public void testGetCoreAccountInfosWithTwoAccountPatterns() throws Exception {
        setAccountRestrictionPatterns("test1@example.com", "test2@gmail.com");
        addTestAccount("test@gmail.com"); // Doesn't match the pattern.
        addTestAccount("test@example.com"); // Doesn't match the pattern.
        assertEquals(List.of(), mFacade.getAccounts().getResult());

        CoreAccountInfo accountInfo1 = addTestAccount("test1@example.com");
        assertEquals(List.of(accountInfo1), mFacade.getAccounts().getResult());

        addTestAccount("test2@example.com");
        assertEquals(List.of(accountInfo1), mFacade.getAccounts().getResult());

        CoreAccountInfo accountInfo2 = addTestAccount("test2@gmail.com");
        assertEquals(List.of(accountInfo1, accountInfo2), mFacade.getAccounts().getResult());
    }

    @Test
    public void testGetCoreAccountInfosWithAccountPatternsChange() throws Exception {
        mDelegate.callOnAccountsChanged();
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(List.of(), mFacade.getAccounts().getResult());

        CoreAccountInfo accountInfo1 = addTestAccount("test1@gmail.com");
        assertEquals(List.of(accountInfo1), mFacade.getAccounts().getResult());

        CoreAccountInfo accountInfo2 = addTestAccount("test2@example.com");
        assertEquals(List.of(accountInfo1, accountInfo2), mFacade.getAccounts().getResult());

        CoreAccountInfo accountInfo3 = addTestAccount("test3@gmail.com");
        assertEquals(
                List.of(accountInfo1, accountInfo2, accountInfo3),
                mFacade.getAccounts().getResult());

        setAccountRestrictionPatterns("test1@gmail.com");
        assertEquals(List.of(accountInfo1), mFacade.getAccounts().getResult());

        setAccountRestrictionPatterns("*@example.com", "test3@gmail.com");
        assertEquals(List.of(accountInfo2, accountInfo3), mFacade.getAccounts().getResult());

        removeTestAccount(accountInfo3.getId());
        assertEquals(List.of(accountInfo2), mFacade.getAccounts().getResult());
    }

    @Test
    public void testGetCoreAccountInfosWithAccountPatternsCleared() throws Exception {
        CoreAccountInfo accountInfo1 = addTestAccount("test1@gmail.com");
        CoreAccountInfo accountInfo2 = addTestAccount("test2@example.com");
        setAccountRestrictionPatterns("*@example.com");
        assertEquals(List.of(accountInfo2), mFacade.getAccounts().getResult());

        mShadowUserManager.setApplicationRestrictions(mContext.getPackageName(), new Bundle());
        mContext.sendBroadcast(new Intent(Intent.ACTION_APPLICATION_RESTRICTIONS_CHANGED));
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(List.of(accountInfo1, accountInfo2), mFacade.getAccounts().getResult());
    }

    @Test
    public void testGetCoreAccountInfosMultipleMatchingPatterns() {
        setAccountRestrictionPatterns("*@gmail.com", "test@gmail.com");

        // Matches both patterns
        CoreAccountInfo accountInfo = addTestAccount("test@gmail.com");

        assertEquals(List.of(accountInfo), mFacade.getAccounts().getResult());
    }

    @Test
    @Features.DisableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testCheckIsSubjectToParentalControls() {
        AccountManagerFacade facade = new AccountManagerFacadeImpl(mDelegate);
        CoreAccountInfo accountInfo = addTestAccount("test@gmail.com");

        doReturn(CapabilityResponse.YES)
                .when(mDelegate)
                .hasCapability(eq(CoreAccountInfo.getAndroidAccountFrom(accountInfo)), any());

        facade.checkIsSubjectToParentalControls(accountInfo, mChildAccountStatusListenerMock);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mChildAccountStatusListenerMock).onStatusReady(true, accountInfo);
    }

    @Test
    @Features.DisableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testCheckNotIsSubjectToParentalControls() {
        AccountManagerFacade facade = new AccountManagerFacadeImpl(mDelegate);
        CoreAccountInfo accountInfo = addTestAccount("test@gmail.com");

        doReturn(CapabilityResponse.NO)
                .when(mDelegate)
                .hasCapability(eq(CoreAccountInfo.getAndroidAccountFrom(accountInfo)), any());

        facade.checkIsSubjectToParentalControls(accountInfo, mChildAccountStatusListenerMock);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mChildAccountStatusListenerMock).onStatusReady(false, null);
    }

    @Test
    @Features.DisableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testCheckIsSubjectToParentalControlsWithException() {
        AccountManagerFacade facade = new AccountManagerFacadeImpl(mDelegate);
        CoreAccountInfo accountInfo = addTestAccount("test@gmail.com");

        doReturn(CapabilityResponse.EXCEPTION)
                .when(mDelegate)
                .hasCapability(eq(CoreAccountInfo.getAndroidAccountFrom(accountInfo)), any());

        facade.checkIsSubjectToParentalControls(accountInfo, mChildAccountStatusListenerMock);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mChildAccountStatusListenerMock).onStatusReady(false, null);
    }

    @Test
    @Features.DisableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testGetAccountCapabilitiesResponseYes() throws Exception {
        AccountManagerFacade facade = new AccountManagerFacadeImpl(mDelegate);
        CoreAccountInfo accountInfo = addTestAccount("test@gmail.com");

        doReturn(CapabilityResponse.YES)
                .when(mDelegate)
                .hasCapability(eq(CoreAccountInfo.getAndroidAccountFrom(accountInfo)), any());

        var promise = facade.getAccountCapabilities(accountInfo);
        RobolectricUtil.runAllBackgroundAndUi();
        AccountCapabilities capabilities = promise.getResult();

        Assert.assertEquals(Tribool.TRUE, capabilities.isSubjectToParentalControls());
    }

    @Test
    @Features.DisableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testGetAccountCapabilitiesResponseNo() throws Exception {
        AccountManagerFacade facade = new AccountManagerFacadeImpl(mDelegate);
        CoreAccountInfo accountInfo = addTestAccount("test@gmail.com");

        doReturn(CapabilityResponse.NO)
                .when(mDelegate)
                .hasCapability(eq(CoreAccountInfo.getAndroidAccountFrom(accountInfo)), any());

        var promise = facade.getAccountCapabilities(accountInfo);
        RobolectricUtil.runAllBackgroundAndUi();
        AccountCapabilities capabilities = promise.getResult();

        Assert.assertEquals(Tribool.FALSE, capabilities.isSubjectToParentalControls());
    }

    @Test
    @Features.DisableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testGetAccountCapabilitiesResponseException() throws Exception {
        AccountManagerFacade facade = new AccountManagerFacadeImpl(mDelegate);
        CoreAccountInfo accountInfo = addTestAccount("test@gmail.com");

        doReturn(CapabilityResponse.EXCEPTION)
                .when(mDelegate)
                .hasCapability(eq(CoreAccountInfo.getAndroidAccountFrom(accountInfo)), any());

        var promise = facade.getAccountCapabilities(accountInfo);
        RobolectricUtil.runAllBackgroundAndUi();
        AccountCapabilities capabilities = promise.getResult();

        Assert.assertEquals(Tribool.UNKNOWN, capabilities.isSubjectToParentalControls());
    }

    @Test
    @Features.EnableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testCheckIsSubjectToParentalControls_migrateAccountManagerDelegateEnabled() {
        AccountManagerFacade facade = new AccountManagerFacadeImpl(mDelegate);
        mDelegate.addAccount(TestAccounts.CHILD_ACCOUNT);
        RobolectricUtil.runAllBackgroundAndUi();

        facade.checkIsSubjectToParentalControls(
                TestAccounts.CHILD_ACCOUNT, mChildAccountStatusListenerMock);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mChildAccountStatusListenerMock).onStatusReady(true, TestAccounts.CHILD_ACCOUNT);
    }

    @Test
    @Features.EnableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testCheckNotIsSubjectToParentalControls_migrateAccountManagerDelegateEnabled() {
        FakeAccountManagerDelegate delegate = new FakeAccountManagerDelegate();
        AccountManagerFacade facade = new AccountManagerFacadeImpl(delegate);
        delegate.addAccount(TEST_ACCOUNT_NOT_SUBJECT_TO_PARENTAL_CONTROLS);
        RobolectricUtil.runAllBackgroundAndUi();

        facade.checkIsSubjectToParentalControls(
                TEST_ACCOUNT_NOT_SUBJECT_TO_PARENTAL_CONTROLS, mChildAccountStatusListenerMock);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mChildAccountStatusListenerMock).onStatusReady(false, null);
    }

    @Test
    @Features.EnableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void
            testCheckIsSubjectToParentalControlsWithException_migrateAccountManagerDelegateEnabled() {
        FakeAccountManagerDelegate delegate = new FakeAccountManagerDelegate();
        AccountManagerFacade facade = new AccountManagerFacadeImpl(delegate);
        delegate.addAccount(TEST_ACCOUNT);
        RobolectricUtil.runAllBackgroundAndUi();

        facade.checkIsSubjectToParentalControls(TEST_ACCOUNT, mChildAccountStatusListenerMock);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mChildAccountStatusListenerMock).onStatusReady(false, null);
    }

    @Test
    @Features.EnableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testGetAccountCapabilitiesResponse_migrateAccountManagerDelegateEnabled()
            throws Exception {
        FakeAccountManagerDelegate delegate = new FakeAccountManagerDelegate();
        AccountManagerFacade facade = new AccountManagerFacadeImpl(delegate);
        delegate.addAccount(TestAccounts.CHILD_ACCOUNT);
        RobolectricUtil.runAllBackgroundAndUi();

        var promise = facade.getAccountCapabilities(TestAccounts.CHILD_ACCOUNT);
        RobolectricUtil.runAllBackgroundAndUi();
        AccountCapabilities capabilities = promise.getResult();

        Assert.assertEquals(Tribool.TRUE, capabilities.isSubjectToParentalControls());
        Assert.assertEquals(
                Tribool.FALSE, capabilities.canShowHistorySyncOptInsWithoutMinorModeRestrictions());
    }

    @Test
    @Features.EnableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testGetAccountCapabilitiesAccountMismatch_migrateAccountManagerDelegateEnabled() {
        // Do not crash if a corresponding PlatformAccount is not found for the given
        // CoreAccountInfo.
        AccountManagerFacade facade = new AccountManagerFacadeImpl(mDelegate);
        RobolectricUtil.runAllBackgroundAndUi();

        assertTrue(facade.getAccountCapabilities(TEST_ACCOUNT).isPending());
    }

    @Test
    @Features.EnableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testCountOfAccountLoggedAfterAccountsFetched_migrateAccountManagerDelegateEnabled()
            throws Exception {
        HistogramWatcher numberOfAccountsHistogram =
                HistogramWatcher.newSingleRecordWatcher("Signin.AndroidNumberOfDeviceAccounts", 1);
        addTestAccount("test@gmail.com");

        new AccountManagerFacadeImpl(mDelegate);
        RobolectricUtil.runAllBackgroundAndUi();

        numberOfAccountsHistogram.assertExpected();
    }

    @Test
    @Features.EnableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testAddAccountRestrictionState_migrateAccountManagerDelegateEnabled() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ADD_ACCOUNT_RESTRICTION_STATE_HISTOGRAM,
                        AddAccountRestrictionState.BLOCKED_WITH_ACCOUNTS);
        mDevicePolicyManager.addUserRestriction(mAdmin, UserManager.DISALLOW_MODIFY_ACCOUNTS);
        addTestAccount("test@gmail.com");

        new AccountManagerFacadeImpl(mDelegate);
        RobolectricUtil.runAllBackgroundAndUi();

        histogramWatcher.assertExpected();
    }

    @Test
    @Features.EnableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testAddAccountRestrictionState_fetchFails_migrateAccountManagerDelegateEnabled()
            throws Exception {
        doThrow(AccountManagerDelegateException.class)
                .when(mDelegate)
                .getPlatformAccountsSynchronous();
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(ADD_ACCOUNT_RESTRICTION_STATE_HISTOGRAM)
                        .expectIntRecord("Signin.AndroidNumberOfDeviceAccounts", 0)
                        .build();

        AccountManagerFacade facade = new AccountManagerFacadeImpl(mDelegate);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        assertFalse(facade.didAccountFetchSucceed());
        histogramWatcher.assertExpected();
    }

    @Test
    @Features.EnableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testCanonicalAccount_migrateAccountManagerDelegateEnabled() throws Exception {
        addTestAccount("test@gmail.com");
        var coreAccountInfos = mFacade.getAccounts().getResult();

        Assert.assertNotNull(AccountUtils.findAccountByEmail(coreAccountInfos, "test@gmail.com"));
        Assert.assertNotNull(AccountUtils.findAccountByEmail(coreAccountInfos, "Test@gmail.com"));
        Assert.assertNotNull(AccountUtils.findAccountByEmail(coreAccountInfos, "te.st@gmail.com"));
        Assert.assertNull(AccountUtils.findAccountByEmail(coreAccountInfos, "te@googlemail.com"));
    }

    @Test
    @Features.EnableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testAccountFetching_migrateAccountManagerDelegateEnabled() throws Exception {
        HistogramWatcher retriesHistogram =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Signin.GetAccountsBackoffRetries")
                        .build();
        HistogramWatcher successHistogram =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Signin.GetAccountsBackoffSuccess")
                        .build();

        FakeAccountManagerDelegate delegate = new FakeAccountManagerDelegate();
        delegate.addAccount(TEST_ACCOUNT);
        AccountManagerFacade facade = new AccountManagerFacadeImpl(delegate);
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(facade.getAccounts().getResult(), List.of(TEST_ACCOUNT));
        assertTrue(facade.didAccountFetchSucceed());
        retriesHistogram.assertExpected();
        successHistogram.assertExpected();
    }

    @Test
    @Features.EnableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testErrorFetchingAccounts_migrateAccountManagerDelegateEnabled() throws Exception {
        doThrow(AccountManagerDelegateException.class)
                .doReturn(List.of(new FakePlatformAccount(TEST_ACCOUNT)))
                .when(mDelegateMock)
                .getPlatformAccountsSynchronous();

        HistogramWatcher retriesHistogram =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Signin.GetAccountsBackoffRetries", /* value= */ 1)
                        .build();
        HistogramWatcher successHistogram =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord("Signin.GetAccountsBackoffSuccess", true)
                        .build();

        AccountManagerFacade facade = new AccountManagerFacadeImpl(mDelegateMock);
        RobolectricUtil.runAllBackgroundAndUi();

        // Called once on AccountManagerFacade creation.
        verify(mDelegateMock).getPlatformAccountsSynchronous();
        assertFalse(facade.getAccounts().isFulfilled());
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        // The delegate call is retried once, and succeeds.
        verify(mDelegateMock, times(2)).getPlatformAccountsSynchronous();
        assertTrue(facade.getAccounts().isFulfilled());
        assertTrue(facade.didAccountFetchSucceed());
        assertEquals(facade.getAccounts().getResult(), List.of(TEST_ACCOUNT));
        retriesHistogram.assertExpected();
        successHistogram.assertExpected();
    }

    @Test
    @Features.EnableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testErrorFetchingAccounts_maxNumberOfRetries_migrateAccountManagerDelegateEnabled()
            throws Exception {
        doThrow(AccountManagerDelegateException.class)
                .when(mDelegate)
                .getPlatformAccountsSynchronous();
        HistogramWatcher retriesHistogram =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Signin.GetAccountsBackoffRetries")
                        .build();
        HistogramWatcher successHistogram =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord("Signin.GetAccountsBackoffSuccess", false)
                        .build();

        mDelegate.callOnAccountsChanged();
        RobolectricUtil.runAllBackgroundAndUi();
        // Called once on AccountManagerFacade creation and a second time when
        // onAccountsChanged is called.
        verify(mDelegate, times(2)).getPlatformAccountsSynchronous();

        // The delegate call fails indefinitely but is only retried MAXIMUM_RETRIES times (plus the
        // two interactions checked above).
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        verify(mDelegate, times(AccountManagerFacadeImpl.MAXIMUM_RETRIES + 2))
                .getPlatformAccountsSynchronous();
        assertFalse(mFacade.didAccountFetchSucceed());
        assertEquals(mFacade.getAccounts().getResult(), List.of());
        retriesHistogram.assertExpected();
        successHistogram.assertExpected();
    }

    @Test
    @Features.EnableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testErrorFetchingPlatformAccounts_securityExceptionFailsFast() throws Exception {
        doThrow(SecurityException.class).when(mDelegate).getPlatformAccountsSynchronous();

        mDelegate.callOnAccountsChanged();
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        // Called once on AccountManagerFacade creation and a second time when
        // onAccountsChanged is called, with no retries.
        verify(mDelegate, times(2)).getPlatformAccountsSynchronous();
        assertFalse(mFacade.didAccountFetchSucceed());
        assertEquals(List.of(), mFacade.getAccounts().getResult());
    }

    @Test
    @Features.EnableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testAccountFetchingFailsThenSucceeds_migrateAccountManagerDelegateEnabled()
            throws Exception {
        // Initially, account fetching fails.
        doThrow(AccountManagerDelegateException.class)
                .when(mDelegate)
                .getPlatformAccountsSynchronous();
        mDelegate.callOnAccountsChanged();
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        assertFalse(mFacade.didAccountFetchSucceed());

        // Accounts are updated again.
        mDelegate.callOnAccountsChanged();
        RobolectricUtil.runAllBackgroundAndUi();
        // Account fetch is still marked as non-successful.
        assertFalse(mFacade.didAccountFetchSucceed());

        // This time account fetch will succeed.
        doReturn(List.of(new FakePlatformAccount(TEST_ACCOUNT)))
                .when(mDelegate)
                .getPlatformAccountsSynchronous();
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        assertTrue(mFacade.didAccountFetchSucceed());
        assertEquals(mFacade.getAccounts().getResult(), List.of(TEST_ACCOUNT));
    }

    @Test
    @Features.EnableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testNonCanonicalAccount_migrateAccountManagerDelegateEnabled() throws Exception {
        addTestAccount("test.me@gmail.com");
        var accounts = mFacade.getAccounts().getResult();

        Assert.assertNotNull(AccountUtils.findAccountByEmail(accounts, "test.me@gmail.com"));
        Assert.assertNotNull(AccountUtils.findAccountByEmail(accounts, "testme@gmail.com"));
        Assert.assertNotNull(AccountUtils.findAccountByEmail(accounts, "Testme@gmail.com"));
        Assert.assertNotNull(AccountUtils.findAccountByEmail(accounts, "te.st.me@gmail.com"));
    }

    @Test
    @Features.EnableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testGetCoreAccountInfos_migrateAccountManagerDelegateEnabled() throws Exception {
        CoreAccountInfo accountInfo1 = addTestAccount("test1@gmail.com");
        CoreAccountInfo accountInfo2 = addTestAccount("test2@gmail.com");

        assertEquals(List.of(accountInfo1, accountInfo2), mFacade.getAccounts().getResult());

        removeTestAccount(accountInfo1.getId());
        assertEquals(List.of(accountInfo2), mFacade.getAccounts().getResult());
    }

    @Test
    @Features.EnableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testGetCoreAccountInfosWithAccountPattern_migrateAccountManagerDelegateEnabled()
            throws Exception {
        setAccountRestrictionPatterns("*@example.com");
        CoreAccountInfo accountInfo1 = addTestAccount("test1@example.com");
        assertEquals(List.of(accountInfo1), mFacade.getAccounts().getResult());

        addTestAccount("test@gmail.com"); // Doesn't match the pattern.
        assertEquals(List.of(accountInfo1), mFacade.getAccounts().getResult());

        CoreAccountInfo accountInfo2 = addTestAccount("test2@example.com");
        assertEquals(List.of(accountInfo1, accountInfo2), mFacade.getAccounts().getResult());

        addTestAccount("test2@gmail.com"); // Doesn't match the pattern.
        assertEquals(List.of(accountInfo1, accountInfo2), mFacade.getAccounts().getResult());

        removeTestAccount(accountInfo1.getId());
        assertEquals(List.of(accountInfo2), mFacade.getAccounts().getResult());
    }

    @Test
    @Features.EnableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testGetCoreAccountInfosWithTwoAccountPatterns_migrateAccountManagerDelegateEnabled()
            throws Exception {
        setAccountRestrictionPatterns("test1@example.com", "test2@gmail.com");
        addTestAccount("test@gmail.com"); // Doesn't match the pattern.
        addTestAccount("test@example.com"); // Doesn't match the pattern.
        assertEquals(List.of(), mFacade.getAccounts().getResult());

        CoreAccountInfo accountInfo1 = addTestAccount("test1@example.com");
        assertEquals(List.of(accountInfo1), mFacade.getAccounts().getResult());

        addTestAccount("test2@example.com");
        assertEquals(List.of(accountInfo1), mFacade.getAccounts().getResult());

        CoreAccountInfo accountInfo2 = addTestAccount("test2@gmail.com");
        assertEquals(List.of(accountInfo1, accountInfo2), mFacade.getAccounts().getResult());
    }

    @Test
    @Features.EnableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void
            testGetCoreAccountInfosWithAccountPatternsChange_migrateAccountManagerDelegateEnabled()
                    throws Exception {
        mDelegate.callOnAccountsChanged();
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(List.of(), mFacade.getAccounts().getResult());

        CoreAccountInfo accountInfo1 = addTestAccount("test1@gmail.com");
        assertEquals(List.of(accountInfo1), mFacade.getAccounts().getResult());

        CoreAccountInfo accountInfo2 = addTestAccount("test2@example.com");
        assertEquals(List.of(accountInfo1, accountInfo2), mFacade.getAccounts().getResult());

        CoreAccountInfo accountInfo3 = addTestAccount("test3@gmail.com");
        assertEquals(
                List.of(accountInfo1, accountInfo2, accountInfo3),
                mFacade.getAccounts().getResult());

        setAccountRestrictionPatterns("test1@gmail.com");
        assertEquals(List.of(accountInfo1), mFacade.getAccounts().getResult());

        setAccountRestrictionPatterns("*@example.com", "test3@gmail.com");
        assertEquals(List.of(accountInfo2, accountInfo3), mFacade.getAccounts().getResult());

        removeTestAccount(accountInfo3.getId());
        assertEquals(List.of(accountInfo2), mFacade.getAccounts().getResult());
    }

    @Test
    @Features.EnableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void
            testGetCoreAccountInfosWithAccountPatternsCleared_migrateAccountManagerDelegateEnabled()
                    throws Exception {
        CoreAccountInfo accountInfo1 = addTestAccount("test1@gmail.com");
        CoreAccountInfo accountInfo2 = addTestAccount("test2@example.com");
        setAccountRestrictionPatterns("*@example.com");
        assertEquals(List.of(accountInfo2), mFacade.getAccounts().getResult());

        mShadowUserManager.setApplicationRestrictions(mContext.getPackageName(), new Bundle());
        mContext.sendBroadcast(new Intent(Intent.ACTION_APPLICATION_RESTRICTIONS_CHANGED));
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(List.of(accountInfo1, accountInfo2), mFacade.getAccounts().getResult());
    }

    @Test
    @Features.EnableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void
            testGetCoreAccountInfosMultipleMatchingPatterns_migrateAccountManagerDelegateEnabled() {
        setAccountRestrictionPatterns("*@gmail.com", "test@gmail.com");

        // Matches both patterns
        CoreAccountInfo accountInfo = addTestAccount("test@gmail.com");

        assertEquals(List.of(accountInfo), mFacade.getAccounts().getResult());
    }

    @Test
    @Features.EnableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testUpdateCredentialsWaitForRefreshToken_migrateAccountManagerDelegateEnabled() {
        mDelegate.addAccount(TestAccounts.ACCOUNT1);
        RobolectricUtil.runAllBackgroundAndUi();

        mFacade.addObserver(mObserverMock);
        mFacade.updateCredentials(TestAccounts.ACCOUNT1.getId(), null, mMockCallback);
        RobolectricUtil.runAllBackgroundAndUi();

        InOrder inOrder = inOrder(mObserverMock, mMockCallback);
        inOrder.verify(mObserverMock).onAccountsChanged();
        inOrder.verify(mMockCallback).onResult(any());
    }

    @Test
    @Features.DisableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testUpdateCredentialsWaitForRefreshToken() {
        mDelegate.addAccount(TestAccounts.ACCOUNT1);
        RobolectricUtil.runAllBackgroundAndUi();

        mFacade.addObserver(mObserverMock);
        mFacade.updateCredentials(TestAccounts.ACCOUNT1.getId(), null, mMockCallback);
        RobolectricUtil.runAllBackgroundAndUi();

        InOrder inOrder = inOrder(mObserverMock, mMockCallback);
        inOrder.verify(mObserverMock).onAccountsChanged();
        inOrder.verify(mMockCallback).onResult(any());
    }

    @Test
    @Features.DisableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testUpdateCredentialsCallbackPreservedOnConcurrentAccountsChanged() {
        mDelegate.addAccount(TestAccounts.ACCOUNT1);
        RobolectricUtil.runAllBackgroundAndUi();

        doAnswer(
                        invocation -> {
                            Callback<Boolean> callback = invocation.getArgument(2);
                            callback.onResult(true);
                            // Simulate GMS Core broadcasting LOGIN_ACCOUNTS_CHANGED_ACTION
                            // concurrently with updateCredentials() completing.
                            mDelegate.callOnAccountsChanged();
                            return null;
                        })
                .when(mDelegate)
                .updateCredentials(any(), any(), any());

        mFacade.addObserver(mObserverMock);
        mFacade.updateCredentials(TestAccounts.ACCOUNT1.getId(), null, mMockCallback);
        RobolectricUtil.runAllBackgroundAndUi();

        InOrder inOrder = inOrder(mObserverMock, mMockCallback);
        inOrder.verify(mObserverMock).onAccountsChanged();
        inOrder.verify(mMockCallback).onResult(true);
        inOrder.verify(mObserverMock).onAccountsChanged();
        inOrder.verifyNoMoreInteractions();
    }

    @Test
    @Features.DisableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testGetAccessTokenRecordsSystemAccountManagerLatencyOnSuccess() throws Exception {
        CoreAccountInfo account = addTestAccount("test@gmail.com");
        doAnswer(
                        invocation -> {
                            mFakeTimeTestRule.advanceMillis(300);
                            return invocation.callRealMethod();
                        })
                .when(mDelegate)
                .getAccessToken(any(), any());
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(SYSTEM_ACCOUNT_MANAGER_LATENCY_SUCCESS, 300)
                        .expectNoRecords(SYSTEM_ACCOUNT_MANAGER_LATENCY_FAILURE)
                        .build();

        mFacade.getAccessToken(account, "scope", mGetAccessTokenCallbackMock);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mGetAccessTokenCallbackMock).onGetTokenSuccess(any());
        histogramWatcher.assertExpected();
    }

    @Test
    @Features.EnableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void
            testGetAccessTokenRecordsSystemAccountManagerLatencyOnSuccess_migrateAccountManagerDelegateEnabled()
                    throws Exception {
        CoreAccountInfo account = addTestAccount("test@gmail.com");
        doAnswer(
                        invocation -> {
                            mFakeTimeTestRule.advanceMillis(300);
                            return invocation.callRealMethod();
                        })
                .when(mDelegate)
                .getAccessTokenForPlatformAccount(any(), any());
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(SYSTEM_ACCOUNT_MANAGER_LATENCY_SUCCESS, 300)
                        .expectNoRecords(SYSTEM_ACCOUNT_MANAGER_LATENCY_FAILURE)
                        .build();

        mFacade.getAccessToken(account, "scope", mGetAccessTokenCallbackMock);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mGetAccessTokenCallbackMock).onGetTokenSuccess(any());
        histogramWatcher.assertExpected();
    }

    @Test
    @Features.DisableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void testGetAccessTokenRecordsSystemAccountManagerLatencyOnFailure() throws Exception {
        CoreAccountInfo account = addTestAccount("test@gmail.com");
        // A permanent error, so that ConnectionRetry reports it right away instead of waiting for a
        // network change to retry.
        doAnswer(
                        invocation -> {
                            mFakeTimeTestRule.advanceMillis(200);
                            throw new AuthException(
                                    /* isTransient= */ false, new Exception("Test failure"));
                        })
                .when(mDelegate)
                .getAccessToken(any(), any());
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(SYSTEM_ACCOUNT_MANAGER_LATENCY_FAILURE, 200)
                        .expectNoRecords(SYSTEM_ACCOUNT_MANAGER_LATENCY_SUCCESS)
                        .build();

        mFacade.getAccessToken(account, "scope", mGetAccessTokenCallbackMock);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mGetAccessTokenCallbackMock).onGetTokenFailure(any());
        histogramWatcher.assertExpected();
    }

    @Test
    @Features.EnableFeatures(SigninFeatures.MIGRATE_ACCOUNT_MANAGER_DELEGATE)
    public void
            testGetAccessTokenRecordsSystemAccountManagerLatencyOnFailure_migrateAccountManagerDelegateEnabled()
                    throws Exception {
        CoreAccountInfo account = addTestAccount("test@gmail.com");
        // A permanent error, so that ConnectionRetry reports it right away instead of waiting for a
        // network change to retry.
        doAnswer(
                        invocation -> {
                            mFakeTimeTestRule.advanceMillis(200);
                            throw new AuthException(
                                    /* isTransient= */ false, new Exception("Test failure"));
                        })
                .when(mDelegate)
                .getAccessTokenForPlatformAccount(any(), any());
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(SYSTEM_ACCOUNT_MANAGER_LATENCY_FAILURE, 200)
                        .expectNoRecords(SYSTEM_ACCOUNT_MANAGER_LATENCY_SUCCESS)
                        .build();

        mFacade.getAccessToken(account, "scope", mGetAccessTokenCallbackMock);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mGetAccessTokenCallbackMock).onGetTokenFailure(any());
        histogramWatcher.assertExpected();
    }

    private void setAccountRestrictionPatterns(String... patterns) {
        Bundle restrictions = new Bundle();
        restrictions.putStringArray("RestrictAccountsToPatterns", patterns);
        mShadowUserManager.setApplicationRestrictions(mContext.getPackageName(), restrictions);
        mContext.sendBroadcast(new Intent(Intent.ACTION_APPLICATION_RESTRICTIONS_CHANGED));
        RobolectricUtil.runAllBackgroundAndUi();
    }

    private CoreAccountInfo addTestAccount(String accountEmail) {
        AccountInfo accountInfo =
                new AccountInfo.Builder(
                                accountEmail, FakeAccountManagerDelegate.toGaiaId(accountEmail))
                        .build();
        mDelegate.addAccount(accountInfo);
        // testGetCoreAccountInfosWhenGaiaIdIsNull() requires the blocking variant.
        RobolectricUtil.runAllBackgroundAndUiAllowBlocking();
        return accountInfo;
    }

    private void removeTestAccount(CoreAccountId accountId) {
        mDelegate.removeAccount(accountId);
        RobolectricUtil.runAllBackgroundAndUi();
    }
}
