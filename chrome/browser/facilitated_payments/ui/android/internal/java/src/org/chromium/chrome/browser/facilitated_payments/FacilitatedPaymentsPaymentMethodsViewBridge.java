// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.facilitated_payments;

import android.content.Context;
import android.content.pm.ResolveInfo;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsComponent.Delegate;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.autofill.payments.BankAccount;
import org.chromium.components.autofill.payments.Ewallet;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetControllerProvider;
import org.chromium.components.facilitated_payments.core.metrics.FacilitatedPaymentsType;
import org.chromium.ui.base.WindowAndroid;

import java.util.Arrays;
import java.util.List;

/**
 * Bridge class providing an entry point for facilitated payments client to trigger the bottom
 * sheet.
 */
@JNINamespace("payments::facilitated")
@NullMarked
public class FacilitatedPaymentsPaymentMethodsViewBridge {
    private final FacilitatedPaymentsPaymentMethodsComponent mComponent;

    private FacilitatedPaymentsPaymentMethodsViewBridge(
            Context context,
            BottomSheetController bottomSheetController,
            WindowAndroid windowAndroid,
            Delegate delegate,
            Profile profile) {
        mComponent = new FacilitatedPaymentsPaymentMethodsCoordinator();
        mComponent.initialize(context, bottomSheetController, windowAndroid, delegate, profile);
    }

    @CalledByNative
    @VisibleForTesting
    static @Nullable FacilitatedPaymentsPaymentMethodsViewBridge create(
            Delegate delegate, WindowAndroid windowAndroid, Profile profile) {
        if (windowAndroid == null) {
            return null;
        }

        if (profile == null) {
            return null;
        }

        Context context = windowAndroid.getContext().get();
        if (context == null) {
            return null;
        }

        BottomSheetController bottomSheetController =
                BottomSheetControllerProvider.from(windowAndroid);
        if (bottomSheetController == null) {
            return null;
        }

        return new FacilitatedPaymentsPaymentMethodsViewBridge(
                context, bottomSheetController, windowAndroid, delegate, profile);
    }

    /**
     * @return True if the device is being used in the landscape mode.
     */
    @CalledByNative
    public boolean isInLandscapeMode() {
        return mComponent.isInLandscapeMode();
    }

    /**
     * Requests to show a FOP selector in a bottom sheet.
     *
     * <p>If a Facilitated Payments bottom sheet is being shown, then the FOP selector replaces the
     * screen being shown. If not, opens a new bottom sheet and shows the FOP selector screen.
     *
     * <p>The bottom sheet may not be shown in some cases. See {@link
     * BottomSheetController#requestShowContentWithResult}.
     *
     * @param bankAccounts User's bank accounts which passed from facilitated payments client.
     */
    @CalledByNative
    public void requestShowContent(@JniType("std::vector") List<BankAccount> bankAccounts) {
        mComponent.showSheetForPix(bankAccounts);
    }

    /**
     * Requests to show a payment link FOP selector in a bottom sheet.
     *
     * @param ewallets User's eWallet accounts which passed from facilitated payments client.
     * @param apps User's installed apps which passed from facilitated payments client.
     */
    @CalledByNative
    @SuppressWarnings("unchecked") // `apps` is Object[] from jobjectArray; cast is unavoidable.
    public void requestShowContentForPaymentLink(
            @JniType("std::vector") List<Ewallet> eWallets, Object[] apps) {
        List<ResolveInfo> appList =
                (apps == null) ? List.of() : (List<ResolveInfo>) (List<?>) Arrays.asList(apps);
        mComponent.showSheetForPaymentLink(eWallets, appList);
    }

    /**
     * Requests to show a progress screen in a bottom sheet.
     *
     * <p>If a Facilitated Payments bottom sheet is being shown, then the progress screen replaces
     * the screen being shown. If not, opens a new bottom sheet and shows the progress screen.
     */
    @CalledByNative
    public void showProgressScreen(@ProgressScreenType int type) {
        mComponent.showProgressScreen(type);
    }

    /**
     * Requests to show an error screen in a bottom sheet.
     *
     * <p>If a Facilitated Payments bottom sheet is being shown, then the error screen replaces the
     * screen being shown. If not, opens a new bottom sheet and shows the error screen.
     */
    @CalledByNative
    public void showErrorScreen() {
        mComponent.showErrorScreen();
    }

    /** Requests to close the bottom sheet. */
    @CalledByNative
    public void dismiss() {
        mComponent.dismiss();
    }

    /** Requests to show the Pix account linking prompt in a bottom sheet. */
    @CalledByNative
    public void showPixAccountLinkingPrompt(
            int strikeCount, @JniType("std::string") String accountEmail) {
        mComponent.showPixAccountLinkingPrompt(strikeCount, accountEmail);
    }

    /** Requests to show the Pix account linking success screen in a bottom sheet. */
    @CalledByNative
    public void showPixAccountLinkingSuccessScreen() {
        mComponent.showPixAccountLinkingSuccessScreen();
    }

    /** Requests to show the account linking prompt in a bottom sheet. */
    @CalledByNative
    public void showAccountLinkingPrompt(
            @FacilitatedPaymentsType int fopType,
            @JniType("std::u16string") String fopDisplayName,
            int strikeCount) {
        mComponent.showAccountLinkingPrompt(fopType, fopDisplayName, strikeCount);
    }

    /** Requests to show the account linking failure notification. */
    @CalledByNative
    public void showAccountLinkingFailureNotification(@FacilitatedPaymentsType int fopType) {
        mComponent.showAccountLinkingFailureNotification(fopType);
    }
}
