// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.signin.services;

import android.os.SystemClock;

import org.chromium.base.Callback;
import org.chromium.base.CallbackController;
import org.chromium.base.Promise;
import org.chromium.base.TriState;
import org.chromium.base.TriStateUtils;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.signin.AccountManagerFacade;
import org.chromium.components.signin.AccountUtils;
import org.chromium.components.signin.AccountsChangeObserver;
import org.chromium.components.signin.base.AccountInfo;

import java.util.List;

/**
 * Fetches and observes the child account status to be used by sign-in flows components.
 *
 * <p>This class checks app restrictions for Chrome to obtain the initial child account status
 * faster. This optimisation leverages the fact that FamilyLink always pushes some policies for
 * Chrome on supervised devices. So, if there are no app restrictions specified for Chrome - {@link
 * ChildAccountStatusSupplier} will initially supply {@code false} until the account check resolves
 * or accounts change.
 *
 * <p>Owners must call {@link #destroy()} when done to detach underlying observers.
 */
@NullMarked
public class ChildAccountStatusSupplier
        implements MonotonicObservableSupplier<Boolean>, Destroyable {
    private final CallbackController mCallbackController = new CallbackController();
    private final SettableMonotonicObservableSupplier<Boolean> mValue =
            ObservableSuppliers.createMonotonic();
    private final AccountManagerFacade mAccountManagerFacade;
    private final AccountsChangeObserver mAccountsChangeObserver = this::onAccountsChanged;
    private final long mChildAccountStatusStartTime;

    private @TriState int mHasRestriction;
    private @TriState int mChildAccountStatusFromAccountManagerFacade;
    private int mRequestGeneration;
    private boolean mDestroyed;

    /**
     * Creates ChildAccountStatusSupplier and starts observing the child account status.
     *
     * @param accountManagerFacade {@link AccountManagerFacade} instance to use for getting accounts
     * @param appRestrictionSupplier supplier of whether Chrome has app restrictions (see
     *     class-level JavaDoc).
     */
    public ChildAccountStatusSupplier(
            AccountManagerFacade accountManagerFacade,
            OneshotSupplier<Boolean> appRestrictionSupplier) {
        mAccountManagerFacade = accountManagerFacade;
        mChildAccountStatusStartTime = SystemClock.elapsedRealtime();

        appRestrictionSupplier.onAvailable(
                mCallbackController.makeCancelable(this::onAppRestrictionDetected));

        mAccountManagerFacade.addObserver(mAccountsChangeObserver);
        Promise<List<AccountInfo>> accountsPromise = mAccountManagerFacade.getAccounts();
        if (accountsPromise.isFulfilled()) {
            checkAccounts(accountsPromise.getResult());
        }
    }

    @Override
    public void destroy() {
        if (mDestroyed) return;
        mDestroyed = true;
        mCallbackController.destroy();
        mAccountManagerFacade.removeObserver(mAccountsChangeObserver);
        mValue.destroy();
    }

    @Override
    public @Nullable Boolean addObserver(
            Callback<? super Boolean> obs, @NotifyBehavior int behavior) {
        return mValue.addObserver(obs, behavior);
    }

    @Override
    public void removeObserver(Callback<? super Boolean> obs) {
        mValue.removeObserver(obs);
    }

    @Override
    public @Nullable Boolean get() {
        return mValue.get();
    }

    @Override
    public int getObserverCount() {
        return mValue.getObserverCount();
    }

    @Override
    public NonNullObservableSupplier<Boolean> asNonNull() {
        return mValue.asNonNull();
    }

    private void onAccountsChanged() {
        Promise<List<AccountInfo>> accountsPromise = mAccountManagerFacade.getAccounts();
        assert accountsPromise.isFulfilled();
        checkAccounts(accountsPromise.getResult());
    }

    private void checkAccounts(List<AccountInfo> accounts) {
        if (mDestroyed) return;
        final int generation = ++mRequestGeneration;
        AccountUtils.checkIsSubjectToParentalControls(
                mAccountManagerFacade,
                accounts,
                (isChild, account) -> {
                    if (mDestroyed || generation != mRequestGeneration) return;
                    onChildAccountStatusReady(isChild);
                });
    }

    private void onAppRestrictionDetected(boolean hasAppRestriction) {
        mHasRestriction = TriStateUtils.from(hasAppRestriction);
        setSupplierIfDecidable();
    }

    private void onChildAccountStatusReady(boolean isChild) {
        mChildAccountStatusFromAccountManagerFacade = TriStateUtils.from(isChild);
        setSupplierIfDecidable();
    }

    private void setSupplierIfDecidable() {
        @TriState int value = tryCalculateSupplierValue();
        if (value == TriState.NOT_SET) return;

        if (mValue.get() == null) {
            RecordHistogram.recordTimesHistogram(
                    "MobileFre.ChildAccountStatusDuration",
                    SystemClock.elapsedRealtime() - mChildAccountStatusStartTime);
        }
        mValue.set(value == TriState.TRUE);
    }

    private @TriState int tryCalculateSupplierValue() {
        if (mChildAccountStatusFromAccountManagerFacade != TriState.NOT_SET) {
            // Child account status from AccountManagerFacade is more reliable than app
            // restrictions, so use it if available.
            return mChildAccountStatusFromAccountManagerFacade;
        }

        if (mHasRestriction == TriState.FALSE) {
            // No app restriction is found. On real devices this means that there are no child
            // accounts on the device, as FamilyLink pushes some policies for supervised devices.
            return TriState.FALSE;
        }
        // Otherwise, we can't determine the supplier value yet.
        return TriState.NOT_SET;
    }
}
