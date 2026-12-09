// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui;

import android.content.Intent;
import android.os.Bundle;
import android.os.PersistableBundle;

import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.session_crypto.SessionStateCryptor;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;

import java.util.function.Supplier;

/** A factory class to create {@link IncognitoRestoreAppLaunchDrawBlocker}. */
@NullMarked
public class IncognitoRestoreAppLaunchDrawBlockerFactory {
    private final Supplier<@Nullable Bundle> mSavedInstanceStateSupplier;
    private final Supplier<@Nullable PersistableBundle> mPersistentStateSupplier;
    private final MonotonicObservableSupplier<TabModelSelector> mTabModelSelectorSupplier;
    private final SessionStateCryptor mSessionStateCryptor;

    /**
     * @param savedInstanceStateSupplier A {@link Supplier<Bundle>} instance to pass in the bundle
     *     that was persisted during onSaveInstanceState that allows to look for signals on whether
     *     to block the draw or not.
     * @param persistentStateSupplier A {@link Supplier<PersistableBundle>} instance to pass in the
     *     PersistableBundle that was persisted during onSaveInstanceState that allows to look for
     *     signals on whether to block the draw or not.
     * @param tabModelSelectorSupplier A {@link MonotonicObservableSupplier<TabModelSelector>} that
     *     allows to listen for onTabStateInitialized signals which is used a fallback to unblock
     *     draw.
     * @param sessionStateCryptor The {@link SessionStateCryptor} used for encrypting and
     *     decrypting.
     */
    public IncognitoRestoreAppLaunchDrawBlockerFactory(
            Supplier<@Nullable Bundle> savedInstanceStateSupplier,
            Supplier<@Nullable PersistableBundle> persistentStateSupplier,
            MonotonicObservableSupplier<TabModelSelector> tabModelSelectorSupplier,
            SessionStateCryptor sessionStateCryptor) {
        mSavedInstanceStateSupplier = savedInstanceStateSupplier;
        mPersistentStateSupplier = persistentStateSupplier;
        mTabModelSelectorSupplier = tabModelSelectorSupplier;
        mSessionStateCryptor = sessionStateCryptor;
    }

    /**
     * @param intentSupplier The {@link Supplier<Intent>} which is passed when Chrome was launched
     *     through Intent.
     * @param shouldIgnoreIntentSupplier A {@link Supplier<Boolean>} to indicate whether we need to
     *     ignore the intent.
     * @param activityLifecycleDispatcher A {@link ActivityLifecycleDispatcher} which would allow to
     *     listen for onFinishNativeInitialization signal.
     * @param unblockDrawRunnable A {@link Runnable} to unblock the draw operation.
     */
    IncognitoRestoreAppLaunchDrawBlocker create(
            Supplier<Intent> intentSupplier,
            Supplier<Boolean> shouldIgnoreIntentSupplier,
            ActivityLifecycleDispatcher activityLifecycleDispatcher,
            Runnable unblockDrawRunnable) {
        return new IncognitoRestoreAppLaunchDrawBlocker(
                mSavedInstanceStateSupplier,
                mPersistentStateSupplier,
                mTabModelSelectorSupplier,
                intentSupplier,
                shouldIgnoreIntentSupplier,
                activityLifecycleDispatcher,
                unblockDrawRunnable,
                mSessionStateCryptor);
    }
}
