// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.enterprise.net;

import android.app.Activity;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniType;

import org.chromium.base.Callback;
import org.chromium.base.ThreadUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncConfig;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncConfig.NoAccountSigninMode;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncConfig.WithAccountSigninMode;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncCoordinator;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncCoordinatorSupplier;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncCoordinatorSupplier.SupplierFlow;
import org.chromium.chrome.browser.ui.signin.account_picker.AccountPickerBottomSheetStrings;
import org.chromium.chrome.browser.ui.signin.history_sync.HistorySyncConfig;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetControllerProvider;
import org.chromium.components.signin.AccountManagerFacadeProvider;
import org.chromium.google_apis.gaia.CoreAccountId;
import org.chromium.ui.base.WindowAndroid;

/**
 * JNI bridge for triggering native Android sign-in and credential-update flows from enterprise
 * proxy authentication error pages without going through Gaia web-signin or cookie syncing.
 */
@NullMarked
public final class EnterpriseProxySigninBridge {
    private EnterpriseProxySigninBridge() {}

    /**
     * Starts the activityless native bottom-sheet sign-in flow for both 0-account and 1+ account
     * devices via the {@link BottomSheetSigninAndHistorySyncCoordinator} attached to the tab's
     * {@link WindowAndroid}, without history sync opt-in.
     *
     * <p>Invokes {@code callback} once with {@code true} if sign-in completes, or {@code false} on
     * early exits (invalid or off-the-record tab, missing window or activity, missing bottom-sheet
     * controller or coordinator), when sign-in is disallowed, on user dismissal/cancellation, or on
     * coordinator destruction.
     *
     * @param tab The {@link Tab} from which sign-in was triggered.
     * @param selectedAccountId Optional preselected account (e.g. a managed/enterprise account);
     *     null lets the bottom sheet choose its default account or show the zero-account
     *     add-account flow.
     * @param callback Invoked once with the sign-in flow outcome.
     */
    @CalledByNative
    @VisibleForTesting
    static void startSigninFlow(
            @Nullable Tab tab,
            @Nullable @JniType("std::optional<CoreAccountId>") CoreAccountId selectedAccountId,
            @JniType("base::OnceCallback<void(bool)>&&") Callback<Boolean> callback) {
        ThreadUtils.assertOnUiThread();
        if (!startSigninFlowInternal(tab, selectedAccountId, callback)) {
            callback.onResult(false);
        }
    }

    /**
     * Returns {@code true} if ownership of {@code callback} was handed off to the coordinator's
     * delegate, or {@code false} if the flow could not be started and the caller must notify {@code
     * callback}.
     */
    private static boolean startSigninFlowInternal(
            @Nullable Tab tab,
            @Nullable CoreAccountId selectedAccountId,
            Callback<Boolean> callback) {
        if (tab == null || !tab.isUserInteractable() || tab.getProfile().isOffTheRecord()) {
            return false;
        }
        WindowAndroid windowAndroid = tab.getWindowAndroid();
        if (windowAndroid == null) {
            return false;
        }
        Activity activity = windowAndroid.getActivity().get();
        if (activity == null) {
            return false;
        }
        if (BottomSheetControllerProvider.from(windowAndroid) == null) {
            return false;
        }

        BottomSheetSigninAndHistorySyncCoordinator coordinator =
                BottomSheetSigninAndHistorySyncCoordinatorSupplier.getValueForFlow(
                        windowAndroid, SupplierFlow.ENTERPRISE_PROXY);
        if (coordinator == null) {
            return false;
        }
        assert coordinator.getDelegate() instanceof EnterpriseProxySigninDelegate
                : "Unexpected delegate for ENTERPRISE_PROXY coordinator: "
                        + coordinator.getDelegate();
        EnterpriseProxySigninDelegate delegate =
                (EnterpriseProxySigninDelegate) coordinator.getDelegate();

        AccountPickerBottomSheetStrings bottomSheetStrings =
                new AccountPickerBottomSheetStrings.Builder(
                                activity.getString(
                                        R.string.signin_account_picker_bottom_sheet_title))
                        .build();
        BottomSheetSigninAndHistorySyncConfig.Builder configBuilder =
                new BottomSheetSigninAndHistorySyncConfig.Builder(
                        bottomSheetStrings,
                        NoAccountSigninMode.BOTTOM_SHEET,
                        WithAccountSigninMode.DEFAULT_ACCOUNT_BOTTOM_SHEET,
                        HistorySyncConfig.OptInMode.NONE,
                        activity.getString(R.string.history_sync_title),
                        activity.getString(R.string.history_sync_subtitle));
        if (selectedAccountId != null) {
            configBuilder.selectedCoreAccountId(selectedAccountId);
        }

        delegate.setOnFlowCompleteCallback(callback);
        coordinator.startSigninFlow(configBuilder.build());
        return true;
    }

    /**
     * Starts the OS credential-update flow directly via {@link AccountManagerFacadeProvider}.
     * Invokes {@code callback} with {@code false} on early exits (null, non-interactable, or
     * off-the-record tab; null {@link WindowAndroid}; or missing {@link Activity}).
     */
    @CalledByNative
    @VisibleForTesting
    static void startUpdateCredentialsFlow(
            @Nullable Tab tab,
            @JniType("CoreAccountId") CoreAccountId accountId,
            @JniType("base::OnceCallback<void(bool)>&&") Callback<Boolean> callback) {
        ThreadUtils.assertOnUiThread();
        if (!startUpdateCredentialsFlowInternal(tab, accountId, callback)) {
            callback.onResult(false);
        }
    }

    private static boolean startUpdateCredentialsFlowInternal(
            @Nullable Tab tab, CoreAccountId accountId, Callback<Boolean> callback) {
        if (tab == null || !tab.isUserInteractable() || tab.getProfile().isOffTheRecord()) {
            return false;
        }
        WindowAndroid windowAndroid = tab.getWindowAndroid();
        if (windowAndroid == null) {
            return false;
        }
        Activity activity = windowAndroid.getActivity().get();
        if (activity == null) {
            return false;
        }

        AccountManagerFacadeProvider.getInstance().updateCredentials(accountId, activity, callback);
        return true;
    }
}
