// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.enterprise.net;

import org.chromium.base.Callback;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.crash.ChromePureJavaExceptionReporter;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncCoordinator;
import org.chromium.chrome.browser.ui.signin.SigninAndHistorySyncCoordinator;

/**
 * Implementation of {@link BottomSheetSigninAndHistorySyncCoordinator.Delegate} for the enterprise
 * proxy authentication sign-in flow.
 *
 * <p>Forwards flow completion and cancellation to native so the error page's pending reload
 * observer is cleared when the user dismisses the bottom sheet.
 */
@NullMarked
public class EnterpriseProxySigninDelegate
        implements BottomSheetSigninAndHistorySyncCoordinator.Delegate {
    private @Nullable Callback<Boolean> mOnFlowComplete;

    /**
     * Registers the completion callback for a sign-in flow that is about to start.
     *
     * @param onFlowComplete Invoked once with {@code true} when sign-in completes, or {@code false}
     *     if the flow is dismissed/aborted or the coordinator is destroyed.
     */
    void setOnFlowCompleteCallback(Callback<Boolean> onFlowComplete) {
        assert mOnFlowComplete == null;
        if (mOnFlowComplete != null) {
            // Report non-fatally on release builds if cross-tab overlap occurs before
            // crbug.com/516671304 lands, and fail the superseded flow so its native guard does not
            // stay stuck.
            ChromePureJavaExceptionReporter.reportJavaException(
                    new IllegalStateException(
                            "EnterpriseProxySigninDelegate callback overwritten while flow in"
                                    + " progress"));
            notifyFlowComplete(false);
        }
        mOnFlowComplete = onFlowComplete;
    }

    @Override
    public void onFlowComplete(SigninAndHistorySyncCoordinator.Result result) {
        notifyFlowComplete(result.hasSignedIn);
    }

    @Override
    public void onSigninCoordinatorDestroyed() {
        // If the hosting Activity is recreated while the OS add-account flow is on top, this clears
        // the native pending reload and the recreated coordinator won't hold a callback; tapping
        // Continue again recovers immediately because the token is valid by then.
        notifyFlowComplete(false);
    }

    private void notifyFlowComplete(boolean hasSignedIn) {
        if (mOnFlowComplete == null) return;
        Callback<Boolean> onFlowComplete = mOnFlowComplete;
        mOnFlowComplete = null;
        onFlowComplete.onResult(hasSignedIn);
    }
}
