// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.signin.services;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.robolectric.Shadows.shadowOf;

import android.os.Looper;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.test.util.browser.signin.AccountManagerTestRule;
import org.chromium.components.signin.test.util.TestAccounts;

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
        singleRecordWatcher.assertExpected();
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
    }

    @Test
    public void testNonChildWhenNoAppRestrictions() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT2);
        HistogramWatcher singleRecordWatcher =
                HistogramWatcher.newSingleRecordWatcher(CHILD_ACCOUNT_STATUS_DURATION_HISTOGRAM);
        // Block getAccounts call to make sure ChildAccountStatusSupplier checks app restrictions.
        try (var ignored = mAccountManagerTestRule.blockGetAccountsUpdate()) {
            ChildAccountStatusSupplier supplier =
                    new ChildAccountStatusSupplier(
                            mAccountManagerTestRule.getAccountManagerFacade(),
                            mAppRestrictionSupplier);
            shadowOf(Looper.getMainLooper()).idle();
            assertNull(supplier.get());

            mAppRestrictionSupplier.set(false);
            shadowOf(Looper.getMainLooper()).idle();

            // No app restrictions should mean that the child account status is false.
            assertFalse(supplier.get());
            singleRecordWatcher.assertExpected();
        }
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
    }
}
