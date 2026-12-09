// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.signin.services;

import androidx.annotation.MainThread;
import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniPtr;
import org.jni_zero.JniRawPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.NativeMethods;

import org.chromium.base.Promise;
import org.chromium.base.ThreadUtils;
import org.chromium.base.lifetime.LifetimeAssert;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.signin.AccountManagerFacade;
import org.chromium.components.signin.AccountManagerFacadeProvider;
import org.chromium.components.signin.AccountsChangeObserver;
import org.chromium.components.signin.base.AccountInfo;

import java.util.List;

/** Java half of the native AccountManagerFacadeAndroidImpl. */
@NullMarked
final class AccountManagerFacadeBridge implements AccountsChangeObserver {
    @JniType("::AccountManagerFacadeAndroidImpl")
    interface NativeAccountManagerFacadeAndroidImpl extends JniTypeToken {}

    private final AccountManagerFacade mAccountManagerFacade;

    /** Null once {@link #destroy()} was called. */
    private @Nullable JniRawPtr<NativeAccountManagerFacadeAndroidImpl>
            mNativeAccountManagerFacadeAndroidImpl;

    @CalledByNative
    private static AccountManagerFacadeBridge create(
            JniPtr<NativeAccountManagerFacadeAndroidImpl> nativeAccountManagerFacadeAndroidImpl) {
        JniRawPtr<NativeAccountManagerFacadeAndroidImpl> rawPtr;
        try (var ignored =
                LifetimeAssert.scopedDisable(
                        "AccountManagerFacadeAndroidImpl lives as long as the browser process, so"
                                + " the pointer is not released between tests.")) {
            rawPtr =
                    AccountManagerFacadeBridgeJni.get()
                            .getRawPtr(nativeAccountManagerFacadeAndroidImpl);
        }
        return new AccountManagerFacadeBridge(rawPtr, AccountManagerFacadeProvider.getInstance());
    }

    @VisibleForTesting
    @MainThread
    AccountManagerFacadeBridge(
            JniRawPtr<NativeAccountManagerFacadeAndroidImpl> nativeAccountManagerFacadeAndroidImpl,
            AccountManagerFacade accountManagerFacade) {
        ThreadUtils.assertOnUiThread();
        mNativeAccountManagerFacadeAndroidImpl = nativeAccountManagerFacadeAndroidImpl;
        mAccountManagerFacade = accountManagerFacade;
        mAccountManagerFacade.addObserver(this);
        if (mAccountManagerFacade.getAccounts().isFulfilled()) {
            onAccountsChanged();
        }
    }

    @CalledByNative
    @MainThread
    void destroy() {
        ThreadUtils.assertOnUiThread();
        mAccountManagerFacade.removeObserver(this);
        if (mNativeAccountManagerFacadeAndroidImpl != null) {
            mNativeAccountManagerFacadeAndroidImpl.release();
            mNativeAccountManagerFacadeAndroidImpl = null;
        }
    }

    /** Implements {@link AccountsChangeObserver}. */
    @Override
    @MainThread
    public void onAccountsChanged() {
        ThreadUtils.assertOnUiThread();
        if (mNativeAccountManagerFacadeAndroidImpl == null) return;
        Promise<List<AccountInfo>> accountsPromise = mAccountManagerFacade.getAccounts();
        if (!accountsPromise.isFulfilled()) return;
        AccountManagerFacadeBridgeJni.get()
                .onAccountsChanged(
                        mNativeAccountManagerFacadeAndroidImpl,
                        accountsPromise.getResult(),
                        mAccountManagerFacade.didAccountFetchSucceed());
    }

    @NativeMethods
    interface Natives {
        JniRawPtr<NativeAccountManagerFacadeAndroidImpl> getRawPtr(
                JniPtr<NativeAccountManagerFacadeAndroidImpl> self);

        void onAccountsChanged(
                JniPtr<NativeAccountManagerFacadeAndroidImpl> self,
                @JniType("std::vector<AccountInfo>") List<AccountInfo> accounts,
                boolean didAccountFetchSucceed);
    }
}
