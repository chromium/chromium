// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.signin.services;

import androidx.annotation.MainThread;
import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.Callback;
import org.chromium.base.ThreadUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

/**
 * AccountPreviewService provides access to native AccountPreviewService's public API to Java
 * components.
 */
@NullMarked
@JNINamespace("signin")
public class AccountPreviewService {
    private final long mNativeAccountPreviewService;

    @CalledByNative
    @VisibleForTesting
    AccountPreviewService(long nativeAccountPreviewService) {
        assert nativeAccountPreviewService != 0;
        mNativeAccountPreviewService = nativeAccountPreviewService;
    }

    /**
     * Returns the preferred account and preferred data types when offering signed-out users to sign
     * in.
     */
    @MainThread
    public @Nullable AccountPreviewPreference getPreferredAccountForSignin() {
        ThreadUtils.assertOnUiThread();
        return AccountPreviewServiceJni.get()
                .getPreferredAccountForSignin(mNativeAccountPreviewService);
    }

    /**
     * Asynchronous version of {@link #getPreferredAccountForSignin()}, which returns the stored
     * preferred account if available, or triggers a fetch and waits for the preferred account
     * computation to complete.
     *
     * <p>{@code callback} is always run asynchronously once, with the preferred account or {@code
     * null} if unavailable or if the computation does not complete within {@code timeoutMs}
     * milliseconds.
     */
    @MainThread
    public void getPreferredAccountForSigninAsync(
            Callback<@Nullable AccountPreviewPreference> callback, long timeoutMs) {
        ThreadUtils.assertOnUiThread();
        AccountPreviewServiceJni.get()
                .getPreferredAccountForSigninAsync(
                        mNativeAccountPreviewService, callback, timeoutMs);
    }

    /**
     * Returns the maximum duration in milliseconds the FRE waits for an ongoing preferred account
     * computation to update the selected account.
     */
    @MainThread
    public long getPreferredAccountFREFetchTimeoutMs() {
        ThreadUtils.assertOnUiThread();
        return AccountPreviewServiceJni.get().getPreferredAccountFREFetchTimeoutMs();
    }

    /** Updates the account currently used by the external app. */
    @MainThread
    public void updateExternalAppAccount(@Nullable String email) {
        ThreadUtils.assertOnUiThread();
        AccountPreviewServiceJni.get()
                .updateExternalAppAccount(mNativeAccountPreviewService, email);
    }

    @NativeMethods
    interface Natives {
        @JniType("std::optional<signin::AccountPreviewService::AccountPreviewPreference>")
        @Nullable AccountPreviewPreference getPreferredAccountForSignin(
                @JniType("AccountPreviewService*") long nativeAccountPreviewService);

        void getPreferredAccountForSigninAsync(
                long accountPreviewServicePtr,
                @JniType("signin::AccountPreviewPreferenceCallback")
                        Callback<@Nullable AccountPreviewPreference> callback,
                long timeoutMs);

        long getPreferredAccountFREFetchTimeoutMs();

        void updateExternalAppAccount(
                @JniType("AccountPreviewService*") long nativeAccountPreviewService,
                @JniType("std::optional<std::string>") @Nullable String email);
    }
}
