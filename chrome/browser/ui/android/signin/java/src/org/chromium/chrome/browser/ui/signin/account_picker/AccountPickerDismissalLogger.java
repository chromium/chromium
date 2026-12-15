// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.signin.account_picker;

import androidx.annotation.MainThread;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.signin.services.SigninMetricsUtils;
import org.chromium.chrome.browser.signin.services.SigninPreferencesManager;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.signin.metrics.AccountConsistencyPromoAction;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.components.signin.metrics.SigninFunnelEvent;
import org.chromium.ui.modaldialog.DialogDismissalCause;

import java.util.function.BooleanSupplier;

@NullMarked
class AccountPickerDismissalLogger {

    private final @SigninAccessPoint int mSigninAccessPoint;
    private final boolean mIsWebSignin;
    private final SigninPreferencesManager mSigninPreferencesManager;
    private final BooleanSupplier mIsAccountPickerShown;

    /**
     * @param signinAccessPoint The access point of the sign-in flow.
     * @param isWebSignin Whether this is the web sign-in flow.
     * @param signinPreferencesManager Used to increment the web sign-in active dismissal count.
     * @param isAccountPickerShown Whether the account picker is shown.
     */
    AccountPickerDismissalLogger(
            @SigninAccessPoint int signinAccessPoint,
            boolean isWebSignin,
            SigninPreferencesManager signinPreferencesManager,
            BooleanSupplier isAccountPickerShown) {
        mSigninAccessPoint = signinAccessPoint;
        mIsWebSignin = isWebSignin;
        mSigninPreferencesManager = signinPreferencesManager;
        mIsAccountPickerShown = isAccountPickerShown;
    }

    /**
     * Logs dismissal metrics based on the given StateChangeReason, if this is considered a
     * dismissal made by the user.
     */
    @MainThread
    void logBottomSheetDismissal(@StateChangeReason int reason) {
        final @AccountConsistencyPromoAction int promoAction;

        if (reason == StateChangeReason.SWIPE) {
            promoAction = AccountConsistencyPromoAction.DISMISSED_SWIPE_DOWN;
        } else if (reason == StateChangeReason.BACK_PRESS) {
            promoAction = AccountConsistencyPromoAction.DISMISSED_BACK;
        } else if (reason == StateChangeReason.TAP_SCRIM) {
            promoAction = AccountConsistencyPromoAction.DISMISSED_SCRIM;
        } else {
            return; // Not a user-initiated reason.
        }

        logActiveDismissal(promoAction);
    }

    /**
     * Logs dismissal metrics based on the given DialogDismissalCause, if this is considered a
     * dismissal made by the user.
     */
    @MainThread
    void logModalDialogDismissal(@DialogDismissalCause int dismissalCause) {
        final @AccountConsistencyPromoAction int promoAction;

        if (dismissalCause == DialogDismissalCause.NAVIGATE_BACK_OR_TOUCH_OUTSIDE
                || dismissalCause == DialogDismissalCause.NAVIGATE_BACK
                || dismissalCause == DialogDismissalCause.TOUCH_OUTSIDE) {
            promoAction = AccountConsistencyPromoAction.DISMISSED_BACK;
        } else {
            return; // Not a user-initiated reason.
        }

        logActiveDismissal(promoAction);
    }

    /** Log dismissal metrics when user clicks on the secondary CTA to dismiss the bottom sheet. */
    @MainThread
    void logDismissedButtonClick() {
        logActiveDismissal(AccountConsistencyPromoAction.DISMISSED_BUTTON);
    }

    private void logActiveDismissal(@AccountConsistencyPromoAction int promoAction) {
        SigninMetricsUtils.logAccountConsistencyPromoAction(promoAction, mSigninAccessPoint);
        if (mIsAccountPickerShown.getAsBoolean()) {
            SigninMetricsUtils.logSigninFunnelEvent(
                    mSigninAccessPoint, SigninFunnelEvent.ACCOUNT_PICKER_DISMISSED);
        }
        if (mIsWebSignin) {
            mSigninPreferencesManager.incrementWebSigninAccountPickerActiveDismissalCount();
        }
    }
}
