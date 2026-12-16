// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.signin.services;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import android.os.Looper;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;

import org.chromium.base.Promise;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.test.util.browser.signin.AccountManagerTestRule;
import org.chromium.components.signin.AccountManagerFacade;
import org.chromium.components.signin.AccountManagerFacade.ChildAccountStatusListener;
import org.chromium.components.signin.AccountsChangeObserver;
import org.chromium.components.signin.base.AccountInfo;
import org.chromium.components.signin.test.util.TestAccounts;

import java.util.ArrayList;
import java.util.List;

/** Tests for {@link ChildAccountStatusSupplier}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ChildAccountStatusSupplierTest {
    private static final String CHILD_ACCOUNT_STATUS_DURATION_HISTOGRAM =
            "MobileFre.ChildAccountStatusDuration";

    @Rule
    public final AccountManagerTestRule mAccountManagerTestRule = new AccountManagerTestRule();

    private final OneshotSupplierImpl<Boolean> mAppRestrictionSupplier =
            new OneshotSupplierImpl<>();

    @Test
    public void testNoAccounts() {
        HistogramWatcher noRecordWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(CHILD_ACCOUNT_STATUS_DURATION_HISTOGRAM)
                        .build();
        HistogramWatcher singleRecordWatcher =
                HistogramWatcher.newSingleRecordWatcher(CHILD_ACCOUNT_STATUS_DURATION_HISTOGRAM);
        ChildAccountStatusSupplier supplier;
        try (var ignored = mAccountManagerTestRule.blockGetAccountsUpdate()) {
            supplier =
                    new ChildAccountStatusSupplier(
                            mAccountManagerTestRule.getAccountManagerFacade(),
                            mAppRestrictionSupplier);
            shadowOf(Looper.getMainLooper()).idle();
            // Supplier shouldn't be set and should not record any histograms until it can obtain
            // the list of accounts from AccountManagerFacade.
            assertNull(supplier.get());
            noRecordWatcher.assertExpected();
        }
        shadowOf(Looper.getMainLooper()).idle();

        assertFalse(supplier.get());
        singleRecordWatcher.assertExpected();
        supplier.destroy();
    }

    @Test
    public void testOneChildAccount() {
        mAccountManagerTestRule.addAccount(TestAccounts.CHILD_ACCOUNT);
        HistogramWatcher singleRecordWatcher =
                HistogramWatcher.newSingleRecordWatcher(CHILD_ACCOUNT_STATUS_DURATION_HISTOGRAM);

        ChildAccountStatusSupplier supplier =
                new ChildAccountStatusSupplier(
                        mAccountManagerTestRule.getAccountManagerFacade(), mAppRestrictionSupplier);
        shadowOf(Looper.getMainLooper()).idle();

        assertTrue(supplier.get());
        assertTrue(supplier.asNonNull().get());
        singleRecordWatcher.assertExpected();
        supplier.destroy();
    }

    @Test
    public void testNonChildAccount() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT2);
        HistogramWatcher singleRecordWatcher =
                HistogramWatcher.newSingleRecordWatcher(CHILD_ACCOUNT_STATUS_DURATION_HISTOGRAM);

        ChildAccountStatusSupplier supplier =
                new ChildAccountStatusSupplier(
                        mAccountManagerTestRule.getAccountManagerFacade(), mAppRestrictionSupplier);
        shadowOf(Looper.getMainLooper()).idle();

        assertFalse(supplier.get());
        singleRecordWatcher.assertExpected();
        supplier.destroy();
    }

    @Test
    public void testOneChildAccountWithNonChildAccounts() {
        mAccountManagerTestRule.addAccount(TestAccounts.CHILD_ACCOUNT);
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT2);
        HistogramWatcher singleRecordWatcher =
                HistogramWatcher.newSingleRecordWatcher(CHILD_ACCOUNT_STATUS_DURATION_HISTOGRAM);

        ChildAccountStatusSupplier supplier =
                new ChildAccountStatusSupplier(
                        mAccountManagerTestRule.getAccountManagerFacade(), mAppRestrictionSupplier);
        shadowOf(Looper.getMainLooper()).idle();

        assertTrue(supplier.get());
        singleRecordWatcher.assertExpected();
        supplier.destroy();
    }

    @Test
    public void testNonChildWhenNoAppRestrictions() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT2);
        HistogramWatcher singleRecordWatcher =
                HistogramWatcher.newSingleRecordWatcher(CHILD_ACCOUNT_STATUS_DURATION_HISTOGRAM);
        ChildAccountStatusSupplier supplier;
        List<Boolean> observed = new ArrayList<>();
        // Block getAccounts call to make sure ChildAccountStatusSupplier checks app restrictions.
        try (var ignored = mAccountManagerTestRule.blockGetAccountsUpdate()) {
            supplier =
                    new ChildAccountStatusSupplier(
                            mAccountManagerTestRule.getAccountManagerFacade(),
                            mAppRestrictionSupplier);
            supplier.addSyncObserver(observed::add);
            shadowOf(Looper.getMainLooper()).idle();
            assertNull(supplier.get());

            mAppRestrictionSupplier.set(false);
            shadowOf(Looper.getMainLooper()).idle();

            // No app restrictions should mean that the child account status is false.
            assertFalse(supplier.get());
            assertEquals(List.of(false), observed);
        }
        shadowOf(Looper.getMainLooper()).idle();
        assertEquals(List.of(false), observed);
        singleRecordWatcher.assertExpected();
        supplier.destroy();
    }

    @Test
    public void testWaitsForAccountManagerFacadeWhenAppRestrictionsFound() {
        mAccountManagerTestRule.addAccount(TestAccounts.CHILD_ACCOUNT);
        HistogramWatcher singleRecordWatcher =
                HistogramWatcher.newSingleRecordWatcher(CHILD_ACCOUNT_STATUS_DURATION_HISTOGRAM);

        ChildAccountStatusSupplier supplier;
        // Block getAccounts call to make sure ChildAccountStatusSupplier checks app restrictions.
        try (var ignored = mAccountManagerTestRule.blockGetAccountsUpdate()) {
            mAppRestrictionSupplier.set(true);
            supplier =
                    new ChildAccountStatusSupplier(
                            mAccountManagerTestRule.getAccountManagerFacade(),
                            mAppRestrictionSupplier);
            shadowOf(Looper.getMainLooper()).idle();
            // Since app restrictions were found - ChildAccountStatusSupplier should wait for status
            // from AccountManagerFacade, so the status shouldn't be available yet.
            assertNull(supplier.get());
        }
        shadowOf(Looper.getMainLooper()).idle();

        assertTrue(supplier.get());
        singleRecordWatcher.assertExpected();
        supplier.destroy();
    }

    @Test
    public void testNotifiesObserversOnAccountChangesAndRecordsHistogramOnce() {
        HistogramWatcher singleRecordWatcher =
                HistogramWatcher.newSingleRecordWatcher(CHILD_ACCOUNT_STATUS_DURATION_HISTOGRAM);
        ChildAccountStatusSupplier supplier =
                new ChildAccountStatusSupplier(
                        mAccountManagerTestRule.getAccountManagerFacade(), mAppRestrictionSupplier);
        List<Boolean> observed = new ArrayList<>();
        supplier.addSyncObserverAndCallIfNonNull(observed::add);
        shadowOf(Looper.getMainLooper()).idle();

        assertEquals(List.of(false), observed);

        mAccountManagerTestRule.addAccount(TestAccounts.CHILD_ACCOUNT);
        shadowOf(Looper.getMainLooper()).idle();
        assertEquals(List.of(false, true), observed);

        mAccountManagerTestRule.removeAccount(TestAccounts.CHILD_ACCOUNT.getId());
        shadowOf(Looper.getMainLooper()).idle();
        assertEquals(List.of(false, true, false), observed);

        singleRecordWatcher.assertExpected();
        supplier.destroy();
    }

    @Test
    public void testDestroyBeforeResolutionStopsUpdates() {
        HistogramWatcher noRecordWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(CHILD_ACCOUNT_STATUS_DURATION_HISTOGRAM)
                        .build();
        ChildAccountStatusSupplier supplier;
        List<Boolean> observed = new ArrayList<>();
        try (var ignored = mAccountManagerTestRule.blockGetAccountsUpdate()) {
            supplier =
                    new ChildAccountStatusSupplier(
                            mAccountManagerTestRule.getAccountManagerFacade(),
                            mAppRestrictionSupplier);
            supplier.addSyncObserver(observed::add);
            supplier.destroy();
            mAppRestrictionSupplier.set(false);
        }
        mAccountManagerTestRule.addAccount(TestAccounts.CHILD_ACCOUNT);
        shadowOf(Looper.getMainLooper()).idle();

        assertNull(supplier.get());
        assertTrue(observed.isEmpty());
        assertEquals(0, supplier.getObserverCount());
        noRecordWatcher.assertExpected();
    }

    @Test
    public void testEarlyNoAppRestrictionsUpdatedWhenChildAccountResolves() {
        HistogramWatcher singleRecordWatcher =
                HistogramWatcher.newSingleRecordWatcher(CHILD_ACCOUNT_STATUS_DURATION_HISTOGRAM);
        ChildAccountStatusSupplier supplier;
        List<Boolean> observed = new ArrayList<>();
        try (var ignored = mAccountManagerTestRule.blockGetAccountsUpdate()) {
            mAccountManagerTestRule.addAccount(TestAccounts.CHILD_ACCOUNT);
            supplier =
                    new ChildAccountStatusSupplier(
                            mAccountManagerTestRule.getAccountManagerFacade(),
                            mAppRestrictionSupplier);
            supplier.addSyncObserver(observed::add);
            mAppRestrictionSupplier.set(false);
            shadowOf(Looper.getMainLooper()).idle();
            assertEquals(List.of(false), observed);
        }
        shadowOf(Looper.getMainLooper()).idle();

        assertTrue(supplier.get());
        assertEquals(List.of(false, true), observed);
        singleRecordWatcher.assertExpected();
        supplier.destroy();
    }

    @Test
    public void testGetAccountsFulfillChecksStatusOnce() {
        AccountManagerFacade facadeMock = mock(AccountManagerFacade.class);
        Promise<List<AccountInfo>> initialPromise = new Promise<>();
        when(facadeMock.getAccounts()).thenReturn(initialPromise);
        ArgumentCaptor<AccountsChangeObserver> observerCaptor =
                ArgumentCaptor.forClass(AccountsChangeObserver.class);

        ChildAccountStatusSupplier supplier =
                new ChildAccountStatusSupplier(facadeMock, mAppRestrictionSupplier);
        shadowOf(Looper.getMainLooper()).idle();
        assertNull(supplier.get());

        verify(facadeMock).addObserver(observerCaptor.capture());
        // AccountManagerFacade fulfills the initial promise and notifies observers synchronously.
        // If accounts update again before the looper runs, the stale initial snapshot must not be
        // re-checked.
        initialPromise.fulfill(List.of(TestAccounts.CHILD_ACCOUNT));
        when(facadeMock.getAccounts())
                .thenReturn(Promise.fulfilled(List.of(TestAccounts.ACCOUNT2)));
        observerCaptor.getValue().onAccountsChanged();
        shadowOf(Looper.getMainLooper()).idle();

        verify(facadeMock, times(1))
                .checkIsSubjectToParentalControls(eq(TestAccounts.ACCOUNT2), any());
        verify(facadeMock, never())
                .checkIsSubjectToParentalControls(eq(TestAccounts.CHILD_ACCOUNT), any());
        supplier.destroy();
    }

    @Test
    public void testOutOfOrderAndPostDestroyParentalControlsCallbacksIgnored() {
        AccountManagerFacade facadeMock = mock(AccountManagerFacade.class);
        when(facadeMock.getAccounts())
                .thenReturn(Promise.fulfilled(List.of(TestAccounts.CHILD_ACCOUNT)));
        ArgumentCaptor<AccountsChangeObserver> observerCaptor =
                ArgumentCaptor.forClass(AccountsChangeObserver.class);
        ArgumentCaptor<ChildAccountStatusListener> listenerCaptor =
                ArgumentCaptor.forClass(ChildAccountStatusListener.class);

        ChildAccountStatusSupplier supplier =
                new ChildAccountStatusSupplier(facadeMock, mAppRestrictionSupplier);
        List<Boolean> observed = new ArrayList<>();
        supplier.addSyncObserver(observed::add);

        verify(facadeMock).addObserver(observerCaptor.capture());
        verify(facadeMock)
                .checkIsSubjectToParentalControls(
                        eq(TestAccounts.CHILD_ACCOUNT), listenerCaptor.capture());
        ChildAccountStatusListener firstListener = listenerCaptor.getValue();

        // Accounts change before the first request completes.
        when(facadeMock.getAccounts())
                .thenReturn(Promise.fulfilled(List.of(TestAccounts.ACCOUNT2)));
        observerCaptor.getValue().onAccountsChanged();
        verify(facadeMock)
                .checkIsSubjectToParentalControls(
                        eq(TestAccounts.ACCOUNT2), listenerCaptor.capture());
        ChildAccountStatusListener secondListener = listenerCaptor.getValue();

        // Newer request resolves first; stale response must be ignored.
        secondListener.onStatusReady(/* isChild= */ false, /* childAccount= */ null);
        firstListener.onStatusReady(/* isChild= */ true, TestAccounts.CHILD_ACCOUNT);
        assertFalse(supplier.get());
        assertEquals(List.of(false), observed);

        // Start a third request, destroy twice (idempotent), then deliver its response.
        when(facadeMock.getAccounts())
                .thenReturn(Promise.fulfilled(List.of(TestAccounts.CHILD_ACCOUNT)));
        observerCaptor.getValue().onAccountsChanged();
        verify(facadeMock, times(2))
                .checkIsSubjectToParentalControls(
                        eq(TestAccounts.CHILD_ACCOUNT), listenerCaptor.capture());
        ChildAccountStatusListener thirdListener = listenerCaptor.getValue();

        supplier.destroy();
        supplier.destroy();
        assertNull(supplier.get());
        verify(facadeMock, times(1)).removeObserver(observerCaptor.getValue());

        thirdListener.onStatusReady(/* isChild= */ true, TestAccounts.CHILD_ACCOUNT);
        assertEquals(List.of(false), observed);
    }
}
