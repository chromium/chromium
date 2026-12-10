// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.signin;

import android.os.SystemClock;
import android.view.LayoutInflater;
import android.view.View;

import androidx.annotation.VisibleForTesting;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.signin.services.SigninMetricsUtils;
import org.chromium.chrome.browser.signin.services.WebSigninTrackerBridge;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.signin.R;
import org.chromium.components.signin.SigninFeatureMap;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.signin.browser.WebSigninTrackerResult;
import org.chromium.components.signin.metrics.WebSigninLoadingDialogStatus;
import org.chromium.components.signin.metrics.WebSigninLoadingDurationResult;
import org.chromium.components.signin.metrics.WebSigninWaitOutcome;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.google_apis.gaia.CoreAccountId;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modaldialog.ModalDialogProperties.Controller;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.util.RunnableTimer;
import org.chromium.url.GURL;

/**
 * Coordinator that waits for cookies to be built and displays a dialog if it takes more than {@link
 * SHOW_WEB_SIGNIN_LOADING_DIALOG_DELAY_MS}.
 */
@NullMarked
public class WebSigninRedirectCoordinator {
    private static final int SHOW_WEB_SIGNIN_LOADING_DIALOG_DELAY_MS = 1000;
    private static final int MIN_DIALOG_VISIBLE_DURATION_MS = 500;
    private RunnableTimer mShowDialogTimer = new RunnableTimer();
    private RunnableTimer mMinDialogVisibleTimer = new RunnableTimer();
    private @Nullable Tab mTab;
    private @Nullable GURL mContinueUrl;
    private @Nullable GURL mInitialTabURL;
    private @WebSigninLoadingDialogStatus int mDialogState = WebSigninLoadingDialogStatus.NOT_SHOWN;
    private @Nullable WebSigninTrackerBridge mWebSigninTrackerBridge;
    private @Nullable PropertyModel mModel;
    private @Nullable ModalDialogManager mDialogManager;
    private boolean mMinShowTimePassed;
    private boolean mIsSigninResultReceived;
    private @Nullable Integer mDeferredSigninResult;
    private long mInitializeStartTime;
    private boolean mIsWaitOutcomeRecorded;
    private @WebSigninWaitOutcome int mWaitOutcomeReason =
            WebSigninWaitOutcome.ABORTED_WITHOUT_DIALOG;

    /**
     * If refresh tokens and cookies are successfully minted for the account associated with the
     * selected email, a redirect is triggered to the continueUrl in the given tab. A dialog is
     * displayed if the minting process takes too long.
     */
    public void initializeWebSigninAndRedirect(
            Tab tab, String email, GURL continueUrl, GURL initialTabURL) {
        // If the dialog is already shown, don't destroy it if initialize is called again.
        if (mDialogState == WebSigninLoadingDialogStatus.SHOWN) {
            return;
        }

        // It's possible that this is invoked before a previous WebSigninTrackerBridge has responded
        // so destroy any previous bridges.
        destroy();

        mIsWaitOutcomeRecorded = false;
        mWaitOutcomeReason = WebSigninWaitOutcome.ABORTED_WITHOUT_DIALOG;
        mInitializeStartTime = SystemClock.elapsedRealtime();
        mTab = tab;
        mContinueUrl = continueUrl;
        mInitialTabURL = initialTabURL;

        startWebSigninTrackerBridge(
                new WebSigninTrackerBridge.Factory()
                        .createWithEmail(tab.getProfile(), email, this::onSigninResult));
    }

    /**
     * If refresh tokens and cookies are successfully minted for the account associated with
     * selectedAccountId, a redirect is triggered to the continueUrl in the given tab. A dialog is
     * displayed if the minting process takes too long.
     */
    public void initializeWebSigninAndRedirect(
            Tab tab, CoreAccountId accountId, GURL continueUrl, GURL initialTabURL) {
        // If the dialog is already shown, don't destroy it if initialize is called again.
        if (mDialogState == WebSigninLoadingDialogStatus.SHOWN) {
            return;
        }

        // It's possible that this is invoked before a previous WebSigninTrackerBridge has responded
        // so destroy any previous bridges.
        destroy();

        mIsWaitOutcomeRecorded = false;
        mWaitOutcomeReason = WebSigninWaitOutcome.ABORTED_WITHOUT_DIALOG;
        mInitializeStartTime = SystemClock.elapsedRealtime();
        mTab = tab;
        mContinueUrl = continueUrl;
        mInitialTabURL = initialTabURL;

        startWebSigninTrackerBridge(
                new WebSigninTrackerBridge.Factory()
                        .createWithCoreAccountId(
                                tab.getProfile(), accountId, this::onSigninResult));
    }

    /**
     * Releases native resources used by this class and cancels the timer to show a loading dialog.
     */
    public void destroy() {
        mShowDialogTimer.cancelTimer();
        mMinDialogVisibleTimer.cancelTimer();
        mDeferredSigninResult = null;

        if (mWebSigninTrackerBridge != null) {
            recordWaitOutcomeAborted();
            mWebSigninTrackerBridge.destroy();
            mWebSigninTrackerBridge = null;
        }

        if (mDialogState == WebSigninLoadingDialogStatus.SHOWN) {
            if (!mIsSigninResultReceived) {
                SigninMetricsUtils.recordWebSigninLoadingDialogStatus(
                        WebSigninLoadingDialogStatus.DISMISSED_BY_USER);
            }
            // Reset dialog state to NOT_SHOWN in case the same coordinator is reused.
            mDialogState = WebSigninLoadingDialogStatus.NOT_SHOWN;
            if (mModel != null && mDialogManager != null) {
                mDialogManager.dismissDialog(mModel, DialogDismissalCause.ACTION_ON_CONTENT);
                mModel = null;
            }
        }
        // Reset these outside the if block to ensure state is cleared even if dialog was not shown,
        // in case the coordinator is reused.
        mIsSigninResultReceived = false;
        mMinShowTimePassed = false;
    }

    public void setTabForTesting(Tab tab) {
        mTab = tab;
    }

    public @Nullable PropertyModel getDialogModelForTesting() {
        return mModel;
    }

    public void setShowDialogTimerForTesting(RunnableTimer timer) {
        mShowDialogTimer = timer;
    }

    public void setMinDialogVisibleTimerForTesting(RunnableTimer timer) {
        mMinDialogVisibleTimer = timer;
    }

    @VisibleForTesting
    public void showDialog() {
        if (mTab == null) {
            destroy();
            return;
        }

        if (mDialogState != WebSigninLoadingDialogStatus.NOT_SHOWN || mTab.isDestroyed()) {
            destroy();
            return;
        }

        WindowAndroid windowAndroid = mTab.getWindowAndroid();
        if (windowAndroid == null) {
            destroy();
            return;
        }
        mDialogManager = windowAndroid.getModalDialogManager();
        if (mDialogManager == null) {
            destroy();
            return;
        }

        mDialogState = WebSigninLoadingDialogStatus.SHOWN;
        mWaitOutcomeReason = WebSigninWaitOutcome.ABORTED_WITH_DIALOG_OTHER;
        SigninMetricsUtils.recordWebSigninLoadingDialogStatus(WebSigninLoadingDialogStatus.SHOWN);
        mMinShowTimePassed = false;
        mMinDialogVisibleTimer.startTimer(
                MIN_DIALOG_VISIBLE_DURATION_MS, this::onMinShowTimePassed);

        View customView =
                LayoutInflater.from(mTab.getContext())
                        .inflate(R.layout.web_signin_loading_dialog, null);
        customView
                .findViewById(R.id.cancel_button)
                .setOnClickListener(
                        v -> {
                            mWaitOutcomeReason =
                                    WebSigninWaitOutcome.ABORTED_WITH_DIALOG_CANCEL_BUTTON;
                            destroy();
                        });

        mModel =
                new PropertyModel.Builder(ModalDialogProperties.ALL_KEYS)
                        .with(ModalDialogProperties.CONTROLLER, createController())
                        .with(ModalDialogProperties.CUSTOM_VIEW, customView)
                        .with(ModalDialogProperties.CANCEL_ON_TOUCH_OUTSIDE, true)
                        .with(
                                ModalDialogProperties.CONTENT_DESCRIPTION,
                                mTab.getContext()
                                        .getString(R.string.signin_web_signin_loading_dialog_title))
                        .build();

        mDialogManager.showDialog(mModel, ModalDialogType.TAB);
    }

    private Controller createController() {
        return new Controller() {
            @Override
            public void onClick(PropertyModel model, int buttonType) {}

            @Override
            public void onDismiss(PropertyModel model, int dismissalCause) {
                if (dismissalCause == DialogDismissalCause.TOUCH_OUTSIDE) {
                    mWaitOutcomeReason = WebSigninWaitOutcome.ABORTED_WITH_DIALOG_TOUCH_OUTSIDE;
                } else {
                    mWaitOutcomeReason = WebSigninWaitOutcome.ABORTED_WITH_DIALOG_OTHER;
                }

                destroy();
            }
        };
    }

    private void onMinShowTimePassed() {
        mMinShowTimePassed = true;
        if (mDeferredSigninResult != null) {
            onSigninResult(mDeferredSigninResult);
        }
    }

    private void onSigninResult(@WebSigninTrackerResult int result) {
        if (mWebSigninTrackerBridge == null) {
            // mWebSigninTrackerBridge has already been destroyed so return early.
            return;
        }
        assert mTab != null;
        assert mContinueUrl != null;
        assert mInitialTabURL != null;

        if (!mIsSigninResultReceived) {
            mIsSigninResultReceived = true;
            if (mDialogState == WebSigninLoadingDialogStatus.NOT_SHOWN) {
                SigninMetricsUtils.recordWebSigninLoadingDialogStatus(
                        WebSigninLoadingDialogStatus.NOT_SHOWN);
            }

            SigninMetricsUtils.recordWebSigninLoadingDuration(
                    getWebSigninLoadingDurationResult(result),
                    SystemClock.elapsedRealtime() - mInitializeStartTime);
        }

        if (mDialogState == WebSigninLoadingDialogStatus.SHOWN && !mMinShowTimePassed) {
            // The dialog has to be displayed for at least {@link MINIMUM_SHOW_TIME_MS}.
            mDeferredSigninResult = result;
            return;
        }

        if (SigninFeatureMap.isEnabled(SigninFeatures.FORCE_SHOW_WEB_SIGNIN_LOADING_DIALOG)) {
            return;
        }

        boolean willRedirect = false;
        switch (result) {
            case WebSigninTrackerResult.SUCCESS:
                if (!mTab.isDestroyed()
                        && mTab.getWebContents() != null
                        && mTab.getWebContents().getLastCommittedUrl().equals(mInitialTabURL)) {
                    willRedirect = true;
                }
                break;
            case WebSigninTrackerResult.AUTH_ERROR:
                mWaitOutcomeReason =
                        mDialogState == WebSigninLoadingDialogStatus.NOT_SHOWN
                                ? WebSigninWaitOutcome.AUTH_ERROR_WITHOUT_DIALOG
                                : WebSigninWaitOutcome.AUTH_ERROR_WITH_DIALOG;
                break;
            case WebSigninTrackerResult.OTHER_ERROR:
                mWaitOutcomeReason =
                        mDialogState == WebSigninLoadingDialogStatus.NOT_SHOWN
                                ? WebSigninWaitOutcome.OTHER_ERROR_WITHOUT_DIALOG
                                : WebSigninWaitOutcome.OTHER_ERROR_WITH_DIALOG;
                break;
        }

        if (!willRedirect) {
            destroy();
            return;
        }

        recordWaitOutcomeCompleted();
        destroy();
        LoadUrlParams params = LoadUrlParams.createOpaqueRendererInitiatedParams(mContinueUrl);
        mTab.loadUrl(params);
    }

    /**
     * Stores and starts the given bridge, then starts the timer to show the loading dialog. The
     * bridge must be stored before it's started, as it reports the result synchronously if it's
     * already known (e.g. the account is already in cookies) and {@link #onSigninResult} ignores
     * results while {@link #mWebSigninTrackerBridge} is null.
     */
    private void startWebSigninTrackerBridge(WebSigninTrackerBridge webSigninTrackerBridge) {
        mWebSigninTrackerBridge = webSigninTrackerBridge;
        webSigninTrackerBridge.start();
        if (mWebSigninTrackerBridge == null) {
            // The result was reported synchronously and has already been handled.
            return;
        }
        startTimerOrForceShowDialog();
    }

    private void startTimerOrForceShowDialog() {
        if (SigninFeatureMap.isEnabled(SigninFeatures.FORCE_SHOW_WEB_SIGNIN_LOADING_DIALOG)) {
            showDialog();
        } else if (SigninFeatureMap.isEnabled(SigninFeatures.ENABLE_WEB_SIGNIN_LOADING_DIALOG)) {
            mShowDialogTimer.startTimer(SHOW_WEB_SIGNIN_LOADING_DIALOG_DELAY_MS, this::showDialog);
        }
    }

    private static @WebSigninLoadingDurationResult int getWebSigninLoadingDurationResult(
            @WebSigninTrackerResult int result) {
        switch (result) {
            case WebSigninTrackerResult.SUCCESS:
                return WebSigninLoadingDurationResult.SUCCESS;
            case WebSigninTrackerResult.AUTH_ERROR:
                return WebSigninLoadingDurationResult.AUTH_ERROR;
            case WebSigninTrackerResult.OTHER_ERROR:
                return WebSigninLoadingDurationResult.OTHER_ERROR;
            default:
                throw new IllegalStateException("Unexpected result: " + result);
        }
    }

    private void recordWaitOutcomeCompleted() {
        if (mIsWaitOutcomeRecorded) return;
        mIsWaitOutcomeRecorded = true;
        @WebSigninWaitOutcome
        int outcome =
                (mDialogState == WebSigninLoadingDialogStatus.NOT_SHOWN)
                        ? WebSigninWaitOutcome.COMPLETED_WITHOUT_DIALOG
                        : WebSigninWaitOutcome.COMPLETED_WITH_DIALOG;
        SigninMetricsUtils.recordWebSigninWaitOutcome(outcome);
    }

    private void recordWaitOutcomeAborted() {
        if (mIsWaitOutcomeRecorded) return;
        mIsWaitOutcomeRecorded = true;
        @WebSigninWaitOutcome int outcome = mWaitOutcomeReason;
        SigninMetricsUtils.recordWebSigninWaitOutcome(outcome);
        boolean isErrorOutcome =
                outcome == WebSigninWaitOutcome.AUTH_ERROR_WITH_DIALOG
                        || outcome == WebSigninWaitOutcome.AUTH_ERROR_WITHOUT_DIALOG
                        || outcome == WebSigninWaitOutcome.OTHER_ERROR_WITH_DIALOG
                        || outcome == WebSigninWaitOutcome.OTHER_ERROR_WITHOUT_DIALOG;
        if (mInitializeStartTime != 0 && !mIsSigninResultReceived && !isErrorOutcome) {
            SigninMetricsUtils.recordWebSigninLoadingDuration(
                    WebSigninLoadingDurationResult.ABORTED,
                    SystemClock.elapsedRealtime() - mInitializeStartTime);
        }
    }
}
